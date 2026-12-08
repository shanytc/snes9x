/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#pragma comment(linker, \
    "\"/manifestdependency:type='Win32' "\
    "name='Microsoft.Windows.Common-Controls' "\
    "version='6.0.0.0' "\
    "processorArchitecture='*' "\
    "publicKeyToken='6595b64144ccf1df' "\
    "language='*'\"")


//  Win32 GUI code
//  (c) Copyright 2003-2006 blip, Nach, Matthew Kendora, funkyass and nitsuja

#ifdef __MINGW32__
#define _WIN32_IE 0x0501
#define _WIN32_WINNT 0x0501
#endif

#pragma warning(disable: 4091)
#include <stdarg.h>
#include <shlobj.h>
#pragma warning(default: 4091)
#include <objidl.h>
#include <shlwapi.h>
#include <Shobjidl.h>
#include <dbt.h>

#include "wsnes9x.h"
#include "win32_sound.h"
#include "win32_display.h"
#include "CCGShader.h"
#include "common/video/opengl/shaders/glsl.h"
#include "CShaderParamDlg.h"
#include "CSaveLoadWithPreviewDlg.h"
#include "CCheatGroupDialog.h"
#include "CVRAMViewerDlg.h"
#include "CTilemapViewerDlg.h"
#include "CSpriteViewerDlg.h"
#include "CGBTileViewerDlg.h"
#include "AcidTestsDlg.h"
#include "CGBTilemapViewerDlg.h"
#include "CGBSpriteViewerDlg.h"
#include "CHexEditorDlg.h"
#include "../memdomains.h"
#include "debug_viewer_export.h"   // ViewerCopyMessage, ViewerSaveMessage
#include "debug_viewer_common.h"
#include "win32_webcam.h"
#include "wbarcodes.h"

#include "../snes9x.h"
#include "../memmap.h"
#include "../gfx.h"
#include "../biosmanager.h"
#include "../padpicture.h"
#include "../cpuexec.h"
#include "../display.h"
#include "../screenshot.h"
#include "../cheats.h"
#include "../netplay.h"
#include "kaillera.h"
#include "kaillera_client.h"
#include "kaillera_server.h"
#include "../apu/apu.h"
#include "../msu1.h"
#include "../sgb/sgb.h"
#include "../sgb/acid.h"
#include "../acidsgb.h"
#include "../sgb/gb_viewer.h"
#include "../sfcbox.h"
#include "../nss.h"
#include "../superdisc.h"
#include "../rp2040cart.h"
#include "../upd7725.h"
#include "../lua/lua_engine.h"
#include "wlua.h"
#include "tool_windows.h"
#include "../hg51b.h"
#include "../movie.h"
#include "../voicekun.h"
#include "../barcodebattler.h"
#include "../crosshairs.h"
#include "../controls.h"
#include "../conffile.h"
#include "../statemanager.h"
#include "AVIOutput.h"
#include "InputCustom.h"
#include "SDLInput.h"
#ifdef RETROACHIEVEMENTS_SUPPORT
#include "retroachievements.h"
#endif
#include <process.h>
#include <vector>
#include <string>
#include <algorithm>
#include <set>
#include <cmath>

#ifdef DEBUGGER
#include "../debug.h"
#endif

#if (((defined(_MSC_VER) && _MSC_VER >= 1300)) || defined(__MINGW32__))
	// both MINGW and VS.NET use fstream instead of fstream.h which is deprecated
	#include <fstream>
	using namespace std;
#else
	// for VC++ 6
	#include <fstream.h>
#endif

#include <sys/stat.h>
//#include "string_cache.h"
#include "wlanguage.h"
#include "wlocale.h"
#include "../language.h"

#include <commctrl.h>
#include <uxtheme.h>
#include <vssym32.h>
#pragma comment(lib, "uxtheme.lib")
#include <io.h>
#include <time.h>
#include <direct.h>

extern SNPServer NPServer;

#include <ctype.h>

#ifdef _MSC_VER
#define F_OK 0
#define X_OK 1
#define W_OK 2
#define R_OK 4
#endif

INT_PTR CALLBACK DlgSoundConf(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);
INT_PTR CALLBACK DlgInfoProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);
INT_PTR CALLBACK DlgAboutProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);
INT_PTR CALLBACK DlgEmulatorProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);
static void WinGBRtcSettings();
static void UpdateRtcPopup(bool show);
INT_PTR CALLBACK DlgEmulatorHacksProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);
INT_PTR CALLBACK DlgColorCorrectionProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);

INT_PTR CALLBACK DlgOpenROMProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);
INT_PTR CALLBACK DlgMultiROMProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);
INT_PTR CALLBACK DlgBiosManagerProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK DlgChildSplitProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);
INT_PTR CALLBACK DlgNPProgress(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);
INT_PTR CALLBACK DlgNetConnect(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);
INT_PTR CALLBACK DlgNPOptions(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);
void WinToggleGBLink(int mode, int players, unsigned places = 0);
void WinToggleGBLinkSplit();
void WinGBLinkHotkey(int what);
bool GBLinkPostToPartner(UINT msg, WPARAM wParam, LPARAM lParam, DWORD exceptPid = 0);
void GBLinkMirrorPause();
void WinAutoStartGBLinkPeer();
int  WinGetGBLinkMode();
int  WinGetGBLinkPlayers();
static int  WinGetGBLinkLivePlayers();
static bool GBLinkPidAlive(DWORD pid);
static void GBLinkPumpSpawns();
static void GBLinkAutoCloseAbandonedHub();
static void WinGBLinkMasterUnplug();
static void WinGBLinkUnlink();
static void GBLinkResetWhenLeftAlone();
static void GBLinkPlacePeerWindow();
static void WinStartGBSplit(int players, unsigned places = 0);
static void WinStopGBSplit(bool quiet = false);
static void WinStartGBViewerSession(int players, unsigned places = 0);
static void GBLinkViewerWatch();
static void GBSeatsWatchCable();
static void GBSeatWindowsCreate(int players, unsigned places = 0);
static void GBSeatWindowsDestroy();
static void GBSeatPresentFrame();
static unsigned char GBSeatModelPick(int player);
static bool  GBSeatModelFromCommand(int cmd_id, int *player, unsigned char *model);
static void  WinGBSeatSetModel(int player, unsigned char model);
static HMENU WinGBBuildSeatModelMenu(int player);
static int   GBSeatPlayerOfWindow(HWND w);
static int   GBSeatClipboardPlayer = 0;
static bool8 GBSeatScreenshotToClipboard(int width, int height);
static void  GBSeatMachinesCreate(int players, unsigned places = 0);
static void  WinGBTableResize(int want);
static void  WinGBLinkPlayerItem(int n);
static void  WinGBSeatSetLink(int p, bool linked);
static void  WinGBSeatLinkOnly(int keep);
static void  WinGBSeatState(int p, bool freeze, int slot);
static void  WinGBSeatReset(int p);
static void  WinGBSeatsRetitle();
static bool  GBTableSeated();
static void  WinGBSeatClosed(int player, LONG table);
static void  WinGBTableShowNews();
static void  WinGBTableReleaseGhosts();
static void  WinGBSeatGetUp(int p);
static void  GBSeatMachinesDestroy();
static void  GBSeatMachinesTurn();
static void  WinKissLinkPoll();
static void  WinKissLinkSend(bool map);
static void  WinKissLinkReceiveMap();
static bool  WinBarcodePortFree(S9xBarcodeReader reader);
static void  GBMobileConnect(bool on);
static void  GBMobileOpenFolder();
static void  GBSeatMachinesRequestReset();
static bool  GBSeatModelIsMachine(unsigned char model);
static void  WinStartGBOtherGame(const TCHAR *path);
static void  WinGBOtherGameClear();

// Link Other Game's second cart while its session runs: player 2 plays it as an
// in-process seat. Its console when player 2 follows the master: [0] split
// screen (no window for a Super Game Boy machine), [1] with player windows.
static TCHAR GBLinkOtherRom[_MAX_PATH] = {};
static uint8 GBLinkOtherPolicy[2]      = {};

// The master window's shape from before a session resized it — down to 1x
// for a viewer ring (the seats park at its size, so 1x is what makes a 5x3
// grid fit), up to the tile grid for split screen. Teardown puts it back,
// and so does the config on the way out. 0 = nothing to restore.
static int GBLinkPreRingW = 0;
static int GBLinkPreRingH = 0;

INT_PTR CALLBACK DlgKailleraServer(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);
INT_PTR CALLBACK DlgKailleraClient(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);
INT_PTR CALLBACK DlgFunky(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);
INT_PTR CALLBACK DlgInputConfig(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);
HWND InputConfig_GetOpenHwnd();

LRESULT CALLBACK AudioWaveProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
static HWND g_audiowave_hwnd = NULL;
HWND S9xWinGetAudioWaveformHwnd(void) { return g_audiowave_hwnd; }
static void ToggleAudioWaveform(HINSTANCE hInst, HWND parent);
INT_PTR CALLBACK DlgHotkeyConfig(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);
INT_PTR CALLBACK DlgCheater(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);
INT_PTR CALLBACK DlgCheatSearch(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);
INT_PTR CALLBACK DlgCheatSearchAdd(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);
INT_PTR CALLBACK DlgCheatMask(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);
INT_PTR CALLBACK DlgCreateMovie(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);
INT_PTR CALLBACK DlgOpenMovie(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);
HRESULT CALLBACK EnumModesCallback( LPDDSURFACEDESC lpDDSurfaceDesc, LPVOID lpContext);
int WinSearchCheatDatabase();
void WinShowCheatEditorDialog();
void WinShowCheatSearchDialog();

VOID CALLBACK HotkeyTimer( UINT idEvent, UINT uMsg, DWORD dwUser, DWORD dw1, DWORD dw2);

void S9xDetectJoypads();

void S9xWinScanJoypads();

#define NOTKNOWN "Unknown Company "
#define HEADER_SIZE 512
#define INFO_LEN (0xFF - 0xC0)

#define WM_CUSTKEYDOWN	(WM_USER+50)
#define WM_CUSTKEYUP	(WM_USER+51)

#define TIMER_SCANJOYPADS  (99999)
#define NC_SEARCHDB 0x8000
#define WM_CHEATS_ADDED (WM_APP + 1)
// Save/load fanned out to the linked instances. wParam = slot in the low
// word, non-zero high word to save; lParam = the originator's pid, so the
// hub host can forward it to the other seats without it bouncing back.
#define WM_GBLINK_FREEZE (WM_APP + 2)
// Pause mirrored to the linked instances. wParam != 0 to hold; lParam =
// the originator's pid, forwarded the same way.
#define WM_GBLINK_PAUSE (WM_APP + 3)
// A player closed their seat's window and leaves the table. wParam = the
// player, lParam = the table it sat at (GBSeatTable): a close that reaches
// the master after the table changed hands is dropped.
#define WM_GBSEAT_LEFT (WM_APP + 4)
// Shows the table's news once the power-cycle posted ahead of it has run.
#define WM_GBSEAT_NEWS (WM_APP + 5)

constexpr int MAX_SWITCHABLE_HOTKEY_DIALOG_ITEMS = 18;
constexpr int MAX_SWITCHABLE_HOTKEY_DIALOG_PAGES = 11;
constexpr int HOTKEY_TAB_SFCBOX = 4;
constexpr int HOTKEY_TAB_EMULATION  = 0;
constexpr int HOTKEY_TAB_SAVESTATES = 1;
constexpr int HOTKEY_TAB_TURBO      = 2;
constexpr int HOTKEY_TAB_DISPLAY    = 3;
constexpr int HOTKEY_TAB_GBMODEL    = 5;
constexpr int HOTKEY_TAB_BARCODES   = 8;
constexpr int HOTKEY_TAB_TOOLS      = 10;

#ifdef UNICODE
#define S9XW_SHARD_PATH SHARD_PATHW
#else
#define S9XW_SHARD_PATH SHARD_PATHA
#endif

/*****************************************************************************/
/* Global variables                                                          */
/*****************************************************************************/
struct sGUI GUI;

// Set while applying a peer-initiated save/load, so it is not relayed back.
static bool GBLinkStateRelaying = false;

// Who last paused the session over the link, so a watchdog timer can
// lift the pause if that process dies without sending the unpause.
static DWORD GBLinkPauserPid = 0;

// A spawned seat comes up muted — only the master should sound — but
// the shared config file keeps the user's own Mute. Cleared the moment
// the user flips Mute themselves: their choice becomes the real one.
static bool GBLinkMuteForced = false;
static bool GBLinkUserMute   = false;

bool GBLinkGetUserMute (bool *mute)
{
	if (!GBLinkMuteForced) return false;
	*mute = GBLinkUserMute;
	return true;
}
typedef struct sExtList
{
	TCHAR* extension;
	bool compressed;
	struct sExtList* next;
} ExtList;
HANDLE SoundEvent;

ExtList* valid_ext=NULL;
void MakeExtFile(void);
void LoadExts(void);
void ClearExts(void);
static bool ExtensionIsValid(const TCHAR *filename);

extern FILE *trace_fs;
extern SCheatData Cheat;
extern bool8 do_frame_adjust;

TCHAR multiRomA[MAX_PATH] = { 0 }; // lazy, should put in sGUI and add init to {0} somewhere
TCHAR multiRomB[MAX_PATH] = { 0 };

HINSTANCE g_hInst;

#ifdef DEBUGGER
#include "../debug.h"
#endif

struct SJoypad Joypad[NUM_JOYPAD_BINDS] = {
    {
        true,					/* Joypad 1 enabled */
			VK_LEFT, VK_RIGHT, VK_UP, VK_DOWN,	/* Left, Right, Up, Down */
			0, 0, 0, 0,             /* Left_Up, Left_Down, Right_Up, Right_Down */
			VK_SPACE, VK_RETURN,    /* Start, Select */
			'V', 'C',				/* A B */
			'D', 'X',				/* X Y */
			'A', 'S'				/* L R */
    },
    {
			true,                                  /* Joypad 2 enabled */
				'J', 'L', 'I', 'K',	/* Left, Right, Up, Down */
				0, 0, 0, 0,         /* Left_Up, Left_Down, Right_Up, Right_Down */
				'P', 'O',          /* Start, Select */
				'H', 'G',			/* A B */
				'T', 'F',			/* X Y */
				'Y', 'U'			/* L R */
		},
		{
				false,                                  /* Joypad 3 disabled */
					0, 0, 0, 0,
					0, 0, 0, 0,
					0, 0,
					0, 0, 0, 0, 0, 0
			},
			{
					false,                                  /* Joypad 4 disabled */
						0, 0, 0, 0,
						0, 0, 0, 0,
						0, 0,
						0, 0, 0, 0, 0, 0
				},
				{
						false,                                  /* Joypad 5 disabled */
							0, 0, 0, 0,
							0, 0, 0, 0,
							0, 0,
							0, 0, 0, 0, 0, 0
					},
				{ false, 0, 0, 0, 0,  0, 0, 0, 0,  0, 0,  0, 0, 0, 0, 0, 0 },/* Joypad 6 disabled */
				{ false, 0, 0, 0, 0,  0, 0, 0, 0,  0, 0,  0, 0, 0, 0, 0, 0 },/* Joypad 7 disabled */
				{ false, 0, 0, 0, 0,  0, 0, 0, 0,  0, 0,  0, 0, 0, 0, 0, 0 },/* Joypad 8 disabled */
	{
			false,                                  /* Joypad 1 Turbo disabled */
				0, 0, 0, 0,
				0, 0, 0, 0,
				0, 0,
				0, 0, 0, 0, 0, 0
		},
	{
			false,                                  /* Joypad 2 Turbo disabled */
				0, 0, 0, 0,
				0, 0, 0, 0,
				0, 0,
				0, 0, 0, 0, 0, 0
		},
	{
			false,                                  /* Joypad 3 Turbo disabled */
				0, 0, 0, 0,
				0, 0, 0, 0,
				0, 0,
				0, 0, 0, 0, 0, 0
		},
	{
			false,                                  /* Joypad 4 Turbo disabled */
				0, 0, 0, 0,
				0, 0, 0, 0,
				0, 0,
				0, 0, 0, 0, 0, 0
		},
	{
			false,                                  /* Joypad 5 Turbo disabled */
				0, 0, 0, 0,
				0, 0, 0, 0,
				0, 0,
				0, 0, 0, 0, 0, 0
		},
			{ false, 0, 0, 0, 0,  0, 0, 0, 0,  0, 0,  0, 0, 0, 0, 0, 0 },/* Joypad 6 Turbo disabled */
			{ false, 0, 0, 0, 0,  0, 0, 0, 0,  0, 0,  0, 0, 0, 0, 0, 0 },/* Joypad 7 Turbo disabled */
			{ false, 0, 0, 0, 0,  0, 0, 0, 0,  0, 0,  0, 0, 0, 0, 0, 0 },/* Joypad 8 Turbo disabled */
			{ true, 'Q', 0, 'E', 'W',  0, 0, 0, 0,  0, 0,  0, 0, 0, 0, 0, 0 },/* Sunsoft Pachinko: Weaker, Stronger, Stop */
};

static_assert(TVREMOTE_HOTKEYS == S9X_TVREMOTE_KEYS, "one hotkey per remote key");
// A key's hotkey (Customize Hotkeys > TV Remote) is down.
static bool g_tvRemoteHotkeyHeld[S9X_TVREMOTE_KEYS];

// stores on/off toggle info for each key of each controller
SJoypad ToggleJoypadStorage [8] = {
	{
			false,
				0, 0, 0, 0,
				0, 0, 0, 0,
				0, 0,
				0, 0, 0, 0, 0, 0
		},
	{
			false,
				0, 0, 0, 0,
				0, 0, 0, 0,
				0, 0,
				0, 0, 0, 0, 0, 0
		},
	{
			false,
				0, 0, 0, 0,
				0, 0, 0, 0,
				0, 0,
				0, 0, 0, 0, 0, 0
		},
	{
			false,
				0, 0, 0, 0,
				0, 0, 0, 0,
				0, 0,
				0, 0, 0, 0, 0, 0
		},
	{
			false,
				0, 0, 0, 0,
				0, 0, 0, 0,
				0, 0,
				0, 0, 0, 0, 0, 0
		},
			{ false, 0, 0, 0, 0,  0, 0, 0, 0,  0, 0,  0, 0, 0, 0, 0, 0 },
			{ false, 0, 0, 0, 0,  0, 0, 0, 0,  0, 0,  0, 0, 0, 0, 0, 0 },
			{ false, 0, 0, 0, 0,  0, 0, 0, 0,  0, 0,  0, 0, 0, 0, 0, 0 },
};

SJoypad TurboToggleJoypadStorage [8] = {
	{
			false,
				0, 0, 0, 0,
				0, 0, 0, 0,
				0, 0,
				0, 0, 0, 0, 0, 0
		},
	{
			false,
				0, 0, 0, 0,
				0, 0, 0, 0,
				0, 0,
				0, 0, 0, 0, 0, 0
		},
	{
			false,
				0, 0, 0, 0,
				0, 0, 0, 0,
				0, 0,
				0, 0, 0, 0, 0, 0
		},
	{
			false,
				0, 0, 0, 0,
				0, 0, 0, 0,
				0, 0,
				0, 0, 0, 0, 0, 0
		},
	{
			false,
				0, 0, 0, 0,
				0, 0, 0, 0,
				0, 0,
				0, 0, 0, 0, 0, 0
		},
			{ false, 0, 0, 0, 0,  0, 0, 0, 0,  0, 0,  0, 0, 0, 0, 0, 0 },
			{ false, 0, 0, 0, 0,  0, 0, 0, 0,  0, 0,  0, 0, 0, 0, 0, 0 },
			{ false, 0, 0, 0, 0,  0, 0, 0, 0,  0, 0,  0, 0, 0, 0, 0, 0 },
};

SJoypadExtraBinds JoypadExtra[NUM_JOYPAD_BINDS] = {};

struct SCustomKeysExtra CustomKeysExtra = {};

struct SCustomKeys CustomKeys = {
	{/*VK_OEM_PLUS*/0xBB,0}, // speed+ (=)
	{/*VK_OEM_MINUS*/0xBD,0}, // speed- (-)
	{0,0}, // reset speed (disabled by default)
	{VK_PAUSE,0}, // pause (PAUSE)
	{/*VK_OEM_5*/0xDC,0}, // frame advance (\)
	{/*VK_OEM_PLUS*/0xBB,CUSTKEY_SHIFT_MASK}, // skip+ (_)
	{/*VK_OEM_MINUS*/0xBD,CUSTKEY_SHIFT_MASK}, // skip- (+)
	{/*VK_OEM_3*/0xC0,0}, // superscope turbo (`)
	{/*VK_OEM_2*/0xBF,0}, // superscope pause (/)
	{/*VK_OEM_PERIOD*/0xBE,0}, // frame counter (.)
	{'8',CUSTKEY_SHIFT_MASK}, // movie read-only (*)
	{{VK_F1,CUSTKEY_SHIFT_MASK}, // save keys
	 {VK_F2,CUSTKEY_SHIFT_MASK},
	 {VK_F3,CUSTKEY_SHIFT_MASK},
	 {VK_F4,CUSTKEY_SHIFT_MASK},
	 {VK_F5,CUSTKEY_SHIFT_MASK},
	 {VK_F6,CUSTKEY_SHIFT_MASK},
	 {VK_F7,CUSTKEY_SHIFT_MASK},
	 {VK_F8,CUSTKEY_SHIFT_MASK},
	 {VK_F9,CUSTKEY_SHIFT_MASK},
	 {VK_F10,CUSTKEY_SHIFT_MASK}},
	{{VK_F1,0}, // load keys
	 {VK_F2,0},
	 {VK_F3,0},
	 {VK_F4,0},
	 {VK_F5,0},
	 {VK_F6,0},
	 {VK_F7,0},
	 {VK_F8,0},
	 {VK_F9,0},
	 {VK_F10,0}},
	{VK_TAB,0}, // fast forward (TAB)
	{0,0}, // fast forward toggle
	{/*VK_OEM_COMMA*/0xBC,0}, // show pressed keys/buttons (,)
	{VK_F12,0}, // save screenshot (F12)
	{0,0}, // slot plus (disabled by default)
	{0,0}, // slot minus (disabled by default)
	{0,0}, // slot save (disabled by default)
	{0,0}, // slot load (disabled by default)
	{0,0}, // bank plus (disabled by default)
	{0,0}, // bank minus (disabled by default)
    {VK_F11,CUSTKEY_SHIFT_MASK}, // dialog save
    {VK_F11,0}, // dialog load
	{0,0}, // background layer 1
	{0,0}, // background layer 2
	{0,0}, // background layer 3
	{0,0}, // background layer 4
	{0,0}, // sprite layer
	{0,0}, // Toggle backdrop
	{0,0}, // Clipping Windows
	{0,0}, // Transparency
	{'6',0}, // Joypad Swap
	{'7',0}, // Switch Controllers
	{VK_NEXT,CUSTKEY_SHIFT_MASK}, // Turbo A
	{VK_END,CUSTKEY_SHIFT_MASK}, // Turbo B
	{VK_HOME,CUSTKEY_SHIFT_MASK}, // Turbo Y
	{VK_PRIOR,CUSTKEY_SHIFT_MASK}, // Turbo X
	{VK_INSERT,CUSTKEY_SHIFT_MASK}, // Turbo L
	{VK_DELETE,CUSTKEY_SHIFT_MASK}, // Turbo R
	{0,0}, // Turbo Start
	{0,0}, // Turbo Select
	{0,0}, // Turbo Left
	{0,0}, // Turbo Up
	{0,0}, // Turbo Right
	{0,0}, // Turbo Down
	{{0,0}, // Select save slot 0
	 {0,0}, // Select save slot 1
	 {0,0}, // Select save slot 2
	 {0,0}, // Select save slot 3
	 {0,0}, // Select save slot 4
	 {0,0}, // Select save slot 5
	 {0,0}, // Select save slot 6
	 {0,0}, // Select save slot 7
	 {0,0}, // Select save slot 8
	 {0,0}}, // Select save slot 9
	{'R',CUSTKEY_CTRL_MASK|CUSTKEY_ALT_MASK}, // Reset Game (hard)
	{'R',CUSTKEY_CTRL_MASK}, // Soft Reset
	{0,0}, // Toggle Cheats
	{0,0}, // Quit
    {'R',0}, // Rewind
    {0,0}, // Save File Select
    {0,0}, // Load File Select
    {0,0}, // Mute
    {0,0}, // Aspect ratio
    {'G', CUSTKEY_ALT_MASK}, // Cheat Editor Dialog
    {'A', CUSTKEY_ALT_MASK}, // Cheat Search Dialog
};

struct SSoundRates
{
    uint32 rate;
    int ident;
} SoundRates[10] = {
    { 8000, ID_SOUND_8000HZ},
    {11025, ID_SOUND_11025HZ},
    {16000, ID_SOUND_16000HZ},
    {22050, ID_SOUND_22050HZ},
    {30000, ID_SOUND_30000HZ},
	{32000, ID_SOUND_32000HZ},
    // The SPC's own rate: Resampler::read passes through instead of
    // interpolating, and the host converts to the device rate instead.
    {32040, ID_SOUND_32040HZ},
    {35000, ID_SOUND_35000HZ},
    {44100, ID_SOUND_44100HZ},
    {48000, ID_SOUND_48000HZ}
};

static uint32 FrameTimings[] = {
	4000, 4000, 8333, 11667, 16667, 20000, 33333, 66667, 133333, 300000, 500000, 1000000, 1000000
};

// Languages supported by Snes9x: Windows
// 0 - English [Default]
struct sLanguages Languages[] = {
	{ IDR_MENU_US,
		TEXT("Failed to initialize currently selected display output!\n Try switching to a different output method in the display settings."),
		TEXT("DirectDraw failed to set the selected display mode!"),
		TEXT("DirectSound failed to initialize; no sound will be played."),
		TEXT("These settings won't take effect until you restart the emulator.")}
};

struct OpenMovieParams
{
	TCHAR Path[_MAX_PATH];
	bool8 ReadOnly;
	bool8 DisplayInput;
	uint8 ControllersMask;
	uint8 Opts;
	uint8 SyncFlags;
	wchar_t Metadata[MOVIE_MAX_METADATA];
};

TCHAR g_bankMenuItemStrings[NUM_SAVE_BANKS][64];
TCHAR g_saveMenuItemStrings[NUM_SAVE_BANKS * SAVE_SLOTS_PER_BANK][64];

StateManager stateMan;

// Content-time frame counter for the rewind ring: ++ once per emulated frame,
// rewound to the snapshot's tag by pops. Lets the paused reverse frame advance
// know exactly how many hidden frames to replay past the popped snapshot.
static uint32 rewindContentFrame = 0;
static bool   reverseFrameAdvance = false;
// Rewind hotkey held since rewindKeyTime; key repeats must not count as taps.
static bool   rewindKeyHeld = false;
static DWORD  rewindKeyTime = 0;

std::vector<dMode> dm;
/*****************************************************************************/
/* WinProc                                                                   */
/*****************************************************************************/
void DoAVIOpen(const TCHAR* filename);
void DoAVIClose(int reason);
void RestoreGUIDisplay ();
void RestoreSNESDisplay ();
void CheckDirectoryIsWritable (const char *filename);
static void CheckMenuStates ();
static void NSSToggleDip (int sw);
static void HookDipMenu (bool on);
static void UpdateTestsMenu ();
static bool RateSupportedByDriver (unsigned int rate, int driver);
static bool RateUsefulForMode (unsigned int rate);
static void AudioWaveEffectiveMasks (uint8 *outSpc, uint8 *outGb);
static int  ClampLogoIndex (int n);
static void ApplyLogoIcon  (HWND hWnd, HINSTANCE hInst, int n);
static void S9xNotifyShellIconChanged (const TCHAR *exePath);
static bool SetExeFileIcon (int logoIndex);
static void UpdateLogoMenuBitmaps ();
static void RestartSnes9x ();
static void ResetFrameTimer ();
static bool LoadROM (const TCHAR *filename, const TCHAR *filename2 = NULL);
static bool LoadROMMulti (const TCHAR *filename, const TCHAR *filename2);
static bool ReloadLoadedGame ();
static bool WinFollowContentWidth ();
bool8 S9xLoadROMImage (const TCHAR *string);
#ifdef NETPLAY_SUPPORT
static void EnableServer (bool8 enable);
#endif
void WinDeleteRecentGamesList ();
const TCHAR* WinParseCommandLineAndLoadConfigFile (TCHAR *line);
void WinRegisterConfigItems ();
void WinSaveConfigFile ();
void WinSetDefaultValues ();
void WinLockConfigFile ();
void WinUnlockConfigFile ();

// Sound Settings runs modeless so emulation can keep going behind it; the
// dialog's Pause Emulation checkbox drives PAUSE_SOUND_DIALOG instead.
static HWND s_hSoundOptsDlg    = NULL;
static bool s_soundOptsUserClose = false;
// Color Correction runs modeless too, and live: a slider moves, the screen
// follows. Cancel puts back what was there when it opened.
static HWND s_hColorDlg        = NULL;
static bool s_colorDlgUserClose = false;
static void S9xSetMuted (bool mute);
void WinCleanupConfigData ();

#include "../ppu.h"
#include "../snapshot.h"
void S9xSetRecentGames ();
void S9xAddToRecentGames (const TCHAR *filename);
void S9xRemoveFromRecentGames (int i);

static void absToRel(TCHAR* relPath, const TCHAR* absPath, const TCHAR* baseDir)
{
	lstrcpy(relPath, absPath);
	if(!_tcsncicmp(absPath, baseDir, lstrlen(baseDir)))
	{
		TCHAR temp [MAX_PATH];
		temp[MAX_PATH-3]=TEXT('\0');
		const TCHAR* relative = absPath+lstrlen(baseDir);
		while(relative[0]==TEXT('\\') || relative[0]==TEXT('/'))
			relative++;
		relPath[0]=TEXT('.'); relPath[1]=TEXT('\\');
		lstrcpy(relPath+2, relative);
	}
}

BOOL SendMenuCommand (UINT uID)
{
	MENUITEMINFO mii;

	CheckMenuStates();

	mii.cbSize = sizeof(mii);
	mii.fMask  = MIIM_STATE;
	if (!GetMenuItemInfo(GUI.hMenu, uID, FALSE, &mii))
		return FALSE;
	if (!(mii.fState & MFS_DISABLED))
		return SendMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(uID),(LPARAM)(NULL));
	else
		return FALSE;
}

BOOL PostMenuCommand (UINT uID)
{
	MENUITEMINFO mii;

	CheckMenuStates();

	mii.cbSize = sizeof(mii);
	mii.fMask  = MIIM_STATE;
	if (!GetMenuItemInfo(GUI.hMenu, uID, FALSE, &mii))
		return FALSE;
	if (!(mii.fState & MFS_DISABLED))
		return PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(uID),(LPARAM)(NULL));
	else
		return FALSE;
}

HMENU GetSubMenuById(UINT uID)
{
	MENUITEMINFO mii;

	mii.cbSize = sizeof(mii);
	mii.fMask = MIIM_SUBMENU;
	if (!GetMenuItemInfo(GUI.hMenu, uID, FALSE, &mii))
		return NULL;
	return mii.hSubMenu;
}

// The Bank / Slot entries of Save and Load Game Position, in the language in
// use. They are built from a format, so LocalizeMenu can't match them itself.
static void RefreshSaveSlotMenuText()
{
	if (!GUI.hMenu)
		return;

	MENUITEMINFO mii = {};
	mii.cbSize = sizeof(mii);
	mii.fMask = MIIM_STRING;

	HMENU parents[2] = { GetSubMenuById(ID_FILE_SAVE_POPUP), GetSubMenuById(ID_FILE_LOAD_POPUP) };
	const int textLen = sizeof(g_bankMenuItemStrings[0]) / sizeof(TCHAR);

	for (int i = 0; i < NUM_SAVE_BANKS; i++)
	{
		_sntprintf(g_bankMenuItemStrings[i], textLen, _L(TEXT("Bank #&%d")), i);
		g_bankMenuItemStrings[i][textLen - 1] = 0;
		mii.dwTypeData = g_bankMenuItemStrings[i];
		for (int p = 0; p < 2; p++)
			if (parents[p])
				SetMenuItemInfo(parents[p], i, TRUE, &mii);

		for (int j = 0; j < SAVE_SLOTS_PER_BANK; j++)
		{
			const int n = i * SAVE_SLOTS_PER_BANK + j;
			_sntprintf(g_saveMenuItemStrings[n], textLen, _L(TEXT("Slot #&%d")), j);
			g_saveMenuItemStrings[n][textLen - 1] = 0;
			mii.dwTypeData = g_saveMenuItemStrings[n];
			SetMenuItemInfo(GUI.hMenu, ID_FILE_SAVE0 + n, FALSE, &mii);
			SetMenuItemInfo(GUI.hMenu, ID_FILE_LOAD0 + n, FALSE, &mii);
		}
	}
}

// "<label> crc32=XXXXXXXX, name=<rom>" for the Play Movie dialog.
static void MovieRomInfoText(TCHAR *out, int len, const TCHAR *label, uint32 crc, const char *romName, bool mismatch)
{
	TCHAR info[200];
	_sntprintf(info, 200, _L(MOVIE_INFO_ROMINFO), crc, (TCHAR *)_tFromChar(romName));
	info[199] = 0;
	if (mismatch)
		_sntprintf(out, len, TEXT("%s %s %s"), _L(label), info, _L(MOVIE_INFO_MISMATCH));
	else
		_sntprintf(out, len, TEXT("%s %s"), _L(label), info);
	out[len - 1] = 0;
}

void S9xMouseOn ()
{
	if(Settings.StopEmulation)
		return;

    if (GUI.ControllerOption==SNES_MOUSE || GUI.ControllerOption==SNES_MOUSE_SWAPPED)
    {
		if(Settings.Paused)
			SetCursor (GUI.Arrow);
		else
	        SetCursor (NULL);
    }
    else if (GUI.ControllerOption!=SNES_SUPERSCOPE && GUI.ControllerOption!=SNES_JUSTIFIER && GUI.ControllerOption!=SNES_JUSTIFIER_2 && GUI.ControllerOption!=SNES_MACSRIFLE)
    {
        SetCursor (GUI.Arrow);
        GUI.CursorTimer = 60;
    }
    else
	{
		if(Settings.Paused)
			SetCursor (GUI.GunSight);
		else
	        SetCursor (NULL);
	}
}

void ControllerOptionsFromControllers()
{
   enum controllers controller[2];
   int8 ids[4];
   S9xGetController(0, &controller[0], &ids[0], &ids[1], &ids[2], &ids[3]);
   S9xGetController(1, &controller[1], &ids[0], &ids[1], &ids[2], &ids[3]);

   GUI.ControllerOption = SNES_JOYPAD;

   if (controller[0] == CTL_JOYPAD && controller[1] == CTL_MP5)
      GUI.ControllerOption = SNES_MULTIPLAYER5;
   else if (controller[0] == CTL_MP5 && controller[1] == CTL_MP5)
      GUI.ControllerOption = SNES_MULTIPLAYER8;
   else if (controller[0] == CTL_MOUSE && controller[1] == CTL_JOYPAD)
      GUI.ControllerOption = SNES_MOUSE;
   else if (controller[0] == CTL_JOYPAD && controller[1] == CTL_MOUSE)
      GUI.ControllerOption = SNES_MOUSE_SWAPPED;
   else if (controller[0] == CTL_JOYPAD && controller[1] == CTL_SUPERSCOPE)
      GUI.ControllerOption = SNES_SUPERSCOPE;
   else if (controller[0] == CTL_JOYPAD && controller[1] == CTL_JUSTIFIER && !ids[0])
      GUI.ControllerOption = SNES_JUSTIFIER;
   else if (controller[0] == CTL_JOYPAD && controller[1] == CTL_JUSTIFIER && ids[0])
      GUI.ControllerOption = SNES_JUSTIFIER_2;
   else if (controller[0] == CTL_JOYPAD && controller[1] == CTL_MACSRIFLE)
      GUI.ControllerOption = SNES_MACSRIFLE;
   else if (controller[0] == CTL_JOYPAD && controller[1] == CTL_PACHINKO)
      GUI.ControllerOption = SNES_PACHINKO;
   else if (controller[0] == CTL_JOYPAD)
      GUI.ControllerOption = SNES_JOYPAD;

}

void ChangeInputDevice(void)
{
	Settings.MouseMaster = false;
	Settings.JustifierMaster = false;
	Settings.SuperScopeMaster = false;
	Settings.MultiPlayer5Master = false;
	Settings.MacsRifleMaster = false;

	switch(GUI.ControllerOption)
	{
	case SNES_MOUSE:
		Settings.MouseMaster = true;
		S9xSetController(0, CTL_MOUSE,      0, 0, 0, 0);
		S9xSetController(1, CTL_JOYPAD,     1, 0, 0, 0);
		break;
	case SNES_MOUSE_SWAPPED:
		Settings.MouseMaster = true;
		S9xSetController(0, CTL_JOYPAD,     0, 0, 0, 0);
		S9xSetController(1, CTL_MOUSE,      1, 0, 0, 0);
		break;
	case SNES_SUPERSCOPE:
		Settings.SuperScopeMaster = true;
		S9xSetController(0, CTL_JOYPAD,     0, 0, 0, 0);
		S9xSetController(1, CTL_SUPERSCOPE, 0, 0, 0, 0);
		if (GUI.SuperScopeCrosshairVisible)
			S9xSetControllerCrosshair(X_SUPERSCOPE, 2, "White", "Black");
		else
			S9xSetControllerCrosshair(X_SUPERSCOPE, 0, "Trans", "Trans");
		break;
	case SNES_MULTIPLAYER5:
		Settings.MultiPlayer5Master = true;
		S9xSetController(0, CTL_JOYPAD,     0, 0, 0, 0);
		S9xSetController(1, CTL_MP5,        1, 2, 3, 4);
		break;
	case SNES_MULTIPLAYER8:
		Settings.MultiPlayer5Master = true;
		S9xSetController(0, CTL_MP5,        0, 1, 2, 3);
		S9xSetController(1, CTL_MP5,        4, 5, 6, 7);
		break;
	case SNES_JUSTIFIER:
		Settings.JustifierMaster = true;
		S9xSetController(0, CTL_JOYPAD,     0, 0, 0, 0);
		S9xSetController(1, CTL_JUSTIFIER,  0, 0, 0, 0);
		break;
	case SNES_JUSTIFIER_2:
		Settings.JustifierMaster = true;
		S9xSetController(0, CTL_JOYPAD,     0, 0, 0, 0);
		S9xSetController(1, CTL_JUSTIFIER,  1, 0, 0, 0);
		break;
	case SNES_MACSRIFLE:
		Settings.MacsRifleMaster = true;
		S9xSetController(0, CTL_JOYPAD,     0, 0, 0, 0);
		S9xSetController(1, CTL_MACSRIFLE,  0, 0, 0, 0);
		break;
	case SNES_PACHINKO:
		S9xSetController(0, CTL_JOYPAD,     0, 0, 0, 0);
		S9xSetController(1, CTL_PACHINKO,   0, 0, 0, 0);
		break;
	default:
	case SNES_JOYPAD:
		S9xSetController(0, CTL_JOYPAD,     0, 0, 0, 0);
		if (Joypad[1].Enabled)
			S9xSetController(1, CTL_JOYPAD,     1, 0, 0, 0);
		else
			S9xSetController(1, CTL_NONE,       0, 0, 0, 0);
		break;
	}

    GUI.ControlForced = 0xff;
}

// Devices that leave Joypad #1 in port 1 and take port 2: their menu items
// toggle, and Use SNES Joypad(s) stays checked with them.
static const char *Port2DeviceName(int option)
{
	switch (option)
	{
	case SNES_MOUSE_SWAPPED: return "SNES Mouse";
	case SNES_SUPERSCOPE:    return "Super Scope";
	case SNES_MULTIPLAYER5:  return "Super Multitap";
	case SNES_JUSTIFIER:     return "Konami Justifier";
	case SNES_JUSTIFIER_2:   return "Dual Justifiers";
	case SNES_MACSRIFLE:     return "M.A.C.S. Rifle";
	case SNES_PACHINKO:      return "Sunsoft Pachinko";
	}
	return NULL;
}

static bool Port2Device(int option)
{
	return Port2DeviceName(option) != NULL;
}

// An Input menu pick, with an OSD for what came into or left port 2.
static void SelectInputDevice(int option)
{
	const int previous = GUI.ControllerOption;
	GUI.ControllerOption = option;
	ChangeInputDevice();
	if (option == previous)
		return;
	if (Port2Device(option))
		S9xSetInfoString((std::string(Port2DeviceName(option)) + " connected to Port 2").c_str());
	else if (Port2Device(previous))
		S9xSetInfoString((std::string(Port2DeviceName(previous)) + " disconnected from Port 2").c_str());
}

static void TogglePort2Device(int option)
{
	SelectInputDevice(GUI.ControllerOption == option ? SNES_JOYPAD : option);
}

static void CenterCursor()
{
	if(GUI.ControllerOption==SNES_MOUSE || GUI.ControllerOption==SNES_MOUSE_SWAPPED)
	{
		if(GUI.hWnd == GetActiveWindow() && !S9xMoviePlaying())
		{
			POINT cur, middle;
			RECT size;

			GetClientRect (GUI.hWnd, &size);
			middle.x = (size.right - size.left) >> 1;
			middle.y = (size.bottom - size.top) >> 1;
			ClientToScreen (GUI.hWnd, &middle);
			GetCursorPos (&cur);
			int dX = middle.x-cur.x;
			int dY = middle.y-cur.y;
			if(dX || dY)
			{
				GUI.MouseX -= dX;
				GUI.MouseY -= dY;
				SetCursorPos (middle.x, middle.y);
//				GUI.IgnoreNextMouseMove = true;
			}
		}
	}
}


void S9xRestoreWindowTitle ()
{
    TCHAR buf [1024];
    // The game on screen runs a DSP or Cx4 as the chip, native or its dump, not the HLE.
    Utf8ToWide chip(S9xEnhancedChipTag());
    if (Settings.SuperDisc)
        _stprintf(buf, TEXT("%s - %s %s"), (wchar_t *)Utf8ToWide(S9xSuperDiscTitle()), WINDOW_TITLE, TEXT(VERSION_DISPLAY));
    else
    if (SFCBox.Active)
        _stprintf(buf, TEXT("%s%s - %s %s"), (wchar_t *)Utf8ToWide(S9xSFCBoxTitle()), (wchar_t *) chip, WINDOW_TITLE, TEXT(VERSION_DISPLAY));
    else
    if (Settings.RP2040Cart)
        _stprintf(buf, TEXT("%s - %s %s"), (wchar_t *)Utf8ToWide(S9xRP2040CartTitle()), WINDOW_TITLE, TEXT(VERSION_DISPLAY));
    else
    if (Memory.ROMFilename[0])
    {
        char def[_MAX_FNAME];
        _splitpath(Memory.ROMFilename.c_str(), NULL, NULL, def, NULL);
        _stprintf(buf, TEXT("%s%s - %s %s"), (wchar_t *)Utf8ToWide(def), (wchar_t *) chip, WINDOW_TITLE, TEXT(VERSION_DISPLAY));
    }
    else
        _stprintf(buf, TEXT("%s %s"), WINDOW_TITLE, TEXT(VERSION_DISPLAY));

#ifdef RETROACHIEVEMENTS_SUPPORT
    if (GUI.RAHardcoreMode)
    {
        _tcscat(buf, TEXT(" "));
        _tcscat(buf, _L(TEXT("[Hardcore]")));
    }
#endif

    if (PF94.active && S9xEventTimerDisplay() == 2)
    {
        int pf94secs = S9xPF94TimeRemaining();
        if (pf94secs >= 0)
        {
            TCHAR tbuf[16];
            _stprintf(tbuf, TEXT(" (%02d:%02d)"), pf94secs / 60, pf94secs % 60);
            _tcscat(buf, tbuf);
        }
    }

#ifdef KAILLERA_SUPPORT
    if (KailleraServerIsRunning())
    {
        char hostName[256] = {};
        char ipStr[64] = "127.0.0.1";
        gethostname(hostName, sizeof(hostName));
        struct hostent *he = gethostbyname(hostName);
        if (he && he->h_addr_list[0])
        {
            struct in_addr addr;
            memcpy(&addr, he->h_addr_list[0], sizeof(addr));
            strncpy(ipStr, inet_ntoa(addr), sizeof(ipStr) - 1);
        }
        TCHAR kbuf[512];
        const char *srvName = KailleraServerGetName();
        _sntprintf_s(kbuf, _countof(kbuf), _TRUNCATE, _L(TEXT("Hosting '%s' at %s:%d")), (wchar_t *)_tFromChar(srvName), (wchar_t *)_tFromChar(ipStr), KAILLERA_SERVER_PORT);
        _tcscat(buf, TEXT(" | "));
        _tcscat(buf, kbuf);
    }
#endif

    SetWindowText (GUI.hWnd, buf);
}

void S9xDisplayStateChange (const char *str, bool8 on)
{
    static char string [100];

    sprintf (string, "%s %s", str, on ? "on" : "off");
    S9xSetInfoString (string);
}

static void UpdateScale(RenderFilter & Scale, RenderFilter & NextScale)
{
	Scale = NextScale;
}

static char InfoString [100];
static uint32 prevPadReadFrame = (uint32)-1;
static bool skipNextFrameStop = false;
static bool runAheadCommitFrame = false;

static void ShowStatusSlotInfo()
{
	static char str[64];

	char filename[_MAX_PATH + 1];
	GetSlotFilename(GUI.CurrentSaveBank * SAVE_SLOTS_PER_BANK + GUI.CurrentSaveSlot, filename);

	bool exists = false;
	struct stat stats;
	if (stat(filename, &stats) == 0)
		exists = true;

	sprintf(str, FREEZE_INFO_SET_SLOT_N, GUI.CurrentSaveSlot, GUI.CurrentSaveBank, exists ? "used" : "empty");
	S9xSetInfoString(str);
}

// Helper: check if a key+modifier combo matches a hotkey (primary or any extra binding)
static inline bool MatchesHotkeyBinding(WORD key, int modifiers, SCustomKey *primary, SCustomKeyExtra *extra)
{
	if (key == primary->key && modifiers == primary->modifiers)
		return true;
	if (GUI.AllowMultipleHotkeyBindings) {
		for (int i = 0; i < MAX_EXTRA_BINDS; i++) {
			if (extra->extra[i].key != 0 && extra->extra[i].key != VK_ESCAPE
				&& key == extra->extra[i].key && modifiers == extra->extra[i].modifiers)
				return true;
		}
	}
	return false;
}

// Super Disc Insert/Eject fire once per press: Insert opens a modal picker, and a
// held key must not reopen it. A key-up re-arms them, and so does any gap longer
// than the slowest repeat, since the key-up can land on the modal dialog instead.
struct SuperDiscHotkeyGate { bool fired; DWORD last; };
static SuperDiscHotkeyGate g_superDiscGate[2];

// Game Boy tilt keys held (S9X_GB_TILT_* bits): set on key-down, cleared when
// the chord breaks, fed to the core each frame.
static unsigned g_gbTiltHeld = 0;
// Tilt Flip, Tilt Sensitivity +/- and Tilt Mode: one step a press, re-armed when the chord breaks.
static bool g_gbTiltOnce[4] = {};
// A held Tilt Sensitivity +/- key: when its next step is due (timeGetTime).
static DWORD g_gbTiltSensDue[2] = {};

static const char *const kTiltModeNames[3] = { "Keys only", "Analog stick", "Motion controls" };

// Each tilt mode keeps its own sensitivity: keys, stick, motion sensor.
static unsigned int &TiltSensitivityOf(unsigned int mode)
{
	return mode == 1 ? GUI.GBTiltSensitivityStick : mode == 2 ? GUI.GBTiltSensitivityMotion : GUI.GBTiltSensitivity;
}

// Steps the current mode's sensitivity.
static void StepTiltSensitivity(int step)
{
	unsigned int &sens = TiltSensitivityOf(GUI.GBTiltSource);
	int v = (int)sens + step;
	v = v < 10 ? 10 : v > 200 ? 200 : v;
	sens = (unsigned int)v;
	char text[64];
	snprintf(text, sizeof text, "Tilt sensitivity (%s): %d%%", kTiltModeNames[GUI.GBTiltSource], v);
	S9xSetInfoString(text);
}

// Keys only -> analog stick -> motion controls -> keys only.
static void StepTiltMode()
{
	GUI.GBTiltSource = (GUI.GBTiltSource + 1) % 3;
	char text[64];
	snprintf(text, sizeof text, "Tilt mode: %s (%u%%)", kTiltModeNames[GUI.GBTiltSource], TiltSensitivityOf(GUI.GBTiltSource));
	S9xSetInfoString(text);
}

// Emulator Settings' tilt rows: the slider edits the listed mode's sensitivity
// (10-200% of 1 g in 5% steps), kept here for all three modes until OK.
#define TILT_TEST_TIMER 0x7117
static unsigned int s_tiltDlgSens[3];
static int          s_tiltDlgMode = 0;

static void ShowTiltSensitivity(HWND hDlg)
{
	const int v = (int)SendDlgItemMessage(hDlg, IDC_GB_TILT_SENS, TBM_GETPOS, 0, 0) * 5;
	s_tiltDlgSens[s_tiltDlgMode] = (unsigned int)v;
	TCHAR text[16];
	wsprintf(text, TEXT("%d%%"), v);
	SetDlgItemText(hDlg, IDC_GB_TILT_SENS_TEXT, text);
}

static void ShowTiltMode(HWND hDlg, int mode)
{
	s_tiltDlgMode = mode;
	SendDlgItemMessage(hDlg, IDC_GB_TILT_SENS, TBM_SETPOS, TRUE, s_tiltDlgSens[mode] / 5);
	ShowTiltSensitivity(hDlg);
}

bool S9xKeyHeld (WORD KeyIdent);

// Whether a hotkey's binding (extras included) is held now, read from the devices.
static bool HotkeyHeldNow(const SCustomKey &primary, const SCustomKeyExtra &extra)
{
	int mods = 0;
	if (GetAsyncKeyState(VK_MENU) & 0x8000)    mods |= CUSTKEY_ALT_MASK;
	if (GetAsyncKeyState(VK_CONTROL) & 0x8000) mods |= CUSTKEY_CTRL_MASK;
	if (GetAsyncKeyState(VK_SHIFT) & 0x8000)   mods |= CUSTKEY_SHIFT_MASK;
	auto held = [mods](const SCustomKey &k) { return k.modifiers == mods && S9xKeyHeld(k.key); };

	if (held(primary))
		return true;
	for (int e = 0; GUI.AllowMultipleHotkeyBindings && e < MAX_EXTRA_BINDS; e++)
		if (held(extra.extra[e]))
			return true;
	return false;
}

// The tilt hotkeys held now (S9X_GB_TILT_* bits).
static unsigned TiltKeysHeldNow()
{
	unsigned dirs = 0;
	for (int t = 0; t < 4; t++)
		if (HotkeyHeldNow(CustomKeys.GBTilt[t], CustomKeysExtra.GBTilt[t]))
			dirs |= 1u << t;
	return dirs;
}

// A held Tilt Sensitivity +/- key keeps stepping: after 400 ms, then every 100 ms.
// Run from the frame loop; a key no longer down is dropped, so a lost key-up can't run on.
static void RepeatTiltSensitivity()
{
	const DWORD now = timeGetTime();
	for (int d = 0; d < 2; d++)
	{
		if (!g_gbTiltOnce[1 + d] || (int)(now - g_gbTiltSensDue[d]) < 0)
			continue;
		if (!HotkeyHeldNow(CustomKeys.GBTiltSens[d], CustomKeysExtra.GBTiltSens[d]))
		{
			g_gbTiltOnce[1 + d] = false;
			continue;
		}
		StepTiltSensitivity(d == 0 ? 10 : -10);
		g_gbTiltSensDue[d] = now + 100;
	}
}

// The tilt test box: the tilt the listed mode holds the console at right now, at the
// slider's sensitivity, in g and as the word the cart's sensor reads.
static void UpdateTiltTest(HWND hDlg)
{
	SDLInput_Poll();
	float ax = 0.0f, ay = 0.0f;
	int source = S9X_GB_TILT_SRC_KEYS;
	const TCHAR *hint = GB_TILT_TEST_HINT_KEYS;
	if (s_tiltDlgMode == 1)
	{
		if (SDLInput_GetTiltStick(&ax, &ay)) { source = S9X_GB_TILT_SRC_STICK; hint = GB_TILT_TEST_HINT_STICK; }
		else                                 hint = GB_TILT_TEST_NO_GAMEPAD;
	}
	else if (s_tiltDlgMode == 2)
	{
		if (SDLInput_GetTiltMotion(&ax, &ay)) { source = S9X_GB_TILT_SRC_MOTION; hint = GB_TILT_TEST_HINT_MOTION; }
		else                                  hint = GB_TILT_TEST_NO_MOTION;
	}

	float x, y;
	S9xSGBTiltTarget(TiltKeysHeldNow(), (int)s_tiltDlgSens[0], source, ax, ay, (int)s_tiltDlgSens[s_tiltDlgMode], &x, &y);
	TCHAR text[96], shown[96];
	_sntprintf(text, _countof(text), TEXT("X %+.2f g (%04X)   Y %+.2f g (%04X)"), x, S9xSGBTiltSensorWord(x), y, S9xSGBTiltSensorWord(y));
	text[_countof(text) - 1] = 0;

	// only on a change, so the boxes don't flicker
	GetDlgItemText(hDlg, IDC_GB_TILT_TEST, shown, _countof(shown));
	if (lstrcmp(shown, text))
		SetDlgItemText(hDlg, IDC_GB_TILT_TEST, text);
	hint = _L(hint);
	GetDlgItemText(hDlg, IDC_GB_TILT_TEST_HINT, shown, _countof(shown));
	if (lstrcmp(shown, hint))
		SetDlgItemText(hDlg, IDC_GB_TILT_TEST_HINT, hint);
}

static bool SuperDiscHotkeyShouldFire(int which)
{
	SuperDiscHotkeyGate &g = g_superDiscGate[which];
	const DWORD now = timeGetTime();
	const bool fire = !g.fired || now - g.last > 1100;
	g.fired = true;
	g.last = now;
	return fire;
}

// Held-style hotkeys (Rewind/FastForward/ScopePause) must disengage when their
// chord breaks in ANY order: releasing the modifier first leaves the main key's
// key-up unmatched by MatchesHotkeyBinding (modifiers no longer down), sticking
// the mode on. Match the released key against the binding's key OR its modifiers.
static inline bool HotkeyChordBroken(WORD key, SCustomKey *primary, SCustomKeyExtra *extra)
{
	auto broken = [key](WORD bkey, int bmods) {
		if (bkey == 0 || bkey == VK_ESCAPE)
			return false;
		if (key == bkey)
			return true;
		return (key == VK_MENU    && (bmods & CUSTKEY_ALT_MASK))  ||
		       (key == VK_CONTROL && (bmods & CUSTKEY_CTRL_MASK)) ||
		       (key == VK_SHIFT   && (bmods & CUSTKEY_SHIFT_MASK));
	};
	if (broken(primary->key, primary->modifiers))
		return true;
	if (GUI.AllowMultipleHotkeyBindings) {
		for (int i = 0; i < MAX_EXTRA_BINDS; i++) {
			if (broken(extra->extra[i].key, extra->extra[i].modifiers))
				return true;
		}
	}
	return false;
}

// Master hotkey hold timer state
static DWORD masterKeyDownTime = 0;
static bool masterKeyToggled = false;

static void MasterHotkeyResetTimer()
{
	masterKeyDownTime = 0;
	masterKeyToggled = false;
}

static void WinRequestScreenshot()
{
	Settings.TakeScreenshot = true;
	if (!Settings.StopEmulation && (Settings.ForcedPause || (Settings.Paused && !Settings.FrameAdvance)))
		S9xDoScreenshot(IPPU.RenderedScreenWidth, IPPU.RenderedScreenHeight);
}

// Paused (an open menu pauses too), a layer or backdrop change shows nothing until the next
// frame. Draw it now the run-ahead way: save, emulate one frame with rendering on, restore,
// so resuming re-runs that frame identically. Not under a movie, netplay or rewind.
static void WinRedrawPausedFrame()
{
	if (!(Settings.ForcedPause || Settings.Paused))
		return;
	S9xRedrawFrameInPlace();
}

// A picture as a 24-bit DIB on the clipboard; what names it in the message.
static bool8 WinPictureToClipboard(const uint16 *screen, int pitch, int width, int height, const char *what)
{
	if (!screen || width <= 0 || height <= 0)
		return FALSE;

	// Toggle Backdrop's checker: a PNG that keeps those squares transparent, beside the DIB.
	if (screen == GFX.Screen && S9xScreenHasTransparency())
	{
		std::vector<uint32> bgra((size_t)width * height);
		for (int y = 0; y < height; y++)
		{
			const uint16 *src = screen + y * pitch;
			for (int x = 0; x < width; x++)
			{
				uint32 r, g, b;
				DECOMPOSE_PIXEL(src[x], r, g, b);
				const uint32 a = S9xScreenTransparentAt(x, y) ? 0 : 0xFF;
				bgra[(size_t)y * width + x] = (a << 24) | (((r << 3) | (r >> 2)) << 16) |
				                              (((g << 3) | (g >> 2)) << 8) | ((b << 3) | (b >> 2));
			}
		}
		return CopyViewerImage(GUI.hWnd, width, height, width, bgra.data(), what);
	}

	const int stride = (width * 3 + 3) & ~3;   // DIB rows are DWORD-aligned
	HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + (SIZE_T)stride * height);
	BITMAPINFOHEADER *bi = mem ? (BITMAPINFOHEADER *)GlobalLock(mem) : NULL;
	if (!bi)
	{
		if (mem) GlobalFree(mem);
		S9xMessage(S9X_ERROR, 0, "Failed to copy the screenshot.");
		return FALSE;
	}

	ZeroMemory(bi, sizeof(*bi));
	bi->biSize        = sizeof(*bi);
	bi->biWidth       = width;
	bi->biHeight      = height;   // bottom-up
	bi->biPlanes      = 1;
	bi->biBitCount    = 24;
	bi->biCompression = BI_RGB;
	bi->biSizeImage   = stride * height;

	uint8 *rows = (uint8 *)(bi + 1);
	for (int y = 0; y < height; y++)
	{
		const uint16 *src = screen + y * pitch;
		uint8 *dst = rows + (height - 1 - y) * stride;
		for (int x = 0; x < width; x++)
		{
			uint32 r, g, b;
			DECOMPOSE_PIXEL(src[x], r, g, b);
			*dst++ = (uint8)((b << 3) | (b >> 2));
			*dst++ = (uint8)((g << 3) | (g >> 2));
			*dst++ = (uint8)((r << 3) | (r >> 2));
		}
	}
	GlobalUnlock(mem);

	bool ok = false;
	if (OpenClipboard(GUI.hWnd))
	{
		EmptyClipboard();
		ok = SetClipboardData(CF_DIB, mem) != NULL;   // the clipboard owns mem from here
		CloseClipboard();
	}
	if (!ok)
	{
		GlobalFree(mem);
		S9xMessage(S9X_ERROR, 0, "Failed to copy the screenshot.");
		return FALSE;
	}
	char msg[64];
	snprintf(msg, sizeof(msg), "%s copied to the clipboard", what);
	S9xMessage(S9X_INFO, 0, msg);
	return TRUE;
}

// The main window's screenshot, at the size Save Screenshot writes.
static bool8 WinScreenshotToClipboard(int width, int height)
{
	return WinPictureToClipboard(GFX.Screen, GFX.RealPPL, width, height, "Screenshot");
}

// Same moment as Save Screenshot (the frame's end, or now when paused); only the target differs.
// player: 0 = whichever window is in front (the hotkey), 1 = the main window, 2+ = that player's window.
static void WinRequestClipboardScreenshot(int player)
{
	if (Settings.StopEmulation)
		return;
	if (player == 0)
		player = GBSeatPlayerOfWindow(GetForegroundWindow());
	if (player >= 2)
	{
		GBSeatClipboardPlayer = player;
		S9xScreenshotTarget = GBSeatScreenshotToClipboard;
	}
	else
		S9xScreenshotTarget = WinScreenshotToClipboard;
	WinRequestScreenshot();
}

// The Copy screenshot hotkey: a debug viewer in front (Tile, Tilemap or Sprite Viewer)
// copies its own picture; otherwise a link player's window in front, or the game's screenshot.
// Only this process's windows are asked; player windows are known without asking.
static void WinCopyScreenshotHotkey()
{
	HWND front = GetForegroundWindow();
	DWORD pid = 0;
	if (front && front != GUI.hWnd && !GBSeatPlayerOfWindow(front)
		&& GetWindowThreadProcessId(front, &pid) && pid == GetCurrentProcessId()
		&& SendMessage(front, ViewerCopyMessage(), 0, 0))
		return;
	WinRequestClipboardScreenshot(0);
}

// The Save screenshot hotkey, the same way: a viewer in front saves its selection (or
// its whole picture) to the screenshots folder; otherwise the game's screenshot.
static void WinSaveScreenshotHotkey()
{
	HWND front = GetForegroundWindow();
	DWORD pid = 0;
	if (front && front != GUI.hWnd && GetWindowThreadProcessId(front, &pid) && pid == GetCurrentProcessId()
		&& SendMessage(front, ViewerSaveMessage(), 0, 0))
		return;
	WinRequestScreenshot();
}

// A key pressed in a debug viewer goes to the viewer, never to HandleKeyMessage, unless
// background input polls it there with background keyboard hotkeys on; otherwise the viewer
// takes the Copy and Save screenshot hotkeys here. A plain key typed into an edit box stays text.
static bool WinViewerTakesHotkey(const MSG &msg)
{
	const bool polled = GUI.BackgroundInput && !GUI.InactivePause && GUI.BackgroundKeyHotkeys;
	if ((msg.message != WM_KEYDOWN && msg.message != WM_SYSKEYDOWN) || polled)
		return false;
	HWND root = GetAncestor(msg.hwnd, GA_ROOT);
	if (!root || root == GUI.hWnd)
		return false;

	int modifiers = 0;
	if (GetAsyncKeyState(VK_MENU) & 0x8000)
		modifiers |= CUSTKEY_ALT_MASK;
	if (GetAsyncKeyState(VK_CONTROL) & 0x8000)
		modifiers |= CUSTKEY_CTRL_MASK;
	if (GetAsyncKeyState(VK_SHIFT) & 0x8000)
		modifiers |= CUSTKEY_SHIFT_MASK;
	const bool copy = MatchesHotkeyBinding((WORD)msg.wParam, modifiers, &CustomKeys.CopyScreenShot, &CustomKeysExtra.CopyScreenShot);
	if (!copy && !MatchesHotkeyBinding((WORD)msg.wParam, modifiers, &CustomKeys.SaveScreenShot, &CustomKeysExtra.SaveScreenShot))
		return false;

	TCHAR cls[16] = {};
	GetClassName(msg.hwnd, cls, 16);
	if (!(modifiers & (CUSTKEY_ALT_MASK | CUSTKEY_CTRL_MASK)) && !lstrcmpi(cls, TEXT("Edit")))
		return false;
	return SendMessage(root, copy ? ViewerCopyMessage() : ViewerSaveMessage(), 0, 0) != 0;
}

// A Tools hotkey pressed in a tool or Tool Window (the game window has HandleKeyMessage):
// the same menu command, so a tool in another Tool Window comes forward on its tab.
static bool WinToolTakesHotkey(const MSG &msg)
{
	const bool polled = GUI.BackgroundInput && !GUI.InactivePause && GUI.BackgroundKeyHotkeys;
	if ((msg.message != WM_KEYDOWN && msg.message != WM_SYSKEYDOWN) || polled || !GUI.HotkeysActive)
		return false;
	if (GetAncestor(msg.hwnd, GA_ROOT) == GUI.hWnd || !ToolWindows_Owns(msg.hwnd))
		return false;

	int modifiers = 0;
	if (GetAsyncKeyState(VK_MENU) & 0x8000)
		modifiers |= CUSTKEY_ALT_MASK;
	if (GetAsyncKeyState(VK_CONTROL) & 0x8000)
		modifiers |= CUSTKEY_CTRL_MASK;
	if (GetAsyncKeyState(VK_SHIFT) & 0x8000)
		modifiers |= CUSTKEY_SHIFT_MASK;
	for (int slot = 0; slot < TOOL_HOTKEY_COUNT; slot++)
	{
		ToolHotkey tool;
		if (!ToolWindows_Hotkey(slot, &tool) || !MatchesHotkeyBinding((WORD)msg.wParam, modifiers, tool.key, tool.extra))
			continue;
		// Typing in a field keeps its plain keys.
		TCHAR cls[32] = {};
		GetClassName(msg.hwnd, cls, _countof(cls));
		if (!(modifiers & (CUSTKEY_ALT_MASK | CUSTKEY_CTRL_MASK)) &&
		    (!lstrcmpi(cls, TEXT("Edit")) || !_tcsnicmp(cls, TEXT("RichEdit"), 8)))
			return false;
		if (!(msg.lParam & (1 << 30)))   // not a held key's repeats
			PostMenuCommand(tool.command);
		return true;
	}
	return false;
}

// SFC-Box keyswitch rows follow the physical panel left-to-right; values are
// the port 80h bit the position grounds (the relay-off position is omitted).
// Order of Emulation -> Super Famicom Box -> Keyswitch and its hotkeys.
static const uint8 sfcbox_keyswitch_map[5] = { 4, 0, 1, 2, 3 };
static const char *sfcbox_keyswitch_names[5] = { "Options", "OFF", "ON", "Check Play", "Self Test" };

// Super Game Boy Color has no link cable yet: every session start refuses
// while it is the picked Game Boy Model, and the submenu hides with it.
static bool GBLinkBlockedBySgbc ()
{
	return S9xNormalizeGBBootPolicy (Settings.GBBootPolicy) == S9X_GBBOOT_SGBC;
}

// A held link hotkey re-fires (key auto-repeat, plus the background-input
// scanner a new session switches on mid-press): gate to one shot per press.
struct SLinkHotkeyGate { WPARAM key; DWORD lastSeen; };
static SLinkHotkeyGate linkHotkeyGate[4];

static bool LinkHotkeyPressEdge (WPARAM key)
{
	const DWORD now = timeGetTime ();
	int oldest = 0;
	for (int i = 0; i < 4; i++)
	{
		if (linkHotkeyGate[i].key == key)
		{
			// Refreshed on every blocked repeat; the timeout only re-arms
			// a key whose key-up landed in another window.
			const bool held = (now - linkHotkeyGate[i].lastSeen) <= 1500;
			linkHotkeyGate[i].lastSeen = now;
			return !held;
		}
		if (linkHotkeyGate[i].lastSeen < linkHotkeyGate[oldest].lastSeen)
			oldest = i;
	}
	linkHotkeyGate[oldest].key      = key;
	linkHotkeyGate[oldest].lastSeen = now;
	return true;
}

static void LinkHotkeyRelease (WPARAM key)
{
	for (int i = 0; i < 4; i++)
		if (linkHotkeyGate[i].key == key)
		{
			linkHotkeyGate[i].key      = 0;
			linkHotkeyGate[i].lastSeen = 0;
		}
}

// Video > Show Input and the Show pressed keys hotkey.
static void ToggleInputDisplay ()
{
	Settings.DisplayPressedKeys = Settings.DisplayPressedKeys?0:2;

	if(Settings.DisplayPressedKeys==2)
		S9xMessage(S9X_INFO, S9X_MOVIE_INFO, INPUT_INFO_DISPLAY_ENABLED);
	else
		S9xMessage(S9X_INFO, S9X_MOVIE_INFO, INPUT_INFO_DISPLAY_DISABLED);
}

// Video > 3D View: on, the picture's layers stacked in 3D; off, the picture as ever.
static void Toggle3DView ()
{
	if (WinSet3DView(!Win3DView()))
		S9xMessage(S9X_INFO, S9X_MOVIE_INFO, Win3DView() ? VIDEO_INFO_3D_VIEW_ON : VIDEO_INFO_3D_VIEW_OFF);
}

int HandleKeyMessage(WPARAM wParam, LPARAM lParam)
{
	auto MatchesAnyBinding = [](WPARAM wParam, WORD primary, const WORD* extra) -> bool {
		if (primary != 0 && primary != VK_ESCAPE && wParam == primary) return true;
		if (GUI.AllowMultipleBindings) {
			for (int i = 0; i < MAX_EXTRA_BINDS; i++) {
				if (extra[i] != 0 && extra[i] != VK_ESCAPE && wParam == extra[i]) return true;
			}
		}
		return false;
	};

	// Master hotkey toggle: hold for 2 seconds to toggle hotkeys on/off
	if (GUI.MasterHotkeyEnabled && CustomKeys.MasterHotkey.key != 0
		&& CustomKeys.MasterHotkey.key != VK_ESCAPE)
	{
		if (wParam == CustomKeys.MasterHotkey.key)
		{
			DWORD now = timeGetTime();
			if (masterKeyDownTime == 0)
			{
				masterKeyDownTime = now;
				masterKeyToggled = false;
			}
			else if (!masterKeyToggled && (now - masterKeyDownTime >= 2000))
			{
				GUI.HotkeysActive = !GUI.HotkeysActive;
				S9xSetInfoString(GUI.HotkeysActive ? "Hotkeys: ON" : "Hotkeys: OFF");
				masterKeyToggled = true;
			}
			return 1; // master key never triggers other hotkeys
		}

		// If hotkeys are not active, suppress all other hotkey processing
		if (!GUI.HotkeysActive)
			return 1;
	}

	// update toggles
	for (int J = 0; J < 5; J++)
	{
		extern bool S9xGetState (WORD KeyIdent);
		extern bool AnyBindPressed(WORD primary, const WORD* extra);
		if(Joypad[J].Enabled && (!S9xGetState(Joypad[J+8].Autohold) || AnyBindPressed(0, JoypadExtra[J+8].Left))) // enabled and Togglify
		{
			SJoypad & p = ToggleJoypadStorage[J];
			if(MatchesAnyBinding(wParam, Joypad[J].L, JoypadExtra[J].L)) p.L = !p.L;
			if(MatchesAnyBinding(wParam, Joypad[J].R, JoypadExtra[J].R)) p.R = !p.R;
			if(MatchesAnyBinding(wParam, Joypad[J].A, JoypadExtra[J].A)) p.A = !p.A;
			if(MatchesAnyBinding(wParam, Joypad[J].B, JoypadExtra[J].B)) p.B = !p.B;
			if(MatchesAnyBinding(wParam, Joypad[J].Y, JoypadExtra[J].Y)) p.Y = !p.Y;
			if(MatchesAnyBinding(wParam, Joypad[J].X, JoypadExtra[J].X)) p.X = !p.X;
			if(MatchesAnyBinding(wParam, Joypad[J].Start, JoypadExtra[J].Start)) p.Start = !p.Start;
			if(MatchesAnyBinding(wParam, Joypad[J].Select, JoypadExtra[J].Select)) p.Select = !p.Select;
			if(MatchesAnyBinding(wParam, Joypad[J].Left, JoypadExtra[J].Left)) p.Left = !p.Left;
			if(MatchesAnyBinding(wParam, Joypad[J].Right, JoypadExtra[J].Right)) p.Right = !p.Right;
			if(MatchesAnyBinding(wParam, Joypad[J].Up, JoypadExtra[J].Up)) p.Up = !p.Up;
			if(MatchesAnyBinding(wParam, Joypad[J].Down, JoypadExtra[J].Down)) p.Down = !p.Down;
			if(!Settings.UpAndDown)
			{
				if(p.Left && p.Right)
					p.Left = p.Right = false;
				if(p.Up && p.Down)
					p.Up = p.Down = false;
			}
		}
		if(Joypad[J].Enabled && (!S9xGetState(Joypad[J+8].Autofire) || AnyBindPressed(0, JoypadExtra[J+8].Down))) // enabled and turbo-togglify (TurboTog)
		{
			SJoypad & p = TurboToggleJoypadStorage[J];
			if(MatchesAnyBinding(wParam, Joypad[J].L, JoypadExtra[J].L)) p.L = !p.L;
			if(MatchesAnyBinding(wParam, Joypad[J].R, JoypadExtra[J].R)) p.R = !p.R;
			if(MatchesAnyBinding(wParam, Joypad[J].A, JoypadExtra[J].A)) p.A = !p.A;
			if(MatchesAnyBinding(wParam, Joypad[J].B, JoypadExtra[J].B)) p.B = !p.B;
			if(MatchesAnyBinding(wParam, Joypad[J].Y, JoypadExtra[J].Y)) p.Y = !p.Y;
			if(MatchesAnyBinding(wParam, Joypad[J].X, JoypadExtra[J].X)) p.X = !p.X;
			if(MatchesAnyBinding(wParam, Joypad[J].Start, JoypadExtra[J].Start)) p.Start = !p.Start;
			if(MatchesAnyBinding(wParam, Joypad[J].Select, JoypadExtra[J].Select)) p.Select = !p.Select;
			if(MatchesAnyBinding(wParam, Joypad[J].Left, JoypadExtra[J].Left)) p.Left = !p.Left;
			if(MatchesAnyBinding(wParam, Joypad[J].Right, JoypadExtra[J].Right)) p.Right = !p.Right;
			if(MatchesAnyBinding(wParam, Joypad[J].Up, JoypadExtra[J].Up)) p.Up = !p.Up;
			if(MatchesAnyBinding(wParam, Joypad[J].Down, JoypadExtra[J].Down)) p.Down = !p.Down;
			if(!Settings.UpAndDown)
			{
				if(p.Left && p.Right)
					p.Left = p.Right = false;
				if(p.Up && p.Down)
					p.Up = p.Down = false;
			}
		}
		if(MatchesAnyBinding(wParam, Joypad[J+8].ClearAll, JoypadExtra[J+8].Right)) // clear all
		{
			{
				SJoypad & p = ToggleJoypadStorage[J];
				p.L = false;
				p.R = false;
				p.A = false;
				p.B = false;
				p.Y = false;
				p.X = false;
				p.Start = false;
				p.Select = false;
				p.Left = false;
				p.Right = false;
				p.Up = false;
				p.Down = false;
			}
			{
				SJoypad & p = TurboToggleJoypadStorage[J];
				p.L = false;
				p.R = false;
				p.A = false;
				p.B = false;
				p.Y = false;
				p.X = false;
				p.Start = false;
				p.Select = false;
				p.Left = false;
				p.Right = false;
				p.Up = false;
				p.Down = false;
			}
		}
	}


	// Helper: check if a key+modifier combo matches a hotkey (primary or extra bindings)
	#define HKmatch(field) (MatchesHotkeyBinding(wParam, modifiers, &CustomKeys.field, &CustomKeysExtra.field))

	bool hitHotKey = false;

    // if this is not a gamepad press and background hotkeys are disabled, skip it if we do not have focus
    // (a link session's player windows count as ours)
    if (!GUI.BackgroundKeyHotkeys && !(wParam & 0x8000) && GUI.hWnd != GetForegroundWindow()
        && !GBSeatPlayerOfWindow(GetForegroundWindow()))
    {
        return 0;
    }

	if(!(wParam == 0 || wParam == VK_ESCAPE)) // if it's the 'disabled' key, it's never pressed as a hotkey
	{
		int modifiers = 0;
		if(GetAsyncKeyState(VK_MENU) & 0x8000)
			modifiers |= CUSTKEY_ALT_MASK;
		if(GetAsyncKeyState(VK_CONTROL) & 0x8000)
			modifiers |= CUSTKEY_CTRL_MASK;
		if(GetAsyncKeyState(VK_SHIFT) & 0x8000)
			modifiers |= CUSTKEY_SHIFT_MASK;

		{
			for(int i = 0 ; i < SAVE_SLOTS_PER_BANK; i++)
			{
				if(MatchesHotkeyBinding(wParam, modifiers, &CustomKeys.Save[i], &CustomKeysExtra.Save[i]))
				{
					FreezeUnfreezeSlot (GUI.CurrentSaveBank * SAVE_SLOTS_PER_BANK + i, true);
					hitHotKey = true;
				}
				if(MatchesHotkeyBinding(wParam, modifiers, &CustomKeys.Load[i], &CustomKeysExtra.Load[i]))
				{
					FreezeUnfreezeSlot (GUI.CurrentSaveBank * SAVE_SLOTS_PER_BANK + i, false);
					hitHotKey = true;
				}
			}

			if(HKmatch(SlotSave))
			{
				FreezeUnfreezeSlot (GUI.CurrentSaveBank * SAVE_SLOTS_PER_BANK + GUI.CurrentSaveSlot, true);
				hitHotKey = true;
			}
			if(HKmatch(SlotLoad))
			{
				FreezeUnfreezeSlot (GUI.CurrentSaveBank * SAVE_SLOTS_PER_BANK + GUI.CurrentSaveSlot, false);
				hitHotKey = true;
			}
            if(HKmatch(DialogSave))
            {
                FreezeUnfreezeDialogPreview(true);
                hitHotKey = true;
            }
            if(HKmatch(DialogLoad))
            {
                FreezeUnfreezeDialogPreview(false);
                hitHotKey = true;
            }
			if(HKmatch(SlotPlus))
			{
				GUI.CurrentSaveSlot++;
				if(GUI.CurrentSaveSlot > LAST_SAVE_SLOT_IN_BANK)
					GUI.CurrentSaveSlot = 0;

				ShowStatusSlotInfo();

				hitHotKey = true;
			}
			if(HKmatch(SlotMinus))
			{
				GUI.CurrentSaveSlot--;
				if(GUI.CurrentSaveSlot < 0)
					GUI.CurrentSaveSlot = 9;

				ShowStatusSlotInfo();

				hitHotKey = true;
			}
			if(HKmatch(BankPlus))
			{
				GUI.CurrentSaveBank++;
				if (GUI.CurrentSaveBank > LAST_SAVE_BANK)
					GUI.CurrentSaveBank = 0;

                ShowStatusSlotInfo();

				hitHotKey = true;
			}
			if(HKmatch(BankMinus))
			{
				GUI.CurrentSaveBank--;
				if (GUI.CurrentSaveBank < 0)
					GUI.CurrentSaveBank = 9;

                ShowStatusSlotInfo();

				hitHotKey = true;
			}
		}


		if(HKmatch(FrameAdvance))
		{
#ifdef RETROACHIEVEMENTS_SUPPORT
			if (RA_IsHardcoreModeActive())
			{
				S9xSetInfoString("Frame advance is not allowed in Hardcore mode");
				hitHotKey = true;
			}
			else
#endif
			{
			static DWORD lastTime = 0;
			if((timeGetTime() - lastTime) > 20)
			{
				lastTime = timeGetTime();
				if(Settings.Paused || GUI.FASkipsNonInput)
				{
					prevPadReadFrame = (uint32)-1;
					Settings.Paused = false;
					S9xMouseOn();
					GUI.IgnoreNextMouseMove = true;
					Settings.Paused = true;

					Settings.FrameAdvance = true;
					GUI.FrameAdvanceJustPressed = 2;
					// kick the main thread out of GetMessage (just in case)
					SendMessage(GUI.hWnd, WM_NULL, 0, 0);
				}
				else
				{
					Settings.Paused = true;
				}

				CenterCursor();
			}

			hitHotKey = true;
			}
		}
		if(HKmatch(FrameCount))
		{
			if (S9xMovieActive()
#ifdef NETPLAY_SUPPORT
			|| Settings.NetPlay
#endif
			)
				S9xMovieToggleFrameDisplay ();
			else
				S9xMessage(S9X_INFO, S9X_MOVIE_INFO, MOVIE_ERR_NOFRAMETOGGLE);
			hitHotKey = true;
		}
		if(HKmatch(Pause))
		{
			Settings.Paused = Settings.Paused ^ true;
			Settings.FrameAdvance = false;
			GUI.FrameAdvanceJustPressed = 0;
			CenterCursor();
			if(!Settings.Paused)
				S9xMouseOn();
			hitHotKey = true;
		}
		if(HKmatch(ReadOnly))
		{
			if (S9xMovieActive())
				S9xMovieToggleRecState();
			else
				S9xMessage(S9X_INFO, S9X_MOVIE_INFO, MOVIE_ERR_NOREADONLYTOGGLE);
			hitHotKey = true;
		}
		// The TV remote's keys send while held; the joypad poll reports them to the core.
		for (int k = 0; k < TVREMOTE_HOTKEYS; k++)
			if (HKmatch(TvRemote[k]))
			{
				g_tvRemoteHotkeyHeld[k] = true;
				hitHotKey = true;
			}
		// Fast-forward is allowed in RA hardcore mode (only slowdown,
		// rewind, states and cheats are restricted).
		if(HKmatch(FastForward))
		{
			if(!Settings.TurboMode)
				S9xMessage (S9X_INFO, S9X_TURBO_MODE, WINPROC_TURBOMODE_TEXT);
			Settings.TurboMode = TRUE;
			hitHotKey = true;
		}
		if(HKmatch(FastForwardToggle))
		{
			Settings.TurboMode ^= TRUE;
			if (Settings.TurboMode)
				S9xMessage (S9X_INFO, S9X_TURBO_MODE,
				WINPROC_TURBOMODE_ON);
			else
				S9xMessage (S9X_INFO, S9X_TURBO_MODE,
				WINPROC_TURBOMODE_OFF);
			hitHotKey = true;
		}
		if(HKmatch(InsertCoin))
		{
			// Front-panel coin switch of whichever coin-op supervisor is
			// running: the Super Famicom Box's KROM or the NSS's Z80.
			if (SFCBox.Active)
			{
				S9xSFCBoxInsertCoin();
				S9xMessage(S9X_INFO, S9X_INFO, "Coin inserted");
			}
			else if (NSS.Active)
			{
				S9xNSSInsertCoin(0);
				S9xMessage(S9X_INFO, S9X_INFO, "Coin inserted");
			}
			hitHotKey = true;
		}
		{
			// Session toggles fire once per press, like their menu items
			// fire once per click — a repeat would flip the session back.
			int linkWhat = -3;
			if      (HKmatch(Link2P))          linkWhat = 2;
			else if (HKmatch(Link3P))          linkWhat = 3;
			else if (HKmatch(Link4P))          linkWhat = 4;
			else if (HKmatch(LinkOtherGame))   linkWhat = 0;
			else if (HKmatch(LinkSplitToggle)) linkWhat = -1;
			else if (HKmatch(LinkEnd))         linkWhat = -2;
			if (linkWhat != -3)
			{
				hitHotKey = true;
				if (LinkHotkeyPressEdge (wParam))
					WinGBLinkHotkey (linkWhat);
			}
		}
		{
			// Input -> Barcodes, through its menu items so a greyed one stays
			// greyed for its key. Once per press: a repeat would flip Connect
			// back, reopen the dialog or hand the card over again.
			UINT barcodeCommand = 0;
			if      (HKmatch(BarcodeConnect)) barcodeCommand = ID_INPUT_BARCODE_CONNECT;
			else if (HKmatch(BarcodeScan))    barcodeCommand = ID_INPUT_BARCODE_SCAN;
			else if (HKmatch(BarcodeRescan))  barcodeCommand = ID_INPUT_BARCODE_RESCAN;
			if (barcodeCommand)
			{
				hitHotKey = true;
				if (LinkHotkeyPressEdge (wParam))
					PostMenuCommand (barcodeCommand);
			}
		}
		for (int ksp = 0; ksp < 5; ksp++)
		{
			// SFC-Box rotary keyswitch positions (panel order 1/OFF/ON/2/3),
			// through Emulation -> Super Famicom Box -> Keyswitch.
			if(HKmatch(SFCBoxKeyswitch[ksp]))
			{
				SendMenuCommand(ID_SFCBOX_KEYSWITCH0 + ksp);
				hitHotKey = true;
			}
		}
		// SFC-Box push switches and slots, through the menu like the NSS panel.
		if(HKmatch(SFCBoxReset))     { SendMenuCommand(ID_SFCBOX_RESET);     hitHotKey = true; }
		if(HKmatch(SFCBoxTVGame))    { SendMenuCommand(ID_SFCBOX_TVGAME);    hitHotKey = true; }
		if(HKmatch(SFCBoxPowerOff))  { SendMenuCommand(ID_SFCBOX_POWER_OFF); hitHotKey = true; }
		for(int sfcm = 0; sfcm < 2; sfcm++)
		{
			if(!HKmatch(SFCBoxMountEject[sfcm]))
				continue;
			SendMenuCommand(ID_SFCBOX_SLOT0 + sfcm);
			hitHotKey = true;
		}
		// Nintendo Super System front panel. Sent as menu commands so a key
		// and its menu entry cannot drift apart, and so an entry the menu has
		// greyed (ejecting the last cartridge, or no cabinet running) stays
		// greyed for the key too.
		if(HKmatch(NSSCoin2))        { SendMenuCommand(ID_NSS_COIN2);        hitHotKey = true; }
		if(HKmatch(NSSService))      { SendMenuCommand(ID_NSS_SERVICE);      hitHotKey = true; }
		if(HKmatch(NSSInstructions)) { SendMenuCommand(ID_NSS_INSTRUCTIONS); hitHotKey = true; }
		if(HKmatch(NSSPageUp))       { SendMenuCommand(ID_NSS_PAGEUP);       hitHotKey = true; }
		if(HKmatch(NSSPageDown))     { SendMenuCommand(ID_NSS_PAGEDOWN);     hitHotKey = true; }
		if(HKmatch(NSSRestart))      { SendMenuCommand(ID_NSS_RESTART);      hitHotKey = true; }
		for(int nssg = 0; nssg < 3; nssg++)
		{
			if(!HKmatch(NSSGame[nssg]))
				continue;
			SendMenuCommand(ID_NSS_GAME1 + nssg);
			hitHotKey = true;
		}
		for(int nssm = 0; nssm < 3; nssm++)
		{
			if(!HKmatch(NSSMountEject[nssm]))
				continue;
			SendMenuCommand(ID_NSS_EJECT0 + nssm);
			hitHotKey = true;
		}
		// Super Disc drive, through the menu so its greying applies to the keys.
		if(HKmatch(SuperDiscInsert))
		{
			if(SuperDiscHotkeyShouldFire(0))
			{
				SendMenuCommand(ID_SUPERDISC_INSERT);
				g_superDiscGate[0].last = timeGetTime();	// the picker may have been up a while
			}
			hitHotKey = true;
		}
		if(HKmatch(SuperDiscEject))
		{
			if(SuperDiscHotkeyShouldFire(1))
				SendMenuCommand(ID_SUPERDISC_EJECT);
			hitHotKey = true;
		}
		if(HKmatch(ShowPressed))
		{
			ToggleInputDisplay();
			hitHotKey = true;
		}
		// Video > 3D Display: the two switches fire once per press, not on the key's repeat.
		if(HKmatch(View3D))
		{
			if (LinkHotkeyPressEdge (wParam))
				Toggle3DView();
			hitHotKey = true;
		}
		if(HKmatch(View3DOSD))
		{
			if (LinkHotkeyPressEdge (wParam) && Win3DView())   // greyed in the menu with 3D off
				WinSet3DViewFrames(!Win3DViewFrames());
			hitHotKey = true;
		}
		if(HKmatch(View3DReset))
		{
			WinReset3DView();
			hitHotKey = true;
		}
		if(HKmatch(SaveScreenShot))
		{
			WinSaveScreenshotHotkey();
		}
		if(HKmatch(CopyScreenShot))
		{
			WinCopyScreenshotHotkey();
		}
		if(HKmatch(ScopePause))
		{
			GUI.superscope_pause = 1;
			hitHotKey = true;
		}
		if(HKmatch(ScopeTurbo))
		{
			GUI.superscope_turbo = 1;
			hitHotKey = true;
		}
		if(HKmatch(SkipDown))
		{
			if (Settings.SkipFrames <= 1)
				Settings.SkipFrames = AUTO_FRAMERATE;
			else
				if (Settings.SkipFrames != AUTO_FRAMERATE)
					Settings.SkipFrames--;

				if (Settings.SkipFrames == AUTO_FRAMERATE)
					S9xSetInfoString (WINPROC_AUTOSKIP);
				else
				{
					sprintf (InfoString, WINPROC_FRAMESKIP,
						Settings.SkipFrames - 1);
					S9xSetInfoString (InfoString);
				}
			hitHotKey = true;
		}
		if(HKmatch(SkipUp))
		{
			if (Settings.SkipFrames == AUTO_FRAMERATE)
				Settings.SkipFrames = 1;
			else
				if (Settings.SkipFrames < 10)
					Settings.SkipFrames++;

				if (Settings.SkipFrames == AUTO_FRAMERATE)
					S9xSetInfoString (WINPROC_AUTOSKIP);
				else
				{
					sprintf (InfoString, WINPROC_FRAMESKIP,
						Settings.SkipFrames - 1);
					S9xSetInfoString (InfoString);
				}
			hitHotKey = true;
		}
		if(HKmatch(SpeedDown))
		{
			// Increase emulated frame time
			int i;
			for(i=1; FrameTimings[i]<Settings.FrameTime; ++i)
				;
#ifdef RETROACHIEVEMENTS_SUPPORT
			// Hardcore allows running faster than 100%, never slower.
			if (RA_IsHardcoreModeActive() &&
				FrameTimings[i+1] > (Settings.PAL ? Settings.FrameTimePAL : Settings.FrameTimeNTSC))
			{
				S9xSetInfoString("Slow motion is not allowed in Hardcore mode");
			}
			else
#endif
			{
				Settings.FrameTime = FrameTimings[i+1];
				ResetFrameTimer ();
				sprintf (InfoString, "Speed: %.0f%% (%.1f ms/frame)", ((Settings.PAL?Settings.FrameTimePAL:Settings.FrameTimeNTSC) * 100.0f) / (float)Settings.FrameTime, Settings.FrameTime*0.001f);
				S9xSetInfoString (InfoString);
			}
			hitHotKey = true;
		}
		if(HKmatch(SpeedUp))
		{
			// Decrease emulated frame time
			int i;
			for(i=1; FrameTimings[i]<Settings.FrameTime; ++i)
				;
			Settings.FrameTime = FrameTimings[i-1];

			ResetFrameTimer ();
			sprintf (InfoString, "Speed: %.0f%% (%.1f ms/frame)", ((Settings.PAL?Settings.FrameTimePAL:Settings.FrameTimeNTSC) * 100.0f) / (float)Settings.FrameTime, Settings.FrameTime*0.001f);
			S9xSetInfoString (InfoString);
			hitHotKey = true;
		}
		if(HKmatch(ResetSpeed))
		{
			Settings.FrameTime = Settings.PAL ? Settings.FrameTimePAL : Settings.FrameTimeNTSC;
			ResetFrameTimer ();
			sprintf (InfoString, "Speed: 100%% (%.1f ms/frame)", Settings.FrameTime*0.001f);
			S9xSetInfoString (InfoString);
			hitHotKey = true;
		}
		bool gbCartLoaded = (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive);
		if(HKmatch(BGL1))
		{
			if (gbCartLoaded)
				PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(ID_DEBUG_GB_SHOW_BG),(LPARAM)(NULL));
			else
				PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(ID_DEBUG_SHOW_BG1),(LPARAM)(NULL));
		}
		if(HKmatch(BGL2))
		{
			if (gbCartLoaded)
				PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(ID_DEBUG_GB_SHOW_WIN),(LPARAM)(NULL));
			else
				PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(ID_DEBUG_SHOW_BG2),(LPARAM)(NULL));
		}
		if(HKmatch(BGL3))
			PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(ID_DEBUG_SHOW_BG3),(LPARAM)(NULL));
		if(HKmatch(BGL4))
			PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(ID_DEBUG_SHOW_BG4),(LPARAM)(NULL));
		if(HKmatch(BGL5))
		{
			if (gbCartLoaded)
				PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(ID_DEBUG_GB_SHOW_OBJ),(LPARAM)(NULL));
			else
				PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(ID_DEBUG_SHOW_SPRITES),(LPARAM)(NULL));
		}
		if(HKmatch(ResetGame))
		{
			PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(ID_EMULATION_HARD_RESET),(LPARAM)(NULL));
		}
		if(HKmatch(SoftReset))
		{
			PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(ID_EMULATION_SOFT_RESET),(LPARAM)(NULL));
		}
		if(HKmatch(ToggleCheats))
		{
			PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(ID_CHEAT_APPLY),(LPARAM)(NULL));
		}
		if(HKmatch(JoypadSwap))
		{
			if(!S9xMoviePlaying())
			{
				S9xApplyCommand(S9xGetCommandT("SwapJoypads"),1,0);
			}
		}
		if(HKmatch(SwitchControllers))
		{
			if((!S9xMovieActive() || !S9xMovieGetFrameCounter()))
			{
//				int prevControllerOption = GUI.ControllerOption;
//				do {
					++GUI.ControllerOption %= SNES_MAX_CONTROLLER_OPTIONS;
//				} while(!((1<<GUI.ControllerOption) & GUI.ValidControllerOptions) && prevControllerOption != GUI.ControllerOption);

				ChangeInputDevice();

				if (GUI.ControllerOption == SNES_MOUSE || GUI.ControllerOption == SNES_MOUSE_SWAPPED)
					CenterCursor();

				S9xReportControllers();
			}
		}
		if(HKmatch(QuitS9X))
		{
			PostMessage(GUI.hWnd,WM_CLOSE,(WPARAM)NULL,(LPARAM)(NULL));
		}
        if(HKmatch(Rewind))
		{
			bool rewindAllowed = GUI.rewindBufferSize != 0
#ifdef NETPLAY_SUPPORT
				&& !Settings.NetPlay
#endif
#ifdef RETROACHIEVEMENTS_SUPPORT
				&& !RA_IsHardcoreModeActive()
#endif
				;
			bool firstPress = !rewindKeyHeld;
			if (firstPress)
			{
				rewindKeyHeld = true;
				rewindKeyTime = timeGetTime();
			}
			if (Settings.Paused && !Settings.StopEmulation && rewindAllowed)
			{
				// Paused: a tap is a reverse frame advance, exactly one frame back
				// regardless of the snapshot granularity. Rides the regular
				// frame-advance machinery to run/render the stepped frame.
				if (firstPress && !Settings.Rewinding)
				{
					reverseFrameAdvance = true;
					Settings.FrameAdvance = true;
					GUI.FrameAdvanceJustPressed = 2;
					// kick the main thread out of GetMessage (just in case)
					SendMessage(GUI.hWnd, WM_NULL, 0, 0);
				}
				// Held: rewind at frame rate, not one step per key repeat.
				else if (timeGetTime() - rewindKeyTime >= 250 && !stateMan.empty())
					Settings.Rewinding = true;
			}
			else
			{
#ifdef RETROACHIEVEMENTS_SUPPORT
				if (GUI.rewindBufferSize && RA_IsHardcoreModeActive())
				{
					S9xSetInfoString("Rewind is not allowed in Hardcore mode");
				}
				else
#endif
				{
					if(!Settings.Rewinding)
						S9xMessage (S9X_INFO, 0, GUI.rewindBufferSize?WINPROC_REWINDING_TEXT:WINPROC_REWINDING_DISABLED);
					Settings.Rewinding = true;
				}
			}
			hitHotKey = true;
        }

		if(HKmatch(SaveFileSelect))
		{
			FreezeUnfreezeDialog(TRUE);
			hitHotKey = true;
		}
		if(HKmatch(LoadFileSelect))
		{
			FreezeUnfreezeDialog(FALSE);
			hitHotKey = true;
		}

		if(HKmatch(Mute))
		{
			S9xSetMuted(!GUI.Mute);
			hitHotKey = true;
		}

		// Steps through Emulation Settings' Toggle backdrop list, not every backdrop.
		if(HKmatch(ToggleBackdrop))
		{
			S9xSetBackdropStep(WinNextBackdropStep(S9xGetBackdropStep()));
			WinRedrawPausedFrame();
            hitHotKey = true;
		}

        if(HKmatch(AspectRatio))
        {
            if (GUI.AspectWidth == ASPECT_WIDTH_4_3)
            {
                GUI.AspectWidth = ASPECT_WIDTH_8_7;
            }
            else
            {
                GUI.AspectWidth = ASPECT_WIDTH_4_3;
            }
            hitHotKey = true;
        }
        for(int slot = 0; slot < TOOL_HOTKEY_COUNT; slot++)
        {
            // Tools menu entries, sent through the menu so a greyed tool stays
            // shut and the cheat tools keep their hardcore warning.
            ToolHotkey tool;
            if(!ToolWindows_Hotkey(slot, &tool) || !MatchesHotkeyBinding(wParam, modifiers, tool.key, tool.extra))
                continue;
            PostMenuCommand(tool.command);
            hitHotKey = true;
        }
        if(HKmatch(BiosManager))
        {
            // Through the menu command so the save + GB reload it does aren't
            // duplicated here.
            SendMenuCommand(ID_FILE_BIOSMANAGER);
            hitHotKey = true;
        }
        for(int gbm = 0; gbm < GB_MODEL_HOTKEYS; gbm++)
        {
            if(!HKmatch(GBModel[gbm]))
                continue;
            // Same route as clicking the menu entry: it saves the choice and
            // reloads the cart on the new console. Posted, not sent, so the
            // reload and hard reset run from the message loop rather than
            // nested inside key handling.
            //
            // Going through the menu is also the whole gate. PostMenuCommand
            // refreshes the menu state and drops the command if the entry is
            // greyed (missing BIOS, or a cart the console cannot take), or
            // missing entirely because no Game Boy content is loaded - so the
            // key can never reach a console the menu would not let you pick.
            PostMenuCommand(ID_EMULATION_BIOS_POLICY0 + S9xGBModelHotkeys[gbm].policy);
            hitHotKey = true;
        }
        // Tilt hotkeys only while a cart with a tilt sensor (MBC7) is loaded.
        if((Settings.SuperGameBoy || Settings.SGB_BIOSModeActive) && S9xSGBCartHasTilt())
        {
            for(int t = 0; t < 4; t++)
            {
                if(!HKmatch(GBTilt[t]))
                    continue;
                g_gbTiltHeld |= 1u << t;
                hitHotKey = true;
            }
            if(HKmatch(GBTiltFlip))
            {
                if(!g_gbTiltOnce[0])
                {
                    g_gbTiltOnce[0] = true;
                    S9xSGBTiltFlip();
                }
                hitHotKey = true;
            }
            for(int d = 0; d < 2; d++)
            {
                if(!HKmatch(GBTiltSens[d]))
                    continue;
                if(!g_gbTiltOnce[1 + d])
                {
                    g_gbTiltOnce[1 + d] = true;
                    g_gbTiltSensDue[d] = timeGetTime() + 400;
                    StepTiltSensitivity(d == 0 ? 10 : -10);
                }
                hitHotKey = true;
            }
            if(HKmatch(GBTiltMode))
            {
                if(!g_gbTiltOnce[3])
                {
                    g_gbTiltOnce[3] = true;
                    StepTiltMode();
                }
                hitHotKey = true;
            }
        }

		//if(wParam == CustomKeys.BGLHack.key
		//&& modifiers == CustomKeys.BGLHack.modifiers)
		//{
		//	Settings.BGLayering = !Settings.BGLayering;
		//	S9xDisplayStateChange (WINPROC_BGHACK,
		//		Settings.BGLayering);
		//}
		//if(wParam == CustomKeys.InterpMode7.key
		//&& modifiers == CustomKeys.InterpMode7.modifiers)
		//{
		//	Settings.Mode7Interpolate ^= TRUE;
		//	S9xDisplayStateChange (WINPROC_MODE7INTER,
		//		Settings.Mode7Interpolate);
		//}

		if(HKmatch(TurboA))
			PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(ID_TURBO_A),(LPARAM)(NULL));
		if(HKmatch(TurboB))
			PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(ID_TURBO_B),(LPARAM)(NULL));
		if(HKmatch(TurboY))
			PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(ID_TURBO_Y),(LPARAM)(NULL));
		if(HKmatch(TurboX))
			PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(ID_TURBO_X),(LPARAM)(NULL));
		if(HKmatch(TurboL))
			PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(ID_TURBO_L),(LPARAM)(NULL));
		if(HKmatch(TurboR))
			PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(ID_TURBO_R),(LPARAM)(NULL));
		if(HKmatch(TurboStart))
			PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(ID_TURBO_START),(LPARAM)(NULL));
		if(HKmatch(TurboSelect))
			PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(ID_TURBO_SELECT),(LPARAM)(NULL));
		if(HKmatch(TurboLeft))
			PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(ID_TURBO_LEFT),(LPARAM)(NULL));
		if(HKmatch(TurboUp))
			PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(ID_TURBO_UP),(LPARAM)(NULL));
		if(HKmatch(TurboRight))
			PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(ID_TURBO_RIGHT),(LPARAM)(NULL));
		if(HKmatch(TurboDown))
			PostMessage(GUI.hWnd, WM_COMMAND, (WPARAM)(ID_TURBO_DOWN),(LPARAM)(NULL));

		for(int i = 0 ; i < SAVE_SLOTS_PER_BANK; i++)
		{
			if(MatchesHotkeyBinding(wParam, modifiers, &CustomKeys.SelectSave[i], &CustomKeysExtra.SelectSave[i]))
			{
				GUI.CurrentSaveSlot = i;

				ShowStatusSlotInfo();

				hitHotKey = true;
			}
		}

		if(HKmatch(Transparency))
		{
//					if (Settings.SixteenBit)
			{
				Settings.Transparency = !Settings.Transparency;
				S9xDisplayStateChange (WINPROC_TRANSPARENCY,
					Settings.Transparency);
			}
//					else
//					{
//						S9xSetInfoString ("Transparency requires Sixteen Bit mode.");
//					}
		}
		if(HKmatch(ClippingWindows))
		{
			Settings.DisableGraphicWindows = !Settings.DisableGraphicWindows;
			S9xDisplayStateChange (WINPROC_CLIPWIN,
				!Settings.DisableGraphicWindows);
		}

		// don't pull down menu if alt is a hotkey or the menu isn't there, unless no game is running
		if(!Settings.StopEmulation && ((wParam == VK_MENU || wParam == VK_F10) && (hitHotKey || GetMenu (GUI.hWnd) == NULL) && !GetAsyncKeyState(VK_F4)))
			return 0;
	}

	if(!hitHotKey)
	switch (wParam)
	{
		case VK_ESCAPE:
			if(
                GUI.outputMethod!=DIRECTDRAW &&
                GUI.FullScreen && !GUI.EmulateFullscreen)
				ToggleFullScreen();
			else
				if (GetMenu (GUI.hWnd) == NULL)
					SetMenu (GUI.hWnd, GUI.hMenu);
				else
					SetMenu (GUI.hWnd, NULL);

			//UpdateBackBuffer();
			if (GetMenu( GUI.hWnd) != NULL)
				DrawMenuBar (GUI.hWnd);
			break;
	}
	return 1;
}

static bool DoOpenRomDialog(TCHAR filename [_MAX_PATH], bool noCustomDlg = false)
{
	if(GUI.CustomRomOpen && !noCustomDlg)
	{
		try
		{
			INITCOMMONCONTROLSEX icex;
			icex.dwSize = sizeof(INITCOMMONCONTROLSEX);
			icex.dwICC   = ICC_LISTVIEW_CLASSES|ICC_TREEVIEW_CLASSES;
			InitCommonControlsEx(&icex); // this could cause failure if the common control DLL isn't found

			return (1 <= DialogBoxParam(g_hInst, MAKEINTRESOURCE(IDD_OPEN_ROM), GUI.hWnd, DlgOpenROMProc, (LPARAM)filename));
		}
		catch(...) {} // use standard dialog if the special one fails

		GUI.CustomRomOpen = false; // if crashed, turn off custom for next time
	}

	// standard file dialog
	{
		OPENFILENAME ofn;
		static TCHAR szFileName[MAX_PATH] = {0};
		TCHAR szPathName[MAX_PATH];
		_tfullpath(szPathName, S9xGetDirectoryT(ROM_DIR), MAX_PATH);

		// a limited strcat that doesn't mind null characters
#define strcat0(to,from) do{memcpy(to,from,sizeof(from)-1);to+=(sizeof(from)/sizeof(TCHAR))-1;}while(false)

		// make filter string using entries in valid_ext
		TCHAR lpfilter [8192] = {0};
		TCHAR* lpfilterptr = lpfilter;
		for(int i=0; i<2; i++)
		{
			if(!i)
				strcat0(lpfilterptr, FILE_INFO_ROM_FILE_TYPE);
			else
				strcat0(lpfilterptr, FILE_INFO_UNCROM_FILE_TYPE);
			strcat0(lpfilterptr, TEXT("\0"));
			if(valid_ext) // add valid extensions to string
			{
				ExtList* ext = valid_ext;
				int extlen_approx = 0;
				bool first = true;
				while(ext && (extlen_approx < 2048))
				{
					if((!i || !ext->compressed) && ext->extension && lstrlen(ext->extension) < 256)
					{
						if(!first)
							lstrcat(lpfilterptr, TEXT(";*."));
						else
						{
							lstrcat(lpfilterptr, TEXT("*."));
							first = false;
						}
						lstrcat(lpfilterptr, ext->extension);
						extlen_approx += lstrlen(ext->extension) + 3;
					}
					ext = ext->next;
				}
				lpfilterptr += lstrlen(lpfilterptr);
			}
			else
				strcat0(lpfilterptr, TEXT("*.smc"));
			strcat0(lpfilterptr, TEXT("\0"));
		}
		strcat0(lpfilterptr, FILE_INFO_ANY_FILE_TYPE);
		strcat0(lpfilterptr, TEXT("\0*.*\0\0"));

		memset((LPVOID)&ofn, 0, sizeof(OPENFILENAME));
		ofn.lStructSize = sizeof(OPENFILENAME);
		ofn.hwndOwner = GUI.hWnd;
		ofn.lpstrFilter = lpfilter;
		ofn.lpstrFile = szFileName;
		ofn.lpstrDefExt = TEXT("smc");
		ofn.nMaxFile = MAX_PATH;
		ofn.Flags = OFN_HIDEREADONLY | OFN_FILEMUSTEXIST;
		ofn.lpstrInitialDir = szPathName;
		if(GetOpenFileName(&ofn))
		{
			_tcsncpy(filename, ofn.lpstrFile, _MAX_PATH);
			return true;
		}
		return false;
	}
}

bool WinMoviePlay(LPCTSTR filename)
{
#ifdef RETROACHIEVEMENTS_SUPPORT
	if (!RA_WarnDisableHardcore("Movie playback"))
		return false;
#endif
	struct MovieInfo info;
	int err;

	if (Settings.StopEmulation) {
		SendMenuCommand(ID_FILE_LOAD_GAME);
		if (Settings.StopEmulation)
			return false;
	}

	err = S9xMovieGetInfo(_tToChar(filename), &info);
	if (err != SUCCESS) {
		TCHAR* err_string = MOVIE_ERR_COULD_NOT_OPEN;
		switch(err)
		{
		case FILE_NOT_FOUND:
			err_string = MOVIE_ERR_NOT_FOUND_SHORT;
			break;
		case WRONG_FORMAT:
			err_string = MOVIE_ERR_WRONG_FORMAT_SHORT;
			break;
		case WRONG_VERSION:
			err_string = MOVIE_ERR_WRONG_VERSION_SHORT;
			break;
		}
		S9xSetInfoString(_tToChar(err_string));
		return false;
	}

	while (info.ROMCRC32 != Memory.ROMCRC32) {
		TCHAR temp[512];
		CPToWide wromname(info.ROMName, 932);
		_sntprintf_s(temp, _countof(temp), _TRUNCATE, _L(TEXT("Movie's ROM: crc32=%08X, name=%s\nCurrent ROM: crc32=%08X\n\nstill want to play the movie?")),
			info.ROMCRC32, (wchar_t *)wromname, Memory.ROMCRC32);
		int sel = MessageBox(GUI.hWnd, temp, SNES9X_INFO, MB_ABORTRETRYIGNORE|MB_ICONQUESTION);
		switch (sel) {
		case IDABORT:
			return false;
		case IDRETRY:
			SendMenuCommand(ID_FILE_LOAD_GAME);
			if (Settings.StopEmulation)
				return false;
			break;
		default:
			goto romcheck_exit;
		}
	}
	romcheck_exit:

	err = S9xMovieOpen (_tToChar(filename), GUI.MovieReadOnly);
	if(err != SUCCESS)
	{
		TCHAR* err_string = MOVIE_ERR_COULD_NOT_OPEN;
		switch(err)
		{
		case FILE_NOT_FOUND:
			err_string = MOVIE_ERR_NOT_FOUND_SHORT;
			break;
		case WRONG_FORMAT:
			err_string = MOVIE_ERR_WRONG_FORMAT_SHORT;
			break;
		case WRONG_VERSION:
			err_string = MOVIE_ERR_WRONG_VERSION_SHORT;
			break;
		}
		S9xSetInfoString(_tToChar(err_string));
		return false;
	}
	return true;
}

static bool startingMovie = false;

HWND cheatSearchHWND = NULL;
// A search ran since load/Reset; opening the window keeps the list then.
static bool cheatSearchNarrowed = false;
// Prev. Value: what the last search compared against (RAM, SRAM, IRAM), as the base
// moves on to that search's values. Empty: the base itself.
static std::vector<uint8> cheatPrevShown[3];
// Curr. Value follows the game; off, it shows the values of the last search.
static bool cheatLiveValues = true;

static void CheatSearchKeepPrev ()
{
	cheatPrevShown[0].assign(Cheat.CWRAM, Cheat.CWRAM + (Cheat.RAM ? Cheat.ram_size : 0));
	cheatPrevShown[1].assign(Cheat.CSRAM, Cheat.CSRAM + (Cheat.SRAM ? Cheat.sram_size : 0));
	cheatPrevShown[2].assign(Cheat.CIRAM, Cheat.CIRAM + (Cheat.IRAM ? Cheat.iram_size : 0));
}

static void CheatSearchClearPrev ()
{
	for (auto &v : cheatPrevShown)
		v.clear();
}
HWND cheatEditorHWND = NULL;

// The cheat dialogs are modeless: Tab and Shift+Tab move between their fields here.
static bool WinCheatDialogTab (MSG &msg)
{
	if (msg.message != WM_KEYDOWN || msg.wParam != VK_TAB || GetKeyState(VK_CONTROL) < 0)
		return false;
	for (HWND dlg : { cheatEditorHWND, cheatSearchHWND })
		if (dlg && (msg.hwnd == dlg || IsChild(dlg, msg.hwnd)))
			return IsDialogMessage(dlg, &msg) != FALSE;
	return false;
}

void DlgApplySavedPos(HWND hDlg, const sDialogPos& pos)
{
	if (!hDlg) return;
	if (pos.x == SDIALOGPOS_UNSET_X || pos.y == SDIALOGPOS_UNSET_Y)
		return;

	RECT wr;
	if (!GetWindowRect(hDlg, &wr)) return;
	int curW = wr.right - wr.left;
	int curH = wr.bottom - wr.top;
	int w = (pos.w > 0) ? pos.w : curW;
	int h = (pos.h > 0) ? pos.h : curH;
	int x = pos.x;
	int y = pos.y;

	POINT pt = { x + w / 2, y + 16 };
	HMONITOR hm = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
	MONITORINFO mi = { sizeof(mi) };
	if (hm && GetMonitorInfo(hm, &mi)) {
		const int margin = 16;
		if (x > mi.rcWork.right  - margin) x = mi.rcWork.right  - margin;
		if (x + w < mi.rcWork.left + margin) x = mi.rcWork.left + margin - w;
		if (y > mi.rcWork.bottom - margin) y = mi.rcWork.bottom - margin;
		if (y < mi.rcWork.top)             y = mi.rcWork.top;
	}

	UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
	if (pos.w <= 0 || pos.h <= 0) flags |= SWP_NOSIZE;
	SetWindowPos(hDlg, NULL, x, y, w, h, flags);
}

void DlgSavePos(HWND hDlg, sDialogPos& pos, bool saveSize)
{
	if (!hDlg) return;
	WINDOWPLACEMENT wp = {};
	wp.length = sizeof(wp);
	if (!GetWindowPlacement(hDlg, &wp)) return;
	pos.x = wp.rcNormalPosition.left;
	pos.y = wp.rcNormalPosition.top;
	if (saveSize) {
		pos.w = wp.rcNormalPosition.right  - wp.rcNormalPosition.left;
		pos.h = wp.rcNormalPosition.bottom - wp.rcNormalPosition.top;
	}
}

// Hidden: tool_windows.cpp places and shows them.
HWND WinCreateCheatSearchDialog(HWND owner)
{
    cheatSearchHWND = CreateDialog(g_hInst, MAKEINTRESOURCE(IDD_CHEAT_SEARCH), owner, DlgCheatSearch);
    return cheatSearchHWND;
}

HWND WinCreateCheatEditorDialog(HWND owner)
{
    cheatEditorHWND = CreateDialog(g_hInst, MAKEINTRESOURCE(IDD_CHEATER), owner, DlgCheater);
    return cheatEditorHWND;
}

void WinShowCheatSearchDialog()
{
    RestoreGUIDisplay();
    ToolWindows_Show(TOOL_CHEAT_SEARCH);
    RestoreSNESDisplay();
}

void WinShowCheatEditorDialog()
{
    RestoreGUIDisplay();
    ToolWindows_Show(TOOL_CHEAT_EDITOR);
    RestoreSNESDisplay();
}


#define MOVIE_LOCKED_SETTING	if(S9xMovieActive()) {MessageBox(GUI.hWnd,TEXT("That setting is locked while a movie is active."),TEXT("Notice"),MB_OK|MB_ICONEXCLAMATION); break;}

// Timer ID used on the main window to burst-poll SDL after WM_DEVICECHANGE,
// giving slow backends (XInput polling, driver init) time to enumerate a
// newly plugged device without a ~10s wait for SDL's own scan schedule.
#define TIMER_HOTPLUG_BURST 0xD0D0
#define TIMER_GBLINK_PAUSE  0xD0D1
static int g_hotplugTicksRemaining = 0;

static std::vector<std::wstring> g_translationCodes;

static bool FindMenuItemParentPos(HMENU root, UINT id, HMENU *outParent, int *outPos)
{
	int n = GetMenuItemCount(root);
	for (int i = 0; i < n; ++i)
	{
		MENUITEMINFO mii;
		ZeroMemory(&mii, sizeof(mii));
		mii.cbSize = sizeof(mii);
		mii.fMask = MIIM_ID | MIIM_SUBMENU;
		if (!GetMenuItemInfo(root, i, TRUE, &mii))
			continue;
		if (mii.wID == id)
		{
			*outParent = root;
			*outPos = i;
			return true;
		}
		if (mii.hSubMenu && FindMenuItemParentPos(mii.hSubMenu, id, outParent, outPos))
			return true;
	}
	return false;
}

static void BuildLanguageMenu(HMENU bar)
{
	g_translationCodes.clear();
	LocaleSetExcludedMenu(NULL);
	if (!bar)
		return;
	std::vector<LocaleLanguage> langs = LocaleAvailableLanguages();
	if (langs.size() <= 1)
		return;

	HMENU sub = CreatePopupMenu();
	int count = (int)langs.size();
	if (count > MAX_TRANSLATIONS)
		count = MAX_TRANSLATIONS;
	for (int i = 0; i < count; ++i)
	{
		UINT flags = MF_STRING;
		if (langs[i].code == LocaleGetLanguage())
			flags |= MF_CHECKED;
		AppendMenuW(sub, flags, ID_TRANSLATIONS_BASE + i, langs[i].name.c_str());
		g_translationCodes.push_back(langs[i].code);
	}
	LocaleSetExcludedMenu(sub);

	HMENU parent = NULL;
	int pos = -1;
	if (FindMenuItemParentPos(bar, ID_FILE_LOGO_POPUP, &parent, &pos) && parent)
	{
		MENUITEMINFO item;
		ZeroMemory(&item, sizeof(item));
		item.cbSize = sizeof(item);
		item.fMask = MIIM_STRING | MIIM_SUBMENU;
		item.dwTypeData = (LPWSTR)_T("Language");
		item.hSubMenu = sub;
		InsertMenuItem(parent, pos + 1, TRUE, &item);
	}
	else
	{
		AppendMenuW(bar, MF_POPUP | MF_STRING, (UINT_PTR)sub, _T("Language"));
	}
}

// Keep the menu open when the Split Screen preference is clicked: run the
// toggle ourselves and swallow the click so the menu never dismisses.
static HHOOK s_menu_filter_hook = NULL;
// The "Link Current Game" popup, tracked by CheckMenuStates. While a menu is
// up the mouse is captured by the owner, so hit-test this handle directly.
static HMENU s_gb_same_hmenu = NULL;
// Input > Barcodes, whose Connect toggles in place too.
static HMENU s_barcodes_hmenu = NULL;
// Emulation > Game Boy Link, whose Reset on Link and Reset on Unlink do too.
static HMENU s_gb_link_hmenu = NULL;

static bool MenuSplitIdle (void)
{
	return !S9xSGBLinkIsEnabled () && !S9xSGBSplitActive ();
}

// A menu window repaints on its own only when the mouse moves; after a
// swallowed click the fresh check state has to be pushed at it.
static BOOL CALLBACK MenuRedrawProc (HWND hwnd, LPARAM)
{
	TCHAR cls[16];
	if (GetClassName (hwnd, cls, 16) && _tcscmp (cls, TEXT("#32768")) == 0)
		RedrawWindow (hwnd, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW);
	return TRUE;
}

static void MenuToggleSplitInPlace (void)
{
	SendMessage (GUI.hWnd, WM_COMMAND, ID_EMULATION_GB_LINK_SPLIT, 0);
	CheckMenuItem (s_gb_same_hmenu, ID_EMULATION_GB_LINK_SPLIT, MF_BYCOMMAND |
	               (GBLinkSplitScreen ? MF_CHECKED : MF_UNCHECKED));
	EnumThreadWindows (GetCurrentThreadId (), MenuRedrawProc, 0);
}

// The popup holding a command, searched for from the menu bar down.
static HMENU MenuPopupWith (HMENU menu, UINT id)
{
	for (int i = 0, n = GetMenuItemCount (menu); i < n; i++)
	{
		if (GetMenuItemID (menu, i) == id)
			return menu;
		if (HMENU sub = GetSubMenu (menu, i))
			if (HMENU found = MenuPopupWith (sub, id))
				return found;
	}
	return NULL;
}

static bool MenuBarcodeConnectEnabled (void)
{
	return s_barcodes_hmenu &&
	       !(GetMenuState (s_barcodes_hmenu, ID_INPUT_BARCODE_CONNECT, MF_BYCOMMAND) & (MF_DISABLED | MF_GRAYED));
}

// Use Last Barcode Again: Connect on, and a code scanned before for a game
// that reads its system's reader.
static bool BarcodeRescanReady (void)
{
	const S9xBarcodeReader reader = S9xBarcodeReaderFor (!Settings.StopEmulation);
	return S9xBarcodeReaderConnected () && S9xBarcodeReaderGameReads (reader) &&
	       *S9xBarcodeReaderLastCode (reader);
}

static void MenuToggleBarcodeInPlace (void)
{
	SendMessage (GUI.hWnd, WM_COMMAND, ID_INPUT_BARCODE_CONNECT, 0);
	CheckMenuItem (s_barcodes_hmenu, ID_INPUT_BARCODE_CONNECT, MF_BYCOMMAND |
	               (S9xBarcodeReaderConnected () ? MF_CHECKED : MF_UNCHECKED));
	EnableMenuItem (s_barcodes_hmenu, ID_INPUT_BARCODE_RESCAN, MF_BYCOMMAND |
	                (BarcodeRescanReady () ? MF_ENABLED : MF_GRAYED));
	EnumThreadWindows (GetCurrentThreadId (), MenuRedrawProc, 0);
}

// The S-PPU and GB-PPU layer switches toggle in place too, so several can be flipped
// in one visit to the menu; so do Video > 3D's, the picture following each click.
static HMENU s_sppu_hmenu = NULL, s_gbppu_hmenu = NULL, s_3d_hmenu = NULL;
static HMENU s_3dshape_hmenu = NULL, s_3dstereo_hmenu = NULL, s_3dmotion_hmenu = NULL;

// Video > 3D Display's switches by menu item; null: not one of them.
typedef bool layer3d::Options::*Switch3DFlag;
static Switch3DFlag Switch3D (UINT id)
{
	switch (id)
	{
		case ID_VIDEO_3D_SHADOWS:    return &layer3d::Options::shadows;
		case ID_VIDEO_3D_ROUNDEDGES: return &layer3d::Options::roundEdges;
		case ID_VIDEO_3D_GAMELIGHTS: return &layer3d::Options::gameLights;
		case ID_VIDEO_3D_OCCLUSION:  return &layer3d::Options::occlusion;
		case ID_VIDEO_3D_DIORAMA:    return &layer3d::Options::diorama;
		case ID_VIDEO_3D_TILTSHIFT:  return &layer3d::Options::tiltShift;
		case ID_VIDEO_3D_HAZE:       return &layer3d::Options::haze;
		case ID_VIDEO_3D_TURNTABLE:  return &layer3d::Options::turntable;
		case ID_VIDEO_3D_LEANMOUSE:  return &layer3d::Options::leanMouse;
		case ID_VIDEO_3D_SWAY:       return &layer3d::Options::sway;
		case ID_VIDEO_3D_LEANSCROLL: return &layer3d::Options::leanScroll;
		case ID_VIDEO_3D_LEANTILT:   return &layer3d::Options::leanTilt;
		case ID_VIDEO_3D_MODE7:      return &layer3d::Options::mode7Floor;
		case ID_VIDEO_3D_PAINTER:    return &layer3d::Options::painter;
		default:                     return nullptr;
	}
}

static bool Shape3DItem (UINT id)
{
	return id >= ID_VIDEO_3D_SHAPE_FIRST && id < ID_VIDEO_3D_SHAPE_FIRST + layer3d::kShapeCount;
}

static bool Stereo3DItem (UINT id)
{
	return id >= ID_VIDEO_3D_STEREO_FIRST && id < ID_VIDEO_3D_STEREO_FIRST + layer3d::kStereoCount;
}

static bool MenuLayerToggle (UINT id)
{
	return (id >= ID_DEBUG_SHOW_BG1 && id <= ID_DEBUG_SHOW_SPRITES) || id == ID_DEBUG_CLIPWINDOWS ||
	       (id >= ID_DEBUG_GB_SHOW_BG && id <= ID_DEBUG_GB_SHOW_OBJ) ||
	       id == ID_VIDEO_3DVIEW || id == ID_VIDEO_3D_OSD || id == ID_VIDEO_3D_DEPTH ||
	       id == ID_VIDEO_3D_SMOOTH || id == ID_VIDEO_3D_AA || Switch3D (id) || Shape3DItem (id) ||
	       Stereo3DItem (id);
}

static void MenuToggleLayerInPlace (UINT id)
{
	SendMessage (GUI.hWnd, WM_COMMAND, id, 0);
	CheckMenuStates ();
	EnumThreadWindows (GetCurrentThreadId (), MenuRedrawProc, 0);
}

// A click (or Enter) on a layer switch in either PPU popup: true when it was taken.
static bool MenuLayerFilter (const MSG *msg)
{
	const HMENU menus[6] = { s_sppu_hmenu, s_gbppu_hmenu, s_3d_hmenu, s_3dshape_hmenu, s_3dstereo_hmenu, s_3dmotion_hmenu };
	for (HMENU m : menus)
	{
		if (!m)
			continue;
		if (msg->message == WM_LBUTTONDOWN || msg->message == WM_LBUTTONUP)
		{
			int idx = MenuItemFromPoint (NULL, m, msg->pt);
			if (idx < 0) idx = MenuItemFromPoint (GUI.hWnd, m, msg->pt);
			const UINT id = idx >= 0 ? GetMenuItemID (m, idx) : (UINT) -1;
			if (MenuLayerToggle (id) &&
			    !(GetMenuState (m, id, MF_BYCOMMAND) & (MF_DISABLED | MF_GRAYED)))
			{
				if (msg->message == WM_LBUTTONUP)
					MenuToggleLayerInPlace (id);
				return true;
			}
		}
		else if (msg->message == WM_KEYDOWN && msg->wParam == VK_RETURN)
		{
			for (int i = 0, n = GetMenuItemCount (m); i < n; i++)
			{
				MENUITEMINFO mii = { sizeof(mii), MIIM_STATE | MIIM_ID };
				if (GetMenuItemInfo (m, i, TRUE, &mii) && (mii.fState & MFS_HILITE) &&
				    MenuLayerToggle (mii.wID) && !(mii.fState & MFS_DISABLED))
				{
					MenuToggleLayerInPlace (mii.wID);
					return true;
				}
			}
		}
	}
	return false;
}

static bool MenuIsLinkReset (UINT id)
{
	return id == ID_EMULATION_GB_LINK_RESET_ON_LINK || id == ID_EMULATION_GB_LINK_RESET_ON_UNLINK;
}

static void MenuToggleLinkResetInPlace (UINT id)
{
	SendMessage (GUI.hWnd, WM_COMMAND, id, 0);
	const bool on = id == ID_EMULATION_GB_LINK_RESET_ON_LINK ? GBLinkResetOnLink : GBLinkResetOnUnlink;
	CheckMenuItem (s_gb_link_hmenu, id, MF_BYCOMMAND | (on ? MF_CHECKED : MF_UNCHECKED));
	EnumThreadWindows (GetCurrentThreadId (), MenuRedrawProc, 0);
}

static LRESULT CALLBACK MenuKeepOpenFilter (int code, WPARAM wParam, LPARAM lParam)
{
	if (code == MSGF_MENU && MenuLayerFilter ((const MSG *)lParam))
		return TRUE;
	if (code == MSGF_MENU && s_gb_link_hmenu)
	{
		MSG *msg = (MSG *)lParam;
		UINT id = 0;
		if (msg->message == WM_LBUTTONDOWN || msg->message == WM_LBUTTONUP)
		{
			int idx = MenuItemFromPoint (NULL, s_gb_link_hmenu, msg->pt);
			if (idx < 0) idx = MenuItemFromPoint (GUI.hWnd, s_gb_link_hmenu, msg->pt);
			if (idx >= 0) id = GetMenuItemID (s_gb_link_hmenu, idx);
		}
		else if (msg->message == WM_KEYDOWN && msg->wParam == VK_RETURN)
		{
			for (UINT reset : { ID_EMULATION_GB_LINK_RESET_ON_LINK, ID_EMULATION_GB_LINK_RESET_ON_UNLINK })
			{
				MENUITEMINFO mii = { sizeof(mii), MIIM_STATE };
				if (GetMenuItemInfo (s_gb_link_hmenu, reset, FALSE, &mii) && (mii.fState & MFS_HILITE))
					id = reset;
			}
		}
		if (MenuIsLinkReset (id) &&
		    !(GetMenuState (s_gb_link_hmenu, id, MF_BYCOMMAND) & (MF_DISABLED | MF_GRAYED)))
		{
			if (msg->message != WM_LBUTTONDOWN)
				MenuToggleLinkResetInPlace (id);
			return TRUE;
		}
	}
	if (code == MSGF_MENU && s_barcodes_hmenu)
	{
		MSG *msg = (MSG *)lParam;
		if (msg->message == WM_LBUTTONDOWN || msg->message == WM_LBUTTONUP)
		{
			int idx = MenuItemFromPoint (NULL, s_barcodes_hmenu, msg->pt);
			if (idx < 0) idx = MenuItemFromPoint (GUI.hWnd, s_barcodes_hmenu, msg->pt);
			if (idx >= 0 && GetMenuItemID (s_barcodes_hmenu, idx) == ID_INPUT_BARCODE_CONNECT &&
			    MenuBarcodeConnectEnabled ())
			{
				if (msg->message == WM_LBUTTONUP)
					MenuToggleBarcodeInPlace ();
				return TRUE;
			}
		}
		else if (msg->message == WM_KEYDOWN && msg->wParam == VK_RETURN)
		{
			MENUITEMINFO mii = { sizeof(mii), MIIM_STATE };
			if (GetMenuItemInfo (s_barcodes_hmenu, ID_INPUT_BARCODE_CONNECT, FALSE, &mii) &&
			    (mii.fState & MFS_HILITE) && MenuBarcodeConnectEnabled ())
			{
				MenuToggleBarcodeInPlace ();
				return TRUE;
			}
		}
	}
	if (code == MSGF_MENU && s_gb_same_hmenu)
	{
		MSG *msg = (MSG *)lParam;
		if (msg->message == WM_LBUTTONDOWN || msg->message == WM_LBUTTONUP)
		{
			int idx = MenuItemFromPoint (NULL, s_gb_same_hmenu, msg->pt);
			if (idx < 0) idx = MenuItemFromPoint (GUI.hWnd, s_gb_same_hmenu, msg->pt);
			if (idx >= 0 &&
			    GetMenuItemID (s_gb_same_hmenu, idx) == ID_EMULATION_GB_LINK_SPLIT &&
			    MenuSplitIdle ())
			{
				if (msg->message == WM_LBUTTONUP)
					MenuToggleSplitInPlace ();
				return TRUE;
			}
		}
		else if (msg->message == WM_KEYDOWN && msg->wParam == VK_RETURN)
		{
			MENUITEMINFO mii = { sizeof(mii), MIIM_STATE };
			if (GetMenuItemInfo (s_gb_same_hmenu, ID_EMULATION_GB_LINK_SPLIT,
			                     FALSE, &mii) && (mii.fState & MFS_HILITE) &&
			    MenuSplitIdle ())
			{
				MenuToggleSplitInPlace ();
				return TRUE;
			}
		}
	}
	return CallNextHookEx (s_menu_filter_hook, code, wParam, lParam);
}

LRESULT CALLBACK WinProc(
						 HWND hWnd,
						 UINT uMsg,
						 WPARAM wParam,
						 LPARAM lParam)
{
    unsigned int i;
    //bool showFPS;
#ifdef NETPLAY_SUPPORT
    TCHAR hostname [100];
#endif
	if (Win3DViewMouse(hWnd, uMsg, wParam, lParam))   // 3D View has the mouse while on
		return 0;
    switch (uMsg)
    {
	case WM_CREATE:
		g_hInst = ((LPCREATESTRUCT)lParam)->hInstance;
		DragAcceptFiles(hWnd, TRUE);
		return 0;
	case WM_DEVICECHANGE:
		// Windows fires WM_DEVICECHANGE when a device is connected/disconnected,
		// but SDL's backends (XInput, WGI, RawInput, DI) may not have enumerated
		// the new device yet — some run periodic scans on their own schedule and
		// some need the device driver to finish initializing. Rather than polling
		// once and hoping, kick off a short burst of retries to catch the ADDED
		// event the instant SDL emits it.
		if (wParam == DBT_DEVICEARRIVAL || wParam == DBT_DEVICEREMOVECOMPLETE)
		{
			SDLInput_OnDeviceChange();
			HWND hCfg = InputConfig_GetOpenHwnd();
			if (hCfg)
				PostMessage(hCfg, WM_TIMER, 99, 0);
			// 6 seconds of 150ms ticks = 40 retries; resets if another
			// WM_DEVICECHANGE lands mid-burst so we always get a full window.
			g_hotplugTicksRemaining = 40;
			SetTimer(hWnd, TIMER_HOTPLUG_BURST, 150, NULL);
		}
		break;
	case WM_TIMER:
		if (wParam == TIMER_HOTPLUG_BURST)
		{
			SDLInput_OnDeviceChange();
			HWND hCfg = InputConfig_GetOpenHwnd();
			if (hCfg)
				PostMessage(hCfg, WM_TIMER, 99, 0);
			if (--g_hotplugTicksRemaining <= 0)
				KillTimer(hWnd, TIMER_HOTPLUG_BURST);
			return 0;
		}
		if (wParam == TIMER_GBLINK_PAUSE)
		{
			// Runs inside the paused message pump, where the main loop's
			// stuck-pause watchdog cannot: a peer that died holding the
			// session paused would otherwise freeze this instance forever.
			if (!(Settings.ForcedPause & PAUSE_LINK_PEER))
			{
				KillTimer(hWnd, TIMER_GBLINK_PAUSE);
				return 0;
			}
			S9xSGBLinkPump();
			if (!GBLinkPidAlive(GBLinkPauserPid) || !S9xSGBLinkIsConnected())
			{
				KillTimer(hWnd, TIMER_GBLINK_PAUSE);
				GBLinkPauserPid = 0;
				S9xClearPause(PAUSE_LINK_PEER);
			}
			return 0;
		}
		break;
	case WM_KEYDOWN:
		if(GUI.BackgroundInput && !GUI.InactivePause)
			break;
	case WM_CUSTKEYDOWN:
	case WM_SYSKEYDOWN:
		{
			if(!HandleKeyMessage(wParam,lParam))
				return 0;
	        break;
		}

	case WM_SYSKEYUP:
	case WM_KEYUP:
	case WM_CUSTKEYUP:
		{
			LinkHotkeyRelease (wParam);

			// Master hotkey key-up: reset hold timer
			// (the static vars are in HandleKeyMessage, so we reset via a sentinel call)
			if (GUI.MasterHotkeyEnabled && CustomKeys.MasterHotkey.key != 0
				&& CustomKeys.MasterHotkey.key != VK_ESCAPE
				&& wParam == CustomKeys.MasterHotkey.key)
			{
				MasterHotkeyResetTimer();
			}

			for (int k = 0; k < TVREMOTE_HOTKEYS; k++)
				if (HotkeyChordBroken((WORD)wParam, &CustomKeys.TvRemote[k], &CustomKeysExtra.TvRemote[k]))
					g_tvRemoteHotkeyHeld[k] = false;
			if(HotkeyChordBroken((WORD)wParam, &CustomKeys.FastForward, &CustomKeysExtra.FastForward))
			{
				Settings.TurboMode = FALSE;
			}
			if(HotkeyChordBroken((WORD)wParam, &CustomKeys.ScopePause, &CustomKeysExtra.ScopePause))
			{
				GUI.superscope_pause = 0;
			}
            if(HotkeyChordBroken((WORD)wParam, &CustomKeys.Rewind, &CustomKeysExtra.Rewind))
		    {
                Settings.Rewinding = false;
                rewindKeyHeld = false;
            }
			if(HotkeyChordBroken((WORD)wParam, &CustomKeys.SuperDiscInsert, &CustomKeysExtra.SuperDiscInsert))
				g_superDiscGate[0].fired = false;
			if(HotkeyChordBroken((WORD)wParam, &CustomKeys.SuperDiscEject, &CustomKeysExtra.SuperDiscEject))
				g_superDiscGate[1].fired = false;
			for(int t = 0; t < 4; t++)
				if(HotkeyChordBroken((WORD)wParam, &CustomKeys.GBTilt[t], &CustomKeysExtra.GBTilt[t]))
					g_gbTiltHeld &= ~(1u << t);
			if(HotkeyChordBroken((WORD)wParam, &CustomKeys.GBTiltFlip, &CustomKeysExtra.GBTiltFlip))
				g_gbTiltOnce[0] = false;
			for(int d = 0; d < 2; d++)
				if(HotkeyChordBroken((WORD)wParam, &CustomKeys.GBTiltSens[d], &CustomKeysExtra.GBTiltSens[d]))
					g_gbTiltOnce[1 + d] = false;
			if(HotkeyChordBroken((WORD)wParam, &CustomKeys.GBTiltMode, &CustomKeysExtra.GBTiltMode))
				g_gbTiltOnce[3] = false;

		}
		break;

	case WM_DROPFILES:
		HDROP hDrop;
		UINT fileCount;
		TCHAR droppedFile[PATH_MAX];

		hDrop = (HDROP)wParam;
		fileCount = DragQueryFile(hDrop, 0xFFFFFFFF, NULL, 0);
		if (fileCount == 1) {
			DragQueryFile(hDrop, 0, droppedFile, PATH_MAX);

			LPCTSTR ext = PathFindExtension(droppedFile);
			if (ExtensionIsValid(droppedFile)) {
				LoadROM(droppedFile);
			}
			else if (lstrcmpi(ext, TEXT(".smv")) == 0) {
				WinMoviePlay(droppedFile);
			}
			else {
				S9xMessage(S9X_ERROR, S9X_ROM_INFO, "Unknown file extension.");
			}
		}
		DragFinish(hDrop);

		return 0;

	case WM_COMMAND:
	{
		int cmd_id = wParam & 0xffff;
		if (cmd_id >= ID_FILE_SAVE0 && cmd_id < ID_FILE_SAVE0 + NUM_SAVE_BANKS * SAVE_SLOTS_PER_BANK)
		{
			FreezeUnfreezeSlot(cmd_id - ID_FILE_SAVE0, TRUE);
			break;
		}
		else if (cmd_id >= ID_FILE_LOAD0 && cmd_id < ID_FILE_LOAD0 + NUM_SAVE_BANKS * SAVE_SLOTS_PER_BANK)
		{
			FreezeUnfreezeSlot(cmd_id - ID_FILE_LOAD0, FALSE);
			break;
		}
		else if (cmd_id >= ID_EMULATION_GB_SEAT_LINK0 + 2 &&
		         cmd_id <= ID_EMULATION_GB_SEAT_LINK0 + SGB_MAX_LINK_PLAYERS)
		{
			const int p = cmd_id - ID_EMULATION_GB_SEAT_LINK0;
			WinGBSeatSetLink (p, !S9xSGBSplitSeatLinked (p));
			break;
		}
		else if (cmd_id >= ID_EMULATION_GB_SEAT_ONLY0 + 2 &&
		         cmd_id <= ID_EMULATION_GB_SEAT_ONLY0 + SGB_MAX_LINK_PLAYERS)
		{
			WinGBSeatLinkOnly (cmd_id - ID_EMULATION_GB_SEAT_ONLY0);
			break;
		}
		else if (cmd_id == ID_EMULATION_GB_SEAT_RELINK_ALL)
		{
			WinGBSeatLinkOnly (0);
			break;
		}
		else if (cmd_id >= ID_EMULATION_GB_SEAT_SAVE0 + 2 &&
		         cmd_id <= ID_EMULATION_GB_SEAT_SAVE0 + SGB_MAX_LINK_PLAYERS)
		{
			WinGBSeatState (cmd_id - ID_EMULATION_GB_SEAT_SAVE0, true, (int)lParam);
			break;
		}
		else if (cmd_id >= ID_EMULATION_GB_SEAT_LOAD0 + 2 &&
		         cmd_id <= ID_EMULATION_GB_SEAT_LOAD0 + SGB_MAX_LINK_PLAYERS)
		{
			WinGBSeatState (cmd_id - ID_EMULATION_GB_SEAT_LOAD0, false, (int)lParam);
			break;
		}
		else if (cmd_id >= ID_EMULATION_GB_SEAT_RESET0 + 2 &&
		         cmd_id <= ID_EMULATION_GB_SEAT_RESET0 + SGB_MAX_LINK_PLAYERS)
		{
			WinGBSeatReset (cmd_id - ID_EMULATION_GB_SEAT_RESET0);
			break;
		}
		else if (cmd_id >= ID_EMULATION_GB_SEAT_CHEATS0 + 2 &&
		         cmd_id <= ID_EMULATION_GB_SEAT_CHEATS0 + SGB_MAX_LINK_PLAYERS)
		{
			const int p = cmd_id - ID_EMULATION_GB_SEAT_CHEATS0;
			const bool on = !S9xSGBSplitSeatCheats (p);
			if (S9xSGBSplitSetSeatCheats (p, on))
			{
				char msg[48];
				snprintf (msg, sizeof msg, "Player %d: cheats %s", p, on ? "applied" : "off");
				S9xSetInfoString (msg);
			}
			break;
		}
		else if (cmd_id >= ID_EMULATION_GB_LINK_SEATMODEL0 &&
		         cmd_id <= ID_EMULATION_GB_LINK_SEATMODEL_LAST)
		{
			int           player = 0;
			unsigned char model  = 0;
			if (GBSeatModelFromCommand (cmd_id, &player, &model))
				WinGBSeatSetModel (player, model);
			break;
		}
		else if (cmd_id >= ID_TRANSLATIONS_BASE && cmd_id < ID_TRANSLATIONS_BASE + (int)g_translationCodes.size())
		{
			std::wstring code = g_translationCodes[cmd_id - ID_TRANSLATIONS_BASE];
			LocaleSetLanguage(code, GUI.hMenu);
			WinLuaRelocalize();
			RefreshSaveSlotMenuText();
			lstrcpyn(GUI.UILanguage, code.c_str(), 64);
			GUI.UILanguage[63] = TEXT('\0');
			CheckMenuRadioItem(GUI.hMenu, ID_TRANSLATIONS_BASE,
				ID_TRANSLATIONS_BASE + (int)g_translationCodes.size() - 1, cmd_id, MF_BYCOMMAND);
			DrawMenuBar(GUI.hWnd);
			WinSaveConfigFile();
			break;
		}
		if (ToolWindows_Command(cmd_id))
			break;
		switch (cmd_id)
		{
		case ID_FILE_LUA:
			WinShowLuaWindow();
			break;
		case ID_FILE_LUA_STOP_ALL:
			S9xLuaStop(0);
			break;
		case ID_FILE_AVI_RECORDING:
			if (!GUI.AVIOut)
				PostMessage(GUI.hWnd, WM_COMMAND, ID_FILE_WRITE_AVI, NULL);
			else
				PostMessage(GUI.hWnd, WM_COMMAND, ID_FILE_STOP_AVI, NULL);
			break;
		case ID_FILE_WRITE_AVI:
			{
				RestoreGUIDisplay ();  //exit DirectX
				OPENFILENAME  ofn;
				TCHAR  szFileName[MAX_PATH];
				TCHAR  szPathName[MAX_PATH];
				SetCurrentDirectory(S9xGetDirectoryT(DEFAULT_DIR));
				_tfullpath(szPathName, GUI.MovieDir, MAX_PATH);
				_tmkdir(szPathName);

				szFileName[0] = TEXT('\0');

				memset( (LPVOID)&ofn, 0, sizeof(OPENFILENAME) );
				ofn.lStructSize = sizeof(OPENFILENAME);
				ofn.hwndOwner = GUI.hWnd;
				ofn.lpstrFilter = FILE_INFO_AVI_FILE_TYPE TEXT("\0*.avi\0") FILE_INFO_ANY_FILE_TYPE TEXT("\0*.*\0\0");
				ofn.lpstrFile = szFileName;
				ofn.lpstrDefExt = TEXT("avi");
				ofn.nMaxFile = MAX_PATH;
				ofn.Flags = OFN_HIDEREADONLY | OFN_OVERWRITEPROMPT;
				ofn.lpstrInitialDir = szPathName;
				if(GetSaveFileName( &ofn ))
				{
					DoAVIOpen(szFileName);
				}
				RestoreSNESDisplay ();// re-enter after dialog
			}
			break;
		case ID_FILE_STOP_AVI:
			DoAVIClose(0);
			ReInitSound();				// reenable sound output
			break;
		case ID_FILE_MOVIE_STOP:
			S9xMovieStop(FALSE);
			break;
		case ID_FILE_MOVIE_PLAY:
			{
#ifdef RETROACHIEVEMENTS_SUPPORT
				if (!RA_WarnDisableHardcore("Movie playback"))
					break;
#endif
				RestoreGUIDisplay ();  //exit DirectX
				OpenMovieParams op;
				memset(&op, 0, sizeof(op));
				if(DialogBoxParam(g_hInst, MAKEINTRESOURCE(IDD_OPENMOVIE), hWnd, DlgOpenMovie, (LPARAM)&op) &&
					op.Path[0]!='\0')
				{
					int err=S9xMovieOpen (_tToChar(op.Path), op.ReadOnly);
					if(err!=SUCCESS)
					{
						TCHAR* err_string=MOVIE_ERR_COULD_NOT_OPEN;
						switch(err)
						{
						case FILE_NOT_FOUND:
							err_string=MOVIE_ERR_NOT_FOUND;
							break;
						case WRONG_FORMAT:
							err_string=MOVIE_ERR_WRONG_FORMAT;
							break;
						case WRONG_VERSION:
							err_string=MOVIE_ERR_WRONG_VERSION;
							break;
						}
						MessageBox( hWnd, err_string, SNES9X_INFO, MB_OK);
					}
				}
				RestoreSNESDisplay ();// re-enter after dialog
			}
			break;
		case ID_FILE_MOVIE_RECORD:
			{
#ifdef RETROACHIEVEMENTS_SUPPORT
				if (!RA_WarnDisableHardcore("Movie recording"))
					break;
#endif
				RestoreGUIDisplay ();  //exit DirectX
				OpenMovieParams op;
				memset(&op, 0, sizeof(op));
				if(DialogBoxParam(g_hInst, MAKEINTRESOURCE(IDD_CREATEMOVIE), hWnd, DlgCreateMovie, (LPARAM)&op) &&
					op.Path[0]!='\0')
				{
					startingMovie = true;
					int err=S9xMovieCreate (_tToChar(op.Path), op.ControllersMask, op.Opts, op.Metadata, wcslen(op.Metadata));
					startingMovie = false;
					if(err!=SUCCESS)
					{
						TCHAR* err_string=MOVIE_ERR_COULD_NOT_OPEN;
						switch(err)
						{
						case FILE_NOT_FOUND:
							err_string=MOVIE_ERR_NOT_FOUND;
							break;
						case WRONG_FORMAT:
							err_string=MOVIE_ERR_WRONG_FORMAT;
							break;
						case WRONG_VERSION:
							err_string=MOVIE_ERR_WRONG_VERSION;
							break;
						}
						MessageBox( hWnd, err_string, SNES9X_INFO, MB_OK);
					}
				}
				RestoreSNESDisplay ();// re-enter after dialog
			}
			break;
		case IDM_SNES_JOYPAD:
			MOVIE_LOCKED_SETTING
			SelectInputDevice(SNES_JOYPAD);
			break;
		case IDM_ENABLE_MULTITAP:
			MOVIE_LOCKED_SETTING
			TogglePort2Device(SNES_MULTIPLAYER5);
			break;
		case IDM_SCOPE_TOGGLE:
			MOVIE_LOCKED_SETTING
			TogglePort2Device(SNES_SUPERSCOPE);
			break;
		case IDM_SCOPE_SHOW_CROSSHAIR:
			GUI.SuperScopeCrosshairVisible = !GUI.SuperScopeCrosshairVisible;
			if (GUI.SuperScopeCrosshairVisible)
				S9xSetControllerCrosshair(X_SUPERSCOPE, 2, "White", "Black");
			else
				S9xSetControllerCrosshair(X_SUPERSCOPE, 0, "Trans", "Trans");
			break;
		case IDM_JUSTIFIER:
			MOVIE_LOCKED_SETTING
			TogglePort2Device(SNES_JUSTIFIER);
			break;
		case IDM_MOUSE_TOGGLE:
			MOVIE_LOCKED_SETTING
			SelectInputDevice(SNES_MOUSE);
			break;
		case IDM_MOUSE_SWAPPED:
			MOVIE_LOCKED_SETTING
			TogglePort2Device(SNES_MOUSE_SWAPPED);
			break;
		case IDM_MULTITAP8:
			MOVIE_LOCKED_SETTING
			SelectInputDevice(SNES_MULTIPLAYER8);
			break;
		case IDM_JUSTIFIERS:
			MOVIE_LOCKED_SETTING
			TogglePort2Device(SNES_JUSTIFIER_2);
			break;
		case IDM_MACSRIFLE_TOGGLE:
			MOVIE_LOCKED_SETTING
			TogglePort2Device(SNES_MACSRIFLE);
			break;
		case ID_INPUT_TVREMOTE_OFF:
		case ID_INPUT_TVREMOTE_AUTO:
		case ID_INPUT_TVREMOTE_VENDOR0 + 0:
		case ID_INPUT_TVREMOTE_VENDOR0 + 1:
		case ID_INPUT_TVREMOTE_VENDOR0 + 2:
		case ID_INPUT_TVREMOTE_VENDOR0 + 3:
		case ID_INPUT_TVREMOTE_VENDOR0 + 4:
		case ID_INPUT_TVREMOTE_VENDOR0 + 5:
		case ID_INPUT_TVREMOTE_VENDOR0 + 6:
		case ID_INPUT_TVREMOTE_VENDOR0 + 7:
		case ID_INPUT_TVREMOTE_VENDOR0 + 8:
		case ID_INPUT_TVREMOTE_VENDOR0 + 9:
		case ID_INPUT_TVREMOTE_VENDOR0 + 10:
		case ID_INPUT_TVREMOTE_VENDOR0 + 11:
		{
			// Input > TV Remote: the maker's remote (and its TV) at player 1's Game Boy Color
			static char message[64];
			GBTvRemoteVendor = LOWORD(wParam) == ID_INPUT_TVREMOTE_OFF ? -1 : LOWORD(wParam) == ID_INPUT_TVREMOTE_AUTO ? S9X_TVREMOTE_AUTO :
			                   (int) LOWORD(wParam) - ID_INPUT_TVREMOTE_VENDOR0;
			S9xSGBSetTvRemote (GBTvRemoteVendor);
			if (GBTvRemoteVendor == -1)
				S9xSetInfoString ("TV remote: off");
			else if (S9xSGBTvRemoteInUse () < 0)
				S9xSetInfoString ("TV remote: Auto");
			else
			{
				// Auto names the maker it picked for the loaded game
				snprintf (message, sizeof (message), GBTvRemoteVendor == S9X_TVREMOTE_AUTO ? "TV remote: Auto (%s)" : "TV remote: %s",
				          S9xSGBTvRemoteVendorName (S9xSGBTvRemoteInUse ()));
				S9xSetInfoString (message);
			}
			break;
		}
		case ID_INPUT_PACHINKO_CONNECT:
			MOVIE_LOCKED_SETTING
			if (!((1 << SNES_PACHINKO) & GUI.ValidControllerOptions))
				break;
			TogglePort2Device(SNES_PACHINKO);
			break;

		// Barcodes: the loaded game's system picks the reader - the Barcode
		// Battler II on port 2 for a SNES game, Bardigun's reader for that
		// game, the Barcode Boy on the link port for any other Game Boy game.
		// Connect stays across loads, the reader following the system;
		// scanning is only offered to a game that reads its reader.
		case ID_INPUT_BARCODE_CONNECT:
		{
			const S9xBarcodeReader reader = S9xBarcodeReaderFor(!Settings.StopEmulation);
			if (reader == S9X_BARCODE_NONE || (!S9xBarcodeReaderConnected() && !WinBarcodePortFree(reader)))
				break;
			S9xBarcodeReaderConnect(!S9xBarcodeReaderConnected());
			if (S9xBarcodeReaderConnected() && reader != S9X_BARCODE_BATTLER)
				GBMobileConnect(false);
			char msg[96];
			if (S9xBarcodeReaderConnected())
				snprintf(msg, sizeof(msg), "%s connected to %s", S9xBarcodeReaderName(reader), S9xBarcodeReaderPort(reader));
			else
				snprintf(msg, sizeof(msg), "%s disconnected", S9xBarcodeReaderName(reader));
			S9xSetInfoString(msg);
			WinBarcodeConnectChanged();
			break;
		}
		case ID_INPUT_BARCODE_SCAN:
		{
			const S9xBarcodeReader reader = S9xBarcodeReaderFor(!Settings.StopEmulation);
			if (!S9xBarcodeReaderGameReads(reader) || !WinBarcodePortFree(reader))
				break;
			WinShowBarcodeDialog(GUI.hWnd, reader);
			break;
		}
		case ID_INPUT_BARCODE_RESCAN:
		{
			const S9xBarcodeReader reader = S9xBarcodeReaderFor(!Settings.StopEmulation);
			const std::string code = S9xBarcodeReaderLastCode(reader);
			if (BarcodeRescanReady() && WinBarcodePortFree(reader) &&
			    S9xBarcodeReaderScan(reader, code.c_str()))
				WinBarcodeScanned(reader);
			break;
		}

			//start turbo
		case ID_TURBO_R:
			GUI.TurboMask^=TURBO_R_MASK;
			if(GUI.TurboMask&TURBO_R_MASK)
				S9xSetInfoString (WINPROC_TURBO_R_ON);
			else S9xSetInfoString (WINPROC_TURBO_R_OFF);
			break;
		case ID_TURBO_L:
			GUI.TurboMask^=TURBO_L_MASK;
			if(GUI.TurboMask&TURBO_L_MASK)
				S9xSetInfoString (WINPROC_TURBO_L_ON);
			else S9xSetInfoString (WINPROC_TURBO_L_OFF);
			break;
		case ID_TURBO_A:
			GUI.TurboMask^=TURBO_A_MASK;
			if(GUI.TurboMask&TURBO_A_MASK)
				S9xSetInfoString (WINPROC_TURBO_A_ON);
			else S9xSetInfoString (WINPROC_TURBO_A_OFF);
			break;
		case ID_TURBO_B:
			GUI.TurboMask^=TURBO_B_MASK;
			if(GUI.TurboMask&TURBO_B_MASK)
				S9xSetInfoString (WINPROC_TURBO_B_ON);
			else S9xSetInfoString (WINPROC_TURBO_B_OFF);
			break;
		case ID_TURBO_Y:
			GUI.TurboMask^=TURBO_Y_MASK;
			if(GUI.TurboMask&TURBO_Y_MASK)
				S9xSetInfoString (WINPROC_TURBO_Y_ON);
			else S9xSetInfoString (WINPROC_TURBO_Y_OFF);
			break;
		case ID_TURBO_X:
			GUI.TurboMask^=TURBO_X_MASK;
			if(GUI.TurboMask&TURBO_X_MASK)
				S9xSetInfoString (WINPROC_TURBO_X_ON);
			else S9xSetInfoString (WINPROC_TURBO_X_OFF);
			break;
		case ID_TURBO_START:
			GUI.TurboMask^=TURBO_STA_MASK;
			if(GUI.TurboMask&TURBO_STA_MASK)
				S9xSetInfoString (WINPROC_TURBO_START_ON);
			else S9xSetInfoString (WINPROC_TURBO_START_OFF);
			break;
		case ID_TURBO_SELECT:
			GUI.TurboMask^=TURBO_SEL_MASK;
			if(GUI.TurboMask&TURBO_SEL_MASK)
				S9xSetInfoString (WINPROC_TURBO_SEL_ON);
			else S9xSetInfoString (WINPROC_TURBO_SEL_OFF);
			break;
		case ID_TURBO_LEFT:
			GUI.TurboMask^=TURBO_LEFT_MASK;
			if(GUI.TurboMask&TURBO_LEFT_MASK)
				S9xSetInfoString (WINPROC_TURBO_LEFT_ON);
			else S9xSetInfoString (WINPROC_TURBO_LEFT_OFF);
			break;
		case ID_TURBO_UP:
			GUI.TurboMask^=TURBO_UP_MASK;
			if(GUI.TurboMask&TURBO_UP_MASK)
				S9xSetInfoString (WINPROC_TURBO_UP_ON);
			else S9xSetInfoString (WINPROC_TURBO_UP_OFF);
			break;
		case ID_TURBO_RIGHT:
			GUI.TurboMask^=TURBO_RIGHT_MASK;
			if(GUI.TurboMask&TURBO_RIGHT_MASK)
				S9xSetInfoString (WINPROC_TURBO_RIGHT_ON);
			else S9xSetInfoString (WINPROC_TURBO_RIGHT_OFF);
			break;
		case ID_TURBO_DOWN:
			GUI.TurboMask^=TURBO_DOWN_MASK;
			if(GUI.TurboMask&TURBO_DOWN_MASK)
				S9xSetInfoString (WINPROC_TURBO_DOWN_ON);
			else S9xSetInfoString (WINPROC_TURBO_DOWN_OFF);
			break;
			//end turbo
		case ID_OPTIONS_DISPLAY:
			{
				RestoreGUIDisplay ();

				if(GUI.FullScreen)
					ToggleFullScreen();
				DialogBox(g_hInst, MAKEINTRESOURCE(IDD_NEWDISPLAY), hWnd, DlgFunky);

				SwitchToGDI();

				RestoreSNESDisplay ();

				S9xSetWinPixelFormat ();
				S9xInitUpdate();

				IPPU.RenderThisFrame = false;

				RECT rect;
				GetClientRect (GUI.hWnd, &rect);
				InvalidateRect (GUI.hWnd, &rect, true);

				// The widescreen switch swaps the cart for a game the table can
				// patch: load it again, patched or not as the switch now says.
				if (S9xWidescreenReloadNeeded() && ReloadLoadedGame())
				{
					WinDisplayApplyChanges();	// the picture changed shape
					WinRefreshDisplay();
				}
				break;
			}

		case ID_OPTIONS_JOYPAD:
            RestoreGUIDisplay ();
            InitInputCustomControl();
			DialogBox(g_hInst, MAKEINTRESOURCE(IDD_INPUTCONFIG), hWnd, DlgInputConfig);
            RestoreSNESDisplay ();
            ChangeInputDevice ();
            break;

		case ID_OPTIONS_KEYCUSTOM:
            RestoreGUIDisplay ();
            InitKeyCustomControl();
			{
				INITCOMMONCONTROLSEX icex = { sizeof(INITCOMMONCONTROLSEX), ICC_TAB_CLASSES };
				InitCommonControlsEx(&icex);
			}
			DialogBox(g_hInst, MAKEINTRESOURCE(IDD_KEYCUSTOM), hWnd, DlgHotkeyConfig);
            RestoreSNESDisplay ();
            break;

		case ID_EMULATION_BACKGROUNDINPUT:
			if (S9xSGBLinkIsEnabled ())
			{
				S9xSetInfoString ("Link cable: background input stays on while linked");
				break;
			}
			GUI.BackgroundInput = !GUI.BackgroundInput;
			if(!GUI.hHotkeyTimer)
				GUI.hHotkeyTimer = timeSetEvent (32, 0, (LPTIMECALLBACK)HotkeyTimer, 0, TIME_PERIODIC);
			break;

        case ID_INPUT_BACKGROUNDKEYBOARDHOTKEYS:
            GUI.BackgroundKeyHotkeys = !GUI.BackgroundKeyHotkeys;
            break;

        case ID_INPUT_DETECTGAMEPADCHANGES:
            S9xDetectJoypads();
            break;

        case ID_INPUT_ENABLERUMBLE:
            GUI.EnableRumble = !GUI.EnableRumble;
            break;

        case ID_INPUT_SWAPRUMBLEMOTORS:
            GUI.SwapRumbleMotors = !GUI.SwapRumbleMotors;
            break;

		case ID_FILE_LOADMULTICART:
			{
				RestoreGUIDisplay ();

				const bool ok = (1 <= DialogBoxParam(g_hInst, MAKEINTRESOURCE(IDD_MULTICART), GUI.hWnd, DlgMultiROMProc, (LPARAM)NULL));

				if(ok)
				{
					LoadROM(multiRomA, multiRomB);
				}

				RestoreSNESDisplay ();
			}
			break;

		case ID_FILE_LOAD_GAME:
			{
				TCHAR filename [_MAX_PATH];

				RestoreGUIDisplay ();

				if(DoOpenRomDialog(filename)) {
					LoadROM(filename);
				}

				RestoreSNESDisplay ();
			}
			break;

		case ID_FILE_EXIT:
            S9xSetPause (PAUSE_EXIT);
            PostMessage (hWnd, WM_CLOSE, 0, 0);
            break;

		case ID_WINDOW_HIDEMENUBAR:
            if( GetMenu( GUI.hWnd) == NULL)
                SetMenu( GUI.hWnd, GUI.hMenu);
            else
                SetMenu( GUI.hWnd, NULL);
            break;

#ifdef KAILLERA_SUPPORT
		case ID_KAILLERA_NETPLAY:
			Kaillera_Win32_RegisterCallbacks();
			RestoreGUIDisplay();
			DialogBox(g_hInst, MAKEINTRESOURCE(IDD_KAILLERA_CLIENT), hWnd, DlgKailleraClient);
			RestoreSNESDisplay();
			break;
		case ID_KAILLERA_HOST_SERVER:
			Kaillera_Win32_RegisterCallbacks();
			RestoreGUIDisplay();
			DialogBox(g_hInst, MAKEINTRESOURCE(IDD_KAILLERA_SERVER), hWnd, DlgKailleraServer);
			RestoreSNESDisplay();
			break;
		case ID_KAILLERA_END_GAME:
			if (KailleraClientIsPlaying() || KailleraClientGetState() == KCLIENT_GAME_STARTING)
			{
				KailleraClientEndGame(); // sends DropGame, stays in room
				Settings.StopEmulation = TRUE; // clear the screen
				// Reopen dialog - player stays in game room
				RestoreGUIDisplay();
				DialogBox(g_hInst, MAKEINTRESOURCE(IDD_KAILLERA_CLIENT), hWnd, DlgKailleraClient);
				RestoreSNESDisplay();
			}
			break;
#endif

#ifdef NETPLAY_SUPPORT
		case ID_NETPLAY_SERVER:
            S9xRestoreWindowTitle ();
            EnableServer (!Settings.NetPlayServer);
			if(Settings.NetPlayServer)
			{
				TCHAR localhostmsg [512];
				// FIXME: need winsock2.h for this, don't know how to include it
				//struct addrinfo *aiList = NULL;
				//if(getaddrinfo("localhost", Settings.Port, NULL, &aiList) == 0)
				//{
				//	sprintf(localhostmsg, "Your server address is: %s", aiList->ai_canonname);
				//	MessageBox(GUI.hWnd,localhostmsg,"Note",MB_OK);
				//}
				//else
				{
					char localhostname [256];
					gethostname(localhostname,256);
					_sntprintf_s(localhostmsg, _countof(localhostmsg), _TRUNCATE, _L(TEXT("Your host name is: %s\nYour port number is: %d")), (TCHAR *)_tFromChar(localhostname), Settings.Port);
					MessageBox(GUI.hWnd,localhostmsg,_L(TEXT("Note")),MB_OK);
				}
			}
            break;
        case ID_NETPLAY_CONNECT:
            RestoreGUIDisplay ();
			if(1<=DialogBoxParam(g_hInst, MAKEINTRESOURCE(IDD_NETCONNECT), hWnd, DlgNetConnect,(LPARAM)&hostname))

            {


				S9xSetPause (PAUSE_NETPLAY_CONNECT);

				if (!S9xNPConnectToServer (_tToChar(hostname), Settings.Port,
					Memory.ROMName))
                {
                    S9xClearPause (PAUSE_NETPLAY_CONNECT);
                }
            }

			RestoreSNESDisplay ();
            break;
        case ID_NETPLAY_DISCONNECT:
            if (Settings.NetPlay)
            {
                Settings.NetPlay = FALSE;
                S9xNPDisconnect ();
            }
            if (Settings.NetPlayServer)
            {
                Settings.NetPlayServer = FALSE;
                S9xNPStopServer ();
            }
            break;
        case ID_NETPLAY_OPTIONS:
			{
				bool8 old_netplay_server = Settings.NetPlayServer;
				RestoreGUIDisplay ();
				if(1<=DialogBox(g_hInst, MAKEINTRESOURCE(IDD_NPOPTIONS), hWnd, DlgNPOptions))
				{
					if (old_netplay_server != Settings.NetPlayServer)
					{
						Settings.NetPlayServer = old_netplay_server;
						S9xRestoreWindowTitle ();
						EnableServer (!Settings.NetPlayServer);
					}
				}
				RestoreSNESDisplay ();
				break;
			}
        case ID_NETPLAY_SYNC:
            S9xNPServerQueueSyncAll ();
            break;
        case ID_NETPLAY_ROM:
            if (NPServer.SyncByReset)
            {
			if (MessageBox (GUI.hWnd, TEXT(WINPROC_NET_RESTART), SNES9X_WARN,
											MB_OKCANCEL | MB_ICONWARNING) == IDCANCEL)
											break;
            }
            S9xNPServerQueueSendingROMImage ();
            break;
        case ID_NETPLAY_SEND_ROM_ON_CONNECT:
            NPServer.SendROMImageOnConnect ^= TRUE;
            break;
        case ID_NETPLAY_SYNC_BY_RESET:
            NPServer.SyncByReset ^= TRUE;
            break;
#endif
        case ID_SOUND_8000HZ:
		case ID_SOUND_11025HZ:
		case ID_SOUND_16000HZ:
		case ID_SOUND_22050HZ:
		case ID_SOUND_30000HZ:
		case ID_SOUND_35000HZ:
		case ID_SOUND_44100HZ:
		case ID_SOUND_48000HZ:
		case ID_SOUND_32000HZ:
		case ID_SOUND_32040HZ:
            for( i = 0; i < COUNT(SoundRates); i ++)
				if (SoundRates[i].ident == (int) wParam)
				{
                    Settings.SoundPlaybackRate = SoundRates [i].rate;
					S9xSetMuted(false);
					ReInitSound();
                    break;
				}
				break;

		case ID_SOUND_16MS:
			GUI.SoundBufferSize = 16;
			ReInitSound();
			break;
		case ID_SOUND_32MS:
			GUI.SoundBufferSize = 32;
			ReInitSound();
			break;
		case ID_SOUND_48MS:
			GUI.SoundBufferSize = 48;
			ReInitSound();
			break;
		case ID_SOUND_64MS:
			GUI.SoundBufferSize = 64;
			ReInitSound();
			break;
		case ID_SOUND_80MS:
			GUI.SoundBufferSize = 80;
			ReInitSound();
			break;
		case ID_SOUND_96MS:
			GUI.SoundBufferSize = 96;
			ReInitSound();
			break;
		case ID_SOUND_112MS:
			GUI.SoundBufferSize = 112;
			ReInitSound();
			break;
		case ID_SOUND_128MS:
			GUI.SoundBufferSize = 128;
			ReInitSound();
			break;
		case ID_SOUND_144MS:
			GUI.SoundBufferSize = 144;
			ReInitSound();
			break;
		case ID_SOUND_160MS:
			GUI.SoundBufferSize = 160;
			ReInitSound();
			break;
		case ID_SOUND_176MS:
			GUI.SoundBufferSize = 176;
			ReInitSound();
			break;
		case ID_SOUND_192MS:
			GUI.SoundBufferSize = 192;
			ReInitSound();
			break;
		case ID_SOUND_208MS:
			GUI.SoundBufferSize = 208;
			ReInitSound();
			break;


        case ID_CHANNELS_CHANNEL1: S9xToggleSoundChannel(0); break;
        case ID_CHANNELS_CHANNEL2: S9xToggleSoundChannel(1); break;
        case ID_CHANNELS_CHANNEL3: S9xToggleSoundChannel(2); break;
        case ID_CHANNELS_CHANNEL4: S9xToggleSoundChannel(3); break;
        case ID_CHANNELS_CHANNEL5: S9xToggleSoundChannel(4); break;
        case ID_CHANNELS_CHANNEL6: S9xToggleSoundChannel(5); break;
        case ID_CHANNELS_CHANNEL7: S9xToggleSoundChannel(6); break;
        case ID_CHANNELS_CHANNEL8: S9xToggleSoundChannel(7); break;
        case ID_CHANNELS_ENABLEALL: S9xToggleSoundChannel(8); break;

		case ID_SOUND_MUTE:
			S9xSetMuted(!GUI.Mute);
			break;

        case ID_SOUND_SYNC:
            Settings.SoundSync = !Settings.SoundSync;
			S9xDisplayStateChange (WINPROC_SYNC_SND, Settings.SoundSync);
            break;
        case ID_SOUND_OPTIONS:
			{
				if (s_hSoundOptsDlg)
				{
					SetForegroundWindow(s_hSoundOptsDlg);
					break;
				}
				RestoreGUIDisplay ();
				s_hSoundOptsDlg = CreateDialogParam(g_hInst,MAKEINTRESOURCE(IDD_SOUND_OPTS),hWnd,DlgSoundConf, (LPARAM)&Settings);
				if (!s_hSoundOptsDlg)
					RestoreSNESDisplay ();
				break;
			}
		case ID_SOUND_AUDIOWAVEFORM:
			ToggleAudioWaveform(g_hInst, hWnd);
			break;
		case ID_WINDOW_FULLSCREEN:
			ToggleFullScreen ();
			break;
		case ID_WINDOW_SIZE_1X:
		case ID_WINDOW_SIZE_2X:
		case ID_WINDOW_SIZE_3X:
		case ID_WINDOW_SIZE_4X:
		case ID_WINDOW_SIZE_5X:
		case ID_WINDOW_SIZE_6X:
		case ID_WINDOW_SIZE_7X:
		case ID_WINDOW_SIZE_8X:
		case ID_WINDOW_SIZE_9X:
		case ID_WINDOW_SIZE_10X:
			UINT factor, newWidth, newHeight;
			RECT margins;
			factor = (wParam & 0xffff) - ID_WINDOW_SIZE_1X + 1;
			// Multiples of the loaded content's own picture, so a Game Boy
			// cart gets 160x144 steps rather than the SNES's.
			WinGetContentSize(&newWidth, &newHeight);
			newWidth *= factor;
			newHeight *= factor;

			margins = GetWindowMargins(GUI.hWnd,newWidth);
			newHeight += margins.top + margins.bottom;
			newWidth += margins.left + margins.right;

			SetWindowPos(GUI.hWnd, NULL, 0, 0, newWidth, newHeight, SWP_NOMOVE);
			break;
		case ID_WINDOW_STRETCH:
			GUI.Stretch = !GUI.Stretch;
			WinDisplayApplyChanges();
			WinRefreshDisplay();
			break;
		case ID_WINDOW_ASPECTRATIO:
			GUI.AspectRatio = !GUI.AspectRatio;
			WinDisplayApplyChanges();
			WinRefreshDisplay();
			break;
		case ID_WINDOW_BILINEAR:
			Settings.BilinearFilter = !Settings.BilinearFilter;
			WinDisplayApplyChanges();
			WinRefreshDisplay();
			break;
		case ID_VIDEO_SHOWFRAMERATE:
			Settings.DisplayFrameRate = !Settings.DisplayFrameRate;
			break;
		case ID_VIDEO_SHOWFRAMENUMBER:
			Settings.DisplayFrameNumber = !Settings.DisplayFrameNumber;
			break;
		case ID_VIDEO_SHOWINPUT:
			ToggleInputDisplay();
			break;
		case ID_VIDEO_3DVIEW:
			Toggle3DView();
			break;
		case ID_VIDEO_3D_OSD:
			WinSet3DViewFrames(!Win3DViewFrames());
			break;
		case ID_VIDEO_3D_DEPTH:
			WinSet3DViewDepth(!Win3DViewDepth());
			break;
		case ID_VIDEO_3D_SMOOTH:
			WinSet3DViewSmooth(!Win3DViewSmooth());
			break;
		case ID_VIDEO_3D_AA:
			WinSet3DViewAntiAlias(!Win3DViewAntiAlias());
			break;
		case ID_VIDEO_3D_SHADOWS:
		case ID_VIDEO_3D_ROUNDEDGES:
		case ID_VIDEO_3D_GAMELIGHTS:
		case ID_VIDEO_3D_OCCLUSION:
		case ID_VIDEO_3D_DIORAMA:
		case ID_VIDEO_3D_TILTSHIFT:
		case ID_VIDEO_3D_HAZE:
		case ID_VIDEO_3D_TURNTABLE:
		case ID_VIDEO_3D_LEANMOUSE:
		case ID_VIDEO_3D_SWAY:
		case ID_VIDEO_3D_LEANSCROLL:
		case ID_VIDEO_3D_LEANTILT:
		case ID_VIDEO_3D_MODE7:
		case ID_VIDEO_3D_PAINTER:
			WinSet3DSwitch(Switch3D(LOWORD(wParam)), !Win3DSwitch(Switch3D(LOWORD(wParam))));
			break;
		case ID_VIDEO_3D_SHAPE_FIRST:
		case ID_VIDEO_3D_SHAPE_FIRST + 1:
		case ID_VIDEO_3D_SHAPE_FIRST + 2:
			WinSet3DShape(LOWORD(wParam) - ID_VIDEO_3D_SHAPE_FIRST);
			break;
		case ID_VIDEO_3D_STEREO_FIRST:
		case ID_VIDEO_3D_STEREO_FIRST + 1:
		case ID_VIDEO_3D_STEREO_FIRST + 2:
		case ID_VIDEO_3D_STEREO_FIRST + 3:
			WinSet3DStereo(LOWORD(wParam) - ID_VIDEO_3D_STEREO_FIRST);
			break;
		case ID_VIDEO_3D_CLEARPAINT:
			Win3DClearPaint();
			break;
		case ID_VIDEO_3D_SAVEGIF:
			Win3DSaveTurntable(hWnd);
			break;
		case ID_VIDEO_3D_EXPORT:
			Win3DExportModel(hWnd);
			break;
		case ID_VIDEO_3D_RESET:
			WinReset3DView();
			break;
		case ID_VIDEO_3D_SETTINGS:
			Win3DSettingsDialog(hWnd);
			break;
		case ID_VIDEO_COLORCORRECTION:
			if (s_hColorDlg)
			{
				SetForegroundWindow(s_hColorDlg);
				break;
			}
			RestoreGUIDisplay();
			s_hColorDlg = CreateDialogParam(g_hInst, MAKEINTRESOURCE(IDD_COLORCORRECTION), hWnd, DlgColorCorrectionProc, 0);
			if (!s_hColorDlg)
				RestoreSNESDisplay();
			break;
		case ID_SAVESCREENSHOT:
			WinRequestScreenshot();
			break;
		case ID_SAVESCREENSHOT_CLIPBOARD:
			// lParam: the player whose window's right-click menu asked; 0 from the menu bar
			WinRequestClipboardScreenshot((int)lParam);
			break;
		case ID_FILE_SAVE_SPC_DATA:
			S9xDumpSPCSnapshot();
			S9xMessage(S9X_INFO, 0, INFO_SAVE_SPC);
			break;
		case ID_FILE_SAVE_SRAM_DATA: {
			// Battery-less carts have nothing to write; without this check
			// SaveSRAM's FALSE return would read as a write error.
			const bool no_sram = S9xSGBIsActive()
				? !S9xSGBHasBattery()
				: (!Memory.SRAMSize && !(Multi.cartType && Multi.sramSizeB)) ||
				  (Settings.SuperFX && (Memory.ROMType < 0x15 || Memory.ROMType == 0x17)) ||
				  (Settings.SA1 && Memory.ROMType == 0x34);
			if (no_sram)
			{
				S9xMessage(S9X_INFO, 0, SRM_NO_BATTERY);
				break;
			}
			bool8 success = Memory.SaveSRAM (S9xGetFilename (".srm", SRAM_DIR).c_str());
			if (success)
				S9xMessage(S9X_INFO, 0, SRM_SAVED);
			else
				S9xMessage(S9X_ERROR, S9X_FREEZE_FILE_INFO, SRM_SAVE_FAILED);
		}	break;
		case ID_FILE_LOAD_SRAM_DATA: {
			if (Settings.StopEmulation)
				break;

			TCHAR picked[MAX_PATH];
			picked[0] = TEXT('\0');

			OPENFILENAME ofn;
			ZeroMemory (&ofn, sizeof ofn);
			ofn.lStructSize     = sizeof(ofn);
			ofn.hwndOwner       = GUI.hWnd;
			ofn.lpstrFilter     = TEXT("Battery saves\0*.sav;*.sav2;*.sav3;*.sav4;*.srm\0All Files\0*.*\0\0");
			ofn.lpstrFile       = picked;
			ofn.nMaxFile        = MAX_PATH;
			ofn.lpstrInitialDir = S9xGetDirectoryT (SRAM_DIR);
			ofn.lpstrTitle      = TEXT("Load S-RAM Data");
			ofn.Flags           = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;

			RestoreGUIDisplay ();
			if (GetOpenFileName (&ofn))
			{
				char chosen[MAX_PATH];
				strncpy (chosen, _tToChar (picked), MAX_PATH - 1);
				chosen[MAX_PATH - 1] = '\0';

				bool ok;
				if (S9xSGBIsActive ())
				{
					// Straight to the battery loader: Memory.LoadSRAM rewrites
					// the extension and would load the player-index file back.
					ok = S9xSGBLoadBatteryFromPath (chosen);

					// Keep writing to the file just loaded, or the next save
					// would land on the index-derived name and overwrite it.
					if (ok)
					{
						strncpy (Settings.GBSramPathOverride, chosen,
						         sizeof(Settings.GBSramPathOverride) - 1);
						Settings.GBSramPathOverride[sizeof(Settings.GBSramPathOverride) - 1] = '\0';
					}
				}
				else
					ok = Memory.LoadSRAM (chosen) != FALSE;

				// Reboot so the game re-reads the save it was just given.
				// Mid-game the old save is already in work RAM, and an
				// in-game save would overwrite the file just loaded.
				// Reset does not clear cart SRAM, so the load survives it.
				if (ok)
					S9xReset ();

				S9xSetInfoString (ok ? "S-RAM loaded" : "S-RAM load failed");
			}
			RestoreSNESDisplay ();
		}	break;
		case ID_SAVEMEMPACK: {
			std::string filename = S9xGetFilenameInc(".bs", SRAM_DIR);
			bool8 success = Memory.SaveMPAK(filename.c_str());
			if (!success)
				S9xMessage(S9X_ERROR, 0, MPAK_SAVE_FAILED);
			else
			{
				sprintf(String, "Saved Memory Pack %s", filename.c_str());
				S9xMessage(S9X_INFO, 0, String);
			}
		}	break;
		case ID_EMULATION_SOFT_RESET:
		case ID_EMULATION_HARD_RESET:
			GBSeatMachinesRequestReset ();   // a machine seat power-cycles on its next turn
#ifdef NETPLAY_SUPPORT
			if (Settings.NetPlayServer)
			{
				S9xNPReset ();
				ReInitSound();
			}
			else
				if (!Settings.NetPlay)
#endif
				{
					S9xMovieUpdateOnReset ();
					if(S9xMoviePlaying())
						S9xMovieStop (TRUE);
					if (cmd_id == ID_EMULATION_HARD_RESET)
					{
						// A BIOS assigned since the cart loaded is only read by a
						// load, and a power cycle is when it should take over.
						if (S9xBiosChangedSinceLoad())
							ReloadLoadedGame();
						else
						{
							S9xReset ();
							// Only a power-cycle the user asked for: S9xReset also runs
							// inside every non-fast state load, soft reset included.
							S9xAnnounceGBBios();
						}
					}
					else
						S9xSoftReset ();
					ReInitSound();
#ifdef RETROACHIEVEMENTS_SUPPORT
					RA_OnReset();
#endif
					S9xLuaNotifyReset(cmd_id == ID_EMULATION_HARD_RESET);
				}
				if(!S9xMovieRecording())
					Settings.Paused = false;
				break;
		case ID_FILE_PAUSE:
			Settings.Paused = !Settings.Paused;
			Settings.FrameAdvance = false;
			GUI.FrameAdvanceJustPressed = 0;
			break;
		case ID_FILE_LOAD_OOPS:
			FreezeUnfreezeSlot(-1, FALSE);
			break;
        case ID_FILE_LOAD_FILE:
            FreezeUnfreezeDialog(FALSE);
            break;
        case ID_FILE_LOAD_PREVIEW:
            FreezeUnfreezeDialogPreview(FALSE);
            break;
        case ID_FILE_SAVE_FILE:
            FreezeUnfreezeDialog(TRUE);
            break;
        case ID_FILE_SAVE_PREVIEW:
            FreezeUnfreezeDialogPreview(TRUE);
            break;
		case ID_DEBUG_VRAM_VIEWER:
            WinShowVRAMViewerDialog();
			break;
		case ID_DEBUG_TILEMAP_VIEWER:
            WinShowTilemapViewerDialog();
			break;
		case ID_DEBUG_SPRITE_VIEWER:
            WinShowSpriteViewerDialog();
			break;
		case ID_DEBUG_GB_TILE_VIEWER:
            WinShowGBTileViewerDialog();
			break;
		case ID_DEBUG_GB_TILEMAP_VIEWER:
            WinShowGBTilemapViewerDialog();
			break;
		case ID_DEBUG_GB_SPRITE_VIEWER:
            WinShowGBSpriteViewerDialog();
			break;
		case ID_DEBUG_HEX_EDITOR:
			WinShowHexEditorDialog();
			break;
		// The 1-5 hotkeys drive the same mask, and the checkmarks are derived
		// in CheckMenuStates, so the two stay in step either way round.
		case ID_DEBUG_SHOW_BG1:
		case ID_DEBUG_SHOW_BG2:
		case ID_DEBUG_SHOW_BG3:
		case ID_DEBUG_SHOW_BG4:
		case ID_DEBUG_SHOW_SPRITES: {
			int layer = LOWORD(wParam) - ID_DEBUG_SHOW_BG1;
			uint8 bit = (uint8)(1 << layer);
			Settings.BG_Forced ^= bit;
			static const char *layerNames[] = {
				WINPROC_BG1, WINPROC_BG2, WINPROC_BG3, WINPROC_BG4, WINPROC_SPRITES
			};
			S9xDisplayStateChange(layerNames[layer], !(Settings.BG_Forced & bit));
			WinRedrawPausedFrame();
			break;
		}
		case ID_DEBUG_BACKDROP_OFF:
		case ID_DEBUG_BACKDROP_MAGENTA:
		case ID_DEBUG_BACKDROP_GREEN:
		case ID_DEBUG_BACKDROP_CYAN:
		case ID_DEBUG_BACKDROP_CHECKER:
			S9xSetBackdropStep(LOWORD(wParam) - ID_DEBUG_BACKDROP_OFF);
			WinRedrawPausedFrame();
			break;
		case ID_DEBUG_CLIPWINDOWS:
			Settings.DisableGraphicWindows = !Settings.DisableGraphicWindows;
			S9xDisplayStateChange(WINPROC_CLIPWIN, !Settings.DisableGraphicWindows);
			WinRedrawPausedFrame();
			break;
		case ID_DEBUG_GB_SHOW_BG:
		case ID_DEBUG_GB_SHOW_WIN:
		case ID_DEBUG_GB_SHOW_OBJ: {
			int gbLayer = LOWORD(wParam) - ID_DEBUG_GB_SHOW_BG;
			bool on = !S9xSGBGetLayerEnabled(gbLayer);
			S9xSGBSetLayerEnabled(gbLayer, on);
			CheckMenuItem(GetMenu(GUI.hWnd), LOWORD(wParam), on ? MF_CHECKED : MF_UNCHECKED);
			static const char *gbLayerNames[] = { WINPROC_GB_BG, WINPROC_GB_WINDOW, WINPROC_GB_SPRITES };
			S9xDisplayStateChange(gbLayerNames[gbLayer], on);
			WinRedrawPausedFrame();
			break;
		}
		case ID_CHEAT_ENTER:
#ifdef RETROACHIEVEMENTS_SUPPORT
			if (!RA_WarnDisableHardcore("Cheat editor"))
				break;
#endif
            WinShowCheatEditorDialog();
			break;
		case ID_CHEAT_SEARCH:
#ifdef RETROACHIEVEMENTS_SUPPORT
			if (!RA_WarnDisableHardcore("Cheat search"))
				break;
#endif
            WinShowCheatSearchDialog();
			break;
		case ID_CHEAT_APPLY:
#ifdef RETROACHIEVEMENTS_SUPPORT
			if (!Settings.ApplyCheats) { // trying to enable cheats
				if (!RA_WarnDisableHardcore("Enabling cheats"))
					break;
			}
#endif
			Settings.ApplyCheats = !Settings.ApplyCheats;
			if (!Settings.ApplyCheats){
				S9xCheatsDisable ();
				S9xMessage (S9X_INFO, S9X_GAME_GENIE_CODE_ERROR, CHEATS_INFO_DISABLED);
			}else{
				S9xCheatsEnable ();
				bool on = false;
				extern struct SCheatData Cheat;
				for (uint32 i = 0; i < Cheat.group.size() && !on; i++)
					if (Cheat.group[i].enabled)
						on = true;
				S9xMessage (S9X_INFO, S9X_GAME_GENIE_CODE_ERROR, on ? CHEATS_INFO_ENABLED : CHEATS_INFO_ENABLED_NONE);
			}
			break;
		case ID_EMULATION_PAUSEWHENINACTIVE:
			if (S9xSGBLinkIsEnabled ())
			{
				S9xSetInfoString ("Link cable: pause-when-inactive stays off while linked");
				break;
			}
			GUI.InactivePause = !GUI.InactivePause;
			break;
		case ID_VIDEO_ALWAYSONTOP:
			GUI.AlwaysOnTop = !GUI.AlwaysOnTop;
			WinApplyAlwaysOnTop();
			ToolWindows_UpdateOwners();
			break;
		case ID_VIDEO_LOCKRESIZE:
			GUI.DisableResize = !GUI.DisableResize;
			WinApplyResizeLock();
			break;
		case ID_EMULATION_GB_LINK_SAME:
			WinGBLinkPlayerItem (2);
			break;
		case ID_EMULATION_GB_LINK_SAME_3:
			WinGBLinkPlayerItem (3);
			break;
		case ID_EMULATION_GB_LINK_SAME_4:
			WinGBLinkPlayerItem (4);
			break;
		case ID_EMULATION_GB_LINK_SAME_5:
		case ID_EMULATION_GB_LINK_SAME_6:
		case ID_EMULATION_GB_LINK_SAME_7:
		case ID_EMULATION_GB_LINK_SAME_8:
		case ID_EMULATION_GB_LINK_SAME_9:
		case ID_EMULATION_GB_LINK_SAME_10:
		case ID_EMULATION_GB_LINK_SAME_11:
		case ID_EMULATION_GB_LINK_SAME_12:
		case ID_EMULATION_GB_LINK_SAME_13:
		case ID_EMULATION_GB_LINK_SAME_14:
		case ID_EMULATION_GB_LINK_SAME_15:
			// Faceball 2000's ring cable: the game's own lobby counts
			// whoever joins (the submenu only exists for that cart).
			WinToggleGBLink (1, (int)((wParam & 0xffff) - ID_EMULATION_GB_LINK_SAME_5 + 5));
			break;
		case ID_EMULATION_GB_LINK_DIFF:
			WinToggleGBLink (2, 2);
			break;
		case ID_EMULATION_GB_LINK_UNLINK:
			WinGBLinkUnlink ();
			break;
		case ID_EMULATION_GB_LINK_RESET_ON_LINK:
			GBLinkResetOnLink = !GBLinkResetOnLink;
			break;
		case ID_EMULATION_GB_LINK_RESET_ON_UNLINK:
			GBLinkResetOnUnlink = !GBLinkResetOnUnlink;
			break;
		case ID_EMULATION_GB_LINK_POWERON_SEAT:
		case ID_EMULATION_GB_LINK_POWERON_MASTER:
		case ID_EMULATION_GB_LINK_POWERON_SAME:
			GBLinkPowerOnOrder = cmd_id - ID_EMULATION_GB_LINK_POWERON_SEAT;
			GBLinkApplyPowerOn ();
			break;
		case ID_EMULATION_GB_LINK_POWERON_LEAD0 + 0:
		case ID_EMULATION_GB_LINK_POWERON_LEAD0 + 1:
		case ID_EMULATION_GB_LINK_POWERON_LEAD0 + 2:
		case ID_EMULATION_GB_LINK_POWERON_LEAD0 + 3:
			GBLinkSetPowerOnLead (cmd_id - ID_EMULATION_GB_LINK_POWERON_LEAD0);
			break;
		case ID_EMULATION_GB_LINK_SPLIT:
			WinToggleGBLinkSplit ();
			break;
		case ID_EMULATION_GB_LINK_IR:
			// Players 1 and 2 face each other in whatever session links them.
			GBLinkInfrared = !GBLinkInfrared;
			S9xSGBSetInfrared (GBLinkInfrared);
			S9xSetInfoString (GBLinkInfrared ? "Infra-red: players 1 and 2 face each other" : "Infra-red: off");
			break;
		case ID_EMULATION_GB_LINK_KISS:
			GBLinkGbKiss = !GBLinkGbKiss;
			S9xSGBSetGbKiss (GBLinkGbKiss);
			S9xSetInfoString (GBLinkGbKiss ? "GB KISS: players 1 and 2 face each other" : "GB KISS: off");
			break;
		case ID_EMULATION_GB_KISSLINK_FILE:
		case ID_EMULATION_GB_KISSLINK_MAP:
			WinKissLinkSend (cmd_id == ID_EMULATION_GB_KISSLINK_MAP);
			break;
		case ID_EMULATION_GB_KISSLINK_RECV:
			WinKissLinkReceiveMap ();
			break;
		case ID_EMULATION_GB_KISSLINK_CANCEL:
			S9xSGBKissLinkCancel ();
			S9xSetInfoString ("GB KISS LINK: cancelled");
			break;
		case ID_EMULATION_GB_MOBILE_CONNECT:
			GBMobileConnect (!S9xSGBMobileConnected ());
			S9xSetInfoString (GBMobileAdapter ? "Mobile Adapter GB connected to player 1's link port" : "Mobile Adapter GB disconnected");
			break;
		case ID_EMULATION_GB_MOBILE_FOLDER:
			GBMobileOpenFolder ();
			break;
		case ID_EMULATION_GB_LINK_CONNECT:
			// lParam rides the master's Game Boy Model + 1 (0 = not
			// specified): a reused window may sit on another console and
			// has to reboot onto the master's before dialing in.
			if (lParam >= 1 && lParam <= S9X_NUM_GBBOOT_POLICIES)
			{
				const uint8 want   = S9xNormalizeGBBootPolicy ((int) (lParam - 1));
				const uint8 active = S9xNormalizeGBBootPolicy (Settings.GBBootPolicy);
				Settings.GBBootPolicy = want;   // covers a later cart pick too
				if (Settings.GBRomPath[0] && want != active)
				{
					TCHAR wpath[_MAX_PATH];
					Utf8ToWide u8(Settings.GBRomPath);
					_tcsncpy(wpath, u8, _MAX_PATH - 1);
					wpath[_MAX_PATH - 1] = 0;
					RestoreGUIDisplay();
					if (LoadROM(wpath))
					{
						S9xReset();
						ReInitSound();
					}
					RestoreSNESDisplay();
				}
			}
			// Dial into whatever session exists; idempotent, so a rejoin
			// request can never unplug an instance that is already on. A
			// connect request always means a socket seat, so the split
			// preference must not hijack it into an in-process session.
			if (!S9xSGBLinkIsEnabled () && !S9xSGBSplitActive () &&
			    !S9xSGBViewerClientActive ())
			{
				const bool split_pref = GBLinkSplitScreen;
				GBLinkSplitScreen = false;
				WinToggleGBLink (Settings.GBRomPath[0] ? 1 : 2, 2);
				GBLinkSplitScreen = split_pref;
			}
			break;
		case ID_EMULATION_GB_LINK_DISCONNECT:
			// A Current Game seat has no socket: leaving means closing its
			// window. Only an Other Game peer unplugs a TCP link here.
			if (S9xSGBViewerClientActive ())
			{
				PostMessage (GUI.hWnd, WM_CLOSE, 0, 0);
				break;
			}
			if (S9xSGBLinkIsEnabled ())
				WinToggleGBLink (WinGetGBLinkMode () ? WinGetGBLinkMode () : 1, 2);
			break;
		case ID_EMULATION_RUNAHEAD_OFF:
			Settings.RunAhead = 0;
			break;
		case ID_EMULATION_RUNAHEAD_1:
			Settings.RunAhead = 1;
			break;
		case ID_EMULATION_RUNAHEAD_2:
			Settings.RunAhead = 2;
			break;
		case ID_EMULATION_RUNAHEAD_3:
			Settings.RunAhead = 3;
			break;
		case ID_EMULATION_RUNAHEAD_4:
			Settings.RunAhead = 4;
			break;
		case ID_SFCBOX_COIN:
			if (SFCBox.Active)
			{
				S9xSFCBoxInsertCoin();
				S9xMessage(S9X_INFO, S9X_INFO, "Coin inserted");
			}
			break;
		case ID_SFCBOX_RESET:
		case ID_SFCBOX_TVGAME:
			if (SFCBox.Active)
				S9xSFCBoxPressSwitch(cmd_id == ID_SFCBOX_RESET ? SFCBOX_RESET_SWITCH : SFCBOX_TVGAME_SWITCH);
			break;
		case ID_SFCBOX_KEYSWITCH0 + 0: case ID_SFCBOX_KEYSWITCH0 + 1:
		case ID_SFCBOX_KEYSWITCH0 + 2: case ID_SFCBOX_KEYSWITCH0 + 3:
		case ID_SFCBOX_KEYSWITCH0 + 4: case ID_SFCBOX_POWER_OFF:
			if (SFCBox.Active)
			{
				// The KROM polls the switch live; only leaving Power OFF
				// needs a reset, the cold boot of a box getting power again.
				const int  ksp = (cmd_id == ID_SFCBOX_POWER_OFF) ? -1 : cmd_id - ID_SFCBOX_KEYSWITCH0;
				const bool power_on = S9xSFCBoxTurnKey(ksp < 0 ? SFCBOX_KEY_POWER_OFF : sfcbox_keyswitch_map[ksp]);
				char msg[48];
				snprintf(msg, sizeof(msg), "SFC-Box keyswitch: %s", ksp < 0 ? "Power OFF" : sfcbox_keyswitch_names[ksp]);
				if (power_on)
				{
					S9xReset();
#ifdef RETROACHIEVEMENTS_SUPPORT
					RA_OnReset();
#endif
				}
				S9xMessage(S9X_INFO, S9X_INFO, msg);
			}
			break;
		case ID_SFCBOX_OSD_JAPANESE:
		case ID_SFCBOX_OSD_ENGLISH:
			Settings.SFCBoxOSDEnglish = (cmd_id == ID_SFCBOX_OSD_ENGLISH);
			break;
		case ID_SFCBOX_OSD_BACKDROP:
			Settings.SFCBoxOSDBackdrop = !Settings.SFCBoxOSDBackdrop;
			break;
		// A different KROM, or a cart swapped in slot 2, is a power cycle: the
		// load saves the outgoing battery RAM and brings the box up again.
		case ID_SFCBOX_KROM_V1:
		case ID_SFCBOX_KROM_V2:
		{
			const uint8 v = (cmd_id == ID_SFCBOX_KROM_V2) ? 2 : 1;
			if (!SFCBox.Active || SFCBox.KROMVersion == v || !(S9xSFCBoxKROMVersions() & v))
				break;
			Settings.SFCBoxKROMVersion = v;
			if (ReloadLoadedGame())
				S9xSetInfoString(v == 2 ? "SFC-Box BIOS: KROM 2.00" : "SFC-Box BIOS: KROM 1.00");
			CheckMenuStates();
			break;
		}
		// Slot 1 takes the PSS-61, slot 2 a PSS-62/63/64. A filled slot gives
		// up its cartridge, an empty one takes a file; either can stay empty,
		// and the KROM then reports the missing cartridge itself.
		case ID_SFCBOX_SLOT0 + 0:
		case ID_SFCBOX_SLOT0 + 1:
		{
			const int slot = cmd_id - ID_SFCBOX_SLOT0;
			if (!SFCBox.Active)
				break;
			if (SFCBox.SlotPresent[slot])
			{
				S9xSFCBoxSetSlot(slot, Memory.ROMFilename.c_str(), "");
				if (ReloadLoadedGame())
					S9xSetInfoString(slot ? "Slot 2 ejected" : "Slot 1 ejected");
				CheckMenuStates();
				break;
			}
			RestoreGUIDisplay();
			OPENFILENAME	ofn;
			TCHAR			szFileName[MAX_PATH];
			szFileName[0] = TEXT('\0');
			memset((LPVOID) &ofn, 0, sizeof(OPENFILENAME));
			ofn.lStructSize = sizeof(OPENFILENAME);
			ofn.hwndOwner   = GUI.hWnd;
			ofn.lpstrFilter = TEXT("SFC-Box Cartridges (*.zip;*.sfc;*.bin)\0*.zip;*.sfc;*.bin\0All Files (*.*)\0*.*\0\0");
			ofn.lpstrFile   = szFileName;
			ofn.nMaxFile    = MAX_PATH;
			ofn.lpstrTitle  = slot ? TEXT("Super Famicom Box - cartridge for slot 2")
			                       : TEXT("Super Famicom Box - cartridge for slot 1");
			ofn.Flags       = OFN_HIDEREADONLY | OFN_FILEMUSTEXIST;
			const bool picked = GetOpenFileName(&ofn) != 0;
			RestoreSNESDisplay();
			if (!picked)
				break;

			const std::string	path = (const char *) _tToChar(szFileName);
			std::vector<uint8>	carts[2];
			bool				fits = false;
			if (S9xSFCBoxReadCarts(path.c_str(), carts) > 0)
				for (int c = 0; c < 2; c++)
					if (!carts[c].empty() && (S9xSFCBoxIsMainCart(carts[c].data()) != 0) == (slot == 0))
						fits = true;
			if (!fits)
			{
				MessageBox(GUI.hWnd,
					slot ? _L(TEXT("That is not a Super Famicom Box slot 2 cartridge (PSS-62, PSS-63 or PSS-64)."))
					     : _L(TEXT("That is not a Super Famicom Box slot 1 cartridge (PSS-61).")),
					_L(TEXT("Super Famicom Box")), MB_OK | MB_ICONWARNING);
				break;
			}
			S9xSFCBoxSetSlot(slot, Memory.ROMFilename.c_str(), path.c_str());
			if (ReloadLoadedGame())
			{
				char msg[128];
				snprintf(msg, sizeof msg, "Slot %d: %s", slot + 1, S9xSFCBoxSlotName(slot));
				S9xSetInfoString(msg);
			}
			CheckMenuStates();
			break;
		}

		case ID_NSS_COIN1:
		case ID_NSS_COIN2:
			if (NSS.Active)
			{
				S9xNSSInsertCoin(cmd_id == ID_NSS_COIN2 ? 1 : 0);
				S9xMessage(S9X_INFO, S9X_INFO, "Coin inserted");
			}
			break;

		case ID_NSS_SERVICE:      if (NSS.Active) S9xNSSPulseButton(NSS_BTN_SERVICE);      break;
		// The service switch and Restart pressed together open the operator
		// menu (bookkeeping, coinage, self test), from a game or the menu.
		case ID_NSS_OPGUIDE:      if (NSS.Active) S9xNSSPulseButton(NSS_BTN_SERVICE | NSS_BTN_RESTART); break;

		case ID_NSS_GAME1:
		case ID_NSS_GAME2:
		case ID_NSS_GAME3:
		{
			// Only ever a panel button, filled socket or not: the operator
			// pages use all three as page keys. Cartridges go in via Mount/Eject.
			static const uint16 game_btn[3] =
				{ NSS_BTN_GAME1, NSS_BTN_GAME2, NSS_BTN_GAME3 };
			if (NSS.Active)
				S9xNSSPulseButton(game_btn[cmd_id - ID_NSS_GAME1]);
			break;
		}

		case ID_NSS_EJECT0 + 0:
		case ID_NSS_EJECT0 + 1:
		case ID_NSS_EJECT0 + 2:
		{
			// A filled socket gives up its cartridge; an empty one takes a
			// cartridge, which is a file to pick.
			const int slot = cmd_id - ID_NSS_EJECT0;
			if (!NSS.Active)
				break;
			if (S9xNSSSlotPresent(slot))
			{
				S9xNSSEjectCart(slot);
				CheckMenuStates();
				break;
			}

			RestoreGUIDisplay();
			OPENFILENAME	ofn;
			TCHAR			szFileName[MAX_PATH];
			TCHAR			title[64];
			szFileName[0] = TEXT('\0');
			_sntprintf_s(title, _countof(title), _TRUNCATE, _L(TEXT("Nintendo Super System - cartridge for slot %d")), slot + 1);
			memset((LPVOID) &ofn, 0, sizeof(OPENFILENAME));
			ofn.lStructSize = sizeof(OPENFILENAME);
			ofn.hwndOwner   = GUI.hWnd;
			ofn.lpstrFilter = TEXT("NSS Cartridges (*.zip;*.bin;*.sfc)\0*.zip;*.bin;*.sfc\0All Files (*.*)\0*.*\0\0");
			ofn.lpstrFile   = szFileName;
			ofn.nMaxFile    = MAX_PATH;
			ofn.lpstrTitle  = title;
			ofn.Flags       = OFN_HIDEREADONLY | OFN_FILEMUSTEXIST;
			if (GetOpenFileName(&ofn))
			{
				if (S9xNSSInsertCart(slot, _tToChar(szFileName)))
				{
					char msg[128];
					snprintf(msg, sizeof msg, "Slot %d: %s", slot + 1, S9xNSSSlotName(slot));
					S9xSetInfoString(msg);
				}
				else
					MessageBox(GUI.hWnd,
						TEXT("That is not a Nintendo Super System cartridge, or the same game ")
						TEXT("is already in another slot."),
						_L(TEXT("Nintendo Super System")), MB_OK | MB_ICONWARNING);
			}
			RestoreSNESDisplay();
			CheckMenuStates();
			break;
		}

		// Super Disc: swapping the disc in the drive. Inserting closes the
		// tray on the new image; the BIOS notices on its next status poll.
		case ID_SUPERDISC_INSERT:
		{
			if (!Settings.SuperDisc || S9xSuperDiscHasDisc())
				break;
			RestoreGUIDisplay();
			OPENFILENAME	ofn;
			TCHAR			szFileName[MAX_PATH];
			szFileName[0] = TEXT('\0');
			memset((LPVOID) &ofn, 0, sizeof(OPENFILENAME));
			ofn.lStructSize = sizeof(OPENFILENAME);
			ofn.hwndOwner   = GUI.hWnd;
			ofn.lpstrFilter = TEXT("CD Images (*.cue;*.iso;*.bin)\0*.cue;*.iso;*.bin\0All Files (*.*)\0*.*\0\0");
			ofn.lpstrFile   = szFileName;
			ofn.nMaxFile    = MAX_PATH;
			ofn.lpstrTitle  = TEXT("Super Disc - insert disc");
			ofn.Flags       = OFN_HIDEREADONLY | OFN_FILEMUSTEXIST;
			if (GetOpenFileName(&ofn))
			{
				if (S9xSuperDiscInsertDisc(_tToChar(szFileName)))
					S9xSetInfoString("Disc inserted");
				else
					MessageBox(GUI.hWnd, _L(TEXT("That file is not a readable CD image.")),
					           _L(TEXT("Super Disc")), MB_OK | MB_ICONWARNING);
			}
			RestoreSNESDisplay();
			S9xRestoreWindowTitle();
			CheckMenuStates();
			break;
		}

		case ID_SUPERDISC_EJECT:
			if (Settings.SuperDisc && S9xSuperDiscHasDisc())
			{
				// A disc game can't run on without its disc: reset back to the
				// BIOS home screen, which then reports the open tray.
				S9xSuperDiscEjectDisc();
				SendMenuCommand(ID_EMULATION_SOFT_RESET);
				S9xSetInfoString("Disc ejected");
				S9xRestoreWindowTitle();
			}
			CheckMenuStates();
			break;

		// The BIOS monitor: reset, then A+X at the title screen.
		case ID_SUPERDISC_DEBUGMENU:
			if (Settings.SuperDisc)
			{
				SendMenuCommand(ID_EMULATION_SOFT_RESET);
				S9xSuperDiscEnterMonitor();
				S9xSetInfoString("Debug menu");
			}
			break;

		// These act on the paid game that is playing; the supervisor ignores
		// them on its menu and during the attract demo.
		case ID_NSS_INSTRUCTIONS: if (S9xNSSGameRunning()) S9xNSSPulseButton(NSS_BTN_INSTRUCTIONS); break;
		case ID_NSS_PAGEUP:       if (S9xNSSGameRunning()) S9xNSSPulseButton(NSS_BTN_PAGEUP);       break;
		case ID_NSS_PAGEDOWN:     if (S9xNSSGameRunning()) S9xNSSPulseButton(NSS_BTN_PAGEDOWN);     break;
		// Restart also leaves each operator page and, with Free Play on, adds
		// credits on the game menu, so it stays live outside a game.
		case ID_NSS_RESTART:      if (NSS.Active) S9xNSSPulseButton(NSS_BTN_RESTART);              break;

		case ID_NSS_DIP0 + 0: case ID_NSS_DIP0 + 1: case ID_NSS_DIP0 + 2:
		case ID_NSS_DIP0 + 3: case ID_NSS_DIP0 + 4: case ID_NSS_DIP0 + 5:
		case ID_NSS_DIP0 + 6: case ID_NSS_DIP0 + 7:
			// Normally flipped in place by DipMenuFilter; this is the
			// fallback for anything that still sends the command.
			NSSToggleDip(cmd_id - ID_NSS_DIP0);
			CheckMenuStates();
			break;

		case ID_FILE_BIOSMANAGER:
			{
				// Restore the GUI surface ourselves: reached by hotkey there is
				// no menu loop to have switched away from the render target.
				RestoreGUIDisplay();
				const INT_PTR picked = DialogBoxParam(g_hInst, MAKEINTRESOURCE(IDD_BIOSMANAGER),
													  GUI.hWnd, DlgBiosManagerProc, (LPARAM) NULL);
				RestoreSNESDisplay();
				if (picked <= 0)
					break;

				WinSaveConfigFile();

				// The running cart keeps the BIOS it was loaded against until a
				// hard reset or the next load: the paths are only read by a
				// load, and forcing one here would restart a game already
				// playing. What does change now is which Game Boy Model entries
				// are selectable, so refresh the menu rather than the emulator.
				CheckMenuStates();
				DrawMenuBar(GUI.hWnd);
			}
			break;
		case ID_EMULATION_GB_REV_CGB_E:
		case ID_EMULATION_GB_REV_CGB_C:
		case ID_EMULATION_GB_REV_CGB_D:
		case ID_EMULATION_GB_REV_DMG_AUTO:
		case ID_EMULATION_GB_REV_DMG_08:
			{
				// The chip revision holds from power-on, so a change reloads the game.
				// GBCgbRevision: 0 = E, 1 = C, 2 = D; GBDmgRevision: 0 = auto, 1 = DMG-CPU-08.
				const WORD id = LOWORD(wParam);
				const bool cgb = id == ID_EMULATION_GB_REV_CGB_E || id == ID_EMULATION_GB_REV_CGB_C ||
				                 id == ID_EMULATION_GB_REV_CGB_D;
				uint8 &rev = cgb ? Settings.GBCgbRevision : Settings.GBDmgRevision;
				const uint8 want = id == ID_EMULATION_GB_REV_CGB_C ? 1 : id == ID_EMULATION_GB_REV_CGB_D ? 2 :
				                   id == ID_EMULATION_GB_REV_DMG_08 ? 1 : 0;
				if (rev == want)
					break;
				rev = want;
				WinSaveConfigFile();
				if (Settings.GBRomPath[0] && ReloadLoadedGame())
					ReInitSound();
			}
			break;
		case ID_EMULATION_BIOS_POLICY0 + 0:
		case ID_EMULATION_BIOS_POLICY0 + 1:
		case ID_EMULATION_BIOS_POLICY0 + 2:
		case ID_EMULATION_BIOS_POLICY0 + 4:
		case ID_EMULATION_BIOS_POLICY0 + 7:
		case ID_EMULATION_BIOS_POLICY0 + 9:
			{
				// Which console GB content runs on. The BIOS for it is used when
				// one is assigned and skipped when not, so there is nothing else
				// to pick here.
				const uint8 policy = S9xNormalizeGBBootPolicy(
					(int) (LOWORD(wParam) - ID_EMULATION_BIOS_POLICY0));
				if (policy == Settings.GBBootPolicy)
				{
					// Nothing to reload, but still write it: a file holding one of
					// the retired Automatic values loads as this one, so the menu
					// shows it chosen while the file still says 5 or 6.
					WinSaveConfigFile();
					break;
				}
				// No link cable under Super Game Boy Color yet: a live
				// session ends before the game reboots onto it.
				if (policy == S9X_GBBOOT_SGBC &&
				    (S9xSGBLinkIsEnabled () || S9xSGBSplitActive ()))
					WinGBLinkUnlink ();
				Settings.GBBootPolicy = policy;
				WinSaveConfigFile();
				if (Settings.GBRomPath[0] && ReloadLoadedGame())
					ReInitSound();
			}
			break;
		case ID_TESTS_ACIDTESTS:
			{
				// Modeless: the suite runs on its own cores (BIOS mode and
				// mute pinned per core), so the session keeps playing.
				if (!WinAcidTestsDialog()) RestoreGUIDisplay();
				WinShowAcidTestsDialog();
			}
			break;
		case ID_TESTS_GAMBATTE:
			{
				// Same window, Gambatte's pack, its own cores and results.
				if (!WinGambatteTestsDialog()) RestoreGUIDisplay();
				WinShowGambatteTestsDialog();
			}
			break;
		case ID_SOUND_VOICEKUN_ATTACH:
			{
				if (Settings.StopEmulation || S9xVoiceKunAttached())
					break;
				RestoreGUIDisplay();
				OPENFILENAME	ofn;
				TCHAR			szFileName[MAX_PATH];
				szFileName[0] = TEXT('\0');
				memset((LPVOID)&ofn, 0, sizeof(OPENFILENAME));
				ofn.lStructSize = sizeof(OPENFILENAME);
				ofn.hwndOwner = GUI.hWnd;
				ofn.lpstrFilter = TEXT("Audio CD Images (*.cue;*.zip)\0*.cue;*.zip\0All Files (*.*)\0*.*\0\0");
				ofn.lpstrFile = szFileName;
				ofn.lpstrDefExt = TEXT("cue");
				ofn.nMaxFile = MAX_PATH;
				ofn.lpstrTitle = TEXT("Attach Audio CD (.cue or .zip)");
				ofn.Flags = OFN_HIDEREADONLY | OFN_FILEMUSTEXIST;
				if (GetOpenFileName(&ofn))
				{
					if (S9xVoiceKunAttach(_tToChar(szFileName)))
					{
						char	msg[256];
						snprintf(msg, sizeof(msg), "Voicer-kun: %s verified, %d tracks (%s)",
							S9xVoiceKunDiscLabel(), S9xVoiceKunTrackCount(),
							S9xVoiceKunGameTitle());
						S9xSetInfoString(msg);
					}
					else
					{
						TCHAR	err[512];
						_sntprintf_s(err, _countof(err), _TRUNCATE, _L(TEXT("This audio CD was not accepted:\n%hs")),
							S9xVoiceKunLastError());
						MessageBox(GUI.hWnd, err, _L(TEXT("Voicer-kun")), MB_OK | MB_ICONERROR);
					}
				}
				RestoreSNESDisplay();
			}
			break;
		case ID_SOUND_VOICEKUN_DETACH:
			if (S9xVoiceKunAttached())
			{
				S9xVoiceKunDetach();
				S9xSetInfoString("Voicer-kun: audio CD ejected");
			}
			break;
		case ID_FILE_LOGO_1:
		case ID_FILE_LOGO_2:
		case ID_FILE_LOGO_3:
		case ID_FILE_LOGO_4:
			{
				const int picked = (LOWORD(wParam) - ID_FILE_LOGO_1) + 1;
				if (picked != GUI.IconIndex)
				{
					GUI.IconIndex = picked;
					ApplyLogoIcon(GUI.hWnd, GUI.hInstance, GUI.IconIndex);
					UpdateLogoMenuBitmaps();
					WinSaveConfigFile();

					// registered file icons follow the logo while the override is on
					if (GUI.AddToRegistry && GUI.AssocUseExeIcon)
					{
						RegisterProgid();
						TCHAR exePath[PATH_MAX];
						GetModuleFileName(NULL, exePath, PATH_MAX);
						S9xNotifyShellIconChanged(exePath);
					}

					if (GUI.ExeIconRewriteOK && SetExeFileIcon(GUI.IconIndex))
						RestartSnes9x();
				}
			}
			break;
		// Emulation > Real Time Clock: an MBC3/HuC3/TAMA5 clock after the RAM in the .sav or in a
		// .rtc beside it; it moves there with the next battery save.
		case ID_EMULATION_GB_RTC_SAV:
		case ID_EMULATION_GB_RTC_FILE:
			Settings.GBRTCSeparate = (cmd_id == ID_EMULATION_GB_RTC_FILE);
			S9xSetInfoString (Settings.GBRTCSeparate ? "RTC: saved separately (.rtc)"
			                                         : "RTC: saved in the battery save (.sav)");
			break;
		case ID_EMULATION_GB_RTC_SETTINGS:
			RestoreGUIDisplay ();
			WinGBRtcSettings ();
			RestoreSNESDisplay ();
			break;
		case ID_OPTIONS_SETTINGS:
			RestoreGUIDisplay ();
			DialogBox(g_hInst, MAKEINTRESOURCE(IDD_EMU_SETTINGS), hWnd, DlgEmulatorProc);
			RestoreSNESDisplay ();
			break;
        case ID_EMULATION_HACKS:
            RestoreGUIDisplay();
			i = DialogBox(g_hInst, MAKEINTRESOURCE(IDD_DIALOG_HACKS), hWnd, DlgEmulatorHacksProc);
            if (i == 1)
			{
                S9xReset();
#ifdef RETROACHIEVEMENTS_SUPPORT
				RA_OnReset();
#endif
			}
            else
                RestoreSNESDisplay();
            break;
		case ID_HELP_ABOUT:
			RestoreGUIDisplay ();
			DialogBox(g_hInst, MAKEINTRESOURCE(IDD_ABOUT), hWnd, DlgAboutProc);
			RestoreSNESDisplay ();
			break;
#ifdef RETROACHIEVEMENTS_SUPPORT
		case ID_RA_ENABLED:
			GUI.RAEnabled = !GUI.RAEnabled;
			WinSaveConfigFile();
			RA_SetEnabled(GUI.RAEnabled);
			if (GUI.RAEnabled)
			{
				RA_Win32_RegisterCallbacks();
				RA_Init();
				RA_AttemptLogin(GUI.RAUsername, GUI.RAApiToken);
				if (!Settings.StopEmulation)
					RA_OnLoadROM();
			}
			else
			{
				RA_Shutdown();
			}
			break;
		case ID_RA_LOGIN:
			RA_Win32_RegisterCallbacks();
			RA_Init();
			if (RA_IsLoggedIn())
			{
				if (MessageBox(hWnd, _L(TEXT("Are you sure you want to logout?")), _L(TEXT("RetroAchievements")), MB_YESNO | MB_ICONQUESTION) == IDYES)
					RA_Logout();
			}
			else
				RA_ShowLoginDialog();
			break;
		case ID_RA_HARDCORE_MODE:
			GUI.RAHardcoreMode = !GUI.RAHardcoreMode;
			if (GUI.RAHardcoreMode && Settings.ApplyCheats)
			{
				Settings.ApplyCheats = false;
				S9xCheatsDisable();
			}
			// Enabling hardcore with a loaded game raises RC_CLIENT_EVENT_RESET,
			// which posts ID_EMULATION_HARD_RESET (movie stop + reset + RA_OnReset).
			RA_SetHardcoreEnabled(GUI.RAHardcoreMode);
			S9xRestoreWindowTitle();
			break;
		case ID_RA_TOGGLE_IMAGES:
			GUI.RAShowChallengeImages = !GUI.RAShowChallengeImages;
			RA_SetShowChallengeImages(GUI.RAShowChallengeImages);
			WinSaveConfigFile();
			break;
		case ID_RA_UA_SUPERSNES9X:
			strcpy(GUI.RAEmulatorName, "SuperSnes9x");
			WinSaveConfigFile();
			break;
		case ID_RA_ACHIEVEMENTS_LIST:
			RA_Win32_RegisterCallbacks();
			RA_Init();
			RA_ShowAchievementList();
			break;
		case ID_RA_VIEW_PROFILE:
		{
			rc_client_t *raClient = RA_GetClient();
			const rc_client_user_t *raUser = raClient ? rc_client_get_user_info(raClient) : NULL;
			if (raUser && raUser->username && raUser->username[0])
			{
				char raUrl[512];
				snprintf(raUrl, sizeof(raUrl), "https://retroachievements.org/user/%s", raUser->username);
				ShellExecuteA(hWnd, "open", raUrl, NULL, NULL, SW_SHOWNORMAL);
			}
			break;
		}
#endif
		case ID_FRAME_ADVANCE:
#ifdef RETROACHIEVEMENTS_SUPPORT
			if (RA_IsHardcoreModeActive())
			{
				S9xSetInfoString("Frame advance is not allowed in Hardcore mode");
			}
			else
#endif
			{
				Settings.Paused = true;
				Settings.FrameAdvance = true;
			}
			break;
#ifdef DEBUGGER
		case ID_DEBUG_TRACE:
			S9xDebugProcessCommand("T");
			break;

		case ID_DEBUG_FRAME_ADVANCE:
			CPU.Flags |= FRAME_ADVANCE_FLAG;
			ICPU.FrameAdvanceCount = 1;
			Settings.Paused = FALSE;
			break;
		case ID_DEBUG_APU_TRACE:
			// TODO: reactivate once APU debugger works again
			//spc_core->debug_toggle_trace();
			break;
#endif
		case IDM_ROM_INFO:
			RestoreGUIDisplay ();
			DialogBox(g_hInst, MAKEINTRESOURCE(IDD_ROM_INFO), hWnd, DlgInfoProc);
			RestoreSNESDisplay ();
			break;
		default:
			if ((wParam & 0xffff) >= 0xFF00)
			{
				int i = (wParam & 0xffff) - 0xFF00;
				int j = 0;
				{
					if (wParam == 0xFF00 + MAX_RECENT_GAMES_LIST_SIZE)
					{
						WinDeleteRecentGamesList();
						S9xSetRecentGames();
						break;
					}

					while (j < MAX_RECENT_GAMES_LIST_SIZE && j != i)
						j++;
					if (i == j)
					{

						if (!LoadROM(GUI.RecentGames [i])) {
							sprintf (String, ERR_ROM_NOT_FOUND, (char *)_tToChar(GUI.RecentGames [i]));
							S9xMessage (S9X_ERROR, S9X_ROM_NOT_FOUND, String);
							S9xRemoveFromRecentGames(i);
						}
					}
				}
			}
			break;
        }
        break;
	}
	case WM_EXITMENULOOP:
		HookDipMenu(false);
		if (s_menu_filter_hook)
		{
			UnhookWindowsHookEx (s_menu_filter_hook);
			s_menu_filter_hook = NULL;
		}
		UpdateWindow(GUI.hWnd);
		DrawMenuBar(GUI.hWnd);
		S9xClearPause (PAUSE_MENU);
		break;

	case WM_ENTERMENULOOP:
		if (!s_menu_filter_hook)
			s_menu_filter_hook = SetWindowsHookEx (WH_MSGFILTER, MenuKeepOpenFilter,
			                                       NULL, GetCurrentThreadId ());
		s_barcodes_hmenu = MenuPopupWith (GUI.hMenu, ID_INPUT_BARCODE_CONNECT);
		s_sppu_hmenu  = MenuPopupWith (GUI.hMenu, ID_DEBUG_SHOW_BG1);
		s_gbppu_hmenu = MenuPopupWith (GUI.hMenu, ID_DEBUG_GB_SHOW_BG);
		s_3d_hmenu    = MenuPopupWith (GUI.hMenu, ID_VIDEO_3DVIEW);
		s_3dshape_hmenu  = MenuPopupWith (GUI.hMenu, ID_VIDEO_3D_SHAPE_FIRST);
		s_3dstereo_hmenu = MenuPopupWith (GUI.hMenu, ID_VIDEO_3D_STEREO_FIRST);
		s_3dmotion_hmenu = MenuPopupWith (GUI.hMenu, ID_VIDEO_3D_LEANMOUSE);
		S9xSetPause (PAUSE_MENU);
		CheckMenuStates ();
		// After CheckMenuStates, which shows the popup or takes it away.
		s_gb_link_hmenu = MenuPopupWith (GUI.hMenu, ID_EMULATION_GB_LINK_RESET_ON_LINK);
		HookDipMenu(Settings.NSS);

		SwitchToGDI();
		DrawMenuBar(GUI.hWnd);
		break;

	case WM_GBSEAT_LEFT:
		WinGBSeatClosed ((int)wParam, (LONG)lParam);
		return 0;

	case WM_GBSEAT_NEWS:
		WinGBTableShowNews ();
		return 0;

	case WM_GBLINK_PAUSE:
		if (wParam)
		{
			// Watch the pauser: if it dies, its unpause can never arrive.
			GBLinkPauserPid = (DWORD)lParam;
			S9xSetPause (PAUSE_LINK_PEER);
			SetTimer (hWnd, TIMER_GBLINK_PAUSE, 250, NULL);
		}
		else
		{
			KillTimer (hWnd, TIMER_GBLINK_PAUSE);
			GBLinkPauserPid = 0;
			S9xClearPause (PAUSE_LINK_PEER);
		}
		// The hub host passes a seat's pause on to the other seats; they
		// only know the host, so nothing bounces back.
		if (!Settings.GBLinkPeerInstance)
			GBLinkPostToPartner (WM_GBLINK_PAUSE, wParam, lParam, (DWORD)lParam);
		return 0;

	case WM_GBLINK_FREEZE:
		// A linked instance saved or loaded; match it on our own file.
		// The flag stops this bouncing straight back at the sender.
		GBLinkStateRelaying = true;
		FreezeUnfreezeSlot ((int)LOWORD (wParam), HIWORD (wParam) ? TRUE : FALSE);
		GBLinkStateRelaying = false;
		// The hub host passes it on to the seats that have not heard.
		if (!Settings.GBLinkPeerInstance)
			GBLinkPostToPartner (WM_GBLINK_FREEZE, wParam, lParam, (DWORD)lParam);
		return 0;

	case WM_CLOSE:
		if (!WinLuaConfirmClose())
		{
			S9xClearPause(PAUSE_EXIT);
			return 0;
		}
		ToolWindows_Shutdown();
		WinLuaShutdown();
		SaveMainWinPos();
		// Quitting mid-session must not save the session's shape as the
		// user's: a split grid or a ring's 1x would greet the next game.
		if (GBLinkPreRingW > 0 && !GUI.FullScreen && !GUI.window_maximized)
		{
			GUI.window_size.right  = GUI.window_size.left + GBLinkPreRingW;
			GUI.window_size.bottom = GUI.window_size.top  + GBLinkPreRingH;
		}
		break;

	case WM_DESTROY:
#ifdef KAILLERA_SUPPORT
		KailleraClientDisconnect();
#endif
		Memory.SaveSRAM(S9xGetFilename(".srm", SRAM_DIR).c_str());
		GUI.hWnd = NULL;
		PostQuitMessage (0);
		return (0);
	case WM_PAINT:
        {
			// refresh screen
			WinRefreshDisplay();
            break;
        }
	case WM_SYSCOMMAND:
        {
            // Prevent screen saver from starting if not paused
			//kode54 says add the ! to fix the screensaver pevention.
            if (!(Settings.ForcedPause || Settings.StopEmulation ||
				(Settings.Paused && !Settings.FrameAdvance)) &&
                (wParam == SC_SCREENSAVE || wParam == SC_MONITORPOWER))
                return (0);
            break;
        }
	case WM_ACTIVATE:
		if (LOWORD(wParam) == WA_INACTIVE)
		{
			// Never while linked: an unfocused pause reads as a dead cable,
			// and a parked viewer never reaches the force that unparks it.
			if(GUI.InactivePause && !S9xSGBLinkIsEnabled () &&
			   !S9xSGBViewerClientActive () && !S9xSGBViewerHostActive ())
			{
				S9xSetPause (PAUSE_INACTIVE_WINDOW);
			}
		}
		else
		{
			Settings.TurboMode = false;
///			if(GUI.InactivePause)
			{
				S9xClearPause (PAUSE_INACTIVE_WINDOW);
			}
			IPPU.ColorsChanged = TRUE;
		}
		break;
	case WM_QUERYNEWPALETTE:
		//            if (!GUI.FullScreen && GUI.ScreenDepth == 8)
		//                RealizePalette (GUI.WindowDC);
		break;
	case WM_SIZE:
		if (wParam == SIZE_MINIMIZED && GUI.InactivePause && !S9xSGBLinkIsEnabled () &&
		    !S9xSGBViewerClientActive () && !S9xSGBViewerHostActive ())
		{
			S9xSetPause(PAUSE_INACTIVE_WINDOW);
		}
		WinChangeWindowSize(LOWORD(lParam),HIWORD(lParam));
		break;
	case WM_MOVE:
		//if (!VOODOO_MODE && !GUI.FullScreen && !Settings.ForcedPause)
		//{
		//	GetWindowRect (GUI.hWnd, &GUI.window_size);
		//}

		break;
	case WM_ENTERSIZEMOVE:
		S9xSetPause(PAUSE_MENU);
		break;
	case WM_EXITSIZEMOVE:
		S9xClearPause(PAUSE_MENU);
		break;
	case WM_DISPLAYCHANGE:
		if (!GUI.FullScreen && !(Settings.ForcedPause & PAUSE_TOGGLE_FULL_SCREEN))
		{
			WinDisplayReset();
		}
		break;
	case WM_MOUSEMOVE:
		if(Settings.StopEmulation)
		{
			SetCursor (GUI.Arrow);
			break;
		}
		// Lo-word of lparam is xpos, hi-word is ypos
//		if (!GUI.IgnoreNextMouseMove)
		{
			//POINT p;
			//p.x = GET_X_LPARAM(lParam);
			//p.y = GET_Y_LPARAM(lParam);
			//ClientToScreen (GUI.hWnd, &p);
			if ((!Settings.ForcedPause && !Settings.StopEmulation &&
				!(Settings.Paused && !Settings.FrameAdvance)) &&
				(GUI.ControllerOption==SNES_MOUSE || GUI.ControllerOption==SNES_MOUSE_SWAPPED)
			   )
			{
				CenterCursor();
			}
			else if (GUI.ControllerOption==SNES_SUPERSCOPE || GUI.ControllerOption==SNES_JUSTIFIER || GUI.ControllerOption==SNES_JUSTIFIER_2 || GUI.ControllerOption==SNES_MACSRIFLE)
			{
				RECT size;
				GetClientRect (GUI.hWnd, &size);
				if(!(GUI.Scale)&&!(GUI.Stretch))
				{
					int x,y, startx, starty;
					x=GET_X_LPARAM(lParam);
					y=GET_Y_LPARAM(lParam);

//					int theight;
//					(IPPU.RenderedScreenHeight> 256)? theight= SNES_HEIGHT_EXTENDED<<1: theight = SNES_HEIGHT_EXTENDED;
					int theight = Settings.ShowOverscan ? SNES_HEIGHT_EXTENDED : SNES_HEIGHT;
					if(IPPU.RenderedScreenHeight > SNES_HEIGHT_EXTENDED) theight <<= 1;

					startx= size.right-IPPU.RenderedScreenWidth;
					startx/=2;
					starty= size.bottom-theight;
					starty/=2;

					if(x<startx)
						GUI.MouseX=0;
					else if(x>(startx+IPPU.RenderedScreenWidth))
						GUI.MouseX=IPPU.RenderedScreenWidth;
					else GUI.MouseX=x-startx;

					if(y<starty)
						GUI.MouseY=0;
					else if(y>(starty+theight))
						GUI.MouseY=theight;
					else GUI.MouseY=y-starty;
				}
				else if(!(GUI.Stretch))
				{
					int x,y, startx, starty, sizex, sizey;
					x=GET_X_LPARAM(lParam);
					y=GET_Y_LPARAM(lParam);

					if (IPPU.RenderedScreenWidth>256)
						sizex=IPPU.RenderedScreenWidth;
					else sizex=IPPU.RenderedScreenWidth*2;

					int theight = Settings.ShowOverscan ? SNES_HEIGHT_EXTENDED : SNES_HEIGHT;
					sizey = (IPPU.RenderedScreenHeight > SNES_HEIGHT_EXTENDED) ? theight : (theight << 1);

					startx= size.right-sizex;
					startx/=2;
					starty= size.bottom-sizey;
					starty/=2;
					if(x<startx)
						GUI.MouseX=0;
					else if(x>(startx+sizex))
						GUI.MouseX=sizex;
					else GUI.MouseX=x-startx;

					if(y<starty)
						GUI.MouseY=0;
					else if(y>(starty+sizey))
						GUI.MouseY=sizey;
					else GUI.MouseY=y-starty;

					GUI.MouseX=(GUI.MouseX*IPPU.RenderedScreenWidth)/sizex;
					GUI.MouseY=(GUI.MouseY*IPPU.RenderedScreenHeight)/sizey;
				}
				else
				{
					int sizex = IPPU.RenderedScreenWidth;
					int sizey = Settings.ShowOverscan ? SNES_HEIGHT_EXTENDED : SNES_HEIGHT;
					sizey = (IPPU.RenderedScreenHeight > SNES_HEIGHT_EXTENDED) ? (sizey << 1) : sizey;
					int width = size.right, height = size.bottom, xdiff = 0, ydiff = 0;
					if(GUI.AspectRatio)
					{
						if(width > sizex*height/sizey)
						{
							xdiff = width - sizex*height/sizey;
							width -= xdiff;
							xdiff >>= 1;
						}
						else if(height > sizey*width/sizex)
						{
							ydiff = height - sizey*width/sizex;
							height -= ydiff;
							ydiff >>= 1;
						}
					}
					GUI.MouseX=(GET_X_LPARAM(lParam)-xdiff)*sizex/width;
					GUI.MouseY=(GET_Y_LPARAM(lParam)-ydiff)*sizey/height;
				}
			}
			else
			{
//				GUI.MouseX = p.x;
//				GUI.MouseY = p.y;
			}
		}
//		else
//			GUI.IgnoreNextMouseMove = false;

		if(!GUI.IgnoreNextMouseMove)
			S9xMouseOn ();
		else
			GUI.IgnoreNextMouseMove = false;
		return 0;
	case WM_LBUTTONDOWN:
		S9xMouseOn ();
		GUI.MouseButtons |= 1;
		break;
	case WM_LBUTTONUP:
		S9xMouseOn ();
		GUI.MouseButtons &= ~1;
		break;
	case WM_RBUTTONDOWN:
		S9xMouseOn ();
		GUI.MouseButtons |= 2;
		break;
	case WM_RBUTTONUP:
		S9xMouseOn ();
		GUI.MouseButtons &= ~2;
		if(GUI.ControllerOption==SNES_JUSTIFIER || GUI.ControllerOption==SNES_JUSTIFIER_2)
		{
			RECT size;
			GetClientRect (GUI.hWnd, &size);
			GUI.MouseButtons&=~1;
			GUI.MouseX=(IPPU.RenderedScreenWidth*(lParam & 0xffff))/(size.right-size.left);
			GUI.MouseY=(((lParam >> 16) & 0xffff)*IPPU.RenderedScreenHeight)/(size.bottom-size.top);
		}
		break;
	case WM_MBUTTONDOWN:
		S9xMouseOn ();
		GUI.MouseButtons |= 4;
		break;
	case WM_MBUTTONUP:
		S9xMouseOn ();
		GUI.MouseButtons &= ~4;
		break;
#ifdef NETPLAY_SUPPORT
	case WM_USER + 3:
		NetPlay.Answer = S9xLoadROMImage (_tFromChar((const char *) lParam));
		SetEvent (NetPlay.ReplyEvent);
		break;
	case WM_USER + 2:
		S9xMessage (0, 0, NetPlay.WarningMsg);
		break;
	case WM_USER + 1:
		RestoreGUIDisplay ();
		S9xRestoreWindowTitle ();
		MessageBox (GUI.hWnd, _tFromChar(NetPlay.ErrorMsg),
			SNES9X_NP_ERROR, MB_OK | MB_ICONSTOP);
		RestoreSNESDisplay ();
		break;
	case WM_USER:
		if (NetPlay.ActionMsg [0] == 0)
			S9xRestoreWindowTitle ();
		else
		{
			TCHAR buf [NP_MAX_ACTION_LEN + 10];

			_stprintf (buf, TEXT("%s %3d%%"), (TCHAR *)_tFromChar(NetPlay.ActionMsg), (int) lParam);
			SetWindowText (GUI.hWnd, buf);
		}
#if 0
		if ((int) lParam >= 0)
		{
			RestoreGUIDisplay ();
			DialogBox(g_hInst, MAKEINTRESOURCE(IDD_NETPLAYPROGRESS), hWnd, DlgNPProgress);
		}
		else
		{
			DialogBox(g_hInst, MAKEINTRESOURCE(IDD_NETPLAYPROGRESS), hWnd, DlgNPProgress);
			RestoreSNESDisplay ();
		}
#endif
		break;
#endif

#ifdef RETROACHIEVEMENTS_SUPPORT
	case WM_RA_LOGIN_RESULT:
		{
			// Posted from the HTTP worker; lParam owns a malloc'd message.
			char *raMsg = (char *)lParam;
			const bool raSuccess = (wParam & 1) != 0;
			const bool raUserInitiated = (wParam & 2) != 0;
			if (!raSuccess)
				MessageBoxA(hWnd, (raMsg && raMsg[0]) ? raMsg : "Login failed.",
				            "RetroAchievements - Login Failed", MB_OK | MB_ICONERROR);
			else if (raUserInitiated)
				MessageBoxA(hWnd, (raMsg && raMsg[0]) ? raMsg : "Login successful.",
				            "RetroAchievements", MB_OK | MB_ICONINFORMATION);
			free(raMsg);
		}
		break;
#endif

#ifdef KAILLERA_SUPPORT
	case WM_KAILLERA_GAME_START:
		{
			// Called via PostMessage from Kaillera's game callback thread
			// lParam = pointer to game name string (in Kaillera.GameName)
			const char *gameName = (const char *)lParam;
			if (gameName && gameName[0])
			{
				// Try to find and load the ROM matching this game name
				// If a ROM is already loaded with the matching name, just reset
				if (!Settings.StopEmulation && strcmp(Memory.ROMName, gameName) == 0)
				{
					S9xReset();
#ifdef RETROACHIEVEMENTS_SUPPORT
					RA_OnReset();
#endif
				}
				else
				{
					// Search for ROM file in ROM directory
					TCHAR romPath[MAX_PATH];
					_stprintf(romPath, TEXT("%s\\%s"), GUI.RomDir, (wchar_t *)_tFromChar(gameName));

					// Try common extensions
					const TCHAR *extensions[] = {
						TEXT(".smc"), TEXT(".sfc"), TEXT(".fig"), TEXT(".swc"),
						TEXT(".zip"), TEXT(".7z"), TEXT(".gz"),
						TEXT(".SMC"), TEXT(".SFC"), TEXT(".FIG"), TEXT(".SWC"),
						TEXT(".ZIP"), TEXT(".7Z"), TEXT(".GZ"),
						NULL
					};

					bool loaded = false;
					// First try exact name
					if (GetFileAttributes(romPath) != INVALID_FILE_ATTRIBUTES)
					{
						// LoadROM is static, so we post the load via menu command approach
						// For now, use Memory.LoadROM directly
						SetCurrentDirectory(S9xGetDirectoryT(ROM_DIR));
						if (Memory.LoadROM(_tToChar(romPath)))
						{
							Settings.StopEmulation = FALSE;
							ReInitSound();
							ResetFrameTimer();
							loaded = true;
						}
					}

					if (!loaded)
					{
						for (int i = 0; extensions[i] != NULL; i++)
						{
							TCHAR tryPath[MAX_PATH];
							_stprintf(tryPath, TEXT("%s%s"), romPath, extensions[i]);
							if (GetFileAttributes(tryPath) != INVALID_FILE_ATTRIBUTES)
							{
								SetCurrentDirectory(S9xGetDirectoryT(ROM_DIR));
								if (Memory.LoadROM(_tToChar(tryPath)))
								{
									Settings.StopEmulation = FALSE;
									ReInitSound();
									ResetFrameTimer();
									loaded = true;
									break;
								}
							}
						}
					}

					if (!loaded)
					{
						char msg[512];
						sprintf(msg, "Kaillera: Could not find ROM for game '%s' in ROM directory", gameName);
						S9xMessage(S9X_ERROR, S9X_ROM_INFO, msg);
						KailleraClientEndGame();
					}
				}
			}
		}
		break;

	case WM_KAILLERA_GAME_END:
		if (KailleraClientGetState() == KCLIENT_PLAYING ||
		    KailleraClientGetState() == KCLIENT_GAME_STARTING)
		{
			KailleraClientEndGame(); // sends DropGame, stays in room
		}
		// Stop emulation so the screen goes blank
		Settings.StopEmulation = TRUE;
		// Reopen the dialog (shows room or lobby depending on state)
		RestoreGUIDisplay();
		DialogBox(g_hInst, MAKEINTRESOURCE(IDD_KAILLERA_CLIENT), hWnd, DlgKailleraClient);
		RestoreSNESDisplay();
		break;
#endif
	}
    return DefWindowProc (hWnd, uMsg, wParam, lParam);
}

static int ClampLogoIndex(int n)
{
	return (n < 1 || n > 4) ? 1 : n;
}

static UINT LogoIndexToResource(int n)
{
	switch (ClampLogoIndex(n))
	{
		default:
		case 1: return IDI_ICON1;
		case 2: return IDI_ICON2;
		case 3: return IDI_ICON3;
		case 4: return IDI_ICON4;
	}
}

static HICON LoadLogoIcon(HINSTANCE hInst, int n)
{
	return LoadIcon(hInst, MAKEINTRESOURCE(LogoIndexToResource(n)));
}

static HBITMAP IconResourceToMenuBitmap(HINSTANCE hInst, UINT rsrcId, bool checked)
{
	const int isz    = GetSystemMetrics(SM_CXSMICON);
	const int cy     = GetSystemMetrics(SM_CYSMICON);
	const int gap    = isz / 4;
	const int checkW = isz;
	const int cx     = checkW + gap + isz;

	HICON hIcon = (HICON)LoadImage(hInst, MAKEINTRESOURCE(rsrcId), IMAGE_ICON, isz, cy, LR_DEFAULTCOLOR);

	HDC hdcScreen = GetDC(NULL);
	HDC hdcMem = CreateCompatibleDC(hdcScreen);

	BITMAPINFO bi = {};
	bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
	bi.bmiHeader.biWidth       = cx;
	bi.bmiHeader.biHeight      = -cy;
	bi.bmiHeader.biPlanes      = 1;
	bi.bmiHeader.biBitCount    = 32;
	bi.bmiHeader.biCompression = BI_RGB;

	BYTE *pbits = NULL;
	HBITMAP hbm = CreateDIBSection(hdcScreen, &bi, DIB_RGB_COLORS, (void **)&pbits, NULL, 0);
	if (hbm && pbits)
	{
		memset(pbits, 0, (size_t)cx * cy * 4);
		HGDIOBJ hOld = SelectObject(hdcMem, hbm);
		if (hIcon)
			DrawIconEx(hdcMem, checkW + gap, 0, hIcon, isz, cy, 0, NULL, DI_NORMAL);
		SelectObject(hdcMem, hOld);
		GdiFlush();

		if (checked)
		{
			HDC hdcTmp = CreateCompatibleDC(hdcScreen);
			HBITMAP tmpbm = CreateCompatibleBitmap(hdcScreen, checkW, cy);
			HGDIOBJ tOld = SelectObject(hdcTmp, tmpbm);
			RECT rc = { 0, 0, checkW, cy };
			FillRect(hdcTmp, &rc, (HBRUSH)GetStockObject(WHITE_BRUSH));
			DrawFrameControl(hdcTmp, &rc, DFC_MENU, DFCS_MENUCHECK);
			for (int y = 0; y < cy; y++)
				for (int x = 0; x < checkW; x++)
				{
					COLORREF c = GetPixel(hdcTmp, x, y);
					if (c != CLR_INVALID && c != RGB(255, 255, 255))
					{
						BYTE *px = pbits + ((size_t)y * cx + x) * 4;
						px[0] = 0;
						px[1] = 0;
						px[2] = 0;
						px[3] = 255;
					}
				}
			SelectObject(hdcTmp, tOld);
			DeleteObject(tmpbm);
			DeleteDC(hdcTmp);
		}
	}

	DeleteDC(hdcMem);
	ReleaseDC(NULL, hdcScreen);
	if (hIcon)
		DestroyIcon(hIcon);
	return hbm;
}

static HBITMAP g_logoMenuBmp[4] = { 0 };

static void UpdateLogoMenuBitmaps()
{
	if (!GUI.hMenu)
		return;
	const int  logoIds[4]  = { ID_FILE_LOGO_1, ID_FILE_LOGO_2, ID_FILE_LOGO_3, ID_FILE_LOGO_4 };
	const UINT logoRsrc[4] = { IDI_ICON1, IDI_ICON2, IDI_ICON3, IDI_ICON4 };
	const int  active = ClampLogoIndex(GUI.IconIndex) - 1;
	for (int i = 0; i < 4; i++)
	{
		HBITMAP hbm = IconResourceToMenuBitmap(GUI.hInstance, logoRsrc[i], i == active);
		if (!hbm)
			continue;
		MENUITEMINFO bmii = {};
		bmii.cbSize   = sizeof(bmii);
		bmii.fMask    = MIIM_BITMAP;
		bmii.hbmpItem = hbm;
		SetMenuItemInfo(GUI.hMenu, logoIds[i], FALSE, &bmii);
		if (g_logoMenuBmp[i])
			DeleteObject(g_logoMenuBmp[i]);
		g_logoMenuBmp[i] = hbm;
	}
}

static void ApplyLogoIcon(HWND hWnd, HINSTANCE hInst, int n)
{
	const UINT rsrcId = LogoIndexToResource(n);
	HICON hBig   = (HICON)LoadImage(hInst, MAKEINTRESOURCE(rsrcId), IMAGE_ICON,
	                                GetSystemMetrics(SM_CXICON),   GetSystemMetrics(SM_CYICON),   LR_SHARED);
	HICON hSmall = (HICON)LoadImage(hInst, MAKEINTRESOURCE(rsrcId), IMAGE_ICON,
	                                GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED);
	if (hBig)
	{
		SetClassLongPtr(hWnd, GCLP_HICON, (LONG_PTR)hBig);
		SendMessage(hWnd, WM_SETICON, ICON_BIG, (LPARAM)hBig);
	}
	if (hSmall)
	{
		SetClassLongPtr(hWnd, GCLP_HICONSM, (LONG_PTR)hSmall);
		SendMessage(hWnd, WM_SETICON, ICON_SMALL, (LPARAM)hSmall);
	}
	ToolWindows_UpdateIcons();
}

static TCHAR g_szExeIconPath[PATH_MAX] = { 0 };

#pragma pack(push, 2)
typedef struct
{
	BYTE  bWidth;
	BYTE  bHeight;
	BYTE  bColorCount;
	BYTE  bReserved;
	WORD  wPlanes;
	WORD  wBitCount;
	DWORD dwBytesInRes;
	WORD  nID;
} S9xGrpIconDirEntry;

typedef struct
{
	WORD idReserved;
	WORD idType;
	WORD idCount;
	S9xGrpIconDirEntry idEntries[1];
} S9xGrpIconDir;
#pragma pack(pop)

struct S9xIconImage
{
	std::vector<BYTE> bytes;
	BYTE  bWidth;
	BYTE  bHeight;
	BYTE  bColorCount;
	BYTE  bReserved;
	WORD  wPlanes;
	WORD  wBitCount;
};

static const WORD S9X_SHELL_ICON_GROUP_ID = 1;
static const WORD S9X_SHELL_ICON_BASE     = 0xE000;

static BOOL CALLBACK S9xEnumIconLangCb(HMODULE, LPCTSTR, LPCTSTR, WORD wLang, LONG_PTR lParam)
{
	*reinterpret_cast<WORD *>(lParam) = wLang;
	return FALSE;
}

static bool ReadEmbeddedIconGroup(HMODULE hMod, UINT groupId, WORD &outLang, std::vector<S9xIconImage> &out)
{
	outLang = MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US);
	EnumResourceLanguages(hMod, RT_GROUP_ICON, MAKEINTRESOURCE(groupId), S9xEnumIconLangCb, (LONG_PTR)&outLang);

	HRSRC hRes = FindResource(hMod, MAKEINTRESOURCE(groupId), RT_GROUP_ICON);
	if (!hRes)
		return false;
	DWORD grpSize = SizeofResource(hMod, hRes);
	HGLOBAL hGlob = LoadResource(hMod, hRes);
	if (!hGlob)
		return false;
	const S9xGrpIconDir *dir = (const S9xGrpIconDir *)LockResource(hGlob);
	if (!dir || grpSize < sizeof(WORD) * 3)
		return false;

	int count = dir->idCount;
	const DWORD maxCount = (grpSize - sizeof(WORD) * 3) / sizeof(S9xGrpIconDirEntry);
	if ((DWORD)count > maxCount)
		count = (int)maxCount;
	for (int i = 0; i < count; i++)
	{
		const S9xGrpIconDirEntry &ge = dir->idEntries[i];
		HRSRC hIco = FindResource(hMod, MAKEINTRESOURCE(ge.nID), RT_ICON);
		if (!hIco)
			continue;
		DWORD sz = SizeofResource(hMod, hIco);
		HGLOBAL hIcoGlob = LoadResource(hMod, hIco);
		const BYTE *p = hIcoGlob ? (const BYTE *)LockResource(hIcoGlob) : NULL;
		if (!p || !sz)
			continue;

		S9xIconImage img;
		img.bytes.assign(p, p + sz);
		img.bWidth      = ge.bWidth;
		img.bHeight     = ge.bHeight;
		img.bColorCount = ge.bColorCount;
		img.bReserved   = ge.bReserved;
		img.wPlanes     = ge.wPlanes;
		img.wBitCount   = ge.wBitCount;
		out.push_back(img);
	}
	return !out.empty();
}

static bool ApplyIconResources(HANDLE hUpd, const std::vector<S9xIconImage> &imgs, WORD lang,
                               DWORD &outErr, const TCHAR *&outStage)
{
	static TCHAR stageBuf[64];
	for (size_t i = 0; i < imgs.size(); i++)
	{
		if (!UpdateResource(hUpd, RT_ICON, MAKEINTRESOURCE(S9X_SHELL_ICON_BASE + (WORD)i), lang,
		                    (LPVOID)imgs[i].bytes.data(), (DWORD)imgs[i].bytes.size()))
		{
			outErr = GetLastError();
			_stprintf_s(stageBuf, 64, TEXT("UpdateResource(icon %d/%d, %d bytes)"),
			            (int)i + 1, (int)imgs.size(), (int)imgs[i].bytes.size());
			outStage = stageBuf;
			return false;
		}
	}

	std::vector<BYTE> grp(sizeof(WORD) * 3 + sizeof(S9xGrpIconDirEntry) * imgs.size());
	S9xGrpIconDir *gd = (S9xGrpIconDir *)grp.data();
	gd->idReserved = 0;
	gd->idType     = 1;
	gd->idCount    = (WORD)imgs.size();
	for (size_t i = 0; i < imgs.size(); i++)
	{
		S9xGrpIconDirEntry &e = gd->idEntries[i];
		e.bWidth       = imgs[i].bWidth;
		e.bHeight      = imgs[i].bHeight;
		e.bColorCount  = imgs[i].bColorCount;
		e.bReserved    = imgs[i].bReserved;
		e.wPlanes      = imgs[i].wPlanes;
		e.wBitCount    = imgs[i].wBitCount;
		e.dwBytesInRes = (DWORD)imgs[i].bytes.size();
		e.nID          = (WORD)(S9X_SHELL_ICON_BASE + i);
	}

	if (!UpdateResource(hUpd, RT_GROUP_ICON, MAKEINTRESOURCE(S9X_SHELL_ICON_GROUP_ID), lang,
	                    grp.data(), (DWORD)grp.size()))
	{
		outErr = GetLastError();
		outStage = TEXT("UpdateResource(group)");
		return false;
	}
	return true;
}

static bool UpdateIconAtPath(const TCHAR *path, const std::vector<S9xIconImage> &imgs, WORD lang,
                             DWORD &outErr, const TCHAR *&outStage)
{
	HANDLE hUpd = BeginUpdateResource(path, FALSE);
	if (!hUpd)
	{
		outErr = GetLastError();
		outStage = TEXT("BeginUpdateResource");
		return false;
	}
	if (!ApplyIconResources(hUpd, imgs, lang, outErr, outStage))
	{
		EndUpdateResource(hUpd, TRUE);
		return false;
	}
	if (!EndUpdateResource(hUpd, FALSE))
	{
		outErr = GetLastError();
		outStage = TEXT("EndUpdateResource");
		return false;
	}
	return true;
}

static bool WriteShellIconToExe(const TCHAR *exePath, const std::vector<S9xIconImage> &imgs, WORD lang,
                                DWORD &outErr, const TCHAR *&outStage)
{
	outErr   = 0;
	outStage = TEXT("");

	if (UpdateIconAtPath(exePath, imgs, lang, outErr, outStage))
		return true;

	TCHAR tmp[PATH_MAX];
	TCHAR bak[PATH_MAX];
	_stprintf_s(tmp, PATH_MAX, TEXT("%s.s9xicontmp"), exePath);
	_stprintf_s(bak, PATH_MAX, TEXT("%s.%lu.s9xoldicon"), exePath, GetTickCount());

	DeleteFile(tmp);
	if (!CopyFile(exePath, tmp, FALSE))
	{
		outErr = GetLastError();
		outStage = TEXT("CopyFile");
		return false;
	}

	if (!UpdateIconAtPath(tmp, imgs, lang, outErr, outStage))
	{
		DeleteFile(tmp);
		return false;
	}

	if (!MoveFileEx(exePath, bak, MOVEFILE_REPLACE_EXISTING))
	{
		outErr = GetLastError();
		outStage = TEXT("MoveFileEx(exe->bak)");
		DeleteFile(tmp);
		return false;
	}
	if (!MoveFileEx(tmp, exePath, MOVEFILE_REPLACE_EXISTING))
	{
		outErr = GetLastError();
		if (MoveFileEx(bak, exePath, MOVEFILE_REPLACE_EXISTING))
			outStage = TEXT("MoveFileEx(tmp->exe)");
		else
			outStage = TEXT("MoveFileEx(tmp->exe) [ROLLBACK FAILED: the original program was renamed to a .s9xoldicon file in its folder; rename that file back to the .exe to recover]");
		DeleteFile(tmp);
		return false;
	}

	SetFileAttributes(bak, FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_TEMPORARY);
	if (!DeleteFile(bak))
		CreateFile(bak, DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		           NULL, OPEN_EXISTING, FILE_FLAG_DELETE_ON_CLOSE, NULL);
	return true;
}

static void S9xNotifyShellIconChanged(const TCHAR *exePath)
{
	HMODULE h = GetModuleHandle(TEXT("shell32.dll"));
	if (!h)
		return;
	typedef void (WINAPI *PFNSHCN)(LONG, UINT, LPCVOID, LPCVOID);
	PFNSHCN pSHChangeNotify = (PFNSHCN)GetProcAddress(h, "SHChangeNotify");
	if (!pSHChangeNotify)
		return;
	pSHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, NULL, NULL);
	pSHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATH | SHCNF_FLUSH, exePath, NULL);
}

static int CleanupStaleExeIconBackups()
{
	if (!g_szExeIconPath[0])
		GetModuleFileName(NULL, g_szExeIconPath, PATH_MAX);

	TCHAR dir[PATH_MAX];
	_tcscpy_s(dir, PATH_MAX, g_szExeIconPath);
	PathRemoveFileSpec(dir);

	TCHAR pattern[PATH_MAX];
	_stprintf_s(pattern, PATH_MAX, TEXT("%s\\*.s9xoldicon"), dir);

	WIN32_FIND_DATA fd;
	HANDLE hf = FindFirstFile(pattern, &fd);
	if (hf == INVALID_HANDLE_VALUE)
		return 0;
	int remaining = 0;
	do
	{
		TCHAR full[PATH_MAX];
		_stprintf_s(full, PATH_MAX, TEXT("%s\\%s"), dir, fd.cFileName);
		if (!DeleteFile(full))
			remaining++;
	} while (FindNextFile(hf, &fd));
	FindClose(hf);
	return remaining;
}

static DWORD WINAPI ExeIconCleanupThread(LPVOID)
{
	for (int i = 0; i < 12; i++)
	{
		if (CleanupStaleExeIconBackups() == 0)
			break;
		Sleep(500);
	}
	return 0;
}

static bool SetExeFileIcon(int logoIndex)
{
	if (!g_szExeIconPath[0])
		GetModuleFileName(NULL, g_szExeIconPath, PATH_MAX);

	WORD lang = MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US);
	std::vector<S9xIconImage> imgs;
	if (!ReadEmbeddedIconGroup(GUI.hInstance, LogoIndexToResource(logoIndex), lang, imgs))
	{
		MessageBox(GUI.hWnd, _L(TEXT("Couldn't read the selected icon from the application.")),
		           _L(TEXT("SuperSnes9x - Change .exe Icon")), MB_OK | MB_ICONWARNING);
		return false;
	}

	DWORD err = 0;
	const TCHAR *stage = TEXT("");
	if (!WriteShellIconToExe(g_szExeIconPath, imgs, lang, err, stage))
	{
		TCHAR msg[1200];
		if (err == ERROR_ACCESS_DENIED || err == ERROR_SHARING_VIOLATION)
			_sntprintf_s(msg, _countof(msg), _TRUNCATE,
			          _L(TEXT("Couldn't update the program icon on disk.\n\nSuperSnes9x may be in a write-protected folder (such as Program Files), or another program (e.g. antivirus) is holding the file. Move it to a writable location or run it as administrator, then try again.\n\n(stage: %s, error %lu)")),
			          stage, err);
		else
			_sntprintf_s(msg, _countof(msg), _TRUNCATE, _L(TEXT("Couldn't update the program icon on disk.\n\nstage: %s\nerror: %lu")), stage, err);
		MessageBox(GUI.hWnd, msg, _L(TEXT("SuperSnes9x - Change .exe Icon")), MB_OK | MB_ICONWARNING);
		return false;
	}

	S9xNotifyShellIconChanged(g_szExeIconPath);
	return true;
}

static void RestartSnes9x()
{
	if (!g_szExeIconPath[0])
		GetModuleFileName(NULL, g_szExeIconPath, PATH_MAX);

	TCHAR cmd[PATH_MAX + 2];
	_stprintf_s(cmd, PATH_MAX + 2, TEXT("\"%s\""), g_szExeIconPath);

	TCHAR dir[PATH_MAX];
	_tcscpy_s(dir, PATH_MAX, g_szExeIconPath);
	PathRemoveFileSpec(dir);

	STARTUPINFO si = {};
	si.cb = sizeof(si);
	PROCESS_INFORMATION pi = {};
	if (CreateProcess(g_szExeIconPath, cmd, NULL, NULL, FALSE, 0, NULL, dir, &si, &pi))
	{
		CloseHandle(pi.hThread);
		CloseHandle(pi.hProcess);
		PostMessage(GUI.hWnd, WM_CLOSE, 0, 0);
	}
}

/*****************************************************************************/
/* WinInit                                                                   */
/*****************************************************************************/
BOOL WinInit( HINSTANCE hInstance)
{
    WNDCLASSEX wndclass;
	memset(&wndclass, 0, sizeof(wndclass));
	wndclass.cbSize = sizeof(wndclass);

    wndclass.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
    wndclass.lpfnWndProc = WinProc;
    wndclass.hInstance = hInstance;
    wndclass.hIcon = LoadLogoIcon(hInstance, GUI.IconIndex);
    wndclass.hIconSm = NULL;
    wndclass.hCursor = NULL;
    wndclass.lpszMenuName = NULL;
    wndclass.lpszClassName = SNES9XW_WNDCLASS;
	wndclass.hbrBackground=(HBRUSH)GetStockObject(BLACK_BRUSH);

    GUI.hInstance = hInstance;

    GetModuleFileName(NULL, g_szExeIconPath, PATH_MAX);
    {
        HANDLE hCleanup = CreateThread(NULL, 0, ExeIconCleanupThread, NULL, 0, NULL);
        if (hCleanup)
            CloseHandle(hCleanup);
    }

    if (!RegisterClassEx (&wndclass))
	{
		MessageBox (NULL, _L(TEXT("Failed to register windows class")), _L(TEXT("Internal Error")), MB_OK | MB_ICONSTOP);
        return FALSE;
	}

	GUI.hMenu = LoadMenu(GUI.hInstance, MAKEINTRESOURCE(IDR_MENU_US));
    if (GUI.hMenu == NULL)
	{
		MessageBox (NULL, TEXT("Failed to initialize the menu.\nThis could indicate a failure of your operating system;\ntry closing some other windows or programs, or restart your computer, before opening Snes9x again.\nOr, if you compiled this program yourself, ensure that Snes9x was built with the proper resource files."), TEXT("Snes9x - Menu Initialization Failure"), MB_OK | MB_ICONSTOP);
//        return FALSE; // disabled: try to function without the menu
	}

	// insert bank and slot submenus / menu items
	HMENU parent_menu_save = GetSubMenuById(ID_FILE_SAVE_POPUP);
	HMENU parent_menu_load = GetSubMenuById(ID_FILE_LOAD_POPUP);
	MENUITEMINFO mii;
	mii.cbSize = sizeof(mii);

	for (int i = 0; i < NUM_SAVE_BANKS; i++)
	{
		// one bank sub each for save and load
		HMENU bank_menu_save = CreatePopupMenu();
		HMENU bank_menu_load = CreatePopupMenu();
		// fill the slot entries into the sub menus
		for (int j = 0; j < SAVE_SLOTS_PER_BANK; j++)
		{
			TCHAR *slot_string = g_saveMenuItemStrings[i * SAVE_SLOTS_PER_BANK + j];
			_stprintf(slot_string, _T("Slot #&%d"), j);
			mii.fMask = MIIM_STRING | MIIM_ID;
			mii.dwTypeData = slot_string;
			mii.wID = ID_FILE_SAVE0 + i * SAVE_SLOTS_PER_BANK + j;
			InsertMenuItem(bank_menu_save, j, TRUE, &mii);
			mii.wID = ID_FILE_LOAD0 + i * SAVE_SLOTS_PER_BANK + j;
			InsertMenuItem(bank_menu_load, j, TRUE, &mii);
		}

		// add the bank menus to save and load
		_stprintf(g_bankMenuItemStrings[i], _T("Bank #&%d"), i);
		mii.fMask = MIIM_STRING | MIIM_SUBMENU;
		mii.dwTypeData = g_bankMenuItemStrings[i];
		mii.hSubMenu = bank_menu_save;
		InsertMenuItem(parent_menu_save, i, TRUE, &mii);
		mii.hSubMenu = bank_menu_load;
		InsertMenuItem(parent_menu_load, i, TRUE, &mii);
	}
	if (GUI.hMenu)
		UpdateLogoMenuBitmaps();

#ifdef DEBUGGER
	if(GUI.hMenu) {
		InsertMenu(GUI.hMenu,ID_OPTIONS_SETTINGS,MF_BYCOMMAND | MF_STRING | MF_ENABLED,ID_DEBUG_FRAME_ADVANCE,_L(TEXT("&Debug Frame Advance")));
		InsertMenu(GUI.hMenu,ID_OPTIONS_SETTINGS,MF_BYCOMMAND | MF_STRING | MF_ENABLED,ID_DEBUG_TRACE,_L(TEXT("&Trace")));
		InsertMenu(GUI.hMenu,ID_OPTIONS_SETTINGS,MF_BYCOMMAND | MF_STRING | MF_ENABLED,ID_DEBUG_APU_TRACE,_L(TEXT("&APU Trace")));
		InsertMenu(GUI.hMenu,ID_OPTIONS_SETTINGS,MF_BYCOMMAND | MF_SEPARATOR | MF_ENABLED,NULL,NULL);
	}
#endif

	LocaleLoad(GUI.UILanguage);
	if (GUI.hMenu)
	{
		BuildLanguageMenu(GUI.hMenu);
		LocalizeMenu(GUI.hMenu);
		RefreshSaveSlotMenuText();
		// Before the bar is ever shown: a missing test pack must not flash
		// a Tests menu that only disappears once a menu loop runs.
		UpdateTestsMenu();
	}

    TCHAR buf [100];
    _stprintf(buf, TEXT("%s %s"), WINDOW_TITLE, TEXT(VERSION_DISPLAY));

    DWORD dwExStyle;
    DWORD dwStyle;
    RECT rect;

    rect.left = rect.top = 0;
    rect.right = MAX_SNES_WIDTH;
    rect.bottom = MAX_SNES_HEIGHT;
    dwExStyle = WS_EX_APPWINDOW | WS_EX_WINDOWEDGE;
    if (GUI.AlwaysOnTop)
        dwExStyle |= WS_EX_TOPMOST;
    dwStyle = WS_OVERLAPPEDWINDOW;
    if (GUI.DisableResize)
        dwStyle &= ~(WS_THICKFRAME | WS_MAXIMIZEBOX);

    AdjustWindowRectEx (&rect, dwStyle, FALSE, dwExStyle);
    if ((GUI.hWnd = CreateWindowEx (
        dwExStyle,
        SNES9XW_WNDCLASS,
        buf,
        WS_CLIPSIBLINGS |
        WS_CLIPCHILDREN |
        dwStyle,
        0, 0,
        rect.right - rect.left, rect.bottom - rect.top,
        NULL,
        GUI.hMenu,
        hInstance,
        NULL)) == NULL)
        return FALSE;

    // Set on the window too: the tools copy their icon from it (WM_GETICON skips the class's).
    ApplyLogoIcon (GUI.hWnd, hInstance, GUI.IconIndex);

    GUI.hDC = GetDC (GUI.hWnd);
    GUI.GunSight = LoadCursor (hInstance, MAKEINTRESOURCE (IDC_CURSOR_SCOPE));
    GUI.Arrow = LoadCursor (NULL, IDC_ARROW);
    GUI.Accelerators = LoadAccelerators (hInstance, MAKEINTRESOURCE (IDR_SNES9X_ACCELERATORS));
    Settings.ForcedPause = 0;
    Settings.StopEmulation = TRUE;
    Settings.Paused = FALSE;

	GUI.AVIOut = NULL;

    return TRUE;
}



void S9xExtraUsage ()
{
	S9xMessage(S9X_INFO, S9X_USAGE, "Windows port specific:");
	S9xMessage(S9X_INFO, S9X_USAGE, "-fullscreen                     Start in fullscreen mode");
	S9xMessage(S9X_INFO, S9X_USAGE, "-hidemenu                       Initially hide the GUI menu");
	S9xMessage(S9X_INFO, S9X_USAGE, "-restore                        Reset all settings to default");
	S9xMessage(S9X_INFO, S9X_USAGE, "-removeregistrykeys             Remove registry keys");
	S9xMessage(S9X_INFO, S9X_USAGE, "-cartb <filename>               Specify the second cart for multicart, also triggers multicart");
	MessageBox(NULL, _L(_T("SuperSnes9x command line options have been written to stdout.txt in the same folder as super-snes9x-x64.exe")), _L(_T("Command line options")), MB_OK | MB_ICONINFORMATION);
}

// handles joystick hotkey presses
VOID CALLBACK HotkeyTimer( UINT idEvent, UINT uMsg, DWORD dwUser, DWORD dw1, DWORD dw2)
{
//	static int lastTime = timeGetTime();
//	if(timeGetTime() - lastTime > 5)
	{
		bool S9xGetState (WORD KeyIdent);

		if(GUI.JoystickHotkeys)
		{
			if (Settings.StopEmulation || (Settings.Paused && !Settings.FrameAdvance && !Settings.Rewinding) || Settings.ForcedPause)
			{
				S9xWinScanJoypads();
			}
			static int counter = 0;
			static uint32 joyState[6][53];
            for(int j = 0 ; j < 6 ; j++)
            {
			    for(int i = 0 ; i < 53 ; i++)
			    {
                    if(counter%2 && !joyState[j][i])
					    continue;

                    WPARAM wp = (WPARAM)(0x8000 | (j << 8) | i);
				    bool active = !S9xGetState(wp);
				    if(active)
				    {
					    if(joyState[j][i] < ULONG_MAX) // 0xffffffffUL
						    joyState[j][i]++;
					    if(joyState[j][i] == 1 || joyState[j][i] >= 12)
						    PostMessage(GUI.hWnd, WM_CUSTKEYDOWN, wp,(LPARAM)(NULL));
				    }
				    else
					    if(joyState[j][i])
					    {
						    joyState[j][i] = 0;
						    PostMessage(GUI.hWnd, WM_CUSTKEYUP, wp,(LPARAM)(NULL));
					    }
			    }
            }
            counter++;
		}
		if(GUI.BackgroundInput && !GUI.InactivePause)
		{
			static int counter = 0;
			static uint32 joyState [256];
			for(int i = 0 ; i < 255 ; i++)
			{
				if(counter%2 && !joyState[i])
					continue;

				// special case for escape since S9xGetState ignores it
				bool active;
				if (i == VK_ESCAPE)
					active = (GetKeyState(VK_ESCAPE) & 0x80) != 0;
				else
					active = !S9xGetState(i);
				if(active)
				{
					if(joyState[i] < ULONG_MAX) // 0xffffffffUL
						joyState[i]++;
					if(joyState[i] == 1 || joyState[i] >= 12)
						PostMessage(GUI.hWnd, WM_CUSTKEYDOWN, (WPARAM)(i),(LPARAM)(NULL));
				}
				else
					if(joyState[i])
					{
						joyState[i] = 0;
						PostMessage(GUI.hWnd, WM_CUSTKEYUP, (WPARAM)(i),(LPARAM)(NULL));
					}
			}
			counter++;
		}
//		lastTime = timeGetTime();
	}
}

static void EnsureInputDisplayUpdated()
{
	if(GUI.FrameAdvanceJustPressed==1 && Settings.Paused && Settings.DisplayPressedKeys==2 && GUI.ControllerOption != SNES_JOYPAD && GUI.ControllerOption != SNES_MULTIPLAYER5 && GUI.ControllerOption != SNES_MULTIPLAYER8)
		WinRefreshDisplay();
}

// for "frame advance skips non-input frames" feature
void S9xOnSNESPadRead()
{
	if(!GUI.FASkipsNonInput)
		return;
	// Run-ahead: stop in the committed frame only; the rest are rolled back.
	if(Settings.InRunAhead && !runAheadCommitFrame)
		return;

	if(prevPadReadFrame != IPPU.TotalEmulatedFrames) // we want <= 1 calls per frame
	{
		prevPadReadFrame = IPPU.TotalEmulatedFrames;

		if(Settings.FrameAdvance && Settings.Paused && !skipNextFrameStop)
		{
			Settings.FrameAdvance = false;

			EnsureInputDisplayUpdated();

			// wait until either unpause or next frame advance
			// note: using GUI.hWnd instead of NULL for PeekMessage/GetMessage breaks some non-modal dialogs
			MSG msg;
			while (Settings.StopEmulation || (Settings.Paused && !Settings.FrameAdvance) ||
				Settings.ForcedPause ||
				PeekMessage (&msg, NULL, 0, 0, PM_NOREMOVE))
			{
				if (!GetMessage (&msg, NULL, 0, 0))
				{
					PostMessage(GUI.hWnd, WM_QUIT, 0,0);
					return;
				}

				if (ToolWindows_TakesKey (&msg))   // Ctrl+Tab in the Tool Window, Lua tab included
					continue;
				if (WinCheatDialogTab (msg))
					continue;
				if (WinToolTakesHotkey (msg))   // a Tools hotkey in any tool window, Lua's included
					continue;
				if (WinLuaHandleMessage(&msg))
					continue;
				if (s_hSoundOptsDlg && IsDialogMessage (s_hSoundOptsDlg, &msg))
					continue;
				if (Win3DSettingsWindow() && IsDialogMessage (Win3DSettingsWindow(), &msg))
					continue;
				if (s_hColorDlg && IsDialogMessage (s_hColorDlg, &msg))
					continue;
				if (WinAcidTestsDialog() && IsDialogMessage (WinAcidTestsDialog(), &msg))
					continue;
				if (WinGambatteTestsDialog() && IsDialogMessage (WinGambatteTestsDialog(), &msg))
					continue;
				if (WinBarcodeDialog() && IsDialogMessage (WinBarcodeDialog(), &msg))
					continue;
				if (WinViewerTakesHotkey (msg))
					continue;

				if (!TranslateAccelerator (GUI.hWnd, GUI.Accelerators, &msg))
				{
					TranslateMessage (&msg);
					DispatchMessage (&msg);
				}
			}

		}
		else
		{
			skipNextFrameStop = false;
		}
	}
}


enum
{
	k_HD = 0x80000000,

	k_JP = 0x01000000,
	k_MO = 0x02000000,
	k_SS = 0x04000000,
	k_LG = 0x08000000,
	k_RF = 0x10000000,
	k_PA = 0x20000000,

	k_BT = 0x00100000,
	k_PT = 0x00200000,
	k_PS = 0x00400000,

	k_C1 = 0x00000100,
	k_C2 = 0x00000200,
	k_C3 = 0x00000400,
	k_C4 = 0x00000800,
	k_C5 = 0x00001000,
	k_C6 = 0x00002000,
	k_C7 = 0x00004000,
	k_C8 = 0x00008000
};

enum
{
	kWinCMapPad1PX            = k_HD | k_BT | k_JP | k_C1,
	kWinCMapPad1PA,
	kWinCMapPad1PB,
	kWinCMapPad1PY,
	kWinCMapPad1PL,
	kWinCMapPad1PR,
	kWinCMapPad1PSelect,
	kWinCMapPad1PStart,
	kWinCMapPad1PUp,
	kWinCMapPad1PDown,
	kWinCMapPad1PLeft,
	kWinCMapPad1PRight,

	kWinCMapPad2PX            = k_HD | k_BT | k_JP | k_C2,
	kWinCMapPad2PA,
	kWinCMapPad2PB,
	kWinCMapPad2PY,
	kWinCMapPad2PL,
	kWinCMapPad2PR,
	kWinCMapPad2PSelect,
	kWinCMapPad2PStart,
	kWinCMapPad2PUp,
	kWinCMapPad2PDown,
	kWinCMapPad2PLeft,
	kWinCMapPad2PRight,

	kWinCMapPad3PX            = k_HD | k_BT | k_JP | k_C3,
	kWinCMapPad3PA,
	kWinCMapPad3PB,
	kWinCMapPad3PY,
	kWinCMapPad3PL,
	kWinCMapPad3PR,
	kWinCMapPad3PSelect,
	kWinCMapPad3PStart,
	kWinCMapPad3PUp,
	kWinCMapPad3PDown,
	kWinCMapPad3PLeft,
	kWinCMapPad3PRight,

	kWinCMapPad4PX            = k_HD | k_BT | k_JP | k_C4,
	kWinCMapPad4PA,
	kWinCMapPad4PB,
	kWinCMapPad4PY,
	kWinCMapPad4PL,
	kWinCMapPad4PR,
	kWinCMapPad4PSelect,
	kWinCMapPad4PStart,
	kWinCMapPad4PUp,
	kWinCMapPad4PDown,
	kWinCMapPad4PLeft,
	kWinCMapPad4PRight,

	kWinCMapPad5PX            = k_HD | k_BT | k_JP | k_C5,
	kWinCMapPad5PA,
	kWinCMapPad5PB,
	kWinCMapPad5PY,
	kWinCMapPad5PL,
	kWinCMapPad5PR,
	kWinCMapPad5PSelect,
	kWinCMapPad5PStart,
	kWinCMapPad5PUp,
	kWinCMapPad5PDown,
	kWinCMapPad5PLeft,
	kWinCMapPad5PRight,

	kWinCMapPad6PX            = k_HD | k_BT | k_JP | k_C6,
	kWinCMapPad6PA,
	kWinCMapPad6PB,
	kWinCMapPad6PY,
	kWinCMapPad6PL,
	kWinCMapPad6PR,
	kWinCMapPad6PSelect,
	kWinCMapPad6PStart,
	kWinCMapPad6PUp,
	kWinCMapPad6PDown,
	kWinCMapPad6PLeft,
	kWinCMapPad6PRight,

	kWinCMapPad7PX            = k_HD | k_BT | k_JP | k_C7,
	kWinCMapPad7PA,
	kWinCMapPad7PB,
	kWinCMapPad7PY,
	kWinCMapPad7PL,
	kWinCMapPad7PR,
	kWinCMapPad7PSelect,
	kWinCMapPad7PStart,
	kWinCMapPad7PUp,
	kWinCMapPad7PDown,
	kWinCMapPad7PLeft,
	kWinCMapPad7PRight,

	kWinCMapPad8PX            = k_HD | k_BT | k_JP | k_C8,
	kWinCMapPad8PA,
	kWinCMapPad8PB,
	kWinCMapPad8PY,
	kWinCMapPad8PL,
	kWinCMapPad8PR,
	kWinCMapPad8PSelect,
	kWinCMapPad8PStart,
	kWinCMapPad8PUp,
	kWinCMapPad8PDown,
	kWinCMapPad8PLeft,
	kWinCMapPad8PRight,

	kWinCMapMouse1PL          = k_HD | k_BT | k_MO | k_C1,
	kWinCMapMouse1PR,
	kWinCMapMouse2PL          = k_HD | k_BT | k_MO | k_C2,
	kWinCMapMouse2PR,

	kWinCMapScopeOffscreen    = k_HD | k_BT | k_SS | k_C1,
	kWinCMapScopeFire,
	kWinCMapScopeCursor,
	kWinCMapScopeTurbo,
	kWinCMapScopePause,

	kWinCMapLGun1Offscreen    = k_HD | k_BT | k_LG | k_C1,
	kWinCMapLGun1Trigger,
	kWinCMapLGun1Start,
	kWinCMapLGun2Offscreen    = k_HD | k_BT | k_LG | k_C2,
	kWinCMapLGun2Trigger,
	kWinCMapLGun2Start,

	kWinCMapMacsRifleTrigger  = k_HD | k_BT | k_RF | k_C1,

	kWinCMapPachinkoStronger  = k_HD | k_BT | k_PA | k_C1,
	kWinCMapPachinkoWeaker,
	kWinCMapPachinkoStop,

	kWinCMapMouse1Pointer     = k_HD | k_PT | k_MO | k_C1,
	kWinCMapMouse2Pointer     = k_HD | k_PT | k_MO | k_C2,
	kWinCMapSuperscopePointer = k_HD | k_PT | k_SS | k_C1,
	kWinCMapJustifier1Pointer = k_HD | k_PT | k_LG | k_C1,
	kWinCMapMacsRiflePointer  = k_HD | k_PT | k_RF | k_C1,

	kWinCMapPseudoPtrBase     = k_HD | k_PS | k_LG | k_C2	// for Justifier 2P
};



#define	ASSIGN_BUTTONf(n, s)	S9xMapButton (n, cmd = S9xGetCommandT(s), false)
#define	ASSIGN_BUTTONt(n, s)	S9xMapButton (n, cmd = S9xGetCommandT(s), true)
#define	ASSIGN_POINTRf(n, s)	S9xMapPointer(n, cmd = S9xGetCommandT(s), false)
#define	ASSIGN_POINTRt(n, s)	S9xMapPointer(n, cmd = S9xGetCommandT(s), true)

#define KeyIsPressed(km, k)		(1 & (((unsigned char *) km) [(k) >> 3] >> ((k) & 7)))

void S9xSetupDefaultKeymap(void)
{
	s9xcommand_t	cmd;

	ASSIGN_BUTTONf(kWinCMapPad1PX,         "Joypad1 X");
	ASSIGN_BUTTONf(kWinCMapPad1PA,         "Joypad1 A");
	ASSIGN_BUTTONf(kWinCMapPad1PB,         "Joypad1 B");
	ASSIGN_BUTTONf(kWinCMapPad1PY,         "Joypad1 Y");
	ASSIGN_BUTTONf(kWinCMapPad1PL,         "Joypad1 L");
	ASSIGN_BUTTONf(kWinCMapPad1PR,         "Joypad1 R");
	ASSIGN_BUTTONf(kWinCMapPad1PSelect,    "Joypad1 Select");
	ASSIGN_BUTTONf(kWinCMapPad1PStart,     "Joypad1 Start");
	ASSIGN_BUTTONf(kWinCMapPad1PUp,        "Joypad1 Up");
	ASSIGN_BUTTONf(kWinCMapPad1PDown,      "Joypad1 Down");
	ASSIGN_BUTTONf(kWinCMapPad1PLeft,      "Joypad1 Left");
	ASSIGN_BUTTONf(kWinCMapPad1PRight,     "Joypad1 Right");

	ASSIGN_BUTTONf(kWinCMapPad2PX,         "Joypad2 X");
	ASSIGN_BUTTONf(kWinCMapPad2PA,         "Joypad2 A");
	ASSIGN_BUTTONf(kWinCMapPad2PB,         "Joypad2 B");
	ASSIGN_BUTTONf(kWinCMapPad2PY,         "Joypad2 Y");
	ASSIGN_BUTTONf(kWinCMapPad2PL,         "Joypad2 L");
	ASSIGN_BUTTONf(kWinCMapPad2PR,         "Joypad2 R");
	ASSIGN_BUTTONf(kWinCMapPad2PSelect,    "Joypad2 Select");
	ASSIGN_BUTTONf(kWinCMapPad2PStart,     "Joypad2 Start");
	ASSIGN_BUTTONf(kWinCMapPad2PUp,        "Joypad2 Up");
	ASSIGN_BUTTONf(kWinCMapPad2PDown,      "Joypad2 Down");
	ASSIGN_BUTTONf(kWinCMapPad2PLeft,      "Joypad2 Left");
	ASSIGN_BUTTONf(kWinCMapPad2PRight,     "Joypad2 Right");

	ASSIGN_BUTTONf(kWinCMapPad3PX,         "Joypad3 X");
	ASSIGN_BUTTONf(kWinCMapPad3PA,         "Joypad3 A");
	ASSIGN_BUTTONf(kWinCMapPad3PB,         "Joypad3 B");
	ASSIGN_BUTTONf(kWinCMapPad3PY,         "Joypad3 Y");
	ASSIGN_BUTTONf(kWinCMapPad3PL,         "Joypad3 L");
	ASSIGN_BUTTONf(kWinCMapPad3PR,         "Joypad3 R");
	ASSIGN_BUTTONf(kWinCMapPad3PSelect,    "Joypad3 Select");
	ASSIGN_BUTTONf(kWinCMapPad3PStart,     "Joypad3 Start");
	ASSIGN_BUTTONf(kWinCMapPad3PUp,        "Joypad3 Up");
	ASSIGN_BUTTONf(kWinCMapPad3PDown,      "Joypad3 Down");
	ASSIGN_BUTTONf(kWinCMapPad3PLeft,      "Joypad3 Left");
	ASSIGN_BUTTONf(kWinCMapPad3PRight,     "Joypad3 Right");

	ASSIGN_BUTTONf(kWinCMapPad4PX,         "Joypad4 X");
	ASSIGN_BUTTONf(kWinCMapPad4PA,         "Joypad4 A");
	ASSIGN_BUTTONf(kWinCMapPad4PB,         "Joypad4 B");
	ASSIGN_BUTTONf(kWinCMapPad4PY,         "Joypad4 Y");
	ASSIGN_BUTTONf(kWinCMapPad4PL,         "Joypad4 L");
	ASSIGN_BUTTONf(kWinCMapPad4PR,         "Joypad4 R");
	ASSIGN_BUTTONf(kWinCMapPad4PSelect,    "Joypad4 Select");
	ASSIGN_BUTTONf(kWinCMapPad4PStart,     "Joypad4 Start");
	ASSIGN_BUTTONf(kWinCMapPad4PUp,        "Joypad4 Up");
	ASSIGN_BUTTONf(kWinCMapPad4PDown,      "Joypad4 Down");
	ASSIGN_BUTTONf(kWinCMapPad4PLeft,      "Joypad4 Left");
	ASSIGN_BUTTONf(kWinCMapPad4PRight,     "Joypad4 Right");

	ASSIGN_BUTTONf(kWinCMapPad5PX,         "Joypad5 X");
	ASSIGN_BUTTONf(kWinCMapPad5PA,         "Joypad5 A");
	ASSIGN_BUTTONf(kWinCMapPad5PB,         "Joypad5 B");
	ASSIGN_BUTTONf(kWinCMapPad5PY,         "Joypad5 Y");
	ASSIGN_BUTTONf(kWinCMapPad5PL,         "Joypad5 L");
	ASSIGN_BUTTONf(kWinCMapPad5PR,         "Joypad5 R");
	ASSIGN_BUTTONf(kWinCMapPad5PSelect,    "Joypad5 Select");
	ASSIGN_BUTTONf(kWinCMapPad5PStart,     "Joypad5 Start");
	ASSIGN_BUTTONf(kWinCMapPad5PUp,        "Joypad5 Up");
	ASSIGN_BUTTONf(kWinCMapPad5PDown,      "Joypad5 Down");
	ASSIGN_BUTTONf(kWinCMapPad5PLeft,      "Joypad5 Left");
	ASSIGN_BUTTONf(kWinCMapPad5PRight,     "Joypad5 Right");

	ASSIGN_BUTTONf(kWinCMapPad6PX,         "Joypad6 X");
	ASSIGN_BUTTONf(kWinCMapPad6PA,         "Joypad6 A");
	ASSIGN_BUTTONf(kWinCMapPad6PB,         "Joypad6 B");
	ASSIGN_BUTTONf(kWinCMapPad6PY,         "Joypad6 Y");
	ASSIGN_BUTTONf(kWinCMapPad6PL,         "Joypad6 L");
	ASSIGN_BUTTONf(kWinCMapPad6PR,         "Joypad6 R");
	ASSIGN_BUTTONf(kWinCMapPad6PSelect,    "Joypad6 Select");
	ASSIGN_BUTTONf(kWinCMapPad6PStart,     "Joypad6 Start");
	ASSIGN_BUTTONf(kWinCMapPad6PUp,        "Joypad6 Up");
	ASSIGN_BUTTONf(kWinCMapPad6PDown,      "Joypad6 Down");
	ASSIGN_BUTTONf(kWinCMapPad6PLeft,      "Joypad6 Left");
	ASSIGN_BUTTONf(kWinCMapPad6PRight,     "Joypad6 Right");

	ASSIGN_BUTTONf(kWinCMapPad7PX,         "Joypad7 X");
	ASSIGN_BUTTONf(kWinCMapPad7PA,         "Joypad7 A");
	ASSIGN_BUTTONf(kWinCMapPad7PB,         "Joypad7 B");
	ASSIGN_BUTTONf(kWinCMapPad7PY,         "Joypad7 Y");
	ASSIGN_BUTTONf(kWinCMapPad7PL,         "Joypad7 L");
	ASSIGN_BUTTONf(kWinCMapPad7PR,         "Joypad7 R");
	ASSIGN_BUTTONf(kWinCMapPad7PSelect,    "Joypad7 Select");
	ASSIGN_BUTTONf(kWinCMapPad7PStart,     "Joypad7 Start");
	ASSIGN_BUTTONf(kWinCMapPad7PUp,        "Joypad7 Up");
	ASSIGN_BUTTONf(kWinCMapPad7PDown,      "Joypad7 Down");
	ASSIGN_BUTTONf(kWinCMapPad7PLeft,      "Joypad7 Left");
	ASSIGN_BUTTONf(kWinCMapPad7PRight,     "Joypad7 Right");

	ASSIGN_BUTTONf(kWinCMapPad8PX,         "Joypad8 X");
	ASSIGN_BUTTONf(kWinCMapPad8PA,         "Joypad8 A");
	ASSIGN_BUTTONf(kWinCMapPad8PB,         "Joypad8 B");
	ASSIGN_BUTTONf(kWinCMapPad8PY,         "Joypad8 Y");
	ASSIGN_BUTTONf(kWinCMapPad8PL,         "Joypad8 L");
	ASSIGN_BUTTONf(kWinCMapPad8PR,         "Joypad8 R");
	ASSIGN_BUTTONf(kWinCMapPad8PSelect,    "Joypad8 Select");
	ASSIGN_BUTTONf(kWinCMapPad8PStart,     "Joypad8 Start");
	ASSIGN_BUTTONf(kWinCMapPad8PUp,        "Joypad8 Up");
	ASSIGN_BUTTONf(kWinCMapPad8PDown,      "Joypad8 Down");
	ASSIGN_BUTTONf(kWinCMapPad8PLeft,      "Joypad8 Left");
	ASSIGN_BUTTONf(kWinCMapPad8PRight,     "Joypad8 Right");

	ASSIGN_BUTTONt(kWinCMapMouse1PL,       "Mouse1 L");
	ASSIGN_BUTTONt(kWinCMapMouse1PR,       "Mouse1 R");
	ASSIGN_BUTTONt(kWinCMapMouse2PL,       "Mouse2 L");
	ASSIGN_BUTTONt(kWinCMapMouse2PR,       "Mouse2 R");

	ASSIGN_BUTTONt(kWinCMapScopeOffscreen, "Superscope AimOffscreen");
	ASSIGN_BUTTONt(kWinCMapScopeFire,      "Superscope Fire");
	ASSIGN_BUTTONt(kWinCMapScopeCursor,    "Superscope Cursor");
	ASSIGN_BUTTONt(kWinCMapScopeTurbo,     "Superscope ToggleTurbo");
	ASSIGN_BUTTONt(kWinCMapScopePause,     "Superscope Pause");

	ASSIGN_BUTTONt(kWinCMapLGun1Offscreen, "Justifier1 AimOffscreen");
	ASSIGN_BUTTONt(kWinCMapLGun1Trigger,   "Justifier1 Trigger");
	ASSIGN_BUTTONt(kWinCMapLGun1Start,     "Justifier1 Start");
	ASSIGN_BUTTONt(kWinCMapLGun2Offscreen, "Justifier2 AimOffscreen");
	ASSIGN_BUTTONt(kWinCMapLGun2Trigger,   "Justifier2 Trigger");
	ASSIGN_BUTTONt(kWinCMapLGun2Start,     "Justifier2 Start");

	ASSIGN_BUTTONt(kWinCMapMacsRifleTrigger,  "MacsRifle Trigger");

	ASSIGN_BUTTONf(kWinCMapPachinkoStronger,  "Pachinko Stronger");
	ASSIGN_BUTTONf(kWinCMapPachinkoWeaker,    "Pachinko Weaker");
	ASSIGN_BUTTONf(kWinCMapPachinkoStop,      "Pachinko Stop");

	ASSIGN_POINTRt(kWinCMapMouse1Pointer,     "Pointer Mouse1");
	ASSIGN_POINTRt(kWinCMapMouse2Pointer,     "Pointer Mouse2");
	ASSIGN_POINTRt(kWinCMapSuperscopePointer, "Pointer Superscope");
	ASSIGN_POINTRt(kWinCMapJustifier1Pointer, "Pointer Justifier1");
	ASSIGN_POINTRt(kWinCMapMacsRiflePointer,  "Pointer MacsRifle");

	ASSIGN_POINTRf(PseudoPointerBase,         "Pointer Justifier2");
	ASSIGN_BUTTONf(kWinCMapPseudoPtrBase + 0, "ButtonToPointer 1u Med");
	ASSIGN_BUTTONf(kWinCMapPseudoPtrBase + 1, "ButtonToPointer 1d Med");
	ASSIGN_BUTTONf(kWinCMapPseudoPtrBase + 2, "ButtonToPointer 1l Med");
	ASSIGN_BUTTONf(kWinCMapPseudoPtrBase + 3, "ButtonToPointer 1r Med");
}

void ControlPadFlagsToS9xReportButtons(int n, uint32 p)
{
	uint32	base = k_HD | k_BT | k_JP | (0x100 << n);

	S9xReportButton(base +  0, (p & 0x0040) != 0);
	S9xReportButton(base +  1, (p & 0x0080) != 0);
	S9xReportButton(base +  2, (p & 0x8000) != 0);
	S9xReportButton(base +  3, (p & 0x4000) != 0);
	S9xReportButton(base +  4, (p & 0x0020) != 0);
	S9xReportButton(base +  5, (p & 0x0010) != 0);
	S9xReportButton(base +  6, (p & 0x2000) != 0);
	S9xReportButton(base +  7, (p & 0x1000) != 0);
	S9xReportButton(base +  8, (p & 0x0800) != 0);
	S9xReportButton(base +  9, (p & 0x0400) != 0);
	S9xReportButton(base + 10, (p & 0x0200) != 0);
	S9xReportButton(base + 11, (p & 0x0100) != 0);
}

void ControlPadFlagsToS9xPseudoPointer(uint32 p)
{
	// prevent screwiness caused by trying to move the pointer left+right or up+down
	if((p & 0x0c00) == 0x0c00) p &= ~0x0c00;
	if((p & 0x0300) == 0x0300) p &= ~0x0300;

	// checks added to prevent a lack of right/down movement from breaking left/up movement
	if(!(p & 0x0400))
		S9xReportButton(kWinCMapPseudoPtrBase + 0, (p & 0x0800) != 0);
	if(!(p & 0x0800))
		S9xReportButton(kWinCMapPseudoPtrBase + 1, (p & 0x0400) != 0);
	if(!(p & 0x0100))
		S9xReportButton(kWinCMapPseudoPtrBase + 2, (p & 0x0200) != 0);
	if(!(p & 0x0200))
		S9xReportButton(kWinCMapPseudoPtrBase + 3, (p & 0x0100) != 0);
}

static void ProcessInput(void)
{
#ifdef NETPLAY_SUPPORT
    if (!Settings.NetPlay)
#endif
	S9xWinScanJoypads ();

	extern uint32 joypads [8];
	for(int i = 0 ; i < 8 ; i++)
		ControlPadFlagsToS9xReportButtons(i, joypads[i]);

	if (GUI.ControllerOption==SNES_JUSTIFIER_2)
		ControlPadFlagsToS9xPseudoPointer(joypads[1]);

	if (GUI.ControllerOption == SNES_PACHINKO)
	{
		extern bool AnyBindPressed(WORD primary, const WORD* extra);
		const SJoypad &pad = Joypad[PACHINKO_PAD];
		const SJoypadExtraBinds &extra = JoypadExtra[PACHINKO_PAD];
		S9xReportButton(kWinCMapPachinkoStronger, AnyBindPressed(pad.Up, extra.Up));
		S9xReportButton(kWinCMapPachinkoWeaker,   AnyBindPressed(pad.Left, extra.Left));
		S9xReportButton(kWinCMapPachinkoStop,     AnyBindPressed(pad.Down, extra.Down));
	}

	// The TV remote at player 1's Game Boy Color sends each key while its hotkey is held.
	if (GBTvRemoteVendor != -1)
	{
		static bool held[S9X_TVREMOTE_KEYS];
		for (int k = 0; k < S9X_TVREMOTE_KEYS; k++)
		{
			const bool down = g_tvRemoteHotkeyHeld[k];
			if (down != held[k])
			{
				held[k] = down;
				S9xSGBTvRemoteKey (k, down);
			}
		}
	}
}

//static void WinDisplayString (const char *string, int linesFromBottom, int pixelsFromLeft, bool allowWrap);




/*****************************************************************************/
/* WinMain                                                                   */
/*****************************************************************************/
void DeinitS9x(void);

static void ApplyGBVideoCamera()
{
	if (Settings.GBVideoCamera)
		GBCameraStart(Settings.GBVideoCameraIndex);
	else
		GBCameraStop();
	WinBarcodeCameraChanged();
}

// One pass of the emulation loop: input, rewind, run-ahead and the frame itself.
// Never inside a frame: a Lua script stopped in the debugger pumps messages there.
static void WinEmulateFrame (void)
{
	static bool	emulating = false;
	static DWORD	lastTime = timeGetTime();
	if (emulating)
		return;
	emulating = true;

#ifdef NETPLAY_SUPPORT
    if (!Settings.NetPlay || !NetPlay.PendingWait4Sync ||
        WaitForSingleObject (GUI.ClientSemaphore, 100) != WAIT_TIMEOUT)
    {
        if (NetPlay.PendingWait4Sync)
        {
            NetPlay.PendingWait4Sync = FALSE;
            NetPlay.FrameCount++;
            S9xNPStepJoypadHistory ();
        }
#endif
		if(watches[0].on)
		{
			// copy the memory used by each active watch
			for(unsigned int i = 0 ; i < sizeof(watches)/sizeof(*watches) ; i++)
			{
				if(watches[i].on)
				{
					int address = watches[i].address - 0x7E0000;
					if(address < 0 || address >= 0x32000)
						continue;
					const uint8* source = NULL;
					if(address < 0x20000)
					{
						if(Cheat.RAM && address + watches[i].size <= (int)Cheat.ram_size)
							source = Cheat.RAM + address;
					}
					else if(address < 0x30000)
					{
						if(Cheat.SRAM && (address - 0x20000) + watches[i].size <= (int)Cheat.sram_size)
							source = Cheat.SRAM + address - 0x20000;
					}
					else
					{
						if(Cheat.IRAM && (address - 0x30000) + watches[i].size <= (int)Cheat.iram_size)
							source = Cheat.IRAM + address - 0x30000;
					}

					if(source)
						CopyMemory(Cheat.CWatchRAM + address, source, watches[i].size);
				}
			}
		}
		if(cheatSearchHWND)
		{
			if(timeGetTime() - lastTime >= 100)
			{
				SendMessage(cheatSearchHWND, WM_COMMAND, (WPARAM)(IDC_REFRESHLIST),(LPARAM)(NULL));
				lastTime = timeGetTime();
			}
		}

		if(Settings.FrameAdvance)
		{
			if(GFX.InfoStringTimeout > 4)
				GFX.InfoStringTimeout = 4;

			if(!GUI.FASkipsNonInput)
				Settings.FrameAdvance = false;
		}
		if(GUI.FrameAdvanceJustPressed)
			GUI.FrameAdvanceJustPressed--;

		// Frame Advance mute extends to fast-forward. Full mute (not a
		// volume cut) so the mixers discard samples as they're produced
		// instead of banking a turbo backlog that replays on release.
		if (!Settings.Paused && !Settings.ForcedPause)
			S9xSetSoundMute(GUI.Mute || (Settings.TurboMode && GUI.FAMute));

		ProcessInput();
		RepeatTiltSensitivity();
		S9xSGBSetTiltKeys(g_gbTiltHeld, GUI.GBTiltSensitivity);
		{
			// Besides the keys: a stick tilts by how far it is pushed, a motion
			// sensor by how the controller itself is held.
			float tx = 0.0f, ty = 0.0f;
			int source = S9X_GB_TILT_SRC_KEYS;
			if (GUI.GBTiltSource == 1 && SDLInput_GetTiltStick(&tx, &ty))
				source = S9X_GB_TILT_SRC_STICK;
			else if (GUI.GBTiltSource == 2 && SDLInput_GetTiltMotion(&tx, &ty))
				source = S9X_GB_TILT_SRC_MOTION;
			S9xSGBSetTiltAnalog(source, tx, ty, (int)TiltSensitivityOf(GUI.GBTiltSource));
		}

		// Rewind snapshots capture only the primary core; rewinding a
		// split-screen session would desync the other seats.
		if (GUI.rewindBufferSize && !S9xSGBSplitActive()
#ifdef NETPLAY_SUPPORT
			&& !Settings.NetPlay
#endif
#ifdef RETROACHIEVEMENTS_SUPPORT
			&& !RA_IsHardcoreModeActive()
#endif
			) {
			if (reverseFrameAdvance) {
				reverseFrameAdvance = false;
				// Reverse frame advance: pop back to the nearest snapshot at
				// or before the previous frame, replay the gap hidden, and
				// let the frame-advance frame below render the target.
				uint32 target = rewindContentFrame >= 2 ? rewindContentFrame - 2 : 0;
				uint32 tag = 0, reached = 0;
				bool popped = false;
				int ok;
				while ((ok = stateMan.pop(&tag)) != 0 && tag > target) {
					reached = tag;
					popped = true;
				}
				if (ok) {
					rewindContentFrame = tag;
					if (target > tag) {
						S9xSetSamplesAvailableCallback(NULL, NULL);
						while (rewindContentFrame < target) {
							stateMan.push(rewindContentFrame);
							IPPU.RenderThisFrame = FALSE;
							S9xMainLoop();
							rewindContentFrame++;
						}
						S9xSetSamplesAvailableCallback(S9xSoundCallback, NULL);
						IPPU.RenderThisFrame = TRUE;
					}
					stateMan.push(rewindContentFrame);
				}
				else if (popped) {
					// Ring ran dry mid-search: settle on the oldest state.
					rewindContentFrame = reached;
					stateMan.push(reached);
				}
			}
			else if (Settings.Rewinding) {
				uint32 tag;
				Settings.Rewinding = stateMan.pop(&tag);
				if (Settings.Rewinding)
					rewindContentFrame = tag;
				// Paused: stop on the oldest snapshot, never run a frame past it.
				if (Settings.Paused && stateMan.empty())
					Settings.Rewinding = false;
			}
			else {
				if (IPPU.TotalEmulatedFrames % GUI.rewindGranularity == 0)
					stateMan.push(rewindContentFrame);
			}
		}

		// Frame advance runs here too, with Settings.Paused still set.
		// Run-ahead rolls back through savestates that do not carry the
		// split-screen seats; run those sessions plainly.
		if (Settings.RunAhead > 0 && !Settings.Rewinding && !Settings.TurboMode &&
		    !S9xSGBSplitActive())
		{
			// Run-ahead: commit 1 hidden frame, save state, run N-1 more hidden frames
			// to "look into the future", then run the displayed frame as a preview, and
			// finally restore to the committed state. The displayed frame shows what
			// the game will look like N frames in the future given the current input,
			// reducing apparent input latency by N frames.
			int numAheadFrames = Settings.RunAhead;
			if (numAheadFrames > 4) numAheadFrames = 4;

			static uint32 runAheadBufSize = 0;
			static uint8 *runAheadBuf = nullptr;

			// Minimize per-frame overhead:
			// - drop the ~500KB screenshot from the state
			// - enable fast path (skips 512KB screen memset + memory zeroing on load)
			// - detach the sample-available callback during hidden frames so their
			//   audio never reaches the OS buffer; otherwise we push multiple frames
			//   of audio per iteration and the buffer fills faster than it drains
			bool8 savedScreenshots = Settings.SnapshotScreenshots;
			bool8 savedFast = Settings.FastSavestates;
			Settings.SnapshotScreenshots = FALSE;
			Settings.FastSavestates = TRUE;

			// Allocate the state buffer once per session. S9xFreezeSize() is expensive
			// (it does a full dry-run serialization), so cache the result.
			if (!runAheadBuf) {
				runAheadBufSize = S9xFreezeSize();
				runAheadBuf = new uint8[runAheadBufSize];
			}

			// Suppress audio output for the hidden frames
			S9xSetSamplesAvailableCallback(NULL, NULL);

			// Snapshot the resampler so we can undo the hidden frames' effect on it
			// (preserves hermite filter continuity across iterations)
			S9xRunAheadSaveAudio();

			Settings.InRunAhead = TRUE;

			// First hidden frame: the "commit" frame — its state gets saved and
			// becomes the starting point of the next iteration
			IPPU.RenderThisFrame = FALSE;
			runAheadCommitFrame = true;
			S9xMainLoop();
			runAheadCommitFrame = false;

			// Save state at end of the committed frame
			S9xFreezeGameMem(runAheadBuf, runAheadBufSize);

			// Additional hidden frames (peek further into the future)
			for (int i = 1; i < numAheadFrames; i++)
			{
				IPPU.RenderThisFrame = FALSE;
				S9xMainLoop();
			}

			Settings.InRunAhead = FALSE;

			// Restore resampler state so the displayed frame's output flows on
			// directly from the previous displayed frame's output
			S9xRunAheadLoadAudio();

			// Re-enable audio output for the displayed frame
			S9xSetSamplesAvailableCallback(S9xSoundCallback, NULL);

			// Displayed "preview" frame: renders and throttles normally
			IPPU.RenderThisFrame = TRUE;
			S9xMainLoop();

			// Restore to end-of-committed-frame so next iteration starts from there
			S9xUnfreezeGameMem(runAheadBuf, runAheadBufSize);

			Settings.SnapshotScreenshots = savedScreenshots;
			Settings.FastSavestates = savedFast;
		}
		else
		{
			S9xMainLoop();
		}

		// Super Game Boy seats are SNES machines of their own: each gets
		// its frame now, one at a time, while this one is parked.
		GBSeatMachinesTurn ();
		WinKissLinkPoll ();

		// BIOS-mode sessions: the seats stepped inside the frame,
		// slaved to the SNES clock, so their pads are collected once
		// per host frame. (BIOS-less sessions do this from the SGB
		// branch in S9xMainLoop.)
		if (Settings.SGB_BIOSModeActive && S9xSGBViewerHostActive ())
		{
			// One window = one player, and every seat reads its own
			// joypad number, so no window needs focus. Faceball's
			// 15-player mode: seats 5+ replay Joypad #5 on a delay.
			S9xSGBSplitEchoPush ((uint16)MovieGetJoypad (4));
			for (int p = 2; p <= S9xSGBSplitPlayers (); p++)
				S9xSGBSplitSetJoypad (p, p >= 5 ? S9xSGBSplitEchoPad (p)
				                                : (uint16)MovieGetJoypad (p - 1));
			S9xSGBDebugSgbCompare (GFX.Screen, GFX.RealPPL, PPU.CGDATA);
			// RunFrame does this for BIOS-less sessions; this path is
			// the only per-frame hook BIOS mode has.
			S9xSGBSplitRingWatch ();
		}

		// Seat windows live in this process now. The emulation thread
		// only stages the frame; the render thread draws it.
		GBSeatPresentFrame ();
#ifdef RETROACHIEVEMENTS_SUPPORT
		{
			// Suspend achievement processing whenever remote inputs are
			// part of the emulation — unlocks can't be attributed.
			bool raNetplayActive = false;
#ifdef NETPLAY_SUPPORT
			if (Settings.NetPlay || Settings.NetPlayServer)
				raNetplayActive = true;
#endif
#ifdef KAILLERA_SUPPORT
			if (KailleraClientIsPlaying())
				raNetplayActive = true;
#endif
			RA_SetNetplayActive(raNetplayActive);
			RA_DoFrame();
		}
#endif
		GUI.FrameCount++;
		rewindContentFrame++;
		if (Settings.SGB_BIOSModeActive)
		{
			// Where a soft reset should land: the cart's border up and its title
			// on screen. Waiting for the packet stream to fall quiet instead put
			// the checkpoint wherever the game next went silent - mid-intro.
			const uint32 kCpMinAge = 240;   // clear the BIOS splash first
			const uint32 kCpQuiet  = 30;    // no packets = setup finished
			const uint32 kCpShown  = 150;   // up and staying up: title, not blank
			static bool   sgbCpDone  = false;
			static uint32 sgbCpPkts  = 0;
			static uint32 sgbCpAge   = 0;
			static uint32 sgbCpQuiet = 0;
			static uint32 sgbCpShown = 0;
			static int    sgbCpPlayers = 0;
			// A checkpoint taken before the cable was plugged in holds no
			// seats, and one taken for a different seat count is not this
			// session. Either way, take it again.
			// Places and who sits in them: a seat leaving mid-table changes the second.
			const int sgbPlayers = S9xSGBSplitPlayers () * 32 + S9xSGBSplitPresentPlayers ();
			if (sgbPlayers != sgbCpPlayers)
			{
				sgbCpPlayers = sgbPlayers;
				S9xSGBInvalidateSoftResetCheckpoint ();
				sgbCpDone  = false;
				sgbCpPkts  = S9xSGBGetPacketCount ();
				sgbCpQuiet = 0;
				sgbCpAge   = 0;
				sgbCpShown = 0;
			}
			if (!S9xSGBBootHandoffCaptured())
			{
				S9xSGBInvalidateSoftResetCheckpoint();
				sgbCpDone  = false;
				sgbCpPkts  = S9xSGBGetPacketCount();
				sgbCpAge   = 0;
				sgbCpQuiet = 0;
				sgbCpShown = 0;
			}
			else if (!sgbCpDone)
			{
				const uint32 pkts = S9xSGBGetPacketCount();
				if (pkts != sgbCpPkts) { sgbCpPkts = pkts; sgbCpQuiet = 0; }
				else ++sgbCpQuiet;

				// Shown AND staying shown: the mask flickers off for single
				// frames mid-setup, and a capture there is an all-black frame.
				if (S9xSGBScreenVisible()) ++sgbCpShown; else sgbCpShown = 0;

				if (++sgbCpAge >= kCpMinAge && sgbCpShown >= kCpShown &&
				    (S9xSGBBootSetupComplete() || sgbCpQuiet >= kCpQuiet))
				{
					S9xSGBCaptureSoftResetCheckpoint();
					sgbCpDone = true;
				}
			}
		}
		S9xMemApplyFreezes();   // the Hex Editor's frozen bytes, once a frame
		DebugViewers_OnFrame();
		if (GUI.CursorTimer)
		{
			if (--GUI.CursorTimer == 0)
			{
				if (GUI.ControllerOption != SNES_SUPERSCOPE && GUI.ControllerOption != SNES_JUSTIFIER && GUI.ControllerOption != SNES_JUSTIFIER_2 && GUI.ControllerOption != SNES_MACSRIFLE)
					SetCursor(NULL);
			}
		}
#ifdef NETPLAY_SUPPORT
    }
#endif
    if (CPU.Flags & DEBUG_MODE_FLAG)
    {
        Settings.Paused = TRUE;
        Settings.FrameAdvance = false;
        CPU.Flags &= ~DEBUG_MODE_FLAG;
    }

	emulating = false;
}

// The Lua editor's menus and window drags run Windows' modal loops, where the
// loop in WinMain doesn't: the editor's timer calls this to keep the game going.
void WinRunFrameInModalLoop (void)
{
	if (Settings.StopEmulation || (Settings.Paused && !Settings.FrameAdvance && !Settings.Rewinding) || Settings.ForcedPause)
		return;
	EnsureInputDisplayUpdated();
	WinEmulateFrame();
}

int WINAPI WinMain(
				   HINSTANCE hInstance,
				   HINSTANCE hPrevInstance,
				   LPSTR lpCmdLine,
				   int nCmdShow)
{
	// An Acid Tests SGB child: no window, config or sound, and stdout is the
	// parent's pipe, so this must precede the stdout.txt redirect below.
	{
		int wargc = 0;
		LPWSTR *wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
		if (wargv && wargc >= 2 && !strcmp(WideToUtf8(wargv[1]), AcidTests::kSgbChildFlag))
		{
			std::vector<std::string> args;
			for (int i = 0; i < wargc; ++i)
				args.push_back(std::string(WideToUtf8(wargv[i])));
			LocalFree(wargv);
			std::vector<char *> argv;
			for (std::string &a : args) argv.push_back(&a[0]);
			return S9xAcidSgbChildMain((int) argv.size(), argv.data());
		}
		if (wargv) LocalFree(wargv);
	}

	Settings.StopEmulation = TRUE;

	SetCurrentDirectory(S9xGetDirectoryT(DEFAULT_DIR));

	// Redirect stderr and stdout to file. It wouldn't go to any commandline anyway.
	FILE* fout = freopen("stdout.txt", "w", stdout);
	if(fout) setvbuf(fout, NULL, _IONBF, 0);
	FILE* ferr = freopen("stderr.txt", "w", stderr);
	if(ferr) setvbuf(ferr, NULL, _IONBF, 0);

	DWORD wSoundTimerRes;

	WinRegisterConfigItems ();

	ConfigFile::SetAlphaSort(false);
	ConfigFile::SetTimeSort(false);

    const TCHAR *rom_filename = WinParseCommandLineAndLoadConfigFile (GetCommandLine());

	// A spawned seat plays silent: several instances of one soundtrack is
	// noise, so only the master sounds. The stash keeps the user's Mute
	// out of the shared config file.
	if (Settings.GBLinkPeerInstance && !GUI.Mute)
	{
		GBLinkUserMute   = GUI.Mute;
		GBLinkMuteForced = true;
		GUI.Mute         = true;
	}

    WinSaveConfigFile ();
	WinLockConfigFile ();

	// When master hotkey is enabled, hotkeys start disabled until toggled on
	GUI.HotkeysActive = !GUI.MasterHotkeyEnabled;

	LoadExts();
	S9xSGBSetTvRemote (GBTvRemoteVendor);
	GBLinkApplyPowerOn ();
	S9xSGBSetInfrared (GBLinkInfrared);
	S9xSGBSetGbKiss (GBLinkGbKiss);
	GBMobileConnect (GBMobileAdapter);

    ControllerOptionsFromControllers();
    ChangeInputDevice();

    WinInit (hInstance);
	WinLuaInit ();
	if(GUI.HideMenu)
	{
		SetMenu (GUI.hWnd, NULL);
	}

    DEV_BROADCAST_DEVICEINTERFACE notificationFilter;
    ZeroMemory(&notificationFilter, sizeof(notificationFilter));
    notificationFilter.dbcc_size = sizeof(DEV_BROADCAST_DEVICEINTERFACE);
    notificationFilter.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
    RegisterDeviceNotification(GUI.hWnd, &notificationFilter, DEVICE_NOTIFY_ALL_INTERFACE_CLASSES);

	InitRenderFilters();

    GUI.ControlForced = 0xff;
    Settings.Rewinding = false;

    S9xSetRecentGames ();

	RestoreMainWinPos();
	GBLinkPlacePeerWindow();

	void InitSnes9x (void);
	InitSnes9x ();

	GBCameraRegister();
	ApplyGBVideoCamera();

	if(GUI.FullScreen) {
		GUI.FullScreen = false;
		ToggleFullScreen();
	}

    TIMECAPS tc;
    if (timeGetDevCaps(&tc, sizeof(TIMECAPS))== TIMERR_NOERROR)
    {
#ifdef __MINGW32__
        wSoundTimerRes = min<int>(max<int>(tc.wPeriodMin, 1), tc.wPeriodMax);
#else
        wSoundTimerRes = min(max(tc.wPeriodMin, 1), tc.wPeriodMax);
#endif
        timeBeginPeriod (wSoundTimerRes);
    }
	else
	{
		wSoundTimerRes = 5;
        timeBeginPeriod (wSoundTimerRes);
	}

    Settings.StopEmulation = TRUE;

	if(GUI.JoystickHotkeys || GUI.BackgroundInput)
	    GUI.hHotkeyTimer = timeSetEvent (32, 0, (LPTIMECALLBACK)HotkeyTimer, 0, TIME_PERIODIC);
	else
		GUI.hHotkeyTimer = 0;

    GUI.ServerTimerSemaphore = CreateSemaphore (NULL, 0, 10, NULL);

	// The Tools menu, and last session's tools (those for a game wait for one).
	ToolWindows_Init();

	if (rom_filename)
	{
		if (Settings.Multi) // we found -cartB parameter
		{
			lstrcpy(multiRomA, rom_filename); // for the mutli cart dialog
			LoadROM(rom_filename, multiRomB);
		}
		else
		{
			LoadROM(rom_filename);
		}

		if (*Settings.InitialSnapshotFilename)
		{
			S9xUnfreezeGame(Settings.InitialSnapshotFilename);
		}
	}
	WinLuaRunCommandLineScripts ();

	// After the ROM load, so the peer can tell same-game from other-game.
	// No-op in a normal launch.
	WinAutoStartGBLinkPeer ();
	// A viewer spawns unfocused; force the responsive settings before the
	// main loop can park on an inactive-window pause it can never clear.
	GBLinkSyncResponsiveSettings ();

	S9xUnmapAllControls();
	S9xSetupDefaultKeymap();

#ifdef RETROACHIEVEMENTS_SUPPORT
	RA_SetShowChallengeImages(GUI.RAShowChallengeImages);
	if (GUI.RAEnabled)
	{
		RA_Win32_RegisterCallbacks();
		RA_Init();
		RA_SetEnabled(true);
		RA_SetHardcoreEnabled(GUI.RAHardcoreMode);
		RA_AttemptLogin(GUI.RAUsername, GUI.RAApiToken);
	}
#endif

    MSG msg;

    while (TRUE)
    {
		EnsureInputDisplayUpdated();

		// note: using GUI.hWnd instead of NULL for PeekMessage/GetMessage breaks some non-modal dialogs
        while (Settings.StopEmulation || (Settings.Paused && !Settings.FrameAdvance && !Settings.Rewinding) ||
			Settings.ForcedPause ||
			PeekMessage (&msg, NULL, 0, 0, PM_NOREMOVE))
        {
            if (!GetMessage (&msg, NULL, 0, 0))
                goto loop_exit; // got WM_QUIT

            if (ToolWindows_TakesKey (&msg))   // Ctrl+Tab in the Tool Window, Lua tab included
                continue;
            if (WinCheatDialogTab (msg))
                continue;
            if (WinToolTakesHotkey (msg))   // a Tools hotkey in any tool window, Lua's included
                continue;
            if (WinLuaHandleMessage(&msg))
                continue;
#ifdef RETROACHIEVEMENTS_SUPPORT
            if (RA_Win32_HandleDialogMessage(&msg))
                continue;
#endif

            if (s_hSoundOptsDlg && IsDialogMessage (s_hSoundOptsDlg, &msg))
                continue;
            if (Win3DSettingsWindow() && IsDialogMessage (Win3DSettingsWindow(), &msg))
                continue;
            if (s_hColorDlg && IsDialogMessage (s_hColorDlg, &msg))
                continue;
            if (WinAcidTestsDialog() && IsDialogMessage (WinAcidTestsDialog(), &msg))
                continue;
            if (WinGambatteTestsDialog() && IsDialogMessage (WinGambatteTestsDialog(), &msg))
                continue;
            if (WinBarcodeDialog() && IsDialogMessage (WinBarcodeDialog(), &msg))
                continue;
            if (WinViewerTakesHotkey (msg))
                continue;

            if (!TranslateAccelerator (GUI.hWnd, GUI.Accelerators, &msg))
            {
                TranslateMessage (&msg);
                DispatchMessage (&msg);
            }

			S9xSetSoundMute(GUI.Mute || Settings.ForcedPause || (Settings.Paused && !Settings.Rewinding && (!Settings.FrameAdvance || GUI.FAMute)));
#ifdef NETPLAY_SUPPORT
			// Paused too: a netplay thread may be waiting on its job.
			S9xNPRunEmulationJobs ();
#endif
        }

#ifdef NETPLAY_SUPPORT
        // The netplay server and client threads' work on the SNES runs here.
        S9xNPRunEmulationJobs ();
#endif

        // Runs with no ROM loaded too: the spawned instance sits here
        // until its game is picked, and the peer must see it arrive.
        S9xSGBLinkPump ();

        // Catches every unlink path, including the peer just going away.
        GBLinkSyncResponsiveSettings ();

        // A hub host seats its instances one at a time as they arrive,
        // and folds the session once every one of them has been closed.
        GBLinkPumpSpawns ();
        GBLinkResetWhenLeftAlone ();
        GBLinkAutoCloseAbandonedHub ();
        GBLinkViewerWatch ();
        WinGBTableReleaseGhosts ();
        GBSeatsWatchCable ();

        // Never stay frozen waiting on an instance that has gone away.
        if ((Settings.ForcedPause & PAUSE_LINK_PEER) && !S9xSGBLinkIsConnected ())
            S9xClearPause (PAUSE_LINK_PEER);

        // The driving end can change mid-session, so refresh on change
        // rather than only at connect.
        {
            char gblink_status[256];
            if (S9xSGBLinkTakeStatusChange (gblink_status, sizeof(gblink_status)))
                S9xSetInfoString (gblink_status);
        }

        // Timestamp lockstep: while our emulated clock has outrun a
        // linked peer's, idle this frame. The pump above keeps running,
        // so the peer's timestamps arrive and the pair converges.
        if (S9xSGBLinkShouldHoldFrame ())
        {
            Sleep (1);
            continue;
        }

        WinEmulateFrame ();
    }

loop_exit:

	Settings.StopEmulation = TRUE;

#ifdef RETROACHIEVEMENTS_SUPPORT
	RA_Shutdown();
#endif

	// stop sound playback
	CloseSoundDevice();

    if (GUI.hHotkeyTimer)
        timeKillEvent (GUI.hHotkeyTimer);

    timeEndPeriod(wSoundTimerRes);

    if (!Settings.StopEmulation)
    {
        Memory.SaveSRAM (S9xGetFilename (".srm", SRAM_DIR).c_str());
        S9xSaveCheatFile (S9xGetFilename (".cht", CHEAT_DIR).c_str());
    }
    //if (!VOODOO_MODE && !GUI.FullScreen)
    //    GetWindowRect (GUI.hWnd, &GUI.window_size);


	// this goes here, because the avi
	// recording might have messed with
	// the auto frame skip setting
	// (it needs to come before WinSave)
	DoAVIClose(0);

	S9xMovieShutdown (); // must happen before saving config

	WinUnlockConfigFile ();
    WinSaveConfigFile ();
	WinCleanupConfigData();

	Memory.Deinit();

	ClearExts();

	DeInitRenderFilters();

	S9xGraphicsDeinit();
	S9xDeinitAPU();
	WinDeleteRecentGamesList ();
	GBCameraStop();
	DeinitS9x();

	return msg.wParam;
}

void FreezeUnfreezeDialog(bool8 freeze)
{
	if (Settings.StopEmulation)
		return;

    TCHAR filename[MAX_PATH];
    OPENFILENAME ofn;

    *filename = TEXT('\0');
    memset((LPVOID)&ofn, 0, sizeof(OPENFILENAME));

    ofn.lStructSize = sizeof(OPENFILENAME);
    ofn.hwndOwner = GUI.hWnd;
    ofn.lpstrFilter = TEXT("State files\0*.state;*.frz;*.0*\0All Files\0*.*\0\0");
    ofn.lpstrFile = filename;
    ofn.lpstrInitialDir = S9xGetDirectoryT(SNAPSHOT_DIR);
    ofn.lpstrTitle = TEXT("Select State");
    ofn.lpstrDefExt = TEXT("state");
    ofn.nMaxFile = MAX_PATH;

    if (freeze) {
        ofn.Flags = OFN_OVERWRITEPROMPT;
        if (GetSaveFileName(&ofn)) {
            FreezeUnfreeze(_tToChar(ofn.lpstrFile), freeze);
        }
    } else {
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
        if (GetOpenFileName(&ofn)) {
            FreezeUnfreeze(_tToChar(ofn.lpstrFile), freeze);
        }
    }
}

void FreezeUnfreezeDialogPreview(bool8 freeze)
{
    if(Settings.StopEmulation)
        return;

    CSaveLoadWithPreviewDlg dlg(freeze);
    int slot = dlg.show();
    if(slot >= 0)
        FreezeUnfreezeSlot(slot, freeze);
}

void GetSlotFilename(int slot, char filename[_MAX_PATH + 1])
{
    char ext[_MAX_EXT + 1];

    // Linked instances on one ROM resolve to the same path. Tagged by
    // player index rather than bind role: the role is re-decided on every
    // reconnect, which would swap the files between sessions.
    char tag[8] = "";
    if (S9xSGBLinkIsConnected())
        snprintf(tag, sizeof(tag), "_p%u", (unsigned)Settings.GBLinkPlayerIndex);

    if(slot == -1)
        snprintf(ext, _MAX_EXT, "%s.oops", tag);
    else
        snprintf(ext, _MAX_EXT, "%s.%03d", tag, slot);
    strcpy(filename, S9xGetFilename(ext, SNAPSHOT_DIR).c_str());
}

void FreezeUnfreezeSlot(int slot, bool8 freeze)
{
    char filename[_MAX_PATH + 1];
    GetSlotFilename(slot, filename);

    // A linked session is one save: loading part of it would leave the
    // games at different moments and desync immediately. Relayed only after
    // this side commits, so a cancelled confirm cannot half-apply it. The
    // oops slot is an emergency dump of this instance alone.
    const bool done = FreezeUnfreeze(filename, freeze);

    if (done && !GBLinkStateRelaying && slot != -1 && S9xSGBLinkIsConnected())
        GBLinkPostToPartner(WM_GBLINK_FREEZE,
                            MAKEWPARAM(slot, freeze ? 1 : 0),
                            (LPARAM)GetCurrentProcessId());
}

bool FreezeUnfreeze (const char *filename, bool8 freeze)
{
#ifdef NETPLAY_SUPPORT
    if (!freeze && Settings.NetPlay && !Settings.NetPlayServer)
    {
        S9xMessage (S9X_INFO, S9X_NETPLAY_NOT_SERVER,
			"Only the server is allowed to load freeze files.");
        return false;
    }
#endif

    if(Settings.StopEmulation)
        return false;

	// Not while matching the paired instance: nobody asked for it on this
	// window, and a modal prompt here would strand the other half.
	if (GUI.ConfirmSaveLoad && !GBLinkStateRelaying)
	{
		std::string msg, title;
		if (freeze)
		{
			msg = "Are you sure you want to SAVE to\n";
			title = "Confirm SAVE";
		}
		else
		{
			msg = "Are you sure you want to LOAD from\n";
			title = "Confirm LOAD";
		}
		msg += filename;
		int res = MessageBox(GUI.hWnd, _tFromChar(msg.c_str()), _tFromChar(title.c_str()), MB_YESNO | MB_ICONQUESTION);
		if (res != IDYES)
			return false;
	}

    S9xSetPause (PAUSE_FREEZE_FILE);

    if (freeze)
	{
        S9xFreezeGame (filename);
#ifdef RETROACHIEVEMENTS_SUPPORT
		RA_OnSaveState(filename);
#endif
	}
    else
    {
#ifdef RETROACHIEVEMENTS_SUPPORT
		if (!RA_WarnDisableHardcore("Loading save states"))
		{
			S9xClearPause(PAUSE_FREEZE_FILE);
			return false;
		}
#endif

        if (S9xUnfreezeGame (filename))
        {
            // A link session's players came back with it (S9xSGBSplitLoadSeatStates).
            if (S9xSGBSplitActive ())
                WinGBSeatsRetitle ();
#ifdef NETPLAY_SUPPORT
            S9xNPServerQueueSendingFreezeFile (filename);
#endif
#ifdef RETROACHIEVEMENTS_SUPPORT
			RA_OnLoadState(filename);
#endif
        }

		// fix next frame advance after loading non-skipping state from a skipping state
			skipNextFrameStop = true;
    }

    S9xClearPause (PAUSE_FREEZE_FILE);
    return true;
}

bool UnfreezeScreenshotSlot(int slot, uint16 **image_buffer, int &width, int &height)
{
    char filename[_MAX_PATH + 1];
    GetSlotFilename(slot, filename);

    // Linked: the whole table's picture, which loads every player.
    if (S9xSGBSplitActive () && S9xSGBSplitStatePreview (filename, image_buffer, &width, &height))
        return true;
    return S9xUnfreezeScreenshot(filename, image_buffer, width, height);
}

void CheckDirectoryIsWritable (const char *filename)
{
    FILE *fs = fopen (filename, "w+");

    if (fs == NULL)
	MessageBox (GUI.hWnd, _L(TEXT("The folder where SuperSnes9x saves emulated save RAM files and\ngame save positions (freeze files) is currently set to a\nread-only folder.\n\nIf you do not change the game save folder, SuperSnes9x will be\nunable to save your progress in this game. Change the folder\nfrom the Settings Dialog available from the Options menu.\n\nThe default save folder is called Saves, if no value is set.\n")),
							 _L(TEXT("SuperSnes9x: Unable to save file warning")),
							 MB_OK | MB_ICONINFORMATION);
    else
    {
        fclose (fs);
        remove (filename);
    }
}

// Acid Tests drives the vendored GB Emulator Shootout, which ships as a
// separate download, so Tools > Tests (and the separator over it) comes
// and goes with it. The popup is kept once found: RemoveMenu detaches
// without destroying, so it can go back, at the end of Tools, if the user
// unpacks the pack without restarting.
//
// Called at menu build time as well as from CheckMenuStates, so a missing
// pack never shows the entry.
static void UpdateTestsMenu ()
{
	if (!GUI.hMenu) return;

	static HMENU s_tests_menu = NULL, s_tools_menu = NULL;
	static TCHAR s_tests_text[64] = { 0 };
	if (!s_tests_menu)
	{
		HMENU tests = NULL;
		int   item  = 0;
		if (!FindMenuItemParentPos(GUI.hMenu, ID_TESTS_ACIDTESTS, &tests, &item) || !tests)
			return;
		HMENU tools = NULL;   // the menu that holds it
		if (!FindMenuItemParentPos(GUI.hMenu, ID_TOOLS_WINDOW, &tools, &item) || !tools)
			return;
		for (int i = 0; i < GetMenuItemCount(tools); i++)
		{
			if (GetSubMenu(tools, i) != tests)
				continue;
			MENUITEMINFO cap = {};
			cap.cbSize     = sizeof(cap);
			cap.fMask      = MIIM_STRING;
			cap.dwTypeData = s_tests_text;
			cap.cch        = _countof(s_tests_text) - 1;
			GetMenuItemInfo(tools, (UINT)i, TRUE, &cap);
			s_tests_menu = tests;
			s_tools_menu = tools;
		}
		if (!s_tests_menu) return;
	}

	int at = -1;   // where it sits now
	for (int i = 0; i < GetMenuItemCount(s_tools_menu); i++)
		if (GetSubMenu(s_tools_menu, i) == s_tests_menu) at = i;

	const bool have_acid  = WinAcidTestsAvailable();
	const bool have_gbt   = WinGambatteTestsAvailable();
	// The entry only shows when a pack is near the exe; each test needs its own.
	EnableMenuItem(s_tests_menu, ID_TESTS_ACIDTESTS,
	               MF_BYCOMMAND | (have_acid  ? MF_ENABLED : MF_GRAYED));
	EnableMenuItem(s_tests_menu, ID_TESTS_GAMBATTE,
	               MF_BYCOMMAND | (have_gbt   ? MF_ENABLED : MF_GRAYED));
	const bool have_any = have_acid || have_gbt;
	if (have_any && at < 0)
	{
		AppendMenu(s_tools_menu, MF_SEPARATOR, 0, NULL);
		MENUITEMINFO ins = {};
		ins.cbSize     = sizeof(ins);
		ins.fMask      = MIIM_STRING | MIIM_SUBMENU | MIIM_FTYPE;
		ins.fType      = MFT_STRING;
		ins.hSubMenu   = s_tests_menu;
		ins.dwTypeData = s_tests_text;
		ins.cch        = (UINT)_tcslen(s_tests_text);
		InsertMenuItem(s_tools_menu, (UINT)GetMenuItemCount(s_tools_menu), TRUE, &ins);
		if (LocaleIsTranslated())
			LocalizeMenu(s_tools_menu);
	}
	else if (!have_any && at >= 0)
	{
		RemoveMenu(s_tools_menu, (UINT)at, MF_BYPOSITION);
		if (at > 0 && (GetMenuState(s_tools_menu, (UINT)(at - 1), MF_BYPOSITION) & MF_SEPARATOR))
			DeleteMenu(s_tools_menu, (UINT)(at - 1), MF_BYPOSITION);
	}
}

// Emulation menu entries that depend on what is loaded: each is on the menu
// only while its hardware runs. They follow Game Boy Link, Game Boy Model and
// Real Time Clock, which also come and go, so the group's slot is counted from them.
static void UpdateHardwarePopups ()
{
	// Resource order; `has` is a command inside the popup, 0 for the separator.
	struct Entry { UINT has; const TCHAR *text; UINT id; HMENU sub; bool shown; };
	static Entry s_entries[] = {
		{ ID_NSS_COIN1,              TEXT("&Nintendo Super System") },
		{ ID_SFCBOX_COIN,            TEXT("Super &Famicom Box") },
		{ ID_SUPERDISC_INSERT,       TEXT("Super &Disc") },
		{ 0,                         NULL },
		{ ID_EMULATION_RUNAHEAD_OFF, TEXT("Run &Ahead") },
		{ 0,                         NULL },
		{ ID_DEBUG_SHOW_BG1,         TEXT("&S-PPU") },
		{ ID_DEBUG_GB_SHOW_BG,       TEXT("&GB-PPU") },
	};
	static HMENU s_parent = NULL;
	static int   s_first  = 0;   // NSS's slot while Game Boy Link, Game Boy Model and RTC are hidden

	MENUITEMINFO probe = {};
	probe.cbSize = sizeof(probe);
	probe.fMask  = MIIM_ID;
	auto above = [&probe](HMENU m) {
		return (GetMenuItemInfo(m, ID_EMULATION_GB_LINK, FALSE, &probe) ? 1 : 0) +
		       (GetMenuItemInfo(m, ID_EMULATION_BIOS,    FALSE, &probe) ? 1 : 0) +
		       (GetMenuItemInfo(m, ID_EMULATION_GB_RTC,  FALSE, &probe) ? 1 : 0);
	};

	if (!s_parent)
	{
		HMENU parent = NULL;
		int   pos    = 0;
		if (!GUI.hMenu || !FindMenuItemParentPos(GUI.hMenu, ID_EMULATION_NSS, &parent, &pos))
			return;
		s_first = pos - above(parent);
		for (Entry &e : s_entries)
		{
			MENUITEMINFO item = {};
			item.cbSize = sizeof(item);
			item.fMask  = MIIM_ID | MIIM_FTYPE | MIIM_SUBMENU;
			// Leave the menu alone if the resource no longer matches the table.
			if (!GetMenuItemInfo(parent, pos++, TRUE, &item) ||
			    (e.has ? !item.hSubMenu || GetMenuState(item.hSubMenu, e.has, MF_BYCOMMAND) == (UINT)-1
			           : !(item.fType & MFT_SEPARATOR)))
				return;
			e.id    = item.wID;
			e.sub   = item.hSubMenu;
			e.shown = true;
		}
		s_parent = parent;
	}

	// A cart whose BIOS is missing is mapped but cannot run: no ROM.
	const bool rom  = !Settings.StopEmulation && !S9xBiosMissing();
	const bool gb   = rom && (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive);
	// SGB BIOS mode runs the real S-PPU too, so an SGB game gets both.
	const bool snes = rom && (!Settings.SuperGameBoy || Settings.SGB_BIOSModeActive);
	// Run Ahead's own divider only under a hardware popup: with none, the one
	// below Hard Reset already sits above it.
	const bool hw = above(s_parent) > 0 || NSS.Active || SFCBox.Active || Settings.SuperDisc;
	const bool want[] = { NSS.Active != 0, SFCBox.Active != 0, Settings.SuperDisc != 0,
	                      hw, true, snes || gb, snes, gb };

	int  pos     = s_first + above(s_parent);
	bool changed = false;
	for (size_t i = 0; i < _countof(s_entries); i++)
	{
		Entry &e = s_entries[i];
		if (want[i] && !e.shown)
		{
			MENUITEMINFO ins = {};
			ins.cbSize = sizeof(ins);
			if (e.has)
			{
				ins.fMask      = MIIM_STRING | MIIM_SUBMENU | MIIM_ID | MIIM_FTYPE;
				ins.fType      = MFT_STRING;
				ins.wID        = e.id;
				ins.hSubMenu   = e.sub;
				ins.dwTypeData = (LPTSTR) e.text;
				ins.cch        = (UINT)_tcslen(e.text);
			}
			else
			{
				ins.fMask = MIIM_FTYPE;
				ins.fType = MFT_SEPARATOR;
			}
			InsertMenuItem(s_parent, pos, TRUE, &ins);
			changed = true;
		}
		else if (!want[i] && e.shown)
		{
			RemoveMenu(s_parent, pos, MF_BYPOSITION);
			changed = true;
		}
		e.shown = want[i];
		if (e.shown)
			pos++;
	}
	if (changed && LocaleIsTranslated())
		LocalizeMenu(s_parent);
}

// Each switch is named for what the cartridge in play does with it, in its
// current position, so both switches of a pair read as the one setting.
// CheckMenuItem leaves the highlight alone, which the in-place toggle needs.
static void RefreshNSSDipItems ()
{
	TCHAR text[128];
	MENUITEMINFO txt = {};
	txt.cbSize     = sizeof(txt);
	txt.fMask      = MIIM_STRING;
	txt.dwTypeData = text;

	for (int sw = 0; sw < 8; sw++)
	{
		const char *label = S9xNSSDipSwitchLabel(sw);
		if (label && *label)
			_sntprintf_s(text, _countof(text), _TRUNCATE, _L(TEXT("Switch &%d - %hs")), sw + 1, label);
		else
			_sntprintf_s(text, _countof(text), _TRUNCATE, _L(TEXT("Switch &%d")), sw + 1);
		SetMenuItemInfo(GUI.hMenu, ID_NSS_DIP0 + sw, FALSE, &txt);
		CheckMenuItem(GUI.hMenu, ID_NSS_DIP0 + sw,
		              MF_BYCOMMAND | ((Settings.NSSDipSwitches & (1 << sw)) ? MF_CHECKED : MF_UNCHECKED));
	}
}

// The cartridge DIP block the game reads at $4100.
static void NSSToggleDip (int sw)
{
	Settings.NSSDipSwitches ^= (uint32) (1 << sw);
	NSS.DipSwitches = (uint8) Settings.NSSDipSwitches;
}

// The DIP switches flip in place: while a menu is open, a click or Enter on
// one toggles it and is swallowed, so its popup stays up for the next one.
static HHOOK s_dipMenuHook = NULL;

static BOOL CALLBACK RepaintDipPopup (HWND hwnd, LPARAM lp)
{
	TCHAR cls[16];
	if (GetClassName(hwnd, cls, 16) && !_tcscmp(cls, TEXT("#32768")) &&
	    (HMENU) SendMessage(hwnd, MN_GETHMENU, 0, 0) == (HMENU) lp)
		InvalidateRect(hwnd, NULL, TRUE);
	return TRUE;
}

static LRESULT CALLBACK DipMenuFilter (int code, WPARAM wp, LPARAM lp)
{
	const MSG	*m = (const MSG *) lp;
	HMENU		sub = NULL;
	int			pos = 0;

	if (code == MSGF_MENU && NSS.Active &&
	    (m->message == WM_LBUTTONUP || (m->message == WM_KEYDOWN && m->wParam == VK_RETURN)) &&
	    FindMenuItemParentPos(GUI.hMenu, ID_NSS_DIP0, &sub, &pos))
	{
		// The item under the pointer, not the last one hovered, so a
		// release off the popup never flips anything.
		int	idx = -1;
		if (m->message == WM_LBUTTONUP)
			idx = MenuItemFromPoint(NULL, sub, m->pt);
		else
			for (int i = 0; i < GetMenuItemCount(sub); i++)
				if (GetMenuState(sub, i, MF_BYPOSITION) & MF_HILITE)
					idx = i;

		const UINT	id = (idx >= 0) ? GetMenuItemID(sub, idx) : 0;
		if (id >= ID_NSS_DIP0 && id < ID_NSS_DIP0 + 8 &&
		    !(GetMenuState(sub, idx, MF_BYPOSITION) & (MF_GRAYED | MF_DISABLED)))
		{
			NSSToggleDip(id - ID_NSS_DIP0);
			RefreshNSSDipItems();
			EnumThreadWindows(GetCurrentThreadId(), RepaintDipPopup, (LPARAM) sub);
			return 1;
		}
	}
	return CallNextHookEx(s_dipMenuHook, code, wp, lp);
}

static void HookDipMenu (bool on)
{
	if (on && !s_dipMenuHook)
		s_dipMenuHook = SetWindowsHookEx(WH_MSGFILTER, DipMenuFilter, NULL, GetCurrentThreadId());
	else if (!on && s_dipMenuHook)
	{
		UnhookWindowsHookEx(s_dipMenuHook);
		s_dipMenuHook = NULL;
	}
}

// Every copy of the Backdrop radio group under `menu`: `on` checked, the rest not.
static void MenuCheckBackdrop (HMENU menu, UINT on)
{
	for (int i = 0, n = GetMenuItemCount (menu); i < n; i++)
	{
		if (HMENU sub = GetSubMenu (menu, i))
		{
			MenuCheckBackdrop (sub, on);
			continue;
		}
		const UINT id = GetMenuItemID (menu, i);
		if (id >= ID_DEBUG_BACKDROP_OFF && id <= ID_DEBUG_BACKDROP_CHECKER)
			CheckMenuItem (menu, i, MF_BYPOSITION | (id == on ? MF_CHECKED : MF_UNCHECKED));
	}
}

// Show or hide a whole submenu, the way the BIOS one below does inline.
// Placement is `offset` items after anchor_id, which never comes and goes,
// because an absolute index drifts as the popups around it do.
static void SetSubMenuVisible (UINT id, const TCHAR *label, UINT anchor_id, int offset,
                               bool visible, HMENU *cached, HMENU *parent)
{
	if (!*cached)
	{
		const int top_n = GetMenuItemCount (GUI.hMenu);
		for (int t = 0; t < top_n && !*cached; t++)
		{
			HMENU sub = GetSubMenu (GUI.hMenu, t);
			if (!sub) continue;
			const int sub_n = GetMenuItemCount (sub);
			for (int j = 0; j < sub_n; j++)
			{
				MENUITEMINFO probe = {};
				probe.cbSize = sizeof(probe);
				probe.fMask  = MIIM_ID | MIIM_SUBMENU;
				if (GetMenuItemInfo (sub, j, TRUE, &probe) &&
				    probe.wID == id && probe.hSubMenu)
				{
					*cached = probe.hSubMenu;
					*parent = sub;
					break;
				}
			}
		}
	}
	if (!*cached || !*parent) return;

	MENUITEMINFO present = {};
	present.cbSize = sizeof(present);
	present.fMask  = MIIM_ID;
	const bool in_menu = GetMenuItemInfo (*parent, id, FALSE, &present) != FALSE;

	if (visible && !in_menu)
	{
		MENUITEMINFO ins = {};
		ins.cbSize     = sizeof(ins);
		ins.fMask      = MIIM_STRING | MIIM_SUBMENU | MIIM_ID | MIIM_FTYPE;
		ins.fType      = MFT_STRING;
		ins.wID        = id;
		ins.hSubMenu   = *cached;
		ins.dwTypeData = (LPTSTR)label;
		ins.cch        = (UINT)_tcslen (label);

		int at = -1;
		const int n = GetMenuItemCount (*parent);
		for (int j = 0; j < n && at < 0; j++)
			if (GetMenuItemID (*parent, j) == anchor_id) at = j;
		if (at < 0) return;
		InsertMenuItem (*parent, (UINT)(at + offset), TRUE, &ins);
		if (LocaleIsTranslated ()) LocalizeMenu (*parent);
		DrawMenuBar (GUI.hWnd);
	}
	else if (!visible && in_menu)
	{
		RemoveMenu (*parent, id, MF_BYCOMMAND);
		DrawMenuBar (GUI.hWnd);
	}
}

// GB KISS LINK: the PC's infrared modem facing player 1's cart. Files come
// from the BIOS folder's GB_KISS_LINK (GBF, Nectaris) when it is there.
static std::string s_kisslink_name;      // the file being sent, for the OSD
static std::string s_kisslink_save;      // where a received map goes
static unsigned    s_kisslink_saved = 0; // the job whose map was written

static void KissLinkDialogDir (TCHAR *dir, const TCHAR *sub)
{
	TCHAR d[MAX_PATH];
	_sntprintf (d, MAX_PATH, TEXT("%s\\GB_KISS_LINK\\%s"), S9xGetDirectoryT (BIOS_DIR), sub);
	d[MAX_PATH - 1] = 0;
	if (!_tfullpath (dir, d, MAX_PATH)) dir[0] = 0;
	const DWORD a = dir[0] ? GetFileAttributes (dir) : INVALID_FILE_ATTRIBUTES;
	if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY)) dir[0] = 0;
}

static void WinKissLinkSend (bool map)
{
	TCHAR file[MAX_PATH] = TEXT(""), dir[MAX_PATH];
	KissLinkDialogDir (dir, map ? TEXT("Nectaris") : TEXT("GBF"));
	OPENFILENAME ofn = {};
	ofn.lStructSize     = sizeof(ofn);
	ofn.hwndOwner       = GUI.hWnd;
	ofn.lpstrFilter     = map ? TEXT("Nectaris maps (*.nmd;*.nec)\0*.nmd;*.nec\0All Files (*.*)\0*.*\0\0")
	                          : TEXT("GB KISS files (*.gbf)\0*.gbf\0All Files (*.*)\0*.*\0\0");
	ofn.lpstrFile       = file;
	ofn.nMaxFile        = MAX_PATH;
	ofn.lpstrInitialDir = dir[0] ? dir : NULL;
	ofn.lpstrTitle      = map ? TEXT("GB KISS LINK - send a Nectaris GB map") : TEXT("GB KISS LINK - send a file");
	ofn.Flags           = OFN_HIDEREADONLY | OFN_FILEMUSTEXIST;
	RestoreGUIDisplay ();
	const bool picked = GetOpenFileName (&ofn) != 0;
	RestoreSNESDisplay ();
	if (!picked) return;

	const std::string path = (const char *) _tToChar (file);
	std::vector<uint8> data;
	if (FILE *fp = fopen (path.c_str (), "rb"))
	{
		uint8 buf[4096];
		size_t n;
		while ((n = fread (buf, 1, sizeof buf, fp)) > 0) data.insert (data.end (), buf, buf + n);
		fclose (fp);
	}
	const char *err = NULL;
	if (!S9xSGBKissLinkStart (map ? S9X_KISSLINK_SEND_MAP : S9X_KISSLINK_SEND_FILE, data.data (), data.size (), &err))
	{
		MessageBox (GUI.hWnd, _tFromChar (err ? err : "The GB KISS LINK could not start."),
		            TEXT("GB KISS LINK"), MB_OK | MB_ICONWARNING);
		return;
	}
	const size_t slash = path.find_last_of ("\\/");
	s_kisslink_name = (slash == std::string::npos) ? path : path.substr (slash + 1);
}

static void WinKissLinkReceiveMap ()
{
	TCHAR file[MAX_PATH] = TEXT("Nectaris map.nec"), dir[MAX_PATH];
	KissLinkDialogDir (dir, TEXT("Nectaris"));
	OPENFILENAME ofn = {};
	ofn.lStructSize     = sizeof(ofn);
	ofn.hwndOwner       = GUI.hWnd;
	ofn.lpstrFilter     = TEXT("Nectaris GB maps (*.nec)\0*.nec\0\0");
	ofn.lpstrDefExt     = TEXT("nec");
	ofn.lpstrFile       = file;
	ofn.nMaxFile        = MAX_PATH;
	ofn.lpstrInitialDir = dir[0] ? dir : NULL;
	ofn.lpstrTitle      = TEXT("GB KISS LINK - save the map Nectaris GB sends");
	ofn.Flags           = OFN_HIDEREADONLY | OFN_OVERWRITEPROMPT;
	RestoreGUIDisplay ();
	const bool picked = GetSaveFileName (&ofn) != 0;
	RestoreSNESDisplay ();
	if (!picked) return;

	const char *err = NULL;
	if (!S9xSGBKissLinkStart (S9X_KISSLINK_RECEIVE_MAP, NULL, 0, &err))
	{
		MessageBox (GUI.hWnd, _tFromChar (err ? err : "The GB KISS LINK could not start."),
		            TEXT("GB KISS LINK"), MB_OK | MB_ICONWARNING);
		return;
	}
	s_kisslink_save = (const char *) _tToChar (file);
	const size_t slash = s_kisslink_save.find_last_of ("\\/");
	s_kisslink_name = (slash == std::string::npos) ? s_kisslink_save : s_kisslink_save.substr (slash + 1);
}

// Once per shown frame: the job's progress on the OSD, a received map to disk.
static void WinKissLinkPoll ()
{
	static unsigned last_serial = 0;
	static int last_status = -1, last_step = -1, waiting_frames = 0;
	int kind = 0, percent = 0;
	unsigned serial = 0;
	const char *err = NULL;
	const int status = S9xSGBKissLinkStatus (&kind, &percent, &serial, &err);
	if (!serial) return;
	const int step = (status == S9X_KISSLINK_BUSY) ? percent / 5 : -1;
	const bool waiting = status == S9X_KISSLINK_WAITING && ++waiting_frames % 180 == 0;
	if (serial == last_serial && status == last_status && step == last_step && !waiting) return;
	if (serial != last_serial || status != last_status) waiting_frames = 0;
	last_serial = serial;
	last_status = status;
	last_step   = step;

	char msg[256];
	const char *name = s_kisslink_name.c_str ();
	switch (status)
	{
	case S9X_KISSLINK_WAITING:
		snprintf (msg, sizeof msg, "GB KISS LINK: waiting - %s",
		          kind == S9X_KISSLINK_SEND_FILE ? "pick a slot in the GB KISS menu and Receive"
		        : kind == S9X_KISSLINK_SEND_MAP  ? "choose \"receive from PC\" in Nectaris GB's GB KISS menu"
		                                         : "choose \"send to PC\" in Nectaris GB's GB KISS menu");
		break;
	case S9X_KISSLINK_BUSY:
		snprintf (msg, sizeof msg, "GB KISS LINK: %s %s - %d%%",
		          kind == S9X_KISSLINK_RECEIVE_MAP ? "receiving" : "sending", name, percent);
		break;
	case S9X_KISSLINK_DONE:
		if (kind == S9X_KISSLINK_RECEIVE_MAP && s_kisslink_saved != serial)
		{
			uint8 rec[S9X_KISSLINK_MAP_BYTES];
			FILE *fp = NULL;
			if (S9xSGBKissLinkReceivedMap (rec) && (fp = fopen (s_kisslink_save.c_str (), "wb")) != NULL)
			{
				fwrite (rec, 1, sizeof rec, fp);
				fclose (fp);
				s_kisslink_saved = serial;
				snprintf (msg, sizeof msg, "GB KISS LINK: map saved to %s", name);
			}
			else
				snprintf (msg, sizeof msg, "GB KISS LINK: could not write %s", name);
		}
		else if (kind == S9X_KISSLINK_RECEIVE_MAP)
			snprintf (msg, sizeof msg, "GB KISS LINK: map saved to %s", name);
		else
			snprintf (msg, sizeof msg, "GB KISS LINK: %s sent", name);
		break;
	case S9X_KISSLINK_FAILED:
		snprintf (msg, sizeof msg, "GB KISS LINK: failed - %s", err ? err : "cancelled");
		break;
	default:
		return;
	}
	S9xSetInfoString (msg);
}

// Input > Barcodes: a Game Boy reader plugs into player 1's link port, so it
// needs one free.
static bool WinBarcodePortFree (S9xBarcodeReader reader)
{
	const char *busy = S9xBarcodeReaderPortBusy (reader);
	if (!busy)
		return true;
	char msg[192];
	snprintf (msg, sizeof (msg), "%s: %s%s", S9xBarcodeReaderName (reader), busy,
	          S9xSGBBarcodeBoyHasPort () ? "" : " - pick Super Game Boy 2 in Emulation > Game Boy Model");
	S9xSetInfoString (msg);
	return false;
}

// Game Boy Link > Infra-Red for a game in Game Boy Color mode (never under a Super
// Game Boy), GB KISS for a Hudson IR cart and GB KISS LINK for one with the GB
// KISS menu (its map items for Nectaris GB): above Reset on Link, own separator.
static void GBLinkSyncIrItems (HMENU link)
{
	if (!link) return;
	static HMENU kiss_link = NULL;
	static HMENU mobile    = NULL;
	static int   kiss_kind = 0;
	static const UINT   ids[4]    = { ID_EMULATION_GB_LINK_IR, ID_EMULATION_GB_LINK_KISS, ID_EMULATION_GB_KISSLINK, ID_EMULATION_GB_MOBILE };
	static const TCHAR *labels[4] = { TEXT("&Infra-Red"), TEXT("GB &Kiss"), TEXT("GB Kiss &Link"), TEXT("&Mobile Adapter GB") };
	const int  kind    = S9xSGBCartHasKissMenu () ? (S9xSGBCartIsNectaris () ? 2 : 1) : 0;
	const bool cgb     = S9xSGBIsCgb () && !Settings.SGB_BIOSModeActive;
	const bool want[4] = { cgb, S9xSGBCartHasGbKiss (), kind != 0, cgb };
	if (!mobile)
	{
		mobile = CreatePopupMenu ();
		AppendMenu (mobile, MF_STRING, ID_EMULATION_GB_MOBILE_CONNECT, TEXT("&Connect"));
		AppendMenu (mobile, MF_STRING, ID_EMULATION_GB_MOBILE_FOLDER, TEXT("Open &Server Folder"));
		if (LocaleIsTranslated ()) LocalizeMenu (mobile);
	}
	if (kind && kind != kiss_kind)
	{
		if (!kiss_link) kiss_link = CreatePopupMenu ();
		while (GetMenuItemCount (kiss_link) > 0) DeleteMenu (kiss_link, 0, MF_BYPOSITION);
		AppendMenu (kiss_link, MF_STRING, ID_EMULATION_GB_KISSLINK_FILE, TEXT("Import &File (.gbf)..."));
		if (kind == 2)
		{
			AppendMenu (kiss_link, MF_STRING, ID_EMULATION_GB_KISSLINK_MAP, TEXT("Import Nectaris &Map (.nmd)..."));
			AppendMenu (kiss_link, MF_STRING, ID_EMULATION_GB_KISSLINK_RECV, TEXT("&Save Nectaris Map..."));
		}
		AppendMenu (kiss_link, MF_SEPARATOR, 0, NULL);
		AppendMenu (kiss_link, MF_STRING, ID_EMULATION_GB_KISSLINK_CANCEL, TEXT("&Cancel Transfer"));
		if (LocaleIsTranslated ()) LocalizeMenu (kiss_link);
		kiss_kind = kind;
	}
	bool same = true;
	for (int i = 0; i < 4; i++)
		same = same && (GetMenuState (link, ids[i], MF_BYCOMMAND) != (UINT)-1) == want[i];
	if (same) return;

	for (int i = 0; i < 4; i++) RemoveMenu (link, ids[i], MF_BYCOMMAND);
	RemoveMenu (link, ID_EMULATION_GB_LINK_IR_SEP, MF_BYCOMMAND);
	if (want[0] || want[1] || want[2] || want[3])
	{
		MENUITEMINFO ins = {};
		ins.cbSize = sizeof(ins);
		ins.fMask  = MIIM_ID | MIIM_FTYPE;
		ins.fType  = MFT_SEPARATOR;
		ins.wID    = ID_EMULATION_GB_LINK_IR_SEP;
		InsertMenuItem (link, ID_EMULATION_GB_LINK_RESET_ON_LINK, FALSE, &ins);
		for (int i = 0; i < 4; i++)
		{
			if (!want[i]) continue;
			ins.fMask      = MIIM_ID | MIIM_FTYPE | MIIM_STRING | (i >= 2 ? MIIM_SUBMENU : 0);
			ins.fType      = MFT_STRING;
			ins.wID        = ids[i];
			ins.hSubMenu   = (i == 2) ? kiss_link : (i == 3) ? mobile : NULL;
			ins.dwTypeData = (LPTSTR)labels[i];
			ins.cch        = (UINT)_tcslen (labels[i]);
			InsertMenuItem (link, ID_EMULATION_GB_LINK_IR_SEP, FALSE, &ins);
		}
		if (LocaleIsTranslated ()) LocalizeMenu (link);
	}
	DrawMenuBar (GUI.hWnd);
}

// The adapter's config memory and its built-in server's files live next to the
// executable: gbmobileadapter\config.bin and gbmobileadapter\server.
static std::string GBMobileFolder ()
{
	return S9xGetDirectory (DEFAULT_DIR) + SLASH_STR + "gbmobileadapter";
}

static void GBMobileConnect (bool on)
{
	const std::string dir = GBMobileFolder ();
	S9xSGBMobileSetPaths ((dir + SLASH_STR + "config.bin").c_str (), (dir + SLASH_STR + "server").c_str ());
	// It takes the link port from a card scanner, so the reader stays off.
	if (on) S9xBarcodeReaderConnect (false);
	S9xSGBMobileConnect (on);
	GBMobileAdapter = on;
}

static void GBMobileOpenFolder ()
{
	const std::string server = GBMobileFolder () + SLASH_STR + "server";
	Utf8ToWide path (server.c_str ());
	SHCreateDirectoryEx (NULL, (wchar_t *)path, NULL);
	ShellExecute (GUI.hWnd, TEXT("open"), (wchar_t *)path, NULL, NULL, SW_SHOWNORMAL);
}

static void CheckMenuStates ()
{
    MENUITEMINFO mii;
    unsigned int i;

    memset( &mii, 0, sizeof( mii));
    mii.cbSize = sizeof( mii);
    mii.fMask = MIIM_STATE;

	mii.fState = (GUI.FullScreen||GUI.EmulatedFullscreen) ? MFS_CHECKED : MFS_UNCHECKED;
    SetMenuItemInfo (GUI.hMenu, ID_WINDOW_FULLSCREEN, FALSE, &mii);

	mii.fState = S9xLuaScripts().empty() ? MFS_DISABLED : MFS_ENABLED;
	SetMenuItemInfo (GUI.hMenu, ID_FILE_LUA_STOP_ALL, FALSE, &mii);

	UpdateHardwarePopups();
	ToolWindows_UpdateMenu();

	// Super Famicom Box.
	for (int ksp = 0; ksp < 5; ksp++)
	{
		mii.fState = (sfcbox_keyswitch_map[ksp] == SFCBox.Keyswitch) ? MFS_CHECKED : MFS_UNCHECKED;
		SetMenuItemInfo(GUI.hMenu, ID_SFCBOX_KEYSWITCH0 + ksp, FALSE, &mii);
	}
	mii.fState = S9xSFCBoxPoweredOff() ? MFS_CHECKED : MFS_UNCHECKED;
	SetMenuItemInfo(GUI.hMenu, ID_SFCBOX_POWER_OFF, FALSE, &mii);
	mii.fState = Settings.SFCBoxOSDEnglish ? MFS_UNCHECKED : MFS_CHECKED;
	SetMenuItemInfo(GUI.hMenu, ID_SFCBOX_OSD_JAPANESE, FALSE, &mii);
	mii.fState = Settings.SFCBoxOSDEnglish ? MFS_CHECKED : MFS_UNCHECKED;
	SetMenuItemInfo(GUI.hMenu, ID_SFCBOX_OSD_ENGLISH, FALSE, &mii);
	mii.fState = Settings.SFCBoxOSDBackdrop ? MFS_CHECKED : MFS_UNCHECKED;
	SetMenuItemInfo(GUI.hMenu, ID_SFCBOX_OSD_BACKDROP, FALSE, &mii);
	mii.fState = S9xSFCBoxTVMode() ? MFS_CHECKED : MFS_UNCHECKED;	// the TV indicator
	SetMenuItemInfo(GUI.hMenu, ID_SFCBOX_TVGAME, FALSE, &mii);
	if (SFCBox.Active)
	{
		// A KROM file with one version only boots that one, and the choice follows it.
		const uint8 krom = S9xSFCBoxResolveKROMVersion();
		const uint8 have = S9xSFCBoxKROMVersions();
		mii.fState = (krom == 1 ? MFS_CHECKED : MFS_UNCHECKED) | ((have & 1) ? MFS_ENABLED : MFS_GRAYED);
		SetMenuItemInfo(GUI.hMenu, ID_SFCBOX_KROM_V1, FALSE, &mii);
		mii.fState = (krom == 2 ? MFS_CHECKED : MFS_UNCHECKED) | ((have & 2) ? MFS_ENABLED : MFS_GRAYED);
		SetMenuItemInfo(GUI.hMenu, ID_SFCBOX_KROM_V2, FALSE, &mii);
		// Each slot says what is in it.
		for (int slot = 0; slot < 2; slot++)
		{
			TCHAR text[160];
			if (SFCBox.SlotPresent[slot])
				_sntprintf(text, 160, _L(TEXT("Slot %d: Eject (%hs)")), slot + 1, S9xSFCBoxSlotName(slot));
			else
				_sntprintf(text, 160, _L(TEXT("Slot %d: Mount...")), slot + 1);
			text[159] = 0;
			MENUITEMINFO txt = {};
			txt.cbSize     = sizeof(txt);
			txt.fMask      = MIIM_STRING;
			txt.dwTypeData = text;
			SetMenuItemInfo(GUI.hMenu, ID_SFCBOX_SLOT0 + slot, FALSE, &txt);
		}
	}

	// Super Disc drive.
	{
		// One disc at a time: Insert waits for the tray to be emptied.
		EnableMenuItem(GUI.hMenu, ID_SUPERDISC_INSERT,
		               MF_BYCOMMAND | (S9xSuperDiscHasDisc() ? MF_GRAYED : MF_ENABLED));
		EnableMenuItem(GUI.hMenu, ID_SUPERDISC_EJECT,
		               MF_BYCOMMAND | (S9xSuperDiscHasDisc() ? MF_ENABLED : MF_GRAYED));
	}

	// Nintendo Super System front panel.
	{
		int pos = 0;
		TCHAR text[128];
		MENUITEMINFO txt = {};
		txt.cbSize     = sizeof(txt);
		txt.fMask      = MIIM_STRING;
		txt.dwTypeData = text;

		// Each switch is named for what the cartridge in play does with it,
		// in its current position, so both switches of a pair read as the
		// one setting they make. A board without the block greys the popup.
		const char *label0 = S9xNSSDipSwitchLabel(0);
		HMENU nss = NULL;
		if (FindMenuItemParentPos(GUI.hMenu, ID_NSS_DIPS, &nss, &pos))
		{
			lstrcpyn(text, label0 ? _L(TEXT("Cartridge &DIP Switches"))
			                      : _L(TEXT("Cartridge &DIP Switches (none on this board)")), _countof(text));
			SetMenuItemInfo(nss, pos, TRUE, &txt);
			EnableMenuItem(nss, pos, MF_BYPOSITION | (label0 ? MF_ENABLED : MF_GRAYED));
		}
		RefreshNSSDipItems();

		// Each socket says what is in it.
		for (int slot = 0; slot < 3; slot++)
		{
			if (S9xNSSSlotPresent(slot))
				_sntprintf_s(text, _countof(text), _TRUNCATE, _L(TEXT("Game &%d (%hs)")), slot + 1, S9xNSSSlotName(slot));
			else
				_sntprintf_s(text, _countof(text), _TRUNCATE, _L(TEXT("Game &%d")), slot + 1);

			// While a paid game is running the supervisor ignores the game
			// buttons, so the entries say so rather than looking broken.
			EnableMenuItem(GUI.hMenu, ID_NSS_GAME1 + slot,
			               MF_BYCOMMAND | (!S9xNSSGameRunning() ? MF_ENABLED : MF_GRAYED));

			SetMenuItemInfo(GUI.hMenu, ID_NSS_GAME1 + slot, FALSE, &txt);

			if (S9xNSSSlotPresent(slot))
				_sntprintf_s(text, _countof(text), _TRUNCATE, _L(TEXT("Slot %d: Eject (%hs)")), slot + 1, S9xNSSSlotName(slot));
			else
				_sntprintf_s(text, _countof(text), _TRUNCATE, _L(TEXT("Slot %d: Mount...")), slot + 1);
			SetMenuItemInfo(GUI.hMenu, ID_NSS_EJECT0 + slot, FALSE, &txt);

			// The cabinet keeps its last cartridge.
			EnableMenuItem(GUI.hMenu, ID_NSS_EJECT0 + slot,
			               MF_BYCOMMAND | ((!S9xNSSSlotPresent(slot) || S9xNSSCanEject(slot))
			                               ? MF_ENABLED : MF_GRAYED));
		}

		// Instructions and the paging keys only mean something to the paid
		// game that is playing, so they grey out on the menu.
		static const UINT game_only[] =
			{ ID_NSS_INSTRUCTIONS, ID_NSS_PAGEUP, ID_NSS_PAGEDOWN };
		for (int i = 0; i < 3; i++)
			EnableMenuItem(GUI.hMenu, game_only[i],
			               MF_BYCOMMAND | (S9xNSSGameRunning() ? MF_ENABLED : MF_GRAYED));
	}

	mii.fState = GUI.Stretch ? MFS_CHECKED : MFS_UNCHECKED;
    SetMenuItemInfo (GUI.hMenu, ID_WINDOW_STRETCH, FALSE, &mii);

	mii.fState = GUI.Stretch ? (GUI.AspectRatio ? MFS_CHECKED : MFS_UNCHECKED) : MFS_CHECKED|MFS_DISABLED;
    SetMenuItemInfo (GUI.hMenu, ID_WINDOW_ASPECTRATIO, FALSE, &mii);

	mii.fState = Settings.BilinearFilter ? MFS_CHECKED : MFS_UNCHECKED;
	if(!GUI.Stretch)
		mii.fState |= MFS_DISABLED;
    SetMenuItemInfo (GUI.hMenu, ID_WINDOW_BILINEAR, FALSE, &mii);

	{
		// Tick the Window Size the window currently has. Measured off the
		// client area rather than remembered, so dragging the frame to any
		// other size, or loading content whose picture is a different size,
		// simply leaves none ticked.
		unsigned int baseWidth, baseHeight;
		WinGetContentSize(&baseWidth, &baseHeight);
		RECT client;
		UINT current = 0;   // 0 = none of them
		if (!GUI.FullScreen && !GUI.EmulatedFullscreen &&
		    GetClientRect(GUI.hWnd, &client) && baseWidth && baseHeight)
		{
			const UINT w = client.right - client.left;
			const UINT h = client.bottom - client.top;
			if (w % baseWidth == 0 && h % baseHeight == 0 &&
			    w / baseWidth == h / baseHeight)
				current = w / baseWidth;
		}
		for (UINT f = 1; f <= WINDOW_SIZE_FACTORS; f++)
		{
			mii.fState = (f == current) ? MFS_CHECKED : MFS_UNCHECKED;
			SetMenuItemInfo(GUI.hMenu, ID_WINDOW_SIZE_1X + f - 1, FALSE, &mii);
		}
	}

	mii.fState = Settings.DisplayFrameRate ? MFS_CHECKED : MFS_UNCHECKED;
    SetMenuItemInfo (GUI.hMenu, ID_VIDEO_SHOWFRAMERATE, FALSE, &mii);

	mii.fState = Settings.DisplayFrameNumber ? MFS_CHECKED : MFS_UNCHECKED;
    SetMenuItemInfo (GUI.hMenu, ID_VIDEO_SHOWFRAMENUMBER, FALSE, &mii);

	mii.fState = Settings.DisplayPressedKeys ? MFS_CHECKED : MFS_UNCHECKED;
    SetMenuItemInfo (GUI.hMenu, ID_VIDEO_SHOWINPUT, FALSE, &mii);

	// These hotkeys can be rebound, so their names are filled in here.
	auto withHotkey = [](UINT id, const TCHAR *label, const SCustomKey &hk) {
		char key[128];
		TranslateHotkey(hk.key, hk.modifiers, key);
		std::wstring text = _L(label);
		if (*key)
			text += std::wstring(L"\t") + (wchar_t *)Utf8ToWide(key);
		MENUITEMINFO ti = { sizeof(ti) };
		ti.fMask = MIIM_STRING;
		ti.dwTypeData = (LPTSTR)text.c_str();
		SetMenuItemInfo (GUI.hMenu, id, FALSE, &ti);
	};
	withHotkey(ID_VIDEO_SHOWINPUT, TEXT("Show &Input"), CustomKeys.ShowPressed);
	withHotkey(ID_VIDEO_3DVIEW, TEXT("&Enable"), CustomKeys.View3D);
	withHotkey(ID_VIDEO_3D_OSD, TEXT("Toggle &Backgrounds OSD"), CustomKeys.View3DOSD);
	withHotkey(ID_VIDEO_3D_RESET, TEXT("&Reset View"), CustomKeys.View3DReset);

	mii.fState = Win3DView() ? MFS_CHECKED : MFS_UNCHECKED;
	SetMenuItemInfo (GUI.hMenu, ID_VIDEO_3DVIEW, FALSE, &mii);
	mii.fState = (Win3DView() ? MFS_ENABLED : MFS_GRAYED) | (Win3DViewFrames() ? MFS_CHECKED : MFS_UNCHECKED);
	SetMenuItemInfo (GUI.hMenu, ID_VIDEO_3D_OSD, FALSE, &mii);
	mii.fState = Win3DView() ? MFS_ENABLED : MFS_GRAYED;
	SetMenuItemInfo (GUI.hMenu, ID_VIDEO_3D_RESET, FALSE, &mii);
	mii.fState = (Win3DView() ? MFS_ENABLED : MFS_GRAYED) | (Win3DViewDepth() ? MFS_CHECKED : MFS_UNCHECKED);
	SetMenuItemInfo (GUI.hMenu, ID_VIDEO_3D_DEPTH, FALSE, &mii);
	mii.fState = (Win3DView() ? MFS_ENABLED : MFS_GRAYED) | (Win3DViewSmooth() ? MFS_CHECKED : MFS_UNCHECKED);
	SetMenuItemInfo (GUI.hMenu, ID_VIDEO_3D_SMOOTH, FALSE, &mii);
	mii.fState = (Win3DView() ? MFS_ENABLED : MFS_GRAYED) | (Win3DViewAntiAlias() ? MFS_CHECKED : MFS_UNCHECKED);
	SetMenuItemInfo (GUI.hMenu, ID_VIDEO_3D_AA, FALSE, &mii);
	for (UINT id = ID_VIDEO_3D_SHADOWS; id <= ID_VIDEO_3D_EXPORT; id++)   // the rest: greyed with 3D off
	{
		bool on = false;
		if (Switch3D (id))
			on = Win3DSwitch (Switch3D (id));
		else if (Shape3DItem (id))
			on = Win3DShape () == (int) (id - ID_VIDEO_3D_SHAPE_FIRST);
		else if (Stereo3DItem (id))
			on = Win3DStereo () == (int) (id - ID_VIDEO_3D_STEREO_FIRST);
		const bool needsGame = id == ID_VIDEO_3D_CLEARPAINT || id == ID_VIDEO_3D_SAVEGIF || id == ID_VIDEO_3D_EXPORT;
		mii.fState = (Win3DView () && !(needsGame && Settings.StopEmulation) ? MFS_ENABLED : MFS_GRAYED) |
		             (on ? MFS_CHECKED : MFS_UNCHECKED);
		SetMenuItemInfo (GUI.hMenu, id, FALSE, &mii);
	}
	CheckMenuRadioItem (GUI.hMenu, ID_VIDEO_3D_SHAPE_FIRST, ID_VIDEO_3D_SHAPE_FIRST + layer3d::kShapeCount - 1,   // bullets
	                    ID_VIDEO_3D_SHAPE_FIRST + Win3DShape (), MF_BYCOMMAND);
	CheckMenuRadioItem (GUI.hMenu, ID_VIDEO_3D_STEREO_FIRST, ID_VIDEO_3D_STEREO_FIRST + layer3d::kStereoCount - 1,
	                    ID_VIDEO_3D_STEREO_FIRST + Win3DStereo (), MF_BYCOMMAND);
	if (s_3d_hmenu)   // Shape, Stereo 3D and Motion themselves, greyed with 3D off
		for (int i = 0; i < GetMenuItemCount (s_3d_hmenu); i++)
		{
			const HMENU sub = GetSubMenu (s_3d_hmenu, i);
			if (sub && (sub == s_3dshape_hmenu || sub == s_3dstereo_hmenu || sub == s_3dmotion_hmenu))
				EnableMenuItem (s_3d_hmenu, i, MF_BYPOSITION | (Win3DView () ? MF_ENABLED : MF_GRAYED));
		}

	mii.fState = (Settings.Paused && !Settings.StopEmulation) ? MFS_CHECKED : MFS_UNCHECKED;
    SetMenuItemInfo (GUI.hMenu, ID_FILE_PAUSE, FALSE, &mii);

	mii.fState = (GUI.InactivePause) ? MFS_CHECKED : MFS_UNCHECKED;
    SetMenuItemInfo (GUI.hMenu, ID_EMULATION_PAUSEWHENINACTIVE, FALSE, &mii);

	mii.fState = (GUI.AlwaysOnTop) ? MFS_CHECKED : MFS_UNCHECKED;
    SetMenuItemInfo (GUI.hMenu, ID_VIDEO_ALWAYSONTOP, FALSE, &mii);

	{
		// BG1-4 and sprites are bits 1..16 of the forced-off mask, which the
		// core clears on every ROM load -- so read it rather than remember it.
		static const int layerIds[5] = {
			ID_DEBUG_SHOW_BG1, ID_DEBUG_SHOW_BG2, ID_DEBUG_SHOW_BG3,
			ID_DEBUG_SHOW_BG4, ID_DEBUG_SHOW_SPRITES
		};
		for (int layer = 0; layer < 5; layer++)
		{
			mii.fState = (Settings.BG_Forced & (1 << layer)) ? MFS_UNCHECKED : MFS_CHECKED;
			SetMenuItemInfo(GUI.hMenu, layerIds[layer], FALSE, &mii);
		}
	}

	mii.fState = (Settings.DisableGraphicWindows) ? MFS_UNCHECKED : MFS_CHECKED;
    SetMenuItemInfo (GUI.hMenu, ID_DEBUG_CLIPWINDOWS, FALSE, &mii);

	// Backdrop: a radio per step, in both S-PPU and GB-PPU (same IDs, so by position).
	MenuCheckBackdrop(GUI.hMenu, ID_DEBUG_BACKDROP_OFF + S9xGetBackdropStep());

	// The GB layer hotkeys can toggle while GB-PPU is off the menu.
	for (int layer = 0; layer < 3; layer++)
	{
		mii.fState = S9xSGBGetLayerEnabled(layer) ? MFS_CHECKED : MFS_UNCHECKED;
		SetMenuItemInfo(GUI.hMenu, ID_DEBUG_GB_SHOW_BG + layer, FALSE, &mii);
	}

	mii.fState = (GUI.DisableResize) ? MFS_CHECKED : MFS_UNCHECKED;
    SetMenuItemInfo (GUI.hMenu, ID_VIDEO_LOCKRESIZE, FALSE, &mii);

	// Game Boy only, so the submenu comes and goes like the BIOS one. A
	// spawned instance keeps it unconditionally: it must always be able
	// to reconnect, even before its game is picked.
	{
		static HMENU s_link_hmenu  = NULL;
		static HMENU s_link_parent = NULL;

		// SGB1 has no link port. Run mode 1 alone can't say that: the
		// BIOS-less path parks every non-CGB cart there too.
		const bool sgb1_bios = Settings.SGB_BIOSModeActive &&
		                       Settings.GameBoyRunMode == 1;
		const bool show = ((Settings.SuperGameBoy || Settings.SGB_BIOSModeActive) &&
		                   !sgb1_bios && !GBLinkBlockedBySgbc ()) ||
		                  S9xSGBLinkIsEnabled () ||
		                  Settings.GBLinkPeerInstance;
		// First under the divider below Hard Reset, above Game Boy Model.
		SetSubMenuVisible (ID_EMULATION_GB_LINK, TEXT("Game Boy &Link"),
		                   ID_EMULATION_HARD_RESET, 2, show, &s_link_hmenu, &s_link_parent);

		// A spawned instance never chooses the session shape — only the
		// master does. Its menu is rebuilt once into plain Connect and
		// Disconnect, which cover it whichever game it was launched for.
		static bool s_peer_menu_built = false;
		if (show && Settings.GBLinkPeerInstance && !s_peer_menu_built && s_link_hmenu)
		{
			while (GetMenuItemCount (s_link_hmenu) > 0)
				DeleteMenu (s_link_hmenu, 0, MF_BYPOSITION);
			AppendMenu (s_link_hmenu, MF_STRING, ID_EMULATION_GB_LINK_CONNECT,
			            TEXT("&Connect"));
			AppendMenu (s_link_hmenu, MF_STRING, ID_EMULATION_GB_LINK_DISCONNECT,
			            TEXT("&Disconnect"));
			s_peer_menu_built = true;
		}

		if (show && Settings.GBLinkPeerInstance)
		{
			// A viewer seat is wired for the session's life: Connect is a
			// status tick, and its Disconnect leaves by closing the window.
			const bool viewer = S9xSGBViewerClientActive ();
			const bool linked = S9xSGBLinkIsEnabled () || viewer;
			// The label follows the state: a live seat reads Connected, an
			// unplugged Other Game peer offers Connect.
			MENUITEMINFO mtext = { sizeof(mtext), MIIM_STRING };
			mtext.dwTypeData = (LPTSTR)(linked ? TEXT("&Connected") : TEXT("&Connect"));
			SetMenuItemInfo (GUI.hMenu, ID_EMULATION_GB_LINK_CONNECT, FALSE, &mtext);
			mii.fState = linked ? (MFS_CHECKED | MFS_DISABLED) : MFS_UNCHECKED;
			SetMenuItemInfo (GUI.hMenu, ID_EMULATION_GB_LINK_CONNECT, FALSE, &mii);
			mii.fState = linked ? MFS_UNCHECKED : (MFS_UNCHECKED | MFS_DISABLED);
			SetMenuItemInfo (GUI.hMenu, ID_EMULATION_GB_LINK_DISCONNECT, FALSE, &mii);
		}
		else if (show)
		{
			// Crossing between Same and Other makes no sense mid-session, so
			// the opposite family greys out. Faceball's ring counts follow
			// the players present; 2-4 are set at the end of this block.
			int gblink  = WinGetGBLinkMode ();
			int players = WinGetGBLinkPlayers ();
			if (S9xSGBSplitActive ())
			{
				gblink  = GBLinkOtherRom[0] ? 2 : 1;
				players = S9xSGBSplitPresentPlayers ();   // who is at the table now
				if (players <= 1) gblink = 0;   // only ghosts left: nobody is linked
			}
			else if (gblink == 1 && players > 2)
			{
				players = WinGetGBLinkLivePlayers ();
			}
			const UINT same_off = (gblink == 2)
			                    ? (MFS_UNCHECKED | MFS_DISABLED) : MFS_UNCHECKED;
			const UINT diff_off = (gblink == 1)
			                    ? (MFS_UNCHECKED | MFS_DISABLED) : MFS_UNCHECKED;

			mii.fState = (gblink == 2) ? MFS_CHECKED : diff_off;
			SetMenuItemInfo (GUI.hMenu, ID_EMULATION_GB_LINK_DIFF, FALSE, &mii);

			// Live only: the way out of a session, every player at once.
			mii.fState = gblink ? MFS_ENABLED : MFS_DISABLED;
			SetMenuItemInfo (GUI.hMenu, ID_EMULATION_GB_LINK_UNLINK, FALSE, &mii);
			mii.fState = GBLinkResetOnLink ? MFS_CHECKED : MFS_UNCHECKED;
			SetMenuItemInfo (GUI.hMenu, ID_EMULATION_GB_LINK_RESET_ON_LINK, FALSE, &mii);
			mii.fState = GBLinkResetOnUnlink ? MFS_CHECKED : MFS_UNCHECKED;
			SetMenuItemInfo (GUI.hMenu, ID_EMULATION_GB_LINK_RESET_ON_UNLINK, FALSE, &mii);
			// Power On: the order, then the lead (nothing to pick when both start together).
			for (UINT o = 0; o < 3; o++)
			{
				mii.fState = (o == GBLinkPowerOnOrder) ? MFS_CHECKED : MFS_UNCHECKED;
				SetMenuItemInfo (GUI.hMenu, ID_EMULATION_GB_LINK_POWERON_SEAT + o, FALSE, &mii);
			}
			for (int l = 0; l < 4; l++)
			{
				mii.fState = (l == GBLinkPowerOnLeadIndex () ? MFS_CHECKED : MFS_UNCHECKED) |
				             (GBLinkPowerOnOrder == 2 ? MFS_DISABLED : MFS_ENABLED);
				SetMenuItemInfo (GUI.hMenu, ID_EMULATION_GB_LINK_POWERON_LEAD0 + l, FALSE, &mii);
			}

			// The whole Current Game submenu greys during an Other session.
			mii.fState = (gblink == 2) ? MFS_DISABLED : MFS_ENABLED;
			SetMenuItemInfo (GUI.hMenu, ID_EMULATION_GB_LINK_SAME_POPUP, FALSE, &mii);
			// Infra-red pairs in-process seats; a socket peer is another process.
			GBLinkSyncIrItems (s_link_hmenu);
			const UINT ir_off = S9xSGBLinkIsEnabled () ? MFS_DISABLED : MFS_ENABLED;
			mii.fState = ir_off | (GBLinkInfrared ? MFS_CHECKED : MFS_UNCHECKED);
			SetMenuItemInfo (GUI.hMenu, ID_EMULATION_GB_LINK_IR, FALSE, &mii);
			mii.fState = ir_off | (GBLinkGbKiss ? MFS_CHECKED : MFS_UNCHECKED);
			SetMenuItemInfo (GUI.hMenu, ID_EMULATION_GB_LINK_KISS, FALSE, &mii);
			const int kst = S9xSGBKissLinkStatus (NULL, NULL, NULL, NULL);
			mii.fState = (kst == S9X_KISSLINK_WAITING || kst == S9X_KISSLINK_BUSY) ? MFS_ENABLED : MFS_DISABLED;
			SetMenuItemInfo (GUI.hMenu, ID_EMULATION_GB_KISSLINK_CANCEL, FALSE, &mii);
			// A link session holds the port the adapter plugs into.
			mii.fState = ir_off | (S9xSGBMobileConnected () ? MFS_CHECKED : MFS_UNCHECKED);
			SetMenuItemInfo (GUI.hMenu, ID_EMULATION_GB_MOBILE_CONNECT, FALSE, &mii);

			// Split screen needs the BIOS-less core, so in BIOS mode the
			// item comes out of the menu rather than offering a dead end.
			if (!s_gb_same_hmenu && s_link_hmenu)
			{
				const int cnt = GetMenuItemCount (s_link_hmenu);
				for (int j = 0; j < cnt; j++)
				{
					MENUITEMINFO probe = {};
					probe.cbSize = sizeof(probe);
					probe.fMask  = MIIM_ID | MIIM_SUBMENU;
					if (GetMenuItemInfo (s_link_hmenu, j, TRUE, &probe) &&
					    probe.wID == ID_EMULATION_GB_LINK_SAME_POPUP && probe.hSubMenu)
					{
						s_gb_same_hmenu = probe.hSubMenu;
						break;
					}
				}
			}
			// Faceball 2000 alone gets the ring submenu (5..15 Players),
			// right under Player 4; every other cart never sees it. The
			// popup is built once and re-attached as carts come and go —
			// RemoveMenu detaches without destroying it.
			if (s_gb_same_hmenu)
			{
				static HMENU s_ring_hmenu = NULL;
				MENUITEMINFO probe15 = {};
				probe15.cbSize = sizeof(probe15);
				probe15.fMask  = MIIM_ID;
				const bool in15   = GetMenuItemInfo (s_gb_same_hmenu,
				                                     ID_EMULATION_GB_LINK_SAME_RING_POPUP,
				                                     FALSE, &probe15) != FALSE;
				const bool want15 = S9xSGBCartIsFaceball ();
				if (want15 && !in15)
				{
					if (!s_ring_hmenu)
					{
						s_ring_hmenu = CreatePopupMenu ();
						for (int p = 5; p <= 15; p++)
						{
							TCHAR label[32];
							_sntprintf (label, 32, TEXT("%d Players"), p);
							AppendMenu (s_ring_hmenu, MF_STRING,
							            ID_EMULATION_GB_LINK_SAME_5 + (p - 5), label);
						}
					}
					MENUITEMINFO mring = {};
					mring.cbSize     = sizeof(mring);
					mring.fMask      = MIIM_ID | MIIM_SUBMENU | MIIM_STRING;
					mring.wID        = ID_EMULATION_GB_LINK_SAME_RING_POPUP;
					mring.hSubMenu   = s_ring_hmenu;
					mring.dwTypeData = (LPTSTR)TEXT("5-15 &Players");
					InsertMenuItem (s_gb_same_hmenu, 3, TRUE, &mring);
					if (LocaleIsTranslated ()) LocalizeMenu (s_gb_same_hmenu);
				}
				else if (!want15 && in15)
					RemoveMenu (s_gb_same_hmenu, ID_EMULATION_GB_LINK_SAME_RING_POPUP,
					            MF_BYCOMMAND);
				if (want15)
				{
					// The popup greys with its Current Game family; the live
					// seat count owns the tick inside it.
					mii.fState = (gblink == 2) ? MFS_DISABLED : MFS_ENABLED;
					SetMenuItemInfo (GUI.hMenu, ID_EMULATION_GB_LINK_SAME_RING_POPUP,
					                 FALSE, &mii);
					for (int p = 5; p <= 15; p++)
					{
						mii.fState = (gblink == 1 && players == p) ? MFS_CHECKED : same_off;
						SetMenuItemInfo (GUI.hMenu,
						                 ID_EMULATION_GB_LINK_SAME_5 + (p - 5), FALSE, &mii);
					}
				}
			}

			if (s_gb_same_hmenu)
			{
				MENUITEMINFO present = {};
				present.cbSize = sizeof(present);
				present.fMask  = MIIM_ID;
				const bool in_menu  = GetMenuItemInfo (s_gb_same_hmenu, ID_EMULATION_GB_LINK_SPLIT,
				                                       FALSE, &present) != FALSE;
				const bool split_ok = !Settings.SGB_BIOSModeActive;
				if (split_ok && !in_menu)
				{
					AppendMenu (s_gb_same_hmenu, MF_SEPARATOR, 0, NULL);
					AppendMenu (s_gb_same_hmenu, MF_STRING, ID_EMULATION_GB_LINK_SPLIT,
					            TEXT("S&plit Screen"));
					if (LocaleIsTranslated ()) LocalizeMenu (s_gb_same_hmenu);
				}
				else if (!split_ok && in_menu)
				{
					// The item and its separator sit at the submenu's tail.
					const int cnt = GetMenuItemCount (s_gb_same_hmenu);
					RemoveMenu (s_gb_same_hmenu, cnt - 1, MF_BYPOSITION);
					if (cnt >= 2) RemoveMenu (s_gb_same_hmenu, cnt - 2, MF_BYPOSITION);
				}
			}

			// The split toggle stays live too: mid-session it restarts
			// the session in the other flavor.
			mii.fState = (GBLinkSplitScreen ? MFS_CHECKED : MFS_UNCHECKED);
			SetMenuItemInfo (GUI.hMenu, ID_EMULATION_GB_LINK_SPLIT, FALSE, &mii);

			// Nobody linked: 2-4 Players start a table that size. Once one
			// plays they turn into Player 2-4, ticked while that player sits
			// at it, until the last one gets up. Set after the LocalizeMenu
			// calls above, which put the .rc wording back.
			static const UINT player_items[] = { ID_EMULATION_GB_LINK_SAME,
			                                     ID_EMULATION_GB_LINK_SAME_3,
			                                     ID_EMULATION_GB_LINK_SAME_4 };
			static const TCHAR *const count_text[]  = { TEXT("&2 Players"), TEXT("&3 Players"),
			                                            TEXT("&4 Players") };
			static const TCHAR *const player_text[] = { TEXT("Player &2"), TEXT("Player &3"),
			                                            TEXT("Player &4") };
			const bool table = GBTableSeated ();
			for (int p = 2; p <= 4; p++)
			{
				MENUITEMINFO mlabel = { sizeof(mlabel), MIIM_STRING };
				mlabel.dwTypeData = (LPTSTR)_L(table ? player_text[p - 2] : count_text[p - 2]);
				SetMenuItemInfo (GUI.hMenu, player_items[p - 2], FALSE, &mlabel);
				const bool tick = table ? S9xSGBSplitSeatPresent (p)
				                        : gblink == 1 && (players == p || (p == 2 && players < 2));
				mii.fState = tick ? MFS_CHECKED : same_off;
				SetMenuItemInfo (GUI.hMenu, player_items[p - 2], FALSE, &mii);
			}
		}
	}

	{
		int runAheadIds[5] = {
			ID_EMULATION_RUNAHEAD_OFF,
			ID_EMULATION_RUNAHEAD_1,
			ID_EMULATION_RUNAHEAD_2,
			ID_EMULATION_RUNAHEAD_3,
			ID_EMULATION_RUNAHEAD_4
		};
		int clamped = Settings.RunAhead < 0 ? 0 : (Settings.RunAhead > 4 ? 4 : Settings.RunAhead);
		for (int i = 0; i < 5; i++)
		{
			mii.fState = (i == clamped) ? MFS_CHECKED : MFS_UNCHECKED;
			SetMenuItemInfo(GUI.hMenu, runAheadIds[i], FALSE, &mii);
		}
	}

	{
		const bool gb_loaded = (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive);

		static HMENU s_bios_hmenu  = NULL;
		static HMENU s_bios_parent = NULL;
		static UINT  s_bios_pos    = 0;
		if (!s_bios_hmenu)
		{
			const int top_n = GetMenuItemCount(GUI.hMenu);
			for (int t = 0; t < top_n && !s_bios_hmenu; t++)
			{
				HMENU sub = GetSubMenu(GUI.hMenu, t);
				if (!sub) continue;
				const int sub_n = GetMenuItemCount(sub);
				for (int j = 0; j < sub_n; j++)
				{
					MENUITEMINFO probe = {};
					probe.cbSize = sizeof(probe);
					probe.fMask  = MIIM_ID | MIIM_SUBMENU;
					if (GetMenuItemInfo(sub, j, TRUE, &probe) &&
					    probe.wID == ID_EMULATION_BIOS && probe.hSubMenu)
					{
						s_bios_hmenu  = probe.hSubMenu;
						s_bios_parent = sub;
						s_bios_pos    = (UINT)j;
						break;
					}
				}
			}
		}

		if (s_bios_hmenu && s_bios_parent)
		{
			MENUITEMINFO present = {};
			present.cbSize = sizeof(present);
			present.fMask  = MIIM_ID;
			const bool currently_in_menu =
				GetMenuItemInfo(s_bios_parent, ID_EMULATION_BIOS, FALSE, &present) != FALSE;
			if (gb_loaded && !currently_in_menu)
			{
				MENUITEMINFO ins = {};
				ins.cbSize     = sizeof(ins);
				ins.fMask      = MIIM_STRING | MIIM_SUBMENU | MIIM_ID | MIIM_FTYPE;
				ins.fType      = MFT_STRING;
				ins.wID        = ID_EMULATION_BIOS;
				ins.hSubMenu   = s_bios_hmenu;
				TCHAR txt[]    = TEXT("Game &Boy Model");
				ins.dwTypeData = txt;
				ins.cch        = (UINT)_tcslen(txt);
				// anchor under the divider below Hard Reset, after Game Boy Link
				// when it is up: the cached index drifts as that one comes and goes
				UINT pos = s_bios_pos;
				const UINT count = (UINT)GetMenuItemCount(s_bios_parent);
				for (UINT j = 0; j < count; j++)
				{
					if (GetMenuItemID(s_bios_parent, (int)j) == ID_EMULATION_HARD_RESET)
					{
						MENUITEMINFO probe = {};
						probe.cbSize = sizeof(probe);
						probe.fMask  = MIIM_ID;
						pos = j + 2 + (GetMenuItemInfo(s_bios_parent, ID_EMULATION_GB_LINK,
						                               FALSE, &probe) ? 1 : 0);
						break;
					}
				}
				if (pos > count) pos = count;
				InsertMenuItem(s_bios_parent, pos, TRUE, &ins);
				if (LocaleIsTranslated())
					LocalizeMenu(s_bios_parent);
				DrawMenuBar(GUI.hWnd);
			}
			else if (!gb_loaded && currently_in_menu)
			{
				RemoveMenu(s_bios_parent, ID_EMULATION_BIOS, MF_BYCOMMAND);
				DrawMenuBar(GUI.hWnd);
			}
		}
		UpdateRtcPopup(gb_loaded && S9xSGBCartHasClock());
		// Again, now that Game Boy Link, Game Boy Model and Real Time Clock are
		// settled: Run Ahead's divider follows them.
		UpdateHardwarePopups();

		UpdateTestsMenu();

		if (gb_loaded && s_bios_hmenu)
		{
			const UINT rev_on[5] = {
				ID_EMULATION_GB_REV_CGB_E, ID_EMULATION_GB_REV_CGB_C, ID_EMULATION_GB_REV_CGB_D,
				ID_EMULATION_GB_REV_DMG_AUTO, ID_EMULATION_GB_REV_DMG_08 };
			const bool rev_checked[5] = {
				Settings.GBCgbRevision != 1 && Settings.GBCgbRevision != 2,
				Settings.GBCgbRevision == 1, Settings.GBCgbRevision == 2,
				Settings.GBDmgRevision != 1, Settings.GBDmgRevision == 1 };
			for (int r = 0; r < 5; r++)
				CheckMenuItem(s_bios_hmenu, rev_on[r], MF_BYCOMMAND | (rev_checked[r] ? MF_CHECKED : MF_UNCHECKED));

			// Radio-check the chosen console, not the one that ended up running:
			// this is a saved preference, and one whose BIOS has gone missing
			// stays checked, greyed, so the menu says what was picked and that
			// it cannot be honoured. Greying is per entry: only the Super Game
			// Boy ones need a BIOS to be the console they name.
			const uint8 policy = S9xNormalizeGBBootPolicy(Settings.GBBootPolicy);
			for (int n = 0; n < S9xGBBootPolicyMenuCount; n++)
			{
				const int i = S9xGBBootPolicyMenuOrder[n];
				const S9xGBPolicyBlock why =
					S9xGBBootPolicyBlocked(i, Settings.GBRomPath);
				const bool have = (why == S9X_GBPOLICY_OK);
				mii.fState = (i == policy) ? MFS_CHECKED : MFS_UNCHECKED;
				if (!have)
					mii.fState |= MFS_DISABLED;
				SetMenuItemInfo(GUI.hMenu, ID_EMULATION_BIOS_POLICY0 + i, FALSE, &mii);

				// Say why it is greyed, on the item. Derived from whatever text
				// the item carries now rather than a cached original, so a
				// language switch that rewrote it still lands on the right base.
				TCHAR cur[256] = TEXT("");
				GetMenuString(GUI.hMenu, ID_EMULATION_BIOS_POLICY0 + i, cur,
							  _countof(cur), MF_BYCOMMAND);
				std::wstring base(cur);
				const std::wstring suffix(GBMODEL_MISSING_BIOS);
				const std::wstring experimental(GBMODEL_EXPERIMENTAL);
				const std::wstring unsupported(GBMODEL_NOT_SUPPORTED);
				const std::wstring *tails[] = { &suffix, &experimental, &unsupported };
				for (const std::wstring *tail : tails)
					if (base.size() > tail->size() &&
						base.compare(base.size() - tail->size(), tail->size(), *tail) == 0)
						base.erase(base.size() - tail->size());
				// The core reports a missing BIOS ahead of a cart that cannot use
				// the entry. The experimental tag yields to both rather than
				// stacking.
				const std::wstring want =
					why == S9X_GBPOLICY_CART    ? base + unsupported :
					why == S9X_GBPOLICY_NO_BIOS ? base + suffix :
					i == S9X_GBBOOT_SGBC        ? base + experimental : base;
				if (want != cur)
				{
					MENUITEMINFO txt = {};
					txt.cbSize     = sizeof(txt);
					txt.fMask      = MIIM_STRING;
					txt.dwTypeData = (LPTSTR) want.c_str();
					SetMenuItemInfo(GUI.hMenu, ID_EMULATION_BIOS_POLICY0 + i, FALSE, &txt);
				}
			}
		}
	}

	// Voicer-kun submenu: only offered while a supported game is loaded.
	{
		const bool vk_supported = !Settings.StopEmulation && S9xVoiceKunGameSupported();

		static HMENU s_vk_hmenu  = NULL;
		static HMENU s_vk_parent = NULL;
		static UINT  s_vk_pos    = 0;
		if (!s_vk_hmenu)
		{
			const int top_n = GetMenuItemCount(GUI.hMenu);
			for (int t = 0; t < top_n && !s_vk_hmenu; t++)
			{
				HMENU sub = GetSubMenu(GUI.hMenu, t);
				if (!sub) continue;
				const int sub_n = GetMenuItemCount(sub);
				for (int j = 0; j < sub_n; j++)
				{
					MENUITEMINFO probe = {};
					probe.cbSize = sizeof(probe);
					probe.fMask  = MIIM_ID | MIIM_SUBMENU;
					if (GetMenuItemInfo(sub, j, TRUE, &probe) &&
					    probe.wID == ID_SOUND_VOICEKUN && probe.hSubMenu)
					{
						s_vk_hmenu  = probe.hSubMenu;
						s_vk_parent = sub;
						s_vk_pos    = (UINT)j;
						break;
					}
				}
			}
		}

		if (s_vk_hmenu && s_vk_parent)
		{
			MENUITEMINFO present = {};
			present.cbSize = sizeof(present);
			present.fMask  = MIIM_ID;
			const bool currently_in_menu =
				GetMenuItemInfo(s_vk_parent, ID_SOUND_VOICEKUN, FALSE, &present) != FALSE;
			if (vk_supported && !currently_in_menu)
			{
				MENUITEMINFO ins = {};
				ins.cbSize     = sizeof(ins);
				ins.fMask      = MIIM_STRING | MIIM_SUBMENU | MIIM_ID | MIIM_FTYPE;
				ins.fType      = MFT_STRING;
				ins.wID        = ID_SOUND_VOICEKUN;
				ins.hSubMenu   = s_vk_hmenu;
				TCHAR txt[]    = TEXT("Voicer-&kun");
				ins.dwTypeData = txt;
				ins.cch        = (UINT)_tcslen(txt);
				UINT pos = s_vk_pos;
				const UINT count = (UINT)GetMenuItemCount(s_vk_parent);
				if (pos > count) pos = count;
				InsertMenuItem(s_vk_parent, pos, TRUE, &ins);
				if (LocaleIsTranslated())
					LocalizeMenu(s_vk_parent);
				DrawMenuBar(GUI.hWnd);
			}
			else if (!vk_supported && currently_in_menu)
			{
				RemoveMenu(s_vk_parent, ID_SOUND_VOICEKUN, MF_BYCOMMAND);
				DrawMenuBar(GUI.hWnd);
			}
		}

		if (vk_supported)
		{
			// One disc in the drive at a time: swapping to the game's other
			// CD means ejecting first, the same as the real hardware.
			mii.fState = S9xVoiceKunAttached() ? MFS_ENABLED : MFS_DISABLED;
			SetMenuItemInfo(GUI.hMenu, ID_SOUND_VOICEKUN_DETACH, FALSE, &mii);
			mii.fState = S9xVoiceKunAttached() ? MFS_DISABLED : MFS_ENABLED;
			SetMenuItemInfo(GUI.hMenu, ID_SOUND_VOICEKUN_ATTACH, FALSE, &mii);
		}
	}

    mii.fState = MFS_UNCHECKED;
    if (Settings.StopEmulation || S9xBiosMissing())
        mii.fState |= MFS_DISABLED;
	SetMenuItemInfo (GUI.hMenu, ID_FILE_SAVE_SPC_DATA, FALSE, &mii);
    SetMenuItemInfo (GUI.hMenu, ID_FILE_SAVE_SRAM_DATA, FALSE, &mii);
    SetMenuItemInfo (GUI.hMenu, ID_SAVESCREENSHOT, FALSE, &mii);
    SetMenuItemInfo (GUI.hMenu, ID_SAVESCREENSHOT_CLIPBOARD, FALSE, &mii);
	{
		// The Satellaview memory pack: a BS-X game, or a slotted cart with a pack in it (CMemory::SaveMPAK).
		MENUITEMINFO pack = mii;
		const bool has_pack = Settings.BS || (Multi.cartSizeB && Multi.cartType == 3);
		pack.fState = (mii.fState & MFS_DISABLED) || !has_pack ? MFS_DISABLED : MFS_ENABLED;
		SetMenuItemInfo (GUI.hMenu, ID_SAVEMEMPACK, FALSE, &pack);
	}
    SetMenuItemInfo (GUI.hMenu, ID_FILE_LOAD_SRAM_DATA, FALSE, &mii);

	for(int i = ID_FILE_SAVE0; i <= ID_FILE_SAVE_FILE; i++)
		SetMenuItemInfo (GUI.hMenu, i, FALSE, &mii);

	for (int i = ID_FILE_LOAD0; i <= ID_FILE_LOAD_FILE; i++)
		SetMenuItemInfo(GUI.hMenu, i, FALSE, &mii);

    SetMenuItemInfo(GUI.hMenu, ID_FILE_SAVE_PREVIEW, FALSE, &mii);
    SetMenuItemInfo(GUI.hMenu, ID_FILE_LOAD_PREVIEW, FALSE, &mii);

    SetMenuItemInfo (GUI.hMenu, ID_EMULATION_SOFT_RESET, FALSE, &mii);
    SetMenuItemInfo (GUI.hMenu, ID_EMULATION_HARD_RESET, FALSE, &mii);
	SetMenuItemInfo (GUI.hMenu, IDM_ROM_INFO, FALSE, &mii);

#ifdef NETPLAY_SUPPORT
    if (Settings.NetPlay && !Settings.NetPlayServer)
        mii.fState = MFS_DISABLED;
    else
        mii.fState = Settings.NetPlayServer ? MFS_CHECKED : MFS_UNCHECKED;
    SetMenuItemInfo (GUI.hMenu, ID_NETPLAY_SERVER, FALSE, &mii);

    mii.fState = Settings.NetPlay && !Settings.NetPlayServer ? 0 : MFS_DISABLED;
    SetMenuItemInfo (GUI.hMenu, ID_NETPLAY_DISCONNECT, FALSE, &mii);

    mii.fState = Settings.NetPlay || Settings.NetPlayServer ? MFS_DISABLED : 0;
    SetMenuItemInfo (GUI.hMenu, ID_NETPLAY_CONNECT, FALSE, &mii);

    mii.fState = NPServer.SendROMImageOnConnect ? MFS_CHECKED : MFS_UNCHECKED;
    SetMenuItemInfo (GUI.hMenu, ID_NETPLAY_SEND_ROM_ON_CONNECT, FALSE, &mii);

    mii.fState = NPServer.SyncByReset ? MFS_CHECKED : MFS_UNCHECKED;
    SetMenuItemInfo (GUI.hMenu, ID_NETPLAY_SYNC_BY_RESET, FALSE, &mii);

    mii.fState = Settings.NetPlayServer ? 0 : MFS_DISABLED;
    SetMenuItemInfo (GUI.hMenu, ID_NETPLAY_SYNC, FALSE, &mii);
    SetMenuItemInfo (GUI.hMenu, ID_NETPLAY_ROM, FALSE, &mii);
#endif

    mii.fState = Settings.ApplyCheats ? MFS_CHECKED : MFS_UNCHECKED;
    if (Settings.StopEmulation)
        mii.fState |= MFS_DISABLED;
    SetMenuItemInfo( GUI.hMenu, ID_CHEAT_APPLY, FALSE, &mii);

#ifdef RETROACHIEVEMENTS_SUPPORT
    mii.fState = GUI.RAEnabled ? MFS_CHECKED : MFS_UNCHECKED;
    SetMenuItemInfo(GUI.hMenu, ID_RA_ENABLED, FALSE, &mii);

    mii.fState = (GUI.RAHardcoreMode && GUI.RAEnabled) ? MFS_CHECKED : MFS_UNCHECKED;
    if (!GUI.RAEnabled)
        mii.fState |= MFS_DISABLED;
    SetMenuItemInfo(GUI.hMenu, ID_RA_HARDCORE_MODE, FALSE, &mii);

    mii.fState = GUI.RAShowChallengeImages ? MFS_CHECKED : MFS_UNCHECKED;
    if (!GUI.RAEnabled)
        mii.fState |= MFS_DISABLED;
    SetMenuItemInfo(GUI.hMenu, ID_RA_TOGGLE_IMAGES, FALSE, &mii);

    mii.fState = GUI.RAEnabled ? MFS_ENABLED : MFS_DISABLED;
    mii.fMask = MIIM_STATE | MIIM_STRING;
    TCHAR raLoginText[224];
    char raUserInfo[160];
    if (RA_GetLoggedInUserString(raUserInfo, sizeof(raUserInfo)))
    {
        // e.g. "Logout shany (12345 points)" — shows who's logged in
        Utf8ToWide raUserWide(raUserInfo);
        _sntprintf(raLoginText, 224, _L(TEXT("&Logout %s")), (const TCHAR *)raUserWide);
        raLoginText[223] = 0;
        mii.dwTypeData = raLoginText;
    }
    else
        mii.dwTypeData = (LPTSTR)_L(TEXT("&Login..."));
    SetMenuItemInfo(GUI.hMenu, ID_RA_LOGIN, FALSE, &mii);
    mii.fMask = MIIM_STATE;

    mii.fState = RA_IsLoggedIn() ? MFS_ENABLED : MFS_DISABLED;
    SetMenuItemInfo(GUI.hMenu, ID_RA_VIEW_PROFILE, FALSE, &mii);

    mii.fState = Settings.StopEmulation ? MFS_DISABLED : MFS_ENABLED;
    SetMenuItemInfo(GUI.hMenu, ID_RA_ACHIEVEMENTS_LIST, FALSE, &mii);

    // User agent is always SuperSnes9x — keep it checked and enabled. The
    // label is built from the same macros as the HTTP header (see
    // retroachievements_win32.cpp) so the menu always shows what is sent;
    // the .rc entry is only a placeholder.
    if (!GUI.RAEmulatorName[0])
        strcpy(GUI.RAEmulatorName, "SuperSnes9x");
    mii.fMask = MIIM_STATE | MIIM_STRING;
    mii.fState = MFS_CHECKED;
    TCHAR raUserAgentText[160];
    // One translatable string, so an RTL language orders the label and the value together.
    _sntprintf(raUserAgentText, 160, _L(TEXT("User Agent: %s")), TEXT("SuperSnes9x/") TEXT(VERSION) TEXT(".") TEXT(RA_MINOR_VERSION));
    raUserAgentText[159] = 0;
    mii.dwTypeData = raUserAgentText;
    SetMenuItemInfo(GUI.hMenu, ID_RA_UA_SUPERSNES9X, FALSE, &mii);
    mii.fMask = MIIM_STATE;
#endif

    mii.fState = MFS_UNCHECKED;
	if (GUI.AVIOut)
        mii.fState |= MFS_DISABLED;
    SetMenuItemInfo (GUI.hMenu, ID_SOUND_OPTIONS, FALSE, &mii);

    for (i = 0; i < COUNT(SoundRates); i++)
        SetMenuItemInfo (GUI.hMenu, SoundRates[i].ident, FALSE, &mii);

    // Grey rates the active driver cannot open (XAudio2's NOSRC quantum limit).
    for (i = 0; i < COUNT(SoundRates); i++)
        EnableMenuItem (GUI.hMenu, SoundRates[i].ident, MF_BYCOMMAND |
                        (RateSupportedByDriver (SoundRates[i].rate, GUI.SoundDriver)
                             ? MF_ENABLED : MF_GRAYED));

    // 32040 "SNES native" is meaningless in BIOS-less GB/GBC, so REMOVE the
    // item there rather than grey it; put it back (before 35KHz) when a
    // SNES/SGB ROM returns. Runs on every WM_ENTERMENULOOP, so it tracks
    // whatever ROM is loaded.
    {
        const bool want = RateUsefulForMode (32040);
        const bool have = GetMenuState (GUI.hMenu, ID_SOUND_32040HZ, MF_BYCOMMAND) != (UINT)-1;
        if (!want && have)
            RemoveMenu (GUI.hMenu, ID_SOUND_32040HZ, MF_BYCOMMAND);
        else if (want && !have)
        {
            MENUITEMINFO ins = { 0 };
            ins.cbSize = sizeof (ins);
            ins.fMask = MIIM_ID | MIIM_STRING | MIIM_FTYPE;
            ins.fType = MFT_STRING;
            ins.wID = ID_SOUND_32040HZ;
            ins.dwTypeData = (LPTSTR)_L(TEXT("32040Hz (SNES native)"));
            InsertMenuItem (GUI.hMenu, ID_SOUND_35000HZ, FALSE, &ins);
            EnableMenuItem (GUI.hMenu, ID_SOUND_32040HZ, MF_BYCOMMAND |
                            (RateSupportedByDriver (32040, GUI.SoundDriver)
                                 ? MF_ENABLED : MF_GRAYED));
            if (Settings.SoundPlaybackRate == 32040)
            {
                MENUITEMINFO chk = { 0 };
                chk.cbSize = sizeof (chk);
                chk.fMask = MIIM_STATE;
                chk.fState = MFS_CHECKED;
                SetMenuItemInfo (GUI.hMenu, ID_SOUND_32040HZ, FALSE, &chk);
            }
        }
    }

    // Mute is not a reason to grey these — Sync Sound still decides whether
    // pacing returns to the audio path on unmute, and buffer length re-inits fine.
    if (Settings.SoundPlaybackRate == 0)
        mii.fState |= MFS_DISABLED;

    SetMenuItemInfo (GUI.hMenu, ID_SOUND_SYNC, FALSE, &mii);
    SetMenuItemInfo (GUI.hMenu, ID_SOUND_INTERPOLATED, FALSE, &mii);

    SetMenuItemInfo (GUI.hMenu, ID_SOUND_16MS, FALSE, &mii);
    SetMenuItemInfo (GUI.hMenu, ID_SOUND_32MS, FALSE, &mii);
    SetMenuItemInfo (GUI.hMenu, ID_SOUND_48MS, FALSE, &mii);
    SetMenuItemInfo (GUI.hMenu, ID_SOUND_64MS, FALSE, &mii);
    SetMenuItemInfo (GUI.hMenu, ID_SOUND_80MS, FALSE, &mii);
    SetMenuItemInfo (GUI.hMenu, ID_SOUND_96MS, FALSE, &mii);
    SetMenuItemInfo (GUI.hMenu, ID_SOUND_112MS, FALSE, &mii);
	SetMenuItemInfo (GUI.hMenu, ID_SOUND_128MS, FALSE, &mii);
	SetMenuItemInfo (GUI.hMenu, ID_SOUND_144MS, FALSE, &mii);
	SetMenuItemInfo (GUI.hMenu, ID_SOUND_160MS, FALSE, &mii);
	SetMenuItemInfo (GUI.hMenu, ID_SOUND_176MS, FALSE, &mii);
	SetMenuItemInfo (GUI.hMenu, ID_SOUND_192MS, FALSE, &mii);
	SetMenuItemInfo (GUI.hMenu, ID_SOUND_208MS, FALSE, &mii);

    mii.fState = MFS_CHECKED;
	if (GUI.AVIOut)
        mii.fState |= MFS_DISABLED;

    // The submenu lists real rates only, so rate 0 ("No sound", reachable from
    // the Settings dialog) matches nothing and leaves the group unchecked.
    for (i = 0; i < COUNT(SoundRates); i++)
    {
        if (SoundRates [i].rate == Settings.SoundPlaybackRate)
        {
            SetMenuItemInfo (GUI.hMenu, SoundRates[i].ident, FALSE, &mii);
            break;
        }
    }
    if (Settings.SoundPlaybackRate == 0)
        mii.fState |= MFS_DISABLED;

	int id;
	switch (GUI.SoundBufferSize)
    {
	case 16:  id = ID_SOUND_16MS; break;
	case 32:  id = ID_SOUND_32MS; break;
	case 48:  id = ID_SOUND_48MS; break;
	case 64:  id = ID_SOUND_64MS; break;
	case 80:  id = ID_SOUND_80MS; break;
	case 96:  id = ID_SOUND_96MS; break;
	case 112: id = ID_SOUND_112MS; break;
	case 128: id = ID_SOUND_128MS; break;
	case 144: id = ID_SOUND_144MS; break;
	case 160: id = ID_SOUND_160MS; break;
	case 176: id = ID_SOUND_176MS; break;
	case 192: id = ID_SOUND_192MS; break;
	case 208: id = ID_SOUND_208MS; break;
    }
    SetMenuItemInfo (GUI.hMenu, id, FALSE, &mii);

    if (Settings.SoundSync)
        SetMenuItemInfo (GUI.hMenu, ID_SOUND_SYNC, FALSE, &mii);

    mii.fState = GUI.Mute ? MFS_CHECKED : MFS_UNCHECKED;
    SetMenuItemInfo (GUI.hMenu, ID_SOUND_MUTE, FALSE, &mii);

#ifdef DEBUGGER
    mii.fState = (CPU.Flags & TRACE_FLAG) ? MFS_CHECKED : MFS_UNCHECKED;
    SetMenuItemInfo (GUI.hMenu, ID_DEBUG_TRACE, FALSE, &mii);
	// TODO: reactivate once APU debugger works again
	//mii.fState = (spc_core->debug_is_enabled()) ? MFS_CHECKED : MFS_UNCHECKED;
	mii.fState = MFS_UNCHECKED;
    SetMenuItemInfo (GUI.hMenu, ID_DEBUG_APU_TRACE, FALSE, &mii);
#endif

	mii.fState = (!Settings.StopEmulation) ? MFS_ENABLED : MFS_DISABLED;
    SetMenuItemInfo (GUI.hMenu, ID_FILE_MOVIE_PLAY, FALSE, &mii);
    SetMenuItemInfo (GUI.hMenu, ID_FILE_MOVIE_RECORD, FALSE, &mii);

	mii.fState = (S9xMovieActive () && !Settings.StopEmulation) ? MFS_ENABLED : MFS_DISABLED;
    SetMenuItemInfo (GUI.hMenu, ID_FILE_MOVIE_STOP, FALSE, &mii);

	// Channels 1-4 drive both SPC voices 1-4 and the GB APU's CH1-CH4.
	// In BIOS-less GB mode the SPC isn't running, so 5-8 control nothing —
	// grey them there. In SGB BIOS mode they still gate SPC voices 5-8.
	// Checkmarks show the EFFECTIVE state — the user mask composed with any
	// waveform-viewer solo — so soloing V3 leaves only Channel 3 checked.
	{
	uint8 effSpc, effGb;
	AudioWaveEffectiveMasks(&effSpc, &effGb);
	const bool gbOnly = Settings.SuperGameBoy && !Settings.SGB_BIOSModeActive;
	const UINT spcAbsent = gbOnly ? MFS_DISABLED : 0;
	const uint8 lowBits = gbOnly ? effGb : effSpc;
	mii.fState = (lowBits & (1 << 0)) ? MFS_CHECKED : MFS_UNCHECKED;
    SetMenuItemInfo (GUI.hMenu, ID_CHANNELS_CHANNEL1, FALSE, &mii);
	mii.fState = (lowBits & (1 << 1)) ? MFS_CHECKED : MFS_UNCHECKED;
    SetMenuItemInfo (GUI.hMenu, ID_CHANNELS_CHANNEL2, FALSE, &mii);
	mii.fState = (lowBits & (1 << 2)) ? MFS_CHECKED : MFS_UNCHECKED;
    SetMenuItemInfo (GUI.hMenu, ID_CHANNELS_CHANNEL3, FALSE, &mii);
	mii.fState = (lowBits & (1 << 3)) ? MFS_CHECKED : MFS_UNCHECKED;
    SetMenuItemInfo (GUI.hMenu, ID_CHANNELS_CHANNEL4, FALSE, &mii);
	mii.fState = ((effSpc & (1 << 4)) ? MFS_CHECKED : MFS_UNCHECKED) | spcAbsent;
    SetMenuItemInfo (GUI.hMenu, ID_CHANNELS_CHANNEL5, FALSE, &mii);
	mii.fState = ((effSpc & (1 << 5)) ? MFS_CHECKED : MFS_UNCHECKED) | spcAbsent;
    SetMenuItemInfo (GUI.hMenu, ID_CHANNELS_CHANNEL6, FALSE, &mii);
	mii.fState = ((effSpc & (1 << 6)) ? MFS_CHECKED : MFS_UNCHECKED) | spcAbsent;
    SetMenuItemInfo (GUI.hMenu, ID_CHANNELS_CHANNEL7, FALSE, &mii);
	mii.fState = ((effSpc & (1 << 7)) ? MFS_CHECKED : MFS_UNCHECKED) | spcAbsent;
    SetMenuItemInfo (GUI.hMenu, ID_CHANNELS_CHANNEL8, FALSE, &mii);
	}

	mii.fState = GUI.BackgroundInput ? MFS_CHECKED : MFS_UNCHECKED;
	SetMenuItemInfo (GUI.hMenu, ID_EMULATION_BACKGROUNDINPUT, FALSE, &mii);

    mii.fState = GUI.BackgroundKeyHotkeys ? MFS_CHECKED : MFS_UNCHECKED;
    if (!GUI.BackgroundInput)
        mii.fState |= MFS_DISABLED;
    SetMenuItemInfo(GUI.hMenu, ID_INPUT_BACKGROUNDKEYBOARDHOTKEYS, FALSE, &mii);

    mii.fState = GUI.EnableRumble ? MFS_CHECKED : MFS_UNCHECKED;
    SetMenuItemInfo(GUI.hMenu, ID_INPUT_ENABLERUMBLE, FALSE, &mii);
    mii.fState = GUI.SwapRumbleMotors ? MFS_CHECKED : MFS_UNCHECKED;
    SetMenuItemInfo(GUI.hMenu, ID_INPUT_SWAPRUMBLEMOTORS, FALSE, &mii);

	UINT validFlag;
    ControllerOptionsFromControllers();

	validFlag = (((1<<SNES_JOYPAD) & GUI.ValidControllerOptions) && (!S9xMovieActive() || !S9xMovieGetFrameCounter())) ? MFS_ENABLED : MFS_DISABLED;
	// A port-2 device leaves Joypad #1 in port 1, so Joypad(s) stays checked with it
    mii.fState = validFlag | (GUI.ControllerOption == SNES_JOYPAD || Port2Device(GUI.ControllerOption) ? MFS_CHECKED : MFS_UNCHECKED);
    SetMenuItemInfo (GUI.hMenu, IDM_SNES_JOYPAD, FALSE, &mii);

	validFlag = (((1<<SNES_MULTIPLAYER5) & GUI.ValidControllerOptions) && (!S9xMovieActive() || !S9xMovieGetFrameCounter())) ? MFS_ENABLED : MFS_DISABLED;
    mii.fState = validFlag | (GUI.ControllerOption == SNES_MULTIPLAYER5 ? MFS_CHECKED : MFS_UNCHECKED);
    SetMenuItemInfo (GUI.hMenu, IDM_ENABLE_MULTITAP, FALSE, &mii);

	validFlag = (((1<<SNES_MULTIPLAYER8) & GUI.ValidControllerOptions) && (!S9xMovieActive() || !S9xMovieGetFrameCounter())) ? MFS_ENABLED : MFS_DISABLED;
    mii.fState = validFlag | (GUI.ControllerOption == SNES_MULTIPLAYER8 ? MFS_CHECKED : MFS_UNCHECKED);
    SetMenuItemInfo (GUI.hMenu, IDM_MULTITAP8, FALSE, &mii);

	validFlag = (((1<<SNES_MOUSE) & GUI.ValidControllerOptions) && (!S9xMovieActive() || !S9xMovieGetFrameCounter())) ? MFS_ENABLED : MFS_DISABLED;
    mii.fState = validFlag | (GUI.ControllerOption == SNES_MOUSE ? MFS_CHECKED : MFS_UNCHECKED);
    SetMenuItemInfo (GUI.hMenu, IDM_MOUSE_TOGGLE, FALSE, &mii);

	validFlag = (((1<<SNES_MOUSE_SWAPPED) & GUI.ValidControllerOptions) && (!S9xMovieActive() || !S9xMovieGetFrameCounter())) ? MFS_ENABLED : MFS_DISABLED;
    mii.fState = validFlag | (GUI.ControllerOption == SNES_MOUSE_SWAPPED ? MFS_CHECKED : MFS_UNCHECKED);
    SetMenuItemInfo (GUI.hMenu, IDM_MOUSE_SWAPPED, FALSE, &mii);

	validFlag = (((1<<SNES_SUPERSCOPE) & GUI.ValidControllerOptions) && (!S9xMovieActive() || !S9xMovieGetFrameCounter())) ? MFS_ENABLED : MFS_DISABLED;
    mii.fState = validFlag | (GUI.ControllerOption == SNES_SUPERSCOPE ? MFS_CHECKED : MFS_UNCHECKED);
    SetMenuItemInfo (GUI.hMenu, IDM_SCOPE_TOGGLE, FALSE, &mii);

	// "Show Crosshair" sub-item: only enabled when Super Scope is active, checked per visibility flag
    mii.fState = (GUI.ControllerOption == SNES_SUPERSCOPE ? MFS_ENABLED : MFS_DISABLED)
               | (GUI.SuperScopeCrosshairVisible ? MFS_CHECKED : MFS_UNCHECKED);
    SetMenuItemInfo (GUI.hMenu, IDM_SCOPE_SHOW_CROSSHAIR, FALSE, &mii);

	validFlag = (((1<<SNES_JUSTIFIER) & GUI.ValidControllerOptions) && (!S9xMovieActive() || !S9xMovieGetFrameCounter())) ? MFS_ENABLED : MFS_DISABLED;
    mii.fState = validFlag | (GUI.ControllerOption == SNES_JUSTIFIER ? MFS_CHECKED : MFS_UNCHECKED);
    SetMenuItemInfo (GUI.hMenu, IDM_JUSTIFIER, FALSE, &mii);

	validFlag = (((1<<SNES_JUSTIFIER_2) & GUI.ValidControllerOptions) && (!S9xMovieActive() || !S9xMovieGetFrameCounter())) ? MFS_ENABLED : MFS_DISABLED;
    mii.fState = validFlag | (GUI.ControllerOption == SNES_JUSTIFIER_2 ? MFS_CHECKED : MFS_UNCHECKED);
    SetMenuItemInfo (GUI.hMenu, IDM_JUSTIFIERS, FALSE, &mii);

	validFlag = (((1<<SNES_MACSRIFLE) & GUI.ValidControllerOptions) && (!S9xMovieActive() || !S9xMovieGetFrameCounter())) ? MFS_ENABLED : MFS_DISABLED;
    mii.fState = validFlag | (GUI.ControllerOption == SNES_MACSRIFLE ? MFS_CHECKED : MFS_UNCHECKED);
    SetMenuItemInfo (GUI.hMenu, IDM_MACSRIFLE_TOGGLE, FALSE, &mii);

	validFlag = (((1<<SNES_PACHINKO) & GUI.ValidControllerOptions) && (!S9xMovieActive() || !S9xMovieGetFrameCounter())) ? MFS_ENABLED : MFS_DISABLED;
    mii.fState = validFlag | (GUI.ControllerOption == SNES_PACHINKO ? MFS_CHECKED : MFS_UNCHECKED);
    SetMenuItemInfo (GUI.hMenu, ID_INPUT_PACHINKO_CONNECT, FALSE, &mii);

	// Input > TV Remote: none, Auto or the maker
	mii.fState = MFS_ENABLED | (GBTvRemoteVendor == S9X_TVREMOTE_AUTO ? MFS_CHECKED : MFS_UNCHECKED);
	SetMenuItemInfo (GUI.hMenu, ID_INPUT_TVREMOTE_AUTO, FALSE, &mii);
	for (int v = -1; v < S9xSGBTvRemoteVendorCount (); v++)
	{
		mii.fState = MFS_ENABLED | (GBTvRemoteVendor == v ? MFS_CHECKED : MFS_UNCHECKED);
		SetMenuItemInfo (GUI.hMenu, v < 0 ? ID_INPUT_TVREMOTE_OFF : ID_INPUT_TVREMOTE_VENDOR0 + v, FALSE, &mii);
	}

	// Input > Barcodes: Connect with any game loaded, Scan for a game that
	// reads its system's reader.
	const S9xBarcodeReader barcodeReader = S9xBarcodeReaderFor(!Settings.StopEmulation);
	mii.fState = (barcodeReader != S9X_BARCODE_NONE ? MFS_ENABLED : MFS_DISABLED) |
	             (S9xBarcodeReaderConnected() ? MFS_CHECKED : MFS_UNCHECKED);
	SetMenuItemInfo (GUI.hMenu, ID_INPUT_BARCODE_CONNECT, FALSE, &mii);
	const bool barcodeGame = S9xBarcodeReaderGameReads(barcodeReader);
	mii.fState = barcodeGame ? MFS_ENABLED : MFS_DISABLED;
	SetMenuItemInfo (GUI.hMenu, ID_INPUT_BARCODE_SCAN, FALSE, &mii);
	mii.fState = BarcodeRescanReady() ? MFS_ENABLED : MFS_DISABLED;
	SetMenuItemInfo (GUI.hMenu, ID_INPUT_BARCODE_RESCAN, FALSE, &mii);

	mii.fState = !Settings.StopEmulation ? MFS_ENABLED : MFS_DISABLED;
	SetMenuItemInfo (GUI.hMenu, ID_FILE_AVI_RECORDING, FALSE, &mii);

	memset(&mii, 0, sizeof(mii));
	mii.cbSize = sizeof(mii);
	mii.fMask = MIIM_STRING;

	mii.dwTypeData = (TCHAR *)(!GUI.AVIOut ? _L(TEXT("Start AVI Recording...")) : _L(TEXT("Stop AVI Recording")));
	SetMenuItemInfo (GUI.hMenu, ID_FILE_AVI_RECORDING, FALSE, &mii);

#ifdef KAILLERA_SUPPORT
	memset(&mii, 0, sizeof(mii));
	mii.cbSize = sizeof(mii);
	mii.fMask = MIIM_STATE;
	mii.fState = (KailleraClientIsPlaying() || KailleraClientGetState() >= KCLIENT_IN_GAME_ROOM)
		? MFS_ENABLED : MFS_DISABLED;
	SetMenuItemInfo(GUI.hMenu, ID_KAILLERA_END_GAME, FALSE, &mii);

	mii.fState = KailleraServerIsRunning() ? MFS_CHECKED : MFS_UNCHECKED;
	SetMenuItemInfo(GUI.hMenu, ID_KAILLERA_HOST_SERVER, FALSE, &mii);
#endif
}

static void ResetFrameTimer ()
{
	// determines if we can do sound sync
	GUI.AllowSoundSync = Settings.PAL ? Settings.FrameTime == Settings.FrameTimePAL : Settings.FrameTime == Settings.FrameTimeNTSC;
}

static bool LoadROMPlain(const TCHAR *filename)
{
	if (!filename || !*filename)
		return (FALSE);
	SetCurrentDirectory(S9xGetDirectoryT(ROM_DIR));
    if (Memory.LoadROM (_tToChar(filename)))
    {
		S9xStartCheatSearch (&Cheat);
		cheatSearchNarrowed = false;
		CheatSearchClearPrev();
        ReInitSound();
		ResetFrameTimer();
        return (TRUE);
    }
    return (FALSE);
}

static bool LoadROMMulti(const TCHAR *filename, const TCHAR *filename2)
{
	SetCurrentDirectory(S9xGetDirectoryT(ROM_DIR));
	if (Memory.LoadMultiCart(_tToChar(filename), _tToChar(filename2)))
	{
		S9xStartCheatSearch(&Cheat);
		cheatSearchNarrowed = false;
		CheatSearchClearPrev();
		ReInitSound();
		ResetFrameTimer();
		return (TRUE);
	}
	return (FALSE);
}

static void RemoveFromRecentGames (const TCHAR *filename)
{
	for (int i = 0; i < MAX_RECENT_GAMES_LIST_SIZE; i++)
	{
		if (lstrcmp (filename, GUI.RecentGames[i]) != 0)
			continue;

		for (int j = i; j < MAX_RECENT_GAMES_LIST_SIZE - 1; j++)
			lstrcpy (GUI.RecentGames[j], GUI.RecentGames[j + 1]);

		GUI.RecentGames[MAX_RECENT_GAMES_LIST_SIZE - 1][0] = TEXT('\0');
		break;
	}
}

// An MSU-1 pack handed over as a plain .zip can't work: LoadZip() picks the
// largest entry, which is a multi-megabyte .pcm track rather than the cartridge,
// and S9xMSU1OpenFile() only reaches into an archive named <rom>.msu1. Renaming
// the archive fixes both at once, so offer that instead of loading garbage.
static bool PromptRenameMSU1Pack (const TCHAR *filename, TCHAR *renamed)
{
	const TCHAR	*ext = _tcsrchr (filename, TEXT('.'));

	if (!ext || _tcsicmp (ext, TEXT(".zip")) != 0)
		return false;

	size_t	base_len = ext - filename;
	if (base_len + lstrlen (TEXT(".msu1")) >= MAX_PATH)
		return false;

	if (!S9xMSU1ZipHasMSU1Data (_tToChar (filename)))
		return false;

	memcpy (renamed, filename, base_len * sizeof(TCHAR));
	lstrcpy (renamed + base_len, TEXT(".msu1"));

	TCHAR	message[MAX_PATH * 2 + 256];

	if (GetFileAttributes (renamed) != INVALID_FILE_ATTRIBUTES)
	{
		_stprintf (message, TEXT("\"%s\" holds MSU-1 audio data, but \"%s\" already exists, so it can't be renamed.\n\nLoad that file instead, or unpack the archive and load the ROM from the folder."), filename, renamed);
		MessageBox (GUI.hWnd, message, _L(TEXT("MSU-1 Pack Detected")), MB_OK | MB_ICONEXCLAMATION);
		return false;
	}

	_stprintf (message, TEXT("\"%s\" holds MSU-1 audio data. SuperSnes9x can only stream MSU-1 tracks out of an archive named \".msu1\".\n\nRename it to \"%s\" and load it?"), filename, renamed);

	if (MessageBox (GUI.hWnd, message, _L(TEXT("MSU-1 Pack Detected")), MB_YESNO | MB_ICONQUESTION) != IDYES)
		return false;

	if (!MoveFile (filename, renamed))
	{
		_sntprintf_s(message, _countof(message), _TRUNCATE, _L(TEXT("Couldn't rename \"%s\". Check that the folder is writable.")), filename);
		MessageBox (GUI.hWnd, message, _L(TEXT("MSU-1 Pack Detected")), MB_OK | MB_ICONEXCLAMATION);
		return false;
	}

	// the .zip is gone now, so don't leave it behind in the recent list
	RemoveFromRecentGames (filename);

	return true;
}

static bool LoadROM(const TCHAR *filename, const TCHAR *filename2 /*= NULL*/) {

#ifdef NETPLAY_SUPPORT
	if (Settings.NetPlay && !Settings.NetPlayServer)
	{
		S9xMessage (S9X_INFO, S9X_NETPLAY_NOT_SERVER,
			WINPROC_DISCONNECT);
		return false;
	}
#endif

	// The Color Correction dialog is laid out for the console that was loaded
	// when it opened, and this load may bring another. It goes, keeping
	// whatever was set: everything in it is already live.
	if (s_hColorDlg)
	{
		s_colorDlgUserClose = true;
		DestroyWindow(s_hColorDlg);
	}

	// The Barcodes dialog shows the cards of the reader this load may replace.
	WinCloseBarcodeDialog();

	TCHAR	msu1_renamed[MAX_PATH];

	if (!filename2 && filename && PromptRenameMSU1Pack (filename, msu1_renamed))
		filename = msu1_renamed;

	if (!Settings.StopEmulation) {
		// A split session belongs to the outgoing game: fold it (and save
		// its seat batteries) before the paths change under it. A master
		// swapping its cartridge likewise ends a socket session outright.
		if (S9xSGBSplitActive ()) WinStopGBSplit ();
		WinGBLinkMasterUnplug ();
		Memory.SaveSRAM (S9xGetFilename (".srm", SRAM_DIR).c_str());
		S9xSaveCheatFile (S9xGetFilename (".cht", CHEAT_DIR).c_str());
#ifdef RETROACHIEVEMENTS_SUPPORT
		RA_OnCloseROM();
#endif
	}

	if(filename2)
		Settings.StopEmulation = !LoadROMMulti(filename, filename2);
	else
		Settings.StopEmulation = !LoadROMPlain(filename);

	if (!Settings.StopEmulation) {
		bool8 loadedSRAM = Memory.LoadSRAM (S9xGetFilename (".srm", SRAM_DIR).c_str());
		if(!loadedSRAM) // help migration from earlier Snes9x versions by checking ROM directory for savestates
			loadedSRAM = Memory.LoadSRAM (S9xGetFilename (".srm", ROMFILENAME_DIR).c_str());

		// A linked player past the first with no .savN of its own would start
		// on the index-less .sav the GB core pre-seeds; back to power-on $FF.
		if (!loadedSRAM && Settings.GBLinkPlayerIndex > 1 &&
		    S9xSGBIsActive () && S9xSGBHasBattery ())
		{
			unsigned char *sram = S9xSGBGetSRAM ();
			const size_t   size = S9xSGBGetSRAMSize ();
			if (sram && size) memset (sram, 0xFF, size);
		}
		if(!filename2) // no recent for multi cart
			S9xAddToRecentGames (filename);
		CheckDirectoryIsWritable (S9xGetFilename (".---", SNAPSHOT_DIR).c_str());

#ifdef NETPLAY_SUPPORT
		if (NPServer.SendROMImageOnConnect)
			S9xNPServerQueueSendingROMImage ();
		else
			S9xNPServerQueueSendingLoadROMRequest (Memory.ROMName);
#endif
        if(GUI.rewindBufferSize)
		{
		#if !_WIN64
			if (GUI.rewindBufferSize > 1024) GUI.rewindBufferSize = 1024;
		#endif
            stateMan.init(GUI.rewindBufferSize * 1024 * 1024);
		}
#ifdef RETROACHIEVEMENTS_SUPPORT
		// No session for a cart that cannot run for want of its BIOS.
		if (!S9xBiosMissing())
			RA_OnLoadROM();
#endif

		// The loaded ROM decides the mode, and the mode can invalidate the
		// playback rate (32040 "SNES native" means nothing in BIOS-less
		// GB/GBC). A driver-unsupported rate from a hand-edited config is
		// caught here too. Fall back to 48 kHz rather than play nothing.
		if (!RateSupportedByDriver(Settings.SoundPlaybackRate, GUI.SoundDriver) ||
		    !RateUsefulForMode(Settings.SoundPlaybackRate))
		{
			Settings.SoundPlaybackRate = 48000;
			ReInitSound();
			S9xMessage(S9X_INFO, 0, "Playback rate not usable here - switched to 48 kHz");
		}

		// The console may have changed with the load, and the two picture
		// sizes are far apart.
		WinApplyContentWindowSize();

		// A peer whose cartridge change unplugged the cable dials back
		// in; the master is still listening. First loads keep the link
		// and fall through the already-on-the-wire guard.
		WinAutoStartGBLinkPeer ();
	}

	if(GUI.ControllerOption == SNES_SUPERSCOPE || GUI.ControllerOption == SNES_MACSRIFLE)
		SetCursor (GUI.GunSight);
	else {
		SetCursor (GUI.Arrow);
		GUI.CursorTimer = 60;
	}
	Settings.Paused = false;
    S9xRestoreWindowTitle();

	if (GUI.FullscreenOnOpen)
	{
		if (!GUI.FullScreen && !GUI.EmulatedFullscreen)
			ToggleFullScreen();
		SetMenu(GUI.hWnd, NULL);
	}

	ToolWindows_OnContentChanged();
	return !Settings.StopEmulation;
}

// Load the running game from its file(s) again, the way File -> Load Game or
// Load MultiCart did, for what only a load reads: the BIOS Manager's paths.
static bool ReloadLoadedGame ()
{
	std::string a, b;
	if (Settings.GBRomPath[0])
		a = Settings.GBRomPath;
	else if (Multi.fileNameB[0])
	{
		// Only a two-file load fills slot B's name; a cart paired with its
		// BIOS by the loader has just A, and reloads as a single file.
		a = Multi.fileNameA;
		b = Multi.fileNameB;
	}
	else
		a = Memory.ROMFilename;
	if (a.empty() && b.empty())
		return false;

	TCHAR wa[_MAX_PATH], wb[_MAX_PATH];
	Utf8ToWide ua(a.c_str()), ub(b.c_str());
	_tcsncpy(wa, ua, _MAX_PATH - 1);
	_tcsncpy(wb, ub, _MAX_PATH - 1);
	wa[_MAX_PATH - 1] = wb[_MAX_PATH - 1] = 0;

	RestoreGUIDisplay();
	const bool ok = LoadROM(wa, b.empty() ? NULL : wb);
	if (ok)
		S9xReset();
	RestoreSNESDisplay();
	return ok;
}

bool8 S9xLoadROMImage (const TCHAR *string)
{
    RestoreGUIDisplay ();
    const TCHAR *loadFmt = _L(TEXT("The NetPlay server is requesting you load the following game:\n '%s'"));
    const int bufLen = lstrlen (loadFmt) + lstrlen (string) + 16;
    TCHAR *buf = new TCHAR [bufLen];
    _sntprintf_s (buf, bufLen, _TRUNCATE, loadFmt, string);

    MessageBox (GUI.hWnd, buf,
		SNES9X_INFO,
		MB_OK | MB_ICONINFORMATION);

    delete buf;

    TCHAR FileName [_MAX_PATH];

	if(DoOpenRomDialog(FileName)) {
        return LoadROM(FileName);
    }
    else
        return (FALSE);

    return (TRUE);
}

/*****************************************************************************/
#ifdef NETPLAY_SUPPORT
void EnableServer (bool8 enable)
{
    if (enable != Settings.NetPlayServer)
    {
        if (Settings.NetPlay && !Settings.NetPlayServer)
        {
            Settings.NetPlay = FALSE;
            S9xNPDisconnect ();
        }

        if (enable)
        {
            S9xSetPause (PAUSE_NETPLAY_CONNECT);
            Settings.NetPlayServer = S9xNPStartServer (Settings.Port);
            Sleep (1000);

            if (!S9xNPConnectToServer ("127.0.0.1", Settings.Port,
				Memory.ROMName))
            {
                S9xClearPause (PAUSE_NETPLAY_CONNECT);
            }
        }
        else
        {
            Settings.NetPlayServer = FALSE;
            S9xNPStopServer ();
        }
    }
}
#endif

void S9xAddToRecentGames (const TCHAR *filename)
{
    // Make sure its not in the list already
    int i;
	for(i = 0; i < MAX_RECENT_GAMES_LIST_SIZE; i++)
        if (!*GUI.RecentGames[i] || lstrcmp (filename, GUI.RecentGames[i]) == 0)
            break;

	const bool underMax = (i < MAX_RECENT_GAMES_LIST_SIZE);
	if(underMax && *GUI.RecentGames[i])
	{
		// Already the most recent one: the list, the menu and the jump list
		// all say so already, so there is nothing to rebuild.
		if (i == 0)
			return;

		// It is in the list, move it to the head of the list.
		TCHAR temp [MAX_PATH];
		lstrcpy(temp, GUI.RecentGames[i]);
		for(int j = i; j > 0; j--)
			lstrcpy(GUI.RecentGames[j], GUI.RecentGames[j-1]);

		lstrcpy(GUI.RecentGames[0], temp);
	}
	else
	{
		// Not in the list, add it.
		if(underMax)
			// Extend the recent game list length by 1.
			memmove(&GUI.RecentGames[1], &GUI.RecentGames[0], MAX_PATH*i*sizeof(TCHAR));
		else
			// Throw the last item off the end of the list
			memmove(&GUI.RecentGames[1], &GUI.RecentGames[0], MAX_PATH*(i-1)*sizeof(TCHAR));

		lstrcpy(GUI.RecentGames[0], filename);

		WinSaveConfigFile();
	}

    S9xSetRecentGames();
}

void S9xRemoveFromRecentGames (int i)
{
	if (*GUI.RecentGames [i])
	{
		for (int j = i; j < MAX_RECENT_GAMES_LIST_SIZE-1; j++)
			lstrcpy(GUI.RecentGames [j], GUI.RecentGames [j + 1]);
		*GUI.RecentGames [MAX_RECENT_GAMES_LIST_SIZE-1] = TEXT('\0');

		S9xSetRecentGames ();
	}
}

#ifdef UNICODE

/* OV2: We need dynamic binding to this function as it is not present in
   windows versions < vista. Since the jumplist is a win7 feature this
   is not a problem.
*/
typedef HRESULT (STDAPICALLTYPE *SHCIFPN) (__in PCWSTR pszPath, __in_opt IBindCtx *pbc, __in REFIID riid, __deref_out void **ppv);

/* The shell's jump-list rebuild costs about a third of a second of COM work,
   and it used to run on the GUI thread inside every ROM load, where the user
   sees it as the new game taking that long to appear. It runs on this worker
   instead, over a snapshot of the list; requests coalesce, so a burst of loads
   rebuilds once.
*/
static HANDLE           s_jumplist_thread = NULL;
static HANDLE           s_jumplist_wake   = NULL;   // auto-reset: coalesces
static HANDLE           s_jumplist_quit   = NULL;
static CRITICAL_SECTION s_jumplist_lock;
static bool             s_jumplist_ready  = false;
static TCHAR            s_jumplist_games[MAX_RECENT_GAMES_LIST_SIZE][MAX_PATH];
static UINT             s_jumplist_max    = 0;

HRESULT Win7_JLSetRecentGames(ICustomDestinationList *pcdl, IObjectArray *poaRemoved, UINT maxSlots)
{
    IObjectCollection *poc;

	HMODULE S32dll = GetModuleHandle(TEXT("shell32.dll"));
	SHCIFPN SHCreateIFPN = (SHCIFPN)GetProcAddress(S32dll,"SHCreateItemFromParsingName");
	if(!SHCreateIFPN) {
		return S_FALSE;
	}
	HRESULT hr = CoCreateInstance
                    (CLSID_EnumerableObjectCollection,
                    NULL,
                    CLSCTX_INPROC_SERVER,
                    IID_PPV_ARGS(&poc));
    if (SUCCEEDED(hr)) {
		// Read the snapshot the GUI thread left, never GUI.RecentGames: this
		// runs on the jump-list worker.
		TCHAR games[MAX_RECENT_GAMES_LIST_SIZE][MAX_PATH];
		UINT  max_list;
		EnterCriticalSection(&s_jumplist_lock);
		memcpy(games, s_jumplist_games, sizeof(games));
		max_list = MIN(maxSlots, s_jumplist_max);
		LeaveCriticalSection(&s_jumplist_lock);

		for (UINT i = 0; i < max_list && *games[i]; i++) {
            IShellItem *psi;
			if(SUCCEEDED(SHCreateIFPN(games[i],NULL,IID_PPV_ARGS(&psi)))) {
                hr = poc->AddObject(psi);
                psi->Release();
            }
        }

        IObjectArray *poa;
        hr = poc->QueryInterface(IID_PPV_ARGS(&poa));
        if (SUCCEEDED(hr)) {
            hr = pcdl->AppendCategory(TEXT("ROMs"), poa);
            poa->Release();
        }
        poc->Release();
    }
    return hr;
}

void Win7_CreateJumpList()
{
    ICustomDestinationList *pcdl;
    HRESULT hr = CoCreateInstance(
                    CLSID_DestinationList,
                    NULL,
                    CLSCTX_INPROC_SERVER,
                    IID_PPV_ARGS(&pcdl));
    if (SUCCEEDED(hr)) {
        UINT maxSlots;
        IObjectArray *poaRemoved;
        hr = pcdl->BeginList(&maxSlots, IID_PPV_ARGS(&poaRemoved));
        if (SUCCEEDED(hr)) {
            hr = Win7_JLSetRecentGames(pcdl, poaRemoved,maxSlots);
            if (SUCCEEDED(hr)) {
                hr = pcdl->CommitList();
            }
            poaRemoved->Release();
        }
		pcdl->Release();
    }
}

static DWORD WINAPI Win7_JumpListThread (LPVOID)
{
	HANDLE waits[2] = { s_jumplist_quit, s_jumplist_wake };

	// The shell objects are used entirely within this thread, so it gets its
	// own apartment.
	CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
	while (WaitForMultipleObjects(2, waits, FALSE, INFINITE) == WAIT_OBJECT_0 + 1)
		Win7_CreateJumpList();
	CoUninitialize();
	return 0;
}

// Publish the current recent list to the worker. GUI thread only.
void Win7_QueueJumpListUpdate ()
{
	if (!s_jumplist_ready)
	{
		InitializeCriticalSection(&s_jumplist_lock);
		s_jumplist_ready = true;
	}

	EnterCriticalSection(&s_jumplist_lock);
	for (int i = 0; i < MAX_RECENT_GAMES_LIST_SIZE; i++)
		lstrcpyn(s_jumplist_games[i], GUI.RecentGames[i], MAX_PATH);
	s_jumplist_max = (UINT)GUI.MaxRecentGames;
	LeaveCriticalSection(&s_jumplist_lock);

	static bool worker_failed = false;
	if (!s_jumplist_thread && !worker_failed)
	{
		s_jumplist_wake = CreateEvent(NULL, FALSE, FALSE, NULL);
		s_jumplist_quit = CreateEvent(NULL, TRUE,  FALSE, NULL);
		if (s_jumplist_wake && s_jumplist_quit)
			s_jumplist_thread = CreateThread(NULL, 0, Win7_JumpListThread, NULL, 0, NULL);
		if (!s_jumplist_thread)
		{
			if (s_jumplist_wake) { CloseHandle(s_jumplist_wake); s_jumplist_wake = NULL; }
			if (s_jumplist_quit) { CloseHandle(s_jumplist_quit); s_jumplist_quit = NULL; }
			worker_failed = true;   // don't retry on every load
		}
	}

	if (!s_jumplist_thread)
	{
		// No worker: better a slow jump list than none.
		Win7_CreateJumpList();
		return;
	}

	SetEvent(s_jumplist_wake);
}

// Let an in-flight rebuild finish rather than having the shell see a half
// written list, then drop the worker.
void Win7_ShutdownJumpList ()
{
	if (!s_jumplist_thread)
		return;

	SetEvent(s_jumplist_quit);
	WaitForSingleObject(s_jumplist_thread, 3000);
	CloseHandle(s_jumplist_thread);
	s_jumplist_thread = NULL;
	CloseHandle(s_jumplist_wake); s_jumplist_wake = NULL;
	CloseHandle(s_jumplist_quit); s_jumplist_quit = NULL;
}
#endif

void S9xSetRecentGames ()
{
    HMENU file = GetSubMenu (GUI.hMenu, 0);
    if (file)
    {
        HMENU recent = GetSubMenu (file, 1);
        if (recent)
        {
            MENUITEMINFO mii;
            TCHAR name [256 + 10];
            int i;

            // Clear out the menu first
            for (i = GetMenuItemCount (recent) - 1; i >= 0; i--)
                RemoveMenu (recent, i, MF_BYPOSITION);

            mii.cbSize = sizeof (mii);
            mii.fMask = MIIM_TYPE | MIIM_DATA | MIIM_STATE | MIIM_ID;
            mii.fType = MFT_STRING;
            mii.fState = MFS_UNCHECKED;

            for (i = 0; i < MAX_RECENT_GAMES_LIST_SIZE && i < GUI.MaxRecentGames && *GUI.RecentGames [i]; i++)
            {
                // Build up a menu item string in the form:
                // 1. <basename of ROM image name>

                _stprintf (name, TEXT("&%c. "), i < 9 ? '1' + i : 'A' + i - 9);

				// append the game title to name, with formatting modifications as necessary
				{
					TCHAR baseName [256];
					lstrcpy (baseName, _tFromChar(S9xBasename (std::string(_tToChar(GUI.RecentGames [i]))).c_str()));
					int pos = lstrlen (name), baseNameLen = lstrlen (baseName);
					for (int j = 0; j < baseNameLen ; j++)
					{
						TCHAR c = baseName [j];
						name [pos++] = c;

						// & is a special character in Windows menus,
						// so we have to change & to && when copying over the game title
						// otherwise "Pocky & Rocky (U).smc" will show up as "Pocky _Rocky (U).smc", for example
						if(c == TEXT('&'))
							name [pos++] = TEXT('&');
					}
					name [pos] = TEXT('\0');
				}

				mii.dwTypeData = name;
                mii.cch = lstrlen (name) + 1;
                mii.wID = 0xFF00 + i;

                InsertMenuItem (recent, 0xFF00 + i, FALSE, &mii);
            }

			if (i > 0)
			{
				MENUITEMINFO mii_sep = mii;
				mii_sep.fMask = MIIM_TYPE;
				mii_sep.fType = MFT_SEPARATOR;
				InsertMenuItem(recent, 0xFF00 + i + 1, FALSE, &mii_sep);

				mii.dwTypeData = (LPTSTR)_L(TEXT("Clear List"));
				mii.cch = lstrlen(mii.dwTypeData) + 1;
				mii.wID = 0xFF00 + MAX_RECENT_GAMES_LIST_SIZE;
				InsertMenuItem(recent, mii.wID, FALSE, &mii);
			}
#ifdef UNICODE
			Win7_QueueJumpListUpdate();
#endif
        }
    }
}

RECT GetWindowMargins(HWND hwnd, UINT width)
{
	RECT rcMargins = {0,0,0,0};

	AdjustWindowRectEx(&rcMargins, GetWindowStyle(hwnd), !GUI.HideMenu, GetWindowExStyle(hwnd));

	rcMargins.left = abs(rcMargins.left);
	rcMargins.top = abs(rcMargins.top);

	if (!GUI.HideMenu) {
		// WM_NCCALCSIZE takes a window rect, and `width` is the client width
		// the caller wants -- measuring the menu at the narrower width makes
		// it wrap a row early and returns a margin the window never needs.
		RECT rcTemp = {0,0,(LONG)(width + rcMargins.left + rcMargins.right),0x7FFF}; // 0x7FFF="Infinite" height
		SendMessage(hwnd, WM_NCCALCSIZE, FALSE, (LPARAM)&rcTemp);

		// Adjust our previous calculation to compensate for menu
		// wrapping.
		rcMargins.top = rcTemp.top;
	}

	return rcMargins;
}

// Only the drag border and the maximize box go away -- programmatic resizes
// (the Window size menu, fullscreen) still work.
void WinApplyResizeLock()
{
	if (!GUI.hWnd || GUI.FullScreen || GUI.EmulatedFullscreen)
		return;

	const DWORD style = (DWORD)GetWindowLongPtr(GUI.hWnd, GWL_STYLE);
	const DWORD wanted = GUI.DisableResize
		? (style & ~(WS_THICKFRAME | WS_MAXIMIZEBOX))
		: (style | WS_THICKFRAME | WS_MAXIMIZEBOX);
	if (wanted == style)
		return;

	RECT client;
	GetClientRect(GUI.hWnd, &client);
	SetWindowLongPtr(GUI.hWnd, GWL_STYLE, (LONG_PTR)wanted);

	// the frame thickness changes with the style, so keep the picture the
	// same size rather than the window
	RECT margins = GetWindowMargins(GUI.hWnd, client.right);
	SetWindowPos(GUI.hWnd, NULL, 0, 0,
		client.right + margins.left + margins.right,
		client.bottom + margins.top + margins.bottom,
		SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

// Fullscreen owns the z-order while it lasts, so leaving it re-applies this.
void WinApplyAlwaysOnTop()
{
	if (!GUI.hWnd || GUI.FullScreen)
		return;

	SetWindowPos(GUI.hWnd, GUI.AlwaysOnTop ? HWND_TOPMOST : HWND_NOTOPMOST,
		0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

// A Game Boy picture is 160x144 and a SNES one 256x224, so a window sized for
// one leaves the other stretched or shrunk. Each console keeps its own size:
// loading content of the other kind stores the size the window had and takes
// back the size that console was last given. A console with no size yet keeps
// the zoom the window is already at, rather than jumping to some default.
void WinApplyContentWindowSize()
{
	// Fullscreen runs the window at the display's size and restores the
	// windowed one on the way out, which is where this runs again.
	if (!GUI.hWnd || GUI.FullScreen || GUI.EmulatedFullscreen)
		return;

	const bool gb      = (Settings.SuperGameBoy != FALSE);
	const int  content = gb ? 1 : 0;

	// The same console can come back wider or narrower, widescreen on or off.
	const int  columns = gb ? 0 : S9xWidescreenColumns();
	if (content == GUI.WindowSizedFor)
	{
		if (columns != GUI.WindowColumns && WinFollowContentWidth())
			GUI.WindowColumns = columns;
		return;
	}
	const int hadColumns = GUI.WindowColumns;
	GUI.WindowColumns = 0;

	RECT client;
	GetClientRect(GUI.hWnd, &client);
	const bool maximized = IsZoomed(GUI.hWnd) != 0;

	// what the console we are leaving had, so it comes back to this
	if (!maximized && client.right > 0 && client.bottom > 0)
	{
		if (GUI.WindowSizedFor == 1)
		{
			GUI.WindowSizeGBW = client.right;
			GUI.WindowSizeGBH = client.bottom;
		}
		else
		{
			// In the SNES's own shape; a wide cart's window is that scaled.
			GUI.WindowSizeSnesW = (int)((double)client.right * SNES_WIDTH / (SNES_WIDTH + 2 * hadColumns) + 0.5);
			GUI.WindowSizeSnesH = client.bottom;
		}
	}

	const int wasFor = GUI.WindowSizedFor;
	GUI.WindowSizedFor = content;

	// a maximized window letterboxes the picture, so leave it maximized
	if (maximized)
		return;

	int width  = gb ? GUI.WindowSizeGBW : GUI.WindowSizeSnesW;
	int height = gb ? GUI.WindowSizeGBH : GUI.WindowSizeSnesH;

	unsigned int contentW, contentH;
	WinGetContentSize(&contentW, &contentH);

	if (width <= 0 || height <= 0)
	{
		// never sized for this console: carry over the zoom, measured off the
		// picture the window was holding until now
		unsigned int wasW, wasH;
		WinGetContentSizeFor(wasFor == 1, &wasW, &wasH);
		const int had = (int)wasW;
		int factor = (had > 0 && client.right > 0)
		           ? (client.right + had / 2) / had : 2;
		if (factor < 1)  factor = 1;
		if (factor > 10) factor = 10;
		width  = (int)contentW * factor;
		height = (int)contentH * factor;
	}

	RECT margins = GetWindowMargins(GUI.hWnd, width);
	SetWindowPos(GUI.hWnd, NULL, 0, 0,
		width + margins.left + margins.right,
		height + margins.top + margins.bottom,
		SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);

	// A stored size is the SNES's own shape; a wide cart needs it wider.
	if (columns && WinFollowContentWidth())
		GUI.WindowColumns = columns;
}

// The widescreen switch changes the picture's width but not its height:
// keep the zoom the window is at and let it grow or shrink sideways.
static bool WinFollowContentWidth ()
{
	if (!GUI.hWnd || GUI.FullScreen || GUI.EmulatedFullscreen || IsZoomed(GUI.hWnd))
		return (false);

	RECT client;
	GetClientRect(GUI.hWnd, &client);

	unsigned int contentW, contentH;
	WinGetContentSize(&contentW, &contentH);
	if (client.bottom <= 0 || contentH == 0)
		return (false);

	const int width = (int)((double)contentW * client.bottom / contentH + 0.5);
	RECT margins = GetWindowMargins(GUI.hWnd, width);
	SetWindowPos(GUI.hWnd, NULL, 0, 0,
		width + margins.left + margins.right,
		client.bottom + margins.top + margins.bottom,
		SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
	return (true);
}

void WinDeleteRecentGamesList ()
{
	for(int i=0;i<MAX_RECENT_GAMES_LIST_SIZE;i++)
		GUI.RecentGames[i][0]=TEXT('\0');
}

BOOL CreateToolTip(int toolID, HWND hDlg, const TCHAR* pText)
{
    // toolID:  the resource ID of the control.
    // hDlg:    the handle of the dialog box.
    // pText:   the text that appears in the tooltip.
    // g_hInst: the global instance handle.

    if (!toolID || !hDlg || !pText)
    {
        return FALSE;
    }
    // Get the window of the tool.
    HWND hwndTool = GetDlgItem(hDlg, toolID);

    // Create the tooltip.
    HWND hwndTip = CreateWindowEx(NULL, TOOLTIPS_CLASS, NULL,
                              WS_POPUP |TTS_ALWAYSTIP | TTS_BALLOON,
                              CW_USEDEFAULT, CW_USEDEFAULT,
                              CW_USEDEFAULT, CW_USEDEFAULT,
                              hDlg, NULL,
                              g_hInst, NULL);

   if (!hwndTool || !hwndTip)
   {
       return FALSE;
   }

    // Associate the tooltip with the tool.
    TOOLINFO toolInfo = { 0 };
    toolInfo.cbSize = sizeof(toolInfo);
    toolInfo.hwnd = hDlg;
    toolInfo.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    toolInfo.uId = (UINT_PTR)hwndTool;
    toolInfo.lpszText = (LPTSTR)pText;
    SendMessage(hwndTip, TTM_ADDTOOL, 0, (LPARAM)&toolInfo);

    // Cap the width so long text wraps instead of stretching across the screen.
    // This message doubles as the switch into multiline mode, so embedded '\n'
    // still breaks where it says to.
    HDC hdc = GetDC(hDlg);
    int dpi = hdc ? GetDeviceCaps(hdc, LOGPIXELSX) : 96;
    if (hdc)
        ReleaseDC(hDlg, hdc);
    SendMessage(hwndTip, TTM_SETMAXTIPWIDTH, 0, MulDiv(320, dpi, 96));

    return TRUE;
}

void UpdateAudioDeviceDropdown(HWND hCtl)
{
    std::vector<std::wstring> device_list = GetAvailableSoundDevices();

    ComboBox_ResetContent(hCtl);

    int num_devices = device_list.size();

    if (!num_devices)
    {
        ComboBox_AddString(hCtl, _L(_T("Default")));
    }
    else
    {
        for (int i = 0; i < num_devices; i++)
        {
            ComboBox_AddString(hCtl, device_list[i].c_str());
        }
    }
}

// Which sliders apply, and what the master pair is called. The dialog is
// modeless, so the ROM can change under it — a timer re-runs this and it
// no-ops until the mode actually differs (redoing it every tick flickers).
#define SOUNDCONF_MODE_TIMER_ID 1

static bool s_soundConfBios = false;
static bool s_soundConfGb   = false;
static bool s_soundConfCart = false;
static unsigned int s_soundConfRate = 0;

static const struct { unsigned int rate; const TCHAR *label; } PlaybackRates[] = {
    {  8000, TEXT("8 KHz")  },
    { 11025, TEXT("11 KHz") },
    { 16000, TEXT("16 KHz") },
    { 22050, TEXT("22 KHz") },
    { 30000, TEXT("30 KHz") },
    { 32000, TEXT("32 KHz") },
    { 32040, TEXT("32040 Hz (SNES native)") },
    { 35000, TEXT("35 KHz") },
    { 44100, TEXT("44 KHz") },
    { 48000, TEXT("48 KHz") },
};

// XAudio2 processes on a fixed 10 ms quantum, and a source voice created with
// XAUDIO2_VOICE_NOSRC (as ours is) must produce a whole number of samples per
// quantum: CreateSourceVoice fails with XAUDIO2_E_INVALID_CALL for any rate
// that is not a multiple of 100 (verified empirically -- the mastering voice
// itself accepts them all). In a release build that failure is silent
// (DXTRACE_ERR_MSGBOX compiles away), leaving no audio at all; 11025 and
// 22050 have always been broken this way on XAudio2. WaveOut passes the rate
// straight to waveOutOpen and has no such limit.
static bool RateSupportedByDriver(unsigned int rate, int driver)
{
    if (driver == WIN_XAUDIO2_SOUND_DRIVER)
        return (rate % 100) == 0;
    return true;
}

// 32040 exists to bypass the SNES resampler; in BIOS-less GB/GBC there is no
// resampler in the path and no SPC, so "SNES native" would be a nonsense
// offer. SGB BIOS mode keeps it: the SPC stream mixed under the GB does go
// through the resampler.
static bool RateUsefulForMode(unsigned int rate)
{
    if (rate == 32040 && (Settings.SuperGameBoy && !Settings.SGB_BIOSModeActive))
        return false;
    return true;
}

// (Re)fill the playback-rate list for a driver, keeping `want` selected if it
// survives the filter and falling back to 48 KHz if it does not.
static void SoundConfFillRates(HWND hDlg, int driver, unsigned int want)
{
    SendDlgItemMessage(hDlg, IDC_RATE, CB_RESETCONTENT, 0, 0);
    int sel = -1, fallback = 0;
    for (int i = 0; i < (int)COUNT(PlaybackRates); i++)
    {
        if (!RateSupportedByDriver(PlaybackRates[i].rate, driver) ||
            !RateUsefulForMode(PlaybackRates[i].rate))
            continue;
        int pos = (int)SendDlgItemMessage(hDlg, IDC_RATE, CB_ADDSTRING, 0,
                                          (LPARAM)PlaybackRates[i].label);
        SendDlgItemMessage(hDlg, IDC_RATE, CB_SETITEMDATA, pos, PlaybackRates[i].rate);
        if (PlaybackRates[i].rate == want)     sel = pos;
        if (PlaybackRates[i].rate == 48000)    fallback = pos;
    }
    SendDlgItemMessage(hDlg, IDC_RATE, CB_SETCURSEL, sel >= 0 ? sel : fallback, 0);
}

// Playback rate for the CURRENT combo selection, which is what the enable
// state has to follow -- Settings.SoundPlaybackRate is only written on OK.
// Falls back to the committed value before the combo has been filled in.
static unsigned int SoundConfSelectedRate(HWND hDlg)
{
    LRESULT sel = SendDlgItemMessage(hDlg, IDC_RATE, CB_GETCURSEL, 0, 0);
    if (sel < 0)
        return Settings.SoundPlaybackRate;
    return (unsigned int)SendDlgItemMessage(hDlg, IDC_RATE, CB_GETITEMDATA, sel, 0);
}

// SGB Mix > Speaker: only while a cart with its own speaker is loaded. Showing it
// widens SGB Mix by a column and moves everything right of it (Gain, Sound
// Quality, the buttons) over; hiding it puts them back.
static void SoundConfShowCart(HWND hDlg, bool show)
{
    if (show == s_soundConfCart)
        return;
    s_soundConfCart = show;

    RECT col = { 0, 0, 54, 0 };
    MapDialogRect(hDlg, &col);
    const int dx = show ? col.right : -col.right;

    const int cart[4] = { IDC_SLIDER_VOLUME_CART, IDC_EDIT_VOLUME_CART,
                          IDC_STATIC_CART_LABEL, IDC_STATIC_CART_PCT };
    RECT gain;
    GetWindowRect(GetDlgItem(hDlg, IDC_GROUP_GAIN), &gain);
    MapWindowPoints(NULL, hDlg, (POINT *)&gain, 2);
    HWND mix = GetDlgItem(hDlg, IDC_GROUP_SGB_MIX);
    for (HWND child = GetWindow(hDlg, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
    {
        const int id = GetDlgCtrlID(child);
        if (id == cart[0] || id == cart[1] || id == cart[2] || id == cart[3])
            continue;
        RECT r;
        GetWindowRect(child, &r);
        MapWindowPoints(NULL, hDlg, (POINT *)&r, 2);
        if (child == mix)
            SetWindowPos(child, NULL, 0, 0, r.right - r.left + dx, r.bottom - r.top,
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        else if (r.left >= gain.left)
            SetWindowPos(child, NULL, r.left + dx, r.top, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    RECT win;
    GetWindowRect(hDlg, &win);
    SetWindowPos(hDlg, NULL, 0, 0, win.right - win.left + dx, win.bottom - win.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    for (int id : cart)
        ShowWindow(GetDlgItem(hDlg, id), show ? SW_SHOW : SW_HIDE);
    RedrawWindow(hDlg, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

static void SoundConfUpdateModeState(HWND hDlg, bool force)
{
    const bool bios_mode = Settings.SGB_BIOSModeActive ? true : false;
    const bool gb_active = (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive) ? true : false;
    const unsigned int rate = SoundConfSelectedRate(hDlg);
    SoundConfShowCart(hDlg, gb_active && S9xSGBCartHasSpeaker());
    if (!force && bios_mode == s_soundConfBios && gb_active == s_soundConfGb &&
        rate == s_soundConfRate)
        return;
    const bool mode_moved = (bios_mode != s_soundConfBios || gb_active != s_soundConfGb);
    s_soundConfBios = bios_mode;
    s_soundConfGb   = gb_active;
    s_soundConfRate = rate;

    // A mode change can invalidate entries in the rate list (32040 in
    // BIOS-less GB), so rebuild it around the current selection.
    if (mode_moved && !force)
    {
        int driver = (int)SendDlgItemMessage(hDlg, IDC_DRIVER, CB_GETITEMDATA,
                        SendDlgItemMessage(hDlg, IDC_DRIVER, CB_GETCURSEL, 0, 0), 0);
        SoundConfFillRates(hDlg, driver, rate);
    }

    // SPC slider only matters in SGB1/SGB2 BIOS mode (the SPC stream is
    // discarded in BIOS-less .gb/.gbc). The GB slider applies in both
    // BIOS and BIOS-less modes: in BIOS mode as the GB side of the
    // SPC+GB mix, in BIOS-less mode as a pre-master attenuation on the
    // GB-only buffer so the user can balance GB vs SNES independently
    // when switching between cartridges.
    const BOOL bios = bios_mode ? TRUE : FALSE;
    const BOOL gb   = gb_active ? TRUE : FALSE;
    EnableWindow(GetDlgItem(hDlg, IDC_SLIDER_VOLUME_SPC), bios);
    EnableWindow(GetDlgItem(hDlg, IDC_EDIT_VOLUME_SPC),   bios);
    EnableWindow(GetDlgItem(hDlg, IDC_STATIC_SPC_LABEL),  bios);
    EnableWindow(GetDlgItem(hDlg, IDC_STATIC_SPC_PCT),    bios);
    EnableWindow(GetDlgItem(hDlg, IDC_SLIDER_VOLUME_GB),  gb);
    EnableWindow(GetDlgItem(hDlg, IDC_EDIT_VOLUME_GB),    gb);
    EnableWindow(GetDlgItem(hDlg, IDC_STATIC_GB_LABEL),   gb);
    EnableWindow(GetDlgItem(hDlg, IDC_STATIC_GB_PCT),     gb);

    // the gains follow their volume counterparts
    EnableWindow(GetDlgItem(hDlg, IDC_SLIDER_GAIN_SPC),       bios);
    EnableWindow(GetDlgItem(hDlg, IDC_EDIT_GAIN_SPC),         bios);
    EnableWindow(GetDlgItem(hDlg, IDC_STATIC_GAIN_SPC_LABEL), bios);
    EnableWindow(GetDlgItem(hDlg, IDC_SLIDER_GAIN_GB),        gb);
    EnableWindow(GetDlgItem(hDlg, IDC_EDIT_GAIN_GB),          gb);
    EnableWindow(GetDlgItem(hDlg, IDC_STATIC_GAIN_GB_LABEL),  gb);

    // Game Boy APU only; hidden outright for SNES titles.
    ShowWindow(GetDlgItem(hDlg, IDC_SUPPRESS_NRX_GLITCHES), gb ? SW_SHOW : SW_HIDE);

    // Audio Fidelity only drives the SPC/MSU-1/Voicer-kun resamplers. The GB
    // core synthesises straight at the output rate and never touches them, so
    // the control is dead in BIOS-less .gb/.gbc — but still live in SGB BIOS
    // mode, where the SPC stream is mixed under the GB.
    // ...and at the SPC's own rate Resampler::read passes through untouched, so
    // neither kernel runs and the choice is inert.
    const BOOL fidelity = ((!gb_active || bios_mode) &&
                           rate != Settings.SoundInputRate) ? TRUE : FALSE;
    EnableWindow(GetDlgItem(hDlg, IDC_AUDIO_FIDELITY), fidelity);

    // Name the Regular pair after what it actually rides on: the SNES APU
    // alone, or the post-mix master in any SGB/GB mode.
    const TCHAR *regularLabel = gb_active ? _L(TEXT("Mix")) : _L(TEXT("Master"));
    SetDlgItemText(hDlg, IDC_STATIC_REGULAR_LABEL,      regularLabel);
    SetDlgItemText(hDlg, IDC_STATIC_GAIN_REGULAR_LABEL, regularLabel);
}

// One entry point for the real mute — Sound|Mute, the Mute hotkey and the
// waveform viewer's master button. Sound Settings is modeless, so its checkbox
// has to track changes made behind it or OK would push a stale value back.
static void S9xSetMuted(bool mute)
{
	// The user's own flip outranks the spawned seat's forced default.
	GBLinkMuteForced = false;
	GUI.Mute = mute;
	S9xSetSoundMute(GUI.Mute);
	if (s_hSoundOptsDlg)
		SendDlgItemMessage(s_hSoundOptsDlg, IDC_MUTE, BM_SETCHECK,
		                   mute ? (WPARAM)BST_CHECKED : (WPARAM)BST_UNCHECKED, 0);
}

INT_PTR CALLBACK DlgSoundConf(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	HWND hTrackbar;
	TCHAR valTxt[10];

    // temporary GUI state for restoring after switching devices (need to actually switch devices to get output devices)
    static int prevDriver;
    // tracked so the Regular slider can drag SPC/GB by the same delta (clamped 0..100).
    static int prevRegularVolume;
    // The volume/gain sliders and Mute apply as you touch them, so Cancel has to
    // put them back.
    static struct {
        unsigned int volRegular, volTurbo, volSPC, volGB, volCart;
        unsigned int gainRegular, gainSPC, gainGB;
        bool mute;
        int  fidelity;
        // Device-defining settings. Only these require tearing the audio
        // engine down and re-acquiring the endpoint on close; everything else
        // in this dialog applies live.
        unsigned int rate;
        int  bufferSize;
        TCHAR device[MAX_AUDIO_NAME_LENGTH];
    } prevAudio;

	switch(msg)
	{
	    case WM_INITDIALOG:
	    	LocalizeDialog(hDlg);
        {
            WinRefreshDisplay();

            prevDriver = GUI.SoundDriver;
            prevRegularVolume = (int)GUI.VolumeRegular;
            prevAudio.volRegular  = GUI.VolumeRegular;
            prevAudio.volTurbo    = GUI.VolumeTurbo;
            prevAudio.volSPC      = S9xSGBMixVolumeSPC;
            prevAudio.volGB       = S9xSGBMixVolumeGB;
            prevAudio.volCart     = S9xCartSpeakerVolume;
            prevAudio.gainRegular = GUI.GainRegular;
            prevAudio.gainSPC     = S9xSGBMixGainSPC;
            prevAudio.gainGB      = S9xSGBMixGainGB;
            prevAudio.mute        = GUI.Mute;
            prevAudio.fidelity    = Settings.AudioFidelity;
            prevAudio.rate        = Settings.SoundPlaybackRate;
            prevAudio.bufferSize  = GUI.SoundBufferSize;
            _tcsncpy(prevAudio.device, GUI.AudioDevice, MAX_AUDIO_NAME_LENGTH);
            prevAudio.device[MAX_AUDIO_NAME_LENGTH - 1] = 0;

            // FIXME: these strings should come from wlanguage.h

            CreateToolTip(IDC_INRATEEDIT, hDlg, _L(TEXT("For each 'Input rate' samples generated by the SNES, 'Playback rate' samples will produced. If you experience crackling you can try to lower this setting.")));
            CreateToolTip(IDC_INRATE, hDlg, _L(TEXT("For each 'Input rate' samples generated by the SNES, 'Playback rate' samples will produced. If you experience crackling you can try to lower this setting.")));
            CreateToolTip(IDC_DYNRATECONTROL, hDlg, _L(TEXT("Try to dynamically adjust the input rate to never overflow or underflow the sound buffer.")));
            CreateToolTip(IDC_RATE, hDlg, _L(TEXT("32040 Hz is the SPC's own rate: SNES audio is passed through unresampled and Windows converts it instead. Game Boy audio gains nothing from it.")));
            CreateToolTip(IDC_AUDIO_FIDELITY, hDlg, _L(TEXT("Resampler for SNES audio. Windowed-Sinc is cleaner on treble.")));
            CreateToolTip(IDC_SLIDER_GAIN_REGULAR, hDlg, TEXT("Master pre-amp applied after the Volume percentages. 0 dB is unchanged; boosting can clip loud material."));
            CreateToolTip(IDC_SLIDER_GAIN_SPC, hDlg, _L(TEXT("Pre-amp on the SPC side of the SGB mix, applied after its Volume percentage.")));
            CreateToolTip(IDC_SLIDER_GAIN_GB, hDlg, _L(TEXT("Pre-amp on the GB side of the SGB mix, applied after its Volume percentage.")));
            CreateToolTip(IDC_SLIDER_VOLUME_CART, hDlg, TEXT("The cartridge's own speaker (Pocket Family, Robopon, Tamagotchi carts), apart from the Game Boy's sound. Shown while such a cart is loaded."));
            CreateToolTip(IDC_SUPPRESS_NRX_GLITCHES, hDlg, _L(TEXT("Game Boy: hide the volume jump a channel makes when a game rewrites NRx2 while it is still enabled (the 'zombie' glitch). Off = exact hardware behaviour, which clicks on every note in some games.")));

            HWND output_dropdown = GetDlgItem(hDlg, IDC_OUTPUT_DEVICE);
            UpdateAudioDeviceDropdown(output_dropdown);
            ComboBox_SetCurSel(output_dropdown, FindAudioDeviceIndex(GUI.AudioDevice));

            int pos;
            pos = SendDlgItemMessage(hDlg, IDC_DRIVER, CB_INSERTSTRING, -1, (LPARAM)_L(TEXT("WaveOut")));
            SendDlgItemMessage(hDlg, IDC_DRIVER, CB_SETITEMDATA, pos, WIN_WAVEOUT_DRIVER);
            pos = SendDlgItemMessage(hDlg, IDC_DRIVER, CB_INSERTSTRING, -1, (LPARAM)_L(TEXT("XAudio2")));
            SendDlgItemMessage(hDlg, IDC_DRIVER, CB_SETITEMDATA, pos, WIN_XAUDIO2_SOUND_DRIVER);
            SendDlgItemMessage(hDlg, IDC_DRIVER, CB_SETCURSEL, 0, 0);
            for (pos = 0; pos < SendDlgItemMessage(hDlg, IDC_DRIVER, CB_GETCOUNT, 0, 0); pos++) {
                if (SendDlgItemMessage(hDlg, IDC_DRIVER, CB_GETITEMDATA, pos, 0) == GUI.SoundDriver) {
                    SendDlgItemMessage(hDlg, IDC_DRIVER, CB_SETCURSEL, pos, 0);
                    break;
                }
            }

            if (WinGetAutomaticInputRate() < 1)
            {
                EnableWindow(GetDlgItem(hDlg, IDC_AUTOMATICINPUTRATE), 0);
                GUI.AutomaticInputRate = false;
            }

            EnableWindow(GetDlgItem(hDlg, IDC_INRATEEDIT), !GUI.AutomaticInputRate);
            EnableWindow(GetDlgItem(hDlg, IDC_INRATE), !GUI.AutomaticInputRate);

            SendDlgItemMessage(hDlg, IDC_INRATE, TBM_SETRANGE, TRUE, MAKELONG(0, 20));
            SendDlgItemMessage(hDlg, IDC_INRATE, TBM_SETPOS, TRUE, (Settings.SoundInputRate - 31100) / 50);
            SendDlgItemMessage(hDlg, IDC_INRATE, TBM_SETTICFREQ, 1, 0);
            _sntprintf(valTxt, 10, TEXT("%d"), Settings.SoundInputRate);
            Edit_SetText(GetDlgItem(hDlg, IDC_INRATEEDIT), valTxt);

            // regular volume
            SendDlgItemMessage(hDlg, IDC_SLIDER_VOLUME_REGULAR, TBM_SETRANGE, TRUE, MAKELONG(0, 100));
            SendDlgItemMessage(hDlg, IDC_SLIDER_VOLUME_REGULAR, TBM_SETPOS, TRUE, 100 - GUI.VolumeRegular);
            SendDlgItemMessage(hDlg, IDC_SLIDER_VOLUME_REGULAR, TBM_SETTICFREQ, 10, 0);
            _sntprintf(valTxt, 10, TEXT("%d"), GUI.VolumeRegular);
            Edit_SetText(GetDlgItem(hDlg, IDC_EDIT_VOLUME_REGULAR), valTxt);

            // turbo volume
            SendDlgItemMessage(hDlg, IDC_SLIDER_VOLUME_TURBO, TBM_SETRANGE, TRUE, MAKELONG(0, 100));
            SendDlgItemMessage(hDlg, IDC_SLIDER_VOLUME_TURBO, TBM_SETPOS, TRUE, 100 - GUI.VolumeTurbo);
            SendDlgItemMessage(hDlg, IDC_SLIDER_VOLUME_TURBO, TBM_SETTICFREQ, 10, 0);
            _sntprintf(valTxt, 10, TEXT("%d"), GUI.VolumeTurbo);
            Edit_SetText(GetDlgItem(hDlg, IDC_EDIT_VOLUME_TURBO), valTxt);

            // SGB per-source mix volumes (SPC + GB), only meaningful in SGB BIOS mode
            SendDlgItemMessage(hDlg, IDC_SLIDER_VOLUME_SPC, TBM_SETRANGE, TRUE, MAKELONG(0, 100));
            SendDlgItemMessage(hDlg, IDC_SLIDER_VOLUME_SPC, TBM_SETPOS, TRUE, 100 - (int)S9xSGBMixVolumeSPC);
            SendDlgItemMessage(hDlg, IDC_SLIDER_VOLUME_SPC, TBM_SETTICFREQ, 10, 0);
            _sntprintf(valTxt, 10, TEXT("%u"), S9xSGBMixVolumeSPC);
            Edit_SetText(GetDlgItem(hDlg, IDC_EDIT_VOLUME_SPC), valTxt);

            SendDlgItemMessage(hDlg, IDC_SLIDER_VOLUME_GB, TBM_SETRANGE, TRUE, MAKELONG(0, 100));
            SendDlgItemMessage(hDlg, IDC_SLIDER_VOLUME_GB, TBM_SETPOS, TRUE, 100 - (int)S9xSGBMixVolumeGB);
            SendDlgItemMessage(hDlg, IDC_SLIDER_VOLUME_GB, TBM_SETTICFREQ, 10, 0);
            _sntprintf(valTxt, 10, TEXT("%u"), S9xSGBMixVolumeGB);
            Edit_SetText(GetDlgItem(hDlg, IDC_EDIT_VOLUME_GB), valTxt);

            // the cart speaker, shown by SoundConfUpdateModeState below
            SendDlgItemMessage(hDlg, IDC_SLIDER_VOLUME_CART, TBM_SETRANGE, TRUE, MAKELONG(0, 100));
            SendDlgItemMessage(hDlg, IDC_SLIDER_VOLUME_CART, TBM_SETPOS, TRUE, 100 - (int)S9xCartSpeakerVolume);
            SendDlgItemMessage(hDlg, IDC_SLIDER_VOLUME_CART, TBM_SETTICFREQ, 10, 0);
            _sntprintf(valTxt, 10, TEXT("%u"), S9xCartSpeakerVolume);
            Edit_SetText(GetDlgItem(hDlg, IDC_EDIT_VOLUME_CART), valTxt);
            s_soundConfCart = false;

            // pre-amp gains, one per volume slider (Fast-Forward excluded)
            {
                const int gainCtl[3][2] = {
                    { IDC_SLIDER_GAIN_REGULAR, IDC_EDIT_GAIN_REGULAR },
                    { IDC_SLIDER_GAIN_SPC,     IDC_EDIT_GAIN_SPC     },
                    { IDC_SLIDER_GAIN_GB,      IDC_EDIT_GAIN_GB      },
                };
                const unsigned int gainVal[3] = { GUI.GainRegular, S9xSGBMixGainSPC, S9xSGBMixGainGB };
                for (int i = 0; i < 3; ++i)
                {
                    int val = (gainVal[i] > S9X_GAIN_MAX_DB) ? S9X_GAIN_MAX_DB : (int)gainVal[i];
                    SendDlgItemMessage(hDlg, gainCtl[i][0], TBM_SETRANGE, TRUE, MAKELONG(0, S9X_GAIN_MAX_DB));
                    SendDlgItemMessage(hDlg, gainCtl[i][0], TBM_SETPOS, TRUE, S9X_GAIN_MAX_DB - val);
                    SendDlgItemMessage(hDlg, gainCtl[i][0], TBM_SETTICFREQ, 1, 0);
                    _sntprintf(valTxt, 10, TEXT("%d"), val);
                    Edit_SetText(GetDlgItem(hDlg, gainCtl[i][1]), valTxt);
                }
            }

            SoundConfUpdateModeState(hDlg, true);
            SetTimer(hDlg, SOUNDCONF_MODE_TIMER_ID, 250, NULL);


            SoundConfFillRates(hDlg, GUI.SoundDriver, Settings.SoundPlaybackRate);

            // Audio Fidelity: which kernel resamples the SPC's 32040 Hz to the
            // playback rate. Hermite is the historical 4-point spline; it leaves
            // the first image barely attenuated above ~8 kHz.
            SendDlgItemMessage(hDlg, IDC_AUDIO_FIDELITY, CB_INSERTSTRING, 0, (LPARAM)_L(TEXT("Hermite (legacy)")));
            SendDlgItemMessage(hDlg, IDC_AUDIO_FIDELITY, CB_INSERTSTRING, 1, (LPARAM)_L(TEXT("Windowed-Sinc")));
            // 0 = Hermite, 1 = Windowed-Sinc (see Settings.AudioFidelity)
            SendDlgItemMessage(hDlg, IDC_AUDIO_FIDELITY, CB_SETCURSEL,
                               Settings.AudioFidelity == 0 ? 0 : 1, 0);

            SendDlgItemMessage(hDlg, IDC_BUFLEN, CB_INSERTSTRING, 0, (LPARAM)TEXT("16 ms"));
            SendDlgItemMessage(hDlg, IDC_BUFLEN, CB_INSERTSTRING, 1, (LPARAM)TEXT("32 ms"));
            SendDlgItemMessage(hDlg, IDC_BUFLEN, CB_INSERTSTRING, 2, (LPARAM)TEXT("48 ms"));
            SendDlgItemMessage(hDlg, IDC_BUFLEN, CB_INSERTSTRING, 3, (LPARAM)TEXT("64 ms"));
            SendDlgItemMessage(hDlg, IDC_BUFLEN, CB_INSERTSTRING, 4, (LPARAM)TEXT("80 ms"));
            SendDlgItemMessage(hDlg, IDC_BUFLEN, CB_INSERTSTRING, 5, (LPARAM)TEXT("96 ms"));
            SendDlgItemMessage(hDlg, IDC_BUFLEN, CB_INSERTSTRING, 6, (LPARAM)TEXT("112 ms"));
            SendDlgItemMessage(hDlg, IDC_BUFLEN, CB_INSERTSTRING, 7, (LPARAM)TEXT("128 ms"));
            SendDlgItemMessage(hDlg, IDC_BUFLEN, CB_INSERTSTRING, 8, (LPARAM)TEXT("144 ms"));
            SendDlgItemMessage(hDlg, IDC_BUFLEN, CB_INSERTSTRING, 9, (LPARAM)TEXT("160 ms"));
            SendDlgItemMessage(hDlg, IDC_BUFLEN, CB_INSERTSTRING, 10, (LPARAM)TEXT("176 ms"));
            SendDlgItemMessage(hDlg, IDC_BUFLEN, CB_INSERTSTRING, 11, (LPARAM)TEXT("192 ms"));
            SendDlgItemMessage(hDlg, IDC_BUFLEN, CB_INSERTSTRING, 12, (LPARAM)TEXT("208 ms"));

            SendDlgItemMessage(hDlg, IDC_BUFLEN, CB_SETCURSEL, ((GUI.SoundBufferSize / 16) - 1), 0);

            if (Settings.DynamicRateControl)
                SendDlgItemMessage(hDlg, IDC_DYNRATECONTROL, BM_SETCHECK, BST_CHECKED, 0);

            if (GUI.Mute)
                SendDlgItemMessage(hDlg, IDC_MUTE, BM_SETCHECK, BST_CHECKED, 0);
            if (GUI.FAMute)
                SendDlgItemMessage(hDlg, IDC_FAMT, BM_SETCHECK, BST_CHECKED, 0);

            if (Settings.SoundSync)
                SendDlgItemMessage(hDlg, IDC_SYNC_TO_SOUND_CPU, BM_SETCHECK, BST_CHECKED, 0);

            if (Settings.GBSuppressNRxGlitches)
                SendDlgItemMessage(hDlg, IDC_SUPPRESS_NRX_GLITCHES, BM_SETCHECK, BST_CHECKED, 0);

            if (GUI.AutomaticInputRate)
                SendDlgItemMessage(hDlg, IDC_AUTOMATICINPUTRATE, BM_SETCHECK, BST_CHECKED, 0);

            // Takes effect immediately, not on OK — the dialog is modeless and
            // the whole point is hearing the game while you adjust it.
            if (GUI.SoundDlgPauseEmulation)
            {
                SendDlgItemMessage(hDlg, IDC_PAUSE_EMULATION, BM_SETCHECK, BST_CHECKED, 0);
                S9xSetPause(PAUSE_SOUND_DIALOG);
            }

            return true;
        }
		case WM_PAINT:
		{
		    PAINTSTRUCT ps;
		    BeginPaint (hDlg, &ps);

		    EndPaint (hDlg, &ps);
		}
		return true;
		// Modeless: the frame's X button has to destroy the dialog itself, and
		// it means the same thing as Cancel.
		case WM_CLOSE:
			SendMessage(hDlg, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), 0);
			return true;
		case WM_TIMER:
			if (wParam == SOUNDCONF_MODE_TIMER_ID)
				SoundConfUpdateModeState(hDlg, false);
			return true;
		case WM_DESTROY:
			KillTimer(hDlg, SOUNDCONF_MODE_TIMER_ID);
			S9xClearPause(PAUSE_SOUND_DIALOG);
			s_hSoundOptsDlg = NULL;
			// Only on a user-driven close — at app teardown the parent takes
			// this dialog down with it and the sound device is already going away.
			if (s_soundOptsUserClose)
			{
				s_soundOptsUserClose = false;
				RestoreSNESDisplay();
				// Re-opening the device stalls for most of a second while
				// CreateMasteringVoice acquires the endpoint, so only pay it
				// when the driver, rate, buffer size or output device changed.
				const bool deviceChanged =
					GUI.SoundDriver            != prevDriver ||
					Settings.SoundPlaybackRate != prevAudio.rate ||
					GUI.SoundBufferSize        != prevAudio.bufferSize ||
					_tcscmp(GUI.AudioDevice, prevAudio.device) != 0;
				if (deviceChanged)
					ReInitSound();
				else
					ApplyLiveSoundSettings();
			}
			return true;
		case WM_HSCROLL:
		case WM_VSCROLL:
		{
			WORD loword_w = LOWORD(wParam);
			if (loword_w == TB_THUMBPOSITION || loword_w == TB_THUMBTRACK || loword_w == TB_ENDTRACK) {
				HWND trackHwnd = (HWND)lParam;
				WORD scrollPos = SendMessage(trackHwnd, TBM_GETPOS, 0, 0);
				int trackValue = 100 - scrollPos;
				int editId = 0;
				// Volume and gain apply as you drag so the change is audible
				// against the running game; Cancel restores prevAudio.
				unsigned int *applyTo = NULL;
				if (trackHwnd == GetDlgItem(hDlg, IDC_INRATE))
				{
					trackValue = 31100 + 50 * scrollPos;
					editId = IDC_INRATEEDIT;
				}
				else if (trackHwnd == GetDlgItem(hDlg, IDC_SLIDER_VOLUME_REGULAR))
				{
					editId = IDC_EDIT_VOLUME_REGULAR;
					applyTo = &GUI.VolumeRegular;

					// Master behavior: in BIOS mode the Regular slider drags SPC +
					// GB together (those gains live inside the SPC+GB mix and the
					// Regular slider is the only practical master). In BIOS-less
					// mode the GB slider is independent — Regular is the post-mix
					// master that also scales SNES audio, GB is a pre-master
					// attenuation on the GB-only buffer, so dragging them in lock
					// would defeat the point of having two sliders.
					int delta = trackValue - prevRegularVolume;
					if (delta != 0 && Settings.SGB_BIOSModeActive)
					{
						const int linked[2] = { IDC_SLIDER_VOLUME_SPC, IDC_SLIDER_VOLUME_GB };
						const int linkedEdit[2] = { IDC_EDIT_VOLUME_SPC, IDC_EDIT_VOLUME_GB };
						unsigned int *linkedVal[2] = { &S9xSGBMixVolumeSPC, &S9xSGBMixVolumeGB };
						for (int i = 0; i < 2; ++i)
						{
							HWND sH = GetDlgItem(hDlg, linked[i]);
							int curVal = 100 - (int)SendMessage(sH, TBM_GETPOS, 0, 0);
							int newVal = curVal + delta;
							if (newVal < 0)   newVal = 0;
							if (newVal > 100) newVal = 100;
							SendMessage(sH, TBM_SETPOS, TRUE, 100 - newVal);
							TCHAR tx[10];
							_sntprintf(tx, 10, TEXT("%d"), newVal);
							Edit_SetText(GetDlgItem(hDlg, linkedEdit[i]), tx);
							*linkedVal[i] = (unsigned int)newVal;
						}
					}
					prevRegularVolume = trackValue;
				}
				else if (trackHwnd == GetDlgItem(hDlg, IDC_SLIDER_VOLUME_TURBO))
				{
					editId = IDC_EDIT_VOLUME_TURBO;
					applyTo = &GUI.VolumeTurbo;
				}
				else if (trackHwnd == GetDlgItem(hDlg, IDC_SLIDER_VOLUME_SPC))
				{
					editId = IDC_EDIT_VOLUME_SPC;
					applyTo = &S9xSGBMixVolumeSPC;
				}
				else if (trackHwnd == GetDlgItem(hDlg, IDC_SLIDER_VOLUME_GB))
				{
					editId = IDC_EDIT_VOLUME_GB;
					applyTo = &S9xSGBMixVolumeGB;
				}
				else if (trackHwnd == GetDlgItem(hDlg, IDC_SLIDER_VOLUME_CART))
				{
					editId = IDC_EDIT_VOLUME_CART;
					applyTo = &S9xCartSpeakerVolume;
				}
				else if (trackHwnd == GetDlgItem(hDlg, IDC_SLIDER_GAIN_REGULAR))
				{
					trackValue = S9X_GAIN_MAX_DB - scrollPos;
					editId = IDC_EDIT_GAIN_REGULAR;
					applyTo = &GUI.GainRegular;
				}
				else if (trackHwnd == GetDlgItem(hDlg, IDC_SLIDER_GAIN_SPC))
				{
					trackValue = S9X_GAIN_MAX_DB - scrollPos;
					editId = IDC_EDIT_GAIN_SPC;
					applyTo = &S9xSGBMixGainSPC;
				}
				else if (trackHwnd == GetDlgItem(hDlg, IDC_SLIDER_GAIN_GB))
				{
					trackValue = S9X_GAIN_MAX_DB - scrollPos;
					editId = IDC_EDIT_GAIN_GB;
					applyTo = &S9xSGBMixGainGB;
				}
				if (applyTo)
					*applyTo = (unsigned int)trackValue;
				_sntprintf(valTxt, 10, TEXT("%d"), trackValue);
				Edit_SetText(GetDlgItem(hDlg, editId), valTxt);
				return true;
			}
		}
		break;
		case WM_COMMAND:
			// Audio Fidelity applies as you pick it, like the volume sliders.
			// Both kernels share a delay line and group delay, so the swap is
			// inaudible and needs no sound-device restart; Cancel restores it.
			if (LOWORD(wParam) == IDC_RATE && HIWORD(wParam) == CBN_SELCHANGE)
			{
				SoundConfUpdateModeState(hDlg, false);
				return true;
			}
			if (LOWORD(wParam) == IDC_AUDIO_FIDELITY && HIWORD(wParam) == CBN_SELCHANGE)
			{
				S9xSetAudioFidelity(
					SendDlgItemMessage(hDlg, IDC_AUDIO_FIDELITY, CB_GETCURSEL, 0, 0) == 0 ? 0 : 1);
				return true;
			}
			switch(LOWORD(wParam))
			{
				case IDOK:
				{
					GUI.SoundDriver=SendDlgItemMessage(hDlg, IDC_DRIVER, CB_GETITEMDATA,
										SendDlgItemMessage(hDlg, IDC_DRIVER, CB_GETCURSEL, 0,0),0);
					Settings.DynamicRateControl=IsDlgButtonChecked(hDlg, IDC_DYNRATECONTROL);
					Settings.SoundSync=IsDlgButtonChecked(hDlg, IDC_SYNC_TO_SOUND_CPU);
					Settings.GBSuppressNRxGlitches=IsDlgButtonChecked(hDlg, IDC_SUPPRESS_NRX_GLITCHES);
					GBLinkMuteForced = false;   // dialog apply is the user's choice too
					GUI.Mute=IsDlgButtonChecked(hDlg, IDC_MUTE);
					GUI.FAMute=IsDlgButtonChecked(hDlg, IDC_FAMT)!=0;


					Settings.SoundPlaybackRate = SoundConfSelectedRate(hDlg);

					GUI.SoundBufferSize=(16*(1+(SendDlgItemMessage(hDlg,IDC_BUFLEN,CB_GETCURSEL,0,0))));

					S9xSetAudioFidelity(
						SendDlgItemMessage(hDlg, IDC_AUDIO_FIDELITY, CB_GETCURSEL, 0, 0) == 0 ? 0 : 1);

					Edit_GetText(GetDlgItem(hDlg,IDC_INRATEEDIT),valTxt,10);
					int sliderVal=_tstoi(valTxt);
					Settings.SoundInputRate = sliderVal>0?sliderVal:32000;

					GUI.AutomaticInputRate = IsDlgButtonChecked(hDlg, IDC_AUTOMATICINPUTRATE);

					// regular volume
					Edit_GetText(GetDlgItem(hDlg, IDC_EDIT_VOLUME_REGULAR), valTxt, 10);
					sliderVal = _tstoi(valTxt);
					GUI.VolumeRegular = (sliderVal >= 0 && sliderVal <= 100) ? sliderVal : 100;

					// turbo volume
					Edit_GetText(GetDlgItem(hDlg, IDC_EDIT_VOLUME_TURBO), valTxt, 10);
					sliderVal = _tstoi(valTxt);
					GUI.VolumeTurbo = (sliderVal >= 0 && sliderVal <= 100) ? sliderVal : 100;

					// SGB per-source mix volumes. SPC only applies in BIOS mode (the
					// SPC stream is discarded in BIOS-less), so only persist it
					// there. GB applies in both modes — in BIOS as the GB side of
					// the SPC+GB mix, in BIOS-less as a pre-master attenuation on
					// the GB-only buffer.
					if (Settings.SGB_BIOSModeActive)
					{
						Edit_GetText(GetDlgItem(hDlg, IDC_EDIT_VOLUME_SPC), valTxt, 10);
						sliderVal = _tstoi(valTxt);
						S9xSGBMixVolumeSPC = (sliderVal >= 0 && sliderVal <= 100) ? (unsigned int)sliderVal : 100u;
					}
					if (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive)
					{
						Edit_GetText(GetDlgItem(hDlg, IDC_EDIT_VOLUME_GB), valTxt, 10);
						sliderVal = _tstoi(valTxt);
						S9xSGBMixVolumeGB = (sliderVal >= 0 && sliderVal <= 100) ? (unsigned int)sliderVal : 100u;
					}
					if (s_soundConfCart)
					{
						Edit_GetText(GetDlgItem(hDlg, IDC_EDIT_VOLUME_CART), valTxt, 10);
						sliderVal = _tstoi(valTxt);
						S9xCartSpeakerVolume = (sliderVal >= 0 && sliderVal <= 100) ? (unsigned int)sliderVal : 50u;
					}

					// pre-amp gains, same mode gating as the volumes above
					Edit_GetText(GetDlgItem(hDlg, IDC_EDIT_GAIN_REGULAR), valTxt, 10);
					sliderVal = _tstoi(valTxt);
					GUI.GainRegular = (sliderVal >= 0 && sliderVal <= S9X_GAIN_MAX_DB) ? (unsigned int)sliderVal : 0u;
					if (Settings.SGB_BIOSModeActive)
					{
						Edit_GetText(GetDlgItem(hDlg, IDC_EDIT_GAIN_SPC), valTxt, 10);
						sliderVal = _tstoi(valTxt);
						S9xSGBMixGainSPC = (sliderVal >= 0 && sliderVal <= S9X_GAIN_MAX_DB) ? (unsigned int)sliderVal : 0u;
					}
					if (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive)
					{
						Edit_GetText(GetDlgItem(hDlg, IDC_EDIT_GAIN_GB), valTxt, 10);
						sliderVal = _tstoi(valTxt);
						S9xSGBMixGainGB = (sliderVal >= 0 && sliderVal <= S9X_GAIN_MAX_DB) ? (unsigned int)sliderVal : 0u;
					}

                    // output device
                    Edit_GetText(GetDlgItem(hDlg, IDC_OUTPUT_DEVICE), GUI.AudioDevice, MAX_AUDIO_NAME_LENGTH);

					WinSaveConfigFile();

					// ReInitSound runs from WM_DESTROY below

					s_soundOptsUserClose = true;
					DestroyWindow(hDlg);
					return true;
				}

				case IDCANCEL:
                    GUI.SoundDriver = prevDriver;
					// Pause Emulation is deliberately not reverted — it is a live
					// toggle that already persisted itself when clicked.
					// undo everything the sliders applied live
					GUI.VolumeRegular  = prevAudio.volRegular;
					GUI.VolumeTurbo    = prevAudio.volTurbo;
					S9xSGBMixVolumeSPC = prevAudio.volSPC;
					S9xSGBMixVolumeGB  = prevAudio.volGB;
					S9xCartSpeakerVolume = prevAudio.volCart;
					GUI.GainRegular    = prevAudio.gainRegular;
					S9xSGBMixGainSPC   = prevAudio.gainSPC;
					S9xSGBMixGainGB    = prevAudio.gainGB;
					S9xSetMuted(prevAudio.mute);
					S9xSetAudioFidelity(prevAudio.fidelity);
					s_soundOptsUserClose = true;
					DestroyWindow(hDlg);
					return true;

				case IDC_MUTE:
					// Live like the sliders, so you hear the toggle against the
					// running game; Cancel above puts it back.
					S9xSetMuted(IsDlgButtonChecked(hDlg, IDC_MUTE) != 0);
					return true;

				case IDC_PAUSE_EMULATION:
					// Sticky, unlike the rest of the dialog: it applies the moment
					// you click it, so Cancel must not take it back. Persist here
					// rather than on OK so closing with X or Esc still keeps it.
					GUI.SoundDlgPauseEmulation = IsDlgButtonChecked(hDlg, IDC_PAUSE_EMULATION) != 0;
					if (GUI.SoundDlgPauseEmulation)
						S9xSetPause(PAUSE_SOUND_DIALOG);
					else
						S9xClearPause(PAUSE_SOUND_DIALOG);
					WinSaveConfigFile();
					return true;

				case IDC_AUTOMATICINPUTRATE:
                {
                    bool temp_auto_input_rate = IsDlgButtonChecked(hDlg, IDC_AUTOMATICINPUTRATE);
                    EnableWindow(GetDlgItem(hDlg, IDC_INRATEEDIT), !temp_auto_input_rate);
                    EnableWindow(GetDlgItem(hDlg, IDC_INRATE), !temp_auto_input_rate);

                    if (temp_auto_input_rate)
                    {
                        int newrate = WinGetAutomaticInputRate();
                        if (newrate)
                        {
                            SendDlgItemMessage(hDlg, IDC_INRATE, TBM_SETPOS, TRUE, (newrate - 31100) / 50);
                            _sntprintf(valTxt, 10, TEXT("%d"), newrate);
                            Edit_SetText(GetDlgItem(hDlg, IDC_INRATEEDIT), valTxt);
                        }
                        else
                        {
                            SendDlgItemMessage(hDlg, IDC_AUTOMATICINPUTRATE, BM_SETCHECK, BST_UNCHECKED, 0);
                        }
                    }

                    return true;
                }
				case IDC_DRIVER:
					if(CBN_SELCHANGE==HIWORD(wParam))
					{
						int driver = SendDlgItemMessage(hDlg, IDC_DRIVER, CB_GETITEMDATA,
										SendDlgItemMessage(hDlg, IDC_DRIVER, CB_GETCURSEL, 0,0),0);

						// Rates the new driver cannot open must leave the list,
						// or picking one would silently produce no audio.
						SoundConfFillRates(hDlg, driver, SoundConfSelectedRate(hDlg));
						SoundConfUpdateModeState(hDlg, true);

						switch(driver) {
							case WIN_WAVEOUT_DRIVER:
								SendDlgItemMessage(hDlg,IDC_BUFLEN,CB_SETCURSEL,3,0);
								break;
							case WIN_XAUDIO2_SOUND_DRIVER:
								SendDlgItemMessage(hDlg,IDC_BUFLEN,CB_SETCURSEL,3,0);
								break;
							default:
								SendDlgItemMessage(hDlg,IDC_BUFLEN,CB_SETCURSEL,7,0);
								break;
						}

                        // get current selected device name, switch driver, try to select the same
                        HWND output_dropdown = GetDlgItem(hDlg, IDC_OUTPUT_DEVICE);
                        TCHAR selected_device[MAX_AUDIO_NAME_LENGTH];
                        Edit_GetText(output_dropdown, selected_device, MAX_AUDIO_NAME_LENGTH);
                        GUI.SoundDriver = driver;
                        ReInitSound();
                        UpdateAudioDeviceDropdown(output_dropdown);
                        ComboBox_SetCurSel(output_dropdown, FindAudioDeviceIndex(selected_device));
						return true;
					}
					else return false;
				case IDC_INRATEEDIT:
					if(HIWORD(wParam)==EN_UPDATE) {
						Edit_GetText(GetDlgItem(hDlg,IDC_INRATEEDIT),valTxt,10);
						int sliderVal=_tstoi(valTxt);
						SendDlgItemMessage(hDlg, IDC_INRATE, TBM_SETPOS,TRUE,(sliderVal - 31100)/50);
					}
					break;
				default: return false;


		}
	}
	return false;
}

//  SetSelProc
//  Callback procedure to set the initial selection of the (folder) browser.
int CALLBACK SetSelProc( HWND hWnd, UINT uMsg, LPARAM lParam, LPARAM lpData )
{
    if (uMsg==BFFM_INITIALIZED) {
        ::SendMessage(hWnd, BFFM_SETSELECTION, TRUE, lpData );
    }
    return 0;
}

const char *StaticRAMBitSize ()
{
    static char tmp [20];

    sprintf (tmp, " (%dKbit)", 8*(Memory.SRAMMask + 1) / 1024);
    return (tmp);
}

INT_PTR CALLBACK DlgInfoProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch(msg)
	{
	case WM_INITDIALOG:
		LocalizeDialog(hDlg);
		WinRefreshDisplay();
		{
			char temp[100];
			char romtext[4096];
            sprintf(romtext, "Name: %s\r\n", Memory.ROMName);
			sprintf(temp, "Speed: %02X/%s\r\nROM Map: %s\r\nType: %02x\r\n", Memory.ROMSpeed, ((Memory.ROMSpeed&0x10)!=0)?"FastROM":"SlowROM",(Memory.HiROM)?"HiROM":"LoROM",Memory.ROMType);
			strcat(romtext, temp);
			strcat(romtext, "Kart contents: ");
			strcat(romtext, Memory.KartContents ());
			strcat(romtext, "\r\nHeader ROM Size: ");
			strcat(romtext, Memory.Size());
			sprintf(temp, "\r\nCalculated ROM Size: %d Mbits", Memory.CalculatedSize/0x20000);
			strcat(romtext, temp);

			strcat(romtext, "\r\nSRAM size: ");
			strcat(romtext, Memory.StaticRAMSize ());
			strcat(romtext, StaticRAMBitSize());
			strcat(romtext, "\r\nActual Checksum: ");
			sprintf(temp, "%04X", Memory.CalculatedChecksum);
			strcat(romtext, temp);
			strcat(romtext, "\r\nHeader Checksum: ");
			sprintf(temp, "%04X", Memory.ROMChecksum);
			strcat(romtext, temp);
			strcat(romtext, "\r\nHeader Checksum Complement: ");
			sprintf(temp, "%04X", Memory.ROMComplementChecksum);
			strcat(romtext, temp);
			strcat(romtext, "\r\nOutput: ");
			if(Memory.ROMRegion>12||Memory.ROMRegion<2)
				strcat(romtext, "NTSC 60Hz");
			else strcat(romtext, "PAL 50Hz");

			sprintf(temp, "\r\nCRC32:\t%08X", Memory.ROMCRC32);
			strcat(romtext, temp);


			strcat(romtext, "\r\nLicensee: ");

			int tmp=Memory.CompanyId;
			if(tmp==0)
				tmp=(Memory.HiROM)?Memory.ROM[0x0FFDA]:Memory.ROM[0x7FDA];
			switch(tmp)
				//				switch(((Memory.ROMSpeed&0x0F)!=0)?Memory.ROM[0x0FFDA]:Memory.ROM[0x7FDA])
				//				switch(atoi(Memory.CompanyId))
				//				switch(((Memory.CompanyId[0]-'0')*16)+(Memory.CompanyId[1]-'0'))
			{
			case 0:strcat(romtext, "INVALID COMPANY");break;
			case 1:strcat(romtext, "Nintendo");break;
			case 2:strcat(romtext, "Ajinomoto");break;
			case 3:strcat(romtext, "Imagineer-Zoom");break;
			case 4:strcat(romtext, "Chris Gray Enterprises Inc.");break;
			case 5:strcat(romtext, "Zamuse");break;
			case 6:strcat(romtext, "Falcom");break;
			case 7:strcat(romtext, NOTKNOWN "7");break;
			case 8:strcat(romtext, "Capcom");break;
			case 9:strcat(romtext, "HOT-B");break;
			case 10:strcat(romtext, "Jaleco");break;
			case 11:strcat(romtext, "Coconuts");break;
			case 12:strcat(romtext, "Rage Software");break;
			case 13:strcat(romtext, "Micronet"); break; //Acc. ZFE
			case 14:strcat(romtext, "Technos");break;
			case 15:strcat(romtext, "Mebio Software");break;
			case 16:strcat(romtext, "SHOUEi System"); break; //Acc. ZFE
			case 17:strcat(romtext, "Starfish");break; //UCON 64
			case 18:strcat(romtext, "Gremlin Graphics");break;
			case 19:strcat(romtext, "Electronic Arts");break;
			case 20:strcat(romtext, "NCS / Masaya"); break; //Acc. ZFE
			case 21:strcat(romtext, "COBRA Team");break;
			case 22:strcat(romtext, "Human/Field");break;
			case 23:strcat(romtext, "KOEI");break;
			case 24:strcat(romtext, "Hudson Soft");break;
			case 25:strcat(romtext, "Game Village");break;//uCON64
			case 26:strcat(romtext, "Yanoman");break;
			case 27:strcat(romtext, NOTKNOWN "27");break;
			case 28:strcat(romtext, "Tecmo");break;
			case 29:strcat(romtext, NOTKNOWN "29");break;
			case 30:strcat(romtext, "Open System");break;
			case 31:strcat(romtext, "Virgin Games");break;
			case 32:strcat(romtext, "KSS");break;
			case 33:strcat(romtext, "Sunsoft");break;
			case 34:strcat(romtext, "POW");break;
			case 35:strcat(romtext, "Micro World");break;
			case 36:strcat(romtext, NOTKNOWN "36");break;
			case 37:strcat(romtext, NOTKNOWN "37");break;
			case 38:strcat(romtext, "Enix");break;
			case 39:strcat(romtext, "Loriciel/Electro Brain");break;//uCON64
			case 40:strcat(romtext, "Kemco");break;
			case 41:strcat(romtext, "Seta Co.,Ltd.");break;
			case 42:strcat(romtext, "Culture Brain"); break; //Acc. ZFE
			case 43:strcat(romtext, "Irem Japan");break;//Irem? Gun Force J
			case 44:strcat(romtext, "Pal Soft"); break; //Acc. ZFE
			case 45:strcat(romtext, "Visit Co.,Ltd.");break;
			case 46:strcat(romtext, "INTEC Inc."); break; //Acc. ZFE
			case 47:strcat(romtext, "System Sacom Corp."); break; //Acc. ZFE
			case 48:strcat(romtext, "Viacom New Media");break; //Zoop!
			case 49:strcat(romtext, "Carrozzeria");break;
			case 50:strcat(romtext, "Dynamic");break;
			case 51:strcat(romtext, "Nintendo");break;
			case 52:strcat(romtext, "Magifact");break;
			case 53:strcat(romtext, "Hect");break;
			case 54:strcat(romtext, NOTKNOWN "54");break;
			case 55:strcat(romtext, NOTKNOWN "55");break;
			case 56:strcat(romtext, "Capcom Europe");break;//Capcom? BOF2(E) MM7 (E)
			case 57:strcat(romtext, "Accolade Europe");break;//Accolade?Bubsy 2 (E)
			case 58:strcat(romtext, NOTKNOWN "58");break;
			case 59:strcat(romtext, "Arcade Zone");break;//uCON64
			case 60:strcat(romtext, "Empire Software");break;
			case 61:strcat(romtext, "Loriciel");break;
			case 62:strcat(romtext, "Gremlin Graphics"); break; //Acc. ZFE
			case 63:strcat(romtext, NOTKNOWN "63");break;
			case 64:strcat(romtext, "Seika Corp.");break;
			case 65:strcat(romtext, "UBI Soft");break;
			case 66:strcat(romtext, NOTKNOWN "66");break;
			case 67:strcat(romtext, NOTKNOWN "67");break;
			case 68:strcat(romtext, "LifeFitness Exertainment");break;//?? Exertainment Mountain Bike Rally (U).zip
			case 69:strcat(romtext, NOTKNOWN "69");break;
			case 70:strcat(romtext, "System 3");break;
			case 71:strcat(romtext, "Spectrum Holobyte");break;
			case 72:strcat(romtext, NOTKNOWN "72");break;
			case 73:strcat(romtext, "Irem");break;
			case 74:strcat(romtext, NOTKNOWN "74");break;
			case 75:strcat(romtext, "Raya Systems/Sculptured Software");break;
			case 76:strcat(romtext, "Renovation Products");break;
			case 77:strcat(romtext, "Malibu Games/Black Pearl");break;
			case 78:strcat(romtext, NOTKNOWN "78");break;
			case 79:strcat(romtext, "U.S. Gold");break;
			case 80:strcat(romtext, "Absolute Entertainment");break;
			case 81:strcat(romtext, "Acclaim");break;
			case 82:strcat(romtext, "Activision");break;
			case 83:strcat(romtext, "American Sammy");break;
			case 84:strcat(romtext, "GameTek");break;
			case 85:strcat(romtext, "Hi Tech Expressions");break;
			case 86:strcat(romtext, "LJN Toys");break;
			case 87:strcat(romtext, NOTKNOWN "87");break;
			case 88:strcat(romtext, NOTKNOWN "88");break;
			case 89:strcat(romtext, NOTKNOWN "89");break;
			case 90:strcat(romtext, "Mindscape");break;
			case 91:strcat(romtext, "Romstar, Inc."); break; //Acc. ZFE
			case 92:strcat(romtext, NOTKNOWN "92");break;
			case 93:strcat(romtext, "Tradewest");break;
			case 94:strcat(romtext, NOTKNOWN "94");break;
			case 95:strcat(romtext, "American Softworks Corp.");break;
			case 96:strcat(romtext, "Titus");break;
			case 97:strcat(romtext, "Virgin Interactive Entertainment");break;
			case 98:strcat(romtext, "Maxis");break;
			case 99:strcat(romtext, "Origin/FCI/Pony Canyon");break;//uCON64
			case 100:strcat(romtext, NOTKNOWN "100");break;
			case 101:strcat(romtext, NOTKNOWN "101");break;
			case 102:strcat(romtext, NOTKNOWN "102");break;
			case 103:strcat(romtext, "Ocean");break;
			case 104:strcat(romtext, NOTKNOWN "104");break;
			case 105:strcat(romtext, "Electronic Arts");break;
			case 106:strcat(romtext, NOTKNOWN "106");break;
			case 107:strcat(romtext, "Laser Beam");break;
			case 108:strcat(romtext, NOTKNOWN "108");break;
			case 109:strcat(romtext, NOTKNOWN "109");break;
			case 110:strcat(romtext, "Elite");break;
			case 111:strcat(romtext, "Electro Brain");break;
			case 112:strcat(romtext, "Infogrames");break;
			case 113:strcat(romtext, "Interplay");break;
			case 114:strcat(romtext, "LucasArts");break;
			case 115:strcat(romtext, "Parker Brothers");break;
			case 116:strcat(romtext, "Konami");break;//uCON64
			case 117:strcat(romtext, "STORM");break;
			case 118:strcat(romtext, NOTKNOWN "118");break;
			case 119:strcat(romtext, NOTKNOWN "119");break;
			case 120:strcat(romtext, "THQ Software");break;
			case 121:strcat(romtext, "Accolade Inc.");break;
			case 122:strcat(romtext, "Triffix Entertainment");break;
			case 123:strcat(romtext, NOTKNOWN "123");break;
			case 124:strcat(romtext, "Microprose");break;
			case 125:strcat(romtext, NOTKNOWN "125");break;
			case 126:strcat(romtext, NOTKNOWN "126");break;
			case 127:strcat(romtext, "Kemco");break;
			case 128:strcat(romtext, "Misawa");break;
			case 129:strcat(romtext, "Teichio");break;
			case 130:strcat(romtext, "Namco Ltd.");break;
			case 131:strcat(romtext, "Lozc");break;
			case 132:strcat(romtext, "Koei");break;
			case 133:strcat(romtext, NOTKNOWN "133");break;
			case 134:strcat(romtext, "Tokuma Shoten Intermedia");break;
			case 135:strcat(romtext, "Tsukuda Original"); break; //Acc. ZFE
			case 136:strcat(romtext, "DATAM-Polystar");break;
			case 137:strcat(romtext, NOTKNOWN "137");break;
			case 138:strcat(romtext, NOTKNOWN "138");break;
			case 139:strcat(romtext, "Bullet-Proof Software");break;
			case 140:strcat(romtext, "Vic Tokai");break;
			case 141:strcat(romtext, NOTKNOWN "141");break;
			case 142:strcat(romtext, "Character Soft");break;
			case 143:strcat(romtext, "I\'\'Max");break;
			case 144:strcat(romtext, "Takara");break;
			case 145:strcat(romtext, "CHUN Soft");break;
			case 146:strcat(romtext, "Video System Co., Ltd.");break;
			case 147:strcat(romtext, "BEC");break;
			case 148:strcat(romtext, NOTKNOWN "148");break;
			case 149:strcat(romtext, "Varie");break;
			case 150:strcat(romtext, "Yonezawa / S'Pal Corp."); break; //Acc. ZFE
			case 151:strcat(romtext, "Kaneco");break;
			case 152:strcat(romtext, NOTKNOWN "152");break;
			case 153:strcat(romtext, "Pack in Video");break;
			case 154:strcat(romtext, "Nichibutsu");break;
			case 155:strcat(romtext, "TECMO");break;
			case 156:strcat(romtext, "Imagineer Co.");break;
			case 157:strcat(romtext, NOTKNOWN "157");break;
			case 158:strcat(romtext, NOTKNOWN "158");break;
			case 159:strcat(romtext, NOTKNOWN "159");break;
			case 160:strcat(romtext, "Telenet");break;
			case 161:strcat(romtext, "Hori"); break; //Acc. uCON64
			case 162:strcat(romtext, NOTKNOWN "162");break;
			case 163:strcat(romtext, NOTKNOWN "163");break;
			case 164:strcat(romtext, "Konami");break;
			case 165:strcat(romtext, "K.Amusement Leasing Co.");break;
			case 166:strcat(romtext, NOTKNOWN "166");break;
			case 167:strcat(romtext, "Takara");break;
			case 168:strcat(romtext, NOTKNOWN "168");break;
			case 169:strcat(romtext, "Technos Jap.");break;
			case 170:strcat(romtext, "JVC");break;
			case 171:strcat(romtext, NOTKNOWN "171");break;
			case 172:strcat(romtext, "Toei Animation");break;
			case 173:strcat(romtext, "Toho");break;
			case 174:strcat(romtext, NOTKNOWN "174");break;
			case 175:strcat(romtext, "Namco Ltd.");break;
			case 176:strcat(romtext, "Media Rings Corp."); break; //Acc. ZFE
			case 177:strcat(romtext, "ASCII Co. Activison");break;
			case 178:strcat(romtext, "Bandai");break;
			case 179:strcat(romtext, NOTKNOWN "179");break;
			case 180:strcat(romtext, "Enix America");break;
			case 181:strcat(romtext, NOTKNOWN "181");break;
			case 182:strcat(romtext, "Halken");break;
			case 183:strcat(romtext, NOTKNOWN "183");break;
			case 184:strcat(romtext, NOTKNOWN "184");break;
			case 185:strcat(romtext, NOTKNOWN "185");break;
			case 186:strcat(romtext, "Culture Brain");break;
			case 187:strcat(romtext, "Sunsoft");break;
			case 188:strcat(romtext, "Toshiba EMI");break;
			case 189:strcat(romtext, "Sony Imagesoft");break;
			case 190:strcat(romtext, NOTKNOWN "190");break;
			case 191:strcat(romtext, "Sammy");break;
			case 192:strcat(romtext, "Taito");break;
			case 193:strcat(romtext, NOTKNOWN "193");break;
			case 194:strcat(romtext, "Kemco");break;
			case 195:strcat(romtext, "Square");break;
			case 196:strcat(romtext, "Tokuma Soft");break;
			case 197:strcat(romtext, "Data East");break;
			case 198:strcat(romtext, "Tonkin House");break;
			case 199:strcat(romtext, NOTKNOWN "199");break;
			case 200:strcat(romtext, "KOEI");break;
			case 201:strcat(romtext, NOTKNOWN "201");break;
			case 202:strcat(romtext, "Konami USA");break;
			case 203:strcat(romtext, "NTVIC");break;
			case 204:strcat(romtext, NOTKNOWN "204");break;
			case 205:strcat(romtext, "Meldac");break;
			case 206:strcat(romtext, "Pony Canyon");break;
			case 207:strcat(romtext, "Sotsu Agency/Sunrise");break;
			case 208:strcat(romtext, "Disco/Taito");break;
			case 209:strcat(romtext, "Sofel");break;
			case 210:strcat(romtext, "Quest Corp.");break;
			case 211:strcat(romtext, "Sigma");break;
			case 212:strcat(romtext, "Ask Kodansha Co., Ltd."); break; //Acc. ZFE
			case 213:strcat(romtext, NOTKNOWN "213");break;
			case 214:strcat(romtext, "Naxat");break;
			case 215:strcat(romtext, NOTKNOWN "215");break;
			case 216:strcat(romtext, "Capcom Co., Ltd.");break;
			case 217:strcat(romtext, "Banpresto");break;
			case 218:strcat(romtext, "Tomy");break;
			case 219:strcat(romtext, "Acclaim");break;
			case 220:strcat(romtext, NOTKNOWN "220");break;
			case 221:strcat(romtext, "NCS");break;
			case 222:strcat(romtext, "Human Entertainment");break;
			case 223:strcat(romtext, "Altron");break;
			case 224:strcat(romtext, "Jaleco");break;
			case 225:strcat(romtext, NOTKNOWN "225");break;
			case 226:strcat(romtext, "Yutaka");break;
			case 227:strcat(romtext, NOTKNOWN "227");break;
			case 228:strcat(romtext, "T&ESoft");break;
			case 229:strcat(romtext, "EPOCH Co.,Ltd.");break;
			case 230:strcat(romtext, NOTKNOWN "230");break;
			case 231:strcat(romtext, "Athena");break;
			case 232:strcat(romtext, "Asmik");break;
			case 233:strcat(romtext, "Natsume");break;
			case 234:strcat(romtext, "King Records");break;
			case 235:strcat(romtext, "Atlus");break;
			case 236:strcat(romtext, "Sony Music Entertainment");break;
			case 237:strcat(romtext, NOTKNOWN "237");break;
			case 238:strcat(romtext, "IGS");break;
			case 239:strcat(romtext, NOTKNOWN "239");break;
			case 240:strcat(romtext, NOTKNOWN "240");break;
			case 241:strcat(romtext, "Motown Software");break;
			case 242:strcat(romtext, "Left Field Entertainment");break;
			case 243:strcat(romtext, "Beam Software");break;
			case 244:strcat(romtext, "Tec Magik");break;
			case 245:strcat(romtext, NOTKNOWN "245");break;
			case 246:strcat(romtext, NOTKNOWN "246");break;
			case 247:strcat(romtext, NOTKNOWN "247");break;
			case 248:strcat(romtext, NOTKNOWN "248");break;
			case 249:strcat(romtext, "Cybersoft");break;
			case 250:strcat(romtext, NOTKNOWN "250");break;
			case 251:strcat(romtext, "Psygnosis"); break; //Acc. ZFE
			case 252:strcat(romtext, NOTKNOWN "252");break;
			case 253:strcat(romtext, NOTKNOWN "253");break;
			case 254:strcat(romtext, "Davidson"); break; //Acc. uCON64
			case 255:strcat(romtext, NOTKNOWN "255");break;
			default:strcat(romtext, NOTKNOWN);break;
				}

				strcat(romtext, "\r\nROM Version: ");
				sprintf(temp, "1.%d", (Memory.HiROM)?Memory.ROM[0x0FFDB]:Memory.ROM[0x7FDB]);
				strcat(romtext, temp);
				strcat(romtext, "\r\nRegion: ");
				switch(Memory.ROMRegion)
				{
				case 0:
					strcat(romtext, "Japan");
					break;
				case 1:
					strcat(romtext, "USA/Canada");
					break;
				case 2:
					strcat(romtext, "Oceania, Europe, and Asia");
					break;
				case 3:
					strcat(romtext, "Sweden");
					break;
				case 4:
					strcat(romtext, "Finland");
					break;
				case 5:
					strcat(romtext, "Denmark");
					break;
				case 6:
					strcat(romtext, "France");
					break;
				case 7:
					strcat(romtext, "Holland");
					break;
				case 8:
					strcat(romtext, "Spain");
					break;
				case 9:
					strcat(romtext, "Germany, Austria, and Switzerland");
					break;
				case 10:
					strcat(romtext, "Italy");
					break;
				case 11:
					strcat(romtext, "Hong Kong and China");
					break;
				case 12:
					strcat(romtext, "Indonesia");
					break;
				case 13:
					strcat(romtext, "South Korea");
					break;
				default:
					sprintf(temp, "Unknown region %d", Memory.ROMRegion);
					strcat(romtext, temp);
					break;
				}

				Utf8ToWide romname(Memory.ROMFilename.c_str());
				TCHAR rominfo[4096];
				_sntprintf_s(rominfo, _countof(rominfo), _TRUNCATE, _L(TEXT("File: %s\r\n%s")), (TCHAR *)romname, (TCHAR *)_tFromMS932(romtext));

                SendDlgItemMessage(hDlg, IDC_ROM_DATA, WM_SETTEXT, 0, (LPARAM)((TCHAR *)rominfo));
				break;
			}
			case WM_CTLCOLORSTATIC:

				if(GetDlgCtrlID((HWND)lParam)==IDC_ROM_DATA && GUI.InfoColor!=WIN32_WHITE)
				{
					SetTextColor((HDC)wParam, GUI.InfoColor);
					SetBkColor((HDC)wParam, RGB(0,0,0));
					return (INT_PTR)GetStockObject( BLACK_BRUSH );
				}
				break;
			case WM_PAINT:
				break;

			case WM_COMMAND:
				{
					switch(LOWORD(wParam))
					{
					case IDOK:
					case IDCANCEL:
						EndDialog(hDlg, 0);
						return true;
						break;
					default: break;
					}
				}
			default:
				break;
	}
	return FALSE;
}

INT_PTR CALLBACK DlgAboutProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{

	switch(msg)
	{
	case WM_INITDIALOG:
		LocalizeDialog(hDlg);
		WinRefreshDisplay();
		{
			TCHAR buf[2048];//find better way of dealing.
			_stprintf(buf,DISCLAIMER_TEXT,TEXT(VERSION_DISPLAY));
			SetDlgItemText(hDlg, IDC_DISCLAIMER, buf);
			SetWindowText(hDlg, ABOUT_DIALOG_TITLE APP_NAME);
		}
		return true;
	case WM_PAINT:
		{
		PAINTSTRUCT ps;
		BeginPaint (hDlg, &ps);

		EndPaint (hDlg, &ps);
		}
		return true;
	case WM_COMMAND:
		{
			switch(LOWORD(wParam))
			{
			case IDOK:
			case IDCANCEL:
				EndDialog(hDlg, 0);
				return true;
				break;
			default: return false; break;
			}
		}
	default:return false;
	}
}

INT_PTR CALLBACK DlgEmulatorHacksProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
    bool must_reset = 0;

    switch (msg)
    {
    case WM_INITDIALOG:
    	LocalizeDialog(hDlg);

        SendDlgItemMessage(hDlg, IDC_HACKS_WARNING_ICON, STM_SETICON, (WPARAM)LoadIcon(NULL, IDI_WARNING), 0);

        SendDlgItemMessage(hDlg, IDC_CPU_OVERCLOCK, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("None")));
        SendDlgItemMessage(hDlg, IDC_CPU_OVERCLOCK, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("Low")));
        SendDlgItemMessage(hDlg, IDC_CPU_OVERCLOCK, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("Medium")));
        SendDlgItemMessage(hDlg, IDC_CPU_OVERCLOCK, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("Max")));
        SendDlgItemMessage(hDlg, IDC_CPU_OVERCLOCK, CB_SETCURSEL, Settings.OverclockMode, 0);

        SendDlgItemMessage(hDlg, IDC_SOUND_INTERPOLATION, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("None")));
        SendDlgItemMessage(hDlg, IDC_SOUND_INTERPOLATION, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("Linear")));
        SendDlgItemMessage(hDlg, IDC_SOUND_INTERPOLATION, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("Gaussian (SNES Hardware)")));
        SendDlgItemMessage(hDlg, IDC_SOUND_INTERPOLATION, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("Cubic")));
        SendDlgItemMessage(hDlg, IDC_SOUND_INTERPOLATION, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("Sinc")));
        SendDlgItemMessage(hDlg, IDC_SOUND_INTERPOLATION, CB_SETCURSEL, Settings.InterpolationMethod, 0);

        // A game on the allow-invalid-VRAM list overrides the preference for
        // itself; show that state and grey the box so the automatic choice is
        // visible without the saved preference being rewritten.
        {
            const bool vram_auto = !Settings.StopEmulation &&
                Settings.BlockInvalidVRAMAccessOverride;
            CheckDlgButton(hDlg, IDC_INVALID_VRAM,
                vram_auto ? !Settings.BlockInvalidVRAMAccess : !Settings.BlockInvalidVRAMAccessMaster);
            EnableWindow(GetDlgItem(hDlg, IDC_INVALID_VRAM), !vram_auto);
        }
        CheckDlgButton(hDlg, IDC_SEPARATE_ECHO_BUFFER, Settings.SeparateEchoBuffer);
        CheckDlgButton(hDlg, IDC_NO_SPRITE_LIMIT, Settings.MaxSpriteTilesPerLine == 128);
        CheckDlgButton(hDlg, IDC_NO_SPRITE_LIMIT_GB, Settings.GBNoSpriteLimit);
        CheckDlgButton(hDlg, IDC_ALLOW_EXE_ICON, GUI.ExeIconRewriteOK);

        {
            // The event-cart rows serve whichever board is loaded; relabel and
            // bind them to that board's own saved timer settings.
            const TCHAR *evName = (PF94.board == EVENT_BOARD_CC92) ? TEXT("Campus Challenge '92") : TEXT("PowerFest '94");
            TCHAR lbl[64];
            _sntprintf(lbl, 64, _L(TEXT("%s Time Limit:")), evName);
            SetDlgItemText(hDlg, IDC_PF94_TIME_LABEL, lbl);
            _sntprintf(lbl, 64, _L(TEXT("%s Timer:")), evName);
            SetDlgItemText(hDlg, IDC_PF94_TIMER_SHOW_LABEL, lbl);

            TCHAR pf94buf[16];
            for (int m = 3; m <= 18; m++)
            {
                _sntprintf(pf94buf, 16, _L(TEXT("%d minutes")), m);
                SendDlgItemMessage(hDlg, IDC_PF94_TIME, CB_ADDSTRING, 0, (LPARAM)pf94buf);
            }
            SendDlgItemMessage(hDlg, IDC_PF94_TIME, CB_SETCURSEL, S9xEventTimerMinutes() - 3, 0);

            CreateToolTip(IDC_PF94_TIME, hDlg, (PF94.board == EVENT_BOARD_CC92)
                ? _L(TEXT("Session length for the Campus Challenge '92 competition\ncart (the board's DIP switches, 3-18 minutes).\nTakes effect immediately, even mid-session."))
                : _L(TEXT("Session length for the PowerFest '94 competition\ncart (the board's DIP switches, 3-18 minutes).\nTakes effect immediately, even mid-session.")));
        }
        ShowWindow(GetDlgItem(hDlg, IDC_PF94_TIME), PF94.active ? SW_SHOW : SW_HIDE);
        ShowWindow(GetDlgItem(hDlg, IDC_PF94_TIME_LABEL), PF94.active ? SW_SHOW : SW_HIDE);
        SendDlgItemMessage(hDlg, IDC_PF94_TIMER_SHOW, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("None")));
        SendDlgItemMessage(hDlg, IDC_PF94_TIMER_SHOW, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("On Screen")));
        SendDlgItemMessage(hDlg, IDC_PF94_TIMER_SHOW, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("Title Screen")));
        SendDlgItemMessage(hDlg, IDC_PF94_TIMER_SHOW, CB_SETCURSEL, S9xEventTimerDisplay(), 0);
        ShowWindow(GetDlgItem(hDlg, IDC_PF94_TIMER_SHOW), PF94.active ? SW_SHOW : SW_HIDE);
        ShowWindow(GetDlgItem(hDlg, IDC_PF94_TIMER_SHOW_LABEL), PF94.active ? SW_SHOW : SW_HIDE);

        CreateToolTip(IDC_NO_SPRITE_LIMIT_GB, hDlg, _L(TEXT("Game Boy only. Real hardware draws at most 10 objects\nper scanline and drops the rest, so sprite-heavy lines shed\ntheir highest-index objects - Balloon Fight GB's title clouds\nbreak up where the balloons cross them. Checking this draws\nthem all. Not hardware-accurate, but mode-3 timing is left\nalone so per-scanline raster effects still render correctly.\nTakes effect on the next frame.")));
        CreateToolTip(IDC_ALLOW_EXE_ICON, hDlg, _L(TEXT("When checked, choosing a logo also overwrites\nthe icon embedded in the SuperSnes9x .exe on disk,\nso it shows in Explorer, on shortcuts and the\ntaskbar. SuperSnes9x will restart to apply.\nWhen unchecked, only the in-app icon changes.")));

        // Two cart-specific groups only show when their hardware is loaded:
        // the Game Boy sprite-limit row (12 units) for a GB/GBC cart on the
        // BIOS-less core, and the two PowerFest '94 rows (36 units). When a
        // group is hidden, collapse the space it'd occupy: everything below
        // it slides up by its height and the dialog shrinks by the total.
        //
        // Settings.SuperGameBoy is TRUE only for a GB/GBC cart on the BIOS-less
        // GB core; the SGB BIOS path clears it and sets SGB_BIOSModeActive
        // instead. Both run the same GB PPU, so both get the row — gating on
        // SuperGameBoy alone hid it for every SGB/SGB2 and +GBC session.
        {
            const bool gb_hack_row = Settings.SuperGameBoy != 0 ||
                                     Settings.SGB_BIOSModeActive != 0;
            ShowWindow(GetDlgItem(hDlg, IDC_NO_SPRITE_LIMIT_GB), gb_hack_row ? SW_SHOW : SW_HIDE);

            // Each control moves by the total height of every hidden group
            // above it. Totals are summed in dialog units and mapped to
            // pixels once, so the DLU scaling rounds a single time instead
            // of accumulating a rounding error per group.
            //   dlu.top    — rows below the GB row (exe-icon + PowerFest rows)
            //   dlu.bottom — the button row, below everything, = total shrink
            const int gb_dlu = gb_hack_row ? 0 : 12;
            const int pf_dlu = PF94.active  ? 0 : 36;

            RECT dlu = { 0, gb_dlu, 0, gb_dlu + pf_dlu };
            MapDialogRect(hDlg, &dlu);

            const int rows[] = { IDC_ALLOW_EXE_ICON,
                                 IDC_PF94_TIME_LABEL, IDC_PF94_TIME,
                                 IDC_PF94_TIMER_SHOW_LABEL, IDC_PF94_TIMER_SHOW,
                                 IDOK, IDCANCEL, IDC_SET_DEFAULTS };
            for (int i = 0; i < 8; i++)
            {
                int dy = (i < 5) ? dlu.top : dlu.bottom;
                if (!dy)
                    continue;
                HWND h = GetDlgItem(hDlg, rows[i]);
                RECT rc;
                GetWindowRect(h, &rc);
                POINT p = { rc.left, rc.top };
                ScreenToClient(hDlg, &p);
                SetWindowPos(h, NULL, p.x, p.y - dy, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
            }

            if (dlu.bottom)
            {
                RECT wr;
                GetWindowRect(hDlg, &wr);
                SetWindowPos(hDlg, NULL, 0, 0, wr.right - wr.left, wr.bottom - wr.top - dlu.bottom,
                             SWP_NOMOVE | SWP_NOZORDER);
            }
        }

        return true;
        break;

    case WM_COMMAND:

        switch (LOWORD(wParam))
        {
        case IDOK:
            // Greyed means the current game forced the setting, so the box no
            // longer reflects the preference and must not be read back.
            if (((IsWindowEnabled(GetDlgItem(hDlg, IDC_INVALID_VRAM)) &&
                  Settings.BlockInvalidVRAMAccessMaster != !IsDlgButtonChecked(hDlg, IDC_INVALID_VRAM)) ||
                (Settings.SeparateEchoBuffer != IsDlgButtonChecked(hDlg, IDC_SEPARATE_ECHO_BUFFER)))
                && !Settings.StopEmulation)
            {

                if (MessageBoxA(hDlg, "To make the requested changes, the game will need to be reset.", "Reset Required", MB_OKCANCEL) != IDOK)
                    return false;
                must_reset = true;
            }

            Settings.OverclockMode = SendDlgItemMessage(hDlg, IDC_CPU_OVERCLOCK, CB_GETCURSEL, 0, 0);
            Settings.InterpolationMethod = SendDlgItemMessage(hDlg, IDC_SOUND_INTERPOLATION, CB_GETCURSEL, 0, 0);
            if (IsWindowEnabled(GetDlgItem(hDlg, IDC_INVALID_VRAM)))
                Settings.BlockInvalidVRAMAccessMaster = !IsDlgButtonChecked(hDlg, IDC_INVALID_VRAM);
            Settings.SeparateEchoBuffer = IsDlgButtonChecked(hDlg, IDC_SEPARATE_ECHO_BUFFER);
            Settings.MaxSpriteTilesPerLine = IsDlgButtonChecked(hDlg, IDC_NO_SPRITE_LIMIT) ? 128 : 34;
            Settings.GBNoSpriteLimit = IsDlgButtonChecked(hDlg, IDC_NO_SPRITE_LIMIT_GB);
            GUI.ExeIconRewriteOK = IsDlgButtonChecked(hDlg, IDC_ALLOW_EXE_ICON);

            {
                int evmin  = 3 + (int)SendDlgItemMessage(hDlg, IDC_PF94_TIME, CB_GETCURSEL, 0, 0);
                int evdisp = (int)SendDlgItemMessage(hDlg, IDC_PF94_TIMER_SHOW, CB_GETCURSEL, 0, 0);
                if (PF94.board == EVENT_BOARD_CC92)
                {
                    Settings.CC92TimerMinutes = evmin;
                    Settings.CC92TimerDisplay = evdisp;
                }
                else
                {
                    Settings.PF94TimerMinutes = evmin;
                    Settings.PF94TimerDisplay = evdisp;
                }
                if (PF94.active)
                    PF94.timerFrames = evmin * 60 * (Settings.PAL ? 50 : 60);
            }
            S9xRestoreWindowTitle();

            switch (Settings.OverclockMode)
            {
            default:
            case 0:
                Settings.OneClockCycle = 6;
                Settings.OneSlowClockCycle = 8;
                Settings.TwoClockCycles = 12;
                break;
            case 1:
                Settings.OneClockCycle = 6;
                Settings.OneSlowClockCycle = 6;
                Settings.TwoClockCycles = 12;
                break;
            case 2:
                Settings.OneClockCycle = 4;
                Settings.OneSlowClockCycle = 6;
                Settings.TwoClockCycles = 8;
                break;
            case 3:
                Settings.OneClockCycle = 3;
                Settings.OneSlowClockCycle = 4;
                Settings.TwoClockCycles = 6;
                break;
            }

            EndDialog(hDlg, must_reset);
            return true;

        case IDCANCEL:
            EndDialog(hDlg, 0);
            return true;

		case IDC_SET_DEFAULTS:
			SendDlgItemMessage(hDlg, IDC_CPU_OVERCLOCK, CB_SETCURSEL, 0, 0);
			SendDlgItemMessage(hDlg, IDC_SOUND_INTERPOLATION, CB_SETCURSEL, 2, 0);
			CheckDlgButton(hDlg, IDC_INVALID_VRAM, false);
			CheckDlgButton(hDlg, IDC_SEPARATE_ECHO_BUFFER, false);
			CheckDlgButton(hDlg, IDC_NO_SPRITE_LIMIT, false);
			CheckDlgButton(hDlg, IDC_NO_SPRITE_LIMIT_GB, false);
			CheckDlgButton(hDlg, IDC_ALLOW_EXE_ICON, false);
			SendDlgItemMessage(hDlg, IDC_PF94_TIME, CB_SETCURSEL, 3, 0);
			SendDlgItemMessage(hDlg, IDC_PF94_TIMER_SHOW, CB_SETCURSEL, 0, 0);
			break;

        default:
            break;
        }

        return true;
        break;

    default:
        return false;
    }
}

static void UpdateColorSliderText(HWND hDlg, int sliderId, int editId)
{
	int pos = (int)SendDlgItemMessage(hDlg, sliderId, TBM_GETPOS, 0, 0);
	TCHAR buf[16];
	if (pos > 0)
		_sntprintf(buf, 16, TEXT("+%d"), pos);
	else
		_sntprintf(buf, 16, TEXT("%d"), pos);
	SetDlgItemText(hDlg, editId, buf);
}

static void EnableAdjustmentSliders(HWND hDlg, BOOL enable)
{
	EnableWindow(GetDlgItem(hDlg, IDC_SLIDER_GAMMA), enable);
	EnableWindow(GetDlgItem(hDlg, IDC_SLIDER_CONTRAST), enable);
	EnableWindow(GetDlgItem(hDlg, IDC_SLIDER_SATURATION), enable);
	EnableWindow(GetDlgItem(hDlg, IDC_EDIT_GAMMA), enable);
	EnableWindow(GetDlgItem(hDlg, IDC_EDIT_CONTRAST), enable);
	EnableWindow(GetDlgItem(hDlg, IDC_EDIT_SATURATION), enable);
}

// Which screen the Color Correction dialog is looking at. A Game Boy game
// running in color gets the CGB LCD curve; a mono one has no curve to model
// but picks its four shades instead; everything else the SNES curve, SGB
// sessions included, since there the SNES draws the picture.
enum ColorSystem { COLOR_SYSTEM_NONE, COLOR_SYSTEM_SNES, COLOR_SYSTEM_GBC,
                   COLOR_SYSTEM_DMG };

static ColorSystem ColorCorrectionSystem()
{
	if (Settings.StopEmulation)
		return COLOR_SYSTEM_NONE;
	if (Settings.SuperGameBoy)
		return S9xSGBIsCgbRender() ? COLOR_SYSTEM_GBC : COLOR_SYSTEM_DMG;
	return COLOR_SYSTEM_SNES;
}

// The four shades a plain Game Boy screen has always used here.
static const uint32 kGBPaletteDefault[4] = { 0xFFFFFF, 0xADADAD, 0x525252, 0x000000 };

// Mesen's presets, so a palette set up there carries over unchanged. Each
// applies to all three registers at once; individual shades are then edited
// by clicking a swatch.
static const struct { const TCHAR *name; uint32 shades[4]; } kGBPalettePresets[] = {
	{ TEXT("Grayscale"),                 { 0xE8E8E8, 0xA0A0A0, 0x585858, 0x101010 } },
	{ TEXT("Grayscale (high contrast)"), { 0xFFFFFF, 0xB0B0B0, 0x686868, 0x000000 } },
	{ TEXT("Green"),                     { 0xE0F8D0, 0x88C070, 0x346856, 0x081820 } },
	{ TEXT("Brown"),                     { 0xF8E088, 0xD8B058, 0x987838, 0x483818 } },
};

// The checkbox edits whichever screen is loaded, so switching consoles
// mid-session leaves each one's answer where it was.
static bool8 *ColorCorrectionFlag(ColorSystem system)
{
	if (system == COLOR_SYSTEM_GBC) return &Settings.ColorCorrectionGBC;
	if (system == COLOR_SYSTEM_DMG) return NULL;   // four shades, no curve
	return &Settings.ColorCorrection;              // SNES, SGB, nothing loaded
}

// The dialog is three blocks stacked -- the correction checkbox, the mono
// Game Boy palette, the adjustments -- and each console has one block that
// does not apply to it. That block goes away rather than sitting there
// greyed: every control from `firstId` down to where the block starting at
// `nextId` begins is hidden, what follows moves up into the space, and the
// dialog loses that much height. Measured, not assumed, so it holds at any
// DPI; membership is by position, so the block's controls need no listing.
static void CollapseDialogBlock(HWND hDlg, int firstId, int nextId)
{
	HWND first = GetDlgItem(hDlg, firstId);
	HWND next  = GetDlgItem(hDlg, nextId);
	if (!first || !next) return;

	RECT firstRect, nextRect;
	GetWindowRect(first, &firstRect);
	GetWindowRect(next, &nextRect);
	const int shift = nextRect.top - firstRect.top;
	if (shift <= 0) return;

	for (HWND child = GetWindow(hDlg, GW_CHILD); child;
	     child = GetWindow(child, GW_HWNDNEXT))
	{
		RECT r;
		GetWindowRect(child, &r);
		if (r.top < firstRect.top)
			continue;                       // above the block: stays put
		if (r.top < nextRect.top)
		{
			ShowWindow(child, SW_HIDE);     // in the block: goes
			continue;
		}
		MapWindowPoints(NULL, hDlg, (POINT *)&r, 2);
		SetWindowPos(child, NULL, r.left, r.top - shift, 0, 0,
		             SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
	}

	RECT window;
	GetWindowRect(hDlg, &window);
	SetWindowPos(hDlg, NULL, 0, 0, window.right - window.left,
	             window.bottom - window.top - shift,
	             SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// The swatch ids run BG 0-3, OBP0 0-3, OBP1 0-3 in one block.
#define GB_PAL_SWATCHES 12

static void SetGBPaletteRow(int reg, const uint32 shades[4])
{
	for (int shade = 0; shade < 4; shade++)
		Settings.GBPalette[reg][shade] = shades[shade];
}

static void RedrawGBPalette(HWND hDlg)
{
	for (int i = 0; i < GB_PAL_SWATCHES; i++)
		InvalidateRect(GetDlgItem(hDlg, IDC_GB_PAL_BG0 + i), NULL, TRUE);
}

// What the controls say is what the screen shows: every change lands in
// Settings at once. SNES colours are rebuilt from CGRAM here; the Game Boy
// paths read Settings every frame and need no push.
static void ApplyColorDialog(HWND hDlg)
{
	bool8 *flag = ColorCorrectionFlag(ColorCorrectionSystem());
	if (flag)
		*flag = IsDlgButtonChecked(hDlg, IDC_COLOR_CORRECTION_ENABLE) == BST_CHECKED;
	Settings.AdjustmentsEnabled = IsDlgButtonChecked(hDlg, IDC_ADJUSTMENTS_ENABLE) == BST_CHECKED;
	Settings.Gamma      = (int)SendDlgItemMessage(hDlg, IDC_SLIDER_GAMMA, TBM_GETPOS, 0, 0);
	Settings.Contrast   = (int)SendDlgItemMessage(hDlg, IDC_SLIDER_CONTRAST, TBM_GETPOS, 0, 0);
	Settings.Saturation = (int)SendDlgItemMessage(hDlg, IDC_SLIDER_SATURATION, TBM_GETPOS, 0, 0);
	S9xFixColourBrightness();
}

INT_PTR CALLBACK DlgColorCorrectionProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	static bool prevColorCorrection, prevColorCorrectionGBC;
	static bool prevAdjustmentsEnabled;
	static int prevGamma, prevContrast, prevSaturation;
	static uint32 prevGBPalette[3][4];

	switch (msg)
	{
	case WM_INITDIALOG:
		LocalizeDialog(hDlg);
		prevColorCorrection = Settings.ColorCorrection;
		prevColorCorrectionGBC = Settings.ColorCorrectionGBC;
		prevAdjustmentsEnabled = Settings.AdjustmentsEnabled;
		prevGamma = Settings.Gamma;
		prevContrast = Settings.Contrast;
		prevSaturation = Settings.Saturation;
		memcpy(prevGBPalette, Settings.GBPalette, sizeof prevGBPalette);

		CheckDlgButton(hDlg, IDC_ADJUSTMENTS_ENABLE, Settings.AdjustmentsEnabled ? BST_CHECKED : BST_UNCHECKED);

		{
			const ColorSystem system = ColorCorrectionSystem();
			const bool8 *flag = ColorCorrectionFlag(system);
			CheckDlgButton(hDlg, IDC_COLOR_CORRECTION_ENABLE,
			               (flag && *flag) ? BST_CHECKED : BST_UNCHECKED);

			TCHAR label[128];
			if (system == COLOR_SYSTEM_GBC)   // models the GBC's LCD panel, not "true" colors
				lstrcpyn(label, _L(TEXT("Enable Color Correction (GBC LCD Colors)")), 128);
			else if (system == COLOR_SYSTEM_SNES)
				lstrcpyn(label, _L(TEXT("Enable Color Correction (accurate SNES colors)")), 128);
			else
				lstrcpyn(label, _L(TEXT("Enable Color Correction")), 128);
			SetDlgItemText(hDlg, IDC_COLOR_CORRECTION_ENABLE, label);
			EnableWindow(GetDlgItem(hDlg, IDC_COLOR_CORRECTION_ENABLE),
			             system == COLOR_SYSTEM_SNES || system == COLOR_SYSTEM_GBC);

			// A mono Game Boy has shades to pick but no curve to model; every
			// other screen is the other way round.
			if (system == COLOR_SYSTEM_DMG)
				CollapseDialogBlock(hDlg, IDC_COLOR_CORRECTION_ENABLE, IDC_GB_PAL_GROUP);
			else
				CollapseDialogBlock(hDlg, IDC_GB_PAL_GROUP, IDC_ADJUSTMENTS_GROUP);
		}

		SendDlgItemMessage(hDlg, IDC_SLIDER_GAMMA, TBM_SETRANGE, TRUE, MAKELONG(-100, 100));
		SendDlgItemMessage(hDlg, IDC_SLIDER_GAMMA, TBM_SETPOS, TRUE, Settings.Gamma);
		SendDlgItemMessage(hDlg, IDC_SLIDER_GAMMA, TBM_SETTICFREQ, 25, 0);

		SendDlgItemMessage(hDlg, IDC_SLIDER_CONTRAST, TBM_SETRANGE, TRUE, MAKELONG(-100, 100));
		SendDlgItemMessage(hDlg, IDC_SLIDER_CONTRAST, TBM_SETPOS, TRUE, Settings.Contrast);
		SendDlgItemMessage(hDlg, IDC_SLIDER_CONTRAST, TBM_SETTICFREQ, 25, 0);

		SendDlgItemMessage(hDlg, IDC_SLIDER_SATURATION, TBM_SETRANGE, TRUE, MAKELONG(-100, 100));
		SendDlgItemMessage(hDlg, IDC_SLIDER_SATURATION, TBM_SETPOS, TRUE, Settings.Saturation);
		SendDlgItemMessage(hDlg, IDC_SLIDER_SATURATION, TBM_SETTICFREQ, 25, 0);

		UpdateColorSliderText(hDlg, IDC_SLIDER_GAMMA, IDC_EDIT_GAMMA);
		UpdateColorSliderText(hDlg, IDC_SLIDER_CONTRAST, IDC_EDIT_CONTRAST);
		UpdateColorSliderText(hDlg, IDC_SLIDER_SATURATION, IDC_EDIT_SATURATION);

		EnableAdjustmentSliders(hDlg, Settings.AdjustmentsEnabled);

		return TRUE;

	case WM_DRAWITEM:
	{
		const DRAWITEMSTRUCT *di = (const DRAWITEMSTRUCT *)lParam;
		const int swatch = (int)di->CtlID - IDC_GB_PAL_BG0;
		if (swatch < 0 || swatch >= GB_PAL_SWATCHES)
			break;

		const uint32 rgb = Settings.GBPalette[swatch / 4][swatch % 4];
		int r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
		if (di->itemState & ODS_DISABLED)
		{
			// Halfway to the dialog face, so a palette that cannot be edited
			// still reads as a palette but looks as disabled as its label.
			const COLORREF face = GetSysColor(COLOR_3DFACE);
			r = (r + GetRValue(face)) / 2;
			g = (g + GetGValue(face)) / 2;
			b = (b + GetBValue(face)) / 2;
		}
		HBRUSH fill = CreateSolidBrush(RGB(r, g, b));
		FillRect(di->hDC, &di->rcItem, fill);
		DeleteObject(fill);

		// A focused or pushed swatch says so with its frame, since an
		// owner-drawn button draws none of its own.
		DrawEdge(di->hDC, (LPRECT)&di->rcItem,
		         (di->itemState & ODS_SELECTED) ? BDR_SUNKENOUTER : BDR_RAISEDINNER,
		         BF_RECT);
		if (di->itemState & ODS_FOCUS)
		{
			RECT focus = di->rcItem;
			InflateRect(&focus, -2, -2);
			DrawFocusRect(di->hDC, &focus);
		}
		return TRUE;
	}

	case WM_HSCROLL:
	{
		HWND trackHwnd = (HWND)lParam;
		if (trackHwnd == GetDlgItem(hDlg, IDC_SLIDER_GAMMA))
			UpdateColorSliderText(hDlg, IDC_SLIDER_GAMMA, IDC_EDIT_GAMMA);
		else if (trackHwnd == GetDlgItem(hDlg, IDC_SLIDER_CONTRAST))
			UpdateColorSliderText(hDlg, IDC_SLIDER_CONTRAST, IDC_EDIT_CONTRAST);
		else if (trackHwnd == GetDlgItem(hDlg, IDC_SLIDER_SATURATION))
			UpdateColorSliderText(hDlg, IDC_SLIDER_SATURATION, IDC_EDIT_SATURATION);
		ApplyColorDialog(hDlg);
		return TRUE;
	}

	// Modeless: the frame's X button has to destroy the dialog itself, and
	// it means the same thing as Cancel.
	case WM_CLOSE:
		SendMessage(hDlg, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), 0);
		return TRUE;

	case WM_DESTROY:
		s_hColorDlg = NULL;
		// Only on a close from in here or from a load -- at app teardown the
		// parent takes this dialog down with it and the display is going away.
		if (s_colorDlgUserClose)
		{
			s_colorDlgUserClose = false;
			RestoreSNESDisplay();
		}
		return TRUE;

	case WM_COMMAND:
		switch (LOWORD(wParam))
		{
		case IDC_COLOR_CORRECTION_ENABLE:
			ApplyColorDialog(hDlg);
			return TRUE;

		case IDC_ADJUSTMENTS_ENABLE:
			EnableAdjustmentSliders(hDlg, IsDlgButtonChecked(hDlg, IDC_ADJUSTMENTS_ENABLE) == BST_CHECKED);
			ApplyColorDialog(hDlg);
			return TRUE;

		case IDC_GB_PAL_PRESET:
		{
			HMENU menu = CreatePopupMenu();
			if (!menu)
				return TRUE;
			for (int i = 0; i < _countof(kGBPalettePresets); i++)
				AppendMenu(menu, MF_STRING, i + 1, _L(kGBPalettePresets[i].name));

			RECT button;
			GetWindowRect(GetDlgItem(hDlg, IDC_GB_PAL_PRESET), &button);
			const int picked = (int)TrackPopupMenu(menu,
				TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
				button.left, button.bottom, 0, hDlg, NULL);
			DestroyMenu(menu);

			if (picked > 0)
			{
				for (int reg = 0; reg < 3; reg++)
					SetGBPaletteRow(reg, kGBPalettePresets[picked - 1].shades);
				RedrawGBPalette(hDlg);
			}
			return TRUE;
		}

		case IDOK:
			// everything is already live; only the screen on show was ever
			// answered for, the other console keeps what it was last given
			ApplyColorDialog(hDlg);
			s_colorDlgUserClose = true;
			DestroyWindow(hDlg);
			return TRUE;

		case IDCANCEL:
			Settings.ColorCorrection = prevColorCorrection;
			Settings.ColorCorrectionGBC = prevColorCorrectionGBC;
			Settings.AdjustmentsEnabled = prevAdjustmentsEnabled;
			Settings.Gamma = prevGamma;
			Settings.Contrast = prevContrast;
			Settings.Saturation = prevSaturation;
			memcpy(Settings.GBPalette, prevGBPalette, sizeof prevGBPalette);
			S9xFixColourBrightness();
			s_colorDlgUserClose = true;
			DestroyWindow(hDlg);
			return TRUE;

		case IDC_DEFAULTS_COLOR:
			// the palette is only on show for a mono Game Boy; elsewhere it is
			// not this dialog's to reset
			if (ColorCorrectionSystem() == COLOR_SYSTEM_DMG)
			{
				for (int reg = 0; reg < 3; reg++)
					SetGBPaletteRow(reg, kGBPaletteDefault);
				RedrawGBPalette(hDlg);
			}
			CheckDlgButton(hDlg, IDC_COLOR_CORRECTION_ENABLE, BST_UNCHECKED);
			CheckDlgButton(hDlg, IDC_ADJUSTMENTS_ENABLE, BST_UNCHECKED);
			SendDlgItemMessage(hDlg, IDC_SLIDER_GAMMA, TBM_SETPOS, TRUE, 0);
			SendDlgItemMessage(hDlg, IDC_SLIDER_CONTRAST, TBM_SETPOS, TRUE, 0);
			SendDlgItemMessage(hDlg, IDC_SLIDER_SATURATION, TBM_SETPOS, TRUE, 0);
			UpdateColorSliderText(hDlg, IDC_SLIDER_GAMMA, IDC_EDIT_GAMMA);
			UpdateColorSliderText(hDlg, IDC_SLIDER_CONTRAST, IDC_EDIT_CONTRAST);
			UpdateColorSliderText(hDlg, IDC_SLIDER_SATURATION, IDC_EDIT_SATURATION);
			EnableAdjustmentSliders(hDlg, FALSE);
			ApplyColorDialog(hDlg);
			return TRUE;

		default:
		{
			const int swatch = (int)LOWORD(wParam) - IDC_GB_PAL_BG0;
			if (HIWORD(wParam) != BN_CLICKED)
				break;
			if (swatch < 0 || swatch >= GB_PAL_SWATCHES)
				break;

			uint32 &shade = Settings.GBPalette[swatch / 4][swatch % 4];
			static COLORREF custom[16];
			CHOOSECOLOR cc = { 0 };
			cc.lStructSize  = sizeof(cc);
			cc.hwndOwner    = hDlg;
			cc.rgbResult    = RGB((shade >> 16) & 0xFF, (shade >> 8) & 0xFF, shade & 0xFF);
			cc.lpCustColors = custom;
			cc.Flags        = CC_RGBINIT | CC_FULLOPEN;
			if (ChooseColor(&cc))
			{
				shade = ((uint32)GetRValue(cc.rgbResult) << 16) |
				        ((uint32)GetGValue(cc.rgbResult) << 8)  |
				         (uint32)GetBValue(cc.rgbResult);
				InvalidateRect(GetDlgItem(hDlg, IDC_GB_PAL_BG0 + swatch), NULL, TRUE);
			}
			return TRUE;
		}
		}
		break;
	}

	return FALSE;
}

// Height the three checkbox rows add to the dialog template (282 tall with
// them, 244 without). Everything else is measured, so this is the only shared value.
#define ASSOC_ROW_UNITS 38

static int   s_assocRowPx  = 0;	// row height in pixels, so DPI scaling is respected
static int   s_assocDlgCY  = 0;	// dialog window height with the row showing
static POINT s_assocOk     = {};	// button positions with the row showing
static POINT s_assocCancel = {};

// Records the full-size layout before anything is hidden, so the compact layout
// is always derived from the template rather than from the last toggle.
static void CaptureAssocLayout(HWND hDlg)
{
	RECT row = { 0, 0, 0, ASSOC_ROW_UNITS };
	MapDialogRect(hDlg, &row);
	s_assocRowPx = row.bottom;

	RECT wr;
	GetWindowRect(hDlg, &wr);
	s_assocDlgCY = wr.bottom - wr.top;

	const int  ids[] = { IDOK, IDCANCEL };
	POINT     *out[] = { &s_assocOk, &s_assocCancel };
	for (size_t i = 0; i < _countof(ids); i++)
	{
		RECT r;
		GetWindowRect(GetDlgItem(hDlg, ids[i]), &r);
		POINT p = { r.left, r.top };
		ScreenToClient(hDlg, &p);
		*out[i] = p;
	}
}

// The per-type ticks mean nothing unless the master association is on, so the
// row is hidden and its height handed back rather than left as a blank gap.
static void LayoutAssocChecks(HWND hDlg, bool visible)
{
	static const int ids[] = {
		IDC_ASSOC_LABEL_SNES, IDC_ASSOC_SFC, IDC_ASSOC_SMC, IDC_ASSOC_SWC,
		IDC_ASSOC_FIG, IDC_ASSOC_BS, IDC_ASSOC_ST,
		IDC_ASSOC_LABEL_GB, IDC_ASSOC_GB, IDC_ASSOC_GBC,
		IDC_ASSOC_EXEICON,
	};
	for (size_t i = 0; i < _countof(ids); i++)
		ShowWindow(GetDlgItem(hDlg, ids[i]), visible ? SW_SHOW : SW_HIDE);

	if (!s_assocDlgCY)
		return;			// layout not captured yet

	// absolute positions, so repeated toggling cannot accumulate drift
	const int drop = visible ? 0 : s_assocRowPx;
	SetWindowPos(GetDlgItem(hDlg, IDOK), NULL, s_assocOk.x, s_assocOk.y - drop,
	             0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
	SetWindowPos(GetDlgItem(hDlg, IDCANCEL), NULL, s_assocCancel.x, s_assocCancel.y - drop,
	             0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);

	RECT wr;
	GetWindowRect(hDlg, &wr);
	SetWindowPos(hDlg, NULL, 0, 0, wr.right - wr.left, s_assocDlgCY - drop,
	             SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// Emulation > Real Time Clock > Settings: the PC's clock, or (RTC off) a date and time
// picked to stand in for it. Settings.GBRTCTime keeps it as Unix seconds; the
// pickers show it in local time.
static const ULONGLONG kFileTimeUnixEpoch = 116444736000000000ULL;   // 1970 in 100 ns since 1601

static void GBRtcToLocal (uint32 unix_time, SYSTEMTIME &local)
{
	ULARGE_INTEGER u;
	u.QuadPart = (ULONGLONG)unix_time * 10000000ULL + kFileTimeUnixEpoch;
	FILETIME   ft = { u.LowPart, u.HighPart };
	SYSTEMTIME utc;
	FileTimeToSystemTime (&ft, &utc);
	SystemTimeToTzSpecificLocalTime (NULL, &utc, &local);
}

static uint32 GBRtcFromLocal (const SYSTEMTIME &local)
{
	SYSTEMTIME utc;
	FILETIME   ft;
	if (!TzSpecificLocalTimeToSystemTime (NULL, &local, &utc) || !SystemTimeToFileTime (&utc, &ft))
		return 0;
	ULARGE_INTEGER u;
	u.LowPart  = ft.dwLowDateTime;
	u.HighPart = ft.dwHighDateTime;
	return u.QuadPart > kFileTimeUnixEpoch ? (uint32)((u.QuadPart - kFileTimeUnixEpoch) / 10000000ULL) : 0;
}

// The pickers only matter with the RTC off.
static void GBRtcEnablePickers (HWND hDlg)
{
	const BOOL off = IsDlgButtonChecked (hDlg, IDC_GBRTC_ON) != BST_CHECKED;
	static const int ids[] = { IDC_GBRTC_DATE, IDC_GBRTC_TIME, IDC_GBRTC_DATE_LABEL, IDC_GBRTC_TIME_LABEL };
	for (int id : ids)
		EnableWindow (GetDlgItem (hDlg, id), off);
}

// The HuC-3 format list goes by size; Settings.GBRTCHuC3Format numbers them
// 0 = 24 bytes (VBA-M), 1 = 17 (BGB), 2 = 136 (mGBA).
static const uint8 kGBRtcHuc3Formats[] = { 1, 0, 2 };

static INT_PTR CALLBACK DlgGBRtcProc (HWND hDlg, UINT msg, WPARAM wParam, LPARAM)
{
	switch (msg)
	{
	case WM_INITDIALOG:
	{
		LocalizeDialog (hDlg);
		CheckDlgButton (hDlg, IDC_GBRTC_ON, Settings.GBRTCOff ? BST_UNCHECKED : BST_CHECKED);

		// From 1997, when the first RTC carts came out, to where 32-bit
		// Unix seconds end.
		SYSTEMTIME range[2] = {};
		range[0].wYear = 1997; range[0].wMonth = 1;  range[0].wDay = 1;
		range[1].wYear = 2105; range[1].wMonth = 12; range[1].wDay = 31;
		range[1].wHour = 23;   range[1].wMinute = 59; range[1].wSecond = 59;

		SYSTEMTIME when;
		GBRtcToLocal (Settings.GBRTCTime ? Settings.GBRTCTime : (uint32)time (NULL), when);
		for (int id : { IDC_GBRTC_DATE, IDC_GBRTC_TIME })
		{
			HWND picker = GetDlgItem (hDlg, id);
			DateTime_SetRange (picker, GDTR_MIN | GDTR_MAX, range);
			DateTime_SetSystemtime (picker, GDT_VALID, &when);
		}
		GBRtcEnablePickers (hDlg);

		HWND huc3 = GetDlgItem (hDlg, IDC_GBRTC_HUC3);
		ComboBox_AddString (huc3, _L(TEXT("17 bytes (BGB, SameBoy compatible)")));
		ComboBox_AddString (huc3, _L(TEXT("24 bytes (VBA-M compatible)")));
		ComboBox_AddString (huc3, _L(TEXT("136 bytes (mGBA compatible)")));
		ComboBox_SetCurSel (huc3, 1);
		for (int i = 0; i < 3; i++)
			if (kGBRtcHuc3Formats[i] == Settings.GBRTCHuC3Format)
				ComboBox_SetCurSel (huc3, i);
		return TRUE;
	}

	case WM_COMMAND:
		switch (LOWORD (wParam))
		{
		case IDC_GBRTC_ON:
			GBRtcEnablePickers (hDlg);
			return TRUE;

		case IDOK:
		{
			// The date from one picker, the time of day from the other.
			SYSTEMTIME date = {}, tod = {};
			DateTime_GetSystemtime (GetDlgItem (hDlg, IDC_GBRTC_DATE), &date);
			DateTime_GetSystemtime (GetDlgItem (hDlg, IDC_GBRTC_TIME), &tod);
			date.wHour         = tod.wHour;
			date.wMinute       = tod.wMinute;
			date.wSecond       = tod.wSecond;
			date.wMilliseconds = 0;
			Settings.GBRTCOff  = IsDlgButtonChecked (hDlg, IDC_GBRTC_ON) != BST_CHECKED;
			Settings.GBRTCTime = GBRtcFromLocal (date);
			const int huc3 = ComboBox_GetCurSel (GetDlgItem (hDlg, IDC_GBRTC_HUC3));
			if (huc3 >= 0 && huc3 < 3)
				Settings.GBRTCHuC3Format = kGBRtcHuc3Formats[huc3];
			EndDialog (hDlg, IDOK);
			return TRUE;
		}

		case IDCANCEL:
			EndDialog (hDlg, IDCANCEL);
			return TRUE;
		}
		break;
	}
	return FALSE;
}

static void WinGBRtcSettings ()
{
	INITCOMMONCONTROLSEX icc = { sizeof (icc), ICC_DATE_CLASSES };
	InitCommonControlsEx (&icc);
	if (DialogBox (g_hInst, MAKEINTRESOURCE (IDD_GB_RTC), GUI.hWnd, DlgGBRtcProc) == IDOK)
		S9xSetInfoString (Settings.GBRTCOff ? "RTC off: the picked date and time stand in for the PC's clock"
		                                    : "RTC on: the PC's clock");
}

// Emulation > Real Time Clock comes and goes with a cart that keeps a clock, right below
// Game Boy Model, which is up whenever a Game Boy game is.
static void UpdateRtcPopup (bool show)
{
	static HMENU s_rtc = NULL;
	HMENU parent = NULL;
	int   pos    = 0;
	if (!s_rtc)
	{
		if (!GUI.hMenu || !FindMenuItemParentPos (GUI.hMenu, ID_EMULATION_GB_RTC, &parent, &pos))
			return;
		s_rtc = GetSubMenu (parent, pos);
	}

	const bool in_menu = FindMenuItemParentPos (GUI.hMenu, ID_EMULATION_GB_RTC, &parent, &pos);
	if (in_menu && !show)
	{
		RemoveMenu (parent, ID_EMULATION_GB_RTC, MF_BYCOMMAND);
		DrawMenuBar (GUI.hWnd);
	}
	else if (!in_menu && show && FindMenuItemParentPos (GUI.hMenu, ID_EMULATION_BIOS, &parent, &pos))
	{
		MENUITEMINFO ins = {};
		ins.cbSize     = sizeof (ins);
		ins.fMask      = MIIM_STRING | MIIM_SUBMENU | MIIM_ID | MIIM_FTYPE;
		ins.fType      = MFT_STRING;
		ins.wID        = ID_EMULATION_GB_RTC;
		ins.hSubMenu   = s_rtc;
		TCHAR txt[]    = TEXT("Real Ti&me Clock");
		ins.dwTypeData = txt;
		ins.cch        = (UINT)_tcslen (txt);
		InsertMenuItem (parent, (UINT)(pos + 1), TRUE, &ins);
		if (LocaleIsTranslated ())
			LocalizeMenu (parent);
		DrawMenuBar (GUI.hWnd);
	}

	if (s_rtc)
	{
		CheckMenuRadioItem (s_rtc, ID_EMULATION_GB_RTC_SAV, ID_EMULATION_GB_RTC_FILE,
		                    Settings.GBRTCSeparate ? ID_EMULATION_GB_RTC_FILE : ID_EMULATION_GB_RTC_SAV,
		                    MF_BYCOMMAND);
	}
}

// Fast-forward slider stops in percent of normal speed; the last, 0, is unlimited.
static const unsigned int kFFSpeedStops[] = { 150, 200, 250, 300, 400, 500, 600, 800, 1000, 0 };

static int FFSpeedToStop(unsigned int speed)
{
	const int last = _countof(kFFSpeedStops) - 1;
	if (!speed)
		return last;
	int best = 0;
	for (int i = 1; i < last; i++)
		if (abs((int)kFFSpeedStops[i] - (int)speed) < abs((int)kFFSpeedStops[best] - (int)speed))
			best = i;
	return best;
}

static void ShowFFSpeedStop(HWND hDlg, int textId, int stop)
{
	const unsigned int speed = kFFSpeedStops[stop];
	TCHAR text[64];
	if (!speed)
		lstrcpyn(text, _L(TEXT("Unlimited")), _countof(text));
	else if (speed % 100)
		_stprintf(text, TEXT("%u.%ux"), speed / 100, speed % 100 / 10);
	else
		_stprintf(text, TEXT("%ux"), speed / 100);
	SetDlgItemText(hDlg, textId, text);
}

static void InitFFSpeedSlider(HWND hDlg, int sliderId, int textId, unsigned int speed)
{
	const int stop = FFSpeedToStop(speed);
	SendDlgItemMessage(hDlg, sliderId, TBM_SETRANGE, TRUE, MAKELONG(0, _countof(kFFSpeedStops) - 1));
	SendDlgItemMessage(hDlg, sliderId, TBM_SETTICFREQ, 1, 0);
	SendDlgItemMessage(hDlg, sliderId, TBM_SETPOS, TRUE, stop);
	ShowFFSpeedStop(hDlg, textId, stop);
}

// A Backdrop step's look: Game's Own is "none" (white, red slash), the checker is the
// transparency grid in the two greys the PPU draws it with.
static void PaintBackdropSwatch(HDC dc, const RECT &r, int step)
{
	if (step == 0)
	{
		FillRect(dc, &r, (HBRUSH)GetStockObject(WHITE_BRUSH));
		const int w = max(1, (int)(r.right - r.left) / 8);
		HPEN pen = CreatePen(PS_SOLID, w, RGB(230, 0, 0));
		HGDIOBJ old = SelectObject(dc, pen);
		MoveToEx(dc, r.left + w, r.bottom - 1 - w, NULL);
		LineTo(dc, r.right - 1 - w, r.top + w);
		SelectObject(dc, old);
		DeleteObject(pen);
	}
	else if (step == S9X_BACKDROP_STEPS - 1)
	{
		const int cell = max(2, (int)(r.bottom - r.top) / 4);
		HBRUSH grey = CreateSolidBrush(RGB(198, 198, 198));
		for (int y = r.top; y < r.bottom; y += cell)
			for (int x = r.left; x < r.right; x += cell)
			{
				RECT c = { x, y, min(x + cell, (int)r.right), min(y + cell, (int)r.bottom) };
				const bool odd = (((x - r.left) / cell + (y - r.top) / cell) & 1) != 0;
				FillRect(dc, &c, odd ? grey : (HBRUSH)GetStockObject(WHITE_BRUSH));
			}
		DeleteObject(grey);
	}
	else
	{
		// The RGB565 colours S9xSetBackdropStep forces: magenta, green, cyan.
		static const COLORREF colours[] = { RGB(255, 0, 255), RGB(0, 255, 0), RGB(0, 255, 255) };
		HBRUSH b = CreateSolidBrush(colours[(step - 1) % 3]);
		FillRect(dc, &r, b);
		DeleteObject(b);
	}
}

// A colour chip: black outline, then the swatch.
static void PaintBackdropChip(HDC dc, RECT r, int step)
{
	FrameRect(dc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
	InflateRect(&r, -1, -1);
	PaintBackdropSwatch(dc, r, step);
}

// Toggle backdrop's cycle (gfx.h): row 0 is Game's Own (pinned, always on), then the user's order.
typedef S9xBackdropCycle BackdropCycleList;

static BackdropCycleList DefaultBackdropCycle()
{
	return S9xDefaultBackdropCycle();
}

static bool ParseBackdropCycle(const char *p, BackdropCycleList &c)
{
	return S9xParseBackdropCycle(p, c);
}

static void FormatBackdropCycle(const BackdropCycleList &c, char *out, size_t size)
{
	S9xFormatBackdropCycle(c, out, size);
}

void WinCheckBackdropCycle()
{
	BackdropCycleList c;
	if (!ParseBackdropCycle(GUI.BackdropCycle, c))
		FormatBackdropCycle(c, GUI.BackdropCycle, sizeof(GUI.BackdropCycle));
}

// The next ticked step; a step outside the cycle (picked from the menu) goes on from its row.
int WinNextBackdropStep(int step)
{
	S9xSetBackdropCycle(GUI.BackdropCycle);
	return S9xNextBackdropStep(step);
}

// Emulation Settings' Toggle backdrop list until OK.
static BackdropCycleList g_backdropCycleEdit;
static bool g_backdropCycleFilling;
static bool g_backdropGreyTick;                              // state image 3 was added
static int g_backdropDragFrom = -1, g_backdropDropAt = -1;   // row dragged, gap it goes before
static const UINT kBackdropUntickMsg = WM_APP + 0x40;

static void FillBackdropCycleList(HWND list, int select)
{
	static const TCHAR *const names[S9X_BACKDROP_STEPS] = {
		TEXT("Game's Own"), TEXT("Magenta"), TEXT("Green"), TEXT("Cyan"), TEXT("Checkerboard")
	};
	g_backdropCycleFilling = true;
	SendMessage(list, WM_SETREDRAW, FALSE, 0);
	ListView_DeleteAllItems(list);
	for (int i = 0; i < S9X_BACKDROP_STEPS; i++)
	{
		LVITEM it = {};
		it.mask = LVIF_TEXT | LVIF_IMAGE;
		it.iItem = i;
		it.pszText = (LPTSTR)_L(names[g_backdropCycleEdit.step[i]]);
		it.iImage = g_backdropCycleEdit.step[i];
		ListView_InsertItem(list, &it);
		const int tick = i == 0 ? (g_backdropGreyTick ? 3 : 2) : g_backdropCycleEdit.on[i] ? 2 : 1;
		ListView_SetItemState(list, i, INDEXTOSTATEIMAGEMASK(tick), LVIS_STATEIMAGEMASK);
	}
	if (select >= 0)
		ListView_SetItemState(list, select, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
	SendMessage(list, WM_SETREDRAW, TRUE, 0);
	InvalidateRect(list, NULL, TRUE);
	g_backdropCycleFilling = false;
}

// Row 0 (Game's Own) never moves.
static void MoveBackdropCycleRow(HWND list, int from, int to)
{
	BackdropCycleList &c = g_backdropCycleEdit;
	if (from < 1 || from >= S9X_BACKDROP_STEPS || to < 1 || to >= S9X_BACKDROP_STEPS || to == from)
		return;
	const int step = c.step[from];
	const bool on = c.on[from];
	const int dir = to > from ? 1 : -1;
	for (int i = from; i != to; i += dir)
	{
		c.step[i] = c.step[i + dir];
		c.on[i] = c.on[i + dir];
	}
	c.step[to] = step;
	c.on[to] = on;
	FillBackdropCycleList(list, to);
}

// The gap under the cursor: before the row it's over, or after it in the row's lower half.
static int BackdropDropGap(HWND list, int y)
{
	for (int i = 1; i < S9X_BACKDROP_STEPS; i++)
	{
		RECT rc;
		if (ListView_GetItemRect(list, i, &rc, LVIR_BOUNDS) && y < (rc.top + rc.bottom) / 2)
			return i;
	}
	return S9X_BACKDROP_STEPS;
}

static void EndBackdropDrag(HWND list, bool apply)
{
	const int from = g_backdropDragFrom, gap = g_backdropDropAt;
	g_backdropDragFrom = g_backdropDropAt = -1;
	if (GetCapture() == list)
		ReleaseCapture();
	InvalidateRect(list, NULL, TRUE);
	if (apply && gap > 0)
		MoveBackdropCycleRow(list, from, gap > from ? gap - 1 : gap);
}

static LRESULT CALLBACK BackdropCycleListProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR)
{
	const bool dragging = g_backdropDragFrom > 0;
	switch (msg)
	{
	case WM_MOUSEMOVE:
		if (dragging)
		{
			const int gap = BackdropDropGap(hwnd, (short)HIWORD(lParam));
			if (gap != g_backdropDropAt)
			{
				g_backdropDropAt = gap;
				InvalidateRect(hwnd, NULL, FALSE);
			}
			SetCursor(LoadCursor(NULL, IDC_SIZENS));
			return 0;
		}
		break;
	case WM_LBUTTONUP:
		if (dragging)
		{
			EndBackdropDrag(hwnd, true);
			return 0;
		}
		break;
	case WM_KEYDOWN:
		if (dragging && wParam == VK_ESCAPE)
		{
			EndBackdropDrag(hwnd, false);
			return 0;
		}
		break;
	case WM_CAPTURECHANGED:
		if (dragging && (HWND)lParam != hwnd)
			EndBackdropDrag(hwnd, false);
		break;
	case WM_PAINT:
		if (dragging && g_backdropDropAt > 0)
		{
			const LRESULT r = DefSubclassProc(hwnd, msg, wParam, lParam);
			// The insertion line: top of the row it goes before, or under the last.
			const bool end = g_backdropDropAt >= S9X_BACKDROP_STEPS;
			RECT item, client;
			GetClientRect(hwnd, &client);
			ListView_GetItemRect(hwnd, end ? S9X_BACKDROP_STEPS - 1 : g_backdropDropAt, &item, LVIR_BOUNDS);
			const int y = max(0, end ? (int)item.bottom - 2 : (int)item.top);
			RECT line = { client.left, y, client.right, y + 2 };
			HDC dc = GetDC(hwnd);
			FillRect(dc, &line, GetSysColorBrush(COLOR_HIGHLIGHT));
			ReleaseDC(hwnd, dc);
			return r;
		}
		break;
	case WM_NCDESTROY:
		RemoveWindowSubclass(hwnd, BackdropCycleListProc, 0);
		break;
	}
	return DefSubclassProc(hwnd, msg, wParam, lParam);
}

// State image 3: a greyed tick for Game's Own, drawn like the list's own two.
static bool AddGreyTickStateImage(HWND list, HDC screen, HDC dc, COLORREF bk)
{
	HIMAGELIST states = ListView_GetImageList(list, LVSIL_STATE);
	int sx = 0, sy = 0;
	if (!states || ImageList_GetImageCount(states) != 2 || !ImageList_GetIconSize(states, &sx, &sy))
		return false;
	HBITMAP bmp = CreateCompatibleBitmap(screen, sx, sy);
	HGDIOBJ old = SelectObject(dc, bmp);
	RECT r = { 0, 0, sx, sy };
	HBRUSH b = CreateSolidBrush(bk);
	FillRect(dc, &r, b);
	DeleteObject(b);
	if (HTHEME theme = OpenThemeData(list, L"BUTTON"))
	{
		SIZE box = { 13, 13 };
		GetThemePartSize(theme, dc, BP_CHECKBOX, CBS_CHECKEDDISABLED, NULL, TS_DRAW, &box);
		RECT c = { (sx - box.cx) / 2, (sy - box.cy) / 2, 0, 0 };
		c.right = c.left + box.cx;
		c.bottom = c.top + box.cy;
		DrawThemeBackground(theme, dc, BP_CHECKBOX, CBS_CHECKEDDISABLED, &c, NULL);
		CloseThemeData(theme);
	}
	else
	{
		InflateRect(&r, -1, -1);
		DrawFrameControl(dc, &r, DFC_BUTTON, DFCS_BUTTONCHECK | DFCS_CHECKED | DFCS_INACTIVE | DFCS_FLAT);
	}
	SelectObject(dc, old);
	const bool ok = ImageList_AddMasked(states, bmp, bk) >= 0;
	DeleteObject(bmp);
	return ok;
}

static void InitBackdropCycleList(HWND hDlg)
{
	HWND list = GetDlgItem(hDlg, IDC_BACKDROP_CYCLE);
	ListView_SetExtendedListViewStyle(list, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
	RECT rc;
	GetClientRect(list, &rc);
	LVCOLUMN col = {};
	col.mask = LVCF_WIDTH;
	col.cx = rc.right - rc.left;
	ListView_InsertColumn(list, 0, &col);

	// A swatch per step, as the chips looked.
	HDC screen = GetDC(NULL);
	HDC dc = CreateCompatibleDC(screen);
	const COLORREF bk = ListView_GetBkColor(list);
	const int cx = GetSystemMetrics(SM_CXSMICON), cy = GetSystemMetrics(SM_CYSMICON);
	HIMAGELIST swatches = ImageList_Create(cx, cy, ILC_COLOR24, S9X_BACKDROP_STEPS, 0);
	for (int step = 0; step < S9X_BACKDROP_STEPS; step++)
	{
		HBITMAP bmp = CreateCompatibleBitmap(screen, cx, cy);
		HGDIOBJ old = SelectObject(dc, bmp);
		RECT r = { 0, 0, cx, cy };
		HBRUSH b = CreateSolidBrush(bk);
		FillRect(dc, &r, b);
		DeleteObject(b);
		InflateRect(&r, -1, -1);
		PaintBackdropChip(dc, r, step);
		SelectObject(dc, old);
		ImageList_Add(swatches, bmp, NULL);
		DeleteObject(bmp);
	}
	ListView_SetImageList(list, swatches, LVSIL_SMALL);
	g_backdropGreyTick = AddGreyTickStateImage(list, screen, dc, bk);
	DeleteDC(dc);
	ReleaseDC(NULL, screen);

	ParseBackdropCycle(GUI.BackdropCycle, g_backdropCycleEdit);
	g_backdropDragFrom = g_backdropDropAt = -1;
	FillBackdropCycleList(list, 1);
	SetWindowSubclass(list, BackdropCycleListProc, 0, 0);
}

// The list's ticks: Game's Own's can't change; past "ticked" the list wraps to the grey tick, so untick instead.
static bool OnBackdropCycleNotify(HWND hDlg, NMHDR *hdr)
{
	if (hdr->idFrom != IDC_BACKDROP_CYCLE || g_backdropCycleFilling)
		return false;
	const NMLISTVIEW *nm = (const NMLISTVIEW *)hdr;
	const bool tick = (nm->uChanged & LVIF_STATE) && ((nm->uOldState ^ nm->uNewState) & LVIS_STATEIMAGEMASK);
	const UINT newTick = (nm->uNewState & LVIS_STATEIMAGEMASK) >> 12;
	if (hdr->code == LVN_ITEMCHANGING && tick && (nm->iItem == 0 || newTick == 3))
	{
		if (nm->iItem > 0)
			PostMessage(hDlg, kBackdropUntickMsg, nm->iItem, 0);
		SetWindowLongPtr(hDlg, DWLP_MSGRESULT, TRUE);
		return true;
	}
	if (hdr->code == LVN_ITEMCHANGED && tick && nm->iItem > 0 && nm->iItem < S9X_BACKDROP_STEPS)
		g_backdropCycleEdit.on[nm->iItem] = newTick == 2;
	else if (hdr->code == LVN_BEGINDRAG && nm->iItem > 0)
	{
		g_backdropDragFrom = nm->iItem;
		g_backdropDropAt = -1;
		SetCapture(hdr->hwndFrom);
		SetCursor(LoadCursor(NULL, IDC_SIZENS));
	}
	return false;
}

INT_PTR CALLBACK DlgEmulatorProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	static TCHAR paths[11][MAX_PATH];
	static int which = 0;
	switch(msg)
	{
	case WM_INITDIALOG:
		LocalizeDialog(hDlg);
		WinRefreshDisplay();
		{
			SetWindowText(hDlg, EMUSET_TITLE);
			SetDlgItemText(hDlg, IDC_LABEL_FREEZE, EMUSET_LABEL_DIRECTORY);
			SetDlgItemText(hDlg, IDOK, BUTTON_OK);
			SetDlgItemText(hDlg, IDCANCEL, BUTTON_CANCEL);
			SetDlgItemText(hDlg, IDC_LABEL_ASRAM, EMUSET_LABEL_ASRAM);
			SetDlgItemText(hDlg, IDC_LABEL_ASRAM_TEXT, EMUSET_LABEL_ASRAM_TEXT);
			SetDlgItemText(hDlg, IDC_LABEL_SMAX, EMUSET_LABEL_SMAX);
			SetDlgItemText(hDlg, IDC_LABEL_SMAX_TEXT, EMUSET_LABEL_SMAX_TEXT);
			SetDlgItemText(hDlg, IDC_LABEL_STURBO_TEXT, EMUSET_LABEL_STURBO_TEXT);
			SetDlgItemText(hDlg, IDC_LABEL_STURBO, EMUSET_LABEL_STURBO);
			SetDlgItemText(hDlg, IDC_BROWSE, EMUSET_BROWSE);
			SetDlgItemText(hDlg, IDC_CUSTOM_FOLDER_FIELD, GUI.FreezeFileDir);
			SetDlgItemText(hDlg, IDC_CONFIG_NAME_BOX, TEXT(S9X_CONF_FILE_NAME));
			SendDlgItemMessage(hDlg, IDC_SRAM_SPIN, UDM_SETRANGE, 0, MAKELPARAM((short)99, (short)0));
			SendDlgItemMessage(hDlg, IDC_SRAM_SPIN,UDM_SETPOS,0, Settings.AutoSaveDelay);
			SendDlgItemMessage(hDlg, IDC_SPIN_MAX_SKIP, UDM_SETRANGE, 0, MAKELPARAM((short)59, (short)0));
			SendDlgItemMessage(hDlg, IDC_SPIN_MAX_SKIP,UDM_SETPOS,0, Settings.AutoMaxSkipFrames);
			SendDlgItemMessage(hDlg, IDC_SPIN_TURBO_SKIP, UDM_SETRANGE, 0, MAKELPARAM((short)600, (short)0));
			SendDlgItemMessage(hDlg, IDC_SPIN_TURBO_SKIP,UDM_SETPOS,0, Settings.TurboSkipFrames);
			InitFFSpeedSlider(hDlg, IDC_FF_SPEED, IDC_FF_SPEED_TEXT, GUI.FastForwardSpeed);
			InitFFSpeedSlider(hDlg, IDC_FF_SPEED_GB, IDC_FF_SPEED_GB_TEXT, GUI.FastForwardSpeedGB);
			SendDlgItemMessage(hDlg, IDC_GB_TILT_SENS, TBM_SETRANGE, TRUE, MAKELONG(2, 40));
			SendDlgItemMessage(hDlg, IDC_GB_TILT_SENS, TBM_SETTICFREQ, 4, 0);
			SendDlgItemMessage(hDlg, IDC_GB_TILT_SOURCE, CB_ADDSTRING, 0, (LPARAM)_L(GB_TILT_SOURCE_KEYS));
			SendDlgItemMessage(hDlg, IDC_GB_TILT_SOURCE, CB_ADDSTRING, 0, (LPARAM)_L(GB_TILT_SOURCE_STICK));
			SendDlgItemMessage(hDlg, IDC_GB_TILT_SOURCE, CB_ADDSTRING, 0, (LPARAM)_L(GB_TILT_SOURCE_MOTION));
			SendDlgItemMessage(hDlg, IDC_GB_TILT_SOURCE, CB_SETCURSEL, GUI.GBTiltSource, 0);
			for (unsigned int m = 0; m < 3; m++)
				s_tiltDlgSens[m] = TiltSensitivityOf(m);
			ShowTiltMode(hDlg, (int)GUI.GBTiltSource);
			UpdateTiltTest(hDlg);
			SetTimer(hDlg, TILT_TEST_TIMER, 50, NULL);
            SendDlgItemMessage(hDlg, IDC_REWIND_BUFFER_SPIN, UDM_SETRANGE, 0, MAKELPARAM((short)4000, (short)0));
            SendDlgItemMessage(hDlg, IDC_REWIND_BUFFER_SPIN,UDM_SETPOS,0, GUI.rewindBufferSize);
            SendDlgItemMessage(hDlg, IDC_REWIND_GRANULARITY_SPIN, UDM_SETRANGE, 0, MAKELPARAM((short)300, (short)1));
            SendDlgItemMessage(hDlg, IDC_REWIND_GRANULARITY_SPIN,UDM_SETPOS,0, GUI.rewindGranularity);
			SendDlgItemMessage(hDlg, IDC_SFXSPEED_SPIN, UDM_SETRANGE, 0, MAKELPARAM((short)400, (short)50));
			SendDlgItemMessage(hDlg, IDC_SFXSPEED_SPIN, UDM_SETPOS, 0, Settings.SuperFXClockMultiplier);
			CheckDlgButton(hDlg,IDC_CUSTOMROMOPEN,GUI.CustomRomOpen ? BST_CHECKED : BST_UNCHECKED);
			CheckDlgButton(hDlg, IDC_ADD_REGISTRY, GUI.AddToRegistry ? BST_CHECKED : BST_UNCHECKED);
			CheckDlgButton(hDlg, IDC_ASSOC_SFC, GUI.AssocSfc ? BST_CHECKED : BST_UNCHECKED);
			CheckDlgButton(hDlg, IDC_ASSOC_SMC, GUI.AssocSmc ? BST_CHECKED : BST_UNCHECKED);
			CheckDlgButton(hDlg, IDC_ASSOC_SWC, GUI.AssocSwc ? BST_CHECKED : BST_UNCHECKED);
			CheckDlgButton(hDlg, IDC_ASSOC_FIG, GUI.AssocFig ? BST_CHECKED : BST_UNCHECKED);
			CheckDlgButton(hDlg, IDC_ASSOC_BS,  GUI.AssocBs  ? BST_CHECKED : BST_UNCHECKED);
			CheckDlgButton(hDlg, IDC_ASSOC_ST,  GUI.AssocSt  ? BST_CHECKED : BST_UNCHECKED);
			CheckDlgButton(hDlg, IDC_ASSOC_GB,  GUI.AssocGb  ? BST_CHECKED : BST_UNCHECKED);
			CheckDlgButton(hDlg, IDC_ASSOC_GBC, GUI.AssocGbc ? BST_CHECKED : BST_UNCHECKED);
			CheckDlgButton(hDlg, IDC_ASSOC_EXEICON, GUI.AssocUseExeIcon ? BST_CHECKED : BST_UNCHECKED);
			CaptureAssocLayout(hDlg);
			LayoutAssocChecks(hDlg, GUI.AddToRegistry);
			CheckDlgButton(hDlg,IDC_HIRESAVI,GUI.AVIHiRes ? BST_CHECKED : BST_UNCHECKED);
			CheckDlgButton(hDlg, IDC_CONFIRMSAVELOAD, GUI.ConfirmSaveLoad ? BST_CHECKED : BST_UNCHECKED);
			InitBackdropCycleList(hDlg);

			int inum = 0;
			lstrcpy(paths[inum++],GUI.RomDir);
			SendDlgItemMessage(hDlg,IDC_DIRCOMBO,CB_ADDSTRING,0,(LPARAM)_L(SETTINGS_OPTION_DIRECTORY_ROMS));
			lstrcpy(paths[inum++],GUI.ScreensDir);
			SendDlgItemMessage(hDlg,IDC_DIRCOMBO,CB_ADDSTRING,0,(LPARAM)_L(SETTINGS_OPTION_DIRECTORY_SCREENS));
			lstrcpy(paths[inum++],GUI.MovieDir);
			SendDlgItemMessage(hDlg,IDC_DIRCOMBO,CB_ADDSTRING,0,(LPARAM)_L(SETTINGS_OPTION_DIRECTORY_MOVIES));
			lstrcpy(paths[inum++],GUI.SPCDir);
			SendDlgItemMessage(hDlg,IDC_DIRCOMBO,CB_ADDSTRING,0,(LPARAM)_L(SETTINGS_OPTION_DIRECTORY_SPCS));
			lstrcpy(paths[inum++],GUI.FreezeFileDir);
			SendDlgItemMessage(hDlg,IDC_DIRCOMBO,CB_ADDSTRING,0,(LPARAM)_L(SETTINGS_OPTION_DIRECTORY_SAVES));
			lstrcpy(paths[inum++],GUI.SRAMFileDir);
			SendDlgItemMessage(hDlg,IDC_DIRCOMBO,CB_ADDSTRING,0,(LPARAM)_L(SETTINGS_OPTION_DIRECTORY_SRAM));
			lstrcpy(paths[inum++],GUI.PatchDir);
			SendDlgItemMessage(hDlg,IDC_DIRCOMBO,CB_ADDSTRING,0,(LPARAM)_L(SETTINGS_OPTION_DIRECTORY_PATCHES));
			lstrcpy(paths[inum++], GUI.CheatDir);
			SendDlgItemMessage(hDlg, IDC_DIRCOMBO, CB_ADDSTRING, 0, (LPARAM)_L(SETTINGS_OPTION_DIRECTORY_CHEATS));
			lstrcpy(paths[inum++],GUI.BiosDir);
			SendDlgItemMessage(hDlg,IDC_DIRCOMBO,CB_ADDSTRING,0,(LPARAM)_L(SETTINGS_OPTION_DIRECTORY_BIOS));
			lstrcpy(paths[inum++],GUI.SatDir);
			SendDlgItemMessage(hDlg,IDC_DIRCOMBO,CB_ADDSTRING,0,(LPARAM)_L(SETTINGS_OPTION_DIRECTORY_SATDATA));
			lstrcpy(paths[inum++],GUI.ProfileDir);
			SendDlgItemMessage(hDlg,IDC_DIRCOMBO,CB_ADDSTRING,0,(LPARAM)_L(SETTINGS_OPTION_DIRECTORY_PROFILES));

			SendDlgItemMessage(hDlg,IDC_DIRCOMBO,CB_SETCURSEL,(WPARAM)0,0);
 			SetDlgItemText(hDlg, IDC_CUSTOM_FOLDER_FIELD, paths[0]);
			which = 0;

			SetCurrentDirectory(S9xGetDirectoryT(DEFAULT_DIR));
		}
		case WM_PAINT:
		{
		PAINTSTRUCT ps;
		BeginPaint (hDlg, &ps);

		EndPaint (hDlg, &ps);
		}
		return true;
	case WM_HSCROLL:
		if ((HWND)lParam == GetDlgItem(hDlg, IDC_FF_SPEED))
			ShowFFSpeedStop(hDlg, IDC_FF_SPEED_TEXT, (int)SendDlgItemMessage(hDlg, IDC_FF_SPEED, TBM_GETPOS, 0, 0));
		else if ((HWND)lParam == GetDlgItem(hDlg, IDC_FF_SPEED_GB))
			ShowFFSpeedStop(hDlg, IDC_FF_SPEED_GB_TEXT, (int)SendDlgItemMessage(hDlg, IDC_FF_SPEED_GB, TBM_GETPOS, 0, 0));
		else if ((HWND)lParam == GetDlgItem(hDlg, IDC_GB_TILT_SENS))
			ShowTiltSensitivity(hDlg);
		return true;
	case WM_TIMER:
		if (wParam == TILT_TEST_TIMER)
			UpdateTiltTest(hDlg);
		return true;
	case WM_NOTIFY:
		return OnBackdropCycleNotify(hDlg, (NMHDR *)lParam);
	case kBackdropUntickMsg:
		ListView_SetItemState(GetDlgItem(hDlg, IDC_BACKDROP_CYCLE), (int)wParam, INDEXTOSTATEIMAGEMASK(1), LVIS_STATEIMAGEMASK);
		return true;
	case WM_COMMAND:
		{
			switch(LOWORD(wParam))
			{
			case IDC_BROWSE:
				{
					LPMALLOC lpm=NULL;
					LPITEMIDLIST iidl=NULL;
					BROWSEINFO bi;
					memset(&bi, 0, sizeof(BROWSEINFO));
					TCHAR path[MAX_PATH];
					_tfullpath(path, paths[which], MAX_PATH);
					TCHAR title[]=SETTINGS_TITLE_SELECTFOLDER;
					bi.hwndOwner=hDlg;
					bi.pszDisplayName=path;
					bi.lpszTitle=title;
					bi.lpfn = SetSelProc;
					bi.lParam = (LPARAM)(LPCSTR) path;
                    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_EDITBOX;
					iidl=SHBrowseForFolder(&bi);
					if(iidl) SHGetPathFromIDList(iidl, path);

					SHGetMalloc(&lpm);
					lpm->Free(iidl);
					absToRel(paths[which], path, S9xGetDirectoryT(DEFAULT_DIR));
 					SetDlgItemText(hDlg, IDC_CUSTOM_FOLDER_FIELD, paths[which]);
				}
				break;
			case IDC_BACKDROP_CYCLE_UP:
			case IDC_BACKDROP_CYCLE_DOWN:
				{
					HWND list = GetDlgItem(hDlg, IDC_BACKDROP_CYCLE);
					const int sel = ListView_GetNextItem(list, -1, LVNI_SELECTED);
					MoveBackdropCycleRow(list, sel, sel + (LOWORD(wParam) == IDC_BACKDROP_CYCLE_UP ? -1 : 1));
				}
				break;
			case IDC_BACKDROP_CYCLE_RESET:
				{
					HWND list = GetDlgItem(hDlg, IDC_BACKDROP_CYCLE);
					g_backdropCycleEdit = DefaultBackdropCycle();
					FillBackdropCycleList(list, ListView_GetNextItem(list, -1, LVNI_SELECTED));
				}
				break;
			case IDC_ADD_REGISTRY:
				// reveal the per-type ticks only while the master is on
				LayoutAssocChecks(hDlg, BST_CHECKED == IsDlgButtonChecked(hDlg, IDC_ADD_REGISTRY));
				break;
			case IDC_CUSTOM_FOLDER_FIELD:
				which = SendDlgItemMessage(hDlg,IDC_DIRCOMBO,CB_GETCURSEL,0,0);
				GetDlgItemText(hDlg, IDC_CUSTOM_FOLDER_FIELD, paths[which], MAX_PATH);
				break;
			case IDC_GB_TILT_SOURCE:
				if (HIWORD(wParam) == CBN_SELCHANGE)
				{
					const LRESULT mode = SendDlgItemMessage(hDlg, IDC_GB_TILT_SOURCE, CB_GETCURSEL, 0, 0);
					if (mode >= 0 && mode <= 2)
						ShowTiltMode(hDlg, (int)mode);
				}
				break;
			case IDC_DIRCOMBO:
				which = SendDlgItemMessage(hDlg,IDC_DIRCOMBO,CB_GETCURSEL,0,0);
 				SetDlgItemText(hDlg, IDC_CUSTOM_FOLDER_FIELD, paths[which]);
				break;
			case IDOK:
				{
					int inum = 0;
					lstrcpy(GUI.RomDir,paths[inum++]);
					lstrcpy(GUI.ScreensDir,paths[inum++]);
					lstrcpy(GUI.MovieDir,paths[inum++]);
					lstrcpy(GUI.SPCDir,paths[inum++]);
					lstrcpy(GUI.FreezeFileDir,paths[inum++]);
					lstrcpy(GUI.SRAMFileDir,paths[inum++]);
					lstrcpy(GUI.PatchDir,paths[inum++]);
					lstrcpy(GUI.CheatDir, paths[inum++]);
					lstrcpy(GUI.BiosDir,paths[inum++]);
					lstrcpy(GUI.SatDir,paths[inum++]);
					lstrcpy(GUI.ProfileDir,paths[inum++]);

					GUI.CustomRomOpen = (BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_CUSTOMROMOPEN));
					GUI.AVIHiRes = (BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_HIRESAVI));
					GUI.ConfirmSaveLoad = (BST_CHECKED == IsDlgButtonChecked(hDlg, IDC_CONFIRMSAVELOAD));
					FormatBackdropCycle(g_backdropCycleEdit, GUI.BackdropCycle, sizeof(GUI.BackdropCycle));
					bool AddRegistryChecked = (BST_CHECKED == IsDlgButtonChecked(hDlg, IDC_ADD_REGISTRY));
					// store first: RegisterExt consults these to decide per type
					GUI.AssocSfc = (BST_CHECKED == IsDlgButtonChecked(hDlg, IDC_ASSOC_SFC));
					GUI.AssocSmc = (BST_CHECKED == IsDlgButtonChecked(hDlg, IDC_ASSOC_SMC));
					GUI.AssocSwc = (BST_CHECKED == IsDlgButtonChecked(hDlg, IDC_ASSOC_SWC));
					GUI.AssocFig = (BST_CHECKED == IsDlgButtonChecked(hDlg, IDC_ASSOC_FIG));
					GUI.AssocBs  = (BST_CHECKED == IsDlgButtonChecked(hDlg, IDC_ASSOC_BS));
					GUI.AssocSt  = (BST_CHECKED == IsDlgButtonChecked(hDlg, IDC_ASSOC_ST));
					GUI.AssocGb  = (BST_CHECKED == IsDlgButtonChecked(hDlg, IDC_ASSOC_GB));
					GUI.AssocGbc = (BST_CHECKED == IsDlgButtonChecked(hDlg, IDC_ASSOC_GBC));
					GUI.AssocUseExeIcon = (BST_CHECKED == IsDlgButtonChecked(hDlg, IDC_ASSOC_EXEICON));

					if (AddRegistryChecked)
					{
						// always re-run -- the per-type ticks may have changed
						// even when the master checkbox did not
						RegisterProgid();
						RegisterExts();
					}
					else if (GUI.AddToRegistry)
						S9xWinRemoveRegistryKeys();
					GUI.AddToRegistry = AddRegistryChecked;

					Settings.TurboSkipFrames=SendDlgItemMessage(hDlg, IDC_SPIN_TURBO_SKIP, UDM_GETPOS, 0,0);
					GUI.FastForwardSpeed = kFFSpeedStops[SendDlgItemMessage(hDlg, IDC_FF_SPEED, TBM_GETPOS, 0, 0)];
					GUI.FastForwardSpeedGB = kFFSpeedStops[SendDlgItemMessage(hDlg, IDC_FF_SPEED_GB, TBM_GETPOS, 0, 0)];
					for (unsigned int m = 0; m < 3; m++)
						TiltSensitivityOf(m) = s_tiltDlgSens[m];
					GUI.GBTiltSource = (unsigned int)s_tiltDlgMode;
					Settings.AutoMaxSkipFrames=SendDlgItemMessage(hDlg, IDC_SPIN_MAX_SKIP, UDM_GETPOS, 0,0);
					Settings.AutoSaveDelay=SendDlgItemMessage(hDlg, IDC_SRAM_SPIN, UDM_GETPOS, 0,0);
                    GUI.rewindGranularity = SendDlgItemMessage(hDlg, IDC_REWIND_GRANULARITY_SPIN, UDM_GETPOS, 0,0);
					Settings.SuperFXClockMultiplier = SendDlgItemMessage(hDlg, IDC_SFXSPEED_SPIN, UDM_GETPOS, 0, 0);
                    if(GUI.rewindGranularity==0) GUI.rewindGranularity = 1;
                    unsigned int newRewindBufSize = SendDlgItemMessage(hDlg, IDC_REWIND_BUFFER_SPIN, UDM_GETPOS, 0,0);
                    if(GUI.rewindBufferSize != newRewindBufSize) {
                        GUI.rewindBufferSize = newRewindBufSize;
                        if(!Settings.StopEmulation) stateMan.init(GUI.rewindBufferSize * 1024 * 1024);
                    }

					WinSaveConfigFile();
				}
				/* fall through */
			case IDCANCEL:
				EndDialog(hDlg, 0);
				return true;
				break;
			default: return false; break;
			}
		}
	default:return false;
	}
}

#define SKIP_FLOPPY

static bool ExtensionIsValid(const TCHAR * filename)
{
	ExtList* curr=valid_ext;
	while(curr!=NULL)
	{
		if(curr->extension==NULL)
		{
			if(NULL==_tcsstr(filename, TEXT(".")))
				return true;
		}
		else if(filename[(lstrlen(filename)-1)-lstrlen(curr->extension)]=='.')
		{
			if(0==_tcsncicmp(&filename[(lstrlen(filename))-lstrlen(curr->extension)],
				curr->extension, lstrlen(curr->extension)))
				return true;
		}
		curr=curr->next;
	}
	return false;
}

bool IsCompressed(const TCHAR* filename)
{
	ExtList* curr=valid_ext;
	while(curr!=NULL)
	{
		if(curr->extension==NULL)
		{
			if(NULL==_tcsstr(filename, TEXT(".")))
				return curr->compressed;
		}
		else if(filename[(lstrlen(filename)-1)-lstrlen(curr->extension)]=='.')
		{
			if(0==_tcsncicmp(&filename[(lstrlen(filename))-lstrlen(curr->extension)],
				curr->extension, lstrlen(curr->extension)))
				return curr->compressed;
		}
		curr=curr->next;
	}
	return false;
}

inline bool AllASCII(char *b, int size)
{
	for (int i = 0; i < size; i++)
	{
		if (b[i] < 32 || b[i] > 126)
		{
			return(false);
		}
	}
	return(true);
}

inline int InfoScore(char *Buffer)
{
	int score = 0;
	if (Buffer[28] + (Buffer[29] << 8) +
		Buffer[30] + (Buffer[31] << 8) == 0xFFFF)
	{	score += 3; }

	if (Buffer[26] == 0x33) { score += 2; }
	if ((Buffer[21] & 0xf) < 4) {	score += 2; }
	if (!(Buffer[61] & 0x80)) { score -= 4; }
	if ((1 << (Buffer[23] - 7)) > 48) { score -= 1; }
	if (Buffer[25] < 14) { score += 1; }
	if (!AllASCII(Buffer, 20)) { score -= 1; }

	return (score);
}

inline unsigned short sum(unsigned char *array, unsigned int size = HEADER_SIZE)
{
	unsigned short theSum = 0;
	for (unsigned int i = 0; i < size; i++)
	{
		theSum += array[i];
	}
	return(theSum);
}

void rominfo(const TCHAR *filename, TCHAR *namebuffer, TCHAR *sizebuffer)
{
	lstrcpy(namebuffer, ROM_ITEM_DESCNOTAVAILABLE);
	lstrcpy(sizebuffer, TEXT("? Mbits"));

#ifdef UNZIP_SUPPORT
	if(IsCompressed(filename))
	{
		unzFile uf = unzOpen(_tToChar(filename));
		if(uf)
		{
			unz_file_info info;
			if(UNZ_OK == unzGetCurrentFileInfo(uf, &info, 0,0,0,0,0,0))
			{
				if (info.uncompressed_size < 0x8000) // Smaller than a block
					lstrcpy(namebuffer, ROM_ITEM_NOTAROM);
				else
					lstrcpy(namebuffer, ROM_ITEM_COMPRESSEDROMDESCRIPTION);

				// should subtract header size, so this may be slightly off, but it's better than "? MBits"
				double MBitD = (double)(info.uncompressed_size - 0) / 0x100000 * 8;
				int MBitI = (int)MBitD;
				int sizeIndex;
				if(0!=(MBitI / 10))
				{
					sizebuffer[0] = MBitI / 10 + TEXT('0');
					sizeIndex = 1;
				}
				else
					sizeIndex = 0;
				sizebuffer[sizeIndex+0] = MBitI % 10 + TEXT('0');
				sizebuffer[sizeIndex+1] = TEXT('.');
				sizebuffer[sizeIndex+2] = (char)((MBitD - MBitI) * 10) + TEXT('0');
				sizebuffer[sizeIndex+3] = (char)((int)((MBitD - MBitI) * 100) % 10) + TEXT('0');
				sizebuffer[sizeIndex+4] = TEXT(' ');
				sizebuffer[sizeIndex+5] = TEXT('M');
				sizebuffer[sizeIndex+6] = TEXT('b');
				sizebuffer[sizeIndex+7] = TEXT('i');
				sizebuffer[sizeIndex+8] = TEXT('t');
				sizebuffer[sizeIndex+9] = TEXT('\0');
			}
			unzClose(uf);
		}
		return;
	}
#endif

	struct _stat filestats;
	_tstat(filename, &filestats);

	int HeaderSize = 0;

	if (filestats.st_size >= 0x8000)
	{
		ifstream ROMFile(filename, ios::in | ios::binary);
		if (ROMFile)
		{
			int HasHeadScore = 0, NoHeadScore = 0,
				HeadRemain = filestats.st_size & 0x7FFF;

			switch(HeadRemain)
			{
			case 0:
				NoHeadScore += 3;
				break;

			case HEADER_SIZE:
				HasHeadScore += 2;
				break;
			}

			unsigned char HeaderBuffer[HEADER_SIZE];
			ROMFile.read((char *)HeaderBuffer, HEADER_SIZE);

			if (sum(HeaderBuffer) < 2500) { HasHeadScore += 2; }

			//SMC/SWC Header
			if (HeaderBuffer[8] == 0xAA &&
				HeaderBuffer[9] == 0xBB &&
				HeaderBuffer[10]== 4)
			{ HasHeadScore += 3; }
			//FIG Header
			else if ((HeaderBuffer[4] == 0x77 && HeaderBuffer[5] == 0x83) ||
				(HeaderBuffer[4] == 0xDD && HeaderBuffer[5] == 0x82) ||
				(HeaderBuffer[4] == 0xDD && HeaderBuffer[5] == 2) ||
				(HeaderBuffer[4] == 0xF7 && HeaderBuffer[5] == 0x83) ||
				(HeaderBuffer[4] == 0xFD && HeaderBuffer[5] == 0x82) ||
				(HeaderBuffer[4] == 0x00 && HeaderBuffer[5] == 0x80) ||
				(HeaderBuffer[4] == 0x47 && HeaderBuffer[5] == 0x83) ||
				(HeaderBuffer[4] == 0x11 && HeaderBuffer[5] == 2))
			{ HasHeadScore += 2; }
			else if (!strncmp("GAME DOCTOR SF 3", (char *)HeaderBuffer, 16))
			{ HasHeadScore += 5; }

			HeaderSize = HasHeadScore > NoHeadScore ? HEADER_SIZE : 0;

			bool EHi = false;
			if (filestats.st_size - HeaderSize >= 0x500000)
			{
				ROMFile.seekg(0x40FFC0 + HeaderSize, ios::beg);
				ROMFile.read((char *)HeaderBuffer, INFO_LEN);
				if (InfoScore((char *)HeaderBuffer) > 1)
				{
					EHi = true;
					_tcsncpy(namebuffer, _tFromMS932((char *)HeaderBuffer), 21);
				}
			}

			if (!EHi)
			{
				if (filestats.st_size - HeaderSize >= 0x10000)
				{
					char LoHead[INFO_LEN], HiHead[INFO_LEN];

					ROMFile.seekg(0x7FC0 + HeaderSize, ios::beg);
					ROMFile.read(LoHead, INFO_LEN);
					int LoScore = InfoScore(LoHead);

					ROMFile.seekg(0xFFC0 + HeaderSize, ios::beg);
					ROMFile.read(HiHead, INFO_LEN);
					int HiScore = InfoScore(HiHead);

					_tcsncpy(namebuffer, _tFromMS932(LoScore > HiScore ? LoHead : HiHead), 21);

					if (filestats.st_size - HeaderSize >= 0x20000)
					{
						ROMFile.seekg((filestats.st_size - HeaderSize) / 2 + 0x7FC0 + HeaderSize, ios::beg);
						ROMFile.read(LoHead, INFO_LEN);
						int IntLScore = InfoScore(LoHead) / 2;

						if (IntLScore > LoScore && IntLScore > HiScore)
						{
							_tcsncpy(namebuffer, _tFromMS932(LoHead), 21);
						}
					}
				}
				else //ROM only has one block
				{
					char buf[21];
					ROMFile.seekg(0x7FC0 + HeaderSize, ios::beg);
					ROMFile.read(buf, 21);
					_tcsncpy(namebuffer,_tFromMS932(buf),21);
				}
			}
			ROMFile.close();
		}
		else //Couldn't open file
		{
			lstrcpy(namebuffer, ROM_ITEM_CANTOPEN);
		}
	}
	else //Smaller than a block
	{
		lstrcpy(namebuffer, ROM_ITEM_NOTAROM);
	}

	double MBitD = (double)(filestats.st_size - HeaderSize) / 0x100000 * 8;
	int MBitI = (int)MBitD;
	int sizeIndex;
	if(0!=(MBitI / 10))
	{
		sizebuffer[0] = MBitI / 10 + TEXT('0');
		sizeIndex = 1;
	}
	else
		sizeIndex = 0;
	sizebuffer[sizeIndex+0] = MBitI % 10 + TEXT('0');
	sizebuffer[sizeIndex+1] = TEXT('.');
	sizebuffer[sizeIndex+2] = (char)((MBitD - MBitI) * 10) + TEXT('0');
	sizebuffer[sizeIndex+3] = (char)((int)((MBitD - MBitI) * 100) % 10) + TEXT('0');
	sizebuffer[sizeIndex+4] = TEXT(' ');
	sizebuffer[sizeIndex+5] = TEXT('M');
	sizebuffer[sizeIndex+6] = TEXT('b');
	sizebuffer[sizeIndex+7] = TEXT('i');
	sizebuffer[sizeIndex+8] = TEXT('t');
	sizebuffer[sizeIndex+9] = TEXT('\0');
	namebuffer[21] = TEXT('\0');
}

void GetPathFromTree( HWND hDlg, UINT tree, TCHAR* selected, HTREEITEM hItem)
{
	TVITEM tv;
	TCHAR temp[MAX_PATH];
	temp[0]=('\0');
	memset(&tv, 0, sizeof(TVITEM));
	HTREEITEM hTreeTemp=hItem;

	if(tv.iImage==7)
	{
		tv.mask=TVIF_HANDLE|TVIF_IMAGE;
		tv.hItem=hTreeTemp;
		tv.iImage=6;
		TreeView_SetItem(GetDlgItem(hDlg, tree),&tv);
		memset(&tv, 0, sizeof(TVITEM));
	}

	tv.mask=TVIF_HANDLE|TVIF_TEXT;
	tv.hItem=hTreeTemp;
	tv.pszText=temp;
	tv.cchTextMax =MAX_PATH;
	TreeView_GetItem(GetDlgItem(hDlg, tree), &tv);

	_stprintf(selected, TEXT("%s"), temp);
	while(TreeView_GetParent(GetDlgItem(hDlg, tree), hTreeTemp))
	{
		temp[0]=TEXT('\0');
		hTreeTemp=TreeView_GetParent(GetDlgItem(hDlg, tree), hTreeTemp);
		tv.mask=TVIF_HANDLE|TVIF_TEXT;
		tv.hItem=hTreeTemp;
		tv.pszText=temp;
		tv.cchTextMax =MAX_PATH;
		TreeView_GetItem(GetDlgItem(hDlg, tree), &tv);
		_stprintf(temp, TEXT("%s\\%s"),temp, selected);
		lstrcpy(selected, temp);
	}
}

typedef struct RomDataCacheNode
{
	TCHAR* fname;
	TCHAR* rname;
	TCHAR* rmbits;
	struct RomDataCacheNode* next;
} RomDataList;

void ClearCacheList(RomDataList* rdl)
{
	RomDataList* temp=rdl;
	RomDataList* temp2=NULL;
	if(rdl==NULL)
		return;
	do
	{
		temp2=temp->next;
		if(temp->fname)
			delete [] temp->fname;
		if(temp->rmbits)
			delete [] temp->rmbits;
		if(temp->rname)
			delete [] temp->rname;
		delete temp;
		temp=temp2;
	}
	while(temp!=NULL);
}


void ExpandDir(TCHAR * selected, HTREEITEM hParent, HWND hDlg)
{
	TCHAR temp[MAX_PATH];
	WIN32_FIND_DATA wfd;
	memset(&wfd, 0, sizeof(WIN32_FIND_DATA));
	lstrcat(selected, TEXT("\\*"));
	HANDLE hFind=FindFirstFile(selected,&wfd);
	selected[(lstrlen(selected)-1)]=TEXT('\0');

	do
	{
		if(wfd.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)
		{
			if(lstrcmp(wfd.cFileName, TEXT("."))&&lstrcmp(wfd.cFileName, TEXT("..")))
			{
				//skip these, add the rest.
				TV_INSERTSTRUCT tvis;
				memset(&tvis, 0, sizeof(TV_INSERTSTRUCT));
				tvis.hParent=hParent;
				tvis.hInsertAfter=TVI_SORT;
				tvis.item.mask = TVIF_STATE | TVIF_TEXT | TVIF_IMAGE | TVIF_SELECTEDIMAGE;
				tvis.item.pszText=wfd.cFileName;
				tvis.item.cchTextMax=MAX_PATH;
				const bool locked = (wfd.dwFileAttributes&(FILE_ATTRIBUTE_READONLY|FILE_ATTRIBUTE_ENCRYPTED|FILE_ATTRIBUTE_OFFLINE))!=0;
				const bool hidden = (wfd.dwFileAttributes&(FILE_ATTRIBUTE_HIDDEN))!=0;
				tvis.item.iImage=hidden?9:(locked?8:7);
				tvis.item.iSelectedImage=locked?8:6;
				HTREEITEM hNewTree=TreeView_InsertItem(GetDlgItem(hDlg, IDC_ROM_DIR),&tvis);

				lstrcpy(temp, selected);
				lstrcat(temp, wfd.cFileName);
				lstrcat(temp, TEXT("\\*"));

				bool subdir=false;
				WIN32_FIND_DATA wfd2;
				memset(&wfd2, 0, sizeof(WIN32_FIND_DATA));
				HANDLE hFind2=FindFirstFile(temp,&wfd2);
				do
				{
					if(wfd2.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)
					{
						if(lstrcmp(wfd2.cFileName, TEXT("."))&&lstrcmp(wfd2.cFileName, TEXT("..")))
						{
							subdir=true;
						}
					}
				}
				while(FindNextFile(hFind2, &wfd2)&&!subdir);

				if(subdir)
				{
					TV_INSERTSTRUCT tvis;
					memset(&tvis, 0, sizeof(TV_INSERTSTRUCT));
					tvis.hParent=hNewTree;
					tvis.hInsertAfter=TVI_SORT;
					TreeView_InsertItem(GetDlgItem(hDlg, IDC_ROM_DIR),&tvis);

				}
				FindClose(hFind2);

			}
		}
	}
	while(FindNextFile(hFind, &wfd));

	FindClose(hFind);
	//scan for folders
}



void ListFilesFromFolder(HWND hDlg, RomDataList** prdl)
{
	RomDataList* rdl= *prdl;
	RomDataList* current=NULL;
	int count=0;
	TVITEM tv;
	TCHAR temp[MAX_PATH];
	TCHAR selected[MAX_PATH]; // directory path
	temp[0]='\0';
	memset(&tv, 0, sizeof(TVITEM));
	HTREEITEM hTreeItem=TreeView_GetSelection(GetDlgItem(hDlg, IDC_ROM_DIR));

	GetPathFromTree(hDlg, IDC_ROM_DIR, selected, hTreeItem);

	SendDlgItemMessage(hDlg, IDC_ROMLIST, WM_SETREDRAW, FALSE, 0);
	ListView_DeleteAllItems(GetDlgItem(hDlg, IDC_ROMLIST));
	ClearCacheList(rdl);
	rdl=NULL;
	//Add items here.

	WIN32_FIND_DATA wfd;
	memset(&wfd, 0, sizeof(WIN32_FIND_DATA));

	lstrcat(selected, TEXT("\\*"));

	HANDLE hFind=FindFirstFile(selected, &wfd);
	selected[(lstrlen(selected)-1)]=TEXT('\0');
	do
	{
		if(wfd.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)
			continue;
		if(ExtensionIsValid(wfd.cFileName))
		{
			RomDataList* newitem=new RomDataList;
			memset(newitem, 0, sizeof(RomDataList));
			newitem->fname=new TCHAR[1+lstrlen(wfd.cFileName)];
			lstrcpy(newitem->fname, wfd.cFileName);

			// hide ntldr and no-name files
			if(!newitem->fname || !*newitem->fname || (!lstrcmp(newitem->fname, TEXT("ntldr")) && lstrlen(selected)<4))
				continue;

			// too small to be a ROM
			if (wfd.nFileSizeLow < 0x8000 && !IsCompressed(wfd.cFileName))
				continue;

			count++;

			if(!rdl)
				rdl=newitem;
			else
			{
				if(0>_tcsicmp(newitem->fname,rdl->fname))
				{
					newitem->next=rdl;
					rdl=newitem;
				}
				else
				{
					RomDataList* trail=rdl;
					current=rdl->next;
					while(current!=NULL&&0<_tcsicmp(newitem->fname,current->fname))
					{
						trail=current;
						current=current->next;
					}
					newitem->next=current;
					trail->next=newitem;
				}
			}
		}
	}
	while(FindNextFile(hFind, &wfd));

	FindClose(hFind);

		SendDlgItemMessage(hDlg, IDC_ROMLIST, WM_SETREDRAW, TRUE, 0);
	*prdl=rdl;
	ListView_SetItemCountEx (GetDlgItem(hDlg, IDC_ROMLIST), count, 0);
	ListView_SetItemState (GetDlgItem(hDlg,IDC_ROMLIST), 0, LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
}


// File -> BIOS Manager: a card per supported BIOS on a scrolling panel. A blank
// card means that BIOS is unavailable or runs its built-in; nothing is searched for.
// Per-card verdict, for the status line: green for OK, a red cross for trouble.
static S9xBiosPathStatus s_bios_status[S9X_NUM_BIOS_SLOTS];
static bool              s_bios_note[S9X_NUM_BIOS_SLOTS];   // the status is the slot's note
static HWND              s_bios_tip;       // one tooltip over the statuses and icons
static HFONT             s_bios_bold;      // the sidebar's family headings
static HFONT             s_bios_italic;    // the notes
static HFONT             s_bios_glyphs;    // Segoe MDL2 Assets for the sidebar's icons; NULL without it
static HICON             s_bios_icons[2];  // Browse's folder and Clear's bin
static HWND              s_bios_cards;     // the panel the cards sit on; it holds every row's controls
static RECT              s_bios_card[S9X_NUM_BIOS_SLOTS];   // each shown card, in unscrolled panel space
static int               s_bios_scroll;    // how far the panel is scrolled
static int               s_bios_content;   // the shown cards' height
static int               s_bios_pick = -1; // the sidebar entry they were laid out for

// A row's control, on the cards panel.
static HWND BiosRowItem(int base, int slot)
{
	return GetDlgItem(s_bios_cards, base + slot);
}

// `from` moved `a`/256 of the way to `to`.
static COLORREF BiosMix(COLORREF from, COLORREF to, int a)
{
	return RGB((GetRValue(from) * (256 - a) + GetRValue(to) * a) / 256,
	           (GetGValue(from) * (256 - a) + GetGValue(to) * a) / 256,
	           (GetBValue(from) * (256 - a) + GetBValue(to) * a) / 256);
}

// The sidebar's families and their slots come from the core (S9xGetBiosFamily); each heading
// gets an icon, a Segoe MDL2 Assets glyph.
static const wchar_t kBiosFamilyIcons[S9X_BIOS_NUM_FAMILIES] = { 0xE7FC, 0xEA86, 0xE950, 0xE8EA };

// Sidebar item data: a slot number, kBiosHeading + family for a heading, or
// kBiosSubgroup + group for a group that only names the slots under it.
static const int kBiosHeading  = S9X_NUM_BIOS_SLOTS;
static const int kBiosSubgroup = kBiosHeading + S9X_BIOS_NUM_FAMILIES;

// Per sidebar entry (by item data): whether the entries under it are listed.
static bool s_bios_open[kBiosSubgroup + S9X_BIOS_NUM_GROUPS];

// A slot's place under a parent entry (the core's S9xGetBiosNesting), its parent as item data:
// another slot or kBiosSubgroup + group. NULL for a slot straight under its family's heading.
struct BiosChild { int slot, parent; bool listed; const char *name; };
static const BiosChild *BiosManagerChild(int slot)
{
	static BiosChild kids[S9X_NUM_BIOS_SLOTS];
	if (slot < 0 || slot >= S9X_NUM_BIOS_SLOTS)
		return NULL;
	const S9xBiosNesting n = S9xGetBiosNesting(slot);
	if (n.parent < 0)
		return NULL;
	const int parent = (n.parent >= S9X_BIOS_UNDER_GROUP) ? kBiosSubgroup + n.parent - S9X_BIOS_UNDER_GROUP : n.parent;
	kids[slot] = { slot, parent, n.listed != 0, n.name };
	return &kids[slot];
}

// The family a heading's item data names; -1 for any other entry.
static int BiosManagerHeadingOf(int data)
{
	return (data >= kBiosHeading && data < kBiosSubgroup) ? data - kBiosHeading : -1;
}

// Whether an entry has others listed under it, and so a [+]/[-] box.
static bool BiosManagerHasChildren(int data)
{
	if (data >= kBiosHeading)
		return true;
	for (int slot = 0; slot < S9X_NUM_BIOS_SLOTS; slot++)
		if (const BiosChild *c = BiosManagerChild(slot))
			if (c->parent == data && c->listed)
				return true;
	return false;
}

// Sidebar indent: 0 for a heading, 1 for a slot or subgroup, 2 for one nested
// under another.
static int BiosManagerListLevel(int data)
{
	if (data >= kBiosSubgroup)
		return 1;
	return BiosManagerHeadingOf(data) >= 0 ? 0 : BiosManagerChild(data) ? 2 : 1;
}

// The controls that make up one slot's row.
// A row without info has no icon, one without a chip mode no mode box or speed chart.
static const int kBiosRowCtrls[] = { IDC_BIOSMGR_LABEL0, IDC_BIOSMGR_INFO0, IDC_BIOSMGR_BENCH0,
                                     IDC_BIOSMGR_EDIT0, IDC_BIOSMGR_BROWSE0, IDC_BIOSMGR_CLEAR0,
                                     IDC_BIOSMGR_MODE0, IDC_BIOSMGR_STATUS0 };

// A chip row's modes, in its box's order.
static const struct { const TCHAR *name; int mode; } kBiosChipModes[] =
{
	{ TEXT("Legacy (HLE)"), S9X_CHIP_HLE },
	{ TEXT("Native (LLE)"), S9X_CHIP_NATIVE },
	{ TEXT("Firmware"),     S9X_CHIP_FIRMWARE },
};

// The speed chart's figures are the core's (S9xGetBiosBench), per mode in kBiosChipModes order.
// Each mode's colour in the speed chart and on its button.
static const COLORREF kBiosBenchInk[3] = { RGB(0x8E, 0x9A, 0xA6), RGB(0x2E, 0x9E, 0x4F), RGB(0x2F, 0x7E, 0xD8) };

// Select... starts in the BIOS folder from Emulation -> Settings when one is
// set and exists, otherwise beside the executable. Resolved here rather than
// through S9xGetDirectoryT, which would create the folder.
static const TCHAR *BiosSelectInitialDir(void)
{
	static TCHAR dir[MAX_PATH];
	if (GUI.BiosDir[0] &&
	    PathCombine(dir, S9xGetDirectoryT(DEFAULT_DIR), GUI.BiosDir) && PathIsDirectory(dir))
		return dir;
	return S9xGetDirectoryT(DEFAULT_DIR);
}

// The status line and its tooltip say the same thing: the tip is there for
// when a long path gets cut short. `note` shows it as the slot's own note.
static void BiosManagerSetStatus(HWND hDlg, int slot, const TCHAR *text, bool note = false)
{
	HWND status = BiosRowItem(IDC_BIOSMGR_STATUS0, slot);
	s_bios_note[slot] = note;
	SetWindowText(status, text);
	InvalidateRect(status, NULL, FALSE);
	if (!s_bios_tip) return;
	TOOLINFO ti = { 0 };
	ti.cbSize   = sizeof(ti);
	ti.hwnd     = hDlg;
	ti.uFlags   = TTF_IDISHWND | TTF_SUBCLASS;
	ti.uId      = (UINT_PTR) status;
	ti.lpszText = (LPTSTR) text;
	SendMessage(s_bios_tip, TTM_UPDATETIPTEXT, 0, (LPARAM) &ti);
}

// The mode a chip row's box shows; -1 for a row without one.
static int BiosManagerChipMode(HWND hDlg, int slot)
{
	HWND          box = BiosRowItem(IDC_BIOSMGR_MODE0, slot);
	const LRESULT sel = box ? SendMessage(box, CB_GETCURSEL, 0, 0) : CB_ERR;
	return (sel == CB_ERR) ? -1 : (int) SendMessage(box, CB_GETITEMDATA, sel, 0);
}

// A chip row's status when its mode takes no file, or Firmware has none.
static const TCHAR *BiosManagerChipNote(int mode)
{
	switch (mode)
	{
	case S9X_CHIP_HLE:    return _L(TEXT("Fastest (less accurate)"));
	case S9X_CHIP_NATIVE: return _L(TEXT("Fast (chip accurate)"));
	default:              return _L(TEXT("Nothing selected: Slow (chip accurate)"));
	}
}

static void BiosManagerRefreshStatus(HWND hDlg, int slot)
{
	TCHAR wtext[S9X_BIOS_PATH_MAX];
	GetWindowText(BiosRowItem(IDC_BIOSMGR_EDIT0, slot), wtext, S9X_BIOS_PATH_MAX);
	// A chip reads its file only in Firmware mode; otherwise the path waits greyed out.
	const int  mode    = BiosManagerChipMode(hDlg, slot);
	const bool file_on = mode < 0 || mode == S9X_CHIP_FIRMWARE;
	EnableWindow(BiosRowItem(IDC_BIOSMGR_EDIT0, slot), file_on);
	EnableWindow(BiosRowItem(IDC_BIOSMGR_BROWSE0, slot), file_on);
	// Nothing to clear on a blank row.
	EnableWindow(BiosRowItem(IDC_BIOSMGR_CLEAR0, slot), file_on && wtext[0] != TEXT('\0'));
	if (mode >= 0 && (!file_on || wtext[0] == TEXT('\0')))
	{
		s_bios_status[slot] = file_on ? S9X_BIOS_PATH_MISSING : S9X_BIOS_PATH_UNSET;
		BiosManagerSetStatus(hDlg, slot, BiosManagerChipNote(mode));
		return;
	}
	if (wtext[0] == TEXT('\0'))
	{
		s_bios_status[slot] = S9X_BIOS_PATH_UNSET;

		// Empty is fine for some slots and not others, so say which.
		const char *note = S9xGetBiosSlotInfo(slot)->note;
		Utf8ToWide  note_w(note ? note : "");
		BiosManagerSetStatus(hDlg, slot, (wchar_t *) note_w, true);
		return;
	}

	// Validate the typed text without disturbing the stored path.
	char saved[S9X_BIOS_PATH_MAX];
	strncpy(saved, S9xGetBiosPath(slot), S9X_BIOS_PATH_MAX - 1);
	saved[S9X_BIOS_PATH_MAX - 1] = '\0';
	S9xSetBiosPath(slot, WideToUtf8(wtext));
	std::string why;
	const S9xBiosPathStatus st = S9xCheckBiosPath(slot, &why);
	s_bios_status[slot] = st;
	S9xSetBiosPath(slot, saved);

	// The reason is the useful half: which size the slot wanted, or what the
	// file turned out to be. Falls back to the status when there is none.
	const bool exists = (GetFileAttributes(wtext) != INVALID_FILE_ATTRIBUTES);
	Utf8ToWide   why_w(why.c_str());
	std::wstring text;
	if (!exists || st == S9X_BIOS_PATH_MISSING) text = TEXT("not found");
	else if (st == S9X_BIOS_PATH_OK && mode >= 0)
		text = _L(TEXT("Slow (chip accurate)"));
	else if (st == S9X_BIOS_PATH_OK)
	{
		text = TEXT("OK");
		if (!why.empty()) text += TEXT(" - ") + std::wstring((wchar_t *) why_w);
	}
	else if (!why.empty())                      text = (wchar_t *) why_w;
	else if (st == S9X_BIOS_PATH_BAD_IMAGE)     text = TEXT("wrong image");
	else                                        text = TEXT("unexpected size");
	BiosManagerSetStatus(hDlg, slot, text.c_str());
}

// A chip row's speed chart button, after its info icon: a small bar chart in the modes' colours.
static void BiosManagerAddBenchIcon(HWND hDlg, int slot)
{
	if (!S9xBiosBenchScenes(slot)) return;

	const int size  = GetSystemMetrics(SM_CXSMICON);
	HWND      hIcon = CreateWindowEx(0, TEXT("STATIC"), NULL, WS_CHILD | SS_OWNERDRAW | SS_NOTIFY, 0, 0, size, size,
	                                 s_bios_cards, (HMENU) (INT_PTR) (IDC_BIOSMGR_BENCH0 + slot), g_hInst, NULL);
	if (hIcon && s_bios_tip)
	{
		TOOLINFO ti = { 0 };
		ti.cbSize   = sizeof(ti);
		ti.hwnd     = hDlg;
		ti.uFlags   = TTF_IDISHWND | TTF_SUBCLASS;
		ti.uId      = (UINT_PTR) hIcon;
		ti.lpszText = (LPTSTR) _L(TEXT("How fast Legacy, Native and Firmware run"));
		SendMessage(s_bios_tip, TTM_ADDTOOL, 0, (LPARAM) &ti);
	}
}

static void BiosManagerDrawBenchIcon(const DRAWITEMSTRUCT *dis)
{
	static const int kTall[3] = { 45, 65, 100 };   // percent of the icon, short to tall
	const RECT &rc = dis->rcItem;
	const int   w  = rc.right - rc.left, h = rc.bottom - rc.top;
	const int   bw = max(2, w / 4), gap = max(1, (w - 3 * bw) / 4);
	FillRect(dis->hDC, &rc, GetSysColorBrush(COLOR_WINDOW));
	for (int i = 0; i < 3; i++)
	{
		const int x   = rc.left + gap + i * (bw + gap);
		RECT      bar = { x, rc.bottom - 1 - (h - 2) * kTall[i] / 100, x + bw, rc.bottom - 1 };
		HBRUSH    ink = CreateSolidBrush(kBiosBenchInk[i]);
		FillRect(dis->hDC, &bar, ink);
		DeleteObject(ink);
	}
}

// A clickable info icon after the card's label.
static void BiosManagerAddInfoIcon(HWND hDlg, int slot)
{
	static HICON icon;
	const S9xBiosSlotInfo *info = S9xGetBiosSlotInfo(slot);
	if (!info->info) return;

	const int size = GetSystemMetrics(SM_CXSMICON);
	if (!icon && FAILED(LoadIconWithScaleDown(NULL, IDI_INFORMATION, size, size, &icon)))
		return;

	HWND hIcon = CreateWindowEx(0, TEXT("STATIC"), NULL, WS_CHILD | SS_ICON | SS_REALSIZECONTROL | SS_NOTIFY,
	                            0, 0, size, size, s_bios_cards, (HMENU) (INT_PTR) (IDC_BIOSMGR_INFO0 + slot),
	                            g_hInst, NULL);
	SendMessage(hIcon, STM_SETICON, (WPARAM) icon, 0);

	if (s_bios_tip)
	{
		Utf8ToWide tip(S9xBiosSlotInfoText(slot).c_str());
		TOOLINFO ti = { 0 };
		ti.cbSize   = sizeof(ti);
		ti.hwnd     = hDlg;
		ti.uFlags   = TTF_IDISHWND | TTF_SUBCLASS;
		ti.uId      = (UINT_PTR) hIcon;
		ti.lpszText = (LPTSTR) (wchar_t *) tip;
		SendMessage(s_bios_tip, TTM_ADDTOOL, 0, (LPARAM) &ti);
	}
}

static RECT BiosManagerRect(HWND hDlg, HWND h)
{
	RECT rc = { 0 };
	GetWindowRect(h, &rc);
	MapWindowPoints(NULL, hDlg, (POINT *) &rc, 2);
	return rc;
}

// Queue `h` to (x, y) at w x ht. Without SWP_NOCOPYBITS a narrowed label keeps
// its old, further-right text. A missing control or a failed batch is passed over.
static HDWP BiosManagerPlace(HDWP dwp, HWND h, int x, int y, int w, int ht, UINT flags)
{
	if (!dwp || !h)
		return dwp;
	return DeferWindowPos(dwp, h, NULL, x, y, w, ht, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS | flags);
}

// A length in dialog units as pixels, across or (`down`) down.
static int BiosManagerDlu(HWND hDlg, int dlu, bool down = false)
{
	RECT r = { 0, 0, dlu, dlu };
	MapDialogRect(hDlg, &r);
	return down ? r.bottom : r.right;
}

// Over a closed mode box the wheel scrolls the cards, rather than flipping the mode.
static LRESULT CALLBACK BiosModeBoxProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR)
{
	if (msg == WM_MOUSEWHEEL && !SendMessage(hWnd, CB_GETDROPPEDSTATE, 0, 0))
		return SendMessage(s_bios_cards, msg, wParam, lParam);
	if (msg == WM_NCDESTROY)
		RemoveWindowSubclass(hWnd, BiosModeBoxProc, uIdSubclass);
	return DefSubclassProc(hWnd, msg, wParam, lParam);
}

// A chip row's mode box, at the start of its status line; the layout moves it, never resizes
// it (a drop list's height is its list's).
static void BiosManagerAddModeBox(HWND hDlg, int slot)
{
	if (!S9xBiosSlotHasChipMode(slot)) return;

	HFONT   font = (HFONT) SendMessage(hDlg, WM_GETFONT, 0, 0);
	HDC     hdc  = GetDC(hDlg);
	HGDIOBJ old  = SelectObject(hdc, font);
	int     tw   = 0;
	for (const auto &m : kBiosChipModes)
	{
		const TCHAR *name = _L(m.name);
		SIZE         sz   = { 0 };
		GetTextExtentPoint32(hdc, name, lstrlen(name), &sz);
		tw = max(tw, (int) sz.cx);
	}
	SelectObject(hdc, old);
	ReleaseDC(hDlg, hdc);

	HWND box = CreateWindowEx(0, WC_COMBOBOX, NULL, WS_CHILD | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
	                          0, 0, tw + GetSystemMetrics(SM_CXVSCROLL) + BiosManagerDlu(hDlg, 10),
	                          BiosManagerDlu(hDlg, 120, true), s_bios_cards, (HMENU) (INT_PTR) (IDC_BIOSMGR_MODE0 + slot),
	                          g_hInst, NULL);
	if (!box) return;
	SendMessage(box, WM_SETFONT, (WPARAM) font, FALSE);
	SetWindowSubclass(box, BiosModeBoxProc, 0, 0);
	const int pick = S9xChipModeInEffect(slot);
	for (const auto &m : kBiosChipModes)
	{
		const int i = (int) SendMessage(box, CB_ADDSTRING, 0, (LPARAM) _L(m.name));
		SendMessage(box, CB_SETITEMDATA, i, m.mode);
		if (m.mode == pick)
			SendMessage(box, CB_SETCURSEL, i, 0);
	}

	if (s_bios_tip)
	{
		TOOLINFO ti = { 0 };
		ti.cbSize   = sizeof(ti);
		ti.hwnd     = hDlg;
		ti.uFlags   = TTF_IDISHWND | TTF_SUBCLASS;
		ti.uId      = (UINT_PTR) box;
		ti.lpszText = (LPTSTR) _L(TEXT("Legacy (HLE): the old high-level code, some games glitch\n"
		                               "Native (LLE): the chip itself, exact, no file needed\n"
		                               "Firmware: the chip running the dump picked here, exact but slower\n"
		                               "Takes effect at the next load or hard reset"));
		SendMessage(s_bios_tip, TTM_ADDTOOL, 0, (LPARAM) &ti);
	}
}

static int BiosManagerTextWidth(HDC hdc, HWND h)
{
	TCHAR text[S9X_BIOS_PATH_MAX];
	SIZE  sz = { 0 };
	const int n = GetWindowText(h, text, _countof(text));
	return (n > 0 && GetTextExtentPoint32(hdc, text, n, &sz)) ? (int) sz.cx : 0;
}

static std::wstring BiosManagerListText(HWND list, int i)
{
	std::wstring text((size_t) SendMessage(list, LB_GETTEXTLEN, i, 0) + 1, L'\0');
	SendMessage(list, LB_GETTEXT, i, (LPARAM) &text[0]);
	text.resize(lstrlen(text.c_str()));
	return text;
}

// Where an entry's text starts, given the item height: a heading's box, or a
// slot's bullet, takes the item-height cell before it, and a heading's icon the
// next; each level is one in.
static int BiosManagerListTextLeft(int level, int u)
{
	return u * (level + 1) + ((level == 0 && s_bios_glyphs) ? u : 0);
}

// Headings in bold after a tree view's [+]/[-] box and their family's icon; slots
// indented under a hollow bullet. The pick sits on a light wash of the accent.
static void BiosManagerDrawListItem(const DRAWITEMSTRUCT *dis)
{
	if (dis->itemID == (UINT) -1)
		return;
	const HDC      hdc      = dis->hDC;
	const RECT    &rc       = dis->rcItem;
	const int      data     = (int) dis->itemData;
	const int      level    = BiosManagerListLevel(data);
	const bool     heading  = level == 0;
	const bool     parent   = BiosManagerHasChildren(data);
	const bool     selected = (dis->itemState & ODS_SELECTED) != 0;
	const int      u        = rc.bottom - rc.top;
	const COLORREF ink      = GetSysColor(COLOR_WINDOWTEXT);

	FillRect(hdc, &rc, GetSysColorBrush(COLOR_WINDOW));
	if (selected)
	{
		const COLORREF wash = BiosMix(GetSysColor(COLOR_WINDOW), GetSysColor(COLOR_HIGHLIGHT), 56);
		HBRUSH  br   = CreateSolidBrush(wash);
		HPEN    pen  = CreatePen(PS_SOLID, 1, wash);
		HGDIOBJ oldb = SelectObject(hdc, br), oldp = SelectObject(hdc, pen);
		RoundRect(hdc, rc.left + 2, rc.top + 1, rc.right - 2, rc.bottom - 1, u / 3, u / 3);
		SelectObject(hdc, oldb);
		SelectObject(hdc, oldp);
		DeleteObject(br);
		DeleteObject(pen);
	}
	HGDIOBJ oldp = SelectObject(hdc, CreatePen(PS_SOLID, 1, parent ? GetSysColor(COLOR_GRAYTEXT) : ink));
	HGDIOBJ oldb = SelectObject(hdc, GetStockObject(NULL_BRUSH));
	if (parent)
	{
		// The box sits where a bullet would, in the cell before the text.
		const int b = (u / 2) | 1, x = rc.left + u * level + (u - b) / 2, y = rc.top + (u - b) / 2, c = b / 2;
		Rectangle(hdc, x, y, x + b, y + b);
		DeleteObject(SelectObject(hdc, CreatePen(PS_SOLID, 1, ink)));
		MoveToEx(hdc, x + 2, y + c, NULL);
		LineTo(hdc, x + b - 2, y + c);
		if (!s_bios_open[data])
		{
			MoveToEx(hdc, x + c, y + 2, NULL);
			LineTo(hdc, x + c, y + b - 2);
		}
	}
	else
	{
		// Odd-sized and centred like the box, so bullets and boxes share a column.
		const int d = (u * 3 / 8) | 1, x = rc.left + u * level + (u - d) / 2, y = rc.top + (u - d) / 2;
		Ellipse(hdc, x, y, x + d, y + d);
	}
	SelectObject(hdc, oldb);
	DeleteObject(SelectObject(hdc, oldp));

	SetBkMode(hdc, TRANSPARENT);
	if (heading && s_bios_glyphs)
	{
		const wchar_t icon = kBiosFamilyIcons[BiosManagerHeadingOf(data)];
		RECT          ir   = { rc.left + u, rc.top, rc.left + 2 * u, rc.bottom };
		HGDIOBJ       oldf = SelectObject(hdc, s_bios_glyphs);
		SetTextColor(hdc, BiosMix(ink, GetSysColor(COLOR_HIGHLIGHT), 150));
		DrawTextW(hdc, &icon, 1, &ir, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
		SelectObject(hdc, oldf);
	}

	const std::wstring text = BiosManagerListText(dis->hwndItem, dis->itemID);
	HGDIOBJ oldf = SelectObject(hdc, (heading && s_bios_bold) ? s_bios_bold
	                                 : (HFONT) SendMessage(dis->hwndItem, WM_GETFONT, 0, 0));
	RECT tr = rc;
	tr.left += BiosManagerListTextLeft(level, u);
	SetTextColor(hdc, ink);
	DrawText(hdc, text.c_str(), -1, &tr, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
	SelectObject(hdc, oldf);

	if ((dis->itemState & ODS_FOCUS) && !(dis->itemState & ODS_NOFOCUSRECT))
		DrawFocusRect(hdc, &rc);
}

// List every heading, and under each open entry the entries it holds.
static void BiosManagerFillList(HWND list)
{
	SendMessage(list, WM_SETREDRAW, FALSE, 0);
	SendMessage(list, LB_RESETCONTENT, 0, 0);
	for (int g = 0; g < S9X_BIOS_NUM_FAMILIES; g++)
	{
		int i = (int) SendMessage(list, LB_ADDSTRING, 0, (LPARAM) _L(Utf8ToWide(S9xGetBiosFamily(g)->name)));
		SendMessage(list, LB_SETITEMDATA, i, kBiosHeading + g);
		int subgroup = -1;   // listed ahead of its first slot
		for (const int *s = S9xGetBiosFamily(g)->members; s_bios_open[kBiosHeading + g] && *s >= 0; s++)
		{
			const BiosChild *child = BiosManagerChild(*s);
			if (child && !child->listed)
				continue;
			if (child && child->parent >= kBiosSubgroup && child->parent != subgroup)
			{
				subgroup = child->parent;
				i = (int) SendMessage(list, LB_ADDSTRING, 0, (LPARAM) _L(Utf8ToWide(S9xBiosGroupName(subgroup - kBiosSubgroup))));
				SendMessage(list, LB_SETITEMDATA, i, subgroup);
			}
			if (child && !s_bios_open[child->parent])
				continue;
			i = (int) SendMessage(list, LB_ADDSTRING, 0, (LPARAM) _L(Utf8ToWide((child && child->name) ? child->name
			                                                                 : S9xGetBiosSlotInfo(*s)->label)));
			SendMessage(list, LB_SETITEMDATA, i, *s);
		}
	}
	SendMessage(list, WM_SETREDRAW, TRUE, 0);
	InvalidateRect(list, NULL, TRUE);
}

// Fill the sidebar with room for each entry's text, as wide as its longest entry and as tall as all
// of them. Both are measured with every family open; the closed ones close after.
static void BiosManagerInitList(HWND hDlg)
{
	HWND  list = GetDlgItem(hDlg, IDC_BIOSMGR_LIST);
	HFONT font = (HFONT) SendMessage(list, WM_GETFONT, 0, 0);
	LOGFONT lf;
	if (GetObject(font, sizeof(lf), &lf))
	{
		lf.lfWeight = FW_BOLD;
		s_bios_bold = CreateFontIndirect(&lf);
	}

	std::fill(s_bios_open, s_bios_open + _countof(s_bios_open), true);
	BiosManagerFillList(list);

	const int count = (int) SendMessage(list, LB_GETCOUNT, 0, 0);
	HDC     hdc = GetDC(list);
	HGDIOBJ old = SelectObject(hdc, s_bios_bold ? s_bios_bold : font);
	TEXTMETRIC tm;
	GetTextMetrics(hdc, &tm);
	const int u = tm.tmHeight + tm.tmHeight / 2;
	SendMessage(list, LB_SETITEMHEIGHT, 0, u);

	int widest = 0;
	for (int i = 0; i < count; i++)
	{
		const int level = BiosManagerListLevel((int) SendMessage(list, LB_GETITEMDATA, i, 0));
		const std::wstring text = BiosManagerListText(list, i);
		SIZE sz = { 0 };
		SelectObject(hdc, (level == 0 && s_bios_bold) ? s_bios_bold : font);
		GetTextExtentPoint32(hdc, text.c_str(), (int) text.size(), &sz);
		widest = max(widest, BiosManagerListTextLeft(level, u) + (int) sz.cx);
	}
	SelectObject(hdc, old);
	ReleaseDC(list, hdc);

	// Everything starts closed: just the headings.
	std::fill(s_bios_open, s_bios_open + _countof(s_bios_open), false);
	BiosManagerFillList(list);

	// Room for every entry, so the sidebar never needs to scroll while the screen has the room.
	RECT client;
	GetClientRect(list, &client);
	const RECT lr = BiosManagerRect(hDlg, list);
	SetWindowPos(list, NULL, 0, 0, (lr.right - lr.left) - client.right + widest + u / 2,
	             (lr.bottom - lr.top) - client.bottom + count * u, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// The dialog's spacing in dialog units.
enum
{
	kBiosMargin = 6,     // round the edges, above the buttons and between them
	kBiosPathW  = 200,   // a card's path box, at the dialog's size
};

// The cards' spacing in pixels, from the dialog font so it follows the DPI.
static struct
{
	int th;              // a line of text
	int pad;             // inside a card, round its edge
	int gap;             // between controls, and from the status line to the path box
	int ctl;             // a path box's and a button's height
	int card_gap;        // one card to the next
	int icon;            // the info and speed icons
	int combo;           // a mode box's height
	int browse, clear;   // the buttons' widths
} s_bm;

static const COLORREF kBiosGood = RGB(0x1E, 0x8B, 0x3A), kBiosBad = RGB(0xC0, 0x39, 0x2B);

// The status line: OK in green, a red cross and what's wrong, the slot's note in grey
// italics, or a chip mode's plain words.
static void BiosManagerDrawStatus(const DRAWITEMSTRUCT *dis)
{
	const int               slot = (int) dis->CtlID - IDC_BIOSMGR_STATUS0;
	const S9xBiosPathStatus st   = s_bios_status[slot];
	const bool              note = s_bios_note[slot];
	const bool              verdict = !note && st != S9X_BIOS_PATH_UNSET;
	const HDC               hdc  = dis->hDC;
	RECT                    rc   = dis->rcItem;
	FillRect(hdc, &rc, GetSysColorBrush(COLOR_WINDOW));

	TCHAR text[S9X_BIOS_PATH_MAX];
	GetWindowText(dis->hwndItem, text, _countof(text));
	HGDIOBJ oldf = SelectObject(hdc, (note && s_bios_italic) ? s_bios_italic
	                                 : (HFONT) SendMessage(dis->hwndItem, WM_GETFONT, 0, 0));
	TEXTMETRIC tm;
	GetTextMetrics(hdc, &tm);
	const COLORREF ink = note ? GetSysColor(COLOR_GRAYTEXT) : !verdict ? GetSysColor(COLOR_WINDOWTEXT)
	                   : (st == S9X_BIOS_PATH_OK) ? kBiosGood : kBiosBad;
	if (verdict && st != S9X_BIOS_PATH_OK)
	{
		// A rounded badge with a white cross.
		const int b = (tm.tmHeight * 3 / 4) | 1, x = rc.left, y = (rc.top + rc.bottom - b) / 2;
		HBRUSH  br   = CreateSolidBrush(ink);
		HGDIOBJ oldb = SelectObject(hdc, br);
		HGDIOBJ oldp = SelectObject(hdc, CreatePen(PS_SOLID, 1, ink));
		RoundRect(hdc, x, y, x + b, y + b, b / 2, b / 2);
		LOGBRUSH lb = { BS_SOLID, RGB(0xFF, 0xFF, 0xFF), 0 };
		DeleteObject(SelectObject(hdc, ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_ROUND | PS_JOIN_ROUND,
		                                            max(1, b / 7), &lb, 0, NULL)));
		MoveToEx(hdc, x + b * 32 / 100, y + b * 32 / 100, NULL);
		LineTo(hdc, x + b * 68 / 100, y + b * 68 / 100);
		MoveToEx(hdc, x + b * 68 / 100, y + b * 32 / 100, NULL);
		LineTo(hdc, x + b * 32 / 100, y + b * 68 / 100);
		SelectObject(hdc, oldb);
		DeleteObject(SelectObject(hdc, oldp));
		DeleteObject(br);
		rc.left += b + tm.tmAveCharWidth;
	}
	SetTextColor(hdc, ink);
	SetBkMode(hdc, TRANSPARENT);
	DrawText(hdc, text, -1, &rc, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
	SelectObject(hdc, oldf);
}

// Save Changes: filled with the accent, as the button that keeps what was picked.
static void BiosManagerDrawSave(const DRAWITEMSTRUCT *dis)
{
	const HDC   hdc  = dis->hDC;
	const RECT &rc   = dis->rcItem;
	COLORREF    fill = GetSysColor(COLOR_HIGHLIGHT);
	if (dis->itemState & ODS_DISABLED)
		fill = GetSysColor(COLOR_GRAYTEXT);
	else if (dis->itemState & ODS_SELECTED)
		fill = BiosMix(fill, RGB(0, 0, 0), 48);
	FillRect(hdc, &rc, GetSysColorBrush(COLOR_BTNFACE));
	HBRUSH  br   = CreateSolidBrush(fill);
	HPEN    pen  = CreatePen(PS_SOLID, 1, fill);
	HGDIOBJ oldb = SelectObject(hdc, br), oldp = SelectObject(hdc, pen);
	const int r = (rc.bottom - rc.top) / 3;
	RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, r, r);
	SelectObject(hdc, oldb);
	SelectObject(hdc, oldp);
	DeleteObject(br);
	DeleteObject(pen);

	TCHAR text[64];
	GetWindowText(dis->hwndItem, text, _countof(text));
	HGDIOBJ oldf = SelectObject(hdc, (HFONT) SendMessage(dis->hwndItem, WM_GETFONT, 0, 0));
	RECT    tr   = rc;
	SetTextColor(hdc, GetSysColor(COLOR_HIGHLIGHTTEXT));
	SetBkMode(hdc, TRANSPARENT);
	DrawText(hdc, text, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
	SelectObject(hdc, oldf);
	if ((dis->itemState & ODS_FOCUS) && !(dis->itemState & ODS_NOFOCUSRECT))
	{
		RECT fr = rc;
		InflateRect(&fr, -3, -3);
		DrawFocusRect(hdc, &fr);
	}
}

// A card: the status line (as tall as the mode box on a chip's), the path box under it, padding round them.
static int BiosManagerCardHeight(int slot)
{
	const int line = BiosRowItem(IDC_BIOSMGR_MODE0, slot) ? max(s_bm.th, s_bm.combo) : s_bm.th;
	return 2 * s_bm.pad + line + s_bm.gap + s_bm.ctl;
}

// The panel: white rounded cards on the dialog's grey, one round each shown row.
static void BiosCardsPaint(HWND hWnd, HDC hdc)
{
	RECT cr;
	GetClientRect(hWnd, &cr);
	FillRect(hdc, &cr, GetSysColorBrush(COLOR_BTNFACE));
	HBRUSH  br   = CreateSolidBrush(GetSysColor(COLOR_WINDOW));
	HPEN    pen  = CreatePen(PS_SOLID, 1, BiosMix(GetSysColor(COLOR_BTNFACE), GetSysColor(COLOR_WINDOWTEXT), 40));
	HGDIOBJ oldb = SelectObject(hdc, br), oldp = SelectObject(hdc, pen);
	for (const RECT &card : s_bios_card)
		if (card.bottom > card.top && card.bottom > s_bios_scroll && card.top < s_bios_scroll + cr.bottom)
			RoundRect(hdc, card.left, card.top - s_bios_scroll, card.right, card.bottom - s_bios_scroll,
			          s_bm.pad, s_bm.pad);
	SelectObject(hdc, oldb);
	SelectObject(hdc, oldp);
	DeleteObject(br);
	DeleteObject(pen);
}

static void BiosCardsScrollTo(HWND hWnd, int pos)
{
	RECT cr;
	GetClientRect(hWnd, &cr);
	pos = max(0, min(pos, s_bios_content - (int) cr.bottom));
	if (pos == s_bios_scroll)
		return;
	const int dy = s_bios_scroll - pos;
	s_bios_scroll = pos;
	SetScrollPos(hWnd, SB_VERT, pos, TRUE);
	ScrollWindowEx(hWnd, 0, dy, NULL, NULL, NULL, NULL, SW_SCROLLCHILDREN | SW_INVALIDATE | SW_ERASE);
	UpdateWindow(hWnd);
}

// A control on a card taking the focus brings the whole card into view.
static void BiosCardsReveal(int slot)
{
	RECT cr;
	GetClientRect(s_bios_cards, &cr);
	const RECT &card = s_bios_card[slot];
	if (card.top < s_bios_scroll)
		BiosCardsScrollTo(s_bios_cards, card.top);
	else if (card.bottom > s_bios_scroll + cr.bottom)
		BiosCardsScrollTo(s_bios_cards, card.bottom - cr.bottom);
}

// The rows' notifications go up to the dialog; the panel itself only paints and scrolls.
static LRESULT CALLBACK BiosCardsProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
	case WM_COMMAND:
	case WM_NOTIFY:
	case WM_DRAWITEM:
	case WM_CTLCOLORSTATIC:
	case WM_CTLCOLORBTN:
	case WM_CTLCOLOREDIT:
	case WM_CTLCOLORLISTBOX:
		return SendMessage(GetParent(hWnd), msg, wParam, lParam);

	case WM_ERASEBKGND:
		return 1;

	case WM_PAINT:
	{
		PAINTSTRUCT ps;
		HDC         hdc = BeginPaint(hWnd, &ps);
		BiosCardsPaint(hWnd, hdc);
		EndPaint(hWnd, &ps);
		return 0;
	}

	// Themed buttons ask for what's behind their corners.
	case WM_PRINTCLIENT:
		BiosCardsPaint(hWnd, (HDC) wParam);
		return 0;

	case WM_VSCROLL:
	{
		SCROLLINFO si = { sizeof(si), SIF_ALL };
		GetScrollInfo(hWnd, SB_VERT, &si);
		int pos = s_bios_scroll;
		switch (LOWORD(wParam))
		{
		case SB_LINEUP:        pos -= 2 * s_bm.th;     break;
		case SB_LINEDOWN:      pos += 2 * s_bm.th;     break;
		case SB_PAGEUP:        pos -= (int) si.nPage;  break;
		case SB_PAGEDOWN:      pos += (int) si.nPage;  break;
		case SB_THUMBTRACK:
		case SB_THUMBPOSITION: pos  = si.nTrackPos;    break;
		case SB_TOP:           pos  = 0;               break;
		case SB_BOTTOM:        pos  = s_bios_content;  break;
		}
		BiosCardsScrollTo(hWnd, pos);
		return 0;
	}

	case WM_MOUSEWHEEL:
		// Three of a line's scroll a notch, as a list scrolls.
		BiosCardsScrollTo(hWnd, s_bios_scroll - GET_WHEEL_DELTA_WPARAM(wParam) * 3 * 2 * s_bm.th / WHEEL_DELTA);
		return 0;
	}
	return DefWindowProc(hWnd, msg, wParam, lParam);
}

static void BiosManagerCreateCards(HWND hDlg)
{
	static ATOM cls;
	if (!cls)
	{
		WNDCLASS wc      = { 0 };
		wc.lpfnWndProc   = BiosCardsProc;
		wc.hInstance     = g_hInst;
		wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
		wc.lpszClassName = TEXT("S9xBiosCards");
		cls = RegisterClass(&wc);
	}
	s_bios_cards = CreateWindowEx(WS_EX_CONTROLPARENT, TEXT("S9xBiosCards"), NULL,
	                              WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPCHILDREN, 0, 0, 0, 0,
	                              hDlg, (HMENU) (INT_PTR) IDC_BIOSMGR_CARDS, g_hInst, NULL);
	memset(s_bios_card, 0, sizeof(s_bios_card));
	s_bios_scroll = 0;
	s_bios_pick   = -1;
}

// A slot's card: its label and icons, a chip's mode box, the status line over the path box,
// Browse and Clear; all on the panel.
static void BiosManagerAddRow(HWND hDlg, int slot)
{
	HFONT font = (HFONT) SendMessage(hDlg, WM_GETFONT, 0, 0);
	auto  make = [&](DWORD ex, const TCHAR *cls, const TCHAR *text, DWORD style, int base)
	{
		HWND h = CreateWindowEx(ex, cls, text, WS_CHILD | style, 0, 0, 0, 0, s_bios_cards,
		                        (HMENU) (INT_PTR) (base + slot), g_hInst, NULL);
		if (h)
			SendMessage(h, WM_SETFONT, (WPARAM) font, FALSE);
		return h;
	};
	make(0, WC_STATIC, Utf8ToWide(S9xGetBiosSlotInfo(slot)->label), SS_LEFT | SS_NOPREFIX | SS_CENTERIMAGE,
	     IDC_BIOSMGR_LABEL0);
	BiosManagerAddInfoIcon(hDlg, slot);
	BiosManagerAddBenchIcon(hDlg, slot);
	BiosManagerAddModeBox(hDlg, slot);
	HWND status = make(0, WC_STATIC, TEXT(""), SS_OWNERDRAW | SS_NOTIFY, IDC_BIOSMGR_STATUS0);
	if (status && s_bios_tip)
	{
		TOOLINFO ti = { 0 };
		ti.cbSize   = sizeof(ti);
		ti.hwnd     = hDlg;
		ti.uFlags   = TTF_IDISHWND | TTF_SUBCLASS;
		ti.uId      = (UINT_PTR) status;
		ti.lpszText = (LPTSTR) TEXT("");
		SendMessage(s_bios_tip, TTM_ADDTOOL, 0, (LPARAM) &ti);
	}
	HWND edit   = make(WS_EX_CLIENTEDGE, WC_EDIT, TEXT(""), WS_TABSTOP | ES_AUTOHSCROLL, IDC_BIOSMGR_EDIT0);
	HWND browse = make(0, WC_BUTTON, _L(TEXT("Browse")), WS_TABSTOP | BS_PUSHBUTTON | BS_NOTIFY, IDC_BIOSMGR_BROWSE0);
	HWND clear  = make(0, WC_BUTTON, _L(TEXT("Clear")), WS_TABSTOP | BS_PUSHBUTTON | BS_NOTIFY, IDC_BIOSMGR_CLEAR0);
	if (s_bios_icons[0])
		SendMessage(browse, BM_SETIMAGE, IMAGE_ICON, (LPARAM) s_bios_icons[0]);
	if (s_bios_icons[1])
		SendMessage(clear, BM_SETIMAGE, IMAGE_ICON, (LPARAM) s_bios_icons[1]);
	SetWindowText(edit, Utf8ToWide(S9xGetBiosPath(slot)));
	BiosManagerRefreshStatus(hDlg, slot);
}

// Tab order is the panel's z-order: slot by slot, each card left to right and down.
static void BiosManagerOrderTabs(void)
{
	static const int kOrder[] = { IDC_BIOSMGR_LABEL0, IDC_BIOSMGR_INFO0, IDC_BIOSMGR_BENCH0, IDC_BIOSMGR_MODE0,
	                              IDC_BIOSMGR_STATUS0, IDC_BIOSMGR_EDIT0, IDC_BIOSMGR_BROWSE0, IDC_BIOSMGR_CLEAR0 };
	HWND prev = HWND_TOP;
	for (int slot = 0; slot < S9X_NUM_BIOS_SLOTS; slot++)
		for (int base : kOrder)
			if (HWND c = BiosRowItem(base, slot))
			{
				SetWindowPos(c, prev, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
				prev = c;
			}
}

static void BiosManagerMeasure(HWND hDlg)
{
	HDC     hdc = GetDC(hDlg);
	HGDIOBJ old = SelectObject(hdc, (HFONT) SendMessage(hDlg, WM_GETFONT, 0, 0));
	TEXTMETRIC tm;
	GetTextMetrics(hdc, &tm);
	s_bm.th       = tm.tmHeight;
	s_bm.pad      = tm.tmHeight * 2 / 3;
	s_bm.gap      = max(3, (int) tm.tmHeight / 4);
	s_bm.ctl      = tm.tmHeight + tm.tmHeight / 2;
	s_bm.card_gap = tm.tmHeight / 2;
	s_bm.icon     = GetSystemMetrics(SM_CXSMICON);
	// A button: its icon and a gap, its text, and room either side.
	auto button_w = [&](int base, HICON icon)
	{
		TCHAR     text[64];
		SIZE      sz = { 0 };
		const int n  = GetWindowText(BiosRowItem(base, 0), text, _countof(text));
		GetTextExtentPoint32(hdc, text, n, &sz);
		return (int) sz.cx + (icon ? s_bm.icon + s_bm.gap : 0) + (int) tm.tmHeight * 3 / 2;
	};
	s_bm.browse = button_w(IDC_BIOSMGR_BROWSE0, s_bios_icons[0]);
	s_bm.clear  = button_w(IDC_BIOSMGR_CLEAR0, s_bios_icons[1]);
	SelectObject(hdc, old);
	ReleaseDC(hDlg, hdc);

	s_bm.combo = s_bm.ctl;
	for (int slot = 0; slot < S9X_NUM_BIOS_SLOTS; slot++)
		if (HWND box = BiosRowItem(IDC_BIOSMGR_MODE0, slot))
		{
			const RECT r = BiosManagerRect(s_bios_cards, box);
			s_bm.combo = r.bottom - r.top;
			break;
		}
}

// Lay the cards out for the sidebar's pick, a heading's whole family or one entry: stacked down
// the panel, the labels as wide as the pick's widest and the path boxes taking up the slack. A new
// pick starts at the top.
static void BiosManagerLayout(HWND hDlg)
{
	HWND      list = GetDlgItem(hDlg, IDC_BIOSMGR_LIST);
	const int sel  = (int) SendMessage(list, LB_GETCURSEL, 0, 0);
	const int pick = (sel == LB_ERR) ? -1 : (int) SendMessage(list, LB_GETITEMDATA, sel, 0);

	bool shown[S9X_NUM_BIOS_SLOTS] = { false };
	int  order[S9X_NUM_BIOS_SLOTS], rows = 0;
	for (int g = 0; g < S9X_BIOS_NUM_FAMILIES; g++)
		for (const int *s = S9xGetBiosFamily(g)->members; *s >= 0; s++)
		{
			const BiosChild *child = BiosManagerChild(*s);
			if (pick == *s || pick == kBiosHeading + g || (child && pick == child->parent))
			{
				shown[*s]     = true;
				order[rows++] = *s;
			}
		}

	// The label column, and the icon columns after it, as this pick needs them.
	HDC     hdc    = GetDC(hDlg);
	HGDIOBJ old    = SelectObject(hdc, (HFONT) SendMessage(hDlg, WM_GETFONT, 0, 0));
	int     labelw = 0;
	bool    info   = false, bench = false;
	for (int i = 0; i < rows; i++)
	{
		labelw = max(labelw, BiosManagerTextWidth(hdc, BiosRowItem(IDC_BIOSMGR_LABEL0, order[i])) + 2);
		info   = info || BiosRowItem(IDC_BIOSMGR_INFO0, order[i]);
		bench  = bench || BiosRowItem(IDC_BIOSMGR_BENCH0, order[i]);
	}
	SelectObject(hdc, old);
	ReleaseDC(hDlg, hdc);

	// The cards' heights first: they decide the scroll bar, and it the cards' width.
	memset(s_bios_card, 0, sizeof(s_bios_card));
	int y = 0;
	for (int i = 0; i < rows; i++)
	{
		s_bios_card[order[i]].top    = y;
		s_bios_card[order[i]].bottom = y + BiosManagerCardHeight(order[i]);
		y = s_bios_card[order[i]].bottom + s_bm.card_gap;
	}
	s_bios_content = rows ? y - s_bm.card_gap : 0;
	RECT cr;
	GetClientRect(s_bios_cards, &cr);
	if (pick != s_bios_pick)
		s_bios_scroll = 0;
	s_bios_pick   = pick;
	s_bios_scroll = max(0, min(s_bios_scroll, s_bios_content - (int) cr.bottom));
	SCROLLINFO si = { sizeof(si), SIF_RANGE | SIF_PAGE | SIF_POS, 0, max(0, s_bios_content - 1), (UINT) cr.bottom, s_bios_scroll };
	SetScrollInfo(s_bios_cards, SB_VERT, &si, TRUE);
	GetClientRect(s_bios_cards, &cr);
	const int card_w = cr.right - ((s_bios_content > cr.bottom) ? s_bm.gap : 1);

	HDWP dwp = BeginDeferWindowPos(S9X_NUM_BIOS_SLOTS * (int) _countof(kBiosRowCtrls));
	for (int slot = 0; slot < S9X_NUM_BIOS_SLOTS; slot++)
	{
		if (!shown[slot])
		{
			for (int base : kBiosRowCtrls)
				dwp = BiosManagerPlace(dwp, BiosRowItem(base, slot), 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_HIDEWINDOW);
			continue;
		}
		RECT &card = s_bios_card[slot];
		card.right = card_w;
		const int top = card.top - s_bios_scroll, h = card.bottom - card.top;
		auto      put = [&](int base, int x, int py, int w, int ht)
		{
			dwp = BiosManagerPlace(dwp, BiosRowItem(base, slot), x, py, w, ht, SWP_SHOWWINDOW);
		};

		// Label and icons down the left, centred on the card.
		put(IDC_BIOSMGR_LABEL0, s_bm.pad, top + (h - s_bm.th) / 2, labelw, s_bm.th);
		int x = s_bm.pad + labelw + 2 * s_bm.gap;
		put(IDC_BIOSMGR_INFO0, x, top + (h - s_bm.icon) / 2, s_bm.icon, s_bm.icon);
		if (info)
			x += s_bm.icon + s_bm.gap;
		put(IDC_BIOSMGR_BENCH0, x, top + (h - s_bm.icon) / 2, s_bm.icon, s_bm.icon);
		if (bench)
			x += s_bm.icon + s_bm.gap;

		// The status line, after a chip's mode box, over the path box, Browse and Clear.
		const int cx    = x + 2 * s_bm.gap;
		const int right = card_w - s_bm.pad;
		HWND      box   = BiosRowItem(IDC_BIOSMGR_MODE0, slot);
		const int line  = box ? max(s_bm.th, s_bm.combo) : s_bm.th;
		const int y1    = top + s_bm.pad, y2 = y1 + line + s_bm.gap;
		int       sx    = cx;
		if (box)
		{
			const RECT br = BiosManagerRect(s_bios_cards, box);
			dwp = BiosManagerPlace(dwp, box, cx, y1 + (line - (br.bottom - br.top)) / 2, 0, 0, SWP_NOSIZE | SWP_SHOWWINDOW);
			sx += (br.right - br.left) + 2 * s_bm.gap;
		}
		put(IDC_BIOSMGR_STATUS0, sx, y1 + (line - s_bm.th) / 2, max(0, right - sx), s_bm.th);
		const int clear_x  = right - s_bm.clear;
		const int browse_x = clear_x - s_bm.gap - s_bm.browse;
		put(IDC_BIOSMGR_EDIT0, cx, y2, max(0, browse_x - s_bm.gap - cx), s_bm.ctl);
		put(IDC_BIOSMGR_BROWSE0, browse_x, y2, s_bm.browse, s_bm.ctl);
		put(IDC_BIOSMGR_CLEAR0, clear_x, y2, s_bm.clear, s_bm.ctl);
	}
	if (dwp)
		EndDeferWindowPos(dwp);
	InvalidateRect(s_bios_cards, NULL, TRUE);
}

// Size the dialog once: the sidebar down the left and the cards beside it, wide enough for
// kBiosPathW of path and tall enough for the biggest family without scrolling, as far as
// the screen allows; Cancel and Save Changes under the cards.
static void BiosManagerSizeWindow(HWND hDlg)
{
	HWND       list   = GetDlgItem(hDlg, IDC_BIOSMGR_LIST);
	HWND       intro  = GetDlgItem(hDlg, IDC_BIOSMGR_INTRO);
	HWND       ok     = GetDlgItem(hDlg, IDOK);
	HWND       cancel = GetDlgItem(hDlg, IDCANCEL);
	const RECT lr     = BiosManagerRect(hDlg, list);
	const int  m      = BiosManagerDlu(hDlg, kBiosMargin);
	const int  vm     = BiosManagerDlu(hDlg, kBiosMargin, true);

	HDC     hdc       = GetDC(hDlg);
	HGDIOBJ old       = SelectObject(hdc, (HFONT) SendMessage(hDlg, WM_GETFONT, 0, 0));
	int     label_max = 0;
	for (int slot = 0; slot < S9X_NUM_BIOS_SLOTS; slot++)
		label_max = max(label_max, BiosManagerTextWidth(hdc, BiosRowItem(IDC_BIOSMGR_LABEL0, slot)) + 2);
	const int introw  = BiosManagerTextWidth(hdc, intro);
	const int save_w  = max(BiosManagerTextWidth(hdc, ok) + 2 * s_bm.th, 5 * s_bm.th);
	const int cancelw = max(BiosManagerTextWidth(hdc, cancel) + 2 * s_bm.th, 5 * s_bm.th);
	SelectObject(hdc, old);
	ReleaseDC(hDlg, hdc);

	const int card_w = 2 * s_bm.pad + label_max + 2 * (s_bm.icon + s_bm.gap) + 4 * s_bm.gap +
	                   BiosManagerDlu(hDlg, kBiosPathW) + 2 * s_bm.gap + s_bm.browse + s_bm.clear +
	                   GetSystemMetrics(SM_CXVSCROLL);
	int family = 0;
	for (int g = 0; g < S9X_BIOS_NUM_FAMILIES; g++)
	{
		int fh = -s_bm.card_gap;
		for (const int *s = S9xGetBiosFamily(g)->members; *s >= 0; s++)
			fh += BiosManagerCardHeight(*s) + s_bm.card_gap;
		family = max(family, fh);
	}
	const int btn_h = s_bm.ctl + 2;
	const int top   = vm + s_bm.th + vm;
	int       w     = max(m + (int) (lr.right - lr.left) + m + card_w + m, m + introw + m);
	int       h     = top + max((int) (lr.bottom - lr.top), family) + vm + btn_h + vm;

	// The window round that client, centred where DS_CENTER put it and kept on its monitor.
	RECT win, cr;
	GetWindowRect(hDlg, &win);
	GetClientRect(hDlg, &cr);
	const int fw = (win.right - win.left) - cr.right, fh = (win.bottom - win.top) - cr.bottom;
	int       wx = 0, wy = 0;
	MONITORINFO mi = { sizeof(mi) };
	const bool  on = GetMonitorInfo(MonitorFromWindow(hDlg, MONITOR_DEFAULTTONEAREST), &mi) != FALSE;
	if (on)
	{
		w = min(w, (int) (mi.rcWork.right - mi.rcWork.left) - fw);
		h = min(h, (int) (mi.rcWork.bottom - mi.rcWork.top) - fh);
	}
	wx = (win.left + win.right - (w + fw)) / 2;
	wy = (win.top + win.bottom - (h + fh)) / 2;
	if (on)
	{
		wx = max((int) mi.rcWork.left, min(wx, (int) mi.rcWork.right - (w + fw)));
		wy = max((int) mi.rcWork.top, min(wy, (int) mi.rcWork.bottom - (h + fh)));
	}
	SetWindowPos(hDlg, NULL, wx, wy, w + fw, h + fh, SWP_NOZORDER | SWP_NOACTIVATE);

	const int btn_y = h - vm - btn_h;
	const int px    = m + (lr.right - lr.left) + m;
	SetWindowPos(intro, NULL, m, vm, w - 2 * m, s_bm.th, SWP_NOZORDER | SWP_NOACTIVATE);
	SetWindowPos(list, NULL, m, top, lr.right - lr.left, btn_y - vm - top, SWP_NOZORDER | SWP_NOACTIVATE);
	// After the sidebar in the tab order, ahead of Cancel and Save.
	SetWindowPos(s_bios_cards, list, px, top, w - m - px, btn_y - vm - top, SWP_NOACTIVATE);
	SetWindowPos(ok, NULL, w - m - save_w, btn_y, save_w, btn_h, SWP_NOZORDER | SWP_NOACTIVATE);
	SetWindowPos(cancel, NULL, w - m - save_w - m - cancelw, btn_y, cancelw, btn_h, SWP_NOZORDER | SWP_NOACTIVATE);
}

static int BiosManagerFindEntry(HWND list, int data)
{
	const int count = (int) SendMessage(list, LB_GETCOUNT, 0, 0);
	for (int i = 0; i < count; i++)
		if ((int) SendMessage(list, LB_GETITEMDATA, i, 0) == data)
			return i;
	return -1;
}

// Open or close the entry with item data `data`. A pick inside one that
// closes moves up to it, as a tree view's selection does.
static void BiosManagerSetOpen(HWND hDlg, int data, bool open)
{
	if (s_bios_open[data] == open)
		return;
	HWND      list = GetDlgItem(hDlg, IDC_BIOSMGR_LIST);
	const int sel  = (int) SendMessage(list, LB_GETCURSEL, 0, 0);
	const int pick = (sel == LB_ERR) ? -1 : (int) SendMessage(list, LB_GETITEMDATA, sel, 0);
	s_bios_open[data] = open;
	BiosManagerFillList(list);

	int at = BiosManagerFindEntry(list, pick);
	if (at < 0)
		at = BiosManagerFindEntry(list, data);
	SendMessage(list, LB_SETCURSEL, at, 0);
	if ((int) SendMessage(list, LB_GETITEMDATA, at, 0) != pick)
		BiosManagerLayout(hDlg);
}

// A click on an entry's box opens or closes it without picking it.
static LRESULT CALLBACK BiosManagerListProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                            UINT_PTR uIdSubclass, DWORD_PTR)
{
	switch (msg)
	{
	case WM_LBUTTONDOWN:
	case WM_LBUTTONDBLCLK:
	{
		const LRESULT hit  = SendMessage(hWnd, LB_ITEMFROMPOINT, 0, lParam);
		const int     u    = (int) SendMessage(hWnd, LB_GETITEMHEIGHT, 0, 0);
		const int     data = (int) SendMessage(hWnd, LB_GETITEMDATA, LOWORD(hit), 0);
		const int     box  = u * BiosManagerListLevel(data);   // its cell's left edge
		const int     x    = GET_X_LPARAM(lParam);
		if (!HIWORD(hit) && BiosManagerHasChildren(data) && x >= box && x < box + u)
		{
			SetFocus(hWnd);
			BiosManagerSetOpen(GetParent(hWnd), data, !s_bios_open[data]);
			return 0;
		}
		break;
	}
	case WM_NCDESTROY:
		RemoveWindowSubclass(hWnd, BiosManagerListProc, uIdSubclass);
		break;
	}
	return DefSubclassProc(hWnd, msg, wParam, lParam);
}

// Tree-view keys for the sidebar (WM_VKEYTOITEM): Right or + opens an entry,
// Left or - closes it. Right on an open entry steps into it; Left on a closed
// or childless one steps up to its parent.
static INT_PTR BiosManagerListKey(HWND hDlg, int vk, int caret)
{
	HWND      list = GetDlgItem(hDlg, IDC_BIOSMGR_LIST);
	const int data = (caret < 0) ? LB_ERR : (int) SendMessage(list, LB_GETITEMDATA, caret, 0);
	if (data == LB_ERR)
		return -1;
	const bool parent = BiosManagerHasChildren(data);
	const bool open   = parent && s_bios_open[data];
	switch (vk)
	{
	case VK_ADD:
	case VK_SUBTRACT:
		if (parent)
			BiosManagerSetOpen(hDlg, data, vk == VK_ADD);
		return -2;
	case VK_RIGHT:
		if (open)
			return -1;   // the list's own step down lands on the first entry inside
		if (parent)
			BiosManagerSetOpen(hDlg, data, true);
		return -2;
	case VK_LEFT:
		if (open)
		{
			BiosManagerSetOpen(hDlg, data, false);
			return -2;
		}
		break;
	default:
		return -1;
	}
	const int level = BiosManagerListLevel(data);
	if (level == 0)
		return -2;
	int i = caret - 1;
	while (i > 0 && BiosManagerListLevel((int) SendMessage(list, LB_GETITEMDATA, i, 0)) >= level)
		i--;
	SendMessage(list, LB_SETCURSEL, i, 0);
	BiosManagerLayout(hDlg);
	return -2;
}

// Segoe MDL2 Assets ships with Windows 10 and later; older systems get words.
static int CALLBACK BiosInfoFontFound(const LOGFONT *, const TEXTMETRIC *, DWORD, LPARAM found)
{
	*(bool *) found = true;
	return 0;
}

static HFONT BiosInfoGlyphFont(HWND hWnd)
{
	LOGFONT lf = { 0 };
	lf.lfCharSet = DEFAULT_CHARSET;
	lstrcpy(lf.lfFaceName, TEXT("Segoe MDL2 Assets"));
	bool found = false;
	HDC dc = GetDC(hWnd);
	EnumFontFamiliesEx(dc, &lf, BiosInfoFontFound, (LPARAM) &found, 0);
	lf.lfHeight = -MulDiv(10, GetDeviceCaps(dc, LOGPIXELSY), 72);
	ReleaseDC(hWnd, dc);
	return found ? CreateFontIndirect(&lf) : NULL;
}

// The copy button shows a copy glyph, or a tick for a moment after a copy.
static void BiosInfoSetCopyFace(HWND hDlg, bool copied)
{
	HWND btn = GetDlgItem(hDlg, IDC_BIOSINFO_COPY);
	if (GetProp(hDlg, TEXT("S9xGlyphFont")))
		SetWindowText(btn, copied ? L"\xE73E" : L"\xE8C8");
	else
		SetWindowText(btn, copied ? _L(TEXT("Copied")) : _L(TEXT("Copy")));
}

static bool BiosInfoToClipboard(HWND hDlg, const std::wstring &text)
{
	if (text.empty() || !OpenClipboard(hDlg))
		return false;
	EmptyClipboard();
	const size_t len = (text.size() + 1) * sizeof(wchar_t);
	HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, len);
	if (hMem)
	{
		memcpy(GlobalLock(hMem), text.c_str(), len);
		GlobalUnlock(hMem);
		SetClipboardData(CF_UNICODETEXT, hMem);
	}
	CloseClipboard();
	return hMem != NULL;
}

// A table row's ROM name; "(built-in)" rows have none to give.
static bool BiosInfoRowName(HWND hList, int item, wchar_t (&name)[MAX_PATH])
{
	name[0] = L'\0';
	ListView_GetItemText(hList, item, 0, name, MAX_PATH);
	return name[0] && name[0] != L'(';
}

static void BiosInfoCopyRow(HWND hDlg, HWND hList, int item)
{
	wchar_t name[MAX_PATH];
	if (BiosInfoRowName(hList, item, name))
		BiosInfoToClipboard(hDlg, name);
}

// The info icon's popup: the slot's heading over a table of the files it
// takes, sized to fit, plus a button that copies the file names.
static INT_PTR CALLBACK DlgBiosInfoProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
	case WM_INITDIALOG:
	{
		LocalizeDialog(hDlg);
		const int slot = (int) lParam;
		SetWindowText(hDlg, Utf8ToWide(S9xGetBiosSlotInfo(slot)->label));

		// Line one is the heading; every later line is "name — detail — CRC32",
		// the last two optional.
		Utf8ToWide   text_w(S9xBiosSlotInfoText(slot).c_str());
		std::wstring all((wchar_t *) text_w);
		size_t       nl = all.find(L'\n');
		std::wstring heading = all.substr(0, nl);
		std::vector<std::vector<std::wstring>> rows;
		bool         versions = true, sizes = true;   // what the detail column holds
		bool         any_note = false, any_crc = false;
		while (nl != std::wstring::npos && nl + 1 < all.size())
		{
			size_t end = all.find(L'\n', nl + 1);
			if (end == std::wstring::npos) end = all.size();
			std::wstring line = all.substr(nl + 1, end - nl - 1);
			std::vector<std::wstring> f;
			for (size_t p = 0; f.size() < 2; )
			{
				const size_t dash = line.find(L" \x2014 ", p);
				if (dash == std::wstring::npos) { f.push_back(line.substr(p)); p = std::wstring::npos; break; }
				f.push_back(line.substr(p, dash - p));
				p = dash + 3;
				if (f.size() == 2) f.push_back(line.substr(p));
			}
			f.resize(3);
			if (!f[1].empty())
			{
				any_note = true;
				versions = versions && f[1][0] == L'v';
				sizes    = sizes && iswdigit(f[1][0]);
			}
			any_crc = any_crc || !f[2].empty();
			rows.push_back(f);
			nl = (end < all.size()) ? end : std::wstring::npos;
		}

		// "(built-in)" names no file, so the copies leave it out.
		std::wstring copy;
		for (const auto &r : rows)
			if (r[0][0] != L'(')
				copy += r[0] + L"\r\n";
		SetProp(hDlg, TEXT("S9xCopyText"), (HANDLE) new std::wstring(copy));

		HWND hText = GetDlgItem(hDlg, IDC_BIOSINFO_TEXT);
		HWND hList = GetDlgItem(hDlg, IDC_BIOSINFO_LIST);
		SetWindowText(hText, heading.c_str());

		HICON icon = NULL;
		const int isz = GetSystemMetrics(SM_CXICON);
		if (SUCCEEDED(LoadIconWithScaleDown(NULL, IDI_INFORMATION, isz, isz, &icon)))
			SendDlgItemMessage(hDlg, IDC_BIOSINFO_ICON, STM_SETICON, (WPARAM) icon, 0);

		HFONT glyph = BiosInfoGlyphFont(hDlg);
		if (glyph)
		{
			SetProp(hDlg, TEXT("S9xGlyphFont"), (HANDLE) glyph);
			SendDlgItemMessage(hDlg, IDC_BIOSINFO_COPY, WM_SETFONT, (WPARAM) glyph, FALSE);
		}
		BiosInfoSetCopyFace(hDlg, false);

		HWND tip = CreateWindowEx(0, TOOLTIPS_CLASS, NULL, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
		                          CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
		                          hDlg, NULL, g_hInst, NULL);
		if (tip)
		{
			TOOLINFO ti = { 0 };
			ti.cbSize   = sizeof(ti);
			ti.hwnd     = hDlg;
			ti.uFlags   = TTF_IDISHWND | TTF_SUBCLASS;
			ti.uId      = (UINT_PTR) GetDlgItem(hDlg, IDC_BIOSINFO_COPY);
			ti.lpszText = (LPTSTR) _L(TEXT("Copy the ROM names to the clipboard"));
			SendMessage(tip, TTM_ADDTOOL, 0, (LPARAM) &ti);
		}

		RECT tr, lr, cr, okr, cpr;
		GetWindowRect(hText, &tr);
		MapWindowPoints(NULL, hDlg, (POINT *) &tr, 2);
		GetWindowRect(hList, &lr);
		MapWindowPoints(NULL, hDlg, (POINT *) &lr, 2);
		GetClientRect(hDlg, &cr);
		GetWindowRect(GetDlgItem(hDlg, IDOK), &okr);
		MapWindowPoints(NULL, hDlg, (POINT *) &okr, 2);
		GetWindowRect(GetDlgItem(hDlg, IDC_BIOSINFO_COPY), &cpr);
		MapWindowPoints(NULL, hDlg, (POINT *) &cpr, 2);
		const int margin = cr.right - tr.right;
		const int gap    = okr.top - lr.bottom;

		// The heading wraps when there is no table under it.
		HDC   dc  = GetDC(hText);
		HFONT old = (HFONT) SelectObject(dc, (HFONT) SendMessage(hText, WM_GETFONT, 0, 0));
		RECT  need = { 0, 0, rows.empty() ? (LONG) (tr.right - tr.left) : 0, 0 };
		DrawText(dc, heading.c_str(), -1, &need,
		         DT_CALCRECT | DT_NOPREFIX | (rows.empty() ? DT_WORDBREAK : DT_SINGLELINE));
		SelectObject(dc, old);
		ReleaseDC(hText, dc);

		int width  = max((int) (tr.right - tr.left), (int) need.right);
		int bottom = tr.top + max((int) (tr.bottom - tr.top), (int) need.bottom);
		if (rows.empty())
		{
			EnableWindow(GetDlgItem(hDlg, IDC_BIOSINFO_COPY), FALSE);
			ShowWindow(GetDlgItem(hDlg, IDC_BIOSINFO_COPY), SW_HIDE);
			ShowWindow(hList, SW_HIDE);
		}
		else
		{
			ListView_SetExtendedListViewStyle(hList, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);
			// Columns: ROM, then whichever of the detail and CRC32 any row has.
			int      field_of[3] = { 0 }, ncols = 0;
			LVCOLUMN col = { 0 };
			col.mask    = LVCF_TEXT | LVCF_WIDTH;
			col.cx      = 100;
			col.pszText = (LPTSTR) _L(TEXT("ROM"));
			ListView_InsertColumn(hList, ncols, &col);
			field_of[ncols++] = 0;
			if (any_note)
			{
				col.pszText = (LPTSTR) (versions ? _L(TEXT("Version")) : sizes ? _L(TEXT("Size")) : _L(TEXT("Details")));
				ListView_InsertColumn(hList, ncols, &col);
				field_of[ncols++] = 1;
			}
			if (any_crc)
			{
				col.pszText = (LPTSTR) _L(TEXT("CRC32"));
				ListView_InsertColumn(hList, ncols, &col);
				field_of[ncols++] = 2;
			}
			for (int i = 0; i < (int) rows.size(); i++)
			{
				LVITEM it = { 0 };
				it.mask    = LVIF_TEXT;
				it.iItem   = i;
				it.pszText = (LPTSTR) rows[i][0].c_str();
				ListView_InsertItem(hList, &it);
				for (int c = 1; c < ncols; c++)
					ListView_SetItemText(hList, i, c, (LPTSTR) rows[i][field_of[c]].c_str());
			}
			for (int c = 0; c < ncols; c++)
				ListView_SetColumnWidth(hList, c, LVSCW_AUTOSIZE_USEHEADER);

			// Every row visible: the view's own estimate plus the border.
			const DWORD view = ListView_ApproximateViewRect(hList, -1, -1, (int) rows.size());
			RECT wr = { 0, 0, LOWORD(view) + 2, HIWORD(view) + 2 };
			AdjustWindowRectEx(&wr, GetWindowLong(hList, GWL_STYLE), FALSE, GetWindowLong(hList, GWL_EXSTYLE));
			const int listw = wr.right - wr.left;
			const int listh = wr.bottom - wr.top;
			const int top   = bottom + (lr.top - tr.bottom);
			SetWindowPos(hList, NULL, lr.left, top, listw, listh, SWP_NOZORDER);
			width  = max(width, listw);
			bottom = top + listh;
		}
		SetWindowPos(hText, NULL, 0, 0, width, (rows.empty() ? need.bottom : tr.bottom - tr.top),
		             SWP_NOMOVE | SWP_NOZORDER);

		const int clientw = tr.left + width + margin;
		const int btn_top = bottom + gap;
		const int clienth = btn_top + (okr.bottom - okr.top) + (cr.bottom - okr.bottom);
		SetWindowPos(GetDlgItem(hDlg, IDOK), NULL, clientw - margin - (okr.right - okr.left), btn_top, 0, 0,
		             SWP_NOSIZE | SWP_NOZORDER);
		SetWindowPos(GetDlgItem(hDlg, IDC_BIOSINFO_COPY), NULL, cpr.left, btn_top, 0, 0,
		             SWP_NOSIZE | SWP_NOZORDER);

		RECT dr = { 0, 0, clientw, clienth };
		AdjustWindowRectEx(&dr, GetWindowLong(hDlg, GWL_STYLE), FALSE, GetWindowLong(hDlg, GWL_EXSTYLE));
		RECT owner;
		GetWindowRect(GetParent(hDlg), &owner);
		const int w = dr.right - dr.left, h = dr.bottom - dr.top;
		SetWindowPos(hDlg, NULL, (owner.left + owner.right - w) / 2, (owner.top + owner.bottom - h) / 2, w, h,
		             SWP_NOZORDER | SWP_NOACTIVATE);
		SetFocus(GetDlgItem(hDlg, IDOK));
		return false;
	}

	case WM_COMMAND:
		switch (LOWORD(wParam))
		{
		case IDC_BIOSINFO_COPY:
		{
			const std::wstring *copy = (const std::wstring *) GetProp(hDlg, TEXT("S9xCopyText"));
			if (copy && BiosInfoToClipboard(hDlg, *copy))
			{
				BiosInfoSetCopyFace(hDlg, true);
				SetTimer(hDlg, 1, 1200, NULL);
			}
			return true;
		}
		case IDOK:
		case IDCANCEL:
			EndDialog(hDlg, 0);
			return true;
		}
		break;

	case WM_CONTEXTMENU:
	{
		HWND hList = GetDlgItem(hDlg, IDC_BIOSINFO_LIST);
		if ((HWND) wParam != hList)
			break;

		// A right-click picks the row under it; Shift+F10 uses the selected one.
		POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		int   item;
		if (pt.x == -1 && pt.y == -1)
		{
			item = ListView_GetNextItem(hList, -1, LVNI_SELECTED);
			RECT r;
			if (item < 0 || !ListView_GetItemRect(hList, item, &r, LVIR_LABEL))
				return true;
			pt.x = r.left;
			pt.y = r.bottom;
			ClientToScreen(hList, &pt);
		}
		else
		{
			LVHITTESTINFO ht = { 0 };
			ht.pt = pt;
			ScreenToClient(hList, &ht.pt);
			item = ListView_HitTest(hList, &ht);
			if (item < 0)
				return true;
			ListView_SetItemState(hList, item, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
		}

		wchar_t name[MAX_PATH];
		HMENU   menu = CreatePopupMenu();
		AppendMenu(menu, MF_STRING | (BiosInfoRowName(hList, item, name) ? 0 : MF_GRAYED), 1, _L(TEXT("&Copy")));
		const int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hDlg, NULL);
		DestroyMenu(menu);
		if (cmd == 1)
			BiosInfoCopyRow(hDlg, hList, item);
		return true;
	}

	case WM_NOTIFY:
	{
		// Ctrl+C in the table copies the selected row.
		const NMLVKEYDOWN *kd = (const NMLVKEYDOWN *) lParam;
		if (kd->hdr.idFrom == IDC_BIOSINFO_LIST && kd->hdr.code == LVN_KEYDOWN &&
		    kd->wVKey == 'C' && (GetKeyState(VK_CONTROL) & 0x8000))
		{
			const int item = ListView_GetNextItem(kd->hdr.hwndFrom, -1, LVNI_SELECTED);
			if (item >= 0)
				BiosInfoCopyRow(hDlg, kd->hdr.hwndFrom, item);
			return true;
		}
		break;
	}

	case WM_TIMER:
		KillTimer(hDlg, 1);
		BiosInfoSetCopyFace(hDlg, false);
		return true;

	case WM_DESTROY:
	{
		delete (std::wstring *) RemoveProp(hDlg, TEXT("S9xCopyText"));
		HFONT glyph = (HFONT) RemoveProp(hDlg, TEXT("S9xGlyphFont"));
		if (glyph) DeleteObject(glyph);
		HICON icon = (HICON) SendDlgItemMessage(hDlg, IDC_BIOSINFO_ICON, STM_GETICON, 0, 0);
		if (icon) DestroyIcon(icon);
		break;
	}
	}
	return false;
}

// The speed chart: a group of bars per measured scene, one per mode on a scale from 0, with
// gridlines under it. Sized from the dialog font so it scales with the DPI.
static void BiosBenchGeometry(int th, int &bar, int &gap, int &group, int &pad)
{
	bar   = th;
	gap   = max(1, th / 6);
	group = th;
	pad   = th / 2 + 2;
}

// Legend, then the scenes' bars, then the scale's numbers.
static int BiosBenchChartHeight(int th, int scenes)
{
	int bar, gap, group, pad;
	BiosBenchGeometry(th, bar, gap, group, pad);
	return pad + th + pad + scenes * (3 * bar + 2 * gap) + (scenes - 1) * group + 2 * gap + th + pad;
}

// A bar's label: frame time with its change against the HLE, or the time in the chip.
static std::wstring BiosBenchLabel(const S9xBiosBenchScene &b, int mode, bool chip)
{
	wchar_t buf[64];
	if (chip)
		swprintf(buf, _countof(buf), b.ticks[mode] ? L"%dM" : L"<1M", b.ticks[mode]);
	else if (mode == 0)
		swprintf(buf, _countof(buf), L"%.3f ms", b.ms[0]);
	else
		swprintf(buf, _countof(buf), L"%.3f ms   %+.1f%%", b.ms[mode], (b.ms[mode] - b.ms[0]) * 100.0 / b.ms[0]);
	return buf;
}

static void BiosBenchDraw(HWND hDlg, const DRAWITEMSTRUCT *dis)
{
	const int  slot = (int) GetWindowLongPtr(hDlg, DWLP_USER);
	const bool chip = IsDlgButtonChecked(hDlg, IDC_BIOSBENCH_CHIP) == BST_CHECKED;
	const int  w    = dis->rcItem.right - dis->rcItem.left, h = dis->rcItem.bottom - dis->rcItem.top;

	// Drawn off screen, so switching views doesn't flicker.
	HDC     dc    = CreateCompatibleDC(dis->hDC);
	HBITMAP bmp   = CreateCompatibleBitmap(dis->hDC, w, h);
	HGDIOBJ oldb  = SelectObject(dc, bmp);
	HGDIOBJ oldf  = SelectObject(dc, (HFONT) SendMessage(hDlg, WM_GETFONT, 0, 0));
	TEXTMETRIC tm;
	GetTextMetrics(dc, &tm);
	const int th = tm.tmHeight;
	int       bar, gap, group, pad;
	BiosBenchGeometry(th, bar, gap, group, pad);

	const COLORREF paper = GetSysColor(COLOR_WINDOW), ink = GetSysColor(COLOR_WINDOWTEXT);
	const COLORREF grid  = RGB((GetRValue(paper) * 5 + GetRValue(ink)) / 6, (GetGValue(paper) * 5 + GetGValue(ink)) / 6,
	                           (GetBValue(paper) * 5 + GetBValue(ink)) / 6);
	RECT all = { 0, 0, w, h };
	FillRect(dc, &all, GetSysColorBrush(COLOR_WINDOW));
	FrameRect(dc, &all, GetSysColorBrush(COLOR_3DSHADOW));
	SetBkMode(dc, TRANSPARENT);
	SetTextColor(dc, ink);
	auto text_w = [&](const wchar_t *s)
	{
		SIZE sz = { 0 };
		GetTextExtentPoint32(dc, s, lstrlen(s), &sz);
		return (int) sz.cx;
	};
	auto fill = [&](const RECT &r, COLORREF c)
	{
		HBRUSH br = CreateSolidBrush(c);
		FillRect(dc, &r, br);
		DeleteObject(br);
	};

	// The legend: each mode's swatch and name.
	int x = pad;
	for (int m = 0; m < 3; m++)
	{
		const int    sw   = th * 2 / 3;
		const RECT   s    = { x, pad + (th - sw) / 2, x + sw, pad + (th - sw) / 2 + sw };
		const TCHAR *name = _L(kBiosChipModes[m].name);
		fill(s, kBiosBenchInk[m]);
		x += sw + th / 3;
		TextOut(dc, x, pad, name, lstrlen(name));
		x += text_w(name) + th;
	}

	// Columns: the scenes' names, the bars, then room for the widest label.
	int    namew = 0, labelw = 0, scenes = 0;
	double most  = 0;
	int                      nbench = 0;
	const S9xBiosBenchScene *bench  = S9xGetBiosBench(&nbench);
	for (int k = 0; k < nbench; k++)
	{
		const S9xBiosBenchScene &b = bench[k];
		if (b.slot != slot) continue;
		scenes++;
		namew = max(namew, text_w(Utf8ToWide(b.scene)));
		for (int m = 0; m < 3; m++)
		{
			labelw = max(labelw, text_w(BiosBenchLabel(b, m, chip).c_str()));
			most   = max(most, chip ? (double) b.ticks[m] : (double) b.ms[m]);
		}
	}
	static const double kSteps[] = { 0.05, 0.1, 0.2, 0.25, 0.5, 1, 2, 2.5, 5, 10, 20, 25, 50, 100, 200, 250, 500, 1000, 2000, 2500, 5000 };
	double step = kSteps[_countof(kSteps) - 1];
	for (double s : kSteps)
		if (most / s <= 5) { step = s; break; }
	int lines = (int) (most / step);
	if (lines * step < most || lines < 1) lines++;
	const double top = lines * step;

	const int x0     = pad + namew + th;
	const int x1     = w - pad - th / 3 - labelw;
	const int y0     = pad + th + pad;
	const int y1     = y0 + scenes * (3 * bar + 2 * gap) + (scenes - 1) * group;
	auto      x_of   = [&](double v) { return x0 + (int) ((x1 - x0) * v / top + 0.5); };

	// Gridlines and their numbers, then the zero line over them.
	HPEN    pen  = CreatePen(PS_SOLID, 1, grid);
	HGDIOBJ oldp = SelectObject(dc, pen);
	for (int t = 0; t <= lines; t++)
	{
		const int gx = x_of(t * step);
		MoveToEx(dc, gx, y0 - gap, NULL);
		LineTo(dc, gx, y1 + gap);
		wchar_t num[32];
		swprintf(num, _countof(num), (chip && t) ? L"%gM" : L"%g", t * step);
		TextOut(dc, gx - text_w(num) / 2, y1 + 2 * gap, num, lstrlen(num));
	}
	DeleteObject(SelectObject(dc, CreatePen(PS_SOLID, 1, ink)));
	MoveToEx(dc, x0, y0 - gap, NULL);
	LineTo(dc, x0, y1 + gap);
	DeleteObject(SelectObject(dc, oldp));

	// Each scene: its name level with its three bars, each bar's value after it.
	int y = y0;
	for (int k = 0; k < nbench; k++)
	{
		const S9xBiosBenchScene &b = bench[k];
		if (b.slot != slot) continue;
		Utf8ToWide scene(b.scene);
		TextOut(dc, pad, y + (3 * bar + 2 * gap - th) / 2, scene, lstrlen(scene));
		for (int m = 0; m < 3; m++)
		{
			const RECT r = { x0 + 1, y, max(x_of(chip ? (double) b.ticks[m] : (double) b.ms[m]), x0 + 2), y + bar };
			fill(r, kBiosBenchInk[m]);
			const std::wstring label = BiosBenchLabel(b, m, chip);
			TextOut(dc, r.right + th / 3, y + (bar - th) / 2, label.c_str(), (int) label.size());
			y += bar + gap;
		}
		y += group - gap;
	}

	BitBlt(dis->hDC, dis->rcItem.left, dis->rcItem.top, w, h, dc, 0, 0, SRCCOPY);
	SelectObject(dc, oldf);
	SelectObject(dc, oldb);
	DeleteObject(bmp);
	DeleteDC(dc);
}

static void BiosBenchSetNote(HWND hDlg)
{
	const bool chip = IsDlgButtonChecked(hDlg, IDC_BIOSBENCH_CHIP) == BST_CHECKED;
	SetDlgItemText(hDlg, IDC_BIOSBENCH_NOTE,
	               chip ? _L(TEXT("Time spent inside the chip over the same scenes, in millions of CPU clock ticks. Lower is faster. Measured on one PC."))
	                    : _L(TEXT("Milliseconds the emulator takes per frame while each game plays a scripted scene. Lower is faster. Measured on one PC.")));
}

// The speed chart's popup for one chip slot, as tall as its scenes need.
static INT_PTR CALLBACK DlgBiosBenchProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
	case WM_INITDIALOG:
	{
		LocalizeDialog(hDlg);
		const int slot = (int) lParam;
		SetWindowLongPtr(hDlg, DWLP_USER, slot);
		SetWindowText(hDlg, (std::wstring((wchar_t *) Utf8ToWide(S9xGetBiosSlotInfo(slot)->label)) + L" " +
		                     _L(TEXT("Speed"))).c_str());
		CheckRadioButton(hDlg, IDC_BIOSBENCH_FRAME, IDC_BIOSBENCH_CHIP, IDC_BIOSBENCH_FRAME);
		BiosBenchSetNote(hDlg);

		HWND       chart = GetDlgItem(hDlg, IDC_BIOSBENCH_CHART);
		HDC        dc    = GetDC(chart);
		HGDIOBJ    old   = SelectObject(dc, (HFONT) SendMessage(hDlg, WM_GETFONT, 0, 0));
		TEXTMETRIC tm;
		GetTextMetrics(dc, &tm);
		SelectObject(dc, old);
		ReleaseDC(chart, dc);

		const RECT cr = BiosManagerRect(hDlg, chart);
		const RECT ok = BiosManagerRect(hDlg, GetDlgItem(hDlg, IDOK));
		const int  dy = BiosBenchChartHeight(tm.tmHeight, S9xBiosBenchScenes(slot)) - (cr.bottom - cr.top);
		SetWindowPos(chart, NULL, 0, 0, cr.right - cr.left, cr.bottom - cr.top + dy, SWP_NOMOVE | SWP_NOZORDER);
		SetWindowPos(GetDlgItem(hDlg, IDOK), NULL, ok.left, ok.top + dy, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
		RECT win;
		GetWindowRect(hDlg, &win);
		SetWindowPos(hDlg, NULL, win.left, win.top - dy / 2, win.right - win.left, win.bottom - win.top + dy,
		             SWP_NOZORDER | SWP_NOACTIVATE);
		return TRUE;
	}

	case WM_DRAWITEM:
		if (wParam == IDC_BIOSBENCH_CHART)
		{
			BiosBenchDraw(hDlg, (const DRAWITEMSTRUCT *) lParam);
			return TRUE;
		}
		break;

	case WM_COMMAND:
		switch (LOWORD(wParam))
		{
		case IDC_BIOSBENCH_FRAME:
		case IDC_BIOSBENCH_CHIP:
			if (HIWORD(wParam) == BN_CLICKED)
			{
				BiosBenchSetNote(hDlg);
				InvalidateRect(GetDlgItem(hDlg, IDC_BIOSBENCH_CHART), NULL, FALSE);
			}
			return TRUE;
		case IDOK:
		case IDCANCEL:
			EndDialog(hDlg, 0);
			return TRUE;
		}
		break;
	}
	return FALSE;
}

// Segoe MDL2 Assets at `px` pixels, or NULL on a system without it.
static HFONT BiosManagerGlyphFont(HWND hWnd, int px)
{
	LOGFONT lf = { 0 };
	lf.lfCharSet = DEFAULT_CHARSET;
	lstrcpy(lf.lfFaceName, TEXT("Segoe MDL2 Assets"));
	bool found = false;
	HDC  dc    = GetDC(hWnd);
	EnumFontFamiliesEx(dc, &lf, BiosInfoFontFound, (LPARAM) &found, 0);
	ReleaseDC(hWnd, dc);
	lf.lfHeight  = -px;
	lf.lfQuality = ANTIALIASED_QUALITY;
	return found ? CreateFontIndirect(&lf) : NULL;
}

// A glyph as a small icon in the buttons' text colour, for Browse and Clear; NULL without the font.
static HICON BiosManagerGlyphIcon(HWND hWnd, wchar_t glyph)
{
	const int size = GetSystemMetrics(SM_CXSMICON);
	HFONT     font = BiosManagerGlyphFont(hWnd, size * 3 / 4);
	if (!font)
		return NULL;
	BITMAPINFO bi = { 0 };
	bi.bmiHeader.biSize     = sizeof(BITMAPINFOHEADER);
	bi.bmiHeader.biWidth    = size;
	bi.bmiHeader.biHeight   = -size;
	bi.bmiHeader.biPlanes   = 1;
	bi.bmiHeader.biBitCount = 32;
	void   *bits  = NULL;
	HDC     dc    = CreateCompatibleDC(NULL);
	HBITMAP color = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
	if (!color)
	{
		DeleteDC(dc);
		DeleteObject(font);
		return NULL;
	}
	HGDIOBJ oldb = SelectObject(dc, color), oldf = SelectObject(dc, font);
	memset(bits, 0, size * size * 4);
	// White on black: how much of each pixel the glyph covers becomes its alpha.
	RECT r = { 0, 0, size, size };
	SetTextColor(dc, RGB(0xFF, 0xFF, 0xFF));
	SetBkMode(dc, TRANSPARENT);
	DrawTextW(dc, &glyph, 1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
	GdiFlush();
	const COLORREF ink = GetSysColor(COLOR_BTNTEXT);
	uint32        *px  = (uint32 *) bits;
	for (int i = 0; i < size * size; i++)
	{
		const uint32 a = px[i] & 0xff;
		px[i] = (a << 24) | ((GetRValue(ink) * a / 255) << 16) | ((GetGValue(ink) * a / 255) << 8) | (GetBValue(ink) * a / 255);
	}
	SelectObject(dc, oldf);
	SelectObject(dc, oldb);
	DeleteDC(dc);
	DeleteObject(font);

	std::vector<BYTE> zero(((size + 15) / 16) * 2 * size, 0);
	HBITMAP  mask = CreateBitmap(size, size, 1, 1, zero.data());
	ICONINFO ii   = { TRUE, 0, 0, mask, color };
	HICON    icon = CreateIconIndirect(&ii);
	DeleteObject(mask);
	DeleteObject(color);
	return icon;
}

// The slot a control of the rows' kind `base` belongs to, or -1.
static int BiosSlotOf(int id, int base)
{
	return (id >= base && id < base + S9X_NUM_BIOS_SLOTS) ? id - base : -1;
}

INT_PTR CALLBACK DlgBiosManagerProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
	case WM_SETCURSOR:
	{
		const int id = GetDlgCtrlID((HWND) wParam);
		if (BiosSlotOf(id, IDC_BIOSMGR_INFO0) >= 0 || BiosSlotOf(id, IDC_BIOSMGR_BENCH0) >= 0)
		{
			SetCursor(LoadCursor(NULL, IDC_HAND));
			SetWindowLongPtr(hDlg, DWLP_MSGRESULT, TRUE);
			return true;
		}
		break;
	}

	// The cards' labels, icons and buttons sit on their white; a disabled path box keeps its grey.
	case WM_CTLCOLORSTATIC:
	case WM_CTLCOLORBTN:
		if (s_bios_cards && GetParent((HWND) lParam) == s_bios_cards &&
			BiosSlotOf(GetDlgCtrlID((HWND) lParam), IDC_BIOSMGR_EDIT0) < 0)
		{
			SetTextColor((HDC) wParam, GetSysColor(COLOR_WINDOWTEXT));
			SetBkMode((HDC) wParam, TRANSPARENT);
			return (INT_PTR) GetSysColorBrush(COLOR_WINDOW);
		}
		break;

	case WM_INITDIALOG:
	{
		LocalizeDialog(hDlg);

		// Hovering a status line shows its full text, an icon what it's for.
		s_bios_tip = CreateWindowEx(0, TOOLTIPS_CLASS, NULL,
									WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
									CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
									hDlg, NULL, g_hInst, NULL);
		// A width limit is what makes the info tips honour their line breaks.
		if (s_bios_tip)
			SendMessage(s_bios_tip, TTM_SETMAXTIPWIDTH, 0, GetSystemMetrics(SM_CXSCREEN));

		// Italics for the notes; glyphs for the sidebar's icons and the buttons'.
		HFONT      font = (HFONT) SendMessage(hDlg, WM_GETFONT, 0, 0);
		LOGFONT    lf;
		TEXTMETRIC tm   = { 0 };
		HDC        hdc  = GetDC(hDlg);
		HGDIOBJ    old  = SelectObject(hdc, font);
		GetTextMetrics(hdc, &tm);
		SelectObject(hdc, old);
		ReleaseDC(hDlg, hdc);
		if (GetObject(font, sizeof(lf), &lf))
		{
			lf.lfItalic   = TRUE;
			s_bios_italic = CreateFontIndirect(&lf);
		}
		s_bios_glyphs   = BiosManagerGlyphFont(hDlg, tm.tmHeight * 7 / 8);
		s_bios_icons[0] = BiosManagerGlyphIcon(hDlg, 0xED25);
		s_bios_icons[1] = BiosManagerGlyphIcon(hDlg, 0xE74D);

		BiosManagerCreateCards(hDlg);
		BiosManagerInitList(hDlg);
		SetWindowSubclass(GetDlgItem(hDlg, IDC_BIOSMGR_LIST), BiosManagerListProc, 0, 0);
		for (int slot = 0; slot < S9X_NUM_BIOS_SLOTS; slot++)
			BiosManagerAddRow(hDlg, slot);
		BiosManagerOrderTabs();
		BiosManagerMeasure(hDlg);
		SendDlgItemMessage(hDlg, IDC_BIOSMGR_LIST, LB_SETCURSEL, 0, 0);
		BiosManagerSizeWindow(hDlg);
		BiosManagerLayout(hDlg);
		return true;
	}

	case WM_DRAWITEM:
	{
		const int             id  = (int) wParam;
		const DRAWITEMSTRUCT *dis = (const DRAWITEMSTRUCT *) lParam;
		if (id == IDC_BIOSMGR_LIST)
			BiosManagerDrawListItem(dis);
		else if (BiosSlotOf(id, IDC_BIOSMGR_BENCH0) >= 0)
			BiosManagerDrawBenchIcon(dis);
		else if (BiosSlotOf(id, IDC_BIOSMGR_STATUS0) >= 0)
			BiosManagerDrawStatus(dis);
		else if (id == IDOK)
			BiosManagerDrawSave(dis);
		else
			break;
		return true;
	}

	case WM_VKEYTOITEM:
		if ((HWND) lParam == GetDlgItem(hDlg, IDC_BIOSMGR_LIST))
			return BiosManagerListKey(hDlg, LOWORD(wParam), (short) HIWORD(wParam));
		break;

	case WM_COMMAND:
	{
		const int id     = LOWORD(wParam);
		const int code   = HIWORD(wParam);
		const int edit   = BiosSlotOf(id, IDC_BIOSMGR_EDIT0);
		const int mode   = BiosSlotOf(id, IDC_BIOSMGR_MODE0);
		const int browse = BiosSlotOf(id, IDC_BIOSMGR_BROWSE0);
		const int clear  = BiosSlotOf(id, IDC_BIOSMGR_CLEAR0);

		if (id == IDC_BIOSMGR_LIST && code == LBN_SELCHANGE)
		{
			BiosManagerLayout(hDlg);
			return true;
		}

		// Double-clicking an entry with others under it opens or closes it, as in a tree view.
		if (id == IDC_BIOSMGR_LIST && code == LBN_DBLCLK)
		{
			HWND      list = (HWND) lParam;
			const int sel  = (int) SendMessage(list, LB_GETCURSEL, 0, 0);
			const int data = (sel == LB_ERR) ? -1 : (int) SendMessage(list, LB_GETITEMDATA, sel, 0);
			if (BiosManagerHasChildren(data))
				BiosManagerSetOpen(hDlg, data, !s_bios_open[data]);
			return true;
		}

		// A control taking the focus brings its card into view.
		if ((edit >= 0 && code == EN_SETFOCUS) || (mode >= 0 && code == CBN_SETFOCUS) ||
			((browse >= 0 || clear >= 0) && code == BN_SETFOCUS))
		{
			BiosCardsReveal(edit >= 0 ? edit : mode >= 0 ? mode : browse >= 0 ? browse : clear);
			return true;
		}

		if (edit >= 0 && code == EN_CHANGE)
		{
			BiosManagerRefreshStatus(hDlg, edit);
			return true;
		}

		if (mode >= 0 && code == CBN_SELCHANGE)
		{
			BiosManagerRefreshStatus(hDlg, mode);
			return true;
		}

		if (browse >= 0 && code == BN_CLICKED)
		{
			HWND  path = BiosRowItem(IDC_BIOSMGR_EDIT0, browse);
			TCHAR filename[MAX_PATH] = TEXT("");
			GetWindowText(path, filename, MAX_PATH);

			OPENFILENAME ofn;
			ZeroMemory(&ofn, sizeof(ofn));
			ofn.lStructSize     = sizeof(ofn);
			ofn.hwndOwner       = hDlg;
			ofn.lpstrFile       = filename;
			ofn.nMaxFile        = MAX_PATH;
			ofn.lpstrFilter     = TEXT("BIOS files\0*.zip;*.bin;*.rom;*.sfc;*.gb;*.gbc\0All files\0*.*\0\0");
			ofn.lpstrInitialDir = BiosSelectInitialDir();
			ofn.lpstrTitle      = TEXT("Select BIOS File");
			ofn.Flags           = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_PATHMUSTEXIST;
			if (GetOpenFileName(&ofn))
				SetWindowText(path, filename);
			return true;
		}

		if (BiosSlotOf(id, IDC_BIOSMGR_BENCH0) >= 0 && code == STN_CLICKED)
		{
			DialogBoxParam(g_hInst, MAKEINTRESOURCE(IDD_BIOSBENCH), hDlg, DlgBiosBenchProc,
			               (LPARAM) BiosSlotOf(id, IDC_BIOSMGR_BENCH0));
			return true;
		}

		if (BiosSlotOf(id, IDC_BIOSMGR_INFO0) >= 0 && code == STN_CLICKED)
		{
			DialogBoxParam(g_hInst, MAKEINTRESOURCE(IDD_BIOSINFO), hDlg, DlgBiosInfoProc,
			               (LPARAM) BiosSlotOf(id, IDC_BIOSMGR_INFO0));
			return true;
		}

		if (clear >= 0 && code == BN_CLICKED)
		{
			HWND path = BiosRowItem(IDC_BIOSMGR_EDIT0, clear);
			SetWindowText(path, TEXT(""));
			// The button just disabled itself under the focus; hand that to the path box.
			SendMessage(hDlg, WM_NEXTDLGCTL, (WPARAM) path, TRUE);
			return true;
		}

		switch (id)
		{
		case IDOK:
		{
			for (int slot = 0; slot < S9X_NUM_BIOS_SLOTS; slot++)
			{
				TCHAR wtext[S9X_BIOS_PATH_MAX];
				GetWindowText(BiosRowItem(IDC_BIOSMGR_EDIT0, slot), wtext, S9X_BIOS_PATH_MAX);
				S9xSetBiosPath(slot, WideToUtf8(wtext));
				const int chip = BiosManagerChipMode(hDlg, slot);
				if (chip >= 0)
					S9xSetChipMode(slot, chip);
			}
			EndDialog(hDlg, 1);
			return true;
		}
		case IDCANCEL:
			EndDialog(hDlg, 0);
			return true;
		}
		break;
	}

	case WM_DESTROY:
		s_bios_tip   = NULL;   // goes down with the dialog
		s_bios_cards = NULL;
		for (HFONT *f : { &s_bios_bold, &s_bios_italic, &s_bios_glyphs })
		{
			if (*f)
				DeleteObject(*f);
			*f = NULL;
		}
		for (HICON &icon : s_bios_icons)
		{
			if (icon)
				DestroyIcon(icon);
			icon = NULL;
		}
		break;
	}
	return false;
}

// load multicart rom dialog
INT_PTR CALLBACK DlgMultiROMProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch(msg)
	{
	case WM_INITDIALOG:{
		LocalizeDialog(hDlg);
		WinRefreshDisplay();
		TCHAR path[MAX_PATH];
		// The loader takes the BIOS Manager's slot and nothing else.
		const std::string assigned = S9xResolveBiosPath(S9X_BIOS_SUFAMI);
		const bool found = !assigned.empty();
		path[0] = TEXT('\0');
		if(found)
			lstrcpyn(path, _tFromChar(assigned.c_str()), MAX_PATH);
		SetDlgItemText(hDlg, IDC_MULTICART_BIOSEDIT, path);
		SetDlgItemText(hDlg, IDC_MULTICART_BIOSNOTFOUND,
			found ? MULTICART_BIOS_FOUND : MULTICART_BIOS_NOT_FOUND);
		SetDlgItemText(hDlg, IDC_MULTICART_EDITA, multiRomA);
		SetDlgItemText(hDlg, IDC_MULTICART_EDITB, multiRomB);
		break;}
	case WM_COMMAND:
		{
			TCHAR rom1[MAX_PATH]={0}, rom2[MAX_PATH]={0};
			SetCurrentDirectory(S9xGetDirectoryT(ROM_DIR));
			switch(LOWORD(wParam))
			{
			case IDOK:
				GetDlgItemText(hDlg, IDC_MULTICART_EDITA, multiRomA, MAX_PATH);
				GetDlgItemText(hDlg, IDC_MULTICART_EDITB, multiRomB, MAX_PATH);
				EndDialog(hDlg, 1);
				return true;
			case IDCANCEL:
				EndDialog(hDlg, 0);
				return true;
			case IDC_MULTICART_SWAP:
				GetDlgItemText(hDlg, IDC_MULTICART_EDITA, rom2, MAX_PATH);
				GetDlgItemText(hDlg, IDC_MULTICART_EDITB, rom1, MAX_PATH);
				SetDlgItemText(hDlg, IDC_MULTICART_EDITA, rom1);
				SetDlgItemText(hDlg, IDC_MULTICART_EDITB, rom2);
				break;
			case IDC_MULTICART_BROWSEA:
				if(!DoOpenRomDialog(rom1, true))
					break;
				SetDlgItemText(hDlg, IDC_MULTICART_EDITA, rom1);
				break;
			case IDC_MULTICART_BROWSEB:
				if(!DoOpenRomDialog(rom2, true))
					break;
				SetDlgItemText(hDlg, IDC_MULTICART_EDITB, rom2);
				break;
			case IDC_MULTICART_CLEARA:
				rom1[0] = TEXT('\0');
				SetDlgItemText(hDlg, IDC_MULTICART_EDITA, rom1);
				break;
			case IDC_MULTICART_CLEARB:
				rom1[1] = TEXT('\0');
				SetDlgItemText(hDlg, IDC_MULTICART_EDITB, rom2);
				break;
			}
		}
	}
	return false;
}

void MoveControlY(HWND hDlg, HWND hCtrl, unsigned int newY)
{
	RECT ctrlRect;
	GetWindowRect(hCtrl, &ctrlRect);
	POINT pt;
	pt.x = ctrlRect.left;
	pt.y = ctrlRect.top;
	ScreenToClient(hDlg, &pt);
	MoveWindow(hCtrl, pt.x, newY, ctrlRect.right - ctrlRect.left, ctrlRect.bottom - ctrlRect.top, FALSE);
}

void MoveOpenRomWindows(HWND hDlg, unsigned int newWidth, int newHeight)
{
	RECT rectRomList, rectDirList, rectSplitter, rectStatic, rectCombo, rectOk, rectCancel;

	HWND romList = GetDlgItem(hDlg, IDC_ROMLIST);
	HWND dirList = GetDlgItem(hDlg, IDC_ROM_DIR);
	HWND splitter = GetDlgItem(hDlg, IDC_ROM_SPLITTER);
	HWND memStatic = GetDlgItem(hDlg, IDC_STATIC_MEMORY_TYPE);
	HWND memCombo = GetDlgItem(hDlg, IDC_MEM_TYPE);
	HWND okButton = GetDlgItem(hDlg, IDOK);
	HWND cancelButton = GetDlgItem(hDlg, IDCANCEL);

	GetWindowRect(romList, &rectRomList);
	GetWindowRect(dirList, &rectDirList);
	GetWindowRect(splitter, &rectSplitter);
	GetWindowRect(memStatic, &rectStatic);
	GetWindowRect(memCombo, &rectCombo);
	GetWindowRect(okButton, &rectOk);
	GetWindowRect(cancelButton, &rectCancel);

	unsigned int comboTop = newHeight - (rectCombo.bottom - rectCombo.top) - 5;
	unsigned int staticTop = comboTop - (rectStatic.bottom - rectStatic.top);
	unsigned int newListHeight = staticTop - 15;
	POINT pt;
	pt.x = rectRomList.left;
	pt.y = rectRomList.top;
	ScreenToClient(hDlg, &pt);
	unsigned int newListWidth = newWidth - pt.x - 5;

	unsigned int buttonTop = newHeight - (rectOk.bottom - rectOk.top) - 5;
	unsigned int buttonLeft = newWidth - (rectOk.right - rectOk.left) - (rectCancel.right - rectCancel.left) - 5;
	unsigned int buttonCancelLeft = buttonLeft + (rectOk.right - rectOk.left);

	// only change width / height
	SetWindowPos(romList, 0, 0, 0, newListWidth, newListHeight, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOREDRAW | SWP_NOZORDER);
	SetWindowPos(dirList, 0, 0, 0, rectDirList.right - rectDirList.left, newListHeight, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOREDRAW | SWP_NOZORDER);
	SetWindowPos(splitter, 0, 0, 0, rectSplitter.right - rectSplitter.left, newListHeight, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOREDRAW | SWP_NOZORDER);

	// only change y pos
	MoveControlY(hDlg, memStatic, staticTop);
	MoveControlY(hDlg, GetDlgItem(hDlg, IDC_STATIC_INTERLEAVE_MODE), staticTop);
	MoveControlY(hDlg, GetDlgItem(hDlg, IDC_STATIC_VIDEO_SYSTEM), staticTop);
	MoveControlY(hDlg, GetDlgItem(hDlg, IDC_STATIC_HEADER), staticTop);

	MoveControlY(hDlg, memCombo, comboTop);
	MoveControlY(hDlg, GetDlgItem(hDlg, IDC_INTERLEAVE), comboTop);
	MoveControlY(hDlg, GetDlgItem(hDlg, IDC_VIDEO_MODE), comboTop);
	MoveControlY(hDlg, GetDlgItem(hDlg, IDC_HEADER), comboTop);

	// only change position
	SetWindowPos(okButton, 0, buttonLeft, buttonTop, 0, 0, SWP_NOACTIVATE | SWP_NOSIZE | SWP_NOREDRAW | SWP_NOZORDER);
	SetWindowPos(cancelButton, 0, buttonCancelLeft, buttonTop, 0, 0, SWP_NOACTIVATE | SWP_NOSIZE | SWP_NOREDRAW | SWP_NOZORDER);
}

void MoveSplitterRelativeDirList(HWND hDlg, int offset_x)
{
	HWND hTree, hList, hSplitter;
	RECT treeRect;
	RECT listRect;
	hTree = GetDlgItem(hDlg, IDC_ROM_DIR);
	hList = GetDlgItem(hDlg, IDC_ROMLIST);
	hSplitter = GetDlgItem(hDlg, IDC_ROM_SPLITTER);
	GetWindowRect(hTree, &treeRect);

	POINT p;
	p.x = offset_x + treeRect.right;

	p.y = treeRect.top;
	GetWindowRect(hList, &listRect);

	if (p.x > (listRect.right - 50))
	{
		offset_x -= (short)(p.x - (listRect.right - 50));
		p.x = listRect.right - 50;
	}


	ScreenToClient(hDlg, &p);

	if (p.x < 50)
	{
		offset_x += (short)(50 - p.x);
		p.x = 50;
	}

	MoveWindow(hSplitter, p.x, p.y, listRect.left - treeRect.right, listRect.bottom - listRect.top, FALSE);
	MoveWindow(hList, p.x + (listRect.left - treeRect.right), p.y, listRect.right - listRect.left - offset_x, listRect.bottom - listRect.top, TRUE);
	p.x = treeRect.left;
	p.y = treeRect.top;
	ScreenToClient(hDlg, &p);
	MoveWindow(hTree, p.x, p.y, treeRect.right - treeRect.left + offset_x, treeRect.bottom - treeRect.top, true);
	InvalidateRect(hSplitter, NULL, true);
}

void SaveCustomDialogSettings(HWND hDlg)
{
	WINDOWPLACEMENT wndPlacement = { 0 };
	wndPlacement.length = sizeof(WINDOWPLACEMENT);
	GetWindowPlacement(hDlg, &wndPlacement);
	GUI.customRomDlgSettings.window_maximized = wndPlacement.showCmd == SW_SHOWMAXIMIZED;
	GUI.customRomDlgSettings.window_size = wndPlacement.rcNormalPosition;

	HWND dirList = GetDlgItem(hDlg, IDC_ROM_DIR);
	HWND romList = GetDlgItem(hDlg, IDC_ROMLIST);
	RECT dirRect;
	GetWindowRect(dirList, &dirRect);
	GUI.customRomDlgSettings.folderPaneWidth = dirRect.right - dirRect.left;

	LVCOLUMN col;
	memset(&col, 0, sizeof(LVCOLUMN));
	col.mask = LVCF_WIDTH;

	ListView_GetColumn(romList, 0, &col);
	GUI.customRomDlgSettings.columnFilename = col.cx;

	ListView_GetColumn(romList, 1, &col);
	GUI.customRomDlgSettings.columnDescription = col.cx;

	ListView_GetColumn(romList, 2, &col);
	GUI.customRomDlgSettings.columnSize = col.cx;
}

INT_PTR CALLBACK DlgOpenROMProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	int rv=0;
	static HWND hSplit;
	static HIMAGELIST hIcons;
	static TCHAR *filename;
	static RomDataList* rdl;
	static int selectionMarkOverride = -1;
	static bool initDone = false;
	static RomDataList* nextInvalidatedROM = NULL;
	static int nextInvalidatedROMCounter = 0;
	static HWND romList = NULL;
	static HWND dirList = NULL;
	switch(msg)
	{
	case WM_SIZE:
		MoveOpenRomWindows(hDlg, LOWORD(lParam), HIWORD(lParam));
		RedrawWindow(hDlg, NULL, NULL, RDW_ERASE | RDW_FRAME | RDW_INVALIDATE | RDW_ALLCHILDREN);
		break;
	case WM_INITDIALOG:
		LocalizeDialog(hDlg);
		WinRefreshDisplay();
		{
			initDone = false;

			// suppress annoying "no disk in drive" errors
			SetErrorMode(SEM_FAILCRITICALERRORS);

			romList = GetDlgItem(hDlg,IDC_ROMLIST);
			dirList = GetDlgItem(hDlg,IDC_ROM_DIR);
			filename=(TCHAR*)lParam;
			RECT treeRect;
			RECT listRect;
			WNDCLASSEX wcex;
			TCHAR tempclassname[]=TEXT("S9xSplitter");
			memset(&wcex, 0, sizeof(WNDCLASSEX));
			wcex.cbSize=sizeof(WNDCLASSEX);
			wcex.hInstance=g_hInst;
			wcex.lpfnWndProc=DlgChildSplitProc;
			wcex.lpszClassName=tempclassname;
			wcex.hbrBackground=(HBRUSH)GetStockObject(LTGRAY_BRUSH);
			wcex.hCursor=LoadCursor(NULL, IDC_SIZEWE);
			ATOM aSplitter=RegisterClassEx(&wcex);
			GetWindowRect(dirList, &treeRect);
			GetWindowRect(romList, &listRect);
			POINT p;

			ListView_SetExtendedListViewStyle(romList, LVS_EX_FULLROWSELECT);

			p.x=treeRect.right;
			p.y=treeRect.top;
			ScreenToClient(hDlg, &p);
			hSplit=CreateWindow(TEXT("S9xSplitter"), TEXT(""),WS_CHILD|WS_VISIBLE , p.x, p.y, listRect.left-treeRect.right , listRect.bottom-listRect.top, hDlg, (HMENU)IDC_ROM_SPLITTER, g_hInst,0);

			LVCOLUMN col;
			static const LPTSTR temp1 = ROM_COLUMN_FILENAME;
			memset(&col, 0, sizeof(LVCOLUMN));
			col.mask=LVCF_FMT|LVCF_ORDER|LVCF_TEXT|LVCF_WIDTH;
			col.fmt=LVCFMT_LEFT;
			col.iOrder=0;
			col.cx= GUI.customRomDlgSettings.columnFilename;
			col.cchTextMax=5;
			col.pszText=temp1;

			ListView_InsertColumn(romList,    0,   &col);

			static const LPTSTR temp2 = ROM_COLUMN_DESCRIPTION;
			memset(&col, 0, sizeof(LVCOLUMN));
			col.mask=LVCF_FMT|LVCF_ORDER|LVCF_TEXT|LVCF_WIDTH|LVCF_SUBITEM;
			col.fmt=LVCFMT_LEFT;
			col.iOrder=1;
			col.cx= GUI.customRomDlgSettings.columnDescription;
			col.cchTextMax=32;
			col.pszText=temp2;
			col.iSubItem=1;

			ListView_InsertColumn(romList,    1,   &col);


			static const LPTSTR temp3 = ROM_COLUMN_SIZE;
			memset(&col, 0, sizeof(LVCOLUMN));
			col.mask=LVCF_FMT|LVCF_ORDER|LVCF_TEXT|LVCF_WIDTH|LVCF_SUBITEM;
			col.fmt=LVCFMT_LEFT;
			col.iOrder=2;
			col.cx= GUI.customRomDlgSettings.columnSize;
			col.cchTextMax=32;
			col.pszText=temp3;
			col.iSubItem=2;

			ListView_InsertColumn(romList,    2,   &col);


			SendDlgItemMessage(hDlg, IDC_MEM_TYPE,CB_INSERTSTRING,0,(LPARAM)ROM_OPTION_AUTODETECT);
			SendDlgItemMessage(hDlg, IDC_MEM_TYPE,CB_INSERTSTRING,1,(LPARAM)ROM_OPTION_FORCEHIROM);
			SendDlgItemMessage(hDlg, IDC_MEM_TYPE,CB_INSERTSTRING,2,(LPARAM)ROM_OPTION_FORCELOROM);
			SendDlgItemMessage(hDlg, IDC_MEM_TYPE,CB_SETCURSEL,0,0);

			SendDlgItemMessage(hDlg, IDC_VIDEO_MODE,CB_INSERTSTRING,0,(LPARAM)ROM_OPTION_AUTODETECT);
			SendDlgItemMessage(hDlg, IDC_VIDEO_MODE,CB_INSERTSTRING,1,(LPARAM)ROM_OPTION_FORCEPAL);
			SendDlgItemMessage(hDlg, IDC_VIDEO_MODE,CB_INSERTSTRING,2,(LPARAM)ROM_OPTION_FORCENTSC);
			SendDlgItemMessage(hDlg, IDC_VIDEO_MODE,CB_SETCURSEL,0,0);

			SendDlgItemMessage(hDlg, IDC_HEADER,CB_INSERTSTRING,0,(LPARAM)ROM_OPTION_AUTODETECT);
			SendDlgItemMessage(hDlg, IDC_HEADER,CB_INSERTSTRING,1,(LPARAM)ROM_OPTION_FORCEHEADER);
			SendDlgItemMessage(hDlg, IDC_HEADER,CB_INSERTSTRING,2,(LPARAM)ROM_OPTION_FORCENOHEADER);
			SendDlgItemMessage(hDlg, IDC_HEADER,CB_SETCURSEL,0,0);

			SendDlgItemMessage(hDlg, IDC_INTERLEAVE,CB_INSERTSTRING,0,(LPARAM)ROM_OPTION_AUTODETECT);
			SendDlgItemMessage(hDlg, IDC_INTERLEAVE,CB_INSERTSTRING,1,(LPARAM)ROM_OPTION_NONINTERLEAVED);
			SendDlgItemMessage(hDlg, IDC_INTERLEAVE,CB_INSERTSTRING,2,(LPARAM)ROM_OPTION_MODE1);
			SendDlgItemMessage(hDlg, IDC_INTERLEAVE,CB_INSERTSTRING,3,(LPARAM)ROM_OPTION_MODE2);
			SendDlgItemMessage(hDlg, IDC_INTERLEAVE,CB_INSERTSTRING,4,(LPARAM)ROM_OPTION_GD24);
			SendDlgItemMessage(hDlg, IDC_INTERLEAVE,CB_SETCURSEL,0,0);

			hIcons=ImageList_Create(16,16,ILC_COLOR24,10,10);

			HANDLE hBitmap;

#define ADD_IMAGE(IDB_NAME) \
			hBitmap=LoadImage(g_hInst, MAKEINTRESOURCE(IDB_NAME), IMAGE_BITMAP, 0,0, LR_DEFAULTCOLOR|LR_CREATEDIBSECTION); \
			ImageList_Add(hIcons, (HBITMAP)hBitmap, NULL); \
			DeleteObject(hBitmap);

			ADD_IMAGE(IDB_HARDDRIVE); // 0
			ADD_IMAGE(IDB_CDDRIVE); // 1
			ADD_IMAGE(IDB_NETDRIVE); // 2
			ADD_IMAGE(IDB_REMOVABLE); // 3
			ADD_IMAGE(IDB_RAMDISK); // 4
			ADD_IMAGE(IDB_UNKNOWN); // 5
			ADD_IMAGE(IDB_OPENFOLDER); // 6
			ADD_IMAGE(IDB_CLOSEDFOLDER); // 7
			ADD_IMAGE(IDB_LOCKEDFOLDER); // 8
			ADD_IMAGE(IDB_HIDDENFOLDER); // 9

			TreeView_SetImageList(dirList, hIcons, TVSIL_NORMAL);

//			DWORD dw;
			TCHAR buffer[MAX_PATH];
			TCHAR blah[MAX_PATH];
			long result=ERROR_SUCCESS/*-1*/;
			HTREEITEM hTreeDrive=NULL;

			TCHAR drive [_MAX_DRIVE + 1];
			lstrcpy (drive,TEXT("C:\\"));


			_tfullpath (buffer, S9xGetDirectoryT(ROM_DIR), MAX_PATH);
			_tsplitpath (buffer, drive, NULL, NULL, NULL);

			DWORD driveMask=GetLogicalDrives();

#ifndef SKIP_FLOPPY
			for (int i=0;i<26;i++)
#else
				for (int i=2;i<26;i++)
#endif
				{
					if(driveMask&(1<<i))
					{
						TCHAR driveName[4];
						driveName[0]='A'+i;
						driveName[1]=':';
						driveName[2]='\\';
						driveName[3]='\0';
						UINT driveType=GetDriveType(driveName);
						driveName[2]='\0';

						TVINSERTSTRUCT tvis;
						memset(&tvis, 0, sizeof(TVINSERTSTRUCT));

						tvis.hParent=NULL;
						tvis.hInsertAfter=TVI_ROOT;
						tvis.item.mask=TVIF_TEXT|TVIF_IMAGE|TVIF_SELECTEDIMAGE;

						switch(driveType)
						{
							case DRIVE_FIXED:     tvis.item.iSelectedImage=tvis.item.iImage=0; break;
							case DRIVE_CDROM:     tvis.item.iSelectedImage=tvis.item.iImage=1; break;
							case DRIVE_REMOTE:    tvis.item.iSelectedImage=tvis.item.iImage=2; break;
							case DRIVE_REMOVABLE: tvis.item.iSelectedImage=tvis.item.iImage=3; break;
							case DRIVE_RAMDISK:   tvis.item.iSelectedImage=tvis.item.iImage=4; break;
							default:              tvis.item.iSelectedImage=tvis.item.iImage=5; break;
						}

						tvis.item.pszText=driveName;

						HTREEITEM hTwee=TreeView_InsertItem(dirList,&tvis);

						if(result==ERROR_SUCCESS && !_tcsnicmp(drive, driveName, 2))
							hTreeDrive=hTwee;

						TCHAR temp[10];
						lstrcpy(temp, driveName);
						lstrcat(temp, TEXT("\\*"));
						bool subdir=false;

						if(driveType==DRIVE_REMOVABLE || driveType == DRIVE_CDROM || driveType == DRIVE_UNKNOWN)
						{
								TV_INSERTSTRUCT tvis;
								memset(&tvis, 0, sizeof(TV_INSERTSTRUCT));
								tvis.hParent=hTwee;
								tvis.hInsertAfter=TVI_SORT;
								TreeView_InsertItem(dirList,&tvis);

						}
						else
						{
							WIN32_FIND_DATA wfd2;
							memset(&wfd2, 0, sizeof(WIN32_FIND_DATA));
							HANDLE hFind2=FindFirstFile(temp,&wfd2);
							do
							{
								if(wfd2.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)
								{
									if(lstrcmp(wfd2.cFileName, TEXT("."))&&lstrcmp(wfd2.cFileName, TEXT("..")))
									{
										subdir=true;
									}
								}
							}
							while(FindNextFile(hFind2, &wfd2)&&!subdir);

							if(subdir)
							{
								TV_INSERTSTRUCT tvis;
								memset(&tvis, 0, sizeof(TV_INSERTSTRUCT));
								tvis.hParent=hTwee;
								tvis.hInsertAfter=TVI_SORT;
								TreeView_InsertItem(dirList,&tvis);
							}
							FindClose(hFind2);
						}
					}
				}

				SendDlgItemMessage(hDlg, IDC_ROM_DIR, WM_SETREDRAW, FALSE, 0);

				if(result==ERROR_SUCCESS)
				{
					HTREEITEM hTreePrev;//,hTreeRoot;
				//	hTreePrev=TreeView_GetRoot(dirList);
				//	hTreeRoot=hTreeDrive;
					hTreePrev=hTreeDrive;
					HTREEITEM hTemp=hTreePrev;
					TCHAR* temp=buffer;
					TCHAR* temp2, * temp3;

					do
					{
						temp2=_tcsstr(temp, TEXT("\\"));
						temp3=_tcsstr(temp, TEXT("/"));
						if(temp3 && temp3 < temp2)
							temp2 = temp3;

						TVITEM tvi;
						memset(&tvi, 0, sizeof(TVITEM));
						tvi.mask=TVIF_TEXT;
						tvi.pszText=blah;
						tvi.cchTextMax=MAX_PATH;
						blah[0]=TEXT('\0');

						if(temp2)
							*temp2=TEXT('\0');

						tvi.hItem=hTemp;
						TreeView_GetItem(dirList, &tvi);

						if(_tcsicmp(blah, temp) != 0)
						{
							do
							{
								tvi.mask=TVIF_TEXT;
								tvi.pszText=blah;
								tvi.cchTextMax=MAX_PATH;
								hTemp=TreeView_GetNextSibling(dirList, hTemp);
								tvi.hItem=hTemp;
								TreeView_GetItem(dirList, &tvi);
							}
							while((hTemp != NULL) && (_tcsicmp(blah, temp) != 0));

							if(hTemp!=NULL)
							{
								hTreePrev=hTemp;

								TreeView_SelectItem(dirList, hTreePrev);
								TreeView_EnsureVisible(dirList, hTreePrev);
								if(temp2)
									TreeView_Expand(dirList, hTreePrev, TVE_EXPAND);

								hTemp=TreeView_GetChild(dirList, hTreePrev);
							}
						}
						else
						{
							TreeView_SelectItem(dirList, hTemp);
							TreeView_EnsureVisible(dirList, hTemp);
							if(temp2)
								TreeView_Expand(dirList, hTemp, TVE_EXPAND);

							hTemp=TreeView_GetChild(dirList, hTemp);
						}
						if(temp2)
							temp=temp2+1;
						else
							temp=NULL;
					}
					while(temp);

					if(Memory.ROMFilename[0]!='\0')
					{
						LVFINDINFO lvfi;
						memset(&lvfi, 0, sizeof(LVFINDINFO));
						Utf8ToWide filename(S9xBasename(Memory.ROMFilename).c_str());
						lvfi.flags = LVFI_STRING;
						lvfi.psz = filename;

						int idx=ListView_FindItem(romList, -1, &lvfi);
						ListView_SetSelectionMark(romList, idx);
						ListView_SetItemState(romList, idx, LVIS_SELECTED|LVIS_FOCUSED,LVIS_FOCUSED|LVIS_SELECTED);
						ListView_EnsureVisible(romList, idx, FALSE);

					}
					SendDlgItemMessage(hDlg, IDC_ROM_DIR, WM_SETREDRAW, TRUE, 0);
				}
				initDone = true;

				ListView_EnsureVisible (romList, (int)SendMessage(romList, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED), FALSE);

				// start up the WM_TIMER event
				nextInvalidatedROM = rdl;
				nextInvalidatedROMCounter = 0;
				SetTimer(hDlg,42,600,NULL);

				WINDOWPLACEMENT wndPlacement = { 0 };
				wndPlacement.length = sizeof(WINDOWPLACEMENT);
				wndPlacement.showCmd = GUI.customRomDlgSettings.window_maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
				wndPlacement.rcNormalPosition = GUI.customRomDlgSettings.window_size;
				SetWindowPlacement(hDlg, &wndPlacement);

				RECT clientRect;
				GetClientRect(hDlg, &clientRect);
				MoveOpenRomWindows(hDlg, clientRect.right, clientRect.bottom);
				MoveSplitterRelativeDirList(hDlg, GUI.customRomDlgSettings.folderPaneWidth - (treeRect.right - treeRect.left));

				return true; //true sets the keyboard focus, in case we need this elsewhere
		}
		case WM_TIMER:
			{
				if(!initDone || !nextInvalidatedROM || !rdl)
					return false;

				// see if current selection needs filling in, and skip to that if so
				int selected = (int)SendMessage(romList, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
				if(selected>=0)
				{
					RomDataList* curr=rdl;
					for(int i=0;i<selected;i++)
						if(curr) curr=curr->next;
					if(curr && !curr->rname)
					{
						nextInvalidatedROM = curr;
						nextInvalidatedROMCounter = selected;
					}
				}

				LVHITTESTINFO lvhi;
				lvhi.flags = LVHT_ONITEM;
				lvhi.iItem = 0;
				lvhi.iSubItem = 0;
				lvhi.pt.x = 0;
				lvhi.pt.y = 0;
				ListView_HitTest(romList, &lvhi);
				int firstVisibleItem = lvhi.iItem+1;
				int lastVisibleItem = firstVisibleItem+20;

				// skip up to 100 things that don't need updating
				bool enteredValid = false;
				if(nextInvalidatedROM->rname || nextInvalidatedROMCounter<firstVisibleItem || nextInvalidatedROMCounter>lastVisibleItem)
				for(int i = 0 ; i < 100 ; i++)
					if(nextInvalidatedROM->rname || (!enteredValid && (nextInvalidatedROMCounter<firstVisibleItem || nextInvalidatedROMCounter>lastVisibleItem)))
					{
						if(!enteredValid && nextInvalidatedROMCounter>=firstVisibleItem && nextInvalidatedROMCounter<lastVisibleItem)
							enteredValid = true;
						nextInvalidatedROM = nextInvalidatedROM->next;
						if(nextInvalidatedROM)
							nextInvalidatedROMCounter++;
						else
						{
							nextInvalidatedROM = rdl;
							nextInvalidatedROMCounter = 0;
						}
					}

				// update 1 item, if it needs updating
				if(!nextInvalidatedROM->rname)
				{
					TCHAR path[MAX_PATH];
					TCHAR buffer[32];
					TCHAR buffer2[32];
					GetPathFromTree(hDlg, IDC_ROM_DIR, path, TreeView_GetSelection(dirList));
					lstrcat(path, TEXT("\\"));
					lstrcat(path, nextInvalidatedROM->fname);
					rominfo(path, buffer, buffer2);
					nextInvalidatedROM->rname=new TCHAR[lstrlen(buffer)+1];
					lstrcpy(nextInvalidatedROM->rname, buffer);
					nextInvalidatedROM->rmbits=new TCHAR[lstrlen(buffer2)+1];
					lstrcpy(nextInvalidatedROM->rmbits, buffer2);

					ListView_RedrawItems(romList,nextInvalidatedROMCounter,nextInvalidatedROMCounter);
				}

				// next timer
				nextInvalidatedROM = nextInvalidatedROM->next;
				if(nextInvalidatedROM)
					nextInvalidatedROMCounter++;
				else
				{
					nextInvalidatedROM = rdl;
					nextInvalidatedROMCounter = 0;
				}
				SetTimer(hDlg,42,600,NULL);
				return true;
			}
	case WM_PAINT:
		{
			PAINTSTRUCT ps;
			BeginPaint (hDlg, &ps);

		EndPaint (hDlg, &ps);
		}
		return true;

	case WM_COMMAND:
		{
			switch(LOWORD(wParam))
			{
			case IDOK:
				{
					LVITEM lvi;
					memset(&lvi, 0, sizeof(LVITEM));
					//get selections
					int list_index = selectionMarkOverride == -1 ? ListView_GetSelectionMark(romList) : selectionMarkOverride;
					if(list_index!=-1 && (int)SendMessage(romList, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED)!=-1)
					{
						rv=1;
						TCHAR temp[MAX_PATH];
						temp[0]='\0';
						lvi.iItem=list_index;
						lvi.mask=LVIF_TEXT;
						lvi.pszText=filename;
						lvi.cchTextMax=MAX_PATH;
						ListView_GetItem(romList, &lvi);

						lstrcpy(temp, filename);

						HTREEITEM hTreeTemp=TreeView_GetSelection(dirList);
						TVITEM tv;
						memset(&tv, 0, sizeof(TVITEM));

						tv.mask=TVIF_HANDLE|TVIF_TEXT;
						tv.hItem=hTreeTemp;
						tv.pszText=temp;
						tv.cchTextMax =MAX_PATH;
						TreeView_GetItem(dirList, &tv);
						_stprintf(temp, TEXT("%s\\%s"), temp, filename);

						lstrcpy(filename, temp);

						while(TreeView_GetParent(dirList, hTreeTemp)!=NULL)
						{
							temp[0]=TEXT('\0');
							hTreeTemp=TreeView_GetParent(dirList, hTreeTemp);
							tv.mask=TVIF_HANDLE|TVIF_TEXT;
							tv.hItem=hTreeTemp;
							tv.pszText=temp;
							tv.cchTextMax =MAX_PATH;
							TreeView_GetItem(dirList, &tv);
							_stprintf(temp, TEXT("%s\\%s"),temp, filename);
							lstrcpy(filename, temp);
						}

						int iTemp=SendDlgItemMessage(hDlg, IDC_MEM_TYPE,CB_GETCURSEL,0,0);

						Settings.ForceHiROM=Settings.ForceLoROM=FALSE;
						if(iTemp==1)
							Settings.ForceHiROM=TRUE;
						else if(iTemp==2)
							Settings.ForceLoROM=TRUE;

						iTemp=SendDlgItemMessage(hDlg, IDC_INTERLEAVE,CB_GETCURSEL,0,0);

						Settings.ForceNotInterleaved=Settings.ForceInterleaved=Settings.ForceInterleaved2=Settings.ForceInterleaveGD24=FALSE;
						if(iTemp==1)
							Settings.ForceNotInterleaved=TRUE;
						else if(iTemp==2)
							Settings.ForceInterleaved=TRUE;
						else if(iTemp==3)
							Settings.ForceInterleaved2=TRUE;
						else if(iTemp==4)
							Settings.ForceInterleaveGD24=TRUE;

						iTemp=SendDlgItemMessage(hDlg, IDC_VIDEO_MODE,CB_GETCURSEL,0,0);

						Settings.ForceNTSC=Settings.ForcePAL=FALSE;
						if(iTemp==1)
							Settings.ForcePAL=TRUE;
						else if(iTemp==2)
							Settings.ForceNTSC=TRUE;


						iTemp=SendDlgItemMessage(hDlg, IDC_HEADER,CB_GETCURSEL,0,0);

						Settings.ForceNoHeader=Settings.ForceHeader=FALSE;
						if(iTemp==1)
							Settings.ForceHeader=TRUE;
						else if(iTemp==2)
							Settings.ForceNoHeader=TRUE;

						lstrcpy(temp, filename);
						int i=lstrlen(temp);
						while(temp[i]!=TEXT('\\') && temp[i]!=TEXT('/'))
						{
							temp[i]=TEXT('\0');
							i--;
						}
						temp[i]=TEXT('\0');

						if(!GUI.LockDirectories)
							absToRel(GUI.RomDir, temp, S9xGetDirectoryT(DEFAULT_DIR));
					}
					else
					{
						return false;
					}
				}
			case IDCANCEL:
				SaveCustomDialogSettings(hDlg);
				EndDialog(hDlg, rv);
				ClearCacheList(rdl);
				rdl=NULL;
				DestroyWindow(hSplit);
				UnregisterClass(TEXT("S9xSplitter"), g_hInst);
				TreeView_DeleteAllItems(dirList);
				ListView_DeleteAllItems(romList);
				return true;
				break;
			default: return false; break;
			}
		}
	case WM_NOTIFY:
		{
			if(lParam == 0)
				return false;
			NMHDR* pNmh=(NMHDR*)lParam;
			static int foundItemOverride = -1;
			switch(pNmh->idFrom)
			{
			case IDC_ROMLIST:
				{
					switch(pNmh->code)
					{
					// allow typing in a ROM filename (or part of it) to jump to it
					// necessary to implement ourselves because Windows doesn't provide
					// this functionality for virtual (owner data) lists such as this
					case LVN_ODFINDITEM:
						{
							LRESULT pResult;

							// pNMHDR has information about the item we should find
							// In pResult we should save which item that should be selected
							NMLVFINDITEM* pFindInfo = (NMLVFINDITEM*)lParam;

							/* pFindInfo->iStart is from which item we should search.
							We search to bottom, and then restart at top and will stop
							at pFindInfo->iStart, unless we find an item that match
							*/

							// Set the default return value to -1
							// That means we didn't find any match.
							pResult = -1;

							//Is search NOT based on string?
							if( (pFindInfo->lvfi.flags & LVFI_STRING) == 0 )
							{
								//This will probably never happend...
								return pResult;
							}

							//This is the string we search for
							LPCTSTR searchstr = pFindInfo->lvfi.psz;

							int startPos = pFindInfo->iStart;
							//Is startPos outside the list (happens if last item is selected)
							if(startPos >= ListView_GetItemCount(romList))
								startPos = 0;

							if(rdl==NULL)
								return pResult;

							RomDataList* curr=rdl;
							for(int i=0;i<startPos;i++)
								curr=curr->next;

							int currentPos=startPos;
							pResult=startPos;

							bool looped = false;

							// perform search
							do
							{
								// does this word begin with all characters in searchstr?
								if( _tcsnicmp(curr->fname, searchstr, lstrlen(searchstr)) == 0)
								{
									// select this item and stop search
									pResult = currentPos;
									break;
								}
								else if( _tcsnicmp(curr->fname, searchstr, lstrlen(searchstr)) > 0)
								{
									if(looped)
									{
										pResult = currentPos;
										break;
									}

									// optimization: the items are ordered alphabetically, so go back to the top since we know it can't be anything further down
									curr=rdl;
									currentPos = 0;
									looped = true;
									continue;
								}

								//Go to next item
								currentPos++;
								curr=curr->next;

								//Need to restart at top?
								if(currentPos >= ListView_GetItemCount(romList))
								{
									currentPos = 0;
									curr = rdl;
								}

							//Stop if back to start
							}while(currentPos != startPos);

							foundItemOverride = pResult;

							// in case previously-selected item is 0
							ListView_SetItemState (romList, 1, LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);

							return pResult; // HACK: for some reason this selects the first item instead of what it's returning... current workaround is to manually re-select this return value upon the next changed event
						}
						break;
					case LVN_ITEMCHANGED:
						{
							// hack - see note directly above
							LPNMLISTVIEW lpnmlv = (LPNMLISTVIEW)lParam;
							if(lpnmlv->uNewState & (LVIS_SELECTED|LVIS_FOCUSED))
							{
								if(foundItemOverride != -1 && lpnmlv->iItem == 0)
								{
									ListView_SetItemState (romList, foundItemOverride, LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
									ListView_EnsureVisible (romList, foundItemOverride, FALSE);
									selectionMarkOverride = foundItemOverride;
									foundItemOverride = -1;
								}
								else
								{
									selectionMarkOverride = lpnmlv->iItem;
								}
							}
						}
						break;
					case LVN_GETDISPINFO:
						{
							if(!initDone)
								return false;
							int i, j;
							RomDataList* curr=rdl;
							if(rdl==NULL)
								return false;
							NMLVDISPINFO * nmlvdi=(NMLVDISPINFO*)lParam;
							j=nmlvdi->item.iItem;
							for(i=0;i<j;i++)
								if(curr) curr=curr->next;
							if(curr==NULL)
								return false;
							//if(curr->rname==NULL && j==(int)SendMessage(romList, LVM_GETNEXTITEM, -1, LVNI_SELECTED))
							//{
							//	TCHAR path[MAX_PATH];
							//	TCHAR buffer[32];
							//	TCHAR buffer2[32];
							//	GetPathFromTree(hDlg, IDC_ROM_DIR, path, TreeView_GetSelection(dirList));
							//	strcat(path, "\\");
							//	strcat(path, curr->fname);
							//	rominfo(path, buffer, buffer2);
							//	curr->rname=new char[strlen(buffer)+1];
							//	strcpy(curr->rname, buffer);
							//	curr->rmbits=new char[strlen(buffer2)+1];
							//	strcpy(curr->rmbits, buffer2);
							//}

							if(nmlvdi->item.iSubItem==0)
							{
								nmlvdi->item.pszText = (TCHAR *)(curr->fname?curr->fname:TEXT(""));
								nmlvdi->item.cchTextMax=MAX_PATH;
							}
							if(nmlvdi->item.iSubItem==1)
							{
								nmlvdi->item.pszText = (TCHAR *)(curr->rname?curr->rname:TEXT(""));
								nmlvdi->item.cchTextMax=24;
							}

							if(nmlvdi->item.iSubItem==2)
							{
								nmlvdi->item.pszText = (TCHAR *)(curr->rmbits?curr->rmbits:TEXT(""));
								nmlvdi->item.cchTextMax=11;
							}
							// nmlvdi->item.mask=LVIF_TEXT; // This is bad as wine relies on this to not change.
						}
						break;
					case NM_DBLCLK:
						{
							PostMessage(hDlg, WM_COMMAND, (WPARAM)(IDOK),(LPARAM)(NULL));
						}
					default:break;
					}
				}
				break;
			case IDC_ROM_DIR:
				{
					switch(pNmh->code)
					{
					case TVN_ITEMEXPANDING:
						{
							TCHAR selected[MAX_PATH];
							NMTREEVIEW* nmTv=(NMTREEVIEW*)lParam;

							while(TreeView_GetChild(dirList,nmTv->itemNew.hItem))
							{
								TreeView_DeleteItem(dirList, TreeView_GetChild(dirList,nmTv->itemNew.hItem));
							}

							if(nmTv->action&TVE_EXPAND)
							{

								GetPathFromTree(hDlg, IDC_ROM_DIR, selected,nmTv->itemNew.hItem);
								ExpandDir(selected, nmTv->itemNew.hItem, hDlg);
							}
							else
							{
								TVITEM tv;
								memset(&tv, 0, sizeof(TVITEM));
								HTREEITEM hTreeTemp=nmTv->itemNew.hItem;

								if(tv.iImage==6)
								{
									tv.mask=TVIF_HANDLE|TVIF_IMAGE;
									tv.hItem=hTreeTemp;
									tv.iImage=7;
									TreeView_SetItem(dirList,&tv);
								}


								TV_INSERTSTRUCT tvis;
								memset(&tvis, 0, sizeof(TV_INSERTSTRUCT));
								tvis.hParent=nmTv->itemNew.hItem;
								tvis.hInsertAfter=TVI_SORT;
								TreeView_InsertItem(dirList,&tvis);

							}
						}
						return false;
						break;
					case TVN_SELCHANGED:
						{
							ListFilesFromFolder(hDlg, &rdl);
							nextInvalidatedROM = rdl;
							nextInvalidatedROMCounter = 0;
						}
					default:return false;
					}
				}
			default:return false;
			}
		}
	default:return false;
	}
	return false;
}

LRESULT CALLBACK DlgChildSplitProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	static bool PaintSpecial;
	static short drag_x;
	short temp_x;
	switch(msg)
	{
	case WM_CREATE:
		return 0;
	case WM_SIZE:
        return 0;
    case WM_PAINT:
		PAINTSTRUCT ps;
		GetUpdateRect (hWnd, &ps.rcPaint, true);
		ps.hdc=GetDC(hWnd);
		ps.fErase=true;
		BeginPaint(hWnd, &ps);
		EndPaint(hWnd, &ps);
		ReleaseDC(hWnd, ps.hdc);
        return 0;
    case WM_LBUTTONDOWN:
		PaintSpecial=true;
		drag_x=GET_X_LPARAM(lParam);
		SetCapture(hWnd);
        return 0;
    case WM_LBUTTONUP:
	{
		PaintSpecial = false;
		temp_x = (GET_X_LPARAM(lParam) - drag_x);
		HWND hDlg = GetParent(hWnd);
		MoveSplitterRelativeDirList(hDlg, temp_x);
		ReleaseCapture();
		return 0;
	}
    case WM_MOUSEMOVE:
	{
		if (wParam & MK_LBUTTON)
		{
			//move paint location
			PaintSpecial = true;
			temp_x = (GET_X_LPARAM(lParam) - drag_x);
			HWND hDlg = GetParent(hWnd);
			MoveSplitterRelativeDirList(hDlg, temp_x);
		}
		return 0;
	}
    case WM_CAPTURECHANGED:
		PaintSpecial=false;
		ReleaseCapture();
		return 0;
    case WM_DESTROY:
        return 0;
	default:return DefWindowProc(hWnd, msg, wParam, lParam);
	}
}




#ifdef NETPLAY_SUPPORT
INT_PTR CALLBACK DlgNetConnect(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
//	HKEY hKey;
	TCHAR defPort[5];
	TCHAR portTemp[5];
	TCHAR temp[100];
//	char temp2[5];
	static TCHAR* hostname;
//	unsigned long cbData;
//	static int i;
	if(Settings.Port==0)
	{
		_itot(1996,defPort,10);
	}
	else
	{
		_itot(Settings.Port,defPort,10);
	}

	WORD chkLength;
//	if(RegCreateKeyEx(HKEY_CURRENT_USER,MY_REG_KEY "\\1.x\\NetPlayServerHistory",0,NULL,REG_OPTION_NON_VOLATILE,KEY_ALL_ACCESS, NULL, &hKey,NULL) == ERROR_SUCCESS){}

	switch (msg)
	{
	case WM_INITDIALOG:
		LocalizeDialog(hDlg);
		WinRefreshDisplay();
		SetWindowText(hDlg,NPCON_TITLE);
		SetDlgItemText(hDlg,IDC_LABEL_SERVERADDY,NPCON_LABEL_SERVERADDY);
		SetDlgItemText(hDlg,IDC_LABEL_PORTNUM,NPCON_LABEL_PORTNUM);
		SetDlgItemText(hDlg,IDC_CLEARHISTORY, NPCON_CLEARHISTORY);
		SetDlgItemText(hDlg,IDOK,BUTTON_OK);
		SetDlgItemText(hDlg,IDCANCEL,BUTTON_CANCEL);
		hostname = (TCHAR *)lParam;
		{
			for(int i=0; i<MAX_RECENT_HOSTS_LIST_SIZE && *GUI.RecentHostNames[i]; i++)
				SendDlgItemMessage(hDlg, IDC_HOSTNAME, CB_INSERTSTRING,i,(LPARAM)GUI.RecentHostNames[i]);
		}

		SendDlgItemMessage(hDlg, IDC_PORTNUMBER, WM_SETTEXT, 0, (LPARAM)defPort);

		SendDlgItemMessage(hDlg, IDC_HOSTNAME, WM_SETTEXT, 0, (LPARAM)NPCON_ENTERHOST);

		return TRUE;

	case WM_COMMAND:
		switch(LOWORD(wParam))
		{
		case IDC_CLEARHISTORY:
			{
				{
					SendDlgItemMessage(hDlg,IDC_HOSTNAME,CB_RESETCONTENT,0,0);
					SendDlgItemMessage(hDlg,IDC_HOSTNAME,CB_INSERTSTRING,0,(LPARAM)GUI.RecentHostNames[0]);
					for(int i=1; i<MAX_RECENT_HOSTS_LIST_SIZE; i++)
						*GUI.RecentHostNames[i] = TEXT('\0');
				}
				break;
			}
		case IDOK:
			{

				chkLength = (WORD) SendDlgItemMessage(hDlg,IDC_PORTNUMBER,EM_LINELENGTH,0,0);
				*((LPWORD)portTemp) = chkLength;
				SendDlgItemMessage(hDlg,IDC_PORTNUMBER,EM_GETLINE,0,(LPARAM)(LPCTSTR)portTemp);

				if(_ttoi(portTemp)>65535||_ttoi(portTemp)<1024)
				{
					MessageBox(hDlg,_L(TEXT("Port Number needs to be between 1024 and 65535")),_L(TEXT("Error")),MB_OK);
					break;
				}
				else
				{
					Settings.Port = _ttoi(portTemp);
				}
				//chkLength = (WORD) SendDlgItemMessage(hDlg,IDC_HOSTNAME,EM_LINELENGTH,0,0);
				//if(chkLength > 0)
				//{
				//SendDlgItemMessage(hDlg,IDC_HOSTNAME,EM_GETLINE,0,(LPARAM)hostname);
				SendDlgItemMessage(hDlg,IDC_HOSTNAME,WM_GETTEXT,100,(LPARAM)temp);
				if(!lstrcmp(temp, NPCON_ENTERHOST))
				{
					MessageBox(hDlg,NPCON_PLEASE_ENTERHOST,_L(TEXT("Error")),MB_OK);
					break;
				}
				lstrcpy(hostname,temp);
				//MessageBox(hDlg,temp,"hola",MB_OK);

				// save hostname in recent list
				{
					int i;
					for(i=0; i<MAX_RECENT_HOSTS_LIST_SIZE; i++)
					{
						if(!*GUI.RecentHostNames[i])
						{
							lstrcpy(GUI.RecentHostNames[i], hostname);
							break;
						}
						else if(!_tcsicmp(GUI.RecentHostNames[i], hostname))
							break;
					}
					if(i == MAX_RECENT_HOSTS_LIST_SIZE)
						lstrcpy(GUI.RecentHostNames[1+(rand()%(MAX_RECENT_HOSTS_LIST_SIZE-1))], hostname);
				}

				unsigned long len;
				len = lstrlen(temp);
				if(len > 0)
				{
					EndDialog(hDlg,1);
					return TRUE;
				}
				else
				{
					EndDialog(hDlg,0);
					return TRUE;
				}

				break;
				//}
			}
		case IDCANCEL:
			{
				EndDialog(hDlg, 0);
				return TRUE;
			}
		default:break;
		}
	}
	return FALSE;
}
#endif

// Game Boy link cable (Emulation > Game Boy Link).
//
// Ticking an item senses the role and, if this instance ends up hosting,
// launches the missing instances with the item already ticked. Same-game
// and other-game differ only in what the new instance loads; the player
// count under "Link Current Game" decides between the direct cable and the
// DMG-07 adapter, which this instance hosts while the launched ones dial
// in as ordinary clients.
enum
{
	GBLINK_OFF  = 0,
	GBLINK_SAME = 1,
	GBLINK_DIFF = 2
};

static int GBLinkMode = GBLINK_OFF;

// Players on the session this instance asked for, or was spawned into
// via the launch switch. Read back by the menu while a session exists.
int GBLinkSessionPlayers = 2;

// Player number of the instance that spawned this one; anchors the
// split-screen-style window placement of a spawned seat.
int GBLinkLauncherIndex = 1;
int GBLinkUserModel     = -1;

// Link Current Game runs its 2-4 players as in-process split screen rather
// than spawned instances. A preference, not a session: it decides what
// the next click of a players item does.
bool GBLinkSplitScreen = false;

// Power-cycle the master when a session starts / ends. Seats always boot fresh.
bool GBLinkResetOnLink   = true;
bool GBLinkResetOnUnlink = true;

// Power On: who switches on first in a 2-player session (0 the seat, 1 the
// master, 2 both together) and how far ahead, in ms (100 / 200 / 500 / 1000).
uint32 GBLinkPowerOnOrder  = 0;
uint32 GBLinkPowerOnLeadMs = 1000;
static const uint32 kGBLinkPowerOnLeads[4] = { 100, 200, 500, 1000 };

int GBLinkPowerOnLeadIndex ()
{
	for (int i = 0; i < 4; i++)
		if (kGBLinkPowerOnLeads[i] == GBLinkPowerOnLeadMs) return i;
	return 3;
}

void GBLinkSetPowerOnLead (int index)
{
	GBLinkPowerOnLeadMs = kGBLinkPowerOnLeads[index & 3];
	GBLinkApplyPowerOn ();
}

void GBLinkApplyPowerOn ()
{
	if (GBLinkPowerOnOrder > 2) GBLinkPowerOnOrder = 0;
	GBLinkPowerOnLeadMs = kGBLinkPowerOnLeads[GBLinkPowerOnLeadIndex ()];
	const int32 cycles = (int32)((int64)GBLinkPowerOnLeadMs * 4194304 / 1000);
	S9xSGBSplitSetHeadStart (GBLinkPowerOnOrder == 2 ? 0 : GBLinkPowerOnOrder == 1 ? -cycles : cycles);
}

// Players 1 and 2 face each other: the GBC port / the cart LED, each on unless unticked.
bool GBLinkInfrared = true;
int GBTvRemoteVendor = -1;	// Input > TV Remote: the maker, -1 put away
bool GBMobileAdapter = false;
bool GBLinkGbKiss   = true;

// Each player's Game Boy Model, indexed by player number. A session opens
// every seat on the console the master loaded; this is how one seat is told
// to be another - a plain Game Boy on the cable of a Super Game Boy session,
// a Color beside a mono one. Set from the player window's right-click menu;
// applied at the next session start.
static uint8 GBSeatModel[SGB_MAX_LINK_PLAYERS + 1];
static bool  GBSeatModelsReady = false;

// The models a player window offers, in menu order. The two plain ones are
// split-engine seats; a Super Game Boy is a whole SNES machine of its own,
// running the real BIOS on its own thread (see GBSeatMachine). SGB1 is shown
// for what it is: a console with no link port, so it cannot be seated.
static const uint8 GBSeatModelChoices[] = {
	SGB_SEAT_MODEL_MASTER, S9X_GBBOOT_GB, S9X_GBBOOT_GBC,
	S9X_GBBOOT_SGB, S9X_GBBOOT_SGB2
};

static bool GBSeatModelIsMachine (unsigned char model)
{
	return model == S9X_GBBOOT_SGB2;
}

// The SGB1 has no link port, so a seat cannot be one - the same rule that
// keeps the master off it for a session.
static bool GBSeatModelBlocked (uint8 model)
{
	return model == S9X_GBBOOT_SGB;
}
static const int GBSeatModelChoiceCount =
	(int)(sizeof(GBSeatModelChoices) / sizeof(GBSeatModelChoices[0]));

static void GBSeatModelsInit ()
{
	if (GBSeatModelsReady) return;
	for (int p = 0; p <= SGB_MAX_LINK_PLAYERS; p++)
		GBSeatModel[p] = SGB_SEAT_MODEL_MASTER;
	GBSeatModelsReady = true;
}

// What the player's menu has ticked, master-follower included.
static unsigned char GBSeatModelPick (int player)
{
	GBSeatModelsInit ();
	if (player < 2 || player > SGB_MAX_LINK_PLAYERS) return SGB_SEAT_MODEL_MASTER;
	return GBSeatModel[player];
}

// The console a seat runs: its window's pick, or for Link Other Game's player 2
// on "Same", the one its own cart resolves to.
static unsigned char GBSeatModelEffective (int player)
{
	const unsigned char pick = GBSeatModelPick (player);
	if (pick != SGB_SEAT_MODEL_MASTER || player != 2 || !GBLinkOtherRom[0]) return pick;
	return GBLinkOtherPolicy[(GBLinkSplitScreen && !Settings.SGB_BIOSModeActive) ? 0 : 1];
}

// Hand the engine the picks. A plain Game Boy or Color is a split-engine
// seat; a Super Game Boy is external - a SNES machine the frontend owns, on
// the cable in its seat's place.
static void GBSeatModelsPushToEngine (int players, unsigned places = 0)
{
	for (int p = 2; p <= SGB_MAX_LINK_PLAYERS; p++)
	{
		const bool  seated  = p <= players && (!places || (places & (1u << p)));
		const uint8 m       = seated ? GBSeatModelEffective (p) : SGB_SEAT_MODEL_MASTER;
		const bool  machine = seated && GBSeatModelIsMachine (m);
		S9xSGBSplitSetSeatExternal (p, machine);
		S9xSGBSplitSetSeatModel (p, machine ? SGB_SEAT_MODEL_MASTER : m);
	}
}

// "Game Boy Color", or the master's console spelled out for the follower.
static const char *GBSeatModelName (uint8 model)
{
	return S9xGBBootPolicyName (model == SGB_SEAT_MODEL_MASTER
		? S9xNormalizeGBBootPolicy (Settings.GBBootPolicy) : model);
}

// One id per player and model, so a pick posted from a player window's
// right-click menu names both.
static bool GBSeatModelFromCommand (int cmd_id, int *player, unsigned char *model)
{
	if (cmd_id < ID_EMULATION_GB_LINK_SEATMODEL0 ||
	    cmd_id > ID_EMULATION_GB_LINK_SEATMODEL_LAST) return false;
	const int n = cmd_id - ID_EMULATION_GB_LINK_SEATMODEL0;
	const int p = 2 + n / GBSeatModelChoiceCount;
	if (p > SGB_MAX_LINK_PLAYERS) return false;
	*player = p;
	*model  = GBSeatModelChoices[n % GBSeatModelChoiceCount];
	return true;
}

// The player's own Game Boy Model list. Built fresh every time so the
// follower entry names the master's current console.
static HMENU WinGBBuildSeatModelMenu (int player)
{
	HMENU menu = CreatePopupMenu ();
	if (!menu) return NULL;

	const uint8 live = GBSeatModelPick (player);
	for (int s = 0; s < GBSeatModelChoiceCount; s++)
	{
		const uint8 m = GBSeatModelChoices[s];
		TCHAR label[160];
		if (m == SGB_SEAT_MODEL_MASTER)
			_sntprintf (label, 160, TEXT("Same as &Master (%s)"),
			            (TCHAR *)_tFromChar (GBSeatModelName (m)));
		else if (m == S9X_GBBOOT_SGB)
			_sntprintf (label, 160, TEXT("%s (no link port)"),
			            (TCHAR *)_tFromChar (GBSeatModelName (m)));
		else
			_sntprintf (label, 160, TEXT("%s"), (TCHAR *)_tFromChar (GBSeatModelName (m)));
		label[159] = TEXT('\0');

		UINT flags = MF_STRING | (m == live ? MF_CHECKED : MF_UNCHECKED);
		if (GBSeatModelBlocked (m)) flags |= MF_GRAYED;
		AppendMenu (menu, flags, ID_EMULATION_GB_LINK_SEATMODEL0 +
		            (player - 2) * GBSeatModelChoiceCount + s, label);
	}
	return menu;
}

// Held by process id rather than a spawn handle, so it means the same
// thing whichever instance started the other. The partner is the other
// half of a direct cable — or, on a spawned instance, the hub host.
DWORD GBLinkPartnerPid = 0;

// The instances a hub host has seated: slot k plays as player k+2. Kept
// across unlink so a re-link finds the same windows instead of piling up
// new ones. Spawning is sequential — the next seat is only brought up
// once the previous one is on the port — so the seat a peer connects
// into always matches the player number it was launched with.
static DWORD GBLinkPeerPids[SGB_MAX_LINK_PLAYERS - 1] = {};
static int   GBLinkSlotsStarted = 0;

static bool GBLinkPidAlive (DWORD pid)
{
	if (!pid) return false;

	HANDLE h = OpenProcess (SYNCHRONIZE, FALSE, pid);
	if (!h) return false;

	const bool alive = WaitForSingleObject (h, 0) == WAIT_TIMEOUT;
	CloseHandle (h);
	return alive;
}

static bool GBLinkPartnerAlive ()
{
	if (!GBLinkPidAlive (GBLinkPartnerPid)) { GBLinkPartnerPid = 0; return false; }
	return true;
}

// Locate the top-level window belonging to a linked instance.
struct GBLinkFindWndCtx
{
	DWORD pid;
	HWND  hwnd;
};

static BOOL CALLBACK GBLinkFindWndByPid (HWND hWnd, LPARAM lParam)
{
	GBLinkFindWndCtx *ctx = (GBLinkFindWndCtx *)lParam;

	DWORD pid = 0;
	GetWindowThreadProcessId (hWnd, &pid);
	if (pid != ctx->pid) return TRUE;

	TCHAR cls[64] = {0};
	if (GetClassName (hWnd, cls, 64) && !lstrcmp (cls, SNES9XW_WNDCLASS))
	{
		ctx->hwnd = hWnd;
		return FALSE;
	}
	return TRUE;
}

static bool GBLinkPostToPid (DWORD pid, UINT msg, WPARAM wParam, LPARAM lParam)
{
	GBLinkFindWndCtx ctx = { pid, NULL };
	EnumWindows (GBLinkFindWndByPid, (LPARAM)&ctx);
	if (!ctx.hwnd) return false;

	PostMessage (ctx.hwnd, msg, wParam, lParam);
	return true;
}

// A ring session gives every seat its own window, so the desktop has to
// hold the whole grid: the shape and the zoom are chosen together, taking
// the largest tiles the work area can take and never going under 1x. Five
// seats therefore get room to grow where a fixed 5-wide row forced them
// to 1x, and fifteen still land on the 5x3 grid of 1x tiles. Four seats
// and under keep the 2x2 quadrants, sized by the user alone (factor 0).
struct GBLinkRingGrid { int cols, rows, factor; };

static GBLinkRingGrid GBLinkRingLayout (int players)
{
	if (players < 2) players = 2;
	if (players <= 4) return { 2, (players + 1) / 2, 0 };

	GBLinkRingGrid best = { 5, (players + 4) / 5, 1 };

	RECT work;
	if (!SystemParametersInfo (SPI_GETWORKAREA, 0, &work, 0))
	{
		work.left  = work.top = 0;
		work.right = GetSystemMetrics (SM_CXSCREEN);
		work.bottom= GetSystemMetrics (SM_CYSCREEN);
	}
	const int availW = work.right - work.left;
	const int availH = work.bottom - work.top;
	const int tileW  = GUI.AspectWidth > 0 ? GUI.AspectWidth : SNES_WIDTH;
	const int tileH  = Settings.ShowOverscan ? SNES_HEIGHT_EXTENDED : SNES_HEIGHT;

	int bestFactor = 0, bestScore = 0;
	for (int cols = 1; cols <= players; cols++)
	{
		const int rows = (players + cols - 1) / cols;
		if (cols * rows - players >= cols) continue;   // a whole empty row

		for (int factor = 4; factor >= 1; factor--)
		{
			RECT m = GetWindowMargins (GUI.hWnd, tileW * factor);
			const int w = tileW * factor + m.left + m.right;
			const int h = tileH * factor + m.top + m.bottom;
			if (cols * w > availW || rows * h > availH) continue;

			// Biggest tiles win. Between equal zooms take the grid shaped
			// most like the desktop — as a percentage, so the screen's own
			// size does not weigh in — nudged away from empty cells.
			const long dev = labs ((long)cols * availH - (long)rows * availW);
			const int score = (int)(100 * dev / ((long)rows * availW)) +
			                  (cols * rows - players) * 8;
			if (factor > bestFactor || (factor == bestFactor && score < bestScore))
			{
				bestFactor = factor;
				bestScore  = score;
				best.cols  = cols;
				best.rows  = rows;
				best.factor= factor;
			}
			break;   // this shape's largest zoom; no smaller one can win
		}
	}
	return best;
}

// A spawned seat parks itself where split screen would draw it: the
// launcher's window is the anchor tile and the player number picks the
// quadrant, so the session comes up as the same 1x2 / 2x2 grid.
static void GBLinkPlacePeerWindow ()
{
	if (!Settings.GBLinkPeerInstance || GUI.FullScreen) return;

	GBLinkFindWndCtx ctx = { GBLinkPartnerPid, NULL };
	EnumWindows (GBLinkFindWndByPid, (LPARAM)&ctx);
	if (!ctx.hwnd) return;

	RECT host;
	if (!GetWindowRect (ctx.hwnd, &host)) return;
	const int w = (int)(host.right - host.left);
	const int h = (int)(host.bottom - host.top);
	if (w <= 0 || h <= 0) return;

	// 2x2 quadrants up to four players; a ring takes the grid its seat
	// count and the desktop agree on, the master anchoring its own tile.
	const int cols   = GBLinkRingLayout (GBLinkSessionPlayers).cols;
	const int me     = (int)Settings.GBLinkPlayerIndex - 1;
	const int anchor = GBLinkLauncherIndex - 1;
	int x = host.left + (me % cols - anchor % cols) * w;
	int y = host.top  + (me / cols - anchor / cols) * h;

	// Pull a tile that ran off the desktop back to the nearest edge.
	const int vx = GetSystemMetrics (SM_XVIRTUALSCREEN);
	const int vy = GetSystemMetrics (SM_YVIRTUALSCREEN);
	const int vr = vx + GetSystemMetrics (SM_CXVIRTUALSCREEN);
	const int vb = vy + GetSystemMetrics (SM_CYVIRTUALSCREEN);
	if (x + w > vr) x = vr - w;
	if (y + h > vb) y = vb - h;
	if (x < vx) x = vx;
	if (y < vy) y = vy;

	if (IsZoomed (GUI.hWnd)) ShowWindow (GUI.hWnd, SW_RESTORE);
	SetWindowPos (GUI.hWnd, NULL, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

// Everyone on the CURRENT session: the hub host fans out to its seats,
// anyone else talks to its partner. Scoped by the session shape, so an
// instance remembered from an earlier session of the other kind never
// hears about pauses or savestates that are not its business.
static int GBLinkKnownPids (DWORD out[SGB_MAX_LINK_PLAYERS])
{
	int n = 0;

	const bool hub_host = !Settings.GBLinkPeerInstance &&
	                      ((GBLinkSessionPlayers > 2 && S9xSGBLinkIsEnabled ()) ||
	                       S9xSGBViewerHostActive ());
	if (hub_host)
	{
		for (int i = 0; i < GBLinkSessionPlayers - 1 && i < SGB_MAX_LINK_PLAYERS - 1; i++)
			if (GBLinkPeerPids[i]) out[n++] = GBLinkPeerPids[i];
		return n;
	}

	if (GBLinkPartnerPid) out[n++] = GBLinkPartnerPid;
	return n;
}

// Close every spawned seat window: switching to split screen replaces
// them with in-process seats. Must run before the disconnect, which is
// what scopes GBLinkKnownPids to the live session.
static void GBLinkCloseInstances ()
{
	DWORD pids[SGB_MAX_LINK_PLAYERS];
	const int n = GBLinkKnownPids (pids);
	for (int i = 0; i < n; i++)
		GBLinkPostToPid (pids[i], WM_CLOSE, 0, 0);
	for (int i = 0; i < SGB_MAX_LINK_PLAYERS - 1; i++) GBLinkPeerPids[i] = 0;
	GBLinkPartnerPid = 0;
}

// The menu's own way out: every player gets up at once.
static void WinGBLinkUnlink ()
{
	if (Settings.GBLinkPeerInstance) return;

	const bool other = GBLinkOtherRom[0] != 0;
	if (S9xSGBSplitActive ())
	{
		// Every player gets up. Mid-game their Game Boys play on as ghosts,
		// and the master with them, until the game lets go of the link.
		if (!other && !GBLinkResetOnUnlink)
		{
			for (int p = S9xSGBSplitPlayers (); p >= 2; p--)
				if (S9xSGBSplitSeatPresent (p)) WinGBSeatGetUp (p);
			if (S9xSGBSplitGhosts ())
			{
				S9xSetInfoString ("Link cable: disconnected");
				return;
			}
		}
		WinStopGBSplit ();
	}
	else if (S9xSGBLinkIsEnabled ())
	{
		GBLinkCloseInstances ();
		S9xSGBLinkDisconnect ();
		GBLinkMode = GBLINK_OFF;
		GBLinkSyncResponsiveSettings ();
		S9xSetInfoString ("Link cable: disconnected");
	}
	else
		return;   // nothing live to leave
	if (other || !GBLinkResetOnUnlink) return;   // the master's own game plays on where it was

	// The master is alone again with a game that was mid-link. Hard, for
	// the reason the session started hard: a warm reset landing mid-boot
	// strands the game with a dead link engine.
	PostMessage (GUI.hWnd, WM_COMMAND, MAKEWPARAM (ID_EMULATION_HARD_RESET, 0), 0);
}

// A master swapping its cartridge ends the whole session, spawned seats
// and all - the same teardown as its disconnect click.
static void WinGBLinkMasterUnplug ()
{
	if (Settings.GBLinkPeerInstance) return;
	if (S9xSGBViewerHostActive ()) { WinStopGBSplit (); return; }
	if (!S9xSGBLinkIsEnabled ()) return;
	GBLinkCloseInstances ();
	S9xSGBLinkDisconnect ();
	GBLinkMode = GBLINK_OFF;
	GBLinkSyncResponsiveSettings ();
	S9xSetInfoString ("Link cable: disconnected");
}

// A paused instance stops answering the cable, and the other games read
// that as unplugged and drop to their title screens -- so the session
// holds together. Called from S9xSetPause/S9xClearPause to catch every
// source, including the modal menu loop, which never returns to the main
// loop.
void GBLinkMirrorPause ()
{
	static bool mirrored = false;

	if (!S9xSGBLinkIsConnected ()) { mirrored = false; return; }

	// Our own pause only: mirroring the peer's would hold both forever.
	// PAUSE_EXIT is a dying instance's last act — its clear never runs,
	// so mirroring it would leave the session paused with no unpauser.
	const bool paused = (Settings.ForcedPause & ~(PAUSE_LINK_PEER | PAUSE_EXIT)) != 0;
	if (paused == mirrored) return;

	mirrored = paused;
	GBLinkPostToPartner (WM_GBLINK_PAUSE, (WPARAM)(paused ? 1 : 0),
	                     (LPARAM)GetCurrentProcessId ());
}

bool GBLinkPostToPartner (UINT msg, WPARAM wParam, LPARAM lParam, DWORD exceptPid)
{
	DWORD pids[SGB_MAX_LINK_PLAYERS];
	const int n = GBLinkKnownPids (pids);

	bool any = false;
	for (int i = 0; i < n; i++)
	{
		if (pids[i] == exceptPid) continue;
		if (GBLinkPostToPid (pids[i], msg, wParam, lParam)) any = true;
	}
	return any;
}

// Launch one instance, or ask a surviving one to re-tick its item so a
// re-link reuses that window instead of piling up a new one each time.
// The switch carries our pid and index, the launched side's index, the
// session's player count and our Game Boy Model, so the pairing is known
// from both ends and the seat boots on the console the master picked.
static DWORD GBLinkLaunchInstance (DWORD reusePid, int mode, int playerIndex, int players)
{
	const int model = S9xNormalizeGBBootPolicy (Settings.GBBootPolicy);

	if (GBLinkPidAlive (reusePid))
	{
		// Connect senses the role: our port is up, so it dials in — and
		// being idempotent, it cannot unplug an instance already linked.
		// lParam rides our Game Boy Model + 1 so a window sitting on
		// another console reboots onto ours first.
		if (GBLinkPostToPid (reusePid, WM_COMMAND,
		                     MAKEWPARAM (ID_EMULATION_GB_LINK_CONNECT, 0),
		                     (LPARAM)(model + 1)))
			return reusePid;
	}

	TCHAR exe[MAX_PATH];
	if (!GetModuleFileName (NULL, exe, MAX_PATH)) return 0;

	// Same-game mode passes our ROM as a positional argument so the new
	// instance loads it through the normal path.
	TCHAR cmd[MAX_PATH * 3];
	if (mode == GBLINK_SAME && Settings.GBRomPath[0])
		_sntprintf (cmd, MAX_PATH * 3, TEXT("\"%s\" %s=%lu,%d,%d,%d,%d \"%s\""), exe, GBLINK_PEER_SWITCH,
		            (unsigned long)GetCurrentProcessId (), (int)Settings.GBLinkPlayerIndex,
		            playerIndex, players, model, (TCHAR *)_tFromChar (Settings.GBRomPath));
	else
		_sntprintf (cmd, MAX_PATH * 3, TEXT("\"%s\" %s=%lu,%d,%d,%d,%d"), exe, GBLINK_PEER_SWITCH,
		            (unsigned long)GetCurrentProcessId (), (int)Settings.GBLinkPlayerIndex,
		            playerIndex, players, model);
	cmd[MAX_PATH * 3 - 1] = TEXT('\0');

	STARTUPINFO si;
	PROCESS_INFORMATION pi;
	ZeroMemory (&si, sizeof si);
	ZeroMemory (&pi, sizeof pi);
	si.cb = sizeof si;

	if (!CreateProcess (NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
		return 0;

	CloseHandle (pi.hThread);
	CloseHandle (pi.hProcess);
	return pi.dwProcessId;
}

// Whichever instance ends up hosting a direct cable brings the other one
// up, so the same single click works from either window.
static void GBLinkBringUpPartner (int mode)
{
	const DWORD pid = GBLinkLaunchInstance (GBLinkPartnerAlive () ? GBLinkPartnerPid : 0,
	                                        mode,
	                                        Settings.GBLinkPlayerIndex == 1 ? 2 : 1, 2);
	if (!pid)
	{
		S9xSetInfoString ("Link cable: could not launch the second instance");
		return;
	}
	GBLinkPartnerPid = pid;
}

// A hub host brings its seats up one at a time from the main loop, where
// arrivals are seen: the next instance is only launched once the previous
// one is on the port, so seat order — the player number — always matches
// launch order.
static void GBLinkPumpSpawns ()
{
	if (Settings.GBLinkPeerInstance) return;
	if (GBLinkSessionPlayers <= 2 || GBLinkMode != GBLINK_SAME) return;
	if (!S9xSGBLinkIsEnabled ()) return;

	const int want = GBLinkSessionPlayers - 1;
	if (GBLinkSlotsStarted >= want) return;

	// The next seat waits for the attached count to catch up; an instance
	// that died on the way up parks the sequence rather than respawning
	// every frame.
	if (S9xSGBLinkPlayerCount () - 1 < GBLinkSlotsStarted) return;

	const int   slot = GBLinkSlotsStarted;
	const DWORD pid  = GBLinkLaunchInstance (GBLinkPeerPids[slot], GBLINK_SAME,
	                                         slot + 2, GBLinkSessionPlayers);
	if (!pid)
	{
		S9xSetInfoString ("Link cable: could not launch the next instance");
		GBLinkSlotsStarted = want;   // give up rather than retry forever
		return;
	}
	GBLinkPeerPids[slot] = pid;
	++GBLinkSlotsStarted;
}

// A hub whose instances were all closed is over: untick the item and hand
// the user's settings back rather than hosting an empty port forever. An
// instance that merely unlinked keeps the session — its window is still
// there to re-tick — so only dead processes count.
static void GBLinkAutoCloseAbandonedHub ()
{
	// A spawned companion closing its window is the exit from the link
	// setup; a mere unlink keeps the master listening for a reconnect.
	static bool had_partner = false;

	if (Settings.GBLinkPeerInstance) return;
	if (GBLinkMode == GBLINK_OFF || !S9xSGBLinkIsEnabled ())
	{
		had_partner = false;
		return;
	}
	if (S9xSGBLinkPlayerCount () > 1) return;   // someone is still linked

	if (GBLinkSessionPlayers > 2 && GBLinkMode == GBLINK_SAME)
	{
		if (GBLinkSlotsStarted == 0) return;    // nothing brought up yet
		for (int i = 0; i < GBLinkSessionPlayers - 1 && i < 3; i++)
			if (GBLinkPidAlive (GBLinkPeerPids[i])) return;
	}
	else
	{
		// A hand-launched instance leaves no pid and never triggers this.
		if (GBLinkPartnerAlive ()) { had_partner = true; return; }
		if (!had_partner) return;
	}

	had_partner = false;
	S9xSGBLinkDisconnect ();
	GBLinkMode = GBLINK_OFF;
	GBLinkSyncResponsiveSettings ();
	S9xSetInfoString ("Link cable: all instances closed - disconnected");
}

// The last instance standing drops back to its title screen: its game
// was linked and is now alone mid-session, and a lone racer waiting on
// dead cars reads as a freeze. Runs before the hub auto-close so the
// fold cannot mask the transition.
static void GBLinkResetWhenLeftAlone ()
{
	static bool had_company = false;

	bool company = false;
	if (GBLinkMode != GBLINK_OFF)
	{
		if (!Settings.GBLinkPeerInstance &&
		    (GBLinkSessionPlayers > 2 || S9xSGBViewerHostActive ()))
		{
			for (int i = 0; i < GBLinkSessionPlayers - 1 && i < SGB_MAX_LINK_PLAYERS - 1; i++)
				if (GBLinkPidAlive (GBLinkPeerPids[i])) { company = true; break; }
		}
		else
			company = GBLinkPartnerAlive ();
	}

	// Only a companion process dying counts: a manual unlink clears the
	// mode first and must leave the game exactly where it is.
	if (had_company && !company && GBLinkMode != GBLINK_OFF &&
	    (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive))
		PostMessage (GUI.hWnd, WM_COMMAND, MAKEWPARAM (ID_EMULATION_SOFT_RESET, 0), 0);

	had_company = company;
}

// A linked instance must keep running and reading input while unfocused,
// or the other game reads the quiet cable as unplugged. Forced for the
// session only; the stash holds the user's values for unlink and the file.
static bool GBLinkSettingsForced      = false;
static bool GBLinkUserInactivePause   = false;
static bool GBLinkUserBackgroundInput = false;

bool GBLinkGetUserResponsiveSettings (bool *inactivePause, bool *backgroundInput)
{
	if (!GBLinkSettingsForced) return false;
	*inactivePause   = GBLinkUserInactivePause;
	*backgroundInput = GBLinkUserBackgroundInput;
	return true;
}

void GBLinkSyncResponsiveSettings ()
{
	// One keyboard, one joypad slot per player: a session reads input
	// with or without focus, exactly like the socket instances always
	// did - so every window plays without ever being clicked.
	const bool session = S9xSGBLinkIsEnabled () ||
	                     S9xSGBViewerHostActive () || S9xSGBViewerClientActive ();
	S9xSGBViewerSetBackgroundInput (session ? true : GUI.BackgroundInput);

	// Sessions also need an unfocused master running: a paused master
	// would pause every seat, an unfocused viewer would freeze.
	if (session)
	{
		if (!GBLinkSettingsForced)
		{
			GBLinkSettingsForced      = true;
			GBLinkUserInactivePause   = GUI.InactivePause;
			GBLinkUserBackgroundInput = GUI.BackgroundInput;
		}

		// Re-asserted every pass, so a mid-session menu toggle cannot stick.
		GUI.InactivePause   = false;
		GUI.BackgroundInput = true;
		if (!GUI.hHotkeyTimer)
			GUI.hHotkeyTimer = timeSetEvent (32, 0, (LPTIMECALLBACK)HotkeyTimer, 0, TIME_PERIODIC);

		// The spawned instance can link while already sitting unfocused.
		if (Settings.ForcedPause & PAUSE_INACTIVE_WINDOW)
			S9xClearPause (PAUSE_INACTIVE_WINDOW);
	}
	else if (GBLinkSettingsForced)
	{
		GBLinkSettingsForced = false;
		GUI.InactivePause    = GBLinkUserInactivePause;
		GUI.BackgroundInput  = GBLinkUserBackgroundInput;

		// Unfocused at unlink: land in the state the setting would have made.
		if (GUI.InactivePause && GUI.hWnd != GetForegroundWindow ())
			S9xSetPause (PAUSE_INACTIVE_WINDOW);
	}
}

static void WinStartGBLink (int mode, int players)
{
	char err[192];
	err[0] = '\0';

	// A spawned instance always dials in as a plain client, whatever size
	// the session is; only the original instance can host the hub.
	const int link_players = Settings.GBLinkPeerInstance ? 2 : players;

	// Adapter-only games (F-1 Race) never link on a bare 2-player cable:
	// their session hosts the DMG-07 even with a single seat.
	const bool force_adapter = !Settings.GBLinkPeerInstance && mode == GBLINK_SAME &&
	                           link_players == 2 && S9xSGBCartNeedsDmg07 ();

	const int role = S9xSGBLinkAutoStart (err, sizeof(err), link_players, force_adapter,
	                                      Settings.GBLinkPeerInstance);
	if (role == S9X_GBLINK_NONE)
	{
		MessageBox (GUI.hWnd,
		            _tFromChar (err[0] ? err : "Could not open the link cable socket."),
		            TEXT("Game Boy Link"), MB_OK | MB_ICONERROR);
		return;
	}

	GBLinkMode           = mode;
	GBLinkSessionPlayers = players;
	GBLinkSlotsStarted   = 0;
	GBLinkSyncResponsiveSettings ();

	// Same-game sessions power-cycle into the session like consoles
	// switched on together - a HARD reset, because a soft one landing
	// mid-boot leaves the game's RAM half-initialized and its link
	// engine dead (Death Track's seats went white on exactly that). An
	// other-game link joins wherever each game already is.
	if (mode == GBLINK_SAME && GBLinkResetOnLink &&
	    (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive))
		PostMessage (GUI.hWnd, WM_COMMAND, MAKEWPARAM (ID_EMULATION_HARD_RESET, 0), 0);

	if (role == S9X_GBLINK_SERVER)
	{
		if (players <= 2)
		{
			GBLinkBringUpPartner (mode);
			S9xSetInfoString ("Link cable: waiting for the second instance");
		}
		// A hub's instances come up one at a time from the main loop, so
		// seat order stays deterministic; the OSD counts the arrivals.
	}
	else
	{
		char status[256];
		S9xSGBLinkGetStatusText (status, sizeof(status));
		S9xSetInfoString (status);
	}
}

// A Current Game table with a player at it besides the master.
static bool GBTableSeated ()
{
	return S9xSGBSplitActive () && !GBLinkOtherRom[0] && S9xSGBSplitPresentPlayers () >= 2;
}

// Who sits at the table now (bit p = player p), so a restart keeps every
// player in their place, and the highest place: the table's size.
static unsigned GBTablePlaces ()
{
	unsigned places = 0;
	for (int p = 2; p <= SGB_MAX_LINK_PLAYERS; p++)
		if (S9xSGBSplitSeatPresent (p)) places |= 1u << p;
	return places;
}

static int GBTableTop (unsigned places)
{
	int top = 1;
	for (int p = 2; p <= SGB_MAX_LINK_PLAYERS; p++)
		if (places & (1u << p)) top = p;
	return top;
}

// All the link items land here; clicking any while linked unplugs, and
// the next click starts the newly picked session size. places: who sits at
// a new Current Game table (bit p = player p), 0 = players 2..players.
void WinToggleGBLink (int mode, int players, unsigned places)
{
	// A viewer window has no session shape of its own to change.
	if (S9xSGBViewerClientActive ())
	{
		S9xSetInfoString ("This window is a player's screen - close it to leave the session");
		return;
	}

	// A spawned instance keeps the session size it was launched into, so
	// a rejoin request cannot turn it into a competing host.
	if (Settings.GBLinkPeerInstance) players = GBLinkSessionPlayers;

	// Clicking the live shape disconnects; any other shape switches to it.
	if (S9xSGBSplitActive ())
	{
		const int  live = GBLinkOtherRom[0] ? GBLINK_DIFF : GBLINK_SAME;
		const bool same = (mode == live &&
		                   (live == GBLINK_DIFF || players == S9xSGBSplitPresentPlayers ()));
		// Another player count for the same game seats players at the
		// table or takes them away; the rest play on.
		if (!same && mode == GBLINK_SAME && live == GBLINK_SAME && !Settings.GBLinkPeerInstance)
		{
			WinGBTableResize (players);
			return;
		}
		// Unticking the live count: every player gets up, as Unlink.
		if (same && live == GBLINK_SAME && !Settings.GBLinkPeerInstance)
		{
			WinGBLinkUnlink ();
			return;
		}
		WinStopGBSplit ();
		if (same || Settings.GBLinkPeerInstance)
		{
			// Unticking the live shape ends the session outright — no new
			// one follows it — so the master is suddenly alone with a game
			// that was mid-link. Restart it rather than leave it waiting on
			// seats that no longer exist. Hard, for the reason the session
			// started hard: a warm reset landing mid-boot strands the game
			// with a dead link engine.
			// Another game plays on where it was.
			if (!Settings.GBLinkPeerInstance && live == GBLINK_SAME && GBLinkResetOnUnlink)
				PostMessage (GUI.hWnd, WM_COMMAND,
				             MAKEWPARAM (ID_EMULATION_HARD_RESET, 0), 0);
			return;
		}
	}
	else if (S9xSGBLinkIsEnabled ())
	{
		// The tick follows the instances actually present, so the
		// disconnect click is matched against that same count.
		const int live_mode = WinGetGBLinkMode ();
		int live = WinGetGBLinkPlayers ();
		if (live_mode == GBLINK_SAME && live > 2)
			live = WinGetGBLinkLivePlayers ();
		const bool same = (mode == live_mode && players == live);

		// Any click ends the session and its spawned seats with it; a
		// switch then brings up a fresh set for the new shape, the same
		// way split screen rebuilds its seats.
		if (!Settings.GBLinkPeerInstance)
			GBLinkCloseInstances ();

		// Closing the socket is what unlinks the peers. Their menu ticks
		// clear by themselves, because the check state is read back from
		// the link.
		S9xSGBLinkDisconnect ();
		GBLinkMode = GBLINK_OFF;
		GBLinkSyncResponsiveSettings ();
		S9xSetInfoString ("Link cable: disconnected");
		if (same || Settings.GBLinkPeerInstance) return;
	}

	// Both flags needed: the BIOS path leaves SuperGameBoy FALSE, and BIOS
	// mode is the default. A spawned instance is exempt — it links before
	// its ROM is picked, exactly as it does at startup.
	if (!Settings.GBLinkPeerInstance &&
	    !Settings.SuperGameBoy && !Settings.SGB_BIOSModeActive)
	{
		S9xSetInfoString ("Link cable: load a Game Boy game first");
		return;
	}

	if (Settings.SGB_BIOSModeActive && Settings.GameBoyRunMode == 1)
	{
		S9xSetInfoString ("Link cable: the Super Game Boy (SGB1) has no link port - pick Super Game Boy 2 in Emulation > Game Boy Model");
		return;
	}
	if (GBLinkBlockedBySgbc ())
	{
		S9xSetInfoString ("Link cable: not available under Super Game Boy Color yet - pick another Game Boy Model");
		return;
	}

	// Every Current Game session runs on the split engine — the one
	// architecture that cannot desync. Split checked = one shared window
	// (BIOS-less only), unchecked = a viewer window per player; in BIOS
	// mode the seats slave to the SNES-driven GB clock. Link Other Game
	// is a seat too, on the cart picked for it; only a spawned peer
	// instance still rides sockets.
	if (mode == GBLINK_SAME && !Settings.GBLinkPeerInstance)
	{
		// Faceball's ring sessions share the window too: past four seats
		// the blit drops to half-resolution tiles (5-wide grid) to fit
		// the SNES-sized surface.
		if (GBLinkSplitScreen && !Settings.SGB_BIOSModeActive)
			WinStartGBSplit (players, places);
		else
			WinStartGBViewerSession (players, places);
		return;
	}
	if (mode == GBLINK_DIFF && !Settings.GBLinkPeerInstance)
	{
		WinStartGBOtherGame (NULL);
		return;
	}

	WinStartGBLink (mode, players);
}

// A preference when idle; on a live same-game session it restarts the
// session in the other flavor, same seat count.
void WinToggleGBLinkSplit ()
{
	if (S9xSGBViewerClientActive ()) return;
	if (S9xSGBSplitActive ())
	{
		// One shared window needs the BIOS-less core; don't fold a live
		// BIOS-mode viewer session into a dead end.
		if (Settings.SGB_BIOSModeActive)
		{
			S9xSetInfoString ("Split screen needs a plain Game Boy - pick Game Boy or Game Boy Color in Emulation > Game Boy Model");
			return;
		}
		// Restart the live session in the other flavor, the players at the
		// table now in their places: viewer windows fold into one shared
		// window and vice versa.
		const unsigned places   = GBTablePlaces ();
		const bool     to_split = S9xSGBViewerHostActive ();
		TCHAR other[_MAX_PATH];
		_tcscpy (other, GBLinkOtherRom);
		WinStopGBSplit ();
		GBLinkSplitScreen = to_split;
		if (other[0])    WinStartGBOtherGame (other);
		else if (places) WinToggleGBLink (GBLINK_SAME, GBTableTop (places), places);
	}
	else if (S9xSGBLinkIsEnabled () && !Settings.GBLinkPeerInstance &&
	         WinGetGBLinkMode () == GBLINK_SAME)
	{
		int players = WinGetGBLinkPlayers ();
		if (players > 2) players = WinGetGBLinkLivePlayers ();
		GBLinkCloseInstances ();
		S9xSGBLinkDisconnect ();
		GBLinkMode = GBLINK_OFF;
		GBLinkSyncResponsiveSettings ();
		GBLinkSplitScreen = true;
		WinToggleGBLink (GBLINK_SAME, players);
	}
	else if (!S9xSGBLinkIsEnabled ())
		GBLinkSplitScreen = !GBLinkSplitScreen;
}

// Hotkey face of the link menu, same gating: the opposite family blocks
// mid-session, and a spawned seat never chooses the shape. what = 2..4
// toggles that Current Game player, 0 Other Game, -1 split toggle, -2 end
// the session.
void WinGBLinkHotkey (int what)
{
	const int  live      = WinGetGBLinkMode ();
	const bool same_live = S9xSGBSplitActive () || live == GBLINK_SAME;
	const bool diff_live = live == GBLINK_DIFF;

	switch (what)
	{
		case 2: case 3: case 4:
			if (Settings.GBLinkPeerInstance) return;
			if (diff_live)
			{
				S9xSetInfoString ("Link cable: end the Other Game session first");
				return;
			}
			WinGBLinkPlayerItem (what);
			return;

		case 0:
			if (Settings.GBLinkPeerInstance) return;
			if (same_live)
			{
				S9xSetInfoString ("Link cable: end the Current Game session first");
				return;
			}
			WinToggleGBLink (GBLINK_DIFF, 2);
			return;

		case -1:
		{
			// Mirror the menu, which hides/greys the Split Screen item in
			// exactly these states.
			if (Settings.GBLinkPeerInstance) return;
			if (diff_live)
			{
				S9xSetInfoString ("Link cable: end the Other Game session first");
				return;
			}
			if (!Settings.SuperGameBoy && !Settings.SGB_BIOSModeActive)
			{
				S9xSetInfoString ("Link cable: load a Game Boy game first");
				return;
			}
			if (Settings.SGB_BIOSModeActive)
			{
				S9xSetInfoString ("Split screen needs a plain Game Boy - pick Game Boy or Game Boy Color in Emulation > Game Boy Model");
				return;
			}
			const bool was = GBLinkSplitScreen;
			WinToggleGBLinkSplit ();
			if (GBLinkSplitScreen != was &&
			    !S9xSGBSplitActive () && !S9xSGBLinkIsEnabled ())
				S9xSetInfoString (GBLinkSplitScreen
				                  ? "Split screen: on for the next Current Game session"
				                  : "Split screen: off for the next Current Game session");
			return;
		}

		case -2:
			if (S9xSGBViewerClientActive ())
			{
				// A viewer's exit is its window: the master folds the
				// session once every player window is gone.
				PostMessage (GUI.hWnd, WM_CLOSE, 0, 0);
				return;
			}
			if (S9xSGBSplitActive ())
			{
				WinStopGBSplit ();
				return;
			}
			if (!S9xSGBLinkIsEnabled ()) return;
			if (Settings.GBLinkPeerInstance)
			{
				S9xSGBLinkDisconnect ();
				GBLinkMode = GBLINK_OFF;
				GBLinkSyncResponsiveSettings ();
				S9xSetInfoString ("Link cable: disconnected");
				return;
			}
			WinGBLinkMasterUnplug ();
			return;
	}
}

// One window carries every seat, so the grid needs room of its own: a
// fifteen-player session composes 800x432 of native tiles, which a window
// sized for a 256-wide SNES frame shrinks to a third. Size the client to
// the tiles at the zoom the window was already running, stepping the
// factor down until the desktop can hold it.
static void WinSizeWindowForSplit ()
{
	if (GUI.FullScreen || GUI.EmulatedFullscreen || IsZoomed (GUI.hWnd)) return;

	const int tilesW = S9xSGBSplitScreenWidth ();
	const int tilesH = S9xSGBSplitScreenHeight ();
	if (tilesW <= 0 || tilesH <= 0) return;

	RECT wr, client, work;
	if (!GetWindowRect (GUI.hWnd, &wr) || !GetClientRect (GUI.hWnd, &client)) return;
	if (!SystemParametersInfo (SPI_GETWORKAREA, 0, &work, 0))
	{
		work.left  = work.top = 0;
		work.right = GetSystemMetrics (SM_CXSCREEN);
		work.bottom = GetSystemMetrics (SM_CYSCREEN);
	}

	const int aspectW = GUI.AspectWidth > 0 ? GUI.AspectWidth : SNES_WIDTH;
	int factor = ((int)client.right + aspectW / 2) / aspectW;
	int winW, winH;
	for (;;)
	{
		if (factor < 1) factor = 1;
		RECT m = GetWindowMargins (GUI.hWnd, tilesW * factor);
		winW = tilesW * factor + m.left + m.right;
		winH = tilesH * factor + m.top + m.bottom;
		if (factor == 1 ||
		    (winW <= work.right - work.left && winH <= work.bottom - work.top))
			break;
		--factor;
	}

	GBLinkPreRingW = (int)(wr.right - wr.left);
	GBLinkPreRingH = (int)(wr.bottom - wr.top);

	// Grow in place, but not off the desktop.
	int x = wr.left, y = wr.top;
	if (x + winW > work.right)  x = work.right - winW;
	if (y + winH > work.bottom) y = work.bottom - winH;
	if (x < work.left) x = work.left;
	if (y < work.top)  y = work.top;
	SetWindowPos (GUI.hWnd, NULL, x, y, winW, winH, SWP_NOZORDER);
}

// Every spawned seat parks itself at the master's size, so the master's
// shape sets the whole ring: take the zoom the layout allows and sit where
// the grid lands on the desktop. Remembered for teardown, as before.
static void WinSizeWindowForRing (int players)
{
	if (GUI.FullScreen || GUI.EmulatedFullscreen || IsZoomed (GUI.hWnd)) return;

	const GBLinkRingGrid grid = GBLinkRingLayout (players);
	if (grid.factor <= 0) return;   // four seats and under keep the user's size

	RECT wr, work;
	if (!GetWindowRect (GUI.hWnd, &wr)) return;
	if (!SystemParametersInfo (SPI_GETWORKAREA, 0, &work, 0))
	{
		work.left  = work.top = 0;
		work.right = GetSystemMetrics (SM_CXSCREEN);
		work.bottom= GetSystemMetrics (SM_CYSCREEN);
	}

	const int tileW = GUI.AspectWidth > 0 ? GUI.AspectWidth : SNES_WIDTH;
	const int tileH = Settings.ShowOverscan ? SNES_HEIGHT_EXTENDED : SNES_HEIGHT;
	RECT m = GetWindowMargins (GUI.hWnd, tileW * grid.factor);
	const int w = tileW * grid.factor + m.left + m.right;
	const int h = tileH * grid.factor + m.top + m.bottom;

	GBLinkPreRingW = (int)(wr.right - wr.left);
	GBLinkPreRingH = (int)(wr.bottom - wr.top);

	// The seats fan out from this tile, so place the grid, not the window.
	const int anchor = GBLinkLauncherIndex - 1;
	int gx = (int)wr.left - (anchor % grid.cols) * w;
	int gy = (int)wr.top  - (anchor / grid.cols) * h;
	if (gx + grid.cols * w > work.right)  gx = work.right  - grid.cols * w;
	if (gy + grid.rows * h > work.bottom) gy = work.bottom - grid.rows * h;
	if (gx < work.left) gx = work.left;
	if (gy < work.top)  gy = work.top;

	SetWindowPos (GUI.hWnd, NULL, gx + (anchor % grid.cols) * w,
	              gy + (anchor / grid.cols) * h, w, h, SWP_NOZORDER);
}

// ------------------------------------------------------------- seats ----
// Every seat already emulates inside this process, so its window lives here
// too rather than in a spawned copy of the exe: fifteen players is one
// process instead of fifteen, with no CreateProcess burst for a security
// filter to walk.
//
// The drawing runs on its own thread. The seats used to render inside their
// own processes, on other cores; folding them into the emulation thread put
// ~560us of blitting onto a frame that had only ~90us of slack, which is
// what pushed a 60fps session to 58.4 and set the sound-sync pacer
// oscillating. The emulation thread now only stages a copy — the same cost
// the shared-memory push used to be — and the render thread owns the
// windows, so their messages never block emulation either.
#define GBSEAT_WNDCLASS TEXT("Snes9xGBSeat")

static HWND GBSeatWnd[SGB_MAX_LINK_PLAYERS - 1] = {};
static int  GBSeatCount = 0;
static unsigned GBSeatPlaces = 0;   // whose windows open at the start (bit p); 0 = all

// A seat the user closed. Read by the emulation thread to skip its staging,
// written by the render thread that owns the window.
static volatile LONG GBSeatAlive[SGB_MAX_LINK_PLAYERS - 1] = {};

// Seats still showing, master included — what the menu ticks against.
int WinGBSeatLivePlayers ()
{
	if (GBSeatCount <= 0) return 0;
	int live = 1;
	for (int k = 0; k < GBSeatCount; k++) if (GBSeatAlive[k]) ++live;
	return live;
}

// Worked out on the main thread while GUI.hWnd is safe to read, then handed
// to the render thread that creates the windows.
// w/h space the grid (the master's tile); sw/sh size a seat so its client
// matches the master's. They differ by the menu, which the master carries
// and the seats do not — and which grows taller as the window narrows.
static struct { int cols, x, y, w, h, sw, sh; } GBSeatGeom;

#define GBSEAT_STYLE (WS_OVERLAPPEDWINDOW & ~WS_MAXIMIZEBOX)
// A normal caption, not WS_EX_TOOLWINDOW: the tool caption crams its close
// button against the frame. The cost is a taskbar button per seat, which is
// what the spawned windows had anyway.
#define GBSEAT_EXSTYLE (0)

// One staged frame: written by the emulation thread, read by the render
// thread. The busy flag is the entire handshake — staging is skipped while
// a render is still in flight, so a slow frame re-shows the previous one
// rather than tearing or stalling the emulator.
// SNES-sized: a Super Game Boy seat stages its whole frame here, bezel and
// all; every other seat uses the 160x144 corner of it.
static uint16 GBSeatStage[SGB_MAX_LINK_PLAYERS - 1][SNES_WIDTH * SNES_HEIGHT];
static uint16 GBSeatStageBorder[SNES_WIDTH * SNES_HEIGHT];
static bool   GBSeatStageBordered = false;
// This seat drew its own bezel, so its stage is a whole frame rather than a
// screen to drop into the master's pane.
static bool   GBSeatStageOwnBorder[SGB_MAX_LINK_PLAYERS - 1] = {};
// This seat is a plain Game Boy / Color of its own inside a Super Game Boy
// session: a bare 160x144 screen, never the master's SGB frame.
static bool   GBSeatStagePlain[SGB_MAX_LINK_PLAYERS - 1] = {};
// False while a seat has no frame of its own (master mid-boot): its window
// then keeps the master's pane, so both play the same boot sequence.
static bool   GBSeatStageOwn[SGB_MAX_LINK_PLAYERS - 1] = {};
static volatile LONG GBSeatBusy = 0;

static HANDLE        GBSeatEvent  = NULL;
static HANDLE        GBSeatThread = NULL;
static volatile LONG GBSeatQuit   = 0;
// Which table the seat windows are at; every session start is a new one.
static volatile LONG GBSeatTable  = 0;
// Thread messages to the render thread: open or close seat wParam's window.
#define GBSEAT_TM_OPEN  (WM_APP + 10)
#define GBSEAT_TM_CLOSE (WM_APP + 11)
#define GBSEAT_TM_RETITLE (WM_APP + 12)
// Each seat's Game Boy is on the live cable: set by the master thread, read by the titles.
static volatile LONG GBSeatOnCable[SGB_MAX_LINK_PLAYERS - 1];

// Render thread only, from here down.
static HDC     GBSeatMemDC   = NULL;
static HBITMAP GBSeatDibBmp  = NULL;
static HGDIOBJ GBSeatDibPrev = NULL;
static DWORD  *GBSeatBits    = nullptr;
static DWORD  *GBSeatLut     = nullptr;

static void GBSeatSurfaceFree ()
{
	if (GBSeatMemDC)
	{
		SelectObject (GBSeatMemDC, GBSeatDibPrev);
		DeleteDC (GBSeatMemDC);
		GBSeatMemDC = NULL;
	}
	if (GBSeatDibBmp) { DeleteObject (GBSeatDibBmp); GBSeatDibBmp = NULL; }
	delete[] GBSeatLut;
	GBSeatLut  = nullptr;
	GBSeatBits = nullptr;
}

// Handing GDI the emulator's 16-bit pixels makes it convert every pixel of
// every window in software — a five-bit green at shift 6 matches no fast
// path. Through a table into the desktop's own 32-bit layout each seat's
// blit is a straight copy.
static bool GBSeatSurfaceReady ()
{
	if (GBSeatMemDC && GBSeatBits && GBSeatLut) return true;
	GBSeatSurfaceFree ();

	const bool g6 = (GUI.GreenShift == 5);   // six-bit green only in 565
	GBSeatLut = new DWORD[65536];
	for (int v = 0; v < 65536; v++)
	{
		const int r  = (v >> GUI.RedShift)  & 0x1F;
		const int b  = (v >> GUI.BlueShift) & 0x1F;
		const int g  = g6 ? ((v >> 5) & 0x3F) : ((v >> GUI.GreenShift) & 0x1F);
		const int g8 = g6 ? ((g << 2) | (g >> 4)) : ((g << 3) | (g >> 2));
		GBSeatLut[v] = ((DWORD)((r << 3) | (r >> 2)) << 16) |
		               ((DWORD)g8 << 8) | (DWORD)((b << 3) | (b >> 2));
	}

	BITMAPINFO bi;
	ZeroMemory (&bi, sizeof bi);
	bi.bmiHeader.biSize        = sizeof (BITMAPINFOHEADER);
	bi.bmiHeader.biWidth       = SNES_WIDTH;
	bi.bmiHeader.biHeight      = -SNES_HEIGHT;   // top-down
	bi.bmiHeader.biPlanes      = 1;
	bi.bmiHeader.biBitCount    = 32;
	bi.bmiHeader.biCompression = BI_RGB;

	HDC screen = GetDC (NULL);
	GBSeatMemDC = CreateCompatibleDC (screen);
	ReleaseDC (NULL, screen);
	if (!GBSeatMemDC) { GBSeatSurfaceFree (); return false; }

	GBSeatDibBmp = CreateDIBSection (GBSeatMemDC, &bi, DIB_RGB_COLORS,
	                                 (void **)&GBSeatBits, NULL, 0);
	if (!GBSeatDibBmp || !GBSeatBits) { GBSeatSurfaceFree (); return false; }
	GBSeatDibPrev = SelectObject (GBSeatMemDC, GBSeatDibBmp);
	return true;
}

static void GBSeatConvert (const uint16 *src, int srcPitch, int x, int y, int w, int h)
{
	for (int r = 0; r < h; r++)
	{
		const uint16 *s = src + r * srcPitch;
		DWORD        *d = GBSeatBits + (y + r) * SNES_WIDTH + x;
		for (int c = 0; c < w; c++) d[c] = GBSeatLut[s[c]];
	}
}

static void GBSeatPresent (HWND hWnd, int sw, int sh)
{
	RECT rc;
	if (!GetClientRect (hWnd, &rc) || rc.right <= 0 || rc.bottom <= 0) return;

	HDC dc = GetDC (hWnd);
	if (!dc) return;
	if (rc.right == sw && rc.bottom == sh)
		BitBlt (dc, 0, 0, sw, sh, GBSeatMemDC, 0, 0, SRCCOPY);
	else
	{
		// The master's picture geometry, gaps included: a seat follows the
		// same display settings (stretch, aspect, integer scaling) or its
		// picture comes out taller than the master's at the same size.
		const RECT dst = CalculateDisplayRect (sw, sh, rc.right, rc.bottom);
		HBRUSH black = (HBRUSH)GetStockObject (BLACK_BRUSH);
		RECT gap;
		if (dst.top > 0)
		{ gap = { 0, 0, rc.right, dst.top }; FillRect (dc, &gap, black); }
		if (dst.bottom < rc.bottom)
		{ gap = { 0, dst.bottom, rc.right, rc.bottom }; FillRect (dc, &gap, black); }
		if (dst.left > 0)
		{ gap = { 0, dst.top, dst.left, dst.bottom }; FillRect (dc, &gap, black); }
		if (dst.right < rc.right)
		{ gap = { dst.right, dst.top, rc.right, dst.bottom }; FillRect (dc, &gap, black); }
		SetStretchBltMode (dc, COLORONCOLOR);
		StretchBlt (dc, dst.left, dst.top, dst.right - dst.left,
		            dst.bottom - dst.top, GBSeatMemDC, 0, 0, sw, sh, SRCCOPY);
	}
	ReleaseDC (hWnd, dc);
}

// The SGB border is one plane shared by every seat and each seat's screen
// lands in the same pane inside it, so the border is converted once and a
// seat redoes only its own pane.
static void GBSeatRenderStaged ()
{
	if (!GBSeatSurfaceReady ()) return;

	// The DIB is shared, so a seat that painted its own bezel over it means
	// the master's plane has to be laid down again for the next seat using it.
	bool dib_has_master = false;
	if (GBSeatStageBordered)
	{
		GBSeatConvert (GBSeatStageBorder, SNES_WIDTH, 0, 0, SNES_WIDTH, SNES_HEIGHT);
		dib_has_master = true;
	}

	for (int k = 0; k < GBSeatCount; k++)
	{
		HWND hWnd = GBSeatWnd[k];
		if (!hWnd || !IsWindowVisible (hWnd) || IsIconic (hWnd)) continue;

		// A Super Game Boy seat is a console of its own: its bezel around its
		// screen, whatever the master is showing.
		if (GBSeatStageOwnBorder[k])
		{
			GBSeatConvert (GBSeatStage[k], SNES_WIDTH, 0, 0, SNES_WIDTH, SNES_HEIGHT);
			GBSeatPresent (hWnd, SNES_WIDTH, SNES_HEIGHT);
			dib_has_master = false;
			continue;
		}

		// A plain console of its own: its bare screen, and nothing of the
		// master's frame, even in a BIOS-mode session.
		if (GBSeatStagePlain[k])
		{
			if (!GBSeatStageOwn[k]) continue;   // no frame yet: leave the window be
			GBSeatConvert (GBSeatStage[k], SGB_GB_SCREEN_W, 0, 0,
			               SGB_GB_SCREEN_W, SGB_GB_SCREEN_H);
			GBSeatPresent (hWnd, SGB_GB_SCREEN_W, SGB_GB_SCREEN_H);
			dib_has_master = false;
			continue;
		}

		if (GBSeatStageBordered)
		{
			if (!dib_has_master)
			{
				GBSeatConvert (GBSeatStageBorder, SNES_WIDTH, 0, 0,
				               SNES_WIDTH, SNES_HEIGHT);
				dib_has_master = true;
			}
			// The DIB is shared across seats: a seat without its own frame
			// restores the master's pane over the previous seat's. Row 39,
			// not 40: the PPU skips line 0, so the whole picture — pane
			// included — sits one line high in the rendered frame.
			if (GBSeatStageOwn[k])
				GBSeatConvert (GBSeatStage[k], SGB_GB_SCREEN_W, 48, 39,
				               SGB_GB_SCREEN_W, SGB_GB_SCREEN_H);
			else
				GBSeatConvert (GBSeatStageBorder + 39 * SNES_WIDTH + 48,
				               SNES_WIDTH, 48, 39,
				               SGB_GB_SCREEN_W, SGB_GB_SCREEN_H);
			GBSeatPresent (hWnd, SNES_WIDTH, SNES_HEIGHT);
		}
		else
		{
			GBSeatConvert (GBSeatStage[k], SGB_GB_SCREEN_W, 0, 0,
			               SGB_GB_SCREEN_W, SGB_GB_SCREEN_H);
			GBSeatPresent (hWnd, SGB_GB_SCREEN_W, SGB_GB_SCREEN_H);
		}
	}
}

static LRESULT CALLBACK GBSeatWndProc (HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
		case WM_ERASEBKGND:
			return 1;   // the blit covers every pixel; erasing only flickers

		// Nothing is drawn here: the next staged frame lands within a frame
		// time and repaints it, which keeps the staging buffer single-reader.
		case WM_PAINT:
		{
			PAINTSTRUCT ps;
			BeginPaint (hWnd, &ps);
			EndPaint (hWnd, &ps);
			return 0;
		}

		// This player's Game Boy Model. Tracked on this thread because it
		// owns the window; acting on the pick is the master's job.
		case WM_CONTEXTMENU:
		{
			const int k = (int)GetWindowLongPtr (hWnd, GWLP_USERDATA);
			if (k < 0 || k >= SGB_MAX_LINK_PLAYERS - 1) return 0;

			POINT pt = { (short)LOWORD (lParam), (short)HIWORD (lParam) };
			if (pt.x == -1 && pt.y == -1)   // the menu key, not the mouse
			{
				RECT rc;
				GetWindowRect (hWnd, &rc);
				pt.x = rc.left + 16;
				pt.y = rc.top  + 16;
			}

			HMENU menu = WinGBBuildSeatModelMenu (k + 2);
			if (!menu) return 0;
			// This player's link, without getting up: off the cable and infrared, or back.
			if (S9xSGBSplitSeatPresent (k + 2))
			{
				const bool linked = S9xSGBSplitSeatLinked (k + 2);
				int others = 0;   // linked players besides this one and the master
				for (int p = 2; p <= S9xSGBSplitPlayers (); p++)
					if (p != k + 2 && S9xSGBSplitSeatLinked (p)) others++;
				AppendMenu (menu, MF_SEPARATOR, 0, NULL);
				AppendMenu (menu, MF_STRING, ID_EMULATION_GB_SEAT_LINK0 + k + 2,
				            linked ? TEXT("Unlink") : TEXT("Relink"));
				AppendMenu (menu, MF_STRING | (others || !linked ? 0 : MF_GRAYED),
				            ID_EMULATION_GB_SEAT_ONLY0 + k + 2, TEXT("Unlink All Except Me"));
				AppendMenu (menu, MF_STRING | (S9xSGBSplitUnlinkedSeats () ? 0 : MF_GRAYED),
				            ID_EMULATION_GB_SEAT_RELINK_ALL, TEXT("Relink All"));
				// This player's Game Boy alone, in any bank and slot, as File >
				// Save / Load Game Position offers them for the master.
				const int slots = NUM_SAVE_BANKS * SAVE_SLOTS_PER_BANK;
				HMENU save_menu = CreatePopupMenu (), load_menu = CreatePopupMenu ();
				for (int b = 0; b < NUM_SAVE_BANKS; b++)
				{
					HMENU bank_save = CreatePopupMenu (), bank_load = CreatePopupMenu ();
					TCHAR item[16];
					for (int s = 0; s < SAVE_SLOTS_PER_BANK; s++)
					{
						const int slot = b * SAVE_SLOTS_PER_BANK + s;
						_stprintf (item, TEXT("Slot #&%d"), s);
						AppendMenu (bank_save, MF_STRING, ID_EMULATION_GB_SEAT_SLOT0 + slot, item);
						AppendMenu (bank_load, MF_STRING, ID_EMULATION_GB_SEAT_SLOT0 + slots + slot, item);
					}
					_stprintf (item, TEXT("Bank #&%d"), b);
					AppendMenu (save_menu, MF_POPUP, (UINT_PTR)bank_save, item);
					AppendMenu (load_menu, MF_POPUP, (UINT_PTR)bank_load, item);
				}
				AppendMenu (menu, MF_SEPARATOR, 0, NULL);
				AppendMenu (menu, MF_POPUP, (UINT_PTR)save_menu, TEXT("Save State"));
				AppendMenu (menu, MF_POPUP, (UINT_PTR)load_menu, TEXT("Load State"));
				// This player's console alone: power-cycled, and the master's cheats on it.
				AppendMenu (menu, MF_SEPARATOR, 0, NULL);
				AppendMenu (menu, MF_STRING, ID_EMULATION_GB_SEAT_RESET0 + k + 2, TEXT("Reset"));
				AppendMenu (menu, MF_STRING | (S9xSGBSplitSeatCheats (k + 2) ? MF_CHECKED : 0) |
				            (S9xSGBSplitSeatCanCheat (k + 2) ? 0 : MF_GRAYED),
				            ID_EMULATION_GB_SEAT_CHEATS0 + k + 2, TEXT("Apply Cheats"));
			}
			AppendMenu (menu, MF_SEPARATOR, 0, NULL);
			AppendMenu (menu, MF_STRING, ID_SAVESCREENSHOT_CLIPBOARD, TEXT("Copy Screenshot to Clipboard"));
			SetForegroundWindow (hWnd);
			const int cmd = (int)TrackPopupMenu (menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
			                                     pt.x, pt.y, 0, hWnd, NULL);
			DestroyMenu (menu);
			// A slot item becomes this player's Save / Load State with the slot in lParam.
			const int slots = NUM_SAVE_BANKS * SAVE_SLOTS_PER_BANK;
			if (cmd >= ID_EMULATION_GB_SEAT_SLOT0 && cmd < ID_EMULATION_GB_SEAT_SLOT0 + 2 * slots)
			{
				const int  n    = cmd - ID_EMULATION_GB_SEAT_SLOT0;
				const UINT base = n < slots ? ID_EMULATION_GB_SEAT_SAVE0 : ID_EMULATION_GB_SEAT_LOAD0;
				PostMessage (GUI.hWnd, WM_COMMAND, MAKEWPARAM (base + k + 2, 0), (LPARAM)(n % slots));
				return 0;
			}
			// The copy names this player in lParam; the master's thread takes it at the frame's end.
			if (cmd) PostMessage (GUI.hWnd, WM_COMMAND, MAKEWPARAM (cmd, 0),
			                      cmd == ID_SAVESCREENSHOT_CLIPBOARD ? (LPARAM)(k + 2) : 0);
			return 0;
		}

		// Closing a seat's window takes that player away from the table: the
		// master removes the seat (WinGBTableLeave), the rest playing on, and
		// the last one leaving ends the session. The table is the master's,
		// so that is posted rather than done from this thread.
		case WM_CLOSE:
		{
			const int k = (int)GetWindowLongPtr (hWnd, GWLP_USERDATA);
			if (k >= 0 && k < SGB_MAX_LINK_PLAYERS - 1)
			{
				InterlockedExchange (&GBSeatAlive[k], 0);
				GBSeatWnd[k] = NULL;
				PostMessage (GUI.hWnd, WM_GBSEAT_LEFT, (WPARAM)(k + 2), (LPARAM)GBSeatTable);
			}
			DestroyWindow (hWnd);
			return 0;
		}
	}
	return DefWindowProc (hWnd, msg, wParam, lParam);
}

// Seat k's title: its player, console (or Other Game) and whether it is linked.
static void GBSeatWindowTitle (int k, TCHAR *title, int cap)
{
	uint8 pick = S9xSGBSplitGetSeatModel (k + 2);
	if (GBSeatModelIsMachine (GBSeatModelEffective (k + 2))) pick = GBSeatModelEffective (k + 2);
	const TCHAR *tag = S9xSGBSplitSeatPresent (k + 2) && !S9xSGBSplitSeatLinked (k + 2) ? TEXT(" (unlinked)")
	                 : GBSeatOnCable[k]                                                ? TEXT(" (linked)")
	                                                                                   : TEXT("");
	if (k == 0 && GBLinkOtherRom[0])
	{
		TCHAR game[_MAX_FNAME];
		_tsplitpath (GBLinkOtherRom, NULL, NULL, game, NULL);
		_sntprintf (title, cap, TEXT("Player 2 - %s (%s)%s"), game,
		            (TCHAR *)_tFromChar (GBSeatModelName (pick)), tag);
	}
	else if (pick == SGB_SEAT_MODEL_MASTER)
		_sntprintf (title, cap, TEXT("Player %d%s"), k + 2, tag);
	else
		_sntprintf (title, cap, TEXT("Player %d - %s%s"), k + 2,
		            (TCHAR *)_tFromChar (GBSeatModelName (pick)), tag);
	title[cap - 1] = TEXT('\0');
}

// Created on the render thread so their messages are serviced there, and
// unowned: an owned window across threads couples the two input queues,
// which is the coupling this thread exists to avoid.
// Seat k's window, in its place on the grid; false when it cannot be made.
static bool GBSeatWindowOpen (int k)
{
	if (k < 0 || k >= SGB_MAX_LINK_PLAYERS - 1 || GBSeatWnd[k]) return GBSeatWnd[k] != NULL;

	const int vx = GetSystemMetrics (SM_XVIRTUALSCREEN);
	const int vy = GetSystemMetrics (SM_YVIRTUALSCREEN);
	const int vr = vx + GetSystemMetrics (SM_CXVIRTUALSCREEN);
	const int vb = vy + GetSystemMetrics (SM_CYVIRTUALSCREEN);
	// The grid steps by the master's tile; each seat is sized to its own.
	const int w  = GBSeatGeom.w,  h  = GBSeatGeom.h;
	const int sw = GBSeatGeom.sw, sh = GBSeatGeom.sh;

	// Sit on the bottom of the tile, not the top: the master is taller
	// only by the menu above its picture, so equal bottoms put every
	// seat's picture on the master's line.
	const int me = k + 1;   // the master holds tile 0
	int x = GBSeatGeom.x + (me % GBSeatGeom.cols) * w;
	int y = GBSeatGeom.y + (me / GBSeatGeom.cols) * h + (h - sh);
	if (x + sw > vr) x = vr - sw;
	if (y + sh > vb) y = vb - sh;
	if (x < vx) x = vx;
	if (y < vy) y = vy;

	TCHAR title[128];
	GBSeatWindowTitle (k, title, 128);

	HWND hWnd = CreateWindowEx (GBSEAT_EXSTYLE, GBSEAT_WNDCLASS, title,
	                            GBSEAT_STYLE,
	                            x, y, sw, sh, NULL, NULL, g_hInst, NULL);
	if (!hWnd) return false;
	SetWindowLongPtr (hWnd, GWLP_USERDATA, (LONG_PTR)k);
	ShowWindow (hWnd, SW_SHOWNOACTIVATE);
	GBSeatWnd[k] = hWnd;
	InterlockedExchange (&GBSeatAlive[k], 1);
	return true;
}

// Every seat's window at the session's start.
static void GBSeatWindowsOpen ()
{
	static bool registered = false;
	if (!registered)
	{
		WNDCLASS wc;
		ZeroMemory (&wc, sizeof wc);
		wc.lpfnWndProc   = GBSeatWndProc;
		wc.hInstance     = g_hInst;
		wc.hCursor       = LoadCursor (NULL, IDC_ARROW);
		wc.hbrBackground = (HBRUSH)GetStockObject (BLACK_BRUSH);
		wc.lpszClassName = GBSEAT_WNDCLASS;
		wc.hIcon         = LoadIcon (g_hInst, MAKEINTRESOURCE (IDI_ICON1));
		if (!RegisterClass (&wc)) return;
		registered = true;
	}

	for (int k = 0; k < GBSeatCount; k++)
	{
		if (GBSeatPlaces && !(GBSeatPlaces & (1u << (k + 2)))) continue;   // nobody sits there
		if (!GBSeatWindowOpen (k)) { GBSeatCount = k; break; }
	}
}

// Seat k's window goes without a WM_CLOSE: the master took the seat away.
static void GBSeatWindowShut (int k)
{
	if (k < 0 || k >= SGB_MAX_LINK_PLAYERS - 1) return;
	InterlockedExchange (&GBSeatAlive[k], 0);
	if (GBSeatWnd[k]) { DestroyWindow (GBSeatWnd[k]); GBSeatWnd[k] = NULL; }
}

static void GBSeatWindowsClose ()
{
	for (int k = 0; k < SGB_MAX_LINK_PLAYERS - 1; k++)
	{
		InterlockedExchange (&GBSeatAlive[k], 0);
		if (GBSeatWnd[k]) { DestroyWindow (GBSeatWnd[k]); GBSeatWnd[k] = NULL; }
	}
	GBSeatSurfaceFree ();
}

static DWORD WINAPI GBSeatThreadProc (LPVOID)
{
	GBSeatWindowsOpen ();

	while (!GBSeatQuit)
	{
		const DWORD r = MsgWaitForMultipleObjects (1, &GBSeatEvent, FALSE,
		                                           INFINITE, QS_ALLINPUT);
		if (GBSeatQuit) break;

		if (r == WAIT_OBJECT_0)
		{
			GBSeatRenderStaged ();
			InterlockedExchange (&GBSeatBusy, 0);   // staging may resume
		}

		MSG msg;
		while (PeekMessage (&msg, NULL, 0, 0, PM_REMOVE))
		{
			// The master seating a player or taking one away.
			if (!msg.hwnd && msg.message == GBSEAT_TM_OPEN)  { GBSeatWindowOpen ((int)msg.wParam); continue; }
			if (!msg.hwnd && msg.message == GBSEAT_TM_CLOSE) { GBSeatWindowShut ((int)msg.wParam); continue; }
			if (!msg.hwnd && msg.message == GBSEAT_TM_RETITLE)
			{
				const int k = (int)msg.wParam;
				if (k >= 0 && k < SGB_MAX_LINK_PLAYERS - 1 && GBSeatWnd[k])
				{
					TCHAR title[128];
					GBSeatWindowTitle (k, title, 128);
					SetWindowText (GBSeatWnd[k], title);
				}
				continue;
			}
			TranslateMessage (&msg);
			DispatchMessage (&msg);
		}
	}

	GBSeatWindowsClose ();
	return 0;
}

// Master thread, once a frame: a seat whose Game Boy went on or off the cable is retitled.
static void GBSeatsWatchCable ()
{
	if (!GBSeatThread) return;
	for (int k = 0; k < SGB_MAX_LINK_PLAYERS - 1; k++)
	{
		const LONG on = S9xSGBSplitSeatOnCable (k + 2) ? 1 : 0;
		if (InterlockedExchange (&GBSeatOnCable[k], on) != on)
			PostThreadMessage (GetThreadId (GBSeatThread), GBSEAT_TM_RETITLE, (WPARAM)k, 0);
	}
}

// Master thread: have the render thread open or close a player's window.
static void GBSeatWindowPost (UINT what, int player)
{
	GBSeatsWatchCable ();   // paused too: the title it may build reads the cable as it is now
	if (GBSeatThread && player >= 2 && player <= SGB_MAX_LINK_PLAYERS)
		PostThreadMessage (GetThreadId (GBSeatThread), what, (WPARAM)(player - 2), 0);
}

// A Super Game Boy seat is a SNES of its own. Every piece of machine state is
// S9X_MACHINE (per-thread), so a thread that runs Memory.Init, LoadROM and
// S9xMainLoop IS a second SNES: it boots the real SGB BIOS and the game on
// it, its Game Boy is its own SGB::Instance(), its SPC runs unheard. The
// master hands it exactly one frame per turn and waits, so only one machine
// is ever inside a frame - which is what makes the cable's cross-thread
// pointers and the shared Settings swap safe.
//
// Known limit: a frame per turn is a whole frame the other Game Boys sit
// parked for. Byte-and-retry link protocols ride that out; the sub-frame
// ones (the DMG-07 hub, Faceball's ring) want a finer turn, which is the
// follow-up.
struct GBSeatMachine
{
	HANDLE         thread, go, done;
	volatile LONG  quit, reset;
	int            player;
	uint8          policy;
	bool           ready, failed;
	SMachineState  state;
	uint16         frame[SNES_WIDTH * SNES_HEIGHT];
	bool           frame_valid;
	// Its Game Boy, reported by the machine; put on the cable by the master
	// thread, whose SGB::Instance() is the master's when the cable rewires.
	SGB::Emulator *core;
	bool           on_cable;
	// The cart, captured on the master thread; and how far bring-up got.
	char           rom[_MAX_PATH + 1];
	const char    *stage;
	bool           reported;
	// Where this machine's SNES must run to on its next turn, in its own
	// scanlines: base at bring-up plus the master's Game Boy cycles so far,
	// converted. And the last frame it copied out, so a slice that crosses a
	// frame end stages it.
	int64          base_lines, gb_total, target;
	int            pay;          // this yield's Game Boy dose
	uint32         frames_seen;
};
static GBSeatMachine GBSeatMachines[SGB_MAX_LINK_PLAYERS - 1] = {};
thread_local bool S9xMachineIsSeat = false;

static GBSeatMachine *GBSeatMachineFor (int player)
{
	const int k = player - 2;
	if (k < 0 || k >= SGB_MAX_LINK_PLAYERS - 1) return NULL;
	return GBSeatMachines[k].thread ? &GBSeatMachines[k] : NULL;
}

// Written by the machine on its turn, read by the emulation thread on the
// master's - never at the same time.
static bool GBSeatMachineCopyFrame (int player, uint16 *dest)
{
	GBSeatMachine *m = GBSeatMachineFor (player);
	if (!m || !m->frame_valid) return false;
	memcpy (dest, m->frame, sizeof m->frame);
	return true;
}

static DWORD WINAPI GBSeatMachineThread (LPVOID arg)
{
	GBSeatMachine *m = (GBSeatMachine *)arg;
	S9xMachineIsSeat = true;   // this thread's frame hooks are no-ops

	while (WaitForSingleObject (m->go, INFINITE) == WAIT_OBJECT_0 && !m->quit)
	{
		if (!m->ready && !m->failed)
		{
			// First turn: bring this SNES up and load the game through the
			// same path the master used, onto the console this seat picked.
			// Its SPC must run - the BIOS waits on the upload handshake -
			// but nothing it makes is heard.
			S9xSGBSetSeatMachine (true);   // its tick drives only its own Game Boy
			S9xAPUSetMachineSilent (true);
			CPU.Flags = 0;
			Settings.GBBootPolicy = m->policy;
			bool ok = true;
			if (ok) { m->stage = "sound chip";  ok = S9xInitAPU () && S9xInitSound (0); }
			if (ok) { m->stage = "memory";      ok = Memory.Init () != FALSE; }
			if (ok) { m->stage = "graphics";    ok = S9xGraphicsInit () != FALSE; }
			if (ok) { m->stage = "loading";     ok = m->rom[0] && Memory.LoadROM (m->rom); }
			if (ok) { m->stage = "Super Game Boy BIOS";
			          ok = Settings.SGB_BIOSModeActive != FALSE; }   // no BIOS = not an SGB
			if (!ok)
			{
				m->failed = true;
				SetEvent (m->done);
				continue;
			}
			m->stage = "running";
			S9xMachineCapture (&m->state);
			m->core = &SGB::Instance ();   // this thread's: the seat's own Game Boy
			S9xReset ();
			m->base_lines  = S9xSGBMachineLines ();
			m->gb_total    = 0;
			m->target      = m->base_lines;
			m->frames_seen = IPPU.TotalEmulatedFrames;
			m->ready = true;
		}
		else if (m->ready)
		{
			S9xMachineApply (&m->state);
			if (InterlockedExchange (&m->reset, 0)) S9xReset ();

			// This player's pad, on this SNES's first controller port: the
			// BIOS reads it there and hands it to the Game Boy, exactly as
			// the real console does.
			const uint16 saved = MovieGetJoypad (0);
			// A ghost's player got up: nobody holds its pad.
			MovieSetJoypad (0, S9xSGBSplitSeatGhost (m->player) ? 0 : MovieGetJoypad (m->player - 1));

			// Run until this machine's SNES reaches the slice target, in its
			// scanlines - the one clock that ticks while its BIOS holds the
			// Game Boy in reset for the splash. S9xMainLoop returns there,
			// and at frame ends, so loop; a frame end inside the slice stages
			// the picture.
			S9xSGBMachineRunUntilLines (m->target);
			for (int guard = 0; guard < 8 && S9xSGBMachineLines () < m->target; guard++)
			{
				S9xMainLoop ();
				if (IPPU.TotalEmulatedFrames != m->frames_seen && GFX.Screen)
				{
					m->frames_seen = IPPU.TotalEmulatedFrames;
					const int pitch = (int)GFX.RealPPL;
					for (int y = 0; y < SNES_HEIGHT; y++)
						memcpy (m->frame + y * SNES_WIDTH, GFX.Screen + y * pitch,
						        SNES_WIDTH * sizeof (uint16));
					m->frame_valid = true;
				}
			}
			S9xSGBMachineRunUntilLines (0);
			S9xSGBMachinePayGb (m->pay);   // its Game Boy, in the cable's dose

			MovieSetJoypad (0, saved);
			S9xMachineCapture (&m->state);
		}
		SetEvent (m->done);
	}

	// This machine's own state goes with its thread; the master took its
	// Game Boy off the cable before asking it to quit.
	if (m->ready)
	{
		Memory.Deinit ();
		S9xGraphicsDeinit ();
		S9xDeinitAPU ();
	}
	SetEvent (m->done);
	return 0;
}

// Wait for a seat's turn to end while still servicing cross-thread SENT
// messages: a plain wait cannot, so any window touched from the seat thread
// would deadlock both. Posted messages stay queued for the main loop.
static bool GBSeatMachineWaitDone (HANDLE done, DWORD budget)
{
	const DWORD start = GetTickCount ();
	for (;;)
	{
		const DWORD spent = GetTickCount () - start;
		if (spent >= budget) return false;
		const DWORD r = MsgWaitForMultipleObjects (1, &done, FALSE, budget - spent,
		                                           QS_SENDMESSAGE);
		if (r == WAIT_OBJECT_0) return true;
		if (r == WAIT_TIMEOUT)  return false;
		MSG msg;   // a sent message is serviced inside PeekMessage
		PeekMessage (&msg, NULL, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
	}
}

// Called by the split engine from inside the master's frame, every few Game
// Boy lines of stepping: each ready machine runs its own SNES until its Game
// Boy has advanced the same amount, so its link replies land in time. The
// master's console identity and policy are put back after every turn.
static void GBSeatMachinesYield (int gb_cycles)
{
	bool any = false;
	for (int k = 0; k < SGB_MAX_LINK_PLAYERS - 1; k++)
		if (GBSeatMachines[k].thread && GBSeatMachines[k].ready && !GBSeatMachines[k].failed)
		{ any = true; break; }
	if (!any) return;

	SMachineState master;
	S9xMachineCapture (&master);
	const uint8 policy = Settings.GBBootPolicy;

	// The engine counts in the master's Game Boy cycles; a machine's slice is
	// the same span of time in its SNES scanlines (1364 master cycles each).
	// The master's Game Boy runs at the SGB1 clock in run mode 1, the exact
	// one otherwise. Absolute from a running total, so nothing drifts.
	const int64 gb_hz = (Settings.GameBoyRunMode == 1) ? 4295454 : 4194304;

	for (int k = 0; k < SGB_MAX_LINK_PLAYERS - 1; k++)
	{
		GBSeatMachine *m = &GBSeatMachines[k];
		if (!m->thread || !m->ready || m->failed) continue;
		// A head start (switched on first) runs as its own slices while the master waits.
		int32 lead = S9xSGBSplitTakeSeatHeadStart (m->player);
		if (S9xSGBSplitSeatHeld (m->player, gb_cycles)) continue;   // master switched on first
		for (;;)
		{
			const int32 c  = (lead > 0 && lead < gb_cycles) ? lead : gb_cycles;
			const int32 sc = S9xSGBSplitSeatCycles (m->player, c);   // its own crystal
			m->gb_total += sc;
			m->target = m->base_lines + (m->gb_total * 21477272) / (gb_hz * 1364);
			m->pay    = sc;
			SetEvent (m->go);
			if (!GBSeatMachineWaitDone (m->done, 1000))
			{
				m->failed = true;
				S9xSetInfoString ("Link cable: a Super Game Boy seat stopped responding");
				break;
			}
			if (lead <= 0) break;
			lead -= c;
		}
	}

	S9xMachineApply (&master);
	Settings.GBBootPolicy = policy;
}

// Master side, once per frame: bring machines up, report the ones that could
// not, and put a freshly loaded one's Game Boy on the cable. Running is the
// yield's job.
static void GBSeatMachinesTurn ()
{
	bool any = false;
	for (int k = 0; k < SGB_MAX_LINK_PLAYERS - 1; k++)
		if (GBSeatMachines[k].thread && !GBSeatMachines[k].failed) { any = true; break; }
	if (!any) return;

	SMachineState master;
	S9xMachineCapture (&master);
	const uint8 policy = Settings.GBBootPolicy;

	for (int k = 0; k < SGB_MAX_LINK_PLAYERS - 1; k++)
	{
		GBSeatMachine *m = &GBSeatMachines[k];
		if (!m->thread || m->failed) continue;
		if (m->ready && m->on_cable) continue;   // running: the yield drives it
		// The first turn loads a BIOS and a cart.
		const DWORD budget = m->ready ? 1000 : 10000;
		SetEvent (m->go);
		if (!GBSeatMachineWaitDone (m->done, budget))
		{
			// A machine that never comes back is dropped rather than
			// freezing the master with it.
			m->failed = true;
			S9xSetInfoString ("Link cable: a Super Game Boy seat stopped responding");
			continue;
		}
		if (m->failed && !m->reported)
		{
			m->reported = true;
			char msg[160];
			snprintf (msg, sizeof (msg), "Player %d: Super Game Boy could not start (%s)",
			          m->player, m->stage ? m->stage : "?");
			S9xSetInfoString (msg);
			continue;
		}
		// Loaded: its Game Boy takes its seat on the cable - from here, so
		// the rewire sees the master's own Instance().
		if (m->ready && m->core && !m->on_cable)
		{
			S9xSGBSplitSetExternalCore (m->player, m->core);
			m->on_cable = true;
		}
	}

	S9xMachineApply (&master);
	Settings.GBBootPolicy = policy;
}

static void GBSeatMachinesRequestReset ()
{
	for (int k = 0; k < SGB_MAX_LINK_PLAYERS - 1; k++)
		if (GBSeatMachines[k].thread)
			InterlockedExchange (&GBSeatMachines[k].reset, 1);
}

// Player p's machine stops; a seat leaving the table has already taken its
// Game Boy off the cable, so the handover below then does nothing.
static void GBSeatMachineDestroy (int p)
{
	if (p < 2 || p > SGB_MAX_LINK_PLAYERS) return;
	GBSeatMachine *m = &GBSeatMachines[p - 2];
	if (!m->thread) return;
	if (m->on_cable) S9xSGBSplitSetExternalCore (m->player, NULL);   // master thread
	InterlockedExchange (&m->quit, 1);
	SetEvent (m->go);
	WaitForSingleObject (m->thread, 5000);
	CloseHandle (m->thread);
	CloseHandle (m->go);
	CloseHandle (m->done);
	memset (m, 0, sizeof *m);
}

static void GBSeatMachinesDestroy ()
{
	S9xSGBSplitSetYield (NULL, 0);
	for (int p = 2; p <= SGB_MAX_LINK_PLAYERS; p++) GBSeatMachineDestroy (p);
}

// Player p's machine when the pick is a Super Game Boy. A thread only: the
// machine comes up on its first turn, from the master's frame loop, so a
// seat's load never overlaps a master frame.
static void GBSeatMachineCreate (int p)
{
	const uint8 pick = GBSeatModelEffective (p);
	if (p < 2 || p > SGB_MAX_LINK_PLAYERS || !GBSeatModelIsMachine (pick)) return;

	GBSeatMachine *m = &GBSeatMachines[p - 2];
	if (m->thread) return;
	memset (m, 0, sizeof *m);
	m->player = p;
	m->policy = pick;
	// The cart the master has: its path when it came from a file, its
	// name otherwise (the master's Memory - this is the master thread).
	// Link Other Game's player 2 plays its own.
	const std::string other = (p == 2 && GBLinkOtherRom[0])
	                        ? std::string ((const char *)_tToChar (GBLinkOtherRom)) : std::string ();
	const char *rom = !other.empty ()      ? other.c_str ()
	                : Settings.GBRomPath[0] ? Settings.GBRomPath
	                                        : Memory.ROMFilename.c_str ();
	strncpy (m->rom, rom ? rom : "", _MAX_PATH);
	m->rom[_MAX_PATH] = '\0';
	m->go     = CreateEvent (NULL, FALSE, FALSE, NULL);
	m->done   = CreateEvent (NULL, FALSE, FALSE, NULL);
	m->thread = (m->go && m->done)
	          ? CreateThread (NULL, 0, GBSeatMachineThread, m, 0, NULL) : NULL;
	if (!m->thread)
	{
		if (m->go)   CloseHandle (m->go);
		if (m->done) CloseHandle (m->done);
		memset (m, 0, sizeof *m);
		S9xSetInfoString ("Link cable: could not start a Super Game Boy seat");
	}
}

// One machine per seated player whose pick is a Super Game Boy.
static void GBSeatMachinesCreate (int players, unsigned places)
{
	GBSeatMachinesDestroy ();
	for (int p = 2; p <= players && p <= SGB_MAX_LINK_PLAYERS; p++)
		if (!places || (places & (1u << p))) GBSeatMachineCreate (p);
}

// ---- The table --------------------------------------------------------------
// A Current Game session is a table players sit down at and get up from: a
// player closing their window, or a smaller count picked, takes seats away;
// a bigger count seats new players, in the lowest empty places first. A seat
// keeps its place. Everyone else plays on, the cable re-plugged under them;
// with Reset on Link (joining) or Reset on Unlink (leaving) checked, the
// whole table power-cycles together so the game counts its players afresh.
// A player leaving mid-game leaves their Game Boy playing on unattended (a
// ghost) until the game lets go of the link, so nobody else stalls.

// The table's news, shown after the power-cycle it may ask for, whose
// banner would otherwise cover it.
static char GBTableNews[96];

static void GBTableAnnounce (const char *msg, bool reset)
{
	snprintf (GBTableNews, sizeof GBTableNews, "%s", msg);
	if (!reset) { S9xSetInfoString (GBTableNews); return; }
	PostMessage (GUI.hWnd, WM_COMMAND, MAKEWPARAM (ID_EMULATION_HARD_RESET, 0), 0);
	PostMessage (GUI.hWnd, WM_GBSEAT_NEWS, 0, 0);
}

static void WinGBTableShowNews ()
{
	if (GBTableNews[0]) S9xSetInfoString (GBTableNews);
}

// Player p sits down in their place: its console as the seat model picks it,
// its machine when that is a Super Game Boy, and its window.
static bool WinGBSeatJoin (int p)
{
	// A ghost's Game Boy is still running: the player takes it back as it is.
	if (S9xSGBSplitSeatGhost (p))
	{
		if (!S9xSGBSplitAddSeat (p)) return false;
		if (S9xSGBViewerHostActive ())
		{
			if (GBSeatCount < p - 1) GBSeatCount = p - 1;
			GBSeatWindowPost (GBSEAT_TM_OPEN, p);
		}
		return true;
	}

	const uint8 m       = GBSeatModelEffective (p);
	const bool  machine = GBSeatModelIsMachine (m);
	S9xSGBSplitSetSeatExternal (p, machine);
	S9xSGBSplitSetSeatModel (p, machine ? SGB_SEAT_MODEL_MASTER : m);
	if (!S9xSGBSplitAddSeat (p))
	{
		S9xSGBSplitSetSeatExternal (p, false);
		return false;
	}
	if (machine) GBSeatMachineCreate (p);
	if (S9xSGBViewerHostActive ())
	{
		if (GBSeatCount < p - 1) GBSeatCount = p - 1;
		GBSeatWindowPost (GBSEAT_TM_OPEN, p);
	}
	return true;
}

// Player p gets up: off the cable first, then its machine and window go. A
// ghost keeps its machine until it is unplugged.
static void WinGBSeatGetUp (int p)
{
	if (S9xSGBSplitRemoveSeat (p)) GBSeatMachineDestroy (p);
	if (S9xSGBViewerHostActive ()) GBSeatWindowPost (GBSEAT_TM_CLOSE, p);
}

// Ghosts whose game has let go of the link come off it; once the master is
// alone with none left, the session ends quietly - the leave already said so.
static void WinGBTableReleaseGhosts ()
{
	if (!S9xSGBSplitActive ()) return;
	const unsigned gone = S9xSGBSplitReleaseGhosts ();
	if (!gone) return;
	for (int p = 2; p <= SGB_MAX_LINK_PLAYERS; p++)
		if (gone & (1u << p)) GBSeatMachineDestroy (p);
	if (S9xSGBSplitPresentPlayers () <= 1 && !S9xSGBSplitGhosts ())
		WinStopGBSplit (true);
}

// The last player getting up is an Unlink: mid-game the master plays on with
// the ghosts.
static void WinGBTableLeave (const int *players, int count)
{
	int gone = 0, last = 0;
	for (int i = 0; i < count; i++)
		if (S9xSGBSplitSeatPresent (players[i]))
		{
			WinGBSeatGetUp (players[i]);
			gone++;
			last = players[i];
		}
	if (!gone) return;

	const int left = S9xSGBSplitPresentPlayers ();
	if (left <= 1)
	{
		WinGBLinkUnlink ();   // its own message, and Reset on Unlink
		return;
	}
	char msg[96];
	if (gone == 1) snprintf (msg, sizeof msg, "Link cable: player %d left - %d players", last, left);
	else           snprintf (msg, sizeof msg, "Link cable: %d players", left);
	GBTableAnnounce (msg, GBLinkResetOnUnlink);
}

// Players sit down in their own places; everyone else plays on.
static void WinGBTableSeat (const int *players, int count)
{
	int joined = 0, last = 0;
	for (int i = 0; i < count; i++)
		if (!S9xSGBSplitSeatPresent (players[i]))
		{
			if (!WinGBSeatJoin (players[i])) break;
			joined++;
			last = players[i];
		}
	if (!joined)
	{
		S9xSetInfoString ("Link cable: could not seat another player");
		return;
	}
	const int now = S9xSGBSplitPresentPlayers ();
	char msg[96];
	if (joined == 1) snprintf (msg, sizeof msg, "Link cable: player %d joined - %d players", last, now);
	else             snprintf (msg, sizeof msg, "Link cable: %d players", now);
	GBTableAnnounce (msg, GBLinkResetOnLink);
}

// Faceball's ring count picked while its table plays: seat or unseat players
// to it, the lowest empty places filling first, the highest getting up first.
static void WinGBTableResize (int want)
{
	const int now = S9xSGBSplitPresentPlayers ();
	if (want > now)
	{
		const int most = S9xSGBCartIsFaceball () ? SGB_MAX_LINK_PLAYERS : 4;
		int seat[SGB_MAX_LINK_PLAYERS], n = 0;
		for (int p = 2; p <= most && now + n < want; p++)
			if (!S9xSGBSplitSeatPresent (p)) seat[n++] = p;
		WinGBTableSeat (seat, n);
		return;
	}
	int gone[SGB_MAX_LINK_PLAYERS], n = 0;
	for (int p = S9xSGBSplitPlayers (); p >= 2 && now - n > want; p--)
		if (S9xSGBSplitSeatPresent (p)) gone[n++] = p;
	WinGBTableLeave (gone, n);
}

// Link Current Game's 2-4 item. Nobody linked, it is n Players: a table of
// players 1..n. Once one plays it is Player n: seat them in their own place
// (port n, .savn) or take them away, the rest playing on; the last player
// getting up ends the table and the counts come back.
static void WinGBLinkPlayerItem (int n)
{
	if (S9xSGBViewerClientActive ())
	{
		S9xSetInfoString ("This window is a player's screen - close it to leave the session");
		return;
	}
	if (Settings.GBLinkPeerInstance) return;
	if (GBTableSeated ())
	{
		if (S9xSGBSplitSeatPresent (n)) WinGBTableLeave (&n, 1);
		else                            WinGBTableSeat (&n, 1);
		return;
	}
	if (S9xSGBSplitActive () && GBLinkOtherRom[0])
	{
		S9xSetInfoString ("Link cable: end the Other Game session first");
		return;
	}
	WinToggleGBLink (GBLINK_SAME, n);
}

// Player p's link from their window's menu, without getting up: unlinked, their
// Game Boy plays on alone, off the cable and out of infrared range (mid-game the
// cable lets go as a ghost's does); the master and the table play on.
static void WinGBSeatSetLink (int p, bool linked)
{
	if (!S9xSGBSplitSetSeatLinked (p, linked)) return;
	GBSeatWindowPost (GBSEAT_TM_RETITLE, p);
	char msg[64];
	snprintf (msg, sizeof msg, "Link: player %d %s", p, linked ? "relinked" : "unlinked");
	S9xSetInfoString (msg);
}

// Unlink All Except Me: only player `keep` stays linked to the master (relinked
// if it was not). keep 0 is Relink All.
static void WinGBSeatLinkOnly (int keep)
{
	for (int p = 2; p <= S9xSGBSplitPlayers (); p++)
		if (S9xSGBSplitSetSeatLinked (p, keep == 0 || p == keep))
			GBSeatWindowPost (GBSEAT_TM_RETITLE, p);
	char msg[64];
	if (keep) snprintf (msg, sizeof msg, "Link: only players 1 and %d linked", keep);
	else      snprintf (msg, sizeof msg, "Link: every player relinked");
	S9xSetInfoString (msg);
}

// Player p's Game Boy alone, in a bank's slot ("<state>_pN"), from their
// window's menu; the rest of the table plays on.
static void WinGBSeatState (int p, bool freeze, int slot)
{
	if (!S9xSGBSplitActive () || !S9xSGBSplitSeatPresent (p) || Settings.StopEmulation) return;
	if (slot < 0 || slot >= NUM_SAVE_BANKS * SAVE_SLOTS_PER_BANK) return;
	char state[_MAX_PATH + 1], path[_MAX_PATH + 16], msg[_MAX_PATH + 64];
	GetSlotFilename (slot, state);
	S9xSGBSplitSeatStatePath (state, p, path, sizeof path);
	const std::string base = S9xBasename (path);

	FILE *f = freeze ? NULL : fopen (path, "rb");
	if (!freeze && !f)
	{
		snprintf (msg, sizeof msg, "Player %d: no state in %s", p, base.c_str ());
		S9xSetInfoString (msg);
		return;
	}
	if (f) fclose (f);

	if (GUI.ConfirmSaveLoad)
	{
		snprintf (msg, sizeof msg, "Are you sure you want to %s player %d %s\n%s",
		          freeze ? "SAVE" : "LOAD", p, freeze ? "to" : "from", path);
		if (MessageBox (GUI.hWnd, _tFromChar (msg), freeze ? TEXT("Confirm SAVE") : TEXT("Confirm LOAD"),
		                MB_YESNO | MB_ICONQUESTION) != IDYES)
			return;
	}
#ifdef RETROACHIEVEMENTS_SUPPORT
	if (!freeze && !RA_WarnDisableHardcore ("Loading save states"))
		return;
#endif

	const bool ok = freeze ? S9xSGBSplitSaveSeatState (p, path) : S9xSGBSplitLoadSeatState (p, path);
	if (ok)
		snprintf (msg, sizeof msg, "Player %d: %s %s", p, freeze ? "saved" : "loaded", base.c_str ());
	else
		snprintf (msg, sizeof msg, "Player %d: %s %s", p,
		          freeze ? "could not save" : "could not load", base.c_str ());
	S9xSetInfoString (msg);
}

// Player p's console alone, power-cycled: unplugged, rebooted, plugged back in.
// A Super Game Boy seat's own SNES power-cycles on its next turn.
static void WinGBSeatReset (int p)
{
	if (!S9xSGBSplitActive () || !S9xSGBSplitSeatPresent (p)) return;
	if (GBSeatMachine *m = GBSeatMachineFor (p))
		InterlockedExchange (&m->reset, 1);
	else if (!S9xSGBSplitResetSeat (p))
		return;
	char msg[32];
	snprintf (msg, sizeof msg, "Player %d reset", p);
	S9xSetInfoString (msg);
}

// A loaded state can bring back who was unlinked when it was saved.
static void WinGBSeatsRetitle ()
{
	for (int p = 2; p <= S9xSGBSplitPlayers (); p++)
		GBSeatWindowPost (GBSEAT_TM_RETITLE, p);
}

// A seat's window was closed: that player leaves the table they sat at.
static void WinGBSeatClosed (int player, LONG table)
{
	if (table != GBSeatTable || !S9xSGBSplitActive () || !S9xSGBViewerHostActive ()) return;
	WinGBTableLeave (&player, 1);
}

// Emulation thread: copy this frame out and wake the renderer. Skipped
// while a render is still running — the seats then re-show the previous
// frame, which is what the shared-memory viewers did on a seqlock miss.
static void GBSeatPresentFrame ()
{
	if (GBSeatCount <= 0 || !GBSeatEvent) return;
	if (InterlockedCompareExchange (&GBSeatBusy, 1, 0) != 0) return;

	GBSeatStageBordered = false;
	if (Settings.SGB_BIOSModeActive && GFX.Screen)
	{
		const int pitch = (int)GFX.RealPPL;
		for (int y = 0; y < SNES_HEIGHT; y++)
			memcpy (GBSeatStageBorder + y * SNES_WIDTH, GFX.Screen + y * pitch,
			        SNES_WIDTH * sizeof (uint16));
		GBSeatStageBordered = true;
		// Date the pane on the frame being presented; the seat snapshots
		// staged below present at the age it measures.
		S9xSGBSplitMeasurePaneSync (GFX.Screen, GFX.RealPPL);
	}

	// A closed seat is not drawn, so it is not staged either — in BIOS mode
	// that copy is a per-pixel recolor, not a memcpy.
	for (int k = 0; k < GBSeatCount; k++)
		if (GBSeatAlive[k])
		{
			// A machine seat's picture is its own SNES's whole frame, copied
			// out on its turn; nothing of it comes from the split engine.
			GBSeatStageOwnBorder[k] = GBSeatMachineCopyFrame (k + 2, GBSeatStage[k]);
			GBSeatStagePlain[k] = !GBSeatStageOwnBorder[k] &&
				S9xSGBSplitGetSeatModel (k + 2) != SGB_SEAT_MODEL_MASTER;
			GBSeatStageOwn[k] = GBSeatStageOwnBorder[k] ||
				S9xSGBSplitCopySeatFrame (k + 2, GBSeatStage[k]);
		}

	SetEvent (GBSeatEvent);
}

// The picture seat k's window shows, laid out as GBSeatRenderStaged does but
// read fresh from the seat, so a screenshot matches the master's frame. Same
// thread and sources as GBSeatPresentFrame. False while it has none of its own.
static bool GBSeatPicture (int k, uint16 *out, int *w, int *h, bool8 *square)
{
	static uint16 screen[SGB_GB_SCREEN_W * SGB_GB_SCREEN_H];

	// A Super Game Boy seat: its own SNES's whole frame, bezel and all.
	if (GBSeatMachineCopyFrame (k + 2, out))
	{
		*w = SNES_WIDTH; *h = SNES_HEIGHT; *square = FALSE;
		return true;
	}

	const bool own   = S9xSGBSplitCopySeatFrame (k + 2, screen);
	const bool plain = S9xSGBSplitGetSeatModel (k + 2) != SGB_SEAT_MODEL_MASTER;
	if (plain || !Settings.SGB_BIOSModeActive || !GFX.Screen)
	{
		if (!own) return false;
		memcpy (out, screen, sizeof screen);
		*w = SGB_GB_SCREEN_W; *h = SGB_GB_SCREEN_H; *square = TRUE;
		return true;
	}

	// The master's Super Game Boy frame with this seat's screen in the pane
	// (row 39, as GBSeatRenderStaged), or the master's own pane before it has one.
	for (int y = 0; y < SNES_HEIGHT; y++)
		memcpy (out + y * SNES_WIDTH, GFX.Screen + y * GFX.RealPPL, SNES_WIDTH * sizeof (uint16));
	if (own)
		for (int y = 0; y < SGB_GB_SCREEN_H; y++)
			memcpy (out + (39 + y) * SNES_WIDTH + 48, screen + y * SGB_GB_SCREEN_W,
			        SGB_GB_SCREEN_W * sizeof (uint16));
	*w = SNES_WIDTH; *h = SNES_HEIGHT; *square = FALSE;
	return true;
}

// File > Save Screenshot with player windows open: each open window beside the
// master's file, as <name>_p2.png, <name>_p3.png and on.
static int GBSeatScreenshots (const char *fname)
{
	static uint16 pic[SNES_WIDTH * SNES_HEIGHT];
	std::string base (fname), ext (".png");
	const size_t dot = base.rfind ('.');
	if (dot != std::string::npos) { ext = base.substr (dot); base.erase (dot); }

	int saved = 0;
	for (int k = 0; k < GBSeatCount; k++)
	{
		int w, h;
		bool8 square;
		if (!GBSeatAlive[k] || !GBSeatPicture (k, pic, &w, &h, &square)) continue;
		const std::string name = base + "_p" + std::to_string (k + 2) + ext;
		if (S9xWriteScreenshotPNG (name.c_str (), pic, w, w, h, square)) saved++;
	}
	return saved;
}

// The player whose open window this is (2+), or 0 for any other window.
static int GBSeatPlayerOfWindow (HWND w)
{
	if (!w) return 0;
	for (int k = 0; k < GBSeatCount; k++)
		if (GBSeatAlive[k] && GBSeatWnd[k] == w) return k + 2;
	return 0;
}

// Copy Screenshot to Clipboard for one player's window (GBSeatClipboardPlayer):
// the picture that window shows, read at the master's frame end like the _pN files.
static bool8 GBSeatScreenshotToClipboard (int, int)
{
	static uint16 pic[SNES_WIDTH * SNES_HEIGHT];
	const int k = GBSeatClipboardPlayer - 2;
	int w, h;
	bool8 square;
	if (k < 0 || k >= GBSeatCount || !GBSeatAlive[k] || !GBSeatPicture (k, pic, &w, &h, &square))
	{
		S9xMessage (S9X_ERROR, 0, "Failed to copy the screenshot: that player's window has no picture.");
		return FALSE;
	}
	char what[32];
	snprintf (what, sizeof (what), "Player %d's screenshot", GBSeatClipboardPlayer);
	return WinPictureToClipboard (pic, w, w, h, what);
}

static void GBSeatWindowsDestroy ()
{
	S9xScreenshotExtras = NULL;
	if (GBSeatThread)
	{
		InterlockedExchange (&GBSeatQuit, 1);
		if (GBSeatEvent) SetEvent (GBSeatEvent);
		WaitForSingleObject (GBSeatThread, 2000);
		CloseHandle (GBSeatThread);
		GBSeatThread = NULL;
	}
	if (GBSeatEvent) { CloseHandle (GBSeatEvent); GBSeatEvent = NULL; }
	GBSeatCount = 0;
	GBSeatBusy  = 0;
}

static void GBSeatWindowsCreate (int players, unsigned places)
{
	GBSeatWindowsDestroy ();   // a restarted session never leaks its old set
	GBSeatPlaces = places;

	RECT host, hostClient;
	if (!GetWindowRect (GUI.hWnd, &host)) return;
	if (!GetClientRect (GUI.hWnd, &hostClient)) return;
	const int w = (int)(host.right - host.left);
	const int h = (int)(host.bottom - host.top);
	if (w <= 0 || h <= 0 || hostClient.right <= 0 || hostClient.bottom <= 0) return;

	// A seat sized to the master's window would be taller inside it by the
	// height of the menu the master has and it does not, and the blit would
	// stretch to fill that. Size it to the master's client area instead.
	RECT seat = { 0, 0, hostClient.right, hostClient.bottom };
	AdjustWindowRectEx (&seat, GBSEAT_STYLE, FALSE, GBSEAT_EXSTYLE);

	int count = players - 1;
	if (count > SGB_MAX_LINK_PLAYERS - 1) count = SGB_MAX_LINK_PLAYERS - 1;
	if (count <= 0) return;

	GBSeatGeom.cols = GBLinkRingLayout (players).cols;
	GBSeatGeom.x    = (int)host.left;
	GBSeatGeom.y    = (int)host.top;
	GBSeatGeom.w    = w;
	GBSeatGeom.h    = h;
	GBSeatGeom.sw   = (int)(seat.right - seat.left);
	GBSeatGeom.sh   = (int)(seat.bottom - seat.top);
	GBSeatCount     = count;
	InterlockedIncrement (&GBSeatTable);   // closes from an earlier table are not this one's

	for (int k = 0; k < SGB_MAX_LINK_PLAYERS - 1; k++)
		GBSeatOnCable[k] = S9xSGBSplitSeatOnCable (k + 2) ? 1 : 0;   // the windows open titled from it

	GBSeatQuit  = 0;
	GBSeatBusy  = 0;
	GBSeatEvent = CreateEvent (NULL, FALSE, FALSE, NULL);
	if (!GBSeatEvent) { GBSeatCount = 0; return; }

	GBSeatThread = CreateThread (NULL, 0, GBSeatThreadProc, NULL, 0, NULL);
	if (!GBSeatThread)
	{
		CloseHandle (GBSeatEvent);
		GBSeatEvent = NULL;
		GBSeatCount = 0;
		return;
	}

	// The master keeps the keyboard: seats are displays, and every seat
	// reads its own joypad number rather than whichever window has focus.
	SetForegroundWindow (GUI.hWnd);
	S9xScreenshotExtras = GBSeatScreenshots;
}

// Link Other Game's session is over (or about to be replaced): player 2
// goes back to the master's cart.
static void WinGBOtherGameClear ()
{
	S9xSGBSplitSetSeatRom (2, NULL, 0, NULL);
	GBLinkOtherRom[0] = TEXT('\0');
}

// In-process split screen: no processes, no sockets — the SGB layer owns
// the extra consoles and the local cable/adapter. The battery base path
// hands each seat its own .savN next to the primary's .sav.
static void WinStartGBSplit (int players, unsigned places)
{
	if (GBLinkBlockedBySgbc ())
	{
		S9xSetInfoString ("Link cable: not available under Super Game Boy Color yet - pick another Game Boy Model");
		return;
	}
	if (Settings.SGB_BIOSModeActive)
	{
		S9xSetInfoString ("Split screen needs a plain Game Boy - pick Game Boy or Game Boy Color in Emulation > Game Boy Model");
		return;
	}
	if (!Settings.SuperGameBoy)
	{
		S9xSetInfoString ("Link cable: load a Game Boy game first");
		return;
	}

	char base[_MAX_PATH + 1];
	strncpy (base, S9xGetFilename (".sav", SRAM_DIR).c_str (), _MAX_PATH);
	base[_MAX_PATH] = '\0';

	// One shared window has no seat window to give a machine to.
	GBSeatModelsPushToEngine (players, places);
	for (int p = 2; p <= players; p++) S9xSGBSplitSetSeatExternal (p, false);
	if (!S9xSGBSplitStart (players, base, places))
	{
		S9xSetInfoString ("Split screen: could not start the extra consoles");
		return;
	}
	if (S9xSGBSplitPlayers () != players)
	{
		char warn[96];
		snprintf (warn, sizeof (warn),
		          "Split screen: engine seated %d of %d players - do a clean rebuild",
		          S9xSGBSplitPlayers (), players);
		S9xSetInfoString (warn);
		S9xSGBSplitStop (base);
		return;
	}

	WinSizeWindowForSplit ();

	// All seats power up together; the primary may have been in demo.
	// Hard, for the same reason as the socket session: a warm reset
	// landing mid-boot strands a game with a dead link engine. Another
	// game joins the master wherever its game is.
	if (!GBLinkOtherRom[0] && GBLinkResetOnLink)
		PostMessage (GUI.hWnd, WM_COMMAND, MAKEWPARAM (ID_EMULATION_HARD_RESET, 0), 0);

	char msg[64];
	snprintf (msg, sizeof (msg), "Split screen: %d players", S9xSGBSplitPresentPlayers ());
	S9xSetInfoString (msg);
}

static void WinStopGBSplit (bool quiet)
{
	char base[_MAX_PATH + 1];
	strncpy (base, S9xGetFilename (".sav", SRAM_DIR).c_str (), _MAX_PATH);
	base[_MAX_PATH] = '\0';

	const bool viewer = S9xSGBViewerHostActive ();
	if (viewer)
	{
		GBSeatMachinesDestroy ();   // machines leave the cable before it comes down
		GBSeatWindowsDestroy ();
		S9xSGBViewerHostStop ();
		GBLinkMode = GBLINK_OFF;
		GBLinkSyncResponsiveSettings ();
	}
	S9xSGBSplitStop (base);
	WinGBOtherGameClear ();

	// A ring session shrank the master to 1x; give the user's shape back.
	if (GBLinkPreRingW > 0 && !GUI.FullScreen && !IsZoomed (GUI.hWnd))
		SetWindowPos (GUI.hWnd, NULL, 0, 0, GBLinkPreRingW, GBLinkPreRingH,
		              SWP_NOMOVE | SWP_NOZORDER);
	GBLinkPreRingW = GBLinkPreRingH = 0;

	if (!quiet) S9xSetInfoString (viewer ? "Link cable: disconnected" : "Split screen: off");
}

// The socketless Current Game session: every seat emulates inside this process
// on the split engine, so a desync is structurally impossible; the spawned
// windows only view a seat over shared memory and send their joypad back.
static void WinStartGBViewerSession (int players, unsigned places)
{
	if (Settings.SGB_BIOSModeActive && Settings.GameBoyRunMode == 1)
	{
		S9xSetInfoString ("Link cable: the Super Game Boy (SGB1) has no link port - pick Super Game Boy 2 in Emulation > Game Boy Model");
		return;
	}
	if (GBLinkBlockedBySgbc ())
	{
		S9xSetInfoString ("Link cable: not available under Super Game Boy Color yet - pick another Game Boy Model");
		return;
	}
	if (!Settings.SuperGameBoy && !Settings.SGB_BIOSModeActive)
	{
		S9xSetInfoString ("Link cable: load a Game Boy game first");
		return;
	}

	char base[_MAX_PATH + 1];
	strncpy (base, S9xGetFilename (".sav", SRAM_DIR).c_str (), _MAX_PATH);
	base[_MAX_PATH] = '\0';

	GBSeatModelsPushToEngine (players, places);
	if (!S9xSGBSplitStart (players, base, places))
	{
		S9xSetInfoString ("Link cable: could not start the extra consoles");
		return;
	}
	if (S9xSGBSplitPlayers () != players)
	{
		// The engine seated fewer than asked: the 15-seat arrays span
		// sgb/ and win32/, so a shortfall means mixed objects from an
		// incremental build. Say so instead of showing white windows.
		char warn[96];
		snprintf (warn, sizeof (warn),
		          "Link cable: engine seated %d of %d players - do a clean rebuild",
		          S9xSGBSplitPlayers (), players);
		S9xSetInfoString (warn);
		S9xSGBSplitStop (base);
		return;
	}
	if (!S9xSGBViewerHostStart (players))
	{
		S9xSGBSplitStop (base);
		S9xSetInfoString ("Link cable: could not share the player windows");
		return;
	}

	GBLinkMode           = GBLINK_SAME;
	GBLinkSessionPlayers = players;
	GBLinkSlotsStarted   = 0;
	GBLinkSyncResponsiveSettings ();

	WinSizeWindowForRing (players);

	// One window per seated player, all in this process. Seat identity is the
	// window's own, so they can all come up at once.
	GBSeatWindowsCreate (players, places);
	if (GBSeatCount < players - 1)
		S9xSetInfoString ("Link cable: could not open every player window");

	// And a SNES of its own for every seat that picked a Super Game Boy, run in
	// step with the cable line by line, like the in-process seats (8 lines let a
	// reply land after the master's next VBlank: Jinsei's START handshake).
	GBSeatMachinesCreate (players, places);
	S9xSGBSplitSetYield (GBSeatMachinesYield, 456);

	// All consoles power up together — hard, so no seat boots from
	// half-initialized RAM. Another game joins the master wherever its game is.
	if (!GBLinkOtherRom[0] && GBLinkResetOnLink)
		PostMessage (GUI.hWnd, WM_COMMAND, MAKEWPARAM (ID_EMULATION_HARD_RESET, 0), 0);

	char msg[64];
	snprintf (msg, sizeof (msg), "Link cable: %d players", S9xSGBSplitPresentPlayers ());
	S9xSetInfoString (msg);
}

// Split screen needs the BIOS-less core; everything else gets player windows.
// places: who sits at the restarted table (bit p = player p).
static void WinGBRestartSeatSession (unsigned places)
{
	const int players = GBTableTop (places);
	if (players < 2) return;
	if (GBLinkSplitScreen && !Settings.SGB_BIOSModeActive)
		WinStartGBSplit (players, places);
	else
		WinStartGBViewerSession (players, places);
}

// Link Other Game: player 2 plays a second cart as an in-process seat, picked
// here before its window opens (or the live session's, on a restart).
static void WinStartGBOtherGame (const TCHAR *path)
{
	if (!Settings.SuperGameBoy && !Settings.SGB_BIOSModeActive)
	{
		S9xSetInfoString ("Link cable: load a Game Boy game first");
		return;
	}
	TCHAR file[_MAX_PATH] = {};
	if (path && *path)
		_tcsncpy (file, path, _MAX_PATH - 1);
	else
	{
		RestoreGUIDisplay ();
		const bool picked = DoOpenRomDialog (file);
		RestoreSNESDisplay ();
		if (!picked) return;
	}

	const std::string path8 = (const char *)_tToChar (file);
	std::vector<uint8> rom;
	if (!S9xReadGBRomFile (path8.c_str (), rom))
	{
		S9xSetInfoString ("Link Other Game: that file is not a Game Boy game");
		return;
	}
	// The master's own game picked again: its seat keeps the usual .sav2.
	const std::string sav = S9xGetFilename (path8, ".sav", SRAM_DIR);
	S9xSGBSplitSetSeatRom (2, rom.data (), rom.size (),
	                       sav == S9xGetFilename (".sav", SRAM_DIR) ? NULL : sav.c_str ());
	_tcsncpy (GBLinkOtherRom, file, _MAX_PATH - 1);
	GBLinkOtherRom[_MAX_PATH - 1] = TEXT('\0');
	GBLinkOtherPolicy[0] = S9xGBSeatPolicyForCart (rom.data (), rom.size (), path8.c_str (), false);
	GBLinkOtherPolicy[1] = S9xGBSeatPolicyForCart (rom.data (), rom.size (), path8.c_str (), true);

	WinGBRestartSeatSession (1u << 2);
	if (!S9xSGBSplitActive ())
	{
		WinGBOtherGameClear ();
		return;
	}
	TCHAR game[_MAX_FNAME];
	_tsplitpath (file, NULL, NULL, game, NULL);
	const std::string game8 = (const char *)_tToChar (game);
	char msg[_MAX_FNAME + 48];
	snprintf (msg, sizeof (msg), "Link cable: player 2 plays %s", game8.c_str ());
	S9xSetInfoString (msg);
}

// A console cannot change under a running game, so a live session is torn
// down and brought straight back up around the pick - the same power cycle
// every session start does.
static void WinGBSeatSetModel (int player, unsigned char model)
{
	GBSeatModelsInit ();
	if (player < 2 || player > SGB_MAX_LINK_PLAYERS) return;
	if (Settings.GBLinkPeerInstance) return;   // a seat never reshapes the session

	if (GBSeatModelBlocked (model))
	{
		S9xSetInfoString ("Link cable: the Super Game Boy (SGB1) has no link port - pick Super Game Boy 2");
		return;
	}
	if (GBSeatModelPick (player) == model) return;
	GBSeatModel[player] = model;

	char msg[128];
	snprintf (msg, sizeof (msg), "Player %d: %s", player, GBSeatModelName (model));
	S9xSetInfoString (msg);

	// Idle, or a player not at the table: the pick waits for the next time
	// they sit down.
	if (!S9xSGBSplitActive () || !S9xSGBSplitSeatPresent (player)) return;

	const unsigned places = GBTablePlaces ();
	TCHAR other[_MAX_PATH];
	_tcscpy (other, GBLinkOtherRom);
	WinStopGBSplit ();
	if (other[0]) WinStartGBOtherGame (other);
	else          WinGBRestartSeatSession (places);
}

// The per-frame session watchdog for both viewer roles: a viewer follows
// its master out; the master reports arrivals and folds the session once
// every player window is gone.
static void GBLinkViewerWatch ()
{
	if (S9xSGBViewerClientActive ())
	{
		static bool closing = false;
		if (!closing &&
		    (!S9xSGBViewerClientAlive () || !GBLinkPidAlive (GBLinkPartnerPid)))
		{
			closing = true;
			PostMessage (GUI.hWnd, WM_CLOSE, 0, 0);
		}
		return;
	}

	static int last_count = -1;
	if (!S9xSGBViewerHostActive ()) { last_count = -1; return; }

	const int count = S9xSGBViewerHostViewerCount ();
	if (last_count >= 0 && count != last_count)
	{
		char msg[96];
		snprintf (msg, sizeof (msg), "Link cable: %d of %d players connected",
		          count + 1, GBLinkSessionPlayers);
		S9xSetInfoString (msg);
	}
	last_count = count;

	// Every player window closed = out of the link setup, same as sockets.
	if (GBLinkSlotsStarted > 0)
	{
		for (int i = 0; i < GBLinkSessionPlayers - 1 && i < SGB_MAX_LINK_PLAYERS - 1; i++)
			if (GBLinkPidAlive (GBLinkPeerPids[i])) return;
		WinStopGBSplit ();
		S9xSetInfoString ("Link cable: all instances closed - disconnected");
	}
}

// The spawned instance links itself on startup; its mode is inferred from
// whether it was handed a ROM, which only affects which item shows ticked.
void WinAutoStartGBLinkPeer ()
{
	if (S9xSGBViewerClientActive ()) return;   // viewers never dial
	if (!Settings.GBLinkPeerInstance) return;
	if (S9xSGBLinkIsEnabled ()) return;   // already on the wire
	WinStartGBLink (Settings.GBRomPath[0] ? GBLINK_SAME : GBLINK_DIFF,
	                GBLinkSessionPlayers);
}

// Which item owns the tick, read from the live link.
int WinGetGBLinkMode ()
{
	return S9xSGBLinkIsEnabled () ? GBLinkMode : GBLINK_OFF;
}

int WinGetGBLinkPlayers ()
{
	return S9xSGBLinkIsEnabled () ? GBLinkSessionPlayers : 0;
}

// Instances actually on the session: linked seats, launched ones still
// alive (they can re-tick Connect), and seats not yet brought up. A seat
// whose window was closed no longer counts, so the master's tick slides
// from 4 Players to 3 when one is gone for good.
static int WinGetGBLinkLivePlayers ()
{
	// In-process seats have no pid to outlive them: a closed window is the
	// player leaving, so the tick follows the windows still open.
	const int seats = WinGBSeatLivePlayers ();
	if (seats > 0) return seats < 2 ? 2 : seats;

	int live = 1;
	const int want = GBLinkSessionPlayers - 1;
	for (int i = 0; i < want && i < SGB_MAX_LINK_PLAYERS - 1; i++)
		if (i >= GBLinkSlotsStarted || GBLinkPidAlive (GBLinkPeerPids[i]))
			++live;

	// An instance the user launched by hand holds a seat without a pid.
	const int linked = S9xSGBLinkPlayerCount ();
	if (linked > live) live = linked;

	return live < 2 ? 2 : live;
}

void SetInfoDlgColor(unsigned char r, unsigned char g, unsigned char b)
{
	GUI.InfoColor=RGB(r,g,b);
}

#define SNES9XWPROGID TEXT("SuperSnes9x.Win32")
#define SNES9XWPROGIDDESC TEXT("SuperSnes9x ROM")
#define SNES9XWPROGIDGB TEXT("SuperSnes9x.GameBoy")
#define SNES9XWPROGIDGBDESC TEXT("Game Boy ROM")
#define SNES9XWPROGIDGBC TEXT("SuperSnes9x.GameBoyColor")
#define SNES9XWPROGIDGBCDESC TEXT("Game Boy Color ROM")
#define SNES9XWPROGIDBS TEXT("SuperSnes9x.Satellaview")
#define SNES9XWPROGIDBSDESC TEXT("Satellaview ROM")
#define SNES9XWPROGIDST TEXT("SuperSnes9x.SufamiTurbo")
#define SNES9XWPROGIDSTDESC TEXT("Sufami Turbo ROM")
#define SNES9XWAPPDESC TEXT("SuperSnes9x is a portable, freeware Super Nintendo Entertainment System (SNES) emulator.")
#define SNES9XWAPPNAME TEXT("SuperSnes9x")
#define SNES9XWCAPSKEY TEXT("SOFTWARE\\SuperSnes9x\\Capabilities")

// One shell identity per ROM family so Explorer can show distinct file icons.
struct ProgIdEntry {
	const TCHAR *progid;
	const TCHAR *desc;
	UINT         icon;
};

static const ProgIdEntry ProgIdTable[] = {
	{ SNES9XWPROGID,    SNES9XWPROGIDDESC,    IDI_ICON_SNESROM      },
	{ SNES9XWPROGIDGB,  SNES9XWPROGIDGBDESC,  IDI_ICON_GAMEBOY      },
	{ SNES9XWPROGIDGBC, SNES9XWPROGIDGBCDESC, IDI_ICON_GAMEBOYCOLOR },
	{ SNES9XWPROGIDBS,  SNES9XWPROGIDBSDESC,  IDI_ICON_SATELLAVIEW  },
	{ SNES9XWPROGIDST,  SNES9XWPROGIDSTDESC,  IDI_ICON_SUFAMITURBO  },
};

// Satellaview and Sufami Turbo are their own media; .swc and .fig are just
// copier dumps of ordinary cartridges, so they stay on the SNES identity.
static const TCHAR *ProgIdForExt(const TCHAR *ext)
{
	if (ext)
	{
		if (lstrcmpi(ext, TEXT("gb")) == 0)
			return SNES9XWPROGIDGB;
		if (lstrcmpi(ext, TEXT("gbc")) == 0)
			return SNES9XWPROGIDGBC;
		if (lstrcmpi(ext, TEXT("bs")) == 0)
			return SNES9XWPROGIDBS;
		if (lstrcmpi(ext, TEXT("st")) == 0)
			return SNES9XWPROGIDST;
	}
	return SNES9XWPROGID;
}

// Reads a key's default value as a string. RegQueryValueEx is not obliged to
// NUL-terminate, so the result is terminated explicitly.
static bool RegReadDefaultString(HKEY root, const TCHAR *subkey, TCHAR *buf, DWORD cbBuf)
{
	HKEY  hKey;
	DWORD type = 0, cb = cbBuf;

	if (RegOpenKeyEx(root, subkey, 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS)
		return false;
	LONG result = RegQueryValueEx(hKey, NULL, NULL, &type, (LPBYTE)buf, &cb);
	RegCloseKey(hKey);

	if (result != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ))
		return false;

	DWORD chars = cb / sizeof(TCHAR);
	if (chars > (cbBuf / sizeof(TCHAR)) - 1)
		chars = (cbBuf / sizeof(TCHAR)) - 1;
	buf[chars] = TEXT('\0');
	return true;
}

// Only genuine ROM dumps are claimed as a file type. The container formats in
// Valid.Ext (zip, gz, jma, msu1) belong to whichever archiver owns them.
static bool ExtMayClaimType(const TCHAR *ext)
{
	static const TCHAR *claimable[] = {
		TEXT("sfc"), TEXT("smc"), TEXT("swc"), TEXT("fig"),
		TEXT("bs"),  TEXT("st"),  TEXT("gb"),  TEXT("gbc"),
	};
	for (size_t i = 0; i < _countof(claimable); i++)
		if (lstrcmpi(ext, claimable[i]) == 0)
			return true;
	return false;
}

// The ROM types carry their own checkbox. Everything else in Valid.Ext is always
// advertised and never claimed, so it needs no opt-in.
static bool ExtTypeEnabled(const TCHAR *ext)
{
	if (lstrcmpi(ext, TEXT("sfc")) == 0)
		return GUI.AssocSfc;
	if (lstrcmpi(ext, TEXT("smc")) == 0)
		return GUI.AssocSmc;
	if (lstrcmpi(ext, TEXT("swc")) == 0)
		return GUI.AssocSwc;
	if (lstrcmpi(ext, TEXT("fig")) == 0)
		return GUI.AssocFig;
	if (lstrcmpi(ext, TEXT("bs")) == 0)
		return GUI.AssocBs;
	if (lstrcmpi(ext, TEXT("st")) == 0)
		return GUI.AssocSt;
	if (lstrcmpi(ext, TEXT("gb")) == 0)
		return GUI.AssocGb;
	if (lstrcmpi(ext, TEXT("gbc")) == 0)
		return GUI.AssocGbc;
	return true;
}

// True when nothing owns the extension yet, or we already do. Claiming the type
// is what actually gives the file its icon, but only where it takes nothing away
// from another application.
static bool ExtIsUnclaimed(const TCHAR *ext)
{
	TCHAR szKey[PATH_MAX], szOwner[PATH_MAX] = {};

	_stprintf_s(szKey, PATH_MAX-1, TEXT(".%s"), ext);
	if (!RegReadDefaultString(HKEY_CLASSES_ROOT, szKey, szOwner, sizeof(szOwner)))
		return true;
	if (szOwner[0] == TEXT('\0'))
		return true;

	for (size_t i = 0; i < _countof(ProgIdTable); i++)
		if (lstrcmpi(szOwner, ProgIdTable[i].progid) == 0)
			return true;

	return lstrcmpi(szOwner, TEXT("Snes9x.Win32")) == 0;	// identity used by older builds
}
#define REGCREATEKEY(key,subkey) \
	if(regResult=RegCreateKeyEx(key, subkey,\
					0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE , NULL , &hKey, NULL ) != ERROR_SUCCESS){\
		return false;\
	}
#define REGSETVALUE(key,name,type,data,size) \
	if(regResult=RegSetValueEx(key, name, NULL, type, (BYTE *)data, size) != ERROR_SUCCESS){\
		RegCloseKey(hKey);\
		return false;\
	}

// deletes every subkey of parent whose name contains match (case-insensitive)
static void DeleteMatchingSubkeys(const TCHAR *parent, const TCHAR *match)
{
	HKEY hKey;
	if (RegOpenKeyEx(HKEY_CURRENT_USER, parent, 0, KEY_READ, &hKey) != ERROR_SUCCESS)
		return;
	TCHAR szName[MAX_PATH], szSubKey[4096];
	DWORD dwIndex = 0;
	for (;;)
	{
		DWORD dwSize = MAX_PATH;
		if (RegEnumKeyEx(hKey, dwIndex, szName, &dwSize, NULL, NULL, NULL, NULL) != ERROR_SUCCESS)
			break;
		if (StrStrI(szName, match))
		{
			_stprintf_s(szSubKey, 4095, TEXT("%s\\%s"), parent, szName);
			SHDeleteKey(HKEY_CURRENT_USER, szSubKey);
		}
		else
			dwIndex++;
	}
	RegCloseKey(hKey);
}

// Removes everything this build may have written for a single extension.
static void UnregisterExt(const TCHAR *ext, const TCHAR *szExeName)
{
	TCHAR szRegKey[PATH_MAX], szName[PATH_MAX];

	_stprintf_s(szName, PATH_MAX-1, TEXT(".%s"), ext);
	SHDeleteValue(HKEY_CURRENT_USER, SNES9XWCAPSKEY TEXT("\\FileAssociations"), szName);

	_stprintf_s(szRegKey, PATH_MAX-1, TEXT("Software\\Classes\\.%s\\OpenWithList\\%s"), ext, szExeName);
	SHDeleteKey(HKEY_CURRENT_USER, szRegKey);
	_stprintf_s(szRegKey, PATH_MAX-1, TEXT("Software\\Classes\\.%s\\OpenWithList"), ext);
	DeleteMatchingSubkeys(szRegKey, TEXT("snes9x"));

	_stprintf_s(szRegKey, PATH_MAX-1, TEXT("Software\\Classes\\.%s\\OpenWithProgids"), ext);
	for (size_t i = 0; i < _countof(ProgIdTable); i++)
		SHDeleteValue(HKEY_CURRENT_USER, szRegKey, ProgIdTable[i].progid);

	// release the file type, but only while it is still ours
	TCHAR szOwner[PATH_MAX] = {};
	_stprintf_s(szRegKey, PATH_MAX-1, TEXT("Software\\Classes\\.%s"), ext);
	if (!RegReadDefaultString(HKEY_CURRENT_USER, szRegKey, szOwner, sizeof(szOwner)))
		return;
	for (size_t i = 0; i < _countof(ProgIdTable); i++)
	{
		if (lstrcmpi(szOwner, ProgIdTable[i].progid) != 0)
			continue;
		HKEY hExt;
		if (RegOpenKeyEx(HKEY_CURRENT_USER, szRegKey, 0, KEY_SET_VALUE, &hExt) == ERROR_SUCCESS)
		{
			RegDeleteValue(hExt, NULL);
			RegCloseKey(hExt);
		}
		break;
	}
}

void S9xWinRemoveRegistryKeys() {
	TCHAR szRegKey[4096] = {};
	TCHAR szExePath[PATH_MAX];

    if(!valid_ext)
        LoadExts();

	for (size_t i = 0; i < _countof(ProgIdTable); i++)
	{
		_stprintf_s(szRegKey, 4095, TEXT("Software\\Classes\\%s"), ProgIdTable[i].progid);
		SHDeleteKey(HKEY_CURRENT_USER, szRegKey);
	}
	// RegisteredApplications entries are values, not subkeys
	SHDeleteValue(HKEY_CURRENT_USER, TEXT("Software\\RegisteredApplications"), SNES9XWAPPNAME);
	SHDeleteKey(HKEY_CURRENT_USER, TEXT("Software\\SuperSnes9x"));
	// legacy identity written by builds that registered as plain Snes9x
	SHDeleteKey(HKEY_CURRENT_USER, TEXT("Software\\Classes\\Snes9x.Win32"));
	SHDeleteValue(HKEY_CURRENT_USER, TEXT("Software\\RegisteredApplications"), TEXT("Snes9x"));
	SHDeleteKey(HKEY_CURRENT_USER, TEXT("Software\\Snes9x"));

	GetModuleFileName(NULL, szExePath, PATH_MAX);
	const TCHAR *szExeName = PathFindFileName(szExePath);

	_stprintf_s(szRegKey, 4095, TEXT("Software\\Classes\\Applications\\%s"), szExeName);
	SHDeleteKey(HKEY_CURRENT_USER, szRegKey);
	// sweep entries left by renamed copies and older builds
	DeleteMatchingSubkeys(TEXT("Software\\Classes\\Applications"), TEXT("snes9x"));

	ExtList* curr = valid_ext;
	while (curr != NULL) {
		if (curr->extension)
			UnregisterExt(curr->extension, szExeName);
		curr = curr->next;
	}

	S9xNotifyShellIconChanged(szExePath);
}

bool RegisterProgid() {
	LONG	regResult;
	TCHAR	szRegKey[PATH_MAX];
	TCHAR	szExePath[PATH_MAX];
    TCHAR   *szExeName;
	HKEY	hKey;

	szRegKey[PATH_MAX-1]=TEXT('\0');
	GetModuleFileName(NULL, szExePath, PATH_MAX);
    szExeName = PathFindFileName(szExePath);

    /* Register one ProgID per ROM family (for use in Default Programs)
    */
    for (size_t i = 0; i < _countof(ProgIdTable); i++)
    {
        const ProgIdEntry *pid = &ProgIdTable[i];

        _stprintf_s(szRegKey,PATH_MAX-1,TEXT("Software\\Classes\\%s"),pid->progid);
        REGCREATEKEY(HKEY_CURRENT_USER, szRegKey)
        REGSETVALUE(hKey,NULL,REG_SZ,pid->desc,(lstrlen(pid->desc) + 1) * sizeof(TCHAR))
        RegCloseKey(hKey);

        _stprintf_s(szRegKey,PATH_MAX-1,TEXT("Software\\Classes\\%s\\DefaultIcon"),pid->progid);
        REGCREATEKEY(HKEY_CURRENT_USER,szRegKey)
        // override collapses every family onto the chosen logo icon
        UINT icon = GUI.AssocUseExeIcon ? LogoIndexToResource(GUI.IconIndex) : pid->icon;
        // negative index means resource ID, so adding icons never shifts these
        _stprintf_s(szRegKey,PATH_MAX-1,TEXT("%s,-%u"), szExePath, icon);
        REGSETVALUE(hKey,NULL,REG_SZ,szRegKey,(lstrlen(szRegKey) + 1) * sizeof(TCHAR))
        RegCloseKey(hKey);

        _stprintf_s(szRegKey,PATH_MAX-1,TEXT("Software\\Classes\\%s\\shell"),pid->progid);
        REGCREATEKEY(HKEY_CURRENT_USER,szRegKey)
        REGSETVALUE(hKey,NULL,REG_SZ,TEXT("open"),5 * sizeof(TCHAR))
        RegCloseKey(hKey);

        _stprintf_s(szRegKey,PATH_MAX-1,TEXT("Software\\Classes\\%s\\shell\\open\\command"),pid->progid);
        REGCREATEKEY(HKEY_CURRENT_USER,szRegKey)
        _stprintf_s(szRegKey,PATH_MAX-1,TEXT("\"%s\" \"%%L\""),szExePath);
        REGSETVALUE(hKey,NULL,REG_SZ,szRegKey,(lstrlen(szRegKey) + 1) * sizeof(TCHAR))
        RegCloseKey(hKey);
    }

    /* Register Capabilities (for Default Programs)
    */
    REGCREATEKEY(HKEY_CURRENT_USER,SNES9XWCAPSKEY)
    REGSETVALUE(hKey,TEXT("ApplicationDescription"),REG_SZ,SNES9XWAPPDESC,(lstrlen(SNES9XWAPPDESC) + 1) * sizeof(TCHAR))
    REGSETVALUE(hKey,TEXT("ApplicationName"),REG_SZ,SNES9XWAPPNAME,(lstrlen(SNES9XWAPPNAME) + 1) * sizeof(TCHAR))
    RegCloseKey(hKey);

    REGCREATEKEY(HKEY_CURRENT_USER,TEXT("SOFTWARE\\RegisteredApplications"))
    REGSETVALUE(hKey,SNES9XWAPPNAME,REG_SZ,SNES9XWCAPSKEY,(lstrlen(SNES9XWCAPSKEY) + 1) * sizeof(TCHAR))
    RegCloseKey(hKey);

    /* Register under Applications for use in OpenWithList
    */
    _stprintf_s(szRegKey,PATH_MAX-1,TEXT("Software\\Classes\\Applications\\%s"),szExeName);
	REGCREATEKEY(HKEY_CURRENT_USER,szRegKey)
	// state the Open With name outright; otherwise the shell reuses whatever it
	// cached in MuiCache from an earlier build at this path
	REGSETVALUE(hKey,TEXT("FriendlyAppName"),REG_SZ,SNES9XWAPPNAME,(lstrlen(SNES9XWAPPNAME) + 1) * sizeof(TCHAR))
	RegCloseKey(hKey);

    _stprintf_s(szRegKey,PATH_MAX-1,TEXT("Software\\Classes\\Applications\\%s\\shell\\open\\command"),szExeName);
	REGCREATEKEY(HKEY_CURRENT_USER,szRegKey)
	_stprintf_s(szRegKey,PATH_MAX-1,TEXT("\"%s\" \"%%L\""),szExePath);
	REGSETVALUE(hKey,NULL,REG_SZ,szRegKey,(lstrlen(szRegKey) + 1) * sizeof(TCHAR))
	RegCloseKey(hKey);

	return true;
}

bool RegisterExt(TCHAR *ext) {
	LONG	regResult;
	TCHAR	szRegKey[PATH_MAX];
    TCHAR	szExePath[PATH_MAX];
    TCHAR   *szExeName;
	HKEY	hKey;

    if(!ext || ext==TEXT('\0'))
        return false;

    GetModuleFileName(NULL, szExePath, PATH_MAX);
    szExeName = PathFindFileName(szExePath);

    // a type the user unticked is actively removed, not merely skipped
    if (!ExtTypeEnabled(ext))
    {
        UnregisterExt(ext, szExeName);
        return true;
    }

    /* Register .ext as S9x capability (for Default Programs)
    */
    const TCHAR *progid = ProgIdForExt(ext);

    REGCREATEKEY(HKEY_CURRENT_USER,SNES9XWCAPSKEY TEXT("\\FileAssociations"))
	_stprintf_s(szRegKey,PATH_MAX-1,TEXT(".%s"),ext);
	REGSETVALUE(hKey,szRegKey,REG_SZ,progid,(lstrlen(progid) + 1) * sizeof(TCHAR))
	RegCloseKey(hKey);

    /* Register in OpenWithList - will not be taken as default icon, necessary for Jump List
    */
	_stprintf(szRegKey,TEXT("Software\\Classes\\.%s\\OpenWithList\\%s"),ext,szExeName);
	REGCREATEKEY(HKEY_CURRENT_USER,szRegKey)
	RegCloseKey(hKey);

    /* Advertise the ProgID against the extension, then claim the type outright
       when nobody else has. Without the claim the ProgID exists but nothing
       points at it, so the shell shows no icon and no default verb.
    */
	_stprintf_s(szRegKey,PATH_MAX-1,TEXT("Software\\Classes\\.%s\\OpenWithProgids"),ext);
	REGCREATEKEY(HKEY_CURRENT_USER,szRegKey)
	REGSETVALUE(hKey,progid,REG_NONE,TEXT(""),0)
	RegCloseKey(hKey);

	if (ExtMayClaimType(ext) && ExtIsUnclaimed(ext))
	{
		_stprintf_s(szRegKey,PATH_MAX-1,TEXT("Software\\Classes\\.%s"),ext);
		REGCREATEKEY(HKEY_CURRENT_USER,szRegKey)
		REGSETVALUE(hKey,NULL,REG_SZ,progid,(lstrlen(progid) + 1) * sizeof(TCHAR))
		RegCloseKey(hKey);
	}

	return true;
}

void RegisterExts(void) {
	ExtList *curr=valid_ext;
	// walk to the end -- stopping at curr->next dropped the final extension
	while(curr!=NULL) {
		RegisterExt(curr->extension);
		curr=curr->next;
	}

	// tell Explorer to re-read the types it just gained
	TCHAR szExePath[PATH_MAX];
	GetModuleFileName(NULL, szExePath, PATH_MAX);
	S9xNotifyShellIconChanged(szExePath);
}

void ClearExts(void)
{
	ExtList* temp;
	ExtList* curr=valid_ext;
	while(curr!=NULL)
	{
		temp=curr->next;
		if(curr->extension)
			delete [] curr->extension;
		delete curr;
		curr=temp;
	}
	valid_ext=NULL;

}

// Valid.Ext predates Game Boy support. Top up older files in place rather than
// rewriting them, so extensions the user added by hand survive the upgrade.
static void TopUpExtFile(void)
{
	static const char *needed[] = { "gb", "gbc", "cue", "iso" };
	bool found[_countof(needed)] = {};
	char buffer[MAX_PATH+2];

	ifstream in("Valid.Ext", ios::in);
	if(!in.is_open())
		return;			// absent: MakeExtFile writes a complete list anyway
	while(in.getline(buffer, MAX_PATH+2))
	{
		size_t len = strlen(buffer);
		if(len < 2)
			continue;
		buffer[len-1] = '\0';	// drop the trailing compressed flag
		for(size_t i = 0; i < _countof(needed); i++)
			if(0 == _stricmp(buffer, needed[i]))
				found[i] = true;
	}
	in.close();

	bool complete = true;
	for(size_t i = 0; i < _countof(needed); i++)
		complete = complete && found[i];
	if(complete)
		return;

	// a file left without a trailing newline would fuse with the first append
	bool needsNewline = false;
	ifstream tail("Valid.Ext", ios::in|ios::binary|ios::ate);
	if(tail.is_open() && tail.tellg() > 0)
	{
		char last = '\n';
		tail.seekg(-1, ios::end);
		tail.get(last);
		needsNewline = (last != '\n');
	}
	tail.close();

	SetFileAttributes(TEXT("Valid.Ext"), FILE_ATTRIBUTE_ARCHIVE);
	ofstream out("Valid.Ext", ios::app);
	if(out.is_open())
	{
		if(needsNewline)
			out<<endl;
		for(size_t i = 0; i < _countof(needed); i++)
			if(!found[i])
				out<<needed[i]<<"N"<<endl;
		out.close();
	}
	SetFileAttributes(TEXT("Valid.Ext"), FILE_ATTRIBUTE_ARCHIVE|FILE_ATTRIBUTE_READONLY);
}

void LoadExts(void)
{
	char buffer[MAX_PATH+2];
	if(valid_ext!=NULL)
	{
		ClearExts();
	}
	TopUpExtFile();
	ExtList* curr;
	valid_ext=new ExtList;
	curr=valid_ext;
	memset(curr, 0, sizeof(ExtList));
	ifstream in;

#if (((defined(_MSC_VER) && _MSC_VER >= 1300)) || defined(__MINGW32__))
	in.open("Valid.Ext", ios::in);
#else
	in.open("Valid.Ext", ios::in|ios::nocreate);
#endif
	if (!in.is_open())
	{
		in.clear();
		MakeExtFile();
	#if (((defined(_MSC_VER) && _MSC_VER >= 1300)) || defined(__MINGW32__))
		in.open("Valid.Ext", ios::in);
	#else
		in.open("Valid.Ext", ios::in|ios::nocreate);
	#endif
		if(!in.is_open())
		{
			MessageBox(GUI.hWnd, _L(TEXT("Fatal Error: The File \"Valid.Ext\" could not be found or created.")), _L(TEXT("Error")), MB_ICONERROR|MB_OK);
			PostQuitMessage(-1);
		}
	}

	do
	{
		buffer[0]='\0';
		in.getline(buffer,MAX_PATH+2);
		if((*buffer)!='\0')
		{
			curr->next=new ExtList;
			curr=curr->next;
			memset(curr, 0, sizeof(ExtList));
			if(_strnicmp(buffer+strlen(buffer)-1, "Y", 1)==0)
				curr->compressed=true;
			if(strlen(buffer)>1)
			{
				curr->extension=new TCHAR[strlen(buffer)];
				_tcsncpy(curr->extension, _tFromChar(buffer), strlen(buffer)-1);
				curr->extension[strlen(buffer)-1]='\0';
			}
			else curr->extension=NULL;
		}
	}
	while(!in.eof());
	in.close();
	curr=valid_ext;
	valid_ext=valid_ext->next;
	delete curr;

	if (GUI.AddToRegistry)
	{
		RegisterProgid();
		RegisterExts();
	}
}

void MakeExtFile(void)
{
	ofstream out;
	out.open("Valid.Ext");

	out<<"smcN"<<endl;
#ifdef UNZIP_SUPPORT
	out<<"zipY"<<endl;
	out<<"msu1Y"<<endl;
#endif
	out<<"gzY"<<endl;
	out<<"swcN"<<endl;
	out<<"figN"<<endl;
	out<<"sfcN"<<endl;
	out<<"gbN"<<endl;
	out<<"gbcN"<<endl;
	out<<"bsN"<<endl;
	out<<"jmaY"<<endl;
	out << "stN" << endl;
	out << "cueN" << endl;		// Super Disc CD images
	out << "isoN" << endl;
	out.close();
	SetFileAttributes(TEXT("Valid.Ext"), FILE_ATTRIBUTE_ARCHIVE|FILE_ATTRIBUTE_READONLY);
};
#ifdef NETPLAY_SUPPORT
INT_PTR CALLBACK DlgNPOptions(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	TCHAR defPort[5];
	WORD chkLength;
	if(Settings.Port==0)
	{
		_itot(1996,defPort,10);
	}
	else
	{
		_itot(Settings.Port,defPort,10);
	}

	switch (msg)
	{
	case WM_INITDIALOG:
		LocalizeDialog(hDlg);
		WinRefreshDisplay();
		SetWindowText(hDlg,NPOPT_TITLE);
		SetDlgItemText(hDlg,IDC_LABEL_PORTNUM,NPOPT_LABEL_PORTNUM);
		SetDlgItemText(hDlg,IDC_LABEL_PAUSEINTERVAL,NPOPT_LABEL_PAUSEINTERVAL);
		SetDlgItemText(hDlg,IDC_LABEL_PAUSEINTERVAL_TEXT,NPOPT_LABEL_PAUSEINTERVAL_TEXT);
		SetDlgItemText(hDlg,IDC_LABEL_MAXSKIP,NPOPT_LABEL_MAXSKIP);
		SetDlgItemText(hDlg,IDC_SYNCBYRESET,NPOPT_SYNCBYRESET);
		SetDlgItemText(hDlg,IDC_SENDROM,NPOPT_SENDROM);
		SetDlgItemText(hDlg,IDC_ACTASSERVER,NPOPT_ACTASSERVER);
		SetDlgItemText(hDlg,IDC_PORTNUMBLOCK,NPOPT_PORTNUMBLOCK);
		SetDlgItemText(hDlg,IDC_CLIENTSETTINGSBLOCK,NPOPT_CLIENTSETTINGSBLOCK);
		SetDlgItemText(hDlg,IDC_SERVERSETTINGSBLOCK,NPOPT_SERVERSETTINGSBLOCK);
		SetDlgItemText(hDlg,IDOK,BUTTON_OK);
		SetDlgItemText(hDlg,IDCANCEL,BUTTON_CANCEL);

		SendDlgItemMessage(hDlg, IDC_PORTNUMBERA, WM_SETTEXT, 0, (LPARAM)defPort);
		if(Settings.NetPlayServer)
		{
			SendDlgItemMessage(hDlg, IDC_ACTASSERVER, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);
		}
		if(NPServer.SendROMImageOnConnect)
		{
			SendDlgItemMessage(hDlg, IDC_SENDROM, BM_SETCHECK, BST_CHECKED,0);
		}

		if(NPServer.SyncByReset)
		{
			SendDlgItemMessage(hDlg, IDC_SYNCBYRESET, BM_SETCHECK, BST_CHECKED,0);
		}
		SendDlgItemMessage(hDlg, IDC_MAXSPIN, UDM_SETRANGE,0,MAKELPARAM((short)60,(short)0));
		SendDlgItemMessage(hDlg, IDC_MAXSPIN, UDM_SETPOS,0,MAKELONG(NetPlay.MaxFrameSkip,0));
		SendDlgItemMessage(hDlg, IDC_PAUSESPIN, UDM_SETRANGE,0,MAKELONG(30,0));
		SendDlgItemMessage(hDlg, IDC_PAUSESPIN, UDM_SETPOS,0,MAKELONG(NetPlay.MaxBehindFrameCount,0));
		return TRUE;
	case WM_PAINT:
		{
			PAINTSTRUCT ps;
			BeginPaint (hDlg, &ps);

			EndPaint (hDlg, &ps);
		}
		return true;

	case WM_COMMAND:
		switch(LOWORD(wParam))
		{
		case IDOK:
			{
				NetPlay.MaxFrameSkip=(uint32)SendDlgItemMessage(hDlg, IDC_MAXSPIN, UDM_GETPOS,0,0);
				NetPlay.MaxBehindFrameCount=(uint32)SendDlgItemMessage(hDlg, IDC_PAUSESPIN, UDM_GETPOS,0,0);
				chkLength=(WORD)SendDlgItemMessage(hDlg,IDC_PORTNUMBERA,EM_LINELENGTH,0,0);
				*((LPWORD)defPort) = chkLength;
				SendDlgItemMessage(hDlg,IDC_PORTNUMBERA,EM_GETLINE,0,(LPARAM)defPort);
				if(_ttoi(defPort)<1024||_ttoi(defPort)>65535)
				{
					MessageBox(hDlg,_L(TEXT("Port Number needs to be betweeb 1024 and 65535")),_L(TEXT("Error")),MB_OK);
					break;
				}
				else
				{
					Settings.Port = _ttoi(defPort);
				}
				//MessageBox(hDlg,defPort,defPort,MB_OK);
				Settings.NetPlayServer = IsDlgButtonChecked(hDlg,IDC_ACTASSERVER);
				NPServer.SendROMImageOnConnect = IsDlgButtonChecked(hDlg,IDC_SENDROM);
				NPServer.SyncByReset = IsDlgButtonChecked(hDlg,IDC_SYNCBYRESET);

				EndDialog(hDlg,0);
				WinSaveConfigFile();
				return TRUE;
			}
		case IDCANCEL:
			{
				EndDialog(hDlg,0);
				return TRUE;
			}
		}
	}
	return FALSE;
}
#endif

#ifdef KAILLERA_SUPPORT
static void KailleraServerDlgUpdateStatus(HWND hDlg)
{
	bool running = KailleraServerIsRunning();
	SetDlgItemText(hDlg, IDC_KAILLERA_START_STOP,
		running ? _L(TEXT("Stop Server")) : _L(TEXT("Start Server")));

	if (running)
	{
		// Show IP and port in the status line
		char hostName[256] = {};
		char ipStr[64] = "127.0.0.1";
		gethostname(hostName, sizeof(hostName));
		struct hostent *he = gethostbyname(hostName);
		if (he && he->h_addr_list[0])
		{
			struct in_addr addr;
			memcpy(&addr, he->h_addr_list[0], sizeof(addr));
			strncpy(ipStr, inet_ntoa(addr), sizeof(ipStr) - 1);
		}
		BOOL ok;
		int port = GetDlgItemInt(hDlg, IDC_KAILLERA_PORT, &ok, FALSE);
		if (!ok) port = KAILLERA_SERVER_PORT;

		TCHAR statusBuf[256];
		_sntprintf(statusBuf, 256, _L(TEXT("Server is RUNNING at %s:%d")), (wchar_t *)_tFromChar(ipStr), port);
		statusBuf[255] = 0;
		SetDlgItemText(hDlg, IDC_KAILLERA_STATUS, statusBuf);
	}
	else
	{
		SetDlgItemText(hDlg, IDC_KAILLERA_STATUS, _L(TEXT("Server is stopped.")));
	}

	// Disable settings while running
	EnableWindow(GetDlgItem(hDlg, IDC_KAILLERA_SERVER_NAME), !running);
	EnableWindow(GetDlgItem(hDlg, IDC_KAILLERA_PORT), !running);
	EnableWindow(GetDlgItem(hDlg, IDC_KAILLERA_PORT_SPIN), !running);
	EnableWindow(GetDlgItem(hDlg, IDC_KAILLERA_MAX_CLIENTS), !running);
	EnableWindow(GetDlgItem(hDlg, IDC_KAILLERA_MAX_CLIENTS_SPIN), !running);
}

static void KailleraServerDlgRefreshLog(HWND hDlg)
{
	// Read last lines from kaillera_server.log
	FILE *f = fopen("kaillera_server.log", "r");
	if (!f)
	{
		SetDlgItemText(hDlg, IDC_KAILLERA_LOG, _L(TEXT("(no log file)")));
		return;
	}

	// Read entire file and keep last ~2KB
	char buf[4096] = {};
	int total = 0;
	int ch;
	while ((ch = fgetc(f)) != EOF && total < (int)sizeof(buf) - 1)
		buf[total++] = (char)ch;
	fclose(f);
	buf[total] = '\0';

	// Show last portion if too long
	const char *start = buf;
	if (total > 2000)
		start = buf + total - 2000;

	// Convert \n to \r\n for the edit control
	TCHAR display[4096];
	int dpos = 0;
	for (const char *p = start; *p && dpos < 4090; p++)
	{
		if (*p == '\n' && (p == start || *(p-1) != '\r'))
			display[dpos++] = '\r';
		display[dpos++] = (TCHAR)*p;
	}
	display[dpos] = '\0';

	SetDlgItemText(hDlg, IDC_KAILLERA_LOG, display);

	// Scroll to bottom
	HWND hLog = GetDlgItem(hDlg, IDC_KAILLERA_LOG);
	SendMessage(hLog, EM_SETSEL, dpos, dpos);
	SendMessage(hLog, EM_SCROLLCARET, 0, 0);
}

INT_PTR CALLBACK DlgKailleraServer(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
	case WM_INITDIALOG:
		LocalizeDialog(hDlg);
		SetDlgItemText(hDlg, IDC_KAILLERA_SERVER_NAME, TEXT("SuperSnes9x Kaillera Server"));
		SetDlgItemInt(hDlg, IDC_KAILLERA_PORT, KAILLERA_SERVER_PORT, FALSE);
		SetDlgItemInt(hDlg, IDC_KAILLERA_MAX_CLIENTS, 8, FALSE);
		SetDlgItemText(hDlg, IDC_KAILLERA_LOCATION, TEXT(""));
		SetDlgItemText(hDlg, IDC_KAILLERA_MOTD, TEXT("Welcome!\r\nPowered by SuperSnes9x Kaillera"));

		SendDlgItemMessage(hDlg, IDC_KAILLERA_PORT_SPIN, UDM_SETRANGE, 0, MAKELPARAM(65535, 1024));
		SendDlgItemMessage(hDlg, IDC_KAILLERA_MAX_CLIENTS_SPIN, UDM_SETRANGE, 0, MAKELPARAM(8, 2));

		KailleraServerDlgUpdateStatus(hDlg);
		KailleraServerDlgRefreshLog(hDlg);

		// Set a timer to refresh the log every 2 seconds
		SetTimer(hDlg, 1, 2000, NULL);
		return TRUE;

	case WM_TIMER:
		if (wParam == 1)
		{
			KailleraServerDlgRefreshLog(hDlg);
			KailleraServerDlgUpdateStatus(hDlg);
		}
		return TRUE;

	case WM_COMMAND:
		switch (LOWORD(wParam))
		{
		case IDC_KAILLERA_START_STOP:
			if (KailleraServerIsRunning())
			{
				KailleraServerUnpublish();
				KailleraServerStop();
			}
			else
			{
				BOOL ok;
				uint16_t port = (uint16_t)GetDlgItemInt(hDlg, IDC_KAILLERA_PORT, &ok, FALSE);
				if (!ok || port == 0) port = KAILLERA_SERVER_PORT;

				TCHAR nameW[128];
				GetDlgItemText(hDlg, IDC_KAILLERA_SERVER_NAME, nameW, 128);
				const char *name = _tToChar(nameW);
				char nameBuf[128];
				if (!name || name[0] == '\0')
					strcpy(nameBuf, "SuperSnes9x Kaillera Server");
				else
				{
					strncpy(nameBuf, name, sizeof(nameBuf) - 1);
					nameBuf[sizeof(nameBuf) - 1] = '\0';
				}

				if (!KailleraServerStart(port, nameBuf))
				{
					MessageBox(hDlg, _L(TEXT("Failed to start server.\nPort may already be in use.")),
						_L(TEXT("Kaillera Server")), MB_OK | MB_ICONERROR);
				}
				else
				{
					// Set MOTD
					TCHAR motdW[1024];
					GetDlgItemText(hDlg, IDC_KAILLERA_MOTD, motdW, 1024);
					const char *motd = _tToChar(motdW);
					KailleraServerSetMOTD(motd ? motd : "");
				}
				if (KailleraServerIsRunning() && IsDlgButtonChecked(hDlg, IDC_KAILLERA_PUBLISH) == BST_CHECKED)
				{
					TCHAR locW[64];
					GetDlgItemText(hDlg, IDC_KAILLERA_LOCATION, locW, 64);
					const char *loc = _tToChar(locW);
					KailleraServerPublish(loc ? loc : "");
				}
			}
			S9xRestoreWindowTitle();
			KailleraServerDlgUpdateStatus(hDlg);
			KailleraServerDlgRefreshLog(hDlg);
			return TRUE;

		case IDCANCEL:
			KillTimer(hDlg, 1);
			EndDialog(hDlg, 0);
			return TRUE;
		}
		break;

	case WM_DESTROY:
		KillTimer(hDlg, 1);
		break;
	}
	return FALSE;
}

// The client writes its status line in English, off the UI thread. Here it is
// matched back to the format it came from and rebuilt in the language in use;
// a line that matches none is looked up whole.
static void KCStatusText(const char *msg, TCHAR *out, int len)
{
    int a = 0, b = 0, c = 0, end = 0;
    char host[128] = {};
    const size_t n = strlen(msg);
    static const char createdHead[] = "Created game '";
    const size_t headLen = sizeof(createdHead) - 1;

    if (sscanf(msg, "Connected to server (%d users, %d games)%n", &a, &b, &end) == 2 && (size_t)end == n)
        _sntprintf(out, len, _L(TEXT("Connected to server (%d users, %d games)")), a, b);
    else if (sscanf(msg, "Game room: %d/%d players%n", &a, &b, &end) == 2 && (size_t)end == n)
        _sntprintf(out, len, _L(TEXT("Game room: %d/%d players")), a, b);
    else if (sscanf(msg, "Game starting! Player %d of %d (delay=%d)%n", &a, &b, &c, &end) == 3 && (size_t)end == n)
        _sntprintf(out, len, _L(TEXT("Game starting! Player %d of %d (delay=%d)")), a, b, c);
    else if (sscanf(msg, "Game started! Playing as Player %d%n", &a, &end) == 1 && (size_t)end == n)
        _sntprintf(out, len, _L(TEXT("Game started! Playing as Player %d")), a);
    else if (sscanf(msg, "Connecting to %127[^:]:%d...%n", host, &a, &end) == 2 && (size_t)end == n)
        _sntprintf(out, len, _L(TEXT("Connecting to %s:%d...")), (TCHAR *)_tFromChar(host), a);
    else if (n > headLen + 1 && strncmp(msg, createdHead, headLen) == 0 && msg[n - 1] == '\'')
    {
        std::string game(msg + headLen, n - headLen - 1);
        _sntprintf(out, len, _L(TEXT("Created game '%s'")), (TCHAR *)_tFromChar(game.c_str()));
    }
    else
        lstrcpyn(out, _L(_tFromChar(msg)), len);
    out[len - 1] = 0;
}

static void KCUpdateUI(HWND hDlg)
{
    KClientState st = KailleraClientGetState();
    bool connected = (st >= KCLIENT_CONNECTED);
    bool inRoom = (st >= KCLIENT_IN_GAME_ROOM);
    bool playing = (st == KCLIENT_PLAYING);

    bool connecting = (st == KCLIENT_CONNECTING || st == KCLIENT_LOGGING_IN);
    EnableWindow(GetDlgItem(hDlg, IDC_KC_SERVER_IP), !connected && !connecting);
    EnableWindow(GetDlgItem(hDlg, IDC_KC_USERNAME), !connected && !connecting);
    EnableWindow(GetDlgItem(hDlg, IDC_KC_CONNECT), !connected && !connecting);
    EnableWindow(GetDlgItem(hDlg, IDC_KC_DISCONNECT), connected || connecting);
    EnableWindow(GetDlgItem(hDlg, IDC_KC_TIMEOUT), !connected && !connecting);
    EnableWindow(GetDlgItem(hDlg, IDC_KC_CREATE), connected && !inRoom);
    {
        bool canJoin = false;
        if (connected && !inRoom) {
            HWND hList = GetDlgItem(hDlg, IDC_KC_GAMELIST);
            int sel = (int)SendMessage(hList, LB_GETCURSEL, 0, 0);
            if (sel >= 0 && sel < KClient.numGames) {
                canJoin = (KClient.games[sel].status == 0 &&
                           KClient.games[sel].numPlayers < KClient.games[sel].maxPlayers);
            }
        }
        EnableWindow(GetDlgItem(hDlg, IDC_KC_JOIN), canJoin);
    }
    EnableWindow(GetDlgItem(hDlg, IDC_KC_START), inRoom && KClient.isOwner && !playing);
    EnableWindow(GetDlgItem(hDlg, IDC_KC_LEAVE), inRoom && !playing && !KClient.isOwner);
    EnableWindow(GetDlgItem(hDlg, IDC_KC_CHATINPUT), connected);
    EnableWindow(GetDlgItem(hDlg, IDC_KC_CHATSEND), connected);
    EnableWindow(GetDlgItem(hDlg, IDC_KC_ROMLIST), connected && !inRoom);

    // Clear lists when disconnected
    if (!connected && !connecting) {
        HWND hList = GetDlgItem(hDlg, IDC_KC_GAMELIST);
        if (SendMessage(hList, LB_GETCOUNT, 0, 0) > 0)
            SendMessage(hList, LB_RESETCONTENT, 0, 0);
        HWND hUsers = GetDlgItem(hDlg, IDC_KC_USERLIST);
        if (SendMessage(hUsers, LB_GETCOUNT, 0, 0) > 0)
            SendMessage(hUsers, LB_RESETCONTENT, 0, 0);
    }

    if (KClient.statusUpdated) {
        // Update game list
        HWND hList = GetDlgItem(hDlg, IDC_KC_GAMELIST);
        SendMessage(hList, LB_RESETCONTENT, 0, 0);
        for (int i = 0; i < KClient.numGames; i++) {
            TCHAR item[300];
            _sntprintf_s(item, _countof(item), _TRUNCATE, TEXT("%s (%s) [%d/%d] %s"),
                (wchar_t *)_tFromChar(KClient.games[i].gameName),
                (wchar_t *)_tFromChar(KClient.games[i].ownerName),
                KClient.games[i].numPlayers,
                KClient.games[i].maxPlayers,
                KClient.games[i].status == 1 ? _L(TEXT("Playing")) : _L(TEXT("Waiting")));
            SendMessage(hList, LB_ADDSTRING, 0, (LPARAM)item);
        }

        // Update user list
        HWND hUsers = GetDlgItem(hDlg, IDC_KC_USERLIST);
        SendMessage(hUsers, LB_RESETCONTENT, 0, 0);
        for (int i = 0; i < KClient.numUsers; i++) {
            TCHAR item[200];
            _stprintf(item, TEXT("%s (%dms)"),
                (wchar_t *)_tFromChar(KClient.allUsers[i].username),
                KClient.allUsers[i].ping);
            SendMessage(hUsers, LB_ADDSTRING, 0, (LPARAM)item);
        }

        // Update status
        TCHAR statusText[512];
        KCStatusText(KClient.statusMsg, statusText, 512);
        SetDlgItemText(hDlg, IDC_KC_STATUS, statusText);
        KClient.statusUpdated = false;
    }

    // Update chat log
    if (KClient.chatUpdated) {
        // Convert \n to \r\n for the edit control
        const char *src = KClient.chatLog;
        TCHAR display[8192];
        int dpos = 0;
        for (; *src && dpos < 8180; src++) {
            if (*src == '\n') display[dpos++] = '\r';
            display[dpos++] = (TCHAR)*src;
        }
        display[dpos] = '\0';
        SetDlgItemText(hDlg, IDC_KC_CHATLOG, display);
        // Scroll to bottom
        HWND hChat = GetDlgItem(hDlg, IDC_KC_CHATLOG);
        SendMessage(hChat, EM_SETSEL, dpos, dpos);
        SendMessage(hChat, EM_SCROLLCARET, 0, 0);
        KClient.chatUpdated = false;
    }

    if (KClient.errorMsg[0]) {
        char errCopy[256];
        strncpy(errCopy, KClient.errorMsg, sizeof(errCopy) - 1);
        errCopy[sizeof(errCopy) - 1] = '\0';
        KClient.errorMsg[0] = '\0'; // clear BEFORE showing MessageBox
        MessageBox(hDlg, _tFromChar(errCopy), _L(TEXT("Kaillera")), MB_OK | MB_ICONERROR);
    }
}

static bool IsSNESRom(const TCHAR *filename)
{
    const TCHAR *ext = _tcsrchr(filename, TEXT('.'));
    if (!ext) return false;
    ext++;
    return (_tcsicmp(ext, TEXT("smc")) == 0 || _tcsicmp(ext, TEXT("sfc")) == 0 ||
            _tcsicmp(ext, TEXT("fig")) == 0 || _tcsicmp(ext, TEXT("swc")) == 0 ||
            _tcsicmp(ext, TEXT("zip")) == 0 || _tcsicmp(ext, TEXT("7z")) == 0 ||
            _tcsicmp(ext, TEXT("gz")) == 0);
}

static void KCPopulateRomList(HWND hDlg)
{
    HWND hCombo = GetDlgItem(hDlg, IDC_KC_ROMLIST);
    SendMessage(hCombo, CB_RESETCONTENT, 0, 0);

    // Add currently loaded ROM first
    int selIdx = -1;
    if (!Settings.StopEmulation && Memory.ROMName[0]) {
        TCHAR name[256];
        _sntprintf_s(name, _countof(name), _TRUNCATE, _L(TEXT("%s (loaded)")), (wchar_t *)_tFromChar(Memory.ROMName));
        int idx = (int)SendMessage(hCombo, CB_ADDSTRING, 0, (LPARAM)name);
        SendMessage(hCombo, CB_SETITEMDATA, idx, (LPARAM)0); // tag: 0 = loaded ROM
        selIdx = idx;
    }

    // Scan ROM directory
    TCHAR searchPath[MAX_PATH];
    _stprintf(searchPath, TEXT("%s\\*"), GUI.RomDir);
    WIN32_FIND_DATA fd;
    HANDLE hFind = FindFirstFile(searchPath, &fd);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            if (!IsSNESRom(fd.cFileName)) continue;

            // Strip extension for display name
            TCHAR display[256];
            _tcscpy(display, fd.cFileName);
            TCHAR *dot = _tcsrchr(display, TEXT('.'));
            if (dot) *dot = '\0';

            // Skip if same as loaded ROM
            if (!Settings.StopEmulation && Memory.ROMName[0]) {
                const char *dispChar = _tToChar(display);
                if (strcmp(dispChar, Memory.ROMName) == 0) continue;
            }

            int idx = (int)SendMessage(hCombo, CB_ADDSTRING, 0, (LPARAM)display);
            SendMessage(hCombo, CB_SETITEMDATA, idx, (LPARAM)1); // tag: 1 = from directory
        } while (FindNextFile(hFind, &fd));
        FindClose(hFind);
    }

    if (selIdx >= 0)
        SendMessage(hCombo, CB_SETCURSEL, selIdx, 0);
    else if (SendMessage(hCombo, CB_GETCOUNT, 0, 0) > 0)
        SendMessage(hCombo, CB_SETCURSEL, 0, 0);
}

static KServerListEntry kServerList[KAILLERA_MAX_SERVERS];
static int kServerListCount = 0;
static HWND kServerDlgHwnd = NULL;
static volatile bool kServerListFetching = false;
static int kSortColumn = -1;
static bool kSortAscending = true;

// Fake entry used for localhost in sort comparisons
static KServerListEntry kLocalhostEntry = { "Localhost", "127.0.0.1", 27888, 0, 8, 0, "Snes9x", "Localhost", 0 };
static volatile bool kLocalhostDetected = false;

static void KCPopulateServerListView(HWND hDlg)
{
    HWND hLV = GetDlgItem(hDlg, IDC_KC_SERVERLIST);
    ListView_DeleteAllItems(hLV);

    // Add Localhost if detected by the background thread
    if (kLocalhostDetected) {
        TCHAR displayName[256];
        TCHAR usersStr[16];
        if (KailleraServerIsRunning()) {
            const char *srvName = KailleraServerGetName();
            _sntprintf_s(displayName, _countof(displayName), _TRUNCATE, _L(TEXT("%s (Localhost)")), (wchar_t *)_tFromChar(srvName));
            int users, maxUsers, games;
            KailleraServerGetStats(&users, &maxUsers, &games);
            _stprintf(usersStr, TEXT("%d/%d"), users, maxUsers);
            kLocalhostEntry.users = users;
            kLocalhostEntry.maxUsers = maxUsers;
        } else {
            lstrcpyn(displayName, _L(TEXT("Localhost")), _countof(displayName));
            _tcscpy(usersStr, TEXT("-"));
        }
        LVITEM lvi = {};
        lvi.mask = LVIF_TEXT | LVIF_PARAM;
        lvi.iItem = 0;
        lvi.lParam = (LPARAM)-1;
        lvi.pszText = displayName;
        int idx = ListView_InsertItem(hLV, &lvi);
        ListView_SetItemText(hLV, idx, 1, (TCHAR *)TEXT("Localhost"));
        ListView_SetItemText(hLV, idx, 2, (TCHAR *)TEXT("0"));
        ListView_SetItemText(hLV, idx, 3, (TCHAR *)TEXT("Snes9x"));
        ListView_SetItemText(hLV, idx, 4, usersStr);
    }

    for (int i = 0; i < kServerListCount; i++) {
        LVITEM lvi = {};
        lvi.mask = LVIF_TEXT | LVIF_PARAM;
        lvi.iItem = i;
        lvi.lParam = (LPARAM)i; // index into kServerList
        lvi.pszText = (TCHAR *)_tFromChar(kServerList[i].name);
        int idx = ListView_InsertItem(hLV, &lvi);

        ListView_SetItemText(hLV, idx, 1, (TCHAR *)_tFromChar(kServerList[i].location));

        TCHAR pingStr[16];
        _stprintf(pingStr, TEXT("%d"), kServerList[i].ping);
        ListView_SetItemText(hLV, idx, 2, pingStr);

        ListView_SetItemText(hLV, idx, 3, (TCHAR *)_tFromChar(kServerList[i].version));

        TCHAR usersStr[16];
        _stprintf(usersStr, TEXT("%d/%d"), kServerList[i].users, kServerList[i].maxUsers);
        ListView_SetItemText(hLV, idx, 4, usersStr);
    }
}

// WM_USER+100: server list fetched, populate all rows
// WM_USER+101: wParam = server index that was just pinged, update its ping cell

static void KCUpdateServerPing(HWND hDlg, int serverIdx)
{
    HWND hLV = GetDlgItem(hDlg, IDC_KC_SERVERLIST);
    int itemCount = ListView_GetItemCount(hLV);
    for (int i = 0; i < itemCount; i++) {
        LVITEM lvi = {};
        lvi.mask = LVIF_PARAM;
        lvi.iItem = i;
        ListView_GetItem(hLV, &lvi);
        if ((int)lvi.lParam == serverIdx) {
            TCHAR pingStr[16];
            _stprintf(pingStr, TEXT("%d"), kServerList[serverIdx].ping);
            ListView_SetItemText(hLV, i, 2, pingStr);
            break;
        }
    }
}

static void KCDetectLocalhost()
{
    if (KailleraServerIsRunning()) {
        kLocalhostDetected = true;
    } else {
        KServerListEntry probe = {};
        strcpy(probe.ip, "127.0.0.1");
        probe.port = 27888;
        probe.ping = 999;
        KailleraPingServer(&probe);
        kLocalhostDetected = (probe.ping < 999);
    }
}

static unsigned __stdcall KCFetchServerListThread(void *param)
{
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);

    kServerListCount = KailleraFetchServerList(kServerList, KAILLERA_MAX_SERVERS);

    // Detect localhost before first populate so it shows immediately
    KCDetectLocalhost();

    // Show all servers immediately (with ping=999)
    if (kServerDlgHwnd)
        PostMessage(kServerDlgHwnd, WM_USER + 100, 0, 0);

    // Ping loop: ping all servers, then wait 30s and repeat
    // Stops when connected to a server or dialog closes
    while (kServerListFetching && kServerDlgHwnd)
    {
        KCDetectLocalhost();

        for (int i = 0; i < kServerListCount && kServerListFetching; i++) {
            KailleraPingServer(&kServerList[i]);
            if (kServerDlgHwnd)
                PostMessage(kServerDlgHwnd, WM_USER + 101, (WPARAM)i, 0);
        }

        // Update status after a full round
        if (kServerDlgHwnd)
            PostMessage(kServerDlgHwnd, WM_USER + 100, 1, 0);

        // Stop pinging if connected to a server
        if (KailleraClientIsConnected())
            break;

        // Wait 30 seconds before re-pinging (check every second for early exit)
        for (int s = 0; s < 30 && kServerListFetching && kServerDlgHwnd; s++)
            Sleep(1000);
    }

    kServerListFetching = false;
    WSACleanup();
    return 0;
}

static void KCRefreshServerList(HWND hDlg)
{
    if (kServerListFetching) return;

    SetDlgItemText(hDlg, IDC_KC_STATUS, _L(TEXT("Refreshing server list...")));
    EnableWindow(GetDlgItem(hDlg, IDC_KC_REFRESH), FALSE);

    kServerDlgHwnd = hDlg;
    kServerListFetching = true;

    unsigned tid;
    HANDLE hThread = (HANDLE)_beginthreadex(NULL, 0, KCFetchServerListThread, NULL, 0, &tid);
    if (hThread)
        CloseHandle(hThread);
    else {
        kServerListFetching = false;
        EnableWindow(GetDlgItem(hDlg, IDC_KC_REFRESH), TRUE);
    }
}

static int CALLBACK KCServerListCompare(LPARAM lp1, LPARAM lp2, LPARAM sortParam)
{
    int i1 = (int)lp1, i2 = (int)lp2;
    KServerListEntry &a = (i1 == -1) ? kLocalhostEntry : kServerList[i1];
    KServerListEntry &b = (i2 == -1) ? kLocalhostEntry : kServerList[i2];
    if (i1 != -1 && (i1 < 0 || i1 >= kServerListCount)) return 0;
    if (i2 != -1 && (i2 < 0 || i2 >= kServerListCount)) return 0;
    int result = 0;
    switch (kSortColumn) {
    case 0: result = _stricmp(a.name, b.name); break;
    case 1: result = _stricmp(a.location, b.location); break;
    case 2: result = (int)a.ping - (int)b.ping; break;
    case 3: result = _stricmp(a.version, b.version); break;
    case 4: result = a.users - b.users; break;
    default: result = 0;
    }
    return kSortAscending ? result : -result;
}

static void KCInitServerListView(HWND hDlg)
{
    HWND hLV = GetDlgItem(hDlg, IDC_KC_SERVERLIST);
    ListView_SetExtendedListViewStyle(hLV, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);

    LVCOLUMN col = {};
    col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;

    col.cx = 160; col.pszText = (TCHAR *)_L(TEXT("Server Name")); col.iSubItem = 0;
    ListView_InsertColumn(hLV, 0, &col);
    col.cx = 100; col.pszText = (TCHAR *)_L(TEXT("Location")); col.iSubItem = 1;
    ListView_InsertColumn(hLV, 1, &col);
    col.cx = 50;  col.pszText = (TCHAR *)_L(TEXT("Ping")); col.iSubItem = 2;
    ListView_InsertColumn(hLV, 2, &col);
    col.cx = 60;  col.pszText = (TCHAR *)_L(TEXT("Version")); col.iSubItem = 3;
    ListView_InsertColumn(hLV, 3, &col);
    col.cx = 50;  col.pszText = (TCHAR *)_L(TEXT("Users")); col.iSubItem = 4;
    ListView_InsertColumn(hLV, 4, &col);
}

static TCHAR kLastUsername[128] = {};

static void KCUpdateDialogTitle(HWND hDlg)
{
    TCHAR nameW[128];
    GetDlgItemText(hDlg, IDC_KC_USERNAME, nameW, 128);
    TCHAR title[256];
    _sntprintf(title, 256, TEXT("%s - %s"), _L(TEXT("Kaillera Netplay")), nameW);
    title[255] = 0;
    SetWindowText(hDlg, title);
}

INT_PTR CALLBACK DlgKailleraClient(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_INITDIALOG:
    	LocalizeDialog(hDlg);
        {
            WSADATA wsa;
            WSAStartup(MAKEWORD(2, 2), &wsa); // ensure winsock is ready for localhost ping
        }
        SetDlgItemText(hDlg, IDC_KC_SERVER_IP, TEXT("127.0.0.1:27888"));
        if (kLastUsername[0])
        {
            SetDlgItemText(hDlg, IDC_KC_USERNAME, kLastUsername);
        }
        else
        {
            TCHAR defaultName[32];
            srand(GetTickCount());
            _stprintf(defaultName, TEXT("Player%d"), 10000 + rand() % 90000);
            SetDlgItemText(hDlg, IDC_KC_USERNAME, defaultName);
        }
        SetDlgItemInt(hDlg, IDC_KC_TIMEOUT, 10, FALSE);
        KCInitServerListView(hDlg);
        KCPopulateRomList(hDlg);
        KCUpdateUI(hDlg);
        KCUpdateDialogTitle(hDlg);
        SetTimer(hDlg, 1, 500, NULL);
        // Auto-refresh server list if not connected
        if (!KailleraClientIsConnected())
            KCRefreshServerList(hDlg);
        return TRUE;

    case WM_USER + 100:
        // wParam=0: list fetched, populate rows. wParam=1: ping round done.
        // Both repopulate the list (re-checks localhost each time)
        KCPopulateServerListView(hDlg);
        if (wParam == 0) {
            TCHAR status[64];
            _sntprintf(status, 64, _L(TEXT("Found %d servers. Pinging...")), kServerListCount);
            status[63] = 0;
            SetDlgItemText(hDlg, IDC_KC_STATUS, status);
        } else {
            EnableWindow(GetDlgItem(hDlg, IDC_KC_REFRESH), TRUE);
            TCHAR status[64];
            _sntprintf(status, 64, _L(TEXT("Found %d online servers.")), kServerListCount);
            status[63] = 0;
            SetDlgItemText(hDlg, IDC_KC_STATUS, status);
        }
        return TRUE;

    case WM_USER + 101:
        // A single server was pinged, update its row
        KCUpdateServerPing(hDlg, (int)wParam);
        return TRUE;

    case WM_NOTIFY:
    {
        NMHDR *pnm = (NMHDR *)lParam;
        if (pnm->idFrom == IDC_KC_SERVERLIST) {
            if (pnm->code == LVN_COLUMNCLICK) {
                // Sort by clicked column
                NMLISTVIEW *pnmlv = (NMLISTVIEW *)lParam;
                if (kSortColumn == pnmlv->iSubItem)
                    kSortAscending = !kSortAscending;
                else {
                    kSortColumn = pnmlv->iSubItem;
                    kSortAscending = true;
                }
                HWND hLV = GetDlgItem(hDlg, IDC_KC_SERVERLIST);
                ListView_SortItems(hLV, KCServerListCompare, 0);
                return TRUE;
            }
            if (pnm->code == LVN_ITEMCHANGED) {
                // Selection changed - update IP field to match
                NMLISTVIEW *pnmlv = (NMLISTVIEW *)lParam;
                if (pnmlv->uNewState & LVIS_SELECTED) {
                    LVITEM lvi = {};
                    lvi.mask = LVIF_PARAM;
                    lvi.iItem = pnmlv->iItem;
                    ListView_GetItem(GetDlgItem(hDlg, IDC_KC_SERVERLIST), &lvi);
                    int idx = (int)lvi.lParam;
                    if (idx == -1) {
                        // Localhost
                        SetDlgItemText(hDlg, IDC_KC_SERVER_IP, TEXT("127.0.0.1:27888"));
                    } else if (idx >= 0 && idx < kServerListCount) {
                        TCHAR ipPort[80];
                        _stprintf(ipPort, TEXT("%s:%d"),
                            (wchar_t *)_tFromChar(kServerList[idx].ip), kServerList[idx].port);
                        SetDlgItemText(hDlg, IDC_KC_SERVER_IP, ipPort);
                    }
                }
                return TRUE;
            }
            if (pnm->code == NM_DBLCLK) {
                // Double-click to connect
                PostMessage(hDlg, WM_COMMAND, MAKEWPARAM(IDC_KC_CONNECT, BN_CLICKED), 0);
                return TRUE;
            }
        }
        break;
    }

    case WM_TIMER:
        if (wParam == 1) {
            KCUpdateUI(hDlg);

            // Auto-close dialog when game starts to let emulation run
            if (KailleraClientIsPlaying()) {
                GetDlgItemText(hDlg, IDC_KC_USERNAME, kLastUsername, 128);
                KillTimer(hDlg, 1);
                // Post ROM load message to main window
                PostMessage(GUI.hWnd, WM_KAILLERA_GAME_START, 0, (LPARAM)KClient.gameName);
                EndDialog(hDlg, 1);
            }
        }
        return TRUE;

    case WM_COMMAND:
        if (HIWORD(wParam) == EN_CHANGE && LOWORD(wParam) == IDC_KC_USERNAME)
        {
            KCUpdateDialogTitle(hDlg);
            return TRUE;
        }
        switch (LOWORD(wParam))
        {
        case IDC_KC_CONNECT:
        {
            char ipBuf[64] = {};
            uint16_t port = 27888;

            // Use IP from the text field (updated by selection or manual entry)
            {
                // Use manual IP field
                TCHAR ipW[64];
                GetDlgItemText(hDlg, IDC_KC_SERVER_IP, ipW, 64);
                const char *ip = _tToChar(ipW);
                strncpy(ipBuf, ip, sizeof(ipBuf) - 1);
                char *colon = strchr(ipBuf, ':');
                if (colon) {
                    *colon = '\0';
                    port = (uint16_t)atoi(colon + 1);
                }
            }

            TCHAR nameW[128];
            GetDlgItemText(hDlg, IDC_KC_USERNAME, nameW, 128);
            const char *name = _tToChar(nameW);
            char nameBuf[128];
            strncpy(nameBuf, name, sizeof(nameBuf) - 1);
            nameBuf[sizeof(nameBuf) - 1] = '\0';
            if (nameBuf[0] == '\0') strcpy(nameBuf, "Player");

            BOOL okTimeout;
            int timeoutSec = GetDlgItemInt(hDlg, IDC_KC_TIMEOUT, &okTimeout, FALSE);
            if (!okTimeout || timeoutSec < 1) timeoutSec = 10;
            if (timeoutSec > 60) timeoutSec = 60;

            KailleraClientConnect(ipBuf, port, nameBuf, 1, timeoutSec);
            KCUpdateUI(hDlg);
            return TRUE;
        }
        case IDC_KC_REFRESH:
            KCRefreshServerList(hDlg);
            return TRUE;
        case IDC_KC_DISCONNECT:
            KailleraClientDisconnect();
            SendMessage(GetDlgItem(hDlg, IDC_KC_USERLIST), LB_RESETCONTENT, 0, 0);
            SendMessage(GetDlgItem(hDlg, IDC_KC_GAMELIST), LB_RESETCONTENT, 0, 0);
            SetDlgItemText(hDlg, IDC_KC_CHATLOG, TEXT(""));
            KCUpdateUI(hDlg);
            return TRUE;

        case IDC_KC_CREATE:
        {
            HWND hCombo = GetDlgItem(hDlg, IDC_KC_ROMLIST);
            int sel = (int)SendMessage(hCombo, CB_GETCURSEL, 0, 0);
            if (sel < 0) {
                MessageBox(hDlg, _L(TEXT("Select a ROM to create a game.")), _L(TEXT("Kaillera")), MB_OK | MB_ICONWARNING);
                return TRUE;
            }
            TCHAR romNameW[256];
            SendMessage(hCombo, CB_GETLBTEXT, sel, (LPARAM)romNameW);
            // Strip " (loaded)" suffix if present
            TCHAR *suffix = _tcsstr(romNameW, TEXT(" (loaded)"));
            if (suffix) *suffix = '\0';
            const char *romName = _tToChar(romNameW);
            KailleraClientCreateGame(romName);
            return TRUE;
        }
        case IDC_KC_JOIN:
        {
            HWND hList = GetDlgItem(hDlg, IDC_KC_GAMELIST);
            int sel = (int)SendMessage(hList, LB_GETCURSEL, 0, 0);
            if (sel < 0 || sel >= KClient.numGames) {
                MessageBox(hDlg, _L(TEXT("Select a game to join.")), _L(TEXT("Kaillera")), MB_OK);
                return TRUE;
            }
            KailleraClientJoinGame(KClient.games[sel].gameId);
            KClient.state = KCLIENT_IN_GAME_ROOM;
            strncpy(KClient.gameName, KClient.games[sel].gameName, sizeof(KClient.gameName) - 1);
            KCUpdateUI(hDlg);
            return TRUE;
        }
        case IDC_KC_START:
            KailleraClientStartGame();
            return TRUE;

        case IDC_KC_LEAVE:
            KailleraClientLeaveGame();
            KCUpdateUI(hDlg);
            return TRUE;

        case IDC_KC_CHATSEND:
        {
            TCHAR msgW[512];
            GetDlgItemText(hDlg, IDC_KC_CHATINPUT, msgW, 512);
            const char *msg = _tToChar(msgW);
            if (msg && msg[0]) {
                KailleraClientSendChat(msg);
                SetDlgItemText(hDlg, IDC_KC_CHATINPUT, TEXT(""));
            }
            SetFocus(GetDlgItem(hDlg, IDC_KC_CHATINPUT));
            return TRUE;
        }

        case IDC_KC_ABOUT:
        {
            TASKDIALOGCONFIG tdc = {};
            tdc.cbSize = sizeof(tdc);
            tdc.hwndParent = hDlg;
            tdc.hInstance = g_hInst;
            tdc.dwFlags = TDF_ENABLE_HYPERLINKS | TDF_USE_COMMAND_LINKS_NO_ICON;
            tdc.dwCommonButtons = TDCBF_OK_BUTTON;
            tdc.pszWindowTitle = _L(TEXT("About Kaillera Netplay"));
            tdc.pszMainIcon = TD_INFORMATION_ICON;
            tdc.pszMainInstruction = _L(TEXT("Kaillera Native Implementation"));
            TCHAR author[256];
            _sntprintf_s(author, _countof(author), _TRUNCATE, _L(TEXT("By %s")),
                TEXT("<a href=\"https://github.com/shanytc/\">Shanytc</a>"));
            const std::wstring content = std::wstring(author) + L"\n\n" +
                _L(TEXT("Kaillera protocol compatible with all Kaillera servers.")) + L"\n" +
                _L(TEXT("No external DLL required."));
            tdc.pszContent = content.c_str();
            tdc.pfCallback = [](HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, LONG_PTR lpRefData) -> HRESULT {
                if (msg == TDN_HYPERLINK_CLICKED)
                    ShellExecute(hwnd, TEXT("open"), (LPCTSTR)lParam, NULL, NULL, SW_SHOWNORMAL);
                return S_OK;
            };
            TaskDialogIndirect(&tdc, NULL, NULL, NULL);
            return TRUE;
        }

        case IDCANCEL:
            GetDlgItemText(hDlg, IDC_KC_USERNAME, kLastUsername, 128);
            KillTimer(hDlg, 1);
            if (!KailleraClientIsPlaying())
                KailleraClientDisconnect();
            EndDialog(hDlg, 0);
            return TRUE;
        }
        break;

    case WM_DESTROY:
        KillTimer(hDlg, 1);
        kServerListFetching = false;
        kServerDlgHwnd = NULL;
        WSACleanup();
        break;
    }
    return FALSE;
}
#endif

void EnableDisableKeyFields (int index, HWND hDlg)
{
	// The Sunsoft Pachinko row keeps the first three fields and hides the rest of the pad
	static const int kPadOnly[] = {
		IDC_RIGHT, IDC_START, IDC_SELECT, IDC_A, IDC_B, IDC_X, IDC_Y, IDC_L, IDC_R,
		IDC_UPLEFT, IDC_UPRIGHT, IDC_DWNLEFT, IDC_DWNRIGHT, IDC_JPTOGGLE,
		IDC_LABEL_RIGHT, IDC_LABEL_START, IDC_LABEL_SELECT, IDC_LABEL_A, IDC_LABEL_B, IDC_LABEL_X, IDC_LABEL_Y,
		IDC_LABEL_L, IDC_LABEL_R, IDC_LABEL_UPLEFT, IDC_LABEL_UPRIGHT, IDC_LABEL_DOWNLEFT, IDC_LABEL_DOWNRIGHT
	};
	const bool pachinko = (index == PACHINKO_PAD);
	for (int id : kPadOnly)
		ShowWindow(GetDlgItem(hDlg, id), pachinko ? SW_HIDE : SW_SHOW);
	ShowWindow(GetDlgItem(hDlg, IDC_PACHINKO_NOTE), pachinko ? SW_SHOW : SW_HIDE);
	if (pachinko)
	{
		SetDlgItemText(hDlg,IDC_LABEL_UP,INPUTCONFIG_LABEL_STRONGER);
		SetDlgItemText(hDlg,IDC_LABEL_LEFT,INPUTCONFIG_LABEL_WEAKER);
		SetDlgItemText(hDlg,IDC_LABEL_DOWN,INPUTCONFIG_LABEL_STOP);
		return;
	}

	bool enableUnTurboable;
	if(index < 5)
	{
		SetDlgItemText(hDlg,IDC_LABEL_RIGHT,INPUTCONFIG_LABEL_RIGHT);
		SetDlgItemText(hDlg,IDC_LABEL_UPLEFT,INPUTCONFIG_LABEL_UPLEFT);
		SetDlgItemText(hDlg,IDC_LABEL_UPRIGHT,INPUTCONFIG_LABEL_UPRIGHT);
		SetDlgItemText(hDlg,IDC_LABEL_DOWNRIGHT,INPUTCONFIG_LABEL_DOWNRIGHT);
		SetDlgItemText(hDlg,IDC_LABEL_UP,INPUTCONFIG_LABEL_UP);
		SetDlgItemText(hDlg,IDC_LABEL_LEFT,INPUTCONFIG_LABEL_LEFT);
		SetDlgItemText(hDlg,IDC_LABEL_DOWN,INPUTCONFIG_LABEL_DOWN);
		SetDlgItemText(hDlg,IDC_LABEL_DOWNLEFT,INPUTCONFIG_LABEL_DOWNLEFT);
		enableUnTurboable = true;
	}
	else
	{
		SetDlgItemText(hDlg,IDC_LABEL_UP,INPUTCONFIG_LABEL_MAKE_TURBO);
		SetDlgItemText(hDlg,IDC_LABEL_LEFT,INPUTCONFIG_LABEL_MAKE_HELD);
		SetDlgItemText(hDlg,IDC_LABEL_DOWN,INPUTCONFIG_LABEL_MAKE_TURBO_HELD);
		SetDlgItemText(hDlg,IDC_LABEL_RIGHT,INPUTCONFIG_LABEL_CLEAR_TOGGLES_AND_TURBO);
		SetDlgItemText(hDlg,IDC_LABEL_UPLEFT,INPUTCONFIG_LABEL_UNUSED);
		SetDlgItemText(hDlg,IDC_LABEL_UPRIGHT,INPUTCONFIG_LABEL_UNUSED);
		SetDlgItemText(hDlg,IDC_LABEL_DOWNLEFT,INPUTCONFIG_LABEL_UNUSED);
		SetDlgItemText(hDlg,IDC_LABEL_DOWNRIGHT,INPUTCONFIG_LABEL_UNUSED);
		SetDlgItemText(hDlg,IDC_UPLEFT,INPUTCONFIG_LABEL_UNUSED);
		SetDlgItemText(hDlg,IDC_UPRIGHT,INPUTCONFIG_LABEL_UNUSED);
		SetDlgItemText(hDlg,IDC_DWNLEFT,INPUTCONFIG_LABEL_UNUSED);
		SetDlgItemText(hDlg,IDC_DWNRIGHT,INPUTCONFIG_LABEL_UNUSED);
		enableUnTurboable = false;
	}

	EnableWindow(GetDlgItem(hDlg,IDC_UPLEFT), enableUnTurboable);
	EnableWindow(GetDlgItem(hDlg,IDC_UPRIGHT), enableUnTurboable);
	EnableWindow(GetDlgItem(hDlg,IDC_DWNRIGHT), enableUnTurboable);
	EnableWindow(GetDlgItem(hDlg,IDC_DWNLEFT), enableUnTurboable);
}

void UpdateModeComboBox(HWND hComboBox)
{
	TCHAR modeTxt[80];
	bool foundCurMode=false;
	dMode curMode;

	dm.clear();
	ComboBox_ResetContent(hComboBox);
	WinEnumDisplayModes(&dm);

	for(int i=0;i<dm.size();i++) {
		_stprintf( modeTxt, TEXT("%dx%d %dbit %dhz"), dm[i].width , dm[i].height, dm[i].depth ,dm[i].rate);
		ComboBox_AddString(hComboBox,modeTxt);
		if(GUI.FullscreenMode.width==dm[i].width&&GUI.FullscreenMode.height==dm[i].height&&GUI.FullscreenMode.rate==dm[i].rate&&GUI.FullscreenMode.depth==dm[i].depth) {
			ComboBox_SetCurSel(hComboBox,i);
			foundCurMode=true;
		}
	}
	if(!foundCurMode) {
		dm.push_back(GUI.FullscreenMode);
		_sntprintf_s(modeTxt, _countof(modeTxt), _TRUNCATE, _L(TEXT("Unsupported mode selected")));
		ComboBox_AddString(hComboBox,modeTxt);
		ComboBox_SetCurSel(hComboBox,ComboBox_GetCount(hComboBox)-1);
	}

}

static const TCHAR kAudioWaveClass[] = TEXT("Snes9xAudioWaveform");
static const int   kAudioWaveFrames  = 4800;

// ---------------------------------------------------------------------------
// Logic-Pro-style track rows: a dark header strip on the left (color tab,
// track name, [M]ute button) and a colored waveform lane on the right. Each
// group (SPC / GB / MIX) and each member (V1-8 / CH1-4) has its own color.
// ---------------------------------------------------------------------------

static const int kWaveHeaderW = 144;

struct WaveTrackInfo { const TCHAR *name; COLORREF color; };
static const WaveTrackInfo kWaveTracks[16] = {
    { TEXT("SPC"), RGB( 91, 124, 235) },
    { TEXT("GB"),  RGB(166, 168,  60) },
    { TEXT("MIX"), RGB(148, 156, 172) },
    { TEXT("CH1"), RGB(102, 187, 106) },
    { TEXT("CH2"), RGB( 38, 166, 154) },
    { TEXT("CH3"), RGB(212, 177,   6) },
    { TEXT("CH4"), RGB(239, 112,  67) },
    { TEXT("V1"),  RGB( 91, 141, 239) },
    { TEXT("V2"),  RGB( 79, 195, 247) },
    { TEXT("V3"),  RGB( 77, 208, 165) },
    { TEXT("V4"),  RGB(139, 195,  74) },
    { TEXT("V5"),  RGB(212, 196,  65) },
    { TEXT("V6"),  RGB(240, 154,  62) },
    { TEXT("V7"),  RGB(229, 100, 110) },
    { TEXT("V8"),  RGB(176, 106, 212) },
    { TEXT("SPKR"), RGB(236,  98, 150) },   // 15: a GB cart's own speaker
};

static COLORREF WaveShade(COLORREF c, int pct)   // scale toward black
{
    return RGB(GetRValue(c) * pct / 100, GetGValue(c) * pct / 100,
               GetBValue(c) * pct / 100);
}

static COLORREF WaveTint(COLORREF c, int pct)    // blend toward white
{
    const int r = GetRValue(c), g = GetGValue(c), b = GetBValue(c);
    return RGB(r + (255 - r) * pct / 100, g + (255 - g) * pct / 100,
               b + (255 - b) * pct / 100);
}

// Mute state per viewer source. SPC voices ride GUI.SoundChannelEnable
// (shared with the Sound > Channels menu); GB channels have their own
// GUI.GBChannelEnable so muting CH2 here doesn't silence SPC voice 2;
// MIX maps to the master mute; SPKR has its own, viewer-only.
static bool g_wave_speaker_on = true;

static bool AudioWaveIsMuted(int src)
{
    switch (src)
    {
        case 0:  return (GUI.SoundChannelEnable & 0xFF) == 0;
        case 1:  return (GUI.GBChannelEnable & 0x0F) == 0;
        case 2:  return GUI.Mute;
        case 15: return !g_wave_speaker_on;
        default:
            if (src >= 7) return !(GUI.SoundChannelEnable & (1 << (src - 7)));
            return !(GUI.GBChannelEnable & (1 << (src - 3)));
    }
}

// Solo state, DAW semantics: while any solo is engaged, only soloed tracks
// stay audible; mute still wins over solo on the same track. Viewer-only
// state — cleared when the window closes so nothing stays silently soloed.
static uint8 g_wave_solo_spc     = 0;      // V1-8 solo bits
static uint8 g_wave_solo_gb      = 0;      // CH1-4 solo bits
static bool  g_wave_solo_spc_grp = false;  // SPC group solo (all voices)
static bool  g_wave_solo_gb_grp  = false;  // GB group solo (all channels)
static bool  g_wave_solo_speaker = false;

static bool AudioWaveIsSoloed(int src)
{
    switch (src)
    {
        case 0:  return g_wave_solo_spc_grp;
        case 1:  return g_wave_solo_gb_grp;
        case 2:  return false;
        case 15: return g_wave_solo_speaker;
        default:
            if (src >= 7) return (g_wave_solo_spc >> (src - 7)) & 1;
            return (g_wave_solo_gb >> (src - 3)) & 1;
    }
}

// Compose user mute masks with the solo set into the masks the cores get.
static void AudioWaveEffectiveMasks(uint8 *outSpc, uint8 *outGb)
{
    const uint8 spcSolo = g_wave_solo_spc | (g_wave_solo_spc_grp ? 0xFF : 0);
    const uint8 gbSolo  = (uint8)((g_wave_solo_gb | (g_wave_solo_gb_grp ? 0x0F : 0)) & 0x0F);
    const bool  anySolo = (spcSolo | gbSolo) != 0 || g_wave_solo_speaker;
    *outSpc = (uint8)GUI.SoundChannelEnable & (anySolo ? spcSolo : 0xFF);
    *outGb  = (uint8)GUI.GBChannelEnable    & (anySolo ? gbSolo  : 0x0F);
}

static bool AudioWaveSpeakerAudible(void)
{
    const bool anySolo = g_wave_solo_spc || g_wave_solo_spc_grp || g_wave_solo_gb ||
                         g_wave_solo_gb_grp || g_wave_solo_speaker;
    return g_wave_speaker_on && (!anySolo || g_wave_solo_speaker);
}

static void AudioWaveApplyAudibility(void)
{
    uint8 effSpc, effGb;
    AudioWaveEffectiveMasks(&effSpc, &effGb);
    S9xSetSoundControl(effSpc);
    S9xSGBSetSoundChannelMask(effGb);
    S9xCartSpeakerAudible = AudioWaveSpeakerAudible();
}

// Whether the track actually reaches the output right now (mute + solo).
static bool AudioWaveIsAudible(int src)
{
    uint8 effSpc, effGb;
    AudioWaveEffectiveMasks(&effSpc, &effGb);
    switch (src)
    {
        case 0:  return effSpc != 0;
        case 1:  return effGb != 0;
        case 2:  return !GUI.Mute;
        case 15: return AudioWaveSpeakerAudible();
        default:
            if (src >= 7) return (effSpc >> (src - 7)) & 1;
            return (effGb >> (src - 3)) & 1;
    }
}

static void AudioWaveToggleMute(int src)
{
    static uint8 savedSpc = 255;   // group mute keeps the per-member pattern
    static uint8 savedGb  = 0x0F;
    switch (src)
    {
        case 0:
            if (GUI.SoundChannelEnable & 0xFF)
            {
                savedSpc = (uint8)GUI.SoundChannelEnable;
                GUI.SoundChannelEnable = 0;
            }
            else
                GUI.SoundChannelEnable = savedSpc ? savedSpc : 255;
            break;
        case 1:
            if (GUI.GBChannelEnable & 0x0F)
            {
                savedGb = (uint8)GUI.GBChannelEnable;
                GUI.GBChannelEnable = 0;
            }
            else
                GUI.GBChannelEnable = savedGb ? savedGb : 0x0F;
            break;
        case 2:
            S9xSetMuted(!GUI.Mute);
            return;
        case 15:
            g_wave_speaker_on = !g_wave_speaker_on;
            break;
        default:
            if (src >= 7)
                GUI.SoundChannelEnable ^= 1 << (src - 7);
            else
                GUI.GBChannelEnable ^= 1 << (src - 3);
            break;
    }
    AudioWaveApplyAudibility();
}

static void AudioWaveToggleSolo(int src)
{
    switch (src)
    {
        case 0:  g_wave_solo_spc_grp = !g_wave_solo_spc_grp; break;
        case 1:  g_wave_solo_gb_grp  = !g_wave_solo_gb_grp;  break;
        case 2:  return;   // MIX is the master bus — nothing to solo against
        case 15: g_wave_solo_speaker = !g_wave_solo_speaker; break;
        default:
            if (src >= 7) g_wave_solo_spc ^= 1 << (src - 7);
            else          g_wave_solo_gb  ^= 1 << (src - 3);
            break;
    }
    AudioWaveApplyAudibility();
}

static void AudioWaveClearSolo(void)
{
    g_wave_solo_spc = g_wave_solo_gb = 0;
    g_wave_solo_spc_grp = g_wave_solo_gb_grp = g_wave_solo_speaker = false;
    AudioWaveApplyAudibility();
}

// M/S button rects inside a row (right side of the header, vertically
// centered) — shared by the renderer and the click hit test.
static RECT AudioWaveMuteRect(const RECT &row)
{
    const int cy = (row.top + row.bottom) / 2;
    RECT r = { row.left + kWaveHeaderW - 58, cy - 9,
               row.left + kWaveHeaderW - 36, cy + 9 };
    return r;
}

static RECT AudioWaveSoloRect(const RECT &row)
{
    const int cy = (row.top + row.bottom) / 2;
    RECT r = { row.left + kWaveHeaderW - 32, cy - 9,
               row.left + kWaveHeaderW - 10, cy + 9 };
    return r;
}

// Logic-style L/R level meters, one smoothed peak per track side.
static float g_wave_meter[16][2];
static float g_wave_peak[16][2];
static DWORD g_wave_peak_tick[16][2];
static DWORD g_wave_meter_tick = 0;

// Logic-style record-arm [R], left of [M].
static RECT AudioWaveRecRect(const RECT &row)
{
    const int cy = (row.top + row.bottom) / 2;
    RECT r = { row.left + kWaveHeaderW - 84, cy - 9,
               row.left + kWaveHeaderW - 62, cy + 9 };
    return r;
}

// One-track recorder: raw PCM streams to a temp file while armed;
// stopping prompts for a .wav destination.
static int    g_wave_rec_src    = -1;
static FILE  *g_wave_rec_file   = NULL;
static uint32 g_wave_rec_frames = 0;
static DWORD  g_wave_rec_tick0  = 0;
static int    g_wave_rec_cursor = -1;
static TCHAR  g_wave_rec_tmp[MAX_PATH];

static int AudioWaveRecRate(int src)
{
    if (src < 3 || src == 15) return Settings.SoundPlaybackRate;
    if (src >= 7) return 32000;
    return (int)S9xSGBGetAudioRate();
}

static int AudioWaveRecChans(int src)
{
    return (src >= 3 && src <= 6) ? 1 : 2;
}

static void AudioWaveRecPump(void)
{
    if (g_wave_rec_src < 0 || !g_wave_rec_file) return;
    short buf[4096 * 2];
    for (;;)
    {
        int n;
        if (g_wave_rec_src >= 3 && g_wave_rec_src <= 6)
            n = S9xSGBReadChannelWaveformNew(g_wave_rec_src - 3, &g_wave_rec_cursor, buf, 4096);
        else
            n = S9xAudioWaveformReadNew(g_wave_rec_src < 3 ? g_wave_rec_src :
                                        g_wave_rec_src == 15 ? 11 : g_wave_rec_src - 4,
                                        &g_wave_rec_cursor, buf, 4096);
        if (n <= 0) break;
        fwrite(buf, AudioWaveRecChans(g_wave_rec_src) * sizeof(short), n, g_wave_rec_file);
        g_wave_rec_frames += n;
        if (n < 4096) break;
    }
}

static void AudioWaveRecStart(HWND hwnd, int src)
{
    TCHAR dir[MAX_PATH];
    GetTempPath(MAX_PATH, dir);
    if (!GetTempFileName(dir, TEXT("s9x"), 0, g_wave_rec_tmp)) return;
    g_wave_rec_file = _tfopen(g_wave_rec_tmp, TEXT("wb"));
    if (!g_wave_rec_file) return;
    g_wave_rec_src    = src;
    g_wave_rec_frames = 0;
    g_wave_rec_cursor = -1;
    g_wave_rec_tick0  = GetTickCount();
    AudioWaveRecPump();   // latches the cursor
    SetTimer(hwnd, 2, 50, NULL);
}

static void AudioWaveRecAbort(HWND hwnd)
{
    if (g_wave_rec_src < 0) return;
    KillTimer(hwnd, 2);
    if (g_wave_rec_file) fclose(g_wave_rec_file);
    g_wave_rec_file = NULL;
    DeleteFile(g_wave_rec_tmp);
    g_wave_rec_src = -1;
}

static void AudioWaveRecStop(HWND hwnd)
{
    if (g_wave_rec_src < 0) return;
    KillTimer(hwnd, 2);
    AudioWaveRecPump();
    fclose(g_wave_rec_file);
    g_wave_rec_file = NULL;
    const int src   = g_wave_rec_src;
    const int rate  = AudioWaveRecRate(src);
    const int chans = AudioWaveRecChans(src);
    g_wave_rec_src = -1;

    TCHAR path[MAX_PATH];
    _stprintf(path, TEXT("%s.wav"), kWaveTracks[src].name);
    OPENFILENAME ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = hwnd;
    ofn.lpstrFilter = TEXT("WAV audio (*.wav)\0*.wav\0\0");
    ofn.lpstrFile   = path;
    ofn.nMaxFile    = MAX_PATH;
    ofn.lpstrDefExt = TEXT("wav");
    ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (GetSaveFileName(&ofn))
    {
        FILE *in  = _tfopen(g_wave_rec_tmp, TEXT("rb"));
        FILE *out = _tfopen(path, TEXT("wb"));
        if (in && out)
        {
            const uint32 data_bytes = g_wave_rec_frames * chans * 2;
            const uint32 byte_rate  = (uint32)rate * chans * 2;
            const uint16 block      = (uint16)(chans * 2);
            const uint16 bits = 16, fmt = 1, nch = (uint16)chans;
            const uint32 riff_sz = 36 + data_bytes, fmt_sz = 16;
            fwrite("RIFF", 1, 4, out); fwrite(&riff_sz, 4, 1, out);
            fwrite("WAVE", 1, 4, out); fwrite("fmt ", 1, 4, out);
            fwrite(&fmt_sz, 4, 1, out); fwrite(&fmt, 2, 1, out);
            fwrite(&nch, 2, 1, out);
            fwrite(&rate, 4, 1, out); fwrite(&byte_rate, 4, 1, out);
            fwrite(&block, 2, 1, out); fwrite(&bits, 2, 1, out);
            fwrite("data", 1, 4, out); fwrite(&data_bytes, 4, 1, out);
            char cbuf[16384];
            size_t got;
            while ((got = fread(cbuf, 1, sizeof(cbuf), in)) > 0)
                fwrite(cbuf, 1, got, out);
        }
        if (in)  fclose(in);
        if (out) fclose(out);
    }
    DeleteFile(g_wave_rec_tmp);
}

// Vertical scale for the waveform lanes, picked in the footer selectbox.
// Chip output is often a small fraction of full scale, so linear rendering
// leaves near-flat traces; these modes trade amplitude truth for
// visibility in different ways.
enum AudioWaveScale
{
    kWaveScaleLin = 0,   // true amplitude
    kWaveScaleX2,        // fixed gains, clipped at the lane edge
    kWaveScaleX4,
    kWaveScaleX8,
    kWaveScaleX16,
    kWaveScaleAuto,      // normalize each lane to its own visible peak
    kWaveScaleLog,       // dB mapping with a -60 dB floor (Audacity-style)
    kWaveScaleSqrt,      // gentler perceptual boost than log
};
static const TCHAR *const kAudioWaveScaleLabels[] = {
    TEXT("linear"), TEXT("2x"), TEXT("4x"), TEXT("8x"),
    TEXT("16x"), TEXT("auto-fit"), TEXT("log dB"), TEXT("sqrt"),
};
static const int  kAudioWaveScaleCount  = sizeof(kAudioWaveScaleLabels) / sizeof(kAudioWaveScaleLabels[0]);
static const UINT kAudioWaveScaleIdBase = 0x9200;
static int g_audiowave_scale = kWaveScaleSqrt;

// Map one normalized magnitude (0..1) into lane space under the current
// mode. Every mode is monotonic, so mapping just the min/max envelope
// endpoints of each pixel column stays valid.
static double AudioWaveScaleAmp(double a, double peak)
{
    switch (g_audiowave_scale)
    {
        default:
        case kWaveScaleLin:
            return a;
        case kWaveScaleX2:
        case kWaveScaleX4:
        case kWaveScaleX8:
        case kWaveScaleX16:
        {
            const double v = a * (double)(1 << (g_audiowave_scale - kWaveScaleLin));
            return v > 1.0 ? 1.0 : v;
        }
        case kWaveScaleAuto:
            return peak > 0.0 ? a / peak : 0.0;
        case kWaveScaleLog:
        {
            if (a <= 0.0) return 0.0;
            const double v = 1.0 + (20.0 * log10(a)) / 60.0;
            return v < 0.0 ? 0.0 : v;
        }
        case kWaveScaleSqrt:
            return sqrt(a);
    }
}

static void DrawWaveTrackRow(HDC hdc, const RECT &r, int src, bool isGroup,
                             bool expanded, const short *lr, int n,
                             const TCHAR *info, int sample_rate, bool show_xaxis)
{
    const WaveTrackInfo &ti = kWaveTracks[src];
    const bool userMuted = AudioWaveIsMuted(src);
    const bool soloed    = AudioWaveIsSoloed(src);
    const bool audible   = AudioWaveIsAudible(src);

    // --- header strip ---
    RECT hd = { r.left, r.top, r.left + kWaveHeaderW, r.bottom };
    HBRUSH hbr = CreateSolidBrush(isGroup ? RGB(56, 56, 60) : RGB(40, 40, 44));
    FillRect(hdc, &hd, hbr);
    DeleteObject(hbr);

    RECT tab = { hd.left, hd.top, hd.left + 5, hd.bottom };
    hbr = CreateSolidBrush(ti.color);
    FillRect(hdc, &tab, hbr);
    DeleteObject(hbr);

    SetBkMode(hdc, TRANSPARENT);
    const int cy = (hd.top + hd.bottom) / 2;

    // Disclosure icon on group rows: filled triangle in the track color,
    // pointing right when closed, down when open.
    if (isGroup)
    {
        POINT tri[3];
        const int ix = hd.left + 10;
        if (expanded)
        {
            tri[0].x = ix;      tri[0].y = cy - 3;
            tri[1].x = ix + 10; tri[1].y = cy - 3;
            tri[2].x = ix + 5;  tri[2].y = cy + 4;
        }
        else
        {
            tri[0].x = ix + 2;  tri[0].y = cy - 5;
            tri[1].x = ix + 2;  tri[1].y = cy + 5;
            tri[2].x = ix + 9;  tri[2].y = cy;
        }
        HBRUSH tb = CreateSolidBrush(WaveTint(ti.color, 30));
        HPEN   tp = CreatePen(PS_SOLID, 1, WaveTint(ti.color, 30));
        HBRUSH oldBr = (HBRUSH)SelectObject(hdc, tb);
        HPEN   oldPn = (HPEN)SelectObject(hdc, tp);
        Polygon(hdc, tri, 3);
        SelectObject(hdc, oldBr);
        SelectObject(hdc, oldPn);
        DeleteObject(tb);
        DeleteObject(tp);
    }

    SetTextColor(hdc, !audible ? RGB(130, 130, 135) : RGB(225, 225, 228));
    // SPKR's four letters start further left so they clear [R].
    TextOut(hdc, hd.left + (isGroup ? 26 : src == 15 ? 20 : 30), cy - 8,
            _L(ti.name), lstrlen(_L(ti.name)));

    // [R]ecord-arm button, Logic-style: solid red while recording.
    {
        const bool recThis = (g_wave_rec_src == src);
        RECT rb = AudioWaveRecRect(r);
        HBRUSH rbr = CreateSolidBrush(recThis ? RGB(200, 40, 40) : RGB(52, 52, 56));
        FillRect(hdc, &rb, rbr);
        DeleteObject(rbr);
        rbr = CreateSolidBrush(recThis ? RGB(240, 90, 90) : RGB(80, 80, 86));
        FrameRect(hdc, &rb, rbr);
        DeleteObject(rbr);
        SetTextColor(hdc, recThis ? RGB(255, 255, 255) : RGB(150, 150, 156));
        TextOut(hdc, (rb.left + rb.right) / 2 - 4, (rb.top + rb.bottom) / 2 - 8,
                TEXT("R"), 1);
    }

    // [M]ute button — filled blue when engaged, dark otherwise.
    RECT mb = AudioWaveMuteRect(r);
    hbr = CreateSolidBrush(userMuted ? RGB(96, 150, 250) : RGB(52, 52, 56));
    FillRect(hdc, &mb, hbr);
    DeleteObject(hbr);
    HBRUSH frame = CreateSolidBrush(userMuted ? RGB(140, 180, 255) : RGB(80, 80, 86));
    FrameRect(hdc, &mb, frame);
    DeleteObject(frame);
    SetTextColor(hdc, userMuted ? RGB(20, 30, 60) : RGB(150, 150, 156));
    TextOut(hdc, (mb.left + mb.right) / 2 - 4, (mb.top + mb.bottom) / 2 - 8,
            TEXT("M"), 1);

    // [S]olo button — filled yellow when engaged, Logic-style. The MIX row
    // is the master bus, so it has no solo.
    if (src != 2)
    {
        RECT sb = AudioWaveSoloRect(r);
        hbr = CreateSolidBrush(soloed ? RGB(230, 192, 62) : RGB(52, 52, 56));
        FillRect(hdc, &sb, hbr);
        DeleteObject(hbr);
        frame = CreateSolidBrush(soloed ? RGB(250, 220, 120) : RGB(80, 80, 86));
        FrameRect(hdc, &sb, frame);
        DeleteObject(frame);
        SetTextColor(hdc, soloed ? RGB(60, 45, 10) : RGB(150, 150, 156));
        TextOut(hdc, (sb.left + sb.right) / 2 - 4, (sb.top + sb.bottom) / 2 - 8,
                TEXT("S"), 1);
    }

    // --- waveform lane --- (dimmed when the track doesn't reach the
    // output, whether by its own mute or by someone else's solo)
    RECT lane = { hd.right, r.top, r.right, r.bottom };
    const int xAxisH = show_xaxis ? 16 : 0;
    const COLORREF cBg     = WaveShade(ti.color, !audible ? 14 : 28);
    const COLORREF cWave   = !audible ? WaveShade(ti.color, 52) : WaveTint(ti.color, 55);
    const COLORREF cCenter = WaveShade(ti.color, !audible ? 24 : 44);

    RECT laneBody = { lane.left, lane.top, lane.right, lane.bottom - xAxisH };
    hbr = CreateSolidBrush(cBg);
    FillRect(hdc, &laneBody, hbr);
    DeleteObject(hbr);

    const int top  = laneBody.top;
    const int bot  = laneBody.bottom;
    const int midY = (top + bot) / 2;
    const int W    = lane.right - lane.left;
    const int Hh   = bot - top;

    HPEN penCenter = CreatePen(PS_SOLID, 1, cCenter);
    HPEN oldPen = (HPEN)SelectObject(hdc, penCenter);
    MoveToEx(hdc, lane.left, midY, NULL); LineTo(hdc, lane.right, midY);
    SelectObject(hdc, oldPen);
    DeleteObject(penCenter);

    if (n > 1 && W > 0 && Hh > 4)
    {
        // auto-fit normalizes to this lane's visible peak; the 1%-FS floor
        // keeps idle noise from being blown up into a full-height smear
        double peakNorm = 1.0;
        if (g_audiowave_scale == kWaveScaleAuto)
        {
            int pk = 328;
            for (int s = 0; s < n; ++s)
            {
                int v = ((int)lr[s * 2] + (int)lr[s * 2 + 1]) / 2;
                if (v < 0) v = -v;
                if (v > pk) pk = v;
            }
            peakNorm = pk / 32768.0;
        }
        // One vertical min/max segment per pixel column, bridged to the
        // previous column's span so steep slopes read as a continuous
        // trace instead of disconnected dashes, and submitted as a single
        // PolyPolyline — thousands of MoveToEx/LineTo round-trips per row
        // were a visible chunk of the frame budget at high refresh rates.
        // GUI-thread-only path, so the scratch buffers persist to keep
        // their capacity across paints.
        static std::vector<POINT> pts;
        static std::vector<DWORD> cnts;
        pts.resize((size_t)W * 2);
        cnts.assign((size_t)W, 2);
        int prevMin = 0, prevMax = 0;
        for (int i = 0; i < W; ++i)
        {
            int s0 = (i * n) / W;
            int s1 = ((i + 1) * n) / W;
            if (s1 <= s0) s1 = s0 + 1;
            int mn = 32767, mx = -32768;
            for (int s = s0; s < s1 && s < n; ++s)
            {
                int v = ((int)lr[s * 2] + (int)lr[s * 2 + 1]) / 2;
                if (v < mn) mn = v;
                if (v > mx) mx = v;
            }
            const double vHi = mx >= 0 ?  AudioWaveScaleAmp( mx / 32768.0, peakNorm)
                                       : -AudioWaveScaleAmp(-mx / 32768.0, peakNorm);
            const double vLo = mn >= 0 ?  AudioWaveScaleAmp( mn / 32768.0, peakNorm)
                                       : -AudioWaveScaleAmp(-mn / 32768.0, peakNorm);
            int yMin = midY - (int)(vHi * (Hh - 4) / 2);
            int yMax = midY - (int)(vLo * (Hh - 4) / 2);
            if (yMax <= yMin) yMax = yMin + 1;
            if (i > 0)
            {
                if (yMin > prevMax) yMin = prevMax;
                if (yMax < prevMin) yMax = prevMin;
            }
            prevMin = yMin;
            prevMax = yMax;
            pts[(size_t)i * 2 + 0].x = lane.left + i;
            pts[(size_t)i * 2 + 0].y = yMin;
            pts[(size_t)i * 2 + 1].x = lane.left + i;
            pts[(size_t)i * 2 + 1].y = yMax;
        }
        HPEN penWave = CreatePen(PS_SOLID, 1, cWave);
        oldPen = (HPEN)SelectObject(hdc, penWave);
        PolyPolyline(hdc, pts.data(), cnts.data(), W);
        SelectObject(hdc, oldPen);
        DeleteObject(penWave);
    }

    // Logic-style L/R meter under the buttons: -48..0 dB, green to -12,
    // yellow to -3, red above, 1 s peak-hold ticks.
    if (r.bottom - r.top >= 46)
    {
        const DWORD now = GetTickCount();
        float dtf = (now - g_wave_meter_tick) / 1000.0f;
        if (dtf < 0.0f || dtf > 1.0f) dtf = 0.1f;
        const float decay = (float)pow(0.5, dtf / 0.15);   // 150 ms half-life

        int pk[2] = { 0, 0 };
        const int nw = (n > 1200) ? 1200 : n;
        for (int i = n - nw; i < n; ++i)
        {
            for (int chn = 0; chn < 2; ++chn)
            {
                int v = lr[i * 2 + chn];
                if (v < 0) v = -v;
                if (v > pk[chn]) pk[chn] = v;
            }
        }
        const int mx0 = hd.left + 8, mx1 = hd.right - 8;
        const int mw  = mx1 - mx0;
        for (int chn = 0; chn < 2; ++chn)
        {
            float lvl = 0.0f;
            if (pk[chn] > 0)
            {
                const float db = 20.0f * (float)log10(pk[chn] / 32768.0);
                lvl = (db + 48.0f) / 48.0f;
                if (lvl < 0.0f) lvl = 0.0f;
                if (lvl > 1.0f) lvl = 1.0f;
            }
            float &m = g_wave_meter[src][chn];
            m = (lvl > m) ? lvl : m * decay;
            if (lvl >= g_wave_peak[src][chn] ||
                now - g_wave_peak_tick[src][chn] > 1000)
            {
                g_wave_peak[src][chn] = lvl;
                g_wave_peak_tick[src][chn] = now;
            }
            const int y0 = cy + 13 + chn * 4;
            RECT groove = { mx0, y0, mx1, y0 + 3 };
            HBRUSH gb = CreateSolidBrush(RGB(30, 30, 32));
            FillRect(hdc, &groove, gb);
            DeleteObject(gb);
            static const struct { float to; COLORREF c; } kSeg[3] = {
                { 0.75f,   RGB( 80, 200,  90) },
                { 0.9375f, RGB(220, 200,  70) },
                { 1.0f,    RGB(230,  80,  70) },
            };
            float from = 0.0f;
            for (int sg = 0; sg < 3 && from < m; ++sg)
            {
                const float to = (m < kSeg[sg].to) ? m : kSeg[sg].to;
                if (to > from)
                {
                    RECT fr2 = { mx0 + (int)(from * mw), y0,
                                 mx0 + (int)(to * mw), y0 + 3 };
                    HBRUSH sb2 = CreateSolidBrush(kSeg[sg].c);
                    FillRect(hdc, &fr2, sb2);
                    DeleteObject(sb2);
                }
                from = kSeg[sg].to;
            }
            if (g_wave_peak[src][chn] > 0.01f)
            {
                const int px = mx0 + (int)(g_wave_peak[src][chn] * (mw - 2));
                RECT pr = { px, y0, px + 2, y0 + 3 };
                HBRUSH pb = CreateSolidBrush(RGB(220, 220, 224));
                FillRect(hdc, &pr, pb);
                DeleteObject(pb);
            }
        }
    }

    // clip-label style info text, top-left of the lane
    if (info && info[0])
    {
        SetTextColor(hdc, WaveTint(ti.color, !audible ? 25 : 70));
        TextOut(hdc, lane.left + 6, lane.top + 2, info, lstrlen(info));
    }
    if (userMuted)
    {
        SetTextColor(hdc, WaveTint(ti.color, 40));
        const TCHAR *mutedTxt = _L(TEXT("muted"));
        SIZE mutedSz = { 44, 0 };
        GetTextExtentPoint32(hdc, mutedTxt, lstrlen(mutedTxt), &mutedSz);
        TextOut(hdc, lane.right - 8 - (mutedSz.cx > 44 ? mutedSz.cx : 44), lane.top + 2, mutedTxt, lstrlen(mutedTxt));
    }
    if (g_wave_rec_src == src)
    {
        const DWORD s = (GetTickCount() - g_wave_rec_tick0) / 1000;
        TCHAR rec[32];
        _sntprintf(rec, 32, _L(TEXT("REC %u:%02u")), s / 60, s % 60);
        rec[31] = 0;
        SetTextColor(hdc, RGB(235, 80, 80));
        TextOut(hdc, lane.right - 140, lane.top + 2, rec, lstrlen(rec));
    }

    if (show_xaxis)
    {
        RECT ax = { lane.left, bot, lane.right, lane.bottom };
        hbr = CreateSolidBrush(RGB(18, 18, 20));
        FillRect(hdc, &ax, hbr);
        DeleteObject(hbr);
        SetTextColor(hdc, RGB(140, 140, 145));
        TCHAR txt[32];
        double secPerSpan = sample_rate > 0 ? ((double)n / sample_rate) : 0.0;
        for (int i = 1; i < 7; ++i)
        {
            int x = lane.left + (W * i) / 7;
            _sntprintf(txt, sizeof(txt) / sizeof(txt[0]) - 1, _L(TEXT("%.0f ms")), secPerSpan * 1000.0 * i / 7.0);
            txt[sizeof(txt) / sizeof(txt[0]) - 1] = 0;
            TextOut(hdc, x - 22, bot + 1, txt, lstrlen(txt));
        }
        TextOut(hdc, lane.left + 2, bot + 1, TEXT("0"), 1);
    }

    // row separator
    HPEN penSep = CreatePen(PS_SOLID, 1, RGB(20, 20, 22));
    oldPen = (HPEN)SelectObject(hdc, penSep);
    MoveToEx(hdc, r.left, r.bottom - 1, NULL); LineTo(hdc, r.right, r.bottom - 1);
    SelectObject(hdc, oldPen);
    DeleteObject(penSep);
}

static UINT g_audiowave_refresh_ms = 50;

struct AudioWaveRefreshOpt { UINT ms; int hz; const TCHAR *label; };
static const AudioWaveRefreshOpt kAudioWaveRefreshOpts[] = {
    { 500,  2, TEXT("2 Hz (500 ms)") },
    { 200,  5, TEXT("5 Hz (200 ms)") },
    { 100, 10, TEXT("10 Hz (100 ms)") },
    {  50, 20, TEXT("20 Hz (50 ms)") },
    {  33, 30, TEXT("30 Hz (33 ms)") },
    {  16, 60, TEXT("60 Hz (16 ms)") },
};
static const int kAudioWaveRefreshCount = sizeof(kAudioWaveRefreshOpts) / sizeof(kAudioWaveRefreshOpts[0]);
static const UINT kAudioWaveRefreshIdBase = 0x9100;

// Grouped-channel state: the SPC and GB panels are group headers (each is
// already the mix of its members). Collapsed shows just the header; clicking
// it expands the per-voice (V1-8) / per-channel (CH1-4) breakdown beneath.
static bool g_audiowave_spc_open = false;
static bool g_audiowave_gb_open  = false;

// Offscreen backbuffer, cached across paints (recreated on resize,
// released on close). A fresh CreateCompatibleBitmap per WM_PAINT is a
// multi-MB allocation every tick, which at high refresh rates competes
// with emulation on the GUI thread.
static HDC     g_wave_backdc  = NULL;
static HBITMAP g_wave_backbmp = NULL;
static HBITMAP g_wave_backold = NULL;
static int     g_wave_backw   = 0;
static int     g_wave_backh   = 0;

// Close behavior, driven by the footer checkbox: by default closing the
// viewer restores the all-on channel defaults (mutes/solos are treated as
// listening experiments). Unchecked, the audible state is kept — engaged
// solos are baked into the plain channel masks on close so Sound > Channels
// keeps reflecting them once the viewer (and its solo overlay) is gone.
static bool g_audiowave_reset_on_close = true;

// Footer checkbox: show the per-row diagnostic stats (rates, fills,
// counters) or just the basic labels.
static bool g_audiowave_nerd_stats = false;

// Footer strip at the bottom of the client area hosting the checkbox and
// the zoom selectbox, both vertically centered in it.
static const int kWaveFooterH = 28;

// Left edges of the footer's controls; AudioWaveLayoutFooter moves them for
// translated labels. The defaults are the English layout.
static struct
{
    int zoomLabelX, zoomBoxL, zoomBoxR, rateLabelX, rateBoxL, nerdBoxL;
} g_wave_footer = { 204, 240, 324, 336, 368, 452 };

static RECT AudioWaveResetBoxRect(const RECT &client)
{
    RECT r = { 8, client.bottom - kWaveFooterH + 7,
               21, client.bottom - 8 };
    return r;
}

// Zoom selectbox in the footer, to the right of the reset-on-close label.
// Clicking it pops the scale-mode list (opening upward, since the box sits
// on the window's bottom edge).
static RECT AudioWaveScaleBoxRect(const RECT &client)
{
    RECT r = { g_wave_footer.zoomBoxL, client.bottom - kWaveFooterH + 6,
               g_wave_footer.zoomBoxR, client.bottom - 6 };
    return r;
}

static RECT AudioWaveRateBoxRect(const RECT &client)
{
    RECT r = { g_wave_footer.rateBoxL, client.bottom - kWaveFooterH + 6,
               g_wave_footer.rateBoxL + 68, client.bottom - 6 };
    return r;
}

static RECT AudioWaveNerdBoxRect(const RECT &client)
{
    RECT r = { g_wave_footer.nerdBoxL, client.bottom - kWaveFooterH + 7,
               g_wave_footer.nerdBoxL + 13, client.bottom - 8 };
    return r;
}

// Lays the footer out for the labels of the language in use, with the font the
// paint has selected. No label is ever given less room than the English one,
// so the English layout stays as it was; a longer translation pushes the
// controls after it to the right. Hit tests read the layout of the last paint.
static void AudioWaveLayoutFooter(HDC hdc)
{
    auto width = [hdc](const TCHAR *text) -> int {
        SIZE sz = { 0, 0 };
        GetTextExtentPoint32(hdc, text, lstrlen(text), &sz);
        return (int)sz.cx;
    };
    auto atLeast = [](int a, int b) { return a > b ? a : b; };

    int scaleW = 0;
    for (int i = 0; i < kAudioWaveScaleCount; ++i)
        scaleW = atLeast(scaleW, width(_L(kAudioWaveScaleLabels[i])));

    g_wave_footer.zoomLabelX = atLeast(204, 27 + width(_L(TEXT("reset channels on close"))) + 12);
    g_wave_footer.zoomBoxL   = g_wave_footer.zoomLabelX + atLeast(36, width(_L(TEXT("zoom"))) + 6);
    g_wave_footer.zoomBoxR   = g_wave_footer.zoomBoxL + atLeast(84, scaleW + 6 + 22);
    g_wave_footer.rateLabelX = g_wave_footer.zoomBoxR + 12;
    g_wave_footer.rateBoxL   = g_wave_footer.rateLabelX + atLeast(32, width(_L(TEXT("rate"))) + 6);
    g_wave_footer.nerdBoxL   = g_wave_footer.rateBoxL + 68 + 16;
}

// Build the top-to-bottom panel list for the current core/expansion state.
// Sources: 0=SPC, 1=GB, 2=MIX, 3..6=GB CH1-4, 7..14=SPC voices V1-V8,
// 15=SPKR (a cart with its own speaker). Dead cores are dropped entirely (no
// SPC group in BIOS-less GB, no GB group for SNES-only games); the final MIX
// always sits at the bottom.
static int AudioWaveBuildOrder(int order[16])
{
    const bool gbCore  = Settings.SuperGameBoy || Settings.SGB_BIOSModeActive;
    const bool spcCore = !Settings.SuperGameBoy;
    // Solos on tracks that just left the layout (ROM swap while the viewer
    // is open) would silently suppress the remaining core — drop them.
    if (!gbCore && (g_wave_solo_gb || g_wave_solo_gb_grp))
    {
        g_wave_solo_gb = 0;
        g_wave_solo_gb_grp = false;
        AudioWaveApplyAudibility();
    }
    if (!spcCore && (g_wave_solo_spc || g_wave_solo_spc_grp))
    {
        g_wave_solo_spc = 0;
        g_wave_solo_spc_grp = false;
        AudioWaveApplyAudibility();
    }
    const bool speaker = gbCore && S9xSGBCartHasSpeaker();
    if (!speaker && g_wave_solo_speaker)
    {
        g_wave_solo_speaker = false;
        AudioWaveApplyAudibility();
    }
    int n = 0;
    if (spcCore)
    {
        order[n++] = 0;
        if (g_audiowave_spc_open)
            for (int v = 7; v <= 14; ++v) order[n++] = v;
    }
    if (gbCore)
    {
        order[n++] = 1;
        if (g_audiowave_gb_open)
            for (int c = 3; c <= 6; ++c) order[n++] = c;
    }
    if (speaker)
        order[n++] = 15;
    order[n++] = 2;
    return n;
}

LRESULT CALLBACK AudioWaveProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
        case WM_CREATE:
            SetTimer(hwnd, 1, g_audiowave_refresh_ms, NULL);
            return 0;
        case WM_TIMER:
            if (wp == 2)
            {
                AudioWaveRecPump();
                InvalidateRect(hwnd, NULL, FALSE);   // keep REC timer fresh
                return 0;
            }
            if (!IsIconic(hwnd))
                InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        case WM_LBUTTONDOWN:
        {
            int order[16];
            const int nPanels = AudioWaveBuildOrder(order);
            RECT cr;
            GetClientRect(hwnd, &cr);
            POINT pt = { (int)(short)LOWORD(lp), (int)(short)HIWORD(lp) };
            if (pt.y >= cr.bottom - kWaveFooterH)
            {
                RECT rb = AudioWaveRateBoxRect(cr);
                if (PtInRect(&rb, pt))
                {
                    HMENU menu = CreatePopupMenu();
                    if (!menu) return 0;
                    for (int i = 0; i < kAudioWaveRefreshCount; ++i)
                        AppendMenu(menu,
                                   MF_STRING | (kAudioWaveRefreshOpts[i].ms == g_audiowave_refresh_ms ? MF_CHECKED : 0),
                                   kAudioWaveRefreshIdBase + i, _L(kAudioWaveRefreshOpts[i].label));
                    POINT sp = { rb.left, rb.top };
                    ClientToScreen(hwnd, &sp);
                    UINT sel = TrackPopupMenu(menu,
                                              TPM_RETURNCMD | TPM_BOTTOMALIGN | TPM_LEFTALIGN,
                                              sp.x, sp.y, 0, hwnd, NULL);
                    DestroyMenu(menu);
                    if (sel >= kAudioWaveRefreshIdBase &&
                        sel < kAudioWaveRefreshIdBase + (UINT)kAudioWaveRefreshCount)
                    {
                        g_audiowave_refresh_ms = kAudioWaveRefreshOpts[sel - kAudioWaveRefreshIdBase].ms;
                        KillTimer(hwnd, 1);
                        SetTimer(hwnd, 1, g_audiowave_refresh_ms, NULL);
                        InvalidateRect(hwnd, NULL, FALSE);
                    }
                    return 0;
                }
                RECT nb = AudioWaveNerdBoxRect(cr);
                if (pt.x >= nb.left && pt.x <= nb.right + 108 &&
                    pt.y >= nb.top - 2 && pt.y <= nb.bottom + 2)
                {
                    g_audiowave_nerd_stats = !g_audiowave_nerd_stats;
                    InvalidateRect(hwnd, NULL, FALSE);
                    return 0;
                }
                // footer: the zoom selectbox pops the scale-mode list
                RECT zb = AudioWaveScaleBoxRect(cr);
                if (PtInRect(&zb, pt))
                {
                    HMENU menu = CreatePopupMenu();
                    if (!menu) return 0;
                    for (int i = 0; i < kAudioWaveScaleCount; ++i)
                        AppendMenu(menu,
                                   MF_STRING | (i == g_audiowave_scale ? MF_CHECKED : 0),
                                   kAudioWaveScaleIdBase + i, _L(kAudioWaveScaleLabels[i]));
                    POINT sp = { zb.left, zb.top };
                    ClientToScreen(hwnd, &sp);
                    UINT sel = TrackPopupMenu(menu,
                                              TPM_RETURNCMD | TPM_BOTTOMALIGN | TPM_LEFTALIGN,
                                              sp.x, sp.y, 0, hwnd, NULL);
                    DestroyMenu(menu);
                    if (sel >= kAudioWaveScaleIdBase &&
                        sel < kAudioWaveScaleIdBase + (UINT)kAudioWaveScaleCount)
                    {
                        g_audiowave_scale = (int)(sel - kAudioWaveScaleIdBase);
                        InvalidateRect(hwnd, NULL, FALSE);
                    }
                    return 0;
                }
                // the checkbox and its label toggle reset-on-close
                RECT cb = AudioWaveResetBoxRect(cr);
                if (pt.x >= cb.left && pt.x <= cb.right + 130)
                {
                    g_audiowave_reset_on_close = !g_audiowave_reset_on_close;
                    InvalidateRect(hwnd, NULL, FALSE);
                }
                return 0;
            }
            const int hTotal = cr.bottom - cr.top - kWaveFooterH;
            if (hTotal <= 0 || nPanels <= 0) return 0;
            const int hPanel = hTotal / nPanels;
            if (hPanel <= 0) return 0;
            int idx = pt.y / hPanel;
            if (idx < 0) idx = 0;
            if (idx >= nPanels) idx = nPanels - 1;
            const int src = order[idx];

            RECT row = { 0, idx * hPanel, cr.right,
                         (idx == nPanels - 1) ? hTotal : (idx + 1) * hPanel };
            RECT rcb = AudioWaveRecRect(row);
            if (PtInRect(&rcb, pt))
            {
                // one track at a time; clicking the armed one stops+saves
                if (g_wave_rec_src == src)
                    AudioWaveRecStop(hwnd);
                else if (g_wave_rec_src < 0)
                    AudioWaveRecStart(hwnd, src);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            RECT mb = AudioWaveMuteRect(row);
            if (PtInRect(&mb, pt))
            {
                AudioWaveToggleMute(src);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            RECT sb = AudioWaveSoloRect(row);
            if (src != 2 && PtInRect(&sb, pt))
            {
                AudioWaveToggleSolo(src);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            // anywhere else on a group row toggles its expansion
            if (src == 0)
                g_audiowave_spc_open = !g_audiowave_spc_open;
            else if (src == 1)
                g_audiowave_gb_open = !g_audiowave_gb_open;
            else
                return 0;
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
        {
            PAINTSTRUCT ps;
            HDC hdcWnd = BeginPaint(hwnd, &ps);
            RECT cr;
            GetClientRect(hwnd, &cr);
            const int cw = cr.right - cr.left;
            const int ch = cr.bottom - cr.top;
            if (cw <= 0 || ch <= 0)
            {
                EndPaint(hwnd, &ps);
                return 0;
            }
            if (!g_wave_backdc)
                g_wave_backdc = CreateCompatibleDC(hdcWnd);
            if (!g_wave_backbmp || cw != g_wave_backw || ch != g_wave_backh)
            {
                if (g_wave_backbmp)
                {
                    SelectObject(g_wave_backdc, g_wave_backold);
                    DeleteObject(g_wave_backbmp);
                }
                g_wave_backbmp = CreateCompatibleBitmap(hdcWnd, cw, ch);
                g_wave_backold = (HBITMAP)SelectObject(g_wave_backdc, g_wave_backbmp);
                g_wave_backw = cw;
                g_wave_backh = ch;
            }
            HDC hdc = g_wave_backdc;
            int order[16];
            const int nPanels = AudioWaveBuildOrder(order);
            const int chPanels = ch - kWaveFooterH;
            int H = chPanels / nPanels;
            short buf[kAudioWaveFrames * 2];

            int sr = S9xAudioWaveformSampleRate();
            const int32_t gb_rate = S9xSGBGetAudioRate();
            const double spc_ratio = S9xSpcGetTimeRatio();
            const double spc_eff_hz = (spc_ratio > 0.0) ? (Settings.SoundInputRate / spc_ratio) : 0.0;

            static DWORD fps_last_tick = 0;
            static uint32 fps_last_frames = 0;
            static double fps_measured = 0.0;
            // Ring I/O rates (frames/s), remeasured on the same cadence.
            static uint32 io_gb_p0 = 0, io_gb_d0 = 0, io_gb_r0 = 0;
            static unsigned int io_sp0 = 0, io_sc0 = 0;
            static uint64 cyc_sn0 = 0, cyc_gb0 = 0;
            static long ln0 = 0;
            static double r_gbin = 0, r_gbout = 0, r_gbdrop = 0, r_spcin = 0, r_spcout = 0;
            static double r_snesM = 0, r_gbM = 0, r_lines = 0;
            DWORD now_tick = GetTickCount();
            if (now_tick - fps_last_tick >= 500)
            {
                uint32 frames_delta = IPPU.TotalEmulatedFrames - fps_last_frames;
                fps_measured = frames_delta * 1000.0 / (now_tick - fps_last_tick);
                uint32 gp = 0, gd = 0, gr = 0;
                unsigned int sp = 0, sc = 0;
                S9xSGBGetAudioRingStats(&gp, &gd, &gr);
                S9xSpcIoMeters(&sp, &sc);
                const double dt = (now_tick - fps_last_tick) / 1000.0;
                r_gbin   = (gp - io_gb_p0) / dt;
                r_gbdrop = (gd - io_gb_d0) / dt;
                r_gbout  = (gr - io_gb_r0) / dt;
                r_spcin  = (sp - io_sp0) / 2.0 / dt;
                r_spcout = (sc - io_sc0) / 2.0 / dt;
                io_gb_p0 = gp; io_gb_d0 = gd; io_gb_r0 = gr;
                io_sp0 = sp; io_sc0 = sc;
                uint64 csn = 0, cgb = 0;
                S9xSGBGetCycleMeters(&csn, &cgb);
                r_snesM = (csn - cyc_sn0) / dt / 1e6;
                r_gbM   = (cgb - cyc_gb0) / dt / 1e6;
                cyc_sn0 = csn; cyc_gb0 = cgb;
                const long ln = S9xApuScanlineMeter();
                r_lines = (ln - ln0) / dt / 1000.0;
                ln0 = ln;
                fps_last_frames = IPPU.TotalEmulatedFrames;
                fps_last_tick = now_tick;
            }

            TCHAR rateTxt[16][96] = {};
            // Nerd stats: I/O rates in frames/s (nominal SPC 32k, GB 48k),
            // snes 21.48M / gb 4.30M / ln 15.75k, splice counters, fills, trim.
            if (g_audiowave_nerd_stats)
            {
                _sntprintf(rateTxt[0], 95, _L(TEXT("SPC %.0f Hz (ratio %.5f)  emu %.1f fps  shown %u/%d  |  in %.1fk out %.1fk")),
                          spc_eff_hz, spc_ratio, fps_measured,
                          IPPU.DisplayedRenderedFrameCount, Memory.ROMFramesPerSecond,
                          r_spcin / 1000.0, r_spcout / 1000.0);
                _sntprintf(rateTxt[1], 95, _L(TEXT("GB %d Hz  |  in %.1fk out %.1fk drop %.0f/s  |  snes %.2fM  gb %.2fM  ln %.1fk")),
                          gb_rate, r_gbin / 1000.0, r_gbout / 1000.0, r_gbdrop,
                          r_snesM, r_gbM, r_lines);
                _sntprintf(rateTxt[2], 95, _L(TEXT("gbPad %ld  spcShort %ld  spcDrop %ld  |  gbFill %d  spcFill %d/%d  xS %.3f")),
                          S9xSGBMixGBPadSamples, S9xSGBMixSPCShortSamples,
                          S9xSpcDroppedSamples(),
                          S9xGetSampleCount(), S9xSpcSpaceFilled(), S9xSpcResamplerCapacity(),
                          S9xSpcGetDrcScale());
            }
            else
            {
                _sntprintf(rateTxt[0], 95, _L(TEXT("SPC %.0f Hz")), spc_eff_hz);
                _sntprintf(rateTxt[1], 95, _L(TEXT("GB %d Hz")), gb_rate);
                rateTxt[2][0] = 0;
            }
            lstrcpyn(rateTxt[3], _L(TEXT("pulse A (sweep)")), 96);
            lstrcpyn(rateTxt[4], _L(TEXT("pulse B")), 96);
            lstrcpyn(rateTxt[5], _L(TEXT("wave")), 96);
            lstrcpyn(rateTxt[6], _L(TEXT("noise")), 96);
            for (int i = 7; i < 15; ++i)
                rateTxt[i][0] = 0;
            _stprintf(rateTxt[15], TEXT("cart speaker"));
            for (int d = 0; d < nPanels; ++d)
            {
                const int s = order[d];
                int n;
                if (s < 3)
                {
                    n = S9xAudioWaveformSnapshot(s, buf, kAudioWaveFrames);
                }
                else if (s == 15)
                {
                    n = S9xAudioWaveformSnapshot(11, buf, kAudioWaveFrames);
                }
                else if (s >= 7)
                {
                    // SPC voice rings live in apu.cpp as streams 3..10.
                    n = S9xAudioWaveformSnapshot(s - 4, buf, kAudioWaveFrames);
                }
                else
                {
                    // GB channel rings are mono — expand in place to the
                    // stereo layout DrawWaveTrackRow expects.
                    short mono[kAudioWaveFrames];
                    n = S9xSGBGetChannelWaveform(s - 3, mono, kAudioWaveFrames);
                    for (int i = 0; i < n; ++i)
                    {
                        buf[i * 2 + 0] = mono[i];
                        buf[i * 2 + 1] = mono[i];
                    }
                }
                RECT panel;
                panel.left   = 0;
                panel.right  = cw;
                panel.top    = d * H;
                panel.bottom = (d == nPanels - 1) ? chPanels : ((d + 1) * H);
                DrawWaveTrackRow(hdc, panel, s, s == 0 || s == 1,
                                 s == 0 ? g_audiowave_spc_open : g_audiowave_gb_open,
                                 buf, n, rateTxt[s],
                                 (s < 3 || s == 15) ? sr : (s >= 7 ? 32000 : (int)gb_rate),
                                 d == nPanels - 1);
            }
            g_wave_meter_tick = GetTickCount();   // shared meter-decay clock

            // Footer strip: the reset-on-close checkbox.
            {
                RECT ft = { 0, chPanels, cw, ch };
                HBRUSH fbr = CreateSolidBrush(RGB(28, 28, 30));
                FillRect(hdc, &ft, fbr);
                DeleteObject(fbr);

                AudioWaveLayoutFooter(hdc);
                RECT cb = AudioWaveResetBoxRect(cr);
                fbr = CreateSolidBrush(g_audiowave_reset_on_close ? RGB(96, 150, 250) : RGB(52, 52, 56));
                FillRect(hdc, &cb, fbr);
                DeleteObject(fbr);
                fbr = CreateSolidBrush(g_audiowave_reset_on_close ? RGB(140, 180, 255) : RGB(80, 80, 86));
                FrameRect(hdc, &cb, fbr);
                DeleteObject(fbr);
                if (g_audiowave_reset_on_close)
                {
                    HPEN tick = CreatePen(PS_SOLID, 2, RGB(20, 30, 60));
                    HPEN oldp = (HPEN)SelectObject(hdc, tick);
                    MoveToEx(hdc, cb.left + 3, (cb.top + cb.bottom) / 2, NULL);
                    LineTo(hdc, cb.left + 5, cb.bottom - 3);
                    LineTo(hdc, cb.right - 3, cb.top + 2);
                    SelectObject(hdc, oldp);
                    DeleteObject(tick);
                }
                SetBkMode(hdc, TRANSPARENT);
                SetTextColor(hdc, RGB(150, 150, 156));
                {
                    const TCHAR *t = _L(TEXT("reset channels on close"));
                    TextOut(hdc, cb.right + 6, chPanels + 6, t, lstrlen(t));
                }

                // zoom selectbox: current scale mode + dropdown arrow
                {
                    const TCHAR *t = _L(TEXT("zoom"));
                    TextOut(hdc, g_wave_footer.zoomLabelX, chPanels + 6, t, lstrlen(t));
                }
                RECT zb = AudioWaveScaleBoxRect(cr);
                fbr = CreateSolidBrush(RGB(52, 52, 56));
                FillRect(hdc, &zb, fbr);
                DeleteObject(fbr);
                fbr = CreateSolidBrush(RGB(80, 80, 86));
                FrameRect(hdc, &zb, fbr);
                DeleteObject(fbr);
                SetTextColor(hdc, RGB(200, 200, 205));
                {
                    const TCHAR *t = _L(kAudioWaveScaleLabels[g_audiowave_scale]);
                    TextOut(hdc, zb.left + 6, chPanels + 6, t, lstrlen(t));
                }
                const int acy = (zb.top + zb.bottom) / 2;
                POINT arr[3] = { { zb.right - 15, acy - 2 },
                                 { zb.right - 7,  acy - 2 },
                                 { zb.right - 11, acy + 3 } };
                HBRUSH ab  = CreateSolidBrush(RGB(150, 150, 156));
                HPEN   ap  = CreatePen(PS_SOLID, 1, RGB(150, 150, 156));
                HBRUSH oab = (HBRUSH)SelectObject(hdc, ab);
                HPEN   oap = (HPEN)SelectObject(hdc, ap);
                Polygon(hdc, arr, 3);

                // rate selectbox: current refresh Hz + dropdown arrow
                SetTextColor(hdc, RGB(150, 150, 156));
                {
                    const TCHAR *t = _L(TEXT("rate"));
                    TextOut(hdc, g_wave_footer.rateLabelX, chPanels + 6, t, lstrlen(t));
                }
                RECT rb = AudioWaveRateBoxRect(cr);
                fbr = CreateSolidBrush(RGB(52, 52, 56));
                FillRect(hdc, &rb, fbr);
                DeleteObject(fbr);
                fbr = CreateSolidBrush(RGB(80, 80, 86));
                FrameRect(hdc, &rb, fbr);
                DeleteObject(fbr);
                int curHz = 10;
                for (int i = 0; i < kAudioWaveRefreshCount; ++i)
                    if (kAudioWaveRefreshOpts[i].ms == g_audiowave_refresh_ms)
                        curHz = kAudioWaveRefreshOpts[i].hz;
                TCHAR hzTxt[16];
                _sntprintf(hzTxt, 15, _L(TEXT("%d Hz")), curHz);
                hzTxt[15] = 0;
                SetTextColor(hdc, RGB(200, 200, 205));
                TextOut(hdc, rb.left + 6, chPanels + 6, hzTxt, lstrlen(hzTxt));
                const int rcy = (rb.top + rb.bottom) / 2;
                POINT arr2[3] = { { rb.right - 15, rcy - 2 },
                                  { rb.right - 7,  rcy - 2 },
                                  { rb.right - 11, rcy + 3 } };
                Polygon(hdc, arr2, 3);
                SelectObject(hdc, oab);
                SelectObject(hdc, oap);
                DeleteObject(ab);
                DeleteObject(ap);

                // stats-for-nerds checkbox
                RECT nb = AudioWaveNerdBoxRect(cr);
                fbr = CreateSolidBrush(g_audiowave_nerd_stats ? RGB(96, 150, 250) : RGB(52, 52, 56));
                FillRect(hdc, &nb, fbr);
                DeleteObject(fbr);
                fbr = CreateSolidBrush(g_audiowave_nerd_stats ? RGB(140, 180, 255) : RGB(80, 80, 86));
                FrameRect(hdc, &nb, fbr);
                DeleteObject(fbr);
                if (g_audiowave_nerd_stats)
                {
                    HPEN tick = CreatePen(PS_SOLID, 2, RGB(20, 30, 60));
                    HPEN oldp = (HPEN)SelectObject(hdc, tick);
                    MoveToEx(hdc, nb.left + 3, (nb.top + nb.bottom) / 2, NULL);
                    LineTo(hdc, nb.left + 5, nb.bottom - 3);
                    LineTo(hdc, nb.right - 3, nb.top + 2);
                    SelectObject(hdc, oldp);
                    DeleteObject(tick);
                }
                SetTextColor(hdc, RGB(150, 150, 156));
                {
                    const TCHAR *t = _L(TEXT("stats for nerds"));
                    TextOut(hdc, nb.right + 6, chPanels + 6, t, lstrlen(t));
                }
            }
            BitBlt(hdcWnd, 0, 0, cw, ch, hdc, 0, 0, SRCCOPY);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, 1);
            AudioWaveRecAbort(hwnd);
            S9xAudioWaveformEnable(false);
            if (g_wave_backdc)
            {
                if (g_wave_backbmp)
                {
                    SelectObject(g_wave_backdc, g_wave_backold);
                    DeleteObject(g_wave_backbmp);
                }
                DeleteDC(g_wave_backdc);
                g_wave_backdc  = NULL;
                g_wave_backbmp = NULL;
                g_wave_backold = NULL;
                g_wave_backw = g_wave_backh = 0;
            }
            if (g_audiowave_reset_on_close)
            {
                // Default: mutes and solos were listening experiments —
                // restore the all-on state Sound > Channels starts with.
                g_wave_solo_spc = g_wave_solo_gb = 0;
                g_wave_solo_spc_grp = g_wave_solo_gb_grp = g_wave_solo_speaker = false;
                GUI.SoundChannelEnable = 255;
                GUI.GBChannelEnable    = 0x0F;
                g_wave_speaker_on      = true;
                AudioWaveApplyAudibility();
            }
            else
            {
                // Keep what's audible right now: bake engaged solos into the
                // plain channel masks (there is no UI left to unsolo once the
                // viewer is gone), so Sound > Channels keeps showing them.
                uint8 effSpc, effGb;
                AudioWaveEffectiveMasks(&effSpc, &effGb);
                GUI.SoundChannelEnable = effSpc;
                GUI.GBChannelEnable    = effGb;
                g_wave_speaker_on      = AudioWaveSpeakerAudible();
                g_wave_solo_spc = g_wave_solo_gb = 0;
                g_wave_solo_spc_grp = g_wave_solo_gb_grp = g_wave_solo_speaker = false;
                AudioWaveApplyAudibility();
            }
            g_audiowave_hwnd = NULL;
            return 0;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

static void ToggleAudioWaveform(HINSTANCE hInst, HWND parent)
{
    if (g_audiowave_hwnd)
    {
        DestroyWindow(g_audiowave_hwnd);
        g_audiowave_hwnd = NULL;
        return;
    }

    static bool s_class_registered = false;
    if (!s_class_registered)
    {
        WNDCLASSEX wc = {};
        wc.cbSize        = sizeof(wc);
        wc.style         = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc   = AudioWaveProc;
        wc.hInstance     = hInst;
        wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
        wc.lpszClassName = kAudioWaveClass;
        RegisterClassEx(&wc);
        s_class_registered = true;
    }

    S9xAudioWaveformEnable(true);
    // Fresh splice-health counts per viewer session — the diagnostic
    // question is "is it climbing right now", not the lifetime total.
    S9xSGBMixGBPadSamples    = 0;
    S9xSGBMixSPCShortSamples = 0;
    g_audiowave_hwnd = CreateWindowEx(
        0, kAudioWaveClass,
        _L(TEXT("Audio Waveform  (click SPC/GB to expand channels)")),
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 800, 560,
        parent, NULL, hInst, NULL);
    if (g_audiowave_hwnd)
        ShowWindow(g_audiowave_hwnd, SW_SHOW);
    else
        S9xAudioWaveformEnable(false);
}

static WNDPROC lpfnOldWndProc;

LRESULT CALLBACK GroupBoxCheckBoxTitle(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	RECT checkBoxRect;
	if(message==WM_PAINT) {
		HWND checkHwnd=GetDlgItem(GetParent(hWnd),IDC_SHADER_ENABLED);
		GetClientRect(checkHwnd,&checkBoxRect);
		MapWindowPoints(checkHwnd,hWnd,(LPPOINT)&checkBoxRect,2);
		ValidateRect(hWnd,&checkBoxRect);
	}
	return CallWindowProc(lpfnOldWndProc, hWnd, message, wParam, lParam);
}

void SelectOutputMethodInVideoDropdown(HWND hDlg, OutputMethod method)
{
	// select item with corresponding itemdata
	int item_count = SendDlgItemMessage(hDlg, IDC_OUTPUTMETHOD, CB_GETCOUNT, 0, 0);
	for (int index = 0; index < item_count; index++) {
		int item_data = SendDlgItemMessage(hDlg, IDC_OUTPUTMETHOD, CB_GETITEMDATA, index, 0);
		if (item_data == method)
			SendDlgItemMessage(hDlg, IDC_OUTPUTMETHOD, CB_SETCURSEL, index, 0);
	}
}

// The widescreen choice: None, then each width the table has for the loaded
// game. False when the game has none, and the choice is not offered.
static bool WinFillWidescreenChoice (HWND hDlg)
{
	const SWidescreenGame *rows[8];
	const int n = S9xWidescreenVariants(rows, 8);

	SendDlgItemMessage(hDlg, IDC_WIDESCREEN, CB_RESETCONTENT, 0, 0);
	SendDlgItemMessage(hDlg, IDC_WIDESCREEN, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("None")));
	int current = 0;
	for (int i = 0; i < n; i++)
	{
		SendDlgItemMessageA(hDlg, IDC_WIDESCREEN, CB_ADDSTRING, 0, (LPARAM)rows[i]->Name);
		if (Settings.Widescreen.Mode != WS_MODE_OFF && rows[i]->Aspect == Settings.Widescreen.Aspect)
			current = i + 1;
	}
	SendDlgItemMessage(hDlg, IDC_WIDESCREEN, CB_SETCURSEL, (WPARAM)current, 0);
	return (n > 0);
}

// The choice into Settings: the switch, and the width as columns a side.
static void WinTakeWidescreenChoice (HWND hDlg)
{
	const SWidescreenGame *rows[8];
	const int n = S9xWidescreenVariants(rows, 8);
	const int sel = (int)SendDlgItemMessage(hDlg, IDC_WIDESCREEN, CB_GETCURSEL, 0, 0);

	Settings.Widescreen.Mode = (sel > 0 && sel <= n) ? WS_MODE_ON : WS_MODE_OFF;
	if (sel > 0 && sel <= n)
		Settings.Widescreen.Aspect = rows[sel - 1]->Aspect;
	S9xUpdateWidescreen();
}

INT_PTR CALLBACK DlgFunky(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	int index;
	TCHAR s[80];
	char temp[80];
	TCHAR openFileName[MAX_PATH];
	OPENFILENAME ofn;

	// temporary GUI state for restoring after previewing while selecting options
	static int prevScale, prevScaleHiRes, prevPPL, prevGBFrameBlend, prevGBFrameBlendLayer, prevGBFrameBlendAuto;
	static bool prevStretch, prevAspectRatio, prevHeightExtend, prevAutoDisplayMessages, prevBilinearFilter, prevShaderEnabled, prevBlendHires, prevIntegerScaling, prevNTSCScanlines;
	static uint8 prevWidescreen;
	static uint16 prevWidescreenAspect;
	static int prevAspectWidth;
	static OutputMethod prevOutputMethod;
	static TCHAR prevD3DShaderFile[MAX_PATH],prevOGLShaderFile[MAX_PATH];

	switch(msg)
	{

	case WM_INITDIALOG:
		LocalizeDialog(hDlg);
    {
        WinRefreshDisplay();

        CreateToolTip(IDC_EMUFULLSCREEN, hDlg, _L(TEXT("Emulate fullscreen by creating a window that spans the entire screen when going fullscreen")));
        CreateToolTip(IDC_AUTOFRAME, hDlg, _L(TEXT("Try to achieve 50/60 fps by limiting the speed and skipping at most 'max skipped frames'")));
        CreateToolTip(IDC_MAXSKIP, hDlg, _L(TEXT("Try to achieve 50/60 fps by limiting the speed and skipping at most 'max skipped frames'")));
        CreateToolTip(IDC_FIXEDSKIP, hDlg, _L(TEXT("Always skip a fixed number of frames - no speed limit")));
        CreateToolTip(IDC_SKIPCOUNT, hDlg, _L(TEXT("Always skip a fixed number of frames - no speed limit")));
        CreateToolTip(IDC_HIRES, hDlg, _L(TEXT("Support the hi-res mode that a few games use, otherwise render them in low-res")));
        CreateToolTip(IDC_HEIGHT_EXTEND, hDlg, _L(TEXT("Display an extra 15 pixels at the bottom, which few games use. Also increases AVI output size from 256x224 to 256x240")));
        CreateToolTip(IDC_MESSAGES_IN_IMAGE, hDlg, _L(TEXT("Draw text inside the SNES image (will get into AVIs, screenshots, and filters)")));
        CreateToolTip(IDC_BILINEAR_MODE7, hDlg, _L(TEXT("Smooth the rotated and scaled Mode 7 backgrounds (F-Zero, Super Mario Kart, Pilotwings) by blending neighbouring pixels. A real SNES draws them blocky")));
        CreateToolTip(IDC_WIDESCREEN, hDlg, _L(TEXT("Apply the built-in widescreen patch to this game at the selected width. The patch is applied in memory only, and the game restarts. Available for supported games only")));
		CreateToolTip(IDC_MESSAGES_SCALE, hDlg, _L(TEXT("Try to scale messages with EPX instead of Simple, only works for 2x and 3x and when displaying after filters")));

        prevOutputMethod = GUI.outputMethod;
        prevScale = GUI.Scale;
        prevScaleHiRes = GUI.ScaleHiRes;
        prevPPL = GFX.RealPPL;
        prevStretch = GUI.Stretch;
        prevBilinearFilter = Settings.BilinearFilter;
        prevAspectRatio = GUI.AspectRatio;
        prevAspectWidth = GUI.AspectWidth;
		prevIntegerScaling = GUI.IntegerScaling;
		prevHeightExtend = Settings.ShowOverscan;
        prevAutoDisplayMessages = Settings.AutoDisplayMessages != 0;
        prevShaderEnabled = GUI.shaderEnabled;
        prevBlendHires = GUI.BlendHiRes;
		prevNTSCScanlines = GUI.NTSCScanlines;
		prevWidescreen = Settings.Widescreen.Mode;
		prevWidescreenAspect = Settings.Widescreen.Aspect;
		prevGBFrameBlend = Settings.GBFrameBlend;
		prevGBFrameBlendLayer = Settings.GBFrameBlendLayer;
		prevGBFrameBlendAuto = Settings.GBFrameBlendAuto;

        lstrcpy(prevD3DShaderFile, GUI.D3DshaderFileName);
        lstrcpy(prevOGLShaderFile, GUI.OGLshaderFileName);

        _stprintf(s, TEXT("%s %dx%d %dbit %dHz"), _L(TEXT("Current:")), GUI.FullscreenMode.width, GUI.FullscreenMode.height, GUI.FullscreenMode.depth, GUI.FullscreenMode.rate);
        SendDlgItemMessage(hDlg, IDC_CURRMODE, WM_SETTEXT, 0, (LPARAM)s);

        if (GUI.DoubleBuffered)
            SendDlgItemMessage(hDlg, IDC_DBLBUFFER, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);
        if (GUI.Vsync)
            SendDlgItemMessage(hDlg, IDC_VSYNC, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);
		if (GUI.ReduceInputLag)
			SendDlgItemMessage(hDlg, IDC_REDUCEINPUTLAG, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);
		if (GUI.NTSCScanlines)
			SendDlgItemMessage(hDlg, IDC_NTSCSCANLINES, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);
        SendDlgItemMessage(hDlg, IDC_FRAMERATESKIPSLIDER, TBM_SETRANGE, (WPARAM)true, (LPARAM)MAKELONG(0, 9));
        if (Settings.SkipFrames != AUTO_FRAMERATE)
            SendDlgItemMessage(hDlg, IDC_FRAMERATESKIPSLIDER, TBM_SETPOS, (WPARAM)true, (LPARAM)Settings.SkipFrames);
        EnableWindow(GetDlgItem(hDlg, IDC_TRANS), TRUE);
        if (Settings.Transparency)
            SendDlgItemMessage(hDlg, IDC_TRANS, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);
        if (Settings.BilinearMode7)
            SendDlgItemMessage(hDlg, IDC_BILINEAR_MODE7, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);

        if (GUI.BlendHiRes)
            SendDlgItemMessage(hDlg, IDC_HIRESBLEND, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);
        // Only a game with a widescreen hack in the table is offered the choice.
        {
            const bool wide = WinFillWidescreenChoice(hDlg);
            ShowWindow(GetDlgItem(hDlg, IDC_WIDESCREEN_GROUP), wide ? SW_SHOW : SW_HIDE);
            ShowWindow(GetDlgItem(hDlg, IDC_WIDESCREEN), wide ? SW_SHOW : SW_HIDE);
        }
        SendDlgItemMessage(hDlg, IDC_BLEND_GB_FRAMES, CB_RESETCONTENT, 0, 0);
        SendDlgItemMessage(hDlg, IDC_BLEND_GB_FRAMES, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("Off")));
        SendDlgItemMessage(hDlg, IDC_BLEND_GB_FRAMES, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("Simple Blend")));
        SendDlgItemMessage(hDlg, IDC_BLEND_GB_FRAMES, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("LCD Blend")));
        SendDlgItemMessage(hDlg, IDC_BLEND_GB_FRAMES, CB_SETCURSEL, (WPARAM)(Settings.GBFrameBlend <= GB_BLEND_LCD ? Settings.GBFrameBlend : GB_BLEND_OFF), 0);

        SendDlgItemMessage(hDlg, IDC_BLEND_GB_LAYER, CB_RESETCONTENT, 0, 0);
        SendDlgItemMessage(hDlg, IDC_BLEND_GB_LAYER, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("All")));
        SendDlgItemMessage(hDlg, IDC_BLEND_GB_LAYER, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("Background")));
        SendDlgItemMessage(hDlg, IDC_BLEND_GB_LAYER, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("Window")));
        SendDlgItemMessage(hDlg, IDC_BLEND_GB_LAYER, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("Sprites")));
        SendDlgItemMessage(hDlg, IDC_BLEND_GB_LAYER, CB_SETCURSEL, (WPARAM)(Settings.GBFrameBlendLayer <= GB_BLEND_LAYER_SPRITES ? Settings.GBFrameBlendLayer : GB_BLEND_LAYER_ALL), 0);
        if (Settings.GBFrameBlendAuto)
            SendDlgItemMessage(hDlg, IDC_GB_BLEND_AUTO, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);
        CreateToolTip(IDC_BLEND_GB_FRAMES, hDlg, TEXT("Game Boy frame-blend mode: Simple Blend = 50/50 of the last two frames (cancels flicker-transparency); LCD Blend = slow-decay LCD-style ghosting"));
        CreateToolTip(IDC_BLEND_GB_LAYER, hDlg, TEXT("Which Game Boy layer to blend: Background (BG) keeps moving sprites crisp; Window = the window/HUD layer; Sprites = objects only; All blends everything"));
        CreateToolTip(IDC_GB_BLEND_AUTO, hDlg, _L(TEXT("Auto Layer Transparency: pick the blend per game from a built-in list of known flicker-transparency games (off for the rest). Uncheck to set the mode/layer manually for every Game Boy game.")));

        SendDlgItemMessage(hDlg, IDC_GB_CAMERA_LIST, CB_RESETCONTENT, 0, 0);
        {
            std::vector<std::wstring> camNames;
            GBCameraEnumerate(camNames);
            for (size_t ci = 0; ci < camNames.size(); ++ci)
                SendDlgItemMessageW(hDlg, IDC_GB_CAMERA_LIST, CB_ADDSTRING, 0, (LPARAM)camNames[ci].c_str());
            int camSel = (int)Settings.GBVideoCameraIndex;
            if (camSel < 0 || camSel >= (int)camNames.size())
                camSel = camNames.empty() ? -1 : 0;
            if (camSel >= 0)
                SendDlgItemMessage(hDlg, IDC_GB_CAMERA_LIST, CB_SETCURSEL, (WPARAM)camSel, 0);
            if (Settings.GBVideoCamera)
                SendDlgItemMessage(hDlg, IDC_GB_ENABLE_CAMERA, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);
            EnableWindow(GetDlgItem(hDlg, IDC_GB_CAMERA_LIST), Settings.GBVideoCamera && !camNames.empty());
        }
        CreateToolTip(IDC_GB_ENABLE_CAMERA, hDlg, _L(TEXT("Feed a connected USB webcam into the Game Boy Camera (Pocket Camera) cartridge's image sensor. With this off (or no camera connected) the in-game viewfinder is blank.")));

        // The Game Boy Image options only apply to a Game Boy / GBC / SGB game —
        // grey them out for SNES titles (or when nothing is loaded). With Auto on,
        // the two dropdowns are list-driven so they're greyed too; the layer one
        // also needs blending to be on (mode != Off).
        {
            BOOL gbActive = (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive) ? TRUE : FALSE;
            BOOL manual   = gbActive && !Settings.GBFrameBlendAuto;
            EnableWindow(GetDlgItem(hDlg, IDC_GB_IMAGE_GROUP),  gbActive);
            EnableWindow(GetDlgItem(hDlg, IDC_GB_BLEND_AUTO),   gbActive);
            EnableWindow(GetDlgItem(hDlg, IDC_BLEND_GB_FRAMES), manual);
            EnableWindow(GetDlgItem(hDlg, IDC_BLEND_GB_LAYER),  manual && Settings.GBFrameBlend != GB_BLEND_OFF);
        }
        if (Settings.ShowOverscan)
            SendDlgItemMessage(hDlg, IDC_HEIGHT_EXTEND, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);
        if (Settings.AutoDisplayMessages)
            SendDlgItemMessage(hDlg, IDC_MESSAGES_IN_IMAGE, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);
        if (Settings.SkipFrames == AUTO_FRAMERATE)
            SendDlgItemMessage(hDlg, IDC_AUTOFRAME, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);
        if (GUI.Stretch)
        {
            SendDlgItemMessage(hDlg, IDC_STRETCH, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);
        }

		if (GUI.AspectRatio)
			SendDlgItemMessage(hDlg, IDC_ASPECT, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);

		EnableWindow(GetDlgItem(hDlg, IDC_INTEGERSCALING), GUI.AspectRatio);

		if (GUI.IntegerScaling)
			SendDlgItemMessage(hDlg, IDC_INTEGERSCALING, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);

		SendDlgItemMessage(hDlg, IDC_ASPECTDROP, CB_ADDSTRING, 0, (LPARAM)TEXT("8:7"));
        SendDlgItemMessage(hDlg, IDC_ASPECTDROP, CB_ADDSTRING, 0, (LPARAM)TEXT("4:3"));
        switch (GUI.AspectWidth) {
        case ASPECT_WIDTH_4_3:
            SendDlgItemMessage(hDlg, IDC_ASPECTDROP, CB_SETCURSEL, (WPARAM)0, 0);
            break;
        case ASPECT_WIDTH_8_7:
            SendDlgItemMessage(hDlg, IDC_ASPECTDROP, CB_SETCURSEL, (WPARAM)1, 0);
            break;
        default:
            SendDlgItemMessage(hDlg, IDC_ASPECTDROP, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("Custom")));
            SendDlgItemMessage(hDlg, IDC_ASPECTDROP, CB_SETCURSEL, (WPARAM)2, 0);
            break;
        }

        if (GUI.FullScreen || GUI.EmulatedFullscreen)
            SendDlgItemMessage(hDlg, IDC_FULLSCREEN, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);
        if (GUI.EmulateFullscreen)
            SendDlgItemMessage(hDlg, IDC_EMUFULLSCREEN, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);
        if (GUI.FullscreenOnOpen)
            SendDlgItemMessage(hDlg, IDC_FULLSCREEN_ON_OPEN, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);
        if (Settings.BilinearFilter)
            SendDlgItemMessage(hDlg, IDC_BILINEAR, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);
        if (Settings.DisplayFrameRate)
            SendDlgItemMessage(hDlg, IDC_SHOWFPS, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);

        if (Settings.SkipFrames == AUTO_FRAMERATE) {
            SendDlgItemMessage(hDlg, IDC_AUTOFRAME, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);
            EnableWindow(GetDlgItem(hDlg, IDC_SKIPCOUNT), FALSE);
        }
        else {
            SendDlgItemMessage(hDlg, IDC_FIXEDSKIP, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);
            EnableWindow(GetDlgItem(hDlg, IDC_MAXSKIP), FALSE);
        }
        SendDlgItemMessage(hDlg, IDC_SPIN_MAX_SKIP_DISP, UDM_SETRANGE, 0, MAKELPARAM((short)59, (short)0));
        SendDlgItemMessage(hDlg, IDC_SPIN_MAX_SKIP_DISP, UDM_SETPOS, 0, Settings.AutoMaxSkipFrames);
        SendDlgItemMessage(hDlg, IDC_SPIN_MAX_SKIP_DISP_FIXED, UDM_SETRANGE, 0, MAKELPARAM((short)59, (short)0));
        SendDlgItemMessage(hDlg, IDC_SPIN_MAX_SKIP_DISP_FIXED, UDM_SETPOS, 0, Settings.SkipFrames == AUTO_FRAMERATE ? 0 : Settings.SkipFrames);
		SendDlgItemMessage(hDlg, IDC_SPIN_OSD_SIZE, UDM_SETRANGE, 0, MAKELPARAM(160, 24));
		SendDlgItemMessage(hDlg, IDC_SPIN_OSD_SIZE, UDM_SETPOS, 0, GUI.OSDSize);

        if (GUI.shaderEnabled) {
            SendDlgItemMessage(hDlg, IDC_SHADER_ENABLED, BM_SETCHECK, (WPARAM)BST_CHECKED, 0);
            EnableWindow(GetDlgItem(hDlg, IDC_SHADER_HLSL_FILE), TRUE);
            EnableWindow(GetDlgItem(hDlg, IDC_SHADER_HLSL_BROWSE), TRUE);
            EnableWindow(GetDlgItem(hDlg, IDC_SHADER_GLSL_FILE), TRUE);
            EnableWindow(GetDlgItem(hDlg, IDC_SHADER_GLSL_BROWSE), TRUE);
            EnableWindow(GetDlgItem(hDlg, IDC_SHADER_GLSL_PARAMETERS), TRUE);
        }
        SetDlgItemText(hDlg, IDC_SHADER_HLSL_FILE, GUI.D3DshaderFileName);
        SetDlgItemText(hDlg, IDC_SHADER_GLSL_FILE, GUI.OGLshaderFileName);

        lpfnOldWndProc = (WNDPROC)SetWindowLongPtr(GetDlgItem(hDlg, IDC_SHADER_GROUP), GWLP_WNDPROC, (LONG_PTR)GroupBoxCheckBoxTitle);

        EnableWindow(GetDlgItem(hDlg, IDC_ASPECT), GUI.Stretch);

        // add output method to droplist with itemdata set to their enum value
        auto InsertOutputMethod = [&](LPARAM text, int value) {
            auto inserted_index = SendDlgItemMessage(hDlg, IDC_OUTPUTMETHOD, CB_ADDSTRING, 0, text);
            SendDlgItemMessage(hDlg, IDC_OUTPUTMETHOD, CB_SETITEMDATA, inserted_index, value);
        };
#if DIRECTDRAW_SUPPORT
        InsertOutputMethod((LPARAM)TEXT("DirectDraw"), DIRECTDRAW);
#endif
        InsertOutputMethod((LPARAM)TEXT("Direct3D"), DIRECT3D);
        InsertOutputMethod((LPARAM)TEXT("OpenGL"), OPENGL);
        InsertOutputMethod((LPARAM)TEXT("Vulkan"), VULKAN);

        SelectOutputMethodInVideoDropdown(hDlg, GUI.outputMethod);

        // add all the GUI.Scale filters to the combo box
        for (int filter = 0; filter < (int)NUM_FILTERS; filter++)
        {
            strcpy(temp, GetFilterName((RenderFilter)filter));
            SendDlgItemMessageA(hDlg, IDC_FILTERBOX, CB_ADDSTRING, 0, (LPARAM)(LPCTSTR)temp);
        }
        for (int filter = 0, hiResPos = 0; filter < (int)NUM_FILTERS; filter++)
        {
            if (GetFilterHiResSupport((RenderFilter)filter))
            {
                strcpy(temp, GetFilterName((RenderFilter)filter));
                SendDlgItemMessageA(hDlg, IDC_FILTERBOX2, CB_ADDSTRING, 0, (LPARAM)(LPCTSTR)temp);
                if (GUI.ScaleHiRes == filter)
                    SendDlgItemMessage(hDlg, IDC_FILTERBOX2, CB_SETCURSEL, (WPARAM)hiResPos, 0);
                hiResPos++;
            }
        }

        SendDlgItemMessage(hDlg, IDC_FILTERBOX, CB_SETCURSEL, (WPARAM)GUI.Scale, 0);

        UpdateModeComboBox(GetDlgItem(hDlg, IDC_RESOLUTION));

        // have to start focus on something like this or Escape won't exit the dialog
        SetFocus(hDlg);

        break;
    }
	case WM_CLOSE:
	case WM_DESTROY:
		break;
	case WM_COMMAND:

		switch(LOWORD(wParam))
		{
		case IDC_STRETCH:
			// for some reason this screws up the fullscreen mode clipper if it happens before the refresh
			if(IsDlgButtonChecked(hDlg, IDC_STRETCH)==BST_CHECKED)
			{
				EnableWindow(GetDlgItem(hDlg, IDC_ASPECT), TRUE);
			}
			else
			{
				EnableWindow(GetDlgItem(hDlg, IDC_ASPECT), FALSE);
			}

			GUI.Stretch = (bool)(IsDlgButtonChecked(hDlg,IDC_STRETCH)==BST_CHECKED);
			// refresh screen, so the user can see the new mode
			// (assuming the dialog box isn't completely covering the game window)
			WinDisplayApplyChanges();

			WinRefreshDisplay();
			break;

		case IDC_BILINEAR:

			Settings.BilinearFilter = (bool)(IsDlgButtonChecked(hDlg,IDC_BILINEAR)==BST_CHECKED);

			//// refresh screen, so the user can see the new stretch mode
			WinDisplayApplyChanges();

			WinRefreshDisplay();
			break;

		case IDC_MESSAGES_IN_IMAGE:
		case IDC_MESSAGES_SCALE:
			Settings.AutoDisplayMessages = (bool)(IsDlgButtonChecked(hDlg,IDC_MESSAGES_IN_IMAGE)==BST_CHECKED);
			if(Settings.AutoDisplayMessages)
			{
				if(GFX.InfoString.empty()) {
					GFX.InfoString = "Test message!";
					GFX.InfoStringTimeout = 1;
				}
				S9xDisplayMessages(GFX.Screen, GFX.RealPPL, IPPU.RenderedScreenWidth, IPPU.RenderedScreenHeight, 1);
				EnableWindow(GetDlgItem(hDlg, IDC_MESSAGES_SCALE), FALSE);
			}
			else
			{
				EnableWindow(GetDlgItem(hDlg, IDC_MESSAGES_SCALE), TRUE);
			}
			// refresh screen, so the user can see the new mode
			WinRefreshDisplay();
			break;

		case IDC_INTEGERSCALING:
			GUI.IntegerScaling = (bool)(IsDlgButtonChecked(hDlg, IDC_INTEGERSCALING) == BST_CHECKED);
			WinDisplayApplyChanges();
			WinRefreshDisplay();
			break;

		case IDC_ASPECT:
			GUI.AspectRatio = (bool)(IsDlgButtonChecked(hDlg,IDC_ASPECT)==BST_CHECKED);
			EnableWindow(GetDlgItem(hDlg, IDC_INTEGERSCALING), GUI.AspectRatio);
			// refresh screen, so the user can see the new mode
			WinDisplayApplyChanges();

			WinRefreshDisplay();
			break;
		case IDC_ASPECTDROP:
			if(HIWORD(wParam)==CBN_SELCHANGE) {
				int newsel = SendDlgItemMessage(hDlg,IDC_ASPECTDROP,CB_GETCURSEL,0,0);
				switch(newsel) {
					case 0:
						GUI.AspectWidth = ASPECT_WIDTH_4_3;
						break;
					case 1:
						GUI.AspectWidth = ASPECT_WIDTH_8_7;
						break;
					default:
						GUI.AspectWidth = prevAspectWidth;
						break;
				}
				WinDisplayApplyChanges();
				WinRefreshDisplay();
			}
			break;

		case IDC_HEIGHT_EXTEND:
			Settings.ShowOverscan = (bool)(IsDlgButtonChecked(hDlg,IDC_HEIGHT_EXTEND)==BST_CHECKED);
			// refresh screen, so the user can see the new mode
			WinDisplayApplyChanges();

			WinRefreshDisplay();
			break;

		case IDC_NTSCSCANLINES:
			GUI.NTSCScanlines = (bool)(IsDlgButtonChecked(hDlg, IDC_NTSCSCANLINES) == BST_CHECKED);
			WinDisplayApplyChanges();
			WinRefreshDisplay();
			break;

		case IDC_HIRESBLEND:
			GUI.BlendHiRes = (bool)(IsDlgButtonChecked(hDlg,IDC_HIRESBLEND)==BST_CHECKED);
			WinRefreshDisplay();
			break;

		case IDC_WIDESCREEN:
			// Nothing to preview: the width only means anything with the cart
			// that goes with it, and OK loads that cart.
			break;

		case IDC_BLEND_GB_FRAMES:
			if (HIWORD(wParam) == CBN_SELCHANGE)
			{
				int sel = SendDlgItemMessage(hDlg, IDC_BLEND_GB_FRAMES, CB_GETCURSEL, 0, 0);
				Settings.GBFrameBlend = (sel == CB_ERR) ? GB_BLEND_OFF : (uint8)sel;
				EnableWindow(GetDlgItem(hDlg, IDC_BLEND_GB_LAYER), Settings.GBFrameBlend != GB_BLEND_OFF);
				WinRefreshDisplay();
			}
			break;

		case IDC_BLEND_GB_LAYER:
			if (HIWORD(wParam) == CBN_SELCHANGE)
			{
				int sel = SendDlgItemMessage(hDlg, IDC_BLEND_GB_LAYER, CB_GETCURSEL, 0, 0);
				Settings.GBFrameBlendLayer = (sel == CB_ERR) ? GB_BLEND_LAYER_ALL : (uint8)sel;
				WinRefreshDisplay();
			}
			break;

		case IDC_GB_BLEND_AUTO:
			Settings.GBFrameBlendAuto = (IsDlgButtonChecked(hDlg, IDC_GB_BLEND_AUTO) == BST_CHECKED);
			if (Settings.GBFrameBlendAuto)
			{
				// Re-pick the blend for the loaded game from the table and reflect
				// it in the (now disabled) dropdowns.
				S9xSGBApplyAutoBlend();
				SendDlgItemMessage(hDlg, IDC_BLEND_GB_FRAMES, CB_SETCURSEL, (WPARAM)(Settings.GBFrameBlend <= GB_BLEND_LCD ? Settings.GBFrameBlend : GB_BLEND_OFF), 0);
				SendDlgItemMessage(hDlg, IDC_BLEND_GB_LAYER,  CB_SETCURSEL, (WPARAM)(Settings.GBFrameBlendLayer <= GB_BLEND_LAYER_SPRITES ? Settings.GBFrameBlendLayer : GB_BLEND_LAYER_ALL), 0);
			}
			EnableWindow(GetDlgItem(hDlg, IDC_BLEND_GB_FRAMES), !Settings.GBFrameBlendAuto);
			EnableWindow(GetDlgItem(hDlg, IDC_BLEND_GB_LAYER),  !Settings.GBFrameBlendAuto && Settings.GBFrameBlend != GB_BLEND_OFF);
			WinRefreshDisplay();
			break;

		case IDC_GB_ENABLE_CAMERA:
			EnableWindow(GetDlgItem(hDlg, IDC_GB_CAMERA_LIST),
				IsDlgButtonChecked(hDlg, IDC_GB_ENABLE_CAMERA) == BST_CHECKED);
			break;

		case IDC_AUTOFRAME:
			if(BN_CLICKED==HIWORD(wParam)||BN_DBLCLK==HIWORD(wParam))
			{
				EnableWindow(GetDlgItem(hDlg, IDC_MAXSKIP), TRUE);
				EnableWindow(GetDlgItem(hDlg, IDC_SKIPCOUNT), FALSE);
				return true;

			}
			break;
		case IDC_FIXEDSKIP:
			if(BN_CLICKED==HIWORD(wParam)||BN_DBLCLK==HIWORD(wParam))
			{
				EnableWindow(GetDlgItem(hDlg, IDC_MAXSKIP), FALSE);
				EnableWindow(GetDlgItem(hDlg, IDC_SKIPCOUNT), TRUE);
				return true;

			}
			break;
		case IDC_OUTPUTMETHOD:
			if(HIWORD(wParam)==CBN_SELCHANGE) {
                int index = SendDlgItemMessage(hDlg, IDC_OUTPUTMETHOD, CB_GETCURSEL, 0, 0);
				OutputMethod newOut = (OutputMethod)SendDlgItemMessage(hDlg, IDC_OUTPUTMETHOD, CB_GETITEMDATA, index, 0);
				if(GUI.outputMethod==newOut)
					break;
				if(GUI.FullScreen)
					ToggleFullScreen();
				GUI.outputMethod=newOut;

				WinDisplayReset();
				UpdateModeComboBox(GetDlgItem(hDlg,IDC_RESOLUTION));
				WinRefreshDisplay();
				UpdateWindow(GUI.hWnd);
			}
			break;
		case IDC_SHADER_ENABLED:
			GUI.shaderEnabled = (bool)(IsDlgButtonChecked(hDlg,IDC_SHADER_ENABLED)==BST_CHECKED);
			EnableWindow(GetDlgItem(hDlg, IDC_SHADER_GROUP),GUI.shaderEnabled);
			EnableWindow(GetDlgItem(hDlg, IDC_SHADER_HLSL_FILE),GUI.shaderEnabled);
			EnableWindow(GetDlgItem(hDlg, IDC_SHADER_HLSL_BROWSE),GUI.shaderEnabled);
			EnableWindow(GetDlgItem(hDlg, IDC_SHADER_GLSL_FILE),GUI.shaderEnabled);
			EnableWindow(GetDlgItem(hDlg, IDC_SHADER_GLSL_BROWSE),GUI.shaderEnabled);
			EnableWindow(GetDlgItem(hDlg, IDC_SHADER_GLSL_PARAMETERS), GUI.shaderEnabled);

			GetDlgItemText(hDlg,IDC_SHADER_HLSL_FILE,GUI.D3DshaderFileName,MAX_PATH);
			GetDlgItemText(hDlg,IDC_SHADER_GLSL_FILE,GUI.OGLshaderFileName,MAX_PATH);
			WinDisplayApplyChanges();
			WinRefreshDisplay();
			break;
		case IDC_SHADER_HLSL_BROWSE:
			GetDlgItemText(hDlg,IDC_SHADER_HLSL_FILE,openFileName,MAX_PATH);
			memset((LPVOID)&ofn, 0, sizeof(OPENFILENAME));

			ofn.lStructSize = sizeof(OPENFILENAME);
			ofn.hwndOwner = hDlg;
			ofn.lpstrFilter = TEXT("Shader Files\0*.shader;*.cg;*.cgp\0All Files\0*.*\0\0");
			ofn.lpstrFile = openFileName;
			ofn.lpstrTitle = TEXT("Select Shader");
			ofn.lpstrDefExt = TEXT("shader");
			ofn.nMaxFile = MAX_PATH;
			ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
			if(GetOpenFileName(&ofn)) {
				SetDlgItemText(hDlg,IDC_SHADER_HLSL_FILE,openFileName);
				lstrcpy(GUI.D3DshaderFileName,openFileName);
				WinDisplayApplyChanges();
				WinRefreshDisplay();
			}
			break;
		case IDC_SHADER_GLSL_BROWSE:
			GetDlgItemText(hDlg,IDC_SHADER_GLSL_FILE,openFileName,MAX_PATH);
			memset((LPVOID)&ofn, 0, sizeof(OPENFILENAME));

			ofn.lStructSize = sizeof(OPENFILENAME);
			ofn.hwndOwner = hDlg;
			ofn.lpstrFilter = TEXT("Shader Files\0*.shader;*.cg;*.cgp;*.glsl;*.glslp;*.slang;*.slangp\0All Files\0*.*\0\0");
			ofn.lpstrFile = openFileName;
			ofn.lpstrTitle = TEXT("Select Shader");
			ofn.lpstrDefExt = TEXT("shader");
			ofn.nMaxFile = MAX_PATH;
			ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
			if(GetOpenFileName(&ofn)) {
				SetDlgItemText(hDlg,IDC_SHADER_GLSL_FILE,openFileName);
				lstrcpy(GUI.OGLshaderFileName,openFileName);
				WinDisplayApplyChanges();
				WinRefreshDisplay();
			}
			break;
        case IDC_SHADER_GLSL_PARAMETERS:
        {
            GetDlgItemText(hDlg, IDC_SHADER_GLSL_FILE, GUI.OGLshaderFileName, MAX_PATH);
			int len = lstrlen(GUI.OGLshaderFileName);
            if((len < 6 || _tcsncicmp(&GUI.OGLshaderFileName[len - 6], TEXT(".glslp"), 6)) &&
			   (len < 7 || _tcsncicmp(&GUI.OGLshaderFileName[len - 7], TEXT(".slangp"), 7))) {
                MessageBox(GUI.hWnd, _L(TEXT("Parameters are only supported for .glslp and .slangp shaders")), _L(TEXT("No Parameters")), MB_OK | MB_ICONINFORMATION);
                break;
            }
			ShowWindow(hDlg, SW_HIDE);
			WinDisplayApplyChanges();
			WinRefreshDisplay();
			auto shader_parameters = WinGetShaderParameters();
			if (shader_parameters) {
				auto save_function = WinGetShaderSaveFunction();
				CShaderParamDlg dlg(*shader_parameters, save_function);
				if (dlg.show()) {
					SetDlgItemText(hDlg, IDC_SHADER_GLSL_FILE, GUI.OGLshaderFileName);
					WinDisplayApplyChanges();
					WinRefreshDisplay();
				}
			}
			ShowWindow(hDlg, SW_SHOW);
            break;
        }
		case IDC_FILTERBOX:
			if(HIWORD(wParam)==CBN_SELCHANGE) {
				int scale = (int)SendDlgItemMessage(hDlg,IDC_FILTERBOX,CB_GETCURSEL,0,0);
				if(scale == GUI.Scale)
					break;

				const int oldScaleScale = max(GetFilterScale(GUI.Scale), GetFilterScale(GUI.ScaleHiRes));

				GUI.Scale = (RenderFilter)scale;

				const int newScaleScale = max(GetFilterScale(GUI.Scale), GetFilterScale(GUI.ScaleHiRes));

				if(oldScaleScale != newScaleScale)
					RestoreSNESDisplay();

				// refresh screen, so the user can see the new filter
				// (assuming the dialog box isn't completely covering the game window)
				WinRefreshDisplay();
			}
			break;
		case IDC_FILTERBOX2: // hi-res
			{
				char text [256];
				text[0] = '\0';
				SendMessageA(GetDlgItem(hDlg, IDC_FILTERBOX2), WM_GETTEXT, 256,(LPARAM)text);

				int scale = GUI.Scale;
				for(int i=0; i<NUM_FILTERS; i++)
					if(!stricmp(GetFilterName((RenderFilter)i), text))
						scale = i;

				if(scale == GUI.ScaleHiRes)
					break;

				const int oldScaleScale = max(GetFilterScale(GUI.Scale), GetFilterScale(GUI.ScaleHiRes));

				GUI.ScaleHiRes = (RenderFilter)scale;

				const int newScaleScale = max(GetFilterScale(GUI.Scale), GetFilterScale(GUI.ScaleHiRes));

				if(oldScaleScale != newScaleScale)
					RestoreSNESDisplay();

				// refresh screen, so the user can see the new filter
				// (assuming the dialog box isn't completely covering the game window)
				WinRefreshDisplay();
			}
			break;

		case IDOK:
			bool fullscreenWanted;
 			Settings.Transparency = IsDlgButtonChecked(hDlg, IDC_TRANS);
			Settings.BilinearMode7 = IsDlgButtonChecked(hDlg, IDC_BILINEAR_MODE7) == BST_CHECKED;
			Settings.BilinearFilter = (bool)(IsDlgButtonChecked(hDlg,IDC_BILINEAR)==BST_CHECKED);
			Settings.ShowOverscan = IsDlgButtonChecked(hDlg, IDC_HEIGHT_EXTEND)!=0;
			WinTakeWidescreenChoice(hDlg);
			GUI.DoubleBuffered = (bool)(IsDlgButtonChecked(hDlg, IDC_DBLBUFFER)==BST_CHECKED);
			GUI.ReduceInputLag = (bool)(IsDlgButtonChecked(hDlg, IDC_REDUCEINPUTLAG) == BST_CHECKED);
			GUI.Vsync = (bool)(IsDlgButtonChecked(hDlg, IDC_VSYNC

				)==BST_CHECKED);
			{
				int newOSDSize = SendDlgItemMessage(hDlg, IDC_SPIN_OSD_SIZE, UDM_GETPOS, 0, 0);
				bool need_reset = ((bool)Settings.AutoDisplayMessages != prevAutoDisplayMessages || newOSDSize != GUI.OSDSize);
				GUI.OSDSize = newOSDSize;
				if (need_reset)
				{
					WinDisplayReset();
					WinRefreshDisplay();
					UpdateWindow(GUI.hWnd);
				}
			}
			if(IsDlgButtonChecked(hDlg, IDC_AUTOFRAME))
			{
				Settings.SkipFrames=AUTO_FRAMERATE;
				Settings.AutoMaxSkipFrames=SendDlgItemMessage(hDlg, IDC_SPIN_MAX_SKIP_DISP, UDM_GETPOS, 0,0);
			}
			else
			{
				Settings.SkipFrames=SendDlgItemMessage(hDlg, IDC_SPIN_MAX_SKIP_DISP_FIXED, UDM_GETPOS, 0,0);
			}


			GUI.Stretch = (bool)(IsDlgButtonChecked(hDlg, IDC_STRETCH)==BST_CHECKED);
			GUI.AspectRatio = (bool)(IsDlgButtonChecked(hDlg, IDC_ASPECT)==BST_CHECKED);
			GUI.IntegerScaling = (bool)(IsDlgButtonChecked(hDlg, IDC_INTEGERSCALING) == BST_CHECKED);
			fullscreenWanted = (bool)(IsDlgButtonChecked(hDlg, IDC_FULLSCREEN)==BST_CHECKED);
			GUI.EmulateFullscreen = (bool)(IsDlgButtonChecked(hDlg, IDC_EMUFULLSCREEN)==BST_CHECKED);
			GUI.FullscreenOnOpen = (bool)(IsDlgButtonChecked(hDlg, IDC_FULLSCREEN_ON_OPEN) == BST_CHECKED);
			Settings.DisplayFrameRate = IsDlgButtonChecked(hDlg, IDC_SHOWFPS);
			GUI.BlendHiRes = (bool)(IsDlgButtonChecked(hDlg, IDC_HIRESBLEND)==BST_CHECKED);
			{
				int sel = SendDlgItemMessage(hDlg, IDC_BLEND_GB_FRAMES, CB_GETCURSEL, 0, 0);
				Settings.GBFrameBlend = (sel == CB_ERR) ? GB_BLEND_OFF : (uint8)sel;
				int lsel = SendDlgItemMessage(hDlg, IDC_BLEND_GB_LAYER, CB_GETCURSEL, 0, 0);
				Settings.GBFrameBlendLayer = (lsel == CB_ERR) ? GB_BLEND_LAYER_ALL : (uint8)lsel;
				Settings.GBFrameBlendAuto = (IsDlgButtonChecked(hDlg, IDC_GB_BLEND_AUTO) == BST_CHECKED);
			}
			{
				Settings.GBVideoCamera = (IsDlgButtonChecked(hDlg, IDC_GB_ENABLE_CAMERA) == BST_CHECKED);
				int csel = SendDlgItemMessage(hDlg, IDC_GB_CAMERA_LIST, CB_GETCURSEL, 0, 0);
				if (csel != CB_ERR) Settings.GBVideoCameraIndex = (uint8)csel;
				ApplyGBVideoCamera();
			}

			index = ComboBox_GetCurSel(GetDlgItem(hDlg,IDC_RESOLUTION));

			GUI.FullscreenMode = dm[index];

			GetDlgItemText(hDlg,IDC_SHADER_HLSL_FILE,GUI.D3DshaderFileName,MAX_PATH);


			// we might've changed the region that the game draws over
			// (by turning on "maintain aspect ratio", or turning on "extend height" when "maintain aspect ratio" is already on),
			// so we must invalidate the window to redraw black
			// behind the possibly-newly-revealed areas of the window
			RedrawWindow((HWND)GetParent(hDlg),NULL,NULL, RDW_INVALIDATE | RDW_INTERNALPAINT | RDW_ERASENOW);

			WinSaveConfigFile();

			if(GUI.FullScreen && (GUI.FullscreenMode.width < 512 || GUI.FullscreenMode.height < 478))
				GUI.Scale = FILTER_NONE;

			if(GUI.FullScreen && (GUI.FullscreenMode.width < 512 || GUI.FullscreenMode.height < 478))
				GUI.ScaleHiRes = FILTER_SIMPLE1X;

			EndDialog(hDlg,0);
			WinDisplayApplyChanges();

			// if we are emulating fullscreen and now want to change to regular fullscreen
			// we want to switch back to the last window size
			if(fullscreenWanted && GUI.EmulatedFullscreen && !GUI.EmulateFullscreen) {
				GUI.EmulateFullscreen = true;
				ToggleFullScreen();
				GUI.EmulateFullscreen = false;
			}
			if(fullscreenWanted != GUI.EmulatedFullscreen) {
				ToggleFullScreen();
			}

			return false;

		case IDCANCEL:
			SelectOutputMethodInVideoDropdown(hDlg, prevOutputMethod);
			SendMessage(hDlg,WM_COMMAND,MAKEWPARAM(IDC_OUTPUTMETHOD,CBN_SELCHANGE),0);

			{
				//UpdateScale(GUI.Scale, prevScale);
				GUI.Scale = (RenderFilter)prevScale;
				GUI.ScaleHiRes = (RenderFilter)prevScaleHiRes;
				GUI.Stretch = prevStretch;
				Settings.AutoDisplayMessages = prevAutoDisplayMessages;
				Settings.BilinearFilter = prevBilinearFilter;
				GUI.AspectRatio = prevAspectRatio;
				GUI.AspectWidth = prevAspectWidth;
				GUI.IntegerScaling = prevIntegerScaling;
				Settings.ShowOverscan = prevHeightExtend;
				GUI.shaderEnabled = prevShaderEnabled;
				GUI.BlendHiRes = prevBlendHires;
				GUI.NTSCScanlines = prevNTSCScanlines;
				Settings.Widescreen.Mode = prevWidescreen;
				Settings.Widescreen.Aspect = prevWidescreenAspect;
				S9xUpdateWidescreen();
				Settings.GBFrameBlend = prevGBFrameBlend;
				Settings.GBFrameBlendLayer = prevGBFrameBlendLayer;
				Settings.GBFrameBlendAuto = prevGBFrameBlendAuto;
				lstrcpy(GUI.D3DshaderFileName,prevD3DShaderFile);
				lstrcpy(GUI.OGLshaderFileName,prevOGLShaderFile);
			}

			EndDialog(hDlg,0);

			return false;
		}


	}

	return false;
}

// Helper: build a WORD[MAX_BIND_KEYS] array from primary + extra, then send to control
static void SendMultiBindToControl(HWND hDlg, int idc, WORD primary, const WORD* extra)
{
	WORD keys[MAX_BIND_KEYS];
	keys[0] = primary;
	for (int i = 0; i < MAX_EXTRA_BINDS; i++)
		keys[1 + i] = extra[i];
	SendDlgItemMessage(hDlg, idc, WM_USER+44, (WPARAM)keys, MAX_BIND_KEYS);
}

static void set_buttoninfo(int index, HWND hDlg)
{
	SendMultiBindToControl(hDlg, IDC_UP,     Joypad[index].Up,     JoypadExtra[index].Up);
	SendMultiBindToControl(hDlg, IDC_LEFT,   Joypad[index].Left,   JoypadExtra[index].Left);
	SendMultiBindToControl(hDlg, IDC_DOWN,   Joypad[index].Down,   JoypadExtra[index].Down);
	SendMultiBindToControl(hDlg, IDC_RIGHT,  Joypad[index].Right,  JoypadExtra[index].Right);
	SendMultiBindToControl(hDlg, IDC_A,      Joypad[index].A,      JoypadExtra[index].A);
	SendMultiBindToControl(hDlg, IDC_B,      Joypad[index].B,      JoypadExtra[index].B);
	SendMultiBindToControl(hDlg, IDC_X,      Joypad[index].X,      JoypadExtra[index].X);
	SendMultiBindToControl(hDlg, IDC_Y,      Joypad[index].Y,      JoypadExtra[index].Y);
	SendMultiBindToControl(hDlg, IDC_L,      Joypad[index].L,      JoypadExtra[index].L);
	SendMultiBindToControl(hDlg, IDC_R,      Joypad[index].R,      JoypadExtra[index].R);
	SendMultiBindToControl(hDlg, IDC_START,  Joypad[index].Start,  JoypadExtra[index].Start);
	SendMultiBindToControl(hDlg, IDC_SELECT, Joypad[index].Select, JoypadExtra[index].Select);
	if(index < 5)
	{
		SendMultiBindToControl(hDlg, IDC_UPLEFT,   Joypad[index].Left_Up,    JoypadExtra[index].Left_Up);
		SendMultiBindToControl(hDlg, IDC_UPRIGHT,  Joypad[index].Right_Up,   JoypadExtra[index].Right_Up);
		SendMultiBindToControl(hDlg, IDC_DWNLEFT,  Joypad[index].Left_Down,  JoypadExtra[index].Left_Down);
		SendMultiBindToControl(hDlg, IDC_DWNRIGHT, Joypad[index].Right_Down, JoypadExtra[index].Right_Down);
	}
}

void TranslateKey(WORD keyz,char *out);

#ifdef NETPLAY_SUPPORT
INT_PTR CALLBACK DlgNPProgress(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	SendDlgItemMessage(hDlg,IDC_NPPROGRESS,PBM_SETRANGE,0,(LPARAM)MAKELPARAM (0, 100));
	SendDlgItemMessage(hDlg,IDC_NPPROGRESS,PBM_SETPOS,(WPARAM)(int)NetPlay.PercentageComplete,0);

	return false;
}
#endif
// Helper: set maxKeys on all InputCustom controls in the dialog
static void SetInputMaxKeys(HWND hDlg, int maxKeys)
{
	static const int inputControls[] = {
		IDC_UP, IDC_DOWN, IDC_LEFT, IDC_RIGHT,
		IDC_A, IDC_B, IDC_X, IDC_Y,
		IDC_L, IDC_R, IDC_START, IDC_SELECT,
		IDC_UPLEFT, IDC_UPRIGHT, IDC_DWNLEFT, IDC_DWNRIGHT
	};
	for (int i = 0; i < sizeof(inputControls)/sizeof(inputControls[0]); i++)
		SendDlgItemMessage(hDlg, inputControls[i], WM_USER+47, maxKeys, 0);
}

// Helper: update binding mode UI (show/hide Enabled checkbox, set input maxKeys)
static void UpdateBindingMode(HWND hDlg, int index)
{
	int bindMode = SendDlgItemMessage(hDlg, IDC_BINDINGCOMBO, CB_GETCURSEL, 0, 0);
	bool isMulti = (bindMode == 1);
	ShowWindow(GetDlgItem(hDlg, IDC_ALLOWMULTIBIND), isMulti ? SW_SHOW : SW_HIDE);
	int maxKeys = isMulti ? MAX_BIND_KEYS : 1;
	SetInputMaxKeys(hDlg, maxKeys);
	set_buttoninfo(index, hDlg);
}

// Per-controller device pick from the device combo; -1 = derive from bindings
static int s_deviceChoice[NUM_JOYPAD_BINDS];

// Test Rumble shows for any device that reports rumble support (Enable Rumble not needed).
// The status line is rewritten only when the device changes, so a test result stays up.
static int s_rumbleUiSlot = -2;
static bool s_rumbleUiHas = false;

static void UpdateRumbleTestButton(HWND hDlg, int slot)
{
	const bool has = slot >= 0 && SDLInput_HasRumble(slot);
	for (int id : {IDC_TESTRUMBLE, IDC_TESTRUMBLE_L, IDC_TESTRUMBLE_R})
		ShowWindow(GetDlgItem(hDlg, id), has ? SW_SHOW : SW_HIDE);
	if (slot == s_rumbleUiSlot && has == s_rumbleUiHas)
		return;
	s_rumbleUiSlot = slot;
	s_rumbleUiHas = has;
	SetDlgItemText(hDlg, IDC_TESTRUMBLE_STATUS,
		(slot >= 0 && !has) ? _L(TEXT("This device reports no rumble support.")) : TEXT(""));
}

// Helper: update device combo contents/selection and auto-assign button state
static void UpdateDeviceInfo(HWND hDlg, int index)
{
	HWND combo = GetDlgItem(hDlg, IDC_DEVICECOMBO);
	if (SendMessage(combo, CB_GETDROPPEDSTATE, 0, 0))
		return; // don't repopulate under an open dropdown

	std::vector<SDLDeviceListEntry> devices = SDLInput_GetDeviceList();

	if (devices.empty())
	{
		if (SendMessage(combo, CB_GETCOUNT, 0, 0) != 1 ||
		    (int)SendMessage(combo, CB_GETITEMDATA, 0, 0) != -1)
		{
			SendMessage(combo, CB_RESETCONTENT, 0, 0);
			int item = (int)SendMessage(combo, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("No device detected")));
			SendMessage(combo, CB_SETITEMDATA, item, (LPARAM)-1);
		}
		SendMessage(combo, CB_SETCURSEL, 0, 0);
		EnableWindow(combo, FALSE);
		EnableWindow(GetDlgItem(hDlg, IDC_AUTOASSIGN), FALSE);
		UpdateRumbleTestButton(hDlg, -1);
		return;
	}
	EnableWindow(combo, TRUE);

	// Preferred slot: user's pick for this controller, else the slot current bindings
	// reference, else the controller index itself (turbo panels map to controller 0-4)
	int prefer = (index >= 0 && index < NUM_JOYPAD_BINDS) ? s_deviceChoice[index] : -1;
	if (prefer < 0)
	{
		WORD testKey = Joypad[index].A ? Joypad[index].A :
		               Joypad[index].B ? Joypad[index].B :
		               Joypad[index].Up ? Joypad[index].Up : 0;
		if (testKey & 0x8000)
			prefer = (testKey >> 8) & 0xF;
	}
	if (prefer < 0)
	{
		prefer = (index == PACHINKO_PAD) ? 0 : (index < 5) ? index : (index - 8);
		if (prefer < 0) prefer = 0;
	}

	// Rebuild the list only when the device set changed
	bool rebuild = (SendMessage(combo, CB_GETCOUNT, 0, 0) != (LRESULT)devices.size());
	for (size_t i = 0; !rebuild && i < devices.size(); i++)
		if ((int)SendMessage(combo, CB_GETITEMDATA, (WPARAM)i, 0) != devices[i].slot)
			rebuild = true;
	if (rebuild)
	{
		SendMessage(combo, CB_RESETCONTENT, 0, 0);
		for (size_t i = 0; i < devices.size(); i++)
		{
			int item = (int)SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)(wchar_t *)Utf8ToWide(devices[i].name.c_str()));
			SendMessage(combo, CB_SETITEMDATA, item, (LPARAM)devices[i].slot);
		}
	}

	int sel = 0;
	for (size_t i = 0; i < devices.size(); i++)
		if (devices[i].slot == prefer) { sel = (int)i; break; }
	SendMessage(combo, CB_SETCURSEL, sel, 0);
	EnableWindow(GetDlgItem(hDlg, IDC_AUTOASSIGN), devices[sel].is_gamepad ? TRUE : FALSE);
	UpdateRumbleTestButton(hDlg, devices[sel].slot);
}

// Set by DlgInputConfig while the Input Config dialog is open. Read from
// WinProc's WM_DEVICECHANGE handler to kick an immediate UI refresh instead
// of waiting up to 500 ms for the dialog's own poll timer.
static HWND s_inputConfigHwnd = NULL;
HWND InputConfig_GetOpenHwnd() { return s_inputConfigHwnd; }

// The picture under the Buttons box: the pad in the chosen controller style, with
// the held buttons lit on it.
static HBITMAP s_panelBitmap = NULL;	// shown, with the held buttons lit
static HBITMAP s_panelBase = NULL;	// the scaled picture, unlit
static double s_panelScale = 1.0;
static int s_panelSource = 0;	// the bitmap resource now in s_panelBase
static int s_padPanelIndex = 0;	// the dialog row whose bindings light the pad
static int s_padLit = -1;
static int s_hoverField = 0, s_markedField = 0;	// outlined: the field under the mouse, the one being edited

#define INPUT_PICTURE_TIMER 98

// Test Rumble: the slot now shaking (-1 = none) and the timer that stops it.
#define RUMBLE_TEST_TIMER 97
static int s_rumbleTestSlot = -1;

static void StopRumbleTest(HWND hDlg)
{
	KillTimer(hDlg, RUMBLE_TEST_TIMER);
	if (s_rumbleTestSlot >= 0)
		SDLInput_Rumble(s_rumbleTestSlot, 0, 0);
	s_rumbleTestSlot = -1;
}

// The Sunsoft Pachinko row's power gauge: a preview dial, 0 each time the dialog opens.
static S9xPachinkoPreview s_pachinkoPreview;

// The power as a percentage in the picture's top-left corner, coloured as the gauge.
static void DrawPachinkoPowerText(HDC screen)
{
	HDC dc = CreateCompatibleDC(screen);
	HGDIOBJ oldBitmap = SelectObject(dc, s_panelBitmap);
	SetBkMode(dc, TRANSPARENT);
	const int x = (int) (S9X_PACHINKOPIC_POWER_X * s_panelScale), y = (int) (S9X_PACHINKOPIC_POWER_Y * s_panelScale);

	HFONT label = CreateFont(-(int) (S9X_PACHINKOPIC_LABEL_SIZE * s_panelScale), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
	                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, TEXT("Segoe UI"));
	HGDIOBJ oldFont = SelectObject(dc, label);
	SetTextColor(dc, RGB(90, 90, 90));
	TextOut(dc, x, y, TEXT("POWER"), 5);
	TEXTMETRIC tm;
	GetTextMetrics(dc, &tm);

	HFONT value = CreateFont(-(int) (S9X_PACHINKOPIC_VALUE_SIZE * s_panelScale), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
	                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, TEXT("Segoe UI"));
	SelectObject(dc, value);
	const uint32 colour = S9xPachinkoPowerColour(s_pachinkoPreview.power());
	SetTextColor(dc, RGB(colour >> 16, (colour >> 8) & 0xff, colour & 0xff));
	TCHAR text[8];
	const int length = _stprintf(text, TEXT("%d%%"), s_pachinkoPreview.percent());
	TextOut(dc, x, y + tm.tmHeight, text, length);

	SelectObject(dc, oldFont);
	SelectObject(dc, oldBitmap);
	DeleteObject(label);
	DeleteObject(value);
	DeleteDC(dc);
}

// The binding field a pad picture shape stands for; turbo rows bind turbo modes in the d-pad slots.
// The Pachinko row's shapes are PACHPIC_* instead.
static int PadPicField(int mask)
{
	if (s_padPanelIndex == PACHINKO_PAD)
		return mask == PACHPIC_STRONGER ? IDC_UP : mask == PACHPIC_WEAKER ? IDC_LEFT : mask == PACHPIC_STOP ? IDC_DOWN : 0;
	if (s_padPanelIndex >= 8 && mask <= PADPIC_RIGHT)
		return 0;
	switch (mask)
	{
		case PADPIC_UP:     return IDC_UP;
		case PADPIC_DOWN:   return IDC_DOWN;
		case PADPIC_LEFT:   return IDC_LEFT;
		case PADPIC_RIGHT:  return IDC_RIGHT;
		case PADPIC_A:      return IDC_A;
		case PADPIC_B:      return IDC_B;
		case PADPIC_X:      return IDC_X;
		case PADPIC_Y:      return IDC_Y;
		case PADPIC_L:      return IDC_L;
		case PADPIC_R:      return IDC_R;
		case PADPIC_START:  return IDC_START;
		case PADPIC_SELECT: return IDC_SELECT;
	}
	return 0;
}

static bool InputPictureOutlined(int field)
{
	return field && (field == s_hoverField || field == s_markedField);
}

static void ShowInputPictureBitmap(HWND hDlg)
{
	InvalidateRect(GetDlgItem(hDlg, IDC_INPUT_PICTURE), NULL, FALSE);
}

// Paints the picture from s_panelBitmap without erasing first, so frequent redraws don't flicker.
static LRESULT CALLBACK InputPictureSubclassProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR)
{
	switch (msg)
	{
	case WM_ERASEBKGND:
		return 1;
	case WM_PAINT:
	{
		PAINTSTRUCT ps;
		HDC dc = BeginPaint(hWnd, &ps);
		if (s_panelBitmap)
		{
			BITMAP bm;
			GetObject(s_panelBitmap, sizeof(bm), &bm);
			HDC mem = CreateCompatibleDC(dc);
			HGDIOBJ old = SelectObject(mem, s_panelBitmap);
			BitBlt(dc, 0, 0, bm.bmWidth, bm.bmHeight, mem, 0, 0, SRCCOPY);
			SelectObject(mem, old);
			DeleteDC(mem);
		}
		EndPaint(hWnd, &ps);
		return 0;
	}
	case WM_NCDESTROY:
		RemoveWindowSubclass(hWnd, InputPictureSubclassProc, 0);
		break;
	}
	return DefSubclassProc(hWnd, msg, wParam, lParam);
}

// The held buttons lit, the hovered and edited ones ringed (padpicture.cpp draws both).
static void DrawPadPictureLit(HWND hDlg)
{
	if (!s_panelBase || !s_panelBitmap)
		return;
	BITMAP bm;
	GetObject(s_panelBase, sizeof(bm), &bm);
	const int w = bm.bmWidth, h = bm.bmHeight;
	BITMAPINFO bi = {};
	bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
	bi.bmiHeader.biWidth = w;
	bi.bmiHeader.biHeight = -h;
	bi.bmiHeader.biPlanes = 1;
	bi.bmiHeader.biBitCount = 32;
	bi.bmiHeader.biCompression = BI_RGB;
	std::vector<uint32> px(w * h);
	HDC screen = GetDC(hDlg);
	GetDIBits(screen, s_panelBase, 0, h, px.data(), &bi, DIB_RGB_COLORS);

	int outlined = 0;
	for (int button = PADPIC_UP; button <= PADPIC_SELECT; button <<= 1)
		if (InputPictureOutlined(PadPicField(button)))
			outlined |= button;
	const bool pachinko = s_panelSource == IDB_PACHINKO;
	if (pachinko)
	{
		S9xPachinkoPictureDraw(px.data(), w, h, w, (float) s_panelScale, s_padLit < 0 ? 0 : s_padLit, outlined);
		S9xPachinkoPictureDrawPower(px.data(), w, h, w, (float) s_panelScale, s_pachinkoPreview.power());
	}
	else
	{
		const int style = s_panelSource == IDB_PAD_USA ? S9X_PADPIC_USA : s_panelSource == IDB_PAD_EUR ? S9X_PADPIC_EUROPE : S9X_PADPIC_JAPAN;
		S9xPadPictureDraw(px.data(), w, h, w, (float) s_panelScale, style, s_padLit < 0 ? 0 : s_padLit, outlined);
	}

	SetDIBits(screen, s_panelBitmap, 0, h, px.data(), &bi, DIB_RGB_COLORS);
	if (pachinko)
		DrawPachinkoPowerText(screen);
	ReleaseDC(hDlg, screen);
	ShowInputPictureBitmap(hDlg);
}

bool S9xKeyHeld (WORD KeyIdent);

// The buttons the row's bindings hold now (extras included). Turbo rows bind the
// d-pad slots to turbo modes, so only their buttons light.
static int PadHeldButtons(int index)
{
	const SJoypad &pad = Joypad[index];
	const SJoypadExtraBinds &extra = JoypadExtra[index];
	auto held = [&](WORD key, const WORD *extras)
	{
		if (S9xKeyHeld(key))
			return true;
		for (int e = 0; GUI.AllowMultipleBindings && e < MAX_EXTRA_BINDS; e++)
			if (S9xKeyHeld(extras[e]))
				return true;
		return false;
	};

	int lit = 0;
	#define PAD_HELD(field, bits) if (held(pad.field, extra.field)) lit |= (bits)
	if (index == PACHINKO_PAD)
	{
		PAD_HELD(Up, PACHPIC_STRONGER); PAD_HELD(Left, PACHPIC_WEAKER); PAD_HELD(Down, PACHPIC_STOP);
		return lit;
	}
	PAD_HELD(A, PADPIC_A); PAD_HELD(B, PADPIC_B); PAD_HELD(X, PADPIC_X); PAD_HELD(Y, PADPIC_Y);
	PAD_HELD(L, PADPIC_L); PAD_HELD(R, PADPIC_R); PAD_HELD(Start, PADPIC_START); PAD_HELD(Select, PADPIC_SELECT);
	if (index < 8)
	{
		PAD_HELD(Up, PADPIC_UP); PAD_HELD(Down, PADPIC_DOWN); PAD_HELD(Left, PADPIC_LEFT); PAD_HELD(Right, PADPIC_RIGHT);
		PAD_HELD(Left_Up, PADPIC_LEFT | PADPIC_UP); PAD_HELD(Right_Up, PADPIC_RIGHT | PADPIC_UP);
		PAD_HELD(Left_Down, PADPIC_LEFT | PADPIC_DOWN); PAD_HELD(Right_Down, PADPIC_RIGHT | PADPIC_DOWN);
	}
	#undef PAD_HELD
	return lit;
}

// The binding field for the pad picture's button under a dialog-client point; 0 if none.
static int InputPictureFieldAt(HWND hDlg, POINT pt)
{
	if (!s_panelBase)
		return 0;
	RECT r;
	GetWindowRect(GetDlgItem(hDlg, IDC_INPUT_PICTURE), &r);
	MapWindowPoints(NULL, hDlg, (POINT *) &r, 2);
	if (!PtInRect(&r, pt))
		return 0;
	const float x = (pt.x - r.left + 0.5f) / (float) s_panelScale, y = (pt.y - r.top + 0.5f) / (float) s_panelScale;

	int clickable = 0;
	for (int button = PADPIC_UP; button <= PADPIC_SELECT; button <<= 1)
		if (PadPicField(button))
			clickable |= button;
	const int button = s_panelSource == IDB_PACHINKO ? S9xPachinkoPictureButtonAt(x, y, clickable) : S9xPadPictureButtonAt(x, y, clickable);
	const int field = PadPicField(button);
	return field && IsWindowEnabled(GetDlgItem(hDlg, field)) ? field : 0;
}

// Notes the field under the mouse and the one being edited; true when either changed.
static bool UpdateInputPictureOutlines(HWND hDlg)
{
	POINT pt;
	GetCursorPos(&pt);
	const HWND under = WindowFromPoint(pt);
	int hover = 0;
	if (under == hDlg || under == GetDlgItem(hDlg, IDC_INPUT_PICTURE))
	{
		ScreenToClient(hDlg, &pt);
		hover = InputPictureFieldAt(hDlg, pt);
	}
	const HWND focus = GetFocus();
	const int marked = focus && GetParent(focus) == hDlg ? GetDlgCtrlID(focus) : 0;
	if (hover == s_hoverField && marked == s_markedField)
		return false;
	s_hoverField = hover;
	s_markedField = marked;
	return true;
}

// INPUT_PICTURE_TIMER: redraw when the held set or the outlined fields change.
static void UpdateInputPictureLit(HWND hDlg)
{
	SDLInput_Poll();
	const bool outlines = UpdateInputPictureOutlines(hDlg);
	const int lit = PadHeldButtons(s_padPanelIndex);
	const bool turned = s_padPanelIndex == PACHINKO_PAD && s_pachinkoPreview.turn(lit);
	if (lit == s_padLit && !outlines && !turned)
		return;
	s_padLit = lit;
	DrawPadPictureLit(hDlg);
}

static void FreeInputPicture(void)
{
	if (s_panelBitmap)
	{
		DeleteObject(s_panelBitmap);
		s_panelBitmap = NULL;
	}
	if (s_panelBase)
	{
		DeleteObject(s_panelBase);
		s_panelBase = NULL;
	}
	s_panelSource = 0;
}

// The picture scaled into its box (never past 1:1) and centred.
static void SetInputPicture(HWND hDlg, int bitmap)
{
	if (bitmap == s_panelSource)
		return;
	HBITMAP src = (HBITMAP) LoadImage(g_hInst, MAKEINTRESOURCE(bitmap), IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION);
	if (!src)
		return;
	BITMAP bm;
	GetObject(src, sizeof(bm), &bm);

	RECT box = { 5, 158, 375, 318 };
	MapDialogRect(hDlg, &box);
	const int boxW = box.right - box.left, boxH = box.bottom - box.top;
	double scale = (double) boxW / bm.bmWidth;
	if ((double) boxH / bm.bmHeight < scale)
		scale = (double) boxH / bm.bmHeight;
	if (scale > 1.0)
		scale = 1.0;
	const int w = (int) (bm.bmWidth * scale), h = (int) (bm.bmHeight * scale);

	HDC screen = GetDC(hDlg);
	HDC from = CreateCompatibleDC(screen), to = CreateCompatibleDC(screen);
	HBITMAP dst = CreateCompatibleBitmap(screen, w, h);
	HGDIOBJ oldFrom = SelectObject(from, src), oldTo = SelectObject(to, dst);
	SetStretchBltMode(to, HALFTONE);
	SetBrushOrgEx(to, 0, 0, NULL);
	StretchBlt(to, 0, 0, w, h, from, 0, 0, bm.bmWidth, bm.bmHeight, SRCCOPY);
	SelectObject(from, oldFrom);
	SelectObject(to, oldTo);
	DeleteDC(from);
	DeleteDC(to);
	DeleteObject(src);

	HWND pic = GetDlgItem(hDlg, IDC_INPUT_PICTURE);
	FreeInputPicture();

	SetWindowPos(pic, NULL, box.left + (boxW - w) / 2, box.top, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
	s_panelBase = dst;
	s_panelScale = scale;
	s_panelSource = bitmap;
	s_panelBitmap = CreateCompatibleBitmap(screen, w, h);
	ReleaseDC(hDlg, screen);
	s_padLit = 0;
	DrawPadPictureLit(hDlg);
}

// The row's pad picture in the chosen controller style, or the Sunsoft Pachinko.
static void ShowInputPicture(HWND hDlg, int index)
{
	s_padPanelIndex = index;
	s_padLit = -1;
	const int source = index == PACHINKO_PAD ? IDB_PACHINKO :
	                   !GUI.JapaneseController ? IDB_PAD_USA : GUI.EuropeanController ? IDB_PAD_EUR : IDB_PAD_SFC;
	if (source != s_panelSource)
		SetInputPicture(hDlg, source);
	else
		UpdateInputPictureLit(hDlg);
}

// The controller list keeps focus, so keys pressed to try bindings must not switch
// rows through its closed-list navigation. F4 and Alt+Down still open it.
static LRESULT CALLBACK ControllerComboSubclassProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR)
{
	// The closed list scrolls on the wheel by sending itself VK_UP/VK_DOWN; let those through.
	static bool inWheel = false;
	if (msg == WM_MOUSEWHEEL)
	{
		inWheel = true;
		LRESULT r = DefSubclassProc(hWnd, msg, wParam, lParam);
		inWheel = false;
		return r;
	}
	// Only key messages query the list: CB_GETDROPPEDSTATE comes back through here.
	const bool navKey = msg == WM_CHAR || (msg == WM_KEYDOWN && wParam >= VK_PRIOR && wParam <= VK_DOWN);	// PgUp PgDn End Home arrows
	if (navKey && !inWheel && !SendMessage(hWnd, CB_GETDROPPEDSTATE, 0, 0))
		return 0;
	return DefSubclassProc(hWnd, msg, wParam, lParam);
}

// Controller list row -> Joypad[] index: pads 1-5, their turbo rows (8-12), then the Sunsoft Pachinko.
static int InputConfigPadIndex(int row)
{
	return row == 10 ? PACHINKO_PAD : row > 4 ? row + 3 : row;
}

INT_PTR CALLBACK DlgInputConfig(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	TCHAR temp[256];
	short C;
	int i, which;
	static int index=0;


	static SJoypad pads[NUM_JOYPAD_BINDS];
	static SJoypadExtraBinds padsExtra[NUM_JOYPAD_BINDS];


	//HBRUSH g_hbrBackground;

    switch(msg)
	{
	case WM_INITDIALOG:
		LocalizeDialog(hDlg);
		s_inputConfigHwnd = hDlg;
		WinRefreshDisplay();
		SetWindowText(hDlg,INPUTCONFIG_TITLE);
		SetDlgItemText(hDlg,IDC_JPTOGGLE,INPUTCONFIG_JPTOGGLE);
		SetDlgItemText(hDlg,IDC_OK,BUTTON_OK);
		SetDlgItemText(hDlg,IDC_CANCEL,BUTTON_CANCEL);
		SetDlgItemText(hDlg,IDC_LABEL_UP,INPUTCONFIG_LABEL_UP);
		SetDlgItemText(hDlg,IDC_LABEL_DOWN,INPUTCONFIG_LABEL_DOWN);
		SetDlgItemText(hDlg,IDC_LABEL_LEFT,INPUTCONFIG_LABEL_LEFT);
		SetDlgItemText(hDlg,IDC_LABEL_A,INPUTCONFIG_LABEL_A);
		SetDlgItemText(hDlg,IDC_LABEL_B,INPUTCONFIG_LABEL_B);
		SetDlgItemText(hDlg,IDC_LABEL_X,INPUTCONFIG_LABEL_X);
		SetDlgItemText(hDlg,IDC_LABEL_Y,INPUTCONFIG_LABEL_Y);
		SetDlgItemText(hDlg,IDC_LABEL_L,INPUTCONFIG_LABEL_L);
		SetDlgItemText(hDlg,IDC_LABEL_R,INPUTCONFIG_LABEL_R);
		SetDlgItemText(hDlg,IDC_LABEL_START,INPUTCONFIG_LABEL_START);
		SetDlgItemText(hDlg,IDC_LABEL_SELECT,INPUTCONFIG_LABEL_SELECT);
		SetDlgItemText(hDlg,IDC_LABEL_UPRIGHT,INPUTCONFIG_LABEL_UPRIGHT);
		SetDlgItemText(hDlg,IDC_LABEL_UPLEFT,INPUTCONFIG_LABEL_UPLEFT);
		SetDlgItemText(hDlg,IDC_LABEL_DOWNRIGHT,INPUTCONFIG_LABEL_DOWNRIGHT);
		SetDlgItemText(hDlg,IDC_LABEL_DOWNLEFT,INPUTCONFIG_LABEL_DOWNLEFT);
		SetDlgItemText(hDlg,IDC_LABEL_BLUE,INPUTCONFIG_LABEL_BLUE);
		SetDlgItemText(hDlg,IDC_PACHINKO_NOTE,INPUTCONFIG_PACHINKO_NOTE);

		for(i=5;i<10;i++)
			Joypad[i].Left_Up = Joypad[i].Right_Up = Joypad[i].Left_Down = Joypad[i].Right_Down = 0;

		memcpy(pads, Joypad, sizeof(pads));
		memcpy(padsExtra, JoypadExtra, sizeof(padsExtra));

		for(i=0;i<NUM_JOYPAD_BINDS;i++)
			s_deviceChoice[i] = -1;

		s_pachinkoPreview.reset();	// the power gauge starts at 0% each time

		for( i=0;i<256;i++)
			GetAsyncKeyState(i);

		for(i=1;i<6;i++)
		{
			_sntprintf(temp,256,_L(INPUTCONFIG_JPCOMBO),i);
			SendDlgItemMessage(hDlg,IDC_JPCOMBO,CB_ADDSTRING,0,(LPARAM)(LPCTSTR)temp);
		}

		for(i=6;i<11;i++)
		{
			{
				TCHAR pad[128];
				_sntprintf(pad,128,_L(INPUTCONFIG_JPCOMBO),i-5);
				pad[127]=0;
				_sntprintf(temp,256,TEXT("%s %s"),pad,_L(INPUTCONFIG_LABEL_CONTROLLER_TURBO_PANEL_MOD));
			}
			SendDlgItemMessage(hDlg,IDC_JPCOMBO,CB_ADDSTRING,0,(LPARAM)(LPCTSTR)temp);
		}

		SendDlgItemMessage(hDlg,IDC_JPCOMBO,CB_ADDSTRING,0,(LPARAM)_L(INPUTCONFIG_PACHINKO));

		// A linked player-N instance plays on Joypad #N, so open on it.
		index = (Settings.GBLinkPlayerIndex >= 2 && Settings.GBLinkPlayerIndex <= 4 &&
		         S9xSGBLinkIsEnabled ()) ? Settings.GBLinkPlayerIndex - 1 : 0;
		SendDlgItemMessage(hDlg,IDC_JPCOMBO,CB_SETCURSEL,(WPARAM)index,0);

		SendDlgItemMessage(hDlg,IDC_JPTOGGLE,BM_SETCHECK, Joypad[index].Enabled ? (WPARAM)BST_CHECKED : (WPARAM)BST_UNCHECKED, 0);
		SendDlgItemMessage(hDlg,IDC_ALLOWLEFTRIGHT,BM_SETCHECK, Settings.UpAndDown ? (WPARAM)BST_CHECKED : (WPARAM)BST_UNCHECKED, 0);
		SendDlgItemMessage(hDlg,IDC_USEDIRECTINPUT,BM_SETCHECK, GUI.UseDirectInput ? (WPARAM)BST_CHECKED : (WPARAM)BST_UNCHECKED, 0);

		// Initialize binding mode combobox
		SendDlgItemMessage(hDlg,IDC_BINDINGCOMBO,CB_ADDSTRING,0,(LPARAM)_L(TEXT("Single")));
		SendDlgItemMessage(hDlg,IDC_BINDINGCOMBO,CB_ADDSTRING,0,(LPARAM)_L(TEXT("Multi")));
		SendDlgItemMessage(hDlg,IDC_BINDINGCOMBO,CB_SETCURSEL, GUI.MultiBindingMode ? 1 : 0, 0);
		SendDlgItemMessage(hDlg,IDC_ALLOWMULTIBIND,BM_SETCHECK, GUI.AllowMultipleBindings ? (WPARAM)BST_CHECKED : (WPARAM)BST_UNCHECKED, 0);
		ShowWindow(GetDlgItem(hDlg, IDC_ALLOWMULTIBIND), GUI.MultiBindingMode ? SW_SHOW : SW_HIDE);
		SetInputMaxKeys(hDlg, GUI.MultiBindingMode ? MAX_BIND_KEYS : 1);

		set_buttoninfo(index,hDlg);

		EnableDisableKeyFields(index,hDlg);

		s_rumbleUiSlot = -2;	// make the first update write the status line
		UpdateDeviceInfo(hDlg, index);

		PostMessage(hDlg,WM_COMMAND, MAKEWPARAM(IDC_JPCOMBO, CBN_SELCHANGE), 0);

		SetWindowSubclass(GetDlgItem(hDlg,IDC_JPCOMBO), ControllerComboSubclassProc, 0, 0);
		SetWindowSubclass(GetDlgItem(hDlg,IDC_INPUT_PICTURE), InputPictureSubclassProc, 0, 0);
		SetFocus(GetDlgItem(hDlg,IDC_JPCOMBO));

		// Start timer to poll for controller hot-plug events
		SetTimer(hDlg, 99, 500, NULL);
		SetTimer(hDlg, INPUT_PICTURE_TIMER, 30, NULL);

		return true;
		break;
	case WM_CLOSE:
		KillTimer(hDlg, 99);
		s_inputConfigHwnd = NULL;
		EndDialog(hDlg, 0);
		return TRUE;
	case WM_DESTROY:
		KillTimer(hDlg, INPUT_PICTURE_TIMER);
		StopRumbleTest(hDlg);
		FreeInputPicture();
		break;
	case WM_CONTEXTMENU:
	{
		// The style menu is on the pad picture (a plain static the click falls through)
		POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
		RECT big;
		GetWindowRect(GetDlgItem(hDlg, IDC_INPUT_PICTURE), &big);
		if ((HWND)wParam == hDlg && PtInRect(&big, pt) && s_padPanelIndex != PACHINKO_PAD)
		{
			// 1 USA, 2 Europe, 3 Japan; Europe and Japan share the coloured buttons
			const int style = !GUI.JapaneseController ? 1 : GUI.EuropeanController ? 2 : 3;
			HMENU menu = CreatePopupMenu();
			AppendMenu(menu, MF_STRING | (style == 1 ? MF_CHECKED : MF_UNCHECKED), 1, _L(TEXT("USA Controller")));
			AppendMenu(menu, MF_STRING | (style == 2 ? MF_CHECKED : MF_UNCHECKED), 2, _L(TEXT("European Controller")));
			AppendMenu(menu, MF_STRING | (style == 3 ? MF_CHECKED : MF_UNCHECKED), 3, _L(TEXT("Japanese Controller")));
			int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hDlg, NULL);
			DestroyMenu(menu);
			if (cmd >= 1 && cmd <= 3)
			{
				if (cmd != style)
				{
					GUI.JapaneseController = (cmd != 1);
					GUI.EuropeanController = (cmd == 2);
					ShowInputPicture(hDlg, s_padPanelIndex);
					WinSaveConfigFile();
				}
			}
			return TRUE;
		}
		break;
	}
	case WM_TIMER:
		if(wParam == INPUT_PICTURE_TIMER)
			UpdateInputPictureLit(hDlg);
		if(wParam == RUMBLE_TEST_TIMER)
			StopRumbleTest(hDlg);
		if(wParam == 99)
		{
			// Poll SDL for device add/remove events
			SDLInput_Poll();
			// Refresh device name and button bindings display
			index = SendDlgItemMessage(hDlg,IDC_JPCOMBO,CB_GETCURSEL,0,0);
			index = InputConfigPadIndex(index);
			UpdateDeviceInfo(hDlg, index);
			set_buttoninfo(index, hDlg);
		}
		return TRUE;
	case WM_USER+46:
		// refresh command, for clicking away from a selected field
		index = SendDlgItemMessage(hDlg,IDC_JPCOMBO,CB_GETCURSEL,0,0);
		index = InputConfigPadIndex(index);
		set_buttoninfo(index,hDlg);
		return TRUE;
	case WM_USER+43:
		{
		//MessageBox(hDlg,"USER+43 CAUGHT","moo",MB_OK);
		which = GetDlgCtrlID((HWND)lParam);
		InputCust *icp = GetInputCustom((HWND)lParam);

		// Helper macro: store multi-bind keys from control into primary + extra
		#define STORE_MULTIBIND(idc, field) \
			case idc: { \
				Joypad[index].field = icp->numKeys > 0 ? icp->keys[0] : 0; \
				for(int _i = 0; _i < MAX_EXTRA_BINDS; _i++) \
					JoypadExtra[index].field[_i] = (_i+1) < icp->numKeys ? icp->keys[_i+1] : 0; \
				break; \
			}

		switch(which)
		{
			STORE_MULTIBIND(IDC_UP, Up)
			STORE_MULTIBIND(IDC_DOWN, Down)
			STORE_MULTIBIND(IDC_LEFT, Left)
			STORE_MULTIBIND(IDC_RIGHT, Right)
			STORE_MULTIBIND(IDC_A, A)
			STORE_MULTIBIND(IDC_B, B)
			STORE_MULTIBIND(IDC_X, X)
			STORE_MULTIBIND(IDC_Y, Y)
			STORE_MULTIBIND(IDC_L, L)
			STORE_MULTIBIND(IDC_R, R)
			STORE_MULTIBIND(IDC_SELECT, Select)
			STORE_MULTIBIND(IDC_START, Start)
			STORE_MULTIBIND(IDC_UPLEFT, Left_Up)
			STORE_MULTIBIND(IDC_UPRIGHT, Right_Up)
			STORE_MULTIBIND(IDC_DWNLEFT, Left_Down)
			STORE_MULTIBIND(IDC_DWNRIGHT, Right_Down)
		}
		#undef STORE_MULTIBIND

		set_buttoninfo(index,hDlg);

		// In single mode, auto-advance to the next button field
		if(icp->maxKeys == 1)
			PostMessage(hDlg,WM_NEXTDLGCTL,0,0);
		return true;
		}
	case WM_LBUTTONDOWN:
	{
		// A click on the picture's button edits its binding; elsewhere off the fields it ends editing
		POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		const int field = InputPictureFieldAt(hDlg, pt);
		SetFocus(GetDlgItem(hDlg, field ? field : IDC_JPCOMBO));
		return TRUE;
	}
	case WM_SETCURSOR:
		if ((HWND)wParam == hDlg && LOWORD(lParam) == HTCLIENT)
		{
			POINT pt;
			GetCursorPos(&pt);
			ScreenToClient(hDlg, &pt);
			if (InputPictureFieldAt(hDlg, pt))
			{
				SetCursor(LoadCursor(NULL, IDC_HAND));
				SetWindowLongPtr(hDlg, DWLP_MSGRESULT, TRUE);
				return TRUE;
			}
		}
		break;
	case WM_COMMAND:
		switch(LOWORD(wParam))
		{
		case IDCANCEL:
			KillTimer(hDlg, 99);
			s_inputConfigHwnd = NULL;
			memcpy(Joypad, pads, sizeof(pads));
			memcpy(JoypadExtra, padsExtra, sizeof(padsExtra));
			EndDialog(hDlg,0);
			break;

		case IDOK:
			// Enter is a bindable key to try out, not a shortcut for OK
			if (GetKeyState(VK_RETURN) & 0x8000)
				break;
			KillTimer(hDlg, 99);
			s_inputConfigHwnd = NULL;
			Settings.UpAndDown = IsDlgButtonChecked(hDlg, IDC_ALLOWLEFTRIGHT);
			GUI.MultiBindingMode = (SendDlgItemMessage(hDlg, IDC_BINDINGCOMBO, CB_GETCURSEL, 0, 0) == 1);
			GUI.AllowMultipleBindings = GUI.MultiBindingMode && (IsDlgButtonChecked(hDlg, IDC_ALLOWMULTIBIND) != 0);
			GUI.UseDirectInput = (IsDlgButtonChecked(hDlg, IDC_USEDIRECTINPUT) != 0);
			WinSaveConfigFile();
			EndDialog(hDlg,0);
			break;

		case IDC_JPTOGGLE: // joypad Enable toggle
			index = SendDlgItemMessage(hDlg,IDC_JPCOMBO,CB_GETCURSEL,0,0);
			index = InputConfigPadIndex(index);
			Joypad[index].Enabled=IsDlgButtonChecked(hDlg,IDC_JPTOGGLE);
			set_buttoninfo(index, hDlg); // update display of conflicts
			break;

		case IDC_ALLOWMULTIBIND: // binding Enabled toggle
			index = SendDlgItemMessage(hDlg,IDC_JPCOMBO,CB_GETCURSEL,0,0);
			index = InputConfigPadIndex(index);
			UpdateBindingMode(hDlg, index);
			break;

		case IDC_BINDINGCOMBO: // binding mode changed (Single/Multi)
			if(HIWORD(wParam) == CBN_SELCHANGE)
			{
				index = SendDlgItemMessage(hDlg,IDC_JPCOMBO,CB_GETCURSEL,0,0);
				index = InputConfigPadIndex(index);
				UpdateBindingMode(hDlg, index);
			}
			break;

		case IDC_DEVICECOMBO: // device picked for this controller's auto-assign
			if(HIWORD(wParam) == CBN_SELCHANGE)
			{
				index = SendDlgItemMessage(hDlg,IDC_JPCOMBO,CB_GETCURSEL,0,0);
				index = InputConfigPadIndex(index);
				int sel = SendDlgItemMessage(hDlg,IDC_DEVICECOMBO,CB_GETCURSEL,0,0);
				int slot = (sel >= 0) ? (int)SendDlgItemMessage(hDlg,IDC_DEVICECOMBO,CB_GETITEMDATA,sel,0) : -1;
				if (slot >= 0 && index >= 0 && index < NUM_JOYPAD_BINDS)
				{
					s_deviceChoice[index] = slot;
					EnableWindow(GetDlgItem(hDlg,IDC_AUTOASSIGN), SDLInput_IsGamepad(slot) ? TRUE : FALSE);
					UpdateRumbleTestButton(hDlg, slot);
				}
			}
			break;

		case IDC_TESTRUMBLE: // half-second shake of the device picked in the device combo
		case IDC_TESTRUMBLE_L: // L / R: that motor alone
		case IDC_TESTRUMBLE_R:
			{
				int sel = SendDlgItemMessage(hDlg,IDC_DEVICECOMBO,CB_GETCURSEL,0,0);
				int slot = (sel >= 0) ? (int)SendDlgItemMessage(hDlg,IDC_DEVICECOMBO,CB_GETITEMDATA,sel,0) : -1;
				if (slot < 0)
					break;
				const int id = LOWORD(wParam);
				StopRumbleTest(hDlg);
				const std::string err = SDLInput_TestRumble(slot, id != IDC_TESTRUMBLE_R, id != IDC_TESTRUMBLE_L);
				const TCHAR *sent = id == IDC_TESTRUMBLE_L ? _L(TEXT("rumble sent (left motor)"))
				                  : id == IDC_TESTRUMBLE_R ? _L(TEXT("rumble sent (right motor)"))
				                                           : _L(TEXT("rumble sent"));
				std::wstring text = (wchar_t *)Utf8ToWide((SDLInput_GetDeviceName(slot) + ": " + err).c_str());
				if (err.empty())
					text += sent;
				SetDlgItemTextW(hDlg, IDC_TESTRUMBLE_STATUS, text.c_str());
				if (err.empty())
				{
					s_rumbleTestSlot = slot;
					SetTimer(hDlg, RUMBLE_TEST_TIMER, 500, NULL);
				}
				// back to the list, so a bound Space/Enter can't press the button again
				SetFocus(GetDlgItem(hDlg, IDC_JPCOMBO));
			}
			break;

		case IDC_AUTOASSIGN: // Auto-assign gamepad buttons
			{
				index = SendDlgItemMessage(hDlg,IDC_JPCOMBO,CB_GETCURSEL,0,0);
				index = InputConfigPadIndex(index);

				// Auto-assign from the device selected in the device combo
				int sel = SendDlgItemMessage(hDlg,IDC_DEVICECOMBO,CB_GETCURSEL,0,0);
				int checkSlot = (sel >= 0) ? (int)SendDlgItemMessage(hDlg,IDC_DEVICECOMBO,CB_GETITEMDATA,sel,0) : -1;
				if (checkSlot < 0)
					break;

				// Save old bindings before auto-assign overwrites them
				SJoypad oldPad = Joypad[index];
				SJoypadExtraBinds oldExtra = JoypadExtra[index];

				if (SDLInput_AutoMapGamepad(checkSlot, Joypad[index]))
				{
					// The Pachinko: the shoulders turn the dial, A (where its own button reads) is Stop
					if (index == PACHINKO_PAD)
					{
						const SJoypad mapped = Joypad[index];
						memset(&Joypad[index], 0, sizeof(SJoypad));
						Joypad[index].Enabled = TRUE;
						Joypad[index].Up = mapped.R;
						Joypad[index].Left = mapped.L;
						Joypad[index].Down = mapped.A;
					}

					bool isMulti = GUI.MultiBindingMode;

					// Helper: for each button, preserve old keyboard bindings as extras
					#define PRESERVE_KB(field) do { \
						memset(JoypadExtra[index].field, 0, sizeof(JoypadExtra[index].field)); \
						if (isMulti) { \
							int slot = 0; \
							/* Keep old primary if it was a keyboard binding */ \
							if (oldPad.field != 0 && oldPad.field != VK_ESCAPE && !(oldPad.field & 0x8000) && slot < MAX_EXTRA_BINDS) \
								JoypadExtra[index].field[slot++] = oldPad.field; \
							/* Keep old extras that were keyboard bindings */ \
							for (int _e = 0; _e < MAX_EXTRA_BINDS && slot < MAX_EXTRA_BINDS; _e++) \
								if (oldExtra.field[_e] != 0 && oldExtra.field[_e] != VK_ESCAPE && !(oldExtra.field[_e] & 0x8000)) \
									JoypadExtra[index].field[slot++] = oldExtra.field[_e]; \
						} \
					} while(0)

					PRESERVE_KB(Up); PRESERVE_KB(Down); PRESERVE_KB(Left); PRESERVE_KB(Right);
					PRESERVE_KB(A); PRESERVE_KB(B); PRESERVE_KB(X); PRESERVE_KB(Y);
					PRESERVE_KB(L); PRESERVE_KB(R); PRESERVE_KB(Start); PRESERVE_KB(Select);
					PRESERVE_KB(Left_Up); PRESERVE_KB(Left_Down);
					PRESERVE_KB(Right_Up); PRESERVE_KB(Right_Down);
					#undef PRESERVE_KB

					set_buttoninfo(index, hDlg);
					SendDlgItemMessage(hDlg,IDC_JPTOGGLE,BM_SETCHECK,(WPARAM)BST_CHECKED,0);
				}
			}
			break;

		}
		switch(HIWORD(wParam))
		{
			case CBN_SELCHANGE:
				if(LOWORD(wParam) != IDC_JPCOMBO) break;
				index = SendDlgItemMessage(hDlg,IDC_JPCOMBO,CB_GETCURSEL,0,0);
				SendDlgItemMessage(hDlg,IDC_JPCOMBO,CB_SETCURSEL,(WPARAM)index,0);
				index = InputConfigPadIndex(index);
				if(index < 8)
				{
					SendDlgItemMessage(hDlg,IDC_JPTOGGLE,BM_SETCHECK, Joypad[index].Enabled ? (WPARAM)BST_CHECKED : (WPARAM)BST_UNCHECKED, 0);
					EnableWindow(GetDlgItem(hDlg,IDC_JPTOGGLE),TRUE);
				}
				else if(index != PACHINKO_PAD)	// the Pachinko row hides it
				{
					SendDlgItemMessage(hDlg,IDC_JPTOGGLE,BM_SETCHECK, Joypad[index-8].Enabled ? (WPARAM)BST_CHECKED : (WPARAM)BST_UNCHECKED, 0);
					EnableWindow(GetDlgItem(hDlg,IDC_JPTOGGLE),FALSE);
				}

				set_buttoninfo(index,hDlg);

				EnableDisableKeyFields(index,hDlg);

				UpdateDeviceInfo(hDlg, index);

				// The pad picture lights this row's held buttons.
				ShowInputPicture(hDlg, index);

				break;
		}
		return FALSE;

	}

	return FALSE;
}

struct hotkey_dialog_item {
    SCustomKey *key_entry;
    SCustomKeyExtra *extra_entry;
    TCHAR *description;
};

// Per-tab table for the IDC_HOTKEY1..18 switchable slots. NULL entries map to
// hidden slots — the dialog template lays out 18 of them in a 2x9 grid; tabs that
// have fewer items leave the trailing ones hidden.
static hotkey_dialog_item hotkey_dialog_items[MAX_SWITCHABLE_HOTKEY_DIALOG_PAGES][MAX_SWITCHABLE_HOTKEY_DIALOG_ITEMS] = {
    // Tab 0: Emulation (18 items)
    {
        // Column 1
        { &CustomKeys.SpeedUp,           &CustomKeysExtra.SpeedUp,           HOTKEYS_LABEL_1_1 },
        { &CustomKeys.SpeedDown,         &CustomKeysExtra.SpeedDown,         HOTKEYS_LABEL_1_2 },
        { &CustomKeys.ResetSpeed,        &CustomKeysExtra.ResetSpeed,        HOTKEYS_LABEL_1_3 },
        { &CustomKeys.Pause,             &CustomKeysExtra.Pause,             HOTKEYS_LABEL_1_4 },
        { &CustomKeys.FastForwardToggle, &CustomKeysExtra.FastForwardToggle, HOTKEYS_LABEL_1_5 },
        { &CustomKeys.FastForward,       &CustomKeysExtra.FastForward,       HOTKEYS_LABEL_1_6 },
        { &CustomKeys.Rewind,            &CustomKeysExtra.Rewind,            HOTKEYS_LABEL_1_7 },
        { &CustomKeys.FrameAdvance,      &CustomKeysExtra.FrameAdvance,      HOTKEYS_LABEL_1_15 },
        { &CustomKeys.SkipUp,            &CustomKeysExtra.SkipUp,            HOTKEYS_LABEL_1_8 },
        // Column 2
        { &CustomKeys.SkipDown,          &CustomKeysExtra.SkipDown,          HOTKEYS_LABEL_1_9 },
        { &CustomKeys.Mute,              &CustomKeysExtra.Mute,              HOTKEYS_LABEL_1_10 },
        { &CustomKeys.ToggleCheats,      &CustomKeysExtra.ToggleCheats,      HOTKEYS_LABEL_1_11 },
        { &CustomKeys.SoftReset,         &CustomKeysExtra.SoftReset,         HOTKEYS_LABEL_1_16 },
        { &CustomKeys.ResetGame,         &CustomKeysExtra.ResetGame,         HOTKEYS_LABEL_1_13 },
        { &CustomKeys.SaveScreenShot,    &CustomKeysExtra.SaveScreenShot,    HOTKEYS_LABEL_1_14 },
        { &CustomKeys.CopyScreenShot,    &CustomKeysExtra.CopyScreenShot,    HOTKEYS_SCREENSHOT_CLIPBOARD },
        { &CustomKeys.QuitS9X,           &CustomKeysExtra.QuitS9X,           HOTKEYS_LABEL_1_12 },
        { &CustomKeys.BiosManager,       &CustomKeysExtra.BiosManager,       HOTKEYS_BIOS_MANAGER },
    },
    // Tab 1: States — uses dedicated controls (g_savestatesControls), no entries here.
    {
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
    },
    // Tab 2: Turbo (13 items)
    {
        // Column 1
        { &CustomKeys.TurboA,      &CustomKeysExtra.TurboA,      HOTKEYS_LABEL_3_1 },
        { &CustomKeys.TurboB,      &CustomKeysExtra.TurboB,      HOTKEYS_LABEL_3_2 },
        { &CustomKeys.TurboY,      &CustomKeysExtra.TurboY,      HOTKEYS_LABEL_3_3 },
        { &CustomKeys.TurboX,      &CustomKeysExtra.TurboX,      HOTKEYS_LABEL_3_4 },
        { &CustomKeys.TurboL,      &CustomKeysExtra.TurboL,      HOTKEYS_LABEL_3_5 },
        { &CustomKeys.TurboR,      &CustomKeysExtra.TurboR,      HOTKEYS_LABEL_3_6 },
        { &CustomKeys.TurboStart,  &CustomKeysExtra.TurboStart,  HOTKEYS_LABEL_3_7 },
        { &CustomKeys.TurboSelect, &CustomKeysExtra.TurboSelect, HOTKEYS_LABEL_3_8 },
        { NULL, NULL, _T("") },
        // Column 2
        { &CustomKeys.TurboUp,     &CustomKeysExtra.TurboUp,     HOTKEYS_LABEL_3_10 },
        { &CustomKeys.TurboDown,   &CustomKeysExtra.TurboDown,   HOTKEYS_LABEL_3_12 },
        { &CustomKeys.TurboLeft,   &CustomKeysExtra.TurboLeft,   HOTKEYS_LABEL_3_9 },
        { &CustomKeys.TurboRight,  &CustomKeysExtra.TurboRight,  HOTKEYS_LABEL_3_11 },
        { &CustomKeys.ScopeTurbo,  &CustomKeysExtra.ScopeTurbo,  HOTKEYS_LABEL_3_13 },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
    },
    // Tab 3: Display (18 items in 2 columns of 9)
    {
        // Column 1
        { &CustomKeys.BGL1,              &CustomKeysExtra.BGL1,              HOTKEYS_LABEL_2_1 },
        { &CustomKeys.BGL2,              &CustomKeysExtra.BGL2,              HOTKEYS_LABEL_2_2 },
        { &CustomKeys.BGL3,              &CustomKeysExtra.BGL3,              HOTKEYS_LABEL_2_3 },
        { &CustomKeys.BGL4,              &CustomKeysExtra.BGL4,              HOTKEYS_LABEL_2_4 },
        { &CustomKeys.BGL5,              &CustomKeysExtra.BGL5,              HOTKEYS_LABEL_2_5 },
        { &CustomKeys.ClippingWindows,   &CustomKeysExtra.ClippingWindows,   HOTKEYS_LABEL_2_6 },
        { &CustomKeys.Transparency,      &CustomKeysExtra.Transparency,      HOTKEYS_LABEL_2_7 },
        { &CustomKeys.ToggleBackdrop,    &CustomKeysExtra.ToggleBackdrop,    HOTKEYS_LABEL_2_8 },
        { &CustomKeys.AspectRatio,       &CustomKeysExtra.AspectRatio,       HOTKEYS_SWITCH_ASPECT_RATIO },
        // Column 2
        { &CustomKeys.ScopePause,        &CustomKeysExtra.ScopePause,        HOTKEYS_LABEL_2_9 },
        { &CustomKeys.SwitchControllers, &CustomKeysExtra.SwitchControllers, HOTKEYS_LABEL_2_10 },
        { &CustomKeys.JoypadSwap,        &CustomKeysExtra.JoypadSwap,        HOTKEYS_LABEL_2_11 },
        { &CustomKeys.ShowPressed,       &CustomKeysExtra.ShowPressed,       HOTKEYS_LABEL_2_12 },
        { &CustomKeys.FrameCount,        &CustomKeysExtra.FrameCount,        HOTKEYS_LABEL_2_13 },
        { &CustomKeys.ReadOnly,          &CustomKeysExtra.ReadOnly,          HOTKEYS_LABEL_2_14 },
        { &CustomKeys.View3D,            &CustomKeysExtra.View3D,            HOTKEYS_3D_ENABLE },
        { &CustomKeys.View3DOSD,         &CustomKeysExtra.View3DOSD,         HOTKEYS_3D_OSD },
        { &CustomKeys.View3DReset,       &CustomKeysExtra.View3DReset,       HOTKEYS_3D_RESET },
    },
    // Tab 4: SFC Box front-panel controls. Always visible; the hotkeys
    // themselves only act while a Super Famicom Box cart/BIOS is loaded.
    {
        { &CustomKeys.InsertCoin,         &CustomKeysExtra.InsertCoin,         HOTKEYS_INSERT_COIN },
        { &CustomKeys.SFCBoxKeyswitch[0], &CustomKeysExtra.SFCBoxKeyswitch[0], HOTKEYS_KEYSWITCH_1 },
        { &CustomKeys.SFCBoxKeyswitch[1], &CustomKeysExtra.SFCBoxKeyswitch[1], HOTKEYS_KEYSWITCH_OFF },
        { &CustomKeys.SFCBoxKeyswitch[2], &CustomKeysExtra.SFCBoxKeyswitch[2], HOTKEYS_KEYSWITCH_ON },
        { &CustomKeys.SFCBoxKeyswitch[3], &CustomKeysExtra.SFCBoxKeyswitch[3], HOTKEYS_KEYSWITCH_2 },
        { &CustomKeys.SFCBoxKeyswitch[4], &CustomKeysExtra.SFCBoxKeyswitch[4], HOTKEYS_KEYSWITCH_3 },
        { &CustomKeys.SFCBoxPowerOff,     &CustomKeysExtra.SFCBoxPowerOff,     HOTKEYS_KEYSWITCH_POWEROFF },
        { &CustomKeys.SFCBoxReset,        &CustomKeysExtra.SFCBoxReset,        HOTKEYS_SFCBOX_RESET },
        { &CustomKeys.SFCBoxTVGame,       &CustomKeysExtra.SFCBoxTVGame,       HOTKEYS_SFCBOX_TVGAME },
        // Column 2: the cartridge slots
        { &CustomKeys.SFCBoxMountEject[0], &CustomKeysExtra.SFCBoxMountEject[0], HOTKEYS_SFCBOX_MOUNT1 },
        { &CustomKeys.SFCBoxMountEject[1], &CustomKeysExtra.SFCBoxMountEject[1], HOTKEYS_SFCBOX_MOUNT2 },
        { NULL, NULL, _T("") },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
    },
    // Tab 5: Game Boy. Column 1 = Emulation -> Game Boy Model, each picking the
    // console the menu entry picks (reloading the cart on it), in menu order,
    // then the MBC7 tilt keys. Column 2 = Emulation -> Game Boy Link, the
    // session controls, then the tilt flip and sensitivity keys; the sensitivity
    // slider and the tilt mode list are in Emulator Settings.
    {
        { &CustomKeys.GBModel[0], &CustomKeysExtra.GBModel[0], HOTKEYS_GBMODEL_GB },
        { &CustomKeys.GBModel[1], &CustomKeysExtra.GBModel[1], HOTKEYS_GBMODEL_GBC },
        { &CustomKeys.GBModel[2], &CustomKeysExtra.GBModel[2], HOTKEYS_GBMODEL_SGB },
        { &CustomKeys.GBModel[3], &CustomKeysExtra.GBModel[3], HOTKEYS_GBMODEL_SGB2 },
        { &CustomKeys.GBModel[4], &CustomKeysExtra.GBModel[4], HOTKEYS_GBMODEL_SGBC },
        { &CustomKeys.GBTilt[0], &CustomKeysExtra.GBTilt[0], HOTKEYS_GB_TILT_LEFT },
        { &CustomKeys.GBTilt[1], &CustomKeysExtra.GBTilt[1], HOTKEYS_GB_TILT_RIGHT },
        { &CustomKeys.GBTilt[2], &CustomKeysExtra.GBTilt[2], HOTKEYS_GB_TILT_UP },
        { &CustomKeys.GBTilt[3], &CustomKeysExtra.GBTilt[3], HOTKEYS_GB_TILT_DOWN },
        { &CustomKeys.Link2P,          &CustomKeysExtra.Link2P,          HOTKEYS_LINK_2P },
        { &CustomKeys.Link3P,          &CustomKeysExtra.Link3P,          HOTKEYS_LINK_3P },
        { &CustomKeys.Link4P,          &CustomKeysExtra.Link4P,          HOTKEYS_LINK_4P },
        { &CustomKeys.LinkSplitToggle, &CustomKeysExtra.LinkSplitToggle, HOTKEYS_LINK_SPLIT },
        { &CustomKeys.LinkOtherGame,   &CustomKeysExtra.LinkOtherGame,   HOTKEYS_LINK_OTHER },
        { &CustomKeys.LinkEnd,         &CustomKeysExtra.LinkEnd,         HOTKEYS_LINK_END },
        { &CustomKeys.GBTiltFlip,    &CustomKeysExtra.GBTiltFlip,    HOTKEYS_GB_TILT_FLIP },
        { &CustomKeys.GBTiltSens[0], &CustomKeysExtra.GBTiltSens[0], HOTKEYS_GB_TILT_SENS_UP },
        { &CustomKeys.GBTiltSens[1], &CustomKeysExtra.GBTiltSens[1], HOTKEYS_GB_TILT_SENS_DOWN },
    },
    // Tab 6: Emulation -> Nintendo Super System, the arcade front panel. The
    // slots fill a column at a time (0-8 left, 9-17 right), so the coin door
    // and the game buttons take the left column and the rest of the panel the
    // right, rather than letting a tenth entry sit alone across the gap.
    // Insert Coin is the same binding the SFC Box tab shows, because one coin
    // key serves whichever cabinet is running.
    {
        // Column 1: coin door, game selection and the cartridge slots
        { &CustomKeys.InsertCoin,       &CustomKeysExtra.InsertCoin,       HOTKEYS_INSERT_COIN },
        { &CustomKeys.NSSCoin2,         &CustomKeysExtra.NSSCoin2,         HOTKEYS_NSS_COIN2 },
        { &CustomKeys.NSSService,       &CustomKeysExtra.NSSService,       HOTKEYS_NSS_SERVICE },
        { &CustomKeys.NSSGame[0],       &CustomKeysExtra.NSSGame[0],       HOTKEYS_NSS_GAME1 },
        { &CustomKeys.NSSGame[1],       &CustomKeysExtra.NSSGame[1],       HOTKEYS_NSS_GAME2 },
        { &CustomKeys.NSSGame[2],       &CustomKeysExtra.NSSGame[2],       HOTKEYS_NSS_GAME3 },
        { &CustomKeys.NSSMountEject[0], &CustomKeysExtra.NSSMountEject[0], HOTKEYS_NSS_MOUNT1 },
        { &CustomKeys.NSSMountEject[1], &CustomKeysExtra.NSSMountEject[1], HOTKEYS_NSS_MOUNT2 },
        { &CustomKeys.NSSMountEject[2], &CustomKeysExtra.NSSMountEject[2], HOTKEYS_NSS_MOUNT3 },
        // Column 2: the lower panel
        { &CustomKeys.NSSInstructions,  &CustomKeysExtra.NSSInstructions,  HOTKEYS_NSS_INSTRUCTIONS },
        { &CustomKeys.NSSPageUp,        &CustomKeysExtra.NSSPageUp,        HOTKEYS_NSS_PAGEUP },
        { &CustomKeys.NSSPageDown,      &CustomKeysExtra.NSSPageDown,      HOTKEYS_NSS_PAGEDOWN },
        { &CustomKeys.NSSRestart,       &CustomKeysExtra.NSSRestart,       HOTKEYS_NSS_RESTART },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
    },
    // Tab 7: Emulation -> Super Disc, the CD drive.
    {
        { &CustomKeys.SuperDiscInsert,  &CustomKeysExtra.SuperDiscInsert,  HOTKEYS_SUPERDISC_INSERT },
        { &CustomKeys.SuperDiscEject,   &CustomKeysExtra.SuperDiscEject,   HOTKEYS_SUPERDISC_EJECT },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
        { NULL, NULL, _T("") },
    },
    // Tab 8: Input -> Barcodes, for the reader the loaded game's system takes.
    {
        { &CustomKeys.BarcodeConnect,   &CustomKeysExtra.BarcodeConnect,   HOTKEYS_BARCODE_CONNECT },
        { &CustomKeys.BarcodeScan,      &CustomKeysExtra.BarcodeScan,      HOTKEYS_BARCODE_SCAN },
        { &CustomKeys.BarcodeRescan,    &CustomKeysExtra.BarcodeRescan,    HOTKEYS_BARCODE_RESCAN },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
    },
    // Tab 9: Input -> TV Remote, the remote aimed at a Game Boy Color; each key sends while held.
    {
        { &CustomKeys.TvRemote[0],  &CustomKeysExtra.TvRemote[0],  HOTKEYS_TVREMOTE_POWER },
        { &CustomKeys.TvRemote[1],  &CustomKeysExtra.TvRemote[1],  HOTKEYS_TVREMOTE_MUTE },
        { &CustomKeys.TvRemote[14], &CustomKeysExtra.TvRemote[14], HOTKEYS_TVREMOTE_CHANNELUP },
        { &CustomKeys.TvRemote[15], &CustomKeysExtra.TvRemote[15], HOTKEYS_TVREMOTE_CHANNELDOWN },
        { &CustomKeys.TvRemote[16], &CustomKeysExtra.TvRemote[16], HOTKEYS_TVREMOTE_VOLUMEUP },
        { &CustomKeys.TvRemote[17], &CustomKeysExtra.TvRemote[17], HOTKEYS_TVREMOTE_VOLUMEDOWN },
        { &CustomKeys.TvRemote[2],  &CustomKeysExtra.TvRemote[2],  HOTKEYS_TVREMOTE_KEY1 },
        { &CustomKeys.TvRemote[3],  &CustomKeysExtra.TvRemote[3],  HOTKEYS_TVREMOTE_KEY2 },
        { &CustomKeys.TvRemote[4],  &CustomKeysExtra.TvRemote[4],  HOTKEYS_TVREMOTE_KEY3 },
        { &CustomKeys.TvRemote[5],  &CustomKeysExtra.TvRemote[5],  HOTKEYS_TVREMOTE_KEY4 },
        { &CustomKeys.TvRemote[6],  &CustomKeysExtra.TvRemote[6],  HOTKEYS_TVREMOTE_KEY5 },
        { &CustomKeys.TvRemote[7],  &CustomKeysExtra.TvRemote[7],  HOTKEYS_TVREMOTE_KEY6 },
        { &CustomKeys.TvRemote[8],  &CustomKeysExtra.TvRemote[8],  HOTKEYS_TVREMOTE_KEY7 },
        { &CustomKeys.TvRemote[9],  &CustomKeysExtra.TvRemote[9],  HOTKEYS_TVREMOTE_KEY8 },
        { &CustomKeys.TvRemote[10], &CustomKeysExtra.TvRemote[10], HOTKEYS_TVREMOTE_KEY9 },
        { &CustomKeys.TvRemote[11], &CustomKeysExtra.TvRemote[11], HOTKEYS_TVREMOTE_KEY10 },
        { &CustomKeys.TvRemote[12], &CustomKeysExtra.TvRemote[12], HOTKEYS_TVREMOTE_KEY11 },
        { &CustomKeys.TvRemote[13], &CustomKeysExtra.TvRemote[13], HOTKEYS_TVREMOTE_KEY12 },
    },
    // Tab 10: the Tools menu, filled from tool_windows.cpp's table (FillToolsHotkeyTab).
    {
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
        { NULL, NULL, _T("") }, { NULL, NULL, _T("") }, { NULL, NULL, _T("") },
    },
};

// The Tools tab: one key per tool, in Tools menu order, then the Tool Window's.
static void FillToolsHotkeyTab()
{
	for (int slot = 0; slot < TOOL_HOTKEY_COUNT && slot < MAX_SWITCHABLE_HOTKEY_DIALOG_ITEMS; slot++)
	{
		ToolHotkey tool;
		if (ToolWindows_Hotkey(slot, &tool))
			hotkey_dialog_items[HOTKEY_TAB_TOOLS][slot] = { tool.key, tool.extra, (TCHAR *)tool.label };
	}
}

// Save States dedicated controls + their labels. Visible only on the Save States tab.
struct savestates_tab_control { int idc; int label_idc; };
static const savestates_tab_control g_savestatesControls[] = {
    { IDC_SAVE1,  IDC_LABEL_UP11 }, { IDC_SAVE2,  IDC_LABEL_UP2  },
    { IDC_SAVE3,  IDC_LABEL_UP3  }, { IDC_SAVE4,  IDC_LABEL_UP4  },
    { IDC_SAVE5,  IDC_LABEL_UP5  }, { IDC_SAVE6,  IDC_LABEL_UP6  },
    { IDC_SAVE7,  IDC_LABEL_UP7  }, { IDC_SAVE8,  IDC_LABEL_UP8  },
    { IDC_SAVE9,  IDC_LABEL_UP9  }, { IDC_SAVE10, IDC_LABEL_UP10 },
    { IDC_SAVE11, IDC_LABEL_UP21 }, { IDC_SAVE12, IDC_LABEL_UP12 },
    { IDC_SAVE13, IDC_LABEL_UP13 }, { IDC_SAVE14, IDC_LABEL_UP14 },
    { IDC_SAVE15, IDC_LABEL_UP15 }, { IDC_SAVE16, IDC_LABEL_UP16 },
    { IDC_SAVE17, IDC_LABEL_UP17 }, { IDC_SAVE18, IDC_LABEL_UP18 },
    { IDC_SAVE19, IDC_LABEL_UP19 }, { IDC_SAVE20, IDC_LABEL_UP20 },
    { IDC_SELSLOT_0, IDC_LABEL_SELSLOT_0 }, { IDC_SELSLOT_1, IDC_LABEL_SELSLOT_1 },
    { IDC_SELSLOT_2, IDC_LABEL_SELSLOT_2 }, { IDC_SELSLOT_3, IDC_LABEL_SELSLOT_3 },
    { IDC_SELSLOT_4, IDC_LABEL_SELSLOT_4 }, { IDC_SELSLOT_5, IDC_LABEL_SELSLOT_5 },
    { IDC_SELSLOT_6, IDC_LABEL_SELSLOT_6 }, { IDC_SELSLOT_7, IDC_LABEL_SELSLOT_7 },
    { IDC_SELSLOT_8, IDC_LABEL_SELSLOT_8 }, { IDC_SELSLOT_9, IDC_LABEL_SELSLOT_9 },
    { IDC_SLOTSAVE,    IDC_LABEL_UP24 }, { IDC_SLOTLOAD,    IDC_LABEL_UP25 },
    { IDC_SLOTPLUS,    IDC_LABEL_UP23 }, { IDC_SLOTMINUS,   IDC_LABEL_UP22 },
    { IDC_BANKPLUS,    IDC_LABEL_UP29 }, { IDC_BANKMINUS,   IDC_LABEL_UP28 },
    { IDC_DIALOGSAVE,  IDC_LABEL_UP26 }, { IDC_DIALOGLOAD,  IDC_LABEL_UP27 },
    { IDC_SAVETOFILE,  IDC_LABEL_SAVETOFILE  },
    { IDC_LOADFROMFILE,IDC_LABEL_LOADFROMFILE },
};
static constexpr int g_savestatesControlsCount = sizeof(g_savestatesControls) / sizeof(g_savestatesControls[0]);

// Helper: build a SCustomKey[MAX_BIND_KEYS] array from primary + extra, then send to control
static void SendMultiBindHotkeyToControl(HWND hDlg, int idc, SCustomKey *primary, SCustomKeyExtra *extra)
{
	SCustomKey hkeys[MAX_BIND_KEYS];
	hkeys[0] = *primary;
	for (int i = 0; i < MAX_EXTRA_BINDS; i++)
		hkeys[1 + i] = extra->extra[i];
	SendDlgItemMessage(hDlg, idc, WM_USER+44, (WPARAM)hkeys, -MAX_BIND_KEYS);
}

// Helper: set maxKeys on all InputCustomHot controls in the hotkey dialog
static void SetHotkeyMaxKeys(HWND hDlg, int maxKeys)
{
	// IDC_HOTKEY1..18 sit at 2000..2017 (sequential).
	for (int i = 0; i < MAX_SWITCHABLE_HOTKEY_DIALOG_ITEMS; i++)
		SendDlgItemMessage(hDlg, IDC_HOTKEY1 + i, WM_USER+47, maxKeys, 0);

	for (int i = 0; i < g_savestatesControlsCount; i++)
		SendDlgItemMessage(hDlg, g_savestatesControls[i].idc, WM_USER+47, maxKeys, 0);
}

static void set_hotkeyinfo(HWND hDlg, bool layoutChanged); // forward declaration

// Helper: update hotkey binding mode UI
static void UpdateHotkeyBindingMode(HWND hDlg)
{
	int bindMode = SendDlgItemMessage(hDlg, IDC_BINDINGCOMBO_HK, CB_GETCURSEL, 0, 0);
	bool isMulti = (bindMode == 1);
	ShowWindow(GetDlgItem(hDlg, IDC_ALLOWMULTIBIND_HK), isMulti ? SW_SHOW : SW_HIDE);
	int maxKeys = isMulti ? MAX_BIND_KEYS : 1;
	SetHotkeyMaxKeys(hDlg, maxKeys);
	set_hotkeyinfo(hDlg, true);
}

// Maps slot index -> dialog control IDs. IDC_HOTKEY1..15 are 2000..2014 (sequential),
// IDC_HOTKEY16..18 are 2015..2017 (sequential, but in a different IDC_LABEL_HKn range).
// Use lookup tables so IDs don't need to be contiguous across both control + label.
static const int g_hotkeyControlIds[MAX_SWITCHABLE_HOTKEY_DIALOG_ITEMS] = {
	IDC_HOTKEY1,  IDC_HOTKEY2,  IDC_HOTKEY3,  IDC_HOTKEY4,  IDC_HOTKEY5,  IDC_HOTKEY6,
	IDC_HOTKEY7,  IDC_HOTKEY8,  IDC_HOTKEY9,  IDC_HOTKEY10, IDC_HOTKEY11, IDC_HOTKEY12,
	IDC_HOTKEY13, IDC_HOTKEY14, IDC_HOTKEY15, IDC_HOTKEY16, IDC_HOTKEY17, IDC_HOTKEY18,
};
static const int g_hotkeyLabelIds[MAX_SWITCHABLE_HOTKEY_DIALOG_ITEMS] = {
	IDC_LABEL_HK1,  IDC_LABEL_HK2,  IDC_LABEL_HK3,  IDC_LABEL_HK4,  IDC_LABEL_HK5,  IDC_LABEL_HK6,
	IDC_LABEL_HK7,  IDC_LABEL_HK8,  IDC_LABEL_HK9,  IDC_LABEL_HK10, IDC_LABEL_HK11, IDC_LABEL_HK12,
	IDC_LABEL_HK13, IDC_LABEL_HK14, IDC_LABEL_HK15, IDC_LABEL_HK16, IDC_LABEL_HK17, IDC_LABEL_HK18,
};

// The slots' columns, in dialog units: snes9x.rc's, with a wider left column for the
// Game Boy, SFC Box and Barcodes tabs. A label column grows when a (translated) label needs it.
// Only x and width move; the rows keep StackHotkeyTabs' shift.
static void LayoutHotkeyColumns(HWND hDlg, int tab)
{
	const int rows = MAX_SWITCHABLE_HOTKEY_DIALOG_ITEMS / 2;
	const bool wide = (tab == HOTKEY_TAB_GBMODEL || tab == HOTKEY_TAB_SFCBOX || tab == HOTKEY_TAB_BARCODES);
	auto px = [hDlg](int units) {
		RECT r = { units, 0, 0, 0 };
		MapDialogRect(hDlg, &r);
		return (int)r.left;
	};
	int labelW[2] = { px(wide ? 132 : 72), px(wide ? 80 : 72) };

	HDC dc = GetDC(hDlg);
	HGDIOBJ oldFont = SelectObject(dc, (HGDIOBJ)SendMessage(hDlg, WM_GETFONT, 0, 0));
	for (int i = 0; i < MAX_SWITCHABLE_HOTKEY_DIALOG_ITEMS; i++)
	{
		const hotkey_dialog_item &item = hotkey_dialog_items[tab][i];
		if (tab == HOTKEY_TAB_SAVESTATES || !item.key_entry)
			continue;
		RECT text = {};
		DrawText(dc, _L(item.description), -1, &text, DT_CALCRECT | DT_SINGLELINE);
		int &w = labelW[i < rows ? 0 : 1];
		w = (std::max)(w, (int)text.right + 2);
	}
	SelectObject(dc, oldFont);
	ReleaseDC(hDlg, dc);

	// Both columns share the tab page; past that, the wider one gives way.
	const int left = px(10), right = px(400), keyW = px(60), gap = px(4), between = px(8);
	const int room = right - left - 2 * (keyW + gap) - between;
	if (labelW[0] + labelW[1] > room)
	{
		const int wider = labelW[0] >= labelW[1] ? 0 : 1;
		labelW[!wider] = (std::min)(labelW[!wider], room / 2);
		labelW[wider] = room - labelW[!wider];
	}

	int labelX[2] = { left, px(wide ? 210 : 205) };
	labelX[1] = (std::max)(labelX[1], left + labelW[0] + gap + keyW + between);
	labelX[1] = (std::min)(labelX[1], right - keyW - gap - labelW[1]);

	for (int i = 0; i < MAX_SWITCHABLE_HOTKEY_DIALOG_ITEMS; i++)
	{
		const int c = i < rows ? 0 : 1;
		const struct { int id; int x, w; } moves[2] = {
			{ g_hotkeyLabelIds[i],   labelX[c],                   labelW[c] },
			{ g_hotkeyControlIds[i], labelX[c] + labelW[c] + gap, keyW },
		};
		for (const auto &m : moves)
		{
			HWND hwnd = GetDlgItem(hDlg, m.id);
			RECT r;
			GetWindowRect(hwnd, &r);
			MapWindowPoints(HWND_DESKTOP, hDlg, (LPPOINT)&r, 2);
			SetWindowPos(hwnd, NULL, m.x, r.top, m.w, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
		}
	}
}

static void set_hotkeyinfo(HWND hDlg, bool layoutChanged)
{
	int index = (int)SendDlgItemMessage(hDlg, IDC_HOTKEY_TABS, TCM_GETCURSEL, 0, 0);
	if (index < 0 || index >= MAX_SWITCHABLE_HOTKEY_DIALOG_PAGES)
		index = 0;

	const bool savestates = (index == HOTKEY_TAB_SAVESTATES);
	if (layoutChanged)
		LayoutHotkeyColumns(hDlg, index);

	// Generic IDC_HOTKEY slots: shown for every tab except States.
	for (int i = 0; i < MAX_SWITCHABLE_HOTKEY_DIALOG_ITEMS; i++)
	{
		const hotkey_dialog_item &item = hotkey_dialog_items[index][i];
		const int flags = (!savestates && item.key_entry) ? SW_SHOWNOACTIVATE : SW_HIDE;
		ShowWindow(GetDlgItem(hDlg, g_hotkeyControlIds[i]), flags);
		ShowWindow(GetDlgItem(hDlg, g_hotkeyLabelIds[i]),   flags);

		if (!savestates && item.key_entry)
		{
			SendMultiBindHotkeyToControl(hDlg, g_hotkeyControlIds[i], item.key_entry, item.extra_entry);
			SetDlgItemText(hDlg, g_hotkeyLabelIds[i], _L(item.description));
		}
		else
		{
			SendDlgItemMessage(hDlg, g_hotkeyControlIds[i], WM_USER + 44, 0, 0);
		}
	}

	// Save States dedicated controls: shown only on the States tab. They share
	// the same y range as the generic slots (overlap), so we always toggle the
	// two sets in opposite states.
	const int ssFlag = savestates ? SW_SHOWNOACTIVATE : SW_HIDE;
	for (int i = 0; i < g_savestatesControlsCount; i++)
	{
		ShowWindow(GetDlgItem(hDlg, g_savestatesControls[i].idc),       ssFlag);
		ShowWindow(GetDlgItem(hDlg, g_savestatesControls[i].label_idc), ssFlag);
	}

	// Always push current bindings into every Save States control so its display
	// matches the in-memory state on first show.
	for (int i = 0; i < SAVE_SLOTS_PER_BANK; i++)
	{
		SendMultiBindHotkeyToControl(hDlg, IDC_SAVE1  + i,    &CustomKeys.Save[i],       &CustomKeysExtra.Save[i]);
		SendMultiBindHotkeyToControl(hDlg, IDC_SAVE11 + i,    &CustomKeys.Load[i],       &CustomKeysExtra.Load[i]);
		SendMultiBindHotkeyToControl(hDlg, IDC_SELSLOT_0 + i, &CustomKeys.SelectSave[i], &CustomKeysExtra.SelectSave[i]);
	}
	SendMultiBindHotkeyToControl(hDlg, IDC_SLOTPLUS,    &CustomKeys.SlotPlus,       &CustomKeysExtra.SlotPlus);
	SendMultiBindHotkeyToControl(hDlg, IDC_SLOTMINUS,   &CustomKeys.SlotMinus,      &CustomKeysExtra.SlotMinus);
	SendMultiBindHotkeyToControl(hDlg, IDC_SLOTSAVE,    &CustomKeys.SlotSave,       &CustomKeysExtra.SlotSave);
	SendMultiBindHotkeyToControl(hDlg, IDC_SLOTLOAD,    &CustomKeys.SlotLoad,       &CustomKeysExtra.SlotLoad);
	SendMultiBindHotkeyToControl(hDlg, IDC_DIALOGSAVE,  &CustomKeys.DialogSave,     &CustomKeysExtra.DialogSave);
	SendMultiBindHotkeyToControl(hDlg, IDC_DIALOGLOAD,  &CustomKeys.DialogLoad,     &CustomKeysExtra.DialogLoad);
	SendMultiBindHotkeyToControl(hDlg, IDC_BANKPLUS,    &CustomKeys.BankPlus,       &CustomKeysExtra.BankPlus);
	SendMultiBindHotkeyToControl(hDlg, IDC_BANKMINUS,   &CustomKeys.BankMinus,      &CustomKeysExtra.BankMinus);
	SendMultiBindHotkeyToControl(hDlg, IDC_SAVETOFILE,  &CustomKeys.SaveFileSelect, &CustomKeysExtra.SaveFileSelect);
	SendMultiBindHotkeyToControl(hDlg, IDC_LOADFROMFILE,&CustomKeys.LoadFileSelect, &CustomKeysExtra.LoadFileSelect);

	// Force every child control to repaint. Without this, controls that just
	// transitioned from SW_HIDE to SW_SHOWNOACTIVATE sometimes miss their WM_PAINT
	// because the dialog body's themed-texture erase can land between the show and
	// the InvalidateRect we send via WM_USER+44. Only needed when visibility
	// actually changed (tab switch, init, mode toggle); skipping it for plain
	// refreshes (click-away, post-keypress) avoids a full-dialog flash.
	if (layoutChanged)
		RedrawWindow(hDlg, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

// Two rows of tabs (TCS_MULTILINE): pad the labels until the first row breaks after
// half of them, then move everything below the tab strip down by the extra row.
static void StackHotkeyTabs(HWND hDlg, HWND hTabs)
{
	RECT item = {}, next;
	const int perRow = (TabCtrl_GetItemCount(hTabs) + 1) / 2;
	const int padY = GetSystemMetrics(SM_CYEDGE) * 3 / 2;   // the control's default
	for (int padX = GetSystemMetrics(SM_CXEDGE) * 3; padX < 80; padX++)
	{
		TabCtrl_SetPadding(hTabs, padX, padY);
		TabCtrl_SetMinTabWidth(hTabs, -1);   // lays the tabs out again
		if (!TabCtrl_GetItemRect(hTabs, 0, &item) || !TabCtrl_GetItemRect(hTabs, perRow, &next) ||
		    next.top != item.top)
			break;
	}

	const int rows = TabCtrl_GetRowCount(hTabs);
	if (rows < 2)
		return;
	const int extra = (rows - 1) * (item.bottom - item.top);

	RECT tabs;
	GetWindowRect(hTabs, &tabs);
	MapWindowPoints(HWND_DESKTOP, hDlg, (LPPOINT)&tabs, 2);
	for (HWND child = GetWindow(hDlg, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
	{
		RECT r;
		GetWindowRect(child, &r);
		MapWindowPoints(HWND_DESKTOP, hDlg, (LPPOINT)&r, 2);
		if (child == hTabs)
			SetWindowPos(child, NULL, 0, 0, r.right - r.left, r.bottom - r.top + extra, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
		else if (r.top > tabs.top)
			SetWindowPos(child, NULL, r.left, r.top + extra, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
	}

	RECT dlg;
	GetWindowRect(hDlg, &dlg);
	SetWindowPos(hDlg, NULL, dlg.left, dlg.top - extra / 2, dlg.right - dlg.left, dlg.bottom - dlg.top + extra, SWP_NOZORDER | SWP_NOACTIVATE);
}

// DlgHotkeyConfig
INT_PTR CALLBACK DlgHotkeyConfig(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	int i, which;

	static SCustomKeys keys;
	static SCustomKeysExtra keysExtra;


	//HBRUSH g_hbrBackground;

    switch(msg)
	{
	case WM_INITDIALOG:
		LocalizeDialog(hDlg);
		WinRefreshDisplay();
		SetWindowText(hDlg,_L(HOTKEYS_TITLE));

		// Insert tabs.
		{
			HWND hTabs = GetDlgItem(hDlg, IDC_HOTKEY_TABS);
			TCITEM tie = {};
			tie.mask = TCIF_TEXT;
			static const TCHAR *const kHotkeyTabNames[] = {
				TEXT("Emulation"), TEXT("States"), TEXT("Turbo"), TEXT("Display"),
				TEXT("SFC Box"), TEXT("Game Boy"), TEXT("Super System"), TEXT("Super Disc"), TEXT("Barcodes"),
				TEXT("TV Remote"), TEXT("Tools")
			};
			FillToolsHotkeyTab();
			for (i = 0; i < MAX_SWITCHABLE_HOTKEY_DIALOG_PAGES; i++)
			{
				tie.pszText = (LPTSTR)_L(kHotkeyTabNames[i]);
				TabCtrl_InsertItem(hTabs, i, &tie);
			}
			TabCtrl_SetCurSel(hTabs, 0);
			StackHotkeyTabs(hDlg, hTabs);
		}

		// Use the tab control's themed page background (soft gray) instead of the
		// default WC_DIALOG white fill. Safe because the InputCustomHot controls
		// draw their own DrawEdge border in WM_PAINT, independent of the OS's
		// WS_EX_CLIENTEDGE rendering (which the texture would otherwise suppress).
		EnableThemeDialogTexture(hDlg, ETDT_ENABLETAB);

		memcpy(&keys, &CustomKeys, sizeof(SCustomKeys));
		memcpy(&keysExtra, &CustomKeysExtra, sizeof(SCustomKeysExtra));
		for( i=0;i<256;i++)
		{
			GetAsyncKeyState(i);
		}

		// Initialize binding mode combobox
		SendDlgItemMessage(hDlg,IDC_BINDINGCOMBO_HK,CB_ADDSTRING,0,(LPARAM)_L(TEXT("Single")));
		SendDlgItemMessage(hDlg,IDC_BINDINGCOMBO_HK,CB_ADDSTRING,0,(LPARAM)_L(TEXT("Multi")));
		SendDlgItemMessage(hDlg,IDC_BINDINGCOMBO_HK,CB_SETCURSEL, GUI.HotkeyMultiBindingMode ? 1 : 0, 0);
		SendDlgItemMessage(hDlg,IDC_ALLOWMULTIBIND_HK,BM_SETCHECK, GUI.AllowMultipleHotkeyBindings ? (WPARAM)BST_CHECKED : (WPARAM)BST_UNCHECKED, 0);
		ShowWindow(GetDlgItem(hDlg, IDC_ALLOWMULTIBIND_HK), GUI.HotkeyMultiBindingMode ? SW_SHOW : SW_HIDE);
		SetHotkeyMaxKeys(hDlg, GUI.HotkeyMultiBindingMode ? MAX_BIND_KEYS : 1);

		// Initialize master hotkey controls
		SendDlgItemMessage(hDlg, IDC_MASTERHOTKEY_ENABLE, BM_SETCHECK,
			GUI.MasterHotkeyEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
		SendDlgItemMessage(hDlg, IDC_MASTERHOTKEY_BIND, WM_USER+47, 1, 0); // single key only
		{
			SCustomKey hk = CustomKeys.MasterHotkey;
			SendDlgItemMessage(hDlg, IDC_MASTERHOTKEY_BIND, WM_USER+44, (WPARAM)&hk, -1);
		}
		EnableWindow(GetDlgItem(hDlg, IDC_MASTERHOTKEY_BIND), GUI.MasterHotkeyEnabled);

		SetDlgItemText(hDlg,IDC_LABEL_BLUE,HOTKEYS_LABEL_BLUE);

		set_hotkeyinfo(hDlg, true);

		SetFocus(GetDlgItem(hDlg,IDC_HOTKEY_TABS));


		return true;
		break;
	case WM_CLOSE:
		EndDialog(hDlg, 0);
		return TRUE;
	case WM_NOTIFY:
		if (((LPNMHDR)lParam)->idFrom == IDC_HOTKEY_TABS && ((LPNMHDR)lParam)->code == TCN_SELCHANGE)
		{
			// Move focus off any capturing InputCustomHot before refreshing — its
			// WM_KILLFOCUS clears the capturing flag so set_hotkeyinfo's WM_USER+44
			// can repaint the control with its real binding instead of the green
			// "capturing" highlight. Without this, the slot at the same index in the
			// new tab inherits the highlighted look.
			SetFocus(GetDlgItem(hDlg, IDC_HOTKEY_TABS));
			set_hotkeyinfo(hDlg, true);
			return TRUE;
		}
		return FALSE;
	case WM_USER+46:
		// refresh command, for clicking away from a selected field
		set_hotkeyinfo(hDlg, false);
		{
			SCustomKey hk = CustomKeys.MasterHotkey;
			SendDlgItemMessage(hDlg, IDC_MASTERHOTKEY_BIND, WM_USER+44, (WPARAM)&hk, -1);
		}
		return TRUE;
	case WM_LBUTTONDOWN:
		// A click off the fields ends editing, as in the controller dialog.
		SetFocus(GetDlgItem(hDlg, IDC_HOTKEY_TABS));
		return TRUE;
	case WM_USER+43:
	{
		which = GetDlgCtrlID((HWND)lParam);
		InputCust *icp = GetInputCustom((HWND)lParam);

		// Helper macro: store multi-bind hotkeys from control into primary + extra
		#define STORE_HOTKEY_MULTIBIND(idc, field) \
			case idc: { \
				CustomKeys.field.key = icp->numKeys > 0 ? icp->keys[0] : 0; \
				CustomKeys.field.modifiers = icp->numKeys > 0 ? icp->mods[0] : 0; \
				for(int _i = 0; _i < MAX_EXTRA_BINDS; _i++) { \
					CustomKeysExtra.field.extra[_i].key = (_i+1) < icp->numKeys ? icp->keys[_i+1] : 0; \
					CustomKeysExtra.field.extra[_i].modifiers = (_i+1) < icp->numKeys ? icp->mods[_i+1] : 0; \
				} \
				break; \
			}

		int index = (int)SendDlgItemMessage(hDlg, IDC_HOTKEY_TABS, TCM_GETCURSEL, 0, 0);
		if (index < 0 || index >= MAX_SWITCHABLE_HOTKEY_DIALOG_PAGES) index = 0;

		switch(which)
		{
			STORE_HOTKEY_MULTIBIND(IDC_SLOTPLUS, SlotPlus)
			STORE_HOTKEY_MULTIBIND(IDC_SLOTMINUS, SlotMinus)
			STORE_HOTKEY_MULTIBIND(IDC_SLOTLOAD, SlotLoad)
			STORE_HOTKEY_MULTIBIND(IDC_SLOTSAVE, SlotSave)
			STORE_HOTKEY_MULTIBIND(IDC_DIALOGSAVE, DialogSave)
			STORE_HOTKEY_MULTIBIND(IDC_DIALOGLOAD, DialogLoad)
			STORE_HOTKEY_MULTIBIND(IDC_BANKPLUS, BankPlus)
			STORE_HOTKEY_MULTIBIND(IDC_BANKMINUS, BankMinus)
			STORE_HOTKEY_MULTIBIND(IDC_SAVETOFILE, SaveFileSelect)
			STORE_HOTKEY_MULTIBIND(IDC_LOADFROMFILE, LoadFileSelect)
			case IDC_MASTERHOTKEY_BIND:
			{
				CustomKeys.MasterHotkey.key = icp->numKeys > 0 ? icp->keys[0] : 0;
				CustomKeys.MasterHotkey.modifiers = icp->numKeys > 0 ? icp->mods[0] : 0;
				break;
			}
		}

        if(which >= IDC_HOTKEY1 && which < IDC_HOTKEY1 + MAX_SWITCHABLE_HOTKEY_DIALOG_ITEMS)
        {
            int offset = which - IDC_HOTKEY1;
            SCustomKey *primary = hotkey_dialog_items[index][offset].key_entry;
            SCustomKeyExtra *extra = hotkey_dialog_items[index][offset].extra_entry;
            if (primary) {
                primary->key = icp->numKeys > 0 ? icp->keys[0] : 0;
                primary->modifiers = icp->numKeys > 0 ? icp->mods[0] : 0;
                for(int _i = 0; _i < MAX_EXTRA_BINDS; _i++) {
                    extra->extra[_i].key = (_i+1) < icp->numKeys ? icp->keys[_i+1] : 0;
                    extra->extra[_i].modifiers = (_i+1) < icp->numKeys ? icp->mods[_i+1] : 0;
                }
            }
        }

		if(which >= IDC_SAVE1 && which <= IDC_SAVE10)
		{
			int si = which-IDC_SAVE1;
			CustomKeys.Save[si].key = icp->numKeys > 0 ? icp->keys[0] : 0;
			CustomKeys.Save[si].modifiers = icp->numKeys > 0 ? icp->mods[0] : 0;
			for(int _i = 0; _i < MAX_EXTRA_BINDS; _i++) {
				CustomKeysExtra.Save[si].extra[_i].key = (_i+1) < icp->numKeys ? icp->keys[_i+1] : 0;
				CustomKeysExtra.Save[si].extra[_i].modifiers = (_i+1) < icp->numKeys ? icp->mods[_i+1] : 0;
			}
		}
		if(which >= IDC_SAVE11 && which <= IDC_SAVE20)
		{
			int li = which-IDC_SAVE11;
			CustomKeys.Load[li].key = icp->numKeys > 0 ? icp->keys[0] : 0;
			CustomKeys.Load[li].modifiers = icp->numKeys > 0 ? icp->mods[0] : 0;
			for(int _i = 0; _i < MAX_EXTRA_BINDS; _i++) {
				CustomKeysExtra.Load[li].extra[_i].key = (_i+1) < icp->numKeys ? icp->keys[_i+1] : 0;
				CustomKeysExtra.Load[li].extra[_i].modifiers = (_i+1) < icp->numKeys ? icp->mods[_i+1] : 0;
			}
		}
		if(which >= IDC_SELSLOT_0 && which <= IDC_SELSLOT_9)
		{
			int si = which - IDC_SELSLOT_0;
			CustomKeys.SelectSave[si].key       = icp->numKeys > 0 ? icp->keys[0] : 0;
			CustomKeys.SelectSave[si].modifiers = icp->numKeys > 0 ? icp->mods[0] : 0;
			for(int _i = 0; _i < MAX_EXTRA_BINDS; _i++) {
				CustomKeysExtra.SelectSave[si].extra[_i].key       = (_i+1) < icp->numKeys ? icp->keys[_i+1] : 0;
				CustomKeysExtra.SelectSave[si].extra[_i].modifiers = (_i+1) < icp->numKeys ? icp->mods[_i+1] : 0;
			}
		}

		#undef STORE_HOTKEY_MULTIBIND

		set_hotkeyinfo(hDlg, false);

		// In single mode, auto-advance to next field
		if(icp->maxKeys == 1)
			PostMessage(hDlg,WM_NEXTDLGCTL,0,0);
	}
		return true;
	case WM_COMMAND:
		switch(LOWORD(wParam))
		{
		case IDCANCEL:
			memcpy(&CustomKeys, &keys, sizeof(SCustomKeys));
			memcpy(&CustomKeysExtra, &keysExtra, sizeof(SCustomKeysExtra));
			EndDialog(hDlg,0);
			break;
		case IDOK:
			GUI.HotkeyMultiBindingMode = (SendDlgItemMessage(hDlg, IDC_BINDINGCOMBO_HK, CB_GETCURSEL, 0, 0) == 1);
			GUI.AllowMultipleHotkeyBindings = GUI.HotkeyMultiBindingMode && (IsDlgButtonChecked(hDlg, IDC_ALLOWMULTIBIND_HK) != 0);
			GUI.MasterHotkeyEnabled = (IsDlgButtonChecked(hDlg, IDC_MASTERHOTKEY_ENABLE) != 0);
			WinSaveConfigFile();
			EndDialog(hDlg,0);
			break;

		case IDC_MASTERHOTKEY_ENABLE:
			EnableWindow(GetDlgItem(hDlg, IDC_MASTERHOTKEY_BIND),
				IsDlgButtonChecked(hDlg, IDC_MASTERHOTKEY_ENABLE) != 0);
			break;

		case IDC_ALLOWMULTIBIND_HK:
			UpdateHotkeyBindingMode(hDlg);
			break;

		case IDC_BINDINGCOMBO_HK:
			if(HIWORD(wParam) == CBN_SELCHANGE)
				UpdateHotkeyBindingMode(hDlg);
			break;
		}
		return FALSE;

	}

	return FALSE;
}


template<typename IntType>
int ScanAddress(const TCHAR* str, IntType& value)
{
	int ret = 0;
	if(_totlower(*str) == TEXT('s'))
	{
		ret = _stscanf(str+1, TEXT("%x"), &value);
		value += 0x7E0000 + 0x20000;
	}
	else if(_totlower(*str) == TEXT('i'))
	{
		ret = _stscanf(str+1, TEXT("%x"), &value);
		value += 0x7E0000 + 0x30000;
	}
	else
	{
		int plus = (*str == TEXT('0') && _totlower(str[1]) == TEXT('x')) ? 2 : 0;
		ret = _stscanf(str+plus, TEXT("%x"), &value);
	}
	return ret;
}

int WinSearchCheatDatabase()
{
	std::string filename;
	int result;
	int reason = 0;

	filename = S9xGetDirectory(CHEAT_DIR);
	filename += "\\cheats.bml";
	if (!(result = S9xImportCheatsFromDatabase(filename.c_str())))
	{
		return result;
	}

	if (result < reason)
		reason = result;

	filename = S9xGetDirectory(HOME_DIR);
	filename += "\\cheats.bml";
	if (!(result = S9xImportCheatsFromDatabase(filename.c_str())))
	{
		return result;
	}

	if (result < reason)
		reason = result;

	filename = S9xGetDirectory(ROM_DIR);
	filename += "\\cheats.bml";
	if (!(result = S9xImportCheatsFromDatabase(filename.c_str())))
	{
		return result;
	}

	if (result < reason)
		reason = result;

	MessageBox(GUI.hWnd,
		reason == -1 ?
			TEXT("The database file cheats.bml was not found. It is normally installed with "
				"SuperSnes9x, but you may also place a custom copy in your configuration or cheats directory.") :
			TEXT("No matching game was found in the databases. If you are using a non-official "
				"translation or modified copy, you may be able to find and manually enter the codes."),
		reason == -1 ? _L(TEXT("Couldn't Find Cheats Database")) : _L(TEXT("No Matching Game Found")),
		MB_OK | MB_ICONEXCLAMATION);

	return reason;
}

#define ITEM_QUERY(a, b, c, d, e)  memset(&a, 0, sizeof(LV_ITEM)); \
						a.iItem= ListView_GetSelectionMark(GetDlgItem(hDlg, b)); \
						a.iSubItem=c; \
						a.mask=LVIF_TEXT; \
						a.pszText=d; \
						a.cchTextMax=e; \
						ListView_GetItem(GetDlgItem(hDlg, b), &a);

static INT_PTR CALLBACK DlgSetValue(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	static char *result_buf;
	switch (msg)
	{
	case WM_INITDIALOG:
		LocalizeDialog(hDlg);
		result_buf = (char *)lParam;
		SendDlgItemMessage(hDlg, IDC_SET_VALUE_EDIT, EM_SETLIMITTEXT, 2, 0);
		return TRUE;
	case WM_COMMAND:
		switch (LOWORD(wParam))
		{
		case IDOK:
		{
			char buf[4];
			GetDlgItemTextA(hDlg, IDC_SET_VALUE_EDIT, buf, sizeof(buf));
			// validate hex
			char *end;
			unsigned long val = strtoul(buf, &end, 16);
			if (end == buf || *end != '\0' || val > 0xFF)
			{
				MessageBox(hDlg, _L(TEXT("Please enter a valid hex byte (00-FF).")), _L(TEXT("Invalid Value")), MB_OK | MB_ICONWARNING);
				return TRUE;
			}
			sprintf(result_buf, "%02X", (unsigned)val);
			EndDialog(hDlg, IDOK);
			return TRUE;
		}
		case IDCANCEL:
			EndDialog(hDlg, IDCANCEL);
			return TRUE;
		}
		break;
	}
	return FALSE;
}

/* return a vector of all selected list items with their index in the listview
*  as first element and their lparam as second element of a pair
*/
static std::vector<std::pair<int, int>> get_all_selected_listitems(HWND lView)
{
    std::vector<std::pair<int, int>> result;
    LVITEM lvitem = { 0 };
    lvitem.mask = LVIF_PARAM;
    int index = ListView_GetNextItem(lView, -1, LVNI_SELECTED);
    do
    {
        lvitem.iItem = index;
        ListView_GetItem(lView, &lvitem);
        result.push_back(std::make_pair(index, (int)lvitem.lParam));
    } while ((index = ListView_GetNextItem(lView, index, LVNI_SELECTED)) != -1);

    return result;
}

static LRESULT CALLBACK CheatEditSubclassProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData)
{
	if (msg == WM_KEYDOWN && wParam == VK_RETURN)
	{
		HWND hDlg = GetParent(hWnd);
		if (IsWindowEnabled(GetDlgItem(hDlg, IDC_UPDATE_CHEAT)))
			SendMessage(hDlg, WM_COMMAND, MAKEWPARAM(IDC_UPDATE_CHEAT, 0), 0);
		return 0;
	}
	if (msg == WM_GETDLGCODE && wParam == VK_RETURN)
	{
		return DLGC_WANTMESSAGE;
	}
	if (msg == WM_CONTEXTMENU)
	{
		HWND hDlg = GetParent(hWnd);
		bool canUpdate = IsWindowEnabled(GetDlgItem(hDlg, IDC_UPDATE_CHEAT));
		HMENU hPopup = CreatePopupMenu();
		AppendMenu(hPopup, MF_STRING | (canUpdate ? 0 : MF_GRAYED), IDC_UPDATE_CHEAT, _L(TEXT("&Update")));
		AppendMenu(hPopup, MF_SEPARATOR, 0, NULL);

		DWORD selStart, selEnd;
		SendMessage(hWnd, EM_GETSEL, (WPARAM)&selStart, (LPARAM)&selEnd);
		bool hasSelection = (selStart != selEnd);
		int textLen = GetWindowTextLength(hWnd);

		AppendMenu(hPopup, MF_STRING | (hasSelection ? 0 : MF_GRAYED), WM_CUT, TEXT("Cu&t"));
		AppendMenu(hPopup, MF_STRING | (hasSelection ? 0 : MF_GRAYED), WM_COPY, _L(TEXT("&Copy")));
		AppendMenu(hPopup, MF_STRING | (IsClipboardFormatAvailable(CF_UNICODETEXT) ? 0 : MF_GRAYED), WM_PASTE, _L(TEXT("&Paste")));
		AppendMenu(hPopup, MF_SEPARATOR, 0, NULL);
		AppendMenu(hPopup, MF_STRING | (textLen > 0 ? 0 : MF_GRAYED), EM_SETSEL, _L(TEXT("Select &All")));

		POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
		if (pt.x == -1 && pt.y == -1)
		{
			RECT rc;
			GetWindowRect(hWnd, &rc);
			pt.x = rc.left; pt.y = rc.top;
		}
		int cmd = TrackPopupMenu(hPopup, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD, pt.x, pt.y, 0, hWnd, NULL);
		DestroyMenu(hPopup);
		if (cmd == IDC_UPDATE_CHEAT)
			SendMessage(hDlg, WM_COMMAND, MAKEWPARAM(IDC_UPDATE_CHEAT, 0), 0);
		else if (cmd == WM_CUT)
			SendMessage(hWnd, WM_CUT, 0, 0);
		else if (cmd == WM_COPY)
			SendMessage(hWnd, WM_COPY, 0, 0);
		else if (cmd == WM_PASTE)
			SendMessage(hWnd, WM_PASTE, 0, 0);
		else if (cmd == EM_SETSEL)
			SendMessage(hWnd, EM_SETSEL, 0, -1);
		return 0;
	}
	return DefSubclassProc(hWnd, msg, wParam, lParam);
}

// Warn when a GB Game Genie code's verify byte doesn't match the loaded ROM.
static void CheatWarnROMMismatch(HWND hDlg, const std::string &code)
{
	uint32 addr;
	uint8 expected, found;
	if (!S9xGBGameGenieMismatch(code, addr, expected, found))
		return;

	TCHAR warn[640];
	_sntprintf_s(warn, _countof(warn), _TRUNCATE,
	          _L(TEXT("This Game Genie code doesn't match the loaded ROM:\nit expects byte %02X at %04X, but this ROM has %02X.\n\nThe code was made for a different revision of the game and\nwill have no effect here. It may work on another dump.")),
	          expected, addr, found);
	MessageBox(hDlg, warn, _L(TEXT("Cheat doesn't match this ROM")), MB_OK | MB_ICONWARNING);
}

INT_PTR CALLBACK DlgCheater(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	static bool internal_change;
	static bool populating_list;
	static int  sel_idx = -1;

	enum { CHEAT_AR = 1, CHEAT_AB = 2, CHEAT_EW = 4, CHEAT_EH = 8 };
	struct CheatCtrlAnchor { int id; int flags; RECT orig; };
	static int cheat_initial_w = 0, cheat_initial_h = 0;
	static CheatCtrlAnchor cheat_anchors[] = {
		{ IDC_CHEAT_LIST,              CHEAT_EW | CHEAT_EH, {0} },
		{ IDC_ADD_CHEAT,               CHEAT_AR,            {0} },
		{ IDC_UPDATE_CHEAT,            CHEAT_AR,            {0} },
		{ IDC_CLEAR_CHEATS,            CHEAT_AR,            {0} },
		{ IDC_DELETE_CHEAT,            CHEAT_AR,            {0} },
		{ IDC_DELETE_ALL,              CHEAT_AR,            {0} },
		{ IDC_SEARCH_DB,               CHEAT_AR,            {0} },
		{ IDC_BUTTON_EDIT_CHEATGROUP,  CHEAT_AR | CHEAT_AB, {0} },
		{ IDC_LABEL_CHEAT_CODE,        CHEAT_AB,            {0} },
		{ IDC_LABEL_CHEAT_DESCRIPTION, CHEAT_AB,            {0} },
		{ IDC_CHEAT_CODE,              CHEAT_AB | CHEAT_EW, {0} },
		{ IDC_CHEAT_DESCRIPTION,       CHEAT_AB | CHEAT_EW, {0} },
		{ IDOK,                        CHEAT_AR | CHEAT_AB, {0} },
		{ IDCANCEL,                    CHEAT_AR | CHEAT_AB, {0} },
	};

	switch(msg)
	{
	case WM_INITDIALOG:
		LocalizeDialog(hDlg);
		AttachControlTips(hDlg, IDD_CHEATER);
			WinRefreshDisplay();

			ListView_SetExtendedListViewStyle(GetDlgItem(hDlg, IDC_CHEAT_LIST), LVS_EX_FULLROWSELECT|LVS_EX_CHECKBOXES);

			SendDlgItemMessage(hDlg, IDC_CHEAT_CODE, EM_LIMITTEXT, CHEAT_SIZE, 0);
			SendDlgItemMessage(hDlg, IDC_CHEAT_DESCRIPTION, EM_LIMITTEXT, CHEAT_SIZE, 0);

			SetWindowSubclass(GetDlgItem(hDlg, IDC_CHEAT_CODE), CheatEditSubclassProc, 0, 0);
			SetWindowSubclass(GetDlgItem(hDlg, IDC_CHEAT_DESCRIPTION), CheatEditSubclassProc, 0, 0);

			LVCOLUMN col;
			TCHAR temp[32];
			lstrcpy(temp, SEARCH_COLUMN_CODE);
			memset(&col, 0, sizeof(LVCOLUMN));
			col.mask=LVCF_FMT|LVCF_ORDER|LVCF_TEXT|LVCF_WIDTH;
			col.fmt=LVCFMT_LEFT;
			col.iOrder=0;
			col.cx=100;
			col.pszText=temp;

			ListView_InsertColumn(GetDlgItem(hDlg,IDC_CHEAT_LIST),    0,   &col);

			lstrcpy(temp,SEARCH_COLUMN_DESCRIPTION);
			memset(&col, 0, sizeof(LVCOLUMN));
			col.mask=LVCF_FMT|LVCF_ORDER|LVCF_TEXT|LVCF_WIDTH|LVCF_SUBITEM;
			col.fmt=LVCFMT_LEFT;
			col.iOrder=2;
			col.cx=300;
			col.pszText=temp;
			col.iSubItem=2;

			ListView_InsertColumn(GetDlgItem(hDlg,IDC_CHEAT_LIST),    1,   &col);

			populating_list = true;
			for(uint32 counter =0; counter < Cheat.group.size(); counter++)
			{
				std::string code_string;
				int curr_idx = -1;
				code_string = S9xCheatGroupToText(counter);
				Utf8ToWide wstring(code_string.c_str());

				LVITEM lvi;
				memset(&lvi, 0, sizeof(LVITEM));
				lvi.mask = LVIF_TEXT | LVIF_PARAM;
				lvi.cchTextMax = CHEAT_SIZE;
				lvi.pszText = wstring;
				lvi.lParam = counter; // lParam == row == Cheat.group index
				lvi.iItem = counter;
				curr_idx = ListView_InsertItem(GetDlgItem(hDlg,IDC_CHEAT_LIST), &lvi);

				Utf8ToWide wstring_name(Cheat.group[counter].name.c_str());
				memset(&lvi, 0, sizeof(LVITEM));
				lvi.iItem = curr_idx;
				lvi.iSubItem = 1;
				lvi.mask = LVIF_TEXT;
				lvi.cchTextMax = CHEAT_SIZE;
				lvi.pszText = wstring_name;
				SendDlgItemMessage(hDlg,IDC_CHEAT_LIST, LVM_SETITEM, 0, (LPARAM)&lvi);

				ListView_SetCheckState(GetDlgItem(hDlg,IDC_CHEAT_LIST), curr_idx, Cheat.group[counter].enabled);

			}
			populating_list = false;

			{
				RECT cr;
				GetClientRect(hDlg, &cr);
				cheat_initial_w = cr.right;
				cheat_initial_h = cr.bottom;
				for (size_t i = 0; i < sizeof(cheat_anchors)/sizeof(cheat_anchors[0]); i++) {
					HWND ctrl = GetDlgItem(hDlg, cheat_anchors[i].id);
					if (!ctrl) continue;
					GetWindowRect(ctrl, &cheat_anchors[i].orig);
					MapWindowPoints(NULL, hDlg, (POINT*)&cheat_anchors[i].orig, 2);
				}

				HWND lv = GetDlgItem(hDlg, IDC_CHEAT_LIST);
				RECT lvc;
				GetClientRect(lv, &lvc);
				int code_w = ListView_GetColumnWidth(lv, 0);
				int desc_w = lvc.right - code_w;
				if (desc_w > 50)
					ListView_SetColumnWidth(lv, 1, desc_w);
			}
		return true;
	case WM_SIZE:
		if (cheat_initial_w > 0 && cheat_initial_h > 0)
		{
			int new_w = LOWORD(lParam);
			int new_h = HIWORD(lParam);
			int dw = new_w - cheat_initial_w;
			int dh = new_h - cheat_initial_h;
			const int n = sizeof(cheat_anchors)/sizeof(cheat_anchors[0]);
			HDWP hdwp = BeginDeferWindowPos(n);
			for (int i = 0; i < n; i++) {
				HWND ctrl = GetDlgItem(hDlg, cheat_anchors[i].id);
				if (!ctrl) continue;
				int x = cheat_anchors[i].orig.left;
				int y = cheat_anchors[i].orig.top;
				int w = cheat_anchors[i].orig.right - cheat_anchors[i].orig.left;
				int h = cheat_anchors[i].orig.bottom - cheat_anchors[i].orig.top;
				int f = cheat_anchors[i].flags;
				if (f & CHEAT_AR) x += dw;
				if (f & CHEAT_AB) y += dh;
				if (f & CHEAT_EW) w += dw;
				if (f & CHEAT_EH) h += dh;
				hdwp = DeferWindowPos(hdwp, ctrl, NULL, x, y, w, h,
					SWP_NOZORDER | SWP_NOACTIVATE);
			}
			EndDeferWindowPos(hdwp);

			HWND lv = GetDlgItem(hDlg, IDC_CHEAT_LIST);
			RECT lvc;
			GetClientRect(lv, &lvc);
			int code_w = ListView_GetColumnWidth(lv, 0);
			int desc_w = lvc.right - code_w;
			if (desc_w > 50)
				ListView_SetColumnWidth(lv, 1, desc_w);
		}
		return TRUE;
	case WM_GETMINMAXINFO:
		if (cheat_initial_w > 0 && cheat_initial_h > 0)
		{
			MINMAXINFO* mmi = (MINMAXINFO*)lParam;
			RECT cr, wr;
			GetClientRect(hDlg, &cr);
			GetWindowRect(hDlg, &wr);
			int nc_w = (wr.right - wr.left) - cr.right;
			int nc_h = (wr.bottom - wr.top) - cr.bottom;
			mmi->ptMinTrackSize.x = cheat_initial_w + nc_w;
			mmi->ptMinTrackSize.y = cheat_initial_h + nc_h;
			return TRUE;
		}
		return FALSE;
	case WM_PAINT:
		{
		PAINTSTRUCT ps;
		BeginPaint (hDlg, &ps);

		EndPaint (hDlg, &ps);
		}
		return true;
	case WM_NOTIFY:
		{
			switch(LOWORD(wParam))
			{
            case IDC_CHEAT_LIST:
            {
                // react only to item changes (we are interested in selection or checkbox)
                if (((LPNMHDR)lParam)->code == LVN_KEYDOWN)
                {
                    NMLVKEYDOWN* key_notify = (NMLVKEYDOWN*)lParam;
                    if (key_notify->wVKey == VK_DELETE && ListView_GetSelectedCount(GetDlgItem(hDlg, IDC_CHEAT_LIST)) > 0)
                    {
                        SendMessage(hDlg, WM_COMMAND, MAKEWPARAM(IDC_C_DELETE_CHEAT, 0), 0);
                        return TRUE;
                    }
                    if (key_notify->wVKey == 'A' && GetKeyState(VK_CONTROL) < 0)
                    {
                        ListView_SetItemState(GetDlgItem(hDlg, IDC_CHEAT_LIST), -1, LVIS_SELECTED, LVIS_SELECTED);
                        return TRUE;
                    }
                }
                if (((LPNMHDR)lParam)->code == LVN_ITEMCHANGED)
                {
                    NMLISTVIEW* listview_notify = (NMLISTVIEW*)lParam;
                    if (listview_notify->uChanged & LVIF_STATE)
                    {
                        HWND lView = GetDlgItem(hDlg, IDC_CHEAT_LIST);
                        int sel_count = ListView_GetSelectedCount(lView);

                        // checkbox toggle - apply enable/disable to core immediately
                        UINT oldImg = listview_notify->uOldState & LVIS_STATEIMAGEMASK;
                        UINT newImg = listview_notify->uNewState & LVIS_STATEIMAGEMASK;
                        if (!populating_list && oldImg != 0 && newImg != 0 && oldImg != newImg)
                        {
                            int core_idx = (int)listview_notify->lParam;
                            if (core_idx >= 0 && core_idx < (int)Cheat.group.size())
                            {
                                if (newImg == INDEXTOSTATEIMAGEMASK(2))
                                    S9xEnableCheatGroup(core_idx);
                                else
                                    S9xDisableCheatGroup(core_idx);
                            }
                        }

                        // selection change, update button states and selection tracking variable
                        if ((listview_notify->uOldState & LVIS_SELECTED) != (listview_notify->uNewState & LVIS_SELECTED))
                        {
                            if (0 == sel_count)
                            {
                                EnableWindow(GetDlgItem(hDlg, IDC_DELETE_CHEAT), false);
                                EnableWindow(GetDlgItem(hDlg, IDC_UPDATE_CHEAT), false);
                                sel_idx = -1;
                            }
                            else
                            {
                                EnableWindow(GetDlgItem(hDlg, IDC_DELETE_CHEAT), true);
                                if ((listview_notify->uNewState & LVIS_SELECTED))
                                {
                                    //change
                                    sel_idx = listview_notify->iItem;
                                    internal_change = true; // do not enable update button

                                    std::vector<wchar_t> buf(CHEAT_SIZE);

                                    // we can't use the ITEM_QUERY macro, since the selection mark is not yet updated,
                                    // and we also already know which id the newly selected item has
                                    auto item_query = [&](int sel_id, int sub_id)
                                        {
                                            LV_ITEM lvi;
                                            memset(&lvi, 0, sizeof(LV_ITEM));
                                            lvi.iItem = sel_id;
                                            lvi.iSubItem = sub_id;
                                            lvi.mask = LVIF_TEXT;
                                            lvi.pszText = buf.data();
                                            lvi.cchTextMax = buf.size();
                                            ListView_GetItem(GetDlgItem(hDlg, IDC_CHEAT_LIST), &lvi);
                                            return std::wstring(lvi.pszText);
                                        };

                                    /* Code */
                                    SetDlgItemText(hDlg, IDC_CHEAT_CODE, item_query(sel_idx, 0).c_str());

                                    /* Description */
                                    SetDlgItemText(hDlg, IDC_CHEAT_DESCRIPTION, item_query(sel_idx, 1).c_str());

                                    internal_change = false;
                                }
                            }
                        }

                        // multi-select and change of checkbox state - set same state to all selected items
                        if (sel_count > 1 && (listview_notify->uOldState & LVIS_STATEIMAGEMASK) != (listview_notify->uNewState & LVIS_STATEIMAGEMASK))
                        {
                            auto selected_items = get_all_selected_listitems(lView);
                            for (const auto &item : selected_items)
                            {
                                ListView_SetItemState(lView, item.first, listview_notify->uNewState, LVIS_STATEIMAGEMASK);
                            }
                        }

                        return true;
                    }
                }
            }
			default: return false;
			}
		}
	case WM_CONTEXTMENU:
		if ((HWND)wParam == GetDlgItem(hDlg, IDC_CHEAT_LIST))
		{
			HWND lView = GetDlgItem(hDlg, IDC_CHEAT_LIST);
			int selCount = ListView_GetSelectedCount(lView);
			HMENU hPopup = CreatePopupMenu();
			AppendMenu(hPopup, MF_STRING | (selCount > 0 ? 0 : MF_GRAYED), IDC_C_TOGGLE_CHEAT,
				selCount > 1 ? _L(TEXT("&Toggle Selected Cheats")) : _L(TEXT("&Toggle Selected Cheat")));
			AppendMenu(hPopup, MF_STRING | (selCount > 0 ? 0 : MF_GRAYED), IDC_C_DELETE_CHEAT,
				selCount > 1 ? _L(TEXT("&Delete Selected Cheats")) : _L(TEXT("&Delete Selected Cheat")));
			AppendMenu(hPopup, MF_SEPARATOR, 0, NULL);
			AppendMenu(hPopup, MF_STRING | (selCount > 0 ? 0 : MF_GRAYED), IDC_C_SET_VALUE, _L(TEXT("Set &Value...")));
			POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
			if (pt.x == -1 && pt.y == -1)
			{
				RECT rc;
				GetWindowRect(lView, &rc);
				pt.x = rc.left; pt.y = rc.top;
			}
			int cmd = TrackPopupMenu(hPopup, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD, pt.x, pt.y, 0, hDlg, NULL);
			DestroyMenu(hPopup);
			if (cmd)
				SendMessage(hDlg, WM_COMMAND, MAKEWPARAM(cmd, 0), 0);
			return TRUE;
		}
		return false;
	case WM_CHEATS_ADDED:
		{
			HWND lView = GetDlgItem(hDlg, IDC_CHEAT_LIST);
			int list_count = ListView_GetItemCount(lView);
			populating_list = true;
			for (uint32 i = list_count; i < Cheat.group.size(); i++)
			{
				std::string code_string = S9xCheatGroupToText(i);
				Utf8ToWide wstring(code_string.c_str());

				LVITEM lvi;
				memset(&lvi, 0, sizeof(LVITEM));
				lvi.mask = LVIF_TEXT | LVIF_PARAM;
				lvi.cchTextMax = CHEAT_SIZE;
				lvi.pszText = wstring;
				lvi.lParam = i;
				lvi.iItem = list_count;
				int curr_idx = ListView_InsertItem(lView, &lvi);
				list_count++;

				Utf8ToWide wstring_name(Cheat.group[i].name.c_str());
				memset(&lvi, 0, sizeof(LVITEM));
				lvi.iItem = curr_idx;
				lvi.iSubItem = 1;
				lvi.mask = LVIF_TEXT;
				lvi.cchTextMax = CHEAT_SIZE;
				lvi.pszText = wstring_name;
				SendDlgItemMessage(hDlg, IDC_CHEAT_LIST, LVM_SETITEM, 0, (LPARAM)&lvi);

				ListView_SetCheckState(lView, curr_idx, Cheat.group[i].enabled);
			}
			populating_list = false;
		}
		return true;
	case WM_COMMAND:
		{
			switch(LOWORD(wParam))
			{
			case IDC_C_TOGGLE_CHEAT:
				{
					HWND lView = GetDlgItem(hDlg, IDC_CHEAT_LIST);
					auto selected_items = get_all_selected_listitems(lView);
					// deselect all before toggling to prevent multi-select checkbox sync
					ListView_SetItemState(lView, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
					for (const auto &item : selected_items)
					{
						BOOL checked = ListView_GetCheckState(lView, item.first);
						ListView_SetCheckState(lView, item.first, !checked);
					}
					sel_idx = -1;
					internal_change = true;
					SetDlgItemText(hDlg, IDC_CHEAT_CODE, TEXT(""));
					SetDlgItemText(hDlg, IDC_CHEAT_DESCRIPTION, TEXT(""));
					internal_change = false;
					EnableWindow(GetDlgItem(hDlg, IDC_DELETE_CHEAT), false);
					EnableWindow(GetDlgItem(hDlg, IDC_UPDATE_CHEAT), false);
				}
				break;
			case IDC_C_DELETE_CHEAT:
				{
					HWND lView = GetDlgItem(hDlg, IDC_CHEAT_LIST);
					auto deleted_items = get_all_selected_listitems(lView);
					// reverse so we delete from highest core index down, keeping lower indices stable
					std::reverse(deleted_items.begin(), deleted_items.end());
					for (const auto &item : deleted_items)
					{
						if (item.second >= 0)
							S9xDeleteCheatGroup(item.second);
						ListView_DeleteItem(lView, item.first);
					}
					int total = ListView_GetItemCount(lView);
					for (int i = 0; i < total; i++) {
						LVITEM lvi = {};
						lvi.mask = LVIF_PARAM;
						lvi.iItem = i;
						lvi.lParam = i;
						ListView_SetItem(lView, &lvi);
					}
					sel_idx = -1;
					internal_change = true;
					SetDlgItemText(hDlg, IDC_CHEAT_CODE, TEXT(""));
					SetDlgItemText(hDlg, IDC_CHEAT_DESCRIPTION, TEXT(""));
					internal_change = false;
					EnableWindow(GetDlgItem(hDlg, IDC_DELETE_CHEAT), false);
					EnableWindow(GetDlgItem(hDlg, IDC_UPDATE_CHEAT), false);
				}
				break;
			case IDC_C_SET_VALUE:
				{
					char new_val[4] = {};
					if (DialogBoxParam(g_hInst, MAKEINTRESOURCE(IDD_SET_VALUE), hDlg, DlgSetValue, (LPARAM)new_val) == IDOK)
					{
						HWND lView = GetDlgItem(hDlg, IDC_CHEAT_LIST);
						auto selected_items = get_all_selected_listitems(lView);
						for (const auto &item : selected_items)
						{
							char code[CHEAT_SIZE];
							LVITEMA lvia = {};
							lvia.mask = LVIF_TEXT;
							lvia.iItem = item.first;
							lvia.pszText = code;
							lvia.cchTextMax = CHEAT_SIZE;
							SendDlgItemMessageA(hDlg, IDC_CHEAT_LIST, LVM_GETITEMA, 0, (LPARAM)&lvia);

							// replace value byte in each entry: XXXX:YY or XXXX?CC:YY —
							// the value always follows the last ':' or '='.
							std::string result;
							char *ctx = NULL;
							char *token = strtok_s(code, "+", &ctx);
							while (token)
							{
								if (!result.empty())
									result += "+";
								std::string entry(token);
								size_t sep = entry.find_last_of(":=");
								if (sep != std::string::npos)
									entry = entry.substr(0, sep + 1) + new_val;
								result += entry;
								token = strtok_s(NULL, "+", &ctx);
							}

							std::string validated = S9xCheatValidate(result);
							if (!validated.empty())
							{
								Utf8ToWide wcode(validated.c_str());
								LVITEM lvi = {};
								lvi.mask = LVIF_TEXT;
								lvi.iItem = item.first;
								lvi.pszText = wcode;
								lvi.cchTextMax = CHEAT_SIZE;
								ListView_SetItem(lView, &lvi);

								if (item.second >= 0)
								{
									char descBuf[CHEAT_SIZE] = {};
									LVITEMA descLvi = {};
									descLvi.mask = LVIF_TEXT;
									descLvi.iItem = item.first;
									descLvi.iSubItem = 1;
									descLvi.pszText = descBuf;
									descLvi.cchTextMax = CHEAT_SIZE;
									SendDlgItemMessageA(hDlg, IDC_CHEAT_LIST, LVM_GETITEMA, 0, (LPARAM)&descLvi);
									S9xModifyCheatGroup(item.second, std::string(descBuf), validated);
								}
							}
						}
						// refresh edit fields if a single item is selected
						if (sel_idx >= 0)
						{
							char code[CHEAT_SIZE];
							LVITEMA lvia = {};
							lvia.mask = LVIF_TEXT;
							lvia.iItem = sel_idx;
							lvia.pszText = code;
							lvia.cchTextMax = CHEAT_SIZE;
							SendDlgItemMessageA(hDlg, IDC_CHEAT_LIST, LVM_GETITEMA, 0, (LPARAM)&lvia);
							internal_change = true;
							SetDlgItemTextA(hDlg, IDC_CHEAT_CODE, code);
							internal_change = false;
						}
					}
				}
				break;
			case IDC_CHEAT_DESCRIPTION:
				{
					switch(HIWORD(wParam))
					{
					case EN_CHANGE:

						if(internal_change)
						{
							return false;
						}
						if(sel_idx == -1)
							return true;

						EnableWindow(GetDlgItem(hDlg, IDC_UPDATE_CHEAT), true);
						return true;
					}
					break;

				}
			case IDC_ADD_CHEAT:
				{
					std::string temp = WideToUtf8(GetDlgItemTextWstring(hDlg, IDC_CHEAT_CODE).c_str());
					std::wstring tempDesc = GetDlgItemTextWstring(hDlg, IDC_CHEAT_DESCRIPTION);

					std::string valid_cheat = S9xCheatValidate(temp);

					if(!valid_cheat.empty())
					{
						CheatWarnROMMismatch(hDlg, temp);
						std::string descUtf8 = WideToUtf8(tempDesc.c_str());
						int core_idx = S9xAddCheatGroup(descUtf8, valid_cheat);
						if (core_idx < 0)
							break;

						Utf8ToWide wstring(valid_cheat.c_str());

						int curr_idx = -1;
						populating_list = true;

						LVITEM lvi;
						memset(&lvi, 0, sizeof(LVITEM));
						lvi.mask = LVIF_TEXT | LVIF_PARAM;
						lvi.pszText = wstring;
						lvi.iItem = ListView_GetItemCount(GetDlgItem(hDlg,IDC_CHEAT_LIST));
						lvi.lParam = core_idx;
						curr_idx = ListView_InsertItem(GetDlgItem(hDlg,IDC_CHEAT_LIST), &lvi);

						SetDlgItemText(hDlg, IDC_CHEAT_CODE, wstring);

						memset(&lvi, 0, sizeof(LVITEM));
						lvi.iItem = curr_idx;
						lvi.iSubItem = 1;
						lvi.mask = LVIF_TEXT;
						lvi.pszText = tempDesc.data();
						lvi.cchTextMax = CHEAT_SIZE;
						ListView_SetItem(GetDlgItem(hDlg, IDC_CHEAT_LIST), &lvi);
						ListView_SetCheckState(GetDlgItem(hDlg, IDC_CHEAT_LIST), curr_idx, FALSE);
						populating_list = false;

						// unselect all items, select new item and make sure it is visible
						ListView_SetItemState(GetDlgItem(hDlg, IDC_CHEAT_LIST), -1, 0, LVIS_FOCUSED | LVIS_SELECTED);
						ListView_SetItemState(GetDlgItem(hDlg, IDC_CHEAT_LIST), curr_idx, LVIS_FOCUSED | LVIS_SELECTED, LVIS_FOCUSED | LVIS_SELECTED);
						ListView_EnsureVisible(GetDlgItem(hDlg, IDC_CHEAT_LIST), curr_idx, FALSE);
					}
				}
				break;
			case IDC_UPDATE_CHEAT:
				{
					std::wstring code = GetDlgItemTextWstring(hDlg, IDC_CHEAT_CODE);
                    std::string codeUtf8 = WideToUtf8(code.c_str());

					std::string valid_cheat = S9xCheatValidate(codeUtf8);

					if(!valid_cheat.empty())
					{
						CheatWarnROMMismatch(hDlg, codeUtf8);
						LVITEM lvi;

						memset(&lvi, 0, sizeof(LVITEM));
						lvi.mask = LVIF_PARAM;
						lvi.iItem = sel_idx;
						ListView_GetItem(GetDlgItem(hDlg, IDC_CHEAT_LIST), &lvi);
						int core_idx = (int)lvi.lParam;

                        auto desc = GetDlgItemTextWstring(hDlg, IDC_CHEAT_DESCRIPTION);
						std::string descUtf8 = WideToUtf8(desc.c_str());

						if (core_idx >= 0 && core_idx < (int)Cheat.group.size())
							S9xModifyCheatGroup(core_idx, descUtf8, valid_cheat);

						memset(&lvi, 0, sizeof(LVITEM));
						lvi.mask=LVIF_TEXT;
						lvi.pszText=code.data();
						lvi.iItem=sel_idx;
						lvi.cchTextMax = CHEAT_SIZE;
						ListView_SetItem(GetDlgItem(hDlg,IDC_CHEAT_LIST), &lvi);

						memset(&lvi, 0, sizeof(LVITEM));
						lvi.iItem=sel_idx;
						lvi.iSubItem = 1;
						lvi.mask=LVIF_TEXT;
						lvi.pszText= desc.data();
						lvi.cchTextMax = CHEAT_SIZE;
						SendDlgItemMessage(hDlg,IDC_CHEAT_LIST, LVM_SETITEM, 0, (LPARAM)&lvi);

						// update done, disable update button
						EnableWindow(GetDlgItem(hDlg, IDC_UPDATE_CHEAT), false);
					}
				}

				break;
			case IDC_DELETE_CHEAT:
				{
                    // save index, deleting item removes selection
                    int old_sel = sel_idx;
                    HWND lView = GetDlgItem(hDlg, IDC_CHEAT_LIST);
                    auto deleted_items = get_all_selected_listitems(lView);

                    // reverse so we delete from highest core index down, keeping lower indices stable
                    std::reverse(deleted_items.begin(), deleted_items.end());
                    for (const auto &item : deleted_items)
                    {
                        if(item.second >= 0)
                            S9xDeleteCheatGroup(item.second);
                        ListView_DeleteItem(lView, item.first);
                    }

					int count = ListView_GetItemCount(lView);
					for (int i = 0; i < count; i++) {
						LVITEM lvi = {};
						lvi.mask = LVIF_PARAM;
						lvi.iItem = i;
						lvi.lParam = i;
						ListView_SetItem(lView, &lvi);
					}
					if (count > 0)
					{
						if (old_sel >= count)
							old_sel = count - 1;
						ListView_SetItemState(lView, old_sel, LVIS_FOCUSED | LVIS_SELECTED, LVIS_FOCUSED | LVIS_SELECTED);
					}
					else
					{
						sel_idx = -1;
						internal_change = true;
						SetDlgItemText(hDlg, IDC_CHEAT_CODE, TEXT(""));
						SetDlgItemText(hDlg, IDC_CHEAT_DESCRIPTION, TEXT(""));
						internal_change = false;
						EnableWindow(GetDlgItem(hDlg, IDC_DELETE_CHEAT), false);
						EnableWindow(GetDlgItem(hDlg, IDC_UPDATE_CHEAT), false);
					}
				}

				break;
			case IDC_DELETE_ALL:
				if (MessageBox(hDlg,
					_L(TEXT("This will remove all cheats for this game.")),
					_L(TEXT("Remove all")),
					MB_OKCANCEL | MB_ICONWARNING) != IDOK)
				{
					break;
				}
				ListView_DeleteAllItems(GetDlgItem(hDlg, IDC_CHEAT_LIST));
				S9xDeleteCheats();
			case IDC_CLEAR_CHEATS:
				internal_change = true;
				SetDlgItemText(hDlg,IDC_CHEAT_CODE,TEXT(""));
				SetDlgItemText(hDlg,IDC_CHEAT_DESCRIPTION,TEXT(""));
				internal_change = false;
				ListView_SetItemState(GetDlgItem(hDlg, IDC_CHEAT_LIST),sel_idx, 0, LVIS_SELECTED|LVIS_FOCUSED);
				ListView_SetSelectionMark(GetDlgItem(hDlg, IDC_CHEAT_LIST), -1);
				sel_idx=-1;
				break;
			case IDC_SEARCH_DB:
				if (MessageBox(hDlg,
					_L(TEXT("This will apply current changes from the cheat dialog, try to import cheats from the cheat database, then reopen the dialog.")),
					_L(TEXT("Search Database")),
					MB_OKCANCEL | MB_ICONINFORMATION) == IDOK)
				{
					PostMessage(hDlg, WM_COMMAND, MAKEWPARAM(IDOK, NC_SEARCHDB), (LPARAM)GetDlgItem(hDlg, IDOK));
				}
				break;
			case IDC_CHEAT_CODE:
				{
					uint32 j, k;
					long index;
					char buffer[15];
					char buffer2[15];
					POINT point;
					switch(HIWORD(wParam))
					{
					case EN_CHANGE:
						if (internal_change)
						{
							return true;
						}
                        std::string temp = WideToUtf8(GetDlgItemTextWstring(hDlg, IDC_CHEAT_CODE).c_str());

						if (temp[0] && (!S9xCheatValidate(temp).empty()))
						{
							if (sel_idx != -1)
								EnableWindow(GetDlgItem(hDlg, IDC_UPDATE_CHEAT), true);
							else
								EnableWindow(GetDlgItem(hDlg, IDC_UPDATE_CHEAT), false);
							EnableWindow(GetDlgItem(hDlg, IDC_ADD_CHEAT), true);
						}
						else
						{
							EnableWindow(GetDlgItem(hDlg, IDC_ADD_CHEAT), false);
							EnableWindow(GetDlgItem(hDlg, IDC_UPDATE_CHEAT), false);
						}

						break;
					}
					break;
				}
			case IDC_BUTTON_EDIT_CHEATGROUP:
				{
                    std::wstring editText = GetDlgItemTextWstring(hDlg, IDC_CHEAT_CODE);
					CCheatGroupDialog dialog(editText);
					if (dialog.DoModal(hDlg) == IDOK)
					{
						std::wstring newEditText = dialog.GetCheatCodes();
                        SetDlgItemText(hDlg, IDC_CHEAT_CODE, newEditText.c_str());
					}
				}
				break;
			case IDOK:
				if (HIWORD(wParam) == NC_SEARCHDB)
				{
					DestroyWindow(hDlg);
					WinSearchCheatDatabase();
					WinShowCheatEditorDialog();
				}
				else
				{
					DestroyWindow(hDlg);
				}
				return true;
			case IDCANCEL:
				SendMessage(hDlg, WM_COMMAND, MAKEWPARAM(IDOK, 0), 0);
				return true;
			default:
				return false;
			}
		}
		return false;
	case WM_DESTROY:
		S9xSaveCheatFile(S9xGetFilename(".cht", CHEAT_DIR));
		cheatEditorHWND = NULL;
		return true;

	default: return false;
	}
}


static void FormatNumber(int n, TCHAR *out, int outSize)
{
	TCHAR raw[32];
	_stprintf(raw, TEXT("%d"), n);
	int len = lstrlen(raw);
	int commas = (len - 1) / 3;
	int pos = 0, src = 0;
	int firstGroup = len % 3;
	if (firstGroup == 0) firstGroup = 3;
	for (int i = 0; i < firstGroup && pos < outSize - 1; i++)
		out[pos++] = raw[src++];
	while (src < len && pos < outSize - 2)
	{
		out[pos++] = TEXT(',');
		for (int i = 0; i < 3 && src < len && pos < outSize - 1; i++)
			out[pos++] = raw[src++];
	}
	out[pos] = TEXT('\0');
}

#define TEST_BIT(a,v) \
((a)[(v) >> 5] & (1 << ((v) & 31)))

static std::vector<int> cheatSearchAddrs;
static int cheatSortColumn = -1;
static bool cheatSortAscending = true;
static std::set<int> cheatMaskedAddrs;

static void FormatCheatSearchAddress(int addr, TCHAR *buf)
{
	if (Cheat.gb_mode)
	{
		_stprintf(buf, TEXT("%04X"), S9xCheatFlatToAddress(addr));
		return;
	}
	if (addr < 0x20000)
		_stprintf(buf, TEXT("%06X"), addr + 0x7E0000);
	else if (addr < 0x30000)
		_stprintf(buf, TEXT("s%05X"), addr - 0x20000);
	else
		_stprintf(buf, TEXT("i%05X"), addr - 0x30000);
}

static inline int CheatCount(int byteSub)
{
	int a, b=0;
//	for(a=0;a<0x32000-byteSub;a++)
	for(a=0;a<0x30000-byteSub;a++) // hide IRAM from cheat dialog (it seems not to be searhed correctly)
	{
		if(TEST_BIT(Cheat.ALL_BITS, a))
			b++;
	}
	return b;
}

static int CheatGetValue(int addr, int byteSz, const uint8 *ram, const uint8 *sram, const uint8 *iram)
{
	int q = 0;
	for (int r = 0; r <= byteSz; r++)
	{
		if (addr < 0x20000)
			q += ram[addr + r] << (8 * r);
		else if (addr < 0x30000)
			q += sram[(addr - 0x20000) + r] << (8 * r);
		else
			q += iram[(addr - 0x30000) + r] << (8 * r);
	}
	return q;
}

static bool CheatAddrLive(int addr, int byteSz)
{
	if (addr < 0x20000)
		return Cheat.RAM && addr + byteSz < (int)Cheat.ram_size;
	if (addr < 0x30000)
		return Cheat.SRAM && (addr - 0x20000) + byteSz < (int)Cheat.sram_size;
	return Cheat.IRAM && (addr - 0x30000) + byteSz < (int)Cheat.iram_size;
}

// Curr. Value: the game's, or with live values off the last search's.
static int CheatCurrValue(int addr, int byteSz)
{
	if (!cheatLiveValues)
		return CheatGetValue(addr, byteSz, Cheat.CWRAM, Cheat.CSRAM, Cheat.CIRAM);
	return CheatAddrLive(addr, byteSz) ? CheatGetValue(addr, byteSz, Cheat.RAM, Cheat.SRAM, Cheat.IRAM) : 0;
}

// Prev. Value: what the last search compared against, else (none kept there) the base.
static int CheatPrevValue(int addr, int byteSz)
{
	const int region = addr < 0x20000 ? 0 : addr < 0x30000 ? 1 : 2;
	const int offset = addr - (region == 0 ? 0 : region == 1 ? 0x20000 : 0x30000);
	if (offset + byteSz < (int)cheatPrevShown[region].size())
		return CheatGetValue(addr, byteSz, cheatPrevShown[0].data(), cheatPrevShown[1].data(), cheatPrevShown[2].data());
	return CheatGetValue(addr, byteSz, Cheat.CWRAM, Cheat.CSRAM, Cheat.CIRAM);
}

static void CheatSearchBuildIndex(int byteSub)
{
	cheatSearchAddrs.clear();
	auto scan = [byteSub](int base, int size)
	{
		for (int a = base; a < base + size - byteSub; a++)
		{
			if (TEST_BIT(Cheat.ALL_BITS, a) && cheatMaskedAddrs.find(a) == cheatMaskedAddrs.end())
				cheatSearchAddrs.push_back(a);
		}
	};
	scan(0x00000, (int)Cheat.ram_size);
	scan(0x20000, (int)Cheat.sram_size);
	if (Cheat.gb_mode)
		scan(0x30000, (int)Cheat.iram_size);
}

static std::vector<int> CheatSearchGetSelectedAddresses(HWND hLV)
{
	std::vector<int> result;
	int idx = -1;
	while ((idx = ListView_GetNextItem(hLV, idx, LVNI_SELECTED)) != -1)
	{
		if (idx >= 0 && idx < (int)cheatSearchAddrs.size())
			result.push_back(cheatSearchAddrs[idx]);
	}
	return result;
}

static void CheatSearchSortIndex(int column, bool ascending, int byteSz)
{
	std::sort(cheatSearchAddrs.begin(), cheatSearchAddrs.end(),
		[column, ascending, byteSz](int a, int b) -> bool {
			int va, vb;
			if (column == 0) {
				va = a; vb = b;
			} else if (column == 1) {
				va = CheatCurrValue(a, byteSz);
				vb = CheatCurrValue(b, byteSz);
			} else {
				va = CheatPrevValue(a, byteSz);
				vb = CheatPrevValue(b, byteSz);
			}
			return ascending ? (va < vb) : (va > vb);
		});
}


struct ICheat
{
    uint32  address;
    uint32  new_val;
    uint32  saved_val;
	int		size;
    bool8   enabled;
    bool8   saved;
    char    name [22];
	int format;
};

bool TestRange(int val_type, S9xCheatDataSize bytes,  uint32 value)
{
	if(val_type!=2)
	{
		if(bytes==S9X_8_BITS)
		{
			if(value<256)
				return true;
			else return false;
		}
		if(bytes==S9X_16_BITS)
		{
			if(value<65536)
				return true;
			else return false;
		}
		if(bytes==S9X_24_BITS)
		{
			if(value<16777216)
				return true;
			else return false;
		}
		//if it reads in, it's a valid 32-bit unsigned!
		return true;
	}
	else
	{
		if(bytes==S9X_8_BITS)
		{
			if((int32)value<128 && (int32)value >= -128)
				return true;
			else return false;
		}
		if(bytes==S9X_16_BITS)
		{
			if((int32)value<32768 && (int32)value >= -32768)
				return true;
			else return false;
		}
		if(bytes==S9X_24_BITS)
		{
			if((int32)value<8388608 && (int32)value >= -8388608)
				return true;
			else return false;
		}
		//should be handled by sscanf
		return true;
	}
}

static std::vector<int> cheatMaskedIndex; // sorted copy for virtual list indexing

static void MaskDlgRebuildIndex()
{
	cheatMaskedIndex.assign(cheatMaskedAddrs.begin(), cheatMaskedAddrs.end());
}

static void MaskDlgUpdateTitle(HWND hDlg)
{
	TCHAR title[64];
	TCHAR numBuf[32];
	FormatNumber((int)cheatMaskedIndex.size(), numBuf, 32);
	_sntprintf_s(title, _countof(title), _TRUNCATE, _L(TEXT("Masked Addresses - %s")), numBuf);
	SetWindowText(hDlg, title);
}

static void MaskDlgRefresh(HWND hDlg)
{
	MaskDlgRebuildIndex();
	ListView_SetItemCountEx(GetDlgItem(hDlg, IDC_MASK_LIST), (int)cheatMaskedIndex.size(), LVSICF_NOINVALIDATEALL);
	InvalidateRect(GetDlgItem(hDlg, IDC_MASK_LIST), NULL, TRUE);
	MaskDlgUpdateTitle(hDlg);
}

INT_PTR CALLBACK DlgCheatMask(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
	case WM_INITDIALOG:
		LocalizeDialog(hDlg);
	{
		HWND hLV = GetDlgItem(hDlg, IDC_MASK_LIST);
		ListView_SetExtendedListViewStyle(hLV, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
		LVCOLUMN col = {};
		col.mask = LVCF_FMT | LVCF_TEXT | LVCF_WIDTH;
		col.fmt = LVCFMT_LEFT;
		col.cx = 170;
		TCHAR hdr[] = TEXT("Address");
		col.pszText = hdr;
		ListView_InsertColumn(hLV, 0, &col);
		MaskDlgRefresh(hDlg);
		return TRUE;
	}
	case WM_NOTIFY:
	{
		NMHDR *nmh = (NMHDR *)lParam;
		if (nmh->idFrom == IDC_MASK_LIST && nmh->code == LVN_GETDISPINFO)
		{
			NMLVDISPINFO *nmlvdi = (NMLVDISPINFO *)lParam;
			int idx = nmlvdi->item.iItem;
			if (idx < 0 || idx >= (int)cheatMaskedIndex.size())
				return FALSE;
			if (nmlvdi->item.mask & LVIF_TEXT)
			{
				static TCHAR buf[16];
				FormatCheatSearchAddress(cheatMaskedIndex[idx], buf);
				nmlvdi->item.pszText = buf;
			}
			return TRUE;
		}
		break;
	}
	case WM_COMMAND:
		switch (LOWORD(wParam))
		{
		case IDC_MASK_ADD:
		{
			TCHAR buf[20];
			GetDlgItemText(hDlg, IDC_MASK_ADDRESS, buf, 20);
			uint32 address = 0;
			if (ScanAddress(buf, address))
			{
				int internal;
				if (Cheat.gb_mode)
					internal = S9xCheatGBToFlat(address);
				else if (address >= 0x7E0000 && address < 0x7E0000 + 0x20000)
					internal = address - 0x7E0000;
				else if (address < 0x10000)
					internal = address + 0x20000;
				else
					internal = address + 0x30000;
				if (internal >= 0)
				{
					cheatMaskedAddrs.insert(internal);
					MaskDlgRefresh(hDlg);
					SetDlgItemText(hDlg, IDC_MASK_ADDRESS, TEXT(""));
				}
			}
			return TRUE;
		}
		case IDC_MASK_CLEAR:
			cheatMaskedAddrs.clear();
			MaskDlgRefresh(hDlg);
			return TRUE;
		case IDC_MASK_REMOVE:
		{
			HWND hLV = GetDlgItem(hDlg, IDC_MASK_LIST);
			int idx = -1;
			while ((idx = ListView_GetNextItem(hLV, idx, LVNI_SELECTED)) != -1)
			{
				if (idx >= 0 && idx < (int)cheatMaskedIndex.size())
					cheatMaskedAddrs.erase(cheatMaskedIndex[idx]);
			}
			MaskDlgRefresh(hDlg);
			return TRUE;
		}
		case IDOK:
		case IDCANCEL:
			EndDialog(hDlg, 0);
			return TRUE;
		}
		break;
	case WM_CONTEXTMENU:
		if ((HWND)wParam == GetDlgItem(hDlg, IDC_MASK_LIST))
		{
			int selCount = ListView_GetSelectedCount(GetDlgItem(hDlg, IDC_MASK_LIST));
			HMENU hPopup = CreatePopupMenu();
			AppendMenu(hPopup, MF_STRING | (selCount > 0 ? 0 : MF_GRAYED), IDC_MASK_REMOVE, _L(TEXT("&Remove Selected")));
			AppendMenu(hPopup, MF_STRING, IDC_MASK_CLEAR, _L(TEXT("&Clear All")));
			POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
			if (pt.x == -1 && pt.y == -1)
			{
				RECT rc;
				GetWindowRect(GetDlgItem(hDlg, IDC_MASK_LIST), &rc);
				pt.x = rc.left; pt.y = rc.top;
			}
			TrackPopupMenu(hPopup, TPM_LEFTALIGN | TPM_TOPALIGN, pt.x, pt.y, 0, hDlg, NULL);
			DestroyMenu(hPopup);
			return TRUE;
		}
		break;
	}
	return FALSE;
}

// A watch on the game screen of `size` bytes at cheat-search address `flat`; false: all slots in use.
bool WinAddWatch (int flat, int size, int format)
{
	const unsigned int maxWatches = sizeof(watches)/sizeof(*watches);
	const uint32 address = flat + 0x7E0000;
	unsigned int i;
	for(i = 0; i < maxWatches; i++)
		if(!watches[i].on || watches[i].address == address)
			break;
	if(i >= maxWatches)
		return false;

	watches[i].on = true;
	watches[i].size = size;
	watches[i].format = format;
	watches[i].address = address;
	watches[i].buf[0] = '\0';
	if(Cheat.gb_mode)
		sprintf(watches[i].desc, "%04X", S9xCheatFlatToAddress(flat));
	else if(address < 0x7E0000 + 0x20000)
		sprintf(watches[i].desc, "%6X", address);
	else if(address < 0x7E0000 + 0x30000)
		sprintf(watches[i].desc, "s%05X", address - 0x7E0000 - 0x20000);
	else
		sprintf(watches[i].desc, "i%05X", address - 0x7E0000 - 0x30000);
	InvalidateRect (GUI.hWnd, NULL, true);
	return true;
}

// The Add Cheat dialog for `size` bytes at cheat address `address`, which hold `value` now.
void WinAddCheatDialog (HWND parent, uint32 address, int size, uint32 value)
{
	struct ICheat cht = {};
	cht.size = size;
	cht.format = 3;   // hex
	cht.address = address;
	cht.new_val = value;
	cht.saved_val = value;
	DialogBoxParam(g_hInst, MAKEINTRESOURCE(IDD_CHEAT_FROM_SEARCH), parent, DlgCheatSearchAdd, (LPARAM)&cht);
	if (cheatEditorHWND)
		SendMessage(cheatEditorHWND, WM_CHEATS_ADDED, 0, 0);
}

INT_PTR CALLBACK DlgCheatSearch(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	static S9xCheatDataSize bytes;
	static int val_type;
	static int use_entered;
	static S9xCheatComparisonType comp_type;
	switch(msg)
	{
	case WM_INITDIALOG:
		LocalizeDialog(hDlg);
		AttachControlTips(hDlg, IDD_CHEAT_SEARCH);
		{
		WinRefreshDisplay();
			if(val_type==0)
				val_type=1;
			ListView_SetExtendedListViewStyle(GetDlgItem(hDlg, IDC_ADDYS), LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);

			//defaults
			SendDlgItemMessage(hDlg, IDC_LESS_THAN, BM_SETCHECK, BST_CHECKED, 0);
			if(!use_entered)
				SendDlgItemMessage(hDlg, IDC_PREV, BM_SETCHECK, BST_CHECKED, 0);
			else if(use_entered==1)
			{
				SendDlgItemMessage(hDlg, IDC_ENTERED, BM_SETCHECK, BST_CHECKED, 0);
				EnableWindow(GetDlgItem(hDlg, IDC_VALUE_ENTER), true);
				EnableWindow(GetDlgItem(hDlg, IDC_ENTER_LABEL), true);
			}
			else if(use_entered==2)
			{
				SendDlgItemMessage(hDlg, IDC_ENTEREDADDRESS, BM_SETCHECK, BST_CHECKED, 0);
				EnableWindow(GetDlgItem(hDlg, IDC_VALUE_ENTER), true);
				EnableWindow(GetDlgItem(hDlg, IDC_ENTER_LABEL), true);
			}
			SendDlgItemMessage(hDlg, IDC_UNSIGNED, BM_SETCHECK, BST_CHECKED, 0);
			SendDlgItemMessage(hDlg, IDC_1_BYTE, BM_SETCHECK, BST_CHECKED, 0);

			if(comp_type==S9X_GREATER_THAN)
			{
				SendDlgItemMessage(hDlg, IDC_LESS_THAN, BM_SETCHECK, BST_UNCHECKED, 0);
				SendDlgItemMessage(hDlg, IDC_GREATER_THAN, BM_SETCHECK, BST_CHECKED, 0);
			}
			else if(comp_type==S9X_LESS_THAN_OR_EQUAL)
			{
				SendDlgItemMessage(hDlg, IDC_LESS_THAN, BM_SETCHECK, BST_UNCHECKED, 0);
				SendDlgItemMessage(hDlg, IDC_LESS_THAN_EQUAL, BM_SETCHECK, BST_CHECKED, 0);

			}
			else if(comp_type==S9X_GREATER_THAN_OR_EQUAL)
			{
				SendDlgItemMessage(hDlg, IDC_LESS_THAN, BM_SETCHECK, BST_UNCHECKED, 0);
				SendDlgItemMessage(hDlg, IDC_GREATER_THAN_EQUAL, BM_SETCHECK, BST_CHECKED, 0);

			}
			else if(comp_type==S9X_EQUAL)
			{
				SendDlgItemMessage(hDlg, IDC_LESS_THAN, BM_SETCHECK, BST_UNCHECKED, 0);
				SendDlgItemMessage(hDlg, IDC_EQUAL, BM_SETCHECK, BST_CHECKED, 0);

			}
			else if(comp_type==S9X_NOT_EQUAL)
			{
				SendDlgItemMessage(hDlg, IDC_LESS_THAN, BM_SETCHECK, BST_UNCHECKED, 0);
				SendDlgItemMessage(hDlg, IDC_NOT_EQUAL, BM_SETCHECK, BST_CHECKED, 0);

			}

			if(val_type==2)
			{
				SendDlgItemMessage(hDlg, IDC_UNSIGNED, BM_SETCHECK, BST_UNCHECKED, 0);
				SendDlgItemMessage(hDlg, IDC_SIGNED, BM_SETCHECK, BST_CHECKED, 0);

			}
			else if(val_type==3)
			{
				SendDlgItemMessage(hDlg, IDC_UNSIGNED, BM_SETCHECK, BST_UNCHECKED, 0);
				SendDlgItemMessage(hDlg, IDC_HEX, BM_SETCHECK, BST_CHECKED, 0);
			}

			if(bytes==S9X_16_BITS)
			{
				SendDlgItemMessage(hDlg, IDC_1_BYTE, BM_SETCHECK, BST_UNCHECKED, 0);
				SendDlgItemMessage(hDlg, IDC_2_BYTE, BM_SETCHECK, BST_CHECKED, 0);
			}
			else if(bytes==S9X_24_BITS)
			{
				SendDlgItemMessage(hDlg, IDC_1_BYTE, BM_SETCHECK, BST_UNCHECKED, 0);
				SendDlgItemMessage(hDlg, IDC_3_BYTE, BM_SETCHECK, BST_CHECKED, 0);
			}
			else if(bytes==S9X_32_BITS)
			{
				SendDlgItemMessage(hDlg, IDC_1_BYTE, BM_SETCHECK, BST_UNCHECKED, 0);
				SendDlgItemMessage(hDlg, IDC_4_BYTE, BM_SETCHECK, BST_CHECKED, 0);
			}

			LVCOLUMN col;
			TCHAR temp[32];
			lstrcpyn(temp, _L(TEXT("Address")), _countof(temp));
			memset(&col, 0, sizeof(LVCOLUMN));
			col.mask=LVCF_FMT|LVCF_ORDER|LVCF_TEXT|LVCF_WIDTH;
			col.fmt=LVCFMT_LEFT;
			col.iOrder=0;
			col.cx=70;
			col.cchTextMax=7;
			col.pszText=temp;

			ListView_InsertColumn(GetDlgItem(hDlg,IDC_ADDYS),   0,   &col);

			lstrcpyn(temp, _L(TEXT("Curr. Value")), _countof(temp));
			memset(&col, 0, sizeof(LVCOLUMN));
			col.mask=LVCF_FMT|LVCF_ORDER|LVCF_TEXT|LVCF_WIDTH|LVCF_SUBITEM;
			col.fmt=LVCFMT_LEFT;
			col.iOrder=1;
			col.cx=104;
			col.cchTextMax=3;
			col.pszText=temp;
			col.iSubItem=1;

			ListView_InsertColumn(GetDlgItem(hDlg,IDC_ADDYS),    1,   &col);

			lstrcpyn(temp, _L(TEXT("Prev. Value")), _countof(temp));
			memset(&col, 0, sizeof(LVCOLUMN));
			col.mask=LVCF_FMT|LVCF_ORDER|LVCF_TEXT|LVCF_WIDTH|LVCF_SUBITEM;
			col.fmt=LVCFMT_LEFT;
			col.iOrder=2;
			col.cx=104;
			col.cchTextMax=32;
			col.pszText=temp;
			col.iSubItem=2;

			ListView_InsertColumn(GetDlgItem(hDlg,IDC_ADDYS),    2,   &col);

			// Opened with no search yet: compare against RAM as it is now.
			if (!cheatSearchNarrowed)
			{
				S9xStartCheatSearch(&Cheat);
				CheatSearchClearPrev();
			}
			CheckDlgButton(hDlg, IDC_C_LIVEVALUES, cheatLiveValues ? BST_CHECKED : BST_UNCHECKED);
			CheatSearchBuildIndex(bytes);
			{
					int l = (int)cheatSearchAddrs.size();
					ListView_SetItemCount (GetDlgItem(hDlg, IDC_ADDYS), l);

					TCHAR title[64];
					TCHAR numBuf[32];
				FormatNumber(l, numBuf, 32);
				_sntprintf(title, 64, _L(TEXT("Cheat Search - %s Results")), numBuf); title[63] = 0;
					SetWindowText(hDlg, title);
			}

			SetTimer(hDlg, 1, 500, NULL);
		}
		return true;

		case WM_TIMER:
			if (wParam == 1 && cheatSortColumn >= 0)
			{
				CheatSearchSortIndex(cheatSortColumn, cheatSortAscending, bytes);
				InvalidateRect(GetDlgItem(hDlg, IDC_ADDYS), NULL, FALSE);
			}
			return true;

		case WM_DESTROY:
			{
				KillTimer(hDlg, 1);
				cheatSearchHWND = NULL;
				S9xSaveCheatFile (S9xGetFilename (".cht", CHEAT_DIR));
				break;
			}

		case WM_PAINT:
		{
		PAINTSTRUCT ps;
		BeginPaint (hDlg, &ps);

		EndPaint (hDlg, &ps);
		}
		return true;
	case WM_NOTIFY:
		{
			static int selectionMarkOverride = -1;
			static int foundItemOverride = -1;
			if(wParam == IDC_ADDYS)
			{
				NMHDR * nmh=(NMHDR*)lParam;
				if(nmh->code == LVN_KEYDOWN)
				{
					NMLVKEYDOWN* key_notify = (NMLVKEYDOWN*)lParam;
					if (key_notify->wVKey == VK_DELETE && ListView_GetSelectedCount(GetDlgItem(hDlg, IDC_ADDYS)) > 0)
					{
						SendMessage(hDlg, WM_COMMAND, MAKEWPARAM(IDC_C_MASK_SELECTED, 0), 0);
						ListView_SetItemState(GetDlgItem(hDlg, IDC_ADDYS), -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
						EnableWindow(GetDlgItem(hDlg, IDC_C_ADD), FALSE);
						EnableWindow(GetDlgItem(hDlg, IDC_C_WATCH), FALSE);
						SetDlgItemText(hDlg, IDC_C_ADD, _L(TEXT("&Add Cheat")));
						return TRUE;
					}
				}
				if(nmh->code == (UINT)LVN_COLUMNCLICK)
				{
					NMLISTVIEW *pnmlv = (NMLISTVIEW *)lParam;
					if (cheatSortColumn == pnmlv->iSubItem)
						cheatSortAscending = !cheatSortAscending;
					else
					{
						cheatSortColumn = pnmlv->iSubItem;
						cheatSortAscending = true;
					}
					CheatSearchSortIndex(cheatSortColumn, cheatSortAscending, bytes);

					HWND hLV = GetDlgItem(hDlg, IDC_ADDYS);
					// Set sort arrow on header
					HWND hHeader = ListView_GetHeader(hLV);
					for (int c = 0; c < 3; c++)
					{
						HDITEM hdi = {};
						hdi.mask = HDI_FORMAT;
						Header_GetItem(hHeader, c, &hdi);
						hdi.fmt &= ~(HDF_SORTDOWN | HDF_SORTUP);
						if (c == cheatSortColumn)
							hdi.fmt |= cheatSortAscending ? HDF_SORTUP : HDF_SORTDOWN;
						Header_SetItem(hHeader, c, &hdi);
					}

					ListView_SetItemCountEx(hLV, (int)cheatSearchAddrs.size(), LVSICF_NOINVALIDATEALL);
					InvalidateRect(hLV, NULL, TRUE);
					return TRUE;
				}
				if(nmh->hwndFrom == GetDlgItem(hDlg, IDC_ADDYS) && nmh->code == LVN_GETDISPINFO)
				{
					static TCHAR buf[12]; // the following code assumes this variable is static
					int i, j;
					NMLVDISPINFO * nmlvdi=(NMLVDISPINFO*)lParam;
					int idx = nmlvdi->item.iItem;
					if (idx < 0 || idx >= (int)cheatSearchAddrs.size())
						return false;
					i = cheatSearchAddrs[idx];
					if(j=nmlvdi->item.iSubItem==0)
					{
						FormatCheatSearchAddress(i, buf);
						nmlvdi->item.pszText=buf;
						nmlvdi->item.cchTextMax=8;
					}
					if(j=nmlvdi->item.iSubItem==1)
					{
						int q = CheatCurrValue(i, bytes);
						//needs to account for size
						switch(val_type)
						{
						case 1:
							_stprintf(buf, TEXT("%u"), q);
							break;
						case 3:
							{
								switch(bytes)
								{
									default:
									case S9X_8_BITS:  _stprintf(buf, TEXT("%02X"), q&0xFF);break;
									case S9X_16_BITS: _stprintf(buf, TEXT("%04X"), q&0xFFFF); break;
									case S9X_24_BITS: _stprintf(buf, TEXT("%06X"), q&0xFFFFFF);break;
									case S9X_32_BITS: _stprintf(buf, TEXT("%08X"), q);break;
								}
							}
							break;
						case 2:
							default:
								switch(bytes)
								{
									default:
									case S9X_8_BITS:
										if((q-128)<0)
											_stprintf(buf, TEXT("%d"), q&0xFF);
										else _stprintf(buf, TEXT("%d"), q-256);
										break;
									case S9X_16_BITS:
										if((q-32768)<0)
											_stprintf(buf, TEXT("%d"), q&0xFFFF);
										else _stprintf(buf, TEXT("%d"), q-65536);
										break;
									case S9X_24_BITS:
										if((q-0x800000)<0)
											_stprintf(buf, TEXT("%d"), q&0xFFFFFF);
										else _stprintf(buf, TEXT("%d"), q-0x1000000);
										break;

									case S9X_32_BITS: _stprintf(buf, TEXT("%d"), q);break;
								}
								break;
						}
						nmlvdi->item.pszText=buf;
						nmlvdi->item.cchTextMax=4;
					}
					if(j=nmlvdi->item.iSubItem==2)
					{
						int q = CheatPrevValue(i, bytes);
						//needs to account for size
						switch(val_type)
						{
						case 1:
							_stprintf(buf, TEXT("%u"), q);
							break;
						case 3:
							{
								switch(bytes)
								{
									default:
									case S9X_8_BITS:_stprintf(buf, TEXT("%02X"), q&0xFF);break;
									case S9X_16_BITS: _stprintf(buf, TEXT("%04X"), q&0xFFFF); break;
									case S9X_24_BITS: _stprintf(buf, TEXT("%06X"), q&0xFFFFFF);break;
									case S9X_32_BITS: _stprintf(buf, TEXT("%08X"), q);break;
								}
								break;
							}
						case 2:
							default:
								switch(bytes)
								{
									default:
									case S9X_8_BITS:
										if((q-128)<0)
											_stprintf(buf, TEXT("%d"), q&0xFF);
										else _stprintf(buf, TEXT("%d"), q-256);
										break;
									case S9X_16_BITS:
										if((q-32768)<0)
											_stprintf(buf, TEXT("%d"), q&0xFFFF);
										else _stprintf(buf, TEXT("%d"), q-65536);
										break;
									case S9X_24_BITS:
										if((q-0x800000)<0)
											_stprintf(buf, TEXT("%d"), q&0xFFFFFF);
										else _stprintf(buf, TEXT("%d"), q-0x1000000);
										break;

									case S9X_32_BITS: _stprintf(buf, TEXT("%d"), q);break;
								}
								break;
						}
						nmlvdi->item.pszText=buf;
						nmlvdi->item.cchTextMax=4;
					}
					// nmlvdi->item.mask=LVIF_TEXT; // This is bad as wine relies on this to not change.

				}
				else if(nmh->hwndFrom == GetDlgItem(hDlg, IDC_ADDYS) && (nmh->code == (UINT)LVN_ITEMACTIVATE||nmh->code == (UINT)NM_CLICK||nmh->code == LVN_ITEMCHANGED))
				{
					int selCount = ListView_GetSelectedCount(nmh->hwndFrom);
					bool enable = selCount > 0;
					EnableWindow(GetDlgItem(hDlg, IDC_C_ADD), enable);
					EnableWindow(GetDlgItem(hDlg, IDC_C_WATCH), enable);
					SetDlgItemText(hDlg, IDC_C_ADD, selCount > 1 ? _L(TEXT("&Add Cheats")) : _L(TEXT("&Add Cheat")));
				}
				// allow typing in an address to jump to it
				else if(nmh->hwndFrom == GetDlgItem(hDlg, IDC_ADDYS) && nmh->code == (UINT)LVN_ODFINDITEM)
				{
					LRESULT pResult;

					// pNMHDR has information about the item we should find
					// In pResult we should save which item that should be selected
					NMLVFINDITEM* pFindInfo = (NMLVFINDITEM*)lParam;

					/* pFindInfo->iStart is from which item we should search.
					We search to bottom, and then restart at top and will stop
					at pFindInfo->iStart, unless we find an item that match
					*/

					// Set the default return value to -1
					// That means we didn't find any match.
					pResult = -1;

					//Is search NOT based on string?
					if( (pFindInfo->lvfi.flags & LVFI_STRING) == 0 )
					{
						//This will probably never happend...
						return pResult;
					}

					//This is the string we search for
					const TCHAR *searchstr = pFindInfo->lvfi.psz;

					int startPos = pFindInfo->iStart;
					int count = (int)cheatSearchAddrs.size();
					if(startPos >= count)
						startPos = 0;

					// ignore leading 0's
					while(searchstr[0] == '0' && searchstr[1] != '\0')
						searchstr++;

					int searchNum = 0;
					ScanAddress(searchstr, searchNum);
					if (Cheat.gb_mode)
					{
						int32_t flat = S9xCheatGBToFlat(searchNum);
						if (flat >= 0)
							searchNum = flat;
					}

					// search through the sorted index
					for (int n = 0; n < count; n++)
					{
						int pos = (startPos + n) % count;
						if (cheatSearchAddrs[pos] == searchNum)
						{
							pResult = pos;
							break;
						}
						// if sorted by address ascending, we can find the closest match
						if (cheatSearchAddrs[pos] > searchNum && pResult == -1)
							pResult = pos;
					}

					foundItemOverride = pResult;

					// in case previously-selected item is 0
					ListView_SetItemState (GetDlgItem(hDlg,IDC_ADDYS), 1, LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);

					return pResult; // HACK: for some reason this selects the first item instead of what it's returning... current workaround is to manually re-select this return value upon the next changed event
				}
				else if(nmh->hwndFrom == GetDlgItem(hDlg, IDC_ADDYS) && nmh->code == LVN_ITEMCHANGED)
				{
					// hack - see note directly above
					LPNMLISTVIEW lpnmlv = (LPNMLISTVIEW)lParam;
					if(lpnmlv->uNewState & (LVIS_SELECTED|LVIS_FOCUSED))
					{
						if(foundItemOverride != -1 && lpnmlv->iItem == 0)
						{
							ListView_SetItemState (GetDlgItem(hDlg,IDC_ADDYS), foundItemOverride, LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
							ListView_EnsureVisible (GetDlgItem(hDlg,IDC_ADDYS), foundItemOverride, FALSE);
							selectionMarkOverride = foundItemOverride;
							foundItemOverride = -1;
						}
						else
						{
							selectionMarkOverride = lpnmlv->iItem;
						}
					}
				}
			}
		}
		break;
	case WM_ACTIVATE:
		ListView_RedrawItems(GetDlgItem(hDlg, IDC_ADDYS),0, 0x32000);
		break;
	case WM_CONTEXTMENU:
		if ((HWND)wParam == GetDlgItem(hDlg, IDC_ADDYS))
		{
			HMENU hPopup = CreatePopupMenu();
			int selCount = ListView_GetSelectedCount(GetDlgItem(hDlg, IDC_ADDYS));
			AppendMenu(hPopup, MF_STRING, IDC_C_SEARCH, _L(TEXT("&Search")));
			AppendMenu(hPopup, MF_STRING, IDC_C_RESET, _L(TEXT("&Reset")));
			AppendMenu(hPopup, MF_SEPARATOR, 0, NULL);
			AppendMenu(hPopup, MF_STRING | (selCount > 0 ? 0 : MF_GRAYED), IDC_C_ADD,
				selCount > 1 ? _L(TEXT("Add C&heats")) : _L(TEXT("Add C&heat")));
			AppendMenu(hPopup, MF_STRING | (selCount > 0 ? 0 : MF_GRAYED), IDC_C_WATCH,
				_L(TEXT("Add to &Watch")));
			AppendMenu(hPopup, MF_SEPARATOR, 0, NULL);
			AppendMenu(hPopup, MF_STRING | (selCount == 1 ? 0 : MF_GRAYED), IDC_C_COPY_ADDRESS,
				_L(TEXT("&Copy Address")));
			AppendMenu(hPopup, MF_STRING | (selCount > 0 ? 0 : MF_GRAYED), IDC_C_MASK_SELECTED,
				_L(TEXT("Re&move Selected")));
			POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
			if (pt.x == -1 && pt.y == -1)
			{
				RECT rc;
				GetWindowRect(GetDlgItem(hDlg, IDC_ADDYS), &rc);
				pt.x = rc.left; pt.y = rc.top;
			}
			int cmd = TrackPopupMenu(hPopup, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD, pt.x, pt.y, 0, hDlg, NULL);
			DestroyMenu(hPopup);
			if (cmd)
				SendMessage(hDlg, WM_COMMAND, MAKEWPARAM(cmd, 0), 0);
			ListView_SetItemState(GetDlgItem(hDlg, IDC_ADDYS), -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
			EnableWindow(GetDlgItem(hDlg, IDC_C_ADD), FALSE);
			EnableWindow(GetDlgItem(hDlg, IDC_C_WATCH), FALSE);
			SetDlgItemText(hDlg, IDC_C_ADD, _L(TEXT("&Add Cheat")));
			return TRUE;
		}
		break;

	case WM_COMMAND:
		{
			switch(LOWORD(wParam))
			{
			case IDC_LESS_THAN:
			case IDC_GREATER_THAN:
			case IDC_LESS_THAN_EQUAL:
			case IDC_GREATER_THAN_EQUAL:
			case IDC_EQUAL:
			case IDC_NOT_EQUAL:
				if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_LESS_THAN))
					comp_type=S9X_LESS_THAN;
				else if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_GREATER_THAN))
					comp_type=S9X_GREATER_THAN;
				else if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_LESS_THAN_EQUAL))
					comp_type=S9X_LESS_THAN_OR_EQUAL;
				else if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_GREATER_THAN_EQUAL))
					comp_type=S9X_GREATER_THAN_OR_EQUAL;
				else if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_EQUAL))
					comp_type=S9X_EQUAL;
				else if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_NOT_EQUAL))
					comp_type=S9X_NOT_EQUAL;

				break;
			case IDC_1_BYTE:
			case IDC_2_BYTE:
			case IDC_3_BYTE:
			case IDC_4_BYTE:
				if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_1_BYTE))
					bytes=S9X_8_BITS;
				else if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_2_BYTE))
					bytes=S9X_16_BITS;
				else if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_3_BYTE))
					bytes=S9X_24_BITS;
				else bytes=S9X_32_BITS;
				CheatSearchBuildIndex(bytes);
				if (cheatSortColumn >= 0)
					CheatSearchSortIndex(cheatSortColumn, cheatSortAscending, bytes);
				{
					int l = (int)cheatSearchAddrs.size();
					ListView_SetItemCount (GetDlgItem(hDlg, IDC_ADDYS), l);
				}

				break;

			case IDC_SIGNED:
			case IDC_UNSIGNED:
			case IDC_HEX:
				if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_UNSIGNED))
					val_type=1;
				else if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_SIGNED))
					val_type=2;
				else val_type=3;
				ListView_RedrawItems(GetDlgItem(hDlg, IDC_ADDYS),0, 0x32000);
				break;
			case IDC_C_ADD:
				{
					HWND hLV = GetDlgItem(hDlg, IDC_ADDYS);
					std::vector<int> addrs = CheatSearchGetSelectedAddresses(hLV);

					int cheatSize = 1;
					if(bytes==S9X_16_BITS) cheatSize=2;
					else if(bytes==S9X_24_BITS) cheatSize=3;
					else if(bytes==S9X_32_BITS) cheatSize=4;

					if (addrs.size() == 1)
					{
						// Single selection: open the Add Cheat dialog
						int addr = addrs[0];
						struct ICheat cht;
						memset(&cht, 0, sizeof(struct SCheat));
						cht.size = cheatSize;
						cht.format = val_type;

						cht.address = S9xCheatFlatToAddress(addr);

						cht.new_val = CheatAddrLive(addr, bytes) ? CheatGetValue(addr, bytes, Cheat.RAM, Cheat.SRAM, Cheat.IRAM) : 0;
						cht.saved_val = CheatGetValue(addr, bytes, Cheat.CWRAM, Cheat.CSRAM, Cheat.CIRAM);

						DialogBoxParam(g_hInst, MAKEINTRESOURCE(IDD_CHEAT_FROM_SEARCH), hDlg, DlgCheatSearchAdd, (LPARAM)&cht);
					}
					else
					{
						// Multiple selection: batch add all cheats directly
						for (int addr : addrs)
						{
							uint32 address = S9xCheatFlatToAddress(addr);

							int curVal = CheatAddrLive(addr, bytes) ? CheatGetValue(addr, bytes, Cheat.RAM, Cheat.SRAM, Cheat.IRAM) : 0;

							std::string code_string;
							char code[10];
							for (int byteIndex = 0; byteIndex < cheatSize; byteIndex++)
							{
								if (byteIndex > 0)
									code_string += '+';
								snprintf(code, 10, "%x:%x", address + byteIndex, (curVal >> (8 * byteIndex)) & 0xFF);
								code_string += code;
							}

							int index = S9xAddCheatGroup("", code_string.c_str());
							if (index >= 0)
								S9xEnableCheatGroup(index);
						}
					}
					if (cheatEditorHWND)
						SendMessage(cheatEditorHWND, WM_CHEATS_ADDED, 0, 0);
				}
				break;
			case IDC_C_RESET:
				S9xStartCheatSearch(&Cheat);
				cheatSearchNarrowed = false;
				CheatSearchClearPrev();
				cheatSortColumn = -1;
				cheatSortAscending = true;
				CheatSearchBuildIndex(bytes);
				{
					int l = (int)cheatSearchAddrs.size();
					ListView_SetItemCount (GetDlgItem(hDlg, IDC_ADDYS), l);

					TCHAR title[64];
					TCHAR numBuf[32];
				FormatNumber(l, numBuf, 32);
				_sntprintf(title, 64, _L(TEXT("Cheat Search - %s Results")), numBuf); title[63] = 0;
					SetWindowText(hDlg, title);
				}
				// Clear sort arrows
				{
					HWND hHeader = ListView_GetHeader(GetDlgItem(hDlg, IDC_ADDYS));
					for (int c = 0; c < 3; c++)
					{
						HDITEM hdi = {};
						hdi.mask = HDI_FORMAT;
						Header_GetItem(hHeader, c, &hdi);
						hdi.fmt &= ~(HDF_SORTDOWN | HDF_SORTUP);
						Header_SetItem(hHeader, c, &hdi);
					}
				}
				ListView_RedrawItems(GetDlgItem(hDlg, IDC_ADDYS),0, 0x32000);
				//val_type=1;
				//SendDlgItemMessage(hDlg, IDC_UNSIGNED, BM_SETCHECK, BST_CHECKED, 0);
				//SendDlgItemMessage(hDlg, IDC_SIGNED, BM_SETCHECK, BST_UNCHECKED, 0);
				//SendDlgItemMessage(hDlg, IDC_HEX, BM_SETCHECK, BST_UNCHECKED, 0);

				//bytes=S9X_8_BITS;
				//SendDlgItemMessage(hDlg, IDC_1_BYTE, BM_SETCHECK, BST_CHECKED, 0);
				//SendDlgItemMessage(hDlg, IDC_2_BYTE, BM_SETCHECK, BST_UNCHECKED, 0);
				//SendDlgItemMessage(hDlg, IDC_3_BYTE, BM_SETCHECK, BST_UNCHECKED, 0);
				//SendDlgItemMessage(hDlg, IDC_4_BYTE, BM_SETCHECK, BST_UNCHECKED, 0);


				//use_entered=0;
				//SendDlgItemMessage(hDlg, IDC_PREV, BM_SETCHECK, BST_CHECKED, 0);
				//SendDlgItemMessage(hDlg, IDC_ENTERED, BM_SETCHECK, BST_UNCHECKED, 0);
				//SendDlgItemMessage(hDlg, IDC_ENTEREDADDRESS, BM_SETCHECK, BST_UNCHECKED, 0);
				//EnableWindow(GetDlgItem(hDlg, IDC_VALUE_ENTER), false);
				//EnableWindow(GetDlgItem(hDlg, IDC_ENTER_LABEL), false);

				//comp_type=S9X_LESS_THAN;
				//SendDlgItemMessage(hDlg, IDC_LESS_THAN, BM_SETCHECK, BST_CHECKED, 0);
				//SendDlgItemMessage(hDlg, IDC_GREATER_THAN, BM_SETCHECK, BST_UNCHECKED, 0);
				//SendDlgItemMessage(hDlg, IDC_LESS_THAN_EQUAL, BM_SETCHECK, BST_UNCHECKED, 0);
				//SendDlgItemMessage(hDlg, IDC_GREATER_THAN_EQUAL, BM_SETCHECK, BST_UNCHECKED, 0);
				//SendDlgItemMessage(hDlg, IDC_EQUAL, BM_SETCHECK, BST_UNCHECKED, 0);
				//SendDlgItemMessage(hDlg, IDC_NOT_EQUAL, BM_SETCHECK, BST_UNCHECKED, 0);
				return true;
			case IDC_C_WATCH:
				{
					HWND hLV = GetDlgItem(hDlg, IDC_ADDYS);
					std::vector<int> addrs = CheatSearchGetSelectedAddresses(hLV);

					int watchSize = 1;
					if(bytes==S9X_16_BITS) watchSize=2;
					else if(bytes==S9X_24_BITS) watchSize=3;
					else if(bytes==S9X_32_BITS) watchSize=4;

					for (size_t n = 0; n < addrs.size(); n++)
						if (!WinAddWatch(addrs[n], watchSize, val_type))
							break; // no more watch slots
				}
				break;
			case IDC_C_COPY_ADDRESS:
				{
					HWND hLV = GetDlgItem(hDlg, IDC_ADDYS);
					int sel = ListView_GetNextItem(hLV, -1, LVNI_SELECTED);
					if (sel >= 0 && sel < (int)cheatSearchAddrs.size())
					{
						int addr = cheatSearchAddrs[sel];
						TCHAR buf[16];
						FormatCheatSearchAddress(addr, buf);
						if (OpenClipboard(hDlg))
						{
							EmptyClipboard();
							size_t len = (lstrlen(buf) + 1) * sizeof(TCHAR);
							HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, len);
							if (hMem)
							{
								memcpy(GlobalLock(hMem), buf, len);
								GlobalUnlock(hMem);
								SetClipboardData(CF_UNICODETEXT, hMem);
							}
							CloseClipboard();
						}
					}
				}
				break;
			case IDC_C_MASK_SELECTED:
				{
					HWND hLV = GetDlgItem(hDlg, IDC_ADDYS);
					std::vector<int> addrs = CheatSearchGetSelectedAddresses(hLV);
					for (int addr : addrs)
						cheatMaskedAddrs.insert(addr);
					CheatSearchBuildIndex(bytes);
					if (cheatSortColumn >= 0)
						CheatSearchSortIndex(cheatSortColumn, cheatSortAscending, bytes);
					int l = (int)cheatSearchAddrs.size();
					ListView_SetItemCount(hLV, l);
					InvalidateRect(hLV, NULL, TRUE);

					TCHAR title[64];
					TCHAR numBuf[32];
					FormatNumber(l, numBuf, 32);
					_sntprintf(title, 64, _L(TEXT("Cheat Search - %s Results")), numBuf); title[63] = 0;
					SetWindowText(hDlg, title);
				}
				break;
			case IDC_C_MASK:
				{
					DialogBox(g_hInst, MAKEINTRESOURCE(IDD_CHEAT_MASK), hDlg, DlgCheatMask);
					// Rebuild index after mask changes
					HWND hLV = GetDlgItem(hDlg, IDC_ADDYS);
					CheatSearchBuildIndex(bytes);
					if (cheatSortColumn >= 0)
						CheatSearchSortIndex(cheatSortColumn, cheatSortAscending, bytes);
					int l = (int)cheatSearchAddrs.size();
					ListView_SetItemCount(hLV, l);
					InvalidateRect(hLV, NULL, TRUE);

					TCHAR title[64];
					TCHAR numBuf[32];
					FormatNumber(l, numBuf, 32);
					_sntprintf(title, 64, _L(TEXT("Cheat Search - %s Results")), numBuf); title[63] = 0;
					SetWindowText(hDlg, title);
				}
				break;
			case IDC_C_CLEARWATCH:
				{
					for(unsigned int i = 0 ; i < sizeof(watches)/sizeof(*watches) ; i++)
						watches[i].on = false;
					{
						RECT rect;
						GetClientRect (GUI.hWnd, &rect);
						InvalidateRect (GUI.hWnd, &rect, true);
					}
				}
				break;
			case IDC_C_LOADWATCH:
				{
					OPENFILENAME  ofn;
					TCHAR  szFileName[MAX_PATH];
					TCHAR  szPathName[MAX_PATH];
					lstrcpy(szFileName, TEXT("watches"));
					_tfullpath(szPathName, S9xGetDirectoryT(CHEAT_DIR), MAX_PATH);

					memset( (LPVOID)&ofn, 0, sizeof(OPENFILENAME) );
					ofn.lStructSize = sizeof(OPENFILENAME);
					ofn.hwndOwner = GUI.hWnd;
					ofn.lpstrFilter = FILE_INFO_TXT_FILE_TYPE TEXT("\0*.txt\0") FILE_INFO_ANY_FILE_TYPE TEXT("\0*.*\0\0");
					ofn.lpstrFile = szFileName;
					ofn.lpstrDefExt = TEXT("txt");
					ofn.nMaxFile = MAX_PATH;
					ofn.Flags = OFN_HIDEREADONLY | OFN_FILEMUSTEXIST;
					ofn.lpstrInitialDir = szPathName;
					if(GetOpenFileName( &ofn ))
					{
						FILE *file = _tfopen(szFileName, TEXT("r"));
						if(file)
						{
							unsigned int i;
							for(i = 0 ; i < sizeof(watches)/sizeof(*watches) ; i++)
								watches[i].on = false;
							for(i = 0 ; i < sizeof(watches)/sizeof(*watches) ; i++)
							{
								char nameStr [32];
								nameStr[0]='?'; nameStr[1]='\0';
								fscanf(file, " address = 0x%x, name = \"%31[^\"]\", size = %d, format = %d\n", &watches[i].address, nameStr, &watches[i].size, &watches[i].format);
								if(nameStr[0] == '\0' || nameStr[0] == '?')
								{
									if(Cheat.gb_mode)
										sprintf(nameStr, "%04X", S9xCheatFlatToAddress(watches[i].address - 0x7E0000));
									else if(watches[i].address < 0x7E0000 + 0x20000)
										sprintf(nameStr, "%06X", watches[i].address);
									else if(watches[i].address < 0x7E0000 + 0x30000)
										sprintf(nameStr, "s%05X", watches[i].address - 0x7E0000 - 0x20000);
									else
										sprintf(nameStr, "i%05X", watches[i].address - 0x7E0000 - 0x30000);
								}
								nameStr[31] = '\0';
								if(!ferror(file))
								{
									watches[i].on = true;
									watches[i].buf[0] = '\0';
									strncpy(watches[i].desc, nameStr, sizeof(watches[i].desc)); watches[i].desc[sizeof(watches[i].desc)-1]='\0';
								}
								if(ferror(file) || feof(file))
									break;
							}
							fclose(file);
						}
					}
					{
						RECT rect;
						GetClientRect (GUI.hWnd, &rect);
						InvalidateRect (GUI.hWnd, &rect, true);
					}
				}
				break;
			case IDC_C_SAVEWATCH:
				{
					OPENFILENAME  ofn;
					TCHAR  szFileName[MAX_PATH];
					TCHAR  szPathName[MAX_PATH];
					lstrcpy(szFileName, TEXT("watches"));
					_tfullpath(szPathName, S9xGetDirectoryT(CHEAT_DIR), MAX_PATH);

					memset( (LPVOID)&ofn, 0, sizeof(OPENFILENAME) );
					ofn.lStructSize = sizeof(OPENFILENAME);
					ofn.hwndOwner = GUI.hWnd;
					ofn.lpstrFilter = FILE_INFO_TXT_FILE_TYPE TEXT("\0*.txt\0") FILE_INFO_ANY_FILE_TYPE TEXT("\0*.*\0\0");
					ofn.lpstrFile = szFileName;
					ofn.lpstrDefExt = TEXT("txt");
					ofn.nMaxFile = MAX_PATH;
					ofn.Flags = OFN_HIDEREADONLY | OFN_OVERWRITEPROMPT;
					ofn.lpstrInitialDir = szPathName;
					if(GetSaveFileName( &ofn ))
					{
						FILE *file = _tfopen(szFileName, TEXT("w"));
						if(file)
						{
							for(unsigned int i = 0 ; i < sizeof(watches)/sizeof(*watches) ; i++)
								if(watches[i].on)
//									fprintf(file, "address = 0x%x, name = \"%6X\", size = %d, format = %d\n", watches[i].address, watches[i].address, watches[i].size, watches[i].format);
									fprintf(file, "address = 0x%x, name = \"?\", size = %d, format = %d\n", watches[i].address, watches[i].size, watches[i].format);
							fclose(file);
						}
					}
					{
						RECT rect;
						GetClientRect (GUI.hWnd, &rect);
						InvalidateRect (GUI.hWnd, &rect, true);
					}
				}
				break;

			case IDC_REFRESHLIST:
				if (cheatLiveValues)
					ListView_RedrawItems(GetDlgItem(hDlg, IDC_ADDYS),0, 0x32000);
				break;

			case IDC_C_LIVEVALUES:
				cheatLiveValues = IsDlgButtonChecked(hDlg, IDC_C_LIVEVALUES) == BST_CHECKED;
				ListView_RedrawItems(GetDlgItem(hDlg, IDC_ADDYS),0, 0x32000);
				break;

			case IDC_ENTERED:
			case IDC_ENTEREDADDRESS:
			case IDC_PREV:
				if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_ENTERED))
				{
					use_entered=1;
					EnableWindow(GetDlgItem(hDlg, IDC_VALUE_ENTER), true);
					EnableWindow(GetDlgItem(hDlg, IDC_ENTER_LABEL), true);
				}
				else if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_ENTEREDADDRESS))
				{
					use_entered=2;
					EnableWindow(GetDlgItem(hDlg, IDC_VALUE_ENTER), true);
					EnableWindow(GetDlgItem(hDlg, IDC_ENTER_LABEL), true);
				}
				else
				{
					use_entered=0;
					EnableWindow(GetDlgItem(hDlg, IDC_VALUE_ENTER), false);
					EnableWindow(GetDlgItem(hDlg, IDC_ENTER_LABEL), false);
				}
				return true;
				break;
			case IDC_C_SEARCH:
				{
				val_type=0;

				if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_LESS_THAN))
					comp_type=S9X_LESS_THAN;
				else if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_GREATER_THAN))
					comp_type=S9X_GREATER_THAN;
				else if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_LESS_THAN_EQUAL))
					comp_type=S9X_LESS_THAN_OR_EQUAL;
				else if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_GREATER_THAN_EQUAL))
					comp_type=S9X_GREATER_THAN_OR_EQUAL;
				else if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_EQUAL))
					comp_type=S9X_EQUAL;
				else comp_type=S9X_NOT_EQUAL;

				if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_UNSIGNED))
					val_type=1;
				else if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_SIGNED))
					val_type=2;
				else val_type=3;



				if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_1_BYTE))
					bytes=S9X_8_BITS;
				else if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_2_BYTE))
					bytes=S9X_16_BITS;
				else if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_3_BYTE))
					bytes=S9X_24_BITS;
				else bytes=S9X_32_BITS;


				if(BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_ENTERED) ||
				   BST_CHECKED==IsDlgButtonChecked(hDlg, IDC_ENTEREDADDRESS))
				{
					TCHAR buf[20];
					GetDlgItemText(hDlg, IDC_VALUE_ENTER, buf, 20);
					uint32 value;
					int ret;
					if(use_entered==2)
					{
						ret = ScanAddress(buf, value);
						if (Cheat.gb_mode)
						{
							int32_t flat = S9xCheatGBToFlat(value);
							value = flat >= 0 ? (uint32)flat : 0xFFFFFFFF;
						}
						else
							value -= 0x7E0000;
						S9xSearchForAddress (&Cheat, comp_type, bytes, value, FALSE);
					}
					else
					{
						if(val_type==1)
							ret=_stscanf(buf, TEXT("%ul"), &value);
						else if (val_type==2)
							ret=_stscanf(buf, TEXT("%d"), &value);
						else ret=_stscanf(buf, TEXT("%x"), &value);


						if(ret!=1||!TestRange(val_type, bytes, value))
						{
							MessageBox(hDlg, SEARCH_ERR_INVALIDSEARCHVALUE, SEARCH_TITLE_CHEATERROR, MB_OK);
							return true;
						}

						S9xSearchForValue (&Cheat, comp_type,
							bytes, value,
							(val_type==2), FALSE);
					}

				}
				else
				{
					S9xSearchForChange (&Cheat, comp_type,
                         bytes, (val_type==2), FALSE);
				}
				cheatSearchNarrowed = true;
				CheatSearchBuildIndex(bytes);
				if (cheatSortColumn >= 0)
					CheatSearchSortIndex(cheatSortColumn, cheatSortAscending, bytes);
				int l = (int)cheatSearchAddrs.size();
				ListView_SetItemCount (GetDlgItem(hDlg, IDC_ADDYS), l);

				TCHAR title[64];
				TCHAR numBuf[32];
				FormatNumber(l, numBuf, 32);
				_sntprintf(title, 64, _L(TEXT("Cheat Search - %s Results")), numBuf); title[63] = 0;
				SetWindowText(hDlg, title);
				}

				// if non-modal, the next search compares against these values;
				// Prev. Value keeps showing what this one compared against
				if(cheatSearchHWND)
				{
					CheatSearchKeepPrev();
					if (Cheat.RAM && Cheat.ram_size)
						CopyMemory(Cheat.CWRAM, Cheat.RAM, Cheat.ram_size);
					if (Cheat.SRAM && Cheat.sram_size)
						CopyMemory(Cheat.CSRAM, Cheat.SRAM, Cheat.sram_size);
					if (Cheat.IRAM && Cheat.iram_size)
						CopyMemory(Cheat.CIRAM, Cheat.IRAM, Cheat.iram_size);
				}


				ListView_RedrawItems(GetDlgItem(hDlg, IDC_ADDYS),0, 0x32000);
				return true;
				break;
			case IDOK:
				if (Cheat.RAM && Cheat.ram_size)
					CopyMemory(Cheat.CWRAM, Cheat.RAM, Cheat.ram_size);
				if (Cheat.SRAM && Cheat.sram_size)
					CopyMemory(Cheat.CSRAM, Cheat.SRAM, Cheat.sram_size);
				if (Cheat.IRAM && Cheat.iram_size)
					CopyMemory(Cheat.CIRAM, Cheat.IRAM, Cheat.iram_size);
				CheatSearchClearPrev();
				/* fall through */
			case IDCANCEL:
                if(cheatSearchHWND)
					DestroyWindow(hDlg);
				else
					EndDialog(hDlg, 0);
				return true;
			default: break;
			}
		}
	case WM_MENUCHAR:
	    // get rid of asterisk sound when pressing non existing menu hotkey - would play when opening
		// with default alt + a hotkey
        SetWindowLong(hDlg, DWLP_MSGRESULT, (MNC_CLOSE << 16));
        return true;
    default: return false;
	}
	return false;
}

INT_PTR CALLBACK DlgCheatSearchAdd(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	static struct ICheat* new_cheat;
	int ret=-1;
	switch(msg)
	{
	case WM_INITDIALOG:
		LocalizeDialog(hDlg);
		WinRefreshDisplay();
		{
			TCHAR buf [12];
			new_cheat=(struct ICheat*)lParam;
			if (Cheat.gb_mode)
				_stprintf(buf, TEXT("%04X"), new_cheat->address);
			else
				_stprintf(buf, TEXT("%06X"), new_cheat->address);
			SetDlgItemText(hDlg, IDC_NC_ADDRESS, buf);
			switch(new_cheat->format)
			{
			default:
			case 1://UNSIGNED
				memset(buf,0,sizeof(TCHAR) * 12);
				_stprintf(buf, TEXT("%u"), new_cheat->new_val);
				SetDlgItemText(hDlg, IDC_NC_CURRVAL, buf);
                SetDlgItemText(hDlg, IDC_NC_NEWVAL, buf);
				memset(buf,0,sizeof(TCHAR) * 12);
				_stprintf(buf, TEXT("%u"), new_cheat->saved_val);
				SetDlgItemText(hDlg, IDC_NC_PREVVAL, buf);
				SetWindowLongPtr(GetDlgItem(hDlg, IDC_NC_NEWVAL), GWL_STYLE, ES_NUMBER |GetWindowLongPtr(GetDlgItem(hDlg, IDC_NC_NEWVAL),GWL_STYLE));
				SetWindowLongPtr(GetDlgItem(hDlg, IDC_NC_CURRVAL), GWL_STYLE, ES_NUMBER |GetWindowLongPtr(GetDlgItem(hDlg, IDC_NC_CURRVAL),GWL_STYLE));
				SetWindowLongPtr(GetDlgItem(hDlg, IDC_NC_PREVVAL), GWL_STYLE, ES_NUMBER |GetWindowLongPtr(GetDlgItem(hDlg, IDC_NC_PREVVAL),GWL_STYLE));
				if(new_cheat->size==1)
				{
					SendDlgItemMessage(hDlg, IDC_NC_CURRVAL,EM_SETLIMITTEXT, 3, 0);
					SendDlgItemMessage(hDlg, IDC_NC_PREVVAL,EM_SETLIMITTEXT, 3, 0);
					SendDlgItemMessage(hDlg, IDC_NC_NEWVAL,EM_SETLIMITTEXT, 3, 0);

				}
				if(new_cheat->size==2)
				{
					SendDlgItemMessage(hDlg, IDC_NC_CURRVAL,EM_SETLIMITTEXT, 5, 0);
					SendDlgItemMessage(hDlg, IDC_NC_PREVVAL,EM_SETLIMITTEXT, 5, 0);
					SendDlgItemMessage(hDlg, IDC_NC_NEWVAL,EM_SETLIMITTEXT, 5, 0);

				}
				if(new_cheat->size==3)
				{
					SendDlgItemMessage(hDlg, IDC_NC_CURRVAL,EM_SETLIMITTEXT, 8, 0);
					SendDlgItemMessage(hDlg, IDC_NC_PREVVAL,EM_SETLIMITTEXT, 8, 0);
					SendDlgItemMessage(hDlg, IDC_NC_NEWVAL,EM_SETLIMITTEXT, 8, 0);

				}
				if(new_cheat->size==4)
				{
					SendDlgItemMessage(hDlg, IDC_NC_CURRVAL,EM_SETLIMITTEXT, 10, 0);
					SendDlgItemMessage(hDlg, IDC_NC_PREVVAL,EM_SETLIMITTEXT, 10, 0);
					SendDlgItemMessage(hDlg, IDC_NC_NEWVAL,EM_SETLIMITTEXT, 10, 0);

				}
				break;
			case 3:
				{
					TCHAR formatstring[10];
					_stprintf(formatstring, TEXT("%%%02dX"),new_cheat->size*2);
					memset(buf,0,sizeof(TCHAR) * 12);
					_stprintf(buf, formatstring, new_cheat->new_val);
					SetDlgItemText(hDlg, IDC_NC_CURRVAL, buf);
					SetDlgItemText(hDlg, IDC_NC_NEWVAL, buf);
					memset(buf,0,sizeof(TCHAR) * 12);
					_stprintf(buf, formatstring, new_cheat->saved_val);
					SetDlgItemText(hDlg, IDC_NC_PREVVAL, buf);
					SendDlgItemMessage(hDlg, IDC_NC_CURRVAL,EM_SETLIMITTEXT, new_cheat->size*2, 0);
					SendDlgItemMessage(hDlg, IDC_NC_PREVVAL,EM_SETLIMITTEXT, new_cheat->size*2, 0);
					SendDlgItemMessage(hDlg, IDC_NC_NEWVAL,EM_SETLIMITTEXT, new_cheat->size*2, 0);

				}
				break; //HEX
			case 2:
			{
			int shift = 32 - new_cheat->size * 8;
			memset(buf,0,sizeof(TCHAR) * 12);
			_stprintf(buf, TEXT("%d"), (int32)(new_cheat->new_val << shift) >> shift);
			SetDlgItemText(hDlg, IDC_NC_CURRVAL, buf);
			SetDlgItemText(hDlg, IDC_NC_NEWVAL, buf);
			memset(buf,0,sizeof(TCHAR) * 12);
			_stprintf(buf, TEXT("%d"), (int32)(new_cheat->saved_val << shift) >> shift);
			SetDlgItemText(hDlg, IDC_NC_PREVVAL, buf);
			}
			if(new_cheat->size==1)
			{
				//-128
				SendDlgItemMessage(hDlg, IDC_NC_CURRVAL,EM_SETLIMITTEXT, 4, 0);
				SendDlgItemMessage(hDlg, IDC_NC_PREVVAL,EM_SETLIMITTEXT, 4, 0);
				SendDlgItemMessage(hDlg, IDC_NC_NEWVAL,EM_SETLIMITTEXT, 4, 0);
			}
			if(new_cheat->size==2)
			{
				//-32768
				SendDlgItemMessage(hDlg, IDC_NC_CURRVAL,EM_SETLIMITTEXT, 6, 0);
				SendDlgItemMessage(hDlg, IDC_NC_PREVVAL,EM_SETLIMITTEXT, 6, 0);
				SendDlgItemMessage(hDlg, IDC_NC_NEWVAL,EM_SETLIMITTEXT, 6, 0);
			}
			if(new_cheat->size==3)
			{
				//-8388608
				SendDlgItemMessage(hDlg, IDC_NC_CURRVAL,EM_SETLIMITTEXT, 8, 0);
				SendDlgItemMessage(hDlg, IDC_NC_PREVVAL,EM_SETLIMITTEXT, 8, 0);
				SendDlgItemMessage(hDlg, IDC_NC_NEWVAL,EM_SETLIMITTEXT, 8, 0);
			}
			if(new_cheat->size==4)
			{
				//-2147483648
				SendDlgItemMessage(hDlg, IDC_NC_CURRVAL,EM_SETLIMITTEXT, 11, 0);
				SendDlgItemMessage(hDlg, IDC_NC_PREVVAL,EM_SETLIMITTEXT, 11, 0);
				SendDlgItemMessage(hDlg, IDC_NC_NEWVAL,EM_SETLIMITTEXT, 11, 0);
			}
			break;
			}
		}
			return true;
		case WM_PAINT:
		{
		PAINTSTRUCT ps;
		BeginPaint (hDlg, &ps);

		EndPaint (hDlg, &ps);
		}
		return true;
	case WM_COMMAND:
		{
			switch(LOWORD(wParam))
			{
			case IDOK:
				{
					int ret = 0;
					TCHAR buf[23];
					int temp=new_cheat->size;
					S9xCheatDataSize tmp = S9X_8_BITS;
					memset(new_cheat, 0, sizeof(struct SCheat));
					new_cheat->size=temp;
					GetDlgItemText(hDlg, IDC_NC_ADDRESS, buf, 7);
					ScanAddress(buf, new_cheat->address);

					if(temp==1)
						tmp=S9X_8_BITS;
					if(temp==2)
						tmp=S9X_16_BITS;
					if(temp==3)
						tmp=S9X_24_BITS;
					if(temp==4)
						tmp=S9X_32_BITS;


					if(0!=GetDlgItemText(hDlg, IDC_NC_NEWVAL, buf, 12))
					{
						if(new_cheat->format==2)
							ret=_stscanf(buf, TEXT("%d"), &new_cheat->new_val);
						else if(new_cheat->format==1)
							ret=_stscanf(buf, TEXT("%u"), &new_cheat->new_val);
						else if(new_cheat->format==3)
							ret=_stscanf(buf, TEXT("%x"), &new_cheat->new_val);

						if(ret!=1 || !TestRange(new_cheat->format, tmp, new_cheat->new_val))
						{
							MessageBox(hDlg, SEARCH_ERR_INVALIDNEWVALUE, SEARCH_TITLE_RANGEERROR, MB_OK);
							return true;
						}


						if(0==GetDlgItemText(hDlg, IDC_NC_CURRVAL, buf, 12))
							new_cheat->saved=FALSE;
						else
						{
							int i;
							if(new_cheat->format==2)
								ret=_stscanf(buf, TEXT("%d"), &i);
							else if(new_cheat->format==1)
								ret=_stscanf(buf, TEXT("%u"), &i);
							else if(new_cheat->format==3)
								ret=_stscanf(buf, TEXT("%x"), &i);

							if(ret!=1 || !TestRange(new_cheat->format, tmp, i))
							{
								MessageBox(hDlg, SEARCH_ERR_INVALIDCURVALUE, SEARCH_TITLE_RANGEERROR, MB_OK);
								return true;
							}


							new_cheat->saved_val=i;
							new_cheat->saved=TRUE;
						}
						TCHAR tempBuf[22];
						GetDlgItemText(hDlg, IDC_NC_DESC, tempBuf, 22);
						strncpy(new_cheat->name,_tToChar(tempBuf),22);

						std::string code_string;
						char code[10];
						for (int byteIndex = 0; byteIndex < new_cheat->size; byteIndex++)
						{
							if (byteIndex > 0)
								code_string += '+';
							snprintf(code, 10, "%x:%x", new_cheat->address + byteIndex, (new_cheat->new_val >> (8 * byteIndex)) & 0xFF);
							code_string += code;
						}

						int index = S9xAddCheatGroup(new_cheat->name, code_string.c_str());
						if(index >= 0)
							S9xEnableCheatGroup(index);

						ret=0;
					}
                    else
                    {
                        MessageBox(hDlg, SEARCH_ERR_INVALIDNEWVALUE, SEARCH_TITLE_RANGEERROR, MB_OK);
                        return true;
                    }
				}

			case IDCANCEL:
				EndDialog(hDlg, ret);
				return true;
			default: break;
			}
		}
	default: return false;
	}
}

static void set_movieinfo(const TCHAR* path, HWND hDlg)
{
	MovieInfo m;
	int i;
	int getInfoResult=FILE_NOT_FOUND;

	if(lstrlen(path))
		getInfoResult = S9xMovieGetInfo(_tToChar(path), &m);

	if(getInfoResult!=FILE_NOT_FOUND)
	{
		TCHAR* p;
		TCHAR tmpstr[128];
		lstrcpyn(tmpstr, _tctime(&m.TimeCreated), 127);
		tmpstr[127]=TEXT('\0');
		if((p=_tcsrchr(tmpstr, TEXT('\n'))))
			*p=TEXT('\0');
		SetWindowText(GetDlgItem(hDlg, IDC_MOVIE_DATE), tmpstr);

		uint32 div = Memory.ROMFramesPerSecond;
		if(!div) div = 60;
		uint32 l=(m.LengthFrames+(div>>1))/div;
		uint32 seconds=l%60;
		l/=60;
		uint32 minutes=l%60;
		l/=60;
		uint32 hours=l%60;
		_stprintf(tmpstr, TEXT("%02d:%02d:%02d"), hours, minutes, seconds);
		SetWindowText(GetDlgItem(hDlg, IDC_MOVIE_LENGTH), tmpstr);
		_stprintf(tmpstr, TEXT("%u"), m.LengthFrames);
		SetWindowText(GetDlgItem(hDlg, IDC_MOVIE_FRAMES), tmpstr);
		_stprintf(tmpstr, TEXT("%u"), m.RerecordCount);
		SetWindowText(GetDlgItem(hDlg, IDC_MOVIE_RERECORD), tmpstr);
	}
	else
	{
		SetWindowText(GetDlgItem(hDlg, IDC_MOVIE_DATE), TEXT(""));
		SetWindowText(GetDlgItem(hDlg, IDC_MOVIE_LENGTH), TEXT(""));
		SetWindowText(GetDlgItem(hDlg, IDC_MOVIE_FRAMES), TEXT(""));
		SetWindowText(GetDlgItem(hDlg, IDC_MOVIE_RERECORD), TEXT(""));
	}

	if(getInfoResult==SUCCESS)
	{
		// set author comment:
		{
///			SetWindowTextW(GetDlgItem(hDlg, IDC_MOVIE_METADATA), m.Metadata); // won't work, because of & symbol

			wchar_t metadata [MOVIE_MAX_METADATA];
			int j, pos = 0, len = wcslen(m.Metadata);
			for (j = 0; j < len ; j++)
			{
				wchar_t c = m.Metadata [j];
				metadata [pos++] = c;

				// & is a special character in Windows fields,
				// so we have to change & to && when copying over the game title
				// otherwise "Pocky & Rocky" will show up as "Pocky  Rocky", for example
				if(c == (wchar_t)'&')
					metadata [pos++] = (wchar_t)'&';
			}
			metadata [pos] = (wchar_t)'\0';

			SetWindowTextW(GetDlgItem(hDlg, IDC_MOVIE_METADATA), metadata);
		}
		SetWindowText(GetDlgItem(hDlg, IDC_LABEL_MOVIEINFOBOX), MOVIE_LABEL_AUTHORINFO);

		if(m.ReadOnly)
		{
			EnableWindow(GetDlgItem(hDlg, IDC_READONLY), FALSE);
			SendDlgItemMessage(hDlg,IDC_READONLY,BM_SETCHECK,BST_CHECKED,0);
		}
		else
		{
			EnableWindow(GetDlgItem(hDlg, IDC_READONLY), TRUE);
///			SendDlgItemMessage(hDlg,IDC_READONLY,BM_SETCHECK,BST_UNCHECKED,0);
		}
		EnableWindow(GetDlgItem(hDlg, IDC_DISPLAY_INPUT), TRUE);

		for(i=0; i<5; ++i)
		{
			SendDlgItemMessage(hDlg,IDC_JOY1+i,BM_SETCHECK,(m.ControllersMask & (1<<i)) ? BST_CHECKED : BST_UNCHECKED,0);
		}

		if(m.Opts & MOVIE_OPT_FROM_RESET)
		{
			SendDlgItemMessage(hDlg,IDC_RECORD_NOW,BM_SETCHECK,BST_UNCHECKED,0);
			SendDlgItemMessage(hDlg,IDC_RECORD_RESET,BM_SETCHECK,BST_CHECKED,0);
		}
		else
		{
			SendDlgItemMessage(hDlg,IDC_RECORD_RESET,BM_SETCHECK,BST_UNCHECKED,0);
			SendDlgItemMessage(hDlg,IDC_RECORD_NOW,BM_SETCHECK,BST_CHECKED,0);
		}


//		if(m.SyncFlags & MOVIE_SYNC_DATA_EXISTS)
		{
	//		SetWindowText(GetDlgItem(hDlg, IDC_LOADEDFROMMOVIE), _T(MOVIE_LABEL_SYNC_DATA_FROM_MOVIE));
		}

		{
			TCHAR str [256];

			if(m.SyncFlags & MOVIE_SYNC_HASROMINFO)
			{
				MovieRomInfoText(str, 256, MOVIE_INFO_MOVIEROM, m.ROMCRC32, m.ROMName, false);
				SetWindowText(GetDlgItem(hDlg, IDC_MOVIEROMINFO), str);
			}
			else
			{
				_sntprintf(str, 256, TEXT("%s %s"), _L(MOVIE_INFO_MOVIEROM), _L(MOVIE_INFO_ROMNOTSTORED));
				str[255] = 0;
				SetWindowText(GetDlgItem(hDlg, IDC_MOVIEROMINFO), str);
			}

			bool mismatch = (m.SyncFlags & MOVIE_SYNC_HASROMINFO) && m.ROMCRC32 != Memory.ROMCRC32;
			MovieRomInfoText(str, 256, MOVIE_INFO_CURRENTROM, Memory.ROMCRC32, Memory.ROMName, mismatch);
			SetWindowText(GetDlgItem(hDlg, IDC_CURRENTROMINFO), str);

			_stprintf(str, TEXT("%s"), mismatch?MOVIE_WARNING_MISMATCH:MOVIE_WARNING_OK);
			SetWindowText(GetDlgItem(hDlg, IDC_PLAYWARN), str);
		}

		EnableWindow(GetDlgItem(hDlg, IDOK), TRUE);
	}
	else
	{
		// get the path of (where we think) the movie is
		TCHAR tempPathStr [512];
		lstrcpyn(tempPathStr, path, 512);
		tempPathStr[511] = TEXT('\0');
		TCHAR* slash = _tcsrchr(tempPathStr, TEXT('\\'));
		slash = max(slash, _tcsrchr(tempPathStr, TEXT('/')));
		if(slash) *slash = TEXT('\0');
		TCHAR tempDirStr [512];
		TCHAR dirStr [768];
		_tfullpath(tempDirStr, tempPathStr, 512);
		TCHAR* documeStr = _tcsstr(tempDirStr, TEXT("Documents and Settings"));
		if(documeStr) { // abbreviate
			lstrcpy(documeStr, documeStr+14);
			lstrcpyn(documeStr, TEXT("docume~1"), 8);
		}
		dirStr[0] = TEXT(' ');
		_sntprintf(dirStr + 1, (sizeof(dirStr) / sizeof(dirStr[0])) - 2, _L(MOVIE_INFO_DIRECTORY), tempDirStr);
		dirStr[(sizeof(dirStr) / sizeof(dirStr[0])) - 1] = 0;

		switch(getInfoResult)
		{
			default:
				SetWindowText(GetDlgItem(hDlg, IDC_PLAYWARN), TEXT(""));
				SetWindowText(GetDlgItem(hDlg, IDC_MOVIE_METADATA), TEXT(""));
				break;
			case FILE_NOT_FOUND:
				SetWindowText(GetDlgItem(hDlg, IDC_PLAYWARN), MOVIE_ERR_NOT_FOUND_SHORT);
				SetWindowText(GetDlgItem(hDlg, IDC_MOVIE_METADATA), MOVIE_ERR_NOT_FOUND);
				break;
			case WRONG_FORMAT:
				SetWindowText(GetDlgItem(hDlg, IDC_PLAYWARN), MOVIE_ERR_WRONG_FORMAT_SHORT);
				SetWindowText(GetDlgItem(hDlg, IDC_MOVIE_METADATA), MOVIE_ERR_WRONG_FORMAT);
				break;
			case WRONG_VERSION:
				SetWindowText(GetDlgItem(hDlg, IDC_PLAYWARN), MOVIE_ERR_WRONG_VERSION_SHORT);
				SetWindowText(GetDlgItem(hDlg, IDC_MOVIE_METADATA), MOVIE_ERR_WRONG_VERSION);
				break;
		}
		SetWindowText(GetDlgItem(hDlg, IDC_LABEL_MOVIEINFOBOX), MOVIE_LABEL_ERRORINFO);

		EnableWindow(GetDlgItem(hDlg, IDC_READONLY), FALSE);
		EnableWindow(GetDlgItem(hDlg, IDC_DISPLAY_INPUT), FALSE);
		SendDlgItemMessage(hDlg,IDC_READONLY,BM_SETCHECK,BST_UNCHECKED,0);
		SendDlgItemMessage(hDlg,IDC_DISPLAY_INPUT,BM_SETCHECK,BST_UNCHECKED,0);


		{
			SendDlgItemMessage(hDlg,IDC_ALLOWLEFTRIGHT,BM_SETCHECK, Settings.UpAndDown ? (WPARAM)BST_CHECKED : (WPARAM)BST_UNCHECKED, 0);
			SendDlgItemMessage(hDlg,IDC_SYNC_TO_SOUND_CPU,BM_SETCHECK, Settings.SoundSync ? (WPARAM)BST_CHECKED : (WPARAM)BST_UNCHECKED, 0);
		}

		{
			TCHAR str [256];

			// no movie loaded
			SetWindowText(GetDlgItem(hDlg, IDC_MOVIEROMINFO), dirStr);

			MovieRomInfoText(str, 256, MOVIE_INFO_CURRENTROM, Memory.ROMCRC32, Memory.ROMName, false);
			SetWindowText(GetDlgItem(hDlg, IDC_CURRENTROMINFO), str);
		}

		EnableWindow(GetDlgItem(hDlg, IDOK), FALSE);
	}

}

INT_PTR CALLBACK DlgOpenMovie(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	static OpenMovieParams* op=NULL;
	static TCHAR movieDirectory [MAX_PATH];

	switch(msg)
	{
	case WM_INITDIALOG:
		LocalizeDialog(hDlg);
		WinRefreshDisplay();
		{
			SetCurrentDirectory(S9xGetDirectoryT(DEFAULT_DIR));
			_tfullpath (movieDirectory, GUI.MovieDir, MAX_PATH);
			_tmkdir(movieDirectory);
			SetCurrentDirectory(movieDirectory);

			op=(OpenMovieParams*)lParam;

			// get default filename
			if(Memory.ROMFilename[0]!='\0')
			{
				static TCHAR filename [_MAX_PATH + 1];
				TCHAR drive [_MAX_DRIVE + 1];
				TCHAR dir [_MAX_DIR + 1];
				TCHAR fname [_MAX_FNAME + 1];
				TCHAR ext [_MAX_EXT + 1];
				_tsplitpath (_tFromChar(Memory.ROMFilename.c_str()), drive, dir, fname, ext);
				_tmakepath (filename, TEXT(""), TEXT(""), fname, TEXT("smv"));
				SetWindowText(GetDlgItem(hDlg, IDC_MOVIE_PATH), filename);
				set_movieinfo(filename, hDlg);
			}
			else
			{
				set_movieinfo(TEXT(""), hDlg);
			}

			SendDlgItemMessage(hDlg,IDC_READONLY,BM_SETCHECK,GUI.MovieReadOnly ? BST_CHECKED : BST_UNCHECKED,0);

			SetDlgItemText(hDlg,IDC_LABEL_STARTSETTINGS, MOVIE_LABEL_STARTSETTINGS);
			SetDlgItemText(hDlg,IDC_LABEL_CONTROLLERSETTINGS, MOVIE_LABEL_CONTSETTINGS);
			SetDlgItemText(hDlg,IDC_LABEL_SYNCSETTINGS, MOVIE_LABEL_SYNCSETTINGS);
		}
		return true;

	case WM_COMMAND:
		{
			switch(LOWORD(wParam))
			{
			case IDC_BROWSE_MOVIE:
				{
					OPENFILENAME  ofn;
					TCHAR  szFileName[MAX_PATH];

					szFileName[0] = TEXT('\0');

					memset( (LPVOID)&ofn, 0, sizeof(OPENFILENAME) );
					ofn.lStructSize = sizeof(OPENFILENAME);
					ofn.hwndOwner = hDlg;
					ofn.lpstrFilter = MOVIE_FILETYPE_DESCRIPTION TEXT("\0*.smv\0") FILE_INFO_ANY_FILE_TYPE TEXT("\0*.*\0\0");
					ofn.lpstrFile = szFileName;
					ofn.lpstrDefExt = TEXT("smv");
					ofn.nMaxFile = MAX_PATH;
					ofn.Flags = OFN_HIDEREADONLY | OFN_FILEMUSTEXIST; // hide previously-ignored read-only checkbox (the real read-only box is in the open-movie dialog itself)
					ofn.lpstrInitialDir = movieDirectory;
					if(GetOpenFileName( &ofn ))
					{
						SetWindowText(GetDlgItem(hDlg, IDC_MOVIE_PATH), szFileName);

						if(!GUI.LockDirectories)
						{
							TCHAR temp [256];
							GetCurrentDirectory(MAX_PATH, temp);
							absToRel(GUI.MovieDir, temp, S9xGetDirectoryT(DEFAULT_DIR));
						}

						set_movieinfo(szFileName, hDlg);
					}
					SetCurrentDirectory(movieDirectory);
				}
				return true;

			case IDC_MOVIE_PATH:
				{
					TCHAR  szFileName[MAX_PATH];
					GetWindowText(GetDlgItem(hDlg, IDC_MOVIE_PATH), szFileName, MAX_PATH);
					set_movieinfo(szFileName, hDlg);
				}
				break;

			case IDOK:
				{
					if(BST_CHECKED==SendDlgItemMessage(hDlg, IDC_READONLY, BM_GETCHECK,0,0))
					{
						op->ReadOnly=TRUE;
						GUI.MovieReadOnly=TRUE;
					}
					else
						GUI.MovieReadOnly=FALSE;
					if(BST_CHECKED==SendDlgItemMessage(hDlg, IDC_DISPLAY_INPUT, BM_GETCHECK,0,0))
						op->DisplayInput=TRUE;
					GetDlgItemText(hDlg, IDC_MOVIE_PATH, op->Path, MAX_PATH);
					SetCurrentDirectory(movieDirectory);
				}
				EndDialog(hDlg, 1);
				return true;

			case IDCANCEL:
				EndDialog(hDlg, 0);
				return true;

			default:
				break;
			}
		}

	default:
		return false;
	}
}

// checks if the currently loaded ROM has an SRAM file in the saves directory that we have write access to
static bool existsSRAM ()
{
  return(!access(S9xGetFilename(".srm", SRAM_DIR).c_str(), R_OK | W_OK));
}

INT_PTR CALLBACK DlgCreateMovie(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	static OpenMovieParams* op=NULL;
	static TCHAR movieDirectory [MAX_PATH];

	switch(msg)
	{
	case WM_INITDIALOG:
		LocalizeDialog(hDlg);
		{
			WinRefreshDisplay();
			SetCurrentDirectory(S9xGetDirectoryT(DEFAULT_DIR));
			_tfullpath (movieDirectory, GUI.MovieDir, MAX_PATH);
			_tmkdir(movieDirectory);
			SetCurrentDirectory(movieDirectory);

			// have to save here or the SRAM file might not exist when we check for it
			// (which would cause clear SRAM option to not work)
			Memory.SaveSRAM(S9xGetFilename (".srm", SRAM_DIR).c_str());


			op=(OpenMovieParams*)lParam;

			SendDlgItemMessage(hDlg,IDC_RECORD_RESET,BM_SETCHECK,BST_UNCHECKED,0);

			int i;
			for(i=1; i<5; ++i)
			{
				SendDlgItemMessage(hDlg,IDC_JOY1+i,BM_SETCHECK,BST_UNCHECKED,0);
			}
			SendDlgItemMessage(hDlg,IDC_JOY1,BM_SETCHECK,BST_CHECKED,0);

			// get default filename
			if(Memory.ROMFilename[0]!='\0')
			{
				static TCHAR filename [_MAX_PATH + 1];
				TCHAR drive [_MAX_DRIVE + 1];
				TCHAR dir [_MAX_DIR + 1];
				TCHAR fname [_MAX_FNAME + 1];
				TCHAR ext [_MAX_EXT + 1];
				_tsplitpath (_tFromChar(Memory.ROMFilename.c_str()), drive, dir, fname, ext);
				_tmakepath (filename, TEXT(""), TEXT(""), fname, TEXT("smv"));
				SetWindowText(GetDlgItem(hDlg, IDC_MOVIE_PATH), filename);
			}

			//EnableWindow(GetDlgItem(hDlg, IDC_SYNC_TO_SOUND_CPU), Settings.SoundDriver<1||Settings.SoundDriver>3); // can't sync sound to CPU unless using "Snes9x DirectSound" driver

			SendDlgItemMessage(hDlg,IDC_RECORD_RESET,BM_SETCHECK, (WPARAM)(GUI.MovieStartFromReset ? BST_CHECKED : BST_UNCHECKED), 0);
			SendDlgItemMessage(hDlg,IDC_RECORD_NOW,BM_SETCHECK, (WPARAM)(GUI.MovieStartFromReset ? BST_UNCHECKED : BST_CHECKED), 0);
			if(existsSRAM())
			{
				EnableWindow(GetDlgItem(hDlg, IDC_CLEARSRAM), GUI.MovieStartFromReset);
				SendDlgItemMessage(hDlg,IDC_CLEARSRAM,BM_SETCHECK, (WPARAM)(GUI.MovieClearSRAM ? BST_CHECKED : BST_UNCHECKED), 0);
			}
			else
			{
				EnableWindow(GetDlgItem(hDlg, IDC_CLEARSRAM), false);
				SendDlgItemMessage(hDlg,IDC_CLEARSRAM,BM_SETCHECK, (WPARAM)BST_CHECKED, 0);
			}

			SetDlgItemText(hDlg,IDC_LABEL_STARTSETTINGS, MOVIE_LABEL_STARTSETTINGS);
			SetDlgItemText(hDlg,IDC_LABEL_CONTROLLERSETTINGS, MOVIE_LABEL_CONTSETTINGS);
			SetDlgItemText(hDlg,IDC_LABEL_SYNCSETTINGS, MOVIE_LABEL_SYNCSETTINGS);
		}
		return true;

	case WM_COMMAND:
		{
			switch(LOWORD(wParam))
			{
			case IDC_BROWSE_MOVIE:
				{
					OPENFILENAME  ofn;
					TCHAR  szFileName[MAX_PATH];

					szFileName[0] = TEXT('\0');

					memset( (LPVOID)&ofn, 0, sizeof(OPENFILENAME) );
					ofn.lStructSize = sizeof(OPENFILENAME);
					ofn.hwndOwner = hDlg;
					ofn.lpstrFilter = MOVIE_FILETYPE_DESCRIPTION TEXT("\0*.smv\0") FILE_INFO_ANY_FILE_TYPE TEXT("\0*.*\0\0");
					ofn.lpstrFile = szFileName;
					ofn.lpstrDefExt = TEXT("smv");
					ofn.nMaxFile = MAX_PATH;
					ofn.Flags = OFN_HIDEREADONLY | OFN_OVERWRITEPROMPT;
					ofn.lpstrInitialDir = movieDirectory;
					if(GetSaveFileName( &ofn ))
					{
						SetWindowText(GetDlgItem(hDlg, IDC_MOVIE_PATH), szFileName);

						if(!GUI.LockDirectories)
						{
							TCHAR temp [256];
							GetCurrentDirectory(MAX_PATH, temp);
							absToRel(GUI.MovieDir, temp, S9xGetDirectoryT(DEFAULT_DIR));
						}
					}
					SetCurrentDirectory(movieDirectory);
				}
				return true;

			case IDOK:
				{
					GetDlgItemText(hDlg, IDC_MOVIE_PATH, op->Path, MAX_PATH);
					GetDlgItemTextW(hDlg, IDC_MOVIE_METADATA, op->Metadata, MOVIE_MAX_METADATA);
					int i;
					for(i=wcslen(op->Metadata); i<32; i++)
						wcscat(op->Metadata, L" ");
					op->ControllersMask=0;
					op->Opts=0;
					for(i=0; i<5; ++i) // TODO: should we even bother with 8-controller recording? right now there are only 5 controller buttons in the dialog, so...
					{
						if(BST_CHECKED==SendDlgItemMessage(hDlg, IDC_JOY1+i, BM_GETCHECK,0,0))
							op->ControllersMask |= (1<<i);
					}
					if(BST_CHECKED==SendDlgItemMessage(hDlg, IDC_RECORD_RESET, BM_GETCHECK,0,0))
					{
						op->Opts |= MOVIE_OPT_FROM_RESET;
						GUI.MovieStartFromReset = TRUE;
					}
					else
						GUI.MovieStartFromReset = FALSE;

					op->SyncFlags = MOVIE_SYNC_DATA_EXISTS | MOVIE_SYNC_HASROMINFO;

					if(IsDlgButtonChecked(hDlg, IDC_CLEARSRAM) && IsDlgButtonChecked(hDlg, IDC_RECORD_RESET) && existsSRAM())
					{
						GUI.MovieClearSRAM = TRUE;
						remove(S9xGetFilename (".srm", SRAM_DIR).c_str()); // delete SRAM if it exists (maybe unnecessary?)
						remove(S9xGetFilename (".srm", ROMFILENAME_DIR).c_str());
						Memory.LoadSRAM(S9xGetFilename (".srm", SRAM_DIR).c_str()); // refresh memory (hard reset)
					}
					else if(!IsDlgButtonChecked(hDlg, IDC_CLEARSRAM) && IsDlgButtonChecked(hDlg, IDC_RECORD_RESET) && existsSRAM())
					{
						GUI.MovieClearSRAM = FALSE;
					}
					SetCurrentDirectory(movieDirectory);
				}
				EndDialog(hDlg, 1);
				return true;

			case IDCANCEL:
				EndDialog(hDlg, 0);
				return true;

			case IDC_RECORD_NOW:
				if(existsSRAM())
				{
					EnableWindow(GetDlgItem(hDlg, IDC_CLEARSRAM), false);
				}
				break;

			case IDC_RECORD_RESET:
				if(existsSRAM())
				{
					EnableWindow(GetDlgItem(hDlg, IDC_CLEARSRAM), true);
				}
				break;

			default:
				break;
			}
		}

	default:
		return false;
	}
}



// MYO
void S9xHandlePortCommand(s9xcommand_t cmd, int16 data1, int16 data2)
{
	return;
}

const char * S9xStringInput(const char *msg)
{
	return NULL;
}

void S9xToggleSoundChannel (int c)
{
	if (c == 8)
	{
		GUI.SoundChannelEnable = 255;
		g_wave_speaker_on = true;
		// Enable All means audibly all-on: drop any engaged viewer solo
		// too, or the solo mask would keep everything else silent.
		AudioWaveClearSolo();
	}
    else
		GUI.SoundChannelEnable ^= 1 << c;

	// Channels 1-4 double as the GB APU's CH1-CH4 (pulse A, pulse B, wave,
	// noise) so the menu also works for GB/SGB games. The waveform viewer
	// can retarget GUI.GBChannelEnable independently; the menu is the blunt
	// tool and re-syncs it to the SPC low bits. Pushing goes through the
	// composite apply so an engaged viewer solo stays respected.
	GUI.GBChannelEnable = GUI.SoundChannelEnable & 0x0F;
	AudioWaveApplyAudibility();
}

bool S9xPollButton(uint32 id, bool *pressed){
	if(S9xMoviePlaying())
		return false;

	*pressed = false;

#define CHECK_KEY(controller, button) (!S9xGetState(Joypad[controller].button) || (GUI.AllowMultipleBindings && (!S9xGetState(JoypadExtra[controller].button[0]) || !S9xGetState(JoypadExtra[controller].button[1]) || !S9xGetState(JoypadExtra[controller].button[2]))) || (ToggleJoypadStorage[controller].button && !TurboToggleJoypadStorage[controller].button) || (IPPU.TotalEmulatedFrames%2 == ToggleJoypadStorage[controller].button && TurboToggleJoypadStorage[controller].button))

	extern bool S9xGetState (WORD KeyIdent);
	if (id & k_MO)	// mouse
	{
		switch (id & 0xFF)
		{
			case 0: *pressed = GUI.MouseButtons & 1 /* Left */ || ((id & k_C1) && (CHECK_KEY(0,A) || CHECK_KEY(0,L))) || ((id & k_C2) && (CHECK_KEY(1,A) || CHECK_KEY(1,L))); break;
			case 1: *pressed = GUI.MouseButtons & 2 /* Right */ || ((id & k_C1) && (CHECK_KEY(0,B) || CHECK_KEY(0,R))) || ((id & k_C2) && (CHECK_KEY(1,B) || CHECK_KEY(1,R))); break;
		}
	}
	else
	if (id & k_SS)	// superscope
	{
		switch (id & 0xFF)
		{
			case 0:	*pressed = GUI.MouseX <= 0 || GUI.MouseY <= 0 || GUI.MouseX >= IPPU.RenderedScreenWidth || GUI.MouseY >= ((IPPU.RenderedScreenHeight> 256) ? SNES_HEIGHT_EXTENDED<<1 : SNES_HEIGHT_EXTENDED) || CHECK_KEY(1,X); break;
			case 2:	*pressed = (GUI.MouseButtons & 2) /* Right */ || CHECK_KEY(1,B) || CHECK_KEY(1,R) ; break;
			case 3:	*pressed = (GUI.MouseButtons & 4) /* Middle */ || GUI.superscope_turbo || CHECK_KEY(1,Y);	GUI.superscope_turbo=0; GUI.MouseButtons &= ~4; break;
			case 4:	*pressed =                                        GUI.superscope_pause || CHECK_KEY(1,Start) || CHECK_KEY(1,Select);	break;
			case 1:	*pressed = (GUI.MouseButtons & 1) /* Left */ || CHECK_KEY(1,A) || CHECK_KEY(1,L); break;
		}
	}
	else
	if (id & k_LG)	// justifier
	{
		if (id & k_C1)
		{
			switch (id & 0xFF)
			{
				case 0:	*pressed = GUI.MouseX <= 0 || GUI.MouseY <= 0 || GUI.MouseX >= IPPU.RenderedScreenWidth || GUI.MouseY >= ((IPPU.RenderedScreenHeight> 256) ? SNES_HEIGHT_EXTENDED<<1 : SNES_HEIGHT_EXTENDED) || CHECK_KEY(0,X) || CHECK_KEY(0,Start); break;
				case 1:	*pressed = GUI.MouseButtons & 1 /* Left */  || CHECK_KEY(0,A) || CHECK_KEY(0,L); break;
				case 2: *pressed = GUI.MouseButtons & 2 /* Right */  || CHECK_KEY(1,B) || CHECK_KEY(1,R); break;
			}
		}
		else
		{
			switch (id & 0xFF)
			{
				case 0: *pressed = CHECK_KEY(1,Start) /* 2p Start */  || CHECK_KEY(1,X); break;
				case 1:	*pressed = CHECK_KEY(1,A) /* 2p A */ || CHECK_KEY(1,L); break;
				case 2: *pressed = CHECK_KEY(1,B) /* 2p B */ || CHECK_KEY(1,R); break;
			}
		}
	}
	else
	if (id & k_RF)	// macsrifle
	{
		switch (id & 0xFF)
		{
			case 0:	*pressed = (GUI.MouseButtons & 1) /* Left */ || CHECK_KEY(1,A) || CHECK_KEY(1,L); break;
		}
	}

	return (true);
}

// ??? NYI
bool S9xPollAxis(uint32 id, int16 *value){
    return false;
}

bool S9xPollPointer(uint32 id, int16 *x, int16 *y){
	if(S9xMoviePlaying())
		return false;

	if (id & k_PT)
	{
		*x = GUI.MouseX;
		*y = GUI.MouseY;
	}
	else
		*x = *y = 0;
	return (true);
}

// adjusts settings based on ROM that was just loaded
void S9xPostRomInit()
{
	// "Cheats are on" message if cheats are on and active,
	// to make it less likely that someone will think there is some bug because of
	// a lingering cheat they don't realize is on
	if (Settings.ApplyCheats)
	{
		S9xCheatsEnable();
		extern struct SCheatData Cheat;
	    for (uint32 i = 0; i < Cheat.group.size(); i++)
		{
	        if (Cheat.group[i].enabled)
			{
				char String2 [1024];
				sprintf(String2, "(CHEATS ARE ON!) %s", String);
				strncpy(String, String2, 512);
				break;
			}
		}
	}

	if(!S9xMovieActive() && !startingMovie)
	{
		// revert previously forced control
        if(GUI.ControlForced!=0xff) {
			GUI.ControllerOption = GUI.ControlForced;
            ChangeInputDevice();
        }
		int prevController = GUI.ControllerOption;
		GUI.ValidControllerOptions = 0xFFFF;

		// auto-joypad2 creates fast menu flicker
		if (!Settings.DisableGameSpecificHacks)
		{
			if(strncmp(Memory.ROMName, "MAC:Basic Rifle", 15) == 0)
			{
				GUI.ControllerOption = SNES_MACSRIFLE;

				ChangeInputDevice();
			}
		}

		// NSRT controller settings
		if (!strncmp((const char *)Memory.NSRTHeader+24, "NSRT", 4))
		{
			switch(Memory.NSRTHeader[29])
			{
				default: // unknown or unsupported
					break;
				case 0x00: // Gamepad / Gamepad
					GUI.ControllerOption = SNES_JOYPAD;
					GUI.ValidControllerOptions = (1<<SNES_JOYPAD);
					break;
				case 0x10: // Mouse / Gamepad
					GUI.ControllerOption = SNES_MOUSE;
					GUI.ValidControllerOptions = (1<<SNES_MOUSE);
					break;
				case 0x20: // Mouse_or_Gamepad / Gamepad
					if(GUI.ControllerOption == SNES_MOUSE_SWAPPED)
						GUI.ControllerOption = SNES_MOUSE;
					if(GUI.ControllerOption != SNES_MOUSE)
						GUI.ControllerOption = SNES_JOYPAD;
					GUI.ValidControllerOptions = (1<<SNES_JOYPAD) | (1<<SNES_MOUSE);
					break;
				case 0x01: // Gamepad / Mouse
					GUI.ControllerOption = SNES_MOUSE_SWAPPED;
					GUI.ValidControllerOptions = (1<<SNES_MOUSE_SWAPPED);
					break;
				case 0x22: // Mouse_or_Gamepad / Mouse_or_Gamepad
					if(GUI.ControllerOption != SNES_MOUSE && GUI.ControllerOption != SNES_MOUSE_SWAPPED)
						GUI.ControllerOption = SNES_JOYPAD;
					GUI.ValidControllerOptions = (1<<SNES_JOYPAD) | (1<<SNES_MOUSE) | (1<<SNES_MOUSE_SWAPPED);
					break;
				case 0x03: // Gamepad / Superscope
					GUI.ControllerOption = SNES_SUPERSCOPE;
					GUI.ValidControllerOptions = (1<<SNES_SUPERSCOPE);
					break;
				case 0x04: // Gamepad / Gamepad_or_Superscope
					if(GUI.ControllerOption == SNES_JUSTIFIER || GUI.ControllerOption == SNES_JUSTIFIER_2)
						GUI.ControllerOption = SNES_SUPERSCOPE;
					if(GUI.ControllerOption != SNES_SUPERSCOPE)
						GUI.ControllerOption = SNES_JOYPAD;
					GUI.ValidControllerOptions = (1<<SNES_JOYPAD) | (1<<SNES_SUPERSCOPE);
					break;
				case 0x05: // Gamepad / Justifier
					if(GUI.ControllerOption != SNES_JUSTIFIER_2)
						GUI.ControllerOption = SNES_JUSTIFIER;
					GUI.ValidControllerOptions = (1<<SNES_JUSTIFIER) | (1<<SNES_JUSTIFIER_2);
					break;
				case 0x06: // Gamepad / Multitap_or_Gamepad
					GUI.ControllerOption = SNES_MULTIPLAYER5;
					GUI.ValidControllerOptions = (1<<SNES_MULTIPLAYER5) | (1<<SNES_JOYPAD);
					break;
				case 0x66: // Multitap_or_Gamepad / Multitap_or_Gamepad
					GUI.ControllerOption = SNES_MULTIPLAYER8;
					GUI.ValidControllerOptions = (1<<SNES_MULTIPLAYER8) | (1<<SNES_MULTIPLAYER5) | (1<<SNES_JOYPAD);
					break;
				case 0x24: // Gamepad_or_Mouse / Gamepad_or_Superscope
					if(GUI.ControllerOption == SNES_JUSTIFIER || GUI.ControllerOption == SNES_JUSTIFIER_2)
						GUI.ControllerOption = SNES_SUPERSCOPE;
					if(GUI.ControllerOption != SNES_SUPERSCOPE && GUI.ControllerOption != SNES_MOUSE)
						GUI.ControllerOption = SNES_JOYPAD;
					GUI.ValidControllerOptions = (1<<SNES_JOYPAD) | (1<<SNES_MOUSE) | (1<<SNES_SUPERSCOPE);
					break;
				case 0x27: // Gamepad_or_Mouse / Gamepad_or_Mouse_or_Superscope
					if(GUI.ControllerOption == SNES_JUSTIFIER || GUI.ControllerOption == SNES_JUSTIFIER_2)
						GUI.ControllerOption = SNES_SUPERSCOPE;
					if(GUI.ControllerOption != SNES_SUPERSCOPE && GUI.ControllerOption != SNES_MOUSE && GUI.ControllerOption != SNES_MOUSE_SWAPPED)
						GUI.ControllerOption = SNES_JOYPAD;
					GUI.ValidControllerOptions = (1<<SNES_JOYPAD) | (1<<SNES_MOUSE) | (1<<SNES_MOUSE_SWAPPED) | (1<<SNES_SUPERSCOPE);
					break;
				case 0x08: // Gamepad / Mouse_or_Multitap_or_Gamepad
					if(GUI.ControllerOption == SNES_MOUSE)
						GUI.ControllerOption = SNES_MOUSE_SWAPPED;
					if(GUI.ControllerOption == SNES_MULTIPLAYER8)
						GUI.ControllerOption = SNES_MULTIPLAYER5;
					if(GUI.ControllerOption != SNES_MULTIPLAYER5 && GUI.ControllerOption != SNES_MOUSE_SWAPPED)
						GUI.ControllerOption = SNES_JOYPAD;
					GUI.ValidControllerOptions = (1<<SNES_MOUSE_SWAPPED) | (1<<SNES_MULTIPLAYER5) | (1<<SNES_JOYPAD);
					break;
			}
			ChangeInputDevice();
		}

		// update menu and remember what (if anything) the control was forced from
		GUI.ControlForced = prevController;
	}

	// reset fast-forward and other input-related GUI state
	Settings.TurboMode = FALSE;
	GUI.superscope_turbo = 0;
	GUI.superscope_pause = 0;
	GUI.MouseButtons = 0;
	GUI.MouseX = 0;
	GUI.MouseY = 0;
	GUI.TurboMask = 0;
	GUI.FrameAdvanceJustPressed = 0;

	// black out the screen
 	for (uint32 y = 0; y < (uint32)IPPU.RenderedScreenHeight; y++)
		memset(GFX.Screen + y * GFX.RealPPL, 0, GFX.RealPPL*2);
}

std::wstring GetDlgItemTextWstring(HWND hDlg, int nIDDlgItem)
{
    return GetTextWstring(GetDlgItem(hDlg, nIDDlgItem));
}

std::wstring GetTextWstring(HWND hWnd)
{
    int text_length = GetWindowTextLength(hWnd);
    std::wstring edit_text(text_length + 1, 0);
    GetWindowText(hWnd, edit_text.data(), text_length + 1);
    edit_text.resize(text_length); // need to resize, otherwise length is +1 and string contains terminator
    return edit_text;
}

