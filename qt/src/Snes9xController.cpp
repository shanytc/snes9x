#include "Snes9xController.hpp"
#include "EmuConfig.hpp"
#include "SoftwareScalers.hpp"
#include "SoftwareFilters.hpp"
#include "fscompat.h"
#include <filesystem>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
namespace fs = std::filesystem;

#include "snes9x.h"
#include "memmap.h"
#include "apu/apu.h"
#include "sgb/sgb.h"
#include "biosmanager.h"
#include "memdomains.h"
#include "common/audio/audio_waveform.hpp"
#include "gfx.h"
#include "ppu.h"
#include "snapshot.h"
#include "screenshot.h"
#include "controls.h"
#include "crosshairs.h"
#include "cheats.h"
#include "movie.h"
#include "common/recording/avi_recorder.hpp"
#include "common/video/gb_camera_v4l2.hpp"
#include "common/video/std_chrono_throttle.hpp"
#include "common/emu_speed.hpp"
#include "acidsgb.h"

#ifdef KAILLERA_SUPPORT
#include "kaillera_client.h"
#endif
#include "display.h"
#include "conffile.h"
#include "statemanager.h"
#include "sgb/sgb.h"

Snes9xController *g_snes9xcontroller = nullptr;
StateManager g_state_manager;

Snes9xController::Snes9xController()
{
    init();
}

Snes9xController::~Snes9xController()
{
    deinit();
}

Snes9xController *Snes9xController::get()
{
    if (!g_snes9xcontroller)
    {
        g_snes9xcontroller = new Snes9xController();
    }

    return g_snes9xcontroller;
}

void Snes9xController::init()
{
    // The controller-device master flags are set per port configuration in
    // updateBindings().
    Settings.Transparency = true;
    Settings.Stereo = true;
    Settings.ReverseStereo = false;
    Settings.SixteenBitSound = true;
    Settings.StopEmulation = true;
    Settings.HDMATimingHack = 100;
    Settings.SkipFrames = 0;
    Settings.TurboSkipFrames = 9;
    Settings.NetPlay = false;

    Settings.UpAndDown = false;
    Settings.InterpolationMethod = DSP_INTERPOLATION_GAUSSIAN;
    Settings.FrameTime = 16639;
    Settings.FrameTimeNTSC = 16639;
    Settings.FrameTimePAL = 20000;
    Settings.DisplayFrameRate = false;
    Settings.DisplayTime = false;
    Settings.DisplayFrameRate = false;
    Settings.DisplayPressedKeys = false;
    Settings.DisplayIndicators = true;
    Settings.SoundPlaybackRate = 48000;
    Settings.SoundInputRate = 32040;
    Settings.BlockInvalidVRAMAccessMaster = true;
    Settings.SoundSync = false;
    Settings.Mute = false;
    Settings.DynamicRateControl = false;
    Settings.DynamicRateLimit = 5;
    Settings.SuperFXClockMultiplier = 100;
    Settings.SFCBoxKeyswitch = 1;
    Settings.MaxSpriteTilesPerLine = 34;
    Settings.OverclockMode = 0;
    Settings.OverclockExtraScanlines = 0;
    Settings.OneClockCycle = 6;
    Settings.OneSlowClockCycle = 8;
    Settings.TwoClockCycles = 12;
    Settings.ShowOverscan = false;
    Settings.InitialInfoStringTimeout = 120;
    Settings.SGB_BIOSPreference = 2;
    Settings.GB_BIOSEnabled = true;
    Settings.GBBootPolicy = S9X_GBBOOT_AUTO;
    /* Embed a screenshot in each snapshot so the save/load-with-preview
     * dialog has something to show, as win32 does by default. */
    Settings.SnapshotScreenshots = true;

    CPU.Flags = 0;

    rewind_buffer_size = 0;
    rewind_frame_interval = 5;
    Settings.RunAhead = 0;
    Settings.InRunAhead = false;

    Memory.Init();
    S9xInitAPU();
    // Non-zero so the SPC resampler has headroom for SGB BIOS-mode block
    // draining (win32 uses 25, libretro 32); 0 fell back to ~11ms and the SPC
    // layer underran mid-block into crackle.
    S9xInitSound(32);
    S9xSetSamplesAvailableCallback([](void *data) {
        ((Snes9xController *)data)->SamplesAvailable();
    }, this);

    S9xGraphicsInit();
    S9xInitInputDevices();
    S9xUnmapAllControls();
    S9xCheatsEnable();

    // Game Boy Camera webcam feed; the capture itself is started by
    // updateSettings() once the config says so.
    S9xGBCameraRegister();

    active = false;
}

void Snes9xController::deinit()
{
    S9xGBCameraStop();
    if (active)
        S9xAutoSaveSRAM();
    S9xGraphicsDeinit();
    S9xDeinitAPU();
}

