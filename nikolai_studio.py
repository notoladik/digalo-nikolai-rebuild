# -*- coding: utf-8 -*-
"""Nikolai TTS Studio — GUI для тестирования переписанного движка ENGINE_REBUILD."""

import json
import math
import os
import re
import struct
import subprocess
import sys
import tempfile
import threading
import tkinter as tk
from tkinter import filedialog, messagebox, ttk

try:
    import winsound
except ImportError:
    winsound = None


PRESETS = {
    "Нейтральная речь (оригинал)": (
        "Привет. Добрый вечер. Сегодня хорошая погода. "
        "Меня зовут Николай, и я говорю оригинальной интонацией и скоростью."
    ),
    "Вопросы, перечисления и ИК[1..13]": (
        "Как дела? О чём ты думаешь? Ты придёшь завтра? Знаешь ли ты эту песню? "
        "Вот это да! Ну не знаю... Слушай внимательно: яблоки, груши, сливы (и вишня)."
    ),
    "Омографы, ударения и tr_file1": (
        "У дома стоят новые дома; сколько они стоят? Два города и большие города. "
        "Нет воды, но тёплые воды. Без вести пропал, до ночи гулял. Ну вот, если только да нет."
    ),
    "Аббревиатуры vs растягивания": (
        "СССР, ФСБ, МЧС, РФ, ссср. "
        "Привеееет. Аааааа. Ссссс. ССССС. Ррррр. Хммм. Тссс. Ну лаааадно."
    ),
    "Числительные и даты (6 падежей)": (
        "Сегодня 26.12.2026. К 8 марта приехали около 250 человек с 500 рублями, "
        "а до 15 мая осталось без 1 минуты 3 часа."
    ),
    "Эмоции (скобочки и тильда)": (
        "Привет))) Как же я рад тебя видеть! "
        "Эхх((( Ну почему так вышло... Ладно, пойдём гулять~"
    ),
    "Инлайн-теги SAPI4 (\\Spd / \\Pit / \\Pau)": (
        "Обычный голос. \\Spd=140\\ Теперь говорю быстрее! \\Rst\\ "
        "\\Pit=130\\ А теперь повыше. \\Pau=400\\ \\Pit=75\\ И совсем низко."
    ),
}


def read_nvb_header(path: str):
    """Reads (sample_rate, base_f0_hz) from a 32-byte NVB1 header."""
    try:
        with open(path, "rb") as f:
            hdr = f.read(16)
        if len(hdr) >= 12 and hdr[:4] == b"NVB1":
            sr, hz = struct.unpack("<If", hdr[4:12])
            sr = int(sr) if 8000 <= sr <= 48000 else 16000
            hz = float(hz) if 40.0 <= hz <= 800.0 else 83.0
            return sr, hz
    except OSError:
        pass
    return 16000, 83.0


def _fmt_sr_khz(sr: int) -> str:
    return f"{sr / 1000.0:.1f} кГц".replace(".0 ", " ")


def discover_voices(script_dir: str):
    """Returns list of (display_label, nvb_path_or_empty, base_f0_hz)."""
    voices = [("Николай (оригинал nicolai16.dat, 16 кГц, ~83 Гц)", "", 83.0)]
    voices_dir = os.path.join(script_dir, "voices")
    if os.path.isdir(voices_dir):
        for fn in sorted(os.listdir(voices_dir)):
            if fn.lower().endswith(".nvb"):
                full = os.path.join(voices_dir, fn)
                sr, hz = read_nvb_header(full)
                name = os.path.splitext(fn)[0]
                voices.append((f"{name} ({_fmt_sr_khz(sr)}, ~{hz:.0f} Гц)", full, hz))
    return voices


def find_engine_paths(script_dir: str):
    cli_candidates = [
        os.path.join(script_dir, "ENGINE_REBUILD", "build-x64", "Release", "nikolai_tts_cli.exe"),
        os.path.join(script_dir, "dist", "x64", "nikolai_tts_cli.exe"),
        os.path.join(script_dir, "ENGINE_REBUILD", "build-x86", "Release", "nikolai_tts_cli.exe"),
        os.path.join(script_dir, "dist", "x86", "nikolai_tts_cli.exe"),
    ]
    bank_candidates = [
        os.path.join(script_dir, "VOICE_DATA", "nicolai16.dat"),
        os.path.join(script_dir, "Elan", "nicolai16.dat"),
        os.path.join(script_dir, "dist", "data", "nicolai16.dat"),
    ]
    exc_candidates = [
        os.path.join(script_dir, "Elan", "exc_rus.txt"),
        os.path.join(script_dir, "dist", "data", "exc_rus.txt"),
    ]
    abb_candidates = [
        os.path.join(script_dir, "Elan", "abb_rus.txt"),
        os.path.join(script_dir, "dist", "data", "abb_rus.txt"),
    ]
    pick = lambda lst: next((p for p in lst if os.path.exists(p)), lst[0])
    return pick(cli_candidates), pick(bank_candidates), pick(exc_candidates), pick(abb_candidates)


