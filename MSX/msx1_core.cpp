// ============================================================================
//  msx1_core.cpp - MSX1 の本体のうち、コア0で動く部分(msx1.h)
//   スロット0 = BIOS、1 / 2 = カートリッジ(ROM / SCC / FM-PAC)か DISK.ROM、3 = RAM 64KB。
//   スロット1・2ともカートリッジを挿して Disk BIOS も使うときは、スロット3を拡張して 3-1 に DISK.ROM。
// ============================================================================
#pragma GCC optimize("O3")
#include <Arduino.h>
#include <string.h>
#include <esp_attr.h>
#include "msx1.h"
#include "wd2793.h"
#ifndef likely
#define likely(x) __builtin_expect(!!(x), 1)
#endif
#define INL static inline __attribute__((always_inline))

z80_t cpu;

uint8_t *biosRom = nullptr, *diskRom = nullptr;
uint8_t *slot3_page[8] = { nullptr };
Cart carts[3];
FmPac fmpac;
int fmpacSlot = 0;
volatile uint32_t fmpacSramWrites;
uint8_t slot_reg = 0, ssr3 = 0;
int diskPrim = 0;
bool slot3Expanded = false;
bool fdcIoPorts = false;

uint8_t psg_regs[16], psg_address = 0;
int8_t scc_waveform[5][32];
uint16_t scc_f[6];
uint8_t scc_v[6], scc_enable;
bool psg2scc = false;
uint8_t msx_key_matrix[12], joy_bits1, joy_bits2;
uint8_t selected_row = 0, ppi_c = 0;
int mousePort = 0;
volatile int32_t mouse_x, mouse_y;
volatile uint8_t mouse_buttons;
volatile int cpuCyclesPerLine = 228;

static uint32_t fdcLines;
uint32_t fdcLineClock() { return fdcLines; }

static bool diskVisible = false;
static bool fmpacVisible = false;
static bool sccReadable = false;

INL void mapRead(unsigned p, const uint8_t *m) {
  const intptr_t v = m ? (intptr_t)m - (intptr_t)(p << 13) : 0;
  if (cpu.op[p] != v) {
    uint32_t *const h = (uint32_t *)(void *)cpu.code_hi;
    h[0] = h[1] = 0;
    const uint8_t *const q = cpu.code_b + (p << 13);
    if (q >= cpu.code_s && q < cpu.code_e) cpu.map_changed = 1;
    cpu.op[p] = v;
    intptr_t *const d = &cpu.rd[p << 3];
    d[0] = v; d[1] = v; d[2] = v; d[3] = v; d[4] = v; d[5] = v; d[6] = v; d[7] = v;
  }
  if (p == 3) cpu.rd[31] = (diskVisible || fmpacVisible) ? 0 : v;
  if (p == 4) cpu.rd[38] = sccReadable ? 0 : v;
}

static void IRAM_ATTR __attribute__((noinline)) mapQuarter(unsigned q) {
  const unsigned p = q * 2, slot = (slot_reg >> p) & 3;
  const uint8_t *r0 = nullptr, *r1 = nullptr;
  bool ram = false;
  if (q == 1) diskVisible = fmpacVisible = false;
  if (q == 2) sccReadable = false;
  if (slot == 3) {
    const unsigned sub = slot3Expanded ? (ssr3 >> p) & 3 : 0;
    if (sub == 0) {
      r0 = slot3_page[p];
      r1 = slot3_page[p + 1];
      ram = true;
      if (q == 3 && slot3Expanded) slot3_page[7][0x1FFF] = (uint8_t)~ssr3;
    } else if (sub == 1 && diskPrim == 3 && q == 1) {
      r0 = diskRom;
      r1 = diskRom + 0x2000;
      diskVisible = !fdcIoPorts;
    }
  } else if (slot == 0) {
    if (q < 2) { r0 = biosRom + (p << 13); r1 = r0 + 0x2000; }
  } else if ((int)slot == diskPrim) {
    if (q == 1) { r0 = diskRom; r1 = diskRom + 0x2000; diskVisible = !fdcIoPorts; }
  } else if (q == 1 || q == 2) {
    const Cart &c = carts[slot];
    r0 = c.pages[p - 2];
    r1 = c.pages[p - 1];
    if (q == 1) fmpacVisible = (int)slot == fmpacSlot;
    else sccReadable = c.sccActive;
  }
  mapRead(p, r0);
  mapRead(p + 1, r1);
  intptr_t *const w = &cpu.wr[p << 3];
  const intptr_t w0 = ram ? cpu.op[p] : 0, w1 = ram ? cpu.op[p + 1] : 0;
  for (int i = 0; i < 8; i++) { w[i] = w0; w[i + 8] = w1; }
  if (q == 3 && slot3Expanded) cpu.wr[63] = 0;
}

