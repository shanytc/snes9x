#include <algorithm>
#include <cmath>
#include <QTimer>
#include <QMenu>
#include <QMenuBar>
#include <QFileDialog>
#include <QFileInfo>
#include <QFile>
#include <QMessageBox>
#include <QtEvents>
#include <QGuiApplication>
#include <QApplication>
#include <QActionGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDateTimeEdit>
#include <QDialog>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QTextEdit>
#include <QVBoxLayout>

#ifdef Q_OS_WIN
#include <dwmapi.h>
#endif

#include "AudioWaveformWindow.hpp"
#include "LuaScriptWindow.hpp"
#include "ToolWindows.hpp"
#include "lua/lua_engine.h"
#include "ColorCorrectionDialog.hpp"
#include "BarcodeDialog.hpp"
#include "GBPrinterWindow.hpp"
#include "barcodereaders.h"
#include "MovieDialogs.hpp"
#include "StatePreviewDialog.hpp"
#include "EmuApplication.hpp"
#include "EmuConfig.hpp"
#if defined(Q_OS_UNIX) && !defined(Q_OS_DARWIN)
#include "common/desktop/xdg_app_icon.hpp"
#endif
#include "snes9x.h"
#include "common/about_text.hpp"
#include "common/video/screen_content.hpp"
#ifdef RETROACHIEVEMENTS_SUPPORT
#include "RAIntegrationQt.hpp"
#include "retroachievements.h"
#endif
#ifdef KAILLERA_SUPPORT
#include "KailleraIntegrationQt.hpp"
#include "kaillera_client.h"
#include "kaillera_server.h"
#endif
#include "EmuBinding.hpp"
#include "EmuCanvasOpenGL.hpp"
#include "EmuCanvasQt.hpp"
#ifndef __APPLE__
#include "EmuCanvasVulkan.hpp"
#endif
#include "EmuMainWindow.hpp"
#include "BiosManagerDialog.hpp"
#include "EmuPoTranslator.hpp"
#include "EmuSettingsWindow.hpp"
#include "Snes9xController.hpp"
#include "memmap.h"
#include "display.h"
#include "msu1.h"
#include "voicekun.h"
#include "nss.h"
#include "sfcbox.h"
#include "sgb/sgb.h"
#include "superdisc.h"
#include "rp2040cart.h"
#include "upd7725.h"
#include "hg51b.h"
#include "movie.h"
#include "snapshot.h"
#include "gfx.h"
#include "fscompat.h"

#include <QMessageBox>
#include <QDesktopServices>
#include <QUrl>
#undef KeyPress
#undef None

static EmuSettingsWindow *g_emu_settings_window = nullptr;

class DefaultBackground
    : public QWidget
{
public:
    explicit DefaultBackground(QWidget *parent)
        : QWidget(parent)
    {
        QPalette p;
        for (auto i = 0; i < QPalette::NColorRoles; i++)
            p.setColor(QPalette::ColorGroup::All, (QPalette::ColorRole)i, Qt::black);
        setPalette(p);
    }

    void paintEvent(QPaintEvent *event) override
    {
        QPainter paint(this);
        QLinearGradient gradient(0.0, 0.0, 0.0, event->rect().height());
        gradient.setColorAt(0.0, QColor(0, 0, 128));
        gradient.setColorAt(1.0, QColor(0, 0, 0));

        paint.setBrush(QBrush(gradient));
        paint.drawRect(0, 0, event->rect().width(), event->rect().height());
    }
};

EmuMainWindow::EmuMainWindow(EmuApplication &app)
    : app(app)
{
    tools = new ToolWindows(this, &app);
    createWidgets();
    recreateCanvas();
    setMouseTracking(true);
    // Before the first show, so the window comes up the way it was left.
    applyAlwaysOnTop();
    applyResizeLock();

    app.qtapp->installEventFilter(this);
    mouse_timer.setTimerType(Qt::CoarseTimer);
    mouse_timer.setInterval(1000);
    mouse_timer.callOnTimeout([&] {
        if (cursor_visible && isActivelyDrawing()) {
        if (canvas)
            canvas->setCursor(QCursor(Qt::BlankCursor));
        cursor_visible = false;
        mouse_timer.stop();
        }
    });
    view3d_anim_timer.setInterval(33);
    view3d_anim_timer.callOnTimeout([this] { tick3DAnimation(); });
    tools->startup();
}

EmuMainWindow::~EmuMainWindow()
{
    // Unowned, the Lua window isn't one of this window's children.
    if (lua_window && !lua_window->parent())
        delete lua_window.data();
}

void EmuMainWindow::destroyCanvas()
{
    auto central_widget = centralWidget();
    if (!central_widget)
        return;

    auto widget = (EmuCanvas *)takeCentralWidget();
    widget->deinit();
    delete widget;

    canvas = nullptr;
}

bool EmuMainWindow::createCanvas()
{
    auto fallback = [this]() -> bool {
        std::string failed = app.config->display_driver;
        std::string next = (failed == "vulkan") ? "opengl" : "qt";
        QMessageBox::warning(
            this, tr("Unable to Start Display Driver"),
            tr("Unable to create a %1 context. Attempting to use %2.")
                .arg(QString::fromUtf8(failed))
                .arg(QString::fromUtf8(next)));
        app.config->display_driver = next;
        return createCanvas();
    };

    if (app.config->display_driver != "vulkan" &&
        app.config->display_driver != "opengl" &&
        app.config->display_driver != "qt")
        app.config->display_driver = "qt";

#ifdef __APPLE__
    // macOS has no native Vulkan; the driver is not built on this platform.
    if (app.config->display_driver == "vulkan")
        app.config->display_driver = "opengl";
#endif

    // The accelerated canvases build their context in the constructor and throw
    // when it fails, so that throw is what drives the fallback chain.
    try
    {
        if (app.config->display_driver == "vulkan")
        {
#ifndef __APPLE__
            canvas = new EmuCanvasVulkan(app, this);
#endif
        }
        else if (app.config->display_driver == "opengl")
        {
            canvas = new EmuCanvasOpenGL(app, this);
        }
        else
        {
            app.config->display_driver = "qt";
            canvas = new EmuCanvasQt(app, this);
        }
    }
    catch (const std::exception &)
    {
        // A constructor that threw already freed its own object.
        canvas = nullptr;
        return fallback();
    }

    setCentralWidget(canvas);

    if (QGuiApplication::platformName() == "wayland")
    {
        // Qt 6.10+ has a bug with delayed widget repositioning, causing us to get
        // incorrect coordinates respective to the parent on Wayland.
        // This forces widget reflow.
        auto saved_width = width(), saved_height = height();
        resize(width() + 1, height());
        resize(saved_width, saved_height);
    }

    return true;
}

void EmuMainWindow::recreateCanvas()
{
    if (!canvas)
        return;

    app.suspendThread();
    destroyCanvas();
    createCanvas();

    app.unsuspendThread();
    updateShaderSettingsItem();
}

void EmuMainWindow::setCoreActionsEnabled(bool enable)
{
    for (auto &a : core_actions)
        a->setEnabled(enable);
}

void EmuMainWindow::setGBBootPolicy(int policy)
{
    // Same gates the menu shows: nothing to switch with no Game Boy content
    // loaded, and nothing to switch to when the console has no BIOS installed.
    if (!Settings.GBRomPath[0] || S9xNoCartActive())
        return;
    if (!S9xGBBootPolicyAvailable(policy, Settings.GBRomPath))
        return;

    // Reload only on a real change, but write it either way: a config holding
    // one of the retired Automatic values loads as this one, so the menu shows
    // it chosen while the file still says 5 or 6.
    const bool changed = (Settings.GBBootPolicy != (uint8_t) policy);
    Settings.GBBootPolicy       = (uint8_t) policy;
    app.config->gb_boot_policy = Settings.GBBootPolicy;
    if (changed)
        openFile(std::string(Settings.GBRomPath));
}

// The chip revision holds from power-on, so a change reloads the game.
void EmuMainWindow::setChipRevision(bool cgb, int revision)
{
    uint8 &setting = cgb ? Settings.GBCgbRevision : Settings.GBDmgRevision;
    if (setting == (uint8)revision)
        return;
    setting = (uint8)revision;
    (cgb ? app.config->gb_cgb_revision : app.config->gb_dmg_revision) = revision;
    app.config->saveFile(EmuConfig::findConfigFile());
    if (Settings.GBRomPath[0])
        openFile(std::string(Settings.GBRomPath));
}

void EmuMainWindow::openBiosManager()
{
    BiosManagerDialog dialog(this, &app);
    if (dialog.exec() != QDialog::Accepted)
        return;
    app.config->saveFile(EmuConfig::findConfigFile());
    // The running cart keeps the BIOS it was loaded against until a hard reset
    // or the next load - these paths are only read by a load. What changes now
    // is which Game Boy Model entries are selectable.
    refreshBiosMenu();
}

void EmuMainWindow::powerCycle()
{
    // A BIOS assigned since the cart loaded is only read by a load, and a power
    // cycle is when it should take over; reload or reset, never both. Qt has no
    // multicart UI, so the one file the game came from is enough to load it.
    const std::string path = Settings.GBRomPath[0] ? std::string(Settings.GBRomPath)
                                                   : app.getROMFilename();
    if (S9xBiosChangedSinceLoad() && !path.empty())
        openFile(path);
    else
        app.powerCycle();
}

void EmuMainWindow::refreshBiosMenu()
{
    if (!bios_menu_action)
        return;

    // Without a cartridge the BIOS opened is the console: no model to choose.
    const bool gb_loaded = (Settings.GBRomPath[0] != '\0') && !S9xNoCartActive();
    bios_menu_action->setVisible(gb_loaded);
    if (!gb_loaded)
        return;

    // Check the chosen console, not the one that ended up running: this is a
    // saved preference, and one whose BIOS has gone missing stays checked but
    // greyed, so the menu says what was picked and that it cannot be honoured.
    const uint8_t policy = S9xNormalizeGBBootPolicy(Settings.GBBootPolicy);
    const QString missing      = tr(" (Missing BIOS)");
    const QString experimental = tr(" (Experimental)");
    const QString unsupported  = tr(" (game not supported)");
    for (int n = 0; n < S9xGBBootPolicyMenuCount; n++)
    {
        const int i = S9xGBBootPolicyMenuOrder[n];
        const S9xGBPolicyBlock why = S9xGBBootPolicyBlocked(i, Settings.GBRomPath);
        const bool have = (why == S9X_GBPOLICY_OK);
        bios_policy_actions[i]->setChecked(i == policy);
        bios_policy_actions[i]->setEnabled(have);

        // Say why it is greyed, on the item. Taken off the current text rather
        // than a cached original, so a retranslation still lands on the base.
        QString base = bios_policy_actions[i]->text();
        for (const QString &tail : { missing, experimental, unsupported })
            if (base.endsWith(tail))
                base.chop(tail.size());
        // A cart that cannot use the entry outranks a missing BIOS, which
        // installing would not cure. The experimental tag yields to both
        // rather than stacking.
        bios_policy_actions[i]->setText(
            why == S9X_GBPOLICY_CART    ? base + unsupported :
            why == S9X_GBPOLICY_NO_BIOS ? base + missing :
            i == S9X_GBBOOT_SGBC        ? base + experimental : base);
    }

    for (int r = 0; r < 3; r++)
        cgb_revision_actions[r]->setChecked(Settings.GBCgbRevision == r);
    for (int r = 0; r < 2; r++)
        dmg_revision_actions[r]->setChecked(Settings.GBDmgRevision == r);
}

void EmuMainWindow::refreshGbPrinterMenu()
{
    const bool open = gb_printer_window != nullptr;
    gb_printer_action->setVisible(open || Settings.GBRomPath[0] != '\0');
    gb_printer_action->setEnabled(open || S9xSGBBarcodeBoyHasPort());
    gb_printer_action->setChecked(open);
}

/* A Game Boy has one link port and one device goes in it: asks before what is there comes out. */
bool EmuMainWindow::takeGbLinkPort(const QString &holder)
{
    while (QWidget *popup = QApplication::activePopupWidget())
        popup->close(); // a menu kept open would hold the mouse
    const QString text = tr("The Game Boy has one link port, and this is connected to it: %s.\n\nDisconnect it and continue?");
    return QMessageBox::warning(this, tr("Game Boy Link Port"), QString(text).replace(QStringLiteral("%s"), holder),
                                QMessageBox::Ok | QMessageBox::Cancel) == QMessageBox::Ok;
}

/* As the menu item: nothing where that is hidden or greyed. */
void EmuMainWindow::gbPrinterShortcut()
{
    refreshGbPrinterMenu();
    if (gb_printer_action->isVisible() && gb_printer_action->isEnabled())
        gb_printer_action->trigger();
}

void EmuMainWindow::toggleGbPrinter()
{
    if (gb_printer_window)
    {
        gb_printer_window->close();
        return;
    }
    // It takes the link port from a barcode reader.
    if (S9xBarcodeReaderConnected() &&
        !takeGbLinkPort(QString::fromUtf8(S9xBarcodeReaderName(S9xBarcodeReaderFor(app.isCoreActive())))))
    {
        gb_printer_action->setChecked(false);
        return;
    }
    app.emu_thread->runOnThread([] { S9xBarcodeReaderConnect(false); }, true);
    if (barcode_dialog)
        barcode_dialog->connectChanged();
    gb_printer_window = new GBPrinterWindow(this, &app);
    gb_printer_window->show();
}

void EmuMainWindow::refreshRtcMenu()
{
    if (!rtc_menu_action)
        return;

    const bool clock = Settings.GBRomPath[0] != '\0' && S9xSGBCartHasClock();
    rtc_menu_action->setVisible(clock);
    (Settings.GBRTCSeparate ? rtc_file_action : rtc_sav_action)->setChecked(true);
}

// The clock moves to its new place with the next battery save.
void EmuMainWindow::setRtcSeparate(bool separate)
{
    Settings.GBRTCSeparate      = separate;
    app.config->gb_rtc_separate = separate;
    S9xSetInfoString(separate ? "RTC: saved separately (.rtc)" : "RTC: saved in the battery save (.sav)");
}

// Emulation > Real Time Clock > Settings: the PC's clock, or (RTC off) a date and time
// picked to stand in for it, kept as Unix seconds and shown in local time.
void EmuMainWindow::openRtcSettings()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("RTC Settings"));
    auto layout = new QVBoxLayout(&dialog);

    auto on = new QCheckBox(tr("RTC &on: the cart's clock follows the PC's clock"));
    on->setChecked(!app.config->gb_rtc_off);
    layout->addWidget(on);

    auto group = new QGroupBox(tr("Date"));
    auto grid = new QGridLayout(group);
    auto date = new QDateEdit;
    auto time = new QTimeEdit;
    auto date_label = new QLabel(tr("&Date"));
    auto time_label = new QLabel(tr("&Time"));
    date_label->setBuddy(date);
    time_label->setBuddy(time);
    date->setCalendarPopup(true);
    time->setDisplayFormat("hh:mm:ss");
    // From 1997, when the first RTC carts came out, to where 32-bit Unix
    // seconds end.
    date->setDateRange(QDate(1997, 1, 1), QDate(2105, 12, 31));
    const qint64 picked = app.config->gb_rtc_time ? (qint64)app.config->gb_rtc_time
                                                  : QDateTime::currentSecsSinceEpoch();
    const QDateTime when = QDateTime::fromSecsSinceEpoch(picked);
    date->setDate(when.date());
    time->setTime(when.time());
    grid->addWidget(date_label, 0, 0);
    grid->addWidget(time_label, 0, 1);
    grid->addWidget(date, 1, 0);
    grid->addWidget(time, 1, 1);
    layout->addWidget(group);

    auto note = new QLabel(tr("With the RTC off, this date and time stand in for the PC's clock: "
                              "the game's clock runs only while it plays, and moving the date forward "
                              "runs it forward the next time the game loads."));
    note->setWordWrap(true);
    layout->addWidget(note);

    auto huc3_label = new QLabel(tr("&HuC-3 clock format (Robopon, Pocket Family):"));
    // By size; the item data is the format's number in the config.
    auto huc3 = new QComboBox;
    huc3->addItem(tr("17 bytes (BGB, SameBoy compatible)"), 1);
    huc3->addItem(tr("24 bytes (VBA-M compatible)"), 0);
    huc3->addItem(tr("136 bytes (mGBA compatible)"), 2);
    huc3->setCurrentIndex(std::max(0, huc3->findData(app.config->gb_rtc_huc3_format)));
    huc3_label->setBuddy(huc3);
    layout->addWidget(huc3_label);
    layout->addWidget(huc3);
    auto huc3_note = new QLabel(tr("Any of these loads here. Each emulator reads only its own: "
                                   "BGB and mGBA then keep just the RAM, and VBA-M won't load the save."));
    huc3_note->setWordWrap(true);
    layout->addWidget(huc3_note);

    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    // The pickers only matter with the RTC off.
    group->setEnabled(!on->isChecked());
    connect(on, &QCheckBox::toggled, group, [group](bool checked) { group->setEnabled(!checked); });

    if (dialog.exec() != QDialog::Accepted)
        return;

    const qint64 secs = QDateTime(date->date(), time->time()).toSecsSinceEpoch();
    app.config->gb_rtc_off  = !on->isChecked();
    app.config->gb_rtc_time = secs > 0 ? (uint32_t)secs : 0;
    Settings.GBRTCOff  = app.config->gb_rtc_off;
    Settings.GBRTCTime = app.config->gb_rtc_time;
    app.config->gb_rtc_huc3_format = huc3->currentData().toInt();
    Settings.GBRTCHuC3Format = (uint8)app.config->gb_rtc_huc3_format;
    S9xSetInfoString(Settings.GBRTCOff ? "RTC off: the picked date and time stand in for the PC's clock"
                                       : "RTC on: the PC's clock");
}

void EmuMainWindow::refreshVoicekunMenu()
{
    if (!voicekun_menu_action)
        return;

    // Matches the loaded ROM's CRC, which only the emulation thread holds.
    bool supported = false;
    app.emu_thread->runOnThread([&] { supported = S9xVoiceKunGameSupported(); }, true);
    voicekun_menu_action->setVisible(supported);
    if (!supported)
        return;

    const bool attached = S9xVoiceKunAttached();
    voicekun_attach_action->setEnabled(!attached);
    voicekun_detach_action->setEnabled(attached);
}

void EmuMainWindow::voicekunAttach()
{
    if (S9xVoiceKunAttached())
        return;

    app.pause();

    QFileDialog dialog(this, tr("Attach Audio CD (.cue or .zip)"));
    dialog.setFileMode(QFileDialog::ExistingFile);
    dialog.setNameFilters({ tr("Audio CD Images (*.cue *.zip)"), tr("All Files (*)") });

    if (!dialog.exec() || dialog.selectedFiles().empty())
    {
        app.unpause();
        return;
    }

    auto filename = dialog.selectedFiles()[0].toStdString();

    bool attached = false;
    QString error;
    app.emu_thread->runOnThread([&] {
        attached = S9xVoiceKunAttach(filename.c_str());
        if (attached)
        {
            auto message = tr("Voicer-kun: %1 verified, %2 tracks (%3)")
                .arg(S9xVoiceKunDiscLabel())
                .arg(S9xVoiceKunTrackCount())
                .arg(S9xVoiceKunGameTitle());
            S9xSetInfoString(message.toUtf8().constData());
        }
        else
            error = S9xVoiceKunLastError();
    }, true);

    if (!attached)
    {
        QMessageBox::critical(this, tr("Voicer-kun"),
            tr("This audio CD was not accepted:\n%1").arg(error));
    }

    app.unpause();
}

void EmuMainWindow::voicekunDetach()
{
    app.emu_thread->runOnThread([] {
        if (S9xVoiceKunAttached())
        {
            S9xVoiceKunDetach();
            S9xSetInfoString("Voicer-kun: audio CD ejected");
        }
    }, true);
}

// SFC-Box rotary keyswitch in panel order 1/OFF/ON/2/3, mapped to the KROM's
// position index as win32 does.
static const uint8 sfcbox_keyswitch_map[6] = { 4, 0, 1, 2, 3, SFCBOX_KEY_POWER_OFF };
static const char *sfcbox_keyswitch_names[6] = {
    QT_TRANSLATE_NOOP("EmuMainWindow", "O&ptions"),
    QT_TRANSLATE_NOOP("EmuMainWindow", "O&FF"),
    QT_TRANSLATE_NOOP("EmuMainWindow", "&ON"),
    QT_TRANSLATE_NOOP("EmuMainWindow", "&Check Play"),
    QT_TRANSLATE_NOOP("EmuMainWindow", "&Self Test"),
    QT_TRANSLATE_NOOP("EmuMainWindow", "Po&wer OFF"),
};
static const uint16 nss_game_buttons[3] = { NSS_BTN_GAME1, NSS_BTN_GAME2, NSS_BTN_GAME3 };

// Cartridge titles go into menu text, where '&' marks a mnemonic.
static QString menuText(const char *s)
{
    return QString::fromUtf8(s ? s : "").replace("&", "&&");
}

// Keeps a menu open when one of its checkable entries is clicked or given
// Enter, so a block of switches can be set without reopening it each time.
class StayOpenMenuFilter : public QObject
{
  public:
    using QObject::QObject;

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        auto menu = qobject_cast<QMenu *>(watched);
        if (!menu)
            return false;

        QAction *action = nullptr;
        if (event->type() == QEvent::MouseButtonRelease)
            action = menu->actionAt(static_cast<QMouseEvent *>(event)->position().toPoint());
        else if (event->type() == QEvent::KeyPress)
        {
            const int key = static_cast<QKeyEvent *>(event)->key();
            if (key == Qt::Key_Return || key == Qt::Key_Enter)
                action = menu->activeAction();
        }

        if (!action || !action->isCheckable() || !action->isEnabled())
            return false;
        action->trigger();
        return true;
    }
};

