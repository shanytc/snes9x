// Tool windows: the table every tool comes from, the tabbed Tool Windows the
// Tool Window Manager sets up (a tool can be a tab of several, a copy in each),
// their layout when resized, and reopening them at launch.

#include <windows.h>
#include <commctrl.h>
#include <windowsx.h>
#include <tchar.h>
#include <algorithm>
#include <climits>
#include <deque>
#include <memory>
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
#include "control_tips.h"
#include "../snes9x.h"
#include "../display.h"
#include "../memdomains.h"
#include "../conffile.h"
#ifdef RETROACHIEVEMENTS_SUPPORT
#include "../retroachievements.h"
#endif

extern HINSTANCE g_hInst;

HWND WinCreateCheatEditorDialog(HWND owner);   // wsnes9x.cpp
HWND WinCreateCheatSearchDialog(HWND owner);

static_assert(TOOL_HOTKEY_COUNT <= TOOL_HOTKEY_SLOTS, "CustomKeys.Tools needs more slots");
static_assert(ID_TOOLS_OPEN_FIRST + TOOL_COUNT <= ID_TOOLS_OPEN_LAST + 1, "Tools menu ids");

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
	int          splitDlu;       // the picture starts at this x (dialog units): a bar there narrows the panel left of it
	                             // (the bar shows and hides the panel's controls: the tool must not hide them itself)
	int          bottomPanelDlu; // controls from this y (dialog units) keep to the bottom edge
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
const ToolAnchor kCheatSearchAnchors[] = { { IDC_ADDYS, A_SIZE_X | A_SIZE_Y }, { IDOK, A_MOVE_X | A_MOVE_Y },
                                           { IDCANCEL, A_MOVE_X | A_MOVE_Y } };
#define ANCHORS(a) a, (int)_countof(a)

