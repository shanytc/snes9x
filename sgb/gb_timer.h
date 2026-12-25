/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#ifndef _SGB_GB_TIMER_H_
#define _SGB_GB_TIMER_H_

#include <cstdint>

namespace SGB {

struct Memory;

// DIV at 0xFF04 increments at 16384 Hz.
// TIMA at 0xFF05 increments at a rate selected by TAC bits 1:0:
//   00 = 4096 Hz, 01 = 262144 Hz, 10 = 65536 Hz, 11 = 16384 Hz.
// TIMA overflow reloads from TMA (0xFF06) and raises Timer IRQ.
struct Timer
{
	uint16_t div_counter = 0;   // full 16-bit internal; 0xFF04 exposes the upper byte
	uint8_t  tima = 0;
	uint8_t  tma  = 0;
	uint8_t  tac  = 0;
	bool     tima_overflow_pending = false;  // 4-T-cycle delay before TMA reload
	int8_t   reload_delay = 0;               // T-cycles remaining until reload fires
	// Nonzero for the M-cycle in which the TMA reload just landed: TIMA
	// writes are ignored there and TMA writes propagate into TIMA.
	int8_t   reload_just  = 0;
};

void TimerReset(Timer &t);
void TimerStep(Timer &t, Memory &mem, int32_t tcycles);
// T-cycles from here with no reload, TIMA tick or DIV-APU edge.
int32_t TimerQuiet(const Timer &t, const Memory &mem);
uint8_t TimerRead(const Timer &t, uint16_t addr);
void    TimerWrite(Timer &t, Memory &mem, uint16_t addr, uint8_t value);

// Shared DIV reset used by the $FF04 write and the STOP instruction —
// fires the TIMA falling-edge quirk and the DIV-APU sequencer edge.
void TimerResetDiv(Timer &t, Memory &mem, int tima_lead = 0, bool speed_switch = false);
uint16_t TimerApuStepDist(const Timer &t, const Memory &mem);   // T-cycles to the next DIV-APU step

} // namespace SGB

#endif
