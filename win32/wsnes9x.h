/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

/*****************************************************************************/
/*  Snes9x: Win32                                                            */
/*****************************************************************************/
#if !defined(SNES9X_H_INCLUDED)
#define SNES9X_H_INCLUDED
/*****************************************************************************/

#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#ifndef STRICT
#define STRICT
#endif
#include <windows.h>
#include <windowsx.h>
#include <tchar.h>
#include <ddraw.h>
#include <mmsystem.h>
#ifndef __BORLANDC__

#include <dsound.h>
#endif
#include "rsrc/resource.h"
#include "port.h"

#define COUNT(a) (sizeof (a) / sizeof (a[0]))
#define MAX_AUDIO_NAME_LENGTH 1024

#define MAX_RECENT_GAMES_LIST_SIZE 32
#define MAX_RECENT_HOSTS_LIST_SIZE 16

#define SAVE_SLOTS_PER_BANK 10
#define LAST_SAVE_SLOT_IN_BANK (SAVE_SLOTS_PER_BANK - 1)
#define NUM_SAVE_BANKS 10
#define LAST_SAVE_BANK (NUM_SAVE_BANKS - 1)

#define ID_TRANSLATIONS_BASE 47000
#define MAX_TRANSLATIONS 100

constexpr int ASPECT_WIDTH_4_3 = 256;
constexpr int ASPECT_WIDTH_8_7 = 299;

// Video -> Window Size offers 1x..10x, on consecutive command IDs from
// ID_WINDOW_SIZE_1X.
constexpr unsigned int WINDOW_SIZE_FACTORS = 10;

// Main window class. Distinct from upstream Snes9x so this fork's windows
// can be told apart, including by our own second-instance lookup.
#define SNES9XW_WNDCLASS TEXT("SuperSnes9x: WndClass")

// Marks the instance auto-launched by the Game Boy Link menu.
// "-gblinkpeer=<pid>,<launcher>,<index>,<players>,<model>" carries the
// launcher's process id and player index, this instance's own index, how
// many players the session is for, and the launcher's Game Boy Model (an
// S9xGBBootPolicy value) — the seat boots on the console the master
// picked, whatever the shared config says.
#define GBLINK_PEER_SWITCH TEXT("-gblinkpeer")
#define GBLINK_PEER_SWITCH_A "-gblinkpeer"
#define GBVIEW_SWITCH TEXT("-gbview")
#define GBVIEW_SWITCH_A "-gbview"
// A Super Game Boy seat's own SNES (see GBSeatMachine): -sgbseat <master pid>.<player>
#define GBSEAT_SWITCH_A "-sgbseat"

// The other end this instance talks to directly: the direct-cable
// partner, or the hub host that spawned it.
extern DWORD GBLinkPartnerPid;

// Players on the current session (2..4); on a spawned instance the value
// carried by the launch switch.
extern int GBLinkSessionPlayers;

// Player number of the launching instance, from the launch switch; the
// spawned window tiles itself next to it split-screen style.
extern int GBLinkLauncherIndex;

// Link Current Game runs its players as in-process split screen instead of
// spawned instances. Persisted; consulted at session start.
extern bool GBLinkSplitScreen;

// Game Boy Link > Reset on Link / Reset on Unlink. Persisted.
extern bool GBLinkResetOnLink;
extern bool GBLinkResetOnUnlink;

// Game Boy Link > Power On: 0 seat ahead, 1 master ahead, 2 same time; lead in ms.
// Persisted; GBLinkApplyPowerOn hands them to the core. Leads: 0.1 / 0.2 / 0.5 / 1 s.
extern uint32 GBLinkPowerOnOrder;
extern uint32 GBLinkPowerOnLeadMs;
void GBLinkApplyPowerOn ();
int  GBLinkPowerOnLeadIndex ();
void GBLinkSetPowerOnLead (int index);

// Game Boy Link > Infra-Red / GB KISS: players 1 and 2 face each other's Game Boy
// Color port / HuC1-HuC3 cart LED in any in-process session. Persisted.
extern bool GBLinkInfrared;
extern bool GBMobileAdapter;
extern bool GBLinkGbKiss;
// Input > TV Remote: the maker of the remote (and TV) at player 1's Game Boy Color, -1 none. Persisted.
extern int GBTvRemoteVendor;
// Input > Virtual Pet: the pet at player 1's Game Boy Color (S9X_IRPET_*, S9X_IRPET_AUTO or -1)
// and what it sends: Pikachu 2 watts, Pocket Sakura points and total steps. Persisted.
extern int GBIrPet, GBIrPetWatts, GBIrPetPoints, GBIrPetSteps;

