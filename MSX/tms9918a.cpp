// ============================================================================
//  tms9918a.cpp - MSX1 の VDP(TMS9918A)の描画(tms9918a.h)
//  2026-12-23 描画を作り直した:
//   ・192 ライン目に、コア0がそのときの VRAM で画面全体を描く(前はコア1が VRAM の写しから PSRAM のラスタに描いて、
//     それをビューポートに写していた)。1 ラインを内部 RAM の行バッファに作り、できた行をビューポートに写す
//   ・4 ドットずつ、ビットの並びを色のマスクに変える表(s_nibMask)で塗る。スプライトも同じ表で重ねる
//   ・5S・衝突は描きながら調べる
//  2026-12-24 色 0(透明)のところに周辺色(R#7 の下位 4 ビット)を出す(実機と同じ。前は黒だった)
// ============================================================================
#pragma GCC optimize("O3")
#include "tms9918a.h"
#include <string.h>
#include <esp_attr.h>

struct tms9918a tms;
uint8_t tmsVram[16384] __attribute__((aligned(4)));

static uint32_t s_nibMask[16];
static uint32_t s_bits[256][2], s_pair[256][2];
static uint32_t s_col32[16];
static uint32_t s_line[64];
static uint32_t s_sprites[192];

static void setColours(const uint8_t *colours) {
  memcpy(tms.colourmap, colours, 16);
  for (int i = 0; i < 16; i++) s_col32[i] = colours[i] * 0x01010101u;
  for (int c = 0; c < 256; c++) {
    s_pair[c][0] = s_col32[c & 15];
    s_pair[c][1] = s_col32[c >> 4] ^ s_col32[c & 15];
  }
}

static void IRAM_ATTR __attribute__((noinline)) setBackdrop(uint32_t w) {
  s_col32[0] = w;
  for (int i = 0; i < 16; i++) {
    s_pair[i][1] = w ^ s_col32[i];
    s_pair[i << 4][0] = w;
    s_pair[i << 4][1] = s_col32[i] ^ w;
  }
}

void tmsInit(uint8_t **rows, const uint8_t *colours) {
  memset(&tms, 0, sizeof(tms));
  tms.rows = rows;
  tms.framebuffer = tmsVram;
  tms.memmask = 0x3FFF;
  tms.limit_sprites = 1;
  for (int n = 0; n < 16; n++)
    s_nibMask[n] = ((n & 8) ? 0x00FF0000u : 0) | ((n & 4) ? 0xFF000000u : 0) | ((n & 2) ? 0x000000FFu : 0) | ((n & 1) ? 0x0000FF00u : 0);
  for (int b = 0; b < 256; b++) {
    s_bits[b][0] = s_nibMask[b >> 4];
    s_bits[b][1] = s_nibMask[b & 15];
  }
  setColours(colours);
}

void tmsReset() {
  memset(tms.reg, 0, sizeof(tms.reg));
  tms.addr = 0;
  tms.latch = 0;
  tms.read = 0;
  tms.status = 0;
}

void tmsLoaded(const uint8_t *colours) {
  tms.addr &= 0x3FFF;
  tms.framebuffer = tmsVram;
  tms.active_raster = tms.visible_raster = nullptr;
  setColours(colours);
}

TMS_INLINE void copyRow(uint32_t *d, const uint32_t *s) {
#ifdef __XTENSA__
  uint32_t a, b, c, e;
  asm volatile(
    "loop %[n], 1f\n"
    "l32i.n %[a], %[s], 0\n l32i.n %[b], %[s], 4\n l32i.n %[c], %[s], 8\n l32i.n %[e], %[s], 12\n"
    "s32i.n %[a], %[d], 0\n s32i.n %[b], %[d], 4\n s32i.n %[c], %[d], 8\n s32i.n %[e], %[d], 12\n"
    "l32i.n %[a], %[s], 16\n l32i.n %[b], %[s], 20\n l32i.n %[c], %[s], 24\n l32i.n %[e], %[s], 28\n"
    "s32i.n %[a], %[d], 16\n s32i.n %[b], %[d], 20\n s32i.n %[c], %[d], 24\n s32i.n %[e], %[d], 28\n"
    "addi %[s], %[s], 32\n addi %[d], %[d], 32\n"
    "1:\n"
    : [s] "+&a" (s), [d] "+&a" (d), [a] "=&a" (a), [b] "=&a" (b), [c] "=&a" (c), [e] "=&a" (e) : [n] "a" (8) : "memory");
#else
  memcpy(d, s, 256);
#endif
}
TMS_INLINE void fillRow(uint32_t *d, uint32_t w) {
#ifdef __XTENSA__
  asm volatile("loop %[n], 1f\n s32i.n %[w], %[d], 0\n s32i.n %[w], %[d], 4\n s32i.n %[w], %[d], 8\n s32i.n %[w], %[d], 12\n addi %[d], %[d], 16\n 1:\n" : [d] "+&a" (d) : [w] "a" (w), [n] "a" (16) : "memory");
#else
  for (int k = 0; k < 64; k++) d[k] = w;
#endif
}