// The tools, in Tools menu order. Add a row (and a ToolId) for a new tool.
const ToolDesc kTools[TOOL_COUNT] = {
	// The cheat editor lays itself out; Cheat Search stretches its list, buttons right, options at the bottom.
	{ "CheatEditor", TOOLS_MENU_CHEAT_EDITOR, HOTKEYS_TOOL_CHEAT_EDITOR, ID_CHEAT_ENTER,
	  NEEDS_GAME, 0, WinCreateCheatEditorDialog, NULL, &GUI.cheatEditorPos, true, true, true,
	  NULL, 0, 0, &CustomKeys.CheatEditorDialog, &CustomKeysExtra.CheatEditorDialog, NULL },
	{ "CheatSearch", TOOLS_MENU_CHEAT_SEARCH, HOTKEYS_TOOL_CHEAT_SEARCH, ID_CHEAT_SEARCH,
	  NEEDS_GAME_WINDOWED, 0, WinCreateCheatSearchDialog, NULL, &GUI.cheatSearchPos, true, true, true,
	  ANCHORS(kCheatSearchAnchors), 210, &CustomKeys.CheatSearchDialog, &CustomKeysExtra.CheatSearchDialog, NULL,
	  ID_CHEAT_APPLY, TOOLS_MENU_APPLY_CHEATS, 0, 160 },
	{ "TileViewer", TOOLS_MENU_TILE_VIEWER, HOTKEYS_TOOL_TILE_VIEWER, ID_DEBUG_VRAM_VIEWER,
	  NEEDS_SNES, 1, WinCreateVRAMViewerDialog, NULL, &GUI.vramViewerPos, true, true, false,
	  ANCHORS(kTileAnchors), 0, NULL, NULL, "ToolTileViewer" },
	{ "TilemapViewer", TOOLS_MENU_TILEMAP_VIEWER, HOTKEYS_TOOL_TILEMAP_VIEWER, ID_DEBUG_TILEMAP_VIEWER,
	  NEEDS_SNES, 1, WinCreateTilemapViewerDialog, NULL, &GUI.tilemapViewerPos, true, true, false,
	  ANCHORS(kTilemapAnchors), 0, NULL, NULL, "ToolTilemapViewer", 0, NULL, 300 },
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

typedef std::basic_string<TCHAR> tstr;

struct Host;

// One open copy of a tool: in its own window, or a tab of a Tool Window.
struct Instance {
	int tool = 0;
	Host *host = nullptr;        // the Tool Window it is a tab of; null: its own window
	HWND hwnd = NULL;            // NULL once it is being destroyed
	LONG_PTR floatStyle = 0, floatExStyle = 0;
	HMENU menu = NULL;           // its menu bar, on the Tool Window while it is a tab
	HMENU dockMenu = NULL;       // system menu: Move to Tool Window >
	RECT floatRect = {};         // a tool keeping its own place: where it floated
	SIZE initClient = {}, minClient = {};
	std::vector<LayoutChild> layout;
	// The panel bar (splitDlu): the panel shows the controls up to stops[stop] (pixels).
	int splitPx = 0, gapPx = 0;
	std::vector<int> stops;
	int stop = 0;
	bool dragging = false;
	DWORD lastBarClick = 0;
};

// A Tool Window: a tabbed window holding the tools the Tool Window Manager put in it.
struct Host {
	tstr name;                   // empty: "Tabbed Window #n"
	std::vector<int> tools;      // its tools, in tab order
	sDialogPos pos = { SDIALOGPOS_UNSET_X, SDIALOGPOS_UNSET_Y, 0, 0 };
	int front = -1;              // the tool in front
	bool open = false;           // config: open when the emulator closed
	std::vector<int> pending;    // its tools that open once what they show is loaded
	HWND wnd = NULL, tabs = NULL;
	bool fresh = false;          // just made, not placed yet
	bool closing = false;
	bool batch = false;          // tabs coming in behind the one in front: none is selected
};

// A tool in no Tool Window has its own window.
struct ToolState {
	bool open = false;           // config: its own window was open when the emulator closed
	bool pending = false;        // reopens once what it shows is loaded
	int panelHidden = 0;         // config: panel columns its bar hides, from the right
};

const int kMaxHosts = 8;

ToolState s_tools[TOOL_COUNT];
std::vector<std::unique_ptr<Host>> s_hosts;          // never empty once loaded
std::vector<std::unique_ptr<Instance>> s_instances;
bool       s_keepAbove = false;
bool       s_reopen = true;
HFONT      s_tabFont = NULL;
HMENU      s_toolsMenu = NULL;
int        s_menuPos[TOOL_COUNT];

const UINT_PTR kSubclassId     = 0x7001;
const UINT_PTR kTabsSubclassId = 0x7002;
const UINT     kDockSysCommand = 0x7E10;   // system menu: Move to Tool Window >, 16 apart per window
const UINT     WM_HOST_EMPTY   = WM_APP + 0x371;
const TCHAR    kHostClass[]    = TEXT("SuperSnes9xToolWindow");

void Dock(Instance *i, Host *h, bool activate);
void Float(Instance *i, bool activate, bool show = true);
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

// The cheat tools share one cheat list and Lua one script window: one place each.
bool SingleInstance(int t)
{
	return kTools[t].cheat || kTools[t].window;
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

int HostIndex(const Host *h)
{
	for (size_t k = 0; k < s_hosts.size(); k++)
		if (s_hosts[k].get() == h)
			return (int)k;
	return -1;
}

Host *HostAt(int k)
{
	return k >= 0 && k < (int)s_hosts.size() ? s_hosts[k].get() : nullptr;
}

tstr DefaultHostName(int k)
{
	TCHAR name[64];
	_sntprintf(name, _countof(name), _L(TOOLS_WINDOW_NAME_N), k + 1);
	name[_countof(name) - 1] = 0;
	return name;
}

tstr HostName(const Host *h)
{
	return h->name.empty() ? DefaultHostName(HostIndex(h)) : h->name;
}

tstr TabText(int t);
Instance *SelectedInstance(const Host *h);

// Its caption: the tab in front, else its name.
void UpdateHostTitle(Host *h)
{
	if (!h->wnd)
		return;
	const Instance *sel = SelectedInstance(h);
	const tstr title = sel ? TabText(sel->tool) : HostName(h);
	TCHAR now[256] = {};
	GetWindowText(h->wnd, now, _countof(now));
	if (title != now)   // a caption set again repaints for nothing
		SetWindowText(h->wnd, title.c_str());
}

bool InHost(const Host *h, int t)
{
	return std::find(h->tools.begin(), h->tools.end(), t) != h->tools.end();
}

void LeaveHost(Host *h, int t)
{
	h->tools.erase(std::remove(h->tools.begin(), h->tools.end(), t), h->tools.end());
	h->pending.erase(std::remove(h->pending.begin(), h->pending.end(), t), h->pending.end());
}

std::vector<Host *> HostsOf(int t)
{
	std::vector<Host *> out;
	for (auto &h : s_hosts)
		if (InHost(h.get(), t))
			out.push_back(h.get());
	return out;
}

// Tool t's copy in Tool Window h (null: its own window).
Instance *FindInstance(int t, const Host *h)
{
	for (auto &i : s_instances)
		if (i->hwnd && i->tool == t && i->host == h)
			return i.get();
	return nullptr;
}

std::vector<Instance *> InstancesOf(int t)
{
	std::vector<Instance *> out;
	for (auto &i : s_instances)
		if (i->hwnd && i->tool == t)
			out.push_back(i.get());
	return out;
}

bool InstanceOpen(const Instance *i)
{
	return i->hwnd && IsWindow(i->hwnd) && (i->host || IsWindowVisible(i->hwnd));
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

// Kept off screen by the compositor (Windows 8+), though shown: it can be painted before it is seen.
void Cloak(HWND w, BOOL on)
{
	typedef HRESULT(WINAPI * SetAttr)(HWND, DWORD, LPCVOID, DWORD);
	static const SetAttr set = (SetAttr)GetProcAddress(LoadLibrary(TEXT("dwmapi")), "DwmSetWindowAttribute");
	if (set)
		set(w, 13 /* DWMWA_CLOAK */, &on, sizeof(on));
}

void CopyIcons(HWND w)
{
	for (WPARAM size : { (WPARAM)ICON_BIG, (WPARAM)ICON_SMALL })
		if (LRESULT icon = SendMessage(GUI.hWnd, WM_GETICON, size, 0))
			SendMessage(w, WM_SETICON, size, icon);
}

// Menu text as a tab label: no mnemonic, no trailing ellipsis.
tstr TabText(int t)
{
	tstr s = _L(kTools[t].menuText), out;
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

void UpdateMinClient(Instance *s);

// Records where each control sits, and how small the window may get.
void BuildLayout(Instance *s)
{
	const ToolDesc &d = kTools[s->tool];
	HWND dlg = s->hwnd;
	s->layout.clear();

	RECT panel = { d.rightPanelDlu, d.bottomPanelDlu, 0, 0 };
	if (d.rightPanelDlu || d.bottomPanelDlu)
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
		if (!listed && d.bottomPanelDlu && k.rc.top >= panel.top)
			k.flags |= A_MOVE_Y;
		s->layout.push_back(k);
	}
	// A group box stretches with the control it frames, and a strip as tall as a
	// stretched control (a canvas's tool panel) grows down with it.
	for (LayoutChild &g : s->layout)
	{
		if (g.flags)
			continue;
		for (const LayoutChild &k : s->layout)
		{
			if (&k == &g || !(k.flags & (A_SIZE_X | A_SIZE_Y)))
				continue;
			if (IsGroupBox(g.hwnd) && Contains(g.rc, k.rc))
				g.flags |= k.flags;
			else if (!IsGroupBox(g.hwnd) && (k.flags & A_SIZE_Y) && g.rc.top == k.rc.top && g.rc.bottom == k.rc.bottom)
				g.flags |= A_SIZE_Y;
		}
	}

	// The panel bar's stops: 0 and each right edge no panel control straddles.
	s->splitPx = 0;
	s->stops.clear();
	if (d.splitDlu)
	{
		RECT sp = { d.splitDlu, 0, 0, 0 };
		MapDialogRect(dlg, &sp);
		int maxRight = 0;
		std::vector<int> rights;
		for (const LayoutChild &k : s->layout)
			if (k.rc.left < sp.left)
			{
				rights.push_back(k.rc.right);
				maxRight = (std::max)(maxRight, (int)k.rc.right);
			}
		if (maxRight > 0 && maxRight < sp.left)
		{
			std::sort(rights.begin(), rights.end());
			rights.erase(std::unique(rights.begin(), rights.end()), rights.end());
			s->stops.push_back(0);
			for (int r : rights)
			{
				bool straddled = false;
				for (const LayoutChild &k : s->layout)
					if (k.rc.left < sp.left && k.rc.left < r && k.rc.right > r)
						straddled = true;
				if (!straddled)
					s->stops.push_back(r);
			}
			s->splitPx = sp.left;
			s->gapPx = sp.left - maxRight;
			const int last = (int)s->stops.size() - 1;
			s->stop = (std::max)(0, last - (std::max)(0, s_tools[s->tool].panelHidden));
		}
	}
	UpdateMinClient(s);
}

// How far the picture side moves left: the panel's hidden width.
int PanelShrink(const Instance *s)
{
	if (!s->splitPx)
		return 0;
	const int right = s->stops[s->stop];
	return s->splitPx - (right ? right + s->gapPx : s->gapPx);
}

// A panel control the bar hides.
bool PanelHides(const Instance *s, const LayoutChild &k)
{
	return s->splitPx && k.rc.left < s->splitPx && k.rc.right > s->stops[s->stop];
}

// The bar between the panel and the picture, in client pixels.
RECT PanelBar(const Instance *s)
{
	RECT cr;
	GetClientRect(s->hwnd, &cr);
	const int x = s->splitPx - PanelShrink(s);
	return { x - s->gapPx, 0, x, cr.bottom };
}

// The smallest client that keeps every shown fixed control in and a stretched
// one at least kStretch across.
void UpdateMinClient(Instance *s)
{
	// A right column above a bottom row: smaller than at first, they would run into each other.
	if (kTools[s->tool].rightPanelDlu && kTools[s->tool].bottomPanelDlu)
	{
		s->minClient = s->initClient;
		return;
	}
	const int kStretch = 64, kMargin = 6;
	const int shrink = PanelShrink(s);
	int minW = 0, minH = 0;
	for (const LayoutChild &k : s->layout)
	{
		if (PanelHides(s, k))
			continue;
		const int left = (s->splitPx && k.rc.left >= s->splitPx) ? shrink : 0;   // the picture side moved left
		const int w = (k.flags & A_SIZE_X) ? k.rc.left - left + kStretch + (s->initClient.cx - k.rc.right)
		            : (k.flags & A_MOVE_X) ? s->initClient.cx - k.rc.left
		            : k.rc.right - left + kMargin;
		const int h = (k.flags & A_SIZE_Y) ? k.rc.top + kStretch + (s->initClient.cy - k.rc.bottom)
		            : (k.flags & A_MOVE_Y) ? s->initClient.cy - k.rc.top
		            : k.rc.bottom + kMargin;
		minW = (std::max)(minW, w);
		minH = (std::max)(minH, h);
	}
	s->minClient.cx = (std::min)(minW, (int)s->initClient.cx);
	s->minClient.cy = (std::min)(minH, (int)s->initClient.cy);
}

void ApplyLayout(Instance *s)
{
	if (s->layout.empty())
		return;
	RECT cr;
	GetClientRect(s->hwnd, &cr);
	const int dx = cr.right - s->initClient.cx, dy = cr.bottom - s->initClient.cy;
	const int shrink = PanelShrink(s);
	HWND focus = GetFocus();
	bool focusHidden = false;
	HDWP dwp = BeginDeferWindowPos((int)s->layout.size());
	for (const LayoutChild &k : s->layout)
	{
		if ((!k.flags && !s->splitPx) || !dwp)
			continue;
		const bool picture = s->splitPx && k.rc.left >= s->splitPx && !(k.flags & A_MOVE_X);
		const int x = k.rc.left + ((k.flags & A_MOVE_X) ? dx : 0) - (picture ? shrink : 0);
		const int y = k.rc.top  + ((k.flags & A_MOVE_Y) ? dy : 0);
		const int w = k.rc.right - k.rc.left + ((k.flags & A_SIZE_X) ? dx + (picture ? shrink : 0) : 0);
		const int h = k.rc.bottom - k.rc.top + ((k.flags & A_SIZE_Y) ? dy : 0);
		UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
		if (!(k.flags & (A_SIZE_X | A_SIZE_Y)))
			flags |= SWP_NOSIZE;   // a combo's height is its drop-down's
		if (s->splitPx && k.rc.left < s->splitPx)
		{
			const bool hide = PanelHides(s, k);
			flags |= hide ? SWP_HIDEWINDOW : SWP_SHOWWINDOW;
			focusHidden |= hide && focus && (focus == k.hwnd || IsChild(k.hwnd, focus));
		}
		dwp = DeferWindowPos(dwp, k.hwnd, NULL, x, y, (std::max)(w, 1), (std::max)(h, 1), flags);
	}
	if (dwp)
		EndDeferWindowPos(dwp);
	if (focusHidden)
		SetFocus(s->hwnd);
	InvalidateRect(s->hwnd, NULL, TRUE);
}

// The bar dragged or double-clicked: show the panel up to stop `stop`.
void SetPanelStop(Instance *s, int stop)
{
	stop = (std::max)(0, (std::min)(stop, (int)s->stops.size() - 1));
	if (stop == s->stop)
		return;
	s->stop = stop;
	UpdateMinClient(s);
	ApplyLayout(s);
	s_tools[s->tool].panelHidden = (int)s->stops.size() - 1 - stop;
}

// The stop whose bar sits nearest x.
int NearestPanelStop(const Instance *s, int x)
{
	int best = 0, bestDist = INT_MAX;
	for (int i = 0; i < (int)s->stops.size(); i++)
	{
		const int bar = s->stops[i] ? s->stops[i] + s->gapPx / 2 : s->gapPx / 2;
		if (abs(x - bar) < bestDist)
		{
			bestDist = abs(x - bar);
			best = i;
		}
	}
	return best;
}

// A grip of dots in the middle of the bar.
void PaintPanelBar(const Instance *s)
{
	const RECT bar = PanelBar(s);
	HDC dc = GetDC(s->hwnd);
	const int cx = (bar.left + bar.right) / 2, cy = (bar.top + bar.bottom) / 2;
	for (int i = -2; i <= 2; i++)
	{
		RECT dot = { cx - 1, cy + i * 5 - 1, cx + 1, cy + i * 5 + 1 };
		FillRect(dc, &dot, GetSysColorBrush(COLOR_BTNSHADOW));
	}
	ReleaseDC(s->hwnd, dc);
}

// ------------------------------------------------------------ floating

void SaveFloating(Instance *s)
{
	const ToolDesc &d = kTools[s->tool];
	if (d.pos && s->hwnd && !s->host && IsWindowVisible(s->hwnd))
		DlgSavePos(s->hwnd, *d.pos, d.resizable);
}

SIZE WindowSizeFor(HWND w, SIZE client)
{
	RECT r = { 0, 0, client.cx, client.cy };
	AdjustWindowRectEx(&r, (DWORD)GetWindowLongPtr(w, GWL_STYLE), GetMenu(w) != NULL,
	                   (DWORD)GetWindowLongPtr(w, GWL_EXSTYLE));
	return { r.right - r.left, r.bottom - r.top };
}

// First time open: over the game window, each one a step down from the one before.
void DefaultPlace(int index, sDialogPos &p)
{
	RECT mr;
	GetWindowRect(GUI.hWnd, &mr);
	const int step = GetSystemMetrics(SM_CYCAPTION) + GetSystemMetrics(SM_CYFRAME);
	p.x = mr.left + 48 + step * index;
	p.y = mr.top + 48 + step * index;
}

void PlaceFloating(Instance *s)
{
	const ToolDesc &d = kTools[s->tool];
	sDialogPos p = *d.pos;
	if (!d.resizable || p.w <= 0 || p.h <= 0)
	{
		const SIZE size = WindowSizeFor(s->hwnd, s->initClient);
		p.w = size.cx;
		p.h = size.cy;
	}
	if (p.x == SDIALOGPOS_UNSET_X || p.y == SDIALOGPOS_UNSET_Y)
		DefaultPlace(s->tool, p);
	DlgApplySavedPos(s->hwnd, p);
}

// The system menu's Move to Tool Window >, filled with the Tool Windows when it opens.
void AddDockItem(Instance *s)
{
	if (HMENU sys = GetSystemMenu(s->hwnd, FALSE))
	{
		s->dockMenu = CreatePopupMenu();
		AppendMenu(sys, MF_SEPARATOR, 0, NULL);
		AppendMenu(sys, MF_POPUP, (UINT_PTR)s->dockMenu, _L(TOOLS_MOVE_TO_TOOL_WINDOW));
	}
}

void FillDockMenu(Instance *s)
{
	if (!s->dockMenu)
		return;
	while (GetMenuItemCount(s->dockMenu) > 0)
		DeleteMenu(s->dockMenu, 0, MF_BYPOSITION);
	for (size_t k = 0; k < s_hosts.size(); k++)
		AppendMenu(s->dockMenu, MF_STRING, kDockSysCommand + 16 * (UINT)k, HostName(s_hosts[k].get()).c_str());
}

// Takes charge of a tool's window: made here, or (Lua) made where it lives.
Instance *Adopt(int t, HWND w)
{
	const ToolDesc &d = kTools[t];
	auto made = std::make_unique<Instance>();
	Instance *s = made.get();
	s->tool = t;
	s->hwnd = w;
	SetWindowSubclass(w, ToolProc, kSubclassId, (DWORD_PTR)s);
	CopyIcons(w);
	RECT cr;
	GetClientRect(w, &cr);
	s->initClient = { cr.right, cr.bottom };
	s->minClient = s->initClient;
	if (d.window)
	{
		// Its own smallest size, in client terms, for the Tool Window's.
		MINMAXINFO mmi = {};
		SendMessage(w, WM_GETMINMAXINFO, 0, (LPARAM)&mmi);
		RECT frame = {};
		AdjustWindowRectEx(&frame, (DWORD)GetWindowLongPtr(w, GWL_STYLE), GetMenu(w) != NULL,
		                   (DWORD)GetWindowLongPtr(w, GWL_EXSTYLE));
		if (mmi.ptMinTrackSize.x > 0 && mmi.ptMinTrackSize.y > 0)
			s->minClient = { (std::max)(1L, mmi.ptMinTrackSize.x - (frame.right - frame.left)),
			                 (std::max)(1L, mmi.ptMinTrackSize.y - (frame.bottom - frame.top)) };
	}
	if (d.anchors)
		BuildLayout(s);
	if (s->splitPx)
		ApplyLayout(s);   // the panel as narrow as it was left
	if (d.dockable)
		AddDockItem(s);
	// A taskbar button even while owned (Always on Top); seen at its next show.
	SetWindowLongPtr(w, GWL_EXSTYLE, GetWindowLongPtr(w, GWL_EXSTYLE) | WS_EX_APPWINDOW);
	s->floatStyle = GetWindowLongPtr(w, GWL_STYLE) & ~WS_VISIBLE;
	s->floatExStyle = GetWindowLongPtr(w, GWL_EXSTYLE);
	s_instances.push_back(std::move(made));
	return s;
}

// A new copy of tool t, hidden; a one-place tool hands back the copy it has.
Instance *Create(int t)
{
	if (SingleInstance(t))
	{
		std::vector<Instance *> have = InstancesOf(t);
		if (!have.empty())
			return have[0];
		if (kTools[t].window)   // Lua's window, made elsewhere: taken over
			if (HWND w = kTools[t].window())
				if (IsWindow(w))
					return Adopt(t, w);
	}
	// A new dialog takes activation even while hidden; docked, it leaves Windows nothing
	// to activate when its Tabbed Window closes, so the game fell behind other apps.
	HWND before = GetActiveWindow();
	HWND w = kTools[t].create(ToolWindows_Owner());
	if (w && GetActiveWindow() == w && before && IsWindow(before))
		SetActiveWindow(before);
	return w ? Adopt(t, w) : nullptr;
}

void CloseInstance(Instance *s)
{
	if (!s->hwnd)
		return;
	if (kTools[s->tool].window)
		SendMessage(s->hwnd, WM_CLOSE, 0, 0);   // it hides; never destroyed here
	else
		DestroyWindow(s->hwnd);
}

// Tool t in its own window.
void OpenOwn(int t, bool activate)
{
	s_tools[t].pending = false;
	Instance *s = FindInstance(t, nullptr);
	if (!s)
	{
		s = Create(t);
		if (!s)
			return;
		if (s->host)   // a one-place tool still in a Tool Window: out of it
		{
			Float(s, activate);
			return;
		}
	}
	if (kTools[t].pos && !IsWindowVisible(s->hwnd))
		PlaceFloating(s);
	BringUp(s->hwnd, activate);
}

// Tool t as a tab of Tool Window h.
Instance *OpenIn(Host *h, int t, bool activate)
{
	Instance *s = FindInstance(t, h);
	if (!s)
		s = Create(t);
	if (s)
		Dock(s, h, activate);
	return s;
}

void SelectTab(Instance *s);
void ShowFront(Host *h, int want, bool activate);

// Tools ts into Tool Window h, `want` first: up at once, with the rest docked behind it. False: none docked.
bool DockTools(Host *h, std::vector<int> ts, int want, bool activate)
{
	auto it = std::find(ts.begin(), ts.end(), want);
	if (it != ts.end())
		std::rotate(ts.begin(), it, it + 1);
	bool docked = false, up = h->wnd && IsWindowVisible(h->wnd);
	h->batch = true;
	for (int t : ts)
	{
		if (!OpenIn(h, t, false))
			continue;
		h->pending.erase(std::remove(h->pending.begin(), h->pending.end(), t), h->pending.end());
		docked = true;
		if (!up && h->wnd)
		{
			Cloak(h->wnd, TRUE);   // first seen whole, painted now and not after the other tabs are made
			ShowFront(h, want, activate);
			RedrawWindow(h->wnd, NULL, NULL, RDW_UPDATENOW | RDW_ALLCHILDREN);
			Cloak(h->wnd, FALSE);
			up = true;
		}
	}
	h->batch = false;
	if (docked && h->wnd)
		ShowFront(h, want, activate);
	return docked;
}

// A Tool Window with its tools: `clicked` (-1: none) whatever, the rest when they can show something.
void OpenHost(Host *h, int clicked, bool activate)
{
	std::vector<int> ts;
	for (int t : h->tools)
		if (t == clicked || OpensQuietly(t))
			ts.push_back(t);
	const int want = clicked >= 0 ? clicked : h->front;
	if (!DockTools(h, ts, want, activate) && h->wnd)
		ShowFront(h, want, activate);
}

// A tool's menu entry or hotkey: every Tool Window it is in, else its own window.
void ShowTool(int t, bool activate)
{
	const std::vector<Host *> hosts = HostsOf(t);
	if (hosts.empty())
	{
		OpenOwn(t, activate);
		return;
	}
	for (auto it = hosts.rbegin(); it != hosts.rend(); ++it)   // the first ends in front
		OpenHost(*it, t, activate);
}

// ------------------------------------------------------------ Tool Window

int TabCount(const Host *h)
{
	return h->tabs && IsWindow(h->tabs) ? TabCtrl_GetItemCount(h->tabs) : 0;
}

Instance *TabInstance(const Host *h, int index)
{
	TCITEM item = {};
	item.mask = TCIF_PARAM;
	return TabCtrl_GetItem(h->tabs, index, &item) ? (Instance *)item.lParam : nullptr;
}

int TabIndexOf(const Instance *s)
{
	if (!s->host)
		return -1;
	for (int i = 0; i < TabCount(s->host); i++)
		if (TabInstance(s->host, i) == s)
			return i;
	return -1;
}

Instance *SelectedInstance(const Host *h)
{
	const int i = TabCount(h) ? TabCtrl_GetCurSel(h->tabs) : -1;
	return i >= 0 ? TabInstance(h, i) : nullptr;
}

// The Tool Window a window is in or is.
Host *HostFromWindow(HWND w)
{
	HWND root = w ? GetAncestor(w, GA_ROOT) : NULL;
	for (auto &h : s_hosts)
		if (root && h->wnd == root)
			return h.get();
	return nullptr;
}

// Tool size in the tab -> Tool Window size.
SIZE HostSizeFor(const Host *h, SIZE client)
{
	RECT r = { 0, 0, client.cx, client.cy };
	TabCtrl_AdjustRect(h->tabs, TRUE, &r);
	return WindowSizeFor(h->wnd, { r.right - r.left, r.bottom - r.top });
}

void LayoutHost(Host *h)
{
	if (!h->wnd || !h->tabs)
		return;
	RECT cr;
	GetClientRect(h->wnd, &cr);
	SetWindowPos(h->tabs, NULL, 0, 0, cr.right, cr.bottom, SWP_NOZORDER | SWP_NOACTIVATE);
	RECT page = cr;
	TabCtrl_AdjustRect(h->tabs, FALSE, &page);
	for (auto &s : s_instances)
		if (s->hwnd && s->host == h)
			SetWindowPos(s->hwnd, HWND_TOP, page.left, page.top,
			             (std::max)(1, (int)(page.right - page.left)), (std::max)(1, (int)(page.bottom - page.top)),
			             SWP_NOACTIVATE);
}

// The menu bar of the tab in front, if it has one.
void SetHostMenu(Host *h, HMENU menu)
{
	if (h->wnd && GetMenu(h->wnd) != menu)
		SetMenu(h->wnd, menu);
}

void ShowSelected(Host *h)
{
	Instance *sel = SelectedInstance(h);
	HWND focus = GetFocus();
	for (auto &s : s_instances)
		if (s->hwnd && s->host == h && s.get() != sel)
			ShowWindow(s->hwnd, SW_HIDE);
	SetHostMenu(h, sel ? sel->menu : NULL);
	UpdateHostTitle(h);
	if (!sel)
		return;
	h->front = sel->tool;
	ShowWindow(sel->hwnd, SW_SHOWNA);
	DebugViewers_RefreshIfLive(sel->hwnd);   // it skipped frames while behind
	if (GetActiveWindow() == h->wnd && (!focus || !IsWindowVisible(focus)))
		SetFocus(sel->hwnd);
}

void SelectTab(Instance *s)
{
	const int i = TabIndexOf(s);
	if (i < 0)
		return;
	TabCtrl_SetCurSel(s->host->tabs, i);
	ShowSelected(s->host);
}

// After tabs came in hidden: tool `want` in front (else the selected tab, else the first), the Tool Window up.
void ShowFront(Host *h, int want, bool activate)
{
	Instance *f = FindInstance(want, h);
	if (!f)
		f = SelectedInstance(h);
	if (!f && TabCount(h))
		f = TabInstance(h, 0);
	if (f)
		SelectTab(f);
	BringUp(h->wnd, activate);
}

// After a drag: its tools in the order the tabs now stand, closed ones keeping their places.
void SaveTabOrder(Host *h)
{
	std::vector<int> shown;
	for (int i = 0; i < TabCount(h); i++)
		if (Instance *s = TabInstance(h, i))
			shown.push_back(s->tool);
	size_t next = 0;
	for (int &t : h->tools)
		if (next < shown.size() && std::find(shown.begin(), shown.end(), t) != shown.end())
			t = shown[next++];
}

void MoveTab(Host *h, int from, int to)
{
	TCHAR text[128];
	TCITEM item = {};
	item.mask = TCIF_TEXT | TCIF_PARAM;
	item.pszText = text;
	item.cchTextMax = _countof(text);
	if (!TabCtrl_GetItem(h->tabs, from, &item))
		return;
	const bool selected = TabCtrl_GetCurSel(h->tabs) == from;
	TabCtrl_DeleteItem(h->tabs, from);
	TabCtrl_InsertItem(h->tabs, to, &item);
	if (selected)
		TabCtrl_SetCurSel(h->tabs, to);   // the same tool: nothing to show or hide
}

// This copy into Tool Window `to`: the tool leaves the one it was in.
void MoveTo(Instance *s, Host *to, bool activate)
{
	const int t = s->tool;
	if (s->host)
		LeaveHost(s->host, t);
	if (!InHost(to, t))
		to->tools.push_back(t);
	Instance *there = FindInstance(t, to);
	if (there && there != s)   // it was there already
	{
		CloseInstance(s);
		SelectTab(there);
		BringUp(to->wnd, activate);
		return;
	}
	Dock(s, to, activate);
}

// Out of every Tool Window, into its own: its other copies close.
void MoveOut(Instance *s)
{
	const int t = s->tool;
	for (auto &h : s_hosts)
		LeaveHost(h.get(), t);
	for (Instance *o : InstancesOf(t))
		if (o != s)
			CloseInstance(o);
	Float(s, true);
}

int  s_dragTab = -1;      // the tab being dragged, by index
bool s_dragMoved = false;
int  s_dragFromX = 0, s_dragFromY = 0;

// Another Tool Window under the pointer: where a dragged tab drops.
Host *DropHost(const Host *from)
{
	POINT pt;
	GetCursorPos(&pt);
	Host *h = HostFromWindow(WindowFromPoint(pt));
	return h != from ? h : nullptr;
}

// Dragging a tab left or right moves it, the order kept for next time; dropped
// on another Tool Window, it moves there.
LRESULT CALLBACK TabsProc(HWND w, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR ref)
{
	Host *h = (Host *)ref;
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
		s_dragFromY = hit.pt.y;
		s_dragMoved = false;
		if (s_dragTab >= 0)
			SetCapture(w);
		return r;
	}
	case WM_MOUSEMOVE:
		if (s_dragTab >= 0 && GetCapture() == w)
		{
			const int x = GET_X_LPARAM(lParam), y = GET_Y_LPARAM(lParam);
			if (!s_dragMoved && abs(x - s_dragFromX) < GetSystemMetrics(SM_CXDRAG) &&
			    abs(y - s_dragFromY) < GetSystemMetrics(SM_CYDRAG))
				return 0;
			s_dragMoved = true;
			if (DropHost(h))
			{
				SetCursor(LoadCursor(NULL, IDC_SIZEALL));
				return 0;
			}
			SetCursor(LoadCursor(NULL, IDC_ARROW));
			// Past the middle of the neighbour it heads for, so unequal widths don't flip back.
			RECT r;
			if (s_dragTab + 1 < TabCount(h) && TabCtrl_GetItemRect(w, s_dragTab + 1, &r) && x > (r.left + r.right) / 2)
			{
				MoveTab(h, s_dragTab, s_dragTab + 1);
				s_dragTab++;
			}
			else if (s_dragTab > 0 && TabCtrl_GetItemRect(w, s_dragTab - 1, &r) && x < (r.left + r.right) / 2)
			{
				MoveTab(h, s_dragTab, s_dragTab - 1);
				s_dragTab--;
			}
			return 0;
		}
		break;
	case WM_LBUTTONUP:
		if (s_dragTab >= 0)
		{
			const bool moved = s_dragMoved;
			Instance *s = TabInstance(h, s_dragTab);
			s_dragTab = -1;
			if (GetCapture() == w)
				ReleaseCapture();
			if (moved)
			{
				SaveTabOrder(h);
				if (Host *to = DropHost(h))
					if (s)
						MoveTo(s, to, true);
				WinSaveConfigFile();   // the new order kept now, not only at a normal exit
			}
		}
		break;
	case WM_CAPTURECHANGED:
		if (s_dragTab >= 0)
		{
			s_dragTab = -1;
			if (s_dragMoved)
			{
				SaveTabOrder(h);
				WinSaveConfigFile();
			}
		}
		break;
	case WM_NCDESTROY:
		RemoveWindowSubclass(w, TabsProc, kTabsSubclassId);
		break;
	}
	return DefSubclassProc(w, msg, wParam, lParam);
}

void InsertTab(Instance *s)
{
	Host *h = s->host;
	auto rank = [h](int t) { return std::find(h->tools.begin(), h->tools.end(), t) - h->tools.begin(); };
	int at = 0;   // tabs keep the Tool Window's order
	for (int i = 0; i < TabCount(h); i++)
		if (Instance *o = TabInstance(h, i))
			if (rank(o->tool) < rank(s->tool))
				at = i + 1;
	tstr text = TabText(s->tool);
	TCITEM item = {};
	item.mask = TCIF_TEXT | TCIF_PARAM;
	item.pszText = &text[0];
	item.lParam = (LPARAM)s;
	Instance *sel = SelectedInstance(h);
	TabCtrl_InsertItem(h->tabs, at, &item);
	if (sel)
		TabCtrl_SetCurSel(h->tabs, TabIndexOf(sel));   // a tab put before it leaves the same one in front
}

void RemoveTab(Instance *s)
{
	Host *h = s->host;
	const int i = TabIndexOf(s);
	if (!h || i < 0)
		return;
	const bool selected = TabCtrl_GetCurSel(h->tabs) == i;
	TabCtrl_DeleteItem(h->tabs, i);
	const int count = TabCount(h);
	if (selected && count && !h->closing)   // closing: no tab shown just to go, the one in front kept
	{
		TabCtrl_SetCurSel(h->tabs, (std::min)(i, count - 1));
		ShowSelected(h);
	}
	if (!count)
		SetHostMenu(h, NULL);   // the menu goes back to its tool, not down with the Tool Window
	// Not from inside a tool's destruction: the Tool Window goes once it is empty.
	if (!count && !h->closing && h->wnd)
		PostMessage(h->wnd, WM_HOST_EMPTY, 0, 0);
}

void CloseHost(Host *h)
{
	h->closing = true;
	std::vector<Instance *> tabs;
	for (auto &s : s_instances)
		if (s->hwnd && s->host == h)
			tabs.push_back(s.get());
	for (Instance *s : tabs)
		CloseInstance(s);
	h->closing = false;
	SetHostMenu(h, NULL);
	if (h->wnd)
		DestroyWindow(h->wnd);
}

void TabMenu(Host *h)
{
	POINT pt;
	GetCursorPos(&pt);
	TCHITTESTINFO hit = {};
	hit.pt = pt;
	ScreenToClient(h->tabs, &hit.pt);
	const int i = TabCtrl_HitTest(h->tabs, &hit);
	Instance *s = i >= 0 ? TabInstance(h, i) : nullptr;
	if (!s)
		return;
	enum { CMD_FLOAT = 1, CMD_CLOSE, CMD_MOVE_FIRST };
	HMENU menu = CreatePopupMenu();
	HMENU move = CreatePopupMenu();
	for (size_t k = 0; k < s_hosts.size(); k++)
		AppendMenu(move, MF_STRING | (s_hosts[k].get() == h ? MF_CHECKED | MF_GRAYED : 0), CMD_MOVE_FIRST + k,
		           HostName(s_hosts[k].get()).c_str());
	AppendMenu(menu, MF_POPUP, (UINT_PTR)move, _L(TOOLS_MOVE_TO));
	AppendMenu(menu, MF_STRING, CMD_FLOAT, _L(TOOLS_MOVE_OUT_OF_TOOL_WINDOW));
	AppendMenu(menu, MF_STRING, CMD_CLOSE, _L(TOOLS_CLOSE));
	const int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, h->wnd, NULL);
	DestroyMenu(menu);   // and its submenu
	if (cmd == CMD_FLOAT)
		MoveOut(s);
	else if (cmd == CMD_CLOSE)
		SendMessage(s->hwnd, WM_CLOSE, 0, 0);
	else if (Host *to = HostAt(cmd - CMD_MOVE_FIRST))
		MoveTo(s, to, true);
}