// True in a Super Game Boy seat's own process (see GBSeatMachine): the frame
// hooks the core calls from S9xMainLoop - blit, pacing, SRAM autosave -
// belong to the master and do nothing here.
extern bool S9xMachineIsSeat;

// The user's own Game Boy Model, captured before a launch switch
// overrides it; the config file keeps this, not the session's value.
extern int GBLinkUserModel;      // -1 = not a spawned instance

// Mirror this instance's pause to the paired one, so a Game Boy that
// stops answering never reads as an unplugged cable. Called from the
// pause setters.
void GBLinkMirrorPause();

// While linked, pause-when-inactive is forced off and background input
// forced on; unlinking gives the user's own values back.
void GBLinkSyncResponsiveSettings();
bool GBLinkGetUserResponsiveSettings(bool *inactivePause, bool *backgroundInput);

// A spawned seat starts muted (only the master sounds); the stash keeps
// the user's own Mute out of the shared config file.
bool GBLinkGetUserMute(bool *mute);


#include "_tfwopen.h"
#ifdef UNICODE
#define _tToChar WideToUtf8
#define _tFromChar Utf8ToWide
#define _tFromMS932(x) CPToWide(x,932)
#else
#define _tToChar
#define _tFromChar
#define _tFromMS932
#endif

/****************************************************************************/
inline static void Log (const char *str)
{
    FILE *fs = fopen ("snes9x.log", "a");

    if (fs)
    {
      fprintf (fs, "%s\n", str);
      fflush (fs);
      fclose (fs);
    }

}

enum RenderFilter{
	FILTER_NONE = 0,
	FILTER_SIMPLE1X,

	FILTER_SIMPLE2X,
	FILTER_SCANLINES,
	FILTER_TVMODE,
	FILTER_BLARGGRF,
	FILTER_BLARGGCOMP,
	FILTER_BLARGGSVID,
	FILTER_BLARGGRGB,
	FILTER_SUPEREAGLE,
	FILTER_SUPER2XSAI,
	FILTER_2XSAI,
	FILTER_HQ2X,
	FILTER_HQ2XS,
	FILTER_HQ2XBOLD,
	FILTER_EPXA,
	FILTER_EPXB,
	FILTER_EPXC,

	FILTER_SIMPLE3X,
	FILTER_TVMODE3X,
	FILTER_DOTMATRIX3X,
	FILTER_HQ3X,
	FILTER_HQ3XS,
	FILTER_HQ3XBOLD,
	FILTER_LQ3XBOLD,
	FILTER_EPX3,

	FILTER_SIMPLE4X,
	FILTER_HQ4X,

    FILTER_2XBRZ,
    FILTER_3XBRZ,
    FILTER_4XBRZ,
	FILTER_5XBRZ,
	FILTER_6XBRZ,

    FILTER_SHARPBILINEAR4X,

	NUM_FILTERS
};

enum OutputMethod {
	DIRECTDRAW = 0,
	DIRECT3D,
	OPENGL,
	VULKAN
};

struct dMode
{
	long height;
	long width;
	long depth;
	long rate;
};

struct ShaderParam
{
    std::string name;
    std::string id;
    float min;
    float max;
    float val;
    float step;
    int significant_digits;
};

struct sCustomRomDlgSettings {
	int columnFilename;
	int columnDescription;
	int columnSize;
	int folderPaneWidth;
	RECT window_size;
	bool window_maximized;
};

struct sDialogPos {
	int x;
	int y;
	int w;
	int h;
};

#define SDIALOGPOS_UNSET_X (INT_MIN)
#define SDIALOGPOS_UNSET_Y (INT_MIN)

void DlgApplySavedPos(HWND hDlg, const sDialogPos& pos);
void DlgSavePos(HWND hDlg, sDialogPos& pos, bool saveSize);

struct sGUI {
    HWND hWnd;
    HMENU hMenu;
    HINSTANCE hInstance;

    DWORD hHotkeyTimer;
    HANDLE ClientSemaphore;
    HANDLE ServerTimerSemaphore;

    BYTE Language;

	//Graphic Settings
	dMode FullscreenMode;
    RenderFilter Scale;
    RenderFilter ScaleHiRes;
	bool BlendHiRes;
	bool AVIHiRes;
    bool DoubleBuffered;
    bool FullScreen;
	bool FullscreenOnOpen;
    bool Stretch;
    bool AspectRatio;
	bool IntegerScaling;
	OutputMethod outputMethod;
	int AspectWidth;
	bool AlwaysCenterImage;
	bool EmulateFullscreen;
	bool EmulatedFullscreen;
	bool LocalVidMem;
	bool Vsync;
	bool ReduceInputLag;
	bool shaderEnabled;
    bool DWMSync;
	TCHAR D3DshaderFileName[MAX_PATH];
	TCHAR OGLshaderFileName[MAX_PATH];

