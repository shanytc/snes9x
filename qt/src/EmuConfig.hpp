#pragma once
#include <climits>
#include <string>
#include <vector>

#include "EmuBinding.hpp"
#include "biosmanager.h"   // S9X_NUM_BIOS_SLOTS

struct EmuConfig
{
    static std::string findConfigFile();
    static std::string findConfigDir();
    bool setDefaults(int section = -1);
    void config(const std::string &filename, bool write);
    void loadFile(const std::string &filename)
    {
        config(filename, false);
    }
    void saveFile(const std::string &filename)
    {
        config(filename, true);
    }
    void setVRRConfig(bool enable = true);
    bool vrr_enabled = false;
    int saved_input_rate = 0;
    double saved_fixed_frame_rate = 0.0;
    int saved_speed_sync_method = 0;
    bool saved_enable_vsync = false;

    // Control the appearance of the on-disk config file itself (mirrors win32/GTK).
    bool config_show_comments = true;
    bool config_nice_alignment = true;

    // Operational
    std::string last_rom_folder;
    int main_window_width = 0;
    int main_window_height = 0;
    int cheat_dialog_width = 0;
    int cheat_dialog_height = 0;
    int shader_parameters_dialog_width = 0;
    int shader_parameters_dialog_height = 0;
    int current_save_slot = 0;
    int current_save_bank = 0;
    std::vector<std::string> recently_used;

    // Tools > Lua Scripting editor
    std::string lua_last_folder;
    std::vector<std::string> lua_recent_scripts;
    std::vector<std::string> lua_open_scripts;
    int lua_window_width = 0;
    int lua_window_height = 0;
    int lua_font_size = 0; // 0 = the system's fixed font
    bool lua_show_reference = true;
    bool lua_break_on_error = false;
    int lua_panel_height = 0; // 0 = the default split

    // Last choices made in the movie dialogs, remembered like win32's
    // MovieDefault* settings.
    bool movie_default_read_only = true;
    bool movie_default_from_reset = false;
    bool movie_default_clear_sram = false;

    // The Tools menu's windows (ToolWindows.cpp), one slot per tool in its table order.
    static const int num_tools = 10;
    static const int max_tool_windows = 8;
    struct ToolPlace
    {
        bool open = false; // open in its own window when the emulator last closed
        int x = INT_MIN, y = INT_MIN, width = 0, height = 0;
    };
    ToolPlace tools[num_tools];
    // The Tool Windows the Tool Window Manager sets up.
    struct ToolWindow
    {
        std::string name;       // empty: "Tabbed Window #n"
        std::vector<int> tools; // its tools by table index, in tab order
        int x = INT_MIN, y = INT_MIN, width = 0, height = 0;
        int front = -1;         // the tool in front
        bool open = false;      // open when the emulator last closed
    };
    std::vector<ToolWindow> tool_windows;
    bool tools_keep_above = false;
    bool tools_reopen = true;
    bool tools_show_tooltips = true; // Tools > Show Tooltips
    // The viewers' options as last set, as win32's [Viewers].
    enum { eViewerTile, eViewerTilemap, eViewerSprite, eViewerGBTile, eViewerGBTilemap, eViewerGBSprite, num_viewers };
    struct ViewerPrefs
    {
        int zoom;
        bool grid;
        int background;      // the Background combo's entry
        int rate_ms;         // auto update at most this often, 0 = every frame
        bool layer_stack;
        bool copy_highlighted;
        bool overlay;        // screen outline / viewport
        int panel_width = -1; // SNES Tilemap Viewer: its info panel's width, 0 hidden, -1 as made
    };
    ViewerPrefs viewers[num_viewers] = {
        { 3, false, 0, 0, false, false, false },    // SNES Tile Viewer
        { 1, false, 0, 0, false, false, false },    // SNES Tilemap Viewer
        { 1, false, 0, 1000, false, false, true },  // SNES Sprite Viewer
        { 3, false, 0, 0, false, false, false },    // GB Tile Viewer
        { 1, false, 0, 0, false, false, true },     // GB Tilemap Viewer
        { 1, false, 0, 0, false, false, true },     // GB Sprite Viewer
    };
    bool viewer_snap_to_grid = false; // the viewers' Snap to Grid, every viewer's
    int backdrop_step = 0; // the Toggle backdrop shortcut's color, kept between sessions
    // The colors Toggle backdrop steps through after Game's Own (gfx.h S9xParseBackdropCycle).
    std::string backdrop_cycle = "1,2,3,4";
    // Tools > Hex Editor's options.
    int hex_editor_columns = 16;
    bool hex_editor_show_characters = true;
    bool hex_editor_high_density = false;
    bool hex_editor_show_tooltips = true;

