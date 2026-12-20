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

#include <memory>
#include <vector>

namespace
{

bool view_on = false;
layer3d::Options options;  // the menu's switches and the Settings window's amounts
layer3d::View view = layer3d::DefaultView();
std::vector<uint16> buffer;   // as GFX.ScreenBuffer: GFX.RealPPL across, room above
int drag = 0;                 // 1: turning (left button), 2: moving (right or middle)
double last_x = 0.0, last_y = 0.0;
double wheel = 0.0;           // smooth scrolling not yet a whole notch

void sync_settings_window(); // the Settings window, if open, follows the switches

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
    return options.frames;
}

void S9xSet3DViewFrames(bool on)
{
    options.frames = on;
    if (view_on)
        show_change();
}

bool S9x3DViewDepth()
{
    return options.depth;
}

void S9xSet3DViewDepth(bool on)
{
    options.depth = on;
    sync_settings_window();
    if (view_on)
        show_change();
}

bool S9x3DViewSmooth()
{
    return options.smooth;
}

void S9xSet3DViewSmooth(bool on)
{
    options.smooth = on;
    sync_settings_window();
    if (view_on)
        show_change();
}

bool S9x3DViewAntiAlias()
{
    return options.antialias;
}

void S9xSet3DViewAntiAlias(bool on)
{
    options.antialias = on;
    sync_settings_window();
    if (view_on)
        show_change();
}

layer3d::Options &S9x3DOptions()
{
    return options;
}

namespace
{

// View -> 3D Display -> Settings... (win32's IDD_3D_SETTINGS): the amounts Apply Depth and
// Apply Smoothing use, each change shown at once.
class Settings3DWindow : public Gtk::Window
{
  public:
    Settings3DWindow();
    void sync(); // the controls as the amounts stand

  private:
    Gtk::Scale *slider(int low, int high, bool percent);
    void changed();

    void sensitivity(); // a switched-off feature's amounts greyed

