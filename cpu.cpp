/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "snes9x.h"
#include "memmap.h"
#include "cartprot.h"
#include "dma.h"
#include "apu/apu.h"
#include "fxemu.h"
#include "sdd1.h"
#include "srtc.h"
#include "snapshot.h"
#include "cheats.h"
#include "sgb/sgb.h"
#include "voicekun.h"
#include "sfcbox.h"
#include "superdisc.h"
#include "rp2040cart.h"
#include "nss.h"
#ifdef DEBUGGER
#include "debug.h"
#endif

static void S9xResetCPU (void);
static void S9xSoftResetCPU (void);


static void S9xResetCPU (void)
{
	S9xSoftResetCPU();
	Registers.SL = 0xff;
	Registers.P.W = 0;
	Registers.A.W = 0;
	Registers.X.W = 0;
	Registers.Y.W = 0;
	SetFlags(MemoryFlag | IndexFlag | IRQ | Emulation);
	ClearFlags(Decimal);
}

static void S9xSoftResetCPU (void)
{
	CPU.Cycles = 170; // The reset vector read below adds 16: first opcode fetch at 186, as Mesen.
	CPU.PrevCycles = CPU.Cycles;
	CPU.LastBusStart = CPU.Cycles;
	CPU.LastRunStart = CPU.Cycles - 1;
	CPU.HDMAEdge = 0;
	CPU.HDMAENDeferred = FALSE;
	CPU.IRQDeferOne = FALSE;
	Timings.FrameInterlace = FALSE;
	CPU.V_Counter = 0;
	CPU.Flags = CPU.Flags & (DEBUG_MODE_FLAG | TRACE_FLAG);
	CPU.PCBase = NULL;
	CPU.NMIPending = FALSE;
	CPU.IRQLine = FALSE;
	CPU.IRQTransition = FALSE;
	CPU.IRQExternal = FALSE;
	CPU.MemSpeed = SLOW_ONE_CYCLE;
	CPU.MemSpeedx2 = SLOW_ONE_CYCLE * 2;
	CPU.FastROMSpeed = SLOW_ONE_CYCLE; // Now unused
	CPU.InDMA = FALSE;
	CPU.InHDMA = FALSE;
	CPU.InDMAorHDMA = FALSE;
	CPU.InWRAMDMAorHDMA = FALSE;
	CPU.HDMARanInDMA = 0;
	CPU.CurrentDMAorHDMAChannel = -1;
	CPU.WhichEvent = HC_RENDER_EVENT;
	CPU.NextEvent  = Timings.RenderPos;
	S9xUpdateFastBusEnd();
	CPU.WaitingForInterrupt = FALSE;
	CPU.AutoSaveTimer = 0;
	CPU.SRAMModified = FALSE;

	Registers.PBPC = 0;
	Registers.PB = 0;
	Registers.PCw = S9xGetWord(0xfffc);
	OpenBus = Registers.PCh;
	Registers.D.W = 0;
	Registers.DB = 0;
	Registers.SH = 1;
	Registers.SL -= 3;
	Registers.XH = 0;
	Registers.YH = 0;

	ICPU.ShiftedPB = 0;
	ICPU.ShiftedDB = 0;
	SetFlags(MemoryFlag | IndexFlag | IRQ | Emulation);
	ClearFlags(Decimal);

	Timings.H_Max = Timings.H_Max_Master;
	Timings.V_Max = Timings.V_Max_Master;
	Timings.NMITriggerPos = 0xffff;
	Timings.NextIRQTimer = 0x0fffffff;
	Timings.IRQFlagChanging = IRQ_NONE;

	if (Model->_5A22 == 2)
		Timings.WRAMRefreshPos = SNES_WRAM_REFRESH_HC_v2;
	else
		Timings.WRAMRefreshPos = SNES_WRAM_REFRESH_HC_v1;

	S9xSetPCBase(Registers.PBPC);

	ICPU.S9xOpcodes = S9xOpcodesE1;
	ICPU.S9xOpLengths = S9xOpLengthsM1X1;

	S9xUnpackStatus();
}

