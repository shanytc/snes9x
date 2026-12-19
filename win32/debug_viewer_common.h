#ifndef DEBUG_VIEWER_COMMON_H
#define DEBUG_VIEWER_COMMON_H

#include <windows.h>
#include "port.h"
#include "control_tips.h"

#define WM_USER_VIEWER_REFRESH  (WM_USER + 0x201)

// Decode one 8x8 SNES tile from VRAM at byte offset vramByteAddr into
// a 64-byte palette-index array laid out row-major (y*8 + x).
// bpp must be 2, 4, or 8. Address is wrapped to 16-bit (VRAM is 64KB).
void DecodeTile8x8(uint32 vramByteAddr, int bpp, uint8 out[64]);

// Decode one 8x8 tile from an already-collected byte buffer.
// buffer must hold at least bytesPerTile(bpp) bytes (16/32/64 for 2/4/8bpp).
void DecodeTileBytes8x8(const uint8 *tileBytes, int bpp, uint8 out[64]);

// Tile data source. Mirrors bsnes-plus TileRenderer::Source.
enum TileSource {
    TILE_SRC_VRAM = 0,
    TILE_SRC_CPU_BUS,
    TILE_SRC_CART_ROM,
    TILE_SRC_CART_RAM,
    TILE_SRC_SA1_BUS,
    TILE_SRC_SFX_BUS,
    TILE_SRC_COUNT
};

// Read one byte from a tile source without side effects.
// Returns 0 when the source is unavailable (e.g. SA1 bus on a non-SA1 ROM).
uint8 ReadTileSourceByte(int source, uint32 addr);

// Largest valid byte address for the given source (inclusive upper bound + 1).
uint32 TileSourceSize(int source);

// True when this source currently has usable data (ROM loaded, SA1/SFX chip
// present, etc.).
bool TileSourceAvailable(int source);

// Decode one 8x8 Mode 7 tile: tile bytes live at even VRAM bytes only,
// character base is implicit (tileIndex * 128 covers 8 rows * 8 pixels * 2 bytes).
void DecodeMode7Tile8x8(uint32 tileIndex, uint8 out[64]);

// Snapshot current CGRAM as top-down BGRA8 (0xAARRGGBB-compatible for GDI DIB).
// No brightness/fade applied so viewer shows true palette.
void SnapshotPaletteBGRA(uint32 outBGRA[256]);

// Composite an 8x8 decoded tile into a BGRA canvas at (dstX, dstY) on a
// row-stride 'dstStridePixels'. paletteOffset is added to each tile index
// before indexing palBGRA; index 0 is drawn transparent only when drawTransparentAsZero
// is false — otherwise index 0 is treated as a true zero color.
// If tileIndexMask is non-zero it's AND'd with the final palette index (e.g. 0x0F for 4bpp).
void BlitTile8x8BGRA(const uint8 tile[64], const uint32 palBGRA[256],
                     int paletteOffset, int tileIndexMask,
                     uint32 *dstBGRA, int dstStridePixels,
                     int dstX, int dstY, bool hflip, bool vflip);

// Create a 32bpp top-down DIB section. On return *outBits points to BGRA pixel rows
// (4 bytes per pixel, width*4 bytes per row, no padding since 4-byte aligned already).
HBITMAP CreateBGRADib(int width, int height, uint32 **outBits);

// Keyed fill colours the viewers' "Background:" combos offer after their
// own leading entries. Transparent is dark grey on screen, alpha 0 on export.
enum ViewerBgColor {
    VBG_TRANSPARENT = 0, VBG_MAGENTA, VBG_CYAN, VBG_WHITE, VBG_BLACK, VBG_COUNT
};
void AddViewerBgColors(HWND hCombo);
uint32 ViewerBgBGRA(int vbg, bool forExport);
// Fills a canvas with a BGRA colour, so the area around the picture matches its background.
void FillViewerBackground(HDC dc, const RECT &rc, uint32 bgra);

// Viewer registry: per-frame pump from the main emulation loop posts
// WM_USER_VIEWER_REFRESH to every registered dialog whose auto-update is on.
// `frozen` is the copy the viewer draws from while auto-update is off.
// `rateMs` (optional): at most one refresh per that many ms, 0 = every frame.
struct ViewerFrozen;
struct ViewerEntry {
    HWND hDlg;
    bool *autoUpdateFlag; // pointer into dialog state
    const ViewerFrozen *frozen;
    const int *rateMs;
    DWORD lastTick;
};
void DebugViewers_Register(HWND hDlg, bool *autoUpdateFlag, const ViewerFrozen *frozen,
                           const int *rateMs = nullptr);
void DebugViewers_Unregister(HWND hDlg);
void DebugViewers_OnFrame();
// Catches a viewer up when it comes back on screen; one with auto-update off stays frozen.
void DebugViewers_RefreshIfLive(HWND hDlg);

// While alive, viewer reads come from hDlg's frozen copy if its auto-update is off.
class DebugViewerFrozenScope {
public:
    explicit DebugViewerFrozenScope(HWND hDlg);
    ~DebugViewerFrozenScope();
    DebugViewerFrozenScope(const DebugViewerFrozenScope &) = delete;
    DebugViewerFrozenScope &operator=(const DebugViewerFrozenScope &) = delete;
private:
    const ViewerFrozen *prev;
};

// The viewers' "Rate:" combo: Every frame, 0.25s, 0.5s, 1s, 2s.
void FillViewerRateCombo(HWND hCombo, int rateMs);
int  ViewerRateFromCombo(HWND hCombo);   // ms, 0 = every frame
int  ViewerRateNearest(int rateMs);      // one of the combo's values

// Viewer options kept in the config between sessions, one set per viewer.
enum ViewerPrefId {
    VP_TILE, VP_TILEMAP, VP_SPRITE, VP_GB_TILE, VP_GB_TILEMAP, VP_GB_SPRITE, VP_COUNT
};
struct ViewerPrefs {
    int  zoom;          // 1..9
    bool grid;
    int  bg;            // the Background combo's entry
    int  rateMs;        // auto update rate, 0 = every frame
    bool stack;         // Layer stack on
    bool copyHighlighted;  // Copy / Export take only the highlighted stack rows
    bool overlay;       // viewport / screen outline
};
ViewerPrefs &ViewerPref(int id);
// A combo entry from the prefs, kept inside the combo's list.
int ViewerPrefComboIndex(HWND hCombo, int index);

// Utility: parse a hex string like "0x1A00" or "1a00" into a uint32.
// Returns false on malformed input.
bool ParseHex(const TCHAR *text, uint32 *out);

// Subclass the given static control so left-click-and-drag updates the
// caller's viewX/viewY offsets (in source pixels). `scale` is read each
// mouse move to scale the mouse delta. `maxX`/`maxY` set the clamp upper
// bounds (exclusive). All four pointers must outlive the control.
// Scrollbars and the mouse wheel appear on any axis the zoomed source overflows.
// Ctrl+wheel steps the zoom about the mouse, through the dialog's zoomComboId combo
// (entries 1x, 2x, ...) when given, else straight into *scale (1..9).
void InstallDragPan(HWND canvas,
                    int *viewX, int *viewY,
                    int *scale, int *maxX, int *maxY, int zoomComboId = 0);
void UninstallDragPan(HWND canvas);

// The pointers a canvas's InstallDragPan was given; false when it has none.
struct ViewerView { int *viewX, *viewY, *scale, *maxX, *maxY; };
bool GetDragPanView(HWND canvas, ViewerView *out);

#endif // DEBUG_VIEWER_COMMON_H
