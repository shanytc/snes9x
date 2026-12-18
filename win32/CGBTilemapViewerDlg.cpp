// Game Boy / Game Boy Color / Super Game Boy tilemap viewer.
// Renders the 32x32 BG or window map (256x256 px) from the GB core's VRAM.

#include <windows.h>
#include <commctrl.h>
#include <tchar.h>
#include <stdio.h>
#include <string.h>

#include "CGBTilemapViewerDlg.h"
#include "CLayerStackList.h"
#include "debug_viewer_common.h"
#include "debug_viewer_export.h"
#include "debug_viewer_marquee.h"
#include "gb_viewer_common.h"
#include "wsnes9x.h"
#include "tool_windows.h"
#include "wlocale.h"
#include "rsrc/resource.h"
#include "../snes9x.h"

HWND gGBTilemapViewerHWND = NULL;
extern HINSTANCE g_hInst;

namespace {

constexpr int kSrcMax = 256;  // 32 tiles * 8 px

struct GBMVState {
    int  zoom;
    bool autoUpdate;
    int  rateMs;     // auto update rate, 0 = every frame
    bool copyHighlighted;   // Copy / Export: only the highlighted stack rows
    ViewerFrozen frozen;      // what it draws while autoUpdate is off
    bool showGrid;
    bool showViewport;
    int  bgType;     // 0 = palette colour 0, else 1 + ViewerBgColor
    uint32 fillColor = 0xFF000000u;   // the background on screen, around the map too
    int  mapSel;     // 0 = BG, 1 = Window
    int  tileData;   // 0 = auto (LCDC), 1 = 0x8000, 2 = 0x8800
    int  selectedTile;
    int  viewX, viewY;
    bool stack;      // Layer stack: BG, window and sprites in st->order
    HBITMAP tileBmp;
    uint32 *tileBits;
    int  curSrcW, curSrcH;

