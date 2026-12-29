#include "alaw_audio.h"
#include "segment_decoder.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    if (argc != 5) {
        std::fprintf(stderr, "usage: alaw_probe <nicolai16.dat> <first-sample> <sample-count> <output.wav>\n"
                             "   or: alaw_probe <nicolai16.dat> --unit <axm-entry> <output.wav>\n");
        return 2;
    }
    nikolai::StadContainer container;
    std::string error;
    if (!container.Open(argv[1], error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    char* end = nullptr;
    std::size_t start = 0;
    std::size_t count = 0;
    if (std::string(argv[2]) == "--unit") {
        const auto entryNumber = std::strtoull(argv[3], &end, 10);
        if (!end || *end) return 2;
        nikolai::SegmentDecodeReport segments;
        if (!nikolai::SegmentDecoder().LoadNicolai16(container, segments, error)) {
            std::fprintf(stderr, "%s\n", error.c_str());
            return 1;
        }
        const auto it = std::find_if(segments.entries.begin(), segments.entries.end(),
                                     [entryNumber](const nikolai::SegmentPacket& packet) {
                                         return packet.axmEntry == entryNumber;
                                     });
        if (it == segments.entries.end()) {
            std::fprintf(stderr, "AXM entry has no segment\n");
            return 1;
        }
        const auto endpoint = it->prefix1 < 0
            ? static_cast<std::uint64_t>(-static_cast<std::int64_t>(it->prefix1))
            : static_cast<std::uint64_t>(it->prefix1);
        if (it->prefix0 < 0 || endpoint <= static_cast<std::uint64_t>(it->prefix0) ||
            endpoint > segments.anaBytes) {
            std::fprintf(stderr, "segment has invalid ANA sample boundaries\n");
            return 1;
        }
        start = static_cast<std::size_t>(it->prefix0);
        count = static_cast<std::size_t>(endpoint) - start;
        std::printf("unit=%llu label=\"%s\" samples=%zu..%zu\n",
                    entryNumber, it->unitLabel.c_str(), start, start + count);
    } else {
        const auto parsedStart = std::strtoull(argv[2], &end, 10);
        if (!end || *end) return 2;
        const auto parsedCount = std::strtoull(argv[3], &end, 10);
        if (!end || *end || parsedCount == 0) return 2;
        start = static_cast<std::size_t>(parsedStart);
        count = static_cast<std::size_t>(parsedCount);
    }
    std::vector<std::int16_t> pcm;
    if (!nikolai::DecodeNicolaiAnaWindow(container, start, count, pcm, error) ||
        !nikolai::WritePcm16Wav(argv[4], pcm, 16000, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    std::printf("decoded=%zu samples rate=16000 output=%s\n", pcm.size(), argv[4]);
    return 0;
}
