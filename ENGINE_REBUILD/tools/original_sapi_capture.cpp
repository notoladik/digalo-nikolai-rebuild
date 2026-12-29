#define NOMINMAX
#include <windows.h>
#include <sapi.h>
#include <sphelper.h>

#include <cstdio>
#include <cwchar>

namespace {

constexpr const wchar_t* kOriginalSapiClsid =
    L"{97C64D6B-4F2E-4EBA-8272-21780A562176}";

LONG WINAPI CrashFilter(EXCEPTION_POINTERS* exception) {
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
    return EXCEPTION_EXECUTE_HANDLER;
}

}

int wmain(int argc, wchar_t** argv) {
    if (argc != 3) {
        std::fwprintf(stderr, L"usage: original_sapi_capture <output.wav> <text>\n");
        return 2;
    }

    SetUnhandledExceptionFilter(CrashFilter);
    HRESULT hr = CoInitialize(nullptr);
    if (FAILED(hr)) return 1;

    CComPtr<ISpVoice> voice;
    CComPtr<ISpObjectTokenCategory> category;
    CComPtr<IEnumSpObjectTokens> enumerator;
    CComPtr<ISpObjectToken> selected;
    CComPtr<ISpStream> stream;
    const auto cleanup = [&]() {
        stream.Release();
        selected.Release();
        enumerator.Release();
        category.Release();
        voice.Release();
        CoUninitialize();
    };
    hr = voice.CoCreateInstance(CLSID_SpVoice);
    if (FAILED(hr)) {
        std::fprintf(stderr, "SpVoice failed: 0x%08X\n", static_cast<unsigned>(hr));
        cleanup();
        return 1;
    }

    hr = SpGetCategoryFromId(SPCAT_VOICES, &category);
    if (FAILED(hr)) {
        std::fprintf(stderr, "voice category failed: 0x%08X\n", static_cast<unsigned>(hr));
        cleanup();
        return 1;
    }

    hr = category->EnumTokens(nullptr, nullptr, &enumerator);
    if (FAILED(hr)) {
        std::fprintf(stderr, "voice enumeration failed: 0x%08X\n", static_cast<unsigned>(hr));
        cleanup();
        return 1;
    }

    while (true) {
        CComPtr<ISpObjectToken> candidate;
        ULONG fetched = 0;
        hr = enumerator->Next(1, &candidate, &fetched);
        if (hr != S_OK || fetched != 1) break;
        CSpDynamicString description;
        if (FAILED(SpGetDescription(candidate, &description)) || !description) continue;
        CSpDynamicString clsid;
        if (FAILED(candidate->GetStringValue(L"CLSID", &clsid)) || !clsid) {
            std::wprintf(L"candidate: %s / CLSID=<missing>\n", description.m_psz);
            continue;
        }
        // Accept the optional per-user repair token too; it deliberately has
        // a suffix so it cannot be confused with the machine token that is
        // currently mapped to the rewrite.
        if (std::wcsstr(description.m_psz, L"ELAN TTS Russian (Nicolai 16Khz)") != nullptr) {
            std::wprintf(L"Nicolai token: %s / CLSID=%s\n", description.m_psz, clsid.m_psz);
            if (_wcsicmp(clsid.m_psz, kOriginalSapiClsid) == 0) {
                selected = candidate;
                std::wprintf(L"selected original ELAN SAPI5 adapter: %s\n", clsid.m_psz);
            } else {
                std::fwprintf(stderr,
                              L"Nicolai description is mapped to a non-original CLSID; "
                              L"refusing to call it.\n");
            }
        }
    }
    if (!selected) {
        // Some Windows builds do not merge the 32-bit HKCU voice view into
        // the category enumerator.  Try the two explicit token IDs as a
        // read-only fallback before reporting that the repair is absent.
        const wchar_t* tokenIds[] = {
            L"HKEY_CURRENT_USER\\Software\\Microsoft\\Speech\\Voices\\Tokens\\ELAN_Nikolai_Original",
            L"HKEY_CURRENT_USER\\Software\\WOW6432Node\\Microsoft\\Speech\\Voices\\Tokens\\ELAN_Nikolai_Original",
        };
        for (const auto* tokenId : tokenIds) {
            CComPtr<ISpObjectToken> direct;
            if (SUCCEEDED(SpGetTokenFromId(tokenId, &direct)) && direct) {
                CSpDynamicString directClsid;
                if (SUCCEEDED(direct->GetStringValue(L"CLSID", &directClsid)) && directClsid &&
                    _wcsicmp(directClsid.m_psz, kOriginalSapiClsid) == 0) {
                    selected = direct;
                    std::wprintf(L"selected original token by direct ID: %s\n", tokenId);
                    break;
                }
            }
        }
    }
    if (!selected) {
        std::fprintf(stderr,
                     "original ELAN SAPI5 token not found; expected CLSID "
                     "{97C64D6B-4F2E-4EBA-8272-21780A562176}\n");
        cleanup();
        return 1;
    }

    hr = voice->SetVoice(selected);
    std::fprintf(stderr, "SetVoice: 0x%08X\n", static_cast<unsigned>(hr));
    if (FAILED(hr)) {
        std::fprintf(stderr, "SetVoice failed: 0x%08X\n", static_cast<unsigned>(hr));
        cleanup();
        return 1;
    }

    // The original adapter reads SamplesPerSec with ISpDataKey::GetDWORD.
    // Print the value that the selected token exposes so a stale REG_SZ token
    // cannot be mistaken for a working configuration.
    CComPtr<ISpDataKey> attributes;
    ULONG samplesPerSec = 0;
    const HRESULT attributesHr = selected->OpenKey(L"Attributes", &attributes);
    const HRESULT samplesHr = SUCCEEDED(attributesHr)
        ? attributes->GetDWORD(L"SamplesPerSec", &samplesPerSec)
        : attributesHr;
    std::fprintf(stderr, "Attributes.OpenKey: 0x%08X SamplesPerSec.GetDWORD: 0x%08X value=%lu\n",
                 static_cast<unsigned>(attributesHr), static_cast<unsigned>(samplesHr),
                 static_cast<unsigned long>(samplesPerSec));

    CSpStreamFormat format;
    format.AssignFormat(SPSF_16kHz16BitMono);
    hr = SPBindToFile(argv[1], SPFM_CREATE_ALWAYS, &stream, &format.FormatId(),
                      format.WaveFormatExPtr(), SPFEI_ALL_EVENTS);
    if (FAILED(hr)) {
        std::fprintf(stderr, "SPBindToFile failed: 0x%08X\n", static_cast<unsigned>(hr));
        cleanup();
        return 1;
    }

    hr = voice->SetOutput(stream, FALSE);
    std::fprintf(stderr, "SetOutput: 0x%08X\n", static_cast<unsigned>(hr));
    if (FAILED(hr)) {
        std::fprintf(stderr, "SetOutput failed: 0x%08X\n", static_cast<unsigned>(hr));
        cleanup();
        return 1;
    }

    hr = voice->Speak(argv[2], SPF_DEFAULT, nullptr);
    std::fprintf(stderr, "Speak: 0x%08X\n", static_cast<unsigned>(hr));
    if (SUCCEEDED(hr)) {
        hr = voice->WaitUntilDone(INFINITE);
        std::fprintf(stderr, "WaitUntilDone: 0x%08X\n", static_cast<unsigned>(hr));
    }
    const int result = SUCCEEDED(hr) ? 0 : 1;
    cleanup();
    return result;
}
