/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "gtk_compat.h"
#include "gtk_preferences.h"
#include "gtk_barcode_battler.h"
#include "common/video/gb_camera_v4l2.hpp"
#include "gtk_config.h"
#include "gtk_control.h"
#include "gtk_sound.h"
#include "gtk_display.h"
#include "gtk_binding.h"
#include "fmt/format.h"
#include "snes9x.h"
#include "gfx.h"
#include "sgb/sgb.h"
#include "padpicture.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#define SAME_AS_GAME gettext("Same location as current game")
// Profiles are not per game: an empty Profiles folder is one in the config folder.
#define IN_CONFIG_FOLDER gettext("In the config folder")

static Snes9xPreferences *preferences = nullptr;

// ------------------------------------------------------------ Emulation page extras

// The fast-forward slider's stops, in percent of normal speed; 0 = unlimited.
static const int kFFSpeedStops[] = { 150, 200, 250, 300, 400, 500, 600, 800, 1000, 0 };
static const int kFFSpeedLast = (int)(sizeof(kFFSpeedStops) / sizeof(kFFSpeedStops[0])) - 1;

static int ff_speed_to_stop(int speed)
{
    if (!speed)
        return kFFSpeedLast;
    int best = 0;
    for (int i = 1; i < kFFSpeedLast; i++)
        if (std::abs(kFFSpeedStops[i] - speed) < std::abs(kFFSpeedStops[best] - speed))
            best = i;
    return best;
}

static std::string ff_speed_text(int stop)
{
    const int speed = kFFSpeedStops[std::clamp(stop, 0, kFFSpeedLast)];
    if (!speed)
        return _("Unlimited");
    if (speed % 100)
        return fmt::format("{}.{}x", speed / 100, speed % 100 / 10);
    return fmt::format("{}x", speed / 100);
}

// A row: its label, then the control(s).
static Gtk::Box *setting_row(Gtk::Box *parent, const Glib::ustring &label)
{
    auto row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 10));
    row->pack_start(*Gtk::manage(new Gtk::Label(label)), Gtk::PACK_SHRINK);
    parent->pack_start(*row, Gtk::PACK_SHRINK);
    return row;
}

// A titled group, as the page's others: a frame with a bold label and an indented box.
static Gtk::Box *setting_frame(Gtk::Box *page, const Glib::ustring &title)
{
    auto frame = Gtk::manage(new Gtk::Frame());
    frame->set_shadow_type(Gtk::SHADOW_NONE);
    frame->set_border_width(5);
    auto label = Gtk::manage(new Gtk::Label());
    label->set_markup("<b>" + Glib::Markup::escape_text(title) + "</b>");
    frame->set_label_widget(*label);
    auto box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 5));
    box->set_border_width(5);
    box->set_margin_start(12);
    frame->add(*box);
    page->pack_start(*frame, Gtk::PACK_SHRINK);
    return box;
}

static Gtk::Scale *setting_slider(double low, double high, double step)
{
    auto scale = Gtk::manage(new Gtk::Scale(Gtk::ORIENTATION_HORIZONTAL));
    scale->set_range(low, high);
    scale->set_increments(step, step);
    scale->set_digits(0);
    scale->set_draw_value(false);
    scale->set_size_request(200, -1);
    return scale;
}

// Toggle backdrop's list: row 0 is Game's Own (pinned, its tick greyed), then the user's order.
struct BackdropColumns : Gtk::TreeModelColumnRecord
{
    Gtk::TreeModelColumn<bool> on;
    Gtk::TreeModelColumn<bool> movable;
    Gtk::TreeModelColumn<Glib::RefPtr<Gdk::Pixbuf>> swatch;
    Gtk::TreeModelColumn<Glib::ustring> name;
    Gtk::TreeModelColumn<int> step;
    BackdropColumns()
    {
        add(on);
        add(movable);
        add(swatch);
        add(name);
        add(step);
    }
};

static BackdropColumns &backdrop_columns()
{
    static BackdropColumns columns;
    return columns;
}

// A backdrop step's chip, as win32's: a black outline round the swatch. Game's Own is
// "none" (white, red slash), the checker is the transparency grid in the PPU's two greys.
static Glib::RefPtr<Gdk::Pixbuf> backdrop_swatch(int step)
{
    const int w = 20, h = 14;
    auto surface = Cairo::ImageSurface::create(Cairo::FORMAT_RGB24, w, h);
    auto cr = Cairo::Context::create(surface);
    cr->set_source_rgb(0, 0, 0);
    cr->paint();
    const int x0 = 1, y0 = 1, iw = w - 2, ih = h - 2;
    if (step == 0)
    {
        cr->set_source_rgb(1, 1, 1);
        cr->rectangle(x0, y0, iw, ih);
        cr->fill();
        const double line = std::max(1, iw / 8);
        cr->set_source_rgb(230 / 255.0, 0, 0);
        cr->set_line_width(line);
        cr->move_to(x0 + line, y0 + ih - line);
        cr->line_to(x0 + iw - line, y0 + line);
        cr->stroke();
    }
    else if (step == S9X_BACKDROP_STEPS - 1)
    {
        const int cell = std::max(2, ih / 4);
        for (int y = 0; y < ih; y += cell)
            for (int x = 0; x < iw; x += cell)
            {
                const bool odd = ((x / cell + y / cell) & 1) != 0;
                const double grey = odd ? 198 / 255.0 : 1.0;
                cr->set_source_rgb(grey, grey, grey);
                cr->rectangle(x0 + x, y0 + y, std::min(cell, iw - x), std::min(cell, ih - y));
                cr->fill();
            }
    }
    else
    {
        // The RGB565 colours S9xSetBackdropStep forces: magenta, green, cyan.
        static const double colours[3][3] = { { 1, 0, 1 }, { 0, 1, 0 }, { 0, 1, 1 } };
        const double *c = colours[(step - 1) % 3];
        cr->set_source_rgb(c[0], c[1], c[2]);
        cr->rectangle(x0, y0, iw, ih);
        cr->fill();
    }
    return Gdk::Pixbuf::create(surface, 0, 0, w, h);
}

static void fill_backdrop_cycle(Glib::RefPtr<Gtk::ListStore> &store, const S9xBackdropCycle &cycle)
{
    const char *names[S9X_BACKDROP_STEPS] = { _("Game's Own"), _("Magenta"), _("Green"), _("Cyan"), _("Checkerboard") };
    const BackdropColumns &columns = backdrop_columns();
    store->clear();
    for (int i = 0; i < S9X_BACKDROP_STEPS; i++)
    {
        auto row = *store->append();
        row[columns.on] = i == 0 || cycle.on[i];
        row[columns.movable] = i != 0;
        row[columns.swatch] = backdrop_swatch(cycle.step[i]);
        row[columns.name] = names[cycle.step[i]];
        row[columns.step] = cycle.step[i];
    }
}

static S9xBackdropCycle backdrop_cycle_from(const Glib::RefPtr<Gtk::ListStore> &store)
{
    const BackdropColumns &columns = backdrop_columns();
    S9xBackdropCycle cycle = S9xDefaultBackdropCycle();
    int i = 0;
    for (auto iter = store->children().begin(); iter && i < S9X_BACKDROP_STEPS; ++iter, i++)
    {
        const int step = (*iter)[columns.step];
        const bool on = (*iter)[columns.on];
        cycle.step[i] = step;
        cycle.on[i] = i == 0 || on;
    }
    return cycle;
}


// data/pads/pad_*.png, embedded by sourcify (CMakeLists.txt).
extern unsigned char pad_usa[], pad_eur[], pad_sfc[], pad_pachinko[];
extern int pad_usa_size, pad_eur_size, pad_sfc_size, pad_pachinko_size;

// b_links' joypad entries as pad picture buttons: the main twelve, then turbo and sticky A-R.
static const int kLinkButtons[NUM_JOYPAD_LINKS] = {
    PADPIC_UP, PADPIC_DOWN, PADPIC_LEFT, PADPIC_RIGHT, PADPIC_START, PADPIC_SELECT,
    PADPIC_A, PADPIC_B, PADPIC_X, PADPIC_Y, PADPIC_L, PADPIC_R,
    PADPIC_A, PADPIC_B, PADPIC_X, PADPIC_Y, PADPIC_L, PADPIC_R,
    PADPIC_A, PADPIC_B, PADPIC_X, PADPIC_Y, PADPIC_L, PADPIC_R
};
static const int kMainLinks = 12;
static const int kJoypadPage = 4;

// The Sunsoft Pachinko's row: its three entries as its picture's parts, and the labels they borrow.
static const int kPachinkoLinkButtons[NUM_PACHINKO_LINKS] = { PACHPIC_STRONGER, PACHPIC_WEAKER, PACHPIC_STOP };
static const char *const kPachinkoLabels[NUM_PACHINKO_LINKS] = { "label16", "label17", "label18" };

// As win32's Input Configuration: the picture at 0.7 of its size, less when narrower.
static const float kPadPictureScale = 0.7f;

static float pad_picture_scale(int width, int picture_width)
{
    return std::min(kPadPictureScale, (float)width / picture_width);
}

void snes9x_preferences_open(Snes9xWindow *window, int page)
{
    if (!preferences)
        preferences = new Snes9xPreferences(window->config);

    auto &config = preferences->config;

    window->pause_from_focus_change ();

    preferences->window->set_transient_for(*window->window.get());

    if (page >= 0)
        preferences->get_object<Gtk::Notebook>("preferences_notebook")->set_current_page(page);

    config->joysticks.set_mode(JOY_MODE_GLOBAL);
    preferences->show();
    window->unpause_from_focus_change();

    config->joysticks.set_mode(JOY_MODE_INDIVIDUAL);

    config->rebind_keys();
    window->update_accelerators();
}

gboolean poll_joystick(gpointer data)
{
    auto window = (Snes9xPreferences *)data;
    JoyEvent event;
    int focus;

    window->config->joysticks.poll_events();
    window->refresh_device_combo();
    for (auto &j : window->config->joysticks)
    {
        while (j.second->get_event(&event))
        {
            Binding binding(j.second->joynum,
                            event.parameter,
                            window->config->joystick_threshold);
            window->track_joystick(binding, event.state == JOY_PRESSED);

            if (event.state == JOY_PRESSED)
            {
                if ((focus = window->get_focused_binding()) >= 0)
                {
                    window->store_binding(b_links[focus].button_name,
                                          binding);

                    // Releases flushed here would leave buttons lit.
                    window->config->joysticks.flush_events();
                    window->held_joystick.clear();
                    window->update_pad_picture();
                    return true;
                }
            }
        }
    }

    window->update_pad_picture();
    return true;
}

Snes9xPreferences::Snes9xPreferences(Snes9xConfig *config)
    : GtkBuilderWindow("preferences_window")
{
    this->config = config;

    gtk_widget_realize(GTK_WIDGET(window->gobj()));
    connect_signals();

    for (int i = 0; b_links[i].button_name; i++)
    {
        const BindingLink &link = b_links[i];
        auto entry = get_object<Gtk::Entry>(link.button_name);
        entry->set_icon_from_icon_name("edit-clear", Gtk::ENTRY_ICON_SECONDARY);
        entry->set_icon_activatable(true, Gtk::ENTRY_ICON_SECONDARY);
        entry->signal_icon_release().connect([i, this](Gtk::EntryIconPosition pos, const GdkEventButton *) {
            clear_binding(b_links[i].button_name);
        });
    }

    #ifdef GDK_WINDOWING_X11
    if (config->allow_xrandr)
    {
        for (int i = 0; i < config->xrr_screen_resources->nmode; i++)
        {
            XRRModeInfo *m = &config->xrr_screen_resources->modes[i];
            unsigned long dotClock = m->dotClock;
            if (m->modeFlags & RR_ClockDivideBy2)
                dotClock /= 2;
            if (m->modeFlags & RR_DoubleScan)
                dotClock /= 2;
            if (m->modeFlags & RR_DoubleClock)
                dotClock *= 2;

            auto str = fmt::format("{0:Ld}×{1:Ld} @ {2:.3Lf} Hz",
                                   m->width,
                                   m->height,
                                   (double)dotClock / m->hTotal / m->vTotal);

            combo_box_append("resolution_combo", str.c_str());
        }

        if (config->xrr_index > config->xrr_screen_resources->nmode)
            config->xrr_index = 0;
    }
    else
#endif
    {
        show_widget("resolution_box", false);
    }

#ifdef USE_HQ2X
    combo_box_append("scale_method_combo", "HQ2x");
    combo_box_append("scale_method_combo", "HQ3x");
    combo_box_append("scale_method_combo", "HQ4x");
#endif

#ifdef USE_XBRZ
    combo_box_append("scale_method_combo", "2xBRZ");
    combo_box_append("scale_method_combo", "3xBRZ");
    combo_box_append("scale_method_combo", "4xBRZ");
#endif

    for (const auto &driver : config->display_drivers)
    {
        std::string entry;
        if (driver == "opengl")
            entry = _("OpenGL – Use 3D graphics hardware");
        else if (driver == "xv")
            entry = _("XVideo – Use hardware video blitter");
        else if (driver == "vulkan")
            entry = _("Vulkan");
        else
            entry = _("None – Use software scaler");

        combo_box_append("hw_accel", entry.c_str());
    }

    for (auto &name : config->sound_drivers)
    {
        combo_box_append("sound_driver", name.c_str());
    }
}

