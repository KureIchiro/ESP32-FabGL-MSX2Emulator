/*
 * ============================================================================
 *  MSX Emulator for ESP32
 * ============================================================================
 *
 * [ Credits & Acknowledgments ]
 *  - Graphics/Audio Engine: FabGL by Fabrizio Di Vittorio.
 *  - Z80 CPU Core: z80core, written for this collection (MIT License, Copyright Kure Ichiro; z80core.c / z80core.h).
 *  - VDP Section: Modified based on the TMS9918A core originally by David Latham
 *                 and maintained by Marat Fayzullin.
 *  Special thanks to all authors for providing these excellent foundations.
 *
 * [ Development Environment ]
 *  - Board Manager: ESP32 by Espressif Systems (v2.0.5 recommended)
 *  - Library: FabGL v1.0.9
 *
 * [ Recommended Arduino IDE Settings ]
 *  - PSRAM: "Enabled" (required on ESP32 revision 0-2. On revision 3 or later "Disabled" also works and is ~30% faster; see README)
 *  - Partition Scheme: "Default 4MB with SPIFFS" or similar
 *  - ESP32 Dev Module
 *
 * [ Disclaimer ]
 *  IN NO EVENT SHALL FABRIZIO DI VITTORIO, MARAT FAYZULLIN, DAVID LATHAM,
 *  OR THE DEVELOPER BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, OR
 *  CONSEQUENTIAL DAMAGES ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE.
 *  USE AT YOUR OWN RISK.
 *
 * [ Important Notes ]
 *  - This project may contain bugs or redundant code.
 *  - The keyboard layout (Japanese / US / Brazilian Expert / Brazilian Hotbit / Spanish / Italian) is chosen in the boot menu.
 *  - Subject to the license policies of FabGL, Marat Fayzullin (fMSX License; the VDP section) and z80core (MIT License).
 * ============================================================================
 */

/* Japanese
 * ============================================================================
 *  MSX Emulator for ESP32
 * ============================================================================
 *
 * 【クレジットと謝辞】
 *  - グラフィック/オーディオエンジン: Fabrizio Di Vittorio氏による FabGL を使用しています。
 *  - Z80 CPUコア: このシリーズのために書いた z80core を使用しています(MIT ライセンス、Copyright Kure Ichiro。z80core.c・z80core.h)。
 *  - VDPセクション: David Latham氏によるTMS9918Aエミュレーションコアをベースに、
 *                  Marat Fayzullin氏が調整を加えた実装を改変して使用しています。
 *  素晴らしい基盤を公開されている諸氏に深く感謝の意を表します。
 *
 * 【動作確認済み環境 / Required Libraries】
 *  - ボードマネージャ: ESP32 by Espressif Systems (v2.0.5 推奨)
 *  - 使用ライブラリ: FabGL v1.0.9
 *
 * 【Arduino IDE 推奨設定】
 *  - PSRAM: "Enabled"(ESP32 のリビジョン 0〜2 では必須。リビジョン 3 以降なら "Disabled" でもよく、約 3 割速い。README 参照)
 *  - Partition Scheme: "Default 4MB with SPIFFS" 等
 *  - ESP32 Dev Module
 *
 * 【免責事項】
 *  本ソフトウェアの使用によって生じたいかなる損害（直接的・間接的を問わず）
 *  についても、Fabrizio Di Vittorio氏、Marat Fayzullin氏、David Latham氏、
 *  および開発者本人は一切の責任を負いません。利用者の責任において使用してください。
 *
 * 【注意事項】
 *  - 本プロジェクトには、不具合や最適化不足なコードが含まれる場合があります。
 *  - キーボードの配列(日本語 / US / ブラジル Expert / ブラジル Hotbit / スペイン語 / イタリア語)は起動メニューで選びます。
 *  - 本ソフトウェア内の各コアのライセンスは、FabGL、Marat Fayzullin氏 (fMSX License。VDP セクション)、
 *    z80core (MIT License) の各ポリシーに従います。
 * ============================================================================
 */

#pragma GCC optimize("O3")

#include <ctype.h>
#include <string.h>
#include <stdlib.h>
#include <SPI.h>
#include <SD.h>
#if __has_include("emu_switch.h")
#include "emu_switch.h"
#define EMU_SWITCH 1
#else
#define EMU_SWITCH 0
#endif
#include <fabgl.h>
#include "emu_settings.h"
#include <vector>
#include <algorithm>
#include "soc/rtc_wdt.h"
#include "esp_task_wdt.h"
#ifndef BOARD_HAS_PSRAM
#include "esp32/spiram.h"
#include "esp_heap_caps.h"
#define ps_malloc(n) heap_caps_malloc((n), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#endif
#if defined(BOARD_HAS_PSRAM) && !defined(EMU_PSRAM_NO_ERRATA_FIX)
#define psramFixMissing() false
#else
#define psramFixMissing() (ESP.getChipRevision() < 3)
#endif
#include "msx1.h"
#include "KeyboardSystem.hpp"
#include "JoyKeys.hpp"

#define SD_ROOT "/MSX1"
#include "wd2793.h"
#include "emu2413.h"

#define KEYBORD_MAP (KeyboardLayout::JAPANESE)

static const char *const KBD_NAME[KEYBOARD_LAYOUTS] = { "JAPANESE", "US ENGLISH", "BRAZIL EXPERT", "BRAZIL HOTBIT", "SPANISH", "ITALIAN" };
static int kbdNow = (int)KEYBORD_MAP, kbdSel = (int)KEYBORD_MAP;

#define USE_FDC

#define DISK_IF_MEMORY_MAPPED

#define SOUND_RATE 32768

// TTGO VGA32
#define SD_SCLK 14
#define SD_MISO 2
#define SD_MOSI 12
#define SD_CS   13

// ORANGE ESPer
// #define SD_SCLK 14
// #define SD_MISO 35
// #define SD_MOSI 12
// #define SD_CS   13

// Switch Science FabGL
// #define SD_SCLK 14
// #define SD_MISO 35
// #define SD_MOSI 2
// #define SD_CS   13

#define VRAM_SIZE 16384
static_assert(VDP_SAVE_SIZE == 60 && sizeof(FmPac) == 12, "the state files of the earlier versions");

void listROMs();
void updateKeyboard();
void updateFabGLSound();
void handleDiskSelect(int drive);
String showFileSelector(const char* title, const char* dirPath, const char* ext,
                        const std::vector<String>& extra = {}, const String& current = "");
void flashStatus(const char* message, int ms);
bool loadSdToPsram(int drive, String path);
bool savePsramToSd(int drive, String path);
void clearCanvasDouble();

fabgl::VGAController DisplayController;
fabgl::SoundGenerator soundGenerator(SOUND_RATE);
fabgl::NoiseWaveformGenerator noiseGen;
fabgl::Mouse Mouse;
fabgl::PS2Controller PS2Controller;

struct StateSaveData {
  uint16_t AF, BC, DE, HL, IX, IY, PC, SPtr;
  uint16_t AF1, BC1, DE1, HL1;
  uint8_t I, R, IFF;
  uint16_t IRequest;
  uint8_t primary_slot;
  uint8_t rom_banks[4];
};
uint8_t* psram_slots[5] = { NULL, NULL, NULL, NULL, NULL };
const size_t SAVE_BUFFER_SIZE = 100 * 1024;
StateSaveData tempState;
volatile bool isPaused = false;
static volatile bool cpuStopped = false;

static const int CPU_SPEEDS[3] = { 228, 300, 400 };
static const char *const CPU_SPEED_NAMES[3] = { "CPU: Normal", "CPU: High", "CPU: Super" };
static int cpuSpeed = 0;
enum class SaveMode { NONE,
                      GAME_TO_PSRAM,
                      PSRAM_TO_GAME,
                      PSRAM_TO_SD,
                      SD_TO_PSRAM };
volatile SaveMode currentSaveMode = SaveMode::NONE;

struct Drive {
  uint8_t* buffer = nullptr;
  size_t size = 0;
};
Drive drives[2];
char drive_filepath[2][256];
size_t drive_imagesize[2];
uint8_t* disk_ram_a = nullptr;
uint8_t* disk_ram_b = nullptr;

std::vector<String> romFiles;
String selectedRom = "";
static void printHeap(const char* tag) {
  Serial.printf("HEAP[%-11s] free=%6u largest=%6u\n", tag,
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL));
}
bool isRomListLoaded = false;
static const int BUFFER_SIZE = 256 * SOUND_RATE / 16384;
const uint8_t SCC_VOL_TABLE[16] = {
  0, 2, 4, 7, 10, 15, 21, 26, 33, 39, 47, 54, 62, 68, 73, 75
};

uint8_t Dirty_Bass[32]{
  0x80, 0x88, 0x70, 0x98, 0x80, 0x90, 0x78, 0xA0, 0x90, 0xB0, 0xA0, 0xD0, 0xC0, 0xF0, 0xEF, 0xA0,
  0x78, 0x60, 0x70, 0x50, 0x60, 0x40, 0x50, 0x30, 0x40, 0x20, 0x30, 0x10, 0x20, 0x00, 0x10, 0x20
};

uint8_t Pseudo_Vocal[32] = {
  0x80, 0x85, 0x90, 0xA0, 0xC0, 0xFF, 0xC0, 0xA0, 0x90, 0x85, 0x80, 0x7B, 0x70, 0x60, 0x40, 0x00,
  0x40, 0x60, 0x70, 0x7B, 0x80, 0x90, 0xA0, 0xB0, 0xC0, 0xD0, 0xFF, 0xD0, 0xC0, 0xB0, 0xA0, 0x90
};

uint8_t Warm_Body_PhaseShift[32] = {
  0x80, 0x68, 0x50, 0x38, 0x20, 0x10, 0x08, 0x04, 0x02, 0x04, 0x08, 0x10, 0x20, 0x38, 0x50, 0x68,
  0x80, 0x98, 0xB0, 0xC8, 0xE0, 0xF0, 0xF8, 0xFC, 0xFE, 0xFC, 0xF8, 0xF0, 0xE0, 0xC8, 0xB0, 0x98
};