    // General
    bool fullscreen_on_open;
    bool disable_screensaver;
    bool pause_emulation_when_unfocused;

    bool show_frame_rate;
    bool show_indicators;
    bool show_pressed_keys;
    bool show_time;

    std::string language;

    // File->Choose Icon: which of the four bundled logos (1-4) the window
    // shows, like win32's Window:Icon, and whether the choice is also written
    // into the user's icon theme so launchers and docks pick it up (the Linux
    // stand-in for win32's WriteIconToExe).
    int window_icon;
    bool write_icon_to_launcher;

    // Video->Always on Top / Lock Screen Resize, as on win32's Video menu.
    // Keeping the window above others helps when following a FAQ on the same
    // screen, and locking the frame stops an accidental drag from resizing the
    // picture while a Super Scope is being aimed with the mouse.
    bool always_on_top;
    bool lock_screen_resize;

    // Display
    std::string display_driver;
    int display_device_index;
    bool enable_vsync;
    bool bilinear_filter;
    bool reduce_input_lag;
    bool adjust_for_vrr;
    bool use_shader;
    std::string shader;
    std::string last_shader_folder;

    bool scale_image;
    bool maintain_aspect_ratio;
    bool use_integer_scaling;
    int aspect_ratio_numerator;
    int aspect_ratio_denominator;
    bool show_overscan;
    // The rest of win32's "SNES Image" box: the core's colour-math/transparency
    // effects (Settings.Transparency) and a horizontal blend of 512-wide hi-res
    // frames before the software filter ("Blend Hi-Res Images").
    bool transparency_effects;
    bool blend_hires;
    // Smooth Mode 7 by blending texels (Settings.BilinearMode7, display only).
    bool bilinear_mode7;
    // Video > 3D Display > Settings...: each layer's depth (BG1-4, sprites, backdrop), depth by
    // tile and sprite, solid tiles' depth in percent, Apply Smoothing's roundness (layer3d::Options).
    int view3d_layer_depth[6];
    int view3d_layer_position[6];   // each layer moved nearer (+) or farther (-), in lines
    bool view3d_depth_by_tile;
    int view3d_solid_tiles;
    int view3d_roundness;
    int view3d_edge_radius;   // Apply Round Sharp Edges' radius, in pixels
    // Shape, the light, Tilt-Shift's blur, Haze and Stereo 3D's eye distance (layer3d::Options).
    int view3d_shape;
    int view3d_light_direction;
    int view3d_light_height;
    int view3d_layer_shadow[6];   // BG1-4, sprites, backdrop: how dark each one's shadow is
    int view3d_shadow_tilt;
    int view3d_blur;
    int view3d_haze;
    int view3d_eye_distance;
    // Widescreen for a supported game, as extra columns per side; 0 is none.
    int widescreen;
    enum HighResolutionEffect
    {
        eLeaveAlone = 0,
        eScaleDown = 1,
        eScaleUp = 2
    };
    int high_resolution_effect;

    std::string software_filter;
    std::string software_filter_hires;

    enum DisplayMessages
    {
        eOnscreen = 0,
        eInscreen = 1,
        eNone = 2
    };
    int display_messages;
    int osd_size;

