/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#ifndef _SNES9X_H_
#define _SNES9X_H_

#ifndef VERSION
#define VERSION	"1.63"
#define PATCH_VERSION "33"
#define VERSION_DISPLAY VERSION "." PATCH_VERSION
#endif

#include "port.h"
#include "65c816.h"
#include "messages.h"
#include "widescreen.h"

#ifdef ZLIB
#include <zlib.h>
#define FSTREAM					gzFile
#define READ_FSTREAM(p, l, s)	gzread(s, p, l)
#define WRITE_FSTREAM(p, l, s)	gzwrite(s, p, l)
#define GETS_FSTREAM(p, l, s)	gzgets(s, p, l)
#define GETC_FSTREAM(s)			gzgetc(s)
#define OPEN_FSTREAM(f, m)		gzopen(f, m)
#define REOPEN_FSTREAM(f, m)		gzdopen(f, m)
#define FIND_FSTREAM(f)			gztell(f)
#define REVERT_FSTREAM(s, o, p)	gzseek(s, o, p)
#define CLOSE_FSTREAM(s)			gzclose(s)
#else
#define FSTREAM					FILE *
#define READ_FSTREAM(p, l, s)	fread(p, 1, l, s)
#define WRITE_FSTREAM(p, l, s)	fwrite(p, 1, l, s)
#define GETS_FSTREAM(p, l, s)	fgets(p, l, s)
#define GETC_FSTREAM(s)			fgetc(s)
#define OPEN_FSTREAM(f, m)		fopen(f, m)
#define REOPEN_FSTREAM(f, m)		fdopen(f, m)
#define FIND_FSTREAM(s)			ftell(s)
#define REVERT_FSTREAM(s, o, p)	fseek(s, o, p)
#define CLOSE_FSTREAM(s)			fclose(s)
#endif

#include "stream.h"

#define STREAM					Stream *
#define READ_STREAM(p, l, s)	s->read(p,l)
#define WRITE_STREAM(p, l, s)	s->write(p,l)
#define GETS_STREAM(p, l, s)	s->gets(p,l)
#define GETC_STREAM(s)			s->get_char()
#define OPEN_STREAM(f, m)		openStreamFromFSTREAM(f, m)
#define REOPEN_STREAM(f, m)		reopenStreamFromFd(f, m)
#define FIND_STREAM(s)			s->pos()
#define REVERT_STREAM(s, o, p)	s->revert(p, o)
#define CLOSE_STREAM(s)			s->closeStream()

#define SNES_WIDTH					256
#define SNES_HEIGHT					224
#define SNES_HEIGHT_EXTENDED		239
// Widescreen renders further left and right than the SNES ever scanned out,
// so every buffer sized off MAX_SNES_WIDTH has to hold the widest picture the
// renderer can produce: the extension on both sides, doubled for hires.
#define MAX_WS_EXTENT				128
#define MAX_SNES_WIDTH				((SNES_WIDTH + 2 * MAX_WS_EXTENT) * 2)
#define MAX_SNES_HEIGHT				(SNES_HEIGHT_EXTENDED * 2)

#define	NTSC_MASTER_CLOCK			21477272.727272 // 21477272 + 8/11 exact
#define	PAL_MASTER_CLOCK			21281370.0
#define NTSC_PROGRESSIVE_FRAME_RATE	60.09881389744051
#define NTSC_INTERLACED_FRAME_RATE	59.94005994
#define PAL_PROGRESSIVE_FRAME_RATE	50.006977968


#define SNES_MAX_NTSC_VCOUNTER		262
#define SNES_MAX_PAL_VCOUNTER		312
#define SNES_HCOUNTER_MAX			341

#ifndef ALLOW_CPU_OVERCLOCK
#define ONE_CYCLE					6
#define SLOW_ONE_CYCLE				8
#define TWO_CYCLES					12
#else
#define ONE_CYCLE      (Settings.OneClockCycle)
#define SLOW_ONE_CYCLE (Settings.OneSlowClockCycle)
#define TWO_CYCLES     (Settings.TwoClockCycles)
#endif
#define	ONE_DOT_CYCLE				4

