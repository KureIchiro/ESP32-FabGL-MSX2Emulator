// ============================================================================
//  msx1.h - MSX1 の本体のうち、コア0で動く部分(msx1_core.cpp): メモリ・カートリッジ・I/O・フレームのループ
//  (2026-12-23 に MSX.ino から分けた。画面は tms9918a.cpp、Z80 は z80core.c、ディスクは wd2793.cpp)
// ============================================================================
#pragma once
#include <stdint.h>
#include "z80core.h"
#include "tms9918a.h"

enum MapperType { MAPPER_NONE,
                  MAPPER_KONAMI,
                  MAPPER_ASCII8,
                  MAPPER_ASCII16,
                  MAPPER_RTYPE,
                  MAPPER_SCC,
                  MAPPER_FMPAC };

struct Cart {
  uint8_t *rom;
  uint32_t mask8k;
  MapperType mapper;
  int banks[4];
  uint8_t *pages[4];
  bool sccActive;
};

struct FmPac {
  uint8_t *sram;
  uint8_t bankMask, enable, bank, r1ffe, r1fff;
  bool sramOn;
};

extern z80_t cpu;

extern uint8_t *biosRom;
extern uint8_t *diskRom;
extern uint8_t *slot3_page[8];
extern Cart carts[3];
extern FmPac fmpac;
extern int fmpacSlot;
extern volatile uint32_t fmpacSramWrites;
extern uint8_t slot_reg;
extern uint8_t ssr3;
extern int diskPrim;
extern bool slot3Expanded;
extern bool fdcIoPorts;

void cartInsert(int s, uint8_t *rom, uint32_t size, MapperType m);
void cartSetBank(int s, int page_idx, int v);
void fmpacUpdatePages();
void updateMemoryMap();

extern uint8_t psg_regs[16], psg_address;
extern int8_t scc_waveform[5][32];
extern uint16_t scc_f[6];
extern uint8_t scc_v[6], scc_enable;
extern bool psg2scc;
extern uint8_t msx_key_matrix[12], joy_bits1, joy_bits2;
extern uint8_t selected_row;
extern uint8_t ppi_c;
extern int mousePort;
extern volatile int32_t mouse_x, mouse_y;
extern volatile uint8_t mouse_buttons;
uint32_t fdcLineClock();

extern volatile int cpuCyclesPerLine;
void msx1Init();
void msx1RunFrame(volatile bool *shown);

void msxPsgWrite(uint8_t reg, uint8_t v);
void fmWrite(int port, uint8_t v);
