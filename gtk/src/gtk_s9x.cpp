/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include <climits>
#include <csignal>
#include <cctype>
#include <cstring>
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#define G_LOG_USE_STRUCTURED
#define G_LOG_DOMAIN GETTEXT_PACKAGE
// After the G_LOG_* defines above: glib-unix.h pulls in glib.h, which installs
// its own default G_LOG_DOMAIN if one isn't set yet.
#include <glib-unix.h>
#include "gtk_compat.h"
#include "gtk_config.h"
#include "gtk_s9x.h"
#include "gtk_control.h"
#include "gtk_sound.h"
#include "gtk_audio_waveform.h"
#include "gtk_barcodes.h"
#include "gtk_gb_printer.h"
#include "gtk_ppu_viewer.h"
#include "gtk_cheat.h"
#include "gtk_tool_windows.h"
#include "gtk_hex_editor.h"
#include "gtk_display.h"
#include "gtk_netplay.h"
#include "gtk_retroachievements.h"
#include "common/video/gb_camera_v4l2.hpp"
#include "retroachievements.h"
#include "statemanager.h"
#include "background_particles.h"
#include "snes9x.h"
#include "display.h"
#include "apu/apu.h"
#include "netplay.h"
#include "movie.h"
#include "common/recording/avi_recorder.hpp"
#include "controls.h"
#include "snapshot.h"
#include "gfx.h"
#include "memmap.h"
#include "ppu.h"
#include "fmt/format.h"
#include "gtk_lua_window.h"
#include "lua/lua_engine.h"
#include "memdomains.h"
#include "gtk_language.h"
#include "common/language_names.hpp"
#include "acidsgb.h"
#include "sgb/acid.h"
#include "sgb/sgb.h"
#include "common/emu_speed.hpp"

static void check_pointer_timer();
static void install_quit_signal_handlers();
static bool idle_func();
static bool screen_saver_check_func();

// Savestate scratch buffer for run-ahead. Sized per ROM (freeze size depends
// on which special chips the cart uses), so S9xROMLoaded clears it.
static std::vector<uint8> run_ahead_buffer;
static std::vector<std::string> lua_scripts; // -lua <script>, run once the game is up

Snes9xWindow *top_level = nullptr;
Snes9xConfig *gui_config = nullptr;
StateManager state_manager;
static gint64 frame_clock = -1;
static bool high_performance_idle_loop = true;
// The running game is always ready: below GTK's own idle work (printing's is DEFAULT_IDLE + 10), or that never runs.
static const int kEmulationPriority = Glib::PRIORITY_DEFAULT_IDLE + 20;

Background::Particles particles(Background::Particles::Snow);

// Hebrew, Arabic and Persian lay out right to left, from our own catalog's
// language (its header), so it holds where GTK's own catalog is missing (AppImage).
static void apply_text_direction()
{
    if (S9xLanguageIsRightToLeft(S9xCurrentLanguage().c_str()))
        Gtk::Widget::set_default_direction(Gtk::TEXT_DIR_RTL);
}

