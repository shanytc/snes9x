/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

// The SM83 opcodes built a second time with the debugger's bus hook in every
// read and write, as lua_cpuops.cpp builds the 65816's. Only a core with a
// debugger attached runs them (Cpu::StepDebug), so the plain core has no checks.

#include <cstdint>
#include <cstdlib>
#include <string>

#include "gb_cpu.h"
#include "gb_knob.h"
#include "gb_memory.h"
#include "gb_ppu.h"
#include "gb_timer.h"

// All of it in the debugger's own section, apart from the plain core (gb_cpu.h).
#ifdef _MSC_VER
#pragma code_seg(".text$x_gbdebug")
#endif

namespace SGB {

DebugMemHook g_debug_mem_hook = nullptr;

// The plain bus accesses (gb_cpu.cpp) the copy's hooked ones end in.
uint8_t DebugPlainBusRead(CpuState &s, Memory &mem, uint16_t addr);
void    DebugPlainBusWrite(CpuState &s, Memory &mem, uint16_t addr, uint8_t v);

} // namespace SGB

// The copy gets a namespace of its own, so its inline helpers never stand in
// for the plain ones at link time. Every header it includes is already in.
// It must add no caller to a plain function that has just one: LTCG inlines
// those, and a second caller changes the plain core's code. So BusRead and
// BusWrite are thin hooks over the plain ones, and HALT and STOP (no bus
// access of their own) run in the plain Dispatch, their helpers stubbed here.
namespace SGB_Debug {
namespace SGB { using namespace ::SGB; }
#define SGB_OPS_HOOKED_BUS
#define MemHdmaHalt(...)      ((void) 0)
#define MemHdmaStopBlock(...) ((void) 0)
#define MemApuSpeedSlip(...)  ((void) 0)
#define PpuOnCpuStop(...)     ((void) 0)
#include "gb_ops.cpp"
#include "gb_ops_cb.cpp"
#undef MemHdmaHalt
#undef MemHdmaStopBlock
#undef MemApuSpeedSlip
#undef PpuOnCpuStop
#undef SGB_OPS_HOOKED_BUS

namespace SGB {

uint8_t BusRead(CpuState &s, Memory &mem, uint16_t addr)
{
	if (g_debug_mem_hook) g_debug_mem_hook(addr, 0, false);
	return DebugPlainBusRead(s, mem, addr);
}

void BusWrite(CpuState &s, Memory &mem, uint16_t addr, uint8_t v)
{
	if (g_debug_mem_hook) g_debug_mem_hook(addr, v, true);
	DebugPlainBusWrite(s, mem, addr, v);
}

} // namespace SGB
} // namespace SGB_Debug

namespace SGB {

void Dispatch(CpuState &s, Memory &mem, uint8_t op);   // the plain one (gb_ops.cpp)

uint8_t DebugFetchOp(CpuState &s, Memory &mem)
{
	return SGB_Debug::SGB::FetchOp(s, mem);
}

void DebugDispatch(CpuState &s, Memory &mem, uint8_t op)
{
	if (op == 0x10 || op == 0x76)   // STOP, HALT: see above
		Dispatch(s, mem, op);
	else
		SGB_Debug::SGB::Dispatch(s, mem, op);
}

void DebugBusWrite(CpuState &s, Memory &mem, uint16_t addr, uint8_t v)
{
	SGB_Debug::SGB::BusWrite(s, mem, addr, v);
}

} // namespace SGB
