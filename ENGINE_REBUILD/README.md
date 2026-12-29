# Nikolai engine rebuild

**Current state:** the full TTS now lives in the main tree —
`core/tts/` (engine, see its README), `apps/nikolai_tts_cli.cpp` (console),
`adapters/sapi5/` (Windows SAPI5 voice). Build on Windows with
`build_windows.ps1`; `AI_EXPERIMENTS/` is free for new experiments again.

This is the clean implementation area for the next engine generation.

Design rule: keep the portable synthesis core independent from Windows SAPI.
Windows SAPI, native audio output, and registry installation belong in
adapters. The original ELAN runtime and voice banks are read-only reference
inputs, not build outputs.

## Reference hierarchy

`DECOMPILED_SOURCES/` is an active reverse-engineering reference, not dead
code and not a source tree to copy blindly. Use it to recover contracts and
control flow, then validate each important assumption against the original
binary or a focused runtime test.

Most useful references:

- `decompiled_mtsyc32_dll.c` — exported STAD and WPSOLA classes;
- `decompiled_ettsengine_exe.c` — how the original host creates mode and
  audio-notification objects;
- `decompiled_ettsengines5_dll.c` — SAPI token/COM integration;
- `decompiled_DLP_DLL.c` — the older Digalo 2000 layer.

The clean implementation belongs here; the decompiled files remain unchanged
and are consulted as evidence.

Planned stages:

1. identify and decode the STAD voice-bank structures;
2. reproduce the original phoneme/unit lookup;
3. reproduce PSOLA timing, pitch, speed, and volume behavior;
4. compare PCM output against the original runtime;
5. expose the core through a portable API;
6. add SAPI5 and other platform adapters.

The first original-runtime probe is `tools/original_stad_probe.cpp`. Against
`Elan/nicolai16.dat`, the original DLL reports three `TTSEMODEINFO` records of
`0xB28` bytes. They identify `Speech Cube Russian (Nicolai 16Khz)`,
`ELAN TTS Russian (Nicolai 16Khz)` and `ELAN Tempo Russian (Nicolai 16Khz)`,
all using the `Nicolai` voice. This is the current ground truth for the clean
reimplementation.

The probe is an x86 diagnostic because the original DLL is x86. From the
`Elan` directory it can be run as:

`..\\ENGINE_REBUILD\\build\\original_stad_probe.exe nicolai16.dat mtsyc32.dll`

To make a stable comparison artifact, pass a third argument. The resulting
`TMR1` file contains the three original `TTSEMODEINFO` records:

`..\\ENGINE_REBUILD\\build\\original_stad_probe.exe nicolai16.dat mtsyc32.dll ..\\ENGINE_REBUILD\\build\\ttse_mode_records.bin`

It can be inspected with `tools/read_ttse_reference.py`.

The same three records can now be extracted without loading the original DLL:

`python tools/extract_embedded_modeinfo.py Elan/nicolai16.dat build/ttse_mode_records_from_stad.bin`

Embedded resource names and candidate section-relative pointers can be
inventoried without the original DLL:

`python tools/inspect_stad_resources.py Elan/nicolai16.dat`

This currently reports the `nbr16aci` descriptor family (`.dsc`, `.axm`,
`.seg`, `.ana`, `.rgl`) as evidence only.  It does not yet label any block as
audio; that requires decoding the resource descriptors and validating them
against the original WPSOLA loader.

The C++ core now also has `ModeInfoTable`, which extracts and validates the
three embedded `TTSEMODEINFO` records from slot 1.  This is the metadata layer
used to select the speech mode; it is intentionally separate from the future
acoustic-resource decoder.

The first acoustic layer is now `AxmIndex`: for the Nikolai 16aci resource it
validates a sparse 4356-entry index and extracts 2665 contiguous raw records
of `0x18` bytes from the AXM resource-relative base, rather than from the
beginning of the STAD section. The record fields provide exact SEG offsets
and spans.

`core/voice_engine.*` is the integrated portable entry point. `VoiceEngine`
opens the STAD container, validates the three modes, selects one by name and
loads the resource manifest and AXM index in one operation. `engine_probe`
exercises that complete path:

`build\\engine_probe.exe Elan\\nicolai16.dat`

On Windows the same build and diagnostic run is available as
`powershell -ExecutionPolicy Bypass -File build_engine.ps1`. The source uses
only C++17 and the standard library, so the core itself has no Windows/SAPI
dependency; only the optional original-runtime probe is x86 Windows code.

