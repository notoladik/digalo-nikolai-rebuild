# Reverse-engineering reference map

| Question | Primary evidence | Validation |
|---|---|---|
| STAD container loading | `DECOMPILED_SOURCES/decompiled_mtsyc32_dll.c`, `LoadStad`, `ReadStad` | `tools/inspect_stad.py`, original runtime return values |
| WPSOLA API | `decompiled_mtsyc32_dll.c`, exported `CWpsolaThread` methods | small x86 native harness |
| Pitch/speed semantics | `wpsolaSetPitch`, `wpsolaSetPitchCoef`, `FUN_10008850`, `FUN_100088C0` | original runtime with bounded values |
| Audio output path | `decompiled_ettsengine_exe.c`, `CSpeechNotifySink`, mode-info setup | original host behavior, not the incomplete player |
| SAPI registration | `decompiled_ettsengines5_dll.c` | isolated SAPI token test |
| Digalo 2000 format | `decompiled_DLP_DLL.c`, `NICOLAI.DAT` | separate legacy parser |

The old `ENGINE_SAPI5_REWRITE` remains useful for regression comparison, but
new code must not be added there unless it is an adapter or a temporary test.

Validated runtime facts:

- `LoadStad("Elan\\nicolai16.dat")` returns 3.
- `ReadStad` returns one `0xB28`-byte `TTSEMODEINFO` for each decoded mode.
- The mode names and voice name are captured by `tools/original_stad_probe.cpp`;
  do not infer them from the heuristic SAPI rewrite.
- The optional `TMR1` dump is only a regression oracle; it is not used as a
  replacement voice bank. The next decoder must still resolve STAD pointers.
- The embedded mode table has now been located in slot 1 and verified byte-for-
  byte against the original DLL output. The standalone extractor is
  `tools/extract_embedded_modeinfo.py`.
- The original runtime map was captured as one record with two slots: slot 0
  starts at file offset `0x18`, slot 1 at `0xA43EB4`; both use section ID
  `0xA4F22A56`. `StadContainer::Resolve` implements this bounds-checked map.
- `ModeInfoTable` now reads the embedded slot-1 table without the original
  DLL: relative offset `0x2DF90`, three records, `0xB28` bytes each and
  `0xB50` stride. Its parsed names match the original `ReadStad` dump.
- The active voice resource family is present as embedded `nbr16aci.dsc`,
  `.axm`, `.seg`, `.ana` and `.rgl` path records. `tools/inspect_stad_resources.py`
  inventories those records and only reports bounded pointer candidates; it
  does not yet claim that any block is PCM or a decoded diphone table.
- The original resource loader resolves `nbr16aci.axm` to slot-0 relative
  `0x42DCD4`. `AxmIndex` validates 4356 sparse entries, 2665 non-zero raw
  records, and `0x18`-byte contiguous record spacing. The raw record offsets
  are relative to the AXM resource itself; the clean loader applies that
  base correctly.
- The same original-loader probe resolves the companion resources to
  `nbr16aci.dsc=0x42938C`, `nbr.rgl=0x441ABC`, `nbr16aci.seg=0x4540A4` and
  `nbr16aci.ana=0x4691C8` in slot 0. These offsets are runtime-confirmed, not
  guessed from the path strings.
- `ResourceManifest` now checks all five resolved ranges before `AxmIndex`
  loads. Its RGL scan finds the direct SEG/ANA references and records DSC/AXM
  as nested resources; it never treats the RGL or ANA payload as PCM.
- The native resolver probe also confirmed the parent chain used by the
  original descriptors: `DSC -> RGL/AXM -> SEG -> ANA`, with parent-relative
  offsets `0x42BA8C`, `0x42B96C`, `0x42BBAC` and `0x453E64`. The clean
  manifest validates these offsets before exposing the graph.
- Correction: the native `FUN_1009dde0` parser was invoked on the ANA audio
  bytes without its proper format context. Both native and clean parsers read
  `0x55/0xD5` as a 54741-Hz HNM header and report 15583 consumed bytes. This
  is a matching false parse, not validation. `AnaDecoder` is kept for forensic
  comparison only and removed from the normal build.
- The ANA stream has G.711 A-law-like silent bytes (`0x55/0xD5`) and decodes
  to nonzero 16 kHz PCM. The SEG packet boundaries cover source-audio sample
  windows within ANA: 2665 valid ranges, maximum endpoint 6,132,370 versus
  6,139,092 available bytes. `alaw_probe` exports windows or individual units.
  The PCM bytes for AXM unit 3 match FFmpeg's G.711 A-law decoder exactly
  (6038/6038 bytes), confirming the portable codec implementation.
- `phones_probe` selects successive diphones by DSC token indices and writes
  16 kHz PCM with a short crossfade. The manually specified `# p r' i0 v e0 t #`
  sequence produces a one-second diagnostic WAV. It does not yet implement
  the original pitch-mark timing or text-to-phoneme path.
- SEG tail words are consistent with pitch periods: 1306 packet tails are all
  positive, and 1304 of these have a sum within 400 samples of their ANA
  window length. `--align-voiced` gates a bounded waveform-correlation join
  on this evidence. It aligned one of two eligible joins in the test word;
  native WPSOLA behavior still needs direct validation.
- Listening feedback found the experimental phase alignment perceptually
  indistinguishable from the basic join for `привет`. The manual phone chain
  had used hard `v ` + `e0`; the original `exc_rus.txt` entry marks stress on
  `е`, and the AXM bank contains `v'` + `E0` but not `v'` + `e0`. The new
  diagnostic front end derives `# p r' i1 v' E0 t #` from UTF-8 text and
  produces a 0.902-second WAV. It also handles a two-word sample with an
  explicit word pause. Exact native phonemization is not yet confirmed.
- Each AXM record carries a SEG-relative packet offset and exact byte span.
  The clean decoder correlates all 2665 records without marker scanning:
  651 packets use type `-2`, 2014 use type `2`, and all spans stay inside the
  `0x15124`-byte SEG resource. Their source-sample boundaries stay inside the
  A-law-like ANA byte stream; unit joining is not yet implemented.
- AXM word `+0x0A` is a pair of byte indices into the 66-token, two-byte
  phoneme table stored in DSC at relative `0x2948`. All 2665 records resolve to
  valid diphone labels; the decoder now exposes those labels alongside the SEG
  packet fields.
- The original generic-loader callback at DLL offset `0x10F6C0` was exercised
  in `tools/original_callback_probe.cpp` against the embedded RGL, SEG and ANA
  resources. `FUN_1000B440` dispatches a format callback only for a pending
  resource in state `3`; embedded resources commonly arrive in state `2` and
  are then reference-counted without dispatch. The `0x10F6C0` callback also
  expects the native voice object used by `FUN_1005BF20`, so it cannot be
  called as a standalone PCM decoder. The recovered code builds an internal
  resource/tree representation, not PCM.
- `CWpsolaThread::wpsolaOpen` and `wpsolaSayText` are host-facing operations.
  The original `ettsengine.exe` supplies the notification/output context, so
  a standalone call can report success while producing no audible stream.
- The SAPI5 probe must select the original adapter CLSID
  `{97C64D6B-4F2E-4EBA-8272-21780A562176}`. Selecting only by the displayed
  Nicolai description can pick the experimental `{8D8070D2-90D3-11D1-8D6A-00002138A75F}`
  token instead; the two are different COM engines despite identical text.