#define SNES_CYCLES_PER_SCANLINE	(SNES_HCOUNTER_MAX * ONE_DOT_CYCLE)
#define SNES_SCANLINE_TIME			(SNES_CYCLES_PER_SCANLINE / NTSC_MASTER_CLOCK)

#define SNES_WRAM_REFRESH_HC_v1		530
#define SNES_WRAM_REFRESH_HC_v2		538
#define SNES_WRAM_REFRESH_CYCLES	40

#define SNES_HBLANK_START_HC		1096					// H=274
#define	SNES_HDMA_START_HC			1104					// bsnes: HDMA triggers at H=1104
#define	SNES_HBLANK_END_HC			4						// H=1
#define	SNES_HDMA_INIT_HC			20						// FIXME: not true
#define	SNES_RENDER_START_HC		(128 * ONE_DOT_CYCLE)	// FIXME: Snes9x renders a line at a time.
// HTIME*4+14 raises /IRQ; the CPU acts on the transition one poll later.
#define SNES_IRQ_TRIGGER_CYCLES		18

#define SNES_TR_MASK		(1 <<  4)
#define SNES_TL_MASK		(1 <<  5)
#define SNES_X_MASK			(1 <<  6)
#define SNES_A_MASK			(1 <<  7)
#define SNES_RIGHT_MASK		(1 <<  8)
#define SNES_LEFT_MASK		(1 <<  9)
#define SNES_DOWN_MASK		(1 << 10)
#define SNES_UP_MASK		(1 << 11)
#define SNES_START_MASK		(1 << 12)
#define SNES_SELECT_MASK	(1 << 13)
#define SNES_Y_MASK			(1 << 14)
#define SNES_B_MASK			(1 << 15)

#define DEBUG_MODE_FLAG		(1 <<  0)	// debugger
#define TRACE_FLAG			(1 <<  1)	// debugger
#define SINGLE_STEP_FLAG	(1 <<  2)	// debugger
#define BREAK_FLAG			(1 <<  3)	// debugger
#define SCAN_KEYS_FLAG		(1 <<  4)	// CPU
#define HALTED_FLAG			(1 << 12)	// APU
#define FRAME_ADVANCE_FLAG	(1 <<  9)

#define ROM_NAME_LEN	23
#define AUTO_FRAMERATE	200

struct SCPUState
{
	uint32	Flags;
	int32	Cycles;
	int32	PrevCycles;
	int32	V_Counter;
	uint8	*PCBase;
	bool8	NMIPending;
	bool8	IRQLine;
	bool8	IRQTransition;
	bool8	IRQLastState;
	bool8	IRQExternal;
	int32	IRQPending;
	int32	MemSpeed;
	int32	MemSpeedx2;
	int32	FastROMSpeed;
	bool8	InDMA;
	bool8	InHDMA;
	bool8	InDMAorHDMA;
	bool8	InWRAMDMAorHDMA;
	uint8	HDMARanInDMA;
	int32	CurrentDMAorHDMAChannel;
	uint8	WhichEvent;
	int32	NextEvent;
	bool8	WaitingForInterrupt;
	uint32	AutoSaveTimer;
	bool8	SRAMModified;
	int32	LastBusStart;	// start of the most recent CPU bus cycle
	int32	LastRunStart;	// start of the last unsplit AddCycles run, if after LastBusStart
	int32	LastRunShape;	// that run: n | MemSpeed << 8
	int32	FastBusEnd;		// NextEvent, or INT32_MIN while an HDMA is pending
	int32	HDMAEdge;		// bus cycles left before a triggered HDMA runs
	bool8	IRQDeferOne;	// /IRQ rose during an instruction's last bus cycle
	bool8	HDMAENDeferred;	// a $420C write whose bus cycle holds the HDMA start: applied after it
};

enum
{
	HC_HBLANK_START_EVENT = 1,
	HC_HDMA_START_EVENT   = 2,
	HC_HCOUNTER_MAX_EVENT = 3,
	HC_HDMA_INIT_EVENT    = 4,
	HC_RENDER_EVENT       = 5,
	HC_WRAM_REFRESH_EVENT = 6
};

