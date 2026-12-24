/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include <algorithm>
#include <cstdlib>
#include <sys/stat.h>
#include <filesystem>

#include "fmt/format.h"
#include "gtk_config.h"
#include "gtk_s9x.h"
#include "gtk_display.h"
#include "gtk_tool_windows.h"
#include "gtk_ppu_viewer.h"
#include "gtk_3d_view.h"
#include "conffile.h"
#include "gfx.h"
#include "memmap.h"
#include "biosmanager.h"
#include "cheats.h"
#include "apu/apu.h"
#include "netplay.h"
#include "controls.h"

namespace fs = std::filesystem;

std::string get_config_dir()
{
    // Find config directory
    char *env_home = getenv("HOME");
    char *env_xdg_config_home = getenv("XDG_CONFIG_HOME");

    if (!env_home && !env_xdg_config_home)
    {
        return std::string{".supersnes9x"};
    }

    fs::path config;
    // If XDG_CONFIG_HOME is set, use that, otherwise guess default
    if (env_xdg_config_home)
    {
        config = env_xdg_config_home;
        config /= "supersnes9x";
    }
    else
    {
        config = env_home;
        config /= ".config/supersnes9x";
    }

    if (!fs::exists(config))
        fs::create_directories(config);

    return config;
}

std::string get_config_file_name()
{
    return get_config_dir() + "/super-snes9x-gtk.conf";
}

void S9xParsePortConfig(ConfigFile &conf, int pass)
{
}

Snes9xConfig::Snes9xConfig()
{
    joystick_threshold = 40;
    xrr_crtc_info = nullptr;
    xrr_screen_resources = nullptr;
}

Snes9xConfig::~Snes9xConfig()
{
    if (xrr_crtc_info)
        XRRFreeCrtcInfo(xrr_crtc_info);
    if (xrr_screen_resources)
        XRRFreeScreenResources(xrr_screen_resources);
}

int Snes9xConfig::load_defaults()
{
    {
        // Video -> 3D Display -> Settings...'s amounts; the menu's switches are not saved.
        layer3d::Options &o = S9x3DOptions();
        const layer3d::Options fresh;
        for (int l = 0; l < layer3d::kLayers; l++)
        {
            o.layerDepth[l] = fresh.layerDepth[l];
            o.layerPosition[l] = fresh.layerPosition[l];
        }
        o.tiles = fresh.tiles;
        o.solidTiles = fresh.solidTiles;
        o.roundness = fresh.roundness;
        o.edgeRadius = fresh.edgeRadius;
    }

    full_screen_on_open = false;
    change_display_resolution = false;
    xrr_index = 0;
    scale_to_fit = true;
    maintain_aspect_ratio = true;
    aspect_ratio = 0; // square pixels, as win32's default
    scale_method = 0;
    hires_scale_method = 0;
    overscan = false;
    blend_hires = true;
    save_sram_after_secs = 0;
    rom_loaded = false;
    multithreading = false;
    splash_image = SPLASH_IMAGE_STARFIELD;
    display_driver = "opengl";
    allow_opengl = false;
    allow_xv = false;
    allow_xrandr = false;
    auto_vrr = false;
    osd_size = 24;
    force_inverted_byte_order = false;
    hires_effect = HIRES_NORMAL;
    pause_emulation_on_switch = false;
    num_threads = 2;
    mute_sound = false;
    mute_sound_turbo = false;
    enable_rumble = true;
    swap_rumble_motors = false;
    pad_picture_style = 0;
    fullscreen = false;
    ui_visible = true;
    default_esc_behavior = 1;
    prevent_screensaver = false;
    sound_driver = 0;
    sound_buffer_size = 48;
    sound_playback_rate = 7;
    sound_input_rate = 32040;
    auto_input_rate = false;
    movie_default_read_only = true;
    movie_default_from_reset = false;
    movie_default_clear_sram = false;
    avi_hires = false;
    master_volume_regular = 100;
    master_volume_fast_forward = 100;
    sgb_mix_volume_spc = 50;
    sgb_mix_volume_gb = 50;
    cart_speaker_volume = 50;
    gain_regular = 0;
    sgb_mix_gain_spc = 0;
    sgb_mix_gain_gb = 0;
    last_directory.clear();
    last_shader_directory.clear();
    lua_last_directory.clear();
    lua_recent_scripts.clear();
    lua_open_scripts.clear();
    lua_window_width = lua_window_height = lua_font_size = 0;
    lua_show_reference = true;
    lua_break_on_error = false;
    lua_panel_height = 0;
    backdrop_step = 0;
    backdrop_cycle = "1,2,3,4";
    fast_forward_speed = 400;
    fast_forward_speed_gb = 400;
    gb_tilt_source = 0;
    for (int &sens : gb_tilt_sensitivity)
        sens = 100;
    hex_editor_columns = 16;
    hex_editor_show_characters = true;
    gb_printer_send_to.clear();
    gb_printer_ink = 0;
    gb_printer_x = gb_printer_y = gb_printer_width = gb_printer_height = 0;
    gb_printer_instant = false;
    gb_printer_zoom = 2;
    hex_editor_high_density = false;
    hex_editor_show_tooltips = true;
    window_width = -1;
    window_height = -1;
    preferences_width = -1;
    preferences_height = -1;
    shader_parameters_width = -1;
    shader_parameters_height = -1;
    enable_icons = true;
    window_icon = 1;
    language.clear();
    write_icon_to_launcher = true;
    always_on_top = false;
    lock_screen_resize = false;
    current_display_tab = 0;
    sram_directory.clear();
    export_directory.clear();
    savestate_directory.clear();
    cheat_directory.clear();
    profile_directory.clear();
    patch_directory.clear();
    bios_directory = "Bios";
    screensaver_needs_reset = false;
    ntsc_setup = snes_ntsc_composite;
    ntsc_scanline_intensity = 1;
    scanline_filter_intensity = 0;
    Settings.BilinearFilter = false;
    // Game Boy frame blending (Super Game Boy only) — single stored value in Settings,
    // same as the win32 frontend. 0=off, 1=Simple Blend, 2=LCD Blend; layer 0=all,
    // 1=bg, 2=window, 3=sprites; Auto picks both per-game from a built-in table.
    Settings.GBFrameBlend = 0;
    Settings.GBFrameBlendLayer = 0;
    Settings.GBFrameBlendAuto = true;
    // Game Boy Camera webcam feed (Display Settings > Game Boy Image), stored in
    // Settings like on win32. Off by default; index into the enumerated list.
    Settings.GBVideoCamera = false;
    Settings.GBVideoCameraIndex = 0;
    Settings.ColorCorrection = false;
    Settings.AdjustmentsEnabled = false;
    Settings.Gamma = 0;
    Settings.Contrast = 0;
    Settings.Saturation = 0;
    netplay_activated = false;
    netplay_server_up = false;
    netplay_is_server = false;
    netplay_sync_reset = true;
    netplay_send_rom = false;
    netplay_default_port = 6096;
    netplay_max_frame_loss = 10;
    netplay_last_rom.clear();
    netplay_last_host.clear();
    netplay_last_port = 6096;
    ra_enabled = false;
    ra_hardcore_mode = false;
    ra_username.clear();
    ra_api_token.clear();
    ra_emulator_name = "SuperSnes9x";
    modal_dialogs = true;
    config_show_comments = true;
    config_nice_alignment = true;
    current_save_slot = 0;
    current_save_bank = 0;
    Settings.ApplyCheats = true;
    S9xCheatsEnable();

    rewind_granularity = 5;
    rewind_buffer_size = 0;
    Settings.Rewinding = false;
    Settings.RunAhead = 0;
    Settings.InRunAhead = false;

    sync_to_vblank = true;
    use_shaders = false;
    shader_filename.clear();
    reduce_input_lag = false;

    controller_option = CONTROLLER_JOYPADS;
    superscope_crosshair_visible = true;
    valid_controller_options = 0xffff;
    controller_option_before_rom = -1;

    /* Snes9x Variables */
    // The controller-device master flags are set per controller option in
    // S9xApplyControllerOption().
    Settings.UpAndDown = false;
    Settings.AutoSaveDelay = 0;
    Settings.SkipFrames = THROTTLE_TIMER_FRAMESKIP;
    Settings.Transparency = true;
    Settings.BilinearMode7 = false;
    S9xSetWidescreenDefaults(&Settings.Widescreen);
    // Draw messages into the SNES image (pixel font) instead of the on-screen
    // overlay, so they also land in screenshots, AVIs and the XV/Cairo drivers.
    Settings.AutoDisplayMessages = false;
    Settings.DisplayTime = false;
    Settings.DisplayFrameRate = false;
    Settings.DisplayIndicators = false;
    /* Embed a screenshot in each snapshot so the save/load-with-preview
     * dialog has something to show, as win32 does by default. */
    Settings.SnapshotScreenshots = true;
    Settings.SixteenBitSound = true;
    Settings.Stereo = true;
    Settings.ReverseStereo = false;
    Settings.SoundPlaybackRate = 48000;
    Settings.StopEmulation = true;
    Settings.FrameTimeNTSC = 16639;
    Settings.FrameTimePAL = 20000;
    Settings.FrameTime = Settings.FrameTimeNTSC;
    Settings.BlockInvalidVRAMAccessMaster = true;
    Settings.SoundSync = false;
    Settings.DynamicRateControl = false;
    Settings.DynamicRateLimit = 5;
    Settings.InterpolationMethod = DSP_INTERPOLATION_GAUSSIAN;
    Settings.HDMATimingHack = 100;
    Settings.SuperFXClockMultiplier = 100;
    Settings.NetPlay = false;
    NetPlay.Paused = false;
    NetPlay.MaxFrameSkip = 10;
    Settings.TurboSkipFrames = 15;
    Settings.DisplayPressedKeys = false;
    Settings.InitialInfoStringTimeout   =  120;
    Settings.SGB_BIOSPreference = 2;
    Settings.GB_BIOSEnabled = TRUE;
    Settings.GBSuppressNRxGlitches = FALSE;
    Settings.GBBootPolicy = S9X_GBBOOT_AUTO;
    Settings.GBRTCSeparate = false;
    Settings.GBRTCOff = false;
    Settings.GBRTCTime = 0;
    Settings.GBRTCHuC3Format = 0;
    Settings.GBCgbRevision = 0;
    Settings.GBDmgRevision = 0;
    Settings.NSSDipSwitches = 0x0c;
    Settings.NSSJoypadWatchdog = false;
    Settings.SFCBoxOSDBackdrop = true;
    Settings.SFCBoxOSDEnglish = false;
    Settings.SFCBoxKeyswitch = 1;
    Settings.SFCBoxKROMVersion = 1;
    Settings.PF94TimerMinutes = 6;
    Settings.PF94TimerDisplay = 0;
    Settings.CC92TimerMinutes = 6;
    Settings.CC92TimerDisplay = 0;
    
    Settings.GBLinkPort = 8765;

#ifdef ALLOW_CPU_OVERCLOCK
    Settings.MaxSpriteTilesPerLine = 34;
    Settings.OneClockCycle = 6;
    Settings.OneSlowClockCycle = 8;
    Settings.TwoClockCycles = 12;
#endif

    for (auto &joypad : pad)
    {
        joypad.data.fill(Binding());
    }

    // The Sunsoft Pachinko: Stronger, Weaker, Stop
    pad[PACHINKO_SLOT].data[0] = Binding(GDK_KEY_e, false, false, false);
    pad[PACHINKO_SLOT].data[1] = Binding(GDK_KEY_q, false, false, false);
    pad[PACHINKO_SLOT].data[2] = Binding(GDK_KEY_w, false, false, false);

    shortcut.fill(Binding());

    return 0;
}

