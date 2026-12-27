# ベンチマークの結果

<!-- tools/gen_report.py が書き出したファイルです -->

M5Stack CoreP4X (ESP32-P4、400 MHz × 2 コア、PSRAM 32 MB) で、次の 6 文を音を鳴らさずに合成しました。

1. 今日はとてもいい天気ですね。
2. 橋の端で、箸を拾った。
3. 駅の近くに新しいパン屋ができました。
4. 明日の会議は午後三時から始まります。
5. 窓を開けると、涼しい風が入ってきた。
6. 冷たい水を一杯いただけますか？

グラフには TTS ごとに 1 つの構成を載せています。chibi-tts@nnn112358 は `fast_eco:mio`、chibi-tts-esp32@Corvelis は `distill`、Koyori-TTS-Nano@yossy79 は `koyori-q8`、Koyori-TTS-Nano@kyoro は `koyori-fixed`、mame-tts-esp32@kyoro は `mio`、mame-tts@shunmoridev は `mio-scalar`、kome-tts@satoru-net は `kome-q8`、kome-tts-esp32@kyoro は `kome-kyoro`です。

## 速さ

![TTS ごとの RTF](svg/rtf.svg)

RTF は処理時間 ÷ 音声の長さです。mame-tts@shunmoridev は SIMD なしの基準として測った値で、棒を途中で切っています。

![最初の音が出るまでの時間](svg/ttfa.svg)

<details>
<summary>全 30 構成の値</summary>

