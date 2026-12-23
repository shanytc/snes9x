#pragma once
#include <QApplication>
#include <QTimer>
#include <QThread>
#include <atomic>
#include <chrono>
#include <functional>

class EmuMainWindow;
class EmuConfig;
class EmuBinding;
class SDLInputManager;
class Snes9xController;
class S9xSoundDriver;

struct EmuThread : public QThread
{
Q_OBJECT
  public:
    explicit EmuThread(QThread *main_thread);
    QThread *main_thread;
    void run() override;
    void waitForStatusBit(int);
    void waitForStatusBitCleared(int);
    void setStatusBits(int);
    void unsetStatusBits(int);
    void pause();
    void unpause();
    void setMainLoop(const std::function<void()> &loop);
    // A blocking call from the UI thread that a Lua debugger stop can't deadlock.
    void waitOnThread(const std::function<void()> &func);

    std::function<void()> main_loop = nullptr;

    enum StatusBits
    {
        eDead       = 0,
        ePaused     = 1,
        eSuspended  = 2,
        eRunning    = 4,
        eQuit       = 8
    };

    int status = eDead;

  public slots:
    void runOnThread(const std::function<void()> &func, bool blocking = false);
};

struct EmuApplication
{
    std::unique_ptr<QApplication> qtapp;
    std::unique_ptr<EmuConfig> config;
    std::unique_ptr<SDLInputManager> input_manager;
    std::unique_ptr<EmuMainWindow> window;
    std::unique_ptr<S9xSoundDriver> sound_driver;
    std::unique_ptr<EmuThread> emu_thread;
    Snes9xController *core;

    EmuApplication();
    ~EmuApplication();
    bool openFile(const std::string &filename);
    void handleBinding(const std::string &name, bool pressed);
    void updateSettings();
    void updateBindings();
    bool isBound(const EmuBinding &b);
    std::string toolShortcut(const EmuBinding &b); // the Tool* shortcut on this key, "" when none
    bool isShortcut(const EmuBinding &b, const std::string &name); // this key has that shortcut
    void reportBinding(EmuBinding b, bool active);
    void startInputTimer();
    void pollJoysticks();
    void updateRumble();
    // The SDL device indexes bound to Joypad 1 (all its binding sets, and the
    // automapped gamepads): where in-game rumble goes.
    std::vector<int> joypad1Devices();

    /* Game Boy tilt (MBC7 carts), as win32: the tilt shortcuts, the stick or
     * motion sensor, and each mode's sensitivity. The shortcuts and the input
     * poll set what the emulation thread hands the core every frame. */
    static const char *tiltModeName(int mode); // "Keys only", "Analog stick", "Motion controls"
    void handleTiltBinding(const std::string &name, bool pressed);
    void stepTiltSensitivity(int step);
    void stepTiltMode();
    void updateTilt();      // from the input poll
    void feedTilt();        // on the emulation thread, before each frame
    std::atomic<unsigned> tilt_keys{ 0 }; // S9X_GB_TILT_* bits of the tilt shortcuts held
    std::atomic<unsigned> tilt_keys_down{ 0 }; // the same with any game: the settings' tilt test
    std::atomic<int> tilt_keys_percent{ 100 };
    std::atomic<int> tilt_source{ 0 };    // S9X_GB_TILT_SRC_*
    std::atomic<float> tilt_x{ 0.0f }, tilt_y{ 0.0f };
    std::atomic<int> tilt_analog_percent{ 100 };
    bool tilt_sens_held[2] = {};          // Tilt Sensitivity +/- down: they repeat
    std::chrono::steady_clock::time_point tilt_sens_due[2];
    std::chrono::steady_clock::time_point view3d_tilt_due; // Lean with Controller Tilt's next read

    // After a layer or backdrop change while paused: draw the frame again with it.
    void redrawIfPaused();
    // A message on the game screen, set on the emulation thread.
    void showMessage(const std::string &message);
    void reportPointer(int x, int y);
    void reportPointerAbsolute(int x, int y);
    void reportMouseButton(int button, bool pressed);

