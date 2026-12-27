#!/usr/bin/env python3
"""Command-line client for the main firmware over USB serial.

Usage:
  uv run --no-project --with pyserial python tools/serial_cmd.py info
  uv run --no-project --with pyserial python tools/serial_cmd.py speak chibi "今日はとてもいい天気ですね。" --variant fast_eco:yamato -o out.wav
  uv run --no-project --with pyserial python tools/serial_cmd.py compare "今日はとてもいい天気ですね。"
  uv run --no-project --with pyserial --with numpy python tools/serial_cmd.py benchmark --out-dir docs
"""
import argparse
import base64
import time
import wave as wave_mod
from pathlib import Path

import serial

from bench_common import (CONFIGS, FW_ENGINE, FW_ENGINES, SENTENCES, WAV_SENTENCES, add_logical_engines, make_row,
                          parse_kv, pcm_stats, print_row, save_results, summarize, wav_path)

class Device:
    def __init__(self, port: str, baud: int = 115200, timeout: float = 60.0):
        self.ser = serial.Serial(port, baud, timeout=0.5)
        self.timeout = timeout
        time.sleep(0.25)
        self.ser.reset_input_buffer()

    def close(self):
        self.ser.close()

    def send(self, cmd: str):
        time.sleep(0.02)
        self.ser.reset_input_buffer()
        self.ser.write((cmd + "\n").encode("utf-8"))
        self.ser.flush()

    def read_until(self, prefixes, timeout=None):
        deadline = time.time() + (timeout or self.timeout)
        buf = b""
        lines = []
        while time.time() < deadline:
            chunk = self.ser.read(4096)
            if chunk:
                buf += chunk
                while b"\n" in buf:
                    raw, buf = buf.split(b"\n", 1)
                    line = raw.decode("utf-8", errors="replace").strip()
                    if not line:
                        continue
                    lines.append(line)
                    for p in prefixes:
                        if line.startswith(p):
                            return line, lines
        raise TimeoutError(f"Timeout waiting for {prefixes}")

    def info(self):
        self.send("INFO")
        _, lines = self.read_until(["@INFO_END", "@ERR"], timeout=10.0)
        return [l for l in lines if l.startswith("@INFO") or l.startswith("@ENGINE")]

    def speak(self, engine: str, variant: str, text: str, play: bool = False, dump_wav: bool = False):
        self.send(f"SPEAK {engine} {variant} {int(play)} {int(dump_wav)} {text}")
        if not dump_wav:
            line, _ = self.read_until(["@TIME", "@ERR"], timeout=90.0)
            return None, 0, line

        deadline = time.time() + 180.0
        buf = b""
        b64_chunks = []
        expected_samples = 0
        sr = 24000
        in_wav = False
        while time.time() < deadline:
            chunk = self.ser.read(8192)
            if chunk:
                buf += chunk
                while b"\n" in buf:
                    raw, buf = buf.split(b"\n", 1)
                    line = raw.decode("utf-8", errors="replace").strip()
                    if line.startswith("@ERR"):
                        return None, 0, line
                    elif line.startswith("@WAV_BEGIN"):
                        parts = line.split()
                        expected_samples = int(parts[1])
                        sr = int(parts[2])
                        in_wav = True
                    elif line.startswith("@WAV_DATA") and in_wav:
                        b64_chunks.append(line[len("@WAV_DATA "):])
                    elif line.startswith("@WAV_END"):
                        in_wav = False
                    elif line.startswith("@TIME"):
                        pcm_bytes = b"".join(base64.b64decode(c) for c in b64_chunks)
                        if len(pcm_bytes) != expected_samples * 2:
                            raise RuntimeError(f"PCM size mismatch: {len(pcm_bytes)} vs {expected_samples*2}")
                        return pcm_bytes, sr, line
        raise TimeoutError("Timeout waiting for @WAV/@TIME")

    def compare(self, text: str, play: bool = False):
        self.send(f"COMPARE {int(play)} {text}")
        _, lines = self.read_until(["@COMPARE_DONE"], timeout=180.0)
        return [l for l in lines if l.startswith("@TIME") or l.startswith("@ERR")]


def save_wav_s16(path: Path, pcm_bytes: bytes, sr: int):
    path.parent.mkdir(parents=True, exist_ok=True)
    with wave_mod.open(str(path), "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(sr)
        wf.writeframes(pcm_bytes)


def run_benchmark(dev: Device, out_dir: Path, dump_samples: bool):
    wav_dir = out_dir / "samples"
    (wav_dir if dump_samples else out_dir).mkdir(parents=True, exist_ok=True)
    info, engines = {}, {}
    for line in dev.info():
        print(line)
        kv = parse_kv(line)
        if line.startswith("@INFO "):
            info = kv
        elif line.startswith("@ENGINE "):
            engines[kv["id"]] = kv
    add_logical_engines(engines)

    results = []
    for engine, variant, speaker, label in CONFIGS:
        if engine == "corvelis":  # Separate firmware, LAN only
            continue
        print(f"\n=== {label} ===")
        runs = []
        for idx, (sid, text) in enumerate(SENTENCES):
            want_wav = dump_samples and idx < WAV_SENTENCES
            pcm, sr, line = dev.speak(FW_ENGINE.get(engine, engine), variant, text, dump_wav=want_wav)
            if line.startswith("@ERR"):
                row = {"id": sid, "text": text, "ok": False, "error": line}
            else:
                row = make_row(sid, text, parse_kv(line))
                if pcm is not None:
                    path = wav_path(wav_dir, sid, engine, variant)
                    save_wav_s16(path, pcm, sr)
                    row |= {"wav_stats": pcm_stats(pcm), "wav_file": str(path.relative_to(out_dir))}
            runs.append(row)
            print_row(row)
        results.append(summarize(engine, variant, speaker, label, runs))
    save_results(out_dir, "USB serial", info, engines, results)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--port", default="/dev/ttyACM0")
    sub = p.add_subparsers(dest="cmd", required=True)
    sub.add_parser("info")

    sp = sub.add_parser("speak")
    sp.add_argument("engine", choices=FW_ENGINES)
    sp.add_argument("text")
    sp.add_argument("--variant", default="-")
    sp.add_argument("--play", action="store_true")
    sp.add_argument("-o", "--out", type=Path)

    cp = sub.add_parser("compare")
    cp.add_argument("text")
    cp.add_argument("--play", action="store_true")

    bp = sub.add_parser("benchmark")
    bp.add_argument("--out-dir", type=Path, default=Path("docs"))
    bp.add_argument("--no-wav", action="store_true")

    a = p.parse_args()
    dev = Device(a.port)
    try:
        if a.cmd == "info":
            for l in dev.info():
                print(l)
        elif a.cmd == "speak":
            pcm, sr, line = dev.speak(a.engine, a.variant, a.text, play=a.play, dump_wav=(a.out is not None))
            print(line)
            if a.out is not None and pcm is not None:
                save_wav_s16(a.out, pcm, sr)
                print(f"Saved {len(pcm)//2} samples ({sr} Hz) -> {a.out}")
        elif a.cmd == "compare":
            for l in dev.compare(a.text, play=a.play):
                print(l)
        elif a.cmd == "benchmark":
            run_benchmark(dev, a.out_dir, dump_samples=(not a.no_wav))
    finally:
        dev.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