enum
{
	IRQ_NONE        = 0x0,
	IRQ_SET_FLAG    = 0x1,
	IRQ_CLEAR_FLAG  = 0x2,
	IRQ_TRIGGER_NMI = 0x4
};

struct STimings
{
	int32	H_Max_Master;
	int32	H_Max;
	int32	V_Max_Master;
	int32	V_Max;
	int32	HBlankStart;
	int32	HBlankEnd;
	int32	HDMAInit;
	int32	HDMAStart;
	int32	NMITriggerPos;
	int32	NextIRQTimer;
	int32	IRQTriggerCycles;
	int32	WRAMRefreshPos;
	bool8	FrameInterlace;	// SETINI interlace as latched at V=0; sets frame length and the short line
	int32	RenderPos;
	bool8	InterlaceField;
	int32	DMACPUSync;		// The cycles to synchronize DMA and CPU. Snes9x cannot emulate correctly.
	int32	NMIDMADelay;	// The delay of NMI trigger after DMA transfers. Snes9x cannot emulate correctly.
	int32	IRQFlagChanging;	// This value is just a hack.
	int32	APUSpeedup;
	bool8	APUAllowTimeOverflow;
    int32   GSUCelDelay;
};

// Game Boy frame-blend selection (Settings.GBFrameBlend / GBFrameBlendLayer).
enum GBBlendMode
{
	GB_BLEND_OFF    = 0,
	GB_BLEND_SIMPLE = 1,   // 50/50 of the last two distinct frames
	GB_BLEND_LCD    = 2    // IIR slow-decay, LCD-style ghosting
};

enum GBBlendLayer
{
	GB_BLEND_LAYER_ALL        = 0,
	GB_BLEND_LAYER_BACKGROUND = 1,   // BG tilemap only
	GB_BLEND_LAYER_WINDOW     = 2,   // window layer only
	GB_BLEND_LAYER_SPRITES    = 3    // sprites / OBJ only
};

struct SSettings
{
	bool8	TraceDMA;
	bool8	TraceHDMA;
	bool8	TraceVRAM;
	bool8	TraceUnknownRegisters;
	bool8	TraceDSP;
	bool8	TraceHCEvent;
	bool8	TraceSMP;

