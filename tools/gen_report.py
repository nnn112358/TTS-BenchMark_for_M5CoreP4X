#!/usr/bin/env python3
"""Write docs/REPORT.md and its SVG charts (docs/svg/) from the results in docs/.

    uv run --no-project python tools/gen_report.py

Reads bench_results.json, model_metrics.json and stft_analysis.json.
"""
import argparse
import json
from html import escape
from pathlib import Path

NAMES = {  # chart order
    "sano": "sanoTTS-jp@ayutaz",
    "nonki": "nonkiTTS@kabayan",
    "chibi": "chibi-tts@nnn112358",
    "corvelis": "chibi-tts-esp32@Corvelis",
    "koyori": "Koyori-TTS-Nano@yossy79",
    "koyori_kyoro": "Koyori-TTS-Nano@kyoro",
    "mame": "mame-tts-esp32@kyoro",
    "mame_shunmori": "mame-tts@shunmoridev",
    "kome": "kome-tts@satoru-net",
    "kome_kyoro": "kome-tts-esp32@kyoro",
}

# Program size (.text + .rodata) from the linker maps, KB
CODE_KB = {"sano": 144.3, "nonki": 118.9, "chibi": 398.0, "corvelis": 154.6, "koyori": 328.9, "koyori_kyoro": 328.9,
           "mame": 173.2, "mame_shunmori": 173.2, "kome": 56.3, "kome_kyoro": 135.3}

# .data + .bss, G2P included
STATIC_SRAM_B = {
    "sano": 3608 + 1032,  # + saanotts.c DRAM_ATTR iSTFT buffers (.dram1)
    "nonki": 11356 + 1032,  # + nonkitts.c DRAM_ATTR iSTFT buffers (.dram1)
    "chibi": 506,
    "corvelis": 56396,
    "koyori": 26444,
    "koyori_kyoro": 26444,
    "mame": 2150,
    "mame_shunmori": 2150,
    "kome": 8 + 1108,  # own 8 B + mame-yomi (G2P) in libmame_tts.a, which kome calls via mame_tts_reading()
    "kome_kyoro": 1370,
}

# Idle PSRAM as if each engine ran alone. bench_results.json holds the raw free-heap deltas of the
# shared firmware, where engines borrow each other's G2P and kome loads all three voice sizes.
#   dict / yomi: decompressed asset sizes in assets.bin
#   kome 30k + min: blob + fp32 + packed Q8 per size (three-size model = 1256 KB vs 1267 KB measured)
K1D1_DICT_B = 3006656
MAME_YOMI_B = 252762
KOME_30K_B = 33178 + 260332 + 67712
KOME_MIN_B = 17564 + 122012 + 28800
PSRAM_STANDALONE_ADJ_B = {
    "nonki": K1D1_DICT_B,
    "kome": MAME_YOMI_B - KOME_30K_B - KOME_MIN_B,
    "kome_kyoro": -(33178 + 17564),  # mame-yomi is already counted
}
# The setting that stands for each engine in the charts
MAIN_VARIANT = {
    "sano": "tsukuyomi",
    "nonki": "female2",
    "chibi": "fast_eco:mio",
    "corvelis": "distill",
    "koyori": "koyori-q8",
    "koyori_kyoro": "koyori-fixed",
    "mame": "mio",
    "mame_shunmori": "mio-scalar",
    "kome": "kome-q8",
    "kome_kyoro": "kome-kyoro",
}


DARK, LIGHT, INK, MUTED, GRID = "#2a78d6", "#9ec5f4", "#1f2328", "#59636e", "#e4e7eb"


def svg(w: int, h: int, title: str, body: list[str]) -> str:
    return "\n".join([
        f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}" role="img" '
        f'font-family="system-ui, \'Noto Sans JP\', \'Noto Sans CJK JP\', sans-serif">',
        f"<title>{escape(title)}</title>",
        f'<rect width="{w}" height="{h}" rx="8" fill="#ffffff"/>',
        *body, "</svg>", ""])


def text(x: float, y: float, s: str, size: int = 13, color: str = INK, anchor: str = "start", bold: bool = False) -> str:
    weight = ' font-weight="600"' if bold else ""
    return f'<text x="{x:.1f}" y="{y:.1f}" font-size="{size}" fill="{color}" text-anchor="{anchor}"{weight}>{escape(s)}</text>'


