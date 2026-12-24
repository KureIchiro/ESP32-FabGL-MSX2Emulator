// ============================================================================
//  V9958 (MSX2+ VDP)  実装メモは v9958.h を参照
// ============================================================================
#ifdef ARDUINO
#pragma GCC optimize("O3")
#endif
#include "v9958.h"
#include "msx2.h"
#include "z80core.h"
#include <string.h>

enum {
  MODE_G1 = 0x00, MODE_T1 = 0x01, MODE_MC = 0x02, MODE_G2 = 0x04, MODE_G3 = 0x08,
  MODE_T2 = 0x09, MODE_G4 = 0x0C, MODE_G5 = 0x10, MODE_G6 = 0x14, MODE_G7 = 0x1C
};

static VdpState S;
static uint8_t *vram;
static uint8_t **outRows;
static uint8_t syncBits;
static bool    vrFlag;
static bool    fhMatch;
static bool    is9938;
static int     adjY;

static MSX2_DRAM uint8_t palNat[16];
static MSX2_DRAM uint8_t g7Nat[256];
static MSX2_DRAM uint8_t g7SprNat[16];

alignas(4) static MSX2_DRAM uint8_t lb[1024];

#if defined(__GNUC__)
typedef uint32_t __attribute__((may_alias)) u32a;
typedef uint16_t __attribute__((may_alias)) u16a;
#define VDP_NOINLINE __attribute__((noinline))
#define VDP_INLINE   inline __attribute__((always_inline))
#else
typedef uint32_t u32a;
typedef uint16_t u16a;
#define VDP_NOINLINE __declspec(noinline)
#define VDP_INLINE   __forceinline
#endif
#ifndef VDP_HOT
#define VDP_HOT MSX2_FAST
#endif

extern "C" z80_t msx2_cpu;
static bool cfgDirty = true;
static uint32_t bmGen, bmMode = ~0u;
static uint32_t sprWGen, sprWMode = ~0u;
static MSX2_DRAM uint32_t nibW[256];
static MSX2_DRAM uint16_t sprDbl[256];

static inline int  curMode() { return ((S.reg[1] >> 4) & 1) | ((S.reg[1] >> 2) & 2) | ((S.reg[0] << 1) & 0x1C); }
static inline bool planarMode(int m) { return m == MODE_G6 || m == MODE_G7; }
static inline bool v9938Mode(int m) { return (m & 0x18) != 0; }
static inline uint32_t planar(uint32_t a) { return ((a >> 1) | ((a & 1) << 16)) & 0x1FFFF; }

static MSX2_DRAM uint8_t shA[0x280];
static MSX2_DRAM uint8_t shP[0x800];
static struct VdpHot {
  int32_t  evAt;
  uint32_t pl;
  uint8_t *vr;
  uint32_t a0, alen, p0;
} H = { INT32_MAX, 0, 0, 0x100000, 0, 0x100000 };

static MSX2_DRAM uint32_t sprLn[256];
static MSX2_DRAM uint8_t  sprY[32];
static int      sprH;
static uint32_t sprEnd;
static uint32_t sprVal;
static uint8_t  sprTerm;
static uint32_t sprYDirty = 0xFFFFFFFFu;

static inline void shPokeA(uint32_t a, uint8_t v) {
  uint32_t o = a - H.a0;
  if (o < H.alen) {
    shA[o] = v;
    o -= H.alen - 0x80;
    if (o < 0x80u && !(o & 3)) sprYDirty |= 0x80000000u >> (o >> 2);
  }
  o = a - H.p0;
  if (o < 0x800u) shP[o] = v;
}
static inline void shPoke(uint32_t a, uint8_t v) {
  if (H.pl & 2) a = ((a & 0xFFFF) << 1) | (a >> 16);
  shPokeA(a, v);
}
static void shLoad(uint8_t *t, uint32_t base, uint32_t s, uint32_t e) {
  if (!(H.pl & 2)) { memcpy(t + s, vram + base + s, e - s); return; }
  for (; s < e; s++) t[s] = vram[planar(base + s)];
}
static void shSync(uint32_t lo, uint32_t hi) {
  if (H.pl & 2) { uint32_t n = hi - lo; lo = (lo & 0xFFFF) << 1; hi = lo + n * 2; }
  uint32_t a1 = H.a0 + H.alen;
  if (lo < a1 && hi > H.a0) {
    uint32_t e = hi < a1 ? hi : a1;
    shLoad(shA, H.a0, lo > H.a0 ? lo - H.a0 : 0, e - H.a0);
    if (e > a1 - 0x80) sprYDirty = 0xFFFFFFFFu;
  }
  uint32_t p1 = H.p0 + 0x800;
  if (lo < p1 && hi > H.p0) shLoad(shP, H.p0, lo > H.p0 ? lo - H.p0 : 0, (hi < p1 ? hi : p1) - H.p0);
}
static void shSetup(uint32_t a0, uint32_t alen, uint32_t p0, uint32_t pl) {
  if (pl != (H.pl >> 1)) { H.a0 = H.p0 = 0x100000; H.alen = 0; H.pl ^= 2; }
  if (a0 != H.a0 || alen != H.alen) {
    H.a0 = a0; H.alen = alen;
    shLoad(shA, a0, 0, alen);
    sprYDirty = 0xFFFFFFFFu;
  }
  if (p0 != H.p0) { H.p0 = p0; shLoad(shP, p0, 0, 0x800); }
}
static inline void shInvalidate() { H.a0 = H.p0 = 0x100000; H.alen = 0; sprH = 0; }

#if defined(__GNUC__)
static inline uint32_t sprClz(uint32_t v) { return (uint32_t)__builtin_clz(v); }
#else
#include <intrin.h>
static inline uint32_t sprClz(uint32_t v) { unsigned long i; _BitScanReverse(&i, v); return 31 - i; }
#endif

static VDP_NOINLINE void sprYUpdate() {
  uint32_t dirty = sprYDirty;
  const uint8_t *ys = shA + H.alen - 0x80;
  const int h = sprH;
  sprYDirty = 0;
  while (dirty) {
    uint32_t i = sprClz(dirty), bit = 0x80000000u >> i;
    dirty &= ~bit;
    uint8_t n = ys[i * 4], o = sprY[i];
    if (n == o) continue;
    for (int k = 0; k < h; k++) sprLn[(uint8_t)(o + k)] &= ~bit;
    for (int k = 0; k < h; k++) sprLn[(uint8_t)(n + k)] |= bit;
    sprY[i] = n;
    if (n == sprTerm) sprEnd |= bit; else sprEnd &= ~bit;
  }
  sprVal = sprEnd ? ~(0xFFFFFFFFu >> sprClz(sprEnd)) : 0xFFFFFFFFu;
}
static void sprSetup(bool mode2, bool pl) {
  uint32_t a0 = (uint32_t)(S.reg[11] & 3) << 15;
  if (mode2) a0 |= (uint32_t)(S.reg[5] & 0xF8) << 7; else a0 |= (uint32_t)S.reg[5] << 7;
  shSetup(a0, mode2 ? 0x280 : 0x80, (uint32_t)(S.reg[6] & 0x3F) << 11, pl);
  int h = ((S.reg[1] & 2) ? 16 : 8) << (S.reg[1] & 1);
  uint8_t term = mode2 ? 216 : 208;
  if (h != sprH || term != sprTerm) {
    memset(sprLn, 0, sizeof(sprLn));
    sprH = h; sprTerm = term; sprEnd = 0;
    const uint8_t *ys = shA + H.alen - 0x80;
    for (uint32_t i = 0; i < 32; i++) {
      uint32_t bit = 0x80000000u >> i;
      uint8_t y = ys[i * 4];
      sprY[i] = y;
      for (int k = 0; k < h; k++) sprLn[(uint8_t)(y + k)] |= bit;
      if (y == term) sprEnd |= bit;
    }
    sprYDirty = 0;
    sprVal = sprEnd ? ~(0xFFFFFFFFu >> sprClz(sprEnd)) : 0xFFFFFFFFu;
  }
}

#ifndef ARDUINO
int vdpShadowMismatch() {
  int n = 0;
  if (H.alen) for (uint32_t i = 0; i < H.alen; i++) n += shA[i] != vram[(H.pl & 2) ? planar(H.a0 + i) : H.a0 + i];
  if (H.p0 < 0x20000) for (uint32_t i = 0; i < 0x800; i++) n += shP[i] != vram[(H.pl & 2) ? planar(H.p0 + i) : H.p0 + i];
  if (H.alen && sprH) {
    if (sprYDirty) sprYUpdate();
    for (int y = 0; y < 256; y++) {
      uint32_t w = 0;
      bool end = false;
      for (int i = 0; i < 32; i++) {
        uint8_t sy = shA[H.alen - 0x80 + i * 4];
        if (sy == sprTerm) end = true;
        if (!end && ((y - sy) & 0xFF) < sprH) w |= 0x80000000u >> i;
      }
      n += (sprLn[y] & sprVal) != w;
    }
  }
  return n;
}
#endif

#if MSX2_PROFILE
static VdpProf P;
VdpProf *vdpProf() { return &P; }
#endif

static inline uint8_t nat(int r2, int g2, int b2) {
  return syncBits | (uint8_t)((b2 << 4) | (g2 << 2) | r2);
}
static void updatePalNat(int i) {
  uint16_t p = S.palette[i];
  uint8_t n = nat(((p >> 8) & 7) >> 1, ((p >> 4) & 7) >> 1, (p & 7) >> 1);
  if (palNat[i] != n) { palNat[i] = n; cfgDirty = true; }
}

static const uint16_t kDefaultPalette[16] = {
  0x000, 0x000, 0x161, 0x373, 0x117, 0x237, 0x511, 0x267,
  0x711, 0x733, 0x661, 0x664, 0x141, 0x625, 0x555, 0x777
};
static const uint16_t kG7SpritePalette[16] = {
  0x000, 0x002, 0x030, 0x032, 0x300, 0x302, 0x330, 0x332,
  0x472, 0x007, 0x070, 0x077, 0x700, 0x707, 0x770, 0x777
};

void vdpInit(uint8_t *vramBuf, uint8_t **rows, uint8_t sync) {
  vram = vramBuf;
  H.vr = vramBuf;
  outRows = rows;
  syncBits = sync;
  for (int i = 0; i < 256; i++) {
    int g = (i >> 5) & 7, r = (i >> 2) & 7, b = i & 3;
    g7Nat[i] = nat(r >> 1, g >> 1, b);
  }
  for (int i = 0; i < 16; i++) {
    uint16_t p = kG7SpritePalette[i];
    g7SprNat[i] = nat(((p >> 4) & 7) >> 1, ((p >> 8) & 7) >> 1, (p & 7) >> 1);
  }
  for (uint32_t i = 0; i < 256; i++) {
    uint32_t w = 0;
    for (int k = 0; k < 8; k++) if (i & (0x80u >> k)) w |= 0xFu << ((k ^ 1) * 4);
    nibW[i] = w;
    w = 0;
    for (int k = 0; k < 8; k++) if (i & (1u << k)) w |= 3u << (k * 2);
    sprDbl[i] = (uint16_t)w;
  }
  vdpReset();
}

struct VdpCmd {
  bool active;
  int  op, lop;
  int  sx, sy, dx, dy, nx, ny;
  int  dix, diy;
  int  x, y, sxc, i, rows;
  bool blk;
  int  bnx, bleft, rowCost, credit;
  int  syncCyc;
  uint8_t bclr;
  uint8_t regW;
};
static VdpCmd C;

static int pendLine = -1, pendRow;
static const int kRenderCycle = MSX2_CYCLES_PER_LINE * 9 / 16;
static const int kCmCreditPerLine = 1368 * MSX2_VDP_CMD_SPEED / 100;

static int     lcCpl = MSX2_CYCLES_PER_LINE;
static int32_t lcRender = MSX2_CYCLES_PER_LINE - kRenderCycle;
static int32_t lcHr = MSX2_CYCLES_PER_LINE / 4;
static void vdpSyncSlow();
static inline void vdpSync() { if (MSX2_UNLIKELY(msx2_cpu.icount <= H.evAt)) vdpSyncSlow(); }

