#pragma once

#include "stad_container.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace nikolai {

constexpr std::size_t kTtseModeInfoSize = 0xB28;
constexpr std::size_t kTtseModeInfoStride = 0xB50;

struct ModeInfoRecord {
    std::array<std::uint8_t, kTtseModeInfoSize> raw{};
    std::string engineName;
    std::string modeName;
    std::string voiceDescription;
    std::string voiceName;
};

class ModeInfoTable {
public:
    bool Load(const StadContainer& container, std::string& error);

    std::size_t RelativeOffset() const { return m_relativeOffset; }
    const std::vector<ModeInfoRecord>& Records() const { return m_records; }

private:
    std::size_t m_relativeOffset = 0;
    std::vector<ModeInfoRecord> m_records;
};

} // namespace nikolai