int main(int argc, char *argv[])
{
    // An Acid Tests SGB child: no window and no config, its frames go to the
    // parent over stdout. The file hooks still read the folders, so they get a blank config.
    if (argc > 1 && !strcmp(argv[1], AcidTests::kSgbChildFlag))
    {
        gui_config = new Snes9xConfig();
        return S9xAcidSgbChildMain(argc, argv);
    }

    auto app = Gtk::Application::create("com.snes9x.gtk", Gio::APPLICATION_NON_UNIQUE);

    std::locale::global(std::locale(""));
    S9xBindTranslations();

    install_quit_signal_handlers();

    Settings = {};

    gui_config = new Snes9xConfig();
    gui_config->sound_drivers = S9xGetSoundDriverNames();

    S9xInitInputDevices();

    gui_config->load_config_file();
    S9xApplyLanguage(gui_config->language);   // File > Language, before any widget is built
    apply_text_direction();

    char *rom_filename = S9xParseArgs(argv, argc);

    auto settings = Gtk::Settings::get_default();
    settings->set_property("gtk-menu-images", gui_config->enable_icons);
    settings->set_property("gtk-button-images", gui_config->enable_icons);

    if (!Memory.Init() || !S9xInitAPU())
        exit(3);

    top_level = new Snes9xWindow(gui_config);
#ifdef GDK_WINDOWING_X11
    if (!is_x11())
        XInitThreads();
#endif

    // Setting fullscreen before showing the window avoids some flicker.
    if ((gui_config->full_screen_on_open && rom_filename) || (gui_config->fullscreen))
        top_level->window->fullscreen();
    top_level->show();

    S9xInitDisplay(argc, argv);
    S9xSetBackdropStep(gui_config->backdrop_step, false);   // after S9xGraphicsInit cleared it

    S9xPortSoundInit();

    // Game Boy Camera webcam feed, started here when the config says so and
    // re-applied from the preferences dialog.
    S9xGBCameraRegister();
    S9xGBCameraApply();

    S9xApplyControllerOption();
    S9xReportControllers();
    top_level->update_controller_option_menu();

    gui_config->rebind_keys();
    top_level->update_accelerators();

#ifdef RETROACHIEVEMENTS_SUPPORT
    if (gui_config->ra_enabled)
    {
        RA_Gtk_RegisterCallbacks();
        RA_Init();
        RA_SetEnabled(true);
        RA_SetHardcoreEnabled(gui_config->ra_hardcore_mode);
        RA_AttemptLogin(gui_config->ra_username.c_str(), gui_config->ra_api_token.c_str());
    }
#endif

    Settings.Paused = true;
    S9xNoROMLoaded();
    S9xLuaInstallFrontend();
    // Last session's tools: the Lua editor now, the rest once a game is loaded.
    S9xToolWindowsInit();

    if (rom_filename)
    {
        if (S9xOpenROM(rom_filename) && gui_config->full_screen_on_open)
            top_level->window->unfullscreen();
    }

    if (!lua_scripts.empty())
        S9xLuaSetEcho(true);
    for (auto &script : lua_scripts)
        S9xRunLuaScriptFile(script);

    // Perform the complete fullscreen process, including mode sets, which
    // didn't happen in the earlier Gtk call.
    if (gui_config->fullscreen)
        top_level->enter_fullscreen_mode();

    if (rom_filename && *Settings.InitialSnapshotFilename)
        S9xUnfreezeGame(Settings.InitialSnapshotFilename);

    gui_config->joysticks.flush_events();

    Glib::signal_timeout().connect_once([]() { top_level->refresh(); }, 0);
    Glib::signal_timeout().connect(sigc::ptr_fun(screen_saver_check_func), 10000);
    Glib::signal_idle().connect(sigc::ptr_fun(idle_func), kEmulationPriority);
    app->run(*top_level->window.get());
    return 0;
}

int S9xOpenROM(const char *rom_filename)
{
    // A recording belongs to one game: the next one may have another frame
    // rate or screen size. (LoadROM itself ends any movie.)
    S9xAVIStop();

    // The Barcodes dialog shows the cards of the reader this load may replace.
    S9xCloseBarcodeDialog();

    if (gui_config->rom_loaded)
    {
        S9xAutoSaveSRAM();
#ifdef RETROACHIEVEMENTS_SUPPORT
        RA_OnCloseROM();
#endif
    }

    S9xNetplayDisconnect();

    uint32 flags = CPU.Flags;

    bool loaded = false;
    if (Settings.Multi)
        loaded = Memory.LoadMultiCart(Settings.CartAName, Settings.CartBName);
    else if (rom_filename)
        loaded = Memory.LoadROM(rom_filename);

    Settings.StopEmulation = !loaded;

    if (loaded)
    {
        Memory.LoadSRAM(S9xGetFilename(".srm", SRAM_DIR).c_str());
    }
    else
    {
        CPU.Flags = flags;
        Settings.Paused = true;

        S9xNoROMLoaded();
        top_level->refresh();

        return 1;
    }

    CPU.Flags = flags;

    if (state_manager.init(gui_config->rewind_buffer_size * 1024 * 1024))
    {
        S9xMessage(
            S9X_INFO,
            S9X_NO_INFO,
            fmt::format(fmt::runtime(_("Using rewind buffer of {0}\n")),
                Glib::format_size(
                    gui_config->rewind_buffer_size * 1024 * 1024,
                    Glib::FORMAT_SIZE_IEC_UNITS).c_str()).c_str());
    }

    S9xROMLoaded();

    return 0;
}

