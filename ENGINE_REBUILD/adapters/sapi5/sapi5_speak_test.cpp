// Test tool for the Nikolai SAPI5 voice.
//
//   nikolai_sapi5_test voice  "Текст" out.wav [rate -10..10]
//       through the real SAPI stack (ISpVoice -> registered token -> engine);
//       this is how any SAPI5 application uses the voice.
//   nikolai_sapi5_test direct "Текст" out.wav [rate -10..10]
//       creates the engine COM object itself and drives ISpTTSEngine::Speak
//       with a minimal site (no ISpVoice needed). Prints the events.
//   nikolai_sapi5_test list
//       lists the installed SAPI5 voices.
//
// The text argument is taken from the wide command line, so Cyrillic works;
// "@file.txt" reads the text from a UTF-8 file instead.

#include "sapi_ddk_min.h"

#include <shellapi.h>

#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

using namespace ntts_sapi;

namespace {

const CLSID kCLSID_SpVoice = {0x96749377, 0x3391, 0x11D2, {0x9E, 0xE3, 0x00, 0xC0, 0x4F, 0x79, 0x73, 0x96}};
const CLSID kCLSID_SpObjectToken = {0xEF411752, 0x3736, 0x4CB4, {0x9C, 0x8C, 0x8E, 0xF4, 0xCC, 0xB5, 0x8E, 0xFE}};
const CLSID kCLSID_SpObjectTokenCategory = {0xA910187F, 0x0C7A, 0x45AC, {0x92, 0xCC, 0x59, 0xED, 0xAF, 0xB7, 0x7B, 0x53}};
const CLSID kCLSID_SpStream = {0x715D9C59, 0x4442, 0x11D2, {0x96, 0x05, 0x00, 0xC0, 0x4F, 0x8E, 0xE6, 0x28}};
const IID kIID_ISpVoice = {0x6C44DF74, 0x72B9, 0x4992, {0xA1, 0xEC, 0xEF, 0x99, 0x6E, 0x04, 0x22, 0xD4}};
const IID kIID_ISpObjectToken = {0x14056589, 0xE16C, 0x11D2, {0xBB, 0x90, 0x00, 0xC0, 0x4F, 0x8E, 0xE6, 0xC0}};
const IID kIID_ISpObjectTokenCategory = {0x2D3D3845, 0x39AF, 0x4850, {0xBB, 0xF9, 0x40, 0xB4, 0x97, 0x80, 0x01, 0x1D}};
const IID kIID_ISpStream = {0x12E3CCA9, 0x7518, 0x44C5, {0xA5, 0xE7, 0xBA, 0x5A, 0x79, 0xCB, 0x92, 0x9E}};
const IID kIID_ISpEventSink = {0xBE7A9CC9, 0x5F9E, 0x11D2, {0x96, 0x0F, 0x00, 0xC0, 0x4F, 0x8E, 0xE6, 0x28}};
const IID kIID_ISpTTSEngineSite = {0x9880499B, 0xCCE9, 0x11D2, {0xB5, 0x03, 0x00, 0xC0, 0x4F, 0x79, 0x73, 0x96}};

const wchar_t kVoicesCategory[] = L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech\\Voices";

std::wstring TokenId() { return std::wstring(L"HKEY_LOCAL_MACHINE\\") + kTokenKey; }

void WriteWav(const wchar_t* path, const std::vector<char>& pcm, int rate) {
    FILE* f = _wfopen(path, L"wb");
    if (!f) { std::fwprintf(stderr, L"cannot write %ls\n", path); return; }
    auto u32 = [&](unsigned v) { std::fwrite(&v, 4, 1, f); };
    auto u16 = [&](unsigned short v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f); u32(static_cast<unsigned>(36 + pcm.size()));
    std::fwrite("WAVEfmt ", 1, 8, f); u32(16); u16(1); u16(1); u32(rate); u32(rate * 2); u16(2); u16(16);
    std::fwrite("data", 1, 4, f); u32(static_cast<unsigned>(pcm.size()));
    std::fwrite(pcm.data(), 1, pcm.size(), f);
    std::fclose(f);
}

// Minimal engine site: collects audio and prints events.
class Site final : public ISpTTSEngineSite {
public:
    std::vector<char> audio;
    long rate = 0;
    int events = 0;
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, kIID_ISpEventSink) ||
            IsEqualIID(riid, kIID_ISpTTSEngineSite)) { *ppv = this; return S_OK; }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 2; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP AddEvents(const SPEVENT* ev, ULONG n) override {
        for (ULONG i = 0; i < n; ++i, ++events) {
            const double t = static_cast<double>(ev[i].ullAudioStreamOffset) / 32000.0;
            if (ev[i].eEventId == SPEI_WORD_BOUNDARY)
                std::printf("  %6.2f s  word     pos=%ld len=%lu\n", t, (long)ev[i].lParam, (unsigned long)ev[i].wParam);
            else if (ev[i].eEventId == SPEI_SENTENCE_BOUNDARY)
                std::printf("  %6.2f s  sentence pos=%ld len=%lu\n", t, (long)ev[i].lParam, (unsigned long)ev[i].wParam);
            else
                std::printf("  %6.2f s  event %d\n", t, (int)ev[i].eEventId);
        }
        return S_OK;
    }
    STDMETHODIMP GetEventInterest(ULONGLONG* p) override {
        *p = (1ULL << SPEI_WORD_BOUNDARY) | (1ULL << SPEI_SENTENCE_BOUNDARY) | (1ULL << SPEI_TTS_BOOKMARK);
        return S_OK;
    }
    STDMETHODIMP_(DWORD) GetActions() override { return SPVES_CONTINUE; }
    STDMETHODIMP Write(const void* p, ULONG cb, ULONG* w) override {
        const char* c = static_cast<const char*>(p);
        audio.insert(audio.end(), c, c + cb);
        if (w) *w = cb;
        return S_OK;
    }
    STDMETHODIMP GetRate(long* r) override { *r = rate; return S_OK; }
    STDMETHODIMP GetVolume(USHORT* v) override { *v = 100; return S_OK; }
    STDMETHODIMP GetSkipInfo(SPVSKIPTYPE* t, long* n) override { *t = SPVST_SENTENCE; *n = 0; return S_OK; }
    STDMETHODIMP CompleteSkip(long) override { return S_OK; }
};

