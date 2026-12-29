#include "ana_decoder.h"

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

namespace nikolai {
namespace {

std::uint16_t ReadU16(const std::vector<std::uint8_t>& data, std::size_t offset) {
    return static_cast<std::uint16_t>(data[offset]) |
           (static_cast<std::uint16_t>(data[offset + 1]) << 8);
}

std::uint32_t ReadU32(const std::vector<std::uint8_t>& data, std::size_t offset) {
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24);
}

std::size_t AnalysisWordCount(std::uint8_t sampleFormat, std::uint16_t sampleRate) {
    // FUN_1014ebb0 leaves the second FUN_1014ebf0 result in EAX instead of
    // adding it to the first result. The native parser therefore uses the
    // half-rate result for this Nicolai format, not the sum of both calls.
    std::size_t count = ((((static_cast<std::size_t>(sampleRate) * 6) / 10000) + 4) / 2) << 1;
    if (sampleFormat > 0x13 && sampleRate > 15999) {
        count = (((static_cast<std::size_t>(sampleRate / 2) * 6) / 10000) + 4) / 2 << 1;
    }
    return count;
}

std::size_t AuxiliaryWordCount(std::uint8_t sampleFormat, std::uint16_t sampleRate) {
    return sampleFormat < 0x14 ? 0 : (sampleRate > 15999 ? 4 : 0);
}

class BitReader {
public:
    explicit BitReader(const std::vector<std::uint8_t>& data, std::size_t byteOffset)
        : m_data(data), m_startBit(byteOffset * 8), m_bitOffset(m_startBit) {}

    bool Read(std::size_t count, std::uint32_t& value) {
        value = 0;
        if (count > 32 || m_bitOffset > m_data.size() * 8 ||
            count > m_data.size() * 8 - m_bitOffset) {
            return false;
        }
        for (std::size_t bit = 0; bit < count; ++bit) {
            const std::size_t absolute = m_bitOffset + bit;
            value |= static_cast<std::uint32_t>((m_data[absolute / 8] >> (absolute % 8)) & 1u)
                     << bit;
        }
        m_bitOffset += count;
        return true;
    }

    std::size_t BitOffset() const { return m_bitOffset; }
    std::size_t BitsRead() const { return m_bitOffset - m_startBit; }

private:
    const std::vector<std::uint8_t>& m_data;
    const std::size_t m_startBit;
    std::size_t m_bitOffset = 0;
};

} // namespace

bool AnaDecoder::InspectNicolai16(const StadContainer& container,
                                  AnaHeaderReport& report,
                                  std::string& error) const {
    report = {};
    const auto& header = container.Header();
    constexpr std::uint32_t kAnaRelativeOffset = 0x4691C8;
    if (kAnaRelativeOffset >= header.slot0.size) {
        error = "Nicolai ANA resource is outside slot 0";
        return false;
    }
    std::vector<std::uint8_t> data;
    const std::size_t size = header.slot0.size - kAnaRelativeOffset;
    if (size < 34 || !container.ReadResolved(header.slot0.sectionId, 0,
                                              kAnaRelativeOffset, size, data)) {
        error = "cannot read fixed ANA header";
        return false;
    }
    report.resourceBytes = data.size();
    report.control = data[4];
    report.prefix = {data[5], data[6], data[7]};
    report.sampleFormat = report.prefix[2];

    BitReader bits(data, 8);
    std::uint32_t value = 0;
    if (!bits.Read(7, value)) {
        error = "ANA bit header is truncated at field 0";
        return false;
    }
    report.bitFields[0] = static_cast<std::uint8_t>(value);
    if (!bits.Read(4, value)) {
        error = "ANA bit header is truncated at field 1";
        return false;
    }
    report.bitFields[1] = static_cast<std::uint8_t>(value);
    if (!bits.Read(5, value)) {
        error = "ANA bit header is truncated at field 2";
        return false;
    }
    report.bitFields[2] = static_cast<std::uint8_t>(value);

    if (report.bitFields[0] > 0x7F) {
        error = "ANA bit field 0 exceeds original 7-bit range";
        return false;
    }
    if (report.bitFields[1] != 0 && report.bitFields[1] < 0x0D) {
        // FUN_1009e110 classifies the current bit cursor, not field 2.
        report.packetType = bits.BitsRead() != 0 && bits.BitsRead() < 0x20 ? 2 : -4;
    } else {
        report.packetType = -2;
    }

    std::copy_n(data.begin() + 10, 3, report.copiedBytes.begin());
    report.rawWord = ReadU32(data, 13);
    report.rawHalf0 = ReadU16(data, 17);
    report.rawHalf1 = ReadU16(data, 19);
    std::copy_n(data.begin() + 21, 8, report.descriptorBytes.begin());
    // FUN_1009dde0 reaches these fields after the bit-coded prefix and the
    // fixed descriptor bytes: rate at 0x1b, count at 0x1d, next word at 0x1e.
    report.rawHalf2 = ReadU16(data, 27);
    report.sampleRate = report.rawHalf2;
    report.recordCount = data[29];
    report.rawHalf3 = ReadU16(data, 30);
    report.recordAreaOffset = 34;
    report.valid = true;

    std::size_t offset = report.recordAreaOffset;
    const std::size_t analysisWords = AnalysisWordCount(report.sampleFormat, report.sampleRate);
    const std::size_t auxiliaryWords = AuxiliaryWordCount(report.sampleFormat, report.sampleRate);
    report.analysisWordsPerRecord = analysisWords;
    report.auxiliaryWordsPerRecord = auxiliaryWords;
    report.records.reserve(report.recordCount);
    for (std::size_t record = 0; record < report.recordCount; ++record) {
        const std::size_t recordStart = offset;
        const std::size_t fixedBytes = 19 + (report.control != 0 ? 2 : 0);
        if (offset > data.size() || fixedBytes > data.size() - offset) {
            ++report.truncatedRecords;
            break;
        }
        AnaRecord decoded;
        decoded.flags = data[offset];
        std::size_t fixedOffset = offset + 1;
        for (auto& word : decoded.fixedWords) {
            word = ReadU16(data, fixedOffset);
            fixedOffset += 2;
        }
        offset += 19;
        if (report.control != 0) {
            decoded.controlWord = ReadU16(data, offset);
            offset += 2;
        }
        const std::size_t variableWords = analysisWords + auxiliaryWords;
        const std::size_t variableBytes = variableWords * 2 +
                                           (report.control == 0 ? 2 : 4);
        if (variableBytes > data.size() - offset) {
            ++report.truncatedRecords;
            break;
        }
        decoded.analysisWords.reserve(analysisWords);
        for (std::size_t word = 0; word < analysisWords; ++word) {
            decoded.analysisWords.push_back(ReadU16(data, offset));
            offset += 2;
        }
        if (report.control == 0) {
            offset += 2;
        } else if (auxiliaryWords != 0) {
            decoded.auxiliarySelector = ReadU16(data, offset);
            offset += 2;
            decoded.auxiliaryLength = ReadU16(data, offset);
            offset += 2;
            decoded.auxiliaryWords.reserve(auxiliaryWords);
            for (std::size_t word = 0; word < auxiliaryWords; ++word) {
                decoded.auxiliaryWords.push_back(ReadU16(data, offset));
                offset += 2;
            }
        }
        ++report.recordsParsed;
        report.recordBytesConsumed += offset - recordStart;
        report.records.push_back(std::move(decoded));
    }
    report.recordsValid = report.recordsParsed == report.recordCount &&
                          report.truncatedRecords == 0;
    report.trailingBytes = data.size() - offset;
    return true;
}

} // namespace nikolai