void Snes9xPreferences::connect_signals()
{
    window->signal_key_press_event().connect(sigc::mem_fun(*this, &Snes9xPreferences::key_pressed), false);
    window->signal_key_release_event().connect(sigc::mem_fun(*this, &Snes9xPreferences::key_released), false);
    window->signal_focus_out_event().connect([&](GdkEventFocus *) {
        held_keys.clear();
        return false;
    });

    // The pad picture: a click on a button edits its binding, a right-click picks the pad.
    auto picture = get_object<Gtk::DrawingArea>("pad_picture");
    picture->add_events(Gdk::POINTER_MOTION_MASK | Gdk::BUTTON_PRESS_MASK | Gdk::LEAVE_NOTIFY_MASK);
    picture->signal_draw().connect(sigc::mem_fun(*this, &Snes9xPreferences::draw_pad_picture));
    picture->signal_motion_notify_event().connect([&](GdkEventMotion *event) {
        set_pad_picture_hover(pad_picture_button_at(event->x, event->y));
        return true;
    });
    picture->signal_leave_notify_event().connect([&](GdkEventCrossing *) {
        set_pad_picture_hover(0);
        return false;
    });
    picture->signal_button_press_event().connect([&](GdkEventButton *event) {
        if (event->type != GDK_BUTTON_PRESS)
            return false;
        if (event->button == 3)
        {
            if (pachinko_shown())
                return true;
            syncing_pad_style = true;
            pad_style_items[config->pad_picture_style]->set_active(true);
            syncing_pad_style = false;
            pad_style_menu.popup_at_pointer((GdkEvent *)event);
            return true;
        }
        if (event->button != 1)
            return false;
        const int button = pad_picture_button_at(event->x, event->y);
        const int links = pachinko_shown() ? NUM_PACHINKO_LINKS : kMainLinks;
        for (int i = 0; button && i < links; i++)
            if (link_button(i) == button)
            {
                get_object<Gtk::Notebook>("notebook2")->set_current_page(0);
                get_object<Gtk::Entry>(b_links[i].button_name)->grab_focus();
                return true;
            }

        // As win32: a click off the buttons ends editing
        if (get_focused_binding() >= 0)
        {
            window->unset_focus();
            update_pad_picture();
        }
        return true;
    });
    build_pad_style_menu();

    // The Sunsoft Pachinko's row borrows the first three entries; this note fills the rest.
    for (int i = 0; i < NUM_PACHINKO_LINKS; i++)
        pad_label_text[i] = get_object<Gtk::Label>(kPachinkoLabels[i])->get_label();
    pachinko_note = Gtk::manage(new Gtk::Label(
        _("Hold Stronger or Weaker to turn the dial; it stays where you leave it.\n\n"
          "Balls launch at the dial's strength unless Stop is held. Use Joypad 1 for the menus.\n\n"
          "Connect it with Input > Use Sunsoft Pachinko. Games look for it when they start, "
          "so reset after connecting.")));
    pachinko_note->set_line_wrap(true);
    pachinko_note->set_max_width_chars(48);
    pachinko_note->set_xalign(0.0);
    pachinko_note->set_valign(Gtk::ALIGN_START);
    get_object<Gtk::Box>("hbox11")->pack_start(*pachinko_note, true, true, 0);

    get_object<Gtk::ComboBox>("control_combo")->signal_changed().connect([&] {
        bindings_to_dialog(get_object<Gtk::ComboBox>("control_combo")->get_active_row_number());
    });
    get_object<Gtk::CheckButton>("multithreading")->signal_toggled().connect([&] {
        enable_widget("num_threads", get_check("multithreading"));
    });
    // Game Boy Image: re-grey the dropdowns when Auto is toggled or the mode changes.
    get_object<Gtk::CheckButton>("gb_frame_blend_auto")->signal_toggled().connect([&] {
        update_gb_blend_enable_state();
    });
    get_object<Gtk::ComboBox>("gb_frame_blend")->signal_changed().connect([&] {
        update_gb_blend_enable_state();
    });
    get_object<Gtk::CheckButton>("gb_video_camera")->signal_toggled().connect([&] {
        update_gb_camera_enable_state();
    });
    // Handle plurals on GtkLabel “threads_for_filtering_and_scaling_label”
    get_object<Gtk::SpinButton>("num_threads")->signal_value_changed().connect([&] {
        set_label("threads_for_filtering_and_scaling_label",
            // GLib’s g_d_ngettext() would have been a better fit here but
            // xgettext does not extract g_dngettext() by default
            ngettext("thread for filtering and scaling",
                     "threads for filtering and scaling",
                     get_spin("num_threads")));
    });
    auto update_filter_panels = [&] {
        int id = get_combo("scale_method_combo");
        int hires_id = get_combo("scale_method_hires_combo");
        show_widget("ntsc_alignment", id == FILTER_NTSC || hires_id == FILTER_NTSC);
        show_widget("scanline_alignment", id == FILTER_SCANLINES || hires_id == FILTER_SCANLINES);
    };
    get_object<Gtk::ComboBox>("scale_method_combo")->signal_changed().connect(update_filter_panels);
    get_object<Gtk::ComboBox>("scale_method_hires_combo")->signal_changed().connect(update_filter_panels);

    get_object<Gtk::ComboBox>("hw_accel")->signal_changed().connect([&] {
        int id = get_combo("hw_accel");
        show_widget("bilinear_filter", config->display_drivers[id] != "xv");
        show_widget("opengl_frame", config->display_drivers[id] == "opengl" ||
                    config->display_drivers[id] == "vulkan");
        show_widget("xv_frame", config->display_drivers[id] == "xv");
    });

    get_object<Gtk::Button>("reset_current_joypad")->signal_pressed().connect(sigc::mem_fun(*this, &Snes9xPreferences::reset_current_joypad));
    get_object<Gtk::Button>("auto_assign")->signal_clicked().connect(sigc::mem_fun(*this, &Snes9xPreferences::auto_assign_joypad));
    get_object<Gtk::ComboBoxText>("joypad_device")->signal_changed().connect([&] {
        const int row = get_object<Gtk::ComboBoxText>("joypad_device")->get_active_row_number();
        if (updating_device_combo || row < 0 || row >= (int)listed_devices.size())
            return;
        device_choice[get_combo("control_combo")] = listed_devices[row].joynum;
        get_object<Gtk::Widget>("auto_assign")->set_sensitive(listed_devices[row].is_gamepad);
        update_rumble_test_buttons();
    });
    get_object<Gtk::Button>("swap_with")->signal_pressed().connect(sigc::mem_fun(*this, &Snes9xPreferences::swap_with));
    get_object<Gtk::Button>("ntsc_composite_preset")->signal_pressed().connect([&] {
        config->ntsc_setup = snes_ntsc_composite;
        load_ntsc_settings();
    });
    get_object<Gtk::Button>("ntsc_svideo_preset")->signal_pressed().connect([&] {
        config->ntsc_setup = snes_ntsc_svideo;
        load_ntsc_settings();
    });
    get_object<Gtk::Button>("ntsc_rgb_preset")->signal_pressed().connect([&] {
        config->ntsc_setup = snes_ntsc_rgb;
        load_ntsc_settings();
    });

    get_object<Gtk::Button>("ntsc_monochrome_preset")->signal_pressed().connect([&] {
        config->ntsc_setup = snes_ntsc_monochrome;
        load_ntsc_settings();
    });

    get_object<Gtk::Button>("fragment_shader_button")->signal_pressed().connect(sigc::mem_fun(*this, &Snes9xPreferences::shader_select));
    get_object<Gtk::Button>("calibrate_button")->signal_pressed().connect(sigc::mem_fun(*this, &Snes9xPreferences::calibration_dialog));
    get_object<Gtk::HScale>("sound_input_rate")->signal_value_changed().connect(sigc::mem_fun(*this, &Snes9xPreferences::input_rate_changed));
    get_object<Gtk::HScale>("sound_input_rate")->signal_format_value().connect(sigc::mem_fun(*this, &Snes9xPreferences::format_sound_input_rate_value));
    get_object<Gtk::Button>("about_button")->signal_clicked().connect(sigc::mem_fun(*this, &Snes9xPreferences::about_dialog));
    get_object<Gtk::ToggleButton>("auto_input_rate")->signal_toggled().connect([&] {
        auto toggle_button = get_object<Gtk::ToggleButton>("auto_input_rate");
        enable_widget("sound_input_rate_label", !toggle_button->get_active());
        enable_widget("sound_input_rate", !toggle_button->get_active());
        enable_widget("video_rate_label", !toggle_button->get_active());
        enable_widget("relative_video_rate", !toggle_button->get_active());
        if (toggle_button->get_active()) {
            set_slider("sound_input_rate", top_level->get_auto_input_rate());
        } else {
            set_slider("sound_input_rate", 32040);
        }

    });
    // Handle plurals on GtkLabel “milliseconds_label”
    get_object<Gtk::SpinButton>("sound_buffer_size")->signal_value_changed().connect([&] {
        set_label("milliseconds_label",
            // GLib’s g_d_ngettext() would have been a better fit here but
            // xgettext does not extract g_dngettext() by default
            ngettext("millisecond",
                     "milliseconds",
                     get_spin("sound_buffer_size")));
    });

    // --- Volume + SGB Mix sliders --------------------------------------------
    //
    // Regular acts as a master: moving it drags the active per-source SGB
    // sliders by the same delta (clamped 0..100). In SGB BIOS mode both SPC
    // and GB follow; in BIOS-less .gb/.gbc only GB (SPC is discarded); with
    // no GB ROM loaded, neither follows so saved values aren't disturbed.

    // Live update gui_config on slider changes so the sample callback picks
    // up new values immediately. Master values always update; SGB per-source
    // values only persist in BIOS mode (BIOS-less mode forces the GB slider
    // to mirror Regular and that mirrored value shouldn't overwrite the saved
    // BIOS-mode preference).
    get_object<Gtk::HScale>("master_volume_fast_forward")->signal_value_changed().connect([&] {
        if (suppress_volume_sync) return;
        config->master_volume_fast_forward = (int)get_slider("master_volume_fast_forward");
    });
    get_object<Gtk::HScale>("sgb_mix_volume_spc")->signal_value_changed().connect([&] {
        if (suppress_volume_sync) return;
        if (Settings.SGB_BIOSModeActive)
            config->sgb_mix_volume_spc = (int)get_slider("sgb_mix_volume_spc");
    });
    get_object<Gtk::HScale>("sgb_mix_volume_gb")->signal_value_changed().connect([&] {
        if (suppress_volume_sync) return;
        if (Settings.SGB_BIOSModeActive)
            config->sgb_mix_volume_gb = (int)get_slider("sgb_mix_volume_gb");
    });

    get_object<Gtk::HScale>("master_volume_regular")->signal_value_changed().connect([&] {
        if (suppress_volume_sync)
            return;
        int new_val = (int)get_slider("master_volume_regular");
        config->master_volume_regular = new_val;
        int delta = new_val - prev_regular_volume;
        if (delta != 0)
        {
            auto shift = [&](const char *name) {
                int cur = (int)get_slider(name);
                int next = cur + delta;
                if (next < 0)   next = 0;
                if (next > 100) next = 100;
                set_slider(name, next);
            };
            suppress_volume_sync = true;
            if (Settings.SGB_BIOSModeActive)
            {
                shift("sgb_mix_volume_spc");
                shift("sgb_mix_volume_gb");
            }
            else if (Settings.SuperGameBoy)
            {
                shift("sgb_mix_volume_gb");
            }
            suppress_volume_sync = false;
        }
        prev_regular_volume = new_val;
    });

    // Gain (dB) pre-amps apply live as well, but are independent of the
    // Regular-drags-the-SGB-pair linkage above.
    get_object<Gtk::HScale>("gain_regular")->signal_value_changed().connect([&] {
        if (suppress_volume_sync) return;
        config->gain_regular = (int)get_slider("gain_regular");
    });
    get_object<Gtk::HScale>("sgb_mix_gain_spc")->signal_value_changed().connect([&] {
        if (suppress_volume_sync) return;
        config->sgb_mix_gain_spc = (int)get_slider("sgb_mix_gain_spc");
    });
    get_object<Gtk::HScale>("sgb_mix_gain_gb")->signal_value_changed().connect([&] {
        if (suppress_volume_sync) return;
        config->sgb_mix_gain_gb = (int)get_slider("sgb_mix_gain_gb");
    });

    std::array<std::string, 7> browse_buttons = { "sram", "savestate", "cheat", "patch", "export", "bios", "profile" };
    for (auto &name : browse_buttons)
    {
        get_object<Gtk::Button>((name + "_browse").c_str())->signal_clicked().connect([&, name] {
            game_data_browse(name);
        });

        auto entry = get_object<Gtk::Entry>((name + "_directory").c_str());
        entry->set_icon_activatable(true, Gtk::ENTRY_ICON_SECONDARY);
        entry->signal_icon_release().connect([&, name](Gtk::EntryIconPosition pos, const GdkEventButton *) {
            get_object<Gtk::Entry>((name + "_directory").c_str())
                ->set_text(name == "profile" ? IN_CONFIG_FOLDER : SAME_AS_GAME);
        });
    }

    // Handle plurals on GtkLabel “save_sram_after_sec_label”
    get_object<Gtk::SpinButton>("save_sram_after_sec")->signal_value_changed().connect([&] {
        set_label("save_sram_after_sec_label",
            // GLib’s g_d_ngettext() would have been a better fit here but
            // xgettext does not extract g_dngettext() by default
            ngettext("second after change",
                     "seconds after change",
                     get_spin("save_sram_after_sec")));
    });

    build_emulation_extras();
    build_rumble_test();
}

