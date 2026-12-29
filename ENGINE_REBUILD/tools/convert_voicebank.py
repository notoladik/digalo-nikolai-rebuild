#!/usr/bin/env python3
"""
Convert unencrypted VOCALOID (.ddb/.ddi) or UTAU (oto.ini) voicebanks into
Nikolai ENGINE_REBUILD's open NVB1 (.nvb) 16 kHz 16-bit TD-PSOLA diphone format.

Read-only on all source voicebanks. Reuses vocaloid_parser.py / oto_parser.py
when available.

Usage:
  python convert_voicebank.py --from-vocaloid "D:\\Soft\\VoiceDB\\Miku\\BHHN4EF9BRWTNHAB" -o voices/miku.nvb [--layer C4]
  python convert_voicebank.py --from-utau "D:\\Soft\\OpenUtau-win-x64\\Singers\\..." -o voices/teto.nvb
"""

from __future__ import annotations

import argparse
import importlib.util
import math
import os
import re
import struct
import sys
import unicodedata
import wave
from typing import Dict, List, Optional, Tuple

import numpy as np
from scipy.signal import butter, filtfilt, resample_poly

# Locate sibling parsers (read-only imports)
_ROZM_TOOLS = r"D:\странные проекты\rozmovlyalka\tools"
_UTAU_ROOT = r"D:\странные проекты\utau_tts"
for _p in (_ROZM_TOOLS, _UTAU_ROOT):
    if os.path.isdir(_p) and _p not in sys.path:
        sys.path.insert(0, _p)

SR = 16000
UNVOICED_STEP = 160


def set_target_sr(sr: int) -> None:
    global SR, UNVOICED_STEP
    SR = int(sr)
    UNVOICED_STEP = max(80, int(round(SR * 0.010)))

# Exact 66-phone DSC table from ENGINE_REBUILD/core/tts/unit_db.cpp
PHONE_LABELS = [
    "# ", "p ", "p'", "b ", "b'", "m ", "m'", "f ", "f'", "v ", "v'",
    "t ", "t'", "d ", "d'", "n ", "n'", "s ", "s'", "z ", "z'",
    "sh", "zh", "c ", "sc", "ch", "l ", "l'", "r ", "r'", "j ",
    "k ", "k'", "g ", "g'", "x ", "x'", "C ", "CH", "SC", "X ",
    "a0", "a1", "a3", "a4", "a5", "A0", "A1", "u0", "u1", "u4",
    "U0", "U4", "i0", "i1", "i4", "y0", "y1", "y4", "o0", "o1",
    "O0", "e0", "e4", "E0", "E4",
]
PH = {lbl.strip(): idx for idx, lbl in enumerate(PHONE_LABELS)}
PH["#"] = 0

VOWEL_IDS = set(range(41, 66))
VOICELESS_CONS = {
    PH["p"], PH["p'"], PH["f"], PH["f'"], PH["t"], PH["t'"],
    PH["s"], PH["s'"], PH["sh"], PH["c"], PH["sc"], PH["ch"],
    PH["k"], PH["k'"], PH["x"], PH["x'"],
}
VOICED_CONS = set(range(1, 41)) - VOICELESS_CONS
STOP_IDS = {
    PH["p"], PH["p'"], PH["b"], PH["b'"], PH["t"], PH["t'"],
    PH["d"], PH["d'"], PH["k"], PH["k'"], PH["g"], PH["g'"],
    PH["c"], PH["ch"], PH["C"], PH["CH"],
}
FRICATIVE_IDS = {
    PH["f"], PH["f'"], PH["v"], PH["v'"], PH["s"], PH["s'"],
    PH["z"], PH["z'"], PH["sh"], PH["zh"], PH["sc"], PH["SC"],
    PH["x"], PH["x'"], PH["X"],
}
SOFT_CONS = {
    PH["p'"], PH["b'"], PH["m'"], PH["f'"], PH["v'"], PH["t'"], PH["d'"],
    PH["n'"], PH["s'"], PH["z'"], PH["l'"], PH["r'"], PH["k'"], PH["g'"],
    PH["x'"], PH["j"], PH["ch"], PH["sc"], PH["CH"], PH["SC"],
}

# VOCALOID Japanese & English X-SAMPA -> list of (nikolai_phone_id, priority)
VOCALOID_MAP: Dict[str, List[Tuple[int, int]]] = {
    "Sil": [(PH["#"], 10)],
    # Vowels (core stressed slots; synth.cpp Alts() handles unstressed variants,
    # and we also populate soft vowel slots A0/E0/O0/U0 from soft-consonant CVs!)
    "a": [(PH["a0"], 10)], "A:": [(PH["a0"], 9)], "{": [(PH["a0"], 8)], "V": [(PH["a0"], 8)],
    "e": [(PH["e0"], 10)], "E": [(PH["e0"], 9)],
    "i": [(PH["i0"], 10)], "i:": [(PH["i0"], 9)], "I": [(PH["i0"], 8)],
    "o": [(PH["o0"], 10)], "O:": [(PH["o0"], 9)], "Q": [(PH["o0"], 8)],
    "M": [(PH["u0"], 10), (PH["y0"], 8)], "u:": [(PH["u0"], 9)], "U": [(PH["u0"], 8)],
    # Consonants (hard + native palatalized Japanese allophones!)
    "p": [(PH["p"], 10)], "p'": [(PH["p'"], 10), (PH["p"], 5)],
    "b": [(PH["b"], 10)], "b'": [(PH["b'"], 10), (PH["b"], 5)],
    "m": [(PH["m"], 10)], "m'": [(PH["m'"], 10), (PH["m"], 5)],
    "f": [(PH["f"], 11)], "p\\": [(PH["f"], 10), (PH["f'"], 5)], "p\\'": [(PH["f'"], 10), (PH["f"], 5)],
    "v": [(PH["v"], 11), (PH["v'"], 6)], "w": [(PH["v"], 8), (PH["v'"], 5)],
    "t": [(PH["t"], 10)], "t'": [(PH["t'"], 10), (PH["t"], 5)],
    "d": [(PH["d"], 10)], "d'": [(PH["d'"], 10), (PH["d"], 5)],
    "n": [(PH["n"], 10)], "N\\": [(PH["n"], 6)], "N": [(PH["n"], 5)],
    "J": [(PH["n'"], 10)], "N'": [(PH["n'"], 7)],
    "s": [(PH["s"], 10)], "T": [(PH["s"], 6)],
    "z": [(PH["z"], 10)], "dz": [(PH["z"], 8)], "D": [(PH["z"], 6)],
    "S": [(PH["sh"], 10), (PH["sc"], 8)],
    "Z": [(PH["zh"], 10)], "dZ": [(PH["zh"], 8)],
    "ts": [(PH["c"], 10)],
    "tS": [(PH["ch"], 10)],
    "4": [(PH["r"], 10), (PH["l"], 7)], "r": [(PH["r"], 10)],
    "4'": [(PH["r'"], 10), (PH["l'"], 7)],
    "l": [(PH["l"], 11)], "l0": [(PH["l"], 9)], "l'": [(PH["l'"], 11)],
    "j": [(PH["j"], 10)],
    "k": [(PH["k"], 10)], "k'": [(PH["k'"], 10), (PH["k"], 5)],
    "g": [(PH["g"], 10)], "g'": [(PH["g'"], 10), (PH["g"], 5)],
    "h": [(PH["x"], 10)], "h\\": [(PH["x"], 7)], "C": [(PH["x'"], 10), (PH["x"], 5)],
}

SOFT_VOWEL_FOR = {
    PH["a0"]: PH["A0"],
    PH["e0"]: PH["E0"],
    PH["o0"]: PH["O0"],
    PH["u0"]: PH["U0"],
}


def map_vocaloid_pair(p1: str, p2: str) -> List[Tuple[int, int, int]]:
    m1 = VOCALOID_MAP.get(p1)
    m2 = VOCALOID_MAP.get(p2)
    if not m1 or not m2:
        return []
    out: List[Tuple[int, int, int]] = []
    for r1, q1 in m1:
        for r2, q2 in m2:
            out.append((r1, r2, q1 + q2))
            # Soft consonant + vowel also feeds Russian soft vowel allophone (A0/E0/O0/U0)
            if r1 in SOFT_CONS and r2 in SOFT_VOWEL_FOR:
                out.append((r1, SOFT_VOWEL_FOR[r2], q1 + q2))
    # Native palatalized Japanese s/z/ts before i -> s'/z' + i0
    if p2 == "i":
        if p1 == "s":
            out.append((PH["s'"], PH["i0"], 20))
        elif p1 in ("z", "dz"):
            out.append((PH["z'"], PH["i0"], 20 if p1 == "z" else 18))
    return out


