// SAPI 5 voice adapter for the Nikolai TTS rebuild.
//
// In-process COM server implementing ISpTTSEngine + ISpObjectWithToken over
// the portable core (core/tts). The core itself has no Windows dependencies;
// everything SAPI-, COM- and registry-specific lives in this file.
//
// Register (elevated):  regsvr32 nikolai_sapi5.dll
//   with a data folder: regsvr32 /i:"C:\path\to\Elan" nikolai_sapi5.dll
// Unregister:           regsvr32 /u nikolai_sapi5.dll
//
// Output: 16 kHz, 16-bit, mono PCM (SAPI converts for the application).

#include "sapi_ddk_min.h"

#include "nikolai_tts.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cwchar>
#include <cwctype>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <vector>

using namespace ntts_sapi;

namespace {

HMODULE g_module = nullptr;
std::atomic<long> g_objects{0};
std::atomic<long> g_locks{0};

constexpr int kSampleRate = 16000;
constexpr ULONG kBytesPerSample = 2;

void DebugLog(const std::wstring& s) { OutputDebugStringW((L"[nikolai_sapi5] " + s + L"\n").c_str()); }

// ---------------------------------------------------------------- paths ----

std::wstring ModulePath() {
    wchar_t buf[MAX_PATH * 2] = {};
    GetModuleFileNameW(g_module, buf, static_cast<DWORD>(std::size(buf)));
    return buf;
}

std::wstring DirOf(const std::wstring& p) {
    const auto k = p.find_last_of(L"\\/");
    return k == std::wstring::npos ? std::wstring() : p.substr(0, k);
}

std::wstring FullPath(const std::wstring& p) {
    wchar_t buf[MAX_PATH * 2] = {};
    const DWORD n = GetFullPathNameW(p.c_str(), static_cast<DWORD>(std::size(buf)), buf, nullptr);
    return n > 0 && n < std::size(buf) ? std::wstring(buf) : p;
}

bool FileExists(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// The core opens files through std::ifstream(std::string), i.e. the ANSI code
// page. Short (8.3) names keep non-ASCII folders working; fall back to ANSI.
std::string NarrowPath(const std::wstring& p) {
    std::wstring use = p;
    wchar_t shortBuf[MAX_PATH * 2] = {};
    const DWORD n = GetShortPathNameW(p.c_str(), shortBuf, static_cast<DWORD>(std::size(shortBuf)));
    if (n > 0 && n < std::size(shortBuf)) use = shortBuf;
    const int len = WideCharToMultiByte(CP_ACP, 0, use.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string out(len > 0 ? len - 1 : 0, '\0');
    if (len > 1) WideCharToMultiByte(CP_ACP, 0, use.c_str(), -1, &out[0], len, nullptr, nullptr);
    return out;
}

std::string ToUtf8(const wchar_t* s, size_t n) {
    if (!s || n == 0) return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, s, static_cast<int>(n), nullptr, 0, nullptr, nullptr);
    std::string out(len > 0 ? len : 0, '\0');
    if (len > 0) WideCharToMultiByte(CP_UTF8, 0, s, static_cast<int>(n), &out[0], len, nullptr, nullptr);
    return out;
}

// Looks for the voice data next to the DLL, in an Elan folder next to it, or
// in Elan folders up to four levels above (the source-tree build layout).
std::wstring FindDataDir() {
    std::wstring dir = DirOf(ModulePath());
    for (int up = 0; up <= 4 && !dir.empty(); ++up) {
        if (FileExists(dir + L"\\nicolai16.dat")) return FullPath(dir);
        if (FileExists(dir + L"\\Elan\\nicolai16.dat")) return FullPath(dir + L"\\Elan");
        dir = DirOf(dir);
    }
    return FullPath(DirOf(ModulePath()));
}

// --------------------------------------------------- shared engine cache ----
// The bank is several MB of decoded units; one Engine per data set is shared
// by all voice objects (Synthesize with explicit params is const).

std::mutex g_cacheMutex;
std::map<std::wstring, std::shared_ptr<const ntts::Engine>> g_cache;

std::shared_ptr<const ntts::Engine> OpenEngine(const std::wstring& bank, const std::wstring& exc,
                                               const std::wstring& abb, std::wstring& error) {
    const std::wstring key = bank + L"|" + exc + L"|" + abb;
    std::lock_guard<std::mutex> lock(g_cacheMutex);
    auto it = g_cache.find(key);
    if (it != g_cache.end()) return it->second;
    auto e = std::make_shared<ntts::Engine>();
    std::string err;
    if (!e->Open(NarrowPath(bank), NarrowPath(exc), abb.empty() ? std::string() : NarrowPath(abb), err)) {
        error.assign(err.begin(), err.end());
        return nullptr;
    }
    g_cache[key] = e;
    return e;
}

// -------------------------------------------------------- text helpers ----

bool IsSentenceEnd(wchar_t c) { return c == L'.' || c == L'!' || c == L'?' || c == L'\x2026' || c == L';'; }

// Splits a fragment into sentence-sized chunks so audio starts quickly and
// SKIP / sentence events have something to work with. A break needs
// end punctuation + whitespace + an upper-case letter, digit, quote or dash,
// so "т. е." or "и т. д. и" stay together; line breaks always split.
struct Chunk { size_t begin, len; };

std::vector<Chunk> SplitSentences(const wchar_t* s, size_t n) {
    std::vector<Chunk> out;
    size_t start = 0;
    auto push = [&](size_t end) {
        size_t b = start;
        while (b < end && iswspace(s[b])) ++b;
        if (end > b) out.push_back({b, end - b});
        start = end;
    };
    for (size_t i = 0; i < n; ++i) {
        if (s[i] == L'\n' || s[i] == L'\r') { push(i + 1); continue; }
        if (!IsSentenceEnd(s[i])) continue;
        size_t j = i + 1;
        while (j < n && (IsSentenceEnd(s[j]) || s[j] == L'"' || s[j] == L'\x00BB' || s[j] == L')')) ++j;
        if (j >= n || !iswspace(s[j])) continue;
        size_t k = j;
        while (k < n && iswspace(s[k]) && s[k] != L'\n') ++k;
        if (k >= n || iswupper(s[k]) || iswdigit(s[k]) || s[k] == L'\x00AB' || s[k] == L'"' ||
            s[k] == L'-' || s[k] == L'\x2014' || s[k] == L'\x2013')
            push(j);
    }
    push(n);
    return out;
}

bool IsVowelW(wchar_t c) {
    static const wchar_t v[] = L"аеёиоуыэюяАЕЁИОУЫЭЮЯaeiouyAEIOUY";
    return std::wcschr(v, c) != nullptr && c != 0;
}

// Words of a chunk with a rough spoken-length weight (syllables), used to
// place SPEI_WORD_BOUNDARY events inside the chunk's audio.
struct WordPos { size_t begin, len; double weight; };

std::vector<WordPos> SplitWords(const wchar_t* s, size_t n) {
    std::vector<WordPos> out;
    size_t i = 0;
    while (i < n) {
        while (i < n && !iswalnum(s[i])) ++i;
        if (i >= n) break;
        size_t b = i;
        double w = 0.4;
        while (i < n && !iswspace(s[i])) {
            if (IsVowelW(s[i])) w += 1.0;
            else if (iswdigit(s[i])) w += 1.6;
            ++i;
        }
        size_t e = i;
        while (e > b && !iswalnum(s[e - 1])) --e;
        out.push_back({b, e - b, w});
    }
    return out;
}

// SAPI rate/pitch adjustments are -10..10.
int Clamp10(long v) { return static_cast<int>(std::clamp<long>(v, -10, 10)); }

// ----------------------------------------------------------- the voice ----

class NikolaiVoice final : public ISpTTSEngine, public ISpObjectWithToken {
public:
    NikolaiVoice() { ++g_objects; }
    ~NikolaiVoice() {
        if (m_token) m_token->Release();
        --g_objects;
    }

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, kIID_ISpTTSEngine))
            *ppv = static_cast<ISpTTSEngine*>(this);
        else if (IsEqualIID(riid, kIID_ISpObjectWithToken))
            *ppv = static_cast<ISpObjectWithToken*>(this);
        else
            return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(++m_ref); }
    STDMETHODIMP_(ULONG) Release() override {
        const long r = --m_ref;
        if (r == 0) delete this;
        return static_cast<ULONG>(r);
    }

    // ISpObjectWithToken
    STDMETHODIMP SetObjectToken(ISpObjectToken* token) override {
        if (!token) return E_INVALIDARG;
        if (m_token) m_token->Release();
        m_token = token;
        m_token->AddRef();

        const std::wstring dataDir = FindDataDir();
        const std::wstring bank = TokenString(L"VoiceData", dataDir + L"\\nicolai16.dat");
        const std::wstring exc = TokenString(L"ExceptionDict", dataDir + L"\\exc_rus.txt");
        std::wstring abb = TokenString(L"AbbrevDict", dataDir + L"\\abb_rus.txt");
        if (!FileExists(abb)) abb.clear();
        std::wstring err;
        m_engine = OpenEngine(bank, exc, abb, err);
        if (!m_engine) {
            DebugLog(L"cannot open voice data '" + bank + L"': " + err);
            return SPERR_UNINITIALIZED;
        }
        m_base = ntts::SynthParams{};
        m_base.inlineTags = false;  // SAPI5 text: a backslash is just a character
        m_base.leadInMs = 0.0;      // chunks follow each other; SAPI adds no gaps
        m_base.rate = TokenDouble(L"Rate", 1.0);
        m_base.pitch = TokenDouble(L"Pitch", 1.0);
        m_base.intonation = TokenDouble(L"Intonation", 1.0);
        m_base.accent = TokenDouble(L"Accent", 1.0);
        if (TokenString(L"Prosody", L"classic") == L"modern")
            m_base.prosodyStyle = ntts::ProsodyStyle::Modern;
        return S_OK;
    }
    STDMETHODIMP GetObjectToken(ISpObjectToken** token) override {
        if (!token) return E_POINTER;
        *token = m_token;
        if (m_token) m_token->AddRef();
        return m_token ? S_OK : S_FALSE;
    }

    // ISpTTSEngine
    STDMETHODIMP GetOutputFormat(const GUID*, const WAVEFORMATEX*, GUID* fmtId, WAVEFORMATEX** wfx) override {
        if (!fmtId || !wfx) return E_POINTER;
        auto* w = static_cast<WAVEFORMATEX*>(CoTaskMemAlloc(sizeof(WAVEFORMATEX)));
        if (!w) return E_OUTOFMEMORY;
        w->wFormatTag = WAVE_FORMAT_PCM;
        w->nChannels = 1;
        w->nSamplesPerSec = kSampleRate;
        w->wBitsPerSample = 16;
        w->nBlockAlign = 2;
        w->nAvgBytesPerSec = kSampleRate * 2;
        w->cbSize = 0;
        *fmtId = kSPDFID_WaveFormatEx;
        *wfx = w;
        return S_OK;
    }

    STDMETHODIMP Speak(DWORD, REFGUID, const WAVEFORMATEX*, const SPVTEXTFRAG* frags,
                       ISpTTSEngineSite* site) override {
        if (!site) return E_INVALIDARG;
        if (!m_engine) return SPERR_UNINITIALIZED;
        Session ss{site};
        site->GetEventInterest(&ss.interest);
        RefreshRate(ss);
        RefreshVolume(ss);
        try {
            for (const SPVTEXTFRAG* f = frags; f && !ss.aborted; f = f->pNext) {
                switch (f->State.eAction) {
                    case SPVA_Silence:
                        WriteSilence(ss, f->State.SilenceMSecs);
                        break;
                    case SPVA_Bookmark:
                        Bookmark(ss, f);
                        break;
                    case SPVA_ParseUnknownTag:
                        break;  // unknown XML tag text: not spoken
                    case SPVA_SpellOut: {
                        std::wstring spaced;
                        for (ULONG i = 0; i < f->ulTextLen; ++i) {
                            if (i) spaced.push_back(L' ');
                            spaced.push_back(f->pTextStart[i]);
                        }
                        SpeakText(ss, f, spaced.c_str(), spaced.size(), true);
                        break;
                    }
                    default:  // SPVA_Speak, SPVA_Pronounce (phone ids not supported: text), SPVA_Section
                        SpeakText(ss, f, f->pTextStart, f->ulTextLen, false);
                        break;
                }
            }
        } catch (const std::bad_alloc&) {
            return E_OUTOFMEMORY;
        } catch (...) {
            return E_FAIL;
        }
        return S_OK;
    }

