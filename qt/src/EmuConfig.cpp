#include <cstdio>
#include <string>
#include <filesystem>
namespace fs = std::filesystem;

#include "EmuConfig.hpp"
#include "ToolWindows.hpp"
#include <algorithm>
#include "EmuBinding.hpp"
#include <cctype>
#include <cstdlib>
#include <QGuiApplication>
#include <QDir>
#include <QFile>

// The config file is written in the shared snes9x conffile format (see
// conffile.cpp) — the same one the win32 and GTK ports use. This replaces the
// old QSettings INI backend, which could not carry inline comments, and gives
// the Qt port a documented, human-readable config with a comment toggle.
// Included last so snes9x.h's macros don't leak into the Qt headers above.
#include "conffile.h"
#include "memmap.h"
#include "biosmanager.h"
#include "gfx.h"

static const char *shortcut_names[] =
{
    "OpenROM",
    "EmuTurbo",
    "ToggleEmuTurbo",
    "PauseContinue",
    "SoftReset",
    "Reset",
    "Quit",
    "ToggleFullscreen",
    "Screenshot",
    "SaveSPC",
    "SaveState",
    "LoadState",
    "IncreaseSlot",
    "DecreaseSlot",
    "IncreaseBank",
    "DecreaseBank",
    "QuickSave000",
    "QuickSave001",
    "QuickSave002",
    "QuickSave003",
    "QuickSave004",
    "QuickSave005",
    "QuickSave006",
    "QuickSave007",
    "QuickSave008",
    "QuickSave009",
    "QuickLoad000",
    "QuickLoad001",
    "QuickLoad002",
    "QuickLoad003",
    "QuickLoad004",
    "QuickLoad005",
    "QuickLoad006",
    "QuickLoad007",
    "QuickLoad008",
    "QuickLoad009",
    "SelectSlot0",
    "SelectSlot1",
    "SelectSlot2",
    "SelectSlot3",
    "SelectSlot4",
    "SelectSlot5",
    "SelectSlot6",
    "SelectSlot7",
    "SelectSlot8",
    "SelectSlot9",
    "SaveStateDialog",
    "LoadStateDialog",
    "SaveStateFile",
    "LoadStateFile",
    "Rewind",
    "GrabMouse",
    "SwapControllers1and2",
    "ToggleBG0",
    "ToggleBG1",
    "ToggleBG2",
    "ToggleBG3",
    "ToggleSprites",
    "ToggleBackdrop",
    "SoundChannel0",
    "SoundChannel1",
    "SoundChannel2",
    "SoundChannel3",
    "SoundChannel4",
    "SoundChannel5",
    "SoundChannel6",
    "SoundChannel7",
    "SoundChannelsOn",
    "BeginRecordingMovie",
    "EndRecordingMovie",
    "SeekToFrame",
    // Game Boy Model: keys match S9xGBModelHotkeys so every port names them
    // the same in its config.
    "GBModelGB",
    "GBModelGBC",
    "GBModelSGB",
    "GBModelSGB2",
    "GBModelSGBC",
    // Game Boy tilt (MBC7 carts), named as win32's [Keys] entries.
    "GBTiltLeft",
    "GBTiltRight",
    "GBTiltUp",
    "GBTiltDown",
    "GBTiltFlip",
    "GBTiltSensUp",
    "GBTiltSensDown",
    "GBTiltMode",
    "GBPrinter", // Emulation -> Game Boy Printer
    "BiosManager",
    // Coin-op front panels, named as win32's [Keys] entries. InsertCoin
    // serves whichever cabinet is running.
    "InsertCoin",
    "SFCBoxKeyswitch1",
    "SFCBoxKeyswitchOFF",
    "SFCBoxKeyswitchON",
    "SFCBoxKeyswitch2",
    "SFCBoxKeyswitch3",
    "NSSCoin2",
    "NSSService",
    "NSSGame1",
    "NSSGame2",
    "NSSGame3",
    "NSSInstructions",
    "NSSPageUp",
    "NSSPageDown",
    "NSSRestart",
    "SuperDiscInsert",
    "SuperDiscEject",
    "NSSMountEject1",
    "NSSMountEject2",
    "NSSMountEject3",
    "SFCBoxReset",
    "SFCBoxTVGame",
    "SFCBoxMountEject1",
    "SFCBoxMountEject2",
    "SFCBoxPowerOff",
    // Input -> Barcodes, named as win32's [Keys] entries.
    "BarcodeConnect",
    "BarcodeScan",
    "BarcodeRescan",
    // Tools menu, named as win32's [Keys] entries.
    "ToolCheatEditor",
    "ToolCheatSearch",
    "ToolTileViewer",
    "ToolTilemapViewer",
    "ToolSpriteViewer",
    "ToolGBTileViewer",
    "ToolGBTilemapViewer",
    "ToolGBSpriteViewer",
    "ToolHexEditor",
    "ToolLuaScripting",
    "ToolWindow",
    // Video > Show Input, win32's Show pressed keys.
    "ShowInput",
    // Video > 3D Display: Enable, Toggle Backgrounds OSD, Reset View.
    "View3D",
    "View3DOSD",
    "View3DReset",
    // Emulation speed, named as win32's [Keys] entries.
    "SpeedUp",
    "SpeedDown",
    "ResetSpeed",
};

static const char *default_controller_keys[] =
{
    "Keyboard Ctrl+o", //    eOpenROM
    "Keyboard Tab", //    eFastForward
    "Keyboard `", //    eToggleFastForward
    "Keyboard p", //    ePauseContinue
    "Keyboard Ctrl+r", //    eSoftReset
    "", //    ePowerCycle
    "Keyboard Ctrl+q", //    eQuit
    "Keyboard F11", //    eToggleFullscreen
    "", //    eSaveScreenshot
    "", //    eSaveSPC
    "Keyboard F2", //    eSaveState
    "Keyboard F4", //    eLoadState
    "Keyboard F6", //    eIncreaseSlot
    "Keyboard F5", //    eDecreaseSlot
    "Keyboard Shift+F6", //    eIncreaseBank
    "Keyboard Shift+F5", //    eDecreaseBank
    "Keyboard 0", //    eSaveState0
    "Keyboard 1", //    eSaveState1
    "Keyboard 2", //    eSaveState2
    "Keyboard 3", //    eSaveState3
    "Keyboard 4", //    eSaveState4
    "Keyboard 5", //    eSaveState5
    "Keyboard 6", //    eSaveState6
    "Keyboard 7", //    eSaveState7
    "Keyboard 8", //    eSaveState8
    "Keyboard 9", //    eSaveState9
    "Keyboard Ctrl+0", //    eLoadState0
    "Keyboard Ctrl+1", //    eLoadState1
    "Keyboard Ctrl+2", //    eLoadState2
    "Keyboard Ctrl+3", //    eLoadState3
    "Keyboard Ctrl+4", //    eLoadState4
    "Keyboard Ctrl+5", //    eLoadState5
    "Keyboard Ctrl+6", //    eLoadState6
    "Keyboard Ctrl+7", //    eLoadState7
    "Keyboard Ctrl+8", //    eLoadState8
    "Keyboard Ctrl+9", //    eLoadState9
    "", //    eSelectSlot0
    "", //    eSelectSlot1
    "", //    eSelectSlot2
    "", //    eSelectSlot3
    "", //    eSelectSlot4
    "", //    eSelectSlot5
    "", //    eSelectSlot6
    "", //    eSelectSlot7
    "", //    eSelectSlot8
    "", //    eSelectSlot9
    // win32 defaults these to Shift+F11 / F11, but F11 is already Qt's
    // fullscreen toggle and the first binding registered wins, so leave them
    // unassigned rather than shadowing one silently.
    "", //    eSaveStateDialog
    "", //    eLoadStateDialog
    "", //    eSaveStateFile
    "", //    eLoadStateFile
    "", //    eRewind
    "Keyboard Ctrl+g", //    eGrabMouse
    "", //    eSwapControllers1and2
    "", //    eToggleBG0
    "", //    eToggleBG1
    "", //    eToggleBG2
    "", //    eToggleBG3
    "", //    eToggleSprites
    "", //    eChangeBackdrop
    "", //    eToggleSoundChannel1
    "", //    eToggleSoundChannel2
    "", //    eToggleSoundChannel3
    "", //    eToggleSoundChannel4
    "", //    eToggleSoundChannel5
    "", //    eToggleSoundChannel6
    "", //    eToggleSoundChannel7
    "", //    eToggleSoundChannel8
    "", //    eToggleAllSoundChannels
    "", //    eStartRecording
    "", //    eStopRecording
    "", //    eSeekToFrame
    "", //    Game Boy
    "", //    Game Boy Color
    "", //    Super Game Boy
    "", //    Super Game Boy 2
    "", //    Super Game Boy Color
    "", //    Tilt Left
    "", //    Tilt Right
    "", //    Tilt Up
    "", //    Tilt Down
    "", //    Tilt Flip
    "", //    Tilt Sensitivity +
    "", //    Tilt Sensitivity -
    "", //    Tilt Mode
    "", //    Game Boy Printer
    "", //    BIOS Manager
    "", //    Insert Coin
    "", //    SFC-Box Keyswitch 1
    "", //    SFC-Box Keyswitch OFF
    "", //    SFC-Box Keyswitch ON
    "", //    SFC-Box Keyswitch 2
    "", //    SFC-Box Keyswitch 3
    "", //    NSS Insert Coin (slot 2)
    "", //    NSS Service Credit
    "", //    NSS Select Slot 1
    "", //    NSS Select Slot 2
    "", //    NSS Select Slot 3
    "", //    NSS Instructions
    "", //    NSS Page Up
    "", //    NSS Page Down
    "", //    NSS Restart Game
    "", //    Super Disc: Insert Disc
    "", //    Super Disc: Eject Disc
    "", //    NSS Mount/Eject Slot 1
    "", //    NSS Mount/Eject Slot 2
    "", //    NSS Mount/Eject Slot 3
    "", //    SFC-Box Reset Switch
    "", //    SFC-Box GAME/TV Switch
    "", //    SFC-Box Mount/Eject Slot 1
    "", //    SFC-Box Mount/Eject Slot 2
    "", //    SFC-Box Keyswitch Power OFF
    "", //    Barcodes: Connect
    "", //    Barcodes: Scan Barcode
    "", //    Barcodes: Use Last Barcode Again
    "", //    Tools: Cheat Editor
    "", //    Tools: Cheat Search
    "", //    Tools: SNES Tile Viewer
    "", //    Tools: SNES Tilemap Viewer
    "", //    Tools: SNES Sprite Viewer
    "", //    Tools: GB Tile Viewer
    "", //    Tools: GB Tilemap Viewer
    "", //    Tools: GB Sprite Viewer
    "", //    Tools: Hex Editor
    "", //    Tools: Lua Scripting
    "", //    Tools: Tool Window
    "", //    Show Input
    "", //    3D Display: Enable
    "", //    3D Display: Toggle Backgrounds OSD
    "", //    3D Display: Reset View
    "", //    Speed +
    "", //    Speed -
    ""  //    Reset speed
};