void S9xROMLoaded()
{
    gui_config->rom_loaded = true;
    run_ahead_buffer.clear();
    S9xAutoDetectControllerOption();
    top_level->configure_widgets();

#ifdef RETROACHIEVEMENTS_SUPPORT
    RA_OnLoadROM();
#endif

    S9xCheatsRefresh();
    S9xMemClearFreezes();   // the Hex Editor's frozen bytes were the last game's
    S9xHexEditorContentChanged();
    S9xToolWindowsOnContentChanged();

    if (gui_config->full_screen_on_open)
    {
        Settings.Paused = false;
        top_level->enter_fullscreen_mode();
    }

    S9xSoundStart();
}

void S9xNoROMLoaded()
{
#ifdef RETROACHIEVEMENTS_SUPPORT
    RA_OnCloseROM();
#endif
    S9xSoundStop();
    gui_config->rom_loaded = false;
    S9xDisplayRefresh();
    top_level->configure_widgets();
}

static void switch_to_low_performance_idle_loop()
{
    S9xSoundStop();

    gui_config->joysticks.flush_events();

    if (Settings.NetPlay && NetPlay.Connected)
    {
        S9xNPSendPause(true);
    }

    top_level->window->queue_draw();

    /* Move to a timer-based function to use less CPU */
    unsigned int timeout = 8;
    if (gui_config->splash_image == SPLASH_IMAGE_STARFIELD || gui_config->splash_image == SPLASH_IMAGE_SNOW)
        timeout = 2;

    Glib::signal_timeout().connect(sigc::ptr_fun(idle_func), timeout, Glib::PRIORITY_DEFAULT_IDLE);
    high_performance_idle_loop = false;
}

static void switch_to_high_performance_idle_loop()
{
    /* Clear joystick queues */
    gui_config->joysticks.flush_events();

    S9xSoundStart();

    if (Settings.NetPlay && NetPlay.Connected)
    {
        S9xNPSendPause(false);
    }

    /* Resume high-performance callback */
    Glib::signal_idle().connect(sigc::ptr_fun(idle_func), kEmulationPriority);
    high_performance_idle_loop = true;
}

static void RunAnimatedBackgrounds()
{
    if (gui_config->rom_loaded || gui_config->splash_image < SPLASH_IMAGE_STARFIELD)
        return;

    if (gui_config->splash_image == SPLASH_IMAGE_STARFIELD)
        particles.setmode(Background::Particles::Stars);
    else
        particles.setmode(Background::Particles::Snow);

    static gint64 time = 0, last_time = 0;
    time = g_get_monotonic_time();
    if (time - last_time > 16666)
    {
        last_time = time;

        auto reduce_input_lag = gui_config->reduce_input_lag;
        gui_config->reduce_input_lag = false;
        auto throttle = Settings.SkipFrames;
        Settings.SkipFrames = THROTTLE_NONE;

        particles.advance();
        particles.copyto(GFX.Screen, GFX.Pitch);
        S9xDeinitUpdate(256, 224);

        Settings.SkipFrames = throttle;
        gui_config->reduce_input_lag = reduce_input_lag;
    }
}

