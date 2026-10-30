/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#ifndef _BIOSMANAGER_H_
#define _BIOSMANAGER_H_

#include "port.h"
#include <string>
#include <vector>

// User-assigned BIOS file paths, edited through File -> BIOS Manager. A slot's
// path is the only place its loader reads a BIOS from: files can live anywhere
// under any name, and a blank slot means that system runs without one.
enum S9xBiosSlot
{
	S9X_BIOS_GB = 0,        // dmg_boot.bin — Game Boy boot ROM
	S9X_BIOS_GBC,           // cgb_boot.bin — Game Boy Color boot ROM
	S9X_BIOS_SGB1,          // sgb.sfc      — Super Game Boy
	S9X_BIOS_SGB2,          // sgb2.sfc     — Super Game Boy 2
	S9X_BIOS_SGB1_BOOT,     // sgb.boot.rom — Super Game Boy GB-side boot ROM
	S9X_BIOS_SGB2_BOOT,     // sgb2.boot.rom — the SGB2 one
	S9X_BIOS_SFCBOX_KROM,   // KROM1.BIN    — Super Famicom Box supervisor
	S9X_BIOS_SFCBOX_FONT,   // MB90082.BIN  — Super Famicom Box OSD font
	S9X_BIOS_BSX,           // BS-X.bin     — Satellaview
	S9X_BIOS_SUFAMI,        // STBIOS.bin   — Sufami Turbo
	S9X_BIOS_NSS,           // nss-ic14.02.ic14 — Nintendo Super System supervisor
	S9X_BIOS_NSS_FONT,      // m50458_char.bin  — its M50458 OSD charset
	S9X_BIOS_SUPERDISC,     // SDBR_v0.95.sfc   — Super Disc BIOS cartridge
	S9X_BIOS_DSP1,          // dsp1.bin     — DSP-1 firmware (Pilotwings)
	S9X_BIOS_DSP1B,         // dsp1b.bin    — DSP-1B firmware (the other DSP-1 games)
	S9X_BIOS_DSP2,          // dsp2.bin     — DSP-2 firmware
	S9X_BIOS_DSP3,          // dsp3.bin     — DSP-3 firmware
	S9X_BIOS_DSP4,          // dsp4.bin     — DSP-4 firmware
	S9X_BIOS_CX4,           // cx4.bin      — Cx4 data ROM (Mega Man X2 and X3)
	S9X_BIOS_ST010,         // st010.rom    — Seta ST010 firmware (F1 ROC II, Exhaust Heat II)
	S9X_BIOS_ST011,         // st011.rom    — Seta ST011 firmware (Hayazashi Nidan Morita Shougi)
	S9X_BIOS_ST018,         // st018.rom    — Seta ST018 firmware (Hayazashi Nidan Morita Shougi 2)
	S9X_NUM_BIOS_SLOTS
};

struct S9xBiosSlotInfo
{
	const char *key;           // config key under [BIOS]
	const char *label;         // dialog row label
	const char *const *names;  // conventional filenames, NULL-ended; [0] is the dialog hint
	uint32      size;          // expected byte count, 0 = any
	const char *note;          // shown while the slot is empty, NULL if required
	const char *info;          // behind the row's info icon, NULL for none
	const char *const *nointro; // No-Intro dump names this slot takes, NULL-ended; NULL for none
};

#define S9X_BIOS_PATH_MAX 512

// nocash's NSS-TEST.BIN: a hardware test that runs in place of the NSS BIOS.
#define S9X_NSS_NOCASH_TEST_CRC 0x15616021u

const S9xBiosSlotInfo *S9xGetBiosSlotInfo (int slot);

// The info icon's full text: the slot's info plus one line per No-Intro
// dump it takes. Empty when the slot has no info.
std::string S9xBiosSlotInfoText (int slot);

// Empty string when the slot is unassigned. Set with an empty path to clear.
const char *S9xGetBiosPath (int slot);
void        S9xSetBiosPath (int slot, const char *path);

// Raw buffer for config backends that bind a char array (win32 wconfig).
char *S9xGetBiosPathBuffer (int slot);

// How a chip with firmware in its slot runs: the old high-level emulation, the native chip (exact,
// and most need no file), or the slot's firmware. AUTO until one is picked: see S9xChipModeInEffect.
enum S9xChipMode
{
	S9X_CHIP_AUTO = 0,
	S9X_CHIP_HLE,
	S9X_CHIP_NATIVE,
	S9X_CHIP_FIRMWARE
};

// Whether the slot holds a chip's firmware, so has a mode (DSP-1 to DSP-4, Cx4, ST010/011/018).
bool8   S9xBiosSlotHasChipMode (int slot);
// Whether the chip has a native version; without one, Native is not offered.
bool8   S9xBiosSlotHasNative (int slot);
// Whether its native version runs on the slot's dump too, so needs it like Firmware (ST011).
bool8   S9xBiosSlotNativeNeedsFile (int slot);
// Whether its native version reads the slot's dump when there is one (ST011, and the ST018, whose
// native chip has a built-in AI without it).
bool8   S9xBiosSlotNativeUsesFile (int slot);
// Whether `mode` reads the slot's file: Firmware, or Native on a chip that uses it.
bool8   S9xChipModeUsesFile (int slot, int mode);
// Whether `mode` can't run without the slot's file: Firmware, or Native on a chip that needs it.
bool8   S9xChipModeNeedsFile (int slot, int mode);
int     S9xGetChipMode (int slot);
void    S9xSetChipMode (int slot, int mode);
// The mode a load uses: the one picked, or what AUTO comes to (the HLE when a native chip needs a file
// the slot doesn't have). Firmware without a file falls back to the native chip where it has no need of one.
int     S9xChipModeInEffect (int slot);
// A chip row's status for a mode when the slot needs its own words for it; NULL for the usual note.
const char *S9xBiosChipModeNote (int slot, int mode);
// Raw storage for config backends (win32 wconfig): a uint32 per slot.
uint32 *S9xGetChipModeBuffer (int slot);

