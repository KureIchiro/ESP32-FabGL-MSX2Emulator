/* z80core_config.h - MSX2: the memory map of msx2.cpp for z80core
   Opcodes and operands come from op_map (8 KB pages, always memory); updateMemoryMap (msx2.cpp) sets cpu.map_changed.
   Data reads / writes use msx2_rd_map / msx2_wr_map; a NULL page (FDC, FM-PAC, cartridge bank switching, ...) and a write
   to FFFFh (the expanded slot register) call RdZ80Slow / WrZ80Slow in msx2.cpp. The I/O sees the cycles left in the
   line (z->icount, vdpLineCycle).
   2026-12-23: an I/O call never touches the cycles, z->nmi, z->halted or R here, and it can only take z->irq back
   (the flags of the VDP were read), so the run loop need not look at them after it; only a change of the memory map
   (slot, mapper and bank registers, by OUT or by a memory write) wants the look (EV). IN r,(C) / OUT (C),r and
   OUTI / OUTD / OTIR / OTDR run in the run loop: everything the VDP gets goes through the I/O space. */
#ifndef Z80CORE_CONFIG_H
#define Z80CORE_CONFIG_H
#include <stdint.h>

extern uint8_t *op_map[];
extern uint8_t *msx2_rd_map[], *msx2_wr_map[];
uint8_t RdZ80Slow(uint16_t addr);
void WrZ80Slow(uint16_t addr, uint8_t value);
uint8_t InZ80(uint16_t port);
void OutZ80(uint16_t port, uint8_t value);

#define Z80CORE_CODE_MAP op_map
#define Z80CORE_CODE_BITS 13
#define Z80CORE_OP(a) (op_map[(a) >> 13][(a) & 0x1FFF])
#define Z80CORE_RD(a) ({ const uint8_t *pr_ = msx2_rd_map[(a) >> 13]; \
  __builtin_expect(pr_ != 0, 1) ? pr_[(a) & 0x1FFF] : RdZ80Slow(a); })
#define Z80CORE_WR(a, v) do { uint8_t *pw_ = msx2_wr_map[(a) >> 13]; \
  if (__builtin_expect(pw_ != 0 && (a) != 0xFFFF, 1)) pw_[(a) & 0x1FFF] = (v); \
  else { Z80CORE_SYNC_OUT_MEM(); WrZ80Slow((a), (v)); if (z->map_changed) Z80CORE_EV(); } } while (0)
#define Z80CORE_IO_LOOP 1
#define Z80CORE_IN(p) ({ Z80CORE_SYNC_OUT_MEM(); InZ80(p); })
#define Z80CORE_OUT(p, v) do { Z80CORE_SYNC_OUT_MEM(); OutZ80((p), (v)); if (z->map_changed) Z80CORE_EV(); } while (0)
#define Z80CORE_M1_WAIT 1

#endif
