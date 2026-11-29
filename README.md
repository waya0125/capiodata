# capiodata

I-O DATA 製アナログビデオキャプチャ（**GV-USB2** `04bb:0532` / **GV-MC/TZ** `04bb:0518`）を、カーネルドライバ不要・ユーザー空間で制御するためのクロスプラットフォームライブラリ、CLI、および OBS Studio プラグインです。

Windows 11 ではドライバ署名無効化やコア分離（メモリ整合性）の解除を行わず、**Zadig で WinUSB を割り当てるだけ**で動作させる設計です。Linux でもカーネルモジュールをビルドせず `libusb-1.0` だけで動作します。

## 構成

- `core/`: OBS 非依存の制御ライブラリ（`libcapiodata`）
  - `usb_libusb.c`: Linux 全般 ＋ Windows GV-MC/TZ（Bulk / Control）向け
  - `usb_winusb.c`: Windows GV-USB2（Isochronous）向け WinUSB API 実装
  - `gvusb2.c`: STK1150 + TW9910 制御および YUY2 インターレース復元
  - `gvmctz.c`: NEC μPD6115x 制御・`AvFrontUSB.sys` からの FW 動的抽出・Bulk IN 受信
- `cli/`: 単体検証・FFmpeg / `v4l2loopback` パイプ出力用 CLI（`capiodata-cli`）
- `obs-plugin/`: OBS Studio ソースプラグイン（`capiodata-obs`）
- `udev/99-capiodata.rules`: Linux 向け一般ユーザー権限設定

## ビルド方法

### Linux (Ubuntu / Debian)
```bash
sudo apt install cmake ninja-build libusb-1.0-0-dev
# OBS プラグインもビルドする場合: sudo apt install libobs-dev
cmake -B build -G Ninja
cmake --build build
```

udev ルールを適用すると `sudo` なしで実機にアクセスできます。
```bash
sudo cp udev/99-capiodata.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules && sudo udevadm trigger
```

### Windows 11 (Zadig + WinUSB)
1. **Zadig** を起動し、対象デバイスのドライバを **WinUSB** に差し替える
   - **GV-MC/TZ (`04bb:0518`)**: デバイス本体に WinUSB を適用
   - **GV-USB2 (`04bb:0532`)**: 映像側の **`MI_00` (Interface 0) のみ** に WinUSB を適用（音声側は Windows 標準 USB Audio ドライバのまま維持）
2. CMake でビルド（`libusb-1.0` と OBS SDK を指定）し、生成された `capiodata-obs.dll` を OBS の `obs-plugins/64bit/` に配置

## CLI 使用例

```bash
# GV-USB2 (720x480 YUY2) を ffplay でプレビュー
./build/capiodata-cli --device gvusb2 --input composite --out - | \
  ffplay -f rawvideo -pixel_format yuyv422 -video_size 720x480 -framerate 29.97 -

# GV-MC/TZ (MPEG-2 ストリーム) を ffplay でプレビュー
./build/capiodata-cli --device gvmctz --input composite --fw /path/to/AvFrontUSB.sys --out - | \
  ffplay -
```
