#!/usr/bin/env python3
"""Listening-comparison MP4s from the CoreP4X WAVs: Japanese text + STFT + moving playhead.

    uv run --no-project --with numpy --with scipy --with pillow python tools/make_compare_video.py

Writes docs/video/compare_all.mp4 (sentence by sentence, all models in turn), and with --clips
one MP4 per model and sentence. chibi / mame / kome use the same character (mio); sanoTTS-jp, nonkiTTS
and Koyori are shown with the one voice that was recorded for them. Loudness is matched (active RMS); nothing else in the audio is changed.
"""
import argparse
import subprocess
import wave
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont
from scipy.signal import resample_poly

SAMPLES, OUT = Path("docs/samples"), Path("docs/video")
W, H, FPS, SR = 1920, 1080, 60, 48000
LEAD, TAIL = 0.6, 0.7  # silence before / after each clip (s)
F_MAX, DB_MIN, DB_MAX = 11000, -90.0, -15.0
FONT = "/usr/share/fonts/opentype/noto/NotoSansCJK-{}.ttc"

MODELS = [  # key, name, voice, wav suffix, colour
    ("sano", "sanoTTS-jp@ayutaz", "つくよみちゃん", "sano_tsukuyomi", "#dc2626"),
    ("nonki", "nonkiTTS@kabayan", "female2", "nonki_female2", "#0891b2"),
    ("koyori", "Koyori-TTS-Nano@yossy79", "koyori", "koyori_koyori-q8", "#7c3aed"),
    ("chibi", "chibi-tts@nnn112358", "mio", "chibi_fast_eco_mio", "#2563eb"),
    ("mame", "mame-tts@shunmoridev", "mio", "mame_shunmori_mio-scalar", "#16a34a"),
    ("kome", "kome-tts@satoru-net", "mio", "kome_kome-q8", "#ea580c"),
]
SENTENCES = [("short_weather", "今日はとてもいい天気ですね。"), ("accent_hashi", "橋の端で、箸を拾った。")]

PX, PY, PW, PH = 150, 330, 1690, 560  # spectrogram panel


def font(size, weight="Bold"):
    return ImageFont.truetype(FONT.format(weight), size, index=0)  # index 0 = JP


def load(path):
    with wave.open(str(path)) as w:
        assert w.getnchannels() == 1 and w.getsampwidth() == 2
        return np.frombuffer(w.readframes(w.getnframes()), "<i2").astype(np.float64) / 32768, w.getframerate()


def active_rms(x, sr):
    n = int(sr * 0.02)
    p = np.array([np.mean(x[i : i + n] ** 2) for i in range(0, len(x) - n, n)])
    return np.sqrt(p[p > p.max() * 1e-3].mean())  # frames within 30 dB of the loudest


def inferno(v):
    pts = np.array([[0, 0, 4], [40, 11, 84], [101, 21, 110], [159, 42, 99], [212, 72, 66],
                    [245, 125, 21], [250, 193, 39], [252, 255, 164]], float)
    x = np.clip(v, 0, 1) * (len(pts) - 1)
    return np.stack([np.interp(x, range(len(pts)), pts[:, c]) for c in range(3)], -1).astype(np.uint8)