uint8_t Metallic_Lead[32] = {
  0x80, 0xC0, 0xFF, 0xC0, 0x80, 0x40, 0x00, 0x40, 0x80, 0xFF, 0x80, 0xFF, 0x80, 0x40, 0x00, 0x40,
  0x80, 0x90, 0xA0, 0xB0, 0xC0, 0xD0, 0xE0, 0xF0, 0xFF, 0xE0, 0xC0, 0xA0, 0x80, 0x60, 0x40, 0x20
};

volatile bool frameReady = false;
static const fabgl::RGB888 msx_palette[16] = {
  { 0x00, 0x00, 0x00 },
  { 0x00, 0x00, 0x00 },
  { 0x2D, 0xDD, 0x22 },
  { 0x66, 0xFF, 0x66 },
  { 0x22, 0x22, 0xFF },
  { 0x44, 0x66, 0xFF },
  { 0xAA, 0x22, 0x22 },
  { 0x44, 0xDD, 0xFF },
  { 0xFF, 0x22, 0x22 },
  { 0xFF, 0x66, 0x66 },
  { 0xDD, 0xDD, 0x22 },
  { 0xDD, 0xDD, 0x88 },
  { 0x22, 0x88, 0x22 },
  { 0xDD, 0x44, 0xAA },
  { 0xAA, 0xAA, 0xAA },
  { 0xFF, 0xFF, 0xFF }
};
static const uint8_t* msxColours() {
  static uint8_t c[16];
  for (int i = 0; i < 16; i++) c[i] = 0xC0 | ((msx_palette[i].B >> 6) << 4) | ((msx_palette[i].G >> 6) << 2) | (msx_palette[i].R >> 6);
  return c;
}

static uint8_t* vpRow[200];
static bool vpReady = false;

static constexpr uint8_t UI_BLACK = 0xC0;
static constexpr uint8_t UI_WHITE = 0xFF;
static constexpr uint8_t UI_BLUE = 0xF0;
static constexpr uint8_t UI_CYAN = 0xFD;
static constexpr uint8_t UI_YELLOW = 0xCF;
static constexpr uint8_t UI_GRAY = 0xEA;

namespace fabgl { extern const FontInfo FONT_8x8; }

static void vpClearRows(int y0, int y1) {
  if (!vpReady) return;
  for (int y = y0; y <= y1 && y < 200; y++) memset(vpRow[y], UI_BLACK, 320);
}

static void uiFillRect(int x1, int y1, int x2, int y2, uint8_t col) {
  if (!vpReady) return;
  for (int y = y1; y <= y2 && y < 200; y++) {
    if (y < 0) continue;
    uint8_t* row = vpRow[y];
    for (int x = x1; x <= x2 && x < 320; x++) {
      if (x >= 0) row[x ^ 2] = col;
    }
  }
}

static void uiDrawChar(int x, int y, char ch, uint8_t fg, uint8_t bg) {
  if (!vpReady) return;
  const fabgl::FontInfo* f = &fabgl::FONT_8x8;
  uint8_t c = (uint8_t)ch;
  if (c < 32 || c > 127) c = '?';
  uint8_t charIdx = c;
  const uint8_t* glyph;
  if (f->chptr) {
    glyph = f->data + pgm_read_dword(f->chptr + charIdx);
  } else {
    glyph = f->data + charIdx * f->height;
  }

  int drawY = (y == 192) ? 193 : y;

  for (int row = 0; row < 7; row++) {
    if (drawY + row < 0 || drawY + row >= 200) continue;
    uint8_t bits = pgm_read_byte(glyph + row);

    uint8_t* dst_row = vpRow[drawY + row];

    for (int col = 0; col < f->width; col++) {
      int abs_x = x + col;
      if (abs_x < 0 || abs_x >= 320) continue;

      dst_row[abs_x ^ 2] = (bits & (0x80 >> col)) ? fg : bg;
    }
  }
}

static void uiText(int x, int y, const char* s, uint8_t fg, uint8_t bg) {
  while (s && *s) {
    uiDrawChar(x, y, *s++, fg, bg);
    x += 8;
  }
}

class SCCGenerator : public fabgl::WaveformGenerator {
private:
  int16_t sampleBuffer[BUFFER_SIZE];
  volatile int head = 0;
  volatile int tail = 0;
  int lastSample = 0;

  int8_t waveform[32];
  uint32_t phase = 0;
  uint32_t phaseInc = 0;
  uint8_t curVol = 0;

public:
  int getSample() override {
    if (head == tail) return lastSample;
    lastSample = sampleBuffer[tail];
    tail = (tail + 1) % BUFFER_SIZE;
    return lastSample;
  }

  void setFrequency(int value) override {}

  void updateParams(int8_t* newWave, uint32_t freq, uint8_t vol) {
    if (freq == 0) {
      phaseInc = 0;
    } else {
      uint32_t freqHz = 111860 / (freq + 1);
      phaseInc = (uint32_t)(((uint64_t)freqHz << 32) / SOUND_RATE);
    }
    curVol = vol;
    memcpy(waveform, newWave, 32);
  }

  void fillBuffer() {
    int nextHead = (head + 1) % BUFFER_SIZE;

    while (nextHead != tail) {
      sampleBuffer[head] = calculateNextSample();
      head = nextHead;
      nextHead = (head + 1) % BUFFER_SIZE;
    }
  }

private:
  inline int16_t calculateNextSample() {
    if (curVol == 0 || phaseInc == 0) return 0;

    int8_t sample = waveform[(phase >> 27) & 0x1F];
    phase += phaseInc;

    return (int16_t)((int)sample * curVol >> 8);
  }
};

SCCGenerator* scc_ch[5];

void IRAM_ATTR updateSCCSound() {
  for (int i = 0; i < 5; i++) {
    auto* ch = scc_ch[i];
    if ((scc_enable & (1 << i)) && scc_f[i] > 10) {
      int waveIdx = (i < 4) ? i : 3;
      ch->updateParams((int8_t*)scc_waveform[waveIdx], scc_f[i], SCC_VOL_TABLE[scc_v[i]]);
    } else {
      ch->updateParams((int8_t*)scc_waveform[0], 0, 0);
    }
  }
}

class AY38910Generator : public fabgl::WaveformGenerator {
private:
  const uint32_t psgClock = 111860;
  uint32_t tickAccum = 0;
  uint32_t tickStep = 0;

  volatile uint32_t tonePeriod[3] = { 1, 1, 1 };
  volatile uint32_t noisePeriod = 1;
  volatile uint32_t envPeriod = 1;
  volatile uint8_t envShape = 0;
  volatile uint8_t regs[16] = { 0 };
  volatile bool holding = true;
  volatile bool cont = false, alt = false, hold = false, att = false;
  volatile uint32_t envCounter = 0;
  volatile uint32_t envStep = 0;
  volatile uint32_t envVol = 0;

  uint32_t toneCounter[3] = { 0, 0, 0 };
  uint32_t toneOut = 0;
  uint32_t noiseCounter = 0;
  uint32_t lfsr = 1;
  uint32_t noiseOut = 0;

  int16_t volTable[16] = { 0, 5, 10, 15, 20, 26, 32, 40, 48, 58, 68, 78, 90, 102, 114, 127 };

  int16_t sampleBuffer[BUFFER_SIZE];
  volatile int head = 0;
  volatile int tail = 0;
  int lastSample = 0;

public:
  void writeReg(uint8_t reg, uint8_t val) {
    if (reg > 13) return;
    regs[reg] = val;

    switch (reg) {
      case 0:
      case 1:
        tonePeriod[0] = (regs[0] | ((regs[1] & 0x0F) << 8)) ? (regs[0] | ((regs[1] & 0x0F) << 8)) : 1;
        break;
      case 2:
      case 3:
        tonePeriod[1] = (regs[2] | ((regs[3] & 0x0F) << 8)) ? (regs[2] | ((regs[3] & 0x0F) << 8)) : 1;
        break;
      case 4:
      case 5:
        tonePeriod[2] = (regs[4] | ((regs[5] & 0x0F) << 8)) ? (regs[4] | ((regs[5] & 0x0F) << 8)) : 1;
        break;
      case 6:
        noisePeriod = (regs[6] & 0x1F) ? (regs[6] & 0x1F) : 1;
        break;
      case 11:
      case 12:
        envPeriod = (regs[11] | (regs[12] << 8)) ? (regs[11] | (regs[12] << 8)) : 1;
        break;
      case 13:
        envShape = val & 0x0F;
        envStep = 0;
        envCounter = 0;
        cont = envShape & 0x08;
        att = envShape & 0x04;
        alt = envShape & 0x02;
        hold = envShape & 0x01;
        envVol = att ? 0 : 15;
        holding = false;
        break;
    }
  }

  void fillBuffer() {
    if (tickStep == 0) {
      int rate = sampleRate();
      if (rate > 0) setSampleRate(rate);
      else return;
    }

    int nextHead = (head + 1) % BUFFER_SIZE;
    while (nextHead != tail) {
      sampleBuffer[head] = calculateNextSample();
      head = nextHead;
      nextHead = (head + 1) % BUFFER_SIZE;
    }
  }