private:
    struct Session {
        ISpTTSEngineSite* site;
        ULONGLONG interest = 0;
        ULONGLONG bytes = 0;     // audio written in this Speak call
        long siteRate = 0;
        double siteVolume = 1.0;
        bool aborted = false;
        long skipSentences = 0;  // pending sentence skips
    };

    std::wstring TokenString(const wchar_t* name, const std::wstring& def) const {
        if (!m_token) return def;
        LPWSTR v = nullptr;
        if (SUCCEEDED(m_token->GetStringValue(name, &v)) && v) {
            std::wstring s = v;
            CoTaskMemFree(v);
            if (!s.empty()) return s;
        }
        return def;
    }
    double TokenDouble(const wchar_t* name, double def) const {
        const std::wstring s = TokenString(name, L"");
        if (s.empty()) return def;
        wchar_t* end = nullptr;
        const double v = std::wcstod(s.c_str(), &end);
        return end && end != s.c_str() ? v : def;
    }

    bool Wants(const Session& ss, SPEVENTENUM id) const { return (ss.interest & (1ULL << id)) != 0; }

    void AddEvent(Session& ss, SPEVENTENUM id, ULONGLONG audioOffset, WPARAM w, LPARAM l,
                  SPEVENTLPARAMTYPE type = SPET_LPARAM_IS_UNDEFINED) {
        if (!Wants(ss, id)) return;
        SPEVENT ev{};
        ev.eEventId = id;
        ev.elParamType = type;
        ev.ulStreamNum = 0;
        ev.ullAudioStreamOffset = audioOffset;
        ev.wParam = w;
        ev.lParam = l;
        ss.site->AddEvents(&ev, 1);
    }

    void RefreshRate(Session& ss) {
        long r = 0;
        if (SUCCEEDED(ss.site->GetRate(&r))) ss.siteRate = r;
    }
    void RefreshVolume(Session& ss) {
        USHORT v = 100;
        if (SUCCEEDED(ss.site->GetVolume(&v))) ss.siteVolume = std::min<USHORT>(v, 100) / 100.0;
    }

    // Polls the site between audio blocks. Returns false to stop the current chunk.
    bool PollActions(Session& ss) {
        const DWORD a = ss.site->GetActions();
        if (a & SPVES_ABORT) { ss.aborted = true; return false; }
        if (a & SPVES_RATE) RefreshRate(ss);
        if (a & SPVES_VOLUME) RefreshVolume(ss);
        if (a & SPVES_SKIP) {
            SPVSKIPTYPE type = SPVST_SENTENCE;
            long items = 0;
            if (SUCCEEDED(ss.site->GetSkipInfo(&type, &items)) && type == SPVST_SENTENCE && items > 0) {
                ss.skipSentences = items - 1;  // the current one is the first skipped
                ss.site->CompleteSkip(items);
                return false;
            }
            ss.site->CompleteSkip(0);  // backward skips are not supported
        }
        return true;
    }

    // Writes PCM in ~50 ms blocks, applying the live volume. False = stop.
    bool WritePcm(Session& ss, const std::int16_t* pcm, size_t count, double fragVolume) {
        constexpr size_t kBlock = kSampleRate / 20;
        std::vector<std::int16_t> buf;
        for (size_t pos = 0; pos < count; pos += kBlock) {
            if (!PollActions(ss)) return false;
            const size_t n = std::min(kBlock, count - pos);
            const double g = fragVolume * ss.siteVolume;
            buf.assign(pcm + pos, pcm + pos + n);
            if (g < 0.999)
                for (auto& s : buf) s = static_cast<std::int16_t>(std::lround(s * g));
            ULONG written = 0;
            const ULONG bytes = static_cast<ULONG>(n * kBytesPerSample);
            if (FAILED(ss.site->Write(buf.data(), bytes, &written))) { ss.aborted = true; return false; }
            ss.bytes += bytes;
        }
        return true;
    }

    void WriteSilence(Session& ss, ULONG ms) {
        std::vector<std::int16_t> z(static_cast<size_t>(ms) * kSampleRate / 1000, 0);
        WritePcm(ss, z.data(), z.size(), 1.0);
    }

    void Bookmark(Session& ss, const SPVTEXTFRAG* f) {
        std::wstring name(f->pTextStart, f->ulTextLen);
        AddEvent(ss, SPEI_TTS_BOOKMARK, ss.bytes, static_cast<WPARAM>(_wtol(name.c_str())),
                 reinterpret_cast<LPARAM>(name.c_str()), SPET_LPARAM_IS_STRING);  // SAPI copies the string
    }

    void SpeakText(Session& ss, const SPVTEXTFRAG* f, const wchar_t* text, size_t len, bool spelled) {
        const double fragVolume = std::min<ULONG>(f->State.Volume, 100) / 100.0;
        for (const Chunk& c : SplitSentences(text, len)) {
            if (ss.aborted) return;
            if (ss.skipSentences > 0) { --ss.skipSentences; continue; }
            if (!PollActions(ss)) {
                if (ss.aborted) return;
                continue;  // skip requested: drop this sentence
            }
            ntts::SynthParams prm = m_base;
            const int rate = Clamp10(f->State.RateAdj + ss.siteRate);
            const double tokenRate = prm.rate, tokenPitch = prm.pitch;
            prm.SetSapi5Rate(rate);
            prm.rate *= tokenRate;
            prm.SetSapi5Pitch(Clamp10(f->State.PitchAdj.MiddleAdj));
            prm.pitch *= tokenPitch;
            // RangeAdj -10..10 widens/narrows the melody
            prm.intonation *= std::pow(2.0, Clamp10(f->State.PitchAdj.RangeAdj) / 10.0);
            if (f->State.EmphAdj > 0) prm.accent *= 1.3;

            std::vector<std::int16_t> pcm;
            const std::string utf8 = ToUtf8(text + c.begin, c.len);
            if (!m_engine->Synthesize(utf8, prm, pcm) || pcm.empty()) continue;

            const ULONG srcOffset = spelled ? f->ulTextSrcOffset : f->ulTextSrcOffset + static_cast<ULONG>(c.begin);
            const ULONGLONG start = ss.bytes;
            AddEvent(ss, SPEI_SENTENCE_BOUNDARY, start, spelled ? f->ulTextLen : c.len, srcOffset);
            QueueWordEvents(ss, text + c.begin, c.len, srcOffset, spelled ? f->ulTextLen : 0, start,
                            pcm.size() * kBytesPerSample);
            if (!WritePcm(ss, pcm.data(), pcm.size(), fragVolume) && ss.aborted) return;
        }
    }

    // Word positions are estimated from syllable counts (the core does not yet
    // report word timings), good enough for highlighting and progress.
    void QueueWordEvents(Session& ss, const wchar_t* s, size_t n, ULONG srcOffset, ULONG spelledLen,
                         ULONGLONG start, ULONGLONG audioBytes) {
        if (!Wants(ss, SPEI_WORD_BOUNDARY)) return;
        const auto words = SplitWords(s, n);
        double total = 0;
        for (const auto& w : words) total += w.weight;
        if (total <= 0) return;
        double acc = 0;
        for (const auto& w : words) {
            ULONGLONG off = start + static_cast<ULONGLONG>(audioBytes * (acc / total));
            off -= off % kBytesPerSample;
            if (spelledLen) AddEvent(ss, SPEI_WORD_BOUNDARY, off, spelledLen, srcOffset);
            else AddEvent(ss, SPEI_WORD_BOUNDARY, off, w.len, srcOffset + static_cast<ULONG>(w.begin));
            acc += w.weight;
            if (spelledLen) break;
        }
    }

    std::atomic<long> m_ref{1};
    ISpObjectToken* m_token = nullptr;
    std::shared_ptr<const ntts::Engine> m_engine;
    ntts::SynthParams m_base;
};