static inline int32_t icAt(int cyc) {
  if (MSX2_LIKELY(lcCpl == MSX2_CYCLES_PER_LINE)) return MSX2_CYCLES_PER_LINE - cyc;
  return lcCpl - (cyc * lcCpl + MSX2_CYCLES_PER_LINE - 1) / MSX2_CYCLES_PER_LINE;
}
void vdpSetLineCycles(int cpl) {
  lcCpl = cpl;
  lcRender = icAt(kRenderCycle);
  lcHr = icAt(MSX2_CYCLES_PER_LINE * 3 / 4);
  H.evAt = INT32_MAX;
}
static inline int lineCycleNow() {
  int c = lcCpl - msx2_cpu.icount;
  if (c < 0) c = 0;
  if (MSX2_UNLIKELY(lcCpl != MSX2_CYCLES_PER_LINE)) c = c * MSX2_CYCLES_PER_LINE / lcCpl;
  return c > MSX2_CYCLES_PER_LINE ? MSX2_CYCLES_PER_LINE : c;
}
static VDP_NOINLINE int32_t VDP_HOT evCommand(int32_t at) {
  if (!kCmCreditPerLine) return at;
  const int c = C.syncCyc + (C.rowCost - C.credit + kCmCreditPerLine - 1) / (kCmCreditPerLine ? kCmCreditPerLine : 1);
  if (c > MSX2_CYCLES_PER_LINE) return at;
  const int32_t k = icAt(c);
  return k > at ? k : at;
}
static VDP_INLINE void evUpdate() {
  int32_t at = pendLine >= 0 ? lcRender : INT32_MIN;
  if (MSX2_UNLIKELY(C.blk)) at = evCommand(at);
  H.evAt = at;
}

static bool mdV9938;
static void modeFlags() { int m = curMode(); H.pl = (H.pl & 2) | (planarMode(m) ? 1 : 0); mdV9938 = v9938Mode(m); }

void vdpInvalidate() {
  shInvalidate();
  cfgDirty = true;
  bmMode = ~0u;
  sprWMode = ~0u;
  modeFlags();
  H.evAt = INT32_MAX;
}

void vdpReset() {
  memset(&S, 0, sizeof(S));
  memset(&C, 0, sizeof(C));
  pendLine = -1;
  shInvalidate();
  memcpy(S.palette, kDefaultPalette, sizeof(kDefaultPalette));
  for (int i = 0; i < 16; i++) updatePalNat(i);
  S.blinkCounter = 1;
  vrFlag = false;
  adjY = 0;
  vdpInvalidate();
}

void vdpSetV9938(bool v9938) { is9938 = v9938; }
bool vdpIsV9938() { return is9938; }

static inline int adjustOffset(int nib) { return nib < 8 ? -nib : 16 - nib; }

VdpState *vdpState() { return &S; }
uint8_t  *vdpVram()  { return vram; }
int vdpDisplayMode() { return curMode(); }
int vdpDisplayLines() { return (S.reg[9] & 0x80) ? 212 : 192; }

bool vdpIrq() {
  return ((S.status[0] & 0x80) && (S.reg[1] & 0x20)) ||
         ((S.status[1] & 0x01) && (S.reg[0] & 0x10));
}

static int cm;
static int cmW;
static int cmS;
static int cmBp;
static int cmPl;
static int cmYM;
static uint8_t  cmM;
static uint32_t cmRep;

static void cmdSetMode() {
  switch (curMode()) {
    case MODE_G4: cm = 0; cmW = 256; break;
    case MODE_G5: cm = 1; cmW = 512; break;
    case MODE_G6: cm = 2; cmW = 512; break;
    default:      cm = 3; cmW = 256; break;
  }
  cmS   = cm == 1 ? 2 : (cm == 3 ? 0 : 1);
  cmBp  = 3 - cmS;
  cmPl  = cm >= 2;
  cmYM  = cmPl ? 511 : 1023;
  cmM   = (uint8_t)((1u << (1 << cmBp)) - 1);
  cmRep = cm == 1 ? 0x55555555u : (cm == 3 ? 0x01010101u : 0x11111111u);
}
template<int M> struct CmK {
  enum { YM = M < 2 ? 1023 : 511, RS = M < 2 ? 7 : 8, XM = (M == 1 || M == 2) ? 511 : 255, W = XM + 1,
         S = M == 1 ? 2 : (M == 3 ? 0 : 1), BP = 3 - S, PK = (1 << S) - 1, PL = M >= 2, MASK = (1 << (1 << BP)) - 1 };
};
template<int M> static inline uint32_t cmAddrT(int x, int y) {
  uint32_t la = ((uint32_t)(y & CmK<M>::YM) << CmK<M>::RS) | ((uint32_t)(x & CmK<M>::XM) >> CmK<M>::S);
  return CmK<M>::PL ? ((la >> 1) | ((la & 1) << 16)) : la;
}
template<int M> static inline int cmShiftT(int x) { return ((~x) & CmK<M>::PK) << CmK<M>::BP; }
template<int M> static inline uint8_t pgetT(int x, int y) {
  return (vram[cmAddrT<M>(x, y)] >> cmShiftT<M>(x)) & CmK<M>::MASK;
}
template<int M> static inline void psetT(int x, int y, uint8_t c, int lop) {
  const uint32_t m = CmK<M>::MASK;
  uint32_t a = cmAddrT<M>(x, y);
  int sh = cmShiftT<M>(x);
  c &= m;
  if ((lop & 8) && c == 0) return;
  uint32_t b = vram[a], d = (b >> sh) & m, r;
  switch (lop & 7) {
    case 0:  r = c; break;
    case 1:  r = c & d; break;
    case 2:  r = c | d; break;
    case 3:  r = c ^ d; break;
    case 4:  r = (~c) & m; break;
    default: return;
  }
  vram[a] = (uint8_t)((b & ~(m << sh)) | (r << sh));
  shPoke(a, vram[a]);
}
static inline int cmPixPerByte() { return 1 << cmS; }
static inline uint8_t cmMask() { return cmM; }
static inline uint8_t pget(int x, int y) {
  switch (cm) {
    case 0:  return pgetT<0>(x, y);
    case 1:  return pgetT<1>(x, y);
    case 2:  return pgetT<2>(x, y);
    default: return pgetT<3>(x, y);
  }
}
static inline void pset(int x, int y, uint8_t c, int lop) {
  switch (cm) {
    case 0:  psetT<0>(x, y, c, lop); break;
    case 1:  psetT<1>(x, y, c, lop); break;
    case 2:  psetT<2>(x, y, c, lop); break;
    default: psetT<3>(x, y, c, lop); break;
  }
}

#if defined(__GNUC__)
typedef uint32_t __attribute__((may_alias)) cmU32;
#define CM_NOINLINE __attribute__((noinline))
#else
typedef uint32_t cmU32;
#define CM_NOINLINE
#endif
static inline uint32_t cmOff(uint32_t a) { return (a >> cmPl) | ((a & (uint32_t)cmPl) << 16); }
static inline int cmMin(int a, int b) { return a < b ? a : b; }
static inline uint32_t cmRow(int y) { return (uint32_t)(y & cmYM) << 7; }

static inline int cmAvailP(int x, int dix) { return x >= cmW ? 0 : (dix > 0 ? cmW - x : x + 1); }
static inline int cmAvailB(int x, int dix) {
  if (x >= cmW) return 0;
  int q = x >> cmS;
  return dix > 0 ? (cmW >> cmS) - q : q + 1;
}

struct CmRun { uint32_t d, s, s2; int n; };
static int cmRuns(int b0, int b1, int db, CmRun *r) {
  int k = 0;
  if (!cmPl) {
    if (b0 <= b1) { r[0].d = b0; r[0].s = b0 + db; r[0].s2 = b0 + db + 1; r[0].n = b1 - b0 + 1; k = 1; }
    return k;
  }
  int e = b0 + (b0 & 1), o = b0 | 1;
  if (e <= b1) { r[k].d = cmOff(e); r[k].s = cmOff(e + db); r[k].s2 = cmOff(e + db + 1); r[k].n = ((b1 - e) >> 1) + 1; k++; }
  if (o <= b1) { r[k].d = cmOff(o); r[k].s = cmOff(o + db); r[k].s2 = cmOff(o + db + 1); r[k].n = ((b1 - o) >> 1) + 1; k++; }
  return k;
}

static inline void cmFill(uint8_t *p, int n, uint8_t v) {
  if (n >= 8) memset(p, v, n); else while (n-- > 0) *p++ = v;
}
static inline void cmCopy(uint8_t *d, const uint8_t *s, int n) {
  if (n >= 8) memcpy(d, s, n); else while (n-- > 0) *d++ = *s++;
}
static void cmApply(uint8_t *p, int n, uint32_t A, uint32_t X) {
  for (; n > 0 && ((uintptr_t)p & 3); n--, p++) *p = (uint8_t)((*p & A) ^ X);
  cmU32 *w = (cmU32 *)p;
  for (; n >= 4; n -= 4, w++) *w = (*w & A) ^ X;
  for (p = (uint8_t *)w; n > 0; n--, p++) *p = (uint8_t)((*p & A) ^ X);
}

static bool cmLopAX(int lop, uint8_t c, uint32_t &A, uint32_t &X) {
  uint32_t m = cmM, a, x;
  c &= m;
  if ((lop & 8) && c == 0) return false;
  switch (lop & 7) {
    case 0:  a = 0;       x = c; break;
    case 1:  a = c;       x = 0; break;
    case 2:  a = ~c & m;  x = c; break;
    case 3:  a = m;       x = c; break;
    case 4:  a = 0;       x = ~c & m; break;
    default: return false;
  }
  A = a * cmRep; X = x * cmRep;
  return true;
}

template<int T> static inline uint32_t cmNzMask(uint32_t s) {
  if (T == 1) { uint32_t x = s | (s >> 2); x |= x >> 1; x &= 0x11111111u; return (x << 4) - x; }
  if (T == 2) { uint32_t x = (s | (s >> 1)) & 0x55555555u; return x | (x << 1); }
  uint32_t x = s | (s >> 4); x |= x >> 2; x |= x >> 1; x &= 0x01010101u; return (x << 8) - x;
}
template<int OP, int T> static inline uint32_t cmLop(uint32_t s, uint32_t t) {
  uint32_t r = OP == 0 ? s : OP == 1 ? (s & t) : OP == 2 ? (s | t) : OP == 3 ? (s ^ t) : ~s;
  if (T) r = t ^ ((t ^ r) & cmNzMask<T>(s));
  return r;
}
template<int OP, int T> static void cmLopRun(uint8_t *d, const uint8_t *s, int n) {
  for (; n > 0 && ((uintptr_t)d & 3); n--, d++, s++) *d = (uint8_t)cmLop<OP, T>(*s, *d);
  if (n >= 4) {
    cmU32 *w = (cmU32 *)d;
    int o = (int)((uintptr_t)s & 3);
    if (!o) {
      const cmU32 *v = (const cmU32 *)s;
      for (; n >= 4; n -= 4, w++, v++) *w = cmLop<OP, T>(*v, *w);
      s = (const uint8_t *)v;
    } else {
      const cmU32 *v = (const cmU32 *)(s - o);
      int sr = o * 8, sl = 32 - sr;
      uint32_t a = *v++;
      for (; n >= 4; n -= 4, w++) {
        uint32_t b = *v++;
        *w = cmLop<OP, T>((a >> sr) | (b << sl), *w);
        a = b;
      }
      s = (const uint8_t *)v - 4 + o;
    }
    d = (uint8_t *)w;
  }
  for (; n > 0; n--, d++, s++) *d = (uint8_t)cmLop<OP, T>(*s, *d);
}
static void cmCopyRun(uint8_t *d, const uint8_t *s, int n) { cmCopy(d, s, n); }
typedef void (*CmRunFn)(uint8_t *, const uint8_t *, int);
static const CmRunFn kCmLopRun[5][4] = {
  { cmCopyRun,       cmLopRun<0, 1>, cmLopRun<0, 2>, cmLopRun<0, 3> },
  { cmLopRun<1, 0>,  cmLopRun<1, 1>, cmLopRun<1, 2>, cmLopRun<1, 3> },
  { cmLopRun<2, 0>,  cmLopRun<2, 0>, cmLopRun<2, 0>, cmLopRun<2, 0> },
  { cmLopRun<3, 0>,  cmLopRun<3, 0>, cmLopRun<3, 0>, cmLopRun<3, 0> },
  { cmLopRun<4, 0>,  cmLopRun<4, 1>, cmLopRun<4, 2>, cmLopRun<4, 3> },
};
static uint8_t cmLopByte(int lop, uint32_t s, uint32_t t) {
  uint32_t r;
  switch (lop & 7) {
    case 0:  r = s; break;
    case 1:  r = s & t; break;
    case 2:  r = s | t; break;
    case 3:  r = s ^ t; break;
    default: r = ~s; break;
  }
  if (lop & 8) r = t ^ ((t ^ r) & (cmBp == 2 ? cmNzMask<1>(s) : cmBp == 1 ? cmNzMask<2>(s) : cmNzMask<3>(s)));
  return (uint8_t)r;
}
template<int M> CM_NOINLINE static void cmLmmmPixT(int xs, int xd, int n, int dix, uint32_t rs, uint32_t rd, int lop) {
  typedef CmK<M> K;
  uint8_t *vr = vram;
  const int op = lop & 7;
  const bool t = (lop & 8) != 0;
  for (; n > 0; n--, xs += dix, xd += dix) {
    uint32_t bs = (uint32_t)xs >> K::S, bd = (uint32_t)xd >> K::S;
    uint32_t c = ((uint32_t)vr[rs + (K::PL ? ((bs >> 1) | ((bs & 1) << 16)) : bs)] >> cmShiftT<M>(xs)) & K::MASK;
    if (t && c == 0) continue;
    uint32_t a = rd + (K::PL ? ((bd >> 1) | ((bd & 1) << 16)) : bd);
    int sh = cmShiftT<M>(xd);
    uint32_t b = vr[a], d = (b >> sh) & K::MASK, r;
    switch (op) {
      case 0:  r = c; break;
      case 1:  r = c & d; break;
      case 2:  r = c | d; break;
      case 3:  r = c ^ d; break;
      default: r = (~c) & K::MASK; break;
    }
    vr[a] = (uint8_t)((b & ~((uint32_t)K::MASK << sh)) | (r << sh));
  }
}
static void cmLmmmPix(int xs, int xd, int n, int dix, uint32_t rs, uint32_t rd, int lop) {
  switch (cm) {
    case 0:  cmLmmmPixT<0>(xs, xd, n, dix, rs, rd, lop); break;
    case 1:  cmLmmmPixT<1>(xs, xd, n, dix, rs, rd, lop); break;
    case 2:  cmLmmmPixT<2>(xs, xd, n, dix, rs, rd, lop); break;
    default: cmLmmmPixT<3>(xs, xd, n, dix, rs, rd, lop); break;
  }
}
static int cmEdges(int xa, int xb, int *b0, int *b1, int *eb, uint8_t *em) {
  int pk = (1 << cmS) - 1, ne = 0;
  uint32_t fm = 0xFFu >> ((xa & pk) << cmBp), lm = (0xFFu << ((pk - (xb & pk)) << cmBp)) & 0xFF;
  *b0 = xa >> cmS; *b1 = xb >> cmS;
  if (*b0 == *b1) fm &= lm, lm = 0xFF;
  if (fm != 0xFF) { eb[ne] = *b0; em[ne++] = (uint8_t)fm; ++*b0; }
  if (lm != 0xFF) { eb[ne] = *b1; em[ne++] = (uint8_t)lm; --*b1; }
  return ne;
}

