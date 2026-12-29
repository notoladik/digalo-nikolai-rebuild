# Digalo Nikolai — Reverse-Engineered C++17 TTS Engine, SAPI5, Studio & `.nvb` Voicebank Converter

Отреверсенный и переписанный с нуля на чистом C++17 русский дифонный синтезатор речи **ELAN / Digalo «Николай»** с родной морфологией и словарями из `nicolai16.dat`, оригинальной просодией `mtsyc32.dll` (`IK[1..13]`, `physical.int`, `wordstr.par`, `duration.par`), системным SAPI5-драйвером (**x64 + x86**), открытым форматом кастомных банков **`.nvb` (`NVB1`, 16 / 44.1 кГц HD)** и GUI-студией со встроенным конвертером из **UTAU**, **VOCALOID** и **Розмовляльки**.

> Технические детали реверса и формата `nicolai16.dat` — в [docs/REVERSE_ENGINEERING.md](docs/REVERSE_ENGINEERING.md). Памятка по структуре и инвариантам — в [AGENTS.md](AGENTS.md).

> **Важно:** оригинальные проприетарные файлы Digalo / ELAN (`nicolai16.dat`, `exc_rus.txt`, `abb_rus.txt`, оригинальные DLL) и сторонние голосовые банки (UTAU / VOCALOID) **не включены** в репозиторий. Для запуска положите свой `nicolai16.dat` в `VOICE_DATA/` и словари `exc_rus.txt` / `abb_rus.txt` в `Elan/`.

---

## Возможности