  void setSampleRate(int rate) {
    this->fabgl::WaveformGenerator::setSampleRate(rate);

    if (rate > 0) {
      tickStep = (uint32_t)(((uint64_t)psgClock << 16) / rate);
    } else {
      tickStep = (uint32_t)(((uint64_t)psgClock << 16) / SOUND_RATE);
    }
  }

private:
  inline int calculateNextSample() {
    uint32_t curR7 = regs[7];
    uint32_t curR8 = regs[8];
    uint32_t curR9 = regs[9];
    uint32_t curR10 = regs[10];
    uint32_t curTP0 = tonePeriod[0];
    uint32_t curTP1 = tonePeriod[1];
    uint32_t curTP2 = tonePeriod[2];
    uint32_t curNP = noisePeriod;

    tickAccum += tickStep;
    uint32_t ticks = tickAccum >> 16;
    tickAccum &= 0xFFFF;

    while (ticks--) {
      toneCounter[0] += 2;
      while (toneCounter[0] >= curTP0) {
        toneCounter[0] -= curTP0;
        toneOut ^= 1;
      }
      toneCounter[1] += 2;
      while (toneCounter[1] >= curTP1) {
        toneCounter[1] -= curTP1;
        toneOut ^= 2;
      }
      toneCounter[2] += 2;
      while (toneCounter[2] >= curTP2) {
        toneCounter[2] -= curTP2;
        toneOut ^= 4;
      }

      if (++noiseCounter >= curNP) {
        noiseCounter = 0;
        lfsr = (lfsr >> 1) | (((lfsr & 1) ^ ((lfsr >> 3) & 1)) << 16);
        noiseOut = lfsr & 1;
      }

      if (!holding && ++envCounter >= envPeriod) {
        envCounter = 0;
        stepEnvelope();
      }
    }

    uint32_t tMask = toneOut | curR7;
    uint32_t nMask = (noiseOut ? 0x07 : 0) | (curR7 >> 3);
    uint32_t mixMask = tMask & nMask;

    int volA = volTable[(curR8 & 0x10) ? envVol : (curR8 & 0x0F)];
    int volB = volTable[(curR9 & 0x10) ? envVol : (curR9 & 0x0F)];
    int volC = volTable[(curR10 & 0x10) ? envVol : (curR10 & 0x0F)];

    if ((curR7 & 0x09) == 0x01) volA >>= 1;
    if ((curR7 & 0x12) == 0x02) volB >>= 1;
    if ((curR7 & 0x24) == 0x04) volC >>= 1;

    int mixedSample = 0;
    if (mixMask & 1) mixedSample += volA;
    if (mixMask & 2) mixedSample += volB;
    if (mixMask & 4) mixedSample += volC;

    return (mixedSample >> 1) - 95;
  }

  int getSample() override {
    if (head == tail) {
      return lastSample;
    }

    lastSample = sampleBuffer[tail];
    tail = (tail + 1) % BUFFER_SIZE;
    return lastSample;
  }

  inline void stepEnvelope() {
    if (envStep < 15) {
      envStep++;
      envVol = att ? envStep : (15 - envStep);
    } else {
      if (!cont) {
        holding = true;
        envVol = 0;
      } else {
        if (hold) {
          holding = true;
          if (alt) att = !att;
          envVol = att ? 15 : 0;
        } else {
          envStep = 0;
          if (alt) att = !att;
          envVol = att ? 0 : 15;
        }
      }
    }
  }

  void setFrequency(int value) override {}
};
AY38910Generator psgGen;

void IRAM_ATTR msxPsgWrite(uint8_t reg, uint8_t v) { psgGen.writeReg(reg, v); }

void initDiskPSRAM() {
  disk_ram_a = (uint8_t*)ps_malloc(720 * 1024);
  disk_ram_b = (uint8_t*)ps_malloc(720 * 1024);
  drives[0].buffer = disk_ram_a;
  drives[0].size = 720 * 1024;
  drives[1].buffer = disk_ram_b;
  drives[1].size = 720 * 1024;
  memset(disk_ram_a, 0, 720 * 1024);
  memset(disk_ram_b, 0, 720 * 1024);
}

bool loadSdToPsram(int drive, String path) {
  File f = SD.open(path, FILE_READ);
  if (!f) return false;
  size_t readSize = f.read(drives[drive].buffer, 720 * 1024);
  f.close();
  if (readSize == 0) return false;

  strncpy(drive_filepath[drive], path.c_str(), sizeof(drive_filepath[drive]) - 1);
  drive_filepath[drive][sizeof(drive_filepath[drive]) - 1] = '\0';
  drive_imagesize[drive] = readSize;
  drives[drive].size = readSize;
  wd2793SetDisk(drive, drives[drive].buffer, readSize);
  return true;
}

bool savePsramToSd(int drive) {
  if (drive_filepath[drive][0] == '\0' || drive_imagesize[drive] == 0) {
  } else {
    File f = SD.open(drive_filepath[drive], FILE_WRITE);
    if (f) {
      size_t written = f.write(drives[drive].buffer, drive_imagesize[drive]);
      f.close();
      flashStatus("SAVE DISK PSRAM->SD OK", 2000);
      return true;
    }
  }
  flashStatus("SAVE DISK PSRAM->SD NG", 2000);
  return false;
}

void clearStatus() {
  uiFillRect(48, 193, 303, 199, UI_BLACK);
}

static uint32_t statusClearAt;

void flashStatus(const char* msg, int waitMs = 0) {
  statusClearAt = 0;
  clearStatus();
  uiText(48, 192, msg, UI_WHITE, UI_BLACK);
  if (waitMs > 0) {
    delay(waitMs);
    clearStatus();
  }
}

static void timedStatus(const char* msg, int ms) {
  flashStatus(msg);
  statusClearAt = millis() + ms;
  if (!statusClearAt) statusClearAt = 1;
}

void initSaveSystem() {
  uint8_t* base_ptr = (uint8_t*)ps_malloc(SAVE_BUFFER_SIZE * 5);
  if (base_ptr) {
    for (int i = 0; i < 5; i++) {
      psram_slots[i] = base_ptr + (SAVE_BUFFER_SIZE * i);
    }
  }
}

String getSavePath(int slotIdx) {
  String path = String(selectedRom);
  int lastSlash = path.lastIndexOf('/');
  if (lastSlash != -1) {
    path = path.substring(lastSlash + 1);
  }

  int dotIndex = path.lastIndexOf('.');
  String base = (dotIndex != -1) ? path.substring(0, dotIndex) : path;

  return SD_ROOT "/ROM/SAVE/" + base + String(slotIdx + 1) + ".sav";
}

void syncGametoPSRAM(int idx) {
  if (psram_slots[idx] == NULL) return;
  uint8_t* p = psram_slots[idx];

  for (int i = 0; i < 8; i++) memcpy(p + i * 0x2000, slot3_page[i], 0x2000);
  p += 65536;

  tempState.AF = cpu.af.w;
  tempState.BC = cpu.bc.w;
  tempState.DE = cpu.de.w;
  tempState.HL = cpu.hl.w;
  tempState.IX = cpu.ix.w;
  tempState.IY = cpu.iy.w;
  tempState.PC = cpu.pc.w;
  tempState.SPtr = cpu.sp.w;
  tempState.AF1 = cpu.af2;
  tempState.BC1 = cpu.bc2;
  tempState.DE1 = cpu.de2;
  tempState.HL1 = cpu.hl2;
  tempState.I = cpu.i;
  tempState.R = z80core_get_r(&cpu);
  tempState.IFF = (cpu.iff1 ? 0x01 : 0) | (cpu.iff2 ? 0x08 : 0) | (cpu.im == 1 ? 0x02 : cpu.im == 2 ? 0x04 : 0) | (cpu.halted ? 0x80 : 0);
  tempState.IRequest = 0xFFFF;
  tempState.primary_slot = slot_reg;
  for (int i = 0; i < 4; i++) tempState.rom_banks[i] = (uint8_t)carts[1].banks[i];

  memcpy(p, &tempState, sizeof(StateSaveData));
  p += sizeof(StateSaveData);

  memcpy(p, tmsVram, VRAM_SIZE);
  p += VRAM_SIZE;

  memcpy(p, &tms, VDP_SAVE_SIZE);
  p += VDP_SAVE_SIZE;

  memcpy(p, psg_regs, 16);
  p += 16;
  memcpy(p, &psg_address, 1);
  p += 1;

  memcpy(p, scc_waveform, 5 * 32);
  p += (5 * 32);
  memcpy(p, scc_f, sizeof(scc_f));
  p += sizeof(scc_f);
  memcpy(p, scc_v, sizeof(scc_v));
  p += sizeof(scc_v);
  memcpy(p, &scc_enable, 1);
  p += 1;
  memcpy(p, &carts[1].sccActive, 1);
  p += 1;
  memcpy(p, &psg2scc, 1);
  p += 1;

  memcpy(p, "S2v1", 4);
  p += 4;
  for (int i = 0; i < 4; i++) *p++ = (uint8_t)carts[2].banks[i];
  *p++ = carts[2].sccActive;
  *p++ = ssr3;
  memcpy(p, &fmpac, sizeof(fmpac));
  p += sizeof(fmpac);
}

void syncPSRAMtoGame(int idx) {
  if (psram_slots[idx] == NULL) return;
  uint8_t* p = psram_slots[idx];

  for (int i = 0; i < 8; i++) memcpy(slot3_page[i], p + i * 0x2000, 0x2000);
  p += 65536;

  StateSaveData state;
  memcpy(&state, p, sizeof(StateSaveData));
  p += sizeof(StateSaveData);

  cpu.af.w = state.AF;
  cpu.bc.w = state.BC;
  cpu.de.w = state.DE;
  cpu.hl.w = state.HL;
  cpu.ix.w = state.IX;
  cpu.iy.w = state.IY;
  cpu.pc.w = state.PC;
  cpu.sp.w = state.SPtr;
  cpu.af2 = state.AF1;
  cpu.bc2 = state.BC1;
  cpu.de2 = state.DE1;
  cpu.hl2 = state.HL1;
  cpu.i = state.I;
  cpu.r = cpu.r7 = state.R;
  cpu.iff1 = (state.IFF & 0x01) != 0;
  cpu.iff2 = (state.IFF & 0x08) != 0;
  cpu.im = (state.IFF & 0x04) ? 2 : (state.IFF & 0x02) ? 1 : 0;
  cpu.halted = (state.IFF & 0x80) != 0;
  cpu.ei_delay = 0;

  memcpy(tmsVram, p, VRAM_SIZE);
  p += VRAM_SIZE;
  memcpy(&tms, p, VDP_SAVE_SIZE);
  p += VDP_SAVE_SIZE;
  tmsLoaded(msxColours());

  memcpy(psg_regs, p, 16);
  p += 16;
  memcpy(&psg_address, p, 1);
  p += 1;
  memcpy(scc_waveform, p, 5 * 32);
  p += (5 * 32);
  memcpy(scc_f, p, sizeof(scc_f));
  p += sizeof(scc_f);
  memcpy(scc_v, p, sizeof(scc_v));
  p += sizeof(scc_v);
  memcpy(&scc_enable, p, 1);
  p += 1;
  memcpy(&carts[1].sccActive, p, 1);
  p += 1;
  memcpy(&psg2scc, p, 1);
  p += 1;

  slot_reg = state.primary_slot;
  for (int i = 0; i < 4; i++) {
    if (carts[1].mapper == MAPPER_RTYPE && i < 2) continue;
    if (carts[1].mapper == MAPPER_SCC || carts[1].mapper == MAPPER_FMPAC) break;
    cartSetBank(1, i, state.rom_banks[i]);
  }
  if (memcmp(p, "S2v1", 4) == 0) {
    p += 4;
    uint8_t b2[4];
    memcpy(b2, p, 4);
    p += 4;
    carts[2].sccActive = *p++;
    ssr3 = *p++;
    uint8_t* sram = fmpac.sram;
    memcpy(&fmpac, p, sizeof(fmpac));
    p += sizeof(fmpac);
    fmpac.sram = sram;
    for (int i = 0; i < 4; i++) {
      if (carts[2].mapper == MAPPER_RTYPE && i < 2) continue;
      if (carts[2].mapper == MAPPER_SCC || carts[2].mapper == MAPPER_FMPAC) break;
      cartSetBank(2, i, b2[i]);
    }
    if (fmpacSlot) fmpacUpdatePages();
  }
  updateMemoryMap();
}

