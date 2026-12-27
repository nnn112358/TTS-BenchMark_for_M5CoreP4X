# kome-tts-esp32@kyoro

kome-tts を、できた分から鳴らせるようにした。SRAM は増えるが PSRAM は一番少ない。

[一覧に戻る](README.md) ・ [kyoro/kome-tts-esp32](https://github.com/kyoro/kome-tts-esp32) ・ [測定結果](../REPORT.md)

[kome-tts@satoru-net](kome_tts.md) の移植版です。左が本家、右がこの版です。

![kome-tts-esp32@kyoro の構成](svg/kome_tts_esp32.svg)

## 段ごとの作り

| 段 | 方式 | 本家から変えた所 |
| --- | --- | --- |
| **漢字を読む** | 候補表 ＋ 畳み込み | OS の辞書ではなく、mame-tts の読みモデルを内蔵する。英単語は 53 KB の表で読む。 |
| **アクセント** | 読みと同じモデル | 専用の Attention を使わず、読みモデルが一緒に決める。 |
| **音素の特徴** | 畳み込み 1 ブロック × 4 周 | 数行ずつ計算し、決まった分から次へ渡す。 |
| **長さ** | 全結合 1 層 | 16bit 整数と PIE 命令で計算する。 |
| **高さと音色** | 畳み込み 1 ブロック × 8 周 | 数行ずつ計算する。前後に要る行だけを残す。 |
| **波形にする** | パルス列 ＋ 雑音 | 1 フレームずつ作る。響きと音源を 1 回の FFT でまとめて変換する。 |
| **出力** | できた分から | 音量を文ごとに測らず、決めておいた倍率（0.84）でそろえる。文による音量の差は、本家より少し大きくなる。 |

音色を決める計算はフレームごとです。1 秒に 94 回です。重みの形式は 音 3bit / 読み 2bit、サンプリング周波数は 24 kHz です。

## 処理の流れ

「形」は、例文「今日はとてもいい天気ですね。」を PC で合成したときの出力の大きさです。リンク先は、調べたときのコミットのコードです。

### 文を読む前後の処理

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **英単語をかなにする** |  |  | 英単語と単位を、単語の表でかなに直します。 | [L154](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/reader.cpp#L154) |
| **長音と「ます」を直す** |  |  | 「おう」「えい」を長音にし、「ます」などの下がり目を補います。 | [L171](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/reader.cpp#L171) |

### 読み（mame-yomi）: 漢字かな交じり文 → 読みとアクセント

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **表記をそろえる** |  | `[14]` | 数字を漢数字に、記号を読み方に直します。 | [L434](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/yomi.cpp#L434) |
| **文字の番号** |  | `[16]` | 1 文字ずつ番号にし、読みの候補を引けるようにします。 | [L440](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/yomi.cpp#L440-L468) |
| **文字の埋め込み** | 2 ビットの重み | `[16, 48]` | 文字の番号を 48 個の値に置き換えます。 | [L510](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/yomi.cpp#L510-L514) |
| **幅を広げる** | 48→160, RMSNorm | `[16, 160]` | 48 個の値を 160 個に広げます。 | [L516](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/yomi.cpp#L516-L517) |
| **前後の文字を見る** | 幅 160, 2 ブロックを 3 周 | `[14, 160]` | 文字の並びから、読みとアクセントを決めるための特徴を作ります。「今日」のように、前後で読みが変わるためです。 | [L127](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L127-L131) |
| 　└ 畳み込みブロック（使い回し） |  | `[16, 160]` | 前後を見ながら、特徴を更新します。同じ重みを何度も使うので、層を重ねてもモデルが大きくなりません。 | [L81](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L81-L125) |
| 　　└ RMSNorm＋周ごとの調整 |  | `[16, 160]` | 値の大きさをそろえ、周ごとに違う倍率と足し算をかけます。重みが同じでも、周ごとに違う働きをさせられます。 | [L89](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L89-L106) |
| 　　└ 続きに要る行を残す |  |  | 次の行の計算で前後として見る行だけを、手元に残します。文全体の値を持たずに済むので、メモリが文の長さで増えません。 | [L107](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L107-L119) |
| 　　└ 畳み込みと MLP |  | `[16, 160]` | 前後 3 点ずつを混ぜ、幅を広げて戻し、元の値に足します。 | [L26](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L26-L54) |
| 　　　└ depthwise 畳み込み | カーネル 7, dilation 1 | `[16, 160]` | チャネルごとに、前後 3 点ずつの 7 点を混ぜます。 | [L31](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L31-L50) |
| 　　　└ 幅を広げて ReLU | 160→320 | `[16, 320]` | 160 個を 320 個に広げ、負の値を 0 にします。 | [L51](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L51) |
| 　　　└ 幅を戻して足す | 320→160, 残差 | `[16, 160]` | 320 個を 160 個に戻し、元の値に足します。 | [L52](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L52-L53) |
| 　└ 最後の RMSNorm |  | `[16, 160]` | 値の大きさをそろえて返します。 | [L129](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L129) |
| **読みを選ぶ** |  | `[14]` | 候補ごとに点数を計算し、一番高い読みを選びます。 | [L482](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/yomi.cpp#L482-L497) |
| **句切れと下がり目** | 9 = 2 択 ＋ 7 択 | `[14, 9]` | 文字ごとに、句の始まりかどうかと、何文字目の後で声が下がるかを選びます。 | [L498](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/yomi.cpp#L498-L501) |
| **日付と時間の読みを直す** |  |  | 「二十日」「七時」などの読みを、決まりで直します。 | [L522](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/yomi.cpp#L522) |
| **句にまとめる** |  |  | 句ごとに、読みと下がり目をまとめます。 | [L523](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/yomi.cpp#L523) |

### 音素の番号にする

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **モーラに分ける** |  |  | かなをモーラに区切り、下がり目の位置を数え直します。 | [L242](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/reader.cpp#L242-L252) |
| **高さの記号** |  | `[14]` | モーラごとに、低い・高い・下がるを決めます。 | [L254](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/reader.cpp#L254-L262) |
| **無声化** |  |  | 「です」の「す」のような、声帯を震わせない母音を選びます。 | [L263](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/reader.cpp#L263-L280) |
| **音素と高さの番号** |  | `[30]` | 音素と高さの記号を、番号の列にします。 | [L281](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/reader.cpp#L281-L286) |

### 音素側: 音素 → 特徴

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **音素・高さ・声の埋め込み** |  | `[30, 116]` | 音素、高さ、声の番号を 116 個の値に置き換え、足し合わせます。 | [L180](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/voice.cpp#L180) |
| **音素側の畳み込み** | 1 ブロックを 4 周 | `[30, 116]` | 前後の音素を見て、音素ごとの特徴を作ります。 | [L127](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L127-L131) |
| 　└ 畳み込みブロック（使い回し） |  | `[30, 116]` | 前後を見ながら、特徴を更新します。同じ重みを何度も使うので、層を重ねてもモデルが大きくなりません。 | [L81](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L81-L125) |
| 　　└ RMSNorm＋周ごとの調整 |  | `[30, 116]` | 値の大きさをそろえ、周ごとに違う倍率と足し算をかけます。重みが同じでも、周ごとに違う働きをさせられます。 | [L89](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L89-L106) |
| 　　└ 続きに要る行を残す |  |  | 次の行の計算で前後として見る行だけを、手元に残します。文全体の値を持たずに済むので、メモリが文の長さで増えません。 | [L107](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L107-L119) |
| 　　└ 畳み込みと MLP |  | `[30, 116]` | 前後 3 点ずつを混ぜ、幅を広げて戻し、元の値に足します。 | [L26](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L26-L54) |
| 　　　└ depthwise 畳み込み | カーネル 7, dilation 1, 2, 4, 1 | `[30, 116]` | チャネルごとに、前後 3 点ずつの 7 点を混ぜます。 | [L31](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L31-L50) |
| 　　　└ 幅を広げて ReLU | 116→232 | `[30, 232]` | 116 個を 232 個に広げ、負の値を 0 にします。 | [L51](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L51) |
| 　　　└ 幅を戻して足す | 232→116, 残差 | `[30, 116]` | 232 個を 116 個に戻し、元の値に足します。 | [L52](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L52-L53) |
| 　└ 最後の RMSNorm |  | `[30, 116]` | 値の大きさをそろえて返します。 | [L129](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L129) |

### 長さを決めて、フレームに並べる

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **長さの予測** | 116→2 | `[30, 2]` | 音素ごとに、何フレーム続くかを決めます。 | [L139](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/voice.cpp#L139-L150) |
| **フレームに並べる** |  | `[225, 116]` | 音素の特徴を、長さの分だけ横に並べ、音素の中での位置を足します。 | [L151](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/voice.cpp#L151-L163) |

### フレーム側: 特徴 → 設定値

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **フレーム側の畳み込み** | 1 ブロックを 8 周 | `[225, 116]` | 前後のフレームを見て、特徴を更新します。声の高さも音色も、この 1 本で決めます。 | [L127](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L127-L131) |
| 　└ 畳み込みブロック（使い回し） |  | `[225, 116]` | 前後を見ながら、特徴を更新します。同じ重みを何度も使うので、層を重ねてもモデルが大きくなりません。 | [L81](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L81-L125) |
| 　　└ RMSNorm＋周ごとの調整 |  | `[225, 116]` | 値の大きさをそろえ、周ごとに違う倍率と足し算をかけます。重みが同じでも、周ごとに違う働きをさせられます。 | [L89](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L89-L106) |
| 　　└ 続きに要る行を残す |  |  | 次の行の計算で前後として見る行だけを、手元に残します。文全体の値を持たずに済むので、メモリが文の長さで増えません。 | [L107](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L107-L119) |
| 　　└ 畳み込みと MLP |  | `[225, 116]` | 前後 3 点ずつを混ぜ、幅を広げて戻し、元の値に足します。 | [L26](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L26-L54) |
| 　　　└ depthwise 畳み込み | カーネル 7, dilation 1, 2, 4, 1, 2, 4, 1, 2 | `[225, 116]` | チャネルごとに、前後 3 点ずつの 7 点を混ぜます。 | [L31](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L31-L50) |
| 　　　└ 幅を広げて ReLU | 116→232 | `[225, 232]` | 116 個を 232 個に広げ、負の値を 0 にします。 | [L51](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L51) |
| 　　　└ 幅を戻して足す | 232→116, 残差 | `[225, 116]` | 232 個を 116 個に戻し、元の値に足します。 | [L52](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L52-L53) |
| 　└ 最後の RMSNorm |  | `[225, 116]` | 値の大きさをそろえて返します。 | [L129](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/cnn.cpp#L129) |

### 設定値 → 波形

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **135 個の設定値** | 116→135 | `[225, 135]` | フレームごとに、高さと響きの設定値を出します。 | [L110](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/voice.cpp#L110-L115) |
| **高さの調整** |  | `[225]` | 指定があれば、声の高さや抑揚の幅を変えます。 | [L117](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/voice.cpp#L117) |
| **ボコーダ** |  | `[57600]` | 1 フレームずつ、パルス列と雑音に響きをつけて波形にします。NN を使わない信号処理なので、軽く動きます。 | [L30](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/vocoder.h#L30-L39) |
| 　└ 音源を作る |  |  | パルス列と雑音を、1 フレームぶん作ります。 | [L113](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/vocoder.cpp#L113-L134) |
| 　　└ パルス列 |  | `[57600]` | 声の高さに合わせて、パルスを並べます。声帯の音の元になります。 | [L114](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/vocoder.cpp#L114-L131) |
| 　　└ 雑音 |  | `[57600]` | 512 個の正規分布の表から、乱数で値を選びます。息の音の元になります。 | [L132](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/vocoder.cpp#L132-L133) |
| 　└ 息の音 | 256 点, 64 ずらし | `[57600]` | 雑音に響きをつけます。 | [L145](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/vocoder.cpp#L145-L180) |
| 　　└ 響きと音源を一緒に FFT |  | `[902, 129]` | 音源と響きの形を 1 つの複素数にまとめ、1 回の FFT で変換します。FFT の回数が半分になります。 | [L147](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/vocoder.cpp#L147-L157) |
| 　　└ 音源を取り出す |  | `[902, 129]` | まとめた結果から、音源と響きを分けます。 | [L162](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/vocoder.cpp#L162) |
| 　　└ 響きをかける |  | `[902, 129]` | 周波数ごとに、強さと位相をかけ合わせます。 | [L163](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/vocoder.cpp#L163-L166) |
| 　　└ 波形に戻して重ねる |  | `[57600]` | 半分の長さの FFT で波形に戻し、窓をかけて足し合わせます。 | [L169](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/vocoder.cpp#L169-L179) |
| 　└ 声帯の音 | 512 点, 128 ずらし | `[57600]` | パルス列に響きをつけます。 | [L145](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/vocoder.cpp#L145-L180) |
| 　　└ 響きと音源を一緒に FFT |  | `[452, 257]` | 音源と響きの形を 1 つの複素数にまとめ、1 回の FFT で変換します。FFT の回数が半分になります。 | [L147](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/vocoder.cpp#L147-L157) |
| 　　└ 音源を取り出す |  | `[452, 257]` | まとめた結果から、音源と響きを分けます。 | [L162](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/vocoder.cpp#L162) |
| 　　└ 響きをかける |  | `[452, 257]` | 周波数ごとに、強さと位相をかけ合わせます。 | [L163](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/vocoder.cpp#L163-L166) |
| 　　└ 波形に戻して重ねる |  | `[57600]` | 半分の長さの FFT で波形に戻し、窓をかけて足し合わせます。 | [L169](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/vocoder.cpp#L169-L179) |
| 　└ 足して渡す |  | `[57600]` | 2 つを足した 128 サンプルを渡します。 | [L37](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/vocoder.h#L37) |

### 端の処理

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **文の端をなめらかにする** |  | `[57600]` | 文の始めと終わりの音量を、なめらかに変えます。冒頭の長い無音は 5 フレームに詰めます。無音を詰めると、最初の音までの待ち時間が短くなります。 | [L93](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/voice.cpp#L93-L102) |

### 音量をそろえて出力

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **音量をそろえる** |  | `[55040]` | 決まった倍率で音を大きくし、割れそうな所だけ下げます。 | [L12](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/level.h#L12-L61) |
| 　└ 割れそうな所を覚える |  |  | 最大値を超えそうなサンプルと、必要な下げ幅を覚えます。 | [L29](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/level.h#L29-L38) |
| 　└ なめらかに下げる |  |  | 5 ms 手前から音量を下げ、約 60 ms かけて戻します。 | [L39](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/internal/level.h#L39-L55) |
| **16 bit で渡す** |  | `[55040]` | 16 bit の整数にして、できた分から渡します。 | [L65](https://github.com/kyoro/kome-tts-esp32/blob/dffa00575ebbb692be6bb4c35d996bab384e556e/src/kome_tts.cpp#L65-L70) |