alignas(4) static MSX2_DRAM uint8_t cmTmp[264];

CM_NOINLINE static void cmShiftRow(uint8_t *t, const uint8_t *pa, const uint8_t *pb, int n, int sb) {
  const int rb = 8 - sb;
  const uint32_t mh = ((0xFFu << sb) & 0xFFu) * 0x01010101u, ml = (0xFFu >> rb) * 0x01010101u;
  int nw = n >> 2;
  if (nw > 0) {
    int oa = (int)((uintptr_t)pa & 3), ob = (int)((uintptr_t)pb & 3), sa = oa * 8, sbb = ob * 8;
    const cmU32 *va = (const cmU32 *)(pa - oa), *vb = (const cmU32 *)(pb - ob);
    cmU32 *w = (cmU32 *)t;
    uint32_t a = oa ? *va++ : 0, b = ob ? *vb++ : 0;
    for (int k = 0; k < nw; k++) {
      uint32_t A, B;
      if (oa) { uint32_t a2 = *va++; A = (a >> sa) | (a2 << (32 - sa)); a = a2; } else A = *va++;
      if (ob) { uint32_t b2 = *vb++; B = (b >> sbb) | (b2 << (32 - sbb)); b = b2; } else B = *vb++;
      w[k] = ((A << sb) & mh) | ((B >> rb) & ml);
    }
  }
  for (int i = nw * 4; i < n; i++) t[i] = (uint8_t)((pa[i] << sb) | (pb[i] >> rb));
}

CM_NOINLINE static void cmdLmmv(uint8_t clr, int nx, int ny) {
  int dix = C.dix, diy = C.diy;
  int cnt = cmMin(nx, cmAvailP(C.dx, dix));
  uint32_t A, X;
  if (cnt > 0 && cmLopAX(C.lop, clr, A, X)) {
    int xa = dix > 0 ? C.dx : C.dx - cnt + 1, b0, b1, eb[2];
    uint8_t em[2];
    int ne = cmEdges(xa, xa + cnt - 1, &b0, &b1, eb, em);
    uint32_t eo[2];
    for (int k = 0; k < ne; k++) eo[k] = cmOff(eb[k]);
    CmRun r[2];
    int nr = cmRuns(b0, b1, 0, r), y = C.dy;
    uint8_t *vr = vram;
    for (int j = 0; j < ny; j++, y += diy) {
      uint8_t *row = vr + cmRow(y);
      for (int k = 0; k < ne; k++) {
        uint8_t *p = row + eo[k];
        *p = (uint8_t)((*p & (A | (uint8_t)~em[k])) ^ (X & em[k]));
      }
      for (int k = 0; k < nr; k++) {
        if (!A) cmFill(row + r[k].d, r[k].n, (uint8_t)X);
        else    cmApply(row + r[k].d, r[k].n, A, X);
      }
    }
  }
  C.dy += ny * diy;
}

CM_NOINLINE static void cmdLmmm(int nx, int ny) {
  int dix = C.dix, diy = C.diy, lop = C.lop;
  int cnt = cmMin(nx, cmMin(cmAvailP(C.sx, dix), cmAvailP(C.dx, dix)));
  if (cnt > 0 && (lop & 7) <= 4) {
    int delta = C.sx - C.dx;
    int xa = dix > 0 ? C.dx : C.dx - cnt + 1, xb = xa + cnt - 1;
    bool same = ((C.dy - C.sy) & cmYM) == 0;
    int ys = C.sy, yd = C.dy;
    if (same && delta != 0 && delta < cnt && -delta < cnt) {
      for (int j = 0; j < ny; j++, yd += diy) {
        uint32_t rw = cmRow(yd);
        cmLmmmPix(C.sx, C.dx, cnt, dix, rw, rw, lop);
      }
    } else if (!(same && delta == 0 && (lop & 7) <= 2)) {
      int s = cmS, pk = (1 << cmS) - 1;
      CmRunFn fn = kCmLopRun[lop & 7][(lop & 8) ? (cm == 1 ? 2 : (cm == 3 ? 3 : 1)) : 0];
      uint8_t *vr = vram;
      CmRun r[2];
      if (!(delta & pk)) {
        int db = delta >> s, b0, b1, eb[2];
        uint8_t em[2];
        int ne = cmEdges(xa, xb, &b0, &b1, eb, em);
        uint32_t eo[2], es[2];
        for (int k = 0; k < ne; k++) { eo[k] = cmOff(eb[k]); es[k] = cmOff(eb[k] + db); }
        int nr = cmRuns(b0, b1, db, r);
        for (int j = 0; j < ny; j++, ys += diy, yd += diy) {
          uint8_t *rs = vr + cmRow(ys), *rd = vr + cmRow(yd);
          for (int k = 0; k < ne; k++) {
            uint8_t *p = rd + eo[k], t = *p;
            *p = (uint8_t)(t ^ ((t ^ cmLopByte(lop, rs[es[k]], t)) & em[k]));
          }
          for (int k = 0; k < nr; k++) fn(rd + r[k].d, rs + r[k].s, r[k].n);
        }
      } else {
        int D = delta * (1 << cmBp), jd = D >> 3, sb = D & 7;
        int b0, b1, eb[2];
        uint8_t em[2];
        int ne = cmEdges(xa, xb, &b0, &b1, eb, em);
        uint32_t eo[2], ea[2], ec[2];
        for (int k = 0; k < ne; k++) {
          eo[k] = cmOff(eb[k]);
          ea[k] = cmOff((uint32_t)(eb[k] + jd)); ec[k] = cmOff((uint32_t)(eb[k] + jd + 1));
        }
        int nr = cmRuns(b0, b1, jd, r);
        for (int j = 0; j < ny; j++, ys += diy, yd += diy) {
          uint32_t ros = cmRow(ys);
          const uint8_t *rs = vr + ros;
          uint8_t *rd = vr + cmRow(yd), *t = cmTmp;
          for (int k = 0; k < nr; k++) {
            cmShiftRow(t, rs + r[k].s, rs + r[k].s2, r[k].n, sb);
            fn(rd + r[k].d, t, r[k].n);
            t += (r[k].n + 3) & ~3;
          }
          for (int k = 0; k < ne; k++) {
            uint32_t sv = (uint32_t)(vr[(ros + ea[k]) & 0x1FFFF] << sb) | (vr[(ros + ec[k]) & 0x1FFFF] >> (8 - sb));
            uint8_t *p = rd + eo[k], tv = *p;
            *p = (uint8_t)(tv ^ ((tv ^ cmLopByte(lop, sv & 0xFF, tv)) & em[k]));
          }
        }
      }
    }
  }
  C.sy += ny * diy; C.dy += ny * diy;
}

CM_NOINLINE static void cmdHmmv(uint8_t clr, int nx, int ny) {
  int dix = C.dix, diy = C.diy, n = nx >> cmS;
  if (n <= 0) n = 1;
  int cnt = cmMin(n, cmAvailB(C.dx, dix));
  if (cnt > 0) {
    int q = C.dx >> cmS, b0 = dix > 0 ? q : q - cnt + 1, y = C.dy;
    CmRun r[2];
    int nr = cmRuns(b0, b0 + cnt - 1, 0, r);
    uint8_t *vr = vram;
    for (int j = 0; j < ny; j++, y += diy) {
      uint8_t *row = vr + cmRow(y);
      for (int k = 0; k < nr; k++) cmFill(row + r[k].d, r[k].n, clr);
    }
  }
  C.dy += ny * diy;
}

CM_NOINLINE static void cmdHmmm(int nx, int ny) {
  int dix = C.dix, diy = C.diy, n = nx >> cmS;
  if (n <= 0) n = 1;
  int cnt = cmMin(n, cmMin(cmAvailB(C.sx, dix), cmAvailB(C.dx, dix)));
  if (cnt > 0) {
    int qs = C.sx >> cmS, qd = C.dx >> cmS, db = qs - qd;
    int b0 = dix > 0 ? qd : qd - cnt + 1, ys = C.sy, yd = C.dy;
    bool same = ((C.dy - C.sy) & cmYM) == 0;
    uint8_t *vr = vram;
    if (!same || db >= cnt || -db >= cnt) {
      CmRun r[2];
      int nr = cmRuns(b0, b0 + cnt - 1, db, r);
      for (int j = 0; j < ny; j++, ys += diy, yd += diy) {
        const uint8_t *rs = vr + cmRow(ys);
        uint8_t *rd = vr + cmRow(yd);
        for (int k = 0; k < nr; k++) cmCopy(rd + r[k].d, rs + r[k].s, r[k].n);
      }
    } else if (db != 0) {
      if (!cmPl && db * dix > 0) {
        for (int j = 0; j < ny; j++, yd += diy) {
          uint8_t *row = vr + cmRow(yd);
          memmove(row + b0, row + b0 + db, cnt);
        }
      } else {
        for (int j = 0; j < ny; j++, yd += diy) {
          uint8_t *row = vr + cmRow(yd);
          for (int i = 0, xs = qs, xd = qd; i < cnt; i++, xs += dix, xd += dix) row[cmOff(xd)] = row[cmOff(xs)];
        }
      }
    }
  }
  C.sy += ny * diy; C.dy += ny * diy;
}

CM_NOINLINE static void cmdYmmm(int ny) {
  int dix = C.dix, diy = C.diy;
  int cnt = cmAvailB(C.dx, dix);
  if (cnt > 0 && ((C.dy - C.sy) & cmYM) != 0) {
    int q = C.dx >> cmS, b0 = dix > 0 ? q : q - cnt + 1, ys = C.sy, yd = C.dy;
    CmRun r[2];
    int nr = cmRuns(b0, b0 + cnt - 1, 0, r);
    uint8_t *vr = vram;
    for (int j = 0; j < ny; j++, ys += diy, yd += diy) {
      const uint8_t *rs = vr + cmRow(ys);
      uint8_t *rd = vr + cmRow(yd);
      for (int k = 0; k < nr; k++) cmCopy(rd + r[k].d, rs + r[k].s, r[k].n);
    }
  }
  C.sy += ny * diy; C.dy += ny * diy;
}

static void cmdFinish() {
  C.active = false;
  if (!(C.regW & 1)) { S.reg[34] = C.sy & 0xFF; S.reg[35] = (C.sy >> 8) & 3; }
  if (!(C.regW & 2)) { S.reg[38] = C.dy & 0xFF; S.reg[39] = (C.dy >> 8) & 3; }
  C.regW = 0;
}

typedef void (*CmXferW)(uint8_t);
static int cmStepX;
static CmXferW cmXferW;
static void (*cmXferR)();

