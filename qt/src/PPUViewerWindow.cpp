#include "PPUViewerWindow.hpp"
#include "EmuApplication.hpp"
#include "EmuBinding.hpp"
#include "EmuConfig.hpp"
#include "EmuMainWindow.hpp"
#include "lua/lua_engine.h"
#include "fscompat.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPointer>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

// Last, so snes9x.h's macros don't leak into the Qt headers above.
#include "common/video/viewer_source.hpp"
#include "messages.h"

namespace pv = ppuviewer;

/* ---- Selection tools (win32's debug_viewer_marquee.cpp) ------------------- */

namespace
{

const int kAntsMs = 120;
const int kHandleHalf = 3;   // handle square, screen px
const int kHandleHit = 6;
const int kRotateReach = 18; // rotate zone outside a corner, screen px
const int kClickSlop = 3;    // a press that moves less than this is a click, screen px
const int kLassoStep = 2;    // screen px between lasso points
const double kPi = 3.14159265358979323846;

enum Shape { ShapeRect, ShapeLasso, ShapeMask };
enum DragKind { DragNone, DragNew, DragLasso, DragMove, DragScale, DragRotate };
enum Merge { MergeNone, MergeAdd, MergeSub };

struct Sel { double cx, cy, w, h, a; }; // centre, size, angle (radians); source px
struct Pt { double x, y; };
struct Seg { int x0, y0, x1, y1; };
struct Hit { DragKind kind; int hx, hy; };

const int kHandles[8][2] = { {-1,-1}, {1,-1}, {1,1}, {-1,1}, {0,-1}, {1,0}, {0,1}, {-1,0} };

/* Snap to Grid, every viewer's: the config's when a viewer has set it up. */
bool snap_fallback = false;
bool *snap_flag = &snap_fallback;
std::vector<QPointer<QWidget>> snap_panels; // repainted when it changes

double SnapTo(double v, int g) { return std::floor(v / g + 0.5) * g; }

void LocalToSource(const Sel &s, double lx, double ly, double *x, double *y)
{
    double c = std::cos(s.a), n = std::sin(s.a);
    *x = s.cx + lx * c - ly * n;
    *y = s.cy + lx * n + ly * c;
}

void SourceToLocal(const Sel &s, double x, double y, double *lx, double *ly)
{
    double c = std::cos(s.a), n = std::sin(s.a), dx = x - s.cx, dy = y - s.cy;
    *lx = dx * c + dy * n;
    *ly = -dx * n + dy * c;
}

double NormAngle(double a)
{
    while (a <= -kPi) a += 2 * kPi;
    while (a > kPi) a -= 2 * kPi;
    return a;
}

/* An unrotated selection keeps its edges on whole source pixels. */
void SnapStraight(Sel &s)
{
    if (s.a != 0) return;
    double l = std::floor(s.cx - s.w / 2 + 0.5), r = std::floor(s.cx + s.w / 2 + 0.5);
    double t = std::floor(s.cy - s.h / 2 + 0.5), b = std::floor(s.cy + s.h / 2 + 0.5);
    if (r <= l) r = l + 1;
    if (b <= t) b = t + 1;
    s.cx = (l + r) / 2; s.w = r - l;
    s.cy = (t + b) / 2; s.h = b - t;
}

bool Inside(const Sel &s, double x, double y)
{
    double lx, ly;
    SourceToLocal(s, x, y, &lx, &ly);
    return std::fabs(lx) <= s.w / 2 + 1e-9 && std::fabs(ly) <= s.h / 2 + 1e-9;
}

/* Even-odd rule. */
bool InPoly(const std::vector<Pt> &p, double x, double y)
{
    if (p.size() < 3) return false;
    bool in = false;
    for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
        if ((p[i].y > y) != (p[j].y > y) &&
            x < (p[j].x - p[i].x) * (y - p[i].y) / (p[j].y - p[i].y) + p[i].x)
            in = !in;
    return in;
}

double PolyArea(const std::vector<Pt> &p)
{
    double a = 0;
    for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
        a += p[j].x * p[i].y - p[i].x * p[j].y;
    return std::fabs(a) / 2;
}

/* A mask's set pixels: bounding box {x0, y0, x1, y1} and outline, edges merged into runs. */
void MaskOutline(const std::vector<uint8_t> &mask, int w, int h, int box[4], std::vector<Seg> &edges)
{
    auto at = [&](int x, int y) {
        return x >= 0 && y >= 0 && x < w && y < h && mask[(size_t)y * w + x] != 0;
    };
    int x0 = w, y0 = h, x1 = 0, y1 = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (at(x, y))
            {
                if (x < x0) x0 = x;
                if (x + 1 > x1) x1 = x + 1;
                if (y < y0) y0 = y;
                if (y + 1 > y1) y1 = y + 1;
            }
    edges.clear();
    for (int y = y0; y <= y1; ++y) // horizontal edges
        for (int x = x0, run = -1; x <= x1; ++x)
        {
            bool e = x < x1 && at(x, y) != at(x, y - 1);
            if (e && run < 0) run = x;
            if (!e && run >= 0) { edges.push_back({ run, y, x, y }); run = -1; }
        }
    for (int x = x0; x <= x1; ++x) // vertical edges
        for (int y = y0, run = -1; y <= y1; ++y)
        {
            bool e = y < y1 && at(x, y) != at(x - 1, y);
            if (e && run < 0) run = y;
            if (!e && run >= 0) { edges.push_back({ x, run, x, y }); run = -1; }
        }
    box[0] = x0; box[1] = y0; box[2] = x1; box[3] = y1;
}

/* The modifier held: Alt cuts, Ctrl adds (and Shift, for the wand). */
Merge HeldMerge(Qt::KeyboardModifiers mods, bool shift_adds)
{
    if (mods & Qt::AltModifier) return MergeSub;
    if ((mods & Qt::ControlModifier) || (shift_adds && (mods & Qt::ShiftModifier))) return MergeAdd;
    return MergeNone;
}

bool InTriangle(double px, double py, const double t[6])
{
    double d[3];
    for (int i = 0; i < 3; ++i)
    {
        int j = (i + 1) % 3;
        d[i] = (t[j * 2] - t[i * 2]) * (py - t[i * 2 + 1]) - (t[j * 2 + 1] - t[i * 2 + 1]) * (px - t[i * 2]);
    }
    bool neg = d[0] < 0 || d[1] < 0 || d[2] < 0, pos = d[0] > 0 || d[1] > 0 || d[2] > 0;
    return !(neg && pos);
}

/* Curved double arrow, black with a white outline: there is no stock rotate cursor. */
QCursor RotateCursor()
{
    static QCursor cursor;
    static bool made = false;
    if (made) return cursor;
    made = true;
    const int N = 32;
    const double c = 16, r = 8, a0 = 200 * kPi / 180, a1 = 340 * kPi / 180;
    double tri[2][6];
    for (int e = 0; e < 2; ++e)
    {
        double a = e ? a1 : a0, tip = a + (e ? 0.55 : -0.55);
        tri[e][0] = c + std::cos(tip) * r;     tri[e][1] = c + std::sin(tip) * r;
        tri[e][2] = c + std::cos(a) * (r - 4); tri[e][3] = c + std::sin(a) * (r - 4);
        tri[e][4] = c + std::cos(a) * (r + 4); tri[e][5] = c + std::sin(a) * (r + 4);
    }
    bool ink[N][N] = {};
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x)
        {
            double px = x + 0.5, py = y + 0.5, ang = std::atan2(py - c, px - c);
            if (ang < 0) ang += 2 * kPi;
            ink[y][x] = (std::fabs(std::hypot(px - c, py - c) - r) <= 1.0 && ang >= a0 && ang <= a1) ||
                        InTriangle(px, py, tri[0]) || InTriangle(px, py, tri[1]);
        }
    QImage image(N, N, QImage::Format_ARGB32);
    image.fill(0);
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x)
        {
            bool edge = false;
            for (int dy = -1; dy <= 1 && !edge; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                {
                    int nx = x + dx, ny = y + dy;
                    if (nx >= 0 && nx < N && ny >= 0 && ny < N && ink[ny][nx]) { edge = true; break; }
                }
            if (ink[y][x])
                image.setPixel(x, y, 0xFF000000u);
            else if (edge)
                image.setPixel(x, y, 0xFFFFFFFFu);
        }
    cursor = QCursor(QPixmap::fromImage(image), 16, 16);
    return cursor;
}

