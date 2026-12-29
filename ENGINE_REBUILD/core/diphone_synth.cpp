#include "diphone_synth.h"

#include "alaw_audio.h"
#include "segment_decoder.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace nikolai {
namespace {

bool HasUsablePeriods(const SegmentPacket& packet) {
    if (packet.tail.size() < 4 || packet.prefix0 < 0) return false;
    const auto endpoint = packet.prefix1 < 0
        ? -static_cast<std::int64_t>(packet.prefix1)
        : static_cast<std::int64_t>(packet.prefix1);
    const auto duration = endpoint - packet.prefix0;
    std::int64_t periodSum = 0;
    for (const auto period : packet.tail) {
        if (period <= 0) return false;
        periodSum += period;
    }
    return periodSum >= duration - 400 && periodSum <= duration + 400;
}

double WindowCorrelation(const std::vector<std::int16_t>& left,
                         const std::vector<std::int16_t>& right,
                         std::size_t rightOffset,
                         std::size_t window) {
    double dot = 0.0;
    double leftEnergy = 0.0;
    double rightEnergy = 0.0;
    const auto leftOffset = left.size() - window;
    for (std::size_t i = 0; i < window; ++i) {
        const double a = left[leftOffset + i];
        const double b = right[rightOffset + i];
        dot += a * b;
        leftEnergy += a * a;
        rightEnergy += b * b;
    }
    if (leftEnergy < 40000.0 * window || rightEnergy < 40000.0 * window)
        return -1.0; // no reliable phase in near-silence
    return dot / std::sqrt(leftEnergy * rightEnergy);
}

std::size_t FindPhaseShift(const std::vector<std::int16_t>& left,
                           const std::vector<std::int16_t>& right,
                           std::size_t window) {
    const double baseline = WindowCorrelation(left, right, 0, window);
    double best = baseline;
    std::size_t bestShift = 0;
    const auto maxShift = std::min<std::size_t>(240, right.size() / 4);
    for (std::size_t shift = 1; shift <= maxShift; ++shift) {
        const double candidate = WindowCorrelation(left, right, shift, window);
        if (candidate > best) {
            best = candidate;
            bestShift = shift;
        }
    }
    return best > 0.35 && best >= baseline + 0.12 ? bestShift : 0;
}

} // namespace

bool RenderDiphoneSequence(const StadContainer& container,
                           const std::vector<std::uint8_t>& phones,
                           std::vector<std::int16_t>& pcm,
                           std::string& error,
                           DiphoneRenderOptions options,
                           DiphoneRenderReport* renderReport) {
    pcm.clear();
    if (renderReport) *renderReport = {};
    constexpr std::size_t kPhoneCount = 66;
    constexpr std::size_t kCrossfadeSamples = 80; // 5 ms at 16 kHz
    if (phones.size() < 2 || phones.size() > 256) {
        error = "phone sequence must have 2..256 DSC token indices";
        return false;
    }
    for (const auto phone : phones) {
        if (phone >= kPhoneCount) {
            error = "DSC token index is outside 0..65";
            return false;
        }
    }

    SegmentDecodeReport segments;
    if (!SegmentDecoder().LoadNicolai16(container, segments, error)) return false;
    std::vector<const SegmentPacket*> byEntry(kPhoneCount * kPhoneCount, nullptr);
    for (const auto& packet : segments.entries) {
        if (packet.axmEntry < byEntry.size()) byEntry[packet.axmEntry] = &packet;
    }

    const SegmentPacket* previousPacket = nullptr;
    for (std::size_t pair = 0; pair + 1 < phones.size(); ++pair) {
        const std::size_t entry = static_cast<std::size_t>(phones[pair]) * kPhoneCount +
                                  phones[pair + 1];
        const auto* packet = byEntry[entry];
        if (!packet) {
            error = "missing diphone for token pair " + std::to_string(phones[pair]) +
                    "," + std::to_string(phones[pair + 1]);
            pcm.clear();
            return false;
        }
        if ((packet->axmUnit & 0xffu) != phones[pair] ||
            (packet->axmUnit >> 8) != phones[pair + 1]) {
            error = "AXM entry does not match requested DSC token pair";
            pcm.clear();
            return false;
        }
        const auto endpoint = packet->prefix1 < 0
            ? static_cast<std::uint64_t>(-static_cast<std::int64_t>(packet->prefix1))
            : static_cast<std::uint64_t>(packet->prefix1);
        if (packet->prefix0 < 0 || endpoint <= static_cast<std::uint64_t>(packet->prefix0) ||
            endpoint > segments.anaBytes) {
            error = "diphone has an invalid ANA sample range";
            pcm.clear();
            return false;
        }
        std::vector<std::int16_t> unit;
        const auto first = static_cast<std::size_t>(packet->prefix0);
        if (!DecodeNicolaiAnaWindow(container, first,
                                    static_cast<std::size_t>(endpoint) - first,
                                    unit, error)) {
            pcm.clear();
            return false;
        }
        if (unit.size() > std::numeric_limits<std::size_t>::max() - pcm.size()) {
            error = "diphone output is too large";
            pcm.clear();
            return false;
        }
        std::size_t shift = 0;
        if (options.phaseAlignVoicedJoins && previousPacket &&
            HasUsablePeriods(*previousPacket) && HasUsablePeriods(*packet) &&
            pcm.size() >= 320 && unit.size() >= 320) {
            if (renderReport) ++renderReport->voicedJoinsConsidered;
            shift = FindPhaseShift(pcm, unit, 160);
            if (shift != 0 && renderReport) ++renderReport->voicedJoinsAligned;
        }
        const std::size_t targetOverlap = shift == 0 ? kCrossfadeSamples : 160;
        const std::size_t overlap = std::min({targetOverlap,
                                              pcm.size() / 2,
                                              (unit.size() - shift) / 2});
        for (std::size_t sample = 0; sample < overlap; ++sample) {
            const auto left = static_cast<std::int32_t>(pcm[pcm.size() - overlap + sample]);
            const auto right = static_cast<std::int32_t>(unit[shift + sample]);
            const auto denominator = static_cast<std::int32_t>(overlap + 1);
            const auto mixed = (left * static_cast<std::int32_t>(overlap - sample) +
                                right * static_cast<std::int32_t>(sample + 1)) / denominator;
            pcm[pcm.size() - overlap + sample] = static_cast<std::int16_t>(mixed);
        }
        pcm.insert(pcm.end(), unit.begin() + static_cast<std::ptrdiff_t>(shift + overlap),
                   unit.end());
        previousPacket = packet;
    }
    return true;
}

} // namespace nikolai
