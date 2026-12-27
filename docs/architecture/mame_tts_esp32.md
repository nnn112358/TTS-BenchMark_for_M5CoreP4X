# mame-tts-esp32@kyoro

mame-tts の構造のまま、16bit 整数と PIE 命令で計算する。

[一覧に戻る](README.md) ・ [kyoro/mame-tts-esp32](https://github.com/kyoro/mame-tts-esp32) ・ [測定結果](../REPORT.md)

[mame-tts@shunmoridev](mame_tts.md) の移植版です。左が本家、右がこの版です。

![mame-tts-esp32@kyoro の構成](svg/mame_tts_esp32.svg)

## 段ごとの作り

| 段 | 方式 | 本家から変えた所 |
| --- | --- | --- |
| **漢字を読む** | 候補表 ＋ 畳み込み | 途中の値を 16bit 整数に丸め、PIE 命令で計算する。 |
| **アクセント** | 読みと同じモデル | 同じ |
| **音素の特徴** | 畳み込み 2 ブロック × 2 周 | 16bit 整数と PIE 命令で計算する。 |
| **長さ** | 全結合 1 層 | 16bit 整数と PIE 命令で計算する。 |
| **高さと音色** | 畳み込み 2 ブロック × 4 周 | 16bit 整数と PIE 命令で計算する。重みは使う 8 列だけを展開する。 |
| **波形にする** | パルス列 ＋ 雑音 | 響きと音源を 1 回の FFT でまとめて変換する。 |
| **出力** | できた分から | 同じ |

音色を決める計算はフレームごとです。1 秒に 94 回です。重みの形式は 音 4bit / 読み 2bit、サンプリング周波数は 24 kHz です。

## 処理の流れ

「形」は、例文「今日はとてもいい天気ですね。」を PC で合成したときの出力の大きさです。リンク先は、調べたときのコミットのコードです。

### 読み（mame-yomi）: 漢字かな交じり文 → 読みとアクセント

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **表記をそろえる** |  | `[14]` | 数字を漢数字に、記号を読み方に直します。 | [L434](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/yomi.cpp#L434) |
| **文字の番号** |  | `[16]` | 1 文字ずつ番号にし、読みの候補を引けるようにします。 | [L440](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/yomi.cpp#L440-L468) |
| **文字の埋め込み** | 2 ビットの重み | `[16, 48]` | 文字の番号を 48 個の値に置き換えます。 | [L510](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/yomi.cpp#L510-L514) |
| **幅を広げる** | 48→160, RMSNorm | `[16, 160]` | 48 個の値を 160 個に広げます。 | [L516](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/yomi.cpp#L516-L517) |
| **前後の文字を見る** | 幅 160, 2 ブロックを 3 周 | `[14, 160]` | 文字の並びから、読みとアクセントを決めるための特徴を作ります。「今日」のように、前後で読みが変わるためです。 | [L108](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L108-L112) |
| 　└ 畳み込みブロック（使い回し） |  | `[16, 160]` | 前後を見ながら、特徴を更新します。同じ重みを何度も使うので、層を重ねてもモデルが大きくなりません。 | [L87](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L87-L106) |
| 　　└ RMSNorm＋周ごとの調整 |  | `[16, 160]` | 値の大きさをそろえ、周ごとに違う倍率と足し算をかけます。重みが同じでも、周ごとに違う働きをさせられます。 | [L97](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L97) |
| 　　└ 続きに要る行を残す |  |  | 次の行の計算で前後として見る行だけを、手元に残します。文全体の値を持たずに済むので、メモリが文の長さで増えません。 | [L101](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L101-L104) |
| 　　└ 畳み込みと MLP |  | `[16, 160]` | 前後 3 点ずつを混ぜ、幅を広げて戻し、元の値に足します。 | [L26](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L26-L54) |
| 　　　└ depthwise 畳み込み | カーネル 7, dilation 1 | `[16, 160]` | チャネルごとに、前後 3 点ずつの 7 点を混ぜます。 | [L31](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L31-L50) |
| 　　　└ 幅を広げて ReLU | 160→320 | `[16, 320]` | 160 個を 320 個に広げ、負の値を 0 にします。 | [L51](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L51) |
| 　　　└ 幅を戻して足す | 320→160, 残差 | `[16, 160]` | 320 個を 160 個に戻し、元の値に足します。 | [L52](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L52-L53) |
| 　└ 最後の RMSNorm |  | `[16, 160]` | 値の大きさをそろえて返します。 | [L110](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L110) |
| **読みを選ぶ** |  | `[14]` | 候補ごとに点数を計算し、一番高い読みを選びます。 | [L482](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/yomi.cpp#L482-L497) |
| **句切れと下がり目** | 9 = 2 択 ＋ 7 択 | `[14, 9]` | 文字ごとに、句の始まりかどうかと、何文字目の後で声が下がるかを選びます。 | [L498](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/yomi.cpp#L498-L501) |
| **日付と時間の読みを直す** |  |  | 「二十日」「七時」などの読みを、決まりで直します。 | [L522](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/yomi.cpp#L522) |
| **句にまとめる** |  |  | 句ごとに、読みと下がり目をまとめます。 | [L523](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/yomi.cpp#L523) |

### 音素の番号にする

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **モーラに分ける** |  |  | かなをモーラに区切り、下がり目の位置を数え直します。 | [L245](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/reader.cpp#L245-L255) |
| **高さの記号** |  | `[14]` | モーラごとに、低い・高い・下がるを決めます。 | [L257](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/reader.cpp#L257-L265) |
| **無声化** |  |  | 「です」の「す」のような、声帯を震わせない母音を選びます。 | [L266](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/reader.cpp#L266-L283) |
| **音素と高さの番号** |  | `[30]` | 音素と高さの記号を、番号の列にします。 | [L284](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/reader.cpp#L284-L289) |

### 音素側: 音素 → 特徴

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **音素・高さ・声の埋め込み** |  | `[30, 144]` | 音素、高さ、声の番号を 144 個の値に置き換え、足し合わせます。 | [L180](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/voice.cpp#L180) |
| **音素側の畳み込み** | 2 ブロックを 2 周 | `[30, 144]` | 前後の音素を見て、音素ごとの特徴を作ります。 | [L108](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L108-L112) |
| 　└ 畳み込みブロック（使い回し） |  | `[30, 144]` | 前後を見ながら、特徴を更新します。同じ重みを何度も使うので、層を重ねてもモデルが大きくなりません。 | [L87](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L87-L106) |
| 　　└ RMSNorm＋周ごとの調整 |  | `[30, 144]` | 値の大きさをそろえ、周ごとに違う倍率と足し算をかけます。重みが同じでも、周ごとに違う働きをさせられます。 | [L97](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L97) |
| 　　└ 続きに要る行を残す |  |  | 次の行の計算で前後として見る行だけを、手元に残します。文全体の値を持たずに済むので、メモリが文の長さで増えません。 | [L101](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L101-L104) |
| 　　└ 畳み込みと MLP |  | `[30, 144]` | 前後 3 点ずつを混ぜ、幅を広げて戻し、元の値に足します。 | [L26](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L26-L54) |
| 　　　└ depthwise 畳み込み | カーネル 7, dilation 1, 1, 2, 2 | `[30, 144]` | チャネルごとに、前後 3 点ずつの 7 点を混ぜます。 | [L31](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L31-L50) |
| 　　　└ 幅を広げて ReLU | 144→288 | `[30, 288]` | 144 個を 288 個に広げ、負の値を 0 にします。 | [L51](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L51) |
| 　　　└ 幅を戻して足す | 288→144, 残差 | `[30, 144]` | 288 個を 144 個に戻し、元の値に足します。 | [L52](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L52-L53) |
| 　└ 最後の RMSNorm |  | `[30, 144]` | 値の大きさをそろえて返します。 | [L110](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L110) |

### 長さを決めて、フレームに並べる

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **長さの予測** | 144→2 | `[30, 2]` | 音素ごとに、何フレーム続くかを決めます。 | [L139](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/voice.cpp#L139-L150) |
| **フレームに並べる** |  | `[217, 144]` | 音素の特徴を、長さの分だけ横に並べ、音素の中での位置を足します。 | [L151](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/voice.cpp#L151-L163) |

### フレーム側: 特徴 → 設定値

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **フレーム側の畳み込み** | 2 ブロックを 4 周 | `[217, 144]` | 前後のフレームを見て、特徴を更新します。声の高さも音色も、この 1 本で決めます。 | [L108](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L108-L112) |
| 　└ 畳み込みブロック（使い回し） |  | `[217, 144]` | 前後を見ながら、特徴を更新します。同じ重みを何度も使うので、層を重ねてもモデルが大きくなりません。 | [L87](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L87-L106) |
| 　　└ RMSNorm＋周ごとの調整 |  | `[217, 144]` | 値の大きさをそろえ、周ごとに違う倍率と足し算をかけます。重みが同じでも、周ごとに違う働きをさせられます。 | [L97](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L97) |
| 　　└ 続きに要る行を残す |  |  | 次の行の計算で前後として見る行だけを、手元に残します。文全体の値を持たずに済むので、メモリが文の長さで増えません。 | [L101](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L101-L104) |
| 　　└ 畳み込みと MLP |  | `[217, 144]` | 前後 3 点ずつを混ぜ、幅を広げて戻し、元の値に足します。 | [L26](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L26-L54) |
| 　　　└ depthwise 畳み込み | カーネル 7, dilation 1, 1, 2, 2, 4, 4, 1, 1 | `[217, 144]` | チャネルごとに、前後 3 点ずつの 7 点を混ぜます。 | [L31](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L31-L50) |
| 　　　└ 幅を広げて ReLU | 144→288 | `[217, 288]` | 144 個を 288 個に広げ、負の値を 0 にします。 | [L51](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L51) |
| 　　　└ 幅を戻して足す | 288→144, 残差 | `[217, 144]` | 288 個を 144 個に戻し、元の値に足します。 | [L52](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L52-L53) |
| 　└ 最後の RMSNorm |  | `[217, 144]` | 値の大きさをそろえて返します。 | [L110](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/cnn.cpp#L110) |

### 設定値 → 波形

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **135 個の設定値** | 144→135 | `[217, 135]` | フレームごとに、高さと響きの設定値を出します。 | [L108](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/voice.cpp#L108-L114) |
| **高さの調整** |  | `[217]` | 指定があれば、声の高さや抑揚の幅を変えます。 | [L116](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/voice.cpp#L116-L117) |
| **ボコーダ** |  | `[55552]` | 1 フレームずつ、パルス列と雑音に響きをつけて波形にします。NN を使わない信号処理なので、軽く動きます。 | [L31](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/vocoder.h#L31-L40) |
| 　└ 音源を作る |  |  | パルス列と雑音を、1 フレームぶん作ります。 | [L99](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/vocoder.cpp#L99-L120) |
| 　　└ パルス列 |  | `[55552]` | 声の高さに合わせて、パルスを並べます。声帯の音の元になります。 | [L100](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/vocoder.cpp#L100-L117) |
| 　　└ 雑音 |  | `[55552]` | 512 個の正規分布の表から、乱数で値を選びます。息の音の元になります。 | [L118](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/vocoder.cpp#L118-L119) |
| 　└ 息の音 | 256 点, 64 ずらし | `[55552]` | 雑音に響きをつけます。 | [L131](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/vocoder.cpp#L131-L165) |
| 　　└ 響きと音源を一緒に FFT |  | `[870, 129]` | 音源と響きの形を 1 つの複素数にまとめ、1 回の FFT で変換します。FFT の回数が半分になります。 | [L133](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/vocoder.cpp#L133-L143) |
| 　　└ 音源を取り出す |  | `[870, 129]` | まとめた結果から、音源と響きを分けます。 | [L148](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/vocoder.cpp#L148) |
| 　　└ 響きをかける |  | `[870, 129]` | 周波数ごとに、強さと位相をかけ合わせます。 | [L149](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/vocoder.cpp#L149-L152) |
| 　　└ 波形に戻して重ねる |  | `[55552]` | 半分の長さの FFT で波形に戻し、窓をかけて足し合わせます。 | [L155](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/vocoder.cpp#L155-L164) |
| 　└ 声帯の音 | 512 点, 128 ずらし | `[55552]` | パルス列に響きをつけます。 | [L131](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/vocoder.cpp#L131-L165) |
| 　　└ 響きと音源を一緒に FFT |  | `[436, 257]` | 音源と響きの形を 1 つの複素数にまとめ、1 回の FFT で変換します。FFT の回数が半分になります。 | [L133](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/vocoder.cpp#L133-L143) |
| 　　└ 音源を取り出す |  | `[436, 257]` | まとめた結果から、音源と響きを分けます。 | [L148](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/vocoder.cpp#L148) |
| 　　└ 響きをかける |  | `[436, 257]` | 周波数ごとに、強さと位相をかけ合わせます。 | [L149](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/vocoder.cpp#L149-L152) |
| 　　└ 波形に戻して重ねる |  | `[55552]` | 半分の長さの FFT で波形に戻し、窓をかけて足し合わせます。 | [L155](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/vocoder.cpp#L155-L164) |
| 　└ 足して渡す |  | `[55552]` | 2 つを足した 128 サンプルを渡します。 | [L38](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/vocoder.h#L38) |

### 端の処理

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **文の端をなめらかにする** |  | `[55552]` | 文の始めと終わりの音量を、なめらかに変えます。冒頭の長い無音は 5 フレームに詰めます。無音を詰めると、最初の音までの待ち時間が短くなります。 | [L91](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/internal/voice.cpp#L91-L100) |

### 16 bit にして出力

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **音割れを防いで渡す** |  | `[53504]` | 大きすぎる音をなめらかに抑え、16 bit の整数にして渡します。 | [L57](https://github.com/kyoro/mame-tts-esp32/blob/08dce038b72e5d3292ea416d2163c75e8aec4b59/src/mame_tts.cpp#L57-L64) |