LRESULT CALLBACK HostProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	if (msg == WM_NCCREATE)
		SetWindowLongPtr(hwnd, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCT *)lParam)->lpCreateParams);
	Host *h = (Host *)GetWindowLongPtr(hwnd, GWLP_USERDATA);
	if (!h)
		return DefWindowProc(hwnd, msg, wParam, lParam);

	Instance *front = SelectedInstance(h);
	// The screenshot hotkeys a viewer takes: to the tab in front.
	if (msg == ViewerSaveMessage() || msg == ViewerCopyMessage())
		return front ? SendMessage(front->hwnd, msg, wParam, lParam) : 0;
	const bool menuOwner = front && front->menu && GetMenu(hwnd) == front->menu;
	switch (msg)
	{
	case WM_COMMAND:
		// Its menu bar's commands go to the tab that owns it.
		if (!lParam && menuOwner)
			return SendMessage(front->hwnd, msg, wParam, lParam);
		break;
	case WM_INITMENU:
	case WM_INITMENUPOPUP:
		if (menuOwner)   // and on to the default, which keeps the system menu current
			SendMessage(front->hwnd, msg, wParam, lParam);
		break;
	case WM_ACTIVATE:
		// A tool keeping its own window tidies up as if it were the one deactivated.
		if (LOWORD(wParam) == WA_INACTIVE && front && kTools[front->tool].window)
			SendMessage(front->hwnd, msg, wParam, lParam);
		break;
	case WM_SIZE:
		if (wParam != SIZE_MINIMIZED)
		{
			LayoutHost(h);
			if (front)
				DebugViewers_RefreshIfLive(front->hwnd);
		}
		return 0;
	case WM_GETMINMAXINFO:
		if (h->tabs)
		{
			MINMAXINFO *mmi = (MINMAXINFO *)lParam;
			for (auto &s : s_instances)
				if (s->hwnd && s->host == h)
				{
					const SIZE need = HostSizeFor(h, s->minClient);
					mmi->ptMinTrackSize.x = (std::max)(mmi->ptMinTrackSize.x, need.cx);
					mmi->ptMinTrackSize.y = (std::max)(mmi->ptMinTrackSize.y, need.cy);
				}
		}
		return 0;
	case WM_NOTIFY:
	{
		const NMHDR *nm = (const NMHDR *)lParam;
		if (nm->hwndFrom == h->tabs && nm->code == TCN_SELCHANGE)
		{
			ShowSelected(h);
			return 0;
		}
		if (nm->hwndFrom == h->tabs && nm->code == NM_RCLICK)
		{
			TabMenu(h);
			return TRUE;
		}
		break;
	}
	case WM_SETFOCUS:
		if (front)
			SetFocus(front->hwnd);
		return 0;
	case WM_EXITSIZEMOVE:
		DlgSavePos(hwnd, h->pos, true);
		break;
	case WM_HOST_EMPTY:
		if (!TabCount(h))
		{
			SetHostMenu(h, NULL);
			DestroyWindow(hwnd);
		}
		return 0;
	case WM_CLOSE:
		CloseHost(h);
		return 0;
	case WM_DESTROY:
		DlgSavePos(hwnd, h->pos, true);
		h->wnd = h->tabs = NULL;
		SetWindowLongPtr(hwnd, GWLP_USERDATA, 0);
		break;
	}
	return DefWindowProc(hwnd, msg, wParam, lParam);
}