void stateSavePSRAMtoSD(int idx) {
  String path = getSavePath(idx);
  if (!SD.exists(SD_ROOT)) SD.mkdir(SD_ROOT);
  if (!SD.exists(SD_ROOT "/ROM")) SD.mkdir(SD_ROOT "/ROM");
  if (!SD.exists(SD_ROOT "/ROM/SAVE")) SD.mkdir(SD_ROOT "/ROM/SAVE");

  File file = SD.open(path.c_str(), FILE_WRITE);
  if (file) {
    file.write(psram_slots[idx], SAVE_BUFFER_SIZE);
    file.close();
  }
}

void stateLoadSDtoPSRAM(int idx) {
  String path = getSavePath(idx);
  if (!SD.exists(path)) {
    flashStatus("NO SD FILE", 2000);
    return;
  }
  File file = SD.open(path.c_str(), FILE_READ);
  if (file) {
    file.read(psram_slots[idx], SAVE_BUFFER_SIZE);
    file.close();
  }
}

void clearKeyBuffer() {
  auto kb = PS2Controller.keyboard();
  while (kb->scancodeAvailable() > 0) {
    kb->getNextScancode(0);
    delay(10);
  }
}

void clearCanvasDouble() {
  vpClearRows(0, 199);
}

String showFileSelector(const char* title, const char* dirPath, const char* ext,
                        const std::vector<String>& extra, const String& current) {
  enum { K_UP, K_DIR, K_FILE, K_EXTRA };
  struct Item { String name; int kind; };
  auto kb = PS2Controller.keyboard();
  auto byName = [](const Item &a, const Item &b) { return strcasecmp(a.name.c_str(), b.name.c_str()) < 0; };
  String lowerExt = String(ext);
  lowerExt.toLowerCase();
  String sub = "", want = current;
  bool isExtra = false;
  for (const String& e : extra) if (e == current) isExtra = true;
  int slash = current.lastIndexOf('/');
  if (!isExtra && slash >= 0) { sub = current.substring(0, slash); want = current.substring(slash + 1); }

  for (;;) {
    String path = String(dirPath) + (sub == "" ? "" : "/" + sub);
    File dir = SD.open(path.c_str());
    if (!dir && sub != "") { sub = ""; want = ""; continue; }
    if (!dir) {
      SD.mkdir(SD_ROOT);
      SD.mkdir(dirPath);
      dir = SD.open(dirPath);
    }
    std::vector<Item> dirs, files;
    while (dir) {
      File file = dir.openNextFile();
      if (!file) break;
      String name = file.name();
      int s = name.lastIndexOf('/');
      if (s >= 0) name = name.substring(s + 1);
      if (name.length() && name[0] != '.' && name != "System Volume Information") {
        if (file.isDirectory()) {
          if (!(sub == "" && name == "SAVE" && strcmp(dirPath, SD_ROOT "/ROM") == 0))
            dirs.push_back({ name, K_DIR });
        } else {
          String lowerName = name;
          lowerName.toLowerCase();
          if (lowerName.endsWith(lowerExt) && !(sub == "" && (name == "MSX.ROM" || name == "DISK.ROM")))
            files.push_back({ name, K_FILE });
        }
      }
      file.close();
    }
    if (dir) dir.close();
    std::sort(dirs.begin(), dirs.end(), byName);
    std::sort(files.begin(), files.end(), byName);
    std::vector<Item> items;
    if (sub == "") for (const String& e : extra) items.push_back({ e, K_EXTRA });
    else items.push_back({ "..", K_UP });
    items.insert(items.end(), dirs.begin(), dirs.end());
    items.insert(items.end(), files.begin(), files.end());
    if (items.empty()) return "";

    int cursor = 0, topIndex = 0;
    const int maxRows = 17;
    for (int i = 0; i < (int)items.size(); i++)
      if (items[i].name == want) { cursor = i; break; }
    bool isBreak = false, redrawn = true, changeDir = false;
    int shownTop = -1, shownCursor = -1;
    auto drawItem = [&](int idx) {
      int y = 27 + (idx - topIndex) * 9;
      uiFillRect(56, y - 1, 319, y + 7, UI_BLUE);
      if (idx < 0 || idx >= (int)items.size()) return;
      const Item &it = items[idx];
      bool plain = it.kind == K_FILE || it.kind == K_EXTRA;
      String label = plain ? it.name : it.name + "/";
      if (label.length() > 32) label = label.substring(0, 32);
      uint8_t fg = (idx == cursor) ? UI_YELLOW : (plain ? UI_WHITE : UI_CYAN);
      uiText(64, y, label.c_str(), fg, UI_BLUE);
    };

    while (!changeDir) {
      if (redrawn) {
        if (cursor < topIndex) topIndex = cursor;
        if (cursor >= topIndex + maxRows) topIndex = cursor - maxRows + 1;
        if (shownTop < 0) {
          uiFillRect(0, 0, 319, 199, UI_BLUE);
          uiText(48, 5, title, UI_WHITE, UI_BLUE);
          String shown = path + "/";
          if (shown.length() > 34) shown = "..." + shown.substring(shown.length() - 31);
          uiText(48, 15, shown.c_str(), UI_CYAN, UI_BLUE);
        }
        if (shownTop < 0 || topIndex != shownTop) {
          for (int i = 0; i < maxRows; ++i) drawItem(topIndex + i);
        } else if (cursor != shownCursor) {
          drawItem(shownCursor);
          drawItem(cursor);
        }
        shownTop = topIndex;
        shownCursor = cursor;
        redrawn = false;
      }

      {
        while (!changeDir) {
          int sc;
          if (kb && kb->scancodeAvailable() > 0) {
            sc = kb->getNextScancode(0);
            if (sc == 0xF0) {
              isBreak = true;
              continue;
            }
            if (sc == 0xE0) continue;
          } else {
            bool e0;
            sc = joyMenuScancode(joyMenuPoll(), &e0);
            if (!sc) break;
          }

          if (!isBreak) {
            int n = (int)items.size();
            if (sc == 0x75 && cursor > 0) {
              cursor--;
              redrawn = true;
            } else if (sc == 0x72 && cursor < n - 1) {
              cursor++;
              redrawn = true;
            } else if (sc == 0x7D) {
              cursor = cursor - maxRows < 0 ? 0 : cursor - maxRows;
              redrawn = true;
            } else if (sc == 0x7A) {
              cursor = cursor + maxRows >= n ? n - 1 : cursor + maxRows;
              redrawn = true;
            } else if (sc == 0x76) {
              clearCanvasDouble();
              clearKeyBuffer();
              return "";
            } else if ((sc == 0x66 && sub != "") || (sc == 0x5A && items[cursor].kind == K_UP)) {
              int p = sub.lastIndexOf('/');
              want = p >= 0 ? sub.substring(p + 1) : sub;
              sub = p >= 0 ? sub.substring(0, p) : "";
              changeDir = true;
            } else if (sc == 0x5A && items[cursor].kind == K_DIR) {
              sub = sub == "" ? items[cursor].name : sub + "/" + items[cursor].name;
              want = "";
              changeDir = true;
            } else if (sc == 0x5A) {
              String res = (items[cursor].kind == K_EXTRA || sub == "") ? items[cursor].name : sub + "/" + items[cursor].name;
              clearCanvasDouble();
              return res;
            }
          }
          isBreak = false;
        }
      }
      if (!changeDir) delay(10);
    }
  }
}

void handleDiskSelect(int drive) {
  char title[32];
  sprintf(title, "--- SELECT %c (ESC TO EXIT) ---", (drive == 0) ? 'A' : 'B');
  String cur = strncmp(drive_filepath[drive], SD_ROOT "/DISK/", sizeof(SD_ROOT "/DISK/") - 1) == 0 ? String(drive_filepath[drive] + sizeof(SD_ROOT "/DISK/") - 1) : String("");
  String selected = showFileSelector(title, SD_ROOT "/DISK", ".DSK", {}, cur);
  if (selected != "") {
    if (loadSdToPsram(drive, SD_ROOT "/DISK/" + selected)) {
      flashStatus("LOAD SUCCESS", 1000);
    } else {
      flashStatus("LOAD ERROR!", 2000);
    }
  }
}

static const char* ITEM_NONE = "<NONE>";
static const char* ITEM_SCC = "<SCC>";
static const char* ITEM_FMPAC = "<FM-PAC>";
static String bootSlot[2] = { "", "" };
static String bootDisk[2] = { "", "" };
static bool bootDiskBios = true, bootDiskBiosManual = false;
static int bootMouse = 0;