    // Game Boy frame blending (Super Game Boy / SGB BIOS games only). Mirrors the
    // win32 "Game Boy Image" options: a blend mode, the layer it applies to, and an
    // "Auto Layer Transparency" toggle that picks both per-game from a built-in
    // known-flicker table. Maps onto Settings.GBFrameBlend / GBFrameBlendLayer /
    // GBFrameBlendAuto and must stay in sync with the GBBlendMode / GBBlendLayer
    // enums in snes9x.h.
    enum GBFrameBlend
    {
        eGBBlendOff = 0,
        eGBBlendSimple = 1,
        eGBBlendLCD = 2
    };
    int gb_frame_blend;
    enum GBFrameBlendLayer
    {
        eGBBlendLayerAll = 0,
        eGBBlendLayerBackground = 1,
        eGBBlendLayerWindow = 2,
        eGBBlendLayerSprites = 3
    };
    int gb_frame_blend_layer;
    bool gb_frame_blend_auto;
    // Feed a webcam into the Game Boy Camera cartridge (win32 "Enable Video
    // Camera"); the index is the device's position in the enumerated list.
    bool gb_video_camera;
    int gb_video_camera_index;

    bool color_correction;
    bool color_adjustments_enabled;
    int color_gamma;
    int color_contrast;
    int color_saturation;

    // Sound
    std::string sound_driver;
    std::string sound_device;
    int playback_rate;
    int audio_buffer_size_ms;

    bool adjust_input_rate_automatically;
    int input_rate;
    bool dynamic_rate_control;
    double dynamic_rate_limit;
    bool suppress_nrx_glitches;
    bool mute_audio;
    bool mute_audio_during_alternate_speed;

    // Volume: master output gain (0..100, percent) applied post-mix. Two slots —
    // Regular for normal play, FastForward for turbo/rewind. SGB-mix per-source
    // gains scale GB/SPC inside S9xMixSpcOverGB; only meaningful in SGB BIOS mode.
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

    // Emulation

    enum SpeedSyncMethod
    {
        eTimer = 0,
        eTimerWithFrameskip = 1,
        eSoundSync = 2,
        eUnlimited = 3
    };
    int speed_sync_method;
    double fixed_frame_rate;
    int fast_forward_skip_frames;
    // Fast-forward speed caps in percent of normal speed (400 = 4x), 0 = unlimited:
    // SNES games, and Game Boy games (GB, GBC, Super Game Boy).
    int fast_forward_speed;
    int fast_forward_speed_gb;

    // Game Boy tilt (MBC7 carts): what tilts it besides the tilt shortcuts
    // (0 nothing, 1 a gamepad's left stick, 2 a gamepad's motion sensor) and
    // each mode's sensitivity in percent of 1 g (10-200).
    int gb_tilt_source;
    int gb_tilt_sensitivity;        // the tilt shortcuts
    int gb_tilt_sensitivity_stick;
    int gb_tilt_sensitivity_motion;
    int &gbTiltSensitivityOf(int mode)
    {
        return mode == 1 ? gb_tilt_sensitivity_stick : mode == 2 ? gb_tilt_sensitivity_motion : gb_tilt_sensitivity;
    }

    int rewind_buffer_size;
    int rewind_frame_interval;

    int run_ahead_frames;

    // File->AVI Recording writes 512x448 frames instead of 256x224, like
    // win32's "Hi-Res AVI Recording" option.
    bool avi_hires;

    // Emulation/Hacks

    bool allow_invalid_vram_access;
    bool snapshot_screenshots;
    bool allow_opposing_dpad_directions;
    enum Overclock
    {
        eNoOverclock = 0,
        eAutoFastROM = 1,
        eLow = 2,
        eHigh = 3
    };
    int overclock;
    int overclock_scanlines;
    bool remove_sprite_limit;
    bool enable_shadow_buffer;
    int superfx_clock_multiplier;
    enum SoundFilter
    {
        eNearest = 0,
        eLinear = 1,
        eGaussian = 2,
        eCubic = 3,
        eSinc = 4
    };
    int sound_filter;