	bool OGLdisablePBOs;
	int OSDSize;

    bool IgnoreNextMouseMove;
    RECT window_size;
	bool window_maximized;
	int  IconIndex;
	bool ExeIconRewriteOK;
	sCustomRomDlgSettings customRomDlgSettings;

	sDialogPos cheatEditorPos;
	sDialogPos cheatSearchPos;
	sDialogPos vramViewerPos;
	sDialogPos tilemapViewerPos;
	sDialogPos spriteViewerPos;
	sDialogPos gbTileViewerPos;
	sDialogPos gbTilemapViewerPos;
	sDialogPos gbSpriteViewerPos;

    int  MouseX;
    int  MouseY;
    unsigned int MouseButtons;
	int superscope_turbo;
	int superscope_pause;
	int FrameAdvanceJustPressed;
    HCURSOR Blank;
    HCURSOR GunSight;
    HCURSOR Arrow;
    int CursorTimer;
    HDC  hDC;
    HACCEL Accelerators;
    bool NeedDepthConvert;
    bool DepthConverted;
	bool NTSCScanlines;

	bool InactivePause;
	bool CustomRomOpen;
	bool ConfirmSaveLoad;
    bool FASkipsNonInput;
    bool FAMute;
    int  ScreenDepth;
    int  RedShift;
    int  GreenShift;
    int  BlueShift;
    int  ControlForced;
	int  CurrentSaveSlot;
	int  CurrentSaveBank;
    int  MaxRecentGames;
	int  ControllerOption;
	int  ValidControllerOptions;
	bool SuperScopeCrosshairVisible;
	int  SoundChannelEnable;
	int  GBChannelEnable;    // GB APU CH1-4 mask (bits 0..3) — independent of
	                         // SoundChannelEnable so the waveform viewer can
	                         // mute GB channels without touching SPC voices
	bool BackgroundInput;
	bool EnableRumble;
    bool BackgroundKeyHotkeys;
	bool AllowMultipleBindings;
	bool MultiBindingMode;
	bool AllowMultipleHotkeyBindings;
	bool HotkeyMultiBindingMode;
	bool JoystickHotkeys;
	bool MasterHotkeyEnabled;
	bool HotkeysActive;
	bool UseDirectInput;
	bool JapaneseController;
	char JoypadGUID[8][64]; // SDL device GUID per joypad slot (hex string)
	char JoypadSerial[8][64]; // serial number per joypad slot, empty when the pad reports none
	bool MovieClearSRAM;
	bool MovieStartFromReset;
	bool MovieReadOnly;
	bool NetplayUseJoypad1;
    unsigned int FlipCounter;
    unsigned int NumFlipFrames;

	int SoundDriver;
	int SoundBufferSize;
	bool Mute;
	unsigned int VolumeRegular;
	unsigned int VolumeTurbo;
	// master pre-amp in whole dB on top of the volume percentages above
	unsigned int GainRegular;
	// true to freeze emulation while the Sound Settings dialog is open
	bool SoundDlgPauseEmulation;
	bool AutomaticInputRate;
	// used for sync sound synchronization
	CRITICAL_SECTION SoundCritSect;
    HANDLE SoundSyncEvent;
    TCHAR AudioDevice[MAX_AUDIO_NAME_LENGTH];
    bool AllowSoundSync;

    TCHAR RomDir [_MAX_PATH];
    TCHAR ScreensDir [_MAX_PATH];
    TCHAR MovieDir [_MAX_PATH];
    TCHAR SPCDir [_MAX_PATH];
    TCHAR FreezeFileDir [_MAX_PATH];
    TCHAR SRAMFileDir [_MAX_PATH];
    TCHAR PatchDir [_MAX_PATH];
	TCHAR CheatDir [_MAX_PATH];
    TCHAR BiosDir [_MAX_PATH];
	TCHAR SatDir [_MAX_PATH];
	bool LockDirectories;

	TCHAR UILanguage [64];

    TCHAR RecentGames [MAX_RECENT_GAMES_LIST_SIZE][MAX_PATH];
    TCHAR RecentHostNames [MAX_RECENT_HOSTS_LIST_SIZE][MAX_PATH];

	// Tools > Lua Scripting editor
	TCHAR LuaDir [MAX_PATH];
	TCHAR LuaRecentScripts [10][MAX_PATH];
	TCHAR LuaOpenScripts [16][MAX_PATH];
	int LuaWindowX, LuaWindowY, LuaWindowWidth, LuaWindowHeight;
	int LuaFontSize;
	bool LuaShowReference;

