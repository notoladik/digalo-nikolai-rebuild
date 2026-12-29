#define NOMINMAX
#include <windows.h>
#include <sapi.h>
#include <sapiddk.h>
#include <sphelper.h>

#include <cstdio>
#include <cstring>
#include <cwchar>
#include <vector>

namespace {

constexpr const wchar_t* kElanInstallDir = L"C:\\Program Files (x86)\\Elan";
constexpr const wchar_t* kOriginalClsid =
    L"{97C64D6B-4F2E-4EBA-8272-21780A562176}";
constexpr const wchar_t* kTokenIds[] = {
    L"HKEY_CURRENT_USER\\Software\\Microsoft\\Speech\\Voices\\Tokens\\ELAN_Nikolai_Original",
    L"HKEY_CURRENT_USER\\Software\\WOW6432Node\\Microsoft\\Speech\\Voices\\Tokens\\ELAN_Nikolai_Original",
};

[[noreturn]] LONG WINAPI CrashFilter(EXCEPTION_POINTERS* exception) {
    const auto code = exception && exception->ExceptionRecord
        ? exception->ExceptionRecord->ExceptionCode : 0u;
    const auto address = exception && exception->ExceptionRecord
        ? exception->ExceptionRecord->ExceptionAddress : nullptr;
    std::fprintf(stderr, "native exception: code=0x%08lX address=%p\n",
                 static_cast<unsigned long>(code), address);
    HMODULE faultModule = nullptr;
    if (address && GetModuleHandleExA(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCSTR>(address), &faultModule)) {
        char modulePath[MAX_PATH]{};
        const DWORD length = GetModuleFileNameA(faultModule, modulePath, MAX_PATH);
        const auto base = reinterpret_cast<ULONG_PTR>(faultModule);
        const auto fault = reinterpret_cast<ULONG_PTR>(address);
        if (length != 0) {
            std::fprintf(stderr, "fault module: %s + 0x%Ix\n", modulePath,
                         static_cast<size_t>(fault - base));
        }
    } else {
        std::fprintf(stderr, "fault module: unresolved\n");
    }
    std::fflush(stderr);
    ExitProcess(1);
}

class CaptureSite final : public ISpTTSEngineSite {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (riid == IID_IUnknown || riid == IID_ISpEventSink ||
            riid == __uuidof(ISpTTSEngineSite)) {
            *object = static_cast<ISpTTSEngineSite*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(InterlockedIncrement(&refCount_));
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG result = static_cast<ULONG>(InterlockedDecrement(&refCount_));
        if (result == 0) delete this;
        return result;
    }

    HRESULT STDMETHODCALLTYPE AddEvents(const SPEVENT*, ULONG) override { return S_OK; }

    HRESULT STDMETHODCALLTYPE GetEventInterest(ULONGLONG* interest) override {
        if (!interest) return E_POINTER;
        *interest = 0;
        return S_OK;
    }

    DWORD STDMETHODCALLTYPE GetActions() override { return 0; }