// ------------------------------------------------------- class factory ----

class Factory final : public IClassFactory {
public:
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IClassFactory)) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { ++g_locks; return 2; }
    STDMETHODIMP_(ULONG) Release() override { --g_locks; return 1; }
    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        auto* v = new (std::nothrow) NikolaiVoice();
        if (!v) return E_OUTOFMEMORY;
        const HRESULT hr = v->QueryInterface(riid, ppv);
        v->Release();
        return hr;
    }
    STDMETHODIMP LockServer(BOOL lock) override {
        if (lock) ++g_locks; else --g_locks;
        return S_OK;
    }
};

Factory g_factory;

// ---------------------------------------------------------- registration ----

LONG SetStr(HKEY root, const std::wstring& sub, const wchar_t* name, const std::wstring& value) {
    HKEY k = nullptr;
    LONG r = RegCreateKeyExW(root, sub.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr);
    if (r != ERROR_SUCCESS) return r;
    r = RegSetValueExW(k, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                       static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
    return r;
}

HRESULT WriteDataPaths(const std::wstring& dataDir) {
    const std::wstring tok = kTokenKey;
    LONG r = SetStr(HKEY_LOCAL_MACHINE, tok, L"VoiceData", dataDir + L"\\nicolai16.dat");
    if (r == ERROR_SUCCESS) r = SetStr(HKEY_LOCAL_MACHINE, tok, L"ExceptionDict", dataDir + L"\\exc_rus.txt");
    if (r == ERROR_SUCCESS) r = SetStr(HKEY_LOCAL_MACHINE, tok, L"AbbrevDict", dataDir + L"\\abb_rus.txt");
    return HRESULT_FROM_WIN32(r);
}

HRESULT Register() {
    const std::wstring clsidKey = std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + kCLSID_NikolaiTTS_Str;
    const std::wstring name = L"Nikolai (ELAN rebuild) Russian";
    LONG r = SetStr(HKEY_LOCAL_MACHINE, clsidKey, nullptr, L"Nikolai TTS rebuild SAPI5 engine");
    if (r == ERROR_SUCCESS) r = SetStr(HKEY_LOCAL_MACHINE, clsidKey + L"\\InprocServer32", nullptr, ModulePath());
    if (r == ERROR_SUCCESS) r = SetStr(HKEY_LOCAL_MACHINE, clsidKey + L"\\InprocServer32", L"ThreadingModel", L"Both");
    if (r != ERROR_SUCCESS) return HRESULT_FROM_WIN32(r);

    const std::wstring tok = kTokenKey;
    r = SetStr(HKEY_LOCAL_MACHINE, tok, nullptr, name);
    if (r == ERROR_SUCCESS) r = SetStr(HKEY_LOCAL_MACHINE, tok, L"419", name);
    if (r == ERROR_SUCCESS) r = SetStr(HKEY_LOCAL_MACHINE, tok, L"CLSID", kCLSID_NikolaiTTS_Str);
    const std::wstring attr = tok + L"\\Attributes";
    if (r == ERROR_SUCCESS) r = SetStr(HKEY_LOCAL_MACHINE, attr, L"Language", L"419");
    if (r == ERROR_SUCCESS) r = SetStr(HKEY_LOCAL_MACHINE, attr, L"Gender", L"Male");
    if (r == ERROR_SUCCESS) r = SetStr(HKEY_LOCAL_MACHINE, attr, L"Age", L"Adult");
    if (r == ERROR_SUCCESS) r = SetStr(HKEY_LOCAL_MACHINE, attr, L"Name", L"Nikolai Rebuild");
    if (r == ERROR_SUCCESS) r = SetStr(HKEY_LOCAL_MACHINE, attr, L"Vendor", L"Nikolai TTS rebuild");
    if (r != ERROR_SUCCESS) return HRESULT_FROM_WIN32(r);
    return WriteDataPaths(FindDataDir());
}

HRESULT Unregister() {
    const std::wstring clsidKey = std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + kCLSID_NikolaiTTS_Str;
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, clsidKey.c_str());
    RegDeleteKeyW(HKEY_LOCAL_MACHINE, clsidKey.c_str());
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, kTokenKey);
    RegDeleteKeyW(HKEY_LOCAL_MACHINE, kTokenKey);
    return S_OK;
}

} // namespace