void Snes9xPreferences::update_sgb_volume_enable_state()
{
    // SGB-mix gains only fire inside S9xMixSpcOverGB, which short-circuits
    // outside SGB BIOS mode. Enable SPC+GB only when BIOS mode is active.
    // In BIOS-less .gb/.gbc mode, force the GB slider to mirror the Regular
    // master (which is what actually scales BIOS-less GB output) and disable
    // it — same UX as the Win32 dialog.
    bool bios_mode = Settings.SGB_BIOSModeActive;
    bool bios_less_gb = Settings.SuperGameBoy && !Settings.SGB_BIOSModeActive;

    enable_widget("sgb_mix_volume_spc",       bios_mode);
    enable_widget("sgb_mix_volume_spc_label", bios_mode);
    enable_widget("sgb_mix_volume_gb",        bios_mode);
    enable_widget("sgb_mix_volume_gb_label",  bios_mode);

    // the gains follow their volume counterparts
    enable_widget("sgb_mix_gain_spc",         bios_mode);
    enable_widget("sgb_mix_gain_spc_label",   bios_mode);
    enable_widget("sgb_mix_gain_gb",          bios_mode);
    enable_widget("sgb_mix_gain_gb_label",    bios_mode);

    // Game Boy APU only; hidden outright for SNES titles.
    show_widget("suppress_nrx_glitches", Settings.SuperGameBoy || Settings.SGB_BIOSModeActive);

    if (bios_less_gb)
    {
        suppress_volume_sync = true;
        set_slider("sgb_mix_volume_gb", config->master_volume_regular);
        suppress_volume_sync = false;
    }
}

void Snes9xPreferences::update_gb_blend_enable_state()
{
    // The Game Boy Image options only apply to an SGB game; grey them out for SNES
    // titles (or when nothing is loaded). With "Auto Layer Transparency" on, the two
    // dropdowns are list-driven so they are greyed too; the layer dropdown also needs
    // blending to be on (mode != Off). Mirrors the win32 and Qt frontends.
    // The webcam controls further down the frame are not tied to the loaded
    // game, so only the frame's title and the blend widgets are greyed.
    bool gb_active = Settings.SuperGameBoy || Settings.SGB_BIOSModeActive;
    bool manual = gb_active && !get_check("gb_frame_blend_auto");
    bool layer = manual && get_combo("gb_frame_blend") != 0;

    enable_widget("gb_image_label",             gb_active);
    enable_widget("gb_frame_blend_auto",        gb_active);
    enable_widget("gb_frame_blend",             manual);
    enable_widget("gb_frame_blend_label",       manual);
    enable_widget("gb_frame_blend_layer",       layer);
    enable_widget("gb_frame_blend_layer_label", layer);
}

void Snes9xPreferences::populate_gb_cameras()
{
    std::vector<std::string> names;
    S9xGBCameraEnumerate(names);

    auto combo = get_object<Gtk::ComboBox>("gb_camera_combo");
    Glib::RefPtr<Gtk::ListStore>::cast_dynamic(combo->get_model())->clear();
    for (auto &name : names)
        combo_box_append(combo.get(), name.c_str());

    // A remembered index past the end of the list falls back to the first
    // camera, as on win32.
    if (!names.empty())
    {
        int index = Settings.GBVideoCameraIndex;
        if (index < 0 || index >= (int)names.size())
            index = 0;
        set_combo("gb_camera_combo", index);
    }
}

void Snes9xPreferences::update_gb_camera_enable_state()
{
    auto combo = get_object<Gtk::ComboBox>("gb_camera_combo");
    bool have_cameras = combo->get_model()->children().size() > 0;
    enable_widget("gb_camera_combo", get_check("gb_video_camera") && have_cameras);
}