static void pause_loop()
{
    RunAnimatedBackgrounds();
    // Scripts keep running while paused (emu.yield, event.on_idle).
    S9xLuaIdle();
}

static void game_loop()
{
    if (!S9xDisplayDriverIsReady())
    {
        usleep(100);
        return;
    }

    if (!S9xNetplayPush())
    {
        S9xTiltFrame();   // the held tilt keys and the analog tilt, for the frames below

        if (Settings.Rewinding)
        {
            uint16 joypads[8];
            for (int i = 0; i < 8; i++)
                joypads[i] = MovieGetJoypad(i);

            Settings.Rewinding = state_manager.pop();

            for (int i = 0; i < 8; i++)
                MovieSetJoypad(i, joypads[i]);
        }
        else if (IPPU.TotalEmulatedFrames % gui_config->rewind_granularity == 0)
            state_manager.push();

        if ((Settings.TurboMode || Settings.Rewinding) && gui_config->mute_sound_turbo)
            Settings.Mute |= 0x80;
        else
            Settings.Mute &= ~0x80;

        // Never run ahead during netplay — the frame exchange assumes one
        // emulated frame per iteration, and hidden frames would desync us.
        if (Settings.RunAhead > 0 && !Settings.Rewinding && !Settings.TurboMode &&
            !Settings.NetPlay && !Settings.NetPlayServer)
        {
            // Run-ahead: commit 1 hidden frame, save state, run N-1 more hidden
            // frames to "look into the future", then run the displayed frame as
            // a preview, and finally restore to the committed state. The
            // displayed frame shows what the game will look like N frames in
            // the future given the current input, reducing apparent input
            // latency by N frames.
            int num_ahead_frames = Settings.RunAhead;
            if (num_ahead_frames > 4)
                num_ahead_frames = 4;

            // Minimize per-frame overhead:
            // - drop the ~500KB screenshot from the state
            // - enable fast path (skips screen memset + memory zeroing on load)
            // - detach the sample-available callback during hidden frames so
            //   their audio never reaches the OS buffer; otherwise we push
            //   multiple frames of audio per iteration and the buffer fills
            //   faster than it drains
            bool8 saved_screenshots = Settings.SnapshotScreenshots;
            bool8 saved_fast = Settings.FastSavestates;
            Settings.SnapshotScreenshots = false;
            Settings.FastSavestates = true;

            // S9xFreezeSize() is expensive (it does a full dry-run
            // serialization), so cache the buffer until the next ROM load.
            if (run_ahead_buffer.empty())
                run_ahead_buffer.resize(S9xFreezeSize());

            // Suppress audio output for the hidden frames
            S9xSetSamplesAvailableCallback(nullptr, nullptr);

            // Snapshot the resampler so we can undo the hidden frames' effect
            // on it (preserves filter continuity across iterations)
            S9xRunAheadSaveAudio();

            Settings.InRunAhead = true;

            // First hidden frame: the "commit" frame — its state gets saved
            // and becomes the starting point of the next iteration
            IPPU.RenderThisFrame = false;
            S9xMainLoop();

            // Save state at end of the committed frame
            S9xFreezeGameMem(run_ahead_buffer.data(), run_ahead_buffer.size());

            // Additional hidden frames (peek further into the future)
            for (int i = 1; i < num_ahead_frames; i++)
            {
                IPPU.RenderThisFrame = false;
                S9xMainLoop();
            }

            Settings.InRunAhead = false;

            // Restore resampler state so the displayed frame's output flows
            // on directly from the previous displayed frame's output
            S9xRunAheadLoadAudio();

            // Re-enable audio output for the displayed frame
            S9xSetSamplesAvailableCallback(S9xSamplesAvailable, nullptr);

            // Displayed "preview" frame: renders and throttles normally
            IPPU.RenderThisFrame = true;
            S9xMainLoop();

            // Restore to end-of-committed-frame so the next iteration starts
            // from there
            S9xUnfreezeGameMem(run_ahead_buffer.data(), run_ahead_buffer.size());

            Settings.SnapshotScreenshots = saved_screenshots;
            Settings.FastSavestates = saved_fast;
        }
        else
        {
            S9xMainLoop();
        }

        S9xMemApplyFreezes();   // the Hex Editor's frozen bytes, once a frame

        S9xAVIEndFrame();
        S9xUpdateRumble();

#ifdef RETROACHIEVEMENTS_SUPPORT
        // Suspend achievement processing during netplay so remote players'
        // inputs can't earn unlocks on this account.
        RA_SetNetplayActive(Settings.NetPlay || Settings.NetPlayServer);
        RA_DoFrame();
#endif

        S9xNetplayPop();
    }
}

