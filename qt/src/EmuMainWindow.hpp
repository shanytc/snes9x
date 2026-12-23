#ifndef __EMU_MAIN_WINDOW_HPP
#define __EMU_MAIN_WINDOW_HPP

#include <functional>
#include <QAction>
#include <QMainWindow>
#include <QPointer>
#include <QTimer>
#include "EmuCanvas.hpp"
#include "common/video/layer_3d.hpp"
#include "snes9x.h"   // memmap.h relies on its types/macros being in scope
#include "memmap.h"   // S9X_NUM_GBBOOT_POLICIES sizes the BIOS menu array

class EmuApplication;
class BarcodeDialog;
class GBPrinterWindow;
class AudioWaveformWindow;
class LuaScriptWindow;
class ToolWindows;

class EmuMainWindow : public QMainWindow
{
  Q_OBJECT

  public Q_SLOTS:
    void output(uint8_t *buffer, int width, int height, QImage::Format format, int bytes_per_line, double frame_rate);

  public:
    EmuMainWindow(EmuApplication &app);
    ~EmuMainWindow();

    void toggleFullscreen();
    bool createCanvas();
    void destroyCanvas();
    void recreateCanvas();
    void setBypassCompositor(bool);
    void setCoreActionsEnabled(bool);
    bool event(QEvent *event) override;
    bool eventFilter(QObject *, QEvent *event) override;
    void resizeToMultiple(int multiple);
    // Video->Always on Top / Lock Screen Resize, as on win32's Video menu.
    void applyAlwaysOnTop();
    void applyResizeLock();
    void populateRecentlyUsed();
    void chooseState(bool save);
    void showAboutDialog();
    void statePreviewDialog(bool save);
    void pauseContinue();
    bool isActivelyDrawing();
    void openFile();
    // Emulation -> Game Boy Model, shared by the menu entries and their
    // hotkeys so both apply the same gates and reload the same way.
    void setGBBootPolicy(int policy);
    void openBiosManager();
    // A coin-op front-panel hotkey; false when the name is not one.
    bool arcadeShortcut(const std::string &name);
    // Input -> Barcodes' Connect, Scan Barcode and Use Last Barcode Again
    // shortcuts, through the menu's actions so a greyed one stays greyed.
    void barcodeShortcut(const std::string &name);
    void gbPrinterShortcut();
    // Emulation -> Super Disc; the shortcuts call these too.
    void superDiscInsert();
    void superDiscEject();
    void superDiscDebugMenu();
    // The game (or machine) and any DSP/Cx4 tag; Kaillera's hosting title wins.
    void updateWindowTitle();
    void powerCycle();
    bool openFile(const std::string &filename);
    void playMovieDialog();
    void recordMovieDialog();
    void toggleAVIRecording();
    void recreateUIAssets();
    void shaderChanged();
    void updateShaderSettingsItem();
    void gameChanging();
    void toggleAudioWaveform();
    /* Tools > Lua Scripting. Hidden rather than closed, so its tabs and the
     * scripts they run live on; runLuaScript starts one without the window. */
    void showLuaWindow();
    void raiseLuaWindow();              // floating or as a Tool Window tab, without its tab group
    LuaScriptWindow *luaWindow();       // made on first use
    QWidget *existingLuaWindow();       // null until then
    // A Tools menu shortcut (ToolWindows' table names them).
    void toolShortcut(const std::string &name);
    // Video > Show Input and its shortcut: the pressed buttons on screen.
    void toggleInputDisplay();
    QString withShortcut(const QString &text, const char *shortcut);
    // Video > 3D: the layers stacked in 3D in place of the picture.
    void set3DView(bool on);
    void reset3DView();
    void open3DSettings(); // Video > 3D Display > Settings..., non-modal
    void sync3DSettings(); // that dialog, if open, follows the menu's Apply switches
    void set3DFrames(bool on);
    // A Video > 3D Display switch changed: drawn at once, the Settings dialog following.
    void set3DSwitch(const std::function<void(layer3d::Options &)> &change);
    // Settings amounts changed: drawn at once, and kept with the config.
    void edit3DAmounts(const std::function<void(layer3d::Options &)> &edit);
    void keep3DAmounts(); // the amounts into the config
    // A saved profile (layer3d::kProfileFile) in place of the switches and amounts; false: none by that name.
    bool load3DProfile(const std::string &name);
    void save3DTurntable();          // Save Turntable GIF...
    void export3DModel();            // Export 3D Model...
    void runLuaScript(const std::string &path);
    // The Lua debugger stopped a script (or let it go on); the editor shows it.
    void luaDebugStopped(int script, bool stopped);
    // The Pause menu item's state, for emu.pause() and emu.unpause().
    void setManualPause(bool paused);
    /* "Pause emulation when unfocused". The audio waveform viewer counts as
     * part of this window: moving between the two doesn't pause, leaving
     * from either does, so the viewer reports its focus changes here too. */
    void handleFocusChange(bool active);
    void toggleMouseGrab();
    void updatePortConfigurationMenu();
    void applyWindowIcon();
    void chooseWindowIcon(int index);
    void setWriteIconToLauncher(bool enabled);
    void syncLauncherIcon();
    static QIcon logoIcon(int index);
    std::vector<std::string> getDisplayDeviceList();
    EmuApplication &app;
    EmuCanvas *canvas = nullptr;