void EmuMainWindow::createArcadeMenus(QMenu *emulation_menu)
{
    // Super Famicom Box: win32 keeps these rows in its Emulation settings
    // dialog, shown only while the KROM supervisor runs.
    auto sfcbox_menu = new QMenu(tr("Super &Famicom Box"));
    sfcbox_menu->setToolTipsVisible(true);
    auto coin = sfcbox_menu->addAction(tr("&Insert Coin"));
    coin->setToolTip(tr("Drop a 100-yen coin into the box. Play time per coin is set in the attendant menus."));
    connect(coin, &QAction::triggered, [this] { insertCoin(0); });
    auto reset = sfcbox_menu->addAction(tr("&Reset Switch"));
    reset->setToolTip(tr("Front-panel reset: restarts the game in play, or backs out of the game select screens."));
    connect(reset, &QAction::triggered, [this] { sfcboxPressSwitch(SFCBOX_RESET_SWITCH); });
    // Checked while the TV indicator is lit (RF installs only).
    sfcbox_tvgame_action = sfcbox_menu->addAction(tr("&GAME/TV Switch"));
    sfcbox_tvgame_action->setCheckable(true);
    sfcbox_tvgame_action->setToolTip(tr("Switches the TV between the games and broadcast TV. Works only when the "
                                        "attendant menus set the TV connection to RF."));
    connect(sfcbox_tvgame_action, &QAction::triggered, [this] { sfcboxPressSwitch(SFCBOX_TVGAME_SWITCH); });
    sfcbox_menu->addSeparator();

    for (int slot = 0; slot < 2; slot++)
    {
        sfcbox_slot_actions[slot] = sfcbox_menu->addAction(tr("Slot %1: Mount...").arg(slot + 1));
        connect(sfcbox_slot_actions[slot], &QAction::triggered, [this, slot] { sfcboxMountEject(slot); });
    }
    sfcbox_menu->addSeparator();

    auto krom_menu = sfcbox_menu->addMenu(tr("BI&OS"));
    auto krom_group = new QActionGroup(this);
    krom_group->setExclusive(true);
    for (int v = 0; v < 2; v++)
    {
        sfcbox_krom_actions[v] = krom_menu->addAction(v ? tr("v&2.00") : tr("v&1.00"));
        sfcbox_krom_actions[v]->setCheckable(true);
        krom_group->addAction(sfcbox_krom_actions[v]);
        connect(sfcbox_krom_actions[v], &QAction::triggered, [this, v] { sfcboxSetKROMVersion(v + 1); });
    }

    auto keyswitch_menu = sfcbox_menu->addMenu(tr("&Keyswitch"));
    keyswitch_menu->setToolTipsVisible(true);
    auto keyswitch_group = new QActionGroup(this);
    keyswitch_group->setExclusive(true);
    for (int i = 0; i < 6; i++)
    {
        auto a = keyswitch_menu->addAction(tr(sfcbox_keyswitch_names[i]));
        a->setCheckable(true);
        keyswitch_group->addAction(a);
        connect(a, &QAction::triggered, [this, i] { sfcboxSetKeyswitch(i); });
        sfcbox_keyswitch_actions[i] = a;
    }
    keyswitch_menu->menuAction()->setToolTip(
        tr("Options opens the attendant setup menus, Self Test the self-test; OFF/ON/Check Play are play modes; "
           "Power OFF cuts the power and turning back boots the box."));

    auto language_menu = sfcbox_menu->addMenu(tr("OSD &Language"));
    language_menu->setToolTipsVisible(true);
    auto language_group = new QActionGroup(this);
    language_group->setExclusive(true);
    sfcbox_japanese_action = language_menu->addAction(tr("&Japanese"));
    sfcbox_english_action = language_menu->addAction(tr("&English"));
    sfcbox_english_action->setToolTip(
        tr("Translate the supervisor's on-screen text to English. Game text and the game-select "
           "menus are drawn by the games and stay Japanese."));
    for (auto a : { sfcbox_japanese_action, sfcbox_english_action })
    {
        a->setCheckable(true);
        language_group->addAction(a);
        const bool english = (a == sfcbox_english_action);
        connect(a, &QAction::triggered, [this, english] {
            app.config->sfcbox_osd_english = english;
            app.updateSettings();
        });
    }

    sfcbox_backdrop_action = sfcbox_menu->addAction(tr("OSD &Backdrop"));
    sfcbox_backdrop_action->setCheckable(true);
    sfcbox_backdrop_action->setToolTip(
        tr("Draw the supervisor screens over the MB90082 OSD chip's solid background raster "
           "instead of superimposing the text on the SNES video."));
    connect(sfcbox_backdrop_action, &QAction::triggered, [this](bool checked) {
        app.config->sfcbox_osd_backdrop = checked;
        app.updateSettings();
    });
    sfcbox_menu_action = emulation_menu->addMenu(sfcbox_menu);
    sfcbox_menu_action->setVisible(false);

    // Nintendo Super System, laid out as win32's Emulation menu.
    auto nss_menu = new QMenu(tr("&Nintendo Super System"));
    connect(nss_menu->addAction(tr("&Insert Coin")), &QAction::triggered, [this] { insertCoin(0); });
    connect(nss_menu->addAction(tr("Insert Coin (Slot &2)")), &QAction::triggered, [this] { insertCoin(1); });
    connect(nss_menu->addAction(tr("&Service Credit")), &QAction::triggered,
            [this] { nssPulse(NSS_BTN_SERVICE, false); });
    // Service and Restart together open the operator menu.
    connect(nss_menu->addAction(tr("&Operational Guide")), &QAction::triggered,
            [this] { nssPulse(NSS_BTN_SERVICE | NSS_BTN_RESTART, false); });
    nss_menu->addSeparator();

    for (int slot = 0; slot < 3; slot++)
    {
        nss_game_actions[slot] = nss_menu->addAction(tr("Game &%1").arg(slot + 1));
        connect(nss_game_actions[slot], &QAction::triggered, [this, slot] { nssGame(slot); });
    }
    nss_menu->addSeparator();
    for (int slot = 0; slot < 3; slot++)
    {
        nss_eject_actions[slot] = nss_menu->addAction(tr("Slot %1").arg(slot + 1));
        connect(nss_eject_actions[slot], &QAction::triggered, [this, slot] { nssMountEject(slot); });
    }
    nss_menu->addSeparator();

    struct GameOnly { const char *label; uint16 button; };
    static const GameOnly game_only[3] = {
        { QT_TR_NOOP("I&nstructions"), NSS_BTN_INSTRUCTIONS },
        { QT_TR_NOOP("Page &Up"),      NSS_BTN_PAGEUP },
        { QT_TR_NOOP("Page &Down"),    NSS_BTN_PAGEDOWN },
    };
    for (int i = 0; i < 3; i++)
    {
        const uint16 button = game_only[i].button;
        nss_game_only_actions[i] = nss_menu->addAction(tr(game_only[i].label));
        connect(nss_game_only_actions[i], &QAction::triggered, [this, button] { nssPulse(button, true); });
    }
    // Restart also leaves each operator page and adds Free Play credits.
    connect(nss_menu->addAction(tr("&Restart Game")), &QAction::triggered,
            [this] { nssPulse(NSS_BTN_RESTART, false); });
    nss_menu->addSeparator();

    auto dips_menu = new QMenu(tr("Cartridge &DIP Switches"));
    for (int sw = 0; sw < 8; sw++)
    {
        nss_dip_actions[sw] = dips_menu->addAction(tr("Switch &%1").arg(sw + 1));
        nss_dip_actions[sw]->setCheckable(true);
        connect(nss_dip_actions[sw], &QAction::triggered, [this, sw] { nssToggleDip(sw); });
    }
    dips_menu->installEventFilter(new StayOpenMenuFilter(dips_menu));
    nss_dips_action = nss_menu->addMenu(dips_menu);

    nss_menu_action = emulation_menu->addMenu(nss_menu);
    nss_menu_action->setVisible(false);

    // Event carts: win32's Emulation dialog rows, named for the loaded board.
    auto event_menu = new QMenu(tr("&PowerFest '94"));
    event_menu->setToolTipsVisible(true);
    auto minutes_menu = event_menu->addMenu(tr("Time &Limit"));
    minutes_menu->menuAction()->setToolTip(
        tr("Session length, set on the board's DIP switches. Takes effect immediately, even mid-session."));
    auto minutes_group = new QActionGroup(this);
    for (int m = 3; m <= 18; m++)
    {
        auto a = minutes_menu->addAction(tr("%1 minutes").arg(m));
        a->setCheckable(true);
        minutes_group->addAction(a);
        connect(a, &QAction::triggered, [this, m] { setEventTimer(m, -1); });
        event_minutes_actions[m - 3] = a;
    }
    auto display_menu = event_menu->addMenu(tr("Timer &Display"));
    auto display_group = new QActionGroup(this);
    static const char *display_names[3] = {
        QT_TR_NOOP("&None"), QT_TR_NOOP("On &Screen"), QT_TR_NOOP("&Window Title")
    };
    for (int d = 0; d < 3; d++)
    {
        auto a = display_menu->addAction(tr(display_names[d]));
        a->setCheckable(true);
        display_group->addAction(a);
        connect(a, &QAction::triggered, [this, d] { setEventTimer(-1, d); });
        event_display_actions[d] = a;
    }
    event_menu_action = emulation_menu->addMenu(event_menu);
    event_menu_action->setVisible(false);

    connect(emulation_menu, &QMenu::aboutToShow, this, &EmuMainWindow::refreshArcadeMenus);

    connect(&event_title_timer, &QTimer::timeout, this, &EmuMainWindow::updateEventTitle);
    event_title_timer.start(500);
}

void EmuMainWindow::setEventTimer(int minutes, int display)
{
    const bool cc92 = (PF94.board == EVENT_BOARD_CC92);
    auto &config = *app.config;
    if (minutes >= 0)
        (cc92 ? config.cc92_timer_minutes : config.pf94_timer_minutes) = minutes;
    if (display >= 0)
        (cc92 ? config.cc92_timer_display : config.pf94_timer_display) = display;
    app.updateSettings();

    // A new limit reaches a session already under way.
    if (minutes >= 0)
        app.emu_thread->runOnThread([minutes] {
            if (PF94.active)
                PF94.timerFrames = minutes * 60 * (Settings.PAL ? 50 : 60);
        });
    updateEventTitle();
}

void EmuMainWindow::updateEventTitle()
{
    // The Super Famicom Box swaps games under the SNES, and whether the game on
    // screen runs its chip, and how, changes with that or a state saved under
    // the HLE; the title follows both.
    static std::string box_title;
    static int         title_chip = -1;
    const int          chip = S9xEnhancedChip();
    if (app.isCoreActive() && ((SFCBox.Active && box_title != S9xSFCBoxTitle()) || chip != title_chip))
    {
        box_title  = SFCBox.Active ? S9xSFCBoxTitle() : "";
        title_chip = chip;
        updateWindowTitle();   // comes back here with the new base
        return;
    }

    // The countdown rides on whatever title is up, so Kaillera's survives.
    QString suffix;
    if (app.isCoreActive() && PF94.active && S9xEventTimerDisplay() == 2)
    {
        int secs = -1;   // counts the emulation thread's frames
        app.emu_thread->runOnThread([&] { secs = S9xPF94TimeRemaining(); }, true);
        if (secs >= 0)
            suffix = QString::asprintf(" (%02d:%02d)", secs / 60, secs % 60);
    }
    const QString shown = windowTitle();
    QString title = shown;
    if (!event_title_suffix.isEmpty() && title.endsWith(event_title_suffix))
        title.chop(event_title_suffix.size());
    event_title_suffix = suffix;
    if (title + suffix != shown)
        setWindowTitle(title + suffix);
}

void EmuMainWindow::refreshArcadeMenus()
{
    const bool box = app.isCoreActive() && SFCBox.Active;
    sfcbox_menu_action->setVisible(box);
    if (box)
    {
        for (int i = 0; i < 6; i++)
            sfcbox_keyswitch_actions[i]->setChecked(sfcbox_keyswitch_map[i] == SFCBox.Keyswitch);
        sfcbox_backdrop_action->setChecked(app.config->sfcbox_osd_backdrop);
        sfcbox_japanese_action->setChecked(!app.config->sfcbox_osd_english);
        sfcbox_english_action->setChecked(app.config->sfcbox_osd_english);
        sfcbox_tvgame_action->setChecked(S9xSFCBoxTVMode());

        for (int slot = 0; slot < 2; slot++)
            sfcbox_slot_actions[slot]->setText(SFCBox.SlotPresent[slot]
                ? tr("Slot %1: Eject (%2)").arg(slot + 1).arg(menuText(S9xSFCBoxSlotName(slot)))
                : tr("Slot %1: Mount...").arg(slot + 1));

        // A KROM file with one version only boots that one, and the choice follows it.
        const uint8 krom = S9xSFCBoxResolveKROMVersion();
        const uint8 have = S9xSFCBoxKROMVersions();
        app.config->sfcbox_krom_version = krom;
        for (int v = 0; v < 2; v++)
        {
            sfcbox_krom_actions[v]->setChecked(krom == v + 1);
            sfcbox_krom_actions[v]->setEnabled(have & (1 << v));
        }
    }

    const bool event_cart = app.isCoreActive() && PF94.active;
    event_menu_action->setVisible(event_cart);
    if (event_cart)
    {
        event_menu_action->setText(PF94.board == EVENT_BOARD_CC92 ? tr("&Campus Challenge '92")
                                                                  : tr("&PowerFest '94"));
        event_minutes_actions[S9xEventTimerMinutes() - 3]->setChecked(true);
        event_display_actions[S9xEventTimerDisplay()]->setChecked(true);
    }

    const bool nss = app.isCoreActive() && NSS.Active;
    nss_menu_action->setVisible(nss);
    if (!nss)
        return;

    const bool running = S9xNSSGameRunning();
    for (int slot = 0; slot < 3; slot++)
    {
        const bool present = S9xNSSSlotPresent(slot);
        // The supervisor ignores the game buttons while a paid game runs.
        nss_game_actions[slot]->setText(present
            ? tr("Game &%1 (%2)").arg(slot + 1).arg(menuText(S9xNSSSlotName(slot)))
            : tr("Game &%1").arg(slot + 1));
        nss_game_actions[slot]->setEnabled(!running);

        nss_eject_actions[slot]->setText(present
            ? tr("Slot %1: Eject (%2)").arg(slot + 1).arg(menuText(S9xNSSSlotName(slot)))
            : tr("Slot %1: Mount...").arg(slot + 1));
        // The cabinet keeps its last cartridge.
        nss_eject_actions[slot]->setEnabled(!present || S9xNSSCanEject(slot));
    }

    for (auto a : nss_game_only_actions)
        a->setEnabled(running);

    const char *label0 = S9xNSSDipSwitchLabel(0);
    nss_dips_action->setText(label0 ? tr("Cartridge &DIP Switches")
                                    : tr("Cartridge &DIP Switches (none on this board)"));
    nss_dips_action->setEnabled(label0 != nullptr);
    refreshNSSDips();
}

// Each switch is named for what the cartridge in play does with it, in its
// current position, so both switches of a pair read as the one setting.
void EmuMainWindow::refreshNSSDips()
{
    for (int sw = 0; sw < 8; sw++)
    {
        const char *label = S9xNSSDipSwitchLabel(sw);
        nss_dip_actions[sw]->setText((label && *label)
            ? tr("Switch &%1 - %2").arg(sw + 1).arg(menuText(label))
            : tr("Switch &%1").arg(sw + 1));
        nss_dip_actions[sw]->setChecked(app.config->nss_dip_switches & (1 << sw));
    }
}

void EmuMainWindow::insertCoin(int slot)
{
    // One coin key serves whichever supervisor is running.
    app.emu_thread->runOnThread([slot] {
        if (slot == 0 && SFCBox.Active)
            S9xSFCBoxInsertCoin();
        else if (NSS.Active)
            S9xNSSInsertCoin(slot);
        else
            return;
        S9xSetInfoString("Coin inserted");
    });
}

void EmuMainWindow::sfcboxSetKeyswitch(int panel_pos)
{
    if (!app.isCoreActive() || !SFCBox.Active)
        return;
    // A real key stays where it was left: the next power-on starts there
    // (never at Power OFF, which would leave the box dark at startup).
    if (sfcbox_keyswitch_map[panel_pos] != SFCBOX_KEY_POWER_OFF)
        app.config->sfcbox_keyswitch = sfcbox_keyswitch_map[panel_pos];
    app.emu_thread->runOnThread([panel_pos] {
        if (!SFCBox.Active)
            return;
        static const char *names[6] = { "Options", "OFF", "ON", "Check Play", "Self Test", "Power OFF" };
        // Only leaving Power OFF needs a reset: the box boots from cold.
        if (S9xSFCBoxTurnKey(sfcbox_keyswitch_map[panel_pos]))
            S9xReset();
        S9xSetInfoString((std::string("SFC-Box keyswitch: ") + names[panel_pos]).c_str());
    });
}

void EmuMainWindow::sfcboxPressSwitch(int sw)
{
    app.emu_thread->runOnThread([sw] {
        if (SFCBox.Active)
            S9xSFCBoxPressSwitch(sw);
    });
}

// Loads the box again, which picks up the slot and BIOS choices.
bool EmuMainWindow::sfcboxReload()
{
    const std::string path = app.getROMFilename();
    return !path.empty() && openFile(path);
}

void EmuMainWindow::sfcboxSetKROMVersion(int version)
{
    if (!app.isCoreActive() || !SFCBox.Active)
        return;
    const bool changed = (app.config->sfcbox_krom_version != version);
    app.config->sfcbox_krom_version = version;
    if (changed)
        sfcboxReload();
}

void EmuMainWindow::sfcboxMountEject(int slot)
{
    if (!app.isCoreActive() || !SFCBox.Active)
        return;

    // A filled slot gives up its cartridge; the real box then shows its error.
    if (SFCBox.SlotPresent[slot])
    {
        S9xSFCBoxSetSlot(slot, app.getROMFilename().c_str(), "");
        if (sfcboxReload())
            app.emu_thread->runOnThread([slot] { S9xSetInfoString(slot ? "Slot 2 ejected" : "Slot 1 ejected"); });
        return;
    }

    app.pause();
    QFileDialog dialog(this, tr("Super Famicom Box - cartridge for slot %1").arg(slot + 1));
    dialog.setFileMode(QFileDialog::ExistingFile);
    dialog.setNameFilters({ tr("SFC-Box Cartridges (*.zip *.sfc *.bin)"), tr("All Files (*)") });
    const bool picked = dialog.exec() && !dialog.selectedFiles().empty();
    app.unpause();
    if (!picked)
        return;

    const std::string path = dialog.selectedFiles()[0].toStdString();
    std::vector<uint8> carts[2];
    bool fits = false;
    if (S9xSFCBoxReadCarts(path.c_str(), carts) > 0)
        for (int c = 0; c < 2; c++)
            if (!carts[c].empty() && (S9xSFCBoxIsMainCart(carts[c].data()) != 0) == (slot == 0))
                fits = true;
    if (!fits)
    {
        QMessageBox::warning(this, tr("Super Famicom Box"),
            slot ? tr("That is not a Super Famicom Box slot 2 cartridge (PSS-62, PSS-63 or PSS-64).")
                 : tr("That is not a Super Famicom Box slot 1 cartridge (PSS-61)."));
        return;
    }
    S9xSFCBoxSetSlot(slot, app.getROMFilename().c_str(), path.c_str());
    if (sfcboxReload())
        app.emu_thread->runOnThread([slot] {
            S9xSetInfoString(("Slot " + std::to_string(slot + 1) + ": " + S9xSFCBoxSlotName(slot)).c_str());
        });
}

void EmuMainWindow::nssPulse(uint16_t buttons, bool game_only)
{
    // Instructions and the paging keys act on the paid game only.
    app.emu_thread->runOnThread([buttons, game_only] {
        if (!NSS.Active || (game_only && !S9xNSSGameRunning()))
            return;
        S9xNSSPulseButton(buttons);
    });
}

void EmuMainWindow::nssGame(int slot)
{
    // Only ever a panel button, filled socket or not: the operator pages
    // use all three as page keys. Cartridges go in via Mount/Eject.
    if (!app.isCoreActive() || !NSS.Active || S9xNSSGameRunning())
        return;
    nssPulse(nss_game_buttons[slot], false);
}

void EmuMainWindow::nssMountEject(int slot)
{
    if (!app.isCoreActive() || !NSS.Active)
        return;

    // A filled socket gives up its cartridge; an empty one takes a
    // cartridge, which is a file to pick.
    if (S9xNSSSlotPresent(slot))
    {
        app.emu_thread->runOnThread([slot] {
            if (NSS.Active && S9xNSSCanEject(slot))
                S9xNSSEjectCart(slot);
        });
        return;
    }

    app.pause();
    QFileDialog dialog(this, tr("Nintendo Super System - cartridge for slot %1").arg(slot + 1));
    dialog.setFileMode(QFileDialog::ExistingFile);
    dialog.setNameFilters({ tr("NSS Cartridges (*.zip *.bin *.sfc)"), tr("All Files (*)") });
    if (dialog.exec() && !dialog.selectedFiles().empty())
    {
        const std::string filename = dialog.selectedFiles()[0].toStdString();
        bool inserted = false;
        app.emu_thread->runOnThread([&] {
            inserted = S9xNSSInsertCart(slot, filename.c_str());
            if (inserted)
                S9xSetInfoString(("Slot " + std::to_string(slot + 1) + ": " + S9xNSSSlotName(slot)).c_str());
        }, true);
        if (!inserted)
            QMessageBox::warning(this, tr("Nintendo Super System"),
                tr("That is not a Nintendo Super System cartridge, or the same game is already in another slot."));
    }
    app.unpause();
}

void EmuMainWindow::nssToggleDip(int sw)
{
    // The DIP block the game reads at $4100; the menu names each switch.
    app.config->nss_dip_switches = (app.config->nss_dip_switches ^ (1 << sw)) & 0xff;
    const uint8 dips = (uint8)app.config->nss_dip_switches;
    // Waits for the core, so the relabelled pair reads the new position
    // while the menu stays open.
    app.emu_thread->runOnThread([dips] {
        Settings.NSSDipSwitches = dips;
        NSS.DipSwitches = dips;
    }, true);
    refreshNSSDips();
}

