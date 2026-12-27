# chibi-tts-esp32@Corvelis の計測用ファームウェア

[Corvelis/chibi-tts-esp32](https://github.com/Corvelis/chibi-tts-esp32) は Flash と PSRAM を多く使うため、ほかの TTS とは別のファームウェアで測ります。

`work/` に置くモデルは含まれていません。本家の手順で `python tools/prepare.py` を実行し、できた `work/` から次のファイルをここの `work/` に写してください。

```
decoder.bin  layout.h  model.lzma  phase.inc  voice.h  yomi.bin  p4/yomi_layout.h
```

```bash
idf.py build
idf.py -p /dev/ttyACM0 flash
python -m esptool --chip esp32p4 -p /dev/ttyACM0 write_flash 0x520000 work/yomi.bin

# リポジトリの直下で
uv run --no-project --with numpy python tools/lan_bench.py --ip <CoreP4X-IP> --firmware corvelis
```
