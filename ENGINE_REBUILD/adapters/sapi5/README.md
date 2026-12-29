# SAPI5 voice: `nikolai_sapi5.dll`

COM in-process server implementing `ISpTTSEngine` + `ISpObjectWithToken`
over `core/tts`. Shows up in SAPI5 applications as
**"Nikolai (ELAN rebuild) Russian"** and has its own CLSID
`{CBA29AF7-4A43-4AEF-A9D6-236507D030C9}` and token `NikolaiRebuild`, so it
can coexist with the original ELAN engine.

## Build

Visual Studio (Developer PowerShell), from the archive root:

```powershell
cmake -S ENGINE_REBUILD -B build-x64 -A x64
cmake --build build-x64 --config Release --target nikolai_sapi5 nikolai_sapi5_test nikolai_tts_cli
cmake -S ENGINE_REBUILD -B build-x86 -A Win32
cmake --build build-x86 --config Release --target nikolai_sapi5 nikolai_sapi5_test
```

Or `ENGINE_REBUILD\build_windows.ps1` (both architectures, optional
`-Register`). MSVC uses the SDK's `<sapiddk.h>`; MinGW uses the minimal
declarations in `sapi_ddk_min.h`. From Linux:
`cmake -S ENGINE_REBUILD -B bw -DCMAKE_TOOLCHAIN_FILE=ENGINE_REBUILD/cmake/mingw-x86_64.cmake`
(or `mingw-i686.cmake`).

## Install (elevated prompt)

```bat
:: 64-bit applications
regsvr32 /i:"C:\path\to\Elan" build-x64\adapters\sapi5\Release\nikolai_sapi5.dll
:: 32-bit applications (Balabolka x86, old readers) on 64-bit Windows
C:\Windows\SysWOW64\regsvr32 /i:"C:\path\to\Elan" build-x86\adapters\sapi5\Release\nikolai_sapi5.dll
```

`/i:"folder"` points the voice at `nicolai16.dat`, `exc_rus.txt` and
`abb_rus.txt` in that folder. Without it the DLL looks next to itself, in an
`Elan` subfolder, and in `Elan` folders up to four levels above (so a build
inside the source tree finds `Elan/` automatically).
Remove: `regsvr32 /u nikolai_sapi5.dll`.

Token values (`HKLM\SOFTWARE\Microsoft\Speech\Voices\Tokens\NikolaiRebuild`):

| Value | Meaning |
|---|---|
| `VoiceData`, `ExceptionDict`, `AbbrevDict` | data file paths |
| `Rate`, `Pitch`, `Intonation`, `Accent` (optional, REG_SZ numbers) | base multipliers on top of SAPI settings, e.g. `Rate=1.1` |

## Test

```bat
nikolai_sapi5_test list
nikolai_sapi5_test voice  "Привет, это Николай." out.wav
nikolai_sapi5_test voice  "Быстрее." fast.wav 5
nikolai_sapi5_test direct @text_utf8.txt out.wav
```

`voice` goes through the real SAPI (`ISpVoice` → token → DLL → WAV file);
`direct` creates the engine object itself and prints the events it raises.

## What is supported

- 16 kHz / 16-bit / mono output (SAPI converts for the application).
- Rate: fragment `RateAdj` + `ISpVoice::SetRate`, -10..10, 3^(r/10);
  pitch `MiddleAdj` = semitones, `RangeAdj` widens/narrows the melody,
  `<emph>` raises word accents; volume = fragment volume × `SetVolume`.
- Live changes during speech: abort, rate, volume (polled every 50 ms of
  audio), skip forward by sentences.
- `<silence>`, `<bookmark>` (SPEI_TTS_BOOKMARK), `<spell>`.
- Events: SPEI_SENTENCE_BOUNDARY (exact positions), SPEI_WORD_BOUNDARY
  (text position exact, timing estimated from syllable counts — the core does
  not report word timings yet).
- Text is split into sentences (end punctuation + capital letter/digit, or a
  line break) and synthesized one by one, so speech starts quickly.
- SAPI4 `\Spd=…\` tags are **off** here: in SAPI5 a backslash is plain text.

Not yet: `<pron>` phonemes (SAPI phone ids, the text is spoken instead),
backward skip, SAPI lexicon, Speech_OneCore registration (modern UWP apps).

## Checked

Cross-compiled with MinGW-w64 (x86 and x64). The x64 build was run under
Wine 10: `regsvr32 /i:...` registered it, `list` shows the voice, `direct`
synthesized 15.4 s of speech with sentence/word events, rate +5 gave 9.4 s
(3^0.5 = 1.73x), whisper recognised the text. Wine's `SpStream::BindToFile`
is not implemented, so `voice` mode (real ISpVoice) and the x86 build are
**not verified yet** — run them on Windows.