static_assert(std::size(shortcut_names) == EmuConfig::num_shortcuts &&
                  std::size(default_controller_keys) == EmuConfig::num_shortcuts,
              "shortcut tables are out of step with EmuConfig::num_shortcuts");

const char **EmuConfig::getDefaultShortcutKeys()
{
    return default_controller_keys;
}

const char **EmuConfig::getShortcutNames()
{
    return shortcut_names;
}

std::string EmuConfig::findConfigDir()
{
    char *dir;
    fs::path path;

    auto app_dir_path = QGuiApplication::applicationDirPath();
    auto config_file = QDir(app_dir_path).absoluteFilePath("super-snes9x-qt.conf");
    if (QFile::exists(config_file))
        return app_dir_path.toStdString();

#ifndef _WIN32
    if ((dir = getenv("XDG_CONFIG_HOME")))
    {
        path = dir;
        path /= "supersnes9x";
    }
    else if ((dir = getenv("HOME")))
    {
        path = dir;
        path /= ".config/supersnes9x";
    }
    else
    {
        path = "./.supersnes9x";
    }
#else
    if ((dir = getenv("APPDATA")))
    {
        path = dir;
        path /= "SuperSnes9x";
    }
    else if ((dir = getenv("LOCALAPPDATA")))
    {
        path = dir;
        path /= "SuperSnes9x";
    }
    else
        path = "supersnes9x";
#endif

    if (!fs::exists(path))
        fs::create_directories(path);

    return path.string();
}

std::string EmuConfig::findConfigFile()
{
    fs::path path(findConfigDir());
    path /= "super-snes9x-qt.conf";
    return path.string();
}

bool EmuConfig::setDefaults(int section)
{
    main_window_width = 640;
    main_window_height = 480;

    bool restart = false;
    auto restart_set = [&](auto& dst, auto str) {
        if (dst != str)
        {
            restart = true;
            dst = str;
        }
    };

    if (section == -1 || section == 0)
    {
        // General
        fullscreen_on_open = false;
        disable_screensaver = true;
        pause_emulation_when_unfocused = true;

        show_frame_rate = false;
        show_indicators = true;
        show_pressed_keys = false;
        show_time = false;
        language = "";
        window_icon = 1;
        write_icon_to_launcher = true;
        always_on_top = false;
        lock_screen_resize = false;
    }

    if (section == -1 || section == 1)
    {
        // Display
        restart_set(display_driver, "vulkan");
        restart_set(display_device_index, 0);
        enable_vsync = true;
        bilinear_filter = true;
        reduce_input_lag = true;
        adjust_for_vrr = false;
        restart_set(use_shader, false);
        if (use_shader)
            restart_set(shader, "");
        else
            shader = {};
        last_shader_folder = {};

        scale_image = true;
        maintain_aspect_ratio = true;
        use_integer_scaling = false;
        // Square pixels, as win32's default AspectRatioBaseWidth of 256.
        aspect_ratio_numerator = 8;
        aspect_ratio_denominator = 7;
        show_overscan = false;
        transparency_effects = true;
        blend_hires = true;
        bilinear_mode7 = false;
        widescreen = 0;
        high_resolution_effect = eLeaveAlone;
        for (int &depth : view3d_layer_depth)
            depth = 8;
        for (int &position : view3d_layer_position)
            position = 0;
        view3d_depth_by_tile = true;
        view3d_solid_tiles = 200;
        view3d_roundness = 4;
        view3d_edge_radius = 2;
        view3d_shape = 0;
        view3d_light_direction = 315;
        view3d_light_height = 60;
        for (auto &shadow : view3d_layer_shadow)
            shadow = 50;
        view3d_layer_shadow[5] = 0;   // the backdrop, at the back, casts none
        view3d_shadow_tilt = 0;
        view3d_blur = 4;
        view3d_haze = 50;
        view3d_eye_distance = 6;

        software_filter = {};
        software_filter_hires = {};

        display_messages = eOnscreen;
        osd_size = 24;

        gb_frame_blend = eGBBlendOff;
        gb_frame_blend_layer = eGBBlendLayerAll;
        gb_frame_blend_auto = true;
        gb_video_camera = false;
        gb_video_camera_index = 0;

        color_correction = false;
        color_adjustments_enabled = false;
        color_gamma = 0;
        color_contrast = 0;
        color_saturation = 0;
    }

    if (section == -1 || section == 2)
    {
        // Sound
        restart_set(sound_driver, "cubeb");
        sound_device = {};
        restart_set(playback_rate, 48000);
        restart_set(audio_buffer_size_ms, 64);

        adjust_input_rate_automatically = false;
        input_rate = 32040;
        dynamic_rate_control = false;
        dynamic_rate_limit = 0.005;
        suppress_nrx_glitches = false;
        mute_audio = false;
        mute_audio_during_alternate_speed = false;

        master_volume_regular = 100;
        master_volume_fast_forward = 100;
        sgb_mix_volume_spc = 50;
        sgb_mix_volume_gb = 50;
        cart_speaker_volume = 50;
        gain_regular = 0;
        sgb_mix_gain_spc = 0;
        sgb_mix_gain_gb = 0;
    }

    if (section == -1 || section == 3)
    {
        speed_sync_method = eTimer;
        fixed_frame_rate = 0.0;
        fast_forward_skip_frames = 9;
        fast_forward_speed = 400;
        fast_forward_speed_gb = 400;
        gb_tilt_source = 0;
        gb_tilt_sensitivity = 100;
        gb_tilt_sensitivity_stick = 100;
        gb_tilt_sensitivity_motion = 100;
        backdrop_cycle = "1,2,3,4";

        rewind_buffer_size = 0;
        rewind_frame_interval = 5;

        run_ahead_frames = 0;

        avi_hires = false;

        allow_invalid_vram_access = false;
        snapshot_screenshots = true;
        allow_opposing_dpad_directions = false;
        overclock = eNoOverclock;
        overclock_scanlines = 0;
        remove_sprite_limit = false;
        enable_shadow_buffer = false;
        superfx_clock_multiplier = 100;
        sound_filter = eGaussian;
        sgb_bios_preference = 2;
        gb_bios_enabled = true;
        gb_boot_policy = S9X_GBBOOT_AUTO;
        gb_rtc_separate = false;
        gb_rtc_off = false;
        gb_rtc_time = 0;
        gb_rtc_huc3_format = 0;
        gb_cgb_revision = 0;
        gb_dmg_revision = 0;
        for (auto &p : bios_paths) p.clear();
        for (int &m : chip_modes) m = S9X_CHIP_AUTO;
        nss_dip_switches = 0x0c;
        nss_joypad_watchdog = false;
        sfcbox_osd_backdrop = true;
        sfcbox_osd_english = false;
        sfcbox_keyswitch = 1;
        sfcbox_krom_version = 1;
        pf94_timer_minutes = 6;
        pf94_timer_display = 0;
        cc92_timer_minutes = 6;
        cc92_timer_display = 0;
    }

    if (section == -1 || section == 4)
    {
        automap_gamepads = true;
        enable_rumble = true;
        swap_rumble_motors = false;
        // Controllers
        port_configuration = eJoypads;
        superscope_crosshair_visible = true;
        pad_picture_style = 0;
        memset(binding.controller, 0, sizeof(binding.controller));

        const char *button_list[] = { "Up", "Down", "Left", "Right", "d", "c", "s", "x", "z", "a", "Return", "Space" };
        for (int i = 0; i < std::size(button_list); i++)
        {
            binding.controller[0].buttons[i * 4] = EmuBinding::from_config_string("Keyboard " + std::string(button_list[i]));
        }

        // The Sunsoft Pachinko: Stronger, Weaker, Stop
        memset(binding.pachinko.buttons, 0, sizeof(binding.pachinko.buttons));
        const char *pachinko_list[] = { "e", "q", "w" };
        for (int i = 0; i < std::size(pachinko_list); i++)
            binding.pachinko.buttons[i * allowed_bindings] = EmuBinding::from_config_string("Keyboard " + std::string(pachinko_list[i]));
    }

    if (section == -1 || section == 5)
    {
        // Shortcuts
        memset(binding.shortcuts, 0, sizeof(binding.shortcuts));
        for (auto i = 0; i < num_shortcuts; i++)
        {
            binding.shortcuts[i * 4] = EmuBinding::from_config_string(getDefaultShortcutKeys()[i]);
        }
    }

    if (section == -1 || section == 6)
    {
        // Files
        sram_folder = {};
        state_folder = {};
        cheat_folder = {};
        patch_folder = {};
        export_folder = {};
        bios_folder = "Bios";
        profile_folder = {};

        sram_location = eROMDirectory;
        state_location = eROMDirectory;
        cheat_location = eROMDirectory;
        patch_location = eROMDirectory;
        export_location = eROMDirectory;
        bios_location = eCustomDirectory;
        profile_location = eConfigDirectory; // not per game

        sram_save_interval = 0;
    }

    return restart;
}