    // SGB BIOS mode for GB/GBC ROMs: 0=No BIOS (BIOS-less), 1=SGB1, 2=SGB2 (default).
    // Persisted under [SGB] BIOSPreference to match win32/GTK/CLI, applied to
    // Settings.SGB_BIOSPreference; the BIOS menu keeps this in sync.
    int sgb_bios_preference;

    // Use dmg_boot.bin / cgb_boot.bin for the power-on logo when running as
    // GB/GBC. Persisted as [SGB] GBBIOSEnabled.
    bool gb_bios_enabled;
    // Console for GB content; see S9xGBBootPolicy. Persisted as [SGB] GBBootPolicy.
    int gb_boot_policy;
    // Emulation -> Real Time Clock: an MBC3/HuC3/TAMA5 cart's clock in its own .rtc instead of
    // after the RAM in the .sav, and with the RTC off a picked time (Unix
    // seconds) standing in for the PC's clock. [SGB] RTCSeparateFile, RTCOff,
    // RTCTime, as win32 names them. A HuC3 clock's block: 0 = 24 bytes (VBA-M),
    // 1 = 17 (BGB), 2 = 136 (mGBA), [SGB] RTCHuC3Format.
    bool gb_rtc_separate;
    bool gb_rtc_off;
    uint32_t gb_rtc_time;
    std::string gb_printer_send_to; // where the Game Boy Printer window sends each print
    int gb_printer_ink = 0;
    int gb_printer_x = 0, gb_printer_y = 0, gb_printer_width = 0, gb_printer_height = 0; // its window; no width = never opened
    bool gb_printer_instant = false;
    int gb_printer_zoom = 2;
    int gb_rtc_huc3_format;
    int gb_cgb_revision;
    int gb_dmg_revision;

    // BIOS Manager paths, indexed by S9xBiosSlot. Persisted under [BIOS].
    std::string bios_paths[S9X_NUM_BIOS_SLOTS];
    // How each chip slot runs (S9xChipMode), as [BIOS] <slot>Mode; unused for the others.
    int chip_modes[S9X_NUM_BIOS_SLOTS];

    // Coin-op cabinets, same keys as win32's [Hack] entries.
    int nss_dip_switches;
    bool nss_joypad_watchdog;
    bool sfcbox_osd_backdrop;
    bool sfcbox_osd_english;
    int sfcbox_keyswitch;
    int sfcbox_krom_version;
    // Event carts: session minutes (3-18) and timer display (0 none,
    // 1 on screen, 2 window title), kept per board as on win32.
    int pf94_timer_minutes;
    int pf94_timer_display;
    int cc92_timer_minutes;
    int cc92_timer_display;

    // Files
    enum FileLocation
    {
        eROMDirectory = 0,
        eConfigDirectory = 1,
        eCustomDirectory = 2
    };
    int sram_location;
    int state_location;
    int cheat_location;
    int patch_location;
    int export_location;
    int bios_location;
    int profile_location;
    std::string sram_folder;
    std::string state_folder;
    std::string cheat_folder;
    std::string patch_folder;
    std::string export_folder;
    std::string bios_folder;
    std::string profile_folder;

    int sram_save_interval;

    // RetroAchievements
    bool ra_enabled = false;
    bool ra_hardcore_mode = false;
    std::string ra_username;
    std::string ra_api_token;
    std::string ra_emulator_name = "SuperSnes9x";

    /* What is plugged into the two controller ports. One entry per item of
     * win32's Input menu device list, in the same order as its enum, so the
     * NSRT auto-detection table can be shared verbatim. */
    enum PortConfiguration
    {
        eJoypads = 0,
        eMouse,
        eSuperScope,
        eMultitap5,
        eJustifier,
        eMouseSwapped,
        eMultitap8,
        eDualJustifiers,
        eMacsRifle,
        ePachinko,          // the Sunsoft Pachinko controller in port 2
        eNumPortConfigurations
    };
    int port_configuration;
    bool superscope_crosshair_visible;