void updateMemoryMap() {
  for (unsigned q = 0; q < 4; q++) mapQuarter(q);
  cpu.map_changed = 1;
}

INL void setSlots(unsigned v) {
  const unsigned d = slot_reg ^ v;
  slot_reg = (uint8_t)v;
  if (d & 0x03) mapQuarter(0);
  if (d & 0x0C) mapQuarter(1);
  if (d & 0x30) mapQuarter(2);
  if (d & 0xC0) mapQuarter(3);
}
INL void setSubSlots(unsigned v) {
  const unsigned d = ssr3 ^ v, s = slot_reg;
  ssr3 = (uint8_t)v;
  if ((d & 0x03) && (s & 0x03) == 0x03) mapQuarter(0);
  if ((d & 0x0C) && (s & 0x0C) == 0x0C) mapQuarter(1);
  if ((d & 0x30) && (s & 0x30) == 0x30) mapQuarter(2);
  if ((d & 0xC0) && (s & 0xC0) == 0xC0) mapQuarter(3);
  else if ((v & 0xC0) == 0) slot3_page[7][0x1FFF] = (uint8_t)~v;
}

INL uint8_t *cartBank(const Cart &c, unsigned v) { return c.rom ? c.rom + ((v & c.mask8k) << 13) : nullptr; }

void cartSetBank(int s, int page_idx, int v) {
  Cart &c = carts[s];
  c.banks[page_idx] = v;
  c.pages[page_idx] = cartBank(c, (unsigned)v);
}
INL void cartSwitch(unsigned s, unsigned i, unsigned v) {
  Cart &c = carts[s];
  c.banks[i] = (int)v;
  uint8_t *const m = cartBank(c, v);
  if (c.pages[i] == m) return;
  c.pages[i] = m;
  const unsigned p = i + 2;
  if (((slot_reg >> (p & 6)) & 3) == s) mapRead(p, m);
}

static void initMegaROM(int s) {
  Cart &c = carts[s];
  c.sccActive = false;
  switch (c.mapper) {
    case MAPPER_ASCII8:
      for (int i = 0; i < 4; i++) cartSetBank(s, i, 0);
      break;
    case MAPPER_ASCII16:
      cartSetBank(s, 0, 0); cartSetBank(s, 1, 1); cartSetBank(s, 2, 0); cartSetBank(s, 3, 1);
      break;
    case MAPPER_RTYPE:
      cartSetBank(s, 0, 46); cartSetBank(s, 1, 47); cartSetBank(s, 2, 0); cartSetBank(s, 3, 1);
      break;
    case MAPPER_SCC:
      for (int i = 0; i < 4; i++) c.pages[i] = nullptr;
      break;
    case MAPPER_FMPAC:
      fmpac.enable = fmpac.bank = fmpac.r1ffe = fmpac.r1fff = 0;
      fmpac.sramOn = false;
      cartSetBank(s, 0, 0); cartSetBank(s, 1, 1);
      c.pages[2] = c.pages[3] = nullptr;
      break;
    default:
      for (int i = 0; i < 4; i++) cartSetBank(s, i, i);
      break;
  }
}

void cartInsert(int s, uint8_t *rom, uint32_t size, MapperType m) {
  Cart &c = carts[s];
  memset(&c, 0, sizeof(c));
  c.rom = rom;
  c.mapper = m;
  uint32_t banks = size >> 13;
  c.mask8k = banks ? banks - 1 : 0;
  if (m == MAPPER_FMPAC) {
    fmpacSlot = s;
    uint32_t b16 = size >> 14;
    fmpac.bankMask = (uint8_t)(b16 > 1 ? b16 - 1 : 0);
  }
  initMegaROM(s);
}

