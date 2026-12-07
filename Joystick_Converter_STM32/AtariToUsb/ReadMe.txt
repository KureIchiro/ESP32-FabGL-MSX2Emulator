================================================================
[Specification] 2-Player Atari Controller to USB & Serial Converter
================================================================
(通信仕様と連射の細かい点は TECHNICAL.txt にあります)
(The communication protocol and rapid-fire details are in TECHNICAL.txt.)

1. Overview
----------------------------------------------------------------
This device reads inputs from two Atari-style controllers and 
outputs them via two methods:
- USB HID: Controller 1 data is sent to a PC as a Joystick (4 buttons).
- Serial Output: Controller 1 & 2 data are sent every 12ms via USART2.
  (In 1-controller 4-button mode, Controller 1 only. See 3.)

Target Hardware: STM32F103C6T6 (CubeIDE / HAL based)
Communication: UART 115200bps (Recommended) / USB HID Joystick

2. Pin Assignment (GPIO Configuration)
----------------------------------------------------------------
* All inputs: Internal Pull-up, "ON" when connected to GND.

[ Controller 1 (USB / Serial ID:0) ]
- Up           : GPIOB - PIN 9
- Down         : GPIOB - PIN 8
- Left         : GPIOB - PIN 7
- Right        : GPIOB - PIN 6
- Button 1     : GPIOB - PIN 5
- Button 2     : GPIOB - PIN 4
- Button 3     : GPIOB - PIN 3
- Turbo SW 1   : GPIOA - PIN 9  (for Btn1)
- Turbo SW 2   : GPIOA - PIN 10 (for Btn2)
- Turbo SW 3   : GPIOA - PIN 15 (for Btn3)
- Button 4     : GPIOB - PIN 12
- Turbo SW 4   : GPIOB - PIN 13 (for Btn4)

[ Controller 2 (Serial ID:1) ]
- Up           : GPIOB - PIN 11
- Down         : GPIOB - PIN 10
- Left         : GPIOB - PIN 1
- Right        : GPIOB - PIN 0
- Button 1     : GPIOA - PIN 7
- Button 2     : GPIOA - PIN 6
- Button 3     : GPIOA - PIN 5
- Turbo SW 1   : GPIOA - PIN 0  (for Btn1)
- Turbo SW 2   : GPIOA - PIN 1  (for Btn2)
- Turbo SW 3   : GPIOA - PIN 4  (for Btn3)

[ Communication Ports ]
- USB D+ / D-  : GPIOA - PIN 12 / PIN 11
- USART2 TX    : GPIOA - PIN 2 (Output to external device)
- USART2 RX    : GPIOA - PIN 3 (Not used)

[ Mode Switch / LED ]
- Mode SW      : GPIOB - PIN 14 (push button)
- LED          : GPIOC - PIN 13 (on-board LED, on when Low)

3. Mode Switch
----------------------------------------------------------------
- Starts in 2-controller 3-button mode. Each time the Mode SW is held
  for 1 second, the mode toggles (holding it longer toggles only once).
  Power-cycling returns to 2-controller 3-button mode.
- 2-controller 3-button mode: serial sends Controller 1 & 2.
  The LED turns on/off every 1 second.
- 1-controller 4-button mode: serial sends Controller 1 only, with bit 7
  as Button 4 (for the ESP32 Mega Drive / PC Engine emulators).
  The LED turns on/off every 500 ms.
  Used with the other emulators, the input is treated as player 2
  while Button 4 is released.
- USB HID always sends 4 buttons (Button 4 = bit 7 of the report),
  in both modes.

4. License
----------------------------------------------------------------
- This project is under the MIT License (LICENSE).
- The STMicroelectronics files keep their own licenses:
  Drivers/STM32F1xx_HAL_Driver : BSD-3-Clause
  Drivers/CMSIS                : Apache-2.0
  Middlewares/ST/STM32_USB_Device_Library :
                                 ST Ultimate Liberty License SLA0044
                                 (www.st.com/SLA0044)
================================================================================================================================

