/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

// Host stubs for the standalone sgb/ test binaries. The Super Game Boy Color
// compositor (BIOS mode only, never reached here) matches the SNES PPU's
// brightness LUT and per-line render state.

#include "../../snes9x.h"
#include "../../memmap.h"
#include "../../ppu.h"
#include "../../gfx.h"

uint8 mul_brightness[16][32] = {};

// The link save-state preview in sgb.cpp reads the SNES screen; there is none here.
S9X_MACHINE struct SGFX GFX;

void S9xApplyColorAdjustments (uint8 &, uint8 &, uint8 &, int) {}
void S9xApplyImageAdjustments (uint8 &, uint8 &, uint8 &, int) {}

void S9xGetLineRenderState (int, uint8 &brightness, uint16 &backdrop)
{
	brightness = 0;
	backdrop   = 0;
}

// No BIOS Manager here, so a seat on its own model boots without a boot ROM.
bool8 S9xGetGBBootROM (bool, std::vector<uint8> &out, std::string *)
{
	out.clear();
	return (FALSE);
}
