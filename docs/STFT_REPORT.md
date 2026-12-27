# CoreP4X 日本語 TTS 音声 STFT 解析レポート（10リポジトリ・話者別比較）

M5Stack CoreP4X（ESP32-P4）上で推論生成した 16-bit PCM WAV 音声を有線 Ethernet LAN 経由で吸い出し、STFT（窓長 1024 / ホップ 256 / Hann 窓）によるスペクトル特性・基本周波数 F0・量子化/蒸留/PIE 忠実度を定量評価しました。

スペクトログラムと平均スペクトルのグラフは [REPORT.md](REPORT.md#音声) にあります。

## 1. エンジン・話者別 STFT スペクトル指標（例文: 「今日はとてもいい天気ですね。」）

| エンジン (TTS名@作者名) | 話者 | SR | 長さ | RMS | Peak | Crest | Clip | 有声率 | F0 中央値 (IQR) | 重心 | Rolloff 85% / 95% | 平坦度 | >4kHz / >8kHz |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| **sanoTTS-jp@ayutaz** | `tsukuyomi` | 22050 Hz | 1.52 s | -27.0 dB | 0.269 | 15.6 dB | 0 | 82.0% | 350 Hz (60) | 2343 Hz | 1771 / 2534 Hz | -21.9 dB | 0.8% / 0.24% |
| **nonkiTTS@kabayan** | `female2` | 22050 Hz | 2.86 s | -17.9 dB | 0.652 | 14.2 dB | 0 | 67.5% | 424 Hz (155) | 2135 Hz | 1606 / 2346 Hz | -32.6 dB | 1.5% / 0.02% |
| **chibi-tts (Q4 FAST+ECO yamato)@nnn112358** | `yamato` | 24000 Hz | 2.08 s | -15.6 dB | 1.000 | 15.6 dB | 15 | 64.6% | 188 Hz (46) | 2098 Hz | 1418 / 2321 Hz | -26.9 dB | 0.3% / 0.17% |
| **chibi-tts (Q4 FAST+ECO mio)@nnn112358** | `mio` | 24000 Hz | 2.26 s | -16.0 dB | 1.000 | 16.0 dB | 22 | 70.8% | 480 Hz (200) | 2064 Hz | 1747 / 2188 Hz | -28.6 dB | 0.8% / 0.08% |
| **chibi-tts-esp32 (Distill ailog)@Corvelis** | `ailog` | 24000 Hz | 2.56 s | -16.6 dB | 0.990 | 16.5 dB | 0 | 70.5% | 333 Hz (127) | 2339 Hz | 1303 / 2093 Hz | -27.4 dB | 0.4% / 0.11% |
| **Koyori-TTS-Nano (PIE koyori)@yossy79** | `koyori` | 24000 Hz | 2.17 s | -22.0 dB | 0.721 | 19.1 dB | 0 | 69.0% | 320 Hz (97) | 1823 Hz | 1341 / 1822 Hz | -34.9 dB | 0.4% / 0.08% |
| **Koyori-TTS-Nano (Fixed koyori)@kyoro** | `koyori` | 24000 Hz | 2.17 s | -21.9 dB | 0.721 | 19.1 dB | 0 | 68.5% | 320 Hz (97) | 1864 Hz | 1420 / 1886 Hz | -34.8 dB | 0.3% / 0.08% |
| **mame-tts-esp32 (PIE yamato)@kyoro** | `yamato` | 24000 Hz | 1.90 s | -19.4 dB | 0.767 | 17.2 dB | 0 | 68.6% | 186 Hz (34) | 1795 Hz | 1001 / 1692 Hz | -27.9 dB | 0.1% / 0.08% |
| **mame-tts-esp32 (PIE mio)@kyoro** | `mio` | 24000 Hz | 2.23 s | -23.2 dB | 0.467 | 16.6 dB | 0 | 73.8% | 444 Hz (170) | 2834 Hz | 2163 / 2898 Hz | -25.3 dB | 2.8% / 0.18% |
| **kome-tts 59KB (Q8+PIE)@satoru-net** | `kome` | 24000 Hz | 2.40 s | -17.4 dB | 0.904 | 16.5 dB | 0 | 68.5% | 453 Hz (168) | 2477 Hz | 1885 / 2613 Hz | -28.2 dB | 1.6% / 0.09% |
| **kome-tts-esp32 59KB (PIE)@kyoro** | `kome` | 24000 Hz | 2.29 s | -17.1 dB | 0.916 | 16.3 dB | 0 | 71.2% | 453 Hz (160) | 2448 Hz | 1874 / 2596 Hz | -28.9 dB | 1.5% / 0.09% |
| **kome-tts-esp32 16KB (PIE)@kyoro** | `kome` | 24000 Hz | 2.28 s | -16.8 dB | 0.970 | 16.5 dB | 0 | 72.0% | 453 Hz (142) | 2457 Hz | 1738 / 2332 Hz | -27.8 dB | 1.4% / 0.10% |

## 2. 量子化・蒸留・実装移植による STFT スペクトル忠実度（2例文平均）

| 比較ペア | 波形 SNR | Frame LSD | LTAS RMSE | スペクトル相関 r | F0 差 | STFT SC | 評価 |
|---|---:|---:|---:|---:|---:|---:|---|
| sanoTTS-jp@ayutaz (PIE vs Scalar) | ∞ (Bit-Exact) | 0.00 dB | 0.00 dB | 1.0000 | 0.0 Hz | 0.0% | 完全 bit 一致 |
| nonkiTTS@kabayan (PIE vs Scalar) | ∞ (Bit-Exact) | 0.00 dB | 0.00 dB | 1.0000 | 0.0 Hz | 0.0% | 完全 bit 一致 |
| chibi-tts@nnn112358 yamato (FAST+SRAM vs NORMAL) | -3.0 dB | 6.36 dB | 3.54 dB | 0.9541 | 0.8 Hz | 50.0% | 蒸留/高速モード（軽微な音色差） |
| chibi-tts@nnn112358 mio (FAST+SRAM vs NORMAL) | -3.0 dB | 7.85 dB | 5.13 dB | 0.8965 | 13.9 Hz | 46.1% | 蒸留/高速モード（軽微な音色差） |
| chibi-tts-esp32@Corvelis (Distill vs Full) | -2.1 dB | 6.25 dB | 3.44 dB | 0.9545 | 21.1 Hz | 68.1% | 蒸留/高速モード（軽微な音色差） |
| chibi-tts-esp32@Corvelis (Fast vs Full) | 7.9 dB | 4.02 dB | 1.72 dB | 0.9888 | 5.0 Hz | 25.2% | 高忠実（実用上ほぼ無劣化） |
| Koyori-TTS-Nano@yossy79 (W8A8+PIE vs FPU) | -2.0 dB | 3.63 dB | 0.74 dB | 0.9980 | 1.1 Hz | 38.9% | 極めて高忠実（音色ほぼ同一） |
| Koyori-TTS-Nano@kyoro (Fixed INT vs yossy79 FPU) | 45.9 dB | 0.06 dB | 0.01 dB | 1.0000 | 0.0 Hz | 0.1% | 極めて高忠実（音色ほぼ同一） |
| mame-tts-esp32@kyoro PIE vs mame-tts@shunmoridev Scalar (yamato) | ∞ (Bit-Exact) | 0.00 dB | 0.00 dB | 1.0000 | 0.0 Hz | 0.0% | 完全 bit 一致 |
| mame-tts-esp32@kyoro PIE vs mame-tts@shunmoridev Scalar (mio) | ∞ (Bit-Exact) | 0.00 dB | 0.00 dB | 1.0000 | 0.0 Hz | 0.0% | 完全 bit 一致 |
| kome-tts@satoru-net 59KB (Q8+PIE vs FP32) | -3.1 dB | 3.95 dB | 1.10 dB | 0.9952 | 0.0 Hz | 26.3% | 極めて高忠実（音色ほぼ同一） |
| kome-tts@satoru-net 30KB (Q8+PIE vs FP32) | -2.4 dB | 3.40 dB | 1.57 dB | 0.9854 | 1.9 Hz | 16.0% | 高忠実（実用上ほぼ無劣化） |
| kome-tts@satoru-net 16KB (Q8+PIE vs FP32) | -2.5 dB | 3.17 dB | 1.00 dB | 0.9970 | 4.3 Hz | 10.7% | 極めて高忠実（音色ほぼ同一） |
| kome-tts-esp32@kyoro 59KB PIE vs kome-tts@satoru-net 59KB FP32 | -2.5 dB | 14.41 dB | 4.02 dB | 0.9698 | 0.0 Hz | 114.5% | 蒸留/高速モード（軽微な音色差） |
| kome-tts-esp32@kyoro 16KB PIE vs kome-tts@satoru-net 16KB FP32 | -3.0 dB | 13.71 dB | 3.55 dB | 0.9671 | 4.3 Hz | 124.0% | 蒸留/高速モード（軽微な音色差） |