bool EnsureHost(Host *h)
{
	if (h->wnd)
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
	h->wnd = CreateWindowEx(WS_EX_APPWINDOW, kHostClass, HostName(h).c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
	                        CW_USEDEFAULT, CW_USEDEFAULT, 320, 240, ToolWindows_Owner(), NULL, g_hInst, h);
	if (!h->wnd)
		return false;
	h->tabs = CreateWindowEx(0, WC_TABCONTROL, TEXT(""), WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | TCS_FOCUSNEVER,
	                         0, 0, 0, 0, h->wnd, NULL, g_hInst, NULL);
	SendMessage(h->tabs, WM_SETFONT, (WPARAM)s_tabFont, FALSE);
	SetWindowSubclass(h->tabs, TabsProc, kTabsSubclassId, (DWORD_PTR)h);
	CopyIcons(h->wnd);
	h->fresh = true;
	return true;
}

// Placed when first used: saved, else sized for the tool it opened with.
void PlaceHost(Host *h, const Instance *s)
{
	if (!h->fresh)
		return;
	h->fresh = false;
	sDialogPos p = h->pos;
	if (p.w <= 0 || p.h <= 0)
	{
		const SIZE size = HostSizeFor(h, s->initClient);
		p.w = size.cx;
		p.h = size.cy;
	}
	if (p.x == SDIALOGPOS_UNSET_X || p.y == SDIALOGPOS_UNSET_Y)
		DefaultPlace(HostIndex(h) * 3, p);
	DlgApplySavedPos(h->wnd, p);
}