    /* Controller-port devices, as win32's Input menu offers them. A ROM's
     * NSRT header may pick the devices itself and narrow the menu to the ones
     * the game supports; the choice it displaced comes back on the next load
     * unless the user has picked something by hand since. */
    void setPortConfiguration(int configuration);
    void setSuperScopeCrosshairVisible(bool visible);
    bool isPortConfigurationValid(int configuration);
    void applyRomControllerHints();
    int valid_port_configurations = 0xffff;
    int port_configuration_before_rom = -1;
    void restartAudio();
    void writeSamples(int16_t *data, int samples);
    void mainLoop();
    void pause();
    void reset();
    void powerCycle();
    // Hands the Lua engine its pause, reset and save-slot callbacks.
    void initLua();
    /* Super Disc drive, run on the emulation thread. Eject also resets back
     * to the BIOS home screen, which then reports the open tray. */
    bool superDiscInsert(const std::string &filename);
    void superDiscEject();
    void superDiscDebugMenu();
    void suspendThread();
    void unsuspendThread();
    bool isPaused();
    void unpause();
    void loadState(int slot);
    void loadState(const std::string& filename);
    void saveState(int slot);
    void saveState(const std::string& filename);
    int currentSaveSlot();
    std::string getStateFolder();
    std::string getStateFilename(int slot);
    void loadUndoState();
    void saveSPC();
    void takeScreenshot();
    void saveSRAM();
    void saveMemoryPack();
    bool hasMemoryPack();

    /* File->Movie Play/Record/Stop and AVI Recording, run on the emulation
     * thread. The movie results are movie.cpp's SUCCESS / FILE_NOT_FOUND /
     * WRONG_FORMAT / WRONG_VERSION. */
    int playMovie(const std::string &filename, bool read_only);
    int recordMovie(const std::string &filename, uint8_t controllers_mask,
                    bool from_reset, bool clear_sram, const std::wstring &metadata);
    void stopMovie();
    bool isMovieActive();
    bool movieSRAMExists();
    bool startAVIRecording(const std::string &filename, std::string &error);
    void stopAVIRecording();
    bool isAVIRecording();
    uint8_t getSoundChannelMask();
    void setSoundChannelMask(uint8_t mask);
    void enableAllSoundChannels();
    // Emulation->S-PPU layer toggles. Named core commands, the same ones the
    // ToggleBG0..3 hotkeys carry, so the menu and a hotkey are one code path.
    void applyGraphicsCommand(const char *command);
    void startGame();
    void startThread();
    void stopThread();
    bool isCoreActive();
    QString iconPrefix();
    std::string getContentFolder();
    std::string getROMFilename();

    std::vector<std::tuple<bool, std::string, std::string>> getCheatList();
    void disableAllCheats();
    void enableCheat(int index);
    void disableCheat(int index);
    bool addCheat(const std::string &description, const std::string &code);
    void deleteCheat(int index);
    void moveCheat(int from, int to);
    void deleteAllCheats();
    int tryImportCheats(const std::string &filename);
    std::string validateCheat(const std::string &code);
    int modifyCheat(int index, const std::string &name,
                    const std::string &code);

    enum Handler
    {
        Core = 0,
        UI   = 1
    };
    // One key can carry several hotkeys (the core keeps a multimap too), so
    // a press has to reach every UI-handled one, not just the first inserted.
    std::unordered_multimap<uint32_t, std::pair<std::string, Handler>> bindings;
    std::unique_ptr<QTimer> poll_input_timer;
    std::function<void(EmuBinding)> binding_callback = nullptr;
    // Sees every report first, pressed or released (the Controllers panel's pad picture).
    std::function<void(const EmuBinding &, bool)> binding_monitor = nullptr;
    std::function<void()> joypads_changed_callback = nullptr;
    int pause_count = 0;
    int suspend_count = 0;
};