static const char* JOYKEY_FILE = SD_ROOT "/JOYKEY.CFG";
static void loadJoyKey() {
  File f = SD.open(JOYKEY_FILE, FILE_READ);
  if (!f) return;
  uint8_t b[3];
  int n = f.read(b, 3);
  f.close();
  auto ok = [](uint8_t v) { return v == 0xFF || (v >> 4) <= 10; };
  if (n == 1 && ok(b[0])) joyKey[2] = b[0];
  else if (n == 3) for (int i = 0; i < 3; i++) if (ok(b[i])) joyKey[i] = b[i];
}
static void saveJoyKey() {
  File f = SD.open(JOYKEY_FILE, FILE_WRITE);
  if (!f) return;
  f.write(joyKey, 3);
  f.close();
}

static bool isRomItem(const String& s) { return s != "" && s != ITEM_SCC && s != ITEM_FMPAC; }

static void bootAutoDiskBios() {
  if (bootDiskBiosManual) return;
  bootDiskBios = !(isRomItem(bootSlot[0]) || isRomItem(bootSlot[1])) || bootDisk[0] != "" || bootDisk[1] != "";
}

static String slotLabel(const String& s) {
  if (s == ITEM_SCC) return "SCC (NO ROM)";
  if (s == ITEM_FMPAC) return "FM-PAC";
  return s;
}

static void kbdLoad() {
  kbdNow = emuSettingGet("kbd", (int)KEYBORD_MAP);
  if (kbdNow < 0 || kbdNow >= KEYBOARD_LAYOUTS) kbdNow = (int)KEYBORD_MAP;
  kbdSel = kbdNow;
}
static void kbdStep(int dir) {
  const int s = (kbdSel + (dir < 0 ? KEYBOARD_LAYOUTS - 1 : 1)) % KEYBOARD_LAYOUTS;
  if (emuSettingPut("kbd", s)) kbdSel = s;
}

static const int MENU_KBD = 9, MENU_SD = 10, MENU_Y0 = 22;
#if EMU_SWITCH
static const int MENU_NEXT = 11, MENU_RUN = 12, MENU_DY = 11;
static int emuNext = -1;
#else
static const int MENU_RUN = 11, MENU_DY = 12;
#endif
static char menuShown[MENU_RUN + 3][56];
static bool menuValid = false;
static void bootMenuInvalidate() { menuValid = false; }

static void bootMenuDraw(int cursor, bool hasDiskRom, const char* msg, bool capture) {
  static const int X0 = 8, X1 = 311, Y0 = MENU_Y0, DY = MENU_DY;
  static const char* mouseName[3] = { "NONE", "PORT 1", "PORT 2" };
  if (!menuValid) {
    uiFillRect(0, 0, 319, 199, UI_BLUE);
    uiText(X0, 12, "MSX BOOT MENU", UI_WHITE, UI_BLUE);
    memset(menuShown, 0, sizeof(menuShown));
    menuValid = true;
  }
  for (int i = 0; i <= MENU_RUN; i++) {
    char line[48];
    switch (i) {
      case 0: snprintf(line, sizeof(line), "Slot1    : %.24s", slotLabel(bootSlot[0]).c_str()); break;
      case 1: snprintf(line, sizeof(line), "Slot2    : %.24s", slotLabel(bootSlot[1]).c_str()); break;
      case 2: snprintf(line, sizeof(line), "Disk BIOS: %s", !hasDiskRom ? "OFF (NO DISK.ROM)" : bootDiskBios ? "ON" : "OFF"); break;
      case 3: snprintf(line, sizeof(line), "DiskA    : %.24s", bootDisk[0].c_str()); break;
      case 4: snprintf(line, sizeof(line), "DiskB    : %.24s", bootDisk[1].c_str()); break;
      case 5: snprintf(line, sizeof(line), "Mouse    : %s", mouseName[bootMouse]); break;
      case 6: case 7: case 8:
        snprintf(line, sizeof(line), "Joy B%d   : %s", i - 5, (capture && i == cursor) ? "PRESS A KEY..." : msxKeyName(joyKey[i - 6]));
        break;
      case MENU_KBD:
        snprintf(line, sizeof(line), "Keyboard : %s%s", KBD_NAME[kbdSel], kbdSel == kbdNow ? ""
                 : strlen(KBD_NAME[kbdSel]) + 14 <= 25 ? " (AFTER RESET)" : " (RESET)");
        break;
      case MENU_SD: { char m[26]; emuSdLabel(m, sizeof(m)); snprintf(line, sizeof(line), "SD       : %s", m); break; }
#if EMU_SWITCH
      case MENU_NEXT: { char m[28]; emuNextLabel(emuNext, "MSX", m, sizeof(m)); snprintf(line, sizeof(line), "Next     : %s", m); break; }
#endif
      case MENU_RUN: snprintf(line, sizeof(line), "Run"); break;
    }
    bool sel = (i == cursor);
    char shown[56];
    snprintf(shown, sizeof(shown), "%c%s", sel ? (capture ? 'C' : 'S') : 'N', line);
    if (strcmp(shown, menuShown[i]) == 0) continue;
    strcpy(menuShown[i], shown);
    int y = Y0 + i * DY;
    uint8_t bg = !sel ? UI_BLUE : capture ? UI_YELLOW : UI_WHITE;
    uiFillRect(X0 - 4, y - (DY - 10), X1, y + 9, bg);
    uiText(X0, y, line, sel ? UI_BLUE : UI_WHITE, bg);
  }
  const char* help = capture ? "PRESS A KEY (F6-F12:CANCEL)"
                   : (cursor >= 6 && cursor <= 8) ? "ENTER:SET KEY BS:NONE (MOUSE PAD)"
                   : (cursor == MENU_KBD || cursor == MENU_SD) ? "LEFT/RIGHT:CHANGE (AFTER RESET)"
#if EMU_SWITCH
                   : cursor == MENU_NEXT ? "LEFT/RIGHT:SELECT ENTER:DECIDE"
#endif
                                                  : "UP/DOWN:SELECT ENTER:CHANGE/RUN";
  const char* texts[2] = { help, msg ? msg : "" };
  for (int k = 0; k < 2; k++) {
    if (strcmp(texts[k], menuShown[MENU_RUN + 1 + k]) == 0) continue;
    snprintf(menuShown[MENU_RUN + 1 + k], sizeof(menuShown[0]), "%s", texts[k]);
    int y = k ? 200 - 20 : 200 - 34;
    uiFillRect(X0 - 4, y - 1, 319, y + 8, UI_BLUE);
    uiText(X0, y, texts[k], k ? UI_WHITE : UI_CYAN, UI_BLUE);
  }
}

static void bootMenu(bool hasDiskRom, bool hasFmPac) {
  auto kb = PS2Controller.keyboard();
  std::vector<int> items = { 0, 1 };
#ifdef USE_FDC
  if (hasDiskRom) { items.push_back(2); items.push_back(3); items.push_back(4); }
#endif
  items.push_back(5);
  items.push_back(6);
  items.push_back(7);
  items.push_back(8);
  items.push_back(MENU_KBD);
  items.push_back(MENU_SD);
#if EMU_SWITCH
  items.push_back(MENU_NEXT);
#endif
  items.push_back(MENU_RUN);
  int pos = 0;
  const char* msg = nullptr;
  bool isBreak = false, isE0 = false, redraw = true, capture = false;
#if EMU_SWITCH
  emuNext = emuNextInit("MSX");
#endif
  clearKeyBuffer();
  bootMenuInvalidate();
  for (;;) {
    if (redraw) { bootAutoDiskBios(); bootMenuDraw(items[pos], hasDiskRom, msg, capture); redraw = false; }
    for (;;) {
      int sc;
      bool e0;
      if (kb && kb->scancodeAvailable() > 0) {
        sc = kb->getNextScancode(0);
        if (sc == 0xF0) { isBreak = true; continue; }
        if (sc == 0xE0) { isE0 = true; continue; }
        e0 = isE0;
        isE0 = false;
        if (isBreak) { isBreak = false; continue; }
      } else if (!capture && (sc = joyMenuScancode(joyMenuPoll(), &e0)) != 0) {
      } else break;
      if (capture) {
        uint8_t rb = e0 ? key_map_e0[sc & 0xFF] : key_map[sc & 0xFF];
        if (rb != 0xFF) { joyKey[items[pos] - 6] = rb; saveJoyKey(); }
        capture = false;
        redraw = true;
        continue;
      }
      if (sc == 0x75)      { pos = (pos + (int)items.size() - 1) % (int)items.size(); redraw = true; }
      else if (sc == 0x72) { pos = (pos + 1) % (int)items.size(); redraw = true; }
#if EMU_SWITCH
      else if (items[pos] == MENU_NEXT && (sc == 0x6B || sc == 0x7D)) { emuNext = emuNextStep(emuNext, -1, "MSX"); redraw = true; }
      else if (items[pos] == MENU_NEXT && (sc == 0x74 || sc == 0x7A)) { emuNext = emuNextStep(emuNext, 1, "MSX"); redraw = true; }
      else if (sc == 0x5A && items[pos] == MENU_NEXT) { msg = emuNextCommit(emuNext) ? nullptr : "NEXT.TXT WRITE ERROR"; redraw = true; }
#endif
      else if (items[pos] == MENU_SD && (sc == 0x6B || sc == 0x7D)) { emuSdStep(-1); redraw = true; }
      else if (items[pos] == MENU_SD && (sc == 0x74 || sc == 0x7A || sc == 0x5A)) { emuSdStep(1); redraw = true; }
      else if (items[pos] == MENU_KBD && (sc == 0x6B || sc == 0x7D)) { kbdStep(-1); redraw = true; }
      else if (items[pos] == MENU_KBD && (sc == 0x74 || sc == 0x7A || sc == 0x5A)) { kbdStep(1); redraw = true; }
      else if (sc == 0x66 && items[pos] >= 6 && items[pos] <= 8) { joyKey[items[pos] - 6] = 0xFF; saveJoyKey(); redraw = true; }
      else if (sc == 0x5A) {
        int it = items[pos];
        msg = nullptr;
        if (it == 0 || it == 1) {
          std::vector<String> extra = { ITEM_NONE, ITEM_SCC };
          if (it == 1 && hasFmPac) extra.push_back(ITEM_FMPAC);
          bootMenuInvalidate();
          String sel = showFileSelector(it ? "-- SELECT ROM FOR SLOT 2 --" : "-- SELECT ROM FOR SLOT 1 --", SD_ROOT "/ROM", ".ROM", extra,
                                        bootSlot[it] == "" ? String(ITEM_NONE) : bootSlot[it]);
          if (sel != "") bootSlot[it] = (sel == ITEM_NONE) ? "" : sel;
        } else if (it == 2) {
          bootDiskBios = !bootDiskBios;
          bootDiskBiosManual = true;
        } else if (it == 3 || it == 4) {
          int d = it - 3;
          bootMenuInvalidate();
          String sel = showFileSelector(d ? "-- SELECT DISK FOR DRIVE B --" : "-- SELECT DISK FOR DRIVE A --",
                                        SD_ROOT "/DISK", ".DSK", { ITEM_NONE }, bootDisk[d] == "" ? String(ITEM_NONE) : bootDisk[d]);
          if (sel != "") bootDisk[d] = (sel == ITEM_NONE) ? "" : sel;
        } else if (it == 5) {
          bootMouse = (bootMouse + 1) % 3;
        } else if (it >= 6 && it <= 8) {
          capture = true;
        } else if (it == MENU_RUN) {
          bootAutoDiskBios();
          bootMenuDraw(it, hasDiskRom, "LOADING...", false);
          msg = nullptr;
#ifdef USE_FDC
          if (hasDiskRom && bootDiskBios) {
            for (int d = 0; d < 2 && !msg; d++)
              if (bootDisk[d] != "" && !loadSdToPsram(d, SD_ROOT "/DISK/" + bootDisk[d])) msg = d ? "DISKB LOAD ERROR" : "DISKA LOAD ERROR";
          }
#endif
          if (!msg) {
            selectedRom = isRomItem(bootSlot[0]) ? SD_ROOT "/ROM/" + bootSlot[0] : isRomItem(bootSlot[1]) ? SD_ROOT "/ROM/" + bootSlot[1] : "";
            return;
          }
        }
        clearKeyBuffer();
        redraw = true;
      }
    }
    delay(10);
  }
}

