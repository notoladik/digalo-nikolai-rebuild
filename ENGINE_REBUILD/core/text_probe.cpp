#include "alaw_audio.h"
#include "diphone_synth.h"
#include "russian_frontend.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    if (argc != 5) {
        std::fprintf(stderr, "usage: text_probe <nicolai16.dat> <exc_rus.txt> <utf8-text-file> <output.wav>\n");
        return 2;
    }
    nikolai::StadContainer container;
    std::string error;
    if (!container.Open(argv[1], error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    nikolai::RussianFrontEnd frontend;
    if (!frontend.LoadExceptions(argv[2], error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    std::ifstream input(argv[3], std::ios::binary);
    if (!input) { std::fprintf(stderr, "cannot open UTF-8 text file\n"); return 1; }
    const std::string text((std::istreambuf_iterator<char>(input)),
                            std::istreambuf_iterator<char>());
    std::vector<nikolai::PronouncedWord> words;
    if (!frontend.PronounceText(text, words, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    std::vector<std::int16_t> output;
    for (const auto& word : words) {
        std::vector<std::int16_t> pcm;
        if (!nikolai::RenderDiphoneSequence(container, word.phones, pcm, error)) {
            std::fprintf(stderr, "%s: %s\n", word.spellingUtf8.c_str(), error.c_str());
            return 1;
        }
        std::printf("word=%s dictionary=%s phones=",
                    word.spellingUtf8.c_str(), word.usedException ? "yes" : "no");
        for (const auto& label : word.phoneLabels) std::printf("[%s]", label.c_str());
        std::printf(" samples=%zu\n", pcm.size());
        if (!output.empty()) output.insert(output.end(), 1600, 0); // 100 ms boundary
        output.insert(output.end(), pcm.begin(), pcm.end());
    }
    if (!nikolai::WritePcm16Wav(argv[4], output, 16000, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    std::printf("rendered=%zu samples duration=%.3f seconds output=%s\n",
                output.size(), output.size() / 16000.0, argv[4]);
    return 0;
}
