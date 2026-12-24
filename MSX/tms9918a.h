// ============================================================================
//  tms9918a.h - MSX1 の VDP(TMS9918A)
//  David Latham 氏の TMS9918A コア(Marat Fayzullin 氏が調整したもの)をもとに、2026-12-23 に描画を作り直した。
//  ポートの読み書きはここ(インライン)、描画は tms9918a.cpp
// ============================================================================
#pragma once
#include <stdint.h>
#include <stddef.h>

struct tms9918a {
  uint8_t reg[8];
  uint8_t status;
  unsigned int latch;
  unsigned int read;
  uint16_t addr;
  uint16_t memmask;
  int trace;
  int limit_sprites;
  uint8_t *framebuffer;
  uint8_t *active_raster;
  uint8_t *visible_raster;
  uint8_t colourmap[16];
  uint8_t **rows;
};
#define VDP_SAVE_SIZE offsetof(struct tms9918a, rows)

extern struct tms9918a tms;
extern uint8_t tmsVram[16384];

void tmsInit(uint8_t **rows, const uint8_t *colours);
void tmsReset();
void tmsLoaded(const uint8_t *colours);
void tmsVblank();

#define TMS_INLINE static inline __attribute__((always_inline))
TMS_INLINE void tmsWriteData(uint32_t v) {
  const unsigned a = tms.addr;
  tmsVram[a] = (uint8_t)v;
  tms.latch = 0;
  tms.addr = (uint16_t)((a + 1) & 0x3FFF);
}
TMS_INLINE void tmsWriteControl(uint32_t v) {
  const unsigned lo = tms.addr & 0xFF;
  if (!tms.latch) {
    tms.addr = (uint16_t)((tms.addr & 0x3F00) | v);
    tms.latch = 1;
    return;
  }
  tms.latch = 0;
  if (v & 0x80) {
    if (!(v & 0x40)) tms.reg[v & 7] = (uint8_t)lo;
    return;
  }
  tms.addr = (uint16_t)((v & 0x3F) << 8 | lo);
  tms.read = !(v & 0x40);
}
TMS_INLINE uint32_t tmsReadData() {
  const unsigned a = tms.addr;
  const uint32_t r = tmsVram[a];
  tms.latch = 0;
  tms.addr = (uint16_t)((a + 1) & 0x3FFF);
  return r;
}
TMS_INLINE uint32_t tmsReadStatus() {
  const uint32_t r = tms.status;
  tms.status = 0;
  tms.latch = 0;
  return r;
}
TMS_INLINE bool tmsIrqPending() { return (tms.reg[1] & 0x20) && (tms.status & 0x80); }
