# Technical Reverse-Engineering Notes — ELAN / Digalo Nikolai (`mtsyc32.dll` + `nicolai16.dat`)

## 1. `nicolai16.dat` STAD `SLOT0` Layout (`base = 0x18`)

| Resource | Relative Offset | Size | Purpose |
| :--- | :---: | :---: | :--- |
| `f1.dat` | `+0x000410` | `0xbe8c` | Russian inflection ending table (ending -> `(b12, b5)` class pairs) |
| `f2.dat` | `+0x00c29c` | `0x10228` | Binary-search index into `f1.dat` grouped by ending length `0..10` |
| `non_verb1/2.flx` | `+0x01c4c4` / `+0x01ee10` | `0x294c` / `0x400` | Noun / adjective / pronoun inflection templates |
| `vverb1/2.flx` | `+0x01f210` / `+0x02c7d8` | `0xd5c8` / `0x400` | Verb & participle inflection templates |
| `types.num` | `+0x02cbd8` | `0xe60` | Zaliznyak stress-shift matrix (`'+'` stem vs `'-'` ending stress) |
| `duration.par` | `+0x02da38` | `0x210` | Base durations (ms) for all 66 DSC phones |
| `digit1..4.ini` | `+0x02dccc..+0x050687` | — | Pre-stressed 6-case × 3-gender Russian numeral tables |
| `physical.int` | `+0x050688` | `42 × 14` | All 13 intonation contours `IK[1..13]` (`Len_A`, `Len_B`, `En`, F0 `>`/`<`/`<<`) |
| `tr_file1/2.lst` | `+0x0508d4` / `+0x054240` | `349 × 42` | 349 clitic & stress-transfer rules (59 unstressed, 72 `>`, 32 `<`, 186 conditional) |
| `d.dat` / `d.ind` | `+0x057bac` / `+0x24002c` | `2 MB` / `0xdc0` | 68 blocks × 16 KB = **63,294** CP866 Russian stems (0 sort inversions) |
| `nbr16aci` (`DSC/AXM/SEG/ANA`) | resolved via RGL | ~8 MB | 66 DSC phones, 2,665 diphone units, epoch pitch marks, 16 kHz A-law PCM |

`pitch.par` has `SLOT0` offset `0x0` (unused in Nicolai).

---

## 2. Verified `mtsyc32.dll` Formulas

### F0 Contour (`FUN_10214f40`, `FUN_10226cf0`, `FUN_101a2250`)
- `BaseF0 = 83 Hz` (`FUN_10054a60`), `Band = 0.95` (`wordstr.par +0x70`).
- **Critical disassembly check (`0x10214F6E..0x10214F93`)**:
  ```asm
  fld   dword ptr [eax+84h]        ; wordstr[+0x84] = 20.0
  fmul  dword ptr ds:[10336DC0h]   ; * 0.5f = 10.0
  fstp  qword ptr [esp+44h]
  fld   dword ptr [eax+84h]        ; 20.0
  call  1021A540
  fsubr qword ptr [esp+44h]        ; 10.0 - 20.0 = -10.0
  call  ftol                       ; cVar9 = -10
  ```
- Start percentage: `startPct = (nAccents <= 2 ? ik.startShort : ik.startLong) - 10`.
- Conversion: `Hz = max(0.70 * BaseF0, BaseF0 * (1 + 0.01 * pct * Band))`.
- Phrase-initial nuclear vowels glide from `BaseF0` (83 Hz, `FUN_101a1dc0(param_1, 83)`) to `t3`.

### Punctuation → `IK[1..13]` (`FUN_10215de0`)
- `.` / `;`: `IK[1]` (or `IK[2]` if emphatic `<<<` after `именно`/`но`/`даже`)
- `?`: `IK[3]` (WH-question), `IK[7]` (`ли`/`ль`), `IK[8]` (yes/no)
- `!`: `IK[5]` (WH/emphatic `!`), `IK[4]` (regular `!`)
- `...`: `IK[6]`
- `:` / `)`: `IK[10]` (gentle fall)
- `,`: `IK[11]` (enumeration — followed by another `,`), `IK[12]` (single clause comma), `IK[9]` (falling comma)
- Auto-syntagma break (long comma-less clause): `IK[13]`

### Speed, Duration & Host Scaling (`FUN_10226cf0`, `FUN_101a1dd0`, `ettsengines5.dll`)
- Global `voix.dsc` duration scale: `100 / 85 = 1.17647`.
- `wordstr.par` rules: closed syllable `0.97`, consonant cluster `0.80`, R-adjacency `0.90`, `ий` `1.20`, `уйу` `0.80`, `u-j-u` `0.25`, >5-phone ramp `0.90 → 0.85 → 1.00 * 0.99`, F0-duration factor `clamp(F0/BaseF0, 0.90, 1.00)`.
- Pauses: `120 / 240 / 400 ms * 0.9 * (100/85)`.
- SAPI4 speed: `dur = 170 - speed * (49/89)`, normal `84` → `rate = 1.0`.
- SAPI5 rate/pitch: `rate = 3^(r/10)`, `pitch = 2^(p/24)`.

---

## 3. Custom Voicebank Feasibility (UTAU / Vocaloid `.ddb` → Nikolai TD-PSOLA)

### Why it IS possible (and cleaner than Rozmovlyalka's 8-bit `Rozm.exe` banks)
In `ENGINE_REBUILD/core/tts/unit_db.h`, `UnitDatabase` stores **16-bit PCM** (`std::vector<int16_t> m_pcm`) plus a `66 × 66` table of `Unit{left, right, start, length, boundary, frames[Frame{pos, len, period}], rms}`. Once loaded, `Synthesizer` has **zero dependency on STAD or A-law**.

### Recommended Architecture: Open `.nvb` (Nikolai Voice Bank) Format
Do **not** repack into proprietary `nicolai16.dat` STAD (which forces A-law 8-bit compression and brittle offset tables). Instead:
1. Keep `nicolai16.dat` as the linguistic/morphological sidecar (or load `d.dat`/`tr_file1`/`digit1..4` from `nicolai16.dat`, and swap **only** `UnitDatabase` from a custom `.nvb` folder/file!).
2. A `.nvb` bank only needs:
   - `audio.wav` (16 kHz or 44.1 kHz 16-bit mono PCM — cleanly supports singing/bright female UTAU/Vocaloid voices!)
   - `units.bin` (for each diphone `(left, right)`: `start, length, boundary, rms`, plus pitch-mark epochs `Frame{pos, len, period}` computed automatically via YIN + negative glottal peak tracking!).
   - `voice.json` (`baseF0` of the donor singer — e.g., `220 Hz` for Teto/Momo/Miku instead of Nikolai's `83 Hz`! `synth.cpp` already supports `prm.baseF0`!).
3. **Only ~42 core phones required (not all 66)**: `synth.cpp`'s `Alts()` fallback automatically maps Russian unstressed vowel allophones (`a1/a3/a4/a5 → a0`, `i1/i4 → i0`, `u1/u4 → u0`, `o1 → o0`, `E4 → E0`, etc.) and voiced affricates (`C → c`, `CH → ch`), so the exact same UTAU (`oto.ini`) and Vocaloid (`.ddb` via `ddb-tools`) diphone slicers already built for Rozmovlyalka can target `.nvb` with pitch-mark extraction!
