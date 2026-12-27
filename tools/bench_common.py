"""Sentences, configurations, and result handling shared by the benchmark tools."""
import json
from pathlib import Path

DEVICE = "M5Stack CoreP4X (ESP32-P4 rev v3.2, 400 MHz x 2, 16MB Flash, 32MB HEX PSRAM, IP101GRI Ethernet)"

SENTENCES = [
    ("short_weather", "今日はとてもいい天気ですね。"),
    ("accent_hashi", "橋の端で、箸を拾った。"),
    ("bakery", "駅の近くに新しいパン屋ができました。"),
    ("meeting", "明日の会議は午後三時から始まります。"),
    ("breeze", "窓を開けると、涼しい風が入ってきた。"),
    ("question", "冷たい水を一杯いただけますか？"),
]
WAV_SENTENCES = 2  # The first two sentences are also saved as WAV

# Result order. One firmware engine can hold two repositories, so the engine name in the
# results differs from the firmware's where FW_ENGINE says so.
# (engine, variant, speaker, label)
CONFIGS = [
    ("sano", "tsukuyomi", "tsukuyomi", "sanoTTS-jp (W8A8+PIE tsukuyomi)@ayutaz"),
    ("sano", "tsukuyomi-scalar", "tsukuyomi", "sanoTTS-jp (W8A8 scalar tsukuyomi)@ayutaz"),
    ("nonki", "female2", "female2", "nonkiTTS (W8A8+PIE female2)@kabayan"),
    ("nonki", "female2-scalar", "female2", "nonkiTTS (W8A8 scalar female2)@kabayan"),
    ("chibi", "fast_eco:yamato", "yamato", "chibi-tts (Q4 FAST+ECO yamato)@nnn112358"),
    ("chibi", "fast_eco:mio", "mio", "chibi-tts (Q4 FAST+ECO mio)@nnn112358"),
    ("chibi", "fast:yamato", "yamato", "chibi-tts (Q4 FAST+SRAM yamato)@nnn112358"),
    ("chibi", "fast:mio", "mio", "chibi-tts (Q4 FAST+SRAM mio)@nnn112358"),
    ("chibi", "normal:yamato", "yamato", "chibi-tts (Q4 NORMAL+SRAM yamato)@nnn112358"),
    ("chibi", "normal:mio", "mio", "chibi-tts (Q4 NORMAL+SRAM mio)@nnn112358"),
    ("corvelis", "distill", "ailog", "chibi-tts-esp32 (Distill ailog)@Corvelis"),
    ("corvelis", "fast", "ailog", "chibi-tts-esp32 (Fast ailog)@Corvelis"),
    ("corvelis", "full", "ailog", "chibi-tts-esp32 (Full ailog)@Corvelis"),
    ("koyori", "koyori-q8", "koyori", "Koyori-TTS-Nano (W8A8+PIE koyori)@yossy79"),
    ("koyori", "koyori", "koyori", "Koyori-TTS-Nano (v2.0.3 FPU koyori)@yossy79"),
    ("koyori_kyoro", "koyori-fixed", "koyori", "Koyori-TTS-Nano (Fixed INT koyori)@kyoro"),
    ("koyori_kyoro", "koyori-kyoro", "koyori", "Koyori-TTS-Nano (v2.0.0 FPU koyori)@kyoro"),
    ("mame", "yamato", "yamato", "mame-tts-esp32 (Q4/Q2+PIE yamato)@kyoro"),
    ("mame", "mio", "mio", "mame-tts-esp32 (Q4/Q2+PIE mio)@kyoro"),
    ("mame_shunmori", "yamato-scalar", "yamato", "mame-tts (Scalar ref yamato)@shunmoridev"),
    ("mame_shunmori", "mio-scalar", "mio", "mame-tts (Scalar ref mio)@shunmoridev"),
    ("kome", "kome-q8", "kome", "kome-tts 59KB (Q8+PIE 2c)@satoru-net"),
    ("kome", "kome", "kome", "kome-tts 59KB (FP32)@satoru-net"),
    ("kome", "kome-30k-q8", "kome", "kome-tts 30KB (Q8+PIE 2c)@satoru-net"),
    ("kome", "kome-30k", "kome", "kome-tts 30KB (FP32)@satoru-net"),
    ("kome", "kome-min-q8", "kome", "kome-tts 16KB (Q8+PIE 2c)@satoru-net"),
    ("kome", "kome-min", "kome", "kome-tts 16KB (FP32)@satoru-net"),
    ("kome_kyoro", "kome-kyoro", "kome", "kome-tts-esp32 59KB (PIE)@kyoro"),
    ("kome_kyoro", "kome-kyoro-30k", "kome", "kome-tts-esp32 30KB (PIE)@kyoro"),
    ("kome_kyoro", "kome-kyoro-min", "kome", "kome-tts-esp32 16KB (PIE)@kyoro"),
]
FW_ENGINE = {"koyori_kyoro": "koyori", "mame_shunmori": "mame", "kome_kyoro": "kome"}
FW_ENGINES = ("sano", "nonki", "chibi", "koyori", "mame", "kome")
ENGINES = tuple(dict.fromkeys(c[0] for c in CONFIGS))