  private:
    void idle();
    void createWidgets();
    std::string promptRenameMSU1Pack(const std::string &filename);
    // The window size Video->Set Size gives a multiple, and which multiple the
    // window currently has (0 for none of them).
    QSize sizeForMultiple(int multiple);
    int currentSizeMultiple();
    // Resize past a Lock Screen Resize, which only takes away the drag border.
    void resizeLocked(const QSize &size);
    // Video > 3D: the canvas mouse turns, moves and zooms the stack; true: the event is taken.
    bool view3DMouse(QEvent *event);
    void show3DChange(); // paused: the change drawn now
    int view3d_drag = 0; // 1 turning, 2 moving
    QPointF view3d_last;
    int view3d_wheel = 0;
    QPointF view3d_press;                         // Tile Painter: where the button went down
    Qt::MouseButton view3d_press_button = Qt::NoButton;
    bool view3d_moved = false;                    // dragged past 3 px since: no paint
    // Paused, redraws while the stack moves by itself or the pointer moved (throttled to ~30 a second).
    void update3DAnimation();
    void tick3DAnimation();
    QTimer view3d_anim_timer;
    bool view3d_pointer_dirty = false;

    static const size_t recent_menu_size = 10;

    std::unique_ptr<BarcodeDialog> barcode_dialog;
    // Sound->Show Audio Waveform; deletes itself on close, so this goes null.
    QPointer<AudioWaveformWindow> audio_waveform_window;
    // Emulation->Game Boy Printer, the same way.
    QPointer<GBPrinterWindow> gb_printer_window;
    QAction *gb_printer_action = nullptr;
    void refreshGbPrinterMenu();
    void toggleGbPrinter();
    bool takeGbLinkPort(const QString &holder);
    // The Tools menu's windows; a child of this window.
    ToolWindows *tools = nullptr;
    QPointer<LuaScriptWindow> lua_window;
    QPointer<QDialog> view3d_settings;
    std::function<void()> view3d_settings_sync; // the open dialog's checks and greying, from the core

    bool manual_pause = false;
    bool focus_pause = false;
    bool minimized_pause = false;
    bool mouse_grabbed = false;
    QMenu *load_state_menu;
    QMenu *save_state_menu;
    QMenu *recent_menu;
    QMenu *bios_menu = nullptr;
    QAction *bios_menu_action = nullptr;
    // One per S9xGBBootPolicy, in enum order.
    QAction *bios_policy_actions[S9X_NUM_GBBOOT_POLICIES] = {};
    void refreshBiosMenu();
    // Game Boy Model > Chip Revision: CPU CGB E, C, D (GBCgbRevision 0, 1, 2)
    // and DMG automatic, DMG-CPU-08 (GBDmgRevision 0, 1).
    QAction *cgb_revision_actions[3] = {};
    QAction *dmg_revision_actions[2] = {};
    void setChipRevision(bool cgb, int revision);

