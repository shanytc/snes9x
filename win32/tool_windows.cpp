// Tool windows: the table every tool comes from, the tabbed Tool Window that
// can hold them, their layout when resized, and reopening them at launch.

#include <windows.h>
#include <commctrl.h>
#include <windowsx.h>
#include <tchar.h>
#include <algorithm>
#include <climits>
#include <deque>
#include <string>
#include <vector>

#include "tool_windows.h"
#include "wsnes9x.h"
#include "wlanguage.h"
#include "wlocale.h"
#include "wlua.h"
#include "rsrc/resource.h"
#include "debug_viewer_common.h"
#include "debug_viewer_export.h"
#include "CVRAMViewerDlg.h"
#include "CTilemapViewerDlg.h"
#include "CSpriteViewerDlg.h"
#include "CGBTileViewerDlg.h"
#include "CGBTilemapViewerDlg.h"
#include "CGBSpriteViewerDlg.h"
#include "CHexEditorDlg.h"
#include "../snes9x.h"
#include "../display.h"
#include "../memdomains.h"
#ifdef RETROACHIEVEMENTS_SUPPORT
#include "../retroachievements.h"
#endif

extern HINSTANCE g_hInst;

HWND WinCreateCheatEditorDialog(HWND owner);   // wsnes9x.cpp
HWND WinCreateCheatSearchDialog(HWND owner);

static_assert(TOOL_HOTKEY_COUNT <= TOOL_HOTKEY_SLOTS, "CustomKeys.Tools needs more slots");
static_assert(ID_TOOLS_OPEN_FIRST + TOOL_COUNT <= ID_TOOLS_OPEN_LAST + 1, "Tools menu ids");
static_assert(ID_TOOLS_TAB_FIRST + TOOL_COUNT <= ID_TOOLS_TAB_LAST + 1, "Tool Window Tabs ids");

namespace {

enum ToolNeeds { NEEDS_NOTHING, NEEDS_GAME, NEEDS_GAME_WINDOWED, NEEDS_SNES, NEEDS_GB };

// How a control follows the window's right and bottom edges.
enum { A_MOVE_X = 1, A_SIZE_X = 2, A_MOVE_Y = 4, A_SIZE_Y = 8 };
struct ToolAnchor { int id; int flags; };

struct ToolDesc {
	const char  *configKey;      // config names <key>:Left, <key>:Open, ...
	const TCHAR *menuText;
	const TCHAR *hotkeyLabel;
	UINT         command;        // WM_COMMAND that opens it, with that path's checks
	ToolNeeds    needs;
	int          group;          // the Tools menu separates groups
	HWND       (*create)(HWND owner);   // creates it hidden
	HWND       (*window)();      // a tool that keeps its own window (and place): that window
	sDialogPos  *pos;            // NULL: the tool keeps its own place
	bool         resizable;
	bool         dockable;
	bool         cheat;          // not reopened in hardcore mode
	const ToolAnchor *anchors;   // NULL: fixed size, or it lays itself out
	int          anchorCount;
	int          rightPanelDlu;  // controls from this x (dialog units) keep to the right edge
	SCustomKey      *key;        // NULL: CustomKeys.Tools[tool]
	SCustomKeyExtra *keyExtra;
	const char  *hotkeyConfig;   // config name of a CustomKeys.Tools key
	UINT         extraCommand;   // a command of the tool's, on the menu below it (0: none)
	const TCHAR *extraText;
};

HWND CreateLua(HWND)
{
	return WinLuaCreateWindow();
}

const ToolAnchor kTileAnchors[]      = { { IDC_VRAMV_CANVAS, A_SIZE_X | A_SIZE_Y } };
const ToolAnchor kTilemapAnchors[]   = { { IDC_TMV_CANVAS, A_SIZE_X | A_SIZE_Y }, { IDC_TMV_INFO, A_SIZE_Y } };
const ToolAnchor kSpriteAnchors[]    = { { IDC_SPV_SCREEN, A_SIZE_X }, { IDC_SPV_LIST, A_SIZE_X | A_SIZE_Y },
                                         { IDC_SPV_DETAILS, A_MOVE_X | A_SIZE_Y } };
const ToolAnchor kGBTileAnchors[]    = { { IDC_GBTV_CANVAS, A_SIZE_X | A_SIZE_Y } };
const ToolAnchor kGBTilemapAnchors[] = { { IDC_GBMV_CANVAS, A_SIZE_X | A_SIZE_Y } };
const ToolAnchor kGBSpriteAnchors[]  = { { IDC_GBSV_CANVAS, A_SIZE_X | A_SIZE_Y } };
const ToolAnchor kHexAnchors[]       = { { IDC_HEX_GRID, A_SIZE_X | A_SIZE_Y }, { IDC_HEX_STATUS, A_MOVE_Y | A_SIZE_X } };
#define ANCHORS(a) a, (int)_countof(a)

// The tools, in Tools menu order. Add a row (and a ToolId) for a new tool.
const ToolDesc kTools[TOOL_COUNT] = {
	// The cheat editor lays itself out; Cheat Search is fixed.
	{ "CheatEditor", TOOLS_MENU_CHEAT_EDITOR, HOTKEYS_TOOL_CHEAT_EDITOR, ID_CHEAT_ENTER,
	  NEEDS_GAME, 0, WinCreateCheatEditorDialog, NULL, &GUI.cheatEditorPos, true, true, true,
	  NULL, 0, 0, &CustomKeys.CheatEditorDialog, &CustomKeysExtra.CheatEditorDialog, NULL },
	{ "CheatSearch", TOOLS_MENU_CHEAT_SEARCH, HOTKEYS_TOOL_CHEAT_SEARCH, ID_CHEAT_SEARCH,
	  NEEDS_GAME_WINDOWED, 0, WinCreateCheatSearchDialog, NULL, &GUI.cheatSearchPos, false, true, true,
	  NULL, 0, 0, &CustomKeys.CheatSearchDialog, &CustomKeysExtra.CheatSearchDialog, NULL,
	  ID_CHEAT_APPLY, TOOLS_MENU_APPLY_CHEATS },
	{ "TileViewer", TOOLS_MENU_TILE_VIEWER, HOTKEYS_TOOL_TILE_VIEWER, ID_DEBUG_VRAM_VIEWER,
	  NEEDS_SNES, 1, WinCreateVRAMViewerDialog, NULL, &GUI.vramViewerPos, true, true, false,
	  ANCHORS(kTileAnchors), 0, NULL, NULL, "ToolTileViewer" },
	{ "TilemapViewer", TOOLS_MENU_TILEMAP_VIEWER, HOTKEYS_TOOL_TILEMAP_VIEWER, ID_DEBUG_TILEMAP_VIEWER,
	  NEEDS_SNES, 1, WinCreateTilemapViewerDialog, NULL, &GUI.tilemapViewerPos, true, true, false,
	  ANCHORS(kTilemapAnchors), 0, NULL, NULL, "ToolTilemapViewer" },
	{ "SpriteViewer", TOOLS_MENU_SPRITE_VIEWER, HOTKEYS_TOOL_SPRITE_VIEWER, ID_DEBUG_SPRITE_VIEWER,
	  NEEDS_SNES, 1, WinCreateSpriteViewerDialog, NULL, &GUI.spriteViewerPos, true, true, false,
	  ANCHORS(kSpriteAnchors), 272, NULL, NULL, "ToolSpriteViewer" },
	{ "GBTileViewer", TOOLS_MENU_GB_TILE_VIEWER, HOTKEYS_TOOL_GB_TILE_VIEWER, ID_DEBUG_GB_TILE_VIEWER,
	  NEEDS_GB, 2, WinCreateGBTileViewerDialog, NULL, &GUI.gbTileViewerPos, true, true, false,
	  ANCHORS(kGBTileAnchors), 0, NULL, NULL, "ToolGBTileViewer" },
	{ "GBTilemapViewer", TOOLS_MENU_GB_TILEMAP_VIEWER, HOTKEYS_TOOL_GB_TILEMAP_VIEWER, ID_DEBUG_GB_TILEMAP_VIEWER,
	  NEEDS_GB, 2, WinCreateGBTilemapViewerDialog, NULL, &GUI.gbTilemapViewerPos, true, true, false,
	  ANCHORS(kGBTilemapAnchors), 0, NULL, NULL, "ToolGBTilemapViewer" },
	{ "GBSpriteViewer", TOOLS_MENU_GB_SPRITE_VIEWER, HOTKEYS_TOOL_GB_SPRITE_VIEWER, ID_DEBUG_GB_SPRITE_VIEWER,
	  NEEDS_GB, 2, WinCreateGBSpriteViewerDialog, NULL, &GUI.gbSpriteViewerPos, true, true, false,
	  ANCHORS(kGBSpriteAnchors), 0, NULL, NULL, "ToolGBSpriteViewer" },
	{ "HexEditor", TOOLS_MENU_HEX_EDITOR, HOTKEYS_TOOL_HEX_EDITOR, ID_DEBUG_HEX_EDITOR,
	  NEEDS_GAME, 3, WinCreateHexEditorDialog, NULL, &GUI.hexEditorPos, true, true, false,
	  ANCHORS(kHexAnchors), 0, NULL, NULL, "ToolHexEditor" },
	// Its own place and close (it hides); as a tab, its menu bar shows on the Tool Window.
	{ "LuaScripting", TOOLS_MENU_LUA_SCRIPTING, HOTKEYS_TOOL_LUA_SCRIPTING, ID_FILE_LUA,
	  NEEDS_NOTHING, 4, CreateLua, WinLuaWindow, NULL, true, true, false,
	  NULL, 0, 0, NULL, NULL, "ToolLuaScripting", ID_FILE_LUA_STOP_ALL, TOOLS_MENU_STOP_ALL_SCRIPTS },
};

struct LayoutChild { HWND hwnd; RECT rc; int flags; };

struct ToolState {
	HWND hwnd = NULL;
	bool docked = false;
	bool inToolWindow = false;   // config: it opens in the Tool Window
	int tabOrder = -1;           // config: its place among the tabs (-1: the Tools menu's)
	bool open = false;           // config: it was open when the emulator closed
	bool pending = false;        // reopens once what it shows is loaded
	LONG_PTR floatStyle = 0, floatExStyle = 0;
	HMENU menu = NULL;           // its menu bar, on the Tool Window while it is a tab
	RECT floatRect = {};         // a tool keeping its own place: where it floated
	SIZE initClient = {}, minClient = {};
	std::vector<LayoutChild> layout;
};

ToolState  s_tools[TOOL_COUNT];
bool       s_keepAbove = false;
bool       s_reopen = true;
HWND       s_dock = NULL, s_dockTabs = NULL;
HFONT      s_tabFont = NULL;
sDialogPos s_dockPos = { SDIALOGPOS_UNSET_X, SDIALOGPOS_UNSET_Y, 0, 0 };
int        s_dockTab = -1;
bool       s_dockFresh = false;     // just made, not placed yet
bool       s_closingDock = false;
HMENU      s_toolsMenu = NULL, s_tabsMenu = NULL;
int        s_menuPos[TOOL_COUNT];

const UINT_PTR kSubclassId     = 0x7001;
const UINT_PTR kTabsSubclassId = 0x7002;
const UINT     kDockSysCommand = 0x7E10;              // system menu: Move to Tool Window
const UINT     WM_HOST_EMPTY   = WM_APP + 0x371;
const TCHAR    kHostClass[]    = TEXT("SuperSnes9xToolWindow");

void Dock(int t, bool activate);
void Float(int t, bool activate, bool show = true);
bool InToolWindow(int t);
LRESULT CALLBACK ToolProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);

