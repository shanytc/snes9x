// Selection tools for the debug viewers' canvases, picked from a tool panel left of the canvas.
// Rectangle: a source-pixel rect that can be moved, scaled and rotated. Lasso: a freehand
// polygon that can be moved. Ctrl+drag adds the new shape to the selection, Alt+drag cuts it
// out; the merged result is a pixel mask. Copy follows Photoshop: the selection's bounding
// box, cropped to the picture, alpha 0 outside the shape.

#include "debug_viewer_marquee.h"
#include "debug_viewer_common.h"
#include "debug_viewer_export.h"
#include "wlocale.h"

#include <tchar.h>
#include <commctrl.h>
#include <uxtheme.h>
#include <vssym32.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <string>
#include <vector>

#pragma comment(lib, "uxtheme.lib")

namespace {

const TCHAR kProp[] = _T("SuperSnes9xViewerMarquee");
const TCHAR kPanelClass[] = _T("SuperSnes9xViewerTools");
const UINT_PTR kAntsTimer = 0x4D51;
const UINT kAntsMs = 120;
const int kHandleHalf = 3;     // handle square, screen px
const int kHandleHit = 6;
const int kRotateReach = 18;   // rotate zone outside a corner, screen px
const int kClickSlop = 3;      // a press that moves less than this is a click, screen px
const int kLassoStep = 2;      // screen px between lasso points
const double kPi = 3.14159265358979323846;

enum Tool { TOOL_HAND, TOOL_RECT, TOOL_LASSO, TOOL_WAND };
enum Shape { SHAPE_RECT, SHAPE_LASSO, SHAPE_MASK };
enum DragKind { DRAG_NONE, DRAG_NEW, DRAG_LASSO, DRAG_MOVE, DRAG_SCALE, DRAG_ROTATE };
enum Merge { MERGE_NONE, MERGE_ADD, MERGE_SUB };

struct Sel { double cx, cy, w, h, a; };   // centre, size, angle (radians); source px
struct Pt { double x, y; };
struct Seg { int x0, y0, x1, y1; };

struct Marquee {
    ViewerView view;
    ViewerPictureFn picture;
    std::string what;
    std::basic_string<TCHAR> exportName;
    HWND panel;
    Tool tool;
    Shape shape;
    bool has;
    bool hadSel;          // a selection when the tool's press began
    Sel sel;              // SHAPE_RECT
    std::vector<Pt> lasso;   // SHAPE_LASSO, source px
    std::vector<uint8> mask;  // SHAPE_MASK: picture-sized, shifted by ox, oy
    int maskW, maskH, ox, oy;
    int mx0, my0, mx1, my1;   // the mask's set pixels, mask coords
    std::vector<Seg> edges;   // its outline, mask coords
    DragKind drag;
    Sel start;            // selection when the drag began
    std::vector<Pt> lassoStart;
    int oxStart, oyStart;
    Shape shapeStart;
    Merge merge;          // the shape being drawn joins (Ctrl) or cuts (Alt) the selection
    std::vector<uint8> base;    // the selection before that press, picture-sized
    int baseW, baseH;
    std::vector<Seg> baseEdges; // its outline
    bool altMerge;        // Alt was used for a cut: its release must not open the window menu
    bool wandClick;       // wand press inside the selection: a click deselects, a drag moves
    double ax, ay;        // drag start, source px
    int hx, hy;           // scale handle, -1/0/1 per axis
    bool panning;         // middle or Space drag, handed to the pan
    bool forwarding;
    bool space;
    bool clickOutside;    // pan-mode press outside the selection, not yet a drag
    int downX, downY;     // press position, screen px
    int phase;            // marching ants
    int grid;             // Snap to Grid's cell, source px
};

bool g_snap = false;            // Snap to Grid, every viewer's
std::vector<HWND> g_panels;     // repainted when it changes

int Grid(const Marquee *m) { return m->grid > 0 ? m->grid : 8; }
double SnapTo(double v, int g) { return floor(v / g + 0.5) * g; }

struct Hit { DragKind kind; int hx, hy; };

Marquee *Get(HWND w) { return (Marquee *)GetProp(w, kProp); }

int Scale(const Marquee *m) { return (m->view.scale && *m->view.scale > 0) ? *m->view.scale : 1; }

void ToScreen(const Marquee *m, double x, double y, double *sx, double *sy) {
    int s = Scale(m);
    *sx = (x - *m->view.viewX) * s;
    *sy = (y - *m->view.viewY) * s;
}

void ToSource(const Marquee *m, int sx, int sy, double *x, double *y) {
    int s = Scale(m);
    *x = (double)sx / s + *m->view.viewX;
    *y = (double)sy / s + *m->view.viewY;
}

void LocalToSource(const Sel &s, double lx, double ly, double *x, double *y) {
    double c = cos(s.a), n = sin(s.a);
    *x = s.cx + lx * c - ly * n;
    *y = s.cy + lx * n + ly * c;
}

void SourceToLocal(const Sel &s, double x, double y, double *lx, double *ly) {
    double c = cos(s.a), n = sin(s.a), dx = x - s.cx, dy = y - s.cy;
    *lx = dx * c + dy * n;
    *ly = -dx * n + dy * c;
}

double NormAngle(double a) {
    while (a <= -kPi) a += 2 * kPi;
    while (a > kPi) a -= 2 * kPi;
    return a;
}

// An unrotated selection keeps its edges on whole source pixels.
void SnapStraight(Sel &s) {
    if (s.a != 0) return;
    double l = floor(s.cx - s.w / 2 + 0.5), r = floor(s.cx + s.w / 2 + 0.5);
    double t = floor(s.cy - s.h / 2 + 0.5), b = floor(s.cy + s.h / 2 + 0.5);
    if (r <= l) r = l + 1;
    if (b <= t) b = t + 1;
    s.cx = (l + r) / 2; s.w = r - l;
    s.cy = (t + b) / 2; s.h = b - t;
}

void HandleScreen(const Marquee *m, int hx, int hy, double *sx, double *sy) {
    double x, y;
    LocalToSource(m->sel, hx * m->sel.w / 2, hy * m->sel.h / 2, &x, &y);
    ToScreen(m, x, y, sx, sy);
}

bool Inside(const Sel &s, double x, double y) {
    double lx, ly;
    SourceToLocal(s, x, y, &lx, &ly);
    return fabs(lx) <= s.w / 2 + 1e-9 && fabs(ly) <= s.h / 2 + 1e-9;
}

// Even-odd rule.
bool InPoly(const std::vector<Pt> &p, double x, double y) {
    if (p.size() < 3) return false;
    bool in = false;
    for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
        if ((p[i].y > y) != (p[j].y > y) &&
            x < (p[j].x - p[i].x) * (y - p[i].y) / (p[j].y - p[i].y) + p[i].x)
            in = !in;
    return in;
}

double PolyArea(const std::vector<Pt> &p) {
    double a = 0;
    for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
        a += p[j].x * p[i].y - p[i].x * p[j].y;
    return fabs(a) / 2;
}

bool InMask(const Marquee *m, int x, int y) {
    x -= m->ox; y -= m->oy;
    return x >= 0 && y >= 0 && x < m->maskW && y < m->maskH && m->mask[(size_t)y * m->maskW + x];
}

bool InsideSel(const Marquee *m, double x, double y) {
    if (m->shape == SHAPE_MASK) return InMask(m, (int)floor(x), (int)floor(y));
    return m->shape == SHAPE_LASSO ? InPoly(m->lasso, x, y) : Inside(m->sel, x, y);
}

const int kHandles[8][2] = { {-1,-1}, {1,-1}, {1,1}, {-1,1}, {0,-1}, {1,0}, {0,1}, {-1,0} };

// The selection's bounding box, source px.
void Bounds(const Marquee *m, double *x0, double *y0, double *x1, double *y1) {
    *x0 = *y0 = 1e30;
    *x1 = *y1 = -1e30;
    auto add = [&](double x, double y) {
        *x0 = fmin(*x0, x); *x1 = fmax(*x1, x);
        *y0 = fmin(*y0, y); *y1 = fmax(*y1, y);
    };
    if (m->shape == SHAPE_LASSO) {
        for (const Pt &p : m->lasso) add(p.x, p.y);
        return;
    }
    if (m->shape == SHAPE_MASK) {
        add(m->mx0 + m->ox, m->my0 + m->oy);
        add(m->mx1 + m->ox, m->my1 + m->oy);
        return;
    }
    for (int i = 0; i < 4; ++i) {
        double x, y;
        LocalToSource(m->sel, kHandles[i][0] * m->sel.w / 2, kHandles[i][1] * m->sel.h / 2, &x, &y);
        add(x, y);
    }
}

// Every pixel of a w x h grid whose centre the selection covers, as Copy crops it.
template <class F> void ForEachSelPixel(const Marquee *m, int w, int h, F f) {
    double x0, y0, x1, y1;
    Bounds(m, &x0, &y0, &x1, &y1);
    int ix0 = (int)fmin(w, fmax(0, floor(x0))), ix1 = (int)fmax(0, fmin(w, ceil(x1)));
    int iy0 = (int)fmin(h, fmax(0, floor(y0))), iy1 = (int)fmax(0, fmin(h, ceil(y1)));
    for (int y = iy0; y < iy1; ++y)
        for (int x = ix0; x < ix1; ++x)
            if (InsideSel(m, x + 0.5, y + 0.5)) f((size_t)y * w + x);
}

// A mask's set pixels: bounding box {x0, y0, x1, y1} and outline, edges merged into runs.
void MaskOutline(const std::vector<uint8> &mask, int w, int h, int box[4], std::vector<Seg> &edges) {
    auto at = [&](int x, int y) {
        return x >= 0 && y >= 0 && x < w && y < h && mask[(size_t)y * w + x] != 0;
    };
    int x0 = w, y0 = h, x1 = 0, y1 = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (at(x, y)) {
                if (x < x0) x0 = x;
                if (x + 1 > x1) x1 = x + 1;
                if (y < y0) y0 = y;
                if (y + 1 > y1) y1 = y + 1;
            }
    edges.clear();
    for (int y = y0; y <= y1; ++y)   // horizontal edges
        for (int x = x0, run = -1; x <= x1; ++x) {
            bool e = x < x1 && at(x, y) != at(x, y - 1);
            if (e && run < 0) run = x;
            if (!e && run >= 0) { edges.push_back({ run, y, x, y }); run = -1; }
        }
    for (int x = x0; x <= x1; ++x)   // vertical edges
        for (int y = y0, run = -1; y <= y1; ++y) {
            bool e = y < y1 && at(x, y) != at(x - 1, y);
            if (e && run < 0) run = y;
            if (!e && run >= 0) { edges.push_back({ x, run, x, y }); run = -1; }
        }
    box[0] = x0; box[1] = y0; box[2] = x1; box[3] = y1;
}

// The modifier held now: Alt cuts, Ctrl adds (and Shift, for the wand).
Merge HeldMerge(bool shiftAdds) {
    if (GetKeyState(VK_MENU) < 0) return MERGE_SUB;
    if (GetKeyState(VK_CONTROL) < 0 || (shiftAdds && GetKeyState(VK_SHIFT) < 0)) return MERGE_ADD;
    return MERGE_NONE;
}

bool ShowHandles(const Marquee *m) { return m->tool == TOOL_RECT && m->shape == SHAPE_RECT; }

Hit HitTest(const Marquee *m, int px, int py) {
    Hit h = { m->tool == TOOL_LASSO ? DRAG_LASSO : DRAG_NEW, 0, 0 };
    if (!m->has) return h;
    double x, y;
    ToSource(m, px, py, &x, &y);
    bool inside = InsideSel(m, x, y);
    if (!ShowHandles(m)) {   // lasso: move only
        if (inside) h.kind = DRAG_MOVE;
        return h;
    }
    int s = Scale(m);
    bool cramped = m->sel.w * s < 3 * kHandleHit || m->sel.h * s < 3 * kHandleHit;
    if (inside && cramped) { h.kind = DRAG_MOVE; return h; }   // handles would cover it

    for (const auto &o : kHandles) {
        double sx, sy;
        HandleScreen(m, o[0], o[1], &sx, &sy);
        if (fabs(px - sx) <= kHandleHit && fabs(py - sy) <= kHandleHit) {
            h.kind = DRAG_SCALE; h.hx = o[0]; h.hy = o[1];
            return h;
        }
    }
    if (inside) { h.kind = DRAG_MOVE; return h; }
    for (int i = 0; i < 4; ++i) {
        double sx, sy;
        HandleScreen(m, kHandles[i][0], kHandles[i][1], &sx, &sy);
        if (hypot(px - sx, py - sy) <= kRotateReach) { h.kind = DRAG_ROTATE; return h; }
    }
    return h;
}

HCURSOR SizeCursor(const Sel &s, int hx, int hy) {
    static const LPCTSTR ids[4] = { IDC_SIZEWE, IDC_SIZENWSE, IDC_SIZENS, IDC_SIZENESW };
    double ang = atan2((double)hy, (double)hx) + s.a;   // screen y runs down
    int oct = (int)floor(fmod(ang + kPi / 8 + 4 * kPi, kPi) / (kPi / 4));
    return LoadCursor(NULL, ids[oct & 3]);
}

bool InTriangle(double px, double py, const double t[6]) {
    double d[3];
    for (int i = 0; i < 3; ++i) {
        int j = (i + 1) % 3;
        d[i] = (t[j * 2] - t[i * 2]) * (py - t[i * 2 + 1]) - (t[j * 2 + 1] - t[i * 2 + 1]) * (px - t[i * 2]);
    }
    bool neg = d[0] < 0 || d[1] < 0 || d[2] < 0, pos = d[0] > 0 || d[1] > 0 || d[2] > 0;
    return !(neg && pos);
}

// Curved double arrow; Windows has no stock rotate cursor.
HCURSOR RotateCursor() {
    static HCURSOR cur = NULL;
    if (cur) return cur;
    const int N = 32;
    const double c = 16, r = 8, a0 = 200 * kPi / 180, a1 = 340 * kPi / 180;
    double tri[2][6];
    for (int e = 0; e < 2; ++e) {
        double a = e ? a1 : a0, tip = a + (e ? 0.55 : -0.55);
        tri[e][0] = c + cos(tip) * r;     tri[e][1] = c + sin(tip) * r;
        tri[e][2] = c + cos(a) * (r - 4); tri[e][3] = c + sin(a) * (r - 4);
        tri[e][4] = c + cos(a) * (r + 4); tri[e][5] = c + sin(a) * (r + 4);
    }
    bool ink[N][N] = {};
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) {
            double px = x + 0.5, py = y + 0.5, ang = atan2(py - c, px - c);
            if (ang < 0) ang += 2 * kPi;
            ink[y][x] = (fabs(hypot(px - c, py - c) - r) <= 1.0 && ang >= a0 && ang <= a1)
                        || InTriangle(px, py, tri[0]) || InTriangle(px, py, tri[1]);
        }
    BYTE andMask[N * N / 8], xorMask[N * N / 8];
    memset(andMask, 0xFF, sizeof(andMask));
    memset(xorMask, 0, sizeof(xorMask));
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) {
            bool edge = false;
            for (int dy = -1; dy <= 1 && !edge; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    int nx = x + dx, ny = y + dy;
                    if (nx >= 0 && nx < N && ny >= 0 && ny < N && ink[ny][nx]) { edge = true; break; }
                }
            if (!ink[y][x] && !edge) continue;
            int i = y * (N / 8) + x / 8;
            BYTE bit = (BYTE)(0x80 >> (x & 7));
            andMask[i] &= ~bit;
            if (!ink[y][x]) xorMask[i] |= bit;   // white outline round the black arrow
        }
    cur = CreateCursor(GetModuleHandle(NULL), 16, 16, N, N, andMask, xorMask);
    if (!cur) cur = LoadCursor(NULL, IDC_CROSS);
    return cur;
}