    // Emulation -> Real Time Clock, only while an MBC3/HuC3/TAMA5 cart with a clock is loaded.
    QAction *barcode_connect_action = nullptr;
    QAction *barcode_scan_action = nullptr;
    QAction *barcode_rescan_action = nullptr;
    void updateBarcodeActions();
    QMenu *rtc_menu = nullptr;
    QAction *rtc_menu_action = nullptr;
    QAction *rtc_sav_action = nullptr;
    QAction *rtc_file_action = nullptr;
    void refreshRtcMenu();
    void setRtcSeparate(bool separate);
    void openRtcSettings();

    QMenu *voicekun_menu = nullptr;
    QAction *voicekun_menu_action = nullptr;
    QAction *voicekun_attach_action = nullptr;
    QAction *voicekun_detach_action = nullptr;
    void refreshVoicekunMenu();
    void voicekunAttach();
    void voicekunDetach();

    // Emulation -> Super Famicom Box / Nintendo Super System front panels.
    QAction *sfcbox_menu_action = nullptr;
    QAction *sfcbox_keyswitch_actions[6] = {};
    QAction *sfcbox_backdrop_action = nullptr;
    QAction *sfcbox_japanese_action = nullptr;
    QAction *sfcbox_english_action = nullptr;
    QAction *sfcbox_tvgame_action = nullptr;
    QAction *sfcbox_slot_actions[2] = {};
    QAction *sfcbox_krom_actions[2] = {};
    QAction *nss_menu_action = nullptr;
    QAction *nss_game_actions[3] = {};
    QAction *nss_eject_actions[3] = {};
    QAction *nss_game_only_actions[3] = {};
    QAction *nss_dips_action = nullptr;
    QAction *nss_dip_actions[8] = {};
    // Emulation -> PowerFest '94 / Campus Challenge '92 session timer.
    QAction *event_menu_action = nullptr;
    QAction *event_minutes_actions[16] = {};
    QAction *event_display_actions[3] = {};
    QTimer event_title_timer;
    QString event_title_suffix;
    void setEventTimer(int minutes, int display);
    void updateEventTitle();
    void createArcadeMenus(QMenu *emulation_menu);
    void refreshArcadeMenus();
    void refreshNSSDips();
    void sfcboxSetKeyswitch(int panel_pos);
    void sfcboxPressSwitch(int sw);
    void sfcboxMountEject(int slot);
    void sfcboxSetKROMVersion(int version);
    bool sfcboxReload();
    void insertCoin(int slot);
    void nssPulse(uint16_t buttons, bool game_only);
    void nssGame(int slot);
    void nssMountEject(int slot);
    void nssToggleDip(int sw);

    QMenu *superdisc_menu = nullptr;
    QAction *superdisc_menu_action = nullptr;
    QAction *superdisc_insert_action = nullptr;
    QAction *superdisc_eject_action = nullptr;
    void refreshSuperDiscMenu();

    QTimer mouse_timer;
    bool cursor_visible = true;
    // Light guns aim at the spot under the (ungrabbed) host pointer.
    bool gunAimsAtPointer();
    void reportGunAim(const QPoint &global_pos);
    // Input menu device list, one per EmuConfig::PortConfiguration.
    std::vector<QAction *> port_configuration_actions;
    QAction *superscope_crosshair_action = nullptr;
    QAction *shader_settings_item;
    QAction *movie_stop_action = nullptr;
    QAction *avi_recording_action = nullptr;
    std::vector<QAction *> core_actions;
    std::vector<QAction *> recent_menu_items;

  public:
#ifdef RETROACHIEVEMENTS_SUPPORT
    QAction *ra_enabled_action = nullptr;
    QAction *ra_login_action = nullptr;
    QAction *ra_hardcore_action = nullptr;
    QAction *ra_achievements_action = nullptr;
    QAction *ra_view_profile_action = nullptr;
#endif
#ifdef KAILLERA_SUPPORT
    QAction *kaillera_host_action = nullptr;
    QAction *kaillera_end_action = nullptr;
#endif
};

#endif