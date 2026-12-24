/* z80core_config.h - MSX: the memory map of msx1_core.cpp for z80core
   2026-12-23: the page tables are in z80_t. rd[] (1 KB pages, data reads) = the memory of the page less its address, so
   that [address] is the byte; 0 = msxRead(): no memory, the FDC / FM-PAC registers (7C00h-7FFFh), the SCC (9800h-9FFFh),
   the expanded slot register. wr[] the same for the RAM (slot 3), 0 = msxWrite(): the bank registers of the cartridges
   and all of the above. op[] (8 KB pages) = the memory opcodes and operands come from, 0 = none (FFh).
   msx1_core.cpp forgets code_hi[] itself when a page of op[] changes, and sets map_changed only when it is one of the
   pages the run loop is reading from.
   An I/O call never touches the cycles, z->irq, z->nmi, z->halted or R here (interrupts are taken at the end of each
   line, msx1RunFrame), so the run loop looks only at map_changed after a write to a port. */
#ifndef Z80CORE_CONFIG_H
#define Z80CORE_CONFIG_H
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
uint32_t msxRead(uint32_t a);
void msxWrite(uint32_t a, uint32_t v);
uint32_t msxIn(uint32_t port);
void msxOut(uint32_t port, uint32_t v);
#ifdef __cplusplus
}
#endif

#define Z80CORE_FIELDS \
  intptr_t rd[64], wr[64], op[8];

#define Z80CORE_CODE_BITS 13
#define Z80CORE_CODE_PAGES 8
#define Z80CORE_CODE_BASE(a) ((const uint8_t *)z->op[a])
#define Z80CORE_CODE_FORGET() ((void)0)

#define Z80CORE_OP(a) ({ const intptr_t po_ = z->op[(a) >> 13]; (uint8_t)(po_ ? ((const uint8_t *)po_)[a] : 0xFF); })
#define Z80CORE_RD(a) ({ const intptr_t pr_ = z->rd[(a) >> 10]; \
  (uint8_t)(__builtin_expect(pr_ != 0, 1) ? ((const uint8_t *)pr_)[a] : msxRead(a)); })
#define Z80CORE_WR(a, v) do { const intptr_t pw_ = z->wr[(a) >> 10]; \
  if (__builtin_expect(pw_ != 0, 1)) ((uint8_t *)pw_)[a] = (v); \
  else { msxWrite((a), (v)); if (z->map_changed) Z80CORE_EV(); } } while (0)
#define Z80CORE_IO_LOOP 1
#define Z80CORE_IN(p) ({ Z80CORE_SYNC_OUT_MEM(); (uint8_t)msxIn(p); })
#define Z80CORE_OUT(p, v) do { Z80CORE_SYNC_OUT_MEM(); msxOut((p), (v)); if (z->map_changed) Z80CORE_EV(); } while (0)
#define Z80CORE_M1_WAIT 1

#endif
