#include "segment_decoder.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: decoder_probe <nicolai16.dat>\n");
        return 2;
    }
    nikolai::StadContainer container;
    std::string error;
    if (!container.Open(argv[1], error)) {
        std::fprintf(stderr, "open failed: %s\n", error.c_str());
        return 1;
    }
    nikolai::SegmentDecodeReport report;
    if (!nikolai::SegmentDecoder().LoadNicolai16(container, report, error)) {
        std::fprintf(stderr, "decode failed: %s\n", error.c_str());
        return 1;
    }
    std::printf("seg_bytes=%zu ana_bytes=%zu phoneme_table=%zu axm_entries=%zu mapped=%zu labeled=%zu invalid=%zu type_-2=%zu type_2=%zu accepted=%zu rejected=%zu tail_words=%zu\n",
                report.segmentBytes, report.anaBytes, report.phonemeTableEntries,
                report.axmEntries, report.mappedPackets, report.labeledPackets,
                report.invalidMappings, report.typeMinusTwoPackets,
                report.typeTwoPackets, report.acceptedCandidates,
                report.rejectedCandidates, report.tailWords);
    std::uint32_t maxSampleEndpoint = 0;
    std::size_t invalidSampleRanges = 0;
    std::size_t pitchedPackets = 0;
    std::size_t positivePitchTails = 0;
    std::size_t tailCountMatchesFieldA = 0;
    std::size_t periodSumsNearDuration = 0;
    for (const auto& entry : report.entries) {
        const auto end = static_cast<std::uint32_t>(
            entry.prefix1 < 0 ? -static_cast<std::int64_t>(entry.prefix1) : entry.prefix1);
        maxSampleEndpoint = (std::max)(maxSampleEndpoint, end);
        if (entry.prefix0 < 0 || end <= static_cast<std::uint32_t>(entry.prefix0) ||
            end > report.anaBytes) ++invalidSampleRanges;
        if (!entry.tail.empty()) {
            ++pitchedPackets;
            if (entry.tail.size() == static_cast<std::size_t>(entry.fieldA))
                ++tailCountMatchesFieldA;
            std::int64_t periodSum = 0;
            bool allPositive = true;
            for (const auto period : entry.tail) {
                periodSum += period;
                if (period <= 0) allPositive = false;
            }
            if (allPositive) {
                ++positivePitchTails;
                const auto duration = static_cast<std::int64_t>(end) - entry.prefix0;
                if (periodSum > 0 && periodSum <= duration + 400 &&
                    periodSum >= duration - 400) ++periodSumsNearDuration;
            }
        }
    }
    std::printf("ana_sample_map max_endpoint=%u available=%zu invalid_ranges=%zu\n",
                maxSampleEndpoint, report.anaBytes, invalidSampleRanges);
    std::printf("seg_tail_period_evidence packets_with_tail=%zu all_positive=%zu count_matches_fieldA=%zu sum_near_duration_400=%zu\n",
                pitchedPackets, positivePitchTails, tailCountMatchesFieldA,
                periodSumsNearDuration);
    const std::size_t shown = (std::min)(report.entries.size(), std::size_t(12));
    for (std::size_t index = 0; index < shown; ++index) {
        const auto& entry = report.entries[index];
        std::printf("entry[%zu] axm=%zu unit=0x%04X label=\"%s\" rel=0x%X type=%d p0=%d p1=%d a=%d b=%d c=%d span=%u tail_words=%zu\n",
                    index, entry.axmEntry, entry.axmUnit, entry.unitLabel.c_str(),
                    entry.relativeOffset, entry.packetType,
                    entry.prefix0, entry.prefix1, entry.fieldA, entry.fieldB,
                    entry.fieldC, entry.spanBytes, entry.tail.size());
    }
    return 0;
}