The same script also builds `build\\decoder_probe.exe`. It uses the AXM
offset/length fields to address all 2665 SEG packets exactly, validates the
two packet types (`-2` and `2`) and reports their decoded header fields and
tails. It also reads the 66 two-byte phoneme tokens from the DSC resource and
labels every AXM/SEG packet as a diphone. SEG also supplies source-sample
boundaries; WPSOLA joining and pitch control remain to be recovered.

`core/resource_manifest.*` now validates the descriptor graph boundary before
the acoustic decoder runs. It scans the resolved RGL block up to the next
known SEG resource for bounded
section-relative references and independently resolves the five known Nicolai
resources: DSC, RGL, AXM, SEG and ANA. In the reference bank, SEG and ANA are
direct RGL references, while DSC and AXM are reached through nested
descriptors. This is an address/format check; source-audio decoding is in
`core/alaw_audio.*`.

Correction to the earlier ANA interpretation: `core/ana_decoder.*` is retained
only as a forensic experiment. Feeding the ANA resource to the original
`FUN_1009dde0` parser returned `15583` bytes, but both that parser and our port
were reading the leading A-law-like bytes as a bogus HNM header: the reported
sample rate was 54741 Hz and most fields were repeated `0x55/0xD5`. Matching
this native misparse does not validate the HNM format. The experiment is no
longer in the normal build or `decoder_probe`.

`core/alaw_audio.*` now decodes the ANA byte stream as G.711 A-law into 16-bit
PCM. This interpretation is supported by the silent-byte values `0x55/0xD5`,
the resulting nonzero 16 kHz waveform, and the SEG boundaries: all 2665
packets map to valid ANA byte windows, with the last endpoint at sample
6,132,370 of 6,139,092 available bytes. This is source-unit audio, not yet
connected diphone synthesis. Use the portable diagnostic to export a window:

`build\\alaw_probe.exe Elan\\nicolai16.dat 0 160000 build\\alaw_first10s.wav`

Or export one AXM diphone unit, for example entry 3 (`# b `):

`build\\alaw_probe.exe Elan\\nicolai16.dat --unit 3 build\\unit_3.wav`

Both outputs are PCM WAV and require no SAPI registration. The window contains
adjacent source units, not a sentence; the unit is one short speech fragment.

`core/diphone_synth.*` is the first portable listening prototype. It selects
AXM units from a sequence of DSC token indices and joins their decoded source
audio with a 5 ms crossfade. For a manually chosen approximation of `привет`:

`build\\phones_probe.exe Elan\\nicolai16.dat 0,1,29,53,9,62,11,0 build\\privet_diphone_draft.wav`

This represents `# p r' i0 v e0 t #` using the DSC table. It produces a
nonempty one-second 16 kHz WAV. It is a diagnostic of bank access and unit
selection, not final speech quality: text normalization, stress selection,
pitch-mark alignment, duration, rate and pitch transformations are still
missing. The `500` pitch setting currently changes state only.

An experimental voiced-join variant is available:

`build\\phones_probe.exe Elan\\nicolai16.dat 0,1,29,53,9,62,11,0 build\\privet_diphone_aligned.wav --align-voiced`

SEG tails appear to contain pitch-period lengths: 1306 packets have only
positive tail words, and in 1304 their sum is within 400 samples of the source
unit duration. The alternate renderer uses those packets as a gate for a
bounded waveform-correlation search at the join. For this `привет` sequence it
aligned one of two eligible joins and produced a 0.989-second WAV. This is a
listening experiment, not a verified copy of the original WPSOLA algorithm.
Listening feedback found no audible improvement on `привет`, so the default
renderer remains the simple join. More useful here was correcting the manual
phoneme choice: the old draft used hard `v ` and `e0`. The bank contains
`v'`->`E0` and lacks `v'`->`e0`; the original CP1251 `exc_rus.txt` marks the
stress after `е` in `привет`. The diagnostic front end now produces
`# p r' i1 v' E0 t #` from that word.

`core/russian_frontend.*` reads UTF-8 Russian text and the original CP1251
exception dictionary, applies its marked stress, and maps basic Russian
letters to DSC phoneme tokens. It is a limited portable text front end, not a
port of the original linguistic rules. A file avoids Windows console encoding
ambiguity:

From the project root:

`ENGINE_REBUILD\\build\\text_probe.exe Elan\\nicolai16.dat Elan\\exc_rus.txt ENGINE_REBUILD\\sample_privet.txt ENGINE_REBUILD\\build\\privet_text_from_dictionary.wav`

`sample_privet_nikolai.txt` exercises two words; the probe inserts 100 ms of
silence between them. It stops with an explicit error when a required diphone
is missing rather than substituting unrelated audio. Pitch `500` and native
WPSOLA timing still require separate work.

