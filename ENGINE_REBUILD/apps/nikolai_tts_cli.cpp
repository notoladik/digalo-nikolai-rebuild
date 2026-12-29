// nikolai_tts --bank nicolai16.dat --exc exc_rus.txt --abb abb_rus.txt
//             (-t "текст" | -i file.txt) -o out.wav [--rate 1.0] [--pitch 1.0]
//             [--intonation 1.0] [--accent 1.0] [--prosody classic|modern] [--no-stretch]
//             [--declination 2] [--final-low -2.5] [--final-length 1.2] [--volume 1.0] [--no-smooth] [--trace]
//             [--sapi4-speed 84] [--sapi4-pitch 100] [--sapi5-rate -10..10] [--sapi5-pitch -10..10]
#include "alaw_audio.h"
#include "nikolai_tts.h"
#include "utf8.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace {

struct ArgPair {
    std::string utf8;
    std::string path; // ANSI / 8.3 path for std::ifstream on Windows
};

std::vector<ArgPair> GetArgs(int argc, char** argv) {
    std::vector<ArgPair> args;
#ifdef _WIN32
    int wargc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (wargv) {
        args.reserve(static_cast<std::size_t>(wargc));
        for (int i = 0; i < wargc; ++i) {
            ArgPair ap;
            const int u8 = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, nullptr, 0, nullptr, nullptr);
            ap.utf8.assign(u8 > 0 ? static_cast<std::size_t>(u8 - 1) : 0, '\0');
            if (u8 > 1) WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, ap.utf8.data(), u8, nullptr, nullptr);

            std::wstring p = wargv[i];
            wchar_t shortBuf[MAX_PATH * 2] = {};
            const DWORD sn = GetShortPathNameW(p.c_str(), shortBuf, static_cast<DWORD>(std::size(shortBuf)));
            if (sn > 0 && sn < std::size(shortBuf)) p = shortBuf;
            const int acp = WideCharToMultiByte(CP_ACP, 0, p.c_str(), -1, nullptr, 0, nullptr, nullptr);
            ap.path.assign(acp > 0 ? static_cast<std::size_t>(acp - 1) : 0, '\0');
            if (acp > 1) WideCharToMultiByte(CP_ACP, 0, p.c_str(), -1, ap.path.data(), acp, nullptr, nullptr);
            args.push_back(std::move(ap));
        }
        LocalFree(wargv);
        return args;
    }
#endif
    args.reserve(static_cast<std::size_t>(argc));
    for (int i = 0; i < argc; ++i) args.push_back(ArgPair{argv[i], argv[i]});
    return args;
}

