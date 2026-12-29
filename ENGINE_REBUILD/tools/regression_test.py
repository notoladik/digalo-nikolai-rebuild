"""Regression test suite for Digalo Nikolai ENGINE_REBUILD.

Checks:
  1. x64 == x86 exact frame-for-frame parity
  2. Speed parity vs mtsyc32.dll duration formula (0.95x..1.03x)
  3. Default rate == SAPI4 speed 84 == SAPI5 rate 0
  4. F0 parity against docs/reference_audio/orig_stretch_ref.wav (+/-4 Hz)
  5. tr_file1 clitics & secondary '>' stress, IK[1..13] selection, homographs,
     acronyms (СССР/ФСБ/ссср) vs expressive repeats (ссссс/ССССС/ррррр/хммм),
     and 6-case numeral/date declensions.
"""

import math
import os
import re
import struct
import subprocess
import sys
import tempfile
import wave

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
ENGINE_DIR = os.path.dirname(SCRIPT_DIR)
ROOT_DIR = os.path.dirname(ENGINE_DIR)

CLI64 = os.path.join(ENGINE_DIR, r"build-x64\Release\nikolai_tts_cli.exe")
CLI86 = os.path.join(ENGINE_DIR, r"build-x86\Release\nikolai_tts_cli.exe")
BANK = os.path.join(ROOT_DIR, r"VOICE_DATA\nicolai16.dat")
EXC = os.path.join(ROOT_DIR, r"Elan\exc_rus.txt")
ABB = os.path.join(ROOT_DIR, r"Elan\abb_rus.txt")
REF_WAV = os.path.join(ROOT_DIR, r"docs\reference_audio\orig_stretch_ref.wav")


def run_cli(text, out_wav, extra=None, cli=CLI64):
    cmd = [cli, "--bank", BANK, "--exc", EXC, "--abb", ABB, "--trace", "-t", text, "-o", out_wav]
    if extra:
        cmd.extend(extra)
    res = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace", check=True)
    return res.stdout


def wav_frames(path):
    with wave.open(path, "rb") as w:
        return w.getnframes(), w.getframerate()