HCURSOR CursorFor(const Marquee *m, const Hit &h) {
    switch (h.kind) {
    case DRAG_MOVE:   return LoadCursor(NULL, IDC_SIZEALL);
    case DRAG_SCALE:  return SizeCursor(m->sel, h.hx, h.hy);
    case DRAG_ROTATE: return RotateCursor();
    default:          return LoadCursor(NULL, IDC_CROSS);
    }
}

void Changed(HWND hWnd, Marquee *m) {
    if (m->has || m->merge != MERGE_NONE) SetTimer(hWnd, kAntsTimer, kAntsMs, NULL);
    else KillTimer(hWnd, kAntsTimer);
    InvalidateRect(hWnd, NULL, FALSE);
}

// The cursor for the tool and keys now, without waiting for a mouse move.
void RefreshCursor(HWND canvas) {
    POINT pt;
    GetCursorPos(&pt);
    if (WindowFromPoint(pt) == canvas)
        SendMessage(canvas, WM_SETCURSOR, (WPARAM)canvas, MAKELPARAM(HTCLIENT, WM_MOUSEMOVE));
}

void SetTool(HWND canvas, Marquee *m, Tool t) {
    if (m->tool == t) return;
    m->tool = t;
    if (m->panel) InvalidateRect(m->panel, NULL, FALSE);
    RefreshCursor(canvas);
    InvalidateRect(canvas, NULL, FALSE);   // handles
}