void Snes9xPreferences::about_dialog()
{
    std::string version_string;
    GtkBuilderWindow about_dialog("about_dialog");

    ((version_string += _("SuperSnes9x version: ")) += VERSION_DISPLAY) += ", ";
    ((version_string += _("GTK+ port version: ")) += SNES9X_GTK_VERSION) += "\n";
    (version_string += SNES9X_GTK_AUTHORS) += "\n";
    (version_string += _("English localization by Brandon Wright")) += "\n";

    auto label = get_object<Gtk::Label>("version_string_label");
    label->set_label(version_string);
    label->set_justify(Gtk::JUSTIFY_LEFT);
    about_dialog.show_widget("preferences_splash", false);

    auto provider = Gtk::CssProvider::create();
    provider->load_from_data("textview {"
                             " font-family: \"monospace\";"
                             " font-size: 8pt;"
                             "}");
    get_object<Gtk::TextView>("about_text_view")->reset_style();
    get_object<Gtk::TextView>("about_text_view")->get_style_context()->add_provider(provider, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

    about_dialog.window->set_transient_for(*window.get());
    about_dialog.window->set_modal();
    Glib::RefPtr<Gtk::Dialog>::cast_static(about_dialog.window)->run();
    about_dialog.window->hide();
}

void Snes9xPreferences::game_data_browse(const std::string &folder)
{
    auto entry = get_object<Gtk::Entry>((folder + "_directory").c_str());
    auto dialog = Gtk::FileChooserDialog(*window.get(), _("Select directory"), Gtk::FILE_CHOOSER_ACTION_SELECT_FOLDER);
    dialog.add_button(Gtk::StockID("gtk-cancel"), Gtk::RESPONSE_CANCEL);
    dialog.add_button(Gtk::StockID("gtk-open"), Gtk::RESPONSE_ACCEPT);


    if (!config->last_directory.empty())
        dialog.set_current_folder(config->last_directory);

    if (entry->get_text().compare(SAME_AS_GAME) != 0 && entry->get_text().compare(IN_CONFIG_FOLDER) != 0)
        dialog.set_filename(entry->get_text());

    auto result = dialog.run();
    dialog.hide();

    if (result == Gtk::RESPONSE_ACCEPT)
        entry->set_text(dialog.get_filename());
}

void Snes9xPreferences::input_rate_changed()
{
    const int input_rate = round(get_object<Gtk::HScale>("sound_input_rate")->get_value());
    const double value = input_rate / 32040.0 * NTSC_PROGRESSIVE_FRAME_RATE;
    set_label(
        "relative_video_rate",
        fmt::format("{0:.4Lf} Hz {1}", value, input_rate == 32040.0 ? "(Default)" : "").c_str());
}

Glib::ustring Snes9xPreferences::format_sound_input_rate_value(double value)
{
    return fmt::format("{0:Ld} Hz", (uint32_t)std::round(value));
}

// The binding a key event makes, as a binding entry stores it; false for a key the keymap
// has no entry for (Binding() would read past it). Binding() rewrites keyval, so it gets a copy.
static bool key_event_binding(GdkEventKey *event, Binding &binding)
{
    GdkKeymapKey *keys = nullptr;
    guint *keyvals = nullptr;
    int n_entries = 0;
    auto keymap = gdk_keymap_get_for_display(gdk_window_get_display(event->window));
    const bool known = gdk_keymap_get_entries_for_keycode(keymap, event->hardware_keycode, &keys, &keyvals, &n_entries) &&
                       n_entries > 0;
    g_free(keys);
    g_free(keyvals);
    if (!known)
        return false;
    GdkEventKey copy = *event;
    binding = Binding(&copy);
    return true;
}

bool Snes9xPreferences::key_pressed(GdkEventKey *event)
{
    // The tilt test box: a held key there is a tilt hotkey being tried, nothing else.
    if (tilt_test_entry && tilt_test_entry->has_focus())
    {
        Binding held;
        if (key_event_binding(event, held))
            tilt_test_keys[event->hardware_keycode] = held;
        return event->keyval != GDK_KEY_Tab && event->keyval != GDK_KEY_ISO_Left_Tab;
    }

    int focus = get_focused_binding();

    // On the joypad page held keys light the pad picture. Off the entries, a key bound on
    // this joypad does only that, rather than moving around or pressing the default button.
    if (get_object<Gtk::Notebook>("preferences_notebook")->get_current_page() == kJoypadPage)
    {
        Binding held;
        if (key_event_binding(event, held))
        {
            held_keys[event->hardware_keycode] = held;
            if (focus < 0 && bound_on_current_pad(held))
                return true;
        }
    }

    if (focus < 0)
        return false; // Pass event on to Gtk

    // Disallow modifier keys if page isn't set to the joypad bindings.
    if (get_object<Gtk::Notebook>("preferences_notebook")->get_current_page() != 4 ||
        !get_object<Gtk::ToggleButton>("use_modifiers")->get_active())
    {
        // Don't allow modifiers that we track to be bound
        if (event->keyval == GDK_Control_L ||
            event->keyval == GDK_Control_R ||
            event->keyval == GDK_Shift_L ||
            event->keyval == GDK_Shift_R ||
            event->keyval == GDK_Alt_L ||
            event->keyval == GDK_Alt_R)
        {
            return false;
        }
    }

    Binding key_binding(event);

    // Allows ESC key to clear the key binding
    if (event->keyval == GDK_Escape)
    {
        if (event->state & GDK_SHIFT_MASK)
        {
            key_binding.clear();
        }
        else
        {
            focus_next();
            return true;
        }
    }

    store_binding(b_links[focus].button_name, key_binding);

    return true;
}

bool Snes9xPreferences::key_released(GdkEventKey *event)
{
    held_keys.erase(event->hardware_keycode);
    tilt_test_keys.erase(event->hardware_keycode);
    return false;
}

void Snes9xPreferences::shader_select()
{
    auto entry = get_object<Gtk::Entry>("fragment_shader");

    auto dialog = Gtk::FileChooserDialog(*window.get(), _("Select Shader File"));
    dialog.add_button(Gtk::StockID("gtk-cancel"), Gtk::RESPONSE_CANCEL);
    dialog.add_button(Gtk::StockID("gtk-open"), Gtk::RESPONSE_ACCEPT);
    if (!config->last_shader_directory.empty())
        dialog.set_current_folder(config->last_shader_directory);
    else
        dialog.set_filename(entry->get_text());

    auto result = dialog.run();
    dialog.hide();

    if (result == Gtk::RESPONSE_ACCEPT)
    {
        auto folder = dialog.get_current_folder();
        auto filename = dialog.get_filename();

        if (!folder.empty())
            config->last_shader_directory = folder;
        if (!filename.empty())
            entry->set_text(filename);
    }
}

void Snes9xPreferences::load_ntsc_settings()
{
    set_slider("ntsc_artifacts", config->ntsc_setup.artifacts);
    set_slider("ntsc_bleed", config->ntsc_setup.bleed);
    set_slider("ntsc_brightness", config->ntsc_setup.brightness);
    set_slider("ntsc_contrast", config->ntsc_setup.contrast);
    set_slider("ntsc_fringing", config->ntsc_setup.fringing);
    set_slider("ntsc_gamma", config->ntsc_setup.gamma);
    set_slider("ntsc_hue", config->ntsc_setup.hue);
    set_check("ntsc_merge_fields", config->ntsc_setup.merge_fields);
    set_slider("ntsc_resolution", config->ntsc_setup.resolution);
    set_slider("ntsc_saturation", config->ntsc_setup.saturation);
    set_slider("ntsc_sharpness", config->ntsc_setup.sharpness);
}

void Snes9xPreferences::store_ntsc_settings()
{
    config->ntsc_setup.artifacts = get_slider("ntsc_artifacts");
    config->ntsc_setup.bleed = get_slider("ntsc_bleed");
    config->ntsc_setup.brightness = get_slider("ntsc_brightness");
    config->ntsc_setup.contrast = get_slider("ntsc_contrast");
    config->ntsc_setup.fringing = get_slider("ntsc_fringing");
    config->ntsc_setup.gamma = get_slider("ntsc_gamma");
    config->ntsc_setup.hue = get_slider("ntsc_hue");
    config->ntsc_setup.merge_fields = get_check("ntsc_merge_fields");
    config->ntsc_setup.resolution = get_slider("ntsc_resolution");
    config->ntsc_setup.saturation = get_slider("ntsc_saturation");
    config->ntsc_setup.sharpness = get_slider("ntsc_sharpness");
}

void Snes9xPreferences::move_settings_to_dialog()
{
    set_check("full_screen_on_open",       config->full_screen_on_open);
    set_check("show_time",                 Settings.DisplayTime);
    set_check("show_frame_rate",           Settings.DisplayFrameRate);
    set_check("show_pressed_keys",         Settings.DisplayPressedKeys);
    set_check("show_indicators",           Settings.DisplayIndicators);
    set_spin("osd_size",                   config->osd_size);
    set_check("change_display_resolution", config->change_display_resolution);
    set_check("scale_to_fit",              config->scale_to_fit);
    set_check("transparency_effects",      Settings.Transparency);
    set_check("bilinear_mode7",            Settings.BilinearMode7);
    // Only a game with a widescreen hack in the table is offered the choice:
    // None, then each width the table has for it.
    {
        const SWidescreenGame *rows[8];
        const int n = S9xWidescreenVariants(rows, 8);
        auto combo = get_object<Gtk::ComboBoxText>("widescreen");
        combo->remove_all();
        combo->append(_("None"));
        int current = 0;
        for (int i = 0; i < n; i++)
        {
            combo->append(rows[i]->Name);
            if (Settings.Widescreen.Mode != WS_MODE_OFF && rows[i]->Aspect == Settings.Widescreen.Aspect)
                current = i + 1;
        }
        combo->set_active(current);
        show_widget("widescreen_box", n > 0);
    }
    set_check("blend_hires",               config->blend_hires);
    set_check("overscan",                  config->overscan);
    set_check("messages_in_image",         Settings.AutoDisplayMessages);
    set_combo("gb_frame_blend",            Settings.GBFrameBlend);
    set_combo("gb_frame_blend_layer",      Settings.GBFrameBlendLayer);
    set_check("gb_frame_blend_auto",       Settings.GBFrameBlendAuto);
    populate_gb_cameras();
    set_check("gb_video_camera",           Settings.GBVideoCamera);
    update_gb_camera_enable_state();
    set_check("multithreading",            config->multithreading);
    enable_widget("num_threads", get_check("multithreading"));
    set_label("threads_for_filtering_and_scaling_label",
        ngettext("thread for filtering and scaling",
                 "threads for filtering and scaling",
                 get_spin("num_threads")));
    set_combo("hires_effect",              config->hires_effect);
    set_check("maintain_aspect_ratio",     config->maintain_aspect_ratio);
    set_combo("aspect_ratio",              config->aspect_ratio);
    if (config->sram_directory.empty())
        set_entry_text("sram_directory", SAME_AS_GAME);
    else
        set_entry_text("sram_directory", config->sram_directory.c_str());
    if (config->savestate_directory.empty())
        set_entry_text("savestate_directory", SAME_AS_GAME);
    else
        set_entry_text("savestate_directory", config->savestate_directory.c_str());
    if (config->patch_directory.empty())
        set_entry_text("patch_directory", SAME_AS_GAME);
    else
        set_entry_text("patch_directory", config->patch_directory.c_str());
    if (config->cheat_directory.empty())
        set_entry_text("cheat_directory", SAME_AS_GAME);
    else
        set_entry_text("cheat_directory", config->cheat_directory.c_str());
    if (config->export_directory.empty())
        set_entry_text("export_directory", SAME_AS_GAME);
    else
        set_entry_text("export_directory", config->export_directory.c_str());
    if (config->bios_directory.empty())
        set_entry_text("bios_directory", SAME_AS_GAME);
    else
        set_entry_text("bios_directory", config->bios_directory.c_str());
    if (config->profile_directory.empty())
        set_entry_text("profile_directory", IN_CONFIG_FOLDER);
    else
        set_entry_text("profile_directory", config->profile_directory.c_str());

    set_combo("resolution_combo",          config->xrr_index);
    set_combo("scale_method_combo",        config->scale_method);
    set_combo("scale_method_hires_combo",  config->hires_scale_method);
    set_spin ("save_sram_after_sec",       Settings.AutoSaveDelay);
    set_label("save_sram_after_sec_label", ngettext("second after change", "seconds after change", get_spin("save_sram_after_sec")));
    // A game on the allow-invalid-VRAM list overrides the preference for
    // itself; show that and disable the box so the automatic choice is visible
    // without the saved preference being rewritten when the dialog is applied.
    {
        const bool vram_auto = !Settings.StopEmulation &&
            Settings.BlockInvalidVRAMAccessOverride;
        set_check("allow_invalid_vram_access",
                  vram_auto ? !Settings.BlockInvalidVRAMAccess
                            : !Settings.BlockInvalidVRAMAccessMaster);
        enable_widget("allow_invalid_vram_access", !vram_auto);
    }
    set_check("upanddown",                 Settings.UpAndDown);
    set_combo("default_esc_behavior",      config->default_esc_behavior);
    set_check("prevent_screensaver",       config->prevent_screensaver);
    set_check("force_inverted_byte_order", config->force_inverted_byte_order);
    set_combo("playback_combo",            7 - config->sound_playback_rate);
    set_combo("hw_accel",                  combo_value (config->display_driver));
    set_check("pause_emulation_on_switch", config->pause_emulation_on_switch);
    set_spin ("num_threads",               config->num_threads);
    set_check("mute_sound_check",          config->mute_sound);
    set_check("mute_sound_turbo_check",    config->mute_sound_turbo);
    set_slider("sound_input_rate",         config->sound_input_rate);

    suppress_volume_sync = true;
    set_slider("master_volume_regular",      config->master_volume_regular);
    set_slider("master_volume_fast_forward", config->master_volume_fast_forward);
    set_slider("sgb_mix_volume_spc",         config->sgb_mix_volume_spc);
    set_slider("sgb_mix_volume_gb",          config->sgb_mix_volume_gb);
    set_slider("gain_regular",               config->gain_regular);
    set_slider("sgb_mix_gain_spc",           config->sgb_mix_gain_spc);
    set_slider("sgb_mix_gain_gb",            config->sgb_mix_gain_gb);
    suppress_volume_sync = false;
    prev_regular_volume = config->master_volume_regular;
    update_sgb_volume_enable_state();
    update_gb_blend_enable_state();
    if (top_level->get_auto_input_rate() == 0)
    {
        config->auto_input_rate = false;
        enable_widget("auto_input_rate", false);
    }
    set_check ("auto_input_rate",           config->auto_input_rate);
    enable_widget("sound_input_rate_label", !config->auto_input_rate);
    enable_widget("sound_input_rate",       !config->auto_input_rate);
    enable_widget("video_rate_label",       !config->auto_input_rate);
    enable_widget("relative_video_rate",    !config->auto_input_rate);
    set_spin  ("sound_buffer_size",         config->sound_buffer_size);
    set_label ("milliseconds_label", ngettext("millisecond", "milliseconds", get_spin("sound_buffer_size")));
    set_check ("dynamic_rate_control",      Settings.DynamicRateControl);
    set_check ("suppress_nrx_glitches",     Settings.GBSuppressNRxGlitches);
    set_spin  ("dynamic_rate_limit",        Settings.DynamicRateLimit / 1000.0);
    set_spin  ("rewind_buffer_size",        config->rewind_buffer_size);
    set_spin  ("rewind_granularity",        config->rewind_granularity);
    set_spin  ("run_ahead_frames",          Settings.RunAhead);
    ff_speed_scale[0]->set_value(ff_speed_to_stop(config->fast_forward_speed));
    ff_speed_scale[1]->set_value(ff_speed_to_stop(config->fast_forward_speed_gb));
    for (int i = 0; i < 2; i++)
        ff_speed_label[i]->set_text(ff_speed_text((int)lround(ff_speed_scale[i]->get_value())));
    for (int mode = 0; mode < 3; mode++)
        tilt_dialog_sens[mode] = config->gb_tilt_sensitivity[mode];
    show_tilt_mode(config->gb_tilt_source);
    tilt_test_keys.clear();
    {
        S9xBackdropCycle cycle;
        S9xParseBackdropCycle(config->backdrop_cycle.c_str(), cycle);
        fill_backdrop_cycle(backdrop_store, cycle);
    }
    set_check ("avi_hires",                 config->avi_hires);
    set_spin  ("superfx_multiplier",        Settings.SuperFXClockMultiplier);
    set_combo ("splash_background",         config->splash_image);
    set_check ("force_enable_icons",        config->enable_icons);

    set_combo ("sound_driver",              config->sound_driver);

    show_widget("ntsc_alignment", config->scale_method == FILTER_NTSC ||
                                  config->hires_scale_method == FILTER_NTSC);
    show_widget("scanline_alignment", config->scale_method == FILTER_SCANLINES ||
                                      config->hires_scale_method == FILTER_SCANLINES);

    load_ntsc_settings();
    set_combo ("ntsc_scanline_intensity",   config->ntsc_scanline_intensity);
    set_combo ("scanline_filter_intensity", config->scanline_filter_intensity);

    set_combo ("frameskip_combo",           Settings.SkipFrames);
    set_check ("bilinear_filter",           Settings.BilinearFilter);
    set_check ("auto_vrr",                  config->auto_vrr);

    set_check ("sync_to_vblank",            config->sync_to_vblank);
    set_check ("reduce_input_lag",          config->reduce_input_lag);
    set_check ("use_shaders",               config->use_shaders);
    set_entry_text ("fragment_shader",      config->shader_filename.c_str ());

    set_spin ("joystick_threshold",         config->joystick_threshold);

    /* Control bindings */
    pad = config->pad;
    shortcut = config->shortcut;
    bindings_to_dialog(0);

    set_combo("joypad_to_swap_with", 0);

#ifdef ALLOW_CPU_OVERCLOCK
    show_widget("cpu_overclock", true);
    show_widget("remove_sprite_limit", true);
    show_widget("allow_invalid_vram_access", true);
    show_widget("echo_buffer_hack", true);
    show_widget("soundfilterhbox", true);

    set_check("cpu_overclock", Settings.OneClockCycle != 6);
    set_check("remove_sprite_limit", Settings.MaxSpriteTilesPerLine != 34);
    set_check("echo_buffer_hack", Settings.SeparateEchoBuffer);
    set_combo("sound_filter", Settings.InterpolationMethod);
#endif
}

void Snes9xPreferences::get_settings_from_dialog()
{
    bool sound_needs_restart = false;
    bool gfx_needs_restart = false;
    bool sound_sync = false;

    Settings.SkipFrames               = get_combo("frameskip_combo");
    if (Settings.SkipFrames == THROTTLE_SOUND_SYNC)
        sound_sync = true;

    if ((config->sound_driver        != get_combo("sound_driver"))            ||
        (config->mute_sound          != get_check("mute_sound_check"))        ||
        (config->sound_buffer_size   != (int) get_spin("sound_buffer_size"))  ||
        (config->sound_playback_rate != (7 - (get_combo("playback_combo"))))  ||
        (config->sound_input_rate    != get_slider("sound_input_rate"))       ||
        (config->auto_input_rate     != get_check("auto_input_rate"))         ||
        (Settings.SoundSync          != sound_sync)                            ||
        (Settings.DynamicRateControl != get_check("dynamic_rate_control")))
    {
        sound_needs_restart = true;
    }

    if ((config->change_display_resolution != get_check("change_display_resolution") ||
            (config->change_display_resolution &&
                    (config->xrr_index != get_combo("resolution_combo")))) &&
        config->fullscreen)
    {
        top_level->leave_fullscreen_mode ();
        config->xrr_index = get_combo("resolution_combo");
        config->change_display_resolution = get_check("change_display_resolution");
        top_level->enter_fullscreen_mode ();
    }
    else
    {
        config->xrr_index = get_combo("resolution_combo");
    }

    config->change_display_resolution = get_check("change_display_resolution");

    if (config->splash_image != get_combo("splash_background"))
    {
        config->splash_image = get_combo("splash_background");
        if (!config->rom_loaded)
        {
            top_level->last_width = top_level->last_height = -1;
            top_level->refresh();
        }
    }

    config->splash_image = get_combo("splash_background");

    if (config->multithreading != get_check("multithreading"))
        gfx_needs_restart = true;

    if (config->display_driver != config->display_drivers[get_combo("hw_accel")])
        gfx_needs_restart = true;

    if (config->force_inverted_byte_order != get_check("force_inverted_byte_order"))
        gfx_needs_restart = true;

    if (config->osd_size != get_spin("osd_size"))
        gfx_needs_restart = true;

    if ((bool)Settings.AutoDisplayMessages != get_check("messages_in_image"))
        gfx_needs_restart = true;


    config->enable_icons = get_check("force_enable_icons");
    auto settings = Gtk::Settings::get_default();
    settings->set_property("gtk-menu-images", gui_config->enable_icons);
    settings->set_property("gtk-button-images", gui_config->enable_icons);

    config->full_screen_on_open       = get_check("full_screen_on_open");
    Settings.DisplayTime              = get_check("show_time");
    Settings.DisplayFrameRate         = get_check("show_frame_rate");
    Settings.DisplayPressedKeys       = get_check("show_pressed_keys");
    Settings.DisplayIndicators        = get_check("show_indicators");
    config->osd_size                  = get_spin("osd_size");
    config->scale_to_fit              = get_check("scale_to_fit");
    Settings.Transparency             = get_check("transparency_effects");
    Settings.BilinearMode7            = get_check("bilinear_mode7");
    {
        const SWidescreenGame *rows[8];
        const int n = S9xWidescreenVariants(rows, 8);
        const int sel = get_combo("widescreen");
        Settings.Widescreen.Mode = (sel > 0 && sel <= n) ? WS_MODE_ON : WS_MODE_OFF;
        if (sel > 0 && sel <= n)
            Settings.Widescreen.Aspect = rows[sel - 1]->Aspect;
        S9xUpdateWidescreen();
        // The widescreen choice swaps the cart for a game the table can patch.
        if (S9xWidescreenReloadNeeded())
            top_level->reload_loaded_game();
    }
    config->blend_hires               = get_check("blend_hires");
    config->overscan                  = get_check("overscan");
    Settings.AutoDisplayMessages      = get_check("messages_in_image");
    // Game Boy frame-blend. Settings.GBFrameBlend* is the single stored value (saved
    // straight to the config file), exactly like win32. When "Auto Layer Transparency"
    // is on, the per-title table in sgb.cpp picks the mode/layer and overwrites it in
    // place; reflect that back into the (disabled) dropdowns.
    Settings.GBFrameBlendAuto         = get_check("gb_frame_blend_auto");
    Settings.GBFrameBlend             = get_combo("gb_frame_blend");
    Settings.GBFrameBlendLayer        = get_combo("gb_frame_blend_layer");
    if (Settings.GBFrameBlendAuto)
    {
        S9xSGBApplyAutoBlend();
        set_combo("gb_frame_blend",       Settings.GBFrameBlend);
        set_combo("gb_frame_blend_layer", Settings.GBFrameBlendLayer);
    }
    // Game Boy Camera webcam feed: (re)start or stop the capture to match.
    Settings.GBVideoCamera            = get_check("gb_video_camera");
    if (get_combo("gb_camera_combo") >= 0)
        Settings.GBVideoCameraIndex   = get_combo("gb_camera_combo");
    S9xGBCameraApply();
    S9xBarcodeBattlerCameraChanged();
    config->maintain_aspect_ratio     = get_check("maintain_aspect_ratio");
    config->aspect_ratio              = get_combo("aspect_ratio");
    config->scale_method              = get_combo("scale_method_combo");
    config->hires_scale_method        = get_combo("scale_method_hires_combo");
    config->hires_effect              = get_combo("hires_effect");
    config->auto_vrr                  = get_check("auto_vrr");
    config->force_inverted_byte_order = get_check("force_inverted_byte_order");
    Settings.AutoSaveDelay            = get_spin("save_sram_after_sec");
    config->multithreading            = get_check("multithreading");
    config->pause_emulation_on_switch = get_check("pause_emulation_on_switch");
    // Disabled means the current game forced the setting, so the box no longer
    // reflects the preference and must not be read back over it.
    if (Settings.StopEmulation ||
        Settings.BlockInvalidVRAMAccess == Settings.BlockInvalidVRAMAccessMaster)
        Settings.BlockInvalidVRAMAccessMaster = !get_check("allow_invalid_vram_access");
    Settings.UpAndDown                = get_check("upanddown");
    Settings.SuperFXClockMultiplier   = get_spin("superfx_multiplier");
    config->sound_driver              = get_combo("sound_driver");
    config->sound_playback_rate       = 7 - (get_combo("playback_combo"));
    config->sound_buffer_size         = get_spin("sound_buffer_size");
    config->sound_input_rate          = get_slider("sound_input_rate");
    config->auto_input_rate           = get_check("auto_input_rate");
    Settings.SoundSync                = sound_sync;
    config->mute_sound                = get_check("mute_sound_check");
    config->mute_sound_turbo          = get_check("mute_sound_turbo_check");
    config->master_volume_regular      = (int)get_slider("master_volume_regular");
    config->master_volume_fast_forward = (int)get_slider("master_volume_fast_forward");
    // Only persist per-source SGB volumes in BIOS mode — BIOS-less mode forces
    // the GB slider to mirror Regular and would otherwise clobber the user's
    // previous BIOS-mode preferences.
    if (Settings.SGB_BIOSModeActive)
    {
        config->sgb_mix_volume_spc = (int)get_slider("sgb_mix_volume_spc");
        config->sgb_mix_volume_gb  = (int)get_slider("sgb_mix_volume_gb");
    }
    // The gain sliders are never mirrored, so they can always be read back.
    config->gain_regular     = (int)get_slider("gain_regular");
    config->sgb_mix_gain_spc = (int)get_slider("sgb_mix_gain_spc");
    config->sgb_mix_gain_gb  = (int)get_slider("sgb_mix_gain_gb");
    Settings.DynamicRateControl       = get_check("dynamic_rate_control");
    Settings.GBSuppressNRxGlitches    = get_check("suppress_nrx_glitches");
    Settings.DynamicRateLimit         = (uint32) (get_spin("dynamic_rate_limit") * 1000);
    store_ntsc_settings();
    config->ntsc_scanline_intensity   = get_combo("ntsc_scanline_intensity");
    config->scanline_filter_intensity = get_combo("scanline_filter_intensity");
    config->display_driver            = config->display_drivers[get_combo("hw_accel")];
    Settings.BilinearFilter           = get_check("bilinear_filter");
    config->num_threads               = get_spin("num_threads");
    config->default_esc_behavior      = get_combo("default_esc_behavior");
    config->prevent_screensaver       = get_check("prevent_screensaver");
    config->rewind_buffer_size        = get_spin("rewind_buffer_size");
    config->rewind_granularity        = get_spin("rewind_granularity");
    Settings.RunAhead                 = get_spin("run_ahead_frames");
    config->fast_forward_speed        = kFFSpeedStops[std::clamp((int)lround(ff_speed_scale[0]->get_value()), 0, kFFSpeedLast)];
    config->fast_forward_speed_gb     = kFFSpeedStops[std::clamp((int)lround(ff_speed_scale[1]->get_value()), 0, kFFSpeedLast)];
    config->gb_tilt_source            = tilt_dialog_mode;
    for (int mode = 0; mode < 3; mode++)
        config->gb_tilt_sensitivity[mode] = tilt_dialog_sens[mode];
    {
        pin_game_own_backdrop();
        char text[32];
        S9xFormatBackdropCycle(backdrop_cycle_from(backdrop_store), text, sizeof(text));
        config->backdrop_cycle = text;
        S9xSetBackdropCycle(text);
    }
    config->avi_hires                 = get_check("avi_hires");
    config->joystick_threshold        = get_spin("joystick_threshold");

#ifdef ALLOW_CPU_OVERCLOCK
    if (get_check("cpu_overclock"))
    {
        Settings.OneClockCycle = 4;
        Settings.OneSlowClockCycle = 5;
        Settings.TwoClockCycles = 6;
    }
    else
    {
        Settings.OneClockCycle = 6;
        Settings.OneSlowClockCycle = 8;
        Settings.TwoClockCycles = 12;
    }

    if (get_check("remove_sprite_limit"))
    {
        Settings.MaxSpriteTilesPerLine = 128;
    }
    else
    {
        Settings.MaxSpriteTilesPerLine = 34;
    }

    Settings.SeparateEchoBuffer = get_check("echo_buffer_hack");
    Settings.InterpolationMethod = get_combo("sound_filter");
#endif

    if (config->sync_to_vblank   != get_check("sync_to_vblank") ||
        config->use_shaders      != get_check("use_shaders") ||
        (config->shader_filename.compare(get_entry_text("fragment_shader"))))
    {
        gfx_needs_restart = true;
    }

    config->sync_to_vblank   = get_check("sync_to_vblank");
    config->use_shaders      = get_check("use_shaders");
    config->reduce_input_lag     = get_check("reduce_input_lag");
    config->shader_filename  = get_entry_text ("fragment_shader");

    std::string new_sram_directory = get_entry_text("sram_directory");
    config->savestate_directory = get_entry_text("savestate_directory");
    config->patch_directory = get_entry_text("patch_directory");
    config->cheat_directory = get_entry_text("cheat_directory");
    config->export_directory = get_entry_text("export_directory");
    config->bios_directory = get_entry_text("bios_directory");
    config->profile_directory = get_entry_text("profile_directory");
    if (config->profile_directory == IN_CONFIG_FOLDER)
        config->profile_directory.clear();

    for (auto &i : { &new_sram_directory,
                     &config->savestate_directory,
                     &config->patch_directory,
                     &config->cheat_directory,
                     &config->export_directory,
                     &config->bios_directory })
    {
        if (*i == SAME_AS_GAME)
            i->clear();
    }

    if (new_sram_directory != config->sram_directory && config->rom_loaded)
    {
        auto msg = Gtk::MessageDialog(
            *window.get(),
            _("Changing the SRAM directory with a game loaded will replace the .srm file in the selected directory with the SRAM from the running game. If this is not what you want, click 'cancel'."),
            false,
            Gtk::MESSAGE_WARNING,
            Gtk::BUTTONS_OK_CANCEL,
            true);
        msg.set_title(_("Warning: Possible File Overwrite"));

        auto result = msg.run();
        msg.hide();

        if (result == Gtk::RESPONSE_OK)
        {
            config->sram_directory = new_sram_directory;
        }
        else
        {
            if (config->sram_directory.empty ())
                set_entry_text("sram_directory", SAME_AS_GAME);
            else
                set_entry_text("sram_directory", config->sram_directory.c_str ());
        }
    }
    else
    {
        config->sram_directory = new_sram_directory;
    }

    config->pad = pad;
    config->shortcut = shortcut;

    if (sound_needs_restart)
    {
        S9xPortSoundReinit();
    }

    if (gfx_needs_restart)
    {
        S9xReinitDisplay();
    }

    S9xDisplayReconfigure();
    S9xDisplayRefresh();

    S9xDeinitUpdate(top_level->last_width, top_level->last_height);

    top_level->configure_widgets();

    if (config->default_esc_behavior != ESC_TOGGLE_MENUBAR)
        top_level->leave_fullscreen_mode();
}

int Snes9xPreferences::combo_value(const std::string &driver_name)
{
    for (size_t i = 0; i < config->display_drivers.size(); i++)
    {
        if (config->display_drivers[i] == driver_name)
            return i;
    }

    return 0;
}

void Snes9xPreferences::show()
{
    move_settings_to_dialog();

    S9xGrabJoysticks();
    held_keys.clear();
    held_joystick.clear();
    device_choice.clear();
    pad_picture_lit = pad_picture_outlined = 0;
    pachinko_preview.reset();
    guint source_id = g_timeout_add(30, poll_joystick, (gpointer)this);
    // The tilt test box follows the keys, the stick or the motion sensor live.
    auto tilt_test_timer = Glib::signal_timeout().connect([this] {
        update_tilt_test();
        return true;
    }, 50);

    if (config->preferences_width > 0 && config->preferences_height > 0)
        resize (config->preferences_width, config->preferences_height);

    get_object<Gtk::Notebook>("display_notebook")->set_current_page(config->current_display_tab);

    auto dialog = Glib::RefPtr<Gtk::Dialog>::cast_static(window);

    for (bool close_dialog = false; !close_dialog; )
    {
        dialog->show();
        auto result = dialog->run();

        auto box = get_object<Gtk::Widget>("preferences_box");
        config->preferences_width = box->get_width();
        config->preferences_height = box->get_height();
        config->current_display_tab = get_object<Gtk::Notebook>("display_notebook")->get_current_page();

        switch (result)
        {
            case GTK_RESPONSE_OK:
                get_settings_from_dialog();
                config->save_config_file();
                close_dialog = true;
                dialog->hide();
                break;

            case GTK_RESPONSE_APPLY:
                get_settings_from_dialog();
                config->save_config_file();
                break;

            case GTK_RESPONSE_CANCEL:
            case GTK_RESPONSE_CLOSE:
            case GTK_RESPONSE_DELETE_EVENT:
                dialog->hide();
                close_dialog = true;
                break;

            default:
                break;
        }
    }

    g_source_remove(source_id);
    tilt_test_timer.disconnect();
    stop_rumble_test();
    S9xReleaseJoysticks();
}

void Snes9xPreferences::focus_next()
{
    int next = get_focused_binding() + 1;

    for (int i = 0; b_breaks[i] != -1; i++)
    {
        if (b_breaks[i] == next)
            next = -1;
    }
    // The Pachinko's row ends after its three entries
    if (pachinko_shown() && next == NUM_PACHINKO_LINKS)
        next = -1;

    if (next > 0)
        get_object<Gtk::Entry>(b_links[next].button_name)->grab_focus();
    else
        get_object<Gtk::Button>("cancel_button")->grab_focus();
}

void Snes9xPreferences::swap_with()
{
    int source_joypad = get_combo("control_combo");
    int dest_joypad = get_combo("joypad_to_swap_with");
    if (source_joypad == PACHINKO_SLOT)
        return;

    JoypadBinding tmp = pad[source_joypad];
    pad[source_joypad] = pad[dest_joypad];
    pad[dest_joypad] = tmp;

    bindings_to_dialog(source_joypad);
}

void Snes9xPreferences::reset_current_joypad()
{
    int joypad = get_combo("control_combo");

    for (unsigned int i = 0; i < NUM_JOYPAD_LINKS; i++)
    {
        pad[joypad].data[i].clear();
    }

    bindings_to_dialog(joypad);
}

void Snes9xPreferences::store_binding(const char *string, Binding binding)
{
    int current_joypad = get_combo("control_combo");
    Binding *pad_bindings = (Binding *)(&pad[current_joypad]);

    for (int i = 0; i < NUM_JOYPAD_LINKS; i++)
    {
        if (!strcmp(b_links[i].button_name, string))
        {
            pad_bindings[i] = binding;
        }
        else
        {
        }
    }

    for (int i = NUM_JOYPAD_LINKS; b_links[i].button_name; i++)
    {
        if (!strcmp(b_links[i].button_name, string))
        {
            shortcut[i - NUM_JOYPAD_LINKS] = binding;
        }
        else
        {
            if (shortcut[i - NUM_JOYPAD_LINKS] == binding)
            {
                shortcut[i - NUM_JOYPAD_LINKS].clear();
            }
        }
    }

    focus_next();

    bindings_to_dialog(get_combo("control_combo"));
}

int Snes9xPreferences::get_focused_binding()
{
    for (int i = 0; b_links[i].button_name; i++)
    {
        if (has_focus(b_links[i].button_name))
            return i;
    }

    return -1;
}

void Snes9xPreferences::clear_binding(const char *name)
{
    Binding unset;
    int i;

    for (i = 0; i < NUM_JOYPAD_LINKS; i++)
    {
        if (!strcmp(name, b_links[i].button_name))
        {
            int current_joypad = get_combo("control_combo");
            pad[current_joypad].data[i] = unset;
            break;
        }
    }
    if (i == NUM_JOYPAD_LINKS)
    {
        for (i = NUM_JOYPAD_LINKS; b_links[i].button_name; i++)
        {
            if (!strcmp(name, b_links[i].button_name))
            {
                shortcut[i - NUM_JOYPAD_LINKS] = unset;
                break;
            }
        }
    }

    if (b_links[i].button_name)
    {
        set_entry_text(b_links[i].button_name, unset.to_string(true));
    }
}

void Snes9xPreferences::bindings_to_dialog(int joypad)
{
    Binding *bindings = (Binding *)&pad[joypad].data;

    set_combo("control_combo", joypad);

    for (int i = 0; i < NUM_JOYPAD_LINKS; i++)
    {
        set_entry_text(b_links[i].button_name, bindings[i].to_string(true));
    }

    auto shortcut_names = &b_links[NUM_JOYPAD_LINKS];

    for (int i = 0; shortcut_names[i].button_name; i++)
    {
        set_entry_text(shortcut_names[i].button_name, shortcut[i].to_string(true));
    }

    show_pachinko_layout(joypad == PACHINKO_SLOT);
    update_device_combo();
}

bool Snes9xPreferences::pachinko_shown()
{
    return get_combo("control_combo") == PACHINKO_SLOT;
}

// The picture part a b_links joypad entry stands for on the row shown.
int Snes9xPreferences::link_button(int link)
{
    if (pachinko_shown())
        return link >= 0 && link < NUM_PACHINKO_LINKS ? kPachinkoLinkButtons[link] : 0;
    return link >= 0 && link < NUM_JOYPAD_LINKS ? kLinkButtons[link] : 0;
}

// The Pachinko's row: three entries relabelled, the rest of the pad and its turbo page hidden.
void Snes9xPreferences::show_pachinko_layout(bool pachinko)
{
    const Glib::ustring names[NUM_PACHINKO_LINKS] = { _("Stronger"), _("Weaker"), _("Stop") };
    for (int i = 0; i < NUM_PACHINKO_LINKS; i++)
        get_object<Gtk::Label>(kPachinkoLabels[i])->set_label(pachinko ? names[i] : pad_label_text[i]);

    for (const char *name : { "label19", "label20", "label21", "b_right", "b_start", "b_select", "table3" })
        get_object<Gtk::Widget>(name)->set_visible(!pachinko);
    get_object<Gtk::Notebook>("notebook2")->get_nth_page(1)->set_visible(!pachinko);
    get_object<Gtk::Widget>("swap_with")->set_sensitive(!pachinko);
    get_object<Gtk::Widget>("joypad_to_swap_with")->set_sensitive(!pachinko);
    if (pachinko_note)
        pachinko_note->set_visible(pachinko);

    pad_picture_lit = pad_picture_outlined = pad_picture_hover = 0;
    get_object<Gtk::DrawingArea>("pad_picture")->queue_draw();
}

// The connected controllers, preselecting the joypad's pick, else the device its
// bindings use, else the one numbered like it. Auto-Assign needs one SDL knows.
void Snes9xPreferences::update_device_combo()
{
    auto combo = get_object<Gtk::ComboBoxText>("joypad_device");
    if (combo->property_popup_shown())
        return;

    const auto devices = config->joysticks.device_list();
    const int joypad = get_combo("control_combo");
    updating_device_combo = true;

    if (devices != listed_devices || !combo->get_model()->children().size())
    {
        combo->remove_all();
        for (auto &device : devices)
            combo->append(device.name);
        if (devices.empty())
            combo->append(_("No device detected"));
        listed_devices = devices;
    }

    int prefer = device_choice.contains(joypad) ? device_choice[joypad] : -1;
    for (int i = 0; prefer < 0 && i < kMainLinks; i++)
        if (pad[joypad].data[i].is_joy())
            prefer = pad[joypad].data[i].get_device() - 1;
    if (prefer < 0)
        prefer = joypad;

    int row = 0;
    for (size_t i = 0; i < devices.size(); i++)
        if (devices[i].joynum == prefer)
            row = i;
    combo->set_active(row);
    combo->set_sensitive(!devices.empty());
    get_object<Gtk::Widget>("auto_assign")->set_sensitive(!devices.empty() && devices[row].is_gamepad);

    updating_device_combo = false;
    update_rumble_test_buttons();
}

// From the joystick poll: a controller plugged in or out.
void Snes9xPreferences::refresh_device_combo()
{
    if (config->joysticks.device_list() != listed_devices)
        update_device_combo();
}

// Binds the chosen controller's buttons as win32's and Qt's Auto-Assign do.
// The joypad keeps its binding for a button the pad lacks.
void Snes9xPreferences::auto_assign_joypad()
{
    const int row = get_object<Gtk::ComboBoxText>("joypad_device")->get_active_row_number();
    if (row < 0 || row >= (int)listed_devices.size())
        return;
    const JoyDevice *device = config->joysticks.find(listed_devices[row].joynum);
    if (!device || device->gamepad_mapping.empty())
        return;

    const int joypad = get_combo("control_combo");
    auto bindings = device->gamepad_bindings(config->joystick_threshold);

    // The Pachinko: the shoulders (b_r, b_l) turn the dial, A (where its own button reads) is Stop
    const int pachinko_from[NUM_PACHINKO_LINKS] = { 11, 10, 6 };
    const int count = joypad == PACHINKO_SLOT ? NUM_PACHINKO_LINKS : kMainLinks;
    for (int i = 0; i < count; i++)
    {
        Binding from = bindings[joypad == PACHINKO_SLOT ? pachinko_from[i] : i];
        if (!from.hex())
            continue;
        pad[joypad].data[i] = from;

        // As store_binding: an input drives a button or a shortcut, not both
        for (auto &s : shortcut)
            if (s == from)
                s.clear();
    }

    bindings_to_dialog(joypad);
    update_pad_picture();
}

void Snes9xPreferences::calibration_dialog()
{
    config->joysticks.register_centers();
    auto dialog = Gtk::MessageDialog(_("Current joystick centers have been saved."));
    dialog.set_title(_("Calibration Complete"));
    dialog.run();
    dialog.hide();
}

void Snes9xPreferences::build_pad_style_menu()
{
    const char *const names[S9X_PADPIC_NUM_STYLES] = {
        _("USA Controller"), _("European Controller"), _("Japanese Controller")
    };
    Gtk::RadioMenuItem::Group group;
    for (int i = 0; i < S9X_PADPIC_NUM_STYLES; i++)
    {
        pad_style_items[i] = Gtk::manage(new Gtk::RadioMenuItem(group, names[i]));
        pad_style_items[i]->signal_toggled().connect([&, i] {
            if (syncing_pad_style || !pad_style_items[i]->get_active())
                return;
            config->pad_picture_style = i;
            get_object<Gtk::DrawingArea>("pad_picture")->queue_draw();
        });
        pad_style_menu.append(*pad_style_items[i]);
    }
    pad_style_menu.attach_to_widget(*get_object<Gtk::DrawingArea>("pad_picture").get());
    pad_style_menu.show_all();
}

void Snes9xPreferences::track_joystick(const Binding &binding, bool pressed)
{
    auto it = std::find(held_joystick.begin(), held_joystick.end(), binding);
    if (pressed && it == held_joystick.end())
        held_joystick.push_back(binding);
    else if (!pressed && it != held_joystick.end())
        held_joystick.erase(it);
}

bool Snes9xPreferences::bound_on_current_pad(const Binding &binding)
{
    const int joypad = get_combo("control_combo");
    if (joypad < 0 || joypad > PACHINKO_SLOT)
        return false;
    for (const Binding &b : pad[joypad].data)
        if (b.value && b == binding)
            return true;
    return false;
}

int Snes9xPreferences::pad_picture_held()
{
    const int joypad = get_combo("control_combo");
    if (joypad < 0 || joypad > PACHINKO_SLOT)
        return 0;
    int lit = 0;
    for (int i = 0; i < NUM_JOYPAD_LINKS; i++)
    {
        const Binding &b = pad[joypad].data[i];
        if (!b.value)
            continue;
        bool held = std::find(held_joystick.begin(), held_joystick.end(), b) != held_joystick.end();
        for (auto &key : held_keys)
            held = held || key.second == b;
        if (held)
            lit |= link_button(i);
    }
    return lit;
}

// The button of the entry being edited.
int Snes9xPreferences::pad_picture_marked()
{
    const int focus = get_focused_binding();
    return focus >= 0 && focus < NUM_JOYPAD_LINKS ? link_button(focus) : 0;
}

// From the joypad poll: redraw when the held or edited buttons change.
void Snes9xPreferences::update_pad_picture()
{
    if (get_object<Gtk::Notebook>("preferences_notebook")->get_current_page() != kJoypadPage)
        return;
    const int lit = pad_picture_held(), outlined = pad_picture_marked();
    const bool turned = pachinko_shown() && pachinko_preview.turn(lit);
    if (lit == pad_picture_lit && outlined == pad_picture_outlined && !turned)
        return;
    pad_picture_lit = lit;
    pad_picture_outlined = outlined;
    get_object<Gtk::DrawingArea>("pad_picture")->queue_draw();
}

// The picture sits centred along the top of its area.
int Snes9xPreferences::pad_picture_button_at(double x, double y)
{
    const bool pachinko = pachinko_shown();
    const int pw = pachinko ? S9X_PACHINKOPIC_WIDTH : S9X_PADPIC_WIDTH, ph = pachinko ? S9X_PACHINKOPIC_HEIGHT : S9X_PADPIC_HEIGHT;
    const int width = get_object<Gtk::DrawingArea>("pad_picture")->get_allocated_width();
    const float s = pad_picture_scale(width, pw);
    const double left = (width - pw * s) / 2;
    if (s <= 0 || x < left || x >= left + pw * s || y < 0 || y >= ph * s)
        return 0;
    return pachinko ? S9xPachinkoPictureButtonAt((x - left) / s, y / s, PACHPIC_ALL)
                    : S9xPadPictureButtonAt((x - left) / s, y / s, PADPIC_ALL);
}

void Snes9xPreferences::set_pad_picture_hover(int button)
{
    if (button == pad_picture_hover)
        return;
    pad_picture_hover = button;
    auto area = get_object<Gtk::DrawingArea>("pad_picture");
    if (auto gdk_window = area->get_window())
    {
        if (button)
            gdk_window->set_cursor(Gdk::Cursor::create(area->get_display(), "pointer"));
        else
            gdk_window->set_cursor();
    }
    area->queue_draw();
}

bool Snes9xPreferences::draw_pad_picture(const Cairo::RefPtr<Cairo::Context> &cr)
{
    auto area = get_object<Gtk::DrawingArea>("pad_picture");
    const bool pachinko = pachinko_shown();
    const int pw = pachinko ? S9X_PACHINKOPIC_WIDTH : S9X_PADPIC_WIDTH, ph = pachinko ? S9X_PACHINKOPIC_HEIGHT : S9X_PADPIC_HEIGHT;
    const int width = area->get_allocated_width();
    const int sf = std::max(1, area->get_scale_factor());
    const float s = pad_picture_scale(width, pw);
    const int w = (int)std::lround(pw * s * sf), h = (int)std::lround(ph * s * sf);
    if (w <= 0 || h <= 0)
        return true;

    // The style's picture (or the Pachinko's) in device pixels, kept until the size, style or theme changes.
    const int style = std::clamp(config->pad_picture_style, 0, S9X_PADPIC_NUM_STYLES - 1);
    const int picture = pachinko ? S9X_PADPIC_NUM_STYLES : style;
    const Gdk::RGBA text = area->get_style_context()->get_color(area->get_state_flags());
    const uint32_t label = (uint32_t)std::lround(text.get_red() * 255) << 16 |
                           (uint32_t)std::lround(text.get_green() * 255) << 8 | (uint32_t)std::lround(text.get_blue() * 255);
    if (!pad_picture_base || pad_picture_base_style != picture || pad_picture_base_label != label ||
        pad_picture_base->get_width() != w || pad_picture_base->get_height() != h)
    {
        const unsigned char *const pictures[S9X_PADPIC_NUM_STYLES + 1] = { pad_usa, pad_eur, pad_sfc, pad_pachinko };
        const int sizes[S9X_PADPIC_NUM_STYLES + 1] = { pad_usa_size, pad_eur_size, pad_sfc_size, pad_pachinko_size };
        auto loader = Gdk::PixbufLoader::create();
        loader->write(pictures[picture], sizes[picture]);
        loader->close();
        auto pixbuf = loader->get_pixbuf();

        // The pad's surround cleared at full size (the Pachinko's is transparent already), then scaled
        auto full = Cairo::ImageSurface::create(Cairo::FORMAT_ARGB32, pw, ph);
        full->flush();
        unsigned char *data = full->get_data();
        const int stride = full->get_stride();
        const guint8 *pixels = pixbuf->get_pixels();
        const int rowstride = pixbuf->get_rowstride(), channels = pixbuf->get_n_channels();
        for (int y = 0; y < ph; y++)
        {
            uint32_t *row = (uint32_t *)(data + (size_t)y * stride);
            const guint8 *p = pixels + (size_t)y * rowstride;
            for (int x = 0; x < pw; x++, p += channels)
            {
                if (!pachinko)
                {
                    row[x] = (p[0] << 16) | (p[1] << 8) | p[2];
                    continue;
                }
                const uint32_t a = channels == 4 ? p[3] : 255;	// Cairo wants it premultiplied
                row[x] = (a << 24) | ((p[0] * a / 255) << 16) | ((p[1] * a / 255) << 8) | (p[2] * a / 255);
            }
        }
        if (!pachinko)
            S9xPadPictureMatte((uint32_t *)data, stride / 4, label);
        full->mark_dirty();

        pad_picture_base = Cairo::ImageSurface::create(Cairo::FORMAT_ARGB32, w, h);
        auto scaler = Cairo::Context::create(pad_picture_base);
        scaler->scale((double)w / pw, (double)h / ph);
        scaler->set_source(full, 0, 0);
        cairo_pattern_set_filter(cairo_get_source(scaler->cobj()), CAIRO_FILTER_GOOD);
        scaler->paint();
        pad_picture_base->flush();
        pad_picture_base_style = picture;
        pad_picture_base_label = label;
    }

    auto shown = Cairo::ImageSurface::create(Cairo::FORMAT_ARGB32, w, h);
    shown->flush();
    memcpy(shown->get_data(), pad_picture_base->get_data(), (size_t)shown->get_stride() * h);
    if (pachinko)
    {
        S9xPachinkoPictureDraw((uint32_t *)shown->get_data(), w, h, shown->get_stride() / 4, s * sf,
                               pad_picture_lit, pad_picture_outlined | pad_picture_hover, true);
        S9xPachinkoPictureDrawPower((uint32_t *)shown->get_data(), w, h, shown->get_stride() / 4, s * sf,
                                    pachinko_preview.power(), true);
    }
    else
        S9xPadPictureDraw((uint32_t *)shown->get_data(), w, h, shown->get_stride() / 4, s * sf, style,
                          pad_picture_lit, pad_picture_outlined | pad_picture_hover, true);
    shown->mark_dirty();
    cairo_surface_set_device_scale(shown->cobj(), sf, sf);
    const double left = (width - w / (double)sf) / 2;
    cr->set_source(shown, left, 0);
    cr->paint();
    if (!pachinko)
        return true;

    // The power as text in the picture's top-left corner, coloured as the gauge
    Cairo::FontExtents extents;
    cr->select_font_face("Sans", Cairo::FONT_SLANT_NORMAL, Cairo::FONT_WEIGHT_BOLD);
    cr->set_font_size(S9X_PACHINKOPIC_LABEL_SIZE * s);
    cr->get_font_extents(extents);
    double y = S9X_PACHINKOPIC_POWER_Y * s + extents.ascent;
    cr->set_source_rgba(text.get_red(), text.get_green(), text.get_blue(), 0.7);
    cr->move_to(left + S9X_PACHINKOPIC_POWER_X * s, y);
    cr->show_text("POWER");
    y += extents.descent;

    const uint32_t colour = S9xPachinkoPowerColour(pachinko_preview.power());
    cr->set_font_size(S9X_PACHINKOPIC_VALUE_SIZE * s);
    cr->get_font_extents(extents);
    cr->set_source_rgb((colour >> 16) / 255.0, ((colour >> 8) & 0xff) / 255.0, (colour & 0xff) / 255.0);
    cr->move_to(left + S9X_PACHINKOPIC_POWER_X * s, y + extents.ascent);
    cr->show_text(std::to_string(pachinko_preview.percent()) + "%");
    return true;
}


void Snes9xPreferences::build_emulation_extras()
{
    // Speed Control: a fast-forward cap per system.
    auto speed_box = get_object<Gtk::Box>("vbox4");
    const char *ff_labels[2] = { _("Fast-forward (SNES):"), _("Fast-forward (Game Boy):") };
    for (int i = 0; i < 2; i++)
    {
        auto row = setting_row(speed_box.get(), ff_labels[i]);
        ff_speed_scale[i] = setting_slider(0, kFFSpeedLast, 1);
        ff_speed_label[i] = Gtk::manage(new Gtk::Label());
        row->pack_start(*ff_speed_scale[i], Gtk::PACK_SHRINK);
        row->pack_start(*ff_speed_label[i], Gtk::PACK_SHRINK);
        ff_speed_scale[i]->signal_value_changed().connect([this, i] {
            const int stop = (int)lround(ff_speed_scale[i]->get_value());
            ff_speed_label[i]->set_text(ff_speed_text(stop));
        });
        ff_speed_scale[i]->set_tooltip_text(_("How fast fast-forward runs, at most. Unlimited runs as fast as the computer can."));
        row->show_all();
    }

    auto page = get_object<Gtk::Box>("vbox11");

    // Game Boy tilt (Kirby Tilt 'n' Tumble, Command Master): what tilts it besides the keys, and how far.
    auto tilt_box = setting_frame(page.get(), _("Tilt"));
    page->reorder_child(*tilt_box->get_parent(), 1);   // under Speed Control, as on win32

    auto row = setting_row(tilt_box, _("Tilt mode (GBC):"));
    tilt_mode_combo = Gtk::manage(new Gtk::ComboBoxText());
    for (const char *mode : { _("Keys only"), _("Analog stick"), _("Motion controls") })
        tilt_mode_combo->append(mode);
    tilt_mode_combo->set_tooltip_text(_("What tilts carts with a tilt sensor besides the tilt hotkeys: a gamepad's left stick or its motion sensor"));
    row->pack_start(*tilt_mode_combo, Gtk::PACK_SHRINK);
    tilt_mode_combo->signal_changed().connect([this] {
        if (!showing_tilt_mode && tilt_mode_combo->get_active_row_number() >= 0)
            show_tilt_mode(tilt_mode_combo->get_active_row_number());
    });

    row = setting_row(tilt_box, _("Tilt sensitivity (GBC):"));
    tilt_sens_scale = setting_slider(10, 200, 5);
    tilt_sens_label = Gtk::manage(new Gtk::Label());
    row->pack_start(*tilt_sens_scale, Gtk::PACK_SHRINK);
    row->pack_start(*tilt_sens_label, Gtk::PACK_SHRINK);
    tilt_sens_scale->set_tooltip_text(_("How far the listed mode tilts the console, in percent of 1 g"));
    tilt_sens_scale->signal_value_changed().connect([this] {
        // 10-200% of 1 g in 5% steps
        const int v = std::clamp((int)lround(tilt_sens_scale->get_value() / 5) * 5, 10, 200);
        if (!showing_tilt_mode)
            tilt_dialog_sens[tilt_dialog_mode] = v;
        tilt_sens_label->set_text(std::to_string(v) + "%");
    });

    row = setting_row(tilt_box, _("Tilt test (GBC):"));
    tilt_test_entry = Gtk::manage(new Gtk::Entry());
    tilt_test_entry->set_editable(false);
    tilt_test_entry->set_width_chars(34);
    tilt_test_hint = Gtk::manage(new Gtk::Label());
    row->pack_start(*tilt_test_entry, Gtk::PACK_SHRINK);
    row->pack_start(*tilt_test_hint, Gtk::PACK_SHRINK);
    tilt_test_entry->signal_focus_out_event().connect([this](GdkEventFocus *) {
        tilt_test_keys.clear();
        return false;
    });

    // Toggle backdrop: the colors its hotkey steps through, in order.
    auto backdrop_box = setting_frame(page.get(), _("Toggle backdrop"));
    auto hbox = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 10));
    backdrop_box->pack_start(*hbox, Gtk::PACK_SHRINK);

    const BackdropColumns &columns = backdrop_columns();
    backdrop_store = Gtk::ListStore::create(columns);
    backdrop_view = Gtk::manage(new Gtk::TreeView(backdrop_store));
    backdrop_view->set_headers_visible(false);
    backdrop_view->set_reorderable(true);
    auto toggle = Gtk::manage(new Gtk::CellRendererToggle());
    const int toggle_column = backdrop_view->append_column("", *toggle) - 1;
    backdrop_view->get_column(toggle_column)->add_attribute(toggle->property_active(), columns.on);
    backdrop_view->get_column(toggle_column)->add_attribute(toggle->property_sensitive(), columns.movable);
    toggle->signal_toggled().connect([this](const Glib::ustring &path) {
        auto iter = backdrop_store->get_iter(path);
        if (!iter)
            return;
        const bool movable = (*iter)[backdrop_columns().movable];
        const bool on = (*iter)[backdrop_columns().on];
        if (movable)
            (*iter)[backdrop_columns().on] = !on;
    });
    backdrop_view->append_column("", columns.swatch);
    backdrop_view->append_column("", columns.name);
    // A drag may move Game's Own; it goes back on top once the drop is done.
    backdrop_store->signal_row_deleted().connect([this](const Gtk::TreeModel::Path &) {
        if (pin_backdrop_queued)
            return;
        pin_backdrop_queued = true;
        Glib::signal_idle().connect_once([this] {
            pin_backdrop_queued = false;
            pin_game_own_backdrop();
        });
    });
    hbox->pack_start(*backdrop_view, Gtk::PACK_SHRINK);

    auto buttons = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 5));
    auto up = Gtk::manage(new Gtk::Button(_("_Up"), true));
    auto down = Gtk::manage(new Gtk::Button(_("_Down"), true));
    auto reset = Gtk::manage(new Gtk::Button(_("_Reset"), true));
    up->signal_clicked().connect([this] { move_backdrop_row(-1); });
    down->signal_clicked().connect([this] { move_backdrop_row(1); });
    reset->signal_clicked().connect([this] { fill_backdrop_cycle(backdrop_store, S9xDefaultBackdropCycle()); });
    for (auto button : { up, down, reset })
        buttons->pack_start(*button, Gtk::PACK_SHRINK);
    hbox->pack_start(*buttons, Gtk::PACK_SHRINK);

    auto hint = Gtk::manage(new Gtk::Label(_("The hotkey steps through the ticked colors in this order. Drag or use Up/Down to reorder.")));
    hint->set_line_wrap(true);
    hint->set_max_width_chars(30);
    hint->set_xalign(0.0);
    hint->set_valign(Gtk::ALIGN_START);
    hbox->pack_start(*hint, Gtk::PACK_SHRINK);

    // Only what was built here: the page hides some of its own rows on purpose.
    tilt_box->get_parent()->show_all();
    backdrop_box->get_parent()->show_all();
}