void EmuConfig::config(const std::string &filename, bool write)
{
    ConfigFile cf;
    if (!write)
        cf.LoadFile(filename.c_str());

    // Current section prefix. ConfigFile keys are "Section::Key"; BeginSection
    // sets the prefix and EndSection clears it (no nesting is used).
    std::string section;
    auto fullkey = [&](const std::string &key) {
        return section.empty() ? key : section + "::" + key;
    };

    // Case-insensitive compare, portable (the old QString path lower-cased both
    // sides before matching enum tokens).
    auto ieq = [](const std::string &a, const std::string &b) {
        if (a.size() != b.size())
            return false;
        for (size_t i = 0; i < a.size(); i++)
            if (std::tolower((unsigned char)a[i]) != std::tolower((unsigned char)b[i]))
                return false;
        return true;
    };

    // Each accessor reads or writes depending on `write`; the trailing comment
    // is only emitted on write and ignored on read. Reads leave the value at its
    // default when the key is absent, matching the old QSettings behavior.
    auto Bool = [&](const std::string &key, bool &value, const std::string &comment = "") {
        std::string k = fullkey(key);
        if (write)
            cf.SetBool(k.c_str(), value, "true", "false", comment.c_str());
        else if (cf.Exists(k.c_str()))
            value = cf.GetBool(k.c_str());
    };

    auto Int = [&](const std::string &key, int &value, const std::string &comment = "") {
        std::string k = fullkey(key);
        if (write)
            cf.SetInt(k.c_str(), value, comment.c_str());
        else if (cf.Exists(k.c_str()))
            value = cf.GetInt(k.c_str());
    };

    auto String = [&](const std::string &key, std::string &value, const std::string &comment = "") {
        std::string k = fullkey(key);
        if (write)
            cf.SetString(k.c_str(), value, comment.c_str());
        else
            value = cf.GetString(k.c_str(), value);
    };

    auto Double = [&](const std::string &key, double &value, const std::string &comment = "") {
        std::string k = fullkey(key);
        if (write)
            cf.SetString(k.c_str(), std::to_string(value), comment.c_str());
        else if (cf.Exists(k.c_str()))
            value = atof(cf.GetString(k.c_str(), std::string()).c_str());
    };

    auto Enum = [&](const std::string &key, int &value,
                    const std::vector<const char *> &map, const std::string &comment = "") {
        std::string k = fullkey(key);
        if (write)
        {
            cf.SetString(k.c_str(), map[value], comment.c_str());
        }
        else if (cf.Exists(k.c_str()))
        {
            std::string entry = cf.GetString(k.c_str(), std::string());
            for (size_t i = 0; i < map.size(); i++)
                if (ieq(entry, map[i]))
                {
                    value = (int)i;
                    break;
                }
        }
    };

    auto Binding = [&](const std::string &key, EmuBinding &binding) {
        std::string k = fullkey(key);
        if (write)
            cf.SetString(k.c_str(), binding.to_config_string());
        else if (cf.Exists(k.c_str()))
            binding = EmuBinding::from_config_string(cf.GetString(k.c_str(), std::string()));
    };

    auto BeginSection = [&](const std::string &str) { section = str; };
    auto EndSection = [&]() { section.clear(); };

    // Section name and semantics match the win32/GTK configs so these two knobs
    // control the look of this file the same way across all ports.
    BeginSection("Config");
    Bool("NiceAlignment", config_nice_alignment, "true to line up the = and # columns in each section of this config file");
    Bool("Comments", config_show_comments, "true to keep comments such as this in this config file. To refresh all comments after an upgrade, set this to false and run Snes9x, then set it back to true and run Snes9x again.");
    EndSection();

    // Window sizes and recently-used lists, remembered automatically.
    BeginSection("Operational");
    String("LastROMFolder", last_rom_folder, "Folder last browsed for a ROM");
    Int("MainWindowWidth", main_window_width);
    Int("MainWindowHeight", main_window_height);
    Int("ShaderParametersDialogWidth", shader_parameters_dialog_width);
    Int("ShaderParametersDialogHeight", shader_parameters_dialog_height);
    Int("CheatDialogWidth", cheat_dialog_width);
    Int("CheatDialogHeight", cheat_dialog_height);
    Int("CurrentSaveSlot", current_save_slot, "Currently selected save-state slot within the bank (remembered automatically)");
    Int("CurrentSaveBank", current_save_bank, "Currently selected save-state bank (remembered automatically)");
    Bool("MovieDefaultReadOnly", movie_default_read_only, "Last state of the Play Movie dialog's Open Read-Only box (remembered automatically)");
    Bool("MovieDefaultStartFromReset", movie_default_from_reset, "Last state of the Record Movie dialog's Record from reset choice (remembered automatically)");
    Bool("MovieDefaultClearSRAM", movie_default_clear_sram, "Last state of the Record Movie dialog's Clear SRAM box (remembered automatically)");

    if (!write)
    {
        if (current_save_slot < 0 || current_save_slot >= save_slots_per_bank)
            current_save_slot = 0;
        if (current_save_bank < 0 || current_save_bank >= num_save_banks)
            current_save_bank = 0;
    }

    int recent_count = recently_used.size();
    Int("RecentlyUsedEntries", recent_count, "Number of RecentlyUsed entries below");
    if (!write)
        recently_used.resize(recent_count);
    for (int i = 0; i < recent_count; i++)
    {
        String("RecentlyUsed" + std::to_string(i), recently_used[i]);
    }

    String("LuaLastFolder", lua_last_folder, "Folder last browsed for a Lua script");
    Int("LuaWindowWidth", lua_window_width);
    Int("LuaWindowHeight", lua_window_height);
    Int("LuaFontSize", lua_font_size, "Lua editor font size in points (0 = system default)");
    Bool("LuaShowReference", lua_show_reference, "Show the API reference beside the Lua editor");
    Bool("LuaBreakOnError", lua_break_on_error, "Stop a Lua script in the debugger when it errors");
    Int("LuaPanelHeight", lua_panel_height, "Height of the panel under the Lua editor (0 = default)");
    auto StringList = [&](const std::string &name, std::vector<std::string> &list) {
        int count = list.size();
        Int(name + "Entries", count);
        if (!write)
            list.resize(std::clamp(count, 0, 64));
        for (size_t i = 0; i < list.size(); i++)
            String(name + std::to_string(i), list[i]);
    };
    StringList("LuaRecentScript", lua_recent_scripts);
    StringList("LuaOpenScript", lua_open_scripts);
    EndSection();

    // The Tools menu's windows: each tool's own window (open, where); the Tool Windows below.
    BeginSection("Tools");
    for (int t = 0; t < num_tools; t++)
    {
        const std::string key = ToolWindows::configKey(t);
        Bool(key + "Open", tools[t].open, "Open in its own window when the emulator last closed (reopens with Tools > Reopen Tool Window at Game Load)");
        if (ToolWindows::keepsPlace(t))
        {
            Int(key + "Left", tools[t].x, "Saved left position in screen pixels (-2147483648 = let the window manager place it)");
            Int(key + "Top", tools[t].y, "Saved top position in screen pixels (-2147483648 = let the window manager place it)");
            Int(key + "Width", tools[t].width, "Saved width (0 = default)");
            Int(key + "Height", tools[t].height, "Saved height (0 = default)");
        }
    }
    Bool("KeepAboveGame", tools_keep_above, "true to keep tool windows above the game window (Tools > Tool Window Always on Top)");
    Bool("ReopenAtLaunch", tools_reopen, "true to reopen the tools that were open when the emulator closed (Tools > Reopen Tool Window at Game Load)");
    Bool("ShowTooltips", tools_show_tooltips, "true for the tools' hover help (Tools > Show Tooltips)");
    Int("HexEditorColumns", hex_editor_columns, "Bytes per row in the Hex Editor: 8, 16 or 32");
    Bool("HexEditorShowCharacters", hex_editor_show_characters, "Show the bytes as characters beside the hex");
    Bool("HexEditorHighDensity", hex_editor_high_density, "Tighter rows in the Hex Editor");
    Bool("HexEditorShowTooltips", hex_editor_show_tooltips, "Show a byte's address and value when the mouse rests on it");
    if (!write && hex_editor_columns != 8 && hex_editor_columns != 16 && hex_editor_columns != 32)
        hex_editor_columns = 16;
    EndSection();

    // The Tool Windows (Tools > Tool Window Manager): each one's name, tabs and place.
    BeginSection("ToolWindows");
    {
        const bool listed = write || cf.Exists(fullkey("Count").c_str());
        int count = (int)tool_windows.size();
        Int("Count", count, "How many Tool Windows there are; WindowNTools lists each one's tabs in order");
        if (!write && listed)
            tool_windows.assign(std::clamp(count, 0, (int)max_tool_windows), ToolWindow());
        for (size_t k = 0; k < tool_windows.size() && listed; k++)
        {
            ToolWindow &w = tool_windows[k];
            const std::string key = "Window" + std::to_string(k + 1);
            String(key + "Name", w.name, "Empty = Tabbed Window #n");
            std::string list;
            for (int t : w.tools)
                list += (list.empty() ? "" : ",") + std::string(ToolWindows::configKey(t));
            String(key + "Tools", list, "Its tools, in tab order");
            if (!write)
            {
                w.tools.clear();
                size_t start = 0;
                while (start <= list.size())
                {
                    size_t end = list.find(',', start);
                    if (end == std::string::npos)
                        end = list.size();
                    std::string name = list.substr(start, end - start);
                    name.erase(0, name.find_first_not_of(' '));
                    name.erase(name.find_last_not_of(' ') + 1);
                    const int t = ToolWindows::toolByKey(name);
                    if (t >= 0 && ToolWindows::dockable(t) && std::find(w.tools.begin(), w.tools.end(), t) == w.tools.end())
                        w.tools.push_back(t);
                    start = end + 1;
                }
            }
            Int(key + "Left", w.x, "Saved left position in screen pixels (-2147483648 = let the window manager place it)");
            Int(key + "Top", w.y);
            Int(key + "Width", w.width, "Saved size (0 = fit the first tab)");
            Int(key + "Height", w.height);
            std::string front = w.front >= 0 && w.front < num_tools ? ToolWindows::configKey(w.front) : "";
            String(key + "Front", front, "The tab in front");
            if (!write)
                w.front = ToolWindows::toolByKey(front);
            Bool(key + "Open", w.open, "Open when the emulator last closed");
        }
        if (!write && !listed)
        {
            // Before the manager: each tool's "in a Tool Window" tick, tab order and window number.
            struct Old { int tool, window, order; };
            std::vector<Old> old;
            int windows = 1;
            for (int t = 0; t < num_tools; t++)
            {
                const std::string key = std::string("Tools::") + ToolWindows::configKey(t);
                if (!ToolWindows::dockable(t) || !cf.GetBool((key + "InToolWindow").c_str(), false))
                    continue;
                const int window = std::clamp((int)cf.GetInt((key + "ToolWindow").c_str(), 1), 1, (int)max_tool_windows);
                old.push_back({ t, window, (int)cf.GetInt((key + "TabOrder").c_str(), -1) });
                windows = std::max(windows, window);
            }
            std::sort(old.begin(), old.end(), [](const Old &a, const Old &b) {
                const int ra = a.order >= 0 ? a.order : a.tool, rb = b.order >= 0 ? b.order : b.tool;
                return ra != rb ? ra < rb : a.tool < b.tool;
            });
            tool_windows.clear();
            for (int n = 1; n <= windows; n++)
            {
                ToolWindow w;
                for (const Old &o : old)
                    if (o.window == n)
                        w.tools.push_back(o.tool);
                const std::string place = n == 1 ? std::string("Tools::ToolWindow") : "Tools::ToolWindow" + std::to_string(n);
                w.x = cf.GetInt((place + "Left").c_str(), INT_MIN);
                w.y = cf.GetInt((place + "Top").c_str(), INT_MIN);
                w.width = cf.GetInt((place + "Width").c_str(), 0);
                w.height = cf.GetInt((place + "Height").c_str(), 0);
                const int front = cf.GetInt((place + "Tab").c_str(), -1);
                w.front = front >= 0 && front < num_tools ? front : -1;
                // "<tool>Open" was the tool's wherever it was: now its Tool Window's.
                for (int t : w.tools)
                    if (tools[t].open)
                    {
                        w.open = true;
                        tools[t].open = false;
                    }
                if (n == 1 || !w.tools.empty())
                    tool_windows.push_back(w);
            }
        }
        if (!write && tool_windows.empty())
            tool_windows.emplace_back();
    }
    EndSection();

    // The Tools viewers' options as last set, named as win32's [Viewers].
    BeginSection("Viewers");
    {
        const char *rate = "Auto update at most once per this many ms: 0 (every frame), 250, 500, 1000 or 2000";
        static const char *const names[num_viewers] = { "TileViewer", "TilemapViewer", "SpriteViewer",
                                                        "GBTileViewer", "GBTilemapViewer", "GBSpriteViewer" };
        for (int v = 0; v < num_viewers; v++)
        {
            const std::string key = names[v];
            ViewerPrefs &p = viewers[v];
            Int(key + "Zoom", p.zoom, "Zoom, 1-9");
            if (v != eViewerSprite && v != eViewerGBSprite)
                Bool(key + "Grid", p.grid, "true to show the tile grid");
            Int(key + "Background", p.background, "The Background list's entry, counted from 0");
            if (v == eViewerTilemap)
                Int(key + "PanelWidth", p.panel_width, "The info panel's width in pixels left of the map: 0 hidden, -1 as made");
            Int(key + "RefreshRate", p.rate_ms, rate);
            if (v == eViewerTilemap || v == eViewerGBTilemap)
            {
                Bool(key + "LayerStack", p.layer_stack, "true to open with the Layer stack on");
                Bool(key + "CopyHighlightedLayers", p.copy_highlighted, "true for Copy and Export to take only the Layer stack's highlighted rows");
            }
            if (v == eViewerSprite)
                Bool(key + "ScreenOutline", p.overlay, "true to outline the visible screen");
            if (v == eViewerGBTilemap)
                Bool(key + "Viewport", p.overlay, "true to outline the screen's viewport");
            if (v == eViewerGBSprite)
                Bool(key + "ShowScreen", p.overlay, "true to show the screen area");
            if (!write)
                p.zoom = std::clamp(p.zoom, 1, 9);
        }
        Bool("SnapToGrid", viewer_snap_to_grid, "true for the viewers' Snap to Grid: the Rectangle Select takes whole tiles");
    }
    EndSection();

    BeginSection("General");
    Bool("FullscreenOnOpen", fullscreen_on_open, "Enter fullscreen automatically when a ROM is opened");
    Bool("DisableScreensaver", disable_screensaver, "Stop the system screensaver from starting while a game is running");
    Bool("PauseEmulationWhenUnfocused", pause_emulation_when_unfocused, "Pause the game whenever the Snes9x window loses focus");

    Bool("ShowFrameRate", show_frame_rate, "Show the frames-per-second counter on screen");
    Bool("ShowIndicators", show_indicators, "Show on-screen indicators for turbo, pause, rewind, etc.");
    Bool("ShowPressedKeys", show_pressed_keys, "Show the controller buttons being pressed on screen");
    Bool("ShowTime", show_time, "Show the current wall-clock time on screen");
    String("Language", language, "UI language: a catalog code from i18n/<code>.po (e.g. de, pt_BR), chosen in File > Language; empty = English");
    EndSection();

    BeginSection("Window");
    Int("Icon", window_icon, "Which of the four bundled logos (1-4) the window shows, chosen via File > Choose Icon");
    Bool("WriteIconToLauncher", write_icon_to_launcher, "Also write the chosen logo into ~/.local/share/icons so the launcher, dock and task bar show it (turn off to put the original icon back)");
    Bool("AlwaysOnTop", always_on_top, "Keep the window above all other windows");
    Bool("DisableResize", lock_screen_resize, "Lock the window size, so the frame cannot be dragged with the mouse (avoids accidental resizes in Super Scope games)");
    EndSection();

    BeginSection("Display");
    if (write) // what the Toggle backdrop shortcut left it at
        backdrop_step = S9xGetBackdropStep();
    Int("Backdrop", backdrop_step, "The Toggle backdrop color: 0=game's own, 1=magenta, 2=green, 3=cyan, 4=checkerboard");
    if (!write && (backdrop_step < 0 || backdrop_step >= S9X_BACKDROP_STEPS))
        backdrop_step = 0;
    String("BackdropCycle", backdrop_cycle, "the colors the Toggle backdrop shortcut steps through after Game's Own, in order: 1=magenta, 2=green, 3=cyan, 4=checkerboard; a leading - skips one");
    if (!write)
    {
        // Bad text gives the default, written back as such.
        S9xBackdropCycle cycle;
        char text[32];
        S9xParseBackdropCycle(backdrop_cycle.c_str(), cycle);
        S9xFormatBackdropCycle(cycle, text, sizeof(text));
        backdrop_cycle = text;
    }
    String("DisplayDriver", display_driver, "Rendering backend (e.g. vulkan, opengl)");
    Int("DisplayDevice", display_device_index, "Index of the GPU/output to render on (0 = default)");
    Bool("VSync", enable_vsync, "Synchronize to the monitor's refresh to avoid tearing");
    Bool("ReduceInputLag", reduce_input_lag, "Wait for each frame to finish drawing before continuing (lower lag, may cost speed)");
    Bool("BilinearFilter", bilinear_filter, "Smooth the scaled image");
    Bool("AdjustForVRR", adjust_for_vrr, "Adjust timing for variable-refresh-rate (FreeSync/G-Sync) displays");
    Bool("UseShader", use_shader, "Apply the shader named in Shader below");
    String("Shader", shader, "Path to the shader preset used when UseShader is on");
    String("LastShaderFolder", last_shader_folder, "Folder last browsed for a shader");

    Bool("ScaleImage", scale_image, "Scale the image to fit the window");
    Bool("MaintainAspectRatio", maintain_aspect_ratio, "Keep the correct proportions when scaling instead of stretching");
    Bool("UseIntegerScaling", use_integer_scaling, "Restrict scaling to whole-number multiples to keep pixels even");
    Int("AspectRatioNumerator", aspect_ratio_numerator, "Aspect-ratio width term (e.g. 4 in 4:3)");
    Int("AspectRatioDenominator", aspect_ratio_denominator, "Aspect-ratio height term (e.g. 3 in 4:3)");
    Bool("ShowOverscan", show_overscan, "Show the overscan area at the top and bottom that most games hide");
    Bool("Transparency", transparency_effects, "Render the SNES colour-math/transparency effects (turn off only for troubleshooting)");
    Bool("BilinearMode7", bilinear_mode7, "Smooth Mode 7 backgrounds by blending neighbouring texels (a real SNES draws them blocky)");
    Bool("BlendHiRes", blend_hires, "Horizontally blend hi-res (512-wide) frames so games that alternate columns for a transparency effect look as intended with filters that do not account for this");
    Int("Widescreen", widescreen, "Widescreen width for supported games, in extra columns per side: 0 (none), 48 (352 wide, 16:9), 64 (384, 2:1), 96 (448, experimental), 112 (480, experimental). The patch is applied in memory only");
    Enum("HighResolutionEffect", high_resolution_effect, { "LeaveAlone", "ScaleDown", "ScaleUp" }, "How to handle hi-res (512-wide) frames: LeaveAlone, ScaleDown, or ScaleUp");
    Int("3DDisplayBG1Depth", view3d_layer_depth[0], "Video > 3D Display: BG1's thickness under Apply Depth, in pixels (0-32, 0 = flat)");
    Int("3DDisplayBG2Depth", view3d_layer_depth[1], "Video > 3D Display: BG2's thickness under Apply Depth, in pixels (0-32, 0 = flat)");
    Int("3DDisplayBG3Depth", view3d_layer_depth[2], "Video > 3D Display: BG3's thickness under Apply Depth, in pixels (0-32, 0 = flat)");
    Int("3DDisplayBG4Depth", view3d_layer_depth[3], "Video > 3D Display: BG4's thickness under Apply Depth, in pixels (0-32, 0 = flat)");
    Int("3DDisplaySpritesDepth", view3d_layer_depth[4], "Video > 3D Display: the sprites' thickness under Apply Depth, in pixels (0-32, 0 = flat)");
    Int("3DDisplayBackdropDepth", view3d_layer_depth[5], "Video > 3D Display: the backdrop's thickness under Apply Depth, in pixels (0-32, 0 = flat)");
    Int("3DDisplayBG1Position", view3d_layer_position[0], "Video > 3D Display: BG1's place in the stack, moved nearer (+) or farther (-), in lines (-120 to 120)");
    Int("3DDisplayBG2Position", view3d_layer_position[1], "Video > 3D Display: BG2's place in the stack, moved nearer (+) or farther (-), in lines (-120 to 120)");
    Int("3DDisplayBG3Position", view3d_layer_position[2], "Video > 3D Display: BG3's place in the stack, moved nearer (+) or farther (-), in lines (-120 to 120)");
    Int("3DDisplayBG4Position", view3d_layer_position[3], "Video > 3D Display: BG4's place in the stack, moved nearer (+) or farther (-), in lines (-120 to 120)");
    Int("3DDisplaySpritesPosition", view3d_layer_position[4], "Video > 3D Display: the sprites' place in the stack, moved nearer (+) or farther (-), in lines (-120 to 120)");
    Int("3DDisplayBackdropPosition", view3d_layer_position[5], "Video > 3D Display: the backdrop's place in the stack, moved nearer (+) or farther (-), in lines (-120 to 120)");
    Bool("3DDisplayDepthByTile", view3d_depth_by_tile, "Video > 3D Display: give solid tiles and bigger sprites more depth under Apply Depth");
    Int("3DDisplaySolidTiles", view3d_solid_tiles, "Video > 3D Display: a solid tile's thickness with depth by tile, in percent of its layer's (100-400)");
    Int("3DDisplayRoundness", view3d_roundness, "Video > 3D Display: Apply Smoothing's corner rounding, in quarter pixels (1-12)");
    Int("3DDisplayEdgeRadius", view3d_edge_radius, "Video > 3D Display: Apply Round Sharp Edges' radius, in pixels (1-12)");
    Int("3DDisplayShape", view3d_shape, "Video > 3D Display: the layers' shape under Apply Depth (0 slabs, 1 clay, 2 voxels)");
    Int("3DDisplayLightDirection", view3d_light_direction, "Video > 3D Display: where the light comes from, in degrees clockwise from straight above (0-359)");
    Int("3DDisplayLightHeight", view3d_light_height, "Video > 3D Display: the light's height above the layers' plane, in degrees (10-80)");
    Int("3DDisplayBG1Shadow", view3d_layer_shadow[0], "Video > 3D Display: how dark BG1's shadow is under Apply Shadows, in percent (0-100, 0 = none)");
    Int("3DDisplayBG2Shadow", view3d_layer_shadow[1], "Video > 3D Display: how dark BG2's shadow is under Apply Shadows, in percent (0-100, 0 = none)");
    Int("3DDisplayBG3Shadow", view3d_layer_shadow[2], "Video > 3D Display: how dark BG3's shadow is under Apply Shadows, in percent (0-100, 0 = none)");
    Int("3DDisplayBG4Shadow", view3d_layer_shadow[3], "Video > 3D Display: how dark BG4's shadow is under Apply Shadows, in percent (0-100, 0 = none)");
    Int("3DDisplaySpritesShadow", view3d_layer_shadow[4], "Video > 3D Display: how dark the sprites' shadow is under Apply Shadows, in percent (0-100, 0 = none)");
    Int("3DDisplayShadowTilt", view3d_shadow_tilt, "Video > 3D Display: shadows leaned back from each shape's foot, in degrees (0 on the layers behind, 90 on the ground)");
    Int("3DDisplayTiltShiftBlur", view3d_blur, "Video > 3D Display: Apply Tilt-Shift's blur (1-10)");
    Int("3DDisplayHaze", view3d_haze, "Video > 3D Display: Apply Haze's strength, in percent (0-100)");
    Int("3DDisplayEyeDistance", view3d_eye_distance, "Video > 3D Display: Stereo 3D's eye distance (1-20)");

    String("SoftwareFilter", software_filter, "Software scaling filter name, e.g. \"HQ2x\" or \"Blargg's NTSC (Composite)\"; empty means none");
    String("SoftwareFilterHiRes", software_filter_hires, "Software scaling filter used for hi-res (512-wide or interlaced) frames; empty means none");

    Enum("DisplayMessages", display_messages, { "Onscreen", "Inscreen", "None" }, "Where to draw on-screen messages: Onscreen, Inscreen, or None");
    Int("OSDSize", osd_size, "Size of on-screen display text in points (default 24)");

    // Key names match the win32 config (wconfig.cpp) so a shared install reads/writes
    // the same entries.
    Enum("BlendGBFrames", gb_frame_blend, { "Off", "SimpleBlend", "LCDBlend" }, "Game Boy frame-blend (Super Game Boy only): Off, SimpleBlend (fixes flicker fake-transparency), or LCDBlend (LCD-style ghosting)");
    Enum("BlendGBFramesLayer", gb_frame_blend_layer, { "All", "Background", "Window", "Sprites" }, "Which Game Boy layer the frame-blend applies to: All, Background, Window, or Sprites");
    Bool("BlendGBFramesAuto", gb_frame_blend_auto, "Auto-pick the GB frame-blend per game from a built-in known-flicker table");
    Bool("GBVideoCamera", gb_video_camera, "Feed a connected webcam into the Game Boy Camera (Pocket Camera) cartridge's image sensor");
    Int("GBVideoCameraIndex", gb_video_camera_index, "Index of the selected webcam in the device list under Display > Game Boy Image");

    Bool("ColorCorrection", color_correction, "Enable accurate color correction: the SNES curve for a SNES game, the Game Boy Color LCD one for a GB game running in color");
    Bool("AdjustmentsEnabled", color_adjustments_enabled, "Apply the gamma/contrast/saturation adjustments below");
    Int("Gamma", color_gamma, "Gamma adjustment (-100..+100, 0 = no change)");
    Int("Contrast", color_contrast, "Contrast adjustment (-100..+100, 0 = no change)");
    Int("Saturation", color_saturation, "Saturation adjustment (-100..+100, 0 = no change)");

    if (!write)
    {
        auto clamp_adjustment = [](int &v) {
            if (v < -100) v = -100;
            if (v > 100) v = 100;
        };
        clamp_adjustment(color_gamma);
        clamp_adjustment(color_contrast);
        clamp_adjustment(color_saturation);
        // A damaged file must not hand the renderer a 0 pt font or a 0:0 aspect.
        if (osd_size < 8 || osd_size > 256)
            osd_size = 24;
        if (aspect_ratio_numerator <= 0 || aspect_ratio_denominator <= 0)
        {
            aspect_ratio_numerator = 8;
            aspect_ratio_denominator = 7;
        }
    }
    EndSection();

    BeginSection("Sound");
    String("SoundDriver", sound_driver, "Audio backend name (e.g. cubeb)");
    String("SoundDevice", sound_device, "Specific output device name; empty uses the system default");
    Int("PlaybackRate", playback_rate, "Output sample rate in Hz (e.g. 48000)");
    Int("BufferSize", audio_buffer_size_ms, "Audio buffer size in milliseconds (larger is safer against crackle, adds latency)");
    Bool("AdjustInputRateAutomatically", adjust_input_rate_automatically, "Guess the input rate from the monitor's refresh rate");
    Int("InputRate", input_rate, "APU sample rate in Hz resampled to the output rate; default 32040. Nudges pitch/sync");
    Bool("DynamicRateControl", dynamic_rate_control, "Slightly bend the sample rate to keep the buffer full and avoid dropouts");
    Double("DynamicRateLimit", dynamic_rate_limit, "How far Dynamic Rate Control may bend the rate, as a fraction (e.g. 0.005 = 0.5%)");
    Bool("SuppressNRxGlitches", suppress_nrx_glitches, "Game Boy: an NRx2 rewrite on a live channel never raises its volume (hides the zombie-mode click; off = exact hardware behaviour)");
    Bool("Mute", mute_audio, "Silence all audio output");
    Bool("MuteAudioDuringAlternateSpeed", mute_audio_during_alternate_speed, "Silence audio while fast-forwarding or rewinding");
    Int("MasterVolumeRegular", master_volume_regular, "Master output volume during normal play (0..100, percent)");
    Int("MasterVolumeFastForward", master_volume_fast_forward, "Master output volume during turbo/rewind (0..100, percent)");
    Int("VolumeSGBMixSPC", sgb_mix_volume_spc, "SGB BIOS mix: SPC channel volume (0..100, percent; only active in SGB BIOS mode)");
    Int("VolumeSGBMixGB", sgb_mix_volume_gb, "SGB BIOS mix: GB channel volume (0..100, percent; only active in SGB BIOS mode)");
    Int("VolumeCartSpeaker", cart_speaker_volume, "a Game Boy cart's own speaker (HuC3/TAMA5: Pocket Family, Robopon, Tamagotchi), 0..100 percent, apart from the GB volume");
    Int("GainRegular", gain_regular, "Master pre-amp applied after the volume percentages (whole dB, 0 = unity)");
    Int("GainSGBMixSPC", sgb_mix_gain_spc, "SGB BIOS mix: SPC channel pre-amp (whole dB, 0 = unity)");
    Int("GainSGBMixGB", sgb_mix_gain_gb, "SGB BIOS mix: GB channel pre-amp (whole dB, 0 = unity)");
    if (!write)
    {
        // PulseAudio aborts on a 0 Hz sample spec, so keep a damaged file's
        // values inside the ranges the Sound panel offers.
        if (playback_rate != 96000 && playback_rate != 48000 && playback_rate != 44100)
            playback_rate = 48000;
        audio_buffer_size_ms = std::clamp(audio_buffer_size_ms, 16, 256);
        input_rate = std::clamp(input_rate, 31800, 32200);
    }
    EndSection();

    BeginSection("Emulation");
    Enum("SpeedSyncMethod", speed_sync_method, { "Timer", "TimerFrameskip", "SoundSync", "Unlimited" }, "How gameplay speed is regulated: Timer, TimerFrameskip, SoundSync, or Unlimited");
    Double("FixedFrameRate", fixed_frame_rate, "Force this frame rate in frames per second; 0 uses the console's native rate");
    Int("FastForwardSkipFrames", fast_forward_skip_frames, "How many frames to skip drawing while fast-forwarding (higher is faster)");
    Int("FastForwardSpeed", fast_forward_speed, "fast-forward speed cap in percent of normal speed (e.g. 400 = 4x), 0 = unlimited");
    Int("FastForwardSpeedGB", fast_forward_speed_gb, "the same cap for Game Boy games (GB, GBC, Super Game Boy)");
    Int("GBTiltSensitivity", gb_tilt_sensitivity, "how far a Game Boy tilt shortcut tilts the console, in percent of 1 g (10-200)");
    Int("GBTiltSource", gb_tilt_source, "what tilts the Game Boy besides the tilt shortcuts: 0=nothing, 1=a gamepad's left stick, 2=a gamepad's motion sensor");
    Int("GBTiltSensitivityStick", gb_tilt_sensitivity_stick, "how far a full push of the stick tilts it, in percent of 1 g (10-200)");
    Int("GBTiltSensitivityMotion", gb_tilt_sensitivity_motion, "how much of the motion sensor's tilt reaches it, in percent (10-200)");
    if (!write)
    {
        // A cap under 1x would be slow motion.
        for (int *ff : { &fast_forward_speed, &fast_forward_speed_gb })
        {
            if (*ff < 0)
                *ff = 400;
            else if (*ff && *ff < 100)
                *ff = 100;
        }
        for (int *sens : { &gb_tilt_sensitivity, &gb_tilt_sensitivity_stick, &gb_tilt_sensitivity_motion })
            *sens = std::clamp(*sens, 10, 200);
        if (gb_tilt_source < 0 || gb_tilt_source > 2)
            gb_tilt_source = 0;
    }
    Int("RewindBufferSize", rewind_buffer_size, "Memory (in MB) reserved for rewind; 0 disables rewind");
    Int("RewindFrameInterval", rewind_frame_interval, "Save a rewind snapshot every N frames");
    Int("RunAhead", run_ahead_frames, "Number of frames to run ahead for reduced input latency (0 = off, 1-4)");
    Bool("AVIHiRes", avi_hires, "true to record AVI in Hi-Res scale (512x448 instead of 256x224)");
    Bool("AllowInvalidVRAMAccess", allow_invalid_vram_access, "Let games make the VRAM accesses real hardware blocks (off for accuracy; on only for a few broken hacks)");
    Bool("SnapshotScreenshots", snapshot_screenshots, "Store a screenshot inside each save state, for the save/load-with-preview dialog");
    Bool("AllowOpposingDpadDirections", allow_opposing_dpad_directions, "Allow the D-Pad to press both left+right or up+down at once");
    Int("Overclock", overclock, "CPU overclock: 0 none, 1 auto-FastROM, 2 low, 3 high (reduces slowdown; inaccurate, can break games)");
    Int("OverclockScanlines", overclock_scanlines, "CPU overclock: extra scanlines per frame where only the CPU runs, so sound timing is unchanged (0 = off; works with Overclock; reduces slowdown, can break games)");
    Bool("RemoveSpriteLimit", remove_sprite_limit, "Draw more sprites per line than the hardware allows (reduces flicker, may glitch)");
    Bool("EnableShadowBuffer", enable_shadow_buffer, "Use a separate echo buffer so the SPC echo can't overwrite APU RAM");
    Int("SuperFXClockMultiplier", superfx_clock_multiplier, "SuperFX (GSU) chip speed as a percentage of normal (50-400; 100 = accurate). Higher reduces slowdown in Star Fox and other SuperFX games");
    // Audio interpolation. The legacy "SoundFilter" key used a token map whose
    // first three entries were scrambled (indices 0-2 wrote the wrong word, so
    // the default Gaussian was saved as "Linear"). Write a corrected
    // "SoundInterpolation" key going forward, and migrate old configs by decoding
    // the legacy key with its original buggy map so the real value is preserved
    // rather than silently changed. sound_filter is used directly as the combo
    // index and as Settings.InterpolationMethod, so only the on-disk token was
    // ever wrong.
    const std::vector<const char *> sound_filter_map = { "Nearest", "Linear", "Gaussian", "Cubic", "Sinc" };
    if (write)
    {
        Enum("SoundInterpolation", sound_filter, sound_filter_map, "Audio interpolation filter: Nearest, Linear, Gaussian (hardware-accurate default), Cubic, or Sinc");
    }
    else if (cf.Exists(fullkey("SoundInterpolation").c_str()))
    {
        Enum("SoundInterpolation", sound_filter, sound_filter_map);
    }
    else
    {
        const std::vector<const char *> legacy_sound_filter_map = { "Gaussian", "Nearest", "Linear", "Cubic", "Sinc" };
        Enum("SoundFilter", sound_filter, legacy_sound_filter_map);
    }
    EndSection();

    // Key path "SGB::BIOSPreference" matches the win32 config (wconfig.cpp) and
    // the CLI (snes9x.cpp) so every port reads/writes the same entry.
    BeginSection("SGB");
    Int("BIOSPreference", sgb_bios_preference, "which Super Game Boy BIOS the Automatic consoles prefer: 1=SGB1, 2=SGB2 (default)");
    Bool("GBBIOSEnabled", gb_bios_enabled, "Use dmg_boot.bin / cgb_boot.bin for the power-on logo animation when running as GB/GBC");
    Int("GBBootPolicy", gb_boot_policy, "Console for GB content, chosen in Emulation -> Game Boy Model: 0=GB, 1=GBC, 2=SGB, 4=SGB2, 7=automatic (default), 9=Super Game Boy Color. 5 and 6 were the old prefer-GB and prefer-GBC automatics and now load as 7; 3 and 8 were the SGB+GBC hacks and now load as 9");
    // Normalize what we hold, not just what the core is handed, or a config
    // naming a retired console keeps saying so however often it is loaded.
    if (!write)
    {
        if (sgb_bios_preference < 1 || sgb_bios_preference > 2)
            sgb_bios_preference = 2;
        gb_boot_policy = S9xNormalizeGBBootPolicy(gb_boot_policy);
    }
    Bool("RTCSeparateFile", gb_rtc_separate, "where an MBC3/HuC3/TAMA5 cartridge's clock is saved (Emulation -> Real Time Clock): false (default) = after the RAM in the .sav (BGB/VBA format), true = in its own .rtc file beside it");
    Bool("RTCOff", gb_rtc_off, "false (default) = the cartridge clock follows the PC's clock; true = the RTC is off and RTCTime stands in for the PC's clock (Emulation -> Real Time Clock -> Settings)");
    {
        // Unsigned to reach 2106, past where Int's range ends.
        std::string t = std::to_string(gb_rtc_time);
        String("RTCTime", t, "the date and time picked for the RTC-off clock, in Unix seconds (UTC); 0 = not picked yet");
        if (!write)
            gb_rtc_time = (uint32_t)strtoul(t.c_str(), nullptr, 10);
    }
    String("PrinterSendTo", gb_printer_send_to, "where the Game Boy Printer window sends each finished print: blank = nowhere, png or pdf = a file in the screenshots folder, printer:<name> = that printer");
    Bool("PrinterInstant", gb_printer_instant, "finish every Game Boy Printer print at once instead of at the speed of the real printer");
    Int("PrinterInk", gb_printer_ink, "color of the Game Boy Printer's prints: 0=shades of gray, 1=black and white, 2=green, 3=sepia, 4=blue, 5=red");
    Int("PrinterWindowX", gb_printer_x);
    Int("PrinterWindowY", gb_printer_y);
    Int("PrinterWindowWidth", gb_printer_width);
    Int("PrinterWindowHeight", gb_printer_height);
    Int("PrinterMagnification", gb_printer_zoom, "how large the Game Boy Printer window shows the paper (Emulation -> Game Boy Printer): 1 to 8");
    Int("RTCHuC3Format", gb_rtc_huc3_format, "how a HuC3 cartridge's clock (Robopon, Pocket Family) is saved (Emulation -> Real Time Clock -> Settings): 0 (default) = 24 bytes (VBA-M compatible), 1 = 17 bytes (BGB, SameBoy compatible), 2 = 136 bytes (mGBA compatible). Any of them loads.");
    if (gb_rtc_huc3_format < 0 || gb_rtc_huc3_format > 2)
        gb_rtc_huc3_format = 0;
    Int("GBCgbRevision", gb_cgb_revision, "Game Boy Color chip revision, from the next power-on: 0 (default) = CPU CGB E, 1 = CPU CGB C (the unit Gambatte's hardware tests were recorded on), 2 = CPU CGB D");
    Int("GBDmgRevision", gb_dmg_revision, "Game Boy chip revision, from the next power-on: 0 (default) = automatic, 1 = DMG-CPU-08 (the unit Gambatte's hardware tests were recorded on)");
    if (gb_cgb_revision < 0 || gb_cgb_revision > 2)
        gb_cgb_revision = 0;
    if (gb_dmg_revision < 0 || gb_dmg_revision > 1)
        gb_dmg_revision = 0;
    EndSection();

    // Explicit BIOS file paths; empty means that BIOS is unavailable.
    // bios_paths is the source of truth here; push it into the core on read so
    // the two agree no matter when the core is constructed relative to this.
    BeginSection("BIOS");
    for (int i = 0; i < S9X_NUM_BIOS_SLOTS; i++)
    {
        String(S9xGetBiosSlotInfo(i)->key, bios_paths[i], S9xGetBiosSlotInfo(i)->label);
        if (!write)
            S9xSetBiosPath(i, bios_paths[i].c_str());
        if (!S9xBiosSlotHasChipMode(i))
            continue;
        Int(std::string(S9xGetBiosSlotInfo(i)->key) + "Mode", chip_modes[i], "chip emulation, picked in File -> BIOS Manager: 1 = Legacy (HLE), 2 = Native (LLE), 3 = Firmware (the file above), 0 = Native (the default)");
        if (!write)
        {
            if (chip_modes[i] < S9X_CHIP_AUTO || chip_modes[i] > S9X_CHIP_FIRMWARE)
                chip_modes[i] = S9X_CHIP_AUTO;
            S9xSetChipMode(i, chip_modes[i]);
        }
    }
    EndSection();

    // Section and keys as win32 writes them.
    BeginSection("Hack");
    Bool("SFCBoxOSDBackdrop", sfcbox_osd_backdrop, "Draw SFC-Box supervisor screens over the MB90082's solid background raster (blue boot screen, like NO$SNS) instead of superimposing on the SNES video");
    Bool("SFCBoxOSDEnglish", sfcbox_osd_english, "SFC-Box supervisor screen language: false=Japanese (authentic), true=English (render-time translation; the KROM firmware and savestates stay untouched)");
    Int("SFCBoxKeyswitch", sfcbox_keyswitch, "SFC-Box keyswitch position at power-on, as the port 80h bit it grounds: 4=Options, 0=OFF, 1=ON, 2=Check Play, 3=Self Test. Follows Emulation -> Super Famicom Box -> Keyswitch");
    Int("SFCBoxKROMVersion", sfcbox_krom_version, "SFC-Box supervisor firmware to boot when the KROM file holds both: 1=KROM 1.00, 2=KROM 2.00. Follows Emulation -> Super Famicom Box -> BIOS");
    Bool("NSSJoypadWatchdog", nss_joypad_watchdog, "Nintendo Super System: let the supervisor throw a game off the machine when it stops reading the joypads, as a real cabinet does with a crashed one. No menu entry on purpose: Lethal Weapon trips it while uploading its sound driver");
    Int("NSSDipSwitches", nss_dip_switches, "Nintendo Super System: the cartridge's eight DIP switches, as a bitmask the game reads at $4100 (Emulation -> Nintendo Super System names each one per game); 12 (0x0c) is the factory setting");
    Int("PowerFest94TimeLimit", pf94_timer_minutes, "PowerFest '94 event cart session length in minutes (DIP switches, 3-18)");
    Int("PowerFest94TimerDisplay", pf94_timer_display, "PowerFest '94 session timer display: 0=none, 1=on screen, 2=window title");
    Int("CampusChallenge92TimeLimit", cc92_timer_minutes, "Campus Challenge '92 event cart session length in minutes (DIP switches, 3-18)");
    Int("CampusChallenge92TimerDisplay", cc92_timer_display, "Campus Challenge '92 session timer display: 0=none, 1=on screen, 2=window title");
    if (!write)
    {
        for (int *m : { &pf94_timer_minutes, &cc92_timer_minutes })
            if (*m < 3 || *m > 18)
                *m = 6;
        for (int *d : { &pf94_timer_display, &cc92_timer_display })
            if (*d < 0 || *d > 2)
                *d = 0;
    }
    EndSection();

    BeginSection("Ports");
    Bool("AutomapGamepads", automap_gamepads, "Automatically map newly connected gamepads to a sensible default layout");
    Bool("EnableRumble", enable_rumble, "on to pass rumble-cart motor effects (LRG SNES releases, Game Boy rumble carts) to the gamepads bound to Joypad 1");
    Bool("SwapRumbleMotors", swap_rumble_motors, "on to swap the left and right rumble motors, for gamepads wired the other way round");
    // Names follow the PortConfiguration enum order. The first three
    // devices keep the values older configs wrote; the two legacy joypad
    // names (OneController, TwoControllers) simply fall through to the
    // Joypads default.
    Enum("PortConfiguration", port_configuration, { "Joypads", "Mouse", "SuperScope", "Multitap", "Justifier", "MouseSwapped", "Multitap8", "DualJustifiers", "MacsRifle", "Pachinko" }, "What is plugged into the console's controller ports: Joypads, Mouse, SuperScope, Multitap, Justifier, MouseSwapped, Multitap8, DualJustifiers, MacsRifle, or Pachinko (the Sunsoft Pachinko controller in port 2)");
    Bool("SuperScopeCrosshair", superscope_crosshair_visible, "true to draw the Super Scope's crosshair on screen");
    Enum("PadPictureStyle", pad_picture_style, { "USA", "Europe", "Japan" }, "Controller picture in the Controllers settings: USA, Europe or Japan");
    EndSection();

    for (int c = 0; c < num_controllers; c++)
    {
        BeginSection("Controller_" + std::to_string(c));

        for (int y = 0; y < num_controller_bindings; y++)
            for (int x = 0; x < allowed_bindings; x++)
            {
                const char *names[] = {"Up",      "Down",    "Left",    "Right",
                                       "A",       "B",       "X",       "Y",
                                       "L",       "R",       "Start",   "Select",
                                       "Turbo_A", "Turbo_B", "Turbo_X", "Turbo_Y",
                                       "Turbo_L", "Turbo_R"};
                std::string keyname = names[y] + std::to_string(x);
                Binding(keyname, binding.controller[c].buttons[y * allowed_bindings + x]);
            }

        EndSection();
    }

    BeginSection("Pachinko");
    for (int y = 0; y < num_pachinko_bindings; y++)
        for (int x = 0; x < allowed_bindings; x++)
        {
            const char *names[] = { "Stronger", "Weaker", "Stop" };
            Binding(names[y] + std::to_string(x), binding.pachinko.buttons[y * allowed_bindings + x]);
        }
    EndSection();

    BeginSection("Shortcuts");
    for (int i = 0; i < num_shortcuts; i++)
    {
        Binding(getShortcutNames()[i] + std::to_string(0), binding.shortcuts[i * 4]);
        Binding(getShortcutNames()[i] + std::to_string(1), binding.shortcuts[i * 4 + 1]);
        Binding(getShortcutNames()[i] + std::to_string(2), binding.shortcuts[i * 4 + 2]);
        Binding(getShortcutNames()[i] + std::to_string(3), binding.shortcuts[i * 4 + 3]);
    }
    EndSection();

    // Each *Location picks where that file type lives; the matching *Folder is
    // only used when the location is set to Custom.
    BeginSection("Files");
    Enum("SRAMLocation", sram_location, { "ROMDirectory", "ConfigDirectory", "Custom" }, "Where battery saves (.srm) go: ROMDirectory, ConfigDirectory, or Custom");
    Enum("StateLocation", state_location, { "ROMDirectory", "ConfigDirectory", "Custom" }, "Where save states go: ROMDirectory, ConfigDirectory, or Custom");
    Enum("CheatLocation", cheat_location, { "ROMDirectory", "ConfigDirectory", "Custom" }, "Where cheat files go: ROMDirectory, ConfigDirectory, or Custom");
    Enum("PatchLocation", patch_location, { "ROMDirectory", "ConfigDirectory", "Custom" }, "Where ROM patches are looked for: ROMDirectory, ConfigDirectory, or Custom");
    Enum("ExportLocation", export_location, { "ROMDirectory", "ConfigDirectory", "Custom" }, "Where exported files go: ROMDirectory, ConfigDirectory, or Custom");
    Enum("BIOSLocation", bios_location, { "ROMDirectory", "ConfigDirectory", "Custom" }, "Where BIOS images are looked for: ROMDirectory, ConfigDirectory, or Custom");
    Enum("ProfileLocation", profile_location, { "ROMDirectory", "ConfigDirectory", "Custom" }, "Where saved profiles (layer stack orders) go: ROMDirectory, ConfigDirectory, or Custom");

    String("SRAMFolder", sram_folder, "Custom folder for battery saves (used when SRAMLocation is Custom)");
    String("StateFolder", state_folder, "Custom folder for save states (used when StateLocation is Custom)");
    String("CheatFolder", cheat_folder, "Custom folder for cheat files (used when CheatLocation is Custom)");
    String("PatchFolder", patch_folder, "Custom folder for ROM patches (used when PatchLocation is Custom)");
    String("ExportFolder", export_folder, "Custom folder for exported files (used when ExportLocation is Custom)");
    String("BIOSFolder", bios_folder, "Custom folder for BIOS images (used when BIOSLocation is Custom)");
    String("ProfileFolder", profile_folder, "Custom folder for saved profiles (used when ProfileLocation is Custom)");

    Int("SRAMSaveInterval", sram_save_interval, "Auto-write the battery save this many seconds after the game changes it (0 = only on exit/reset)");
    EndSection();

    BeginSection("RetroAchievements");
    Bool("Enabled", ra_enabled, "Connect to RetroAchievements and track achievements");
    Bool("HardcoreMode", ra_hardcore_mode, "Disable save states, cheats and rewind for competitive achievement earning");
    String("Username", ra_username, "RetroAchievements account name");
    String("ApiToken", ra_api_token, "Login token issued by RetroAchievements (not your password); cleared on logout");
    String("EmulatorName", ra_emulator_name, "Client name reported to the RetroAchievements server");
    EndSection();

    // The client name drives the RetroAchievements User-Agent, and only the
    // registered "SuperSnes9x" identity is accepted there, so pin it on load
    // rather than trusting whatever a stale or hand-edited config holds.
    if (!write && ra_emulator_name != "SuperSnes9x")
        ra_emulator_name = "SuperSnes9x";

    if (write)
    {
        ConfigFile::SetProgramName("SuperSnes9x");
        ConfigFile::SetNiceAlignment(config_nice_alignment);
        ConfigFile::SetShowComments(config_show_comments);
        cf.SaveTo(filename.c_str());
    }
}