QCursor SizeCursor(const Sel &s, int hx, int hy)
{
    static const Qt::CursorShape shapes[4] = { Qt::SizeHorCursor, Qt::SizeFDiagCursor,
                                               Qt::SizeVerCursor, Qt::SizeBDiagCursor };
    double ang = std::atan2((double)hy, (double)hx) + s.a; // screen y runs down
    int oct = (int)std::floor(std::fmod(ang + kPi / 8 + 4 * kPi, kPi) / (kPi / 4));
    return QCursor(shapes[oct & 3]);
}

} // namespace

struct PPUImageView::Marquee
{
    std::function<pv::Image()> picture;
    std::function<void()> copy, save_as;
    QPointer<QWidget> panel;
    QTimer ants;
    Tool tool = ToolHand;
    Shape shape = ShapeRect;
    bool has = false;
    bool hadSel = false;     // a selection when the tool's press began
    Sel sel = {};            // ShapeRect
    std::vector<Pt> lasso;   // ShapeLasso, source px
    std::vector<uint8_t> mask; // ShapeMask: picture-sized, shifted by ox, oy
    int maskW = 0, maskH = 0, ox = 0, oy = 0;
    int mx0 = 0, my0 = 0, mx1 = 0, my1 = 0; // the mask's set pixels, mask coords
    std::vector<Seg> edges;  // its outline, mask coords
    DragKind drag = DragNone;
    Sel start = {};          // selection when the drag began
    std::vector<Pt> lassoStart;
    int oxStart = 0, oyStart = 0;
    Shape shapeStart = ShapeRect;
    Merge merge = MergeNone; // the shape being drawn joins (Ctrl) or cuts (Alt) the selection
    std::vector<uint8_t> base; // the selection before that press, picture-sized
    int baseW = 0, baseH = 0;
    std::vector<Seg> baseEdges; // its outline
    bool wandClick = false;  // wand press inside the selection: a click deselects, a drag moves
    double ax = 0, ay = 0;   // drag start, source px
    int hx = 0, hy = 0;      // scale handle, -1/0/1 per axis
    bool panning = false;    // a pan drag (Hand, middle or Space) in progress
    bool space = false;
    bool clickOutside = false; // Hand press outside the selection, not yet a drag
    int downX = 0, downY = 0;  // press position, screen px
    QPoint panStart;           // global position of the pan press
    int panH = 0, panV = 0;    // the scroll bars then
    int phase = 0;             // marching ants
    int grid = 8;              // Snap to Grid's cell, source px
    int scale = 1;             // the canvas's zoom
    int picW = 0, picH = 0;    // the picture shown, source px

    int Grid() const { return grid > 0 ? grid : 8; }

    void ToScreen(double x, double y, double *sx, double *sy) const
    {
        *sx = x * scale;
        *sy = y * scale;
    }

    void ToSource(int sx, int sy, double *x, double *y) const
    {
        *x = (double)sx / scale;
        *y = (double)sy / scale;
    }

    void HandleScreen(int hx_, int hy_, double *sx, double *sy) const
    {
        double x, y;
        LocalToSource(sel, hx_ * sel.w / 2, hy_ * sel.h / 2, &x, &y);
        ToScreen(x, y, sx, sy);
    }

    bool InMask(int x, int y) const
    {
        x -= ox; y -= oy;
        return x >= 0 && y >= 0 && x < maskW && y < maskH && mask[(size_t)y * maskW + x];
    }

    bool InsideSel(double x, double y) const
    {
        if (shape == ShapeMask) return InMask((int)std::floor(x), (int)std::floor(y));
        return shape == ShapeLasso ? InPoly(lasso, x, y) : Inside(sel, x, y);
    }

    /* The selection's bounding box, source px. */
    void Bounds(double *x0, double *y0, double *x1, double *y1) const
    {
        *x0 = *y0 = 1e30;
        *x1 = *y1 = -1e30;
        auto add = [&](double x, double y) {
            *x0 = std::fmin(*x0, x); *x1 = std::fmax(*x1, x);
            *y0 = std::fmin(*y0, y); *y1 = std::fmax(*y1, y);
        };
        if (shape == ShapeLasso)
        {
            for (const Pt &p : lasso) add(p.x, p.y);
            return;
        }
        if (shape == ShapeMask)
        {
            add(mx0 + ox, my0 + oy);
            add(mx1 + ox, my1 + oy);
            return;
        }
        for (int i = 0; i < 4; ++i)
        {
            double x, y;
            LocalToSource(sel, kHandles[i][0] * sel.w / 2, kHandles[i][1] * sel.h / 2, &x, &y);
            add(x, y);
        }
    }

    /* Every pixel of a w x h grid whose centre the selection covers, as Copy crops it. */
    template <class F> void ForEachSelPixel(int w, int h, F f) const
    {
        double x0, y0, x1, y1;
        Bounds(&x0, &y0, &x1, &y1);
        int ix0 = (int)std::fmin(w, std::fmax(0, std::floor(x0))), ix1 = (int)std::fmax(0, std::fmin(w, std::ceil(x1)));
        int iy0 = (int)std::fmin(h, std::fmax(0, std::floor(y0))), iy1 = (int)std::fmax(0, std::fmin(h, std::ceil(y1)));
        for (int y = iy0; y < iy1; ++y)
            for (int x = ix0; x < ix1; ++x)
                if (InsideSel(x + 0.5, y + 0.5)) f((size_t)y * w + x);
    }

    bool ShowHandles() const { return tool == ToolRect && shape == ShapeRect; }

    Hit HitTest(int px, int py) const
    {
        Hit h = { tool == ToolLasso ? DragLasso : DragNew, 0, 0 };
        if (!has) return h;
        double x, y;
        ToSource(px, py, &x, &y);
        bool inside = InsideSel(x, y);
        if (!ShowHandles()) // lasso: move only
        {
            if (inside) h.kind = DragMove;
            return h;
        }
        bool cramped = sel.w * scale < 3 * kHandleHit || sel.h * scale < 3 * kHandleHit;
        if (inside && cramped) { h.kind = DragMove; return h; } // handles would cover it

        for (const auto &o : kHandles)
        {
            double sx, sy;
            HandleScreen(o[0], o[1], &sx, &sy);
            if (std::fabs(px - sx) <= kHandleHit && std::fabs(py - sy) <= kHandleHit)
            {
                h.kind = DragScale; h.hx = o[0]; h.hy = o[1];
                return h;
            }
        }
        if (inside) { h.kind = DragMove; return h; }
        for (int i = 0; i < 4; ++i)
        {
            double sx, sy;
            HandleScreen(kHandles[i][0], kHandles[i][1], &sx, &sy);
            if (std::hypot(px - sx, py - sy) <= kRotateReach) { h.kind = DragRotate; return h; }
        }
        return h;
    }

    QCursor CursorFor(const Hit &h) const
    {
        switch (h.kind)
        {
        case DragMove:   return QCursor(Qt::SizeAllCursor);
        case DragScale:  return SizeCursor(sel, h.hx, h.hy);
        case DragRotate: return RotateCursor();
        default:         return QCursor(Qt::CrossCursor);
        }
    }

    /* Screen corners in drawing position: each pulled half a pixel inward so the
     * outline sits on the selection's own edge pixels. */
    std::vector<Pt> RectPath() const
    {
        double cx, cy;
        ToScreen(sel.cx, sel.cy, &cx, &cy);
        std::vector<Pt> pts(4);
        for (int i = 0; i < 4; ++i)
        {
            HandleScreen(kHandles[i][0], kHandles[i][1], &pts[i].x, &pts[i].y);
            pts[i].x += pts[i].x > cx ? -0.5 : 0.5;
            pts[i].y += pts[i].y > cy ? -0.5 : 0.5;
        }
        return pts;
    }

