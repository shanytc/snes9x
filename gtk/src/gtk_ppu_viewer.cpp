/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "gtk_ppu_viewer.h"
#include "gtk_s9x.h"
#include "gtk_s9xwindow.h"
#include "gtk_tool_windows.h"
#include "fscompat.h"
#include "display.h"
#include "common/video/viewer_source.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>

namespace
{

void set_source_rgb(const Cairo::RefPtr<Cairo::Context> &cr, ppuviewer::Pixel color)
{
    cr->set_source_rgb(((color >> 16) & 0xFF) / 255.0, ((color >> 8) & 0xFF) / 255.0,
                       (color & 0xFF) / 255.0);
}

// Snap to Grid, every viewer's; kept in the config as [Viewers] SnapToGrid.
bool viewer_snap = false;

} // namespace

/* ---- Selection tools ----------------------------------------------------- */

/* win32's viewer marquee (debug_viewer_marquee.cpp) on a PPUImageArea. The
 * canvas's pixels are source pixels times the zoom; the scrolled window around
 * it does the scrolling, and Hand drags it. Rectangle: a source-pixel rect that
 * can be moved, scaled and rotated. Lasso: a freehand polygon that can be
 * moved. Ctrl+drag adds the new shape to the selection, Alt+drag cuts it out;
 * the merged result is a pixel mask. Copy follows Photoshop: the selection's
 * bounding box, cropped to the picture, alpha 0 outside the shape. */
struct PPUMarquee
{
    enum Tool { TOOL_HAND, TOOL_RECT, TOOL_LASSO, TOOL_WAND };
    enum Shape { SHAPE_RECT, SHAPE_LASSO, SHAPE_MASK };
    enum DragKind { DRAG_NONE, DRAG_NEW, DRAG_LASSO, DRAG_MOVE, DRAG_SCALE, DRAG_ROTATE };
    enum Merge { MERGE_NONE, MERGE_ADD, MERGE_SUB };
    enum { BTN_HAND, BTN_RECT, BTN_LASSO, BTN_WAND, BTN_SNAP, BTN_COPY, BTN_EXPORT, BTN_COUNT };   // tools match Tool

    struct Sel { double cx, cy, w, h, a; };   // centre, size, angle (radians); source px
    struct Pt { double x, y; };
    struct Seg { int x0, y0, x1, y1; };
    struct Hit { DragKind kind; int hx, hy; };

    static constexpr int kAntsMs = 120;
    static constexpr int kHandleHalf = 3;     // handle square, screen px
    static constexpr int kHandleHit = 6;
    static constexpr int kRotateReach = 18;   // rotate zone outside a corner, screen px
    static constexpr int kClickSlop = 3;      // a press that moves less than this is a click, screen px
    static constexpr int kLassoStep = 2;      // screen px between lasso points
    static constexpr double kPi = 3.14159265358979323846;

    PPUImageArea *area = nullptr;
    PPUViewerWindow *owner = nullptr;
    Gtk::ScrolledWindow *scroller = nullptr;
    Gtk::ComboBoxText *zoom_combo = nullptr;
    PPUPictureFn picture;
    std::string what, export_name;
    Gtk::Widget *buttons[BTN_COUNT] = {};
    bool syncing = false;      // the panel's toggles being set from here

    Tool tool = TOOL_HAND;
    Shape shape = SHAPE_RECT;
    bool has = false;
    bool had_sel = false;      // a selection when the tool's press began
    Sel sel = {};              // SHAPE_RECT
    std::vector<Pt> lasso;     // SHAPE_LASSO, source px
    std::vector<uint8_t> mask; // SHAPE_MASK: picture-sized, shifted by ox, oy
    int mask_w = 0, mask_h = 0, ox = 0, oy = 0;
    int mx0 = 0, my0 = 0, mx1 = 0, my1 = 0;   // the mask's set pixels, mask coords
    std::vector<Seg> edges;    // its outline, mask coords
    DragKind drag = DRAG_NONE;
    Sel start = {};            // selection when the drag began
    std::vector<Pt> lasso_start;
    int ox_start = 0, oy_start = 0;
    Shape shape_start = SHAPE_RECT;
    Merge merge = MERGE_NONE;  // the shape being drawn joins (Ctrl) or cuts (Alt) the selection
    std::vector<uint8_t> base; // the selection before that press, picture-sized
    int base_w = 0, base_h = 0;
    std::vector<Seg> base_edges;
    bool wand_click = false;   // wand press inside the selection: a click deselects, a drag moves
    double ax = 0, ay = 0;     // drag start, source px
    int hx = 0, hy = 0;        // scale handle, -1/0/1 per axis
    bool panning = false;      // Hand, Space or middle drag
    double pan_x = 0, pan_y = 0, pan_h = 0, pan_v = 0;
    bool space = false;
    bool click_outside = false;   // Hand press outside the selection, not yet a drag
    double down_rx = 0, down_ry = 0;   // that press, root px
    int down_x = 0, down_y = 0;   // press position, canvas px
    int phase = 0;             // marching ants
    int grid = 8;              // Snap to Grid's cell, source px
    sigc::connection ants;
    double wheel = 0;          // Ctrl+wheel: smooth scrolling's part of a notch
    bool zoom_pending = false; // a Ctrl+wheel zoom waits for the new size to keep its point
    double zoom_sx = 0, zoom_sy = 0, zoom_vx = 0, zoom_vy = 0;
    sigc::connection zoom_idle;
    int last_x = -1, last_y = -1;   // the pointer, canvas px
    guint mods = 0;            // the modifiers held then

    ~PPUMarquee()
    {
        ants.disconnect();
        zoom_idle.disconnect();
        auto &list = all();
        list.erase(std::remove(list.begin(), list.end(), this), list.end());
    }

    static std::vector<PPUMarquee *> &all()
    {
        static std::vector<PPUMarquee *> list;
        return list;
    }

    static int grid_of(const PPUMarquee *m) { return m->grid > 0 ? m->grid : 8; }
    static double snap_to(double v, int g) { return std::floor(v / g + 0.5) * g; }
    static int scale(const PPUMarquee *m) { return std::max(1, m->area->zoom); }
    static int picture_w(const PPUMarquee *m) { return m->area->surface ? m->area->surface->get_width() : 0; }
    static int picture_h(const PPUMarquee *m) { return m->area->surface ? m->area->surface->get_height() : 0; }

    static void to_screen(const PPUMarquee *m, double x, double y, double *sx, double *sy)
    {
        const int s = scale(m);
        *sx = x * s;
        *sy = y * s;
    }

    static void to_source(const PPUMarquee *m, int sx, int sy, double *x, double *y)
    {
        const int s = scale(m);
        *x = (double)sx / s;
        *y = (double)sy / s;
    }

    static void local_to_source(const Sel &s, double lx, double ly, double *x, double *y)
    {
        const double c = std::cos(s.a), n = std::sin(s.a);
        *x = s.cx + lx * c - ly * n;
        *y = s.cy + lx * n + ly * c;
    }

    static void source_to_local(const Sel &s, double x, double y, double *lx, double *ly)
    {
        const double c = std::cos(s.a), n = std::sin(s.a), dx = x - s.cx, dy = y - s.cy;
        *lx = dx * c + dy * n;
        *ly = -dx * n + dy * c;
    }

    static double norm_angle(double a)
    {
        while (a <= -kPi)
            a += 2 * kPi;
        while (a > kPi)
            a -= 2 * kPi;
        return a;
    }

    // An unrotated selection keeps its edges on whole source pixels.
    static void snap_straight(Sel &s)
    {
        if (s.a != 0)
            return;
        double l = std::floor(s.cx - s.w / 2 + 0.5), r = std::floor(s.cx + s.w / 2 + 0.5);
        double t = std::floor(s.cy - s.h / 2 + 0.5), b = std::floor(s.cy + s.h / 2 + 0.5);
        if (r <= l)
            r = l + 1;
        if (b <= t)
            b = t + 1;
        s.cx = (l + r) / 2;
        s.w = r - l;
        s.cy = (t + b) / 2;
        s.h = b - t;
    }

