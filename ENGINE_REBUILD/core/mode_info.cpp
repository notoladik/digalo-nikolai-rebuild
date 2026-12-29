#include "mode_info.h"

#include <algorithm>
#include <cstring>

namespace nikolai {
namespace {

const std::uint8_t kElanSpeech[] = {
    'E', 0, 'L', 0, 'A', 0, 'N', 0, ' ', 0,
    'S', 0, 'p', 0, 'e', 0, 'e', 0, 'c', 0, 'h', 0,
};

std::string Utf16z(const std::uint8_t* data, std::size_t size, std::size_t offset) {
    if (offset >= size) return {};
    std::size_t end = offset;
    while (end + 1 < size) {
        if (data[end] == 0 && data[end + 1] == 0) break;
        end += 2;
    }
    std::string result;
    result.reserve((end - offset) / 2);
    for (std::size_t at = offset; at + 1 < end; at += 2) {
        const std::uint16_t code = static_cast<std::uint16_t>(data[at]) |
                                   (static_cast<std::uint16_t>(data[at + 1]) << 8);
        result.push_back(code < 0x80 ? static_cast<char>(code) : '?');
    }
    return result;
}

bool HasBytes(const std::vector<std::uint8_t>& data,
              std::size_t offset,
              const std::uint8_t* pattern,
              std::size_t size) {
    return offset <= data.size() && size <= data.size() - offset &&
           std::memcmp(data.data() + offset, pattern, size) == 0;
}

} // namespace

bool ModeInfoTable::Load(const StadContainer& container, std::string& error) {
    m_relativeOffset = 0;
    m_records.clear();

    const auto& header = container.Header();
    std::vector<std::uint8_t> slot1;
    if (!container.ReadResolved(header.slot1.sectionId, 1, 0, header.slot1.size, slot1)) {
        error = "cannot read STAD slot 1";
        return false;
    }

    std::vector<std::size_t> candidates;
    for (std::size_t hit = 0; hit + sizeof(kElanSpeech) <= slot1.size(); hit += 2) {
        if (!HasBytes(slot1, hit, kElanSpeech, sizeof(kElanSpeech))) continue;
        if (hit < 0x10) continue;
        const std::size_t recordStart = hit - 0x10;
        if (recordStart + kTtseModeInfoSize <= slot1.size()) {
            candidates.push_back(recordStart);
        }
    }

    std::size_t tableStart = 0;
    std::size_t tableCount = 0;
    for (const std::size_t candidate : candidates) {
        bool matches = true;
        for (std::size_t index = 0; index < 3; ++index) {
            const std::size_t expected = candidate + index * kTtseModeInfoStride;
            if (std::find(candidates.begin(), candidates.end(), expected) == candidates.end()) {
                matches = false;
                break;
            }
        }
        if (matches) {
            if (tableCount != 0) {
                error = "multiple embedded TTSEMODEINFO tables found";
                return false;
            }
            tableStart = candidate;
            tableCount = 3;
        }
    }
    if (tableCount != 3) {
        error = "embedded TTSEMODEINFO table not found";
        return false;
    }

    m_relativeOffset = tableStart;
    for (std::size_t index = 0; index < tableCount; ++index) {
        const std::size_t recordOffset = tableStart + index * kTtseModeInfoStride;
        ModeInfoRecord record;
        std::copy_n(slot1.begin() + static_cast<std::ptrdiff_t>(recordOffset),
                    kTtseModeInfoSize, record.raw.begin());
        record.engineName = Utf16z(record.raw.data(), record.raw.size(), 0x10);
        record.modeName = Utf16z(record.raw.data(), record.raw.size(), 0x21C);
        record.voiceDescription = Utf16z(record.raw.data(), record.raw.size(), 0x438);
        record.voiceName = Utf16z(record.raw.data(), record.raw.size(), 0x6C6);
        if (record.engineName != "ELAN Speech" || record.voiceName != "Nicolai") {
            error = "TTSEMODEINFO signature validation failed";
            m_records.clear();
            return false;
        }
        m_records.push_back(std::move(record));
    }
    return true;
}

} // namespace nikolai
