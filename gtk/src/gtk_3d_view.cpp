/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "gtk_3d_view.h"
#include "gtk_control.h"
#include "gtk_display.h"
#include "gtk_s9x.h"

#include "snes9x.h"
#include "memmap.h"
#include "display.h"
#include "fscompat.h"
#include "gfx.h"
#include "ppu.h"
#include "widescreen.h"
#include "common/video/layer_3d.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>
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
// Tile Painter: a press that hasn't moved past 3 pixels paints when let go.
int press_button = 0;
double press_x = 0.0, press_y = 0.0;
bool press_still = false;
sigc::connection animation;   // paused, redraws while layer3d::Animating

void sync_settings_window(); // the Settings window, if open, follows the switches

// Running, the next frame shows a change; paused, the frame is presented again now.
void show_change()
{
    if (top_level && top_level->config->rom_loaded && top_level->is_paused() &&
        top_level->last_width > 0 && top_level->last_height > 0)
        S9xDeinitUpdate(top_level->last_width, top_level->last_height);
}

// The 3D frame: twice the picture's own size, so it fills the same frame on screen.
void frame_size(int *w, int *h)
{
    *w = (SNES_WIDTH + 2 * S9xWidescreenColumns()) * 2;
    *h = (gui_config->overscan ? SNES_HEIGHT_EXTENDED : SNES_HEIGHT) * 2;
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

// Lean with Controller Tilt: the first pad with an accelerometer.
void feed_tilt()
{
    float x = 0.0f, y = 0.0f;
    const bool have = S9xTiltMotion(&x, &y);
    layer3d::SetTilt(x, y, have);
}

bool animation_tick()
{
    if (!view_on || !layer3d::Animating(options))
        return false;   // stopped; keep_animating starts it again
    if (options.leanTilt)
        feed_tilt();
    show_change();
    return true;
}

// Paused, the picture still moves while Turntable, Sway or a lean is on, or easing back.
void keep_animating()
{
    if (view_on && !animation.connected() && layer3d::Animating(options))
        animation = Glib::signal_timeout().connect(sigc::ptr_fun(&animation_tick), 33);
}

bool &switch_ref(int which)
{
    switch (which)
    {
    case S9X_3D_SHADOWS:     return options.shadows;
    case S9X_3D_GAME_LIGHTS: return options.gameLights;
    case S9X_3D_OCCLUSION:   return options.occlusion;
    case S9X_3D_DIORAMA:     return options.diorama;
    case S9X_3D_TILT_SHIFT:  return options.tiltShift;
    case S9X_3D_HAZE:        return options.haze;
    case S9X_3D_TURNTABLE:   return options.turntable;
    case S9X_3D_LEAN_MOUSE:  return options.leanMouse;
    case S9X_3D_SWAY:        return options.sway;
    case S9X_3D_LEAN_SCROLL: return options.leanScroll;
    case S9X_3D_LEAN_TILT:   return options.leanTilt;
    case S9X_3D_MODE7_FLOOR: return options.mode7Floor;
    case S9X_3D_ROUND_EDGES: return options.roundEdges;
    default:                 return options.painter;
    }
}

// After a switch or amount changed: the Settings window follows, and the change is drawn.
void switched()
{
    sync_settings_window();
    if (view_on)
        show_change();
    keep_animating();   // after the drawing: the stack may be easing to its new place
}

// Every amount Defaults puts back, from `from` into `to`; the switches stay as they are.
void copy_amounts(layer3d::Options &to, const layer3d::Options &from)
{
    to.tiles = from.tiles;
    std::copy(from.layerDepth, from.layerDepth + layer3d::kLayers, to.layerDepth);
    std::copy(from.layerPosition, from.layerPosition + layer3d::kLayers, to.layerPosition);
    to.solidTiles = from.solidTiles;
    to.roundness = from.roundness;
    to.edgeRadius = from.edgeRadius;
    to.shape = from.shape;
    to.lightDirection = from.lightDirection;
    to.lightHeight = from.lightHeight;
    std::copy(from.layerShadow, from.layerShadow + layer3d::kLayers, to.layerShadow);
    to.shadowTilt = from.shadowTilt;
    to.blur = from.blur;
    to.hazeAmount = from.hazeAmount;
    to.eyeDistance = from.eyeDistance;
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
        press_still = false;
        animation.disconnect();
        layer3d::SetPointer(0.0f, 0.0f, false);
    }
    view_on = on;
    S9xSetInfoString(on ? _("3D View: drag turns, right-drag moves, wheel zooms, Ctrl+wheel spreads, double-click resets.")
                        : _("3D View off."));
    keep_animating();
    show_change();
    sync_settings_window();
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
    switched();
}

bool S9x3DViewSmooth()
{
    return options.smooth;
}

void S9xSet3DViewSmooth(bool on)
{
    options.smooth = on;
    switched();
}

bool S9x3DViewAntiAlias()
{
    return options.antialias;
}

