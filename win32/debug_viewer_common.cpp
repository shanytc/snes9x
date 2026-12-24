#include "debug_viewer_common.h"
#include "debug_viewer_marquee.h"
#include "wlocale.h"
#include "../snes9x.h"
#include "../memmap.h"
#include "../ppu.h"
#include "../sa1.h"
#include "../common/video/viewer_source.hpp"

#include <math.h>
#include <stdlib.h>
#include <tchar.h>
#include <vector>

namespace {

std::vector<ViewerEntry> g_viewers;

// SNES 2bpp planar: each 8x8 tile is 16 bytes. Byte pair (p0,p1) encodes 8 pixels:
//   pixel[x] bit0 = (p0 >> (7-x)) & 1, bit1 = (p1 >> (7-x)) & 1
// 4bpp: first 16 bytes are planes 0/1 (like 2bpp), next 16 bytes are planes 2/3.
// 8bpp: 64 bytes, plane pairs interleaved every 16 bytes (planes 0/1, 2/3, 4/5, 6/7).
void Decode2bppRow(const uint8 *p0p1, uint8 out[8]) {
    uint8 b0 = p0p1[0], b1 = p0p1[1];
    for (int x = 0; x < 8; ++x) {
        int bit = 7 - x;
        uint8 c = ((b0 >> bit) & 1) | (((b1 >> bit) & 1) << 1);
        out[x] = c;
    }
}

} // anonymous namespace

void DecodeTileBytes8x8(const uint8 *tileBytes, int bpp, uint8 out[64]) {
    for (int y = 0; y < 8; ++y) {
        uint8 row0[8] = {0};
        Decode2bppRow(&tileBytes[y * 2], row0);

        if (bpp == 2) {
            for (int x = 0; x < 8; ++x) out[y * 8 + x] = row0[x];
            continue;
        }

        uint8 row23[8] = {0};
        Decode2bppRow(&tileBytes[16 + y * 2], row23);

        if (bpp == 4) {
            for (int x = 0; x < 8; ++x)
                out[y * 8 + x] = row0[x] | (row23[x] << 2);
            continue;
        }

        uint8 row45[8] = {0}, row67[8] = {0};
        Decode2bppRow(&tileBytes[32 + y * 2], row45);
        Decode2bppRow(&tileBytes[48 + y * 2], row67);
        for (int x = 0; x < 8; ++x) {
            out[y * 8 + x] = row0[x] | (row23[x] << 2) |
                             (row45[x] << 4) | (row67[x] << 6);
        }
    }
}

void DecodeTile8x8(uint32 vramByteAddr, int bpp, uint8 out[64]) {
    const uint8 *vram = S9xViewVRAM();
    uint8 buf[64];
    int bytes = (bpp == 2) ? 16 : (bpp == 4) ? 32 : 64;
    for (int i = 0; i < bytes; ++i)
        buf[i] = vram[(vramByteAddr + i) & 0xFFFF];
    DecodeTileBytes8x8(buf, bpp, out);
}

// Walk a CPU-style memory map (Memory.Map or SA1.Map) to read a single byte
// without side effects. Ported from the private S9xDebugGetByte in debug.cpp.
static uint8 ReadViaMap(uint8 * const *map, uint32 addr) {
    addr &= 0xFFFFFF;
    int block = addr >> MEMMAP_SHIFT;
    uint8 *p = map[block];
    if (p >= (uint8 *)CMemory::MAP_LAST) {
        return S9xViewByte(p + (addr & 0xFFFF));
    }
    switch ((pint)p) {
    case CMemory::MAP_LOROM_SRAM:
    case CMemory::MAP_SA1RAM:
        if (!Memory.SRAMMask) return 0;
        return S9xViewByte(&Memory.SRAM[((((addr & 0xff0000) >> 1) | (addr & 0x7fff)) & Memory.SRAMMask)]);
    case CMemory::MAP_HIROM_SRAM:
    case CMemory::MAP_RONLY_SRAM:
        if (!Memory.SRAMMask) return 0;
        return S9xViewByte(&Memory.SRAM[((((addr & 0x7fff) - 0x6000 + ((addr & 0xf0000) >> 3))) & Memory.SRAMMask)]);
    case CMemory::MAP_BWRAM:
        return S9xViewByte(&S9xViewBWRAM()[(addr & 0x7fff) - 0x6000]);
    default:
        return 0;
    }
}

