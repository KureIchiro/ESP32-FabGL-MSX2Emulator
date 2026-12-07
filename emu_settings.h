// ============================================================================
//  起動の設定(全機種で同じファイル。#include <fabgl.h> のあとで include する)
//  ・ESP32 の中の NVS(SD カードとは別。partitions.csv の nvs)に保存し、次のリセット・電源投入から使う。
//    書くのは変えたときだけ。名前空間 "emu" を EmuLauncher と全機種で共有する
//  ・"sd"  = SD カードのピン(MISO / MOSI の組み合わせ 3 種の番号)。保存が無ければビルドの値(スケッチの SD_SCLK など)
//    基板の種類は多いが、空いているピンは少ないので、この 3 種でほとんどの基板に合う。画面には MISO / MOSI の番号を出す
//  ・"kbd" = キーボードの配列(MSX / MSX2 だけ。番号の意味は各スケッチ)
//  ・"pad" = 使うコントローラ(MegaDrive / PCEngine だけ。bit0 = 1P、bit1 = 2P。無ければ 1P。各スケッチ)
//  ・SD カードが読めないときは emuSdFailCanvas / emuSdFailPick でピンを選び直せる(保存して再起動する)
// ============================================================================
#pragma once
#include <Arduino.h>
#include <Preferences.h>

static inline int emuSettingGet(const char *key, int def) {
  Preferences p;
  if (!p.begin("emu", true)) return def;
  const int v = p.getUChar(key, 0xFF);
  p.end();
  return v == 0xFF ? def : v;
}
static inline bool emuSettingPut(const char *key, int v) {
  Preferences p;
  if (!p.begin("emu", false)) { Serial.println("NVS: open failed"); return false; }
  const bool ok = p.getUChar(key, 0xFF) == (uint8_t)v || p.putUChar(key, (uint8_t)v) == 1;
  p.end();
  if (!ok) Serial.printf("NVS: cannot write %s\n", key);
  return ok;
}

struct EmuSdPins { int8_t sclk, miso, mosi, cs; };
#define EMU_SD_BOARDS 3
static const EmuSdPins EMU_SD_BOARD[EMU_SD_BOARDS] = {
  { 14,  2, 12, 13 },
  { 14, 35, 12, 13 },
  { 14, 35,  2, 13 },
};
static EmuSdPins emuSd;
static int emuSdNow = -1;
static int emuSdSel = -1;

static inline void emuSdLoad(int sclk, int miso, int mosi, int cs) {
  emuSd = { (int8_t)sclk, (int8_t)miso, (int8_t)mosi, (int8_t)cs };
  emuSdNow = -1;
  for (int i = 0; i < EMU_SD_BOARDS; i++) {
    const EmuSdPins &b = EMU_SD_BOARD[i];
    if (b.sclk == sclk && b.miso == miso && b.mosi == mosi && b.cs == cs) { emuSd = b; emuSdNow = i; }
  }
  const int saved = emuSettingGet("sd", -1);
  if (saved >= 0 && saved < EMU_SD_BOARDS) { emuSd = EMU_SD_BOARD[saved]; emuSdNow = saved; }
  emuSdSel = emuSdNow;
  Serial.printf("SD pins: SCLK %d MISO %d MOSI %d CS %d%s\n", emuSd.sclk, emuSd.miso, emuSd.mosi, emuSd.cs,
                saved >= 0 ? " (from NVS)" : "");
}
static inline void emuSdStep(int dir) {
  const int s = emuSdSel < 0 ? 0 : (emuSdSel + (dir < 0 ? EMU_SD_BOARDS - 1 : 1)) % EMU_SD_BOARDS;
  if (emuSettingPut("sd", s)) emuSdSel = s;
}
static inline void emuSdLabel(char *buf, size_t n) {
  const EmuSdPins &p = emuSdSel < 0 ? emuSd : EMU_SD_BOARD[emuSdSel];
  char pins[24];
  snprintf(pins, sizeof(pins), "MISO %d MOSI %d", p.miso, p.mosi);
  if (emuSdSel == emuSdNow) snprintf(buf, n, "%s", pins);
  else if (snprintf(buf, n, "%s (AFTER RESET)", pins) >= (int)n) snprintf(buf, n, "%s (RESET)", pins);
}

template <class LineFn>
static void emuSdFailPick(fabgl::Keyboard *kb, LineFn line) {
  Serial.println("SD CARD NOT FOUND: select the SD pins (LEFT/RIGHT, ENTER)");
  int s = emuSdNow < 0 ? 0 : emuSdNow;
  bool isBreak = false, redraw = true;
  for (;;) {
    if (redraw) {
      char b[48];
      const EmuSdPins &p = EMU_SD_BOARD[s];
      line(0, "SD CARD NOT FOUND", false);
      snprintf(b, sizeof(b), "SD PINS: MISO %d MOSI %d", p.miso, p.mosi);
      line(1, b, true);
      snprintf(b, sizeof(b), "(SCLK %d CS %d)", p.sclk, p.cs);
      line(2, b, false);
      line(3, "LEFT/RIGHT:SELECT  ENTER:SAVE+RESTART", false);
      redraw = false;
    }
    if (kb && kb->scancodeAvailable()) {
      const int sc = kb->getNextScancode(0);
      if (sc == 0xF0) { isBreak = true; continue; }
      if (sc == 0xE0) continue;
      if (isBreak) { isBreak = false; continue; }
      if (sc == 0x6B) { s = (s + EMU_SD_BOARDS - 1) % EMU_SD_BOARDS; redraw = true; }
      else if (sc == 0x74) { s = (s + 1) % EMU_SD_BOARDS; redraw = true; }
      else if (sc == 0x5A) { emuSettingPut("sd", s); delay(50); esp_restart(); }
    }
    delay(10);
  }
}
static void emuSdFailCanvas(fabgl::Canvas *cv, fabgl::Keyboard *kb, int w) {
  cv->selectFont(&fabgl::FONT_8x8);
  cv->setBrushColor(fabgl::Color::Blue);
  cv->clear();
  emuSdFailPick(kb, [=](int row, const char *text, bool sel) {
    const int y = 40 + row * 16;
    cv->setBrushColor(sel ? fabgl::Color::BrightWhite : fabgl::Color::Blue);
    cv->fillRectangle(0, y - 3, w - 1, y + 9);
    cv->setPenColor(sel ? fabgl::Color::Blue : row == 0 ? fabgl::Color::BrightRed : fabgl::Color::BrightWhite);
    cv->drawText(8, y, text);
    cv->waitCompletion();
  });
}