    std::vector<Pt> LassoPath() const
    {
        std::vector<Pt> pts(lasso.size());
        for (size_t i = 0; i < pts.size(); ++i)
            ToScreen(lasso[i].x, lasso[i].y, &pts[i].x, &pts[i].y);
        return pts;
    }

    /* A drag step; false when nothing changed. */
    bool Drag(int px, int py, bool shift)
    {
        double x, y;
        ToSource(px, py, &x, &y);
        Sel s = start;
        switch (drag)
        {
        case DragNew: {
            if (*snap_flag) // the cells the drag has crossed
            {
                int g = Grid();
                if (std::abs(px - downX) <= kClickSlop && std::abs(py - downY) <= kClickSlop) { has = false; break; }
                double c0x = std::floor(ax / g), c0y = std::floor(ay / g), c1x = std::floor(x / g), c1y = std::floor(y / g);
                if (shift) // square
                {
                    double d = std::fmax(std::fabs(c1x - c0x), std::fabs(c1y - c0y));
                    c1x = c0x + (c1x < c0x ? -d : d);
                    c1y = c0y + (c1y < c0y ? -d : d);
                }
                double l = std::fmin(c0x, c1x) * g, r = (std::fmax(c0x, c1x) + 1) * g;
                double t = std::fmin(c0y, c1y) * g, b = (std::fmax(c0y, c1y) + 1) * g;
                sel = { (l + r) / 2, (t + b) / 2, r - l, b - t, 0 };
                has = true;
                break;
            }
            double bx = std::floor(x + 0.5), by = std::floor(y + 0.5);
            if (shift) // square
            {
                double d = std::fmax(std::fabs(bx - ax), std::fabs(by - ay));
                bx = ax + (bx < ax ? -d : d);
                by = ay + (by < ay ? -d : d);
            }
            double l = std::fmin(ax, bx), r = std::fmax(ax, bx), t = std::fmin(ay, by), b = std::fmax(ay, by);
            sel = { (l + r) / 2, (t + b) / 2, r - l, b - t, 0 };
            has = r > l && b > t;
            break;
        }
        case DragLasso: {
            double lx, ly;
            ToScreen(lasso.back().x, lasso.back().y, &lx, &ly);
            if (std::hypot(px - lx, py - ly) < kLassoStep) return false;
            lasso.push_back({ x, y });
            break;
        }
        case DragMove: {
            double dx = std::floor(x - ax + 0.5), dy = std::floor(y - ay + 0.5);
            if (*snap_flag) // a straight rectangle's corner onto the grid, else whole cells
            {
                int g = Grid();
                if (shape == ShapeRect && s.a == 0)
                {
                    double l = s.cx - s.w / 2, t = s.cy - s.h / 2;
                    dx = SnapTo(l + dx, g) - l;
                    dy = SnapTo(t + dy, g) - t;
                }
                else
                {
                    dx = SnapTo(dx, g);
                    dy = SnapTo(dy, g);
                }
            }
            if (shape == ShapeLasso)
            {
                lasso = lassoStart;
                for (Pt &p : lasso) { p.x += dx; p.y += dy; }
            }
            else if (shape == ShapeMask)
            {
                ox = oxStart + (int)dx;
                oy = oyStart + (int)dy;
            }
            else
            {
                s.cx += dx;
                s.cy += dy;
                sel = s;
            }
            break;
        }
        case DragScale: {
            double lx, ly;
            SourceToLocal(s, x, y, &lx, &ly);
            double l = -s.w / 2, r = s.w / 2, t = -s.h / 2, b = s.h / 2;
            double minSize = 1;
            if (s.a == 0 && *snap_flag) // edges on grid lines, a cell at least
            {
                int g = Grid();
                lx = SnapTo(s.cx + lx, g) - s.cx;
                ly = SnapTo(s.cy + ly, g) - s.cy;
                minSize = g;
            }
            else if (s.a == 0) // whole pixels
            {
                lx = std::floor(s.cx + lx + 0.5) - s.cx;
                ly = std::floor(s.cy + ly + 0.5) - s.cy;
            }
            if (hx < 0) l = std::fmin(lx, r - minSize);
            if (hx > 0) r = std::fmax(lx, l + minSize);
            if (hy < 0) t = std::fmin(ly, b - minSize);
            if (hy > 0) b = std::fmax(ly, t + minSize);
            if (shift && hx && hy) // keep the aspect ratio
            {
                double ratio = s.w / s.h, w = r - l, h = b - t;
                if (w / ratio > h) h = w / ratio; else w = h * ratio;
                if (s.a == 0) { w = std::fmax(1, std::floor(w + 0.5)); h = std::fmax(1, std::floor(h + 0.5)); }
                if (hx < 0) l = r - w; else r = l + w;
                if (hy < 0) t = b - h; else b = t + h;
            }
            double cx, cy;
            LocalToSource(s, (l + r) / 2, (t + b) / 2, &cx, &cy);
            sel = { cx, cy, r - l, b - t, s.a };
            break;
        }
        case DragRotate: {
            double turn = std::atan2(y - s.cy, x - s.cx) - std::atan2(ay - s.cy, ax - s.cx);
            double a = NormAngle(s.a + turn);
            if (shift) a = std::floor(a / (kPi / 12) + 0.5) * (kPi / 12); // 15 degree steps
            if (std::fabs(a) < kPi / 180) a = 0;                          // detent at straight
            s.a = a;
            SnapStraight(s);
            sel = s;
            break;
        }
        default:
            return false;
        }
        return true;
    }

    /* merge: a new shape that joins or cuts the selection, drawn even over it. */
    Hit BeginDrag(int px, int py, Merge merge_ = MergeNone)
    {
        Hit h = HitTest(px, py);
        if (merge_ != MergeNone && has)
            h = { tool == ToolLasso ? DragLasso : DragNew, 0, 0 };
        double x, y;
        ToSource(px, py, &x, &y);
        drag = h.kind;
        hx = h.hx; hy = h.hy;
        downX = px; downY = py;
        start = sel;
        lassoStart = lasso;
        oxStart = ox;
        oyStart = oy;
        shapeStart = shape;
        wandClick = false;
        hadSel = has;
        merge = MergeNone;
        if (merge_ != MergeNone && has && picW > 0 && picH > 0)
        {
            merge = merge_;
            baseW = picW; baseH = picH;
            base.assign((size_t)picW * picH, 0);
            ForEachSelPixel(picW, picH, [this](size_t i) { base[i] = 1; });
            int box[4];
            MaskOutline(base, picW, picH, box, baseEdges);
        }
        if (h.kind == DragNew || h.kind == DragLasso)
        {
            bool cells = *snap_flag && h.kind == DragNew; // the pressed cell, not a corner
            ax = cells ? x : std::floor(x + 0.5);
            ay = cells ? y : std::floor(y + 0.5);
            has = false;
            shape = h.kind == DragLasso ? ShapeLasso : ShapeRect;
            if (h.kind == DragLasso) lasso.assign(1, Pt{ x, y });
        }
        else
        {
            ax = x;
            ay = y;
        }
        return h;
    }

