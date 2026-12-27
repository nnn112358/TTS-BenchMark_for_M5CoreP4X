# chibi-tts-esp32@Corvelis

chibi-tts の重い 7 層を、小さな全結合層に置き換えた。一番速い。

[一覧に戻る](README.md) ・ [Corvelis/chibi-tts-esp32](https://github.com/Corvelis/chibi-tts-esp32) ・ [測定結果](../REPORT.md)

[chibi-tts@nnn112358](chibi_tts.md) の移植版です。左が本家、右がこの版です。

![chibi-tts-esp32@Corvelis の構成](svg/chibi_tts_esp32.svg)

## 段ごとの作り

| 段 | 方式 | 本家から変えた所 |
| --- | --- | --- |
| **漢字を読む** | Transformer 6＋2 層 | かなはそのまま読み、漢字と「は」「へ」だけを枠に広げる。例文では 14 文字中 5 文字。 |
| **アクセント** | Transformer 2 層 | 同じ |
| **音素の特徴** | Transformer 4 層 | 同じ |
| **長さ** | 畳み込み 2 層 | 同じ |
| **高さと音色** | 全結合 5 層 ＋ 高さの補正 4 層 | Transformer 7 層をまねるように学習した、全結合層だけのモデルに替えた。フレームごとではなく、音素ごとに最大 7 点だけ計算して直線でつなぐ。 |
| **波形にする** | パルス列 ＋ 雑音 | 無音の窓を飛ばす。響きと音源を 1 回の FFT でまとめて変換する。 |
| **出力** | 文全体ができてから | 文の最大値で音量を決めるので、全部できるまで待つ。計算が速いので、待ち時間は chibi-tts より短い。 |

音色を決める計算は音素ごとに最大 7 点です。例文では 240 フレームを 131 点で計算します。重みの形式は 5bit、置き換えた所は INT8、サンプリング周波数は 24 kHz です。

## 処理の流れ

「形」は、例文「今日はとてもいい天気ですね。」を PC で合成したときの出力の大きさです。リンク先は、調べたときのコミットのコードです。

### 読み（chibi-yomi）: 漢字かな交じり文 → 音素と高さ

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **文字をそろえる** |  | `[14]` | 表記をそろえ、1 文字ずつに分けます。 | [L375](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L375) |
| **文字と位置の埋め込み** | 96→256 | `[14, 96]` | 文字の番号を 256 個の値に置き換えます。 | [L401](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L401-L426) |
| 　└ 使う文字だけ展開する |  | `[14, 96]` | 4 ビットの表から、この文に出る文字の行だけを 96 個の値に戻します。表全体をメモリに広げずに済みます。 | [L402](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L402-L423) |
| 　└ 広げて位置を足す |  | `[14, 256]` | 96 個を 256 個に広げ、位置の値を足します。 | [L424](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L424-L426) |
| **文字エンコーダ** | 6 層, 幅 256 | `[14, 256]` | 文全体を見て、文字ごとの特徴を作ります。「今日」が「きょう」か「こんにち」かは、前後を見ないと決まりません。 | [L157](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L157-L188) |
| 　└ Self-Attention | 幅 256, 重みは 4 ビット | `[14, 256]` | 並びの中のどこを参考にするかを決め、その内容を足します。 | [L167](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L167) |
| 　└ LayerNorm＋MLP | 256→1024→256 | `[14, 256]` | 位置ごとに値を 4 倍に広げ、ReLU をかけて戻し、足します。 | [L170](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L170-L187) |
| **かなは NN に通さない** |  | `[14]` | ひらがなとカタカナは、そのまま読みにします。読みが決まっている文字を省き、次の層で計算する枠を減らします。 | [L434](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L434-L473) |
| **1 文字を 6 枠に広げる** | 256→6×256 | `[30, 256]` | 残った文字ごとに、かなを入れる枠を 6 つ用意します。1 文字の読みは何文字にもなるので、多めに枠を作っておきます。 | [L475](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L475-L478) |
| **「は」「へ」を先に決める** |  | `[84]` | 「は」を「ワ」と読むかなどを、枠の層を通す前の点数で決めます。差がはっきりしていれば、その文字も層を通さずに済みます。 | [L479](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L479-L525) |
| **枠のエンコーダ** | 2 層, 幅 256 | `[24, 256]` | 枠どうしを見比べて、どの枠に何を入れるかを整えます。 | [L157](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L157-L188) |
| 　└ Self-Attention | 幅 256, 重みは 4 ビット | `[24, 256]` | 並びの中のどこを参考にするかを決め、その内容を足します。 | [L167](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L167) |
| 　└ LayerNorm＋MLP | 256→1024→256 | `[24, 256]` | 位置ごとに値を 4 倍に広げ、ReLU をかけて戻し、足します。 | [L170](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L170-L187) |
| **かなを選ぶ** |  | `[84]` | 枠ごとに、一番点数の高いかなを選びます。 | [L533](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L533-L559) |
| **空と重複を除く（CTC）** |  | `[15]` | 「空」と、連続する同じ文字を取り除きます。 | [L563](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L563-L569) |
| **モーラの埋め込み** |  | `[14, 256]` | かなをモーラに区切り、256 個の値に置き換えます。 | [L570](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L570-L591) |
| **アクセントのデコーダ** | 2 層, 幅 256 | `[14, 256]` | モーラの並びと元の文字の両方を見て、アクセントの特徴を作ります。 | [L157](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L157-L188) |
| 　└ Self-Attention | 幅 256, 重みは 4 ビット | `[14, 256]` | 並びの中のどこを参考にするかを決め、その内容を足します。 | [L167](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L167) |
| 　└ 文字を見る Attention |  | `[14, 256]` | モーラから、元の文字の特徴を見にいきます。かなの並びだけでは分からない、単語や漢字の情報を使います。 | [L168](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L168-L169) |
| 　└ LayerNorm＋MLP | 256→1024→256 | `[14, 256]` | 位置ごとに値を 4 倍に広げ、ReLU をかけて戻し、足します。 | [L170](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L170-L187) |
| **下がり目・句切れ・長音** |  | `[14]` | モーラごとに、声が下がるか、句が切れるか、長く伸ばすかを選びます。 | [L597](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L597-L623) |
| **音素と高さにする** |  |  | かなとアクセントを、音素と高さの番号に直します。 | [L299](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L299-L370) |
| 　└ 高さの記号を決める |  |  | 句ごとに、モーラが高いか低いか、下がるかを決めます。 | [L301](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L301-L326) |
| 　└ 無声化 |  |  | 「です」の「す」のような、声帯を震わせない母音を選びます。 | [L337](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L337-L347) |
| 　└ 文字列にして渡す |  |  | 番号を 16 進の文字列にし、音声の側へ渡します。 | [L348](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/yomi.inc#L348-L369) |

### 音声（蒸留版）: 音素 → 波形

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **音素・高さ・声の埋め込み** |  | `[30, 192]` | 音素、高さ、声の番号を 192 個の値に置き換え、足し合わせます。 | [L746](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/tts.cpp#L746-L757) |
| **音素エンコーダ** | 4 層, 幅 192 | `[30, 192]` | 音素の並び全体を見て、音素ごとの特徴を作ります。Attention を使うのはここだけです。 | [L441](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/tts.cpp#L441-L536) |
| 　└ 層 |  | `[30, 192]` | Attention・畳み込み・MLP を順に通します。 | [L455](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/tts.cpp#L455-L534) |
| 　　└ LayerNorm＋Self-Attention | 幅 192, 4 ヘッド | `[30, 192]` | ほかの音素のどこを参考にするかを決め、その内容を足します。 | [L467](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/tts.cpp#L467-L487) |
| 　　└ LayerNorm＋depthwise 畳み込み | カーネル 7 | `[30, 192]` | 前後 3 音素ずつの 7 点を、チャネルごとに混ぜます。 | [L488](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/tts.cpp#L488-L513) |
| 　　└ 幅を広げて GELU | 192→640 | `[30, 640]` | 192 個を 640 個に広げ、GELU をかけます。 | [L514](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/tts.cpp#L514) |
| 　　└ 幅を戻して足す | 640→192, 残差 | `[30, 192]` | 640 個を 192 個に戻し、元の値に足します。 | [L532](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/tts.cpp#L532) |
| 　└ LayerNorm |  | `[30, 192]` | 最後に値の大きさをそろえます。 | [L535](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/tts.cpp#L535) |
| **長さの予測** |  | `[30]` | 音素ごとに、何フレーム続くかを決めます。 | [L537](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/tts.cpp#L537-L573) |
| 　└ 畳み込み | カーネル 3, GELU, LayerNorm | `[30, 128]` | 前後 1 音素ずつを見て、128 個の値にします。 | [L541](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/tts.cpp#L541-L563) |
| 　└ フレーム数に直す | 128→2 | `[30, 2]` | 長さの対数を、フレームの数に直します。 | [L565](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/tts.cpp#L565-L571) |
| **蒸留デコーダ** | 全結合 5 層 ＋ 高さの補正 4 層, INT8 | `[30]` | 音素ごとに最大 7 点の設定値を、全結合層だけで作ります。フレームごとに Attention を計算しないので、大幅に軽くなります。 | [L21](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/decoder.inc#L21-L87) |
| 　└ 音素の特徴を広げる | 192→256 | `[30, 256]` | 192 個を 256 個にします。 | [L32](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/decoder.inc#L32) |
| 　└ 音素ごとに最大 7 点を置く | 128 ＋ 64×2 ＋ 位置 16 | `[131, 272]` | 自分と前後の音素の特徴に、音素の中での位置を付けます。隣の音素を最初から入力に入れておくので、後の層は 1 点ずつ独立に計算できます。 | [L33](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/decoder.inc#L33-L71) |
| 　└ 全結合 1 | 272→288 | `[131, 288]` | 272 個を 288 個にし、GELU をかけます。 | [L72](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/decoder.inc#L72) |
| 　└ 全結合 2 | 288→288 | `[131, 288]` | もう一度、値を混ぜ合わせます。 | [L74](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/decoder.inc#L74) |
| 　└ 全結合 3 | 288→256 | `[131, 256]` | 256 個に縮めます。 | [L75](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/decoder.inc#L75) |
| 　└ 135 個の設定値 | 256→135 | `[131, 135]` | 高さ 1・声帯の音 98・息の音 36 の値を出します。 | [L76](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/decoder.inc#L76) |
| 　└ 振り分けて Hz に直す |  | `[131]` | 高さを Hz に直し、残りを声帯の音用と息の音用に分けます。 | [L77](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/decoder.inc#L77-L82) |
| 　└ 高さの補正 |  | `[131]` | 高さだけを、もう一度小さなネットワークで直します。抑揚は耳につきやすく、1 点ずつの計算ではずれやすいためです。 | [L7](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/pitch.inc#L7-L49) |
| 　　└ 音素の特徴を縮める | 192→48 | `[30, 48]` | 192 個を 48 個にします。 | [L13](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/pitch.inc#L13) |
| 　　└ 今の高さと位置を並べる | 48 ＋ 16 | `[30, 64]` | 予測した高さ 7 点と、長さや位置を並べます。 | [L14](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/pitch.inc#L14-L33) |
| 　　└ 前後 2 音素を見る | 320→64, GELU | `[30, 64]` | 5 音素ぶんを並べて混ぜます。 | [L34](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/pitch.inc#L34-L36) |
| 　　└ 前後 1 音素を見る | 192→64, GELU | `[30, 64]` | 3 音素ぶんを並べて混ぜます。 | [L37](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/pitch.inc#L37-L39) |
| 　　└ 補正の量を出す | 192→16 | `[30, 16]` | 音素ごとに 16 個の値を出し、先頭の最大 7 個を使います。 | [L40](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/pitch.inc#L40-L42) |
| 　　└ 半音単位で直す |  | `[131]` | ±4 半音までの補正を、高さにかけます。 | [L43](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/pitch.inc#L43-L48) |
| **点の間をつなぐ** |  | `[240]` | 131 点の設定値を直線でつなぎ、240 フレームにします。 | [L842](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/tts.cpp#L842-L864) |
| **ボコーダ** |  | `[61440]` | 声の高さのパルス列と雑音に、響きをつけます。NN を使わない信号処理なので、軽く動きます。 | [L872](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/tts.cpp#L872-L904) |
| 　└ 息の音 | 256 点 | `[61440]` | 乱数に響きをつけます。 | [L204](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/synth.cpp#L204-L377) |
| 　　└ 無音の窓を飛ばす |  |  | 音量がとても小さい窓は、計算しないで飛ばします。聞こえない所の計算を省けます。 | [L223](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/synth.cpp#L223-L229) |
| 　　└ 響きと音源を一緒に FFT |  |  | 音源を実部、響きの形を虚部に入れ、1 回の FFT で両方を変換します。FFT の回数が半分になります。 | [L255](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/synth.cpp#L255-L273) |
| 　　└ 響きをかける |  |  | 2 つの結果を取り出し、周波数ごとに強さと位相をかけ合わせます。 | [L275](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/synth.cpp#L275-L308) |
| 　　└ 波形に戻して重ねる |  |  | 半分の長さの FFT で波形に戻し、窓をかけて足し合わせます。 | [L309](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/synth.cpp#L309-L335) |
| 　└ パルス列 |  | `[61440]` | 声の高さに合わせて、パルスを並べます。 | [L885](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/tts.cpp#L885) |
| 　└ 声帯の音 | 512 点 | `[61440]` | パルス列に響きをつけます。 | [L204](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/synth.cpp#L204-L377) |
| 　　└ 無音の窓を飛ばす |  |  | 音量がとても小さい窓は、計算しないで飛ばします。聞こえない所の計算を省けます。 | [L223](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/synth.cpp#L223-L229) |
| 　　└ 響きと音源を一緒に FFT |  |  | 音源を実部、響きの形を虚部に入れ、1 回の FFT で両方を変換します。FFT の回数が半分になります。 | [L230](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/synth.cpp#L230-L254) |
| 　　└ 響きをかける |  |  | 2 つの結果を取り出し、周波数ごとに強さと位相をかけ合わせます。 | [L275](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/synth.cpp#L275-L308) |
| 　　└ 波形に戻して重ねる |  |  | 半分の長さの FFT で波形に戻し、窓をかけて足し合わせます。 | [L309](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/synth.cpp#L309-L335) |
| **足して端をなめらかにする** |  | `[61440]` | 2 つの音を足し、文の始めと終わりの音量をなめらかに変えます。 | [L909](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/tts.cpp#L909-L924) |
| **音量をそろえる** |  | `[61440]` | 一番大きい所に合わせて音量を決め、16 bit の整数にします。 | [L925](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/tts.cpp#L925-L929) |
| **口の動き** |  |  | 母音と長さから、キャラクターの口の開きを決めます。 | [L930](https://github.com/Corvelis/chibi-tts-esp32/blob/93ee60cf2e347ed137fdf0a6a70b13c210ab1895/core/tts.cpp#L930-L946) |