def bars(title: str, rows: list[tuple], legend: tuple[str, str] | None, ticks: list[float], unit: str) -> str:
    """Horizontal stacked bars. rows: (label, dark part, light part, value text).

    The last tick is the end of the axis; a longer bar is cut there with a visible break.
    """
    w, left, right, top, step = 890, 250, 150, 84 if legend else 60, 32
    span = w - left - right
    end = ticks[-1]
    bottom = top + step * len(rows)
    out = [text(20, 30, title, 16, bold=True)]
    if legend:
        x = 20
        for color, name in zip((DARK, LIGHT), legend):
            out += [f'<rect x="{x}" y="45" width="12" height="12" rx="3" fill="{color}"/>', text(x + 18, 56, name, 12, MUTED)]
            x += 18 + 13 * len(name) + 20
    for t in ticks:
        x = left + span * t / end
        out += [f'<line x1="{x:.1f}" y1="{top - 6}" x2="{x:.1f}" y2="{bottom}" stroke="{GRID}"/>',
                text(x, bottom + 18, f"{t:g}", 11, MUTED, "middle")]
    out.append(text(left + span + 24, bottom + 18, unit, 11, MUTED))
    for i, (label, a, b, value) in enumerate(rows):
        y = top + step * i
        cut = a + b > end
        xa = span * min(a, end) / end
        xb = span * min(a + b, end) / end
        out.append(text(left - 10, y + 15, label, 13, anchor="end"))
        if xa > 0:
            out.append(f'<rect x="{left}" y="{y}" width="{max(xa, 1.5):.1f}" height="20" rx="3" fill="{DARK}"/>')
        if xb - xa > 2:
            out.append(f'<rect x="{left + xa + 2:.1f}" y="{y}" width="{xb - xa - 2:.1f}" height="20" rx="3" fill="{LIGHT}"/>')
        if cut:
            for dx in (-26, -18):
                out.append(f'<line x1="{left + span + dx}" y1="{y + 23}" x2="{left + span + dx + 8}" y2="{y - 3}" stroke="#fff" stroke-width="3"/>')
        out.append(text(left + xb + 8, y + 15, value, 13, bold=True))
    return svg(w, bottom + 32, title, out)