#ifdef __XTENSA__
#define TMS_CELLS(COLOUR) \
  uint32_t p, q, b, c, code, bg, fg; \
  asm volatile( \
    "l8ui %[code], %[np], 0\n" \
    "loop %[n], 1f\n" \
    "addx8 %[p], %[code], %[pat]\n" \
    COLOUR \
    "l8ui %[b], %[p], 0\n" \
    "l8ui %[c], %[q], 0\n" \
    "l8ui %[code], %[np], 1\n" \
    "addx8 %[p], %[b], %[bits]\n" \
    "addx8 %[q], %[c], %[pair]\n" \
    "l32i.n %[fg], %[q], 4\n" \
    "l32i.n %[bg], %[q], 0\n" \
    "l32i.n %[b], %[p], 0\n" \
    "l32i.n %[c], %[p], 4\n" \
    "addi.n %[np], %[np], 1\n" \
    "and %[b], %[b], %[fg]\n" \
    "xor %[b], %[b], %[bg]\n" \
    "and %[c], %[c], %[fg]\n" \
    "xor %[c], %[c], %[bg]\n" \
    "s32i.n %[b], %[d], 0\n" \
    "s32i.n %[c], %[d], 4\n" \
    "addi.n %[d], %[d], 8\n" \
    "1:\n" \
    : [np] "+&a" (np), [d] "+&a" (d), [p] "=&a" (p), [q] "=&a" (q), [b] "=&a" (b), [c] "=&a" (c), [code] "=&a" (code), [bg] "=&a" (bg), [fg] "=&a" (fg) \
    : [pat] "a" (pat), [colr] "a" (colr), [bits] "a" (s_bits), [pair] "a" (s_pair), [n] "a" (32) : "memory")
TMS_INLINE void lineG2(uint32_t *d, const uint8_t *np, const uint8_t *pat, const uint8_t *colr) {
  TMS_CELLS("addx8 %[q], %[code], %[colr]\n");
}
TMS_INLINE void lineG1(uint32_t *d, const uint8_t *np, const uint8_t *pat, const uint8_t *colr) {
  TMS_CELLS("extui %[q], %[code], 3, 5\n" "add.n %[q], %[q], %[colr]\n");
}
#else
TMS_INLINE void cell(uint32_t *d, unsigned b, unsigned c) {
  d[0] = s_pair[c][0] ^ (s_pair[c][1] & s_bits[b][0]);
  d[1] = s_pair[c][0] ^ (s_pair[c][1] & s_bits[b][1]);
}
TMS_INLINE void lineG2(uint32_t *d, const uint8_t *np, const uint8_t *pat, const uint8_t *colr) {
  for (int x = 0; x < 32; x++) cell(d + x * 2, pat[np[x] << 3], colr[np[x] << 3]);
}
TMS_INLINE void lineG1(uint32_t *d, const uint8_t *np, const uint8_t *pat, const uint8_t *colr) {
  for (int x = 0; x < 32; x++) cell(d + x * 2, pat[np[x] << 3], colr[np[x] >> 3]);
}
#endif

TMS_INLINE void prepareSprites(const uint8_t *sat, unsigned r1) {
  memset(s_sprites, 0, sizeof(s_sprites));
  const int h = ((r1 & 0x02) ? 16 : 8) << (r1 & 1);
  for (unsigned i = 0; i < 32; i++) {
    int y = sat[i * 4];
    if (y == 0xD0) break;
    if (y > 0xE0) y -= 256;
    y++;
    int e = y + h;
    if (y < 0) y = 0;
    if (e > 192) e = 192;
    for (; y < e; y++) s_sprites[y] |= 0x80000000u >> i;
  }
}

