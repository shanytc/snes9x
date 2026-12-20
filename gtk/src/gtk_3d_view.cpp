/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "gtk_3d_view.h"
#include "gtk_display.h"
#include "gtk_s9x.h"

#include "snes9x.h"
#include "display.h"
#include "gfx.h"
#include "ppu.h"
#include "widescreen.h"
#include "common/video/layer_3d.hpp"

#include <vector>

namespace
{

bool view_on = false;
bool view_frames = false;
bool view_depth = false;   // Apply Depth: each layer a box
bool view_smooth = false;  // Apply Smoothing: outlines rounded
layer3d::View view = layer3d::DefaultView();
std::vector<uint16> buffer;   // as GFX.ScreenBuffer: GFX.RealPPL across, room above
int drag = 0;                 // 1: turning (left button), 2: moving (right or middle)
double last_x = 0.0, last_y = 0.0;
double wheel = 0.0;           // smooth scrolling not yet a whole notch

// Running, the next frame shows a change; paused, the frame is presented again now.
void show_change()
{
    if (top_level && top_level->config->rom_loaded && top_level->is_paused() &&
        top_level->last_width > 0 && top_level->last_height > 0)
        S9xDeinitUpdate(top_level->last_width, top_level->last_height);
}

// How wide a pixel of the w x h 3D frame shows next to its height (scaled to fit, it takes the
// whole drawing area), and the flat picture's shape.
void shape_3d(int w, int h, float *par, float *aspect)
{
    const int scale = top_level->window->get_scale_factor();
    const int dw = top_level->drawing_area->get_allocated_width() * scale;
    const int dh = top_level->drawing_area->get_allocated_height() * scale;
    *par = 1.0f;
    *aspect = (float)w / h;
    if (dw <= 0 || dh <= 0)
        return;
    if (gui_config->scale_to_fit)
    {
        *par = ((float)dw / dh) / ((float)w / h);
        *aspect = gui_config->maintain_aspect_ratio ? (float)S9xGetAspect() : (float)dw / dh;
        return;
    }
    const S9xRect r = S9xApplyAspect(w, h, dw, dh);
    if (r.w > 0 && r.h > 0)
    {
        *par = ((float)r.w / r.h) / ((float)w / h);
        *aspect = (float)r.w / r.h;
    }
}

} // namespace

bool S9x3DViewOn()
{
    return view_on;
}

void S9xSet3DView(bool on)
{
    if (on == view_on)
        return;
    if (on)
    {
        if (!S9xSetLayerCapture(TRUE))
            return;
        buffer.assign(GFX.ScreenBuffer.size(), 0);
        S9xCaptureLayersStill();   // shown at once, not from the next frame on
    }
    else
    {
        S9xSetLayerCapture(FALSE);
        buffer.clear();
        buffer.shrink_to_fit();
        drag = 0;
    }
    view_on = on;
    S9xSetInfoString(on ? _("3D View: drag turns, right-drag moves, wheel zooms, Ctrl+wheel spreads, double-click resets.")
                        : _("3D View off."));
    show_change();
}

void S9xReset3DView()
{
    view = layer3d::DefaultView();
    if (view_on)
        show_change();
}

bool S9x3DViewFrames()
{
    return view_frames;
}

void S9xSet3DViewFrames(bool on)
{
    view_frames = on;
    if (view_on)
        show_change();
}

bool S9x3DViewDepth()
{
    return view_depth;
}

void S9xSet3DViewDepth(bool on)
{
    view_depth = on;
    if (view_on)
        show_change();
}

bool S9x3DViewSmooth()
{
    return view_smooth;
}

void S9xSet3DViewSmooth(bool on)
{
    view_smooth = on;
    if (view_on)
        show_change();
}

bool S9x3DViewFrame(uint16_t **frame, int *width, int *height, int *pitch)
{
    // A Game Boy game without the SGB BIOS draws no SNES layers.
    if (!view_on || Settings.StopEmulation || !LayerCapture.Valid || buffer.empty() ||
        (Settings.SuperGameBoy && !Settings.SGB_BIOSModeActive))
        return false;

    // Twice the picture's own size, so it fills the same frame on screen.
    const int w = (SNES_WIDTH + 2 * S9xWidescreenColumns()) * 2;
    const int h = (gui_config->overscan ? SNES_HEIGHT_EXTENDED : SNES_HEIGHT) * 2;
    uint16 *dst = &buffer[GFX.RealPPL * 32];
    float par, aspect;
    shape_3d(w, h, &par, &aspect);
    if (!layer3d::Render(view, dst, GFX.RealPPL, w, h, par, aspect, view_frames, view_depth, view_smooth))
        return false;

    // Messages in the image go on the 3D frame, drawn through GFX.Screen and IPPU's size.
    if (Settings.AutoDisplayMessages)
    {
        uint16 *screen = GFX.Screen;
        const int rw = IPPU.RenderedScreenWidth, rh = IPPU.RenderedScreenHeight;
        GFX.Screen = dst;
        IPPU.RenderedScreenWidth = w;
        IPPU.RenderedScreenHeight = h;
        S9xDisplayMessages(dst, GFX.RealPPL, w, h, 1);
        GFX.Screen = screen;
        IPPU.RenderedScreenWidth = rw;
        IPPU.RenderedScreenHeight = rh;
    }

    *frame = dst;
    *width = w;
    *height = h;
    *pitch = GFX.RealPPL;
    return true;
}

bool S9x3DViewButton(GdkEventButton *event)
{
    if (!view_on)
        return false;
    if (event->type == GDK_2BUTTON_PRESS && event->button == 1)
    {
        drag = 0;
        S9xReset3DView();
    }
    else if (event->type == GDK_BUTTON_PRESS && event->button >= 1 && event->button <= 3)
    {
        drag = event->button == 1 ? 1 : 2;
        last_x = event->x;
        last_y = event->y;
    }
    else if (event->type == GDK_BUTTON_RELEASE)
        drag = 0;
    return true;
}

bool S9x3DViewMotion(GdkEventMotion *event)
{
    if (!view_on)
        return false;
    if (!top_level->config->pointer_is_visible)
        top_level->show_mouse_cursor();
    top_level->config->pointer_timestamp = g_get_monotonic_time();
    if (!drag)
        return true;

    const int dx = (int)(event->x - last_x), dy = (int)(event->y - last_y);
    if (!dx && !dy)
        return true;
    last_x += dx;   // the fraction carries over
    last_y += dy;
    if (drag == 1)
        layer3d::Rotate(view, dx, dy);
    else
        layer3d::Pan(view, dx, dy, top_level->drawing_area->get_allocated_width(),
                     top_level->drawing_area->get_allocated_height());
    show_change();
    return true;
}

bool S9x3DViewScroll(GdkEventScroll *event)
{
    if (!view_on)
        return false;
    int notches = 0;
    if (event->direction == GDK_SCROLL_UP)
        notches = 1;
    else if (event->direction == GDK_SCROLL_DOWN)
        notches = -1;
    else if (event->direction == GDK_SCROLL_SMOOTH)
    {
        wheel -= event->delta_y;   // up is negative
        notches = (int)wheel;
        wheel -= notches;
    }
    if (!notches)
        return true;
    if (event->state & GDK_CONTROL_MASK)
        layer3d::Spread(view, notches);
    else
        layer3d::Zoom(view, notches);
    show_change();
    return true;
}
