#include "alaw_audio.h"
#include "diphone_synth.h"

#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    if (argc != 4 && argc != 5) {
        std::fprintf(stderr, "usage: phones_probe <nicolai16.dat> <comma-separated-DSC-indices> <output.wav> [--align-voiced]\n");
        return 2;
    }
    nikolai::DiphoneRenderOptions options;
    if (argc == 5) {
        if (std::string(argv[4]) != "--align-voiced") return 2;
        options.phaseAlignVoicedJoins = true;
    }
    std::vector<std::uint8_t> phones;
    std::istringstream input(argv[2]);
    std::string field;
    while (std::getline(input, field, ',')) {
        if (field.empty()) return 2;
        char* end = nullptr;
        const auto value = std::strtoul(field.c_str(), &end, 10);
        if (!end || *end || value > 65) return 2;
        phones.push_back(static_cast<std::uint8_t>(value));
    }
    nikolai::StadContainer container;
    std::string error;
    if (!container.Open(argv[1], error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    std::vector<std::int16_t> pcm;
    nikolai::DiphoneRenderReport report;
    if (!nikolai::RenderDiphoneSequence(container, phones, pcm, error,
                                       options, &report) ||
        !nikolai::WritePcm16Wav(argv[3], pcm, 16000, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    std::printf("rendered=%zu samples duration=%.3f seconds aligned=%zu/%zu output=%s\n",
                pcm.size(), pcm.size() / 16000.0, report.voicedJoinsAligned,
                report.voicedJoinsConsidered, argv[3]);
    return 0;
}
