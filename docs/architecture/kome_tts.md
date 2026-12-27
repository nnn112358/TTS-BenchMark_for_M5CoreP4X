# kome-tts@satoru-net

mame-tts をさらに小さくし、重みを 1 ブロックだけにした。

[一覧に戻る](README.md) ・ [satoru-net/kome-tts](https://github.com/satoru-net/kome-tts) ・ [測定結果](../REPORT.md)

![kome-tts@satoru-net の構成](svg/kome_tts.svg)

## 段ごとの作り

| 段 | 方式 | 内容 |
| --- | --- | --- |
| **漢字を読む** | OS の辞書 | iPhone や Mac の機能で読む。ESP32 にはないので、実機の測定では、内蔵版と同じ mame-tts の読みモデルを使った。 |
| **アクセント** | Attention 1 ブロック × 6 周 | 幅 96 の専用モデル。実機の測定では使わず、mame-tts の読みモデルが決めた。 |
| **音素の特徴** | 畳み込み 1 ブロック × 4 周 | 幅 116、カーネル 7。 |
| **長さ** | 全結合 1 層 | エンコーダの出力から直接決める。 |
| **高さと音色** | 畳み込み 1 ブロック × 8 周 | mame-tts の半分のブロックを、倍の回数使う。 |
| **波形にする** | パルス列 ＋ 雑音 | 声の高さのパルス列と雑音に、NN が決めた響きを FFT でつける。1 フレームの設定値は 135 個（高さ 1・声帯の音 98・息の音 36）。 |
| **出力** | 文全体ができてから | 文の平均の音量を測ってそろえるので、全部できるまで待つ。 |

音色を決める計算はフレームごとです。1 秒に 94 回です。重みの形式は 音 3bit、サンプリング周波数は 24 kHz です。

## 処理の流れ

「形」は、例文「今日はとてもいい天気ですね。」を PC で合成したときの出力の大きさです。リンク先は、調べたときのコミットのコードです。

漢字の読みは本来 OS の機能で得ます。ここでは「今日=キョウ」「天気=テンキ」と手で与えています。

### アクセント: 単語と読み → アクセントつきの読み

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **モーラごとの特徴 6 個** |  | `[14, 6]` | 読みと単語を、モーラごとに 6 個の番号で表したものを受け取り、範囲を確かめます。アクセントは単語で決まるので、読みだけでなく単語の情報も渡します。 | [L84](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/lib.rs#L84-L85) |
| **アクセントのモデル** | 幅 96, 1 ブロックを 6 周, 4 ビット中心 | `[14, 7]` | 文全体を見て、声の下がり目・句切れ・長音を予測します。読みだけでは、アクセントが分からないためです。 | [L94](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/accent.rs#L94-L145) |
| 　└ 特徴の埋め込み | 32×3 | `[14, 96]` | モーラ・単語・記号の番号を 32 個ずつの値に置き換え、96 個に並べます。 | [L95](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/accent.rs#L95-L105) |
| 　└ 混ぜる | 96→96 | `[14, 96]` | 96 個の値を混ぜ合わせます。 | [L106](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/accent.rs#L106) |
| 　└ 位置を足す |  | `[14, 96]` | 何番目のモーラかを、波の形で足します。Attention は、そのままでは並び順が分からないためです。 | [L107](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/accent.rs#L107-L113) |
| 　└ ブロック（使い回し） |  | `[14, 14]` | Attention・畳み込み・MLP を順に通します。同じ重みを 6 周使うので、モデルが小さくて済みます。 | [L114](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/accent.rs#L114-L143) |
| 　　└ Self-Attention | 3 ヘッド × 32 | `[14, 14]` | モーラどうしの関係を見て、参考にする所の内容を足します。 | [L115](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/accent.rs#L115-L131) |
| 　　　└ Q・K・V を作る | 96→288 | `[14, 288]` | 比べるための値 Q・K と、渡す内容 V を作ります。 | [L115](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/accent.rs#L115) |
| 　　　└ 参考にする割合で混ぜる |  | `[14, 14]` | Q と K の近さから割合を決め、V を混ぜます。 | [L116](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/accent.rs#L116-L129) |
| 　　　└ まとめて足す | 96→96, 残差 | `[14, 96]` | ヘッドの結果を混ぜ、元の値に足します。 | [L130](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/accent.rs#L130-L131) |
| 　　└ depthwise 畳み込み | カーネル 7, 残差 | `[14, 96]` | 前後 3 モーラずつの 7 モーラを混ぜ、足します。 | [L132](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/accent.rs#L132-L138) |
| 　　└ MLP | 96→256→96, 残差 | `[14, 96]` | 値を 256 個に広げ、GELU をかけて戻し、足します。 | [L139](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/accent.rs#L139-L142) |
| 　└ 点数を出す | 96→7 | `[14, 7]` | モーラごとに 7 個の点数を出します。 | [L144](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/accent.rs#L144) |
| **下がり目と句切れを決める** |  | `[14]` | 点数の合計が一番高い組み合わせを選びます。1 つの句に下がり目が 2 つ以上入らないよう、文全体でまとめて決めます。 | [L155](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/accent.rs#L155-L180) |
| 　└ 前から順に点数を足す |  |  | 「この句でもう下がったか」を覚えながら、一番良い選び方を残します。 | [L157](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/accent.rs#L157-L175) |
| 　└ 後ろからたどる |  |  | 最後のモーラから逆にたどり、選んだ組み合わせを取り出します。 | [L176](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/accent.rs#L176-L179) |
| **「ます」の下がり目を補う** |  |  | 下がり目のない句が「ます」「ました」などで終わるとき、決まりで下がり目を足します。 | [L93](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/lib.rs#L93) |

### 音声: 読み → 波形

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **音素と高さの番号** |  | `[30]` | 読みを音素と高さの記号に直し、無声化を決めて番号にします。 | [L107](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/lib.rs#L107-L110) |
| **声のモデル** | 幅 116, 重みは 3〜4 ビット | `[57088]` | 音素の番号から、24 kHz の波形を作ります。 | [L238](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L238-L271) |
| 　└ 音素・高さ・声の埋め込み | 56×116, 4×116, 2×116 | `[30, 116]` | 音素、高さ、声の番号を 116 個の値に置き換え、足し合わせます。 | [L242](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L242-L244) |
| 　└ 音素側の畳み込み | 1 ブロックを 4 周 | `[30, 116]` | 前後の音素を見て、音素ごとの特徴を作ります。 | [L211](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L211-L235) |
| 　　└ 畳み込みブロック（使い回し） |  | `[30, 116]` | 前後のフレームや音素を見ながら、特徴を更新します。同じ重みを何度も使うので、層を重ねてもモデルが大きくなりません。 | [L215](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L215-L233) |
| 　　　└ RMSNorm＋周ごとの調整 | g, b: 4×116 | `[30, 116]` | 値の大きさをそろえ、周ごとに違う倍率と足し算をかけます。重みが同じでも、ここの値で周ごとに違う働きをさせられます。 | [L217](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L217-L218) |
| 　　　└ depthwise 畳み込み | カーネル 7, dilation 1, 2, 4, 1 | `[30, 116]` | チャネルごとに、前後 3 点ずつの 7 点を混ぜます。 | [L219](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L219-L229) |
| 　　　└ 幅を広げて ReLU | 116→232 | `[30, 232]` | 116 個の値を 232 個に広げ、負の値を 0 にします。 | [L230](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L230-L231) |
| 　　　└ 幅を戻して足す | 232→116, 残差 | `[30, 116]` | 232 個を 116 個に戻し、元の値に足します。 | [L232](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L232) |
| 　　└ 最後の RMSNorm |  | `[30, 116]` | 値の大きさをそろえて返します。 | [L234](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L234) |
| 　└ 長さの予測 | 116→2 | `[30, 2]` | 音素ごとに、何フレーム続くかを決めます。 | [L246](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L246-L250) |
| 　└ フレームに並べる |  | `[223, 116]` | 音素の特徴を、長さの分だけ横に並べ、音素の中での位置を足します。 | [L251](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L251-L258) |
| 　└ フレーム側の畳み込み | 1 ブロックを 8 周 | `[223, 116]` | 前後のフレームを見て、特徴を更新します。 | [L211](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L211-L235) |
| 　　└ 畳み込みブロック（使い回し） |  | `[223, 116]` | 前後のフレームや音素を見ながら、特徴を更新します。同じ重みを何度も使うので、層を重ねてもモデルが大きくなりません。 | [L215](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L215-L233) |
| 　　　└ RMSNorm＋周ごとの調整 | g, b: 8×116 | `[223, 116]` | 値の大きさをそろえ、周ごとに違う倍率と足し算をかけます。重みが同じでも、ここの値で周ごとに違う働きをさせられます。 | [L217](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L217-L218) |
| 　　　└ depthwise 畳み込み | カーネル 7, dilation 1, 2, 4, 1, 2, 4, 1, 2 | `[223, 116]` | チャネルごとに、前後 3 点ずつの 7 点を混ぜます。 | [L219](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L219-L229) |
| 　　　└ 幅を広げて ReLU | 116→232 | `[223, 232]` | 116 個の値を 232 個に広げ、負の値を 0 にします。 | [L230](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L230-L231) |
| 　　　└ 幅を戻して足す | 232→116, 残差 | `[223, 116]` | 232 個を 116 個に戻し、元の値に足します。 | [L232](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L232) |
| 　　└ 最後の RMSNorm |  | `[223, 116]` | 値の大きさをそろえて返します。 | [L234](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L234) |
| 　└ 135 個の設定値 | 116→135 | `[223, 135]` | フレームごとに、高さと響きの設定値を出します。 | [L260](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L260-L265) |
| 　└ ボコーダ |  | `[57088]` | 高さのパルス列と雑音に響きをつけ、波形にします。NN を使わない信号処理なので、軽く動きます。 | [L135](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L135-L180) |
| 　　└ パルス列 |  | `[57088]` | 声の高さに合わせて、パルスを並べます。声帯の音の元になります。 | [L138](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L138-L152) |
| 　　└ 声帯の音に響きをつける | ケプストラム 80＋16, 音量 2 | `[57088]` | 512 サンプルずつ、128 ずらしながら響きをかけます。 | [L105](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L105-L132) |
| 　　　└ 響きの形を作る |  | `[446, 257]` | ケプストラムを FFT し、周波数ごとの強さ（対数）と位相に直します。少ない数から、なめらかな響きの形を作れます。 | [L111](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L111-L115) |
| 　　　└ 音源を FFT する |  | `[446, 257]` | 音源を短く切り出し、窓をかけて FFT します。 | [L116](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L116-L118) |
| 　　　└ 響きをかける |  | `[446, 257]` | 周波数ごとに、強さと位相をかけ合わせます。波形の畳み込みを、かけ算で済ませられます。 | [L119](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L119-L127) |
| 　　　└ 波形に戻して重ねる |  | `[57088]` | 逆 FFT で波形に戻し、窓の重なりで割って足し合わせます。 | [L128](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L128-L131) |
| 　　└ 息の音を作って足す | ケプストラム 32, 音量 4 | `[57088]` | 雑音にも同じ方法で響きをつけ、声帯の音に足します。 | [L105](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L105-L132) |
| 　　　└ 響きの形を作る |  | `[892, 129]` | ケプストラムを FFT し、周波数ごとの強さ（対数）と位相に直します。少ない数から、なめらかな響きの形を作れます。 | [L111](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L111-L115) |
| 　　　└ 音源を FFT する |  | `[892, 129]` | 音源を短く切り出し、窓をかけて FFT します。 | [L116](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L116-L118) |
| 　　　└ 響きをかける |  | `[892, 129]` | 周波数ごとに、強さと位相をかけ合わせます。波形の畳み込みを、かけ算で済ませられます。 | [L119](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L119-L127) |
| 　　　└ 波形に戻して重ねる |  | `[57088]` | 逆 FFT で波形に戻し、窓の重なりで割って足し合わせます。 | [L128](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L128-L131) |
| 　└ 文の端をなめらかにする |  | `[57088]` | 文の始めと終わりの音量を、なめらかに変えます。 | [L267](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/voice.rs#L267-L270) |
| **音量をそろえる** |  | `[57088]` | どの文も同じ大きさに聞こえるよう、音量をそろえます。 | [L37](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/lib.rs#L37-L63) |
| 　└ 倍率を決める |  |  | 音の出ている所の平均が −18 dB になる倍率を求めます。 | [L38](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/lib.rs#L38) |
| 　└ 割れそうな所を探す |  |  | 最大値を超えそうな所の、少し手前から音量を下げます。音割れを防ぎながら、急に音量が変わらないようにします。 | [L39](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/lib.rs#L39-L57) |
| 　└ 倍率をかける |  |  | なめらかにした倍率をかけます。 | [L58](https://github.com/satoru-net/kome-tts/blob/69fe82de1f8bbc23db186588e25ec52c576cafe0/ios/engine/src/lib.rs#L58-L62) |
