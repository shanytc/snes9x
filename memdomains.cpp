/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

// Memory domains (see memdomains.h): moved here from the Lua memory API so the
// Hex Editor reads and writes memory the same way.

#include <cstring>
#include <map>
#include <tuple>

#include "snes9x.h"
#include "memdomains.h"
#include "memmap.h"
#include "ppu.h"
#include "apu/apu.h"
#include "sgb/sgb.h"
#include "cheats.h"

namespace
{

//------------------------------------------------------------------------------
// SNES

uint8 *SRAMPointer (uint32 address)
{
	int		block = (address & 0xffffff) >> MEMMAP_SHIFT;
	uint8	*p = Memory.Map[block];

	switch ((pint) p)
	{
		case CMemory::MAP_LOROM_SRAM:
		case CMemory::MAP_SA1RAM:
			return Memory.SRAM + ((((address & 0xff0000) >> 1) | (address & 0x7fff)) & Memory.SRAMMask);
		case CMemory::MAP_LOROM_SRAM_B:
			return Multi.sramB + ((((address & 0xff0000) >> 1) | (address & 0x7fff)) & Multi.sramMaskB);
		case CMemory::MAP_HIROM_SRAM:
		case CMemory::MAP_RONLY_SRAM:
			return Memory.SRAM + (((address & 0x7fff) - 0x6000 + ((address & 0x1f0000) >> 3)) & Memory.SRAMMask);
		case CMemory::MAP_BWRAM:
			return Memory.BWRAM + ((address & 0x7fff) - 0x6000);
		default:
			return nullptr;
	}
}

uint32 BusSize (void)	{ return 0x1000000; }

uint8 BusRead (uint32 address)
{
	address &= 0xffffff;
	uint8	*p = Memory.Map[address >> MEMMAP_SHIFT];
	if (p >= (uint8 *) CMemory::MAP_LAST)
		return p[address & 0xffff];

	// The DMA channels' registers are readable and kept in DMA[], not FillRAM;
	// reading them changes nothing.
	if ((pint) p == CMemory::MAP_CPU && (address & 0xff80) == 0x4300)
		return S9xGetCPU(address & 0xffff);
	if ((pint) p == CMemory::MAP_CPU || (pint) p == CMemory::MAP_PPU)
		return Memory.FillRAM[address & 0x7fff];	// the last value, not a live read

	if (uint8 *sram = SRAMPointer(address))
		return *sram;
	return OpenBus;
}

void BusWrite (uint32 address, uint8 value)
{
	address &= 0xffffff;
	uint8	*p = Memory.WriteMap[address >> MEMMAP_SHIFT];
	if (p >= (uint8 *) CMemory::MAP_LAST)
	{
		p[address & 0xffff] = value;
		return;
	}

	switch ((pint) p)
	{
		case CMemory::MAP_LOROM_SRAM:
		case CMemory::MAP_HIROM_SRAM:
		case CMemory::MAP_LOROM_SRAM_B:
		case CMemory::MAP_BWRAM:
			if (uint8 *sram = SRAMPointer(address))
			{
				*sram = value;
				CPU.SRAMModified = TRUE;
			}
			break;

		case CMemory::MAP_SA1RAM:
			Memory.SRAM[address & 0xffff] = value;
			break;

		default:
			break;	// ROM, I/O registers and coprocessors stay untouched
	}
}

uint32 WRAMSize (void)			{ return 0x20000; }
uint8 WRAMRead (uint32 a)		{ return Memory.RAM[a]; }
void WRAMWrite (uint32 a, uint8 v)	{ Memory.RAM[a] = v; }

uint32 SRAMSize (void)
{
	// A garbage header byte (Super FX hacks read $7FBD raw) mustn't reach past the buffer.
	if (!Memory.SRAMSize)
		return 0;
	return Memory.SRAMSize >= 9 ? (uint32) Memory.SRAM_SIZE : (1 << (Memory.SRAMSize + 3)) * 128;
}
uint8 SRAMRead (uint32 a)		{ return Memory.SRAM[a]; }
void SRAMWrite (uint32 a, uint8 v)
{
	Memory.SRAM[a] = v;
	CPU.SRAMModified = TRUE;
}

uint32 ROMSize (void)			{ return Memory.CalculatedSize; }
uint8 ROMRead (uint32 a)		{ return Memory.ROM[a]; }
void ROMWrite (uint32 a, uint8 v)	{ Memory.ROM[a] = v; }

uint32 VRAMSize (void)			{ return 0x10000; }
uint8 VRAMRead (uint32 a)		{ return Memory.VRAM[a]; }
void VRAMWrite (uint32 a, uint8 v)
{
	Memory.VRAM[a] = v;
	// As REGISTER_2118: drop every decoded tile this byte belongs to.
	IPPU.TileCached[TILE_2BIT][a >> 4] = FALSE;
	IPPU.TileCached[TILE_4BIT][a >> 5] = FALSE;
	IPPU.TileCached[TILE_8BIT][a >> 6] = FALSE;
	IPPU.TileCached[TILE_2BIT_EVEN][a >> 4] = FALSE;
	IPPU.TileCached[TILE_2BIT_EVEN][((a >> 4) - 1) & (MAX_2BIT_TILES - 1)] = FALSE;
	IPPU.TileCached[TILE_2BIT_ODD][a >> 4] = FALSE;
	IPPU.TileCached[TILE_2BIT_ODD][((a >> 4) - 1) & (MAX_2BIT_TILES - 1)] = FALSE;
	IPPU.TileCached[TILE_4BIT_EVEN][a >> 5] = FALSE;
	IPPU.TileCached[TILE_4BIT_EVEN][((a >> 5) - 1) & (MAX_4BIT_TILES - 1)] = FALSE;
	IPPU.TileCached[TILE_4BIT_ODD][a >> 5] = FALSE;
	IPPU.TileCached[TILE_4BIT_ODD][((a >> 5) - 1) & (MAX_4BIT_TILES - 1)] = FALSE;
}

uint32 OAMSize (void)			{ return 512 + 32; }
uint8 OAMRead (uint32 a)		{ return PPU.OAMData[a]; }
void OAMWrite (uint32 a, uint8 v)
{
	PPU.OAMData[a] = v;
	IPPU.OBJChanged = TRUE;

	// Keep PPU.OBJ, the decoded copy the renderer draws from, in step.
	if (a >= 512)
	{
		for (int i = 0; i < 4; i++)
		{
			struct SOBJ	*obj = &PPU.OBJ[(a & 0x1f) * 4 + i];
			obj->HPos = (obj->HPos & 0xff) | SignExtend[(v >> (i * 2)) & 1];
			obj->Size = v & (2 << (i * 2));
		}
		return;
	}

	struct SOBJ	*obj = &PPU.OBJ[a >> 2];
	uint8		*entry = &PPU.OAMData[a & ~3];
	obj->HPos = (obj->HPos & 0xff00) | entry[0];
	obj->VPos = entry[1];
	obj->Name = entry[2] | ((entry[3] & 1) << 8);
	obj->Palette = (entry[3] >> 1) & 7;
	obj->Priority = (entry[3] >> 4) & 3;
	obj->HFlip = (entry[3] >> 6) & 1;
	obj->VFlip = (entry[3] >> 7) & 1;
}

uint32 CGRAMSize (void)			{ return 512; }
uint8 CGRAMRead (uint32 a)		{ return (uint8) (PPU.CGDATA[a >> 1] >> ((a & 1) * 8)); }
void CGRAMWrite (uint32 a, uint8 v)
{
	int		index = a >> 1;
	uint16	color = PPU.CGDATA[index];
	color = (a & 1) ? ((color & 0x00ff) | ((v & 0x7f) << 8)) : ((color & 0xff00) | v);
	PPU.CGDATA[index] = color;

	// As REGISTER_2122: the renderer's own copy of the colour.
	uint8	r = IPPU.XB[color & 0x1f];
	uint8	g = IPPU.XB[(color >> 5) & 0x1f];
	uint8	b = IPPU.XB[(color >> 10) & 0x1f];
	S9xApplyColorAdjustments(r, g, b, 0x1f);
	IPPU.Red[index] = r;
	IPPU.Green[index] = g;
	IPPU.Blue[index] = b;
	IPPU.ScreenColors[index] = (uint16) BUILD_PIXEL(r, g, b);
	IPPU.ColorsChanged = TRUE;
}

uint32 ARAMSize (void)			{ return 0x10000; }
uint8 ARAMRead (uint32 a)		{ return S9xGetAPURAM()[a]; }
void ARAMWrite (uint32 a, uint8 v)	{ S9xGetAPURAM()[a] = v; }

const S9xMemDomain	snes_domains[] =
{
	{ "bus",	"CPU Memory",	BusSize,	BusRead,	BusWrite },
	{ "wram",	"Work RAM",	WRAMSize,	WRAMRead,	WRAMWrite },
	{ "sram",	"Save RAM",	SRAMSize,	SRAMRead,	SRAMWrite },
	{ "rom",	"PRG ROM",	ROMSize,	ROMRead,	ROMWrite },
	{ "vram",	"Video RAM",	VRAMSize,	VRAMRead,	VRAMWrite },
	{ "oam",	"Sprite RAM",	OAMSize,	OAMRead,	OAMWrite },
	{ "cgram",	"CG RAM",	CGRAMSize,	CGRAMRead,	CGRAMWrite },
	{ "aram",	"SPC RAM",	ARAMSize,	ARAMRead,	ARAMWrite }
};

//------------------------------------------------------------------------------
// Game Boy

uint32 GBBusSize (void)				{ return 0x10000; }
uint8 GBBusRead (uint32 a)			{ return S9xSGBCheatRead(a); }
void GBBusWrite (uint32 a, uint8 v)	{ S9xSGBCheatWrite(a, v); }

template <unsigned char *(*region) (unsigned int *)>
uint32 GBRegionSize (void)
{
	unsigned int	size = 0;
	return region(&size) ? size : 0;
}

template <unsigned char *(*region) (unsigned int *)>
uint8 GBRegionRead (uint32 a)
{
	unsigned int	size = 0;
	unsigned char	*p = region(&size);
	return p && a < size ? p[a] : 0;
}

template <unsigned char *(*region) (unsigned int *)>
void GBRegionWrite (uint32 a, uint8 v)
{
	unsigned int	size = 0;
	unsigned char	*p = region(&size);
	if (p && a < size)
		p[a] = v;
}

uint32 GBROMSize (void)
{
	unsigned int	size = 0;
	return S9xSGBCheatROMPtr(&size) ? size : 0;
}
uint8 GBROMRead (uint32 a)
{
	unsigned int	size = 0;
	const unsigned char	*p = S9xSGBCheatROMPtr(&size);
	return p && a < size ? p[a] : 0;
}

uint32 GBVRAMSize (void)		{ return S9xSGBGetVRAM() ? 0x4000 : 0; }
uint8 GBVRAMRead (uint32 a)		{ return S9xSGBGetVRAM()[a]; }
uint32 GBOAMSize (void)			{ return S9xSGBGetOAM() ? 0xa0 : 0; }
uint8 GBOAMRead (uint32 a)		{ return S9xSGBGetOAM()[a]; }

const S9xMemDomain	gb_domains[] =
{
	{ "bus",	"CPU Memory",	GBBusSize,	GBBusRead,	GBBusWrite },
	{ "wram",	"Work RAM",	GBRegionSize<S9xSGBCheatWRAMPtr>,	GBRegionRead<S9xSGBCheatWRAMPtr>,	GBRegionWrite<S9xSGBCheatWRAMPtr> },
	{ "sram",	"Save RAM",	GBRegionSize<S9xSGBCheatSRAMPtr>,	GBRegionRead<S9xSGBCheatSRAMPtr>,	GBRegionWrite<S9xSGBCheatSRAMPtr> },
	{ "hram",	"High RAM",	GBRegionSize<S9xSGBCheatHRAMPtr>,	GBRegionRead<S9xSGBCheatHRAMPtr>,	GBRegionWrite<S9xSGBCheatHRAMPtr> },
	{ "rom",	"PRG ROM",	GBROMSize,	GBROMRead,	nullptr },
	{ "vram",	"Video RAM",	GBVRAMSize,	GBVRAMRead,	nullptr },
	{ "oam",	"Sprite RAM",	GBOAMSize,	GBOAMRead,	nullptr }
};


// (system, domain, address) -> value; looked up for every byte the Hex Editor draws.
typedef std::tuple<int, int, uint32>	FrozenKey;
std::map<FrozenKey, uint8>	frozen;

}	// namespace