	bool8	SuperFX;
	uint8	DSP;
	bool8	SA1;
	bool8	C4;
	bool8	SDD1;
	bool8	SPC7110;
	bool8	SPC7110RTC;
	bool8	OBC1;
	uint8	SETA;
	bool8	SRTC;
	bool8	BS;
	bool8	BSXItself;
	bool8	BSXBootup;
	bool8	SFCBox;              // Super Famicom Box (hotel unit) cart loaded, KROM supervisor active
	bool8	MSU1;
	bool8	VoiceKun;            // Voicer-kun audio CD attached (Sound > Voicer-kun)
	bool8	BarcodeBattler;      // Barcode Battler II linked to port 2 (Input > Barcode Battler II)
	bool8	SuperGameBoy;        // active when a .gb/.gbc ROM is loaded
	uint8	GameBoyRunMode;      // 0=DMG, 1=SGB1, 2=SGB2
	float	GBClockMultiplier;   // 1.0 = real speed; underclock on weak ARM, over on strong hosts
	uint8	GBFrameBlend;        // GB frame-blend mode: 0=off, 1=Simple Blend (50/50), 2=LCD Blend (decay)
	uint8	GBFrameBlendLayer;   // which GB layers to blend: 0=all, 1=background (BG), 2=window, 3=sprites
	bool8	GBFrameBlendAuto;    // auto-pick GBFrameBlend/Layer from a per-title table at GB load (off for unlisted)
	bool8	GBNoSpriteLimit;     // hack: draw every object on a scanline instead of the hardware 10
	bool8	GBVideoCamera;
	uint8	GBVideoCameraIndex;
	bool8	SGB_UseBIOS;         // prefer authentic SGB1/SGB2 BIOS mode when a matching BIOS file is found
	bool8	SGB_BIOSModeActive;  // runtime: the currently-loaded ROM is running on the real SGB BIOS
	char	SGB_BIOSPath[260];   // runtime: absolute path of the BIOS .sfc in use (empty in BIOS-less mode)
	uint8	SGB_BIOSPreference;  // user-selected BIOS mode: 0=No BIOS, 1=SGB1, 2=SGB2 (default 2)
	bool8	GB_BIOSEnabled;      // use dmg_boot.bin / cgb_boot.bin for the power-on logo when running as GB/GBC (default on)
	uint8	GBBootPolicy;        // which console GB content runs on: see S9xGBBootPolicy (default S9X_GBBOOT_AUTO)
	bool8	GB_BIOSActive;       // runtime: the currently-loaded GB/GBC cart is booting through such a boot ROM
	char	GB_BIOSPath[260];    // runtime: absolute path of the GB/GBC boot ROM in use (empty otherwise)
	char	GBRomPath[260];      // runtime: path of the currently-loaded GB/GBC ROM (for BIOS-mode reload)
	uint16	GBLinkPort;          // loopback port for the GB link cable (8765 = BGB's default)
	bool8	GBLinkPeerInstance;  // runtime: launched as the auto-spawned second instance, so never spawns one itself
	uint8	GBLinkPlayerIndex;   // 1..15, fixed for the process; players past the first get their own .sav and save states
	char	GBSramPathOverride[260]; // runtime: battery file picked via File > Load S-RAM Data; saves go back to it. Empty = derive from the player index
	bool8	MouseMaster;
	bool8	SuperScopeMaster;
	bool8	JustifierMaster;
	bool8	MultiPlayer5Master;
	bool8	MacsRifleMaster;

	bool8	ForceLoROM;
	bool8	ForceHiROM;
	bool8	ForceHeader;
	bool8	ForceNoHeader;
	bool8	ForceInterleaved;
	bool8	ForceInterleaved2;
	bool8	ForceInterleaveGD24;
	bool8	ForceNotInterleaved;
	bool8	ForcePAL;
	bool8	ForceNTSC;
	bool8	PAL;
	uint32	FrameTimePAL;
	uint32	FrameTimeNTSC;
	uint32	FrameTime;

	bool8	SoundSync;
	bool8	SixteenBitSound;
	uint32	SoundPlaybackRate;
	uint32	SoundInputRate;
	bool8	Stereo;
	bool8	ReverseStereo;
	bool8	Mute;
	bool8	DynamicRateControl;
	int32	DynamicRateLimit; /* Multiplied by 1000 */
	int32	InterpolationMethod;
	int32	AudioFidelity; /* resampler kernel: 0 = Hermite, 1 = Windowed-Sinc */

	bool8	Transparency;
	uint8	BG_Forced;
	bool8	DisableGraphicWindows;
	uint16  ForcedBackdrop;

	// The user's widescreen settings, the switch over the loaded hack's row;
	// the renderer reads the combination, the global Widescreen.
	struct SWidescreen	Widescreen;

	bool8	DisplayTime;
	bool8	DisplayFrameRate;
	bool8	DisplayFrameNumber;
	bool8	DisplayWatchedAddresses;
	bool8	DisplayPressedKeys;
	bool8	DisplayMovieFrame;
	bool	DisplayIndicators;
	bool8	AutoDisplayMessages;
	uint32	InitialInfoStringTimeout;
	uint16	DisplayColor;
	bool8	BilinearFilter;
	bool	ShowOverscan;

	bool8	Multi;
	char	CartAName[PATH_MAX + 1];
	char	CartBName[PATH_MAX + 1];

	bool8	DisableGameSpecificHacks;
	bool8	BlockInvalidVRAMAccessMaster;
	bool8	BlockInvalidVRAMAccess;
	bool8	BlockInvalidVRAMAccessOverride;
	int32	HDMATimingHack;

	uint32	ForcedPause;   // PAUSE_* bitmask, not a bool — bool8 ran out of bits at 8 reasons
	bool8	Paused;
	bool8	StopEmulation;