	//turbo switches -- SNES-wide
	unsigned short TurboMask;
	COLORREF InfoColor;
	bool HideMenu;
	
	// avi writing
	struct AVIFile* AVIOut;
	
	long FrameCount;
    long LastFrameCount;
    unsigned long IdleCount;

    // rewinding
    unsigned int rewindBufferSize;
    unsigned int rewindGranularity;

	bool AddToRegistry;
	// which ROM types the shell association covers
	bool AssocSfc;
	bool AssocSmc;
	bool AssocSwc;
	bool AssocFig;
	bool AssocBs;
	bool AssocSt;
	bool AssocGb;
	bool AssocGbc;

#ifdef RETROACHIEVEMENTS_SUPPORT
    // RetroAchievements
    bool RAEnabled;
    bool RAHardcoreMode;
    bool RAShowChallengeImages;
    char RAUsername[256];
    char RAApiToken[256];
    char RAEmulatorName[64];
#endif

	// all registered types use the File > Choose Icon selection as their shell icon
	bool AssocUseExeIcon;

	// drop the sizing border so the frame cannot be dragged (Super Scope aiming)
	bool DisableResize;

	// keep the window above every other one (reading a FAQ or map while playing)
	bool AlwaysOnTop;

	// A window size per console, since 256x224 and 160x144 are far enough
	// apart that one size cannot suit both. WindowSizedFor says which of
	// them the live window belongs to. 0 means never sized for that one.
	int WindowSizeSnesW, WindowSizeSnesH;
	int WindowSizeGBW, WindowSizeGBH;
	int WindowSizedFor;

	// Settings.GBPalette as the config file carries it: one
	// "RRGGBB,RRGGBB,RRGGBB,RRGGBB" per DMG palette register.
	char GBPaletteText[3][64];

	// Widescreen as the config file carries it: extra columns per side, 0 for none.
	int WidescreenColumns;

	// The columns the window is shaped for: 0 for the SNES's own 256, else a
	// wide cart's, so the next load knows whether to reshape it.
	int WindowColumns;

	// With JapaneseController: the European pad picture rather than the Super Famicom one.
	bool EuropeanController;

	// Lua editor: a script that errors stops in the debugger.
	bool LuaBreakOnError;

	// Lua editor: the bottom panel's height in pixels, 0 for the default.
	int LuaPanelHeight;

	// Fast-forward speed cap in percent of normal speed, 0 for unlimited.
	unsigned int FastForwardSpeed;

	// The same cap for Game Boy carts (GB, GBC, and under the SGB BIOS).
	unsigned int FastForwardSpeedGB;

	// Saved profiles (tilemap viewer layer stacks, ...); PROFILE_DIR.
	TCHAR ProfileDir [_MAX_PATH];

	// How far a Game Boy tilt hotkey tilts the console, in percent of 1 g.
	unsigned int GBTiltSensitivity;
	// The tilt mode: 0 = keys only, 1 = and a gamepad's left stick, 2 = a
	// gamepad's motion sensor.
	unsigned int GBTiltSource;

	// Toggle backdrop's cycle after Game's Own: "1,-2,3,4" = steps in order, '-' skipped.
	char BackdropCycle[16];

	// The stick's and the motion sensor's own tilt sensitivity (GBTiltSensitivity is the keys').
	unsigned int GBTiltSensitivityStick;
	unsigned int GBTiltSensitivityMotion;

	// Tools > Hex Editor: its place and view options.
	sDialogPos hexEditorPos;
	int HexEditorColumns;
	bool HexEditorShowChars, HexEditorDense, HexEditorTooltips;

	// Input > Rumble (Shake) > Swap R/L Motors: for pads whose motors are wired the other way round.
	bool SwapRumbleMotors;
};

// The fast-forward cap for the loaded system: SNES or Game Boy.
unsigned int WinFastForwardSpeed();

// Resets GUI.BackdropCycle to the default order if it does not parse.
void WinCheckBackdropCycle();
// The Toggle backdrop hotkey's step after `step`.
int WinNextBackdropStep(int step);

//TURBO masks
#define TURBO_A_MASK 0x0001
#define TURBO_B_MASK 0x0002
#define TURBO_X_MASK 0x0004
#define TURBO_Y_MASK 0x0008
#define TURBO_L_MASK 0x0010
#define TURBO_R_MASK 0x0020
#define TURBO_STA_MASK 0x0040
#define TURBO_SEL_MASK 0x0080
#define TURBO_LEFT_MASK 0x0100
#define TURBO_UP_MASK 0x0200
#define TURBO_RIGHT_MASK 0x0400
#define TURBO_DOWN_MASK 0x0800

