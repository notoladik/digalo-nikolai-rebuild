#include "alaw_audio.h"
#include "resource_manifest.h"

#include <fstream>
#include <limits>

namespace nikolai {
namespace {

void WriteU16(std::ofstream& out, std::uint16_t value) {
    const char bytes[2] = {static_cast<char>(value), static_cast<char>(value >> 8)};
    out.write(bytes, 2);
}

void WriteU32(std::ofstream& out, std::uint32_t value) {
    const char bytes[4] = {static_cast<char>(value), static_cast<char>(value >> 8),
                           static_cast<char>(value >> 16), static_cast<char>(value >> 24)};
    out.write(bytes, 4);
}

} // namespace

std::int16_t DecodeALaw(std::uint8_t code) {
    const int value = code ^ 0x55;
    const int segment = (value & 0x70) >> 4;
    int magnitude = (value & 0x0F) << 4;
    if (segment == 0) {
        magnitude += 8;
    } else {
        magnitude += 0x108;
        if (segment > 1) magnitude <<= segment - 1;
    }
    return static_cast<std::int16_t>((value & 0x80) ? magnitude : -magnitude);
}

bool DecodeNicolaiAnaWindow(const StadContainer& container,
                            std::size_t firstSample,
                            std::size_t sampleCount,
                            std::vector<std::int16_t>& pcm,
                            std::string& error) {
    pcm.clear();
    const auto& header = container.Header();
    if (kNicolaiAnaResource >= header.slot0.size) {
        error = "ANA resource is outside STAD slot 0";
        return false;
    }
    const std::size_t available = header.slot0.size - kNicolaiAnaResource;
    if (firstSample > available || sampleCount > available - firstSample ||
        firstSample > std::numeric_limits<std::uint32_t>::max() - kNicolaiAnaResource) {
        error = "ANA sample window is outside the resource";
        return false;
    }
    std::vector<std::uint8_t> encoded;
    if (!container.ReadResolved(header.slot0.sectionId, 0,
                                kNicolaiAnaResource + static_cast<std::uint32_t>(firstSample),
                                sampleCount, encoded)) {
        error = "cannot read ANA sample window";
        return false;
    }
    pcm.reserve(encoded.size());
    for (const std::uint8_t code : encoded) pcm.push_back(DecodeALaw(code));
    return true;
}

bool WritePcm16Wav(const std::string& path,
                   const std::vector<std::int16_t>& pcm,
                   std::uint32_t sampleRate,
                   std::string& error) {
    if (sampleRate == 0 || sampleRate > std::numeric_limits<std::uint32_t>::max() / 2 ||
        pcm.size() > (std::numeric_limits<std::uint32_t>::max() - 36) / 2) {
        error = "WAV size or sample rate is invalid";
        return false;
    }
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        error = "cannot create WAV output";
        return false;
    }
    const auto dataBytes = static_cast<std::uint32_t>(pcm.size() * 2);
    out.write("RIFF", 4);
    WriteU32(out, 36 + dataBytes);
    out.write("WAVEfmt ", 8);
    WriteU32(out, 16);
    WriteU16(out, 1);
    WriteU16(out, 1);
    WriteU32(out, sampleRate);
    WriteU32(out, sampleRate * 2);
    WriteU16(out, 2);
    WriteU16(out, 16);
    out.write("data", 4);
    WriteU32(out, dataBytes);
    for (const auto sample : pcm) WriteU16(out, static_cast<std::uint16_t>(sample));
    if (!out) {
        error = "cannot finish WAV output";
        return false;
    }
    return true;
}

} // namespace nikolai
