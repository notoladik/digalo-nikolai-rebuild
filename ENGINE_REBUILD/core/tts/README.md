# Nikolai TTS — main engine (`core/tts`)

Graduated from `AI_EXPERIMENTS/tts`: this is now the main implementation.
Portable C++17, no Windows dependencies; links `nikolai_rebuild_core`
(STAD/SEG/A-law readers in `core/`). The original bank, dictionaries and
decompiled sources are read-only inputs.

Layout:

| Path | Role |
|---|---|
| `core/tts/` | engine: unit DB, lexicon, normalizer, phonetizer, prosody + TD-PSOLA, C API |
| `apps/nikolai_tts_cli.cpp` | console tool (text → WAV) |
| `adapters/sapi5/` | Windows SAPI5 voice (COM DLL) + test tool, see its README |
| `tools/asr_check.py` | intelligibility regression with faster-whisper |
| `cmake/mingw-*.cmake` | cross-compiling the Windows binaries from Linux |

## Build / run

```
cmake -S ENGINE_REBUILD -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target nikolai_tts_cli
build/nikolai_tts_cli -t "Привет, Николай!" -o out.wav --trace
#   --rate 1.0  --pitch 1.0  --volume 1.0  --no-smooth  -i file.txt
#   melody: --intonation 1.0 --accent 1.0 --declination 2 --final-low -2.5 --final-length 1.2
#   defaults: --bank Elan/nicolai16.dat --exc Elan/exc_rus.txt --abb Elan/abb_rus.txt
```

C API (`nikolai_tts.h`): `ntts_open / ntts_set_params / ntts_set_prosody /
ntts_set_sapi4 / ntts_set_sapi5 / ntts_synthesize / ntts_free / ntts_close`.
C++: `Engine::Synthesize(text, params, pcm)` takes explicit parameters and is
safe to call from several threads on one opened `Engine` (the SAPI5 adapter
shares one per voice data set).

## Checkpoint 3: livelier melody, main tree, SAPI5

**Why it sounded sad.** Measured on the 3-sentence test text, the old contour
had a pitch range of only 4.6 semitones (5–95 %), SD 1.5 st, every statement
fell to 0.84 × base (~82 Hz, about −3 st) and the last stressed vowel was
stretched 1.35×. Narrow range + deep, long final falls + slow tempo is the
acoustic profile of a sad/tired voice. The bank itself is recorded flat
(~98 Hz), so all melody comes from the contour.

**New contour** (`synth.cpp`, "F0 contour"), in semitones relative to base:

- pre-nuclear stressed vowels get rising accents (+4.5 / +3.5 alternating,
  scaled by `accent`), the phrase starts slightly raised;
- declination `declination` st over the phrase (default 2);
- IK-1 statements fall from +3 to `finalLow` (default −2.5 st), final vowel
  stretch `finalLengthening` 1.2;
- IK-3 yes/no question: flat pre-nuclear part, rise to +7 st on the stressed
  vowel (whisper now writes «Ты придёшь завтра?» with a question mark);
- IK-2 wh-question: peak +5.5 on the question word, then fall;
- continuation (comma): rise to +4.5.

Result on the same text: range 4.6 → 6.1 st, mean F0 97.8 → 103.4 Hz,
still recognised verbatim by whisper. `--intonation` scales the whole contour
(0 = monotone), `--accent` only the word accents; `--final-low -3.5` and
`--final-length 1.35` bring back the old calm/gloomy ending.