void S9xSet3DViewAntiAlias(bool on)
{
    options.antialias = on;
    switched();
}

bool S9x3DViewSwitch(int which)
{
    return switch_ref(which);
}

void S9xSet3DViewSwitch(int which, bool on)
{
    switch_ref(which) = on;
    if (which == S9X_3D_LEAN_TILT && on)
        feed_tilt();   // its rest position taken now
    switched();
}

int S9x3DViewShape()
{
    return options.shape;
}

void S9xSet3DViewShape(int shape)
{
    options.shape = std::clamp(shape, 0, layer3d::kShapeCount - 1);
    switched();
}

int S9x3DViewStereo()
{
    return options.stereo;
}

void S9xSet3DViewStereo(int mode)
{
    options.stereo = std::clamp(mode, 0, layer3d::kStereoCount - 1);
    switched();
}

void S9xClear3DPaint()
{
    layer3d::ClearPaint();
    S9xSetInfoString(_("3D Display: painted tiles cleared."));
    if (view_on)
        show_change();
}

layer3d::Options &S9x3DOptions()
{
    return options;
}

namespace
{

// Save Turntable GIF... and Export 3D Model...: a file chosen with the game paused, then written
// from the frame on screen. The emulation runs on this thread, so never alongside Render.
void save_3d_file(bool model)
{
    if (!view_on || !top_level || !top_level->config->rom_loaded)
        return;

    top_level->pause_from_focus_change();
    Gtk::FileChooserDialog dialog(*top_level->window.get(),
                                  model ? _("Export 3D Model") : _("Save Turntable GIF"),
                                  Gtk::FILE_CHOOSER_ACTION_SAVE);
    dialog.add_button(Gtk::StockID("gtk-cancel"), Gtk::RESPONSE_CANCEL);
    dialog.add_button(Gtk::StockID("gtk-save"), Gtk::RESPONSE_ACCEPT);
    dialog.set_do_overwrite_confirmation(true);

    auto make_filter = [](const char *name, const char *lower, const char *upper) {
        auto filter = Gtk::FileFilter::create();
        filter->set_name(name);
        filter->add_pattern(lower);
        filter->add_pattern(upper);
        return filter;
    };
    auto obj_filter = make_filter(_("Wavefront OBJ (*.obj)"), "*.obj", "*.OBJ");
    auto stl_filter = make_filter(_("STL (*.stl)"), "*.stl", "*.STL");
    if (model)
    {
        dialog.add_filter(obj_filter);
        dialog.add_filter(stl_filter);
    }
    else
        dialog.add_filter(make_filter(_("GIF Images (*.gif)"), "*.gif", "*.GIF"));

    const std::string rom = S9xBasenameNoExt(Memory.ROMFilename);
    dialog.set_current_folder(S9xGetDirectory(SCREENSHOT_DIR));
    dialog.set_current_name(rom + (model ? "-3d.obj" : "-turntable.gif"));

    const int result = dialog.run();
    dialog.hide();
    if (result == Gtk::RESPONSE_ACCEPT)
    {
        std::string path = dialog.get_filename();
        std::string ext = path.size() >= 4 ? path.substr(path.size() - 4) : "";
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        // Typed without an extension: the chosen filter's.
        if (model && ext != ".obj" && ext != ".stl")
            path += dialog.get_filter() == stl_filter ? ".stl" : ".obj";
        else if (!model && ext != ".gif")
            path += ".gif";

        int w, h;
        float par, aspect;
        frame_size(&w, &h);
        shape_3d(w, h, &par, &aspect);
        const bool ok = model ? layer3d::ExportModel(path.c_str(), options, aspect)
                              : layer3d::SaveTurntable(path.c_str(), view, options, aspect);
        if (ok)
            S9xSetInfoString(model ? _("3D model exported.") : _("Turntable GIF saved."));
        else
        {
            Gtk::MessageDialog msg(*top_level->window.get(),
                                   model ? _("The 3D model could not be written.") : _("The turntable GIF could not be written."),
                                   false, Gtk::MESSAGE_ERROR, Gtk::BUTTONS_CLOSE, true);
            msg.set_title(_("3D Display"));
            msg.run();
        }
    }
    top_level->unpause_from_focus_change();
    show_change();
}

} // namespace

void S9xSave3DTurntable()
{
    save_3d_file(false);
}

void S9xExport3DModel()
{
    save_3d_file(true);
}

namespace
{

// A Settings slider with its number beside it, typed into too (applied as typed); right-click the
// slider for a menu putting just it back to its default. set_sensitive greys both.
class Amount : public Gtk::Box
{
  public:
    Amount(int low, int high, int fallback, const std::string &suffix, bool sign);
    double get_value() const { return adjustment->get_value(); }
    void set_value(double value) { adjustment->set_value(value); }
    auto signal_value_changed() { return scale.signal_value_changed(); }