// Screen corners in drawing position: each pulled half a pixel inward so the outline sits
// on the selection's own edge pixels.
std::vector<Pt> RectPath(const Marquee *m) {
    double cx, cy;
    ToScreen(m, m->sel.cx, m->sel.cy, &cx, &cy);
    std::vector<Pt> pts(4);
    for (int i = 0; i < 4; ++i) {
        HandleScreen(m, kHandles[i][0], kHandles[i][1], &pts[i].x, &pts[i].y);
        pts[i].x += pts[i].x > cx ? -0.5 : 0.5;
        pts[i].y += pts[i].y > cy ? -0.5 : 0.5;
    }
    return pts;
}

std::vector<Pt> LassoPath(const Marquee *m) {
    std::vector<Pt> pts(m->lasso.size());
    for (size_t i = 0; i < pts.size(); ++i)
        ToScreen(m, m->lasso[i].x, m->lasso[i].y, &pts[i].x, &pts[i].y);
    return pts;
}

// Black 4 px dashes along a line, `run` px into the 8 px pattern; returns the run at its end.
double Dashes(HDC dc, double x0, double y0, double x1, double y1, double run) {
    double dx = x1 - x0, dy = y1 - y0, len = hypot(dx, dy);
    if (len < 1e-9) return run;
    dx /= len; dy /= len;
    for (double t = 0; t < len;) {
        double into = fmod(run + t, 8.0);
        bool on = into < 4.0;
        double next = t + (on ? 4.0 - into : 8.0 - into);
        if (next > len) next = len;
        if (on) {
            MoveToEx(dc, (int)floor(x0 + dx * t), (int)floor(y0 + dy * t), NULL);
            LineTo(dc, (int)floor(x0 + dx * next), (int)floor(y0 + dy * next));
        }
        t = next;
    }
    return run + len;
}

// Marching ants: a white line under black dashes running along the path.
void DrawAnts(HDC dc, const std::vector<Pt> &pts, bool closed, int phase) {
    size_t n = pts.size();
    if (n < 2) return;
    HPEN white = CreatePen(PS_SOLID, 1, RGB(255, 255, 255));
    HPEN black = CreatePen(PS_SOLID, 1, RGB(0, 0, 0));
    HGDIOBJ oldPen = SelectObject(dc, white);

    std::vector<POINT> poly;
    for (const Pt &p : pts) poly.push_back({ (LONG)floor(p.x), (LONG)floor(p.y) });
    if (closed) poly.push_back(poly[0]);
    Polyline(dc, poly.data(), (int)poly.size());

    SelectObject(dc, black);
    double run = phase;
    size_t segs = closed ? n : n - 1;
    for (size_t i = 0; i < segs; ++i)
        run = Dashes(dc, pts[i].x, pts[i].y, pts[(i + 1) % n].x, pts[(i + 1) % n].y, run);
    SelectObject(dc, oldPen);
    DeleteObject(white);
    DeleteObject(black);
}

// A mask's outline: every edge between a selected and an unselected pixel, with the
// dashes keyed to screen position so neighbouring edges line up.
void DrawEdgeAnts(HDC dc, const Marquee *m, const std::vector<Seg> &edges, int ox, int oy) {
    HPEN white = CreatePen(PS_SOLID, 1, RGB(255, 255, 255));
    HPEN black = CreatePen(PS_SOLID, 1, RGB(0, 0, 0));
    HGDIOBJ oldPen = SelectObject(dc, white);
    std::vector<Pt> scr(edges.size() * 2);
    for (size_t i = 0; i < edges.size(); ++i) {
        const Seg &e = edges[i];
        ToScreen(m, e.x0 + ox, e.y0 + oy, &scr[i * 2].x, &scr[i * 2].y);
        ToScreen(m, e.x1 + ox, e.y1 + oy, &scr[i * 2 + 1].x, &scr[i * 2 + 1].y);
        MoveToEx(dc, (int)floor(scr[i * 2].x), (int)floor(scr[i * 2].y), NULL);
        LineTo(dc, (int)floor(scr[i * 2 + 1].x), (int)floor(scr[i * 2 + 1].y));
    }
    SelectObject(dc, black);
    for (size_t i = 0; i < scr.size(); i += 2)
        Dashes(dc, scr[i].x, scr[i].y, scr[i + 1].x, scr[i + 1].y, scr[i].x + scr[i].y + m->phase);
    SelectObject(dc, oldPen);
    DeleteObject(white);
    DeleteObject(black);
}

void DrawOverlay(HDC dc, const Marquee *m) {
    if (m->merge != MERGE_NONE)   // the selection the new shape joins or cuts
        DrawEdgeAnts(dc, m, m->baseEdges, 0, 0);
    if (m->drag == DRAG_LASSO)
        DrawAnts(dc, LassoPath(m), false, m->phase);
    else if (m->has && m->shape == SHAPE_MASK)
        DrawEdgeAnts(dc, m, m->edges, m->ox, m->oy);
    else if (m->has)
        DrawAnts(dc, m->shape == SHAPE_LASSO ? LassoPath(m) : RectPath(m), true, m->phase);

    if (m->has && ShowHandles(m) && m->drag != DRAG_NEW) {
        HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(WHITE_BRUSH));
        HGDIOBJ oldPen = SelectObject(dc, GetStockObject(BLACK_PEN));
        for (const auto &o : kHandles) {
            double sx, sy;
            HandleScreen(m, o[0], o[1], &sx, &sy);
            int x = (int)floor(sx), y = (int)floor(sy);
            Rectangle(dc, x - kHandleHalf, y - kHandleHalf, x + kHandleHalf + 1, y + kHandleHalf + 1);
        }
        SelectObject(dc, oldPen);
        SelectObject(dc, oldBrush);
    }

    if (m->drag != DRAG_NONE && (m->has || m->drag == DRAG_LASSO)) {
        TCHAR text[64];
        const Sel &s = m->sel;
        if (m->shape != SHAPE_RECT) {
            double x0, y0, x1, y1;
            Bounds(m, &x0, &y0, &x1, &y1);
            _sntprintf(text, 64, _T("%g x %g  at %g, %g"), ceil(x1) - floor(x0), ceil(y1) - floor(y0),
                       floor(x0), floor(y0));
        } else if (m->drag == DRAG_ROTATE || s.a != 0) {
            _sntprintf(text, 64, _T("%g x %g  %.1f\x00B0"), s.w, s.h, s.a * 180 / kPi);
        } else {
            _sntprintf(text, 64, _T("%g x %g  at %g, %g"), s.w, s.h, s.cx - s.w / 2, s.cy - s.h / 2);
        }
        text[63] = 0;
        HGDIOBJ oldFont = SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
        SetBkMode(dc, OPAQUE);
        SetBkColor(dc, RGB(0, 0, 0));
        SetTextColor(dc, RGB(255, 255, 255));
        TextOut(dc, 4, 4, text, (int)_tcslen(text));
        SelectObject(dc, oldFont);
    }
}