- **Точная оригинальная просодия `mtsyc32.dll` (`Classic`)**: все 13 контуров `IK[1..13]` из `physical.int`, `BaseF0 = 83 Гц`, `Band = 0.95`, длительности `duration.par × wordstr.par × (100/85)`, оригинальные SAPI4-единицы скорости (`-600..290`, норма `84`) и питча (`30..500`, норма `100`) и SAPI5 (`-10..+10`).
- **Обновлённый режим `Modern`**: сохраняет родной ритм, темп и `83 Гц` тембр Николая, но сглаживает мелодические переходы поверх каркаса `IK[1..13]`.
- **Родная морфология из `nicolai16.dat`**: 63 294 основы (`d.dat`/`d.ind`), парадигмы Зализняка, все 349 правил `tr_file1/2.lst` (безударные клитики, вторичное ударение `>`, переносы ударения на предлог), контекстные омографы, восстановление `ё`, числительные и даты во всех 6 падежах (`digit1..4.ini`).
- **Выразительность**: плавное TD-PSOLA-растягивание гласных и согласных (`привеееет`, `ссссс`, `ррррр`), интонации скобочек `)))`/`(((` и тильды `~`, правильное чтение аббревиатур (`СССР`, `ФСБ`, `МЧС`, `РФ`) и SAPI4-теги (`\Spd=`, `\Pit=`, `\Vol=`, `\Pau=`, `\Rst\`).
- **Открытый формат голосовых банков `.nvb` (`NVB1`, 16 кГц и 44.1 кГц HD)**:
  - Поддержка флага `--voice <file.nvb>` — морфология, ударения и `IK[1..13]` берутся из `nicolai16.dat`, а звучит любой кастомный банк.
  - Универсальный конвертер [ENGINE_REBUILD/tools/convert_voicebank.py](ENGINE_REBUILD/tools/convert_voicebank.py):
    - **UTAU (`oto.ini`: CV, VCV, CVVC, мультипитч, `.frq`) → `.nvb`** (`16 / 44.1 кГц`)
    - **VOCALOID (незашифрованные `.ddb/.ddi`) → `.nvb`** (`16 / 44.1 кГц`)
    - **Розмовлялька (`snf1`/`snf2`/`snf3`/`hq`) ↔ Nikolai `.nvb` / `nicolai16.dat`** (в обе стороны!)
    - **DSP-апскейл Николая (`nicolai16.dat` → `44.1 кГц` HD `.nvb`)** с двухполосным BWE.
- **Nikolai Studio (`nikolai_studio.py`)**: тёмный Tkinter GUI с выбором голоса (`nicolai16.dat` + `voices/*.nvb`), пресетами, слайдерами скорости/высоты (`S4:30..500`), разбором фонем и ИК (`--trace`) и встроенным окном **«Конвертер...»**.

---

## Структура репозитория

```text
├── ENGINE_REBUILD/
│   ├── CMakeLists.txt
│   ├── core/                        # STAD-контейнер, A-law, AXM/SEG-декодер
│   │   └── tts/                     # unit_db (STAD + NVB1), rusvox_morph, lexicon, normalizer, phonetizer, synth
│   ├── apps/nikolai_tts_cli.cpp     # CLI синтезатор (16 / 44.1 кГц, --voice, --export-nvb, --trace)
│   ├── adapters/sapi5/              # COM-драйвер Windows SAPI5 (x64 & x86)
│   ├── tools/
│   │   ├── convert_voicebank.py     # Конвертер UTAU / VOCALOID / Розмовлялька <-> Nikolai .nvb + HD-апскейл
│   │   └── regression_test.py       # 22 автотеста (x64=x86, скорость, F0, омографы, ИК1..13, аббревиатуры)
│   └── scripts/                     # Скрипты сборки и регистрации SAPI5
├── docs/REVERSE_ENGINEERING.md      # Формат nicolai16.dat и формулы mtsyc32.dll
├── nikolai_studio.py                # GUI-студия с выбором голоса и встроенным конвертером
├── Запустить Nikolai Studio.bat
└── AGENTS.md
```

---

## Сборка (Windows / MSVC)

```powershell
cmake -S ENGINE_REBUILD -B ENGINE_REBUILD/build-x64 -A x64
cmake --build ENGINE_REBUILD/build-x64 --config Release --target nikolai_tts_cli nikolai_sapi5

# Для 32-битных SAPI5-приложений (x86):
cmake -S ENGINE_REBUILD -B ENGINE_REBUILD/build-x86 -A Win32
cmake --build ENGINE_REBUILD/build-x86 --config Release --target nikolai_tts_cli nikolai_sapi5
```

---

## Примеры использования

### CLI-синтез
```powershell
# Оригинальный голос Николая (Classic):
./ENGINE_REBUILD/build-x64/Release/nikolai_tts_cli.exe `
  --bank VOICE_DATA/nicolai16.dat --exc Elan/exc_rus.txt --abb Elan/abb_rus.txt `
  -t "Привет! Меня зовут Николай. Как дела?" -o out.wav

# С кастомным .nvb банком (16 кГц или 44.1 кГц HD):
./ENGINE_REBUILD/build-x64/Release/nikolai_tts_cli.exe `
  --bank VOICE_DATA/nicolai16.dat --exc Elan/exc_rus.txt --abb Elan/abb_rus.txt `
  --voice voices/custom_44k.nvb -t "Привет! Как дела?" -o out_custom.wav
```

### Конвертация голосовых банков
Требуется Python 3.10+ с `numpy`, `scipy` (опционально `soundfile`).
```powershell
# UTAU -> .nvb (44.1 кГц HD):
python ENGINE_REBUILD/tools/convert_voicebank.py --from-utau "path/to/utau_bank" --sr 44100 -o voices/utau_44k.nvb

# VOCALOID (.ddb/.ddi) -> .nvb (44.1 кГц HD):
python ENGINE_REBUILD/tools/convert_voicebank.py --from-vocaloid "path/to/bank.ddb" --layer C4 --sr 44100 -o voices/vocaloid_44k.nvb

# DSP-апскейл nicolai16.dat -> 44.1 кГц HD .nvb:
python ENGINE_REBUILD/tools/convert_voicebank.py --upscale-nikolai VOICE_DATA/nicolai16.dat --sr 44100 -o voices/nikolai_hd_44k.nvb

# Розмовлялька <-> Nikolai:
python ENGINE_REBUILD/tools/convert_voicebank.py --from-rozm "path/to/snf3" -o voices/rozm_snf3.nvb
python ENGINE_REBUILD/tools/convert_voicebank.py --to-rozm VOICE_DATA/nicolai16.dat --rozm-format hq -o out_rozm_nikolai_hq
```

### Запуск GUI-студии
```powershell
python nikolai_studio.py
```