  private:
    std::string text(int value) const; // "+" before a nearer position, then the unit
    const int fallback;
    const std::string suffix;
    const bool sign;
    bool typing = false, formatting = false;
    Glib::RefPtr<Gtk::Adjustment> adjustment;
    Gtk::Scale scale;
    Gtk::SpinButton number;
    Gtk::Menu menu;
    Gtk::MenuItem reset;
};

Amount::Amount(int low, int high, int fallback, const std::string &suffix, bool sign)
    : Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6),
      fallback(fallback),
      suffix(suffix),
      sign(sign),
      adjustment(Gtk::Adjustment::create(low, low, high, 1.0, 4.0, 0.0)),
      scale(adjustment),
      number(adjustment),
      reset(std::string(_("Reset to Default")) + " (" + text(fallback) + ")")
{
    scale.set_draw_value(false);
    scale.set_digits(0);
    scale.set_size_request(200, -1);
    scale.set_hexpand(true);
    number.set_width_chars(5);
    number.set_alignment(0.5f);
    pack_start(scale, Gtk::PACK_EXPAND_WIDGET);
    pack_start(number, Gtk::PACK_SHRINK);

    // Typed: applied at once, the text left as typed until Enter or leaving the box.
    number.signal_changed().connect([this] {
        const std::string typed = number.get_text();
        char *end;
        const long value = std::strtol(typed.c_str(), &end, 10);
        if (formatting || end == typed.c_str())
            return;
        typing = true;
        adjustment->set_value(value); // clamped to the range
        typing = false;
    });
    number.signal_input().connect([this](double *value) -> int {
        const std::string typed = number.get_text();
        char *end;
        const long parsed = std::strtol(typed.c_str(), &end, 10);
        if (end == typed.c_str())
            return GTK_INPUT_ERROR;
        *value = (double)parsed;
        return 1;
    }, false);
    number.signal_output().connect([this]() -> bool {
        if (!typing)
        {
            formatting = true;
            number.set_text(text((int)adjustment->get_value()));
            formatting = false;
        }
        return true;
    }, false);

    reset.signal_activate().connect([this] { adjustment->set_value(this->fallback); });
    menu.append(reset);
    menu.show_all();
    scale.signal_button_press_event().connect([this](GdkEventButton *event) -> bool {
        if (event->type != GDK_BUTTON_PRESS || event->button != 3)
            return false;
        reset.set_sensitive((int)adjustment->get_value() != this->fallback);
        menu.popup_at_pointer((GdkEvent *)event);
        return true;
    }, false);
}

std::string Amount::text(int value) const
{
    return (sign && value > 0 ? "+" : "") + std::to_string(value) + suffix;
}

// Video -> 3D Display -> Settings... (win32's IDD_3D_SETTINGS): the amounts the switches use and
// the switches themselves, each change shown at once.
class Settings3DWindow : public Gtk::Window
{
  public:
    Settings3DWindow();
    void sync(); // the controls as the options stand

  private:
    Amount *slider(int low, int high, int fallback, const char *suffix, bool sign = false);
    void changed();

    void sensitivity(); // a switched-off feature's amounts greyed
    // Profile: saved settings in the Profiles folder (layer3d::kProfileFile), as the tile viewers
    // keep their layer stacks. Picking a name loads it; typing one names the next Save.
    std::string profile_name();
    void fill_profiles(const std::string &keep);
    void load_profile(const std::string &name);
    void save_profile();
    void delete_profile();
    int message(const Glib::ustring &text, Gtk::MessageType type, Gtk::ButtonsType buttons);

    Gtk::CheckButton enable_view, apply_depth, apply_smooth, apply_round, apply_aa, tiles, apply_shadows, apply_tilt,
        apply_haze;
    Gtk::ComboBoxText profile{ true };
    Gtk::Button profile_save, profile_load, profile_delete;
    bool filling = false;
    Gtk::Box *body = nullptr;               // all but Enable, greyed with 3D off as in the menu
    Gtk::Button *defaults_button = nullptr;
    Gtk::ComboBoxText shape, stereo;
    Amount *depth[layer3d::kLayers] = {};
    Amount *position[layer3d::kLayers] = {};   // each layer nearer (+) or farther (-)
    Amount *solid_tiles = nullptr, *roundness = nullptr, *edge_radius = nullptr;
    Gtk::Label *edge_label = nullptr;
    static const int kCasters = layer3d::kLayers - 1; // BG1-4 and the sprites; the backdrop casts none
    Amount *light_direction = nullptr, *light_height = nullptr, *shadow_tilt = nullptr;
    Amount *shadow[kCasters] = {};
    Amount *blur = nullptr, *haze = nullptr, *eye_distance = nullptr;
    Gtk::Label *depth_label[layer3d::kLayers] = {}, *solid_label = nullptr, *roundness_label = nullptr, *shape_label = nullptr;
    Gtk::Label *direction_label = nullptr, *height_label = nullptr, *tilt_label = nullptr;
    Gtk::Label *shadow_label[kCasters] = {};
    Gtk::Label *blur_label = nullptr, *haze_label = nullptr, *eye_label = nullptr;
    bool syncing = false;
};