bool Available(int t)
{
	// A cart whose BIOS is missing is mapped but cannot run: no ROM.
	const bool rom = !Settings.StopEmulation && !S9xBiosMissing();
	switch (kTools[t].needs)
	{
	case NEEDS_GAME:          return rom;
	case NEEDS_GAME_WINDOWED: return rom && !GUI.FullScreen;
	// SGB BIOS mode runs the real S-PPU too, so an SGB game has both.
	case NEEDS_SNES:          return rom && (!Settings.SuperGameBoy || Settings.SGB_BIOSModeActive);
	case NEEDS_GB:            return rom && (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive);
	default:                  return true;
	}
}

HWND Window(int t)
{
	HWND w = kTools[t].window ? kTools[t].window() : s_tools[t].hwnd;
	return w && IsWindow(w) ? w : NULL;
}

bool IsOpen(int t)
{
	HWND w = Window(t);
	return w && (s_tools[t].docked || IsWindowVisible(w));
}

void BringUp(HWND w, bool activate)
{
	if (IsIconic(w))
		ShowWindow(w, activate ? SW_RESTORE : SW_SHOWNOACTIVATE);
	else
		ShowWindow(w, activate ? SW_SHOW : SW_SHOWNA);
	if (activate)
		SetForegroundWindow(w);
}

void CopyIcons(HWND w)
{
	for (WPARAM size : { (WPARAM)ICON_BIG, (WPARAM)ICON_SMALL })
		if (LRESULT icon = SendMessage(GUI.hWnd, WM_GETICON, size, 0))
			SendMessage(w, WM_SETICON, size, icon);
}

// Menu text as a tab label: no mnemonic, no trailing ellipsis.
std::basic_string<TCHAR> TabText(int t)
{
	std::basic_string<TCHAR> s = _L(kTools[t].menuText), out;
	for (size_t i = 0; i < s.size(); i++)
	{
		if (s[i] == TEXT('(') && i + 3 < s.size() && s[i + 1] == TEXT('&') && s[i + 3] == TEXT(')'))
		{
			i += 3;   // "(&T)" after a translated name
			continue;
		}
		if (s[i] == TEXT('&'))
		{
			if (i + 1 < s.size() && s[i + 1] == TEXT('&'))
				out += s[++i];
			continue;
		}
		out += s[i];
	}
	while (!out.empty() && (out.back() == TEXT('.') || out.back() == TEXT(' ') || out.back() == (TCHAR)0x2026))
		out.pop_back();
	return out;
}

// ---------------------------------------------------------------- layout

bool IsGroupBox(HWND w)
{
	TCHAR cls[16] = {};
	GetClassName(w, cls, _countof(cls));
	return !lstrcmpi(cls, TEXT("Button")) && (GetWindowLongPtr(w, GWL_STYLE) & BS_TYPEMASK) == BS_GROUPBOX;
}

bool Contains(const RECT &outer, const RECT &inner)
{
	return inner.left >= outer.left && inner.right <= outer.right &&
	       inner.top >= outer.top && inner.bottom <= outer.bottom;
}