    /* The selected pixels of `p`, cropped to it. */
    bool Crop(const pv::Image &p, pv::Image &out) const
    {
        double minX, minY, maxX, maxY;
        Bounds(&minX, &minY, &maxX, &maxY);
        int x0 = (int)std::fmax(0, std::floor(minX + 1e-6)), x1 = (int)std::fmin(p.width, std::ceil(maxX - 1e-6));
        int y0 = (int)std::fmax(0, std::floor(minY + 1e-6)), y1 = (int)std::fmin(p.height, std::ceil(maxY - 1e-6));
        if (x1 <= x0 || y1 <= y0) return false;
        out.width = x1 - x0;
        out.height = y1 - y0;
        out.pixels.assign((size_t)out.width * out.height, 0u);
        bool straight = shape == ShapeRect && sel.a == 0;
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x)
                if (straight || InsideSel(x + 0.5, y + 0.5))
                    out.pixels[(size_t)(y - y0) * out.width + (x - x0)] = p.row(y)[x];
        return true;
    }

    /* A deselect keeps the current tool, so the next drag selects again. */
    void Deselect()
    {
        has = false;
        drag = DragNone;
    }

    /* Takes the mask: its bounding box and outline, unshifted. */
    void SetMask(std::vector<uint8_t> &m, int w, int h)
    {
        mask.swap(m);
        maskW = w; maskH = h;
        ox = oy = 0;
        int box[4];
        MaskOutline(mask, w, h, box, edges);
        mx0 = box[0]; my0 = box[1]; mx1 = box[2]; my1 = box[3];
    }

    /* Ends a Ctrl / Alt drag: the shape just drawn joins or cuts the selection from
     * before the press. A press that drew nothing leaves that selection as it was. */
    void FinishMerge()
    {
        Merge how = merge;
        merge = MergeNone;
        baseEdges.clear();
        std::vector<uint8_t> m;
        m.swap(base);
        if (!has)
        {
            shape = shapeStart;
            sel = start;
            lasso = lassoStart;
            has = true;
            return;
        }
        uint8_t v = how == MergeAdd ? 1 : 0;
        ForEachSelPixel(baseW, baseH, [&](size_t i) { m[i] = v; });
        bool any = false;
        for (uint8_t b : m) if (b) { any = true; break; }
        if (!any) { Deselect(); return; }
        SetMask(m, baseW, baseH);
        shape = ShapeMask;
        has = true;
    }

    /* Magic wand: the 4-connected area of the clicked pixel's exact colour, joining
     * (Ctrl or Shift) or cut from (Alt) the current selection. A plain click off the
     * picture deselects. */
    void Wand(double sx, double sy, Merge how)
    {
        int cx = (int)std::floor(sx), cy = (int)std::floor(sy);
        std::vector<uint8_t> m;
        int w = 0, h = 0;
        const pv::Image p = picture();
        if (!(cx < 0 || cy < 0 || cx >= p.width || cy >= p.height))
        {
            w = p.width; h = p.height;
            m.assign((size_t)w * h, 0);
            uint32_t c = p.row(cy)[cx];
            std::vector<int> stack(1, cy * w + cx);
            m[(size_t)cy * w + cx] = 1;
            while (!stack.empty())
            {
                int i = stack.back(), x = i % w, y = i / w;
                stack.pop_back();
                const int nb[4][2] = { { x - 1, y }, { x + 1, y }, { x, y - 1 }, { x, y + 1 } };
                for (const auto &n : nb)
                {
                    if (n[0] < 0 || n[1] < 0 || n[0] >= w || n[1] >= h) continue;
                    size_t j = (size_t)n[1] * w + n[0];
                    if (m[j] || p.row(n[1])[n[0]] != c) continue;
                    m[j] = 1;
                    stack.push_back((int)j);
                }
            }
        }
        if (m.empty())
        {
            if (how == MergeNone && has) Deselect();
            return;
        }
        if (how == MergeSub && !has) return; // nothing to cut from
        if (how != MergeNone && has)
        {
            std::vector<uint8_t> old(m.size(), 0);
            ForEachSelPixel(w, h, [&](size_t i) { old[i] = 1; });
            bool any = false;
            for (size_t i = 0; i < m.size(); ++i)
            {
                m[i] = how == MergeAdd ? (m[i] | old[i]) : (old[i] && !m[i]);
                any = any || m[i];
            }
            if (!any) { Deselect(); return; }
        }
        SetMask(m, w, h);
        shape = ShapeMask;
        has = true;
    }

    void Nudge(double dx, double dy)
    {
        if (shape == ShapeLasso)
        {
            for (Pt &p : lasso) { p.x += dx; p.y += dy; }
        }
        else if (shape == ShapeMask)
        {
            ox += (int)dx;
            oy += (int)dy;
        }
        else
        {
            sel.cx += dx;
            sel.cy += dy;
        }
    }
};

namespace
{

/* Marching ants: a white line under black dashes running along the path. */
void DrawAnts(QPainter &p, const std::vector<Pt> &pts, bool closed, int phase)
{
    if (pts.size() < 2) return;
    QPolygon poly;
    for (const Pt &pt : pts)
        poly << QPoint((int)std::floor(pt.x), (int)std::floor(pt.y));
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(Qt::white, 1));
    if (closed) p.drawPolygon(poly); else p.drawPolyline(poly);
    QPen black(Qt::black, 1);
    black.setDashPattern({ 4, 4 });
    black.setDashOffset(phase);
    p.setPen(black);
    if (closed) p.drawPolygon(poly); else p.drawPolyline(poly);
}

/* A mask's outline: every edge between a selected and an unselected pixel, with the
 * dashes keyed to screen position so neighbouring edges line up. */
void DrawEdgeAnts(QPainter &p, int scale, const std::vector<Seg> &edges,
                  int ox, int oy, int phase)
{
    std::vector<QLine> lines;
    lines.reserve(edges.size());
    for (const Seg &e : edges)
        lines.emplace_back((e.x0 + ox) * scale, (e.y0 + oy) * scale, (e.x1 + ox) * scale, (e.y1 + oy) * scale);
    p.setPen(QPen(Qt::white, 1));
    p.drawLines(lines.data(), (int)lines.size());
    QPen black(Qt::black, 1);
    black.setDashPattern({ 4, 4 });
    for (const QLine &l : lines)
    {
        black.setDashOffset(l.x1() + l.y1() + phase);
        p.setPen(black);
        p.drawLine(l);
    }
}

/* ---- The tool panel ---- */

enum { BtnHand, BtnRect, BtnLasso, BtnWand, BtnSnap, BtnCopy, BtnExport, BtnCount }; // tools match Tool

const char *const kTips[BtnCount] = {
    QT_TRANSLATE_NOOP("PPUViewerWindow", "Hand (H)"),
    QT_TRANSLATE_NOOP("PPUViewerWindow", "Rectangle Select (M): Ctrl+drag adds, Alt+drag removes"),
    QT_TRANSLATE_NOOP("PPUViewerWindow", "Lasso Select (L): Ctrl+drag adds, Alt+drag removes"),
    QT_TRANSLATE_NOOP("PPUViewerWindow", "Magic Wand (W): Ctrl+click adds, Alt+click removes"),
    QT_TRANSLATE_NOOP("PPUViewerWindow", "Snap to Grid (G): Rectangle Select and moves follow the tile grid"),
    QT_TRANSLATE_NOOP("PPUViewerWindow", "Copy to Clipboard (Ctrl+C)"),
    QT_TRANSLATE_NOOP("PPUViewerWindow", "Export to PNG..."),
};