| 構成 | 話者 | 音声長 | G2P | 合成 | 合計 | 最初の音まで | RTF | 実時間比 | SRAM 増加 | PSRAM 増加 |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| sanoTTS-jp (W8A8+PIE tsukuyomi)@ayutaz | tsukuyomi | 12.69 s | 88 ms | 4146 ms | 4234 ms | 158.1 ms | 0.334 | 3.00 倍 | 0.1 KB | 325 KB |
| sanoTTS-jp (W8A8 scalar tsukuyomi)@ayutaz | tsukuyomi | 12.69 s | 88 ms | 17548 ms | 17636 ms | 685.2 ms | 1.390 | 0.72 倍 | 0.4 KB | 325 KB |
| nonkiTTS (W8A8+PIE female2)@kabayan | female2 | 20.49 s | 99 ms | 8959 ms | 9059 ms | 317.5 ms | 0.442 | 2.26 倍 | 48.6 KB | 837 KB |
| nonkiTTS (W8A8 scalar female2)@kabayan | female2 | 20.49 s | 99 ms | 41972 ms | 42072 ms | 1295.5 ms | 2.053 | 0.49 倍 | 48.3 KB | 837 KB |
| chibi-tts (Q4 FAST+ECO yamato)@nnn112358 | yamato | 15.38 s | 978 ms | 4275 ms | 5256 ms | 808.6 ms | 0.342 | 2.93 倍 | 3.4 KB | 1312 KB |
| chibi-tts (Q4 FAST+ECO mio)@nnn112358 | mio | 16.99 s | 983 ms | 4613 ms | 5599 ms | 857.1 ms | 0.330 | 3.03 倍 | 2.7 KB | 1350 KB |
| chibi-tts (Q4 FAST+SRAM yamato)@nnn112358 | yamato | 15.38 s | 975 ms | 4260 ms | 5261 ms | 805.5 ms | 0.342 | 2.92 倍 | 125.3 KB | 1253 KB |
| chibi-tts (Q4 FAST+SRAM mio)@nnn112358 | mio | 16.99 s | 978 ms | 4609 ms | 5613 ms | 855.6 ms | 0.330 | 3.03 倍 | 117.3 KB | 1299 KB |
| chibi-tts (Q4 NORMAL+SRAM yamato)@nnn112358 | yamato | 15.38 s | 1076 ms | 8337 ms | 9440 ms | 1425.8 ms | 0.614 | 1.63 倍 | 125.3 KB | 1568 KB |
| chibi-tts (Q4 NORMAL+SRAM mio)@nnn112358 | mio | 16.99 s | 1080 ms | 9073 ms | 10180 ms | 1549.2 ms | 0.599 | 1.67 倍 | 117.6 KB | 1618 KB |
| chibi-tts-esp32 (Distill ailog)@Corvelis | ailog | 18.60 s | 538 ms | 1003 ms | 1541 ms | 256.9 ms | 0.083 | 12.07 倍 | 0.0 KB | 0 KB |
| chibi-tts-esp32 (Fast ailog)@Corvelis | ailog | 18.60 s | 967 ms | 3749 ms | 4716 ms | 785.9 ms | 0.254 | 3.94 倍 | 0.2 KB | 0 KB |
| chibi-tts-esp32 (Full ailog)@Corvelis | ailog | 18.60 s | 967 ms | 6434 ms | 7400 ms | 1233.3 ms | 0.398 | 2.51 倍 | 0.4 KB | 0 KB |
| Koyori-TTS-Nano (W8A8+PIE koyori)@yossy79 | koyori | 16.83 s | 86 ms | 4407 ms | 4494 ms | 29.9 ms | 0.267 | 3.75 倍 | 58.1 KB | 192 KB |
| Koyori-TTS-Nano (v2.0.3 FPU koyori)@yossy79 | koyori | 16.85 s | 86 ms | 4868 ms | 4954 ms | 56.9 ms | 0.294 | 3.40 倍 | 58.1 KB | 192 KB |
| Koyori-TTS-Nano (Fixed INT koyori)@kyoro | koyori | 16.85 s | 86 ms | 1860 ms | 1946 ms | 55.6 ms | 0.116 | 8.66 倍 | 86.5 KB | 128 KB |
| Koyori-TTS-Nano (v2.0.0 FPU koyori)@kyoro | koyori | 16.85 s | 86 ms | 4842 ms | 4928 ms | 56.8 ms | 0.292 | 3.42 倍 | 82.1 KB | 128 KB |
| mame-tts-esp32 (Q4/Q2+PIE yamato)@kyoro | yamato | 14.82 s | 291 ms | 4870 ms | 5271 ms | 138.8 ms | 0.356 | 2.81 倍 | 124.3 KB | 312 KB |
| mame-tts-esp32 (Q4/Q2+PIE mio)@kyoro | mio | 16.89 s | 290 ms | 5335 ms | 5738 ms | 136.5 ms | 0.340 | 2.94 倍 | 101.7 KB | 311 KB |
| mame-tts (Scalar ref yamato)@shunmoridev | yamato | 14.82 s | 1914 ms | 31260 ms | 33290 ms | 1229.1 ms | 2.247 | 0.45 倍 | 124.3 KB | 311 KB |
| mame-tts (Scalar ref mio)@shunmoridev | mio | 16.89 s | 1912 ms | 34934 ms | 36964 ms | 1226.2 ms | 2.188 | 0.46 倍 | 115.2 KB | 325 KB |
| kome-tts 59KB (Q8+PIE 2c)@satoru-net | kome | 17.33 s | 298 ms | 3095 ms | 3413 ms | 568.8 ms | 0.197 | 5.08 倍 | 79.0 KB | 1372 KB |
| kome-tts 59KB (FP32)@satoru-net | kome | 17.33 s | 297 ms | 13509 ms | 13827 ms | 2304.5 ms | 0.798 | 1.25 倍 | 79.0 KB | 1372 KB |
| kome-tts 30KB (Q8+PIE 2c)@satoru-net | kome | 17.66 s | 297 ms | 2687 ms | 3005 ms | 500.8 ms | 0.170 | 5.88 倍 | 79.0 KB | 1383 KB |
| kome-tts 30KB (FP32)@satoru-net | kome | 17.67 s | 297 ms | 7068 ms | 7386 ms | 1231.0 ms | 0.418 | 2.39 倍 | 79.0 KB | 1383 KB |
| kome-tts 16KB (Q8+PIE 2c)@satoru-net | kome | 18.09 s | 297 ms | 2470 ms | 2788 ms | 464.7 ms | 0.154 | 6.49 倍 | 79.0 KB | 1397 KB |
| kome-tts 16KB (FP32)@satoru-net | kome | 18.07 s | 298 ms | 4444 ms | 4763 ms | 793.8 ms | 0.264 | 3.79 倍 | 79.0 KB | 1397 KB |
| kome-tts-esp32 59KB (PIE)@kyoro | kome | 16.81 s | 291 ms | 5422 ms | 5748 ms | 129.3 ms | 0.342 | 2.92 倍 | 94.2 KB | 313 KB |
| kome-tts-esp32 30KB (PIE)@kyoro | kome | 17.14 s | 291 ms | 4511 ms | 4830 ms | 101.0 ms | 0.282 | 3.55 倍 | 100.9 KB | 207 KB |
| kome-tts-esp32 16KB (PIE)@kyoro | kome | 17.57 s | 291 ms | 4032 ms | 4346 ms | 82.6 ms | 0.247 | 4.04 倍 | 96.4 KB | 257 KB |