// Records where each control sits, and how small the window may get.
void BuildLayout(int t)
{
	const ToolDesc &d = kTools[t];
	ToolState &s = s_tools[t];
	HWND dlg = s.hwnd;
	s.layout.clear();

	RECT panel = { d.rightPanelDlu, 0, 0, 0 };
	if (d.rightPanelDlu)
		MapDialogRect(dlg, &panel);
	for (HWND c = GetWindow(dlg, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT))
	{
		LayoutChild k = { c, {}, 0 };
		GetWindowRect(c, &k.rc);
		MapWindowPoints(NULL, dlg, (POINT *)&k.rc, 2);
		const int id = GetDlgCtrlID(c);
		bool listed = false;
		for (int i = 0; i < d.anchorCount; i++)
			if (d.anchors[i].id == id)
			{
				k.flags = d.anchors[i].flags;
				listed = true;
			}
		if (!listed && d.rightPanelDlu && k.rc.left >= panel.left)
			k.flags = A_MOVE_X;
		s.layout.push_back(k);
	}
	// A group box stretches with the control it frames, and a strip as tall as a
	// stretched control (a canvas's tool panel) grows down with it.
	for (LayoutChild &g : s.layout)
	{
		if (g.flags)
			continue;
		for (const LayoutChild &k : s.layout)
		{
			if (&k == &g || !(k.flags & (A_SIZE_X | A_SIZE_Y)))
				continue;
			if (IsGroupBox(g.hwnd) && Contains(g.rc, k.rc))
				g.flags |= k.flags;
			else if (!IsGroupBox(g.hwnd) && (k.flags & A_SIZE_Y) && g.rc.top == k.rc.top && g.rc.bottom == k.rc.bottom)
				g.flags |= A_SIZE_Y;
		}
	}

	// The smallest client that keeps every fixed control in and a stretched
	// one at least kStretch across.
	const int kStretch = 64, kMargin = 6;
	int minW = 0, minH = 0;
	for (const LayoutChild &k : s.layout)
	{
		const int w = (k.flags & A_SIZE_X) ? k.rc.left + kStretch + (s.initClient.cx - k.rc.right)
		            : (k.flags & A_MOVE_X) ? s.initClient.cx - k.rc.left
		            : k.rc.right + kMargin;
		const int h = (k.flags & A_SIZE_Y) ? k.rc.top + kStretch + (s.initClient.cy - k.rc.bottom)
		            : (k.flags & A_MOVE_Y) ? s.initClient.cy - k.rc.top
		            : k.rc.bottom + kMargin;
		minW = (std::max)(minW, w);
		minH = (std::max)(minH, h);
	}
	s.minClient.cx = (std::min)(minW, (int)s.initClient.cx);
	s.minClient.cy = (std::min)(minH, (int)s.initClient.cy);
}

void ApplyLayout(int t)
{
	ToolState &s = s_tools[t];
	if (s.layout.empty())
		return;
	RECT cr;
	GetClientRect(s.hwnd, &cr);
	const int dx = cr.right - s.initClient.cx, dy = cr.bottom - s.initClient.cy;
	HDWP dwp = BeginDeferWindowPos((int)s.layout.size());
	for (const LayoutChild &k : s.layout)
	{
		if (!k.flags || !dwp)
			continue;
		const int x = k.rc.left + ((k.flags & A_MOVE_X) ? dx : 0);
		const int y = k.rc.top  + ((k.flags & A_MOVE_Y) ? dy : 0);
		const int w = k.rc.right - k.rc.left + ((k.flags & A_SIZE_X) ? dx : 0);
		const int h = k.rc.bottom - k.rc.top + ((k.flags & A_SIZE_Y) ? dy : 0);
		UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
		if (!(k.flags & (A_SIZE_X | A_SIZE_Y)))
			flags |= SWP_NOSIZE;   // a combo's height is its drop-down's
		dwp = DeferWindowPos(dwp, k.hwnd, NULL, x, y, (std::max)(w, 1), (std::max)(h, 1), flags);
	}
	if (dwp)
		EndDeferWindowPos(dwp);
	InvalidateRect(s.hwnd, NULL, TRUE);
}

// ------------------------------------------------------------ floating

void SaveFloating(int t)
{
	const ToolDesc &d = kTools[t];
	const ToolState &s = s_tools[t];
	if (d.pos && s.hwnd && !s.docked && IsWindowVisible(s.hwnd))
		DlgSavePos(s.hwnd, *d.pos, d.resizable);
}

SIZE WindowSizeFor(HWND w, SIZE client)
{
	RECT r = { 0, 0, client.cx, client.cy };
	AdjustWindowRectEx(&r, (DWORD)GetWindowLongPtr(w, GWL_STYLE), GetMenu(w) != NULL,
	                   (DWORD)GetWindowLongPtr(w, GWL_EXSTYLE));
	return { r.right - r.left, r.bottom - r.top };
}

// First time open: over the game window, each tool a step down from the one before.
void DefaultPlace(int index, sDialogPos &p)
{
	RECT mr;
	GetWindowRect(GUI.hWnd, &mr);
	const int step = GetSystemMetrics(SM_CYCAPTION) + GetSystemMetrics(SM_CYFRAME);
	p.x = mr.left + 48 + step * index;
	p.y = mr.top + 48 + step * index;
}

void PlaceFloating(int t)
{
	const ToolDesc &d = kTools[t];
	ToolState &s = s_tools[t];
	sDialogPos p = *d.pos;
	if (!d.resizable || p.w <= 0 || p.h <= 0)
	{
		const SIZE size = WindowSizeFor(s.hwnd, s.initClient);
		p.w = size.cx;
		p.h = size.cy;
	}
	if (p.x == SDIALOGPOS_UNSET_X || p.y == SDIALOGPOS_UNSET_Y)
		DefaultPlace(t, p);
	DlgApplySavedPos(s.hwnd, p);
}

void AddDockItem(HWND w)
{
	if (HMENU sys = GetSystemMenu(w, FALSE))
	{
		AppendMenu(sys, MF_SEPARATOR, 0, NULL);
		AppendMenu(sys, MF_STRING, kDockSysCommand, _L(TOOLS_MOVE_TO_TOOL_WINDOW));
	}
}

// Takes charge of a tool's window: made here, or (Lua) made where it lives.
void Adopt(int t, HWND w)
{
	const ToolDesc &d = kTools[t];
	ToolState &s = s_tools[t];
	s.hwnd = w;
	s.docked = false;
	SetWindowSubclass(w, ToolProc, kSubclassId, (DWORD_PTR)t);
	if (!d.window)
		CopyIcons(w);
	RECT cr;
	GetClientRect(w, &cr);
	s.initClient = { cr.right, cr.bottom };
	s.minClient = s.initClient;
	if (d.window)
	{
		// Its own smallest size, in client terms, for the Tool Window's.
		MINMAXINFO mmi = {};
		SendMessage(w, WM_GETMINMAXINFO, 0, (LPARAM)&mmi);
		RECT frame = {};
		AdjustWindowRectEx(&frame, (DWORD)GetWindowLongPtr(w, GWL_STYLE), GetMenu(w) != NULL,
		                   (DWORD)GetWindowLongPtr(w, GWL_EXSTYLE));
		if (mmi.ptMinTrackSize.x > 0 && mmi.ptMinTrackSize.y > 0)
			s.minClient = { (std::max)(1L, mmi.ptMinTrackSize.x - (frame.right - frame.left)),
			                (std::max)(1L, mmi.ptMinTrackSize.y - (frame.bottom - frame.top)) };
	}
	if (d.anchors)
		BuildLayout(t);
	if (d.dockable)
		AddDockItem(w);
	s.floatStyle = GetWindowLongPtr(w, GWL_STYLE) & ~WS_VISIBLE;
	s.floatExStyle = GetWindowLongPtr(w, GWL_EXSTYLE);
}