const S9xMemDomain *S9xMemDomains (int system, int *count)
{
	if (system == S9X_MEM_GB)
	{
		*count = (int) (sizeof(gb_domains) / sizeof(gb_domains[0]));
		return gb_domains;
	}
	*count = (int) (sizeof(snes_domains) / sizeof(snes_domains[0]));
	return snes_domains;
}

bool S9xMemGameBoyMode (void)
{
	// As the cheat engine: with or without the SGB BIOS, a GB game's memory.
	return Settings.SuperGameBoy || Settings.SGB_BIOSModeActive;
}

bool S9xMemSystemActive (int system)
{
	if (system == S9X_MEM_GB)
		return Settings.SuperGameBoy || Settings.SGB_BIOSModeActive;
	return !Settings.SuperGameBoy || Settings.SGB_BIOSModeActive;
}

void S9xMemFreeze (int system, int domain, uint32 address, uint8 value)
{
	frozen[FrozenKey(system, domain, address)] = value;
}

void S9xMemUnfreeze (int system, int domain, uint32 address)
{
	frozen.erase(FrozenKey(system, domain, address));
}

bool S9xMemIsFrozen (int system, int domain, uint32 address)
{
	return !frozen.empty() && frozen.count(FrozenKey(system, domain, address)) != 0;
}