void Snes9xController::updateSettings(EmuConfig *config)
{
    Settings.UpAndDown = config->allow_opposing_dpad_directions;

    Settings.InterpolationMethod = config->sound_filter;

    // The Speed +/- hotkeys' choice holds when a setting changes.
    const int speed = S9xSpeedPercent();
    if (config->fixed_frame_rate == 0.0)
    {
        Settings.FrameTimeNTSC = 16639;
        Settings.FrameTimePAL = 20000;
    }
    else
    {
        Settings.FrameTimeNTSC = Settings.FrameTimePAL =
            1000000 / config->fixed_frame_rate;
    }
    Settings.FrameTime = (S9xNormalFrameTime() * 100 + speed / 2) / speed;

    Settings.TurboSkipFrames = config->fast_forward_skip_frames;
    fast_forward_speed = config->fast_forward_speed;
    fast_forward_speed_gb = config->fast_forward_speed_gb;
    S9xSetBackdropCycle(config->backdrop_cycle.c_str());

    Settings.DisplayTime = config->show_time;

    if (config->display_messages == EmuConfig::eInscreen)
        Settings.AutoDisplayMessages = true;
    else
        Settings.AutoDisplayMessages = false;

    Settings.DisplayFrameRate = config->show_frame_rate;

    Settings.DisplayPressedKeys = config->show_pressed_keys;
    {
        // Video > 3D Display > Settings...: the amounts, kept to their ranges.
        layer3d::Options amounts;
        for (int l = 0; l < layer3d::kLayers; l++)
            amounts.layerDepth[l] = config->view3d_layer_depth[l] =
                std::clamp(config->view3d_layer_depth[l], layer3d::kLayerDepthMin, layer3d::kLayerDepthMax);
        for (int l = 0; l < layer3d::kLayers; l++)
            amounts.layerPosition[l] = config->view3d_layer_position[l] =
                std::clamp(config->view3d_layer_position[l], layer3d::kLayerPositionMin, layer3d::kLayerPositionMax);
        amounts.tiles = config->view3d_depth_by_tile;
        amounts.solidTiles = config->view3d_solid_tiles =
            std::clamp(config->view3d_solid_tiles, layer3d::kSolidTilesMin, layer3d::kSolidTilesMax);
        amounts.roundness = config->view3d_roundness =
            std::clamp(config->view3d_roundness, layer3d::kRoundnessMin, layer3d::kRoundnessMax);
        amounts.edgeRadius = config->view3d_edge_radius =
            std::clamp(config->view3d_edge_radius, layer3d::kEdgeRadiusMin, layer3d::kEdgeRadiusMax);
        amounts.shape = config->view3d_shape = std::clamp(config->view3d_shape, 0, layer3d::kShapeCount - 1);
        amounts.lightDirection = config->view3d_light_direction =
            std::clamp(config->view3d_light_direction, layer3d::kLightDirectionMin, layer3d::kLightDirectionMax);
        amounts.lightHeight = config->view3d_light_height =
            std::clamp(config->view3d_light_height, layer3d::kLightHeightMin, layer3d::kLightHeightMax);
        for (int l = 0; l < layer3d::kLayers; l++)
            amounts.layerShadow[l] = config->view3d_layer_shadow[l] =
                std::clamp(config->view3d_layer_shadow[l], layer3d::kShadowStrengthMin, layer3d::kShadowStrengthMax);
        amounts.shadowTilt = config->view3d_shadow_tilt =
            std::clamp(config->view3d_shadow_tilt, layer3d::kShadowTiltMin, layer3d::kShadowTiltMax);
        amounts.blur = config->view3d_blur = std::clamp(config->view3d_blur, layer3d::kBlurMin, layer3d::kBlurMax);
        amounts.hazeAmount = config->view3d_haze =
            std::clamp(config->view3d_haze, layer3d::kHazeAmountMin, layer3d::kHazeAmountMax);
        amounts.eyeDistance = config->view3d_eye_distance =
            std::clamp(config->view3d_eye_distance, layer3d::kEyeDistanceMin, layer3d::kEyeDistanceMax);
        set3DAmounts(amounts);
    }

    Settings.DisplayIndicators = config->show_indicators;

    if (Settings.SoundPlaybackRate != config->playback_rate || Settings.SoundInputRate != config->input_rate)
    {
        Settings.SoundInputRate = config->input_rate;
        Settings.SoundPlaybackRate = config->playback_rate;
        S9xUpdateDynamicRate();
    }

    // The preference lives in ...Master; ApplyROMFixes copies it into the
    // effective flag per game, so writing the effective one here was lost on
    // every ROM load.
    Settings.BlockInvalidVRAMAccessMaster = !config->allow_invalid_vram_access;

    Settings.SnapshotScreenshots = config->snapshot_screenshots;

    Settings.SoundSync = config->speed_sync_method == EmuConfig::eSoundSync;

    Settings.Mute = config->mute_audio;

    // Per-source SGB BIOS-mix volumes — only take effect inside S9xMixSpcOverGB
    // when SGB BIOS mode is active. Clamp to the same 0..100 range as the UI.
    {
        auto clamp_pct = [](int v) -> unsigned int {
            if (v < 0)   v = 0;
            if (v > 100) v = 100;
            return (unsigned int)v;
        };
        S9xSGBMixVolumeSPC = clamp_pct(config->sgb_mix_volume_spc);
        S9xSGBMixVolumeGB  = clamp_pct(config->sgb_mix_volume_gb);

        auto clamp_db = [](int v) -> unsigned int {
            if (v < 0)                v = 0;
            if (v > S9X_GAIN_MAX_DB)  v = S9X_GAIN_MAX_DB;
            return (unsigned int)v;
        };
        S9xSGBMixGainSPC = clamp_db(config->sgb_mix_gain_spc);
        S9xSGBMixGainGB  = clamp_db(config->sgb_mix_gain_gb);
    }

    // Color correction feeds the palette tables, so a change only shows up
    // after S9xFixColourBrightness rebuilds them.
    {
        bool changed = Settings.ColorCorrection != (bool8)config->color_correction ||
                       Settings.AdjustmentsEnabled != (bool8)config->color_adjustments_enabled ||
                       Settings.Gamma != config->color_gamma ||
                       Settings.Contrast != config->color_contrast ||
                       Settings.Saturation != config->color_saturation;

        Settings.ColorCorrection = config->color_correction;
        Settings.AdjustmentsEnabled = config->color_adjustments_enabled;
        Settings.Gamma = config->color_gamma;
        Settings.Contrast = config->color_contrast;
        Settings.Saturation = config->color_saturation;

        if (changed && active)
            S9xFixColourBrightness();
    }

    Settings.DynamicRateControl = config->dynamic_rate_control;

    Settings.DynamicRateLimit = config->dynamic_rate_limit * 1000;
    Settings.GBSuppressNRxGlitches = config->suppress_nrx_glitches;

    Settings.SuperFXClockMultiplier  = config->superfx_clock_multiplier;

    // "Use shadow echo buffer": give the APU echo its own buffer so it can't
    // overwrite APU RAM. Only honored in ALLOW_CPU_OVERCLOCK builds, which is how
    // the Qt core is compiled. Previously the checkbox/config value was stored
    // but never applied here.
    Settings.SeparateEchoBuffer = config->enable_shadow_buffer;

    // Which SGB BIOS the Automatic consoles prefer (1=SGB1, 2=SGB2). 0 was the
    // old "No BIOS" entry, which the menu can no longer set.
    Settings.SGB_BIOSPreference = (config->sgb_bios_preference < 1 || config->sgb_bios_preference > 2)
                                      ? 2
                                      : (uint8)config->sgb_bios_preference;

    // GB/GBC boot ROM; inert until the user supplies dmg_boot.bin/cgb_boot.bin.
    Settings.GB_BIOSEnabled = config->gb_bios_enabled;
    Settings.GBBootPolicy = S9xNormalizeGBBootPolicy(config->gb_boot_policy);

    // MBC3/HuC3/TAMA5 clocks: where they're saved and what clock they follow.
    Settings.GBRTCSeparate = config->gb_rtc_separate;
    Settings.GBRTCOff      = config->gb_rtc_off;
    Settings.GBRTCTime     = config->gb_rtc_time;
    Settings.GBRTCHuC3Format = (uint8)config->gb_rtc_huc3_format;
    Settings.GBCgbRevision = (uint8)config->gb_cgb_revision;
    Settings.GBDmgRevision = (uint8)config->gb_dmg_revision;

    for (int i = 0; i < S9X_NUM_BIOS_SLOTS; i++)
    {
        S9xSetBiosPath(i, config->bios_paths[i].c_str());
        S9xSetChipMode(i, config->chip_modes[i]);
    }

    // Game Boy link cable. Only the stored preferences are pushed here; the
    // session itself opens on ROM load (see AutoStartGBLink in memmap.cpp).
    Settings.GBLinkMode = (config->sgb_link_mode < 0 || config->sgb_link_mode > 2)
                              ? 0
                              : (uint8)config->sgb_link_mode;
    Settings.GBLinkPort = (config->sgb_link_port < 1 || config->sgb_link_port > 65535)
                              ? 8765
                              : (uint16)config->sgb_link_port;
    Settings.GBLinkAutoStart = config->sgb_link_auto_start;
    snprintf(Settings.GBLinkHost, sizeof(Settings.GBLinkHost), "%s",
             config->sgb_link_host.empty() ? "localhost" : config->sgb_link_host.c_str());

    // The DIP block reaches NSS.DipSwitches on the next load, or from the menu.
    Settings.NSSDipSwitches = (uint32)(config->nss_dip_switches & 0xff);
    Settings.NSSJoypadWatchdog = config->nss_joypad_watchdog;
    Settings.SFCBoxOSDBackdrop = config->sfcbox_osd_backdrop;
    Settings.SFCBoxOSDEnglish = config->sfcbox_osd_english;
    Settings.SFCBoxKeyswitch = (uint32)config->sfcbox_keyswitch;   // read at the next power-on
    Settings.SFCBoxKROMVersion = (uint32)config->sfcbox_krom_version;   // read at the next load
    Settings.PF94TimerMinutes = config->pf94_timer_minutes;
    Settings.PF94TimerDisplay = config->pf94_timer_display;
    Settings.CC92TimerMinutes = config->cc92_timer_minutes;
    Settings.CC92TimerDisplay = config->cc92_timer_display;

    if (rewind_buffer_size != config->rewind_buffer_size && active)
    {
        g_state_manager.init(config->rewind_buffer_size * 1048576);
    }
    rewind_buffer_size = config->rewind_buffer_size;
    rewind_frame_interval = config->rewind_frame_interval;

    Settings.RunAhead = config->run_ahead_frames < 0 ? 0 : (config->run_ahead_frames > 4 ? 4 : config->run_ahead_frames);

    if (config->remove_sprite_limit)
        Settings.MaxSpriteTilesPerLine = 128;
    else
        Settings.MaxSpriteTilesPerLine = 34;

    const int overclock_cycles[4][2] = { { 6, 8 }, { 6, 6 }, { 3, 4 }, { 1, 1 } };
    Settings.OneClockCycle = overclock_cycles[config->overclock][0];
    Settings.OneSlowClockCycle = overclock_cycles[config->overclock][1];
    Settings.TwoClockCycles = overclock_cycles[config->overclock][0] * 2;

    if (config->overclock_scanlines > 0)
    {
        Settings.OverclockMode = 4;
        Settings.OverclockExtraScanlines = config->overclock_scanlines;
    }
    else
    {
        Settings.OverclockMode = 0;
        Settings.OverclockExtraScanlines = 0;
    }

    Settings.ShowOverscan = config->show_overscan;
    Settings.Transparency = config->transparency_effects;
    Settings.BilinearMode7 = config->bilinear_mode7;
    blend_hires = config->blend_hires;

    S9xSetWidescreenDefaults(&Settings.Widescreen);
    Settings.Widescreen.Mode = config->widescreen ? WS_MODE_ON : WS_MODE_OFF;
    if (config->widescreen)
        Settings.Widescreen.Aspect = (uint16)config->widescreen;
    S9xUpdateWidescreen();

    // Game Boy frame-blend (Super Game Boy). Push the stored mode/layer first, then,
    // when "Auto Layer Transparency" is on, let the per-title table in sgb.cpp pick
    // the mode/layer for the loaded Game Boy game. Like win32, there is a single
    // stored value: the auto pick overwrites it in place (config <- Settings) so it
    // persists, rather than being kept beside a separate "manual" value.
    // The actual blending and fast-forward bypass live in S9xBlendGameBoyFrames().
    Settings.GBFrameBlendAuto  = config->gb_frame_blend_auto;
    Settings.GBFrameBlend      = config->gb_frame_blend;
    Settings.GBFrameBlendLayer = config->gb_frame_blend_layer;
    if (config->gb_frame_blend_auto)
    {
        S9xSGBApplyAutoBlend();
        config->gb_frame_blend       = Settings.GBFrameBlend;
        config->gb_frame_blend_layer = Settings.GBFrameBlendLayer;
    }

    // Game Boy Camera webcam feed: (re)start or stop the capture to match.
    Settings.GBVideoCamera = config->gb_video_camera;
    Settings.GBVideoCameraIndex = (uint8)std::clamp(config->gb_video_camera_index, 0, 255);
    S9xGBCameraApply();

    high_resolution_effect = config->high_resolution_effect;
    software_filter = S9xSoftwareFilterFromName(config->software_filter);
    software_filter_hires = S9xSoftwareFilterFromName(config->software_filter_hires);

    config_folder = EmuConfig::findConfigDir();

    auto doFolder = [&](int location, std::string &dest, const std::string &src, const char *subfolder_name)
    {
        if (location == EmuConfig::eROMDirectory)
            dest = "";
        else if (location == EmuConfig::eConfigDirectory)
            dest = config_folder + "/" + subfolder_name;
        else
            dest = src;
    };

    // 0 disables the timer; the core then only writes SRAM on exit/reset.
    Settings.AutoSaveDelay = config->sram_save_interval < 0 ? 0 : config->sram_save_interval;

    doFolder(config->sram_location, sram_folder, config->sram_folder, "sram");
    doFolder(config->state_location, state_folder, config->state_folder, "state");
    doFolder(config->cheat_location, cheat_folder, config->cheat_folder, "cheat");
    doFolder(config->patch_location, patch_folder, config->patch_folder, "patch");
    doFolder(config->export_location, export_folder, config->export_folder, "export");
    doFolder(config->bios_location, bios_folder, config->bios_folder, "bios");
    doFolder(config->profile_location, profile_folder, config->profile_folder, "profiles");
}