void EmuMainWindow::updateBarcodeActions()
{
    const S9xBarcodeReader reader = S9xBarcodeReaderFor(app.isCoreActive());
    const bool reads = S9xBarcodeReaderGameReads(reader);
    barcode_connect_action->setChecked(S9xBarcodeReaderConnected());
    barcode_connect_action->setEnabled(reader != S9X_BARCODE_NONE);
    barcode_scan_action->setEnabled(reads);
    // Use Last Barcode Again: Connect on, and a code scanned before.
    barcode_rescan_action->setEnabled(reads && S9xBarcodeReaderConnected() && *S9xBarcodeReaderLastCode(reader));
}

void EmuMainWindow::barcodeShortcut(const std::string &name)
{
    updateBarcodeActions();
    QAction *action = name == "BarcodeConnect" ? barcode_connect_action
                    : name == "BarcodeScan"    ? barcode_scan_action
                    : name == "BarcodeRescan"  ? barcode_rescan_action
                                               : nullptr;
    if (action && action->isEnabled())
        action->trigger();
}

bool EmuMainWindow::arcadeShortcut(const std::string &name)
{
    static const char *keyswitch_keys[5] = {
        "SFCBoxKeyswitch1", "SFCBoxKeyswitchOFF", "SFCBoxKeyswitchON",
        "SFCBoxKeyswitch2", "SFCBoxKeyswitch3"
    };
    static const char *game_keys[3] = { "NSSGame1", "NSSGame2", "NSSGame3" };
    static const char *mount_keys[3] = { "NSSMountEject1", "NSSMountEject2", "NSSMountEject3" };

    if (name == "InsertCoin")
        insertCoin(0);
    else if (name == "NSSCoin2")
        insertCoin(1);
    else if (name == "NSSService")
        nssPulse(NSS_BTN_SERVICE, false);
    else if (name == "NSSInstructions")
        nssPulse(NSS_BTN_INSTRUCTIONS, true);
    else if (name == "NSSPageUp")
        nssPulse(NSS_BTN_PAGEUP, true);
    else if (name == "NSSPageDown")
        nssPulse(NSS_BTN_PAGEDOWN, true);
    else if (name == "NSSRestart")
        nssPulse(NSS_BTN_RESTART, false);
    else if (name == "SFCBoxReset")
        sfcboxPressSwitch(SFCBOX_RESET_SWITCH);
    else if (name == "SFCBoxTVGame")
        sfcboxPressSwitch(SFCBOX_TVGAME_SWITCH);
    else if (name == "SFCBoxMountEject1")
        sfcboxMountEject(0);
    else if (name == "SFCBoxMountEject2")
        sfcboxMountEject(1);
    else if (name == "SFCBoxPowerOff")
        sfcboxSetKeyswitch(5);   // the menu's Power OFF entry
    else
    {
        for (int i = 0; i < 5; i++)
            if (name == keyswitch_keys[i])
            {
                sfcboxSetKeyswitch(i);
                return true;
            }
        for (int i = 0; i < 3; i++)
            if (name == game_keys[i])
            {
                nssGame(i);
                return true;
            }
        for (int i = 0; i < 3; i++)
            if (name == mount_keys[i])
            {
                nssMountEject(i);
                return true;
            }
        return false;
    }
    return true;
}

void EmuMainWindow::refreshSuperDiscMenu()
{
    if (!superdisc_menu_action)
        return;

    superdisc_menu_action->setVisible(Settings.SuperDisc);
    if (!Settings.SuperDisc)
        return;

    // One disc at a time: Insert waits for the tray to be emptied.
    const bool has_disc = S9xSuperDiscHasDisc();
    superdisc_insert_action->setEnabled(!has_disc);
    superdisc_eject_action->setEnabled(has_disc);
}

void EmuMainWindow::superDiscInsert()
{
    if (!Settings.SuperDisc || S9xSuperDiscHasDisc())
        return;

    app.pause();

    QFileDialog dialog(this, tr("Super Disc - insert disc"));
    dialog.setFileMode(QFileDialog::ExistingFile);
    dialog.setDirectory(QString::fromStdString(app.config->last_rom_folder));
    dialog.setNameFilters({ tr("CD Images (*.cue *.iso *.bin)"), tr("All Files (*)") });

    if (dialog.exec() && !dialog.selectedFiles().empty())
    {
        auto filename = dialog.selectedFiles()[0].toStdString();
        if (app.superDiscInsert(filename))
            app.emu_thread->runOnThread([] { S9xSetInfoString("Disc inserted"); });
        else
            QMessageBox::warning(this, tr("Super Disc"), tr("That file is not a readable CD image."));
    }

    updateWindowTitle();
    app.unpause();
}

void EmuMainWindow::superDiscEject()
{
    if (!Settings.SuperDisc || !S9xSuperDiscHasDisc())
        return;

    // A disc game can't run on without its disc: the eject resets back to
    // the BIOS home screen, which then reports the open tray.
    app.superDiscEject();
    app.emu_thread->runOnThread([] { S9xSetInfoString("Disc ejected"); });
    updateWindowTitle();
}

void EmuMainWindow::superDiscDebugMenu()
{
    if (!Settings.SuperDisc)
        return;

    app.superDiscDebugMenu();
    app.emu_thread->runOnThread([] { S9xSetInfoString("Debug menu"); });
}

// Super Disc and Super Famicom Box sessions name the machine and what's in it,
// any other cart its file, tagged while a DSP or Cx4 runs from its dump.
void EmuMainWindow::updateWindowTitle()
{
#ifdef KAILLERA_SUPPORT
    if (KailleraServerIsRunning())
        return;
#endif
    QString name;
    const bool active = app.isCoreActive();
    // The cart's file and header are the emulation thread's Memory.
    app.emu_thread->runOnThread([&] {
        // The game on screen runs a DSP or Cx4 as the chip, native or its dump, not the HLE.
        const char *chip = S9xEnhancedChipTag();
        if (Settings.SuperDisc)
            name = QString::fromUtf8(S9xSuperDiscTitle());
        else if (active && SFCBox.Active)
            name = QString::fromUtf8(S9xSFCBoxTitle()) + chip;
        else if (active && Settings.RP2040Cart)
            name = QString::fromUtf8(S9xRP2040CartTitle());
        else if (active && !Memory.ROMFilename.empty())
            name = QString::fromStdString(S9xBasenameNoExt(Memory.ROMFilename)) + chip;
    }, true);
    event_title_suffix.clear();
    if (!name.isEmpty())
        setWindowTitle(QString("%1 - SuperSnes9x %2").arg(name).arg(VERSION_DISPLAY));
    else
        setWindowTitle(QString("SuperSnes9x %1").arg(VERSION_DISPLAY));
    updateEventTitle();   // put the session-timer countdown back
}

// File->Choose Icon: the four bundled logos, 1-4 like win32's Window:Icon.
static const int logo_sizes[] = { 16, 24, 32, 48, 64, 128, 256 };
static const char *launcher_icon_name = "snes9x"; // Icon= of super-snes9x-qt.desktop

static int clampLogoIndex(int n)
{
    return (n < 1 || n > 4) ? 1 : n;
}

QIcon EmuMainWindow::logoIcon(int index)
{
    QIcon icon;
    for (int size : logo_sizes)
        icon.addFile(QString(":/icons/logos/logo%1_%2.png").arg(clampLogoIndex(index)).arg(size),
                     QSize(size, size));
    return icon;
}

void EmuMainWindow::applyWindowIcon()
{
    int index = clampLogoIndex(app.config->window_icon);
    // Icon 1 is the stock look, so an icon theme that ships its own snes9x
    // icon still wins there, as it always has.
    QIcon icon = index == 1 ? QIcon::fromTheme("snes9x", QIcon(":/icons/snes9x.svg")) : logoIcon(index);
    setWindowIcon(icon);
    qApp->setWindowIcon(icon); // the tools' windows, open or not
}

void EmuMainWindow::chooseWindowIcon(int index)
{
    index = clampLogoIndex(index);
    if (index == clampLogoIndex(app.config->window_icon))
        return;
    app.config->window_icon = index;
    applyWindowIcon();
    app.config->saveFile(EmuConfig::findConfigFile());
    if (app.config->write_icon_to_launcher)
        syncLauncherIcon();
}

void EmuMainWindow::setWriteIconToLauncher(bool enabled)
{
    app.config->write_icon_to_launcher = enabled;
    app.config->saveFile(EmuConfig::findConfigFile());
    syncLauncherIcon();
}

// The Linux stand-in for win32 rewriting the .exe icon: put the chosen logo
// into the user's icon theme (or take it out again when the option is off) so
// the launcher, dock and task bar follow the window.
void EmuMainWindow::syncLauncherIcon()
{
#if defined(Q_OS_UNIX) && !defined(Q_OS_DARWIN)
    // What the shipped super-snes9x-qt.desktop says, for the entry written
    // when the program is not installed.
    static const XdgAppIcon::DesktopEntry entry = {
        "super-snes9x-qt", "Super Snes9x", "A Super Nintendo emulator", "Game;Emulator;",
        "application/vnd.nintendo.snes.rom;application/x-snes-rom;application/x-gameboy-rom;"
        "application/x-gameboy-color-rom;"
    };
    std::string error;
    bool ok;
    if (!app.config->write_icon_to_launcher)
    {
        ok = XdgAppIcon::Restore(launcher_icon_name, entry, error);
    }
    else
    {
        int index = clampLogoIndex(app.config->window_icon);
        std::vector<XdgAppIcon::Image> images;
        for (int size : logo_sizes)
        {
            QFile file(QString(":/icons/logos/logo%1_%2.png").arg(index).arg(size));
            if (!file.open(QIODevice::ReadOnly))
                continue;
            QByteArray png = file.readAll();
            images.push_back({ size, std::vector<uint8_t>(png.begin(), png.end()) });
        }
        ok = XdgAppIcon::Install(launcher_icon_name, images, entry, error);
    }
    if (!ok)
        QMessageBox::warning(this, tr("Choose Icon"),
                             tr("Couldn't update the launcher icon.\n\n%1").arg(QString::fromStdString(error)));
#endif
}

// Devices that leave Joypad #1 in port 1 and take port 2: their items toggle,
// and Use SNES Joypad(s) stays checked with them.
static const char *port2DeviceName(int configuration)
{
    switch (configuration)
    {
    case EmuConfig::eMouseSwapped:   return "SNES Mouse";
    case EmuConfig::eSuperScope:     return "Super Scope";
    case EmuConfig::eMultitap5:      return "Super Multitap";
    case EmuConfig::eJustifier:      return "Konami Justifier";
    case EmuConfig::eDualJustifiers: return "Dual Justifiers";
    case EmuConfig::eMacsRifle:      return "M.A.C.S. Rifle";
    case EmuConfig::ePachinko:       return "Sunsoft Pachinko";
    }
    return nullptr;
}

static bool port2Device(int configuration)
{
    return port2DeviceName(configuration) != nullptr;
}

void EmuMainWindow::createWidgets()
{
    setWindowTitle(QString("SuperSnes9x %1").arg(VERSION_DISPLAY));
    applyWindowIcon();

#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(winId());
    DWM_WINDOW_CORNER_PREFERENCE cornerPref = DWMWCP_DONOTROUND;
    DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &cornerPref,
                          sizeof(cornerPref));
#endif

    auto iconset = app.iconPrefix();

    // File menu
    auto file_menu = new QMenu(tr("&File"));
    auto open_item = file_menu->addAction(QIcon(iconset + "open.svg"), tr("&Open File..."));
    connect(open_item, &QAction::triggered, this, [&] {
        openFile();
    });
    // File->Recent Games submenu, named as on win32
    recent_menu = new QMenu(tr("Recent &Games"));
    file_menu->addMenu(recent_menu);
    populateRecentlyUsed();

    file_menu->addSeparator();

    // File->Load/Save State submenus
    load_state_menu = new QMenu(tr("&Load State"));
    save_state_menu = new QMenu(tr("&Save State"));
    // One submenu per bank, each holding one item per slot, as on win32.
    for (int bank = 0; bank < EmuConfig::num_save_banks; bank++)
    {
        auto load_bank_menu = load_state_menu->addMenu(tr("Bank &%1").arg(bank));
        auto save_bank_menu = save_state_menu->addMenu(tr("Bank &%1").arg(bank));

        for (int slot = 0; slot < EmuConfig::save_slots_per_bank; slot++)
        {
            int index = bank * EmuConfig::save_slots_per_bank + slot;

            auto action = load_bank_menu->addAction(tr("Slot &%1").arg(slot));
            connect(action, &QAction::triggered, [&, index] {
                app.loadState(index);
            });
            core_actions.push_back(action);

            action = save_bank_menu->addAction(tr("Slot &%1").arg(slot));
            connect(action, &QAction::triggered, [&, index] {
                app.saveState(index);
            });
            core_actions.push_back(action);
        }
    }

    load_state_menu->addSeparator();

    auto load_state_file_item = load_state_menu->addAction(QIcon(iconset + "open.svg"), tr("From &File..."));
    connect(load_state_file_item, &QAction::triggered, [&] {
        this->chooseState(false);
    });
    core_actions.push_back(load_state_file_item);

    load_state_menu->addSeparator();

    auto load_state_undo_item = load_state_menu->addAction(QIcon(iconset + "refresh.svg"), tr("&Undo Load State"));
    connect(load_state_undo_item, &QAction::triggered, [&] {
        app.loadUndoState();
    });
    core_actions.push_back(load_state_undo_item);

    file_menu->addMenu(load_state_menu);

    save_state_menu->addSeparator();
    auto save_state_file_item = save_state_menu->addAction(QIcon(iconset + "save.svg"), tr("To &File..."));
    connect(save_state_file_item, &QAction::triggered, [&] {
        this->chooseState(true);
    });
    core_actions.push_back(save_state_file_item);
    file_menu->addMenu(save_state_menu);

    auto save_preview_item = file_menu->addAction(tr("Sa&ve with Preview..."));
    connect(save_preview_item, &QAction::triggered, [&] {
        this->statePreviewDialog(true);
    });
    core_actions.push_back(save_preview_item);

    auto load_preview_item = file_menu->addAction(tr("Loa&d with Preview..."));
    connect(load_preview_item, &QAction::triggered, [&] {
        this->statePreviewDialog(false);
    });
    core_actions.push_back(load_preview_item);

    file_menu->addSeparator();

    // File->Save Other submenu: the dialog-less exports from the win32 File menu.
    auto save_other_menu = new QMenu(tr("Save Ot&her"), file_menu);

    auto save_spc_item = save_other_menu->addAction(tr("Save &SPC Data"));
    connect(save_spc_item, &QAction::triggered, [&] {
        app.saveSPC();
    });
    core_actions.push_back(save_spc_item);

    auto save_screenshot_item = save_other_menu->addAction(tr("Save S&creenshot"));
    connect(save_screenshot_item, &QAction::triggered, [&] {
        app.takeScreenshot();
    });
    core_actions.push_back(save_screenshot_item);

    auto save_sram_item = save_other_menu->addAction(tr("Save S-&RAM Data"));
    connect(save_sram_item, &QAction::triggered, [&] {
        app.saveSRAM();
    });
    core_actions.push_back(save_sram_item);

    auto save_mempack_item = save_other_menu->addAction(tr("Save &Memory Pack"));
    connect(save_mempack_item, &QAction::triggered, [&] {
        app.saveMemoryPack();
    });
    core_actions.push_back(save_mempack_item);
    // Only BS-X and Sufami-style multicarts carry a memory pack, so re-check
    // each time the submenu opens (the game may have changed since).
    connect(save_other_menu, &QMenu::aboutToShow, this, [this, save_mempack_item] {
        save_mempack_item->setEnabled(app.isCoreActive() && app.hasMemoryPack());
    });

    file_menu->addMenu(save_other_menu);

    auto bios_manager_item = file_menu->addAction(tr("&BIOS Manager..."));
    connect(bios_manager_item, &QAction::triggered, this, [this] {
        openBiosManager();
    });

    file_menu->addSeparator();

    // win32's movie items: play back or record an input movie (.smv).
    auto movie_play_item = file_menu->addAction(tr("Movie &Play..."));
    connect(movie_play_item, &QAction::triggered, [&] {
        playMovieDialog();
    });
    core_actions.push_back(movie_play_item);

    auto movie_record_item = file_menu->addAction(tr("Movie &Record..."));
    connect(movie_record_item, &QAction::triggered, [&] {
        recordMovieDialog();
    });
    core_actions.push_back(movie_record_item);

    movie_stop_action = file_menu->addAction(tr("Movie &Stop"));
    connect(movie_stop_action, &QAction::triggered, [&] {
        app.stopMovie();
    });
    core_actions.push_back(movie_stop_action);

    file_menu->addSeparator();

    // One item that starts or stops, relabelled like win32's.
    avi_recording_action = file_menu->addAction(tr("Start &AVI Recording..."));
    connect(avi_recording_action, &QAction::triggered, [&] {
        toggleAVIRecording();
    });
    core_actions.push_back(avi_recording_action);

    connect(file_menu, &QMenu::aboutToShow, this, [this] {
        movie_stop_action->setEnabled(app.isCoreActive() && app.isMovieActive());
        avi_recording_action->setText(app.isAVIRecording() ? tr("Stop &AVI Recording")
                                                            : tr("Start &AVI Recording..."));
    });

    file_menu->addSeparator();

    // win32's File->Choose Icon: one of four bundled logos for the window and
    // task bar. There is no .exe icon to rewrite on Linux, so the launcher
    // item writes the logo into the user's icon theme instead.
    auto icon_menu = new QMenu(tr("Choose &Icon"), file_menu);
    auto icon_group = new QActionGroup(icon_menu);
    std::vector<QAction *> icon_actions;
    for (int i = 1; i <= 4; i++)
    {
        auto action = icon_menu->addAction(logoIcon(i), tr("Icon &%1").arg(i));
        action->setCheckable(true);
        action->setActionGroup(icon_group);
        connect(action, &QAction::triggered, this, [this, i] { chooseWindowIcon(i); });
        icon_actions.push_back(action);
    }
    QAction *launcher_action = nullptr;
#if defined(Q_OS_UNIX) && !defined(Q_OS_DARWIN)
    icon_menu->addSeparator();
    launcher_action = icon_menu->addAction(tr("Apply to &Launcher Icon"));
    launcher_action->setCheckable(true);
    connect(launcher_action, &QAction::triggered, this, [this](bool checked) {
        setWriteIconToLauncher(checked);
    });