    static constexpr int kHandles[8][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 },
                                            { 0, -1 },  { 1, 0 },  { 0, 1 }, { -1, 0 } };

    static void handle_screen(const PPUMarquee *m, int hx, int hy, double *sx, double *sy)
    {
        double x, y;
        local_to_source(m->sel, hx * m->sel.w / 2, hy * m->sel.h / 2, &x, &y);
        to_screen(m, x, y, sx, sy);
    }

    static bool inside(const Sel &s, double x, double y)
    {
        double lx, ly;
        source_to_local(s, x, y, &lx, &ly);
        return std::fabs(lx) <= s.w / 2 + 1e-9 && std::fabs(ly) <= s.h / 2 + 1e-9;
    }

    // Even-odd rule.
    static bool in_poly(const std::vector<Pt> &p, double x, double y)
    {
        if (p.size() < 3)
            return false;
        bool in = false;
        for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
            if ((p[i].y > y) != (p[j].y > y) &&
                x < (p[j].x - p[i].x) * (y - p[i].y) / (p[j].y - p[i].y) + p[i].x)
                in = !in;
        return in;
    }

    static double poly_area(const std::vector<Pt> &p)
    {
        double a = 0;
        for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
            a += p[j].x * p[i].y - p[i].x * p[j].y;
        return std::fabs(a) / 2;
    }

    static bool in_mask(const PPUMarquee *m, int x, int y)
    {
        x -= m->ox;
        y -= m->oy;
        return x >= 0 && y >= 0 && x < m->mask_w && y < m->mask_h && m->mask[(size_t)y * m->mask_w + x];
    }

    static bool inside_sel(const PPUMarquee *m, double x, double y)
    {
        if (m->shape == SHAPE_MASK)
            return in_mask(m, (int)std::floor(x), (int)std::floor(y));
        return m->shape == SHAPE_LASSO ? in_poly(m->lasso, x, y) : inside(m->sel, x, y);
    }

    // The selection's bounding box, source px.
    static void bounds(const PPUMarquee *m, double *x0, double *y0, double *x1, double *y1)
    {
        *x0 = *y0 = 1e30;
        *x1 = *y1 = -1e30;
        auto add = [&](double x, double y) {
            *x0 = std::fmin(*x0, x);
            *x1 = std::fmax(*x1, x);
            *y0 = std::fmin(*y0, y);
            *y1 = std::fmax(*y1, y);
        };
        if (m->shape == SHAPE_LASSO)
        {
            for (const Pt &p : m->lasso)
                add(p.x, p.y);
            return;
        }
        if (m->shape == SHAPE_MASK)
        {
            add(m->mx0 + m->ox, m->my0 + m->oy);
            add(m->mx1 + m->ox, m->my1 + m->oy);
            return;
        }
        for (int i = 0; i < 4; ++i)
        {
            double x, y;
            local_to_source(m->sel, kHandles[i][0] * m->sel.w / 2, kHandles[i][1] * m->sel.h / 2, &x, &y);
            add(x, y);
        }
    }

    // Every pixel of a w x h grid whose centre the selection covers, as Copy crops it.
    template <class F>
    static void for_each_sel_pixel(const PPUMarquee *m, int w, int h, F f)
    {
        double x0, y0, x1, y1;
        bounds(m, &x0, &y0, &x1, &y1);
        const int ix0 = (int)std::fmin(w, std::fmax(0, std::floor(x0)));
        const int ix1 = (int)std::fmax(0, std::fmin(w, std::ceil(x1)));
        const int iy0 = (int)std::fmin(h, std::fmax(0, std::floor(y0)));
        const int iy1 = (int)std::fmax(0, std::fmin(h, std::ceil(y1)));
        for (int y = iy0; y < iy1; ++y)
            for (int x = ix0; x < ix1; ++x)
                if (inside_sel(m, x + 0.5, y + 0.5))
                    f((size_t)y * w + x);
    }

    // A mask's set pixels: bounding box {x0, y0, x1, y1} and outline, edges merged into runs.
    static void mask_outline(const std::vector<uint8_t> &mask, int w, int h, int box[4], std::vector<Seg> &edges)
    {
        auto at = [&](int x, int y) { return x >= 0 && y >= 0 && x < w && y < h && mask[(size_t)y * w + x] != 0; };
        int x0 = w, y0 = h, x1 = 0, y1 = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (at(x, y))
                {
                    x0 = std::min(x0, x);
                    x1 = std::max(x1, x + 1);
                    y0 = std::min(y0, y);
                    y1 = std::max(y1, y + 1);
                }
        edges.clear();
        for (int y = y0; y <= y1; ++y)   // horizontal edges
            for (int x = x0, run = -1; x <= x1; ++x)
            {
                const bool e = x < x1 && at(x, y) != at(x, y - 1);
                if (e && run < 0)
                    run = x;
                if (!e && run >= 0)
                {
                    edges.push_back({ run, y, x, y });
                    run = -1;
                }
            }
        for (int x = x0; x <= x1; ++x)   // vertical edges
            for (int y = y0, run = -1; y <= y1; ++y)
            {
                const bool e = y < y1 && at(x, y) != at(x - 1, y);
                if (e && run < 0)
                    run = y;
                if (!e && run >= 0)
                {
                    edges.push_back({ x, run, x, y });
                    run = -1;
                }
            }
        box[0] = x0;
        box[1] = y0;
        box[2] = x1;
        box[3] = y1;
    }

    // The modifiers in `state`: Alt cuts, Ctrl adds (and Shift, for the wand).
    static Merge held_merge(guint state, bool shift_adds)
    {
        if (state & GDK_MOD1_MASK)
            return MERGE_SUB;
        if ((state & GDK_CONTROL_MASK) || (shift_adds && (state & GDK_SHIFT_MASK)))
            return MERGE_ADD;
        return MERGE_NONE;
    }

    static bool show_handles(const PPUMarquee *m) { return m->tool == TOOL_RECT && m->shape == SHAPE_RECT; }

    static Hit hit_test(const PPUMarquee *m, int px, int py)
    {
        Hit h = { m->tool == TOOL_LASSO ? DRAG_LASSO : DRAG_NEW, 0, 0 };
        if (!m->has)
            return h;
        double x, y;
        to_source(m, px, py, &x, &y);
        const bool in = inside_sel(m, x, y);
        if (!show_handles(m))   // lasso: move only
        {
            if (in)
                h.kind = DRAG_MOVE;
            return h;
        }
        const int s = scale(m);
        const bool cramped = m->sel.w * s < 3 * kHandleHit || m->sel.h * s < 3 * kHandleHit;
        if (in && cramped)   // handles would cover it
        {
            h.kind = DRAG_MOVE;
            return h;
        }

        for (const auto &o : kHandles)
        {
            double sx, sy;
            handle_screen(m, o[0], o[1], &sx, &sy);
            if (std::fabs(px - sx) <= kHandleHit && std::fabs(py - sy) <= kHandleHit)
            {
                h.kind = DRAG_SCALE;
                h.hx = o[0];
                h.hy = o[1];
                return h;
            }
        }
        if (in)
        {
            h.kind = DRAG_MOVE;
            return h;
        }
        for (int i = 0; i < 4; ++i)
        {
            double sx, sy;
            handle_screen(m, kHandles[i][0], kHandles[i][1], &sx, &sy);
            if (std::hypot(px - sx, py - sy) <= kRotateReach)
            {
                h.kind = DRAG_ROTATE;
                return h;
            }
        }
        return h;
    }

    /* ---- Cursors ---- */

    static Glib::RefPtr<Gdk::Cursor> named_cursor(const char *name)
    {
        static std::map<std::string, Glib::RefPtr<Gdk::Cursor>> cache;
        Glib::RefPtr<Gdk::Cursor> &cursor = cache[name];
        if (!cursor)
        {
            auto display = Gdk::Display::get_default();
            cursor = Gdk::Cursor::create(display, name);
            if (!cursor)
                cursor = Gdk::Cursor::create(display, Gdk::CROSSHAIR);
        }
        return cursor;
    }

    static bool in_triangle(double px, double py, const double t[6])
    {
        double d[3];
        for (int i = 0; i < 3; ++i)
        {
            const int j = (i + 1) % 3;
            d[i] = (t[j * 2] - t[i * 2]) * (py - t[i * 2 + 1]) - (t[j * 2 + 1] - t[i * 2 + 1]) * (px - t[i * 2]);
        }
        const bool neg = d[0] < 0 || d[1] < 0 || d[2] < 0, pos = d[0] > 0 || d[1] > 0 || d[2] > 0;
        return !(neg && pos);
    }

    // Curved double arrow, black with a white outline, as win32 draws it.
    static Glib::RefPtr<Gdk::Cursor> rotate_cursor()
    {
        static Glib::RefPtr<Gdk::Cursor> cursor;
        if (cursor)
            return cursor;
        const int N = 32;
        const double c = 16, r = 8, a0 = 200 * kPi / 180, a1 = 340 * kPi / 180;
        double tri[2][6];
        for (int e = 0; e < 2; ++e)
        {
            const double a = e ? a1 : a0, tip = a + (e ? 0.55 : -0.55);
            tri[e][0] = c + std::cos(tip) * r;
            tri[e][1] = c + std::sin(tip) * r;
            tri[e][2] = c + std::cos(a) * (r - 4);
            tri[e][3] = c + std::sin(a) * (r - 4);
            tri[e][4] = c + std::cos(a) * (r + 4);
            tri[e][5] = c + std::sin(a) * (r + 4);
        }
        bool ink[N][N] = {};
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
            {
                const double px = x + 0.5, py = y + 0.5;
                double ang = std::atan2(py - c, px - c);
                if (ang < 0)
                    ang += 2 * kPi;
                ink[y][x] = (std::fabs(std::hypot(px - c, py - c) - r) <= 1.0 && ang >= a0 && ang <= a1) ||
                            in_triangle(px, py, tri[0]) || in_triangle(px, py, tri[1]);
            }
        auto pixbuf = Gdk::Pixbuf::create(Gdk::COLORSPACE_RGB, true, 8, N, N);
        pixbuf->fill(0x00000000);
        guint8 *pixels = pixbuf->get_pixels();
        const int stride = pixbuf->get_rowstride();
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
            {
                bool edge = false;
                for (int dy = -1; dy <= 1 && !edge; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                    {
                        const int nx = x + dx, ny = y + dy;
                        if (nx >= 0 && nx < N && ny >= 0 && ny < N && ink[ny][nx])
                        {
                            edge = true;
                            break;
                        }
                    }
                if (!ink[y][x] && !edge)
                    continue;
                guint8 *p = pixels + (size_t)y * stride + x * 4;
                const guint8 v = ink[y][x] ? 0 : 255;   // white outline round the black arrow
                p[0] = p[1] = p[2] = v;
                p[3] = 255;
            }
        cursor = Gdk::Cursor::create(Gdk::Display::get_default(), pixbuf, 16, 16);
        if (!cursor)
            cursor = named_cursor("crosshair");
        return cursor;
    }

    static Glib::RefPtr<Gdk::Cursor> size_cursor(const Sel &s, int hx, int hy)
    {
        static const char *const names[4] = { "ew-resize", "nwse-resize", "ns-resize", "nesw-resize" };
        const double ang = std::atan2((double)hy, (double)hx) + s.a;   // screen y runs down
        const int oct = (int)std::floor(std::fmod(ang + kPi / 8 + 4 * kPi, kPi) / (kPi / 4));
        return named_cursor(names[oct & 3]);
    }

    static Glib::RefPtr<Gdk::Cursor> cursor_for(const PPUMarquee *m, const Hit &h)
    {
        switch (h.kind)
        {
        case DRAG_MOVE:
            return named_cursor("move");
        case DRAG_SCALE:
            return size_cursor(m->sel, h.hx, h.hy);
        case DRAG_ROTATE:
            return rotate_cursor();
        default:
            return named_cursor("crosshair");
        }
    }

    static void set_cursor(PPUMarquee *m, const Glib::RefPtr<Gdk::Cursor> &cursor)
    {
        auto window = m->area->get_window();
        if (!window)
            return;
        if (cursor)
            window->set_cursor(cursor);
        else
            window->set_cursor();
    }

    // The cursor for the tool and keys now, as win32's WM_SETCURSOR picks it.
    static void refresh_cursor(PPUMarquee *m)
    {
        if (m->panning || m->space)
        {
            set_cursor(m, named_cursor("move"));
            return;
        }
        if (m->drag != DRAG_NONE)   // the drag's own, set when it began
            return;
        if (m->tool == TOOL_HAND)
        {
            set_cursor(m, Glib::RefPtr<Gdk::Cursor>());
            return;
        }
        Hit h = hit_test(m, m->last_x, m->last_y);
        if (m->has && held_merge(m->mods, m->tool == TOOL_WAND) != MERGE_NONE)
            h.kind = DRAG_NEW;   // Ctrl / Alt: a new shape, not a move
        set_cursor(m, cursor_for(m, h));
    }

    static void changed(PPUMarquee *m)
    {
        if (m->has || m->merge != MERGE_NONE)
        {
            if (!m->ants.connected())
                m->ants = Glib::signal_timeout().connect(
                    [m] {
                        m->phase = (m->phase + 1) & 7;
                        m->area->queue_draw();
                        return true;
                    },
                    kAntsMs);
        }
        else
            m->ants.disconnect();
        m->area->queue_draw();
    }

    static void sync_panel(PPUMarquee *m)
    {
        m->syncing = true;
        for (int i = BTN_HAND; i <= BTN_SNAP; i++)
            if (auto toggle = dynamic_cast<Gtk::ToggleButton *>(m->buttons[i]))
                toggle->set_active(i == BTN_SNAP ? viewer_snap : (int)m->tool == i);
        m->syncing = false;
    }

    static void set_tool(PPUMarquee *m, Tool t)
    {
        if (m->tool != t)
        {
            m->tool = t;
            refresh_cursor(m);
            m->area->queue_draw();   // handles
        }
        sync_panel(m);
    }

    static void toggle_snap()
    {
        viewer_snap = !viewer_snap;
        for (PPUMarquee *m : all())
            sync_panel(m);
    }

    /* ---- Drawing ---- */

    // Screen corners in drawing position: each pulled half a pixel inward so the
    // outline sits on the selection's own edge pixels.
    static std::vector<Pt> rect_path(const PPUMarquee *m)
    {
        double cx, cy;
        to_screen(m, m->sel.cx, m->sel.cy, &cx, &cy);
        std::vector<Pt> pts(4);
        for (int i = 0; i < 4; ++i)
        {
            handle_screen(m, kHandles[i][0], kHandles[i][1], &pts[i].x, &pts[i].y);
            pts[i].x += pts[i].x > cx ? -0.5 : 0.5;
            pts[i].y += pts[i].y > cy ? -0.5 : 0.5;
        }
        return pts;
    }

    static std::vector<Pt> lasso_path(const PPUMarquee *m)
    {
        std::vector<Pt> pts(m->lasso.size());
        for (size_t i = 0; i < pts.size(); ++i)
            to_screen(m, m->lasso[i].x, m->lasso[i].y, &pts[i].x, &pts[i].y);
        return pts;
    }

    // Marching ants: a white line under black 4 px dashes, `offset` px into the 8 px pattern.
    static void stroke_ants(const Cairo::RefPtr<Cairo::Context> &cr, double offset)
    {
        cr->unset_dash();
        cr->set_source_rgb(1.0, 1.0, 1.0);
        cr->stroke_preserve();
        std::vector<double> dash = { 4.0, 4.0 };
        cr->set_dash(dash, offset);
        cr->set_source_rgb(0.0, 0.0, 0.0);
        cr->stroke();
        cr->unset_dash();
    }

    static void draw_ants(const Cairo::RefPtr<Cairo::Context> &cr, const std::vector<Pt> &pts, bool closed, int phase)
    {
        if (pts.size() < 2)
            return;
        cr->move_to(std::floor(pts[0].x) + 0.5, std::floor(pts[0].y) + 0.5);
        for (size_t i = 1; i < pts.size(); ++i)
            cr->line_to(std::floor(pts[i].x) + 0.5, std::floor(pts[i].y) + 0.5);
        if (closed)
            cr->close_path();
        stroke_ants(cr, phase);
    }

    // A mask's outline: every edge between a selected and an unselected pixel, with
    // the dashes keyed to screen position so neighbouring edges line up.
    static void draw_edge_ants(const Cairo::RefPtr<Cairo::Context> &cr, const PPUMarquee *m,
                               const std::vector<Seg> &edges, int ox, int oy)
    {
        std::vector<Pt> scr(edges.size() * 2);
        for (size_t i = 0; i < edges.size(); ++i)
        {
            const Seg &e = edges[i];
            to_screen(m, e.x0 + ox, e.y0 + oy, &scr[i * 2].x, &scr[i * 2].y);
            to_screen(m, e.x1 + ox, e.y1 + oy, &scr[i * 2 + 1].x, &scr[i * 2 + 1].y);
            cr->move_to(std::floor(scr[i * 2].x) + 0.5, std::floor(scr[i * 2].y) + 0.5);
            cr->line_to(std::floor(scr[i * 2 + 1].x) + 0.5, std::floor(scr[i * 2 + 1].y) + 0.5);
        }
        cr->unset_dash();
        cr->set_source_rgb(1.0, 1.0, 1.0);
        cr->stroke();
        cr->set_source_rgb(0.0, 0.0, 0.0);
        std::vector<double> dash = { 4.0, 4.0 };
        for (size_t i = 0; i < scr.size(); i += 2)
        {
            cr->move_to(std::floor(scr[i].x) + 0.5, std::floor(scr[i].y) + 0.5);
            cr->line_to(std::floor(scr[i + 1].x) + 0.5, std::floor(scr[i + 1].y) + 0.5);
            cr->set_dash(dash, scr[i].x + scr[i].y + m->phase);
            cr->stroke();
        }
        cr->unset_dash();
    }

    static void draw(PPUMarquee *m, const Cairo::RefPtr<Cairo::Context> &cr)
    {
        if (!m->has && m->drag == DRAG_NONE && m->merge == MERGE_NONE)
            return;
        cr->save();
        cr->set_antialias(Cairo::ANTIALIAS_NONE);
        cr->set_line_width(1.0);
        cr->set_line_cap(Cairo::LINE_CAP_BUTT);

        if (m->merge != MERGE_NONE)   // the selection the new shape joins or cuts
            draw_edge_ants(cr, m, m->base_edges, 0, 0);
        if (m->drag == DRAG_LASSO)
            draw_ants(cr, lasso_path(m), false, m->phase);
        else if (m->has && m->shape == SHAPE_MASK)
            draw_edge_ants(cr, m, m->edges, m->ox, m->oy);
        else if (m->has)
            draw_ants(cr, m->shape == SHAPE_LASSO ? lasso_path(m) : rect_path(m), true, m->phase);

        if (m->has && show_handles(m) && m->drag != DRAG_NEW)
        {
            for (const auto &o : kHandles)
            {
                double sx, sy;
                handle_screen(m, o[0], o[1], &sx, &sy);
                const double x = std::floor(sx), y = std::floor(sy);
                cr->rectangle(x - kHandleHalf, y - kHandleHalf, 2 * kHandleHalf + 1, 2 * kHandleHalf + 1);
                cr->set_source_rgb(1.0, 1.0, 1.0);
                cr->fill();
                cr->rectangle(x - kHandleHalf + 0.5, y - kHandleHalf + 0.5, 2 * kHandleHalf, 2 * kHandleHalf);
                cr->set_source_rgb(0.0, 0.0, 0.0);
                cr->stroke();
            }
        }

        if (m->drag != DRAG_NONE && (m->has || m->drag == DRAG_LASSO))
        {
            char text[64];
            const Sel &s = m->sel;
            if (m->shape != SHAPE_RECT)
            {
                double x0, y0, x1, y1;
                bounds(m, &x0, &y0, &x1, &y1);
                snprintf(text, sizeof(text), "%g x %g  at %g, %g", std::ceil(x1) - std::floor(x0),
                         std::ceil(y1) - std::floor(y0), std::floor(x0), std::floor(y0));
            }
            else if (m->drag == DRAG_ROTATE || s.a != 0)
                snprintf(text, sizeof(text), "%g x %g  %.1f\xC2\xB0", s.w, s.h, s.a * 180 / kPi);
            else
                snprintf(text, sizeof(text), "%g x %g  at %g, %g", s.w, s.h, s.cx - s.w / 2, s.cy - s.h / 2);

            // At the top left of what the scrolled window shows.
            const double left = m->scroller->get_hadjustment()->get_value() + 4;
            const double top = m->scroller->get_vadjustment()->get_value() + 4;
            auto layout = m->area->create_pango_layout(text);
            int tw = 0, th = 0;
            layout->get_pixel_size(tw, th);
            cr->set_source_rgb(0.0, 0.0, 0.0);
            cr->rectangle(left, top, tw, th);
            cr->fill();
            cr->set_source_rgb(1.0, 1.0, 1.0);
            cr->move_to(left, top);
            layout->show_in_cairo_context(cr);
        }
        cr->restore();
    }

    /* ---- Editing ---- */

    static void drag_to(PPUMarquee *m, int px, int py, bool shift)
    {
        double x, y;
        to_source(m, px, py, &x, &y);
        Sel s = m->start;
        switch (m->drag)
        {
        case DRAG_NEW: {
            if (viewer_snap)   // the cells the drag has crossed
            {
                const int g = grid_of(m);
                if (std::abs(px - m->down_x) <= kClickSlop && std::abs(py - m->down_y) <= kClickSlop)
                {
                    m->has = false;
                    break;
                }
                const double c0x = std::floor(m->ax / g), c0y = std::floor(m->ay / g);
                double c1x = std::floor(x / g), c1y = std::floor(y / g);
                if (shift)   // square
                {
                    const double d = std::fmax(std::fabs(c1x - c0x), std::fabs(c1y - c0y));
                    c1x = c0x + (c1x < c0x ? -d : d);
                    c1y = c0y + (c1y < c0y ? -d : d);
                }
                const double l = std::fmin(c0x, c1x) * g, r = (std::fmax(c0x, c1x) + 1) * g;
                const double t = std::fmin(c0y, c1y) * g, b = (std::fmax(c0y, c1y) + 1) * g;
                m->sel = { (l + r) / 2, (t + b) / 2, r - l, b - t, 0 };
                m->has = true;
                break;
            }
            double bx = std::floor(x + 0.5), by = std::floor(y + 0.5);
            if (shift)   // square
            {
                const double d = std::fmax(std::fabs(bx - m->ax), std::fabs(by - m->ay));
                bx = m->ax + (bx < m->ax ? -d : d);
                by = m->ay + (by < m->ay ? -d : d);
            }
            const double l = std::fmin(m->ax, bx), r = std::fmax(m->ax, bx);
            const double t = std::fmin(m->ay, by), b = std::fmax(m->ay, by);
            m->sel = { (l + r) / 2, (t + b) / 2, r - l, b - t, 0 };
            m->has = r > l && b > t;
            break;
        }
        case DRAG_LASSO: {
            double lx, ly;
            to_screen(m, m->lasso.back().x, m->lasso.back().y, &lx, &ly);
            if (std::hypot(px - lx, py - ly) < kLassoStep)
                return;
            m->lasso.push_back({ x, y });
            break;
        }
        case DRAG_MOVE: {
            double dx = std::floor(x - m->ax + 0.5), dy = std::floor(y - m->ay + 0.5);
            if (viewer_snap)   // a straight rectangle's corner onto the grid, else whole cells
            {
                const int g = grid_of(m);
                if (m->shape == SHAPE_RECT && s.a == 0)
                {
                    const double l = s.cx - s.w / 2, t = s.cy - s.h / 2;
                    dx = snap_to(l + dx, g) - l;
                    dy = snap_to(t + dy, g) - t;
                }
                else
                {
                    dx = snap_to(dx, g);
                    dy = snap_to(dy, g);
                }
            }
            if (m->shape == SHAPE_LASSO)
            {
                m->lasso = m->lasso_start;
                for (Pt &p : m->lasso)
                {
                    p.x += dx;
                    p.y += dy;
                }
            }
            else if (m->shape == SHAPE_MASK)
            {
                m->ox = m->ox_start + (int)dx;
                m->oy = m->oy_start + (int)dy;
            }
            else
            {
                s.cx += dx;
                s.cy += dy;
                m->sel = s;
            }
            break;
        }
        case DRAG_SCALE: {
            double lx, ly;
            source_to_local(s, x, y, &lx, &ly);
            double l = -s.w / 2, r = s.w / 2, t = -s.h / 2, b = s.h / 2;
            double min_size = 1;
            if (s.a == 0 && viewer_snap)   // edges on grid lines, a cell at least
            {
                const int g = grid_of(m);
                lx = snap_to(s.cx + lx, g) - s.cx;
                ly = snap_to(s.cy + ly, g) - s.cy;
                min_size = g;
            }
            else if (s.a == 0)   // whole pixels
            {
                lx = std::floor(s.cx + lx + 0.5) - s.cx;
                ly = std::floor(s.cy + ly + 0.5) - s.cy;
            }
            if (m->hx < 0)
                l = std::fmin(lx, r - min_size);
            if (m->hx > 0)
                r = std::fmax(lx, l + min_size);
            if (m->hy < 0)
                t = std::fmin(ly, b - min_size);
            if (m->hy > 0)
                b = std::fmax(ly, t + min_size);
            if (shift && m->hx && m->hy)   // keep the aspect ratio
            {
                const double ratio = s.w / s.h;
                double w = r - l, h = b - t;
                if (w / ratio > h)
                    h = w / ratio;
                else
                    w = h * ratio;
                if (s.a == 0)
                {
                    w = std::fmax(1, std::floor(w + 0.5));
                    h = std::fmax(1, std::floor(h + 0.5));
                }
                if (m->hx < 0)
                    l = r - w;
                else
                    r = l + w;
                if (m->hy < 0)
                    t = b - h;
                else
                    b = t + h;
            }
            double cx, cy;
            local_to_source(s, (l + r) / 2, (t + b) / 2, &cx, &cy);
            m->sel = { cx, cy, r - l, b - t, s.a };
            break;
        }
        case DRAG_ROTATE: {
            const double turn = std::atan2(y - s.cy, x - s.cx) - std::atan2(m->ay - s.cy, m->ax - s.cx);
            double a = norm_angle(s.a + turn);
            if (shift)
                a = std::floor(a / (kPi / 12) + 0.5) * (kPi / 12);   // 15 degree steps
            if (std::fabs(a) < kPi / 180)
                a = 0;   // detent at straight
            s.a = a;
            snap_straight(s);
            m->sel = s;
            break;
        }
        default:
            return;
        }
        changed(m);
    }

    // merge: a new shape that joins or cuts the selection, drawn even over it.
    static void begin_drag(PPUMarquee *m, int px, int py, Merge merge = MERGE_NONE)
    {
        Hit h = hit_test(m, px, py);
        if (merge != MERGE_NONE && m->has)
            h = { m->tool == TOOL_LASSO ? DRAG_LASSO : DRAG_NEW, 0, 0 };
        double x, y;
        to_source(m, px, py, &x, &y);
        m->drag = h.kind;
        m->hx = h.hx;
        m->hy = h.hy;
        m->down_x = px;
        m->down_y = py;
        m->start = m->sel;
        m->lasso_start = m->lasso;
        m->ox_start = m->ox;
        m->oy_start = m->oy;
        m->shape_start = m->shape;
        m->wand_click = false;
        m->had_sel = m->has;
        m->merge = MERGE_NONE;
        const int w = picture_w(m), hgt = picture_h(m);
        if (merge != MERGE_NONE && m->has && w > 0 && hgt > 0)
        {
            m->merge = merge;
            m->base_w = w;
            m->base_h = hgt;
            m->base.assign((size_t)w * hgt, 0);
            for_each_sel_pixel(m, w, hgt, [m](size_t i) { m->base[i] = 1; });
            int box[4];
            mask_outline(m->base, w, hgt, box, m->base_edges);
        }
        if (h.kind == DRAG_NEW || h.kind == DRAG_LASSO)
        {
            const bool cells = viewer_snap && h.kind == DRAG_NEW;   // the pressed cell, not a corner
            m->ax = cells ? x : std::floor(x + 0.5);
            m->ay = cells ? y : std::floor(y + 0.5);
            m->has = false;
            m->shape = h.kind == DRAG_LASSO ? SHAPE_LASSO : SHAPE_RECT;
            if (h.kind == DRAG_LASSO)
                m->lasso.assign(1, Pt{ x, y });
            changed(m);
        }
        else
        {
            m->ax = x;
            m->ay = y;
        }
        set_cursor(m, cursor_for(m, h));
    }

    static void beep()
    {
        gdk_display_beep(gdk_display_get_default());
    }

    // The selected pixels, cropped to the picture.
    static bool crop(const PPUMarquee *m, const ppuviewer::Image &p, ppuviewer::Image &out)
    {
        double min_x, min_y, max_x, max_y;
        bounds(m, &min_x, &min_y, &max_x, &max_y);
        const int x0 = (int)std::fmax(0, std::floor(min_x + 1e-6)), x1 = (int)std::fmin(p.width, std::ceil(max_x - 1e-6));
        const int y0 = (int)std::fmax(0, std::floor(min_y + 1e-6)), y1 = (int)std::fmin(p.height, std::ceil(max_y - 1e-6));
        if (x1 <= x0 || y1 <= y0)
            return false;
        out.resize(x1 - x0, y1 - y0);
        out.fill(0u);
        const bool straight = m->shape == SHAPE_RECT && m->sel.a == 0;
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x)
                if (straight || inside_sel(m, x + 0.5, y + 0.5))
                    out.row(y - y0)[x - x0] = p.row(y)[x];
        return true;
    }

    static bool crop_selection(PPUMarquee *m, ppuviewer::Image &out)
    {
        ppuviewer::Image p;
        m->picture(p);
        const bool ok = crop(m, p, out);
        if (!ok)
            beep();   // nothing of the picture inside it
        return ok;
    }

    // The selection, or the whole picture when there is none.
    static void copy_picture(PPUMarquee *m)
    {
        ppuviewer::Image out;
        if (m->has)
        {
            if (crop_selection(m, out))
                m->owner->copy_image(out, (m->what + " selection").c_str());
            return;
        }
        m->picture(out);
        m->owner->copy_image(out, m->what.c_str());
    }

    // The pixels Export and the Save hotkey write: the selection, or the whole picture.
    static bool export_pixels(PPUMarquee *m, ppuviewer::Image &out, std::string &name)
    {
        name = "selection.png";
        if (m->has)
            return crop_selection(m, out);
        name = m->export_name;
        m->picture(out);
        if (out.empty())
        {
            beep();
            return false;
        }
        return true;
    }

    static void export_picture(PPUMarquee *m)
    {
        ppuviewer::Image out;
        std::string name;
        if (export_pixels(m, out, name))
            m->owner->export_image(out, name.c_str());
    }

    static void save_picture(PPUMarquee *m)
    {
        ppuviewer::Image out;
        std::string name;
        if (export_pixels(m, out, name))
            m->owner->save_image(out, name.c_str());
    }

    // A deselect keeps the current tool, so the next drag selects again.
    static void deselect(PPUMarquee *m)
    {
        m->has = false;
        m->drag = DRAG_NONE;
        changed(m);
    }

    // Takes the mask: its bounding box and outline, unshifted.
    static void set_mask(PPUMarquee *m, std::vector<uint8_t> &mask, int w, int h)
    {
        m->mask.swap(mask);
        m->mask_w = w;
        m->mask_h = h;
        m->ox = m->oy = 0;
        int box[4];
        mask_outline(m->mask, w, h, box, m->edges);
        m->mx0 = box[0];
        m->my0 = box[1];
        m->mx1 = box[2];
        m->my1 = box[3];
    }

    // Ends a Ctrl / Alt drag: the shape just drawn joins or cuts the selection from
    // before the press. A press that drew nothing leaves that selection as it was.
    static void finish_merge(PPUMarquee *m)
    {
        const Merge merge = m->merge;
        m->merge = MERGE_NONE;
        m->base_edges.clear();
        std::vector<uint8_t> mask;
        mask.swap(m->base);
        if (!m->has)
        {
            m->shape = m->shape_start;
            m->sel = m->start;
            m->lasso = m->lasso_start;
            m->has = true;
            changed(m);
            return;
        }
        const uint8_t v = merge == MERGE_ADD ? 1 : 0;
        for_each_sel_pixel(m, m->base_w, m->base_h, [&](size_t i) { mask[i] = v; });
        bool any = false;
        for (uint8_t b : mask)
            if (b)
            {
                any = true;
                break;
            }
        if (!any)
        {
            deselect(m);
            return;
        }
        set_mask(m, mask, m->base_w, m->base_h);
        m->shape = SHAPE_MASK;
        m->has = true;
        changed(m);
    }

    // Magic wand: the 4-connected area of the clicked pixel's exact colour, joining
    // (Ctrl or Shift) or cut from (Alt) the current selection. A plain click off the
    // picture deselects.
    static void wand(PPUMarquee *m, double sx, double sy, Merge merge)
    {
        const int cx = (int)std::floor(sx), cy = (int)std::floor(sy);
        std::vector<uint8_t> mask;
        ppuviewer::Image p;
        m->picture(p);
        const int w = p.width, h = p.height;
        if (cx >= 0 && cy >= 0 && cx < w && cy < h)
        {
            mask.assign((size_t)w * h, 0);
            const ppuviewer::Pixel c = p.row(cy)[cx];
            std::vector<int> stack(1, cy * w + cx);
            mask[(size_t)cy * w + cx] = 1;
            while (!stack.empty())
            {
                const int i = stack.back(), x = i % w, y = i / w;
                stack.pop_back();
                const int nb[4][2] = { { x - 1, y }, { x + 1, y }, { x, y - 1 }, { x, y + 1 } };
                for (const auto &n : nb)
                {
                    if (n[0] < 0 || n[1] < 0 || n[0] >= w || n[1] >= h)
                        continue;
                    const size_t j = (size_t)n[1] * w + n[0];
                    if (mask[j] || p.row(n[1])[n[0]] != c)
                        continue;
                    mask[j] = 1;
                    stack.push_back((int)j);
                }
            }
        }
        if (mask.empty())
        {
            if (merge == MERGE_NONE && m->has)
                deselect(m);
            return;
        }
        if (merge == MERGE_SUB && !m->has)   // nothing to cut from
            return;
        if (merge != MERGE_NONE && m->has)
        {
            std::vector<uint8_t> old(mask.size(), 0);
            for_each_sel_pixel(m, w, h, [&](size_t i) { old[i] = 1; });
            bool any = false;
            for (size_t i = 0; i < mask.size(); ++i)
            {
                mask[i] = merge == MERGE_ADD ? (mask[i] | old[i]) : (old[i] && !mask[i]);
                any = any || mask[i];
            }
            if (!any)
            {
                deselect(m);
                return;
            }
        }
        set_mask(m, mask, w, h);
        m->shape = SHAPE_MASK;
        m->has = true;
        changed(m);
    }

    /* ---- Input ---- */

    static Glib::RefPtr<Gtk::Adjustment> hadj(const PPUMarquee *m) { return m->scroller->get_hadjustment(); }
    static Glib::RefPtr<Gtk::Adjustment> vadj(const PPUMarquee *m) { return m->scroller->get_vadjustment(); }

    static void start_pan(PPUMarquee *m, double root_x, double root_y)
    {
        m->panning = true;
        m->pan_x = root_x;
        m->pan_y = root_y;
        m->pan_h = hadj(m)->get_value();
        m->pan_v = vadj(m)->get_value();
        set_cursor(m, named_cursor("move"));
    }

    static void end_pan(PPUMarquee *m)
    {
        m->panning = false;
        refresh_cursor(m);
    }

    static bool press(PPUMarquee *m, GdkEventButton *e)
    {
        // A double click's second press has already come as a plain press.
        if (e->type != GDK_BUTTON_PRESS)
            return true;
        m->area->grab_focus();   // for Esc, Ctrl+C/A/D, tool keys, arrows and Space
        const int px = (int)std::floor(e->x), py = (int)std::floor(e->y);
        m->last_x = px;
        m->last_y = py;
        m->mods = e->state;

        if (e->button == 2)
        {
            start_pan(m, e->x_root, e->y_root);
            return true;
        }
        if (e->button != 1)
            return false;

        m->click_outside = false;
        if (m->tool == TOOL_HAND || m->space)
        {
            if (!m->space && m->has)   // a click here deselects; a drag still pans
            {
                double x, y;
                to_source(m, px, py, &x, &y);
                m->click_outside = !inside_sel(m, x, y);
                m->down_rx = e->x_root;
                m->down_ry = e->y_root;
            }
            start_pan(m, e->x_root, e->y_root);
            if (!m->space)
                m->area->emit_pixel_click(e->x, e->y);   // the viewer's own pick
            return true;
        }
        if (m->tool == TOOL_WAND)
        {
            double x, y;
            to_source(m, px, py, &x, &y);
            const Merge merge = held_merge(e->state, true);
            if (m->has && merge == MERGE_NONE && inside_sel(m, x, y))
            {
                begin_drag(m, px, py);
                m->wand_click = true;
            }
            else
                wand(m, x, y, merge);
            return true;
        }
        begin_drag(m, px, py, held_merge(e->state, false));
        return true;
    }

    static bool motion(PPUMarquee *m, GdkEventMotion *e)
    {
        const int px = (int)std::floor(e->x), py = (int)std::floor(e->y);
        m->last_x = px;
        m->last_y = py;
        m->mods = e->state;
        if (m->click_outside &&
            (std::fabs(e->x_root - m->down_rx) > kClickSlop || std::fabs(e->y_root - m->down_ry) > kClickSlop))
            m->click_outside = false;
        if (m->panning)
        {
            hadj(m)->set_value(m->pan_h - (e->x_root - m->pan_x));
            vadj(m)->set_value(m->pan_v - (e->y_root - m->pan_y));
            return true;
        }
        if (m->drag == DRAG_NONE)
        {
            refresh_cursor(m);
            return false;
        }
        drag_to(m, px, py, (e->state & GDK_SHIFT_MASK) != 0);
        return true;
    }

    static bool release(PPUMarquee *m, GdkEventButton *e)
    {
        if (e->button == 2)
        {
            if (m->panning)
                end_pan(m);
            return true;
        }
        if (e->button != 1)
            return false;
        const int px = (int)std::floor(e->x), py = (int)std::floor(e->y);
        if (m->panning)
            end_pan(m);
        if (m->drag == DRAG_NONE)
        {
            if (m->click_outside)
                deselect(m);
            m->click_outside = false;
            return true;
        }
        if (m->drag == DRAG_LASSO)
            m->has = m->lasso.size() >= 3 && poly_area(m->lasso) >= 1.0;
        // A click in a corner's rotate zone is still a click outside, a press that left
        // no selection where there was one is a deselect, and so is a wand click inside it.
        const bool still = std::abs(px - m->down_x) <= kClickSlop && std::abs(py - m->down_y) <= kClickSlop;
        const bool click = (m->drag == DRAG_ROTATE || m->wand_click) && still;
        const bool cleared = (m->drag == DRAG_NEW || m->drag == DRAG_LASSO) && m->had_sel && !m->has;
        const bool merging = m->merge != MERGE_NONE;
        m->drag = DRAG_NONE;
        m->wand_click = false;
        if (merging)
            finish_merge(m);
        else if (click || cleared)
            deselect(m);
        else
            changed(m);
        refresh_cursor(m);
        return true;
    }

    // The press's grab went elsewhere: what the drag made so far stays.
    static void grab_broken(PPUMarquee *m)
    {
        m->panning = false;
        if (m->drag == DRAG_NONE)
            return;
        if (m->drag == DRAG_LASSO)
            m->has = m->lasso.size() >= 3 && poly_area(m->lasso) >= 1.0;
        m->drag = DRAG_NONE;
        if (m->merge != MERGE_NONE)
            finish_merge(m);
        else
            changed(m);
    }

    static void focus_out(PPUMarquee *m)
    {
        m->space = false;
    }

    // Ctrl+wheel: the next zoom in the combo, keeping the source pixel under (cx, cy) there.
    static void zoom_at(PPUMarquee *m, int zoom, double cx, double cy)
    {
        const int entries = (int)m->zoom_combo->get_model()->children().size();
        zoom = std::clamp(zoom, 1, std::max(1, entries));
        const int old = scale(m);
        if (zoom == old)
            return;
        m->zoom_sx = cx / old;
        m->zoom_sy = cy / old;
        m->zoom_vx = cx - hadj(m)->get_value();
        m->zoom_vy = cy - vadj(m)->get_value();
        m->zoom_pending = true;
        m->zoom_combo->set_active(zoom - 1);   // its handler zooms the canvas
        if (m->area->zoom != zoom)
            m->area->set_zoom(zoom);
    }

    static bool scroll(PPUMarquee *m, GdkEventScroll *e)
    {
        if (!(e->state & GDK_CONTROL_MASK))
            return false;   // the scrolled window's
        int notches = 0;
        if (e->direction == GDK_SCROLL_UP)
            notches = 1;
        else if (e->direction == GDK_SCROLL_DOWN)
            notches = -1;
        else if (e->direction == GDK_SCROLL_SMOOTH)
        {
            m->wheel -= e->delta_y;   // wheel up zooms in
            notches = (int)m->wheel;
            m->wheel -= notches;
        }
        if (notches)
            zoom_at(m, scale(m) + notches, e->x, e->y);
        return true;
    }

    // The new size is in: scroll so the zoomed point is back under the pointer.
    static void allocated(PPUMarquee *m)
    {
        if (!m->zoom_pending)
            return;
        m->zoom_pending = false;
        m->zoom_idle.disconnect();
        m->zoom_idle = Glib::signal_idle().connect([m] {
            const int s = scale(m);
            hadj(m)->set_value(m->zoom_sx * s - m->zoom_vx);
            vadj(m)->set_value(m->zoom_sy * s - m->zoom_vy);
            return false;
        });
    }

    // The modifiers once this key event is through: GDK reports the ones before it.
    static guint mods_after(const GdkEventKey *e)
    {
        guint bit = 0;
        switch (e->keyval)
        {
        case GDK_KEY_Control_L:
        case GDK_KEY_Control_R:
            bit = GDK_CONTROL_MASK;
            break;
        case GDK_KEY_Shift_L:
        case GDK_KEY_Shift_R:
            bit = GDK_SHIFT_MASK;
            break;
        case GDK_KEY_Alt_L:
        case GDK_KEY_Alt_R:
        case GDK_KEY_Meta_L:
        case GDK_KEY_Meta_R:
            bit = GDK_MOD1_MASK;
            break;
        }
        return e->type == GDK_KEY_PRESS ? (e->state | bit) : (e->state & ~bit);
    }

    static bool key(PPUMarquee *m, GdkEventKey *e)
    {
        const guint keyval = gdk_keyval_to_lower(e->keyval);
        switch (keyval)
        {
        case GDK_KEY_Control_L:
        case GDK_KEY_Control_R:
        case GDK_KEY_Shift_L:
        case GDK_KEY_Shift_R:
        case GDK_KEY_Alt_L:
        case GDK_KEY_Alt_R:
        case GDK_KEY_Meta_L:
        case GDK_KEY_Meta_R:
            m->mods = mods_after(e);
            refresh_cursor(m);
            return false;
        }
        if (e->type != GDK_KEY_PRESS)
        {
            if (keyval != GDK_KEY_space)
                return false;
            m->space = false;
            refresh_cursor(m);
            return true;
        }

        const bool ctrl = e->state & GDK_CONTROL_MASK;
        const bool shift = e->state & GDK_SHIFT_MASK;
        const bool alt = e->state & GDK_MOD1_MASK;
        if (keyval == GDK_KEY_space)
        {
            m->space = true;
            refresh_cursor(m);
            return true;
        }
        if (keyval == GDK_KEY_Escape || keyval == GDK_KEY_Delete || (ctrl && keyval == GDK_KEY_d))
        {
            deselect(m);
            return true;
        }
        if (ctrl && keyval == GDK_KEY_a)
        {
            const int w = picture_w(m), h = picture_h(m);
            if (w <= 0 || h <= 0)
                return true;
            m->shape = SHAPE_RECT;
            m->sel = { w / 2.0, h / 2.0, (double)w, (double)h, 0 };
            m->has = true;
            changed(m);
            return true;
        }
        if (ctrl && keyval == GDK_KEY_c)
        {
            copy_picture(m);
            return true;
        }
        if (!ctrl && !alt && m->drag == DRAG_NONE)
        {
            switch (keyval)
            {
            case GDK_KEY_h:
                set_tool(m, TOOL_HAND);
                return true;
            case GDK_KEY_m:
                set_tool(m, TOOL_RECT);
                return true;
            case GDK_KEY_l:
                set_tool(m, TOOL_LASSO);
                return true;
            case GDK_KEY_w:
                set_tool(m, TOOL_WAND);
                return true;
            case GDK_KEY_g:
                toggle_snap();
                return true;
            }
        }
        int dirx = 0, diry = 0;
        switch (keyval)
        {
        case GDK_KEY_Left:
        case GDK_KEY_KP_Left:
            dirx = -1;
            break;
        case GDK_KEY_Right:
        case GDK_KEY_KP_Right:
            dirx = 1;
            break;
        case GDK_KEY_Up:
        case GDK_KEY_KP_Up:
            diry = -1;
            break;
        case GDK_KEY_Down:
        case GDK_KEY_KP_Down:
            diry = 1;
            break;
        }
        if ((dirx || diry) && m->tool != TOOL_HAND && m->has && m->drag == DRAG_NONE)
        {
            const double step = (shift || viewer_snap) ? grid_of(m) : 1;   // Shift or Snap to Grid: one cell
            const double dx = dirx * step, dy = diry * step;
            if (m->shape == SHAPE_LASSO)
            {
                for (Pt &p : m->lasso)
                {
                    p.x += dx;
                    p.y += dy;
                }
            }
            else if (m->shape == SHAPE_MASK)
            {
                m->ox += (int)dx;
                m->oy += (int)dy;
            }
            else
            {
                m->sel.cx += dx;
                m->sel.cy += dy;
            }
            changed(m);
            return true;
        }
        return false;
    }

    /* ---- Tool panel ---- */

    static const char *tip(int button)
    {
        static const char *const tips[BTN_COUNT] = {
            N_("Hand (H)"),
            N_("Rectangle Select (M): Ctrl+drag adds, Alt+drag removes"),
            N_("Lasso Select (L): Ctrl+drag adds, Alt+drag removes"),
            N_("Magic Wand (W): Ctrl+click adds, Alt+click removes"),
            N_("Snap to Grid (G): Rectangle Select and moves follow the tile grid"),
            N_("Copy to Clipboard (Ctrl+C)"),
            N_("Export to PNG..."),
        };
        return _(tips[button]);
    }

    // 16x16 icons: # outline, w white, b blue, g grey, o board, y spark, r red.
    static Glib::RefPtr<Gdk::Pixbuf> icon(int button)
    {
        static const char *const icons[BTN_COUNT][16] = {
            {   // hand
                "................", "......##........", "...###ww###.....", "..#ww#ww#ww#....",
                "..#ww#ww#ww###..", "..#ww#ww#ww#ww#.", "..#ww#ww#ww#ww#.", "###ww#ww#ww#ww#.",
                "#w#wwwwwwwwwww#.", "#wwwwwwwwwwwww#.", ".#wwwwwwwwwwww#.", "..#wwwwwwwwwww#.",
                "...#wwwwwwwww#..", "....#wwwwwwww#..", ".....#wwwwwww#..", ".....#########..",
            },
            {   // rectangle select
                "................", ".##.##.##.##.##.", ".#............#.", "................",
                ".#............#.", ".#............#.", "................", ".#............#.",
                ".#............#.", "................", ".#............#.", ".#............#.",
                "................", ".#............#.", ".##.##.##.##.##.", "................",
            },
            {   // lasso
                "................", ".....######.....", "...##......##...", "..#..........#..",
                ".#............#.", ".#............#.", ".#............#.", "..#..........#..",
                "...##......##...", ".....######.....", "....##..........", "....#...........",
                ".....#..........", "....#...........", "...#............", "................",
            },
            {   // magic wand
                "................", "...y............", "...y.......y....", ".yyyyy....yyy...",
                "...y.......y....", "...y..##........", ".....#ww#.......", "......#ww#......",
                ".......#bb#.....", "........#bb#....", "...y.....#bb#...", "..yyy.....#bb#..",
                "...y.......#bb#.", "............#bb#", ".............#b#", "..............#.",
            },
            {   // magnet
                "................", "................", ".....######.....", "...##rrrrrr##...",
                "..#rrrrrrrrrr#..", ".#rrrr####rrrr#.", ".#rrr#....#rrr#.", ".#rrr#....#rrr#.",
                ".#rrr#....#rrr#.", ".#rrr#....#rrr#.", ".#####....#####.", ".#www#....#www#.",
                ".#www#....#www#.", ".#####....#####.", "................", "................",
            },
            {   // clipboard
                "................", "......####......", "..####g##g####..", "..#oo#gggg#oo#..",
                "..#oo######oo#..", "..#oowwwwwwoo#..", "..#oow####woo#..", "..#oowwwwwwoo#..",
                "..#oow####woo#..", "..#oowwwwwwoo#..", "..#oow###wwoo#..", "..#oowwwwwwoo#..",
                "..#oooooooooo#..", "..############..", "................", "................",
            },
            {   // floppy
                "................", ".##############.", ".#bb#ggg##g#bb#.", ".#bb#ggg##g#bb#.",
                ".#bb#gggggg#bb#.", ".#bb########bb#.", ".#bbbbbbbbbbbb#.", ".#bbbbbbbbbbbb#.",
                ".#b##########b#.", ".#b#wwwwwwww#b#.", ".#b#w######w#b#.", ".#b#wwwwwwww#b#.",
                ".#b#w######w#b#.", ".#b#wwwwwwww#b#.", ".##############.", "................",
            },
        };
        auto pixbuf = Gdk::Pixbuf::create(Gdk::COLORSPACE_RGB, true, 8, 16, 16);
        pixbuf->fill(0x00000000);
        guint8 *pixels = pixbuf->get_pixels();
        const int stride = pixbuf->get_rowstride();
        for (int row = 0; row < 16; ++row)
            for (int col = 0; col < 16; ++col)
            {
                uint32_t rgb;
                switch (icons[button][row][col])
                {
                case '#': rgb = 0x282828; break;
                case 'w': rgb = 0xFFFFFF; break;
                case 'b': rgb = 0x3C6EC8; break;
                case 'g': rgb = 0xA0A0A0; break;
                case 'o': rgb = 0xC89650; break;
                case 'y': rgb = 0xF0C81E; break;
                case 'r': rgb = 0xD23232; break;
                default: continue;
                }
                guint8 *p = pixels + (size_t)row * stride + col * 4;
                p[0] = (rgb >> 16) & 0xFF;
                p[1] = (rgb >> 8) & 0xFF;
                p[2] = rgb & 0xFF;
                p[3] = 255;
            }
        return pixbuf;
    }

    static Gtk::Widget *build_panel(PPUMarquee *m)
    {
        auto panel = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 2));
        for (int i = 0; i < BTN_COUNT; i++)
        {
            if (i == BTN_SNAP || i == BTN_COPY)   // groups: tools, Snap, actions
                panel->pack_start(*Gtk::manage(new Gtk::Separator(Gtk::ORIENTATION_HORIZONTAL)),
                                  Gtk::PACK_SHRINK, 3);
            Gtk::Button *button = i <= BTN_SNAP ? Gtk::manage(new Gtk::ToggleButton())
                                                : Gtk::manage(new Gtk::Button());
            button->add(*Gtk::manage(new Gtk::Image(icon(i))));
            button->set_relief(Gtk::RELIEF_NONE);
            button->set_can_focus(false);
            S9xToolTip(*button, tip(i));
            if (i <= BTN_SNAP)
            {
                auto toggle = static_cast<Gtk::ToggleButton *>(button);
                toggle->signal_toggled().connect([m, i] {
                    if (m->syncing)
                        return;
                    if (i == BTN_SNAP)
                        toggle_snap();
                    else
                        set_tool(m, (Tool)i);   // and back on, if the current tool was clicked off
                    m->area->grab_focus();      // for the canvas's keys
                });
            }
            else
                button->signal_clicked().connect([m, i] {
                    if (i == BTN_COPY)
                        copy_picture(m);
                    else
                        export_picture(m);
                    m->area->grab_focus();
                });
            m->buttons[i] = button;
            panel->pack_start(*button, Gtk::PACK_SHRINK);
        }
        sync_panel(m);
        return panel;
    }
};