bool Snes9xController::openFile(const std::string &filename)
{
    if (active)
        S9xAutoSaveSRAM();
    // A recording belongs to one game: the next one may have another frame
    // rate or screen size. (LoadROM itself ends any movie.)
    S9xAVIStop();
    active = false;
    Settings.StopEmulation = true; // as on win32: set for every load, cleared once a game runs
    auto result = Memory.LoadROM(filename.c_str());
    if (result)
    {
        active = true;
        Settings.StopEmulation = false;
        Memory.LoadSRAM(S9xGetFilename(".srm", SRAM_DIR).c_str());
        run_ahead_buffer.clear();
    }
    return active;
}

void Snes9xController::mainLoopWithRunAhead()
{
    // Run-ahead: commit 1 hidden frame, save state, run N-1 more hidden frames
    // to "look into the future", then run the displayed frame as a preview, and
    // finally restore to the committed state. The displayed frame shows what
    // the game will look like N frames in the future given the current input,
    // reducing apparent input latency by N frames.
    int numAheadFrames = Settings.RunAhead;
    if (numAheadFrames > 4)
        numAheadFrames = 4;

    // Minimize per-frame overhead:
    // - drop the ~500KB screenshot from the state
    // - enable fast path (skips 512KB screen memset + memory zeroing on load)
    // - detach the sample-available callback during hidden frames so their
    //   audio never reaches the OS buffer; otherwise we push multiple frames
    //   of audio per iteration and the buffer fills faster than it drains
    bool8 savedScreenshots = Settings.SnapshotScreenshots;
    bool8 savedFast = Settings.FastSavestates;
    Settings.SnapshotScreenshots = false;
    Settings.FastSavestates = true;

    // S9xFreezeSize() is expensive (it does a full dry-run serialization), so
    // cache the buffer until the next ROM load.
    if (run_ahead_buffer.empty())
        run_ahead_buffer.resize(S9xFreezeSize());

    // Suppress audio output for the hidden frames
    S9xSetSamplesAvailableCallback(nullptr, nullptr);

    // Snapshot the resampler so we can undo the hidden frames' effect on it
    // (preserves filter continuity across iterations)
    S9xRunAheadSaveAudio();

    Settings.InRunAhead = true;

    // First hidden frame: the "commit" frame — its state gets saved and
    // becomes the starting point of the next iteration
    IPPU.RenderThisFrame = false;
    S9xMainLoop();

    // Save state at end of the committed frame
    S9xFreezeGameMem(run_ahead_buffer.data(), run_ahead_buffer.size());

    // Additional hidden frames (peek further into the future)
    for (int i = 1; i < numAheadFrames; i++)
    {
        IPPU.RenderThisFrame = false;
        S9xMainLoop();
    }

    Settings.InRunAhead = false;

    // Restore resampler state so the displayed frame's output flows on
    // directly from the previous displayed frame's output
    S9xRunAheadLoadAudio();

    // Re-enable audio output for the displayed frame
    S9xSetSamplesAvailableCallback([](void *data) {
        ((Snes9xController *)data)->SamplesAvailable();
    }, this);

    // Displayed "preview" frame: renders and throttles normally
    IPPU.RenderThisFrame = true;
    S9xMainLoop();

    // Restore to end-of-committed-frame so next iteration starts from there
    S9xUnfreezeGameMem(run_ahead_buffer.data(), run_ahead_buffer.size());

    Settings.SnapshotScreenshots = savedScreenshots;
    Settings.FastSavestates = savedFast;
}

void Snes9xController::mainLoop()
{
    if (!active)
        return;

    if (rewind_buffer_size > 0)
    {
        if (rewinding)
        {
            uint16 joypads[8];
            for (int i = 0; i < 8; i++)
                joypads[i] = MovieGetJoypad(i);

            rewinding = g_state_manager.pop();

            for (int i = 0; i < 8; i++)
                MovieSetJoypad(i, joypads[i]);
        }
        else if (IPPU.TotalEmulatedFrames % rewind_frame_interval == 0)
            g_state_manager.push();

        if (rewinding)
            Settings.Mute |= 0x80;
        else
            Settings.Mute &= ~0x80;
    }

#ifdef KAILLERA_SUPPORT
    // Kaillera input exchange — sync joypads with remote players
    if (KailleraClientIsPlaying())
    {
        int localIdx = KClient.playerNumber - 1;
        if (localIdx < 0) localIdx = 0;

        unsigned short localInput = (unsigned short)(MovieGetJoypad(localIdx) & 0xFFFF);
        unsigned short allInputs[8] = {};

        int numPlayers = KailleraClientExchangeInput(localInput, allInputs, 8);
        if (numPlayers < 0)
        {
            // Game ended — stop emulation immediately for this player
            active = false;
            Settings.StopEmulation = TRUE;
            return;
        }
        else
        {
            for (int j = 0; j < numPlayers && j < 8; j++)
                MovieSetJoypad(j, allInputs[j]);
        }
    }
    else if (KClient.sync.gameEnded)
    {
        // Game ended while emu thread was not in ExchangeInput (e.g. mid-frame
        // when remote player dropped). Stop emulation directly on the emu thread
        // instead of waiting for the async GUI callback.
        {
            std::lock_guard<std::mutex> lk(KClient.sync.mutex);
            KClient.sync.gameEnded = false;
        }
        active = false;
        Settings.StopEmulation = TRUE;
        return;
    }
#endif

    bool use_run_ahead = Settings.RunAhead > 0 && !rewinding && !Settings.TurboMode;
#ifdef KAILLERA_SUPPORT
    // Never run ahead during netplay — the input exchange is once per call,
    // and hidden frames would desync us from the remote players.
    if (KailleraClientIsPlaying())
        use_run_ahead = false;
#endif

    if (use_run_ahead)
        mainLoopWithRunAhead();
    else
        S9xMainLoop();
    S9xMemApplyFreezes(); // Tools > Hex Editor's frozen bytes

    S9xAVIEndFrame();
}

void Snes9xController::setPaused(bool paused)
{
    Settings.Paused = paused;
}

void Snes9xController::updateSoundBufferLevel(int empty, int total)
{
    S9xUpdateDynamicRate(empty, total);
}

/* ---- Video > 3D ----------------------------------------------------------- */

