# chibi-tts@nnn112358

読みも音も Transformer。一番大きく、読みも音も NN だけで決める。

[一覧に戻る](README.md) ・ [nnn112358/Chibi-TTS_for_M5CoreP4X](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X) ・ [測定結果](../REPORT.md)

![chibi-tts@nnn112358 の構成](svg/chibi_tts.svg)

## 段ごとの作り

| 段 | 方式 | 内容 |
| --- | --- | --- |
| **漢字を読む** | Transformer 6＋2 層 | 幅 256。全部の文字を 6 枠に広げ、枠ごとにかなを選ぶ。辞書は使わない。 |
| **アクセント** | Transformer 2 層 | モーラから元の文字も見て、下がり目・句切れ・長音を選ぶ。 |
| **音素の特徴** | Transformer 4 層 | 幅 192。Attention と畳み込みと MLP。 |
| **長さ** | 畳み込み 2 層 | エンコーダの出力から決める。 |
| **高さと音色** | Transformer 2＋5 層 | 抑揚 2 層で高さを決め、音色 5 層で響きを決める。FAST は半分のフレームで計算する。 |
| **波形にする** | パルス列 ＋ 雑音 | 声の高さのパルス列と雑音に、NN が決めた響きを FFT でつける。1 フレームの設定値は 135 個（高さ 1・声帯の音 98・息の音 36）。 |
| **出力** | 設定値が文全体そろってから | 波形は、できた分から渡す。 |

音色を決める計算はフレームの半分ごとです。1 秒に 47 回（最後の 1 層だけ 94 回）です。重みの形式は 4bit / 8bit、サンプリング周波数は 24 kHz です。

## 処理の流れ

「形」は、例文「今日はとてもいい天気ですね。」を PC で合成したときの出力の大きさです。リンク先は、調べたときのコミットのコードです。

### 読み（chibi-yomi）: 漢字かな交じり文 → 音素と高さ

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **文字を番号にする** |  | `[14]` | 表記をそろえ、1 文字ずつ番号にします。辞書は使わず、文字の並びをそのまま NN に渡します。 | [L434](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L434-L444) |
| **文字と位置の埋め込み** | 96→256 | `[14, 96]` | 文字の番号を 96 個の値に置き換え、256 個に広げてから、位置の値を足します。文字の表を 96 個に抑えると、漢字が多くてもモデルが大きくなりません。 | [L446](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L446-L450) |
| **文字エンコーダ** | 6 層, 幅 256 | `[14, 256]` | 文全体を見て、文字ごとの特徴を作ります。「今日」が「きょう」か「こんにち」かは、前後を見ないと決まりません。 | [L452](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L452-L492) |
| 　└ 層 |  | `[14, 256]` | 同じ形の層を順に通します。 | [L459](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L459-L491) |
| 　　└ Self-Attention | 幅 256, 4 ヘッド, 重みは整数 | `[14, 256]` | 並びの中のどこを参考にするかを決め、その内容を足します。読みもアクセントも、離れた文字で決まることがあるためです。 | [L463](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L463-L468) |
| 　　└ LayerNorm＋MLP | 256→1024→256 | `[14, 256]` | 位置ごとに値を 4 倍に広げ、ReLU をかけて元の幅に戻し、足します。 | [L481](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L481-L490) |
| **1 文字を 6 枠に広げる** | 256→6×256 | `[84, 256]` | 文字ごとに、かなを入れる枠を 6 つ用意します。1 文字の読みは何文字にもなるので、多めに枠を作っておきます。 | [L496](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L496-L499) |
| **枠のエンコーダ** | 2 層, 幅 256 | `[84, 256]` | 枠どうしを見比べて、どの枠に何を入れるかを整えます。 | [L452](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L452-L492) |
| 　└ 層 |  | `[84, 256]` | 同じ形の層を順に通します。 | [L459](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L459-L491) |
| 　　└ Self-Attention | 幅 256, 4 ヘッド, 重みは整数 | `[84, 256]` | 並びの中のどこを参考にするかを決め、その内容を足します。読みもアクセントも、離れた文字で決まることがあるためです。 | [L463](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L463-L468) |
| 　　└ LayerNorm＋MLP | 256→1024→256 | `[84, 256]` | 位置ごとに値を 4 倍に広げ、ReLU をかけて元の幅に戻し、足します。 | [L481](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L481-L490) |
| **かなを選ぶ（CTC）** |  | `[84, 92]` | 枠ごとに一番点数の高いかなを選び、「空」と連続する同じ文字を取り除きます。枠の数より読みが短くても、余った枠は「空」になるだけで済みます。 | [L502](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L502-L513) |
| **モーラの埋め込み** |  | `[14]` | かなをモーラに区切り、256 個の値に置き換えます。 | [L518](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L518-L530) |
| **アクセントのデコーダ** | 2 層, 幅 256 | `[14, 256]` | モーラの並びと元の文字の両方を見て、アクセントの特徴を作ります。 | [L452](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L452-L492) |
| 　└ 層 |  | `[14, 256]` | 同じ形の層を順に通します。 | [L459](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L459-L491) |
| 　　└ Self-Attention | 幅 256, 4 ヘッド, 重みは整数 | `[14, 256]` | 並びの中のどこを参考にするかを決め、その内容を足します。読みもアクセントも、離れた文字で決まることがあるためです。 | [L463](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L463-L468) |
| 　　└ 文字を見る Attention |  | `[14, 256]` | モーラから、元の文字の特徴を見にいきます。かなの並びだけでは分からない単語や漢字の情報を、アクセントに使います。 | [L471](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L471-L479) |
| 　　└ LayerNorm＋MLP | 256→1024→256 | `[14, 256]` | 位置ごとに値を 4 倍に広げ、ReLU をかけて元の幅に戻し、足します。 | [L481](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L481-L490) |
| **下がり目・句切れ・長音** |  | `[14]` | モーラごとに、声が下がるか、句が切れるか、長く伸ばすかを選びます。 | [L533](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L533-L544) |
| **音素と高さにする** |  | `[30]` | かなとアクセントを、音素の番号と高さの記号に直します。音響モデルは、かなではなく音素を読みます。 | [L546](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L546-L557) |