bool S9xViewerSaveHotkey(Gtk::Window *window)
{
    for (PPUMarquee *m : PPUMarquee::all())
    {
        if (!m->area->get_mapped())   // a background tab, or not shown
            continue;
        Gtk::Widget *top = m->area->get_toplevel();
        if (top == window)
        {
            PPUMarquee::save_picture(m);
            return true;
        }
    }
    return false;
}

/* ---- PPUImageArea -------------------------------------------------------- */

PPUImageArea::PPUImageArea()
{
    add_events(Gdk::BUTTON_PRESS_MASK);
    // gtkmm 3 has no virtual on_grab_broken_event to override.
    signal_grab_broken_event().connect(sigc::mem_fun(*this, &PPUImageArea::on_grab_broken), false);
}

void PPUImageArea::set_image(const ppuviewer::Image &image)
{
    if (image.empty())
    {
        surface.clear();
        apply_size();
        queue_draw();
        return;
    }

    if (!surface || surface->get_width() != image.width || surface->get_height() != image.height)
        surface = Cairo::ImageSurface::create(Cairo::FORMAT_ARGB32, image.width, image.height);

    surface->flush();
    unsigned char *data = surface->get_data();
    const int stride = surface->get_stride();
    for (int y = 0; y < image.height; y++)
        memcpy(data + (size_t)y * stride, image.row(y), (size_t)image.width * 4);
    surface->mark_dirty();

    apply_size();
    queue_draw();
}

