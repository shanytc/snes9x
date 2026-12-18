// Hover help for the tools' dialogs: one table, so the text is easy to review
// and i18n/extract_strings.py finds it (kControlTips).

#include "control_tips.h"
#include "wlocale.h"
#include "rsrc/resource.h"

#include <commctrl.h>
#include <tchar.h>
#include <algorithm>
#include <vector>

namespace {

struct ControlTip {
    int dialog;
    int control;
    const TCHAR *text;
};

#define RATE_TIP _T("How often Auto update redraws: every frame, or at most once per 0.25 to 2 seconds. A slower rate costs less speed.")
#define AUTO_TIP _T("Redraw as the game runs. Off: the picture stays on the current frame, whatever you click, until Refresh.")
#define REFRESH_TIP _T("Redraw now. With Auto update off, this takes the current frame.")
#define ZOOM_TIP _T("Zoom. Ctrl+mouse wheel over the picture zooms around the mouse.")
#define GRID_TIP _T("Draw lines between tiles. Copy and Export leave them out.")
#define STACK_TIP _T("Draw every layer, sprites included, in one picture, front to back in the list's order.")
#define STACK_LIST_TIP _T("The layers, front first. Drag rows (or use Up/Down) to change which covers which; untick a row to hide it. Ctrl/Shift+click highlights several rows.")
#define COPYSEL_TIP _T("Copy, Export and the screenshot hotkeys take only the highlighted rows of the Layer stack, without unticking the others. With no row highlighted, every shown row.")
#define PROFILE_TIP _T("A saved layer order (with its hidden rows). Type a name and Save, or pick one to load it.")

const ControlTip kControlTips[] = {
    // SNES Tile Viewer
    { IDD_VRAM_VIEWER, IDC_VRAMV_ZOOM, ZOOM_TIP },
    { IDD_VRAM_VIEWER, IDC_VRAMV_SHOWGRID, GRID_TIP },
    { IDD_VRAM_VIEWER, IDC_VRAMV_AUTOUPDATE, AUTO_TIP },
    { IDD_VRAM_VIEWER, IDC_VRAMV_REFRESH, REFRESH_TIP },
    { IDD_VRAM_VIEWER, IDC_VRAMV_RATE, RATE_TIP },
    { IDD_VRAM_VIEWER, IDC_VRAMV_SOURCE, _T("Where the tile bytes come from: video RAM, the CPU's address space, the cartridge's ROM or RAM, or the SA-1 / Super FX chip's bus.") },
    { IDD_VRAM_VIEWER, IDC_VRAMV_ADDRESS, _T("The first byte shown, in hex.") },
    { IDD_VRAM_VIEWER, IDC_VRAMV_PREV, _T("Back one screen of tiles; hold to keep going.") },
    { IDD_VRAM_VIEWER, IDC_VRAMV_NEXT, _T("Forward one screen of tiles; hold to keep going.") },
    { IDD_VRAM_VIEWER, IDC_VRAMV_BITDEPTH, _T("How the bytes are read as pixels: 2, 4 or 8 bits per pixel (4, 16 or 256 colors), or Mode 7's layout. Pick the depth the layer or sprite uses.") },
    { IDD_VRAM_VIEWER, IDC_VRAMV_WIDTH, _T("Tiles per row, 8 to 64.") },
    { IDD_VRAM_VIEWER, IDC_VRAMV_LAYOUT, _T("Normal: tiles in memory order. 8x16 and 16x16 put the tiles of each 8x16 or 16x16 sprite together, as the PPU joins them.") },
    { IDD_VRAM_VIEWER, IDC_VRAMV_USECGRAM, _T("Color the tiles with the game's palette (CGRAM). Off: shades of grey, handy when the palette is black.") },
    { IDD_VRAM_VIEWER, IDC_VRAMV_BGCOLOR, _T("What shows where a tile has no pixel: the game's backdrop color, or a key color. Transparent exports as see-through PNG pixels.") },
    { IDD_VRAM_VIEWER, IDC_VRAMV_PALETTE, _T("The game's 256 colors. Click a row to color the tiles with that palette.") },
    { IDD_VRAM_VIEWER, IDC_VRAMV_BG1_GOTO, _T("Show BG1's tiles: jumps to its tile data and depth.") },
    { IDD_VRAM_VIEWER, IDC_VRAMV_BG2_GOTO, _T("Show BG2's tiles: jumps to its tile data and depth.") },
    { IDD_VRAM_VIEWER, IDC_VRAMV_BG3_GOTO, _T("Show BG3's tiles: jumps to its tile data and depth.") },
    { IDD_VRAM_VIEWER, IDC_VRAMV_BG4_GOTO, _T("Show BG4's tiles: jumps to its tile data and depth.") },
    { IDD_VRAM_VIEWER, IDC_VRAMV_OAM1_GOTO, _T("Show the sprites' first tile table.") },
    { IDD_VRAM_VIEWER, IDC_VRAMV_OAM2_GOTO, _T("Show the sprites' second tile table.") },

    // SNES Tilemap Viewer
    { IDD_TILEMAP_VIEWER, IDC_TMV_ZOOM, ZOOM_TIP },
    { IDD_TILEMAP_VIEWER, IDC_TMV_SHOWGRID, GRID_TIP },
    { IDD_TILEMAP_VIEWER, IDC_TMV_AUTOUPDATE, AUTO_TIP },
    { IDD_TILEMAP_VIEWER, IDC_TMV_REFRESH, REFRESH_TIP },
    { IDD_TILEMAP_VIEWER, IDC_TMV_RATE, RATE_TIP },
    { IDD_TILEMAP_VIEWER, IDC_TMV_CUSTOM_MODE, _T("Draw the map in a screen mode (0-7) of your choice instead of the game's.") },
    { IDD_TILEMAP_VIEWER, IDC_TMV_MODE, _T("The screen mode to draw with, 0-7.") },
    { IDD_TILEMAP_VIEWER, IDC_TMV_BG_1, _T("Show background layer 1. In the Layer stack, the layer whose map and scroll the picture follows.") },
    { IDD_TILEMAP_VIEWER, IDC_TMV_BG_2, _T("Show background layer 2. In the Layer stack, the layer whose map and scroll the picture follows.") },
    { IDD_TILEMAP_VIEWER, IDC_TMV_BG_3, _T("Show background layer 3. In the Layer stack, the layer whose map and scroll the picture follows.") },
    { IDD_TILEMAP_VIEWER, IDC_TMV_BG_4, _T("Show background layer 4. In the Layer stack, the layer whose map and scroll the picture follows.") },
    { IDD_TILEMAP_VIEWER, IDC_TMV_OVERRIDE_TILEMAP, _T("Read the map from settings of your own instead of the layer's registers: depth, map size and address, tile size and address.") },
    { IDD_TILEMAP_VIEWER, IDC_TMV_BITDEPTH, _T("Bits per pixel of the tiles.") },
    { IDD_TILEMAP_VIEWER, IDC_TMV_MAPSIZE, _T("The map's size in tiles.") },
    { IDD_TILEMAP_VIEWER, IDC_TMV_MAPADDR, _T("Where the map starts in VRAM, in hex.") },
    { IDD_TILEMAP_VIEWER, IDC_TMV_TILESIZE, _T("8x8 or 16x16 tiles.") },
    { IDD_TILEMAP_VIEWER, IDC_TMV_TILEADDR, _T("Where the tiles start in VRAM, in hex.") },
    { IDD_TILEMAP_VIEWER, IDC_TMV_BGCOLOR, _T("What shows where no tile has a pixel: the game's backdrop color, or a key color. Transparent exports as see-through PNG pixels.") },
    { IDD_TILEMAP_VIEWER, IDC_TMV_PRI_LOW, _T("Show the tiles drawn behind (priority bit clear).") },
    { IDD_TILEMAP_VIEWER, IDC_TMV_PRI_HIGH, _T("Show the tiles drawn in front (priority bit set).") },
    { IDD_TILEMAP_VIEWER, IDC_TMV_STACK, STACK_TIP },
    { IDD_TILEMAP_VIEWER, IDC_TMV_STACK_LIST, STACK_LIST_TIP },
    { IDD_TILEMAP_VIEWER, IDC_TMV_STACK_UP, _T("Move the highlighted rows one place to the front.") },
    { IDD_TILEMAP_VIEWER, IDC_TMV_STACK_DOWN, _T("Move the highlighted rows one place to the back.") },
    { IDD_TILEMAP_VIEWER, IDC_TMV_STACK_RESET, _T("Back to the hardware's order, every row shown.") },
    { IDD_TILEMAP_VIEWER, IDC_TMV_STACK_COPYSEL, COPYSEL_TIP },
    { IDD_TILEMAP_VIEWER, IDC_TMV_PROFILE, PROFILE_TIP },
    { IDD_TILEMAP_VIEWER, IDC_TMV_PROFILE_SAVE, _T("Save the current order under the typed name.") },
    { IDD_TILEMAP_VIEWER, IDC_TMV_PROFILE_LOAD, _T("Load the named order.") },
    { IDD_TILEMAP_VIEWER, IDC_TMV_PROFILE_DELETE, _T("Delete the named order.") },

    // SNES Sprite Viewer
    { IDD_SPRITE_VIEWER, IDC_SPV_LIST, _T("Every sprite in OAM. Untick one to hide it on the screen above. Right-click: show only the selected, show all, bring to front, send to back, export.") },
    { IDD_SPRITE_VIEWER, IDC_SPV_PREVIEW, _T("The selected sprite, fitted to the box.") },
    { IDD_SPRITE_VIEWER, IDC_SPV_ZOOM, _T("Zoom of the screen picture. Ctrl+mouse wheel over it zooms around the mouse.") },
    { IDD_SPRITE_VIEWER, IDC_SPV_AUTOUPDATE, AUTO_TIP },
    { IDD_SPRITE_VIEWER, IDC_SPV_REFRESH, REFRESH_TIP },
    { IDD_SPRITE_VIEWER, IDC_SPV_RATE, RATE_TIP },
    { IDD_SPRITE_VIEWER, IDC_SPV_SHOW_OUTLINE, _T("Outline the 256x224 area the TV shows. Sprites outside it are off screen.") },
    { IDD_SPRITE_VIEWER, IDC_SPV_BG, _T("What shows behind the sprites: see-through, a palette's first color, or a key color.") },
    { IDD_SPRITE_VIEWER, IDC_SPV_PRI_0, _T("Show the sprites of priority 0 (furthest back).") },
    { IDD_SPRITE_VIEWER, IDC_SPV_PRI_1, _T("Show the sprites of priority 1.") },
    { IDD_SPRITE_VIEWER, IDC_SPV_PRI_2, _T("Show the sprites of priority 2.") },
    { IDD_SPRITE_VIEWER, IDC_SPV_PRI_3, _T("Show the sprites of priority 3 (furthest front).") },

    // GB Tile Viewer
    { IDD_GB_TILE_VIEWER, IDC_GBTV_ZOOM, ZOOM_TIP },
    { IDD_GB_TILE_VIEWER, IDC_GBTV_SHOWGRID, GRID_TIP },
    { IDD_GB_TILE_VIEWER, IDC_GBTV_AUTOUPDATE, AUTO_TIP },
    { IDD_GB_TILE_VIEWER, IDC_GBTV_REFRESH, REFRESH_TIP },
    { IDD_GB_TILE_VIEWER, IDC_GBTV_RATE, RATE_TIP },
    { IDD_GB_TILE_VIEWER, IDC_GBTV_PALMODE, _T("The colors for the tiles: Auto follows the game, or pick a Game Boy palette register, a Game Boy Color palette, or the Super Game Boy's.") },
    { IDD_GB_TILE_VIEWER, IDC_GBTV_PALINDEX, _T("Which of the Game Boy Color's 8 palettes, 0-7.") },
    { IDD_GB_TILE_VIEWER, IDC_GBTV_BANK, _T("VRAM bank. The Game Boy Color has a second bank of tiles.") },
    { IDD_GB_TILE_VIEWER, IDC_GBTV_WIDTH, _T("Tiles per row, 8 to 32.") },
    { IDD_GB_TILE_VIEWER, IDC_GBTV_BGCOLOR, _T("Palette: color 0 as the game shows it. A key color replaces color 0; Transparent exports as see-through PNG pixels.") },

    // GB Tilemap Viewer
    { IDD_GB_TILEMAP_VIEWER, IDC_GBMV_ZOOM, ZOOM_TIP },
    { IDD_GB_TILEMAP_VIEWER, IDC_GBMV_SHOWGRID, GRID_TIP },
    { IDD_GB_TILEMAP_VIEWER, IDC_GBMV_AUTOUPDATE, AUTO_TIP },
    { IDD_GB_TILEMAP_VIEWER, IDC_GBMV_REFRESH, REFRESH_TIP },
    { IDD_GB_TILEMAP_VIEWER, IDC_GBMV_RATE, RATE_TIP },
    { IDD_GB_TILEMAP_VIEWER, IDC_GBMV_MAP, _T("The background's map or the window's.") },
    { IDD_GB_TILEMAP_VIEWER, IDC_GBMV_TILEDATA, _T("Where the map's tiles are read: as the game set it (LCDC), or 0x8000 / 0x8800.") },
    { IDD_GB_TILEMAP_VIEWER, IDC_GBMV_VIEWPORT, _T("Outline the part of the map on screen now.") },
    { IDD_GB_TILEMAP_VIEWER, IDC_GBMV_BGCOLOR, _T("Palette: color 0 as the game shows it. A key color replaces color 0; Transparent exports as see-through PNG pixels.") },
    { IDD_GB_TILEMAP_VIEWER, IDC_GBMV_STACK, STACK_TIP },
    { IDD_GB_TILEMAP_VIEWER, IDC_GBMV_STACK_LIST, STACK_LIST_TIP },
    { IDD_GB_TILEMAP_VIEWER, IDC_GBMV_STACK_UP, _T("Move the highlighted rows one place to the front.") },
    { IDD_GB_TILEMAP_VIEWER, IDC_GBMV_STACK_DOWN, _T("Move the highlighted rows one place to the back.") },
    { IDD_GB_TILEMAP_VIEWER, IDC_GBMV_STACK_RESET, _T("Back to the hardware's order, every row shown.") },
    { IDD_GB_TILEMAP_VIEWER, IDC_GBMV_STACK_COPYSEL, COPYSEL_TIP },
    { IDD_GB_TILEMAP_VIEWER, IDC_GBMV_PROFILE, PROFILE_TIP },
    { IDD_GB_TILEMAP_VIEWER, IDC_GBMV_PROFILE_SAVE, _T("Save the current order under the typed name.") },
    { IDD_GB_TILEMAP_VIEWER, IDC_GBMV_PROFILE_LOAD, _T("Load the named order.") },
    { IDD_GB_TILEMAP_VIEWER, IDC_GBMV_PROFILE_DELETE, _T("Delete the named order.") },

    // GB Sprite Viewer
    { IDD_GB_SPRITE_VIEWER, IDC_GBSV_ZOOM, ZOOM_TIP },
    { IDD_GB_SPRITE_VIEWER, IDC_GBSV_AUTOUPDATE, AUTO_TIP },
    { IDD_GB_SPRITE_VIEWER, IDC_GBSV_REFRESH, REFRESH_TIP },
    { IDD_GB_SPRITE_VIEWER, IDC_GBSV_RATE, RATE_TIP },
    { IDD_GB_SPRITE_VIEWER, IDC_GBSV_VIEWPORT, _T("Outline the 160x144 screen. Sprites outside it are off screen.") },
    { IDD_GB_SPRITE_VIEWER, IDC_GBSV_INDEX, _T("The sprite to describe and highlight, 0-39.") },
    { IDD_GB_SPRITE_VIEWER, IDC_GBSV_BGCOLOR, _T("What shows behind the sprites. Transparent exports as see-through PNG pixels.") },
    { IDD_GB_SPRITE_VIEWER, IDC_GBSV_SHOW_ABOVE, _T("Show the sprites drawn above the background.") },
    { IDD_GB_SPRITE_VIEWER, IDC_GBSV_SHOW_BEHIND, _T("Show the sprites drawn behind the background's colors 1-3.") },
    { IDD_GB_SPRITE_VIEWER, IDC_GBSV_SELECTED_TOP, _T("Draw the selected sprite over the others.") },

    // Hex Editor
    { IDD_HEX_EDITOR, IDC_HEX_MEMORY, _T("Which memory to show: the running game's RAM, ROM, video memory and more.") },
    { IDD_HEX_EDITOR, IDC_HEX_GOTO, _T("An address in hex; Enter jumps to it. Ctrl+G in the bytes comes here.") },
    { IDD_HEX_EDITOR, IDC_HEX_AUTOUPDATE, _T("Show the values as the game changes them. Off: they stay as they are until Refresh.") },
    { IDD_HEX_EDITOR, IDC_HEX_REFRESH, _T("Read the memory again now.") },
    { IDD_HEX_EDITOR, IDC_HEX_FIND, _T("Bytes in hex (A9 00 8D) or text to find. Enter finds the next, Shift+Enter the previous. Ctrl+F in the bytes comes here.") },
    { IDD_HEX_EDITOR, IDC_HEX_FIND_MODE, _T("Find hex bytes or text.") },
    { IDD_HEX_EDITOR, IDC_HEX_FIND_NEXT, _T("Find the next match.") },
    { IDD_HEX_EDITOR, IDC_HEX_FIND_PREV, _T("Find the previous match.") },
    { IDD_HEX_EDITOR, IDC_HEX_COLUMNS, _T("Bytes per row.") },
    { IDD_HEX_EDITOR, IDC_HEX_SHOWCHARS, _T("Show each row's bytes as characters too.") },
    { IDD_HEX_EDITOR, IDC_HEX_DENSE, _T("Tighter rows: more of them on screen.") },
    { IDD_HEX_EDITOR, IDC_HEX_TOOLTIPS, _T("Show the address and value of the byte under the mouse.") },

    // Cheat Entry and Editor
    { IDD_CHEATER, IDC_CHEAT_LIST, _T("This game's cheats. Tick to turn one on; click one to edit it below.") },
    { IDD_CHEATER, IDC_ADD_CHEAT, _T("Add the code below as a new cheat.") },
    { IDD_CHEATER, IDC_UPDATE_CHEAT, _T("Change the selected cheat to the code and description below.") },
    { IDD_CHEATER, IDC_CLEAR_CHEATS, _T("Empty the code and description boxes, to type a new cheat.") },
    { IDD_CHEATER, IDC_DELETE_CHEAT, _T("Delete the selected cheat.") },
    { IDD_CHEATER, IDC_DELETE_ALL, _T("Delete every cheat of this game.") },
    { IDD_CHEATER, IDC_SEARCH_DB, _T("Look this game up in the cheat database and add its cheats.") },
    { IDD_CHEATER, IDC_CHEAT_CODE, _T("A Game Genie or Pro Action Replay code, or an address and value such as 7E0DBF=63. Join several codes with + to make one cheat.") },
    { IDD_CHEATER, IDC_CHEAT_DESCRIPTION, _T("A name for the cheat.") },
    { IDD_CHEATER, IDC_BUTTON_EDIT_CHEATGROUP, _T("Edit the codes of a cheat made of several, one per line.") },

    // Cheat Search
    { IDD_CHEAT_SEARCH, IDC_ADDYS, _T("The addresses that still match the searches so far.") },
    { IDD_CHEAT_SEARCH, IDC_C_SEARCH, _T("Keep only the addresses whose value passes the comparison below.") },
    { IDD_CHEAT_SEARCH, IDC_C_ADD, _T("Make a cheat of the selected address, with a value you choose.") },
    { IDD_CHEAT_SEARCH, IDC_C_RESET, _T("Start a new search: every address matches again.") },
    { IDD_CHEAT_SEARCH, IDC_C_MASK, _T("Hide addresses you don't want from the results.") },
    { IDD_CHEAT_SEARCH, IDC_C_WATCH, _T("Show the selected address's value on the game screen as it plays.") },
    { IDD_CHEAT_SEARCH, IDC_C_CLEARWATCH, _T("Take every watch off the game screen.") },
    { IDD_CHEAT_SEARCH, IDC_C_LOADWATCH, _T("Load watches saved before.") },
    { IDD_CHEAT_SEARCH, IDC_C_SAVEWATCH, _T("Save the watches to a file.") },
    { IDD_CHEAT_SEARCH, IDC_PREV, _T("Compare each value with what it was at the last search.") },
    { IDD_CHEAT_SEARCH, IDC_ENTERED, _T("Compare each value with the value entered below.") },
    { IDD_CHEAT_SEARCH, IDC_ENTEREDADDRESS, _T("Compare each value with the value at the address entered below.") },
    { IDD_CHEAT_SEARCH, IDC_VALUE_ENTER, _T("The value (or address) to compare with.") },
    { IDD_CHEAT_SEARCH, IDC_1_BYTE, _T("Values of one byte (0-255).") },
    { IDD_CHEAT_SEARCH, IDC_2_BYTE, _T("Values of two bytes.") },
    { IDD_CHEAT_SEARCH, IDC_3_BYTE, _T("Values of three bytes.") },
    { IDD_CHEAT_SEARCH, IDC_4_BYTE, _T("Values of four bytes.") },
    { IDD_CHEAT_SEARCH, IDC_UNSIGNED, _T("Read values as 0 and up.") },
    { IDD_CHEAT_SEARCH, IDC_SIGNED, _T("Read values as negative or positive.") },
    { IDD_CHEAT_SEARCH, IDC_HEX, _T("Show and enter values in hex.") },
    { IDD_CHEAT_SEARCH, IDC_C_LIVEVALUES, _T("Keep Curr. Value up to date as the game runs. Off: it shows the values of the last search.") },

    // Tool Windows (the tool rows are added in tool_windows.cpp)
    { IDD_TOOL_WINDOW_MANAGER, IDOK, _T("Move the open tools to their new places.") },
};

bool g_enabled = true;
std::vector<HWND> g_tips;
const TCHAR kTipProp[] = _T("SuperSnes9xControlTips");   // a dialog's tooltip

void AddTool(HWND tip, HWND dlg, HWND control, const TCHAR *text) {
    TOOLINFO ti = { sizeof(ti) };
    ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    ti.hwnd = dlg;
    ti.uId = (UINT_PTR)control;
    ti.lpszText = (LPTSTR)text;
    SendMessage(tip, TTM_ADDTOOL, 0, (LPARAM)&ti);
}

LRESULT CALLBACK TipProc(HWND w, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR) {
    if (msg == WM_NCDESTROY) {
        g_tips.erase(std::remove(g_tips.begin(), g_tips.end(), w), g_tips.end());
        if (HWND dlg = GetWindow(w, GW_OWNER))
            if (GetProp(dlg, kTipProp) == (HANDLE)w)
                RemoveProp(dlg, kTipProp);
        RemoveWindowSubclass(w, TipProc, id);
    }
    return DefSubclassProc(w, msg, wParam, lParam);
}

// The dialog's tooltip, made on first use.
HWND DialogTip(HWND hDlg) {
    if (HWND tip = (HWND)GetProp(hDlg, kTipProp))
        return tip;
    HWND tip = CreateWindowEx(WS_EX_TOPMOST, TOOLTIPS_CLASS, NULL, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                              CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                              hDlg, NULL, (HINSTANCE)GetWindowLongPtr(hDlg, GWLP_HINSTANCE), NULL);
    if (!tip) return NULL;
    SendMessage(tip, TTM_SETMAXTIPWIDTH, 0, 360);
    SendMessage(tip, TTM_SETDELAYTIME, TTDT_AUTOPOP, 30000);   // long enough to read
    SendMessage(tip, TTM_ACTIVATE, g_enabled, 0);
    SetWindowSubclass(tip, TipProc, 1, 0);
    SetProp(hDlg, kTipProp, tip);
    g_tips.push_back(tip);
    return tip;
}

} // namespace