void OpenOne(int t, bool activate)
{
	const ToolDesc &d = kTools[t];
	ToolState &s = s_tools[t];
	s.pending = false;
	if (HWND w = Window(t))
	{
		if (!s.hwnd)
			Adopt(t, w);
		if (s.docked || InToolWindow(t))
		{
			Dock(t, activate);   // selects its tab
			return;
		}
		BringUp(w, activate);
		return;
	}

	HWND w = d.create(ToolWindows_Owner());
	if (!w)
		return;
	Adopt(t, w);
	if (InToolWindow(t))
	{
		Dock(t, activate);
		return;
	}
	if (d.pos)
		PlaceFloating(t);
	BringUp(w, activate);
}

// Opened by something other than its own menu entry: only when it can show
// something, and never a cheat tool in hardcore mode (its entry warns first).
bool OpensQuietly(int t)
{
#ifdef RETROACHIEVEMENTS_SUPPORT
	if (kTools[t].cheat && RA_IsHardcoreModeActive())
		return false;
#endif
	return Available(t);
}

bool InToolWindow(int t)
{
	return kTools[t].dockable && s_tools[t].inToolWindow;
}

// A tab opens with the rest of the Tool Window, itself in front.
void ShowTool(int t, bool activate)
{
	if (InToolWindow(t))
		for (int o = 0; o < TOOL_COUNT; o++)
			if (o != t && InToolWindow(o) && !Window(o) && OpensQuietly(o))
				OpenOne(o, false);
	OpenOne(t, activate);
}

// ------------------------------------------------------------ Tool Window

int TabCount()
{
	return s_dockTabs && IsWindow(s_dockTabs) ? TabCtrl_GetItemCount(s_dockTabs) : 0;
}

int TabTool(int index)
{
	TCITEM item = {};
	item.mask = TCIF_PARAM;
	return TabCtrl_GetItem(s_dockTabs, index, &item) ? (int)item.lParam : -1;
}

int TabIndexOf(int t)
{
	for (int i = 0; i < TabCount(); i++)
		if (TabTool(i) == t)
			return i;
	return -1;
}

int SelectedTool()
{
	const int i = TabCount() ? TabCtrl_GetCurSel(s_dockTabs) : -1;
	return i >= 0 ? TabTool(i) : -1;
}

// Tool size in the tab -> Tool Window size.
SIZE HostSizeFor(SIZE client)
{
	RECT r = { 0, 0, client.cx, client.cy };
	TabCtrl_AdjustRect(s_dockTabs, TRUE, &r);
	return WindowSizeFor(s_dock, { r.right - r.left, r.bottom - r.top });
}

void LayoutHost()
{
	if (!s_dock)
		return;
	RECT cr;
	GetClientRect(s_dock, &cr);
	SetWindowPos(s_dockTabs, NULL, 0, 0, cr.right, cr.bottom, SWP_NOZORDER | SWP_NOACTIVATE);
	RECT page = cr;
	TabCtrl_AdjustRect(s_dockTabs, FALSE, &page);
	for (int t = 0; t < TOOL_COUNT; t++)
		if (s_tools[t].docked && s_tools[t].hwnd)
			SetWindowPos(s_tools[t].hwnd, HWND_TOP, page.left, page.top,
			             (std::max)(1, (int)(page.right - page.left)), (std::max)(1, (int)(page.bottom - page.top)),
			             SWP_NOACTIVATE);
}

// The menu bar of the tab in front, if it has one.
void SetHostMenu(HMENU menu)
{
	if (s_dock && GetMenu(s_dock) != menu)
		SetMenu(s_dock, menu);
}

void ShowSelected()
{
	const int sel = SelectedTool();
	HWND focus = GetFocus();
	for (int t = 0; t < TOOL_COUNT; t++)
		if (s_tools[t].docked && s_tools[t].hwnd && t != sel)
			ShowWindow(s_tools[t].hwnd, SW_HIDE);
	SetHostMenu(sel >= 0 ? s_tools[sel].menu : NULL);
	if (sel < 0)
		return;
	s_dockTab = sel;
	ShowWindow(s_tools[sel].hwnd, SW_SHOWNA);
	DebugViewers_RefreshIfLive(s_tools[sel].hwnd);   // it skipped frames while behind
	if (GetActiveWindow() == s_dock && (!focus || !IsWindowVisible(focus)))
		SetFocus(s_tools[sel].hwnd);
}

void SelectTab(int t)
{
	const int i = TabIndexOf(t);
	if (i < 0)
		return;
	TabCtrl_SetCurSel(s_dockTabs, i);
	ShowSelected();
}

// The tabs' order: where they were dragged to, else the Tools menu's.
bool TabBefore(int a, int b)
{
	const int ra = s_tools[a].tabOrder >= 0 ? s_tools[a].tabOrder : a;
	const int rb = s_tools[b].tabOrder >= 0 ? s_tools[b].tabOrder : b;
	return ra != rb ? ra < rb : a < b;
}

// After a drag: the tabs as they now stand, closed tools keeping their places between them.
void SaveTabOrder()
{
	std::vector<int> all;
	for (int t = 0; t < TOOL_COUNT; t++)
		if (kTools[t].dockable)
			all.push_back(t);
	std::sort(all.begin(), all.end(), TabBefore);
	std::vector<int> shown;
	for (int i = 0; i < TabCount(); i++)
		shown.push_back(TabTool(i));
	size_t next = 0;
	for (int &t : all)
		if (s_tools[t].docked && next < shown.size())
			t = shown[next++];
	for (size_t i = 0; i < all.size(); i++)
		s_tools[all[i]].tabOrder = (int)i;
}

void MoveTab(int from, int to)
{
	TCHAR text[128];
	TCITEM item = {};
	item.mask = TCIF_TEXT | TCIF_PARAM;
	item.pszText = text;
	item.cchTextMax = _countof(text);
	if (!TabCtrl_GetItem(s_dockTabs, from, &item))
		return;
	const bool selected = TabCtrl_GetCurSel(s_dockTabs) == from;
	TabCtrl_DeleteItem(s_dockTabs, from);
	TabCtrl_InsertItem(s_dockTabs, to, &item);
	if (selected)
		TabCtrl_SetCurSel(s_dockTabs, to);   // the same tool: nothing to show or hide
}

int  s_dragTab = -1;      // the tab being dragged, by index
bool s_dragMoved = false;
int  s_dragFromX = 0;