/* 16x16 icons: # outline, w white, b blue, g grey, o board, y spark, r red. */
const char *const kIcons[BtnCount][16] = {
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

QIcon IconFor(int idx, qreal dpr)
{
    const int s = std::max(1, (int)std::ceil(dpr));
    QPixmap pixmap(16 * s, 16 * s);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    for (int row = 0; row < 16; ++row)
        for (int col = 0; col < 16; ++col)
        {
            QColor c;
            switch (kIcons[idx][row][col])
            {
            case '#': c = QColor(40, 40, 40); break;
            case 'w': c = QColor(255, 255, 255); break;
            case 'b': c = QColor(60, 110, 200); break;
            case 'g': c = QColor(160, 160, 160); break;
            case 'o': c = QColor(200, 150, 80); break;
            case 'y': c = QColor(240, 200, 30); break;
            case 'r': c = QColor(210, 50, 50); break;
            default: continue;
            }
            p.fillRect(col * s, row * s, s, s, c);
        }
    p.end();
    pixmap.setDevicePixelRatio(s);
    return QIcon(pixmap);
}

/* Hand, Rectangle Select, Lasso, Magic Wand | Snap to Grid | Copy, Export to PNG,
 * as win32's toolbox strip left of the canvas. */
class ViewerToolPanel : public QWidget
{
  public:
    ViewerToolPanel(PPUImageView *canvas_, QWidget *parent = nullptr)
        : QWidget(parent), canvas(canvas_)
    {
        auto layout = new QVBoxLayout(this);
        layout->setContentsMargins(2, 2, 2, 2);
        layout->setSpacing(2);
        const qreal dpr = devicePixelRatioF();
        for (int i = 0; i < BtnCount; ++i)
        {
            if (i == BtnSnap || i == BtnCopy)
            {
                auto line = new QFrame;
                line->setFrameShape(QFrame::HLine);
                line->setFrameShadow(QFrame::Sunken);
                layout->addSpacing(2);
                layout->addWidget(line);
                layout->addSpacing(2);
            }
            auto button = new QToolButton;
            button->setIcon(IconFor(i, dpr));
            button->setIconSize(QSize(16, 16));
            button->setAutoRaise(true);
            button->setFocusPolicy(Qt::NoFocus);
            button->setCheckable(i <= BtnSnap);
            button->setToolTip(PPUViewerWindow::tr(kTips[i]));
            QObject::connect(button, &QToolButton::clicked, this, [this, i] { activate(i); });
            buttons[i] = button;
            layout->addWidget(button);
        }
        layout->addStretch();
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
        sync();
    }

    void sync()
    {
        for (int i = 0; i <= BtnWand; ++i)
            buttons[i]->setChecked(canvas && (int)canvas->tool() == i);
        buttons[BtnSnap]->setChecked(*snap_flag);
    }

  private:
    void activate(int b)
    {
        if (!canvas) return;
        if (b <= BtnWand)
            canvas->setTool((PPUImageView::Tool)b);
        else if (b == BtnSnap)
        {
            *snap_flag = !*snap_flag;
            for (auto &p : snap_panels)
                if (p) static_cast<ViewerToolPanel *>(p.data())->sync();
        }
        else if (b == BtnCopy)
            canvas->runCopy();
        else if (b == BtnExport)
            canvas->runExport();
        sync();
        canvas->setFocus(); // for the canvas's keys
    }

    QPointer<PPUImageView> canvas;
    QToolButton *buttons[BtnCount] = {};
};

void ToggleSnap()
{
    *snap_flag = !*snap_flag;
    for (auto &p : snap_panels)
        if (p) static_cast<ViewerToolPanel *>(p.data())->sync();
}

} // namespace

/* ---- PPUImageView -------------------------------------------------------- */

PPUImageView::PPUImageView(QWidget *parent)
    : QWidget(parent)
{
    setContextMenuPolicy(Qt::DefaultContextMenu);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

PPUImageView::~PPUImageView() = default;

void PPUImageView::setImage(const ppuviewer::Image &image)
{
    if (image.empty())
    {
        picture = QImage();
        applySize();
        update();
        return;
    }

    /* QImage does not own the pixels it is handed, so copy them: the source
     * buffer belongs to the caller's render and is about to be reused. */
    picture = QImage((const uchar *)image.pixels.data(), image.width, image.height,
                     image.width * 4, QImage::Format_ARGB32)
                  .copy();
    applySize();
    update();
}

void PPUImageView::setZoom(int zoom)
{
    zoom_factor = std::max(1, zoom);
    applySize();
    update();
}

void PPUImageView::setFitToWidget(bool fit)
{
    fit_to_widget = fit;
    setSizePolicy(fit ? QSizePolicy::Expanding : QSizePolicy::Fixed,
                  fit ? QSizePolicy::Expanding : QSizePolicy::Fixed);
    if (fit)
    {
        // Drop whatever setFixedSize left behind; from here the widget's size
        // is the caller's business and every picture is scaled into it.
        setMinimumSize(0, 0);
        setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    }
    applySize();
    update();
}

void PPUImageView::setBackground(QColor color)
{
    background = color;
    update();
}

void PPUImageView::setBackgroundAround(QColor color)
{
    setBackground(color);
    QWidget *viewport = parentWidget();
    if (!viewport || !qobject_cast<QScrollArea *>(viewport->parentWidget()))
        return;
    QPalette p = viewport->palette();
    if (p.color(viewport->backgroundRole()) == color)
        return;
    p.setColor(viewport->backgroundRole(), color);
    viewport->setPalette(p);
}

void PPUImageView::applySize()
{
    if (fit_to_widget)
        return;
    if (picture.isNull())
    {
        setFixedSize(1, 1);
        return;
    }
    setFixedSize(picture.width() * zoom_factor, picture.height() * zoom_factor);
}

void PPUImageView::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.fillRect(rect(), background);
    if (picture.isNull())
        return;

    if (!fit_to_widget)
    {
        painter.drawImage(QRect(0, 0, picture.width() * zoom_factor,
                                picture.height() * zoom_factor),
                          picture);
        if (mq)
            paintMarquee(painter);
        return;
    }

    const int scale = std::max(1, std::min(width() / std::max(1, picture.width()),
                                           height() / std::max(1, picture.height())));
    const int w = picture.width() * scale;
    const int h = picture.height() * scale;
    painter.drawImage(QRect((width() - w) / 2, (height() - h) / 2, w, h), picture);
}

void PPUImageView::paintMarquee(QPainter &p)
{
    Marquee *m = mq.get();
    m->scale = zoom_factor;
    if (m->merge != MergeNone) // the selection the new shape joins or cuts
        DrawEdgeAnts(p, m->scale, m->baseEdges, 0, 0, m->phase);
    if (m->drag == DragLasso)
        DrawAnts(p, m->LassoPath(), false, m->phase);
    else if (m->has && m->shape == ShapeMask)
        DrawEdgeAnts(p, m->scale, m->edges, m->ox, m->oy, m->phase);
    else if (m->has)
        DrawAnts(p, m->shape == ShapeLasso ? m->LassoPath() : m->RectPath(), true, m->phase);

    if (m->has && m->ShowHandles() && m->drag != DragNew)
    {
        p.setPen(QPen(Qt::black, 1));
        for (const auto &o : kHandles)
        {
            double sx, sy;
            m->HandleScreen(o[0], o[1], &sx, &sy);
            int x = (int)std::floor(sx), y = (int)std::floor(sy);
            const QRect box(x - kHandleHalf, y - kHandleHalf, 2 * kHandleHalf + 1, 2 * kHandleHalf + 1);
            p.fillRect(box, Qt::white);
            p.drawRect(box.adjusted(0, 0, -1, -1));
        }
    }

    if (m->drag != DragNone && (m->has || m->drag == DragLasso))
    {
        QString text;
        const Sel &s = m->sel;
        if (m->shape != ShapeRect)
        {
            double x0, y0, x1, y1;
            m->Bounds(&x0, &y0, &x1, &y1);
            text = QStringLiteral("%1 x %2  at %3, %4")
                       .arg(std::ceil(x1) - std::floor(x0)).arg(std::ceil(y1) - std::floor(y0))
                       .arg(std::floor(x0)).arg(std::floor(y0));
        }
        else if (m->drag == DragRotate || s.a != 0)
            text = QStringLiteral("%1 x %2  %3°").arg(s.w).arg(s.h).arg(s.a * 180 / kPi, 0, 'f', 1);
        else
            text = QStringLiteral("%1 x %2  at %3, %4").arg(s.w).arg(s.h).arg(s.cx - s.w / 2).arg(s.cy - s.h / 2);
        // In the visible part of the canvas, as win32's sits in its client area.
        const QPoint corner = visibleRegion().boundingRect().topLeft() + QPoint(4, 4);
        const QFontMetrics metrics(font());
        const QRect box(corner, metrics.size(Qt::TextSingleLine, text));
        p.fillRect(box, Qt::black);
        p.setPen(Qt::white);
        p.drawText(box, Qt::AlignLeft | Qt::AlignVCenter, text);
    }
}

QAbstractScrollArea *PPUImageView::scrollArea() const
{
    QWidget *viewport = parentWidget();
    return viewport ? qobject_cast<QAbstractScrollArea *>(viewport->parentWidget()) : nullptr;
}

bool PPUImageView::sourcePixel(const QPoint &position, int *x, int *y) const
{
    if (picture.isNull())
        return false;
    if (fit_to_widget)
    {
        const int scale = std::max(1, std::min(width() / std::max(1, picture.width()),
                                               height() / std::max(1, picture.height())));
        *x = (position.x() - (width() - picture.width() * scale) / 2) / scale;
        *y = (position.y() - (height() - picture.height() * scale) / 2) / scale;
    }
    else
    {
        *x = position.x() / zoom_factor;
        *y = position.y() / zoom_factor;
    }
    return *x >= 0 && *x < picture.width() && *y >= 0 && *y < picture.height();
}