namespace {

std::atomic<bool> s_view3d{ false };
std::mutex s_view3d_mutex;                  // the view and the options: changed on the UI thread
layer3d::View s_view3d_view = layer3d::DefaultView();
layer3d::Options s_view3d_options;          // the menu's switches and the Settings dialog's amounts
std::vector<uint16_t> s_view3d_buffer;      // as GFX.ScreenBuffer: room above for the overscan offset

// The picture last handed to the canvas, to show again when 3D goes off while paused.
struct ShownFrame
{
    uint16_t *data = nullptr;
    int width = 0, height = 0, pitch = 0;
    double rate = 60.0;
};
ShownFrame s_game_frame;
// The last frame went out as the stack: GFX.Screen holds the game's, not yet reshaped.
bool s_last_was_3d = false;

// The frame, through the software filter for its size, to the canvas; what it was handed.
// The filters can only grow the image, so `filter_buffer` sized for the largest frame
// seen so far is never shrunk: the canvas may draw from it again.
ShownFrame Display(uint16_t *data, int width, int height, int pitch, int filter, double frame_rate,
                   std::vector<uint16_t> &filter_buffer)
{
    auto &display = Snes9xController::get()->screen_output_function;
    if (filter != 0)
    {
        int filtered_width = width;
        int filtered_height = height;
        S9xSoftwareFilterScale(filter, filtered_width, filtered_height);
        if (filter_buffer.size() < (size_t)filtered_width * filtered_height)
            filter_buffer.resize(filtered_width * filtered_height);

        S9xApplySoftwareFilter(filter,
                               (uint8_t *)data, pitch,
                               (uint8_t *)filter_buffer.data(), filtered_width * 2,
                               width, height);
        display(filter_buffer.data(), filtered_width, filtered_height, filtered_width * 2, frame_rate);
        return { filter_buffer.data(), filtered_width, filtered_height, filtered_width * 2, frame_rate };
    }
    display(data, width, height, pitch, frame_rate);
    return { data, width, height, pitch, frame_rate };
}

// The layers stacked in 3D in place of the picture, OSD over them; false: show the picture.
bool Present3D()
{
    auto controller = Snes9xController::get();
    if (!s_view3d || !controller->screen_output_function || Settings.StopEmulation ||
        !LayerCapture.Valid || s_view3d_buffer.empty())
        return false;

    // Twice the picture's own size, so it fills the same frame on screen.
    const int w = (SNES_WIDTH + 2 * S9xWidescreenColumns()) * 2;
    const int h = (Settings.ShowOverscan ? SNES_HEIGHT_EXTENDED : SNES_HEIGHT) * 2;
    uint16_t *dst = &s_view3d_buffer[GFX.RealPPL * 32];
    layer3d::View view;
    layer3d::Options options;
    {
        std::lock_guard<std::mutex> lock(s_view3d_mutex);
        view = s_view3d_view;
        options = s_view3d_options;
    }
    float par = 1.0f, aspect = (float)w / h;
    if (controller->shape_3d)
        controller->shape_3d(w, h, &par, &aspect);
    if (!layer3d::Render(view, dst, GFX.RealPPL, w, h, par, aspect, options))
        return false;

    // The OSD draws into GFX.Screen at IPPU's size: lent the 3D frame's while it draws.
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

    // Twice the picture's size: the hi-res frames' filter, as win32 picks.
    static std::vector<uint16_t> filter_buffer;
    controller->presenting_3d = true;
    Display(dst, w, h, GFX.Pitch, controller->software_filter_hires, Settings.PAL ? 50.0 : 60.098813,
            filter_buffer);
    controller->presenting_3d = false;
    return true;
}

} // namespace

bool Snes9xController::set3DView(bool on)
{
    if (on == s_view3d)
        return true;
    if (on)
    {
        if (!S9xSetLayerCapture(TRUE))
            return false;
        // Kept once made: the canvas may still be showing it after 3D goes off.
        if (s_view3d_buffer.empty())
            s_view3d_buffer.assign(GFX.ScreenBuffer.size(), 0);
        S9xCaptureLayersStill(); // shown at once, not from the next frame on
    }
    else
        S9xSetLayerCapture(FALSE);
    s_view3d = on;
    return true;
}

bool Snes9xController::view3D() const
{
    return s_view3d;
}

void Snes9xController::set3DFrames(bool on)
{
    std::lock_guard<std::mutex> lock(s_view3d_mutex);
    s_view3d_options.frames = on;
}

bool Snes9xController::view3DFrames() const
{
    std::lock_guard<std::mutex> lock(s_view3d_mutex);
    return s_view3d_options.frames;
}

void Snes9xController::set3DDepth(bool on)
{
    std::lock_guard<std::mutex> lock(s_view3d_mutex);
    s_view3d_options.depth = on;
}

bool Snes9xController::view3DDepth() const
{
    std::lock_guard<std::mutex> lock(s_view3d_mutex);
    return s_view3d_options.depth;
}

void Snes9xController::set3DSmooth(bool on)
{
    std::lock_guard<std::mutex> lock(s_view3d_mutex);
    s_view3d_options.smooth = on;
}

bool Snes9xController::view3DSmooth() const
{
    std::lock_guard<std::mutex> lock(s_view3d_mutex);
    return s_view3d_options.smooth;
}

void Snes9xController::set3DAntiAlias(bool on)
{
    std::lock_guard<std::mutex> lock(s_view3d_mutex);
    s_view3d_options.antialias = on;
}

bool Snes9xController::view3DAntiAlias() const
{
    std::lock_guard<std::mutex> lock(s_view3d_mutex);
    return s_view3d_options.antialias;
}

void Snes9xController::set3DAmounts(const layer3d::Options &amounts)
{
    std::lock_guard<std::mutex> lock(s_view3d_mutex);
    std::copy(amounts.layerDepth, amounts.layerDepth + layer3d::kLayers, s_view3d_options.layerDepth);
    std::copy(amounts.layerPosition, amounts.layerPosition + layer3d::kLayers, s_view3d_options.layerPosition);
    s_view3d_options.tiles = amounts.tiles;
    s_view3d_options.solidTiles = amounts.solidTiles;
    s_view3d_options.roundness = amounts.roundness;
    s_view3d_options.edgeRadius = amounts.edgeRadius;
    s_view3d_options.shape = amounts.shape;
    s_view3d_options.lightDirection = amounts.lightDirection;
    s_view3d_options.lightHeight = amounts.lightHeight;
    std::copy(amounts.layerShadow, amounts.layerShadow + layer3d::kLayers, s_view3d_options.layerShadow);
    s_view3d_options.shadowTilt = amounts.shadowTilt;
    s_view3d_options.blur = amounts.blur;
    s_view3d_options.hazeAmount = amounts.hazeAmount;
    s_view3d_options.eyeDistance = amounts.eyeDistance;
}

layer3d::Options Snes9xController::view3DOptions() const
{
    std::lock_guard<std::mutex> lock(s_view3d_mutex);
    return s_view3d_options;
}

void Snes9xController::change3DView(const std::function<void(layer3d::View &)> &change)
{
    std::lock_guard<std::mutex> lock(s_view3d_mutex);
    change(s_view3d_view);
}

void Snes9xController::change3DOptions(const std::function<void(layer3d::Options &)> &change)
{
    std::lock_guard<std::mutex> lock(s_view3d_mutex);
    change(s_view3d_options);
}

layer3d::View Snes9xController::view3DView() const
{
    std::lock_guard<std::mutex> lock(s_view3d_mutex);
    return s_view3d_view;
}

void Snes9xController::presentAgain()
{
    if (!active || Settings.StopEmulation || !Settings.Paused || !screen_output_function)
        return;
    if (Present3D())
        s_last_was_3d = true;
    else if (s_last_was_3d) // the game's frame never went out: through the usual path now
        S9xDeinitUpdate(IPPU.RenderedScreenWidth, IPPU.RenderedScreenHeight);
    else if (s_game_frame.data)
        screen_output_function(s_game_frame.data, s_game_frame.width, s_game_frame.height,
                               s_game_frame.pitch, s_game_frame.rate);
}