`core/pitch_control.*` records the original `wpsolaSetPitchCoef` contract:
the public value 500 corresponds to an internal delta of 400 (`500 - 100`).
This is host-independent state for the future SAPI5 adapter; it is not yet
an audible pitch transform. That requires the unit-joining renderer.

`tools/original_ana_probe.cpp` remains for historical investigation. Its
`--header-direct` mode demonstrates the same false header interpretation; the
unsafe direct loader must not be used as an audio decoder.

The optional second argument audits the old generated
`ENGINE_SAPI5_REWRITE\\nikolai_voice_bank.bin` format. It reports the mismatch
between its flat `4356 x int16 PCM` layout and the original `2665 x 0x18-byte`
AXM records. The clean engine therefore refuses to use that file as audio;
this is the concrete boundary that prevents the previous distorted voice
from leaking into the new implementation.

The current clean build can export decoded source audio, but it does not yet
join units into words or sentences or apply pitch/rate changes. The SAPI5
capture probe is
`tools/original_sapi_capture.cpp`; it is an x86 regression test for the
original `ettsengines5.dll` adapter and is kept separate from the portable
core. It checks the token CLSID instead of selecting by description alone,
because the machine also contains an experimental token with the same
displayed Nicolai description. Build it with
`powershell -ExecutionPolicy Bypass -File build_original_capture.ps1`, then
run it from the original `Elan` directory:

`..\\ENGINE_REBUILD\\build\\original_sapi_capture.exe ..\\ENGINE_REBUILD\\build\\original_nikolai.wav "Привет Николай"`

If it reports the experimental `{8D8070D2-90D3-11D1-8D6A-00002138A75F}` CLSID,
the probe intentionally stops; the original adapter is
`{97C64D6B-4F2E-4EBA-8272-21780A562176}`.

The current machine token with the Nicolai description is indeed mapped to
the experimental CLSID, while the original adapter class itself is still
registered.  For a non-destructive test, `restore_original_sapi_hkcu.reg`
adds a separate per-user token pointing at the original CLSID; it does not
overwrite the machine token.  Importing it is optional and can be undone by
removing the `ELAN_Nikolai_Original` token from the current user's SAPI voice
category.  If the `.reg` import is rejected by the local policy, the equivalent
`install_original_sapi_hkcu.ps1` script performs the same scoped operation and
supports `-Remove` for cleanup.

The original adapter reads `WPsolaPath` from HKLM.  If it points to
`nicolai16.dat`, the adapter constructs an invalid host path and SAPI returns
`0x80070005` from `Speak`.  Run the elevated
`fix_original_sapi_host_admin.ps1` script to point both 32-bit HKLM views at
the existing `ettsengine.exe`; it changes only that one value.

The adapter also reads `Attributes\SamplesPerSec` with `ISpDataKey::GetDWORD`,
so the repair script writes it as `REG_DWORD` rather than `REG_SZ`.  The
capture probe prints this value before speaking.  If `Speak` still returns
`0x80070005`, run the elevated `enable_original_sapi_logging_admin.ps1`,
repeat the capture, and inspect `D:\ELAN_SAPI_TRACE.log`; the script changes
only the original adapter's HKLM logging settings and can be disabled with
`-Disable`.

When `SpVoice::Speak` returns `0x80070005` without producing a trace, use the
lower-level `tools/original_engine_direct_probe.cpp`. It activates the
original class through `ISpObjectWithToken`, negotiates the wave format,
calls `ISpTTSEngine::Speak` directly, and captures PCM in its own sink. It
prints the negotiated format and faulting module/RVA if the DLL crashes.
Build it with `build_original_engine_probe.ps1` and run it with the same
per-user token and text:

`..\\ENGINE_REBUILD\\build\\original_engine_direct_probe.exe ..\\ENGINE_REBUILD\\build\\direct_original.wav "Привет Николай"`

`tools/original_resource_probe.cpp` calls the original internal resource
resolver in a separate x86 diagnostic and confirms the slot-0 references for
the DSC/RGL/AXM/SEG/ANA family. It is a read-only probe and is not part of the
portable runtime.

`tools/original_callback_probe.cpp` is a second x86-only diagnostic. It invokes
the original generic resource loader with recovered callbacks against the
RGL/SEG/ANA family. The generic loader short-circuits resources already in
state `2`; format callbacks are dispatched only for a pending resource in
state `3`. The `0x10F6C0` access-table callback additionally requires the
native voice object passed by `FUN_1005BF20`, so it is not a standalone PCM
entry point. These facts explain why a small player can report successful
resource calls while producing no sound. The callback itself is a
resource/tree loader, not the final waveform decoder. The
original WPSOLA object also requires the `ettsengine.exe` host context for its
audio sink, so `open=1` and `say=1` are not sufficient evidence of audible
output.
