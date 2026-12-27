# TTS-BenchMark for M5CoreP4X

日本語 TTS 10 リポジトリを M5Stack CoreP4X (ESP32-P4) で動かし、速さとメモリの使用量を比べるベンチマークです。

![TTS ごとの RTF](docs/svg/rtf.svg)

## 結果

6 文を音を鳴らさずに合成したときの値です。RTF は処理時間 ÷ 音声の長さで、小さいほど速くなります。

| TTS | 設定 | RTF | 最初の音まで | 内部 SRAM (ピーク) | PSRAM (ピーク) | Flash |
|---|---|---:|---:|---:|---:|---:|
| [sanoTTS-jp@ayutaz](https://github.com/ayutaz/sanoTTS-jp) | 8 bit + PIE | 0.334 | 158 ms | **4.6 KB** | 3.81 MB | 1.83 MB |
| [nonkiTTS@kabayan](https://github.com/kabayan/nonkiTTS) | 8 bit + PIE | 0.442 | 318 ms | 60.7 KB | 4.88 MB | 2.30 MB |
| [chibi-tts@nnn112358](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X) | FAST+ECO、mio | 0.330 | 857 ms | 61.9 KB | 11.75 MB | 8.53 MB |
| [chibi-tts-esp32@Corvelis](https://github.com/Corvelis/chibi-tts-esp32) | 蒸留 | **0.083** | 257 ms | 282.6 KB | 20.14 MB | 9.57 MB |
| [Koyori-TTS-Nano@yossy79](https://github.com/yossy79/Koyori-TTS-Nano) | 8 bit + PIE | 0.267 | **30 ms** | 83.9 KB | 826 KB | 0.56 MB |
| [Koyori-TTS-Nano@kyoro](https://github.com/kyoro/Koyori-TTS-Nano) | 固定小数点 | 0.116 | 56 ms | 112.3 KB | 762 KB | 0.56 MB |
| [mame-tts-esp32@kyoro](https://github.com/kyoro/mame-tts-esp32) | PIE、mio | 0.340 | 137 ms | 103.8 KB | 874 KB | 0.47 MB |
| [mame-tts@shunmoridev](https://github.com/shunmoridev/mame-tts) | SIMD なし、mio | 2.188 | 1226 ms | 117.3 KB | 888 KB | 0.47 MB |
| [kome-tts@satoru-net](https://github.com/satoru-net/kome-tts) | 59KB、8 bit + PIE | 0.197 | 569 ms | 84.6 KB | 2.31 MB | **0.27 MB** |
| [kome-tts-esp32@kyoro](https://github.com/kyoro/kome-tts-esp32) | 59KB、PIE | 0.342 | 129 ms | 95.5 KB | **622 KB** | **0.27 MB** |

Flash はモデルと辞書の大きさで、プログラムは含みません。Corvelis 版は単体のファームウェアで、ほかは 1 つのファームウェアにまとめて測りました。そのために手を加えた TTS もあり、各リポジトリをそのまま動かした値とは異なります。

## 資料

- [docs/REPORT.md](docs/REPORT.md): 全 30 構成の結果とグラフ
- [docs/architecture](docs/architecture/README.md): 作りの違いの比較と、TTS ごとの図と処理の流れ
- [docs/STFT_REPORT.md](docs/STFT_REPORT.md): 量子化や SIMD の前後での音の違い

![6 つの TTS の作り](docs/image/corep4x_tts_architecture.png)

録音した WAV や聴き比べ動画は、音声の利用条件のためリポジトリに含めていません。WAV は、下の計測をすると `docs/samples/` にできます。

## ビルド

ESP-IDF v5.5 と [uv](https://docs.astral.sh/uv/) を使います。モデルは含まれていないので、各リポジトリから取得してまとめます。

```bash
# 1. モデルをまとめる (assets.bin と chibi_model.bin ができる)
uv run --no-project python tools/pack_assets.py --help

# 2. ビルドして書き込む
idf.py build
idf.py -p /dev/ttyACM0 flash
python -m esptool --chip esp32p4 -p /dev/ttyACM0 write_flash 0x2E0000 chibi_model.bin 0xBA0000 assets.bin
```

Corvelis 版は [corvelis_bench](corvelis_bench/README.md) を使います。

## 使い方

LAN ケーブルをつなぐと、画面に IP アドレスが出ます。

```bash
# 全構成を測り、docs/ の結果を更新する
uv run --no-project --with numpy python tools/lan_bench.py --ip <CoreP4X-IP>
uv run --no-project --with numpy python tools/stft_analyze.py
uv run --no-project python tools/gen_report.py

# 1 文だけ合成して WAV を受け取る
curl -G http://<CoreP4X-IP>/api/wav -o out.wav \
  -d engine=kome -d variant=kome-q8 --data-urlencode "text=今日はとてもいい天気ですね。"
```

API は `/api/info`、`/api/wav`、`/api/bench`、`/api/vol` の 4 つです。USB 接続だけで使うときは `tools/serial_cmd.py` を使います。

## 構成

| 場所 | 内容 |
|---|---|
| `main/` | ファームウェア本体。TTS ごとの処理は `main/engines/` |
| `components/` | 各 TTS のコード |
| `corvelis_bench/` | chibi-tts-esp32@Corvelis を測るファームウェア |
| `tools/` | モデルの準備、計測、レポート作成 |
| `docs/` | 結果と資料 |

## ライセンス

このリポジトリで書いたコードは [Apache-2.0](LICENSE) です。各 TTS のコード、モデル、辞書、生成音声にはそれぞれの条件があります。[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) を確認してください。
