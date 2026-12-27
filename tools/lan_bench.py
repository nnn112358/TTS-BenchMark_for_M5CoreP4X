#!/usr/bin/env python3
"""Silent benchmark over the CoreP4X's Ethernet port, with lossless 16-bit WAVs.

Main firmware (the IP address is on the screen; without --ip it is read over USB serial):
  uv run --no-project --with numpy --with pyserial python tools/lan_bench.py --ip <CoreP4X-IP>
corvelis_bench firmware (chibi-tts-esp32@Corvelis):
  uv run --no-project --with numpy python tools/lan_bench.py --ip <CoreP4X-IP> --firmware corvelis
Only some engines:
  ... tools/lan_bench.py --ip <CoreP4X-IP> --only chibi kome_kyoro

New results are merged into docs/bench_results.json; configurations that were not run keep theirs.
"""
import argparse
import json
import time
import urllib.parse
import urllib.request
from pathlib import Path

from bench_common import (CONFIGS, ENGINES, FW_ENGINE, SENTENCES, WAV_SENTENCES, add_logical_engines, make_row,
                          parse_kv, pcm_stats, print_row, save_results, summarize, wav_path)


def http_get(url: str, timeout: float = 180.0):
    req = urllib.request.Request(url, headers={"Connection": "close"})
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        return resp.read(), resp.headers


def discover_ip(port: str, wait_s: float = 10.0) -> str:
    from serial_cmd import Device
    dev = Device(port)
    try:
        deadline = time.time() + wait_s
        while time.time() < deadline:
            for line in dev.info():
                ip = parse_kv(line).get("ip", "-") if line.startswith("@INFO ") else "-"
                if ip != "-":
                    return ip
            time.sleep(1.0)
    finally:
        dev.close()
    raise SystemExit("The CoreP4X has no IP address. Check the LAN cable, or use tools/serial_cmd.py benchmark.")


def wait_for_firmware(base: str, engine: str, timeout_s: float = 45.0) -> dict:
    deadline, last = time.time() + timeout_s, None
    while time.time() < deadline:
        try:
            info = json.loads(http_get(f"{base}/api/info", timeout=5.0)[0])
            if engine in info.get("engines", {}):
                return info
            last = f"engine '{engine}' not found; is this the right firmware?"
        except (OSError, ValueError) as e:
            last = e
        time.sleep(1.0)
    raise SystemExit(f"No answer from {base}: {last}")


def run_one(base: str, engine: str, variant: str, idx: int, wav_dir: Path | None) -> dict:
    sid, text = SENTENCES[idx]
    qs = urllib.parse.urlencode(
        {"engine": FW_ENGINE.get(engine, engine), "variant": variant, "text": text, "play": "0"})
    if wav_dir is None or idx >= WAV_SENTENCES:
        return make_row(sid, text, json.loads(http_get(f"{base}/api/bench?{qs}")[0]))
    t0 = time.time()
    wav, headers = http_get(f"{base}/api/wav?{qs}")
    ms = (time.time() - t0) * 1000.0
    row = make_row(sid, text, parse_kv("X " + headers["X-TTS-Stats"]))
    path = wav_path(wav_dir, sid, engine, variant)
    path.write_bytes(wav)
    row |= {"lan_wav_bytes": len(wav), "lan_roundtrip_ms": round(ms, 1),
            "wav_stats": pcm_stats(wav[44:]), "wav_file": str(path.relative_to(wav_dir.parent))}
    return row


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--ip")
    p.add_argument("--port", default="/dev/ttyACM0", help="USB serial port used to find the IP address")
    p.add_argument("--firmware", choices=("main", "corvelis"), default="main")
    p.add_argument("--only", nargs="+", choices=ENGINES, metavar="ENGINE", help=", ".join(ENGINES))
    p.add_argument("--out-dir", type=Path, default=Path("docs"))
    p.add_argument("--no-wav", action="store_true")
    a = p.parse_args()

    corvelis = a.firmware == "corvelis"
    configs = [c for c in CONFIGS if (c[0] == "corvelis") == corvelis and (not a.only or c[0] in a.only)]
    if not configs:
        p.error("--only names no engine of this firmware")
    base = f"http://{a.ip or discover_ip(a.port)}"
    info = wait_for_firmware(base, "corvelis" if corvelis else "chibi")
    print(f"{base}: free_int={info.get('free_int')} free_psram={info.get('free_psram')}")

    engines = {}
    for eid, em in info["engines"].items():
        engines[eid] = {"id": eid} | {k: str(em[k]) for k in ("loaded", "load_ms", "flash", "psram", "sram")}
        engines[eid]["variants"] = ",".join(em.get("variants", []))
    if corvelis:
        engines["corvelis"] |= {"free_int_idle": str(info.get("free_int", 0)),
                                "free_psram_idle": str(info.get("free_psram", 0)), "voice": str(info.get("voice", ""))}
    else:
        add_logical_engines(engines)

    wav_dir = None if a.no_wav else a.out_dir / "samples"
    (wav_dir or a.out_dir).mkdir(parents=True, exist_ok=True)
    results = []
    for engine, variant, speaker, label in configs:
        print(f"\n=== {label} ===")
        runs = []
        for idx in range(len(SENTENCES)):
            runs.append(run_one(base, engine, variant, idx, wav_dir))
            print_row(runs[-1])
        results.append(summarize(engine, variant, speaker, label, runs))

    # The results are published, so the address of the local network stays out of them
    fw_info = None if corvelis else {k: str(v) for k, v in info.items() if k != "engines"} | {"ip": "CoreP4X-IP"}
    save_results(a.out_dir, "CoreP4X Ethernet LAN (http://CoreP4X-IP/api/wav)", fw_info, engines, results)


if __name__ == "__main__":
    main()