template<int M> static inline bool cmAdvT() {
  C.x += cmStepX;
  if (++C.i >= C.nx || (unsigned)C.x >= (unsigned)CmK<M>::W) {
    C.i = 0;
    C.x = C.sxc;
    C.dy += C.diy; C.sy += C.diy;
    C.y += C.diy;
    if (--C.rows <= 0) { cmdFinish(); return false; }
  }
  return true;
}
template<int M> static void cmLmmcT(uint8_t v) { psetT<M>(C.x, C.y, v, C.lop); cmAdvT<M>(); }
template<int M> static void cmHmmcT(uint8_t v) {
  uint32_t a = cmAddrT<M>(C.x, C.y);
  vram[a] = v;
  shPoke(a, v);
  cmAdvT<M>();
}
template<int M> static void cmLmcmT() { if (cmAdvT<M>()) S.status[7] = pgetT<M>(C.x, C.y); }
static const CmXferW kCmLmmc[4] = { cmLmmcT<0>, cmLmmcT<1>, cmLmmcT<2>, cmLmmcT<3> };
static const CmXferW kCmHmmc[4] = { cmHmmcT<0>, cmHmmcT<1>, cmHmmcT<2>, cmHmmcT<3> };
static void (*const kCmLmcm[4])() = { cmLmcmT<0>, cmLmcmT<1>, cmLmcmT<2>, cmLmcmT<3> };

template<int M, int MAJ> CM_NOINLINE static int cmLineT(int x, int y, int nx, int ny, int dix, int diy,
                                                        uint32_t A, uint32_t X) {
  uint8_t *vr = vram;
  int asx = ((nx - 1) >> 1) & 1023;
  for (int n = nx;; n--) {
    uint32_t a = cmAddrT<M>(x, y), pm = (uint32_t)CmK<M>::MASK << cmShiftT<M>(x);
    vr[a] = (uint8_t)((vr[a] & (A | ~pm)) ^ (X & pm));
    shPoke(a, vr[a]);
    if (!MAJ) {
      x += dix;
      if (asx < ny) { asx += nx; y += diy; }
    } else {
      y += diy;
      if (asx < ny) { asx += nx; x += dix; }
    }
    asx = (asx - ny) & 1023;
    if (n == 0 || (unsigned)x >= (unsigned)CmK<M>::W) break;
  }
  return y;
}
static void cmdLine(uint8_t clr, int lop, int arg) {
  int nx = C.nx & 1023, ny = C.ny & 1023;
  uint32_t A, X;
  if (!cmLopAX(lop, clr, A, X)) { A = 0xFFFFFFFFu; X = 0; }
  int (*fn)(int, int, int, int, int, int, uint32_t, uint32_t);
  switch (cm * 2 + (arg & 1)) {
    case 0:  fn = cmLineT<0, 0>; break;
    case 1:  fn = cmLineT<0, 1>; break;
    case 2:  fn = cmLineT<1, 0>; break;
    case 3:  fn = cmLineT<1, 1>; break;
    case 4:  fn = cmLineT<2, 0>; break;
    case 5:  fn = cmLineT<2, 1>; break;
    case 6:  fn = cmLineT<3, 0>; break;
    default: fn = cmLineT<3, 1>; break;
  }
  C.dy = fn(C.dx, C.dy, nx, ny, C.dix, C.diy, A, X);
}

template<int M> CM_NOINLINE static int cmSrchT(int x, int y, int dix, uint8_t want, bool eq, bool *found) {
  const uint8_t *vr = vram;
  for (;;) {
    uint8_t c = (vr[cmAddrT<M>(x, y)] >> cmShiftT<M>(x)) & CmK<M>::MASK;
    if (eq ? (c != want) : (c == want)) { *found = true; break; }
    x += dix;
    if (!(x >= 0 && x < CmK<M>::W)) break;
  }
  return x;
}

static int cmTiming(int op) {
  static const uint8_t t[7][4] = {
    { 92, 125,  92,  92 },
    {120, 147, 120, 132 },
    { 98, 137,  98, 124 },
    {129, 197, 129, 132 },
    { 49,  65,  49,  62 },
    { 92, 136,  92,  97 },
    { 65, 125,  65,  68 },
  };
  int k = ((S.reg[1] >> 6) & 1) | (S.reg[8] & 2);
  int r = op == 0x6 ? 0 : op == 0x7 ? 1 : op == 0x8 ? 2 : op == 0x9 ? 3 : op == 0xC ? 4 : op == 0xD ? 5 : 6;
  return t[r][k];
}

static void cmdMarkRows(int y0, int n, int diy) {
  if (!H.alen && H.p0 >= 0x20000) return;
  for (int k = 0; k < n; k++) {
    uint32_t lo = (uint32_t)((y0 + k * diy) & cmYM) << 7;
    shSync(lo, lo + 128);
    if (cmPl) shSync(lo | 0x10000, (lo | 0x10000) + 128);
  }
}

static void cmdBusy(int units, int rows) {
  if (units < 1) units = 1;
  C.blk = true;
  C.bleft = rows;
  C.rowCost = units * cmTiming(C.op) * MSX2_CYCLES_PER_LINE;
  C.credit = 0;
  C.syncCyc = lineCycleNow();
}

static void cmdSyncTo(int cyc) {
  if (cyc <= C.syncCyc) return;
#if MSX2_PROFILE
  uint32_t t0 = msx2ProfClock();
#endif
  C.credit += (cyc - C.syncCyc) * kCmCreditPerLine;
  C.syncCyc = cyc;
  if (C.credit >= C.rowCost) {
    int n = C.credit / C.rowCost;
    if (n > C.bleft) n = C.bleft;
    C.credit -= n * C.rowCost;
    int y0 = C.dy;
    switch (C.op) {
      case 0x8: cmdLmmv(C.bclr, C.bnx, n); cmdMarkRows(y0, n, C.diy); break;
      case 0x9: cmdLmmm(C.bnx, n); cmdMarkRows(y0, n, C.diy); break;
      case 0xC: cmdHmmv(C.bclr, C.bnx, n); cmdMarkRows(y0, n, C.diy); break;
      case 0xD: cmdHmmm(C.bnx, n); cmdMarkRows(y0, n, C.diy); break;
      case 0xE: cmdYmmm(n); cmdMarkRows(y0, n, C.diy); break;
      default: break;
    }
    if ((C.bleft -= n) <= 0) { C.blk = false; cmdFinish(); }
  }
#if MSX2_PROFILE
  P.cmdCycles[C.op] += msx2ProfClock() - t0;
#endif
}

static void cmdStart(uint8_t v) {
  cmdSetMode();
  C.op  = v >> 4;
  C.lop = v & 15;
  C.sx = S.reg[32] | ((S.reg[33] & 1) << 8);
  C.sy = S.reg[34] | ((S.reg[35] & 3) << 8);
  C.dx = S.reg[36] | ((S.reg[37] & 1) << 8);
  C.dy = S.reg[38] | ((S.reg[39] & 3) << 8);
  C.nx = S.reg[40] | ((S.reg[41] & 1) << 8);
  C.ny = S.reg[42] | ((S.reg[43] & 3) << 8);
  uint8_t arg = S.reg[45], clr = S.reg[44];
  C.dix = (arg & 4) ? -1 : 1;
  C.diy = (arg & 8) ? -1 : 1;
  int nx = C.nx ? C.nx : 512, ny = C.ny ? C.ny : 1024;
  C.active = false;
  C.blk = false;
  C.regW = 0;
#if MSX2_PROFILE
  switch (C.op) {
    case 0x7: P.cmdDots += (C.nx & 1023) + 1; break;
    case 0x8: case 0x9: case 0xC: case 0xD: P.cmdDots += (uint32_t)nx * ny; break;
    case 0xE: {
      int w = (C.dx >= cmW) ? 0 : (C.dix > 0 ? cmW - C.dx : C.dx + 1);
      P.cmdDots += (uint32_t)w * ny;
      break;
    }
    default: break;
  }
#endif

  switch (C.op) {
    case 0x4:
      S.status[7] = pget(C.sx, C.sy);
      return;
    case 0x5:
      pset(C.dx, C.dy, clr, C.lop);
      return;
    case 0x6: {
      int x = C.sx;
      bool eq = (arg & 2) != 0, found = false;
      uint8_t want = clr & cmMask();
      switch (cm) {
        case 0:  x = cmSrchT<0>(x, C.sy, C.dix, want, eq, &found); break;
        case 1:  x = cmSrchT<1>(x, C.sy, C.dix, want, eq, &found); break;
        case 2:  x = cmSrchT<2>(x, C.sy, C.dix, want, eq, &found); break;
        default: x = cmSrchT<3>(x, C.sy, C.dix, want, eq, &found); break;
      }
      if (found) S.status[2] |= 0x10; else S.status[2] &= ~0x10;
      S.status[8] = x & 0xFF;
      S.status[9] = 0xFE | ((x >> 8) & 1);
      if (kCmCreditPerLine) cmdBusy(x > C.sx ? x - C.sx + 1 : C.sx - x + 1, 1);
      return;
    }
    case 0x7:
      cmdLine(clr, C.lop, arg);
      if (kCmCreditPerLine) cmdBusy((C.nx & 1023) + 1, 1);
      else cmdFinish();
      return;
    case 0x8:
      if (kCmCreditPerLine) { C.bclr = clr; C.bnx = nx; cmdBusy(cmMin(nx, cmAvailP(C.dx, C.dix)), ny); return; }
      { int y0 = C.dy; cmdLmmv(clr, nx, ny); cmdMarkRows(y0, ny, C.diy); }
      cmdFinish();
      return;
    case 0x9:
      if (kCmCreditPerLine) {
        C.bnx = nx;
        cmdBusy(cmMin(nx, cmMin(cmAvailP(C.sx, C.dix), cmAvailP(C.dx, C.dix))), ny);
        return;
      }
      { int y0 = C.dy; cmdLmmm(nx, ny); cmdMarkRows(y0, ny, C.diy); }
      cmdFinish();
      return;
    case 0xA:
      C.active = true;
      C.x = C.sxc = C.sx; C.y = C.sy; C.i = 0; C.nx = nx; C.rows = ny;
      cmStepX = C.dix; cmXferR = kCmLmcm[cm];
      S.status[7] = pget(C.x, C.y);
      return;
    case 0xB:
      C.active = true;
      C.x = C.sxc = C.dx; C.y = C.dy; C.i = 0; C.nx = nx; C.rows = ny;
      cmStepX = C.dix; cmXferW = kCmLmmc[cm];
      cmXferW(clr);
      return;
    case 0xC:
      if (kCmCreditPerLine) { C.bclr = clr; C.bnx = nx; cmdBusy(cmMin(nx >> cmS, cmAvailB(C.dx, C.dix)), ny); return; }
      { int y0 = C.dy; cmdHmmv(clr, nx, ny); cmdMarkRows(y0, ny, C.diy); }
      cmdFinish();
      return;
    case 0xD:
      if (kCmCreditPerLine) {
        C.bnx = nx;
        cmdBusy(cmMin(nx >> cmS, cmMin(cmAvailB(C.sx, C.dix), cmAvailB(C.dx, C.dix))), ny);
        return;
      }
      { int y0 = C.dy; cmdHmmm(nx, ny); cmdMarkRows(y0, ny, C.diy); }
      cmdFinish();
      return;
    case 0xE:
      if (kCmCreditPerLine) { cmdBusy(cmAvailB(C.dx, C.dix), ny); return; }
      { int y0 = C.dy; cmdYmmm(ny); cmdMarkRows(y0, ny, C.diy); }
      cmdFinish();
      return;
    case 0xF: {
      int ppb = cmPixPerByte(), n = nx / ppb; if (n <= 0) n = 1;
      C.active = true;
      C.x = C.sxc = C.dx; C.y = C.dy; C.i = 0; C.nx = n; C.rows = ny;
      cmStepX = C.dix * ppb; cmXferW = kCmHmmc[cm];
      cmXferW(clr);
      return;
    }
    default:
      return;
  }
}

static void cmdWriteData(uint8_t v) {
  if (!C.active) return;
#if MSX2_PROFILE
  if (C.op == 0xB || C.op == 0xF) P.cmdData++;
#endif
  if (C.op == 0xB || C.op == 0xF) cmXferW(v);
}

static uint8_t cmdReadData() {
  uint8_t v = S.status[7];
  if (C.active && C.op == 0xA) {
#if MSX2_PROFILE
    P.cmdData++;
#endif
    cmXferR();
  }
  return v;
}