// Config-file names for ControllerOption, in enum order.
static const char *controller_option_names[NUM_CONTROLLER_OPTIONS] = {
    "joypads", "mouse", "superscope", "multitap5", "justifier",
    "mouse_swapped", "multitap8", "dual_justifiers", "macsrifle", "pachinko"
};

// Config-file names for the Sunsoft Pachinko's keys, in PACHINKO_SLOT order.
static const char *pachinko_link_names[NUM_PACHINKO_LINKS] = { "Stronger", "Weaker", "Stop" };

int Snes9xConfig::save_config_file()
{
    ConfigFile cf;
    std::string section;

    auto outbool = [&](const std::string &name, bool b, const std::string &comment = "") {
        cf.SetBool((section + "::" + name).c_str(), b, "true", "false", comment.c_str());
    };

    auto outstring = [&](const std::string &name, const std::string &str, const std::string &comment = "") {
        cf.SetString((section + "::" + name).c_str(), str, comment.c_str());
    };

    auto outint = [&](const std::string &name, int i, const std::string &comment = "") {
        cf.SetInt((section + "::" + name).c_str(), i, comment.c_str());
    };

    // Section name and semantics match the win32 config (wconfig.cpp) so these
    // two knobs control the look of this file the same way on both platforms.
    section = "Config";
    outbool("NiceAlignment", config_nice_alignment, "true to line up the = and # columns in each section of this config file");
    outbool("Comments", config_show_comments, "true to keep comments such as this in this config file. To refresh all comments after an upgrade, set this to false and run Snes9x, then set it back to true and run Snes9x again.");

    section = "Display";
    outint("Backdrop", S9xGetBackdropStep(), "The Toggle backdrop hotkey's color: 0=game's own, 1=magenta, 2=green, 3=cyan, 4=checkerboard");
    outstring("BackdropCycle", backdrop_cycle, "the colors the Toggle backdrop hotkey steps through after Game's Own, in order: 1=magenta, 2=green, 3=cyan, 4=checkerboard; a leading - skips one");
    outbool("FullscreenOnOpen", full_screen_on_open, "Set the screen resolution after opening a ROM");
    outbool("ChangeDisplayResolution", change_display_resolution, "Set the resolution in fullscreen mode");
    outbool("ScaleToFit", scale_to_fit, "Scale the image to fit the window size");
    outbool("ShowOverscanArea", overscan, "Show the overscan area at the top and bottom that most games hide");
    outbool("BlendHiRes", blend_hires, "Horizontally blend hi-res (512-wide) frames so games that alternate columns for a transparency effect look as intended with filters that do not account for this");
    outint("Widescreen", Settings.Widescreen.Mode != WS_MODE_OFF ? Settings.Widescreen.Aspect : 0, "Widescreen width for supported games, in extra columns per side: 0 (none), 48 (352 wide, 16:9), 64 (384, 2:1), 96 (448, experimental), 112 (480, experimental). The patch is applied in memory only");
    outbool("MessagesInImage", Settings.AutoDisplayMessages, "Draw messages inside the SNES image (they get into AVIs, screenshots and filters) instead of the on-screen overlay");
    outbool("MaintainAspectRatio", maintain_aspect_ratio, "Resize the screen to the proportions set by aspect ratio option");
    outbool("Multithreading", multithreading, "Apply filters using multiple threads");
    outbool("BilinearFilter", Settings.BilinearFilter, "Smoothes scaled image");
    outbool("ForceInvertedByteOrder", force_inverted_byte_order, "Swap the pixel byte order (troubleshooting for wrong colors on unusual setups; normally off)");
    outint("VideoMode", xrr_index, "Platform-specific video mode number");
    outint("AspectRatio", aspect_ratio, "0: uncorrected, 1: uncorrected integer scale, 2: 4:3, 3: 4/3 integer scale, 4: NTSC/PAL, 5: NTSC/PAL integer scale");
    outint("SoftwareScaleFilter", scale_method, "Build-specific number of filter used for software scaling");
    outint("SoftwareScaleFilterHires", hires_scale_method, "Filter used instead for hi-res (512-wide or interlaced) frames");
    outint("ScanlineFilterIntensity", scanline_filter_intensity, "0: 0%, 1: 12.5%, 2: 25%, 3: 50%, 4: 100%");
    outint("HiresEffect", hires_effect, "0: Downscale to low-res, 1: Leave as-is, 2: Upscale low-res screens");
    outint("NumberOfThreads", num_threads, "Number of worker threads to use when Multithreading is enabled");
    outstring("HardwareAcceleration", display_driver, "none, opengl, xv, vulkan");
    outint("SplashBackground", splash_image, "0: Black, 1: Color bars, 2: Pattern, 3: Blue, 4: Default");
    outbool("AutoVRR", auto_vrr, "Automatically use the best settings for variable sync in fullscreen mode");
    outint("OSDSize", osd_size, "Size of on-screen display elements. Default: 24pt");
    outint("MessageDisplayTime", Settings.InitialInfoStringTimeout, "Display timeout length of messages, in frames. Set to 0 to disable all message text. Default: 120.");
    // Key names match the win32 config (wconfig.cpp) so a shared install reads/writes the same entries.
    outint("BlendGBFrames", Settings.GBFrameBlend, "Game Boy frame-blend mode (Super Game Boy only): 0=off, 1=Simple Blend (mix each frame 50/50 with the previous, fixes flicker-based fake transparency e.g. ZAS), 2=LCD Blend (slow-decay LCD-style ghosting)");
    outint("BlendGBFramesLayer", Settings.GBFrameBlendLayer, "Which Game Boy layer the frame-blend applies to: 0=all, 1=background (keeps moving sprites crisp), 2=window, 3=sprites");
    outbool("BlendGBFramesAuto", Settings.GBFrameBlendAuto, "Auto-pick the GB frame-blend per game from a built-in known-flicker-game table at load (off for unlisted games); when false the manual mode/layer apply to every GB game");
    outbool("GBVideoCamera", Settings.GBVideoCamera, "Feed a connected webcam into the Game Boy Camera (Pocket Camera) cartridge's image sensor");
    outint("GBVideoCameraIndex", Settings.GBVideoCameraIndex, "Index of the selected webcam in the device list (set via Display Settings > Game Boy Image)");
    outbool("ColorCorrection", Settings.ColorCorrection, "Enable accurate color correction: the SNES curve for a SNES game, the Game Boy Color LCD one for a GB game running in color");
    outbool("AdjustmentsEnabled", Settings.AdjustmentsEnabled, "Apply the Gamma/Contrast/Saturation adjustments below");
    outint("Gamma", Settings.Gamma, "Gamma adjustment (-100..+100, 0 = no change)");
    outint("Contrast", Settings.Contrast, "Contrast adjustment (-100..+100, 0 = no change)");
    outint("Saturation", Settings.Saturation, "Saturation adjustment (-100..+100, 0 = no change)");
    // Video -> 3D Display -> Settings... (win32's 3DDisplay: keys, the colon dropped).
    {
        const char *const layers[layer3d::kLayers] = { "BG1", "BG2", "BG3", "BG4", "Sprites", "Backdrop" };
        for (int l = 0; l < layer3d::kLayers; l++)
            outint(std::string("3DDisplay") + layers[l] + "Depth", S9x3DOptions().layerDepth[l],
                   std::string("The ") + layers[l] + " layer's thickness under Apply Depth, in pixels (0-32, 0: flat)");
        for (int l = 0; l < layer3d::kLayers; l++)
            outint(std::string("3DDisplay") + layers[l] + "Position", S9x3DOptions().layerPosition[l],
                   std::string("The ") + layers[l] + " layer's place in the stack, moved nearer (+) or farther (-), in lines (-120 to 120)");
    }
    outbool("3DDisplayDepthByTile", S9x3DOptions().tiles, "Give solid tiles and bigger sprites their own depth under Apply Depth");
    outint("3DDisplaySolidTiles", S9x3DOptions().solidTiles, "A solid tile's thickness with 3DDisplayDepthByTile, in percent of its layer's (100-400)");
    outint("3DDisplayRoundness", S9x3DOptions().roundness, "Apply Smoothing's corner rounding, in quarter pixels (1-12)");
    outint("3DDisplayEdgeRadius", S9x3DOptions().edgeRadius, "Apply Round Sharp Edges' radius, in pixels (1-12)");
    outint("3DDisplayShape", S9x3DOptions().shape, "The layers' shape under Apply Depth: 0 slabs, 1 clay, 2 voxels");
    outint("3DDisplayLightDirection", S9x3DOptions().lightDirection, "Where Apply Shadows' light comes from, in degrees clockwise from straight above (0-359)");
    outint("3DDisplayLightHeight", S9x3DOptions().lightHeight, "How high Apply Shadows' light stands, in degrees up from the layers (10-80)");
    {
        const char *const casters[] = { "BG1", "BG2", "BG3", "BG4", "Sprites" };   // the backdrop casts none
        for (int l = 0; l < 5; l++)
            outint(std::string("3DDisplay") + casters[l] + "Shadow", S9x3DOptions().layerShadow[l],
                   std::string("How dark the ") + casters[l] + " layer's shadow is under Apply Shadows, in percent (0-100, 0: none)");
    }
    outint("3DDisplayShadowTilt", S9x3DOptions().shadowTilt, "Apply Shadows' tilt, in degrees: 0 on the layers behind, 90 lying on the ground (0-90)");
    outint("3DDisplayTiltShiftBlur", S9x3DOptions().blur, "How much Apply Tilt-Shift blurs (1-10)");
    outint("3DDisplayHaze", S9x3DOptions().hazeAmount, "How thick Apply Haze is, in percent (0-100)");
    outint("3DDisplayEyeDistance", S9x3DOptions().eyeDistance, "Stereo 3D's distance between the eyes (1-20)");
    
    
    // NTSC composite-video filter knobs; only used when the NTSC software filter
    // is selected. Each is a float from -1.0 to 1.0 (0.0 = neutral/default).
    section = "NTSC";
    outstring("Hue", std::to_string(ntsc_setup.hue), "Color hue shift, -1.0 to 1.0");
    outstring("Saturation", std::to_string(ntsc_setup.saturation), "Color saturation, -1.0 to 1.0");
    outstring("Contrast", std::to_string(ntsc_setup.contrast), "Contrast, -1.0 to 1.0");
    outstring("Brightness", std::to_string(ntsc_setup.brightness), "Brightness, -1.0 to 1.0");
    outstring("Sharpness", std::to_string(ntsc_setup.sharpness), "Sharpness, -1.0 to 1.0");
    outstring("Artifacts", std::to_string(ntsc_setup.artifacts), "Amount of NTSC artifact color, -1.0 to 1.0");
    outstring("Gamma", std::to_string(ntsc_setup.gamma), "Gamma, -1.0 to 1.0");
    outstring("Bleed", std::to_string(ntsc_setup.bleed), "Horizontal color bleed, -1.0 to 1.0");
    outstring("Fringing", std::to_string(ntsc_setup.fringing), "Color fringing on edges, -1.0 to 1.0");
    outstring("Resolution", std::to_string(ntsc_setup.resolution), "Image resolution/detail, -1.0 to 1.0");
    outbool("MergeFields", ntsc_setup.merge_fields, "Blend the two interlaced fields together to reduce flicker");
    outint("ScanlineIntensity", ntsc_scanline_intensity, "0: 0%, 1: 12.5%, 2: 25%, 3: 50%, 4: 100%");

    section = "OpenGL";
    outbool("VSync", sync_to_vblank, "Synchronize to the monitor's refresh to avoid tearing");
    outbool("ReduceInputLag", reduce_input_lag, "Wait for each frame to finish drawing before continuing (lower lag, may cost speed)");
    outbool("EnableCustomShaders", use_shaders, "Apply the shader named in ShaderFile below");
    outstring("ShaderFile", shader_filename, "Path to the shader preset (.glslp/.slangp) used when EnableCustomShaders is on");

    section = "Sound";
    outbool("MuteSound", mute_sound, "Silence all audio output");
    outbool("MuteSoundDuringTurbo", mute_sound_turbo, "Silence audio only while fast-forwarding");
    outint("BufferSize", sound_buffer_size, "Buffer size in milliseconds");
    outint("Driver", sound_driver, "Build-specific sound driver index (order of the drivers compiled in, e.g. PulseAudio/ALSA/OSS/SDL/PortAudio)");
    outint("InputRate", sound_input_rate, "APU sample rate in Hz that gets resampled to the output rate; default 32040. Nudges audio pitch/sync");
    outbool("DynamicRateControl", Settings.DynamicRateControl, "Slightly bend the sample rate to keep the buffer full and avoid crackle/dropouts");
    outint("DynamicRateControlLimit", Settings.DynamicRateLimit, "How far Dynamic Rate Control may bend the rate (stored as the UI ratio x 1000; larger = more correction)");
    outbool("AutomaticInputRate", auto_input_rate, "Guess input rate by asking the monitor what its refresh rate is");
    outbool("SuppressNRxGlitches", Settings.GBSuppressNRxGlitches, "Game Boy: an NRx2 rewrite on a live channel never raises its volume (hides the zombie-mode click; off = exact hardware behaviour)");
    outint("PlaybackRate", gui_config->sound_playback_rate, "1: 8000Hz, 2: 11025Hz, 3: 16000Hz, 4: 22050Hz, 5: 32000Hz, 6: 44100Hz, 7: 48000Hz");
    outint("MasterVolumeRegular", master_volume_regular, "Master output volume during normal play (0..100, percent)");
    outint("MasterVolumeFastForward", master_volume_fast_forward, "Master output volume during turbo/rewind (0..100, percent)");
    outint("VolumeSGBMixSPC", sgb_mix_volume_spc, "SGB BIOS mix: SPC channel volume (0..100, percent; only active in SGB BIOS mode)");
    outint("VolumeSGBMixGB", sgb_mix_volume_gb, "SGB BIOS mix: GB channel volume (0..100, percent; only active in SGB BIOS mode)");
    outint("VolumeCartSpeaker", cart_speaker_volume, "a Game Boy cart's own speaker (HuC3/TAMA5: Pocket Family, Robopon, Tamagotchi), 0..100 percent, apart from the GB volume");
    outint("GainRegular", gain_regular, "Master pre-amp applied after the volume percentages (whole dB between 0 and 12, 0 = unity)");
    outint("GainSGBMixSPC", sgb_mix_gain_spc, "SGB BIOS mix: SPC channel pre-amp (whole dB between 0 and 12, 0 = unity)");
    outint("GainSGBMixGB", sgb_mix_gain_gb, "SGB BIOS mix: GB channel pre-amp (whole dB between 0 and 12, 0 = unity)");

    // Folders Snes9x reads from and writes to. Leave a folder empty to use the
    // default location (next to the ROM, or the standard config directory).
    section = "Files";
    outstring("LastDirectory", last_directory, "Last folder browsed for a ROM (remembered automatically)");
    outstring("LastShaderDirectory", last_shader_directory, "Last folder browsed for a shader (remembered automatically)");
    outstring("SRAMDirectory", sram_directory, "Where in-game battery saves (.srm) are stored");
    outstring("SaveStateDirectory", savestate_directory, "Where save states are stored");
    outstring("CheatDirectory", cheat_directory, "Where cheat files (.cht) are stored");
    outstring("ProfileDirectory", profile_directory, "Where saved profiles (e.g. tilemap viewer layer stacks) are kept; empty uses a profiles folder in the config folder");
    outstring("PatchDirectory", patch_directory, "Where ROM patches (IPS/UPS/BPS) are looked for");
    outstring("ExportDirectory", export_directory, "Where exported files (e.g. SPC dumps) are written");
    outstring("BIOSDirectory", bios_directory, "Where the BIOS Manager's file picker starts");
    outstring("LuaLastDirectory", lua_last_directory, "Last folder browsed for a Lua script (remembered automatically)");
    auto outlist = [&](const std::string &name, const std::vector<std::string> &list) {
        outint(name + "Count", (int)list.size());
        for (size_t i = 0; i < list.size(); i++)
            outstring(name + std::to_string(i), list[i]);
    };
    outlist("LuaRecentScript", lua_recent_scripts);
    outlist("LuaOpenScript", lua_open_scripts);

    // Window sizes and UI state, remembered automatically between sessions.
    section = "Window State";
    outint("MainWidth", window_width);
    outint("MainHeight", window_height);
    outint("LuaWidth", lua_window_width);
    outint("LuaHeight", lua_window_height);
    outint("LuaFontSize", lua_font_size, "Lua editor font size in points (0 = the theme's)");
    outbool("LuaShowReference", lua_show_reference, "Show the API reference beside the Lua editor");
    outbool("LuaBreakOnError", lua_break_on_error, "Stop a Lua script in the debugger when it errors");
    outint("LuaPanelHeight", lua_panel_height, "Height of the panel under the Lua editor (0 = default)");
    outint("PreferencesWidth", preferences_width);
    outint("PreferencesHeight", preferences_height);
    outint("ShaderParametersWidth", shader_parameters_width);
    outint("ShaderParametersHeight", shader_parameters_height);
    outint("CurrentDisplayTab", current_display_tab, "Last-selected tab in the Preferences window");
    outbool("UIVisible", ui_visible, "Show the menu bar");
    outbool("EnableIcons", enable_icons, "Show icons next to menu items");
    outint("Icon", window_icon, "Which of the four bundled logos (1-4) the window shows, chosen via File > Choose Icon");
    outstring("Language", language, "UI language, chosen via File > Language: a catalog code (e.g. de, pt_BR), en for English, or empty to follow the system locale");
    outbool("WriteIconToLauncher", write_icon_to_launcher, "Also write the chosen logo into ~/.local/share/icons so the launcher, dock and task bar show it (turn off to put the original icon back)");
    outbool("AlwaysOnTop", always_on_top, "Keep the window above all other windows");
    outbool("DisableResize", lock_screen_resize, "Lock the window size, so the frame cannot be dragged with the mouse (avoids accidental resizes in Super Scope games)");
    if (default_esc_behavior != ESC_TOGGLE_MENUBAR)
        outbool("Fullscreen", false);
    else
        outbool("Fullscreen", fullscreen);

    // The Tools menu's windows: places, what was open; the Tool Windows in their own section.
    section = "Tools";
    for (auto &item : S9xToolWindowsConfigItems())
    {
        if (item.bool_value)
            outbool(item.name, *item.bool_value, item.comment);
        else
            outint(item.name, *item.int_value, item.comment);
    }
    S9xToolWindowsSaveConfig(cf);
    outint("HexEditorColumns", hex_editor_columns, "Bytes per row in the Hex Editor: 8, 16 or 32");
    outbool("HexEditorShowCharacters", hex_editor_show_characters, "Show the bytes as characters beside the Hex Editor's hex");
    outbool("HexEditorHighDensity", hex_editor_high_density, "Tighter rows in the Hex Editor");
    outbool("HexEditorShowTooltips", hex_editor_show_tooltips, "Show a byte's address and value when the mouse rests on it in the Hex Editor");

    // The Tools viewers' options as last set.
    section = "Viewers";
    for (auto &item : S9xViewerConfigItems())
    {
        if (item.bool_value)
            outbool(item.name, *item.bool_value, item.comment);
        else
            outint(item.name, *item.int_value, item.comment);
    }

    section = "Netplay";
    outbool("ActAsServer", netplay_is_server, "true to host the session, false to join one");
    outbool("UseResetToSync", netplay_sync_reset, "Reset the game when players connect so everyone starts in sync");
    outbool("SendROM", netplay_send_rom, "Send the ROM to clients that don't already have it");
    outint("DefaultPort", netplay_default_port, "TCP port used for hosting/joining (default 6096)");
    outint("MaxFrameLoss", netplay_max_frame_loss, "How many frames a client may fall behind before the host waits for it");
    outint("LastUsedPort", netplay_last_port, "Port from the last session (remembered automatically)");
    outstring("LastUsedROM", netplay_last_rom, "ROM from the last session (remembered automatically)");
    outstring("LastUsedHost", netplay_last_host, "Host address from the last session (remembered automatically)");

    // Key names match the win32 (wconfig.cpp) and Qt (EmuConfig.cpp) configs so a
    // shared install reads/writes the same RetroAchievements credentials.
    section = "RetroAchievements";
    outbool("Enabled", ra_enabled, "Connect to RetroAchievements and track achievements");
    outbool("HardcoreMode", ra_hardcore_mode, "Disable save states, cheats and rewind for competitive achievement earning");
    outstring("Username", ra_username, "RetroAchievements account name");
    outstring("ApiToken", ra_api_token, "Login token issued by RetroAchievements (not your password); cleared on logout");
    outstring("EmulatorName", ra_emulator_name, "Client name reported to the RetroAchievements server");

    section = "Behavior";
    outbool("PauseEmulationWhenFocusLost", pause_emulation_on_switch, "Pause the game whenever the Snes9x window loses focus");
    outint("DefaultESCKeyBehavior", default_esc_behavior, "What the Esc key does: 0: toggle the menu bar, 1: leave fullscreen, 2: quit Snes9x");
    outbool("PreventScreensaver", prevent_screensaver, "Stop the system screensaver from starting while a game is running");
    outbool("UseModalDialogs", modal_dialogs, "Make dialogs block the main window instead of floating independently");
    outint("RewindBufferSize", rewind_buffer_size, "Amount of memory (in MB) to use for rewinding; 0 disables rewind");
    outint("RewindGranularity", rewind_granularity, "Only save rewind snapshots every N frames");
    outint("CurrentSaveSlot", current_save_slot, "Currently selected save-state slot within the bank (remembered automatically)");
    outint("CurrentSaveBank", current_save_bank, "Currently selected save-state bank (remembered automatically)");
    outbool("MovieDefaultReadOnly", movie_default_read_only, "Last state of the Play Movie dialog's Open Read-Only box (remembered automatically)");
    outbool("MovieDefaultStartFromReset", movie_default_from_reset, "Last state of the Record Movie dialog's Record from reset choice (remembered automatically)");
    outbool("MovieDefaultClearSRAM", movie_default_clear_sram, "Last state of the Record Movie dialog's Clear SRAM box (remembered automatically)");

    section = "Emulation";
    outbool("EmulateTransparency", Settings.Transparency, "Render the SNES color/transparency effects (turn off only for troubleshooting)");
    outbool("BilinearMode7", Settings.BilinearMode7, "Smooth Mode 7 backgrounds by blending neighbouring texels (a real SNES draws them blocky)");
    outbool("DisplayTime", Settings.DisplayTime, "Show the current wall-clock time on screen");
    outbool("DisplayFrameRate", Settings.DisplayFrameRate, "Show the frames-per-second counter on screen");
    outbool("DisplayPressedKeys", Settings.DisplayPressedKeys, "Show the controller buttons being pressed on screen");
    outbool("DisplayIndicators", Settings.DisplayIndicators, "Show on-screen indicators for turbo, pause, rewind, etc.");
    outbool("SnapshotScreenshots", Settings.SnapshotScreenshots, "Store a screenshot inside each save state, for the save/load-with-preview dialog");
    outint("SpeedControlMethod", Settings.SkipFrames, "0: Time the frames to 50 or 60Hz, 1: Same, but skip frames if too slow, 2: Synchronize to the sound buffer, 3: Unlimited, except potentially by vsync");
    outint("FastForwardSpeed", fast_forward_speed, "fast-forward speed cap in percent of normal speed (e.g. 400 = 4x), 0 = unlimited");
    outint("FastForwardSpeedGB", fast_forward_speed_gb, "the same cap for Game Boy games (GB, GBC, Super Game Boy)");
    outint("SaveSRAMEveryNSeconds", Settings.AutoSaveDelay, "Auto-write the battery save this many seconds after the game changes it (0: only on exit/reset)");
    outbool("BlockInvalidVRAMAccess", Settings.BlockInvalidVRAMAccessMaster, "Emulate the real hardware's VRAM access restrictions (on for accuracy; off only for a few broken ROMs/hacks)");
    outbool("AllowDPadContradictions", Settings.UpAndDown, "Allow the D-Pad to press both up + down at the same time, or left + right");
    outint("RunAhead", Settings.RunAhead, "Number of frames to run ahead for reduced input latency (0 = off, 1-4)");
    outbool("AVIHiRes", avi_hires, "true to record AVI in Hi-Res scale (512x448 instead of 256x224)");

    section = "ROM";
    outbool("Cheat", Settings.ApplyCheats, "true to allow enabled cheats to be applied (Tools -> Apply Cheats)");

    section = "Hacks";
    outint("SuperFXClockMultiplier", Settings.SuperFXClockMultiplier, "SuperFX (GSU) chip speed as a percentage of normal (50-400; 100 = accurate). Higher reduces slowdown in Star Fox and other SuperFX games");
    outint("SoundInterpolationMethod", Settings.InterpolationMethod, "0: None, 1: Linear, 2: Gaussian (what the hardware uses), 3: Cubic, 4: Sinc");
    outbool("RemoveSpriteLimit", Settings.MaxSpriteTilesPerLine != 34, "Draw more sprites per scanline than the hardware allows (reduces flicker, but can cause glitches)");
    outbool("OverclockCPU", Settings.OneClockCycle != 6, "Speed up the emulated CPU to cut in-game slowdown (inaccurate; can break some games)");
    outbool("EchoBufferHack", Settings.SeparateEchoBuffer, "Prevents echo buffer from overwriting APU RAM");
    outbool("SFCBoxOSDBackdrop", Settings.SFCBoxOSDBackdrop, "Draw SFC-Box supervisor screens over the MB90082's solid background raster (blue boot screen, like NO$SNS) instead of superimposing on the SNES video");
    outbool("SFCBoxOSDEnglish", Settings.SFCBoxOSDEnglish, "SFC-Box supervisor screen language: false=Japanese (authentic), true=English (render-time translation; the KROM firmware and savestates stay untouched)");
    outint("SFCBoxKeyswitch", Settings.SFCBoxKeyswitch, "SFC-Box keyswitch position at power-on, as the port 80h bit it grounds: 4=Options, 0=OFF, 1=ON, 2=Check Play, 3=Self Test. Follows Emulation -> Super Famicom Box -> Keyswitch");
    outint("SFCBoxKROMVersion", Settings.SFCBoxKROMVersion, "SFC-Box supervisor firmware to boot when the KROM file holds both: 1=KROM 1.00, 2=KROM 2.00. Follows Emulation -> Super Famicom Box -> BIOS");
    outbool("NSSJoypadWatchdog", Settings.NSSJoypadWatchdog, "Nintendo Super System: let the supervisor throw a game off the machine when it stops reading the joypads, as a real cabinet does with a crashed one. No menu entry on purpose: Lethal Weapon trips it while uploading its sound driver");
    outint("NSSDipSwitches", Settings.NSSDipSwitches, "Nintendo Super System: the cartridge's eight DIP switches, as a bitmask the game reads at $4100 (Emulation -> Nintendo Super System names each one per game); 12 (0x0c) is the factory setting");
    outint("PowerFest94TimeLimit", Settings.PF94TimerMinutes, "PowerFest '94 event cart session length in minutes (DIP switches, 3-18)");
    outint("PowerFest94TimerDisplay", Settings.PF94TimerDisplay, "PowerFest '94 session timer display: 0=none, 1=on screen, 2=window title");
    outint("CampusChallenge92TimeLimit", Settings.CC92TimerMinutes, "Campus Challenge '92 event cart session length in minutes (DIP switches, 3-18)");
    outint("CampusChallenge92TimerDisplay", Settings.CC92TimerDisplay, "Campus Challenge '92 session timer display: 0=none, 1=on screen, 2=window title");

    // Key path "SGB::BIOSPreference" matches the win32 config (wconfig.cpp) and
    // the CLI (snes9x.cpp) so every port reads/writes the same entry.
    section = "BIOS";
    for (int i = 0; i < S9X_NUM_BIOS_SLOTS; i++)
    {
        outstring(S9xGetBiosSlotInfo(i)->key, S9xGetBiosPath(i),
                  S9xGetBiosSlotInfo(i)->label);
        if (S9xBiosSlotHasChipMode(i))
            outint(std::string(S9xGetBiosSlotInfo(i)->key) + "Mode", S9xGetChipMode(i),
                   "chip emulation, picked in File -> BIOS Manager: 1 = Legacy (HLE), 2 = Native (LLE), 3 = Firmware (the file above), 0 = Native (the default)");
    }

    section = "SGB";
    outint("BIOSPreference", Settings.SGB_BIOSPreference, "which Super Game Boy BIOS the Automatic consoles prefer: 1=SGB1, 2=SGB2 (default)");
    outbool("GBBIOSEnabled", Settings.GB_BIOSEnabled, "Use dmg_boot.bin / cgb_boot.bin for the power-on logo animation when running as GB/GBC");
    outint("GBBootPolicy", Settings.GBBootPolicy, "Console for GB content, chosen in Emulation -> Game Boy Model: 0=GB, 1=GBC, 2=SGB, 4=SGB2, 7=automatic (default), 9=Super Game Boy Color. 5 and 6 were the old prefer-GB and prefer-GBC automatics and now load as 7; 3 and 8 were the SGB+GBC hacks and now load as 9");
    outbool("RTCSeparateFile", Settings.GBRTCSeparate, "where an MBC3/HuC3/TAMA5 cartridge's clock is saved (Emulation -> Real Time Clock): false (default) = at the end of the battery save (.sav), true = in its own .rtc file");
    outbool("RTCOff", Settings.GBRTCOff, "false (default) = the cartridge clock follows the PC's clock; true = RTCTime stands in for the PC's clock");
    // Unsigned to reach 2106, past where an int's range ends.
    outstring("RTCTime", std::to_string(Settings.GBRTCTime), "the date and time picked for the RTC-off clock, in Unix seconds (UTC); 0 = not picked yet");
    outint("RTCHuC3Format", Settings.GBRTCHuC3Format, "how a HuC3 cartridge's clock (Robopon, Pocket Family) is saved (Emulation -> Real Time Clock -> Settings): 0 (default) = 24 bytes (VBA-M compatible), 1 = 17 bytes (BGB, SameBoy compatible), 2 = 136 bytes (mGBA compatible). Any of them loads");
    outstring("PrinterSendTo", gb_printer_send_to, "where the Game Boy Printer window sends each finished print: blank = nowhere, png or pdf = a file in the screenshots folder, printer:<name> = that printer");
    outbool("PrinterInstant", gb_printer_instant, "finish every Game Boy Printer print at once instead of at the speed of the real printer");
    outint("PrinterInk", gb_printer_ink, "color of the Game Boy Printer's prints: 0=shades of gray, 1=black and white, 2=green, 3=sepia, 4=blue, 5=red");
    outint("PrinterWindowX", gb_printer_x);
    outint("PrinterWindowY", gb_printer_y);
    outint("PrinterWindowWidth", gb_printer_width);
    outint("PrinterWindowHeight", gb_printer_height);
    outint("PrinterMagnification", gb_printer_zoom, "how large the Game Boy Printer window shows the paper (Emulation -> Game Boy Printer): 1 to 8");
    outint("GBCgbRevision", Settings.GBCgbRevision, "Game Boy Color chip revision, from the next power-on: 0 (default) = CPU CGB E, 1 = CPU CGB C (the unit Gambatte's hardware tests were recorded on), 2 = CPU CGB D");
    outint("GBDmgRevision", Settings.GBDmgRevision, "Game Boy chip revision, from the next power-on: 0 (default) = automatic, 1 = DMG-CPU-08 (the unit Gambatte's hardware tests were recorded on)");
    outint("LinkPort", Settings.GBLinkPort, "TCP port for the link cable session; 8765 is BGB's default, so it also links against BGB / SameBoy / Emulicious");

    section = "Input";
    outstring("ControllerOption", controller_option_names[controller_option],
              "What is plugged into the controller ports: joypads, mouse, superscope, multitap5, justifier, mouse_swapped, multitap8, dual_justifiers, macsrifle, or pachinko (the Sunsoft Pachinko controller in port 2)");
    outbool("SuperScopeCrosshair", superscope_crosshair_visible, "on to draw the Super Scope's crosshair on screen");

    outint("JoystickThreshold", joystick_threshold, "How far an analog stick/trigger must move to register as pressed (percent, 1-100)");
    outbool("EnableRumble", enable_rumble, "on to pass rumble-cart motor effects (LRG SNES releases, Game Boy rumble carts) to the port-1 gamepad");
    outbool("SwapRumbleMotors", swap_rumble_motors, "on to swap the left and right rumble motors, for gamepads wired the other way round.");
    outint("GBTiltSensitivity", gb_tilt_sensitivity[0], "how far a Game Boy tilt hotkey tilts the console, in percent of 1 g (10-200)");
    outint("GBTiltSource", gb_tilt_source, "what tilts the Game Boy besides the tilt hotkeys: 0=nothing, 1=a gamepad's left stick, 2=a gamepad's motion sensor");
    outint("GBTiltSensitivityStick", gb_tilt_sensitivity[1], "how far a full push of the stick tilts it, in percent of 1 g (10-200)");
    outint("GBTiltSensitivityMotion", gb_tilt_sensitivity[2], "how much of the motion sensor's tilt reaches it, in percent (10-200)");
    outint("PadPictureStyle", pad_picture_style, "Joypad picture in Preferences: 0=USA, 1=Europe, 2=Japan");

    for (int i = 0; i < NUM_JOYPADS; i++)
    {
        auto &joypad = pad[i];

        for (int j = 0; j < NUM_JOYPAD_LINKS; j++)
        {
            section = "Joypad " + std::to_string(i);
            outstring(b_links[j].snes9x_name, joypad.data[j].as_string());
        }
    }

    section = "Pachinko";
    for (int j = 0; j < NUM_PACHINKO_LINKS; j++)
        outstring(pachinko_link_names[j], pad[PACHINKO_SLOT].data[j].as_string());

    section = "Shortcuts";
    for (int i = NUM_JOYPAD_LINKS; b_links[i].snes9x_name; i++)
    {
        outstring(b_links[i].snes9x_name, shortcut[i - NUM_JOYPAD_LINKS].as_string());
    }

    ConfigFile::SetProgramName("SuperSnes9x");
    ConfigFile::SetNiceAlignment(config_nice_alignment);
    ConfigFile::SetShowComments(config_show_comments);
    cf.SaveTo(get_config_file_name().c_str());

    return 0;
}

