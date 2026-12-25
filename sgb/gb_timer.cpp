/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

// DIV/TIMA timer — GB hardware clocks TIMA from a falling edge of a
// specific DIV bit, not from a standalone counter. This file emulates
// that exactly so Blargg's timer tests (and the edge cases they exist
// to catch) pass.
//
//   TAC bits 1:0  selected bit   TIMA rate
//     00            bit 9          4096 Hz  (period 1024 T-cycles)
//     01            bit 3        262144 Hz  (period   16)
//     10            bit 5         65536 Hz  (period   64)
//     11            bit 7         16384 Hz  (period  256)
//
// When TIMA overflows (0xFF → 0x00) the reload from TMA is delayed by
// 4 T-cycles. During that window TIMA reads as 0. Writing TIMA during
// the delay cancels the reload and the IRQ.

#include "gb_knob.h"
#include "gb_timer.h"
#include "gb_memory.h"
#include "gb_ppu.h"
#include "gb_cpu.h"
#include "gb_apu.h"

namespace SGB {

namespace {

// Which bit of the 16-bit DIV counter's falling edge clocks TIMA.
constexpr uint8_t TIMA_BIT[4] = { 9, 3, 5, 7 };

inline bool DivBit(uint16_t div, uint8_t bit)
{
	return ((div >> bit) & 1) != 0;
}

// Fired when a falling-edge is detected on the selected DIV bit.
inline void ClockTima(Timer &t)
{
	++t.tima;
	if (t.tima == 0)
	{
		t.tima_overflow_pending = true;
		t.reload_delay = 4;
	}
}

} // anonymous

void TimerReset(Timer &t)
{
	t.div_counter            = 0;
	t.tima                   = 0;
	t.tma                    = 0;
	t.tac                    = 0;
	t.tima_overflow_pending  = false;
	t.reload_delay           = 0;
	t.reload_just            = 0;
}

// The divider bit the internal serial clock runs off: bit 8 (8192 Hz), or
// bit 3 with the CGB's fast-clock select (SC bit 1).
static inline uint8_t SerialTap(const Memory &mem)
{
	static ACID_CONST int scf = AcidKnob("ACID_SCFAST", 0);
	const uint8_t tap = (scf && mem.ppu && mem.ppu->cgb && !mem.ppu->dmg_compat &&
	                     (mem.serial_control & 0x02)) ? 3 : 8;
	// Half-clock mode: the bit clock is two ticks of the next divider bit
	// down, so a transfer ends 16 of those after the write (Gambatte
	// hwtests serial/nopx*).
	return static_cast<uint8_t>(tap - (mem.serial_half ? 1 : 0));
}

static inline void SerialClockBit(Memory &mem)
{
	if (mem.serial_half)
	{
		--mem.serial_bits;
		if (mem.serial_bits & 1) return;          // first half of a bit
		mem.serial_data = static_cast<uint8_t>((mem.serial_data << 1) | 1);
		if (mem.serial_bits == 0)
		{
			mem.if_            = static_cast<uint8_t>(mem.if_ | IRQ_SERIAL);
			mem.serial_control = static_cast<uint8_t>(mem.serial_control & 0x7F);
		}
		return;
	}
	mem.serial_data = static_cast<uint8_t>((mem.serial_data << 1) | 1);
	if (--mem.serial_bits == 0)
	{
		mem.if_            = static_cast<uint8_t>(mem.if_ | IRQ_SERIAL);
		mem.serial_control = static_cast<uint8_t>(mem.serial_control & 0x7F);
	}
}

static uint16_t ApuDivLag(const Memory &mem);

void TimerStep(Timer &t, Memory &mem, int32_t tcycles)
{
	// The serial clock taps DIV one M-cycle ahead under the end-of-cycle
	// register convention; with cycle-start sampling (ACID_TMC) the divider
	// itself already sits there.
	static ACID_CONST int tmc_c = AcidKnob("ACID_TMC", 0);
	static ACID_CONST int tmc_d = AcidKnob("ACID_TMC_D", 0);
	const uint16_t ser_lead = (mem.cgb_hw ? tmc_c : tmc_d) ? 0 : 4;

	// The usual case: no reload, serial bit, TIMA tick or DIV-APU edge falls
	// inside these cycles, so only the divider and the countdowns move.
	if (tcycles > 0 && !t.tima_overflow_pending && mem.serial_bits == 0 && !mem.apu_div_fresh)
	{
		const uint32_t n = static_cast<uint32_t>(tcycles);
		bool quiet = true;
		if (t.tac & 0x04)
		{
			// TIMA ticks when the bits up to its tap roll over.
			const uint32_t m = (2u << TIMA_BIT[t.tac & 0x03]) - 1;
			quiet = (t.div_counter & m) + n <= m;
		}
		if (quiet && mem.apu)
		{
			// Either DIV-APU edge: the bits below its tap roll over.
			const uint32_t m = (1u << (mem.double_speed ? 13 : 12)) - 1;
			quiet = (static_cast<uint16_t>(t.div_counter - ApuDivLag(mem)) & m) + n <= m;
		}
		if (quiet)
		{
			if (t.reload_just > 0)
				t.reload_just = static_cast<int8_t>(t.reload_just > tcycles ? t.reload_just - tcycles : 0);
			mem.serial_guard = static_cast<uint8_t>(mem.serial_guard > n ? mem.serial_guard - n : 0);
			t.div_counter    = static_cast<uint16_t>(t.div_counter + n);
			return;
		}
	}

	for (int32_t i = 0; i < tcycles; ++i)
	{
		if (t.reload_just > 0) --t.reload_just;

		// Pending overflow: tick down, then reload and raise IRQ.
		if (t.tima_overflow_pending)
		{
			if (--t.reload_delay <= 0)
			{
				t.tima                  = t.tma;
				t.tima_overflow_pending = false;
				t.reload_just           = 4;
				mem.if_ = static_cast<uint8_t>(mem.if_ | IRQ_TIMER);
			}
		}

		const uint16_t prev_div = t.div_counter;
		++t.div_counter;

		if (t.tac & 0x04)
		{
			const uint8_t bit = TIMA_BIT[t.tac & 0x03];
			if (DivBit(prev_div, bit) && !DivBit(t.div_counter, bit))
				ClockTima(t);
		}

		// Internal-clock serial: one bit per falling edge of DIV bit 8
		// (8192 Hz); disconnected MISO shifts in 1s. The byte lands and
		// the IRQ fires when the 8th bit clocks (mooneye boot_sclk_align).
		if (mem.serial_guard > 0)
			--mem.serial_guard;
		else if (mem.serial_bits > 0 &&
		    DivBit(static_cast<uint16_t>(prev_div + ser_lead), SerialTap(mem)) &&
		    !DivBit(static_cast<uint16_t>(t.div_counter + ser_lead), SerialTap(mem)))
			SerialClockBit(mem);

		// DIV-APU: the primary event fires on the falling edge of DIV
		// bit 12 (13 in double speed), the secondary on the rising edge.
		if (mem.apu)
		{
			const uint8_t abit = mem.double_speed ? 13 : 12;
			const uint16_t aoff = ApuDivLag(mem);
			// Right after a reset the lagged view is still short of zero.
			const bool was = !(mem.apu_div_fresh && prev_div < aoff) &&
			                 DivBit(static_cast<uint16_t>(prev_div - aoff), abit);
			if (mem.apu_div_fresh && t.div_counter >= aoff) mem.apu_div_fresh = false;
			const bool now = !mem.apu_div_fresh &&
			                 DivBit(static_cast<uint16_t>(t.div_counter - aoff), abit);
			if (was && !now)      ApuDivEvent(*mem.apu, mem.double_speed);
			else if (!was && now) ApuDivSecondaryEvent(*mem.apu);
		}
	}
}

// Double speed: the frame sequencer's view of DIV trails the counter, by
// more when the 2 MHz clock sits on the odd phase (Gambatte hwtests
// speedchange/*_ch2_nr52_*).
static uint16_t ApuDivLag(const Memory &mem)
{
	static ACID_CONST int advd = AcidKnob("ACID_ADVD", 0);
	static ACID_CONST int advp = AcidKnob("ACID_ADVP", 0);
	static ACID_CONST int advs = AcidKnob("ACID_ADVS", 0);
	if (!mem.apu) return 0;
	// Latched at the last DIV reset / speed-up: one tick on the odd phase.
	return static_cast<uint16_t>((mem.double_speed ? advd : 0) +
	                             (advp ? mem.apu_div_lag * (mem.double_speed ? 4 : advs) : 0));
}

int32_t TimerQuiet(const Timer &t, const Memory &mem)
{
	if (t.tima_overflow_pending || t.reload_just > 0) return 0;
	uint32_t n = 0xFFFF;
	if (t.tac & 0x04)
	{
		const uint32_t m = (2u << TIMA_BIT[t.tac & 0x03]) - 1;
		n = m - (t.div_counter & m);
	}
	if (mem.apu)
	{
		const uint32_t m = (1u << (mem.double_speed ? 13 : 12)) - 1;
		const uint32_t e = m - (static_cast<uint16_t>(t.div_counter - ApuDivLag(mem)) & m);
		if (e < n) n = e;
	}
	return static_cast<int32_t>(n);
}

uint16_t TimerApuStepDist(const Timer &t, const Memory &mem)
{
	const uint8_t  abit = mem.double_speed ? 13 : 12;
	const uint32_t span = 1u << (abit + 1);
	const uint32_t v = static_cast<uint16_t>(t.div_counter - ApuDivLag(mem)) & (span - 1);
	return static_cast<uint16_t>(v ? span - v : span);
}

// DIV reset (FF04 write / STOP): both the TIMA mux and the DIV-APU see
// any resulting falling edge.
void TimerResetDiv(Timer &t, Memory &mem, int tima_lead, bool speed_switch)
{
	const uint16_t old = t.div_counter;
	t.div_counter = 0;
	mem.free_run  = 0;
	// tima_lead: the speed switch sees TIMA's tap a few cycles further on.
	// ACID_STDG: at a speed switch a fast clock (TAC 5-7) first moves the
	// TIMA phase 4 on (a tick if that wraps); the reset then ticks from
	// 3 cycles before the half period (Gambatte Tima::speedChange/divReset).
	static ACID_CONST int stdg = AcidKnob("ACID_STDG", 0);
	if (speed_switch && stdg && (t.tac & 0x04))
	{
		const uint32_t period = 2u << TIMA_BIT[t.tac & 0x03];
		const uint32_t half   = period >> 1;
		uint32_t ph = (old & (period - 1)) + (((t.tac & 0x07) >= 0x05) ? 4u : 0u);
		if (ph >= period) { ClockTima(t); ph -= period; }
		if (ph + 3 >= half) ClockTima(t);
	}
	else
	if ((t.tac & 0x04) &&
	    DivBit(static_cast<uint16_t>(old + tima_lead), TIMA_BIT[t.tac & 0x03]))
		ClockTima(t);
	// The serial clock sees the same falling edge (Gambatte hwtests
	// serial/*late_div_write*).
	static ACID_CONST int sdr = AcidKnob("ACID_SERDIV", 0);
	if (sdr && mem.serial_bits > 0 && mem.serial_guard == 0 && DivBit(old, SerialTap(mem)))
		SerialClockBit(mem);
	if (mem.apu)
	{
		const uint8_t abit = mem.double_speed ? 13 : 12;
		// ACID_ADVSW: switching out of double speed, the frame sequencer judges
		// the reset that many cycles ahead on one 2 MHz phase (Gambatte
		// PSG::divReset, lastUpdate_ & ds); negative = the other phase.
		static ACID_CONST int advsw = AcidKnob("ACID_ADVSW", 0);
		int ahead = 0;
		if (speed_switch && mem.double_speed && advsw)
			ahead = ((advsw > 0) == (mem.apu->apu_tick_parity != 0)) ? (advsw > 0 ? advsw : -advsw) : 0;
		if (DivBit(static_cast<uint16_t>(old - ApuDivLag(mem) + ahead), abit))
			ApuDivEvent(*mem.apu, mem.double_speed);
		mem.apu_div_lag   = (mem.double_speed && mem.apu->apu_tick_parity) ? 1 : 0;
		mem.apu_div_fresh = true;
	}
}

uint8_t TimerRead(const Timer &t, uint16_t addr)
{
	switch (addr)
	{
		case 0xFF04:
			return static_cast<uint8_t>(t.div_counter >> 8);
		case 0xFF05: return t.tima;
		case 0xFF06: return t.tma;
		case 0xFF07: return static_cast<uint8_t>(t.tac | 0xF8);
	}
	return 0xFF;
}

void TimerWrite(Timer &t, Memory &mem, uint16_t addr, uint8_t value)
{
	switch (addr)
	{
		case 0xFF04:
			// DIV reset — spurious TIMA tick + DIV-APU edge handled in
			// the shared helper.
			TimerResetDiv(t, mem);
			return;

		case 0xFF05:
			// Writing TIMA during the 4-cycle reload delay cancels the
			// pending reload + IRQ. A write landing on the reload cycle
			// itself is ignored — TMA wins.
			if (t.reload_just > 0) return;
			if (t.tima_overflow_pending) t.tima_overflow_pending = false;
			t.tima = value;
			return;

		case 0xFF06:
			t.tma = value;
			// TMA written on the reload cycle propagates into TIMA too.
			if (t.reload_just > 0) t.tima = value;
			return;

		case 0xFF07:
		{
			// Changing TAC can cause a spurious TIMA tick when the
			// multiplexer sees a 1 → 0 transition on the effective
			// "enabled && selected-bit" signal. We model that here.
			const bool old_bit    = (t.tac & 0x04) && DivBit(t.div_counter, TIMA_BIT[t.tac & 0x03]);
			t.tac                 = static_cast<uint8_t>(value & 0x07);
			const bool new_bit    = (t.tac & 0x04) && DivBit(t.div_counter, TIMA_BIT[t.tac & 0x03]);
			if (old_bit && !new_bit) ClockTima(t);
			return;
		}
	}
}

} // namespace SGB