// The owner-draw picture and the overlay through one memory DC, so the ants never flicker.
void Paint(HWND hWnd, const Marquee *m) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hWnd, &ps);
    RECT rc; GetClientRect(hWnd, &rc);
    if (rc.right > 0 && rc.bottom > 0) {
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
        HGDIOBJ oldBmp = SelectObject(mem, bmp);
        DRAWITEMSTRUCT dis = {};
        dis.CtlType = ODT_STATIC;
        dis.CtlID = GetDlgCtrlID(hWnd);
        dis.itemAction = ODA_DRAWENTIRE;
        dis.hwndItem = hWnd;
        dis.hDC = mem;
        dis.rcItem = rc;
        SendMessage(GetParent(hWnd), WM_DRAWITEM, dis.CtlID, (LPARAM)&dis);
        DrawOverlay(mem, m);
        BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, oldBmp);
        DeleteObject(bmp);
        DeleteDC(mem);
    }
    EndPaint(hWnd, &ps);
}

void Drag(HWND hWnd, Marquee *m, int px, int py, bool shift) {
    double x, y;
    ToSource(m, px, py, &x, &y);
    Sel s = m->start;
    switch (m->drag) {
    case DRAG_NEW: {
        if (g_snap) {   // the cells the drag has crossed
            int g = Grid(m);
            if (abs(px - m->downX) <= kClickSlop && abs(py - m->downY) <= kClickSlop) { m->has = false; break; }
            double c0x = floor(m->ax / g), c0y = floor(m->ay / g), c1x = floor(x / g), c1y = floor(y / g);
            if (shift) {   // square
                double d = fmax(fabs(c1x - c0x), fabs(c1y - c0y));
                c1x = c0x + (c1x < c0x ? -d : d);
                c1y = c0y + (c1y < c0y ? -d : d);
            }
            double l = fmin(c0x, c1x) * g, r = (fmax(c0x, c1x) + 1) * g;
            double t = fmin(c0y, c1y) * g, b = (fmax(c0y, c1y) + 1) * g;
            m->sel = { (l + r) / 2, (t + b) / 2, r - l, b - t, 0 };
            m->has = true;
            break;
        }
        double bx = floor(x + 0.5), by = floor(y + 0.5);
        if (shift) {   // square
            double d = fmax(fabs(bx - m->ax), fabs(by - m->ay));
            bx = m->ax + (bx < m->ax ? -d : d);
            by = m->ay + (by < m->ay ? -d : d);
        }
        double l = fmin(m->ax, bx), r = fmax(m->ax, bx), t = fmin(m->ay, by), b = fmax(m->ay, by);
        m->sel = { (l + r) / 2, (t + b) / 2, r - l, b - t, 0 };
        m->has = r > l && b > t;
        break;
    }
    case DRAG_LASSO: {
        double lx, ly;
        ToScreen(m, m->lasso.back().x, m->lasso.back().y, &lx, &ly);
        if (hypot(px - lx, py - ly) < kLassoStep) return;
        m->lasso.push_back({ x, y });
        break;
    }
    case DRAG_MOVE: {
        double dx = floor(x - m->ax + 0.5), dy = floor(y - m->ay + 0.5);
        if (g_snap) {   // a straight rectangle's corner onto the grid, else whole cells
            int g = Grid(m);
            if (m->shape == SHAPE_RECT && s.a == 0) {
                double l = s.cx - s.w / 2, t = s.cy - s.h / 2;
                dx = SnapTo(l + dx, g) - l;
                dy = SnapTo(t + dy, g) - t;
            } else {
                dx = SnapTo(dx, g);
                dy = SnapTo(dy, g);
            }
        }
        if (m->shape == SHAPE_LASSO) {
            m->lasso = m->lassoStart;
            for (Pt &p : m->lasso) { p.x += dx; p.y += dy; }
        } else if (m->shape == SHAPE_MASK) {
            m->ox = m->oxStart + (int)dx;
            m->oy = m->oyStart + (int)dy;
        } else {
            s.cx += dx;
            s.cy += dy;
            m->sel = s;
        }
        break;
    }
    case DRAG_SCALE: {
        double lx, ly;
        SourceToLocal(s, x, y, &lx, &ly);
        double l = -s.w / 2, r = s.w / 2, t = -s.h / 2, b = s.h / 2;
        double minSize = 1;
        if (s.a == 0 && g_snap) {   // edges on grid lines, a cell at least
            int g = Grid(m);
            lx = SnapTo(s.cx + lx, g) - s.cx;
            ly = SnapTo(s.cy + ly, g) - s.cy;
            minSize = g;
        } else if (s.a == 0) {   // whole pixels
            lx = floor(s.cx + lx + 0.5) - s.cx;
            ly = floor(s.cy + ly + 0.5) - s.cy;
        }
        if (m->hx < 0) l = fmin(lx, r - minSize);
        if (m->hx > 0) r = fmax(lx, l + minSize);
        if (m->hy < 0) t = fmin(ly, b - minSize);
        if (m->hy > 0) b = fmax(ly, t + minSize);
        if (shift && m->hx && m->hy) {   // keep the aspect ratio
            double ratio = s.w / s.h, w = r - l, h = b - t;
            if (w / ratio > h) h = w / ratio; else w = h * ratio;
            if (s.a == 0) { w = fmax(1, floor(w + 0.5)); h = fmax(1, floor(h + 0.5)); }
            if (m->hx < 0) l = r - w; else r = l + w;
            if (m->hy < 0) t = b - h; else b = t + h;
        }
        double cx, cy;
        LocalToSource(s, (l + r) / 2, (t + b) / 2, &cx, &cy);
        m->sel = { cx, cy, r - l, b - t, s.a };
        break;
    }
    case DRAG_ROTATE: {
        double turn = atan2(y - s.cy, x - s.cx) - atan2(m->ay - s.cy, m->ax - s.cx);
        double a = NormAngle(s.a + turn);
        if (shift) a = floor(a / (kPi / 12) + 0.5) * (kPi / 12);   // 15 degree steps
        if (fabs(a) < kPi / 180) a = 0;                              // detent at straight
        s.a = a;
        SnapStraight(s);
        m->sel = s;
        break;
    }
    default:
        return;
    }
    Changed(hWnd, m);
}

// merge: a new shape that joins or cuts the selection, drawn even over it.
void BeginDrag(HWND hWnd, Marquee *m, int px, int py, Merge merge = MERGE_NONE) {
    Hit h = HitTest(m, px, py);
    if (merge != MERGE_NONE && m->has)
        h = { m->tool == TOOL_LASSO ? DRAG_LASSO : DRAG_NEW, 0, 0 };
    double x, y;
    ToSource(m, px, py, &x, &y);
    m->drag = h.kind;
    m->hx = h.hx; m->hy = h.hy;
    m->downX = px; m->downY = py;
    m->start = m->sel;
    m->lassoStart = m->lasso;
    m->oxStart = m->ox;
    m->oyStart = m->oy;
    m->shapeStart = m->shape;
    m->wandClick = false;
    m->hadSel = m->has;
    m->merge = MERGE_NONE;
    int w = m->view.maxX ? *m->view.maxX : 0, hgt = m->view.maxY ? *m->view.maxY : 0;
    if (merge != MERGE_NONE && m->has && w > 0 && hgt > 0) {
        m->merge = merge;
        m->baseW = w; m->baseH = hgt;
        m->base.assign((size_t)w * hgt, 0);
        ForEachSelPixel(m, w, hgt, [m](size_t i) { m->base[i] = 1; });
        int box[4];
        MaskOutline(m->base, w, hgt, box, m->baseEdges);
    }
    if (h.kind == DRAG_NEW || h.kind == DRAG_LASSO) {
        bool cells = g_snap && h.kind == DRAG_NEW;   // the pressed cell, not a corner
        m->ax = cells ? x : floor(x + 0.5);
        m->ay = cells ? y : floor(y + 0.5);
        m->has = false;
        m->shape = h.kind == DRAG_LASSO ? SHAPE_LASSO : SHAPE_RECT;
        if (h.kind == DRAG_LASSO) m->lasso.assign(1, Pt{ x, y });
        Changed(hWnd, m);
    } else {
        m->ax = x;
        m->ay = y;
    }
    SetCapture(hWnd);
    SetCursor(CursorFor(m, h));
}