void PPUImageArea::set_zoom(int new_zoom)
{
    zoom = std::max(1, new_zoom);
    apply_size();
    queue_draw();
}

void PPUImageArea::set_fit_to_widget(bool fit)
{
    fit_to_widget = fit;
    apply_size();
    queue_draw();
}

void PPUImageArea::set_background(ppuviewer::Pixel color)
{
    background = color;
    queue_draw();
}

void PPUImageArea::apply_size()
{
    if (fit_to_widget || !surface)
        return;
    set_size_request(surface->get_width() * zoom, surface->get_height() * zoom);
}

int PPUImageArea::fitted_scale() const
{
    if (!surface)
        return 1;
    return std::max(1, std::min(get_allocated_width() / std::max(1, surface->get_width()),
                                get_allocated_height() / std::max(1, surface->get_height())));
}

bool PPUImageArea::on_draw(const Cairo::RefPtr<Cairo::Context> &cr)
{
    set_source_rgb(cr, background);
    cr->paint();

    if (!surface)
        return true;

    const int scale = fit_to_widget ? fitted_scale() : zoom;
    const int x = fit_to_widget ? (get_allocated_width() - surface->get_width() * scale) / 2 : 0;
    const int y = fit_to_widget ? (get_allocated_height() - surface->get_height() * scale) / 2 : 0;

    auto pattern = Cairo::SurfacePattern::create(surface);
    /* Whole-number zoom of 8x8 tiles: anything but nearest would blur them. */
    pattern->set_filter(Cairo::FILTER_NEAREST);

    cr->save();
    cr->translate(x, y);
    cr->scale(scale, scale);
    cr->set_source(pattern);
    cr->paint();
    cr->restore();

    if (marquee)
        PPUMarquee::draw(marquee.get(), cr);
    return true;
}