#ifndef ARDUINO
void (*vdpRegHook)(int r, uint8_t v);
#endif
static const uint32_t kPicRegs = 0x0E043DFFu;
static void writeReg(int r, uint8_t v) {
  if (r >= 47) return;
  if (is9938 && r >= 25 && r <= 27) return;
#ifndef ARDUINO
  if (vdpRegHook) vdpRegHook(r, v);
#endif
  if (r < 32 && ((kPicRegs >> r) & 1) && S.reg[r] != v) cfgDirty = true;
  S.reg[r] = v;
  if (r < 2) modeFlags();
  switch (r) {
    case 0: if (!(v & 0x10)) S.status[1] &= ~0x01; break;
    case 14: S.vramAddr = ((uint32_t)(v & 7) << 14) | (S.vramAddr & 0x3FFF); break;
    case 16: S.palLatchFull = false; break;
    case 34: case 35: if (C.active || C.blk) C.regW |= 1; break;
    case 38: case 39: if (C.active || C.blk) C.regW |= 2; break;
#if MSX2_PROFILE
    case 44:
      if (C.active) {
        uint32_t t0 = msx2ProfClock();
        cmdWriteData(v);
        P.cmdCycles[C.op] += msx2ProfClock() - t0;
      }
      break;
    case 46: {
      uint32_t t0 = msx2ProfClock();
      cmdStart(v);
      uint32_t d = msx2ProfClock() - t0;
      P.cmdCycles[v >> 4] += d;
      P.cmdCount[v >> 4]++;
      evUpdate();
      if (d > P.cmdMax) {
        P.cmdMax = d;
        P.cmdMaxCmd = v;
        P.cmdMaxNx = (uint16_t)(S.reg[40] | ((S.reg[41] & 1) << 8));
        P.cmdMaxNy = (uint16_t)(S.reg[42] | ((S.reg[43] & 3) << 8));
      }
      break;
    }
#else
    case 44: cmdWriteData(v); break;
    case 46: cmdStart(v); evUpdate(); break;
#endif
    default: break;
  }
}

static VDP_NOINLINE void incAddrWrap() {
  uint32_t hi = S.vramAddr & 0x1C000;
  if (mdV9938) {
    S.reg[14] = (S.reg[14] + 1) & 7;
    hi = (uint32_t)S.reg[14] << 14;
  }
  S.vramAddr = hi;
}
static inline void incAddr() {
  uint32_t a = S.vramAddr + 1;
  if (MSX2_LIKELY((a & 0x3FFF) != 0)) S.vramAddr = a; else incAddrWrap();
}
static inline uint32_t cpuVramAddr() { return (H.pl & 1) ? planar(S.vramAddr) : S.vramAddr; }
static VDP_NOINLINE void VDP_HOT vramPutPl(uint32_t a, uint8_t v) {
  if (H.pl & 1) a = planar(a);
  vram[a] = v;
  shPoke(a, v);
}

static VDP_INLINE void vramWrite(uint8_t v) {
#if MSX2_PROFILE
  P.vramWrites++;
#endif
  vdpSync();
  const uint32_t a = S.vramAddr;
  if (MSX2_LIKELY(!H.pl)) { H.vr[a] = v; shPokeA(a, v); }
  else vramPutPl(a, v);
  S.readAhead = v;
  S.latchFull = false;
  incAddr();
}
static VDP_INLINE uint8_t vramRead() {
#if MSX2_PROFILE
  P.vramReads++;
#endif
  vdpSync();
  uint8_t v = S.readAhead;
  S.readAhead = vram[cpuVramAddr()];
  S.latchFull = false;
  incAddr();
  return v;
}

static uint8_t VDP_HOT statusRead() {
  vdpSync();
  S.latchFull = false;
  switch (S.reg[15] & 15) {
    case 0: {
      uint8_t v = S.status[0];
      S.status[0] &= 0x1F;
      return v;
    }
    case 1: {
      uint8_t v = (S.status[1] & 0x01) | (is9938 ? 0x00 : 0x04);
      S.status[1] &= ~0x01;
      if (!(S.reg[0] & 0x10) && fhMatch) v |= 0x01;
      return v;
    }
    case 2: {
      uint8_t v = 0x0C | (S.status[2] & 0x10);
      if (C.active) v |= 0x81;
      else if (C.blk) v |= 0x01;
      if (vrFlag) v |= 0x40;
      if (msx2_cpu.icount <= lcHr) v |= 0x20;
      return v;
    }
    case 3: case 5: return 0;
    case 4: return 0xFE;
    case 6: return 0xFC;
#if MSX2_PROFILE
    case 7:
      if (C.active) {
        uint32_t t0 = msx2ProfClock();
        uint8_t v = cmdReadData();
        P.cmdCycles[C.op] += msx2ProfClock() - t0;
        return v;
      }
      return cmdReadData();
#else
    case 7: return cmdReadData();
#endif
    case 8: return S.status[8];
    case 9: return S.status[9] | 0xFE;
    default: return 0xFF;
  }
}

uint8_t vdpReadPort(int port) {
  switch (port & 3) {
    case 0:  return vramRead();
    case 1:  return statusRead();
    default: vdpSync(); return 0xFF;
  }
}

static VDP_INLINE void regWrite(int r, uint8_t v) {
#ifndef ARDUINO
  if (vdpRegHook) { writeReg(r, v); return; }
#endif
  if ((unsigned)(r - 32) < 12u && !(C.active | C.blk)) S.reg[r] = v;
  else writeReg(r, v);
}
static VDP_INLINE void ctrlWrite(uint8_t v) {
  if (!S.latchFull) {
    S.latch = v;
    S.latchFull = true;
    return;
  }
  S.latchFull = false;
  if (v & 0x80) {
    vdpSync();
    regWrite(v & 0x3F, S.latch);
  } else {
    S.vramAddr = ((uint32_t)(S.reg[14] & 7) << 14) | ((uint32_t)(v & 0x3F) << 8) | S.latch;
    if (!(v & 0x40)) {
      S.readAhead = vram[cpuVramAddr()];
      incAddr();
    }
  }
}

static VDP_INLINE void indirectWrite(uint8_t v) {
  vdpSync();
  const int r = S.reg[17] & 0x3F;
  if (MSX2_LIKELY(r != 17)) regWrite(r, v);
  if (!(S.reg[17] & 0x80)) S.reg[17] = (uint8_t)((S.reg[17] & 0xC0) | ((r + 1) & 0x3F));
}

void vdpWritePort(int port, uint8_t v) {
  switch (port & 3) {
    case 0: vramWrite(v); return;
    case 1: ctrlWrite(v); return;
    case 2: {
      if (!S.palLatchFull) {
        S.palLatch = v;
        S.palLatchFull = true;
        return;
      }
      S.palLatchFull = false;
      vdpSync();
      int i = S.reg[16] & 15;
      S.palette[i] = (uint16_t)(((S.palLatch & 0x70) << 4) | ((v & 7) << 4) | (S.palLatch & 7));
      updatePalNat(i);
      S.reg[16] = (i + 1) & 15;
      return;
    }
    case 3: indirectWrite(v); return;
  }
}

#if MSX2_PROFILE
struct ProfVio { uint32_t t0 = msx2ProfClock(); ~ProfVio() { P.vioCycles += msx2ProfClock() - t0; } };
#define PROF_VIO() ProfVio profVio_
#else
#define PROF_VIO() ((void)0)
#endif
static VDP_INLINE void irqDrop() { if (MSX2_UNLIKELY(msx2_cpu.irq) && !vdpIrq()) msx2_cpu.irq = 0; }
extern "C" {
void VDP_HOT OutZ80(uint16_t port, uint8_t v) {
  const uint32_t p = (uint8_t)port;
  if (MSX2_LIKELY(p == 0x98)) { PROF_VIO(); vramWrite(v); return; }
  if (p == 0x99) { PROF_VIO(); ctrlWrite(v); irqDrop(); return; }
  if (p == 0x9B) { PROF_VIO(); indirectWrite(v); irqDrop(); return; }
  if (p == 0x9A) { PROF_VIO(); vdpWritePort(2, v); return; }
  msx2Out((uint8_t)p, v);
}
uint8_t VDP_HOT InZ80(uint16_t port) {
  const uint32_t p = (uint8_t)port;
  if (p == 0x99) { PROF_VIO(); const uint8_t v = statusRead(); irqDrop(); return v; }
  if (p == 0x98) { PROF_VIO(); return vramRead(); }
  if ((p & 0xFE) == 0x9A) { PROF_VIO(); vdpSync(); return 0xFF; }
  return msx2In((uint8_t)p);
}
}

alignas(4) static MSX2_DRAM uint8_t lbOut[MSX2_SCREEN_W];
static inline u32a *yjkBuf() { return (u32a *)lb; }
struct LineTabs {
  uint32_t nib[16][2];
  uint32_t plW[16];
  uint32_t pair[4];
  uint32_t quad[16];
};
static MSX2_DRAM LineTabs LT = {
  { { 0x00000000, 0x00000000 }, { 0x00000000, 0x0000FFFF }, { 0x00000000, 0xFFFF0000 }, { 0x00000000, 0xFFFFFFFF },
    { 0x0000FFFF, 0x00000000 }, { 0x0000FFFF, 0x0000FFFF }, { 0x0000FFFF, 0xFFFF0000 }, { 0x0000FFFF, 0xFFFFFFFF },
    { 0xFFFF0000, 0x00000000 }, { 0xFFFF0000, 0x0000FFFF }, { 0xFFFF0000, 0xFFFF0000 }, { 0xFFFF0000, 0xFFFFFFFF },
    { 0xFFFFFFFF, 0x00000000 }, { 0xFFFFFFFF, 0x0000FFFF }, { 0xFFFFFFFF, 0xFFFF0000 }, { 0xFFFFFFFF, 0xFFFFFFFF } },
  { 0 },
  { 0x00000000, 0x0000FFFF, 0xFFFF0000, 0xFFFFFFFF },
  { 0x00000000, 0x0000FF00, 0x000000FF, 0x0000FFFF, 0xFF000000, 0xFF00FF00, 0xFF0000FF, 0xFF00FFFF,
    0x00FF0000, 0x00FFFF00, 0x00FF00FF, 0x00FFFFFF, 0xFFFF0000, 0xFFFFFF00, 0xFFFF00FF, 0xFFFFFFFF }
};
static MSX2_DRAM uint32_t plKey[4];
static uint32_t plGen = 1;
alignas(4) static MSX2_DRAM uint32_t bmT[256];
static uint8_t  bmPl[16];
alignas(4) static MSX2_DRAM uint16_t g6T[256];
static uint32_t g6Gen;
alignas(4) static MSX2_DRAM uint16_t g7T[256];
static int g7Sync = -1;
static MSX2_DRAM uint32_t sprW[16];

static inline void plUpdate() {
  uint32_t k[4];
  for (int i = 0; i < 4; i++)
    k[i] = palNat[4 * i] | ((uint32_t)palNat[4 * i + 1] << 8) | ((uint32_t)palNat[4 * i + 2] << 16) |
           ((uint32_t)palNat[4 * i + 3] << 24);
  if (!(S.reg[8] & 0x20)) k[0] = (k[0] & 0xFFFFFF00u) | palNat[S.reg[7] & 15];
  if (MSX2_LIKELY(k[0] == plKey[0] && k[1] == plKey[1] && k[2] == plKey[2] && k[3] == plKey[3])) return;
  for (int i = 0; i < 4; i++) plKey[i] = k[i];
  const uint8_t *pl = (const uint8_t *)plKey;
  for (int i = 0; i < 16; i++) LT.plW[i] = pl[i] * 0x01010101u;
  plGen++;
}

enum { K_OFF, K_OTHER, K_BITMAP, K_PATTERN };
static struct LineCfg {
  uint8_t  kind, m;
  uint8_t  bd;
  uint8_t  spr;
  uint8_t  odd;
  uint8_t  edge;
  uint8_t  msk;
  int8_t   dx;
  uint32_t bd4;
  uint8_t  spf;
  int      ox;
  int      xl, xr;
  int      sft;
  const uint8_t *pa, *pb;
  const uint8_t *nm, *pt, *ct;
  uint32_t ptm, ctm;
  int      col;
  uint8_t  pmode;
} L;

enum { SF_MODE2 = 1, SF_BIG = 2, SF_MAG = 4, SF_TP = 8 };

static MSX2_DRAM uint32_t pk[44];
static MSX2_DRAM uint32_t sprOcc[11], sprGrp[11];

static uint8_t borderColor(int m) {
  if (m == MODE_G7) return g7Nat[S.reg[7]];
  if (m == MODE_G5) return palNat[S.reg[7] & 3];
  return palNat[S.reg[7] & 15];
}