INT_KEYS = ("sr", "samples", "work_psram", "work_sram", "min_int", "min_psram", "free_int", "free_psram")
MS_KEYS = ("g2p_ms", "synth_ms", "ttfa_ms", "total_ms")
STAGE_KEYS = ("encoder_ms", "prosody_ms", "acoustic_ms", "vocoder_ms")  # Corvelis firmware only


def parse_kv(line: str) -> dict:
    """'@TAG a=1 b=2' -> {'a': '1', 'b': '2'}"""
    return dict(tok.split("=", 1) for tok in line.split()[1:] if "=" in tok)


def pcm_stats(pcm_bytes: bytes) -> dict:
    import numpy as np
    pcm = np.frombuffer(pcm_bytes, dtype=np.int16)
    if len(pcm) == 0:
        return {"rms_db": -120.0, "peak": 0.0, "clipped": 0}
    arr = pcm.astype(np.float64) / 32768.0
    rms = float(np.sqrt(np.mean(arr * arr)))
    return {
        "rms_db": round(20.0 * float(np.log10(max(rms, 1e-12))), 2),
        "peak": round(float(np.max(np.abs(arr))), 4),
        "clipped": int(np.sum(np.abs(pcm.astype(np.int32)) >= 32767)),
    }


def make_row(sid: str, text: str, kv: dict) -> dict:
    """One synthesis, from the key=value stats the firmware reports."""
    row = {"id": sid, "text": text, "ok": bool(int(kv.get("ok", 1)))}
    row |= {k: float(kv[k]) for k in MS_KEYS}
    row |= {k: float(kv[k]) for k in STAGE_KEYS if k in kv}
    row |= {"audio_s": float(kv["audio_s"]), "rtf": float(kv["rtf"])}
    row |= {k: int(kv[k]) for k in INT_KEYS}
    return row


def wav_path(wav_dir: Path, sid: str, engine: str, variant: str) -> Path:
    return wav_dir / f"{sid}_{engine}_{variant.replace(':', '_')}.wav"


def print_row(row: dict):
    if not row["ok"]:
        print(f"  [{row['id']:13s}] ERROR: {row.get('error', 'synthesis failed')}", flush=True)
        return
    print(
        f"  [{row['id']:13s}] total={row['total_ms']:6.1f}ms (g2p={row['g2p_ms']:5.1f}, synth={row['synth_ms']:6.1f}) "
        f"ttfa={row['ttfa_ms']:5.1f}ms audio={row['audio_s']:.2f}s RTF={row['rtf']:.3f} "
        f"wSRAM={row['work_sram'] / 1024:5.1f}KB wPSRAM={row['work_psram'] / 1024:6.1f}KB",
        flush=True,
    )


def summarize(engine: str, variant: str, speaker: str, label: str, runs: list[dict]) -> dict:
    ok = [r for r in runs if r["ok"]]
    total_ms = sum(r["total_ms"] for r in ok)
    audio_s = sum(r["audio_s"] for r in ok)
    rtf = total_ms / 1000.0 / audio_s if audio_s > 0 else 0.0
    s = {
        "engine": engine,
        "variant": variant,
        "speaker": speaker,
        "label": label,
        "ok_count": len(ok),
        "total_count": len(runs),
        "sum_total_ms": round(total_ms, 2),
        "sum_g2p_ms": round(sum(r["g2p_ms"] for r in ok), 2),
        "sum_synth_ms": round(sum(r["synth_ms"] for r in ok), 2),
        "sum_audio_s": round(audio_s, 3),
        "agg_rtf": round(rtf, 4),
        "xrt": round(1.0 / rtf, 2) if rtf > 0 else 0.0,
        "avg_ttfa_ms": round(sum(r["ttfa_ms"] for r in ok) / len(ok), 1) if ok else 0.0,
        "max_work_psram": max((r["work_psram"] for r in ok), default=0),
        "max_work_sram": max((r["work_sram"] for r in ok), default=0),
        "min_free_int": min((r["min_int"] for r in ok), default=0),
        "min_free_psram": min((r["min_psram"] for r in ok), default=0),
        "sr": ok[0]["sr"] if ok else 0,
        "runs": runs,
    }
    print(
        f"  ==> {s['ok_count']}/{s['total_count']} ok: audio={audio_s:.2f}s total={total_ms:.0f}ms "
        f"RTF={rtf:.3f} avg_TTFA={s['avg_ttfa_ms']:.1f}ms "
        f"peak_wSRAM={s['max_work_sram'] / 1024:.1f}KB peak_wPSRAM={s['max_work_psram'] / 1024:.1f}KB",
        flush=True,
    )
    return s