void PPUImageView::enableMarquee(std::function<ppuviewer::Image()> picture_fn,
                                 std::function<void()> copy, std::function<void()> save_as)
{
    if (!mq)
    {
        mq = std::make_unique<Marquee>();
        mq->ants.setInterval(kAntsMs);
        connect(&mq->ants, &QTimer::timeout, this, [this] {
            mq->phase = (mq->phase + 1) & 7;
            update();
        });
    }
    mq->picture = std::move(picture_fn);
    mq->copy = std::move(copy);
    mq->save_as = std::move(save_as);
    setFocusPolicy(Qt::ClickFocus); // for Esc, Ctrl+C/A/D, tool keys, arrows and Space
    setMouseTracking(true);         // the cursor follows the handles
}

void PPUImageView::setMarqueeGrid(int cell)
{
    if (mq)
        mq->grid = cell > 0 ? cell : 8;
}

bool PPUImageView::hasSelection() const
{
    return mq && mq->has;
}

PPUImageView::Tool PPUImageView::tool() const
{
    return mq ? mq->tool : ToolHand;
}

void PPUImageView::setTool(Tool t)
{
    if (!mq || mq->tool == t)
        return;
    mq->tool = t;
    if (mq->panel)
        static_cast<ViewerToolPanel *>(mq->panel.data())->sync();
    refreshCursor();
    update(); // handles
}

ppuviewer::Image PPUImageView::fullPicture()
{
    return mq && mq->picture ? mq->picture() : ppuviewer::Image();
}

bool PPUImageView::selectionPicture(ppuviewer::Image &out)
{
    if (!hasSelection())
        return false;
    const pv::Image p = fullPicture();
    if (mq->Crop(p, out))
        return true;
    QApplication::beep(); // nothing of the picture inside it
    return false;
}

void PPUImageView::runCopy()
{
    if (mq && mq->copy)
        mq->copy();
}

void PPUImageView::runExport()
{
    if (mq && mq->save_as)
        mq->save_as();
}

void PPUImageView::marqueeChanged()
{
    if (mq->has || mq->merge != MergeNone)
    {
        if (!mq->ants.isActive())
            mq->ants.start();
    }
    else
        mq->ants.stop();
    update();
}

/* The cursor for the tool and keys now, without waiting for a mouse move. */
void PPUImageView::refreshCursor()
{
    if (!mq || mq->panning)
        return;
    if (mq->space)
    {
        setCursor(Qt::SizeAllCursor);
        return;
    }
    if (mq->tool == ToolHand)
    {
        unsetCursor();
        return;
    }
    mq->scale = zoom_factor;
    mq->picW = picture.width();
    mq->picH = picture.height();
    const QPoint position = mapFromGlobal(QCursor::pos());
    Hit h = mq->HitTest(position.x(), position.y());
    if (mq->drag == DragNone && mq->has &&
        HeldMerge(QApplication::queryKeyboardModifiers(), mq->tool == ToolWand) != MergeNone)
        h.kind = DragNew; // Ctrl / Alt: a new shape, not a move
    setCursor(mq->CursorFor(h));
}

void PPUImageView::mousePressEvent(QMouseEvent *event)
{
    const QPoint position = event->position().toPoint();

    if (!mq)
    {
        int x, y;
        if (event->button() != Qt::LeftButton || !sourcePixel(position, &x, &y))
        {
            QWidget::mousePressEvent(event);
            return;
        }
        Q_EMIT clicked(x, y);
        return;
    }

    Marquee *m = mq.get();
    m->scale = zoom_factor;
    m->picW = picture.width();
    m->picH = picture.height();
    const int px = position.x(), py = position.y();

    auto beginPan = [&] {
        m->panning = true;
        m->panStart = event->globalPosition().toPoint();
        if (auto area = scrollArea())
        {
            m->panH = area->horizontalScrollBar()->value();
            m->panV = area->verticalScrollBar()->value();
        }
        setCursor(Qt::SizeAllCursor);
    };

    if (event->button() == Qt::MiddleButton)
    {
        setFocus();
        beginPan();
        event->accept();
        return;
    }
    if (event->button() != Qt::LeftButton)
    {
        QWidget::mousePressEvent(event);
        return;
    }

    setFocus();
    m->clickOutside = false;
    if (m->tool == ToolHand || m->space)
    {
        if (!m->space && m->has) // a click here deselects; a drag still pans
        {
            double x, y;
            m->ToSource(px, py, &x, &y);
            m->clickOutside = !m->InsideSel(x, y);
        }
        m->downX = px; m->downY = py;
        const bool hand_click = !m->space;
        beginPan();
        int x, y;
        if (hand_click && sourcePixel(position, &x, &y))
            Q_EMIT clicked(x, y);
        return;
    }
    if (m->tool == ToolWand)
    {
        double x, y;
        m->ToSource(px, py, &x, &y);
        const Merge merge = HeldMerge(event->modifiers(), true);
        if (m->has && merge == MergeNone && m->InsideSel(x, y))
        {
            const Hit h = m->BeginDrag(px, py);
            m->wandClick = true;
            setCursor(m->CursorFor(h));
        }
        else
            m->Wand(x, y, merge);
        marqueeChanged();
        return;
    }
    const Hit h = m->BeginDrag(px, py, HeldMerge(event->modifiers(), false));
    setCursor(m->CursorFor(h));
    marqueeChanged();
}

void PPUImageView::mouseMoveEvent(QMouseEvent *event)
{
    if (!mq)
    {
        QWidget::mouseMoveEvent(event);
        return;
    }
    Marquee *m = mq.get();
    m->scale = zoom_factor;
    const QPoint position = event->position().toPoint();
    const int px = position.x(), py = position.y();

    if (m->panning)
    {
        if (m->clickOutside && (std::abs(px - m->downX) > kClickSlop || std::abs(py - m->downY) > kClickSlop))
            m->clickOutside = false;
        if (auto area = scrollArea())
        {
            const QPoint delta = event->globalPosition().toPoint() - m->panStart;
            area->horizontalScrollBar()->setValue(m->panH - delta.x());
            area->verticalScrollBar()->setValue(m->panV - delta.y());
        }
        return;
    }
    if (m->drag == DragNone)
    {
        refreshCursor();
        return;
    }
    if (m->Drag(px, py, event->modifiers() & Qt::ShiftModifier))
        marqueeChanged();
}

void PPUImageView::mouseReleaseEvent(QMouseEvent *event)
{
    if (!mq)
    {
        QWidget::mouseReleaseEvent(event);
        return;
    }
    Marquee *m = mq.get();
    const QPoint position = event->position().toPoint();
    const int px = position.x(), py = position.y();

    if (m->panning && (event->button() == Qt::MiddleButton || event->button() == Qt::LeftButton))
    {
        m->panning = false;
        if (m->clickOutside)
        {
            m->Deselect();
            marqueeChanged();
        }
        m->clickOutside = false;
        refreshCursor();
        return;
    }
    if (event->button() != Qt::LeftButton || m->drag == DragNone)
    {
        QWidget::mouseReleaseEvent(event);
        return;
    }

    if (m->drag == DragLasso)
        m->has = m->lasso.size() >= 3 && PolyArea(m->lasso) >= 1.0;
    // A click in a corner's rotate zone is still a click outside, a press that left no
    // selection where there was one is a deselect, and so is a wand click inside it.
    const bool still = std::abs(px - m->downX) <= kClickSlop && std::abs(py - m->downY) <= kClickSlop;
    const bool click = (m->drag == DragRotate || m->wandClick) && still;
    const bool cleared = (m->drag == DragNew || m->drag == DragLasso) && m->hadSel && !m->has;
    const bool merge = m->merge != MergeNone;
    m->drag = DragNone;
    m->wandClick = false;
    if (merge)
        m->FinishMerge();
    else if (click || cleared)
        m->Deselect();
    marqueeChanged();
    refreshCursor();
}