static uint8_t msxLeds() {
  static bool kanaManaged = false;
  if (psg_regs[15] & 0x80) kanaManaged = true;
  return (!(ppi_c & 0x40) ? 1 : 0) | ((kanaManaged && !(psg_regs[15] & 0x80)) ? 2 : 0);
}
static uint8_t kbdKept[32];
static int kbdKeptHead = 0, kbdKeptCount = 0;
static bool kbdLedByte(uint8_t b) {
  fabgl::PS2Controller::sendData(b, 0);
  for (uint32_t t0 = millis(); millis() - t0 < 500; ) {
    int r = fabgl::PS2Controller::getData(0, 10);
    if (r == 0xFA) return true;
    if (r >= 0 && r != 0xFE && kbdKeptCount < (int)sizeof(kbdKept)) kbdKept[(kbdKeptHead + kbdKeptCount++) % sizeof(kbdKept)] = (uint8_t)r;
  }
  return false;
}
static void kbdSetLeds(bool capsLock, bool scrollLock) {
  fabgl::PS2Controller::lock(0, -1);
  {
    fabgl::PS2PortAutoDisableRX mouseOff(1);
    if (kbdLedByte(0xED)) kbdLedByte((scrollLock ? 1 : 0) | (capsLock ? 4 : 0));
  }
  fabgl::PS2Controller::unlock(0);
}
static int kbdAvailable(fabgl::Keyboard *kb) { return kbdKeptCount + kb->scancodeAvailable(); }
static int kbdNextScancode(fabgl::Keyboard *kb) {
  if (kbdKeptCount > 0) {
    uint8_t b = kbdKept[kbdKeptHead];
    kbdKeptHead = (kbdKeptHead + 1) % (int)sizeof(kbdKept);
    kbdKeptCount--;
    return b;
  }
  return kb->getNextScancode(0);
}
void updateKeyboard() {
  static bool isBreak = false;
  static bool isE0 = false;
  static bool isShift = false;
  static bool f6_held = false;
  static bool f7_held = false;
  static bool f8_held = false;
  static bool f9_held = false;
  static bool f10_held = false;
  static bool f11_held = false;
  static bool f12_held = false;

  auto kb = PS2Controller.keyboard();
  if (!kb) return;
  {
    static uint8_t ledShown = 0xFF;
    const uint8_t led = msxLeds();
    if (led != ledShown) { ledShown = led; kbdSetLeds((led & 1) != 0, (led & 2) != 0); }
  }
  int count = kbdAvailable(kb);
  if (count <= 0) return;

  while (count--) {
    int sc = kbdNextScancode(kb);
    if (sc == -1) break;
    if (sc == 0xF0) {
      isBreak = true;
      continue;
    }
    if (sc == 0xE0) {
      isE0 = true;
      continue;
    }
    if (sc == 0x12 || sc == 0x59) {
      isShift = !isBreak;
    }

    if (isPaused && !isBreak && !isE0 && currentSaveMode != SaveMode::NONE) {
      int slot = -1;
      if (sc == 0x16) slot = 0;
      else if (sc == 0x1E) slot = 1;
      else if (sc == 0x26) slot = 2;
      else if (sc == 0x25) slot = 3;
      else if (sc == 0x2E) slot = 4;

      if (slot != -1) {
        char msg[32];
        switch (currentSaveMode) {
          case SaveMode::GAME_TO_PSRAM:
            syncGametoPSRAM(slot);
            sprintf(msg, "SLOT %d: QUICK SAVED", slot + 1);
            break;
          case SaveMode::PSRAM_TO_GAME:
            syncPSRAMtoGame(slot);
            sprintf(msg, "SLOT %d: RESTORED", slot + 1);
            break;
          case SaveMode::PSRAM_TO_SD:
            stateSavePSRAMtoSD(slot);
            sprintf(msg, "SLOT %d: PSRAM -> SD", slot + 1);
            break;
          case SaveMode::SD_TO_PSRAM:
            stateLoadSDtoPSRAM(slot);
            sprintf(msg, "SLOT %d: SD -> PSRAM", slot + 1);
            break;
        }
        flashStatus(msg, 1000);
        flashStatus("PAUSED!", 0);
        currentSaveMode = SaveMode::NONE;
        isBreak = false;
        isE0 = false;
        continue;
      }
    }

    if (sc == 0x0B) {
      if (!isBreak && !f6_held) {
        f6_held = true;
        cpuSpeed = (cpuSpeed + 1) % 3;
        cpuCyclesPerLine = CPU_SPEEDS[cpuSpeed];
        timedStatus(CPU_SPEED_NAMES[cpuSpeed], 500);
      } else if (isBreak) f6_held = false;
    } else if (sc == 0x83) {
      if (!isBreak && !f7_held) {
        f7_held = true;
        if (isShift) {
        } else {
        }
      } else if (isBreak) f7_held = false;
    } else if (sc == 0x0A) {
      if (!isBreak && !f8_held) {
        f8_held = true;
        if (!isShift) {
          if (!psg2scc && !scc_enable) {
            psg2scc = true;
            flashStatus("SCC ON", 1000);
          } else {
            psg2scc = false;
            scc_enable = false;
            for (int i = 0; i < 5; i++) scc_ch[i]->setVolume(0);
            flashStatus("SCC OFF", 1000);
          }
        } else {
          tms.limit_sprites = !tms.limit_sprites;
          flashStatus(tms.limit_sprites ? "LIMIT SPRITES" : "NO LIMIT SPRITES", 1000);
        }
      } else if (isBreak) f8_held = false;
    } else if (sc == 0x01) {
#ifdef USE_FDC
      if (!isBreak && !f9_held) {
        f9_held = true;
        if (isPaused) {
          if (!isShift) {
            handleDiskSelect(0);
            f9_held = isShift = false;
            for (int i = 0; i < 12; i++) msx_key_matrix[i] = 0xFF;
            keyHostClear();
          } else {
            savePsramToSd(0);
          }
        }
      } else if (isBreak) {
        f9_held = false;
      }
#endif
    } else if (sc == 0x09) {
      if (!isBreak && !f10_held) {
        f10_held = true;
        if (!isShift) {
          if (isPaused) {
            currentSaveMode = SaveMode::SD_TO_PSRAM;
            flashStatus("LOAD SD->PSRAM: SELECT 1-5", 0);
          }
        } else {
          if (isPaused) {
            currentSaveMode = SaveMode::PSRAM_TO_SD;
            flashStatus("SAVE PSRAM->SD: SELECT 1-5", 0);
          }
        }

      } else if (isBreak) f10_held = false;
    } else if (sc == 0x78) {
      if (!isBreak && !f11_held) {
        f11_held = true;
        if (!isShift) {
          if (isPaused) {
            currentSaveMode = SaveMode::PSRAM_TO_GAME;
            flashStatus("RESTORE PSRAM: SELECT 1-5", 0);
          }
        } else {
          if (isPaused) {
            currentSaveMode = SaveMode::GAME_TO_PSRAM;
            flashStatus("QUICK SAVE: SELECT 1-5", 0);
          }
        }
      } else if (isBreak) f11_held = false;
    } else if (sc == 0x07) {
      if (!isBreak && !f12_held) {
        f12_held = true;

        if (isShift) {
          ESP.restart();
        } else {
          isPaused = !isPaused;
          currentSaveMode = SaveMode::NONE;
          if (!isPaused) {
            clearStatus();
            currentSaveMode = SaveMode::NONE;
          } else {
            while (!cpuStopped) delay(1);
            flashStatus("PAUSED!", 0);
          }
        }
      } else if (isBreak) f12_held = false;
    }

    int row = -1, bit = -1;
    uint8_t res = isE0 ? key_map_e0[sc & 0xFF] : key_map[sc & 0xFF];
    if (res != 0xFF) {
      row = res >> 4;
      bit = res & 0x0F;
    }

    if (row >= 0 && row < 12) {
      keyHostSet(sc & 0xFF, isE0, !isBreak);
      if (!isBreak) msx_key_matrix[row] &= ~(1 << bit);
      else if (!keyHostAny(res)) msx_key_matrix[row] |= (1 << bit);
    }

    isBreak = false;
    isE0 = false;
  }
}