// ------------------------------------------------------------- exports ----

extern "C" BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = inst;
        DisableThreadLibraryCalls(inst);
    }
    return TRUE;
}

extern "C" HRESULT STDAPICALLTYPE DllGetClassObject(REFCLSID clsid, REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (!IsEqualCLSID(clsid, kCLSID_NikolaiTTS)) return CLASS_E_CLASSNOTAVAILABLE;
    return g_factory.QueryInterface(riid, ppv);
}

extern "C" HRESULT STDAPICALLTYPE DllCanUnloadNow() {
    return (g_objects == 0 && g_locks == 0) ? S_OK : S_FALSE;
}

extern "C" HRESULT STDAPICALLTYPE DllRegisterServer() { return Register(); }
extern "C" HRESULT STDAPICALLTYPE DllUnregisterServer() { return Unregister(); }

// regsvr32 /i:"C:\voice\data" nikolai_sapi5.dll — registers and points the
// token at that folder (nicolai16.dat, exc_rus.txt, abb_rus.txt).
extern "C" HRESULT STDAPICALLTYPE DllInstall(BOOL install, LPCWSTR cmdLine) {
    if (!install) return Unregister();
    if (cmdLine && *cmdLine) {
        std::wstring dir = cmdLine;
        while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/' || dir.back() == L'"')) dir.pop_back();
        if (!dir.empty() && dir.front() == L'"') dir.erase(0, 1);
        return WriteDataPaths(FullPath(dir));
    }
    return S_OK;
}