class NikolaiStudioApp(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title("Nikolai TTS Studio — ENGINE_REBUILD")
        self.geometry("820x700")
        self.minsize(700, 580)
        self.configure(bg="#1e1e2e")

        self.style = ttk.Style(self)
        self.style.theme_use("clam")
        self._setup_styles()

        self.script_dir = os.path.dirname(os.path.abspath(__file__))
        self.cli_exe, self.bank_path, self.exc_path, self.abb_path = find_engine_paths(self.script_dir)
        self.temp_wav = os.path.join(tempfile.gettempdir(), "nikolai_studio_preview.wav")
        self.is_busy = False

        self.voices = discover_voices(self.script_dir)
        self.voice_var = tk.StringVar(value=self.voices[0][0])
        self.prosody_var = tk.StringVar(value="classic")
        self.rate_var = tk.DoubleVar(value=1.0)
        self.pitch_var = tk.DoubleVar(value=1.0)
        self.intonation_var = tk.DoubleVar(value=1.0)
        self.volume_var = tk.DoubleVar(value=1.0)
        self.stretch_var = tk.BooleanVar(value=True)
        self.smooth_var = tk.BooleanVar(value=True)
        self.preset_var = tk.StringVar(value=list(PRESETS.keys())[0])

        self._build_ui()
        self._update_readouts()
        self._check_files()

        self.bind("<Control-Return>", lambda _e: self.on_speak())
        self.protocol("WM_DELETE_WINDOW", self._on_close)

    def _setup_styles(self):
        self.style.configure("Dark.TFrame", background="#1e1e2e")
        self.style.configure("Card.TFrame", background="#252639")
        self.style.configure("Dark.TLabel", background="#1e1e2e", foreground="#cdd6f4", font=("Segoe UI", 9))
        self.style.configure("Card.TLabel", background="#252639", foreground="#cdd6f4", font=("Segoe UI", 9))
        self.style.configure("Card.TRadiobutton", background="#252639", foreground="#cdd6f4", font=("Segoe UI", 9))
        self.style.configure("Card.TCheckbutton", background="#252639", foreground="#cdd6f4", font=("Segoe UI", 9))
        self.style.map("Card.TRadiobutton", background=[("active", "#252639")])
        self.style.map("Card.TCheckbutton", background=[("active", "#252639")])
        self.style.configure("Dark.Horizontal.TScale", background="#252639", troughcolor="#313244")

    def _build_ui(self):
        # Header
        hdr = tk.Frame(self, bg="#181825", pady=10, padx=16)
        hdr.pack(fill=tk.X)
        tk.Label(
            hdr, text="Nikolai TTS Studio", font=("Segoe UI", 15, "bold"),
            fg="#cdd6f4", bg="#181825"
        ).pack(side=tk.LEFT)
        tk.Label(
            hdr, text="ENGINE_REBUILD (C++17 • d.dat • tr_file1 • IK[1..13] • TD-PSOLA)",
            font=("Segoe UI", 9), fg="#9399b2", bg="#181825"
        ).pack(side=tk.RIGHT, pady=(4, 0))

        body = tk.Frame(self, bg="#1e1e2e", padx=14, pady=10)
        body.pack(fill=tk.BOTH, expand=True)

        # Voice selector row (Nikolai + custom voices/*.nvb)
        vrow = tk.Frame(body, bg="#1e1e2e")
        vrow.pack(fill=tk.X, pady=(0, 6))
        tk.Label(vrow, text="Голос (.dat / .nvb):", bg="#1e1e2e", fg="#cdd6f4",
                 font=("Segoe UI", 9, "bold")).pack(side=tk.LEFT, padx=(0, 8))
        self.cb_voice = ttk.Combobox(
            vrow, textvariable=self.voice_var,
            values=[v[0] for v in self.voices],
            state="readonly", width=36
        )
        self.cb_voice.pack(side=tk.LEFT, fill=tk.X, expand=True)
        self.cb_voice.bind("<<ComboboxSelected>>", lambda _e: self._update_readouts())
        tk.Button(
            vrow, text="Конвертер...", command=self.on_open_converter,
            bg="#cba6f7", fg="#11111b", font=("Segoe UI", 9, "bold"),
            activebackground="#f5c2e7", relief=tk.FLAT, padx=10, pady=2, cursor="hand2"
        ).pack(side=tk.RIGHT, padx=(6, 0))
        tk.Button(
            vrow, text="Обновить", command=self._refresh_voices,
            bg="#313244", fg="#cdd6f4", relief=tk.FLAT, padx=8, pady=2, cursor="hand2"
        ).pack(side=tk.RIGHT, padx=(6, 0))
        tk.Button(
            vrow, text="Открыть .nvb...", command=self._browse_nvb,
            bg="#313244", fg="#cdd6f4", relief=tk.FLAT, padx=8, pady=2, cursor="hand2"
        ).pack(side=tk.RIGHT, padx=(8, 0))

        # Preset selector row
        prow = tk.Frame(body, bg="#1e1e2e")
        prow.pack(fill=tk.X, pady=(0, 6))
        tk.Label(prow, text="Пресет для проверки:", bg="#1e1e2e", fg="#cdd6f4",
                 font=("Segoe UI", 9, "bold")).pack(side=tk.LEFT, padx=(0, 8))
        cb = ttk.Combobox(prow, textvariable=self.preset_var, values=list(PRESETS.keys()),
                          state="readonly", width=36)
        cb.pack(side=tk.LEFT, fill=tk.X, expand=True)
        cb.bind("<<ComboboxSelected>>", self._apply_preset)
        tk.Button(
            prow, text="Очистить", command=lambda: self.txt_input.delete("1.0", tk.END),
            bg="#313244", fg="#cdd6f4", relief=tk.FLAT, padx=10, pady=2, cursor="hand2"
        ).pack(side=tk.RIGHT, padx=(8, 0))

        # Text input
        self.txt_input = tk.Text(
            body, wrap=tk.WORD, font=("Segoe UI", 11), bg="#313244", fg="#cdd6f4",
            insertbackground="#cdd6f4", relief=tk.FLAT, padx=10, pady=8, height=5
        )
        self.txt_input.pack(fill=tk.X, pady=(0, 10))
        self.txt_input.insert("1.0", PRESETS[self.preset_var.get()])

        # Controls card
        card = ttk.Frame(body, style="Card.TFrame", padding=12)
        card.pack(fill=tk.X, pady=(0, 10))

        # Top options row: prosody mode + checkboxes + reset
        top_opt = ttk.Frame(card, style="Card.TFrame")
        top_opt.pack(fill=tk.X, pady=(0, 8))
        ttk.Label(top_opt, text="Интонация:", style="Card.TLabel").pack(side=tk.LEFT, padx=(0, 6))
        ttk.Radiobutton(top_opt, text="Classic (оригинал mtsyc32)", variable=self.prosody_var,
                        value="classic", style="Card.TRadiobutton", command=self._update_readouts).pack(side=tk.LEFT, padx=(0, 10))
        ttk.Radiobutton(top_opt, text="Modern", variable=self.prosody_var,
                        value="modern", style="Card.TRadiobutton", command=self._update_readouts).pack(side=tk.LEFT, padx=(0, 16))
        ttk.Checkbutton(top_opt, text="Растягивание (привеееет / ссссс)", variable=self.stretch_var,
                        style="Card.TCheckbutton").pack(side=tk.LEFT, padx=(0, 12))
        ttk.Checkbutton(top_opt, text="Сглаживание", variable=self.smooth_var,
                        style="Card.TCheckbutton").pack(side=tk.LEFT)
        tk.Button(
            top_opt, text="Сброс", command=self._reset_params,
            bg="#45475a", fg="#cdd6f4", relief=tk.FLAT, padx=8, pady=1, cursor="hand2"
        ).pack(side=tk.RIGHT)

        # Sliders grid
        sgrid = ttk.Frame(card, style="Card.TFrame")
        sgrid.pack(fill=tk.X)
        sgrid.columnconfigure(1, weight=1)
        sgrid.columnconfigure(4, weight=1)

        self.lbl_rate = ttk.Label(sgrid, style="Card.TLabel", width=22)
        self.lbl_pitch = ttk.Label(sgrid, style="Card.TLabel", width=22)
        self.lbl_into = ttk.Label(sgrid, style="Card.TLabel", width=22)
        self.lbl_vol = ttk.Label(sgrid, style="Card.TLabel", width=22)

        self._add_slider(sgrid, 0, 0, "Скорость:", self.rate_var, 0.40, 2.50, self.lbl_rate)
        self._add_slider(sgrid, 0, 3, "Высота:", self.pitch_var, 0.30, 5.00, self.lbl_pitch)
        self._add_slider(sgrid, 1, 0, "Выразительность:", self.intonation_var, 0.00, 1.80, self.lbl_into)
        self._add_slider(sgrid, 1, 3, "Громкость:", self.volume_var, 0.20, 1.50, self.lbl_vol)

        # Buttons bar
        brow = tk.Frame(body, bg="#1e1e2e")
        brow.pack(fill=tk.X, pady=(0, 10))

        self.btn_speak = tk.Button(
            brow, text="▶ Озвучить (Ctrl+Enter)", command=self.on_speak,
            font=("Segoe UI", 10, "bold"), bg="#89b4fa", fg="#11111b",
            activebackground="#b4befe", relief=tk.FLAT, padx=16, pady=7, cursor="hand2"
        )
        self.btn_speak.pack(side=tk.LEFT, padx=(0, 8))

        self.btn_stop = tk.Button(
            brow, text="■ Стоп", command=self.on_stop,
            font=("Segoe UI", 10), bg="#f38ba8", fg="#11111b",
            activebackground="#eba0ac", relief=tk.FLAT, padx=14, pady=7, cursor="hand2"
        )
        self.btn_stop.pack(side=tk.LEFT, padx=(0, 8))

        self.btn_save = tk.Button(
            brow, text="💾 Сохранить WAV...", command=self.on_save_wav,
            font=("Segoe UI", 10), bg="#a6e3a1", fg="#11111b",
            activebackground="#94e2d5", relief=tk.FLAT, padx=14, pady=7, cursor="hand2"
        )
        self.btn_save.pack(side=tk.LEFT, padx=(0, 8))

        self.btn_trace = tk.Button(
            brow, text="🔍 Только анализ (--trace)", command=self.on_trace_only,
            font=("Segoe UI", 10), bg="#45475a", fg="#cdd6f4",
            activebackground="#585b70", relief=tk.FLAT, padx=12, pady=7, cursor="hand2"
        )
        self.btn_trace.pack(side=tk.LEFT)

        # Trace output panel
        tk.Label(
            body, text="Разбор движка (фразы, ударения ' / >, контуры IK[1..13], фонемы и длительность):",
            bg="#1e1e2e", fg="#a6adc8", font=("Segoe UI", 9, "bold")
        ).pack(anchor=tk.W, pady=(0, 4))

        tframe = tk.Frame(body, bg="#181825")
        tframe.pack(fill=tk.BOTH, expand=True)
        self.txt_trace = tk.Text(
            tframe, wrap=tk.WORD, font=("Consolas", 9), bg="#181825", fg="#a6e3a1",
            relief=tk.FLAT, padx=10, pady=8, state=tk.DISABLED
        )
        sb = ttk.Scrollbar(tframe, orient=tk.VERTICAL, command=self.txt_trace.yview)
        self.txt_trace.configure(yscrollcommand=sb.set)
        sb.pack(side=tk.RIGHT, fill=tk.Y)
        self.txt_trace.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)

        # Status bar
        self.status_var = tk.StringVar(value="Готов к работе")
        tk.Label(
            self, textvariable=self.status_var, anchor=tk.W,
            bg="#11111b", fg="#a6adc8", font=("Segoe UI", 9), padx=12, pady=5
        ).pack(fill=tk.X, side=tk.BOTTOM)

    def _add_slider(self, parent, row, col, title, var, lo, hi, lbl_widget):
        ttk.Label(parent, text=title, style="Card.TLabel").grid(row=row, column=col, sticky="w", padx=(0, 6), pady=3)
        sc = ttk.Scale(parent, variable=var, from_=lo, to=hi, orient=tk.HORIZONTAL,
                       style="Dark.Horizontal.TScale", command=lambda _v: self._update_readouts())
        sc.grid(row=row, column=col + 1, sticky="ew", padx=(0, 6), pady=3)
        lbl_widget.grid(row=row, column=col + 2, sticky="w", padx=(0, 12), pady=3)

    def _selected_voice(self):
        cur = self.voice_var.get()
        for v in self.voices:
            if v[0] == cur:
                return v
        return self.voices[0]

    def _refresh_voices(self):
        cur_path = self._selected_voice()[1]
        self.voices = discover_voices(self.script_dir)
        self.cb_voice["values"] = [v[0] for v in self.voices]
        match = next((v[0] for v in self.voices if v[1] == cur_path), self.voices[0][0])
        self.voice_var.set(match)
        self._update_readouts()

    def _browse_nvb(self):
        path = filedialog.askopenfilename(
            title="Выбрать голосовой банк (.nvb)",
            initialdir=os.path.join(self.script_dir, "voices") if os.path.isdir(os.path.join(self.script_dir, "voices")) else self.script_dir,
            filetypes=[("Nikolai VoiceBank (*.nvb)", "*.nvb"), ("All files", "*.*")]
        )
        if not path:
            return
        sr, hz = read_nvb_header(path)
        lbl = f"{os.path.splitext(os.path.basename(path))[0]} ({_fmt_sr_khz(sr)}, ~{hz:.0f} Гц)"
        if not any(v[1] == path for v in self.voices):
            self.voices.append((lbl, path, hz))
            self.cb_voice["values"] = [v[0] for v in self.voices]
        self.voice_var.set(lbl)
        self._update_readouts()

    def _update_readouts(self):
        r = self.rate_var.get()
        p = self.pitch_var.get()
        # SAPI4 speed & SAPI5 rate equivalents (verified against mtsyc32.dll & ettsengines5.dll)
        normal_dur = 170.0 - 84.0 * (49.0 / 89.0)
        s4_spd = int(round((170.0 - normal_dur / max(r, 0.05)) * (89.0 / 49.0)))
        s5_rate = int(round(10.0 * math.log(max(r, 0.1)) / math.log(3.0)))
        _lbl, v_path, v_hz = self._selected_voice()
        auto_base = v_hz if v_path else 83.0
        base_f0 = auto_base * p
        s4_pit = int(round(p * 100.0))
        self.lbl_rate.configure(text=f"{r:.2f}x (S4:{s4_spd} / S5:{s5_rate:+d})")
        self.lbl_pitch.configure(text=f"{p:.2f}x (~{base_f0:.0f} Гц, S4:{s4_pit})")
        self.lbl_into.configure(text=f"{self.intonation_var.get():.2f}")
        self.lbl_vol.configure(text=f"{int(round(self.volume_var.get() * 100))}%")

    def _apply_preset(self, _evt=None):
        key = self.preset_var.get()
        if key in PRESETS:
            self.txt_input.delete("1.0", tk.END)
            self.txt_input.insert("1.0", PRESETS[key])

    def _reset_params(self):
        self.prosody_var.set("classic")
        self.rate_var.set(1.0)
        self.pitch_var.set(1.0)
        self.intonation_var.set(1.0)
        self.volume_var.set(1.0)
        self.stretch_var.set(True)
        self.smooth_var.set(True)
        self._update_readouts()

    def _check_files(self):
        missing = [p for p in (self.cli_exe, self.bank_path, self.exc_path, self.abb_path) if not os.path.exists(p)]
        if missing:
            self.status_var.set("Не найдены файлы движка: " + ", ".join(os.path.basename(m) for m in missing))
            self.btn_speak.config(state=tk.DISABLED)
            self.btn_save.config(state=tk.DISABLED)
            self.btn_trace.config(state=tk.DISABLED)
        else:
            self.status_var.set(f"Движок готов: {os.path.relpath(self.cli_exe, self.script_dir)}")

    def _build_cmd(self, text_file: str, out_wav: str):
        cmd = [
            self.cli_exe,
            "--bank", self.bank_path,
            "--exc", self.exc_path,
            "--abb", self.abb_path,
            "-i", text_file,
            "-o", out_wav,
            "--prosody", self.prosody_var.get(),
            "--rate", f"{self.rate_var.get():.3f}",
            "--pitch", f"{self.pitch_var.get():.3f}",
            "--intonation", f"{self.intonation_var.get():.3f}",
            "--volume", f"{self.volume_var.get():.3f}",
            "--trace",
        ]
        if not self.stretch_var.get():
            cmd.append("--no-stretch")
        if not self.smooth_var.get():
            cmd.append("--no-smooth")
        _vlbl, v_path, _vhz = self._selected_voice()
        if v_path:
            cmd.extend(["--voice", v_path])
        return cmd

    def _set_trace(self, text: str):
        self.txt_trace.configure(state=tk.NORMAL)
        self.txt_trace.delete("1.0", tk.END)
        self.txt_trace.insert("1.0", text)
        self.txt_trace.configure(state=tk.DISABLED)

    def _run_synth(self, out_wav: str, play_after: bool, notify_saved: bool = False):
        if self.is_busy:
            return
        text = self.txt_input.get("1.0", tk.END).strip()
        if not text:
            messagebox.showwarning("Пустой текст", "Введите текст для синтеза.")
            return
        self.on_stop()
        self.is_busy = True
        self.btn_speak.config(state=tk.DISABLED)
        self.btn_save.config(state=tk.DISABLED)
        self.btn_trace.config(state=tk.DISABLED)
        self.status_var.set("Синтез речи...")

        def worker():
            tmp_txt = None
            try:
                with tempfile.NamedTemporaryFile("w", encoding="utf-8", suffix=".txt", delete=False) as tf:
                    tf.write(text)
                    tmp_txt = tf.name
                cmd = self._build_cmd(tmp_txt, out_wav)
                creation = subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0
                res = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8",
                                     errors="replace", creationflags=creation)
                if res.returncode != 0:
                    err = res.stderr.strip() or res.stdout.strip() or f"Код ошибки {res.returncode}"
                    self.after(0, lambda: self._on_done(False, err, ""))
                    return
                trace_out = res.stdout.strip()
                if play_after and winsound is not None and os.path.exists(out_wav):
                    winsound.PlaySound(out_wav, winsound.SND_FILENAME | winsound.SND_ASYNC)
                summary = trace_out.splitlines()[-1] if trace_out else "Готово"
                if notify_saved:
                    summary = f"Сохранено: {out_wav}"
                self.after(0, lambda: self._on_done(True, summary, trace_out))
            except Exception as exc:
                self.after(0, lambda e=str(exc): self._on_done(False, e, ""))
            finally:
                if tmp_txt and os.path.exists(tmp_txt):
                    try:
                        os.remove(tmp_txt)
                    except OSError:
                        pass

        threading.Thread(target=worker, daemon=True).start()

    def _on_done(self, ok: bool, msg: str, trace_out: str):
        self.is_busy = False
        self.btn_speak.config(state=tk.NORMAL)
        self.btn_save.config(state=tk.NORMAL)
        self.btn_trace.config(state=tk.NORMAL)
        if ok:
            self._set_trace(trace_out)
            self.status_var.set(msg)
        else:
            self.status_var.set(f"Ошибка: {msg}")
            messagebox.showerror("Ошибка синтеза", msg)

    def on_speak(self):
        self._run_synth(self.temp_wav, play_after=True)

    def on_trace_only(self):
        self._run_synth(self.temp_wav, play_after=False)

    def on_save_wav(self):
        path = filedialog.asksaveasfilename(
            title="Сохранить WAV", defaultextension=".wav",
            filetypes=[("WAV audio", "*.wav"), ("All files", "*.*")],
            initialfile="nikolai_out.wav"
        )
        if path:
            self._run_synth(path, play_after=False, notify_saved=True)

    def on_stop(self):
        if winsound is not None:
            winsound.PlaySound(None, winsound.SND_PURGE)

    def _select_voice_by_path(self, nvb_path: str):
        self._refresh_voices()
        norm = os.path.normcase(os.path.abspath(nvb_path))
        for lbl, vp, _hz in self.voices:
            if vp and os.path.normcase(os.path.abspath(vp)) == norm:
                self.voice_var.set(lbl)
                self._update_readouts()
                return
        if os.path.isfile(nvb_path):
            sr, hz = read_nvb_header(nvb_path)
            lbl = f"{os.path.splitext(os.path.basename(nvb_path))[0]} ({_fmt_sr_khz(sr)}, ~{hz:.0f} Гц)"
            self.voices.append((lbl, nvb_path, hz))
            self.cb_voice["values"] = [v[0] for v in self.voices]
            self.voice_var.set(lbl)
            self._update_readouts()

    def on_open_converter(self):
        conv_script = os.path.join(self.script_dir, "ENGINE_REBUILD", "tools", "convert_voicebank.py")
        if not os.path.isfile(conv_script):
            messagebox.showerror("Конвертер не найден", f"Не найден скрипт:\n{conv_script}")
            return
        VoiceConverterDialog(self, self.script_dir, conv_script, on_converted=self._select_voice_by_path)

    def _on_close(self):
        self.on_stop()
        self.destroy()


