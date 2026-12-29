#pragma once

#include "stad_container.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace nikolai {

// Historical HNM parser experiment. The Nicolai ANA resource is A-law-like
// audio; parsing it as an HNM header yields a false-positive 54741-Hz result.
// This file is intentionally excluded from the normal build.

struct AnaRecord {
    std::uint8_t flags = 0;
    std::array<std::uint16_t, 9> fixedWords{};
    std::uint16_t controlWord = 0;
    std::uint16_t auxiliarySelector = 0;
    std::uint16_t auxiliaryLength = 0;
    std::vector<std::uint16_t> analysisWords;
    std::vector<std::uint16_t> auxiliaryWords;
};

// Header fields recovered from FUN_1009dde0. Names intentionally describe
// their wire representation until the surrounding HNM semantics are proven.
struct AnaHeaderReport {
    bool valid = false;
    std::size_t resourceBytes = 0;
    std::size_t recordAreaOffset = 0;
    std::uint8_t control = 0;
    std::array<std::uint8_t, 3> prefix{};
    // Wire fields consumed by FUN_1009dde0.  Their DSP meaning is still
    // intentionally left open until the dequantizer is reconstructed.
    std::uint8_t sampleFormat = 0;
    std::uint16_t sampleRate = 0;
    std::array<std::uint8_t, 3> bitFields{};
    std::int32_t packetType = 0;
    std::array<std::uint8_t, 3> copiedBytes{};
    std::uint32_t rawWord = 0;
    std::uint16_t rawHalf0 = 0;
    std::uint16_t rawHalf1 = 0;
    std::array<std::uint8_t, 8> descriptorBytes{};
    std::uint16_t rawHalf2 = 0;
    std::uint8_t recordCount = 0;
    std::uint16_t rawHalf3 = 0;
    std::size_t analysisWordsPerRecord = 0;
    std::size_t auxiliaryWordsPerRecord = 0;
    std::size_t recordsParsed = 0;
    std::size_t recordBytesConsumed = 0;
    std::size_t truncatedRecords = 0;
    std::size_t trailingBytes = 0;
    bool recordsValid = false;
    std::vector<AnaRecord> records;
};

class AnaDecoder {
public:
    // Parses only the exact fixed header. It does not consume variable HNM
    // records and does not claim that the packed analysis is PCM.
    bool InspectNicolai16(const StadContainer& container,
                          AnaHeaderReport& report,
                          std::string& error) const;
};

} // namespace nikolai