// The selected pixels, cropped to the picture.
bool Crop(const Marquee *m, const ViewerPicture &p, std::vector<uint32> &out, int *w, int *h) {
    double minX, minY, maxX, maxY;
    Bounds(m, &minX, &minY, &maxX, &maxY);
    int x0 = (int)fmax(0, floor(minX + 1e-6)), x1 = (int)fmin(p.w, ceil(maxX - 1e-6));
    int y0 = (int)fmax(0, floor(minY + 1e-6)), y1 = (int)fmin(p.h, ceil(maxY - 1e-6));
    if (x1 <= x0 || y1 <= y0) return false;
    *w = x1 - x0;
    *h = y1 - y0;
    out.assign((size_t)*w * *h, 0u);
    bool straight = m->shape == SHAPE_RECT && m->sel.a == 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
            if (straight || InsideSel(m, x + 0.5, y + 0.5))
                out[(size_t)(y - y0) * *w + (x - x0)] = p.bgra[(size_t)y * p.stride + x];
    return true;
}

bool CropSelection(HWND canvas, const Marquee *m, std::vector<uint32> &out, int *w, int *h) {
    bool ok = false;
    m->picture(GetParent(canvas), [&](const ViewerPicture &p) { ok = Crop(m, p, out, w, h); });
    if (!ok) MessageBeep(MB_ICONWARNING);   // nothing of the picture inside it
    return ok;
}

// The selection, or the whole picture when there is none.
void CopyPicture(HWND canvas, Marquee *m) {
    if (ViewerMarqueeCopy(canvas)) return;
    HWND dlg = GetParent(canvas);
    m->picture(dlg, [&](const ViewerPicture &p) {
        CopyViewerImage(dlg, p.w, p.h, p.stride, p.bgra, m->what.c_str());
    });
}

// The pixels Export and the Save hotkey write: the selection, or the whole picture.
bool ExportPixels(HWND canvas, Marquee *m, std::vector<uint32> &px, int *w, int *h, const TCHAR **name) {
    HWND dlg = GetParent(canvas);
    *name = _T("selection.png");
    if (m->has)
        return CropSelection(canvas, m, px, w, h);
    *name = m->exportName.c_str();
    m->picture(dlg, [&](const ViewerPicture &p) {
        if (p.w <= 0 || p.h <= 0) return;
        *w = p.w; *h = p.h;
        px.resize((size_t)p.w * p.h);
        for (int y = 0; y < p.h; ++y)
            memcpy(&px[(size_t)y * p.w], p.bgra + (size_t)y * p.stride, (size_t)p.w * 4);
    });
    if (px.empty()) { MessageBeep(MB_ICONWARNING); return false; }
    return true;
}

void ExportPicture(HWND canvas, Marquee *m) {
    HWND dlg = GetParent(canvas);
    std::vector<uint32> px;
    int w = 0, h = 0;
    const TCHAR *name;
    if (!ExportPixels(canvas, m, px, &w, &h, &name)) return;
    TCHAR path[MAX_PATH];
    if (!ShowSaveDialog(dlg, path, MAX_PATH, name,
                        _T("PNG Image (*.png)\0*.png\0All Files (*.*)\0*.*\0\0"), _T("png")))
        return;
    if (!WritePngFile(path, w, h, w, px.data()))
        MessageBox(dlg, _L(_T("Failed to save PNG")), _L(_T("Export")), MB_OK | MB_ICONERROR);
}

// A deselect keeps the current tool, so the next drag selects again.
void Deselect(HWND hWnd, Marquee *m) {
    m->has = false;
    m->drag = DRAG_NONE;
    Changed(hWnd, m);
}

// Takes the mask: its bounding box and outline, unshifted.
void SetMask(Marquee *m, std::vector<uint8> &mask, int w, int h) {
    m->mask.swap(mask);
    m->maskW = w; m->maskH = h;
    m->ox = m->oy = 0;
    int box[4];
    MaskOutline(m->mask, w, h, box, m->edges);
    m->mx0 = box[0]; m->my0 = box[1]; m->mx1 = box[2]; m->my1 = box[3];
}

// Ends a Ctrl / Alt drag: the shape just drawn joins or cuts the selection from before the
// press. A press that drew nothing leaves that selection as it was.
void FinishMerge(HWND hWnd, Marquee *m) {
    Merge merge = m->merge;
    m->merge = MERGE_NONE;
    m->baseEdges.clear();
    std::vector<uint8> mask;
    mask.swap(m->base);
    if (!m->has) {
        m->shape = m->shapeStart;
        m->sel = m->start;
        m->lasso = m->lassoStart;
        m->has = true;
        Changed(hWnd, m);
        return;
    }
    uint8 v = merge == MERGE_ADD ? 1 : 0;
    ForEachSelPixel(m, m->baseW, m->baseH, [&](size_t i) { mask[i] = v; });
    bool any = false;
    for (uint8 b : mask) if (b) { any = true; break; }
    if (!any) { Deselect(hWnd, m); return; }
    SetMask(m, mask, m->baseW, m->baseH);
    m->shape = SHAPE_MASK;
    m->has = true;
    Changed(hWnd, m);
}

// Magic wand: the 4-connected area of the clicked pixel's exact colour, joining (Ctrl or
// Shift) or cut from (Alt) the current selection. A plain click off the picture deselects.
void Wand(HWND hWnd, Marquee *m, double sx, double sy, Merge merge) {
    int cx = (int)floor(sx), cy = (int)floor(sy);
    std::vector<uint8> mask;
    int w = 0, h = 0;
    m->picture(GetParent(hWnd), [&](const ViewerPicture &p) {
        if (cx < 0 || cy < 0 || cx >= p.w || cy >= p.h) return;
        w = p.w; h = p.h;
        mask.assign((size_t)w * h, 0);
        uint32 c = p.bgra[(size_t)cy * p.stride + cx];
        std::vector<int> stack(1, cy * w + cx);
        mask[(size_t)cy * w + cx] = 1;
        while (!stack.empty()) {
            int i = stack.back(), x = i % w, y = i / w;
            stack.pop_back();
            const int nb[4][2] = { { x - 1, y }, { x + 1, y }, { x, y - 1 }, { x, y + 1 } };
            for (const auto &n : nb) {
                if (n[0] < 0 || n[1] < 0 || n[0] >= w || n[1] >= h) continue;
                size_t j = (size_t)n[1] * w + n[0];
                if (mask[j] || p.bgra[(size_t)n[1] * p.stride + n[0]] != c) continue;
                mask[j] = 1;
                stack.push_back((int)j);
            }
        }
    });
    if (mask.empty()) {
        if (merge == MERGE_NONE && m->has) Deselect(hWnd, m);
        return;
    }
    if (merge == MERGE_SUB && !m->has) return;   // nothing to cut from
    if (merge != MERGE_NONE && m->has) {
        std::vector<uint8> old(mask.size(), 0);
        ForEachSelPixel(m, w, h, [&](size_t i) { old[i] = 1; });
        bool any = false;
        for (size_t i = 0; i < mask.size(); ++i) {
            mask[i] = merge == MERGE_ADD ? (mask[i] | old[i]) : (old[i] && !mask[i]);
            any = any || mask[i];
        }
        if (!any) { Deselect(hWnd, m); return; }
    }
    SetMask(m, mask, w, h);
    m->shape = SHAPE_MASK;
    m->has = true;
    Changed(hWnd, m);
}