std::unique_ptr<Settings3DWindow> settings_window;

Amount *Settings3DWindow::slider(int low, int high, int fallback, const char *suffix, bool sign)
{
    auto amount = Gtk::manage(new Amount(low, high, fallback, suffix, sign));
    amount->signal_value_changed().connect([this] { changed(); });
    return amount;
}

Settings3DWindow::Settings3DWindow()
    : enable_view(_("E_nable 3D Display"), true),
      apply_depth(_("Apply _Depth"), true),
      apply_smooth(_("Apply _Smoothing"), true),
      apply_round(_("Apply Round Sharp Ed_ges"), true),
      apply_aa(_("Apply _AntiAliasing"), true),
      tiles(_("Depth by tile and sprite")),
      apply_shadows(_("Apply Shado_ws"), true),
      apply_tilt(_("Apply Tilt-Shi_ft"), true),
      apply_haze(_("Apply Ha_ze"), true),
      profile_save(_("Save")),
      profile_load(_("Load")),
      profile_delete(_("Delete"))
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
    auto add_row = [](Gtk::Grid *grid, int row, Gtk::Label *label, Gtk::Widget &control) {
        grid->attach(*label, 0, row, 1, 1);
        grid->attach(control, 1, row, 1, 1);
    };
    const char *const degrees = "\xC2\xB0";
    const layer3d::Options standard; // each slider's default, for its right-click menu

    body = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 12));
    auto left = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 12));
    auto right = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 12));
    body->pack_start(*left, Gtk::PACK_SHRINK);
    body->pack_start(*right, Gtk::PACK_SHRINK);

    // The switch, each layer's thickness and place in the stack, how much further solid tiles
    // stand out, the shape.
    auto depth_frame = Gtk::manage(new Gtk::Frame(_("Layers")));
    auto depth_grid = new_grid();
    depth_grid->attach(apply_depth, 0, 0, 1, 1);
    depth_grid->attach(*Gtk::manage(new Gtk::Label(_("Thickness"))), 1, 0, 1, 1);
    depth_grid->attach(*Gtk::manage(new Gtk::Label(_("Position (+ nearer)"))), 2, 0, 1, 1);
    const char *const names[layer3d::kLayers] = { _("BG1:"), _("BG2:"), _("BG3:"), _("BG4:"), _("Sprites:"), _("Backdrop:") };
    for (int l = 0; l < layer3d::kLayers; l++)
    {
        depth[l] = slider(layer3d::kLayerDepthMin, layer3d::kLayerDepthMax, standard.layerDepth[l], "");
        depth_label[l] = row_label(names[l]);
        add_row(depth_grid, l + 1, depth_label[l], *depth[l]);
        position[l] = slider(layer3d::kLayerPositionMin, layer3d::kLayerPositionMax, standard.layerPosition[l], "", true);
        depth_grid->attach(*position[l], 2, l + 1, 1, 1);
    }
    solid_tiles = slider(layer3d::kSolidTilesMin, layer3d::kSolidTilesMax, standard.solidTiles, "%");
    solid_label = row_label(_("Solid tiles:"));
    depth_grid->attach(tiles, 0, layer3d::kLayers + 1, 2, 1);
    add_row(depth_grid, layer3d::kLayers + 2, solid_label, *solid_tiles);
    shape.append(_("Slabs"));
    shape.append(_("Clay"));
    shape.append(_("Voxels"));
    shape_label = row_label(_("Shape:"));
    add_row(depth_grid, layer3d::kLayers + 3, shape_label, shape);
    depth_frame->add(*depth_grid);
    left->pack_start(*depth_frame, Gtk::PACK_SHRINK);

    auto smooth_frame = Gtk::manage(new Gtk::Frame(_("Smoothing")));
    auto smooth_grid = new_grid();
    smooth_grid->attach(apply_smooth, 0, 0, 2, 1);
    roundness = slider(layer3d::kRoundnessMin, layer3d::kRoundnessMax, standard.roundness, "");
    roundness_label = row_label(_("Roundness:"));
    add_row(smooth_grid, 1, roundness_label, *roundness);
    smooth_grid->attach(apply_round, 0, 2, 2, 1);
    edge_radius = slider(layer3d::kEdgeRadiusMin, layer3d::kEdgeRadiusMax, standard.edgeRadius, "");
    edge_label = row_label(_("Edge radius:"));
    add_row(smooth_grid, 3, edge_label, *edge_radius);
    smooth_frame->add(*smooth_grid);
    left->pack_start(*smooth_frame, Gtk::PACK_SHRINK);
    left->pack_start(apply_aa, Gtk::PACK_SHRINK);

    auto profile_frame = Gtk::manage(new Gtk::Frame(_("Profile")));
    auto profile_box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 6));
    profile_box->set_border_width(12);
    profile.get_entry()->set_max_length(120);
    profile_box->pack_start(profile, Gtk::PACK_SHRINK);
    auto profile_buttons = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
    profile_buttons->pack_start(profile_save, Gtk::PACK_SHRINK);
    profile_buttons->pack_start(profile_load, Gtk::PACK_SHRINK);
    profile_buttons->pack_start(profile_delete, Gtk::PACK_SHRINK);
    profile_box->pack_start(*profile_buttons, Gtk::PACK_SHRINK);
    profile_frame->add(*profile_box);
    left->pack_start(*profile_frame, Gtk::PACK_SHRINK);

    // Where the light comes from, for the shadows.
    auto light_frame = Gtk::manage(new Gtk::Frame(_("Lighting")));
    auto light_grid = new_grid();
    light_grid->attach(apply_shadows, 0, 0, 2, 1);
    light_direction = slider(layer3d::kLightDirectionMin, layer3d::kLightDirectionMax, standard.lightDirection, degrees);
    direction_label = row_label(_("Light direction:"));
    add_row(light_grid, 1, direction_label, *light_direction);
    light_height = slider(layer3d::kLightHeightMin, layer3d::kLightHeightMax, standard.lightHeight, degrees);
    height_label = row_label(_("Light height:"));
    add_row(light_grid, 2, height_label, *light_height);
    shadow_tilt = slider(layer3d::kShadowTiltMin, layer3d::kShadowTiltMax, standard.shadowTilt, degrees);
    tilt_label = row_label(_("Shadow tilt:"));
    add_row(light_grid, 3, tilt_label, *shadow_tilt);
    // How dark each layer's shadow is (0: it casts none).
    const char *const casters[kCasters] = { _("BG1 shadow:"), _("BG2 shadow:"), _("BG3 shadow:"), _("BG4 shadow:"),
                                            _("Sprite shadow:") };
    for (int l = 0; l < kCasters; l++)
    {
        shadow[l] = slider(layer3d::kShadowStrengthMin, layer3d::kShadowStrengthMax, standard.layerShadow[l], "%");
        shadow_label[l] = row_label(casters[l]);
        add_row(light_grid, 4 + l, shadow_label[l], *shadow[l]);
    }
    light_frame->add(*light_grid);
    right->pack_start(*light_frame, Gtk::PACK_SHRINK);

    auto diorama_frame = Gtk::manage(new Gtk::Frame(_("Diorama")));
    auto diorama_grid = new_grid();
    diorama_grid->attach(apply_tilt, 0, 0, 2, 1);
    blur = slider(layer3d::kBlurMin, layer3d::kBlurMax, standard.blur, "");
    blur_label = row_label(_("Blur:"));
    add_row(diorama_grid, 1, blur_label, *blur);
    diorama_grid->attach(apply_haze, 0, 2, 2, 1);
    haze = slider(layer3d::kHazeAmountMin, layer3d::kHazeAmountMax, standard.hazeAmount, "%");
    haze_label = row_label(_("Haze:"));
    add_row(diorama_grid, 3, haze_label, *haze);
    diorama_frame->add(*diorama_grid);
    right->pack_start(*diorama_frame, Gtk::PACK_SHRINK);

    auto stereo_frame = Gtk::manage(new Gtk::Frame(_("Stereo 3D")));
    auto stereo_grid = new_grid();
    stereo.append(_("Off"));
    stereo.append(_("Red/Cyan Glasses"));
    stereo.append(_("Side by Side"));
    stereo.append(_("Cross-Eye"));
    auto stereo_label = row_label(_("Mode:"));
    add_row(stereo_grid, 0, stereo_label, stereo);
    eye_distance = slider(layer3d::kEyeDistanceMin, layer3d::kEyeDistanceMax, standard.eyeDistance, "");
    eye_label = row_label(_("Eye distance:"));
    add_row(stereo_grid, 1, eye_label, *eye_distance);
    stereo_frame->add(*stereo_grid);
    right->pack_start(*stereo_frame, Gtk::PACK_SHRINK);

    auto box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 12));
    box->pack_start(enable_view, Gtk::PACK_SHRINK);
    box->pack_start(*body, Gtk::PACK_SHRINK);
    auto buttons = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
    defaults_button = Gtk::manage(new Gtk::Button(_("D_efaults"), true));
    auto close_button = Gtk::manage(new Gtk::Button(_("_Close"), true));
    buttons->pack_start(*defaults_button, Gtk::PACK_SHRINK);
    buttons->pack_start(*Gtk::manage(new Gtk::Label(_("Right-click a slider to reset just that one."))), Gtk::PACK_SHRINK);
    buttons->pack_end(*close_button, Gtk::PACK_SHRINK);
    box->pack_start(*buttons, Gtk::PACK_SHRINK);
    add(*box);

    // Hover help, in the same words as win32's control_tips.cpp and Qt's dialog.
    auto tip = [](std::initializer_list<Gtk::Widget *> widgets, const char *text) {
        for (Gtk::Widget *w : widgets)
            if (w)
                w->set_tooltip_text(text);
    };
    tip({ &enable_view }, _("Show the game's layers as planes in 3D, as the menu's Enable does."));
    tip({ &apply_depth }, _("Give the layers thickness, so their pixels stand out from each plane."));
    for (int l = 0; l < layer3d::kLayers; l++) // the row's name stays plain: it serves both sliders
    {
        tip({ depth[l] }, _("How far this layer's pixels stand out, in pixels. 0: flat."));
        tip({ position[l] }, _("Move this layer nearer (+) or farther (-) in the stack. Planes are usually 40 apart."));
    }
    tip({ &tiles }, _("Solid tiles and bigger sprites stand out further than the rest of their layer."));
    tip({ solid_tiles, solid_label }, _("A solid tile's thickness (one with no see-through pixels), in percent of its layer's."));
    tip({ &shape, shape_label }, _("Slabs: flat steps. Clay: puffed up from the outline. Voxels: each pixel a small cube."));
    tip({ &apply_smooth }, _("Round the layers' outlines and straighten their pixel steps."));
    tip({ roundness, roundness_label }, _("How much Smoothing rounds the corners."));
    tip({ &apply_round }, _("Round off the sharp edge where each raised face meets its sides. Needs Apply Depth."));
    tip({ edge_radius, edge_label }, _("How far in from each edge the rounding reaches, in pixels."));
    tip({ &apply_aa }, _("Smooth the jagged edges between surfaces (FXAA)."));
    tip({ &profile }, _("Saved 3D settings, for any game. Type a name and Save, or pick one to load it."));
    tip({ &profile_save }, _("Save the current settings under the typed name."));
    tip({ &profile_load }, _("Load the named profile."));
    tip({ &profile_delete }, _("Delete the named profile."));
    tip({ &apply_shadows }, _("Each layer casts a shadow on what lies behind it."));
    tip({ light_direction, direction_label }, _("Where the light comes from, in degrees clockwise from the top."));
    tip({ light_height, height_label }, _("How high the light is above the layers. Lower: longer shadows."));
    tip({ shadow_tilt, tilt_label }, _("0: shadows fall on the layers behind. 90: they lie on the ground from each shape's foot."));
    for (int l = 0; l < kCasters; l++)
        tip({ shadow[l], shadow_label[l] }, _("How dark this layer's shadow is. 0: none."));
    tip({ &apply_tilt }, _("Blur what is nearer or farther than the play layer, like a miniature photo."));
    tip({ blur, blur_label }, _("How strong the Tilt-Shift blur is."));
    tip({ &apply_haze }, _("Fade farther layers toward the backdrop's color."));
    tip({ haze, haze_label }, _("How strong the haze is."));
    tip({ &stereo, stereo_label }, _("A picture for each eye: red/cyan glasses, side by side (VR viewers, 3D TVs), or cross-eyed viewing."));
    tip({ eye_distance, eye_label }, _("How far apart the two eyes' views are. More: stronger depth."));
    tip({ defaults_button }, _("Reset the sliders, Shape and Depth by tile and sprite. The Apply switches and Stereo mode stay as they are."));

    tiles.signal_toggled().connect([this] { changed(); });
    shape.signal_changed().connect([this] { changed(); });
    // The switches are the menu's: flipping one here does what the menu item does.
    enable_view.signal_toggled().connect([this] {
        if (syncing)
            return;
        S9xSet3DView(enable_view.get_active());
        sync(); // the capture may not have started
    });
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
    apply_round.signal_toggled().connect([this] {
        if (!syncing)
            S9xSet3DViewSwitch(S9X_3D_ROUND_EDGES, apply_round.get_active());
    });
    apply_shadows.signal_toggled().connect([this] {
        if (!syncing)
            S9xSet3DViewSwitch(S9X_3D_SHADOWS, apply_shadows.get_active());
    });
    apply_tilt.signal_toggled().connect([this] {
        if (!syncing)
            S9xSet3DViewSwitch(S9X_3D_TILT_SHIFT, apply_tilt.get_active());
    });
    apply_haze.signal_toggled().connect([this] {
        if (!syncing)
            S9xSet3DViewSwitch(S9X_3D_HAZE, apply_haze.get_active());
    });
    stereo.signal_changed().connect([this] {
        if (!syncing && stereo.get_active_row_number() >= 0)
            S9xSet3DViewStereo(stereo.get_active_row_number());
    });
    profile.signal_changed().connect([this] {
        if (!filling && profile.get_active_row_number() >= 0)
            load_profile(profile.get_active_text().raw());
    });
    profile_save.signal_clicked().connect([this] { save_profile(); });
    profile_load.signal_clicked().connect([this] { load_profile(profile_name()); });
    profile_delete.signal_clicked().connect([this] { delete_profile(); });
    defaults_button->signal_clicked().connect([this] {
        copy_amounts(options, layer3d::Options());
        sync();
        if (view_on)
            show_change();
    });
    close_button->signal_clicked().connect([this] { hide(); });
    signal_delete_event().connect([this](GdkEventAny *) -> bool {
        hide(); // kept for the next opening
        return true;
    });
    fill_profiles("");
    sync();
    show_all();
}