def resample_to_16k(x: np.ndarray, sr: int) -> np.ndarray:
    if sr == SR:
        return x.astype(np.float32, copy=False)
    g = math.gcd(SR, sr)
    return resample_poly(x.astype(np.float32), SR // g, sr // g).astype(np.float32)


def trim_silence_idx(x: np.ndarray, sr: int, thresh: float = 0.02, from_end: bool = False,
                     pad_ms: float = 8.0, max_trim_ms: float = 160.0) -> int:
    n = len(x)
    if n == 0:
        return 0
    peak = float(np.max(np.abs(x)))
    if peak < 1e-4:
        return n if from_end else 0
    eff = max(0.0025, peak * thresh)
    pad = int(sr * pad_ms * 0.001)
    lim = min(n, int(sr * max_trim_ms * 0.001))
    if not from_end:
        idx = np.where(np.abs(x[:lim]) >= eff)[0]
        return max(0, int(idx[0]) - pad) if len(idx) else 0
    sub = x[max(0, n - lim):]
    idx = np.where(np.abs(sub) >= eff)[0]
    if not len(idx):
        return n
    return min(n, max(0, n - lim) + int(idx[-1]) + 1 + pad)


def find_cv_boundary(piece: np.ndarray, sr: int, c_id: int) -> int:
    """Finds consonant -> vowel boundary in samples inside a CV piece."""
    n = len(piece)
    win = max(64, int(sr * 0.012))
    hop = max(24, int(sr * 0.004))
    if n < win + hop * 3:
        return min(n // 2, int(sr * 0.045))
    nf = 1 + (n - win) // hop
    rms = np.empty(nf, dtype=np.float32)
    zcr = np.empty(nf, dtype=np.float32)
    for i in range(nf):
        fr = piece[i * hop : i * hop + win]
        rms[i] = float(np.sqrt(np.mean(fr * fr)))
        zcr[i] = float(np.mean(fr[:-1] * fr[1:] < 0.0))
    v_peak = float(np.max(rms[max(1, int(nf * 0.35)):]))
    if v_peak < 0.005:
        return min(n // 2, int(sr * 0.045))
    onset = None
    if c_id in FRICATIVE_IDS:
        for i in range(nf):
            if rms[i] >= v_peak * 0.30 and zcr[i] < 0.21:
                onset = i
                break
        lo_ms, hi_ms, fb_ms = 18.0, 115.0, 58.0
    elif c_id in STOP_IDS:
        for i in range(nf):
            if rms[i] >= v_peak * 0.28 and zcr[i] < 0.17:
                onset = i
                break
        lo_ms, hi_ms, fb_ms = 10.0, 90.0, 36.0
    else:
        for i in range(nf):
            if rms[i] >= v_peak * 0.50 and zcr[i] >= 0.020:
                onset = i
                break
        if onset is None:
            for i in range(nf):
                if rms[i] >= v_peak * 0.45:
                    onset = i
                    break
        lo_ms, hi_ms, fb_ms = 14.0, 80.0, 42.0
    pos = onset * hop if onset is not None else int(sr * fb_ms * 0.001)
    return int(np.clip(pos, int(sr * lo_ms * 0.001), min(n - 1, int(sr * hi_ms * 0.001))))


def find_vc_boundary(piece: np.ndarray, sr: int, c_id: int) -> int:
    """Finds vowel -> consonant boundary in samples inside a VC piece."""
    n = len(piece)
    win = max(64, int(sr * 0.012))
    hop = max(24, int(sr * 0.004))
    if n < win + hop * 3:
        return int(n * 0.65)
    nf = 1 + (n - win) // hop
    rms = np.empty(nf, dtype=np.float32)
    zcr = np.empty(nf, dtype=np.float32)
    for i in range(nf):
        fr = piece[i * hop : i * hop + win]
        rms[i] = float(np.sqrt(np.mean(fr * fr)))
        zcr[i] = float(np.mean(fr[:-1] * fr[1:] < 0.0))
    v_peak = float(np.max(rms[: max(1, int(nf * 0.70))]))
    if v_peak < 0.005:
        return int(n * 0.65)
    bnd = None
    if c_id in FRICATIVE_IDS:
        for i in range(nf - 1, max(1, int(nf * 0.25)), -1):
            if rms[i] >= v_peak * 0.30 and zcr[i] < 0.21:
                bnd = i + 1
                break
    else:
        for i in range(nf - 1, max(1, int(nf * 0.25)), -1):
            if rms[i] >= v_peak * 0.32:
                bnd = i + 1
                break
    pos = bnd * hop if bnd is not None else int(n * 0.65)
    return int(np.clip(pos, int(n * 0.35), int(n * 0.85)))


def find_vv_boundary(win: np.ndarray, sr: int) -> int:
    n = len(win)
    frame = max(128, int(sr * 0.020))
    hop = max(40, int(sr * 0.008))
    if n < frame * 4:
        return n // 2
    hw = np.hanning(frame).astype(np.float32)
    specs = []
    for pos in range(0, n - frame + 1, hop):
        mag = np.abs(np.fft.rfft(win[pos : pos + frame] * hw))
        specs.append(mag / (float(np.sum(mag)) + 1e-8))
    arr = np.asarray(specs, dtype=np.float32)
    m = len(arr)
    if m < 6:
        return n // 2
    lo, hi = max(2, int(m * 0.15)), min(m - 2, int(m * 0.85))
    best_i, best_d = m // 2, -1.0
    for i in range(lo, hi):
        d = float(np.sum(np.abs(np.mean(arr[max(0, i - 4) : i], axis=0) - np.mean(arr[i : min(m, i + 4)], axis=0))))
        if d > best_d:
            best_d, best_i = d, i
    return min(n - 1, best_i * hop + frame // 2)


def extract_pitch_marks(pcm: np.ndarray, boundary_sample: int, left_id: int, right_id: int,
                        expected_hz: float) -> Tuple[List[Tuple[int, int, int]], int]:
    """
    Computes Nikolai-compatible pitch-mark frames: list of (pos, len, period) and boundary_frame_idx.
    Voiced spans track consistent glottal negative peaks locked near expected_hz;
    unvoiced spans (silence and voiceless consonants) use 160-sample unvoiced frames (period=0).
    """
    n = len(pcm)
    if n <= 0:
        return [(0, 1, 0)], 0
    bnd = int(np.clip(boundary_sample, 0, n))

    left_voiced = (left_id in VOWEL_IDS) or (left_id in VOICED_CONS)
    right_voiced = (right_id in VOWEL_IDS) or (right_id in VOICED_CONS)

    def make_unvoiced(s0: int, s1: int) -> List[Tuple[int, int, int]]:
        frames = []
        p = s0
        while p < s1:
            ln = min(UNVOICED_STEP, s1 - p)
            frames.append((p, ln, 0))
            p += UNVOICED_STEP
        return frames

    def make_voiced(s0: int, s1: int) -> List[Tuple[int, int, int]]:
        min_v_len = max(40, int(round(SR * 0.0025)))
        if s1 - s0 < min_v_len:
            return make_unvoiced(s0, s1)
        seg = pcm[s0:s1].astype(np.float64)
        min_T = max(24.0, SR / 650.0)
        max_T = max(min_T + 16.0, SR / 55.0)
        exp_T = float(np.clip(SR / max(expected_hz, 55.0), min_T, max_T))

        # Smooth low-pass around 1.85 * expected_hz to expose clean glottal fundamental without high-formant jitter
        cutoff = min(SR * 0.40, max(320.0, expected_hz * 1.85))
        if len(seg) > 24:
            b_lp, a_lp = butter(3, cutoff / (SR * 0.5), btype="low")
            lp = filtfilt(b_lp, a_lp, seg)
        else:
            lp = seg

        # Anchor on the strongest negative peak inside the central 50% of the voiced span
        c0 = len(seg) // 4
        c1 = max(c0 + 1, (len(seg) * 3) // 4)
        anchor = c0 + int(np.argmin(lp[c0:c1]))
        min_step = max(18, int(round(SR * 0.0011)))

        marks = [anchor]
        # March forward (track smooth lp trough directly so zero high-frequency jitter!)
        cur = anchor
        t_est = exp_T
        while True:
            lo = int(round(cur + t_est * 0.85))
            hi = int(round(cur + t_est * 1.15))
            if lo >= len(seg):
                break
            hi = min(len(seg), max(lo + 1, hi))
            cand = lo + int(np.argmin(lp[lo:hi]))
            if cand <= cur + min_step:
                break
            t_est = 0.82 * t_est + 0.18 * (cand - cur)
            t_est = float(np.clip(t_est, exp_T * 0.86, exp_T * 1.16))
            marks.append(cand)
            cur = cand

        # March backward
        cur = anchor
        t_est = exp_T
        back = []
        while True:
            hi = int(round(cur - t_est * 0.85))
            lo = int(round(cur - t_est * 1.15))
            if hi <= 0:
                break
            lo = max(0, min(lo, hi - 1))
            cand = lo + int(np.argmin(lp[lo:hi]))
            if cand >= cur - min_step:
                break
            t_est = 0.82 * t_est + 0.18 * (cur - cand)
            t_est = float(np.clip(t_est, exp_T * 0.86, exp_T * 1.16))
            back.append(cand)
            cur = cand

        marks = sorted(set(back + marks))
        if len(marks) < 2:
            # Synthesize uniform grid at exp_T
            step = int(round(exp_T))
            marks = list(range(0, len(seg), step))
        # Ensure we cover the start if first mark is far from 0
        while marks[0] > exp_T * 0.85:
            marks.insert(0, max(0, int(round(marks[0] - exp_T))))

        min_per_i = max(24, int(round(SR * 0.0015)))
        max_per_i = max(360, int(round(SR * 0.024)))
        frames: List[Tuple[int, int, int]] = []
        for idx, m in enumerate(marks):
            nxt = marks[idx + 1] if idx + 1 < len(marks) else len(seg)
            per = (marks[idx + 1] - m) if idx + 1 < len(marks) else (
                (m - marks[idx - 1]) if idx > 0 else int(round(exp_T))
            )
            per = int(np.clip(per, min_per_i, max_per_i))
            ln = max(1, nxt - m)
            frames.append((s0 + m, ln, per))
        return frames

    # If BOTH sides are voiced, track pitch marks continuously across the whole diphone
    # so there is ZERO phase discontinuity across the boundary!
    if left_voiced and right_voiced:
        frames = make_voiced(0, n)
        bnd_idx = 0
        for i, (p, _ln, _per) in enumerate(frames):
            if p >= bnd:
                bnd_idx = i
                break
        else:
            bnd_idx = len(frames)
        return frames, bnd_idx

    left_frames = make_voiced(0, bnd) if left_voiced else make_unvoiced(0, bnd)
    bnd_idx = len(left_frames)
    right_frames = make_voiced(bnd, n) if right_voiced else make_unvoiced(bnd, n)
    frames = left_frames + right_frames
    if not frames:
        return [(0, n, 0)], 0
    # Fix last frame length cleanly
    p_last, _, per_last = frames[-1]
    frames[-1] = (p_last, max(1, n - p_last), per_last)
    return frames, min(bnd_idx, len(frames))


def extract_diphone_16k(seg44: np.ndarray, win_s44: int, win_e44: int, sr_in: int,
                        r1: int, r2: int) -> Tuple[Optional[np.ndarray], int, Optional[np.ndarray], Optional[np.ndarray]]:
    """
    Slices a VOCALOID ART recording into a 16 kHz float32 diphone + exact boundary sample.
    Also returns optional (c_head, c_tail) pure consonant pieces when C->V for synthesizing
    missing (#, C), (C, #), and (C1, C2) units!
    """
    seg = resample_to_16k(seg44, sr_in)
    scale = SR / float(sr_in)
    n = len(seg)
    if n < 200:
        return None, 0, None, None
    ws = int(np.clip(round(win_s44 * scale), 0, n - 1))
    we = int(np.clip(round(win_e44 * scale), ws + 1, n))

    # 1. # -> V
    if r1 == 0 and r2 in VOWEL_IDS:
        sub = seg[ws:]
        lead = trim_silence_idx(sub, SR, thresh=0.025, from_end=False, pad_ms=14.0, max_trim_ms=140.0)
        s0 = ws + lead
        piece = seg[s0 : min(n, s0 + int(SR * 0.115))].copy()
        if len(piece) < 320:
            return None, 0, None, None
        # Add 16ms quiet lead-in silence so '#' half is cleanly unvoiced
        sil = np.zeros(int(SR * 0.016), dtype=np.float32)
        fd = min(80, len(piece) // 4)
        piece[:fd] *= np.linspace(0.0, 1.0, fd, dtype=np.float32)
        out = np.concatenate([sil, piece])
        return out, len(sil), None, None

    # 2. V -> #
    if r1 in VOWEL_IDS and r2 == 0:
        sub = seg[:we]
        end_i = trim_silence_idx(sub, SR, thresh=0.015, from_end=True, pad_ms=14.0, max_trim_ms=140.0)
        s0 = max(0, end_i - int(SR * 0.115))
        piece = seg[s0:end_i].copy()
        if len(piece) < 320:
            return None, 0, None, None
        fd = min(140, len(piece) // 3)
        piece[-fd:] *= np.linspace(1.0, 0.0, fd, dtype=np.float32)
        sil = np.zeros(int(SR * 0.020), dtype=np.float32)
        out = np.concatenate([piece, sil])
        return out, len(piece), None, None

    # 3. # -> C (native Sil->C from ART)
    if r1 == 0 and r2 not in VOWEL_IDS and r2 > 0:
        sub = seg[ws:we]
        if len(sub) < int(SR * 0.025) or float(np.max(np.abs(sub))) < 0.01:
            return None, 0, None, None
        lead = trim_silence_idx(sub, SR, thresh=0.03, from_end=False, pad_ms=6.0, max_trim_ms=80.0)
        body = sub[lead : min(len(sub), lead + int(SR * 0.075))].copy()
        if len(body) < 200:
            return None, 0, None, None
        sil = np.zeros(int(SR * 0.018), dtype=np.float32)
        out = np.concatenate([sil, body])
        return out, len(sil), body, None

    # 4. C -> # (native C->Sil from ART)
    if r1 not in VOWEL_IDS and r1 > 0 and r2 == 0:
        sub = seg[:we]
        end_i = trim_silence_idx(sub, SR, thresh=0.02, from_end=True, pad_ms=10.0, max_trim_ms=120.0)
        s0 = max(0, end_i - int(SR * 0.085))
        body = seg[s0:end_i].copy()
        if len(body) < 200:
            return None, 0, None, None
        sil = np.zeros(int(SR * 0.020), dtype=np.float32)
        out = np.concatenate([body, sil])
        return out, len(body), None, body

    # 5. V1 -> V2
    if r1 in VOWEL_IDS and r2 in VOWEL_IDS:
        win = seg[ws:we]
        if len(win) < 400:
            pad = (480 - len(win)) // 2
            win = seg[max(0, ws - pad) : min(n, we + pad)]
        if len(win) > int(SR * 0.175):
            mid = find_vv_boundary(win, SR)
            half = int(SR * 0.075)
            s0 = max(0, mid - half)
            s1 = min(len(win), s0 + int(SR * 0.150))
            s0 = max(0, s1 - int(SR * 0.150))
            out = win[s0:s1].copy()
            return out, int(np.clip(mid - s0, 160, len(out) - 160)), None, None
        mid = find_vv_boundary(win, SR)
        return win.copy(), mid, None, None

    # 6. V -> C
    if r1 in VOWEL_IDS and r2 not in VOWEL_IDS and r2 > 0:
        end_i = we
        if r2 in STOP_IDS:
            sub_end = trim_silence_idx(seg[:end_i], SR, thresh=0.02, from_end=True, pad_ms=26.0, max_trim_ms=140.0)
            end_i = min(end_i, max(ws + int(SR * 0.045), sub_end))
            s0 = max(0, end_i - int(SR * 0.115))
            piece = seg[s0:end_i].copy()
            if len(piece) < 320:
                return None, 0, None, None
            bnd = find_vc_boundary(piece, SR, r2)
            # Soft taper into silent stop closure so zero stray release leaks
            fd = min(int(SR * 0.015), max(16, (len(piece) - bnd) // 2))
            piece[-fd:] *= np.linspace(1.0, 0.03, fd, dtype=np.float32)
            return piece, bnd, None, None
        if r2 in FRICATIVE_IDS and (we - ws) < int(SR * 0.080) and end_i < n:
            end_i = min(n, we + int(SR * 0.025))
        s0 = max(0, end_i - int(SR * 0.125))
        piece = seg[s0:end_i].copy()
        if len(piece) < 320:
            return None, 0, None, None
        bnd = find_vc_boundary(piece, SR, r2)
        return piece, bnd, None, None

    # 7. C -> V
    if r1 not in VOWEL_IDS and r1 > 0 and r2 in VOWEL_IDS:
        sub_win = seg[ws:we]
        lead = trim_silence_idx(sub_win, SR, thresh=0.018, from_end=False, pad_ms=6.0, max_trim_ms=100.0)
        s0 = ws + lead
        probe_end = min(n, max(we, s0 + int(SR * 0.220)))
        probe = seg[s0:probe_end]
        if len(probe) < 320:
            return None, 0, None, None
        bnd = find_cv_boundary(probe, SR, r1)
        v_tail = int(SR * 0.095)
        cv = probe[: min(len(probe), bnd + v_tail)].copy()
        if len(cv) < bnd + 200:
            return None, 0, None, None
        # Pure consonant head (before vowel onset) for synthesizing (#, C), (C, #), and (C1, C2)!
        c_end = max(160, bnd - int(SR * 0.003))
        c_pure = probe[: min(len(probe), c_end)].copy()
        if len(c_pure) >= 96:
            fd = min(48, len(c_pure) // 3)
            c_pure[-fd:] *= np.linspace(1.0, 0.05, fd, dtype=np.float32)
            # Ensure stops keep brief closure lead so clusters sound crisp
            if r1 in STOP_IDS and len(c_pure) < int(SR * 0.022):
                pad_z = np.zeros(int(SR * 0.012), dtype=np.float32)
                c_pure = np.concatenate([pad_z, c_pure])
        else:
            c_pure = None
        return cv, bnd, c_pure, c_pure

    return None, 0, None, None


def normalize_unit_rms(pcm: np.ndarray, target_rms: float = 0.14, max_gain: float = 6.0) -> np.ndarray:
    """Gentle RMS normalization so all diphones sit in a balanced dynamic range."""
    rms = float(np.sqrt(np.mean(pcm * pcm))) if len(pcm) else 0.0
    if rms < 1e-4:
        return pcm
    gain = min(max_gain, max(0.35, target_rms / rms))
    out = pcm * gain
    peak = float(np.max(np.abs(out)))
    if peak > 0.92:
        out = out * (0.92 / peak)
    return out


CORE_VOWELS = [PH["a0"], PH["e0"], PH["i0"], PH["o0"], PH["u0"], PH["y0"]]
CORE_CONS = list(range(1, 37))  # p .. x' (36 core Russian consonants incl. j, sh, zh, c, sc, ch)


def crossfade_join(a: np.ndarray, b: np.ndarray, cf_samples: int) -> Tuple[np.ndarray, int]:
    cf_eff = max(0, min(cf_samples, len(a) // 3, len(b) // 3))
    if cf_eff < 8:
        return np.concatenate([a, b]), len(a)
    out = np.zeros(len(a) + len(b) - cf_eff, dtype=np.float32)
    out[:len(a)] = a
    fade = np.linspace(0.0, 1.0, cf_eff, dtype=np.float32)
    out[len(a) - cf_eff : len(a)] = a[-cf_eff:] * (1.0 - fade) + b[:cf_eff] * fade
    out[len(a):] = b[cf_eff:]
    return out, len(a) - cf_eff // 2


def finalize_and_write_nvb(
    best: Dict[Tuple[int, int], Tuple[int, np.ndarray, int, float]],
    pure_cons: Dict[int, Tuple[int, np.ndarray, float]],
    pure_vowel: Dict[int, Tuple[int, np.ndarray, float]],
    j_cv: Dict[int, Tuple[int, np.ndarray, int, float]],
    target_hz: float,
    out_nvb: str,
) -> None:
    """Completes Russian diphone matrix (mirrors, CV, VC, VV, edges, 36x36 C-C, softV) and packs NVB1."""
    # Mirror r/r' -> l/l', sh -> sc, u0 -> y0 ONLY when native slots are absent
    for src_p, dst_p in ((PH["r"], PH["l"]), (PH["r'"], PH["l'"]), (PH["sh"], PH["sc"]), (PH["u0"], PH["y0"])):
        if dst_p not in pure_cons and src_p in pure_cons and dst_p in CORE_CONS:
            pure_cons[dst_p] = (1, pure_cons[src_p][1], pure_cons[src_p][2])
        if dst_p not in pure_vowel and src_p in pure_vowel and dst_p in CORE_VOWELS:
            pure_vowel[dst_p] = (1, pure_vowel[src_p][1], pure_vowel[src_p][2])
        for (r1, r2), val in list(best.items()):
            nr1 = dst_p if r1 == src_p else r1
            nr2 = dst_p if r2 == src_p else r2
            if (nr1, nr2) != (r1, r2) and (nr1, nr2) not in best:
                best[(nr1, nr2)] = (max(1, val[0] - 2), val[1], val[2], val[3])

    # Mirror missing palatalized/hard consonants in pure_cons so every Russian consonant exists
    for c_id in CORE_CONS:
        if c_id in pure_cons:
            continue
        lbl = PHONE_LABELS[c_id].strip()
        if lbl.endswith("'"):
            hard_id = PH.get(lbl[:-1])
            if hard_id in pure_cons:
                pure_cons[c_id] = (1, pure_cons[hard_id][1], pure_cons[hard_id][2])
        else:
            soft_id = PH.get(lbl + "'")
            if soft_id in pure_cons:
                pure_cons[c_id] = (1, pure_cons[soft_id][1], pure_cons[soft_id][2])

    # Fallback vowel template for y0 from u0/i0 if still absent
    if PH["y0"] not in pure_vowel and PH["u0"] in pure_vowel:
        pure_vowel[PH["y0"]] = (1, pure_vowel[PH["u0"]][1], pure_vowel[PH["u0"]][2])

    # Guarantee (#, V) and (V, #) for every core vowel
    for v_id in CORE_VOWELS:
        if v_id not in pure_vowel:
            continue
        _vp, v_pcm, v_hz = pure_vowel[v_id]
        if (0, v_id) not in best:
            piece = v_pcm.copy()
            fd = min(80, len(piece) // 4)
            piece[:fd] *= np.linspace(0.0, 1.0, fd, dtype=np.float32)
            sil = np.zeros(int(SR * 0.016), dtype=np.float32)
            best[(0, v_id)] = (1, np.concatenate([sil, piece]), len(sil), v_hz)
        if (v_id, 0) not in best:
            piece = v_pcm.copy()
            fd = min(140, len(piece) // 3)
            piece[-fd:] *= np.linspace(1.0, 0.0, fd, dtype=np.float32)
            sil = np.zeros(int(SR * 0.020), dtype=np.float32)
            best[(v_id, 0)] = (1, np.concatenate([piece, sil]), len(piece), v_hz)

    # Complete missing (C, V) and (C', soft_V) so Russian NEVER drops a vowel or devoices v->f!
    synth_cv = 0
    for c_id in CORE_CONS:
        if c_id not in pure_cons:
            continue
        _cp, c_pcm, c_hz = pure_cons[c_id]
        lbl = PHONE_LABELS[c_id].strip()
        hard_id = PH.get(lbl[:-1]) if lbl.endswith("'") else None
        for v_id in CORE_VOWELS:
            if (c_id, v_id) not in best and v_id in pure_vowel:
                _vp, v_pcm, v_hz = pure_vowel[v_id]
                # For soft consonant + a/e/o/u: splice C' + short palatal j-glide into V (e.g. d'+O0 -> дё, v'+E0 -> ве!)
                if c_id in SOFT_CONS and c_id != PH["j"] and v_id in j_cv:
                    _jp, j_pcm, j_bnd, j_hz = j_cv[v_id]
                    j_keep = min(j_bnd, int(SR * 0.020))
                    j_part = j_pcm[max(0, j_bnd - j_keep):]
                    out, bnd = crossfade_join(c_pcm, j_part, int(SR * 0.005))
                    best[(c_id, v_id)] = (2, out, bnd, 0.5 * (c_hz + j_hz))
                    synth_cv += 1
                elif hard_id is not None and (hard_id, v_id) in best and v_id == PH["i0"]:
                    val = best[(hard_id, v_id)]
                    best[(c_id, v_id)] = (2, val[1], val[2], val[3])
                    synth_cv += 1
                else:
                    out, bnd = crossfade_join(c_pcm, v_pcm, int(SR * 0.008))
                    best[(c_id, v_id)] = (2, out, bnd, 0.5 * (c_hz + v_hz))
                    synth_cv += 1
            # Ensure soft consonant + soft vowel allophone (A0/E0/O0/U0) is always populated
            if c_id in SOFT_CONS and v_id in SOFT_VOWEL_FOR:
                sv_id = SOFT_VOWEL_FOR[v_id]
                if (c_id, sv_id) not in best and (c_id, v_id) in best:
                    val = best[(c_id, v_id)]
                    best[(c_id, sv_id)] = (max(1, val[0] - 1), val[1], val[2], val[3])
                    synth_cv += 1

    # Complete missing (V, C) across all core vowels x core consonants
    synth_vc = 0
    for v_id in CORE_VOWELS:
        if v_id not in pure_vowel:
            continue
        _vp, v_pcm, v_hz = pure_vowel[v_id]
        for c_id in CORE_CONS:
            if (v_id, c_id) in best:
                continue
            lbl = PHONE_LABELS[c_id].strip()
            hard_id = PH.get(lbl[:-1]) if lbl.endswith("'") else None
            if hard_id is not None and (v_id, hard_id) in best:
                val = best[(v_id, hard_id)]
                best[(v_id, c_id)] = (2, val[1], val[2], val[3])
                synth_vc += 1
            elif c_id in pure_cons:
                _cp, c_pcm, c_hz = pure_cons[c_id]
                if c_id in STOP_IDS:
                    v_end = v_pcm.copy()
                    fd = min(int(SR * 0.012), len(v_end) // 3)
                    v_end[-fd:] *= np.linspace(1.0, 0.03, fd, dtype=np.float32)
                    gap = np.zeros(int(SR * 0.018), dtype=np.float32)
                    out = np.concatenate([v_end, gap])
                    best[(v_id, c_id)] = (1, out, len(v_end) - fd // 2, v_hz)
                else:
                    out, bnd = crossfade_join(v_pcm, c_pcm[:min(len(c_pcm), int(SR * 0.060))], int(SR * 0.008))
                    best[(v_id, c_id)] = (1, out, bnd, 0.5 * (v_hz + c_hz))
                synth_vc += 1

    # Complete missing (V1, V2) across all 6x6 core vowels
    for v1 in CORE_VOWELS:
        if v1 not in pure_vowel:
            continue
        for v2 in CORE_VOWELS:
            if (v1, v2) not in best and v2 in pure_vowel:
                out, bnd = crossfade_join(pure_vowel[v1][1], pure_vowel[v2][1], int(SR * 0.014))
                best[(v1, v2)] = (1, out, bnd, 0.5 * (pure_vowel[v1][2] + pure_vowel[v2][2]))

    # Synthesize missing (#, C) and (C, #) from pure_cons so every consonant starts/ends cleanly!
    synth_edges = 0
    for c_id, (_pr, c_pcm, c_hz) in pure_cons.items():
        if (0, c_id) not in best:
            sil = np.zeros(int(SR * 0.018), dtype=np.float32)
            out = np.concatenate([sil, c_pcm])
            best[(0, c_id)] = (1, out, len(sil), c_hz)
            synth_edges += 1
        if (c_id, 0) not in best:
            sil = np.zeros(int(SR * 0.020), dtype=np.float32)
            out = np.concatenate([c_pcm, sil])
            best[(c_id, 0)] = (1, out, len(c_pcm), c_hz)
            synth_edges += 1

    # Synthesize missing (C1, C2) consonant clusters cleanly (adaptive crossfade, NEVER drops stops!)
    synth_cc = 0
    cf = int(SR * 0.006)
    for c1 in CORE_CONS:
        if c1 not in pure_cons:
            continue
        _p1, pcm1, hz1 = pure_cons[c1]
        p1_use = pcm1[-min(len(pcm1), int(SR * 0.055)):].copy()
        for c2 in CORE_CONS:
            if (c1, c2) in best or c2 not in pure_cons:
                continue
            _p2, pcm2, hz2 = pure_cons[c2]
            p2_use = pcm2[:min(len(pcm2), int(SR * 0.055))].copy()
            if c2 in STOP_IDS:
                gap = np.zeros(int(SR * 0.012), dtype=np.float32)
                out = np.concatenate([p1_use, gap, p2_use])
                bnd = len(p1_use) + len(gap) // 2
            else:
                out, bnd = crossfade_join(p1_use, p2_use, cf)
            best[(c1, c2)] = (1, out, bnd, 0.5 * (hz1 + hz2))
            synth_cc += 1

    # Ensure (#, #) silence unit exists
    if (0, 0) not in best:
        best[(0, 0)] = (10, np.zeros(int(SR * 0.040), dtype=np.float32), int(SR * 0.020), target_hz)

    # Populate soft_V -> C / soft_V -> # / soft_V -> V copies from core vowels for seamless soft syllables
    soft_copies = 0
    for core_v, soft_v in SOFT_VOWEL_FOR.items():
        for (r1, r2), val in list(best.items()):
            if r1 == core_v and (soft_v, r2) not in best:
                best[(soft_v, r2)] = (max(1, val[0] - 1), val[1], val[2], val[3])
                soft_copies += 1

    print(f"Prepared {len(best)} total diphone units "
          f"(CV={synth_cv}, VC={synth_vc}, edges={synth_edges}, C-C={synth_cc}, softV={soft_copies})")

    # Build pitch marks & pack into NVB1 binary file
    pcm_chunks: List[np.ndarray] = []
    unit_records = []
    cur_sample = 0

    for (r1, r2) in sorted(best.keys()):
        _prio, pcm_f, bnd, u_hz = best[(r1, r2)]
        if r1 != 0 or r2 != 0:
            t_rms = 0.14 if (r1 in VOWEL_IDS or r2 in VOWEL_IDS) else 0.07
            pcm_f = normalize_unit_rms(pcm_f, target_rms=t_rms)
        pcm_i16 = np.clip(np.round(pcm_f * 32767.0), -32768, 32767).astype("<i2")
        frames, bnd_frame = extract_pitch_marks(pcm_f, bnd, r1, r2, u_hz)
        rms = float(np.sqrt(np.mean(pcm_i16.astype(np.float64) ** 2))) if len(pcm_i16) else 0.0

        unit_records.append((r1, r2, cur_sample, len(pcm_i16), bnd_frame, rms, frames))
        pcm_chunks.append(pcm_i16)
        cur_sample += len(pcm_i16)

    os.makedirs(os.path.dirname(os.path.abspath(out_nvb)), exist_ok=True)
    all_pcm = np.concatenate(pcm_chunks) if pcm_chunks else np.zeros(1, dtype="<i2")

    with open(out_nvb, "wb") as f:
        f.write(struct.pack("<4sIfIIIII", b"NVB1", SR, float(target_hz), len(unit_records), len(all_pcm), 0, 0, 0))
        for r1, r2, start, length, bnd_fr, rms, frames in unit_records:
            f.write(struct.pack("<BBHIIIf", r1, r2, len(frames), start, length, bnd_fr, rms))
            for pos, ln, per in frames:
                f.write(struct.pack("<iii", pos, ln, per))
        f.write(all_pcm.tobytes())

    mb = os.path.getsize(out_nvb) / (1024.0 * 1024.0)
    print(f"Wrote {out_nvb}: {mb:.2f} MB ({len(unit_records)} units, baseF0={target_hz:.1f} Hz)")


def convert_vocaloid_to_nvb(source_path: str, out_nvb: str, layer_hint: str = "") -> None:
    import vocaloid_parser as vp

    bank = vp.load_vocaloid_bank(source_path, verify_ddb=True)
    target_hz: Optional[float] = None
    chosen_layer = layer_hint or bank.default_layer
    for lyr in bank.layers:
        if lyr.label.lower() == chosen_layer.lower():
            target_hz = lyr.median_hz
            chosen_layer = lyr.label
            break
    if target_hz is None:
        all_hz = [t.pitch_hz for ts in bank.diphones.values() for t in ts if t.pitch_hz]
        target_hz = float(np.median(all_hz)) if all_hz else 240.0

    print(f"Loaded VOCALOID '{bank.name}': {len(bank.diphones)} ART diphones, "
          f"layer='{chosen_layer}' ({target_hz:.1f} Hz)")

    best: Dict[Tuple[int, int], Tuple[int, np.ndarray, int, float]] = {}
    pure_cons: Dict[int, Tuple[int, np.ndarray, float]] = {}
    pure_vowel: Dict[int, Tuple[int, np.ndarray, float]] = {}
    j_cv: Dict[int, Tuple[int, np.ndarray, int, float]] = {}

    with open(bank.ddb_path, "rb") as ddb_f:
        for (p1, p2), takes in bank.diphones.items():
            targets = map_vocaloid_pair(p1, p2)
            if not targets:
                continue
            take = vp.select_take_for_layer(takes, target_hz)
            try:
                seg44, sr_in, cut_b = vp.read_take_audio(ddb_f, take)
            except (ValueError, OSError, OverflowError):
                continue
            win_s44 = cut_b // 2
            win_e44 = win_s44 + take.epr_frames * vp.EPR_HOP_SAMPLES
            take_hz = take.pitch_hz or target_hz

            for r1, r2, prio in targets:
                if (r1, r2) in best and best[(r1, r2)][0] >= prio:
                    continue
                pcm16, bnd, c_head, c_tail = extract_diphone_16k(seg44, win_s44, win_e44, sr_in, r1, r2)
                if pcm16 is None or len(pcm16) < 160:
                    continue
                best[(r1, r2)] = (prio, pcm16, bnd, take_hz)
                if c_head is not None and r1 not in VOWEL_IDS and r1 > 0:
                    c_prio = prio + (3 if r2 == PH["a0"] else 2 if r2 in (PH["o0"], PH["u0"]) else 0)
                    if r1 not in pure_cons or pure_cons[r1][0] < c_prio:
                        pure_cons[r1] = (c_prio, c_head, take_hz)
                if c_tail is not None and r1 not in VOWEL_IDS and r1 > 0 and r2 == 0:
                    if r1 not in pure_cons or pure_cons[r1][0] < prio + 4:
                        pure_cons[r1] = (prio + 4, c_tail, take_hz)
                if r1 == 0 and r2 in CORE_VOWELS:
                    v_seg = pcm16[min(len(pcm16) - 1, bnd + int(SR * 0.015)):].copy()
                    if len(v_seg) >= int(SR * 0.045) and (r2 not in pure_vowel or pure_vowel[r2][0] < prio):
                        pure_vowel[r2] = (prio, v_seg[:int(SR * 0.095)], take_hz)
                elif r1 in CORE_VOWELS and r2 == 0:
                    v_seg = pcm16[:max(1, bnd - int(SR * 0.015))].copy()
                    if len(v_seg) >= int(SR * 0.045) and (r1 not in pure_vowel or pure_vowel[r1][0] < prio - 1):
                        pure_vowel[r1] = (prio - 1, v_seg[-int(SR * 0.095):], take_hz)
                elif r2 in CORE_VOWELS and r1 > 0 and r1 not in VOWEL_IDS:
                    v_seg = pcm16[min(len(pcm16) - 1, bnd + int(SR * 0.018)):].copy()
                    if len(v_seg) >= int(SR * 0.045) and (r2 not in pure_vowel or pure_vowel[r2][0] < prio - 5):
                        pure_vowel[r2] = (prio - 5, v_seg[:int(SR * 0.095)], take_hz)
                if r1 == PH["j"] and r2 in CORE_VOWELS:
                    if r2 not in j_cv or j_cv[r2][0] < prio:
                        j_cv[r2] = (prio, pcm16, bnd, take_hz)

    finalize_and_write_nvb(best, pure_cons, pure_vowel, j_cv, target_hz, out_nvb)


# ============================================================================
# UTAU (oto.ini: CV / VCV / CVVC / Multipitch / Hiragana / Katakana / Romaji)
# ============================================================================
_UTAU_BAD_FOLDERS = ("おまけ", "エクストラ", "サンプル", "sample", "bonus", "extra", "breath", "弱", "息")
_UTAU_BAD_CHARS = ("強", "弱", "息", "↓", "↑", "・", "★", "☆", "?", "!", "*")

# Japanese kana/romaji syllable -> (nikolai_cons_or_None, nikolai_vowel_or_None, prio)
_UTAU_SYLLABLES: Dict[str, Tuple[Optional[int], Optional[int], int]] = {
    # Pure vowels
    "あ": (None, PH["a0"], 10), "い": (None, PH["i0"], 10), "う": (None, PH["u0"], 10),
    "え": (None, PH["e0"], 10), "お": (None, PH["o0"], 10),
    # K / K' / G / G'
    "か": (PH["k"], PH["a0"], 10), "く": (PH["k"], PH["u0"], 10), "け": (PH["k"], PH["e0"], 10), "こ": (PH["k"], PH["o0"], 10),
    "き": (PH["k'"], PH["i0"], 12), "きゃ": (PH["k'"], PH["a0"], 12), "きゅ": (PH["k'"], PH["u0"], 12),
    "きぇ": (PH["k'"], PH["e0"], 12), "きょ": (PH["k'"], PH["o0"], 12),
    "が": (PH["g"], PH["a0"], 10), "ぐ": (PH["g"], PH["u0"], 10), "げ": (PH["g"], PH["e0"], 10), "ご": (PH["g"], PH["o0"], 10),
    "ぎ": (PH["g'"], PH["i0"], 12), "ぎゃ": (PH["g'"], PH["a0"], 12), "ぎゅ": (PH["g'"], PH["u0"], 12),
    "ぎぇ": (PH["g'"], PH["e0"], 12), "ぎょ": (PH["g'"], PH["o0"], 12),
    # S / S' / SH / Z / Z' / ZH
    "さ": (PH["s"], PH["a0"], 10), "す": (PH["s"], PH["u0"], 10), "せ": (PH["s"], PH["e0"], 10), "そ": (PH["s"], PH["o0"], 10),
    "すぃ": (PH["s'"], PH["i0"], 13),
    "し": (PH["sh"], PH["i0"], 10), "しゃ": (PH["sh"], PH["a0"], 10), "しゅ": (PH["sh"], PH["u0"], 10),
    "しぇ": (PH["sh"], PH["e0"], 10), "しょ": (PH["sh"], PH["o0"], 10),
    "ざ": (PH["z"], PH["a0"], 10), "ず": (PH["z"], PH["u0"], 10), "ぜ": (PH["z"], PH["e0"], 10), "ぞ": (PH["z"], PH["o0"], 10),
    "ずぃ": (PH["z'"], PH["i0"], 13), "づ": (PH["z"], PH["u0"], 7),
    "じ": (PH["zh"], PH["i0"], 10), "じゃ": (PH["zh"], PH["a0"], 10), "じゅ": (PH["zh"], PH["u0"], 10),
    "じぇ": (PH["zh"], PH["e0"], 10), "じょ": (PH["zh"], PH["o0"], 10), "ぢ": (PH["zh"], PH["i0"], 7),
    # T / T' / TS / CH / D / D'
    "た": (PH["t"], PH["a0"], 10), "て": (PH["t"], PH["e0"], 10), "と": (PH["t"], PH["o0"], 10), "とぅ": (PH["t"], PH["u0"], 11),
    "てぃ": (PH["t'"], PH["i0"], 13), "てゃ": (PH["t'"], PH["a0"], 12), "てゅ": (PH["t'"], PH["u0"], 12), "てょ": (PH["t'"], PH["o0"], 12),
    "つ": (PH["c"], PH["u0"], 10), "つぁ": (PH["c"], PH["a0"], 10), "つぃ": (PH["c"], PH["i0"], 10),
    "つぇ": (PH["c"], PH["e0"], 10), "つぉ": (PH["c"], PH["o0"], 10),
    "ち": (PH["ch"], PH["i0"], 10), "ちゃ": (PH["ch"], PH["a0"], 10), "ちゅ": (PH["ch"], PH["u0"], 10),
    "ちぇ": (PH["ch"], PH["e0"], 10), "ちょ": (PH["ch"], PH["o0"], 10),
    "だ": (PH["d"], PH["a0"], 10), "で": (PH["d"], PH["e0"], 10), "ど": (PH["d"], PH["o0"], 10), "どぅ": (PH["d"], PH["u0"], 11),
    "でぃ": (PH["d'"], PH["i0"], 13), "でゃ": (PH["d'"], PH["a0"], 12), "でゅ": (PH["d'"], PH["u0"], 12), "でょ": (PH["d'"], PH["o0"], 12),
    # N / N'
    "な": (PH["n"], PH["a0"], 10), "ぬ": (PH["n"], PH["u0"], 10), "ね": (PH["n"], PH["e0"], 10), "の": (PH["n"], PH["o0"], 10),
    "に": (PH["n'"], PH["i0"], 13), "にゃ": (PH["n'"], PH["a0"], 13), "にゅ": (PH["n'"], PH["u0"], 13),
    "にぇ": (PH["n'"], PH["e0"], 13), "にょ": (PH["n'"], PH["o0"], 13),
    "ん": (PH["n"], None, 10),
    # H / X / X' / F / F'
    "は": (PH["x"], PH["a0"], 10), "へ": (PH["x"], PH["e0"], 10), "ほ": (PH["x"], PH["o0"], 10),
    "ひ": (PH["x'"], PH["i0"], 12), "ひゃ": (PH["x'"], PH["a0"], 12), "ひゅ": (PH["x'"], PH["u0"], 12),
    "ひぇ": (PH["x'"], PH["e0"], 12), "ひょ": (PH["x'"], PH["o0"], 12),
    "ふ": (PH["f"], PH["u0"], 10), "ふぁ": (PH["f"], PH["a0"], 10), "ふぉ": (PH["f"], PH["o0"], 10),
    "ふぃ": (PH["f'"], PH["i0"], 12), "ふぇ": (PH["f'"], PH["e0"], 12),
    # B / B' / P / P' / M / M'
    "ば": (PH["b"], PH["a0"], 10), "ぶ": (PH["b"], PH["u0"], 10), "べ": (PH["b"], PH["e0"], 10), "ぼ": (PH["b"], PH["o0"], 10),
    "び": (PH["b'"], PH["i0"], 12), "びゃ": (PH["b'"], PH["a0"], 12), "びゅ": (PH["b'"], PH["u0"], 12),
    "びぇ": (PH["b'"], PH["e0"], 12), "びょ": (PH["b'"], PH["o0"], 12),
    "ぱ": (PH["p"], PH["a0"], 10), "ぷ": (PH["p"], PH["u0"], 10), "ぺ": (PH["p"], PH["e0"], 10), "ぽ": (PH["p"], PH["o0"], 10),
    "ぴ": (PH["p'"], PH["i0"], 12), "ぴゃ": (PH["p'"], PH["a0"], 12), "ぴゅ": (PH["p'"], PH["u0"], 12),
    "ぴぇ": (PH["p'"], PH["e0"], 12), "ぴょ": (PH["p'"], PH["o0"], 12),
    "ま": (PH["m"], PH["a0"], 10), "む": (PH["m"], PH["u0"], 10), "め": (PH["m"], PH["e0"], 10), "も": (PH["m"], PH["o0"], 10),
    "み": (PH["m'"], PH["i0"], 12), "みゃ": (PH["m'"], PH["a0"], 12), "みゅ": (PH["m'"], PH["u0"], 12),
    "みぇ": (PH["m'"], PH["e0"], 12), "みょ": (PH["m'"], PH["o0"], 12),
    # J / R / R'
    "や": (PH["j"], PH["a0"], 10), "ゆ": (PH["j"], PH["u0"], 10), "いぇ": (PH["j"], PH["e0"], 10), "よ": (PH["j"], PH["o0"], 10),
    "ら": (PH["r"], PH["a0"], 10), "る": (PH["r"], PH["u0"], 10), "れ": (PH["r"], PH["e0"], 10), "ろ": (PH["r"], PH["o0"], 10),
    "り": (PH["r'"], PH["i0"], 13), "りゃ": (PH["r'"], PH["a0"], 13), "りゅ": (PH["r'"], PH["u0"], 13),
    "りぇ": (PH["r'"], PH["e0"], 13), "りょ": (PH["r'"], PH["o0"], 13),
    # V / V' / W (Katakana/Hiragana ヴ beats わ!)
    "ゔぁ": (PH["v"], PH["a0"], 14), "ゔ": (PH["v"], PH["u0"], 14), "ゔぉ": (PH["v"], PH["o0"], 14),
    "ゔぃ": (PH["v'"], PH["i0"], 14), "ゔぇ": (PH["v'"], PH["e0"], 14),
    "わ": (PH["v"], PH["a0"], 8), "うぉ": (PH["v"], PH["o0"], 8), "を": (PH["v"], PH["o0"], 7),
    "うぃ": (PH["v'"], PH["i0"], 8), "うぇ": (PH["v'"], PH["e0"], 8),
}

# Add full Romaji CV/V table (also supports multilingual/English/Russian Romaji UTAU banks)
_UTAU_ROMAJI_V = {"a": PH["a0"], "e": PH["e0"], "i": PH["i0"], "o": PH["o0"], "u": PH["u0"], "y": PH["y0"]}
_UTAU_ROMAJI_C = {
    "": None, "p": PH["p"], "p'": PH["p'"], "py": PH["p'"],
    "b": PH["b"], "b'": PH["b'"], "by": PH["b'"],
    "m": PH["m"], "m'": PH["m'"], "my": PH["m'"],
    "f": PH["f"], "f'": PH["f'"], "fy": PH["f'"],
    "v": PH["v"], "v'": PH["v'"], "vy": PH["v'"], "w": PH["v"],
    "t": PH["t"], "t'": PH["t'"], "ty": PH["t'"],
    "d": PH["d"], "d'": PH["d'"], "dy": PH["d'"],
    "n": PH["n"], "n'": PH["n'"], "ny": PH["n'"],
    "s": PH["s"], "s'": PH["s'"], "sy": PH["s'"],
    "z": PH["z"], "z'": PH["z'"], "zy": PH["z'"],
    "sh": PH["sh"], "zh": PH["zh"], "j": PH["zh"],
    "ts": PH["c"], "ch": PH["ch"],
    "l": PH["l"], "l'": PH["l'"], "ly": PH["l'"],
    "r": PH["r"], "r'": PH["r'"], "ry": PH["r'"],
    "k": PH["k"], "k'": PH["k'"], "ky": PH["k'"],
    "g": PH["g"], "g'": PH["g'"], "gy": PH["g'"],
    "h": PH["x"], "x": PH["x"], "hy": PH["x'"], "x'": PH["x'"],
}
for _rc, _cid in _UTAU_ROMAJI_C.items():
    for _rv, _vid in _UTAU_ROMAJI_V.items():
        if _rc == "" and _rv == "y":
            continue
        _q = 12 if _rc in ("v", "v'", "l", "l'", "ly", "zh", "ny", "ry", "sy", "zy", "ty", "dy") else 9
        _UTAU_SYLLABLES.setdefault(_rc + _rv, (_cid, _vid, _q))
for _rv, _vid in (("a", PH["a0"]), ("e", PH["e0"]), ("i", PH["i0"]), ("o", PH["o0"]), ("u", PH["u0"])):
    _UTAU_SYLLABLES.setdefault("y" + _rv, (PH["j"], _vid, 10))
_UTAU_SYLLABLES.setdefault("hu", (PH["f"], PH["u0"], 9))
_UTAU_SYLLABLES.setdefault("n", (PH["n"], None, 8))

_UTAU_PREV_V = {
    "a": PH["a0"], "i": PH["i0"], "u": PH["u0"], "e": PH["e0"], "o": PH["o0"], "y": PH["y0"],
    "あ": PH["a0"], "い": PH["i0"], "う": PH["u0"], "え": PH["e0"], "お": PH["o0"],
}
_UTAU_VC_CONS = {k: v for k, v in _UTAU_ROMAJI_C.items() if k}
_UTAU_VC_CONS["y"] = PH["j"]


def _load_utau_module(mod_name: str, filename: str):
    path = os.path.join(_UTAU_ROOT, filename)
    if not os.path.isfile(path):
        raise ValueError(f"UTAU helper not found: {path}")
    mod = sys.modules.get(mod_name)
    if mod is None:
        spec = importlib.util.spec_from_file_location(mod_name, path)
        if spec is None or spec.loader is None:
            raise ValueError(f"Cannot load {path}")
        mod = importlib.util.module_from_spec(spec)
        sys.modules[mod_name] = mod
        spec.loader.exec_module(mod)
    return mod


def _load_wav_mono_float(path: str) -> Tuple[np.ndarray, int]:
    try:
        import soundfile as sf
        data, sr = sf.read(path, dtype="float32", always_2d=False)
        if data.ndim > 1:
            data = np.mean(data, axis=1)
        return data.astype(np.float32), int(sr)
    except Exception:
        with wave.open(path, "rb") as w:
            ch = w.getnchannels()
            sw = w.getsampwidth()
            sr = w.getframerate()
            raw = w.readframes(w.getnframes())
        if sw == 1:
            arr = (np.frombuffer(raw, dtype=np.uint8).astype(np.float32) - 128.0) / 128.0
        elif sw == 2:
            arr = np.frombuffer(raw, dtype="<i2").astype(np.float32) / 32768.0
        elif sw == 4:
            arr = np.frombuffer(raw, dtype="<i4").astype(np.float32) / 2147483648.0
        else:
            raise ValueError(f"Unsupported WAV width {sw}: {path}")
        if ch > 1:
            arr = arr.reshape(-1, ch).mean(axis=1)
        return arr.astype(np.float32), int(sr)


def _norm_utau_alias(alias: str) -> str:
    alias = unicodedata.normalize("NFKC", alias).lower().replace("’", "'")
    return " ".join("".join(chr(ord(ch) - 0x60) if "ァ" <= ch <= "ヶ" else ch for ch in alias).split())


def _parse_utau_alias(alias: str):
    """Returns (kind, prev_v_or_None, cons_or_None, vowel_or_None, prio) or None."""
    if not alias or any(ch in alias for ch in _UTAU_BAD_CHARS):
        return None
    alias = _norm_utau_alias(alias)
    prefix, space, syl = alias.partition(" ")
    if not space:
        prefix, syl = "", alias
    prev_v = _UTAU_PREV_V.get(prefix)
    if space and prefix != "-" and prev_v is None:
        return None
    if prev_v is not None and syl in ("r", "-"):
        return ("release", prev_v, None, None, 10)
    spec = _UTAU_SYLLABLES.get(syl)
    if spec is not None:
        kind = "vcv" if prev_v is not None else ("initial" if prefix == "-" else "cv")
        return (kind, prev_v, spec[0], spec[1], spec[2])
    if prev_v is not None and syl in _UTAU_VC_CONS:
        return ("vc", prev_v, _UTAU_VC_CONS[syl], None, 12)
    return None


def _strip_utau_pitch_suffix(raw_alias: str) -> Tuple[str, str]:
    m = re.match(r"^(.+?)[_\-\s]*([A-G][#b]?[1-7])$", raw_alias.strip())
    return (m.group(1).strip(), m.group(2)) if m else (raw_alias.strip(), "")


def _is_utau_entry_clean(ent) -> bool:
    fl = (ent.source_folder or "").lower()
    if any(k in fl for k in _UTAU_BAD_FOLDERS):
        return False
    raw = ent.raw_alias or ""
    if any(ch in raw for ch in _UTAU_BAD_CHARS):
        return False
    return True


def _pick_utau_layer(bank, layer_hint: str, note_to_hz) -> Tuple[str, Optional[float]]:
    if layer_hint:
        return layer_hint.strip(), note_to_hz(layer_hint.strip())
    if not bank.capabilities.get("has_multipitch"):
        return "", None
    layers: Dict[str, List[float]] = {}
    for ents in bank.entries_by_alias.values():
        for e in ents:
            if not _is_utau_entry_clean(e) or e.pitch_hz is None:
                continue
            _, suf = _strip_utau_pitch_suffix(e.raw_alias)
            lbl = suf or e.source_folder or f"{int(round(e.pitch_hz))}Hz"
            layers.setdefault(lbl, []).append(float(e.pitch_hz))
    valid = sorted([(lbl, float(np.median(hzs))) for lbl, hzs in layers.items() if len(hzs) >= 30], key=lambda kv: kv[1])
    if len(valid) < 2:
        return "", None
    # Prefer a natural speaking register near ~240 Hz (or middle layer)
    mid = valid[len(valid) // 2]
    return mid[0], mid[1]


def _select_utau_entry(ents, target_lbl: str, target_hz: Optional[float]):
    best = None
    best_score = -10**9
    tl = target_lbl.lower()
    for e in ents:
        if not _is_utau_entry_clean(e):
            continue
        score = 0
        _, suf = _strip_utau_pitch_suffix(e.raw_alias)
        fl = (e.source_folder or "").lower()
        if target_lbl:
            if suf.lower() == tl or fl == tl:
                score += 100
            elif target_hz is not None and e.pitch_hz is not None:
                dist = abs(math.log2(max(1.0, e.pitch_hz) / max(1.0, target_hz)))
                score += int(round(60.0 - dist * 100.0))
            elif suf == "" and e.pitch_hz is None:
                score += 10
        else:
            if suf == "" and e.pitch_hz is None:
                score += 20
        if "連続音" in fl or "vcv" in fl:
            score += 15
        if not e.is_special:
            score += 5
        if re.search(r"(?<=[ぁ-んァ-ヶゔ])[2-9]$", e.base_alias or ""):
            score -= 2
        if score > best_score:
            best_score = score
            best = e
    return best


def convert_utau_to_nvb(utau_dir: str, out_nvb: str, layer_hint: str = "") -> None:
    oto_mod = _load_utau_module("_nikolai_oto_parser", "oto_parser.py")
    frq_mod = _load_utau_module("_nikolai_frq_reader", "frq_reader.py")

    bank = oto_mod.UtauVoicebank(utau_dir)
    if not bank.entries_by_alias:
        raise ValueError(f"No usable oto.ini aliases found in {utau_dir}")

    bank_name = bank.character_info.get("name") or os.path.basename(os.path.normpath(utau_dir))
    target_lbl, layer_hz = _pick_utau_layer(bank, layer_hint, oto_mod.note_to_hz)

    wav_cache: Dict[str, Tuple[np.ndarray, int, float]] = {}  # path -> (pcm_16k, sr_orig, avg_f0_hz)

    def get_wav_16k_and_f0(path: str, entry_hz: Optional[float]) -> Tuple[np.ndarray, int, float]:
        if path in wav_cache:
            pcm16, sr0, f0 = wav_cache[path]
            return pcm16, sr0, (f0 if f0 > 50.0 else (entry_hz or 220.0))
        try:
            raw, sr0 = _load_wav_mono_float(path)
        except Exception:
            wav_cache[path] = (np.empty(0, dtype=np.float32), 0, 0.0)
            return wav_cache[path]
        if len(raw) < 120 or not np.isfinite(raw).all():
            wav_cache[path] = (np.empty(0, dtype=np.float32), 0, 0.0)
            return wav_cache[path]
        # Read .frq first (fast & exact), else estimate F0 via autocorr
        f0 = 0.0
        base, ext = os.path.splitext(path)
        frq_path = f"{base}_{ext.lstrip('.')}.frq" if ext else f"{base}.frq"
        frq_info = frq_mod.read_frq_file(frq_path)
        if frq_info is not None and 55.0 <= frq_info[0] <= 800.0:
            f0 = float(frq_info[0])
        elif entry_hz is not None and 55.0 <= entry_hz <= 800.0:
            f0 = float(entry_hz)
        else:
            est = frq_mod.estimate_f0_autocorr(raw, sr0, min_f0=65.0, max_f0=650.0)
            if 65.0 <= est <= 650.0:
                f0 = float(est)
        pcm16 = resample_to_16k(raw, sr0)
        wav_cache[path] = (pcm16, sr0, f0)
        return pcm16, sr0, (f0 if f0 > 50.0 else (entry_hz or 220.0))

    best: Dict[Tuple[int, int], Tuple[int, np.ndarray, int, float]] = {}
    pure_cons: Dict[int, Tuple[int, np.ndarray, float]] = {}
    pure_vowel: Dict[int, Tuple[int, np.ndarray, float]] = {}
    j_cv: Dict[int, Tuple[int, np.ndarray, int, float]] = {}
    measured_f0s: List[float] = []

    def put_unit(r1: int, r2: int, prio: int, pcm: np.ndarray, bnd: int, hz: float):
        if len(pcm) < 160 or not np.isfinite(pcm).all() or float(np.max(np.abs(pcm))) < 1e-4:
            return
        if (r1, r2) in best and best[(r1, r2)][0] >= prio:
            return
        best[(r1, r2)] = (prio, pcm.astype(np.float32, copy=True), int(np.clip(bnd, 0, len(pcm) - 1)), float(hz))
        if r1 in SOFT_CONS and r2 in SOFT_VOWEL_FOR:
            sv = SOFT_VOWEL_FOR[r2]
            if (r1, sv) not in best or best[(r1, sv)][0] < prio:
                best[(r1, sv)] = (prio, pcm.astype(np.float32, copy=True), int(np.clip(bnd, 0, len(pcm) - 1)), float(hz))

    def save_cons(c_id: int, prio: int, c_pcm: np.ndarray, hz: float):
        if len(c_pcm) < 96 or float(np.max(np.abs(c_pcm))) < 5e-4:
            return
        piece = c_pcm.copy()
        fd = min(48, len(piece) // 3)
        piece[-fd:] *= np.linspace(1.0, 0.05, fd, dtype=np.float32)
        if c_id in STOP_IDS and len(piece) < int(SR * 0.022):
            piece = np.concatenate([np.zeros(int(SR * 0.012), dtype=np.float32), piece])
        if c_id not in pure_cons or pure_cons[c_id][0] < prio:
            pure_cons[c_id] = (prio, piece, float(hz))

    def save_vowel(v_id: int, prio: int, v_pcm: np.ndarray, hz: float):
        if len(v_pcm) < int(SR * 0.045) or float(np.max(np.abs(v_pcm))) < 1e-3:
            return
        if v_id not in pure_vowel or pure_vowel[v_id][0] < prio:
            pure_vowel[v_id] = (prio, v_pcm[:int(SR * 0.095)].copy(), float(hz))

    # Group numbered kana takes (e.g. か2 -> か) as alternatives
    grouped: Dict[str, List] = {}
    for alias, ents in bank.entries_by_alias.items():
        key = re.sub(r"(?<=[ぁ-んァ-ヶゔ])[2-9]$", "", alias)
        grouped.setdefault(key, []).extend(ents)

    used_aliases = 0
    for base_alias, ents in grouped.items():
        parsed = _parse_utau_alias(base_alias)
        if parsed is None:
            continue
        kind, prev_v, c_id, v_id, prio = parsed

        # Pick best clean take with usable audio
        cands = list(ents)
        chosen = None
        seg = np.empty(0, dtype=np.float32)
        pre_s = 0
        take_hz = layer_hz or 220.0
        while cands:
            ent = _select_utau_entry(cands, target_lbl, layer_hz)
            if ent is None:
                break
            cands = [e for e in cands if e is not ent]
            pcm16, sr0, f0_hz = get_wav_16k_and_f0(ent.wav_path, ent.pitch_hz)
            if len(pcm16) < 240 or sr0 == 0:
                continue
            if not np.isfinite((ent.offset, ent.cutoff, ent.preutterance, ent.consonant)).all():
                continue
            dur_ms = len(pcm16) * 1000.0 / SR
            off_s = int(round(max(0.0, min(ent.offset, dur_ms)) * 0.001 * SR))
            cut_s = int(round(min(abs(ent.cutoff), dur_ms) * 0.001 * SR))
            if ent.cutoff < 0:
                end_s = min(len(pcm16), off_s + max(1, cut_s))
            elif ent.cutoff > 0:
                end_s = max(off_s + 1, len(pcm16) - cut_s)
            else:
                end_s = len(pcm16)
            sub = pcm16[off_s:end_s]
            if len(sub) < 280 or float(np.max(np.abs(sub))) < 1e-3:
                continue
            ps = int(round(max(0.0, float(ent.preutterance)) * 0.001 * SR))
            if ps >= len(sub):
                continue
            chosen = ent
            seg = sub
            pre_s = ps
            take_hz = f0_hz
            break

        if chosen is None:
            continue
        used_aliases += 1
        if 55.0 <= take_hz <= 650.0:
            measured_f0s.append(take_hz)

        # 1. VCV release ('a R', 'a -') -> (prev_v, #)
        if kind == "release" and prev_v is not None:
            s0 = max(0, pre_s - int(SR * 0.110))
            s1 = min(len(seg), max(s0 + 320, pre_s + int(SR * 0.015)))
            piece = seg[s0:s1].copy()
            fd = min(140, len(piece) // 3)
            piece[-fd:] *= np.linspace(1.0, 0.0, fd, dtype=np.float32)
            sil = np.zeros(int(SR * 0.020), dtype=np.float32)
            put_unit(prev_v, 0, prio + 4, np.concatenate([piece, sil]), len(piece), take_hz)
            continue

        # 2. Direct CVVC VC ('a k') -> (prev_v, c_id)
        if kind == "vc" and prev_v is not None and c_id is not None:
            s0 = max(0, pre_s - int(SR * 0.075)) if pre_s > 0 else 0
            s1 = min(len(seg), (pre_s + int(SR * (0.010 if c_id in STOP_IDS else 0.045))) if pre_s > 0 else int(SR * 0.125))
            piece = seg[s0:s1].copy()
            bnd = find_vc_boundary(piece, SR, c_id)
            put_unit(prev_v, c_id, prio + 6, piece, bnd, take_hz)
            continue

        # 3. Syllabic nasal ('ん', 'a ん')
        if c_id is not None and v_id is None:
            if prev_v is None:
                n0 = max(0, pre_s - int(SR * 0.010))
                n_body = seg[n0 : min(len(seg), n0 + int(SR * 0.070))].copy()
                if len(n_body) >= 240:
                    sil = np.zeros(int(SR * 0.018), dtype=np.float32)
                    put_unit(0, c_id, prio, np.concatenate([sil, n_body]), len(sil), take_hz)
                    put_unit(c_id, 0, prio + 2, np.concatenate([n_body, sil]), len(n_body), take_hz)
                    save_cons(c_id, prio, n_body, take_hz)
            else:
                vc0 = max(0, pre_s - int(SR * 0.075))
                vc1 = min(len(seg), pre_s + int(SR * 0.048))
                piece = seg[vc0:vc1].copy()
                put_unit(prev_v, c_id, prio + 3, piece, pre_s - vc0, take_hz)
            continue

        # 4. Pure vowel (CV 'あ' / '- あ' or VCV 'a い')
        if c_id is None and v_id is not None:
            if prev_v is None:
                # Trim leading dead silence before vowel attack
                lead = trim_silence_idx(seg, SR, thresh=0.025, from_end=False, pad_ms=10.0, max_trim_ms=min(180.0, max(60.0, pre_s * 1000.0 / SR)))
                s0 = lead
                piece = seg[s0 : min(len(seg), s0 + int(SR * 0.115))].copy()
                if len(piece) >= 320:
                    p_init = piece.copy()
                    fd = min(80, len(p_init) // 4)
                    p_init[:fd] *= np.linspace(0.0, 1.0, fd, dtype=np.float32)
                    sil_l = np.zeros(int(SR * 0.016), dtype=np.float32)
                    b_prio = prio + (4 if kind == "initial" else 2)
                    put_unit(0, v_id, b_prio, np.concatenate([sil_l, p_init]), len(sil_l), take_hz)
                    save_vowel(v_id, b_prio, piece[int(SR * 0.015):], take_hz)
                    # Also V -> #
                    t0 = min(max(0, len(seg) - int(SR * 0.115)), max(s0 + int(SR * 0.020), pre_s))
                    p_end = seg[t0 : min(len(seg), t0 + int(SR * 0.115))].copy()
                    if len(p_end) >= 320:
                        fd2 = min(140, len(p_end) // 3)
                        p_end[-fd2:] *= np.linspace(1.0, 0.0, fd2, dtype=np.float32)
                        sil_r = np.zeros(int(SR * 0.020), dtype=np.float32)
                        put_unit(v_id, 0, b_prio, np.concatenate([p_end, sil_r]), len(p_end), take_hz)
            else:
                # VCV V1 -> V2 ('a い')
                vv0 = max(0, pre_s - int(SR * 0.075))
                vv1 = min(len(seg), pre_s + int(SR * 0.075))
                piece = seg[vv0:vv1].copy()
                if len(piece) >= 400:
                    bnd = int(np.clip(pre_s - vv0, 160, len(piece) - 160))
                    put_unit(prev_v, v_id, prio + 4, piece, bnd, take_hz)
                v_tail = seg[min(len(seg) - 1, pre_s + int(SR * 0.015)) : min(len(seg), pre_s + int(SR * 0.110))]
                save_vowel(v_id, prio - 4, v_tail, take_hz)
            continue

        # 5. CV or VCV syllable (c_id, v_id)
        if c_id is not None and v_id is not None:
            # Choose consonant lookback window before preutterance (vowel onset)
            if c_id in FRICATIVE_IDS:
                c_look = int(SR * 0.095)
            elif c_id in STOP_IDS:
                c_look = int(SR * 0.065)
            else:
                c_look = int(SR * 0.075)

            if prev_v is None:
                # Standalone/initial CV: strip far dead silence if pre_s is huge
                lead = trim_silence_idx(seg[:max(1, pre_s)], SR, thresh=0.018, from_end=False, pad_ms=6.0, max_trim_ms=220.0) if pre_s > int(SR * 0.060) else 0
                cv0 = max(lead, pre_s - c_look) if pre_s > int(SR * 0.025) else 0
                cv1 = min(len(seg), max(pre_s, cv0) + int(SR * 0.095))
                cv = seg[cv0:cv1].copy()
                if len(cv) >= 320:
                    bnd = (pre_s - cv0) if pre_s > cv0 + int(SR * 0.012) else find_cv_boundary(cv, SR, c_id)
                    bnd = int(np.clip(bnd, int(SR * 0.010), len(cv) - 160))
                    b_prio = prio + (5 if kind == "initial" else 3)
                    put_unit(c_id, v_id, b_prio, cv, bnd, take_hz)
                    if c_id == PH["j"]:
                        if v_id not in j_cv or j_cv[v_id][0] < b_prio:
                            j_cv[v_id] = (b_prio, cv, bnd, take_hz)
                    # Extract pure consonant strictly before vowel onset
                    c_end = max(120, bnd - int(SR * 0.004))
                    c_bonus = 3 if v_id == PH["a0"] else (2 if v_id in (PH["o0"], PH["u0"]) else 0)
                    save_cons(c_id, b_prio + c_bonus, cv[:c_end], take_hz)
                    save_vowel(v_id, prio - 4, cv[min(len(cv) - 1, bnd + int(SR * 0.018)):], take_hz)
            else:
                # VCV ('a か'): extract BOTH (prev_v, c_id) AND (c_id, v_id)!
                # A) C -> V anchored at pre_s
                cv0 = max(0, pre_s - (int(SR * 0.070) if c_id in FRICATIVE_IDS else int(SR * 0.052)))
                cv1 = min(len(seg), pre_s + int(SR * 0.095))
                cv = seg[cv0:cv1].copy()
                if len(cv) >= 320:
                    bnd = int(np.clip(pre_s - cv0, int(SR * 0.012), len(cv) - 160))
                    # VCV CV slightly lower prio than initial '- か' CV so crisp initial bursts win,
                    # yet still fills any missing CV cleanly!
                    put_unit(c_id, v_id, prio + 2, cv, bnd, take_hz)
                    if c_id == PH["j"]:
                        if v_id not in j_cv or j_cv[v_id][0] < prio + 2:
                            j_cv[v_id] = (prio + 2, cv, bnd, take_hz)
                    c_end = max(120, bnd - int(SR * 0.004))
                    c_bonus = 2 if v_id == PH["a0"] else (1 if v_id in (PH["o0"], PH["u0"]) else 0)
                    save_cons(c_id, prio + c_bonus, cv[:c_end], take_hz)
                    save_vowel(v_id, prio - 5, cv[min(len(cv) - 1, bnd + int(SR * 0.018)):], take_hz)

                # B) V -> C strictly before consonant release/burst
                if pre_s >= int(SR * 0.075):
                    vc_end = max(int(SR * 0.050), pre_s - (int(SR * 0.045) if c_id in STOP_IDS else int(SR * 0.032)))
                    vc_start = max(0, vc_end - int(SR * 0.105))
                    vc = seg[vc_start:vc_end].copy()
                    if len(vc) >= 320:
                        vbnd = find_vc_boundary(vc, SR, c_id)
                        if c_id in STOP_IDS:
                            fd = min(int(SR * 0.015), max(16, (len(vc) - vbnd) // 2))
                            vc[-fd:] *= np.linspace(1.0, 0.03, fd, dtype=np.float32)
                        put_unit(prev_v, c_id, prio + 4, vc, vbnd, take_hz)

    if not best:
        raise ValueError(f"No usable UTAU diphones extracted from {utau_dir}")

    target_hz = float(np.median(measured_f0s)) if measured_f0s else (layer_hz or 220.0)
    print(f"Loaded UTAU '{bank_name}': {used_aliases} usable aliases, "
          f"layer='{target_lbl or 'single'}', baseF0={target_hz:.1f} Hz")
    finalize_and_write_nvb(best, pure_cons, pure_vowel, j_cv, target_hz, out_nvb)


# ============================================================================
# NVB1 reader + Nikolai STAD bridge + DSP 44.1 kHz Upscaler + Rozmovlyalka <-> Nikolai
# ============================================================================
def _find_nikolai_cli() -> str:
    root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
    for cand in (
        os.path.join(root, "ENGINE_REBUILD", "build-x64", "Release", "nikolai_tts_cli.exe"),
        os.path.join(root, "dist", "x64", "nikolai_tts_cli.exe"),
        os.path.join(root, "ENGINE_REBUILD", "build-x86", "Release", "nikolai_tts_cli.exe"),
        os.path.join(root, "dist", "x86", "nikolai_tts_cli.exe"),
    ):
        if os.path.isfile(cand):
            return cand
    raise FileNotFoundError("nikolai_tts_cli.exe not found; build ENGINE_REBUILD first")


def read_nvb_file(nvb_path: str) -> Tuple[int, float, Dict[Tuple[int, int], Tuple[np.ndarray, int, List[Tuple[int, int, int]]]]]:
    """Reads an NVB1 file -> (sample_rate, base_f0, {(l, r): (pcm_f32, bnd_frame, frames)})."""
    with open(nvb_path, "rb") as f:
        hdr = f.read(32)
        if len(hdr) < 32 or hdr[:4] != b"NVB1":
            raise ValueError(f"Not an NVB1 file: {nvb_path}")
        _magic, sr, base_f0, ucnt, pcnt, _r0, _r1, _r2 = struct.unpack("<4sIfIIIII", hdr)
        meta_units = []
        for _ in range(ucnt):
            l, r, fc, st, ln, bnd, _rms = struct.unpack("<BBHIIIf", f.read(20))
            frames = [struct.unpack("<iii", f.read(12)) for _ in range(fc)]
            meta_units.append((l, r, st, ln, bnd, frames))
        pcm_all = np.frombuffer(f.read(pcnt * 2), dtype="<i2").astype(np.float32) / 32768.0
    units = {}
    for l, r, st, ln, bnd, frames in meta_units:
        if st + ln <= len(pcm_all) and ln > 0:
            units[(l, r)] = (pcm_all[st : st + ln].copy(), bnd, frames)
    return int(sr), float(base_f0), units


def load_nikolai_or_nvb(bank_path: str):
    """Loads units from an .nvb file directly, or extracts a STAD .dat (nicolai16.dat) via nikolai_tts_cli --export-nvb."""
    with open(bank_path, "rb") as f:
        magic = f.read(4)
    if magic == b"NVB1":
        return read_nvb_file(bank_path)

    import subprocess
    import tempfile
    cli = _find_nikolai_cli()
    root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
    exc = os.path.join(root, "Elan", "exc_rus.txt")
    abb = os.path.join(root, "Elan", "abb_rus.txt")
    if not os.path.isfile(exc):
        exc = os.path.join(root, "dist", "data", "exc_rus.txt")
    if not os.path.isfile(abb):
        abb = os.path.join(root, "dist", "data", "abb_rus.txt")
    with tempfile.NamedTemporaryFile(suffix=".nvb", delete=False) as tf:
        tmp_nvb = tf.name
    try:
        res = subprocess.run(
            [cli, "--bank", bank_path, "--exc", exc, "--abb", abb, "--export-nvb", tmp_nvb],
            capture_output=True, text=True, encoding="utf-8", errors="replace"
        )
        if res.returncode != 0:
            raise RuntimeError(f"Failed to export STAD bank: {res.stderr.strip() or res.stdout.strip()}")
        return read_nvb_file(tmp_nvb)
    finally:
        if os.path.exists(tmp_nvb):
            try:
                os.remove(tmp_nvb)
            except OSError:
                pass


def apply_dsp_bwe_44k(pcm44: np.ndarray, src_sr: int, is_sibilant: bool = False,
                      seed: int = 12345) -> np.ndarray:
    """
    Clean dual-band spectral bandwidth extension for upsampled 16 kHz / 11 kHz -> 44.1 kHz voice units:
      1. Harmonic exciter (upper voiced partials above src_sr/2 using odd+even soft saturation).
      2. Envelope-matched high-frequency air band for fricatives/stops (restores crisp studio sibilance).
    """
    n = len(pcm44)
    if n < 128 or src_sr >= 32000:
        return pcm44
    x = pcm44.astype(np.float64)
    nyq = 22050.0
    src_nyq = min(7800.0, src_sr * 0.48)
    lo_src = max(2400.0, src_nyq * 0.46)
    hi_ext = min(15800.0, src_nyq * 2.05)

    try:
        # 1. Extract high-mid source band to drive upper harmonics
        b_mid, a_mid = butter(3, [lo_src / nyq, (src_nyq * 0.96) / nyq], btype="band")
        mid = filtfilt(b_mid, a_mid, x)
        # Soft asymmetric harmonic generator (2nd + 3rd harmonic sheen)
        harm_raw = np.abs(mid) + 0.35 * np.tanh(mid * 3.5)
        b_hi, a_hi = butter(3, [(src_nyq * 1.02) / nyq, hi_ext / nyq], btype="band")
        harm = filtfilt(b_hi, a_hi, harm_raw)
        # Level-match harmonic air strictly to local mid-band RMS (subtle -18 dB)
        mid_rms = float(np.sqrt(np.mean(mid * mid))) + 1e-8
        harm_rms = float(np.sqrt(np.mean(harm * harm))) + 1e-8
        out = x + harm * (mid_rms / harm_rms) * 0.13

        # 2. For fricatives/stops, add subtle envelope-matched air (8..15.5 kHz)
        if is_sibilant and n >= 192:
            rng = np.random.default_rng(seed)
            noise = rng.standard_normal(n)
            air = filtfilt(b_hi, a_hi, noise)
            # Smooth amplitude envelope of upper source band
            b_env, a_env = butter(2, 180.0 / nyq, btype="low")
            env = np.maximum(0.0, filtfilt(b_env, a_env, np.abs(mid)))
            air_rms = float(np.sqrt(np.mean(air * air))) + 1e-8
            out = out + (air / air_rms) * env * 0.24

        peak = float(np.max(np.abs(out)))
        if peak > 0.94:
            out *= (0.94 / peak)
        return out.astype(np.float32)
    except Exception:
        return pcm44.astype(np.float32)


def upscale_nikolai_to_hd(src_bank: str, out_nvb: str, target_sr: int = 44100) -> None:
    """Upsamples Nikolai STAD (16 kHz A-law) or any .nvb to 44.1 kHz HD NVB1 with DSP BWE and exact epoch scaling."""
    src_sr, base_f0, units = load_nikolai_or_nvb(src_bank)
    ratio = float(target_sr) / float(src_sr)
    g = math.gcd(target_sr, src_sr)
    up, down = target_sr // g, src_sr // g

    SIB_OR_UNV = FRICATIVE_IDS | STOP_IDS | VOICELESS_CONS
    pcm_chunks: List[np.ndarray] = []
    unit_records = []
    cur_sample = 0

    print(f"Upscaling '{os.path.basename(src_bank)}' ({len(units)} units): {src_sr} Hz -> {target_sr} Hz (DSP BWE)...")
    for idx_u, ((l, r), (pcm_src, bnd_fr, frames)) in enumerate(sorted(units.items())):
        if target_sr != src_sr and len(pcm_src) >= 16:
            up_pcm = resample_poly(pcm_src.astype(np.float32), up, down).astype(np.float32)
        else:
            up_pcm = pcm_src.astype(np.float32, copy=True)

        # Gentle DC cleanup & BWE (skip pure silence #-#)
        if (l != 0 or r != 0) and len(up_pcm) >= 128:
            up_pcm = up_pcm - float(np.mean(up_pcm))
            if target_sr >= 40000 and src_sr <= 22050:
                is_sib = (l in SIB_OR_UNV) or (r in SIB_OR_UNV)
                up_pcm = apply_dsp_bwe_44k(up_pcm, src_sr, is_sibilant=is_sib, seed=1000 + idx_u)

        n_new = len(up_pcm)
        new_frames: List[Tuple[int, int, int]] = []
        for fi, (pos, ln, per) in enumerate(frames):
            npos = int(np.clip(round(pos * ratio), 0, max(0, n_new - 1)))
            if fi + 1 < len(frames):
                nxt_pos = int(np.clip(round(frames[fi + 1][0] * ratio), npos + 1, n_new))
            else:
                nxt_pos = n_new
            nln = max(1, nxt_pos - npos)
            nper = int(round(per * ratio)) if per > 0 else 0
            new_frames.append((npos, nln, nper))
        if not new_frames:
            new_frames = [(0, max(1, n_new), 0)]

        pcm_i16 = np.clip(np.round(up_pcm * 32767.0), -32768, 32767).astype("<i2")
        rms = float(np.sqrt(np.mean(pcm_i16.astype(np.float64) ** 2))) if len(pcm_i16) else 0.0
        unit_records.append((l, r, cur_sample, len(pcm_i16), min(bnd_fr, len(new_frames)), rms, new_frames))
        pcm_chunks.append(pcm_i16)
        cur_sample += len(pcm_i16)

    os.makedirs(os.path.dirname(os.path.abspath(out_nvb)), exist_ok=True)
    all_pcm = np.concatenate(pcm_chunks) if pcm_chunks else np.zeros(1, dtype="<i2")
    with open(out_nvb, "wb") as f:
        f.write(struct.pack("<4sIfIIIII", b"NVB1", int(target_sr), float(base_f0), len(unit_records), len(all_pcm), 0, 0, 0))
        for r1, r2, start, length, bnd_f, rms, frs in unit_records:
            f.write(struct.pack("<BBHIIIf", r1, r2, len(frs), start, length, bnd_f, rms))
            for pos, ln, per in frs:
                f.write(struct.pack("<iii", pos, ln, per))
        f.write(all_pcm.tobytes())

    mb = os.path.getsize(out_nvb) / (1024.0 * 1024.0)
    print(f"Wrote {out_nvb}: {mb:.2f} MB ({len(unit_records)} units, sr={target_sr} Hz, baseF0={base_f0:.1f} Hz)")


# ---- Rozmovlyalka 42-phone <-> Nikolai 66-phone maps ----
_ROZM_TO_NIKOLAI: Dict[int, List[Tuple[int, int]]] = {
    # Stressed vowels
    0: [(PH["a0"], 12)],
    1: [(PH["e0"], 12)],
    2: [(PH["y0"], 12)],
    3: [(PH["i0"], 12)],
    4: [(PH["o0"], 12)],
    5: [(PH["u0"], 12)],
    # Unstressed vowels (lower prio fallback to core stressed slots + native unstressed slots!)
    14: [(PH["a1"], 10), (PH["a0"], 6)],
    19: [(PH["e4"], 10), (PH["e0"], 6)],
    22: [(PH["y1"], 10), (PH["y0"], 6)],
    39: [(PH["i1"], 10), (PH["i0"], 6)],
    28: [(PH["o1"], 10), (PH["o0"], 6)],
    33: [(PH["u1"], 10), (PH["u0"], 6)],
    # Soft consonants
    6: [(PH["d'"], 12)],
    7: [(PH["z'"], 12)],
    8: [(PH["l'"], 12)],
    9: [(PH["n'"], 12)],
    10: [(PH["r'"], 12)],
    11: [(PH["s'"], 12)],
    12: [(PH["t'"], 12)],
    13: [(PH["c"], 8)],
    # Hard consonants
    15: [(PH["b"], 12)],
    16: [(PH["v"], 12)],
    17: [(PH["g"], 12)],
    18: [(PH["d"], 12)],
    20: [(PH["zh"], 12)],
    21: [(PH["z"], 12)],
    23: [(PH["j"], 12)],
    24: [(PH["k"], 12)],
    25: [(PH["l"], 12)],
    26: [(PH["m"], 12)],
    27: [(PH["n"], 12)],
    29: [(PH["p"], 12)],
    30: [(PH["r"], 12)],
    31: [(PH["s"], 12)],
    32: [(PH["t"], 12)],
    34: [(PH["f"], 12)],
    35: [(PH["x"], 12)],
    36: [(PH["c"], 12)],
    37: [(PH["ch"], 12)],
    38: [(PH["sh"], 12), (PH["sc"], 8)],
    # Pause
    40: [(0, 12)],
}


def _read_rozm_bank_raw(rozm_dir: str) -> Tuple[int, str, Dict[Tuple[int, int], np.ndarray]]:
    """Reads any Rozmovlyalka bank (snf1/snf2/snf3/hq) -> (src_sr, fmt_label, {(p1, p2): pcm_f32})."""
    import json
    meta_path = os.path.join(rozm_dir, "voice_meta.json")
    meta = {}
    if os.path.isfile(meta_path):
        try:
            with open(meta_path, "r", encoding="utf-8") as mf:
                meta = json.load(mf)
        except Exception:
            meta = {}
    bank_fmt = str(meta.get("bank_format", "")).lower()
    has_hq = all(os.path.isfile(os.path.join(rozm_dir, fn)) for fn in ("ip2f_hq", "lp2f_hq", "Sd2f_hq"))
    is_hq = has_hq and (bank_fmt == "hq" or not os.path.isfile(os.path.join(rozm_dir, "Sd2f")))
    if is_hq:
        ip_fn, lp_fn, sd_fn = "ip2f_hq", "lp2f_hq", "Sd2f_hq"
        src_sr = int(meta.get("sample_rate", 44100))
        fmt_label = "hq"
    else:
        ip_fn, lp_fn, sd_fn = "ip2f", "lp2f", "Sd2f"
        src_sr = 11025
        base_l = os.path.basename(os.path.normpath(rozm_dir)).lower()
        fmt_label = bank_fmt or ("snf1" if "snf1" in base_l else ("snf2" if "snf2" in base_l else "snf3"))

    for fn in (ip_fn, lp_fn, sd_fn):
        if not os.path.isfile(os.path.join(rozm_dir, fn)):
            raise ValueError(f"В папке нет файлов банка Розмовляльки ({fn}): {rozm_dir}")

    with open(os.path.join(rozm_dir, ip_fn), "rb") as f_ip, \
         open(os.path.join(rozm_dir, lp_fn), "rb") as f_lp, \
         open(os.path.join(rozm_dir, sd_fn), "rb") as f_sd:
        ip = struct.unpack("<1764i", f_ip.read(1764 * 4))
        lp = struct.unpack("<1764i", f_lp.read(1764 * 4))
        sd = f_sd.read()

    is_snf1 = (fmt_label == "snf1")
    diphones: Dict[Tuple[int, int], np.ndarray] = {}
    for p1 in range(42):
        for p2 in range(42):
            idx = p1 * 42 + p2
            off, ln = ip[idx], lp[idx]
            if off < 0 or ln <= 0 or off + ln > len(sd):
                continue
            chunk = sd[off : off + ln]
            if is_hq:
                arr = np.frombuffer(chunk, dtype="<i2").astype(np.float32) / 32768.0
            else:
                if is_snf1 and len(chunk) > 8:
                    hdr_len = chunk[0]
                    if 8 <= hdr_len < len(chunk):
                        chunk = chunk[hdr_len:]
                arr = (np.frombuffer(chunk, dtype=np.uint8).astype(np.float32) - 128.0) / 128.0
            if len(arr) >= 24:
                diphones[(p1, p2)] = arr
    return src_sr, fmt_label, diphones


def convert_rozm_to_nvb(rozm_dir: str, out_nvb: str) -> None:
    """Converts a Rozmovlyalka bank (snf1/snf2/snf3/hq) into Nikolai ENGINE_REBUILD .nvb (16 kHz or 44.1 kHz)."""
    frq_mod = _load_utau_module("_nikolai_frq_reader", "frq_reader.py")
    src_sr, fmt_label, raw_diphones = _read_rozm_bank_raw(rozm_dir)
    if not raw_diphones:
        raise ValueError(f"No readable diphones in Rozmovlyalka bank: {rozm_dir}")

    # Estimate donor baseF0 from stressed vowels (40->V, V->40, V->V)
    f0_samples: List[float] = []
    for (p1, p2), arr in raw_diphones.items():
        if (p1 == 40 and p2 in range(6)) or (p1 in range(6) and p2 == 40) or (p1 in range(6) and p2 in range(6)):
            if len(arr) >= int(src_sr * 0.045):
                est = frq_mod.estimate_f0_autocorr(arr, src_sr, min_f0=65.0, max_f0=420.0)
                if 65.0 <= est <= 420.0:
                    f0_samples.append(float(est))
    target_hz = float(np.median(f0_samples)) if f0_samples else 160.0
    bank_name = os.path.basename(os.path.normpath(rozm_dir))
    print(f"Loaded Rozmovlyalka '{bank_name}' ({fmt_label}, {src_sr} Hz): {len(raw_diphones)} diphones, baseF0={target_hz:.1f} Hz")

    best: Dict[Tuple[int, int], Tuple[int, np.ndarray, int, float]] = {}
    pure_cons: Dict[int, Tuple[int, np.ndarray, float]] = {}
    pure_vowel: Dict[int, Tuple[int, np.ndarray, float]] = {}
    j_cv: Dict[int, Tuple[int, np.ndarray, int, float]] = {}

    SIB_OR_UNV = FRICATIVE_IDS | STOP_IDS | VOICELESS_CONS
    min_piece = max(140, int(round(SR * 0.010)))

    for idx_d, ((p1, p2), arr_src) in enumerate(sorted(raw_diphones.items())):
        if p1 == 41 or p2 == 41:
            continue
        m1 = _ROZM_TO_NIKOLAI.get(p1)
        m2 = _ROZM_TO_NIKOLAI.get(p2)
        if not m1 or not m2:
            continue
        pcm = resample_to_16k(arr_src, src_sr)
        if len(pcm) < min_piece:
            continue
        pcm = pcm - float(np.mean(pcm))

        for r1, q1 in m1:
            for r2, q2 in m2:
                prio = q1 + q2
                if (r1, r2) in best and best[(r1, r2)][0] >= prio:
                    continue
                piece = pcm.copy()
                if SR >= 40000 and src_sr <= 22050 and (r1 != 0 or r2 != 0):
                    is_sib = (r1 in SIB_OR_UNV) or (r2 in SIB_OR_UNV)
                    piece = apply_dsp_bwe_44k(piece, src_sr, is_sibilant=is_sib, seed=5000 + idx_d)

                # Determine clean boundary according to diphone class
                if r1 == 0 and r2 in VOWEL_IDS:
                    sil = np.zeros(int(SR * 0.014), dtype=np.float32)
                    fd = min(int(SR * 0.005), len(piece) // 4)
                    if fd > 2:
                        piece[:fd] *= np.linspace(0.0, 1.0, fd, dtype=np.float32)
                    out = np.concatenate([sil, piece])
                    bnd = len(sil)
                    if r2 in CORE_VOWELS and len(piece) >= int(SR * 0.040):
                        if r2 not in pure_vowel or pure_vowel[r2][0] < prio:
                            pure_vowel[r2] = (prio, piece[:int(SR * 0.095)].copy(), target_hz)
                elif r1 in VOWEL_IDS and r2 == 0:
                    fd = min(int(SR * 0.008), len(piece) // 3)
                    if fd > 2:
                        piece[-fd:] *= np.linspace(1.0, 0.0, fd, dtype=np.float32)
                    sil = np.zeros(int(SR * 0.018), dtype=np.float32)
                    out = np.concatenate([piece, sil])
                    bnd = len(piece)
                    if r1 in CORE_VOWELS and len(piece) >= int(SR * 0.040):
                        if r1 not in pure_vowel or pure_vowel[r1][0] < prio - 1:
                            pure_vowel[r1] = (prio - 1, piece[-int(SR * 0.095):].copy(), target_hz)
                elif r1 == 0 and r2 > 0:
                    sil = np.zeros(int(SR * 0.014), dtype=np.float32)
                    out = np.concatenate([sil, piece])
                    bnd = len(sil)
                    if r2 not in pure_cons or pure_cons[r2][0] < prio:
                        pure_cons[r2] = (prio, piece.copy(), target_hz)
                elif r1 > 0 and r2 == 0:
                    sil = np.zeros(int(SR * 0.016), dtype=np.float32)
                    out = np.concatenate([piece, sil])
                    bnd = len(piece)
                    if r1 not in pure_cons or pure_cons[r1][0] < prio + 2:
                        pure_cons[r1] = (prio + 2, piece.copy(), target_hz)
                elif r1 in VOWEL_IDS and r2 in VOWEL_IDS:
                    out = piece
                    bnd = find_vv_boundary(out, SR)
                elif r1 in VOWEL_IDS and r2 not in VOWEL_IDS and r2 > 0:
                    out = piece
                    bnd = find_vc_boundary(out, SR, r2)
                elif r1 not in VOWEL_IDS and r1 > 0 and r2 in VOWEL_IDS:
                    out = piece
                    bnd = find_cv_boundary(out, SR, r1)
                    c_end = max(int(SR * 0.010), bnd - int(SR * 0.003))
                    if c_end >= int(SR * 0.006):
                        c_p = out[:min(len(out), c_end)].copy()
                        fd = min(int(SR * 0.003), len(c_p) // 3)
                        if fd > 2:
                            c_p[-fd:] *= np.linspace(1.0, 0.05, fd, dtype=np.float32)
                        c_prio = prio + (3 if r2 == PH["a0"] else 1)
                        if r1 not in pure_cons or pure_cons[r1][0] < c_prio:
                            pure_cons[r1] = (c_prio, c_p, target_hz)
                    if r2 in CORE_VOWELS:
                        v_tail = out[min(len(out) - 1, bnd + int(SR * 0.012)):]
                        if len(v_tail) >= int(SR * 0.040) and (r2 not in pure_vowel or pure_vowel[r2][0] < prio - 4):
                            pure_vowel[r2] = (prio - 4, v_tail[:int(SR * 0.095)].copy(), target_hz)
                    if r1 == PH["j"] and r2 in CORE_VOWELS:
                        if r2 not in j_cv or j_cv[r2][0] < prio:
                            j_cv[r2] = (prio, out, bnd, target_hz)
                else:
                    out = piece
                    bnd = len(piece) // 2

                best[(r1, r2)] = (prio, out, int(np.clip(bnd, 0, len(out) - 1)), target_hz)
                if r1 in SOFT_CONS and r2 in SOFT_VOWEL_FOR:
                    sv = SOFT_VOWEL_FOR[r2]
                    if (r1, sv) not in best or best[(r1, sv)][0] < prio:
                        best[(r1, sv)] = (prio, out, int(np.clip(bnd, 0, len(out) - 1)), target_hz)

    finalize_and_write_nvb(best, pure_cons, pure_vowel, j_cv, target_hz, out_nvb)


# ---- Nikolai (.dat or .nvb) -> Rozmovlyalka (snf3 / snf2 / snf1 / hq) ----
_NIKOLAI_TO_ROZM: Dict[int, List[Tuple[int, int]]] = {
    0: [(40, 12)],
    # Stressed vowels -> Rozm stressed (0..5)
    PH["a0"]: [(0, 12)], PH["A0"]: [(0, 9)],
    PH["e0"]: [(1, 12)], PH["E0"]: [(1, 10)],
    PH["y0"]: [(2, 12)],
    PH["i0"]: [(3, 12)],
    PH["o0"]: [(4, 12)], PH["O0"]: [(4, 10)],
    PH["u0"]: [(5, 12)], PH["U0"]: [(5, 10)],
    # Unstressed vowels -> Rozm unstressed (14, 19, 22, 39, 28, 33)
    PH["a1"]: [(14, 12)], PH["a3"]: [(14, 9)], PH["a4"]: [(14, 8)], PH["A1"]: [(14, 9)],
    PH["e4"]: [(19, 12)], PH["E4"]: [(19, 10)],
    PH["y1"]: [(22, 12)], PH["y4"]: [(22, 10)],
    PH["i1"]: [(39, 12)], PH["i4"]: [(39, 10)],
    PH["o1"]: [(28, 12)],
    PH["u1"]: [(33, 12)], PH["u4"]: [(33, 10)], PH["U4"]: [(33, 9)],
    # Soft consonants
    PH["d'"]: [(6, 12)],
    PH["z'"]: [(7, 12)],
    PH["l'"]: [(8, 12)],
    PH["n'"]: [(9, 12)],
    PH["r'"]: [(10, 12)],
    PH["s'"]: [(11, 12)],
    PH["t'"]: [(12, 12)],
    # Hard consonants (+ soft labials/velars fallback at lower priority)
    PH["b"]: [(15, 12)], PH["b'"]: [(15, 6)],
    PH["v"]: [(16, 12)], PH["v'"]: [(16, 6)],
    PH["g"]: [(17, 12)], PH["g'"]: [(17, 6)],
    PH["d"]: [(18, 12)],
    PH["zh"]: [(20, 12)],
    PH["z"]: [(21, 12)],
    PH["j"]: [(23, 12)],
    PH["k"]: [(24, 12)], PH["k'"]: [(24, 6)],
    PH["l"]: [(25, 12)],
    PH["m"]: [(26, 12)], PH["m'"]: [(26, 6)],
    PH["n"]: [(27, 12)],
    PH["p"]: [(29, 12)], PH["p'"]: [(29, 6)],
    PH["r"]: [(30, 12)],
    PH["s"]: [(31, 12)],
    PH["t"]: [(32, 12)],
    PH["f"]: [(34, 12)], PH["f'"]: [(34, 6)],
    PH["x"]: [(35, 12)], PH["x'"]: [(35, 6)],
    PH["c"]: [(36, 12), (13, 8)],
    PH["ch"]: [(37, 12)],
    PH["sh"]: [(38, 12)], PH["sc"]: [(38, 8)],
}


def convert_nikolai_to_rozm(src_bank: str, out_dir: str, bank_format: str = "snf3") -> None:
    """Converts Nikolai (nicolai16.dat) or any .nvb bank into a Rozmovlyalka bank (snf3/snf2/snf1/hq)."""
    import build_voicebank as bvb

    fmt = bvb._normalize_bank_format(bank_format)
    target_sr = bvb.HQ_SAMPLE_RATE if fmt == "hq" else bvb.SAMPLE_RATE
    src_sr, base_f0, units = load_nikolai_or_nvb(src_bank)
    print(f"Loaded Nikolai/NVB '{os.path.basename(src_bank)}' ({len(units)} units, {src_sr} Hz, baseF0={base_f0:.1f} Hz) -> Rozm '{fmt}' ({target_sr} Hz)")

    g = math.gcd(target_sr, src_sr)
    up, down = target_sr // g, src_sr // g
    diphones: Dict[Tuple[int, int], np.ndarray] = {}
    scores: Dict[Tuple[int, int], int] = {}

    for (l, r), (pcm_src, bnd_fr, frames) in units.items():
        m1 = _NIKOLAI_TO_ROZM.get(l)
        m2 = _NIKOLAI_TO_ROZM.get(r)
        if not m1 or not m2:
            continue

        # Trim silence pads at # edges so Rozmovlyalka doesn't get double pauses
        arr = pcm_src
        bnd_samp = frames[bnd_fr][0] if (0 <= bnd_fr < len(frames)) else len(arr) // 2
        if l == 0 and r != 0:
            s0 = max(0, bnd_samp - int(src_sr * 0.008))
            arr = arr[s0:]
        elif r == 0 and l != 0:
            s1 = min(len(arr), bnd_samp + int(src_sr * 0.012))
            arr = arr[:s1]
        if len(arr) < int(src_sr * 0.012):
            continue

        if target_sr != src_sr:
            arr_t = resample_poly(arr.astype(np.float32), up, down).astype(np.float32)
        else:
            arr_t = arr.astype(np.float32, copy=True)

        if fmt == "hq" and src_sr <= 22050 and (l != 0 or r != 0):
            is_sib = (l in (FRICATIVE_IDS | STOP_IDS | VOICELESS_CONS)) or (r in (FRICATIVE_IDS | STOP_IDS | VOICELESS_CONS))
            arr_t = apply_dsp_bwe_44k(arr_t, src_sr, is_sibilant=is_sib, seed=9000 + l * 66 + r)

        arr_t = bvb._fade_edges(arr_t, target_sr, ms=3.5)

        for rz1, q1 in m1:
            for rz2, q2 in m2:
                # Match Rozmovlyalka snf3/snf2 convention: omit (_ -> stop/tap) so bursts don't double!
                if rz1 == 40 and rz2 in bvb.OMIT_INITIAL_ATTACK_IDS:
                    continue
                # Rozm.exe inserts pause 40 between C1->C2, so skip C->C slots (keeps bank clean & compact)
                if rz1 not in bvb.VOWEL_ALL and rz1 != 40 and rz2 not in bvb.VOWEL_ALL and rz2 != 40:
                    continue
                prio = q1 + q2
                if prio > scores.get((rz1, rz2), -1):
                    diphones[(rz1, rz2)] = arr_t
                    scores[(rz1, rz2)] = prio

    # Mirror any still-missing unstressed vowel slots from stressed (and vice versa)
    for sv, uv in bvb.VOWEL_STRESS_PAIR.items():
        for (p1, p2), arr in list(diphones.items()):
            for a, b in ((sv, uv), (uv, sv)):
                np1 = b if p1 == a else p1
                np2 = b if p2 == a else p2
                if (np1, np2) != (p1, p2) and (np1, np2) not in diphones:
                    diphones[(np1, np2)] = arr.copy()

    # Fill missing word-final voiced obstruent codas (Russian Nikolai devoices б->п, в->ф, д->т, г->к, з->с, ж->ш)
    # so Rozm.exe Original mode never skips final б/в/д/г/з/ж in Ukrainian or literal Russian!
    for vl_c, vd_c in ((29, 15), (34, 16), (32, 18), (24, 17), (31, 21), (38, 20), (12, 6), (11, 7)):
        if (vd_c, 40) not in diphones and (vl_c, 40) in diphones:
            diphones[(vd_c, 40)] = diphones[(vl_c, 40)].copy()

    # Fill missing ц' (13) from ц (36) if any
    for (p1, p2), arr in list(diphones.items()):
        np1 = 13 if p1 == 36 else p1
        np2 = 13 if p2 == 36 else p2
        if (np1, np2) != (p1, p2) and (np1, np2) not in diphones:
            diphones[(np1, np2)] = arr.copy()

    bvb._write_rozm_bank(
        out_dir,
        diphones,
        {
            "source": "nikolai_nvb",
            "source_path": src_bank,
            "source_base_f0_hz": round(base_f0, 1),
            "source_sample_rate": src_sr,
        },
        bank_format=fmt,
        target_sr=target_sr,
    )


def inspect_voicebank(kind: str, source_path: str) -> dict:
    """Fast metadata probe for GUI (name, kind, count, pitch layers, default_layer)."""
    if kind == "vocaloid":
        import vocaloid_parser as vp
        bank = vp.load_vocaloid_bank(source_path, verify_ddb=True)
        layers = [f"{l.label} ({l.median_hz:.0f} Hz)" for l in bank.layers]
        layer_labels = [l.label for l in bank.layers]
        return {
            "source_kind": "VOCALOID (.ddb)",
            "name": bank.name or os.path.basename(os.path.normpath(source_path)),
            "count": len(bank.diphones),
            "count_label": "ART дифонов",
            "layers": layer_labels,
            "layer_labels": layers,
            "default_layer": bank.default_layer or "",
        }
    if kind == "rozm":
        src_sr, fmt_label, raw_diphones = _read_rozm_bank_raw(source_path)
        return {
            "source_kind": f"Розмовлялька ({fmt_label}, {src_sr} Гц)",
            "name": os.path.basename(os.path.normpath(source_path)),
            "count": len(raw_diphones),
            "count_label": "дифонов",
            "layers": [],
            "layer_labels": [],
            "default_layer": "",
        }
    if kind == "nikolai":
        with open(source_path, "rb") as f:
            hdr = f.read(32)
        if len(hdr) >= 24 and hdr[:4] == b"NVB1":
            _m, sr, f0, ucnt, _pc, _r0, _r1, _r2 = struct.unpack("<4sIfIIIII", hdr)
            return {
                "source_kind": f"Nikolai NVB1 ({sr} Гц, ~{f0:.0f} Гц)",
                "name": os.path.splitext(os.path.basename(source_path))[0],
                "count": int(ucnt),
                "count_label": "дифонов",
                "layers": [],
                "layer_labels": [],
                "default_layer": "",
            }
        return {
            "source_kind": "Nikolai STAD (16000 Гц A-law, ~83 Гц)",
            "name": os.path.splitext(os.path.basename(source_path))[0],
            "count": 2665,
            "count_label": "дифонов",
            "layers": [],
            "layer_labels": [],
            "default_layer": "",
        }
    oto_mod = _load_utau_module("_nikolai_oto_parser", "oto_parser.py")
    bank = oto_mod.UtauVoicebank(source_path)
    if not bank.entries_by_alias:
        raise ValueError(f"В папке не найден рабочий oto.ini: {source_path}")
    caps = bank.capabilities
    parts = []
    if caps.get("has_vcv"):
        parts.append("VCV")
    if caps.get("has_cvvc"):
        parts.append("CVVC")
    if caps.get("has_cv"):
        parts.append("CV")
    layers_map: Dict[str, List[float]] = {}
    for ents in bank.entries_by_alias.values():
        for e in ents:
            if not _is_utau_entry_clean(e) or e.pitch_hz is None:
                continue
            _, suf = _strip_utau_pitch_suffix(e.raw_alias)
            lbl = suf or e.source_folder or f"{int(round(e.pitch_hz))}Hz"
            layers_map.setdefault(lbl, []).append(float(e.pitch_hz))
    valid = sorted(
        [(lbl, float(np.median(hzs))) for lbl, hzs in layers_map.items() if len(hzs) >= 30],
        key=lambda kv: kv[1],
    )
    layer_labels = [lbl for lbl, _ in valid] if len(valid) >= 2 else []
    layer_disp = [f"{lbl} ({hz:.0f} Hz)" for lbl, hz in valid] if len(valid) >= 2 else []
    default_layer = layer_labels[len(layer_labels) // 2] if layer_labels else ""
    return {
        "source_kind": "UTAU (" + ("+".join(parts) or "oto.ini") + ")",
        "name": bank.character_info.get("name") or os.path.basename(os.path.normpath(source_path)),
        "count": int(caps.get("total_aliases", len(bank.entries_by_alias))),
        "count_label": "алиасов",
        "layers": layer_labels,
        "layer_labels": layer_disp,
        "default_layer": default_layer,
    }


def main():
    import json
    for stream in (sys.stdout, sys.stderr):
        if stream is not None and hasattr(stream, "reconfigure"):
            try:
                stream.reconfigure(encoding="utf-8", errors="replace")
            except Exception:
                pass
    ap = argparse.ArgumentParser(
        description="Convert VOCALOID / UTAU / Rozmovlyalka <-> Nikolai .nvb (16 kHz / 44.1 kHz HD)"
    )
    src = ap.add_mutually_exclusive_group(required=True)
    src.add_argument("--from-vocaloid", help="Path to VOCALOID .ddb/.ddi file or voicebank folder")
    src.add_argument("--from-utau", help="Path to UTAU voicebank folder (containing oto.ini)")
    src.add_argument("--from-rozm", help="Path to Rozmovlyalka voicebank folder (snf1/snf2/snf3/hq)")
    src.add_argument("--upscale-nikolai", help="Path to nicolai16.dat or .nvb to DSP-upscale to HD sample rate")
    src.add_argument("--to-rozm", help="Path to nicolai16.dat or .nvb to export as Rozmovlyalka voicebank folder")
    ap.add_argument("-o", "--output", default="", help="Output .nvb file (or Rozmovlyalka folder for --to-rozm)")
    ap.add_argument("--layer", default="", help="Pitch layer label (e.g. C4, E4, F4); default auto-picks speaking register")
    ap.add_argument("--sr", type=int, default=16000, choices=(16000, 22050, 44100), help="Target NVB1 sample rate (default 16000; use 44100 for HD)")
    ap.add_argument("--rozm-format", default="snf3", choices=("snf3", "snf2", "snf1", "hq"), help="Output format for --to-rozm (default snf3)")
    ap.add_argument("--inspect", action="store_true", help="Print JSON metadata about the source voicebank and exit")
    args = ap.parse_args()

    if args.inspect:
        if args.from_vocaloid:
            info = inspect_voicebank("vocaloid", args.from_vocaloid)
        elif args.from_utau:
            info = inspect_voicebank("utau", args.from_utau)
        elif args.from_rozm:
            info = inspect_voicebank("rozm", args.from_rozm)
        else:
            info = inspect_voicebank("nikolai", args.upscale_nikolai or args.to_rozm)
        print(json.dumps(info, ensure_ascii=True))
        return

    if not args.output:
        ap.error("-o/--output is required unless --inspect is set")

    if args.upscale_nikolai:
        target_sr = args.sr if args.sr != 16000 else 44100
        upscale_nikolai_to_hd(args.upscale_nikolai, args.output, target_sr=target_sr)
    elif args.to_rozm:
        convert_nikolai_to_rozm(args.to_rozm, args.output, bank_format=args.rozm_format)
    else:
        set_target_sr(args.sr)
        if args.from_vocaloid:
            convert_vocaloid_to_nvb(args.from_vocaloid, args.output, layer_hint=args.layer)
        elif args.from_utau:
            convert_utau_to_nvb(args.from_utau, args.output, layer_hint=args.layer)
        elif args.from_rozm:
            convert_rozm_to_nvb(args.from_rozm, args.output)


if __name__ == "__main__":
    main()