static IRAM_ATTR __attribute__((noinline)) unsigned spriteLine(unsigned status, int y, uint32_t m) {
  const uint8_t *const sat = tmsVram + ((tms.reg[5] & 0x7F) << 7);
  const uint8_t *const gen = tmsVram + ((tms.reg[6] & 0x07) << 11);
  const unsigned r1 = tms.reg[1], mag = r1 & 1;
  const bool big = (r1 & 2) != 0;
  const int most = tms.limit_sprites ? 4 : 32;
  uint32_t dots[32];
  uint16_t xs[32];
  uint8_t cs[32];
  int n = 0;
  while (m) {
    const unsigned i = (unsigned)__builtin_clz(m);
    m &= ~(0x80000000u >> i);
    if (n == most) {
      if (!(status & 0x40)) status = (status & 0xA0) | 0x40 | i;
      break;
    }
    const uint8_t *const a = sat + i * 4;
    int row = a[0];
    if (row > 0xE0) row -= 0x100;
    row = (y - row - 1) >> mag;
    const uint8_t *const p = gen + (big ? a[2] & 0xFC : a[2]) * 8 + row;
    uint32_t b = big ? (uint32_t)((p[0] << 8) | p[16]) : (uint32_t)(p[0] << 8);
    if (!mag) b <<= 16;
    else {
      b = (b | (b << 8)) & 0x00FF00FFu;
      b = (b | (b << 4)) & 0x0F0F0F0Fu;
      b = (b | (b << 2)) & 0x33333333u;
      b = (b | (b << 1)) & 0x55555555u;
      b |= b << 1;
    }
    int x = a[1] - ((a[3] & 0x80) ? 32 : 0);
    if (x < 0) { b = (x <= -32) ? 0 : (b << -x); x = 0; }
    else if (x > 224) b &= ~(0xFFFFFFFFu >> (256 - x));
    dots[n] = b;
    xs[n] = (uint16_t)x;
    cs[n] = a[3] & 0x0F;
    n++;
  }
  if (n > 1 && !(status & 0x20)) {
    uint32_t occ[9] = { 0 };
    for (int k = 0; k < n; k++) {
      const unsigned w = xs[k] >> 5, s = xs[k] & 31;
      const uint32_t p0 = dots[k] >> s, p1 = s ? dots[k] << (32 - s) : 0;
      if ((p0 & occ[w]) | (p1 & occ[w + 1])) { status |= 0x20; break; }
      occ[w] |= p0;
      occ[w + 1] |= p1;
    }
  }
  while (--n >= 0) {
    uint32_t b = dots[n];
    if (!cs[n] || !b) continue;
    const uint32_t c = s_col32[cs[n]];
    uint32_t *d = s_line + (xs[n] >> 2);
    const unsigned s = xs[n] & 3;
    if (s) {
      const uint32_t e = s_nibMask[b >> (28 + s)];
      *d = (*d & ~e) | (c & e);
      d++;
      b <<= 4 - s;
    }
    for (; b; b <<= 4, d++) {
      const uint32_t e = s_nibMask[b >> 28];
      *d = (*d & ~e) | (c & e);
    }
  }
  return status;
}

void IRAM_ATTR __attribute__((noinline)) tmsVblank() {
  const uint8_t *const reg = tms.reg;
  uint8_t **const rows = tms.rows;
  const unsigned mode = ((reg[1] >> 2) & 0x06) | ((reg[0] & 0x02) >> 1);
  const uint32_t back = tms.colourmap[reg[7] & 0x0F] * 0x01010101u;
  if (s_col32[0] != back) setBackdrop(back);
  if (!(reg[1] & 0x40) || !((1u << mode) & 0x17)) {
    for (int y = 0; y < 192; y++) fillRow((uint32_t *)(void *)(rows[y] + 32), back);
    tms.status |= 0x80;
    return;
  }
  const uint8_t *const names = tmsVram + ((reg[2] & 0x0F) << 10);
  unsigned status = tms.status;
  if (mode != 4) prepareSprites(tmsVram + ((reg[5] & 0x7F) << 7), reg[1]);
  for (int y = 0; y < 192; y++) {
    const int cr = y >> 3, sl = y & 7;
    uint32_t *const row = (uint32_t *)(void *)(rows[y] + 32);
    const uint32_t sprites = mode != 4 ? s_sprites[y] : 0;
    uint32_t *d = sprites ? s_line : row;
    const uint8_t *np = names + cr * 32;
    if (mode == 1) {
      const uint8_t *pat = tmsVram + ((reg[4] & 0x04) << 11) + sl, *colr = tmsVram + ((reg[3] & 0x80) << 6) + sl;
      if (cr >= 16) { if (reg[4] & 0x02) pat += 0x1000; if (reg[3] & 0x40) colr += 0x1000; }
      else if (cr >= 8) { if (reg[4] & 0x01) pat += 0x0800; if (reg[3] & 0x20) colr += 0x0800; }
      lineG2(d, np, pat, colr);
    } else if (mode == 0) {
      lineG1(d, np, tmsVram + ((reg[4] & 0x07) << 11) + sl, tmsVram + (reg[3] << 6));
    } else if (mode == 2) {
      const uint8_t *const pat = tmsVram + ((reg[4] & 0x07) << 11) + ((cr & 3) << 1) + (sl >> 2);
      for (int x = 0; x < 32; x++, d += 2) {
        const unsigned c = pat[*np++ << 3];
        d[0] = s_col32[c >> 4];
        d[1] = s_col32[c & 15];
      }
    } else {
      const uint8_t *const pat = tmsVram + ((reg[4] & 0x07) << 11) + sl;
      const uint32_t t = s_col32[reg[7] >> 4] ^ back;
      np = names + cr * 40;
      d[0] = d[1] = back;
      d += 2;
      for (int x = 0; x < 20; x++, d += 3, np += 2) {
        const unsigned b = ((pat[np[0] << 3] & 0xFC) << 4) | (pat[np[1] << 3] >> 2);
        d[0] = back ^ (t & s_nibMask[b >> 8]);
        d[1] = back ^ (t & s_nibMask[(b >> 4) & 15]);
        d[2] = back ^ (t & s_nibMask[b & 15]);
      }
      d[0] = d[1] = back;
    }
    if (sprites) {
      status = spriteLine(status, y, sprites);
      copyRow(row, s_line);
    }
  }
  tms.status = (uint8_t)(status | 0x80);
}