uint8 ReadTileSourceByte(int source, uint32 addr) {
    switch (source) {
    case TILE_SRC_VRAM:
        return S9xViewVRAM()[addr & 0xFFFF];

    case TILE_SRC_CPU_BUS:
        return ReadViaMap(S9xViewMap(), addr);

    case TILE_SRC_CART_ROM: {
        if (Memory.CalculatedSize == 0) return 0;
        return Memory.ROM[addr % Memory.CalculatedSize];
    }

    case TILE_SRC_CART_RAM:
        if (!Memory.SRAMMask) return 0;
        return S9xViewByte(&Memory.SRAM[addr & Memory.SRAMMask]);

    case TILE_SRC_SA1_BUS:
        if (!Settings.SA1) return 0;
        return ReadViaMap(S9xViewSA1Map(), addr);

    case TILE_SRC_SFX_BUS:
        // SuperFX shares the CPU memory map; use it as a best-effort source.
        if (!Settings.SuperFX) return 0;
        return ReadViaMap(S9xViewMap(), addr);
    }
    return 0;
}

uint32 TileSourceSize(int source) {
    switch (source) {
    case TILE_SRC_VRAM:     return 0x10000;
    case TILE_SRC_CPU_BUS:  return 0x1000000;
    case TILE_SRC_CART_ROM: return Memory.CalculatedSize;
    case TILE_SRC_CART_RAM: return Memory.SRAMMask ? (Memory.SRAMMask + 1u) : 0;
    case TILE_SRC_SA1_BUS:  return Settings.SA1 ? 0x1000000u : 0;
    case TILE_SRC_SFX_BUS:  return Settings.SuperFX ? 0x1000000u : 0;
    }
    return 0;
}

bool TileSourceAvailable(int source) {
    switch (source) {
    case TILE_SRC_VRAM:     return true;
    case TILE_SRC_CPU_BUS:  return Memory.CalculatedSize > 0;
    case TILE_SRC_CART_ROM: return Memory.CalculatedSize > 0;
    case TILE_SRC_CART_RAM: return Memory.SRAMMask > 0;
    case TILE_SRC_SA1_BUS:  return Settings.SA1 != 0;
    case TILE_SRC_SFX_BUS:  return Settings.SuperFX != 0;
    }
    return false;
}

void DecodeMode7Tile8x8(uint32 tileIndex, uint8 out[64]) {
    // Mode 7 packs char data in even bytes, screen data in odd. Each tile
    // is 64 bytes of char data (8 rows * 8 bytes at even offsets).
    // Tile N lives at VRAM byte offset (N * 128) with pixels at (offset + pixel*2).
    const uint8 *vram = S9xViewVRAM();
    uint32 base = (tileIndex * 128) & 0xFFFF;
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            out[y * 8 + x] = vram[(base + y * 16 + x * 2) & 0xFFFF];
        }
    }
}