static void bmBuild(uint32_t g5) {
  const uint8_t *pl = (const uint8_t *)plKey;
  uint32_t hi[16], lo[16];
  for (int i = 0; i < 16; i++) {
    if (!g5) { hi[i] = LT.plW[i] & 0xFFFF0000u; lo[i] = LT.plW[i] & 0x0000FFFFu; }
    else { uint32_t a = pl[i >> 2], b = pl[i & 3]; hi[i] = (a << 16) | (b << 24); lo[i] = a | (b << 8); }
  }
  int n = 16;
  if (!g5 && bmMode == 0) { n = 0; for (int i = 0; i < 16; i++) n += bmPl[i] != pl[i]; }
  if (n > 6) {
    uint32_t *t = bmT;
    for (int h = 0; h < 16; h++, t += 16) {
      const uint32_t H = hi[h];
      for (int l = 0; l < 16; l++) t[l] = H | lo[l];
    }
  } else {
    for (int i = 0; i < 16; i++) {
      if (bmPl[i] == pl[i]) continue;
      uint32_t *t = bmT + i * 16;
      const uint32_t H = hi[i], W = lo[i];
      for (int l = 0; l < 16; l++) t[l] = H | lo[l];
      t = bmT + i;
      for (int h = 0; h < 16; h++, t += 16) *t = hi[h] | W;
    }
  }
  for (int i = 0; i < 16; i++) bmPl[i] = pl[i];
  bmGen = plGen; bmMode = g5;
}

static VDP_NOINLINE void lineSetup() {
  cfgDirty = false;
  const int m = curMode();
  L.m = (uint8_t)m;
  L.bd = borderColor(m);
  L.bd4 = L.bd * 0x01010101u;
  L.dx = 0;
  if (!(S.reg[1] & 0x40)) { L.kind = K_OFF; return; }
  plUpdate();
  const int hs = ((S.reg[26] & 0x3F) << 3) - (S.reg[27] & 7);
  const int dx = adjustOffset(S.reg[18] & 0x0F);
  const int T = hs - dx;
  L.dx = (int8_t)dx;
  L.msk = (S.reg[25] & 0x02) != 0;
  L.xl = dx + (L.msk ? 8 : 0);
  if (L.xl < 0) L.xl = 0;
  L.xr = dx < 0 ? 255 + dx : 255;
  L.edge = L.xl != 0 || L.xr != 255;
  const bool mode2 = m != MODE_G1 && m != MODE_G2 && m != MODE_MC;
  L.spf = (uint8_t)((mode2 ? SF_MODE2 : 0) | (S.reg[1] & 2) | ((S.reg[1] & 1) << 2) | (mode2 ? (S.reg[8] & 0x20) >> 2 : 0));
  L.spr = m != MODE_T1 && m != MODE_T2 && !(S.reg[8] & 0x02);
  if (L.spr) sprSetup(mode2, planarMode(m));

  if (m == MODE_T1 || m == MODE_T2 || m == MODE_G6 || m == MODE_G7) { L.kind = K_OTHER; L.ox = 32; return; }
  const uint32_t g5 = m == MODE_G5;
  if (bmGen != plGen || bmMode != g5) bmBuild(g5);
  if (m == MODE_G4 || g5) {
    const uint32_t page = (uint32_t)(S.reg[2] & 0x60) << 10;
    const bool sp2 = (S.reg[25] & 0x01) != 0;
    L.kind = K_BITMAP;
    L.pa = vram + (sp2 ? (page & ~0x8000u) : page);
    L.pb = vram + (sp2 ? (page | 0x8000u) : page);
    L.sft = (T >> 1) & 255;
    L.odd = T & 1;
    L.ox = dx + L.odd + 32;
    return;
  }
  L.kind = K_PATTERN;
  L.col = (T >> 3) & 31;
  L.sft = (T & 7) >> 1;
  L.odd = T & 1;
  L.ox = dx + (T & 7) + 32;
  L.nm = &vram[(uint32_t)(S.reg[2] & 0x7F) << 10];
  const uint32_t cb = (uint32_t)(S.reg[10] & 7) << 14;
  if (m == MODE_G1 || m == MODE_MC) {
    L.pmode = m == MODE_G1 ? 0 : 3;
    L.pt = &vram[(uint32_t)(S.reg[4] & 0x3F) << 11];
    L.ct = &vram[cb | ((uint32_t)S.reg[3] << 6)];
  } else if (m == MODE_G2 || m == MODE_G3) {
    L.pt = &vram[(uint32_t)(S.reg[4] & 0x3C) << 11];
    L.ct = &vram[cb | ((uint32_t)(S.reg[3] & 0x80) << 6)];
    L.ptm = ((uint32_t)(S.reg[4] & 3) << 11) | 0x7FF;
    L.ctm = ((uint32_t)(S.reg[3] & 0x7F) << 6) | 0x3F;
    L.pmode = (L.ctm & 0x7F8) == 0x7F8 ? 1 : 2;
  } else {
    L.pmode = 4;
  }
}

#if defined(__XTENSA__)
static VDP_NOINLINE VDP_HOT void lutRun(u32a *d, const uint8_t *s, int n) {
  const uint32_t *t = bmT;
  uint32_t a, b, c, e;
  asm volatile(
    "loopgtz %[k], 1f\n\t"
    "l8ui %[a], %[s], 0\n\t" "l8ui %[b], %[s], 1\n\t" "l8ui %[c], %[s], 2\n\t" "l8ui %[e], %[s], 3\n\t"
    "addx4 %[a], %[a], %[t]\n\t" "addx4 %[b], %[b], %[t]\n\t" "addx4 %[c], %[c], %[t]\n\t" "addx4 %[e], %[e], %[t]\n\t"
    "l32i %[a], %[a], 0\n\t" "l32i %[b], %[b], 0\n\t" "l32i %[c], %[c], 0\n\t" "l32i %[e], %[e], 0\n\t"
    "s32i %[a], %[d], 0\n\t" "s32i %[b], %[d], 4\n\t" "s32i %[c], %[d], 8\n\t" "s32i %[e], %[d], 12\n\t"
    "addi %[s], %[s], 4\n\t" "addi %[d], %[d], 16\n"
    "1:"
    : [a] "=&r"(a), [b] "=&r"(b), [c] "=&r"(c), [e] "=&r"(e), [s] "+&r"(s), [d] "+&r"(d)
    : [k] "r"(n >> 2), [t] "r"(t) : "memory");
  for (n &= 3; n > 0; n--) *d++ = t[*s++];
}
static VDP_NOINLINE VDP_HOT uint32_t lutOdd(u32a *d, const uint8_t *s, int n, uint32_t p) {
  const uint32_t *t = bmT;
  uint32_t a, b, c, e;
  asm volatile(
    "ssai 16\n\t"
    "loopgtz %[k], 1f\n\t"
    "l8ui %[a], %[s], 0\n\t" "l8ui %[b], %[s], 1\n\t" "l8ui %[c], %[s], 2\n\t" "l8ui %[e], %[s], 3\n\t"
    "addx4 %[a], %[a], %[t]\n\t" "addx4 %[b], %[b], %[t]\n\t" "addx4 %[c], %[c], %[t]\n\t" "addx4 %[e], %[e], %[t]\n\t"
    "l32i %[a], %[a], 0\n\t" "l32i %[b], %[b], 0\n\t" "l32i %[c], %[c], 0\n\t" "l32i %[e], %[e], 0\n\t"
    "src %[p], %[p], %[a]\n\t" "s32i %[p], %[d], 0\n\t" "src %[a], %[a], %[b]\n\t" "s32i %[a], %[d], 4\n\t"
    "src %[b], %[b], %[c]\n\t" "s32i %[b], %[d], 8\n\t" "src %[c], %[c], %[e]\n\t" "s32i %[c], %[d], 12\n\t"
    "addi %[s], %[s], 4\n\t" "addi %[d], %[d], 16\n\t" "mov %[p], %[e]\n"
    "1:"
    : [a] "=&r"(a), [b] "=&r"(b), [c] "=&r"(c), [e] "=&r"(e), [s] "+&r"(s), [d] "+&r"(d), [p] "+&r"(p)
    : [k] "r"(n >> 2), [t] "r"(t) : "memory");
  for (n &= 3; n > 0; n--) { const uint32_t w = t[*s++]; *d++ = (p << 16) | (w >> 16); p = w; }
  return p;
}
#else
static void lutRun(u32a *d, const uint8_t *s, int n) { for (int i = 0; i < n; i++) d[i] = bmT[s[i]]; }
static uint32_t lutOdd(u32a *d, const uint8_t *s, int n, uint32_t p) {
  for (int i = 0; i < n; i++) { const uint32_t w = bmT[s[i]]; d[i] = (p << 16) | (w >> 16); p = w; }
  return p;
}
#endif

static VDP_NOINLINE VDP_HOT void lineEdges(u32a *d, const uint8_t *s) {
  const uint32_t bd4 = L.bd4, odd = L.odd;
  auto word = [&](int w) -> uint32_t { return odd ? (bmT[s[w]] << 16) | (bmT[s[w + 1]] >> 16) : bmT[s[w]]; };
  int w = 0, w0 = L.xl >> 1, w1 = (L.xr + 1) >> 1;
  for (; w < w0; w++) d[w] = bd4;
  if (L.xl & 1) { d[w0] = (bd4 << 16) | (word(w0) & 0xFFFFu); w0++; }
  if (odd) lutOdd(d + w0, s + w0 + 1, w1 - w0, bmT[s[w0]]);
  else     lutRun(d + w0, s + w0, w1 - w0);
  if (!(L.xr & 1)) { d[w1] = (word(w1) & 0xFFFF0000u) | (bd4 & 0xFFFFu); w1++; }
  for (w = w1; w < MSX2_SCREEN_W / 4; w++) d[w] = bd4;
}

static inline uint32_t patWord(uint32_t p, uint32_t cc) {
  const uint32_t b = (cc & 15) * 0x11111111u, f = (cc >> 4) * 0x11111111u;
  return b ^ ((b ^ f) & nibW[p]);
}
#if defined(__XTENSA__)
#define PAT_LOOP(CT) \
  uint32_t c, p, f; \
  asm volatile( \
    "loopgtz %[n], 1f\n\t" \
    "l8ui %[c], %[nm], 0\n\t" "addi %[nm], %[nm], 1\n\t" "addx8 %[p], %[c], %[pt]\n\t" CT \
    "l8ui %[p], %[p], 0\n\t" "l8ui %[c], %[c], 0\n\t" \
    "addx4 %[p], %[p], %[t]\n\t" "extui %[f], %[c], 4, 4\n\t" "l32i %[p], %[p], 0\n\t" "extui %[c], %[c], 0, 4\n\t" \
    "xor %[f], %[f], %[c]\n\t" "mull %[f], %[f], %[k]\n\t" "mull %[c], %[c], %[k]\n\t" \
    "and %[p], %[p], %[f]\n\t" "xor %[p], %[p], %[c]\n\t" "s32i %[p], %[o], 0\n\t" "addi %[o], %[o], 4\n" \
    "1:" \
    : [c] "=&r"(c), [p] "=&r"(p), [f] "=&r"(f), [nm] "+&r"(nm), [o] "+&r"(o) \
    : [n] "r"(n), [pt] "r"(pt), [ct] "r"(ct), [t] "r"(nibW), [k] "r"(0x11111111u) : "memory"); \
  return o
static VDP_NOINLINE VDP_HOT uint32_t *patG3(uint32_t *o, const uint8_t *nm, int n, const uint8_t *pt, const uint8_t *ct) {
  PAT_LOOP("addx8 %[c], %[c], %[ct]\n\t");
}
static VDP_NOINLINE VDP_HOT uint32_t *patG1(uint32_t *o, const uint8_t *nm, int n, const uint8_t *pt, const uint8_t *ct) {
  PAT_LOOP("srli %[c], %[c], 3\n\t" "add %[c], %[c], %[ct]\n\t");
}
#undef PAT_LOOP
#else
static uint32_t *patG3(uint32_t *o, const uint8_t *nm, int n, const uint8_t *pt, const uint8_t *ct) {
  for (; n > 0; n--) { const uint32_t c = (uint32_t)*nm++ << 3; *o++ = patWord(pt[c], ct[c]); }
  return o;
}
static uint32_t *patG1(uint32_t *o, const uint8_t *nm, int n, const uint8_t *pt, const uint8_t *ct) {
  for (; n > 0; n--) { const uint32_t c = *nm++; *o++ = patWord(pt[c << 3], ct[c >> 3]); }
  return o;
}
#endif
static VDP_NOINLINE uint32_t *patRest(uint32_t *o, const uint8_t *nm, int n, const uint8_t *pt, const uint8_t *ct) {
  if (L.pmode == 2) {
    const uint32_t cm = L.ctm & 0x7F8;
    for (; n > 0; n--) { const uint32_t c = (uint32_t)*nm++ << 3; *o++ = patWord(pt[c], ct[c & cm]); }
  } else {
    for (; n > 0; n--) { const uint32_t p = pt[(uint32_t)*nm++ << 3]; *o++ = (p >> 4) * 0x1111u | (p & 15) * 0x11110000u; }
  }
  return o;
}
static VDP_NOINLINE VDP_HOT void patLine(int y) {
  uint32_t *o = pk + 4;
  const uint32_t mode = L.pmode;
  if (mode == 4) {
    const uint32_t w = (S.reg[7] & 15) * 0x11111111u;
    for (int i = 0; i < 33; i++) o[i] = w;
    return;
  }
  const uint32_t row = (uint32_t)y >> 3, yy = (uint32_t)y & 7;
  const uint8_t *nm = L.nm + (row << 5), *pt = L.pt, *ct = L.ct;
  uint32_t *(*fn)(uint32_t *, const uint8_t *, int, const uint8_t *, const uint8_t *);
  if (mode == 0) { pt += yy; fn = patG1; }
  else if (mode == 3) { pt += ((row & 3) << 1) | (((uint32_t)y >> 2) & 1); fn = patRest; }
  else {
    const uint32_t off = ((row & 0x18) << 8) | yy;
    pt += off & L.ptm; ct += off & L.ctm;
    fn = mode == 1 ? patG3 : patRest;
  }
  const int c = L.col, n = 32 - c, total = (L.sft | L.odd) ? 33 : 32;
  o = fn(o, nm + c, n, pt, ct);
  if (total > n) fn(o, nm, total - n, pt, ct);
}