void fmpacUpdatePages() {
  Cart &c = carts[fmpacSlot];
  if (fmpac.sramOn) { c.pages[0] = fmpac.sram; c.pages[1] = nullptr; }
  else {
    const int b = (fmpac.bank & fmpac.bankMask) * 2;
    cartSetBank(fmpacSlot, 0, b);
    cartSetBank(fmpacSlot, 1, b + 1);
  }
  mapQuarter(1);
}
static void fmpacCheckSram() {
  bool on = fmpac.sram && fmpac.r1ffe == 0x4D && fmpac.r1fff == 0x69;
  if (on == fmpac.sramOn) return;
  fmpac.sramOn = on;
  if (on) { fmpac.sram[0x1FFE] = 0x4D; fmpac.sram[0x1FFF] = 0x69; }
  fmpacUpdatePages();
}
static void IRAM_ATTR fmpacWrite(unsigned a, unsigned v) {
  if (a >= 0x8000) return;
  const unsigned o = a & 0x3FFF;
  switch (o) {
    case 0x1FFE: case 0x1FFF:
      if (!(fmpac.enable & 0x10)) {
        if (o == 0x1FFE) fmpac.r1ffe = (uint8_t)v; else fmpac.r1fff = (uint8_t)v;
        fmpacCheckSram();
      }
      return;
    case 0x3FF4: case 0x3FF5: fmWrite(o & 1, (uint8_t)v); return;
    case 0x3FF6:
      fmpac.enable = v & 0x11;
      if (fmpac.enable & 0x10) { fmpac.r1ffe = fmpac.r1fff = 0; fmpacCheckSram(); }
      return;
    case 0x3FF7:
      if ((v & 3) != fmpac.bank) { fmpac.bank = v & 3; fmpacUpdatePages(); }
      return;
    default:
      if (fmpac.sramOn && o < 0x1FFE && fmpac.sram[o] != v) { fmpac.sram[o] = (uint8_t)v; fmpacSramWrites = fmpacSramWrites + 1; }
      return;
  }
}

INL uint32_t sccRead(unsigned a) {
  const unsigned r = a & 0xFF;
  return r < 0x80 ? (uint8_t)(scc_waveform[r >> 5][r & 0x1F] + 128) : 0xFF;
}
static void IRAM_ATTR sccWrite(unsigned r, unsigned v) {
  if (r < 0x80) {
    scc_waveform[r >> 5][r & 0x1F] = (int8_t)((int)v - 128);
  } else if (r < 0xE0) {
    const unsigned reg = r & 0x0F;
    if (reg < 0x0A) {
      const unsigned ch = reg >> 1;
      if (reg & 1) scc_f[ch] = (uint16_t)((scc_f[ch] & 0x00FF) | ((v & 0x0F) << 8));
      else scc_f[ch] = (uint16_t)((scc_f[ch] & 0x0F00) | v);
    } else if (reg < 0x0F) {
      scc_v[reg - 0x0A] = v & 0x0F;
    } else {
      scc_enable = v & 0x1F;
    }
  }
}
INL void sccSelect(Cart &c, unsigned v) {
  const bool on = (v & 0x3F) == 0x3F;
  if (c.sccActive == on) return;
  c.sccActive = on;
  sccReadable = on;
  cpu.rd[38] = on ? 0 : cpu.op[4];
}