void Settings3DWindow::sync()
{
    syncing = true;
    const layer3d::Options &shown = options;
    enable_view.set_active(view_on);
    apply_depth.set_active(options.depth);
    apply_smooth.set_active(options.smooth);
    apply_round.set_active(options.roundEdges);
    apply_aa.set_active(options.antialias);
    apply_shadows.set_active(options.shadows);
    apply_tilt.set_active(options.tiltShift);
    apply_haze.set_active(options.haze);
    stereo.set_active(std::clamp(options.stereo, 0, layer3d::kStereoCount - 1));
    for (int l = 0; l < layer3d::kLayers; l++)
    {
        depth[l]->set_value(shown.layerDepth[l]);
        position[l]->set_value(shown.layerPosition[l]);
    }
    solid_tiles->set_value(shown.solidTiles);
    roundness->set_value(shown.roundness);
    edge_radius->set_value(shown.edgeRadius);
    tiles.set_active(shown.tiles);
    shape.set_active(std::clamp(shown.shape, 0, layer3d::kShapeCount - 1));
    light_direction->set_value(shown.lightDirection);
    light_height->set_value(shown.lightHeight);
    shadow_tilt->set_value(shown.shadowTilt);
    for (int l = 0; l < kCasters; l++)
        shadow[l]->set_value(shown.layerShadow[l]);
    blur->set_value(shown.blur);
    haze->set_value(shown.hazeAmount);
    eye_distance->set_value(shown.eyeDistance);
    sensitivity();
    syncing = false;
}

