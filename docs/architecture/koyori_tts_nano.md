# Koyori-TTS-Nano@yossy79

NN を音素の数だけしか動かさない。最初の音が一番早い。

[一覧に戻る](README.md) ・ [yossy79/Koyori-TTS-Nano](https://github.com/yossy79/Koyori-TTS-Nano) ・ [測定結果](../REPORT.md)

![Koyori-TTS-Nano@yossy79 の構成](svg/koyori_tts_nano.svg)

## 段ごとの作り

| 段 | 方式 | 内容 |
| --- | --- | --- |
| **漢字を読む** | 本体は、かなのみ | 漢字は読めない。実機の測定では、kana-c-mini の辞書 4.4 万語で漢字をかなに直した。 |
| **アクセント** | 畳み込み 4 層 | 幅 44 の小さな別モデル。点数の合計が一番高い区切り方を選ぶ。 |
| **音素の特徴** | 畳み込み 8 層 | 幅 96、カーネル 3。NN の中心はここだけ。 |
| **長さ** | 全結合 1 層 | エンコーダの出力から直接決める。 |
| **高さと音色** | 音素ごとに 5 点 | エンコーダの出力を 1 回変換して 5 点の値にし、間は直線でつなぐ。フレームを見る NN はない。 |
| **波形にする** | パルス ＋ 雑音 | 1 周期ごとに、257 本の強さから作った短い波形を置く。1 フレームは 128 サンプルで、ほかの半分。 |
| **出力** | 1 フレームずつ | 128 サンプルできるごとに渡す。 |

音色を決める計算は音素ごとに 1 回です。例文では 26 回で、周波数の包絡だけは 4 フレームごとです。重みの形式は INT8（計算は小数）、サンプリング周波数は 24 kHz です。

## 処理の流れ

「形」は、例文「今日はとてもいい天気ですね。」を PC で合成したときの出力の大きさです。リンク先は、調べたときのコミットのコードです。

漢字は読めないので、入力はかなで「きょうわとてもいいてんきですね。」と渡しています。

### 読み: かな → 音素と特徴 18 個

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **文字をかなにそろえる** | 漢字は不可 |  | 数字・英単語・記号を、カタカナの読みに直します。後の処理は、かなだけを扱えばよくなります。 | [L264](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/frontend/reading.cpp#L264-L278) |
| **モーラに分ける** | 143 種類 | `[15]` | カタカナをモーラに区切り、番号にします。アクセントは、音素ではなくモーラを単位に決まるためです。 | [L281](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/frontend/reading.cpp#L281-L306) |
| **アクセント予測** | 幅 44, カーネル 3, dilation 1,2,4,1, INT8 | `[14, 4]` | 小さな畳み込みネットワークで、どこで声が下がるか、どこで句が切れるかを予測します。かなだけでは、アクセントが分からないためです。 | [L169](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/frontend/reading.cpp#L169-L198) |
| 　└ モーラの埋め込み | 143×44, INT8 | `[14, 44]` | モーラの番号を、44 個の数値に置き換えます。 | [L171](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/frontend/reading.cpp#L171-L172) |
| 　└ 畳み込み層 |  | `[14, 44]` | 前後のモーラを見て、特徴を更新します。アクセントは前後の並びで決まるので、見る範囲を広げていきます。 | [L173](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/frontend/reading.cpp#L173-L192) |
| 　　└ 畳み込み＋ReLU＋残差 | 44→44, カーネル 3 | `[14, 44]` | 前後 1 モーラずつの 3 点を混ぜ、正の値だけを元の値に足します。 | [L175](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/frontend/reading.cpp#L175-L185) |
| 　　└ LayerNorm |  | `[14, 44]` | モーラごとに、平均を 0、分散を 1 にそろえます。層を重ねても、値の大きさが暴れません。 | [L186](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/frontend/reading.cpp#L186-L190) |
| 　└ 4 つの点数を出す | 44→4 | `[14, 4]` | モーラごとに、4 種類の点数を出します。 | [L193](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/frontend/reading.cpp#L193-L197) |
| **句と下がり目を決めて音素にする** |  | `[14]` | 点数の合計が一番高くなる句の切り方を選び、モーラを音素に分けます。句ごとに下がり目がちょうど 1 つになるよう、まとめて決めます。 | [L318](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/frontend/reading.cpp#L318-L398) |
| **音素の特徴を並べる** | 18 個 / 音素 | `[26, 18]` | 音素ごとに、番号と 17 個の特徴を並べます。音響モデルは文字を見ないので、文の中の位置や下がり目までの距離を数で渡します。 | [L401](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/frontend/reading.cpp#L401-L409) |

### 音響モデルと波形合成

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **入力を確かめる** |  | `[26, 18]` | 番号と値の範囲を確かめ、無声化した母音をふつうの i・u に戻します。音響モデルが、無声化した母音を分けずに学習しているためです。 | [L113](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/koyori.cpp#L113-L123) |
| **音素エンコーダと長さ** | 幅 96, 8 層, INT8 | `[26, 96]` | 音素の並びから、音素ごとの特徴 96 個と長さを作ります。音響モデルが音素の並び全体を見るのは、ここだけです。あとは音素ごとの小さな計算で済みます。 | [L18](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/a34.h#L18-L53) |
| 　└ 音素の埋め込み＋特徴 | 40×96 ＋ 17→96 | `[26, 96]` | 音素の番号を 96 個の値に置き換え、17 個の特徴を変換して足します。 | [L20](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/a34.h#L20-L26) |
| 　└ 畳み込み層 |  | `[26, 96]` | 前後の音素を見て、特徴を更新します。間隔を 1, 2, 4, 8 と広げるので、8 層で離れた音素まで見えます。 | [L27](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/a34.h#L27-L44) |
| 　　└ depthwise 畳み込み | カーネル 3, dilation 1,2,4,8 の繰り返し | `[26, 96]` | チャネルごとに、前後 1 点ずつの 3 点を混ぜます。 | [L28](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/a34.h#L28-L32) |
| 　　└ チャネルを混ぜて足す | 96→96, INT8, ReLU, 残差 | `[26, 96]` | 96 個の値どうしを混ぜ、正の値だけを元の値に足します。計算量の大半が、この行列積です。 | [L33](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/a34.h#L33-L38) |
| 　　└ LayerNorm |  | `[26, 96]` | 音素ごとに値の大きさをそろえます。 | [L39](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/a34.h#L39-L42) |
| 　└ 長さの予測 | 96→1 | `[26]` | 音素ごとに、何フレーム続くかを決めます。フレームの数が決まると、音声の長さも決まります。 | [L45](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/a34.h#L45-L50) |
| **波形の合成（Pulse DDSP）** | 1 フレーム 128 サンプル | `[51968]` | パルス列と雑音に響きをつけ、24 kHz の波形にします。波形を NN で直接作らないので、軽く動きます。 | [L42](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/koyori.cpp#L42-L89) |
| 　└ 1 フレームの設定値 | 270 = 1 + 12 + 257 | `[406, 270]` | 1 フレームの音を作るのに要る 270 個の値を作ります。高さ・周期性・周波数ごとの強さが決まれば、残りは信号処理だけで声になります。 | [L78](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/a34.h#L78-L94) |
| 　　└ 4 フレームぶんの制御点 | 4 フレームに 1 回 | `[102, 257]` | 音素の特徴から、声の設定値を 4 フレーム（21 ms）ごとにまとめて作ります。毎フレーム計算するより、行列の計算が少なくて済みます。前後のグループも使うので、1 つ先のグループまで先に作ります。 | [L54](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/a34.h#L54-L77) |
| 　　　└ 音素ごとに 5 点の設定値 | points: 96→380（5×76）, pros: 96→10（5×2）, INT8 | `[26, 380]` | 新しい音素に入ったときだけ、その音素の設定値を 5 点ぶん計算します。音素の途中の細かい変化は、5 点の間をつなげば表せます。フレームごとに NN を動かさずに済みます。 | [L58](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/a34.h#L58-L61) |
| 　　　└ 5 点の間をつなぐ |  | `[408, 30]` | フレームの位置に合わせて、隣り合う 2 点を直線でつなぎます。音素の長さが何フレームでも、同じ 5 点からなめらかな変化を作れます。 | [L62](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/a34.h#L62-L73) |
| 　　　└ スペクトル包絡を復元 | basis 48→257, INT8 | `[102, 257]` | 48 個の値から、257 本の周波数ごとの強さを作ります。257 本を直接予測せず、よく出る形（基底）の足し合わせで表すので、モデルが小さくなります。 | [L74](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/a34.h#L74-L75) |
| 　　　└ 速く変わる値を整える |  | `[408, 30]` | 速く変わる値を、元の大きさに戻します。後ろの 16 個は 4 フレームの平均を引きます。平均は包絡の側が受け持つので、ここでは差だけを扱います。 | [L76](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/a34.h#L76) |
| 　　└ 声の高さ F0 |  | `[406]` | 声の高さを Hz に直します。パルスの間隔がこの値で決まります。 | [L88](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/a34.h#L88) |
| 　　└ 周期性 |  | `[406, 12]` | 12 個の帯域ごとに、声帯の音と息の音の割合を決めます。母音はパルス、s や t は雑音が中心です。高い音ほど雑音が混ざります。 | [L89](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/a34.h#L89) |
| 　　└ 周波数ごとの強さ | expand 16→257, INT8 | `[406, 257]` | 包絡に、強さと細かい変化を足して、257 本の強さを決めます。ゆっくり変わる包絡と、速く変わる 16 個の補正を分けて持つためです。 | [L90](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/a34.h#L90-L93) |
| 　└ 声帯の音と息の音に分ける |  | `[406, 257]` | 周期性に従って、257 本の強さを 2 つに分けます。パルスと雑音を別々に作って足すためです。 | [L51](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/koyori.cpp#L51-L57) |
| 　└ パルスを置く |  | `[51968]` | 声の 1 周期ごとに、響きのついた短い波形を作って置きます。置く間隔が、声の高さになります。 | [L58](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/koyori.cpp#L58-L70) |
| 　└ 雑音に響きをつける |  | `[51968]` | 乱数を FFT し、強さをかけて波形に戻します。s・t・k のような、声帯を使わない音を作ります。 | [L71](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/koyori.cpp#L71-L76) |
| 　└ 足して 16 bit で出す |  | `[51968]` | 2 つの波形を足した 128 サンプルを、16 bit の整数にして渡します。できた分から渡すので、文の終わりを待たずに鳴らし始められます。 | [L78](https://github.com/yossy79/Koyori-TTS-Nano/blob/5c923f01cc77edd9ccd8f4e3f8e8b6beb5d91c88/src/koyori.cpp#L78-L86) |