void PPUImageArea::emit_pixel_click(double event_x, double event_y)
{
    if (!surface)
        return;
    const int scale = fit_to_widget ? fitted_scale() : zoom;
    const int origin_x =
        fit_to_widget ? (get_allocated_width() - surface->get_width() * scale) / 2 : 0;
    const int origin_y =
        fit_to_widget ? (get_allocated_height() - surface->get_height() * scale) / 2 : 0;

    const int x = ((int)event_x - origin_x) / scale;
    const int y = ((int)event_y - origin_y) / scale;
    if (x >= 0 && x < surface->get_width() && y >= 0 && y < surface->get_height())
        signal_pixel_clicked.emit(x, y);
}

bool PPUImageArea::on_button_press_event(GdkEventButton *event)
{
    if (event->button == 3)
    {
        if (event->type == GDK_BUTTON_PRESS)
            signal_menu_requested.emit(event);
        return true;
    }
    if (marquee)
        return PPUMarquee::press(marquee.get(), event);
    if (event->button != 1 || !surface)
        return false;
    emit_pixel_click(event->x, event->y);
    return true;
}

bool PPUImageArea::on_button_release_event(GdkEventButton *event)
{
    return marquee ? PPUMarquee::release(marquee.get(), event) : false;
}

bool PPUImageArea::on_motion_notify_event(GdkEventMotion *event)
{
    return marquee ? PPUMarquee::motion(marquee.get(), event) : false;
}