// The BIOS Manager's sidebar, the same in every frontend: a heading per family over its slots.
// A slot may sit under another entry instead (a boot ROM under its Super Game Boy, the DSPs
// under the DSP group); one that isn't listed shows only with its parent (an OSD font with its board).
enum
{
	S9X_BIOS_NUM_FAMILIES = 4,
	S9X_BIOS_GROUP_DSP    = 0,
	S9X_BIOS_GROUP_SETA   = 1,
	S9X_BIOS_NUM_GROUPS   = 2,
	S9X_BIOS_UNDER_GROUP  = 0x100	// a parent of S9X_BIOS_UNDER_GROUP + group is that group
};

struct S9xBiosFamily
{
	const char	*name;
	int			members[12];	// its slots in sidebar order, ended by -1
};

struct S9xBiosNesting
{
	int			parent;	// -1: straight under its family; else a slot, or S9X_BIOS_UNDER_GROUP + group
	bool8		listed;	// FALSE: no entry of its own, shown only with its parent
	const char	*name;	// its entry's name under the parent; NULL for the slot's label
};

const S9xBiosFamily	*S9xGetBiosFamily (int family);
const char			*S9xBiosGroupName (int group);
S9xBiosNesting		S9xGetBiosNesting (int slot);

// The speed chart's figures, per measured scene of a chip's games and per mode in the order
// Legacy (HLE), Native (LLE), Firmware: milliseconds per frame, and millions of host clock
// ticks spent inside the chip. Scripted play on one PC and one build. Below 0: the chip has no such mode.
struct S9xBiosBenchScene
{
	int			slot;
	const char	*scene;
	float		ms[3];
	int			ticks[3];
};

const S9xBiosBenchScene	*S9xGetBiosBench (int *count);
int						S9xBiosBenchScenes (int slot);

// Every slot's path in one string: keep one and compare later to learn
// whether the BIOS Manager changed anything in between.
std::string S9xBiosPathsFingerprint (void);

// Why an assigned path is or isn't loadable, for the dialog's status column.
enum S9xBiosPathStatus
{
	S9X_BIOS_PATH_UNSET = 0,   // no path assigned to this slot
	S9X_BIOS_PATH_MISSING,     // assigned, but nothing readable is there
	S9X_BIOS_PATH_BAD_SIZE,    // readable, but not a size this slot takes
	S9X_BIOS_PATH_BAD_IMAGE,   // right size, but the loader's header check fails
	S9X_BIOS_PATH_OK
};

// Runs the same tests the loader will, so OK means the file will actually be
// used. `detail` (optional) comes back with a short phrase for the dialog:
// on failure why, and on success which revision, where that is worth saying.
S9xBiosPathStatus S9xCheckBiosPath (int slot, std::string *detail = NULL);

// S9xCheckBiosPath for a chip slot in `mode`: in Native, a chip written for one dump (the ST011's)
// takes only that one.
S9xBiosPathStatus S9xCheckChipPath (int slot, int mode, std::string *detail = NULL);
// Whether `image` is the dump the slot's native chip is written for (any, for most).
bool8 S9xBiosNativeDumpOK (int slot, const uint8 *image, uint32 size);
// Why the BIOS Manager can't save `mode` for a slot whose file checks as `status`: a chip that has
// no way to run without its file. Empty when it can.
std::string S9xChipModeSaveError (int slot, int mode, S9xBiosPathStatus status);

// Shorthand for S9xCheckBiosPath(slot) == S9X_BIOS_PATH_OK. Loaders read the
// path themselves and run without a BIOS when it fails, so a bad file is a
// warning, not a block.
bool8 S9xBiosPathUsable (int slot);

// Whether the slot's file (or one member of its .zip) is exactly `size`
// bytes. Reads the zip directory only, so it is cheap enough for menus.
bool8 S9xBiosHasImageOfSize (int slot, uint32 size);

// Assigned path when it is readable, otherwise "". Empty means the loader has
// no BIOS for that slot; nothing else is searched.
std::string S9xResolveBiosPath (int slot);

// Vets one candidate image; return true to accept it. `size` is how much was
// read (capped at max_size), `full_size` the candidate's real length — they
// differ when a caller only wants a header prefix, and a filter that cares
// about exact sizes must test `full_size`. `ctx` is passed through.
typedef bool (*S9xBiosAcceptFn) (const uint8 *data, uint32 size, uint32 full_size,
                                 void *ctx);

// Read a BIOS image into `out`, at most `max_size` bytes. `path` may be a plain
// file or a .zip, in which case its members are inflated in memory and the
// largest accepted one wins. A NULL `accept` takes anything non-empty.
bool8 S9xReadBiosImage (const char *path, std::vector<uint8> &out, uint32 max_size,
                        S9xBiosAcceptFn accept = NULL, void *ctx = NULL);

#endif