// Dragging a tab left or right moves it; the order is kept for next time.
LRESULT CALLBACK TabsProc(HWND w, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR)
{
	switch (msg)
	{
	case WM_LBUTTONDOWN:
	{
		const LRESULT r = DefSubclassProc(w, msg, wParam, lParam);   // selects it
		TCHITTESTINFO hit = {};
		hit.pt.x = GET_X_LPARAM(lParam);
		hit.pt.y = GET_Y_LPARAM(lParam);
		s_dragTab = TabCtrl_HitTest(w, &hit);
		s_dragFromX = hit.pt.x;
		s_dragMoved = false;
		if (s_dragTab >= 0)
			SetCapture(w);
		return r;
	}
	case WM_MOUSEMOVE:
		if (s_dragTab >= 0 && GetCapture() == w)
		{
			const int x = GET_X_LPARAM(lParam);
			if (!s_dragMoved && abs(x - s_dragFromX) < GetSystemMetrics(SM_CXDRAG))
				return 0;
			s_dragMoved = true;
			// Past the middle of the neighbour it heads for, so unequal widths don't flip back.
			RECT r;
			if (s_dragTab + 1 < TabCount() && TabCtrl_GetItemRect(w, s_dragTab + 1, &r) && x > (r.left + r.right) / 2)
			{
				MoveTab(s_dragTab, s_dragTab + 1);
				s_dragTab++;
			}
			else if (s_dragTab > 0 && TabCtrl_GetItemRect(w, s_dragTab - 1, &r) && x < (r.left + r.right) / 2)
			{
				MoveTab(s_dragTab, s_dragTab - 1);
				s_dragTab--;
			}
			return 0;
		}
		break;
	case WM_LBUTTONUP:
		if (s_dragTab >= 0)
		{
			const bool moved = s_dragMoved;
			s_dragTab = -1;
			if (GetCapture() == w)
				ReleaseCapture();
			if (moved)
				SaveTabOrder();
		}
		break;
	case WM_CAPTURECHANGED:
		if (s_dragTab >= 0)
		{
			if (s_dragMoved)
				SaveTabOrder();
			s_dragTab = -1;
		}
		break;
	case WM_NCDESTROY:
		RemoveWindowSubclass(w, TabsProc, kTabsSubclassId);
		break;
	}
	return DefSubclassProc(w, msg, wParam, lParam);
}

void InsertTab(int t)
{
	int at = 0;   // tabs keep their saved order
	for (int i = 0; i < TabCount(); i++)
		if (TabBefore(TabTool(i), t))
			at = i + 1;
	std::basic_string<TCHAR> text = TabText(t);
	TCITEM item = {};
	item.mask = TCIF_TEXT | TCIF_PARAM;
	item.pszText = &text[0];
	item.lParam = t;
	TabCtrl_InsertItem(s_dockTabs, at, &item);
}

void RemoveTab(int t)
{
	const int i = TabIndexOf(t);
	if (i < 0)
		return;
	const bool selected = TabCtrl_GetCurSel(s_dockTabs) == i;
	TabCtrl_DeleteItem(s_dockTabs, i);
	const int count = TabCount();
	if (selected && count)
	{
		TabCtrl_SetCurSel(s_dockTabs, (std::min)(i, count - 1));
		ShowSelected();
	}
	if (!count)
		SetHostMenu(NULL);   // the menu goes back to its tool, not down with the Tool Window
	// Not from inside a tool's destruction: the Tool Window goes once it is empty.
	if (!count && !s_closingDock && s_dock)
		PostMessage(s_dock, WM_HOST_EMPTY, 0, 0);
}

void CloseHost()
{
	s_closingDock = true;
	for (int t = 0; t < TOOL_COUNT; t++)
		if (s_tools[t].docked && s_tools[t].hwnd)
		{
			if (kTools[t].window)
				SendMessage(s_tools[t].hwnd, WM_CLOSE, 0, 0);   // it hides; never destroyed here
			else
				DestroyWindow(s_tools[t].hwnd);
		}
	s_closingDock = false;
	SetHostMenu(NULL);
	if (s_dock)
		DestroyWindow(s_dock);
}

void TabMenu()
{
	POINT pt;
	GetCursorPos(&pt);
	TCHITTESTINFO hit = {};
	hit.pt = pt;
	ScreenToClient(s_dockTabs, &hit.pt);
	const int i = TabCtrl_HitTest(s_dockTabs, &hit);
	const int t = i >= 0 ? TabTool(i) : -1;
	if (t < 0)
		return;
	HMENU menu = CreatePopupMenu();
	AppendMenu(menu, MF_STRING, 1, _L(TOOLS_MOVE_OUT_OF_TOOL_WINDOW));
	AppendMenu(menu, MF_STRING, 2, _L(TOOLS_CLOSE));
	const int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, s_dock, NULL);
	DestroyMenu(menu);
	if (cmd == 1)
	{
		s_tools[t].inToolWindow = false;
		Float(t, true);
	}
	else if (cmd == 2)
		SendMessage(s_tools[t].hwnd, WM_CLOSE, 0, 0);
}

LRESULT CALLBACK HostProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	// The screenshot hotkeys a viewer takes: to the tab in front.
	if (msg == ViewerSaveMessage() || msg == ViewerCopyMessage())
	{
		const int t = SelectedTool();
		return t >= 0 ? SendMessage(s_tools[t].hwnd, msg, wParam, lParam) : 0;
	}
	const int front = SelectedTool();
	const bool menuOwner = front >= 0 && s_tools[front].menu && GetMenu(hwnd) == s_tools[front].menu;
	switch (msg)
	{
	case WM_COMMAND:
		// Its menu bar's commands go to the tab that owns it.
		if (!lParam && menuOwner)
			return SendMessage(s_tools[front].hwnd, msg, wParam, lParam);
		break;
	case WM_INITMENU:
	case WM_INITMENUPOPUP:
		if (menuOwner)   // and on to the default, which keeps the system menu current
			SendMessage(s_tools[front].hwnd, msg, wParam, lParam);
		break;
	case WM_ACTIVATE:
		// A tool keeping its own window tidies up as if it were the one deactivated.
		if (LOWORD(wParam) == WA_INACTIVE && front >= 0 && kTools[front].window)
			SendMessage(s_tools[front].hwnd, msg, wParam, lParam);
		break;
	case WM_SIZE:
		if (wParam != SIZE_MINIMIZED)
		{
			LayoutHost();
			if (SelectedTool() >= 0)
				DebugViewers_RefreshIfLive(s_tools[SelectedTool()].hwnd);
		}
		return 0;
	case WM_GETMINMAXINFO:
		if (s_dockTabs)
		{
			MINMAXINFO *mmi = (MINMAXINFO *)lParam;
			for (int t = 0; t < TOOL_COUNT; t++)
				if (s_tools[t].docked)
				{
					const SIZE need = HostSizeFor(s_tools[t].minClient);
					mmi->ptMinTrackSize.x = (std::max)(mmi->ptMinTrackSize.x, need.cx);
					mmi->ptMinTrackSize.y = (std::max)(mmi->ptMinTrackSize.y, need.cy);
				}
		}
		return 0;
	case WM_NOTIFY:
	{
		const NMHDR *nm = (const NMHDR *)lParam;
		if (nm->hwndFrom == s_dockTabs && nm->code == TCN_SELCHANGE)
		{
			ShowSelected();
			return 0;
		}
		if (nm->hwndFrom == s_dockTabs && nm->code == NM_RCLICK)
		{
			TabMenu();
			return TRUE;
		}
		break;
	}
	case WM_SETFOCUS:
	{
		const int t = SelectedTool();
		if (t >= 0)
			SetFocus(s_tools[t].hwnd);
		return 0;
	}
	case WM_EXITSIZEMOVE:
		DlgSavePos(hwnd, s_dockPos, true);
		break;
	case WM_HOST_EMPTY:
		if (!TabCount())
		{
			SetHostMenu(NULL);
			DestroyWindow(hwnd);
		}
		return 0;
	case WM_CLOSE:
		CloseHost();
		return 0;
	case WM_DESTROY:
		DlgSavePos(hwnd, s_dockPos, true);
		s_dock = s_dockTabs = NULL;
		break;
	}
	return DefWindowProc(hwnd, msg, wParam, lParam);
}

