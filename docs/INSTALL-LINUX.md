# Linux 導入ガイド

Ubuntu / Debian 環境で `capiodata`（CLI・OBS プラグイン）をビルドし、一般ユーザー権限で使用するための手順です。カーネルモジュールの導入は不要です。

## 1. 依存パッケージのインストール

```bash
sudo apt update
sudo apt install -y \
  cmake ninja-build pkg-config \
  libusb-1.0-0-dev \
  libavformat-dev libavcodec-dev libavutil-dev \
  libswscale-dev libswresample-dev \
  libobs-dev
```

- CLI のみビルドし、OBS プラグインが不要な場合は `libobs-dev` を省けます。
- FFmpeg デコードを無効化して生ストリーム出力のみで使う場合は、FFmpeg 系の `-dev` パッケージを省き、CMake に `-DENABLE_FFMPEG=OFF` を渡します。

## 2. ビルド

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

成功すると `build/` に以下が生成されます。

- `build/capiodata-cli`: スタンドアロン CLI
- `build/capiodata-obs.so`: OBS Studio ソースプラグイン（`libobs-dev` 導入時）
- `build/libcapiodata.a`: コア静的ライブラリ

## 3. udev ルールの適用（推奨）

既定では USB デバイスノードが `root` 権限になるため、`udev/99-capiodata.rules` を配置して `plugdev` グループからアクセスできるようにします。

```bash
sudo cp udev/99-capiodata.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules
sudo udevadm trigger
```

現在のユーザーが `plugdev` グループに入っていない場合は `sudo usermod -aG plugdev $USER` を実行し、再ログインします。

## 4. OBS Studio プラグインの配置

```bash
mkdir -p ~/.config/obs-studio/plugins/capiodata/bin/64bit
cp build/capiodata-obs.so ~/.config/obs-studio/plugins/capiodata/bin/64bit/
```

配置後、OBS Studio を再起動すると、ソース追加メニューに `I-O DATA Capture (GV-USB2 / GV-MC/TZ)` が表示されます。

## 5. GV-MC/TZ 用ファームウェアの準備

GV-MC/TZ を使う場合は、公式ドライバ（`gvmctz101.exe`）から `AvFrontUSB.sys` を取り出します。

```bash
7z e gvmctz101.exe "Driver/x64/AvFrontUSB.sys" -o./fw/
```

取り出した `AvFrontUSB.sys` のパスを CLI の `--fw` オプションまたは OBS プラグインのプロパティで指定します。

## 補足：OBS 以外のアプリで `/dev/video*` として使う場合

VLC やブラウザなど V4L2 デバイスを要求するアプリで使いたい場合は、Linux 標準の `v4l2loopback` で仮想カメラを作成し、`capiodata-cli` の標準出力を `ffmpeg` 経由で流し込む構成が利用できます。
