/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#ifndef _MEMDOMAINS_H_
#define _MEMDOMAINS_H_

#include "port.h"

// Named memory regions read and written without the side effects or bus
// timing a CPU access would have. The Lua memory API and the Hex Editor share
// them. Emulation thread only.

struct S9xMemDomain
{
	const char	*name;		// Lua's name: "bus", "wram", ...
	const char	*title;		// the Hex Editor's: "CPU Memory", "Work RAM", ...
	uint32		(*size) (void);	// 0: nothing there for this game
	uint8		(*read) (uint32);
	void		(*write) (uint32, uint8);	// nullptr: read-only
};

enum S9xMemSystem
{
	S9X_MEM_SNES,
	S9X_MEM_GB,
	S9X_MEM_SYSTEMS
};

const S9xMemDomain *S9xMemDomains (int system, int *count);
// The memory a Lua script addresses: the Game Boy's in a GB game, SGB BIOS or not.
bool S9xMemGameBoyMode (void);
// Whether the system runs now; the SGB BIOS runs both.
bool S9xMemSystemActive (int system);

// Frozen bytes are written back after every frame until unfrozen.
void S9xMemFreeze (int system, int domain, uint32 address, uint8 value);
void S9xMemUnfreeze (int system, int domain, uint32 address);
bool S9xMemIsFrozen (int system, int domain, uint32 address);
int S9xMemFrozenCount (void);
void S9xMemClearFreezes (void);
void S9xMemApplyFreezes (void);	// the frontend calls it after each emulated frame

#endif
