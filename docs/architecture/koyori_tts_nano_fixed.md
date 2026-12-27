# Koyori-TTS-Nano@kyoro

重みも構造も同じまま、計算をほぼ全部整数にした。FPU がなくても動く。

[一覧に戻る](README.md) ・ [yossy79/Koyori-TTS-Nano](https://github.com/yossy79/Koyori-TTS-Nano) ・ [測定結果](../REPORT.md)

[Koyori-TTS-Nano@yossy79](koyori_tts_nano.md) に取り込まれた固定小数点版です。左が浮動小数点版、右がこの版です。

![Koyori-TTS-Nano@kyoro の構成](svg/koyori_tts_nano_fixed.svg)

## 段ごとの作り

| 段 | 方式 | 浮動小数点版から変えた所 |
| --- | --- | --- |
| **漢字を読む** | 本体は、かなのみ | 同じ |
| **アクセント** | 畳み込み 4 層 | 整数で計算する。 |
| **音素の特徴** | 畳み込み 8 層 | 小数点以下 20 ビットの整数で計算する。 |
| **長さ** | 全結合 1 層 | 整数で計算する。 |
| **高さと音色** | 音素ごとに 5 点 | 強さを 2 を底とする対数で持ち、exp を桁ずらしで済ませる。 |
| **波形にする** | パルス ＋ 雑音 | FFT を整数にし、4 点ずつまとめて計算する。 |
| **出力** | 1 フレームずつ | 同じ |

音色を決める計算は音素ごとに 1 回です。例文では 26 回で、周波数の包絡だけは 4 フレームごとです。重みの形式は INT8（計算は 32bit 整数）、サンプリング周波数は 24 kHz です。

## 処理の流れ

「形」は、例文「今日はとてもいい天気ですね。」を PC で合成したときの出力の大きさです。リンク先は、調べたときのコミットのコードです。

漢字は読めないので、入力はかなで「きょうわとてもいいてんきですね。」と渡しています。

### 読み: かな → 音素と特徴 18 個

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **文字をかなにそろえる** | 漢字は不可 |  | 数字・英単語・記号を、カタカナの読みに直します。後の処理は、かなだけを扱えばよくなります。 | [L264](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/frontend/reading.cpp#L264-L278) |
| **モーラに分ける** | 143 種類 | `[15]` | カタカナをモーラに区切り、番号にします。アクセントは、音素ではなくモーラを単位に決まるためです。 | [L281](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/frontend/reading.cpp#L281-L306) |
| **アクセント予測** | 幅 44, カーネル 3, INT8 × 整数 | `[14, 4]` | 小さな畳み込みネットワークで、下がり目と句切れを予測します。かなだけでは、アクセントが分からないためです。 | [L5](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/accent.h#L5-L41) |
| 　└ モーラの埋め込み | 143×44, Q16 | `[14, 44]` | モーラの番号を、44 個の値に置き換えます。 | [L7](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/accent.h#L7-L8) |
| 　└ 畳み込み層 |  | `[14, 44]` | 前後のモーラを見て、特徴を更新します。 | [L9](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/accent.h#L9-L34) |
| 　　└ 畳み込み＋ReLU＋残差 | 44→44, dilation 1,2,4,1 | `[14, 44]` | 前後 1 モーラずつの 3 点を混ぜ、正の値だけを足します。 | [L14](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/accent.h#L14-L26) |
| 　　└ LayerNorm |  | `[14, 44]` | モーラごとに、平均を 0、分散を 1 にそろえます。 | [L27](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/accent.h#L27-L31) |
| 　└ 4 つの点数を出す | 44→4 | `[14, 4]` | モーラごとに、4 種類の点数を出します。 | [L35](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/accent.h#L35-L40) |
| **句と下がり目を決めて音素にする** |  | `[14]` | 点数の合計が一番高くなる句の切り方を選び、モーラを音素に分けます。句ごとに下がり目がちょうど 1 つになるよう、まとめて決めます。 | [L318](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/frontend/reading.cpp#L318-L398) |
| **音素の特徴を並べる** | 18 個 / 音素 | `[26, 18]` | 音素ごとに、番号と 17 個の特徴を並べます。音響モデルは文字を見ないので、文の中の位置や下がり目までの距離を数で渡します。 | [L401](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/frontend/reading.cpp#L401-L409) |

### 音響モデルと波形合成（整数）

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **入力を確かめる** |  | `[26, 18]` | 番号と値の範囲を確かめ、無声化した母音をふつうの i・u に戻します。 | [L113](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/koyori.cpp#L113-L123) |
| **音素エンコーダと長さ** | 幅 96, 8 層, INT8 × Q20 | `[26, 96]` | 音素の並びから、音素ごとの特徴 96 個と長さを作ります。 | [L65](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/a34.h#L65-L117) |
| 　└ 音素の埋め込み＋特徴 | 40×96 ＋ 17→96 | `[26, 96]` | 音素の番号を 96 個の値に置き換え、17 個の特徴を変換して足します。 | [L69](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/a34.h#L69-L79) |
| 　└ 畳み込み層 |  | `[26, 96]` | 前後の音素を見て、特徴を更新します。 | [L80](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/a34.h#L80-L107) |
| 　　└ depthwise 畳み込み | カーネル 3, dilation 1,2,4,8 | `[26, 96]` | チャネルごとに、前後 1 点ずつの 3 点を混ぜます。 | [L87](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/a34.h#L87-L93) |
| 　　└ チャネルを混ぜて足す | 96→96, ReLU, 残差 | `[26, 96]` | 96 個の値どうしを混ぜ、正の値だけを元の値に足します。 | [L95](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/a34.h#L95-L100) |
| 　　└ LayerNorm |  | `[26, 96]` | 音素ごとに値の大きさをそろえます。 | [L101](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/a34.h#L101-L105) |
| 　└ 長さの予測 | 96→1 | `[26]` | 音素ごとに、何フレーム続くかを決めます。 | [L108](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/a34.h#L108-L114) |
| **波形の合成（Pulse DDSP）** | 1 フレーム 128 サンプル | `[51968]` | パルス列と雑音に響きをつけ、24 kHz の波形にします。 | [L91](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/synth.h#L91-L144) |
| 　└ 1 フレームの設定値 | 270 = 1 + 12 + 257 | `[406, 270]` | 1 フレームの音を作るのに要る 270 個の値を作ります。 | [L149](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/a34.h#L149-L171) |
| 　　└ 4 フレームぶんの制御点 | 4 フレームに 1 回 | `[102, 257]` | 声の設定値を 4 フレームごとにまとめて作ります。 | [L128](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/a34.h#L128-L148) |
| 　　　└ 音素ごとに 5 点の設定値 | 96→380, 96→10 | `[26, 380]` | 新しい音素に入ったときだけ、設定値を 5 点ぶん計算します。フレームごとに NN を動かさずに済みます。 | [L132](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/a34.h#L132) |
| 　　　└ 5 点の間をつなぐ |  | `[408, 30]` | 隣り合う 2 点を直線でつなぎます。 | [L133](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/a34.h#L133-L142) |
| 　　　└ スペクトル包絡を復元 | 48→257 | `[102, 257]` | 48 個の値から、257 本の周波数ごとの強さを作ります。 | [L143](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/a34.h#L143-L146) |
| 　　　└ 速く変わる値を整える |  | `[408, 30]` | 元の大きさに戻し、後ろの 16 個は 4 フレームの平均を引きます。 | [L147](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/a34.h#L147) |
| 　　└ 声の高さ F0 |  | `[406]` | 声の高さを Hz に直します。 | [L159](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/a34.h#L159) |
| 　　└ 周期性 |  | `[406, 12]` | 12 個の帯域ごとに、声帯の音と息の音の割合を決めます。 | [L160](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/a34.h#L160) |
| 　　└ 周波数ごとの強さ |  | `[406, 257]` | 包絡に、強さと細かい変化を足します。 | [L161](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/a34.h#L161-L169) |
| 　└ 声帯の音と息の音に分ける |  | `[406, 257]` | 周期性に従って、257 本の強さを 2 つに分けます。 | [L100](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/synth.h#L100-L109) |
| 　└ パルスを置く |  | `[51968]` | 声の 1 周期ごとに、響きのついた短い波形を作って置きます。置く間隔が、声の高さになります。 | [L113](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/synth.h#L113-L128) |
| 　└ 雑音に響きをつける |  | `[51968]` | 乱数を FFT し、強さをかけて波形に戻します。 | [L129](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/synth.h#L129-L134) |
| 　└ 足して 16 bit で出す |  | `[51968]` | 足し合わせた 128 サンプルを、16 bit の整数にして渡します。 | [L136](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/fixed/synth.h#L136-L140) |