    // A mouse or light gun is aimed with the host pointer.
    static bool portConfigurationUsesPointer(int configuration);
    // Light guns aim at absolute screen positions; the SNES Mouse is relative.
    static bool portConfigurationUsesGun(int configuration);

    /* Bindings for SNES pads 1-8: two on the console, up to eight with a
     * multitap in each port, as on win32. */
    static const int num_controllers = 8;

    static const int allowed_bindings = 4;
    static const int num_controller_bindings = 18;
    // The Sunsoft Pachinko's keys: Stronger, Weaker, Stop.
    static const int num_pachinko_bindings = 3;
    // Then the five Game Boy Model consoles in S9xGBModelHotkeys order, the
    // Game Boy tilt keys and Printer, the BIOS Manager, the coin-op front panels, the
    // Super Disc's Insert/Eject, the barcode readers and the Tools menu's
    // windows last.
    static const int num_shortcuts = 129;

    /* Save states are organized in banks of slots, as on win32. The state
     * file extension is the flat index, bank * save_slots_per_bank + slot. */
    static const int save_slots_per_bank = 10;
    static const int num_save_banks = 10;

    bool automap_gamepads;
    bool enable_rumble;
    bool swap_rumble_motors; // Input > Rumble (Shake) > Swap R/L Motors

    struct
    {
        struct
        {
            EmuBinding buttons[num_controller_bindings * allowed_bindings];
        } controller[num_controllers];

        struct
        {
            EmuBinding buttons[num_pachinko_bindings * allowed_bindings];
        } pachinko;

        EmuBinding shortcuts[num_shortcuts * allowed_bindings];
    } binding;

    struct controller_t
    {
        EmuBinding buttons[num_controller_bindings];
    };
    std::vector<controller_t> additional_controllers;

    // The Controllers panel's pad picture: S9X_PADPIC_USA, _EUROPE or _JAPAN (padpicture.h).
    int pad_picture_style;


    static const char **getDefaultShortcutKeys();
    static const char **getShortcutNames();

    enum Shortcut
    {
        eOpenROM = 0,
        eFastForward,
        eToggleFastForward,
        ePauseContinue,
        eSoftReset,
        ePowerCycle,
        eQuit,
        eToggleFullscreen,
        eSaveScreenshot,
        eSaveSPC,
        eSaveState,
        eLoadState,
        eIncreaseSlot,
        eDecreaseSlot,
        eIncreaseBank,
        eDecreaseBank,
        eSaveState0,
        eSaveState1,
        eSaveState2,
        eSaveState3,
        eSaveState4,
        eSaveState5,
        eSaveState6,
        eSaveState7,
        eSaveState8,
        eSaveState9,
        eLoadState0,
        eLoadState1,
        eLoadState2,
        eLoadState3,
        eLoadState4,
        eLoadState5,
        eLoadState6,
        eLoadState7,
        eLoadState8,
        eLoadState9,
        eSelectSlot0,
        eSelectSlot1,
        eSelectSlot2,
        eSelectSlot3,
        eSelectSlot4,
        eSelectSlot5,
        eSelectSlot6,
        eSelectSlot7,
        eSelectSlot8,
        eSelectSlot9,
        eSaveStateDialog,
        eLoadStateDialog,
        eSaveStateFile,
        eLoadStateFile,
        eRewind,
        eGrabMouse,
        eSwapControllers1and2,
        eToggleBG0,
        eToggleBG1,
        eToggleBG2,
        eToggleBG3,
        eToggleSprites,
        eChangeBackdrop,
        eToggleSoundChannel1,
        eToggleSoundChannel2,
        eToggleSoundChannel3,
        eToggleSoundChannel4,
        eToggleSoundChannel5,
        eToggleSoundChannel6,
        eToggleSoundChannel7,
        eToggleSoundChannel8,
        eToggleAllSoundChannels,
        eStartRecording,
        eStopRecording,
        eSeekToFrame,
    };
};