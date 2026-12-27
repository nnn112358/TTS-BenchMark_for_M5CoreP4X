# mame-tts@shunmoridev

chibi-tts の Transformer を、少ない重みを何周も使う畳み込みに替えた。

[一覧に戻る](README.md) ・ [shunmoridev/mame-tts](https://github.com/shunmoridev/mame-tts) ・ [測定結果](../REPORT.md)

![mame-tts@shunmoridev の構成](svg/mame_tts.svg)

## 段ごとの作り

| 段 | 方式 | 内容 |
| --- | --- | --- |
| **漢字を読む** | 候補表 ＋ 畳み込み | 漢字ごとの読みの候補を表から引き、畳み込み（幅 160、2 ブロックを 3 周）で選ぶ。 |
| **アクセント** | 読みと同じモデル | 読みを選ぶのと同じ特徴から、句切れと下がり目を選ぶ。 |
| **音素の特徴** | 畳み込み 2 ブロック × 2 周 | 幅 144、カーネル 7。同じ重みを何度も使い、モデルを小さくする。 |
| **長さ** | 全結合 1 層 | エンコーダの出力から直接決める。 |
| **高さと音色** | 畳み込み 2 ブロック × 4 周 | 高さと音色を、1 本の畳み込みでまとめて出す。 |
| **波形にする** | パルス列 ＋ 雑音 | 声の高さのパルス列と雑音に、NN が決めた響きを FFT でつける。1 フレームの設定値は 135 個（高さ 1・声帯の音 98・息の音 36）。 |
| **出力** | できた分から | 少しずつ計算して渡す。 |

音色を決める計算はフレームごとです。1 秒に 94 回です。重みの形式は 音 4bit / 読み 2bit、サンプリング周波数は 24 kHz です。

## 処理の流れ

「形」は、例文「今日はとてもいい天気ですね。」を PC で合成したときの出力の大きさです。リンク先は、調べたときのコミットのコードです。

### 読み（mame-yomi）: 漢字かな交じり文 → 読みとアクセント

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **表記をそろえる** |  | `[14]` | 数字を漢数字に、記号を読点に直し、1 文字ずつに分けます。 | [L142](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/mame-yomi.js#L142) |
| **読みの候補を引く** |  | `[14]` | 漢字ごとに、読みの候補を表から取り出します。NN にかなを自由に作らせず、候補から選ばせるので、モデルが小さくて済みます。 | [L143](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/mame-yomi.js#L143-L149) |
| **前後の文字を見る** | 幅 160, 2 ブロックを 3 周 | `[16, 24]` | 文字の並びから、読みとアクセントを決めるための特徴を作ります。「今日」のように、前後で読みが変わるためです。 | [L114](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/mame-yomi.js#L114-L127) |
| 　└ 文字の埋め込み | 4309×48 | `[16, 48]` | 文字の番号を 48 個の値に置き換えます。 | [L115](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/mame-yomi.js#L115-L116) |
| 　└ 幅を広げる | 48→160, RMSNorm | `[16, 160]` | 48 個の値を 160 個に広げます。文字の表は種類が多いので、幅を狭くして容量を抑えています。 | [L117](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/mame-yomi.js#L117) |
| 　└ 畳み込みブロック（使い回し） |  | `[16, 160]` | 前後の文字を見て、特徴を更新します。2 個のブロックを 3 周使い、モデルを小さくしています。 | [L118](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/mame-yomi.js#L118-L125) |
| 　　└ RMSNorm＋回ごとの調整 | g, b: 6×160 | `[16, 160]` | 大きさをそろえ、回ごとに違う倍率と足し算をかけます。 | [L119](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/mame-yomi.js#L119-L120) |
| 　　└ depthwise 畳み込み | カーネル 7 | `[16, 160]` | 前後 3 文字ずつの 7 文字を、チャネルごとに混ぜます。 | [L121](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/mame-yomi.js#L121) |
| 　　└ 幅を広げて ReLU | 160→320 | `[16, 320]` | 160 個を 320 個に広げ、負の値を 0 にします。 | [L122](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/mame-yomi.js#L122) |
| 　　└ 幅を戻して足す | 320→160, 残差 | `[16, 160]` | 320 個を 160 個に戻し、元の値に足します。 | [L123](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/mame-yomi.js#L123) |
| 　└ 2 つの出力 | 160→24, 160→9 | `[16, 24]` | 読みを選ぶ特徴 24 個と、アクセントの点数 9 個を出します。 | [L126](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/mame-yomi.js#L126) |
| **読みを選ぶ** |  | `[14]` | 候補ごとに点数を計算し、一番高い読みを選びます。 | [L151](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/mame-yomi.js#L151-L156) |
| **句切れと下がり目** | 9 = 2 択 ＋ 7 択 | `[14]` | 文字ごとに、句の始まりかどうかと、何文字目の後で声が下がるかを選びます。 | [L157](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/mame-yomi.js#L157-L160) |
| **日付と時間の読みを直す** |  |  | 「二十日」「七時」などの読みを、表で直します。NN が間違えやすい読みだけを、決まりで補います。 | [L161](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/mame-yomi.js#L161) |

### 音素の番号にする

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **無声化** |  | `[14]` | 「です」の「す」のような、声帯を震わせない母音を決まりで選びます。 | [L105](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L105-L114) |
| 　└ 無声化できる条件 |  |  | i・u の母音で、前後が k・s・t などの声を使わない子音かを調べます。 | [L106](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L106-L108) |
| 　└ 続かないように選ぶ |  |  | 無声化が 2 拍続かないように選び、母音を大文字の記号に変えます。 | [L109](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L109-L113) |
| **音素と高さの番号** |  | `[30]` | 音素と高さの記号を、番号の列にします。 | [L66](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L66-L71) |

### 声（chibi-tts-looped-cnn）: 音素 → 波形

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **音素・高さ・声の埋め込み** | 93×144, 4×144, 4×144 | `[30, 144]` | 音素、高さ、声の番号を 144 個の値に置き換え、足し合わせます。 | [L255](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L255-L256) |
| **音素側の畳み込み** | 2 ブロックを 2 周 | `[30, 144]` | 前後の音素を見て、音素ごとの特徴を作ります。 | [L157](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L157-L169) |
| 　└ 畳み込みブロック（使い回し） |  | `[30, 144]` | 前後のフレームや音素を見ながら、特徴を更新します。同じ重みを何度も使うので、層を重ねてもモデルが大きくなりません。 | [L159](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L159-L167) |
| 　　└ RMSNorm＋周ごとの調整 | g, b: 4×144 | `[30, 144]` | 値の大きさをそろえ、周ごとに違う倍率と足し算をかけます。重みが同じでも、ここの値で周ごとに違う働きをさせられます。 | [L160](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L160-L161) |
| 　　└ depthwise 畳み込み | カーネル 7, dilation 1, 1, 2, 2 | `[30, 144]` | チャネルごとに、前後 3 点ずつの 7 点を混ぜます。 | [L162](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L162-L163) |
| 　　└ 幅を広げて ReLU | 144→288 | `[30, 288]` | 144 個の値を 288 個に広げ、負の値を 0 にします。 | [L164](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L164) |
| 　　└ 幅を戻して足す | 288→144, 残差 | `[30, 144]` | 288 個を 144 個に戻し、元の値に足します。 | [L165](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L165-L166) |
| 　└ 最後の RMSNorm |  | `[30, 144]` | 値の大きさをそろえて返します。 | [L168](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L168) |
| **長さの予測** | 144→2 | `[30, 2]` | 音素ごとに、何フレーム続くかを決めます。 | [L258](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L258-L260) |
| **フレームに並べる** |  | `[217, 144]` | 音素の特徴を、長さの分だけ横に並べ、音素の中での位置を足します。 | [L261](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L261-L264) |
| **フレーム側の畳み込みと出力** | 2 ブロックを 4 周, 144→135 | `[217, 135]` | 前後のフレームを見て特徴を更新し、135 個の設定値を出します。声の高さも音色も、この 1 本で決めます。 | [L157](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L157-L169) |
| 　└ 畳み込みブロック（使い回し） |  | `[217, 144]` | 前後のフレームや音素を見ながら、特徴を更新します。同じ重みを何度も使うので、層を重ねてもモデルが大きくなりません。 | [L159](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L159-L167) |
| 　　└ RMSNorm＋周ごとの調整 | g, b: 8×144 | `[217, 144]` | 値の大きさをそろえ、周ごとに違う倍率と足し算をかけます。重みが同じでも、ここの値で周ごとに違う働きをさせられます。 | [L160](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L160-L161) |
| 　　└ depthwise 畳み込み | カーネル 7, dilation 1, 1, 2, 2, 4, 4, 1, 1 | `[217, 144]` | チャネルごとに、前後 3 点ずつの 7 点を混ぜます。 | [L162](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L162-L163) |
| 　　└ 幅を広げて ReLU | 144→288 | `[217, 288]` | 144 個の値を 288 個に広げ、負の値を 0 にします。 | [L164](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L164) |
| 　　└ 幅を戻して足す | 288→144, 残差 | `[217, 144]` | 288 個を 144 個に戻し、元の値に足します。 | [L165](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L165-L166) |
| 　└ 最後の RMSNorm |  | `[217, 144]` | 値の大きさをそろえて返します。 | [L168](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L168) |
| **高さの調整** |  | `[217]` | 指定があれば、声の高さや抑揚の幅を変えます。 | [L272](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L272-L274) |
| **ボコーダ** |  | `[55552]` | 高さのパルス列と雑音に響きをつけ、波形にします。NN を使わない信号処理なので、軽く動きます。 | [L216](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L216-L226) |
| 　└ パルス列 |  | `[55552]` | 声の高さに合わせて、パルスを並べます。声帯の音の元になります。 | [L217](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L217-L219) |
| 　└ 雑音 |  | `[55552]` | 正規分布の乱数を作ります。息の音の元になります。 | [L220](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L220) |
| 　└ 声帯の音に響きをつける | ケプストラム 80＋16, 音量 2 | `[55552]` | 512 サンプルずつ、128 ずらしながら響きをかけます。 | [L175](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L175-L196) |
| 　　└ 響きの形を作る |  | `[434, 257]` | ケプストラムを FFT し、周波数ごとの強さ（対数）と位相に直します。少ない数から、なめらかな響きの形を作れます。 | [L179](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L179-L180) |
| 　　└ 音源を FFT する |  | `[434, 257]` | 音源を短く切り出し、窓をかけて FFT します。 | [L181](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L181-L182) |
| 　　└ 響きをかける |  | `[434, 257]` | 周波数ごとに、強さと位相をかけ合わせます。波形の畳み込みを、かけ算で済ませられます。 | [L183](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L183-L186) |
| 　　└ 波形に戻して重ねる |  | `[55552]` | 逆 FFT で波形に戻し、窓の重なりで割って足し合わせます。 | [L187](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L187-L195) |
| 　└ 息の音を足す | ケプストラム 32, 音量 4 | `[55552]` | 雑音にも同じ方法で響きをつけ、声帯の音に足します。 | [L175](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L175-L196) |
| 　　└ 響きの形を作る |  | `[868, 129]` | ケプストラムを FFT し、周波数ごとの強さ（対数）と位相に直します。少ない数から、なめらかな響きの形を作れます。 | [L179](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L179-L180) |
| 　　└ 音源を FFT する |  | `[868, 129]` | 音源を短く切り出し、窓をかけて FFT します。 | [L181](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L181-L182) |
| 　　└ 響きをかける |  | `[868, 129]` | 周波数ごとに、強さと位相をかけ合わせます。波形の畳み込みを、かけ算で済ませられます。 | [L183](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L183-L186) |
| 　　└ 波形に戻して重ねる |  | `[55552]` | 逆 FFT で波形に戻し、窓の重なりで割って足し合わせます。 | [L187](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L187-L195) |
| **文の端をなめらかにする** |  | `[55552]` | 文の始めと終わりの音量を、なめらかに変えます。 | [L276](https://github.com/shunmoridev/mame-tts/blob/f44c29d238e4d8ee122990a276c34e3d9fbbbfb8/src/chibi-tts-looped-cnn.js#L276) |
