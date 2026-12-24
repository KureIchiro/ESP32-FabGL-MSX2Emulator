# ESP32-FabGL-MSX Emulator: technical notes / 技術的な説明

[日本語](#japanese) / [English](#english)

<a name="japanese"></a>

# 日本語

## システム構成

### MSX1

- **スロット構成**
   - Slot 0: メインBIOS
   - Slot 1: カートリッジ1（ゲームROM / SCC / なし）
   - Slot 2: カートリッジ2（ゲームROM / SCC / FM-PAC / なし）
   - Slot 3: RAM (64KB)
   - ディスクBIOS（DISK.ROM）は空いているスロット（2 → 1 の順）に入ります。スロット1・2の両方を使っているときだけ、スロット3を拡張スロットにして 3-1 に入れます（3-0 は RAM）。
- **音源**: PSG、SCC（コナミのSCCカートリッジ、ROMの無いSCCカートリッジ）、FM-PAC（YM2413）

### MSX2+

- **スロット構成**（HB-F1XDJ に準じる）
   - 0-0: BIOS + BASIC / 0-2: MSX-MUSIC（内蔵）
   - 1: カートリッジA / 2: カートリッジB（FM-PAC を選ぶと内蔵MSX-MUSICの代わりにここに入ります）
   - 3-0: RAM（メモリマッパー）/ 3-1: サブROM・漢字BASIC / 3-2: ディスクROM
- **音源**: PSG、SCC、MSX-MUSIC / FM-PAC（YM2413）

## 動かし方（MSX1）

- Z80 は、プログラムカウンタをメモリのポインタで持ち、IRAM で実行します。メモリは 1KB ごとの表で引き、表はスロットやバンクの切り替えがあったときに、変わったページだけ書き換えます。
- 画面は、フレームごとに 192 ライン目で、そのときの VRAM から全体を描きます（コア0）。1 文字 8 ドットずつ表を引いて組み立て、VGA のフレームバッファに直接書きます。スプライトのあるラインは行バッファで重ねてから写します。5枚目のスプライトと衝突も、描きながら調べます。
- コア1 は音とキーボード・マウスを受け持ちます。

## 動かし方（MSX2+）

- Z80 は、プログラムカウンタをメモリのポインタで持ち、IRAM で実行します。メモリは 8KB ごとの表で引きます。
- 画面は 1 ラインずつ VGA のフレームバッファに直接描きます（コア0）。ラインを描く準備（画面モード・スクロール・スプライトなど）は、画面に関係するレジスタかパレットが変わったときだけやり直します。VDP のコマンドは、CPU が VDP を読み書きするときと 1 ラインごとに、その時刻まで進めます。
- コア1 は音とキーボード・マウスを受け持ちます。

## 起動メニューの補足

起動メニューとファイル選択は、ポート1のコントローラ（アタリ仕様 → シリアル変換器の1P）でも操作できます：↑↓ = 選択（押し続けると連続）、←→ = 1画面送り、ボタン1 = 決定（Enter）、ボタン2 = 取り消し（ESC）。

- **Disk BIOS の既定**: ゲームROMだけで起動するときは自動で OFF になります（ワークエリアを取られて動かないゲームがあるため）。ディスクを入れたとき、ROMを挿さないとき（BASIC）は ON です。Enter で切り替えると以後は自動で変わりません。
- **`<SCC>`**: ROMの無いSCCカートリッジです。『SDスナッチャー』などサウンドカートリッジを使うソフト向けです（SCCのみ。RAMはありません）。
- **FM-PAC の SRAM**: 書き込みが止まって2秒たつと SD の `/MSX1/FMPAC.PAC`・`/MSX2/FMPAC.PAC` に自動で保存し、次の起動で読み込みます（openMSX などと同じ形式）。
- **マウス**: TTGO VGA32 の2つめの PS/2 端子につないだマウスを、選んだジョイスティックポートのMSXマウスとして使います（左ボタン = トリガA、右ボタン = トリガB）。
- **マウスのポートのコントローラ（JoyToKey）**: Mouse で `PORT 1` / `PORT 2` を選ぶと、そのポートはマウスが使うので、同じポート番号のコントローラ（PORT 1 なら 1P、PORT 2 なら 2P）はキーボードとして働きます。方向 = カーソルキー、ボタン1〜3 = Joy B1〜B3 のキーです（PC-88 版と同じ考え方）。Mouse が `NONE` のときは働かず、コントローラは普通のジョイスティックです。もう一方のポートのコントローラも普通のジョイスティックのままです。
- **Joy B1〜B3**: Enter を押すと行が黄色になり、次に押したキーがそのボタンに割り当たります（PC-88 版と同じ操作）。F6〜F12 など MSX に無いキーを押すと取り消し、その行で BackSpace を押すと `NONE`（何も押さない）に戻します。設定は SD の `/MSX1/JOYKEY.CFG`・`/MSX2/JOYKEY.CFG` に保存し、次の起動でも使います（前の版の1バイトのファイルはボタン3の設定として読みます）。

### ファイル選択画面

- フォルダは「名前/」で **水色**、選んでいる項目は **黄色** で表示します（全機種共通）。
- Enter でフォルダに入る、「../」か BackSpace で1つ上へ戻る、PageUp/PageDown で1画面送り、ESC で取り消し。

## ファンクションキーの補足

- **MSX1 と MSX2+ の違い（注意）**
   - ディスクの入れ替えは、MSX1 が **F9**（ドライブ1のみ）、MSX2+ が **F10（ドライブ1）・F11（ドライブ2）** です。
   - F10・F11 は、MSX1 ではステートセーブ、MSX2+ ではディスクの入れ替えです（MSX2+ にステートセーブはありません）。
- ※ディスクの書き戻しにライトプロテクト機能はありません。オリジナルデータは別途保管してください。
- ※SCC対応ソフトの実行中は F8 を使わないでください。
- ※Shift + F8 を ON にすると、5枚目（MSX2+ のスプライトモード2 では9枚目）の検出が止まります。不具合が出る場合は OFF にしてください。
- ※F6 の速さは 1ライン（約63.6µs）に実行する Z80 のクロック数です（Normal 228 = 実機相当、High 300、Super 400）。処理落ちするゲームを速くしたいときに使います。速いとタイミングに頼るソフトが正しく動かないことがあります。

### 画面の設定（MSX2+。MSX2.ino）

`MSX2_WIDE_MONITOR` でモニタに合わせた表示を選びます（同期は標準の VGA 640×480・60Hz なので、どのモニタでも映ります）。

| 値 | 内容 |
|---|---|
| 0（既定） | 4:3 のモニタ（または縦横比を保って表示するモニタ）向け |
| 1 | 640×480 を全画面に引き伸ばす 16:9 のモニタ向け（横を縮めて 4:3 に見せる） |
| 2 | ドットをモニタの画素にそろえる（標準の 640×480 と同じドットクロック。512ドットの画面で縦線が太らない。絵は1割細くなる）。1920×1200 のモニタ（EIZO EV2436W など）を「フルスクリーン」にすると、512ドットは3画素・256ドットは6画素ちょうどで表示されます |

`MSX2_FULLHD 1`（1920×1080 の同期で出す）も残していますが、TTGO VGA32 では使えません（映らないモニタがあり、映ってもノイズがひどい。ボードのアナログ出力の回路が追いつかないためと思われます）。0 のままにしてください。

### ステートセーブ＆ロード（MSX1）

1. **PSRAM（一時保存）**: 電源を切ると消去されます
   - [Pause中に Shift + F11] ＋ [1～5] : クイックセーブ
   - [Pause中に F11] ＋ [1～5] : クイックロード
2. **SDカード（永続保存）**: 電源を切っても残ります
   - [Pause中に Shift + F10] ＋ [1～5] : PSRAMのデータをSDへ書き出し
   - [Pause中に F10] ＋ [1～5] : SDのデータをPSRAMへ読み込み
   - ※SDからロードしたデータを反映させるには、読み込み後に [F11] ＋ [1～5] を実行してください。

## ジョイスティック（外部コントローラー）の接続

本プロジェクトでは、ESP32のシリアルポート（UART）を介して外部変換機から送信されるアタリ仕様コントローラーの信号をサポートしています（MSX1 / MSX2+ 共通）。

### 接続仕様

- 通信規格: RS-232C シリアル通信
- ボーレート: 115200 bps
- 接続ポート: IO39
- 更新周期: 16.67ms (約59.94Hz)
- 対応ポート: MSX ジョイスティックポート 1 および ポート 2（起動メニューでマウスをつないだポートはマウスになります）

### 外部変換器のデータフォーマット

シリアル経由で以下の2バイトバイナリデータを受信し、MSXのジョイスティック状態に反映します。
データは「1Pデータ → 2Pデータ」の順で連続送信されることを想定しています。

| Bit | 機能     | 内容                                 |
|-----|----------|--------------------------------------|
| b7  | ID       | 0 = Port A (1P) / 1 = Port B (2P)    |
| b6  | ボタン3  | 0:ON / 1:OFF (Active Low)。マウスのポートのコントローラのとき、起動メニューの Joy B3 で決めたキー |
| b5  | ボタン2  | 0:ON / 1:OFF                         |
| b4  | ボタン1  | 0:ON / 1:OFF                         |
| b3  | 右       | 0:ON / 1:OFF                         |
| b2  | 左       | 0:ON / 1:OFF                         |
| b1  | 下       | 0:ON / 1:OFF                         |
| b0  | 上       | 0:ON / 1:OFF                         |

<img src="JoyStickConnection.JPG" width="300">

基板にヘッダを半田付けし、端側のピン（白:3.3V、黒:GND、グレー:RX）に接続します。

## キーボード操作マニュアル

本エミュレータは、PC用のPS/2キーボードをMSXのキーボードとしてエミュレートします。
現在は「日本語JIS配列」をベースに最適化されています。

### 基本キー割り当て

| PCキーボード側        | MSXキー側        |
|-----------------------|------------------|
| 半角/全角、カタカナ/ひらがな | かな (KANA)  |
| 変換 / 無変換         | GRAPH            |
| 左Alt / 右Alt         | GRAPH            |
| Esc                   | ESC              |
| Tab                   | TAB              |
| Ctrl                  | CTRL             |
| F1 ～ F5              | F1 ～ F5         |
| Insert / Delete       | INS / DEL        |
| Home                  | HOME / CLS       |
| End                   | SELECT           |
| PageUp / PageDown     | STOP             |
| Enter                 | RETURN           |
| Backspace             | BS               |

### テンキー

テンキーの数字および「`*`」「`/`」「`-`」「`+`」「`.`」は、MSXのテンキーとして動作します（Enter は RETURN）。

### 日本語以外のキーボード

起動メニューの「Keyboard」で、PC のキーボードと MSX の BIOS（MSX.ROM）の組み合わせを選びます。表示される文字は BIOS で決まり、記号がキーマトリクスのどこにあるかは国（BIOS）で違います。

| Keyboard | PC のキーボード | MSX の BIOS | 割り当て方 |
|---|---|---|---|
| US ENGLISH | US 101/104 | 各国版（インターナショナル） | キーの位置（記号の印字も各国版と同じ） |
| SPANISH | スペイン語（ISO） | スペイン版 | キーの位置。L の右の `Ñ` は MSX も `Ñ`。ほかの記号は MSX の印字になる |
| ITALIAN | イタリア語（ISO） | 各国版（イタリアで売られた MSX のキーボードは各国版） | キーの位置。`ò` `à` `è` `ù` などのキーは、同じ位置の MSX の記号になる。1 の左の `\ \|` は MSX も `\` |
| BRAZIL EXPERT | ブラジル ABNT2 | Gradiente Expert（MSX-BASIC 1.1） | 印字と同じ文字が出るキー（下の表） |
| BRAZIL HOTBIT | ブラジル ABNT2 | Sharp Hotbit | 印字と同じ文字が出るキー（下の表） |

| PCキーボード側        | MSXキー側（日本以外）       |
|-----------------------|-----------------------------|
| 右Alt (AltGr)         | CODE                        |
| 左Alt                 | GRAPH                       |
| Z の左のキー（ISO）/ アプリケーションキー | DEAD（アクセント。US ENGLISH / SPANISH / ITALIAN） |
| PageUp / PageDown     | STOP                        |

ブラジルの 2 機種は記号の並びが違うので、ABNT2 の記号のキーを次のように割り当てます。SHIFT と組み合わせた文字は ABNT2 の印字と違うことがあります。

| ABNT2 のキー | BRAZIL EXPERT | BRAZIL HOTBIT |
|---|---|---|
| `' "`（1 の左） | `* @` | `¨`（アクセント）、SHIFT で `'` |
| `` ´ ` ``（P の右） | `´`（アクセント） | `´`（アクセント） |
| `[ {` | `[ ]` | `[ ]` |
| `Ç` | `Ç` | `Ç` |
| `~ ^` | `~`（アクセント） | `~`（アクセント） |
| `] }` | `{ }` | `[ ]`（`]` は SHIFT） |
| `\ \|`（Z の左） | なし | `\ ^` |
| `; :` | `; :` | `< >` |
| `/ ?` | `/ ?` | `/ ?` |
| テンキーの `,` `.` | テンキーの `,` `.` | テンキーの `,` `.` |

Gradiente Expert の MSX-BASIC 1.0 は各国版に近く、`Ç` 以外の記号のキーは印字と違う所があります。

### エミュレータ特殊操作

F6・F8〜F12 はエミュレータの操作に使います（機種で割り当てが違います。`README.md` の表を参照）。

## 開発者向け：キーボード・ローカライズ設計資料

本プロジェクトでは、PS/2のスキャンコードをMSXのキーマトリクス（Row/Bit）へ直接変換しています。
新しい言語レイアウトを追加したり、特定のキーを変更したりする場合は、以下の設計思想に従ってください。

### マッピングの構造

```cpp
key_map[スキャンコード] = 0xRB;
```

- 上位4bit (R) : MSXキーマトリクスの「行 (Row)」 0x0～0xA
- 下位4bit (B) : MSXキーマトリクスの「ビット (Bit)」 0x0～0x7
- 値が `0xFF` : 未割り当て（無効）
- E0 の付くキー（カーソル・Home・Insert・Delete・End・PageUp/Down・テンキーの `/` と Enter・右Alt・右Ctrl）は `key_map_e0[]` に同じ形で入れます。

（例）`key_map[0x5A] = 0x77;`
0x5A（PS/2のEnter）を、MSXマトリクスの Row 7, Bit 7 (RETURN) に割り当て。

### ソースファイル構成

- `initKeyMap(layout)` : 起動時に選択された言語に応じてマップを初期化します（`KeyboardSystem.hpp`、MSX1 / MSX2+ 共通）。
- `setCommonKeyMap()` : どの国でも同じキー（英字・数字・ファンクション・テンキー・カーソルなど）。
- `setJapaneseKeyMap()` : 日本語JIS配列 → 日本の MSX。
- `setUSKeyMap()` : US配列 → 各国版 MSX（位置で割り当て。右Alt = CODE、Z の左のキーとアプリケーションキー = DEAD）。
- `setIsoKeyMap()` : ISO 配列 → 各国版 MSX（US に加えて、Enter の左のキー = 行2 bit1、1 の左のキー = 行1 bit4）。`setSpanishKeyMap()`（スペイン版。Ñ は L の右 = 行1 bit7）と `setItalianKeyMap()`（各国版）が使う。
- `setBrazilExpertKeyMap()` / `setBrazilHotbitKeyMap()` : ブラジル ABNT2 配列 → Gradiente Expert / Sharp Hotbit（印字と同じ文字が出るキーへ。上の表）。

### 修正・追加の手順

1. MSXのテクニカルデータブック等で「キーマトリクス表」を確認します（国ごとの表は msx.org の Keyboard Matrices や openMSX の unicodemap が参考になります。記号の位置は国で違います）。
2. 変更したいキーの Row と Bit を特定します。
3. 対応する言語の関数（`set...KeyMap`）内で、PCキーボードのスキャンコードに対して「`0x(Row)(Bit)`」を代入してください。

※ 行9・行10 はテンキーです（どの国の MSX でも同じ）。国ごとの文字のために使う行ではありません。

---

<a name="english"></a>

# English

## System Configuration

### MSX1

- **Slot Configuration**
   - Slot 0: Main BIOS
   - Slot 1: Cartridge 1 (game ROM / SCC / none)
   - Slot 2: Cartridge 2 (game ROM / SCC / FM-PAC / none)
   - Slot 3: RAM (64KB)
   - The disk BIOS (DISK.ROM) goes into a free slot (2, then 1). Only when both slots 1 and 2 are used, slot 3 becomes an expanded slot and the DISK.ROM goes into 3-1 (3-0 is RAM).
- **Sound**: PSG, SCC (Konami SCC cartridges and a ROM-less SCC cartridge), FM-PAC (YM2413)

### MSX2+

- **Slot Configuration** (follows the HB-F1XDJ)
   - 0-0: BIOS + BASIC / 0-2: MSX-MUSIC (internal)
   - 1: Cartridge A / 2: Cartridge B (choosing FM-PAC puts it here instead of the internal MSX-MUSIC)
   - 3-0: RAM (memory mapper) / 3-1: Sub ROM + Kanji BASIC / 3-2: Disk ROM
- **Sound**: PSG, SCC, MSX-MUSIC / FM-PAC (YM2413)

## How It Runs (MSX1)

- The Z80 runs from IRAM with the program counter kept as a memory pointer. Memory is found through a table of 1 KB pages; when a slot or a bank is switched, only the pages that changed are rewritten.
- The picture is drawn once per frame at line 192 from the VRAM of that moment (core 0): eight dots per character with lookup tables, straight into the VGA frame buffer. Lines with sprites are put together in a line buffer first. The fifth sprite and collisions are found while drawing.
- Core 1 makes the sound and reads the keyboard and the mouse.

## How It Runs (MSX2+)

- The Z80 runs from IRAM with the program counter kept as a memory pointer. Memory is found through a table of 8 KB pages.
- The picture is drawn line by line straight into the VGA frame buffer (core 0). The preparation for a line (screen mode, scroll, sprites) is done again only when the palette or a register that affects the picture has changed. VDP commands are advanced to the current moment whenever the CPU accesses the VDP, and at every line.
- Core 1 makes the sound and reads the keyboard and the mouse.

## Boot Menu Notes

The boot menu and the file selector can also be operated with the port 1 controller (1P of the Atari-to-serial converter): Up/Down = select (repeats while held), Left/Right = page up/down, button 1 = Enter, button 2 = cancel (ESC).

- **Disk BIOS default**: turned OFF automatically when booting a game ROM only (some games fail when the disk BIOS takes work area). It is ON when a disk is selected or when no ROM is inserted (BASIC). Once you toggle it with Enter it is no longer changed automatically.
- **`<SCC>`**: a ROM-less SCC cartridge for software that uses a sound cartridge, such as SD Snatcher (SCC only; no RAM).
- **FM-PAC SRAM**: saved automatically to `/MSX1/FMPAC.PAC` / `/MSX2/FMPAC.PAC` on the SD card 2 seconds after the last write, and loaded at the next boot (same format as openMSX).
- **Mouse**: a mouse on the second PS/2 connector of the TTGO VGA32 works as an MSX mouse on the selected joystick port (left button = trigger A, right button = trigger B).
- **Controller on the mouse port (JoyToKey)**: when Mouse is `PORT 1` / `PORT 2`, that port is used by the mouse, so the controller with the same number (1P for PORT 1, 2P for PORT 2) works as a keyboard: directions = cursor keys, buttons 1-3 = the Joy B1-B3 keys (same idea as the PC-88 version). With Mouse = `NONE` it is off and the controller is a normal joystick. The controller of the other port always stays a normal joystick.
- **Joy B1-B3**: press Enter and the row turns yellow; the next key you press is assigned to that button (same operation as the PC-88 version). A key the MSX does not have (F6-F12, etc.) cancels; BackSpace on the row sets it back to `NONE`. The setting is saved to `/MSX1/JOYKEY.CFG` / `/MSX2/JOYKEY.CFG` on the SD card and used at the next boot (an old 1-byte file is read as the button 3 setting).

### File Selector

- Folders are shown as "name/" in **light blue**; the selected item is **yellow** (same on all machines).
- Enter opens a folder, "../" or BackSpace goes up, PageUp/PageDown scrolls a page, ESC cancels.

## Function Key Notes

- **Differences between MSX1 and MSX2+ (note)**
   - Disk swapping is **F9** (drive 1 only) on MSX1, and **F10 (drive 1) / F11 (drive 2)** on MSX2+.
   - F10 / F11 are state save keys on MSX1 and disk swap keys on MSX2+ (MSX2+ has no state save).
- There is no write-protect for disk write-back. Please keep backups of your original data.
- Do not use F8 with software that already supports SCC.
- Shift + F8 disables the 5th-sprite detection (9th sprite in MSX2+ sprite mode 2). Turn it off if it causes glitches.
- The F6 speed is the number of Z80 clocks executed per scan line (about 63.6 µs): Normal 228 (real speed), High 300, Super 400. Use it to speed up games that slow down; software that depends on timing may misbehave at higher speeds.

### Display Settings (MSX2+, MSX2.ino)

`MSX2_WIDE_MONITOR` selects how the picture is fitted to your monitor (the sync is the standard VGA 640x480 @ 60 Hz, so every monitor shows it).

| Value | Meaning |
|---|---|
| 0 (default) | For 4:3 monitors (or monitors that keep the aspect ratio) |
| 1 | For 16:9 monitors that stretch 640x480 to the full screen (the picture is narrowed to look 4:3) |
| 2 | Align the dots to the monitor's pixels (same dot clock as the standard 640x480; vertical lines of 512-dot screens do not get uneven widths; the picture is 10% narrower). On a 1920x1200 monitor (e.g. EIZO EV2436W) in "full screen" mode, 512-dot screens get exactly 3 pixels per dot and 256-dot screens 6 |

`MSX2_FULLHD 1` (1920x1080 sync) is kept in the source but cannot be used with the TTGO VGA32: some monitors show nothing, and the others show heavy noise (the board's analog output circuit appears to be too slow for it). Keep it at 0.

### State Save & Load (MSX1)

1. **PSRAM (Temporary)**: Data is lost when power is turned off
   - [Shift + F11] + [1-5] (While Paused): Quick Save
   - [F11] + [1-5] (While Paused): Quick Load
2. **SD Card (Permanent)**: Data persists after power-off
   - [Shift + F10] + [1-5] (While Paused): Export PSRAM data to SD Card
   - [F10] + [1-5] (While Paused): Import data from SD Card to PSRAM
   - *To apply data loaded from the SD card, you must execute a Quick Load ([F11] + [1-5]) after importing.*

## Joystick (External Controller) Connection

This project supports Atari-standard controller signals sent from an external converter via the ESP32's serial port (UART) (MSX1 and MSX2+).

### Connection Specifications

- Communication Standard: RS-232C Serial Communication
- Baud Rate: 115200 bps
- Connection Port: IO39 (RX)
- Update Cycle: 16.67ms (Approx. 59.94Hz)
- Supported Ports: MSX Joystick Port 1 and Port 2 (a port selected for the mouse in the boot menu becomes the mouse)

### External Converter Data Format

The emulator receives the following 2-byte binary data via serial and maps it to the MSX joystick status. The data is expected to be transmitted continuously in the order of "1P Data -> 2P Data."

| Bit | Function   | Content                                 |
|-----|------------|-----------------------------------------|
| b7  | ID         | 0 = Port A (1P) / 1 = Port B (2P)       |
| b6  | Button 3   | 0:ON / 1:OFF (Active Low); on the mouse-port controller, the key set by Joy B3 in the boot menu |
| b5  | Button 2   | 0:ON / 1:OFF                            |
| b4  | Button 1   | 0:ON / 1:OFF                            |
| b3  | Right      | 0:ON / 1:OFF                            |
| b2  | Left       | 0:ON / 1:OFF                            |
| b1  | Down       | 0:ON / 1:OFF                            |
| b0  | Up         | 0:ON / 1:OFF                            |

<img src="JoyStickConnection.JPG" width="300">

Solder the headers to the board. Connect to the pins on the edge of the board (White: 3.3V, Black: GND, Grey: RX).

## Keyboard Manual

This emulator maps a PC PS/2 keyboard to the MSX keyboard matrix. It is currently optimized based on the "Japanese JIS" layout.

### Default Key Mappings

| PC Keyboard           | MSX Key          |
|-----------------------|------------------|
| Hankaku/Zenkaku, Katakana/Hiragana | KANA |
| Henkan / Muhenkan     | GRAPH            |
| Left Alt / Right Alt  | GRAPH            |
| Esc                   | ESC              |
| Tab                   | TAB              |
| Ctrl                  | CTRL             |
| F1 - F5               | F1 - F5          |
| Insert / Delete       | INS / DEL        |
| Home                  | HOME / CLS       |
| End                   | SELECT           |
| PageUp / PageDown     | STOP             |
| Enter                 | RETURN           |
| Backspace             | BS               |

### Numeric Keypad

Numbers and "`*`", "`/`", "`-`", "`+`", "`.`" on the keypad work as the MSX numeric keypad (keypad Enter is RETURN).

### Non-Japanese Keyboards

With the boot menu item `Keyboard`, choose the combination of PC keyboard and MSX BIOS (MSX.ROM). The characters produced are decided by the BIOS, and where the symbols are in the key matrix differs between countries (BIOSes).

| Keyboard | PC keyboard | MSX BIOS | Mapping |
|---|---|---|---|
| US ENGLISH | US 101/104 | International | By key position (the symbols are printed the same as on the international MSX) |
| SPANISH | Spanish (ISO) | Spanish | By key position. `Ñ` right of L is `Ñ` on the MSX too; the other symbols are those of the MSX |
| ITALIAN | Italian (ISO) | International (the MSX machines sold in Italy had the international keyboard) | By key position. The `ò` `à` `è` `ù` keys give the MSX symbol at the same position; the `\ \|` key left of 1 is `\` on the MSX too |
| BRAZIL EXPERT | Brazilian ABNT2 | Gradiente Expert (MSX-BASIC 1.1) | The MSX key that gives the printed character (table below) |
| BRAZIL HOTBIT | Brazilian ABNT2 | Sharp Hotbit | The MSX key that gives the printed character (table below) |

| PC Keyboard           | MSX Key (non-Japanese)      |
|-----------------------|-----------------------------|
| Right Alt (AltGr)     | CODE                        |
| Left Alt              | GRAPH                       |
| Key left of Z (ISO) / Application key | DEAD (accent; US ENGLISH / SPANISH / ITALIAN) |
| PageUp / PageDown     | STOP                        |

The two Brazilian machines place the symbols differently, so the ABNT2 symbol keys are mapped as follows. Characters typed with SHIFT may differ from the ABNT2 print.

| ABNT2 key | BRAZIL EXPERT | BRAZIL HOTBIT |
|---|---|---|
| `' "` (left of 1) | `* @` | `¨` (accent), `'` with SHIFT |
| `` ´ ` `` (right of P) | `´` (accent) | `´` (accent) |
| `[ {` | `[ ]` | `[ ]` |
| `Ç` | `Ç` | `Ç` |
| `~ ^` | `~` (accent) | `~` (accent) |
| `] }` | `{ }` | `[ ]` (`]` with SHIFT) |
| `\ \|` (left of Z) | none | `\ ^` |
| `; :` | `; :` | `< >` |
| `/ ?` | `/ ?` | `/ ?` |
| keypad `,` `.` | keypad `,` `.` | keypad `,` `.` |

On the Gradiente Expert with MSX-BASIC 1.0 (close to the international layout), some symbol keys other than `Ç` differ from the print.

### Emulator Special Commands

F6 and F8-F12 control the emulator (assignments differ between machines; see the table in `README.md`).

## For Developers: Keyboard Localization Design

This project directly maps PS/2 scan codes to the MSX keyboard matrix (Row/Bit). Use the following design principles when adding new languages or modifying keys.

### Mapping Structure

```cpp
key_map[scan_code] = 0xRB;
```

- Upper 4 bits (R): MSX Matrix Row (0x0 - 0xA)
- Lower 4 bits (B): MSX Matrix Bit (0x0 - 0x7)
- Value `0xFF`: Unassigned (Disabled)
- Keys with the E0 prefix (cursor keys, Home, Insert, Delete, End, PageUp/Down, keypad `/` and Enter, Right Alt, Right Ctrl) go into `key_map_e0[]` in the same format.

(Example) `key_map[0x5A] = 0x77;`
Maps 0x5A (PS/2 Enter) to MSX Row 7, Bit 7 (RETURN).

### Source File Structure

- `initKeyMap(layout)` : Initializes the map based on the selected language (`KeyboardSystem.hpp`, shared by MSX1 and MSX2+).
- `setCommonKeyMap()` : Keys that are the same in every country (letters, digits, function keys, keypad, cursor keys...).
- `setJapaneseKeyMap()` : Japanese JIS layout → Japanese MSX.
- `setUSKeyMap()` : US layout → international MSX (positional; Right Alt = CODE, the key left of Z and the Application key = DEAD).
- `setIsoKeyMap()` : ISO layouts → international MSX (US plus: key left of Enter = row 2 bit 1, key left of 1 = row 1 bit 4). Used by `setSpanishKeyMap()` (Spanish MSX; Ñ is right of L = row 1 bit 7) and `setItalianKeyMap()` (international MSX).
- `setBrazilExpertKeyMap()` / `setBrazilHotbitKeyMap()` : Brazilian ABNT2 layout → Gradiente Expert / Sharp Hotbit (the key that gives the printed character; table above).

### Steps to Modify/Add

1. Consult the "Keyboard Matrix Table" in an MSX technical manual (per-country tables: msx.org "Keyboard Matrices" and the openMSX unicodemaps; the symbol positions differ between countries).
2. Identify the Row and Bit for the key you wish to change.
3. Assign the "`0x(Row)(Bit)`" value to the PC scan code inside the relevant language function.

\* Rows 9 and 10 are the numeric keypad on every MSX model; they are not used for country-specific characters.