void Settings3DWindow::sensitivity()
{
    body->set_sensitive(view_on);
    defaults_button->set_sensitive(view_on);
    for (int l = 0; l < layer3d::kLayers; l++)
    {
        depth_label[l]->set_sensitive(options.depth);
        depth[l]->set_sensitive(options.depth);
    }
    tiles.set_sensitive(options.depth);
    solid_label->set_sensitive(options.depth && tiles.get_active());
    solid_tiles->set_sensitive(options.depth && tiles.get_active());
    shape_label->set_sensitive(options.depth);
    shape.set_sensitive(options.depth);
    roundness_label->set_sensitive(options.smooth);
    roundness->set_sensitive(options.smooth);
    edge_label->set_sensitive(options.depth && options.roundEdges);   // edges only with depth
    edge_radius->set_sensitive(options.depth && options.roundEdges);
    for (Gtk::Widget *w : std::initializer_list<Gtk::Widget *>{ direction_label, light_direction, height_label, light_height,
                                                                tilt_label, shadow_tilt })
        w->set_sensitive(options.shadows);
    for (int l = 0; l < kCasters; l++)
    {
        shadow_label[l]->set_sensitive(options.shadows);
        shadow[l]->set_sensitive(options.shadows);
    }
    blur_label->set_sensitive(options.tiltShift);
    blur->set_sensitive(options.tiltShift);
    haze_label->set_sensitive(options.haze);
    haze->set_sensitive(options.haze);
    eye_label->set_sensitive(options.stereo != layer3d::kStereoOff);
    eye_distance->set_sensitive(options.stereo != layer3d::kStereoOff);
}

