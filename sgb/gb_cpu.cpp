/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "gb_knob.h"
#include "gb_cpu.h"
#include "gb_memory.h"
#include "gb_ops.h"
#include "gb_ppu.h"

namespace SGB {

namespace {
TraceHook g_trace_hook = nullptr;
}

// The hooked opcode copy a debugger-attached core runs (gb_ops_debug.cpp).
uint8_t DebugFetchOp(CpuState &s, Memory &mem);
void    DebugDispatch(CpuState &s, Memory &mem, uint8_t op);
void    DebugBusWrite(CpuState &s, Memory &mem, uint16_t addr, uint8_t v);

void Cpu::SetTraceHook(TraceHook hook)
{
	g_trace_hook = hook;
}

void Cpu::Reset()
{
	state_ = {};
	// DMG post-boot register state (Pan Docs: Power Up Sequence).
	// SGB1/SGB2 have slightly different A/BC/HL values; P7 will re-apply
	// them when RunMode indicates SGB after Reset().
	state_.r.af = 0x01B0;
	state_.r.bc = 0x0013;
	state_.r.de = 0x00D8;
	state_.r.hl = 0x014D;
	state_.r.sp = 0xFFFE;
	state_.r.pc = 0x0100;
	state_.ime  = false;
}

// Step's body; debugger = true is StepDebug's.
template <bool debugger>
SGB_FORCEINLINE void Cpu::StepBody(Memory &mem)
{
	MemHdmaStep(mem, state_.halted);
	// A VRAM DMA holds the CPU; nothing is fetched or serviced meanwhile.
	if (mem.dma_stall > 0)
	{
		mem.dma_stall -= 4;
		TickM(state_, mem);
		return;
	}

	// Halt wake-up: any pending IRQ (even with IME=0) clears the halt flag.
	// When IME is also set, ServiceInterrupts will dispatch to the vector
	// below; when IME=0 we just resume execution from PC normally.
	if (state_.halted)
	{
		uint8_t pending = mem.ie & mem.if_ & IRQ_ALL;
		// ACID_HALTW_D: DMG - an interrupt raised during HALT's own cycle is
		// only seen one cycle later (Gambatte hwtests halt/late_m0*_scx3_2b).
		static ACID_CONST int haltw_d = AcidKnob("ACID_HALTW_D", 0);
		if (haltw_d && !mem.cgb_hw && pending && mem.ppu && mem.ppu->dot_time - mem.halt_dot < haltw_d &&
		    mem.ppu_irq_dot > mem.halt_dot && !(pending & ~(IRQ_VBLANK | IRQ_LCDSTAT)))
			pending = 0;
		if (pending)
		{
			state_.halted = false;
			// CGB takes one more cycle to leave HALT (Gambatte hwtests halt/).
			static ACID_CONST int hwc = AcidKnob("ACID_HWC", 0);
			static ACID_CONST int hwc_d = AcidKnob("ACID_HWC_D", 0);
			// DMG (hwc_d == 2): only when the interrupt arrived in the last
			// two dots before this cycle; a display interrupt can be earlier.
			bool extra = (mem.cgb_hw ? hwc : hwc_d) != 0;
			if (!mem.cgb_hw && hwc_d == 2 && mem.ppu &&
			    !(pending & ~(IRQ_VBLANK | IRQ_LCDSTAT)))
			{
				static ACID_CONST int hww_d = AcidKnob("ACID_HWW_D", 2);   // dots that count as "just arrived"
				extra = mem.ppu->dot_time - mem.ppu_irq_dot < hww_d;
			}
			if (extra)
			{
				// OAM DMA is still stopped for the wake-up cycle.
				static ACID_CONST int hw = AcidKnob("ACID_DMAHW", 1);
				mem.dma_hold = hw != 0;
				TickM(state_, mem);
				mem.dma_hold = false;
			}
			static ACID_CONST int dsk = AcidKnob("ACID_DMASKIP", 1);
			mem.dma_skip = dsk != 0;
			MemHdmaUnhalt(mem);
			if (mem.dma_stall > 0)
				return;
		}
		else
		{
			TickM(state_, mem);
			return;
		}
	}

	// STOP wakes only on a joypad IRQ being raised (Pan Docs). Unlike
	// HALT, it does NOT wake on VBlank/Timer/Serial/LCDSTAT, and a
	// stopped CPU doesn't service regular interrupts either.
	if (state_.stopped)
	{
		if (mem.if_ & IRQ_JOYPAD)
		{
			state_.stopped = false;
			if (mem.ppu) PpuOnCpuStopEnd(*mem.ppu);
		}
		else
		{
			TickM(state_, mem);
			return;
		}
	}

	// An IRQ takes precedence over the next instruction when IME is set.
	if constexpr (debugger)
	{
		if (mem.halt_rewind != 2 && ServiceInterruptsDebug(mem) > 0)
			return;
	}
	else
	{
		if (mem.halt_rewind != 2 && ServiceInterrupts(mem) > 0)
			return;
	}
	if (mem.halt_rewind)
	{
		// No interrupt took it: the opcode after the HALT runs twice.
		state_.halt_bug = true;
		mem.halt_rewind = 0;
	}

	// EI has a one-instruction delay: the IME bit becomes true *after* the
	// instruction that follows EI completes. Latch the pending state before
	// the instruction runs so EI doesn't accidentally promote itself.
	const bool promote_ime_after = state_.ime_pending;

	// A debugger break stops before the fetch, so resuming replays nothing.
	if constexpr (debugger)
	{
		if (dbg_hook_ && dbg_hook_(state_.r.pc, mem.pf_valid ? mem.pf_op : MemPeek(mem, state_.r.pc)))
			return;
	}

	const uint16_t pc_at_fetch = state_.r.pc;
	uint8_t        op;
	if constexpr (debugger)
		op = DebugFetchOp(state_, mem);
	else
		op = FetchOp(state_, mem);

	// HALT bug: if HALT executed with IME=0 and an IRQ was pending, the
	// byte immediately after HALT gets read twice. Rewind PC so the next
	// dispatch refetches it.
	if (state_.halt_bug)
	{
		state_.r.pc--;
		state_.halt_bug = false;
	}

	if (g_trace_hook) g_trace_hook(pc_at_fetch, op, state_);

	if constexpr (debugger)
		DebugDispatch(state_, mem, op);
	else
		Dispatch(state_, mem, op);

	if (promote_ime_after)
	{
		// DI in the EI-delay slot cancels the pending enable (rapid_di_ei).
		if (op != 0xF3)
			state_.ime = true;
		state_.ime_pending = false;
	}
}

template <bool debugger>
SGB_FORCEINLINE int Cpu::ServiceInterruptsBody(Memory &mem)
{
	if (!state_.ime)
		return 0;

	const uint8_t pending = mem.ie & mem.if_ & IRQ_ALL;
	if (!pending)
		return 0;

	state_.ime    = false;
	state_.halted = false;
	mem.pf_valid  = false;      // the dispatch undoes any prefetch
	if (mem.halt_rewind)
	{
		state_.r.pc--;          // back onto the HALT
		mem.halt_rewind = 0;
	}

	// Dispatch is 5 M-cycles = 20 T-cycles: two internal delay cycles, the
	// PCH push, the PCL push, then the vector-load cycle. The vector (and
	// which IF bit clears) is decided from IE & IF sampled AFTER the PCH
	// push — a push that lands on IE ($FFFF) can redirect the dispatch or
	// cancel it entirely, in which case the CPU jumps to $0000
	// (mooneye interrupts/ie_push).
	// Late layout (Gambatte hwtests irq_precedence/): three internal cycles,
	// then the two pushes; the flag is acknowledged after the PCL push, and
	// takes with it a display flag raised again in that cycle's first dots.
	static ACID_CONST int idp = AcidKnob("ACID_IDP", 0);
	static ACID_CONST int idp_d = AcidKnob("ACID_IDP_D", idp);
	static ACID_CONST int idw = AcidKnob("ACID_IDW", 3);
	static ACID_CONST int idw_d = AcidKnob("ACID_IDW_D", idw);
	static ACID_CONST int idw_ds = AcidKnob("ACID_IDW_DS", idw);
	static ACID_CONST int idwv_ds = AcidKnob("ACID_IDWV_DS", idw_ds);   // VBlank flag: stamped a dot earlier than the STAT events
	static ACID_CONST int idt = AcidKnob("ACID_IDT", 0);
	static ACID_CONST int idt_d = AcidKnob("ACID_IDT_D", idt);
	static ACID_CONST int ids = AcidKnob("ACID_IDS", 0);
	static ACID_CONST int ids_d = AcidKnob("ACID_IDS_D", 0);
	const bool late = (mem.cgb_hw ? idp : idp_d) != 0;
	TickM(state_, mem);
	TickM(state_, mem);
	if (late) TickM(state_, mem);

	state_.r.sp--;
	if constexpr (debugger)
		DebugBusWrite(state_, mem, state_.r.sp, static_cast<uint8_t>(state_.r.pc >> 8));
	else
		BusWrite(state_, mem, state_.r.sp, static_cast<uint8_t>(state_.r.pc >> 8));

	uint16_t vector = 0x0000;
	uint8_t  ack    = 0;
	const uint8_t pend2 = mem.ie & mem.if_ & IRQ_ALL;
	if (pend2)
	{
		// Priority order matches bit order: VBlank(0) > LCDSTAT(1) >
		// Timer(2) > Serial(3) > Joypad(4). Lowest set bit wins.
		uint8_t bit = 0;
		while (!(pend2 & (1u << bit)))
			++bit;
		ack     = static_cast<uint8_t>(1u << bit);
		mem.if_ = static_cast<uint8_t>(mem.if_ & ~ack);
		vector  = static_cast<uint16_t>(0x40 + bit * 8);
	}

	state_.r.sp--;
	const int64_t d0 = mem.ppu ? mem.ppu->dot_time : 0;
	if constexpr (debugger)
		DebugBusWrite(state_, mem, state_.r.sp, static_cast<uint8_t>(state_.r.pc & 0xFF));
	else
		BusWrite(state_, mem, state_.r.sp, static_cast<uint8_t>(state_.r.pc & 0xFF));
	if (late && (mem.if_ & ack))
	{
		bool swallow = state_.r.sp == 0xFF0F;        // the push itself set it
		if (ack & (IRQ_VBLANK | IRQ_LCDSTAT))
			swallow = swallow || mem.ppu_irq_dot - d0 < (!mem.cgb_hw ? idw_d : !mem.double_speed ? idw : (ack & IRQ_VBLANK) ? idwv_ds : idw_ds);
		else if (ack & IRQ_TIMER)
			swallow = swallow || (mem.cgb_hw ? idt : idt_d) != 0;
		else if (ack & IRQ_SERIAL)       // ACID_IDS: CGB takes a serial flag raised in this cycle too
			swallow = swallow || (mem.cgb_hw ? ids : ids_d) != 0;
		if (swallow) mem.if_ = static_cast<uint8_t>(mem.if_ & ~ack);
	}

	if (!late) TickM(state_, mem);
	state_.r.pc = vector;
	return 20;
}

void Cpu::Step(Memory &mem)
{
	StepBody<false>(mem);
}

int Cpu::ServiceInterrupts(Memory &mem)
{
	return ServiceInterruptsBody<false>(mem);
}

SGB_DEBUG_CODE void Cpu::StepDebug(Memory &mem)
{
	StepBody<true>(mem);
}

SGB_DEBUG_CODE int Cpu::ServiceInterruptsDebug(Memory &mem)
{
	return ServiceInterruptsBody<true>(mem);
}

// The plain accesses under the copy's hooked BusRead/BusWrite: one body of each,
// so their one-caller callees stay inlined, and not inlined here either.
#ifdef _MSC_VER
#pragma inline_depth(0)
#endif
SGB_DEBUG_CODE uint8_t DebugPlainBusRead(CpuState &s, Memory &mem, uint16_t addr)
{
	return BusRead(s, mem, addr);
}

SGB_DEBUG_CODE void DebugPlainBusWrite(CpuState &s, Memory &mem, uint16_t addr, uint8_t v)
{
	BusWrite(s, mem, addr, v);
}
#ifdef _MSC_VER
#pragma inline_depth()
#endif

} // namespace SGB