struct sLanguages {
    int idMenu;
    TCHAR *errInitDD;
    TCHAR *errModeDD;
    TCHAR *errInitDS;
    TCHAR *ApplyNeedRestart;
};

#define CUSTKEY_ALT_MASK   0x01
#define CUSTKEY_CTRL_MASK  0x02
#define CUSTKEY_SHIFT_MASK 0x04

#ifndef MAX_EXTRA_BINDS
#define MAX_EXTRA_BINDS 3  // 3 extra + 1 primary = 4 total bindings per button
#endif

struct SCustomKey {
	WORD key;
	WORD modifiers;
};

// Consoles offered as Emulation -> Game Boy Model hotkeys: the four real ones
// plus Super Game Boy Color, in menu order. Automatic is not bound.
#define GB_MODEL_HOTKEYS 5
#define TVREMOTE_HOTKEYS 18   // S9X_TVREMOTE_KEYS

// Hotkeys for the Tools menu (tool_windows.h), with room to add tools.
#define TOOL_HOTKEY_SLOTS 16

struct SCustomKeys {
	SCustomKey SpeedUp;
	SCustomKey SpeedDown;
	SCustomKey ResetSpeed;
	SCustomKey Pause;
	SCustomKey FrameAdvance;
	SCustomKey SkipUp;
	SCustomKey SkipDown;
	SCustomKey ScopeTurbo;
	SCustomKey ScopePause;
	SCustomKey FrameCount;
	SCustomKey ReadOnly;
	SCustomKey Save [SAVE_SLOTS_PER_BANK];
	SCustomKey Load [SAVE_SLOTS_PER_BANK];
	SCustomKey FastForward;
	SCustomKey FastForwardToggle;
	SCustomKey ShowPressed;
	SCustomKey SaveScreenShot;
	SCustomKey SlotPlus;
	SCustomKey SlotMinus;
	SCustomKey SlotSave;
	SCustomKey SlotLoad;
	SCustomKey BankPlus;
	SCustomKey BankMinus;
    SCustomKey DialogSave;
    SCustomKey DialogLoad;
	SCustomKey BGL1;
	SCustomKey BGL2;
	SCustomKey BGL3;
	SCustomKey BGL4;
	SCustomKey BGL5;
	SCustomKey ToggleBackdrop;
	SCustomKey ClippingWindows;
	SCustomKey Transparency;
	SCustomKey JoypadSwap;
	SCustomKey SwitchControllers;
	SCustomKey TurboA, TurboB, TurboY, TurboX, TurboL, TurboR, TurboStart, TurboSelect, TurboLeft, TurboUp, TurboRight, TurboDown;
	SCustomKey SelectSave [SAVE_SLOTS_PER_BANK];
	SCustomKey ResetGame;
	SCustomKey SoftReset;
	SCustomKey ToggleCheats;
	SCustomKey QuitS9X;
    SCustomKey Rewind;
    SCustomKey SaveFileSelect;
    SCustomKey LoadFileSelect;
    SCustomKey Mute;
    SCustomKey AspectRatio;
    SCustomKey CheatEditorDialog;
    SCustomKey CheatSearchDialog;
	SCustomKey MasterHotkey;
	SCustomKey InsertCoin;           // coin switch, either coin-op supervisor
	SCustomKey SFCBoxKeyswitch[5];   // rotary positions, panel order 1/OFF/ON/2/3
	// Nintendo Super System front panel; the order matches its menu.
	SCustomKey NSSCoin2;
	SCustomKey NSSService;
	SCustomKey NSSGame[3];
	SCustomKey NSSInstructions;
	SCustomKey NSSPageUp;
	SCustomKey NSSPageDown;
	SCustomKey NSSRestart;
	SCustomKey SuperDiscInsert;      // Emulation -> Super Disc
	SCustomKey SuperDiscEject;
	SCustomKey BiosManager;          // opens File -> BIOS Manager
	// Emulation -> Game Boy Model, one per console the menu offers; see
	// g_gbModelHotkeyPolicy for which policy each slot picks.
	SCustomKey GBModel[GB_MODEL_HOTKEYS];
	SCustomKey NSSMountEject[3];     // Nintendo Super System -> Slot 1-3 (mount/eject)
	// Super Famicom Box front panel push switches and cartridge slots
	SCustomKey SFCBoxReset;
	SCustomKey SFCBoxTVGame;
	SCustomKey SFCBoxMountEject[2];
	SCustomKey SFCBoxPowerOff;       // keyswitch position 4 (added last: layout)
	SCustomKey CopyScreenShot;       // screenshot to the clipboard
	SCustomKey Link2P;               // GB link cable session shapes
	SCustomKey Link3P;
	SCustomKey Link4P;
	SCustomKey LinkOtherGame;
	SCustomKey LinkSplitToggle;
	SCustomKey LinkEnd;
	SCustomKey BarcodeConnect;       // Input -> Barcodes
	SCustomKey BarcodeScan;
	SCustomKey BarcodeRescan;
	SCustomKey GBTilt[4];            // MBC7 accelerometer: left, right, up, down (S9X_GB_TILT_* bit order)
	SCustomKey GBTiltFlip;           // the flick that pops Kirby into the air
	SCustomKey GBTiltSens[2];        // tilt sensitivity up, down
	SCustomKey GBTiltMode;           // keys only -> analog stick -> motion controls
	SCustomKey Tools[TOOL_HOTKEY_SLOTS];  // tool_windows.cpp's tools, then its Tool Window
	SCustomKey View3D;               // Video > 3D Display: Enable, Toggle Backgrounds OSD, Reset View
	SCustomKey View3DOSD;
	SCustomKey View3DReset;
	SCustomKey TvRemote[TVREMOTE_HOTKEYS];   // Input -> TV Remote: its keys, in the core's order
	SCustomKey IrPetSend;                    // Input -> Virtual Pet -> Send
	SCustomKey IrPet[4];                     // Input -> Virtual Pet: None, Auto, Pikachu 2, Pocket Sakura
	SCustomKey IrPetWatts[2];                // its Watts, Points and Total Steps one choice up, down
	SCustomKey IrPetPoints[2];
	SCustomKey IrPetSteps[2];
	SCustomKey GBPrinter;                    // Emulation -> Game Boy Printer
};