bool PPUImageArea::on_scroll_event(GdkEventScroll *event)
{
    return marquee ? PPUMarquee::scroll(marquee.get(), event) : false;
}

bool PPUImageArea::on_key_press_event(GdkEventKey *event)
{
    return marquee ? PPUMarquee::key(marquee.get(), event) : false;
}

bool PPUImageArea::on_key_release_event(GdkEventKey *event)
{
    return marquee ? PPUMarquee::key(marquee.get(), event) : false;
}

bool PPUImageArea::on_focus_out_event(GdkEventFocus *event)
{
    if (marquee)
        PPUMarquee::focus_out(marquee.get());
    return Gtk::DrawingArea::on_focus_out_event(event);
}

bool PPUImageArea::on_grab_broken(GdkEventGrabBroken *)
{
    if (marquee)
        PPUMarquee::grab_broken(marquee.get());
    return false;
}

void PPUImageArea::on_size_allocate(Gtk::Allocation &allocation)
{
    Gtk::DrawingArea::on_size_allocate(allocation);
    if (marquee)
        PPUMarquee::allocated(marquee.get());
}

PPUImageArea::~PPUImageArea() = default;

Gtk::Widget &PPUImageArea::attach_tools(PPUViewerWindow &owner, Gtk::ScrolledWindow &scroller,
                                        Gtk::ComboBoxText &zoom_combo, const PPUPictureFn &picture,
                                        const char *what, const char *export_name)
{
    marquee = std::make_unique<PPUMarquee>();
    PPUMarquee *m = marquee.get();
    m->area = this;
    m->owner = &owner;
    m->scroller = &scroller;
    m->zoom_combo = &zoom_combo;
    m->picture = picture;
    m->what = what;
    m->export_name = export_name;
    PPUMarquee::all().push_back(m);

    add_events(Gdk::BUTTON_PRESS_MASK | Gdk::BUTTON_RELEASE_MASK | Gdk::POINTER_MOTION_MASK |
               Gdk::SCROLL_MASK | Gdk::SMOOTH_SCROLL_MASK | Gdk::KEY_PRESS_MASK |
               Gdk::KEY_RELEASE_MASK | Gdk::FOCUS_CHANGE_MASK);
    set_can_focus(true);

    auto box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 2));
    box->pack_start(*PPUMarquee::build_panel(m), Gtk::PACK_SHRINK);
    box->pack_start(scroller, Gtk::PACK_EXPAND_WIDGET);
    return *box;
}