bool IsValidUtf8(const std::string& s) {
    for (std::size_t i = 0; i < s.size();) {
        const auto b = static_cast<unsigned char>(s[i]);
        std::size_t n = 1;
        if (b < 0x80) n = 1;
        else if ((b & 0xE0) == 0xC0) n = 2;
        else if ((b & 0xF0) == 0xE0) n = 3;
        else if ((b & 0xF8) == 0xF0) n = 4;
        else return false;
        if (i + n > s.size()) return false;
        for (std::size_t j = 1; j < n; ++j)
            if ((static_cast<unsigned char>(s[i + j]) & 0xC0) != 0x80) return false;
        i += n;
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
    const auto args = GetArgs(argc, argv);
    std::string bank = "Elan/nicolai16.dat", exc = "Elan/exc_rus.txt", abb = "Elan/abb_rus.txt", voice, exportNvb;
    std::string text, out = "out.wav";
    bool trace = false;
    ntts::Engine eng;
    ntts::SynthParams prm;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string& a = args[i].utf8;
        auto nextUtf8 = [&]() -> std::string { return i + 1 < args.size() ? args[++i].utf8 : ""; };
        auto nextPath = [&]() -> std::string { return i + 1 < args.size() ? args[++i].path : ""; };
        if (a == "--bank") bank = nextPath();
        else if (a == "--voice") voice = nextPath();
        else if (a == "--exc") exc = nextPath();
        else if (a == "--abb") abb = nextPath();
        else if (a == "-t") text = nextUtf8();
        else if (a == "-i") {
            std::ifstream f(nextPath(), std::ios::binary);
            text.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
            if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
                static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF) {
                text.erase(0, 3);
            } else if (!IsValidUtf8(text)) {
                text = ntts::EncodeUtf8(ntts::FromCp1251(text));
            }
        }
        else if (a == "-o") out = nextPath();
        else if (a == "--rate") prm.rate = std::stod(nextUtf8());
        else if (a == "--pitch") prm.pitch = std::stod(nextUtf8());
        else if (a == "--intonation") prm.intonation = std::stod(nextUtf8());
        else if (a == "--accent") prm.accent = std::stod(nextUtf8());
        else if (a == "--declination") prm.declination = std::stod(nextUtf8());
        else if (a == "--final-low") prm.finalLow = std::stod(nextUtf8());
        else if (a == "--final-length") prm.finalLengthening = std::stod(nextUtf8());
        else if (a == "--volume") prm.volume = std::stod(nextUtf8());
        else if (a == "--sapi4-speed") prm.SetSapi4Speed(std::stoi(nextUtf8()));
        else if (a == "--sapi4-pitch") prm.SetSapi4Pitch(std::stoi(nextUtf8()));
        else if (a == "--sapi5-rate") prm.SetSapi5Rate(std::stoi(nextUtf8()));
        else if (a == "--sapi5-pitch") prm.SetSapi5Pitch(std::stoi(nextUtf8()));
        else if (a == "--no-smooth") prm.energySmoothing = false;
        else if (a == "--no-stretch") prm.enableStretch = false;
        else if (a == "--prosody") {
            const std::string v = nextUtf8();
            if (v == "classic" || v == "original") prm.prosodyStyle = ntts::ProsodyStyle::Classic;
            else if (v == "modern") prm.prosodyStyle = ntts::ProsodyStyle::Modern;
            else { std::fprintf(stderr, "unknown --prosody %s (use classic|modern)\n", v.c_str()); return 2; }
        }
        else if (a == "--trace") trace = true;
        else if (a == "--export-nvb") exportNvb = nextPath();
        else { std::fprintf(stderr, "unknown argument %s\n", a.c_str()); return 2; }
    }
    if (exportNvb.empty() && text.empty()) { std::fprintf(stderr, "no text (-t or -i)\n"); return 2; }
    std::string error;
    if (!eng.Open(bank, exc, abb, error, voice)) { std::fprintf(stderr, "open failed: %s\n", error.c_str()); return 1; }
    if (!exportNvb.empty()) {
        if (!eng.ExportNvb(exportNvb, error)) { std::fprintf(stderr, "export-nvb failed: %s\n", error.c_str()); return 1; }
        std::printf("exported %s (sr=%d Hz, baseF0=%.1f Hz)\n", exportNvb.c_str(), eng.SampleRate(), eng.VoiceBaseF0());
        return 0;
    }
    eng.Params() = prm;
    std::vector<std::int16_t> pcm;
    std::string tr;
    ntts::SynthStats st;
    if (!eng.Synthesize(text, pcm, trace ? &tr : nullptr, &st)) { std::fprintf(stderr, "synthesis failed\n"); return 1; }
    const std::uint32_t sr = static_cast<std::uint32_t>(eng.SampleRate());
    if (!nikolai::WritePcm16Wav(out, pcm, sr, error)) { std::fprintf(stderr, "%s\n", error.c_str()); return 1; }
    if (trace) std::fputs(tr.c_str(), stdout);
    std::printf("wrote %s: %.2f s (%u Hz), units=%zu substitutions=%zu pauses=%zu grains v/u=%zu/%zu\n", out.c_str(),
                pcm.size() / static_cast<double>(sr), sr, st.units, st.substitutions, st.insertedPauses,
                st.voicedGrains, st.unvoicedGrains);
    return 0;
}