bool8 S9xDeinitUpdate(int width, int height)
{
    if (S9xAcidSgbChild)
        return true; // no window to draw into
    static int last_height = 0;
    int yoffset = 0;

    auto &display = Snes9xController::get()->screen_output_function;
    if (display == nullptr)
        return true;

    // BIOS-less Super Game Boy frames are native 160x144, so only reject
    // degenerate sizes (as the gtk port does), not anything below 256x224.
    if (width <= 0 || height <= 0)
        return false;

    if (last_height > height)
        memset(GFX.Screen + GFX.RealPPL * height, 0, GFX.Pitch * (last_height - height));

    last_height = height;

    if (Settings.ShowOverscan)
    {
        if (height == SNES_HEIGHT)
        {
            yoffset = -8;
            height = SNES_HEIGHT_EXTENDED;
        }
        if (height == SNES_HEIGHT * 2)
        {
            yoffset = -16;
            height = SNES_HEIGHT_EXTENDED * 2;
        }
    }
    else
    {
        if (height == SNES_HEIGHT_EXTENDED)
        {
            yoffset = 7;
            height = SNES_HEIGHT;
        }
        if (height == SNES_HEIGHT_EXTENDED * 2)
        {
            yoffset = 14;
            height = SNES_HEIGHT * 2;
        }
    }

    uint16_t *screen_view = GFX.Screen + (yoffset * (int)GFX.RealPPL);

    // The AVI gets the frame as the SNES drew it, before the hi-res effect
    // and software filter reshape it for the window.
    if (!Settings.Paused)
        S9xAVICaptureFrame(screen_view, GFX.Pitch, width, height);

    // Video > 3D: the layers stacked in 3D take the picture's place.
    s_last_was_3d = Present3D();
    if (s_last_was_3d)
        return true;

    auto controller = Snes9xController::get();
    auto hires_effect = controller->high_resolution_effect;
    // "Hi-res" is a frame drawn at two pixels per SNES column, whatever the
    // column count is - widescreen adds columns without doubling them.
    const bool native_hires = (width > S9xWideWidth());
    bool double_width = native_hires;

    if (!Settings.Paused)
    {
        if (hires_effect == EmuConfig::eScaleUp)
        {
            S9xForceHires(screen_view, GFX.Pitch, width, height);
            double_width = true;
        }
        else if (hires_effect == EmuConfig::eScaleDown)
        {
            S9xMergeHires(screen_view, GFX.Pitch, width, height);
            double_width = false;
        }
    }

    const double frame_rate = Settings.PAL ? 50.0 : 60.098813;

    // Hi-res frames get their own filter selection, like the win32 port's
    // second "Hi Res" box under Output Image Processing.
    bool hires_frame = (double_width || height > SNES_HEIGHT_EXTENDED);
    int filter = hires_frame ? controller->software_filter_hires
                             : controller->software_filter;

    // "Blend Hi-Res Images": average each pixel of a 512-wide frame with its
    // left neighbour, keeping the width, so games that alternate columns for
    // a transparency effect blend them (win32's BlendHiRes). Frames the game
    // drew in low-res and merged frames are left alone, as is a filter that
    // consumes the hi-res columns itself.
    if (!Settings.Paused && controller->blend_hires && native_hires && double_width &&
        !S9xSoftwareFilterBlendsHires(filter))
        S9xBlendHires(screen_view, GFX.Pitch, width, height);

    static std::vector<uint16_t> filter_buffer;
    s_game_frame = Display(screen_view, width, height, GFX.Pitch, filter, frame_rate, filter_buffer);
    return true;
}

bool8 S9xContinueUpdate(int width, int height)
{
    return S9xDeinitUpdate(width, height);
}

int Snes9xController::fastForwardSpeed() const
{
    const bool gb = Settings.SuperGameBoy || Settings.SGB_BIOSModeActive;
    return gb ? fast_forward_speed_gb : fast_forward_speed;
}

// Waits out the rest of this frame at `rate` frames a second. A late one (a slow
// present) is made up on the next, unless it is over half a second behind.
static void PaceFrame(double rate)
{
    static Throttle pace;
    pace.set_frame_rate(rate);
    const double late = pace.get_late_frames();
    if (late >= 1.0 && late < rate / 2)
        pace.advance();
    else
        pace.wait_for_frame_and_rebase_time();
}

void S9xSyncSpeed()
{
    if (S9xAcidSgbChild)
        return; // runs flat out; nothing is shown

    // Frames emulated since the last call; a capped fast-forward draws only some.
    static uint32 last_frame;
    const uint32 frames = IPPU.TotalEmulatedFrames - last_frame;
    last_frame = IPPU.TotalEmulatedFrames;

    if (!S9xSpeedPaced())
    {
        IPPU.RenderThisFrame = true;
        return;
    }

    // In percent; 0 is an uncapped fast-forward.
    const bool turbo = Settings.TurboMode;
    const int speed = turbo ? Snes9xController::get()->fastForwardSpeed() : S9xSpeedPercent();

    // Draw about one frame per normal-speed frame period, as win32 does.
    uint32 skip = turbo ? Settings.TurboSkipFrames : UINT32_MAX;
    if (speed)
        skip = std::min<uint32>(skip, (speed + 99) / 100 - 1);

    IPPU.FrameSkip++;
    if ((IPPU.FrameSkip > skip) && !Settings.HighSpeedSeek)
    {
        IPPU.FrameSkip = 0;
        IPPU.SkippedFrames = 0;
        IPPU.RenderThisFrame = true;
    }
    else
    {
        IPPU.SkippedFrames++;
        IPPU.RenderThisFrame = false;
    }

    // The display and sound sync step aside at these speeds, so pace here. A
    // capped fast-forward goes by 100% speed, not the frame rate setting.
    if (speed && !Settings.NetPlay && !Settings.NetPlayServer)
    {
        const double rate = Settings.PAL ? 50.0 : 60.098813;
        PaceFrame(turbo ? rate * speed / 100.0 / (frames ? frames : 1)
                        : 1000000.0 / Settings.FrameTime);
    }
}

void S9xParsePortConfig(ConfigFile&, int)
{
}

std::string S9xGetDirectory(s9x_getdirtype dirtype)
{
    // An Acid Tests SGB child has no config, and the controller must not be built in it.
    if (S9xAcidSgbChild)
        return ".";
    std::string dirname;
    auto c = Snes9xController::get();

    switch (dirtype)
    {
    case HOME_DIR:
        dirname = c->config_folder;
        break;

    case SNAPSHOT_DIR:
        dirname = c->state_folder;
        break;

    case PATCH_DIR:
        dirname = c->patch_folder;
        break;

    case CHEAT_DIR:
        dirname = c->cheat_folder;
        break;

    case SRAM_DIR:
        dirname = c->sram_folder;
        break;

    case SCREENSHOT_DIR:
    case SPC_DIR:
        dirname = c->export_folder;
        break;

    case BIOS_DIR:
        dirname = c->bios_folder;
        break;

    case PROFILE_DIR:
        dirname = c->profile_folder;
        break;

    default:
        dirname = "";
    }

    /* Check if directory exists, make it and/or set correct permissions */
    if (dirtype != HOME_DIR && !dirname.empty())
    {
        fs::path path(dirname);

        if (!fs::exists(path))
        {
            fs::create_directories(path);
        }
        else if ((fs::status(path).permissions() & fs::perms::owner_write) == fs::perms::none)
        {
            fs::permissions(path, fs::perms::owner_write, fs::perm_options::add);
        }
    }

    /* Anything else, use ROM filename path */
    if (dirname.empty() && !Memory.ROMFilename.empty())
    {
        fs::path path(Memory.ROMFilename);

        path.remove_filename();

        if (!fs::is_directory(path))
            dirname = fs::current_path().string();
        else
            dirname = path.string();
    }

    return dirname;
}

void S9xInitInputDevices()
{
}

void S9xHandlePortCommand(s9xcommand_t, short, short)
{
}

bool S9xPollButton(unsigned int, bool *)
{
    return false;
}

/* Sound > Channels. The masks live in the shared audio waveform module so
 * the viewer's mute/solo overlay composes with them, as on win32. */
uint8_t S9xGetSoundChannelMask()
{
    return audiowave::spc_mask();
}

void S9xSetSoundChannelMask(uint8_t mask)
{
    audiowave::set_channel_mask(mask);
}

void S9xToggleSoundChannel(int c)
{
    audiowave::toggle_channel(c);
}

std::string S9xGetFilenameInc(std::string e, enum s9x_getdirtype dirtype)
{
    fs::path rom_filename(Memory.ROMFilename);

    fs::path filename_base(S9xGetDirectory(dirtype));
    filename_base /= rom_filename.filename();

    fs::path new_filename;

    if (e[0] != '.')
        e = "." + e;
    int i = 0;
    do
    {
        std::string new_extension = std::to_string(i);
        while (new_extension.length() < 3)
            new_extension = "0" + new_extension;
        new_extension += e;

        new_filename = filename_base;
        new_filename.replace_extension(new_extension);

        i++;
    } while (fs::exists(new_filename));

    return new_filename.string();
}

bool8 S9xInitUpdate()
{
    return true;
}

void S9xExtraUsage()
{
}

bool8 S9xOpenSoundDevice()
{
    return true;
}

bool S9xPollAxis(unsigned int axis, short *value)
{
    return true;
}

void S9xParseArg(char *argv[], int &index, int argc)
{
}

void S9xExit()
{
}

bool S9xPollPointer(unsigned int, short *, short *)
{
    return false;
}