void PPUImageArea::set_grid_cell(int cell)
{
    if (marquee)
        marquee->grid = cell > 0 ? cell : 8;
}

void PPUImageArea::copy_picture()
{
    if (marquee)
        PPUMarquee::copy_picture(marquee.get());
}

void PPUImageArea::export_picture()
{
    if (marquee)
        PPUMarquee::export_picture(marquee.get());
}

void PPUImageArea::save_picture()
{
    if (marquee)
        PPUMarquee::save_picture(marquee.get());
}

/* ---- PPUPaletteArea ------------------------------------------------------ */

PPUPaletteArea::PPUPaletteArea()
{
    add_events(Gdk::BUTTON_PRESS_MASK);
    set_size_request(-1, 80);
    for (auto &color : colors)
        color = 0xFF000000u;
}

void PPUPaletteArea::set_colors(const ppuviewer::Pixel new_colors[256])
{
    std::copy(new_colors, new_colors + 256, colors);
    queue_draw();
}

void PPUPaletteArea::set_selected(int index)
{
    selected = std::clamp(index, 0, 255);
    queue_draw();
}

bool PPUPaletteArea::on_draw(const Cairo::RefPtr<Cairo::Context> &cr)
{
    const double cell_w = get_allocated_width() / 16.0;
    const double cell_h = get_allocated_height() / 16.0;

    for (int i = 0; i < 256; i++)
    {
        set_source_rgb(cr, colors[i]);
        cr->rectangle((i % 16) * cell_w, (i / 16) * cell_h, cell_w, cell_h);
        cr->fill();
    }

    cr->set_source_rgb(1.0, 1.0, 1.0);
    cr->set_line_width(1.0);
    cr->rectangle((selected % 16) * cell_w + 0.5, (selected / 16) * cell_h + 0.5, cell_w - 1,
                  cell_h - 1);
    cr->stroke();
    return true;
}

bool PPUPaletteArea::on_button_press_event(GdkEventButton *event)
{
    if (event->button != 1)
        return false;

    const int column =
        std::clamp((int)(event->x * 16 / std::max(1, get_allocated_width())), 0, 15);
    const int row = std::clamp((int)(event->y * 16 / std::max(1, get_allocated_height())), 0, 15);
    set_selected(row * 16 + column);
    signal_selection_changed.emit(selected);
    return true;
}

/* ---- PPUViewerWindow ----------------------------------------------------- */

PPUViewerWindow::PPUViewerWindow(const char *title)
{
    set_title(title);
    if (Gtk::Window *owner = S9xToolWindowsOwner())
        set_transient_for(*owner);
    set_update_interval(interval);
}

PPUViewerWindow::~PPUViewerWindow()
{
    shutdown();
}

void PPUViewerWindow::shutdown()
{
    tick_connection.disconnect();
}

void PPUViewerWindow::set_rate(int rate_ms)
{
    set_update_interval(rate_ms > 0 ? rate_ms : 1000 / 60);
}

void PPUViewerWindow::set_update_interval(int milliseconds)
{
    interval = std::max(1, milliseconds);
    tick_connection.disconnect();
    tick_connection = Glib::signal_timeout().connect(sigc::mem_fun(*this, &PPUViewerWindow::tick),
                                                     interval);
}

bool PPUViewerWindow::tick()
{
    // Not while frozen, a background tab or minimized; the next tick on screen catches up.
    if (!auto_update || !S9xToolWindowsShowing(this))
        return true;

    refresh();
    return true;
}

void PPUViewerWindow::set_auto_update(bool on)
{
    auto_update = on;
    if (on)
    {
        frozen.reset();
        return;
    }
    take_frame();   // freeze on the current frame
    refresh();
}

void PPUViewerWindow::take_frame()
{
    if (auto_update)
        return;
    if (!frozen)
        frozen = std::make_unique<ViewerFrozen>();
    S9xViewFreeze(*frozen);
}

const ViewerFrozen *PPUViewerWindow::frozen_view() const
{
    return auto_update ? nullptr : frozen.get();
}

void PPUViewerWindow::export_image(const ppuviewer::Image &image, const char *default_name)
{
    if (image.empty())
        return;

    Gtk::Window &parent = *S9xToolWindowsDialogParent(this);
    Gtk::FileChooserDialog dialog(parent, _("Export to PNG..."), Gtk::FILE_CHOOSER_ACTION_SAVE);
    dialog.add_button(_("_Cancel"), Gtk::RESPONSE_CANCEL);
    dialog.add_button(_("_Save"), Gtk::RESPONSE_ACCEPT);
    dialog.set_do_overwrite_confirmation(true);
    S9xNumberExportDialog(dialog, default_name);

    auto filter = Gtk::FileFilter::create();
    filter->set_name(_("PNG Image"));
    filter->add_pattern("*.png");
    dialog.add_filter(filter);

    if (dialog.run() != Gtk::RESPONSE_ACCEPT)
        return;

    std::string filename = dialog.get_filename();
    dialog.hide();
    S9xRememberExportDir(filename);

    if (filename.size() < 4 ||
        filename.compare(filename.size() - 4, 4, ".png") != 0)
        filename += ".png";

    if (!ppuviewer::write_png(filename, image))
        Gtk::MessageDialog(parent, _("Failed to save PNG."), false, Gtk::MESSAGE_ERROR,
                           Gtk::BUTTONS_CLOSE, true)
            .run();
}

