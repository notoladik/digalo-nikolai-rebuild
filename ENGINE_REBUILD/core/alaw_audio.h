#pragma once

#include "stad_container.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace nikolai {

// Candidate G.711 A-law decoding of the ANA byte stream. This produces raw
// source audio; unit joining and prosody are separate stages.
std::int16_t DecodeALaw(std::uint8_t code);

bool DecodeNicolaiAnaWindow(const StadContainer& container,
                            std::size_t firstSample,
                            std::size_t sampleCount,
                            std::vector<std::int16_t>& pcm,
                            std::string& error);

bool WritePcm16Wav(const std::string& path,
                   const std::vector<std::int16_t>& pcm,
                   std::uint32_t sampleRate,
                   std::string& error);

} // namespace nikolai