INL void cartWrite(unsigned s, unsigned a, unsigned v) {
  Cart &c = carts[s];
  if (a - 0x4000 >= 0x8000) return;
  switch (c.mapper) {
    case MAPPER_KONAMI:
      if (a >= 0x9000 && a <= 0x98FF) {
        if (a >= 0x9800) { if (c.sccActive) { sccWrite(a & 0xFF, v); return; } }
        else sccSelect(c, v);
      }
      cartSwitch(s, (a - 0x4000) >> 13, v);
      return;
    case MAPPER_SCC:
      if (a >= 0x9800 && a <= 0x9FFF) { if (c.sccActive) sccWrite(a & 0xFF, v); }
      else if (a >= 0x9000 && a <= 0x97FF) sccSelect(c, v);
      return;
    case MAPPER_ASCII8:
      if (a >= 0x6000 && a <= 0x7FFF) cartSwitch(s, (a >> 11) & 3, v);
      return;
    case MAPPER_ASCII16:
      if (a >= 0x6000 && a <= 0x67FF) { cartSwitch(s, 0, v << 1); cartSwitch(s, 1, (v << 1) + 1); }
      else if (a >= 0x7000 && a <= 0x77FF) { cartSwitch(s, 2, v << 1); cartSwitch(s, 3, (v << 1) + 1); }
      return;
    case MAPPER_RTYPE:
      if (a >= 0x7000 && a <= 0x7FFF) { const unsigned b = (v % 24) * 2; cartSwitch(s, 2, b); cartSwitch(s, 3, b + 1); }
      return;
    case MAPPER_FMPAC:
      fmpacWrite(a, v);
      return;
    default:
      return;
  }
}

uint32_t IRAM_ATTR msxRead(uint32_t a) {
  if (sccReadable && a - 0x9800 < 0x800) {
    if (a <= 0x98FF || carts[(slot_reg >> 4) & 3].mapper != MAPPER_KONAMI) return sccRead(a);
  } else if (a - 0x7FF6 < 10) {
    if (diskVisible) { if (a >= 0x7FF8) return wd2793Read(a & 7); }
    else if (fmpacVisible && a <= 0x7FF7) return a == 0x7FF6 ? fmpac.enable : fmpac.bank;
  } else if (a == 0xFFFF && slot3Expanded && (slot_reg >> 6) == 3) {
    return (uint8_t)~ssr3;
  }
  const intptr_t b = cpu.op[a >> 13];
  return b ? ((const uint8_t *)b)[a] : 0xFF;
}

void IRAM_ATTR msxWrite(uint32_t a, uint32_t v) {
  const unsigned p = (a >> 13) & 6, slot = (slot_reg >> p) & 3;
  if (slot == 3) {
    if (slot3Expanded) {
      if (a == 0xFFFF) { setSubSlots(v); return; }
      const unsigned sub = (ssr3 >> p) & 3;
      if (sub) {
        if (a - 0x7FF8 < 8 && diskVisible) wd2793Write(a & 7, (uint8_t)v);
        return;
      }
    }
    slot3_page[a >> 13][a & 0x1FFF] = (uint8_t)v;
    return;
  }
  if (slot == 0) return;
  if ((int)slot != diskPrim) { cartWrite(slot, a, v); return; }
  if (a - 0x7FF8 < 8 && !fdcIoPorts) wd2793Write(a & 7, (uint8_t)v);
}

static int mousePhase = 3;
static int8_t mouseRelX, mouseRelY;
static int32_t mouseLastX, mouseLastY;

static uint32_t mouseStrobeMs;
static bool mouseStrobed = false;

static void mouseStrobe() {
  mouseStrobeMs = millis();
  mouseStrobed = true;
  if (mousePhase == 3) {
    int32_t x = mouse_x, y = mouse_y;
    int dx = -(x - mouseLastX), dy = y - mouseLastY;
    if (dx > 127) dx = 127; else if (dx < -127) dx = -127;
    if (dy > 127) dy = 127; else if (dy < -127) dy = -127;
    mouseRelX = (int8_t)dx; mouseRelY = (int8_t)dy;
    mouseLastX -= dx;
    mouseLastY += dy;
  }
  mousePhase = (mousePhase + 1) & 3;
}

static uint8_t mouseRead(uint8_t joy) {
  uint8_t n;
  switch (mousePhase) {
    case 0:  n = (uint8_t)(mouseRelX >> 4); break;
    case 1:  n = (uint8_t)mouseRelX; break;
    case 2:  n = (uint8_t)(mouseRelY >> 4); break;
    default: n = (uint8_t)mouseRelY; break;
  }
  if (!mouseStrobed || millis() - mouseStrobeMs > 70) n = 0x0F;
  uint8_t b = mouse_buttons;
  return (uint8_t)((joy & 0xC0) | ((b & 1) ? 0 : 0x10) | ((b & 2) ? 0 : 0x20) | (n & 0x0F));
}