void Snes9xController::SamplesAvailable()
{
    static std::vector<int16_t> data;
    // An AVI takes every sample, whether or not a sound device is there to
    // play it.
    if (sound_output_function || S9xAVIRecording())
    {
        // SGB BIOS mode fires this ~per scanline with only a few GB samples;
        // writing those dribbles starves the driver into static. Like win32,
        // wait for a full ~8ms output block before draining.
        const int block_int16 = (Settings.SoundPlaybackRate / 1000) * 8 * 2;
        if (Settings.SGB_BIOSModeActive && S9xSGBBIOSGBIsReleased() &&
            S9xGetSampleCount() < block_int16)
            return;

        int samples = S9xGetSampleCount();
        if (data.size() < samples)
            data.resize(samples);
        // SGB BIOS mode: the host output is paced by the GB sample count, which
        // runs a few percent off the SPC's native rate. Drive the SPC production
        // rate (PI controller) to hold its resampler buffer matched to that
        // cadence -- otherwise it overflows (noise) and the under-drain pitches
        // it down (bass). Reset the trim outside BIOS mode so a SNES game loaded
        // afterward isn't left with the SGB rate scaling.
        if (Settings.SGB_BIOSModeActive && S9xSGBBIOSGBIsReleased())
            S9xSpcSyncToConsumption();
        else
            S9xSpcSyncReset();

        S9xMixSamples((uint8_t *)data.data(), samples);
        S9xMixSpcOverGB(data.data(), samples);
        S9xAVIAddSamples(data.data(), samples);
        if (sound_output_function)
            sound_output_function(data.data(), samples);
    }
    else
    {
        S9xClearSamples();
    }
}

void Snes9xController::clearSoundBuffer()
{
    S9xClearSamples();
}

void S9xMessage(int message_class, int type, const char *message)
{
    // An Acid Tests SGB child has no window, and stdout is its parent's pipe.
    if (S9xAcidSgbChild)
        return;
    if (type == S9X_ROM_INFO)
        S9xSetInfoString(Memory.GetMultilineROMInfo().c_str());
    else if (type == S9X_BIOS_NOTICE)
        S9xSetInfoString(message);

    printf("%s\n", message);
}

const char *S9xStringInput(const char *prompt)
{
    return "";
}

bool8 S9xOpenSnapshotFile(const char *filename, bool8 read_only, STREAM *file)
{
    if (read_only)
    {
        if ((*file = OPEN_STREAM(filename, "rb")))
            return (true);
        else
            fprintf(stderr, "Failed to open file stream for reading.\n");
    }
    else
    {
        if ((*file = OPEN_STREAM(filename, "wb")))
        {
            return (true);
        }
        else
        {
            fprintf(stderr, "Couldn't open stream with zlib.\n");
        }
    }

    fprintf(stderr, "Couldn't open snapshot file:\n%s\n", filename);

    return false;
}

void S9xCloseSnapshotFile(STREAM file)
{
    CLOSE_STREAM(file);
}

void S9xAutoSaveSRAM()
{
    if (S9xAcidSgbChild)
        return; // never write beside a test ROM
    Memory.SaveSRAM(S9xGetFilename(".srm", SRAM_DIR).c_str());
    S9xSaveCheatFile(S9xGetFilename(".cht", CHEAT_DIR));
}

bool Snes9xController::acceptsCommand(const char *command)
{
    auto cmd = S9xGetCommandT(command);
    return !(cmd.type == S9xNoMapping || cmd.type == S9xBadMapping);
}

/* The joypad buttons that also drive the device in the neighbouring port,
 * as win32's S9xPollButton() lets them: pad 1 works the mouse or Justifier
 * that replaces it, pad 2 fires the gun or second mouse in port 2. In
 * Dual Justifiers mode pad 2's D-pad also steers the second gun's pseudo
 * pointer (pseudo pointer 1 = PseudoPointerBase, mapped in updateBindings). */
struct DeviceButton
{
    int configuration;
    int player;
    const char *button;
    const char *command;
};

static const DeviceButton device_buttons[] = {
    { EmuConfig::eMouse, 0, "A", "Mouse1 L" },
    { EmuConfig::eMouse, 0, "L", "Mouse1 L" },
    { EmuConfig::eMouse, 0, "B", "Mouse1 R" },
    { EmuConfig::eMouse, 0, "R", "Mouse1 R" },

    { EmuConfig::eMouseSwapped, 1, "A", "Mouse2 L" },
    { EmuConfig::eMouseSwapped, 1, "L", "Mouse2 L" },
    { EmuConfig::eMouseSwapped, 1, "B", "Mouse2 R" },
    { EmuConfig::eMouseSwapped, 1, "R", "Mouse2 R" },

    { EmuConfig::eSuperScope, 1, "A", "Superscope Fire" },
    { EmuConfig::eSuperScope, 1, "L", "Superscope Fire" },
    { EmuConfig::eSuperScope, 1, "B", "Superscope Cursor" },
    { EmuConfig::eSuperScope, 1, "R", "Superscope Cursor" },
    { EmuConfig::eSuperScope, 1, "Y", "Superscope ToggleTurbo" },
    { EmuConfig::eSuperScope, 1, "Start", "Superscope Pause" },
    { EmuConfig::eSuperScope, 1, "Select", "Superscope Pause" },
    { EmuConfig::eSuperScope, 1, "X", "Superscope AimOffscreen" },

    { EmuConfig::eJustifier, 0, "A", "Justifier1 Trigger" },
    { EmuConfig::eJustifier, 0, "L", "Justifier1 Trigger" },
    { EmuConfig::eJustifier, 0, "B", "Justifier1 Start" },
    { EmuConfig::eJustifier, 0, "R", "Justifier1 Start" },
    { EmuConfig::eJustifier, 0, "X", "Justifier1 AimOffscreen" },
    { EmuConfig::eJustifier, 0, "Start", "Justifier1 AimOffscreen" },

    { EmuConfig::eDualJustifiers, 0, "A", "Justifier1 Trigger" },
    { EmuConfig::eDualJustifiers, 0, "L", "Justifier1 Trigger" },
    { EmuConfig::eDualJustifiers, 0, "B", "Justifier1 Start" },
    { EmuConfig::eDualJustifiers, 0, "R", "Justifier1 Start" },
    { EmuConfig::eDualJustifiers, 0, "X", "Justifier1 AimOffscreen" },
    { EmuConfig::eDualJustifiers, 0, "Start", "Justifier1 AimOffscreen" },
    { EmuConfig::eDualJustifiers, 1, "A", "Justifier2 Trigger" },
    { EmuConfig::eDualJustifiers, 1, "L", "Justifier2 Trigger" },
    { EmuConfig::eDualJustifiers, 1, "B", "Justifier2 Start" },
    { EmuConfig::eDualJustifiers, 1, "R", "Justifier2 Start" },
    { EmuConfig::eDualJustifiers, 1, "X", "Justifier2 AimOffscreen" },
    { EmuConfig::eDualJustifiers, 1, "Start", "Justifier2 AimOffscreen" },
    { EmuConfig::eDualJustifiers, 1, "Up", "ButtonToPointer 1u Med" },
    { EmuConfig::eDualJustifiers, 1, "Down", "ButtonToPointer 1d Med" },
    { EmuConfig::eDualJustifiers, 1, "Left", "ButtonToPointer 1l Med" },
    { EmuConfig::eDualJustifiers, 1, "Right", "ButtonToPointer 1r Med" },

    { EmuConfig::eMacsRifle, 1, "A", "MacsRifle Trigger" },
    { EmuConfig::eMacsRifle, 1, "L", "MacsRifle Trigger" },
};

static s9xcommand_t joypadCommand(int port_configuration, int player, const char *button)
{
    std::string name = "Joypad" + std::to_string(player + 1) + " " + button;
    bool multi = false;

    for (auto &d : device_buttons)
    {
        if (d.configuration != port_configuration || d.player != player || strcmp(d.button, button))
            continue;
        name += std::string(",") + d.command;
        multi = true;
    }

    if (multi)
        name = "{" + name + "}";

    return S9xGetCommandT(name.c_str());
}