void PPUImageView::wheelEvent(QWheelEvent *event)
{
    if (fit_to_widget || !(event->modifiers() & Qt::ControlModifier))
    {
        QWidget::wheelEvent(event); // the scroll area scrolls
        return;
    }
    event->accept();
    // One zoom step per notch about the pointer; fine wheels and touchpads add up first.
    wheel_zoom += event->angleDelta().y();
    const int notches = wheel_zoom / 120;
    wheel_zoom -= notches * 120;
    if (!notches)
        return;
    const int zoom = std::clamp(zoom_factor + notches, 1, 9);
    if (zoom == zoom_factor)
        return;

    const QPointF position = event->position();
    const double sx = position.x() / zoom_factor, sy = position.y() / zoom_factor;
    QAbstractScrollArea *area = scrollArea();
    const QPoint in_view = area ? area->viewport()->mapFromGlobal(mapToGlobal(position.toPoint())) : QPoint();

    Q_EMIT wheelZoom(zoom); // the viewer's zoom combo, then its handler
    if (zoom_factor != zoom)
        setZoom(zoom);      // nothing connected

    if (area) // the source pixel under the pointer stays put
    {
        area->horizontalScrollBar()->setValue((int)std::lround(sx * zoom) - in_view.x());
        area->verticalScrollBar()->setValue((int)std::lround(sy * zoom) - in_view.y());
    }
}

void PPUImageView::keyPressEvent(QKeyEvent *event)
{
    if (!mq)
    {
        QWidget::keyPressEvent(event);
        return;
    }
    Marquee *m = mq.get();
    const int key = event->key();
    const auto mods = event->modifiers();
    const bool ctrl = mods & Qt::ControlModifier;
    const bool shift = mods & Qt::ShiftModifier;
    const bool alt = mods & Qt::AltModifier;

    if (key == Qt::Key_Control || key == Qt::Key_Shift || key == Qt::Key_Alt)
    {
        refreshCursor();
        QWidget::keyPressEvent(event);
        return;
    }
    if (key == Qt::Key_Space)
    {
        if (!event->isAutoRepeat())
        {
            m->space = true;
            refreshCursor();
        }
        return;
    }
    if (key == Qt::Key_Escape || key == Qt::Key_Delete || (ctrl && key == Qt::Key_D))
    {
        m->Deselect();
        marqueeChanged();
        return;
    }
    if (ctrl && key == Qt::Key_A)
    {
        const int w = picture.width(), h = picture.height();
        if (w > 0 && h > 0)
        {
            m->shape = ShapeRect;
            m->sel = { w / 2.0, h / 2.0, (double)w, (double)h, 0 };
            m->has = true;
            marqueeChanged();
        }
        return;
    }
    if (ctrl && key == Qt::Key_C)
    {
        runCopy();
        return;
    }
    if (!ctrl && !alt && m->drag == DragNone)
    {
        switch (key)
        {
        case Qt::Key_H: setTool(ToolHand); return;
        case Qt::Key_M: setTool(ToolRect); return;
        case Qt::Key_L: setTool(ToolLasso); return;
        case Qt::Key_W: setTool(ToolWand); return;
        case Qt::Key_G:
            ToggleSnap();
            return;
        default:
            break;
        }
    }
    if (m->tool != ToolHand && m->has && m->drag == DragNone &&
        (key == Qt::Key_Left || key == Qt::Key_Right || key == Qt::Key_Up || key == Qt::Key_Down))
    {
        const double step = (shift || *snap_flag) ? m->Grid() : 1; // Shift or Snap to Grid: one cell
        const double dx = key == Qt::Key_Left ? -step : key == Qt::Key_Right ? step : 0;
        const double dy = key == Qt::Key_Up ? -step : key == Qt::Key_Down ? step : 0;
        m->Nudge(dx, dy);
        marqueeChanged();
        return;
    }
    QWidget::keyPressEvent(event);
}

void PPUImageView::keyReleaseEvent(QKeyEvent *event)
{
    if (!mq)
    {
        QWidget::keyReleaseEvent(event);
        return;
    }
    const int key = event->key();
    if (key == Qt::Key_Control || key == Qt::Key_Shift || key == Qt::Key_Alt)
        refreshCursor();
    if (key == Qt::Key_Space && !event->isAutoRepeat())
    {
        mq->space = false;
        refreshCursor();
        return;
    }
    QWidget::keyReleaseEvent(event);
}

void PPUImageView::focusOutEvent(QFocusEvent *event)
{
    if (mq)
        mq->space = false;
    QWidget::focusOutEvent(event);
}

void PPUImageView::contextMenuEvent(QContextMenuEvent *event)
{
    Q_EMIT contextMenuAt(event->globalPos());
    event->accept();
}

/* ---- PPUPaletteView ------------------------------------------------------ */

PPUPaletteView::PPUPaletteView(QWidget *parent)
    : QWidget(parent)
{
    setMinimumHeight(80);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    for (auto &color : colors)
        color = 0xFF000000u;
}

void PPUPaletteView::setPalette(const ppuviewer::Pixel new_colors[256])
{
    std::copy(new_colors, new_colors + 256, colors);
    update();
}

void PPUPaletteView::setSelected(int index)
{
    selected_index = std::clamp(index, 0, 255);
    update();
}

void PPUPaletteView::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const double cell_w = width() / 16.0;
    const double cell_h = height() / 16.0;

    for (int i = 0; i < 256; i++)
    {
        const QRectF cell((i % 16) * cell_w, (i / 16) * cell_h, cell_w, cell_h);
        painter.fillRect(cell, QColor::fromRgb(colors[i]));
    }

    const QRectF cell((selected_index % 16) * cell_w, (selected_index / 16) * cell_h,
                      cell_w, cell_h);
    painter.setPen(QPen(Qt::white, 1));
    painter.drawRect(cell.adjusted(0.5, 0.5, -0.5, -0.5));
}

void PPUPaletteView::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
    {
        QWidget::mousePressEvent(event);
        return;
    }

    const QPoint position = event->position().toPoint();
    const int column = std::clamp(position.x() * 16 / std::max(1, width()), 0, 15);
    const int row = std::clamp(position.y() * 16 / std::max(1, height()), 0, 15);
    setSelected(row * 16 + column);
    Q_EMIT selectionChanged(selected_index);
}

/* ---- PPUViewerWindow ----------------------------------------------------- */

PPUViewerWindow::PPUViewerWindow(EmuMainWindow *parent, EmuApplication *app_,
                                 const QString &title)
    // Unowned: ToolWindows gives it an owner when tools stay above the game.
    : QWidget(nullptr, Qt::Window), main_window(parent), app(app_)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(title);
    snap_flag = &app->config->viewer_snap_to_grid;

    connect(&timer, &QTimer::timeout, this, [this] {
        // Not while a Lua script is stopped mid-frame: the picture can't change.
        // Hidden (a background tab) or minimized, it catches up when shown.
        if (auto_update && isVisible() && !window()->isMinimized() && !S9xLuaDebugStoppedScript())
            refresh();
    });
    timer.start(1000 / 60);
}

PPUViewerWindow::~PPUViewerWindow()
{
    timer.stop();
}

void PPUViewerWindow::setUpdateInterval(int milliseconds)
{
    timer.start(std::max(1, milliseconds));
}

QComboBox *PPUViewerWindow::makeRateCombo(int *rate_ms)
{
    // As win32's: what the picture's redraw costs is up to the user.
    static const int rates[] = { 0, 250, 500, 1000, 2000 };
    auto combo = new QComboBox;
    combo->addItem(tr("Every frame"), 0);
    combo->addItem(tr("0.25s"), 250);
    combo->addItem(tr("0.5s"), 500);
    combo->addItem(tr("1s"), 1000);
    combo->addItem(tr("2s"), 2000);
    int index = 0;
    for (int i = 0; i < (int)(sizeof(rates) / sizeof(rates[0])); i++)
        if (std::abs(rates[i] - *rate_ms) < std::abs(rates[index] - *rate_ms))
            index = i;
    *rate_ms = rates[index];
    combo->setCurrentIndex(index);
    setUpdateInterval(*rate_ms > 0 ? *rate_ms : 1000 / 60);
    connect(combo, &QComboBox::currentIndexChanged, this, [this, combo, rate_ms](int) {
        *rate_ms = combo->currentData().toInt();
        setUpdateInterval(*rate_ms > 0 ? *rate_ms : 1000 / 60);
    });
    return combo;
}

