/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#ifndef _SGB_GB_OPS_H_
#define _SGB_GB_OPS_H_

#include <cstdint>
#include <cstdlib>

#include "gb_cpu.h"
#include "gb_memory.h"
#include "gb_knob.h"
#include "gb_ppu.h"

namespace SGB {

// Dispatch a single non-CB opcode. Caller has already fetched `op` and
// advanced PC past it. Adds the exact T-cycle count for the instruction
// to state.t_cycles. The CB prefix (0xCB) is handled here too — it pulls
// one more byte from memory and dispatches into the CB table.
void Dispatch(CpuState &s, Memory &mem, uint8_t op);

// CB-prefixed opcodes live in gb_ops_cb.cpp (P1c).
void DispatchCB(CpuState &s, Memory &mem, uint8_t op);

// M-cycle plumbing. Every bus access costs one machine cycle (4 T); the
// world (timer/PPU/APU) advances through that cycle BEFORE the access, so
// reads and writes observe hardware state at their exact position within
// the instruction. TickM alone models an internal (no-bus) machine cycle.
inline void TickM(CpuState &s, Memory &mem)
{
	s.t_cycles += 4;
	MemTick(mem, 4);
}

#ifdef SGB_OPS_HOOKED_BUS
// gb_ops_debug.cpp's opcode copy: the debugger's hook, then the plain access.
uint8_t BusRead(CpuState &s, Memory &mem, uint16_t addr);
void    BusWrite(CpuState &s, Memory &mem, uint16_t addr, uint8_t v);
#else
inline uint8_t BusRead(CpuState &s, Memory &mem, uint16_t addr)
{
	// (each of these has a DMG twin, NAME_D, for the DMG's dot-exact grid)
	static ACID_CONST int rdc_c = AcidKnob("ACID_RDC", 0);
	static ACID_CONST int rdc_d = AcidKnob("ACID_RDC_D", 0);
	const int rdc = mem.cgb_hw ? rdc_c : rdc_d;
	if (rdc && (addr == 0xFF41 || addr == 0xFF44 || (rdc > 1 && addr == 0xFF0F)))
	{
		// CGB samples these at the start of the cycle; STAT's mode bits
		// settle a few T-cycles in (RPS), which is what shows mode 0 just
		// ahead of the pixel pipeline finishing.
		static ACID_CONST int rps = AcidKnob("ACID_RPS", 0);
		static ACID_CONST int rps_ds = AcidKnob("ACID_RPS_DS", rps);
		static ACID_CONST int rps_d = AcidKnob("ACID_RPS_D", rps);
		const int ph = (addr != 0xFF41) ? 0 : !mem.cgb_hw ? rps_d : mem.double_speed ? rps_ds : rps;
		if (ph <= 0)
		{
			const uint8_t v = MemRead(mem, addr);
			TickM(s, mem);
			// Only the display's flags are early; the rest of IF reads as before.
			static ACID_CONST int rdi = AcidKnob("ACID_RDI", 0);
			if (addr == 0xFF0F && rdi)
				return static_cast<uint8_t>((MemRead(mem, addr) & ~0x03) | (v & 0x03));
			return v;
		}
		s.t_cycles += 4;
		MemTick(mem, ph);
		const uint8_t v = MemRead(mem, addr);
		if (ph < 4) MemTick(mem, 4 - ph, false);
		return v;
	}
	// CGB: timer and serial registers are sampled at the cycle start too,
	// which is what keeps them in step with the HALT wake cycle (ACID_HWC).
	static ACID_CONST int tmc_c = AcidKnob("ACID_TMC", 0);
	static ACID_CONST int tmc_d = AcidKnob("ACID_TMC_D", 0);
	const int tmc = mem.cgb_hw ? tmc_c : tmc_d;
	if (tmc &&
	    (((tmc & 1) && addr >= 0xFF04 && addr <= 0xFF07) ||
	     ((tmc & 2) && (addr == 0xFF01 || addr == 0xFF02)) ||
	     ((tmc & 16) && addr >= 0xFF10 && addr <= 0xFF3F) ||
	     ((tmc & 64) && (addr == 0xFF76 || addr == 0xFF77))))
	{
		if (addr >= 0xFF10 && addr <= 0xFF3F) MemApuPre(mem);
		const uint8_t v = MemRead(mem, addr);
		TickM(s, mem);
		return v;
	}
	// CGB: the VRAM / OAM / colour-RAM locks are judged at the cycle start.
	static ACID_CONST int cgbacc = AcidKnob("ACID_CGBACC", 0);
	static ACID_CONST int dmgacc = AcidKnob("ACID_DMGACC", 0);
	if ((mem.cgb_hw ? cgbacc : dmgacc) &&
	    ((addr >= 0x8000 && addr < 0xA000) || (addr >= 0xFE00 && addr < 0xFF00) ||
	     addr == 0xFF69 || addr == 0xFF6B) &&
	    !mem.dma_active && mem.dma_setup == 0)
	{
		mem.acc_early = true;
		const uint8_t v = MemRead(mem, addr);
		mem.acc_early = false;
		TickM(s, mem);
		return v;
	}
	TickM(s, mem);
	return MemRead(mem, addr);
}

inline void BusWrite(CpuState &s, Memory &mem, uint16_t addr, uint8_t v)
{
	if ((addr == 0xFF41 || addr == 0xFF45) && mem.ppu) PpuStatEvWrite(*mem.ppu, mem, addr, v);
	if (addr == 0xFF43 && mem.ppu) PpuScxTmWrite(*mem.ppu, v);
	// PPU/timer register writes land mid-machine-cycle on hardware: the new
	// value takes hold partway through the cycle's 4 dots (mealybug m3_*
	// write races). Everything else keeps the tick-then-access convention
	// the rest of the core is calibrated against.
	const bool disp_reg = (addr >= 0xFF40 && addr <= 0xFF4B) ||
	                      (addr >= 0xFF68 && addr <= 0xFF6B);
	static ACID_CONST int tmcw_c = AcidKnob("ACID_TMC", 0);
	static ACID_CONST int tmcw_d = AcidKnob("ACID_TMC_D", 0);
	const int tmcw = mem.cgb_hw ? tmcw_c : tmcw_d;
	if ((((tmcw & 4) && addr >= 0xFF04 && addr <= 0xFF07) ||
	     ((tmcw & 8) && (addr == 0xFF01 || addr == 0xFF02)) ||
	     ((tmcw & 32) && addr >= 0xFF10 && addr <= 0xFF3F)))
	{
		if (addr >= 0xFF10 && addr <= 0xFF3F) MemApuPre(mem);
		MemWrite(mem, addr, v);
		TickM(s, mem);
		return;
	}
	const bool ppu_reg = disp_reg || addr == 0xFF07 || addr == 0xFF02;
	if (ppu_reg)
	{
		// WX latches late in the write cycle (SameBoy GB_CONFLICT_WX_DMG
		// lands after the comparator has seen the old value one extra dot).
		// CGB hardware uses its own conflict map: palette writes land a dot
		// into the next cycle, even in compatibility mode (daid
		// ppu_scanline_bgp on GBC, on the grid the boot ROM's LCD-on leaves).
		static ACID_CONST int wph = AcidKnob("ACID_WPH", 3);
		static ACID_CONST int cpph = AcidKnob("ACID_CPPH", 5);
		static ACID_CONST int lwpc = AcidKnob("ACID_LWPC", 1);
		static ACID_CONST int lwpc_ds = AcidKnob("ACID_LWPC_DS", lwpc);
		int phase = (addr == 0xFF4B) ? wph
		          : (mem.cgb_hw && addr == 0xFF40) ? (mem.double_speed ? lwpc_ds : lwpc) : 1;
		if (mem.cgb_hw && addr >= 0xFF47 && addr <= 0xFF49)
			phase = cpph;
		static ACID_CONST int cscy = AcidKnob("ACID_CSCY", 1);
		if (mem.cgb_hw && (addr == 0xFF42 || addr == 0xFF43))
			phase = cscy;
		// Changing LCDC.4 on CGB re-steers the tile-data address mid-fetch:
		// a read landing a couple of dots later picks the tile number off
		// the bus instead of the row (SameBoy tile_sel_glitch).
		// CGB: shift where display-register writes land against the pixel
		// clock (WSC), and STAT/LYC writes against the IRQ line (SWC). An
		// LCDC write that toggles the LCD keeps its own phase (lwpc).
		static ACID_CONST int wsc = AcidKnob("ACID_WSC", 0);
		static ACID_CONST int wsc_ds = AcidKnob("ACID_WSC_DS", wsc);
		static ACID_CONST int swc = AcidKnob("ACID_SWC", 0);
		static ACID_CONST int swc_ds = AcidKnob("ACID_SWC_DS", swc);
		if (mem.cgb_hw && disp_reg)
		{
			if (addr == 0xFF41 || addr == 0xFF45)
				phase += mem.double_speed ? swc_ds : swc;
			else if (addr == 0xFF40 && !((mem.ppu->lcdc ^ v) & 0x80))
			{
				static ACID_CONST int wsl = AcidKnob("ACID_WSL", wsc);
				static ACID_CONST int wsl_ds = AcidKnob("ACID_WSL_DS", wsc_ds);
				phase += mem.double_speed ? wsl_ds : wsl;
			}
			else if (addr != 0xFF46 && addr != 0xFF40)
				phase += mem.double_speed ? wsc_ds : wsc;
			// Colour palette data reaches the pixel a little after the rest.
			static ACID_CONST int pwc = AcidKnob("ACID_PWC", 0);
			static ACID_CONST int pwc_ds = AcidKnob("ACID_PWC_DS", pwc);
			if (addr == 0xFF69 || addr == 0xFF6B)
				phase += mem.double_speed ? pwc_ds : pwc;
			// Window registers on CGB: own phases (absolute), when set.
			static ACID_CONST int wxpc = AcidKnob("ACID_WXPC", -1);
			static ACID_CONST int wxpc_ds = AcidKnob("ACID_WXPC_DS", wxpc);
			static ACID_CONST int wypc = AcidKnob("ACID_WYPC", -1);
			static ACID_CONST int wypc_ds = AcidKnob("ACID_WYPC_DS", wypc);
			static ACID_CONST int scyc = AcidKnob("ACID_SCYC", -1);
			static ACID_CONST int scyc_ds = AcidKnob("ACID_SCYC_DS", scyc);
			static ACID_CONST int scxc_ds = AcidKnob("ACID_SCXC_DS", -1);
			if (addr == 0xFF42 && (mem.double_speed ? scyc_ds : scyc) >= 0)
				phase = mem.double_speed ? scyc_ds : scyc;
			static ACID_CONST int scxc = AcidKnob("ACID_SCXC", -1);
			if (addr == 0xFF43 && (mem.double_speed ? scxc_ds : scxc) >= 0)
				phase = mem.double_speed ? scxc_ds : scxc;
			if (addr == 0xFF4B && (mem.double_speed ? wxpc_ds : wxpc) >= 0)
				phase = mem.double_speed ? wxpc_ds : wxpc;
			if (addr == 0xFF4A && (mem.double_speed ? wypc_ds : wypc) >= 0)
				phase = mem.double_speed ? wypc_ds : wypc;
			if (phase < 0) phase = 0;
		}
		// The DMG on its dot-exact grid: the same kind of shifts, own values.
		static ACID_CONST int dmgx = AcidKnob("ACID_DMGX", 0);
		static ACID_CONST int wsc_d = AcidKnob("ACID_WSC_D", 0);
		static ACID_CONST int wsl_d = AcidKnob("ACID_WSL_D", wsc_d);
		static ACID_CONST int swc_d = AcidKnob("ACID_SWC_D", 0);
		static ACID_CONST int wxc_d = AcidKnob("ACID_WXC_D", wsc_d);
		static ACID_CONST int pwc_d = AcidKnob("ACID_PALC_D", wsc_d);
		if (!mem.cgb_hw && dmgx && disp_reg)
		{
			if (addr == 0xFF41 || addr == 0xFF45)        phase += swc_d;
			else if (addr == 0xFF40)                     phase += ((mem.ppu->lcdc ^ v) & 0x80) ? 0 : wsl_d;
			else if (addr == 0xFF4B)                     phase += wxc_d;
			else if (addr >= 0xFF47 && addr <= 0xFF49)   phase += pwc_d;
			else if (addr != 0xFF46)                     phase += wsc_d;
			if (phase < 0) phase = 0;
		}
		static ACID_CONST RevKnob tsgk("ACID_TSG", 2, -1);
		const int tsg = tsgk.at(mem.rev_cgb_c);
		// ACID_TSGUP=0: only clearing the bit glitches (CPU CGB C; Gambatte
		// hwtests bgtiledata/).
		static ACID_CONST int tsgup = AcidKnob("ACID_TSGUP", 1);
		const bool sel_glitch = mem.cgb_hw && addr == 0xFF40 && tsg >= 0 &&
		                        ((mem.ppu->lcdc ^ v) & 0x10) != 0 &&
		                        (tsgup || !(v & 0x10));
		static ACID_CONST int cgbacc_w = AcidKnob("ACID_CGBACC", 0);
		if (cgbacc_w && mem.cgb_hw && (addr == 0xFF69 || addr == 0xFF6B))
			mem.cram_gate = MemCgbCramBlocked(mem) ? 1 : 0;
		s.t_cycles += 4;
		// A write landing late in (or past) the cycle hands the glitch dot
		// to the PPU's own countdown.
		if (sel_glitch && phase + tsg >= 4)
			mem.ppu->tsg_arm = static_cast<uint8_t>(tsg + 1);
		if (sel_glitch && phase + tsg < 4)
		{
			// Same four dots as any other write; the glitch just marks one
			// of them, so the cycle still costs exactly what it should.
			// ACID_TDL: LCDC.4 reaches the tile fetch that many dots ahead
			// of the rest of the write (Gambatte hwtests bgtiledata/).
			static ACID_CONST RevKnob tdl("ACID_TDL", 0, 1);
			static ACID_CONST RevKnob tdl_ds("ACID_TDL_DS", tdl.std_v, RevKnob::AcidKnobSet("ACID_TDL") ? tdl.alt_v : 2);
			const int lead = (mem.double_speed ? tdl_ds : tdl).at(mem.rev_cgb_c);
			for (int d = 0; d < 4; ++d)
			{
				if (lead > 0 && d == phase - lead) { mem.ppu->td_val = v; mem.ppu->td_on = true; }
				if (d == phase) MemWrite(mem, addr, v);
				mem.ppu->tile_sel_glitch =
					static_cast<uint8_t>(d == phase + tsg ? 1 : 0);
				MemTick(mem, 1, d < phase);
			}
			mem.ppu->tile_sel_glitch = 0;
		}
		else
		{
			// CGB: the mode-3 timing logic sees a window-enable / WX write
			// a few dots before the pixels do.
			static ACID_CONST int wte = AcidKnob("ACID_WTE", -1);
			static ACID_CONST int wte_ds = AcidKnob("ACID_WTE_DS", wte);
			static ACID_CONST int wtx = AcidKnob("ACID_WTX", -1);
			static ACID_CONST int wtx_ds = AcidKnob("ACID_WTX_DS", wtx);
			int done = 0;
			static ACID_CONST int wte_d = AcidKnob("ACID_WTE_D", -1);
			static ACID_CONST int wtx_d = AcidKnob("ACID_WTX_D", -1);
			static ACID_CONST int wts = AcidKnob("ACID_WTS", -1);
			static ACID_CONST int wts_ds = AcidKnob("ACID_WTS_DS", wts);
			static ACID_CONST int wts_d = AcidKnob("ACID_WTS_D", -1);
			const int early = !mem.cgb_hw ? (addr == 0xFF40 ? wte_d : addr == 0xFF4B ? wtx_d
			                                 : addr == 0xFF43 ? wts_d : -1)
			                : addr == 0xFF40 ? (mem.double_speed ? wte_ds : wte)
			                : addr == 0xFF4B ? (mem.double_speed ? wtx_ds : wtx)
			                : addr == 0xFF43 ? (mem.double_speed ? wts_ds : wts) : -1;
			if (early >= 0 && early < phase && early < 4)
			{
				if (early > 0) { MemTick(mem, early); done = early; }
				if (addr == 0xFF40)      PpuLcdcEarly(*mem.ppu, mem, v);
				else if (addr == 0xFF4B) { mem.ppu->wx_early = v;   mem.ppu->wx_early_on = true; }
				else                     { mem.ppu->scx_early = v;  mem.ppu->scx_early_on = true; }
			}
			if (phase > 4)
			{
				// Lands phase-4 dots into the next machine cycle.
				// ACID_TDL: LCDC.4 reaches the tile fetch that many dots
				// ahead of the rest (Gambatte hwtests bgtiledata/).
				static ACID_CONST RevKnob tdl2("ACID_TDL", 0, 1);
				static ACID_CONST RevKnob tdl2_ds("ACID_TDL_DS", tdl2.std_v, RevKnob::AcidKnobSet("ACID_TDL") ? tdl2.alt_v : 2);
				const int lead2 = (mem.double_speed ? tdl2_ds : tdl2).at(mem.rev_cgb_c);
				const int at = phase - lead2;        // dot of this cycle the bit counts from
				if (mem.cgb_hw && addr == 0xFF40 && lead2 > 0 && ((mem.ppu->lcdc ^ v) & 0x10) &&
				    at >= done && at < 4)
				{
					if (at > done) MemTick(mem, at - done, done == 0);
					mem.ppu->td_val = v;
					mem.ppu->td_on  = true;
					MemTick(mem, 4 - at, at == 0);
				}
				else
				{
					// the point falls in the next cycle, with the write itself
					if (mem.cgb_hw && addr == 0xFF40 && lead2 > 0 && ((mem.ppu->lcdc ^ v) & 0x10) && at >= 4)
						mem.late_td = static_cast<uint8_t>(lead2);
					MemTick(mem, 4 - done, done == 0);
				}
				mem.late_addr  = addr;
				mem.late_value = v;
				mem.late_dots  = static_cast<int8_t>(phase - 4);
			}
			else
			{
				static ACID_CONST RevKnob tdl3("ACID_TDL", 0, 1);
				static ACID_CONST RevKnob tdl3_ds("ACID_TDL_DS", tdl3.std_v, RevKnob::AcidKnobSet("ACID_TDL") ? tdl3.alt_v : 2);
				const int lead3 = (mem.double_speed ? tdl3_ds : tdl3).at(mem.rev_cgb_c);
				const int at3 = phase - lead3;
				if (mem.cgb_hw && addr == 0xFF40 && lead3 > 0 && ((mem.ppu->lcdc ^ v) & 0x10) &&
				    at3 >= done && at3 < phase)
				{
					if (at3 > done) MemTick(mem, at3 - done, done == 0);
					mem.ppu->td_val = v;
					mem.ppu->td_on  = true;
					MemTick(mem, phase - at3, at3 == 0);
				}
				else
				if (phase > done) MemTick(mem, phase - done, done == 0);
				MemWrite(mem, addr, v);
				if (phase < 4) MemTick(mem, 4 - phase, false);
			}
		}
		if (mem.late_dots < 0) mem.cram_gate = -1;
	}
	else
	{
		// IF is written at the start of the cycle: a flag raised later in
		// the same cycle survives the write (Gambatte hwtests *_ifw_*).
		static ACID_CONST int ifw = AcidKnob("ACID_IFW", 0);
		if (addr == 0xFF0F && ifw && (mem.cgb_hw || ifw > 1))
		{
			// ... one dot in: a flag raised on the cycle's first dot is
			// still overwritten (Gambatte hwtests *_ifw_*).
			static ACID_CONST int ifwd = AcidKnob("ACID_IFWD", 0);
			static ACID_CONST int ifwd_d = AcidKnob("ACID_IFWD_D", ifwd);
			const int dots = mem.cgb_hw ? ifwd : ifwd_d;
			if (dots > 0)
			{
				const int ph = mem.double_speed ? 2 * dots : dots;
				s.t_cycles += 4;
				MemTick(mem, ph);
				MemWrite(mem, addr, v);
				if (ph < 4) MemTick(mem, 4 - ph, false);
				return;
			}
			MemWrite(mem, addr, v);
			TickM(s, mem);
			return;
		}
		static ACID_CONST int cgbacc_v = AcidKnob("ACID_CGBACC", 0);
		static ACID_CONST int dmgacc_v = AcidKnob("ACID_DMGACC", 0);
		if ((mem.cgb_hw ? cgbacc_v : dmgacc_v) &&
		    ((addr >= 0x8000 && addr < 0xA000) || (addr >= 0xFE00 && addr < 0xFF00)) &&
		    !mem.dma_active && mem.dma_setup == 0)
		{
			mem.acc_early = true;
			MemWrite(mem, addr, v);
			mem.acc_early = false;
			TickM(s, mem);
			return;
		}
		TickM(s, mem);
		MemWrite(mem, addr, v);
	}
}
#endif

// Fetch helpers — post-increment PC.
inline uint8_t Fetch8(CpuState &s, Memory &mem)
{
	uint8_t b = BusRead(s, mem, s.r.pc);
	s.r.pc++;
	return b;
}

// Opcode fetch: a byte latched ahead of a VRAM DMA stands in for the read.
inline uint8_t FetchOp(CpuState &s, Memory &mem)
{
	const bool pf = mem.pf_valid;
	const uint8_t held = mem.pf_op;
	mem.pf_valid = false;
	const uint8_t b = Fetch8(s, mem);
	return pf ? held : b;
}

inline uint16_t Fetch16(CpuState &s, Memory &mem)
{
	uint16_t lo = Fetch8(s, mem);
	uint16_t hi = Fetch8(s, mem);
	return static_cast<uint16_t>(lo | (hi << 8));
}

// PUSH schedule: one internal SP-adjust cycle, then high byte, then low.
inline void Push16(CpuState &s, Memory &mem, uint16_t v)
{
	TickM(s, mem);
	MemOamBugIncDec(mem, s.r.sp);
	s.r.sp--;
	BusWrite(s, mem, s.r.sp, static_cast<uint8_t>(v >> 8));
	s.r.sp--;
	BusWrite(s, mem, s.r.sp, static_cast<uint8_t>(v & 0xFF));
}

inline uint16_t Pop16(CpuState &s, Memory &mem)
{
	uint16_t lo = BusRead(s, mem, s.r.sp);
	s.r.sp++;
	uint16_t hi = BusRead(s, mem, s.r.sp);
	s.r.sp++;
	return static_cast<uint16_t>(lo | (hi << 8));
}

// Flag helpers. GB F layout: Z N H C 0 0 0 0.
inline bool FlagZ(const CpuState &s) { return (s.r.f & FLAG_Z) != 0; }
inline bool FlagN(const CpuState &s) { return (s.r.f & FLAG_N) != 0; }
inline bool FlagH(const CpuState &s) { return (s.r.f & FLAG_H) != 0; }
inline bool FlagC(const CpuState &s) { return (s.r.f & FLAG_C) != 0; }

inline void SetFlags(CpuState &s, bool z, bool n, bool h, bool c)
{
	s.r.f = static_cast<uint8_t>(
		(z ? FLAG_Z : 0) |
		(n ? FLAG_N : 0) |
		(h ? FLAG_H : 0) |
		(c ? FLAG_C : 0));
}

// ------------------------------------------------------------------
// 8-bit ALU
// ------------------------------------------------------------------

inline uint8_t AluAdd(CpuState &s, uint8_t a, uint8_t b)
{
	uint16_t sum = static_cast<uint16_t>(a) + b;
	uint8_t  r   = static_cast<uint8_t>(sum);
	SetFlags(s, r == 0, false, ((a & 0xF) + (b & 0xF)) > 0xF, sum > 0xFF);
	return r;
}

inline uint8_t AluAdc(CpuState &s, uint8_t a, uint8_t b)
{
	uint8_t  c   = FlagC(s) ? 1 : 0;
	uint16_t sum = static_cast<uint16_t>(a) + b + c;
	uint8_t  r   = static_cast<uint8_t>(sum);
	SetFlags(s, r == 0, false, ((a & 0xF) + (b & 0xF) + c) > 0xF, sum > 0xFF);
	return r;
}

inline uint8_t AluSub(CpuState &s, uint8_t a, uint8_t b)
{
	uint8_t r = static_cast<uint8_t>(a - b);
	SetFlags(s, r == 0, true, (a & 0xF) < (b & 0xF), a < b);
	return r;
}

inline uint8_t AluSbc(CpuState &s, uint8_t a, uint8_t b)
{
	uint8_t c    = FlagC(s) ? 1 : 0;
	int     diff = static_cast<int>(a) - b - c;
	uint8_t r    = static_cast<uint8_t>(diff & 0xFF);
	SetFlags(s, r == 0, true,
	         (static_cast<int>(a & 0xF) - (b & 0xF) - c) < 0,
	         diff < 0);
	return r;
}

inline uint8_t AluAnd(CpuState &s, uint8_t a, uint8_t b)
{
	uint8_t r = a & b;
	SetFlags(s, r == 0, false, true, false);
	return r;
}

inline uint8_t AluOr(CpuState &s, uint8_t a, uint8_t b)
{
	uint8_t r = a | b;
	SetFlags(s, r == 0, false, false, false);
	return r;
}

inline uint8_t AluXor(CpuState &s, uint8_t a, uint8_t b)
{
	uint8_t r = a ^ b;
	SetFlags(s, r == 0, false, false, false);
	return r;
}

inline void AluCp(CpuState &s, uint8_t a, uint8_t b)
{
	// Same math as SUB, result discarded.
	SetFlags(s, a == b, true, (a & 0xF) < (b & 0xF), a < b);
}

inline uint8_t AluInc(CpuState &s, uint8_t v)
{
	uint8_t r = static_cast<uint8_t>(v + 1);
	// C preserved, Z=(r==0), N=0, H=((v & 0xF) == 0xF).
	s.r.f = static_cast<uint8_t>(
		(s.r.f & FLAG_C) |
		(r == 0       ? FLAG_Z : 0) |
		((v & 0xF) == 0xF ? FLAG_H : 0));
	return r;
}

inline uint8_t AluDec(CpuState &s, uint8_t v)
{
	uint8_t r = static_cast<uint8_t>(v - 1);
	// C preserved, Z=(r==0), N=1, H=((v & 0xF) == 0).
	s.r.f = static_cast<uint8_t>(
		(s.r.f & FLAG_C) |
		(r == 0        ? FLAG_Z : 0) |
		FLAG_N |
		((v & 0xF) == 0 ? FLAG_H : 0));
	return r;
}

// ------------------------------------------------------------------
// 16-bit ALU
// ------------------------------------------------------------------

inline uint16_t AluAdd16(CpuState &s, uint16_t a, uint16_t b)
{
	uint32_t sum = static_cast<uint32_t>(a) + b;
	// Z preserved. N=0. H from bit-11 carry. C from bit-15 carry.
	s.r.f = static_cast<uint8_t>(
		(s.r.f & FLAG_Z) |
		(((a & 0xFFF) + (b & 0xFFF)) > 0xFFF ? FLAG_H : 0) |
		(sum > 0xFFFF ? FLAG_C : 0));
	return static_cast<uint16_t>(sum);
}

inline uint16_t AluAddSpE(CpuState &s, uint16_t sp, int8_t e)
{
	uint16_t eu = static_cast<uint16_t>(static_cast<uint8_t>(e));
	uint16_t r  = static_cast<uint16_t>(sp + static_cast<int16_t>(e));
	// Z=0, N=0, H from low-nibble carry of (sp & 0xFF)+(e as uint8),
	// C from byte carry. Signs don't matter — carry logic uses unsigned.
	SetFlags(s, false, false,
	         ((sp & 0xF)  + (eu & 0xF))  > 0xF,
	         ((sp & 0xFF) + (eu & 0xFF)) > 0xFF);
	return r;
}

// ------------------------------------------------------------------
// Rotate / misc on A
// ------------------------------------------------------------------

inline void AluRlca(CpuState &s)
{
	uint8_t c = static_cast<uint8_t>((s.r.a >> 7) & 1);
	s.r.a = static_cast<uint8_t>((s.r.a << 1) | c);
	SetFlags(s, false, false, false, c != 0);
}

inline void AluRrca(CpuState &s)
{
	uint8_t c = static_cast<uint8_t>(s.r.a & 1);
	s.r.a = static_cast<uint8_t>((s.r.a >> 1) | (c << 7));
	SetFlags(s, false, false, false, c != 0);
}

inline void AluRla(CpuState &s)
{
	uint8_t in  = FlagC(s) ? 1 : 0;
	uint8_t out = static_cast<uint8_t>((s.r.a >> 7) & 1);
	s.r.a = static_cast<uint8_t>((s.r.a << 1) | in);
	SetFlags(s, false, false, false, out != 0);
}

inline void AluRra(CpuState &s)
{
	uint8_t in  = FlagC(s) ? 1 : 0;
	uint8_t out = static_cast<uint8_t>(s.r.a & 1);
	s.r.a = static_cast<uint8_t>((s.r.a >> 1) | (in << 7));
	SetFlags(s, false, false, false, out != 0);
}

inline void AluDaa(CpuState &s)
{
	// Decimal-adjust after BCD ADD/SUB. Depends on N and previous H, C.
	uint16_t a = s.r.a;
	uint8_t  correction = 0;
	bool     carry = false;

	if (FlagN(s))
	{
		if (FlagH(s)) correction |= 0x06;
		if (FlagC(s)) { correction |= 0x60; carry = true; }
		a = static_cast<uint16_t>((a - correction) & 0xFF);
	}
	else
	{
		if (FlagH(s) || (a & 0xF) > 9)      correction |= 0x06;
		if (FlagC(s) || a > 0x99)           { correction |= 0x60; carry = true; }
		a = static_cast<uint16_t>((a + correction) & 0xFF);
	}

	s.r.a = static_cast<uint8_t>(a);
	s.r.f = static_cast<uint8_t>(
		(s.r.f & FLAG_N) |
		(a == 0 ? FLAG_Z : 0) |
		(carry  ? FLAG_C : 0));
}

inline void AluCpl(CpuState &s)
{
	s.r.a = static_cast<uint8_t>(~s.r.a);
	s.r.f = static_cast<uint8_t>(s.r.f | FLAG_N | FLAG_H);  // Z,C preserved
}

inline void AluScf(CpuState &s)
{
	s.r.f = static_cast<uint8_t>((s.r.f & FLAG_Z) | FLAG_C);
}

inline void AluCcf(CpuState &s)
{
	// Toggle C, clear N and H, preserve Z.
	s.r.f = static_cast<uint8_t>((s.r.f & (FLAG_Z | FLAG_C)) ^ FLAG_C);
}

// ------------------------------------------------------------------
// CB-prefix ALU — used by gb_ops_cb.cpp
// ------------------------------------------------------------------

inline uint8_t AluRlc(CpuState &s, uint8_t v)
{
	uint8_t c = static_cast<uint8_t>((v >> 7) & 1);
	uint8_t r = static_cast<uint8_t>((v << 1) | c);
	SetFlags(s, r == 0, false, false, c != 0);
	return r;
}

inline uint8_t AluRrc(CpuState &s, uint8_t v)
{
	uint8_t c = static_cast<uint8_t>(v & 1);
	uint8_t r = static_cast<uint8_t>((v >> 1) | (c << 7));
	SetFlags(s, r == 0, false, false, c != 0);
	return r;
}

inline uint8_t AluRl(CpuState &s, uint8_t v)
{
	uint8_t in    = FlagC(s) ? 1 : 0;
	uint8_t c_out = static_cast<uint8_t>((v >> 7) & 1);
	uint8_t r     = static_cast<uint8_t>((v << 1) | in);
	SetFlags(s, r == 0, false, false, c_out != 0);
	return r;
}

inline uint8_t AluRr(CpuState &s, uint8_t v)
{
	uint8_t in    = FlagC(s) ? 1 : 0;
	uint8_t c_out = static_cast<uint8_t>(v & 1);
	uint8_t r     = static_cast<uint8_t>((v >> 1) | (in << 7));
	SetFlags(s, r == 0, false, false, c_out != 0);
	return r;
}

inline uint8_t AluSla(CpuState &s, uint8_t v)
{
	uint8_t c = static_cast<uint8_t>((v >> 7) & 1);
	uint8_t r = static_cast<uint8_t>(v << 1);
	SetFlags(s, r == 0, false, false, c != 0);
	return r;
}

inline uint8_t AluSra(CpuState &s, uint8_t v)
{
	// Arithmetic right shift — bit 7 preserved (sign extension).
	uint8_t c = static_cast<uint8_t>(v & 1);
	uint8_t r = static_cast<uint8_t>((v >> 1) | (v & 0x80));
	SetFlags(s, r == 0, false, false, c != 0);
	return r;
}

inline uint8_t AluSwap(CpuState &s, uint8_t v)
{
	uint8_t r = static_cast<uint8_t>((v >> 4) | (v << 4));
	SetFlags(s, r == 0, false, false, false);
	return r;
}

inline uint8_t AluSrl(CpuState &s, uint8_t v)
{
	// Logical right shift — bit 7 becomes 0.
	uint8_t c = static_cast<uint8_t>(v & 1);
	uint8_t r = static_cast<uint8_t>(v >> 1);
	SetFlags(s, r == 0, false, false, c != 0);
	return r;
}

inline void AluBit(CpuState &s, uint8_t bit, uint8_t v)
{
	// Z = !(v & (1<<bit)), N = 0, H = 1, C preserved.
	s.r.f = static_cast<uint8_t>(
		((v & (1 << bit)) ? 0 : FLAG_Z) |
		FLAG_H |
		(s.r.f & FLAG_C));
}

inline uint8_t AluRes(uint8_t bit, uint8_t v)
{
	return static_cast<uint8_t>(v & ~(1 << bit));
}

inline uint8_t AluSet(uint8_t bit, uint8_t v)
{
	return static_cast<uint8_t>(v | (1 << bit));
}

} // namespace SGB

#endif