// The slider edits the listed mode's sensitivity.
void Snes9xPreferences::show_tilt_mode(int mode)
{
    tilt_dialog_mode = std::clamp(mode, 0, 2);
    showing_tilt_mode = true;
    tilt_mode_combo->set_active(tilt_dialog_mode);
    tilt_sens_scale->set_value(tilt_dialog_sens[tilt_dialog_mode]);
    tilt_sens_label->set_text(std::to_string(tilt_dialog_sens[tilt_dialog_mode]) + "%");
    showing_tilt_mode = false;
}

// The tilt hotkeys held now: keys typed into the test box and joystick buttons, as this dialog binds them.
unsigned Snes9xPreferences::tilt_test_keys_held()
{
    static const char *const names[4] = { "b_gb_tilt_left", "b_gb_tilt_right", "b_gb_tilt_up", "b_gb_tilt_down" };
    unsigned dirs = 0;
    for (int t = 0; t < 4; t++)
        for (int i = NUM_JOYPAD_LINKS; b_links[i].button_name; i++)
        {
            if (strcmp(b_links[i].button_name, names[t]))
                continue;
            Binding &bound = shortcut[i - NUM_JOYPAD_LINKS];
            if (!bound.value)
                break;
            for (auto &key : tilt_test_keys)
                if (key.second == bound)
                    dirs |= 1u << t;
            for (auto &button : held_joystick)
                if (button == bound)
                    dirs |= 1u << t;
            break;
        }
    return dirs;
}