void Settings3DWindow::changed()
{
    if (syncing)
        return;
    layer3d::Options &edited = options;
    for (int l = 0; l < layer3d::kLayers; l++)
    {
        edited.layerDepth[l] = (int)depth[l]->get_value();
        edited.layerPosition[l] = (int)position[l]->get_value();
    }
    edited.solidTiles = (int)solid_tiles->get_value();
    edited.roundness = (int)roundness->get_value();
    edited.edgeRadius = (int)edge_radius->get_value();
    edited.tiles = tiles.get_active();
    if (shape.get_active_row_number() >= 0)
        edited.shape = shape.get_active_row_number();
    edited.lightDirection = (int)light_direction->get_value();
    edited.lightHeight = (int)light_height->get_value();
    edited.shadowTilt = (int)shadow_tilt->get_value();
    for (int l = 0; l < kCasters; l++)
        edited.layerShadow[l] = (int)shadow[l]->get_value();
    edited.blur = (int)blur->get_value();
    edited.hazeAmount = (int)haze->get_value();
    edited.eyeDistance = (int)eye_distance->get_value();
    sensitivity();
    if (view_on)
        show_change();
    keep_animating();   // the stack eases to its new place
}

std::string Settings3DWindow::profile_name()
{
    return layer3d::ProfileName(profile.get_entry_text().raw());
}

