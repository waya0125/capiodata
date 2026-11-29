# capiodata

I-O DATA 製アナログビデオキャプチャ（**GV-USB2** / **GV-MC/TZ**）をカーネルドライバなしで制御するためのユーザー空間ライブラリ、CLI、および OBS Studio プラグインです。

Windows 11 ではドライバ署名の無効化やコア分離（メモリ整合性 / HVCI）の解除を行わず、**Zadig で Microsoft 純正の WinUSB を割り当てる**構成で動作します。Linux でもカーネルモジュールをビルドせず、`libusb-1.0` のみで動作します。

## 対応機種と検証状況

| 機種 | USB VID:PID | 転送方式 | 実機での確認状況 |
| :--- | :--- | :--- | :--- |
| **GV-USB2** | `04bb:0532` | Control + Isochronous IN (`EP 0x82`)<br>音声は UAC 1.0 標準ドライバ | STK1150 初期化・I2C 経由での TW9910 応答まで確認済み<br>映像入力を使った描画確認は未実施 |
| **GV-MC/TZ** | `04bb:0518` | Control + Bulk IN (`EP 0x82`)<br>ハードウェア MPEG-2 エンコーダ | ボードリセット・SDRAM 初期化・FW1/FW2 転送・エンコーダ FW 起動（`reg 0x0002 = 0x01`）まで確認済み<br>映像入力を使ったストリーム描画確認は未実施 |

## ドキュメント

導入手順と詳しい使い方は `docs/` に分けています。

- [Windows 11 導入ガイド（Zadig / WinUSB・ファームウェア準備）](docs/INSTALL-WINDOWS.md)
- [Linux 導入ガイド（ビルド・udev 設定・OBS プラグイン配置）](docs/INSTALL-LINUX.md)
- [使い方（CLI・OBS プラグイン・疎通テスト）](docs/USAGE.md)
- [トラブルシューティング](docs/TROUBLESHOOTING.md)
- [USB プロトコル・ハードウェア解析仕様](docs/PROTOCOL.md)

## リポジトリ構成

```text
capiodata/
├── core/         # OBS 非依存の制御ライブラリ (libcapiodata)
├── cli/          # スタンドアロン CLI (capiodata-cli) と Python 疎通プローブ
├── obs-plugin/   # OBS Studio ソースプラグイン (capiodata-obs)
├── udev/         # Linux 一般ユーザー権限用 udev ルール
└── docs/         # 導入ガイド・使い方・プロトコル仕様書
```

## 注意事項・免責

- GV-MC/TZ の動作には、公式ドライバパッケージ（`gvmctz101.exe`）に含まれる `AvFrontUSB.sys`（x64 版）が必要です。ファームウェア本体はこのリポジトリには含めず、利用者が手元の `AvFrontUSB.sys` を指定して実行時に抽出する方式をとっています。
- 非公式の解析実装のため、本ソフトウェアの使用によって生じた損害については責任を負いません。
