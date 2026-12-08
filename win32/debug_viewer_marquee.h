#ifndef DEBUG_VIEWER_MARQUEE_H
#define DEBUG_VIEWER_MARQUEE_H

#include <windows.h>
#include <functional>
#include "port.h"

// The picture a viewer exports (no grid or outline), top-down BGRA.
struct ViewerPicture {
    int w, h, stride;
    const uint32 *bgra;
};
typedef std::function<void(const ViewerPicture &)> ViewerPictureUse;
// Renders the export picture, hands it to `use`, then restores the on-screen render.
typedef void (*ViewerPictureFn)(HWND hDlg, const ViewerPictureUse &use);

// Selection tools on a canvas that already has InstallDragPan. A tool panel (Hand,
// Rectangle Select, Lasso, Magic Wand, Snap to Grid, Copy, Export to PNG) takes the left of the canvas's rect and the
// canvas shrinks to make room. Rectangle: a left drag draws, moves, scales (handles) or
// rotates (just outside a corner) the selection. Lasso: a left drag draws a freehand
// selection, a drag inside moves it. Ctrl+drag adds a shape, Alt+drag cuts one. Magic
// Wand: a click selects the touching pixels of that colour, a click inside the selection
// deselects and a drag moves it; Ctrl/Shift+click adds, Alt+click cuts. Space+drag and
// middle drag still pan.
// UninstallDragPan removes it. exportName: Export's file name with no selection.
void InstallViewerMarquee(HWND canvas, ViewerPictureFn picture, const char *what, const TCHAR *exportName);

// Copy / save the selection; false when there is none.
bool ViewerMarqueeCopy(HWND canvas);
bool ViewerMarqueeExport(HWND canvas);
// The Save screenshot hotkey: the selection, or the whole picture with none, straight
// to a numbered PNG in the screenshots folder. False when the canvas has no marquee.
bool ViewerMarqueeSave(HWND canvas);

// Snap to Grid (every viewer's, kept in the config): the Rectangle Select draws whole
// cells, its edges scale to grid lines and moves go cell by cell.
bool &ViewerMarqueeSnap();
// The canvas's grid cell in source px (8 unless set), e.g. a tilemap's 16x16 tiles.
void ViewerMarqueeSetGrid(HWND canvas, int cell);

// For the drag-pan subclass: the marquee sees each canvas message first (true = handled).
bool ViewerMarqueeHook(HWND canvas, UINT msg, WPARAM wParam, LPARAM lParam, LRESULT *result);
void ViewerMarqueeRemove(HWND canvas);

#endif // DEBUG_VIEWER_MARQUEE_H
