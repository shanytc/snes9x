// Game Boy / Game Boy Color / Super Game Boy sprite (OAM) viewer.
// Composites all 40 OAM sprites in OAM coordinate space; the 160x144 visible
// screen is outlined. A spin control selects a sprite to inspect/highlight.

#include <windows.h>
#include <commctrl.h>
#include <tchar.h>
#include <stdio.h>

#include "CGBSpriteViewerDlg.h"
#include "debug_viewer_common.h"
#include "debug_viewer_export.h"
#include "debug_viewer_marquee.h"
#include "gb_viewer_common.h"
#include "wsnes9x.h"
#include "tool_windows.h"
#include "wlocale.h"
#include "rsrc/resource.h"
#include "../snes9x.h"

HWND gGBSpriteViewerHWND = NULL;
extern HINSTANCE g_hInst;

namespace {

constexpr int kSrcMax = 256;  // OAM coordinate space (sprite drawn at OAM X,Y)

struct GBSVState {
    int  zoom;
    bool autoUpdate;
    int  rateMs;     // auto update rate, 0 = every frame
    ViewerFrozen frozen;      // what it draws while autoUpdate is off
    bool showViewport;
    int  bgType;     // ViewerBgColor
    int  selected;   // 0..39
    bool showAbove;      // OAM flag bit 7 clear
    bool showBehind;     // bit 7 set: behind BG colours 1-3
    bool selectedOnTop;  // draw the selected sprite over the rest
    int  viewX, viewY;
    HBITMAP tileBmp;
    uint32 *tileBits;
    int  curSrcW, curSrcH;
};

GBSVState *GetState(HWND hDlg) {
    return (GBSVState *)GetWindowLongPtr(hDlg, DWLP_USER);
}

void DrawRectOutline(uint32 *bits, int x, int y, int w, int h, uint32 col) {
    for (int i = 0; i < w; ++i) {
        if (x + i < 0 || x + i >= kSrcMax) continue;
        if (y >= 0 && y < kSrcMax)         bits[y * kSrcMax + (x + i)] = col;
        if (y + h - 1 >= 0 && y + h - 1 < kSrcMax) bits[(y + h - 1) * kSrcMax + (x + i)] = col;
    }
    for (int i = 0; i < h; ++i) {
        if (y + i < 0 || y + i >= kSrcMax) continue;
        if (x >= 0 && x < kSrcMax)         bits[(y + i) * kSrcMax + x] = col;
        if (x + w - 1 >= 0 && x + w - 1 < kSrcMax) bits[(y + i) * kSrcMax + (x + w - 1)] = col;
    }
}

void RedrawSprites(HWND hDlg, bool forExport = false) {
    GBSVState *st = GetState(hDlg);
    if (!st || !st->tileBits) return;

    const uint8 *vram = S9xViewGBVRAM();
    const uint8 *oam  = S9xViewGBOAM();
    SgbPpuRegs r;
    S9xViewGBPpuRegs(&r);
    bool cgb = S9xViewGBIsCgb();
    int  h   = (r.lcdc & 0x04) ? 16 : 8;

    uint32 cgbPal[8][4];
    uint32 dmgObp0[4], dmgObp1[4];
    if (cgb) {
        const uint8 *op = S9xViewGBCgbObjPal();
        if (op) GbBuildCgbPalettes(op, cgbPal);
    } else {
        GbGrayPalette4(r.obp0, dmgObp0);
        GbGrayPalette4(r.obp1, dmgObp1);
    }

    st->curSrcW = st->curSrcH = 256;
    uint32 bg = ViewerBgBGRA(st->bgType, forExport);
    for (int i = 0; i < kSrcMax * kSrcMax; ++i) st->tileBits[i] = bg;

    // Outline the visible 160x144 screen (OAM origin is +8,+16).
    if (st->showViewport) DrawRectOutline(st->tileBits, 8, 16, 160, 144, 0xFF404060u);

    if (vram && oam) {
        // Back to front; with "on top" the selected sprite goes last.
        for (int n = 39; n >= -1; --n) {
            int i = n;
            if (st->selectedOnTop && i == st->selected) continue;
            if (i < 0) {
                if (!st->selectedOnTop) break;
                i = st->selected;
            }
            if (!((oam[i * 4 + 3] & 0x80) ? st->showBehind : st->showAbove)) continue;
            int oy    = oam[i * 4 + 0];
            int ox    = oam[i * 4 + 1];
            int tile  = oam[i * 4 + 2];
            int flags = oam[i * 4 + 3];
            bool xflip = (flags & 0x20) != 0;
            bool yflip = (flags & 0x40) != 0;
            uint32 bank = (cgb && (flags & 0x08)) ? 0x2000u : 0u;
            const uint32 *pal = cgb ? cgbPal[flags & 7]
                                    : ((flags & 0x10) ? dmgObp1 : dmgObp0);
            int base = (h == 16) ? (tile & 0xFE) : tile;
            int sub_count = h / 8;
            for (int row = 0; row < sub_count; ++row) {
                int sub = base + (yflip ? (sub_count - 1 - row) : row);
                uint8 td[64];
                DecodeTileBytes8x8(&vram[bank + sub * 16], 2, td);
                GbBlitTileClipped(td, pal, st->tileBits, kSrcMax, kSrcMax, kSrcMax,
                                  ox, oy + row * 8, xflip, yflip);
            }
        }
        // Highlight the selected sprite.
        int s = st->selected;
        DrawRectOutline(st->tileBits, oam[s * 4 + 1], oam[s * 4 + 0], 8, h, 0xFFFFFF00u);
    }

    InvalidateRect(GetDlgItem(hDlg, IDC_GBSV_CANVAS), NULL, FALSE);
}

void UpdateSpriteInfo(HWND hDlg, GBSVState *st) {
    const uint8 *oam = S9xViewGBOAM();
    if (!oam) { SetDlgItemText(hDlg, IDC_GBSV_SPRITEINFO, _T("")); return; }
    bool cgb = S9xViewGBIsCgb();
    int s = st->selected;
    int oy = oam[s * 4 + 0], ox = oam[s * 4 + 1], tile = oam[s * 4 + 2], flags = oam[s * 4 + 3];
    TCHAR buf[200];
    if (cgb) {
        _sntprintf(buf, 200,
                   _L(_T("Sprite %d\nX %d Y %d (screen %d,%d)\nTile %d  flags 0x%02X\npal %d bank %d  %s%s%s")),
                   s, ox, oy, ox - 8, oy - 16, tile, flags, flags & 7, (flags >> 3) & 1,
                   (flags & 0x40) ? _T("Yflip ") : _T(""), (flags & 0x20) ? _T("Xflip ") : _T(""),
                   (flags & 0x80) ? _T("BGprio") : _T(""));
    } else {
        _sntprintf(buf, 200,
                   _L(_T("Sprite %d\nX %d Y %d (screen %d,%d)\nTile %d  flags 0x%02X\nOBP%d  %s%s%s")),
                   s, ox, oy, ox - 8, oy - 16, tile, flags, (flags >> 4) & 1,
                   (flags & 0x40) ? _T("Yflip ") : _T(""), (flags & 0x20) ? _T("Xflip ") : _T(""),
                   (flags & 0x80) ? _T("BGprio") : _T(""));
    }
    SetDlgItemText(hDlg, IDC_GBSV_SPRITEINFO, buf);
}

void HandleDrawItem(HWND hDlg, DRAWITEMSTRUCT *dis) {
    GBSVState *st = GetState(hDlg);
    if (!st || dis->CtlID != IDC_GBSV_CANVAS || !st->tileBmp) return;
    int w = dis->rcItem.right - dis->rcItem.left;
    int hh = dis->rcItem.bottom - dis->rcItem.top;
    FillViewerBackground(dis->hDC, dis->rcItem, ViewerBgBGRA(st->bgType, false));
    int scale = st->zoom < 1 ? 1 : st->zoom;
    int srcW = w / scale, srcH = hh / scale;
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

void PopulateZoom(HWND hCombo) {
    for (int i = 1; i <= 9; ++i) {
        TCHAR buf[8];
        _sntprintf(buf, 8, _T("%dx"), i);
        SendMessage(hCombo, CB_ADDSTRING, 0, (LPARAM)buf);
    }
    SendMessage(hCombo, CB_SETCURSEL, 0, 0);  // default 1x
}

void PopulateBg(HWND hCombo) {
    AddViewerBgColors(hCombo);
    SendMessage(hCombo, CB_SETCURSEL, VBG_TRANSPARENT, 0);
}

void ExportToPng(HWND hDlg) {
    GBSVState *st = GetState(hDlg);
    if (!st || !st->tileBits) return;
    bool savedVp = st->showViewport;
    st->showViewport = false;
    RedrawSprites(hDlg, true);
    TCHAR path[MAX_PATH];
    bool cancelled = false, ok = false;
    if (ShowSaveDialog(hDlg, path, MAX_PATH, _T("gb_sprites.png"),
                       _T("PNG Image (*.png)\0*.png\0All Files (*.*)\0*.*\0\0"), _T("png"))) {
        ok = WritePngFile(path, st->curSrcW, st->curSrcH, kSrcMax, st->tileBits);
    } else {
        cancelled = true;
    }
    st->showViewport = savedVp;
    RedrawSprites(hDlg);
    if (!cancelled && !ok)
        MessageBox(hDlg, _L(_T("Failed to save PNG")), _L(_T("Export")), MB_OK | MB_ICONERROR);
}

// The picture Export to PNG writes, for the clipboard and the marquee.
void WithExportPicture(HWND hDlg, const ViewerPictureUse &use) {
    GBSVState *st = GetState(hDlg);
    if (!st || !st->tileBits) return;
    bool savedVp = st->showViewport;
    st->showViewport = false;
    RedrawSprites(hDlg, true);
    use(ViewerPicture{ st->curSrcW, st->curSrcH, kSrcMax, st->tileBits });
    st->showViewport = savedVp;
    RedrawSprites(hDlg);
}

void CopyGBSpritesToClipboard(HWND hDlg) {
    WithExportPicture(hDlg, [hDlg](const ViewerPicture &p) {
        CopyViewerImage(hDlg, p.w, p.h, p.stride, p.bgra, "Sprite Viewer");
    });
}

INT_PTR CALLBACK DlgGBSpriteViewer(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    DebugViewerFrozenScope frozen(hDlg);
    if (msg == ViewerSaveMessage()) {   // the Save screenshot hotkey with this viewer in front
        ViewerMarqueeSave(GetDlgItem(hDlg, IDC_GBSV_CANVAS));
        SetWindowLongPtr(hDlg, DWLP_MSGRESULT, TRUE);
        return TRUE;
    }
    if (msg == ViewerCopyMessage()) {   // the Copy screenshot hotkey with this viewer in front
        if (!ViewerMarqueeCopy(GetDlgItem(hDlg, IDC_GBSV_CANVAS)))
            CopyGBSpritesToClipboard(hDlg);
        SetWindowLongPtr(hDlg, DWLP_MSGRESULT, TRUE);
        return TRUE;
    }
    switch (msg) {
    case WM_INITDIALOG: {
    	LocalizeDialog(hDlg);
        GBSVState *st = new GBSVState();
        const ViewerPrefs &pref = ViewerPref(VP_GB_SPRITE);
        st->zoom = pref.zoom >= 1 && pref.zoom <= 9 ? pref.zoom : 1;
        st->autoUpdate = true;
        st->rateMs = ViewerRateNearest(pref.rateMs);
        st->showViewport = pref.overlay;
        st->bgType = VBG_TRANSPARENT;
        st->selected = 0;
        st->showAbove = st->showBehind = true;
        st->selectedOnTop = false;
        st->viewX = st->viewY = 0;
        st->tileBmp = CreateBGRADib(kSrcMax, kSrcMax, &st->tileBits);
        st->curSrcW = st->curSrcH = 256;
        SetWindowLongPtr(hDlg, DWLP_USER, (LONG_PTR)st);

        PopulateZoom(GetDlgItem(hDlg, IDC_GBSV_ZOOM));
        PopulateBg(GetDlgItem(hDlg, IDC_GBSV_BGCOLOR));
        FillViewerRateCombo(GetDlgItem(hDlg, IDC_GBSV_RATE), st->rateMs);
        st->bgType = ViewerPrefComboIndex(GetDlgItem(hDlg, IDC_GBSV_BGCOLOR), pref.bg);
        SendDlgItemMessage(hDlg, IDC_GBSV_BGCOLOR, CB_SETCURSEL, st->bgType, 0);
        SendDlgItemMessage(hDlg, IDC_GBSV_ZOOM, CB_SETCURSEL, st->zoom - 1, 0);
        CheckDlgButton(hDlg, IDC_GBSV_AUTOUPDATE, BST_CHECKED);
        CheckDlgButton(hDlg, IDC_GBSV_VIEWPORT, st->showViewport ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hDlg, IDC_GBSV_SHOW_ABOVE, BST_CHECKED);
        CheckDlgButton(hDlg, IDC_GBSV_SHOW_BEHIND, BST_CHECKED);
        SetDlgItemInt(hDlg, IDC_GBSV_INDEX, st->selected, FALSE);
        SendDlgItemMessage(hDlg, IDC_GBSV_INDEX_SPIN, UDM_SETRANGE, 0, MAKELPARAM(39, 0));
        SendDlgItemMessage(hDlg, IDC_GBSV_INDEX_SPIN, UDM_SETPOS, 0, MAKELPARAM(st->selected, 0));

        DebugViewers_Register(hDlg, &st->autoUpdate, &st->frozen, &st->rateMs);
        AttachControlTips(hDlg, IDD_GB_SPRITE_VIEWER);
        InstallDragPan(GetDlgItem(hDlg, IDC_GBSV_CANVAS),
                       &st->viewX, &st->viewY, &st->zoom, &st->curSrcW, &st->curSrcH, IDC_GBSV_ZOOM);
        InstallViewerMarquee(GetDlgItem(hDlg, IDC_GBSV_CANVAS), WithExportPicture, "Sprite Viewer", _T("gb_sprites.png"));
        RedrawSprites(hDlg);
        UpdateSpriteInfo(hDlg, st);
        return TRUE;
    }

    case WM_DRAWITEM:
        HandleDrawItem(hDlg, (DRAWITEMSTRUCT *)lParam);
        return TRUE;

    case WM_USER_VIEWER_REFRESH: {
        GBSVState *st = GetState(hDlg);
        RedrawSprites(hDlg);
        if (st) UpdateSpriteInfo(hDlg, st);
        return TRUE;
    }

    case WM_CONTEXTMENU: {
        HWND hCanvas = GetDlgItem(hDlg, IDC_GBSV_CANVAS);
        if ((HWND)wParam != hCanvas) break;
        int x = (short)LOWORD(lParam), y = (short)HIWORD(lParam);
        if (x == -1 && y == -1) { RECT rc; GetWindowRect(hCanvas, &rc); x = rc.left + 20; y = rc.top + 20; }
        HMENU hMenu = CreatePopupMenu();
        AppendMenu(hMenu, MF_STRING, 1, _L(_T("Export to PNG...")));
        AppendMenu(hMenu, MF_STRING, 2, _L(_T("Copy to Clipboard")));
        int cmd = TrackPopupMenu(hMenu, TPM_LEFTALIGN | TPM_RIGHTBUTTON | TPM_RETURNCMD, x, y, 0, hDlg, NULL);
        DestroyMenu(hMenu);
        if (cmd == 1 && !ViewerMarqueeExport(hCanvas)) ExportToPng(hDlg);
        else if (cmd == 2 && !ViewerMarqueeCopy(hCanvas)) CopyGBSpritesToClipboard(hDlg);
        return TRUE;
    }

    case WM_COMMAND: {
        GBSVState *st = GetState(hDlg);
        if (!st) break;
        WORD id = LOWORD(wParam), code = HIWORD(wParam);
        switch (id) {
        case IDC_GBSV_ZOOM:
            if (code == CBN_SELCHANGE) {
                int sel = (int)SendDlgItemMessage(hDlg, IDC_GBSV_ZOOM, CB_GETCURSEL, 0, 0);
                if (sel >= 0) { st->zoom = ViewerPref(VP_GB_SPRITE).zoom = sel + 1; InvalidateRect(GetDlgItem(hDlg, IDC_GBSV_CANVAS), NULL, FALSE); }
            }
            return TRUE;
        case IDC_GBSV_AUTOUPDATE:
            st->autoUpdate = (IsDlgButtonChecked(hDlg, IDC_GBSV_AUTOUPDATE) == BST_CHECKED);
            if (!st->autoUpdate)   // freeze on the current frame
                SendMessage(hDlg, WM_COMMAND, IDC_GBSV_REFRESH, 0);
            return TRUE;
        case IDC_GBSV_BGCOLOR:
            if (code == CBN_SELCHANGE) {
                int sel = (int)SendDlgItemMessage(hDlg, IDC_GBSV_BGCOLOR, CB_GETCURSEL, 0, 0);
                if (sel >= 0) { st->bgType = ViewerPref(VP_GB_SPRITE).bg = sel; RedrawSprites(hDlg); }
            }
            return TRUE;
        case IDC_GBSV_VIEWPORT:
            st->showViewport = ViewerPref(VP_GB_SPRITE).overlay = (IsDlgButtonChecked(hDlg, IDC_GBSV_VIEWPORT) == BST_CHECKED);
            RedrawSprites(hDlg);
            return TRUE;
        case IDC_GBSV_RATE:
            if (code == CBN_SELCHANGE)
                st->rateMs = ViewerPref(VP_GB_SPRITE).rateMs = ViewerRateFromCombo(GetDlgItem(hDlg, IDC_GBSV_RATE));
            return TRUE;
        case IDC_GBSV_SHOW_ABOVE:
        case IDC_GBSV_SHOW_BEHIND:
        case IDC_GBSV_SELECTED_TOP:
            st->showAbove     = (IsDlgButtonChecked(hDlg, IDC_GBSV_SHOW_ABOVE)    == BST_CHECKED);
            st->showBehind    = (IsDlgButtonChecked(hDlg, IDC_GBSV_SHOW_BEHIND)   == BST_CHECKED);
            st->selectedOnTop = (IsDlgButtonChecked(hDlg, IDC_GBSV_SELECTED_TOP) == BST_CHECKED);
            RedrawSprites(hDlg);
            return TRUE;
        case IDC_GBSV_REFRESH:
            if (!st->autoUpdate) S9xViewFreeze(st->frozen);   // Refresh takes the current frame
            RedrawSprites(hDlg);
            UpdateSpriteInfo(hDlg, st);
            return TRUE;
        case IDC_GBSV_INDEX:
            if (code == EN_CHANGE) {
                BOOL ok = FALSE;
                int v = (int)GetDlgItemInt(hDlg, IDC_GBSV_INDEX, &ok, FALSE);
                if (ok) {
                    if (v < 0) v = 0;
                    if (v > 39) v = 39;
                    if (v != st->selected) { st->selected = v; RedrawSprites(hDlg); UpdateSpriteInfo(hDlg, st); }
                }
            }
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
        GBSVState *st = GetState(hDlg);
        UninstallDragPan(GetDlgItem(hDlg, IDC_GBSV_CANVAS));
        DebugViewers_Unregister(hDlg);
        if (st) {
            if (st->tileBmp) DeleteObject(st->tileBmp);
            delete st;
            SetWindowLongPtr(hDlg, DWLP_USER, 0);
        }
        gGBSpriteViewerHWND = NULL;
        return TRUE;
    }
    }
    return FALSE;
}

} // anonymous namespace

HWND WinCreateGBSpriteViewerDialog(HWND owner) {
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_UPDOWN_CLASS };
    InitCommonControlsEx(&icc);
    gGBSpriteViewerHWND = CreateDialog(g_hInst, MAKEINTRESOURCE(IDD_GB_SPRITE_VIEWER), owner, DlgGBSpriteViewer);
    return gGBSpriteViewerHWND;
}

void WinShowGBSpriteViewerDialog() {
    ToolWindows_Show(TOOL_GB_SPRITE_VIEWER);
}