void EmuConfig::setVRRConfig(bool enable)
{
    if (enable == vrr_enabled)
        return;

    if (!adjust_for_vrr && enable)
        return;

    vrr_enabled = enable;

    if (enable)
    {
        saved_fixed_frame_rate = fixed_frame_rate;
        saved_input_rate = input_rate;
        saved_speed_sync_method = speed_sync_method;
        saved_enable_vsync = enable_vsync;

        fixed_frame_rate = 0.0;
        input_rate = 32040;
        enable_vsync = true;
        speed_sync_method = eTimer;
    }
    else
    {
        fixed_frame_rate = saved_fixed_frame_rate;
        input_rate = saved_input_rate;
        speed_sync_method = saved_speed_sync_method;
        enable_vsync = saved_enable_vsync;
    }
}

bool EmuConfig::portConfigurationUsesPointer(int configuration)
{
    switch (configuration)
    {
    case eMouse:
    case eMouseSwapped:
        return true;
    default:
        return portConfigurationUsesGun(configuration);
    }
}

bool EmuConfig::portConfigurationUsesGun(int configuration)
{
    switch (configuration)
    {
    case eSuperScope:
    case eJustifier:
    case eDualJustifiers:
    case eMacsRifle:
        return true;
    default:
        return false;
    }
}
