# I-O DATA GV-MC/TZ & GV-USB2 ユーザー空間制御プロトコル仕様書

Windows 11（Zadig + WinUSB / 署名不要・メモリ整合性 HVCI オン対応）および Linux（`libusb-1.0`）向けの OBS Plugin / ユーザー空間キャプチャ実装リファレンス。

---

## 1. GV-MC/TZ (`04bb:0518`)

- **ハードウェア**: YUAN UB660 ベース / Cypress EZ-USB FX2 + NEC μPD6115x（ハードウェア MPEG-2 エンコーダ）
- **USB 構成**: 単一インターフェース（Interface 0, Vendor Specific）、**全エンドポイントが Bulk 転送**
  - `EP 0x01` Bulk OUT (512B)
  - `EP 0x81` Bulk IN (512B)
  - `EP 0x82` Bulk IN (512B) — **アナログ / MPEG-2 エンコーダ出力ストリーム**
  - `EP 0x86` Bulk IN (512B) — DTV / サブストリーム
- **Zadig / Windows 11**: `04bb:0518` は EEPROM から FX2 ファームウェア起動済み（USB 再列挙なし）。Zadig で **WinUSB** を 1 回割り当てれば、`libusb-1.0` だけで Windows 11（HVCI オン）と Linux で同一コードが動作する。

### 1.1 USB Vendor Control コマンド (`bmRequestType = 0x40` OUT / `0xC0` IN)

| `bRequest` | 方向 | `wValue` | `wIndex` | Data | 役割 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `0xA0` | OUT | `0xE600` | `0x0000` | 1B (`1`/`0`) | FX2 CPUCS リセット制御（通常不要） |
| `0xB0` | OUT | `0x0000` | `0x0000` | 4B (`0`) | NEC エンコーダ ソフトリセット |
| `0xB1` | IN | `reg` (16-bit) | `0x0000` | 4B | NEC 8-bit レジスタ Read（**`buf[2]` が値**） |
| `0xB2` | OUT | `reg` (16-bit) | `val8` | 4B (`0`) | NEC 8-bit レジスタ Write |
| `0xB4` | OUT | `reg` (16-bit) | `val16` | 4B (`0`) | NEC 16-bit レジスタ Write（32-bit 時は `reg+2` 上位 → `reg` 下位） |
| `0xC2` | OUT | `0x006C` | `0x0000` | 最大 4096B | NEC メモリ / ファームウェア Block Write |
| `0xD1` | IN | `reg` (16-bit) | `0x0000` | 4B | ボード GPIO / 周辺 Read（**`buf[2]` が値**） |
| `0xD2` | OUT | `reg` (16-bit) | `val8` | 4B (`0`) | ボード GPIO / 周辺 Write |

### 1.2 ファームウェア抽出元（`AvFrontUSB.sys` x64, DriverVer `10/16/2006, 6.0.11.0`）

`.data` セクションのファイルオフセット変換式: `file_offset = VMA - 0x10000`

| データ | VMA | ファイルオフセット | サイズ | 用途 |
| :--- | :--- | :--- | :--- | :--- |
| **FW1** | `0x65F50` | `0x55F50` | `0x1A8C2` (108,738B) | メイン FW（SDRAM `0x000000` へ 4096B 単位で転送） |
| **FW2** | `0x80820` | `0x70820` | `0x2F80` (12,160B) | サブ FW（`0x440000` へ 128B 単位で転送） |
| **初期テーブル** | `0x649D0` | `0x549D0` | 36 エントリ (各 8B: `<HHI`) | `reg=0x0100..0x019c` 32-bit 初期値 |
| **起動後テーブル** | `0x649B0` | `0x549B0` | 3 エントリ | `0x00c0=3`, `0x00c4=0`, `0x00e0=0x1f34` |

### 1.3 初期化〜FW 起動シーケンス（実機検証済み）

1. **ボード GPIO リセット**: `0xD2`: `0x0a=0x96` → `0x0e=0x80` → `0x0a=0x92` → `0x0a=0x96`（各 50ms 待機）
2. **NEC ソフトリセット & SDRAM 初期化 (`0x97f80`)**:
   - `bRequest=0xB0` → 200ms 待機 → `0x1a3=0x05` → 100ms 待機
   - 16-bit 書込: `0xbe=0x0606, 0xbc=0x0a08, 0x76=0x5023, 0x74=0xaa6e, 0x7a=0, 0x78=0x20, 0x7a=0x2000, 0x78=0x04, 0x7a=0x02, 0x78=0x02, 0x7a=0x0b10, 0x78=0x02` → 10ms 待機
   - 16-bit 書込: `0x7a=0x2000, 0x78=0x04, 0x7a=0, 0x78=0x01, 0x7a=0, 0x78=0x01, 0x7a=0x0310, 0x78=0x02, 0x7e=0, 0x7c=0x014e`
   - `0x69=0x01`（SDRAM 有効化）→ `0x649D0` テーブル全 36 件書込