SRAM と PSRAM は、合成中に増えた分の最大値です。

</details>

## メモリ

![内部 SRAM の使用量](svg/sram.svg)

![PSRAM の使用量](svg/psram.svg)

| TTS | SRAM 待機時 | SRAM ピーク | PSRAM 待機時 | PSRAM ピーク | プログラム | 読み込み |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| sanoTTS-jp@ayutaz | 4.5 KB | 4.6 KB | 3.49 MB | 3.81 MB | 144 KB | 846 ms |
| nonkiTTS@kabayan | 12.1 KB | 60.7 KB | 4.06 MB | 4.88 MB | 119 KB | 339 ms |
| chibi-tts@nnn112358 | 59.2 KB | 61.9 KB | 10.43 MB | 11.75 MB | 398 KB | 2913 ms |
| chibi-tts-esp32@Corvelis | 282.6 KB | 282.6 KB | 20.14 MB | 20.14 MB | 155 KB | 3938 ms |
| Koyori-TTS-Nano@yossy79 | 25.8 KB | 83.9 KB | 634 KB | 826 KB | 329 KB | 171 ms |
| Koyori-TTS-Nano@kyoro | 25.8 KB | 112.3 KB | 634 KB | 762 KB | 329 KB | 171 ms |
| mame-tts-esp32@kyoro | 2.1 KB | 103.8 KB | 563 KB | 874 KB | 173 KB | 287 ms |
| mame-tts@shunmoridev | 2.1 KB | 117.3 KB | 563 KB | 888 KB | 173 KB | 287 ms |
| kome-tts@satoru-net | 5.6 KB | 84.6 KB | 996 KB | 2.31 MB | 56 KB | 251 ms |
| kome-tts-esp32@kyoro | 1.3 KB | 95.5 KB | 309 KB | 622 KB | 135 KB | 1 ms |

SRAM の待機時には、静的に確保する分も含めました。PSRAM は、ほかの TTS と共有した辞書や読みモデルを足し、1 つだけを載せたときの値に換算しています。kome-tts の 2 つは 59KB 版の値です。

## モデルの大きさ

![Flash に置くモデルと辞書の大きさ](svg/flash.svg)

| モデル | 音響パラメータ | 読みパラメータ | 読みの辞書 | 音響 (展開後) | 読み (展開後) | Flash 合計 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| sanoTTS-jp@ayutaz | 559,008 | - | 135,000 語 | 0.624 MB | 2.867 MB | 1.834 MB |
| nonkiTTS@kabayan | 1,052,476 | - | 135,000 語 | 1.197 MB | 2.867 MB | 2.298 MB |
| chibi-tts@nnn112358 | 4,533,067 | 10,274,467 | - | 2.964 MB | 6.474 MB | 8.532 MB |
| chibi-tts-esp32 (Full/Fast)@Corvelis | 4,532,683 | 10,276,003 | - | 2.706 MB | 6.506 MB | 9.212 MB |
| chibi-tts-esp32 (Distill)@Corvelis | 4,897,874 | 10,276,003 | - | 3.063 MB | 6.506 MB | 9.570 MB |
| Koyori-TTS-Nano@yossy79 | 139,460 | 17,168 | 44,000 語 | 0.117 MB | 0.619 MB | 0.558 MB |
| Koyori-TTS-Nano@kyoro | 139,460 | 17,168 | 44,000 語 | 0.117 MB | 0.619 MB | 0.558 MB |
| mame-tts-esp32@kyoro | 375,095 | 935,269 | - | 0.192 MB | 0.344 MB | 0.471 MB |
| mame-tts@shunmoridev | 375,095 | 935,269 | - | 0.192 MB | 0.344 MB | 0.471 MB |
| kome-tts 59KB@satoru-net / @kyoro | 136,243 | 623,622 | - | 0.061 MB | 0.241 MB | 0.267 MB |
| kome-tts 30KB@satoru-net / @kyoro | 65,083 | 623,622 | - | 0.032 MB | 0.241 MB | 0.240 MB |
| kome-tts 16KB@satoru-net / @kyoro | 30,503 | 623,622 | - | 0.017 MB | 0.241 MB | 0.225 MB |

## 音声

![スペクトログラム](svg/spectrograms.svg)

![平均スペクトル](svg/spectra.svg)

量子化や SIMD の前後で音がどれだけ変わるかは [STFT_REPORT.md](STFT_REPORT.md) にまとめています。