void SnapshotPaletteBGRA(uint32 outBGRA[256]) {
    for (int i = 0; i < 256; ++i) {
        uint16 bgr = S9xViewPPU().CGDATA[i];
        uint32 r = (bgr & 0x001F);
        uint32 g = (bgr & 0x03E0) >> 5;
        uint32 b = (bgr & 0x7C00) >> 10;
        // 5-bit to 8-bit with the low-3-bit replicate trick.
        r = (r << 3) | (r >> 2);
        g = (g << 3) | (g >> 2);
        b = (b << 3) | (b >> 2);
        outBGRA[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
}

void BlitTile8x8BGRA(const uint8 tile[64], const uint32 palBGRA[256],
                     int paletteOffset, int tileIndexMask,
                     uint32 *dstBGRA, int dstStridePixels,
                     int dstX, int dstY, bool hflip, bool vflip) {
    // Index 0 is transparent — leave the destination pixel untouched so the
    // caller's pre-fill (usually palette[0], the SNES backdrop) shows through.
    // This matches bsnes-plus BaseRenderer::draw8pxTile behaviour.
    for (int y = 0; y < 8; ++y) {
        int srcY = vflip ? (7 - y) : y;
        uint32 *dstRow = dstBGRA + (dstY + y) * dstStridePixels + dstX;
        for (int x = 0; x < 8; ++x) {
            int srcX = hflip ? (7 - x) : x;
            int idx = tile[srcY * 8 + srcX];
            if (tileIndexMask) idx &= tileIndexMask;
            if (idx == 0) continue;
            int palIdx = (paletteOffset + idx) & 0xFF;
            dstRow[x] = palBGRA[palIdx];
        }
    }
}

HBITMAP CreateBGRADib(int width, int height, uint32 **outBits) {
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void *bits = nullptr;
    HBITMAP hbm = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (outBits) *outBits = (uint32 *)bits;
    return hbm;
}

void DebugViewers_Register(HWND hDlg, bool *autoUpdateFlag, const ViewerFrozen *frozen, const int *rateMs) {
    ViewerEntry e{ hDlg, autoUpdateFlag, frozen, rateMs, 0 };
    g_viewers.push_back(e);
}

DebugViewerFrozenScope::DebugViewerFrozenScope(HWND hDlg) : prev(S9xViewFrozenSlot()) {
    const ViewerFrozen *f = nullptr;
    for (const auto &e : g_viewers)
        if (e.hDlg == hDlg) {
            if (e.autoUpdateFlag && !*e.autoUpdateFlag) f = e.frozen;
            break;
        }
    S9xViewFrozenSlot() = f;
}

DebugViewerFrozenScope::~DebugViewerFrozenScope() {
    S9xViewFrozenSlot() = prev;
}

void DebugViewers_Unregister(HWND hDlg) {
    for (auto it = g_viewers.begin(); it != g_viewers.end(); ++it) {
        if (it->hDlg == hDlg) {
            g_viewers.erase(it);
            return;
        }
    }
}

// Not on screen (a tab behind another, or minimized): no redraw each frame.
static bool ViewerOnScreen(HWND hDlg) {
    return IsWindowVisible(hDlg) && !IsIconic(GetAncestor(hDlg, GA_ROOT));
}

void DebugViewers_OnFrame() {
    const DWORD now = GetTickCount();
    for (auto &e : g_viewers) {
        if (e.autoUpdateFlag && *e.autoUpdateFlag && IsWindow(e.hDlg) && ViewerOnScreen(e.hDlg)) {
            if (e.rateMs && *e.rateMs > 0) {
                if (e.lastTick && now - e.lastTick < (DWORD)*e.rateMs) continue;
                e.lastTick = now ? now : 1;
            }
            PostMessage(e.hDlg, WM_USER_VIEWER_REFRESH, 0, 0);
        }
    }
}

void DebugViewers_RefreshIfLive(HWND hDlg) {
    for (const auto &e : g_viewers)
        if (e.hDlg == hDlg && e.autoUpdateFlag && *e.autoUpdateFlag)
            PostMessage(e.hDlg, WM_USER_VIEWER_REFRESH, 0, 0);
}

namespace {

const int kRates[] = { 0, 250, 500, 1000, 2000 };
const TCHAR *const kRateNames[] = { _T("Every frame"), _T("0.25s"), _T("0.5s"), _T("1s"), _T("2s") };

ViewerPrefs g_prefs[VP_COUNT] = {
    { 3, false, 0, 0, false, false, false },     // SNES Tile Viewer
    { 1, false, 0, 0, false, false, false },     // SNES Tilemap Viewer
    { 1, false, 0, 1000, false, false, true },   // SNES Sprite Viewer: screen outline
    { 3, false, 0, 0, false, false, false },     // GB Tile Viewer
    { 1, false, 0, 0, false, false, true },      // GB Tilemap Viewer: viewport
    { 1, false, 0, 0, false, false, true },      // GB Sprite Viewer: screen
};

} // namespace

int ViewerRateNearest(int rateMs) {
    int best = 0;
    for (int i = 1; i < (int)(sizeof(kRates) / sizeof(kRates[0])); ++i)
        if (abs(kRates[i] - rateMs) < abs(kRates[best] - rateMs)) best = i;
    return kRates[best];
}

void FillViewerRateCombo(HWND hCombo, int rateMs) {
    SendMessage(hCombo, CB_RESETCONTENT, 0, 0);
    int sel = 0;
    for (int i = 0; i < (int)(sizeof(kRates) / sizeof(kRates[0])); ++i) {
        SendMessage(hCombo, CB_ADDSTRING, 0, (LPARAM)_L(kRateNames[i]));
        if (kRates[i] == ViewerRateNearest(rateMs)) sel = i;
    }
    SendMessage(hCombo, CB_SETCURSEL, sel, 0);
}

int ViewerRateFromCombo(HWND hCombo) {
    int sel = (int)SendMessage(hCombo, CB_GETCURSEL, 0, 0);
    return sel >= 0 && sel < (int)(sizeof(kRates) / sizeof(kRates[0])) ? kRates[sel] : 0;
}

ViewerPrefs &ViewerPref(int id) {
    return g_prefs[id >= 0 && id < VP_COUNT ? id : 0];
}

int ViewerPrefComboIndex(HWND hCombo, int index) {
    int count = (int)SendMessage(hCombo, CB_GETCOUNT, 0, 0);
    return index >= 0 && index < count ? index : 0;
}

namespace {

struct DragPanState {
    bool dragging;
    int  dragStartX, dragStartY;
    int  dragViewX,  dragViewY;
    int *viewX;
    int *viewY;
    int *scale;
    int *maxX;
    int *maxY;
    WNDPROC origProc;
    int  barSrc[2], barVis[2], barPos[2];   // last values given to SB_HORZ / SB_VERT
    bool syncing;
    int  zoomComboId;   // the dialog's 1x..9x combo, 0 = none
    int  wheelZoom;     // Ctrl+wheel delta short of a notch
};

const int kScrollLine = 8;   // one tile, in source pixels

int PanScale(const DragPanState *ps) {
    return (ps->scale && *ps->scale > 0) ? *ps->scale : 1;
}

// Clamps the view to the source and shows a bar on each axis that doesn't fit.
void SyncScrollBars(HWND hWnd, DragPanState *ps) {
    if (ps->syncing) return;
    ps->syncing = true;
    int sc = PanScale(ps);
    // A bar that appears shrinks the client, which can call for the other one.
    for (int pass = 0; pass < 3; ++pass) {
        RECT rc; GetClientRect(hWnd, &rc);
        for (int bar = 0; bar < 2; ++bar) {
            int *pos = bar == 0 ? ps->viewX : ps->viewY;
            int *max = bar == 0 ? ps->maxX : ps->maxY;
            int src = max && *max > 0 ? *max : 0;
            int vis = (bar == 0 ? rc.right : rc.bottom) / sc;
            if (vis < 1) vis = 1;
            int top = src > vis ? src - vis : 0;
            if (*pos > top) *pos = top;
            if (*pos < 0) *pos = 0;
            if (src == ps->barSrc[bar] && vis == ps->barVis[bar] && *pos == ps->barPos[bar])
                continue;
            ps->barSrc[bar] = src;
            ps->barVis[bar] = vis;
            ps->barPos[bar] = *pos;
            SCROLLINFO si = { sizeof(si), SIF_RANGE | SIF_PAGE | SIF_POS };
            si.nMin = 0;
            si.nMax = src > 0 ? src - 1 : 0;
            si.nPage = (UINT)vis;   // a page that covers the range hides the bar
            si.nPos = *pos;
            SetScrollInfo(hWnd, bar == 0 ? SB_HORZ : SB_VERT, &si, TRUE);
        }
        RECT after; GetClientRect(hWnd, &after);
        if (after.right == rc.right && after.bottom == rc.bottom) break;
    }
    ps->syncing = false;
}

void ScrollViewTo(HWND hWnd, DragPanState *ps, int bar, int pos) {
    int *view = bar == 0 ? ps->viewX : ps->viewY;
    if (pos == *view) return;
    *view = pos;
    SyncScrollBars(hWnd, ps);   // clamps
    InvalidateRect(hWnd, NULL, FALSE);
}

// Ctrl+wheel: picks the zoom in the dialog's combo, so its own handler runs, and keeps
// the source pixel under (cx, cy) where it is.
void ZoomAt(HWND hWnd, DragPanState *ps, int zoom, int cx, int cy) {
    HWND dlg = GetParent(hWnd);
    HWND combo = ps->zoomComboId ? GetDlgItem(dlg, ps->zoomComboId) : NULL;
    int maxZoom = combo ? (int)SendMessage(combo, CB_GETCOUNT, 0, 0) : 9;
    zoom = zoom < 1 ? 1 : zoom > maxZoom ? maxZoom : zoom;
    int old = PanScale(ps);
    if (zoom == old || zoom < 1) return;
    double sx = *ps->viewX + (double)cx / old, sy = *ps->viewY + (double)cy / old;
    if (combo) {
        SendMessage(combo, CB_SETCURSEL, zoom - 1, 0);
        SendMessage(dlg, WM_COMMAND, MAKEWPARAM(ps->zoomComboId, CBN_SELCHANGE), (LPARAM)combo);
    } else if (ps->scale) {
        *ps->scale = zoom;
    }
    *ps->viewX = (int)floor(sx - (double)cx / zoom + 0.5);
    *ps->viewY = (int)floor(sy - (double)cy / zoom + 0.5);
    SyncScrollBars(hWnd, ps);   // clamps
    InvalidateRect(hWnd, NULL, FALSE);
}

LRESULT CALLBACK DragPanWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    DragPanState *ps = (DragPanState *)GetWindowLongPtr(hWnd, GWLP_USERDATA);
    if (!ps) return DefWindowProc(hWnd, msg, wParam, lParam);
    DebugViewerFrozenScope frozen(GetParent(hWnd));   // the marquee's picture reads

    // The viewers change zoom and source size on their own; catch up here.
    if (msg == WM_PAINT) SyncScrollBars(hWnd, ps);
    LRESULT marqueeResult;
    if (ViewerMarqueeHook(hWnd, msg, wParam, lParam, &marqueeResult))
        return marqueeResult;

    switch (msg) {
    case WM_SIZE:   // the window around it was resized: new bars, all of it redrawn
        SyncScrollBars(hWnd, ps);
        InvalidateRect(hWnd, NULL, FALSE);
        break;
    // A SS_NOTIFY static answers HTCLIENT over its scrollbars and turns a
    // press on them into STN_CLICKED, so the bars need the default handling.
    case WM_NCHITTEST: {
        LRESULT hit = DefWindowProc(hWnd, msg, wParam, lParam);
        if (hit == HTHSCROLL || hit == HTVSCROLL) return hit;
        break;
    }
    case WM_NCLBUTTONDOWN:
    case WM_NCLBUTTONDBLCLK:
        if (wParam == HTHSCROLL || wParam == HTVSCROLL)
            return DefWindowProc(hWnd, msg, wParam, lParam);
        break;
    case WM_SYSCOMMAND:
        if ((wParam & 0xFFF0) == SC_HSCROLL || (wParam & 0xFFF0) == SC_VSCROLL)
            return DefWindowProc(hWnd, msg, wParam, lParam);
        break;

    case WM_HSCROLL:
    case WM_VSCROLL: {
        int bar = msg == WM_HSCROLL ? 0 : 1;
        SCROLLINFO si = { sizeof(si), SIF_ALL };
        GetScrollInfo(hWnd, bar == 0 ? SB_HORZ : SB_VERT, &si);
        int pos = bar == 0 ? *ps->viewX : *ps->viewY;
        switch (LOWORD(wParam)) {
        case SB_LINEUP:        pos -= kScrollLine; break;
        case SB_LINEDOWN:      pos += kScrollLine; break;
        case SB_PAGEUP:        pos -= (int)si.nPage; break;
        case SB_PAGEDOWN:      pos += (int)si.nPage; break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION: pos = si.nTrackPos; break;
        case SB_TOP:           pos = 0; break;
        case SB_BOTTOM:        pos = si.nMax; break;
        default:               return 0;
        }
        ScrollViewTo(hWnd, ps, bar, pos);
        return 0;
    }

    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL: {
        if (msg == WM_MOUSEWHEEL && (GET_KEYSTATE_WPARAM(wParam) & MK_CONTROL)) {   // zoom
            ps->wheelZoom += GET_WHEEL_DELTA_WPARAM(wParam);
            int notches = ps->wheelZoom / WHEEL_DELTA;
            ps->wheelZoom -= notches * WHEEL_DELTA;
            if (notches) {
                POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };   // screen
                ScreenToClient(hWnd, &pt);
                ZoomAt(hWnd, ps, PanScale(ps) + notches, pt.x, pt.y);
            }
            return 0;
        }
        // Wheel scrolls down, Shift+wheel or tilt scrolls across.
        int bar = (msg == WM_MOUSEHWHEEL || (GET_KEYSTATE_WPARAM(wParam) & MK_SHIFT)) ? 0 : 1;
        if (ps->barSrc[bar] <= ps->barVis[bar]) break;   // nothing to scroll: the dialog's
        int delta = GET_WHEEL_DELTA_WPARAM(wParam);
        if (msg == WM_MOUSEWHEEL) delta = -delta;   // wheel up scrolls back
        int step = delta * 3 * kScrollLine / WHEEL_DELTA;
        if (step == 0) step = delta > 0 ? 1 : -1;
        ScrollViewTo(hWnd, ps, bar, (bar == 0 ? *ps->viewX : *ps->viewY) + step);
        return 0;
    }

    case WM_LBUTTONDOWN: {
        // Not from the corner square between the two scrollbars.
        RECT rc; GetClientRect(hWnd, &rc);
        POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
        if (!PtInRect(&rc, pt)) return 0;
        ps->dragging = true;
        ps->dragStartX = (short)LOWORD(lParam);
        ps->dragStartY = (short)HIWORD(lParam);
        ps->dragViewX  = *ps->viewX;
        ps->dragViewY  = *ps->viewY;
        SetCapture(hWnd);
        SetCursor(LoadCursor(NULL, IDC_SIZEALL));
        return 0;
    }

    case WM_MOUSEMOVE:
        if (ps->dragging) {
            int mx = (short)LOWORD(lParam);
            int my = (short)HIWORD(lParam);
            int dx = mx - ps->dragStartX;
            int dy = my - ps->dragStartY;
            int sc = (ps->scale && *ps->scale > 0) ? *ps->scale : 1;
            int nx = ps->dragViewX - dx / sc;
            int ny = ps->dragViewY - dy / sc;

            // Clamp so you can't pan past the end of the source: the lower
            // right edge should align with the lower right of the canvas.
            RECT rc; GetClientRect(hWnd, &rc);
            int visW = (rc.right / sc);
            int visH = (rc.bottom / sc);
            int maxXv = (ps->maxX && *ps->maxX > visW) ? (*ps->maxX - visW) : 0;
            int maxYv = (ps->maxY && *ps->maxY > visH) ? (*ps->maxY - visH) : 0;
            if (nx < 0) nx = 0;
            if (ny < 0) ny = 0;
            if (nx > maxXv) nx = maxXv;
            if (ny > maxYv) ny = maxYv;
            *ps->viewX = nx;
            *ps->viewY = ny;
            InvalidateRect(hWnd, NULL, FALSE);
        }
        return 0;

    case WM_LBUTTONUP:
        if (ps->dragging) {
            ps->dragging = false;
            ReleaseCapture();
        }
        return 0;

    case WM_SETCURSOR:
        if (ps->dragging) {
            SetCursor(LoadCursor(NULL, IDC_SIZEALL));
            return TRUE;
        }
        break;
    }
    return CallWindowProc(ps->origProc, hWnd, msg, wParam, lParam);
}

} // anonymous namespace