void PPUViewerWindow::save_image(const ppuviewer::Image &image, const char *name)
{
    if (image.empty())
        return;
    const std::string dir = S9xGetDirectory(SCREENSHOT_DIR);
    const std::string base = name;
    const size_t dot = base.rfind('.');
    const std::string stem = base.substr(0, dot);
    const std::string ext = dot == std::string::npos ? "" : base.substr(dot);
    std::string file;
    for (int n = 1; n < 100000; n++)
    {
        char suffix[16];
        snprintf(suffix, sizeof(suffix), "_%03d", n);
        file = stem + suffix + ext;
        if (!Glib::file_test(Glib::build_filename(dir, file), Glib::FILE_TEST_EXISTS))
            break;
    }
    if (dir.empty() || !ppuviewer::write_png(Glib::build_filename(dir, file), image))
    {
        Gtk::MessageDialog(*S9xToolWindowsDialogParent(this), _("Failed to save PNG."), false,
                           Gtk::MESSAGE_ERROR, Gtk::BUTTONS_CLOSE, true)
            .run();
        return;
    }
    const std::string message = "Saved " + file;
    S9xSetInfoString(message.c_str());   // on screen, as win32's S9xMessage puts it
}

void PPUViewerWindow::copy_image(const ppuviewer::Image &image, const char *what)
{
    if (image.empty())
        return;
    auto pixbuf = Gdk::Pixbuf::create(Gdk::COLORSPACE_RGB, true, 8, image.width, image.height);
    guint8 *pixels = pixbuf->get_pixels();
    const int stride = pixbuf->get_rowstride();
    for (int y = 0; y < image.height; y++)
    {
        const ppuviewer::Pixel *src = image.row(y);
        guint8 *dst = pixels + (size_t)y * stride;
        for (int x = 0; x < image.width; x++, dst += 4)
        {
            // 0xAARRGGBB to the pixbuf's R, G, B, A bytes.
            dst[0] = (src[x] >> 16) & 0xFF;
            dst[1] = (src[x] >> 8) & 0xFF;
            dst[2] = src[x] & 0xFF;
            dst[3] = (src[x] >> 24) & 0xFF;
        }
    }
    Gtk::Clipboard::get()->set_image(pixbuf);
    if (what)
    {
        const std::string message = std::string(what) + " copied to the clipboard";
        S9xSetInfoString(message.c_str());   // on screen, as win32's S9xMessage puts it
    }
}

/* ---- PPURepeatButton ----------------------------------------------------- */

namespace
{
constexpr int kRepeatDelayMs = 250;
constexpr int kRepeatRateMs = 50;
} // namespace

PPURepeatButton::PPURepeatButton(const Glib::ustring &label, const std::function<void()> &action_)
    : Gtk::Button(label), action(action_)
{
    signal_clicked().connect([this] { action(); });
}

PPURepeatButton::~PPURepeatButton()
{
    repeat.disconnect();
}

bool PPURepeatButton::on_button_press_event(GdkEventButton *event)
{
    const bool handled = Gtk::Button::on_button_press_event(event);
    if (event->button == 1)
    {
        repeat.disconnect();
        repeat = Glib::signal_timeout().connect(
            [this] {
                repeat.disconnect();
                repeat = Glib::signal_timeout().connect(
                    [this] {
                        action();
                        return true;
                    },
                    kRepeatRateMs);
                return false;
            },
            kRepeatDelayMs);
    }
    return handled;
}

bool PPURepeatButton::on_button_release_event(GdkEventButton *event)
{
    repeat.disconnect();
    return Gtk::Button::on_button_release_event(event);
}

/* Where the last export went; the next one starts there. */
static std::string export_dir;

void S9xNumberExportDialog(Gtk::FileChooserDialog &dialog, const char *default_name)
{
    if (export_dir.empty())
        export_dir = S9xGetDirectory(SCREENSHOT_DIR);
    const std::string name = default_name;
    const size_t dot = name.rfind('.');
    const std::string stem = name.substr(0, dot);
    const std::string ext = dot == std::string::npos ? "" : name.substr(dot);
    std::string numbered = name;
    for (int n = 1; n < 100000; n++)
    {
        char suffix[16];
        snprintf(suffix, sizeof(suffix), "_%03d", n);
        numbered = stem + suffix + ext;
        if (!Glib::file_test(Glib::build_filename(export_dir, numbered), Glib::FILE_TEST_EXISTS))
            break;
    }
    if (!export_dir.empty())
        dialog.set_current_folder(export_dir);
    dialog.set_current_name(numbered);
}

void S9xRememberExportDir(const std::string &filename)
{
    export_dir = Glib::path_get_dirname(filename);
}

void S9xFillZoomCombo(Gtk::ComboBoxText &combo, int zoom)
{
    for (int i = 1; i <= 9; i++)
        combo.append(std::to_string(i) + "x");
    combo.set_active(std::clamp(zoom, 1, 9) - 1);
}

namespace
{

struct RateOption
{
    const char *label;
    int rate_ms;
};

const RateOption kRates[] = {
    { N_("Every frame"), 0 }, { N_("0.25s"), 250 }, { N_("0.5s"), 500 },
    { N_("1s"), 1000 },       { N_("2s"), 2000 },
};
constexpr int kRateCount = sizeof(kRates) / sizeof(kRates[0]);

S9xViewerPrefs viewer_prefs[S9X_VIEWER_COUNT] = {
    { 3, false, 0, 0, false, false, false, -1 },     // SNES Tile Viewer
    { 1, false, 0, 0, false, false, false, -1 },     // SNES Tilemap Viewer
    { 1, false, 0, 1000, false, false, true, -1 },   // SNES Sprite Viewer: screen outline
    { 3, false, 0, 0, false, false, false, -1 },     // GB Tile Viewer
    { 1, false, 0, 0, false, false, true, -1 },      // GB Tilemap Viewer: viewport
    { 1, false, 0, 0, false, false, true, -1 },      // GB Sprite Viewer: screen
};

} // namespace

int S9xRateNearest(int rate_ms)
{
    int best = 0;
    for (int i = 1; i < kRateCount; i++)
        if (std::abs(kRates[i].rate_ms - rate_ms) < std::abs(kRates[best].rate_ms - rate_ms))
            best = i;
    return kRates[best].rate_ms;
}

void S9xFillRateCombo(Gtk::ComboBoxText &combo, int rate_ms)
{
    const int nearest = S9xRateNearest(rate_ms);
    for (int i = 0; i < kRateCount; i++)
    {
        combo.append(_(kRates[i].label));
        if (kRates[i].rate_ms == nearest)
            combo.set_active(i);
    }
}

int S9xRateFromCombo(const Gtk::ComboBoxText &combo)
{
    const int index = combo.get_active_row_number();
    return index >= 0 && index < kRateCount ? kRates[index].rate_ms : 0;
}

S9xViewerPrefs &S9xViewerPref(int viewer)
{
    return viewer_prefs[viewer >= 0 && viewer < S9X_VIEWER_COUNT ? viewer : 0];
}

const std::vector<ToolConfigItem> &S9xViewerConfigItems()
{
    static std::vector<ToolConfigItem> items;
    if (!items.empty())
        return items;
    static const char *const keys[S9X_VIEWER_COUNT] = { "TileViewer",   "TilemapViewer",   "SpriteViewer",
                                                        "GBTileViewer", "GBTilemapViewer", "GBSpriteViewer" };
    const char *rate = "Auto update at most once per this many ms: 0 (every frame), 250, 500, 1000 or 2000";
    for (int v = 0; v < S9X_VIEWER_COUNT; v++)
    {
        S9xViewerPrefs &p = viewer_prefs[v];
        const std::string key = keys[v];
        const bool sprite = v == S9X_VIEWER_SPRITE || v == S9X_VIEWER_GB_SPRITE;
        const bool tilemap = v == S9X_VIEWER_TILEMAP || v == S9X_VIEWER_GB_TILEMAP;
        items.push_back({ key + "Zoom", &p.zoom, nullptr, "Zoom, 1-9" });
        if (!sprite)
            items.push_back({ key + "Grid", nullptr, &p.grid, "true to show the tile grid" });
        items.push_back({ key + "Background", &p.background, nullptr, "The Background list's entry, from 0" });
        items.push_back({ key + "RefreshRate", &p.rate_ms, nullptr, rate });
        if (tilemap)
        {
            items.push_back({ key + "LayerStack", nullptr, &p.stack, "true to open with the Layer stack on" });
            items.push_back({ key + "CopyHighlightedLayers", nullptr, &p.copy_highlighted,
                              "true for Copy and Export to take only the Layer stack's highlighted rows" });
        }
        if (v == S9X_VIEWER_TILEMAP)
            items.push_back({ key + "PanelWidth", &p.panel_width, nullptr,
                              "Width of the panel left of the map, as its bar was dragged; -1 = its own width" });
        if (v == S9X_VIEWER_SPRITE)
            items.push_back({ key + "ScreenOutline", nullptr, &p.overlay, "true to outline the visible screen" });
        else if (v == S9X_VIEWER_GB_TILEMAP)
            items.push_back({ key + "Viewport", nullptr, &p.overlay, "true to outline the screen's viewport" });
        else if (v == S9X_VIEWER_GB_SPRITE)
            items.push_back({ key + "ShowScreen", nullptr, &p.overlay, "true to show the screen area" });
    }
    items.push_back({ "SnapToGrid", nullptr, &viewer_snap,
                      "true for the viewers' Snap to Grid: the Rectangle Select takes whole tiles" });
    return items;
}

const char *S9xViewerTipText(int tip)
{
    switch (tip)
    {
    case S9X_TIP_ZOOM:
        return _("Zoom: each pixel of the picture drawn this many times larger.");
    case S9X_TIP_GRID:
        return _("Draw lines between tiles. Export leaves them out.");
    case S9X_TIP_GRID_COPY:
        return _("Draw lines between tiles. Copy and Export leave them out.");
    case S9X_TIP_AUTO_UPDATE:
        return _("Redraw as the game runs. Off: the picture only changes when you press Refresh or change a setting.");
    case S9X_TIP_REFRESH:
        return _("Redraw now. With Auto update off, this takes the current frame.");
    case S9X_TIP_RATE:
        return _("How often Auto update redraws: every frame, or at most once per 0.25 to 2 seconds. A slower rate costs less speed.");
    case S9X_TIP_STACK:
        return _("Draw every layer, sprites included, in one picture, front to back in the list's order.");
    }
    return "";
}

void S9xClosePPUViewers()
{
    S9xCloseTileViewers();
    S9xCloseTilemapViewers();
    S9xCloseSpriteViewers();
    S9xCloseGBViewers();
}