void ToggleSnap() {
    g_snap = !g_snap;
    for (HWND p : g_panels) InvalidateRect(p, NULL, FALSE);
}

bool OnKey(HWND hWnd, Marquee *m, WPARAM key) {
    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    if (key == VK_SPACE) { m->space = true; return true; }
    if (key == VK_ESCAPE || key == VK_DELETE || (ctrl && key == 'D')) { Deselect(hWnd, m); return true; }
    if (ctrl && key == 'A') {
        int w = m->view.maxX ? *m->view.maxX : 0, h = m->view.maxY ? *m->view.maxY : 0;
        if (w <= 0 || h <= 0) return true;
        m->shape = SHAPE_RECT;
        m->sel = { w / 2.0, h / 2.0, (double)w, (double)h, 0 };
        m->has = true;
        Changed(hWnd, m);
        return true;
    }
    if (ctrl && key == 'C') { CopyPicture(hWnd, m); return true; }
    if (!ctrl && !alt && m->drag == DRAG_NONE) {
        if (key == 'H') { SetTool(hWnd, m, TOOL_HAND); return true; }
        if (key == 'M') { SetTool(hWnd, m, TOOL_RECT); return true; }
        if (key == 'L') { SetTool(hWnd, m, TOOL_LASSO); return true; }
        if (key == 'W') { SetTool(hWnd, m, TOOL_WAND); return true; }
        if (key == 'G') { ToggleSnap(); return true; }
    }
    if (m->tool != TOOL_HAND && m->has && m->drag == DRAG_NONE &&
        (key == VK_LEFT || key == VK_RIGHT || key == VK_UP || key == VK_DOWN)) {
        double step = (shift || g_snap) ? Grid(m) : 1;   // Shift or Snap to Grid: one cell
        double dx = key == VK_LEFT ? -step : key == VK_RIGHT ? step : 0;
        double dy = key == VK_UP ? -step : key == VK_DOWN ? step : 0;
        if (m->shape == SHAPE_LASSO) {
            for (Pt &p : m->lasso) { p.x += dx; p.y += dy; }
        } else if (m->shape == SHAPE_MASK) {
            m->ox += (int)dx;
            m->oy += (int)dy;
        } else {
            m->sel.cx += dx;
            m->sel.cy += dy;
        }
        Changed(hWnd, m);
        return true;
    }
    return false;
}

// ---- Tool panel ----

enum { BTN_HAND, BTN_RECT, BTN_LASSO, BTN_WAND, BTN_SNAP, BTN_COPY, BTN_EXPORT, BTN_COUNT };   // tools match Tool

const int kPad = 2;        // panel edge to buttons, px
const int kGap = 2;        // between buttons
const int kGroupGap = 9;   // between groups (tools, Snap, actions), with an etched line

const TCHAR *const kTips[BTN_COUNT] = {
    _T("Hand (H)"),
    _T("Rectangle Select (M): Ctrl+drag adds, Alt+drag removes"),
    _T("Lasso Select (L): Ctrl+drag adds, Alt+drag removes"),
    _T("Magic Wand (W): Ctrl+click adds, Alt+click removes"),
    _T("Snap to Grid (G): Rectangle Select and moves follow the tile grid"),
    _T("Copy to Clipboard (Ctrl+C)"),
    _T("Export to PNG..."),
};

// 16x16 icons: # outline, w white, b blue, g grey, o board, y spark, r red.
const char *const kIcons[BTN_COUNT][16] = {
    {   // hand
        "................",
        "......##........",
        "...###ww###.....",
        "..#ww#ww#ww#....",
        "..#ww#ww#ww###..",
        "..#ww#ww#ww#ww#.",
        "..#ww#ww#ww#ww#.",
        "###ww#ww#ww#ww#.",
        "#w#wwwwwwwwwww#.",
        "#wwwwwwwwwwwww#.",
        ".#wwwwwwwwwwww#.",
        "..#wwwwwwwwwww#.",
        "...#wwwwwwwww#..",
        "....#wwwwwwww#..",
        ".....#wwwwwww#..",
        ".....#########..",
    },
    {   // rectangle select
        "................",
        ".##.##.##.##.##.",
        ".#............#.",
        "................",
        ".#............#.",
        ".#............#.",
        "................",
        ".#............#.",
        ".#............#.",
        "................",
        ".#............#.",
        ".#............#.",
        "................",
        ".#............#.",
        ".##.##.##.##.##.",
        "................",
    },
    {   // lasso
        "................",
        ".....######.....",
        "...##......##...",
        "..#..........#..",
        ".#............#.",
        ".#............#.",
        ".#............#.",
        "..#..........#..",
        "...##......##...",
        ".....######.....",
        "....##..........",
        "....#...........",
        ".....#..........",
        "....#...........",
        "...#............",
        "................",
    },
    {   // magic wand
        "................",
        "...y............",
        "...y.......y....",
        ".yyyyy....yyy...",
        "...y.......y....",
        "...y..##........",
        ".....#ww#.......",
        "......#ww#......",
        ".......#bb#.....",
        "........#bb#....",
        "...y.....#bb#...",
        "..yyy.....#bb#..",
        "...y.......#bb#.",
        "............#bb#",
        ".............#b#",
        "..............#.",
    },
    {   // magnet
        "................",
        "................",
        ".....######.....",
        "...##rrrrrr##...",
        "..#rrrrrrrrrr#..",
        ".#rrrr####rrrr#.",
        ".#rrr#....#rrr#.",
        ".#rrr#....#rrr#.",
        ".#rrr#....#rrr#.",
        ".#rrr#....#rrr#.",
        ".#####....#####.",
        ".#www#....#www#.",
        ".#www#....#www#.",
        ".#####....#####.",
        "................",
        "................",
    },
    {   // clipboard
        "................",
        "......####......",
        "..####g##g####..",
        "..#oo#gggg#oo#..",
        "..#oo######oo#..",
        "..#oowwwwwwoo#..",
        "..#oow####woo#..",
        "..#oowwwwwwoo#..",
        "..#oow####woo#..",
        "..#oowwwwwwoo#..",
        "..#oow###wwoo#..",
        "..#oowwwwwwoo#..",
        "..#oooooooooo#..",
        "..############..",
        "................",
        "................",
    },
    {   // floppy
        "................",
        ".##############.",
        ".#bb#ggg##g#bb#.",
        ".#bb#ggg##g#bb#.",
        ".#bb#gggggg#bb#.",
        ".#bb########bb#.",
        ".#bbbbbbbbbbbb#.",
        ".#bbbbbbbbbbbb#.",
        ".#b##########b#.",
        ".#b#wwwwwwww#b#.",
        ".#b#w######w#b#.",
        ".#b#wwwwwwww#b#.",
        ".#b#w######w#b#.",
        ".#b#wwwwwwww#b#.",
        ".##############.",
        "................",
    },
};

struct Panel {
    HWND canvas;
    HWND tip;
    int scale;      // icon pixel, screen px
    int size;       // button, screen px
    int hot, pressed;
    bool tracking;
};

int ButtonGroup(int i) { return i >= BTN_COPY ? 2 : i >= BTN_SNAP ? 1 : 0; }

RECT ButtonRect(const Panel *p, int i) {
    int y = kPad + i * (p->size + kGap) + ButtonGroup(i) * (kGroupGap - kGap);
    RECT r = { kPad, y, kPad + p->size, y + p->size };
    return r;
}

int PanelHit(const Panel *p, int x, int y) {
    POINT pt = { x, y };
    for (int i = 0; i < BTN_COUNT; ++i) {
        RECT r = ButtonRect(p, i);
        if (PtInRect(&r, pt)) return i;
    }
    return -1;
}