static bool idle_func()
{
    // A Lua script stopped in the debugger holds the emulator until it goes on.
    if (S9xLuaDebugStoppedScript())
    {
        g_usleep(5000);
        return true;
    }

    check_pointer_timer();
    S9xProcessEvents(true);
    // Netplay's server thread hands its work on the SNES to here, paused or not.
    S9xNPRunEmulationJobs();

    if (Settings.Paused)
    {
        pause_loop();

        if (high_performance_idle_loop)
        {
            switch_to_low_performance_idle_loop();
            return false;
        }
    }

    if (!Settings.Paused)
    {
        game_loop();

        if (!high_performance_idle_loop)
        {
            switch_to_high_performance_idle_loop();
            return false;
        }
    }

    return true;
}

static bool screen_saver_check_func()
{
    if (!Settings.Paused &&
        (gui_config->screensaver_needs_reset ||
         gui_config->prevent_screensaver))
        top_level->reset_screensaver();

    return true;
}
/* Snes9x core hooks */
void S9xMessage(int type, int number, const char *message)
{
    // An Acid Tests SGB child has no window, and stdout is its parent's pipe.
    if (S9xAcidSgbChild)
        return;

    switch (number)
    {
        case S9X_MOVIE_INFO:
        {
            S9xSetInfoString(message);
            break;
        }
        case S9X_ROM_INFO:
        {
            S9xSetInfoString(Memory.GetMultilineROMInfo().c_str());
            break;
        }
        case S9X_BIOS_NOTICE:
        {
            S9xSetInfoString(message);
            g_message("%s", message);
            break;
        }
        default:
        {
            switch (type)
            {
                case S9X_TRACE:
                case S9X_DEBUG:
                {
                    g_debug("%s", message);
                    break;
                }
                case S9X_WARNING:
                {
                    g_warning("%s", message);
                    break;
                }
                case S9X_INFO:
                {
                    g_info("%s", message);
                    g_message("%s", message);
                    break;
                }
                case S9X_ERROR:
                {
                    // GLib’s g_critical() does not terminate the process
                    g_critical("%s", message);
                    break;
                }
                case S9X_FATAL_ERROR:
                {
                    // GLib’s g_error() terminates the process
                    g_error("%s", message);
                    break;
                }
                default:
                {
                    g_message("%s", message);
                }
            }
        }
    }
}

/* Varies from ParseArgs because this one is for the OS port to handle */
void S9xParseArg(char **argv, int &i, int argc)
{
    if (!strcasecmp(argv[i], "-lua") || !strcasecmp(argv[i], "--lua"))
    {
        if (i + 1 < argc)
            lua_scripts.push_back(argv[++i]);
    }
    else if (!strcasecmp(argv[i], "-filter"))
    {
        std::string filter_names[] =
        {
            "none",
            "supereagle",
            "2xsai",
            "super2xsai",
            "epx",
            "epx_smooth",
            "ntsc",
            "scanlines",
            "simple2x",
            "simple3x",
            "simple4x",
            "hq2x",
            "hq3x",
            "hq4x",
            "2xbrz",
            "3xbrz",
            "4xbrz"
        };

        if ((++i) < argc)
        {
            for (int f = 0; f < NUM_FILTERS; f++)
                if (filter_names[f] == argv[i])
                    gui_config->scale_method = f;
        }
    }
    else if (!strcasecmp(argv[i], "-mutesound"))
    {
        gui_config->mute_sound = true;
    }
}

