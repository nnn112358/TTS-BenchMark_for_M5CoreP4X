#!/usr/bin/env python3
"""STFT Spectral & Quantization-Fidelity Analyzer for CoreP4X 10-Repo TTS WAV samples.

Outputs (tools/gen_report.py draws the charts from stft_analysis.json):
  - docs/stft_analysis.json  (acoustic metrics, quantization fidelity, PSD curves, spectrogram PNG data URIs)
  - docs/STFT_REPORT.md      (Detailed Japanese STFT acoustic & quantization fidelity report)
"""
import argparse
import base64
import json
import math
import struct
import wave
import zlib
from pathlib import Path

import numpy as np

PRIMARY_CONFIGS = [
    ("sano", "tsukuyomi", "tsukuyomi", "sanoTTS-jp@ayutaz"),
    ("nonki", "female2", "female2", "nonkiTTS@kabayan"),
    ("chibi", "fast_eco_yamato", "yamato", "chibi-tts (Q4 FAST+ECO yamato)@nnn112358"),
    ("chibi", "fast_eco_mio", "mio", "chibi-tts (Q4 FAST+ECO mio)@nnn112358"),
    ("corvelis", "distill", "ailog", "chibi-tts-esp32 (Distill ailog)@Corvelis"),
    ("koyori", "koyori-q8", "koyori", "Koyori-TTS-Nano (PIE koyori)@yossy79"),
    ("koyori_kyoro", "koyori-fixed", "koyori", "Koyori-TTS-Nano (Fixed koyori)@kyoro"),
    ("mame", "yamato", "yamato", "mame-tts-esp32 (PIE yamato)@kyoro"),
    ("mame", "mio", "mio", "mame-tts-esp32 (PIE mio)@kyoro"),
    ("kome", "kome-q8", "kome", "kome-tts 59KB (Q8+PIE)@satoru-net"),
    ("kome_kyoro", "kome-kyoro", "kome", "kome-tts-esp32 59KB (PIE)@kyoro"),
    ("kome_kyoro", "kome-kyoro-min", "kome", "kome-tts-esp32 16KB (PIE)@kyoro"),
]

# (title, eng_q, var_q, eng_ref, var_ref)
QUANT_PAIRS = [
    ("sanoTTS-jp@ayutaz (PIE vs Scalar)", "sano", "tsukuyomi", "sano", "tsukuyomi-scalar"),
    ("nonkiTTS@kabayan (PIE vs Scalar)", "nonki", "female2", "nonki", "female2-scalar"),
    ("chibi-tts@nnn112358 yamato (FAST+SRAM vs NORMAL)", "chibi", "fast_yamato", "chibi", "normal_yamato"),
    ("chibi-tts@nnn112358 mio (FAST+SRAM vs NORMAL)", "chibi", "fast_mio", "chibi", "normal_mio"),
    ("chibi-tts-esp32@Corvelis (Distill vs Full)", "corvelis", "distill", "corvelis", "full"),
    ("chibi-tts-esp32@Corvelis (Fast vs Full)", "corvelis", "fast", "corvelis", "full"),
    ("Koyori-TTS-Nano@yossy79 (W8A8+PIE vs FPU)", "koyori", "koyori-q8", "koyori", "koyori"),
    ("Koyori-TTS-Nano@kyoro (Fixed INT vs yossy79 FPU)", "koyori_kyoro", "koyori-fixed", "koyori", "koyori"),
    ("mame-tts-esp32@kyoro PIE vs mame-tts@shunmoridev Scalar (yamato)", "mame", "yamato", "mame_shunmori", "yamato-scalar"),
    ("mame-tts-esp32@kyoro PIE vs mame-tts@shunmoridev Scalar (mio)", "mame", "mio", "mame_shunmori", "mio-scalar"),
    ("kome-tts@satoru-net 59KB (Q8+PIE vs FP32)", "kome", "kome-q8", "kome", "kome"),
    ("kome-tts@satoru-net 30KB (Q8+PIE vs FP32)", "kome", "kome-30k-q8", "kome", "kome-30k"),
    ("kome-tts@satoru-net 16KB (Q8+PIE vs FP32)", "kome", "kome-min-q8", "kome", "kome-min"),
    ("kome-tts-esp32@kyoro 59KB PIE vs kome-tts@satoru-net 59KB FP32", "kome_kyoro", "kome-kyoro", "kome", "kome"),
    ("kome-tts-esp32@kyoro 16KB PIE vs kome-tts@satoru-net 16KB FP32", "kome_kyoro", "kome-kyoro-min", "kome", "kome-min"),
]