def _slugify_voice_name(raw: str) -> str:
    s = re.sub(r"[^0-9A-Za-zА-Яа-яЁё_\-]+", "_", (raw or "").strip()).strip("_").lower()
    return s or "custom_voice"


class VoiceConverterDialog(tk.Toplevel):
    """Окно конвертации UTAU / VOCALOID / Розмовлялька <-> Nikolai .nvb (16 / 44.1 кГц HD)."""

    MODES = [
        ("UTAU (папка oto.ini) → .nvb", "utau"),
        ("VOCALOID (.ddb / .ddi) → .nvb", "vocaloid"),
        ("Розмовлялька (snf1/2/3/hq) → .nvb", "rozm"),
        ("Апскейл Николая (.dat / .nvb) → 44.1 кГц HD .nvb", "upscale"),
        ("Николай / .nvb → Розмовлялька (snf3/snf2/snf1/hq)", "to_rozm"),
    ]

    def __init__(self, parent: tk.Tk, script_dir: str, conv_script: str, on_converted=None):
        super().__init__(parent)
        self.title("Конвертер банков (UTAU / VOCALOID / Розмовлялька ↔ Nikolai .nvb)")
        self.geometry("720x520")
        self.minsize(620, 460)
        self.configure(bg="#1e1e2e")
        self.transient(parent)

        self.script_dir = script_dir
        self.conv_script = conv_script
        self.on_converted = on_converted
        self.is_running = False
        self.layer_codes = [""]  # index 0 = auto

        self.mode_lbl_var = tk.StringVar(value=self.MODES[0][0])
        self.src_var = tk.StringVar(value="")
        self.out_var = tk.StringVar(value="")
        self.layer_var = tk.StringVar(value="(авто — речевой слой)")
        self.sr_var = tk.StringVar(value="16000 Гц (стандарт)")
        self.rozm_fmt_var = tk.StringVar(value="snf3")
        self.info_var = tk.StringVar(value="Выберите режим и исходный голосовой банк.")

        self._build_ui()

    def _mode_code(self) -> str:
        cur = self.mode_lbl_var.get()
        for lbl, code in self.MODES:
            if lbl == cur:
                return code
        return "utau"

    def _build_ui(self):
        hdr = tk.Frame(self, bg="#181825", pady=8, padx=14)
        hdr.pack(fill=tk.X)
        tk.Label(
            hdr, text="Конвертер и HD-апскейлер голосовых банков", font=("Segoe UI", 12, "bold"),
            fg="#cba6f7", bg="#181825"
        ).pack(side=tk.LEFT)
        tk.Label(
            hdr, text="Исходные банки не изменяются (read-only)", font=("Segoe UI", 8),
            fg="#9399b2", bg="#181825"
        ).pack(side=tk.RIGHT, pady=(3, 0))

        body = tk.Frame(self, bg="#1e1e2e", padx=14, pady=10)
        body.pack(fill=tk.BOTH, expand=True)

        # Mode selector
        krow = tk.Frame(body, bg="#1e1e2e")
        krow.pack(fill=tk.X, pady=(0, 8))
        tk.Label(krow, text="Режим:", bg="#1e1e2e", fg="#cdd6f4",
                 font=("Segoe UI", 9, "bold"), width=14, anchor="w").pack(side=tk.LEFT)
        cb_mode = ttk.Combobox(
            krow, textvariable=self.mode_lbl_var,
            values=[m[0] for m in self.MODES], state="readonly"
        )
        cb_mode.pack(side=tk.LEFT, fill=tk.X, expand=True)
        cb_mode.bind("<<ComboboxSelected>>", lambda _e: self._on_mode_change())

        # Source path row
        srow = tk.Frame(body, bg="#1e1e2e")
        srow.pack(fill=tk.X, pady=(0, 6))
        tk.Label(srow, text="Источник:", bg="#1e1e2e", fg="#cdd6f4",
                 font=("Segoe UI", 9), width=14, anchor="w").pack(side=tk.LEFT)
        tk.Entry(
            srow, textvariable=self.src_var, bg="#313244", fg="#cdd6f4",
            insertbackground="#cdd6f4", relief=tk.FLAT, font=("Segoe UI", 9)
        ).pack(side=tk.LEFT, fill=tk.X, expand=True, padx=(0, 6), ipady=4)
        self.btn_browse_src = tk.Button(
            srow, text="Выбрать папку...", command=self._browse_source,
            bg="#45475a", fg="#cdd6f4", relief=tk.FLAT, padx=10, pady=3, cursor="hand2"
        )
        self.btn_browse_src.pack(side=tk.LEFT, padx=(0, 4))
        tk.Button(
            srow, text="Проверить", command=self._inspect_source,
            bg="#313244", fg="#89b4fa", relief=tk.FLAT, padx=8, pady=3, cursor="hand2"
        ).pack(side=tk.LEFT)

        # Bank inspection badge
        tk.Label(
            body, textvariable=self.info_var, anchor="w", justify=tk.LEFT,
            bg="#252639", fg="#a6e3a1", font=("Segoe UI", 9), padx=10, pady=6
        ).pack(fill=tk.X, pady=(2, 8))

        # Options row: Layer + Sample Rate / Rozm format
        optrow = tk.Frame(body, bg="#1e1e2e")
        optrow.pack(fill=tk.X, pady=(0, 6))
        tk.Label(optrow, text="Питч-слой:", bg="#1e1e2e", fg="#cdd6f4",
                 font=("Segoe UI", 9), width=14, anchor="w").pack(side=tk.LEFT)
        self.cb_layer = ttk.Combobox(
            optrow, textvariable=self.layer_var, values=["(авто — речевой слой)"],
            state="readonly", width=22
        )
        self.cb_layer.pack(side=tk.LEFT, padx=(0, 12))

        self.lbl_opt2 = tk.Label(optrow, text="Частота .nvb:", bg="#1e1e2e", fg="#cdd6f4", font=("Segoe UI", 9))
        self.lbl_opt2.pack(side=tk.LEFT, padx=(0, 6))
        self.cb_sr = ttk.Combobox(
            optrow, textvariable=self.sr_var,
            values=["16000 Гц (стандарт)", "44100 Гц (HD)"], state="readonly", width=20
        )
        self.cb_sr.pack(side=tk.LEFT, fill=tk.X, expand=True)
        self.cb_rozm_fmt = ttk.Combobox(
            optrow, textvariable=self.rozm_fmt_var,
            values=["snf3", "hq", "snf2", "snf1"], state="readonly", width=16
        )

        # Output path row
        orow = tk.Frame(body, bg="#1e1e2e")
        orow.pack(fill=tk.X, pady=(0, 10))
        self.lbl_out = tk.Label(orow, text="Выходной .nvb:", bg="#1e1e2e", fg="#cdd6f4",
                                font=("Segoe UI", 9), width=14, anchor="w")
        self.lbl_out.pack(side=tk.LEFT)
        tk.Entry(
            orow, textvariable=self.out_var, bg="#313244", fg="#cdd6f4",
            insertbackground="#cdd6f4", relief=tk.FLAT, font=("Segoe UI", 9)
        ).pack(side=tk.LEFT, fill=tk.X, expand=True, padx=(0, 6), ipady=4)
        tk.Button(
            orow, text="Куда сохранить...", command=self._browse_output,
            bg="#45475a", fg="#cdd6f4", relief=tk.FLAT, padx=10, pady=3, cursor="hand2"
        ).pack(side=tk.LEFT)

        # Action bar
        arow = tk.Frame(body, bg="#1e1e2e")
        arow.pack(fill=tk.X, pady=(0, 8))
        self.btn_run = tk.Button(
            arow, text="▶ Конвертировать", command=self._start_convert,
            font=("Segoe UI", 10, "bold"), bg="#a6e3a1", fg="#11111b",
            activebackground="#94e2d5", relief=tk.FLAT, padx=16, pady=6, cursor="hand2"
        )
        self.btn_run.pack(side=tk.LEFT)
        tk.Button(
            arow, text="Закрыть", command=self.destroy,
            font=("Segoe UI", 9), bg="#313244", fg="#cdd6f4",
            relief=tk.FLAT, padx=12, pady=6, cursor="hand2"
        ).pack(side=tk.RIGHT)

        # Log area
        lframe = tk.Frame(body, bg="#181825")
        lframe.pack(fill=tk.BOTH, expand=True)
        self.txt_log = tk.Text(
            lframe, wrap=tk.WORD, font=("Consolas", 9), bg="#181825", fg="#cdd6f4",
            relief=tk.FLAT, padx=8, pady=6, state=tk.DISABLED
        )
        sb = ttk.Scrollbar(lframe, orient=tk.VERTICAL, command=self.txt_log.yview)
        self.txt_log.configure(yscrollcommand=sb.set)
        sb.pack(side=tk.RIGHT, fill=tk.Y)
        self.txt_log.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)

    def _log(self, msg: str):
        self.txt_log.configure(state=tk.NORMAL)
        self.txt_log.insert(tk.END, msg + "\n")
        self.txt_log.see(tk.END)
        self.txt_log.configure(state=tk.DISABLED)

    def _on_mode_change(self):
        m = self._mode_code()
        if m in ("utau", "rozm"):
            self.btn_browse_src.configure(text="Выбрать папку...")
        elif m == "vocaloid":
            self.btn_browse_src.configure(text="Выбрать .ddb...")
        else:
            self.btn_browse_src.configure(text="Выбрать .dat/.nvb...")
        if m == "to_rozm":
            self.lbl_opt2.configure(text="Формат Розм.:")
            self.cb_sr.pack_forget()
            self.cb_rozm_fmt.pack(side=tk.LEFT, fill=tk.X, expand=True)
            self.lbl_out.configure(text="Папка Розм.:")
        else:
            self.lbl_opt2.configure(text="Частота .nvb:")
            self.cb_rozm_fmt.pack_forget()
            self.cb_sr.pack(side=tk.LEFT, fill=tk.X, expand=True)
            self.lbl_out.configure(text="Выходной .nvb:")
            if m == "upscale":
                self.sr_var.set("44100 Гц (HD)")
                default_dat = os.path.join(self.script_dir, "VOICE_DATA", "nicolai16.dat")
                if not self.src_var.get() and os.path.isfile(default_dat):
                    self.src_var.set(default_dat)
                    self._inspect_source()

    def _browse_source(self):
        m = self._mode_code()
        if m == "utau":
            path = filedialog.askdirectory(title="Выберите папку UTAU голосового банка (с oto.ini)")
        elif m == "rozm":
            path = filedialog.askdirectory(title="Выберите папку банка Розмовляльки (с ip2f / lp2f / Sd2f)")
        elif m == "vocaloid":
            path = filedialog.askopenfilename(
                title="Выберите файл VOCALOID (.ddb или .ddi)",
                filetypes=[("VOCALOID VoiceDB (*.ddb;*.ddi)", "*.ddb;*.ddi"), ("All files", "*.*")]
            )
        else:
            path = filedialog.askopenfilename(
                title="Выберите банк Николая (nicolai16.dat или *.nvb)",
                initialdir=self.script_dir,
                filetypes=[("Nikolai banks (*.dat;*.nvb)", "*.dat;*.nvb"), ("All files", "*.*")]
            )
        if not path:
            return
        self.src_var.set(path)
        self._inspect_source()

    def _browse_output(self):
        if self._mode_code() == "to_rozm":
            path = filedialog.askdirectory(title="Выберите папку для экспорта банка Розмовляльки")
            if path:
                self.out_var.set(path)
            return
        voices_dir = os.path.join(self.script_dir, "voices")
        os.makedirs(voices_dir, exist_ok=True)
        init_name = os.path.basename(self.out_var.get()) if self.out_var.get() else "custom_voice.nvb"
        path = filedialog.asksaveasfilename(
            title="Сохранить банк .nvb",
            initialdir=voices_dir,
            initialfile=init_name,
            defaultextension=".nvb",
            filetypes=[("Nikolai VoiceBank (*.nvb)", "*.nvb"), ("All files", "*.*")]
        )
        if path:
            self.out_var.set(path)

    def _mode_flag(self) -> str:
        return {
            "utau": "--from-utau",
            "vocaloid": "--from-vocaloid",
            "rozm": "--from-rozm",
            "upscale": "--upscale-nikolai",
            "to_rozm": "--to-rozm",
        }[self._mode_code()]

    def _inspect_source(self):
        src = self.src_var.get().strip()
        if not src:
            return
        flag = self._mode_flag()
        self.info_var.set("Анализ голосового банка...")

        def worker():
            try:
                creation = subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0
                env = os.environ.copy()
                env["PYTHONIOENCODING"] = "utf-8"
                env["PYTHONUTF8"] = "1"
                res = subprocess.run(
                    [sys.executable, self.conv_script, flag, src, "--inspect"],
                    capture_output=True, text=True, encoding="utf-8", errors="replace",
                    creationflags=creation, env=env
                )
                if res.returncode != 0:
                    err = res.stderr.strip() or res.stdout.strip() or f"Ошибка {res.returncode}"
                    self.after(0, lambda: self.info_var.set(f"Ошибка анализа: {err.splitlines()[-1]}"))
                    return
                info = json.loads(res.stdout.strip())
                self.after(0, lambda: self._apply_inspect_info(info, src))
            except Exception as exc:
                self.after(0, lambda e=str(exc): self.info_var.set(f"Ошибка анализа: {e}"))

        threading.Thread(target=worker, daemon=True).start()

    def _apply_inspect_info(self, info: dict, src: str):
        name = info.get("name") or os.path.basename(os.path.normpath(src))
        sk = info.get("source_kind", "")
        cnt = info.get("count", 0)
        clbl = info.get("count_label", "записей")
        layers = info.get("layers") or []
        layer_disp = info.get("layer_labels") or layers
        def_lyr = info.get("default_layer") or ""

        self.info_var.set(
            f"✓ {name}  •  {sk}  •  {cnt} {clbl}"
            + (f"  •  слои: {', '.join(layers)}" if layers else "")
        )
        self.layer_codes = [""] + list(layers)
        disp_vals = [f"(авто{': ' + def_lyr if def_lyr else ''})"] + list(layer_disp)
        self.cb_layer["values"] = disp_vals
        self.cb_layer.current(0)

        base_folder = os.path.splitext(os.path.basename(os.path.normpath(src)))[0]
        slug = _slugify_voice_name(base_folder)
        m = self._mode_code()
        if m == "to_rozm":
            rozm_voices = os.path.abspath(os.path.join(self.script_dir, "..", "rozmovlyalka", "voices"))
            base_dir = rozm_voices if os.path.isdir(rozm_voices) else os.path.join(self.script_dir, "voices")
            self.out_var.set(os.path.join(base_dir, f"{slug}_{self.rozm_fmt_var.get()}"))
        else:
            voices_dir = os.path.join(self.script_dir, "voices")
            suf = "_44k" if "44100" in self.sr_var.get() else ""
            if m == "rozm":
                slug = f"rozm_{slug}"
            elif m == "upscale":
                slug = f"{slug}_hd"
            self.out_var.set(os.path.join(voices_dir, f"{slug}{suf}.nvb"))

    def _start_convert(self):
        if self.is_running:
            return
        src = self.src_var.get().strip()
        out_path = self.out_var.get().strip()
        if not src or not os.path.exists(src):
            messagebox.showwarning("Нет источника", "Укажите существующий исходный банк.")
            return
        if not out_path:
            messagebox.showwarning("Нет пути сохранения", "Укажите путь сохранения.")
            return

        m = self._mode_code()
        if m != "to_rozm" and not out_path.lower().endswith(".nvb"):
            out_path += ".nvb"
            self.out_var.set(out_path)

        cmd = [sys.executable, self.conv_script, self._mode_flag(), src, "-o", out_path]
        if m == "to_rozm":
            cmd.extend(["--rozm-format", self.rozm_fmt_var.get()])
        else:
            sr_val = "44100" if "44100" in self.sr_var.get() else "16000"
            cmd.extend(["--sr", sr_val])
            idx = self.cb_layer.current()
            layer_code = self.layer_codes[idx] if 0 <= idx < len(self.layer_codes) else ""
            if layer_code:
                cmd.extend(["--layer", layer_code])

        self.is_running = True
        self.btn_run.config(state=tk.DISABLED, text="⏳ Конвертация...")
        self._log(f"Запуск: {' '.join(cmd)}")

        def worker():
            try:
                creation = subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0
                env = os.environ.copy()
                env["PYTHONIOENCODING"] = "utf-8"
                env["PYTHONUTF8"] = "1"
                proc = subprocess.Popen(
                    cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                    text=True, encoding="utf-8", errors="replace", creationflags=creation, env=env
                )
                assert proc.stdout is not None
                for line in proc.stdout:
                    ln = line.rstrip()
                    if ln:
                        self.after(0, lambda m_ln=ln: self._log(m_ln))
                rc = proc.wait()
                self.after(0, lambda: self._on_finish(rc == 0, out_path, rc, is_nvb=(m != "to_rozm")))
            except Exception as exc:
                self.after(0, lambda e=str(exc): self._on_finish(False, out_path, -1, e, is_nvb=(m != "to_rozm")))

        threading.Thread(target=worker, daemon=True).start()

    def _on_finish(self, ok: bool, out_path: str, rc: int, err: str = "", is_nvb: bool = True):
        self.is_running = False
        self.btn_run.config(state=tk.NORMAL, text="▶ Конвертировать")
        if ok:
            self._log(f"ГОТОВО! Сохранено: {out_path}")
            if is_nvb and self.on_converted:
                self.on_converted(out_path)
            msg = f"Голосовой банк создан и выбран:\n{out_path}" if is_nvb else f"Банк Розмовляльки создан:\n{out_path}"
            messagebox.showinfo("Конвертация завершена", msg)
        else:
            self._log(f"ОШИБКА (код {rc}): {err}")
            messagebox.showerror("Ошибка конвертации", f"Конвертация завершилась с ошибкой (код {rc}).\nПодробности в логе.")


if __name__ == "__main__":
    app = NikolaiStudioApp()
    app.mainloop()
