# AGENTS.md — Digalo Nikolai Project Handoff Guide

Quick orientation for AI coding assistants working in `D:\странные проекты\DIGALO NIKOLAI`.

## 1. Environment & Shell Rules (CRITICAL)
- **Python executable:** Always use `C:\Users\oladik\AppData\Local\Programs\Python\Python310\python.exe`.
  - Default `python` in `PATH` may point to MSYS2/devkitPro Python lacking `numpy`/`scipy`.
- **CMake / Compiler:** Visual Studio 2022 Community CMake:
  - `C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe`
  - Both **x64** (`ENGINE_REBUILD\build-x64`) and **x86** (`ENGINE_REBUILD\build-x86`) use MSVC C++17 with `/MT` static CRT and `/utf-8`.
- **Shell:** Windows PowerShell 5.1 — chain commands with `;` (NOT `&&`). Put non-trivial Python scripts in files rather than inline `-c` strings.
- **Read-only / Do-Not-Touch Paths:**
  - `Elan/` (original ELAN `mtsyc32.dll`, `exc_rus.txt`, `abb_rus.txt`, etc.)
  - `VOICE_DATA/` (original `nicolai16.dat`)
  - `DECOMPILED_SOURCES/` (Ghidra C decompilations of `mtsyc32.dll`, `ettsengines5.dll`, etc.)
  - `Digalo 2000 Russian/` (original legacy Digalo installer/files)
  - `Привеееет. Аааааа. Ссссс. Ррррр. Ну лаааадно.wav` (user's original reference recording; mirrored in `docs/reference_audio/orig_stretch_ref.wav`)

## 2. Project Layout & Sync Map
- **`ENGINE_REBUILD/`** — Primary clean-room C++17 TTS engine:
  - `core/` — Low-level STAD container, resource manifest, AXM index, SEG pitch-mark packet decoder, A-law 16 kHz decoder (`nikolai_rebuild_core`).
  - `core/tts/` — Full Russian TTS pipeline (`nikolai_tts`):
    - `unit_db.h/cpp` — 66-phone DSC diphone DB (`2,665` units) + epoch `Frame{pos, len, period}` loader.
    - `rusvox_morph.h/cpp` — Native `nicolai16.dat` STAD `SLOT0` morphological reader: `d.dat`/`d.ind` (63,294 stems), `f1/f2.dat`, `non_verb1/2.flx`, `vverb1/2.flx`, `types.num`, `tr_file1/2.lst` (349 rules), `digit1..4.ini`.
    - `lexicon.h/cpp` — `exc_rus.txt` + `RusvoxMorph` context homograph disambiguation + safe unambiguous `ё` recovery.
    - `normalizer.h/cpp` — `abb_rus.txt`, 6-case numeral/date declensions, acronyms (`СССР`, `ФСБ`, `МЧС`, `РФ`) vs expressive repeats (`ссссс`, `ССССС`, `ррррр`), punctuation & emoticon breaks (`)))`, `(((`, `~`).
    - `phonetizer.h/cpp` — Russian G2P targeting the 66 DSC phones (`FUN_10213150` + `FUN_102277c0`), palatalization, regressive voicing (including `C/CH/SC/X`), expressive vowel/consonant stretching & plosive stutter.
    - `synth.h/cpp` — Original ELAN `rusvox` prosody (`Classic`: `IK[1..13]`, `duration.par`, `wordstr.par`, `physical.int`, `BaseF0=83 Hz`, `Band=0.95`, `cVar9=-10`) + `Modern` mode + Hann TD-PSOLA.
    - `nikolai_tts.h/cpp` — Orchestration, clitic grouping (`tr_file1`), `IK[1..13]` selector (`FUN_10215de0`), inline SAPI4 (`\Spd=`, `\Pit=`, `\Pau=`) & ELAN (`\absspeed{}`, `\abspitch{}`) tags, C API.
  - `apps/nikolai_tts_cli.cpp` — Standalone CLI (`nikolai_tts_cli.exe`).
  - `adapters/sapi5/` — Native Windows SAPI5 voice COM DLL (`nikolai_sapi5.dll` x64 & x86) + `nikolai_sapi5_test.exe`.
  - `tools/regression_test.py` — End-to-end verification suite (speed, F0, morphology, IK, acronyms, x64=x86).
  - `scripts/` — Build & SAPI registration `.ps1`/`.reg` helper scripts.
  - `samples/` — Current ear-verified reference WAV renders.
- **`dist/`** — Portable release staging (`x64/`, `x86/`, dictionaries) kept in sync after engine rebuilds.
- **`nikolai_studio.py` + `Запустить Nikolai Studio.bat`** — Tkinter GUI test studio powered by `ENGINE_REBUILD` CLI.
- **`DISCORD_USERBOT/`** — Discord userbot integration (`tts_engine.py` uses `nikolai_tts_cli.exe` for Nikolai and `rozmovlyalka_engine.py` for Rozmovlyalka).
- **`archive/`** — Archived legacy experiments (`AI_EXPERIMENTS`, `ENGINE_SAPI5_REWRITE`, `BACKUP_PREVIOUS_STAGE`, `samples_v4..v8`, old builds). Never develop there.

## 3. Reverse-Engineered Ground Truth (`mtsyc32.dll` + `nicolai16.dat`)
Do not contradict these binary-verified facts (see `docs/REVERSE_ENGINEERING.md` for full tables):
- **STAD `SLOT0` base = `0x18`**:
  - `f1.dat` `+0x410`, `f2.dat` `+0xc29c`, `non_verb1/2.flx` `+0x1c4c4`/`+0x1ee10`, `vverb1/2.flx` `+0x1f210`/`+0x2c7d8`, `types.num` `+0x2cbd8`, `duration.par` `+0x2da38` (66 phones), `digit1..4.ini` `+0x2dccc..+0x50687`, `physical.int` `+0x50688` (`IK[1..13]`, 42 B/record), `tr_file1/2.lst` `+0x508d4`/`+0x54240` (349 rules), `d.dat` `+0x57bac` (2 MB, 68 blocks × 16 KB, 63,294 stems), `d.ind` `+0x24002c`. `pitch.par` is empty (`off = 0`).
- **Critical F0 formula (`FUN_10214f40` `0x10214F6E..93`)**:
  - `BaseF0 = 83 Hz` (`FUN_10054a60`), `Band = 0.95` (`wordstr.par +0x70`).
  - `cVar9 = ftol(20.0 * 0.5 - 20.0) = -10` (Ghidra hides `fmul 0.5; fsubr` inside `ftol()` — **NEVER** change to `+20`!).
  - Phrase-initial nuclear vowels glide from `BaseF0` (83 Hz, `FUN_101a1dc0(param_1, 83)`); floor clamped at `0.70 * BaseF0` (~58 Hz).
- **Speed & Duration (`FUN_10226cf0` + `FUN_101a1dd0`)**:
  - `voix.dsc` global duration scale = `100 / 85 = 1.17647`.
  - `duration.par` × `physical.int` `Len_A/Len_B` × `wordstr.par` rules (closed syl `0.97`, cons cluster `0.80`, R-adj `0.90`, `ий` `1.20`, `уйу` `0.80`, `u-j-u` `0.25`, ramp `0.90→0.85→1.00 * 0.99`, F0 factor `[0.90..1.00]`).
  - Pauses: `120 / 240 / 400 ms * 0.9 * (100/85)`.
  - SAPI4 normal speed `84` == SAPI5 rate `0` == `--rate 1.0`.
- **Acronyms vs Expressive Repeats**:
  - Real acronyms (`СССР`, `ФСБ`, `МЧС`, `РФ`, `ссср`) spell as **one** hyphenated phonetic word stressed on the final letter (`эс-эс-эс-э+р`).
  - Repeated single letters (`ссссс`, `ССССС`, `ррррр`, `хммм`, `тссс`) must **NEVER** spell out as `эс-эс-эс`; they stretch smoothly via PSOLA (unless `--no-stretch` is set).

## 4. Build & Verification Commands
```powershell
$cmake = "C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
$py = "C:\Users\oladik\AppData\Local\Programs\Python\Python310\python.exe"

# Rebuild x64 and x86 Release targets:
& $cmake --build "D:\странные проекты\DIGALO NIKOLAI\ENGINE_REBUILD\build-x64" --config Release --target nikolai_tts_cli nikolai_sapi5 nikolai_sapi5_test
& $cmake --build "D:\странные проекты\DIGALO NIKOLAI\ENGINE_REBUILD\build-x86" --config Release --target nikolai_tts_cli nikolai_sapi5 nikolai_sapi5_test

# Run full regression test suite (speed, F0, morphology, IK1..13, acronyms, x64==x86):
& $py "D:\странные проекты\DIGALO NIKOLAI\ENGINE_REBUILD\tools\regression_test.py"
```