bool EnsureHost()
{
	if (s_dock)
		return true;
	static bool registered = false;
	if (!registered)
	{
		WNDCLASSEX wc = { sizeof(wc) };
		wc.lpfnWndProc = HostProc;
		wc.hInstance = g_hInst;
		wc.hCursor = LoadCursor(NULL, IDC_ARROW);
		wc.hbrBackground = (HBRUSH)(COLOR_3DFACE + 1);
		wc.lpszClassName = kHostClass;
		registered = RegisterClassEx(&wc) != 0;
	}
	if (!s_tabFont)
	{
		NONCLIENTMETRICS ncm = { sizeof(ncm) };
		SystemParametersInfo(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
		s_tabFont = CreateFontIndirect(&ncm.lfMessageFont);
	}
	s_dock = CreateWindowEx(0, kHostClass, _L(TOOLS_WINDOW_TITLE), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
	                        CW_USEDEFAULT, CW_USEDEFAULT, 320, 240, ToolWindows_Owner(), NULL, g_hInst, NULL);
	if (!s_dock)
		return false;
	s_dockTabs = CreateWindowEx(0, WC_TABCONTROL, TEXT(""), WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | TCS_FOCUSNEVER,
	                        0, 0, 0, 0, s_dock, NULL, g_hInst, NULL);
	SendMessage(s_dockTabs, WM_SETFONT, (WPARAM)s_tabFont, FALSE);
	SetWindowSubclass(s_dockTabs, TabsProc, kTabsSubclassId, 0);
	CopyIcons(s_dock);
	s_dockFresh = true;
	return true;
}

// Placed when first used: saved, else sized for the tool it opened with.
void PlaceHost(int t)
{
	if (!s_dockFresh)
		return;
	s_dockFresh = false;
	sDialogPos p = s_dockPos;
	if (p.w <= 0 || p.h <= 0)
	{
		const SIZE size = HostSizeFor(s_tools[t].initClient);
		p.w = size.cx;
		p.h = size.cy;
	}
	if (p.x == SDIALOGPOS_UNSET_X || p.y == SDIALOGPOS_UNSET_Y)
		DefaultPlace(0, p);
	DlgApplySavedPos(s_dock, p);
}

// Grows the Tool Window when a tool needs more room than it has.
void FitHost(int t)
{
	if (IsZoomed(s_dock))
		return;
	RECT wr;
	GetWindowRect(s_dock, &wr);
	const SIZE need = HostSizeFor(s_tools[t].minClient);
	const int w = (std::max)((int)need.cx, (int)(wr.right - wr.left));
	const int h = (std::max)((int)need.cy, (int)(wr.bottom - wr.top));
	if (w != wr.right - wr.left || h != wr.bottom - wr.top)
		SetWindowPos(s_dock, NULL, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void Dock(int t, bool activate)
{
	ToolState &s = s_tools[t];
	HWND w = s.hwnd;
	if (!w || !EnsureHost())
		return;
	if (!s.docked)
	{
		SaveFloating(t);
		if (kTools[t].window)
			GetWindowRect(w, &s.floatRect);   // keeps its own place
		s.menu = GetMenu(w);
		if (s.menu)
			SetMenu(w, NULL);   // a child can't have one: the Tool Window shows it
		ShowWindow(w, SW_HIDE);
		s.floatStyle = GetWindowLongPtr(w, GWL_STYLE) & ~(WS_VISIBLE | WS_MAXIMIZE | WS_MINIMIZE);
		s.floatExStyle = GetWindowLongPtr(w, GWL_EXSTYLE);
		SetWindowLongPtr(w, GWL_STYLE, (s.floatStyle & ~(WS_POPUP | WS_CAPTION | WS_THICKFRAME | WS_SYSMENU |
		                                                 WS_MINIMIZEBOX | WS_MAXIMIZEBOX)) | WS_CHILD | WS_CLIPSIBLINGS);
		SetWindowLongPtr(w, GWL_EXSTYLE, (s.floatExStyle & ~(WS_EX_DLGMODALFRAME | WS_EX_WINDOWEDGE | WS_EX_APPWINDOW |
		                                                     WS_EX_TOOLWINDOW)) | WS_EX_CONTROLPARENT);
		SetParent(w, s_dock);
		SetWindowPos(w, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
		s.docked = true;
		InsertTab(t);
		PlaceHost(t);
		FitHost(t);
		LayoutHost();
	}
	SelectTab(t);
	BringUp(s_dock, activate);
}

void Float(int t, bool activate, bool show)
{
	ToolState &s = s_tools[t];
	HWND w = s.hwnd;
	if (!w || !s.docked)
		return;
	ShowWindow(w, SW_HIDE);
	s.docked = false;
	RemoveTab(t);
	SetParent(w, NULL);
	SetWindowLongPtr(w, GWL_STYLE, s.floatStyle);
	SetWindowLongPtr(w, GWL_EXSTYLE, s.floatExStyle);
	SetWindowLongPtr(w, GWLP_HWNDPARENT, (LONG_PTR)ToolWindows_Owner());
	SetWindowPos(w, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
	if (s.menu)
	{
		SetMenu(w, s.menu);
		s.menu = NULL;
	}
	if (kTools[t].pos)
		PlaceFloating(t);
	else if (s.floatRect.right > s.floatRect.left)
		SetWindowPos(w, NULL, s.floatRect.left, s.floatRect.top, s.floatRect.right - s.floatRect.left,
		             s.floatRect.bottom - s.floatRect.top, SWP_NOZORDER | SWP_NOACTIVATE);
	if (show)
		BringUp(w, activate);
}

LRESULT CALLBACK ToolProc(HWND w, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR ref)
{
	const int t = (int)ref;
	ToolState &s = s_tools[t];
	switch (msg)
	{
	case WM_SIZE:
		if (wParam != SIZE_MINIMIZED)
		{
			ApplyLayout(t);
			DebugViewers_RefreshIfLive(w);   // back from minimized, it skipped frames
		}
		break;
	case WM_GETMINMAXINFO:
	{
		LRESULT r = DefSubclassProc(w, msg, wParam, lParam);
		if (!s.layout.empty() && !s.docked)
		{
			const SIZE min = WindowSizeFor(w, s.minClient);
			MINMAXINFO *mmi = (MINMAXINFO *)lParam;
			mmi->ptMinTrackSize.x = min.cx;
			mmi->ptMinTrackSize.y = min.cy;
		}
		return r;
	}
	case WM_EXITSIZEMOVE:
		SaveFloating(t);
		break;
	case WM_CLOSE:
		// A tool that hides on close leaves its tab first, back where it floated.
		if (s.docked && kTools[t].window)
			Float(t, false, false);
		break;
	case WM_SYSCOMMAND:
		if ((wParam & 0xFFF0) == kDockSysCommand)
		{
			s.inToolWindow = true;
			Dock(t, true);
			return 0;
		}
		break;
	case WM_DESTROY:
		SaveFloating(t);
		if (s.docked)
		{
			s.docked = false;
			RemoveTab(t);
		}
		s.hwnd = NULL;
		s.layout.clear();
		break;
	case WM_NCDESTROY:
		RemoveWindowSubclass(w, ToolProc, kSubclassId);
		break;
	}
	return DefSubclassProc(w, msg, wParam, lParam);
}

// Every tool that goes in the Tool Window and can show something now.
void OpenToolWindow()
{
	const int keep = s_dockTab;
	bool any = false;
	for (int t = 0; t < TOOL_COUNT; t++)
	{
		if (!InToolWindow(t) || !OpensQuietly(t))
			continue;
		OpenOne(t, false);
		any = true;
	}
	if (!any || !s_dock)
		return;
	if (keep >= 0 && keep < TOOL_COUNT && s_tools[keep].docked)
		SelectTab(keep);
	BringUp(s_dock, true);
}

void OpenPending()
{
	HWND front = GetForegroundWindow();
	const int keep = s_dockTab;
	bool opened = false;
	for (int t = 0; t < TOOL_COUNT; t++)
	{
		if (!s_tools[t].pending || !Available(t))
			continue;
		s_tools[t].pending = false;
		if (OpensQuietly(t))
			ShowTool(t, false);
		opened = true;
	}
	if (!opened)
		return;
	if (keep >= 0 && keep < TOOL_COUNT && s_tools[keep].docked)
		SelectTab(keep);
	if (front)
		SetForegroundWindow(front);   // the game keeps the keyboard
}

bool HasDirectItem(HMENU menu, UINT id)
{
	for (int i = 0; i < GetMenuItemCount(menu); i++)
		if (GetMenuItemID(menu, i) == id)
			return true;
	return false;
}

void BuildMenu()
{
	for (int i = 0; i < GetMenuItemCount(GUI.hMenu) && !s_toolsMenu; i++)
	{
		HMENU sub = GetSubMenu(GUI.hMenu, i);
		if (sub && HasDirectItem(sub, ID_TOOLS_WINDOW))
			s_toolsMenu = sub;
	}
	if (!s_toolsMenu)
		return;
	for (int i = 0; i < GetMenuItemCount(s_toolsMenu); i++)
	{
		MENUITEMINFO mi = { sizeof(mi) };
		mi.fMask = MIIM_ID | MIIM_SUBMENU;
		if (GetMenuItemInfo(s_toolsMenu, i, TRUE, &mi) && mi.wID == ID_TOOLS_TABS_POPUP)
			s_tabsMenu = mi.hSubMenu;
	}

	// The tools first, a separator between groups (the resource has the one after them).
	int pos = 0;
	for (int t = 0; t < TOOL_COUNT; t++)
	{
		if (t && kTools[t].group != kTools[t - 1].group)
			InsertMenu(s_toolsMenu, pos++, MF_BYPOSITION | MF_SEPARATOR, 0, NULL);
		s_menuPos[t] = pos;
		InsertMenu(s_toolsMenu, pos++, MF_BYPOSITION | MF_STRING, ID_TOOLS_OPEN_FIRST + t, kTools[t].menuText);
		if (kTools[t].extraCommand)   // its state is CheckMenuStates' to set
			InsertMenu(s_toolsMenu, pos++, MF_BYPOSITION | MF_STRING, kTools[t].extraCommand, kTools[t].extraText);
	}
	if (s_tabsMenu)
	{
		while (GetMenuItemCount(s_tabsMenu) > 0)
			DeleteMenu(s_tabsMenu, 0, MF_BYPOSITION);
		for (int t = 0; t < TOOL_COUNT; t++)
			if (kTools[t].dockable)
				AppendMenu(s_tabsMenu, MF_STRING, ID_TOOLS_TAB_FIRST + t, kTools[t].menuText);
	}
	if (LocaleIsTranslated())
		LocalizeMenu(s_toolsMenu);
}

// Tool Window Tabs: in or out of the Tool Window, moving it now if it is open.
void ToggleTab(int t, bool activate)
{
	if (!kTools[t].dockable)
		return;
	ToolState &s = s_tools[t];
	s.inToolWindow = !s.inToolWindow;
	if (IsOpen(t))
	{
		if (!s.hwnd)
			Adopt(t, Window(t));
		if (s.inToolWindow)
			Dock(t, activate);
		else
			Float(t, activate);
	}
}

void SetState(HMENU menu, UINT item, bool byPosition, bool enabled, bool checked)
{
	MENUITEMINFO mi = { sizeof(mi) };
	mi.fMask = MIIM_STATE;
	mi.fState = (enabled ? MFS_ENABLED : MFS_DISABLED) | (checked ? MFS_CHECKED : MFS_UNCHECKED);
	SetMenuItemInfo(menu, item, byPosition, &mi);
}

} // namespace

HWND ToolWindows_Owner()
{
	// Unowned, a tool can go behind the game window; owned, it stays above it.
	return (s_keepAbove || GUI.AlwaysOnTop) ? GUI.hWnd : NULL;
}

void ToolWindows_Show(int tool)
{
	if (tool >= 0 && tool < TOOL_COUNT)
		ShowTool(tool, true);
}

void ToolWindows_Raise(int tool)
{
	if (tool >= 0 && tool < TOOL_COUNT)
		OpenOne(tool, true);
}

bool ToolWindows_Command(UINT id)
{
	if (id >= ID_TOOLS_OPEN_FIRST && id < ID_TOOLS_OPEN_FIRST + TOOL_COUNT)
	{
		// Through the tool's own command, so it keeps that path's checks.
		SendMessage(GUI.hWnd, WM_COMMAND, kTools[id - ID_TOOLS_OPEN_FIRST].command, 0);
		return true;
	}
	if (id >= ID_TOOLS_TAB_FIRST && id < ID_TOOLS_TAB_FIRST + TOOL_COUNT)
	{
		ToggleTab(id - ID_TOOLS_TAB_FIRST, true);
		return true;
	}
	switch (id)
	{
	case ID_TOOLS_WINDOW:
		OpenToolWindow();
		return true;
	case ID_TOOLS_KEEP_ABOVE:
		s_keepAbove = !s_keepAbove;
		ToolWindows_UpdateOwners();
		return true;
	case ID_TOOLS_REOPEN:
		s_reopen = !s_reopen;
		return true;
	}
	return false;
}

void ToolWindows_Init()
{
	BuildMenu();
	for (int t = 0; t < TOOL_COUNT; t++)
		s_tools[t].pending = s_reopen && s_tools[t].open;
	OpenPending();
}

void ToolWindows_UpdateMenu()
{
	if (!s_toolsMenu)
		return;
	bool groupReady = false;
	for (int t = 0; t < TOOL_COUNT; t++)
	{
		SetState(s_toolsMenu, s_menuPos[t], TRUE, Available(t), false);
		if (InToolWindow(t) && OpensQuietly(t))
			groupReady = true;
		if (s_tabsMenu && kTools[t].dockable)
			SetState(s_tabsMenu, ID_TOOLS_TAB_FIRST + t, FALSE, true, s_tools[t].inToolWindow);
	}
	SetState(s_toolsMenu, ID_TOOLS_WINDOW, FALSE, groupReady || s_dock != NULL, s_dock != NULL);
	SetState(s_toolsMenu, ID_TOOLS_KEEP_ABOVE, FALSE, true, s_keepAbove);
	SetState(s_toolsMenu, ID_TOOLS_REOPEN, FALSE, true, s_reopen);
}

void ToolWindows_OnContentChanged()
{
	S9xMemClearFreezes();   // the Hex Editor's frozen bytes were the last game's
	OpenPending();
}

void ToolWindows_Shutdown()
{
	for (int t = 0; t < TOOL_COUNT; t++)
		s_tools[t].open = IsOpen(t) || s_tools[t].pending;
	if (s_dock)
	{
		s_dockTab = SelectedTool();
		CloseHost();
	}
	// The Lua window is the Lua code's to close (WinLuaShutdown).
	for (int t = 0; t < TOOL_COUNT; t++)
		if (kTools[t].pos && s_tools[t].hwnd && IsWindow(s_tools[t].hwnd))
			DestroyWindow(s_tools[t].hwnd);
}

void ToolWindows_UpdateOwners()
{
	HWND owner = ToolWindows_Owner();
	auto reown = [owner](HWND w) {
		if (!w || !IsWindow(w) || (HWND)GetWindowLongPtr(w, GWLP_HWNDPARENT) == owner)
			return;
		// Hidden while it changes, so its taskbar button follows.
		const bool shown = IsWindowVisible(w) != FALSE;
		if (shown)
			ShowWindow(w, SW_HIDE);
		SetWindowLongPtr(w, GWLP_HWNDPARENT, (LONG_PTR)owner);
		if (shown)
			ShowWindow(w, SW_SHOWNA);
	};
	for (int t = 0; t < TOOL_COUNT; t++)
		if (!s_tools[t].docked)
			reown(Window(t));
	reown(s_dock);
}

bool ToolWindows_MenuFilter(const MSG *msg)
{
	if (!s_tabsMenu)
		return false;
	UINT id = (UINT)-1;
	if (msg->message == WM_LBUTTONDOWN || msg->message == WM_LBUTTONUP)
	{
		int idx = MenuItemFromPoint(NULL, s_tabsMenu, msg->pt);
		if (idx < 0)
			idx = MenuItemFromPoint(GUI.hWnd, s_tabsMenu, msg->pt);
		if (idx >= 0)
			id = GetMenuItemID(s_tabsMenu, idx);
	}
	else if (msg->message == WM_KEYDOWN && msg->wParam == VK_RETURN)
	{
		for (int i = 0; i < GetMenuItemCount(s_tabsMenu); i++)
		{
			MENUITEMINFO mi = { sizeof(mi) };
			mi.fMask = MIIM_STATE | MIIM_ID;
			if (GetMenuItemInfo(s_tabsMenu, i, TRUE, &mi) && (mi.fState & MFS_HILITE))
				id = mi.wID;
		}
	}
	if (id < ID_TOOLS_TAB_FIRST || id >= ID_TOOLS_TAB_FIRST + TOOL_COUNT)
		return false;
	if (msg->message != WM_LBUTTONDOWN)
	{
		// Without activating anything: that would close the menu.
		ToggleTab(id - ID_TOOLS_TAB_FIRST, false);
		ToolWindows_UpdateMenu();
		EnumThreadWindows(GetCurrentThreadId(), [](HWND w, LPARAM) -> BOOL {
			TCHAR cls[16];
			if (GetClassName(w, cls, 16) && _tcscmp(cls, TEXT("#32768")) == 0)
				RedrawWindow(w, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW);
			return TRUE;
		}, 0);
	}
	return true;
}

bool ToolWindows_TakesKey(const MSG *msg)
{
	if (!s_dock || msg->message != WM_KEYDOWN || msg->wParam != VK_TAB || GetKeyState(VK_CONTROL) >= 0)
		return false;
	if (GetAncestor(msg->hwnd, GA_ROOT) != s_dock)
		return false;
	const int count = TabCount();
	if (count > 1)
	{
		const int step = GetKeyState(VK_SHIFT) < 0 ? count - 1 : 1;   // back one = forward count-1
		TabCtrl_SetCurSel(s_dockTabs, (TabCtrl_GetCurSel(s_dockTabs) + step) % count);
		ShowSelected();
	}
	return true;
}

bool ToolWindows_Hotkey(int slot, ToolHotkey *out)
{
	if (slot < 0 || slot >= TOOL_HOTKEY_COUNT)
		return false;
	if (slot == TOOL_COUNT)
	{
		*out = { &CustomKeys.Tools[slot], &CustomKeysExtra.Tools[slot], HOTKEYS_TOOL_WINDOW,
		         "ToolWindow", ID_TOOLS_WINDOW };
		return true;
	}
	const ToolDesc &d = kTools[slot];
	out->key        = d.key ? d.key : &CustomKeys.Tools[slot];
	out->extra      = d.key ? d.keyExtra : &CustomKeysExtra.Tools[slot];
	out->label      = d.hotkeyLabel;
	out->configName = d.key ? NULL : d.hotkeyConfig;
	out->command    = ID_TOOLS_OPEN_FIRST + slot;
	return true;
}

const std::vector<ToolConfigItem> &ToolWindows_ConfigItems(const char *category)
{
	static std::vector<ToolConfigItem> items;
	static std::deque<std::string> names;   // the config keeps the pointers
	if (!items.empty())
		return items;
	auto name = [&](const std::string &key) {
		names.push_back(std::string(category) + "::" + key);
		return names.back().c_str();
	};
	auto addInt = [&](const std::string &key, int &var, int def, const char *comment) {
		items.push_back({ name(key), &var, (int)sizeof(var), def, comment, false });
	};
	auto addBool = [&](const std::string &key, bool &var, bool def, const char *comment) {
		items.push_back({ name(key), &var, (int)sizeof(var), def ? 1 : 0, comment, true });
	};

	for (int t = 0; t < TOOL_COUNT; t++)
	{
		const ToolDesc &d = kTools[t];
		const std::string key = d.configKey;
		if (d.pos)
		{
			addInt(key + ":Left", d.pos->x, INT_MIN, "saved left position in screen pixels (INT_MIN = use default)");
			addInt(key + ":Top",  d.pos->y, INT_MIN, "saved top position in screen pixels (INT_MIN = use default)");
			if (d.resizable)
			{
				addInt(key + ":Width",  d.pos->w, 0, "saved width (0 = use default)");
				addInt(key + ":Height", d.pos->h, 0, "saved height (0 = use default)");
			}
		}
		addBool(key + ":Open", s_tools[t].open, false, "open when the emulator last closed (reopens with Tools > Reopen Tool Window at Game Load)");
		if (d.dockable)
		{
			addBool(key + ":InToolWindow", s_tools[t].inToolWindow, false, "opens as a tab of the Tool Window");
			addInt(key + ":TabOrder", s_tools[t].tabOrder, -1, "its place among the Tool Window's tabs, set by dragging them (-1 = the Tools menu's)");
		}
	}
	addInt("ToolWindow:Left",   s_dockPos.x, INT_MIN, "saved left position in screen pixels (INT_MIN = use default)");
	addInt("ToolWindow:Top",    s_dockPos.y, INT_MIN, "saved top position in screen pixels (INT_MIN = use default)");
	addInt("ToolWindow:Width",  s_dockPos.w, 0, "saved width (0 = fit the first tab)");
	addInt("ToolWindow:Height", s_dockPos.h, 0, "saved height (0 = fit the first tab)");
	addInt("ToolWindow:Tab",    s_dockTab, -1, "the tab in front, by its place in the Tools menu");
	addBool("Tools:KeepAboveGame",   s_keepAbove, false, "true to keep tool windows above the game window (Tools > Tool Window Always on Top)");
	addBool("Tools:ReopenAtLaunch",  s_reopen, true, "true to reopen the tools that were open when the emulator closed (Tools > Reopen Tool Window at Game Load)");
	return items;
}