void S9xReset (void)
{
	// BIOS-less GB/GBC: same crash protection as S9xSoftReset — the
	// SNES is dormant, running the full SNES reset chain triggers a
	// stale-state SPC DSP synthesis pass that crashes. Cold-reset the
	// GB core and bail out.
	if (Settings.SuperGameBoy && !Settings.SGB_BIOSModeActive)
	{
		S9xSGBReset();
		S9xInitCheatData();
		return;
	}

	S9xResetSaveTimer(FALSE);

	memset(Memory.RAM, SNESGameFixes.RAMInitialValue, sizeof(Memory.RAM));
	memset(Memory.VRAM, 0x00, sizeof(Memory.VRAM));
	memset(Memory.FillRAM, 0, 0x8000);

	S9xResetBSX();
	if (PF94.active)
	{
		S9xPF94LoadGames();
		S9xPF94Reset();
	}
	S9xCartProtReset();
	S9xResetCPU();
	S9xResetPPU();
	S9xResetDMA();
	S9xResetAPU();
    S9xResetMSU();
	S9xVoiceKunStop();

	if (Settings.DSP)
		S9xResetDSP();
	if (Settings.SuperFX)
		S9xResetSuperFX();
	if (Settings.SA1)
		S9xSA1Init();
	if (Settings.SDD1)
		S9xResetSDD1();
	if (Settings.SPC7110)
		S9xResetSPC7110();
	if (Settings.C4)
		S9xInitC4();
	if (Settings.OBC1)
		S9xResetOBC1();
	if (Settings.SRTC)
		S9xResetSRTC();
	if (Settings.MSU1)
		S9xMSU1Init();

	// SGB / GB / GBC: cold-reset the GB core on a hard reset. In BIOS mode
	// (SGB_BIOSModeActive) this clears the handshake cache so the next
	// $6003 release re-runs the boot ROM and replays the splash. In
	// BIOS-less mode (SuperGameBoy) the SNES side is being reset around
	// us — leaving the GB CPU/PPU/APU in mid-game state would make them
	// run against a freshly-reset SNES with mismatched expectations,
	// which crashes the emulator. Resetting the GB core too restarts
	// the game cleanly.
	if (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive)
		S9xSGBReset();

	// SFC-Box: a hard reset power-cycles the supervisor board too; the
	// freshly-reset KROM immediately holds the SNES until it's ready.
	if (Settings.SFCBox)
		S9xSFCBoxPowerOn();

	// NSS: the same, and the game stays in reset until a coin buys it.
	// A soft reset is the supervisor's own doing, so it never comes here.
	if (Settings.NSS)
		S9xNSSPowerOn();

	// Super Disc: the CD unit resets with the console and re-reads the TOC.
	if (Settings.SuperDisc)
		S9xSuperDiscPowerOn();

	if (Settings.RP2040Cart)
		S9xRP2040CartPowerOn();

	S9xInitCheatData();
}

static uint8  *sgb_softreset_state       = NULL;
static uint32  sgb_softreset_state_size  = 0;
static bool8   sgb_softreset_state_valid = FALSE;

// The seats ride alongside: they are not in snes9x's freeze, and restoring
// without them leaves every seat at the cart while the master resumes
// mid-game. Zero size means the checkpoint was taken outside a link session.
static uint8  *sgb_softreset_seats       = NULL;
static size_t  sgb_softreset_seats_cap   = 0;
static size_t  sgb_softreset_seats_size  = 0;

void S9xSGBCaptureSoftResetCheckpoint (void)
{
	if (!Settings.SGB_BIOSModeActive)
		return;
	uint32 sz = S9xFreezeSize();
	if (sz == 0)
		return;
	if (sgb_softreset_state_size != sz)
	{
		delete[] sgb_softreset_state;
		sgb_softreset_state      = new uint8[sz];
		sgb_softreset_state_size = sz;
	}
	sgb_softreset_state_valid = S9xFreezeGameMem(sgb_softreset_state, sgb_softreset_state_size);

	sgb_softreset_seats_size = 0;
	if (sgb_softreset_state_valid && S9xSGBSplitCheckpointable())
	{
		const size_t need = S9xSGBSplitStateSize();
		if (need > sgb_softreset_seats_cap)
		{
			delete[] sgb_softreset_seats;
			sgb_softreset_seats     = new uint8[need];
			sgb_softreset_seats_cap = need;
		}
		if (S9xSGBSplitStateSave(sgb_softreset_seats, sgb_softreset_seats_cap))
			sgb_softreset_seats_size = need;
	}
}

