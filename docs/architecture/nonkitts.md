# nonkiTTS@kabayan

sanoTTS-jp に近い構成に、抑揚の予測と倍音の音源を足した形。

[一覧に戻る](README.md) ・ [kabayan/nonkiTTS](https://github.com/kabayan/nonkiTTS) ・ [測定結果](../REPORT.md)

![nonkiTTS@kabayan の構成](svg/nonkitts.svg)

## 段ごとの作り

| 段 | 方式 | 内容 |
| --- | --- | --- |
| **漢字を読む** | 辞書 13.5 万語 | sanoTTS-jp と同じ形式の辞書と Open JTalk の規則。 |
| **アクセント** | 規則 ＋ 双方向 GRU | 規則で決めた後、GRU（幅 96）がモーラごとに 3 点の高さを予測する。 |
| **音素の特徴** | 畳み込み 3 層 | 幅 48、カーネル 5。 |
| **長さ** | 畳み込み 3 層 | 幅 32 の別モデル。 |
| **高さと音色** | 畳み込み 5＋5 層 | 予測した高さも入力に足す。デコーダは音そのものではなく、音源にかけるフィルタを出す。 |
| **波形にする** | 倍音の音源 × フィルタ ＋ iSTFT | 声の高さに合わせた倍音と雑音を作り、フィルタをかけてから逆変換する。 |
| **出力** | できた分から | 少しずつ計算して渡す。 |

音色を決める計算はフレームごとです。1 秒に 86 回です。重みの形式は INT8、サンプリング周波数は 22.05 kHz です。

## 処理の流れ

「形」は、例文「今日は良い天気ですね。」を PC で合成したときの出力の大きさです。リンク先は、調べたときのコミットのコードです。

ここで追っているのは、デコーダのヘッドの幅が 512 の版です。[測定結果](../REPORT.md)は、幅が 256 の版の値です。

### nonkiTTS v5 推論パイプライン（js/nonki_web5.c）

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **漢字 G2P + 言語特徴 pf** | vocab=58 (+fy), pf=5 cols (wb, pos, cform, chain, acc) | `[1, 53]` | 漢字かな交じり文「今日は良い天気ですね。」から、53 個の音素 ID 列と、各音素に紐づく 5 種類の言語特徴（単語境界・品詞・活用形・連鎖・アクセント）を端末内だけで作ります。辞書とアクセント規則を C99 で内蔵することで、外部サーバーなしで自然な日本語の読み・抑揚の材料を用意できます。 | [L328](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/js/nonki_web5.c#L328-L331) |
| **Duration Dα** | V=58, w=32, k=5, 3 blocks, s_v=1.04, halo=12 | `[1, 1, 53]` | 58 種の音素 ID 列から、各音素を何フレーム伸ばすか（対数継続長 log_d）を予測し、スケール 1.04 を掛けて 1〜80 フレームに丸めます（32,996 パラメータ）。ESP32 の限られた DRAM（174 KB）に収めるため、受容野と同じハロー ±12 を付けて窓分割で計算しつつ、一括計算と bit 一致させます。 | [L441](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L441-L532) |
| 　└ Embedding 58→32 | fp32 表引き | `[1, 32, 53]` | 58 種類の音素 ID を 32 次元のベクトルに変換します。埋め込み表はサイズが小さいため量子化せず fp32 のまま使います。 | [L468](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L468-L485) |
| 　└ DurBlock ×3 | k=5, W8A8, LayerScale | `[1, 32, 53]` | 前後 4 音素ずつを見る 5 タップ畳み込みを 2 回通して残差加算するブロックを 3 段重ねます。発話境界のパディング位置に LayerNorm のバイアスが漏れないよう、各段の後に発話外を 0 クリアします。 | [L487](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L487-L510) |
| 　　└ Conv1d(k=5) + ReLU | 32→32, W8A8 | `[1, 32, 53]` | 幅 32・カーネル幅 5 の 1D 畳み込みと ReLU を適用します。 | [L497](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L497-L498) |
| 　　└ Conv1d(k=5) + LN | 32→32, W8A8 | `[1, 32, 53]` | 2 回目の 5 タップ畳み込みの後、時刻ごとにチャネル方向で LayerNorm します。 | [L502](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L502-L503) |
| 　　└ LayerScale 残差 | h += γ · t2 | `[1, 32, 53]` | ブロックの出力にスカラー γ を掛けて元の入力に足し戻します。 | [L505](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L505) |
| 　└ Conv1d 32→1 (log_d) | k=1, W8A8 | `[1, 1, 53]` | 32 次元の特徴から、各音素の長さの対数 log_d を 1 つの数値として出力します。 | [L520](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L520) |
| **Mora F0 予測器 (BiGRU)** | W=40, 3 DurBlocks + BiGRU(H=96) + Conv1d(192→4) | `[1, 1, 53]` | 音素 ID と品詞・アクセント等の言語特徴 pf から、文全体の自然なピッチ（F0）の輪郭をモーラ単位で予測します（146,023 パラメータ）。畳み込みだけの Acoustic モデルは受容野が狭く長い文のイントネーションが単調になりやすいため、両方向 GRU で文全体を見渡して抑揚を明示的に与えます。 | [L601](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L601-L670) |
| 　└ Emb + 5種FE + DurBlock×3 | W=40, halo=12 | `[1, 40, 53]` | 音素と言語特徴（単語境界・品詞・活用形・連鎖・アクセント）を 40 次元ベクトルに足し合わせ、3 段の畳み込みブロックで局所文脈を作ります。 | [L651](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L651) |
| 　└ 順方向 GRU (t: 0→T_x) | 40→96, W8A8 | `[1, 96, 53]` | 文頭から文末へ向かって、これまでのアクセントや文脈を 96 次元の状態に蓄えながら進みます。 | [L654](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L654-L658) |
| 　└ 逆方向 GRU (t: T_x→0) | 40→96 → 結合 192 | `[1, 192, 53]` | 文末から文頭へ逆向きに読み、疑問文や文末のイントネーションを先読みして順方向と結合（192 次元）します。 | [L660](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L660-L664) |
| 　└ Head Conv1d 192→4 | v0, v1, v2 + unv | `[1, 4, 53]` | 双方向 GRU の 192 次元特徴から、各位置の 3 点ピッチと無声判定の 4 値を出力します。 | [L665](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L665-L666) |
| **モーラ F0 フレーム展開** | ch0: 折れ線 F0, ch1: 無声フラグ, ch2: 折れ線−直線残差 | `[1, 1, 53]` | 予測された 11 モーラ分の 3 点 F0 を、各フレーム位置 u ∈ [0, 1] で折れ線補間し、3 チャネルのフレーム特徴 fin [3, 204] に展開します。折れ線値（ch0）に加えて無声フラグ（ch1）と直線からの曲がり具合（ch2）を渡すことで、Acoustic が自然な抑揚の音響特徴を作れます。 | [L58](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/mora_f0.c#L58-L90) |
| 　└ 3 点折れ線補間 | u=(i+0.5)/L → 3ch | `[1, 3, 204]` | 各フレームがモーラ内のどの位置（0〜1）にあるかを計算し、始・中・終の 3 点を折れ線補間して 3ch を作ります。 | [L74](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/mora_f0.c#L74-L88) |
| **Acoustic Aβ** | V=58, w=48, P=88, fp=3→48, cdim=40, tok=3, fr=5 | `[1, 1, 53]` | 音素列・継続長・モーラ F0（fin）から、フレームレート（86.13 fps）の 40 次元潜在表現 c（c-line）を生成します（194,928 パラメータ）。F0 の輪郭をフレーム段の入口で明示的に注入することで、アクセントや抑揚が 40ch 潜在 c に安定して反映されます。 | [L800](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L800-L853) |
| 　└ トークン段 (Emb + AcBlock×3) | 58→48, 3 blocks | `[1, 48, 53]` | 音素 ID を 48 次元に埋め込み、3 段の畳み込みブロックで前後の音素文脈を混ぜます。 | [L777](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L777-L798) |
| 　　└ Embedding 58→48 | fp32 表引き | `[1, 48, 53]` | 58 音素を 48 次元のベクトルに変換します。 | [L784](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L784-L791) |
| 　　└ AcBlock ×3 (token) | 48→48, k=5, W8A8 | `[1, 48, 53]` | 音素レートのまま 3 段の 5 タップ畳み込み残差ブロックを通します。 | [L792](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L792-L795) |
| 　└ 長さ展開 + 位置埋め込み | T_x→T_y + pos(88→48) | `[1, 48, 204]` | 各音素のベクトルを d_hat フレーム分だけ複製し、音素の始まり・真ん中・終わりを区別するための位置埋め込みを足します。 | [L817](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L817-L824) |
| 　└ モーラ F0 条件付け (fp) | 3→48 加算 | `[1, 48, 204]` | モーラ F0 の 3 チャネル特徴を 48 次元に広げてフレーム特徴 hf へ直接足し込みます。 | [L843](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L843) |
| 　└ AcBlock ×5 (frame) | 48→48, k=5, W8A8 | `[1, 48, 204]` | フレームレートで 5 段の畳み込みブロックを通し、音素のつながりやフォルマント変化を滑らかに作ります。 | [L846](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L846-L849) |
| 　└ Conv1d 48→40 (c-line) | k=1, bias なし | `[1, 40, 204]` | 48 次元のフレーム特徴を 40 次元の潜在表現 c に圧縮して Decoder へ渡します。 | [L851](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L851) |
| **Decoder Gγ (FSD W512)** | W=76, E=304, K=7, R=12, HEAD=512, 5 blocks, W8A8 | `[1, 513, 204]` | 40ch の潜在表現 c から 5 段の ConvNeXt1d と 512ch 出力ヘッドを通し、複素スペクトルフィルタ Y（mag, cos, sin 計 1539ch）を予測します（1,088,526 パラメータ）。ヘッド幅を 48 → 512 に広げたことで高域の明瞭度や声質再現が大きく向上し、重みは W8A8 量子化により約 1.15 MB に収めています。 | [L857](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L857-L916) |
| 　└ Conv1d 40→76 (inp) | k=3, W8A8 | `[1, 76, 204]` | 40ch の潜在 c を kernel 3 の畳み込みでデコーダ幅 76ch に広げます。 | [L876](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L876) |
| 　└ ConvNeXt1d ×5 + rank-12 | W=76, E=304, k=7 | `[1, 76, 204]` | 7 タップの Depthwise 畳み込みに、元の c から作った条件付けベクトル g を足し、304ch への拡張＋GELU＋圧縮を残差加算するブロックを 5 段重ねます。 | [L878](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L878-L903) |
| 　　└ rank-12 条件付け (cdown→cup) | 40→12→76 | `[1, 76, 204]` | 毎段で元の 40ch 潜在 c を 12ch 経由で 76ch に変換し、特徴が薄れないよう再注入します。 | [L894](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L894-L895) |
| 　　└ DWConv1d(k=7) + g | groups=76 | `[1, 76, 204]` | 各チャネル独立に前後 3 フレームを混ぜ、条件付け g を足します。 | [L897](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L897-L898) |
| 　　└ PW1 76→304 + GELU | k=1, erf近似GELU | `[1, 304, 204]` | 1×1 畳み込みで 4 倍の 304ch に広げ、テーブル近似の高速 GELU を掛けます。 | [L899](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L899-L900) |
| 　　└ PW2 304→76 + γ残差 | h += γ · tw | `[1, 76, 204]` | 304ch を 76ch に戻し、スカラー γ を掛けて元の特徴 h に足します。 | [L901](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L901-L902) |
| 　└ Head hdown 76→512 + GELU | 39,424 params, W8A8 | `[1, 512, 204]` | 76ch の幹出力を 512ch へ大きく広げて GELU を掛け、複雑な倍音・スペクトル構造を表現できるようにします。 | [L908](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L908-L909) |
| 　└ Head hout 512→1539 | 789,507 params → mag/cos/sin | `[1, 513, 204]` | 512ch から周波数 513 ビン分の振幅 mag と位相 (cos, sin) の計 1539 チャネルを出力します。 | [L910](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts.c#L910-L914) |
| **F0 ヘッド (decoder.f0h)** | 76→32 (k=3, GELU) → 2 (k=1), fp32 | `[1, 513, 204]` | Decoder 幹の 76ch 特徴から、各フレームのピッチ（Hz）と有声/無声フラグを予測します（7,394 パラメータ）。後段の倍音励起（正弦波の和）を駆動するための正確なフレーム F0 を得るために必要です。 | [L1116](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts_stream.c#L1116-L1170) |
| 　└ Conv(76→32,k=3)+GELU+Conv(32→2) | fp32, 1フレーム遅延 | `[1, 1, 204]` | 直前 2 フレームをキャッシュしながら 3 タップ畳み込みと GELU・線形射影を行い、ln F0 と有声判定 v を出力します。 | [L1126](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts_stream.c#L1126-L1169) |
| **倍音励起 + 複素フィルタ積** | sin LUT 4096点, xorshift32 雑音, 1024-pt rFFT | `[1, 513, 204]` | F0 ヘッドが出したピッチと有声フラグから「声帯の原音（倍音＋息の雑音）」を波形として合成し、rFFT でスペクトル X に変換したあと、Decoder の複素フィルタ Y と掛け合わせます。周期的な倍音構造を数式で直接与えるため、小型モデルでも金属音や位相の乱れが少なく、ハリのあるクリアな声になります。 | [L1279](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts_stream.c#L1279-L1320) |
| 　└ 閉形式倍音和 + 雑音 (exc_gen_run) | sin LUT×3 + xorshift32 | `[1, 52224]` | 1 サンプルあたり sin テーブル引き 3 回だけでナイキスト周波数までの全倍音和を計算し、無声/息の雑音と混ぜます。 | [L1285](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts_stream.c#L1285-L1307) |
| 　└ 順 rFFT → 複素積 Y·X / 256 | 1024-pt rFFT → 513 bin | `[1, 513, 204]` | 励起波形を 1024 点実 FFT で周波数領域 X に変換し、Decoder が出した声道フィルタ Y と複素乗算します。 | [L1310](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts_stream.c#L1310-L1318) |
| **iSTFT + 軟リミッタ** | n_fft=1024, hop=256, sr=22050 Hz, OLA ring | `[1, 52224]` | 513 ビンの複素スペクトルから 1024 点逆実 FFT と overlap-add で 22.05 kHz の PCM 波形（52,224 サンプル = 2.37 秒）を復元し、軟リミッタでクリップを防ぎます。ストリーミング用リングバッファを使うことで、発話の長さに関わらず一定メモリで順次 PCM を出力できます。 | [L935](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts_stream.c#L935-L963) |
| 　└ nonki_irfft_1024 + OLA | radix-2 irFFT + Hann窓 | `[1, 52224]` | 高速な radix-2 逆実 FFT で時間波形へ戻し、Hann 窓を掛けて 256 サンプルずつ重ね合わせます。 | [L950](https://github.com/kabayan/nonkiTTS/blob/272cd0dbaa17ff5a0098d66baffe49c8b63a57d4/csrc/nonkitts_stream.c#L950-L962) |