int Direct(const wchar_t* text, const wchar_t* out, long rate) {
    ISpObjectToken* token = nullptr;
    HRESULT hr = CoCreateInstance(kCLSID_SpObjectToken, nullptr, CLSCTX_ALL, kIID_ISpObjectToken,
                                  reinterpret_cast<void**>(&token));
    if (SUCCEEDED(hr)) hr = token->SetId(nullptr, TokenId().c_str(), FALSE);
    if (FAILED(hr)) { std::printf("token %ls: hr=0x%08lx (registered?)\n", TokenId().c_str(), (unsigned long)hr); return 2; }

    ISpTTSEngine* engine = nullptr;
    hr = CoCreateInstance(kCLSID_NikolaiTTS, nullptr, CLSCTX_INPROC_SERVER, kIID_ISpTTSEngine,
                          reinterpret_cast<void**>(&engine));
    if (FAILED(hr)) { std::printf("CoCreateInstance(engine): hr=0x%08lx\n", (unsigned long)hr); return 3; }
    ISpObjectWithToken* owt = nullptr;
    hr = engine->QueryInterface(kIID_ISpObjectWithToken, reinterpret_cast<void**>(&owt));
    if (SUCCEEDED(hr)) { hr = owt->SetObjectToken(token); owt->Release(); }
    if (FAILED(hr)) { std::printf("SetObjectToken: hr=0x%08lx (voice data paths?)\n", (unsigned long)hr); return 4; }

    GUID fmt{};
    WAVEFORMATEX* wfx = nullptr;
    engine->GetOutputFormat(&kSPDFID_WaveFormatEx, nullptr, &fmt, &wfx);
    std::printf("output format: %lu Hz, %u bit, %u ch\n", wfx ? (unsigned long)wfx->nSamplesPerSec : 0UL,
                wfx ? wfx->wBitsPerSample : 0, wfx ? wfx->nChannels : 0);

    SPVTEXTFRAG frag{};
    frag.State.eAction = SPVA_Speak;
    frag.State.LangID = 0x419;
    frag.State.Volume = 100;
    frag.pTextStart = text;
    frag.ulTextLen = static_cast<ULONG>(std::wcslen(text));
    Site site;
    site.rate = rate;
    hr = engine->Speak(0, fmt, wfx, &frag, &site);
    if (wfx) CoTaskMemFree(wfx);
    engine->Release();
    token->Release();
    std::printf("Speak: hr=0x%08lx, %.2f s audio, %d events\n", (unsigned long)hr, site.audio.size() / 32000.0,
                site.events);
    if (FAILED(hr)) return 5;
    WriteWav(out, site.audio, 16000);
    return 0;
}