New `SynthParams` fields: `accent`, `declination`, `finalLow`,
`finalLengthening`, `inlineTags` (SAPI4 `\Tag\` parsing, off in SAPI5),
`leadInMs` (silence at the start of a call).

## Checkpoint 2: tempo, SAPI units, inline tags

- **Tempo calibrated.** The bank's units are slow (~4.0 syl/s articulation).
  `kTempoCalibration = 1.3` in `synth.h` makes `rate = 1.0` a normal reading
  tempo (~5.3 syl/s, measured on a 3-sentence test text: 18.6 s → 14.6 s).
  Tune that one constant by ear; every other rate scale stays relative to it.
- **SAPI units** (`SynthParams::SetSapi4*/SetSapi5*`, C API `ntts_set_sapi4`,
  `ntts_set_sapi5`, CLI `--sapi4-speed --sapi4-pitch --sapi5-rate --sapi5-pitch`):
  - SAPI4 speed: proportional, **84 = normal** (value shown by the ELAN panel);
    120 ≈ 1.43x. SAPI4 pitch = baseline in Hz, 100 = normal (registry
    `BasePitch` default is 100, `BaseSpeed` default is 100 — see
    `decompiled_ettsengine_exe.c`, RegQueryValueExA "BaseSpeed"/"BasePitch").
  - SAPI5 rate -10..10: Microsoft convention, factor 3^(r/10); pitch -10..10 in
    semitones; volume 0..100.
  - The exact original speed curve (`FUN_10008850` / `FUN_100088C0`:
    `internal = C0 - speed*C1`, `speed = (170 - internal)*C2`, clamped -600..290)
    depends on float constants at `0x1023a2e0..f8` in mtsyc32.dll, which are not
    in the decompile. Read them from the DLL to replace the proportional mapping.
- **Inline SAPI4 tags** in the text: `\Spd=N\`, `\Pit=N\` (Hz), `\Vol=N\`
  (0..65535), `\Pau=N\` (ms), `\Rst\`; unknown `\Xxx\` tags are skipped,
  `\\` is a literal backslash. A tag in the middle of a sentence splits it
  without a pause or a final fall (`PhraseSpec::glue`).
- **Manual stress** (already supported, now documented): `г+орода` or
  `горо́да` (U+0301 after the vowel).

## What is new

| File | What it does |
|---|---|
| `unit_db.*` | Loads all 2665 diphones, decodes the ANA stream once, **decodes SEG pitch marks** (grammar below) |
| `lexicon.*` | Full parser of `exc_rus.txt` (95k entries, multi-word `##`, stress `<`), stress guessing by lemma analogy |
| `normalizer.*` | `abb_rus.txt`, cardinals, ordinals (`5-й`, `70-х`), decimals, time, `%`/`$`/`₽`/`№`, Latin transliteration, acronym spelling, punctuation → breaks |
| `phonetizer.*` | Russian rules for the DSC phone set: reduction levels 0/1/3/4/5, soft vowels A/E/O/U, j-glides, ж/ш/ц/ч/щ, cluster simplification (стн, вств, тся, сч, -ого…), clitics, final devoicing, phrase-wide voicing assimilation incl. C/CH/SC/X |
| `synth.*` | Missing-diphone repair, durations, F0 contour (IK-1 statement, IK-3 continuation/yes-no question, IK-2 wh-question), TD-PSOLA over the real epochs, energy matching at joins |
| `tools/asr_check.py` | Intelligibility regression with faster-whisper |

### SEG mark grammar (verified on 2665/2665 packets)

- `fieldA` = number of marks, `fieldB` = first mark of the right phone.
- `fieldC < 0`: unit starts with `-C` unvoiced marks every 160 samples;
  `fieldC > 0`: starts with `C` voiced periods from the tail.
- Tail continues with runs: negative `v` → `-v` unvoiced marks; positive `n`
  → `n` voiced periods (first may be negative = voicing-onset flag, use |v|).
- Voiced marks sit on the negative glottal peak (+1..3 samples).
- Remainder after the last mark is one final frame (36..304 samples).

## Measured

- faster-whisper small, 8 test sentences: **CER 0.000** (all recognised verbatim).
- `--pitch 1.2` moves median F0 97.6 → 116.8 Hz; `--rate 1.3` shortens the
  demo 14.3 → 11.3 s.

## Not yet verified / next steps

1. **Listening test** vs. the original engine (only ASR and numbers were checked).
2. Default tempo is calibrated to ~5.3 syl/s (`kTempoCalibration`); confirm by
   ear against the original at SAPI4 speed 84.
3. Yes/no question rise: ASR transcribed "Ты придёшь завтра?" with a full
   stop — check that the rise is audible, maybe widen it.
4. Stress: lexicon + analogy is good but not perfect (homographs: го́рода /
   города́, mobile stress). A morphological stress model is the real fix.
5. Ordinals/numbers do not agree in case with the following noun.
6. SAPI5 adapter on top of the C API (Windows, separate project).
7. Port into `ENGINE_REBUILD/core` after review.