#endif
    connect(icon_menu, &QMenu::aboutToShow, this, [this, icon_actions, launcher_action] {
        icon_actions[clampLogoIndex(app.config->window_icon) - 1]->setChecked(true);
        if (launcher_action)
            launcher_action->setChecked(app.config->write_icon_to_launcher);
    });
    file_menu->addMenu(icon_menu);
    file_menu->addSeparator();

    auto languages = EmuPoTranslator::availableLanguages();
    if (languages.size() > 1)
    {
        auto language_menu = new QMenu(tr("&Language"), file_menu);
        auto language_group = new QActionGroup(language_menu);
        for (const auto &lang : languages)
        {
            QString code = lang.code;
            auto action = language_menu->addAction(lang.name);
            action->setCheckable(true);
            action->setActionGroup(language_group);
            action->setChecked(code.toStdString() == app.config->language);
            connect(action, &QAction::triggered, this, [this, code] {
                app.config->language = code.toStdString();
                app.config->saveFile(EmuConfig::findConfigFile());
                QMessageBox::information(
                    this, tr("Language"),
                    tr("The language change will take effect after you restart SuperSnes9x."));
            });
        }
        file_menu->addMenu(language_menu);
        file_menu->addSeparator();
    }

    auto exit_item = new QAction(QIcon(iconset + "exit.svg"), tr("E&xit"));
    connect(exit_item, &QAction::triggered, this, [&](bool checked) {
        close();
    });

    file_menu->addAction(exit_item);
    menuBar()->addMenu(file_menu);

    // Emulation Menu
    auto emulation_menu = new QMenu(tr("&Emulation"));

    auto run_item = emulation_menu->addAction(tr("&Run"));
    connect(run_item, &QAction::triggered, [&] {
        if (manual_pause)
        {
            manual_pause = false;
            app.unpause();
        }
    });
    core_actions.push_back(run_item);

    auto pause_item = emulation_menu->addAction(QIcon(iconset + "pause.svg"), tr("&Pause"));
    connect(pause_item, &QAction::triggered, [&] {
        if (!manual_pause)
        {
            manual_pause = true;
            app.pause();
        }
    });
    core_actions.push_back(pause_item);

    emulation_menu->addSeparator();

    auto reset_item = emulation_menu->addAction(QIcon(iconset + "refresh.svg"), tr("Rese&t"));
    connect(reset_item, &QAction::triggered, [&] {
        app.reset();
        if (manual_pause)
        {
            manual_pause = false;
            app.unpause();
        }
    });
    core_actions.push_back(reset_item);

    auto hard_reset_item = emulation_menu->addAction(QIcon(iconset + "reset.svg"), tr("&Hard Reset"));
    connect(hard_reset_item, &QAction::triggered, [&] {
        powerCycle();
        if (manual_pause)
        {
            manual_pause = false;
            app.unpause();
        }
    });
    core_actions.push_back(hard_reset_item);

    emulation_menu->addSeparator();

    auto run_ahead_menu = new QMenu(tr("Run &Ahead"));
    auto run_ahead_group = new QActionGroup(this);
    run_ahead_group->setExclusive(true);
    std::vector<QAction *> run_ahead_actions;
    for (int i = 0; i <= 4; i++)
    {
        auto action = run_ahead_menu->addAction(
            i == 0 ? tr("&0 (off)") :
            i == 1 ? tr("&1 frame") :
                     tr("&%1 frames").arg(i));
        action->setCheckable(true);
        run_ahead_group->addAction(action);
        connect(action, &QAction::triggered, [&, i] {
            app.config->run_ahead_frames = i;
            app.updateSettings();
        });
        run_ahead_actions.push_back(action);
    }
    core_actions.push_back(emulation_menu->addMenu(run_ahead_menu));
    // The Emulation settings panel can also change the value, so sync the
    // check state whenever the menu opens.
    connect(emulation_menu, &QMenu::aboutToShow, this, [this, run_ahead_actions] {
        int n = app.config->run_ahead_frames;
        n = n < 0 ? 0 : (n > 4 ? 4 : n);
        run_ahead_actions[n]->setChecked(true);
    });

    // Which console GB content runs on. Its BIOS is used when one is assigned
    // and skipped when not, so there is nothing else to pick here.
    bios_menu = new QMenu(tr("Game &Boy Model"));
    auto bios_group = new QActionGroup(this);
    bios_group->setExclusive(true);
    int prev_group = -1;
    for (int n = 0; n < S9xGBBootPolicyMenuCount; n++)
    {
        const int i     = S9xGBBootPolicyMenuOrder[n];
        const int group = S9xGBBootPolicyGroup(i);
        if (prev_group >= 0 && group != prev_group)
            bios_menu->addSeparator();
        prev_group = group;

        QAction *a = bios_menu->addAction(tr(S9xGBBootPolicyName(i)));
        a->setCheckable(true);
        bios_group->addAction(a);
        bios_policy_actions[i] = a;
        connect(a, &QAction::triggered, [this, i] { setGBBootPolicy(i); });
    }
    bios_policy_actions[S9X_GBBOOT_GBC]->setToolTip(
        tr("Colorizes Game Boy Color carts. Mono-only carts are experimental — "
           "DMG-compatibility colorization is not implemented yet."));
    bios_policy_actions[S9X_GBBOOT_SGBC]->setToolTip(
        tr("A Super Game Boy 2 with a Game Boy Color inside: real Color graphics in the "
           "SGB border, with the cart's SGB sound and border packets. No such hardware "
           "exists; the SGB2 BIOS is patched in memory for it."));
    // Chip Revision, as win32: which chip a Game Boy Color or Game Boy runs as.
    // CPU CGB A and B have no reference data, so they're listed greyed.
    bios_menu->addSeparator();
    auto revision_menu = bios_menu->addMenu(tr("Chip &Revision"));
    auto cgb_revision_group = new QActionGroup(this);
    for (const char *name : { QT_TR_NOOP("Game Boy Color: CPU CGB A"), QT_TR_NOOP("Game Boy Color: CPU CGB B") })
    {
        auto a = revision_menu->addAction(tr(name));
        a->setCheckable(true);
        a->setEnabled(false);
    }
    // Menu order C, D, E; GBCgbRevision 1 = C, 2 = D, 0 = E.
    static const struct { const char *name; int revision; } cgb_revisions[] = {
        { QT_TR_NOOP("Game Boy Color: CPU CGB &C"), 1 },
        { QT_TR_NOOP("Game Boy Color: CPU CGB &D"), 2 },
        { QT_TR_NOOP("Game Boy Color: CPU CGB &E (default)"), 0 },
    };
    for (auto &r : cgb_revisions)
    {
        auto a = revision_menu->addAction(tr(r.name));
        a->setCheckable(true);
        cgb_revision_group->addAction(a);
        cgb_revision_actions[r.revision] = a;
        connect(a, &QAction::triggered, [this, revision = r.revision] { setChipRevision(true, revision); });
    }
    revision_menu->addSeparator();
    auto dmg_revision_group = new QActionGroup(this);
    static const char *const dmg_revisions[2] = { QT_TR_NOOP("Game Boy: &Automatic (default)"),
                                                  QT_TR_NOOP("Game Boy: DMG-CPU-&08") };
    for (int r = 0; r < 2; r++)
    {
        auto a = revision_menu->addAction(tr(dmg_revisions[r]));
        a->setCheckable(true);
        dmg_revision_group->addAction(a);
        dmg_revision_actions[r] = a;
        connect(a, &QAction::triggered, [this, r] { setChipRevision(false, r); });
    }
    bios_menu_action = emulation_menu->addMenu(bios_menu);
    bios_menu_action->setVisible(false);
    connect(emulation_menu, &QMenu::aboutToShow, this, &EmuMainWindow::refreshBiosMenu);

    // Checked while the printer's window is open. Only offered while a Game Boy game is loaded.
    gb_printer_action = emulation_menu->addAction(tr("Game Boy Prin&ter..."));
    gb_printer_action->setCheckable(true);
    gb_printer_action->setVisible(false);
    connect(gb_printer_action, &QAction::triggered, this, &EmuMainWindow::toggleGbPrinter);
    connect(emulation_menu, &QMenu::aboutToShow, this, &EmuMainWindow::refreshGbPrinterMenu);

    // Emulation > Real Time Clock: where an MBC3/HuC3/TAMA5 cart's clock is saved and what clock
    // it follows. Only offered while such a cart is loaded.
    rtc_menu = new QMenu(tr("Real Ti&me Clock"));
    auto rtc_group = new QActionGroup(this);
    rtc_group->setExclusive(true);
    rtc_sav_action  = rtc_menu->addAction(tr("Save RTC to &Battery Save (.sav)"));
    rtc_file_action = rtc_menu->addAction(tr("Save RTC Se&parately (.rtc)"));
    for (QAction *a : { rtc_sav_action, rtc_file_action })
    {
        a->setCheckable(true);
        rtc_group->addAction(a);
    }
    connect(rtc_sav_action, &QAction::triggered, [this] { setRtcSeparate(false); });
    connect(rtc_file_action, &QAction::triggered, [this] { setRtcSeparate(true); });
    rtc_menu->addSeparator();
    connect(rtc_menu->addAction(tr("&Settings...")), &QAction::triggered, this, &EmuMainWindow::openRtcSettings);
    rtc_menu_action = emulation_menu->addMenu(rtc_menu);
    rtc_menu_action->setVisible(false);
    connect(emulation_menu, &QMenu::aboutToShow, this, &EmuMainWindow::refreshRtcMenu);

    // Koei Voicer-kun audio CD: only offered while a supported game is loaded.
    voicekun_menu = new QMenu(tr("Voicer-&kun"));
    voicekun_attach_action = voicekun_menu->addAction(tr("&Attach Audio CD..."));
    connect(voicekun_attach_action, &QAction::triggered, this, &EmuMainWindow::voicekunAttach);
    voicekun_detach_action = voicekun_menu->addAction(tr("&Eject Audio CD"));
    connect(voicekun_detach_action, &QAction::triggered, this, &EmuMainWindow::voicekunDetach);
    voicekun_menu_action = emulation_menu->addMenu(voicekun_menu);
    voicekun_menu_action->setVisible(false);
    connect(emulation_menu, &QMenu::aboutToShow, this, &EmuMainWindow::refreshVoicekunMenu);

    createArcadeMenus(emulation_menu);

    // Super Disc drive: only offered while its BIOS cart is loaded.
    superdisc_menu = new QMenu(tr("Super &Disc"));
    superdisc_insert_action = superdisc_menu->addAction(tr("&Insert Disc..."));
    connect(superdisc_insert_action, &QAction::triggered, this, &EmuMainWindow::superDiscInsert);
    superdisc_eject_action = superdisc_menu->addAction(tr("&Eject Disc"));
    connect(superdisc_eject_action, &QAction::triggered, this, &EmuMainWindow::superDiscEject);
    superdisc_menu->addSeparator();
    connect(superdisc_menu->addAction(tr("&Debug Menu")), &QAction::triggered, this, &EmuMainWindow::superDiscDebugMenu);
    superdisc_menu_action = emulation_menu->addMenu(superdisc_menu);
    superdisc_menu_action->setVisible(false);
    connect(emulation_menu, &QMenu::aboutToShow, this, &EmuMainWindow::refreshSuperDiscMenu);

    emulation_menu->addSeparator();

    /* win32's Emulation->S-PPU. The 1-5 hotkeys drive the same mask and say
     * nothing about what is currently hidden, so the toggles get a menu that
     * does: four graphics layers, sprites, and the clipping windows switch.
     * No renderer work -- Settings.BG_Forced and DisableGraphicWindows have
     * always been there.
     *
     * The layer mask hides a layer on the main and the sub screen at once,
     * which is what every other emulator that offers this does. Transparency
     * stays out of the menu: the Display panel already has a checkbox for it.
     */
    auto sppu_menu = new QMenu(tr("&S-PPU"));
    // Layer switches toggle in place; the menu stays open.
    sppu_menu->installEventFilter(new StayOpenMenuFilter(sppu_menu));

    /* win32's Backdrop submenu, at the top of both PPU menus: one radio per
     * Toggle Backdrop step, sharing S9xGet/SetBackdropStep with the shortcut. */
    std::vector<QAction *> backdrop_actions;
    auto add_backdrop_menu = [this, &backdrop_actions](QMenu *ppu_menu) {
        static const char *const names[S9X_BACKDROP_STEPS] = {
            QT_TR_NOOP("&Game's Own"), QT_TR_NOOP("&Magenta"), QT_TR_NOOP("G&reen"),
            QT_TR_NOOP("&Cyan"), QT_TR_NOOP("C&heckerboard"),
        };
        auto menu = ppu_menu->addMenu(tr("&Backdrop"));
        auto group = new QActionGroup(menu);
        for (int step = 0; step < S9X_BACKDROP_STEPS; step++)
        {
            auto a = menu->addAction(tr(names[step]));
            a->setCheckable(true);
            group->addAction(a);
            connect(a, &QAction::triggered, this, [this, step] {
                app.emu_thread->runOnThread([step] { S9xSetBackdropStep(step); });
                app.redrawIfPaused();
            });
            backdrop_actions.push_back(a);
        }
        ppu_menu->addSeparator();
    };
    add_backdrop_menu(sppu_menu);

    struct GraphicsToggle { const char *label; const char *command; };
    static const GraphicsToggle graphics_toggles[] = {
        { QT_TR_NOOP("Graphics Layer &1"), "ToggleBG0"     },
        { QT_TR_NOOP("Graphics Layer &2"), "ToggleBG1"     },
        { QT_TR_NOOP("Graphics Layer &3"), "ToggleBG2"     },
        { QT_TR_NOOP("Graphics Layer &4"), "ToggleBG3"     },
        { QT_TR_NOOP("S&prites Layer"),    "ToggleSprites" },
        { QT_TR_NOOP("Clipping &Windows"), "ClipWindows"   },
    };
    std::vector<QAction *> graphics_toggle_actions;
    for (auto &toggle : graphics_toggles)
    {
        auto item = sppu_menu->addAction(tr(toggle.label));
        item->setCheckable(true);
        const char *command = toggle.command;
        connect(item, &QAction::triggered, this, [this, command](bool checked) {
            app.applyGraphicsCommand(command);
            app.redrawIfPaused();
        });
        graphics_toggle_actions.push_back(item);
    }
    auto sppu_menu_action = emulation_menu->addMenu(sppu_menu);

    /* win32's Emulation->GB-PPU: the Game Boy core's layer switches (its
     * viewers are in Tools). The layer state lives in the core, so the
     * checkmarks are read back from it whenever the menu opens. */
    auto gbppu_menu = new QMenu(tr("&GB-PPU"));
    gbppu_menu->installEventFilter(new StayOpenMenuFilter(gbppu_menu));
    add_backdrop_menu(gbppu_menu);
    static const char *gb_layer_labels[3] = {
        QT_TR_NOOP("Show &Background"), QT_TR_NOOP("Show &Window"), QT_TR_NOOP("Show S&prites"),
    };
    std::vector<QAction *> gb_layer_actions;
    for (int layer = 0; layer < 3; layer++)
    {
        auto item = gbppu_menu->addAction(tr(gb_layer_labels[layer]));
        item->setCheckable(true);
        connect(item, &QAction::triggered, this, [this, layer](bool checked) {
            app.emu_thread->runOnThread([layer, checked] {
                static const char *names[3] = { "GB Background", "GB Window", "GB Sprites" };
                S9xSGBSetLayerEnabled(layer, checked);
                S9xSetInfoString((std::string(names[layer]) + (checked ? " on" : " off")).c_str());
            });
            app.redrawIfPaused();
        });
        gb_layer_actions.push_back(item);
    }
    auto gbppu_menu_action = emulation_menu->addMenu(gbppu_menu);

    connect(emulation_menu, &QMenu::aboutToShow, this,
            [this, sppu_menu_action, graphics_toggle_actions, gbppu_menu_action, gb_layer_actions, backdrop_actions] {
        // Checkmarks are derived rather than stamped when clicked, so the menu
        // reads the state the hotkeys leave behind, and follows the core
        // clearing the mask on every ROM load.
        for (size_t i = 0; i < 5; i++)
            graphics_toggle_actions[i]->setChecked(!(Settings.BG_Forced & (1 << i)));
        graphics_toggle_actions[5]->setChecked(!Settings.DisableGraphicWindows);
        // Nothing here reaches a Game Boy picture: the S-PPU is not drawing it.
        sppu_menu_action->setVisible(app.isCoreActive() && !S9xContentIsGameBoy());
        // SGB BIOS mode runs both PPUs, so an SGB game gets both menus.
        gbppu_menu_action->setVisible(app.isCoreActive() &&
                                      (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive));
        bool layers[3];
        app.emu_thread->runOnThread([&] {
            for (int layer = 0; layer < 3; layer++)
                layers[layer] = S9xSGBGetLayerEnabled(layer);
        }, true);
        for (int layer = 0; layer < 3; layer++)
            gb_layer_actions[layer]->setChecked(layers[layer]);
        // Both menus' copies of the Backdrop group, in step order.
        const int step = S9xGetBackdropStep();
        for (size_t i = 0; i < backdrop_actions.size(); i++)
            backdrop_actions[i]->setChecked((int)(i % S9X_BACKDROP_STEPS) == step);
    });

    menuBar()->addMenu(emulation_menu);

    // win32's Input menu: the configuration dialogs, rumble, and the device
    // list for the two controller ports.
    auto input_menu = new QMenu(tr("&Input"));

    // The Controllers and Shortcuts settings panels (indices into the
    // Options menu's setting_panels list below).
    auto input_configuration_item = input_menu->addAction(QIcon(iconset + "joypad.svg"), tr("&Input Configuration..."));
    QObject::connect(input_configuration_item, &QAction::triggered, [&] {
        if (!g_emu_settings_window)
            g_emu_settings_window = new EmuSettingsWindow(this, &app);
        g_emu_settings_window->show(4);
    });
    auto customize_hotkeys_item = input_menu->addAction(QIcon(iconset + "keyboard.svg"), tr("&Customize Hotkeys..."));
    QObject::connect(customize_hotkeys_item, &QAction::triggered, [&] {
        if (!g_emu_settings_window)
            g_emu_settings_window = new EmuSettingsWindow(this, &app);
        g_emu_settings_window->show(5);
    });

    input_menu->addSeparator();

    // win32's Input->Rumble (Shake): Enable passes LRG and Game Boy rumble-cart
    // motor effects to the gamepads bound to Joypad 1; Swap R/L Motors is for
    // pads wired the other way round.
    auto rumble_menu = input_menu->addMenu(tr("&Rumble (Shake)"));
    auto rumble_item = rumble_menu->addAction(tr("&Enable"));
    rumble_item->setCheckable(true);
    rumble_item->setChecked(app.config->enable_rumble);
    QObject::connect(rumble_item, &QAction::triggered, [&](bool checked) {
        app.config->enable_rumble = checked;
    });
    auto swap_rumble_item = rumble_menu->addAction(tr("&Swap R/L Motors"));
    swap_rumble_item->setCheckable(true);
    QObject::connect(swap_rumble_item, &QAction::triggered, [&](bool checked) {
        app.config->swap_rumble_motors = checked;
    });
    QObject::connect(rumble_menu, &QMenu::aboutToShow, [&, rumble_item, swap_rumble_item] {
        rumble_item->setChecked(app.config->enable_rumble);
        swap_rumble_item->setChecked(app.config->swap_rumble_motors);
    });

    input_menu->addSeparator();

    // What is plugged into the two controller ports. Items a ROM's NSRT
    // header rules out are greyed. The port-2 devices toggle back to the joypads.
    port_configuration_actions.assign(EmuConfig::eNumPortConfigurations, nullptr);
    auto add_device_item = [&](QMenu *menu, int configuration, const QString &text) {
        auto action = menu->addAction(text);
        action->setCheckable(true);
        QObject::connect(action, &QAction::triggered, [&, configuration](bool checked) {
            const int previous = app.config->port_configuration;
            const int next = checked || !port2Device(configuration) ? configuration : EmuConfig::eJoypads;
            app.setPortConfiguration(next);
            // An OSD for what came into or left port 2
            if (next != previous && port2Device(next))
                S9xSetInfoString((std::string(port2DeviceName(next)) + " connected to Port 2").c_str());
            else if (next != previous && port2Device(previous))
                S9xSetInfoString((std::string(port2DeviceName(previous)) + " disconnected from Port 2").c_str());
            updatePortConfigurationMenu();
        });
        port_configuration_actions[configuration] = action;
    };

    add_device_item(input_menu, EmuConfig::eJoypads, tr("Use SNES &Joypad(s)"));
    add_device_item(input_menu, EmuConfig::eMouse, tr("Use SNES &Mouse"));

    auto superscope_menu = input_menu->addMenu(tr("Use Super &Scope"));
    add_device_item(superscope_menu, EmuConfig::eSuperScope, tr("&Enable"));
    superscope_crosshair_action = superscope_menu->addAction(tr("Show &Crosshair"));
    superscope_crosshair_action->setCheckable(true);
    QObject::connect(superscope_crosshair_action, &QAction::triggered, [&](bool checked) {
        app.setSuperScopeCrosshairVisible(checked);
    });

    add_device_item(input_menu, EmuConfig::eMultitap5, tr("Use Super Multi&tap (5-player)"));
    add_device_item(input_menu, EmuConfig::eJustifier, tr("Use Konami &Justifier"));
    add_device_item(input_menu, EmuConfig::eMouseSwapped, tr("Use Mouse in &alternate port"));
    add_device_item(input_menu, EmuConfig::eMultitap8, tr("Use Multitaps (&8-player)"));
    add_device_item(input_menu, EmuConfig::eDualJustifiers, tr("Use &Dual Justifiers"));
    add_device_item(input_menu, EmuConfig::eMacsRifle, tr("Use M.A.C.S. &Rifle"));
    add_device_item(input_menu, EmuConfig::ePachinko, tr("Use Sunsoft &Pachinko"));

    input_menu->addSeparator();

    // Barcode readers: the loaded game's system picks one - the Barcode
    // Battler II on port 2 for a SNES game, Barcode Taisen Bardigun's reader
    // for that game, the Barcode Boy on the link port for any other Game Boy
    // game. Connect needs a game loaded, toggles in place and stays across
    // loads; scanning is only offered to a game that reads its reader.
    auto barcode_menu = input_menu->addMenu(tr("&Barcodes"));
    barcode_menu->installEventFilter(new StayOpenMenuFilter(barcode_menu));
    auto barcode_port_free = [](S9xBarcodeReader reader) {
        const char *busy = S9xBarcodeReaderPortBusy(reader);
        if (busy)
            S9xSetInfoString((std::string(S9xBarcodeReaderName(reader)) + ": " + busy).c_str());
        return !busy;
    };
    // On the emulation thread: the Game Boy readers' state is the core's.
    auto scan_barcode = [this](S9xBarcodeReader reader, const std::string &code) {
        bool ok = false;
        app.emu_thread->runOnThread([&] { ok = S9xBarcodeReaderScan(reader, code.c_str()); }, true);
        if (!ok)
            return;
        const S9xBarcodeReaderCard *card = S9xBarcodeReaderCardFind(reader, code.c_str());
        S9xSetInfoString((std::string(S9xBarcodeReaderName(reader)) + ": " +
                          (card ? card->name : S9xBarcodeReaderLastCode(reader)) + " scanned").c_str());
    };
    barcode_connect_action = barcode_menu->addAction(tr("&Connect"));
    barcode_connect_action->setCheckable(true);
    QObject::connect(barcode_connect_action, &QAction::triggered, [this, barcode_port_free](bool checked) {
        const S9xBarcodeReader reader = S9xBarcodeReaderFor(app.isCoreActive());
        if (reader == S9X_BARCODE_NONE || (checked && !barcode_port_free(reader)))
        {
            barcode_connect_action->setChecked(S9xBarcodeReaderConnected());
            return;
        }
        if (checked && reader != S9X_BARCODE_BATTLER && gb_printer_window)
        {
            if (!takeGbLinkPort(tr("Game Boy Printer")))
            {
                barcode_connect_action->setChecked(S9xBarcodeReaderConnected());
                return;
            }
            if (gb_printer_window)
                gb_printer_window->close();
        }
        S9xBarcodeReaderConnect(checked);
        S9xSetInfoString((std::string(S9xBarcodeReaderName(reader)) +
                          (checked ? std::string(" connected to ") + S9xBarcodeReaderPort(reader) : " disconnected")).c_str());
        // The menu stays open: Use Last Barcode Again follows Connect there.
        updateBarcodeActions();
        if (barcode_dialog)
            barcode_dialog->connectChanged();
    });
    // Modeless: the game runs on while cards are browsed and scanned; Scan
    // checks again that the game still reads the reader.
    barcode_scan_action = barcode_menu->addAction(tr("&Scan Barcode..."));
    QObject::connect(barcode_scan_action, &QAction::triggered, [this, barcode_port_free, scan_barcode] {
        const S9xBarcodeReader reader = S9xBarcodeReaderFor(app.isCoreActive());
        if (!S9xBarcodeReaderGameReads(reader) || !barcode_port_free(reader))
            return;
        if (barcode_dialog && barcode_dialog->barcodeReader() != reader)
            barcode_dialog.reset();
        if (!barcode_dialog)
            barcode_dialog = std::make_unique<BarcodeDialog>(this, reader, [this, reader, scan_barcode](const std::string &code) {
                if (S9xBarcodeReaderFor(app.isCoreActive()) != reader || !S9xBarcodeReaderGameReads(reader))
                    return tr("The running game doesn't read the %1.").arg(S9xBarcodeReaderName(reader));
                if (const char *busy = S9xBarcodeReaderPortBusy(reader))
                    return QString("%1: %2.").arg(S9xBarcodeReaderName(reader), busy);
                scan_barcode(reader, code);
                return QString();
            });
        barcode_dialog->show();
        barcode_dialog->raise();
        barcode_dialog->activateWindow();
    });
    barcode_rescan_action = barcode_menu->addAction(tr("Use &Last Barcode Again"));
    QObject::connect(barcode_rescan_action, &QAction::triggered, [this, barcode_port_free, scan_barcode] {
        const S9xBarcodeReader reader = S9xBarcodeReaderFor(app.isCoreActive());
        if (S9xBarcodeReaderConnected() && S9xBarcodeReaderGameReads(reader) && barcode_port_free(reader))
            scan_barcode(reader, S9xBarcodeReaderLastCode(reader));
    });
    QObject::connect(barcode_menu, &QMenu::aboutToShow, this, &EmuMainWindow::updateBarcodeActions);

    QObject::connect(input_menu, &QMenu::aboutToShow, [&] {
        updatePortConfigurationMenu();
    });
    updatePortConfigurationMenu();

    menuBar()->addMenu(input_menu);

    // Sound Menu, mirroring win32's Sound menu (Channels popup + Mute).
    auto sound_menu = new QMenu(tr("&Sound"));

    auto channels_menu = new QMenu(tr("&Channels"));
    std::array<QAction *, 8> channel_actions{};
    for (int i = 0; i < 8; i++)
    {
        auto action = channels_menu->addAction(tr("Channel &%1").arg(i + 1));
        action->setCheckable(true);
        action->setChecked(true);
        connect(action, &QAction::triggered, [&, i](bool checked) {
            uint8_t mask = app.getSoundChannelMask();
            if (checked)
                mask |= 1 << i;
            else
                mask &= ~(1 << i);
            app.setSoundChannelMask(mask);
        });
        channel_actions[i] = action;
    }
    channels_menu->addSeparator();
    auto enable_all_channels_item = channels_menu->addAction(tr("Enable All"));
    connect(enable_all_channels_item, &QAction::triggered, [&] {
        app.enableAllSoundChannels();
    });
    core_actions.push_back(sound_menu->addMenu(channels_menu));

    sound_menu->addSeparator();

    // Same setting as the Sound panel's "Mute all sound" checkbox.
    auto mute_item = sound_menu->addAction(tr("&Mute"));
    mute_item->setCheckable(true);
    connect(mute_item, &QAction::triggered, [&](bool checked) {
        app.config->mute_audio = checked;
        app.updateSettings();
    });

    sound_menu->addSeparator();

    // win32's Show Audio Waveform: the track viewer of the audio rings.
    auto waveform_item = sound_menu->addAction(tr("Show Audio &Waveform"));
    waveform_item->setCheckable(true);
    connect(waveform_item, &QAction::triggered, [&] {
        toggleAudioWaveform();
    });

    sound_menu->addSeparator();

    auto sound_settings_item = sound_menu->addAction(QIcon(iconset + "sound.svg"), tr("&Settings..."));
    connect(sound_settings_item, &QAction::triggered, [&] {
        if (!g_emu_settings_window)
            g_emu_settings_window = new EmuSettingsWindow(this, &app);
        g_emu_settings_window->show(2); // the Sound panel
    });

    connect(sound_menu, &QMenu::aboutToShow, this, [this, channel_actions, mute_item, waveform_item] {
        // Checkmarks show the effective state — the user mask composed with
        // any waveform-viewer solo — so soloing V3 leaves only Channel 3 checked.
        uint8_t spc_mask, gb_mask;
        audiowave::effective_masks(&spc_mask, &gb_mask);
        // Channels 1-4 drive both SPC voices 1-4 and the GB APU's CH1-CH4.
        // In BIOS-less GB mode the SPC isn't running, so 5-8 control
        // nothing — grey them there, as on win32.
        const bool gb_only = Settings.SuperGameBoy && !Settings.SGB_BIOSModeActive;
        const uint8_t low_bits = gb_only ? gb_mask : spc_mask;
        for (int i = 0; i < 8; i++)
        {
            channel_actions[i]->setChecked((i < 4 ? low_bits : spc_mask) & (1 << i));
            if (i >= 4)
                channel_actions[i]->setEnabled(!gb_only);
        }
        mute_item->setChecked(app.config->mute_audio);
        waveform_item->setChecked(audio_waveform_window != nullptr);
    });

    menuBar()->addMenu(sound_menu);

    // View Menu
    auto video_menu = new QMenu(tr("&Video"));

    // win32's Video menu leads with these two.
    auto always_on_top_item = video_menu->addAction(tr("Always on &Top"));
    always_on_top_item->setCheckable(true);
    connect(always_on_top_item, &QAction::triggered, [&](bool checked) {
        app.config->always_on_top = checked;
        applyAlwaysOnTop();
    });

    auto lock_resize_item = video_menu->addAction(tr("&Lock Screen Resize"));
    lock_resize_item->setCheckable(true);
    connect(lock_resize_item, &QAction::triggered, [&](bool checked) {
        app.config->lock_screen_resize = checked;
        applyResizeLock();
    });

    video_menu->addSeparator();

    // Set Size Menu
    auto set_size_menu = new QMenu(tr("&Set Size"));
    std::vector<QAction *> set_size_actions;
    for (size_t i = 1; i <= 10; i++)
    {
        auto string = (i == 10) ? tr("1&0x") : tr("&%1x").arg(i);
        auto item = set_size_menu->addAction(string);
        item->setCheckable(true);
        connect(item, &QAction::triggered, this, [&, i](bool checked) {
            resizeToMultiple(i);
        });
        set_size_actions.push_back(item);
    }
    video_menu->addMenu(set_size_menu);

    video_menu->addSeparator();

    auto fullscreen_item = new QAction(QIcon(iconset + "fullscreen.svg"), tr("&Fullscreen"));
    video_menu->addAction(fullscreen_item);
    connect(fullscreen_item, &QAction::triggered, [&](bool checked) {
        toggleFullscreen();
    });

    video_menu->addSeparator();

    // win32's Video > Show Input: the pressed buttons on screen.
    auto show_input_item = video_menu->addAction(tr("Show &Input"));
    show_input_item->setCheckable(true);
    connect(show_input_item, &QAction::triggered, this, [this] { toggleInputDisplay(); });

    video_menu->addSeparator();

    /* Video > 3D Display, as on win32: Enable switches between the stacked layers and
     * the flat picture. The checks keep the menu open, the picture following each click. */
    auto view3d_menu = video_menu->addMenu(tr("&3D Display"));
    auto checkItem = [](QMenu *menu, const QString &text) {
        auto action = menu->addAction(text);
        action->setCheckable(true);
        return action;
    };
    auto view3d_enable = checkItem(view3d_menu, tr("&Enable"));
    auto view3d_depth = checkItem(view3d_menu, tr("Apply &Depth"));
    auto view3d_smooth = checkItem(view3d_menu, tr("Apply &Smoothing"));
    auto view3d_round = checkItem(view3d_menu, tr("Apply Round Sharp Ed&ges"));
    auto view3d_aa = checkItem(view3d_menu, tr("Apply &AntiAliasing"));
    auto view3d_shadows = checkItem(view3d_menu, tr("Apply Shado&ws"));
    auto view3d_lights = checkItem(view3d_menu, tr("Apply Game &Lights"));
    auto view3d_occlusion = checkItem(view3d_menu, tr("Apply Ambient &Occlusion"));
    auto view3d_frames = checkItem(view3d_menu, tr("Toggle &Backgrounds OSD"));
    view3d_menu->addSeparator();
    auto view3d_diorama = checkItem(view3d_menu, tr("D&iorama Mode"));
    auto view3d_tiltshift = checkItem(view3d_menu, tr("Apply Tilt-Shi&ft"));
    auto view3d_haze = checkItem(view3d_menu, tr("Apply &Haze"));
    auto view3d_turntable = checkItem(view3d_menu, tr("T&urntable"));
    view3d_menu->addSeparator();
    // Shape and Stereo 3D: one of each, a radio group apiece.
    auto radioMenu = [this, view3d_menu](const QString &title, const std::vector<QString> &names) {
        auto menu = view3d_menu->addMenu(title);
        auto group = new QActionGroup(menu);
        std::vector<QAction *> items;
        for (const QString &name : names)
        {
            auto action = menu->addAction(name);
            action->setCheckable(true);
            group->addAction(action);
            items.push_back(action);
        }
        menu->installEventFilter(new StayOpenMenuFilter(menu));
        return std::make_pair(menu, items);
    };
    auto [view3d_shape_menu, view3d_shapes] = radioMenu(tr("Sha&pe"), { tr("&Slabs"), tr("&Clay"), tr("&Voxels") });
    auto [view3d_stereo_menu, view3d_stereos] =
        radioMenu(tr("Stereo &3D"), { tr("&Off"), tr("&Red/Cyan Glasses"), tr("&Side by Side"), tr("&Cross-Eye") });
    auto view3d_motion_menu = view3d_menu->addMenu(tr("&Motion"));
    auto view3d_lean_mouse = checkItem(view3d_motion_menu, tr("Lean with &Mouse"));
    auto view3d_sway = checkItem(view3d_motion_menu, tr("S&way"));
    auto view3d_lean_scroll = checkItem(view3d_motion_menu, tr("Lean with &Scrolling"));
    auto view3d_lean_tilt = checkItem(view3d_motion_menu, tr("Lean with Controller &Tilt"));
    view3d_motion_menu->installEventFilter(new StayOpenMenuFilter(view3d_motion_menu));
    auto view3d_mode7 = checkItem(view3d_menu, tr("Mode &7 Floor"));
    view3d_menu->addSeparator();
    auto view3d_painter = checkItem(view3d_menu, tr("Tile Pai&nter"));
    auto view3d_clear_paint = view3d_menu->addAction(tr("&Clear Painted Tiles"));
    view3d_menu->addSeparator();
    auto view3d_gif = view3d_menu->addAction(tr("Sa&ve Turntable GIF..."));
    auto view3d_model = view3d_menu->addAction(tr("E&xport 3D Model..."));
    view3d_menu->addSeparator();
    auto view3d_reset = view3d_menu->addAction(tr("&Reset View"));
    auto view3d_settings_item = view3d_menu->addAction(tr("Se&ttings..."));
    connect(view3d_settings_item, &QAction::triggered, this, [this] { open3DSettings(); });
    view3d_menu->installEventFilter(new StayOpenMenuFilter(view3d_menu));

    // The switches the menu shows plainly, each a field of layer3d::Options.
    const std::vector<std::pair<QAction *, bool layer3d::Options::*>> view3d_switches = {
        { view3d_round, &layer3d::Options::roundEdges },      { view3d_shadows, &layer3d::Options::shadows },
        { view3d_lights, &layer3d::Options::gameLights },
        { view3d_occlusion, &layer3d::Options::occlusion },   { view3d_diorama, &layer3d::Options::diorama },
        { view3d_tiltshift, &layer3d::Options::tiltShift },   { view3d_haze, &layer3d::Options::haze },
        { view3d_turntable, &layer3d::Options::turntable },   { view3d_lean_mouse, &layer3d::Options::leanMouse },
        { view3d_sway, &layer3d::Options::sway },             { view3d_lean_scroll, &layer3d::Options::leanScroll },
        { view3d_lean_tilt, &layer3d::Options::leanTilt },    { view3d_mode7, &layer3d::Options::mode7Floor },
        { view3d_painter, &layer3d::Options::painter } };
    auto sync_3d = [=, this] {
        const bool on = app.core->view3D(), game = app.isCoreActive();
        const layer3d::Options o = app.core->view3DOptions();
        const int shape = o.shape;
        view3d_enable->setChecked(on);
        view3d_depth->setChecked(o.depth);
        view3d_smooth->setChecked(o.smooth);
        view3d_aa->setChecked(o.antialias);
        view3d_frames->setChecked(o.frames);
        for (auto &[action, field] : view3d_switches)
        {
            action->setChecked(o.*field);
            action->setEnabled(on);
        }
        for (int i = 0; i < (int)view3d_shapes.size(); i++)
            view3d_shapes[i]->setChecked(i == shape);
        for (int i = 0; i < (int)view3d_stereos.size(); i++)
            view3d_stereos[i]->setChecked(i == o.stereo);
        for (QAction *action : { view3d_depth, view3d_smooth, view3d_aa, view3d_frames, view3d_reset })
            action->setEnabled(on);
        for (QMenu *menu : { view3d_shape_menu, view3d_stereo_menu, view3d_motion_menu })
            menu->setEnabled(on);
        for (QAction *action : { view3d_clear_paint, view3d_gif, view3d_model })
            action->setEnabled(on && game);
        view3d_enable->setText(withShortcut(tr("&Enable"), "View3D"));
        view3d_frames->setText(withShortcut(tr("Toggle &Backgrounds OSD"), "View3DOSD"));
        view3d_reset->setText(withShortcut(tr("&Reset View"), "View3DReset"));
    };
    connect(view3d_enable, &QAction::triggered, this, [this, sync_3d](bool checked) {
        set3DView(checked);
        sync_3d();
    });
    connect(view3d_frames, &QAction::triggered, this, [this, sync_3d](bool checked) {
        set3DFrames(checked);
        sync_3d();
    });
    connect(view3d_depth, &QAction::triggered, this, [this, sync_3d](bool checked) {
        app.core->set3DDepth(checked);
        if (app.core->view3D())
            show3DChange();
        sync_3d();
        sync3DSettings();
    });
    connect(view3d_smooth, &QAction::triggered, this, [this, sync_3d](bool checked) {
        app.core->set3DSmooth(checked);
        if (app.core->view3D())
            show3DChange();
        sync_3d();
        sync3DSettings();
    });
    connect(view3d_aa, &QAction::triggered, this, [this, sync_3d](bool checked) {
        app.core->set3DAntiAlias(checked);
        if (app.core->view3D())
            show3DChange();
        sync_3d();
        sync3DSettings();
    });
    for (auto &[action, field] : view3d_switches)
        connect(action, &QAction::triggered, this, [this, sync_3d, field = field](bool checked) {
            set3DSwitch([field, checked](layer3d::Options &o) { o.*field = checked; });
            sync_3d();
        });
    connect(view3d_painter, &QAction::triggered, this, [this](bool checked) {
        if (checked)
            app.showMessage("Tile Painter: click raises a tile, right-click lowers it, middle-click changes its shape.");
    });
    for (int i = 0; i < (int)view3d_shapes.size(); i++)
        connect(view3d_shapes[i], &QAction::triggered, this, [this, i] {
            edit3DAmounts([i](layer3d::Options &a) { a.shape = i; });
        });
    for (int i = 0; i < (int)view3d_stereos.size(); i++)
        connect(view3d_stereos[i], &QAction::triggered, this, [this, i] {
            set3DSwitch([i](layer3d::Options &o) { o.stereo = i; });
        });
    connect(view3d_clear_paint, &QAction::triggered, this, [this] {
        app.emu_thread->runOnThread([] { layer3d::ClearPaint(); });
        show3DChange();
    });
    connect(view3d_gif, &QAction::triggered, this, [this] { save3DTurntable(); });
    connect(view3d_model, &QAction::triggered, this, [this] { export3DModel(); });
    connect(view3d_reset, &QAction::triggered, this, [this] { reset3DView(); });
    connect(view3d_menu, &QMenu::aboutToShow, this, sync_3d);

    video_menu->addSeparator();

    auto color_correction_item = video_menu->addAction(tr("&Color Correction..."));
    connect(color_correction_item, &QAction::triggered, [&] {
        ColorCorrectionDialog dialog(&app, this);
        dialog.exec();
    });

    connect(video_menu, &QMenu::aboutToShow, this,
            [this, always_on_top_item, lock_resize_item, set_size_actions, show_input_item] {
        always_on_top_item->setChecked(app.config->always_on_top);
        lock_resize_item->setChecked(app.config->lock_screen_resize);
        show_input_item->setChecked(app.config->show_pressed_keys);
        show_input_item->setText(withShortcut(tr("Show &Input"), "ShowInput"));
        // Tick the Set Size the window currently has. Measured off the window
        // rather than remembered, so dragging the frame to any other size, or
        // loading content whose picture is a different size, simply leaves
        // none ticked.
        int current = currentSizeMultiple();
        for (size_t i = 0; i < set_size_actions.size(); i++)
            set_size_actions[i]->setChecked((int)i + 1 == current);
    });

    menuBar()->addMenu(video_menu);

    // Options Menu
    auto options_menu = new QMenu(tr("&Options"));



    std::array<QString, 7> setting_panels = { tr("&General..."),
                                              tr("&Display..."),
                                              tr("&Sound..."),
                                              tr("&Emulation..."),
                                              tr("&Controllers..."),
                                              tr("Shortcu&ts..."),
                                              tr("&Files...") };
    const char *setting_icons[] = { "settings.svg",
                                    "display.svg",
                                    "sound.svg",
                                    "emulation.svg",
                                    "joypad.svg",
                                    "keyboard.svg",
                                    "folders.svg" };

    for (int i = 0; i < setting_panels.size(); i++)
    {
        auto action = options_menu->addAction(QIcon(iconset + setting_icons[i]), setting_panels[i]);
        QObject::connect(action, &QAction::triggered, [&, i] {
            if (!g_emu_settings_window)
                g_emu_settings_window = new EmuSettingsWindow(this, &app);
            g_emu_settings_window->show(i);
        });
    }

    options_menu->addSeparator();
    shader_settings_item = new QAction(QIcon(iconset + "shader.svg"), tr("S&hader Settings..."));
    QObject::connect(shader_settings_item, &QAction::triggered, [&] {
        if (canvas)
            canvas->showParametersDialog();
    });
    options_menu->addAction(shader_settings_item);
    updateShaderSettingsItem();

    menuBar()->addMenu(options_menu);

    menuBar()->addMenu(tools->createMenu());

