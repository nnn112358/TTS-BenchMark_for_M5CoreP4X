# sanoTTS-jp@ayutaz

辞書で読み、小さな畳み込みだけで音を作る。SRAM が一番少ない。

[一覧に戻る](README.md) ・ [ayutaz/sanoTTS-jp](https://github.com/ayutaz/sanoTTS-jp) ・ [測定結果](../REPORT.md)

![sanoTTS-jp@ayutaz の構成](svg/sanotts_jp.svg)

## 段ごとの作り

| 段 | 方式 | 内容 |
| --- | --- | --- |
| **漢字を読む** | 辞書 13.5 万語 | 2.87 MB の辞書を引き、Open JTalk の規則で読みを決める。 |
| **アクセント** | 規則 | Open JTalk の規則で決め、アクセントの記号を音素の並びに混ぜる。 |
| **音素の特徴** | 畳み込み 3 層 | 幅 48、カーネル 5。 |
| **長さ** | 畳み込み 3 層 | 幅 32。エンコーダとは別の 3.3 万パラメータのモデル。 |
| **高さと音色** | 畳み込み 5＋5 層 | フレームに並べてから 5 層で 40 個の値にし、デコーダ 5 層（幅 76）で振幅と位相を出す。声の高さを表す値は持たない。 |
| **波形にする** | iSTFT | NN が出した 513 本の振幅と位相を、そのまま逆変換する。 |
| **出力** | できた分から | 少しずつ計算して渡す。 |

音色を決める計算はフレームごとです。1 秒に 86 回です。重みの形式は INT8、サンプリング周波数は 22.05 kHz です。

## 処理の流れ

「形」は、例文「今日は良い天気ですね。」を PC で合成したときの出力の大きさです。リンク先は、調べたときのコミットのコードです。

この節は ESP32 用の C ではなく、同じ計算をする PyTorch 版を追っています。漢字の読み取りは含まず、音素から始まります。

### sanoTTS-jp 推論（synthesize_student.py）

| 処理 | 大きさ・設定 | 形 | していること | コード |
| --- | --- | --- | --- | --- |
| **Duration Dα** | V=57, w=32, k=5, 3 blocks | `[1, 53]` | 日本語 57 音素（アクセント記号を含む）の列から、各音素を何フレーム伸ばすか（対数継続長）を予測します。わずか 32,964 パラメータです。マイコン上でリアルタイムに動かすため、VITS の確率的継続長予測器を小さな決定論的 Conv ネットへ蒸留しています。 | [L43](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L43-L46) |
| 　└ nn.Embedding 57→32 |  | `[1, 32, 53]` | 57 種類の音素 ID を 32 次元のベクトルに置き換え、[b, 32, T_x] に転置します。日本語の音素閉包 57 個に絞ることで埋め込み表の flash を節約しています。 | [L44](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L44) |
| 　└ DurBlock (k=5) | 32 → 32ch, LayerScale | `[1, 32, 53]` | kernel 5 の畳み込み 2 層 + ReLU + LayerNorm + LayerScale の残差ブロックを 3 回繰り返します。前後の音素やアクセント記号（上昇・下降核・句境界）を見て自然な長さを決めます。 | [L32](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L32-L35) |
| 　　└ Conv1d→ReLU→Conv1d | k=5 × 2 | `[1, 32, 53]` | kernel 5 の 1D 畳み込みを 2 層重ね、間に ReLU を挟みます。前後 2 音素ずつの文脈を混ぜ合わせます。 | [L33](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L33) |
| 　　└ LayerNorm |  | `[1, 32, 53]` | チャネル方向に LayerNorm を掛けて値のスケールを整えます。小さいモデルでも学習を安定させるためです。 | [L34](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L34) |
| 　　└ x + γ·h |  | `[1, 32, 53]` | 学習係数 gamma（LayerScale）を掛けて元の入力に足します。残差の寄与を滑らかに調整します。 | [L35](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L35) |
| 　└ Conv1d 32→1 |  | `[1, 53]` | 32ch を 1ch に縮め、音素ごとの対数継続長 log_d を出力します。 | [L46](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L46) |
| **継続長スケール & 丸め** | s_v=1.2187, [1, 80] | `[1, 53]` | exp(log_d) にキャリブレーション係数 s_v=1.2187 を掛けて四捨五入し、1〜80 フレームに収めます。教師の総発話長と一致するようにスケールを補正し、極端な長さを防ぎます。 | [L85](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/scripts/synthesize_student.py#L85-L86) |
| **Acoustic Aβ** | V=57, w=48, P=88, cdim=40, token=3, frame=5 | `[1, 40, 107]` | 音素列と継続長から、フレームレート（86.13 fps）の 40 次元潜在表現 c（c-line）を生成します（194,736 パラメータ）。教師の 192ch 潜在 z をそのまま予測する代わりに、40ch に圧縮した契約インターフェース c を予測することで大幅に軽量化しています。 | [L66](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L66-L76) |
| 　└ nn.Embedding 57→48 |  | `[1, 48, 53]` | 57 音素を 48 次元のベクトルに埋め込みます。 | [L67](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L67) |
| 　└ AcBlock (k=5) | 48 → 48ch | `[1, 48, 53]` | 音素レート（3 層）とフレームレート（5 層）の共通残差ブロック（kernel 5, 48ch）です。展開前のトークン段で前後音素の文脈とアクセントを混ぜ、展開後のフレーム段で時間変化を滑らかにします。 | [L54](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L54-L56) |
| 　　└ Conv1d→ReLU→Conv1d | k=5 × 2 | `[1, 48, 53]` | kernel 5 の畳み込み 2 層 + ReLU です。 | [L55](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L55) |
| 　　└ x + LayerNorm(h) |  | `[1, 48, 53]` | チャネル方向の LayerNorm を掛けて元の入力に足します。 | [L56](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L56) |
| 　└ repeat_interleave | T_x → T_y | `[1, 48, 107]` | 各音素ベクトルを継続長 d フレームぶん繰り返してフレーム列（長さ T_y）に展開します。パラメータ 0 の Length Regulator です。 | [L69](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L69) |
| 　└ 音素内位置 + pos | P=88 → 48ch | `[1, 48, 107]` | 各音素の中で何フレーム目か（0, 1, 2, …）を 88 エントリの位置埋め込みで引き、展開後の特徴に足します。同じ音素からコピーされたフレームに「始まり・途中・終わり」の区別を与えます。 | [L72](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L72-L74) |
| 　└ AcBlock (k=5) | 48 → 48ch | `[1, 48, 107]` | 音素レート（3 層）とフレームレート（5 層）の共通残差ブロック（kernel 5, 48ch）です。展開前のトークン段で前後音素の文脈とアクセントを混ぜ、展開後のフレーム段で時間変化を滑らかにします。 | [L54](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L54-L56) |
| 　　└ Conv1d→ReLU→Conv1d | k=5 × 2 | `[1, 48, 107]` | kernel 5 の畳み込み 2 層 + ReLU です。 | [L55](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L55) |
| 　　└ x + LayerNorm(h) |  | `[1, 48, 107]` | チャネル方向の LayerNorm を掛けて元の入力に足します。 | [L56](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L56) |
| 　└ Conv1d 48→40 | 1×1, bias=False | `[1, 40, 107]` | 48ch から 40ch の潜在インターフェース c へ 1×1 畳み込みで射影します。後段の FSD デコーダに渡すコンパクトな中間表現です。 | [L76](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L76) |
| **Decoder Gγ (FSD)** | W=76, E=304, K=7, R=12, CIN=40, r=48, 5 blocks | `[1, 513, 107]` | 40ch の潜在表現 c から、5 層の ConvNeXt1d + rank-12 FiLM と低ランク出力ヘッドで 513 振幅 + 1026 位相を予測します（331,308 パラメータ）。波形サンプル単位の転置畳み込みを廃止し、すべてフレームレート（86.13 fps）で計算してから iSTFT で一気に 256 倍へ戻すことで、ESP32-S3 でのリアルタイム動作を実現しています。 | [L90](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L90-L97) |
| 　└ Conv1d 40→76 | k=3 | `[1, 76, 107]` | 40ch の潜在 c をデコーダ幅 76ch へ kernel 3 で広げます。 | [L91](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L91) |
| 　└ FSD ConvNeXt1d + FiLM | dw k=7, pw 76→304→76, rank-12 | `[1, 76, 107]` | Depthwise Conv1d (k=7) + rank-12 FiLM + 4 倍拡張 Pointwise MLP (76→304→76, GELU) + LayerScale の 5 層です。全層に元の潜在 c から低ランク条件を注入することで、少ないチャネル幅でも音色と倍音構造を保ちます。 | [L92](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L92-L94) |
| 　　└ rank-12 FiLM | 40→12→76 | `[1, 76, 107]` | 元の 40ch 潜在 c を rank-12 に圧縮してから 76ch へ戻し、各層の条件ベクトルを作ります。直接 40→76 を 5 層分持つよりパラメータを大幅に節約できます。 | [L93](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L93) |
| 　　└ dw + pw1 + GELU + pw2 |  | `[1, 76, 107]` | Depthwise 畳み込みに FiLM 条件を足し、76→304→76 の Pointwise MLP と GELU を通して LayerScale 付きで残差加算します。 | [L94](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L94) |
| 　└ 低ランク出力ヘッド | 76 → 48 → 1539 | `[1, 1539, 107]` | 76ch → rank-48 → 1539ch（513×3）の 2 段 1×1 畳み込みです。76→1539 を直接つなぐと 11.7 万パラメータになりますが、rank-48 を挟むことで約 7.7 万に抑えています。 | [L95](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L95) |
| 　└ mag / cos / sin 分割 |  | `[1, 513, 107]` | 1539ch を 513 帯域の振幅 mag・位相 cos・位相 sin に 3 等分します。 | [L96](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L96) |
| **Decoder.istft** | n_fft=1024, hop=256 | `[27392]` | 予測した振幅と cos/sin から複素スペクトログラムを組み、iSTFT で 22.05 kHz PCM 波形（256·T_y サンプル）に戻します。学習パラメータ 0 の逆フーリエ変換で一気に 256 倍アップサンプルするため、マイコン上で極めて高速です。 | [L99](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L99-L115) |
| 　└ torch.complex |  | `[1, 513, 107]` | mag * cos を実部、mag * sin を虚部にした複素スペクトログラムを作ります。 | [L111](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L111) |
| 　└ torch.istft |  | `[1, 27392]` | Hann 窓（n_fft=1024）・hop 256 の逆 STFT で 256·T_y サンプルの波形を復元します。length=T*256 を明示して教師のフレーム規約と厳密に一致させています。 | [L113](https://github.com/ayutaz/sanoTTS-jp/blob/79fd28f71208ec9df6b80df024aded70b2f42abd/src/saanotts_jp/_param_reference.py#L113-L115) |