def load_wav(path: Path):
    with wave.open(str(path), "rb") as wf:
        sr = wf.getframerate()
        n = wf.getnframes()
        raw = wf.readframes(n)
    x_i16 = np.frombuffer(raw, dtype=np.int16)
    x = x_i16.astype(np.float64) / 32768.0
    return x, x_i16, sr


def compute_stft(x: np.ndarray, n_fft: int = 1024, hop: int = 256):
    if len(x) < n_fft:
        x = np.pad(x, (0, n_fft - len(x)))
    win = np.hanning(n_fft)
    n_frames = 1 + (len(x) - n_fft) // hop
    frames = np.lib.stride_tricks.as_strided(
        x,
        shape=(n_frames, n_fft),
        strides=(x.strides[0] * hop, x.strides[0]),
    )
    spec = np.fft.rfft(frames * win[None, :], axis=1)
    mag = np.abs(spec) / (np.sum(win) * 0.5)
    return mag


def estimate_f0_autocorr(x: np.ndarray, sr: int, hop: int = 256, win_len: int = 1024):
    f0s = []
    min_lag = max(1, int(sr / 550.0))
    max_lag = min(win_len - 1, int(sr / 65.0))
    for start in range(0, max(1, len(x) - win_len), hop):
        seg = x[start : start + win_len]
        energy = float(np.mean(seg * seg))
        if energy < 1e-4:
            continue
        seg = seg - np.mean(seg)
        ac = np.correlate(seg, seg, mode="full")[win_len - 1 :]
        if ac[0] <= 1e-12:
            continue
        ac = ac / ac[0]
        sub = ac[min_lag : max_lag + 1]
        if len(sub) == 0:
            continue
        idx = int(np.argmax(sub))
        if sub[idx] >= 0.45:
            lag = min_lag + idx
            f0s.append(sr / lag)
    if not f0s:
        return 0.0, 0.0
    arr = np.array(f0s)
    return float(np.median(arr)), float(np.percentile(arr, 75) - np.percentile(arr, 25))


def inferno_rgb(val: np.ndarray) -> np.ndarray:
    stops = np.array([
        [0.00, 10, 12, 28],
        [0.25, 58, 18, 98],
        [0.50, 152, 38, 102],
        [0.75, 232, 108, 42],
        [1.00, 252, 244, 156],
    ], dtype=np.float64)
    v = np.clip(val, 0.0, 1.0)
    out = np.zeros(v.shape + (3,), dtype=np.uint8)
    for c in range(3):
        out[..., c] = np.interp(v, stops[:, 0], stops[:, c + 1]).astype(np.uint8)
    return out


def encode_png_rgb(rgb: np.ndarray) -> bytes:
    h, w, _ = rgb.shape
    raw = b"".join(b"\x00" + rgb[y].tobytes() for y in range(h))

    def chunk(tag: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b"")


