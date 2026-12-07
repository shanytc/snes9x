#ifndef DEBUGGER_HOOK_H
#define DEBUGGER_HOOK_H

#include <stdint.h>

extern bool g_debugger_attached;
extern bool g_debugger_check_rw;
extern bool g_debugger_heatmap_active;
// check_rw || heatmap_active: both CPUs run their hooked opcode copies while set.
extern bool g_debugger_mem_hooks;

// Recomputes g_debugger_mem_hooks and switches both CPUs' opcode copies to match.
void S9xDebuggerSyncMemHooks(void);

// attached || mem_hooks: S9xMainLoop then calls S9xDebuggerFrameStart once a
// frame, which re-arms DEBUGGER_STOP_FLAG and the hooked opcode tables.
extern bool g_debugger_active;
void S9xDebuggerFrameStart(void);

void S9xDebuggerOnSnesPreInstruction(void);
void S9xDebuggerOnGbPreInstruction(uint16_t pc, uint8_t opcode);

void S9xDebuggerOnSnesMemAccess(uint32_t addr24, uint8_t value, bool is_write);
void S9xDebuggerOnGbMemAccess(uint16_t addr, uint8_t value, bool is_write);

void S9xDebuggerOnEmulatorReset(void);

#endif