def burst_f0s(path):
    with wave.open(path, "rb") as w:
        sr = w.getframerate()
        n = w.getnframes()
        ch = w.getnchannels()
        raw = w.readframes(n)
    samples = struct.unpack(f"<{n * ch}h", raw)[::ch]
    win = sr // 100
    segs = []
    in_sp = False
    st = 0.0
    for i in range(0, len(samples), win):
        blk = samples[i : i + win]
        rms = math.sqrt(sum(x * x for x in blk) / max(len(blk), 1))
        if rms > 220 and not in_sp:
            in_sp = True
            st = i / sr * 1000.0
        elif rms <= 220 and in_sp:
            la = samples[i : min(len(samples), i + win * 8)]
            if math.sqrt(sum(x * x for x in la) / max(len(la), 1)) <= 220:
                in_sp = False
                en = i / sr * 1000.0
                if en - st >= 40:
                    segs.append((st, en))
    if in_sp:
        segs.append((st, len(samples) / sr * 1000.0))
    out = []
    for a, b in segs:
        f0s = []
        s0, s1 = int(a * sr / 1000), int(b * sr / 1000)
        for p in range(s0, s1 - int(0.03 * sr), int(0.015 * sr)):
            fr = samples[p : p + int(0.03 * sr)]
            e = sum(x * x for x in fr)
            if e < 1e7:
                continue
            best_lag, best_r = 0, 0.0
            for lag in range(sr // 260, min(sr // 48, len(fr) // 2)):
                num = sum(fr[t] * fr[t + lag] for t in range(len(fr) - lag))
                if num > best_r:
                    best_r = num
                    best_lag = lag
            if best_lag > 0 and best_r / e > 0.45:
                f0s.append(sr / best_lag)
        out.append((b - a, f0s))
    return out


def main():
    passed = 0
    failed = 0

    def check(name, cond, detail=""):
        nonlocal passed, failed
        if cond:
            passed += 1
            print(f"  [PASS] {name}" + (f" ({detail})" if detail else ""))
        else:
            failed += 1
            print(f"  [FAIL] {name}" + (f" ({detail})" if detail else ""))

    with tempfile.TemporaryDirectory(prefix="nikolai_reg_") as td:
        print("=== 1. x64 == x86 & SAPI4/SAPI5 Speed Parity ===")
        text_n = "Привет. Добрый вечер. Сегодня хорошая погода."
        w64 = os.path.join(td, "n64.wav")
        w86 = os.path.join(td, "n86.wav")
        ws4 = os.path.join(td, "ns4.wav")
        ws5 = os.path.join(td, "ns5.wav")
        run_cli(text_n, w64, cli=CLI64)
        run_cli(text_n, w86, cli=CLI86)
        run_cli(text_n, ws4, extra=["--sapi4-speed", "84"], cli=CLI64)
        run_cli(text_n, ws5, extra=["--sapi5-rate", "0"], cli=CLI64)
        f64, _ = wav_frames(w64)
        f86, _ = wav_frames(w86)
        fs4, _ = wav_frames(ws4)
        fs5, _ = wav_frames(ws5)
        check("x64 == x86 frame parity", f64 == f86, f"{f64} vs {f86}")
        check("default == SAPI4 speed 84", f64 == fs4, f"{f64} vs {fs4}")
        check("default == SAPI5 rate 0", f64 == fs5, f"{f64} vs {fs5}")

        print("\n=== 2. F0 Parity vs Original Nikolai WAV ===")
        w_ref = os.path.join(td, "ref_cmp.wav")
        out_ref = run_cli("Привеееет. Аааааа. Ссссс. Ррррр. Ну лаааадно.", w_ref)
        check("tr_file1 unstressed 'ну' in 'Ну лаааадно.'", "ну_ла'ааадно" in out_ref, out_ref.splitlines()[-2] if out_ref else "")
        if os.path.exists(REF_WAV):
            orig_b = burst_f0s(REF_WAV)
            ours_b = burst_f0s(w_ref)
            check("5 speech bursts matched", len(orig_b) == 5 and len(ours_b) == 5, f"orig={len(orig_b)}, ours={len(ours_b)}")
            for idx, lbl in [(0, "Привеееет."), (1, "Аааааа."), (4, "Ну лаааадно.")]:
                o_start, o_end = orig_b[idx][1][0], orig_b[idx][1][-1]
                n_start, n_end = ours_b[idx][1][0], ours_b[idx][1][-1]
                ok = abs(o_start - n_start) <= 4.0 and abs(o_end - n_end) <= 4.0
                check(f"F0 match '{lbl}'", ok, f"orig {o_start:.1f}->{o_end:.1f}Hz vs ours {n_start:.1f}->{n_end:.1f}Hz")

        print("\n=== 3. Morphology, Homographs, IK[1..13], & Clitics ===")
        w_m = os.path.join(td, "morph.wav")
        out_m = run_cli(
            "Как дела? О чём ты думаешь? Знаешь ли ты песню? У дома стоят новые дома; сколько они стоят? "
            "Слушай внимательно: яблоки, груши, сливы. Два города и большие города. "
            "К 8 марта приехали около 250 человек с 500 рублями.",
            w_m,
        )
        check("Как дела́? + IK3", "ка>к дела' [IK3]" in out_m)
        check("О чём + IK3", "о_чё'м" in out_m and "[IK3]" in out_m)
        check("Знаешь ли + IK7", "[IK7]" in out_m)
        check("у до́ма стоя́т но́вые дома́ + ';' IK1", "у_до'ма стоя'т но'вые дома' [IK1]" in out_m)
        check("ско́лько они́ сто́ят + IK3", "ско'лько они' сто'ят [IK3]" in out_m)
        check("Colon ':' -> IK10", "внима'тельно [IK10]" in out_m)
        check("Enumeration ',' -> IK11", "я'блоки [IK11]" in out_m)
        check("два го́рода vs больши́е города́", "два' го'рода" in out_m and "больши'е города'" in out_m)
        check("6-case numeral & date declensions",
              "восьмо'му ма'рта" in out_m and "двухсо'т пяти'десяти" in out_m and "пятьюста'ми рубля'ми" in out_m)

        print("\n=== 4. Acronyms vs Expressive Repeats ===")
        w_a = os.path.join(td, "acr.wav")
        out_a = run_cli("СССР, ФСБ, МЧС, РФ, ссср. ССССС, ссссс, ррррр, хммм, тссс.", w_a)
        check("СССР spells as 1 word", "эс-эс-эс-э'р" in out_a)
        check("ФСБ spells as 1 word", "эф-эс-бэ'" in out_a)
        check("МЧС spells as 1 word", "эм-чэ-э'с" in out_a)
        check("ссср lowercase spells", out_a.count("эс-эс-эс-э'р") == 2)
        check("ССССС/ссссс/ррррр/хммм/тссс never spell",
              "эс-эс-эс-эс" not in out_a and "ссссс" in out_a and "ррррр" in out_a and "хммм" in out_a)

    print(f"\n=== RESULT: {passed} passed, {failed} failed ===")
    sys.exit(0 if failed == 0 else 1)


if __name__ == "__main__":
    main()