void AttachControlTips(HWND hDlg, int dialogId) {
    HWND tip = DialogTip(hDlg);
    if (!tip) return;
    for (const ControlTip &t : kControlTips) {
        if (t.dialog != dialogId) continue;
        HWND c = GetDlgItem(hDlg, t.control);
        if (!c) continue;
        const TCHAR *text = _L(t.text);
        AddTool(tip, hDlg, c, text);
        COMBOBOXINFO cbi = { sizeof(cbi) };   // an editable combo's edit box gets the mouse
        if (GetComboBoxInfo(c, &cbi) && cbi.hwndItem && cbi.hwndItem != c)
            AddTool(tip, hDlg, cbi.hwndItem, text);
    }
}

void AddControlTip(HWND hDlg, HWND control, const TCHAR *text) {
    if (HWND tip = DialogTip(hDlg))
        AddTool(tip, hDlg, control, text);
}

void RemoveControlTip(HWND hDlg, HWND control) {
    HWND tip = (HWND)GetProp(hDlg, kTipProp);
    if (!tip) return;
    TOOLINFO ti = { sizeof(ti) };
    ti.hwnd = hDlg;
    ti.uId = (UINT_PTR)control;
    SendMessage(tip, TTM_DELTOOL, 0, (LPARAM)&ti);
}

bool ControlTipsEnabled() {
    return g_enabled;
}

void ControlTipsSetEnabled(bool on) {
    g_enabled = on;
    for (HWND t : g_tips) SendMessage(t, TTM_ACTIVATE, on, 0);
}

bool &ControlTipsSetting() {
    return g_enabled;
}