void InstallDragPan(HWND canvas, int *viewX, int *viewY,
                    int *scale, int *maxX, int *maxY, int zoomComboId) {
    DragPanState *ps = new DragPanState();
    ps->dragging = false;
    ps->dragStartX = ps->dragStartY = 0;
    ps->dragViewX = ps->dragViewY = 0;
    ps->viewX = viewX;
    ps->viewY = viewY;
    ps->scale = scale;
    ps->maxX = maxX;
    ps->maxY = maxY;
    for (int bar = 0; bar < 2; ++bar)
        ps->barSrc[bar] = ps->barVis[bar] = ps->barPos[bar] = -1;
    ps->syncing = false;
    ps->zoomComboId = zoomComboId;
    ps->wheelZoom = 0;
    ps->origProc = (WNDPROC)GetWindowLongPtr(canvas, GWLP_WNDPROC);
    SetWindowLongPtr(canvas, GWLP_USERDATA, (LONG_PTR)ps);
    SetWindowLongPtr(canvas, GWLP_WNDPROC, (LONG_PTR)DragPanWndProc);
}

void UninstallDragPan(HWND canvas) {
    DragPanState *ps = (DragPanState *)GetWindowLongPtr(canvas, GWLP_USERDATA);
    if (!ps) return;
    ViewerMarqueeRemove(canvas);
    SetWindowLongPtr(canvas, GWLP_WNDPROC, (LONG_PTR)ps->origProc);
    SetWindowLongPtr(canvas, GWLP_USERDATA, 0);
    delete ps;
}

