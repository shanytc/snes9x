/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#pragma once
#include "gtk_control.h"
#include "filter/snes_ntsc.h"

#include <X11/extensions/Xrandr.h>
#include <string>
#include <array>

enum {
    HIRES_MERGE = 0,
    HIRES_NORMAL = 1,
    HIRES_SCALE = 2
};

enum {
    ESC_TOGGLE_MENUBAR = 0,
    ESC_EXIT_FULLSCREEN = 1,
    ESC_EXIT_SNES9X = 2
};

enum {
    THROTTLE_TIMER = 0,
    THROTTLE_TIMER_FRAMESKIP = 1,
    THROTTLE_SOUND_SYNC = 2,
    THROTTLE_NONE = 3
};

enum {
    SPLASH_IMAGE_BLACK = 0,
    SPLASH_IMAGE_SMTPE = 1,
    SPLASH_IMAGE_PATTERN = 2,
    SPLASH_IMAGE_BLUE = 3,
    SPLASH_IMAGE_COMBO = 4,
    SPLASH_IMAGE_STARFIELD = 5,
    SPLASH_IMAGE_SNOW = 6
};

class Snes9xConfig
{
  public:
    Snes9xConfig();
    ~Snes9xConfig();
    int load_config_file();
    int save_config_file();
    int load_defaults();
    void rebind_keys();

    /* Screen options */
    bool full_screen_on_open;
    bool change_display_resolution;
    bool fullscreen;
    bool ui_visible;
    int default_esc_behavior;
    bool prevent_screensaver;
    int xrr_index;
    bool scale_to_fit;
    bool maintain_aspect_ratio;
    int aspect_ratio;
    int scale_method;
    int hires_scale_method;
    bool overscan;
    /* win32's "Blend Hi-Res Images": horizontally blend 512-wide hi-res frames
       before the software filter. */
    bool blend_hires;
    bool multithreading;
    int hires_effect;
    bool force_inverted_byte_order;
    int splash_image;
    bool auto_vrr;
    int osd_size;

    snes_ntsc_setup_t ntsc_setup;
    int ntsc_format;
    float ntsc_hue;
    float ntsc_saturation;
    float ntsc_contrast;
    float ntsc_brightness;
    float ntsc_sharpness;
    float ntsc_artifacts;
    float ntsc_gamma;
    float ntsc_resolution;
    float ntsc_fringing;
    float ntsc_bleed;
    float ntsc_merge_fields;
    int ntsc_scanline_intensity;
    int scanline_filter_intensity;
    std::string display_driver;
    bool allow_opengl;
    bool allow_xv;
    bool allow_xrandr;

    /* Data options */
    int save_sram_after_secs;
    std::string sram_directory;
    std::string savestate_directory;
    std::string cheat_directory;
    std::string profile_directory; // empty: get_config_dir()/profiles
    std::string patch_directory;
    std::string export_directory;
    std::string bios_directory;
    std::string last_directory;
    std::string last_shader_directory;

    /* Tools > Lua Scripting editor */
    std::string lua_last_directory;
    std::vector<std::string> lua_recent_scripts;
    std::vector<std::string> lua_open_scripts;
    int lua_window_width = 0;
    int lua_window_height = 0;
    int lua_font_size = 0; // 0 = the theme's monospace size
    bool lua_show_reference = true;
    bool lua_break_on_error = false;
    int lua_panel_height = 0; // 0 = the default split

    /* The Toggle backdrop hotkey's color, kept between sessions (S9xSetBackdropStep) */
    int backdrop_step = 0;
    /* The colors the Toggle backdrop hotkey steps through, as gfx.h's text: "1,2,3,4" */
    std::string backdrop_cycle = "1,2,3,4";

    /* Fast-forward speed caps in percent of normal speed, 0 = unlimited (win32's
     * FastForwardSpeed / FastForwardSpeedGB): SNES games, and Game Boy games */
    int fast_forward_speed = 400;
    int fast_forward_speed_gb = 400;

    /* Game Boy tilt (MBC7 carts): 0 keys only, 1 analog stick, 2 motion sensor,
     * and each mode's sensitivity in percent of 1 g (10-200) */
    int gb_tilt_source = 0;
    int gb_tilt_sensitivity[3] = { 100, 100, 100 };

    /* Tools > Hex Editor */
    std::string gb_printer_send_to; // where the Game Boy Printer window sends each print
    int gb_printer_ink = 0;
    int gb_printer_x = 0, gb_printer_y = 0, gb_printer_width = 0, gb_printer_height = 0; // its window; no width = never opened
    bool gb_printer_instant = false;
    int gb_printer_zoom = 2;
    int hex_editor_columns = 16; // 8, 16 or 32
    bool hex_editor_show_characters = true;
    bool hex_editor_high_density = false;
    bool hex_editor_show_tooltips = true;