### 音声（FAST モード）: 音素 → 波形

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **音素・高さ・声の埋め込み** |  | `[30, 192]` | 音素、高さの記号、声の番号をそれぞれ 192 個の値に置き換え、足し合わせます。 | [L658](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L658-L664) |
| **音素エンコーダ** | 4 層, 幅 192 | `[30, 192]` | 音素の並び全体を見て、音素ごとの特徴を作ります。 | [L578](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L578-L654) |
| 　└ 層 |  | `[30, 192]` | Attention・畳み込み・MLP を順に通します。 | [L592](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L592-L647) |
| 　　└ LayerNorm＋Self-Attention | 幅 192, 4 ヘッド, RoPE | `[30, 192]` | 時間の並びのどこを参考にするかを決め、その内容を足します。 | [L595](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L595-L600) |
| 　　└ LayerNorm＋depthwise 畳み込み | カーネル 7 | `[30, 192]` | 前後の時刻を、チャネルごとに混ぜます。 | [L602](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L602-L608) |
| 　　└ 幅を広げて GELU | 192→640 | `[30, 640]` | 192 個の値を 640 個に広げ、GELU をかけます。 | [L609](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L609-L612) |
| 　　└ 幅を戻して足す | 640→192, 残差 | `[30, 192]` | 640 個を 192 個に戻し、元の値に足します。 | [L613](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L613-L646) |
| 　└ LayerNorm |  | `[30, 192]` | 最後に値の大きさをそろえます。 | [L649](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L649-L653) |
| **長さの予測** |  | `[30, 2]` | 音素ごとに、何フレーム続くかを決めます。 | [L670](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L670-L695) |
| 　└ 畳み込み 1 | 192→128, カーネル 3, GELU, LayerNorm | `[30, 128]` | 前後 1 音素ずつを見て、128 個の値にします。 | [L670](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L670-L675) |
| 　└ 畳み込み 2 | 128→128, カーネル 3 | `[30, 128]` | もう一度、前後を見ます。 | [L677](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L677-L680) |
| 　└ フレーム数に直す | 128→2 | `[30, 2]` | 長さの対数を、フレームの数に直します。 | [L682](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L682-L694) |
| **フレームに並べる** | T_y の半分の列 | `[106, 192]` | 音素の特徴を、長さの分だけ横に並べます。FAST モードでは 2 フレームを 1 列にまとめ、この後の計算を半分にします。 | [L703](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L703-L712) |
| **位置と声を足す** | 3→192 | `[106, 192]` | 音素の中での位置と、声の番号を足します。同じ音素のフレームでも、始まりと終わりを区別できるようにします。 | [L714](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L714-L719) |
| **抑揚の層** | 2 層, 幅 192, 半分のフレーム | `[106, 192]` | フレームの並び全体を見て、抑揚の特徴を作ります。 | [L578](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L578-L654) |
| 　└ 層 |  | `[106, 192]` | Attention・畳み込み・MLP を順に通します。 | [L592](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L592-L647) |
| 　　└ LayerNorm＋Self-Attention | 幅 192, 4 ヘッド, RoPE | `[106, 192]` | 時間の並びのどこを参考にするかを決め、その内容を足します。 | [L595](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L595-L600) |
| 　　└ LayerNorm＋depthwise 畳み込み | カーネル 5（7 点の重みから換算） | `[106, 192]` | 前後の時刻を、チャネルごとに混ぜます。 | [L602](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L602-L608) |
| 　　└ 幅を広げて GELU | 192→640 | `[106, 640]` | 192 個の値を 640 個に広げ、GELU をかけます。 | [L609](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L609-L612) |
| 　　└ 幅を戻して足す | 640→192, 残差 | `[106, 192]` | 640 個を 192 個に戻し、元の値に足します。 | [L613](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L613-L646) |
| 　└ LayerNorm |  | `[106, 192]` | 最後に値の大きさをそろえます。 | [L649](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L649-L653) |
| **高さなどを出す** | 192→3 | `[212, 3]` | 高さ・有声か・強さの 3 つを出し、元のフレーム数に戻します。 | [L727](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L727-L734) |
| **F0 に直す** |  | `[212]` | 高さを Hz に直し、範囲に収めます。話の抑揚の幅や声の高さを変える設定は、ここで効きます。 | [L736](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L736-L754) |
| **抑揚を特徴に足す** | 3→192 | `[106, 192]` | 決まった高さ・有声・強さを 192 個の値に直し、特徴に足します。音色も、声の高さに合わせて変わるためです。 | [L759](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L759-L778) |
| **音色の層（半分のフレーム）** | 4 層, 幅 192 | `[106, 192]` | 音色の特徴を、半分のフレーム数のまま作ります。5 層のうち 4 層をこの粗さで済ませるので、計算が減ります。 | [L578](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L578-L654) |
| 　└ 層 |  | `[106, 192]` | Attention・畳み込み・MLP を順に通します。 | [L592](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L592-L647) |
| 　　└ LayerNorm＋Self-Attention | 幅 192, 4 ヘッド, RoPE | `[106, 192]` | 時間の並びのどこを参考にするかを決め、その内容を足します。 | [L595](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L595-L600) |
| 　　└ LayerNorm＋depthwise 畳み込み | カーネル 5（7 点の重みから換算） | `[106, 192]` | 前後の時刻を、チャネルごとに混ぜます。 | [L602](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L602-L608) |
| 　　└ 幅を広げて GELU | 192→640 | `[106, 640]` | 192 個の値を 640 個に広げ、GELU をかけます。 | [L609](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L609-L612) |
| 　　└ 幅を戻して足す | 640→192, 残差 | `[106, 192]` | 640 個を 192 個に戻し、元の値に足します。 | [L613](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L613-L646) |
| **元のフレーム数に戻す** |  | `[212, 192]` | 隣の列と混ぜながら、列の数を 2 倍にします。 | [L788](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L788-L791) |
| **仕上げの 1 層** | 1 層, 幅 192 | `[212, 192]` | 元のフレーム数で、最後の 1 層を通します。半分にしたことで失われた細かい変化を補います。 | [L578](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L578-L654) |
| 　└ 層 |  | `[106, 192]` | Attention・畳み込み・MLP を順に通します。 | [L592](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L592-L647) |
| 　　└ LayerNorm＋Self-Attention | 幅 192, 4 ヘッド, RoPE, 見る相手は 1 つおき | `[212, 192]` | 時間の並びのどこを参考にするかを決め、その内容を足します。 | [L595](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L595-L600) |
| 　　└ LayerNorm＋depthwise 畳み込み | カーネル 7, 1 フレームおきに計算 | `[106, 192]` | 前後の時刻を、チャネルごとに混ぜます。 | [L602](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L602-L608) |
| 　　└ 幅を広げて GELU | 192→640 | `[106, 640]` | 192 個の値を 640 個に広げ、GELU をかけます。 | [L609](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L609-L612) |
| 　　└ 幅を戻して足す | 640→192, 残差 | `[212, 192]` | 640 個を 192 個に戻し、元の値に足します。 | [L613](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L613-L646) |
| 　└ LayerNorm |  | `[212, 192]` | 最後に値の大きさをそろえます。 | [L649](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L649-L653) |
| **ボコーダの設定値** | 192→98, 192→36 | `[212, 98]` | フレームごとに、声帯の音 98 個と息の音 36 個の設定値を出します。波形そのものではなく、響きの形を予測します。 | [L795](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L795-L796) |
| **ボコーダ** |  | `[54272]` | 声の高さのパルス列と雑音に、響きをつけて足します。NN を使わない信号処理なので、軽く動きます。 | [L1296](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/vocoder.cpp#L1296-L1370) |
| 　└ パルス列と雑音 |  | `[54272]` | 声の高さに合わせたパルス列と、乱数の雑音を作ります。声帯の音と息の音の元になります。 | [L1304](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/vocoder.cpp#L1304-L1337) |
| 　└ 響きをつける |  | `[54272]` | 雑音は 256 点、パルス列は 512 点の FFT で、響きの形をかけます。声の高さと音色を、別々に決められます。 | [L1339](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/vocoder.cpp#L1339-L1351) |
| 　└ 2 つを足す |  | `[54272]` | 声帯の音と息の音を足して、できた分から渡します。 | [L1353](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/vocoder.cpp#L1353-L1368) |
| **文の端をなめらかにする** |  | `[54272]` | 文の始めと終わりの音量を、なめらかに変えます。始まりと終わりの「プツッ」という音を防ぎます。 | [L822](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X/blob/739455b6e7ea4e45ff7a770a556f1bfdfae1e749/components/chibi/src/engine.cpp#L822-L847) |