void Snes9xController::updateBindings(const EmuConfig *const config)
{
    const char *snes9x_names[] = {
        "Up",
        "Down",
        "Left",
        "Right",
        "A",
        "B",
        "X",
        "Y",
        "L",
        "R",
        "Start",
        "Select",
        "Turbo A",
        "Turbo B",
        "Turbo X",
        "Turbo Y",
        "Turbo L",
        "Turbo R",
    };

    S9xUnmapAllControls();

    // Mirrors win32's ChangeInputDevice(): raise only the master flag of the
    // selected device, and seat the devices where they sit on real hardware
    // (a mouse or pad in port 1, a gun or multitap in port 2). Pad N is
    // driven by the "SNES Controller N" bindings.
    Settings.MouseMaster = false;
    Settings.JustifierMaster = false;
    Settings.SuperScopeMaster = false;
    Settings.MultiPlayer5Master = false;
    Settings.MacsRifleMaster = false;

    switch (config->port_configuration)
    {
    case EmuConfig::eMouse:
        Settings.MouseMaster = true;
        S9xSetController(0, CTL_MOUSE, 0, 0, 0, 0);
        S9xSetController(1, CTL_JOYPAD, 1, 0, 0, 0);
        break;
    case EmuConfig::eMouseSwapped:
        Settings.MouseMaster = true;
        S9xSetController(0, CTL_JOYPAD, 0, 0, 0, 0);
        S9xSetController(1, CTL_MOUSE, 1, 0, 0, 0);
        break;
    case EmuConfig::eSuperScope:
        Settings.SuperScopeMaster = true;
        S9xSetController(0, CTL_JOYPAD, 0, 0, 0, 0);
        S9xSetController(1, CTL_SUPERSCOPE, 0, 0, 0, 0);
        break;
    case EmuConfig::eMultitap5:
        Settings.MultiPlayer5Master = true;
        S9xSetController(0, CTL_JOYPAD, 0, 0, 0, 0);
        S9xSetController(1, CTL_MP5, 1, 2, 3, 4);
        break;
    case EmuConfig::eMultitap8:
        Settings.MultiPlayer5Master = true;
        S9xSetController(0, CTL_MP5, 0, 1, 2, 3);
        S9xSetController(1, CTL_MP5, 4, 5, 6, 7);
        break;
    case EmuConfig::eJustifier:
        Settings.JustifierMaster = true;
        S9xSetController(0, CTL_JOYPAD, 0, 0, 0, 0);
        S9xSetController(1, CTL_JUSTIFIER, 0, 0, 0, 0);
        break;
    case EmuConfig::eDualJustifiers:
        Settings.JustifierMaster = true;
        S9xSetController(0, CTL_JOYPAD, 0, 0, 0, 0);
        S9xSetController(1, CTL_JUSTIFIER, 1, 0, 0, 0);
        break;
    case EmuConfig::eMacsRifle:
        Settings.MacsRifleMaster = true;
        S9xSetController(0, CTL_JOYPAD, 0, 0, 0, 0);
        S9xSetController(1, CTL_MACSRIFLE, 0, 0, 0, 0);
        break;
    case EmuConfig::ePachinko:
        S9xSetController(0, CTL_JOYPAD, 0, 0, 0, 0);
        S9xSetController(1, CTL_PACHINKO, 0, 0, 0, 0);
        break;
    case EmuConfig::eJoypads:
    default:
        S9xSetController(0, CTL_JOYPAD, 0, 0, 0, 0);
        S9xSetController(1, CTL_JOYPAD, 1, 0, 0, 0);
        break;
    }

    setSuperScopeCrosshairVisible(config->superscope_crosshair_visible);
    clamp_pointer = EmuConfig::portConfigurationUsesGun(config->port_configuration);

    for (int controller_number = 0; controller_number < EmuConfig::num_controllers; controller_number++)
    {
        auto &controller = config->binding.controller[controller_number];
        for (int i = 0; i < EmuConfig::num_controller_bindings; i++)
        {
            for (int b = 0; b < EmuConfig::allowed_bindings; b++)
            {
                auto binding = controller.buttons[i * EmuConfig::allowed_bindings + b];
                if (binding.hash() == 0)
                    continue;

                auto cmd = joypadCommand(config->port_configuration, controller_number, snes9x_names[i]);
                S9xMapButton(binding.hash(), cmd, false);
            }
        }
    }

    // The Sunsoft Pachinko's own keys, live only while it is plugged in
    if (config->port_configuration == EmuConfig::ePachinko)
    {
        const char *pachinko_commands[] = { "Pachinko Stronger", "Pachinko Weaker", "Pachinko Stop" };
        for (int i = 0; i < EmuConfig::num_pachinko_bindings; i++)
            for (int b = 0; b < EmuConfig::allowed_bindings; b++)
            {
                auto binding = config->binding.pachinko.buttons[i * EmuConfig::allowed_bindings + b];
                if (binding.hash() != 0)
                    S9xMapButton(binding.hash(), S9xGetCommandT(pachinko_commands[i]), false);
            }
    }

    for (auto &additional : config->additional_controllers)
    {
        const char *additional_names[] =
        {
            "Up",
            "Down",
            "Left",
            "Right",
            "A",
            "B",
            "X",
            "Y",
            "L",
            "R",
            "Start",
            "Select",
            "Up",
            "Down",
            "Left",
            "Right",
        };

        for (int i = 0; i < std::size(additional_names); i++)
        {
            auto binding = additional.buttons[i];
            if (binding.hash() == 0)
                continue;
            auto cmd = joypadCommand(config->port_configuration, 0, additional_names[i]);
            S9xMapButton(binding.hash(), cmd, false);
        }
    }

    for (int i = 0; i < EmuConfig::num_shortcuts; i++)
    {
        auto command = S9xGetCommandT(EmuConfig::getShortcutNames()[i]);
        if (command.type == S9xNoMapping)
            continue;

        for (int b = 0; b < 4; b++)
        {
            auto binding = config->binding.shortcuts[i * 4 + b];
            if (binding.type != 0)
                S9xMapButton(binding.hash(), command, false);
        }
    }

    // The host pointer aims every device that can sit in a port, whichever
    // one is plugged in. The second Justifier is the exception: as on win32
    // it is steered from pad 2's D-pad through a pseudo pointer (see
    // joypadCommand), so it must not also be claimed by the mouse.
    auto cmd = S9xGetCommandT("Pointer Mouse1+Mouse2+Superscope+Justifier1+MacsRifle");
    S9xMapPointer(EmuBinding::MOUSE_POINTER, cmd, false);
    mouse_x = mouse_y = 0;
    S9xReportPointer(EmuBinding::MOUSE_POINTER, mouse_x, mouse_y);

    cmd = S9xGetCommandT("Pointer Justifier2");
    S9xMapPointer(PseudoPointerBase, cmd, false);

    cmd = S9xGetCommandT("{Mouse1 L,Mouse2 L,Superscope Fire,Justifier1 Trigger,MacsRifle Trigger}");
    S9xMapButton(EmuBinding::MOUSE_BUTTON1, cmd, false);

    cmd = S9xGetCommandT("{Justifier1 AimOffscreen Trigger,Superscope AimOffscreen}");
    S9xMapButton(EmuBinding::MOUSE_BUTTON3, cmd, false);

    cmd = S9xGetCommandT("{Mouse1 R,Mouse2 R,Superscope Cursor,Justifier1 Start}");
    S9xMapButton(EmuBinding::MOUSE_BUTTON2, cmd, false);

}

void Snes9xController::setSuperScopeCrosshairVisible(bool visible)
{
    if (visible)
        S9xSetControllerCrosshair(X_SUPERSCOPE, 2, "White", "Black");
    else
        S9xSetControllerCrosshair(X_SUPERSCOPE, 0, "Trans", "Trans");
}

void Snes9xController::reportBinding(EmuBinding b, bool active)
{
    S9xReportButton(b.hash(), active);
}

void Snes9xController::reportMouseButton(int button, bool pressed)
{
    S9xReportButton(EmuBinding::MOUSE_POINTER + button, pressed);
}

void Snes9xController::reportPointer(int x, int y)
{
    mouse_x += x;
    mouse_y += y;
    if (clamp_pointer)
    {
        // A light gun can only point at the screen, so keep a grabbed
        // pointer from wandering off into the void.
        mouse_x = std::clamp<int16_t>(mouse_x, 0, 256);
        mouse_y = std::clamp<int16_t>(mouse_y, 0, 239);
    }
    S9xReportPointer(EmuBinding::MOUSE_POINTER, mouse_x, mouse_y);
}

void Snes9xController::reportPointerAbsolute(int x, int y)
{
    mouse_x = x;
    mouse_y = y;
    S9xReportPointer(EmuBinding::MOUSE_POINTER, mouse_x, mouse_y);
}

static fs::path save_slot_path(int slot)
{
    std::string extension = std::to_string(slot);
    while (extension.length() < 3)
        extension = "0" + extension;
    fs::path path(S9xGetDirectory(SNAPSHOT_DIR));
    path /= fs::path(Memory.ROMFilename).filename();
    path.replace_extension(extension);
    return path;
}

void Snes9xController::loadUndoState()
{
    S9xUnfreezeGame(S9xGetFilename(".undo", SNAPSHOT_DIR).c_str());
}

std::string Snes9xController::getStateFolder()
{
    return S9xGetDirectory(SNAPSHOT_DIR);
}

