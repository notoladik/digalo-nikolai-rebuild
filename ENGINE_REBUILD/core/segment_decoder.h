#pragma once

#include "acoustic_index.h"
#include "stad_container.h"

#include <cstdint>
#include <string>
#include <vector>

namespace nikolai {

// Resource locations validated against the original CStadModeInfo loader.
constexpr std::uint32_t kNicolaiSegRelativeOffset = 0x4540A4;
constexpr std::uint32_t kNicolaiAnaRelativeOffset = 0x4691C8;
constexpr std::uint32_t kNicolaiDscRelativeOffset = 0x42938C;
constexpr std::uint32_t kNicolaiDscPhonemeTableOffset = 0x2948;

struct SegmentPacket {
    std::size_t axmEntry = 0;
    std::uint16_t axmFormat = 0;
    std::uint16_t axmUnit = 0;
    std::string unitLabel;
    std::uint32_t relativeOffset = 0;
    std::int32_t prefix0 = 0;
    std::int32_t prefix1 = 0;
    std::int32_t anchor = 0;
    std::int16_t packetType = 0;
    std::int16_t marker = 0;
    std::int16_t fieldA = 0;
    std::int16_t fieldB = 0;
    std::int16_t fieldC = 0;
    std::uint32_t spanBytes = 0;
    std::vector<std::int16_t> tail;
};

struct SegmentDecodeReport {
    std::size_t segmentBytes = 0;
    std::size_t anaBytes = 0;
    std::size_t phonemeTableEntries = 0;
    std::size_t labeledPackets = 0;
    std::size_t axmEntries = 0;
    std::size_t mappedPackets = 0;
    std::size_t invalidMappings = 0;
    std::size_t typeMinusTwoPackets = 0;
    std::size_t typeTwoPackets = 0;
    std::size_t headerCandidates = 0;
    std::size_t acceptedCandidates = 0;
    std::size_t rejectedCandidates = 0;
    std::size_t tailWords = 0;
    std::vector<SegmentPacket> entries;
};

class SegmentDecoder {
public:
    bool LoadNicolai16(const StadContainer& container,
                       SegmentDecodeReport& report,
                       std::string& error) const;
};

} // namespace nikolai