	uint32	SkipFrames;
	uint32	TurboSkipFrames;
	uint32	AutoMaxSkipFrames;
	bool8	TurboMode;
	uint32	HighSpeedSeek;
	bool8	FrameAdvance;
	bool8	Rewinding;

	bool8	NetPlay;
	bool8	NetPlayServer;
	char	ServerName[128];
	int		Port;

	bool8	MovieTruncate;
	bool8	MovieNotifyIgnored;
	bool8	WrongMovieStateProtection;
	bool8	DumpStreams;
	int		DumpStreamsMaxFrames;

	bool8	TakeScreenshot;
	int8	StretchScreenshots;
	bool8	SnapshotScreenshots;
	char    InitialSnapshotFilename[PATH_MAX + 1];
	bool8	FastSavestates;

	bool8	ApplyCheats;
	bool8	NoPatch;
	bool8	IgnorePatchChecksum;
	bool8	IsPatched;
	int32	AutoSaveDelay;
	bool8	DontSaveOopsSnapshot;
	bool8	UpAndDown;

    bool8   SeparateEchoBuffer;
	uint32	SuperFXClockMultiplier;
    int OverclockMode;
    int PF94TimerMinutes;
    int PF94TimerDisplay;
    int CC92TimerMinutes;
    int CC92TimerDisplay;
    bool8   SFCBoxOSDBackdrop;
    bool8   SFCBoxOSDEnglish;
	int	OneClockCycle;
	int	OneSlowClockCycle;
	int	TwoClockCycles;
	int	MaxSpriteTilesPerLine;
    bool8   DisableGSUCycleMode;

	int		RunAhead;     // 0 = off, 1-4 = number of frames to run ahead
	bool8	InRunAhead;   // true while emulating a hidden "ahead" frame
	// One switch per screen, since the two model different hardware and a
	// session can move between them: the SNES CRT curve (SGB sessions too,
	// where the SNES draws) and the Game Boy Color LCD panel.
	bool8	ColorCorrection;
	bool8	ColorCorrectionGBC;
	// The four shades a plain Game Boy screen shows, per DMG palette
	// register: background (BGP), sprites 1 (OBP0), sprites 2 (OBP1).
	// 0xRRGGBB, index 0 = lightest. Only a mono Game Boy picture uses
	// them: SGB sessions and CGB output carry their own colors.
	uint32	GBPalette[3][4];
	bool8	AdjustmentsEnabled;
	int		Gamma;       // signed: -100..+100, 0 = no change
	int		Contrast;    // signed: -100..+100, 0 = no change
	int		Saturation;  // signed: -100..+100, 0 = no change
	bool8	GBSuppressNRxGlitches; // Game Boy: an NRx2 rewrite on a live channel never raises its volume (hides the zombie-mode click; off = exact hardware)
	bool8	CartProtection; // unlicensed cart security chip present (set by the loader, not by config)
	bool8	NSS;            // Nintendo Super System cart loaded, Z80 supervisor active
	uint32	NSSDipSwitches; // the cartridge DIP block the game reads at $4100 (low 8 bits)
	bool8	NSSJoypadWatchdog; // let the supervisor drop a game that stops polling the pads
	bool8	SuperDisc;      // Super Disc BIOS cart loaded, CD-ROM unit at $21E0-$21E5
	uint32	SFCBoxKeyswitch; // SFC-Box keyswitch at power-on, as SFCBox.Keyswitch (1 = ON); ports must seed it
	bool8	RP2040Cart;     // RP2040 game cart (Xeno Crisis) with its firmware loaded, streaming through $3000
	uint32	SFCBoxKROMVersion; // SFC-Box supervisor BIOS: 1 = KROM 1.00, 2 = KROM 2.00 (when the KROM file holds it); ports must seed it
	bool8	BilinearMode7;  // smooth Mode 7 by blending the 4 texels around each sample point (display only, not hardware)
	// Game Boy MBC3/HuC3/TAMA5 clock: saved in its own .rtc instead of after the RAM
	// in the .sav; and, with the RTC off, GBRTCTime (Unix seconds) stands in
	// for the PC's clock when the clock is saved and caught up at load.
	bool8	GBRTCSeparate;
	bool8	GBRTCOff;
	uint32	GBRTCTime;
	// A HuC3 clock's block in the save: 0 = 24 bytes (VBA-M), 1 = 17 (BGB), 2 = 136 (mGBA)
	uint8	GBRTCHuC3Format;
	// Game Boy chip revision: CGB 0 = CPU CGB E (default), 1 = CPU CGB C, 2 = CPU CGB D;
	// DMG 0 = automatic (default), 1 = DMG-CPU-08. Takes hold at power-on.
	uint8	GBCgbRevision;
	uint8	GBDmgRevision;
	// Toggle Backdrop's checkerboard step: hidden layers show 8x8 squares that scroll with
	// the layer (SNES: the hidden BG). ForcedBackdrop keeps a colour, the SGB BIOS pane's marker.
	bool8	ForcedBackdropChecker;
	// OverclockMode 4: CPU-only scanlines added after each frame's last line
	int		OverclockExtraScanlines;
	bool8	GBCartSpeaker;  // unused: was the Cartridge Speaker toggle (kept for the struct layout)
};