int Snes9xConfig::load_config_file()
{
    load_defaults();

    fs::path path = get_config_dir();

    if (!fs::exists(path))
    {
        if (!fs::create_directory(path))
        {
            fmt::print(stderr, fmt::runtime(_("Couldn't create config directory: {}\n")), path.string());
            return -1;
        }
    }
    else
    {
        if ((fs::status(path).permissions() & fs::perms::owner_write) == fs::perms::none)
            fs::permissions(path, fs::perms::owner_write, fs::perm_options::add);
    }

    path = get_config_file_name();

    // Write an on-disk config file if none exists.
    if (!fs::exists(path))
        save_config_file();

    ConfigFile cf;
    if (!cf.LoadFile(path.c_str()))
        return -1;

    std::string none;
    std::string section;

    auto inbool = [&](const std::string &name, auto &b) {
        if (cf.Exists((section + "::" + name).c_str()))
            b = cf.GetBool((section + "::" + name).c_str());
    };

    auto inint = [&](const std::string &name, auto &i) {
        if (cf.Exists((section + "::" + name).c_str()))
            i = cf.GetInt((section + "::" + name).c_str());
    };

    auto indouble = [&](const std::string &name, double &d) {
        if (cf.Exists((section + "::" + name).c_str()))
            d = atof(cf.GetString((section + "::" + name).c_str()));
    };

    auto instr = [&](const std::string &name, std::string &str) {
        str = cf.GetString((section + "::" + name).c_str(), none);
    };

    section = "Config";
    inbool("NiceAlignment", config_nice_alignment);
    inbool("Comments", config_show_comments);

    section = "Display";
    inint("Backdrop", backdrop_step);
    instr("BackdropCycle", backdrop_cycle);
    {
        // Bad text falls back to the default, written back the way win32 does.
        S9xBackdropCycle cycle;
        if (!S9xParseBackdropCycle(backdrop_cycle.c_str(), cycle))
        {
            char text[32];
            S9xFormatBackdropCycle(cycle, text, sizeof(text));
            backdrop_cycle = text;
        }
        S9xSetBackdropCycle(backdrop_cycle.c_str());
    }
    inbool("FullscreenOnOpen", full_screen_on_open);
    inbool("ChangeDisplayResolution", change_display_resolution);
    inint("VideoMode", xrr_index);
    inbool("ScaleToFit", scale_to_fit);
    inbool("MaintainAspectRatio", maintain_aspect_ratio);
    inint("AspectRatio", aspect_ratio);
    inint("SoftwareScaleFilter", scale_method);
    inint("SoftwareScaleFilterHires", hires_scale_method);
    inint("ScanlineFilterIntensity", scanline_filter_intensity);
    inbool("ShowOverscanArea", overscan);
    inbool("BlendHiRes", blend_hires);
    int widescreen = 0;
    inint("Widescreen", widescreen);
    Settings.Widescreen.Mode = widescreen ? WS_MODE_ON : WS_MODE_OFF;
    if (widescreen)
        Settings.Widescreen.Aspect = widescreen;
    inbool("MessagesInImage", Settings.AutoDisplayMessages);
    inint("HiresEffect", hires_effect);
    inbool("ForceInvertedByteOrder", force_inverted_byte_order);
    inbool("Multithreading", multithreading);
    inint("NumberOfThreads", num_threads);
    instr("HardwareAcceleration", display_driver);
    inbool("BilinearFilter", Settings.BilinearFilter);
    inint("SplashBackground", splash_image);
    inbool("AutoVRR", auto_vrr);
    inint("OSDSize", osd_size);
    inint("MessageDisplayTime", Settings.InitialInfoStringTimeout);
    inint("BlendGBFrames", Settings.GBFrameBlend);
    inint("BlendGBFramesLayer", Settings.GBFrameBlendLayer);
    inbool("BlendGBFramesAuto", Settings.GBFrameBlendAuto);
    inbool("GBVideoCamera", Settings.GBVideoCamera);
    inint("GBVideoCameraIndex", Settings.GBVideoCameraIndex);
    inbool("ColorCorrection", Settings.ColorCorrection);
    inbool("AdjustmentsEnabled", Settings.AdjustmentsEnabled);
    inint("Gamma", Settings.Gamma);
    inint("Contrast", Settings.Contrast);
    inint("Saturation", Settings.Saturation);
    {
        layer3d::Options &o = S9x3DOptions();
        const char *const layers[layer3d::kLayers] = { "BG1", "BG2", "BG3", "BG4", "Sprites", "Backdrop" };
        for (int l = 0; l < layer3d::kLayers; l++)
        {
            inint(std::string("3DDisplay") + layers[l] + "Depth", o.layerDepth[l]);
            o.layerDepth[l] = std::clamp(o.layerDepth[l], layer3d::kLayerDepthMin, layer3d::kLayerDepthMax);
            inint(std::string("3DDisplay") + layers[l] + "Position", o.layerPosition[l]);
            o.layerPosition[l] = std::clamp(o.layerPosition[l], layer3d::kLayerPositionMin, layer3d::kLayerPositionMax);
        }
        inbool("3DDisplayDepthByTile", o.tiles);
        inint("3DDisplaySolidTiles", o.solidTiles);
        inint("3DDisplayRoundness", o.roundness);
        inint("3DDisplayEdgeRadius", o.edgeRadius);
        o.solidTiles = std::clamp(o.solidTiles, layer3d::kSolidTilesMin, layer3d::kSolidTilesMax);
        o.roundness = std::clamp(o.roundness, layer3d::kRoundnessMin, layer3d::kRoundnessMax);
        o.edgeRadius = std::clamp(o.edgeRadius, layer3d::kEdgeRadiusMin, layer3d::kEdgeRadiusMax);
        inint("3DDisplayShape", o.shape);
        inint("3DDisplayLightDirection", o.lightDirection);
        inint("3DDisplayLightHeight", o.lightHeight);
        const char *const casters[] = { "BG1", "BG2", "BG3", "BG4", "Sprites" };
        for (int l = 0; l < 5; l++)
        {
            inint(std::string("3DDisplay") + casters[l] + "Shadow", o.layerShadow[l]);
            o.layerShadow[l] = std::clamp(o.layerShadow[l], layer3d::kShadowStrengthMin, layer3d::kShadowStrengthMax);
        }
        inint("3DDisplayShadowTilt", o.shadowTilt);
        inint("3DDisplayTiltShiftBlur", o.blur);
        inint("3DDisplayHaze", o.hazeAmount);
        inint("3DDisplayEyeDistance", o.eyeDistance);
        o.shape = std::clamp(o.shape, 0, layer3d::kShapeCount - 1);
        o.lightDirection = std::clamp(o.lightDirection, layer3d::kLightDirectionMin, layer3d::kLightDirectionMax);
        o.lightHeight = std::clamp(o.lightHeight, layer3d::kLightHeightMin, layer3d::kLightHeightMax);
        o.shadowTilt = std::clamp(o.shadowTilt, layer3d::kShadowTiltMin, layer3d::kShadowTiltMax);
        o.blur = std::clamp(o.blur, layer3d::kBlurMin, layer3d::kBlurMax);
        o.hazeAmount = std::clamp(o.hazeAmount, layer3d::kHazeAmountMin, layer3d::kHazeAmountMax);
        o.eyeDistance = std::clamp(o.eyeDistance, layer3d::kEyeDistanceMin, layer3d::kEyeDistanceMax);
    }

    section = "NTSC";
    indouble("Hue", ntsc_setup.hue);
    indouble("Saturation", ntsc_setup.saturation);
    indouble("Contrast", ntsc_setup.contrast);
    indouble("Brightness", ntsc_setup.brightness);
    indouble("Sharpness", ntsc_setup.sharpness);
    indouble("Artifacts", ntsc_setup.artifacts);
    indouble("Gamma", ntsc_setup.gamma);
    indouble("Bleed", ntsc_setup.bleed);
    indouble("Fringing", ntsc_setup.fringing);
    indouble("Resolution", ntsc_setup.resolution);
    inbool("MergeFields", ntsc_setup.merge_fields);
    inint("ScanlineIntensity", ntsc_scanline_intensity);

    section = "OpenGL";
    inbool("VSync", sync_to_vblank);
    inbool("ReduceInputLag", reduce_input_lag);
    inbool("EnableCustomShaders", use_shaders);
    instr("ShaderFile", shader_filename);

    section = "Sound";
    inbool("MuteSound", mute_sound);
    inbool("MuteSoundDuringTurbo", mute_sound_turbo);
    inint("BufferSize", sound_buffer_size);
    inint("Driver", sound_driver);
    inint("InputRate", sound_input_rate);
    inbool("DynamicRateControl", Settings.DynamicRateControl);
    inint("DynamicRateControlLimit", Settings.DynamicRateLimit);
    inbool("AutomaticInputRate", auto_input_rate);
    inbool("SuppressNRxGlitches", Settings.GBSuppressNRxGlitches);
    inint("PlaybackRate", gui_config->sound_playback_rate);
    inint("MasterVolumeRegular", master_volume_regular);
    inint("MasterVolumeFastForward", master_volume_fast_forward);
    inint("VolumeSGBMixSPC", sgb_mix_volume_spc);
    inint("VolumeSGBMixGB", sgb_mix_volume_gb);
    inint("VolumeCartSpeaker", cart_speaker_volume);
    inint("GainRegular", gain_regular);
    inint("GainSGBMixSPC", sgb_mix_gain_spc);
    inint("GainSGBMixGB", sgb_mix_gain_gb);

    section = "Files";
    instr("LastDirectory", last_directory);
    instr("LastShaderDirectory", last_shader_directory);
    instr("SRAMDirectory", sram_directory);
    instr("SaveStateDirectory", savestate_directory);
    instr("CheatDirectory", cheat_directory);
    instr("ProfileDirectory", profile_directory);
    instr("PatchDirectory", patch_directory);
    instr("ExportDirectory", export_directory);
    instr("BIOSDirectory", bios_directory);
    instr("LuaLastDirectory", lua_last_directory);
    auto inlist = [&](const std::string &name, std::vector<std::string> &list) {
        int count = 0;
        inint(name + "Count", count);
        list.clear();
        for (int i = 0; i < std::clamp(count, 0, 64); i++)
        {
            std::string value;
            instr(name + std::to_string(i), value);
            if (!value.empty())
                list.push_back(value);
        }
    };
    inlist("LuaRecentScript", lua_recent_scripts);
    inlist("LuaOpenScript", lua_open_scripts);

    section = "Window State";
    inint("MainWidth", window_width);
    inint("MainHeight", window_height);
    inint("LuaWidth", lua_window_width);
    inint("LuaHeight", lua_window_height);
    inint("LuaFontSize", lua_font_size);
    inbool("LuaShowReference", lua_show_reference);
    inbool("LuaBreakOnError", lua_break_on_error);
    inint("LuaPanelHeight", lua_panel_height);
    inint("PreferencesWidth", preferences_width);
    inint("PreferencesHeight", preferences_height);
    inint("ShaderParametersWidth", shader_parameters_width);
    inint("ShaderParametersHeight", shader_parameters_height);
    inint("CurrentDisplayTab", current_display_tab);
    inbool("UIVisible", ui_visible);
    inbool("Fullscreen", fullscreen);
    inbool("EnableIcons", enable_icons);
    inint("Icon", window_icon);
    instr("Language", language);
    inbool("WriteIconToLauncher", write_icon_to_launcher);
    inbool("AlwaysOnTop", always_on_top);
    inbool("DisableResize", lock_screen_resize);

    section = "Tools";
    for (auto &item : S9xToolWindowsConfigItems())
    {
        if (item.bool_value)
            inbool(item.name, *item.bool_value);
        else
            inint(item.name, *item.int_value);
    }
    S9xToolWindowsLoadConfig(cf);   // after the tools' Open flags: older files move them to their Tool Window
    inint("HexEditorColumns", hex_editor_columns);
    inbool("HexEditorShowCharacters", hex_editor_show_characters);
    inbool("HexEditorHighDensity", hex_editor_high_density);
    inbool("HexEditorShowTooltips", hex_editor_show_tooltips);

    section = "Viewers";
    for (auto &item : S9xViewerConfigItems())
    {
        if (item.bool_value)
            inbool(item.name, *item.bool_value);
        else
            inint(item.name, *item.int_value);
    }

    section = "Netplay";
    inbool("ActAsServer", netplay_is_server);
    inbool("UseResetToSync", netplay_sync_reset);
    inbool("SendROM", netplay_send_rom);
    inint("DefaultPort", netplay_default_port);
    inint("MaxFrameLoss", netplay_max_frame_loss);
    inint("LastUsedPort", netplay_last_port);
    instr("LastUsedROM", netplay_last_rom);
    instr("LastUsedHost", netplay_last_host);

    section = "RetroAchievements";
    inbool("Enabled", ra_enabled);
    inbool("HardcoreMode", ra_hardcore_mode);
    instr("Username", ra_username);
    instr("ApiToken", ra_api_token);
    instr("EmulatorName", ra_emulator_name);

    section = "Behavior";
    inbool("PauseEmulationWhenFocusLost", pause_emulation_on_switch);
    inint("DefaultESCKeyBehavior", default_esc_behavior);
    inbool("PreventScreensaver", prevent_screensaver);
    inbool("UseModalDialogs", modal_dialogs);
    inint("RewindBufferSize", rewind_buffer_size);
    inint("RewindGranularity", rewind_granularity);
    inint("CurrentSaveSlot", current_save_slot);
    inint("CurrentSaveBank", current_save_bank);
    inbool("MovieDefaultReadOnly", movie_default_read_only);
    inbool("MovieDefaultStartFromReset", movie_default_from_reset);
    inbool("MovieDefaultClearSRAM", movie_default_clear_sram);

    /* Older configs stored a flat 0-999 slot index. Split it into a bank and
     * an in-bank slot so the selection survives the upgrade. */
    if (current_save_slot >= SAVE_SLOTS_PER_BANK)
    {
        current_save_bank = current_save_slot / SAVE_SLOTS_PER_BANK;
        current_save_slot %= SAVE_SLOTS_PER_BANK;
    }
    if (current_save_slot < 0)
        current_save_slot = 0;
    if (current_save_bank < 0 || current_save_bank >= NUM_SAVE_BANKS)
        current_save_bank = 0;

    section = "Emulation";
    inbool("EmulateTransparency", Settings.Transparency);
    inbool("BilinearMode7", Settings.BilinearMode7);
    inbool("DisplayTime", Settings.DisplayTime);
    inbool("DisplayFrameRate", Settings.DisplayFrameRate);
    inbool("DisplayPressedKeys", Settings.DisplayPressedKeys);
    inint("SpeedControlMethod", Settings.SkipFrames);
    inint("FastForwardSpeed", fast_forward_speed);
    inint("FastForwardSpeedGB", fast_forward_speed_gb);
    // a cap below 1x would be slow motion
    for (int *speed : { &fast_forward_speed, &fast_forward_speed_gb })
        if (*speed < 0 || (*speed && *speed < 100))
            *speed = 100;
    inint("SaveSRAMEveryNSeconds", Settings.AutoSaveDelay);
    inbool("BlockInvalidVRAMAccess", Settings.BlockInvalidVRAMAccessMaster);
    inbool("AllowDPadContradictions", Settings.UpAndDown);
    inbool("DisplayIndicators", Settings.DisplayIndicators);
    inbool("SnapshotScreenshots", Settings.SnapshotScreenshots);
    inint("RunAhead", Settings.RunAhead);
    inbool("AVIHiRes", avi_hires);
    if (Settings.RunAhead < 0)
        Settings.RunAhead = 0;
    if (Settings.RunAhead > 4)
        Settings.RunAhead = 4;

    section = "ROM";
    inbool("Cheat", Settings.ApplyCheats);

    section = "Hacks";
    inint("SuperFXClockMultiplier", Settings.SuperFXClockMultiplier);
    inint("SoundInterpolationMethod", Settings.InterpolationMethod);

    bool RemoveSpriteLimit = false;
    inbool("RemoveSpriteLimit", RemoveSpriteLimit);
    bool OverclockCPU = false;
    inbool("OverclockCPU", OverclockCPU);
    inbool("EchoBufferHack", Settings.SeparateEchoBuffer);
    inbool("SFCBoxOSDBackdrop", Settings.SFCBoxOSDBackdrop);
    inbool("SFCBoxOSDEnglish", Settings.SFCBoxOSDEnglish);
    inint("SFCBoxKeyswitch", Settings.SFCBoxKeyswitch);
    inint("SFCBoxKROMVersion", Settings.SFCBoxKROMVersion);
    inbool("NSSJoypadWatchdog", Settings.NSSJoypadWatchdog);
    inint("NSSDipSwitches", Settings.NSSDipSwitches);
    Settings.NSSDipSwitches &= 0xff;
    inint("PowerFest94TimeLimit", Settings.PF94TimerMinutes);
    inint("PowerFest94TimerDisplay", Settings.PF94TimerDisplay);
    inint("CampusChallenge92TimeLimit", Settings.CC92TimerMinutes);
    inint("CampusChallenge92TimerDisplay", Settings.CC92TimerDisplay);
    for (int *m : { &Settings.PF94TimerMinutes, &Settings.CC92TimerMinutes })
        if (*m < 3 || *m > 18)
            *m = 6;
    for (int *d : { &Settings.PF94TimerDisplay, &Settings.CC92TimerDisplay })
        if (*d < 0 || *d > 2)
            *d = 0;

    section = "BIOS";
    for (int i = 0; i < S9X_NUM_BIOS_SLOTS; i++)
    {
        std::string path;
        instr(S9xGetBiosSlotInfo(i)->key, path);
        S9xSetBiosPath(i, path.c_str());
        int mode = S9X_CHIP_AUTO;
        inint(std::string(S9xGetBiosSlotInfo(i)->key) + "Mode", mode);
        S9xSetChipMode(i, mode);   // ignores a non-chip slot and a mode out of range
    }

    section = "SGB";
    inint("BIOSPreference", Settings.SGB_BIOSPreference);
    // 0 was the old "No BIOS" entry, which the menu can no longer set.
    if (Settings.SGB_BIOSPreference == 0 || Settings.SGB_BIOSPreference > 2)
        Settings.SGB_BIOSPreference = 2;
    inbool("GBBIOSEnabled", Settings.GB_BIOSEnabled);
    inint("GBBootPolicy", Settings.GBBootPolicy);
    Settings.GBBootPolicy = S9xNormalizeGBBootPolicy(Settings.GBBootPolicy);
    inbool("RTCSeparateFile", Settings.GBRTCSeparate);
    inbool("RTCOff", Settings.GBRTCOff);
    instr("PrinterSendTo", gb_printer_send_to);
    inbool("PrinterInstant", gb_printer_instant);
    inint("PrinterInk", gb_printer_ink);
    inint("PrinterWindowX", gb_printer_x);
    inint("PrinterWindowY", gb_printer_y);
    inint("PrinterWindowWidth", gb_printer_width);
    inint("PrinterWindowHeight", gb_printer_height);
    inint("PrinterMagnification", gb_printer_zoom);
    std::string rtc_time;
    instr("RTCTime", rtc_time);
    if (!rtc_time.empty())
        Settings.GBRTCTime = (uint32)strtoul(rtc_time.c_str(), nullptr, 10);
    inint("RTCHuC3Format", Settings.GBRTCHuC3Format);
    if (Settings.GBRTCHuC3Format > 2)
        Settings.GBRTCHuC3Format = 0;
    inint("GBCgbRevision", Settings.GBCgbRevision);
    inint("GBDmgRevision", Settings.GBDmgRevision);
    if (Settings.GBCgbRevision > 2)
        Settings.GBCgbRevision = 0;
    if (Settings.GBDmgRevision > 1)
        Settings.GBDmgRevision = 0;

    inint("LinkPort", Settings.GBLinkPort);
    if (Settings.GBLinkPort == 0)
        Settings.GBLinkPort = 8765;

    section = "Input";

    std::string option;
    instr("ControllerOption", option);
    if (!option.empty())
    {
        for (int i = 0; i < NUM_CONTROLLER_OPTIONS; i++)
            if (option == controller_option_names[i])
                controller_option = i;
    }
    else
    {
        // Older configs stored a device per port; map the pairs the menu can
        // still express onto its options.
        std::string port0, port1;
        instr("ControllerPort0", port0);
        instr("ControllerPort1", port1);
        auto is = [](const std::string &value, const char *device) {
            return value.find(device) != std::string::npos;
        };

        if (is(port0, "mouse"))
            controller_option = CONTROLLER_MOUSE;
        else if (is(port1, "mouse"))
            controller_option = CONTROLLER_MOUSE_SWAPPED;
        else if (is(port0, "superscope") || is(port1, "superscope"))
            controller_option = CONTROLLER_SUPERSCOPE;
        else if (is(port1, "justifier"))
            controller_option = CONTROLLER_JUSTIFIER;
        else if (is(port1, "multitap"))
            controller_option = is(port0, "multitap") ? CONTROLLER_MULTITAP8 : CONTROLLER_MULTITAP5;
        else
            controller_option = CONTROLLER_JOYPADS;
    }
    inbool("SuperScopeCrosshair", superscope_crosshair_visible);

    inint("JoystickThreshold", joystick_threshold);
    inbool("EnableRumble", enable_rumble);
    inbool("SwapRumbleMotors", swap_rumble_motors);
    inint("GBTiltSensitivity", gb_tilt_sensitivity[0]);
    inint("GBTiltSource", gb_tilt_source);
    inint("GBTiltSensitivityStick", gb_tilt_sensitivity[1]);
    inint("GBTiltSensitivityMotion", gb_tilt_sensitivity[2]);
    for (int &sens : gb_tilt_sensitivity)
        sens = sens < 10 ? 10 : sens > 200 ? 200 : sens;
    if (gb_tilt_source < 0 || gb_tilt_source > 2)
        gb_tilt_source = 0;
    inint("PadPictureStyle", pad_picture_style);
    if (pad_picture_style < 0 || pad_picture_style > 2)
        pad_picture_style = 0;

    std::string buffer;
    for (int i = 0; i < NUM_JOYPADS; i++)
    {
        auto &joypad = pad[i];

        section = "Joypad " + std::to_string(i);
        for (int j = 0; j < NUM_JOYPAD_LINKS; j++)
        {
            instr(b_links[j].snes9x_name, buffer);
            joypad.data[j] = Binding(buffer.c_str());
        }
    }

    // An older config has no Pachinko section: keep the default keys
    section = "Pachinko";
    for (int j = 0; j < NUM_PACHINKO_LINKS; j++)
        if (cf.Exists((section + "::" + pachinko_link_names[j]).c_str()))
        {
            instr(pachinko_link_names[j], buffer);
            pad[PACHINKO_SLOT].data[j] = Binding(buffer.c_str());
        }

    section = "Shortcuts";
    for (int i = NUM_JOYPAD_LINKS; b_links[i].snes9x_name; i++)
    {
        instr(b_links[i].snes9x_name, buffer);
        shortcut[i - NUM_JOYPAD_LINKS] = Binding(buffer.c_str());
    }

    /* Validation */

    S9xUpdateWidescreen();

    if (RemoveSpriteLimit)
        Settings.MaxSpriteTilesPerLine = 128;
    else
        Settings.MaxSpriteTilesPerLine = 34;

    if (OverclockCPU)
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

#ifndef ALLOW_CPU_OVERCLOCK
    Settings.OneClockCycle = 6;
    Settings.OneSlowClockCycle = 8;
    Settings.TwoClockCycles = 12;
    Settings.MaxSpriteTilesPerLine = 34;
    Settings.SeparateEchoBuffer = false;
    Settings.InterpolationMethod = 2;
    Settings.BlockInvalidVRAMAccessMaster = true;
#endif

    if (default_esc_behavior != ESC_TOGGLE_MENUBAR)
        fullscreen = false;

    // The client name drives the RetroAchievements User-Agent, and only the
    // registered "SuperSnes9x" identity is accepted there, so pin it on load
    // rather than trusting whatever a stale or hand-edited config holds.
    if (ra_emulator_name != "SuperSnes9x")
        ra_emulator_name = "SuperSnes9x";

#ifdef USE_HQ2X
    if (scale_method >= NUM_FILTERS)
        scale_method = 0;
    if (hires_scale_method >= NUM_FILTERS)
        hires_scale_method = 0;
#else
    if (scale_method >= NUM_FILTERS - 3)
        scale_method = 0;
    if (hires_scale_method >= NUM_FILTERS - 3)
        hires_scale_method = 0;
#endif /* USE_HQ2X */

#ifdef USE_XBRZ
    if (scale_method >= NUM_FILTERS)
        scale_method = 0;
    if (hires_scale_method >= NUM_FILTERS)
        hires_scale_method = 0;
#else
    if (scale_method >= NUM_FILTERS - 3)
        scale_method = 0;
    if (hires_scale_method >= NUM_FILTERS - 3)
        hires_scale_method = 0;
#endif /* USE_XBRZ */

    if (Settings.SkipFrames == THROTTLE_SOUND_SYNC)
        Settings.SoundSync = true;
    else
        Settings.SoundSync = false;

    hires_effect = CLAMP(hires_effect, 0, 2);
    Settings.GBFrameBlend = CLAMP(Settings.GBFrameBlend, 0, 2);
    Settings.GBFrameBlendLayer = CLAMP(Settings.GBFrameBlendLayer, 0, 3);
    Settings.Gamma = CLAMP(Settings.Gamma, -100, 100);
    Settings.Contrast = CLAMP(Settings.Contrast, -100, 100);
    Settings.Saturation = CLAMP(Settings.Saturation, -100, 100);
    Settings.DynamicRateLimit = CLAMP(Settings.DynamicRateLimit, 1, 1000);
    Settings.SuperFXClockMultiplier = CLAMP(Settings.SuperFXClockMultiplier, 50, 400);
    ntsc_scanline_intensity = MIN(ntsc_scanline_intensity, 4);
    scanline_filter_intensity = MIN(scanline_filter_intensity, 3);

    return 0;
}