3. **FW1 / FW2 転送 (`0x9abe0`)**:
   - DMA/TS 初期設定（`0x69=1, 0x68=0, 0x42=0xa0, 0x43=0x08, 0x5a=0x80, 0x62=0x80, 0x63=0x04, 0x66=0x80, 0x67=0x06, 0xb2=0x47, 0x1bc=0xb8, 0x1c0=0x10` 等）
   - FW1 を `0x48..0x4a=0, 0x4c..0x4e=words, 0x40=0x80` 設定後 `0xC2` で 4096B 単位転送
   - FW2 を `0x440000` へ 128B 単位転送（`addr >> 7` を `0x48/0x4a`, `len=0x80` を `0x4c/0x4e`, `0x40=0x02`）、続けて `0xC00380` の 256B をゼロクリア
4. **FW 起動 (`0x9af6a..0x9b126`)**:
   - `0x5e=0, 0x5c=0, 0x6a=0, 0x68=0`, `0x1e0 &= 0x0f`, `0x1e1=0x0f`, `0x1e8=0, 0x1ec=0, 0x1e6=0x03, 0x01=0`
   - `0x00=0x01` → 100ms 待機 → エンコード設定（`0x05=0x03, 0x0b=0x80, 0x0c=0x20(CBR)/0x24(VBR), 0x06=bitrate/100000, 0x07=0, 0x0d=0x33, 0x0e=0x41, 0x0f=0x00(48kHz), 0x1d4=0x88, 0x1d5=0x01, 0x1d6=0x02, 0x1d=0x3a, 0x16=0x2a, 0x1f1=0x01, 0x1f4=0x64, 0x1f5=0`）
   - `reg 0x0002` で起動状態確認（`0x01` = IDLE 起動済み、`0x02` = 準備完了）
   - `0x5c` クリア → `0x00=0x01` → `0x649B0` テーブル書込 → フロントエンド有効化（`0x11e=0xfe, 0x120=0x10, board 0x0a &= 0x1f, board 0x0e = (x & 0xfd)|1, 0x1d6=0x3f`）

### 1.4 入力切替（Crossbar: `0x98f50`）

| 入力 | NEC レジスタ設定 |
| :--- | :--- |
| **コンポジット (CVBS)** | `0x11d=0x04`, `0x11f=0x0b`, `0x121=0x20`, `0x122=0x00`, `0x123=0xc0`, `0x11d=0x04` |
| **S端子 (S-Video)** | `0x11d=0x40`, `0x11f=0x0b`, `0x121=0x20`, `0x122=0x00`, `0x123=0xc0`, `0x11d=0x40` |

### 1.5 画質設定（ProcAmp: `0x98c80..0x98ec0`）

32-bit レジスタ `0x0168/0x016a`（初期キャッシュ `[+0x2b0]`）および `0x016c/0x016e`（初期キャッシュ `[+0x2b4]`）の各バイトに格納（初期値: `0x78, 0x8a, 0x80, 0x8d, 0x94`）：
- `0x98c80`: `reg 0x0168` bits `[31:24]`
- `0x98ec0`: `reg 0x0168` bits `[15:8]`
- `0x98d10`: `reg 0x016c` bits `[31:24]`
- `0x98da0`: `reg 0x016c` bits `[23:16]`
- `0x98e30`: `reg 0x016c` bits `[15:8]`

### 1.6 ストリーム開始・停止 (`0x9deb3` / `0x9dc70`)

- **開始**: `0x1e8=0x00` → `0x00=0x03` → `board 0x0a |= 0x40` → **`EP 0x82` から Bulk IN 受信**（MPEG-2 ストリームを FFmpeg / libavcodec でデコードして OBS へ出力）
- **停止**: `board 0x0a &= ~0x40` → `0x00=0x00` → `0x01 &= 0xee` → `0x1ec=0x00` → `0x1e1 &= 0xf5`

---

## 2. GV-USB2 (`04bb:0532`)

- **ハードウェア**: Syntek STK1150 (USB Bridge) + Techwell TW9910 (10-bit Video Decoder, I2C `0x44`) + Cirrus Logic CS5340 (Audio ADC)
- **USB 構成**: 複合デバイス（3 インターフェース）
  - **Interface 0 (`Vendor Specific`)**: 映像用。`EP 0x81` Interrupt IN、`EP 0x82` **Isochronous IN**（Alt 1〜5、最大 `3x1024 = 3072B/microframe`）
  - **Interface 1 / 2 (`Audio`)**: UAC 1.0 (48kHz / 16-bit / 2ch PCM)。OS 標準ドライバ（Windows `usbaudio.sys` / Linux `snd-usb-audio`）をそのまま利用可能