// The tilt test box: the tilt the listed mode holds the console at right now, at the
// slider's sensitivity, in g and as the word the cart's sensor reads.
void Snes9xPreferences::update_tilt_test()
{
    float ax = 0.0f, ay = 0.0f;
    int source = S9X_GB_TILT_SRC_KEYS;
    const char *hint = _("Click the box, then hold tilt keys.");
    if (tilt_dialog_mode == 1)
    {
        if (S9xTiltStick(&ax, &ay))
        {
            source = S9X_GB_TILT_SRC_STICK;
            hint = _("Push the left stick.");
        }
        else
            hint = _("No gamepad found.");
    }
    else if (tilt_dialog_mode == 2)
    {
        if (S9xTiltMotion(&ax, &ay))
        {
            source = S9X_GB_TILT_SRC_MOTION;
            hint = _("Tilt the controller.");
        }
        else
            hint = _("No motion sensor found.");
    }

    float x, y;
    S9xSGBTiltTarget(tilt_test_keys_held(), tilt_dialog_sens[0], source, ax, ay, tilt_dialog_sens[tilt_dialog_mode], &x, &y);
    char text[96];
    snprintf(text, sizeof(text), "X %+.2f g (%04X)   Y %+.2f g (%04X)", x, S9xSGBTiltSensorWord(x), y, S9xSGBTiltSensorWord(y));
    // only on a change, so the boxes don't flicker
    if (tilt_test_entry->get_text() != text)
        tilt_test_entry->set_text(text);
    if (tilt_test_hint->get_text() != hint)
        tilt_test_hint->set_text(hint);
}