static volatile uint8_t joyKeyState = 0x7F;
void IRAM_ATTR updateController(bool hold) {
  static uint8_t last1 = 0x7F, last2 = 0x7F;
  uint8_t j1 = hold ? last1 : 0x7F, j2 = hold ? last2 : 0x7F;
  while (Serial1.available() > 0) {
    const uint8_t b = Serial1.read();
    if (b & 0x80) j2 = b & 0x7F;
    else j1 = b & 0x7F;
  }
  last1 = j1; last2 = j2;
  joy_bits1 = (mousePort == 1 ? 0x7F : j1) & 0x3F;
  joy_bits2 = (mousePort == 2 ? 0x7F : j2) & 0x3F;
  joyKeyState = mousePort == 2 ? j2 : j1;
}

MapperType detectMapper(const char* filename, uint32_t size) {
  if (size <= 0x8000) return MAPPER_NONE;
  const char* base = strrchr(filename, '/');
  String up = String(base ? base + 1 : filename);
  up.toUpperCase();
  if (up.indexOf("(A16)") >= 0) return MAPPER_ASCII16;
  if (up.indexOf("(A8)") >= 0 || up.indexOf("(A)") >= 0) return MAPPER_ASCII8;
  if (up.indexOf("(K)") >= 0) return MAPPER_KONAMI;
  if (up.indexOf("(R)") >= 0) return MAPPER_RTYPE;
  return MAPPER_NONE;
}

class YM2413Generator : public fabgl::WaveformGenerator {
private:
  OPLL* opll = nullptr;
  int16_t sampleBuffer[BUFFER_SIZE];
  volatile int head = 0, tail = 0;
  int lastSample = 0;
  static const int LP_SHIFT = SOUND_RATE >= 32768 ? 3 : 2;
  static const int FM_SHIFT = 5;
  static const int FM_CLIP = 250;
  int32_t lpState = 0;
  struct FMCommand { uint8_t adr, val; };
  static const int CMD_QUEUE_SIZE = 128;
  FMCommand cmdQueue[CMD_QUEUE_SIZE];
  volatile int cmdHead = 0, cmdTail = 0;

public:
  volatile bool touched = false;
  YM2413Generator() { opll = OPLL_new(3579545, SOUND_RATE); }
  void writePort(uint8_t isData, uint8_t val) {
    touched = true;
    int n = (cmdHead + 1) % CMD_QUEUE_SIZE;
    if (n != cmdTail) { cmdQueue[cmdHead] = { isData, val }; cmdHead = n; }
  }
  void fillBuffer() {
    if (!opll || !touched) return;
    while (cmdTail != cmdHead) {
      FMCommand c = cmdQueue[cmdTail];
      OPLL_writeIO(opll, c.adr, c.val);
      cmdTail = (cmdTail + 1) % CMD_QUEUE_SIZE;
    }
    int nextHead = (head + 1) % BUFFER_SIZE;
    while (nextHead != tail) {
      int32_t raw = OPLL_calc(opll);
      lpState += (raw - lpState) >> LP_SHIFT;
      int32_t s = lpState >> FM_SHIFT;
      if (s > FM_CLIP) s = FM_CLIP; else if (s < -FM_CLIP) s = -FM_CLIP;
      sampleBuffer[head] = (int16_t)s;
      head = nextHead;
      nextHead = (head + 1) % BUFFER_SIZE;
    }
  }
  int getSample() override {
    if (head == tail) return lastSample;
    lastSample = sampleBuffer[tail];
    tail = (tail + 1) % BUFFER_SIZE;
    return lastSample;
  }
  void setFrequency(int value) override {}
};
YM2413Generator* fmGen = nullptr;

void fmWrite(int port, uint8_t v) {
  if (fmGen) fmGen->writePort(port, v);
}

static bool loadCartridge(int s, const String& path) {
  File romFile = SD.open(path.c_str());
  if (!romFile) return false;
  uint32_t size = romFile.size();
  Serial.printf("Loading Game ROM (slot %d): %s (%d bytes)\n", s, path.c_str(), size);
  uint8_t header0[2] = { 0, 0 }, header23[2] = { 0, 0 };
  romFile.seek(0);
  romFile.read(header0, 2);
  romFile.seek(384 * 1024 - 16 * 1024);
  romFile.read(header23, 2);
  if (!((header0[0] == 'A' && header0[1] == 'B') || (header23[0] == 'A' && header23[1] == 'B'))) {
    Serial.printf("Warning: No 'AB' header in [%s]! This might be a raw data or corrupted.\n", path.c_str());
    romFile.close();
    return false;
  }
  uint32_t rs = 0x2000;
  while (rs < size) rs <<= 1;
  uint8_t* rom = (uint8_t*)ps_malloc(rs);
  if (!rom) { romFile.close(); return false; }
  memset(rom, 0xFF, rs);
  romFile.seek(0);
  romFile.read(rom, size);
  romFile.close();
  MapperType m = detectMapper(path.c_str(), size);
  const char* mapperNames[] = { "NONE", "KONAMI", "ASCII8", "ASCII16", "RTYPE", "SCC", "FMPAC" };
  Serial.printf("Mapper: %s\n", mapperNames[m]);
  cartInsert(s, rom, rs, m);
  return true;
}

static const char* FMPAC_SRAM_FILE = SD_ROOT "/FMPAC.PAC";
static const char FMPAC_SRAM_HEADER[17] = "PAC2 BACKUP DATA";

static bool loadFmPac(int s) {
  File f = SD.open(SD_ROOT "/FMPAC.ROM");
  if (!f) return false;
  uint32_t size = f.size();
  uint32_t rs = 0x4000;
  while (rs < size) rs <<= 1;
  uint8_t* rom = (uint8_t*)ps_malloc(rs);
  fmpac.sram = (uint8_t*)ps_malloc(0x2000);
  if (!rom || !fmpac.sram) { f.close(); return false; }
  memset(rom, 0xFF, rs);
  f.read(rom, size);
  f.close();
  memset(fmpac.sram, 0xFF, 0x2000);
  File pf = SD.open(FMPAC_SRAM_FILE, FILE_READ);
  if (pf) {
    char h[16];
    if (pf.read((uint8_t*)h, 16) == 16 && memcmp(h, FMPAC_SRAM_HEADER, 16) == 0) {
      pf.read(fmpac.sram, 0x1FFE);
      Serial.println("FM-PAC SRAM loaded");
    }
    pf.close();
  }
  cartInsert(s, rom, rs, MAPPER_FMPAC);
  if (!fmGen) {
    fmGen = new YM2413Generator();
    soundGenerator.attach(fmGen);
    fmGen->enable(true);
  }
  Serial.printf("Slot %d: FM-PAC (%u bytes)\n", s, (unsigned)size);
  return true;
}

static void saveFmPacSramIfChanged() {
  static uint32_t lastWrites = 0, changedAt = 0;
  static bool pending = false;
  if (!fmpacSlot || !fmpac.sram) return;
  uint32_t w = fmpacSramWrites;
  if (w != lastWrites) { lastWrites = w; changedAt = millis(); pending = true; return; }
  if (!pending || millis() - changedAt < 2000) return;
  pending = false;
  File f = SD.open(FMPAC_SRAM_FILE, FILE_WRITE);
  if (!f) return;
  f.write((const uint8_t*)FMPAC_SRAM_HEADER, 16);
  f.write(fmpac.sram, 0x1FFE);
  f.close();
}

static bool mouseOn = false;
static void updateMouse() {
  if (!mouseOn) return;
  auto m = PS2Controller.mouse();
  if (!m) return;
  while (m->deltaAvailable()) {
    MouseDelta d;
    if (!m->getNextDelta(&d, 0)) break;
    mouse_x += d.deltaX;
    mouse_y += d.deltaY;
    mouse_buttons = (d.buttons.left ? 1 : 0) | (d.buttons.right ? 2 : 0);
  }
}

void IRAM_ATTR cpuTask(void* pvParameters) {
  const int64_t frameTimeUs = 16684;
  int64_t nextFrameTime = esp_timer_get_time();
  int64_t now;
  int64_t waitTime;
  bool noWait = false, prevNoWait = false;

  while (1) {
    cpuStopped = false;
    if (isPaused) {
      cpuStopped = true;
      vTaskDelay(10 / portTICK_PERIOD_MS);
      nextFrameTime = esp_timer_get_time();
      continue;
    }

    updateController(prevNoWait);
    prevNoWait = noWait;
    nextFrameTime += frameTimeUs;

    msx1RunFrame(&frameReady);

    now = esp_timer_get_time();
    waitTime = nextFrameTime - now;
    noWait = waitTime <= 0;

    if (waitTime > 0) {
      if (waitTime >= 1000) {
        vTaskDelay(pdMS_TO_TICKS(waitTime / 1000));
      }
      while (esp_timer_get_time() < nextFrameTime) {
        asm volatile("nop");
      }
    }
  }
}

#ifndef BOARD_HAS_PSRAM
bool psramEnable() {
  if (esp_spiram_init() != ESP_OK) return false;
  esp_spiram_init_cache();
  if (!esp_spiram_test()) return false;
  if (esp_spiram_add_to_heapalloc() != ESP_OK) return false;
  heap_caps_malloc_extmem_enable(CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL);
  return true;
}
#endif