    layerstack::Order order{layerstack::kGbRowCount};
    layerstack::Canvas canvas;
    LayerStackList stackList;
};

const char *GbRowName(int id, int) {
    return layerstack::gb_row_name(id);
}

// The stack is always in BG map space.
int MapShown(const GBMVState *st) {
    return st->stack ? 0 : st->mapSel;
}

GBMVState *GetState(HWND hDlg) {
    return (GBMVState *)GetWindowLongPtr(hDlg, DWLP_USER);
}

void DrawViewport(GBMVState *st, int scx, int scy) {
    uint32 col = 0xFFFF3030u;
    for (int i = 0; i < 160; ++i) {
        int x = (scx + i) & 255;
        st->tileBits[(scy & 255) * kSrcMax + x] = col;
        st->tileBits[((scy + 143) & 255) * kSrcMax + x] = col;
    }
    for (int i = 0; i < 144; ++i) {
        int y = (scy + i) & 255;
        st->tileBits[y * kSrcMax + (scx & 255)] = col;
        st->tileBits[y * kSrcMax + ((scx + 159) & 255)] = col;
    }
}

void RedrawMap(HWND hDlg, bool forExport = false) {
    GBMVState *st = GetState(hDlg);
    if (!st || !st->tileBits) return;

    const uint8 *vram = S9xViewGBVRAM();
    SgbPpuRegs r;
    S9xViewGBPpuRegs(&r);
    bool cgb = S9xViewGBIsCgb();

    st->stackList.Sync(layerstack::gb_hardware_rows(), GbRowName, 0);
    st->stackList.SetProfileSystem(layerstack::gb_profile_system());
    if (st->stack) {
        layerstack::GbParams p;
        p.tile_data = st->tileData;
        p.key_color0 = st->bgType != 0;
        p.background = ViewerBgBGRA(st->bgType != 0 ? st->bgType - 1 : VBG_TRANSPARENT, forExport);
        if (forExport && st->copyHighlighted)
            layerstack::render_gb(p, st->stackList.HighlightedOrder(), st->canvas);
        else
            layerstack::render_gb(p, st->order, st->canvas);
        st->curSrcW = st->curSrcH = 256;
        memcpy(st->tileBits, st->canvas.pixels.data(), 256 * 256 * sizeof(uint32));
    }

    uint16 mapBase = (st->mapSel == 0)
        ? ((r.lcdc & 0x08) ? 0x1C00 : 0x1800)
        : ((r.lcdc & 0x40) ? 0x1C00 : 0x1800);
    bool tiles_un = (st->tileData == 1) ? true
                  : (st->tileData == 2) ? false
                  : (r.lcdc & 0x10) != 0;

    uint32 pal4[4];
    uint32 cgbPal[8][4];
    uint32 colour0;
    if (cgb) {
        const uint8 *bp = S9xViewGBCgbBgPal();
        if (bp) { GbBuildCgbPalettes(bp, cgbPal); colour0 = cgbPal[0][0]; }
        else    { GbGrayPalette4(0xE4, pal4); colour0 = pal4[0]; }
    } else {
        GbBuildPalette4(GBPAL_BGP, 0, pal4);
        colour0 = pal4[0];
    }
    st->fillColor = st->bgType != 0 ? ViewerBgBGRA(st->bgType - 1, false) : colour0;

    // Key colour 0 of every palette so index-0 pixels show the chosen background.
    if (st->bgType != 0) {
        uint32 key = ViewerBgBGRA(st->bgType - 1, forExport);
        pal4[0] = key;
        for (int p = 0; p < 8; ++p) cgbPal[p][0] = key;
    }

    st->curSrcW = 256;
    st->curSrcH = 256;

    if (st->stack) {
        // drawn above
    } else if (!vram) {
        for (int i = 0; i < kSrcMax * kSrcMax; ++i) st->tileBits[i] = 0xFF000000u;
    } else {
        for (int ty = 0; ty < 32; ++ty) {
            for (int tx = 0; tx < 32; ++tx) {
                uint16 mapIdx  = (uint16)(mapBase + ty * 32 + tx);
                uint8  tileNum = vram[mapIdx];
                uint8  attr    = cgb ? vram[0x2000 + mapIdx] : 0;
                uint16 tileAddr = tiles_un ? (uint16)(tileNum * 16)
                                           : (uint16)(0x1000 + (int8_t)tileNum * 16);
                uint32 bankOff = (cgb && (attr & 0x08)) ? 0x2000u : 0u;
                uint8 tile[64];
                DecodeTileBytes8x8(&vram[bankOff + tileAddr], 2, tile);
                const uint32 *pal = cgb ? cgbPal[attr & 7] : pal4;
                GbBlitTileOpaque(tile, pal, st->tileBits, kSrcMax, tx * 8, ty * 8,
                                 cgb && (attr & 0x20), cgb && (attr & 0x40));
            }
        }
    }

    if (st->showGrid) {
        uint32 line = 0x80808080u;
        for (int y = 0; y < 256; y += 8)
            for (int x = 0; x < 256; ++x) st->tileBits[y * kSrcMax + x] = line;
        for (int x = 0; x < 256; x += 8)
            for (int y = 0; y < 256; ++y) st->tileBits[y * kSrcMax + x] = line;
    }

    if (st->showViewport && MapShown(st) == 0) DrawViewport(st, r.scx, r.scy);
    if (st->showViewport && MapShown(st) == 1) DrawViewport(st, 0, 0);

    InvalidateRect(GetDlgItem(hDlg, IDC_GBMV_CANVAS), NULL, FALSE);
}

void UpdateTileInfo(HWND hDlg, GBMVState *st) {
    TCHAR buf[160];
    if (st->selectedTile < 0) { SetDlgItemText(hDlg, IDC_GBMV_TILEINFO, _T("")); return; }
    const uint8 *vram = S9xViewGBVRAM();
    SgbPpuRegs r; S9xViewGBPpuRegs(&r);
    bool cgb = S9xViewGBIsCgb();
    uint16 mapBase = (MapShown(st) == 0)
        ? ((r.lcdc & 0x08) ? 0x1C00 : 0x1800)
        : ((r.lcdc & 0x40) ? 0x1C00 : 0x1800);
    int tx = st->selectedTile % 32, ty = st->selectedTile / 32;
    uint16 mapIdx = (uint16)(mapBase + ty * 32 + tx);
    uint8 tileNum = vram ? vram[mapIdx] : 0;
    if (cgb) {
        uint8 attr = vram ? vram[0x2000 + mapIdx] : 0;
        _sntprintf(buf, 160, _L(_T("Cell %d,%d  map 0x%04X\nTile %d  attr 0x%02X (pal %d bank %d)")),
                   tx, ty, 0x8000 + mapIdx, tileNum, attr, attr & 7, (attr >> 3) & 1);
    } else {
        _sntprintf(buf, 160, _L(_T("Cell %d,%d  map 0x%04X\nTile %d")),
                   tx, ty, 0x8000 + mapIdx, tileNum);
    }
    SetDlgItemText(hDlg, IDC_GBMV_TILEINFO, buf);
}

void HandleDrawItem(HWND hDlg, DRAWITEMSTRUCT *dis) {
    GBMVState *st = GetState(hDlg);
    if (!st || dis->CtlID != IDC_GBMV_CANVAS || !st->tileBmp) return;
    int w = dis->rcItem.right - dis->rcItem.left;
    int h = dis->rcItem.bottom - dis->rcItem.top;
    FillViewerBackground(dis->hDC, dis->rcItem, st->fillColor);
    int scale = st->zoom < 1 ? 1 : st->zoom;
    int srcW = w / scale, srcH = h / scale;
    if (srcW > st->curSrcW - st->viewX) srcW = st->curSrcW - st->viewX;
    if (srcH > st->curSrcH - st->viewY) srcH = st->curSrcH - st->viewY;
    if (srcW > 0 && srcH > 0) {
        HDC memDC = CreateCompatibleDC(dis->hDC);
        HGDIOBJ oldBmp = SelectObject(memDC, st->tileBmp);
        SetStretchBltMode(dis->hDC, COLORONCOLOR);
        StretchBlt(dis->hDC, 0, 0, srcW * scale, srcH * scale,
                   memDC, st->viewX, st->viewY, srcW, srcH, SRCCOPY);
        SelectObject(memDC, oldBmp);
        DeleteDC(memDC);
    }
}

void HandleCanvasClick(HWND hDlg, GBMVState *st) {
    POINT pt; GetCursorPos(&pt);
    HWND hCanvas = GetDlgItem(hDlg, IDC_GBMV_CANVAS);
    ScreenToClient(hCanvas, &pt);
    int scale = st->zoom < 1 ? 1 : st->zoom;
    int pxX = pt.x / scale + st->viewX;
    int pxY = pt.y / scale + st->viewY;
    if (pxX < 0 || pxX >= 256 || pxY < 0 || pxY >= 256) return;
    st->selectedTile = (pxY / 8) * 32 + (pxX / 8);
    UpdateTileInfo(hDlg, st);
}

void PopulateZoom(HWND hCombo) {
    for (int i = 1; i <= 9; ++i) {
        TCHAR buf[8];
        _sntprintf(buf, 8, _T("%dx"), i);
        SendMessage(hCombo, CB_ADDSTRING, 0, (LPARAM)buf);
    }
    SendMessage(hCombo, CB_SETCURSEL, 0, 0);  // default 1x
}

void PopulateMap(HWND hCombo) {
    SendMessage(hCombo, CB_ADDSTRING, 0, (LPARAM)_T("BG"));
    SendMessage(hCombo, CB_ADDSTRING, 0, (LPARAM)_L(_T("Window")));
    SendMessage(hCombo, CB_SETCURSEL, 0, 0);
}

void PopulateTileData(HWND hCombo) {
    SendMessage(hCombo, CB_ADDSTRING, 0, (LPARAM)_L(_T("Auto (LCDC)")));
    SendMessage(hCombo, CB_ADDSTRING, 0, (LPARAM)_T("0x8000"));
    SendMessage(hCombo, CB_ADDSTRING, 0, (LPARAM)_T("0x8800"));
    SendMessage(hCombo, CB_SETCURSEL, 0, 0);
}

void PopulateBg(HWND hCombo) {
    SendMessage(hCombo, CB_ADDSTRING, 0, (LPARAM)_L(_T("Palette")));
    AddViewerBgColors(hCombo);
    SendMessage(hCombo, CB_SETCURSEL, 0, 0);
}

void ApplyControlEnableState(HWND hDlg, GBMVState *st) {
    BOOL stack = st->stack ? TRUE : FALSE;
    EnableWindow(GetDlgItem(hDlg, IDC_GBMV_MAP), !stack);
    EnableWindow(GetDlgItem(hDlg, IDC_GBMV_STACK_LIST),  stack);
    EnableWindow(GetDlgItem(hDlg, IDC_GBMV_STACK_UP),    stack);
    EnableWindow(GetDlgItem(hDlg, IDC_GBMV_STACK_DOWN),  stack);
    EnableWindow(GetDlgItem(hDlg, IDC_GBMV_STACK_RESET), stack);
    EnableWindow(GetDlgItem(hDlg, IDC_GBMV_PROFILE),        stack);
    EnableWindow(GetDlgItem(hDlg, IDC_GBMV_PROFILE_SAVE),   stack);
    EnableWindow(GetDlgItem(hDlg, IDC_GBMV_PROFILE_LOAD),   stack);
    EnableWindow(GetDlgItem(hDlg, IDC_GBMV_PROFILE_DELETE), stack);
    EnableWindow(GetDlgItem(hDlg, IDC_GBMV_STACK_COPYSEL),  stack);
}

void ExportToPng(HWND hDlg) {
    GBMVState *st = GetState(hDlg);
    if (!st || !st->tileBits) return;
    bool savedGrid = st->showGrid, savedVp = st->showViewport;
    st->showGrid = false; st->showViewport = false;
    RedrawMap(hDlg, true);
    TCHAR path[MAX_PATH];
    bool cancelled = false, ok = false;
    if (ShowSaveDialog(hDlg, path, MAX_PATH, _T("gb_tilemap.png"),
                       _T("PNG Image (*.png)\0*.png\0All Files (*.*)\0*.*\0\0"), _T("png"))) {
        ok = WritePngFile(path, st->curSrcW, st->curSrcH, kSrcMax, st->tileBits);
    } else {
        cancelled = true;
    }
    st->showGrid = savedGrid; st->showViewport = savedVp;
    RedrawMap(hDlg);
    if (!cancelled && !ok)
        MessageBox(hDlg, _L(_T("Failed to save PNG")), _L(_T("Export")), MB_OK | MB_ICONERROR);
}

// The picture Export to PNG writes, for the clipboard and the marquee.
void WithExportPicture(HWND hDlg, const ViewerPictureUse &use) {
    GBMVState *st = GetState(hDlg);
    if (!st || !st->tileBits) return;
    bool savedGrid = st->showGrid, savedVp = st->showViewport;
    st->showGrid = false; st->showViewport = false;
    RedrawMap(hDlg, true);
    use(ViewerPicture{ st->curSrcW, st->curSrcH, kSrcMax, st->tileBits });
    st->showGrid = savedGrid; st->showViewport = savedVp;
    RedrawMap(hDlg);
}

void CopyGBTilemapToClipboard(HWND hDlg) {
    WithExportPicture(hDlg, [hDlg](const ViewerPicture &p) {
        CopyViewerImage(hDlg, p.w, p.h, p.stride, p.bgra, "Tilemap Viewer");
    });
}

INT_PTR CALLBACK DlgGBTilemapViewer(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    DebugViewerFrozenScope frozen(hDlg);
    if (msg == ViewerSaveMessage()) {   // the Save screenshot hotkey with this viewer in front
        ViewerMarqueeSave(GetDlgItem(hDlg, IDC_GBMV_CANVAS));
        SetWindowLongPtr(hDlg, DWLP_MSGRESULT, TRUE);
        return TRUE;
    }
    if (msg == ViewerCopyMessage()) {   // the Copy screenshot hotkey with this viewer in front
        if (!ViewerMarqueeCopy(GetDlgItem(hDlg, IDC_GBMV_CANVAS)))
            CopyGBTilemapToClipboard(hDlg);
        SetWindowLongPtr(hDlg, DWLP_MSGRESULT, TRUE);
        return TRUE;
    }
    switch (msg) {
    case WM_INITDIALOG: {
    	LocalizeDialog(hDlg);
        GBMVState *st = new GBMVState();
        const ViewerPrefs &pref = ViewerPref(VP_GB_TILEMAP);
        st->zoom = pref.zoom >= 1 && pref.zoom <= 9 ? pref.zoom : 1;
        st->autoUpdate = true;
        st->rateMs = ViewerRateNearest(pref.rateMs);
        st->copyHighlighted = pref.copyHighlighted;
        st->showGrid = pref.grid;
        st->showViewport = pref.overlay;
        st->bgType = 0;
        st->mapSel = 0;
        st->tileData = 0;
        st->selectedTile = -1;
        st->viewX = st->viewY = 0;
        st->stack = pref.stack;
        st->tileBmp = CreateBGRADib(kSrcMax, kSrcMax, &st->tileBits);
        st->curSrcW = st->curSrcH = 256;
        SetWindowLongPtr(hDlg, DWLP_USER, (LONG_PTR)st);

        PopulateZoom(GetDlgItem(hDlg, IDC_GBMV_ZOOM));
        PopulateMap(GetDlgItem(hDlg, IDC_GBMV_MAP));
        PopulateTileData(GetDlgItem(hDlg, IDC_GBMV_TILEDATA));
        PopulateBg(GetDlgItem(hDlg, IDC_GBMV_BGCOLOR));
        FillViewerRateCombo(GetDlgItem(hDlg, IDC_GBMV_RATE), st->rateMs);
        st->bgType = ViewerPrefComboIndex(GetDlgItem(hDlg, IDC_GBMV_BGCOLOR), pref.bg);
        SendDlgItemMessage(hDlg, IDC_GBMV_BGCOLOR, CB_SETCURSEL, st->bgType, 0);
        SendDlgItemMessage(hDlg, IDC_GBMV_ZOOM, CB_SETCURSEL, st->zoom - 1, 0);
        CheckDlgButton(hDlg, IDC_GBMV_AUTOUPDATE, BST_CHECKED);
        CheckDlgButton(hDlg, IDC_GBMV_VIEWPORT, st->showViewport ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hDlg, IDC_GBMV_SHOWGRID, st->showGrid ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hDlg, IDC_GBMV_STACK, st->stack ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hDlg, IDC_GBMV_STACK_COPYSEL, st->copyHighlighted ? BST_CHECKED : BST_UNCHECKED);
        st->stackList.Attach(GetDlgItem(hDlg, IDC_GBMV_STACK_LIST), &st->order);
        st->stackList.AttachProfiles(GetDlgItem(hDlg, IDC_GBMV_PROFILE), layerstack::gb_profile_system());
        ApplyControlEnableState(hDlg, st);

        DebugViewers_Register(hDlg, &st->autoUpdate, &st->frozen, &st->rateMs);
        AttachControlTips(hDlg, IDD_GB_TILEMAP_VIEWER);
        InstallDragPan(GetDlgItem(hDlg, IDC_GBMV_CANVAS),
                       &st->viewX, &st->viewY, &st->zoom, &st->curSrcW, &st->curSrcH, IDC_GBMV_ZOOM);
        InstallViewerMarquee(GetDlgItem(hDlg, IDC_GBMV_CANVAS), WithExportPicture, "Tilemap Viewer", _T("gb_tilemap.png"));
        RedrawMap(hDlg);
        return TRUE;
    }

    case WM_DRAWITEM:
        HandleDrawItem(hDlg, (DRAWITEMSTRUCT *)lParam);
        return TRUE;

    case WM_USER_VIEWER_REFRESH:
    case WM_USER_LAYERSTACK_CHANGED:
        RedrawMap(hDlg);
        return TRUE;

    case WM_NOTIFY: {
        GBMVState *st = GetState(hDlg);
        if (st && st->stackList.OnNotify((NMHDR *)lParam)) return TRUE;
        break;
    }

    case WM_CONTEXTMENU: {
        HWND hCanvas = GetDlgItem(hDlg, IDC_GBMV_CANVAS);
        if ((HWND)wParam != hCanvas) break;
        int x = (short)LOWORD(lParam), y = (short)HIWORD(lParam);
        if (x == -1 && y == -1) { RECT rc; GetWindowRect(hCanvas, &rc); x = rc.left + 20; y = rc.top + 20; }
        HMENU hMenu = CreatePopupMenu();
        AppendMenu(hMenu, MF_STRING, 1, _L(_T("Export to PNG...")));
        AppendMenu(hMenu, MF_STRING, 2, _L(_T("Copy to Clipboard")));
        int cmd = TrackPopupMenu(hMenu, TPM_LEFTALIGN | TPM_RIGHTBUTTON | TPM_RETURNCMD, x, y, 0, hDlg, NULL);
        DestroyMenu(hMenu);
        if (cmd == 1 && !ViewerMarqueeExport(hCanvas)) ExportToPng(hDlg);
        else if (cmd == 2 && !ViewerMarqueeCopy(hCanvas)) CopyGBTilemapToClipboard(hDlg);
        return TRUE;
    }

    case WM_COMMAND: {
        GBMVState *st = GetState(hDlg);
        if (!st) break;
        WORD id = LOWORD(wParam), code = HIWORD(wParam);
        // GB or GBC list for the game running now, even with Auto Update off.
        if (id >= IDC_GBMV_PROFILE && id <= IDC_GBMV_PROFILE_DELETE)
            st->stackList.SetProfileSystem(layerstack::gb_profile_system());
        switch (id) {
        case IDC_GBMV_ZOOM:
            if (code == CBN_SELCHANGE) {
                int sel = (int)SendDlgItemMessage(hDlg, IDC_GBMV_ZOOM, CB_GETCURSEL, 0, 0);
                if (sel >= 0) { st->zoom = ViewerPref(VP_GB_TILEMAP).zoom = sel + 1; InvalidateRect(GetDlgItem(hDlg, IDC_GBMV_CANVAS), NULL, FALSE); }
            }
            return TRUE;
        case IDC_GBMV_MAP:
            if (code == CBN_SELCHANGE) {
                int sel = (int)SendDlgItemMessage(hDlg, IDC_GBMV_MAP, CB_GETCURSEL, 0, 0);
                if (sel >= 0) { st->mapSel = sel; RedrawMap(hDlg); }
            }
            return TRUE;
        case IDC_GBMV_TILEDATA:
            if (code == CBN_SELCHANGE) {
                int sel = (int)SendDlgItemMessage(hDlg, IDC_GBMV_TILEDATA, CB_GETCURSEL, 0, 0);
                if (sel >= 0) { st->tileData = sel; RedrawMap(hDlg); }
            }
            return TRUE;
        case IDC_GBMV_BGCOLOR:
            if (code == CBN_SELCHANGE) {
                int sel = (int)SendDlgItemMessage(hDlg, IDC_GBMV_BGCOLOR, CB_GETCURSEL, 0, 0);
                if (sel >= 0) { st->bgType = ViewerPref(VP_GB_TILEMAP).bg = sel; RedrawMap(hDlg); }
            }
            return TRUE;
        case IDC_GBMV_SHOWGRID:
            st->showGrid = ViewerPref(VP_GB_TILEMAP).grid = (IsDlgButtonChecked(hDlg, IDC_GBMV_SHOWGRID) == BST_CHECKED);
            RedrawMap(hDlg);
            return TRUE;
        case IDC_GBMV_VIEWPORT:
            st->showViewport = ViewerPref(VP_GB_TILEMAP).overlay = (IsDlgButtonChecked(hDlg, IDC_GBMV_VIEWPORT) == BST_CHECKED);
            RedrawMap(hDlg);
            return TRUE;
        case IDC_GBMV_STACK:
            st->stack = ViewerPref(VP_GB_TILEMAP).stack = (IsDlgButtonChecked(hDlg, IDC_GBMV_STACK) == BST_CHECKED);
            ApplyControlEnableState(hDlg, st);
            RedrawMap(hDlg);
            UpdateTileInfo(hDlg, st);
            return TRUE;
        case IDC_GBMV_STACK_COPYSEL:
            st->copyHighlighted = ViewerPref(VP_GB_TILEMAP).copyHighlighted =
                (IsDlgButtonChecked(hDlg, IDC_GBMV_STACK_COPYSEL) == BST_CHECKED);
            return TRUE;
        case IDC_GBMV_RATE:
            if (code == CBN_SELCHANGE)
                st->rateMs = ViewerPref(VP_GB_TILEMAP).rateMs = ViewerRateFromCombo(GetDlgItem(hDlg, IDC_GBMV_RATE));
            return TRUE;
        case IDC_GBMV_STACK_UP:    st->stackList.Step(-1); return TRUE;
        case IDC_GBMV_STACK_DOWN:  st->stackList.Step(+1); return TRUE;
        case IDC_GBMV_STACK_RESET: st->stackList.Reset();  return TRUE;
        case IDC_GBMV_PROFILE:        st->stackList.OnProfileCombo(code); return TRUE;
        case IDC_GBMV_PROFILE_SAVE:   st->stackList.SaveProfile();   return TRUE;
        case IDC_GBMV_PROFILE_LOAD:   st->stackList.LoadProfile();   return TRUE;
        case IDC_GBMV_PROFILE_DELETE: st->stackList.DeleteProfile(); return TRUE;
        case IDC_GBMV_AUTOUPDATE:
            st->autoUpdate = (IsDlgButtonChecked(hDlg, IDC_GBMV_AUTOUPDATE) == BST_CHECKED);
            if (!st->autoUpdate)   // freeze on the current frame
                SendMessage(hDlg, WM_COMMAND, IDC_GBMV_REFRESH, 0);
            return TRUE;
        case IDC_GBMV_REFRESH:
            if (!st->autoUpdate) S9xViewFreeze(st->frozen);   // Refresh takes the current frame
            RedrawMap(hDlg);
            return TRUE;
        case IDC_GBMV_CANVAS:
            if (code == STN_CLICKED) HandleCanvasClick(hDlg, st);
            return TRUE;
        case IDCANCEL:
        case IDOK:
            DestroyWindow(hDlg);
            return TRUE;
        }
        break;
    }

    case WM_CLOSE:
        DestroyWindow(hDlg);
        return TRUE;

    case WM_DESTROY: {
        GBMVState *st = GetState(hDlg);
        UninstallDragPan(GetDlgItem(hDlg, IDC_GBMV_CANVAS));
        DebugViewers_Unregister(hDlg);
        if (st) {
            st->stackList.Detach();
            if (st->tileBmp) DeleteObject(st->tileBmp);
            delete st;
            SetWindowLongPtr(hDlg, DWLP_USER, 0);
        }
        gGBTilemapViewerHWND = NULL;
        return TRUE;
    }
    }
    return FALSE;
}

} // anonymous namespace

HWND WinCreateGBTilemapViewerDialog(HWND owner) {
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_UPDOWN_CLASS };
    InitCommonControlsEx(&icc);
    gGBTilemapViewerHWND = CreateDialog(g_hInst, MAKEINTRESOURCE(IDD_GB_TILEMAP_VIEWER), owner, DlgGBTilemapViewer);
    return gGBTilemapViewerHWND;
}

void WinShowGBTilemapViewerDialog() {
    ToolWindows_Show(TOOL_GB_TILEMAP_VIEWER);
}