bool GetDragPanView(HWND canvas, ViewerView *out) {
    if (GetWindowLongPtr(canvas, GWLP_WNDPROC) != (LONG_PTR)DragPanWndProc) return false;
    DragPanState *ps = (DragPanState *)GetWindowLongPtr(canvas, GWLP_USERDATA);
    if (!ps) return false;
    *out = { ps->viewX, ps->viewY, ps->scale, ps->maxX, ps->maxY };
    return true;
}

bool ParseHex(const TCHAR *text, uint32 *out) {
    while (*text == _T(' ') || *text == _T('\t')) ++text;
    if (text[0] == _T('0') && (text[1] == _T('x') || text[1] == _T('X')))
        text += 2;
    else if (text[0] == _T('$'))
        text += 1;
    if (!*text) return false;
    uint32 v = 0;
    while (*text) {
        TCHAR c = *text++;
        uint32 d;
        if (c >= _T('0') && c <= _T('9')) d = c - _T('0');
        else if (c >= _T('a') && c <= _T('f')) d = 10 + c - _T('a');
        else if (c >= _T('A') && c <= _T('F')) d = 10 + c - _T('A');
        else return false;
        v = (v << 4) | d;
        if (v > 0xFFFFFFFFu) return false;
    }
    *out = v;
    return true;
}

void AddViewerBgColors(HWND hCombo) {
    static const TCHAR *const names[VBG_COUNT] = {
        _T("Transparent"), _T("Magenta"), _T("Cyan"), _T("White"), _T("Black")
    };
    for (int i = 0; i < VBG_COUNT; ++i)
        SendMessage(hCombo, CB_ADDSTRING, 0, (LPARAM)_L(names[i]));
}

uint32 ViewerBgBGRA(int vbg, bool forExport) {
    switch (vbg) {
    case VBG_MAGENTA: return 0xFFFF00FFu;
    case VBG_CYAN:    return 0xFF00FFFFu;
    case VBG_WHITE:   return 0xFFFFFFFFu;
    case VBG_BLACK:   return 0xFF000000u;
    }
    return forExport ? 0x00000000u : 0xFF303030u;
}

void FillViewerBackground(HDC dc, const RECT &rc, uint32 bgra) {
    HBRUSH brush = CreateSolidBrush(RGB((bgra >> 16) & 0xFF, (bgra >> 8) & 0xFF, bgra & 0xFF));
    FillRect(dc, &rc, brush);
    DeleteObject(brush);
}