// Row 0 (Game's Own) never moves.
void Snes9xPreferences::move_backdrop_row(int delta)
{
    auto selected = backdrop_view->get_selection()->get_selected();
    if (!selected)
        return;
    const int from = backdrop_store->get_path(selected)[0];
    const int to = from + delta;
    if (from < 1 || to < 1 || to >= S9X_BACKDROP_STEPS)
        return;
    auto other = backdrop_store->get_iter(Gtk::TreeModel::Path(std::to_string(to)));
    backdrop_store->iter_swap(selected, other);
    backdrop_view->get_selection()->select(selected);
}

void Snes9xPreferences::pin_game_own_backdrop()
{
    const BackdropColumns &columns = backdrop_columns();
    for (auto iter = backdrop_store->children().begin(); iter; ++iter)
    {
        const int step = (*iter)[columns.step];
        if (step == 0)
        {
            if (iter != backdrop_store->children().begin())
                backdrop_store->move(iter, backdrop_store->children().begin());
            return;
        }
    }
}

// ------------------------------------------------------------ Joypad page: Test Rumble

void Snes9xPreferences::build_rumble_test()
{
    // After Auto-Assign: both motors at full strength for half a second, or L / R alone
    // to show which side each motor is on. Shown for a device that reports rumble,
    // whatever Input -> Rumble (Shake) -> Enable says (that still gates in-game rumble).
    auto device_box = get_object<Gtk::Box>("device_box");
    const char *labels[3] = { _("Test Rumble"), "L", "R" };
    for (int i = 0; i < 3; i++)
    {
        rumble_buttons[i] = Gtk::manage(new Gtk::Button(labels[i]));
        rumble_buttons[i]->set_no_show_all(true);
        rumble_buttons[i]->signal_clicked().connect([this, i] { run_rumble_test(i != 2, i != 1); });
        device_box->pack_start(*rumble_buttons[i], Gtk::PACK_SHRINK);
    }
    rumble_buttons[1]->set_tooltip_text(_("The left motor alone"));
    rumble_buttons[2]->set_tooltip_text(_("The right motor alone"));

    // The status line, selectable so a failure's details can be copied.
    rumble_status = Gtk::manage(new Gtk::Label());
    rumble_status->set_selectable(true);
    rumble_status->set_line_wrap(true);
    rumble_status->set_xalign(0.0);
    rumble_status->set_margin_start(5);
    auto parent = dynamic_cast<Gtk::Box *>(device_box->get_parent());
    if (parent)
    {
        parent->pack_start(*rumble_status, Gtk::PACK_SHRINK);
        int position = 0;
        for (auto child : parent->get_children())
        {
            if (child == device_box.get())
                break;
            position++;
        }
        parent->reorder_child(*rumble_status, position + 1);
        rumble_status->show();
    }
}