- **Zadig / Windows 11**:
  - 映像側の **`MI_00` (Interface 0) のみ** Zadig で **WinUSB** に差し替える（音声側は標準ドライバのまま維持）。
  - Windows 側で HVCI オンのまま Isochronous 転送を安定させるには、`libusb` ではなく **WinUSB API (`WinUsb_ReadIsochPipeAsap` 等)** を直接叩くのが確実（Linux 側は `libusb` の非同期 Isochronous API）。

### 2.1 USB Vendor Control & I2C アクセス

- **STK1150 Read**: `bmRequestType=0xC0`, `bRequest=0x00`, `wValue=0x0000`, `wIndex=reg`, `len=1`
- **STK1150 Write**: `bmRequestType=0x40`, `bRequest=0x01`, `wValue=val8`, `wIndex=reg`, `len=0`
- **I2C Read (`addr=0x44`)**: `0x0203=(addr<<1)|1` → `0x0208=reg` → `0x0200=0x60` → `0x0201 & 0x01` 待ち → `0x0209` を Read
- **I2C Write (`addr=0x44`)**: `0x0203=(addr<<1)` → `0x0204=reg` → `0x0205=val` → `0x0200=0x05` → `0x0201 & 0x04` 待ち

### 2.2 初期化・入力切替・音声有効化

1. **STK1150 & TW9910 リセット解除**: `0x0002 |= 0x08` → `0x0000` bit3 を 0→1 トグル（20ms）→ 初期レジスタ列（`0x0202=0x08` I2C クロック等）
2. **音声 ADC (CS5340) I2S 有効化**: `0x0002 |= 0x30` → `0x0000 = (x & ~0x30) | 0x10` → `0x0500=0x00` → `0x050c=0x01`
3. **TW9910 初期設定**: `0x06=0x00, 0x03=0xa2, 0x05=0x01, 0x19=0xde, 0x1a=0x0f, 0x1b=0x00, 0x6e=0x28, 0x06=0x80`
4. **入力切替 (`TW9910 reg 0x02`)**:
   - **コンポジット**: `reg 0x02 = (old & 0xc3) | 0x00`
   - **S端子**: `reg 0x02 = (old & 0xc3) | 0x14`
5. **クロッピング & ストリーム開始**:
   - TW9910: `0x07 &= 0x0f`, `0x08=0x13`, `0x09=0xf4`, `0x0a=0x12`, `0x0b=0xd2`
   - STK1150: `0x0100=0xb3`, `0x0103=0x00` → Interface 0 Alt 5 を選択し `EP 0x82` Isochronous 受信開始

### 2.3 Isochronous パケット形式（`EP 0x82`）

各 Isochronous パケット先頭に **4 バイトヘッダ** が付く：
- **`buf[0] & 0x80 != 0`（ステータスパケット / フィールド境界）**:
  - `buf[0] & 0x40 != 0`: 奇数フィールド完了 → 1 フレーム確定（OBS へ `VIDEO_FORMAT_YUY2` 出力）
  - `buf[0] & 0x40 == 0`: 偶数フィールド開始（バッファ書込位置を 1 ライン分 `width * 2` オフセット）
- **`buf[0] & 0x80 == 0`（データパケット）**:
  - `buf[1]` は 0〜63 のシーケンスカウンタ
  - `buf[4..len]` が非圧縮 **YUYV (`YUY2`) インターレース** 画素データ（1 ライン `width * 2` バイトごとに 1 ライン飛ばしで書き込む）

---

## 3. OBS Plugin 実装時の推奨アーキテクチャ

- **共通コアライブラリ (`libiodata_cap`)**:
  - `gvusb2` モジュール: Linux は `libusb` (Async Isoch)、Windows は WinUSB API (`WinUsb_ReadIsochPipeAsap`)
  - `gvmctz` モジュール: Windows / Linux ともに `libusb` (Control + Async Bulk IN `EP 0x82`) + FFmpeg (`libavformat` / `libavcodec`) で MPEG-2 デコード
- **OBS ソースプラグイン (`obs-iodata-capture`)**:
  - ユーザー空間 `.dll` / `.so`（署名不要）
  - 映像は `obs_source_output_video()`（YUY2 / NV12）、GV-MC/TZ の音声は `obs_source_output_audio()`（GV-USB2 の音声は OS 標準オーディオ入力デバイスをそのまま使用可）
  - プロパティ画面で「デバイス選択」「入力切替（コンポジット / S端子）」「GV-MC/TZ 用 `AvFrontUSB.sys` パス指定」を提供