def analyze_wav(path: Path):
    x, x_i16, sr = load_wav(path)
    dur = len(x) / sr
    rms = float(np.sqrt(np.mean(x * x))) if len(x) else 0.0
    rms_db = 20.0 * math.log10(max(rms, 1e-12))
    peak = float(np.max(np.abs(x))) if len(x) else 0.0
    peak_db = 20.0 * math.log10(max(peak, 1e-12))
    crest_db = peak_db - rms_db
    clipped = int(np.sum(np.abs(x_i16) >= 32767))
    zcr_hz = float(np.mean(np.abs(np.diff(np.signbit(x)))) * sr * 0.5) if len(x) > 1 else 0.0

    n_fft, hop = 1024, 256
    mag = compute_stft(x, n_fft=n_fft, hop=hop)
    pwr = mag * mag
    freqs = np.fft.rfftfreq(n_fft, 1.0 / sr)

    frame_e = np.sum(pwr, axis=1)
    thr = max(float(np.max(frame_e)) * 1e-3, 1e-10)
    active_mask = frame_e > thr
    active_ratio = float(np.mean(active_mask))
    act_mag = mag[active_mask] if np.any(active_mask) else mag
    act_pwr = pwr[active_mask] if np.any(active_mask) else pwr

    mag_sum = np.sum(act_mag, axis=1) + 1e-12
    centroid = float(np.mean(np.sum(act_mag * freqs[None, :], axis=1) / mag_sum))
    bw = float(np.mean(np.sqrt(np.sum(act_mag * ((freqs[None, :] - centroid) ** 2), axis=1) / mag_sum)))

    csum = np.cumsum(act_pwr, axis=1)
    tot = csum[:, -1:] + 1e-18
    r85_idx = np.argmax(csum >= 0.85 * tot, axis=1)
    r95_idx = np.argmax(csum >= 0.95 * tot, axis=1)
    rolloff85 = float(np.mean(freqs[r85_idx]))
    rolloff95 = float(np.mean(freqs[r95_idx]))

    geo = np.exp(np.mean(np.log(act_pwr + 1e-18), axis=1))
    arith = np.mean(act_pwr, axis=1) + 1e-18
    flatness_db = float(10.0 * np.mean(np.log10(geo / arith + 1e-18)))

    mean_psd = np.mean(act_pwr, axis=0)
    tot_psd = float(np.sum(mean_psd)) + 1e-18
    hf4_pct = 100.0 * float(np.sum(mean_psd[freqs >= 4000.0])) / tot_psd
    hf8_pct = 100.0 * float(np.sum(mean_psd[freqs >= 8000.0])) / tot_psd

    f0_med, f0_iqr = estimate_f0_autocorr(x, sr)

    return {
        "file": path.name,
        "sr": sr,
        "samples": len(x),
        "duration_s": round(dur, 3),
        "rms_db": round(rms_db, 2),
        "peak": round(peak, 4),
        "crest_db": round(crest_db, 2),
        "clipped": clipped,
        "active_ratio_pct": round(active_ratio * 100.0, 1),
        "zcr_hz": round(zcr_hz, 1),
        "centroid_hz": round(centroid, 1),
        "bandwidth_hz": round(bw, 1),
        "rolloff85_hz": round(rolloff85, 1),
        "rolloff95_hz": round(rolloff95, 1),
        "flatness_db": round(flatness_db, 2),
        "hf4_pct": round(hf4_pct, 2),
        "hf8_pct": round(hf8_pct, 2),
        "f0_median_hz": round(f0_med, 1),
        "f0_iqr_hz": round(f0_iqr, 1),
        "_freqs": freqs,
        "_psd_db": 10.0 * np.log10(mean_psd + 1e-14),
        "_mag_db": 20.0 * np.log10(mag + 1e-6),
    }


