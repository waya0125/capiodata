# 使い方

`capiodata` は OBS Studio プラグイン、スタンドアロン CLI、および Python 疎通プローブスクリプトの 3 通りの使い方ができます。

## 1. OBS Studio プラグイン

1. OBS Studio の「ソース」一覧から「＋」を押し、`I-O DATA Capture (GV-USB2 / GV-MC/TZ)` を追加します。
2. プロパティ画面で対象機器に合わせて項目を設定します。

| 項目名 | 設定キー | 既定値 | 説明 |
| :--- | :--- | :--- | :--- |
| Device | `device_type` | Auto | 使用する機器（`Auto` / `GV-USB2` / `GV-MC/TZ`） |
| Video Input | `input_type` | Composite (RCA) | 入力端子（`Composite (RCA)` / `S-Video`） |
| AvFrontUSB.sys (GV-MC/TZ only) | `fw_sys_path` | 空 | GV-MC/TZ 使用時のみ必須。x64 版 `AvFrontUSB.sys` のファイルパス |
| GV-MC/TZ Bitrate (kbps) | `bitrate_kbps` | `6000` | GV-MC/TZ のエンコード目標ビットレート（1500〜15000） |
| GV-USB2 Enable Audio ADC (I2S) | `enable_audio_adc` | 有効 | GV-USB2 の CS5340 音声 ADC を有効化する設定 |

### 音声の扱い

- **GV-MC/TZ**: ハードウェア MPEG-2 ストリームに含まれる音声を FFmpeg でデコードし、同じ OBS ソースから 48kHz / 16-bit / 2ch PCM として出力します。
- **GV-USB2**: 音声は OS 標準の USB Audio デバイス（Windows は `usbaudio.sys`、Linux は `snd-usb-audio`）として認識されるため、OBS 側で「音声入力キャプチャ」ソースを別途追加して選択します。

## 2. スタンドアロン CLI (`capiodata-cli`)

### オプション一覧

| オプション | 既定値 | 説明 |
| :--- | :--- | :--- |
| `--device auto\|gvusb2\|gvmctz` | `auto` | 使用する機器を指定 |
| `--input composite\|svideo` | `composite` | 映像入力端子を指定 |
| `--fw <path>` | なし | GV-MC/TZ 用 `AvFrontUSB.sys` のパス（GV-MC/TZ 使用時は必須） |
| `--bitrate <kbps>` | `6000` | GV-MC/TZ の目標ビットレート（kbps） |
| `--out -\|<file>` | なし（破棄） | 出力先。`-` で標準出力へ書き出し |

### 実行例

GV-USB2 の映像（720x480 YUY2）を `ffplay` でプレビューする例：

```bash
./build/capiodata-cli --device gvusb2 --input composite --out - | \
  ffplay -f rawvideo -pixel_format yuyv422 -video_size 720x480 -framerate 29.97 -
```

GV-MC/TZ の生 MPEG-2 ストリーム（`-DENABLE_FFMPEG=OFF` ビルド時）を `ffplay` で再生する例：

```bash
./build/capiodata-cli --device gvmctz --input composite --fw ./fw/AvFrontUSB.sys --out - | \
  ffplay -
```

## 3. 疎通プローブスクリプト（映像ソースなしでの動作確認）

`cli/probe_gvusb2.py` と `cli/probe_gvmctz.py` は Python 標準の `ctypes` から `libusb-1.0` を直接呼び出すため、ビルドなしで USB 疎通を確認できます。

```bash
# GV-USB2: STK1150 初期化と TW9910 I2C 応答の確認
python3 cli/probe_gvusb2.py

# GV-MC/TZ: レジスタ読み出しのみ
python3 cli/probe_gvmctz.py

# GV-MC/TZ: ファームウェア転送・起動確認・EP 0x82 Bulk 受信テスト
python3 cli/probe_gvmctz.py --load-fw ./fw/AvFrontUSB.sys --stream
```

Linux で udev ルールを未適用の場合は、先頭に `sudo` を付けて実行します。
