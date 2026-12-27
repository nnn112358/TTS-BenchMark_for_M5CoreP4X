# 第三者のコード、モデル、音声

各フォルダにある LICENSE と NOTICE が正式な条件です。

| 場所 | 元のリポジトリ | ライセンス | このリポジトリでの主な変更 |
|---|---|---|---|
| `components/saanotts` | [ayutaz/sanoTTS-jp](https://github.com/ayutaz/sanoTTS-jp) | コードは MIT、モデルは [LICENSE-MODEL.md](components/saanotts/LICENSE-MODEL.md) | ESP32-P4 の PIE 処理を追加 |
| `components/nonkitts` | [kabayan/nonkiTTS](https://github.com/kabayan/nonkiTTS) | MIT ([NOTICE](components/nonkitts/NOTICE.md)) | PIE 処理を追加し、作業メモリを合成時だけ確保 |
| `components/chibi` | [simulacra-inc/chibi-tts](https://github.com/simulacra-inc/chibi-tts)、[Chibi-TTS_for_M5CoreP4X](https://github.com/nnn112358/Chibi-TTS_for_M5CoreP4X) | Apache-2.0 | ほかの TTS と同居できるように調整 |
| `components/koyori_nano` | [yossy79/Koyori-TTS-Nano](https://github.com/yossy79/Koyori-TTS-Nano)、[kyoro/Koyori-TTS-Nano](https://github.com/kyoro/Koyori-TTS-Nano) | コードは Apache-2.0、モデルは [Koyori Model License 2.0](components/koyori_nano/LICENSE-model.md) | PIE 処理を追加し、作業メモリを合成時だけ確保。`a34_weights.h` は配列の整列を 4 バイトから 16 バイトに変更 (重みの値は同じ) |
| `components/kana_c_mini` | [kyoro/kana-c-mini](https://github.com/kyoro/kana-c-mini) | MIT ([第三者表示](components/kana_c_mini/THIRD_PARTY_NOTICES.md)) | 名前の衝突を避けるためファイル名などを変更 |
| `components/mame_tts` | [kyoro/mame-tts-esp32](https://github.com/kyoro/mame-tts-esp32)、[shunmoridev/mame-tts](https://github.com/shunmoridev/mame-tts) | Apache-2.0 ([NOTICE](components/mame_tts/NOTICE)) | `q3` レジスタを使わないように変更し、SIMD の有無を切り替え可能にした |
| `components/kome_tts` | [satoru-net/kome-tts](https://github.com/satoru-net/kome-tts) | Apache-2.0 ([NOTICE](components/kome_tts/NOTICE)) | C++ に移植し、8 bit と PIE の処理を追加。漢字の読みは mame-tts の読みモデルで代用 |
| `components/kome_tts_kyoro` | [kyoro/kome-tts-esp32](https://github.com/kyoro/kome-tts-esp32) | Apache-2.0 ([NOTICE](components/kome_tts_kyoro/NOTICE)) | mame-tts と同居できるように調整 |
| `corvelis_bench/third_party/corvelis` | [Corvelis/chibi-tts-esp32](https://github.com/Corvelis/chibi-tts-esp32) | Apache-2.0 ([NOTICE](corvelis_bench/third_party/corvelis/NOTICE)) | なし |

## 生成音声

生成した音声はこのリポジトリに含めていません。計測して作った音声や動画を使うときは、次の条件を確認してください。

- **sanoTTS-jp**: 本ソフトウェアの音声合成には、フリー素材キャラクター「つくよみちゃん」（© 夢前黎）が無料公開している音声データを使用しています。<https://tyc.rei-yumesaki.net/material/corpus/>
  教師モデルは piper-plus で、その学習には LibriTTS-R と CML-TTS (CC BY 4.0)、AISHELL-3 (Apache-2.0) も使われています。音声にもモデルの条件が及びます。必要な表示の全文は [LICENSE-MODEL.md](components/saanotts/LICENSE-MODEL.md) にあります。
- **Koyori-TTS-Nano**: 音声合成：Koyori-TTS。生成音声を素材として配布することは禁止されています。[Koyori Voice Terms](components/koyori_nano/speakers/koyori/NOTICE.md)
- **nonkiTTS**: 声は female2。Irodori-TTS の合成音声で学習したモデルです。
- **chibi-tts**: 声は yamato と mio。Irodori-TTS v4.1-Small の合成音声で学習したモデルです。
- **mame-tts、kome-tts**: chibi-tts を手本に学習したモデルです。
- **chibi-tts-esp32@Corvelis**: 声は「あいろぐ」。Irodori-TTS v5-Small-MF の合成音声で学習したモデルです。
- **Irodori-TTS**: Aratako さんが [MIT ライセンス](https://huggingface.co/Aratako/Irodori-TTS-v4.1-Small)で公開しています。他人へのなりすましや、人を誤解させる目的で使わないよう求めています。
