#include "segment_decoder.h"

#include <algorithm>
#include <cstring>

namespace nikolai {
namespace {

std::uint16_t ReadU16(const std::vector<std::uint8_t>& data, std::size_t offset) {
    return static_cast<std::uint16_t>(data[offset]) |
           (static_cast<std::uint16_t>(data[offset + 1]) << 8);
}

std::int16_t ReadI16(const std::vector<std::uint8_t>& data, std::size_t offset) {
    return static_cast<std::int16_t>(ReadU16(data, offset));
}

std::int32_t ReadI32(const std::vector<std::uint8_t>& data, std::size_t offset) {
    return static_cast<std::int32_t>(
        static_cast<std::uint32_t>(data[offset]) |
        (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
        (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
        (static_cast<std::uint32_t>(data[offset + 3]) << 24));
}

std::uint32_t ReadU32(const std::array<std::uint8_t, kNicolaiAxmRecordSize>& raw,
                      std::size_t offset) {
    return static_cast<std::uint32_t>(raw[offset]) |
           (static_cast<std::uint32_t>(raw[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(raw[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(raw[offset + 3]) << 24);
}

    std::uint16_t ReadU16(const std::array<std::uint8_t, kNicolaiAxmRecordSize>& raw,
                      std::size_t offset) {
    return static_cast<std::uint16_t>(raw[offset]) |
           (static_cast<std::uint16_t>(raw[offset + 1]) << 8);
}

std::vector<std::string> ReadPhonemeTable(const std::vector<std::uint8_t>& dsc) {
    std::vector<std::string> table;
    std::size_t offset = kNicolaiDscPhonemeTableOffset;
    while (offset + 1 < dsc.size() && dsc[offset] != 0 && dsc[offset + 1] != 0) {
        table.emplace_back(reinterpret_cast<const char*>(dsc.data() + offset), 2);
        offset += 2;
    }
    return table;
}

} // namespace

bool SegmentDecoder::LoadNicolai16(const StadContainer& container,
                                   SegmentDecodeReport& report,
                                   std::string& error) const {
    report = {};
    const auto& header = container.Header();
    if (kNicolaiAnaRelativeOffset <= kNicolaiSegRelativeOffset ||
        kNicolaiAnaRelativeOffset > header.slot0.size) {
        error = "Nicolai SEG/ANA resource boundaries are invalid";
        return false;
    }

    std::vector<std::uint8_t> seg;
    const std::size_t segSize = kNicolaiAnaRelativeOffset - kNicolaiSegRelativeOffset;
    if (!container.ReadResolved(header.slot0.sectionId, 0,
                                kNicolaiSegRelativeOffset, segSize, seg)) {
        error = "cannot read Nicolai SEG resource";
        return false;
    }
    const std::size_t anaSize = header.slot0.size - kNicolaiAnaRelativeOffset;
    std::vector<std::uint8_t> ana;
    if (!container.ReadResolved(header.slot0.sectionId, 0,
                                kNicolaiAnaRelativeOffset, anaSize, ana)) {
        error = "cannot read Nicolai ANA resource";
        return false;
    }
    report.segmentBytes = seg.size();
    report.anaBytes = ana.size();

    const std::size_t dscSize = kNicolaiAxmRelativeOffset - kNicolaiDscRelativeOffset;
    std::vector<std::uint8_t> dsc;
    if (!container.ReadResolved(header.slot0.sectionId, 0,
                                kNicolaiDscRelativeOffset, dscSize, dsc)) {
        error = "cannot read Nicolai DSC resource";
        return false;
    }
    const auto phonemeTable = ReadPhonemeTable(dsc);
    report.phonemeTableEntries = phonemeTable.size();

    AxmIndex axm;
    if (!axm.LoadNicolai16(container, error)) {
        return false;
    }

    report.axmEntries = axm.EntryCount();
    report.headerCandidates = report.axmEntries;
    for (std::size_t entryIndex = 0; entryIndex < axm.EntryCount(); ++entryIndex) {
        const AxmRecord* record = axm.RecordForEntry(entryIndex);
        if (!record) continue;
        const std::uint32_t segOffset = ReadU32(record->raw, 0x0c);
        const std::uint32_t span = ReadU32(record->raw, 0x10);
        if (segOffset > seg.size() || span > seg.size() - segOffset || span < 16) {
            ++report.invalidMappings;
            ++report.rejectedCandidates;
            continue;
        }

        const std::size_t offset = static_cast<std::size_t>(segOffset);
        const std::size_t end = offset + span;
        const std::int16_t packetMarker = ReadI16(seg, offset + 8);
        constexpr std::size_t kPacketHeaderBytes = 16;
        std::int16_t packetType = 0;
        if (packetMarker == -2) {
            packetType = -2;
            ++report.typeMinusTwoPackets;
        } else if (packetMarker == 2) {
            packetType = 2;
            ++report.typeTwoPackets;
        } else {
            ++report.invalidMappings;
            ++report.rejectedCandidates;
            continue;
        }
        const std::size_t tailBytes = end - (offset + kPacketHeaderBytes);
        if ((tailBytes & 1) != 0) {
            ++report.rejectedCandidates;
            continue;
        }
        SegmentPacket entry;
        entry.axmEntry = entryIndex;
        entry.axmFormat = ReadU16(record->raw, 0x08);
        entry.axmUnit = ReadU16(record->raw, 0x0a);
        const std::size_t left = entry.axmUnit & 0xffu;
        const std::size_t right = entry.axmUnit >> 8;
        if (left >= phonemeTable.size() || right >= phonemeTable.size()) {
            ++report.invalidMappings;
            ++report.rejectedCandidates;
            continue;
        }
        entry.unitLabel = phonemeTable[left] + phonemeTable[right];
        ++report.labeledPackets;
        entry.relativeOffset = kNicolaiSegRelativeOffset + static_cast<std::uint32_t>(offset);
        entry.prefix0 = ReadI32(seg, offset);
        entry.prefix1 = ReadI32(seg, offset + 4);
        entry.anchor = entry.prefix1;
        entry.packetType = packetType;
        entry.marker = packetMarker;
        entry.fieldA = ReadI16(seg, offset + 10);
        entry.fieldB = ReadI16(seg, offset + 12);
        entry.fieldC = ReadI16(seg, offset + 14);
        entry.spanBytes = span;
        entry.tail.reserve(tailBytes / 2);
        for (std::size_t at = offset + kPacketHeaderBytes; at < end; at += 2) {
            entry.tail.push_back(ReadI16(seg, at));
        }
        report.tailWords += entry.tail.size();
        report.entries.push_back(std::move(entry));
    }
    report.mappedPackets = report.entries.size();
    report.acceptedCandidates = report.entries.size();
    if (report.acceptedCandidates == 0) {
        error = "Nicolai SEG candidates failed boundary validation (axm=" +
                std::to_string(report.axmEntries) + ", mapped=" +
                std::to_string(report.mappedPackets) + ", invalid=" +
                std::to_string(report.invalidMappings) + ", type-2=" +
                std::to_string(report.typeMinusTwoPackets) + ", type2=" +
                std::to_string(report.typeTwoPackets) + ")";
        return false;
    }
    return true;
}

} // namespace nikolai