// The device picked in the device list, as a joynum; -1 for none.
int Snes9xPreferences::picked_device()
{
    const int row = get_object<Gtk::ComboBoxText>("joypad_device")->get_active_row_number();
    if (row < 0 || row >= (int)listed_devices.size())
        return -1;
    return listed_devices[row].joynum;
}

void Snes9xPreferences::update_rumble_test_buttons()
{
    if (!rumble_status)
        return;
    const int joynum = picked_device();
    const bool has = joynum >= 0 && S9xJoystickHasRumble(joynum);
    for (auto button : rumble_buttons)
        button->set_visible(has);
    // The status line is rewritten only when the device changes, so a test result stays up.
    if (joynum == rumble_status_joynum && has == rumble_status_has)
        return;
    rumble_status_joynum = joynum;
    rumble_status_has = has;
    rumble_status->set_text((joynum >= 0 && !has) ? _("This device reports no rumble support.") : "");
}

void Snes9xPreferences::run_rumble_test(bool left, bool right)
{
    const int joynum = picked_device();
    if (joynum < 0)
        return;
    stop_rumble_test();
    const std::string error = S9xTestRumble(joynum, left, right);
    const char *which = left && !right ? " (left motor)" : right && !left ? " (right motor)" : "";
    std::string name;
    for (auto &device : listed_devices)
        if (device.joynum == joynum)
            name = device.name;
    rumble_status->set_text(name + ": " + (error.empty() ? std::string("rumble sent") + which : error));
    if (error.empty())
    {
        rumble_test_joynum = joynum;
        rumble_test_timer = Glib::signal_timeout().connect([this] {
            stop_rumble_test();
            return false;
        }, 500);
    }
}

void Snes9xPreferences::stop_rumble_test()
{
    rumble_test_timer.disconnect();
    if (rumble_test_joynum >= 0)
        S9xStopRumbleTest(rumble_test_joynum);
    rumble_test_joynum = -1;
}
