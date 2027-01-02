/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "gb_knob.h"
#include "sgb.h"

#include "../snes9x.h"   // Settings.SGB_BIOSModeActive + S9xMessage
#include "../memmap.h"   // Memory.VRAM (BG1 tilemap zero at handoff)
#include "../ppu.h"      // PPU.OAMData (sprite zero at handoff)
                          // (used for the border-capture diagnostic OSD,
                          // matching the pattern dropped in bd2a5479).
#include "../gfx.h"      // mul_brightness + the per-line render state the
                          // Super Game Boy Color compositor matches against
#include "../messages.h" // S9X_INFO / S9X_ROM_INFO type tags.

#include "gb_cpu.h"
#include "gb_memory.h"
#include "gb_ppu.h"
#include "gb_apu.h"
#include "gb_timer.h"
#include "gb_joypad.h"
#include "gb_serial.h"
#include "gb_infrared.h"
#include "gb_kisslink.h"
#include "gb_tvremote.h"
#include "gb_irpet.h"
#include "gb_barcodeboy.h"
#include "gb_bardigun.h"
#include "gb_mobile.h"
#include "gb_printer.h"
#include "gb_cart.h"
#include "sgb_packet.h"
#include "sgb_state.h"
#include "gb_patches.h"
#include "sgbc_patches.h"
#include "sgbc.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstddef>
#include <cstdlib>
#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace SGB {

// Embedded SGB1 / SGB2 GB-side boot ROMs. These are the authentic boot ROMs
// that scroll the Nintendo logo AND produce the 5-packet header handshake
// ($F1/$F3/$F5/$F7/$F9 command bytes + cart header bytes) that the SGB BIOS
// on the SNES side waits for to unblock its splash screen.
//
// Source: LIJI32/SameBoy (https://github.com/LIJI32/SameBoy), Expat (MIT)
// license — copyright (c) 2015-2026 Lior Halphon. Routed via Mesen2
// (https://github.com/SourMesen/Mesen2 — Core/Gameboy/GbBootRom.h), which
// embeds the same SameBoy bytes with a short delay loop at the handoff so
// Tetris DX's SGB border doesn't get skipped. Full license text shipped
// alongside this file as sgb/SAMEBOY-LICENSE.txt.
static const uint8_t kSgbBootRom[256] = {
    0x31, 0xFE, 0xFF, 0x21, 0x00, 0x80, 0x22, 0xCB, 0x6C, 0x28, 0xFB, 0x3E,
    0x80, 0xE0, 0x26, 0xE0, 0x11, 0x3E, 0xF3, 0xE0, 0x12, 0xE0, 0x25, 0x3E,
    0x77, 0xE0, 0x24, 0x3E, 0x00, 0xE0, 0x47, 0x11, 0x04, 0x01, 0x21, 0x10,
    0x80, 0x1A, 0x47, 0xCD, 0xC9, 0x00, 0xCD, 0xC9, 0x00, 0x13, 0x7B, 0xEE,
    0x34, 0x20, 0xF2, 0x11, 0xEA, 0x00, 0x0E, 0x08, 0x1A, 0x13, 0x22, 0x23,
    0x0D, 0x20, 0xF9, 0x3E, 0x19, 0xEA, 0x10, 0x99, 0x21, 0x2F, 0x99, 0x0E,
    0x0C, 0x3D, 0x28, 0x08, 0x32, 0x0D, 0x20, 0xF9, 0x2E, 0x0F, 0x18, 0xF5,
    0x3E, 0x91, 0xE0, 0x40, 0x3E, 0xF1, 0xE0, 0x80, 0x21, 0x04, 0x01, 0xAF,
    0x4F, 0xAF, 0xE2, 0x3E, 0x30, 0xE2, 0xF0, 0x80, 0xCD, 0xB7, 0x00, 0xE5,
    0x06, 0x0E, 0x16, 0x00, 0xCD, 0xAD, 0x00, 0x82, 0x57, 0x05, 0x20, 0xF8,
    0xCD, 0xB7, 0x00, 0xE1, 0x06, 0x0E, 0xCD, 0xAD, 0x00, 0xCD, 0xB7, 0x00,
    0x05, 0x20, 0xF7, 0x3E, 0x20, 0xE2, 0x3E, 0x30, 0xE2, 0xF0, 0x80, 0xC6,
    0x02, 0xE0, 0x80, 0x3E, 0x58, 0xBD, 0x20, 0xC9, 0x0E, 0x13, 0x3E, 0xC1,
    0xE2, 0x0C, 0x3E, 0x07, 0xE2, 0x3E, 0xFC, 0xE0, 0x47, 0x3E, 0x01, 0x21,
    0x60, 0xC0, 0xC3, 0xF2, 0x00, 0x3E, 0x4F, 0xBD, 0x38, 0x02, 0x2A, 0xC9,
    0x23, 0xAF, 0xC9, 0x5F, 0x16, 0x08, 0x3E, 0x10, 0xCB, 0x1B, 0x38, 0x01,
    0x87, 0xE2, 0x3E, 0x30, 0xE2, 0x15, 0xC8, 0x18, 0xF1, 0x3E, 0x04, 0x0E,
    0x00, 0xCB, 0x20, 0xF5, 0xCB, 0x11, 0xF1, 0xCB, 0x11, 0x3D, 0x20, 0xF5,
    0x79, 0x22, 0x23, 0x22, 0x23, 0xC9, 0xE5, 0x21, 0x0F, 0xFF, 0xCB, 0x86,
    0xCB, 0x46, 0x28, 0xFC, 0xE1, 0xC9, 0x3C, 0x42, 0xB9, 0xA5, 0xB9, 0xA5,
    0x42, 0x3C, 0x16, 0xE1, 0x1E, 0xAA, 0x1B, 0x14, 0x15, 0x20, 0xFB, 0x5A,
    0xEE, 0x00, 0xE0, 0x50
};

static const uint8_t kSgb2BootRom[256] = {
    0x31, 0xFE, 0xFF, 0x21, 0x00, 0x80, 0x22, 0xCB, 0x6C, 0x28, 0xFB, 0x3E,
    0x80, 0xE0, 0x26, 0xE0, 0x11, 0x3E, 0xF3, 0xE0, 0x12, 0xE0, 0x25, 0x3E,
    0x77, 0xE0, 0x24, 0x3E, 0x00, 0xE0, 0x47, 0x11, 0x04, 0x01, 0x21, 0x10,
    0x80, 0x1A, 0x47, 0xCD, 0xC9, 0x00, 0xCD, 0xC9, 0x00, 0x13, 0x7B, 0xEE,
    0x34, 0x20, 0xF2, 0x11, 0xEA, 0x00, 0x0E, 0x08, 0x1A, 0x13, 0x22, 0x23,
    0x0D, 0x20, 0xF9, 0x3E, 0x19, 0xEA, 0x10, 0x99, 0x21, 0x2F, 0x99, 0x0E,
    0x0C, 0x3D, 0x28, 0x08, 0x32, 0x0D, 0x20, 0xF9, 0x2E, 0x0F, 0x18, 0xF5,
    0x3E, 0x91, 0xE0, 0x40, 0x3E, 0xF1, 0xE0, 0x80, 0x21, 0x04, 0x01, 0xAF,
    0x4F, 0xAF, 0xE2, 0x3E, 0x30, 0xE2, 0xF0, 0x80, 0xCD, 0xB7, 0x00, 0xE5,
    0x06, 0x0E, 0x16, 0x00, 0xCD, 0xAD, 0x00, 0x82, 0x57, 0x05, 0x20, 0xF8,
    0xCD, 0xB7, 0x00, 0xE1, 0x06, 0x0E, 0xCD, 0xAD, 0x00, 0xCD, 0xB7, 0x00,
    0x05, 0x20, 0xF7, 0x3E, 0x20, 0xE2, 0x3E, 0x30, 0xE2, 0xF0, 0x80, 0xC6,
    0x02, 0xE0, 0x80, 0x3E, 0x58, 0xBD, 0x20, 0xC9, 0x0E, 0x13, 0x3E, 0xC1,
    0xE2, 0x0C, 0x3E, 0x07, 0xE2, 0x3E, 0xFC, 0xE0, 0x47, 0x3E, 0xFF, 0x21,
    0x60, 0xC0, 0xC3, 0xF2, 0x00, 0x3E, 0x4F, 0xBD, 0x38, 0x02, 0x2A, 0xC9,
    0x23, 0xAF, 0xC9, 0x5F, 0x16, 0x08, 0x3E, 0x10, 0xCB, 0x1B, 0x38, 0x01,
    0x87, 0xE2, 0x3E, 0x30, 0xE2, 0x15, 0xC8, 0x18, 0xF1, 0x3E, 0x04, 0x0E,
    0x00, 0xCB, 0x20, 0xF5, 0xCB, 0x11, 0xF1, 0xCB, 0x11, 0x3D, 0x20, 0xF5,
    0x79, 0x22, 0x23, 0x22, 0x23, 0xC9, 0xE5, 0x21, 0x0F, 0xFF, 0xCB, 0x86,
    0xCB, 0x46, 0x28, 0xFC, 0xE1, 0xC9, 0x3C, 0x42, 0xB9, 0xA5, 0xB9, 0xA5,
    0x42, 0x3C, 0x16, 0xE1, 0x1E, 0xAA, 0x1B, 0x14, 0x15, 0x20, 0xFB, 0x5A,
    0xEE, 0x00, 0xE0, 0x50
};

// DMG-compat colorization the CGB boot ROM performs for mono carts: licensee
// gate, title checksum, then one of its palette combinations. Tables from the
// same SameBoy source as the boot ROMs above (BootROMs/cgb_boot.asm).
static const uint8_t kCgbCompatChecksums[94] = {
	0x00, 0x88, 0x16, 0x36, 0xD1, 0xDB, 0xF2, 0x3C, 0x8C, 0x92, 0x3D, 0x5C, 0x58, 0xC9,
	0x3E, 0x70, 0x1D, 0x59, 0x69, 0x19, 0x35, 0xA8, 0x14, 0xAA, 0x75, 0x95, 0x99, 0x34,
	0x6F, 0x15, 0xFF, 0x97, 0x4B, 0x90, 0x17, 0x10, 0x39, 0xF7, 0xF6, 0xA2, 0x49, 0x4E,
	0x43, 0x68, 0xE0, 0x8B, 0xF0, 0xCE, 0x0C, 0x29, 0xE8, 0xB7, 0x86, 0x9A, 0x52, 0x01,
	0x9D, 0x71, 0x9C, 0xBD, 0x5D, 0x6D, 0x67, 0x3F, 0x6B, 0xB3, 0x46, 0x28, 0xA5, 0xC6,
	0xD3, 0x27, 0x61, 0x18, 0x66, 0x6A, 0xBF, 0x0D, 0xF4, 0xB3, 0x46, 0x28, 0xA5, 0xC6,
	0xD3, 0x27, 0x61, 0x18, 0x66, 0x6A, 0xBF, 0x0D, 0xF4, 0xB3
};
static const char kCgbCompat4thLetters[] = "BEFAARBEKEK R-URAR INAILICE R";
static const uint8_t kCgbCompatComboIdx[94] = {
	 0,  4,  5, 35, 34,  3, 31, 15, 10,  5, 19, 36,  7, 37,
	30, 44, 21, 32, 31, 20,  5, 33, 13, 14,  5, 29,  5, 18,
	 9,  3,  2, 26, 25, 25, 41, 42, 26, 45, 42, 45, 36, 38,
	26, 42, 30, 41, 34, 34,  5, 42,  6,  5, 33, 25, 42, 42,
	40,  2, 16, 25, 42, 42,  5,  0, 39, 36, 22, 25,  6, 32,
	12, 36, 11, 39, 18, 39, 24, 31, 50, 17, 46,  6, 27,  0,
	47, 41, 41,  0,  0, 19, 34, 23, 18, 29
};
static const uint8_t kCgbCompatCombos[51][3] = {
	{ 32, 32,232}, {144,144,144}, {160,160,160}, {192,192,192}, { 72, 72, 72}, {  0,  0,  0},
	{216,216,216}, { 40, 40, 40}, { 96, 96, 96}, {208,208,208}, {128, 64, 64}, { 32,224,224},
	{ 32, 16, 16}, { 24, 32, 32}, { 32,232,232}, {224, 32,224}, { 16,136, 16}, {128,128, 64},
	{ 32, 32, 56}, { 32, 32,144}, { 32, 32,160}, {152,152, 72}, { 30, 30, 88}, {136,136, 16},
	{ 32, 32, 16}, { 32, 32, 24}, {224,224,  0}, { 24, 24,  0}, {  0,  0,  8}, {144,176,144},
	{160,176,160}, {192,176,192}, {128,176, 64}, {136, 32,104}, {222,  0,112}, {222, 32,120},
	{152,182, 72}, {128,224, 80}, { 32,184,224}, {136,176, 16}, { 32,  0, 16}, { 32,224, 24},
	{224, 24,  0}, { 24,224, 32}, {168,224, 32}, { 24,224,  0}, {200, 24,224}, {  0,224, 64},
	{ 32, 24,224}, {224, 24, 48}, { 32,224,232},
};
static const uint16_t kCgbCompatPalettes[128] = {
	0x7FFF, 0x32BF, 0x00D0, 0x0000, 0x639F, 0x4279, 0x15B0, 0x04CB,
	0x7FFF, 0x6E31, 0x454A, 0x0000, 0x7FFF, 0x1BEF, 0x0200, 0x0000,
	0x7FFF, 0x421F, 0x1CF2, 0x0000, 0x7FFF, 0x5294, 0x294A, 0x0000,
	0x7FFF, 0x03FF, 0x012F, 0x0000, 0x7FFF, 0x03EF, 0x01D6, 0x0000,
	0x7FFF, 0x42B5, 0x3DC8, 0x0000, 0x7E74, 0x03FF, 0x0180, 0x0000,
	0x67FF, 0x77AC, 0x1A13, 0x2D6B, 0x7ED6, 0x4BFF, 0x2175, 0x0000,
	0x53FF, 0x4A5F, 0x7E52, 0x0000, 0x4FFF, 0x7ED2, 0x3A4C, 0x1CE0,
	0x03ED, 0x7FFF, 0x255F, 0x0000, 0x036A, 0x021F, 0x03FF, 0x7FFF,
	0x7FFF, 0x01DF, 0x0112, 0x0000, 0x231F, 0x035F, 0x00F2, 0x0009,
	0x7FFF, 0x03EA, 0x011F, 0x0000, 0x299F, 0x001A, 0x000C, 0x0000,
	0x7FFF, 0x027F, 0x001F, 0x0000, 0x7FFF, 0x03E0, 0x0206, 0x0120,
	0x7FFF, 0x7EEB, 0x001F, 0x7C00, 0x7FFF, 0x3FFF, 0x7E00, 0x001F,
	0x7FFF, 0x03FF, 0x001F, 0x0000, 0x03FF, 0x001F, 0x000C, 0x0000,
	0x7FFF, 0x033F, 0x0193, 0x0000, 0x0000, 0x4200, 0x037F, 0x7FFF,
	0x7FFF, 0x7E8C, 0x7C00, 0x0000, 0x7FFF, 0x1BEF, 0x6180, 0x0000,
	0x7FFF, 0x7FEA, 0x7D5F, 0x0000, 0x4778, 0x3290, 0x1D87, 0x0861
};

// The Color boot ROM's licensee check on a mono cart takes a few cycles more
// or less by the branch it leaves through, and DIV at hand-off follows
// (measured on the boot ROM; mooneye boot_div-cgbABCDE has the $33 header).
// Cycles against a cart with a plain old licensee code. A Nintendo cart goes
// on to the title lookup, which is not modelled here.
static int CgbCompatBootDivSkew(const uint8_t *rom, size_t size)
{
	if (size < 0x150 || rom[0x14B] != 0x33) return 0;
	if (rom[0x144] != '0') return -4;
	return rom[0x145] != '1' ? 32 : 0;
}

// Pick the boot ROM's palette combination for a mono cart: OBJ0/OBJ1/BG as
// byte offsets into kCgbCompatPalettes. Non-Nintendo carts get combination 0.
static const uint8_t *CgbCompatCombo(const uint8_t *rom, size_t size)
{
	uint8_t pick = 0;
	const bool nintendo = size >= 0x150 &&
		(rom[0x14B] == 0x01 ||
		 (rom[0x14B] == 0x33 && rom[0x144] == '0' && rom[0x145] == '1'));
	if (nintendo)
	{
		uint8_t sum = 0;
		for (int i = 0x134; i <= 0x143; ++i) sum = static_cast<uint8_t>(sum + rom[i]);
		for (int i = 0; i < 94; ++i)
		{
			if (kCgbCompatChecksums[i] != sum) continue;
			if (i >= 65 && rom[0x137] != (uint8_t) kCgbCompat4thLetters[i - 65]) continue;
			pick = kCgbCompatComboIdx[i];
			break;
		}
	}
	return kCgbCompatCombos[pick];
}

// Leave the PPU the way the CGB boot ROM leaves it for a mono cart: every BG
// palette whitened, then BG0 / OBJ0 / OBJ1 from the picked combination, the
// palette-select registers where the boot ROM's writes park them, and KEY0's
// compatibility bit. The game-write flag stays clear.
static void InstallCgbCompatPalettes(Ppu &ppu, Memory &mem, const uint8_t co[3])
{
	for (int i = 0; i < 64; i += 2)
	{
		ppu.bg_pal[i]     = 0xFF;
		ppu.bg_pal[i + 1] = 0x7F;
	}
	// BG index wraps over the 64-byte whitening back to 0 then advances 8;
	// OBJ advances 16.
	ppu.bcps = 0x88;
	ppu.ocps = 0x90;
	mem.key0 = 0x04;
	uint8_t *dst[3] = { ppu.obj_pal, ppu.obj_pal + 8, ppu.bg_pal };
	for (int s = 0; s < 3; ++s)
		for (int k = 0; k < 4; ++k)
		{
			const uint16_t c = kCgbCompatPalettes[co[s] / 2 + k];
			dst[s][k * 2]     = static_cast<uint8_t>(c & 0xFF);
			dst[s][k * 2 + 1] = static_cast<uint8_t>(c >> 8);
		}
}

// Super Game Boy Color header marker, stamped into $014A (the destination
// code, which nothing else reads). The SGB boot ROM ships the header to the
// SNES, and the patched BIOS keys its pane only when it sees this.
static const uint8_t kSgbcHeaderMarker = 0x43;   // 'C'

// The keys the patched BIOS paints GB shades 1-3 of the pane in (CGRAM
// entries 1-3 of palettes 0-3; entry 0, the shared backdrop, stays the
// cart's). R31 B31 with G 0/8/16 keeps them apart through the brightness LUT
// except near black, where nothing is visible anyway.
static const uint16_t kSgbcKey[3] = { 0x7C1F, 0x7D1F, 0x7E1F };

struct Emulator::Impl
{
	Cpu         cpu;
	Memory      mem;
	Ppu         ppu;
	Apu         apu;
	Timer       timer;
	Joypad      joypad;
	uint16_t    joypad_traced = 0xFFFF;   // last pad mask written to the trace
	Serial      serial;
	Cart        cart;
	PacketState sgb_pkt;
	SgbState    sgb_state;

	// CGB double-speed CPU-vs-PPU clock ledger. ds_extra is the CPU's
	// accumulated extra T-cycle budget from double-speed dots; it must
	// persist across RunCycles calls — re-deriving it from
	// cpu.t_cycles - ppu.t_cycles each call forgives whatever lag
	// (<= kMaxOpcodeTCycles) the CPU ended the previous call with, which
	// bleeds ~2% of CPU throughput in double-speed and desyncs
	// cycle-counted raster loops (Demotronic's mid-scanline SCY waves).
	// -1 = re-derive at next RunCycles (fresh reset / savestate load).
	// apu_ds_rem is the odd-cycle carry of the CPU→APU clock halving in
	// double-speed, persisted for the same reason. Neither is serialized;
	// both re-derive after load.
	int64_t     ds_extra   = -1;
	int32_t     apu_ds_rem = 0;
	double      drc_integ  = 0.0;

	// RunCycles absolute cycle credit (see the loop comment) — lets an
	// instruction's overshoot carry into the next call. Reset to the
	// PPU clock on Reset/StateLoad.
	int64_t     run_target = 0;

	// Last P1 select bits seen by the BIOS-less MLT_REQ rotation edge.
	uint8_t     mlt_prev_sel = 0x30;

	// 256×224 composite staging buffer — heap-resident to keep a
	// ~112 KB allocation off the stack of whatever thread drives
	// S9xMainLoop (snes9x's per-thread stacks aren't always large).
	uint16_t    composite[SGB_BORDER_W * SGB_BORDER_H];

	RunMode     run_mode  = RunMode::SGB;
	FrameBuffer fb{};
	bool        has_rom   = false;
	bool        cgb_mode  = false;
	int         cgb_override = -1;   // -1 auto, 0 force DMG, 1 force CGB
	// Super Game Boy Color: the Color core kept on under the SGB2 BIOS.
	bool        sgbc = false;
	// PrepareSgbcCart: the file's bytes before the in-memory edits (hashes
	// read these), the compatibility-palette pick made from them, and the
	// per-game patch that applied.
	std::vector<uint8_t> sgbc_pristine;
	const uint8_t *sgbc_compat_combo = nullptr;
	char        sgbc_patch_name[96] = {};
	char        sgb_patch_name[96] = {};   // PrepareBiosCart's compatibility edit
	// The file's bytes before a gb_patches.cpp row went in, for the hashes.
	std::vector<uint8_t> gb_pristine;
	bool        sgb_bios_cart = false;   // PrepareBiosCart ran: an SGB BIOS runs this cart
	bool        link_rows[2] = {};       // link-cable rows in the cart: every model, SGB BIOS
	bool        sgbc_table = true;
	uint32_t    sgbc_quirks = 0;   // SGBC_QUIRK_* from the cart's table row

	// Whether this instance runs BIOS-mode semantics. -1 follows the app
	// session (Settings.SGB_BIOSModeActive); private cores pin 0 so a
	// headless tool stays BIOS-less under a BIOS-mode session.
	int         host_bios_mode = -1;
	bool BiosMode() const
	{
		return host_bios_mode < 0 ? Settings.SGB_BIOSModeActive != FALSE
		                          : host_bios_mode != 0;
	}

	// Same shape for the NRx2 zombie-glitch clamp (see Apu::suppress_nrx2_glitch).
	int         host_nrx_glitch = -1;
	bool SuppressNrxGlitches() const
	{
		return host_nrx_glitch < 0 ? Settings.GBSuppressNRxGlitches != FALSE
		                           : host_nrx_glitch != 0;
	}

	// And for the chip revision (Settings.GBCgbRevision / GBDmgRevision).
	int         host_rev_cgb = -1;
	int         host_rev_dmg = -1;
	// CGB revision: 0 = CPU CGB E, 1 = CPU CGB C, 2 = CPU CGB D.
	int CgbRev() const
	{
		return host_rev_cgb < 0 ? Settings.GBCgbRevision : host_rev_cgb;
	}
	bool RevCgbC() const { return CgbRev() == 1; }
	bool RevCgbD() const { return CgbRev() == 2; }
	bool RevDmg08() const
	{
		return host_rev_dmg < 0 ? Settings.GBDmgRevision == 1 : host_rev_dmg != 0;
	}

	// And for Settings.Mute, which the audio drift controller keys on.
	int         host_mute = -1;
	bool Muted() const
	{
		return host_mute < 0 ? Settings.Mute != FALSE : host_mute != 0;
	}

	// Completed CGB frame for the Super Game Boy Color pane. Under the SGB
	// BIOS the GB is slaved per-opcode rather than frame-locked, so reading
	// color_fb live hands the compositor a half-drawn frame; latch it at the
	// GB's VBlank.
	uint16_t    cgb_overlay_fb[GB_SCREEN_WIDTH * GB_SCREEN_HEIGHT] = {};
	bool        cgb_overlay_valid = false;
	uint8_t     cgb_overlay_bgp  = 0;   // BGP/LCDC as of that snapshot
	uint8_t     cgb_overlay_lcdc = 0;
	uint8_t     cgb_overlay_obp0 = 0, cgb_overlay_obp1 = 0;
	uint8_t     cgb_overlay_ly = 0;
	// DMG_BLANK judged on the whole drawn frame: a cart that lifts its blank
	// mid-frame leaves the pane half-painted for one frame otherwise.
	bool        cgb_overlay_blank_any = false, cgb_blank_run = false;

	// BIOS-mode MASK_EN: bios_mask_pane is a ROLLING copy of the last
	// unmasked pane — captured before the mask, because at mask time the
	// pane can already hold TRN payload (what a freeze must not show);
	// bios_mask_under tracks the underlying masked-era pane, so the cover
	// can outlive the cancel until the BIOS's refresh shows fresh content.
	uint16_t    bios_mask_pane[GB_SCREEN_WIDTH * GB_SCREEN_HEIGHT] = {};
	uint16_t    bios_mask_under[GB_SCREEN_WIDTH * GB_SCREEN_HEIGHT] = {};
	bool        bios_mask_valid = false;
	bool        bios_mask_roll  = false;  // bios_mask_pane holds a rolling pre-mask copy
	uint8_t     bios_mask_mode  = 0;   // last non-cancel mode covered with
	bool        sgbc_dmg_blank  = false;  // the Color compositor painted a DMG_BLANK pane

	// Toggle Backdrop under the BIOS: the last GB frames (pixels as sent to the
	// SNES, and their layers), newest at backdrop_head, to find the one the pane shows.
	static constexpr int kBackdropFrames = 4;
	uint8_t     backdrop_fb[kBackdropFrames][GB_SCREEN_WIDTH * GB_SCREEN_HEIGHT] = {};
	uint8_t     backdrop_layer[kBackdropFrames][GB_SCREEN_WIDTH * GB_SCREEN_HEIGHT] = {};
	int         backdrop_head = 0, backdrop_count = 0;
	// The checker squares in the last frame drawn, for screenshots: GB-pane pixels at
	// shot_x/shot_y in GFX.Screen.
	uint8_t     shot_checker[GB_SCREEN_WIDTH * GB_SCREEN_HEIGHT] = {};
	int         shot_x = 0, shot_y = 0;
	bool        shot_valid = false;

	// The cart has finished its power-on SGB setup: it sent the MASK_EN
	// cancel that says its border and palettes are in place. Protocol, not
	// wall clock — the frontend checkpoints on this rather than guessing
	// with a frame count, which lands wherever the game next goes quiet.
	bool        boot_setup_done = false;

	// The SGB BIOS normally forces CGB off (a real SGB boots CGB carts as DMG);
	// Super Game Boy Color keeps color hardware on underneath it.
	bool CgbActive() const
	{
		return cgb_mode && (!BiosMode() || sgbc);
	}

	// Super Game Boy Color at the boot ROM's handoff: the SGB boot ROM leaves
	// DMG-style registers, so hand the cart what a Color would — the CGB
	// signature, and for a mono cart the compatibility registers and the
	// boot ROM's palettes for it.
	void SgbcHandoff()
	{
		CpuState &cs = cpu.State();
		const bool compat = dmg_compat_cgb;
		cs.r.af = 0x1180;
		cs.r.bc = 0x0000;
		cs.r.de = compat ? 0x0008 : 0xFF56;
		cs.r.hl = compat ? 0x007C : 0x000D;
		if (compat)
		{
			ppu.dmg_compat = true;
			const uint8_t *co = sgbc_compat_combo
				? sgbc_compat_combo
				: CgbCompatCombo(cart.rom.data(), cart.rom.size());
			InstallCgbCompatPalettes(ppu, mem, co);
		}
	}
	float       clock_mul = 1.0f;

	// Hardware-model override for the acid-test runner: 0 = follow the
	// cart header, 1 = force DMG, 2 = force CGB, 3 = authentic BIOS-less
	// SGB (SGB command processing active). Applied at LoadROM.
	// CGB hardware running a DMG cart: BGP/OBP still select from the boot
	// ROM's compatibility palettes. Mirrored into Ppu::dmg_compat.
	bool        dmg_compat_cgb = false;
	uint8_t     force_model = 0;
	bool        sgb_authentic = false;

	// Staged boot ROM, copied into mem.boot_rom on Reset (MemReset zeroes it).
	// Held in mapped layout: 0x100 DMG/SGB, 0x900 CGB with the hole zeroed.
	uint8_t     boot_rom_staging[0x900];
	uint16_t    boot_rom_staging_size = 0;
	bool        boot_rom_loaded = false;
	// Staged boot ROM is our embedded fallback, not one the user supplied.

	// ICD2 state — the SGB cart-chip register set exposed at 0x6000-0x7FFF
	// on the SNES side when running under a real BIOS. Layout mirrors the
	// community-documented SGB hardware protocol (see sgb.h for the register
	// table; see bsnes / Mesen2 for reference implementations — their
	// register choices match what we implement here).
	struct Icd2
	{
		// $6003 — control. bit 7 = GB release, 5..4 = player count,
		// 1..0 = clock divider select.
		uint8_t  control;

		// $6001 — LCD row bank select for the $7800 char window. Also
		// resets the $7800 read position to 0. P2d consumes this.
		uint8_t  lcd_row_select;

		// $7800 auto-increment pointer. Populated in P2d.
		uint16_t read_position;

		// $6004-$6007 — joypad state that the GB sees when it polls
		// $FF00. P2e will wire these to the SNES pad.
		uint8_t  joypad[4];
		uint8_t  input_value;   // last $FF00 write from GB (for edge detect)
		uint8_t  input_index;   // 0..3 — current MLT_REQ player slot
		uint8_t  mlt_players;   // MLT_REQ mode + 1 (0 = never set)
		// Packet bit armed by the last pulse, or the reset being ended.
		// Was mlt_auto_drop_polls (always 0), so old savestates read kPktNone.
		enum : uint16_t { kPktNone = 0, kPktZero = 1, kPktOne = 2, kPktReset = 3 };
		uint16_t pkt_pending;

		// Packet assembler. GB bit-bangs SGB commands over $FF00:
		//   $00 (P14+P15 both active) = reset/start pulse
		//   $10 (P15 active only)     = 1-bit
		//   $20 (P14 active only)     = 0-bit
		//   $30 (both inactive)       = clock-high / idle
		// We shift bits into bit_accumulator LSB-first; each finished byte lands
		// in assembly_buf[] and, as it arrives, in r7000_buf (Mesen).
		uint8_t  assembly_buf[16];
		uint16_t bit_accumulator;
		uint8_t  packet_bit;    // 0..7
		uint8_t  packet_byte;   // 0..16
		bool     in_packet;

		// ONE packet: r7000_buf and its $6002 flag (queue_count), cleared by a $7000 read
		// (fullsnes) and by the next packet's reset pulse (inferred: Olympic, NBA Live 96, Poyon).
		// packet_queue/queue_head/queue_tail are unused, kept for the savestate layout.
		uint8_t  packet_queue[64][16];
		uint8_t  queue_head;
		uint8_t  queue_tail;
		uint8_t  queue_count;        // packet available ($6002 bit 0)

		// P2c diagnostic counters — help verify packet flow by OSD.
		uint32_t packets_received;   // completed 16-byte packets
		uint32_t fifo_reads;         // $7000-$700F reads
		uint32_t ctrl_writes;        // $6003 writes
		uint32_t row_writes;         // $6001 writes
		uint32_t f1_packets;         // packets whose first byte == $F1 (boot ROM handshake)
		uint8_t  last_cmd_ids[8];    // ring buffer of last 8 packet command IDs (byte0 >> 3)
		uint8_t  last_cmd_ids_len;   // 0..8

		uint32_t data_snd_packets;   // cmd 0x0F count (Olympic uploads via these)
		uint32_t data_trn_packets;   // cmd 0x10 count (4KB bulk SNES-WRAM upload)
		uint32_t jump_packets;       // cmd 0x12 count
		uint16_t last_jump_addr;     // pkt[1..2] of most recent JUMP
		uint8_t  last_jump_bank;     // pkt[3]
		uint16_t last_data_snd_addr; // pkt[2..3] of most recent DATA_SND
		uint8_t  last_data_snd_bank; // pkt[1]
		uint8_t  last_data_trn_bank; // pkt[1]
		uint16_t last_data_trn_addr; // pkt[2..3]

		// Ring of the last 16 DATA_SND packets (full 16-byte payload).
		// Lets us verify packet-delivery integrity by comparing what we
		// pushed to the queue vs what landed in WRAM.
		uint8_t  data_snd_hist[16][16];
		uint8_t  data_snd_hist_count;  // packets recorded so far (caps at 16)
		uint8_t  data_snd_hist_head;   // ring write index

		// Per-address read/write counts for the registers the BIOS is
		// most likely to poll. Lets the status line expose which
		// register the BIOS is hot-looping on (distinct from bucketed
		// counts since $60xx and $78xx share low nibbles).
		uint32_t r_6000, r_6002, r_6003, r_600F, r_7000, r_7800;
		uint32_t w_6000, w_6001, w_6003, w_7000, w_6004;

		// Per-frame $6001 write counter / byte log. Diagnostic only under
		// the 4-bank protocol — slice-index defenses don't apply here
		// (sgb_bank is GB-driven; W6001 wobble doesn't shift the protocol's
		// data layout the way it did under 18-slice). Reset in OnPpuVBlank.
		uint8_t  frame_6001_count;
		uint8_t  frame_6001_bytes[24];

		uint16_t last_read_addr;
		uint16_t last_write_addr;
		uint8_t  last_write_val;

		// First byte of the first-ever packet to arrive after reset —
		// that's what the SGB2 BIOS checks at $BE69 against #$F1. If
		// this is not $F1, the BIOS's $02C0 handshake counter resets
		// every call and the boot loop at $BE3C never exits.
		uint8_t  first_packet_byte0;
		bool     first_packet_seen;

		// Diagnostic: snapshot of the FIRST packet's full 16 bytes, and
		// the byte0 of the first 8 packets. Lets us verify (a) that the
		// Nintendo logo bytes at $0104.. reach the BIOS intact inside
		// packet 0, and (b) that the boot ROM's packet-0 byte sequence
		// is exactly F1 F3 F5 F7 F9 (5 packets) rather than a longer
		// drifting list.
		uint8_t  pkt0_bytes[16];
		uint8_t  byte0_log[8];
		uint8_t  byte0_log_len;

		// Ring of the last 16 bytes returned for $7000-$700F reads.
		// If the BIOS's drain path is reaching our ICD2 handler, we'll
		// see real packet bytes here. If it's getting zeros/FFs, our
		// queue wasn't serving valid data at that moment.
		uint8_t  last_r7000_vals[16];
		uint8_t  last_r7000_idx;

		// The packet buffer $7000-$700F reads (see queue_count).
		uint8_t  r7000_buf[16];

		// Synthesized boot-ROM handshake. Most GB boot ROM dumps are plain
		// DMG — they scroll the Nintendo logo and disable themselves but
		// do NOT send the 5-packet SGB handshake the BIOS requires. We
		// synthesize them here from the cart header so BIOS mode works
		// without needing an SGB-specific boot ROM.
		uint8_t  synth_packets[6][16];
		uint8_t  synth_remaining;    // packets yet to hand out (6 → 0)
		uint8_t  drain_ptr;          // bytes read of current packet (0..15)

		// $6000 row/bank counters (Mesen2-style). Advanced by GB PPU
		// scanline events: sgb_row++ on each HBlank end (mode 0 → OAM
		// scan for line 1..143), sgb_bank advances every 8 rows, and
		// both get zeroed on VBlank entry. $6000 = (row & 0xF8) | bank.
		uint8_t  sgb_row;
		uint8_t  sgb_bank;
		uint8_t  sgb_bank_latched;
		uint8_t  sgb_row_latched;

		// Per-pixel capture ring — 4 banks × 8 rows × 160 pixels (palette
		// indices 0..3). Mesen2 SuperGameboy::WriteLcdColor writes into
		// _lcdBuffer[_bank][(_row & 7) * 160 + pixel] from the GB PPU
		// renderer; $7800 reads decode planar bytes inline from this
		// buffer (live, no snapshot).
		uint8_t  lcd_ring[4][8 * 160];
		// $7800-window reads, per frame — diagnostics only.
		uint32_t lcd_reads = 0;
		uint32_t lcd_reads_prev = 0;
	} icd2;

	// Unused: kept so savestates v3+ keep their layout. Every $6003 release now
	// power-cycles the GB, whose boot ROM re-sends the header packets itself.
	uint8_t  cached_packets[6][16]{};
	uint8_t  cached_count   = 0;
	bool     cache_valid    = false;
	uint8_t  replays_done   = 0;
	// bsnes ICD joypLock: a $10 write flips it, a $30 write with it clear
	// advances the player ID. Outside icd2 so v1-18 states keep their layout.
	uint8_t  icd_joyp_lock  = 1;

	// Deferred CHR_TRN / PCT_TRN capture. Real SGB hardware reconstructs
	// border tile/map data from the GB's LCD over multiple frames after
	// the *_TRN packet — not from VRAM at packet completion. A direct
	// memcpy of GB $8000 races the game's own VRAM updates and picks up
	// zero/partial data (DK Japan visibly: solid-blue surround instead
	// of arcade machine). Instead we stash the packet here and at the
	// next GB frame end decode the top-left 128×128 area of the rendered
	// LCD into the canonical 4 KB byte stream the SGB tile/map handlers
	// expect.
	// Every bulk transfer arrives this way, not just the border's: the
	// palette and attribute files (PAL_TRN, ATTR_TRN) are drawn as tiles
	// exactly the same and read exactly the same wrong out of VRAM.
	struct BorderCapture
	{
		uint8_t cmd = 0;        // 0 = idle, else the *_TRN awaiting a frame
		// Frames to let the panel finish drawing before the read: the real
		// BIOS reads its stream a frame after the command, and carts (DK)
		// still paint the payload during the packet's frame.
		uint8_t skip  = 0;
		uint8_t pkt[16] = {};   // saved packet bytes (cmd in [0], param in [1])
		uint32_t staged_frame = 0;  // frame_no when the packet staged the capture
	} border_capture;

	SgbcTrnHold sgbc_trn;   // see sgbc.h; armed only under SGBC
	SgbcLcdBlank sgbc_lcd;  // and its LCD-off tracker
	SgbcBootCover sgbc_cover;   // and its boot-logo cover

	// BIOS-mode border crossfade. Counts frames since both halves of
	// CHR_TRN + PCT_TRN landed; 0 = no custom border yet (BIOS default
	// shows through), >= BORDER_FADE_FRAMES = full overlay. In between,
	// OverlayBiosBorder lerps per-pixel between the BIOS-rendered
	// default and the captured custom border so the gray Game Boy
	// frame eases out into the game's arcade machine instead of
	// snapping in on a single frame.
	uint16_t border_fade_frames = 0;

	// SGB commands processed this session (border probe; counts every
	// dispatched command in modes that process them). Never serialized.
	uint32_t border_transfers = 0;
	// Border-plane mutations (CHR_TRN or PCT_TRN commits) and completed
	// PCT_TRN map uploads - the probes' "border arrived / settled" events.
	uint32_t border_plane     = 0;
	uint32_t border_pct       = 0;

	// One-shot snapshot of GB CPU registers at the moment the boot
	// ROM unmapped itself (FF50 write). DK / Pokémon / etc. read
	// these to detect SGB1 vs SGB2 vs DMG; if our boot ROM hands off
	// with the wrong A/F values, those games take their non-SGB
	// branch and never emit border packets. Surfaced via the OSD so
	// we can compare against real SGB2 (A=$FF, F=$00, BC=$0014,
	// DE=$0000, HL=$C060).
	bool     boot_handoff_captured = false;
	CpuRegs  boot_handoff_regs{};
	// GB frames elapsed since boot-ROM handoff. Used by OnPpuVBlank to
	// re-zero BG1 tilemap + OAM for the first 30 frames so the SGB
	// BIOS's transient sequential-tilemap setup doesn't bleed through
	// as stripe artifacts before the game's own PCT_TRN takes over.
	uint32_t handoff_frames           = 0;
};

// File-local trampoline — forwards the process-global SgbCommandCallback
// into the core that produced the packet. Every core assembles its own,
// and a seat's palettes are not the master's.
static void SgbCommandTrampoline(void *owner, uint8_t cmd,
                                 const uint8_t *data, uint32_t len)
{
	Emulator *core = static_cast<Emulator *>(owner);
	(core ? *core : ActiveEmulator()).OnSgbCommandInternal(cmd, data, len);
}

Emulator::Emulator() : impl_(new Impl) {}

Emulator::~Emulator() { delete impl_; }

bool Emulator::Init()
{
	ColdReset();   // first-time init: clear cache state too
	SetSgbCommandCallback(&SgbCommandTrampoline);
	return true;
}

void Emulator::Deinit()
{
	// Changing the cartridge unplugs the cable. Every caller guards this on
	// a GB session already being live, so the one case that must NOT drop
	// the link — the auto-spawned instance loading its first ROM — never
	// reaches here.
	SerialLinkDisconnect();
	UnloadROM();
}

// Defined with the rest of the packet builders further down; Reset needs it
// to colorize an authentic BIOS-less Super Game Boy at boot.
namespace { inline void BuildSgbDefaultPalettePackets(uint8_t pal01[16],
                                                      uint8_t pal23[16]); }

// A link session runs: split seats, a seat's own SNES, or a cable socket.
bool LinkCartPatchesWanted();

void Emulator::ColdReset()
{
	// Zeroed so a state saved after a cold reset carries no stale packets.
	std::memset(impl_->cached_packets, 0, sizeof impl_->cached_packets);
	impl_->cached_count = 0;
	impl_->cache_valid  = false;
	impl_->replays_done = 0;
	SetLinkCartPatches(LinkCartPatchesWanted());   // power-on: never under a running game
	Reset();
	ApuSpeakerStop(impl_->apu);   // the user's reset silences the cart too
}

void Emulator::SetLinkCartPatches(bool on)
{
	Impl &im = *impl_;
	if (!im.has_rom) return;
	std::vector<uint8_t> &rom = im.cart.rom;
	const GbCartPatch *rows[2] = { FindGbLinkCartPatch(rom.data(), rom.size()),
	                               FindSgbLinkCartPatch(rom.data(), rom.size()) };
	for (int i = 0; i < 2; ++i)
	{
		const bool want = on && rows[i] && (i == 0 || im.sgb_bios_cart);
		if (want == im.link_rows[i]) continue;
		if (want && im.gb_pristine.empty()) im.gb_pristine = rom;
		if (want ? ApplyGbCartPatch(*rows[i], rom.data(), rom.size())
		         : UndoGbCartPatch(*rows[i], rom.data(), rom.size()))
			im.link_rows[i] = want;
	}
}

bool Emulator::SoftReset()
{
	// No boot handoff yet = BIOS still mid-splash; a warm reset that skips
	// the boot ROM strands it on a stale logo screen. Caller power-cycles.
	if (impl_->BiosMode() && !impl_->boot_handoff_captured)
		return false;

	const bool    boot_rom       = impl_->boot_rom_loaded;
	const bool    handoff        = impl_->boot_handoff_captured;
	const CpuRegs handoff_regs   = impl_->boot_handoff_regs;
	const uint32_t handoff_count = impl_->handoff_frames;
	const uint8_t control        = impl_->icd2.control;

	impl_->boot_rom_loaded = false;
	Reset();
	ApuSpeakerStop(impl_->apu);
	impl_->boot_rom_loaded       = boot_rom;
	impl_->boot_handoff_captured = handoff;
	impl_->boot_handoff_regs     = handoff_regs;
	impl_->handoff_frames        = handoff_count;
	impl_->icd2.control          = control;
	return true;
}

// The frame-locked RunFrame runs exactly one 70224-T-cycle GB frame per
// SNES frame, so nominal APU sample production per host frame is
// 70224*rate/clock against a fixed rate/SNES_FPS drain — the steady-state
// DRC correction is known a priori per run mode (SGB1's fast clock needs
// about -1.7%, everything else about +0.6%). Seed the integrator there
// instead of zero: at 5e-5/frame it would otherwise crawl to the
// operating point through a minute-plus of audible ring-bottom underruns
// after every reset or wind-up.
static double DrcSteadyStateCorr(bool cgb_mode, RunMode m)
{
	constexpr double SNES_FPS = 60.09881389744051;
	const double base_hz = (!cgb_mode && m == RunMode::SGB)
	                     ? 21477272.727272 / 5.0 : 4194304.0;
	return 70224.0 * SNES_FPS / base_hz - 1.0;
}

// Defined further down with the PPU callbacks; Reset() clears it so the
// host frame blender can see a session restart.
static uint32_t g_gb_vblank_count = 0;

void Emulator::Reset()
{
	// Frames this GB session has produced. The host frame blender treats a
	// decrease as "new session, re-prime", so it never blends against a prev
	// buffer holding pre-reset frames, which shows up as residue.
	g_gb_vblank_count = 0;
	impl_->cgb_overlay_valid = false;
	impl_->bios_mask_valid = false;
	impl_->bios_mask_roll  = false;
	impl_->sgbc_dmg_blank  = false;
	impl_->bios_mask_mode  = 0;
	impl_->cpu.Reset();
	// The chip revision holds from power-on; the resets below read it.
	impl_->mem.rev_cgb_c  = impl_->ppu.rev_cgb_c = impl_->apu.rev_cgb_c = impl_->RevCgbC();
	impl_->mem.rev_cgb_d  = impl_->ppu.rev_cgb_d = impl_->apu.rev_cgb_d = impl_->RevCgbD();
	impl_->mem.rev_dmg_08 = impl_->ppu.rev_dmg_08 = impl_->RevDmg08();
	MemReset(impl_->mem, impl_->CgbActive());
	// SGB2 work RAM powers up $55 (SameBoy's SGB2 model, bsnes's ICD2 with entropy off);
	// Game & Watch Gallery 2 times its first border swap off an uncleared byte of it.
	if (impl_->run_mode == RunMode::SGB2 && !impl_->CgbActive())
		std::memset(impl_->mem.wram, 0x55, sizeof impl_->mem.wram);
	PpuReset(impl_->ppu);
	// An LCD-enable write takes hold a dot into its machine cycle on both
	// models - the boot ROM's included - so a BIOS-less start swallows that
	// dot (PpuReset's boot_skew) to land on the grid a booted cart sees.
	ApuReset(impl_->apu, impl_->CgbActive(), !impl_->boot_rom_loaded);
	TimerReset(impl_->timer);
	// A boot ROM's first fetch trails the divider by one M-cycle (SameBoy
	// resets DIV to 8; mooneye boot_div-dmgABCmgb measures it at handoff).
	// With the CGB's cycle-start register sampling (ACID_TMC) the same
	// instant reads one M-cycle further on, which is SameBoy's 8.
	static ACID_CONST int tmc = AcidKnob("ACID_TMC", 0);
	static ACID_CONST int tmc_d = AcidKnob("ACID_TMC_D", 0);
	const uint16_t div_lead = (impl_->CgbActive() ? tmc : tmc_d) ? 4 : 0;
	if (impl_->boot_rom_loaded) impl_->timer.div_counter = static_cast<uint16_t>(4 + div_lead);
	JoypadReset(impl_->joypad);
	// A live link survives a GB reset — only the in-flight transfer is
	// dropped, exactly like yanking the console's power with the cable
	// still plugged in.
	SerialReset(impl_->serial, impl_->CgbActive());
	PacketReset(impl_->sgb_pkt);
	SgbReset(impl_->sgb_state);
	// BIOS-less SGB shows the console's built-in bezel until a cart
	// uploads its own border; in BIOS mode the real BIOS paints it.
	if (impl_->run_mode != RunMode::DMG && !impl_->BiosMode())
	{
		SgbInstallDefaultBorder(impl_->sgb_state,
		                        impl_->run_mode == RunMode::SGB2);
		// The stock SGB BIOS idles the ICD2 in 2-player rotation, and THAT
		// is how carts detect an SGB without MLT_REQ: an idle $30 read
		// answers $FE once the ID has stepped (DK '94 does exactly this).
		// Authentic mode only - the plain BIOS-less combos keep detection
		// dead on purpose so carts behave as on a DMG.
		// Only when booting through the SGB boot ROM: a cold instant boot
		// stays 1-player until MLT_REQ (samesuite command_mlt_req).
		if (impl_->sgb_authentic && impl_->boot_rom_loaded)
		{
			impl_->sgb_state.mlt_players = 2;
			impl_->joypad.mlt_players    = 2;
		}
		// A real SGB colorizes at boot off the BIOS's own table, so a cart
		// that sends no palette of its own still comes up in SGB colors
		// rather than DMG greys. We have no table; the BIOS default for an
		// unknown title is what it lands on.
		if (impl_->sgb_authentic)
		{
			uint8_t pal01[16], pal23[16];
			BuildSgbDefaultPalettePackets(pal01, pal23);
			// Whole packet, byte 0 included: that is what the assembler
			// hands the dispatcher, and HandlePal reads color 0 from [1].
			OnSgbCommandInternal(0x00, pal01, 16);
			OnSgbCommandInternal(0x01, pal23, 16);
		}
	}
	MbcReset(impl_->cart.mbc);
	MbcUnlReset(impl_->cart);
	impl_->border_capture.cmd   = 0;
	impl_->sgbc_trn.Reset();
	impl_->sgbc_lcd.Reset();
	impl_->border_transfers     = 0;
	impl_->border_plane         = 0;
	impl_->border_pct           = 0;
	impl_->border_fade_frames   = 0;
	impl_->boot_handoff_captured = false;
	impl_->boot_setup_done       = false;
	impl_->boot_handoff_regs     = {};
	impl_->handoff_frames        = 0;
	impl_->ds_extra              = -1;
	impl_->apu_ds_rem            = 0;
	impl_->run_target            = 0;
	impl_->drc_integ             = DrcSteadyStateCorr(impl_->cgb_mode, impl_->run_mode);
	std::memset(&impl_->icd2, 0, sizeof impl_->icd2);
	impl_->icd2.input_value = 0x30;   // lines idle high, so the first $00 is a reset
	impl_->icd_joyp_lock    = 1;      // bsnes ICD::power
	// 4-bank LCD ring starts at $00 (matches Mesen2 SuperGameboy::Reset).
	// $7000-$700F latch buffer starts as $FF so reads before the first
	// $6002 pop return all-ones (matches bsnes r7000 power-on state).
	std::memset(impl_->icd2.r7000_buf, 0xFF, sizeof impl_->icd2.r7000_buf);
	// Joypad registers idle = $FF (active-low, no buttons held).
	// bsnes r6004-r6007 = 0xff. Initializing to 0 makes the GB see all
	// buttons held and the SGB BIOS's probe sequences fail. Critical.
	impl_->icd2.joypad[0] = 0xFF;
	impl_->icd2.joypad[1] = 0xFF;
	impl_->icd2.joypad[2] = 0xFF;
	impl_->icd2.joypad[3] = 0xFF;

	// A seat's rotation is MIRRORED from the master every slice (see
	// SplitRunSeatsSlaved): the BIOS answers the SGB-detect ritual on its
	// own schedule, and a seat answering out of its own pocket exited the
	// game's detect loop ~16 frames before the master — the whole session
	// then ran that far ahead. No local preset here.

	// ICD2 joypad bridge — only active when the SNES BIOS is driving
	// $6004-$6007 directly (BIOS mode). In BIOS-less mode the SetJoypad
	// path feeds the standard JoypadSet flow instead, so we leave the
	// bridge disabled there to avoid pulling stale sgb_pads bytes.
	// Only the core wired to the BIOS: split seats are plain DMGs whose
	// pads come from SetJoypad — the bridge would read a frozen 0xFF.
	impl_->joypad.sgb_active = impl_->BiosMode() && impl_->mem.sgb_feed;
	// A seat has no BIOS to answer the probe for it, so it answers its
	// own: without that its game runs as a plain DMG and sends none of
	// the packets that color its window.
	impl_->joypad.sgb_probe  = impl_->BiosMode() && !impl_->mem.sgb_feed;
	impl_->joypad.sgb_index  = 0;
	impl_->joypad.sgb_pads[0] = 0xFF;
	impl_->joypad.sgb_pads[1] = 0xFF;
	impl_->joypad.sgb_pads[2] = 0xFF;
	impl_->joypad.sgb_pads[3] = 0xFF;

	impl_->mem.sgb_owner = this;
	impl_->mem.ppu    = &impl_->ppu;
	impl_->mem.apu    = &impl_->apu;
	impl_->mem.timer  = &impl_->timer;
	impl_->mem.joypad = &impl_->joypad;
	impl_->mem.serial = &impl_->serial;
	impl_->mem.cart   = &impl_->cart;
	impl_->mem.cpu    = &impl_->cpu.State();

	impl_->fb.pixels = impl_->ppu.framebuffer;
	impl_->fb.width  = GB_SCREEN_WIDTH;
	impl_->fb.height = GB_SCREEN_HEIGHT;
	impl_->fb.pitch  = GB_SCREEN_WIDTH;

	impl_->ppu.cgb = impl_->CgbActive();
	impl_->ppu.mode_clock += PpuCgbLead(impl_->ppu, false);
	// The boot ROM runs in full CGB mode; its KEY0 write enters compat.
	impl_->ppu.dmg_compat = impl_->ppu.cgb && impl_->dmg_compat_cgb &&
		!impl_->boot_rom_loaded;
	impl_->ppu.lcd_panel = !impl_->BiosMode() &&
		(impl_->cgb_mode || impl_->run_mode == RunMode::DMG);

	// Apply run-mode specific post-boot register values. The SGB BIOS
	// hands control to the cart with slightly different register state
	// than a DMG boot ROM does — some games (notably Donkey Kong and
	// Pokemon) check these to detect whether they're running on a real
	// SGB host.
	CpuState &cs = impl_->cpu.State();
	switch (impl_->run_mode)
	{
		case RunMode::SGB:
			cs.r.af = 0x0100;
			cs.r.bc = 0x0014;
			cs.r.de = 0x0000;
			cs.r.hl = 0xC060;
			break;
		case RunMode::SGB2:
			cs.r.af = 0xFF00;
			cs.r.bc = 0x0014;
			cs.r.de = 0x0000;
			cs.r.hl = 0xC060;
			break;
		case RunMode::DMG:
		default:
			// gb_cpu.cpp Reset() already set DMG values.
			break;
	}

	// CGB hands the cart A=0x11 (the value games test to detect Color
	// hardware). Applied after the run-mode block so it wins for CGB carts.
	// DMG-compat mode (non-CGB cart forced onto CGB hardware) hands off
	// DE=$0008 HL=$007C instead (Pan Docs power-up sequence).
	if (impl_->CgbActive() && !impl_->boot_rom_loaded)
	{
		cs.r.af = 0x1180;
		cs.r.bc = 0x0000;
		const bool compat = impl_->dmg_compat_cgb;
		cs.r.de = compat ? 0x0008 : 0xFF56;
		cs.r.hl = compat ? 0x007C : 0x000D;
	}

	// BIOS-less boots start at $0100 with DIV already advanced by the boot
	// ROM's runtime — mooneye boot_div-* / BullyGB measure it.
	if (!impl_->boot_rom_loaded)
	{
		if (impl_->cgb_mode)
			impl_->timer.div_counter = static_cast<uint16_t>(impl_->dmg_compat_cgb
				? 0x2674 + div_lead + AcidKnob("ACID_DIVS_C", 0) +
				  (impl_->sgbc ? 0 : CgbCompatBootDivSkew(impl_->cart.rom.data(), impl_->cart.rom.size()))
				: 0x1E74 + div_lead + AcidKnob("ACID_DIVS", 0));
		else
			impl_->timer.div_counter = static_cast<uint16_t>(0xABC8 + div_lead + AcidKnob("ACID_DIVS_D", 0));

		// ... with the sound hardware as the boot chime leaves it: CH1's duty
		// step and timers, and the frame sequencer's phase (measured by
		// running the real boot ROMs on this core; Gambatte hwtests
		// sound/ch1_init_pos_*, ch2_init_env_counter_timing_*).
		static ACID_CONST int pba = AcidKnob("ACID_PBA", 0);
		if (pba)
		{
			struct Seed { uint8_t idx; uint16_t cd; uint8_t vcd1, vcd24, divd, swcd, align; };
			static const Seed kDmg    = { 2, 11, 1, 6, 17, 2, 198 };
			static const Seed kCgb    = { 6, 73, 2, 1, 56, 0, 22 };
			static const Seed kCompat = { 6, 79, 2, 1, 57, 0, 4 };
			const Seed &k = !impl_->cgb_mode ? kDmg : impl_->dmg_compat_cgb ? kCompat : kCgb;
			Apu &a = impl_->apu;
			a.ch1.current_sample_index = k.idx;
			a.ch1.sample_countdown     = k.cd;
			a.ch1.volume_countdown     = k.vcd1;
			a.ch1.did_tick             = true;
			a.ch1.env.locked           = true;
			a.ch1.env.should_lock      = true;
			a.ch1.duty_latched         = 2;
			a.ch1.nrx4                 = 0x87;
			a.ch2.sample_countdown     = 0xFFFF;
			a.ch2.volume_countdown     = k.vcd24;
			a.ch4.volume_countdown     = k.vcd24;
			a.ch4.alignment            = k.align;
			a.div_divider              = k.divd;
			a.square_sweep_countdown   = k.swcd;
		}

		// ... and with the display where the boot ROM leaves it: the DMG
		// late in line 153 (LY already reads 0), the CGB early in VBlank
		// (measured by running the real boot ROMs on this core).
		static ACID_CONST int pbs = AcidKnob("ACID_PBS", 0);
		if (pbs)
		{
			Ppu &p = impl_->ppu;
			const int lead = PpuCgbLead(p, false);
			p.mode = PpuMode::VBlank;
			if (!impl_->cgb_mode)            { p.ly = 0;   p.ly_prev = 153; p.mode_clock = 399 + lead; }
			else if (impl_->dmg_compat_cgb)  { p.ly = 148; p.ly_prev = 147; p.mode_clock = 355 + lead; }
			else                             { p.ly = 144; p.ly_prev = 143; p.mode_clock = 167 + lead; }
			p.ly_change_t   = p.t_cycles - 1000;
			p.ly_change_dot = p.dot_time - 1000;
			p.vly_early     = false;
			p.boot_skew     = 0;
			p.stat = static_cast<uint8_t>((p.stat & 0xF8) | 0x01 | (p.ly == p.lyc ? 0x04 : 0));
		}
	}

	// A mono cart on a Color renders through the boot ROM's compatibility
	// palettes. With no boot ROM staged, pick and write them here or the
	// whole panel comes out one color. The game-write flag stays clear.
	if (impl_->ppu.cgb && impl_->ppu.dmg_compat && !impl_->boot_rom_loaded &&
	    impl_->cart.rom.size() >= 0x150)
		InstallCgbCompatPalettes(impl_->ppu, impl_->mem,
		                         CgbCompatCombo(impl_->cart.rom.data(), impl_->cart.rom.size()));

	// The boot ROM also leaves the Nintendo logo expanded in VRAM and its
	// tilemap row laid out (BullyGB checks both). Synthesize that for
	// BIOS-less starts: each header logo nibble bit-doubles into a plane-0
	// row byte written twice (vertical doubling), then the (R) tile.
	if (!impl_->boot_rom_loaded && impl_->cart.rom.size() >= 0x134)
	{
		uint8_t *vram = impl_->ppu.vram;
		uint32_t a = 0x0010;
		for (int i = 0; i < 48; ++i)
		{
			const uint8_t b = impl_->cart.rom[0x104 + i];
			for (int half = 0; half < 2; ++half)
			{
				const uint8_t nib = half ? (b & 0x0F) : (b >> 4);
				uint8_t e = 0;
				for (int bit = 0; bit < 4; ++bit)
					if (nib & (1u << bit)) e = static_cast<uint8_t>(e | (3u << (bit * 2)));
				vram[a] = e; a += 2;
				vram[a] = e; a += 2;
			}
		}
		static const uint8_t kRegTile[8] =
			{ 0x3C, 0x42, 0xB9, 0xA5, 0xB9, 0xA5, 0x42, 0x3C };
		for (int i = 0; i < 8; ++i)
		{
			vram[a] = kRegTile[i]; a += 2;
		}
		// The CGB boot wipes the BG map before handoff; only DMG/SGB boots
		// leave the logo map rows behind.
		if (!impl_->cgb_mode)
		{
			for (int i = 0; i < 12; ++i)
			{
				vram[0x1904 + i] = static_cast<uint8_t>(i + 1);    // $9904-$990F
				vram[0x1924 + i] = static_cast<uint8_t>(i + 13);   // $9924-$992F
			}
			vram[0x1910] = 0x19;                                   // (R) tile
		}
	}

	// Staged boot ROM: overlay it and start at 0x0000. It scrolls the logo
	// (plus the SGB handshake in BIOS mode), then writes 0xFF50 to hand off.
	if (impl_->boot_rom_loaded)
	{
		// Real power-on has the LCD OFF; the boot ROM fills VRAM with the
		// logo before enabling it. PpuReset's post-boot LCDC=$91 would put
		// those writes in mode 3, where VRAM blocking eats most of them.
		impl_->ppu.lcdc       = 0x00;
		impl_->ppu.stat       = 0x84;
		impl_->ppu.mode       = PpuMode::HBlank;
		impl_->ppu.mode_clock = 0;
		impl_->ppu.ly         = 0;
		impl_->ppu.window_line = 0;
		impl_->ppu.stat_line_high = false;

		std::memcpy(impl_->mem.boot_rom, impl_->boot_rom_staging, impl_->boot_rom_staging_size);
		impl_->mem.boot_rom_size    = impl_->boot_rom_staging_size;
		impl_->mem.boot_rom_enabled = true;
		cs.r.af = 0x0000;
		cs.r.bc = 0x0000;
		cs.r.de = 0x0000;
		cs.r.hl = 0x0000;
		cs.r.sp = 0x0000;
		cs.r.pc = 0x0000;

		// Super Game Boy Color hides the logo a Color boot would have wiped
		// (SgbcBootCover). Under the SGB BIOS a cart that leaves it up shows it.
		if (impl_->BiosMode() && impl_->sgbc && impl_->ppu.cgb)
			impl_->ppu.boot_logo_hold = true;
	}

	impl_->sgbc_cover.Reset();

	impl_->cart.mbc.sachen_locked = impl_->mem.boot_rom_enabled || !impl_->cart.sachen_runs_raw;
}

bool Emulator::LoadBootROM(const uint8_t *data, size_t size)
{
	if (!data || size == 0)
	{
		impl_->boot_rom_loaded       = false;
		impl_->boot_rom_staging_size = 0;
		return true;
	}

	std::memset(impl_->boot_rom_staging, 0, sizeof impl_->boot_rom_staging);
	if (size == 0x100)
	{
		// DMG / SGB1 / SGB2.
		std::memcpy(impl_->boot_rom_staging, data, 0x100);
		impl_->boot_rom_staging_size = 0x100;
	}
	else if (size == 0x900)
	{
		// CGB as dumped: header window included as padding, MemRead skips it.
		std::memcpy(impl_->boot_rom_staging, data, 0x900);
		impl_->boot_rom_staging_size = 0x900;
	}
	else if (size == 0x800)
	{
		// CGB with the header window stripped — re-insert the hole.
		std::memcpy(impl_->boot_rom_staging,         data,         0x100);
		std::memcpy(impl_->boot_rom_staging + 0x200, data + 0x100, 0x700);
		impl_->boot_rom_staging_size = 0x900;
	}
	else
	{
		impl_->boot_rom_loaded       = false;
		impl_->boot_rom_staging_size = 0;
		return false;
	}

	impl_->boot_rom_loaded = true;
	return true;
}

bool Emulator::BootROMMapped() const
{
	return impl_->mem.boot_rom_enabled;
}

void Emulator::PrimeBIOSHandshake()
{
	if (!impl_->has_rom || impl_->cart.rom.size() < 0x150) return;

	Emulator::Impl::Icd2 &icd = impl_->icd2;
	const std::vector<uint8_t> &rom = impl_->cart.rom;

	// Real SGB boot ROM handshake sends 6 packets with byte 0 cycling
	// through $F1, $F3, $F5, $F7, $F9, $FB (low 3 bits encode a +2
	// packet index that overflows the cmd_id nibble on the 5th step:
	// cmd $1E idx 1/3/5/7 → $1F idx 1/3). The BIOS at $BE66/$BE69
	// verifies the first packet's byte 0 against #$F1 and counts each
	// subsequent packet into $02C0 at $BE75. Observed live from our
	// own boot ROM capture: b0s = F1 F3 F5 F7 F9 FB, exactly.
	// Bytes 1..15 are successive 15-byte slices of the cart header
	// starting at $0104 (Nintendo logo bytes → title → cart-type → etc).
	static const uint8_t kHeaderByte0[6] = { 0xF1, 0xF3, 0xF5, 0xF7, 0xF9, 0xFB };
	for (int p = 0; p < 6; ++p)
	{
		icd.synth_packets[p][0] = kHeaderByte0[p];
		for (int b = 1; b < 16; ++b)
		{
			const uint16_t addr = static_cast<uint16_t>(0x0104 + p * 15 + (b - 1));
			// Route through the MBC so Sachen's locked-mode header
			// bit-permutation (and any future mapper that munges header
			// reads) feeds the SGB BIOS the same bytes a real cart bus
			// would. Plain MBCs return the raw ROM byte unchanged.
			icd.synth_packets[p][b] = MbcRead(impl_->cart.mbc, rom, impl_->cart.sram, addr, impl_->cart.mbc1_multicart);
		}
	}

	// Populate the synth queue but DO NOT stage into the FIFO yet. The
	// BIOS's splash-animation code on the SNES side might drain pending
	// packets via its own paths before it reaches the handshake wait at
	// $BE3C. Staging too early means our packets get eaten before the
	// handshake counter ever increments. Wait for the BIOS to release
	// the GB (write $6003 bit 7) — that's the real-hardware signal that
	// the BIOS is ready to see handshake packets.
	icd.synth_remaining = 6;     // 6 packets queued, none staged yet
	icd.drain_ptr       = 0;
}

// MLT_REQ mode into the ICD2 rotation, with sgb_state's HandleMltReq quirks
// (mode 2 = odd count, index bumped into the glitched slot). Idempotent.
// Player-ID mask for an MLT_REQ player count (bsnes ICD: 1, 2 or 4; mode 2 as 4).
static uint8_t IcdMltMask(uint8_t mlt_players)
{
	return mlt_players == 2 ? 1 : mlt_players >= 3 ? 3 : 0;
}

static void IcdSetMltMode(Emulator::Impl::Icd2 &icd, uint8_t mode)
{
	icd.mlt_players = static_cast<uint8_t>(mode + 1);
	icd.input_index = (mode == 2) ? static_cast<uint8_t>((icd.input_index + 1) & 2)
	                              : static_cast<uint8_t>(icd.input_index & mode);
}

// A completed 16-byte packet fills the single $7000 buffer and raises $6002 (the GB's
// bytes are already there). Bumps the diagnostic counters as the "packet arrived" event.
static void IcdLatchPacket(Emulator::Impl::Icd2 &icd, const uint8_t *pkt)
{
	std::memcpy(icd.r7000_buf, pkt, 16);
	icd.queue_count = 1;

	icd.packets_received++;
	const uint8_t byte0  = pkt[0];
	const uint8_t cmd_id = static_cast<uint8_t>(byte0 >> 3);
	if (byte0 == 0xF1) icd.f1_packets++;
	if (SerialTraceEnabled())
	{
		char m[64];
		snprintf(m, sizeof m, "icdpkt sf=%u %02X %02X", IPPU.TotalEmulatedFrames, byte0, pkt[1]);
		SerialTraceMsg(m);
	}

	switch (cmd_id)
	{
		case 0x0F:
			icd.data_snd_packets++;
			icd.last_data_snd_bank = pkt[1];
			icd.last_data_snd_addr =
				static_cast<uint16_t>(pkt[2] | (pkt[3] << 8));
			std::memcpy(icd.data_snd_hist[icd.data_snd_hist_head & 0x0F],
			            pkt, 16);
			icd.data_snd_hist_head = static_cast<uint8_t>(
			    (icd.data_snd_hist_head + 1) & 0x0F);
			if (icd.data_snd_hist_count < 16)
				icd.data_snd_hist_count++;
			break;
		case 0x10:
			icd.data_trn_packets++;
			icd.last_data_trn_bank = pkt[1];
			icd.last_data_trn_addr =
				static_cast<uint16_t>(pkt[2] | (pkt[3] << 8));
			break;
		case 0x12:
			icd.jump_packets++;
			icd.last_jump_addr =
				static_cast<uint16_t>(pkt[1] | (pkt[2] << 8));
			icd.last_jump_bank = pkt[3];
			break;
		default: break;
	}
	if (!icd.first_packet_seen)
	{
		icd.first_packet_byte0 = byte0;
		icd.first_packet_seen  = true;
		std::memcpy(icd.pkt0_bytes, pkt, 16);
	}
	if (icd.byte0_log_len < 8)
		icd.byte0_log[icd.byte0_log_len++] = byte0;
	if (icd.last_cmd_ids_len < 8)
		icd.last_cmd_ids[icd.last_cmd_ids_len++] = cmd_id;
	else
	{
		for (int i = 0; i < 7; ++i)
			icd.last_cmd_ids[i] = icd.last_cmd_ids[i + 1];
		icd.last_cmd_ids[7] = cmd_id;
	}
}

static void IcdStageNextSynth(Emulator::Impl::Icd2 &icd)
{
	if (icd.synth_remaining == 0) return;
	const uint8_t next_idx = static_cast<uint8_t>(6 - icd.synth_remaining);
	IcdLatchPacket(icd, icd.synth_packets[next_idx]);
	icd.synth_remaining--;
}

// ---- Per-title auto frame-blend table ------------------------------------
// Curated list of GB/GBC/SGB games known to use flicker-based fake transparency,
// with the blend that suits each. When Settings.GBFrameBlendAuto is on, LoadROM
// picks the matching entry and turns blending off for unlisted titles. Match is
// on the exact GB header title (CartHeader::title, 16 bytes from 0x0134, trailing
// padding stripped). Extend by hand as more flicker games turn up.
//   mode  : 1 = Simple Blend, 2 = LCD Blend
//   layer : 0 = all, 1 = background (BG), 2 = window, 3 = sprites
namespace {
struct GBAutoBlendEntry { const char *title; GBBlendMode mode; GBBlendLayer layer; };
const GBAutoBlendEntry kGBAutoBlend[] = {
	{ "3DPOCKTPOOLBVPP",  GB_BLEND_SIMPLE, GB_BLEND_LAYER_ALL        },  // 3D Pocket Pool — 2-phase multiplex of balls (OBJ) and shadows (BG), so layer must be ALL
	{ "BOXING",           GB_BLEND_SIMPLE, GB_BLEND_LAYER_ALL        },  // Boxing (Tonkin House) — flickers the HUD (time/round/head) every other frame across BG + window, so layer must be ALL
	{ "CASTLEVANIA2 BEL", GB_BLEND_SIMPLE, GB_BLEND_LAYER_BACKGROUND },  // Castlevania II: Belmont's Revenge (16-byte title)
	{ "ZAS",              GB_BLEND_SIMPLE, GB_BLEND_LAYER_BACKGROUND },  // Chikyuu Kaihou Gun ZAS
	{ "ZELDA",            GB_BLEND_SIMPLE, GB_BLEND_LAYER_ALL        },  // Zelda: Link's Awakening (DX)
};
} // anonymous

void Emulator::ApplyAutoBlend()
{
	// The blend is the live session's setting: a private core (an Acid Tests
	// worker, a split-screen seat) must not rewrite it under the player.
	if (this != &Instance()) return;
	if (!Settings.GBFrameBlendAuto || !impl_->has_rom) return;
	const char *title = impl_->cart.header.title;
	for (const GBAutoBlendEntry &e : kGBAutoBlend)
	{
		if (std::strcmp(title, e.title) == 0)
		{
			Settings.GBFrameBlend      = e.mode;
			Settings.GBFrameBlendLayer = e.layer;
			return;
		}
	}
	// Unlisted title — no known transparency trick, so leave blending off.
	Settings.GBFrameBlend = GB_BLEND_OFF;
}

bool Emulator::LoadROM(const uint8_t *data, size_t size, const char *path)
{
	if (!CartLoad(impl_->cart, data, size, path))
		return false;
	impl_->has_rom = true;
	ApuSpeakerStop(impl_->apu);
	// The file as read; ColdReset puts the link-cable rows in when a session runs.
	impl_->gb_pristine.clear();
	impl_->sgb_bios_cart = false;
	impl_->link_rows[0] = impl_->link_rows[1] = false;
	const bool cart_is_cgb = (impl_->cart.header.cgb_flag & 0x80) != 0;
	impl_->cgb_mode = (impl_->cgb_override >= 0)
	                ? (impl_->cgb_override != 0)
	                : cart_is_cgb;
	impl_->sgb_authentic = false;
	if (impl_->force_model == 1)
	{
		impl_->cgb_mode = false;
	}
	else if (impl_->force_model == 2)
	{
		impl_->cgb_mode = true;
	}
	else if (impl_->force_model == 3)
	{
		impl_->cgb_mode      = false;
		impl_->sgb_authentic = true;
	}
	// A real Color runs a cart with no CGB flag in DMG-compatibility mode:
	// the boot ROM's palettes, still indexed through the cart's BGP/OBP.
	impl_->dmg_compat_cgb = impl_->cgb_mode && !cart_is_cgb;
	{
		// The file's basename reads better than the header title; the
		// null-path seat loads fall back to the cartridge's own name.
		const char *label = impl_->cart.header.title;
		bool from_path = false;
		if (path && *path)
		{
			const char *base = path;
			for (const char *c = path; *c; ++c)
				if (*c == '/' || *c == '\\') base = c + 1;
			if (*base) { label = base; from_path = true; }
		}
		SGB::SerialTraceSetRom(label, from_path);
	}
	ApplyAutoBlend();   // pick blend from the per-title table when Auto is on
	ColdReset();   // new cart → start fresh, drop any stale handshake cache
	return true;
}

namespace {

// All 4 SGB system palettes set to the BIOS's default colorization
// for unknown titles — cream/orange/brown/dark, matching what Mesen
// shows. Used after MMM01 lock so the picked sub-game renders with
// SGB-style colors instead of inheriting the menu title's palette.
//
// Color 0 of every palette must be the same per SGB hardware rule.
// SGB packet format: byte 0 = (cmd << 3) | length_in_packets. PAL01
// is cmd 0x00, PAL23 is cmd 0x01, both with length 1. Each color is
// 15-bit BGR555 little-endian:
//   cream  0x67BE  (R=30 G=29 B=25)
//   orange 0x225D  (R=29 G=18 B=8)
//   brown  0x1956  (R=22 G=10 B=6)
//   dark   0x006A  (R=10 G=3  B=0)
inline void BuildSgbDefaultPalettePackets(uint8_t pal01[16], uint8_t pal23[16])
{
	const uint8_t cream_lo  = 0xBE, cream_hi  = 0x67;
	const uint8_t orange_lo = 0x5D, orange_hi = 0x22;
	const uint8_t brown_lo  = 0x56, brown_hi  = 0x19;
	const uint8_t dark_lo   = 0x6A, dark_hi   = 0x00;

	std::memset(pal01, 0, 16);
	pal01[0]  = 0x01;  // PAL01 cmd, length 1
	pal01[1]  = cream_lo;  pal01[2]  = cream_hi;   // shared color 0
	pal01[3]  = orange_lo; pal01[4]  = orange_hi;  // palette 0 color 1
	pal01[5]  = brown_lo;  pal01[6]  = brown_hi;   // palette 0 color 2
	pal01[7]  = dark_lo;   pal01[8]  = dark_hi;    // palette 0 color 3
	pal01[9]  = orange_lo; pal01[10] = orange_hi;  // palette 1 color 1
	pal01[11] = brown_lo;  pal01[12] = brown_hi;   // palette 1 color 2
	pal01[13] = dark_lo;   pal01[14] = dark_hi;    // palette 1 color 3

	std::memset(pal23, 0, 16);
	pal23[0]  = 0x09;  // PAL23 cmd (0x01 << 3 | 1)
	pal23[1]  = cream_lo;  pal23[2]  = cream_hi;   // shared color 0
	pal23[3]  = orange_lo; pal23[4]  = orange_hi;  // palette 2 color 1
	pal23[5]  = brown_lo;  pal23[6]  = brown_hi;   // palette 2 color 2
	pal23[7]  = dark_lo;   pal23[8]  = dark_hi;    // palette 2 color 3
	pal23[9]  = orange_lo; pal23[10] = orange_hi;  // palette 3 color 1
	pal23[11] = brown_lo;  pal23[12] = brown_hi;   // palette 3 color 2
	pal23[13] = dark_lo;   pal23[14] = dark_hi;    // palette 3 color 3
}

// ATTR_BLK packet that assigns palette 0 to the entire 20x18 GB screen
// (inside, border, and outside). Resets whatever attribute-file regions
// the menu had set up for its UI — without this, sub-game text drawn
// inside a former menu-UI region picks up the menu's palette index
// and can render invisibly (e.g. "PUSH START" disappearing into the
// background).
inline void BuildResetAttrBlkPacket(uint8_t pkt[16])
{
	std::memset(pkt, 0, 16);
	pkt[0] = 0x21;  // ATTR_BLK cmd (0x04 << 3 | 1 packet)
	pkt[1] = 0x01;  // one data set
	pkt[2] = 0x07;  // change inside + border + outside palettes
	pkt[3] = 0x00;  // all use palette 0
	pkt[4] = 0x00;  // X1 = 0
	pkt[5] = 0x00;  // Y1 = 0
	pkt[6] = 0x13;  // X2 = 19 (right edge inclusive)
	pkt[7] = 0x11;  // Y2 = 17 (bottom edge inclusive)
}

} // anonymous

void Emulator::UnloadROM()
{
	CartUnload(impl_->cart);
	ApuSpeakerStop(impl_->apu);
	impl_->has_rom = false;
	impl_->cgb_mode = false;
	impl_->gb_pristine.clear();
	impl_->sgb_bios_cart = false;
	impl_->link_rows[0] = impl_->link_rows[1] = false;
	impl_->sgbc_pristine.clear();
	impl_->sgbc_compat_combo = nullptr;
	impl_->sgbc_patch_name[0] = 0;
	impl_->sgb_patch_name[0] = 0;
	// Drop the staged boot ROM so the next load starts at $0100.
	impl_->boot_rom_loaded       = false;
	impl_->boot_rom_staging_size = 0;
}

bool Emulator::HasROM() const { return impl_->has_rom; }

bool Emulator::HasBattery() const
{
	return impl_->has_rom && impl_->cart.has_battery &&
	       (!impl_->cart.sram.empty() || CartHasClock(impl_->cart));
}

// Emulation > Real Time Clock: where the clock is saved, and the PC's clock or, with the
// RTC off, the date and time picked for it.
static CartRtcOptions RtcOptionsFromSettings()
{
	CartRtcOptions o;
	o.separate = Settings.GBRTCSeparate != 0;
	if (Settings.GBRTCHuC3Format <= 2)
		o.huc3 = static_cast<Huc3RtcFormat>(Settings.GBRTCHuC3Format);
	if (Settings.GBRTCOff && Settings.GBRTCTime)
		o.now = static_cast<int64_t>(Settings.GBRTCTime);
	return o;
}

bool Emulator::SaveBatteryToPath(const char *path) const
{
	if (!impl_->has_rom) return false;
	return CartSaveBatteryToPath(impl_->cart, path, RtcOptionsFromSettings());
}

bool Emulator::LoadBatteryFromPath(const char *path)
{
	if (!impl_->has_rom) return false;
	return CartLoadBatteryFromPath(impl_->cart, path, RtcOptionsFromSettings());
}

bool Emulator::TakeSramDirty()
{
	if (!impl_->has_rom) return false;
	if (!impl_->cart.sram_dirty) return false;
	impl_->cart.sram_dirty = false;
	return true;
}

// The file's bytes: the running image can carry in-memory edits (a gb_patches
// row, Super Game Boy Color's), and a hash of those would name no known game.
const uint8_t *Emulator::GetROMData() const
{
	if (!impl_->has_rom || impl_->cart.rom.empty()) return nullptr;
	if (!impl_->gb_pristine.empty()) return impl_->gb_pristine.data();
	if (!impl_->sgbc_pristine.empty()) return impl_->sgbc_pristine.data();
	return impl_->cart.rom.data();
}

size_t Emulator::GetROMSize() const
{
	if (!impl_->has_rom) return 0;
	if (!impl_->gb_pristine.empty()) return impl_->gb_pristine.size();
	if (!impl_->sgbc_pristine.empty()) return impl_->sgbc_pristine.size();
	return impl_->cart.rom.size();
}

uint8_t *Emulator::GetSRAMData()
{
	if (!impl_->has_rom || impl_->cart.sram.empty()) return nullptr;
	return impl_->cart.sram.data();
}

size_t Emulator::GetSRAMSize() const
{
	if (!impl_->has_rom) return 0;
	return impl_->cart.sram.size();
}

const uint8_t *Emulator::GBLayerMask() const
{
	if (!impl_->has_rom) return nullptr;
	PpuBreakLine(impl_->ppu, impl_->mem);
	return impl_->ppu.layer;
}

bool Emulator::IsCgb() const
{
	return impl_->has_rom && impl_->CgbActive();
}

void Emulator::SetSgbc(bool enabled)
{
	impl_->sgbc = enabled;
}

bool Emulator::Sgbc() const
{
	return impl_->sgbc;
}

const char *Emulator::SgbcPatchName() const
{
	return impl_->sgbc_patch_name;
}

void Emulator::SetSgbcTable(bool enabled)
{
	impl_->sgbc_table = enabled;
}

void Emulator::PrepareSgbcCart()
{
	Impl &im = *impl_;
	im.sgbc_patch_name[0] = 0;
	im.sgbc_pristine.clear();
	im.sgbc_compat_combo = nullptr;
	im.sgbc_quirks = 0;
	if (!im.sgbc || !im.has_rom || im.cart.rom.size() < 0x150) return;
	std::vector<uint8_t> &rom = im.cart.rom;

	// Everything below rewrites the image in memory, so keep the file's bytes
	// for the hashes and for the compatibility-palette pick, which reads the
	// licensee bytes the marker overwrites.
	im.sgbc_pristine = rom;
	im.sgbc_compat_combo = CgbCompatCombo(im.sgbc_pristine.data(), im.sgbc_pristine.size());

	// A Sachen cart scrambles its header window; the boot ROM sees it
	// through the mapper, so leave it be. MMM01's real header is the menu
	// bank's, at the end of ROM.
	if (im.cart.mbc.type == MbcType::SachenMMC1) return;
	const size_t base = (im.cart.mbc.type == MbcType::MMM01 && rom.size() >= 0x8000)
	                  ? rom.size() - 0x8000 : 0;
	if (base + 0x150 > rom.size()) return;

	// The BIOS honours packets only from a cart flagged $03/$33 and keys its
	// pane only on the marker; all three reach it in the boot ROM's header
	// packets. The header checksum keeps a real boot-ROM dump from locking up.
	uint8_t *h = rom.data() + base;
	h[0x146] = 0x03;
	h[0x14B] = 0x33;
	h[0x14A] = kSgbcHeaderMarker;
	uint8_t sum = 0;
	for (int i = 0x134; i <= 0x14C; ++i) sum = static_cast<uint8_t>(sum - h[i] - 1);
	h[0x14D] = sum;

	// Per-game edits from the built-in table (sgbc_patches.cpp). Plain
	// snprintf: the win32 port maps it through a macro.
	const CartPatch *p = im.sgbc_table ? FindSgbcCartPatch(rom.data(), rom.size()) : nullptr;
	if (p) im.sgbc_quirks = p->quirks;
	if (p && ApplyCartPatch(*p, rom.data(), rom.size()))
		snprintf(im.sgbc_patch_name, sizeof im.sgbc_patch_name, "%s", p->name);
}

const char *Emulator::SgbPatchName() const
{
	return impl_->sgb_patch_name;
}

void Emulator::PrepareBiosCart()
{
	Impl &im = *impl_;
	im.sgb_patch_name[0] = 0;
	// Look the cart up before PrepareSgbcCart rewrites its header.
	const GbCartPatch *p = (im.has_rom && im.sgbc_table)
	                     ? FindSgbCartPatch(im.cart.rom.data(), im.cart.rom.size()) : nullptr;
	PrepareSgbcCart();
	im.sgb_bios_cart = im.has_rom;
	SetLinkCartPatches(LinkCartPatchesWanted());
	if (!p) return;
	std::vector<uint8_t> &rom = im.cart.rom;
	// Hashes read the file's bytes, so keep them if nothing kept them yet.
	if (im.gb_pristine.empty() && im.sgbc_pristine.empty()) im.gb_pristine = rom;
	if (ApplyGbCartPatch(*p, rom.data(), rom.size()))
		snprintf(im.sgb_patch_name, sizeof im.sgb_patch_name, "%s", p->name);
}

void Emulator::SetCgbOverride(int mode)
{
	impl_->cgb_override = (mode < 0) ? -1 : (mode ? 1 : 0);
}

void Emulator::SetHostBiosMode(int mode)
{
	impl_->host_bios_mode = (mode < 0) ? -1 : (mode ? 1 : 0);
}

void Emulator::SetSuppressNrxGlitches(int mode)
{
	impl_->host_nrx_glitch = (mode < 0) ? -1 : (mode ? 1 : 0);
}

void Emulator::SetHwRevision(int cgb_rev, int dmg_08)
{
	impl_->host_rev_cgb = (cgb_rev < 0 || cgb_rev > 2) ? -1 : cgb_rev;
	impl_->host_rev_dmg = (dmg_08 < 0) ? -1 : (dmg_08 ? 1 : 0);
}

uint32_t Emulator::AudioRawChanges() const
{
	return impl_->apu.raw_changes;
}

void Emulator::SetHostMute(int mode)
{
	impl_->host_mute = (mode < 0) ? -1 : (mode ? 1 : 0);
}

bool Emulator::IsCgbRender() const
{
	return impl_->has_rom && impl_->ppu.cgb;
}

const uint16_t *Emulator::CgbColorFB() const
{
	PpuBreakLine(impl_->ppu, impl_->mem);
	return impl_->has_rom ? impl_->ppu.color_fb : nullptr;
}

bool Emulator::CartFlags(uint8_t *cgb_flag, uint8_t *sgb_flag) const
{
	if (cgb_flag) *cgb_flag = impl_->has_rom ? impl_->cart.header.cgb_flag : 0;
	if (sgb_flag) *sgb_flag = impl_->has_rom ? impl_->cart.header.sgb_flag : 0;
	return impl_->has_rom;
}

uint32_t Emulator::CurrentRomBank() const
{
	return impl_->has_rom ? impl_->cart.mbc.rom_bank : 0;
}

const uint8_t *Emulator::DebugVRAM() const
{
	PpuBreakLine(impl_->ppu, impl_->mem);   // the caller may write through it
	return impl_->has_rom ? impl_->ppu.vram : nullptr;
}

const uint8_t *Emulator::DebugOAM() const
{
	PpuBreakLine(impl_->ppu, impl_->mem);   // the caller may write through it
	return impl_->has_rom ? impl_->ppu.oam : nullptr;
}

const uint8_t *Emulator::DebugCgbBgPal() const
{
	PpuBreakLine(impl_->ppu, impl_->mem);   // the caller may write through it
	return impl_->has_rom ? impl_->ppu.bg_pal : nullptr;
}

const uint8_t *Emulator::DebugCgbObjPal() const
{
	PpuBreakLine(impl_->ppu, impl_->mem);   // the caller may write through it
	return impl_->has_rom ? impl_->ppu.obj_pal : nullptr;
}

void Emulator::SetCgbObjPaletteBytes(unsigned off, const uint8_t *data, unsigned n)
{
	uint8_t *ram = const_cast<uint8_t *>(DebugCgbObjPal());
	for (unsigned k = 0; ram && k < n && off + k < 64; ++k) ram[off + k] = data[k];
}

const uint16_t *Emulator::DebugSgbActivePalettes() const
{
	return impl_->has_rom ? &impl_->sgb_state.active[0].colors[0] : nullptr;
}

const uint8_t *Emulator::DebugSgbAttrMap() const
{
	return impl_->has_rom ? impl_->sgb_state.attr_map : nullptr;
}

void Emulator::DebugGetPpuRegs(uint8_t out[12]) const
{
	const Ppu &p = impl_->ppu;
	out[0]  = p.lcdc; out[1]  = p.stat; out[2]  = p.scy;  out[3]  = p.scx;
	out[4]  = p.ly;   out[5]  = p.lyc;  out[6]  = p.bgp;  out[7]  = p.obp0;
	out[8]  = p.obp1; out[9]  = p.wy;   out[10] = p.wx;   out[11] = p.vbk;
}

void Emulator::SetLayerEnabled(int layer, bool enabled)
{
	PpuBreakLine(impl_->ppu, impl_->mem);
	switch (layer)
	{
		case 0: impl_->ppu.show_bg     = enabled; break;
		case 1: impl_->ppu.show_window = enabled; break;
		case 2: impl_->ppu.show_obj    = enabled; break;
	}
}

void Emulator::SetNoSpriteLimit(bool enabled)
{
	PpuBreakLine(impl_->ppu, impl_->mem);
	impl_->ppu.no_sprite_limit = enabled;
}

bool Emulator::GetLayerEnabled(int layer) const
{
	switch (layer)
	{
		case 0: return impl_->ppu.show_bg;
		case 1: return impl_->ppu.show_window;
		case 2: return impl_->ppu.show_obj;
	}
	return true;
}

uint8_t Emulator::PeekRAByte(uint32_t addr) const
{
	if (!impl_->has_rom) return 0;

	// Native GB address space (0x0000-0xFFFF). Cart accesses go through
	// the MBC mapper, which is side-effect-free for reads. Other regions
	// read raw backing storage — no I/O reads, no PPU bus contention.
	if (addr < 0x10000)
	{
		const uint16_t a = static_cast<uint16_t>(addr);
		if (a < 0x8000)
			return MbcRead(const_cast<MbcState &>(impl_->cart.mbc),
			               impl_->cart.rom, impl_->cart.sram, a, impl_->cart.mbc1_multicart);
		if (a < 0xA000)        // VRAM — not exposed (would need PPU sync)
			return 0;
		if (a < 0xC000)        // External cart RAM (current bank)
			return MbcRead(const_cast<MbcState &>(impl_->cart.mbc),
			               impl_->cart.rom, impl_->cart.sram, a, impl_->cart.mbc1_multicart);
		if (a < 0xE000)        // WRAM 0xC000-0xDFFF
			return impl_->mem.wram[a - 0xC000];
		if (a < 0xFE00)        // Echo RAM mirrors C000-DDFF
			return impl_->mem.wram[a - 0xE000];
		if (a < 0xFEA0)        // OAM — not exposed
			return 0;
		if (a < 0xFF00)        // Unusable
			return 0;
		if (a < 0xFF80)        // Hardware I/O — skip (side-effecting)
			return 0;
		if (a < 0xFFFF)        // HRAM 0xFF80-0xFFFE
			return impl_->mem.hram[a - 0xFF80];
		return impl_->mem.ie;  // 0xFFFF interrupt enable
	}

	// Extended bank window 0x10000-0x33FFF.
	//   0x10000-0x15FFF — GBC system RAM banks 2-7.
	//   0x16000-0x33FFF — Cartridge SRAM banks 1-15 (each 0x2000 bytes).
	if (addr < 0x16000)
		return impl_->mem.wram[0x2000 + (addr - 0x10000)];
	if (addr < 0x34000)
	{
		const uint32_t off = addr - 0x16000;
		const uint32_t bank = 1 + (off / 0x2000);
		const uint32_t in_bank = off % 0x2000;
		const uint32_t flat = bank * 0x2000 + in_bank;
		if (flat < impl_->cart.sram.size())
			return impl_->cart.sram[flat];
		return 0;
	}
	return 0;
}

uint8_t Emulator::CheatRead(uint32_t addr) const
{
	if (!impl_->has_rom) return 0;

	if (addr & 0x01000000)
	{
		const uint32_t ofs = addr & 0x00FFFFFF;
		return ofs < impl_->cart.rom.size() ? impl_->cart.rom[ofs] : 0;
	}

	if (addr < 0x10000)
	{
		const uint16_t a = static_cast<uint16_t>(addr);
		if (a < 0x8000)
			return MbcRead(const_cast<MbcState &>(impl_->cart.mbc),
			               impl_->cart.rom, impl_->cart.sram, a, impl_->cart.mbc1_multicart);
		if (a < 0xA000)        // VRAM — not exposed
			return 0;
		if (a < 0xC000)        // Cart SRAM bank 0, fixed, ignores RAM-enable
		{
			const uint32_t ofs = a - 0xA000;
			return ofs < impl_->cart.sram.size() ? impl_->cart.sram[ofs] : 0;
		}
		if (a < 0xE000)
			return impl_->mem.wram[a - 0xC000];
		if (a < 0xFE00)        // Echo RAM
			return impl_->mem.wram[a - 0xE000];
		if (a >= 0xFF80 && a < 0xFFFF)
			return impl_->mem.hram[a - 0xFF80];
		return 0;
	}

	if (addr < 0x16000)        // CGB WRAM banks 2-7
		return impl_->mem.wram[0x2000 + (addr - 0x10000)];
	if (addr < 0x34000)        // Cart SRAM banks 1-15
	{
		const uint32_t ofs = 0x2000 + (addr - 0x16000);
		return ofs < impl_->cart.sram.size() ? impl_->cart.sram[ofs] : 0;
	}
	return 0;
}

void Emulator::CheatWrite(uint32_t addr, uint8_t value)
{
	if (!impl_->has_rom) return;

	if (addr & 0x01000000)
	{
		const uint32_t ofs = addr & 0x00FFFFFF;
		if (ofs < impl_->cart.rom.size())
			impl_->cart.rom[ofs] = value;
		return;
	}

	if (addr < 0x10000)
	{
		const uint16_t a = static_cast<uint16_t>(addr);
		if (a < 0x4000)        // ROM bank 0 patch
		{
			if (a < impl_->cart.rom.size())
				impl_->cart.rom[a] = value;
			return;
		}
		if (a < 0xA000)        // Switchable ROM / VRAM — not writable here
			return;
		if (a < 0xC000)        // Cart SRAM bank 0
		{
			const uint32_t ofs = a - 0xA000;
			if (ofs < impl_->cart.sram.size())
			{
				impl_->cart.sram[ofs] = value;
				impl_->cart.sram_dirty = true;
			}
			return;
		}
		if (a < 0xE000)
		{
			impl_->mem.wram[a - 0xC000] = value;
			return;
		}
		if (a < 0xFE00)        // Echo RAM
		{
			impl_->mem.wram[a - 0xE000] = value;
			return;
		}
		if (a >= 0xFF80 && a < 0xFFFF)
			impl_->mem.hram[a - 0xFF80] = value;
		return;
	}

	if (addr < 0x16000)
	{
		impl_->mem.wram[0x2000 + (addr - 0x10000)] = value;
		return;
	}
	if (addr < 0x34000)
	{
		const uint32_t ofs = 0x2000 + (addr - 0x16000);
		if (ofs < impl_->cart.sram.size())
		{
			impl_->cart.sram[ofs] = value;
			impl_->cart.sram_dirty = true;
		}
	}
}

uint8_t *Emulator::CheatWRAM(uint32_t *size) const
{
	if (!impl_->has_rom) { *size = 0; return nullptr; }
	*size = impl_->cgb_mode ? 0x8000 : 0x2000;
	return impl_->mem.wram;
}

uint8_t *Emulator::CheatSRAM(uint32_t *size) const
{
	if (!impl_->has_rom || impl_->cart.sram.empty()) { *size = 0; return nullptr; }
	*size = static_cast<uint32_t>(impl_->cart.sram.size());
	return impl_->cart.sram.data();
}

uint8_t *Emulator::CheatHRAM(uint32_t *size) const
{
	if (!impl_->has_rom) { *size = 0; return nullptr; }
	*size = sizeof(impl_->mem.hram);
	return impl_->mem.hram;
}

const uint8_t *Emulator::CheatROM(uint32_t *size) const
{
	if (!impl_->has_rom || impl_->cart.rom.empty()) { *size = 0; return nullptr; }
	*size = static_cast<uint32_t>(impl_->cart.rom.size());
	return impl_->cart.rom.data();
}

void Emulator::SetRunMode(RunMode m)
{
	if (m == impl_->run_mode) return;  // idempotent — avoids re-pushing clock
	impl_->run_mode = m;
	// SGB1 runs the GB at SNES_master / 5 = 4.295455 MHz (~2.4% faster
	// than DMG); SGB2 and DMG both run at the authentic 4.194304 MHz.
	// The APU uses this to keep cycles_per_sample correct so audio plays
	// at the right pitch in every mode.
	const int32_t clock = (m == RunMode::SGB) ? 4295455 : 4194304;
	ApuSetClockHz(impl_->apu, clock);
	// The DRC operating point moved with the clock (SGB1 vs the rest is a
	// 2.4% swing) — jump the integrator there instead of tracking across.
	impl_->drc_integ = DrcSteadyStateCorr(impl_->cgb_mode, m);
}
RunMode Emulator::GetRunMode() const { return impl_->run_mode; }

void Emulator::SetForceModel(uint8_t m)
{
	impl_->force_model = (m <= 3) ? m : 0;
}

void Emulator::RunFrame()
{
	if (!impl_->has_rom) return;

	impl_->ppu.frame_ready = false;
	impl_->apu.suppress_nrx2_glitch = impl_->SuppressNrxGlitches();

	// Cycle budget per SNES frame depends on run mode and the user
	// overclock/underclock knob:
	//   SGB1: SNES master clock / 5 = 4.2955 MHz (2.4% faster than real GB)
	//   SGB2: exact GB clock         = 4.1943 MHz
	//   DMG:  exact GB clock         = 4.1943 MHz
	// At NTSC SNES refresh (60.099 fps) that's ~71485 / 69801 T-cycles per
	// SNES frame. Clamp the multiplier to a sane range so users can't
	// accidentally freeze the emulator with a 0x or 1000x setting.
	constexpr double SNES_FPS = 60.09881389744051;
	double base_hz;
	if (impl_->cgb_mode)
	{
		base_hz = 4194304.0;
	}
	else switch (impl_->run_mode)
	{
		case RunMode::SGB:  base_hz = 21477272.727272 / 5.0; break;
		case RunMode::SGB2: base_hz = 4194304.0;             break;
		case RunMode::DMG:
		default:            base_hz = 4194304.0;             break;
	}

	float mul = impl_->clock_mul;
	if (mul < 0.10f) mul = 0.10f;
	if (mul > 8.00f) mul = 8.00f;

	const double   per_frame = (base_hz / SNES_FPS) * static_cast<double>(mul);
	const int32_t  budget    = static_cast<int32_t>(per_frame);

	// Run roughly one SNES-frame of GB cycles, but STOP at the first completed
	// frame so BlitScreen reads a clean, untorn framebuffer. SGB1's budget
	// exceeds one GB frame (~71473 > 70224 T-cycles), so a single
	// RunCycles(budget) overshoots ~2.77 lines into the NEXT frame and
	// overwrites the top of the framebuffer; the safety loop below never
	// corrected this because frame_ready had already latched during the
	// overshoot, so BlitScreen saw a tear that rolled down the screen each
	// frame. Frame-locking to the first VBlank pins BIOS-less output to exactly
	// one GB frame per SNES frame: no tear, and the temporal blend always pairs
	// adjacent frames.
	int32_t remaining = budget;
	while (remaining > 0 && !impl_->ppu.frame_ready)
	{
		const int32_t chunk = remaining < 456 ? remaining : 456;
		RunCycles(chunk);
		remaining -= chunk;
	}

	// Undershoot case (SGB2/DMG budgets fall ~0.95 lines short of VBlank): keep
	// stepping single scanlines until the frame completes. Only while the
	// LCD is on — with it off the PPU parks in HBlank and frame_ready can
	// never latch, so an unguarded loop burns a SECOND full frame of
	// cycles every host frame for the whole fade/transition: the game runs
	// 2x fast and the APU floods its ring (dropped samples = crackle) and
	// winds the DRC integrator to its rail, which then took minutes of
	// audible ring-bottom underruns to unwind.
	// Not while the first frame after LCD-on is hidden (present_hold): it shows
	// nothing, and running on to its VBlank puts this frame ahead of real time.
	int32_t safety = 70224;
	while (!impl_->ppu.frame_ready && safety > 0 && (impl_->ppu.lcdc & 0x80) &&
	       !impl_->ppu.present_hold)
	{
		RunCycles(456);
		safety -= 456;
	}

	// Frame-locking pins GB time to the host's frame cadence, not the GB's
	// authentic 59.73 Hz, so APU sample production drifts from the host's
	// fixed-rate drain; lock production to the drain by steering the APU's
	// effective clock until the ring buffer fill holds at its setpoint.
	// While muted the host discards the ring instead of draining it at the
	// playback rate, so the fill level carries no rate signal — skip the
	// controller update rather than winding up the integrator.
	if (impl_->Muted())
		return;
	const uint32_t head = impl_->apu.sample_head;
	const uint32_t tail = impl_->apu.sample_tail;
	const uint32_t fill = (head >= tail) ? (head - tail)
	                                     : (APU_SAMPLE_BUF_SIZE - tail + head);
	const double err = static_cast<double>(fill) / APU_SAMPLE_BUF_SIZE - 0.125;
	impl_->drc_integ += 5e-5 * err;
	if (impl_->drc_integ >  0.03) impl_->drc_integ =  0.03;
	if (impl_->drc_integ < -0.03) impl_->drc_integ = -0.03;
	double corr = 0.02 * err + impl_->drc_integ;
	if (corr >  0.03) corr =  0.03;
	if (corr < -0.03) corr = -0.03;
	ApuSetClockHz(impl_->apu, static_cast<int32_t>(base_hz * (1.0 + corr) + 0.5));
}

// ===================================================================
// Border-capture diagnostic OSD (temporary — remove once DK Japan and
// a couple other reference games confirm the capture path is correct).
// Counters + latest captured/packet metadata are pushed once per frame
// via S9xMessage, using the same temporary-timeout-bump pattern as the
// BIOS-mode diagnostic OSD removed in bd2a5479.
// ===================================================================
struct SgbDbg
{
	uint32_t pkt_chr      = 0;
	uint32_t pkt_pct      = 0;
	uint32_t cap_fired    = 0;
	uint8_t  last_param   = 0;
	uint8_t  last_lcdc    = 0;
	uint8_t  last_scx     = 0;
	uint8_t  last_scy     = 0;
	uint8_t  last_bgp     = 0;
	uint8_t  last_dec[8]  = {};
	// Ring of the last 8 command IDs that reached OnSgbCommandInternal,
	// in chronological order (cmd_ring[0] = oldest). Lets us see
	// exactly what DK sent when chr/pct stay at 0 — e.g., is it just
	// MASK_EN/PAL01 or is there really no CHR_TRN coming?
	uint8_t  cmd_ring[8]  = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
	uint32_t cmd_count    = 0;

	// Raw $FF00 traffic from the GB. Lets us tell apart "GB is
	// silently HALTing without trying to send packets" (these
	// counters frozen at boot-ROM totals) from "GB is bit-banging
	// but our decoder is dropping packets" (joy_writes climbs but
	// rst_pulses doesn't, or rst_pulses climbs but rcv doesn't).
	uint32_t joy_writes   = 0;   // total GB writes to $FF00
	uint32_t rst_pulses   = 0;   // count of $00 (P14=0,P15=0) writes
};
static SgbDbg g_sgb_dbg;

static void DbgPushCmd(uint8_t cmd)
{
	const uint32_t i = g_sgb_dbg.cmd_count;
	if (i < 8)
	{
		g_sgb_dbg.cmd_ring[i] = cmd;
	}
	else
	{
		// Shift left, append at the end.
		for (int k = 0; k < 7; ++k)
			g_sgb_dbg.cmd_ring[k] = g_sgb_dbg.cmd_ring[k + 1];
		g_sgb_dbg.cmd_ring[7] = cmd;
	}
	++g_sgb_dbg.cmd_count;
}

// Append bytes as hex (space every 4) to a trace line under construction.
static int TraceHex(char *dst, size_t cap, int at, const uint8_t *b, uint32_t n)
{
	for (uint32_t i = 0; i < n && at + 4 < (int)cap; ++i)
		at += snprintf(dst + at, cap - (size_t)at, (i & 3) ? "%02X" : " %02X", b[i]);
	return at;
}


// Reconstruct 4 KB of byte data from the rendered GB frame. The SGB
// streams the LCD as 20 tiles per row, top-down (never a 16x16 corner -
// see the DK '94 border), so 256 GB tiles' worth spans the first 12.8
// tile rows. Output bytes are in canonical GB-tile order — exactly the
// sequence CHR_TRN / PCT_TRN delivers to the SGB BIOS over the LCD.
static void DecodeBorderCapture(const uint8_t *raw_fb, uint8_t *out_4kb)
{
	for (int i = 0; i < 256; ++i)
	{
		const int tx = i % 20, ty = i / 20;
		{
			uint8_t *tile_out = &out_4kb[i * 16];
			for (int row = 0; row < 8; ++row)
			{
				uint8_t plane0 = 0, plane1 = 0;
				for (int px = 0; px < 8; ++px)
				{
					const uint8_t pix = static_cast<uint8_t>(
						raw_fb[(ty * 8 + row) * GB_SCREEN_WIDTH + (tx * 8 + px)] & 0x03);
					const int bit = 7 - px;
					if (pix & 1) plane0 = static_cast<uint8_t>(plane0 | (1u << bit));
					if (pix & 2) plane1 = static_cast<uint8_t>(plane1 | (1u << bit));
				}
				tile_out[row * 2 + 0] = plane0;
				tile_out[row * 2 + 1] = plane1;
			}
		}
	}
}

void Emulator::RunCycles(int32_t tcycles)
{
	if (!impl_->has_rom) return;
	if (tcycles <= 0) return;
	impl_->apu.suppress_nrx2_glitch = impl_->SuppressNrxGlitches();

	// The SGB BIOS boots even a CGB-capable cart as a plain DMG game (no
	// bank-1 attributes, no CGB palettes); rendering it as CGB would read
	// garbage. Gate the color path off whenever the BIOS is driving.
	{
		const bool cgb = impl_->CgbActive();
		const bool compat = cgb && impl_->dmg_compat_cgb &&
			(!impl_->mem.boot_rom_enabled || (impl_->mem.key0 & 0x04));
		if (cgb != impl_->ppu.cgb || compat != impl_->ppu.dmg_compat)
			PpuTouch(impl_->ppu, impl_->mem);
		impl_->ppu.cgb = cgb;
		impl_->ppu.dmg_compat = compat;
	}
	impl_->ppu.lcd_panel = !impl_->BiosMode() &&
		(impl_->cgb_mode || impl_->run_mode == RunMode::DMG);

	// MMM01 multicart just locked into game-mode — inject the SGB
	// default ("Mario") palette packets so the picked sub-game gets
	// proper SGB-style colorization instead of inheriting the menu
	// title's misapplied palette, fed straight into our own dispatcher.
	// With a boot ROM the ICD2 gets nothing: it only carries packets the cart sends.
	if (impl_->cart.mbc.mmm01_just_locked)
	{
		impl_->cart.mbc.mmm01_just_locked = false;
		if (!impl_->boot_rom_loaded)
		{
			uint8_t pal01[16], pal23[16], attr_blk[16];
			BuildSgbDefaultPalettePackets(pal01, pal23);
			BuildResetAttrBlkPacket(attr_blk);
			OnSgbCommandInternal(0x00, pal01,    16);
			OnSgbCommandInternal(0x01, pal23,    16);
			OnSgbCommandInternal(0x04, attr_blk, 16);
		}
	}

	// CPU-driven machine-cycle interleave. Cpu::Step advances the world
	// (timer in the CPU clock domain, PPU/APU in real time — see MemTick)
	// one M-cycle at a time BEFORE each of its bus accesses, so every read
	// and write observes PPU/timer/APU state at its exact hardware cycle.
	// STAT/VBlank IRQs raised by PPU transitions inside an instruction are
	// serviced at the next instruction boundary, matching the SM83.
	//
	// An instruction can overshoot the requested budget by a few dots, so
	// the target is a persistent absolute credit (run_target) and the
	// excess is deducted from the next call - if we have already run past
	// the new target the loop below simply does nothing this time.
	//
	// It must NOT be re-anchored to the current position here: overshoot
	// is the normal case, so clamping it away forgives the excess on every
	// call. In BIOS mode the SNES re-syncs on every ICD2 access, often only
	// a dot or two at a time, and forgiving 4-24 dots each time runs the GB
	// far faster than the SNES asked for - which is the "bank-read timing
	// against our slice writes" drift S9xSGBTickSnes warns about, and shows
	// up as torn rows. Reset() and the savestate load re-anchor it; those
	// are the only real discontinuities.
	int64_t target_t = impl_->run_target + tcycles;
	impl_->run_target = target_t;

	impl_->mem.free_run = 0;   // the host may have changed anything
	impl_->apu.ff_turbo = S9xSGBSpedUp();
	while (impl_->ppu.t_cycles < target_t)
	{
		const bool was_boot = impl_->mem.boot_rom_enabled;
		impl_->cpu.Step(impl_->mem);
		if (impl_->cpu.State().halted && impl_->ppu.t_cycles < target_t)
			impl_->cpu.Sleep(impl_->mem, target_t - impl_->ppu.t_cycles);

		if (was_boot && !impl_->mem.boot_rom_enabled &&
		    !impl_->boot_handoff_captured)
		{
			// Boot chronology: the master's cart starts HERE. The seat
			// hold must release at this same instant or the cores part.
			if (SerialTraceEnabled())
			{
				char bmsg[80];
				snprintf(bmsg, sizeof bmsg, "boot: master handoff t=%lld f=%u",
				         (long long)impl_->cpu.State().t_cycles,
				         impl_->ppu.frame_no);
				SerialTraceMsg(bmsg);
			}
			// Super Game Boy Color: the SGB boot ROM hands off DMG-style
			// register state, so patch in what a Color hands the cart. The
			// boot ROM itself must still run — the BIOS validates the cart
			// from the logo it scrolls.
			if (impl_->sgbc && impl_->cgb_mode)
				impl_->SgbcHandoff();
			impl_->boot_handoff_captured = true;
			impl_->boot_handoff_regs     = impl_->cpu.State().r;
		}
	}
	ApuSettle(impl_->apu);

	if (impl_->sgbc && impl_->ppu.cgb)
	{
		const uint8_t ly = impl_->ppu.ly;
		if (ly < GB_SCREEN_HEIGHT && impl_->ppu.bgp == 0 &&
		    impl_->ppu.obp0 == 0 && impl_->ppu.obp1 == 0)
			impl_->cgb_blank_run = true;
		if (ly >= GB_SCREEN_HEIGHT && impl_->cgb_overlay_ly < GB_SCREEN_HEIGHT)
		{
			std::memcpy(impl_->cgb_overlay_fb, impl_->ppu.color_fb,
			            sizeof impl_->cgb_overlay_fb);
			impl_->cgb_overlay_valid = true;
			impl_->cgb_overlay_bgp   = impl_->ppu.bgp;
			impl_->cgb_overlay_lcdc  = impl_->ppu.lcdc;
			impl_->cgb_overlay_obp0  = impl_->ppu.obp0;
			impl_->cgb_overlay_obp1  = impl_->ppu.obp1;
			impl_->cgb_overlay_blank_any = impl_->cgb_blank_run;
			impl_->cgb_blank_run = false;
		}
		impl_->cgb_overlay_ly = ly;
	}

	if (impl_->border_capture.cmd != 0 &&
	    impl_->ppu.frame_ready)
	{
		if (impl_->border_capture.skip)
		{
			// Not this frame: re-arm the vblank wait exactly like the
			// command write does.
			--impl_->border_capture.skip;
			impl_->ppu.frame_ready = false;
			return;
		}
		uint8_t decoded[4096];
		DecodeBorderCapture((impl_->sgbc && impl_->ppu.cgb) ? impl_->sgbc_trn.Frame()
		                                                    : impl_->ppu.raw_framebuffer, decoded);
		const uint8_t cmd = impl_->border_capture.cmd;
		++g_sgb_dbg.cap_fired;
		if (SerialTraceEnabled())
		{
			uint32_t sum = 0;
			for (int i = 0; i < 4096; ++i) sum = sum * 31 + decoded[i];
			const int ts = SerialGetTraceSeat();
			char m[200];
			int  n = snprintf(m, sizeof m, "sgbcap p%d f=%u c=%02X lag=%u sum=%08X",
			                  impl_->mem.sgb_feed ? 1 : (ts >= 0 ? ts + 1 : 0),
			                  impl_->ppu.frame_no, impl_->border_capture.cmd,
			                  impl_->ppu.frame_no - impl_->border_capture.staged_frame,
			                  sum);
			n = TraceHex(m, sizeof m, n, decoded, 10);
			SerialTraceMsg(m);
		}
		SgbHandleCommand(impl_->sgb_state, impl_->border_capture.cmd,
		                 impl_->border_capture.pkt, 16,
		                 decoded, impl_->ppu.framebuffer);
		++impl_->border_plane;
		if (cmd == 0x14) ++impl_->border_pct;
		impl_->border_capture.cmd = 0;
		// Don't clear frame_ready here — RunFrame's run-to-vblank loop
		// reads it to know the frame completed. The tail can't re-fire
		// because the capture is idle now.
	}
}

const FrameBuffer &Emulator::GetFrameBuffer() const
{
	PpuBreakLine(impl_->ppu, impl_->mem);   // a line read halfway shows its pixels so far
	return impl_->fb;
}

uint32_t Emulator::BorderTransferCount() const { return impl_->border_transfers; }

uint32_t Emulator::BorderPlaneVersion() const { return impl_->border_plane; }
uint32_t Emulator::BorderPctCount() const     { return impl_->border_pct; }

void Emulator::GetStatus(char *buf, size_t cap) const
{
	if (!buf || cap == 0) return;
	const CpuState &s = impl_->cpu.State();
	const Emulator::Impl::Icd2 &icd = impl_->icd2;

	const uint8_t *p0 = icd.pkt0_bytes;
	const uint8_t *b0 = icd.byte0_log;
	const uint8_t *rv = icd.last_r7000_vals;
	snprintf(buf, cap,
	         "GBPC=%04X ctrl=%02X pkts=%u F1=%u ly=%u "
	         "b0s=%02X%02X%02X%02X%02X%02X "
	         "p0=%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X "
	         "r7000_ring=%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X "
	         "R:6002=%u 7000=%u W:6001=%u 6003=%u "
	         "chr=%u pct=%u cap=%u sgbc=%u "
	         "cmds=%02X%02X%02X%02X%02X%02X%02X%02X",
	              s.r.pc, icd.control,
	              icd.packets_received,
	              icd.f1_packets,
	              static_cast<unsigned>(impl_->ppu.ly),
	              b0[0], b0[1], b0[2], b0[3], b0[4], b0[5],
	              p0[0],  p0[1],  p0[2],  p0[3],  p0[4],  p0[5],  p0[6],  p0[7],
	              p0[8],  p0[9],  p0[10], p0[11], p0[12], p0[13], p0[14], p0[15],
	              rv[0],  rv[1],  rv[2],  rv[3],  rv[4],  rv[5],  rv[6],  rv[7],
	              rv[8],  rv[9],  rv[10], rv[11], rv[12], rv[13], rv[14], rv[15],
	              icd.r_6002, icd.r_7000,
	              icd.w_6001, icd.w_6003,
	              g_sgb_dbg.pkt_chr, g_sgb_dbg.pkt_pct, g_sgb_dbg.cap_fired,
	              impl_->sgbc ? 1u : 0u,
	              g_sgb_dbg.cmd_ring[0], g_sgb_dbg.cmd_ring[1],
	              g_sgb_dbg.cmd_ring[2], g_sgb_dbg.cmd_ring[3],
	              g_sgb_dbg.cmd_ring[4], g_sgb_dbg.cmd_ring[5],
	              g_sgb_dbg.cmd_ring[6], g_sgb_dbg.cmd_ring[7]);
}

// ICD2 register mirrors repeat every 16 bytes across each kB window
// ($6000-$67FF, $7000-$77FF, $7800-$7FFF). Matches real SGB hardware.
static inline uint16_t Icd2Mask(uint16_t addr) { return addr & 0xF80F; }

uint8_t Emulator::GetICD2(uint16_t addr)
{
	if (!impl_) return 0xFF;
	const uint16_t a = Icd2Mask(addr);
	Emulator::Impl::Icd2 &icd = impl_->icd2;
	icd.last_read_addr = a;
	switch (a)
	{
		case 0x6000: icd.r_6000++; break;
		case 0x6002: icd.r_6002++; break;
		case 0x6003: icd.r_6003++; break;
		case 0x600F: icd.r_600F++; break;
		default:
			if      (a >= 0x7000 && a <= 0x700F) icd.r_7000++;
			else if (a >= 0x7800 && a <= 0x780F) icd.r_7800++;
			break;
	}

	// $7000-$700F — the packet buffer; reading $7000 clears the $6002 flag (fullsnes).
	if (a >= 0x7000 && a <= 0x700F)
	{
		const uint8_t b = icd.r7000_buf[a & 0x0F];
		if (a == 0x7000 && icd.queue_count)
		{
			icd.queue_count = 0;
			if (SerialTraceEnabled())
			{
				char m[120];
				int  n = snprintf(m, sizeof m, "sgbpop sf=%u f=%u", IPPU.TotalEmulatedFrames, impl_->ppu.frame_no);
				n = TraceHex(m, sizeof m, n, icd.r7000_buf, 16);
				SerialTraceMsg(m);
			}
		}
		// Trace: log into ring so OSD can see what our ICD2 actually
		// served for the last drain attempts.
		icd.last_r7000_vals[icd.last_r7000_idx & 0x0F] = b;
		icd.last_r7000_idx++;
		return b;
	}
	// $7800-$780F — GB frame char-transfer window. Streams bit-plane
	// bytes from the live 4-bank capture ring (lcd_ring), selected by
	// lcd_row_select. Layout per bank: 20 tiles × 8 rows × 2 planes =
	// 320 bytes of real data, then $FF padding to 512 before wrap.
	// Reading from the live ring (not the end-of-frame framebuffer)
	// is what lets the BIOS capture the boot animation's Nintendo logo
	// scroll — the BIOS reads $7800 while the GB is still mid-drawing.
	if (a >= 0x7800 && a <= 0x780F)
	{
		icd.lcd_reads++;
		const uint16_t pos = icd.read_position;
		icd.read_position  = static_cast<uint16_t>((icd.read_position + 1) & 0x1FF);
		if (pos >= 320)
			return 0xFF;

		if (impl_->mem.boot_rom_enabled)
			return 0x00;

		const uint8_t bank  = static_cast<uint8_t>(icd.lcd_row_select & 0x03);
		const uint8_t row   = static_cast<uint8_t>((pos >> 1) & 0x07);
		const uint8_t col   = static_cast<uint8_t>(pos >> 4);
		const uint8_t shift = static_cast<uint8_t>(pos & 0x01);
		const uint8_t *src  = &icd.lcd_ring[bank][row * 160 + col * 8];
		uint8_t data = 0;
		for (int i = 0; i < 8; ++i)
			data |= static_cast<uint8_t>(((src[i] >> shift) & 0x01) << (7 - i));
		return data;
	}

	switch (a)
	{
		case 0x6000:
			// Mesen2 SuperGameboy.cpp: `(_row & ~0x07) | _bank` — high bits
			// are the GB-driven row counter, low bits are the GB-driven
			// bank counter (cycles 0→1→2→3→0 every 8 GB scanlines). The
			// BIOS uses the bank rotation to detect when a fresh bank is
			// ready to drain.
			return static_cast<uint8_t>((icd.sgb_row_latched & 0xF8) | (icd.sgb_bank_latched & 0x03));
		case 0x6002:
		{
			// Lazy-stage the next synth packet once the buffer is read (no-op
			// when a real boot ROM is running — synth_remaining stays 0).
			if (icd.queue_count == 0 && icd.synth_remaining > 0)
				IcdStageNextSynth(icd);
			// Only the flag: reading $7000 clears it (fullsnes; Mesen SuperGameboy.cpp).
			return icd.queue_count ? 0x01 : 0x00;
		}
		case 0x6003: return icd.control;    // R/W — some BIOS paths verify writes
		case 0x600F: return 0x21;           // BIOS version byte (bsnes / Mesen return $21)
	}
	return 0x00;  // bsnes readIO falls through to 0 for unmapped ICD2 addrs
}

void Emulator::SetICD2(uint8_t value, uint16_t addr)
{
	if (!impl_) return;
	const uint16_t a = Icd2Mask(addr);
	Emulator::Impl::Icd2 &icd = impl_->icd2;
	icd.last_write_addr = a;
	icd.last_write_val  = value;
	switch (a)
	{
		case 0x6000: icd.w_6000++; break;
		case 0x6001: icd.w_6001++; break;
		case 0x6003: icd.w_6003++; break;
		case 0x6004: icd.w_6004++; break;
		default:
			if (a >= 0x7000 && a <= 0x700F) icd.w_7000++;
			break;
	}

	switch (a)
	{
		case 0x6001:
			icd.lcd_row_select = static_cast<uint8_t>(value & 0x03);
			icd.read_position  = 0;
			if (icd.frame_6001_count < 24)
				icd.frame_6001_bytes[icd.frame_6001_count] = value;
			++icd.frame_6001_count;
			icd.row_writes++;
			return;
		case 0x6003:
		{
			// Match bsnes `io.cpp`: on 0→1 transition of bit 7, the GB
			// is POWER-ON-RESET. On 1→0 we just freeze the GB in reset.
			const bool was_released = (icd.control & 0x80) != 0;
			const bool now_released = (value & 0x80) != 0;
			const uint8_t old_mlt   = static_cast<uint8_t>(icd.control & 0x30);
			icd.ctrl_writes++;

			icd.control = value;

			if (was_released != now_released && SerialTraceEnabled())
			{
				char rmsg[96];
				snprintf(rmsg, sizeof rmsg, "boot: %s t=%lld f=%u",
				         !now_released ? "hold (reset low)" : "release reset",
				         (long long)impl_->cpu.State().t_cycles,
				         impl_->ppu.frame_no);
				SerialTraceMsg(rmsg);
			}

			if (!was_released && now_released)
			{
				// Every release power-cycles the GB, as on hardware (bsnes, Mesen):
				// the boot ROM runs again and re-sends its header packets.
				Reset();
				icd.control = value;  // re-apply after Reset wiped it
				if (!impl_->boot_rom_loaded)
					PrimeBIOSHandshake();
				// Every console on the cable power-cycles, not just this one.
				S9xSGBSplitResetSeats();
			}
			else if (was_released && !now_released)
			{
				// Entering reset: freeze row/bank so $6000 reads match
				// the fresh GB state the BIOS sees on the next release.
				icd.sgb_row  = 0;
				icd.sgb_bank = 0;
			}
			// MLT_REQ takes effect only through the BIOS's write here, on every write:
			// mode = bits 5-4, player ID masked (bsnes icd/io.cpp). The ICD2 reads no packets.
			icd.mlt_players = static_cast<uint8_t>(((value >> 4) & 3) + 1);
			icd.input_index = static_cast<uint8_t>(icd.input_index & ~IcdMltMask(icd.mlt_players));
			if ((value & 0x30) != old_mlt && SerialTraceEnabled())
			{
				char m[48];
				snprintf(m, sizeof m, "mlt6003 sf=%u %02X", IPPU.TotalEmulatedFrames, value);
				SerialTraceMsg(m);
			}
			return;
		}
		case 0x6004:
		{
			icd.joypad[0] = value;
			// SGB $6004 joypad-mirror format (verified against the BIOS's
			// own bit-shuffle in sub_80BCDE — see SGB2.sfc.lst:12372+).
			// Active-LOW. The BIOS writes:
			//   bit 0: RIGHT     bit 4: A
			//   bit 1: LEFT      bit 5: B
			//   bit 2: UP        bit 6: SELECT
			//   bit 3: DOWN      bit 7: START
			// Earlier comment said the opposite (dpad in upper nibble) —
			// that produced "press A → character moves right" because we
			// interpreted bit 4 as Right.
			impl_->joypad.sgb_pads[0] = value;
			uint8_t mask = 0;
			if (!(value & 0x01)) mask |= GB_RIGHT;
			if (!(value & 0x02)) mask |= GB_LEFT;
			if (!(value & 0x04)) mask |= GB_UP;
			if (!(value & 0x08)) mask |= GB_DOWN;
			if (!(value & 0x10)) mask |= GB_A;
			if (!(value & 0x20)) mask |= GB_B;
			if (!(value & 0x40)) mask |= GB_SELECT;
			if (!(value & 0x80)) mask |= GB_START;
			JoypadSet(impl_->joypad, impl_->mem, mask);
			return;
		}
		case 0x6005:
		case 0x6006:
		case 0x6007:
			icd.joypad[a - 0x6004] = value;
			impl_->joypad.sgb_pads[a - 0x6004] = value;
			JoypadLineEdges(impl_->joypad, impl_->mem);   // the rotation may be on this pad
			return;
	}
}

bool Emulator::IsGBReleased() const
{
	if (!impl_) return false;
	return (impl_->icd2.control & 0x80) != 0;
}

bool Emulator::IsHandshakePending() const
{
	if (!impl_) return false;
	return impl_->icd2.synth_remaining > 0 || impl_->icd2.queue_count > 0;
}

bool Emulator::IsBootHandoffCaptured() const
{
	if (!impl_) return false;
	return impl_->boot_handoff_captured;
}

// The cart has transferred its border. Says nothing about whether the screen
// is up yet - see IsScreenVisible - and a silent cart never sets it.
bool Emulator::IsBootSetupComplete() const
{
	return impl_->boot_setup_done;
}

// Is the GB window on screen? Read as state, not as a command: a cart may
// clear its mask through PAL_SET bit 6 rather than a MASK_EN cancel.
bool Emulator::IsScreenVisible() const
{
	return impl_->sgb_state.mask_mode == SGB_MASK_CANCEL;
}

uint32_t Emulator::GetPacketCount() const
{
	if (!impl_) return 0;
	return impl_->icd2.packets_received;
}

// Monotonic count of completed GB frames (bumped at each PPU VBlank entry, in
// both BIOS and BIOS-less modes). The frame-blend hook samples this once per
// SNES frame to tell a genuinely new GB frame from a duplicate/skip caused by
// the GB↔SNES refresh-rate beat, so it can pair frames correctly. Display-only,
// not serialized. Defined above Reset(), which clears it.

void Emulator::OnPpuHBlank()
{
	if (!impl_) return;
	Emulator::Impl::Icd2& icd = impl_->icd2;

	// Mesen2 ProcessHBlank: `_row++; if((_row & 7) == 0) _bank = (_bank + 1) & 3;`
	// Incremental advance — sgb_bank is intentionally NOT re-derived from
	// sgb_row each call, so it persists across frames. 18 advances per
	// frame × 4-bank wrap = phase shifts every 2 frames (the BIOS uses
	// $6000's low bits to detect when a fresh band lands in a new bank).
	icd.sgb_row = static_cast<uint8_t>(icd.sgb_row + 1);
	if ((icd.sgb_row & 0x07) == 0)
		icd.sgb_bank = static_cast<uint8_t>((icd.sgb_bank + 1) & 0x03);
}

void Emulator::OnPpuVBlank()
{
	if (!impl_) return;

	impl_->icd2.lcd_reads_prev = impl_->icd2.lcd_reads;
	impl_->icd2.lcd_reads      = 0;

	// ProcessVBlank: just `_row = 0;`. _bank is intentionally
	// NOT reset — it persists across frames, so the bank-to-band
	// mapping shifts each frame (frame 1 starts at bank 0, frame 2
	// starts at bank 2 because 18 % 4 = 2). The SNES BIOS reads
	// $6000's low bits to know which bank holds the band that just
	// finished; persisting _bank is what makes that signal work
	// across frames.
	impl_->icd2.sgb_row = 0;
	impl_->icd2.frame_6001_count = 0;
	++g_gb_vblank_count;

	if (Settings.ForcedBackdrop && Settings.SGB_BIOSModeActive)
	{
		impl_->backdrop_head = (impl_->backdrop_head + 1) % Impl::kBackdropFrames;
		std::memcpy(impl_->backdrop_fb[impl_->backdrop_head], impl_->ppu.framebuffer,
		            sizeof impl_->backdrop_fb[0]);
		std::memcpy(impl_->backdrop_layer[impl_->backdrop_head], impl_->ppu.layer,
		            sizeof impl_->backdrop_layer[0]);
		if (impl_->backdrop_count < Impl::kBackdropFrames) ++impl_->backdrop_count;
	}
	else
		impl_->backdrop_count = 0;

	impl_->sgbc_trn.OnVBlank();
	impl_->sgbc_lcd.OnVBlank();

	// Clean up VRAM areas the BIOS uses for the boot-handoff capture.
	// GB-SNES scanline timing drift makes the BIOS's IRQ DMA read from the
	// wrong ping-pong buffer, producing striped/Nintendo-logo artifacts in
	// BG3 char + tilemap. Wiping those regions hides the artifact.
	//
	// Gate on sgb_flag == 0x03: SGB-enhanced carts overwrite BG3 themselves
	// via CHR_TRN/PCT_TRN within a few frames of handoff, so the wipe only
	// covers the brief artifact window. Plain GB carts (e.g. Super Mario
	// Land) never override BG3 — the BIOS keeps refilling it every frame
	// from the LCD-ring, and wiping fights with the BIOS's legitimate
	// render path, producing the M-tile / striped frames.
	//
	// TODO: add libco for better GB-SNES sync and remove this hack.
	const bool sgb_enhanced =
	    impl_->has_rom && impl_->cart.header.sgb_flag == 0x03;
	if (impl_->boot_handoff_captured && sgb_enhanced)
		impl_->handoff_frames++;

	UpdateBootLogoHold();
}

// Super Game Boy Color only: a Color boot wipes the logo the SGB boot ROM
// leaves in VRAM, so SgbcBootCover (sgbc.cpp) covers it until the cart draws.
void Emulator::UpdateBootLogoHold()
{
	// Nothing to hide, or the boot ROM is still drawing it.
	if (!impl_->ppu.boot_logo_hold || impl_->mem.boot_rom_enabled) return;
	impl_->ppu.boot_logo_hold = impl_->sgbc_cover.Hold(impl_->ppu);
}

void Emulator::SetSerialSink(void (*fn)(void *user, uint8_t byte), void *user)
{
	if (impl_) SetSerialCallback(impl_->mem, fn, user);
}

void Emulator::CaptureScanline(const uint8_t *pixels)
{
	if (!impl_ || !pixels) return;
	Emulator::Impl::Icd2 &icd = impl_->icd2;

	// The BIOS lifts CHR_TRN / PCT_TRN payloads off this ring, and a payload
	// byte is the raw 2bpp tile index — on a DMG that is exactly what the LCD
	// carries, because a transferring game sets an identity BGP. Under Super
	// Game Boy Color the GB renders in color, so `pixels` is CGB output and
	// the border decodes to garbage. Feed the line a DMG would fetch instead;
	// the BIOS's own drawing of the GB area is keyed and overpainted anyway.
	if (impl_->sgbc && impl_->ppu.cgb && impl_->ppu.ly < GB_SCREEN_HEIGHT)
	{
		impl_->sgbc_trn.Scanline(impl_->ppu);
		pixels = impl_->sgbc_trn.Line(impl_->ppu.ly);
	}

	const uint8_t bank = static_cast<uint8_t>(icd.sgb_bank & 0x03);
	const uint8_t row  = static_cast<uint8_t>(icd.sgb_row  & 0x07);
	std::memcpy(&icd.lcd_ring[bank][row * 160], pixels, 160);
	icd.sgb_bank_latched = icd.sgb_bank;
	icd.sgb_row_latched  = icd.sgb_row;
}

// Game Boy Color screen correction. CGB palettes are picked for that LCD,
// whose primaries bleed into one another and whose white sits below full, so
// feeding them to a monitor untouched is what makes GBC output look so much
// more saturated than the handheld. This is the profile Gambatte and RetroArch
// ship as their "accurate" mode (pokefan531's panel measurements): linearise
// the channels at gamma 2.2, mix them through the panel matrix at 94% of full
// luminance, then compress back.
static void GbcPanelColor(uint8 &r, uint8 &g, uint8 &b)
{
	static double linear[32];
	static bool   linear_built = false;
	if (!linear_built)
	{
		for (int v = 0; v < 32; ++v) linear[v] = std::pow(v / 31.0, 2.2);
		linear_built = true;
	}

	// rows: output R, G, B -- columns: how much of input R, G, B each takes
	static const double panel[3][3] = {
		{ 0.820, 0.240, -0.060 },
		{ 0.125, 0.665,  0.210 },
		{ 0.195, 0.075,  0.730 },
	};
	const double LUM = 0.94;
	const double in[3] = { linear[r], linear[g], linear[b] };
	uint8 *const out[3] = { &r, &g, &b };

	for (int ch = 0; ch < 3; ++ch)
	{
		double v = LUM * (panel[ch][0] * in[0] + panel[ch][1] * in[1] +
		                  panel[ch][2] * in[2]);
		if (v < 0.0) v = 0.0;
		v = std::pow(v, 1.0 / 2.2);
		if (v > 1.0) v = 1.0;
		*out[ch] = static_cast<uint8>(v * 31.0 + 0.5);
	}
}

// Every Game Boy pixel as the Color Correction dialog wants it shown: the CGB
// panel curve for color output, then the gamma / contrast / saturation sliders,
// which apply to any picture. 5 bits in and out, so each variant is one table
// over the whole 15-bit color space; both are rebuilt when the dialog changes
// anything they stand for.
static const uint16_t *GbColorTable(bool cgb)
{
	static uint16_t table[2][1u << 15];
	static uint32_t key   = 0;
	static bool     valid = false;

	const uint32_t settings =
		(Settings.ColorCorrectionGBC ? 1u : 0u) |
		(Settings.AdjustmentsEnabled ? 2u : 0u) |
		(static_cast<uint32_t>(Settings.Gamma      + 100) <<  2) |
		(static_cast<uint32_t>(Settings.Contrast   + 100) << 11) |
		(static_cast<uint32_t>(Settings.Saturation + 100) << 20);

	if (valid && settings == key) return table[cgb ? 1 : 0];

	for (uint32_t c = 0; c < (1u << 15); ++c)
	{
		for (int variant = 0; variant < 2; ++variant)
		{
			uint8 r = static_cast<uint8>(c & 0x1F);
			uint8 g = static_cast<uint8>((c >> 5) & 0x1F);
			uint8 b = static_cast<uint8>((c >> 10) & 0x1F);
			if (variant == 1 && Settings.ColorCorrectionGBC)
				GbcPanelColor(r, g, b);
			S9xApplyImageAdjustments(r, g, b, 0x1F);
			table[variant][c] = static_cast<uint16_t>(r | (g << 5) | (b << 10));
		}
	}
	key   = settings;
	valid = true;
	return table[cgb ? 1 : 0];
}

// `cgb` says whether this pixel came out of the CGB color path, which is the
// only one the panel curve belongs on; the sliders apply either way.
static inline uint16_t GbShowColor(uint16_t bgr555, bool cgb)
{
	if (!Settings.ColorCorrectionGBC && !Settings.AdjustmentsEnabled)
		return bgr555;
	return GbColorTable(cgb)[bgr555 & 0x7FFF];
}

// The shade a mono Game Boy pixel ends up wearing. Settings.GBPalette holds
// three four-shade ramps, one per DMG palette register, and `layer` is what
// says which register a pixel went through -- background, or a sprite with
// OBP0 or OBP1. Only a session with no SGB in it gets here: under the SGB
// BIOS the game sends its own palettes and they win.
static inline uint16_t DmgShadeColor(uint8_t shade, uint8_t layer)
{
	const int reg = ((layer & GB_PIXEL_LAYER) == GB_PIXEL_OBJ)
	              ? ((layer & GB_PIXEL_OBJ_PAL1) ? 2 : 1) : 0;
	const uint32_t rgb = Settings.GBPalette[reg][shade & 3];
	const uint16_t r = static_cast<uint16_t>(((rgb >> 16) & 0xFF) >> 3);
	const uint16_t g = static_cast<uint16_t>(((rgb >> 8)  & 0xFF) >> 3);
	const uint16_t b = static_cast<uint16_t>(( rgb        & 0xFF) >> 3);
	return static_cast<uint16_t>(r | (g << 5) | (b << 10));
}

// A host that never filled the palette in -- a headless tool, a config
// predating it -- gets the ramp mono output has always been drawn with.
// All twelve entries zero can only mean unset: no usable ramp is black
// through to its lightest shade.
static void EnsureDmgPalette()
{
	for (int reg = 0; reg < 3; ++reg)
		for (int shade = 0; shade < 4; ++shade)
			if (Settings.GBPalette[reg][shade]) return;

	static const uint32_t ramp[4] = { 0xFFFFFF, 0xADADAD, 0x525252, 0x000000 };
	for (int reg = 0; reg < 3; ++reg)
		for (int shade = 0; shade < 4; ++shade)
			Settings.GBPalette[reg][shade] = ramp[shade];
}

// Whether this frame's mono pixels take the palette above. A cart that has
// sent SGB palette packets is being colored by the game, so leave it be.
static inline bool DmgPaletteActive(const SgbState &s, const Ppu &ppu)
{
	if (ppu.cgb || s.palette_writes != 0) return false;
	EnsureDmgPalette();
	return true;
}

static inline uint16_t BgrToHost(uint16_t bgr)
{
	const uint16_t r = static_cast<uint16_t>(bgr & 0x1F);
	const uint16_t g = static_cast<uint16_t>((bgr >> 5) & 0x1F);
	const uint16_t b = static_cast<uint16_t>((bgr >> 10) & 0x1F);
	return static_cast<uint16_t>(BUILD_PIXEL(r, g, b));
}

// The Toggle Backdrop hotkey, as on the SNES side: a pixel of a BG or window layer the user
// hid shows Settings.ForcedBackdrop (a host pixel) instead of colour 0.
static inline bool HiddenLayer(const Ppu &ppu, uint8_t layer)
{
	const uint8_t l = layer & GB_PIXEL_LAYER;
	return (l == GB_PIXEL_BG && !ppu.show_bg) || (l == GB_PIXEL_WINDOW && !ppu.show_window);
}

static inline bool ForcedBackdropAt(const Ppu &ppu, uint32_t i)
{
	return Settings.ForcedBackdrop && HiddenLayer(ppu, ppu.layer[i]);
}

// What a hidden pixel shows, as a host pixel: the forced colour, or under the checker
// step its square - 8x8, from the map tile, so it scrolls with the layer.
static inline uint16_t BackdropHost(uint8_t layer)
{
	if (!Settings.ForcedBackdropChecker) return Settings.ForcedBackdrop;
	return static_cast<uint16_t>((layer & GB_PIXEL_CHECKER) ? BUILD_PIXEL(24, 24, 24)
	                                                         : BUILD_PIXEL(31, 31, 31));
}

static inline bool IsCheckerPixel(uint16_t pix)
{
	return pix == BUILD_PIXEL(24, 24, 24) || pix == BUILD_PIXEL(31, 31, 31);
}

static inline uint16_t BackdropBgr(uint8_t layer)
{
	uint16_t r, g, b;
	DECOMPOSE_PIXEL(BackdropHost(layer), r, g, b);
	return static_cast<uint16_t>(r | (g << 5) | (b << 10));
}

static inline uint16_t LerpPixel(uint16_t a, uint16_t b, uint16_t t)
{
	const uint16_t inv = static_cast<uint16_t>(256 - t);
	const uint16_t ar  = static_cast<uint16_t>((a >> RED_SHIFT_BITS)   & 0x1F);
	const uint16_t ag  = static_cast<uint16_t>((a >> GREEN_SHIFT_BITS) & 0x1F);
	const uint16_t ab  = static_cast<uint16_t>(a                       & 0x1F);
	const uint16_t br  = static_cast<uint16_t>((b >> RED_SHIFT_BITS)   & 0x1F);
	const uint16_t bg  = static_cast<uint16_t>((b >> GREEN_SHIFT_BITS) & 0x1F);
	const uint16_t bb  = static_cast<uint16_t>(b                       & 0x1F);
	const uint16_t r   = static_cast<uint16_t>((ar * inv + br * t) >> 8);
	const uint16_t g   = static_cast<uint16_t>((ag * inv + bg * t) >> 8);
	const uint16_t bch = static_cast<uint16_t>((ab * inv + bb * t) >> 8);
	return static_cast<uint16_t>((r << RED_SHIFT_BITS) | (g << GREEN_SHIFT_BITS) | bch);
}

void Emulator::BlitScreen(uint16_t *dest, uint32_t pitch_pixels)
{
	PpuBreakLine(impl_->ppu, impl_->mem);
	if (!impl_->has_rom || !dest) return;

	// Stage border into our heap-resident 256 × 224 buffer. Border
	// leaves the centered 20 × 18 tile area untouched — we overwrite
	// that next with palette-resolved GB pixels.
	uint16_t *const staging = impl_->composite;
	SgbRenderBorder(impl_->sgb_state, staging);

	// Pick the source pixels for the GB screen area based on MASK_EN.
	const uint8_t *src_fb = impl_->ppu.framebuffer;
	if (impl_->sgb_state.mask_mode == SGB_MASK_FREEZE &&
	    impl_->sgb_state.frozen_frame_valid)
	{
		src_fb = impl_->sgb_state.frozen_frame;
	}

	const uint32_t origin_x = SGB_GB_TILE_X * 8;  // 48
	const uint32_t origin_y = SGB_GB_TILE_Y * 8;  // 40
	const bool dmg_palette = DmgPaletteActive(impl_->sgb_state, impl_->ppu);

	for (uint32_t py = 0; py < GB_SCREEN_HEIGHT; ++py)
	{
		const uint32_t dst_y     = origin_y + py;
		uint16_t *const dst_row  = staging + dst_y * SGB_BORDER_W + origin_x;
		for (uint32_t px = 0; px < GB_SCREEN_WIDTH; ++px)
		{
			if (impl_->sgb_state.mask_mode != SGB_MASK_BLACK &&
			    impl_->sgb_state.mask_mode != SGB_MASK_BLANK &&
			    ForcedBackdropAt(impl_->ppu, py * GB_SCREEN_WIDTH + px))
			{
				dst_row[px] = BackdropBgr(impl_->ppu.layer[py * GB_SCREEN_WIDTH + px]);
				continue;
			}
			if (impl_->ppu.cgb)
			{
				dst_row[px] = GbShowColor(
					impl_->ppu.color_fb[py * GB_SCREEN_WIDTH + px], true);
				continue;
			}
			uint16_t color;
			switch (impl_->sgb_state.mask_mode)
			{
				case SGB_MASK_BLACK:
					color = 0x0000;
					break;
				case SGB_MASK_BLANK:
					color = impl_->sgb_state.active[0].colors[0];
					break;
				default:
				{
					const uint8_t  shade   = src_fb[py * GB_SCREEN_WIDTH + px];
					if (dmg_palette)
					{
						color = DmgShadeColor(shade,
							impl_->ppu.layer[py * GB_SCREEN_WIDTH + px]);
						break;
					}
					const uint32_t tile_x  = px / 8;
					const uint32_t tile_y  = py / 8;
					color = SgbResolveColor(impl_->sgb_state, tile_x, tile_y, shade);
					break;
				}
			}
			dst_row[px] = GbShowColor(color, false);
		}
	}

	for (uint32_t y = 0; y < SGB_BORDER_H; ++y)
	{
		uint16_t       *const drow = dest    + y * pitch_pixels;
		const uint16_t *const srow = staging + y * SGB_BORDER_W;
		for (uint32_t x = 0; x < SGB_BORDER_W; ++x)
			drow[x] = BgrToHost(srow[x]);
	}

}

void Emulator::BlitScreenGB(uint16_t *dest, uint32_t pitch_pixels)
{
	PpuBreakLine(impl_->ppu, impl_->mem);
	if (!impl_->has_rom || !dest) return;

	const uint8_t *src_fb = impl_->ppu.framebuffer;
	if (impl_->sgb_state.mask_mode == SGB_MASK_FREEZE &&
	    impl_->sgb_state.frozen_frame_valid)
	{
		src_fb = impl_->sgb_state.frozen_frame;
	}

	const bool dmg_palette = DmgPaletteActive(impl_->sgb_state, impl_->ppu);
	impl_->shot_valid = false;
	if (Settings.ForcedBackdropChecker)
	{
		std::memset(impl_->shot_checker, 0, sizeof impl_->shot_checker);
		impl_->shot_x = impl_->shot_y = 0;
	}

	for (uint32_t py = 0; py < GB_SCREEN_HEIGHT; ++py)
	{
		uint16_t *const dst_row = dest + py * pitch_pixels;
		for (uint32_t px = 0; px < GB_SCREEN_WIDTH; ++px)
		{
			if (impl_->sgb_state.mask_mode != SGB_MASK_BLACK &&
			    impl_->sgb_state.mask_mode != SGB_MASK_BLANK &&
			    ForcedBackdropAt(impl_->ppu, py * GB_SCREEN_WIDTH + px))
			{
				dst_row[px] = BackdropHost(impl_->ppu.layer[py * GB_SCREEN_WIDTH + px]);
				if (Settings.ForcedBackdropChecker)
					impl_->shot_checker[py * GB_SCREEN_WIDTH + px] = impl_->shot_valid = true;
				continue;
			}
			uint16_t color;
			if (impl_->ppu.cgb)
			{
				color = impl_->ppu.color_fb[py * GB_SCREEN_WIDTH + px];
			}
			else switch (impl_->sgb_state.mask_mode)
			{
				case SGB_MASK_BLACK:
					color = 0x0000;
					break;
				case SGB_MASK_BLANK:
					color = impl_->sgb_state.active[0].colors[0];
					break;
				default:
				{
					const uint8_t shade = src_fb[py * GB_SCREEN_WIDTH + px];
					color = dmg_palette
					      ? DmgShadeColor(shade, impl_->ppu.layer[py * GB_SCREEN_WIDTH + px])
					      : SgbResolveColor(impl_->sgb_state, px / 8, py / 8, shade);
					break;
				}
			}
			dst_row[px] = BgrToHost(GbShowColor(color, impl_->ppu.cgb));
		}
	}
}

static constexpr uint16_t BORDER_FADE_FRAMES = 24;

void Emulator::OverlayBiosBorder(uint16_t *dest, uint32_t pitch_pixels)
{
	if (!impl_->has_rom || !dest) return;

	const int last_y = (int)PPU.ScreenHeight - 1;
	if (last_y < 0) return;
	const int width = (IPPU.RenderedScreenWidth > 0) ? IPPU.RenderedScreenWidth
	                                                 : SNES_WIDTH;
	uint16_t *row = dest + (uint32_t)last_y * pitch_pixels;
	for (int x = 0; x < width; ++x) row[x] = 0;
}

// BIOS-mode boot-logo hold. The GB picture reaches the screen through the
// ICD2 ring, which also carries the cart's CHR_TRN/PCT_TRN payloads, so the
// logo has to be covered here rather than suppressed at the source. Flood the
// GB window with its own corner pixel: the logo never reaches the corner, so
// that is the BIOS's background, and sampling it per frame follows the fade.
void Emulator::OverlayBootLogo(uint16_t *dest, uint32_t pitch_pixels)
{
	if (!impl_->has_rom || !dest || !impl_->ppu.boot_logo_hold) return;
	// Mid-splash the window shows BIOS graphics, not the ring: leave it.
	if (!IsGBReleased()) return;

	const uint32_t ORIGIN_X = 48, ORIGIN_Y = 39;
	const int width = (IPPU.RenderedScreenWidth > 0) ? IPPU.RenderedScreenWidth : SNES_WIDTH;
	if (width > SNES_WIDTH ||
	    (int) PPU.ScreenHeight < (int) (ORIGIN_Y + GB_SCREEN_HEIGHT)) return;

	const uint16_t bg = dest[ORIGIN_Y * pitch_pixels + ORIGIN_X];
	for (uint32_t y = 0; y < GB_SCREEN_HEIGHT; ++y)
	{
		uint16_t *dst = dest + (ORIGIN_Y + y) * pitch_pixels + ORIGIN_X;
		for (uint32_t x = 0; x < GB_SCREEN_WIDTH; ++x) dst[x] = bg;
	}
}

// A BGR555 color as the SNES PPU draws one at brightness LUT `xb`: the LUT
// per channel, the user's color adjustments, then the host pixel format —
// the same steps S9xFixColourBrightness takes for a CGRAM entry.
static inline uint16_t BgrToHostBright(uint16_t bgr, const uint8 *xb)
{
	uint8 r = xb[bgr & 0x1F];
	uint8 g = xb[(bgr >> 5) & 0x1F];
	uint8 b = xb[(bgr >> 10) & 0x1F];
	S9xApplyColorAdjustments(r, g, b, 0x1F);
	return static_cast<uint16_t>(BUILD_PIXEL(r, g, b));
}

// Under the BIOS a GB colour-0 pixel is the SNES backdrop, so the SNES side's forced
// backdrop lands on every colour-0 pixel of the pane, the window's and the sprites' too.
// Give visible pixels the real backdrop back and keep the forced colour on hidden layers.
// The pane trails the core by a frame or so, so it takes its layers from the kept GB frame
// whose colour-0 pixels match the pane's forced ones; a row that frame doesn't fit (a
// transfer caught mid-pane) takes its own best match.
void Emulator::OverlayForcedBackdrop(uint16_t *dest, uint32_t pitch_pixels)
{
	impl_->shot_valid = false;
	if (!impl_->has_rom || !dest || !Settings.ForcedBackdrop) return;
	if (!IsGBReleased() || !impl_->boot_handoff_captured) return;   // still the BIOS's splash
	const uint32_t ORIGIN_X = 48, ORIGIN_Y = 39;
	const int width = (IPPU.RenderedScreenWidth > 0) ? IPPU.RenderedScreenWidth : SNES_WIDTH;
	if (width > SNES_WIDTH ||
	    (int) PPU.ScreenHeight < (int) (ORIGIN_Y + GB_SCREEN_HEIGHT)) return;

	if (Settings.ForcedBackdropChecker)
	{
		std::memset(impl_->shot_checker, 0, sizeof impl_->shot_checker);
		impl_->shot_x = ORIGIN_X;
		impl_->shot_y = ORIGIN_Y;
	}

	// Mismatches per kept frame (k = 0 newest) and pane row.
	const int kept = impl_->backdrop_count;
	int frame_of[Impl::kBackdropFrames];
	uint16_t miss[Impl::kBackdropFrames][GB_SCREEN_HEIGHT];
	int whole = 0, whole_miss = -1;
	for (int k = 0; k < kept; ++k)
	{
		frame_of[k] = (impl_->backdrop_head - k + Impl::kBackdropFrames) % Impl::kBackdropFrames;
		int total = 0;
		for (uint32_t y = 0; y < GB_SCREEN_HEIGHT; ++y)
		{
			const uint16_t *dst = dest + (ORIGIN_Y + y) * pitch_pixels + ORIGIN_X;
			const uint8_t  *fb  = impl_->backdrop_fb[frame_of[k]] + y * GB_SCREEN_WIDTH;
			int m = 0;
			for (uint32_t x = 0; x < GB_SCREEN_WIDTH; ++x)
				m += (dst[x] == Settings.ForcedBackdrop) != (fb[x] == 0);
			miss[k][y] = static_cast<uint16_t>(m);
			total += m;
		}
		if (whole_miss < 0 || total < whole_miss) { whole = k; whole_miss = total; }
	}

	for (uint32_t y = 0; y < GB_SCREEN_HEIGHT; ++y)
	{
		uint8  b;
		uint16 bd;
		S9xGetLineRenderState((int) (ORIGIN_Y + y), b, bd);
		const uint16_t back = BgrToHostBright(bd, mul_brightness[b]);
		uint16_t *dst = dest + (ORIGIN_Y + y) * pitch_pixels + ORIGIN_X;
		const uint32_t row = y * GB_SCREEN_WIDTH;

		const uint8_t *lay = impl_->ppu.layer + row;   // no frames kept yet: the live one
		if (kept)
		{
			int k = whole;
			if (miss[k][y])
				for (int j = 0; j < kept; ++j)
					if (miss[j][y] < miss[k][y]) k = j;
			lay = impl_->backdrop_layer[frame_of[k]] + row;
		}

		for (uint32_t x = 0; x < GB_SCREEN_WIDTH; ++x)
		{
			if (HiddenLayer(impl_->ppu, lay[x]))
			{
				dst[x] = BackdropHost(lay[x]);
				if (Settings.ForcedBackdropChecker)
					impl_->shot_checker[row + x] = impl_->shot_valid = true;
			}
			else if (dst[x] == Settings.ForcedBackdrop)
				dst[x] = back;
		}
	}
}

// Still a checker colour: the SGB mask, boot logo or OSD may have drawn over it since.
bool Emulator::ShotTransparentAt(int x, int y) const
{
	if (!ShotHasTransparency() || !GFX.Screen) return false;
	const int gx = x - impl_->shot_x, gy = y - impl_->shot_y;
	if (gx < 0 || gy < 0 || gx >= GB_SCREEN_WIDTH || gy >= GB_SCREEN_HEIGHT) return false;
	return impl_->shot_checker[gy * GB_SCREEN_WIDTH + gx] &&
	       IsCheckerPixel(GFX.Screen[y * GFX.RealPPL + x]);
}

bool Emulator::ShotHasTransparency() const
{
	return impl_ && impl_->has_rom && impl_->shot_valid && Settings.ForcedBackdropChecker &&
	       (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive);
}

void Emulator::OverlayCgbScreen(uint16_t *dest, uint32_t pitch_pixels)
{
	// Super Game Boy Color only, and only on a Color cart: a plain SGB session
	// and a mono cart both stop here. The painting itself lives in sgbc.cpp.
	impl_->sgbc_dmg_blank = false;
	if (!impl_->has_rom || !dest || !impl_->sgbc || !impl_->ppu.cgb) return;

	// Keyed only once the cart has taken over. Until then (splash, logo
	// scroll) and on an unpatched dump the pane is the BIOS's own picture.
	if (PPU.CGDATA[1] != kSgbcKey[0]) return;

	SgbcPane in;
	in.color_fb = impl_->cgb_overlay_fb;
	// No CGB frame yet, or a cart that has not written CGB palettes and whose
	// color_fb is the reset white: fall back to the shades the keys stand for.
	in.color = impl_->boot_handoff_captured && impl_->cgb_overlay_valid &&
	           (impl_->ppu.cgb_pal_written || impl_->ppu.dmg_compat);
	in.fb_valid = impl_->boot_handoff_captured && impl_->cgb_overlay_valid;
	in.bgp     = impl_->ppu.bgp;
	in.fb_bgp  = impl_->cgb_overlay_bgp;
	in.fb_lcdc = impl_->cgb_overlay_lcdc;
	in.fb_obp0 = impl_->cgb_overlay_obp0;
	in.fb_obp1 = impl_->cgb_overlay_obp1;
	in.fb_blank_any = impl_->cgb_overlay_blank_any;
	in.quirks = impl_->sgbc_quirks;
	// $FF9C is where this engine keeps its BGP shadow; harmless to read always.
	in.hram_bgp = impl_->mem.hram[0xFF9C - 0xFF80];
	in.cgb_c0   = static_cast<uint16_t>(impl_->ppu.bg_pal[0] | (impl_->ppu.bg_pal[1] << 8));

	// The patched BIOS stashes the palette its keys displaced in its state
	// block ($7E:CE00: magic 'S' 'C', state, then colors 1-3 of palettes 0-3
	// from +8) - the cart's colours as the BIOS resolved them.
	const uint8 *st = ::Memory.RAM + 0xCE00;   // the SNES's, not SGB::Memory
	for (int k = 0; k < 3; ++k)
		in.fallback[k] = (st[0] == 'S' && st[1] == 'C' && st[2] == 1)
			? static_cast<uint16_t>(st[8 + k * 2] | (st[9 + k * 2] << 8))
			: impl_->sgb_state.active[0].colors[k + 1];

	impl_->sgbc_dmg_blank = SgbcComposePane(dest, pitch_pixels, in);
}

// BIOS-mode MASK_EN. The BIOS's own freeze never engages under our slaving —
// its ring→BG3 refill keeps running — so a cart that paints its TRN payload
// onto a "frozen" screen leaks it into the pane (Choro Q's stripes). The mask
// state is tracked off the packet stream even in BIOS mode, so honor it on
// the composed frame: freeze holds the pane as it stood when the mask
// landed, black/blank fill it.
void Emulator::OverlayBiosMask(uint16_t *dest, uint32_t pitch_pixels)
{
	// Plain SGB: the BIOS's own MASK_EN handles the pane (GB power-cycled per release).
	if (!impl_->has_rom || !dest || !impl_->sgbc) return;

	const uint32_t ORIGIN_X = 48, ORIGIN_Y = 39;
	const int width = (IPPU.RenderedScreenWidth > 0) ? IPPU.RenderedScreenWidth : SNES_WIDTH;
	if (width > SNES_WIDTH ||
	    (int) PPU.ScreenHeight < (int) (ORIGIN_Y + GB_SCREEN_HEIGHT)) return;

	// GB LCD off is an implicit freeze: the ring stops, and a real SGB's
	// pane holds its last picture. Ours can slip onto the BIOS's sequential
	// capture tilemap instead (the ping-pong drift artifact) — Ken Griffey
	// Jr. MLB does its whole SGB setup LCD-off, unmasked, and showed the
	// same stripe pattern as a desynced masked transfer.
	// Under Super Game Boy Color OverlayCgbScreen owns the pane and holds its
	// own last-VBlank frame across LCD-off - but only once the cart has CGB
	// palettes; before that it repaints from the BIOS's live picture, which a
	// transfer fills with payload (Hamster Paradise).
	const bool cgb_holds_pane = impl_->CgbActive() &&
		(impl_->ppu.cgb_pal_written || impl_->ppu.dmg_compat);
	// ...and that held frame is masked-era content while the LCD is off.
	const bool cgb_blank = impl_->sgbc_lcd.Blank((impl_->ppu.lcdc & 0x80) != 0, impl_->sgbc_quirks) && cgb_holds_pane;
	uint8_t mode_now = impl_->sgb_state.mask_mode;
	if (mode_now == SGB_MASK_CANCEL && !(impl_->ppu.lcdc & 0x80) && !cgb_holds_pane)
		mode_now = SGB_MASK_FREEZE;
	uint8_t mode = mode_now;
	bool    blank_c0 = false;   // fill with the pane's colour 0 as the BIOS has it

	if (mode_now == SGB_MASK_CANCEL)
	{
		if (!impl_->bios_mask_valid)
		{
			// Unmasked steady state: keep a rolling copy of the pane. On
			// the mask's arrival this is the pre-mask picture a freeze
			// shows — the pane itself may already carry payload by then
			// (the BIOS's own freeze latches a frame late under our
			// slaving for the same reason, which is what showed Choro Q's
			// stripes: a correctly frozen pane frozen on the wrong frame).
			if (IsGBReleased() && impl_->boot_handoff_captured)
			{
				for (uint32_t y = 0; y < GB_SCREEN_HEIGHT; ++y)
					std::memcpy(impl_->bios_mask_pane + y * GB_SCREEN_WIDTH,
					            dest + (ORIGIN_Y + y) * pitch_pixels + ORIGIN_X,
					            GB_SCREEN_WIDTH * sizeof(uint16_t));
				impl_->bios_mask_roll = true;
			}
			return;
		}
		// Past the cancel the pane still shows masked-era content until the
		// BIOS's next refresh lands. Keep covering while the pane underneath
		// still equals the last masked-era frame, and hand it back the
		// moment fresh content arrives.
		// ...unless the row says the cart draws a static screen there: a pane
		// the CGB overlay owns is its own frame, so it has nothing to wait for.
		bool stale = !(cgb_holds_pane &&
		               (impl_->sgbc_quirks & SGBC_QUIRK_STATIC_UNMASK));
		for (uint32_t y = 0; stale && y < GB_SCREEN_HEIGHT; ++y)
			stale = std::memcmp(dest + (ORIGIN_Y + y) * pitch_pixels + ORIGIN_X,
			                    impl_->bios_mask_under + y * GB_SCREEN_WIDTH,
			                    GB_SCREEN_WIDTH * sizeof(uint16_t)) == 0;
		// A DMG_BLANK pane is colour 0 by the cart's own registers - what SGB2
		// shows past the cancel - so there is nothing there to wait out.
		if ((!stale && !cgb_blank) || impl_->sgbc_dmg_blank)
		{
			impl_->bios_mask_valid = false;
			return;
		}
		// A Color LCD off past the cancel shows colour 0, as the SGB path's
		// BGP=$00 blank does on SGB2 (Sakata Gorou).
		mode     = cgb_blank ? SGB_MASK_BLANK : impl_->bios_mask_mode;
		blank_c0 = cgb_blank;
	}
	else
	{
		// Mid-splash the pane is the BIOS's own presentation: leave it.
		if (!IsGBReleased() || !impl_->boot_handoff_captured) return;

		if (!impl_->bios_mask_valid)
		{
			// No rolling pre-mask copy yet (mask on the very first live
			// frame): the current pane is the best available.
			if (!impl_->bios_mask_roll)
				for (uint32_t y = 0; y < GB_SCREEN_HEIGHT; ++y)
					std::memcpy(impl_->bios_mask_pane + y * GB_SCREEN_WIDTH,
					            dest + (ORIGIN_Y + y) * pitch_pixels + ORIGIN_X,
					            GB_SCREEN_WIDTH * sizeof(uint16_t));
			impl_->bios_mask_valid = true;
		}
		impl_->bios_mask_mode = mode_now;
		for (uint32_t y = 0; y < GB_SCREEN_HEIGHT; ++y)
			std::memcpy(impl_->bios_mask_under + y * GB_SCREEN_WIDTH,
			            dest + (ORIGIN_Y + y) * pitch_pixels + ORIGIN_X,
			            GB_SCREEN_WIDTH * sizeof(uint16_t));
	}

	if (mode == SGB_MASK_FREEZE)
	{
		for (uint32_t y = 0; y < GB_SCREEN_HEIGHT; ++y)
			std::memcpy(dest + (ORIGIN_Y + y) * pitch_pixels + ORIGIN_X,
			            impl_->bios_mask_pane + y * GB_SCREEN_WIDTH,
			            GB_SCREEN_WIDTH * sizeof(uint16_t));
		return;
	}

	// Colour 0 of the pane being masked. Under Super Game Boy Color that is the
	// cart's own CGB colour 0, written or not: the SGB palette belongs to the mono
	// presentation the Color pane replaced, and a cart on the Color arm stops
	// sending the PAL packets that would keep it in step. Before its first write
	// the palette RAM is the white a Color boots to, which is what it shows there.
	const bool cgb_zero = impl_->sgbc && impl_->ppu.cgb;
	const uint16_t fill = (mode == SGB_MASK_BLACK) ? 0x0000
		: cgb_zero
		? BgrToHost(static_cast<uint16_t>(impl_->ppu.bg_pal[0] | (impl_->ppu.bg_pal[1] << 8)))
		: BgrToHost(blank_c0 ? PPU.CGDATA[0] : impl_->sgb_state.active[0].colors[0]);
	for (uint32_t y = 0; y < GB_SCREEN_HEIGHT; ++y)
	{
		uint16_t *row = dest + (ORIGIN_Y + y) * pitch_pixels + ORIGIN_X;
		for (uint32_t x = 0; x < GB_SCREEN_WIDTH; ++x) row[x] = fill;
	}
}

int32_t Emulator::DrainAudio(int16_t *out, int32_t max_samples, int16_t *speaker_out)
{
	return ApuDrain(impl_->apu, out, max_samples, speaker_out);
}

void Emulator::ClearAudio()
{
	impl_->apu.sample_tail = impl_->apu.sample_head;
	impl_->apu.ff_state  = Apu::FF_PLAY;
	impl_->apu.ff_fading = false;
	impl_->apu.ff_run    = 0;
	// The fill level just became meaningless — restart the rate controller
	// from the mode's known operating point rather than letting a wound-up
	// integrator (e.g. after a fast-forward burst) skew the APU clock
	// while it unwinds.
	impl_->drc_integ = DrcSteadyStateCorr(impl_->cgb_mode, impl_->run_mode);
}

int32_t Emulator::GetAudioSampleRate() const
{
	return impl_->apu.output_rate;
}

int32_t Emulator::GetAudioClockHz() const
{
	return impl_->apu.clock_hz;
}

int32_t Emulator::GetAudioCyclesPerSample() const
{
	return impl_->apu.cycles_per_sample;
}

int32_t Emulator::GetAudioCpsRemainderStep() const
{
	return impl_->apu.cps_remainder_step;
}

int32_t Emulator::GetAudioSamplesAvailable() const
{
	const uint32_t head = impl_->apu.sample_head;
	const uint32_t tail = impl_->apu.sample_tail;
	const uint32_t frames = (head >= tail)
		? (head - tail)
		: (APU_SAMPLE_BUF_SIZE - tail + head);
	// Each frame is one stereo pair = 2 int16 values.
	return static_cast<int32_t>(frames * 2);
}

void Emulator::SetAudioRate(int32_t rate_hz)
{
	ApuSetOutputRate(impl_->apu, rate_hz);
}

void Emulator::SetJoypad(uint16_t snes_pad_mask)
{
	// Button edges into the wire trace: a session log then shows what
	// each game was actually told, next to what it did on the cable.
	if (impl_->joypad_traced != snes_pad_mask)
	{
		impl_->joypad_traced = snes_pad_mask;
		char msg[48];
		snprintf(msg, sizeof msg, "pad %04X", snes_pad_mask);
		SGB::SerialTraceMsg(msg);
	}

	// SNES->GB mapping per the SGB BIOS's own shuffle (SGB2 sub_80BCDE):
	// A → A, B → B, Y doubles as B (left-of-A on both pads), X unused.
	uint8_t gb = 0;
	if (snes_pad_mask & (1 <<  7)) gb |= GB_A;       // SNES A  → GB A
	if (snes_pad_mask & (1 << 15)) gb |= GB_B;       // SNES B  → GB B
	if (snes_pad_mask & (1 << 14)) gb |= GB_B;       // SNES Y  → GB B
	if (snes_pad_mask & (1 << 12)) gb |= GB_START;
	if (snes_pad_mask & (1 << 13)) gb |= GB_SELECT;
	if (snes_pad_mask & (1 << 11)) gb |= GB_UP;
	if (snes_pad_mask & (1 << 10)) gb |= GB_DOWN;
	if (snes_pad_mask & (1 <<  9)) gb |= GB_LEFT;
	if (snes_pad_mask & (1 <<  8)) gb |= GB_RIGHT;
	JoypadSet(impl_->joypad, impl_->mem, gb);
}

// A tilt in g as the cart's sensor counts it. The ADXL202E's range is +-2 g.
static int16_t TiltUnits(float g)
{
	g = std::min(2.0f, std::max(-2.0f, g));
	return static_cast<int16_t>(std::lround(g * 0x70));
}

void Emulator::SetTilt(float x, float y)
{
	impl_->cart.tilt_x = TiltUnits(x);
	impl_->cart.tilt_y = TiltUnits(y);
}

void Emulator::RumbleFrame()
{
	if (impl_->cart.mbc5_rumble) CartRumbleFrame(impl_->cart, impl_->ppu.t_cycles);
}

uint8_t Emulator::Rumble() const
{
	return (impl_->has_rom && impl_->cart.mbc5_rumble) ? impl_->cart.rumble_level : 0;
}

// ICD2 packet decoder. The GB drives $FF00 bits 4/5 in four states:
//   $00 — reset pulse: start a new packet
//   $10 — arms a 1-bit
//   $20 — arms a 0-bit
//   $30 — latches the armed bit
// Same rules as PacketFeed (sgb_packet.cpp): the last pulse before $30 wins,
// and the write that ends a reset carries no bit (cpp/sgb-ext-test).
// Bits accumulate LSB-first into a byte, which lands in the $7000 buffer as it
// completes; the 16th raises $6002, and a reset pulse drops an unread packet.
// Every rising edge on P15 (bit 5) advances the MLT_REQ player index while an
// even player count is active - packet 1-bits included (samesuite sgb/).
static void IcdFeedJoypad(Emulator::Impl::Icd2 &icd, uint8_t &lock, uint8_t value)
{
	const uint8_t sel      = value & 0x30;
	const uint8_t prev_sel = icd.input_value & 0x30;

	// bsnes ICD::joypWrite: both lines high advances the ID once per unlock;
	// P14 high with P15 low flips the lock.
	if (sel == 0x30 && !lock)
	{
		lock = 1;
		icd.input_index = static_cast<uint8_t>((icd.input_index + 1) & IcdMltMask(icd.mlt_players));
	}
	if (sel == 0x10) lock ^= 1;
	icd.input_value = value;

	if (sel == 0x00)
	{
		// Reset pulse — arm the packet assembler.
		if (prev_sel != 0x00)
		{
			icd.in_packet        = true;
			icd.packet_byte      = 0;
			icd.packet_bit       = 0;
			icd.bit_accumulator  = 0;
			icd.pkt_pending      = Emulator::Impl::Icd2::kPktReset;
			// The new packet overwrites the buffer, so an unread one is gone.
			icd.queue_count      = 0;
		}
		return;
	}

	if (icd.pkt_pending == Emulator::Impl::Icd2::kPktReset)
	{
		icd.pkt_pending = Emulator::Impl::Icd2::kPktNone;
		return;
	}
	if (!icd.in_packet) return;
	if (sel != 0x30)
	{
		icd.pkt_pending = (sel == 0x10) ? Emulator::Impl::Icd2::kPktOne
		                                : Emulator::Impl::Icd2::kPktZero;
		return;
	}
	if (icd.pkt_pending == Emulator::Impl::Icd2::kPktNone) return;

	const uint16_t bit = (icd.pkt_pending == Emulator::Impl::Icd2::kPktOne) ? 1u : 0u;
	icd.pkt_pending = Emulator::Impl::Icd2::kPktNone;
	icd.bit_accumulator |= static_cast<uint16_t>(bit << icd.packet_bit);
	icd.packet_bit++;

	if (icd.packet_bit >= 8)
	{
		if (icd.packet_byte < 16)
		{
			icd.assembly_buf[icd.packet_byte] = static_cast<uint8_t>(icd.bit_accumulator);
			// Each byte lands in the buffer as it arrives (Mesen).
			icd.r7000_buf[icd.packet_byte] = icd.assembly_buf[icd.packet_byte];
		}
		icd.packet_byte++;
		icd.packet_bit      = 0;
		icd.bit_accumulator = 0;

		if (icd.packet_byte >= 16)
		{
			icd.in_packet = false;
			// Counter bookkeeping (packets_received, last_cmd_ids, f1_packets) is in IcdLatchPacket.
			IcdLatchPacket(icd, icd.assembly_buf);
		}
	}
}

void Emulator::OnJoyserWrite(uint8_t value)
{
	// Only meaningful when the cart declares SGB features. Feeding always
	// is harmless (non-SGB games don't produce RESET pulses) but we gate
	// on run_mode anyway so the packet state doesn't accumulate noise.
	if (impl_->run_mode == RunMode::DMG) return;

	// Raw GB→$FF00 traffic counters — read by the OSD so we can tell
	// whether the GB is even attempting to bit-bang packets, separate
	// from whether our decoder consumes them.
	++g_sgb_dbg.joy_writes;
	if ((value & 0x30) == 0x00) ++g_sgb_dbg.rst_pulses;

	// BIOS-less MLT_REQ joypad rotation: the SGB advances the returned
	// controller index on each RISING edge of P15 (JOYP bit 5) while a
	// multi-controller mode is active. Evaluated BEFORE the packet
	// assembler, so a write that also completes an MLT_REQ packet counts
	// its edge with the OLD player count (SameBoy GB_sgb_write order).
	const bool mlt_edge = (value & 0x20) && !(impl_->mlt_prev_sel & 0x20);
	if (!impl_->BiosMode() && mlt_edge &&
	    (impl_->sgb_state.mlt_players & 1) == 0)
	{
		SgbAdvancePlayer(impl_->sgb_state);
	}
	impl_->mlt_prev_sel = static_cast<uint8_t>(value & 0x30);

	// BIOS-less path — our internal packet assembler fires the dispatch
	// callback into sgb_state.cpp (palettes / border / mask).
	PacketFeed(impl_->sgb_pkt, value, this);

	if (!impl_->BiosMode())
	{
		impl_->joypad.mlt_players = impl_->sgb_state.mlt_players;
		impl_->joypad.mlt_index   = impl_->sgb_state.mlt_current_player;
	}

	// BIOS-mode path — independent decoder that parks completed packets
	// in the single-slot ICD2 FIFO. Harmless when no BIOS is running
	// (nothing reads $7000-$700F).
	const uint32_t pkts = impl_->icd2.packets_received;
	IcdFeedJoypad(impl_->icd2, impl_->icd_joyp_lock, value);
	// An in-process seat has no SNES BIOS to answer its MLT_REQ with a $6003 write,
	// so it answers as that BIOS would.
	if (impl_->icd2.packets_received != pkts && this != &Instance() &&
	    (impl_->icd2.r7000_buf[0] >> 3) == 0x11)
		IcdSetMltMode(impl_->icd2, static_cast<uint8_t>(impl_->icd2.r7000_buf[1] & 3));

	impl_->joypad.sgb_index = impl_->icd2.input_index;
}

void Emulator::OnSgbCommandInternal(uint8_t cmd, const uint8_t *data, uint32_t len)
{
	// One ring for the process, so only the console the OSD is reporting
	// on writes to it; every seat now decodes commands of its own.
	if (impl_->mem.sgb_feed) DbgPushCmd(cmd);

	// End of the cart's power-on SGB setup: the border completes, or it hands
	// the screen over. Both, because carts send one or the other, not always both.
	if (cmd == 0x14 || (cmd == 0x17 && len >= 2 && (data[1] & 0x03) == 0))
		impl_->boot_setup_done = true;
	if (SerialTraceEnabled())
	{
		const int ts = SerialGetTraceSeat();
		char m[200];
		int  n = snprintf(m, sizeof m, "sgbcmd p%d f=%u c=%02X n=%u",
		                  impl_->mem.sgb_feed ? 1 : (ts >= 0 ? ts + 1 : 0),
		                  impl_->ppu.frame_no, cmd, len / 16u);
		n = TraceHex(m, sizeof m, n, data, len < 32 ? len : 32);
		SerialTraceMsg(m);
	}

	// No BIOS = a plain Game Boy: ignoring every SGB command keeps
	// detection dead (no MLT_REQ reply, no palettes), so games behave
	// exactly as on a DMG - including offering their link modes. The
	// acid-test runner's authentic-SGB mode re-enables processing.
	if (!impl_->BiosMode() && !impl_->sgb_authentic) return;

	// Border probe: every processed command bumps this, so a headless
	// tool can wait out a cart's whole SGB init chatter.
	++impl_->border_transfers;

	// A core in a link session is a Game Boy on a cable: it answers no
	// detection and spends no frame on a border it never draws. Palettes
	// and attributes are pure bookkeeping, and a seat's window is colored
	// from them - see S9xSGBSplitCopySeatFrame.
	const bool passive = impl_->sgb_pkt.passive_commands;

	// The bulk transfers are read off the LCD a frame later, never out of
	// VRAM (see BorderCapture). A seat's border is the master's SNES
	// picture, so it only stages the two it colors itself with.
	if (cmd == 0x0B || cmd == 0x13 || cmd == 0x14 || cmd == 0x15)
	{
		if (passive && (cmd == 0x13 || cmd == 0x14)) return;
		impl_->border_capture.cmd = cmd;
		impl_->border_capture.staged_frame = impl_->ppu.frame_no;
		std::memcpy(impl_->border_capture.pkt, data, 16);
		impl_->border_capture.skip = 1;
		if (impl_->sgbc) impl_->sgbc_trn.Arm();
		impl_->ppu.frame_ready = false;
		if (cmd == 0x13) ++g_sgb_dbg.pkt_chr;
		if (cmd == 0x14) ++g_sgb_dbg.pkt_pct;
		return;
	}

	SgbHandleCommand(impl_->sgb_state, cmd, data, len,
	                 impl_->ppu.vram,
	                 impl_->ppu.framebuffer);
}

// ===================================================================
// State serialization
//
// Layout:
//   [0..3]   magic "SGB!"
//   [4..7]   version (u32 LE)
//   [8..11]  payload length (u32 LE)
//   [12..]   payload fields in Visit() order
//
// Version 1: initial format.
// ===================================================================

namespace {

constexpr uint32_t SGB_STATE_MAGIC   = 0x21424753u;  // 'S''G''B''!' LE
// v2: add icd2 bridge + ppu.t_cycles. v1 loads cleanly (new fields default-init).
// v3: add mem.boot_rom_enabled + cache_valid/cached_packets/replays_done +
//     mem.serial_control + post-boot misc. Without boot_rom_enabled the GB
//     remaps boot ROM at $0000-$00FF after a load → IRQ vectors land in
//     boot-ROM space, CPU jumps into BIOS-handshake code, game "resets".
//     Without cache_valid/cached_packets any subsequent $6003 0→1 toggle
//     by the SNES BIOS triggers a full Reset() and re-runs the handshake.
// v4: add CGB state - VRAM bank 1, WRAM banks 2-7, BG/OBJ palette RAM,
//     VBK/SVBK/KEY1/double-speed, HDMA. v1-3 loads skip the v4 block and
//     the CGB fields keep their reset defaults (correct for DMG/SGB carts).
// v6: add mem.key0 - CGB boot CPU-mode select; dmg_compat derives from it.
// v8: add the Super Game Boy Color flag, so a state names the kind of session
//     it came from (the SNES ROM differs: SGBC runs a patched BIOS).
// v10: add ppu.cgb_pal_written. Older states derive it from the palette RAM.
// v11: add the in-flight DMA, PPU pipeline and APU internals. Older states
//      load them from fixed defaults instead of the pre-load session's.
// v12: add ppu.blank_defer (CGB LCD-off repeat window).
// v13: add mem.rp, the Game Boy Color infrared port.
// v14: add mem.cart_ir, the HuC1 cartridge's infrared LED.
// v15: add the GB KISS LINK's progress through its job.
// v16: add the Barcode Boy's side of the wire.
// v17: add the Bardigun card reader's.
// v18: add the HuC3/TAMA5 cartridge speaker's tone in progress.
// v19: add the HuC3 melody in progress.
// v20: add the ICD2 joypad-ID lock (bsnes joypLock); older states load it at power-on 1.
// v21: add the Mobile Adapter GB's packet in flight and its server's connections.
// v22: add the Gambatte-tested PPU, memory and APU timing state (master's v13).
// v23: add the Game Boy Printer's packet in flight, image memory and print in progress.
constexpr uint32_t SGB_STATE_VERSION = 23;

enum class IoMode : uint8_t { Size, Save, Load };

struct IoCtx
{
	uint8_t       *wbuf;
	const uint8_t *rbuf;
	size_t         pos;
	size_t         cap;
	IoMode         mode;
	bool           ok;
	uint32_t       version;
	bool           sgbc_mismatch = false;
};

inline void IoBytes(IoCtx &c, void *data, size_t n)
{
	if (!c.ok) return;
	if (c.mode != IoMode::Size && c.pos + n > c.cap) { c.ok = false; return; }
	if      (c.mode == IoMode::Save) std::memcpy(c.wbuf + c.pos, data, n);
	else if (c.mode == IoMode::Load) std::memcpy(data, c.rbuf + c.pos, n);
	c.pos += n;
}

template <typename T>
inline void IoField(IoCtx &c, T &v)
{
	IoBytes(c, &v, sizeof v);
}

void VisitState(Emulator::Impl &impl, IoCtx &c)
{
	// ----- CPU -----
	IoField(c, impl.cpu.State());

	// ----- Memory (skip pointer fields — they're relinked after load) -----
	IoBytes(c, impl.mem.wram, 0x2000);   // legacy DMG WRAM; CGB banks 2-7 in v4 block
	IoBytes(c, impl.mem.hram, sizeof impl.mem.hram);
	IoField(c, impl.mem.ie);
	IoField(c, impl.mem.if_);
	IoField(c, impl.mem.serial_data);

	// ----- Cart MBC + SRAM (ROM is static, not serialized) -----
	IoField(c, impl.cart.mbc);

	const size_t cart_sram = impl.cart.sram.size();
	uint32_t sram_size = static_cast<uint32_t>(cart_sram);
	IoField(c, sram_size);
	if (c.mode == IoMode::Load) impl.cart.sram.resize(sram_size);
	if (sram_size > 0) IoBytes(c, impl.cart.sram.data(), sram_size);
	// A state from before Command Master had its 93LC66 holds half the EEPROM.
	if (c.mode == IoMode::Load && impl.cart.mbc.type == MbcType::MBC7 && impl.cart.sram.size() < cart_sram)
		impl.cart.sram.resize(cart_sram, 0xFF);

	// ----- PPU -----
	IoBytes(c, impl.ppu.vram, 0x2000);   // legacy bank 0; CGB bank 1 in v4 block
	IoBytes(c, impl.ppu.oam,  sizeof impl.ppu.oam);
	IoField(c, impl.ppu.lcdc);
	IoField(c, impl.ppu.stat);
	IoField(c, impl.ppu.scy);
	IoField(c, impl.ppu.scx);
	IoField(c, impl.ppu.ly);
	IoField(c, impl.ppu.lyc);
	IoField(c, impl.ppu.bgp);
	IoField(c, impl.ppu.obp0);
	IoField(c, impl.ppu.obp1);
	IoField(c, impl.ppu.wy);
	IoField(c, impl.ppu.wx);
	IoField(c, impl.ppu.mode);
	IoField(c, impl.ppu.mode_clock);
	IoField(c, impl.ppu.window_line);
	IoField(c, impl.ppu.stat_line_high);
	IoBytes(c, impl.ppu.framebuffer,      sizeof impl.ppu.framebuffer);
	IoBytes(c, impl.ppu.scanline_bg_raw,  sizeof impl.ppu.scanline_bg_raw);
	IoField(c, impl.ppu.frame_ready);

	// ----- APU channels + master regs + frame sequencer -----
	// (sample buffer + accumulators are transient and reset on load.)
	IoField(c, impl.apu.ch1);
	IoField(c, impl.apu.ch2);
	IoField(c, impl.apu.ch3);
	IoField(c, impl.apu.ch4);
	IoField(c, impl.apu.nr50);
	IoField(c, impl.apu.nr51);
	IoField(c, impl.apu.master_enabled);
	IoField(c, impl.apu.div_divider);
	IoField(c, impl.apu.lf_div);

	// ----- Timer / Joypad -----
	IoField(c, impl.timer);
	// Serialize only the GB-side joypad fields (size, dpad, btns,
	// prev_mask) — keeping the on-disk layout byte-identical to v1
	// even though the struct now also holds SGB-bridge state
	// (sgb_active, sgb_index, sgb_pads). Those reconstruct from
	// icd2 + BIOS writes within one frame after load, so persisting
	// them would only complicate save-state compat.
	IoField(c, impl.joypad.select);
	IoField(c, impl.joypad.dpad);
	IoField(c, impl.joypad.btns);
	IoField(c, impl.joypad.prev_mask);

	// ----- SGB command layer -----
	IoField(c, impl.sgb_pkt);
	IoField(c, impl.sgb_state);

	// ----- Emulator-level config -----
	IoField(c, impl.run_mode);
	IoField(c, impl.clock_mul);

	// v2 additions: ICD2 bridge + PPU master clock. v1 saves do not
	// include these — the load path leaves them at their current values
	// (icd2 default-init when the emulator was cold-started; ppu.t_cycles
	// whatever the runtime had advanced to). For BIOS-mode saves the
	// icd2.control GB-release bit is what gates per-opcode GB sync, so a
	// v1 cross-session load freezes the GB; v2 fixes that.
	if (c.version >= 2)
	{
		IoField(c, impl.ppu.t_cycles);
		IoField(c, impl.icd2);
	}

	// v3 additions: state that ColdReset re-defaults to "fresh boot"
	// values, but which the game has already moved past mid-session.
	//   mem.boot_rom_enabled — Reset() re-maps boot ROM at $0000-$00FF
	//     whenever boot_rom_loaded is set. Without restoring this flag a
	//     mid-game load leaves the boot ROM exposed, so the next IRQ
	//     vector read (vectors live at $0040-$0060) returns boot-ROM
	//     bytes and the GB jumps into handshake code — looks identical
	//     to a BIOS reset.
	//   mem.serial_control — bit 7 = transfer-in-progress; games waiting
	//     on $FF02 would otherwise hang after a load.
	//   cache_valid / cached_packets / cached_count / replays_done —
	//     unused since every $6003 release power-cycles the GB; layout only.
	//   border_capture / border_fade_frames — in-flight CHR/PCT_TRN
	//     capture + BIOS-mode border crossfade. Visual only but cheap.
	//   boot_handoff_* / handoff_frames — first 30 frames after the
	//     boot ROM writes $FF50. Affects BG-tilemap cleanup heuristic.
	//   ppu.draw_x / sprites[] / sprite_count / window_active /
	//   window_start_x / scanline_raw — mid-scanline state. Without
	//     these, the first scanline after a load draws with the latched
	//     sprite list from frame zero.
	if (c.version >= 3)
	{
		IoField(c, impl.mem.boot_rom_enabled);
		IoField(c, impl.mem.serial_control);
		IoBytes(c, impl.cached_packets, sizeof impl.cached_packets);
		IoField(c, impl.cached_count);
		IoField(c, impl.cache_valid);
		IoField(c, impl.replays_done);
		IoField(c, impl.border_capture);
		IoField(c, impl.border_fade_frames);
		IoField(c, impl.boot_handoff_captured);
		IoField(c, impl.boot_handoff_regs);
		IoField(c, impl.handoff_frames);
		IoField(c, impl.ppu.draw_x);
		// Fixed at the hardware cap, not sizeof: Ppu::sprites is oversized for
		// the no-sprite-limit hack and states must stay byte-compatible. The
		// tail is mid-scanline scratch, recomputed at the next mode 2 → 3.
		IoBytes(c, impl.ppu.sprites, sizeof impl.ppu.sprites[0] * GB_OAM_SCAN_LIMIT);
		IoField(c, impl.ppu.sprite_count);
		IoField(c, impl.ppu.window_active);
		IoField(c, impl.ppu.window_start_x);
		IoBytes(c, impl.ppu.scanline_raw, sizeof impl.ppu.scanline_raw);
	}

	// v4 additions: Game Boy Color state. Older saves skip this block and
	// the CGB fields keep their reset defaults (correct for DMG/SGB carts).
	if (c.version >= 4)
	{
		IoBytes(c, impl.mem.wram + 0x2000, 0x6000);
		IoBytes(c, impl.ppu.vram + 0x2000, 0x2000);
		IoBytes(c, impl.ppu.bg_pal,  sizeof impl.ppu.bg_pal);
		IoBytes(c, impl.ppu.obj_pal, sizeof impl.ppu.obj_pal);
		IoField(c, impl.ppu.vbk);
		IoField(c, impl.ppu.bcps);
		IoField(c, impl.ppu.ocps);
		IoField(c, impl.mem.svbk);
		IoField(c, impl.mem.key1_armed);
		IoField(c, impl.mem.double_speed);
		IoField(c, impl.mem.hdma1);
		IoField(c, impl.mem.hdma2);
		IoField(c, impl.mem.hdma3);
		IoField(c, impl.mem.hdma4);
		IoField(c, impl.mem.hdma5);
		IoField(c, impl.mem.hdma_src);
		IoField(c, impl.mem.hdma_dst);
		IoField(c, impl.mem.hdma_len);
		IoField(c, impl.mem.hdma_active);
		IoField(c, impl.cgb_mode);
	}

	// v5: window WY-trigger latch. Older saves skip it (default false); since
	// saves are taken at VBlank where the latch is always reset, this only
	// matters for a load that lands mid-frame, which self-corrects next VBlank.
	if (c.version >= 5)
	{
		IoField(c, impl.ppu.wy_triggered);
	}

	if (c.version >= 6)
	{
		IoField(c, impl.mem.key0);
	}

	// v7: scrambled-unlicensed mapper state (BBD/Sintax/Vast Fame etc.);
	// v9 appended the Zook Z fields, so older blobs stop at the old size.
	if (c.version >= 9)
	{
		IoField(c, impl.cart.unl);
	}
	else if (c.version >= 7)
	{
		IoBytes(c, &impl.cart.unl, offsetof(MbcUnl, vfz_on));
	}

	// v8: which kind of session made the state. A Super Game Boy Color
	// session runs a patched SGB2 BIOS on the SNES side, so a state from the
	// other kind would resume inside code that is not there.
	if (c.version >= 8)
	{
		uint8_t sgbc = impl.sgbc ? 1 : 0;
		IoField(c, sgbc);
		if (c.mode == IoMode::Load && (sgbc != 0) != impl.sgbc)
			c.sgbc_mismatch = true;
	}

	// v10: has the cart written CGB palettes? The palette RAM itself is in
	// the v4 block, but the flag gates the Super Game Boy Color pane on the
	// colour frame - without it a load (the BIOS-mode soft reset restores
	// one) drops the pane to the mono fallback until the cart's next palette
	// write, which a static screen never makes.
	if (c.version >= 10)
	{
		IoField(c, impl.ppu.cgb_pal_written);
	}

	// v11: everything else that runs mid-frame. A state is taken right after
	// VBlank starts, while the game's OAM DMA and VBlank IRQ are in flight.
	if (c.version >= 11)
	{
		Memory &m = impl.mem;
		IoField(c, m.serial_bits);
		IoField(c, m.serial_guard);
		IoField(c, m.ff72);
		IoField(c, m.ff73);
		IoField(c, m.ff74);
		IoField(c, m.ff75);
		IoField(c, m.hdma_hblank_latch);
		IoField(c, m.dma_stall);
		IoField(c, m.late_addr);
		IoField(c, m.late_value);
		IoField(c, m.late_dots);
		IoField(c, m.ds_tick_rem);
		IoField(c, m.dma_active);
		IoField(c, m.dma_index);
		IoField(c, m.dma_src);
		IoField(c, m.dma_setup);
		IoField(c, m.dma_src_next);
		IoField(c, m.dma_bus_byte);
		IoBytes(c, m.dma_oam_old, sizeof m.dma_oam_old);
		IoField(c, m.dma_last);
		IoField(c, m.dma_vram_bypass);

		Ppu &p = impl.ppu;
		IoField(c, p.mode3_sprite_stall);
		IoField(c, p.mode3_hold);
		IoField(c, p.latched_wx);
		IoField(c, p.fetch_scy);
		IoField(c, p.latched_bgp);
		IoField(c, p.lyc_relatch);
		IoField(c, p.vblank_irq_at);
		IoField(c, p.stat_irq_delay);
		IoField(c, p.present_hold);
		IoField(c, p.boot_logo_hold);
		IoField(c, p.stop_display);
		IoField(c, p.tm);
		IoField(c, p.om);
		IoField(c, p.wx_write_cooldown);
		IoField(c, p.lcdon_first);
		IoField(c, p.lcdon_pad);
		IoField(c, p.ly_change_t);
		IoField(c, p.ly_prev);
		IoField(c, p.pal_glitch);
		IoField(c, p.pal_glitch_reg);
		IoField(c, p.pal_glitch_next);
		IoField(c, p.scan_y_bus);
		IoField(c, p.scan_x_bus);
		IoField(c, p.lcdon_line);
		IoField(c, p.ly_lag);
		IoField(c, p.lcdc_shadow);
		IoField(c, p.lcdc_d2);
		IoField(c, p.lcdc_d3);
		IoField(c, p.lcdc_d4);
		IoField(c, p.wx_d1);
		IoField(c, p.wx_d2);
		IoField(c, p.wx_d3);
		IoField(c, p.wx_d4);
		IoField(c, p.tile_sel_glitch);
		IoField(c, p.sel_glitch_data);
		IoField(c, p.boot_skew);
		IoBytes(c, p.raw_framebuffer, sizeof p.raw_framebuffer);
		IoBytes(c, p.layer,           sizeof p.layer);
		IoBytes(c, p.color_fb,        sizeof p.color_fb);

		Apu &a = impl.apu;
		IoBytes(c, a.is_active, sizeof a.is_active);
		IoField(c, a.skip_div_event);
		IoField(c, a.pending_envelope_tick);
		IoField(c, a.apu_tick_parity);
		IoField(c, a.square_sweep_countdown);
		IoField(c, a.square_sweep_calculate_countdown);
		IoField(c, a.square_sweep_calculate_countdown_reload_timer);
		IoField(c, a.sweep_length_addend);
		IoField(c, a.shadow_sweep_sample_length);
		IoField(c, a.unshifted_sweep);
		IoField(c, a.square_sweep_instant_calculation_done);
		IoField(c, a.channel_1_restart_hold);
		IoField(c, a.channel1_completed_addend);
		IoField(c, a.noise_counter_active);
		IoField(c, a.noise_background_counter_active);
		IoField(c, a.lfsr_stepped_in_narrow);
		IoField(c, a.lfsr_bit_7_before_step);
		IoField(c, a.noise_started_with_dac_disabled);

		IoField(c, impl.joypad.mlt_players);
		IoField(c, impl.joypad.mlt_index);
		IoBytes(c, impl.cart.camera_regs, sizeof impl.cart.camera_regs);
		IoField(c, impl.run_target);   // the last frame's overshoot, owed by the next
	}
	if (c.version >= 12)
		IoField(c, impl.ppu.blank_defer);
	// v22: the Gambatte-tested timing state.
	if (c.version >= 22)
	{
		IoBytes(c, impl.mem.oam_ext, sizeof impl.mem.oam_ext);
		IoField(c, impl.ppu.vly_early);
		IoField(c, impl.ppu.dot_time);
		IoField(c, impl.ppu.ly_change_dot);
		IoField(c, impl.ppu.tsg_count);
		IoField(c, impl.ppu.stat_prev);
		IoField(c, impl.ppu.lyc_prev);
		IoField(c, impl.ppu.stat_wr_dot);
		IoField(c, impl.ppu.lyc_wr_dot);
		IoField(c, impl.ppu.irqv_line);
		IoField(c, impl.ppu.irqv_line_b);
		IoField(c, impl.mem.hdma_req);
		IoField(c, impl.mem.hdma_req_at);
		IoField(c, impl.mem.halt_hdma);
		IoField(c, impl.mem.serial_half);
		IoField(c, impl.ppu.obj_size_dot);
		IoField(c, impl.mem.halt_rewind);
		IoField(c, impl.mem.pf_valid);
		IoField(c, impl.mem.pf_op);
		IoField(c, impl.mem.hdma_busy_until);
		IoField(c, impl.mem.dma_hold);
		IoField(c, impl.mem.dma_grace);
		IoField(c, impl.mem.dma_hij_left);
		IoField(c, impl.mem.dma_hij_src);
		IoField(c, impl.mem.dma_hij_i);
		IoField(c, impl.mem.dma_skip);
		IoField(c, impl.mem.dma_hij_wait);
		IoField(c, impl.ppu.wsnap);
		IoField(c, impl.mem.apu_phase);
		IoField(c, impl.mem.apu_div_lag);
		IoField(c, impl.mem.apu_div_fresh);
		IoField(c, impl.ppu.sev);
		IoField(c, impl.ppu.obj_wait);
		IoField(c, impl.ppu.obj_defer_slot);
		IoField(c, impl.ppu.obj_defer_left);
		IoField(c, impl.ppu.obj_done_dot);
		IoField(c, impl.ppu.td_cnt);
		IoField(c, impl.ppu.td_on);
		IoField(c, impl.ppu.td_val);
		IoField(c, impl.ppu.td_glitch);
		IoField(c, impl.mem.late_td);
		IoField(c, impl.mem.halt_dot);
		IoField(c, impl.ppu.scx_tm);
		IoField(c, impl.ppu.scx_tm_pend);
		IoField(c, impl.ppu.scx_tm_cnt);
		IoField(c, impl.ppu.disc_dot);
		IoField(c, impl.ppu.disc_pos);
		IoField(c, impl.ppu.disc_fresh);
		IoField(c, impl.ppu.disc_hit);
		IoField(c, impl.ppu.we_up_cnt);
		IoField(c, impl.ppu.wc_started);
	}
	else if (c.mode == IoMode::Load)
	{
		std::memset(impl.mem.oam_ext, 0, sizeof impl.mem.oam_ext);
		impl.ppu.vly_early = false;
		impl.ppu.dot_time = impl.ppu.ly_change_dot = 0;
		impl.ppu.tsg_count = 0;
		impl.ppu.stat_prev = impl.ppu.stat;
		impl.ppu.lyc_prev  = impl.ppu.lyc;
		impl.ppu.stat_wr_dot = impl.ppu.lyc_wr_dot = 0;
		impl.ppu.irqv_line = impl.ppu.irqv_line_b = impl.ppu.stat_line_high;
		impl.mem.hdma_req = impl.mem.halt_hdma = 0;
		impl.mem.hdma_req_at = 0;
		impl.mem.serial_half = false;
		impl.ppu.obj_size_dot = -1000;
		impl.mem.halt_rewind = 0;
		impl.mem.pf_valid = false;
		impl.mem.pf_op = 0;
		impl.mem.hdma_busy_until = 0;
		impl.mem.dma_hold = false;
		impl.mem.dma_grace = 0;
		impl.mem.dma_hij_left = 0;
		impl.mem.dma_hij_src = 0;
		impl.mem.dma_hij_i = 0;
		impl.mem.dma_skip = false;
		impl.mem.dma_hij_wait = 0;
		impl.ppu.wsnap[0] = WinSnap{};
		impl.ppu.wsnap[1] = WinSnap{};
		impl.mem.apu_phase = 0;
		impl.mem.apu_div_lag = 0;
		impl.mem.apu_div_fresh = false;
		impl.ppu.td_cnt = 0;
		impl.ppu.td_on = false;
		impl.ppu.td_glitch[0] = impl.ppu.td_glitch[1] = false;
		impl.mem.late_td = 0;
		impl.mem.halt_dot = 0;
		impl.ppu.scx_tm = impl.ppu.scx; impl.ppu.scx_tm_pend = 0; impl.ppu.scx_tm_cnt = 0;
		impl.ppu.disc_dot = -1000; impl.ppu.disc_hit = false;
		impl.ppu.we_up_cnt = 0;
		impl.ppu.wc_started[0] = impl.ppu.wc_started[1] = false;
		impl.ppu.sev = StatEv{};
		impl.ppu.sev.stat = impl.ppu.stat;
		impl.ppu.sev.lyc  = impl.ppu.lyc;
	}

	// v13: the infrared port. A lit LED restarts its fade at the load.
	if (c.version >= 13)
	{
		IoField(c, impl.mem.rp);
		if (c.mode == IoMode::Load)
			impl.mem.rp_lit_at = (impl.mem.rp & 0x01) ? impl.ppu.t_cycles : -1;
	}

	// v14: the HuC1 cartridge's infrared LED.
	if (c.version >= 14)
		IoField(c, impl.mem.cart_ir);

	// v15: the GB KISS LINK facing this cart, mid-job or not.
	if (c.version >= 15)
	{
		std::vector<uint8_t> link(KissLinkStateBytes());
		if (c.mode == IoMode::Save) KissLinkStateSave(impl.mem, link.data());
		IoBytes(c, link.data(), link.size());
		if (c.mode == IoMode::Load && c.ok) KissLinkStateLoad(impl.mem, link.data());
	}

	// v16: the Barcode Boy's side of the wire, and a card waiting in it.
	if (c.version >= 16)
	{
		std::vector<uint8_t> bb(BarcodeBoyStateBytes());
		if (c.mode == IoMode::Save) BarcodeBoyStateSave(bb.data());
		IoBytes(c, bb.data(), bb.size());
		if (c.mode == IoMode::Load && c.ok) BarcodeBoyStateLoad(bb.data());
	}

	// v17: the Bardigun reader's swipe in flight, and a card waiting in it.
	if (c.version >= 17)
	{
		std::vector<uint8_t> bd(BardigunStateBytes());
		if (c.mode == IoMode::Save) BardigunStateSave(bd.data());
		IoBytes(c, bd.data(), bd.size());
		if (c.mode == IoMode::Load && c.ok) BardigunStateLoad(bd.data());
	}

	// v18: the cartridge speaker, mid-tone or silent.
	if (c.version >= 18)
	{
		IoField(c, impl.apu.speaker.tone);
		IoField(c, impl.apu.speaker.pattern);
		IoBytes(c, impl.apu.speaker.prog, sizeof impl.apu.speaker.prog);
		IoField(c, impl.apu.speaker.step);
		IoField(c, impl.apu.speaker.left);
		IoField(c, impl.apu.speaker.on);
		IoField(c, impl.apu.speaker.hz);
		IoField(c, impl.apu.speaker.phase);
	}

	// v19: the HuC3 melody.
	if (c.version >= 19)
	{
		IoField(c, impl.apu.speaker.melody);
		IoBytes(c, impl.apu.speaker.score, sizeof impl.apu.speaker.score);
		IoField(c, impl.apu.speaker.pos);
		IoField(c, impl.apu.speaker.transpose);
		IoField(c, impl.apu.speaker.length);
	}

	// v20: the ICD2 joypad-ID lock.
	if (c.version >= 20)
		IoField(c, impl.icd_joyp_lock);
	else if (c.mode == IoMode::Load)
		impl.icd_joyp_lock = 1;

	// v21: the Mobile Adapter GB, mid-packet or idle, and what its server holds.
	if (c.version >= 21)
	{
		std::vector<uint8_t> ma(MobileStateBytes());
		if (c.mode == IoMode::Save) MobileStateSave(ma.data());
		IoBytes(c, ma.data(), ma.size());
		if (c.mode == IoMode::Load && c.ok) MobileStateLoad(ma.data());
	}

	// v23: the Game Boy Printer, mid-packet, mid-print or idle.
	if (c.version >= 23)
	{
		std::vector<uint8_t> pr(PrinterStateBytes());
		if (c.mode == IoMode::Save) PrinterStateSave(pr.data());
		IoBytes(c, pr.data(), pr.size());
		if (c.mode == IoMode::Load && c.ok) PrinterStateLoad(pr.data());
	}
}

// What a pre-v11 state lacks: settle it to an idle VBlank rather than keep
// whatever the session running before the load left there.
void DefaultUnsavedState(Emulator::Impl &impl)
{
	Memory &m = impl.mem;
	m.serial_bits = m.serial_guard = 0;
	m.ff72 = m.ff73 = m.ff74 = m.ff75 = 0;
	m.hdma_hblank_latch = false;
	m.dma_stall   = 0;
	m.late_addr   = 0;
	m.late_value  = 0;
	m.late_dots   = -1;
	m.ds_tick_rem = 0;
	m.dma_active  = false;
	m.dma_index   = 0;
	m.dma_src     = 0;
	m.dma_setup   = 0;
	m.dma_src_next = 0;
	m.dma_bus_byte = 0xFF;
	std::memcpy(m.dma_oam_old, impl.ppu.oam, sizeof m.dma_oam_old);
	m.dma_last    = 0xFF;
	m.dma_vram_bypass = false;

	Ppu &p = impl.ppu;
	const bool om_emits = p.om.emits;
	p.tm = PixelMachine{};
	p.om = PixelMachine{};
	p.om.emits = om_emits;
	p.mode3_sprite_stall = 0;
	p.mode3_hold     = -1;
	p.latched_wx     = p.wx;
	p.fetch_scy      = p.scy;
	p.latched_bgp    = p.bgp;
	p.lyc_relatch    = false;
	p.vblank_irq_at  = 0;
	p.stat_irq_delay = 0;
	p.present_hold   = false;
	p.boot_logo_hold = false;
	p.stop_display   = 0;
	p.wx_write_cooldown = 0;
	p.lcdon_first    = false;
	p.lcdon_pad      = 0;
	p.ly_change_t    = 0;
	p.ly_prev        = p.ly;
	p.pal_glitch     = 0;
	p.scan_y_bus = p.scan_x_bus = 0;
	p.lcdon_line     = false;
	p.ly_lag         = 0;
	p.lcdc_shadow = p.lcdc_d2 = p.lcdc_d3 = p.lcdc_d4 = p.lcdc;
	p.wx_d1 = p.wx_d2 = p.wx_d3 = p.wx_d4 = p.wx;
	p.tile_sel_glitch = 0;
	p.sel_glitch_data = 0;
	p.boot_skew       = 0;

	Apu &a = impl.apu;
	for (bool &on : a.is_active) on = false;   // until the next trigger
	a.skip_div_event = 0;
	a.pending_envelope_tick = false;
	a.apu_tick_parity = 0;
	a.square_sweep_countdown = 0;
	a.square_sweep_calculate_countdown = 0;
	a.square_sweep_calculate_countdown_reload_timer = 0;
	a.sweep_length_addend = 0;
	a.shadow_sweep_sample_length = a.ch1.sample_length;
	a.unshifted_sweep = false;
	a.square_sweep_instant_calculation_done = false;
	a.channel_1_restart_hold = 0;
	a.channel1_completed_addend = 0;
	a.noise_counter_active = false;
	a.noise_background_counter_active = false;
	a.lfsr_stepped_in_narrow = false;
	a.lfsr_bit_7_before_step = false;
	a.noise_started_with_dac_disabled = false;
}

} // anonymous

size_t Emulator::StateSize() const
{
	IoCtx c{nullptr, nullptr, 0, 0, IoMode::Size, true, SGB_STATE_VERSION};
	VisitState(const_cast<Impl &>(*impl_), c);
	// +12 for header: magic + version + payload_size.
	return c.pos + 12;
}

void Emulator::StateSave(uint8_t *buffer) const
{
	if (!buffer) return;
	PpuBreakLine(impl_->ppu, impl_->mem);

	// Compute payload size first.
	const size_t payload = StateSize() - 12;

	uint32_t magic   = SGB_STATE_MAGIC;
	uint32_t version = SGB_STATE_VERSION;
	uint32_t plen    = static_cast<uint32_t>(payload);
	std::memcpy(buffer + 0, &magic,   4);
	std::memcpy(buffer + 4, &version, 4);
	std::memcpy(buffer + 8, &plen,    4);

	IoCtx c{buffer + 12, nullptr, 0, payload, IoMode::Save, true, SGB_STATE_VERSION};
	VisitState(const_cast<Impl &>(*impl_), c);
}

bool Emulator::StateLoad(const uint8_t *buffer, size_t size)
{
	if (!buffer || size < 12) return false;

	uint32_t magic, version, plen;
	std::memcpy(&magic,   buffer + 0, 4);
	std::memcpy(&version, buffer + 4, 4);
	std::memcpy(&plen,    buffer + 8, 4);

	if (magic != SGB_STATE_MAGIC)        return false;
	if (version < 1 || version > SGB_STATE_VERSION) return false;
	if (size < 12 + plen)                return false;

	IoCtx c{nullptr, buffer + 12, 0, plen, IoMode::Load, true, version};
	impl_->ppu.line_mode = Ppu::LINE_DOTS_ONLY;
	impl_->ppu.quiet     = 0;
	impl_->apu.lag       = 0;
	impl_->apu.mix_mask  = -1;
	VisitState(*impl_, c);
	impl_->ppu.hist_run = 4;
	if (!c.ok) return false;
	if (version < 11)
		DefaultUnsavedState(*impl_);
	if (version < 12)
		impl_->ppu.blank_defer = 0;
	{
		// An MBC7 state from before the accelerometer took input kept no
		// latches, and its rtc_latch meant "latched at level".
		MbcState &m = impl_->cart.mbc;
		if (m.type == MbcType::MBC7 && m.rtc_latched[1] == 0 && m.rtc_latched[3] == 0)
		{
			const bool latched = m.rtc_latch;
			m.rtc_latched[0] = m.rtc_latched[2] = latched ? 0xD0 : 0x00;
			m.rtc_latched[1] = m.rtc_latched[3] = latched ? 0x81 : 0x80;
			m.rtc_latch = !latched;
		}
	}
	if (version < 13)
	{
		impl_->mem.rp        = 0;
		impl_->mem.rp_lit_at = -1;
	}
	if (version < 14)
		impl_->mem.cart_ir = 0;
	if (c.sgbc_mismatch)
	{
		S9xMessage(S9X_INFO, S9X_ROM_INFO,
		           impl_->sgbc ? "State was not saved in Super Game Boy Color mode"
		                       : "State was saved in Super Game Boy Color mode");
		return false;
	}

	if (version < 18)
		ApuSpeakerStop(impl_->apu);
	else if (version < 19)
		impl_->apu.speaker.melody = false;

	// Relink Memory's pointer fields — they were serialized as garbage.
	impl_->mem.sgb_owner = this;
	impl_->mem.ppu    = &impl_->ppu;
	impl_->mem.apu    = &impl_->apu;
	impl_->mem.timer  = &impl_->timer;
	impl_->mem.joypad = &impl_->joypad;
	impl_->mem.serial = &impl_->serial;
	impl_->mem.cart   = &impl_->cart;
	impl_->mem.cpu    = &impl_->cpu.State();

	SerialAfterStateLoad(impl_->serial, impl_->mem);

	impl_->cart.sram_dirty = false;
	impl_->ds_extra        = -1;
	impl_->apu_ds_rem      = 0;
	if (version < 11)
		impl_->run_target  = impl_->ppu.t_cycles;
	impl_->drc_integ       = DrcSteadyStateCorr(impl_->cgb_mode, impl_->run_mode);

	// Reset only the sub-sample integration accumulator. The ring buffer
	// is not serialized but also not wiped — it stays at its current
	// in-memory positions so already-queued samples keep playing across
	// the load. Wiping it on every load broke runahead audio (the hidden
	// frame's samples were discarded each iteration).
	impl_->apu.sample_accum_l   = 0;
	impl_->apu.sample_accum_r   = 0;
	impl_->apu.sample_accum_cnt = 0;
	impl_->apu.sample_timer     = impl_->apu.cycles_per_sample;

	// Re-point the exposed FrameBuffer at the (now-restored) PPU fb.
	impl_->fb.pixels = impl_->ppu.framebuffer;
	impl_->fb.width  = GB_SCREEN_WIDTH;
	impl_->fb.height = GB_SCREEN_HEIGHT;
	impl_->fb.pitch  = GB_SCREEN_WIDTH;

	// Pre-v10 states carry no cgb_pal_written: reset leaves the palette RAM
	// all $FF, so anything else is a cart that has written its own.
	if (version < 10)
	{
		impl_->ppu.cgb_pal_written = false;
		for (size_t i = 0; i < sizeof impl_->ppu.bg_pal; ++i)
			if (impl_->ppu.bg_pal[i] != 0xFF) { impl_->ppu.cgb_pal_written = true; break; }
	}

	impl_->ppu.cgb = impl_->CgbActive();
	impl_->ppu.dmg_compat = impl_->ppu.cgb && impl_->dmg_compat_cgb &&
		(!impl_->mem.boot_rom_enabled || (impl_->mem.key0 & 0x04));
	impl_->ppu.lcd_panel = !impl_->BiosMode() &&
		(impl_->cgb_mode || impl_->run_mode == RunMode::DMG);

	// Reseed the SGB-bridge mirrors on Joypad from icd2 — these are
	// not serialized (see VisitState), so a load with the BIOS not
	// yet refreshing $6004 would otherwise leave the GB seeing stale
	// "all buttons released" instead of the captured pad state.
	impl_->joypad.sgb_active   = impl_->BiosMode() && impl_->mem.sgb_feed;
	impl_->joypad.sgb_probe    = impl_->BiosMode() && !impl_->mem.sgb_feed;
	impl_->joypad.sgb_pads[0]  = impl_->icd2.joypad[0];
	impl_->joypad.sgb_pads[1]  = impl_->icd2.joypad[1];
	impl_->joypad.sgb_pads[2]  = impl_->icd2.joypad[2];
	impl_->joypad.sgb_pads[3]  = impl_->icd2.joypad[3];
	impl_->joypad.sgb_index    = impl_->icd2.input_index;
	impl_->joypad.lines        = JoypadRead(impl_->joypad) & 0x0F;

	return true;
}

void  Emulator::SetClockMultiplier(float m) { impl_->clock_mul = m; }
float Emulator::GetClockMultiplier() const  { return impl_->clock_mul; }

Emulator &Instance()
{
	// One Game Boy per SNES: a seat running its own SGB BIOS drives its own
	// core, not the master's. Heap-backed inside, so the per-machine cost is
	// a pointer. Safe because win32 emulates on the GUI thread - the viewers
	// and the split engine all reach this from the machine that owns it.
	static S9X_MACHINE Emulator g;
	return g;
}

// The core's host hooks are free functions, so they need to know which
// emulator called them. Normal play only ever runs the singleton and
// leaves this null; a worker thread driving its own instance binds it
// for the duration (see ScopedActiveEmulator).
namespace { thread_local Emulator *g_active_emu = nullptr; }

Emulator &ActiveEmulator() { return g_active_emu ? *g_active_emu : Instance(); }

ScopedActiveEmulator::ScopedActiveEmulator(Emulator &e)
	: prev_(g_active_emu) { g_active_emu = &e; }
ScopedActiveEmulator::~ScopedActiveEmulator() { g_active_emu = prev_; }

} // namespace SGB

// C-style facade used by snes9x integration code.
bool S9xSGBInit(void)               { return SGB::Instance().Init(); }
// Split-screen seats (players 2..SGB_MAX_LINK_PLAYERS). Owned here rather than in the SGB
// namespace so every facade below can reach them; managed by the
// S9xSGBSplit* section further down.
namespace {

std::unique_ptr<SGB::Emulator> g_split_cores[SGB_MAX_LINK_PLAYERS - 1];
int g_split_players = 0;   // places at the table, the primary's included; 0 = off
// The table has had a DMG-07 on it: it keeps the adapter down to two players,
// whose emptied places are unplugged ports. A table that started on the direct
// cable moves to the adapter when a third player joins.
bool g_split_hub = false;
// A player who got up mid-game: their Game Boy stays on the cable, unattended,
// until the game lets go of the link (S9xSGBSplitReleaseGhosts).
bool g_split_ghost[SGB_MAX_LINK_PLAYERS - 1] = {};
// A seated player who unlinked: their Game Boy plays on in their window, off the
// cable and out of infrared range. Mid-game its cable end stays plugged in, as a
// ghost's does, until the game lets go of the link (g_split_off_wire).
bool g_split_unlinked[SGB_MAX_LINK_PLAYERS - 1] = {};
bool g_split_off_wire[SGB_MAX_LINK_PLAYERS - 1] = {};
// A seat that takes the master's cheats (Apply Cheats in its window's menu), and
// the bytes they replaced on it, put back when a cheat goes away.
bool g_seat_cheats[SGB_MAX_LINK_PLAYERS - 1] = {};
std::map<uint32_t, uint8_t> g_seat_cheat_saved[SGB_MAX_LINK_PLAYERS - 1];
bool g_ir_facing = false;  // players 1 and 2 face each other's infrared port
bool g_kiss_facing = false; // ... and each other's HuC1/HuC3 cart LED (GB KISS)

// Per-seat Game Boy Model, read at session start (see S9xSGBSplitStart).
// A seat on a model of its own is a different console on the cable, so it
// runs BIOS-less semantics whatever the master is doing.
uint8_t g_split_seat_model[SGB_MAX_LINK_PLAYERS - 1];
bool    g_split_seat_model_init = false;

void SeatModelInit()
{
	if (g_split_seat_model_init) return;
	for (int k = 0; k < SGB_MAX_LINK_PLAYERS - 1; ++k)
		g_split_seat_model[k] = SGB_SEAT_MODEL_MASTER;
	g_split_seat_model_init = true;
}

// True while seat k (0-based) carries a model the master did not hand it.
bool SeatOwnModel(int k)
{
	SeatModelInit();
	return k >= 0 && k < SGB_MAX_LINK_PLAYERS - 1 &&
	       g_split_seat_model[k] != SGB_SEAT_MODEL_MASTER;
}

// External seats: flagged before the session starts, core handed over once
// that machine has loaded (see S9xSGBSplitSetExternalCore).
bool           g_split_external[SGB_MAX_LINK_PLAYERS - 1] = {};
SGB::Emulator *g_split_external_core[SGB_MAX_LINK_PLAYERS - 1] = {};

bool SeatExternal(int k)
{
	return k >= 0 && k < SGB_MAX_LINK_PLAYERS - 1 && g_split_external[k];
}

// Link Other Game seats: their own cart and battery file (see S9xSGBSplitSetSeatRom).
std::vector<uint8_t> g_seat_rom[SGB_MAX_LINK_PLAYERS - 1];
std::string          g_seat_battery[SGB_MAX_LINK_PLAYERS - 1];

// Where seat k's battery lives: its own game's file, else the master's base + player.
std::string SeatBatteryPath(int k, const char *base)
{
	if (!g_seat_rom[k].empty() && !g_seat_battery[k].empty()) return g_seat_battery[k];
	return (base && *base) ? std::string(base) + std::to_string(k + 2) : std::string();
}

bool FileExists(const std::string &path)
{
	FILE *f = fopen(path.c_str(), "rb");
	if (f) fclose(f);
	return f != nullptr;
}

// Loads seat k's battery. A same-game seat with no file of its own starts on
// a clone of the master's save, taken from the master's live cart.
void SeatLoadBattery(SGB::Emulator *core, int k, const char *base)
{
	const std::string sav = SeatBatteryPath(k, base);
	if (!core || !core->HasBattery() || sav.empty()) return;
	// The master's save: its own file, or one loaded with File > Load S-RAM Data.
	if (g_seat_rom[k].empty() && !FileExists(sav) &&
	    (FileExists(base) || (Settings.GBSramPathOverride[0] && FileExists(Settings.GBSramPathOverride))))
		SGB::Instance().SaveBatteryToPath(sav.c_str());
	core->LoadBatteryFromPath(sav.c_str());
}

// The live session's battery base, for a machine seat's Game Boy that joins after the start.
std::string g_split_battery_base;

// Seat k's Game Boy: a split-engine core, or a machine's once it is on the cable.
SGB::Emulator *SeatCore(int k)
{
	return g_split_cores[k] ? g_split_cores[k].get() : g_split_external_core[k];
}

// Each seat's last completed frame, lifted out at its VBlank inside the
// lockstep loop. Cores then never park while others run — a parked seat
// cannot re-arm its serial port, and the adapter clocking bytes into it
// shredded the data phase (F-1 Race's start grid garbled, then hung).
uint16_t g_split_snap[SGB_MAX_LINK_PLAYERS][SGB_GB_SCREEN_W * SGB_GB_SCREEN_H];

// DMG shades of each seat's recent frames, for recoloring seat frames in
// BIOS-mode sessions. A short ring because the two screens are not the
// same age: a seat's frame goes straight to its window, the master's
// crosses the ICD2 ring, the BIOS's VRAM lifts and the SNES PPU first.
// Seats present the ring entry g_pane_delay back — an age MEASURED off the
// presented SNES frame (see MeasurePaneSync), not assumed, because the
// BIOS's lift cadence differs between its display modes (plain carts vs
// SGB carts with borders) and a guessed constant is wrong for one of them.
constexpr int kSnapRing = 8;
uint8_t  g_split_snap_shades[SGB_MAX_LINK_PLAYERS][kSnapRing]
                            [SGB_GB_SCREEN_W * SGB_GB_SCREEN_H];
uint32_t g_split_snap_frame[SGB_MAX_LINK_PLAYERS][kSnapRing];
uint8_t  g_split_snap_head[SGB_MAX_LINK_PLAYERS]  = {};
uint8_t  g_split_snap_count[SGB_MAX_LINK_PLAYERS] = {};
bool     g_split_snap_valid[SGB_MAX_LINK_PLAYERS] = {};

// Recent master frames, dressed at capture exactly as the BIOS colors the
// pane (post-BGP shades through CGRAM + the attribute file), so the pane
// bands of the presented SNES frame can be matched back to the master
// frame they came from.
constexpr int kPaneHist = 12;
struct PaneHist
{
	uint16_t px[SGB_GB_SCREEN_W * SGB_GB_SCREEN_H];
	uint32_t frame_no;
	bool     valid;
};
PaneHist g_pane_hist[kPaneHist];
int      g_pane_hist_head = 0;
uint32_t g_pane_hist_last_frame = 0;

// The measured seat-present age and the published stats.
int         g_pane_delay = 0;
SgbPaneSync g_pane_stats = {};

// Drop every ring frame. A reset leaves the old picture in the windows
// otherwise, and the seats would present pre-reset frames as if they were
// current — so this is both the residue fix and part of staying in step.
// The measured delay survives: it is a property of the BIOS's display
// mode, which a power-cycle re-enters, not of the frames themselves.
void SplitDropSnaps(void)
{
	for (int k = 0; k < SGB_MAX_LINK_PLAYERS; ++k)
	{
		g_split_snap_valid[k] = false;
		g_split_snap_head[k]  = 0;
		g_split_snap_count[k] = 0;
	}
	for (int h = 0; h < kPaneHist; ++h) g_pane_hist[h].valid = false;
	g_pane_hist_last_frame = 0;
	g_pane_stats.valid = false;
}

// The sixteen colors a BIOS-mode GB screen can use, resolved once. CGRAM
// is the ground truth the SNES itself renders from — our packet-decoded
// palettes are not, which is why seats read it directly. Returns whether
// CGRAM is live; when it is not, the attribute map means nothing either.
bool BuildBiosPalette(uint16_t host[4][4])
{
	static constexpr uint16_t kBiosPal[4] = {0x67BE, 0x225D, 0x1956, 0x006A};
	const bool cgram_live = (PPU.CGDATA[0] | PPU.CGDATA[1] |
	                         PPU.CGDATA[2] | PPU.CGDATA[3]) != 0;
	// The pane is a 2bpp layer: its four palettes sit at 4-entry strides
	// (CGRAM 0-15), not on the 16-color rows the 4bpp layers use.
	for (int p = 0; p < 4; ++p)
		for (int s = 0; s < 4; ++s)
		{
			uint16_t bgr;
			if (!cgram_live) bgr = kBiosPal[s];
			else if (s == 0) bgr = PPU.CGDATA[0] & 0x7FFF;
			else             bgr = PPU.CGDATA[p * 4 + s] & 0x7FFF;
			host[p][s] = SGB::BgrToHost(bgr);
		}
	return cgram_live;
}

// The same sixteen for a seat. Only the master's packets reach the SNES,
// so CGRAM holds the master's screen - right for a seat only while both
// show the same thing, and these windows rarely do. A game that colors
// itself is dressed from its own decoded palettes; one that never sends a
// palette packet (the BIOS or the SGB menu chose for it) falls back to
// CGRAM. Returns whether the attribute map means anything.
bool BuildSeatPalette(const SGB::SgbState &st, uint16_t host[4][4])
{
	if (st.palette_writes == 0) return BuildBiosPalette(host);
	for (int p = 0; p < 4; ++p)
		for (int s = 0; s < 4; ++s)
			host[p][s] = SGB::BgrToHost(st.active[p].colors[s] & 0x7FFF);
	return true;
}

void SplitPushShades(int i, const uint8_t *fb, uint32_t frame_no)
{
	const uint8_t h = g_split_snap_head[i];
	std::memcpy(g_split_snap_shades[i][h], fb,
	            SGB_GB_SCREEN_W * SGB_GB_SCREEN_H);
	g_split_snap_frame[i][h] = frame_no;
	g_split_snap_head[i] = static_cast<uint8_t>((h + 1) % kSnapRing);
	if (g_split_snap_count[i] < kSnapRing) ++g_split_snap_count[i];
}

// The ring entry `age` frames back from the newest, clamped to what has
// actually been captured since the last drop.
const uint8_t *SplitShadesAt(int i, int age, uint32_t *frame_no)
{
	if (g_split_snap_count[i] == 0) return nullptr;
	if (age > g_split_snap_count[i] - 1) age = g_split_snap_count[i] - 1;
	const int h = (g_split_snap_head[i] + kSnapRing - 1 - age) % kSnapRing;
	if (frame_no) *frame_no = g_split_snap_frame[i][h];
	return g_split_snap_shades[i][h];
}

// Seat order is player order: a place without a Game Boy - an external seat
// whose machine has not loaded yet, or a seat that left the table - holds it
// as null so the cable index stays the player number.
int SplitCollect(SGB::Emulator *out[SGB_MAX_LINK_PLAYERS])
{
	int n = 0;
	out[n++] = &SGB::Instance();
	for (int k = 0; k < g_split_players - 1 && k < SGB_MAX_LINK_PLAYERS - 1; ++k)
		out[n++] = SeatCore(k);
	return n;
}

// Position i of a SplitCollect result is player i+1; true for a seat whose
// Game Boy belongs to a machine of its own.
bool SplitPosExternal(int i)
{
	return i >= 1 && SeatExternal(i - 1);
}

// The take-turns games: one host (player 1) registers the others one at a
// time, each linking up, entering and unplugging. Their cable, like infrared,
// joins player 1 and the next linked player only (Unlink passes it on).
bool SplitOnePartner(void)
{
	return S9xSGBCartMaxPlayers() > 4 && !S9xSGBCartIsFaceball();
}

// Player 1 and the next linked player at the table face each other while
// Infra-Red or GB KISS is on: one partner at a time, as one GBC faces another.
void SplitAttachIr(void)
{
	SGB::Emulator *cs[SGB_MAX_LINK_PLAYERS];
	const int n = g_split_players >= 2 ? SplitCollect(cs) : 0;
	int j = 1;
	while (j < n && ((!cs[j] && !SplitPosExternal(j)) || g_split_unlinked[j - 1])) ++j;   // past empty and unlinked places
	SGB::IrSetMedia(g_ir_facing, g_kiss_facing);
	if (!(g_ir_facing || g_kiss_facing) || j >= n || !cs[0] || !cs[j] || SplitPosExternal(j))
	{
		SGB::IrUnpair();
		return;
	}
	SGB::IrPair(&cs[0]->DebugImpl()->mem, &cs[j]->DebugImpl()->mem);
}

// Wire the cable across every live core. Session start and checkpoint
// restore both go through here so the cable comes up identically (fresh);
// a seat joining or leaving re-plugs it instead, the rest playing on.
void SplitAttachLink(bool fresh)
{
	SplitAttachIr();
	SGB::Emulator *cs[SGB_MAX_LINK_PLAYERS];
	SGB::Serial   *ss[SGB_MAX_LINK_PLAYERS] = {};
	SGB::Memory   *mm[SGB_MAX_LINK_PLAYERS] = {};
	const int n = SplitCollect(cs);
	int present = 0;
	const bool one_partner = SplitOnePartner();
	for (int i = 0; i < n; ++i)
	{
		// A take-turns game's host has one cable: the first linked player holds it.
		if (one_partner && present >= 2) break;
		if (!cs[i])
		{
			// An external seat whose machine has not loaded yet has no core:
			// the cable stays unplugged until every slot has one. Wiring the
			// empty slot to the master's own port made the master its own link
			// partner, and a transfer waited on itself forever.
			if (SplitPosExternal(i)) { SGB::SerialSplitDetach(); return; }
			continue;   // a seat that left: an empty port
		}
		if (i >= 1 && g_split_off_wire[i - 1]) continue;   // unlinked: an empty port
		ss[i] = &cs[i]->DebugImpl()->serial;
		mm[i] = &cs[i]->DebugImpl()->mem;
		++present;
	}
	if (present < 2) { SGB::SerialSplitDetach(); return; }

	// Adapter-only games ride the DMG-07 even as a 2-seat split; five
	// seats up on the wire is Faceball's ring cable. A third player puts
	// the adapter on the table for good: down to two players again, the
	// emptied places are its unplugged ports.
	const bool ring = present >= 5 && S9xSGBCartIsFaceball();
	if (present > 2 || S9xSGBCartNeedsDmg07()) g_split_hub = true;

	// The adapter takes the places as they are, empty ports and all; the
	// ring and the direct cable join only the consoles present.
	int count = n;
	if (ring || !g_split_hub || n > 4)
	{
		count = 0;
		for (int i = 0; i < n; ++i)
			if (ss[i]) { ss[count] = ss[i]; mm[count] = mm[i]; ++count; }
	}
	if (fresh) SGB::SerialSplitAttach(ss, mm, count, g_split_hub, ring);
	else       SGB::SerialSplitReplug(ss, mm, count, g_split_hub, ring);
}

// Faceball 15-player test mode: one shared pad for seats 5+ (see sgb.h).
// Zero delay by choice — the bots move as one squad; the delay line stays.
constexpr int kEchoStep = 0;
constexpr int kEchoCap  = (SGB_MAX_LINK_PLAYERS - 4) * kEchoStep + 1;
uint16_t g_echo_hist[kEchoCap];
uint32_t g_echo_frames = 0;

// Players 6+ that have a Joypad #N of their own (S9xSGBSplitSetOwnPad).
bool     g_own_pad_present[SGB_MAX_LINK_PLAYERS + 1] = {};
uint16_t g_own_pad[SGB_MAX_LINK_PLAYERS + 1]         = {};

// Faceball's $554C spawn placer retries forever when the stage cannot seat
// everyone: master camped there white, every slave round-waiting. A working
// placement clears the loop within 4 frames even on a nearly full maze, so
// half a second of it is already the unrecoverable spin.
constexpr int kPlacerStuckFrames = 30;
constexpr int kPlacerRearmFrames = 300;
bool g_placer_said  = false;
int  g_placer_clear = 0;
bool g_placer_in[SGB_MAX_LINK_PLAYERS]    = {};
int  g_placer_dwell[SGB_MAX_LINK_PLAYERS] = {};

// Unspent seat cycles held back from the primary's per-opcode BIOS sync.
int32_t g_seat_slave_accum = 0;

// Last rotation state mirrored to the seats, for the trace edge line.
uint8_t g_seat_mlt_mirror = 0;

// A seat whose own MLT_REQ has landed answers from its own ICD2 (packets seen so far).
static bool     g_seat_own_mlt[SGB_MAX_LINK_PLAYERS - 1];
static uint32_t g_seat_mlt_pkts[SGB_MAX_LINK_PLAYERS - 1];

static void SplitSeatMltRearm(void)
{
	for (int k = 0; k < SGB_MAX_LINK_PLAYERS - 1; ++k)
	{
		g_seat_own_mlt[k]  = false;
		g_seat_mlt_pkts[k] = g_split_cores[k] ? g_split_cores[k]->DebugImpl()->icd2.packets_received : 0;
	}
}

// Lift a completed frame out the moment VBlank latches it, then let the
// core run on into the next frame; the blit reads the snapshot.
bool SplitSnapIfReady(SGB::Emulator *core, int i)
{
	SGB::Emulator::Impl *im = core->DebugImpl();
	if (!im->ppu.frame_ready) return false;
	core->BlitScreenGB(g_split_snap[i], SGB_GB_SCREEN_W);
	SplitPushShades(i, im->ppu.framebuffer, im->ppu.frame_no);
	g_split_snap_valid[i] = true;
	im->ppu.frame_ready   = false;
	return true;
}

// Game-phase probe. The pane matcher proved the pane tracks the master's
// framebuffer byte-exactly, yet the windows can still disagree for whole
// seconds (blink text in opposite phases) — which is only possible if the
// CORES sit apart in game time. Log every core's framebuffer-change edge
// on the master's frame clock; on a blinking title the edges fire once a
// phase, and the line-to-line distance IS the cores' game-time offset.
uint32_t g_phase_hash[SGB_MAX_LINK_PLAYERS]      = {};
uint32_t g_phase_last_edge[SGB_MAX_LINK_PLAYERS] = {};

uint32_t PhaseFbHash(const uint8_t *fb)
{
	uint32_t h = 2166136261u;
	for (uint32_t i = 0; i < SGB_GB_SCREEN_W * SGB_GB_SCREEN_H; ++i)
		h = (h ^ fb[i]) * 16777619u;
	return h;
}

// i: 0 = master, 1.. = seats. Quiet unless the wire trace is on; motion
// storms are muted by the 10-frame gap so only blink-style edges print.
void PhaseProbe(int i, const uint8_t *fb)
{
	if (!Settings.SGB_BIOSModeActive || !SGB::SerialTraceEnabled()) return;
	const uint32_t h = PhaseFbHash(fb);
	if (h == g_phase_hash[i]) return;
	g_phase_hash[i] = h;
	const uint32_t f = SGB::Instance().DebugImpl()->ppu.frame_no;
	if (f - g_phase_last_edge[i] >= 10)
	{
		char msg[48];
		snprintf(msg, sizeof(msg), "phase p%d edge f=%u", i + 1, f);
		SGB::SerialTraceMsg(msg);
	}
	g_phase_last_edge[i] = f;
}

// Dress 160x144 DMG shades the way the SGB BIOS colors its pane: per-tile
// palette from the attribute file, colors from the sixteen in `host`.
void PaneDress(const uint8_t *sh, const SGB::SgbState &st, bool colored,
               const uint16_t host[4][4], uint16_t *dest)
{
	for (uint32_t ty = 0; ty < SGB_GB_SCREEN_H / 8; ++ty)
		for (uint32_t tx = 0; tx < SGB_GB_SCREEN_W / 8; ++tx)
		{
			const uint8_t pal = colored
				? (SGB::SgbGetTilePalette(st, tx, ty) & 3) : 0;
			const uint16_t *pc = host[pal];
			for (uint32_t y = ty * 8; y < ty * 8 + 8; ++y)
			{
				const uint8_t *srow = sh   + y * SGB_GB_SCREEN_W + tx * 8;
				uint16_t      *drow = dest + y * SGB_GB_SCREEN_W + tx * 8;
				for (uint32_t x = 0; x < 8; ++x)
					drow[x] = pc[srow[x] & 3];
			}
		}
}

// Called once per master GB frame from the slave loop: predict what the
// BIOS will put on the pane for this frame, so MeasurePaneSync can later
// recognize it on the presented SNES screen and date the pane.
void PaneHistCaptureIfNewFrame(void)
{
	SGB::Emulator::Impl *im = SGB::Instance().DebugImpl();
	if (!im->has_rom) return;
	const uint32_t f = im->ppu.frame_no;
	if (f == g_pane_hist_last_frame) return;
	g_pane_hist_last_frame = f;
	PhaseProbe(0, im->ppu.framebuffer);

	PaneHist &e = g_pane_hist[g_pane_hist_head];
	g_pane_hist_head = (g_pane_hist_head + 1) % kPaneHist;
	e.frame_no = f;
	e.valid    = true;

	const SGB::SgbState &st = im->sgb_state;
	// Packet-decoded palettes: the pane's CGRAM copy lives at 2bpp 4-entry
	// strides (see BuildBiosPalette), and st.active tracks it packet-exact.
	uint16_t host[4][4];
	const bool colored = BuildSeatPalette(st, host);
	if (st.mask_mode == SGB::SGB_MASK_BLACK ||
	    st.mask_mode == SGB::SGB_MASK_BLANK)
	{
		const uint16_t flat = (st.mask_mode == SGB::SGB_MASK_BLACK)
			? SGB::BgrToHost(0) : host[0][0];
		for (uint32_t p = 0; p < SGB_GB_SCREEN_W * SGB_GB_SCREEN_H; ++p)
			e.px[p] = flat;
		return;
	}
	const uint8_t *sh = im->ppu.framebuffer;
	if (st.mask_mode == SGB::SGB_MASK_FREEZE && st.frozen_frame_valid)
		sh = st.frozen_frame;
	PaneDress(sh, st, colored, host, e.px);
}

// Frame-end PCs bias into the VBlank ISR (the chase loop parks cores right
// after their frame latch), so the samples ride the 456-cycle chunks.
inline void SplitPlacerSample(SGB::Emulator *c, int i)
{
	const uint16_t pc = c->DebugImpl()->cpu.State().r.pc;
	if (pc >= 0x554C && pc < 0x55C0) g_placer_in[i] = true;
}

// The level list previews the highlighted maze in the master's RAM before
// anyone confirms it: size in $FFF5/$FFF6, map at $C400, name at $DA2D. The
// placer's draw phase-locks and reaches about four fifths of the floor cells
// — a fifteen-cell stage seats twelve — so the seats can be weighed against
// the maze while the cursor is still on it.
//
// Which screen has the buttons is the game's own to answer: $5A56 installs a
// menu's handler table at $D9FC, and only one call site installs the level
// list's. Without that the staged arena reads identically on the title and
// mode screens, which is where the warning used to fire.
constexpr uint16_t kArenaMenuTable = 0x6D9A;

uint32_t g_maze_seen    = 0;
bool     g_arena_menu   = false;
bool     g_arena_enter  = false;

void SplitRingMazePreview(SGB::Emulator *c, int n)
{
	const SGB::Memory &m = c->DebugImpl()->mem;

	const uint16_t menu = (uint16_t)m.wram[0x19FC] | (uint16_t)m.wram[0x19FD] << 8;
	if (menu != kArenaMenuTable) { g_arena_menu = false; return; }
	// The handler stages the arena after the menu is installed, so hold the
	// entry across the frames where the maze does not read back yet.
	if (!g_arena_menu) { g_arena_menu = true; g_arena_enter = true; }

	const int h = m.hram[0xFFF5 - 0xFF80], w = m.hram[0xFFF6 - 0xFF80];
	if (w < 4 || w > 16 || h < 4 || h > 16) return;
	// Anything already on the board means the round started: too late to
	// warn, and doors move the map under us once it has.
	for (int e = 0; e < 16; ++e)
		if (m.wram[0x0200 + e * 16] & 1) return;

	// Every cell the placer can draw, walls dropped.
	int cells = 0;
	for (int ly = 0; ly < 154; ++ly)
	{
		const int col = (ly >> 4) + 1, row = (ly & 0x0F) + 1;
		if (col >= w - 1 || row >= h - 1) continue;
		if ((m.wram[0x0400 + (col << 4) + row] & 0x0F) != 0x0F) ++cells;
	}

	int      namelen = 0;
	uint32_t id = (uint32_t)w << 8 | (uint32_t)h;
	for (; namelen < 15; ++namelen)
	{
		const uint8_t ch = m.wram[0x1A2D + namelen];
		if (ch < 0x20 || ch > 0x7E) break;
		id = id * 31 + ch;
	}
	// A named arena is the signal that the game really staged one.
	if (namelen < 3) return;
	id = id * 31 + (uint32_t)cells;

	// Once on the way in — the arena the list opens on is a default nobody
	// chose — and again each time the cursor lands on a different one.
	if (id == g_maze_seen && !g_arena_enter) return;
	g_maze_seen  = id;
	g_arena_enter = false;

	const int seats = cells * 4 / 5;
	if (n <= seats) return;

	char buf[96];
	snprintf(buf, sizeof buf, "Map allows only %d players or less. Select a larger map.",
	         seats);
	S9xMessage(S9X_WARNING, S9X_NO_INFO, buf);
}

// How many players the stage did seat: every object the placer got down
// carries an active flag at $C200 + entry * 16.
int SplitPlacerSeated(SGB::Emulator *c)
{
	const uint8_t *wram = c->DebugImpl()->mem.wram;
	int seated = 0;
	for (int e = 0; e < 16; ++e)
		if (wram[0x0200 + e * 16] & 1) ++seated;
	return seated;
}

// A seat still in the placer half a second on is stuck there for good; say
// how far the stage got, once. The spin can break and re-form as the ring
// keeps trying, so only a placer-free stretch — a reset back to the menus —
// arms the message again.
void SplitRingPlacerWatch(SGB::Emulator *cs[], int n)
{
	int stuck = -1;
	for (int i = 0; i < n; ++i)
	{
		if (!g_placer_in[i]) { g_placer_dwell[i] = 0; continue; }
		g_placer_in[i] = false;
		if (++g_placer_dwell[i] >= kPlacerStuckFrames && stuck < 0) stuck = i;
	}
	if (stuck < 0)
	{
		if (g_placer_said && ++g_placer_clear >= kPlacerRearmFrames)
			g_placer_said = false;
		return;
	}
	g_placer_clear = 0;
	if (g_placer_said) return;
	g_placer_said = true;

	const int seated = SplitPlacerSeated(cs[stuck]);
	char buf[96];
	if (seated > 0 && seated < n)
		snprintf(buf, sizeof buf,
		         "Map allows only %d players or less. Select a larger map.",
		         seated);
	else
		snprintf(buf, sizeof buf,
		         "Map is too small for %d players. Select a larger map.", n);
	S9xMessage(S9X_WARNING, S9X_NO_INFO, buf);
}

} // anonymous

// The ring's stage warnings, once per host frame. BIOS mode drives the
// seats from the SNES clock and never reaches S9xSGBSplitRunFrame, so it
// calls this itself rather than going without the warning that keeps a
// too-small maze from hanging the placer.
void S9xSGBSplitRingWatch(void)
{
	SGB::Emulator *cs[SGB_MAX_LINK_PLAYERS];
	const int n = SplitCollect(cs);
	if (n < 5 || !S9xSGBCartIsFaceball()) return;

	SplitRingMazePreview(cs[0], n);
	SplitRingPlacerWatch(cs, n);
}

void S9xSGBDeinit(void)             { SGB::Instance().Deinit(); }

// Resets reach every split-screen seat: the consoles power-cycle
// together, and the local adapter restarts from its ping phase.
// Consoles never come up in step: they are switched on seconds apart
// and their crystals drift after that. Split seats reset together run
// bit-identical instead, so a game that arbitrates the cable by
// "whoever hears nothing first drives it" — Micro Machines promotes
// itself to master after 30 idle ticks — has both seats promote on the
// very same cycle and neither is ever listening. Switch the seat on
// first, by longer than a game's whole probe-and-park window (Renju
// Club's is 0.43 s; F1 Pole Position listens for an adapter, then probes
// until 0.84 s, and an F1 heard while listening locks it up); the head
// start lasts until the next reset re-arms it. Adapter sessions are left
// alone: the DMG-07 owns the clock there and nothing arbitrates for it.
// Game Boy Link > Power On picks the order: > 0 the seat first by that many
// Game Boy cycles (default 1 s), < 0 the master first (the seat waits), 0 both at once.
static int32_t g_seat_head_start = 4194304;
static bool    g_seat_head_start_due[SGB_MAX_LINK_PLAYERS - 1];
static int32_t g_seat_hold[SGB_MAX_LINK_PLAYERS - 1];   // master first: cycles a seat still waits
static int64_t g_master_handoff_t = -1;   // master's t_cycles leaving its boot ROM

// Every console runs off its own crystal: each seat's clock sits a fixed few tens
// of ppm off the master's, so consoles whose frames line up drift apart (Jinsei).
static constexpr int16_t kSeatPpm[SGB_MAX_LINK_PLAYERS] = {
	0, 60, -45, 30, -70, 50, -20, 75, -55, 15, -35, 65, -10, 45, -65, 25, -50, 55 };
static int64_t g_seat_clock_frac[SGB_MAX_LINK_PLAYERS];

int32_t S9xSGBSplitSeatCycles(int player, int32_t master_cycles)
{
	const int k = player - 1;
	if (k < 1 || k >= SGB_MAX_LINK_PLAYERS) return master_cycles;
	g_seat_clock_frac[k] += static_cast<int64_t>(master_cycles) * kSeatPpm[k];
	const int64_t extra = g_seat_clock_frac[k] / 1000000;
	g_seat_clock_frac[k] -= extra * 1000000;
	return master_cycles + static_cast<int32_t>(extra);
}

// The master's one partner at a two-player table, whichever place they sit
// in (their core or their machine's); -1 at any other count.
static int SplitLoneSeat(void)
{
	if (S9xSGBSplitPresentPlayers() != 2) return -1;
	for (int k = 0; k < g_split_players - 1 && k < SGB_MAX_LINK_PLAYERS - 1; ++k)
		if ((g_split_cores[k] || g_split_external[k]) && !g_split_ghost[k]) return k;
	return -1;
}

void S9xSGBSplitSetHeadStart(int32_t cycles) { g_seat_head_start = cycles; }

static void SplitStaggerSeats(void)
{
	std::memset(g_seat_head_start_due, 0, sizeof g_seat_head_start_due);
	std::memset(g_seat_hold, 0, sizeof g_seat_hold);
	std::memset(g_seat_clock_frac, 0, sizeof g_seat_clock_frac);
	g_master_handoff_t = -1;
	// In BIOS mode only a seat mirroring the master spends it, when the hold
	// at the cart's first instruction lets go (SplitRunSeatsSlaved).
	// Two consoles on the direct cable; a table on the DMG-07 is never staggered.
	const int k = SplitLoneSeat();
	if (k < 0 || g_split_hub || S9xSGBCartNeedsDmg07() || g_seat_head_start == 0) return;
	g_seat_head_start_due[k] = true;
}

// Master first: a seat still waiting runs nothing for these cycles.
static bool SplitSeatWaits(int k, int32_t cycles)
{
	if (g_seat_hold[k] <= 0) return false;
	g_seat_hold[k] -= cycles;
	return true;
}

// Spent the moment the seat's boot ROM hands off, not at power-on: the two
// boot logos scroll in step and the gap lands in the game's blank intro.
static void SplitHeadStart(SGB::Emulator *core, int pos)
{
	const int k = pos - 1;
	if (!g_seat_head_start_due[k] || core->DebugImpl()->mem.boot_rom_enabled) return;
	g_seat_head_start_due[k] = false;
	// Seat first: only consoles that came up in step need it; a master whose own boot
	// ROM handed off a frame or more earlier is that far ahead already. Master first:
	// the seat waits either way, as a console switched on later does.
	const int64_t now = SGB::Instance().DebugImpl()->cpu.State().t_cycles;
	const bool apart = g_seat_head_start > 0 && g_master_handoff_t >= 0 && now - g_master_handoff_t > 70224;
	if (SGB::SerialTraceEnabled())
	{
		char msg[96];
		snprintf(msg, sizeof msg, "boot: seat %d head start %d cycles at t=%lld%s", pos + 1,
		         apart ? 0 : (int)g_seat_head_start, (long long)core->DebugImpl()->cpu.State().t_cycles,
		         apart ? " (master booted earlier)" : "");
		SGB::SerialTraceMsg(msg);
	}
	if (apart) return;
	if (g_seat_head_start > 0) core->RunCycles(g_seat_head_start);
	else                       g_seat_hold[k] = -g_seat_head_start;
}

// The master's boot ROM handoff, seen once per lockstep round.
static void SplitNoteMasterHandoff(void)
{
	if (g_master_handoff_t >= 0) return;
	const SGB::Emulator::Impl *mi = SGB::Instance().DebugImpl();
	if (!mi->mem.boot_rom_enabled) g_master_handoff_t = mi->cpu.State().t_cycles;
}

// A seat on a machine of its own spends it in its frontend, as that machine's
// own lockstep slices run while the master waits. Cycles to run; 0 once spent.
int32_t S9xSGBSplitTakeSeatHeadStart(int player)
{
	const int k = player - 2;
	if (k < 0 || k >= SGB_MAX_LINK_PLAYERS - 1 || !g_split_external[k] || !g_seat_head_start_due[k])
		return 0;
	g_seat_head_start_due[k] = false;
	if (SGB::SerialTraceEnabled())
	{
		char msg[80];
		snprintf(msg, sizeof msg, "boot: seat %d machine head start %d cycles", player,
		         (int)g_seat_head_start);
		SGB::SerialTraceMsg(msg);
	}
	if (g_seat_head_start > 0) return g_seat_head_start;
	g_seat_hold[k] = -g_seat_head_start;
	return 0;
}

bool S9xSGBSplitSeatHeld(int player, int32_t gb_cycles)
{
	const int k = player - 2;
	return k >= 0 && k < SGB_MAX_LINK_PLAYERS - 1 && SplitSeatWaits(k, gb_cycles);
}

// BIOS mode: a seat shows the master's pane until the master's boot is
// through, so it gets the logo hold and MASK_EN covers the master does.
static constexpr int kBootHashes = 4;
static bool     g_seat_follow_boot = false;
static bool     g_follow_input     = false;   // a button since power-on: the games can part
static bool     g_seat_settling[SGB_MAX_LINK_PLAYERS] = {};
static uint32_t g_seat_boot_hash[SGB_MAX_LINK_PLAYERS][kBootHashes] = {};

static void SplitFollowMasterBoot(void)
{
	if (S9xSGBIsSeatMachine()) return;   // a seat SNES's own reboot, not the master's
	g_seat_follow_boot = true;
	g_follow_input     = false;
	for (int i = 0; i < SGB_MAX_LINK_PLAYERS; ++i) g_seat_settling[i] = true;
	std::memset(g_seat_boot_hash, 0, sizeof g_seat_boot_hash);
	SplitSeatMltRearm();
}

static void SplitFollowDone(void)
{
	g_seat_follow_boot = false;
	for (int i = 0; i < SGB_MAX_LINK_PLAYERS; ++i) g_seat_settling[i] = false;
}

// Through = the master's pane is the cart's own uncovered picture, after its
// SGB setup (border or mask cancel); a cart the SGB ignores has none to wait for.
static bool SplitMasterBooting(void)
{
	if (!g_seat_follow_boot) return false;
	const SGB::Emulator::Impl *mi = SGB::Instance().DebugImpl();
	if (mi->icd2.joypad[0] != 0xFF) g_follow_input = true;
	const bool covered = mi->ppu.boot_logo_hold || mi->bios_mask_valid ||
		mi->sgb_state.mask_mode != SGB::SGB_MASK_CANCEL || !(mi->ppu.lcdc & 0x80);
	const bool setup_over = mi->boot_setup_done || mi->cart.header.sgb_flag != 0x03 ||
		g_follow_input;
	if (SGB::Instance().IsGBReleased() && !covered && setup_over)
		g_seat_follow_boot = false;
	return g_seat_follow_boot;
}

// Seat i keeps the master's pane while it boots, then until its own picture
// is a new one: a cart can cancel its mask with the TRN payload still on its LCD.
static bool SplitSeatFollowsMaster(int i, const uint8_t *sh)
{
	if (!g_seat_settling[i]) return false;
	const uint32_t h = sh ? PhaseFbHash(sh) : 0;
	uint32_t *seen = g_seat_boot_hash[i];
	if (SplitMasterBooting())
	{
		if (seen[0] != h)
		{
			std::memmove(seen + 1, seen, (kBootHashes - 1) * sizeof *seen);
			seen[0] = h;
		}
		return true;
	}
	if (!g_follow_input)
		for (int k = 0; k < kBootHashes; ++k)
			if (seen[k] == h) return true;
	g_seat_settling[i] = false;
	return false;
}

void S9xSGBReset(void)
{
	SGB::Instance().ColdReset();
	for (int k = 0; k < SGB_MAX_LINK_PLAYERS - 1; ++k)
		if (g_split_cores[k]) g_split_cores[k]->ColdReset();
	SplitDropSnaps();
	g_seat_slave_accum = 0;
	SplitStaggerSeats();
	SplitFollowMasterBoot();
}

// Seat cores live outside snes9x's freeze, so the BIOS-mode soft-reset
// checkpoint has to carry them itself. Without that, a restore leaves the
// seats where the unfreeze's S9xReset put them — the cart's first
// instruction — while the master resumes well into the game, and they
// trail it for the rest of the session.
//
// Only offered while the cable is pristine: the ring/hub state is shared
// and is not in here, so it can only be rebuilt (by SplitAttachLink) at a
// moment when rebuilding it is exact.
bool S9xSGBSplitCheckpointable(void)
{
	return g_split_players >= 2 && SGB::SerialSplitPristine();
}

size_t S9xSGBSplitStateSize(void)
{
	if (g_split_players < 2) return 0;
	size_t n = 8;   // seat count + reserved
	for (int k = 0; k < g_split_players - 1 && k < SGB_MAX_LINK_PLAYERS - 1; ++k)
		n += 4 + (g_split_cores[k] ? g_split_cores[k]->StateSize() : 0);
	return n;
}

bool S9xSGBSplitStateSave(uint8_t *buf, size_t cap)
{
	const size_t need = S9xSGBSplitStateSize();
	if (!buf || need == 0 || cap < need) return false;

	const uint32_t players = (uint32_t)g_split_players, reserved = 0;
	std::memcpy(buf,     &players,  4);
	std::memcpy(buf + 4, &reserved, 4);

	size_t p = 8;
	for (int k = 0; k < g_split_players - 1 && k < SGB_MAX_LINK_PLAYERS - 1; ++k)
	{
		// An empty place saves as size 0; a machine seat's console is not ours to save.
		SGB::Emulator *core = g_split_cores[k].get();
		if (!core && SeatExternal(k)) return false;
		const uint32_t sz = core ? (uint32_t)core->StateSize() : 0;
		if (!core)
		{
			std::memcpy(buf + p, &sz, 4);
			p += 4;
			continue;
		}
		std::memcpy(buf + p, &sz, 4);
		p += 4;
		core->StateSave(buf + p);
		p += sz;
	}
	return true;
}

bool S9xSGBSplitStateLoad(const uint8_t *buf, size_t size)
{
	if (!buf || size < 8 || g_split_players < 2) return false;

	// A session that grew or shrank since the capture is not this one.
	uint32_t players = 0;
	std::memcpy(&players, buf, 4);
	if ((int)players != g_split_players) return false;

	size_t p = 8;
	for (int k = 0; k < g_split_players - 1 && k < SGB_MAX_LINK_PLAYERS - 1; ++k)
	{
		// Every place must be taken or empty as it was at the capture.
		SGB::Emulator *core = g_split_cores[k].get();
		if (p + 4 > size) return false;
		uint32_t sz = 0;
		std::memcpy(&sz, buf + p, 4);
		p += 4;
		if (!core != (sz == 0) || (!core && SeatExternal(k))) return false;
		if (!core) continue;
		if (p + sz > size || !core->StateLoad(buf + p, sz)) return false;
		p += sz;
	}

	// The cable is shared state and was not in the blob; rebuild it exactly
	// as session start does. Pre-reset frames go with it.
	SplitAttachLink(true);
	SplitDropSnaps();
	g_seat_slave_accum = 0;
	SplitFollowDone();   // the checkpoint is taken past the boot
	SplitSeatMltRearm();
	return true;
}

// ---- Link session save states -----------------------------------------------
// Player N's Game Boy is saved beside the master's state as "<file>_pN": its own
// state, then a trailer naming the session moment. A whole-session save's trailer
// also carries the cable, so the master and every seat of that moment resume
// mid-byte; anything less loads each console and keeps the cable as it is.
namespace {

constexpr uint32_t kSeatTrailerMagic   = 0x324B4E4C;   // "LNK2": an 18-seat table
constexpr uint32_t kSeatTrailerMagicV1 = 0x314B4E4C;   // "LNK1": the 15-seat table

template <int Seats>
struct SeatTrailerHeadN
{
	uint32_t magic, head_size;
	uint32_t players;          // places at the table
	uint32_t present;          // bit k: seat k had a Game Boy of ours
	uint8_t  unlinked[Seats - 1];
	uint8_t  off_wire[Seats - 1];
	uint8_t  hub, whole;       // whole: the master and every seat saved together
	int64_t  t[Seats];         // each console's clock at the save, -1 = not ours
	int64_t  clock_frac[Seats];
	int32_t  slave_accum;
	uint32_t cable_size, ir_size;
	uint32_t img_w, img_h;     // the session's preview, in the first seat file only
	char     title[17];        // this file's cart
	uint16_t global_sum;
};
using SeatTrailerHead   = SeatTrailerHeadN<SGB_MAX_LINK_PLAYERS>;
using SeatTrailerHeadV1 = SeatTrailerHeadN<15>;

// An LNK1 head in today's layout; its missing seats were never at that table.
SeatTrailerHead SeatTrailerFromV1(const SeatTrailerHeadV1 &o)
{
	SeatTrailerHead h = {};
	h.magic = kSeatTrailerMagic;
	h.head_size = sizeof h;
	h.players = o.players;
	h.present = o.present;
	std::memcpy(h.unlinked, o.unlinked, sizeof o.unlinked);
	std::memcpy(h.off_wire, o.off_wire, sizeof o.off_wire);
	h.hub = o.hub;
	h.whole = o.whole;
	for (int i = 0; i < SGB_MAX_LINK_PLAYERS; ++i) h.t[i] = -1;
	std::memcpy(h.t, o.t, sizeof o.t);
	std::memcpy(h.clock_frac, o.clock_frac, sizeof o.clock_frac);
	h.slave_accum = o.slave_accum;
	h.cable_size = o.cable_size;
	h.ir_size = o.ir_size;
	h.img_w = o.img_w;
	h.img_h = o.img_h;
	std::memcpy(h.title, o.title, sizeof h.title);
	h.global_sum = o.global_sum;
	return h;
}

struct SeatFile
{
	std::vector<uint8_t> data;
	size_t               blob = 0;      // bytes of the Game Boy state
	SeatTrailerHead      head = {};
	size_t               head_bytes = 0;   // the trailer head as stored (LNK1 is shorter)
	bool                 trailer = false;
};

std::vector<uint8_t> g_seat_held[SGB_MAX_LINK_PLAYERS - 1];

int64_t CoreClock(SGB::Emulator *core)
{
	return core->DebugImpl()->cpu.State().t_cycles;
}

std::vector<uint8_t> SeatTrailer(bool whole)
{
	SeatTrailerHead h = {};
	h.magic     = kSeatTrailerMagic;
	h.head_size = sizeof h;
	h.players   = (uint32_t)g_split_players;
	for (int k = 0; k < SGB_MAX_LINK_PLAYERS - 1; ++k)
	{
		if (g_split_cores[k]) h.present |= 1u << k;
		h.unlinked[k] = g_split_unlinked[k];
		h.off_wire[k] = g_split_off_wire[k];
	}
	h.hub   = g_split_hub;
	h.whole = whole;
	SGB::Emulator *cs[SGB_MAX_LINK_PLAYERS];
	const int n = SplitCollect(cs);
	for (int i = 0; i < SGB_MAX_LINK_PLAYERS; ++i)
		h.t[i] = (i < n && cs[i] && !SplitPosExternal(i)) ? CoreClock(cs[i]) : -1;
	std::memcpy(h.clock_frac, g_seat_clock_frac, sizeof h.clock_frac);
	h.slave_accum = g_seat_slave_accum;
	if (whole)
	{
		h.cable_size = SGB::SerialSplitActive() ? (uint32_t)SGB::SerialSplitCableBytes() : 0;
		h.ir_size    = SGB::IrPaired() ? (uint32_t)SGB::IrStateBytes() : 0;
	}

	std::vector<uint8_t> out(sizeof h + h.cable_size + h.ir_size);
	std::memcpy(out.data(), &h, sizeof h);
	if (h.cable_size) SGB::SerialSplitCableSave(out.data() + sizeof h);
	if (h.ir_size)    SGB::IrStateSave(out.data() + sizeof h + h.cable_size);
	return out;
}

// Player 1's screen as its window shows it: the SGB pane in BIOS mode.
void MasterPane(uint16_t *dest)
{
	if (Settings.SGB_BIOSModeActive && GFX.Screen)
	{
		for (int y = 0; y < SGB_GB_SCREEN_H; ++y)
			std::memcpy(dest + y * SGB_GB_SCREEN_W, GFX.Screen + (39 + y) * GFX.RealPPL + 48,
			            SGB_GB_SCREEN_W * sizeof *dest);
		return;
	}
	SGB::Instance().BlitScreenGB(dest, SGB_GB_SCREEN_W);
}

// Every player's screen tiled in player order, centred on a canvas of the
// preview's 8:7 shape.
std::vector<uint16_t> LinkPreview(uint32_t &w, uint32_t &h)
{
	SGB::Emulator *cs[SGB_MAX_LINK_PLAYERS];
	const int n = SplitCollect(cs);
	const int cols = n <= 1 ? 1 : n <= 4 ? 2 : 4, rows = (n + cols - 1) / cols;
	const int tw = cols * SGB_GB_SCREEN_W, th = rows * SGB_GB_SCREEN_H;
	w = (uint32_t)std::max(tw, (th * 8 + 6) / 7);
	h = (uint32_t)std::max(th, (int)w * 7 / 8);
	std::vector<uint16_t> img((size_t)w * h, 0);
	static uint16_t pane[SGB_GB_SCREEN_W * SGB_GB_SCREEN_H];
	for (int i = 0; i < n; ++i)
	{
		if (i == 0) MasterPane(pane);
		else if (!S9xSGBSplitCopySeatFrame(i + 1, pane))
		{
			// No picture of its own: a machine's seat is black, a following one shows the master's.
			if (SplitPosExternal(i) || !cs[i]) std::memset(pane, 0, sizeof pane);
			else                               MasterPane(pane);
		}
		const int x0 = ((int)w - tw) / 2 + (i % cols) * SGB_GB_SCREEN_W;
		const int y0 = ((int)h - th) / 2 + (i / cols) * SGB_GB_SCREEN_H;
		for (int y = 0; y < SGB_GB_SCREEN_H; ++y)
			std::memcpy(&img[(size_t)(y0 + y) * w + x0], pane + y * SGB_GB_SCREEN_W,
			            SGB_GB_SCREEN_W * sizeof(uint16_t));
	}
	return img;
}

bool SeatWriteState(SGB::Emulator *core, const std::string &path, std::vector<uint8_t> trailer,
                    const std::vector<uint16_t> *preview = nullptr, uint32_t pw = 0, uint32_t ph = 0)
{
	SeatTrailerHead h;
	std::memcpy(&h, trailer.data(), sizeof h);
	const SGB::CartHeader &cart = core->DebugImpl()->cart.header;
	std::memcpy(h.title, cart.title, sizeof h.title);
	h.global_sum = cart.global_sum;
	if (preview)
	{
		h.img_w = pw;
		h.img_h = ph;
		const uint8_t *px = reinterpret_cast<const uint8_t *>(preview->data());
		trailer.insert(trailer.end(), px, px + preview->size() * sizeof(uint16_t));
	}
	std::memcpy(trailer.data(), &h, sizeof h);

	std::vector<uint8_t> blob(core->StateSize());
	core->StateSave(blob.data());
	FILE *f = fopen(path.c_str(), "wb");
	if (!f) return false;
	const bool ok = fwrite(blob.data(), 1, blob.size(), f) == blob.size() &&
	                fwrite(trailer.data(), 1, trailer.size(), f) == trailer.size();
	return fclose(f) == 0 && ok;
}

// A seat file: its Game Boy state, and the trailer when there is one.
bool SeatReadState(const std::string &path, SeatFile &out)
{
	FILE *f = fopen(path.c_str(), "rb");
	if (!f) return false;
	fseek(f, 0, SEEK_END);
	const long sz = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (sz <= 12 || sz > 8 * 1024 * 1024) { fclose(f); return false; }
	out.data.resize((size_t)sz);
	const bool got = fread(out.data.data(), 1, out.data.size(), f) == out.data.size();
	fclose(f);
	if (!got) return false;

	uint32_t plen = 0;
	std::memcpy(&plen, out.data.data() + 8, 4);
	if ((size_t)plen > out.data.size() - 12) return false;
	out.blob = 12 + (size_t)plen;
	const size_t rest = out.data.size() - out.blob;
	uint32_t magic = 0, head_size = 0;
	if (rest >= 8)
	{
		std::memcpy(&magic, out.data.data() + out.blob, 4);
		std::memcpy(&head_size, out.data.data() + out.blob + 4, 4);
	}
	if (magic == kSeatTrailerMagic && head_size == sizeof(SeatTrailerHead) && rest >= head_size)
		std::memcpy(&out.head, out.data.data() + out.blob, sizeof out.head);
	else if (magic == kSeatTrailerMagicV1 && head_size == sizeof(SeatTrailerHeadV1) && rest >= head_size)
	{
		SeatTrailerHeadV1 old;
		std::memcpy(&old, out.data.data() + out.blob, sizeof old);
		out.head = SeatTrailerFromV1(old);
	}
	else
		return true;   // no trailer: the Game Boy state alone
	out.head_bytes = head_size;
	out.trailer = out.head.img_w <= 2048 && out.head.img_h <= 2048 &&
	              rest == head_size + (size_t)out.head.cable_size + out.head.ir_size +
	                      (size_t)out.head.img_w * out.head.img_h * 2;
	return true;
}

// A file whose trailer names another cart is not this player's.
bool SeatFileFits(const SeatFile &f, SGB::Emulator *core)
{
	if (!f.trailer) return true;
	const SGB::CartHeader &cart = core->DebugImpl()->cart.header;
	return f.head.global_sum == cart.global_sum &&
	       std::memcmp(f.head.title, cart.title, sizeof f.head.title) == 0;
}

// After any seat jumps: its old frames and a head start still owed mean nothing now.
void SeatAfterLoad(int k)
{
	g_split_snap_valid[k + 1] = false;
	g_split_snap_head[k + 1]  = 0;
	g_split_snap_count[k + 1] = 0;
	g_seat_head_start_due[k]  = false;
	g_seat_hold[k]            = 0;
	g_seat_settling[k + 1]    = false;
	g_seat_mlt_pkts[k] = g_split_cores[k] ? g_split_cores[k]->DebugImpl()->icd2.packets_received : 0;
}

} // anonymous

static std::string SeatStatePath(const char *state_file, int player)
{
	return std::string(state_file ? state_file : "") + "_p" + std::to_string(player);
}

void S9xSGBSplitSeatStatePath(const char *state_file, int player, char *out, size_t cap)
{
	if (out && cap) snprintf(out, cap, "%s", SeatStatePath(state_file, player).c_str());
}

unsigned S9xSGBSplitSaveSeatStates(const char *state_file)
{
	if (g_split_players < 2 || !state_file || !*state_file) return 0;
	const std::vector<uint8_t> trailer = SeatTrailer(true);
	uint32_t pw = 0, ph = 0;
	const std::vector<uint16_t> preview = LinkPreview(pw, ph);
	unsigned done = 0;
	for (int k = 0; k < SGB_MAX_LINK_PLAYERS - 1; ++k)
	{
		const std::string path = SeatStatePath(state_file, k + 2);
		SGB::Emulator *core = k < g_split_players - 1 ? g_split_cores[k].get() : nullptr;
		if (!core)
		{
			// The slot is this session now: a player who is not in it has no state there.
			std::remove(path.c_str());
			continue;
		}
		// The whole table's picture rides in the first seat's file.
		if (SeatWriteState(core, path, trailer, done ? nullptr : &preview, pw, ph)) done |= 1u << (k + 2);
	}
	return done;
}

void S9xSGBSplitHoldSeats(bool hold)
{
	for (int k = 0; k < SGB_MAX_LINK_PLAYERS - 1; ++k)
	{
		g_seat_held[k].clear();
		SGB::Emulator *core = k < g_split_players - 1 ? g_split_cores[k].get() : nullptr;
		if (!hold || !core) continue;
		g_seat_held[k].resize(core->StateSize());
		core->StateSave(g_seat_held[k].data());
	}
}

unsigned S9xSGBSplitLoadSeatStates(const char *state_file, unsigned *missing)
{
	unsigned done = 0, miss = 0;
	if (missing) *missing = 0;
	if (g_split_players < 2 || !state_file || !*state_file)
	{
		for (auto &held : g_seat_held) held.clear();
		return 0;
	}

	SGB::Emulator *cs[SGB_MAX_LINK_PLAYERS];
	const int n = SplitCollect(cs);
	SeatTrailerHead first = {};
	bool exact = true, have_first = false;
	std::vector<uint8_t> extra;   // the cable and infrared of the first whole trailer
	for (int k = 0; k < g_split_players - 1 && k < SGB_MAX_LINK_PLAYERS - 1; ++k)
	{
		SGB::Emulator *core = g_split_cores[k].get();
		if (!core)
		{
			if (SeatExternal(k)) exact = false;   // a machine's own Super Game Boy carries on
			continue;
		}
		SeatFile f;
		const bool loaded = SeatReadState(SeatStatePath(state_file, k + 2), f) &&
		                    SeatFileFits(f, core) && core->StateLoad(f.data.data(), f.blob);
		if (!loaded)
		{
			// Played on: the master's own load may have power-cycled it (BIOS mode).
			if (!g_seat_held[k].empty()) core->StateLoad(g_seat_held[k].data(), g_seat_held[k].size());
			miss |= 1u << (k + 2);
			exact = false;
			SeatAfterLoad(k);
			continue;
		}
		done |= 1u << (k + 2);
		SeatAfterLoad(k);
		if (!f.trailer || !f.head.whole) { exact = false; continue; }
		if (!have_first)
		{
			first = f.head;
			extra.assign(f.data.begin() + f.blob + f.head_bytes, f.data.end());
			have_first = true;
		}
	}
	for (auto &held : g_seat_held) held.clear();

	// Exact only if every console here is the one that trailer saw, at the same moment.
	if (exact && have_first && first.players == (uint32_t)g_split_players)
	{
		for (int i = 0; i < n && exact; ++i)
		{
			if (i >= 1 && ((first.present >> (i - 1)) & 1) != (cs[i] != nullptr)) exact = false;
			else if (cs[i] && first.t[i] != CoreClock(cs[i]))                   exact = false;
		}
	}
	else
		exact = false;

	if (exact)
	{
		for (int k = 0; k < SGB_MAX_LINK_PLAYERS - 1; ++k)
		{
			g_split_unlinked[k] = first.unlinked[k] != 0;
			g_split_off_wire[k] = first.off_wire[k] != 0;
		}
		g_split_hub = first.hub != 0;
		SplitAttachLink(true);
		const bool cable_on = SGB::SerialSplitActive();
		if ((first.cable_size != 0) != cable_on || (first.ir_size != 0) != SGB::IrPaired() ||
		    (cable_on && !SGB::SerialSplitCableLoad(extra.data(), first.cable_size)) ||
		    (first.ir_size && !SGB::IrStateLoad(extra.data() + first.cable_size, first.ir_size)))
			SplitAttachLink(true);   // as at session start rather than half-restored
		std::memcpy(g_seat_clock_frac, first.clock_frac, sizeof g_seat_clock_frac);
		g_seat_slave_accum = first.slave_accum;
	}
	else
		SplitAttachIr();   // the cable plays on; the light histories start over
	SplitDropSnaps();
	SplitFollowDone();
	SplitSeatMltRearm();
	if (missing) *missing = miss;
	return done;
}

bool S9xSGBSplitSaveSeatState(int player, const char *path)
{
	const int k = player - 2;
	if (k < 0 || k >= g_split_players - 1 || k >= SGB_MAX_LINK_PLAYERS - 1 || !path) return false;
	SGB::Emulator *core = g_split_cores[k].get();
	return core && SeatWriteState(core, path, SeatTrailer(false));
}

bool S9xSGBSplitLoadSeatState(int player, const char *path)
{
	const int k = player - 2;
	if (k < 0 || k >= g_split_players - 1 || k >= SGB_MAX_LINK_PLAYERS - 1 || !path) return false;
	SGB::Emulator *core = g_split_cores[k].get();
	SeatFile f;
	if (!core || !SeatReadState(path, f) || !SeatFileFits(f, core) ||
	    !core->StateLoad(f.data.data(), f.blob))
		return false;
	SeatAfterLoad(k);
	SplitAttachIr();
	return true;
}

bool S9xSGBSplitStatePreview(const char *state_file, uint16_t **image, int *w, int *h)
{
	if (!state_file || !image || !w || !h) return false;
	for (int p = 2; p <= SGB_MAX_LINK_PLAYERS; ++p)
	{
		SeatFile f;
		if (!SeatReadState(SeatStatePath(state_file, p), f) || !f.trailer || !f.head.img_w || !f.head.img_h)
			continue;
		const size_t bytes = (size_t)f.head.img_w * f.head.img_h * sizeof(uint16_t);
		uint16_t *px = static_cast<uint16_t *>(std::malloc(bytes));
		if (!px) return false;
		std::memcpy(px, f.data.data() + f.blob + f.head_bytes + f.head.cable_size + f.head.ir_size, bytes);
		*image = px;
		*w = (int)f.head.img_w;
		*h = (int)f.head.img_h;
		return true;
	}
	return false;
}

// One player's Game Boy power-cycled: unplugged from the cable, rebooted and
// plugged back in, the rest of the table playing on.
bool S9xSGBSplitResetSeat(int player)
{
	const int k = player - 2;
	if (k < 0 || k >= g_split_players - 1 || k >= SGB_MAX_LINK_PLAYERS - 1) return false;
	SGB::Emulator *core = g_split_cores[k].get();
	if (!core) return false;
	g_split_off_wire[k] = true;
	SplitAttachLink(false);
	core->ColdReset();
	SeatAfterLoad(k);
	g_split_off_wire[k] = g_split_unlinked[k];   // an unlinked seat stays off
	SplitAttachLink(false);
	return true;
}

// Only a seat running the master's own cart on a core of ours: another game's
// RAM and ROM are not where the master's codes point.
bool S9xSGBSplitSeatCanCheat(int player)
{
	const int k = player - 2;
	return k >= 0 && k < g_split_players - 1 && k < SGB_MAX_LINK_PLAYERS - 1 &&
	       g_split_cores[k] && g_seat_rom[k].empty();
}

bool S9xSGBSplitSeatCheats(int player)
{
	return S9xSGBSplitSeatCanCheat(player) && g_seat_cheats[player - 2];
}

// Every replaced byte back, as disabling the master's cheats does.
static void SeatCheatsRestore(int k)
{
	if (SGB::Emulator *core = g_split_cores[k].get())
		for (const auto &held : g_seat_cheat_saved[k])
			core->CheatWrite(held.first, held.second);
	g_seat_cheat_saved[k].clear();
}

bool S9xSGBSplitSetSeatCheats(int player, bool on)
{
	if (!S9xSGBSplitSeatCanCheat(player)) return false;
	const int k = player - 2;
	if (!on) SeatCheatsRestore(k);
	g_seat_cheats[k] = on;
	return true;
}

// The master's rules (S9xUpdateCheatInMemory): a byte the game changed is saved
// and overwritten again; a conditional code holds only while the game's byte
// matches its compare value. A code no longer in the list gets its byte back.
void S9xSGBSplitApplySeatCheats(const SgbSeatCheat *cheats, size_t count)
{
	for (int k = 0; k < g_split_players - 1 && k < SGB_MAX_LINK_PLAYERS - 1; ++k)
	{
		if (!g_seat_cheats[k] || !S9xSGBSplitSeatCanCheat(k + 2)) continue;
		SGB::Emulator *core = g_split_cores[k].get();
		std::map<uint32_t, uint8_t> &saved = g_seat_cheat_saved[k];
		for (auto it = saved.begin(); it != saved.end(); )
		{
			bool listed = false;
			for (size_t i = 0; i < count && !listed; ++i) listed = cheats[i].address == it->first;
			if (listed) { ++it; continue; }
			core->CheatWrite(it->first, it->second);
			it = saved.erase(it);
		}
		for (size_t i = 0; i < count; ++i)
		{
			const SgbSeatCheat &c = cheats[i];
			const uint8_t now = core->CheatRead(c.address);
			if (now == c.byte) continue;
			if (c.conditional && now != c.cond_byte)
			{
				saved.erase(c.address);   // the condition no longer holds: the game's byte stands
				continue;
			}
			saved[c.address] = now;
			core->CheatWrite(c.address, c.byte);
		}
	}
}

void S9xSGBSplitPlayersText(unsigned mask, char *out, size_t cap)
{
	if (!out || !cap) return;
	int list[SGB_MAX_LINK_PLAYERS + 1], n = 0;
	for (int p = 1; p <= SGB_MAX_LINK_PLAYERS; ++p)
		if (mask & (1u << p)) list[n++] = p;
	std::string s = n == 1 ? "player " : "players ";
	bool run = n > 2;
	for (int i = 1; i < n; ++i) run = run && list[i] == list[i - 1] + 1;
	if (run) s += std::to_string(list[0]) + "-" + std::to_string(list[n - 1]);
	else
		for (int i = 0; i < n; ++i)
			s += (i == 0 ? "" : i == n - 1 ? " and " : ", ") + std::to_string(list[i]);
	snprintf(out, cap, "%s", n ? s.c_str() : "");
}

// The BIOS power-on-resets the master partway through its own boot. That
// reboots one console out of fifteen: the seats carry on from wherever they
// were and come out of it ahead, which is the same head start the boot-ROM
// hold exists to remove. Power-cycle them together.
void S9xSGBSplitResetSeats(void)
{
	if (g_split_players < 2) return;
	for (int k = 0; k < g_split_players - 1 && k < SGB_MAX_LINK_PLAYERS - 1; ++k)
		if (g_split_cores[k]) g_split_cores[k]->ColdReset();
	SplitDropSnaps();
	g_seat_slave_accum = 0;
	const int lone = SplitLoneSeat();
	if (!g_split_external[lone < 0 ? 0 : lone]) SplitStaggerSeats();   // a machine seat was not reset
	SplitFollowMasterBoot();
	if (SGB::SerialTraceEnabled())
	{
		const SGB::Emulator::Impl *mi = SGB::Instance().DebugImpl();
		char msg[96];
		snprintf(msg, sizeof msg, "boot: seats reset, master t=%lld f=%u",
		         (long long)mi->cpu.State().t_cycles, mi->ppu.frame_no);
		SGB::SerialTraceMsg(msg);
	}
}

bool S9xSGBSoftReset(void)
{
	const bool ok = SGB::Instance().SoftReset();
	if (ok)
	{
		for (int k = 0; k < SGB_MAX_LINK_PLAYERS - 1; ++k)
			if (g_split_cores[k]) g_split_cores[k]->SoftReset();
		SplitDropSnaps();
		g_seat_slave_accum = 0;
		SplitStaggerSeats();
		SplitFollowMasterBoot();
	}
	return ok;
}
bool S9xSGBIsActive(void)           { return SGB::Instance().HasROM(); }
bool S9xSGBHasBattery(void)         { return SGB::Instance().HasBattery(); }
bool S9xSGBSaveBatteryToPath(const char *path) { return SGB::Instance().SaveBatteryToPath(path); }
bool S9xSGBLoadBatteryFromPath(const char *path) { return SGB::Instance().LoadBatteryFromPath(path); }
bool S9xSGBTakeSramDirty(void)      { return SGB::Instance().TakeSramDirty(); }

bool S9xSGBCartHasClock(void)
{
	SGB::Emulator &prim = SGB::Instance();
	return prim.HasROM() && SGB::CartHasClock(prim.DebugImpl()->cart);
}
bool S9xSGBCartHasTilt(void)
{
	SGB::Emulator &prim = SGB::Instance();
	return prim.HasROM() && prim.DebugImpl()->cart.mbc.type == SGB::MbcType::MBC7;
}

bool S9xSGBCartHasSpeaker(void)
{
	SGB::Emulator &prim = SGB::Instance();
	if (!prim.HasROM()) return false;
	const SGB::MbcType type = prim.DebugImpl()->cart.mbc.type;
	return type == SGB::MbcType::HuC3 || type == SGB::MbcType::TAMA5;
}
unsigned char *S9xSGBGetSRAM(void)  { return SGB::Instance().GetSRAMData(); }
size_t S9xSGBGetSRAMSize(void)      { return SGB::Instance().GetSRAMSize(); }
void S9xSGBRunFrame(void)           { SGB::Instance().RunFrame(); }
void S9xSGBRunCycles(int tcycles)   { SGB::Instance().RunCycles(static_cast<int32_t>(tcycles)); }

// ---- Link cable session (see gb_serial.h) ----------------------------------
int S9xSGBLinkAutoStart(char *err, size_t err_cap, int players, bool force_adapter,
                        bool client_only)
{
	uint16_t port = Settings.GBLinkPort;
	if (port == 0) port = 8765;
	return static_cast<int>(SGB::SerialLinkAutoStart(port, players, force_adapter,
	                                                 err, err_cap, client_only));
}

// Games whose multiplayer runs only through the DMG-07 (the adapter
// shipped bundled with F-1 Race): a bare 2-player cable never links
// them. Exact GB header titles, verified against real ROMs.
bool S9xSGBCartNeedsDmg07(void)
{
	static const char *const kDmg07Only[] = {
		"F1RACE",             // F-1 Race (World)
		"F-1 HEROGB",         // Nakajima Satoru F-1 Hero GB - MULTI GAME bounces
		                      // straight back to the menu without the adapter
		" - TRUMP BOY2 - ",   // Trump Boy II (Japan) - 4-port screen, no cable mode
		"W CIRCUIT SERIES",   // World Circuit Series (USA) - slave-only serial code
	};
	SGB::Emulator &prim = SGB::Instance();
	if (!prim.HasROM()) return false;
	const char *title = prim.DebugImpl()->cart.header.title;
	for (const char *t : kDmg07Only)
		if (std::strcmp(title, t) == 0) return true;
	return false;
}

// Faceball 2000: the published ROM still carries the 16-player code
// written for its never-released ring cable, wired for 5..15 seats.
// Header title, space-padded like the cart stores it.
bool S9xSGBCartIsFaceball(void)
{
	SGB::Emulator &prim = SGB::Instance();
	if (!prim.HasROM()) return false;
	return std::strcmp(prim.DebugImpl()->cart.header.title,
	                   "FACEBALL 2000   ") == 0;
}

int S9xSGBCartMaxPlayers(void)
{
	// Header titles; the take-turns games are 2-player links the host repeats.
	static const struct { const char *title; int players; } kBigTables[] = {
		{ "FACEBALL 2000   ", 15 },   // ring cable, the enumeration nibble's ceiling
		{ "POCKET JOCKEY",    18 },   // Shin Keiba Kizoku Pocket Jockey: 18 gates
		{ "SS SPINNER",       10 },   // Chousoku Spinner: 10 bibs, over infrared
	};
	static_assert(SGB_MAX_LINK_PLAYERS >= 18, "the seat arrays hold the largest table");
	SGB::Emulator &prim = SGB::Instance();
	if (!prim.HasROM()) return 4;
	const char *title = prim.DebugImpl()->cart.header.title;
	for (const auto &t : kBigTables)
		if (std::strcmp(title, t.title) == 0) return t.players;
	return 4;
}

bool S9xSGBCartHasGbKiss(void)
{
	SGB::Emulator &prim = SGB::Instance();
	return prim.HasROM() && SGB::CartHasIrPort(prim.DebugImpl()->cart);
}

bool S9xSGBCartHasKissMenu(void)
{
	SGB::Emulator &prim = SGB::Instance();
	return prim.HasROM() && SGB::CartHasKissMenu(prim.DebugImpl()->cart);
}

bool S9xSGBCartIsNectaris(void)
{
	SGB::Emulator &prim = SGB::Instance();
	return prim.HasROM() && SGB::KissLinkIsNectaris(prim.DebugImpl()->mem);
}

bool S9xSGBKissLinkStart(int kind, const uint8_t *data, size_t size, const char **error)
{
	SGB::Emulator &prim = SGB::Instance();
	if (!prim.HasROM()) { if (error) *error = "no game is running"; return false; }
	SGB::Memory &mem = prim.DebugImpl()->mem;
	switch (kind)
	{
	case S9X_KISSLINK_SEND_FILE:
		return SGB::KissLinkStart(mem, SGB::KissJob::SendFile, data, size, error);
	case S9X_KISSLINK_SEND_MAP:
	{
		// Hudson's PC maps convert on the way, as UnitEdit did; a record goes as is.
		uint8_t rec[SGB::kNectarisMapBytes];
		if (!SGB::KissLinkIsMapRecord(data, size))
		{
			if (!SGB::KissLinkNmdToMap(mem, data, size, rec, error)) return false;
			data = rec;
			size = sizeof rec;
		}
		return SGB::KissLinkStart(mem, SGB::KissJob::SendMap, data, size, error);
	}
	case S9X_KISSLINK_RECEIVE_MAP:
		return SGB::KissLinkStart(mem, SGB::KissJob::ReceiveMap, nullptr, 0, error);
	default:
		if (error) *error = "nothing to do";
		return false;
	}
}

void S9xSGBKissLinkCancel(void) { SGB::KissLinkCancel(); }

static void TvShow(const char *text)
{
	static char buf[80];
	snprintf(buf, sizeof buf, "TV: %s", text);
	S9xMessage(S9X_INFO, S9X_NO_INFO, buf);
}

int         S9xSGBTvRemoteVendorCount(void)          { return SGB::TvRemoteVendors(); }
const char *S9xSGBTvRemoteVendorName(int vendor)     { return SGB::TvRemoteVendorName(vendor); }
bool        S9xSGBTvRemoteHasKey(int vendor, int key) { return SGB::TvRemoteHasKey(vendor, key); }
const char *S9xSGBTvRemoteKeyName(int key)           { return SGB::TvRemoteKeyName(key); }
int         S9xSGBGetTvRemote(void)                  { return SGB::TvRemoteVendor(); }
int         S9xSGBTvRemoteInUse(void)                { return SGB::TvRemoteVendorInUse(); }

void S9xSGBSetTvRemote(int vendor)
{
	SGB::TvSetNotify(TvShow);
	SGB::TvRemoteFace(&SGB::Instance().DebugImpl()->mem, vendor);
}

void S9xSGBTvRemoteKey(int key, bool down) { SGB::TvRemoteKey(key, down); }

bool S9xSGBTvReceived(unsigned *serial, const char **text) { return SGB::TvReceived(serial, text); }

static void IrPetShow(const char *text)
{
	static char buf[96];
	snprintf(buf, sizeof buf, "%s", text);
	S9xMessage(S9X_INFO, S9X_NO_INFO, buf);
}

const char *S9xSGBIrPetName(int pet)           { return SGB::IrPetName(pet); }
int         S9xSGBGetIrPet(void)               { return SGB::IrPetDevice(); }
int         S9xSGBIrPetInUse(void)             { return SGB::IrPetInUse(); }
void        S9xSGBIrPetSetWatts(int watts)     { SGB::IrPetSetWatts(watts); }
void        S9xSGBIrPetSetPoints(int points)   { SGB::IrPetSetPoints(points); }
void        S9xSGBIrPetSetSteps(int steps)     { SGB::IrPetSetSteps(steps); }
const char *S9xSGBIrPetWattItem(int watts)     { return SGB::IrPetWattItem(watts); }
bool        S9xSGBIrPetSend(const char **why)  { return SGB::IrPetSend(why); }

void S9xSGBSetIrPet(int pet)
{
	SGB::IrPetSetNotify(IrPetShow);
	SGB::IrPetFace(&SGB::Instance().DebugImpl()->mem, pet);
}

int S9xSGBKissLinkStatus(int *kind, int *percent, unsigned *serial, const char **error)
{
	const SGB::KissProgress p = SGB::KissLinkProgress();
	if (kind)    *kind    = static_cast<int>(p.job);
	if (percent) *percent = p.percent;
	if (serial)  *serial  = p.serial;
	if (error)   *error   = p.error;
	return static_cast<int>(p.status);
}

bool S9xSGBKissLinkReceivedMap(uint8_t *out)
{
	return SGB::KissLinkReceivedMap(out);
}

// The SGB1 has no link port to plug it into; the SGB2 does.
bool S9xSGBBarcodeBoyHasPort(void)
{
	return !(Settings.SGB_BIOSModeActive && Settings.GameBoyRunMode == 1);
}

// One scanner on the port at a time: plugging one in unplugs the other.
void S9xSGBBarcodeBoyConnect(bool on)
{
	if (on) { SGB::BardigunConnect(false); SGB::MobileConnect(false); SGB::PrinterConnect(false); }
	SGB::BarcodeBoyConnect(on);
}

bool S9xSGBBarcodeBoyConnected(void)        { return SGB::BarcodeBoyConnected(); }

bool S9xSGBBarcodeBoyScan(const char *code)
{
	if (!SGB::BarcodeBoyScan(code)) return false;
	SGB::BardigunConnect(false);
	return true;
}

bool S9xSGBBarcodeBoyPending(void)          { return SGB::BarcodeBoyPending(); }
const char *S9xSGBBarcodeBoyLastCode(void)  { return SGB::BarcodeBoyLastCode(); }
unsigned S9xSGBBarcodeBoyReadCount(void)    { return SGB::BarcodeBoyReadCount(); }

const char *S9xSGBBarcodeBoyGame(void)
{
	SGB::Emulator &prim = SGB::Instance();
	if (!prim.HasROM()) return nullptr;
	return SGB::BarcodeBoyGame(prim.DebugImpl()->cart.header.title);
}

void S9xSGBBardigunConnect(bool on)
{
	if (on) { SGB::BarcodeBoyConnect(false); SGB::MobileConnect(false); SGB::PrinterConnect(false); }
	SGB::BardigunConnect(on);
}

bool S9xSGBBardigunConnected(void)        { return SGB::BardigunConnected(); }

bool S9xSGBBardigunScan(const char *code)
{
	if (!SGB::BardigunScan(code)) return false;
	SGB::BarcodeBoyConnect(false);
	return true;
}

bool S9xSGBBardigunPending(void)          { return SGB::BardigunPending(); }
const char *S9xSGBBardigunLastCode(void)  { return SGB::BardigunLastCode(); }
unsigned S9xSGBBardigunReadCount(void)    { return SGB::BardigunReadCount(); }

const char *S9xSGBBardigunGame(void)
{
	SGB::Emulator &prim = SGB::Instance();
	if (!prim.HasROM()) return nullptr;
	return SGB::BardigunGame(prim.DebugImpl()->cart.header.title);
}

// Plugging the adapter in unplugs a card scanner, and the other way round.
void S9xSGBMobileConnect(bool on)
{
	if (on) { SGB::BarcodeBoyConnect(false); SGB::BardigunConnect(false); SGB::PrinterConnect(false); }
	SGB::MobileConnect(on);
}

bool S9xSGBMobileConnected(void) { return SGB::MobileConnected(); }

void S9xSGBMobileSetPaths(const char *config, const char *root) { SGB::MobileSetPaths(config, root); }

// The printer takes the port from whatever else is plugged into it.
void S9xSGBPrinterConnect(bool on)
{
	if (on) { SGB::BarcodeBoyConnect(false); SGB::BardigunConnect(false); SGB::MobileConnect(false); }
	SGB::PrinterConnect(on);
}

bool     S9xSGBPrinterConnected(void)     { return SGB::PrinterConnected(); }
unsigned S9xSGBPrinterPaperRevision(void) { return SGB::PrinterPaperRevision(); }
int      S9xSGBPrinterPaperRows(void)     { return SGB::PrinterPaperRows(); }
unsigned S9xSGBPrinterPaperTrimmed(void)  { return SGB::PrinterPaperTrimmed(); }
void     S9xSGBPrinterPaperCopy(std::vector<uint8_t> &out) { SGB::PrinterPaperCopy(out); }
void     S9xSGBPrinterTearOff(void)       { SGB::PrinterTearOff(); }
bool     S9xSGBPrinterPrinting(void)      { return SGB::PrinterPrinting(); }
int      S9xSGBPrinterProgress(void)      { return SGB::PrinterProgress(); }
void     S9xSGBPrinterHurry(void)         { SGB::PrinterHurry(); }
bool     S9xSGBPrinterFeed(void)          { return SGB::PrinterFeed(); }
bool     S9xSGBPrinterSelfTest(void)      { return SGB::PrinterSelfTest(); }
void     S9xSGBPrinterSetPower(bool on)   { SGB::PrinterSetPower(on); }
bool     S9xSGBPrinterPower(void)         { return SGB::PrinterPower(); }
void     S9xSGBPrinterSetInstant(bool on) { SGB::PrinterSetInstant(on); }
void     S9xSGBPrinterSetFault(int fault) { SGB::PrinterSetFault(fault); }
int      S9xSGBPrinterGetFault(void)      { return SGB::PrinterGetFault(); }
unsigned S9xSGBPrinterCuts(void)          { return SGB::PrinterCuts(); }

int S9xSGBLinkGetRole(void)         { return static_cast<int>(SGB::SerialLinkGetRole()); }
int S9xSGBLinkPlayerCount(void)     { return SGB::SerialLinkPlayerCount(); }
void S9xSGBLinkDisconnect(void)     { SGB::SerialLinkDisconnect(); }
void S9xSGBLinkPump(void)           { SGB::SerialLinkPump(); }
bool S9xSGBLinkShouldHoldFrame(void){ return SGB::SerialLinkShouldHoldFrame(); }
bool S9xSGBLinkIsEnabled(void)      { return SGB::SerialLinkIsEnabled(); }
bool S9xSGBLinkIsConnected(void)    { return SGB::SerialLinkIsConnected(); }

void S9xSGBLinkGetStatusText(char *buf, size_t cap)
{
	SGB::SerialLinkStatusText(buf, cap);
}

bool S9xSGBLinkTakeStatusChange(char *buf, size_t cap)
{
	return SGB::SerialLinkTakeStatusChange(buf, cap);
}

// ---- Split screen ----------------------------------------------------------
// Seat 0 is the global Instance(); the extra players are private cores
// owned here, stepped in lockstep and linked through gb_serial's local
// seats. Everything below reaches core internals via DebugImpl(), which
// this file defines anyway. The core array itself lives further up so
// the reset facades can fan out to it.

// Seat k's Game Boy, built and booted the way the master's console was, in
// its place. False, the place left empty, when it cannot be.
static bool SplitMakeSeat(int k)
{
	SGB::Emulator &prim = SGB::Instance();
	if (!prim.HasROM()) return false;
	const uint8_t *rom  = prim.GetROMData();
	const size_t   size = prim.GetROMSize();
	if (!rom || !size) return false;

	// A seat is the same console the master is, so it boots like one: the
	// master's staged boot ROM, staged again here because LoadROM's
	// ColdReset is what maps it. The console override rides along - the
	// boot ROM was picked DMG or CGB for the master, and a seat left on
	// "auto" would derive the other one from the cart header. Under the
	// SGB BIOS the master's boot is slaved to the SNES and the seats are
	// held through it (SplitRunSeatsSlaved), so that mode keeps its
	// boot-ROM-less seats.
	const SGB::Emulator::Impl *pimpl = prim.DebugImpl();
	const uint8_t *seat_boot      = nullptr;
	size_t         seat_boot_size = 0;
	if (!Settings.SGB_BIOSModeActive && pimpl->boot_rom_loaded &&
	    pimpl->boot_rom_staging_size)
	{
		seat_boot      = pimpl->boot_rom_staging;
		seat_boot_size = pimpl->boot_rom_staging_size;
	}

	// A seat on a Game Boy Model of its own boots on that console's own boot
	// ROM, in BIOS mode too: it is a separate console switched on beside the
	// Super Game Boy, and it is not held through the master's boot (see
	// SplitRunSeatsSlaved) - a logo scroll of its own is the point.
	SeatModelInit();
	const bool own     = SeatOwnModel(k);
	const bool own_cgb = own && g_split_seat_model[k] == S9X_GBBOOT_GBC;
	std::vector<uint8> own_boot;
	if (own) S9xGetGBBootROM(own_cgb, own_boot);

	{
		std::unique_ptr<SGB::Emulator> core(new SGB::Emulator());
		if (own)
		{
			// Its own console, so none of the master's: a plain Game Boy or
			// Color, BIOS-less, however the master is running.
			core->SetRunMode(SGB::RunMode::DMG);
			core->SetCgbOverride(own_cgb ? 1 : 0);
			core->SetForceModel(0);
			core->DebugImpl()->host_bios_mode = 0;
		}
		else
		{
			core->SetRunMode(prim.GetRunMode());
			core->SetCgbOverride(pimpl->cgb_override);
			core->SetForceModel(pimpl->force_model);
		}
		const bool     other     = !g_seat_rom[k].empty();
		const uint8_t *seat_rom  = other ? g_seat_rom[k].data() : rom;
		const size_t   seat_size = other ? g_seat_rom[k].size() : size;
		const uint8_t *boot      = own ? (own_boot.empty() ? nullptr : own_boot.data()) : seat_boot;
		const size_t   boot_size = own ? own_boot.size() : seat_boot_size;
		// Path deliberately empty: the core must not seed itself from the
		// shared index-less .sav; each seat loads its own .savN.
		if (!core->Init() ||
		    (boot && !core->LoadBootROM(boot, boot_size)) ||
		    !core->LoadROM(seat_rom, seat_size, nullptr))
			return false;
		// The ROM handed out is the pristine one: a seat on the master's console
		// gets the same SGB cart patch the master's BIOS cart got.
		if (!own && !other && prim.SgbPatchName()[0])
			if (const SGB::GbCartPatch *cp = SGB::FindSgbCartPatch(rom, size))
			{
				std::vector<uint8_t> &sr = core->DebugImpl()->cart.rom;
				SGB::ApplyGbCartPatch(*cp, sr.data(), sr.size());
			}
		// It sits on the cable from its first instruction; the master's go in at the session's power-on.
		core->DebugImpl()->sgb_bios_cart = !own && pimpl->sgb_bios_cart;
		core->SetLinkCartPatches(true);
		// A seat decodes its own packets into its own palettes and acts on
		// nothing else in them (see OnSgbCommandInternal), and the ICD2
		// LCD feed stays with the primary: a seat feeding it shreds the
		// master's ring and the BIOS handshake cache with it.
		core->DebugImpl()->sgb_pkt.passive_commands = true;
		core->DebugImpl()->ppu.icd_feed = false;
		core->DebugImpl()->mem.sgb_feed = false;
		core->DebugImpl()->joypad.sgb_active = false;   // creation reset predates the flag
		// In BIOS mode the master's game is talking to a Super Game Boy,
		// so a seat's is too: it answers the detection probe itself and
		// colors its own window off the packets that follow. Reset
		// re-derives both - they are set here because the creation reset
		// ran before sgb_feed said this core was a seat.
		core->DebugImpl()->joypad.sgb_probe = Settings.SGB_BIOSModeActive && !own;
		// Only the primary is heard, so a seat's mixer output is dead
		// work — 12.5% of the profile at fifteen seats.
		core->DebugImpl()->apu.discard_output = true;
		g_split_cores[k] = std::move(core);
	}
	return true;
}

bool S9xSGBSplitStart(int players, const char *battery_base_path, unsigned places)
{
	S9xSGBSplitStop(battery_base_path);

	if (players < 2) return false;
	// Past the DMG-07's four: Faceball's ring and the take-turns games only.
	const int max_players = S9xSGBCartMaxPlayers();
	if (players > max_players) players = max_players;
	if (!SGB::Instance().HasROM()) return false;

	for (int k = 0; k < players - 1; ++k)
	{
		// A place nobody sits at: an empty port until a player joins there.
		if (places && !(places & (1u << (k + 2))))
		{
			g_split_cores[k].reset();
			g_split_external[k] = false;
			continue;
		}
		// An external seat's Game Boy lives in its own SNES machine; the
		// place stays empty until that machine hands its core over.
		if (SeatExternal(k)) { g_split_cores[k].reset(); continue; }
		if (!SplitMakeSeat(k))
		{
			for (int j = 0; j < SGB_MAX_LINK_PLAYERS - 1; ++j) g_split_cores[j].reset();
			return false;
		}
	}
	g_split_players = players;
	g_split_hub     = false;   // SplitAttachLink picks the cable
	SplitDropSnaps();
	// The master is wherever its game is: only a reset boots the table together (S9xSGBReset).
	SplitFollowDone();
	SplitSeatMltRearm();
	g_pane_delay = 0;   // a new session measures its own pane age
	g_echo_frames = 0;
	g_placer_said  = false;
	g_placer_clear = 0;
	g_maze_seen    = 0;
	g_arena_menu   = false;
	g_arena_enter  = false;
	g_seat_slave_accum = 0;
	std::memset(g_placer_in,    0, sizeof g_placer_in);
	std::memset(g_placer_dwell, 0, sizeof g_placer_dwell);

	SplitAttachLink(true);

	// A link session is Game Boys on a cable, and the SGB has no link
	// port: with no BIOS running, nobody answers detection and the games
	// offer their link modes (KI hides its own on an SGB). In BIOS mode
	// the SNES answers for the master whatever we do here, which is why
	// the seats answer for themselves — every window one kind of console.
	SGB::Instance().DebugImpl()->sgb_pkt.passive_commands = true;

	g_split_battery_base = battery_base_path ? battery_base_path : "";
	S9xSGBSplitLoadBatteries(battery_base_path);
	SplitStaggerSeats();
	return true;
}

void S9xSGBSplitStop(const char *battery_base_path)
{
	if (!g_split_players) return;
	S9xSGBSplitSaveBatteries(battery_base_path);
	g_split_battery_base.clear();
	SGB::Instance().DebugImpl()->sgb_pkt.passive_commands = false;
	SGB::SerialSplitDetach();
	SGB::IrUnpair();
	for (int k = 0; k < SGB_MAX_LINK_PLAYERS - 1; ++k)
	{
		g_split_cores[k].reset();
		g_split_external_core[k] = nullptr;   // the flag stays: it is the frontend's pick
		g_split_ghost[k] = false;
		g_split_unlinked[k] = g_split_off_wire[k] = false;
		g_seat_cheats[k] = false;
		g_seat_cheat_saved[k].clear();
	}
	SplitDropSnaps();
	g_split_players = 0;
	g_split_hub     = false;
	g_echo_frames   = 0;
	g_placer_said  = false;
	g_placer_clear = 0;
	g_maze_seen    = 0;
	g_arena_menu   = false;
	g_arena_enter  = false;
	g_seat_slave_accum = 0;
	std::memset(g_placer_in,    0, sizeof g_placer_in);
	std::memset(g_placer_dwell, 0, sizeof g_placer_dwell);
}

// ---- A table seats join and leave ------------------------------------------

// A Game Boy is on the cable at place k: a player's, or a ghost's.
static bool SplitPlaceTaken(int k)
{
	if (k < 0 || k >= g_split_players - 1 || k >= SGB_MAX_LINK_PLAYERS - 1) return false;
	return g_split_cores[k] || g_split_external[k];
}

bool S9xSGBSplitSeatPresent(int player)
{
	const int k = player - 2;
	return g_split_players >= 2 && SplitPlaceTaken(k) && !g_split_ghost[k];
}

bool S9xSGBSplitSeatGhost(int player)
{
	const int k = player - 2;
	return g_split_players >= 2 && SplitPlaceTaken(k) && g_split_ghost[k];
}

int S9xSGBSplitPresentPlayers(void)
{
	if (g_split_players < 2) return 0;
	int n = 1;
	for (int k = 0; k < g_split_players - 1 && k < SGB_MAX_LINK_PLAYERS - 1; ++k)
		if (SplitPlaceTaken(k) && !g_split_ghost[k]) ++n;
	return n;
}

int S9xSGBSplitGhosts(void)
{
	int n = 0;
	for (int k = 0; k < g_split_players - 1 && k < SGB_MAX_LINK_PLAYERS - 1; ++k)
		if (SplitPlaceTaken(k) && g_split_ghost[k]) ++n;
	return n;
}

// A seat's per-console bookkeeping, clean for whoever takes the place next.
static void SplitClearPlace(int player)
{
	const int k = player - 2, i = player - 1;
	g_split_snap_valid[i] = false;
	g_split_snap_head[i]  = 0;
	g_split_snap_count[i] = 0;
	g_seat_settling[i]    = false;
	g_phase_hash[i]       = 0;
	g_seat_head_start_due[k] = false;
	g_seat_hold[k]        = 0;
	g_seat_own_mlt[k]     = false;
	g_seat_mlt_pkts[k]    = 0;
	g_split_unlinked[k]   = false;
	g_split_off_wire[k]   = false;
	g_seat_cheats[k]      = false;
	g_seat_cheat_saved[k].clear();
}

bool S9xSGBSplitAddSeat(int player)
{
	const int k = player - 2;
	const int max_players = S9xSGBCartMaxPlayers();
	if (g_split_players < 2 || k < 0 || player > max_players || S9xSGBSplitSeatPresent(player))
		return false;

	// Their Game Boy never left the cable: the player just picks it up again.
	if (S9xSGBSplitSeatGhost(player))
	{
		g_split_ghost[k] = false;
		return true;
	}

	// A machine seat's Game Boy comes with its machine (S9xSGBSplitSetExternalCore).
	if (!SeatExternal(k))
	{
		if (!SplitMakeSeat(k)) return false;
		SeatLoadBattery(g_split_cores[k].get(), k, g_split_battery_base.c_str());
	}
	if (player > g_split_players) g_split_players = player;
	SplitClearPlace(player);
	SplitAttachLink(false);   // the others play on
	return true;
}

// Place k's Game Boy comes off the cable, its battery saved as every seat's
// is when a session ends.
static void SplitUnplug(int k)
{
	// Off the cable before it goes: it may be the console clocking a byte.
	std::unique_ptr<SGB::Emulator> gone = std::move(g_split_cores[k]);
	SGB::Emulator *machine = g_split_external_core[k];
	g_split_external[k]      = false;   // its machine is the frontend's to stop
	g_split_external_core[k] = nullptr;
	g_split_ghost[k]         = false;
	while (g_split_players > 2 && !SplitPlaceTaken(g_split_players - 2)) --g_split_players;
	SplitClearPlace(k + 2);
	SplitAttachLink(false);

	SGB::Emulator *core = gone ? gone.get() : machine;
	const std::string sav = SeatBatteryPath(k, g_split_battery_base.c_str());
	if (core && core->HasBattery() && !sav.empty()) core->SaveBatteryToPath(sav.c_str());
}

bool S9xSGBSplitRemoveSeat(int player)
{
	const int k = player - 2;
	if (!S9xSGBSplitSeatPresent(player)) return false;

	// Mid-game the others are waiting on its bytes: pulling it would stall
	// them, so it plays on unattended until the game lets go of the link.
	if (SGB::SerialSplitInUse() && !g_split_off_wire[k])
	{
		g_split_ghost[k] = true;
		if (g_split_cores[k]) g_split_cores[k]->SetJoypad(0);
		SGB::Emulator *core = SeatCore(k);
		const std::string sav = SeatBatteryPath(k, g_split_battery_base.c_str());
		if (core && core->HasBattery() && !sav.empty()) core->SaveBatteryToPath(sav.c_str());
		return false;
	}
	SplitUnplug(k);
	return true;
}

// ---- Unlinking without getting up ------------------------------------------

bool S9xSGBSplitSeatLinked(int player)
{
	return S9xSGBSplitSeatPresent(player) && !g_split_unlinked[player - 2];
}

int S9xSGBSplitUnlinkedSeats(void)
{
	int n = 0;
	for (int p = 2; p <= g_split_players && p <= SGB_MAX_LINK_PLAYERS; ++p)
		if (S9xSGBSplitSeatPresent(p) && g_split_unlinked[p - 2]) ++n;
	return n;
}

bool S9xSGBSplitSeatOnCable(int player)
{
	if (!S9xSGBSplitSeatPresent(player)) return false;
	SGB::Emulator *core = SeatCore(player - 2);
	return core && SGB::SerialSplitWired(&core->DebugImpl()->serial);
}

// The player stays seated and their Game Boy plays on, no reset. Unlinked, it
// leaves infrared at once and the cable now or, mid-game, once the game lets go
// (S9xSGBSplitReleaseGhosts); relinked, it is back on both.
bool S9xSGBSplitSetSeatLinked(int player, bool linked)
{
	const int k = player - 2;
	if (!S9xSGBSplitSeatPresent(player) || g_split_unlinked[k] == !linked) return false;
	g_split_unlinked[k] = !linked;
	if (linked || !SGB::SerialSplitInUse()) g_split_off_wire[k] = !linked;
	SplitAttachLink(false);   // the others play on
	return true;
}

// Unlinked seats still on the wire come off it once the game lets go.
static void SplitSettleUnlinks(void)
{
	bool due = false;
	for (int k = 0; k < SGB_MAX_LINK_PLAYERS - 1; ++k)
		if (g_split_unlinked[k] && !g_split_off_wire[k]) due = true;
	if (!due || SGB::SerialSplitInUse()) return;
	for (int k = 0; k < SGB_MAX_LINK_PLAYERS - 1; ++k)
		if (g_split_unlinked[k]) g_split_off_wire[k] = true;
	SplitAttachLink(false);
}

unsigned S9xSGBSplitReleaseGhosts(void)
{
	SplitSettleUnlinks();
	if (!S9xSGBSplitGhosts() || SGB::SerialSplitInUse()) return 0;
	unsigned gone = 0;
	for (int k = SGB_MAX_LINK_PLAYERS - 2; k >= 0; --k)
		if (SplitPlaceTaken(k) && g_split_ghost[k])
		{
			SplitUnplug(k);
			gone |= 1u << (k + 2);
		}
	return gone;
}

// Takes effect at the next session start: a live seat's console cannot change
// under its game, so the frontend restarts the session around it.
void S9xSGBSplitSetSeatModel(int player, unsigned char policy)
{
	SeatModelInit();
	const int k = player - 2;
	if (k < 0 || k >= SGB_MAX_LINK_PLAYERS - 1) return;
	g_split_seat_model[k] = (policy == S9X_GBBOOT_GB || policy == S9X_GBBOOT_GBC)
	                      ? policy : SGB_SEAT_MODEL_MASTER;
}

void S9xSGBSplitSetSeatExternal(int player, bool external)
{
	const int k = player - 2;
	if (k < 0 || k >= SGB_MAX_LINK_PLAYERS - 1) return;
	g_split_external[k] = external;
	if (!external) g_split_external_core[k] = nullptr;
}

void S9xSGBSplitSetSeatRom(int player, const unsigned char *data, size_t size,
                           const char *battery_path)
{
	const int k = player - 2;
	if (k < 0 || k >= SGB_MAX_LINK_PLAYERS - 1) return;
	if (data && size) g_seat_rom[k].assign(data, data + size);
	else              g_seat_rom[k].clear();
	g_seat_battery[k] = (data && size && battery_path) ? battery_path : "";
}

bool S9xSGBSplitSeatHasRom(int player)
{
	const int k = player - 2;
	return k >= 0 && k < SGB_MAX_LINK_PLAYERS - 1 && !g_seat_rom[k].empty();
}

bool S9xSGBSplitSeatIsExternal(int player)
{
	return SeatExternal(player - 2);
}

// The machine's Game Boy joins the cable in its seat's place. Live sessions
// rewire on the spot; a null core takes the seat back off the wire.
void S9xSGBSplitSetExternalCore(int player, SGB::Emulator *core)
{
	const int k = player - 2;
	if (k < 0 || k >= SGB_MAX_LINK_PLAYERS - 1 || !g_split_external[k]) return;
	// Its battery goes with it: saved as it leaves, loaded as it joins a live session.
	SGB::Emulator *old = g_split_external_core[k];
	const std::string sav = SeatBatteryPath(k, g_split_battery_base.c_str());
	if (old && old != core && old->HasBattery() && !sav.empty())
		old->SaveBatteryToPath(sav.c_str());
	g_split_external_core[k] = core;
	if (core != old && g_split_players >= 2)
		SeatLoadBattery(core, k, g_split_battery_base.c_str());
	if (g_split_players >= 2) SplitAttachLink(false);   // the others play on
}

// Only what the cable reaches through a port's bus is wired: no reset, which
// would touch the live cable's globals.
SGB::Emulator *S9xSGBNewStandIn(void)
{
	SGB::Emulator *e = new SGB::Emulator;
	SGB::Emulator::Impl *im = e->DebugImpl();
	im->mem.sgb_owner = e;
	im->mem.ppu       = &im->ppu;
	im->mem.serial    = &im->serial;
	im->mem.joypad    = &im->joypad;
	return e;
}

void S9xSGBFreeStandIn(SGB::Emulator *standin) { delete standin; }

size_t S9xSGBSplitHandoffBytes(void) { return SGB::SerialSplitHandoffBytes(); }
void   S9xSGBSplitHandoffSave(unsigned char *out) { SGB::SerialSplitHandoffSave(out); }
bool   S9xSGBSplitHandoffLoad(const unsigned char *in, size_t size) { return SGB::SerialSplitHandoffLoad(in, size); }
const char *S9xSGBLinkTraceFile(void) { return SGB::SerialTraceFile(); }
void   S9xSGBLinkTraceJoin(const char *file) { SGB::SerialTraceJoin(file); }

bool S9xSGBSeatLoadBattery(const char *path)
{
	return path && *path && SGB::Instance().HasBattery() && SGB::Instance().LoadBatteryFromPath(path);
}

bool S9xSGBSeatSaveBattery(const char *path)
{
	return path && *path && SGB::Instance().HasBattery() && SGB::Instance().SaveBatteryToPath(path);
}

void S9xSGBSplitCableTopology(SgbCableTopology *out)
{
	const SGB::Memory *mm[SGB::kLinkMaxSeats];
	*out = SgbCableTopology();
	out->count = SGB::SerialSplitWiring(mm, &out->hub, &out->ring);
	SGB::Emulator *cs[SGB_MAX_LINK_PLAYERS];
	const int n = SplitCollect(cs);
	for (int i = 0; i < out->count && i < SGB::kLinkMaxSeats; ++i)
		for (int j = 0; j < n; ++j)
			if (cs[j] && mm[i] == &cs[j]->DebugImpl()->mem)
			{
				out->player[i] = static_cast<unsigned char>(j + 1);
				break;
			}
}

// The seat's process: its own Game Boy in its place, a stand-in in each other.
static std::unique_ptr<SGB::Emulator> g_seat_standins[SGB_MAX_LINK_PLAYERS];
static SgbCableTopology g_seat_wired = {};

void S9xSGBSeatWireCable(const SgbCableTopology *t, int self_player)
{
	bool same = t->count == g_seat_wired.count && t->hub == g_seat_wired.hub &&
	            t->ring == g_seat_wired.ring;
	for (int i = 0; same && i < t->count && i < SGB::kLinkMaxSeats; ++i)
		same = t->player[i] == g_seat_wired.player[i];
	if (same) return;
	g_seat_wired = *t;
	if (t->count < 2) { SGB::SerialSplitDetach(); return; }

	SGB::Serial *ss[SGB::kLinkMaxSeats] = {};
	SGB::Memory *mm[SGB::kLinkMaxSeats] = {};
	for (int i = 0; i < t->count && i < SGB::kLinkMaxSeats; ++i)
	{
		const int p = t->player[i];
		if (p < 1 || p > SGB_MAX_LINK_PLAYERS) continue;
		SGB::Emulator *e = &SGB::Instance();
		if (p != self_player)
		{
			if (!g_seat_standins[p - 1]) g_seat_standins[p - 1].reset(S9xSGBNewStandIn());
			e = g_seat_standins[p - 1].get();
		}
		ss[i] = &e->DebugImpl()->serial;
		mm[i] = &e->DebugImpl()->mem;
	}
	SGB::SerialSplitAttach(ss, mm, t->count, t->hub, t->ring);
}

bool S9xSGBSplitSeatBatteryFile(int player, char *path, size_t cap)
{
	const int k = player - 2;
	if (k < 0 || k >= SGB_MAX_LINK_PLAYERS - 1 || !path || !cap) return false;
	const char *base = g_split_battery_base.c_str();
	const std::string sav = SeatBatteryPath(k, base);
	if (sav.empty() || sav.size() >= cap) return false;
	if (g_seat_rom[k].empty() && !FileExists(sav) && SGB::Instance().HasBattery() &&
	    (FileExists(base) || (Settings.GBSramPathOverride[0] && FileExists(Settings.GBSramPathOverride))))
		SGB::Instance().SaveBatteryToPath(sav.c_str());
	std::memcpy(path, sav.c_str(), sav.size() + 1);
	return true;
}

unsigned char S9xSGBSplitGetSeatModel(int player)
{
	SeatModelInit();
	const int k = player - 2;
	if (k < 0 || k >= SGB_MAX_LINK_PLAYERS - 1) return SGB_SEAT_MODEL_MASTER;
	return g_split_seat_model[k];
}

bool S9xSGBSplitActive(void)  { return g_split_players >= 2; }
void S9xSGBSetInfrared(bool on) { g_ir_facing = on; SplitAttachIr(); }
bool S9xSGBGetInfrared(void)    { return g_ir_facing; }
void S9xSGBSetGbKiss(bool on)   { g_kiss_facing = on; SplitAttachIr(); }
bool S9xSGBGetGbKiss(void)      { return g_kiss_facing; }
int  S9xSGBSplitPlayers(void) { return g_split_players; }

void S9xSGBSplitSetJoypad(int player, uint16_t snes_pad_mask)
{
	const int k = player - 2;
	if (k < 0 || k >= SGB_MAX_LINK_PLAYERS - 1 || !g_split_cores[k]) return;
	if (g_split_ghost[k]) snes_pad_mask = 0;   // nobody holds it
	if (snes_pad_mask) g_follow_input = true;
	g_split_cores[k]->SetJoypad(snes_pad_mask);
}

void S9xSGBSplitEchoPush(uint16_t pad)
{
	g_echo_hist[g_echo_frames % kEchoCap] = pad;
	++g_echo_frames;
}

void S9xSGBSplitSetOwnPad(int player, bool present, uint16_t snes_pad_mask)
{
	if (player < 6 || player > SGB_MAX_LINK_PLAYERS) return;
	g_own_pad_present[player] = present;
	g_own_pad[player]         = present ? snes_pad_mask : 0;
}

uint16_t S9xSGBSplitSeatPad(int player)
{
	if (player < 5 || player > SGB_MAX_LINK_PLAYERS) return 0;
	if (player >= 6 && g_own_pad_present[player]) return g_own_pad[player];
	// No pad of their own: Faceball's bots replay Joypad #5, anyone else idles.
	if (player >= 6 && !S9xSGBCartIsFaceball()) return 0;
	const uint32_t delay = static_cast<uint32_t>(player - 4) * kEchoStep;
	if (!g_echo_frames || delay >= g_echo_frames) return 0;
	return g_echo_hist[(g_echo_frames - 1 - delay) % kEchoCap];
}

uint8_t S9xSGBSplitPeek(int player, uint16_t addr)
{
	SGB::Emulator *core;
	if (player <= 1)
		core = &SGB::Instance();
	else
	{
		const int k = player - 2;
		if (k < 0 || k >= SGB_MAX_LINK_PLAYERS - 1 || !g_split_cores[k]) return 0xFF;
		core = g_split_cores[k].get();
	}
	SGB::Memory &m = core->DebugImpl()->mem;
	if (addr >= 0xC000 && addr <= 0xDFFF) return m.wram[addr - 0xC000];
	if (addr >= 0xFF80 && addr <= 0xFFFE) return m.hram[addr - 0xFF80];
	return 0xFF;
}

// Defined with the seat-machine plumbing below the BIOS-mode tick.
static void SplitYield(int gb_cycles);

void S9xSGBSplitRunFrame(void)
{
	SGB::Emulator *cs[SGB_MAX_LINK_PLAYERS];
	const int n = SplitCollect(cs);
	if (n < 2)
	{
		S9xSGBRunFrame();
		return;
	}

	SGB::Emulator &prim = *cs[0];

	// The placer watch is Faceball's alone; checked once, off the hot loops.
	const bool fb_ring = n >= 5 && S9xSGBCartIsFaceball();

	// Keep the seats on the primary's knobs; cheap and idempotent. A seat
	// running its own Game Boy Model keeps its own run mode - the rest are
	// display and pacing knobs the whole session shares.
	for (int i = 1; i < n; ++i)
	{
		if (!cs[i] || SplitPosExternal(i)) continue;   // its own SNES's knobs
		if (!SeatOwnModel(i - 1)) cs[i]->SetRunMode(prim.GetRunMode());
		cs[i]->SetClockMultiplier(prim.DebugImpl()->clock_mul);
		cs[i]->SetNoSpriteLimit(Settings.GBNoSpriteLimit);
	}

	// The same budget derivation as Emulator::RunFrame, shared by every
	// seat since they run the same mode and multiplier.
	constexpr double SNES_FPS = 60.09881389744051;
	double base_hz;
	if (prim.DebugImpl()->cgb_mode)
		base_hz = 4194304.0;
	else switch (prim.GetRunMode())
	{
		case SGB::RunMode::SGB: base_hz = 21477272.727272 / 5.0; break;
		default:                base_hz = 4194304.0;             break;
	}
	float mul = prim.DebugImpl()->clock_mul;
	if (mul < 0.10f) mul = 0.10f;
	if (mul > 8.00f) mul = 8.00f;
	const int32_t budget =
		static_cast<int32_t>((base_hz / SNES_FPS) * static_cast<double>(mul));

	// A sensor reads the facing core's LED live, so while a port is in use the
	// seats interleave finely: Carrera's track transfer needs <= 8 dots.
	constexpr int32_t kIrSlice = 4;
	// Likewise a fast-clock cable exchange (Colin McRae Rally answers each byte within ~100 cycles).
	constexpr int32_t kBurstSlice = 16;

	// Interleave by scanline so the in-process cable always peeks a peer
	// within one line of the caller. Cores never park: a seat hitting its
	// VBlank snapshots the finished frame and runs on, so the adapter can
	// never clock a byte into a console that was merely waiting with its
	// frame done. Every core runs the identical cycle total per call.
	int32_t remaining[SGB_MAX_LINK_PLAYERS];
	bool    has[SGB_MAX_LINK_PLAYERS], snapped[SGB_MAX_LINK_PLAYERS];
	for (int i = 0; i < n; ++i)
	{
		// An external seat is clocked by its own SNES on its own turn;
		// here it only sits on the cable.
		if (!cs[i] || SplitPosExternal(i))
		{
			remaining[i] = 0; has[i] = false; snapped[i] = true;
			continue;
		}
		SGB::Emulator::Impl *im = cs[i]->DebugImpl();
		im->ppu.frame_ready = false;
		remaining[i] = budget;
		has[i]       = im->has_rom;
		snapped[i]   = false;
	}

	bool running = true;
	// Each core's cycle count on the clock its partner's sensor and shift register are
	// read by: the master's frame position, which every seat's chunk is measured against.
	const int64_t frame_common = prim.DebugImpl()->run_target;
	auto link_clock = [&](int i, int64_t common) {
		SGB::SerialSplitSetClock(&cs[i]->DebugImpl()->mem, cs[i]->DebugImpl()->run_target, common);
		if (SGB::IrPaired())
			SGB::IrSetClock(&cs[i]->DebugImpl()->mem, cs[i]->DebugImpl()->run_target, common);
	};
	// With IR on, the core furthest behind runs first: a sensor then never reads a
	// partner still short of the reader's own moment, whichever seat it is.
	int order[SGB_MAX_LINK_PLAYERS];
	auto plan = [&](bool ir) {
		for (int i = 0; i < n; ++i) order[i] = i;
		if (!ir) return;
		auto lead = [&](int i) {
			const SGB::Emulator::Impl *im = cs[i] ? cs[i]->DebugImpl() : nullptr;
			return im ? im->ppu.t_cycles - im->run_target : 0;
		};
		for (int a = 1; a < n; ++a)
			for (int b = a; b > 0 && lead(order[b]) < lead(order[b - 1]); --b)
				std::swap(order[b], order[b - 1]);
	};

	while (running)
	{
		running = false;
		const bool    ir    = SGB::IrActive();
		const int32_t slice = ir ? kIrSlice : SGB::SerialSplitBurst() ? kBurstSlice : 456;
		plan(ir);
		for (int k = 0; k < n; ++k)
		{
			const int i = order[k];
			if (!has[i] || remaining[i] <= 0) continue;
			const int32_t chunk = remaining[i] < slice ? remaining[i] : slice;
			if (i && SplitSeatWaits(i - 1, chunk))   // not switched on yet
			{
				remaining[i] -= chunk;
				running = true;
				continue;
			}
			SGB::SerialSetTraceSeat(i);
			link_clock(i, frame_common + (budget - remaining[i]));
			cs[i]->RunCycles(i ? S9xSGBSplitSeatCycles(i + 1, chunk) : chunk);
			remaining[i] -= chunk;
			if (i == 0) { SplitYield(chunk); SplitNoteMasterHandoff(); }   // once per round
			else        SplitHeadStart(cs[i], i);
			if (fb_ring) SplitPlacerSample(cs[i], i);
			if (SplitSnapIfReady(cs[i], i)) snapped[i] = true;
			running = true;
		}
	}

	// The budget is a hair under one GB frame, so a core's VBlank slips
	// out of the window now and then. Chase it with EVERY core still in
	// lockstep — the multi-core version of RunFrame's first-VBlank frame
	// lock, minus the parking.
	int32_t chase = 70224;
	for (;;)
	{
		bool owe = false;
		for (int i = 0; i < n; ++i)
			if (has[i] && !snapped[i] && !(i && g_seat_hold[i - 1] > 0) &&
			    (cs[i]->DebugImpl()->ppu.lcdc & 0x80)) owe = true;
		if (!owe || chase <= 0) break;
		const bool    ir    = SGB::IrActive();
		const int32_t slice = ir ? kIrSlice : SGB::SerialSplitBurst() ? kBurstSlice : 456;
		plan(ir);
		for (int k = 0; k < n; ++k)
		{
			const int i = order[k];
			if (!has[i] || (i && g_seat_hold[i - 1] > 0)) continue;
			SGB::SerialSetTraceSeat(i);
			link_clock(i, frame_common + budget + (70224 - chase));
			cs[i]->RunCycles(i ? S9xSGBSplitSeatCycles(i + 1, slice) : slice);
			if (i == 0) SplitYield(slice);   // seat machines chase too
			if (fb_ring) SplitPlacerSample(cs[i], i);
			if (SplitSnapIfReady(cs[i], i)) snapped[i] = true;
		}
		chase -= slice;
	}
	SGB::SerialSetTraceSeat(-1);

	// Jantaku Boy investigation: each core's PC once per host frame — a
	// core stuck in a tight spin shows the same PC every line. Fifteen
	// snprintfs a frame is not free, so it is built only when read.
	if (SGB::SerialTraceEnabled())
	{
		char pcline[200];
		int  pn = 0;
		for (int i = 0; i < n && pn < (int)sizeof(pcline) - 40; ++i)
		{
			if (!cs[i]) continue;
			SGB::Emulator::Impl *im = cs[i]->DebugImpl();
			const SGB::CpuState &cst = im->cpu.State();
			pn += snprintf(pcline + pn, sizeof(pcline) - (size_t)pn,
			               " p%d[pc=%04X%s%s ly=%02X lcdc=%02X]",
			               i + 1, cst.r.pc, cst.halted ? " HALT" : "",
			               cst.ime ? "" : " !ime", im->ppu.ly, im->ppu.lcdc);
		}
		SGB::SerialTraceMsg(pcline);
	}

	if (fb_ring) S9xSGBSplitRingWatch();

	// Audio rides the primary alone — the seats' sample rings overflow
	// and drop silently. Same drain-rate steering as Emulator::RunFrame.
	if (Settings.Mute) return;
	SGB::Emulator::Impl *pi = prim.DebugImpl();
	const uint32_t head = pi->apu.sample_head;
	const uint32_t tail = pi->apu.sample_tail;
	const uint32_t fill = (head >= tail) ? (head - tail)
	                                     : (SGB::APU_SAMPLE_BUF_SIZE - tail + head);
	const double err = static_cast<double>(fill) / SGB::APU_SAMPLE_BUF_SIZE - 0.125;
	pi->drc_integ += 5e-5 * err;
	if (pi->drc_integ >  0.03) pi->drc_integ =  0.03;
	if (pi->drc_integ < -0.03) pi->drc_integ = -0.03;
	double corr = 0.02 * err + pi->drc_integ;
	if (corr >  0.03) corr =  0.03;
	if (corr < -0.03) corr = -0.03;
	SGB::ApuSetClockHz(pi->apu, static_cast<int32_t>(base_hz * (1.0 + corr) + 0.5));
}

// Tile grid for the one-window blit: the original 2x2 quadrants up to
// four seats, a 5-wide grid to fifteen (800x432), then 6-wide (eighteen
// compose to 960x432) — every tile native 160x144. The host composition
// buffer's row stride (GFX_SCREEN_PITCH) holds six; the window scaling
// squeezes the grid to fit like any other source.
static_assert(6 * SGB_GB_SCREEN_W <= GFX_SCREEN_PITCH, "six tiles fit one row of the buffer");
static_assert(3 * SGB_GB_SCREEN_H <= MAX_SNES_HEIGHT, "three tile rows fit the buffer");
static int SplitGridCols(void)
{
	return g_split_players <= 4 ? 2 : g_split_players <= 15 ? 5 : 6;
}

static int SplitGridRows(void)
{
	const int c = SplitGridCols();
	return (g_split_players + c - 1) / c;
}

void S9xSGBSplitBlitScreen(uint16_t *dest, uint32_t pitch_pixels)
{
	if (!dest || g_split_players < 2) return;

	SGB::Emulator *cs[SGB_MAX_LINK_PLAYERS];
	const int n    = SplitCollect(cs);
	const int cols = SplitGridCols();

	static uint16_t live[SGB_GB_SCREEN_W * SGB_GB_SCREEN_H];
	for (int i = 0; i < n; ++i)
	{
		uint16_t *tile = dest + (i % cols) * SGB_GB_SCREEN_W +
		                 (i / cols) * static_cast<size_t>(SGB_GB_SCREEN_H) * pitch_pixels;
		// The frame captured at this seat's own VBlank; the core has
		// long run past it. No snapshot yet = the core's live frame.
		const uint16_t *src = g_split_snap[i];
		if (!g_split_snap_valid[i])
		{
			if (!cs[i] || SplitPosExternal(i))
				std::memset(live, 0, sizeof live);
			else
				cs[i]->BlitScreenGB(live, SGB_GB_SCREEN_W);
			src = live;
		}
		for (uint32_t y = 0; y < SGB_GB_SCREEN_H; ++y)
			std::memcpy(tile + y * pitch_pixels, src + y * SGB_GB_SCREEN_W,
			            SGB_GB_SCREEN_W * sizeof(uint16_t));
	}

	// Seatless tiles stay black (the fourth quadrant at three players).
	for (int i = n; i < cols * SplitGridRows(); ++i)
	{
		uint16_t *tile = dest + (i % cols) * SGB_GB_SCREEN_W +
		                 (i / cols) * static_cast<size_t>(SGB_GB_SCREEN_H) * pitch_pixels;
		for (uint32_t y = 0; y < SGB_GB_SCREEN_H; ++y)
			std::memset(tile + y * pitch_pixels, 0,
			            SGB_GB_SCREEN_W * sizeof(uint16_t));
	}
}

bool S9xSGBSplitCopySeatFrame(int player, uint16_t *dest)
{
	SGB::Emulator *cs[SGB_MAX_LINK_PLAYERS];
	const int n = SplitCollect(cs);
	const int i = player - 1;
	if (!dest || i < 1 || i >= n) return false;
	if (!cs[i] || SplitPosExternal(i)) return false;   // its machine draws it

	// No frame of its own yet — held at the cart's first instruction while
	// the master runs its boot ROM, or freshly reset. False tells the
	// window to keep the master's pane, so every seat plays the same boot
	// sequence the master does instead of a black hole.
	if (!g_split_snap_valid[i] && Settings.SGB_BIOSModeActive)
		return false;
	// Same game, same boot: the master's pane, logo hold and masks included.
	if (Settings.SGB_BIOSModeActive && !SeatOwnModel(i - 1) &&
	    SplitSeatFollowsMaster(i, SplitShadesAt(i, g_pane_delay, nullptr)))
		return false;

	// A seat in BIOS mode is dressed from its own SGB state: the screen is
	// its own, so the palette each tile draws through has to come from the
	// packets its game sent. Colors fall back to CGRAM - the master's, and
	// the BIOS's ground truth - for a game that sends none. The frame is
	// pulled g_pane_delay back in the ring: the master's pane is that many
	// frames old by the time the SNES shows it, and the seats match it.
	if (Settings.SGB_BIOSModeActive && g_split_snap_valid[i] && !SeatOwnModel(i - 1))
	{
		const SGB::SgbState &st = cs[i]->DebugImpl()->sgb_state;
		const uint8_t *sh = SplitShadesAt(i, g_pane_delay, nullptr);
		if (!sh) return false;
		if (st.mask_mode == SGB::SGB_MASK_FREEZE && st.frozen_frame_valid)
			sh = st.frozen_frame;

		// Resolved once rather than per pixel: SgbGetTilePalette and
		// BgrToHost per pixel was 23040 lookups a seat, fourteen seats
		// a frame.
		uint16_t host[4][4];
		const bool colored = BuildSeatPalette(st, host);

		// The master's screen is masked by the BIOS while a game uploads;
		// a seat masks its own so both windows hide the same tile garbage.
		if (st.mask_mode == SGB::SGB_MASK_BLACK ||
		    st.mask_mode == SGB::SGB_MASK_BLANK)
		{
			const uint16_t flat = (st.mask_mode == SGB::SGB_MASK_BLACK)
				? SGB::BgrToHost(0) : host[0][0];
			for (uint32_t p = 0; p < SGB_GB_SCREEN_W * SGB_GB_SCREEN_H; ++p)
				dest[p] = flat;
			return true;
		}

		PaneDress(sh, st, colored, host, dest);
		return true;
	}

	if (g_split_snap_valid[i])
		std::memcpy(dest, g_split_snap[i],
		            SGB_GB_SCREEN_W * SGB_GB_SCREEN_H * sizeof(uint16_t));
	else
		cs[i]->BlitScreenGB(dest, SGB_GB_SCREEN_W);
	return true;
}

const SGB::SgbState *S9xSGBGetSgbState(void)
{
	return &SGB::Instance().DebugImpl()->sgb_state;
}

// A seat's own decoded SGB state — the palettes and attribute map its
// window is colored from, which are not the master's.
const SGB::SgbState *S9xSGBSplitGetSgbState(int player)
{
	SGB::Emulator *cs[SGB_MAX_LINK_PLAYERS];
	const int n = SplitCollect(cs);
	const int i = player - 1;
	if (i < 0 || i >= n) return nullptr;
	return cs[i] ? &cs[i]->DebugImpl()->sgb_state : nullptr;
}

const SGB::PacketState *S9xSGBGetPacketState(void)
{
	return &SGB::Instance().DebugImpl()->sgb_pkt;
}

// Once-a-second comparator for the seat recoloring: our packet-decoded
// palettes vs what the SGB BIOS actually rendered (SNES frame + CGRAM).
void S9xSGBDebugSgbCompare(const uint16_t *snes, uint32_t pitch_pixels,
                           const uint16_t *cgram)
{
	// Three trace lines built from twenty snprintfs — worth a frame's
	// margin once a second if the log is never opened.
	if (!SGB::SerialTraceEnabled()) return;

	static int cd = 0;
	if (++cd < 60) return;
	cd = 0;
	if (!snes || !cgram) return;

	const SGB::Emulator::Impl *im = SGB::Instance().DebugImpl();
	const SGB::SgbState &st = im->sgb_state;
	char line[240];
	int  n = 0;

	n = snprintf(line, sizeof(line), "sgbcmp pals(w=%u)", st.palette_writes);
	for (int p = 0; p < 4; ++p)
		n += snprintf(line + n, sizeof(line) - (size_t)n, " p%d:%04X,%04X,%04X,%04X",
		              p, st.active[p].colors[0], st.active[p].colors[1],
		              st.active[p].colors[2], st.active[p].colors[3]);
	SGB::SerialTraceMsg(line);

	// 2bpp pane palettes: 4-entry strides at CGRAM 0-15 (then the next
	// block for context). Reading 16-color rows here once hid palettes
	// 1-3 behind BIOS border colors.
	n = snprintf(line, sizeof(line), "sgbcmp cgram");
	for (int p = 0; p < 8; ++p)
		n += snprintf(line + n, sizeof(line) - (size_t)n, " %d:%04X,%04X,%04X,%04X",
		              p, cgram[p * 4], cgram[p * 4 + 1],
		              cgram[p * 4 + 2], cgram[p * 4 + 3]);
	SGB::SerialTraceMsg(line);

	static const uint8_t sx[6] = {8, 80, 152, 8, 80, 152};
	static const uint8_t sy[6] = {8, 8, 8, 136, 72, 136};
	n = snprintf(line, sizeof(line), "sgbcmp px");
	for (int i = 0; i < 6; ++i)
	{
		const uint8_t  shade = im->ppu.framebuffer[sy[i] * 160 + sx[i]] & 3;
		const uint8_t  pal   = SGB::SgbGetTilePalette(st, sx[i] / 8u, sy[i] / 8u);
		const uint16_t ours  = SGB::BgrToHost(
			SGB::SgbResolveColor(st, sx[i] / 8u, sy[i] / 8u, shade));
		const uint16_t bios  = snes[(40u + sy[i]) * pitch_pixels + 48u + sx[i]];
		n += snprintf(line + n, sizeof(line) - (size_t)n,
		              " (%u,%u)s%ua%u:%04X/%04X", sx[i], sy[i], shade, pal, ours, bios);
	}
	SGB::SerialTraceMsg(line);
}

// Date the pane actually being shown. Each ROW of the pane in the presented
// SNES frame is matched against the dressed recent master frames — rows,
// not bands, because the BIOS lifts bands racing the SNES beam and the
// GB/SNES refresh beat drifts a shear line through the pane: a band
// straddling it belongs to two frames and matches neither (the 75-87%
// no-matches that stalled the first cut of this instrument). The seats
// then present the pane's MAJORITY frame each host frame: the pane repeats
// or skips a frame every beat wrap, and the seats must judder with it —
// averaging the beat away is what left them a phase off.
void S9xSGBSplitMeasurePaneSync(const uint16_t *snes, uint32_t pitch_pixels)
{
	constexpr int kRows    = SGB_GB_SCREEN_H;          // 144
	constexpr int kRowPx   = SGB_GB_SCREEN_W;          // 160
	constexpr int kRowPass = (kRowPx * 95) / 100;      // row resolved at 95%
	constexpr int kBands   = kRows / 8;                // trace-map granularity
	// The SNES PPU skips its line 0, so the rendered frame sits one line
	// high: GB row 0 lands on screen row 39, not 40 (verified pixel-exact
	// against a dump — the assumed row 40 scored ~85% on every frame).
	constexpr int kPaneX   = 48, kPaneY = 39;
	constexpr int kMinRows = 12;                       // decisive needs this many
	constexpr int kLagCap  = kPaneHist;

	if (!snes || g_split_players < 2 || !Settings.SGB_BIOSModeActive) return;

	const SGB::Emulator::Impl *im = SGB::Instance().DebugImpl();
	const uint32_t newest = im->ppu.frame_no;

	g_pane_stats.valid        = false;
	g_pane_stats.newest_frame = newest;
	g_pane_stats.seat_delay   = g_pane_delay;

	int8_t row_lag[kRows];                 // -1 no match, -2 static (ambiguous)
	int    lag_rows[kLagCap] = {};
	int    resolved = 0, conf_sum = 0;
	int    lag_min = 255, lag_max = -1;
	for (int y = 0; y < kRows; ++y)
	{
		const uint16_t *sr = snes + (uint32_t)(kPaneY + y) * pitch_pixels + kPaneX;
		int      best = -1, second = -1;
		uint32_t best_frame = 0;
		for (int h = 0; h < kPaneHist; ++h)
		{
			const PaneHist &e = g_pane_hist[h];
			if (!e.valid) continue;
			const uint16_t *pr = e.px + y * kRowPx;
			int cnt = 0;
			for (int x = 0; x < kRowPx; ++x)
				if (sr[x] == pr[x]) ++cnt;
			if (cnt > best)       { second = best; best = cnt; best_frame = e.frame_no; }
			else if (cnt > second)  second = cnt;
		}
		row_lag[y] = -1;
		if (best >= 0) conf_sum += (best * 100) / kRowPx;
		if (best >= kRowPass)
		{
			// Matching two frames means the row did not change between
			// them — sync is right there but the row dates nothing.
			if (second >= kRowPass) row_lag[y] = -2;
			else
			{
				const int lag = (int)(newest - best_frame);
				row_lag[y] = (int8_t)(lag > 127 ? 127 : lag);
				if (lag >= 0 && lag < kLagCap) ++lag_rows[lag];
				if (lag < lag_min) lag_min = lag;
				if (lag > lag_max) lag_max = lag;
				++resolved;
			}
		}
	}
	g_pane_stats.conf_pct = conf_sum / kRows;

	// One char per 8-row band for the trace: the band's majority row lag,
	// '=' when only static rows, '?' when nothing matched.
	for (int b = 0; b < kBands; ++b)
	{
		int  votes[kLagCap] = {};
		bool any_static = false;
		for (int y = b * 8; y < b * 8 + 8; ++y)
		{
			if (row_lag[y] == -2) any_static = true;
			else if (row_lag[y] >= 0 && row_lag[y] < kLagCap) ++votes[row_lag[y]];
		}
		int bm = -1, bv = 0;
		for (int l = 0; l < kLagCap; ++l)
			if (votes[l] > bv) { bv = votes[l]; bm = l; }
		g_pane_stats.band_map[b] = (bm < 0)  ? (any_static ? '=' : '?')
		                          : (bm <= 9) ? (char)('0' + bm) : '+';
	}
	g_pane_stats.band_map[kBands] = '\0';

	// Follow the pane's majority frame when the dated rows clearly agree;
	// an indecisive or static frame holds the previous delay (any delay
	// presents identical pixels on a static screen anyway).
	int maj = -1, maj_rows = 0, dated = 0;
	for (int l = 0; l < kLagCap; ++l)
	{
		dated += lag_rows[l];
		if (lag_rows[l] > maj_rows) { maj_rows = lag_rows[l]; maj = l; }
	}
	if (resolved > 0)
	{
		g_pane_stats.valid   = true;
		g_pane_stats.lag_min = lag_min;
		g_pane_stats.lag_max = lag_max;
	}
	if (resolved >= kMinRows && maj >= 0 && maj_rows * 4 >= dated * 3)
	{
		g_pane_delay = (maj > kSnapRing - 1) ? kSnapRing - 1 : maj;
		g_pane_stats.seat_delay = g_pane_delay;
	}

	if (SGB::SerialTraceEnabled())
	{
		static int cd = 0;
		if (++cd >= 60)
		{
			cd = 0;
			char msg[160];
			snprintf(msg, sizeof(msg),
			         "panesync f=%u lag=[%d..%d] rows=%d/%d maj=%d(%d/%d) conf=%d%% delay=%d bands=%s",
			         newest, resolved ? lag_min : -1, resolved ? lag_max : -1,
			         resolved, kRows, maj, maj_rows, dated,
			         g_pane_stats.conf_pct, g_pane_delay, g_pane_stats.band_map);
			SGB::SerialTraceMsg(msg);
		}

		// Ground truth every ~5s: the pane as presented beside every
		// prediction, newest first — a picture of what the pane actually
		// holds (age, mixing, displacement) instead of a blind match rate.
		static uint32_t last_dump = 0;
		if (newest >= 300 && newest - last_dump >= 300)
		{
			last_dump = newest;
			char name[64];
			snprintf(name, sizeof(name), "panesync_dump_%u.ppm", newest);
			FILE *fp = fopen(name, "wb");
			if (fp)
			{
				const int cols = 1 + kPaneHist;
				fprintf(fp, "P6\n%d %d\n255\n", cols * (kRowPx + 2), kRows);
				for (int y = 0; y < kRows; ++y)
					for (int c = 0; c < cols; ++c)
						for (int x = 0; x < kRowPx + 2; ++x)
						{
							uint8_t rgb[3] = {255, 0, 255};   // gutter
							if (x < kRowPx)
							{
								uint16_t px;
								if (c == 0)
									px = snes[(uint32_t)(kPaneY + y) * pitch_pixels + kPaneX + x];
								else
								{
									const int idx = (g_pane_hist_head + kPaneHist - c) % kPaneHist;
									px = g_pane_hist[idx].px[y * kRowPx + x];
								}
								uint32_t r, g, b;
								DECOMPOSE_PIXEL(px, r, g, b);
								rgb[0] = (uint8_t)(r * 255 / MAX_RED);
								rgb[1] = (uint8_t)(g * 255 / MAX_GREEN);
								rgb[2] = (uint8_t)(b * 255 / MAX_BLUE);
							}
							fwrite(rgb, 1, 3, fp);
						}
				fclose(fp);
				char msg[200];
				int  n = snprintf(msg, sizeof(msg), "panesync dump %s hist", name);
				for (int c = 1; c <= kPaneHist && n < (int)sizeof(msg) - 12; ++c)
				{
					const int idx = (g_pane_hist_head + kPaneHist - c) % kPaneHist;
					n += snprintf(msg + n, sizeof(msg) - (size_t)n, " %u",
					              g_pane_hist[idx].valid ? g_pane_hist[idx].frame_no : 0);
				}
				SGB::SerialTraceMsg(msg);
			}
		}
	}
}

void S9xSGBSplitGetPaneSync(SgbPaneSync *out)
{
	if (out) *out = g_pane_stats;
}

int S9xSGBSplitScreenWidth(void)
{
	if (g_split_players < 2) return static_cast<int>(SGB_GB_SCREEN_W);
	return static_cast<int>(SGB_GB_SCREEN_W) * SplitGridCols();
}

int S9xSGBSplitScreenHeight(void)
{
	if (g_split_players < 2) return static_cast<int>(SGB_GB_SCREEN_H);
	return static_cast<int>(SGB_GB_SCREEN_H) * SplitGridRows();
}

void S9xSGBSplitLoadBatteries(const char *battery_base_path)
{
	if (!battery_base_path || !*battery_base_path) return;
	for (int k = 0; k < g_split_players - 1 && k < SGB_MAX_LINK_PLAYERS - 1; ++k)
		SeatLoadBattery(SeatCore(k), k, battery_base_path);
}

void S9xSGBSplitSaveBatteries(const char *battery_base_path)
{
	if (!battery_base_path || !*battery_base_path) return;
	for (int k = 0; k < g_split_players - 1 && k < SGB_MAX_LINK_PLAYERS - 1; ++k)
	{
		SGB::Emulator *core = SeatCore(k);
		if (!core || !core->HasBattery()) continue;
		const std::string p = SeatBatteryPath(k, battery_base_path);
		if (!p.empty()) core->SaveBatteryToPath(p.c_str());
	}
}

namespace {
	S9X_MACHINE int32_t g_snes_cycle_accum = 0;
	// SGB2/DMG unspent SNES cycles, pre-multiplied by the GB clock.
	S9X_MACHINE int64_t g_snes_scaled_accum = 0;
	S9X_MACHINE int32_t g_sync_anchor      = 0;
	int32_t g_h_max            = 1364;  // NTSC default; overwritten per-frame by cpuexec
}

void S9xSGBResetClockSync(void)
{
	g_snes_cycle_accum  = 0;
	g_snes_scaled_accum = 0;
	g_sync_anchor       = 0;
}

// Wall-rate meters for the viewer: emulated SNES / GB cycles.
static S9X_MACHINE uint64_t g_snes_cycle_meter = 0;
static S9X_MACHINE uint64_t g_gb_cycle_meter   = 0;

// A seat machine: its SNES tick drives only its own Game Boy, and can be asked
// to stop once its SNES has run a total of scanlines (S9xSGBMachineRunUntilLines).
static S9X_MACHINE bool    g_seat_machine      = false;
static S9X_MACHINE int64_t g_snes_line_counter = 0;
static S9X_MACHINE int64_t g_snes_slice_target = 0;
static S9X_MACHINE int64_t g_gb_debt           = 0;   // GB cycles the SNES owes its Game Boy

// The split engine's yield to the frontend, every so many GB cycles stepped.
static S9xSGBSplitYieldFn g_split_yield        = nullptr;
static int                g_split_yield_every  = 0;
static int                g_split_yield_accum  = 0;

static void SplitYield(int gb_cycles)
{
	if (!g_split_yield || g_seat_machine) return;   // only the master's engine yields
	g_split_yield_accum += gb_cycles;
	if (g_split_yield_accum < g_split_yield_every) return;
	const int due = g_split_yield_accum;
	g_split_yield_accum = 0;
	SGB::SerialSplitNoteYield(SGB::Instance().DebugImpl()->run_target - due);   // the master's clock
	g_split_yield(due);
}

// Reached the slice target: leave S9xMainLoop the way a frame end does.
static inline void SliceCheck()
{
	if (g_snes_slice_target > 0 && g_snes_line_counter >= g_snes_slice_target)
		CPU.Flags |= SCAN_KEYS_FLAG;
}

void S9xSGBGetCycleMeters(uint64_t *snes, uint64_t *gb)
{
	if (snes) *snes = g_snes_cycle_meter;
	if (gb)   *gb   = g_gb_cycle_meter;
}

// BIOS mode drives the primary GB from the SNES clock, and the sync doing
// it runs per SNES opcode — so a tick is a cycle or two. The primary needs
// that; the seats never touch the ICD2 registers it is for, and re-entering
// fourteen cores per instruction costs more in cache misses than the cycles
// are worth. They run in the 456-cycle slices the BIOS-less split loop
// already interleaves them in.
static constexpr int32_t kSeatSlaveSlice = 456;

static void SplitRunSeatsSlaved(int32_t gb_cycles)
{
	if (g_seat_machine) return;   // the master's seats are the master's to step
	if (g_split_players < 2 || !Settings.SGB_BIOSModeActive) return;

	// The BIOS power-on-resets the master when it releases it, which maps
	// the GB boot ROM: the master then spends frames in it before reaching
	// the cart at $0100. Seats have no boot ROM and would play through
	// that window, coming out of it permanently ahead — the lead that no
	// amount of frame delay ever moved. Hold them at the cart's first
	// instruction until the master gets there.
	// A seat on a model of its own is a separate console with its own boot:
	// it runs through the hold. Only the seats mirroring the master wait.
	static bool held_traced = false;
	const bool held = SGB::Instance().DebugImpl()->mem.boot_rom_enabled;
	if (held)
	{
		if (!held_traced && SGB::SerialTraceEnabled())
		{
			held_traced = true;
			const SGB::Emulator::Impl *mi = SGB::Instance().DebugImpl();
			char msg[96];
			snprintf(msg, sizeof msg, "boot: seat hold engaged, master t=%lld f=%u",
			         (long long)mi->cpu.State().t_cycles, mi->ppu.frame_no);
			SGB::SerialTraceMsg(msg);
		}
	}
	else if (held_traced)
	{
		held_traced = false;
		if (SGB::SerialTraceEnabled())
		{
			const SGB::Emulator::Impl *mi = SGB::Instance().DebugImpl();
			const SGB::Emulator::Impl *si = g_split_cores[0]
				? g_split_cores[0]->DebugImpl() : nullptr;
			char msg[128];
			snprintf(msg, sizeof msg,
			         "boot: seat hold released, master t=%lld f=%u, seat2 t=%lld",
			         (long long)mi->cpu.State().t_cycles, mi->ppu.frame_no,
			         si ? (long long)si->cpu.State().t_cycles : -1);
			SGB::SerialTraceMsg(msg);
		}
	}

	g_seat_slave_accum += gb_cycles;
	if (g_seat_slave_accum < kSeatSlaveSlice) return;
	const int32_t slice = g_seat_slave_accum;
	g_seat_slave_accum = 0;

	// One pane prediction per master frame, for the sync instrument.
	PaneHistCaptureIfNewFrame();

	// Every seat's SGB answer is the master's, at the master's time: the
	// games run the same code in lockstep, so the joypad rotation the
	// BIOS grants the master (its $6003 mlt bits) is mirrored to the
	// seats before they run each slice. A seat that answered its own
	// detect probe exited the ritual ~16 frames early and its whole
	// session ran that far ahead of the master's.
	{
		const SGB::Emulator::Impl *mi = SGB::Instance().DebugImpl();
		// mlt_players already folds in the $6003 mlt bits (IcdSetMltMode).
		const uint8_t m_eff = mi->icd2.mlt_players ? mi->icd2.mlt_players : 1u;
		if (m_eff != g_seat_mlt_mirror && SGB::SerialTraceEnabled())
		{
			char msg[64];
			snprintf(msg, sizeof msg, "mlt: seats mirror %u players, master f=%u",
			         (unsigned)m_eff, mi->ppu.frame_no);
			SGB::SerialTraceMsg(msg);
		}
		g_seat_mlt_mirror = m_eff;
		for (int k = 0; k < g_split_players - 1 && k < SGB_MAX_LINK_PLAYERS - 1; ++k)
			if (g_split_cores[k])
			{
				// From its own MLT_REQ on a seat answers for itself: a cart that re-runs
				// the SGB check on a button press does it on that player's schedule.
				const auto &si = g_split_cores[k]->DebugImpl()->icd2;
				const uint32_t fresh = si.packets_received - g_seat_mlt_pkts[k];
				g_seat_mlt_pkts[k] = si.packets_received;
				for (uint32_t j = 0; j < fresh && j < si.last_cmd_ids_len; ++j)
					if (si.last_cmd_ids[si.last_cmd_ids_len - 1 - j] == 0x11) g_seat_own_mlt[k] = true;
				if (g_seat_own_mlt[k] && !SeatOwnModel(k)) continue;
				// A seat on its own Game Boy Model is not on a Super Game Boy
				// at all: no rotation to mirror, and forcing one would rotate
				// a pad its game never asked to be rotated.
				SGB::IcdSetMltMode(g_split_cores[k]->DebugImpl()->icd2,
				                   SeatOwnModel(k) ? 0 : static_cast<uint8_t>(m_eff - 1));
			}
	}

	// The seats catch up the slice the master just ran, on the master's clock.
	const SGB::Emulator::Impl *mimpl = SGB::Instance().DebugImpl();
	SGB::SerialSplitSetClock(&mimpl->mem, 0, 0);
	for (int k = 0; k < g_split_players - 1 && k < SGB_MAX_LINK_PLAYERS - 1; ++k)
	{
		SGB::Emulator *core = g_split_cores[k].get();
		if (!core || !core->DebugImpl()->has_rom) continue;
		if (SeatOwnModel(k)) continue;   // its own console: the scanline clock steps it
		if (held) continue;              // mirrors the master: waits for it
		SGB::SerialSetTraceSeat(k + 1);
		// Released in step with the master; consoles never are (Renju Club).
		SplitHeadStart(core, k + 1);
		if (SplitSeatWaits(k, slice)) continue;
		SGB::SerialSplitSetClock(&core->DebugImpl()->mem, core->DebugImpl()->run_target,
		                         mimpl->run_target - slice);
		core->RunCycles(S9xSGBSplitSeatCycles(k + 2, slice));
		if (SplitSnapIfReady(core, k + 1))
			PhaseProbe(k + 1, core->DebugImpl()->ppu.framebuffer);
	}
	SGB::SerialSetTraceSeat(-1);
}

void S9xSGBTickSnes(int snes_master_cycles)
{
	if (snes_master_cycles <= 0) return;

	// Clock ratio depends on RunMode:
	//   SGB1: GB clock = SNES master / 5 (≈ 4.295 MHz, slightly faster
	//                    than DMG — matches the ICD2 cart's wiring).
	//   SGB2: GB clock = real DMG clock (4.194 MHz). The SNES still
	//                    runs at 21.477 MHz, so the ratio is ~5.121,
	//                    NOT 5. Using /5 in SGB2 mode makes the GB run
	//                    2.4% too fast; over a frame that's ~6 scan-
	//                    lines of drift, which desyncs the BIOS's
	//                    bank-read timing against our slice writes
	//                    and produces visible vertical row drift.
	//   DMG:  same as SGB2 — real GB clock.
	int32_t gb_cycles;
	const SGB::RunMode mode = SGB::Instance().GetRunMode();
	if (mode == SGB::RunMode::SGB)
	{
		// Exact: subtracting gb_cycles*5 reverses accum/5 with no remainder.
		g_snes_cycle_accum += snes_master_cycles;
		gb_cycles = g_snes_cycle_accum / 5;
		if (gb_cycles > 0)
		{
			g_snes_cycle_accum -= gb_cycles * 5;
			if (g_seat_machine) { g_gb_debt += gb_cycles; return; }   // paid by the slice driver
			SGB::Instance().RunCycles(gb_cycles);
			SplitRunSeatsSlaved(gb_cycles);
		}
	}
	else
	{
		// 64-bit to avoid overflow; the clock must match what
		// ApuSetClockHz was given for this run mode or the pitch drifts.
		// Accumulate pre-multiplied by it so the remainder carries exactly.
		constexpr int64_t gb_hz = 4194304;
		g_snes_scaled_accum += static_cast<int64_t>(snes_master_cycles) * gb_hz;
		gb_cycles = static_cast<int32_t>(g_snes_scaled_accum / 21477272);
		if (gb_cycles > 0)
		{
			g_snes_scaled_accum -= static_cast<int64_t>(gb_cycles) * 21477272;
			g_gb_cycle_meter += (uint64_t)gb_cycles;
			if (g_seat_machine) { g_gb_debt += gb_cycles; return; }   // paid by the slice driver
			SGB::Instance().RunCycles(gb_cycles);
			SplitRunSeatsSlaved(gb_cycles);
		}
	}
}

void S9xSGBSplitSetYield(S9xSGBSplitYieldFn fn, int every_gb_cycles)
{
	g_split_yield       = fn;
	g_split_yield_every = every_gb_cycles > 0 ? every_gb_cycles : 456;
	g_split_yield_accum = 0;
}

void S9xSGBSetSeatMachine(bool seat)            { g_seat_machine = seat; }
bool S9xSGBIsSeatMachine(void)                  { return g_seat_machine; }

bool SGB::LinkCartPatchesWanted()
{
	return g_seat_machine || g_split_players >= 2 || SGB::SerialLinkIsEnabled();
}
void S9xSGBMachineRunUntilLines(int64_t lines)  { g_snes_slice_target = lines; }
int64_t S9xSGBMachineLines(void)                { return g_snes_line_counter; }
int64_t S9xSGBMachineGbCycles(void)
{
	return SGB::Instance().DebugImpl()->cpu.State().t_cycles;
}

// The cable's dose. Short of debt (the SNES is behind), pay what there is;
// the SNES's line target makes it up next slice. The debt is bounded by the
// same target from the other side.
void S9xSGBMachinePayGb(int gb_cycles)
{
	if (!g_seat_machine || gb_cycles <= 0) return;
	int64_t run = g_gb_debt < gb_cycles ? g_gb_debt : gb_cycles;
	if (run <= 0) return;
	g_gb_debt -= run;
	// Like a seat's slice, the dose covers the master's span from its yield.
	SGB::Emulator::Impl *im = SGB::Instance().DebugImpl();
	SGB::SerialSplitSetClock(&im->mem, im->run_target, SGB::SerialSplitYieldCommon());
	SGB::Instance().RunCycles(static_cast<int32_t>(run));
}

// One SNES scanline of this machine, gated on nothing. The engine's yield is
// fed the line's worth of the master's Game Boy cycles (1364 master cycles at
// the Game Boy's clock), so seat machines pace the cable through the splash.
// Own-model split seats in a BIOS-mode session: a separate console beside
// the Super Game Boy, stepped from this clock - the only one that runs while
// the BIOS holds its own Game Boy - in the split engine's 456-cycle slices.
static S9X_MACHINE int32_t g_own_seat_accum = 0;

static void SplitStepOwnSeats(int gb_cycles)
{
	if (g_seat_machine || g_split_players < 2) return;
	g_own_seat_accum += gb_cycles;
	if (g_own_seat_accum < kSeatSlaveSlice) return;
	const int32_t slice = g_own_seat_accum;
	g_own_seat_accum = 0;
	const SGB::Emulator::Impl *mimpl = SGB::Instance().DebugImpl();
	SGB::SerialSplitSetClock(&mimpl->mem, 0, 0);
	for (int k = 0; k < g_split_players - 1 && k < SGB_MAX_LINK_PLAYERS - 1; ++k)
	{
		SGB::Emulator *core = g_split_cores[k].get();
		if (!core || !SeatOwnModel(k) || !core->DebugImpl()->has_rom) continue;
		SGB::SerialSetTraceSeat(k + 1);
		SGB::SerialSplitSetClock(&core->DebugImpl()->mem, core->DebugImpl()->run_target,
		                         mimpl->run_target - slice);
		core->RunCycles(S9xSGBSplitSeatCycles(k + 2, slice));
		SplitSnapIfReady(core, k + 1);
	}
	SGB::SerialSetTraceSeat(-1);
}

void S9xSGBOnSnesScanline(void)
{
	++g_snes_line_counter;
	SliceCheck();
	const bool sgb1 = SGB::Instance().GetRunMode() == SGB::RunMode::SGB;
	const int  gb   = sgb1 ? 273 : 266;
	SplitStepOwnSeats(gb);
	SplitYield(gb);
}

void S9xSGBResetSyncAnchor(int32_t cpu_cycles)
{
	g_sync_anchor = cpu_cycles;
}

void S9xSGBSetHMax(int32_t h_max)
{
	if (h_max > 0) g_h_max = h_max;
}

// Called at each H-event wrap (CPU.Cycles -= H_Max) so anchor-relative
// deltas stay continuous even across multi-scanline gaps (DMA bursts);
// the old add-one-H_Max-back guess silently dropped those cycles.
void S9xSGBNotifyScanlineWrap(int32_t h_max)
{
	g_sync_anchor -= h_max;
}

void S9xSGBSyncToSnesCycle(int32_t cpu_cycles)
{
	int32_t delta = cpu_cycles - g_sync_anchor;
	if (delta < 0) delta = 0;   // defensive: anchor reset races only
	g_sync_anchor = cpu_cycles;
	if (delta > 0) g_snes_cycle_meter += (uint64_t)delta;
	// GB is held in reset (control bit 7 = 0) — advance the anchor but
	// do NOT step the GB core. Otherwise a BIOS write of $6003=$01
	// (reset line held low) still lets the GB progress, which breaks
	// the "toggle reset to re-boot GB" pattern the SGB BIOS uses after
	// the splash animation. Match bsnes: GB thread only runs while
	// r6003.d7 is 1.
	// Overclock lines past V_Max (OverclockMode 4) are CPU-only: the GB waits too.
	if (!S9xSGBBIOSGBIsReleased() || CPU.V_Counter >= Timings.V_Max) return;
	if (delta > 0) S9xSGBTickSnes(delta);
}

void S9xSGBOnPpuHBlank(void) { SGB::ActiveEmulator().OnPpuHBlank(); }
void S9xSGBOnPpuVBlank(void) { SGB::ActiveEmulator().OnPpuVBlank(); }
uint32_t S9xSGBGetGBFrameCount(void) { return SGB::g_gb_vblank_count; }

void     S9xSGBRumbleFrame(void) { SGB::Instance().RumbleFrame(); }
unsigned S9xSGBGetRumble(void)   { return SGB::Instance().Rumble(); }

uint32_t S9xSGBGetPacketCount(void) { return SGB::Instance().GetPacketCount(); }
const uint8_t *S9xSGBGetGBLayerMask(void) { return SGB::Instance().GBLayerMask(); }
bool S9xSGBScreenTransparentAt(int x, int y) { return SGB::Instance().ShotTransparentAt(x, y); }
bool S9xSGBScreenHasTransparency(void) { return SGB::Instance().ShotHasTransparency(); }
void S9xSGBApplyAutoBlend(void) { SGB::Instance().ApplyAutoBlend(); }
bool S9xSGBIsCgb(void) { return SGB::Instance().IsCgb(); }
bool S9xSGBIsCgbRender(void) { return SGB::Instance().IsCgbRender(); }
const uint16_t *S9xSGBGetCgbColorFB(void) { return SGB::Instance().CgbColorFB(); }
void S9xSGBSetCgbOverride(int mode) { SGB::Instance().SetCgbOverride(mode); }
void S9xSGBSetSgbc(bool enabled) { SGB::Instance().SetSgbc(enabled); }
bool S9xSGBSgbcActive(void) { return SGB::Instance().Sgbc(); }
void S9xSGBPrepareSgbcCart(void) { SGB::Instance().PrepareSgbcCart(); }
const char *S9xSGBSgbcPatchName(void) { return SGB::Instance().SgbcPatchName(); }
void S9xSGBPrepareBiosCart(void) { SGB::Instance().PrepareBiosCart(); }
const char *S9xSGBSgbPatchName(void) { return SGB::Instance().SgbPatchName(); }
void S9xSGBSetSgbcTable(bool enabled) { SGB::Instance().SetSgbcTable(enabled); }

void S9xSGBOverlayCgbScreen(uint16_t *dest, uint32_t pitch_pixels)
{
	SGB::Instance().OverlayCgbScreen(dest, pitch_pixels);
}

void S9xSGBOverlayBiosMask(uint16_t *dest, uint32_t pitch_pixels)
{
	SGB::Instance().OverlayBiosMask(dest, pitch_pixels);
}

void S9xSGBOverlayForcedBackdrop(uint16_t *dest, uint32_t pitch_pixels)
{
	SGB::Instance().OverlayForcedBackdrop(dest, pitch_pixels);
}

bool S9xSGBGetCartFlags(unsigned char *cgb_flag, unsigned char *sgb_flag)
{
	return SGB::Instance().CartFlags(static_cast<uint8_t *>(cgb_flag),
	                                 static_cast<uint8_t *>(sgb_flag));
}
const uint8_t  *S9xSGBGetVRAM(void)           { return SGB::Instance().DebugVRAM(); }
const uint8_t  *S9xSGBGetOAM(void)            { return SGB::Instance().DebugOAM(); }
const uint8_t  *S9xSGBGetCgbBgPal(void)       { return SGB::Instance().DebugCgbBgPal(); }
const uint8_t  *S9xSGBGetCgbObjPal(void)      { return SGB::Instance().DebugCgbObjPal(); }
const uint16_t *S9xSGBGetActivePalettes(void) { return SGB::Instance().DebugSgbActivePalettes(); }
const uint8_t  *S9xSGBGetAttrMap(void)        { return SGB::Instance().DebugSgbAttrMap(); }
void S9xSGBGetPpuRegs(SgbPpuRegs *out)
{
	if (!out) return;
	uint8_t r[12];
	SGB::Instance().DebugGetPpuRegs(r);
	out->lcdc = r[0]; out->stat = r[1]; out->scy  = r[2];  out->scx  = r[3];
	out->ly   = r[4]; out->lyc  = r[5]; out->bgp  = r[6];  out->obp0 = r[7];
	out->obp1 = r[8]; out->wy   = r[9]; out->wx   = r[10]; out->vbk  = r[11];
}
void S9xSGBSetLayerEnabled(int layer, bool enabled) { SGB::Instance().SetLayerEnabled(layer, enabled); }
void S9xSGBSetNoSpriteLimit(bool enabled) { SGB::Instance().SetNoSpriteLimit(enabled); }
bool S9xSGBGetLayerEnabled(int layer) { return SGB::Instance().GetLayerEnabled(layer); }
void S9xSGBCaptureScanline(const unsigned char *pixels)
{
	SGB::ActiveEmulator().CaptureScanline(static_cast<const uint8_t *>(pixels));
}
void S9xSGBSetJoypad(uint16_t m)    { SGB::Instance().SetJoypad(m); }
void S9xSGBOnJoyserWrite(uint8_t v) { SGB::ActiveEmulator().OnJoyserWrite(v); }

static unsigned g_tilt_dirs    = 0;
static int      g_tilt_percent = 100;                   // the keys' sensitivity
static int      g_tilt_apercent = 100;                  // the stick's or the accelerometer's
static int      g_tilt_source  = S9X_GB_TILT_SRC_KEYS;
static float    g_tilt_ax = 0.0f, g_tilt_ay = 0.0f;   // the stick's or the accelerometer's reading
static float    g_tilt_x = 0.0f, g_tilt_y = 0.0f;       // where the keys hold the console, slewed
static float    g_tilt_sent_y  = 0.0f;                  // the last y sent, flip aside
static int      g_tilt_flip = 0;                       // 1 = flick due, 2 = lifted, the drop comes next

void S9xSGBSetTiltKeys(unsigned dirs, int percent)
{
	g_tilt_dirs    = dirs;
	g_tilt_percent = percent;
}

void S9xSGBSetTiltAnalog(int source, float x, float y, int percent)
{
	g_tilt_source   = source;
	g_tilt_ax       = x;
	g_tilt_ay       = y;
	g_tilt_apercent = percent;
}

void S9xSGBTiltTarget(unsigned dirs, int key_percent, int source, float ax, float ay, int analog_percent, float *x, float *y)
{
	const float a = analog_percent / 100.0f;
	float tx = 0.0f, ty = 0.0f;
	if (source == S9X_GB_TILT_SRC_MOTION)
	{
		tx = ax * a;
		ty = ay * a;
	}
	else
	{
		const float k = key_percent / 100.0f;
		tx = ((dirs & S9X_GB_TILT_LEFT) ? k : 0.0f) - ((dirs & S9X_GB_TILT_RIGHT) ? k : 0.0f);
		ty = ((dirs & S9X_GB_TILT_UP)   ? k : 0.0f) - ((dirs & S9X_GB_TILT_DOWN)  ? k : 0.0f);
		if (source == S9X_GB_TILT_SRC_STICK)
		{
			tx += ax * a;
			ty += ay * a;
		}
	}
	*x = std::min(2.0f, std::max(-2.0f, tx));
	*y = std::min(2.0f, std::max(-2.0f, ty));
}

unsigned S9xSGBTiltSensorWord(float g)
{
	return static_cast<uint16_t>(SGB::Cart::kTiltLevel + SGB::TiltUnits(g));
}

void S9xSGBTiltFlip(void)
{
	g_tilt_flip = 1;   // one frame: Kirby jumps on it and is not carried along
}

// Keys turn the console at up to 0.2 g a frame: under the 0.43 g a frame
// Kirby takes for a flick (its jump), even over a missed frame.
static float TiltSlew(float cur, float target)
{
	constexpr float kStep = 0.2f;
	if (target > cur + kStep) return cur + kStep;
	if (target < cur - kStep) return cur - kStep;
	return target;
}

void S9xSGBTiltFrame(void)
{
	float kx, ky, x, y;
	S9xSGBTiltTarget(g_tilt_dirs, g_tilt_percent, S9X_GB_TILT_SRC_KEYS, 0.0f, 0.0f, 0, &kx, &ky);
	S9xSGBTiltTarget(g_tilt_dirs, g_tilt_percent, g_tilt_source, g_tilt_ax, g_tilt_ay, g_tilt_apercent, &x, &y);
	g_tilt_x = TiltSlew(g_tilt_x, kx);
	g_tilt_y = TiltSlew(g_tilt_y, ky);
	if (g_tilt_source != S9X_GB_TILT_SRC_MOTION)
	{
		// Only the keys' share lags: a stick, like a motion sensor, moves as fast
		// as the hand does, which is what Command Master's shaking counts.
		x += g_tilt_x - kx;
		y += g_tilt_y - ky;
	}
	// Kirby jumps on a fast drop of y, so a stick may lower it only as fast as the keys
	// do; Command Master's shaking needs the stick unslowed.
	SGB::Emulator &emu = SGB::Instance();
	if (g_tilt_source == S9X_GB_TILT_SRC_STICK && y < g_tilt_sent_y && emu.HasROM() &&
	    emu.DebugImpl()->cart.tilt_flick_jump)
		y = TiltSlew(g_tilt_sent_y, y);
	g_tilt_sent_y = y;
	if (g_tilt_flip == 1)
	{
		// The top edge snapped up: a 1 g drop the slew above never makes. Held
		// too far down for it to fit above the sensor's -2 g floor, it lifts first.
		if (y - 1.0f >= -2.0f) { y -= 1.0f; g_tilt_flip = 0; }
		else                   { y = -1.0f; g_tilt_flip = 2; }
	}
	else if (g_tilt_flip == 2)
	{
		y = -2.0f;
		g_tilt_flip = 0;
	}
	SGB::Instance().SetTilt(x, y);
}

void S9xSGBOnJoyserWriteCore(void *core, uint8_t v)
{
	if (core) static_cast<SGB::Emulator *>(core)->OnJoyserWrite(v);
}

void S9xSGBBlitScreen(uint16_t *dest, uint32_t pitch_pixels)
{
	SGB::Instance().BlitScreen(dest, pitch_pixels);
}

void S9xSGBBlitScreenGB(uint16_t *dest, uint32_t pitch_pixels)
{
	SGB::Instance().BlitScreenGB(dest, pitch_pixels);
}

void S9xSGBOverlayBiosBorder(uint16_t *dest, uint32_t pitch_pixels)
{
	SGB::Instance().OverlayBiosBorder(dest, pitch_pixels);
}

void S9xSGBOverlayBootLogo(uint16_t *dest, uint32_t pitch_pixels)
{
	SGB::Instance().OverlayBootLogo(dest, pitch_pixels);
}

int32_t S9xSGBGetSampleCount(void)
{
	// Hand the host whatever the GB APU has produced. S9xMixSamples is
	// already bounded by the host's per-call sample_count request, so no
	// internal cap is needed; capping here just starves hosts whose audio
	// buffer cadence differs from ours.
	return SGB::Instance().GetAudioSamplesAvailable();
}

int32_t S9xSGBDrainSamples(int16_t *dest, int32_t count_int16s, int16_t *speaker_dest)
{
	if (!dest || count_int16s <= 0) return 0;
	const int32_t frames = count_int16s / 2;
	const int32_t got    = SGB::Instance().DrainAudio(dest, frames, speaker_dest);
	return got * 2;
}

void S9xSGBClearSamples(void)
{
	SGB::Instance().ClearAudio();
}

bool S9xSGBSpedUp(void)
{
	return Settings.TurboMode ||
	       Settings.FrameTime < (Settings.PAL ? Settings.FrameTimePAL : Settings.FrameTimeNTSC);
}

// GB host-ring I/O meters (stereo frames), for the viewer's rate line.
void S9xSGBGetAudioRingStats(uint32_t *pushed, uint32_t *dropped, uint32_t *drained)
{
	const SGB::Emulator::Impl *impl = SGB::Instance().DebugImpl();
	if (!impl) return;
	const SGB::Apu &a = impl->apu;
	if (pushed)  *pushed  = a.dbg_ring_pushed;
	if (dropped) *dropped = a.dbg_ring_dropped;
	if (drained) *drained = a.dbg_ring_drained;
}

void S9xSGBSetSoundChannelMask(uint8_t mask)
{
	SGB::ApuSetHostChannelMask(mask);
}

void S9xSGBSetWaveCaptureEnabled(bool enabled)
{
	SGB::ApuSetWaveCaptureEnabled(enabled);
}

int32_t S9xSGBGetChannelWaveform(int32_t channel, int16_t *out, int32_t max_samples)
{
	return SGB::ApuGetChannelWaveform(channel, out, max_samples);
}

int32_t S9xSGBReadChannelWaveformNew(int32_t channel, int *cursor, int16_t *out, int32_t max_samples)
{
	return SGB::ApuReadChannelWaveformNew(channel, cursor, out, max_samples);
}

void S9xSGBSetAudioRate(int32_t rate_hz)
{
	SGB::Instance().SetAudioRate(rate_hz);
}

int32_t S9xSGBGetAudioRate(void)
{
	return SGB::Instance().GetAudioSampleRate();
}

int32_t S9xSGBGetAudioClockHz(void)
{
	return SGB::Instance().GetAudioClockHz();
}

int32_t S9xSGBGetAudioCyclesPerSample(void)
{
	return SGB::Instance().GetAudioCyclesPerSample();
}

int32_t S9xSGBGetAudioCpsRemainderStep(void)
{
	return SGB::Instance().GetAudioCpsRemainderStep();
}

void S9xSGBSetRunMode(uint8_t mode)
{
	SGB::RunMode m;
	switch (mode)
	{
		case 2:  m = SGB::RunMode::SGB2; break;
		case 0:  m = SGB::RunMode::DMG;  break;
		case 1:
		default: m = SGB::RunMode::SGB;  break;
	}
	SGB::Instance().SetRunMode(m);
}

void S9xSGBSetForceModel(unsigned char m)
{
	SGB::Instance().SetForceModel(m);
}

void S9xSGBSetClockMultiplier(float mul)
{
	SGB::Instance().SetClockMultiplier(mul);
}

size_t S9xSGBStateSize(void)
{
	return SGB::Instance().StateSize();
}

void S9xSGBStateSave(uint8_t *buffer)
{
	SGB::Instance().StateSave(buffer);
}

bool S9xSGBStateLoad(const uint8_t *buffer, size_t size)
{
	return SGB::Instance().StateLoad(buffer, size);
}

bool S9xSGBSaveStateToFile(const char *filename)
{
	if (!filename) return false;

	const size_t need = SGB::Instance().StateSize();
	std::vector<uint8_t> buf(need);
	SGB::Instance().StateSave(buf.data());

	FILE *f = fopen(filename, "wb");
	if (!f) return false;
	const size_t w = fwrite(buf.data(), 1, need, f);
	fclose(f);
	return w == need;
}

void S9xSGBGetStatus(char *buf, size_t cap)
{
	SGB::Instance().GetStatus(buf, cap);
}

bool S9xSGBLoadStateFromFile(const char *filename)
{
	if (!filename) return false;

	FILE *f = fopen(filename, "rb");
	if (!f) return false;
	if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
	const long sz = ftell(f);
	if (sz <= 12 || sz > 4 * 1024 * 1024) { fclose(f); return false; }
	fseek(f, 0, SEEK_SET);

	std::vector<uint8_t> buf(static_cast<size_t>(sz));
	const size_t got = fread(buf.data(), 1, static_cast<size_t>(sz), f);
	fclose(f);
	if (got != static_cast<size_t>(sz)) return false;

	return SGB::Instance().StateLoad(buf.data(), buf.size());
}

bool S9xSGBLoadROMBytes(const unsigned char *data, size_t size, const char *path_for_sram)
{
	if (!data || size < 0x150) return false;
	return SGB::Instance().LoadROM(static_cast<const uint8_t *>(data), size, path_for_sram);
}

bool S9xSGBLoadBootROMBytes(const unsigned char *data, size_t size)
{
	return SGB::Instance().LoadBootROM(static_cast<const uint8_t *>(data), size);
}

bool S9xSGBLoadEmbeddedBootROM(unsigned char mode)
{
	const uint8_t *src = (mode == 2) ? SGB::kSgb2BootRom : SGB::kSgbBootRom;
	return SGB::Instance().LoadBootROM(src, 256);
}

void S9xSGBPrimeBIOSHandshake(void)
{
	SGB::Instance().PrimeBIOSHandshake();
}

bool S9xSGBLoadROM(const char *filename)
{
	if (!filename || !*filename) return false;

	FILE *f = fopen(filename, "rb");
	if (!f) return false;

	if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
	const long sz = ftell(f);
	if (sz <= 0 || sz > 16 * 1024 * 1024)   // 16 MB is the MBC5/MBC6 ceiling
	{ fclose(f); return false; }
	fseek(f, 0, SEEK_SET);

	std::vector<uint8_t> buf(static_cast<size_t>(sz));
	const size_t got = fread(buf.data(), 1, static_cast<size_t>(sz), f);
	fclose(f);
	if (got != static_cast<size_t>(sz)) return false;

	return SGB::Instance().LoadROM(buf.data(), buf.size(), filename);
}

// ICD2 bridge — 0x6000-0x7FFF on the SNES side. P2b just stores writes in a
// raw register file and returns them on read. Real semantics (reset gating,
// packet FIFO, joypad multiplex, VRAM readback) land in P2c-P2e.
unsigned char S9xSGBGetICD2(unsigned short addr)
{
	return SGB::Instance().GetICD2(addr);
}

void S9xSGBSetICD2(unsigned char value, unsigned short addr)
{
	SGB::Instance().SetICD2(value, addr);
}

bool S9xSGBBIOSGBIsReleased(void)
{
	return SGB::Instance().IsGBReleased();
}

bool S9xSGBBIOSHandshakePending(void)
{
	return SGB::Instance().IsHandshakePending();
}

bool S9xSGBBootHandoffCaptured(void)
{
	return SGB::Instance().IsBootHandoffCaptured();
}

bool S9xSGBBootSetupComplete(void)
{
	return SGB::Instance().IsBootSetupComplete();
}

bool S9xSGBScreenVisible(void)
{
	return SGB::Instance().IsScreenVisible();
}

bool S9xSGBGetROMBytes(const unsigned char **out_data, size_t *out_size)
{
	const uint8_t *data = SGB::Instance().GetROMData();
	const size_t   size = SGB::Instance().GetROMSize();
	if (!data || size == 0) return false;
	if (out_data) *out_data = data;
	if (out_size) *out_size = size;
	return true;
}

unsigned char S9xSGBPeekRAByte(unsigned int addr)
{
	return SGB::Instance().PeekRAByte(addr);
}

unsigned char S9xSGBCheatRead(unsigned int addr)
{
	return SGB::Instance().CheatRead(addr);
}

void S9xSGBCheatWrite(unsigned int addr, unsigned char value)
{
	SGB::Instance().CheatWrite(addr, value);
}

unsigned char *S9xSGBCheatWRAMPtr(unsigned int *size)
{
	uint32_t n = 0;
	unsigned char *p = SGB::Instance().CheatWRAM(&n);
	*size = n;
	return p;
}

unsigned char *S9xSGBCheatSRAMPtr(unsigned int *size)
{
	uint32_t n = 0;
	unsigned char *p = SGB::Instance().CheatSRAM(&n);
	*size = n;
	return p;
}

unsigned char *S9xSGBCheatHRAMPtr(unsigned int *size)
{
	uint32_t n = 0;
	unsigned char *p = SGB::Instance().CheatHRAM(&n);
	*size = n;
	return p;
}

const unsigned char *S9xSGBCheatROMPtr(unsigned int *size)
{
	uint32_t n = 0;
	const unsigned char *p = SGB::Instance().CheatROM(&n);
	*size = n;
	return p;
}