#if defined(RETROACHIEVEMENTS_SUPPORT) || defined(KAILLERA_SUPPORT)
    // win32's Netplay menu, RetroAchievements first.
    auto netplay_menu = new QMenu(tr("&Netplay"));
#endif

#ifdef RETROACHIEVEMENTS_SUPPORT
    auto ra_menu = netplay_menu->addMenu(tr("Re&troAchievements"));

    ra_enabled_action = ra_menu->addAction(tr("&Enabled"));
    ra_enabled_action->setCheckable(true);
    ra_enabled_action->setChecked(app.config->ra_enabled);
    connect(ra_enabled_action, &QAction::triggered, [&](bool checked) {
        app.config->ra_enabled = checked;
        app.config->saveFile(EmuConfig::findConfigFile());
        RA_SetEnabled(checked);
        if (checked)
        {
            RA_Qt_RegisterCallbacks(&app);
            RA_Init();
            RA_AttemptLogin(app.config->ra_username.c_str(), app.config->ra_api_token.c_str());
            if (app.isCoreActive())
                app.emu_thread->runOnThread([] { RA_OnLoadROM(); });
        }
        else
        {
            RA_Shutdown();
        }
    });

    ra_login_action = ra_menu->addAction(tr("&Login..."));
    connect(ra_login_action, &QAction::triggered, [&] {
        RA_Qt_RegisterCallbacks(&app);
        RA_Init();
        if (RA_IsLoggedIn())
        {
            RA_Logout();
            ra_login_action->setText(tr("&Login..."));
        }
        else
        {
            RA_ShowLoginDialog();
        }
    });

    ra_hardcore_action = ra_menu->addAction(tr("&Hardcore Mode"));
    ra_hardcore_action->setCheckable(true);
    ra_hardcore_action->setChecked(app.config->ra_hardcore_mode);
    connect(ra_hardcore_action, &QAction::triggered, [&](bool checked) {
        app.config->ra_hardcore_mode = checked;
        RA_SetHardcoreEnabled(checked);
    });

    auto ra_ua_action = ra_menu->addAction(QString("User Agent: SuperSnes9x/%1.%2").arg(VERSION).arg(RA_MINOR_VERSION));
    ra_ua_action->setCheckable(true);
    ra_ua_action->setChecked(true);
    ra_ua_action->setEnabled(true);

    ra_menu->addSeparator();

    ra_achievements_action = ra_menu->addAction(tr("&Achievement List..."));
    ra_achievements_action->setEnabled(false);
    connect(ra_achievements_action, &QAction::triggered, [&] {
        RA_ShowAchievementList();
    });

    ra_view_profile_action = ra_menu->addAction(tr("&View Profile"));
    ra_view_profile_action->setEnabled(false);
    connect(ra_view_profile_action, &QAction::triggered, [&] {
        rc_client_t *client = RA_GetClient();
        const rc_client_user_t *user = client ? rc_client_get_user_info(client) : nullptr;
        if (user && user->username && user->username[0])
            QDesktopServices::openUrl(QUrl(
                QString("https://retroachievements.org/user/%1").arg(user->username)));
    });

    connect(ra_menu, &QMenu::aboutToShow, [this] {
        bool enabled = app.config->ra_enabled;
        ra_enabled_action->setChecked(enabled);
        ra_login_action->setEnabled(enabled);
        ra_hardcore_action->setEnabled(enabled);
        ra_achievements_action->setEnabled(enabled && app.isCoreActive() && RA_IsLoggedIn());
        ra_view_profile_action->setEnabled(enabled && RA_IsLoggedIn());
    });

#ifdef KAILLERA_SUPPORT
    netplay_menu->addSeparator();
#endif
#endif

#ifdef KAILLERA_SUPPORT
    auto kaillera_connect_action = netplay_menu->addAction(tr("Kaillera &Netplay..."));
    connect(kaillera_connect_action, &QAction::triggered, [&] {
        Kaillera_Qt_RegisterCallbacks(&app);
        Kaillera_Qt_ShowConnectDialog();
    });

    kaillera_host_action = netplay_menu->addAction(tr("&Host Kaillera Server..."));
    kaillera_host_action->setCheckable(true);
    kaillera_host_action->setChecked(KailleraServerIsRunning());
    connect(kaillera_host_action, &QAction::triggered, [&] {
        Kaillera_Qt_RegisterCallbacks(&app);
        Kaillera_Qt_ShowHostDialog();
        kaillera_host_action->setChecked(KailleraServerIsRunning());
    });

    netplay_menu->addSeparator();

    kaillera_end_action = netplay_menu->addAction(tr("&End Kaillera Game"));
    kaillera_end_action->setEnabled(false);
    connect(kaillera_end_action, &QAction::triggered, [&] {
        if (KailleraClientGetState() == KCLIENT_PLAYING ||
            KailleraClientGetState() == KCLIENT_GAME_STARTING)
        {
            KailleraClientEndGame();
            // on_game_ended callback will reopen the dialog
        }
        kaillera_end_action->setEnabled(false);
    });