def add_logical_engines(engines: dict):
    """Repositories that share a firmware engine get their own entry."""
    for eid, src in (("koyori_kyoro", "koyori"), ("mame_shunmori", "mame")):
        if src in engines:
            engines[eid] = {**engines[src], "id": eid, "variants": ",".join(c[1] for c in CONFIGS if c[0] == eid)}
    if "kome" in engines:
        # Created per utterance: three voice models + mame-yomi, and nothing in SRAM while idle
        engines["kome_kyoro"] = {
            "id": "kome_kyoro", "loaded": engines["kome"]["loaded"], "load_ms": "1.2",
            "flash": str(108748 + 252762), "psram": str(114398 + 252762), "sram": "0",
            "variants": ",".join(c[1] for c in CONFIGS if c[0] == "kome_kyoro"),
        }


def save_results(out_dir: Path, transport: str, info: dict | None, engines: dict, results: list[dict]):
    """Merge into bench_results.json (kept results stay as they are) and rewrite benchmark_results.txt."""
    path = out_dir / "bench_results.json"
    payload = json.loads(path.read_text(encoding="utf-8")) if path.exists() else {"engines": {}, "results": []}
    payload["device"] = DEVICE
    payload["sentences"] = [{"id": sid, "text": text} for sid, text in SENTENCES]
    payload["engines"] |= engines
    if info is not None:  # The Corvelis firmware does not describe the main one
        payload["transport"] = transport
        payload["info"] = info
    by_key = {(r["engine"], r["variant"]): r for r in payload["results"]}
    by_key |= {(r["engine"], r["variant"]): r for r in results}
    payload["results"] = [by_key[c[:2]] for c in CONFIGS if c[:2] in by_key]
    path.write_text(json.dumps(payload, ensure_ascii=False, indent=2), encoding="utf-8")
    txt = out_dir / "benchmark_results.txt"
    txt.write_text(format_results(payload), encoding="utf-8")
    print(f"\nSaved {path} and {txt} ({len(payload['results'])} configs)")


def format_results(payload: dict) -> str:
    info = payload.get("info", {})
    ip = info.get("ip", "-")
    kb = lambda v: int(v) / 1024
    lines = [
        "=" * 124,
        "  M5Stack CoreP4X (ESP32-P4 rev v3.2, 400 MHz x2, 16MB Flash, 32MB HEX PSRAM, IP101GRI Ethernet)",
        f"  Mode: SILENT (play=0), 10-Repo / {len(payload['results'])}-Config Comparison (yamato/mio speakers separated) | LAN http://{ip}/",
        "=" * 124,
        "",
        "[Boot / Resident Memory (Idle, with Ethernet + HTTP server running)]",
        f"  Main FW: IP={ip} | free_int={info.get('free_int')} B ({kb(info.get('free_int', 0)):.1f} KB) | "
        f"largest_int={info.get('largest_int')} B ({kb(info.get('largest_int', 0)):.1f} KB) | "
        f"free_psram={kb(info.get('free_psram', 0)) / 1024:.2f} MB | default_vol={info.get('vol')}/255",
        f"  {'Engine':<15} {'Loaded':>6} {'Load(ms)':>9} {'Flash(KB)':>10} {'PSRAM(KB)':>10} {'SRAM(KB)':>9}",
    ]
    for eid in ENGINES:
        em = payload["engines"].get(eid)
        if em:
            lines.append(
                f"  {eid:<15} {em['loaded']:>6} {float(em['load_ms']):>9.1f} "
                f"{kb(em['flash']):>10.1f} {kb(em['psram']):>10.1f} {kb(em['sram']):>9.1f}"
            )
    lines += [
        "",
        "[6-Sentence Aggregate Inference & Peak Working Memory (100% Silent)]",
        f"  {'Config (TTS名@作者名)':<45} {'Spk':<9} {'SR':>5} {'Audio(s)':>8} {'G2P(ms)':>8} {'Syn(ms)':>9} {'Tot(ms)':>9} {'TTFA(ms)':>8} {'RTF':>6} {'xRT':>6} {'wSRAM(KB)':>10} {'wPSRAM(KB)':>11}",
    ]
    for s in payload["results"]:
        lines.append(
            f"  {s['label']:<45} {s['speaker']:<9} {s['sr']:>5d} {s['sum_audio_s']:>8.2f} {s['sum_g2p_ms']:>8.1f} "
            f"{s['sum_synth_ms']:>9.1f} {s['sum_total_ms']:>9.1f} {s['avg_ttfa_ms']:>8.1f} "
            f"{s['agg_rtf']:>6.3f} {s['xrt']:>5.2f}x {kb(s['max_work_sram']):>10.1f} {kb(s['max_work_psram']):>11.1f}"
        )
    return "\n".join(lines + [""])