    HRESULT STDMETHODCALLTYPE Write(const void* buffer, ULONG bytes, ULONG* written) override {
        if (!written) return E_POINTER;
        *written = 0;
        if (!buffer && bytes != 0) return E_POINTER;
        if (bytes != 0) {
            const auto* begin = static_cast<const BYTE*>(buffer);
            pcm_.insert(pcm_.end(), begin, begin + bytes);
        }
        *written = bytes;
        std::fprintf(stderr, "site.Write: %lu bytes (total=%zu)\n",
                     static_cast<unsigned long>(bytes), pcm_.size());
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetRate(long* rate) override {
        if (!rate) return E_POINTER;
        *rate = 0;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetVolume(USHORT* volume) override {
        if (!volume) return E_POINTER;
        *volume = 100;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetSkipInfo(SPVSKIPTYPE* type, long* count) override {
        if (!type || !count) return E_POINTER;
        *type = static_cast<SPVSKIPTYPE>(0);
        *count = 0;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE CompleteSkip(long) override { return S_OK; }

    const std::vector<BYTE>& pcm() const { return pcm_; }

private:
    volatile LONG refCount_ = 1;
    std::vector<BYTE> pcm_;
};

bool WriteWave(const wchar_t* path, const std::vector<BYTE>& pcm,
               const WAVEFORMATEX& format) {
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;

    struct WaveHeader {
        char riff[4]; DWORD riffSize; char wave[4];
        char fmt[4]; DWORD fmtSize; WORD format; WORD channels;
        DWORD sampleRate; DWORD byteRate; WORD blockAlign; WORD bits;
        char data[4]; DWORD dataSize;
    } header{};
    std::memcpy(header.riff, "RIFF", 4);
    std::memcpy(header.wave, "WAVE", 4);
    std::memcpy(header.fmt, "fmt ", 4);
    std::memcpy(header.data, "data", 4);
    header.riffSize = 36 + static_cast<DWORD>(pcm.size());
    header.fmtSize = 16;
    header.format = WAVE_FORMAT_PCM;
    header.channels = format.nChannels;
    header.sampleRate = format.nSamplesPerSec;
    header.byteRate = format.nAvgBytesPerSec;
    header.blockAlign = format.nBlockAlign;
    header.bits = format.wBitsPerSample;
    header.dataSize = static_cast<DWORD>(pcm.size());

    DWORD written = 0;
    const bool ok = WriteFile(file, &header, sizeof(header), &written, nullptr) &&
                    written == sizeof(header) &&
                    (pcm.empty() || (WriteFile(file, pcm.data(), static_cast<DWORD>(pcm.size()),
                                                &written, nullptr) &&
                                     written == pcm.size()));
    CloseHandle(file);
    return ok;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc != 3) {
        std::fwprintf(stderr, L"usage: original_engine_direct_probe <output.wav> <text>\n");
        return 2;
    }
    SetUnhandledExceptionFilter(CrashFilter);

    const HRESULT initHr = CoInitialize(nullptr);
    if (FAILED(initHr)) return 1;

    if (!SetDllDirectoryW(kElanInstallDir) || !SetCurrentDirectoryW(kElanInstallDir)) {
        std::fprintf(stderr, "cannot establish ELAN DLL search/working directory: %lu\n",
                     GetLastError());
        return 1;
    }

    HMODULE module = LoadLibraryW(L"C:\\Program Files (x86)\\Elan\\ettsengines5.dll");
    if (!module) {
        std::fprintf(stderr, "LoadLibrary failed: %lu\n", GetLastError());
        CoUninitialize();
        return 1;
    }

    using GetClassObject = HRESULT (STDAPICALLTYPE*)(REFCLSID, REFIID, void**);
    const auto getClassObject = reinterpret_cast<GetClassObject>(
        GetProcAddress(module, "DllGetClassObject"));
    if (!getClassObject) return 1;

    CLSID clsid{};
    if (FAILED(CLSIDFromString(kOriginalClsid, &clsid))) return 1;
    CComPtr<IClassFactory> factory;
    HRESULT hr = getClassObject(clsid, IID_IClassFactory,
                                reinterpret_cast<void**>(&factory));
    std::fprintf(stderr, "DllGetClassObject: 0x%08X\n", static_cast<unsigned>(hr));
    if (FAILED(hr)) return 1;

    CComPtr<ISpTTSEngine> engine;
    hr = factory->CreateInstance(nullptr, __uuidof(ISpTTSEngine),
                                 reinterpret_cast<void**>(&engine));
    std::fprintf(stderr, "CreateInstance: 0x%08X\n", static_cast<unsigned>(hr));
    if (FAILED(hr)) return 1;

    CComPtr<ISpObjectToken> token;
    for (const auto* id : kTokenIds) {
        if (SUCCEEDED(SpGetTokenFromId(id, &token)) && token) break;
    }
    if (!token) {
        std::fprintf(stderr, "original per-user token not found\n");
        return 1;
    }
    CSpDynamicString tokenClsid;
    token->GetStringValue(L"CLSID", &tokenClsid);
    char tokenClsidAnsi[64]{};
    if (tokenClsid && WideCharToMultiByte(CP_ACP, 0, tokenClsid.m_psz, -1,
                                          tokenClsidAnsi, sizeof(tokenClsidAnsi),
                                          nullptr, nullptr) == 0) {
        std::strcpy(tokenClsidAnsi, "<conversion failed>");
    }
    std::fprintf(stderr, "token CLSID: %s\n",
                 tokenClsid ? tokenClsidAnsi : "<missing>");
    if (!tokenClsid || _wcsicmp(tokenClsid.m_psz, kOriginalClsid) != 0) {
        std::fprintf(stderr, "selected token does not point to the original adapter\n");
        return 1;
    }

    CComPtr<ISpObjectWithToken> objectWithToken;
    hr = engine->QueryInterface(__uuidof(ISpObjectWithToken),
                                reinterpret_cast<void**>(&objectWithToken));
    std::fprintf(stderr, "QI ISpObjectWithToken: 0x%08X\n", static_cast<unsigned>(hr));
    if (FAILED(hr)) return 1;
    hr = objectWithToken->SetObjectToken(token);
    std::fprintf(stderr, "SetObjectToken: 0x%08X\n", static_cast<unsigned>(hr));
    if (FAILED(hr)) return 1;

    const wchar_t* text = argv[2];
    SPVTEXTFRAG fragment{};
    fragment.State.eAction = SPVA_Speak;
    fragment.State.LangID = 0x0419;
    fragment.State.Volume = 100;
    fragment.pTextStart = text;
    fragment.ulTextLen = static_cast<ULONG>(std::wcslen(text));

    WAVEFORMATEX requestedFormat{};
    requestedFormat.wFormatTag = WAVE_FORMAT_PCM;
    requestedFormat.nChannels = 1;
    requestedFormat.nSamplesPerSec = 16000;
    requestedFormat.wBitsPerSample = 16;
    requestedFormat.nBlockAlign = 2;
    requestedFormat.nAvgBytesPerSec = 32000;

    GUID targetFormatId = SPDFID_WaveFormatEx;
    GUID actualFormatId{};
    WAVEFORMATEX* actualFormat = nullptr;
    hr = engine->GetOutputFormat(&targetFormatId, &requestedFormat, &actualFormatId,
                                 &actualFormat);
    std::fprintf(stderr, "GetOutputFormat: 0x%08X", static_cast<unsigned>(hr));
    if (SUCCEEDED(hr) && actualFormat) {
        std::fprintf(stderr, " tag=%u channels=%u rate=%lu bits=%u align=%u\n",
                     actualFormat->wFormatTag, actualFormat->nChannels,
                     static_cast<unsigned long>(actualFormat->nSamplesPerSec),
                     actualFormat->wBitsPerSample, actualFormat->nBlockAlign);
    } else {
        std::fprintf(stderr, " output format unavailable\n");
    }
    if (FAILED(hr) || !actualFormat || actualFormatId != SPDFID_WaveFormatEx ||
        actualFormat->wFormatTag != WAVE_FORMAT_PCM) {
        CoTaskMemFree(actualFormat);
        return 1;
    }

    auto* site = new CaptureSite();
    hr = engine->Speak(0, actualFormatId, actualFormat, &fragment, site);
    const auto captured = site->pcm().size();
    std::fprintf(stderr, "ISpTTSEngine::Speak: 0x%08X captured=%zu bytes\n",
                 static_cast<unsigned>(hr), captured);
    const bool waveOk = WriteWave(argv[1], site->pcm(), *actualFormat);
    std::fprintf(stderr, "write WAV: %s\n", waveOk ? "ok" : "failed");
    site->Release();
    CoTaskMemFree(actualFormat);
    return SUCCEEDED(hr) && waveOk && captured != 0 ? 0 : 1;
}