#endif

#if defined(RETROACHIEVEMENTS_SUPPORT) || defined(KAILLERA_SUPPORT)
    menuBar()->addMenu(netplay_menu);
#endif

    // Help menu, as on win32.
    auto help_menu = new QMenu(tr("&Help"));
    auto about_item = help_menu->addAction(tr("&About..."));
    connect(about_item, &QAction::triggered, this, [this] {
        showAboutDialog();
    });
    menuBar()->addMenu(help_menu);

    setCoreActionsEnabled(false);

    if (app.config->main_window_width != 0 && app.config->main_window_height != 0)
        resize(app.config->main_window_width, app.config->main_window_height);

    setCentralWidget(new DefaultBackground(this));
}

// Help > About: win32's About box, in English as there but for its OK button.
void EmuMainWindow::showAboutDialog()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("About SuperSnes9x"));
    auto layout = new QVBoxLayout(&dialog);
    auto view = new QPlainTextEdit(QString::fromStdString(S9xAboutText()));
    view->setReadOnly(true);
    layout->addWidget(view);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    layout->addWidget(buttons);
    dialog.resize(560, 380);
    dialog.exec();
}

QSize EmuMainWindow::sizeForMultiple(int multiple)
{
    // Multiples of the loaded content's own picture, so a Game Boy cart gets
    // 160x144 steps rather than the SNES's, in the shape that content is held
    // to -- a window sized from the menu then has no bars.
    int content_height;
    S9xGetContentSize(app.config->show_overscan, nullptr, &content_height);

    int num, den;
    S9xQtDisplayAspect(app.config.get(), &num, &den);

    double hidpi_height = content_height / devicePixelRatioF();
    return { (int)((hidpi_height * multiple) * num / den),
             (int)((hidpi_height * multiple) + menuBar()->height()) };
}

// Which Set Size the window currently has, or 0 for none of them.
int EmuMainWindow::currentSizeMultiple()
{
    if (isFullScreen())
        return 0;

    for (int multiple = 1; multiple <= 10; multiple++)
    {
        QSize wanted = sizeForMultiple(multiple);
        // A window manager may be a pixel off what it was asked for.
        if (qAbs(wanted.width() - width()) <= 1 &&
            qAbs(wanted.height() - height()) <= 1)
            return multiple;
    }

    return 0;
}

// Lock Screen Resize takes the drag border away by fixing the window size, so
// every programmatic resize has to set the new size as the fixed one.
void EmuMainWindow::resizeLocked(const QSize &size)
{
    if (app.config->lock_screen_resize && !isFullScreen())
        setFixedSize(size);
    else
        resize(size);
}

void EmuMainWindow::resizeToMultiple(int multiple)
{
    resizeLocked(sizeForMultiple(multiple));
}

/* Keeping the window above the others. Qt rebuilds the native window when the
 * flag changes, so a visible window has to be shown again afterwards.
 * Wayland compositors decide the stacking order themselves and mostly ignore
 * the hint; on X11 it is honoured.
 */
void EmuMainWindow::applyAlwaysOnTop()
{
    bool on = app.config->always_on_top;

    if (windowFlags().testFlag(Qt::WindowStaysOnTopHint) == on)
        return;

    bool was_visible = isVisible();
    setWindowFlag(Qt::WindowStaysOnTopHint, on);
    if (was_visible)
        show();
    if (tools)
        tools->updateOwners();
}

/* Locking the frame. Only the mouse loses the ability to resize: the Set Size
 * menu, the saved geometry and both fullscreen transitions go through code
 * that lifts the lock or sets the new size as the fixed one.
 *
 * The size to fix comes from the config rather than from the window, which
 * still reports the old one right after a resize request or a fullscreen exit;
 * the resize event keeps that pair at whatever size the window last had while
 * windowed.
 */
void EmuMainWindow::applyResizeLock()
{
    if (app.config->lock_screen_resize && !isFullScreen())
    {
        QSize windowed(app.config->main_window_width,
                       app.config->main_window_height);
        setFixedSize(windowed.isEmpty() ? size() : windowed);
        return;
    }

    setMinimumSize(0, 0);
    setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
}

void EmuMainWindow::setBypassCompositor(bool bypass)
{
    // _NET_WM_BYPASS_COMPOSITOR is an X11 EWMH hint; macOS and Windows have
    // no equivalent, and the Quartz compositor cannot be bypassed at all.
#if !defined(_WIN32) && !defined(__APPLE__)
    if (QGuiApplication::platformName() == "xcb")
    {
        uint32_t value = bypass;
        auto iface = app.qtapp->nativeInterface<QNativeInterface::QX11Application>();
        auto display = iface->display();
        auto xid = winId();
        Atom net_wm_bypass_compositor = XInternAtom(display, "_NET_WM_BYPASS_COMPOSITOR", False);
        XChangeProperty(display, xid, net_wm_bypass_compositor, 6, 32, PropModeReplace, (unsigned char *)&value, 1);
    }
#endif
}

/* win32's "Save/Load with Preview": pick a slot from a thumbnail grid. */
void EmuMainWindow::statePreviewDialog(bool save)
{
    if (!app.isCoreActive())
        return;

    app.pause();

    StatePreviewDialog dialog(&app, this, save);
    int slot = dialog.exec() ? dialog.selection() : -1;

    if (slot >= 0)
    {
        if (save)
            app.saveState(slot);
        else
            app.loadState(slot);
    }

    app.unpause();
}

void EmuMainWindow::chooseState(bool save)
{
    app.pause();

    QFileDialog dialog(this, tr("Choose a State File"));

    dialog.setDirectory(QString::fromStdString(app.getStateFolder()));
    dialog.setNameFilters({ tr("Save States (*.sst *.oops *.undo *.0?? *.1?? *.2?? *.3?? *.4?? *.5?? *.6?? *.7?? *.8?? *.9*)"), tr("All Files (*)") });

    if (!save)
        dialog.setFileMode(QFileDialog::ExistingFile);
    else
    {
        dialog.setFileMode(QFileDialog::AnyFile);
        dialog.setAcceptMode(QFileDialog::AcceptSave);
    }

    if (!dialog.exec() || dialog.selectedFiles().empty())
    {
        app.unpause();
        return;
    }

    auto filename = dialog.selectedFiles()[0];

    if (!save)
        app.loadState(filename.toStdString());
    else
        app.saveState(filename.toStdString());

    app.unpause();
}

void EmuMainWindow::playMovieDialog()
{
    if (!app.isCoreActive())
        return;
#ifdef RETROACHIEVEMENTS_SUPPORT
    if (!RA_WarnDisableHardcore("Movie playback"))
        return;
#endif

    app.pause();

    PlayMovieDialog dialog(&app, this);
    if (dialog.exec() && !dialog.path().empty())
    {
        app.config->movie_default_read_only = dialog.readOnly();
        int result = app.playMovie(dialog.path(), dialog.readOnly());
        if (result != SUCCESS)
            QMessageBox::warning(this, tr("Play Movie"), movieErrorString(result, false));
    }

    app.unpause();
}

void EmuMainWindow::recordMovieDialog()
{
    if (!app.isCoreActive())
        return;
#ifdef RETROACHIEVEMENTS_SUPPORT
    if (!RA_WarnDisableHardcore("Movie recording"))
        return;
#endif

    app.pause();

    // Written out first so the dialog can tell whether there is a battery
    // save that "Clear SRAM" would remove, as win32 does.
    bool sram_exists = app.movieSRAMExists();

    RecordMovieDialog dialog(&app, this, sram_exists);
    if (dialog.exec() && !dialog.path().empty())
    {
        int result = app.recordMovie(dialog.path(), dialog.controllersMask(),
                                      dialog.fromReset(), dialog.clearSRAM(), dialog.metadata());
        if (result != SUCCESS)
            QMessageBox::warning(this, tr("Record Movie"), movieErrorString(result, false));
    }

    app.unpause();
}

void EmuMainWindow::toggleAVIRecording()
{
    if (!app.isCoreActive())
        return;

    if (app.isAVIRecording())
    {
        app.stopAVIRecording();
        return;
    }

    app.pause();

    QFileDialog dialog(this, tr("Record AVI"));
    dialog.setFileMode(QFileDialog::AnyFile);
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix("avi");
    std::string folder, filename;
    app.emu_thread->runOnThread([&] {
        folder = S9xGetDirectory(SCREENSHOT_DIR);
        filename = S9xGetFilename(".avi", SCREENSHOT_DIR);
    }, true);
    dialog.setDirectory(QString::fromStdString(folder));
    dialog.selectFile(QString::fromStdString(S9xBasename(filename)));
    dialog.setNameFilters({ tr("AVI Files (*.avi)"), tr("All Files (*)") });

    if (dialog.exec() && !dialog.selectedFiles().empty())
    {
        std::string error;
        if (!app.startAVIRecording(dialog.selectedFiles()[0].toStdString(), error))
            QMessageBox::warning(this, tr("Record AVI"), QString::fromStdString(error));
    }

    app.unpause();
}

void EmuMainWindow::openFile()
{
    app.pause();
    QFileDialog dialog(this, tr("Open a ROM File"));
    dialog.setFileMode(QFileDialog::ExistingFile);
    dialog.setDirectory(QString::fromStdString(app.config->last_rom_folder));
    // .gb/.gbc route into the SGB subsystem in CMemory::LoadROM, and .sgb (plus
    // any GB dump under a foreign extension) is caught by the Nintendo-logo
    // content sniff, so Game Boy carts belong in the dialog alongside SNES ones.
    dialog.setNameFilters({ tr("ROM Files (*.sfc *.smc *.swc *.fig *.gd3 *.bs *.st *.bin *.cue *.iso *.gb *.gbc *.sgb *.msu *.msu1 *.zip *.gz)"),
                            tr("Super Nintendo ROM Files (*.sfc *.smc *.swc *.fig *.gd3 *.bs *.st *.bin *.cue *.iso)"),
                            tr("Game Boy ROM Files (*.gb *.gbc *.sgb)"),
                            tr("All Files (*)") });

    if (!dialog.exec() || dialog.selectedFiles().empty())
    {
        app.unpause();
        return;
    }

    auto filename = dialog.selectedFiles()[0];
    app.config->last_rom_folder = dialog.directory().canonicalPath().toStdString();

    openFile(filename.toStdString());
    app.unpause();
}

// An MSU-1 pack handed over as a plain .zip can't work: LoadZip() picks the
// largest entry, which is a multi-megabyte .pcm track rather than the cartridge,
// and S9xMSU1OpenFile() only reaches into an archive named <rom>.msu1. Renaming
// the archive fixes both at once, so offer that instead of loading garbage.
std::string EmuMainWindow::promptRenameMSU1Pack(const std::string &filename)
{
    QFileInfo info(QString::fromStdString(filename));

    if (info.suffix().compare("zip", Qt::CaseInsensitive) != 0)
        return filename;

    if (!S9xMSU1ZipHasMSU1Data(filename.c_str()))
        return filename;

    QString renamed = info.dir().filePath(info.completeBaseName() + ".msu1");

    if (QFileInfo::exists(renamed))
    {
        QMessageBox::warning(this, tr("MSU-1 Pack Detected"),
            tr("\"%1\" holds MSU-1 audio data, but \"%2\" already exists, so it "
               "can't be renamed. Load that file instead, or unpack the archive "
               "and load the ROM from the folder.")
                .arg(info.fileName(), QFileInfo(renamed).fileName()));
        return filename;
    }

    auto answer = QMessageBox::question(this, tr("MSU-1 Pack Detected"),
        tr("\"%1\" holds MSU-1 audio data. SuperSnes9x can only stream MSU-1 tracks "
           "out of an archive named \".msu1\".\n\n"
           "Rename it to \"%2\" and load it?")
            .arg(info.fileName(), QFileInfo(renamed).fileName()),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);

    if (answer != QMessageBox::Yes)
        return filename;

    if (!QFile::rename(QString::fromStdString(filename), renamed))
    {
        QMessageBox::warning(this, tr("MSU-1 Pack Detected"),
            tr("Couldn't rename \"%1\". Check that the folder is writable.")
                .arg(info.fileName()));
        return filename;
    }

    // the .zip is gone now, so don't leave it behind in the recent list
    auto &ru = app.config->recently_used;
    ru.erase(std::remove(ru.begin(), ru.end(), filename), ru.end());

    return renamed.toStdString();
}

bool EmuMainWindow::openFile(const std::string &original_filename)
{
    auto filename = promptRenameMSU1Pack(original_filename);

    if (app.openFile(filename))
    {
        auto &ru = app.config->recently_used;
        auto it = std::ranges::find(ru, filename);
        if (it != ru.end())
            ru.erase(it);
        ru.insert(ru.begin(), filename);
        populateRecentlyUsed();
        setCoreActionsEnabled(true);
        updateWindowTitle();
        if (!isFullScreen() && app.config->fullscreen_on_open)
            toggleFullscreen();

        if (!canvas)
            if (!createCanvas())
                return false;
        updateShaderSettingsItem();

        QApplication::sync();
        app.startGame();
        mouse_timer.start();
        tools->contentChanged();
        return true;
    }
    return false;
}


void EmuMainWindow::populateRecentlyUsed()
{
    recent_menu->clear();

    if (app.config->recently_used.empty())
    {
        auto action = recent_menu->addAction(tr("No recent files"));
        action->setDisabled(true);
        return;
    }

    while (app.config->recently_used.size() > 10)
        app.config->recently_used.pop_back();

    for (int i = 0; i < app.config->recently_used.size(); i++)
    {
        auto &string = app.config->recently_used[i];
        auto action = recent_menu->addAction(QString("&%1: %2")
            .arg(i)
            .arg(QDir::toNativeSeparators(QString::fromStdString(string))));
        connect(action, &QAction::triggered, [&, string] {
            openFile(string);
        });
    }

    recent_menu->addSeparator();
    auto action = recent_menu->addAction(tr("Clear Recent Files"));
    connect(action, &QAction::triggered, [&] {
        app.config->recently_used.clear();
        populateRecentlyUsed();
    });
}

#undef KeyPress
#undef KeyRelease
bool EmuMainWindow::event(QEvent *event)
{
    switch (event->type())
    {
    case QEvent::Close:
        if (lua_window && !lua_window->confirmClose())
        {
            event->ignore();
            return true;
        }
        if (gb_printer_window)
            gb_printer_window->close();
        // Notes what is open for next time, then closes it (not Lua, below).
        tools->shutdown();
        if (lua_window)
        {
            lua_window->saveSession();
            lua_window->releaseDebugger();
            lua_window->close();
        }
        // Scripts get their event.on_stop before the emulation thread goes;
        // the request first breaks any script stuck in a loop.
        S9xLuaRequestStop(0);
        if (app.emu_thread)
            app.emu_thread->runOnThread([] { S9xLuaShutdown(); }, true);
        app.suspendThread();
        if (isFullScreen())
        {
            toggleFullscreen();
        }
        QGuiApplication::processEvents();
        QGuiApplication::sync();
        app.stopThread();
        if (canvas)
            canvas->deinit();
        QGuiApplication::sync();
        event->accept();
        break;
    case QEvent::Resize:
        if (!isFullScreen() && !isMaximized())
        {
            app.config->main_window_width = ((QResizeEvent *)event)->size().width();
            app.config->main_window_height = ((QResizeEvent *)event)->size().height();
        }
        break;
    case QEvent::WindowActivate:
        handleFocusChange(true);
        break;
    case QEvent::WindowDeactivate:
        if (mouse_grabbed)
            toggleMouseGrab();
        // Focus moving to the audio waveform viewer, the printer or the Lua editor stays
        // within the emulator. Qt has already made it the active window here.
        if (!(audio_waveform_window && QApplication::activeWindow() == audio_waveform_window.data()) &&
            !(gb_printer_window && QApplication::activeWindow() == gb_printer_window.data()) &&
            !(lua_window && QApplication::activeWindow() == lua_window.data()))
            handleFocusChange(false);
        break;
    case QEvent::WindowStateChange:
    {
        auto scevent = (QWindowStateChangeEvent *)event;
        if (!(scevent->oldState() & Qt::WindowMinimized) && windowState() & Qt::WindowMinimized)
        {
            minimized_pause = true;
            app.pause();
        }
        else if (minimized_pause && !(windowState() & Qt::WindowMinimized))
        {
            minimized_pause = false;
            app.unpause();
        }

        break;
    }
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    {
        if (!mouse_grabbed && !gunAimsAtPointer())
            break;
        auto mouse_event = (QMouseEvent *)event;
        int button = 0;
        switch (mouse_event->button())
        {
        case Qt::LeftButton:
            button = 1;
            break;
        case Qt::RightButton:
            button = 2;
            break;
        case Qt::MiddleButton:
            button = 3;
            break;
        default:
            break;
        }
        if (button)
            app.reportMouseButton(button, event->type() == QEvent::MouseButtonPress);
        break;
    }
    case QEvent::MouseMove:
        if (mouse_grabbed)
        {
            auto center = mapToGlobal(rect().center());
            auto pos = QCursor::pos();
            auto delta = pos - center;
            if (delta.x() == 0 && delta.y() == 0)
                break;
            app.reportPointer(delta.x(), delta.y());
            QCursor::setPos(center);
        }
        else if (gunAimsAtPointer())
        {
            reportGunAim(((QMouseEvent *)event)->globalPosition().toPoint());
        }
        if (!cursor_visible)
        {
            if (canvas && !mouse_grabbed)
                canvas->setCursor(QCursor(Qt::ArrowCursor));
            cursor_visible = true;
            mouse_timer.start();
        }
        break;
    default:
        break;
    }

    return QMainWindow::event(event);
}

void EmuMainWindow::toggleFullscreen()
{
    if (isFullScreen())
    {
        if (app.config->adjust_for_vrr)
        {
            app.config->setVRRConfig(false);
            app.updateSettings();
        }
        setBypassCompositor(false);
        showNormal();
        menuBar()->setVisible(true);
        // Fullscreen owns the window size while it lasts, so the lock only
        // goes back on once the window is its own again.
        applyResizeLock();
    }
    else
    {
        if (app.config->adjust_for_vrr)
        {
            app.config->setVRRConfig(true);
            app.updateSettings();
        }
        QCursor::setPos(mapToGlobal(rect().center()));
        setMinimumSize(0, 0);
        setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
        showFullScreen();
        menuBar()->setVisible(false);
        setBypassCompositor(true);
    }
}

bool EmuMainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == canvas)
    {
        if (view3DMouse(event)) // Video > 3D has the canvas mouse while on
        {
            event->accept();
            return true;
        }
        if (event->type() == QEvent::Resize)
        {
            app.emu_thread->runOnThread([&] {
                canvas->resizeEvent((QResizeEvent *)event);
            }, true);
            event->accept();
            return true;
        }
        else if (event->type() == QEvent::Paint)
        {
            app.emu_thread->runOnThread([&] {
                canvas->paintEvent((QPaintEvent *)event);
            }, true);
            event->accept();
            return true;
        }
    }

    // A Tools shortcut in a tool window does what it does in the game window: a tool in
    // another Tool Window comes forward on its tab. Plain keys still type into fields.
    if ((event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride) &&
        watched != this && watched != canvas && !app.binding_callback && tools && watched->isWidgetType() &&
        tools->owns(static_cast<QWidget *>(watched)))
    {
        auto key_event = (QKeyEvent *)event;
        const auto mods = key_event->modifiers();
        const std::string name = app.toolShortcut(EmuBinding::keyboard(key_event->key(),
                                                                       mods.testFlag(Qt::ShiftModifier),
                                                                       mods.testFlag(Qt::AltModifier),
                                                                       mods.testFlag(Qt::ControlModifier),
                                                                       mods.testFlag(Qt::MetaModifier)));
        const bool typing = !(mods & (Qt::AltModifier | Qt::ControlModifier)) &&
                            (qobject_cast<QLineEdit *>(watched) || qobject_cast<QTextEdit *>(watched) ||
                             qobject_cast<QPlainTextEdit *>(watched) || qobject_cast<QAbstractSpinBox *>(watched));
        if (!name.empty() && !typing)
        {
            // Override: the key isn't a menu or widget shortcut here, it comes back as the press.
            if (event->type() == QEvent::KeyPress && !key_event->isAutoRepeat())
                toolShortcut(name);
            event->accept();
            return true;
        }
    }

    // The printer's shortcut closes its window from there too.
    if ((event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride) &&
        gb_printer_window && !app.binding_callback && watched->isWidgetType() &&
        static_cast<QWidget *>(watched)->window() == gb_printer_window)
    {
        auto key_event = (QKeyEvent *)event;
        const auto mods = key_event->modifiers();
        if (app.isShortcut(EmuBinding::keyboard(key_event->key(),
                                                mods.testFlag(Qt::ShiftModifier),
                                                mods.testFlag(Qt::AltModifier),
                                                mods.testFlag(Qt::ControlModifier),
                                                mods.testFlag(Qt::MetaModifier)), "GBPrinter"))
        {
            if (event->type() == QEvent::KeyPress && !key_event->isAutoRepeat())
                gbPrinterShortcut();
            event->accept();
            return true;
        }
    }

    if (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease)
        return false;

    if (watched != this && watched != canvas && !app.binding_callback)
        return false;

    auto key_event = (QKeyEvent *)event;

    if (mouse_grabbed && key_event->key() == Qt::Key_Escape && event->type() == QEvent::KeyPress)
    {
        toggleMouseGrab();
        return true;
    }

    if (isFullScreen() && key_event->key() == Qt::Key_Escape && event->type() == QEvent::KeyPress)
    {
        toggleFullscreen();
        return true;
    }

    auto binding = EmuBinding::keyboard(key_event->key(),
                                        key_event->modifiers().testFlag(Qt::ShiftModifier),
                                        key_event->modifiers().testFlag(Qt::AltModifier),
                                        key_event->modifiers().testFlag(Qt::ControlModifier),
                                        key_event->modifiers().testFlag(Qt::MetaModifier));

    if ((app.isBound(binding) || app.binding_callback) && !key_event->isAutoRepeat())
    {
        app.reportBinding(binding, event->type() == QEvent::KeyPress);
        event->accept();
        return true;
    }

    return false;
}