static bool sprNoLimit = false;
void vdpSetSpriteNoLimit(bool on) { sprNoLimit = on; }
bool vdpSpriteNoLimit() { return sprNoLimit; }

#if defined(__XTENSA__)
static VDP_INLINE void pkPut(uint32_t *k, uint32_t n, uint32_t c8, const uint32_t *tab) {
  uint32_t a, o, u;
#define PKB(sh, ofs) \
    "extui %[a], %[n], " #sh ", 8\n\t" "beqz %[a], 1f\n\t" "addx4 %[a], %[a], %[t]\n\t" "l32i %[o], %[k], " #ofs "\n\t" \
    "l32i %[a], %[a], 0\n\t" "xor %[u], %[o], %[c]\n\t" "and %[u], %[u], %[a]\n\t" "xor %[o], %[o], %[u]\n\t" "s32i %[o], %[k], " #ofs "\n" "1:\n\t"
  asm volatile(PKB(24, 0) PKB(16, 4) PKB(8, 8) PKB(0, 12)
    : [a] "=&r"(a), [o] "=&r"(o), [u] "=&r"(u) : [k] "r"(k), [n] "r"(n), [c] "r"(c8), [t] "r"(tab) : "memory");
#undef PKB
}
static VDP_INLINE uint32_t mul32(uint32_t a, uint32_t b) { uint32_t r; asm("mull %0, %1, %2" : "=r"(r) : "r"(a), "r"(b)); return r; }
#else
static VDP_INLINE void pkPut(uint32_t *k, uint32_t n, uint32_t c8, const uint32_t *tab) {
  for (int i = 0; i < 4; i++, n <<= 8) { const uint32_t o = k[i]; k[i] = o ^ ((o ^ c8) & tab[n >> 24]); }
}
static VDP_INLINE uint32_t mul32(uint32_t a, uint32_t b) { return a * b; }
#endif

struct SprGroup { uint32_t st, w, d0, d1; };
static VDP_NOINLINE VDP_HOT void sprCC(SprGroup *g, uint32_t w, uint32_t p0, uint32_t p1, uint32_t c8) {
  uint32_t *const occ = sprOcc + w, *const grp = sprGrp + w, *k = pk + w * 4;
  if (g->st != 3) {
    for (int i = 0; i < 11; i++) sprGrp[i] = 0;
    if (g->st == 2) { sprGrp[g->w] = g->d0; sprGrp[g->w + 1] = g->d1; }
    g->st = 3;
  }
  const uint32_t o0 = occ[0], o1 = occ[1], n0 = p0 & ~o0, n1 = p1 & ~o1;
  uint32_t r0 = p0 & grp[0], r1 = p1 & grp[1];
  occ[0] = o0 | p0; occ[1] = o1 | p1;
  grp[0] |= n0; grp[1] |= n1;
  if (n0) pkPut(k, n0, c8, nibW);
  if (n1) pkPut(k + 4, n1, c8, nibW);
  for (int i = 0; r0; r0 <<= 8, i++) k[i] |= c8 & nibW[r0 >> 24];
  for (int i = 4; r1; r1 <<= 8, i++) k[i] |= c8 & nibW[r1 >> 24];
}

static VDP_NOINLINE VDP_HOT void sprLine(uint32_t ms, uint32_t y1) {
  { uint32_t *const o = sprOcc; for (int i = 0; i < 11; i++) o[i] = 0; }
  const uint32_t fl = L.spf;
  const uint8_t *const sat = shA + ((fl & SF_MODE2) ? 0x200 : 0);
  int left = sprNoLimit ? 32 : ((fl & SF_MODE2) ? 8 : 4);
  uint32_t coll = 0;
  SprGroup g;
  g.st = 0;
#if MSX2_PROFILE
  P.sprLines++;
#endif
  do {
    const uint32_t i = sprClz(ms);
    ms ^= 0x80000000u >> i;
    if (--left < 0) {
      if (!(S.status[0] & 0x40)) S.status[0] = (uint8_t)((S.status[0] & 0xA0) | 0x40 | i);
      break;
    }
#if MSX2_PROFILE
    P.sprVis++;
#endif
    const uint8_t *const e = sat + i * 4;
    uint32_t row = (y1 - e[0]) & 0xFF, x = e[1], m;
    if (fl & SF_MAG) row >>= 1;
    const uint32_t cc = (fl & SF_MODE2) ? shA[i * 16 + row] : (e[3] & 0x8Fu);
    if (cc & 0x40) { if (!g.st) continue; }
    else g.st = 1;
    const uint8_t *q = shP + row;
    if (fl & SF_BIG) {
      q += (e[2] & 0xFCu) * 8;
      m = (fl & SF_MAG) ? ((uint32_t)sprDbl[q[0]] << 16) | sprDbl[q[16]] : ((uint32_t)q[0] << 24) | ((uint32_t)q[16] << 16);
    } else {
      q += e[2] * 8u;
      m = (fl & SF_MAG) ? (uint32_t)sprDbl[q[0]] << 16 : (uint32_t)q[0] << 24;
    }
    if (cc & 0x80) {
      if (x < 32) { m = x ? m << (32 - x) : 0; x = 0; }
      else x -= 32;
    }
    if (MSX2_UNLIKELY(x > 224)) m &= ~(0xFFFFFFFFu >> (256 - x));
    if (!m) continue;
    x += (uint32_t)L.ox;
    const uint32_t w = x >> 5, s = x & 31;
    const uint32_t p0 = m >> s, p1 = (m << 1) << (31 - s);
    const uint32_t col = cc & 15, c8 = mul32(col, 0x11111111u);
    if (MSX2_UNLIKELY(cc & 0x40)) {
      if (col || (fl & SF_TP)) sprCC(&g, w, p0, p1, c8);
      continue;
    }
    uint32_t *const occ = sprOcc + w;
    const uint32_t o0 = occ[0], o1 = occ[1];
    const uint32_t h0 = p0 & o0, h1 = p1 & o1;
    if (!(cc & 0x20)) coll |= h0 | h1;
    if (MSX2_UNLIKELY(!col) && !(fl & SF_TP)) {
      if (!(fl & SF_MODE2)) { occ[0] = o0 | p0; occ[1] = o1 | p1; }
      continue;
    }
    const uint32_t n0 = p0 ^ h0, n1 = p1 ^ h1;
    occ[0] = o0 | p0; occ[1] = o1 | p1;
    g.st = 2; g.w = w; g.d0 = n0; g.d1 = n1;
    uint32_t *const k = pk + w * 4;
    const uint32_t *const tab = nibW;
    if (n0) pkPut(k, n0, c8, tab);
    if (n1) pkPut(k + 4, n1, c8, tab);
  } while (ms);
  if (coll) S.status[0] |= 0x20;
}

static VDP_NOINLINE void bgText1(u32a *d, int y, uint32_t bd4) {
  const LineTabs *T = &LT;
  uint32_t name = (uint32_t)(S.reg[2] & 0x7F) << 10;
  const uint8_t *pt = &vram[((uint32_t)(S.reg[4] & 0x3F) << 11) | (y & 7)];
  uint32_t B = T->plW[S.reg[7] & 15], X = T->plW[S.reg[7] >> 4] ^ B;
  int n = (y >> 3) * 40;
  d[0] = d[1] = d[2] = d[3] = bd4;
  d += 4;
  for (int c = 0; c < 40; c++, d += 3) {
    uint32_t p = pt[(uint32_t)vram[name | ((n + c) & 0x3FF)] << 3];
    d[0] = B ^ (X & T->pair[p >> 6]);
    d[1] = B ^ (X & T->pair[(p >> 4) & 3]);
    d[2] = B ^ (X & T->pair[(p >> 2) & 3]);
  }
  d[0] = d[1] = d[2] = d[3] = bd4;
}

static VDP_NOINLINE void bgText2(u32a *d, int y, uint32_t bd4) {
  const LineTabs *T = &LT;
  uint32_t name = (uint32_t)(S.reg[2] & 0x7C) << 10;
  const uint8_t *pt = &vram[((uint32_t)(S.reg[4] & 0x3F) << 11) | (y & 7)];
  uint32_t blk  = ((uint32_t)(S.reg[10] & 7) << 14) | ((uint32_t)(S.reg[3] & 0xF8) << 6);
  uint32_t B0 = T->plW[S.reg[7] & 15], X0 = T->plW[S.reg[7] >> 4] ^ B0;
  uint32_t B1 = T->plW[S.reg[12] & 15], X1 = T->plW[S.reg[12] >> 4] ^ B1;
  bool blink = S.blinkOn;
  int n = (y >> 3) * 80;
  d[0] = d[1] = d[2] = d[3] = bd4;
  d += 4;
  for (int c = 0; c < 40; c++, n += 2, d += 3) {
    uint32_t pa = pt[(uint32_t)vram[name | (n & 0xFFF)] << 3];
    uint32_t pb = pt[(uint32_t)vram[name | ((n + 1) & 0xFFF)] << 3];
    uint32_t Ba = B0, Xa = X0, Bb = B0, Xb = X0;
    if (blink) {
      uint32_t at = vram[blk | ((n >> 3) & 0x1FF)] << (n & 7);
      if (at & 0x80) { Ba = B1; Xa = X1; }
      if (at & 0x40) { Bb = B1; Xb = X1; }
    }
    d[0] = Ba ^ (Xa & T->quad[pa >> 4]);
    d[1] = ((Ba ^ (Xa & T->quad[pa & 0x0C])) & 0xFFFF0000u) | ((Bb ^ (Xb & T->quad[pb >> 6])) & 0x0000FFFFu);
    d[2] = Bb ^ (Xb & T->quad[(pb >> 2) & 15]);
  }
  d[0] = d[1] = d[2] = d[3] = bd4;
}

struct BmSrc { const uint8_t *e, *o; };
struct BmT16 {
  enum { kStep = 1 };
  const uint16_t *t;
  inline uint32_t operator()(const uint8_t *e, const uint8_t *o, int i) const { return t[o[i]] | ((uint32_t)t[e[i]] << 16); }
};
struct BmWord {
  enum { kStep = 4 };
  inline uint32_t operator()(const uint8_t *e, const uint8_t *, int i) const { return ((const u32a *)e)[i]; }
};
template <class G>
static VDP_NOINLINE u32a *bmRun(u32a *d, const G g, const uint8_t *e, const uint8_t *o, int n) {
  for (int i = 0; i < n; i++) d[i] = g(e, o, i);
  return d + n;
}
template <class G>
static VDP_NOINLINE u32a *bmRunOdd(u32a *d, const G g, const uint8_t *e, const uint8_t *o, int n, uint32_t &prev) {
  uint32_t p = prev;
  for (int i = 0; i < n; i++) { uint32_t c = g(e, o, i); d[i] = (p << 16) | (c >> 16); p = c; }
  prev = p;
  return d + n;
}
template <class G>
static inline void bmLine(u32a *d, const G g, const BmSrc &A, const BmSrc &B, int k0, bool odd) {
  BmSrc s1 = (k0 & 128) ? B : A, s2 = (k0 & 128) ? A : B;
  int a = k0 & 127;
  if (MSX2_LIKELY(!odd)) {
    d = bmRun(d, g, s1.e + a * G::kStep, s1.o + a * G::kStep, 128 - a);
    bmRun(d, g, s2.e, s2.o, a);
  } else {
    uint32_t p = g(s1.e, s1.o, a);
    d = bmRunOdd(d, g, s1.e + (a + 1) * G::kStep, s1.o + (a + 1) * G::kStep, 127 - a, p);
    bmRunOdd(d, g, s2.e, s2.o, a + 1, p);
  }
}
static void g6Build() {
  const uint8_t *pl = (const uint8_t *)plKey;
  u32a *t = (u32a *)g6T;
  for (int h = 0; h < 16; h++)
    for (int l = 0; l < 16; l += 2) t[(h * 16 + l) >> 1] = pl[h] | ((uint32_t)pl[l] << 8) | ((uint32_t)pl[h] << 16) | ((uint32_t)pl[l + 1] << 24);
  g6Gen = plGen;
}