std::string Snes9xController::getStateFilename(int slot)
{
    return save_slot_path(slot).string();
}

bool Snes9xController::slotUsed(int slot)
{
    return fs::exists(save_slot_path(slot));
}

bool Snes9xController::loadState(int slot)
{
    return loadState(save_slot_path(slot).string());
}

bool Snes9xController::loadState(const std::string &filename)
{
    if (!active)
        return false;

    S9xFreezeGame(S9xGetFilename(".undo", SNAPSHOT_DIR).c_str());

    if (S9xUnfreezeGame(filename.c_str()))
    {
        auto info_string = filename + " loaded";
        S9xSetInfoString(info_string.c_str());
        return true;
    }
    else
    {
        fprintf(stderr, "Failed to load state file: %s\n", filename.c_str());
        return false;
    }
}

bool Snes9xController::saveState(const std::string &filename)
{
    if (!active)
        return false;

    if (S9xFreezeGame(filename.c_str()))
    {
        auto info_string = filename + " saved";
        S9xSetInfoString(info_string.c_str());
        return true;
    }
    else
    {
        fprintf(stderr, "Couldn't save state file: %s\n", filename.c_str());
        return false;
    }
}

void Snes9xController::mute(bool muted)
{
    Settings.Mute = muted;
}

bool Snes9xController::isAbnormalSpeed()
{
    return (Settings.TurboMode || rewinding);
}

/* As on win32's Emulation->Reset: a movie being recorded gets the reset as
 * an input event, and a movie being played back ends. */
static void movieResetHook()
{
    S9xMovieUpdateOnReset();
    if (S9xMoviePlaying())
        S9xMovieStop(true);
}

void Snes9xController::reset()
{
    movieResetHook();
    S9xReset();
    // Only a power-cycle the user asked for: S9xReset also runs inside every
    // non-fast state load, soft reset included.
    S9xAnnounceGBBios();
}

void Snes9xController::softReset()
{
    movieResetHook();
    S9xSoftReset();
}

bool Snes9xController::saveState(int slot)
{
    return saveState(save_slot_path(slot).string());
}

// File->Save Other: the dialog-less exports from the win32 File menu.
void Snes9xController::saveSPC()
{
    if (!active)
        return;

    // Same as the SaveSPC hotkey: the DSP writes the numbered .spc file into
    // the export folder on the next key-on, so the dump starts cleanly.
    S9xDumpSPCSnapshot();
    S9xSetInfoString("Saving SPC data");
}

void Snes9xController::takeScreenshot(bool paused)
{
    if (!active)
        return;

    // The next rendered frame writes the file (S9xEndScreenRefresh), which for
    // a paused game would only happen on resume: capture it right away.
    Settings.TakeScreenshot = true;
    if (paused)
        S9xDoScreenshot(IPPU.RenderedScreenWidth, IPPU.RenderedScreenHeight);
}

bool Snes9xController::saveSRAM()
{
    if (!active)
        return false;

    auto filename = S9xGetFilename(".srm", SRAM_DIR);
    if (Memory.SaveSRAM(filename.c_str()))
    {
        auto info_string = filename + " saved";
        S9xSetInfoString(info_string.c_str());
        return true;
    }

    fprintf(stderr, "Couldn't save S-RAM file: %s\n", filename.c_str());
    S9xSetInfoString("Couldn't save S-RAM file");
    return false;
}

bool Snes9xController::saveMemoryPack()
{
    if (!active)
        return false;

    // Numbered like win32 so repeated dumps never overwrite each other.
    auto filename = S9xGetFilenameInc(".bs", SRAM_DIR);
    if (Memory.SaveMPAK(filename.c_str()))
    {
        auto info_string = filename + " saved";
        S9xSetInfoString(info_string.c_str());
        return true;
    }

    fprintf(stderr, "Couldn't save Memory Pack file: %s\n", filename.c_str());
    S9xSetInfoString("Couldn't save Memory Pack file");
    return false;
}

bool Snes9xController::hasMemoryPack()
{
    // Only BS-X and Sufami-style multicarts carry a memory pack; this is the
    // same test CMemory::SaveMPAK makes before it agrees to write one.
    return active && (Settings.BS || (Multi.cartSizeB && Multi.cartType == 3));
}

int Snes9xController::openMovie(const std::string &filename, bool read_only)
{
    if (!active)
        return FILE_NOT_FOUND;
    if (S9xMovieActive())
        S9xMovieStop(true);
    return S9xMovieOpen(filename.c_str(), read_only);
}

int Snes9xController::createMovie(const std::string &filename, uint8_t controllers_mask,
                                  bool from_reset, bool clear_sram, const std::wstring &metadata)
{
    if (!active)
        return FILE_NOT_FOUND;
    if (S9xMovieActive())
        S9xMovieStop(true);

    if (from_reset && clear_sram)
    {
        // A movie from reset with clean SRAM: drop the battery save on disk
        // and reload, which leaves the SRAM zeroed. Same as win32.
        std::error_code ec;
        fs::remove(S9xGetFilename(".srm", SRAM_DIR), ec);
        fs::remove(S9xGetFilename(".srm", ROMFILENAME_DIR), ec);
        Memory.LoadSRAM(S9xGetFilename(".srm", SRAM_DIR).c_str());
    }

    // win32 pads the author text to 32 characters; keep the files identical.
    std::wstring padded = metadata;
    while (padded.size() < 32)
        padded += L' ';
    if (padded.size() > MOVIE_MAX_METADATA)
        padded.resize(MOVIE_MAX_METADATA);

    return S9xMovieCreate(filename.c_str(), controllers_mask,
                          from_reset ? MOVIE_OPT_FROM_RESET : MOVIE_OPT_FROM_SNAPSHOT,
                          padded.c_str(), (int)padded.size());
}

void Snes9xController::stopMovie()
{
    if (S9xMovieActive())
        S9xMovieStop(false);
}

bool Snes9xController::movieActive()
{
    return active && S9xMovieActive();
}

bool Snes9xController::saveAndCheckSRAM()
{
    if (!active)
        return false;
    auto filename = S9xGetFilename(".srm", SRAM_DIR);
    Memory.SaveSRAM(filename.c_str());
    std::error_code ec;
    return fs::exists(filename, ec) &&
           (fs::status(filename, ec).permissions() & fs::perms::owner_write) != fs::perms::none;
}

bool Snes9xController::startAVIRecording(const std::string &filename, bool hires, bool include_audio, std::string &error)
{
    if (!active)
    {
        error = "No game is running.";
        return false;
    }
    S9xAVIOptions options;
    options.hires = hires;
    options.overscan = Settings.ShowOverscan;
    options.include_audio = include_audio;
    return S9xAVIStart(filename, options, &error);
}

void Snes9xController::stopAVIRecording()
{
    S9xAVIStop();
}

bool Snes9xController::aviRecording()
{
    return S9xAVIRecording();
}

void Snes9xController::setMessage(const std::string &message)
{
    S9xSetInfoString(message.c_str());
}

std::vector<std::tuple<bool, std::string, std::string>> Snes9xController::getCheatList()
{
    std::vector<std::tuple<bool, std::string, std::string>> cheat_list;

    cheat_list.reserve(Cheat.group.size());

    for (auto &c : Cheat.group)
        cheat_list.emplace_back(c.enabled, c.name, S9xCheatGroupToText(c));

    return std::move(cheat_list);
}

void Snes9xController::disableAllCheats()
{
    for (size_t i = 0; i < Cheat.group.size(); i++)
    {
        S9xDisableCheatGroup(i);
    }
}

void Snes9xController::enableCheat(int index)
{
    S9xEnableCheatGroup(index);
}

void Snes9xController::disableCheat(int index)
{
    S9xDisableCheatGroup(index);
}

bool Snes9xController::addCheat(const std::string &description,
                                const std::string &code)
{
    return S9xAddCheatGroup(description, code) >= 0;
}

void Snes9xController::deleteCheat(int index)
{
    S9xDeleteCheatGroup(index);
}

void Snes9xController::moveCheat(int from, int to)
{
    S9xMoveCheatGroup(from, to);
}

void Snes9xController::deleteAllCheats()
{
    S9xDeleteCheats();
}

int Snes9xController::tryImportCheats(const std::string &filename)
{
    return S9xImportCheatsFromDatabase(filename);
}

std::string Snes9xController::validateCheat(const std::string &code)
{
    return S9xCheatValidate(code);
}

int Snes9xController::modifyCheat(int index, const std::string &name,
                                  const std::string &code)
{
    return S9xModifyCheatGroup(index, name, code);
}

std::string Snes9xController::getContentFolder()
{
    return S9xGetDirectory(ROMFILENAME_DIR);
}