std::vector<std::string> EmuMainWindow::getDisplayDeviceList()
{
    if (!canvas)
        return { "Default" };
    return canvas->getDeviceList();
}

void EmuMainWindow::pauseContinue()
{
    if (manual_pause)
    {
        manual_pause = false;
        app.unpause();
    }
    else
    {
        manual_pause = true;
        app.pause();
        canvas->paintEvent(nullptr);
    }
}

bool EmuMainWindow::isActivelyDrawing()
{
    return (!app.isPaused() && app.isCoreActive());
}

void EmuMainWindow::output(uint8_t *buffer, int width, int height, QImage::Format format, int bytes_per_line, double frame_rate)
{
    if (canvas)
        canvas->output(buffer, width, height, format, bytes_per_line, frame_rate);
}

void EmuMainWindow::recreateUIAssets()
{
    app.emu_thread->runOnThread([&] {
        if (canvas)
            canvas->recreateUIAssets();
    }, true);
}

void EmuMainWindow::shaderChanged()
{
    app.emu_thread->runOnThread([&] {
        if (canvas)
            canvas->shaderChanged();
    });
    updateShaderSettingsItem();
}

void EmuMainWindow::updateShaderSettingsItem()
{
    // Shader Settings edits the parameters of a loaded shader preset, so it is
    // meaningless until a game is running (no canvas yet) with a preset
    // configured on a driver that can use one. The preset may still fail to
    // load; clicking then reports that instead of showing parameters.
    bool shader_configured = app.config->use_shader &&
                             !app.config->shader.empty() &&
                             app.config->display_driver != "qt";
    shader_settings_item->setEnabled(canvas != nullptr && shader_configured);
}

void EmuMainWindow::gameChanging()
{
    tools->close(ToolWindows::CheatEditor);
    tools->gameChanging();
    if (barcode_dialog)
        barcode_dialog->close();
}

void EmuMainWindow::showLuaWindow()
{
    tools->show(ToolWindows::LuaScripting);
}

void EmuMainWindow::raiseLuaWindow()
{
    tools->raise(ToolWindows::LuaScripting);
}

LuaScriptWindow *EmuMainWindow::luaWindow()
{
    if (!lua_window)
    {
        lua_window = new LuaScriptWindow(this, &app);
        tools->adopt(lua_window);
    }
    return lua_window;
}

QWidget *EmuMainWindow::existingLuaWindow()
{
    return lua_window;
}

void EmuMainWindow::toolShortcut(const std::string &name)
{
    tools->shortcut(name);
}

void EmuMainWindow::runLuaScript(const std::string &path)
{
    if (lua_window)
    {
        lua_window->openScript(QString::fromStdString(path), true);
        return;
    }
    int id = S9xLuaNewScriptId();
    app.emu_thread->runOnThread([id, path] { S9xLuaRunFile(id, path); });
}

void EmuMainWindow::luaDebugStopped(int script, bool stopped)
{
    if (stopped)
        luaWindow();
    if (!lua_window)
        return;
    if (stopped)
        lua_window->debuggerStopped(script);
    else
        lua_window->debuggerResumed();
}

void EmuMainWindow::setManualPause(bool paused)
{
    if (paused != manual_pause)
        pauseContinue();
}

void EmuMainWindow::toggleAudioWaveform()
{
    if (audio_waveform_window)
    {
        audio_waveform_window->close();
        return;
    }
    audio_waveform_window = new AudioWaveformWindow(this, &app);
    audio_waveform_window->show();
}

void EmuMainWindow::handleFocusChange(bool active)
{
    // A script stopped in the debugger already holds the emulator.
    if (S9xLuaDebugStoppedScript())
        return;

    if (active)
    {
        if (focus_pause)
        {
            focus_pause = false;
            app.unpause();
        }
        return;
    }

    if (app.config->pause_emulation_when_unfocused && !focus_pause
#ifdef KAILLERA_SUPPORT
        && !KailleraClientIsPlaying()
#endif
    )
    {
        focus_pause = true;
        app.pause();
    }
}

bool EmuMainWindow::gunAimsAtPointer()
{
    return canvas && app.isCoreActive() &&
           EmuConfig::portConfigurationUsesGun(app.config->port_configuration);
}

void EmuMainWindow::reportGunAim(const QPoint &global_pos)
{
    // Map the pointer through the letterboxed image onto the SNES screen,
    // the way the GTK port aims an ungrabbed gun. Outside the image counts
    // as off-screen, which the core reads as such.
    auto ratio = canvas->devicePixelRatio();
    auto image = canvas->applyAspect(QRect(0, 0, canvas->width() * ratio, canvas->height() * ratio));
    if (image.width() <= 0 || image.height() <= 0)
        return;

    auto pos = canvas->mapFromGlobal(global_pos) * ratio;
    int height = app.config->show_overscan ? 239 : 224;
    int x = (pos.x() - image.x()) * 256 / image.width();
    int y = (pos.y() - image.y()) * height / image.height();
    app.reportPointerAbsolute(x, y);
}

void EmuMainWindow::updatePortConfigurationMenu()
{
    for (int i = 0; i < (int)port_configuration_actions.size(); i++)
    {
        auto action = port_configuration_actions[i];
        if (!action)
            continue;
        action->setChecked(app.config->port_configuration == i);
        action->setEnabled(app.isPortConfigurationValid(i));
    }
    // A port-2 device leaves Joypad #1 in port 1, so Joypad(s) stays checked with it
    if (port2Device(app.config->port_configuration) && port_configuration_actions[EmuConfig::eJoypads])
        port_configuration_actions[EmuConfig::eJoypads]->setChecked(true);

    if (superscope_crosshair_action)
    {
        superscope_crosshair_action->setChecked(app.config->superscope_crosshair_visible);
        superscope_crosshair_action->setEnabled(app.config->port_configuration == EmuConfig::eSuperScope);
    }
}

// A menu entry's text with its shortcut's first binding: shortcuts can be rebound.
QString EmuMainWindow::withShortcut(const QString &text, const char *shortcut)
{
    for (int i = 0; i < EmuConfig::num_shortcuts; i++)
    {
        if (strcmp(EmuConfig::getShortcutNames()[i], shortcut) != 0)
            continue;
        for (int b = 0; b < EmuConfig::allowed_bindings; b++)
        {
            auto &binding = app.config->binding.shortcuts[i * EmuConfig::allowed_bindings + b];
            if (binding.type != EmuBinding::None)
                return text + QStringLiteral("\t") + QString::fromStdString(binding.to_string());
        }
    }
    return text;
}

void EmuMainWindow::toggleInputDisplay()
{
    const bool on = !app.config->show_pressed_keys;
    app.config->show_pressed_keys = on;
    app.emu_thread->runOnThread([on] {
        Settings.DisplayPressedKeys = on ? 2 : 0;
        S9xSetInfoString(on ? "Input display enabled." : "Input display disabled.");
    });
    if (g_emu_settings_window) // the General panel's box follows
        g_emu_settings_window->general_panel->checkBox_show_pressed_keys->setChecked(on);
}

// Running, the next frame shows a change; paused, nothing else would.
void EmuMainWindow::show3DChange()
{
    if (app.isPaused())
        app.emu_thread->runOnThread([this] { app.core->presentAgain(); });
}

void EmuMainWindow::set3DView(bool on)
{
    if (on && mouse_grabbed) // the mouse turns the stack now
        toggleMouseGrab();
    bool done = false;
    app.emu_thread->runOnThread([&] {
        done = app.core->set3DView(on);
        if (done)
            S9xSetInfoString(on ? "3D View: drag turns, right-drag moves, wheel zooms, Ctrl+wheel spreads, double-click resets."
                                : "3D View off.");
    }, true);
    view3d_drag = 0;
    if (done)
        show3DChange();
    update3DAnimation();
    sync3DSettings();
}

void EmuMainWindow::reset3DView()
{
    app.core->change3DView([](layer3d::View &v) { v = layer3d::DefaultView(); });
    if (app.core->view3D())
        show3DChange();
}

// The Settings amounts of layer3d::Options, from one to another (the switches left alone).
static void Copy3DAmounts(const layer3d::Options &from, layer3d::Options &to)
{
    to.tiles = from.tiles;
    std::copy(from.layerDepth, from.layerDepth + layer3d::kLayers, to.layerDepth);
    std::copy(from.layerPosition, from.layerPosition + layer3d::kLayers, to.layerPosition);
    to.solidTiles = from.solidTiles;
    to.roundness = from.roundness;
    to.edgeRadius = from.edgeRadius;
    to.shape = from.shape;
    to.lightDirection = from.lightDirection;
    to.lightHeight = from.lightHeight;
    std::copy(from.layerShadow, from.layerShadow + layer3d::kLayers, to.layerShadow);
    to.shadowTilt = from.shadowTilt;
    to.blur = from.blur;
    to.hazeAmount = from.hazeAmount;
    to.eyeDistance = from.eyeDistance;
}

void EmuMainWindow::set3DSwitch(const std::function<void(layer3d::Options &)> &change)
{
    app.core->change3DOptions(change);
    if (app.core->view3D())
        show3DChange();
    sync3DSettings();
    update3DAnimation();
}

void EmuMainWindow::edit3DAmounts(const std::function<void(layer3d::Options &)> &edit)
{
    layer3d::Options edited = app.core->view3DOptions();
    edit(edited);
    app.core->set3DAmounts(edited);
    keep3DAmounts();
    if (app.core->view3D())
    {
        show3DChange();
        view3d_anim_timer.start();   // paused, the stack may ease to its new place; the tick stops it when settled
    }
    sync3DSettings();
}

void EmuMainWindow::keep3DAmounts()
{
    const layer3d::Options global = app.core->view3DOptions();
    EmuConfig &c = *app.config;
    std::copy(global.layerDepth, global.layerDepth + layer3d::kLayers, c.view3d_layer_depth);
    std::copy(global.layerPosition, global.layerPosition + layer3d::kLayers, c.view3d_layer_position);
    c.view3d_depth_by_tile = global.tiles;
    c.view3d_solid_tiles = global.solidTiles;
    c.view3d_roundness = global.roundness;
    c.view3d_edge_radius = global.edgeRadius;
    c.view3d_shape = global.shape;
    c.view3d_light_direction = global.lightDirection;
    c.view3d_light_height = global.lightHeight;
    std::copy(global.layerShadow, global.layerShadow + layer3d::kLayers, c.view3d_layer_shadow);
    c.view3d_shadow_tilt = global.shadowTilt;
    c.view3d_blur = global.blur;
    c.view3d_haze = global.hazeAmount;
    c.view3d_eye_distance = global.eyeDistance;
}

bool EmuMainWindow::load3DProfile(const std::string &name)
{
    layer3d::Options loaded = app.core->view3DOptions();
    if (!layer3d::LoadProfile(name, loaded))
        return false;
    app.core->change3DOptions([&loaded](layer3d::Options &o) { o = loaded; });
    keep3DAmounts();
    if (app.core->view3D())
    {
        show3DChange();
        view3d_anim_timer.start();   // as edit3DAmounts
    }
    sync3DSettings();
    return true;
}

void EmuMainWindow::update3DAnimation()
{
    if (app.core->view3D() && (layer3d::Animating(app.core->view3DOptions()) || view3d_pointer_dirty))
    {
        if (!view3d_anim_timer.isActive())
            view3d_anim_timer.start();
    }
    else
        view3d_anim_timer.stop();
}

void EmuMainWindow::tick3DAnimation()
{
    if (!app.core->view3D())
    {
        view3d_pointer_dirty = false;
        view3d_anim_timer.stop();
        return;
    }
    const bool animating = layer3d::Animating(app.core->view3DOptions());
    if (app.isPaused() && (animating || view3d_pointer_dirty))
        show3DChange();
    view3d_pointer_dirty = false;
    if (!animating)
        view3d_anim_timer.stop();
}

// Save Turntable GIF... and Export 3D Model...: a file to write, then the work on the emulation
// thread, where Render is.
static bool Save3DFile(EmuMainWindow *window, EmuApplication &app, const QString &title, const QString &suffix,
                       const QStringList &filters, const std::string &name,
                       const std::function<bool(const std::string &, const layer3d::View &, const layer3d::Options &, float)> &save)
{
    QFileDialog dialog(window, title);
    dialog.setFileMode(QFileDialog::AnyFile);
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix(suffix);
    dialog.setDirectory(QString::fromStdString(S9xGetDirectory(SCREENSHOT_DIR)));
    dialog.selectFile(QString::fromStdString(name));
    dialog.setNameFilters(filters);
    if (!dialog.exec() || dialog.selectedFiles().empty())
        return true;
    const std::string path = dialog.selectedFiles()[0].toStdString();
    const layer3d::View view = app.core->view3DView();
    const layer3d::Options options = app.core->view3DOptions();
    bool done = false;
    app.emu_thread->runOnThread([&] {
        // The flat picture's shape, as the 3D frame is shown (Present3D's size).
        const int w = (SNES_WIDTH + 2 * S9xWidescreenColumns()) * 2;
        const int h = (Settings.ShowOverscan ? SNES_HEIGHT_EXTENDED : SNES_HEIGHT) * 2;
        float par = 1.0f, aspect = (float)w / h;
        if (app.core->shape_3d)
            app.core->shape_3d(w, h, &par, &aspect);
        done = save(path, view, options, aspect);
    }, true);
    const std::string file = S9xBasename(path);
    if (done)
        app.showMessage(title.toStdString() + ": " + file);
    else
        QMessageBox::warning(window, title, QObject::tr("Couldn't write %1.").arg(QString::fromStdString(file)));
    return done;
}

void EmuMainWindow::save3DTurntable()
{
    if (!app.isCoreActive() || !app.core->view3D())
        return;
    app.pause();
    Save3DFile(this, app, tr("Save Turntable GIF"), "gif", { tr("GIF Images (*.gif)"), tr("All Files (*)") },
               S9xBasenameNoExt(Memory.ROMFilename) + "-turntable.gif",
               [](const std::string &path, const layer3d::View &v, const layer3d::Options &o, float aspect) {
                   return layer3d::SaveTurntable(path.c_str(), v, o, aspect);
               });
    app.unpause();
    show3DChange();
}

void EmuMainWindow::export3DModel()
{
    if (!app.isCoreActive() || !app.core->view3D())
        return;
    app.pause();
    Save3DFile(this, app, tr("Export 3D Model"), "obj", { tr("Wavefront OBJ (*.obj)"), tr("STL (*.stl)") },
               S9xBasenameNoExt(Memory.ROMFilename) + "-3d.obj",
               [](const std::string &path, const layer3d::View &, const layer3d::Options &o, float aspect) {
                   return layer3d::ExportModel(path.c_str(), o, aspect);
               });
    app.unpause();
    show3DChange();
}

