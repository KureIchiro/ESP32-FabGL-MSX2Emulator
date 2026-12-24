# ESP32-FabGL-MSX Emulator (MSX1 / MSX2+)

## Demonstration

[![MSX Emulator on ESP32 - GRADIUS](https://img.youtube.com/vi/d_9KP-l-2iU/0.jpg)](https://www.youtube.com/watch?v=d_9KP-l-2iU)

*MSX1エミュレータ（SCCサウンド対応）で『グラディウス』を動作させている様子をYouTubeでご覧いただけます。*
*Watch GRADIUS running on the MSX1 emulator (with SCC sound) on YouTube.*

[日本語](#japanese) / [English](#english)

---

<a name="japanese"></a>

# 日本語

ESP32とFabGLライブラリを使用したMSXエミュレータです。技術的な説明（スロット構成、画面の設定、ジョイスティックの通信、キーボードの割り当て）は `TECHNICAL.md` にあります。

| スケッチ | 機種 | 画面 |
|---|---|---|
| `MSX/MSX.ino` | MSX1（TMS9918A） | 320×200 |
| `MSX2/MSX2.ino` | MSX2+（ソニー HB-F1XDJ 相当、V9958） | 512×212 |

> **開発・ライセンスに関するご注意**
>
> - ソースコードの殆どはAIで生成し、製作者はそれを切り貼りして構成しています。製作者自身もコードのすべてを完全に理解しているわけではありません。そのため、ソースコードの具体的な仕様やロジックに関する詳細な質問にはお答えいたしかねます。
> - ライセンス関連は各 .ino 冒頭の文章を読み、了承したうえで本ソフトウエアをご使用ください。

### クレジットと謝辞

- **グラフィック/オーディオエンジン**: [Fabrizio Di Vittorio氏](https://github.com/fdivitto/FabGL)による FabGL を使用。
- **Z80 CPUコア**: このシリーズのために書いた z80core（MIT ライセンス、Copyright Kure Ichiro。`z80core.c`・`z80core.h`）。
- **VDPセクション（MSX1）**: David Latham氏のTMS9918Aコアをベースに、Marat Fayzullin氏が調整した実装を改変。
- **FM音源（YM2413）**: 岡崎光考氏の emu2413 を使用。

### 免責事項・注意事項

- 本ソフトウェア内の各コアのライセンスは、FabGL、Marat Fayzullin氏 (fMSX License。MSX1 の VDP セクション)、岡崎光考氏 (emu2413) の各ポリシーに従います。Z80 コア（z80core）は MIT ライセンスです。
- 本プロジェクトには、不具合や最適化不足なコードが含まれる場合があります。
- 本ソフトウェアの使用によって生じたいかなる損害についても、開発者は一切の責任を負いません。

## ビルド設定

- **ボード**: ESP32 Dev Module（TTGO VGA32）。**ESP32 ボードマネージャ**: v2.0.5 (推奨)。**ライブラリ**: FabGL v1.0.9
- **PSRAM**（ON = "Enabled"、OFF = "Disabled"）: PSRAMをONにするとソフトでのエラッタ対策が入り、20%程度速度が低下します。PSRAMをOFFにするとソフトでPSRAMを有効にし、エラッタ対策は入りません。但し、ESP32のリビジョンが3以降でないと不具合が発生するため、それ以外のリビジョンでは起動しなくしてあります。本プロジェクトではPSRAMをONにしても60FPSを達成している為、OFFにするメリットは明確にはありません。
- **Partition Scheme**: MSX1 は "Default 4MB with SPIFFS" 等、MSX2 は "Huge APP" 等
- **キーボード**: 起動メニューの「Keyboard」で、PC のキーボードと MSX の BIOS に合わせて JAPANESE / US ENGLISH / BRAZIL EXPERT（Gradiente Expert）/ BRAZIL HOTBIT（Sharp Hotbit）/ SPANISH / ITALIAN を選びます（ESP32 に保存して次のリセットから使います）。選ぶまでは JAPANESE です。
- **SD カードのピン**: 起動メニューの「SD」で MISO / MOSI のピン番号を選びます（MISO 2・MOSI 12 = TTGO VGA32 など、MISO 35・MOSI 12 = ORANGE ESPer など、MISO 35・MOSI 2 = スイッチサイエンスの FabGL 開発ボードなど。SCLK 14・CS 13 は共通）。ESP32 の中（NVS。全機種共通）に保存し、次のリセットから使います。SD カードが読めないときはピンを選ぶ画面が出ます（キーボードの ←→、Enter = 保存して再起動）。選ぶまでは `.ino` の先頭近くのピン（TTGO VGA32）を使います。FabGL 開発ボードでは 16 → 35、17 → 2 にジャンパしてください。
- **MSX1 の DISK.ROM**: ソニー/フィリップス型（7FF8h〜7FFFh）は `#define DISK_IF_MEMORY_MAPPED` のまま、I/Oポート型（Microsol 等）はこの行をコメントアウト。FDD を使わないときは `#define USE_FDC` をコメントアウト。
- **MSX2+ の画面**: 16:9 のモニタなどは `MSX2.ino` の `MSX2_WIDE_MONITOR` で合わせます（`TECHNICAL.md`）。
- **EmuLauncher**（使うときだけ）: EmuLauncher は[リリース](https://github.com/KureIchiro/ESP32-FabGL-EmuLauncher/releases)にビルド済みのものと全機種分の `.BIN`（アセット）を用意しているので、ビルドしなくても書き込めます（手順は EmuLauncher の README）。自分でビルドするときは、`EmuLauncher` のフォルダの `emu_switch.h` と `partitions.csv` を、スケッチのフォルダにコピーします（`EmuLauncher/README.md`）。

## SDカード

```
/MSX1/MSX.ROM       MSX1 の純正BIOS（32KB、必須。C-BIOS 非対応）
/MSX1/DISK.ROM      ディスクROM（FDD を使うとき）
/MSX1/FMPAC.ROM     FM-PAC の ROM（使うとき）
/MSX1/ROM/          ゲームROM（.rom）、/MSX1/DISK/ ディスクイメージ（.dsk）
/MSX2/MSX2P.ROM, MSX2PEXT.ROM   MSX2+ の BIOS とサブROM（無ければ MSX2.ROM / MSX2EXT.ROM、それも無ければ C-BIOS）
/MSX2/MSX2PMUS.ROM, KNJBASIC.ROM, KANJI.ROM, DISK.ROM, FMPAC.ROM   MSX-MUSIC・漢字BASIC・漢字ROM・ディスクROM・FM-PAC
/MSX2/ROM/          ゲームROM（.rom）、/MSX2/DISK/ ディスクイメージ（.dsk）
```

ROMマッパーは自動判別しません。ファイル名に識別子（半角）を加えてください: Konami `(K)`、Konami SCC（実機どおりのアドレスのみ、MSX2のみ）`(KS)`、Ascii8KB `(A8)` か `(A)`、Ascii16KB `(A16)`、R-TYPE `(R)`、32KB以下はなし。

## 起動メニュー

電源を入れると起動メニューが出ます。↑↓ で項目を選び、Enter で変更・起動します（ポート1のコントローラでも操作できます）。

| 項目 | 内容 |
|---|---|
| Slot1 / Slot2 | カートリッジ（.rom、`<NONE>`、`<SCC>`、`<FM-PAC>`（Slot2のみ）） |
| Disk BIOS | ディスクBIOSの ON / OFF |
| DiskA / DiskB | ドライブ1 / 2 のディスクイメージ |
| Mouse | `NONE` / `PORT 1` / `PORT 2`（PS/2マウスをそのポートのMSXマウスにする） |
| Joy B1〜B3 | マウスのポートのコントローラのボタン1〜3で押すキー |
| Keyboard | キーボードの配列: JAPANESE / US ENGLISH / BRAZIL EXPERT / BRAZIL HOTBIT / SPANISH / ITALIAN（←→ か Enter で変える。ESP32 に保存して次のリセットから使う） |
| SD | SD カードのピン: MISO / MOSI（←→ か Enter で変える。ESP32 に保存して次のリセットから使う） |
| Next | 次に起動する機種（EmuLauncher を使うときだけ）: ←→ で選び、Enter で決める（このとき SD カードに書き、「(NEXT AFTER RESET)」と出る） |
| Run | 起動 |

## 操作（ファンクションキー）

ディスクの入れ替えやステートセーブは、**[F12] で一時停止した状態**で行います。

| キー | MSX1 | MSX2+ |
|---|---|---|
| F12 / Shift + F12 | 一時停止・再開 / リセット | 同じ |
| F9 / Shift + F9 | ドライブ1のディスク入れ替え / SDへ書き戻し | なし |
| F10 / Shift + F10 | SDのステートをPSRAMへ / PSRAMのステートをSDへ（1〜5） | ドライブ1のディスク入れ替え / SDへ書き戻し |
| F11 / Shift + F11 | クイックロード / クイックセーブ（1〜5） | ドライブ2のディスク入れ替え / SDへ書き戻し |
| F8 | PSGをSCCの波形で鳴らす ON / OFF（SCC対応ソフトでは使わない） | 同じ |
| Shift + F8 | スプライトの横の枚数制限を外す / 戻す | 同じ |
| F6 | なし | Z80の速さ Normal → High → Super |

- ディスクの書き戻しにライトプロテクト機能はありません。オリジナルデータは別途保管してください。
- ジョイスティックは、アタリ仕様のジョイスティックをこのシリーズのジョイスティックコンバータでつなぎます（シリアル、IO39）。
- PC につないだコントローラ（USB・Bluetooth）も使えます。このシリーズの PC 用アプリ PadToSerial が、3.3V の USB シリアル変換の TX から IO39 に同じ形式で送ります（送り方は「2 人・3 ボタン」）。
- PC がなくても、Bluetooth のコントローラを使えます。このシリーズの PadToSerialESP32 を別の ESP32 ボードに書き込み、その GPIO25 を IO39 に、GND を GND につなぎます（送り方は「2人3ボタン」）。

---

<a name="english"></a>

# English

MSX emulators for ESP32 using the FabGL library. Technical notes (slot layout, display settings, joystick protocol, keyboard mapping) are in `TECHNICAL.md`.

| Sketch | Machine | Screen |
|---|---|---|
| `MSX/MSX.ino` | MSX1 (TMS9918A) | 320×200 |
| `MSX2/MSX2.ino` | MSX2+ (modelled on Sony HB-F1XDJ, V9958) | 512×212 |

> **Notes on Development and Licensing**
>
> - Most of the code was generated by AI, and the developer has primarily assembled and integrated these parts. The developer does not fully understand every detail of the code. Therefore, we cannot answer technical questions regarding specific logic or internal specifications of the source code.
> - Regarding licensing, please read the text at the beginning of each .ino and agree to the terms before using this software.

### Credits & Acknowledgments

- **Graphics/Audio Engine**: [FabGL](https://github.com/fdivitto/FabGL) by Fabrizio Di Vittorio.
- **Z80 CPU Core**: z80core, written for this collection (MIT License, Copyright Kure Ichiro; `z80core.c` / `z80core.h`).
- **VDP Section (MSX1)**: Based on TMS9918A core by David Latham, with adjustments by Marat Fayzullin.
- **FM Sound (YM2413)**: emu2413 by Mitsutaka Okazaki.

### Important Notes & License

- This project adheres to the licenses of FabGL, Marat Fayzullin (fMSX License; the MSX1 VDP section) and Mitsutaka Okazaki (emu2413). The Z80 core (z80core) is under the MIT License.
- The project may contain bugs or unoptimized code.
- The developer is not responsible for any damage caused by using this software.

## Build Settings

- **Board**: ESP32 Dev Module (TTGO VGA32). **ESP32 Board Manager**: v2.0.5 (Recommended). **Library**: FabGL v1.0.9
- **PSRAM** (ON = "Enabled", OFF = "Disabled"): With PSRAM ON, a software workaround for the chip errata is built in, and the speed drops by about 20%. With PSRAM OFF, the sketch enables PSRAM by itself without the workaround; this needs an ESP32 of chip revision 3 or later, so on other revisions a PSRAM OFF build does not start. This project already reaches 60 FPS with PSRAM ON, so there is no clear benefit in turning it OFF.
- **Partition Scheme**: MSX1: "Default 4MB with SPIFFS" or similar, MSX2: "Huge APP" or similar
- **Keyboard**: with the boot menu item `Keyboard`, choose JAPANESE / US ENGLISH / BRAZIL EXPERT (Gradiente Expert) / BRAZIL HOTBIT (Sharp Hotbit) / SPANISH / ITALIAN to match your PC keyboard and MSX BIOS (kept in the ESP32, used from the next reset). Until one is chosen, JAPANESE is used.
- **SD card pins**: choose MISO / MOSI with the boot menu item `SD` (MISO 2 / MOSI 12 = TTGO VGA32 and similar boards, MISO 35 / MOSI 12 = ORANGE ESPer and similar, MISO 35 / MOSI 2 = Switch Science FabGL board and similar; SCLK 14 and CS 13 on all). The choice is kept in the ESP32 (NVS, shared by all machines) and used from the next reset. If the SD card cannot be read, a pin selection screen appears (keyboard: Left/Right, Enter = save and restart). Until pins are chosen, the pins near the top of the `.ino` are used (TTGO VGA32). On the FabGL board, add jumpers 16 → 35 and 17 → 2.
- **MSX1 DISK.ROM**: Sony/Philips type (7FF8h-7FFFh): keep `#define DISK_IF_MEMORY_MAPPED`; I/O port type (Microsol etc.): comment it out. Without the FDD, comment out `#define USE_FDC`.
- **MSX2+ display**: for 16:9 monitors etc. set `MSX2_WIDE_MONITOR` in `MSX2.ino` (`TECHNICAL.md`).
- **EmuLauncher** (optional): a ready-built EmuLauncher and the `.BIN` files of all machines are provided as assets on the [Releases](https://github.com/KureIchiro/ESP32-FabGL-EmuLauncher/releases) page, so it can be flashed without building (see the EmuLauncher README). To build it yourself, copy `emu_switch.h` and `partitions.csv` from the `EmuLauncher` folder into the sketch folder (see `EmuLauncher/README.md`).

## SD Card

```
/MSX1/MSX.ROM       original MSX1 BIOS (32KB, required; C-BIOS is not supported)
/MSX1/DISK.ROM      disk ROM (for the FDD)
/MSX1/FMPAC.ROM     FM-PAC ROM (optional)
/MSX1/ROM/          game ROMs (.rom), /MSX1/DISK/ disk images (.dsk)
/MSX2/MSX2P.ROM, MSX2PEXT.ROM   MSX2+ BIOS and sub-ROM (else MSX2.ROM / MSX2EXT.ROM, else C-BIOS)
/MSX2/MSX2PMUS.ROM, KNJBASIC.ROM, KANJI.ROM, DISK.ROM, FMPAC.ROM   MSX-MUSIC, Kanji BASIC, kanji ROM, disk ROM, FM-PAC
/MSX2/ROM/          game ROMs (.rom), /MSX2/DISK/ disk images (.dsk)
```

ROM mappers are not detected automatically. Add a tag to the file name: Konami `(K)`, Konami SCC (real addresses only, MSX2 only) `(KS)`, Ascii8KB `(A8)` or `(A)`, Ascii16KB `(A16)`, R-TYPE `(R)`, 32KB or smaller: none.

## Boot Menu

At power-on the boot menu appears. Up/Down = select, Enter = change / start (the port 1 controller works too).

| Item | Description |
|---|---|
| Slot1 / Slot2 | Cartridge (.rom, `<NONE>`, `<SCC>`, `<FM-PAC>` (Slot2 only)) |
| Disk BIOS | Disk BIOS on / off |
| DiskA / DiskB | Disk image in drive 1 / 2 |
| Mouse | `NONE` / `PORT 1` / `PORT 2` (a PS/2 mouse as the MSX mouse on that port) |
| Joy B1-B3 | Keys pressed by buttons 1-3 of the controller on the mouse port |
| Keyboard | Keyboard layout: JAPANESE / US ENGLISH / BRAZIL EXPERT / BRAZIL HOTBIT / SPANISH / ITALIAN (Left/Right or Enter changes it; kept in the ESP32 and used from the next reset) |
| SD | SD card pins: MISO / MOSI (Left/Right or Enter changes it; kept in the ESP32 and used from the next reset) |
| Next | Machine to start next (EmuLauncher only): Left/Right = choose, Enter = decide (written to the SD card, shown as "(NEXT AFTER RESET)") |
| Run | Start |

## Function Keys

Disk swapping and state saving are done while the emulator is **paused** (press [F12]).

| Key | MSX1 | MSX2+ |
|---|---|---|
| F12 / Shift + F12 | Pause / resume / reset | Same |
| F9 / Shift + F9 | Swap the drive 1 disk / write it back to SD | None |
| F10 / Shift + F10 | State SD → PSRAM / PSRAM → SD (1-5) | Swap the drive 1 disk / write it back to SD |
| F11 / Shift + F11 | Quick load / quick save (1-5) | Swap the drive 2 disk / write it back to SD |
| F8 | PSG with SCC waveforms on / off (not with SCC games) | Same |
| Shift + F8 | Horizontal sprite limit off / on | Same |
| F6 | None | Z80 speed Normal → High → Super |

- Writing disks back has no write protection. Keep backups of your original data.
- Joysticks: Atari-type joysticks through the joystick converter of this collection (serial, IO39).
- Controllers connected to a PC (USB / Bluetooth) also work: PadToSerial, the PC app of this collection, sends them in the same format from the TX of a 3.3 V USB-serial adapter to IO39 (mode: 2 players, 3 buttons).
- Bluetooth controllers also work without a PC: write PadToSerialESP32, also part of this collection, to a separate ESP32 board and connect its GPIO25 to IO39 and GND to GND (mode: 2 players, 3 buttons).