// Grows the Tool Window when a tool needs more room than it has.
void FitHost(Host *h, const Instance *s)
{
	if (IsZoomed(h->wnd))
		return;
	RECT wr;
	GetWindowRect(h->wnd, &wr);
	const SIZE need = HostSizeFor(h, s->minClient);
	const int cx = (std::max)((int)need.cx, (int)(wr.right - wr.left));
	const int cy = (std::max)((int)need.cy, (int)(wr.bottom - wr.top));
	if (cx != wr.right - wr.left || cy != wr.bottom - wr.top)
		SetWindowPos(h->wnd, NULL, 0, 0, cx, cy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// Into Tool Window h: from its own window, or from another Tool Window.
void Dock(Instance *s, Host *h, bool activate)
{
	HWND w = s->hwnd;
	if (!w || !h || !EnsureHost(h))
		return;
	if (s->host && s->host != h)
	{
		ShowWindow(w, SW_HIDE);
		RemoveTab(s);   // from the one it was in
		s->host = h;
		SetParent(w, h->wnd);
		InsertTab(s);
		PlaceHost(h, s);
		FitHost(h, s);
		LayoutHost(h);
	}
	else if (!s->host)
	{
		SaveFloating(s);
		if (kTools[s->tool].window)
			GetWindowRect(w, &s->floatRect);   // keeps its own place
		s->menu = GetMenu(w);
		if (s->menu)
			SetMenu(w, NULL);   // a child can't have one: the Tool Window shows it
		ShowWindow(w, SW_HIDE);
		s->floatStyle = GetWindowLongPtr(w, GWL_STYLE) & ~(WS_VISIBLE | WS_MAXIMIZE | WS_MINIMIZE);
		s->floatExStyle = GetWindowLongPtr(w, GWL_EXSTYLE);
		SetWindowLongPtr(w, GWL_STYLE, (s->floatStyle & ~(WS_POPUP | WS_CAPTION | WS_THICKFRAME | WS_SYSMENU |
		                                                  WS_MINIMIZEBOX | WS_MAXIMIZEBOX)) | WS_CHILD | WS_CLIPSIBLINGS);
		SetWindowLongPtr(w, GWL_EXSTYLE, (s->floatExStyle & ~(WS_EX_DLGMODALFRAME | WS_EX_WINDOWEDGE | WS_EX_APPWINDOW |
		                                                      WS_EX_TOOLWINDOW)) | WS_EX_CONTROLPARENT);
		SetParent(w, h->wnd);
		SetWindowPos(w, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
		s->host = h;
		InsertTab(s);
		PlaceHost(h, s);
		FitHost(h, s);
		LayoutHost(h);
	}
	if (h->batch)
	{
		if (IsWindowVisible(h->wnd))
			UpdateWindow(h->tabs);   // its tab shows as it comes in
		return;
	}
	SelectTab(s);
	BringUp(h->wnd, activate);
}

void Float(Instance *s, bool activate, bool show)
{
	HWND w = s->hwnd;
	if (!w || !s->host)
		return;
	ShowWindow(w, SW_HIDE);
	RemoveTab(s);
	s->host = nullptr;
	SetParent(w, NULL);
	SetWindowLongPtr(w, GWL_STYLE, s->floatStyle);
	SetWindowLongPtr(w, GWL_EXSTYLE, s->floatExStyle);
	SetWindowLongPtr(w, GWLP_HWNDPARENT, (LONG_PTR)ToolWindows_Owner());
	SetWindowPos(w, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
	if (s->menu)
	{
		SetMenu(w, s->menu);
		s->menu = NULL;
	}
	if (kTools[s->tool].pos)
		PlaceFloating(s);
	else if (s->floatRect.right > s->floatRect.left)
		SetWindowPos(w, NULL, s->floatRect.left, s->floatRect.top, s->floatRect.right - s->floatRect.left,
		             s->floatRect.bottom - s->floatRect.top, SWP_NOZORDER | SWP_NOACTIVATE);
	if (show)
		BringUp(w, activate);
}

LRESULT CALLBACK ToolProc(HWND w, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR ref)
{
	Instance *s = (Instance *)ref;
	switch (msg)
	{
	case WM_SIZE:
		if (wParam != SIZE_MINIMIZED && s->hwnd)
		{
			ApplyLayout(s);
			DebugViewers_RefreshIfLive(w);   // back from minimized, it skipped frames
		}
		break;
	case WM_GETMINMAXINFO:
	{
		LRESULT r = DefSubclassProc(w, msg, wParam, lParam);
		if (!s->layout.empty() && !s->host)
		{
			const SIZE min = WindowSizeFor(w, s->minClient);
			MINMAXINFO *mmi = (MINMAXINFO *)lParam;
			mmi->ptMinTrackSize.x = min.cx;
			mmi->ptMinTrackSize.y = min.cy;
		}
		return r;
	}
	case WM_EXITSIZEMOVE:
		SaveFloating(s);
		break;
	case WM_SETCURSOR:
		if (s->splitPx && (HWND)wParam == w && LOWORD(lParam) == HTCLIENT)
		{
			POINT pt;
			GetCursorPos(&pt);
			ScreenToClient(w, &pt);
			const RECT bar = PanelBar(s);
			if (s->dragging || PtInRect(&bar, pt))
			{
				SetCursor(LoadCursor(NULL, IDC_SIZEWE));
				return TRUE;
			}
		}
		break;
	case WM_LBUTTONDOWN:
		if (s->splitPx)
		{
			const POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
			const RECT bar = PanelBar(s);
			if (!PtInRect(&bar, pt))
				break;
			const DWORD now = (DWORD)GetMessageTime();
			if (s->lastBarClick && now - s->lastBarClick <= GetDoubleClickTime())
			{
				s->lastBarClick = 0;   // a double-click: the whole panel back
				SetPanelStop(s, (int)s->stops.size() - 1);
				return 0;
			}
			s->lastBarClick = now;
			s->dragging = true;
			SetCapture(w);
			return 0;
		}
		break;
	case WM_LBUTTONDBLCLK:   // a class with CS_DBLCLKS sends this for the second click
		if (s->splitPx)
		{
			const POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
			const RECT bar = PanelBar(s);
			if (!PtInRect(&bar, pt))
				break;
			s->lastBarClick = 0;
			SetPanelStop(s, (int)s->stops.size() - 1);
			return 0;
		}
		break;
	case WM_MOUSEMOVE:
		if (s->dragging)
		{
			SetPanelStop(s, NearestPanelStop(s, GET_X_LPARAM(lParam)));
			return 0;
		}
		break;
	case WM_LBUTTONUP:
		if (s->dragging)
		{
			ReleaseCapture();   // ends the drag at WM_CAPTURECHANGED
			return 0;
		}
		break;
	case WM_CAPTURECHANGED:
		s->dragging = false;
		break;
	case WM_PAINT:
		if (s->splitPx)
		{
			const LRESULT r = DefSubclassProc(w, msg, wParam, lParam);
			PaintPanelBar(s);
			return r;
		}
		break;
	case WM_INITMENU:
	case WM_INITMENUPOPUP:
		FillDockMenu(s);   // the Tool Windows as they are now
		break;
	case WM_CLOSE:
		// A tool that hides on close leaves its tab first, back where it floated.
		if (s->host && kTools[s->tool].window)
			Float(s, false, false);
		break;
	case WM_SYSCOMMAND:
	{
		const UINT cmd = (UINT)(wParam & 0xFFF0);
		if (cmd >= kDockSysCommand && cmd < kDockSysCommand + 16 * kMaxHosts)
		{
			if (Host *h = HostAt((int)(cmd - kDockSysCommand) / 16))
			{
				if (!InHost(h, s->tool))
					h->tools.push_back(s->tool);
				Dock(s, h, true);
			}
			return 0;
		}
		break;
	}
	case WM_DESTROY:
		SaveFloating(s);
		if (s->host)
		{
			RemoveTab(s);
			s->host = nullptr;
		}
		s->hwnd = NULL;   // gone; freed at WM_NCDESTROY
		s->layout.clear();
		break;
	case WM_NCDESTROY:
	{
		RemoveWindowSubclass(w, ToolProc, kSubclassId);
		const LRESULT r = DefSubclassProc(w, msg, wParam, lParam);
		s_instances.erase(std::remove_if(s_instances.begin(), s_instances.end(),
		                                 [s](const std::unique_ptr<Instance> &i) { return i.get() == s; }),
		                  s_instances.end());
		return r;
	}
	}
	return DefSubclassProc(w, msg, wParam, lParam);
}

// Tools > Tool Window: every Tool Window with a tool that can show something now.
void OpenToolWindows()
{
	for (auto it = s_hosts.rbegin(); it != s_hosts.rend(); ++it)   // the first ends in front
	{
		Host *h = it->get();
		bool any = h->wnd != NULL;
		for (int t : h->tools)
			any = any || OpensQuietly(t);
		if (any)
			OpenHost(h, -1, true);
	}
}

void OpenPending()
{
	HWND front = GetForegroundWindow();
	bool opened = false;
	for (int t = 0; t < TOOL_COUNT; t++)
	{
		if (!s_tools[t].pending || !Available(t))
			continue;
		s_tools[t].pending = false;
		if (OpensQuietly(t) && HostsOf(t).empty())
			OpenOwn(t, false);
		opened = true;
	}
	for (auto &h : s_hosts)
	{
		const std::vector<int> waiting = h->pending;
		std::vector<int> ts;
		for (int t : waiting)
		{
			if (!Available(t))
				continue;
			h->pending.erase(std::remove(h->pending.begin(), h->pending.end(), t), h->pending.end());
			if (OpensQuietly(t) && InHost(h.get(), t))
				ts.push_back(t);
			opened = true;
		}
		if (!DockTools(h.get(), ts, h->front, false) && h->wnd)
			if (Instance *f = FindInstance(h->front, h.get()))
				SelectTab(f);
	}
	if (opened && front)
		SetForegroundWindow(front);   // the game keeps the keyboard
}

// Open copies of tool t to the places the Tool Window Manager now gives it.
void SyncTool(int t)
{
	std::vector<Instance *> open;
	for (Instance *s : InstancesOf(t))
		if (InstanceOpen(s))
			open.push_back(s);
	if (open.empty())
		return;
	const std::vector<Host *> targets = HostsOf(t);
	if (targets.empty())
	{
		Instance *keep = open[0];
		for (Instance *s : open)
			if (!s->host)
				keep = s;
		for (Instance *s : open)
			if (s != keep)
				CloseInstance(s);
		if (keep->host)
			Float(keep, false);
		return;
	}
	std::vector<Host *> lacking;
	for (Host *h : targets)
		if (!FindInstance(t, h))
			lacking.push_back(h);
	for (Instance *s : open)
	{
		if (s->host && std::find(targets.begin(), targets.end(), s->host) != targets.end())
			continue;
		if (!lacking.empty())
		{
			Dock(s, lacking.front(), false);
			lacking.erase(lacking.begin());
		}
		else
			CloseInstance(s);
	}
	for (Host *h : lacking)
		if (OpensQuietly(t))
			OpenIn(h, t, false);
}

// ------------------------------------------------------------ Tool Window Manager

// A row per tool; a column for its own window, then one per Tool Window. A tool
// ticked in a Tool Window has no own window; ticked in several, it opens in each.
struct ManagerColumn {
	Host *host;   // null: added here, made on OK
	tstr name;    // empty: "Tabbed Window #n"
};

struct Manager {
	std::vector<ManagerColumn> cols;
	std::vector<std::vector<char>> in;   // [tool][column]
	std::vector<int> rows;               // the tools listed
	std::vector<HWND> made;              // the grid's controls, remade on Add / Remove
};

enum { kIdCheck = 1000, kIdName = 3000, kIdRemove = 3100, kIdAdd = 3200 };
const int kLabelX = 7, kLabelW = 108, kOwnX = 120, kOwnW = 50, kColW = 64, kHeadY = 30, kRowsY = 62, kRow = 12;

int ColumnX(int c)   // c: 0 own window, 1.. the Tool Windows
{
	return c ? kOwnX + kOwnW + kColW * (c - 1) : kOwnX;
}

int ColumnW(int c)
{
	return c ? kColW : kOwnW;
}

int CheckId(int t, int c)
{
	return kIdCheck + t * 16 + c;
}

HWND ManagerControl(HWND dlg, Manager &m, const TCHAR *cls, const TCHAR *text, DWORD style, DWORD exStyle,
                    RECT dlu, int id)
{
	MapDialogRect(dlg, &dlu);
	HWND c = CreateWindowEx(exStyle, cls, text, WS_CHILD | WS_VISIBLE | style, dlu.left, dlu.top,
	                        dlu.right - dlu.left, dlu.bottom - dlu.top, dlg, (HMENU)(INT_PTR)id, g_hInst, NULL);
	SendMessage(c, WM_SETFONT, SendMessage(dlg, WM_GETFONT, 0, 0), FALSE);
	m.made.push_back(c);
	return c;
}

Manager &ManagerOf(HWND dlg)
{
	return *(Manager *)GetWindowLongPtr(dlg, DWLP_USER);
}

// The typed names; a column's own default name counts as none, so it keeps its number.
void ManagerReadNames(HWND dlg, Manager &m)
{
	for (size_t c = 0; c < m.cols.size(); c++)
	{
		HWND edit = GetDlgItem(dlg, kIdName + (int)c);
		if (!edit)
			continue;
		TCHAR text[128] = {};
		GetWindowText(edit, text, _countof(text));
		tstr name = text;
		while (!name.empty() && name.back() == TEXT(' '))
			name.pop_back();
		while (!name.empty() && name.front() == TEXT(' '))
			name.erase(name.begin());
		m.cols[c].name = (name.empty() || name == DefaultHostName((int)c)) ? tstr() : name;
	}
}

void ManagerShowRow(HWND dlg, const Manager &m, int t)
{
	bool any = false;
	for (size_t c = 0; c < m.cols.size(); c++)
	{
		CheckDlgButton(dlg, CheckId(t, (int)c + 1), m.in[t][c] ? BST_CHECKED : BST_UNCHECKED);
		any = any || m.in[t][c];
	}
	CheckDlgButton(dlg, CheckId(t, 0), any ? BST_UNCHECKED : BST_CHECKED);
}

void ManagerBuild(HWND dlg, Manager &m)
{
	for (HWND c : m.made)
	{
		RemoveControlTip(dlg, c);
		DestroyWindow(c);
	}
	m.made.clear();
	const int columns = (int)m.cols.size();

	ManagerControl(dlg, m, WC_STATIC, _L(TOOLS_MANAGER_OWN_WINDOW), SS_CENTER | SS_NOPREFIX, 0,
	               { ColumnX(0), kHeadY + 2, ColumnX(0) + kOwnW, kHeadY + 12 }, -1);
	for (int c = 0; c < columns; c++)
	{
		const int x = ColumnX(c + 1);
		const tstr name = m.cols[c].name.empty() ? DefaultHostName(c) : m.cols[c].name;
		HWND edit = ManagerControl(dlg, m, WC_EDIT, name.c_str(), ES_AUTOHSCROLL | ES_CENTER | WS_TABSTOP,
		                           WS_EX_CLIENTEDGE, { x + 2, kHeadY, x + kColW - 2, kHeadY + 12 }, kIdName + c);
		SendMessage(edit, EM_SETLIMITTEXT, 100, 0);
		AddControlTip(dlg, edit, _L(TOOLS_MANAGER_NAME_TIP));
		HWND remove = ManagerControl(dlg, m, WC_BUTTON, _L(TOOLS_MANAGER_REMOVE), BS_PUSHBUTTON | WS_TABSTOP, 0,
		                             { x + (kColW - 44) / 2, kHeadY + 14, x + (kColW + 44) / 2, kHeadY + 26 },
		                             kIdRemove + c);
		EnableWindow(remove, columns > 1);   // there is always one
		AddControlTip(dlg, remove, _L(TOOLS_MANAGER_REMOVE_TIP));
	}
	const int addX = ColumnX(columns + 1) + 4;
	HWND add = ManagerControl(dlg, m, WC_BUTTON, _L(TOOLS_MANAGER_ADD), BS_PUSHBUTTON | WS_TABSTOP, 0,
	                          { addX, kHeadY, addX + 70, kHeadY + 14 }, kIdAdd);
	EnableWindow(add, columns < kMaxHosts);
	AddControlTip(dlg, add, _L(TOOLS_MANAGER_ADD_TIP));

	for (size_t r = 0; r < m.rows.size(); r++)
	{
		const int y = kRowsY + (int)r * kRow;
		ManagerControl(dlg, m, WC_STATIC, TabText(m.rows[r]).c_str(), SS_LEFT | SS_NOPREFIX, 0,
		               { kLabelX, y + 1, kLabelX + kLabelW, y + 10 }, -1);
		for (int c = 0; c <= columns; c++)
		{
			const int x = ColumnX(c) + ColumnW(c) / 2 - 5;
			ManagerControl(dlg, m, WC_BUTTON, TEXT(""), BS_CHECKBOX | WS_TABSTOP, 0,
			               { x, y, x + 10, y + 10 }, CheckId(m.rows[r], c));
		}
		ManagerShowRow(dlg, m, m.rows[r]);
	}

	// The dialog fits the grid; OK and Cancel go under it, last in the tab order.
	const int width = (std::max)(300, addX + 70 + 7);
	const int buttonsY = kRowsY + (int)m.rows.size() * kRow + 8;
	RECT info = { 7, 7, width - 7, 7 + 18 };
	MapDialogRect(dlg, &info);
	SetWindowPos(GetDlgItem(dlg, IDC_TWM_INFO), NULL, info.left, info.top, info.right - info.left,
	             info.bottom - info.top, SWP_NOZORDER | SWP_NOACTIVATE);
	for (int id : { IDOK, IDCANCEL })
	{
		RECT rc = { width - (id == IDOK ? 111 : 57), buttonsY, 0, 0 };
		MapDialogRect(dlg, &rc);
		SetWindowPos(GetDlgItem(dlg, id), HWND_BOTTOM, rc.left, rc.top, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
	}
	RECT client = { 0, 0, width, buttonsY + 14 + 7 };
	MapDialogRect(dlg, &client);
	const SIZE size = WindowSizeFor(dlg, { client.right, client.bottom });
	SetWindowPos(dlg, NULL, 0, 0, size.cx, size.cy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
	InvalidateRect(dlg, NULL, TRUE);
}

void ManagerInit(HWND dlg)
{
	LocalizeDialog(dlg);
	AttachControlTips(dlg, IDD_TOOL_WINDOW_MANAGER);
	Manager *m = new Manager();
	SetWindowLongPtr(dlg, DWLP_USER, (LONG_PTR)m);
	for (auto &h : s_hosts)
		m->cols.push_back({ h.get(), h->name });
	m->in.assign(TOOL_COUNT, std::vector<char>(m->cols.size(), 0));
	for (int t = 0; t < TOOL_COUNT; t++)
	{
		if (kTools[t].dockable)
			m->rows.push_back(t);
		for (size_t c = 0; c < m->cols.size(); c++)
			m->in[t][c] = InHost(m->cols[c].host, t);
	}
	ManagerBuild(dlg, *m);
	RECT owner, mine;   // centred over the game window
	GetWindowRect(GUI.hWnd, &owner);
	GetWindowRect(dlg, &mine);
	SetWindowPos(dlg, NULL, owner.left + ((owner.right - owner.left) - (mine.right - mine.left)) / 2,
	             owner.top + ((owner.bottom - owner.top) - (mine.bottom - mine.top)) / 2, 0, 0,
	             SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// A tick: its own window clears the row; a Tool Window clears its own window, and the
// other Tool Windows too for a tool that runs in one place.
void ManagerClick(HWND dlg, Manager &m, int id)
{
	const int t = (id - kIdCheck) / 16, c = (id - kIdCheck) % 16;
	if (t < 0 || t >= TOOL_COUNT || c > (int)m.cols.size())
		return;
	std::vector<char> &row = m.in[t];
	if (c == 0)
		std::fill(row.begin(), row.end(), 0);
	else
	{
		const bool on = !row[c - 1];
		if (on && SingleInstance(t))
			std::fill(row.begin(), row.end(), 0);
		row[c - 1] = on;
	}
	ManagerShowRow(dlg, m, t);
}

// OK: the Tool Windows as listed, and the open tools moved to their places now.
void ManagerApply(HWND dlg, Manager &m)
{
	ManagerReadNames(dlg, m);
	std::vector<std::unique_ptr<Host>> next, removed;
	for (size_t c = 0; c < m.cols.size(); c++)
	{
		std::unique_ptr<Host> h;
		for (auto &old : s_hosts)
			if (old && old.get() == m.cols[c].host)
				h = std::move(old);
		if (!h)
			h = std::make_unique<Host>();
		h->name = m.cols[c].name;
		// Its tools in their old order, the newly ticked ones after them.
		std::vector<int> tools;
		for (int t : h->tools)
			if (m.in[t][c])
				tools.push_back(t);
		for (int t = 0; t < TOOL_COUNT; t++)
			if (m.in[t][c] && std::find(tools.begin(), tools.end(), t) == tools.end())
				tools.push_back(t);
		h->tools = tools;
		h->pending.erase(std::remove_if(h->pending.begin(), h->pending.end(),
		                                [&h](int t) { return !InHost(h.get(), t); }), h->pending.end());
		next.push_back(std::move(h));
	}
	for (auto &old : s_hosts)
		if (old)
		{
			old->tools.clear();
			removed.push_back(std::move(old));
		}
	s_hosts = std::move(next);
	for (int t = 0; t < TOOL_COUNT; t++)
		SyncTool(t);
	for (auto &h : removed)   // emptied by SyncTool
		if (h->wnd)
			CloseHost(h.get());
	removed.clear();
	for (auto &h : s_hosts)
		UpdateHostTitle(h.get());
}

INT_PTR CALLBACK ManagerProc(HWND dlg, UINT msg, WPARAM wParam, LPARAM)
{
	switch (msg)
	{
	case WM_INITDIALOG:
		ManagerInit(dlg);
		return TRUE;
	case WM_COMMAND:
	{
		Manager *m = (Manager *)GetWindowLongPtr(dlg, DWLP_USER);
		const int id = LOWORD(wParam);
		if (!m)
			break;
		if (id >= kIdCheck && id < kIdName && HIWORD(wParam) == BN_CLICKED)
		{
			ManagerClick(dlg, *m, id);
			return TRUE;
		}
		if (id == kIdAdd && (int)m->cols.size() < kMaxHosts)
		{
			ManagerReadNames(dlg, *m);
			m->cols.push_back({ nullptr, tstr() });
			for (auto &row : m->in)
				row.push_back(0);
			ManagerBuild(dlg, *m);
			return TRUE;
		}
		if (id >= kIdRemove && id < kIdRemove + kMaxHosts && m->cols.size() > 1)
		{
			const size_t c = (size_t)(id - kIdRemove);
			ManagerReadNames(dlg, *m);
			if (c < m->cols.size())
			{
				m->cols.erase(m->cols.begin() + c);
				for (auto &row : m->in)
					row.erase(row.begin() + c);
			}
			ManagerBuild(dlg, *m);
			return TRUE;
		}
		if (id == IDOK)
			ManagerApply(dlg, *m);
		if (id == IDOK || id == IDCANCEL)
		{
			EndDialog(dlg, id);
			return TRUE;
		}
		break;
	}
	case WM_DESTROY:
		delete (Manager *)GetWindowLongPtr(dlg, DWLP_USER);
		SetWindowLongPtr(dlg, DWLP_USER, 0);
		break;
	}
	return FALSE;
}

// ------------------------------------------------------------ config

const char kHostSection[] = "ToolWindows";

std::string HostKey(int n, const char *what)
{
	return std::string(kHostSection) + "::Window" + std::to_string(n) + ":" + what;
}

int ToolByKey(const std::string &key)
{
	for (int t = 0; t < TOOL_COUNT; t++)
		if (!_stricmp(kTools[t].configKey, key.c_str()))
			return t;
	return -1;
}

tstr FromUtf8(const std::string &s)
{
	if (s.empty())
		return tstr();
	const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0);
	tstr out(n, 0);
	MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &out[0], n);
	return out;
}

std::string ToUtf8(const tstr &s)
{
	if (s.empty())
		return std::string();
	const int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0, NULL, NULL);
	std::string out(n, 0);
	WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), &out[0], n, NULL, NULL);
	return out;
}

// Before the manager: each tool's "in the Tool Window" tick, tab order and window number.
void LoadLegacyHosts(ConfigFile &conf)
{
	struct Old { int tool, window, order; };
	std::vector<Old> old;
	int windows = 1;
	for (int t = 0; t < TOOL_COUNT; t++)
	{
		const std::string key = std::string("Display\\Win::") + kTools[t].configKey;
		if (!kTools[t].dockable || !conf.GetBool((key + ":InToolWindow").c_str(), false))
			continue;
		const int window = (std::max)(1, (std::min)(kMaxHosts, (int)conf.GetInt((key + ":ToolWindow").c_str(), 1)));
		old.push_back({ t, window, (int)conf.GetInt((key + ":TabOrder").c_str(), -1) });
		windows = (std::max)(windows, window);
	}
	std::sort(old.begin(), old.end(), [](const Old &a, const Old &b) {
		const int ra = a.order >= 0 ? a.order : a.tool, rb = b.order >= 0 ? b.order : b.tool;
		return ra != rb ? ra < rb : a.tool < b.tool;
	});
	for (int n = 1; n <= windows; n++)
	{
		auto h = std::make_unique<Host>();
		for (const Old &o : old)
			if (o.window == n)
				h->tools.push_back(o.tool);
		const std::string place = n == 1 ? std::string("Display\\Win::ToolWindow:")
		                                 : "Display\\Win::ToolWindow" + std::to_string(n) + ":";
		h->pos.x = conf.GetInt((place + "Left").c_str(), INT_MIN);
		h->pos.y = conf.GetInt((place + "Top").c_str(), INT_MIN);
		h->pos.w = conf.GetInt((place + "Width").c_str(), 0);
		h->pos.h = conf.GetInt((place + "Height").c_str(), 0);
		const int front = conf.GetInt((place + "Tab").c_str(), -1);
		h->front = front >= 0 && front < TOOL_COUNT ? front : -1;
		// "<tool>:Open" was the tool's, wherever it was: now its Tool Window's.
		for (int t : h->tools)
			if (s_tools[t].open)
			{
				h->open = true;
				s_tools[t].open = false;
			}
		if (n == 1 || !h->tools.empty())
			s_hosts.push_back(std::move(h));
	}
}

} // namespace

namespace {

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
	if (LocaleIsTranslated())
		LocalizeMenu(s_toolsMenu);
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
	if (tool < 0 || tool >= TOOL_COUNT)
		return;
	// Only its own tab or window, not the rest of a Tool Window.
	const std::vector<Host *> hosts = HostsOf(tool);
	if (hosts.empty())
		OpenOwn(tool, true);
	else
		OpenIn(hosts[0], tool, true);
}

bool ToolWindows_Command(UINT id)
{
	if (id >= ID_TOOLS_OPEN_FIRST && id < ID_TOOLS_OPEN_FIRST + TOOL_COUNT)
	{
		// Through the tool's own command, so it keeps that path's checks.
		SendMessage(GUI.hWnd, WM_COMMAND, kTools[id - ID_TOOLS_OPEN_FIRST].command, 0);
		return true;
	}
	switch (id)
	{
	case ID_TOOLS_WINDOW:
		OpenToolWindows();
		return true;
	case ID_TOOLS_MANAGER:
		DialogBox(g_hInst, MAKEINTRESOURCE(IDD_TOOL_WINDOW_MANAGER), GUI.hWnd, ManagerProc);
		return true;
	case ID_TOOLS_KEEP_ABOVE:
		s_keepAbove = !s_keepAbove;
		ToolWindows_UpdateOwners();
		return true;
	case ID_TOOLS_REOPEN:
		s_reopen = !s_reopen;
		return true;
	case ID_TOOLS_TOOLTIPS:
		ControlTipsSetEnabled(!ControlTipsEnabled());
		return true;
	}
	return false;
}

void ToolWindows_Init()
{
	BuildMenu();
	if (s_hosts.empty())
		s_hosts.push_back(std::make_unique<Host>());
	for (int t = 0; t < TOOL_COUNT; t++)
		s_tools[t].pending = s_reopen && s_tools[t].open && HostsOf(t).empty();
	for (auto &h : s_hosts)
		h->pending = s_reopen && h->open ? h->tools : std::vector<int>();
	OpenPending();
}

void ToolWindows_UpdateMenu()
{
	if (!s_toolsMenu)
		return;
	bool ready = false, open = false;
	for (auto &h : s_hosts)
	{
		open = open || h->wnd != NULL;
		for (int t : h->tools)
			ready = ready || OpensQuietly(t);
	}
	for (int t = 0; t < TOOL_COUNT; t++)
		SetState(s_toolsMenu, s_menuPos[t], TRUE, Available(t), false);
	SetState(s_toolsMenu, ID_TOOLS_WINDOW, FALSE, ready || open, open);
	SetState(s_toolsMenu, ID_TOOLS_KEEP_ABOVE, FALSE, true, s_keepAbove);
	SetState(s_toolsMenu, ID_TOOLS_REOPEN, FALSE, true, s_reopen);
	SetState(s_toolsMenu, ID_TOOLS_TOOLTIPS, FALSE, true, ControlTipsEnabled());
}

void ToolWindows_OnContentChanged()
{
	S9xMemClearFreezes();   // the Hex Editor's frozen bytes were the last game's
	OpenPending();
}

void ToolWindows_Shutdown()
{
	for (int t = 0; t < TOOL_COUNT; t++)
	{
		Instance *own = FindInstance(t, nullptr);
		s_tools[t].open = (own && InstanceOpen(own)) || s_tools[t].pending;
	}
	for (auto &h : s_hosts)
	{
		h->open = h->wnd != NULL || !h->pending.empty();
		if (!h->wnd)
			continue;
		if (Instance *f = SelectedInstance(h.get()))
			h->front = f->tool;
		CloseHost(h.get());
	}
	// The Lua window is the Lua code's to close (WinLuaShutdown).
	std::vector<HWND> own;
	for (auto &s : s_instances)
		if (s->hwnd && !kTools[s->tool].window)
			own.push_back(s->hwnd);
	for (HWND w : own)
		if (IsWindow(w))
			DestroyWindow(w);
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
	for (auto &s : s_instances)
		if (s->hwnd && !s->host)
			reown(s->hwnd);
	for (auto &h : s_hosts)
		reown(h->wnd);
}

void ToolWindows_UpdateIcons()
{
	for (auto &s : s_instances)
		if (s->hwnd)
			CopyIcons(s->hwnd);
	for (auto &h : s_hosts)
		if (h->wnd)
			CopyIcons(h->wnd);
}

bool ToolWindows_TakesKey(const MSG *msg)
{
	if (msg->message != WM_KEYDOWN || msg->wParam != VK_TAB || GetKeyState(VK_CONTROL) >= 0)
		return false;
	Host *h = HostFromWindow(msg->hwnd);
	if (!h)
		return false;
	const int count = TabCount(h);
	if (count > 1)
	{
		const int step = GetKeyState(VK_SHIFT) < 0 ? count - 1 : 1;   // back one = forward count-1
		TabCtrl_SetCurSel(h->tabs, (TabCtrl_GetCurSel(h->tabs) + step) % count);
		ShowSelected(h);
	}
	return true;
}

bool ToolWindows_Owns(HWND w)
{
	HWND root = w ? GetAncestor(w, GA_ROOT) : NULL;
	if (!root)
		return false;
	if (HostFromWindow(root))
		return true;
	for (auto &s : s_instances)
		if (s->hwnd == root)
			return true;
	return false;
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

	// Each tool's own window; the Tool Windows have a section of their own (ToolWindows_SaveConfig).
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
		addBool(key + ":Open", s_tools[t].open, false, "open in its own window when the emulator last closed (reopens with Tools > Reopen Tool Window at Game Load)");
		if (d.splitDlu)
			addInt(key + ":PanelHidden", s_tools[t].panelHidden, 0, "columns of the left panel hidden by dragging the bar beside it (0 = none)");
	}
	addBool("Tools:KeepAboveGame",   s_keepAbove, false, "true to keep tool windows above the game window (Tools > Tool Window Always on Top)");
	addBool("Tools:ReopenAtLaunch",  s_reopen, true, "true to reopen the tools that were open when the emulator closed (Tools > Reopen Tool Window at Game Load)");
	addBool("Tools:ShowTooltips",    ControlTipsSetting(), true, "true for the tools' hover help (Tools > Show Tooltips)");
	return items;
}

void ToolWindows_LoadConfig(ConfigFile &conf)
{
	s_hosts.clear();
	const int count = conf.GetInt((std::string(kHostSection) + "::Count").c_str(), 0);
	for (int n = 1; n <= count && n <= kMaxHosts; n++)
	{
		auto h = std::make_unique<Host>();
		h->name = FromUtf8(conf.GetString(HostKey(n, "Name").c_str(), std::string()));
		const std::string list = conf.GetString(HostKey(n, "Tools").c_str(), std::string());
		size_t start = 0;
		while (start <= list.size())
		{
			size_t end = list.find(',', start);
			if (end == std::string::npos)
				end = list.size();
			std::string key = list.substr(start, end - start);
			key.erase(0, key.find_first_not_of(' '));
			key.erase(key.find_last_not_of(' ') + 1);
			const int t = ToolByKey(key);
			if (t >= 0 && kTools[t].dockable && !InHost(h.get(), t))
				h->tools.push_back(t);
			start = end + 1;
		}
		h->pos.x = conf.GetInt(HostKey(n, "Left").c_str(), INT_MIN);
		h->pos.y = conf.GetInt(HostKey(n, "Top").c_str(), INT_MIN);
		h->pos.w = conf.GetInt(HostKey(n, "Width").c_str(), 0);
		h->pos.h = conf.GetInt(HostKey(n, "Height").c_str(), 0);
		h->front = ToolByKey(conf.GetString(HostKey(n, "Front").c_str(), std::string()));
		h->open = conf.GetBool(HostKey(n, "Open").c_str(), false);
		s_hosts.push_back(std::move(h));
	}
	if (count <= 0)
		LoadLegacyHosts(conf);
	if (s_hosts.empty())
		s_hosts.push_back(std::make_unique<Host>());
	// A one-place tool stays in the first Tool Window that has it.
	for (int t = 0; t < TOOL_COUNT; t++)
	{
		if (!SingleInstance(t))
			continue;
		bool seen = false;
		for (auto &h : s_hosts)
			if (InHost(h.get(), t))
			{
				if (seen)
					LeaveHost(h.get(), t);
				seen = true;
			}
	}
}

void ToolWindows_SaveConfig(ConfigFile &conf)
{
	conf.DeleteSection(kHostSection);
	conf.SetInt((std::string(kHostSection) + "::Count").c_str(), (int)s_hosts.size(),
	            "the Tool Windows (Tools > Tool Window Manager); WindowN:Tools lists each one's tabs in order");
	for (size_t k = 0; k < s_hosts.size(); k++)
	{
		const Host &h = *s_hosts[k];
		const int n = (int)k + 1;
		std::string tools;
		for (int t : h.tools)
			tools += (tools.empty() ? "" : ",") + std::string(kTools[t].configKey);
		conf.SetString(HostKey(n, "Name").c_str(), ToUtf8(h.name), "empty = Tabbed Window #n");
		conf.SetString(HostKey(n, "Tools").c_str(), tools);
		conf.SetInt(HostKey(n, "Left").c_str(), h.pos.x, "saved left position in screen pixels (INT_MIN = use default)");
		conf.SetInt(HostKey(n, "Top").c_str(), h.pos.y);
		conf.SetInt(HostKey(n, "Width").c_str(), h.pos.w, "saved size (0 = fit the first tab)");
		conf.SetInt(HostKey(n, "Height").c_str(), h.pos.h);
		conf.SetString(HostKey(n, "Front").c_str(), h.front >= 0 && h.front < TOOL_COUNT ? kTools[h.front].configKey : "",
		               "the tab in front");
		conf.SetBool(HostKey(n, "Open").c_str(), h.open, "TRUE", "FALSE", "open when the emulator last closed");
	}
	// What the one Tool Window kept before the manager.
	for (int t = 0; t < TOOL_COUNT; t++)
		for (const char *what : { ":InToolWindow", ":ToolWindow", ":TabOrder" })
			conf.DeleteKey((std::string("Display\\Win::") + kTools[t].configKey + what).c_str());
	for (int n = 1; n <= kMaxHosts; n++)
		for (const char *what : { "Left", "Top", "Width", "Height", "Tab" })
			conf.DeleteKey(((n == 1 ? std::string("Display\\Win::ToolWindow:")
			                        : "Display\\Win::ToolWindow" + std::to_string(n) + ":") + what).c_str());
}
