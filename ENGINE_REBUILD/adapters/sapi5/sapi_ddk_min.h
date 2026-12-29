#pragma once
// Engine-side SAPI 5 declarations (ISpTTSEngine / ISpTTSEngineSite).
// The Windows SDK ships them in <sapiddk.h>; MinGW-w64 has only <sapi.h>,
// so the minimal subset used by this adapter is declared here. The layouts
// and IIDs follow the SAPI 5.1 DDK.

#include <windows.h>
#include <sapi.h>

#if defined(__has_include)
#if __has_include(<sapiddk.h>)
#include <sapiddk.h>
#define NTTS_HAVE_SAPIDDK 1
#endif
#endif

#ifndef NTTS_HAVE_SAPIDDK

typedef enum SPVESACTIONS {
    SPVES_CONTINUE = 0,
    SPVES_ABORT = 1 << 0,
    SPVES_SKIP = 1 << 1,
    SPVES_RATE = 1 << 2,
    SPVES_VOLUME = 1 << 3
} SPVESACTIONS;

typedef enum SPVSKIPTYPE { SPVST_SENTENCE = 1 << 0 } SPVSKIPTYPE;

typedef struct SPVTEXTFRAG {
    struct SPVTEXTFRAG* pNext;
    SPVSTATE State;
    LPCWSTR pTextStart;
    ULONG ulTextLen;
    ULONG ulTextSrcOffset;
} SPVTEXTFRAG;

struct ISpTTSEngineSite : public ISpEventSink {
    virtual DWORD STDMETHODCALLTYPE GetActions(void) = 0;
    virtual HRESULT STDMETHODCALLTYPE Write(const void* pBuff, ULONG cb, ULONG* pcbWritten) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetRate(long* pRateAdjust) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetVolume(USHORT* pusVolume) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetSkipInfo(SPVSKIPTYPE* peType, long* plNumItems) = 0;
    virtual HRESULT STDMETHODCALLTYPE CompleteSkip(long ulNumSkipped) = 0;
};

struct ISpTTSEngine : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Speak(DWORD dwSpeakFlags, REFGUID rguidFormatId,
                                            const WAVEFORMATEX* pWaveFormatEx,
                                            const SPVTEXTFRAG* pTextFragList,
                                            ISpTTSEngineSite* pOutputSite) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetOutputFormat(const GUID* pTargetFmtId,
                                                      const WAVEFORMATEX* pTargetWaveFormatEx,
                                                      GUID* pOutputFormatId,
                                                      WAVEFORMATEX** ppCoMemOutputWaveFormatEx) = 0;
};

#endif // NTTS_HAVE_SAPIDDK

#ifndef SPERR_UNINITIALIZED  // <sperror.h>
#define SPERR_UNINITIALIZED MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF, 0x5001)
#endif

namespace ntts_sapi {
// {A74D7C8E-4CC5-4F2F-A6EB-804DEE18500E}
static const IID kIID_ISpTTSEngine = {0xA74D7C8E, 0x4CC5, 0x4F2F, {0xA6, 0xEB, 0x80, 0x4D, 0xEE, 0x18, 0x50, 0x0E}};
// {5B559F40-E952-11D2-BB91-00C04F8EE6C0}
static const IID kIID_ISpObjectWithToken = {0x5B559F40, 0xE952, 0x11D2, {0xBB, 0x91, 0x00, 0xC0, 0x4F, 0x8E, 0xE6, 0xC0}};
// {C31ADBAE-527F-4FF5-A230-F62BB61FF70C}
static const GUID kSPDFID_WaveFormatEx = {0xC31ADBAE, 0x527F, 0x4FF5, {0xA2, 0x30, 0xF6, 0x2B, 0xB6, 0x1F, 0xF7, 0x0C}};
// {7CEEF9F9-3D13-11D2-9EE7-00C04F797396}
static const GUID kSPDFID_Text = {0x7CEEF9F9, 0x3D13, 0x11D2, {0x9E, 0xE7, 0x00, 0xC0, 0x4F, 0x79, 0x73, 0x96}};

// Nikolai rebuild voice. A new CLSID, so it can coexist with the original
// ELAN SAPI5 engine. {CBA29AF7-4A43-4AEF-A9D6-236507D030C9}
static const CLSID kCLSID_NikolaiTTS = {0xCBA29AF7, 0x4A43, 0x4AEF, {0xA9, 0xD6, 0x23, 0x65, 0x07, 0xD0, 0x30, 0xC9}};
static const wchar_t kCLSID_NikolaiTTS_Str[] = L"{CBA29AF7-4A43-4AEF-A9D6-236507D030C9}";
static const wchar_t kTokenKey[] = L"SOFTWARE\\Microsoft\\Speech\\Voices\\Tokens\\NikolaiRebuild";
} // namespace ntts_sapi
