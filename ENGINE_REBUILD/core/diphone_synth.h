#pragma once

#include "stad_container.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace nikolai {

struct DiphoneRenderOptions {
    bool phaseAlignVoicedJoins = false;
};

struct DiphoneRenderReport {
    std::size_t voicedJoinsConsidered = 0;
    std::size_t voicedJoinsAligned = 0;
};

// First listening prototype: selects original diphones by DSC token index and
// joins their decoded source audio with a short crossfade. Pitch marks,
// duration rules and linguistic analysis are not yet applied.
bool RenderDiphoneSequence(const StadContainer& container,
                           const std::vector<std::uint8_t>& phones,
                           std::vector<std::int16_t>& pcm,
                           std::string& error,
                           DiphoneRenderOptions options = {},
                           DiphoneRenderReport* report = nullptr);

} // namespace nikolai
