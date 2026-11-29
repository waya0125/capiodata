# トラブルシューティング

## 共通

### デバイスを開けない（`not found or permission denied`）

次のいずれかに該当している可能性があります。

- **Linux**: udev ルールが未適用か、現在のユーザーが `plugdev` グループに入っていないためアクセス権限がありません。[Linux 導入ガイド](INSTALL-LINUX.md)の udev 手順を適用するか、確認用であれば `sudo` を付けて実行します。
- **Windows**: Zadig で WinUSB が割り当てられていないか、対象デバイスを取り違えています。デバイスマネージャーで `Universal Serial Bus devices` 配下に機器が表示されているか確認します。
- **他アプリとの競合**: OBS と CLI を同時に起動するなど、別のプロセスが Interface 0 を占有している場合は片方を終了します。

## GV-MC/TZ (`04bb:0518`)

### `reg 0x0002 = 0x01` のままで `EP 0x82` が `LIBUSB_ERROR_TIMEOUT` になる

`reg 0x0002 = 0x01` は SDRAM 初期化とファームウェア（FW1 / FW2）の転送・内部 CPU 起動が完了して待機状態（IDLE）に入った状態です。映像入力が未接続で同期信号（VSYNC）が来ていない場合や、入力端子が一致していない（コンポジットと S 端子の取り違え）場合はエンコードが始まらずタイムアウトします。

### `cannot open AvFrontUSB.sys` または `invalid AvFrontUSB.sys size`

- 32-bit（`x86`）版ではなく、**64-bit 版（`Driver/x64/AvFrontUSB.sys`、`DriverVer=10/16/2006,6.0.11.0`）** を指定しているか確認してください。ファームウェアのオフセットは x64 版を基準にしています。

## GV-USB2 (`04bb:0532`)

### Windows で音声入力デバイスが消えた

Zadig で複合デバイスの親（Composite Parent）全体や `MI 01`（Audio 側）を WinUSB に置き換えてしまうと、OS 標準の USB Audio ドライバが外れます。[Windows 11 導入ガイド](INSTALL-WINDOWS.md)の「元のドライバへ戻す手順」で一度削除した後、**`MI 00`（Interface 0）のみ**に WinUSB を割り当て直してください。

### 音声デバイスは見えるが無音になる

GV-USB2 の音声 ADC（CS5340）は起動直後に I2S 出力が無効になっている場合があります。OBS プラグインでは `GV-USB2 Enable Audio ADC (I2S)` を有効にし、CLI では既定のまま実行して初期化を通します。

### `TW9910 ChipID(0x00)` が `0xff` になる

STK1150 の GPIO による TW9910 のリセット解除（`0x0002` / `0x0000` bit3）と I2C クロック設定（`0x0202=0x08`）が行われる前は `0xff` が返ります。`probe_gvusb2.py` の最新版、または `capiodata` コア経由で初期化を実行すると応答値が変わります。

## Windows で Zadig の対象を誤って置き換えた場合

マウスやキーボードなど別の機器を WinUSB にしてしまった場合は、別の入力機器を使うかリモート操作でデバイスマネージャーを開き、`Universal Serial Bus devices` 配下の誤った機器を右クリックして「デバイスのアンインストール」（ドライバー削除にチェック）を実行した後、機器を挿し直して復旧します。