def compare_pair(path_q: Path, path_ref: Path):
    xq, _, srq = load_wav(path_q)
    xr, _, srr = load_wav(path_ref)
    n = min(len(xq), len(xr))
    len_diff = abs(len(xq) - len(xr))
    xq_c, xr_c = xq[:n], xr[:n]

    sig = float(np.sum(xr_c * xr_c))
    err = float(np.sum((xq_c - xr_c) ** 2))
    snr_db = 120.0 if err < 1e-18 else 10.0 * math.log10(max(sig, 1e-18) / err)

    mq = compute_stft(xq_c, 1024, 256)
    mr = compute_stft(xr_c, 1024, 256)
    freqs = np.fft.rfftfreq(1024, 1.0 / srq)
    fmask = freqs <= 8000.0

    e_ref = np.sum(mr * mr, axis=1)
    act = e_ref > max(float(np.max(e_ref)) * 3e-4, 1e-10)
    mq_a = mq[act][:, fmask] if np.any(act) else mq[:, fmask]
    mr_a = mr[act][:, fmask] if np.any(act) else mr[:, fmask]

    lq = 20.0 * np.log10(mq_a + 1e-4)
    lr = 20.0 * np.log10(mr_a + 1e-4)
    lsd_db = float(np.mean(np.sqrt(np.mean((lq - lr) ** 2, axis=1))))
    sc_pct = 100.0 * float(np.linalg.norm(mr_a - mq_a) / (np.linalg.norm(mr_a) + 1e-12))

    psd_q = 10.0 * np.log10(np.mean(mq_a * mq_a, axis=0) + 1e-10)
    psd_r = 10.0 * np.log10(np.mean(mr_a * mr_a, axis=0) + 1e-10)
    ltas_rmse_db = float(np.sqrt(np.mean((psd_q - psd_r) ** 2)))
    ltas_corr = float(np.corrcoef(psd_q, psd_r)[0, 1]) if np.std(psd_q) > 0 and np.std(psd_r) > 0 else 1.0

    f0_q, _ = estimate_f0_autocorr(xq, srq)
    f0_r, _ = estimate_f0_autocorr(xr, srr)

    return {
        "samples_q": len(xq),
        "samples_ref": len(xr),
        "len_diff": len_diff,
        "snr_db": round(snr_db, 2),
        "lsd_db": round(lsd_db, 3),
        "spectral_conv_pct": round(sc_pct, 2),
        "ltas_rmse_db": round(ltas_rmse_db, 3),
        "ltas_corr": round(ltas_corr, 4),
        "f0_diff_hz": round(abs(f0_q - f0_r), 1),
    }


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--samples-dir", type=Path, default=Path("docs/samples"))
    p.add_argument("--out-dir", type=Path, default=Path("docs"))
    a = p.parse_args()

    all_stats = {}
    for wpath in sorted(a.samples_dir.glob("*.wav")):
        all_stats[wpath.name] = analyze_wav(wpath)

    # Build HTML-ready spectrogram PNGs & downsampled PSD curves (0..11 kHz)
    f_grid = np.linspace(0.0, 11000.0, 140)
    primary_visuals = []
    for eng, var, spk, label in PRIMARY_CONFIGS:
        fname = f"short_weather_{eng}_{var}.wav"
        st = all_stats.get(fname)
        if not st:
            continue
        freqs = st["_freqs"]
        psd_sm = np.convolve(st["_psd_db"], np.ones(5) / 5.0, mode="same")
        psd_interp = [round(float(v), 2) for v in np.interp(f_grid, freqs, psd_sm)]

        # Spectrogram PNG (0..11 kHz, -90..-15 dB)
        mask = freqs <= 11000.0
        sub = st["_mag_db"][:, mask]
        img_norm = (sub.T[::-1, :] - (-90.0)) / ((-15.0) - (-90.0))
        rgb = inferno_rgb(img_norm)
        b64 = base64.b64encode(encode_png_rgb(rgb)).decode("ascii")

        primary_visuals.append({
            "engine": eng,
            "variant": var,
            "speaker": spk,
            "label": label,
            "file": fname,
            "sr": st["sr"],
            "duration_s": st["duration_s"],
            "f0_median_hz": st["f0_median_hz"],
            "rms_db": st["rms_db"],
            "centroid_hz": st["centroid_hz"],
            "rolloff95_hz": st["rolloff95_hz"],
            "psd_db": psd_interp,
            "spec_png_b64": b64,
        })

    pair_results = []
    for title, eng_q, vq, eng_r, vref in QUANT_PAIRS:
        rows = []
        for sid in ("short_weather", "accent_hashi"):
            pq = a.samples_dir / f"{sid}_{eng_q}_{vq}.wav"
            pr = a.samples_dir / f"{sid}_{eng_r}_{vref}.wav"
            if pq.exists() and pr.exists():
                r = compare_pair(pq, pr)
                r["sentence"] = sid
                rows.append(r)
        if rows:
            pair_results.append({
                "title": title,
                "engine": eng_q,
                "ref_engine": eng_r,
                "quant_variant": vq,
                "ref_variant": vref,
                "avg_snr_db": round(sum(r["snr_db"] for r in rows) / len(rows), 2),
                "avg_lsd_db": round(sum(r["lsd_db"] for r in rows) / len(rows), 3),
                "avg_sc_pct": round(sum(r["spectral_conv_pct"] for r in rows) / len(rows), 2),
                "avg_ltas_rmse_db": round(sum(r["ltas_rmse_db"] for r in rows) / len(rows), 3),
                "avg_ltas_corr": round(sum(r["ltas_corr"] for r in rows) / len(rows), 4),
                "avg_f0_diff_hz": round(sum(r["f0_diff_hz"] for r in rows) / len(rows), 1),
                "sentences": rows,
            })

    json_stats = {k: {kk: vv for kk, vv in v.items() if not kk.startswith("_")} for k, v in all_stats.items()}
    payload = {
        "psd_freqs_hz": [round(float(f), 1) for f in f_grid],
        "primary_visuals": primary_visuals,
        "samples": json_stats,
        "quant_fidelity": pair_results,
    }
    (a.out_dir / "stft_analysis.json").write_text(json.dumps(payload, ensure_ascii=False, indent=2), encoding="utf-8")

    # Generate STFT_REPORT.md (the charts are in REPORT.md)
    md = [
        "# CoreP4X 日本語 TTS 音声 STFT 解析レポート（10リポジトリ・話者別比較）",
        "",
        "M5Stack CoreP4X（ESP32-P4）上で推論生成した 16-bit PCM WAV 音声を有線 Ethernet LAN 経由で吸い出し、STFT（窓長 1024 / ホップ 256 / Hann 窓）によるスペクトル特性・基本周波数 F0・量子化/蒸留/PIE 忠実度を定量評価しました。",
        "",
        "スペクトログラムと平均スペクトルのグラフは [REPORT.md](REPORT.md#音声) にあります。",
        "",
        "## 1. エンジン・話者別 STFT スペクトル指標（例文: 「今日はとてもいい天気ですね。」）",
        "",
        "| エンジン (TTS名@作者名) | 話者 | SR | 長さ | RMS | Peak | Crest | Clip | 有声率 | F0 中央値 (IQR) | 重心 | Rolloff 85% / 95% | 平坦度 | >4kHz / >8kHz |",
        "|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|",
    ]
    for pv in primary_visuals:
        st = all_stats[pv["file"]]
        md.append(
            f"| **{pv['label']}** | `{pv['speaker']}` | {st['sr']} Hz | {st['duration_s']:.2f} s | {st['rms_db']:.1f} dB | "
            f"{st['peak']:.3f} | {st['crest_db']:.1f} dB | {st['clipped']} | {st['active_ratio_pct']:.1f}% | "
            f"{st['f0_median_hz']:.0f} Hz ({st['f0_iqr_hz']:.0f}) | {st['centroid_hz']:.0f} Hz | "
            f"{st['rolloff85_hz']:.0f} / {st['rolloff95_hz']:.0f} Hz | {st['flatness_db']:.1f} dB | "
            f"{st['hf4_pct']:.1f}% / {st['hf8_pct']:.2f}% |"
        )

    md += [
        "",
        "## 2. 量子化・蒸留・実装移植による STFT スペクトル忠実度（2例文平均）",
        "",
        "| 比較ペア | 波形 SNR | Frame LSD | LTAS RMSE | スペクトル相関 r | F0 差 | STFT SC | 評価 |",
        "|---|---:|---:|---:|---:|---:|---:|---|",
    ]
    for pr in pair_results:
        snr_s = "∞ (Bit-Exact)" if pr["avg_snr_db"] >= 119.0 else f"{pr['avg_snr_db']:.1f} dB"
        note = (
            "完全 bit 一致" if pr["avg_snr_db"] >= 119.0
            else "極めて高忠実（音色ほぼ同一）" if pr["avg_ltas_corr"] >= 0.995 and pr["avg_ltas_rmse_db"] < 1.5
            else "高忠実（実用上ほぼ無劣化）" if pr["avg_ltas_corr"] >= 0.985 and pr["avg_ltas_rmse_db"] < 2.5
            else "蒸留/高速モード（軽微な音色差）"
        )
        md.append(
            f"| {pr['title']} | {snr_s} | {pr['avg_lsd_db']:.2f} dB | {pr['avg_ltas_rmse_db']:.2f} dB | "
            f"{pr['avg_ltas_corr']:.4f} | {pr['avg_f0_diff_hz']:.1f} Hz | {pr['avg_sc_pct']:.1f}% | {note} |"
        )

    (a.out_dir / "STFT_REPORT.md").write_text("\n".join(md) + "\n", encoding="utf-8")
    print(f"Analyzed {len(all_stats)} WAVs -> {a.out_dir / 'stft_analysis.json'} & STFT_REPORT.md")


if __name__ == "__main__":
    main()