// win32's IDD_3D_SETTINGS: Enable, the menu's switches (Apply Depth, Smoothing, AntiAliasing, Shadows,
// Tilt-Shift, Haze, Stereo 3D) and the amounts they use, each change shown at once. The amounts
// are this game's when it keeps its own (Per-Game Settings), else the config's.
void EmuMainWindow::open3DSettings()
{
    if (view3d_settings)
    {
        view3d_settings->raise();
        view3d_settings->activateWindow();
        return;
    }
    auto dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("3D Display Settings"));
    view3d_settings = dialog;

    auto layout = new QVBoxLayout(dialog);
    auto enable = new QCheckBox(tr("E&nable 3D Display")); // the menu's Enable
    layout->addWidget(enable);
    auto body = new QWidget; // the rest, greyed with 3D off as in the menu
    auto columns = new QHBoxLayout(body);
    columns->setContentsMargins(0, 0, 0, 0);
    auto left = new QVBoxLayout, right = new QVBoxLayout;
    columns->addLayout(left);
    columns->addLayout(right);
    layout->addWidget(body);
    // The number beside a slider, typed into too: "+" before a nearer position, and Enter takes
    // the number instead of pressing Close.
    class Number : public QSpinBox
    {
      public:
        bool sign = false;

      protected:
        QString textFromValue(int value) const override
        {
            return (sign && value > 0 ? "+" : "") + QSpinBox::textFromValue(value);
        }
        void keyPressEvent(QKeyEvent *event) override
        {
            QSpinBox::keyPressEvent(event);
            if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
                event->accept();
        }
    };
    struct Row
    {
        QSlider *slider;
        QLabel *label;
        Number *value;
    };
    auto addNumber = [](QSlider *slider, const QString &suffix, bool sign) {
        auto number = new Number;
        number->sign = sign;
        number->setRange(slider->minimum(), slider->maximum());
        number->setSuffix(suffix);
        number->setButtonSymbols(QAbstractSpinBox::NoButtons);
        number->setCorrectionMode(QAbstractSpinBox::CorrectToNearestValue);   // out of range: the nearest end
        number->setAlignment(Qt::AlignCenter);
        number->setMinimumWidth(48);
        QObject::connect(number, &QSpinBox::valueChanged, slider, &QSlider::setValue);
        QObject::connect(number, &QAbstractSpinBox::editingFinished, number, [number, slider] {
            const QSignalBlocker quiet(number);
            number->setValue(slider->value());   // as the amount stands, should the slider have moved meanwhile
        });
        return number;
    };
    auto addRow = [addNumber](QGridLayout *grid, int row, const QString &text, int lo, int hi, const QString &suffix) {
        auto label = new QLabel(text);
        label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        auto slider = new QSlider(Qt::Horizontal);
        slider->setRange(lo, hi);
        slider->setMinimumWidth(180);
        auto value = addNumber(slider, suffix, false);
        grid->addWidget(label, row, 0);
        grid->addWidget(slider, row, 1);
        grid->addWidget(value, row, 2);
        return Row{ slider, label, value };
    };
    struct Choice
    {
        QComboBox *combo;
        QLabel *label;
    };
    auto addChoice = [](QGridLayout *grid, int row, const QString &text, const QStringList &items) {
        auto label = new QLabel(text);
        label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        auto combo = new QComboBox;
        combo->addItems(items);
        grid->addWidget(label, row, 0);
        grid->addWidget(combo, row, 1, 1, 2);
        return Choice{ combo, label };
    };
    const QString degrees = QString(QChar(0x00B0));

    // Each layer's thickness and place in the stack, as gfx.h orders them: BG1-4, the sprites, the backdrop.
    auto depth_box = new QGroupBox(tr("Layers"));
    auto depth_grid = new QGridLayout(depth_box);
    auto depth_on = new QCheckBox(tr("Apply &Depth"));
    depth_grid->addWidget(depth_on, 0, 0);
    auto thickness_title = new QLabel(tr("Thickness"));
    thickness_title->setAlignment(Qt::AlignCenter);
    depth_grid->addWidget(thickness_title, 0, 1, 1, 2);
    auto position_title = new QLabel(tr("Position (+ nearer)"));
    position_title->setAlignment(Qt::AlignCenter);
    depth_grid->addWidget(position_title, 0, 3, 1, 2);
    const QString names[layer3d::kLayers] = { tr("BG1:"), tr("BG2:"), tr("BG3:"), tr("BG4:"), tr("Sprites:"), tr("Backdrop:") };
    std::vector<Row> layers, positions;
    for (int l = 0; l < layer3d::kLayers; l++)
    {
        layers.push_back(addRow(depth_grid, l + 1, names[l], layer3d::kLayerDepthMin, layer3d::kLayerDepthMax, ""));
        auto slider = new QSlider(Qt::Horizontal);   // beside it, its row's label serving both
        slider->setRange(layer3d::kLayerPositionMin, layer3d::kLayerPositionMax);
        slider->setPageStep(10);
        slider->setMinimumWidth(180);
        auto value = addNumber(slider, "", true);
        depth_grid->addWidget(slider, l + 1, 3);
        depth_grid->addWidget(value, l + 1, 4);
        positions.push_back(Row{ slider, nullptr, value });
    }
    auto tiles = new QCheckBox(tr("Depth by tile and sprite"));
    depth_grid->addWidget(tiles, layer3d::kLayers + 1, 0, 1, 3);
    Row solid = addRow(depth_grid, layer3d::kLayers + 2, tr("Solid tiles:"), layer3d::kSolidTilesMin, layer3d::kSolidTilesMax, "%");
    Choice shape = addChoice(depth_grid, layer3d::kLayers + 3, tr("Shape:"), { tr("Slabs"), tr("Clay"), tr("Voxels") });
    left->addWidget(depth_box);

    auto smooth_box = new QGroupBox(tr("Smoothing"));
    auto smooth_grid = new QGridLayout(smooth_box);
    auto smooth_on = new QCheckBox(tr("Apply &Smoothing"));
    smooth_grid->addWidget(smooth_on, 0, 0, 1, 3);
    Row round = addRow(smooth_grid, 1, tr("Roundness:"), layer3d::kRoundnessMin, layer3d::kRoundnessMax, "");
    auto round_on = new QCheckBox(tr("Apply Round Sharp Ed&ges"));
    smooth_grid->addWidget(round_on, 2, 0, 1, 3);
    Row edge = addRow(smooth_grid, 3, tr("Edge radius:"), layer3d::kEdgeRadiusMin, layer3d::kEdgeRadiusMax, "");
    left->addWidget(smooth_box);

    auto aa_on = new QCheckBox(tr("Apply &AntiAliasing"));
    left->addWidget(aa_on);

    // Saved settings in the Profiles folder, as the tile viewers keep their layer stacks: picking a
    // name loads it, typing one names the next Save.
    auto profile_box = new QGroupBox(tr("Profile"));
    auto profile_layout = new QVBoxLayout(profile_box);
    auto profile = new QComboBox;
    profile->setEditable(true);
    profile->setInsertPolicy(QComboBox::NoInsert);
    profile->lineEdit()->setMaxLength(120);
    profile_layout->addWidget(profile);
    auto profile_buttons = new QHBoxLayout;
    auto profile_save = new QPushButton(tr("Save"));
    auto profile_load = new QPushButton(tr("Load"));
    auto profile_delete = new QPushButton(tr("Delete"));
    profile_buttons->addWidget(profile_save);
    profile_buttons->addWidget(profile_load);
    profile_buttons->addWidget(profile_delete);
    profile_buttons->addStretch();
    profile_layout->addLayout(profile_buttons);
    left->addWidget(profile_box);
    left->addStretch();

    auto light_box = new QGroupBox(tr("Lighting"));
    auto light_grid = new QGridLayout(light_box);
    auto shadows_on = new QCheckBox(tr("Apply Shado&ws"));
    light_grid->addWidget(shadows_on, 0, 0, 1, 3);
    Row light_dir = addRow(light_grid, 1, tr("Light direction:"), layer3d::kLightDirectionMin, layer3d::kLightDirectionMax, degrees);
    Row light_height = addRow(light_grid, 2, tr("Light height:"), layer3d::kLightHeightMin, layer3d::kLightHeightMax, degrees);
    Row shadow_tilt = addRow(light_grid, 3, tr("Shadow tilt:"), layer3d::kShadowTiltMin, layer3d::kShadowTiltMax, degrees);
    // Each layer's shadow: BG1-4 and the sprites (the backdrop, at the back, casts none).
    const int kShadowLayers = 5;
    const QString shadow_names[kShadowLayers] = { tr("BG1 shadow:"), tr("BG2 shadow:"), tr("BG3 shadow:"), tr("BG4 shadow:"), tr("Sprite shadow:") };
    std::vector<Row> layer_shadows;
    for (int l = 0; l < kShadowLayers; l++)
        layer_shadows.push_back(addRow(light_grid, 4 + l, shadow_names[l], layer3d::kShadowStrengthMin, layer3d::kShadowStrengthMax, "%"));
    right->addWidget(light_box);

    auto diorama_box = new QGroupBox(tr("Diorama"));
    auto diorama_grid = new QGridLayout(diorama_box);
    auto tilt_on = new QCheckBox(tr("Apply Tilt-Shi&ft"));
    diorama_grid->addWidget(tilt_on, 0, 0, 1, 3);
    Row blur = addRow(diorama_grid, 1, tr("Blur:"), layer3d::kBlurMin, layer3d::kBlurMax, "");
    auto haze_on = new QCheckBox(tr("Apply &Haze"));
    diorama_grid->addWidget(haze_on, 2, 0, 1, 3);
    Row haze = addRow(diorama_grid, 3, tr("Haze:"), layer3d::kHazeAmountMin, layer3d::kHazeAmountMax, "%");
    right->addWidget(diorama_box);

    auto stereo_box = new QGroupBox(tr("Stereo 3D"));
    auto stereo_grid = new QGridLayout(stereo_box);
    Choice stereo = addChoice(stereo_grid, 0, tr("Mode:"), { tr("Off"), tr("Red/Cyan Glasses"), tr("Side by Side"), tr("Cross-Eye") });
    Row eye = addRow(stereo_grid, 1, tr("Eye distance:"), layer3d::kEyeDistanceMin, layer3d::kEyeDistanceMax, "");
    right->addWidget(stereo_box);

    right->addStretch();

    // Right-click a slider: just that one back to its default (the action's data), greyed when it is.
    const layer3d::Options standard;
    auto resettable = [reset = tr("Reset to Default")](const Row &row, int fallback) {
        const QString shown = (row.value->sign && fallback > 0 ? "+" : "") + QString::number(fallback) + row.value->suffix();
        auto action = new QAction(reset + " (" + shown + ")", row.slider);
        action->setData(fallback);
        QObject::connect(action, &QAction::triggered, row.slider, [slider = row.slider, fallback] { slider->setValue(fallback); });
        row.slider->addAction(action);
        row.slider->setContextMenuPolicy(Qt::ActionsContextMenu);
    };
    for (int l = 0; l < layer3d::kLayers; l++)
    {
        resettable(layers[l], standard.layerDepth[l]);
        resettable(positions[l], standard.layerPosition[l]);
    }
    resettable(solid, standard.solidTiles);
    resettable(round, standard.roundness);
    resettable(edge, standard.edgeRadius);
    resettable(light_dir, standard.lightDirection);
    resettable(light_height, standard.lightHeight);
    resettable(shadow_tilt, standard.shadowTilt);
    for (size_t l = 0; l < layer_shadows.size(); l++)
        resettable(layer_shadows[l], standard.layerShadow[l]);
    resettable(blur, standard.blur);
    resettable(haze, standard.hazeAmount);
    resettable(eye, standard.eyeDistance);

    auto buttons = new QHBoxLayout;
    auto defaults = new QPushButton(tr("&Defaults"));
    auto close = new QPushButton(tr("&Close"));
    close->setDefault(true);
    buttons->addWidget(defaults);
    buttons->addWidget(new QLabel(tr("Right-click a slider to reset just that one.")));
    buttons->addStretch();
    buttons->addWidget(close);
    layout->addLayout(buttons);

    // Hover help, in the same words as win32's control_tips.cpp and GTK's dialog.
    auto tip = [](std::initializer_list<QWidget *> widgets, const QString &text) {
        for (QWidget *w : widgets)
            if (w)
                w->setToolTip(text);
    };
    auto tip_row = [tip](const Row &row, const QString &text) { tip({ row.slider, row.label, row.value }, text); };
    tip({ enable }, tr("Show the game's layers as planes in 3D, as the menu's Enable does."));
    tip({ depth_on }, tr("Give the layers thickness, so their pixels stand out from each plane."));
    for (int l = 0; l < layer3d::kLayers; l++)   // the row's name stays plain: it serves both sliders
    {
        tip({ layers[l].slider, layers[l].value }, tr("How far this layer's pixels stand out, in pixels. 0: flat."));
        tip_row(positions[l], tr("Move this layer nearer (+) or farther (-) in the stack. Planes are usually 40 apart."));
    }
    tip({ tiles }, tr("Solid tiles and bigger sprites stand out further than the rest of their layer."));
    tip_row(solid, tr("A solid tile's thickness (one with no see-through pixels), in percent of its layer's."));
    tip({ shape.combo, shape.label }, tr("Slabs: flat steps. Clay: puffed up from the outline. Voxels: each pixel a small cube."));
    tip({ smooth_on }, tr("Round the layers' outlines and straighten their pixel steps."));
    tip_row(round, tr("How much Smoothing rounds the corners."));
    tip({ round_on }, tr("Round off the sharp edge where each raised face meets its sides. Needs Apply Depth."));
    tip_row(edge, tr("How far in from each edge the rounding reaches, in pixels."));
    tip({ aa_on }, tr("Smooth the jagged edges between surfaces (FXAA)."));
    tip({ profile }, tr("Saved 3D settings, for any game. Type a name and Save, or pick one to load it."));
    tip({ profile_save }, tr("Save the current settings under the typed name."));
    tip({ profile_load }, tr("Load the named profile."));
    tip({ profile_delete }, tr("Delete the named profile."));
    tip({ shadows_on }, tr("Each layer casts a shadow on what lies behind it."));
    tip_row(light_dir, tr("Where the light comes from, in degrees clockwise from the top."));
    tip_row(light_height, tr("How high the light is above the layers. Lower: longer shadows."));
    tip_row(shadow_tilt, tr("0: shadows fall on the layers behind. 90: they lie on the ground from each shape's foot."));
    for (const Row &row : layer_shadows)
        tip_row(row, tr("How dark this layer's shadow is. 0: none."));
    tip({ tilt_on }, tr("Blur what is nearer or farther than the play layer, like a miniature photo."));
    tip_row(blur, tr("How strong the Tilt-Shift blur is."));
    tip({ haze_on }, tr("Fade farther layers toward the backdrop's color."));
    tip_row(haze, tr("How strong the haze is."));
    tip({ stereo.combo, stereo.label }, tr("A picture for each eye: red/cyan glasses, side by side (VR viewers, 3D TVs), or cross-eyed viewing."));
    tip_row(eye, tr("How far apart the two eyes' views are. More: stronger depth."));
    tip({ defaults }, tr("Reset the sliders, Shape and Depth by tile and sprite. The Apply switches and Stereo mode stay as they are."));

    // The controls as the switches and the amounts stand, without echoing changes back while
    // they are set; a switched-off feature's amounts greyed.
    auto show = [=, this] {
        auto set = [](const Row &row, int value, bool enabled) {
            QSignalBlocker quiet(row.slider);
            row.slider->setValue(value);
            if (!row.value->hasFocus())   // being typed into: left as typed
            {
                const QSignalBlocker quiet_number(row.value);
                row.value->setValue(row.slider->value());
            }
            for (QAction *reset : row.slider->actions())
                reset->setEnabled(row.slider->value() != reset->data().toInt());
            for (QWidget *w : { (QWidget *)row.slider, (QWidget *)row.label, (QWidget *)row.value })
                if (w)
                    w->setEnabled(enabled);
        };
        auto check = [](QCheckBox *box, bool on, bool enabled) {
            QSignalBlocker quiet(box);
            box->setChecked(on);
            box->setEnabled(enabled);
        };
        auto choose = [](const Choice &choice, int index, bool enabled) {
            QSignalBlocker quiet(choice.combo);
            choice.combo->setCurrentIndex(index);
            choice.combo->setEnabled(enabled);
            choice.label->setEnabled(enabled);
        };
        const layer3d::Options o = app.core->view3DOptions();
        const layer3d::Options &a = o;
        check(enable, app.core->view3D(), true);
        body->setEnabled(app.core->view3D());
        defaults->setEnabled(app.core->view3D());
        check(depth_on, o.depth, true);
        check(smooth_on, o.smooth, true);
        check(aa_on, o.antialias, true);
        check(tiles, a.tiles, o.depth);
        for (int l = 0; l < layer3d::kLayers; l++)
        {
            set(layers[l], a.layerDepth[l], o.depth);
            set(positions[l], a.layerPosition[l], true);
        }
        set(solid, a.solidTiles, o.depth && a.tiles);
        choose(shape, a.shape, o.depth);
        set(round, a.roundness, o.smooth);
        check(round_on, o.roundEdges, true);
        set(edge, a.edgeRadius, o.depth && o.roundEdges);   // edges only with depth
        check(shadows_on, o.shadows, true);
        set(light_dir, a.lightDirection, o.shadows);
        set(light_height, a.lightHeight, o.shadows);
        set(shadow_tilt, a.shadowTilt, o.shadows);
        for (size_t l = 0; l < layer_shadows.size(); l++)
            set(layer_shadows[l], a.layerShadow[l], o.shadows);
        check(tilt_on, o.tiltShift, true);
        set(blur, a.blur, o.tiltShift);
        check(haze_on, o.haze, true);
        set(haze, a.hazeAmount, o.haze);
        choose(stereo, o.stereo, true);
        set(eye, a.eyeDistance, o.stereo != layer3d::kStereoOff);
    };
    view3d_settings_sync = show;
    connect(dialog, &QObject::destroyed, this, [this] { view3d_settings_sync = nullptr; });

    // A switch ticked here does what the menu's does.
    auto toggle = [this](void (Snes9xController::*set)(bool), bool on) {
        (app.core->*set)(on);
        if (app.core->view3D())
            show3DChange();
        sync3DSettings();
    };
    connect(enable, &QCheckBox::toggled, this, [this](bool on) { set3DView(on); });
    connect(depth_on, &QCheckBox::toggled, this, [toggle](bool on) { toggle(&Snes9xController::set3DDepth, on); });
    connect(smooth_on, &QCheckBox::toggled, this, [toggle](bool on) { toggle(&Snes9xController::set3DSmooth, on); });
    connect(aa_on, &QCheckBox::toggled, this, [toggle](bool on) { toggle(&Snes9xController::set3DAntiAlias, on); });
    auto flag = [this](bool layer3d::Options::*field) {
        return [this, field](bool on) { set3DSwitch([field, on](layer3d::Options &o) { o.*field = on; }); };
    };
    connect(round_on, &QCheckBox::toggled, this, flag(&layer3d::Options::roundEdges));
    connect(shadows_on, &QCheckBox::toggled, this, flag(&layer3d::Options::shadows));
    connect(tilt_on, &QCheckBox::toggled, this, flag(&layer3d::Options::tiltShift));
    connect(haze_on, &QCheckBox::toggled, this, flag(&layer3d::Options::haze));
    connect(stereo.combo, &QComboBox::currentIndexChanged, this, [this](int index) {
        set3DSwitch([index](layer3d::Options &o) { o.stereo = std::clamp(index, 0, layer3d::kStereoCount - 1); });
    });

    auto profile_name = [profile] { return layer3d::ProfileName(profile->currentText().toStdString()); };
    auto fill_profiles = [profile](const std::string &keep) {
        const QSignalBlocker quiet(profile);
        profile->clear();
        for (const std::string &name : layer3d::ProfileNames())
            profile->addItem(QString::fromStdString(name));
        profile->setCurrentIndex(-1);
        profile->setEditText(QString::fromStdString(keep));
    };
    auto load_profile = [this](const std::string &name) {
        if (!load3DProfile(name))
            QApplication::beep();
    };
    connect(profile, &QComboBox::textActivated, this,
            [load_profile](const QString &text) { load_profile(layer3d::ProfileName(text.toStdString())); });
    connect(profile_load, &QPushButton::clicked, this, [load_profile, profile_name] { load_profile(profile_name()); });
    connect(profile_save, &QPushButton::clicked, this, [this, dialog, profile_name, fill_profiles] {
        const std::string name = profile_name();
        if (name.empty())
        {
            QMessageBox::information(dialog, tr("3D Display Settings"), tr("Type a name for the profile first."));
            return;
        }
        if (!layer3d::SaveProfile(name, app.core->view3DOptions()))
        {
            QMessageBox::warning(dialog, tr("3D Display Settings"), tr("Could not write the profile to the Profiles folder."));
            return;
        }
        fill_profiles(name);
    });
    connect(profile_delete, &QPushButton::clicked, this, [dialog, profile_name, fill_profiles] {
        const std::string name = profile_name();
        const std::vector<std::string> names = layer3d::ProfileNames();
        if (std::find(names.begin(), names.end(), name) == names.end())
        {
            QApplication::beep();
            return;
        }
        if (QMessageBox::question(dialog, tr("3D Display Settings"),
                                  tr("Delete the profile \"%1\"?").arg(QString::fromStdString(name))) != QMessageBox::Yes)
            return;
        if (!layer3d::DeleteProfile(name))
        {
            QMessageBox::warning(dialog, tr("3D Display Settings"), tr("Could not write the profile to the Profiles folder."));
            return;
        }
        fill_profiles("");
    });
    fill_profiles("");

    // An amount changed: into the config, the picture following.
    auto amount = [this](int layer3d::Options::*field) {
        return [this, field](int value) { edit3DAmounts([field, value](layer3d::Options &a) { a.*field = value; }); };
    };
    for (int l = 0; l < layer3d::kLayers; l++)
    {
        connect(positions[l].slider, &QSlider::valueChanged, this, [this, l](int value) {
            edit3DAmounts([l, value](layer3d::Options &a) { a.layerPosition[l] = value; });
        });
        connect(layers[l].slider, &QSlider::valueChanged, this, [this, l](int value) {
            edit3DAmounts([l, value](layer3d::Options &a) { a.layerDepth[l] = value; });
        });
    }
    connect(solid.slider, &QSlider::valueChanged, this, amount(&layer3d::Options::solidTiles));
    connect(round.slider, &QSlider::valueChanged, this, amount(&layer3d::Options::roundness));
    connect(edge.slider, &QSlider::valueChanged, this, amount(&layer3d::Options::edgeRadius));
    connect(shape.combo, &QComboBox::currentIndexChanged, this, amount(&layer3d::Options::shape));
    connect(light_dir.slider, &QSlider::valueChanged, this, amount(&layer3d::Options::lightDirection));
    connect(light_height.slider, &QSlider::valueChanged, this, amount(&layer3d::Options::lightHeight));
    connect(shadow_tilt.slider, &QSlider::valueChanged, this, amount(&layer3d::Options::shadowTilt));
    for (size_t l = 0; l < layer_shadows.size(); l++)
        connect(layer_shadows[l].slider, &QSlider::valueChanged, this, [this, l](int value) {
            edit3DAmounts([l, value](layer3d::Options &a) { a.layerShadow[l] = value; });
        });
    connect(blur.slider, &QSlider::valueChanged, this, amount(&layer3d::Options::blur));
    connect(haze.slider, &QSlider::valueChanged, this, amount(&layer3d::Options::hazeAmount));
    connect(eye.slider, &QSlider::valueChanged, this, amount(&layer3d::Options::eyeDistance));
    connect(tiles, &QCheckBox::toggled, this, [this](bool on) {
        edit3DAmounts([on](layer3d::Options &a) { a.tiles = on; });
    });
    connect(defaults, &QPushButton::clicked, this, [this] {   // the amounts only, not the switches
        edit3DAmounts([](layer3d::Options &a) { Copy3DAmounts(layer3d::Options(), a); });
    });
    connect(close, &QPushButton::clicked, dialog, &QDialog::close);

    show();
    dialog->show();
}

void EmuMainWindow::sync3DSettings()
{
    if (view3d_settings && view3d_settings_sync)
        view3d_settings_sync();
}

void EmuMainWindow::set3DFrames(bool on)
{
    app.core->set3DFrames(on);
    if (app.core->view3D())
        show3DChange();
}

// Left drag turns the stack, right or middle drag moves it, the wheel zooms, Ctrl+wheel
// spreads it, a double-click puts the view back. With the Tile Painter on, a click (no drag)
// paints: left raises, right lowers, middle changes the shape. None of it reaches the SNES mouse or gun.
bool EmuMainWindow::view3DMouse(QEvent *event)
{
    const QEvent::Type type = event->type();
    if (!app.core->view3D() ||
        (type != QEvent::MouseButtonDblClick && type != QEvent::MouseButtonPress && type != QEvent::MouseButtonRelease &&
         type != QEvent::MouseMove && type != QEvent::Leave && type != QEvent::Wheel))
        return false;
    const bool painter = app.core->view3DOptions().painter;
    auto pointer = [this](const QPointF &at) {   // the pointer's place in the 3D frame
        const int w = canvas ? canvas->width() : width(), h = canvas ? canvas->height() : height();
        return QPointF(w > 0 ? at.x() / w : 0.0, h > 0 ? at.y() / h : 0.0);
    };
    switch (event->type())
    {
    case QEvent::MouseButtonDblClick:
        if (!painter)
        {
            if (static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton)
            {
                view3d_drag = 0;
                reset3DView();
            }
            return true;
        }
        [[fallthrough]];   // painting: the second click of a pair paints too
    case QEvent::MouseButtonPress:
    {
        auto mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() == Qt::LeftButton)
            view3d_drag = 1;
        else if (mouse->button() == Qt::RightButton || mouse->button() == Qt::MiddleButton)
            view3d_drag = 2;
        view3d_last = mouse->position();
        view3d_press = mouse->position();
        view3d_press_button = mouse->button();
        view3d_moved = false;
        return true;
    }
    case QEvent::MouseButtonRelease:
    {
        auto mouse = static_cast<QMouseEvent *>(event);
        if (painter && !view3d_moved && mouse->button() == view3d_press_button)
        {
            const QPointF at = pointer(mouse->position());
            const int step = mouse->button() == Qt::LeftButton ? 1 : mouse->button() == Qt::RightButton ? -1 : 0;
            const float fx = (float)at.x(), fy = (float)at.y();
            app.emu_thread->runOnThread([fx, fy, step] { layer3d::Paint(fx, fy, step); });
            show3DChange();
        }
        view3d_press_button = Qt::NoButton;
        if (!mouse->buttons())
            view3d_drag = 0;
        return true;
    }
    case QEvent::MouseMove:
    {
        if (!cursor_visible && canvas)
        {
            canvas->setCursor(QCursor(Qt::ArrowCursor));
            cursor_visible = true;
        }
        mouse_timer.start();
        auto mouse = static_cast<QMouseEvent *>(event);
        const QPointF at = mouse->position();
        const QPointF frac = pointer(at);
        layer3d::SetPointer((float)frac.x(), (float)frac.y(), true);
        if (painter || app.core->view3DOptions().leanMouse)
        {
            view3d_pointer_dirty = true;   // the highlight or the lean, drawn by the timer
            update3DAnimation();
        }
        if (!view3d_drag || !mouse->buttons())
        {
            view3d_drag = 0;
            return true;
        }
        if (!view3d_moved)
        {
            const QPointF d = at - view3d_press;
            if (painter && d.x() * d.x() + d.y() * d.y() <= 9.0)   // within 3 px: still a click
                return true;
            view3d_moved = true;
        }
        const int dx = (int)std::lround(at.x() - view3d_last.x());
        const int dy = (int)std::lround(at.y() - view3d_last.y());
        if (!dx && !dy)
            return true;
        view3d_last = QPointF(view3d_last.x() + dx, view3d_last.y() + dy);
        const int w = canvas ? canvas->width() : width(), h = canvas ? canvas->height() : height();
        const int drag = view3d_drag;
        app.core->change3DView([drag, dx, dy, w, h](layer3d::View &v) {
            if (drag == 1)
                layer3d::Rotate(v, dx, dy);
            else
                layer3d::Pan(v, dx, dy, w, h);
        });
        show3DChange();
        return true;
    }
    case QEvent::Leave:
    {
        layer3d::SetPointer(0.0f, 0.0f, false);
        const layer3d::Options o = app.core->view3DOptions();
        if (o.painter || o.leanMouse)
        {
            view3d_pointer_dirty = true;
            update3DAnimation();
        }
        return false;
    }
    case QEvent::Wheel:
    {
        auto wheel = static_cast<QWheelEvent *>(event);
        view3d_wheel += wheel->angleDelta().y();
        const int notches = view3d_wheel / 120;
        view3d_wheel -= notches * 120;
        if (notches)
        {
            const bool spread = wheel->modifiers() & Qt::ControlModifier;
            app.core->change3DView([spread, notches](layer3d::View &v) {
                if (spread)
                    layer3d::Spread(v, notches);
                else
                    layer3d::Zoom(v, notches);
            });
            show3DChange();
        }
        return true;
    }
    default:
        return false;
    }
}

void EmuMainWindow::toggleMouseGrab()
{
    if (!mouse_grabbed && app.core->view3D()) // Video > 3D has the mouse
        return;
    mouse_grabbed = !mouse_grabbed;

    if (mouse_grabbed)
    {
        canvas->setCursor(QCursor(Qt::BlankCursor));
        QCursor::setPos(mapToGlobal(rect().center()));
    }
    else
    {
        canvas->setCursor(QCursor(Qt::ArrowCursor));
    }
}