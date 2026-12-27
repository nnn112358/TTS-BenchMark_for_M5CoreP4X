#!/usr/bin/env python3
"""Pack all TTS models & dictionaries for the main firmware.

Generates:
  - chibi_model.bin : chibi-tts + chibi-yomi (Q4_1 Hybrid 10.49 MB or Q4 8.95 MB)
  - assets.bin      : ETTS zlib9-packed bundle for sanoTTS-jp, nonkiTTS, kana-c-mini, mame-tts, kome-tts
"""
import argparse
import lzma
import struct
import subprocess
import sys
import zlib
from pathlib import Path

PACK_MAGIC = 0x53545445  # "ETTS"
PACK_VERSION = 1
ENTRY_FLAG_ZLIB = 1


def read_maybe_lzma(path: Path) -> bytes:
    raw = path.read_bytes()
    if raw.startswith(b"\xfd7zXZ\x00"):
        return lzma.decompress(raw)
    return raw


def build_asset_pack(entries: list[tuple[str, bytes]], out_path: Path, compress_level: int = 9) -> None:
    packed = []
    for name, raw in entries:
        comp = zlib.compress(raw, compress_level)
        crc = zlib.crc32(raw) & 0xFFFFFFFF
        packed.append((name, comp, len(raw), crc, ENTRY_FLAG_ZLIB))

    header_size = 16
    dir_size = len(packed) * 56
    offset = header_size + dir_size
    # Align first payload to 16 bytes
    offset = (offset + 15) & ~15

    dir_bytes = bytearray()
    payload = bytearray()
    cur = offset
    for name, comp, raw_len, crc, flags in packed:
        name_b = name.encode("ascii")
        assert len(name_b) < 32, f"name too long: {name}"
        name_padded = name_b + b"\x00" * (32 - len(name_b))
        dir_bytes += struct.pack("<32sIIIIII", name_padded, cur, len(comp), raw_len, crc, flags, 0)
        payload += comp
        cur += len(comp)
        pad = (16 - (cur & 15)) & 15
        payload += b"\x00" * pad
        cur += pad

    hdr = struct.pack("<IIII", PACK_MAGIC, PACK_VERSION, len(packed), 0)
    pre_pad = b"\x00" * (offset - (header_size + dir_size))
    out_bytes = hdr + bytes(dir_bytes) + pre_pad + bytes(payload)
    out_path.write_bytes(out_bytes)

    total_raw = sum(r for _, _, r, _, _ in packed)
    print(f"\nPacked {len(packed)} entries -> {out_path} ({len(out_bytes):,d} B / {len(out_bytes)/1048576:.2f} MiB, raw {total_raw/1048576:.2f} MiB)")
    for name, comp, raw_len, crc, _ in packed:
        print(f"  {name:14s}: {len(comp):9,d} B zlib -> {raw_len:9,d} B raw  (crc={crc:08x})")


def main() -> int:
    p = argparse.ArgumentParser()
    p.add_argument("--chibi-weights", type=Path, help="chibi-tts and chibi-yomi weights (required unless --skip-chibi)")
    p.add_argument("--chibi-convert", type=Path, help="tools/convert.py of Chibi-TTS_for_M5CoreP4X (required unless --skip-chibi)")
    p.add_argument("--chibi-quant", choices=("hybrid", "q4"), default="q4")
    p.add_argument("--chibi-out", type=Path, default=Path("chibi_model.bin"))
    p.add_argument("--skip-chibi", action="store_true")

    p.add_argument("--sano-model", type=Path, required=True, help="saanotts-jp-v4-int8.bin")
    p.add_argument("--sano-dict", type=Path, required=True, help="k1-dict-135000-4mb.bin or nonkiTTS dict.bin")
    p.add_argument("--nonki-model", type=Path, required=True, help="nonkiTTS model-female2.bin")
    p.add_argument("--kana-dict", type=Path, required=True, help="kana-44k.krd or kana-135k.krd")
    p.add_argument("--mame-dir", type=Path, required=True, help="dir with chibi-tts-looped-cnn.bin, mame-yomi.bin, english.bin")
    p.add_argument("--kome-dir", type=Path, required=True, help="kome-tts repo root")
    p.add_argument("--assets-out", type=Path, default=Path("assets.bin"))
    a = p.parse_args()
    if not a.skip_chibi and not (a.chibi_weights and a.chibi_convert):
        p.error("--chibi-weights and --chibi-convert are required unless --skip-chibi is given")

    if not a.skip_chibi:
        cmd = [
            sys.executable, str(a.chibi_convert),
            "--weights", str(a.chibi_weights),
            "--quant", a.chibi_quant,
            "--out", str(a.chibi_out),
        ]
        print("Running:", " ".join(cmd))
        subprocess.run(cmd, check=True)

    entries = [
        ("sano_model", a.sano_model.read_bytes()),
        ("sano_dict", a.sano_dict.read_bytes()),
        ("nonki_model", a.nonki_model.read_bytes()),
        ("kana_dict", a.kana_dict.read_bytes()),
        ("mame_voice", (a.mame_dir / "chibi-tts-looped-cnn.bin").read_bytes()),
        ("mame_yomi", (a.mame_dir / "mame-yomi.bin").read_bytes()),
        ("mame_en", (a.mame_dir / "english.bin").read_bytes()),
        ("kome_voice", read_maybe_lzma(a.kome_dir / "ios/App/Data/voice.lzma")),
        ("kome_30k", read_maybe_lzma(a.kome_dir / "voice/micro/voice-30kb.lzma")),
        ("kome_min", read_maybe_lzma(a.kome_dir / "voice/micro/voice-16kb.lzma")),
    ]
    build_asset_pack(entries, a.assets_out)

    max_assets = 0x460000
    sz = a.assets_out.stat().st_size
    if sz > max_assets:
        print(f"WARNING: {a.assets_out} ({sz:,d} B) exceeds assets partition ({max_assets:,d} B)!", file=sys.stderr)
        return 1
    print(f"Partition headroom: assets {max_assets - sz:,d} B free")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