void S9xSGBInvalidateSoftResetCheckpoint (void)
{
	sgb_softreset_state_valid = FALSE;
}

static bool8 S9xSGBRestoreSoftResetCheckpoint (void)
{
	if (!sgb_softreset_state_valid)
		return FALSE;

	// Decided before the unfreeze, because the unfreeze cold-resets every
	// seat and there is no way back from that: a link session whose seats
	// are not in this checkpoint has to power-cycle instead of restoring
	// the master alone and leaving the seats behind it.
	if (S9xSGBSplitActive() && sgb_softreset_seats_size == 0)
		return FALSE;

	size_t  sram_size = S9xSGBGetSRAMSize();
	uint8  *sram_copy = NULL;
	if (sram_size > 0)
	{
		uint8 *live = S9xSGBGetSRAM();
		if (live)
		{
			sram_copy = new uint8[sram_size];
			memcpy(sram_copy, live, sram_size);
		}
	}

	int result = S9xUnfreezeGameMem(sgb_softreset_state, sgb_softreset_state_size);

	if (sram_copy)
	{
		uint8 *live = S9xSGBGetSRAM();
		if (result == SUCCESS && live && S9xSGBGetSRAMSize() == sram_size)
			memcpy(live, sram_copy, sram_size);
		delete[] sram_copy;
	}

	// After the unfreeze, so it lands on top of the seats S9xReset just
	// cold-reset. A failure here would leave them at the cart with the
	// master mid-game, so say so and let the caller power-cycle.
	if (result == SUCCESS && S9xSGBSplitActive() && sgb_softreset_seats_size > 0 &&
	    !S9xSGBSplitStateLoad(sgb_softreset_seats, sgb_softreset_seats_size))
		return FALSE;

	return (result == SUCCESS) ? TRUE : FALSE;
}

void S9xSoftReset (void)
{
	// SGB BIOS mode: warm-restart only from the settled checkpoint;
	// anything earlier must power-cycle or the BIOS wedges mid-splash.
	if (Settings.SGB_BIOSModeActive)
	{
		if (S9xSGBRestoreSoftResetCheckpoint())
		{
			S9xInitCheatData();
			return;
		}
		S9xReset();
		return;
	}
	if (Settings.SuperGameBoy)
	{
		if (!S9xSGBSoftReset())
		{
			S9xReset();
			return;
		}
		S9xInitCheatData();
		return;
	}

	// SFC-Box: a soft reset restarts the CURRENT GAME — the L+R+Select+
	// Start joypad-combo semantics, where the KROM just pulses the SNES
	// reset line with the mapping intact. The supervisor board keeps
	// running untouched, so the plain SNES-side reset below is exactly
	// right. (A full box restart — the front-panel button — is the hard
	// reset, S9xReset.)

	S9xResetSaveTimer(FALSE);

	memset(Memory.FillRAM, 0, 0x8000);

	if (Settings.BS)
		S9xResetBSX();

	if (PF94.active)
		S9xPF94Reset();

	S9xCartProtReset();
	S9xSoftResetCPU();
	S9xSoftResetPPU();
	S9xResetDMA();
	S9xSoftResetAPU();
    S9xResetMSU();
	S9xVoiceKunStop();

	if (Settings.DSP)
		S9xResetDSP();
	if (Settings.SuperFX)
		S9xResetSuperFX();
	if (Settings.SA1)
		S9xSA1Init();
	if (Settings.SDD1)
		S9xResetSDD1();
	if (Settings.SPC7110)
		S9xResetSPC7110();
	if (Settings.C4)
		S9xInitC4();
	if (Settings.OBC1)
		S9xResetOBC1();
	if (Settings.SRTC)
		S9xResetSRTC();
	if (Settings.MSU1)
		S9xMSU1Init();
	if (Settings.SuperDisc)
		S9xSuperDiscSoftReset();
	if (Settings.RP2040Cart)
		S9xRP2040CartSoftReset();

	S9xInitCheatData();
}