int S9xMemFrozenCount (void)
{
	return (int) frozen.size();
}

void S9xMemClearFreezes (void)
{
	frozen.clear();
}

void S9xMemApplyFreezes (void)
{
	for (auto &f : frozen)
	{
		const int	system = std::get<0>(f.first), domain = std::get<1>(f.first);
		const uint32	address = std::get<2>(f.first);
		int	count = 0;
		const S9xMemDomain	*domains = S9xMemDomains(system, &count);
		if (!S9xMemSystemActive(system) || domain < 0 || domain >= count)
			continue;
		const S9xMemDomain	&d = domains[domain];
		if (d.write && address < d.size())
			d.write(address, f.second);
	}
}

//------------------------------------------------------------------------------
// The Hex Editor's cheats and watches

namespace
{

// Where one byte sits in the cheat search's memory; -1: elsewhere.
int CheatFlatOf (int system, const S9xMemDomain *d, uint32 at)
{
	const bool gb = system == S9X_MEM_GB;
	if (gb != S9xCheatsGBMode())	// the cheats are the other system's (SGB BIOS: the GB game's)
		return -1;
	int flat = -1;
	if (!strcmp(d->name, "wram"))
		flat = (int) at;
	else if (!strcmp(d->name, "sram"))
		flat = 0x20000 + (int) at;
	else if (gb && !strcmp(d->name, "hram"))
		flat = 0x30000 + (int) at;
	else if (!strcmp(d->name, "bus"))
	{
		if (gb)
			flat = S9xCheatGBToFlat(at);
		else if ((at >> 16) == 0x7E || (at >> 16) == 0x7F)
			flat = (int) (at - 0x7E0000);
		else if (!(at & 0x400000) && (at & 0xFFFF) < 0x2000)	// WRAM's low mirror
			flat = (int) (at & 0x1FFF);
	}
	if (flat < 0)
		return -1;
	if (flat < 0x20000)
		return flat < (int) Cheat.ram_size ? flat : -1;
	if (flat < 0x30000)
		return flat - 0x20000 < (int) Cheat.sram_size ? flat : -1;
	return flat - 0x30000 < (int) Cheat.iram_size ? flat : -1;
}

}	// namespace

int S9xMemCheatFlat (int system, const S9xMemDomain *domain, uint32 address, int size)
{
	if (!domain || Settings.StopEmulation)
		return -1;
	const int flat = CheatFlatOf(system, domain, address);
	for (int i = 1; i < size && flat >= 0; i++)
		if (CheatFlatOf(system, domain, address + i) != flat + i)
			return -1;
	return flat;
}

bool S9xMemCheatAddress (int system, const S9xMemDomain *domain, uint32 address, int size, uint32 *cheat)
{
	if (!domain || Settings.StopEmulation)
		return false;
	if (system == S9X_MEM_SNES && !S9xCheatsGBMode() && !strcmp(domain->name, "bus"))
	{
		*cheat = address;	// any S-CPU address, ROM included
		return (address & 0xFFFF) + size <= 0x10000;
	}
	const int flat = S9xMemCheatFlat(system, domain, address, size);
	if (flat < 0)
		return false;
	*cheat = S9xCheatFlatToAddress(flat);
	return true;
}