struct SCustomKeyExtra {
	SCustomKey extra[MAX_EXTRA_BINDS];
};

struct SCustomKeysExtra {
	SCustomKeyExtra SpeedUp;
	SCustomKeyExtra SpeedDown;
	SCustomKeyExtra ResetSpeed;
	SCustomKeyExtra Pause;
	SCustomKeyExtra FrameAdvance;
	SCustomKeyExtra SkipUp;
	SCustomKeyExtra SkipDown;
	SCustomKeyExtra ScopeTurbo;
	SCustomKeyExtra ScopePause;
	SCustomKeyExtra FrameCount;
	SCustomKeyExtra ReadOnly;
	SCustomKeyExtra Save [SAVE_SLOTS_PER_BANK];
	SCustomKeyExtra Load [SAVE_SLOTS_PER_BANK];
	SCustomKeyExtra FastForward;
	SCustomKeyExtra FastForwardToggle;
	SCustomKeyExtra ShowPressed;
	SCustomKeyExtra SaveScreenShot;
	SCustomKeyExtra SlotPlus;
	SCustomKeyExtra SlotMinus;
	SCustomKeyExtra SlotSave;
	SCustomKeyExtra SlotLoad;
	SCustomKeyExtra BankPlus;
	SCustomKeyExtra BankMinus;
	SCustomKeyExtra DialogSave;
	SCustomKeyExtra DialogLoad;
	SCustomKeyExtra BGL1;
	SCustomKeyExtra BGL2;
	SCustomKeyExtra BGL3;
	SCustomKeyExtra BGL4;
	SCustomKeyExtra BGL5;
	SCustomKeyExtra ToggleBackdrop;
	SCustomKeyExtra ClippingWindows;
	SCustomKeyExtra Transparency;
	SCustomKeyExtra JoypadSwap;
	SCustomKeyExtra SwitchControllers;
	SCustomKeyExtra TurboA, TurboB, TurboY, TurboX, TurboL, TurboR, TurboStart, TurboSelect, TurboLeft, TurboUp, TurboRight, TurboDown;
	SCustomKeyExtra SelectSave [SAVE_SLOTS_PER_BANK];
	SCustomKeyExtra ResetGame;
	SCustomKeyExtra SoftReset;
	SCustomKeyExtra ToggleCheats;
	SCustomKeyExtra QuitS9X;
	SCustomKeyExtra Rewind;
	SCustomKeyExtra SaveFileSelect;
	SCustomKeyExtra LoadFileSelect;
	SCustomKeyExtra Mute;
	SCustomKeyExtra AspectRatio;
	SCustomKeyExtra CheatEditorDialog;
	SCustomKeyExtra CheatSearchDialog;
	SCustomKeyExtra InsertCoin;
	SCustomKeyExtra SFCBoxKeyswitch[5];
	SCustomKeyExtra NSSCoin2;
	SCustomKeyExtra NSSService;
	SCustomKeyExtra NSSGame[3];
	SCustomKeyExtra NSSInstructions;
	SCustomKeyExtra NSSPageUp;
	SCustomKeyExtra NSSPageDown;
	SCustomKeyExtra NSSRestart;
	SCustomKeyExtra SuperDiscInsert;
	SCustomKeyExtra SuperDiscEject;
	SCustomKeyExtra BiosManager;
	SCustomKeyExtra GBModel[GB_MODEL_HOTKEYS];
	SCustomKeyExtra NSSMountEject[3];
	SCustomKeyExtra SFCBoxReset;
	SCustomKeyExtra SFCBoxTVGame;
	SCustomKeyExtra SFCBoxMountEject[2];
	SCustomKeyExtra SFCBoxPowerOff;
	SCustomKeyExtra CopyScreenShot;
	SCustomKeyExtra Link2P;
	SCustomKeyExtra Link3P;
	SCustomKeyExtra Link4P;
	SCustomKeyExtra LinkOtherGame;
	SCustomKeyExtra LinkSplitToggle;
	SCustomKeyExtra LinkEnd;
	SCustomKeyExtra BarcodeConnect;
	SCustomKeyExtra BarcodeScan;
	SCustomKeyExtra BarcodeRescan;
	SCustomKeyExtra GBTilt[4];
	SCustomKeyExtra GBTiltFlip;
	SCustomKeyExtra GBTiltSens[2];
	SCustomKeyExtra GBTiltMode;
	SCustomKeyExtra Tools[TOOL_HOTKEY_SLOTS];
	SCustomKeyExtra View3D;
	SCustomKeyExtra View3DOSD;
	SCustomKeyExtra View3DReset;
	SCustomKeyExtra TvRemote[TVREMOTE_HOTKEYS];
	SCustomKeyExtra IrPetSend;
	SCustomKeyExtra IrPet[4];
	SCustomKeyExtra IrPetWatts[2];
	SCustomKeyExtra IrPetPoints[2];
	SCustomKeyExtra IrPetSteps[2];
	SCustomKeyExtra GBPrinter;
};