// The fast-forward cap for the loaded system, in percent of normal speed; 0 = unlimited.
static int fast_forward_speed()
{
    const bool gb = Settings.SuperGameBoy || Settings.SGB_BIOSModeActive;
    return gb ? gui_config->fast_forward_speed_gb : gui_config->fast_forward_speed;
}

void S9xSyncSpeed()
{
    if (S9xAcidSgbChild)
        return;   // runs flat out; nothing is shown

    if (S9xNetplaySyncSpeed())
        return;

    gint64 now = g_get_monotonic_time();

    if (Settings.HighSpeedSeek > 0)
    {
        Settings.HighSpeedSeek--;
        IPPU.RenderThisFrame = false;
        IPPU.SkippedFrames = 0;
        frame_clock = now;

        return;
    }

    if (S9xSpeedPaced())
    {
        // In percent; 0 is an uncapped fast-forward.
        const bool turbo = Settings.TurboMode;
        const int speed = turbo ? fast_forward_speed() : S9xSpeedPercent();
        // Draw about one frame per normal-speed frame period, as win32.
        int every = turbo ? (int)Settings.TurboSkipFrames : INT_MAX;
        if (speed && every > (speed + 99) / 100)
            every = (speed + 99) / 100;

        IPPU.FrameSkip++;
        if ((IPPU.FrameSkip >= every) && !Settings.HighSpeedSeek)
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

        if (!speed)
        {
            frame_clock = now;
            return;
        }

        // The display and sound sync step aside at these speeds, so pace here. A
        // capped fast-forward goes by 100% speed, not the speed hotkeys' rate.
        const gint64 frame_time = turbo ? (gint64) S9xNormalFrameTime() * 100 / speed : Settings.FrameTime;
        if (now - frame_clock > 500000)
            frame_clock = now;   // after a stall (a pause, a dialog), not a burst of catch-up frames
        while (now - frame_clock < frame_time)
        {
            usleep(100);
            now = g_get_monotonic_time();
        }
        frame_clock += frame_time;

        return;
    }

    IPPU.RenderThisFrame = true;

    if (now - frame_clock > 500000)
    {
        frame_clock = now;
    }

    if (Settings.SkipFrames == THROTTLE_SOUND_SYNC ||
        Settings.SkipFrames == THROTTLE_NONE)
    {
        frame_clock = now;
        IPPU.SkippedFrames = 0;
    }
    else // THROTTLE_TIMER or THROTTLE_TIMER_FRAMESKIP
    {
        if (S9xDisplayGetDriver()->can_throttle())
        {
            IPPU.RenderThisFrame = true;
            if (Settings.SkipFrames == THROTTLE_TIMER_FRAMESKIP)
            {
                auto &throttle = S9xDisplayGetDriver()->throttle;
                auto late_frames = S9xDisplayGetDriver()->get_late_frames();
                if (late_frames < 1.0)
                    return;

                if (late_frames >= 2.0)
                    throttle.reset();
                else if (late_frames >= 1.0)
                    throttle.advance();
                IPPU.RenderThisFrame = false;
            }
            return;
        }

        if (Settings.SkipFrames == THROTTLE_TIMER_FRAMESKIP)
        {
            if (now - frame_clock > Settings.FrameTime)
            {
                IPPU.SkippedFrames++;

                if (IPPU.SkippedFrames < 8)
                {
                    IPPU.RenderThisFrame = false;
                    frame_clock += Settings.FrameTime;
                    return;
                }
                else
                {
                    frame_clock = now - Settings.FrameTime;
                }
            }
        }

        while (now - frame_clock < Settings.FrameTime)
        {
            usleep(100);
            now = g_get_monotonic_time();
        }

        frame_clock += Settings.FrameTime;
        IPPU.FrameSkip = 0;
        IPPU.SkippedFrames = 0;
    }
}

