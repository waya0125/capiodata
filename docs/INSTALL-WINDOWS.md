# Windows 11 導入ガイド

Windows 11 でドライバ署名の強制やコア分離（メモリ整合性）を無効化せず、Zadig で Microsoft 純正の **WinUSB** を割り当てて使用する手順です。

## 事前準備

1. **Zadig** を入手します（[zadig.akeo.ie](https://zadig.akeo.ie/)）。
2. **GV-MC/TZ を使う場合のみ**、I-O DATA 公式の `gvmctz101.exe` を 7-Zip などで展開し、`Driver/x64/AvFrontUSB.sys` を任意のフォルダに保存します。
3. ビルド済みのバイナリを GitHub Actions の Artifact（`capiodata-windows-x86_64`）から取得するか、MSYS2 UCRT64 でビルドします。

## Zadig による WinUSB 割り当て手順

> **注意**: Zadig で `List All Devices` を有効にすると、マウス・キーボード・内蔵 USB ハブなども一覧に表示されます。誤って別の機器に WinUSB を適用すると操作不能になるため、**USB ID（VID / PID）を必ず確認してから**実行してください。

### GV-MC/TZ (`04bb:0518`) の場合

1. GV-MC/TZ を PC に接続し、Zadig を起動します。
2. メニューの `Options` → `List All Devices` にチェックを入れます。
3. ドロップダウンから **USB ID が `04BB 0518`** のデバイスを選択します。
4. 変換先ドライバ（右側の欄）を **`WinUSB`** に合わせ、`Install Driver`（または `Replace Driver`）を実行します。

GV-MC/TZ は単一インターフェースかつ Bulk 転送のみのため、この設定だけで `libusb-1.0` から制御できます。

### GV-USB2 (`04bb:0532`) の場合

GV-USB2 は映像（Interface 0）と音声（Interface 1 / 2、USB Audio Class）を持つ複合デバイスです。音声は Windows 標準の USB Audio ドライバをそのまま使用するため、**映像インターフェースのみ**を WinUSB に差し替えます。

1. GV-USB2 を PC に接続し、Zadig を起動します。
2. `Options` → `List All Devices` にチェックを入れます。`Options` → `Ignore Hubs or Composite Parents` は**オンのまま**にします。
3. ドロップダウンから **USB ID が `04BB 0532` かつ `MI 00`（Interface 0）** の項目を選択します。
   - `MI 01`（音声側）は変更しないでください。
4. 変換先ドライバを **`WinUSB`** に合わせ、`Replace Driver`（または `Install Driver`）を実行します。

## 元のドライバへ戻す手順

Zadig で割り当てた WinUSB を解除して公式ドライバへ戻す場合は、次の手順で行います。

1. デバイスマネージャーを開き、`Universal Serial Bus devices` 配下の対象デバイスを右クリックします。
2. 「デバイスのアンインストール」を選択し、「このデバイスのドライバーを削除しようとしました」にチェックを入れて削除します。
3. USB ケーブルを抜き差しするか、公式インストーラーを再実行します。

## ソースからビルドする場合（MSYS2 UCRT64）

MSYS2 の UCRT64 シェルで依存パッケージを導入し、CMake でビルドします。

```bash
pacman -S --needed \
  mingw-w64-ucrt-x86_64-gcc \
  mingw-w64-ucrt-x86_64-cmake \
  mingw-w64-ucrt-x86_64-ninja \
  mingw-w64-ucrt-x86_64-pkgconf \
  mingw-w64-ucrt-x86_64-libusb \
  mingw-w64-ucrt-x86_64-ffmpeg

cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_OBS_PLUGIN=OFF
cmake --build build
```

別 PC へ `capiodata-cli.exe` を持ち運ぶ場合は、依存する `/ucrt64/bin/*.dll`（`libusb-1.0.dll`・FFmpeg 関連 DLL など）を同じフォルダに配置します。GitHub Actions の `capiodata-windows-x86_64` には、これらをまとめた `dist/` フォルダが含まれます。