    /* Controls */
    std::array<JoypadBinding, NUM_JOYPADS + 1> pad;  // + the Sunsoft Pachinko (PACHINKO_SLOT)
    std::array<Binding, NUM_EMU_LINKS> shortcut;

    /* Netplay */
    bool netplay_is_server;
    bool netplay_sync_reset;
    bool netplay_send_rom;
    int netplay_default_port;
    int netplay_max_frame_loss;
    std::string netplay_last_rom;
    std::string netplay_last_host;
    int netplay_last_port;
    bool netplay_activated;
    bool netplay_server_up;

    /* RetroAchievements */
    bool ra_enabled;
    bool ra_hardcore_mode;
    std::string ra_username;
    std::string ra_api_token;
    std::string ra_emulator_name;

    /* Operational */
    std::vector<std::string> sound_drivers;
    std::vector<std::string> display_drivers;
    int sound_driver;
    bool mute_sound;
    bool mute_sound_turbo;
    int sound_buffer_size;
    int sound_playback_rate;
    bool auto_input_rate;
    int sound_input_rate;
    // Master output gain (0..100, percent) applied post-mix in S9xSamplesAvailable.
    // Regular for normal play, FastForward for turbo/rewind. SGB-mix per-source
    // gains scale GB/SPC inside S9xMixSpcOverGB (active only in SGB BIOS mode).
    int master_volume_regular;
    int master_volume_fast_forward;
    int sgb_mix_volume_spc;
    int sgb_mix_volume_gb;
    // A Game Boy cart's own speaker (HuC3/TAMA5), 0..100, apart from the GB volume.
    int cart_speaker_volume;
    // Pre-amp gain (0..S9X_GAIN_MAX_DB, whole dB, 0 = unity) applied on top of
    // the volume percentages. Regular rides the post-mix master; SPC/GB fold
    // into the SGB-mix channel gains.
    int gain_regular;
    int sgb_mix_gain_spc;
    int sgb_mix_gain_gb;
    bool rom_loaded;
    int window_width, window_height;
    int preferences_width, preferences_height;
    int shader_parameters_width, shader_parameters_height;
    int current_display_tab;
    bool pause_emulation_on_switch;
    int num_threads;
    bool screensaver_needs_reset;
    bool modal_dialogs;
    bool enable_icons;

    /* File->Choose Icon: which of the four bundled logos (1-4) the window
     * shows, like win32's Window:Icon, and whether the choice is also written
     * into the user's icon theme so launchers and docks pick it up (the Linux
     * stand-in for win32's WriteIconToExe). */
    int window_icon;
    bool write_icon_to_launcher;

    /* File->Language: a catalog code (de, pt_BR, ...), "en" for English, or
     * "" to follow the system locale. Applied at the next start. */
    std::string language;

    /* Video->Always on Top / Lock Screen Resize, as on win32's Video menu.
     * Keeping the window above others helps when following a FAQ on the same
     * screen, and locking the frame stops an accidental drag from resizing the
     * picture while a Super Scope is being aimed with the mouse. */
    bool always_on_top;
    bool lock_screen_resize;

    // Control the appearance of the on-disk config file itself (mirrors win32).
    bool config_show_comments;
    bool config_nice_alignment;

    bool pointer_is_visible;
    gint64 pointer_timestamp;

    unsigned int rewind_granularity;
    unsigned int rewind_buffer_size;

    int current_save_slot;
    int current_save_bank;

    /* Last choices made in the movie dialogs, remembered like win32's
     * MovieDefault* settings. */
    bool movie_default_read_only;
    bool movie_default_from_reset;
    bool movie_default_clear_sram;

    /* File->AVI Recording writes 512x448 frames instead of 256x224, like
     * win32's "Hi-Res AVI Recording" option. */
    bool avi_hires;

    XRRScreenResources *xrr_screen_resources;
    XRRCrtcInfo *xrr_crtc_info;

    bool sync_to_vblank;
    bool use_shaders;
    std::string shader_filename;
    bool reduce_input_lag;

    JoyDevices joysticks;
    int joystick_threshold;
    bool enable_rumble;
    bool swap_rumble_motors;   // Input -> Rumble (Shake) -> Swap R/L Motors

    /* Controller-port devices (ControllerOption in gtk_control.h). A ROM's
     * NSRT header may pick the devices itself and narrow the menu to the ones
     * the game supports; the choice it displaced comes back on the next load
     * unless the user has picked something by hand since. */
    int controller_option;
    bool superscope_crosshair_visible;
    int valid_controller_options;
    int controller_option_before_rom;

    // Preferences' joypad picture: S9X_PADPIC_USA, _EUROPE or _JAPAN (padpicture.h).
    int pad_picture_style;
};

std::string get_config_dir();
std::string get_config_file_name();