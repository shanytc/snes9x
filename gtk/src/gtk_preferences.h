/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#pragma once
#include "gtk_compat.h"
#include "gtk_s9x.h"
#include "gtk_builder_window.h"
#include "padpicture.h"
#include <map>
#include <vector>

void snes9x_preferences_create(Snes9xConfig *config);
void snes9x_preferences_open(Snes9xWindow *window, int page = -1);

class Snes9xPreferences final : public GtkBuilderWindow
{
  public:
    explicit Snes9xPreferences(Snes9xConfig *config);
    void show();
    void bindings_to_dialog(int joypad);
    int get_focused_binding();
    void store_binding(const char *string, Binding binding);
    int combo_value(const std::string &driver_name);
    void focus_next();
    void swap_with();
    void clear_binding(const char *name);
    void reset_current_joypad();
    void load_ntsc_settings();
    void store_ntsc_settings();
    void calibration_dialog();
    void connect_signals();
    void input_rate_changed();
    void update_sgb_volume_enable_state();
    void update_gb_blend_enable_state();
    void populate_gb_cameras();
    void update_gb_camera_enable_state();
    bool key_pressed(GdkEventKey *event);
    bool key_released(GdkEventKey *event);
    void shader_select();
    void game_data_browse(const std::string &folder);
    void about_dialog();

    Snes9xConfig *config;
    bool awaiting_key;
    bool polling_joystick;
    // Track the Regular slider's value so it can drag the per-source SGB
    // sliders by the same delta. Mirrors the Win32 dialog's behavior.
    int prev_regular_volume = 100;
    bool suppress_volume_sync = false;
    std::array<JoypadBinding, NUM_JOYPADS + 1> pad;  // + the Sunsoft Pachinko (PACHINKO_SLOT)
    std::array<Binding, NUM_EMU_LINKS> shortcut;

    // The joypad page's pad picture: held buttons lit, the hovered and edited ones ringed.
    void track_joystick(const Binding &binding, bool pressed);
    void update_pad_picture();
    std::vector<Binding> held_joystick;

    // The joypad page's device row, as win32's: the controller Auto-Assign maps.
    void update_device_combo();
    void refresh_device_combo();
    void auto_assign_joypad();

  private:
    bool draw_pad_picture(const Cairo::RefPtr<Cairo::Context> &cr);
    bool bound_on_current_pad(const Binding &binding);
    int pad_picture_held();
    int pad_picture_marked();
    int pad_picture_button_at(double x, double y);
    void set_pad_picture_hover(int button);
    void build_pad_style_menu();
    bool pachinko_shown();
    int link_button(int link);
    void show_pachinko_layout(bool pachinko);

    // The Sunsoft Pachinko's row: its note, and the pad labels its three entries borrow.
    Gtk::Label *pachinko_note = nullptr;
    Glib::ustring pad_label_text[NUM_PACHINKO_LINKS];
    S9xPachinkoPreview pachinko_preview;	// its power gauge, from 0 each time Preferences opens

    std::map<guint16, Binding> held_keys;	// by hardware keycode
    int pad_picture_lit = 0;
    int pad_picture_outlined = 0;
    int pad_picture_hover = 0;
    Cairo::RefPtr<Cairo::ImageSurface> pad_picture_base;	// scaled to the area, unlit
    int pad_picture_base_style = -1;
    uint32_t pad_picture_base_label = 0;	// the theme's text colour, for the L and R labels
    Gtk::Menu pad_style_menu;
    Gtk::RadioMenuItem *pad_style_items[3] = {};
    bool syncing_pad_style = false;
    std::map<int, int> device_choice;	// joypad -> the device picked for it while the dialog is open
    std::vector<JoyDeviceEntry> listed_devices;
    bool updating_device_combo = false;

    // Emulation page, built in code as win32's Emulator Settings has them: the
    // fast-forward caps, the Game Boy tilt rows and Toggle backdrop's cycle.
    void build_emulation_extras();
    void show_tilt_mode(int mode);
    void update_tilt_test();
    unsigned tilt_test_keys_held();
    void move_backdrop_row(int delta);
    void pin_game_own_backdrop();
    Gtk::Scale *ff_speed_scale[2] = {};       // SNES, Game Boy
    Gtk::Label *ff_speed_label[2] = {};
    Gtk::ComboBoxText *tilt_mode_combo = nullptr;
    Gtk::Scale *tilt_sens_scale = nullptr;
    Gtk::Label *tilt_sens_label = nullptr;
    Gtk::Entry *tilt_test_entry = nullptr;
    Gtk::Label *tilt_test_hint = nullptr;
    int tilt_dialog_sens[3] = { 100, 100, 100 };   // each mode's sensitivity until OK
    int tilt_dialog_mode = 0;
    bool showing_tilt_mode = false;
    std::map<guint16, Binding> tilt_test_keys;     // held in the tilt test box, by hardware keycode
    Gtk::TreeView *backdrop_view = nullptr;
    Glib::RefPtr<Gtk::ListStore> backdrop_store;
    bool pin_backdrop_queued = false;

    // Joypad page: Test Rumble, L and R for the device picked, and what the test did.
    void build_rumble_test();
    void update_rumble_test_buttons();
    void run_rumble_test(bool left, bool right);
    void stop_rumble_test();
    int picked_device();
    Gtk::Button *rumble_buttons[3] = {};      // both motors, left, right
    Gtk::Label *rumble_status = nullptr;
    int rumble_status_joynum = -2;             // the status line is rewritten only when the device changes
    bool rumble_status_has = false;
    int rumble_test_joynum = -1;               // the device now shaking
    sigc::connection rumble_test_timer;

    void get_settings_from_dialog();
    void move_settings_to_dialog();
    Glib::ustring format_sound_input_rate_value(double);
};