Japanese
================================================================
【設計書】2台対応アタリ仕様コントローラー USB＆シリアル変換器
================================================================

1. 概要
----------------------------------------------------------------
本装置は、アタリ仕様コントローラー2台の入力を読み取り、以下の2系統で出力する。
・USB HID出力：コントローラー①の情報のみをPCへ送信 (4ボタン)。
・シリアル出力：コントローラー①および②の情報を12ms周期で送信。
  (1コン4ボタンモードではコントローラー①のみ。3. を参照)

ターゲット：STM32F103C6T6 (CubeIDE / HAL)
通信設定：UART 115200bps (推奨) / USB HID Joystick

2. ピンアサイン (GPIO構成)
----------------------------------------------------------------
※全入力：内部プルアップ、GND接続時に「ON」

■ コントローラー ① (USB操作 / シリアル ID:0)
・上 (Up)      : GPIOB - PIN 9
・下 (Down)    : GPIOB - PIN 8
・左 (Left)    : GPIOB - PIN 7
・右 (Right)   : GPIOB - PIN 6
・ボタン 1     : GPIOB - PIN 5
・ボタン 2     : GPIOB - PIN 4
・ボタン 3     : GPIOB - PIN 3
・連射SW 1     : GPIOA - PIN 9  (Btn1に対応)
・連射SW 2     : GPIOA - PIN 10 (Btn2に対応)
・連射SW 3     : GPIOA - PIN 15 (Btn3に対応)
・ボタン 4     : GPIOB - PIN 12
・連射SW 4     : GPIOB - PIN 13 (Btn4に対応)

■ コントローラー ② (シリアル ID:1)
・上 (Up)      : GPIOB - PIN 11
・下 (Down)    : GPIOB - PIN 10
・左 (Left)    : GPIOB - PIN 1
・右 (Right)   : GPIOB - PIN 0
・ボタン 1     : GPIOA - PIN 7
・ボタン 2     : GPIOA - PIN 6
・ボタン 3     : GPIOA - PIN 5
・連射SW 1     : GPIOA - PIN 0  (Btn1に対応)
・連射SW 2     : GPIOA - PIN 1  (Btn2に対応)
・連射SW 3     : GPIOA - PIN 4  (Btn3に対応)

■ 通信ポート
・USB D+ / D-  : GPIOA - PIN 12 / PIN 11
・USART2 TX    : GPIOA - PIN 2 (外部機器への送信)
・USART2 RX    : GPIOA - PIN 3 (未使用)

■ モード切替SW / LED
・モード切替SW : GPIOB - PIN 14 (押しボタン)
・LED          : GPIOC - PIN 13 (オンボードLED、Lで点灯)

3. モード切替
----------------------------------------------------------------
・起動時は2コン3ボタンモード。モード切替SWを1秒押し続けるごとに
  切り替わる (押し続けても切り替わるのは1回だけ)。
  電源を入れ直すと2コン3ボタンモードに戻る。
・2コン3ボタンモード：シリアルはコントローラー①・②を送信。
  LEDは1秒ごとに点灯・消灯。
・1コン4ボタンモード：シリアルはコントローラー①のみを送信し、
  b7をボタン4にする (ESP32のメガドライブ・PCエンジンのエミュレータ用)。
  LEDは500msごとに点灯・消灯。
  このモードのままほかの機種のエミュレータで使うと、ボタン4を
  離しているあいだは2Pとして扱われる。
・USB HIDはモードによらず4ボタン (ボタン4 = レポートの bit7) を送信。

4. ライセンス
----------------------------------------------------------------
・このプロジェクトは MIT ライセンス (LICENSE)。
・STMicroelectronics のファイルはそれぞれのライセンスに従う：
  Drivers/STM32F1xx_HAL_Driver : BSD-3-Clause
  Drivers/CMSIS                : Apache-2.0
  Middlewares/ST/STM32_USB_Device_Library :
                                 ST Ultimate Liberty License SLA0044
                                 (www.st.com/SLA0044)
================================================================