int Voice(const wchar_t* text, const wchar_t* out, long rate) {
    ISpObjectToken* token = nullptr;
    HRESULT hr = CoCreateInstance(kCLSID_SpObjectToken, nullptr, CLSCTX_ALL, kIID_ISpObjectToken,
                                  reinterpret_cast<void**>(&token));
    if (SUCCEEDED(hr)) hr = token->SetId(nullptr, TokenId().c_str(), FALSE);
    if (FAILED(hr)) { std::printf("token: hr=0x%08lx\n", (unsigned long)hr); return 2; }
    ISpVoice* voice = nullptr;
    hr = CoCreateInstance(kCLSID_SpVoice, nullptr, CLSCTX_ALL, kIID_ISpVoice, reinterpret_cast<void**>(&voice));
    if (FAILED(hr)) { std::printf("SpVoice: hr=0x%08lx\n", (unsigned long)hr); return 3; }
    hr = voice->SetVoice(token);
    if (FAILED(hr)) { std::printf("SetVoice: hr=0x%08lx\n", (unsigned long)hr); return 4; }
    voice->SetRate(rate);

    ISpStream* stream = nullptr;
    hr = CoCreateInstance(kCLSID_SpStream, nullptr, CLSCTX_ALL, kIID_ISpStream, reinterpret_cast<void**>(&stream));
    WAVEFORMATEX wfx{WAVE_FORMAT_PCM, 1, 16000, 32000, 2, 16, 0};
    if (SUCCEEDED(hr)) hr = stream->BindToFile(out, SPFM_CREATE_ALWAYS, &kSPDFID_WaveFormatEx, &wfx, 0);
    if (FAILED(hr)) { std::printf("SpStream::BindToFile: hr=0x%08lx\n", (unsigned long)hr); return 5; }
    hr = voice->SetOutput(stream, TRUE);
    if (SUCCEEDED(hr)) hr = voice->Speak(text, SPF_DEFAULT, nullptr);
    std::printf("ISpVoice::Speak: hr=0x%08lx\n", (unsigned long)hr);
    stream->Close();
    stream->Release();
    voice->Release();
    token->Release();
    return FAILED(hr) ? 6 : 0;
}

int List() {
    ISpObjectTokenCategory* cat = nullptr;
    HRESULT hr = CoCreateInstance(kCLSID_SpObjectTokenCategory, nullptr, CLSCTX_ALL, kIID_ISpObjectTokenCategory,
                                  reinterpret_cast<void**>(&cat));
    if (SUCCEEDED(hr)) hr = cat->SetId(kVoicesCategory, FALSE);
    IEnumSpObjectTokens* en = nullptr;
    if (SUCCEEDED(hr)) hr = cat->EnumTokens(nullptr, nullptr, &en);
    if (FAILED(hr)) { std::printf("enum voices: hr=0x%08lx\n", (unsigned long)hr); return 2; }
    ISpObjectToken* t = nullptr;
    while (en->Next(1, &t, nullptr) == S_OK) {
        LPWSTR id = nullptr, name = nullptr;
        t->GetId(&id);
        t->GetStringValue(nullptr, &name);
        std::wprintf(L"%ls\n    %ls\n", name ? name : L"?", id ? id : L"?");
        CoTaskMemFree(id);
        CoTaskMemFree(name);
        t->Release();
    }
    en->Release();
    cat->Release();
    return 0;
}

std::wstring TextArg(const wchar_t* a) {
    if (a[0] != L'@') return a;
    FILE* f = _wfopen(a + 1, L"rb");
    if (!f) return a;
    std::string u;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) u.append(buf, n);
    std::fclose(f);
    if (u.size() >= 3 && u.compare(0, 3, "\xEF\xBB\xBF") == 0) u.erase(0, 3);
    const int len = MultiByteToWideChar(CP_UTF8, 0, u.data(), static_cast<int>(u.size()), nullptr, 0);
    std::wstring w(len > 0 ? len : 0, L'\0');
    if (len > 0) MultiByteToWideChar(CP_UTF8, 0, u.data(), static_cast<int>(u.size()), &w[0], len);
    return w;
}

} // namespace

int main() {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv || argc < 2) {
        std::printf("usage: nikolai_sapi5_test voice|direct \"text\" out.wav [rate]\n       nikolai_sapi5_test list\n");
        return 1;
    }
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    int rc = 1;
    const std::wstring mode = argv[1];
    if (mode == L"list") rc = List();
    else if (argc >= 4) {
        const long rate = argc >= 5 ? std::wcstol(argv[4], nullptr, 10) : 0;
        const std::wstring text = TextArg(argv[2]);
        rc = mode == L"direct" ? Direct(text.c_str(), argv[3], rate) : Voice(text.c_str(), argv[3], rate);
    }
    CoUninitialize();
    LocalFree(argv);
    return rc;
}