void setup() {
  Serial.begin(115200);
#ifndef BOARD_HAS_PSRAM
  Serial.printf("PSRAM: %s\n", psramEnable() ? "enabled by the sketch" : "init FAILED");
#endif
  setCpuFrequencyMhz(240);
  disableCore0WDT();
  disableCore1WDT();
  rtc_wdt_protect_off();
  rtc_wdt_disable();
  esp_task_wdt_delete(NULL);
  delay(100);

  PS2Controller.begin(PS2Preset::KeyboardPort0_MousePort1, fabgl::KbdMode::NoVirtualKeys);
  PS2Controller.keyboard()->begin(GPIO_NUM_33, GPIO_NUM_32, false, false);

  auto kb = PS2Controller.keyboard();
  for (int i = 0; i < 12; i++) {
    msx_key_matrix[i] = 0xFF;
  }
  kbdLoad();
  initKeyMap((KeyboardLayout)kbdNow);

  initSaveSystem();

  printHeap("before VGA");
  DisplayController.begin();
  DisplayController.setResolution(VGA_320x200_70Hz, -1, -1, false);
  printHeap("after VGA");
  {
    bool ok = true;
    for (int y = 0; y < 200; y++) {
      vpRow[y] = DisplayController.getScanline(y);
      if (!vpRow[y] || ((uintptr_t)vpRow[y] & 3)) {
        Serial.printf("VIEWPORT row %d is NULL or unaligned (%p)\n", y, vpRow[y]);
        ok = false;
        break;
      }
    }
    if (!ok) {
      Serial.println("Viewport allocation FAILED!");
      while (1) delay(1000);
    }
    vpReady = true;
    vpClearRows(0, 199);
    uint8_t rawBlack = DisplayController.createRawPixel(fabgl::RGB222(0, 0, 0));
    Serial.printf("VIEWPORT: row0=%p row1=%p stride=%d rawBlack=%02X (expected C0)\n",
                  vpRow[0], vpRow[1], (int)(vpRow[1] - vpRow[0]), rawBlack);
  }
  if (psramFixMissing()) {
    Serial.printf("ESP32 revision %d needs the PSRAM errata fix: set Tools > PSRAM to \"Enabled\" and build again\n", ESP.getChipRevision());
    char msg[48];
    snprintf(msg, sizeof(msg), "ESP32 REV.%d NEEDS THE PSRAM BUG FIX", ESP.getChipRevision());
    uiFillRect(0, 0, 319, 199, UI_BLUE);
    uiText(8, 80, msg, UI_WHITE, UI_BLUE);
    uiText(8, 96, "TOOLS > PSRAM > \"Enabled\",", UI_WHITE, UI_BLUE);
    uiText(8, 112, "THEN BUILD AGAIN", UI_WHITE, UI_BLUE);
    while (1) delay(1000);
  }

  biosRom = (uint8_t*)heap_caps_malloc(0x8000, MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
  if (biosRom) {
    Serial.println("BIOS: internal SRAM");
  } else {
    biosRom = (uint8_t*)ps_malloc(0x8000);
    Serial.println("BIOS: PSRAM (slower)!");
  }
  diskRom = (uint8_t*)ps_malloc(0x4000);
  if (!biosRom || !diskRom) {
    Serial.println("BIOS / DISK.ROM memory allocation failed!");
    while (1)
      ;
  }
  memset(biosRom, 0, 0x8000);
  memset(diskRom, 0xFF, 0x4000);
  {
    int internalPages = 0;
    for (int i = 0; i < 8; i++) {
      slot3_page[i] = (uint8_t*)heap_caps_malloc(0x2000, MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
      if (slot3_page[i]) internalPages++;
      else slot3_page[i] = (uint8_t*)ps_malloc(0x2000);
      if (!slot3_page[i]) {
        Serial.println("Slot 3 RAM Allocation Failed!");
        while (1)
          ;
      }
      memset(slot3_page[i], 0, 0x2000);
    }
    Serial.printf("Slot 3 RAM: %d/8 pages in Internal SRAM%s\n", internalPages,
                  internalPages == 8 ? "." : " (rest in PSRAM, slower)!");
  }
  printHeap("after slots");

  tmsInit(vpRow + 1, msxColours());
  tmsReset();

  soundGenerator.attach(&psgGen);
  psgGen.enable(true);
  psgGen.setVolume(100);

  for (int i = 0; i < 32; i++) {
    scc_waveform[0][i] = Pseudo_Vocal[i];
    scc_waveform[1][i] = Metallic_Lead[i];
    scc_waveform[2][i] = Dirty_Bass[i];
    scc_waveform[3][i] = Warm_Body_PhaseShift[i];
  }

  for (int i = 0; i < 5; i++) {
    scc_ch[i] = new SCCGenerator();
    soundGenerator.attach(scc_ch[i]);
    scc_ch[i]->enable(true);
    scc_ch[i]->setVolume(0);
  }

  soundGenerator.setVolume(64);
  soundGenerator.play(true);
  psgGen.enable(true);

  emuSdLoad(SD_SCLK, SD_MISO, SD_MOSI, SD_CS);
  SPI.begin(emuSd.sclk, emuSd.miso, emuSd.mosi, emuSd.cs);
  const bool sdOK = SD.begin(emuSd.cs, SPI);
  if (!sdOK) {
    uiFillRect(0, 0, 319, 199, UI_BLUE);
    emuSdFailPick(PS2Controller.keyboard(), [](int row, const char *s, bool sel) {
      const int y = 40 + row * 16;
      uiFillRect(0, y - 3, 319, y + 9, sel ? UI_WHITE : UI_BLUE);
      uiText(8, y, s, sel ? UI_BLUE : row == 0 ? UI_YELLOW : UI_WHITE, sel ? UI_WHITE : UI_BLUE);
    });
  }
  if (sdOK) {
#if EMU_SWITCH
    emuSwitchCheck("MSX");
#endif
    File biosFile = SD.open(SD_ROOT "/MSX.ROM");
    if (biosFile) {
      size_t size = biosFile.size();
      if (size > 0x8000) size = 0x8000;
      biosFile.read(biosRom, size);
      biosFile.close();
      Serial.printf("Main BIOS loaded: %d bytes to Slot 0\n", size);
    } else {
      Serial.println("Error: /MSX.ROM not found!");
    }

#ifdef USE_FDC
    initDiskPSRAM();
    bool hasDiskRom = SD.exists(SD_ROOT "/DISK.ROM");
#else
    bool hasDiskRom = false;
#endif
    bool hasFmPac = SD.exists(SD_ROOT "/FMPAC.ROM");
    bootSlot[1] = hasFmPac ? ITEM_FMPAC : "";
    loadJoyKey();
    Serial1.begin(115200, SERIAL_8N1, 39, -1);
    bootMenu(hasDiskRom, hasFmPac);

    for (int s = 1; s <= 2; s++) {
      const String& item = bootSlot[s - 1];
      if (item == ITEM_SCC) {
        cartInsert(s, nullptr, 0, MAPPER_SCC);
        Serial.printf("Slot %d: SCC cartridge (no ROM)\n", s);
      } else if (item == ITEM_FMPAC) {
        if (!loadFmPac(s)) Serial.println("FM-PAC load failed");
      } else if (item != "") {
        loadCartridge(s, SD_ROOT "/ROM/" + item);
      }
    }

#ifdef USE_FDC
    File diskRomFile;
    if (hasDiskRom && bootDiskBios) diskRomFile = SD.open(SD_ROOT "/DISK.ROM");
    if (diskRomFile) {
      size_t size = diskRomFile.size();
      if (size > 0x4000) size = 0x4000;
      diskRomFile.read(diskRom, size);
      diskRomFile.close();
      diskPrim = bootSlot[1] == "" ? 2 : bootSlot[0] == "" ? 1 : 3;
      slot3Expanded = (diskPrim == 3);
      Serial.printf("DiskROM Magic: %02X %02X in slot %s\n", diskRom[0], diskRom[1],
                    diskPrim == 3 ? "3-1 (slot 3 expanded)" : diskPrim == 2 ? "2" : "1");
#ifdef DISK_IF_MEMORY_MAPPED
      {
        const uint8_t* r = diskRom;
        int refs = 0;
        for (size_t i = 0; i + 1 < size; i++) {
          if (r[i + 1] == 0x7F && r[i] >= 0xF8) refs++;
        }
        Serial.printf("DiskROM: 7FF8h-7FFFh refs=%d%s\n", refs,
                      refs ? "" : "  WARNING: not a Sony/Philips-type DISK.ROM"
                                  " (for I/O port type, comment out DISK_IF_MEMORY_MAPPED)");
      }
#endif
    } else {
      Serial.println(hasDiskRom ? "Disk BIOS: OFF (selected in boot menu)" : "Warning: /disk.rom not found. FDD will be disabled.");
    }

    wd2793Reset();
#ifndef DISK_IF_MEMORY_MAPPED
    fdcIoPorts = true;
#endif
#endif
    mousePort = bootMouse;
    mouseOn = bootMouse != 0;
  } else {
    Serial.println("SD open failed.");
  }
  for (int i = 0; i < 12; i++) {
    msx_key_matrix[i] = 0xFF;
  }

  msx1Init();

  vpClearRows(0, 199);

  xTaskCreatePinnedToCore(cpuTask, "cpuTask", 4096, NULL, 24, NULL, 0);

  Serial.println("MSX Booting with Dual Core...");
  Serial.end();
  Serial1.begin(115200, SERIAL_8N1, 39, -1);
}

void updateAllSound() {
  if (isPaused) {
    psgGen.setVolume(0);
    for (int i = 0; i < 5; i++) {
      scc_ch[i]->setVolume(0);
    }
  } else {
    updateSCCSound();
    psgGen.fillBuffer();
    for (int i = 0; i < 5; i++) {
      scc_ch[i]->fillBuffer();
    }
    if (fmGen) fmGen->fillBuffer();
  }
}

void loop() {
  if (statusClearAt && (int32_t)(millis() - statusClearAt) >= 0) {
    statusClearAt = 0;
    if (isPaused) flashStatus("PAUSED!", 0); else clearStatus();
  }
  if (frameReady) {
    frameReady = false;
    updateAllSound();
    joyKeysApply(joyKeyState, mousePort != 0, msx_key_matrix);
    updateKeyboard();
    updateMouse();
    saveFmPacSramIfChanged();
  }
  updateAllSound();

  if (isPaused) {
    vTaskDelay(pdMS_TO_TICKS(5));
    updateKeyboard();
  } else {
    delay(1);
  }
}