def spectrograms(visuals: list[dict]) -> str:
    cols, cw, ch, iw, ih = 3, 320, 210, 256, 128
    title = "スペクトログラム「今日はとてもいい天気ですね。」"
    out = [text(20, 30, title, 16, bold=True)]
    for i, v in enumerate(visuals):
        x, y = 50 + cw * (i % cols), 72 + ch * (i // cols)
        out += [text(x, y - 10, v["label"], 11, bold=True),
                f'<image x="{x}" y="{y}" width="{iw}" height="{ih}" preserveAspectRatio="none" href="data:image/png;base64,{v["spec_png_b64"]}"/>',
                text(x - 6, y + 9, "11 k", 10, MUTED, "end"), text(x - 6, y + ih, "0 Hz", 10, MUTED, "end"),
                text(x, y + ih + 15, "0", 10, MUTED), text(x + iw, y + ih + 15, f"{v['duration_s']:.2f} s", 10, MUTED, "end")]
    return svg(50 + cw * cols, 62 + ch * -(-len(visuals) // cols), title, out)


def spectra(freqs: list[float], visuals: list[dict]) -> str:
    """Small multiples: one voice in blue over all the others in gray."""
    cols, cw, ch, iw, ih = 3, 320, 180, 256, 110
    title = "平均スペクトル（青: その TTS、灰: ほかの TTS）"
    lo, hi = -90.0, max(max(v["psd_db"]) for v in visuals)
    fmax = 11000.0

    def path(v, x, y):
        return "M" + "L".join(f"{x + iw * f / fmax:.1f} {y + ih * (hi - max(p, lo)) / (hi - lo):.1f}"
                              for f, p in zip(freqs, v["psd_db"]) if f <= fmax)
    out = [text(20, 30, title, 16, bold=True)]
    for i, v in enumerate(visuals):
        x, y = 50 + cw * (i % cols), 72 + ch * (i // cols)
        out += [text(x, y - 10, v["label"], 11, bold=True), f'<rect x="{x}" y="{y}" width="{iw}" height="{ih}" fill="none" stroke="{GRID}"/>']
        out += [f'<path d="{path(o, x, y)}" fill="none" stroke="#d5d9de" stroke-width="1"/>' for o in visuals if o is not v]
        out += [f'<path d="{path(v, x, y)}" fill="none" stroke="{DARK}" stroke-width="2" stroke-linejoin="round"/>',
                text(x - 6, y + 9, f"{hi:.0f} dB", 10, MUTED, "end"), text(x - 6, y + ih, f"{lo:.0f}", 10, MUTED, "end"),
                text(x, y + ih + 15, "0", 10, MUTED), text(x + iw, y + ih + 15, "11 kHz", 10, MUTED, "end")]
    return svg(50 + cw * cols, 62 + ch * -(-len(visuals) // cols), title, out)


def size(kb: float) -> str:
    return f"{kb / 1024:.2f} MB" if kb >= 1024 else f"{kb:.0f} KB" if kb >= 300 else f"{kb:.1f} KB"


def table(head: list[str], align: str, rows: list[list[str]]) -> str:
    rule = ["---:" if c == "r" else "---" for c in align]
    return "\n".join("| " + " | ".join(r) + " |" for r in [head, rule, *rows])


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--docs-dir", type=Path, default=Path("docs"))
    docs = p.parse_args().docs_dir
    load = lambda name: json.loads((docs / name).read_text(encoding="utf-8"))
    bench, models, stft = load("bench_results.json"), load("model_metrics.json"), load("stft_analysis.json")
    results, engines = bench["results"], bench["engines"]
    main_run = {e: next(r for r in results if (r["engine"], r["variant"]) == (e, MAIN_VARIANT[e])) for e in NAMES}

    mem = {}  # KB: idle and peak
    for e in NAMES:
        ram = (int(engines[e]["sram"]) + STATIC_SRAM_B[e]) / 1024
        ps = (int(engines[e]["psram"]) + PSRAM_STANDALONE_ADJ_B.get(e, 0)) / 1024
        mem[e] = (ram, ram + round(main_run[e]["max_work_sram"] / 1024, 1), ps, round(ps, 1) + round(main_run[e]["max_work_psram"] / 1024, 1))

    def rtf_row(e):
        r = main_run[e]
        g2p = r["sum_g2p_ms"] / 1000 / r["sum_audio_s"]
        return NAMES[e], r["agg_rtf"] - g2p, g2p, f"{r['agg_rtf']:.3f}"

    charts = {
        "rtf": bars("RTF（短いほど速い）", [rtf_row(e) for e in NAMES], ("音声の合成", "漢字の読み (G2P)"),
                    [0, 0.1, 0.2, 0.3, 0.4, 0.5], "RTF"),
        "ttfa": bars("最初の音が出るまでの時間（6 文の平均）",
                     [(NAMES[e], main_run[e]["avg_ttfa_ms"], 0, f"{main_run[e]['avg_ttfa_ms']:.1f} ms") for e in NAMES],
                     None, [0, 250, 500, 750, 1000, 1250], "ms"),
        "sram": bars("内部 SRAM", [(NAMES[e], mem[e][0], mem[e][1] - mem[e][0], f"{mem[e][1]:.1f} KB") for e in NAMES],
                     ("待機時", "合成中に増える分（右の数字はピーク）"), [0, 50, 100, 150, 200, 250, 300], "KB"),
        "psram": bars("PSRAM", [(NAMES[e], mem[e][2] / 1024, (mem[e][3] - mem[e][2]) / 1024, size(mem[e][3])) for e in NAMES],
                      ("待機時", "合成中に増える分（右の数字はピーク）"), [0, 5, 10, 15, 20, 25], "MB"),
        "flash": bars("Flash に置くモデルと辞書",
                      [(m["label"].replace("@satoru-net / @kyoro", ""), m["acoustic_flash_mb"], m["model_flash_mb"] - m["acoustic_flash_mb"],
                        f"{m['model_flash_mb']:.3f} MB") for m in models],
                      ("声を作るモデル", "漢字を読むデータ"), [0, 2, 4, 6, 8, 10], "MB"),
        "spectrograms": spectrograms(stft["primary_visuals"]),
        "spectra": spectra(stft["psd_freqs_hz"], stft["primary_visuals"]),
    }
    (docs / "svg").mkdir(exist_ok=True)
    for name, data in charts.items():
        (docs / "svg" / f"{name}.svg").write_text(data, encoding="utf-8")

    img = lambda name, alt: f"![{alt}](svg/{name}.svg)"
    speed = table(["構成", "話者", "音声長", "G2P", "合成", "合計", "最初の音まで", "RTF", "実時間比", "SRAM 増加", "PSRAM 増加"], "llrrrrrrrrr", [
        [r["label"], r["speaker"], f"{r['sum_audio_s']:.2f} s", f"{r['sum_g2p_ms']:.0f} ms", f"{r['sum_synth_ms']:.0f} ms",
         f"{r['sum_total_ms']:.0f} ms", f"{r['avg_ttfa_ms']:.1f} ms", f"{r['agg_rtf']:.3f}", f"{r['xrt']:.2f} 倍",
         f"{r['max_work_sram'] / 1024:.1f} KB", f"{r['max_work_psram'] / 1024:.0f} KB"] for r in results])
    memory = table(["TTS", "SRAM 待機時", "SRAM ピーク", "PSRAM 待機時", "PSRAM ピーク", "プログラム", "読み込み"], "lrrrrrr", [
        [NAMES[e], f"{mem[e][0]:.1f} KB", f"{mem[e][1]:.1f} KB", size(mem[e][2]), size(mem[e][3]), f"{CODE_KB[e]:.0f} KB",
         f"{float(engines[e]['load_ms']):.0f} ms"] for e in NAMES])
    model = table(["モデル", "音響パラメータ", "読みパラメータ", "読みの辞書", "音響 (展開後)", "読み (展開後)", "Flash 合計"], "lrrrrrr", [
        [m["label"], f"{m['acoustic_params']:,}", f"{m['g2p_params']:,}" if m["g2p_params"] else "-",
         f"{m['g2p_dict_entries']:,} 語" if m.get("g2p_dict_entries") else "-",
         f"{m['acoustic_mb']:.3f} MB", f"{m['g2p_mb']:.3f} MB", f"{m['model_flash_mb']:.3f} MB"] for m in models])
    settings = "、".join(f"{NAMES[e]} は `{MAIN_VARIANT[e]}`" for e in ("chibi", "corvelis", "koyori", "koyori_kyoro", "mame", "mame_shunmori", "kome", "kome_kyoro"))
    sentences = "\n".join(f"{i}. {s['text']}" for i, s in enumerate(bench["sentences"], 1))

    (docs / "REPORT.md").write_text(f"""# ベンチマークの結果

<!-- tools/gen_report.py が書き出したファイルです -->

M5Stack CoreP4X (ESP32-P4、400 MHz × 2 コア、PSRAM 32 MB) で、次の 6 文を音を鳴らさずに合成しました。

{sentences}

グラフには TTS ごとに 1 つの構成を載せています。{settings}です。

## 速さ

{img("rtf", "TTS ごとの RTF")}

RTF は処理時間 ÷ 音声の長さです。mame-tts@shunmoridev は SIMD なしの基準として測った値で、棒を途中で切っています。

{img("ttfa", "最初の音が出るまでの時間")}

<details>
<summary>全 {len(results)} 構成の値</summary>

{speed}

SRAM と PSRAM は、合成中に増えた分の最大値です。

</details>

## メモリ

{img("sram", "内部 SRAM の使用量")}

{img("psram", "PSRAM の使用量")}

{memory}

SRAM の待機時には、静的に確保する分も含めました。PSRAM は、ほかの TTS と共有した辞書や読みモデルを足し、1 つだけを載せたときの値に換算しています。kome-tts の 2 つは 59KB 版の値です。

## モデルの大きさ

{img("flash", "Flash に置くモデルと辞書の大きさ")}

{model}

## 音声

{img("spectrograms", "スペクトログラム")}

{img("spectra", "平均スペクトル")}

量子化や SIMD の前後で音がどれだけ変わるかは [STFT_REPORT.md](STFT_REPORT.md) にまとめています。
""", encoding="utf-8")
    print(f"Wrote {docs / 'REPORT.md'} and {len(charts)} charts in {docs / 'svg'}")


if __name__ == "__main__":
    main()