void Snes9xConfig::rebind_keys()
{
    s9xcommand_t cmd;
    std::string string;

    S9xUnmapAllControls();

    for (int joypad_i = 0; joypad_i < NUM_JOYPADS; joypad_i++)
    {
        auto &bin = pad[joypad_i].data;
        const int player = joypad_player(joypad_i);
        const std::string joypad = "Joypad" + std::to_string(player + 1) + " ";

        for (int button_i = 0; button_i < NUM_JOYPAD_LINKS; button_i++)
        {
            int dupe;
            for (dupe = button_i + 1; dupe < NUM_JOYPAD_LINKS; dupe++)
            {
                if (bin[button_i] == bin[dupe] && bin[button_i].hex() != 0)
                    break;
            }
            if (dupe < NUM_JOYPAD_LINKS || bin[button_i].hex() == 0)
                continue;

            // The pad button, plus whatever it also works on the device in
            // the neighbouring port, plus any other buttons sharing the key.
            std::vector<std::string> commands;
            commands.push_back(joypad + b_links[button_i].snes9x_name);
            S9xJoypadDeviceCommands(controller_option, player, b_links[button_i].snes9x_name, commands);

            for (dupe = button_i - 1; dupe > 0; dupe--)
            {
                if (bin[button_i] == bin[dupe])
                {
                    commands.push_back(joypad + b_links[dupe].snes9x_name);
                    S9xJoypadDeviceCommands(controller_option, player, b_links[dupe].snes9x_name, commands);
                }
            }

            string = commands[0];
            for (size_t i = 1; i < commands.size(); i++)
                string += "," + commands[i];
            if (commands.size() > 1)
                string = std::string("{") + string + "}";

            cmd = S9xGetPortCommandT(string.c_str());

            S9xMapButton(bin[button_i].base_hex(), cmd, false);
        }
    }

    for (int i = NUM_JOYPAD_LINKS; b_links[i].snes9x_name; i++)
    {
        cmd = S9xGetPortCommandT(b_links[i].snes9x_name);
        S9xMapButton(shortcut[i - NUM_JOYPAD_LINKS].base_hex(),
                     cmd,
                     false);
    }

    // The Sunsoft Pachinko's own keys, live only while it is plugged in
    if (controller_option == CONTROLLER_PACHINKO)
    {
        const char *pachinko_commands[NUM_PACHINKO_LINKS] = { "Pachinko Stronger", "Pachinko Weaker", "Pachinko Stop" };
        for (int j = 0; j < NUM_PACHINKO_LINKS; j++)
            if (pad[PACHINKO_SLOT].data[j].hex())
                S9xMapButton(pad[PACHINKO_SLOT].data[j].base_hex(), S9xGetCommandT(pachinko_commands[j]), false);
    }

    // The host pointer aims every device that can sit in a port, whichever
    // one is plugged in. The second Justifier is the exception: as on win32
    // it is steered from pad 2's D-pad through a pseudo pointer (see
    // S9xJoypadDeviceCommands), so it must not also be claimed by the mouse.
    cmd = S9xGetPortCommandT("Pointer Mouse1+Mouse2+Superscope+Justifier1+MacsRifle");
    S9xMapPointer(BINDING_MOUSE_POINTER, cmd, true);

    cmd = S9xGetPortCommandT("Pointer Justifier2");
    S9xMapPointer(PseudoPointerBase, cmd, false);

    cmd = S9xGetPortCommandT("{Mouse1 L,Mouse2 L,Superscope Fire,Justifier1 Trigger,MacsRifle Trigger}");
    S9xMapButton(BINDING_MOUSE_BUTTON0, cmd, false);

    cmd = S9xGetPortCommandT("Superscope ToggleTurbo");
    S9xMapButton(BINDING_MOUSE_BUTTON1, cmd, false);

    cmd = S9xGetPortCommandT("{Mouse1 R,Mouse2 R,Superscope Pause,Justifier1 Start}");
    S9xMapButton(BINDING_MOUSE_BUTTON2, cmd, false);

    cmd = S9xGetPortCommandT("Superscope Cursor");
    S9xMapButton(BINDING_MOUSE_BUTTON0 + 7, cmd, false);

    cmd = S9xGetPortCommandT("{Superscope AimOffscreen,Justifier1 AimOffscreen}");
    S9xMapButton(BINDING_MOUSE_BUTTON0 + 8, cmd, false);
}