COLORREF IconColor(char c) {
    switch (c) {
    case '#': return RGB(40, 40, 40);
    case 'w': return RGB(255, 255, 255);
    case 'b': return RGB(60, 110, 200);
    case 'g': return RGB(160, 160, 160);
    case 'o': return RGB(200, 150, 80);
    case 'y': return RGB(240, 200, 30);
    case 'r': return RGB(210, 50, 50);
    default:  return CLR_INVALID;
    }
}

void DrawIcon(HDC dc, int idx, int x, int y, int s) {
    HBRUSH brush = (HBRUSH)GetStockObject(DC_BRUSH);
    for (int row = 0; row < 16; ++row)
        for (int col = 0; col < 16; ++col) {
            COLORREF c = IconColor(kIcons[idx][row][col]);
            if (c == CLR_INVALID) continue;
            SetDCBrushColor(dc, c);
            RECT r = { x + col * s, y + row * s, x + (col + 1) * s, y + (row + 1) * s };
            FillRect(dc, &r, brush);
        }
}

void PanelPaint(HWND hWnd, const Panel *p) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hWnd, &ps);
    RECT rc; GetClientRect(hWnd, &rc);
    if (rc.right > 0 && rc.bottom > 0) {
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
        HGDIOBJ oldBmp = SelectObject(mem, bmp);
        FillRect(mem, &rc, GetSysColorBrush(COLOR_BTNFACE));

        const Marquee *m = Get(p->canvas);
        HTHEME theme = OpenThemeData(hWnd, L"TOOLBAR");
        for (int i = 0; i < BTN_COUNT; ++i) {
            RECT r = ButtonRect(p, i);
            bool checked = (m && i <= BTN_WAND && (int)m->tool == i) || (i == BTN_SNAP && g_snap);
            bool hot = p->hot == i && (p->pressed < 0 || p->pressed == i);
            bool down = hot && p->pressed == i;
            int state = down ? TS_PRESSED : checked ? (hot ? TS_HOTCHECKED : TS_CHECKED)
                                                    : hot ? TS_HOT : TS_NORMAL;
            if (state != TS_NORMAL) {
                if (theme) DrawThemeBackground(theme, mem, TP_BUTTON, state, &r, NULL);
                else DrawEdge(mem, &r, (down || checked) ? BDR_SUNKENOUTER : BDR_RAISEDINNER, BF_RECT);
            }
            int off = (p->size - 16 * p->scale) / 2;
            DrawIcon(mem, i, r.left + off, r.top + off, p->scale);
        }
        if (theme) CloseThemeData(theme);

        for (int first : { BTN_SNAP, BTN_COPY }) {
            RECT line = ButtonRect(p, first);
            line.top -= kGroupGap / 2 + 1;
            line.bottom = line.top + 2;
            DrawEdge(mem, &line, EDGE_ETCHED, BF_TOP);
        }

        BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, oldBmp);
        DeleteObject(bmp);
        DeleteDC(mem);
    }
    EndPaint(hWnd, &ps);
}

void PanelActivate(const Panel *p, int b) {
    Marquee *m = Get(p->canvas);
    if (!m) return;
    if (b <= BTN_WAND) SetTool(p->canvas, m, (Tool)b);
    else if (b == BTN_SNAP) ToggleSnap();
    else if (b == BTN_COPY) CopyPicture(p->canvas, m);
    else if (b == BTN_EXPORT) ExportPicture(p->canvas, m);
    SetFocus(p->canvas);   // for the canvas's keys
}

LRESULT CALLBACK PanelProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    Panel *p = (Panel *)GetWindowLongPtr(hWnd, GWLP_USERDATA);
    if (!p) return DefWindowProc(hWnd, msg, wParam, lParam);
    DebugViewerFrozenScope frozen(GetParent(p->canvas));   // Copy / Export read the picture
    int x = (short)LOWORD(lParam), y = (short)HIWORD(lParam);

    switch (msg) {
    case WM_PAINT:
        PanelPaint(hWnd, p);
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_MOUSEMOVE: {
        if (!p->tracking) {
            TRACKMOUSEEVENT t = { sizeof(t), TME_LEAVE, hWnd, 0 };
            p->tracking = TrackMouseEvent(&t) != FALSE;
        }
        int h = PanelHit(p, x, y);
        if (h != p->hot) { p->hot = h; InvalidateRect(hWnd, NULL, FALSE); }
        return 0;
    }

    case WM_MOUSELEAVE:
        p->tracking = false;
        if (p->hot >= 0) { p->hot = -1; InvalidateRect(hWnd, NULL, FALSE); }
        return 0;

    case WM_LBUTTONDOWN:
        p->pressed = PanelHit(p, x, y);
        if (p->pressed >= 0) SetCapture(hWnd);
        InvalidateRect(hWnd, NULL, FALSE);
        return 0;

    case WM_LBUTTONUP: {
        int b = p->pressed;
        p->pressed = -1;
        if (GetCapture() == hWnd) ReleaseCapture();
        InvalidateRect(hWnd, NULL, FALSE);
        if (b >= 0 && b == PanelHit(p, x, y)) PanelActivate(p, b);
        return 0;
    }

    case WM_CAPTURECHANGED:
        if (p->pressed >= 0) { p->pressed = -1; InvalidateRect(hWnd, NULL, FALSE); }
        return 0;

    case WM_THEMECHANGED:
        InvalidateRect(hWnd, NULL, FALSE);
        return 0;

    case WM_NCDESTROY:
        g_panels.erase(std::remove(g_panels.begin(), g_panels.end(), hWnd), g_panels.end());
        if (p->tip) DestroyWindow(p->tip);
        SetWindowLongPtr(hWnd, GWLP_USERDATA, 0);
        delete p;
        break;
    }
    return DefWindowProc(hWnd, msg, wParam, lParam);
}

// The panel takes the left of the canvas's rect; the canvas shrinks to make room.
HWND CreatePanel(HWND canvas) {
    HWND dlg = GetParent(canvas);
    HINSTANCE inst = (HINSTANCE)GetWindowLongPtr(dlg, GWLP_HINSTANCE);
    static bool registered = false;
    if (!registered) {
        WNDCLASSEX wc = { sizeof(wc) };
        wc.lpfnWndProc = PanelProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.lpszClassName = kPanelClass;
        registered = RegisterClassEx(&wc) != 0;
        if (!registered) return NULL;
    }

    Panel *p = new Panel();
    p->canvas = canvas;
    p->hot = p->pressed = -1;
    HDC dc = GetDC(dlg);
    int dpi = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(dlg, dc);
    p->scale = dpi >= 144 ? (dpi + 48) / 96 : 1;
    p->size = 16 * p->scale + 8;

    RECT rc;
    GetWindowRect(canvas, &rc);
    MapWindowPoints(NULL, dlg, (POINT *)&rc, 2);
    int w = p->size + 2 * kPad;
    HWND panel = CreateWindowEx(0, kPanelClass, NULL, WS_CHILD | WS_VISIBLE,
                                rc.left, rc.top, w, rc.bottom - rc.top, dlg, NULL, inst, NULL);
    if (!panel) { delete p; return NULL; }
    SetWindowLongPtr(panel, GWLP_USERDATA, (LONG_PTR)p);
    g_panels.push_back(panel);
    SetWindowPos(panel, canvas, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetWindowPos(canvas, NULL, rc.left + w + kPad, rc.top, rc.right - rc.left - w - kPad,
                 rc.bottom - rc.top, SWP_NOZORDER | SWP_NOACTIVATE);

    p->tip = CreateWindowEx(WS_EX_TOPMOST, TOOLTIPS_CLASS, NULL, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                            CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                            panel, NULL, inst, NULL);
    if (p->tip) {
        for (int i = 0; i < BTN_COUNT; ++i) {
            TOOLINFO ti = { 0 };
            ti.cbSize = sizeof(ti);
            ti.uFlags = TTF_SUBCLASS;
            ti.hwnd = panel;
            ti.uId = i;
            ti.rect = ButtonRect(p, i);
            ti.lpszText = (LPTSTR)_L(kTips[i]);
            SendMessage(p->tip, TTM_ADDTOOL, 0, (LPARAM)&ti);
        }
    }
    return panel;
}

} // anonymous namespace