void Settings3DWindow::fill_profiles(const std::string &keep)
{
    filling = true;
    profile.remove_all();
    for (const std::string &name : layer3d::ProfileNames())
        profile.append(name);
    profile.get_entry()->set_text(keep);
    filling = false;
}

void Settings3DWindow::load_profile(const std::string &name)
{
    if (!layer3d::LoadProfile(name, options))
    {
        Gdk::Display::get_default()->beep();
        return;
    }
    switched();
}

void Settings3DWindow::save_profile()
{
    const std::string name = profile_name();
    if (name.empty())
    {
        message(_("Type a name for the profile first."), Gtk::MESSAGE_INFO, Gtk::BUTTONS_OK);
        return;
    }
    if (!layer3d::SaveProfile(name, options))
    {
        message(_("Could not write the profile to the Profiles folder."), Gtk::MESSAGE_ERROR, Gtk::BUTTONS_OK);
        return;
    }
    fill_profiles(name);
}

void Settings3DWindow::delete_profile()
{
    const std::string name = profile_name();
    const std::vector<std::string> names = layer3d::ProfileNames();
    if (std::find(names.begin(), names.end(), name) == names.end())
    {
        Gdk::Display::get_default()->beep();
        return;
    }
    Glib::ustring question = _("Delete the profile \"%s\"?");
    const auto at = question.find("%s");
    if (at != Glib::ustring::npos)
        question.replace(at, 2, Glib::ustring(name));
    if (message(question, Gtk::MESSAGE_QUESTION, Gtk::BUTTONS_YES_NO) != Gtk::RESPONSE_YES)
        return;
    if (!layer3d::DeleteProfile(name))
    {
        message(_("Could not write the profile to the Profiles folder."), Gtk::MESSAGE_ERROR, Gtk::BUTTONS_OK);
        return;
    }
    fill_profiles("");
}

// A modal message over the window, titled like win32's.
int Settings3DWindow::message(const Glib::ustring &text, Gtk::MessageType type, Gtk::ButtonsType buttons)
{
    Gtk::MessageDialog dialog(*this, text, false, type, buttons, true);
    dialog.set_title(_("3D Display Settings"));
    return dialog.run();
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

    int w, h;
    frame_size(&w, &h);
    uint16 *dst = &buffer[GFX.RealPPL * 32];
    float par, aspect;
    shape_3d(w, h, &par, &aspect);
    if (options.leanTilt)
        feed_tilt();
    keep_animating();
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
        if (!options.painter)   // painting, a quick second click paints again
        {
            drag = 0;
            S9xReset3DView();
        }
    }
    else if (event->type == GDK_BUTTON_PRESS && event->button >= 1 && event->button <= 3)
    {
        drag = event->button == 1 ? 1 : 2;
        last_x = press_x = event->x;
        last_y = press_y = event->y;
        press_button = event->button;
        press_still = options.painter;
    }
    else if (event->type == GDK_BUTTON_RELEASE)
    {
        const int w = top_level->drawing_area->get_allocated_width();
        const int h = top_level->drawing_area->get_allocated_height();
        if (press_still && options.painter && (int)event->button == press_button && w > 0 && h > 0)
        {
            const int step = press_button == 1 ? 1 : press_button == 3 ? -1 : 0;
            if (layer3d::Paint((float)(press_x / w), (float)(press_y / h), step))
                show_change();
        }
        press_still = false;
        press_button = 0;
        drag = 0;
    }
    return true;
}

bool S9x3DViewMotion(GdkEventMotion *event)
{
    if (!view_on)
        return false;
    if (!top_level->config->pointer_is_visible)
        top_level->show_mouse_cursor();
    top_level->config->pointer_timestamp = g_get_monotonic_time();

    const int aw = top_level->drawing_area->get_allocated_width();
    const int ah = top_level->drawing_area->get_allocated_height();
    if (aw > 0 && ah > 0)
        layer3d::SetPointer((float)(event->x / aw), (float)(event->y / ah), true);
    keep_animating();
    if (!drag)
    {
        if (options.painter || options.leanMouse)   // the highlight or the lean follows
            show_change();
        return true;
    }
    if (press_still)
    {
        if (std::fabs(event->x - press_x) <= 3.0 && std::fabs(event->y - press_y) <= 3.0)
            return true;   // still a click
        press_still = false;   // a drag after all, from where it began
    }

    const int dx = (int)(event->x - last_x), dy = (int)(event->y - last_y);
    if (!dx && !dy)
        return true;
    last_x += dx;   // the fraction carries over
    last_y += dy;
    if (drag == 1)
        layer3d::Rotate(view, dx, dy);
    else
        layer3d::Pan(view, dx, dy, aw, ah);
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

bool S9x3DViewLeave(GdkEventCrossing *)
{
    if (!view_on)
        return false;
    layer3d::SetPointer(0.0f, 0.0f, false);
    keep_animating();   // a lean toward the pointer eases back
    if (options.painter || options.leanMouse)
        show_change();
    return false;
}