static MSX2_DRAM uint8_t yjkC[96] = {
  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
  0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 3, 3,
  3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3
};
template <bool Yae>
static VDP_NOINLINE void yjkWords(u32a *w, const uint8_t *e, const uint8_t *o) {
  const uint8_t *pl = (const uint8_t *)plKey, *cv = yjkC + 32;
  uint32_t sync = syncBits;
  for (int g = 0; g < 64; g++, w += 2) {
    uint32_t q0 = e[2 * g], q1 = o[2 * g], q2 = e[2 * g + 1], q3 = o[2 * g + 1];
    int k = (int)(((q0 & 7) | ((q1 & 7) << 3)) ^ 0x20) - 0x20;
    int j = (int)(((q2 & 7) | ((q3 & 7) << 3)) ^ 0x20) - 0x20;
    const uint8_t *cj = cv + j, *ck = cv + k;
    int c = -2 * j - k;
#define VDP_YJK_PX(b) ((Yae && ((b) & 0x08)) ? (uint32_t)pl[(b) >> 4]                                       \
                       : (sync | ((uint32_t)cv[(5 * (int)((b) >> 3) + c) >> 2] << 4) |                      \
                          ((uint32_t)ck[(b) >> 3] << 2) | cj[(b) >> 3]))
    uint32_t p0 = VDP_YJK_PX(q0), p1 = VDP_YJK_PX(q1), p2 = VDP_YJK_PX(q2), p3 = VDP_YJK_PX(q3);
#undef VDP_YJK_PX
    w[0] = (p1 | (p1 << 8)) | ((p0 | (p0 << 8)) << 16);
    w[1] = (p3 | (p3 << 8)) | ((p2 | (p2 << 8)) << 16);
  }
}
static inline void yjkPage(u32a *w, const uint8_t *e, const uint8_t *o, bool yae) {
  if (yae) yjkWords<true>(w, e, o); else yjkWords<false>(w, e, o);
}

static VDP_NOINLINE void bgPlanar(int m, u32a *d, int y) {
  const uint32_t page = (uint32_t)(S.reg[2] & 0x20) << 11;
  const int hs = ((S.reg[26] & 0x3F) << 3) - (S.reg[27] & 7);
  const bool sp2 = (S.reg[25] & 0x01) != 0;
  const uint32_t pa = sp2 ? (page & ~0x10000u) : page, pb = sp2 ? (page | 0x10000u) : page;
  const int hsm = hs & (sp2 ? 511 : 255);
  const int k0 = hsm >> 1;
  const bool odd = (hsm & 1) != 0;
  BmSrc A, B;
  const uint32_t p = ((pa + ((uint32_t)y << 8)) >> 1) & 0xFFFF, q = ((pb + ((uint32_t)y << 8)) >> 1) & 0xFFFF;
  A.e = &vram[p]; A.o = &vram[0x10000 + p];
  B.e = &vram[q]; B.o = &vram[0x10000 + q];
  if (m == MODE_G6) {
    if (g6Gen != plGen) g6Build();
    BmT16 g; g.t = g6T;
    bmLine(d, g, A, B, k0, odd);
    return;
  }
  uint8_t r25 = S.reg[25];
  if (!(r25 & 0x08)) {
    if (g7Sync != (int)syncBits) {
      for (int i = 0; i < 256; i++) g7T[i] = (uint16_t)(g7Nat[i] * 0x0101u);
      g7Sync = syncBits;
    }
    uint8_t z = (S.reg[8] & 0x20) ? g7Nat[0] : g7Nat[S.reg[7]];
    g7T[0] = (uint16_t)(z * 0x0101u);
    BmT16 g; g.t = g7T;
    bmLine(d, g, A, B, k0, odd);
  } else {
    bool yae = (r25 & 0x10) != 0;
    if (hsm == 0) { yjkPage(d, A.e, A.o, yae); return; }
    u32a *w = yjkBuf();
    yjkPage(w, A.e, A.o, yae);
    BmSrc WA, WB;
    WA.e = WA.o = (const uint8_t *)w;
    WB = WA;
    if (sp2) { yjkPage(w + 128, B.e, B.o, yae); WB.e = WB.o = (const uint8_t *)(w + 128); }
    BmWord g;
    bmLine(d, g, WA, WB, k0, odd);
  }
}

static void sprBuildW(uint32_t cls) {
  const uint8_t *pl = (const uint8_t *)plKey;
  for (int c = 0; c < 16; c++) sprW[c] = (cls == 2 ? g7SprNat[c] : pl[c]) * 0x0101u;
  sprWGen = plGen; sprWMode = cls | ((uint32_t)syncBits << 8);
}
static VDP_NOINLINE void sprOver(u32a *d, uint32_t cls) {
  if (sprWGen != plGen || sprWMode != (cls | ((uint32_t)syncBits << 8))) sprBuildW(cls);
  for (int w = 1; w < 9; w++, d += 16) {
    uint32_t n = sprOcc[w];
    while (n) {
      const uint32_t z = sprClz(n) & ~3u, q = (n << z) >> 28;
      const uint8_t *b = (const uint8_t *)(pk + w * 4) + (z >> 1);
      u32a *o = d + (z >> 1);
      const uint32_t m0 = LT.nib[q][0], m1 = LT.nib[q][1];
      o[0] = (o[0] & ~m0) | (((sprW[b[0] >> 4] << 16) | sprW[b[0] & 15]) & m0);
      o[1] = (o[1] & ~m1) | (((sprW[b[1] >> 4] << 16) | sprW[b[1] & 15]) & m1);
      n &= ~(0xF0000000u >> z);
    }
  }
}

static void shiftOut(u32a *o, const u32a *d, int dx, uint32_t bd4) {
  const int W = MSX2_SCREEN_W / 4, q = (dx < 0 ? -dx : dx) >> 1;
  int w = 0;
  if (dx > 0) {
    for (; w < q; w++) o[w] = bd4;
    if (dx & 1) {
      uint32_t p = bd4;
      for (; w < W; w++) { const uint32_t c = d[w - q]; o[w] = (p << 16) | (c >> 16); p = c; }
    } else {
      for (; w < W; w++) o[w] = d[w - q];
    }
  } else {
    if (dx & 1) {
      uint32_t p = d[q];
      for (; w + q + 1 < W; w++) { const uint32_t c = d[w + q + 1]; o[w] = (p << 16) | (c >> 16); p = c; }
      o[w++] = (p << 16) | (bd4 >> 16);
    } else {
      for (; w + q < W; w++) o[w] = d[w + q];
    }
    for (; w < W; w++) o[w] = bd4;
  }
}

static void fillRow(int row, uint8_t c) {
  if (row >= 0 && row < MSX2_SCREEN_H) memset(outRows[row], c, MSX2_SCREEN_W);
}

static VDP_NOINLINE void renderOther(int y, u32a *out, uint32_t ms) {
  if (L.kind == K_OFF) { if (out) memset(out, L.bd, MSX2_SCREEN_W); return; }
  const int m = L.m;
  const uint32_t bd4 = L.bd4;
  bool ov = false;
  if (ms) {
    sprLine(ms, (uint32_t)(y - 1));
    for (int w = 1; w < 9; w++) if (sprOcc[w]) ov = true;
  }
  if (!out) return;
  u32a *d = (ov || L.msk || L.dx) ? (u32a *)lbOut : out;
  if (m == MODE_T1) bgText1(d, y, bd4);
  else if (m == MODE_T2) bgText2(d, y, bd4);
  else bgPlanar(m, d, y);
  if (ov) sprOver(d, m == MODE_G7 ? 2 : 0);
  if (L.msk) d[0] = d[1] = d[2] = d[3] = bd4;
  if (L.dx) shiftOut(out, d, L.dx, bd4);
  else if (d != out) memcpy(out, d, MSX2_SCREEN_W);
}

static VDP_NOINLINE VDP_HOT void renderLine(int line, int row) {
  if (MSX2_UNLIKELY(cfgDirty)) lineSetup();
  const int y = (line + S.reg[23]) & 0xFF;
  u32a *const out = (unsigned)row < MSX2_SCREEN_H ? (u32a *)outRows[row] : 0;
  const uint32_t kind = L.kind;
#if MSX2_PROFILE
  const uint32_t t0 = msx2ProfClock();
  if (kind != K_OFF) {
    P.lines++;
    P.modeLines[L.m & 31]++;
    if (S.reg[26] | S.reg[27]) P.hsLines++;
    if (S.reg[18]) P.adjLines++;
  }
#endif
  uint32_t ms = 0;
  if (L.spr && kind != K_OFF) {
    if (MSX2_UNLIKELY(sprYDirty)) sprYUpdate();
    ms = sprLn[(uint8_t)(y - 1)] & sprVal;
  }
  if (MSX2_UNLIKELY(kind < K_BITMAP)) { renderOther(y, out, ms); return; }
  const uint8_t *s = (const uint8_t *)(pk + 4);
  if (kind == K_BITMAP) {
    const uint32_t a = L.sft & 127;
    const uint8_t *s1 = ((L.sft & 128) ? L.pb : L.pa) + (y << 7), *s2 = ((L.sft & 128) ? L.pa : L.pb) + (y << 7);
    if (!(ms | L.edge)) {
      if (!out) return;
      if (!L.odd) {
        lutRun(out, s1 + a, 128 - (int)a);
        if (a) lutRun(out + 128 - a, s2, (int)a);
      } else {
        const uint32_t p = lutOdd(out, s1 + a + 1, 127 - (int)a, bmT[s1[a]]);
        lutOdd(out + 127 - a, s2, (int)a + 1, p);
      }
#if MSX2_PROFILE
      P.outCycles += msx2ProfClock() - t0;
#endif
      return;
    }
    uint8_t *d = (uint8_t *)(pk + 4);
    memcpy(d, s1 + a, 128 - a);
    if (a + L.odd) memcpy(d + 128 - a, s2, a + L.odd);
  } else {
    patLine(y);
    s += L.sft;
  }
#if MSX2_PROFILE
  const uint32_t t1 = msx2ProfClock();
  P.outCycles += t1 - t0;
#endif
  if (ms) sprLine(ms, (uint32_t)(y - 1));
#if MSX2_PROFILE
  const uint32_t t2 = msx2ProfClock();
  P.sprCycles += t2 - t1;
#endif
  if (!out) return;
  if (L.edge) lineEdges(out, s);
  else if (!L.odd) lutRun(out, s, 128);
  else lutOdd(out, s + 1, 128, bmT[s[0]]);
#if MSX2_PROFILE
  P.outCycles += msx2ProfClock() - t2;
#endif
}

static void VDP_HOT renderPending() {
  if (C.blk) cmdSyncTo(kRenderCycle);
  int l = pendLine;
  pendLine = -1;
  renderLine(l, pendRow);
}
static void VDP_HOT vdpSyncSlow() {
  int now = lineCycleNow();
  if (pendLine >= 0 && now >= kRenderCycle) renderPending();
  if (C.blk) cmdSyncTo(now);
  evUpdate();
}

void VDP_HOT vdpLine(int line) {
  if (pendLine >= 0) renderPending();
  if (C.blk) cmdSyncTo(MSX2_CYCLES_PER_LINE);
  C.syncCyc = 0;
  int h = vdpDisplayLines();
  if (line == 0) adjY = adjustOffset(S.reg[18] >> 4);
  int top = (MSX2_SCREEN_H - h) / 2 + adjY;

  if (line == 0) {
    vrFlag = false;
    int on = S.reg[13] >> 4, off = S.reg[13] & 15;
    if (on == 0) S.blinkOn = false;
    else if (off == 0) S.blinkOn = true;
    else if (--S.blinkCounter <= 0) {
      S.blinkOn = !S.blinkOn;
      S.blinkCounter = (S.blinkOn ? on : off) * 10;
    }
    if (top > 0) {
      int m = curMode();
      uint8_t bd = borderColor(m);
      for (int r = 0; r < top; r++) fillRow(r, bd);
    }
  }

  if (line < h) {
    pendLine = line;
    pendRow = line + top;
  } else if (line == h) {
    S.status[0] |= 0x80;
    vrFlag = true;
    if (h + top < MSX2_SCREEN_H) {
      uint8_t bd = borderColor(curMode());
      for (int r = h + top; r < MSX2_SCREEN_H; r++) fillRow(r, bd);
    }
  }

  fhMatch = (line - 1 == ((S.reg[19] - S.reg[23]) & 0xFF));
  if (fhMatch && (S.reg[0] & 0x10)) S.status[1] |= 0x01;
  evUpdate();
}