struct SJoypad {
    BOOL Enabled;
    union {
        WORD Left;
        WORD Autohold;
    };
    union {
        WORD Right;
        WORD ClearAll;
    };
    union {
        WORD Up;
        WORD TempTurbo;
    };
    union {
        WORD Down;
        WORD Autofire;
    };
    WORD Left_Up;
    WORD Left_Down;
    WORD Right_Up;
    WORD Right_Down;
    WORD Start;
    WORD Select;
    WORD A;
    WORD B;
    WORD X;
    WORD Y;
    WORD L;
    WORD R;
};

struct SJoypadExtraBinds {
    WORD Left[MAX_EXTRA_BINDS];
    WORD Right[MAX_EXTRA_BINDS];
    WORD Up[MAX_EXTRA_BINDS];
    WORD Down[MAX_EXTRA_BINDS];
    WORD Left_Up[MAX_EXTRA_BINDS];
    WORD Left_Down[MAX_EXTRA_BINDS];
    WORD Right_Up[MAX_EXTRA_BINDS];
    WORD Right_Down[MAX_EXTRA_BINDS];
    WORD Start[MAX_EXTRA_BINDS];
    WORD Select[MAX_EXTRA_BINDS];
    WORD A[MAX_EXTRA_BINDS];
    WORD B[MAX_EXTRA_BINDS];
    WORD X[MAX_EXTRA_BINDS];
    WORD Y[MAX_EXTRA_BINDS];
    WORD L[MAX_EXTRA_BINDS];
    WORD R[MAX_EXTRA_BINDS];
};

#define S9X_JOY_NEUTRAL 60

struct SJoyState{
    bool Attached;
    JOYCAPS Caps;
    int Threshold;
    bool Left;
    bool Right;
    bool Up;
    bool Down;
    bool PovLeft;
    bool PovRight;
    bool PovUp;
    bool PovDown;
    bool PovDnLeft;
    bool PovDnRight;
    bool PovUpLeft;
    bool PovUpRight;
    bool RUp;
    bool RDown;
    bool UUp;
    bool UDown;
    bool VUp;
    bool VDown;
    bool ZUp;
    bool ZDown;
    bool Button[32];
};

enum
{
	SNES_JOYPAD,
	SNES_MOUSE,
	SNES_SUPERSCOPE,
	SNES_MULTIPLAYER5,
	SNES_JUSTIFIER,
	SNES_MOUSE_SWAPPED,
	SNES_MULTIPLAYER8,
	SNES_JUSTIFIER_2,
	SNES_MACSRIFLE,
	SNES_PACHINKO,
	SNES_MAX_CONTROLLER_OPTIONS
};