void PPUViewerWindow::freeze()
{
    if (!frozen)
        frozen = std::make_unique<ViewerFrozen>();
    ViewerFrozen *f = frozen.get();
    app->emu_thread->runOnThread([f] { S9xViewFreeze(*f); }, true);
}

void PPUViewerWindow::setAutoUpdate(bool on)
{
    if (!on && auto_update)
        freeze();
    auto_update = on;
    if (on)
        refresh();
}

void PPUViewerWindow::refreshNow()
{
    if (!auto_update)
        freeze();
    refresh();
}

void PPUViewerWindow::runOnCore(const std::function<void()> &function)
{
    // With Auto update off, the viewer's reads come from its copy.
    const ViewerFrozen *f = auto_update ? nullptr : frozen.get();
    app->emu_thread->runOnThread([&function, f] {
        S9xViewFrozenScope scope(f);
        function();
    }, true);
}

bool PPUViewerWindow::isScreenshotKey(QKeyEvent *key) const
{
    if (!app || app->binding_callback)
        return false;
    const auto mods = key->modifiers();
    const EmuBinding b = EmuBinding::keyboard(key->key(),
                                              mods.testFlag(Qt::ShiftModifier),
                                              mods.testFlag(Qt::AltModifier),
                                              mods.testFlag(Qt::ControlModifier),
                                              mods.testFlag(Qt::MetaModifier));
    auto range = app->bindings.equal_range(b.hash());
    for (auto it = range.first; it != range.second; it++)
        if (it->second.first == "Screenshot")
            return true;
    return false;
}

bool PPUViewerWindow::event(QEvent *event)
{
    /* For "pause emulation when unfocused" these windows are part of the main
     * window: moving between the two doesn't pause, leaving from here does. */
    switch (event->type())
    {
    case QEvent::WindowActivate:
        main_window->handleFocusChange(true);
        break;
    case QEvent::WindowDeactivate:
        // Not while closing: focus then goes back to the main window anyway.
        if (isVisible() && QApplication::activeWindow() != main_window)
            main_window->handleFocusChange(false);
        break;
    case QEvent::ShortcutOverride:
    case QEvent::KeyPress: {
        // The Save screenshot shortcut with this viewer in front saves its picture.
        auto key = static_cast<QKeyEvent *>(event);
        if (marquee_canvas && isScreenshotKey(key))
        {
            if (event->type() == QEvent::KeyPress && !key->isAutoRepeat())
                saveFromCanvas();
            event->accept();
            return true;
        }
        break;
    }
    default:
        break;
    }
    return QWidget::event(event);
}

QWidget *PPUViewerWindow::marqueeArea(PPUImageView *canvas, std::function<ppuviewer::Image()> picture,
                                      const QString &export_name, Qt::Alignment alignment)
{
    marquee_canvas = canvas;
    marquee_export_name = export_name;
    canvas->enableMarquee(std::move(picture), [this] { copyFromCanvas(); }, [this] { exportFromCanvas(); });

    auto row = new QWidget;
    auto layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);
    auto panel = new ViewerToolPanel(canvas);
    snap_panels.erase(std::remove_if(snap_panels.begin(), snap_panels.end(),
                                     [](const QPointer<QWidget> &p) { return p.isNull(); }),
                      snap_panels.end());
    snap_panels.emplace_back(panel);
    canvas->mq->panel = panel;
    layout->addWidget(panel);

    auto scroll_area = new QScrollArea;
    scroll_area->setWidget(canvas);
    scroll_area->setAlignment(alignment);
    scroll_area->setBackgroundRole(QPalette::Dark);
    layout->addWidget(scroll_area, 1);
    return row;
}

void PPUViewerWindow::copyFromCanvas()
{
    if (!marquee_canvas)
        return;
    pv::Image image;
    if (marquee_canvas->hasSelection())
    {
        if (marquee_canvas->selectionPicture(image))
            copyImage(image);
        return;
    }
    copyImage(marquee_canvas->fullPicture());
}

void PPUViewerWindow::exportFromCanvas()
{
    if (!marquee_canvas)
        return;
    pv::Image image;
    if (marquee_canvas->hasSelection())
    {
        if (marquee_canvas->selectionPicture(image))
            exportImage(image, QStringLiteral("selection.png"));
        return;
    }
    exportImage(marquee_canvas->fullPicture(), marquee_export_name);
}

/* "<dir>/<stem>_NNN<ext>" for the first NNN from 001 with no such file. */
static QString numbered_path(const QString &dir_name, const QString &name)
{
    const QDir dir(dir_name);
    const QFileInfo info(name);
    for (int n = 1; n < 100000; n++)
    {
        const QString path = dir.filePath(QStringLiteral("%1_%2.%3")
                                              .arg(info.completeBaseName())
                                              .arg(n, 3, 10, QLatin1Char('0'))
                                              .arg(info.suffix()));
        if (!QFileInfo::exists(path))
            return path;
    }
    return dir.filePath(name);
}

void PPUViewerWindow::saveFromCanvas()
{
    if (!marquee_canvas)
        return;
    pv::Image image;
    QString name = QStringLiteral("selection.png");
    if (marquee_canvas->hasSelection())
    {
        if (!marquee_canvas->selectionPicture(image))
            return;
    }
    else
    {
        name = marquee_export_name;
        image = marquee_canvas->fullPicture();
        if (image.empty())
        {
            QApplication::beep();
            return;
        }
    }

    // Straight to the screenshots folder, as win32's.
    const QString dir = QString::fromStdString(S9xGetDirectory(SCREENSHOT_DIR));
    const QString path = numbered_path(dir, name);
    if (dir.isEmpty() || !ppuviewer::write_png(path.toStdString(), image))
    {
        QMessageBox::warning(this, tr("Save screenshot"), tr("Failed to save PNG."));
        return;
    }
    const std::string message = "Saved " + QFileInfo(path).fileName().toStdString();
    app->emu_thread->runOnThread([message] { S9xMessage(S9X_INFO, 0, message.c_str()); });
}

void PPUViewerWindow::exportImage(const ppuviewer::Image &image, const QString &default_name)
{
    if (image.empty())
        return;

    const QString filename = QFileDialog::getSaveFileName(this, tr("Export to PNG"),
                                                          ppuNumberedExportPath(default_name),
                                                          tr("PNG Image (*.png)"));
    if (filename.isEmpty())
        return;
    ppuRememberExportDir(filename);

    if (!ppuviewer::write_png(filename.toStdString(), image))
        QMessageBox::warning(this, tr("Export"), tr("Failed to save PNG."));
}

void PPUViewerWindow::copyImage(const ppuviewer::Image &image)
{
    if (image.empty())
        return;
    QGuiApplication::clipboard()->setImage(
        QImage((const uchar *)image.pixels.data(), image.width, image.height, image.width * 4,
               QImage::Format_ARGB32)
            .copy());
}

/* Where the last export went; the next one starts there. */
static QString export_dir;

QString ppuNumberedExportPath(const QString &default_name)
{
    if (export_dir.isEmpty())
        export_dir = QString::fromStdString(S9xGetDirectory(SCREENSHOT_DIR));
    return numbered_path(export_dir, default_name);
}

QString ppuNumberedScreenshotPath(const QString &default_name)
{
    const QString dir = QString::fromStdString(S9xGetDirectory(SCREENSHOT_DIR));
    return dir.isEmpty() ? QString() : numbered_path(dir, default_name);
}

void ppuRememberExportDir(const QString &filename)
{
    export_dir = QFileInfo(filename).absolutePath();
}

void ppuFillZoomCombo(QComboBox *combo, int zoom)
{
    for (int i = 1; i <= 9; i++)
        combo->addItem(QStringLiteral("%1x").arg(i));
    combo->setCurrentIndex(std::clamp(zoom, 1, 9) - 1);
}

void ppuConnectWheelZoom(PPUImageView *canvas, QComboBox *combo)
{
    QObject::connect(canvas, &PPUImageView::wheelZoom, combo,
                     [combo](int zoom) { combo->setCurrentIndex(std::clamp(zoom, 1, 9) - 1); });
}
