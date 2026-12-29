"""Intelligibility regression: synthesize sentences and transcribe them with
faster-whisper (pip install faster-whisper). Prints per-sentence character
error rate. Usage: python asr_check.py <nikolai_tts_cli> [extra cli args]"""
import re, subprocess, sys, os, difflib, wave
import numpy as np
from faster_whisper import WhisperModel

SENTENCES = [
    "Привет, Николай!",
    "Сегодня хорошая погода, и мы пойдём гулять в парк.",
    "Где ты был вчера вечером?",
    "Ты придёшь завтра?",
    "Мальчик читал интересную книгу.",
    "Красивые города стояли на берегах широких рек.",
    "Синтезатор речи снова говорит.",
    "Поезд прибывает на первый путь.",
]

def norm(s):
    s = s.lower().replace("ё", "е")
    return re.sub(r"[^а-я ]", "", s).split()

def main():
    cli = sys.argv[1]; extra = sys.argv[2:]
    root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
    model = WhisperModel("small", device="cpu", compute_type="int8",
                         download_root=os.environ.get("WHISPER_DIR"))
    tot_err = tot_len = 0
    for i, s in enumerate(SENTENCES):
        wav = f"/tmp/asr_{i}.wav"
        subprocess.run([cli, "-t", s, "-o", wav,
                        "--bank", f"{root}/Elan/nicolai16.dat", "--exc", f"{root}/Elan/exc_rus.txt",
                        "--abb", f"{root}/Elan/abb_rus.txt"] + extra, check=True, capture_output=True)
        with wave.open(wav) as w:
            audio = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(np.float32) / 32768
        segs, _ = model.transcribe(audio, language="ru", beam_size=5)
        hyp = " ".join(x.text for x in segs).strip()
        ref_c, hyp_c = " ".join(norm(s)), " ".join(norm(hyp))
        sm = difflib.SequenceMatcher(None, ref_c, hyp_c)
        err = max(len(ref_c), len(hyp_c)) - sum(b.size for b in sm.get_matching_blocks())
        tot_err += err; tot_len += len(ref_c)
        print(f"{err/len(ref_c):5.2f}  {s}  ->  {hyp}")
    print(f"CER total: {tot_err/tot_len:.3f}")

if __name__ == "__main__":
    main()