void InstallViewerMarquee(HWND canvas, ViewerPictureFn picture, const char *what, const TCHAR *exportName) {
    Marquee *m = new Marquee();
    if (!GetDragPanView(canvas, &m->view)) { delete m; return; }
    m->picture = picture;
    m->what = what;
    m->exportName = exportName;
    m->tool = TOOL_HAND;
    m->drag = DRAG_NONE;
    m->grid = 8;
    SetProp(canvas, kProp, (HANDLE)m);
    m->panel = CreatePanel(canvas);
}

bool &ViewerMarqueeSnap() {
    return g_snap;
}

void ViewerMarqueeSetGrid(HWND canvas, int cell) {
    if (Marquee *m = Get(canvas)) m->grid = cell > 0 ? cell : 8;
}

void ViewerMarqueeRemove(HWND canvas) {
    Marquee *m = Get(canvas);
    if (!m) return;
    KillTimer(canvas, kAntsTimer);
    RemoveProp(canvas, kProp);
    if (m->panel && IsWindow(m->panel)) DestroyWindow(m->panel);
    delete m;
}

bool ViewerMarqueeCopy(HWND canvas) {
    Marquee *m = Get(canvas);
    if (!m || !m->has) return false;
    std::vector<uint32> px;
    int w, h;
    if (CropSelection(canvas, m, px, &w, &h))
        CopyViewerImage(GetParent(canvas), w, h, w, px.data(), (m->what + " selection").c_str());
    return true;
}

bool ViewerMarqueeSave(HWND canvas) {
    Marquee *m = Get(canvas);
    if (!m) return false;
    std::vector<uint32> px;
    int w = 0, h = 0;
    const TCHAR *name;
    if (ExportPixels(canvas, m, px, &w, &h, &name))
        SaveViewerImage(GetParent(canvas), w, h, w, px.data(), name);
    return true;
}

bool ViewerMarqueeExport(HWND canvas) {
    Marquee *m = Get(canvas);
    if (!m || !m->has) return false;
    ExportPicture(canvas, m);
    return true;
}

bool ViewerMarqueeHook(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam, LRESULT *result) {
    Marquee *m = Get(hWnd);
    if (!m || m->forwarding) return false;
    *result = 0;
    int px = (short)LOWORD(lParam), py = (short)HIWORD(lParam);

    switch (msg) {
    case WM_PAINT:
        if (!m->has && m->drag == DRAG_NONE) return false;
        Paint(hWnd, m);
        return true;

    case WM_TIMER:
        if (wParam != kAntsTimer) return false;
        m->phase = (m->phase + 1) & 7;
        InvalidateRect(hWnd, NULL, FALSE);
        return true;

    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        SetFocus(hWnd);   // for Esc, Ctrl+C/A/D, tool keys, arrows and Space
        m->clickOutside = false;
        if (m->tool == TOOL_HAND || m->space) {
            m->panning = m->space;
            if (!m->space && m->has) {   // a click here deselects; a drag still pans
                double x, y;
                ToSource(m, px, py, &x, &y);
                m->clickOutside = !InsideSel(m, x, y);
                m->downX = px; m->downY = py;
            }
            return false;   // the pan's drag
        }
        if (m->tool == TOOL_WAND) {
            double x, y;
            ToSource(m, px, py, &x, &y);
            Merge merge = HeldMerge(true);
            if (merge == MERGE_SUB) m->altMerge = true;
            if (m->has && merge == MERGE_NONE && InsideSel(m, x, y)) {
                BeginDrag(hWnd, m, px, py);
                m->wandClick = true;
            } else {
                Wand(hWnd, m, x, y, merge);
            }
            return true;
        }
        if (HeldMerge(false) == MERGE_SUB) m->altMerge = true;
        BeginDrag(hWnd, m, px, py, HeldMerge(false));
        return true;

    case WM_MBUTTONDOWN:
        SetFocus(hWnd);
        m->panning = true;
        m->forwarding = true;
        SendMessage(hWnd, WM_LBUTTONDOWN, MK_LBUTTON, lParam);
        m->forwarding = false;
        return true;

    case WM_MBUTTONUP:
        if (!m->panning) return false;
        m->panning = false;
        m->forwarding = true;
        SendMessage(hWnd, WM_LBUTTONUP, 0, lParam);
        m->forwarding = false;
        return true;

    case WM_MOUSEMOVE:
        if (m->clickOutside && (abs(px - m->downX) > kClickSlop || abs(py - m->downY) > kClickSlop))
            m->clickOutside = false;
        if (m->drag == DRAG_NONE) return false;
        Drag(hWnd, m, px, py, (wParam & MK_SHIFT) != 0);
        return true;

    case WM_LBUTTONUP: {
        m->panning = false;
        if (m->drag == DRAG_NONE) {
            if (m->clickOutside) Deselect(hWnd, m);
            m->clickOutside = false;
            return false;
        }
        if (m->drag == DRAG_LASSO)
            m->has = m->lasso.size() >= 3 && PolyArea(m->lasso) >= 1.0;
        // A click in a corner's rotate zone is still a click outside, a press that left no
        // selection where there was one is a deselect, and so is a wand click inside it.
        bool still = abs(px - m->downX) <= kClickSlop && abs(py - m->downY) <= kClickSlop;
        bool click = (m->drag == DRAG_ROTATE || m->wandClick) && still;
        bool cleared = (m->drag == DRAG_NEW || m->drag == DRAG_LASSO) && m->hadSel && !m->has;
        bool merge = m->merge != MERGE_NONE;
        m->drag = DRAG_NONE;
        m->wandClick = false;
        ReleaseCapture();
        if (merge) FinishMerge(hWnd, m);
        else if (click || cleared) Deselect(hWnd, m);
        else Changed(hWnd, m);
        return true;
    }

    case WM_CAPTURECHANGED:
        m->panning = false;
        if (m->drag != DRAG_NONE) {
            if (m->drag == DRAG_LASSO)
                m->has = m->lasso.size() >= 3 && PolyArea(m->lasso) >= 1.0;
            m->drag = DRAG_NONE;
            if (m->merge != MERGE_NONE) FinishMerge(hWnd, m);
            else Changed(hWnd, m);
        }
        return false;

    case WM_SETCURSOR: {
        if (LOWORD(lParam) != HTCLIENT || m->panning) return false;
        if (m->space) { SetCursor(LoadCursor(NULL, IDC_SIZEALL)); *result = TRUE; return true; }
        if (m->tool == TOOL_HAND) return false;
        POINT pt; GetCursorPos(&pt); ScreenToClient(hWnd, &pt);
        Hit h = HitTest(m, pt.x, pt.y);
        if (m->drag == DRAG_NONE && m->has && HeldMerge(m->tool == TOOL_WAND) != MERGE_NONE)
            h.kind = DRAG_NEW;   // Ctrl / Alt: a new shape, not a move
        SetCursor(CursorFor(m, h));
        *result = TRUE;
        return true;
    }

    case WM_KEYDOWN:
        if (wParam == VK_CONTROL || wParam == VK_SHIFT) RefreshCursor(hWnd);
        return OnKey(hWnd, m, wParam);

    case WM_SYSKEYDOWN:
        if (wParam == VK_MENU) RefreshCursor(hWnd);
        return false;

    case WM_SYSKEYUP:
        if (wParam != VK_MENU) return false;
        RefreshCursor(hWnd);
        if (!m->altMerge) return false;
        m->altMerge = false;
        return true;

    case WM_KEYUP:
        if (wParam == VK_CONTROL || wParam == VK_SHIFT) RefreshCursor(hWnd);
        if (wParam != VK_SPACE) return false;
        m->space = false;
        return true;

    case WM_KILLFOCUS:
        m->space = false;
        m->altMerge = false;
        return false;

    case WM_GETDLGCODE:
        *result = DLGC_WANTALLKEYS | DLGC_WANTARROWS;
        return true;
    }
    return false;
}