// Joypad[]: pads 1-8, their turbo rows (8-15), then the Sunsoft Pachinko's bindings,
// with Up = Stronger, Left = Weaker and Down = Stop, then pads 9-18 (Game Boy link
// players past the SNES's eight; no turbo rows).
#define PACHINKO_PAD		16
#define GB_EXTRA_PAD0		17
#define NUM_JOYPAD_PADS		18
#define NUM_JOYPAD_BINDS	(GB_EXTRA_PAD0 + NUM_JOYPAD_PADS - 8)

// Joypad[] index of pad n (1..NUM_JOYPAD_PADS), and whether an index is a turbo row.
inline int JoypadBindIndex(int n) { return n <= 8 ? n - 1 : GB_EXTRA_PAD0 + (n - 9); }
inline bool JoypadIsTurboRow(int index) { return index >= 8 && index < 16; }

/*****************************************************************************/

void SetInfoDlgColor(unsigned char r, unsigned char g, unsigned char b);

extern struct sGUI GUI;
extern struct sLanguages Languages[];
extern struct SJoypad Joypad[NUM_JOYPAD_BINDS];
extern struct SJoypad ToggleJoypadStorage[8];
extern struct SJoypad TurboToggleJoypadStorage[8];
extern struct SJoypadExtraBinds JoypadExtra[NUM_JOYPAD_BINDS];
extern struct SCustomKeys CustomKeys;
extern struct SCustomKeysExtra CustomKeysExtra;

enum
{
    WIN_SNES9X_DIRECT_SOUND_DRIVER=0,
    WIN_FMOD_DIRECT_SOUND_DRIVER,
    WIN_FMOD_WAVE_SOUND_DRIVER,
    WIN_FMOD_A3D_SOUND_DRIVER,
	WIN_XAUDIO2_SOUND_DRIVER,
	WIN_FMODEX_DEFAULT_DRIVER,
	WIN_FMODEX_ASIO_DRIVER,
	WIN_FMODEX_OPENAL_DRIVER,
    WIN_WAVEOUT_DRIVER
};

#define S9X_REG_KEY_BASE MY_REG_KEY
#define S9X_REG_KEY_VERSION REG_KEY_VER

#define WIN32_WHITE RGB(255,255,255)

/*****************************************************************************/

void S9xSetWinPixelFormat ();
void S9xRestoreWindowTitle ();
//int CheckKey( WORD Key, int OldJoypad);
//void TranslateKey(WORD keyz,char *out);

#define S9X_CONF_FILE_NAME "super-snes9x.conf"

const char* GetFilterName(RenderFilter filterID);
int GetFilterScale(RenderFilter filterID);
bool GetFilterHiResSupport(RenderFilter filterID);
const TCHAR * S9xGetDirectoryT (enum s9x_getdirtype);
RECT GetWindowMargins(HWND hwnd, UINT width);
void WinRunFrameInModalLoop();	// one frame from inside a window's modal loop (menu, drag)
void WinApplyResizeLock();
void WinApplyAlwaysOnTop();
void WinApplyContentWindowSize();
// The Hex Editor's Add Watch (cheat-search address; format 1 unsigned, 2 signed, 3 hex) and Add Cheat.
bool WinAddWatch(int flat, int size, int format);
void WinAddCheatDialog(HWND parent, uint32 address, int size, uint32 value);
void GetSlotFilename(int slot, char filename[_MAX_PATH + 1]);
void FreezeUnfreezeSlot(int slot, bool8 freeze);
void FreezeUnfreezeDialog(bool8 freeze);
void FreezeUnfreezeDialogPreview(bool8 freeze);
// Returns false when the action did not happen (stopped, or declined
// at the confirmation prompt).
bool FreezeUnfreeze(const char *filename, bool8 freeze);
bool UnfreezeScreenshotSlot(int slot, uint16 **image_buffer, int &width, int &height);
void S9xWinRemoveRegistryKeys();
bool RegisterProgid();
void RegisterExts(void);
void WinSaveConfigFile();
#ifdef UNICODE
// Jump-list rebuilds run on a worker thread; this lets an in-flight one finish
// at shutdown. See wsnes9x.cpp.
void Win7_ShutdownJumpList();
#endif

std::wstring GetDlgItemTextWstring(HWND hDlg, int nIDDlgItem);
std::wstring GetTextWstring(HWND hWnd);

#define CHEAT_SIZE 32767

std::wstring GetDlgItemTextWstring(HWND hDlg, int nIDDlgItem);
std::wstring GetTextWstring(HWND hWnd);

#define CHEAT_SIZE 32767

#endif // !defined(SNES9X_H_INCLUDED)