    Gtk::CheckButton apply_depth, apply_smooth, apply_aa, tiles;
    Gtk::Scale *depth[layer3d::kLayers] = {};
    Gtk::Scale *solid_tiles = nullptr, *roundness = nullptr;
    Gtk::Label *depth_label[layer3d::kLayers] = {}, *solid_label = nullptr, *roundness_label = nullptr;
    bool syncing = false;
};

std::unique_ptr<Settings3DWindow> settings_window;

// The amounts Defaults puts back; the menu's switches stay as they are.
void reset_amounts()
{
    const layer3d::Options fresh;
    for (int l = 0; l < layer3d::kLayers; l++)
        options.layerDepth[l] = fresh.layerDepth[l];
    options.tiles = fresh.tiles;
    options.solidTiles = fresh.solidTiles;
    options.roundness = fresh.roundness;
}

Gtk::Scale *Settings3DWindow::slider(int low, int high, bool percent)
{
    auto scale = Gtk::manage(new Gtk::Scale(Gtk::Adjustment::create(low, low, high, 1.0, 4.0, 0.0)));
    scale->set_digits(0);
    scale->set_value_pos(Gtk::POS_RIGHT);
    scale->set_size_request(200, -1);
    scale->set_hexpand(true);
    if (percent)
        scale->signal_format_value().connect([](double value) -> Glib::ustring {
            return std::to_string((int)value) + "%";
        });
    scale->signal_value_changed().connect([this] { changed(); });
    return scale;
}

Settings3DWindow::Settings3DWindow()
    : apply_depth(_("Apply _Depth"), true),
      apply_smooth(_("Apply _Smoothing"), true),
      apply_aa(_("Apply _AntiAliasing"), true),
      tiles(_("Depth by tile and sprite"))
{
    set_title(_("3D Display Settings"));
    set_resizable(false);
    set_border_width(12);
    if (top_level)
        set_transient_for(*top_level->window.get());

    auto row_label = [](const char *text) {
        auto label = Gtk::manage(new Gtk::Label(text));
        label->set_halign(Gtk::ALIGN_END);
        return label;
    };
    auto new_grid = [] {
        auto grid = Gtk::manage(new Gtk::Grid);
        grid->set_row_spacing(6);
        grid->set_column_spacing(12);
        grid->set_border_width(12);
        return grid;
    };

    auto box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 12));

    // The switch, a thickness for each layer, then how much further solid tiles stand out.
    auto depth_frame = Gtk::manage(new Gtk::Frame(_("Depth")));
    auto depth_grid = new_grid();
    depth_grid->attach(apply_depth, 0, 0, 2, 1);
    const char *const names[layer3d::kLayers] = { _("BG1:"), _("BG2:"), _("BG3:"), _("BG4:"), _("Sprites:"), _("Backdrop:") };
    for (int l = 0; l < layer3d::kLayers; l++)
    {
        depth[l] = slider(layer3d::kLayerDepthMin, layer3d::kLayerDepthMax, false);
        depth_label[l] = row_label(names[l]);
        depth_grid->attach(*depth_label[l], 0, l + 1, 1, 1);
        depth_grid->attach(*depth[l], 1, l + 1, 1, 1);
    }
    solid_tiles = slider(layer3d::kSolidTilesMin, layer3d::kSolidTilesMax, true);
    solid_label = row_label(_("Solid tiles:"));
    depth_grid->attach(tiles, 0, layer3d::kLayers + 1, 2, 1);
    depth_grid->attach(*solid_label, 0, layer3d::kLayers + 2, 1, 1);
    depth_grid->attach(*solid_tiles, 1, layer3d::kLayers + 2, 1, 1);
    depth_frame->add(*depth_grid);
    box->pack_start(*depth_frame, Gtk::PACK_SHRINK);

    auto smooth_frame = Gtk::manage(new Gtk::Frame(_("Smoothing")));
    auto smooth_grid = new_grid();
    smooth_grid->attach(apply_smooth, 0, 0, 2, 1);
    roundness = slider(layer3d::kRoundnessMin, layer3d::kRoundnessMax, false);
    roundness_label = row_label(_("Roundness:"));
    smooth_grid->attach(*roundness_label, 0, 1, 1, 1);
    smooth_grid->attach(*roundness, 1, 1, 1, 1);
    smooth_frame->add(*smooth_grid);
    box->pack_start(*smooth_frame, Gtk::PACK_SHRINK);
    box->pack_start(apply_aa, Gtk::PACK_SHRINK);

    auto buttons = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
    auto defaults_button = Gtk::manage(new Gtk::Button(_("_Defaults"), true));
    auto close_button = Gtk::manage(new Gtk::Button(_("_Close"), true));
    buttons->pack_start(*defaults_button, Gtk::PACK_SHRINK);
    buttons->pack_end(*close_button, Gtk::PACK_SHRINK);
    box->pack_start(*buttons, Gtk::PACK_SHRINK);
    add(*box);

    tiles.signal_toggled().connect([this] { changed(); });
    // The switches are the menu's: flipping one here does what the menu item does.
    apply_depth.signal_toggled().connect([this] {
        if (!syncing)
            S9xSet3DViewDepth(apply_depth.get_active());
    });
    apply_smooth.signal_toggled().connect([this] {
        if (!syncing)
            S9xSet3DViewSmooth(apply_smooth.get_active());
    });
    apply_aa.signal_toggled().connect([this] {
        if (!syncing)
            S9xSet3DViewAntiAlias(apply_aa.get_active());
    });
    defaults_button->signal_clicked().connect([this] {
        reset_amounts();
        sync();
        if (view_on)
            show_change();
    });
    close_button->signal_clicked().connect([this] { hide(); });
    signal_delete_event().connect([this](GdkEventAny *) -> bool {
        hide(); // kept for the next opening
        return true;
    });

    sync();
    show_all();
}

void Settings3DWindow::sync()
{
    syncing = true;
    apply_depth.set_active(options.depth);
    apply_smooth.set_active(options.smooth);
    apply_aa.set_active(options.antialias);
    for (int l = 0; l < layer3d::kLayers; l++)
        depth[l]->set_value(options.layerDepth[l]);
    solid_tiles->set_value(options.solidTiles);
    roundness->set_value(options.roundness);
    tiles.set_active(options.tiles);
    sensitivity();
    syncing = false;
}

void Settings3DWindow::sensitivity()
{
    for (int l = 0; l < layer3d::kLayers; l++)
    {
        depth_label[l]->set_sensitive(options.depth);
        depth[l]->set_sensitive(options.depth);
    }
    tiles.set_sensitive(options.depth);
    solid_label->set_sensitive(options.depth && options.tiles);
    solid_tiles->set_sensitive(options.depth && options.tiles);
    roundness_label->set_sensitive(options.smooth);
    roundness->set_sensitive(options.smooth);
}

void Settings3DWindow::changed()
{
    if (syncing)
        return;
    for (int l = 0; l < layer3d::kLayers; l++)
        options.layerDepth[l] = (int)depth[l]->get_value();
    options.solidTiles = (int)solid_tiles->get_value();
    options.roundness = (int)roundness->get_value();
    options.tiles = tiles.get_active();
    sensitivity();
    if (view_on)
        show_change();
}

void sync_settings_window()
{
    if (settings_window)
        settings_window->sync();
}

} // namespace

void S9xOpen3DSettings()
{
    if (!settings_window)
    {
        settings_window = std::make_unique<Settings3DWindow>();
        return;
    }
    settings_window->sync();
    settings_window->show_all();
    settings_window->present();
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
    if (!layer3d::Render(view, dst, GFX.RealPPL, w, h, par, aspect, options))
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