static void check_pointer_timer()
{
    if (!gui_config->pointer_is_visible || top_level->is_paused())
        return;

    if (g_get_monotonic_time() - gui_config->pointer_timestamp > 1000000)
    {
        top_level->hide_mouse_cursor();
        gui_config->pointer_is_visible = false;
    }
}

// A quit signal is delivered on whichever thread happens to be running, and
// S9xExit() tears down GTK (leave_fullscreen_mode, delete top_level). Running
// that straight out of the handler re-entered GObject on a thread that was
// already inside it and segfaulted -- reliably when the signal landed during
// window construction. The handler below is async-signal-safe: it only writes
// the signal number to a pipe, and the GLib main loop does the actual exit,
// from the same place a normal window close does.
static int quit_pipe[2] = { -1, -1 };

static void quit_signal_handler(int sig)
{
    int saved_errno = errno;
    unsigned char num = (unsigned char)sig;
    // write() is async-signal-safe; a full pipe just means a quit is queued.
    ssize_t written = write(quit_pipe[1], &num, 1);
    (void)written;
    errno = saved_errno;
}

static gboolean quit_pipe_ready(gint fd, GIOCondition condition, gpointer data)
{
    unsigned char num;
    while (read(fd, &num, 1) == 1)
        printf("Received signal %d\n", (int)num);

    S9xExit(); // does not return
    return G_SOURCE_REMOVE;
}

static void install_quit_signal_handlers()
{
    if (pipe(quit_pipe) != 0)
        return;

    for (int fd : quit_pipe)
    {
        fcntl(fd, F_SETFD, fcntl(fd, F_GETFD) | FD_CLOEXEC);
        fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    }

    g_unix_fd_add(quit_pipe[0], G_IO_IN, quit_pipe_ready, nullptr);

    struct sigaction sig_callback{};
    sig_callback.sa_handler = quit_signal_handler;
    sigemptyset(&sig_callback.sa_mask);
    sig_callback.sa_flags = SA_RESTART;
    sigaction(SIGTERM, &sig_callback, nullptr);
    sigaction(SIGQUIT, &sig_callback, nullptr);
    sigaction(SIGINT, &sig_callback, nullptr);
}

/* Final exit point, issues exit (0) */
void S9xExit()
{
    S9xAVIStop();
    S9xGBCameraStop();
    S9xCloseAudioWaveformWindow();
    S9xCloseGBPrinterWindow();
    S9xToolWindowsShutdown();   // notes what is open for next time first
    S9xClosePPUViewers();
    S9xLuaWindowShutdown();

    gui_config->save_config_file();

#ifdef RETROACHIEVEMENTS_SUPPORT
    RA_Shutdown();
#endif

    top_level->leave_fullscreen_mode();

    S9xPortSoundDeinit();

    Settings.StopEmulation = true;

    if (gui_config->rom_loaded)
    {
        S9xAutoSaveSRAM();
    }

    S9xDeinitAPU();

    S9xDeinitInputDevices();
    S9xDeinitDisplay();

    delete top_level;
    delete gui_config;

    exit(0);
}

const char *S9xStringInput(const char *message)
{
    return nullptr;
}

void S9xExtraUsage()
{
    S9xMessage(S9X_INFO, S9X_USAGE,
         _("GTK port options:\n"
           "-filter [option]               Use a filter to scale the image.\n"
           "                               [option] is one of: none supereagle 2xsai\n"
           "                               super2xsai hq2x hq3x hq4x 2xbrz 3xbrz 4xbrz epx ntsc\n"
           "\n"
           "-mutesound                     Disables sound output.\n"));
}