struct SSNESGameFixes
{
	uint8	SRAMInitialValue;
	uint8	RAMInitialValue;
	uint8	Uniracers;
};

enum
{
	PAUSE_NETPLAY_CONNECT		= (1 << 0),
	PAUSE_TOGGLE_FULL_SCREEN	= (1 << 1),
	PAUSE_EXIT					= (1 << 2),
	PAUSE_MENU					= (1 << 3),
	PAUSE_INACTIVE_WINDOW		= (1 << 4),
	PAUSE_WINDOW_ICONISED		= (1 << 5),
	PAUSE_RESTORE_GUI			= (1 << 6),
	PAUSE_FREEZE_FILE			= (1 << 7),
	PAUSE_SOUND_DIALOG			= (1 << 8),
	PAUSE_LUA_DEBUGGER			= (1 << 9),	// a Lua script is stopped at a breakpoint
	// The linked instance paused, so this one holds with it: a Game Boy
	// that stops answering reads to the other game as an unplugged cable.
	PAUSE_LINK_PEER				= (1 << 10)
};

// The fields of Settings that describe THIS machine - its console and its cart's
// chips - rather than the program. A Super Game Boy seat's process takes the
// master's Settings every turn and keeps its own of these.
#define S9X_MACHINE_SETTINGS(X) \
	X(SuperGameBoy) X(SGB_BIOSModeActive) X(GB_BIOSActive) X(PAL) X(GameBoyRunMode) \
	X(GBClockMultiplier) X(FrameTime) X(SuperFX) X(DSP) X(SA1) X(C4) X(SDD1) X(SPC7110) \
	X(SPC7110RTC) X(OBC1) X(SETA) X(SRTC) X(BS) X(BSXItself) X(BSXBootup) X(SFCBox) X(MSU1) \
	X(CartProtection) X(NSS) X(SuperDisc) X(RP2040Cart) X(IsPatched) X(BlockInvalidVRAMAccess)
struct SMachineState
{
#define S9X_MACHINE_FIELD(f) decltype(SSettings::f) f;
	S9X_MACHINE_SETTINGS(S9X_MACHINE_FIELD)
#undef S9X_MACHINE_FIELD
	char	SGB_BIOSPath[260], GB_BIOSPath[260], GBRomPath[260];
};

void S9xMachineCapture(struct SMachineState *out);       // Settings -> out
void S9xMachineApply(const struct SMachineState *in);    // in -> Settings

void S9xSetPause(uint32);
void S9xClearPause(uint32);
void S9xExit(void);
void S9xMessage(int, int, const char *);

extern struct SSettings			Settings;
extern S9X_MACHINE struct SCPUState			CPU;
extern S9X_MACHINE struct STimings			Timings;
extern struct SSNESGameFixes	SNESGameFixes;
extern char						String[513];

#endif