static void IRAM_ATTR psgWrite(unsigned v) {
  const unsigned reg = psg_address;
  if (reg == 15 && mousePort && ((psg_regs[15] ^ v) & (mousePort == 1 ? 0x10 : 0x20))) mouseStrobe();
  psg_regs[reg] = (uint8_t)v;
  msxPsgWrite((uint8_t)reg, (uint8_t)v);
  if (!psg2scc) return;
  if (reg <= 5) {
    const unsigned ch = reg >> 1;
    if (!(reg & 1)) scc_f[ch] = (uint16_t)((scc_f[ch] & 0x0F00) | v);
    else scc_f[ch] = (uint16_t)((scc_f[ch] & 0x00FF) | ((v & 0x0F) << 8));
    scc_f[ch + 3] = (uint16_t)((scc_f[ch] >> 1) - 3);
  } else if (reg >= 8 && reg <= 10) {
    scc_v[reg - 8] = v & 0x0F;
    scc_v[reg - 8 + 3] = scc_v[reg - 8] >> 1;
  } else if (reg == 7) {
    scc_enable = (~v) & 0x07;
  }
}

uint32_t IRAM_ATTR msxIn(uint32_t port) {
  const unsigned p = port & 0xFF;
  switch (p) {
    case 0x98: return tmsReadData();
    case 0x99: return tmsReadStatus();
    case 0xA2:
      if (psg_address == 14) {
        const int n = (psg_regs[15] & 0x40) ? 1 : 0;
        const uint8_t joy = n ? joy_bits2 : joy_bits1;
        return mousePort == n + 1 ? mouseRead(joy) : joy;
      }
      return psg_regs[psg_address];
    case 0xA8: return slot_reg;
    case 0xA9: return selected_row < 12 ? msx_key_matrix[selected_row] : 0xFF;
    case 0xAA: return ppi_c;
    default: break;
  }
  if (fdcIoPorts) {
    if (p - 0xD0 < 4 || p - 0x7C < 4) return wd2793Read(p & 3);
  }
  return 0xFF;
}

void IRAM_ATTR msxOut(uint32_t port, uint32_t v) {
  const unsigned p = port & 0xFF;
  switch (p) {
    case 0x98: tmsWriteData(v); return;
    case 0x99: tmsWriteControl(v); return;
    case 0xA0: psg_address = v & 0x0F; return;
    case 0xA1: psgWrite(v); return;
    case 0xA8: setSlots(v); return;
    case 0xAA:
      ppi_c = (uint8_t)v;
      selected_row = v & 0x0F;
      return;
    case 0xAB:
      if (!(v & 0x80)) {
        const unsigned bit = 1u << ((v >> 1) & 7);
        ppi_c = (uint8_t)((v & 1) ? (ppi_c | bit) : (ppi_c & ~bit));
        selected_row = ppi_c & 0x0F;
      }
      return;
    case 0x7C: case 0x7D:
      if (fmpacSlot && (fmpac.enable & 1)) { fmWrite(p & 1, (uint8_t)v); return; }
      break;
    default: break;
  }
  if (fdcIoPorts) {
    if (p - 0xD0 < 4 || p - 0x7C < 4) wd2793Write(p & 3, (uint8_t)v);
    else if (p == 0xD4 || p == 0x7B) {
      if (v & 0x01) wd2793SelectDrive(0);
      else if (v & 0x02) wd2793SelectDrive(1);
      wd2793Write(4, (v & 0x10) ? 1 : 0);
    }
  }
}

void msx1Init() {
  slot_reg = 0x00;
  ssr3 = 0;
  z80core_init(&cpu);
  cpu.sp.w = 0xF380;
  cpu.af.b.h = 0x00;
  updateMemoryMap();
}

void IRAM_ATTR msx1RunFrame(volatile bool *shown) {
  const int cycles = cpuCyclesPerLine;
  for (int i = 0; i < 262; i++) {
    if (i == 192) {
      tmsVblank();
      *shown = true;
      if (tmsIrqPending() && cpu.iff1) z80core_int(&cpu, 0xFF);
    }
    fdcLines++;
    z80core_run(&cpu, cycles);
    if (tmsIrqPending() && cpu.iff1) z80core_int(&cpu, 0xFF);
  }
}