def spectrogram(x, sr, width):
    """Centred STFT (n_fft 1024, Hann) sampled once per pixel column, 0-11 kHz."""
    n = 1024
    pad = np.pad(x, n // 2)
    win = np.hanning(n)
    starts = np.minimum((np.arange(width) + 0.5) / width * len(x), len(x) - 1).astype(int)
    mag = np.abs(np.fft.rfft(np.stack([pad[s : s + n] for s in starts]) * win, axis=1)) * 2 / win.sum()
    db = 20 * np.log10(mag + 1e-9)
    f = np.linspace(F_MAX, 0, PH)
    freqs = np.fft.rfftfreq(n, 1 / sr)
    img = np.stack([np.interp(f, freqs, row) for row in db], 1)
    return Image.fromarray(inferno((img - DB_MIN) / (DB_MAX - DB_MIN)))


def base_frame(mi, si, x, sr, t_max):
    key, name, voice, _, col = MODELS[mi]
    im = Image.new("RGB", (W, H), "#ffffff")
    d = ImageDraw.Draw(im)
    d.rectangle([0, 0, W, 14], fill=col)
    d.text((PX, 48), name, font=font(58), fill=col)
    d.text((PX + PW, 64), f"声: {voice}", font=font(40), fill="#334155", anchor="ra")
    d.text((W // 2, 215), SENTENCES[si][1], font=font(84), fill="#0f172a", anchor="mm")
    d.rectangle([PX, PY, PX + PW, PY + PH], fill="#e2e8f0")
    dur = len(x) / sr
    w = round(PW * dur / t_max)
    im.paste(spectrogram(x, sr, w), (PX, PY))
    small = font(26, "Regular")
    for k in range(0, 11, 2):
        y = PY + PH * (1 - k * 1000 / F_MAX)
        d.line([PX - 8, y, PX, y], fill="#475569", width=2)
        d.text((PX - 14, y), f"{k}k" if k else "0 Hz", font=small, fill="#475569", anchor="rm")
    for i in range(int(t_max / 0.5) + 1):
        xx = PX + PW * i * 0.5 / t_max
        d.line([xx, PY + PH, xx, PY + PH + 8], fill="#475569", width=2)
        d.text((xx, PY + PH + 12), f"{i * 0.5:.1f}s", font=small, fill="#475569", anchor="ma")
    # model strip: which one is playing
    size = 25
    while max(d.textlength(m[1], font=font(size)) for m in MODELS) > (PW - 14 * (len(MODELS) - 1)) / len(MODELS) - 16:
        size -= 1
    gap, bw = 14, (PW - 14 * (len(MODELS) - 1)) / len(MODELS)
    for j, m in enumerate(MODELS):
        x0 = PX + j * (bw + gap)
        on = j == mi
        d.rounded_rectangle([x0, 970, x0 + bw, 1036], 14, fill=m[4] if on else "#f1f5f9")
        d.text((x0 + bw / 2, 1003), m[1], font=font(size), fill="#ffffff" if on else "#64748b", anchor="mm")
    return np.asarray(im), w


def render(clips, out):
    """clips: list of (frame, spec_width, audio48k). One continuous encode, so A/V stays aligned."""
    wav = out.with_suffix(".tmp.wav")
    # Every clip is a whole number of video frames long.
    counts = [int(np.ceil((LEAD + len(a) / SR + TAIL) * FPS)) for *_, a in clips]
    audio = []
    for (_, _, a), n in zip(clips, counts):
        seg = np.zeros(n * SR // FPS)
        s = round(LEAD * SR)
        seg[s : s + len(a)] = a
        audio.append(seg)
    with wave.open(str(wav), "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(SR)
        w.writeframes((np.clip(np.concatenate(audio), -1, 1) * 32767).astype("<i2").tobytes())
    p = subprocess.Popen(
        ["ffmpeg", "-y", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{W}x{H}", "-r", str(FPS),
         "-i", "-", "-i", str(wav), "-c:v", "libx264", "-preset", "medium", "-crf", "16", "-pix_fmt", "yuv420p",
         "-c:a", "aac", "-b:a", "256k", "-movflags", "+faststart", str(out)], stdin=subprocess.PIPE)
    for (frame, w, a), n in zip(clips, counts):
        dur = len(a) / SR
        for i in range(n):
            t = min(max(i / FPS - LEAD, 0), dur)
            f = frame.copy()
            x = min(PX + round(w * t / dur), PX + w - 1)
            f[PY - 14 : PY + PH + 1, x - 4 : x + 5] = 0            # dark edge keeps the line visible
            f[PY - 14 : PY + PH + 1, x - 2 : x + 3] = (0, 255, 255)  # playhead
            p.stdin.write(f.tobytes())
    p.stdin.close()
    if p.wait():
        raise SystemExit(f"ffmpeg failed: {out}")
    wav.unlink()
    print(f"{out}  {sum(counts) / FPS:.2f} s")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--clips", action="store_true", help="also write one MP4 per model and sentence")
    a = ap.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)
    data = {(mi, si): load(SAMPLES / f"{s[0]}_{m[3]}.wav") for si, s in enumerate(SENTENCES) for mi, m in enumerate(MODELS)}
    # Loudest common level that leaves every clip's peak at or below -1 dBFS.
    level = min(10 ** (-1 / 20) / np.abs(x).max() * active_rms(x, sr) for x, sr in data.values())
    t_max = max(len(x) / sr for x, sr in data.values())
    clips = {}
    for si in range(len(SENTENCES)):
        for mi, m in enumerate(MODELS):
            x, sr = data[mi, si]
            gain = level / active_rms(x, sr)
            x = x * gain
            print(f"{SENTENCES[si][0]:14} {m[1]:24} {len(x) / sr:.2f} s  gain {20 * np.log10(gain):+.1f} dB")
            frame, w = base_frame(mi, si, x, sr, t_max)
            g = np.gcd(SR, sr)
            clips[mi, si] = (frame, w, resample_poly(x, SR // g, sr // g))
    jobs = [(list(clips.values()), OUT / "compare_all.mp4")]
    if a.clips:
        jobs += [([c], OUT / f"{si + 1}_{SENTENCES[si][0]}_{mi + 1}_{MODELS[mi][0]}.mp4") for (mi, si), c in clips.items()]
    with ThreadPoolExecutor(3) as ex:  # each job is mostly ffmpeg, which is multi-threaded itself
        list(ex.map(lambda j: render(*j), jobs))


if __name__ == "__main__":
    main()
