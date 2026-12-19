// Tool windows: the table every tool comes from, the tabbed Tool Windows the
// Tool Window Manager sets up (a tool can be a tab of several, a copy in each),
// and reopening them at launch.

#include "ToolWindows.hpp"
#include "AcidTestsWindow.hpp"
#include "CheatSearchWindow.hpp"
#include "CheatsDialog.hpp"
#include "EmuApplication.hpp"
#include "EmuConfig.hpp"
#include "EmuMainWindow.hpp"
#include "GBViewerWindows.hpp"
#include "HexEditorWindow.hpp"
#include "LuaScriptWindow.hpp"
#include "SpriteViewerWindow.hpp"
#include "TileViewerWindow.hpp"
#include "TilemapViewerWindow.hpp"
#include "lua/lua_engine.h"
#include "memdomains.h"
#include "snes9x.h"
#include "cheats.h"
#ifdef RETROACHIEVEMENTS_SUPPORT
#include "retroachievements.h"
#endif

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QShortcut>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <climits>
#include <functional>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

static_assert(ToolWindows::Count == EmuConfig::num_tools, "EmuConfig::tools has a slot per tool");
static_assert(EmuConfig::max_tool_windows == 8, "ToolWindows::kMaxHosts");

namespace {

enum Needs { NeedsNothing, NeedsGame, NeedsSNES, NeedsGB };

struct ToolDesc
{
    const char *config_key;  // EmuConfig [Tools] <key>Open, <key>Left, ...
    const char *menu_text;
    const char *shortcut;    // EmuConfig shortcut name
    Needs needs;
    int group;               // the Tools menu separates groups
    bool dockable;
    bool cheat;              // not opened quietly in hardcore mode
    QWidget *(*create)(EmuMainWindow *, EmuApplication *);
    QWidget *(*existing)(EmuMainWindow *);  // a tool whose window lives elsewhere: that window
    const char *extra_text;  // a command of the tool's, on the menu below it
    void (*extra)(EmuApplication *);
    bool (*extra_enabled)();
    bool (*extra_checked)() = nullptr; // a switch: whether it is on
};

template <class T>
QWidget *make(EmuMainWindow *main_window, EmuApplication *app)
{
    return new T(main_window, app);
}

QWidget *makeCheatEditor(EmuMainWindow *, EmuApplication *app)
{
    return new CheatsDialog(nullptr, app);
}

QWidget *makeLua(EmuMainWindow *main_window, EmuApplication *)
{
    return main_window->luaWindow();
}

QWidget *existingLua(EmuMainWindow *main_window)
{
    return main_window->existingLuaWindow();
}

void stopAllScripts(EmuApplication *app)
{
    S9xLuaRequestStop(0);
    app->emu_thread->runOnThread([] { S9xLuaStop(0); });
}

bool scriptsRunning()
{
    return !S9xLuaScripts().empty();
}

// Tools > Apply Cheats, as win32: switches every enabled cheat on or off at once.
void applyCheats(EmuApplication *app)
{
    const bool on = !Cheat.enabled;
#ifdef RETROACHIEVEMENTS_SUPPORT
    if (on && !RA_WarnDisableHardcore("Enabling cheats"))
        return;
#endif
    app->emu_thread->runOnThread([on] {
        Settings.ApplyCheats = on;
        if (!on)
        {
            S9xCheatsDisable();
            S9xMessage(S9X_INFO, S9X_GAME_GENIE_CODE_ERROR, "Cheats disabled.");
            return;
        }
        S9xCheatsEnable();
        bool any = false;
        for (auto &group : Cheat.group)
            any = any || group.enabled;
        S9xMessage(S9X_INFO, S9X_GAME_GENIE_CODE_ERROR, any ? "Cheats enabled." : "Cheats enabled. (None are active.)");
    });
}

bool cheatsApplied()
{
    return Cheat.enabled;
}

// The tools, in Tools menu order. Add a row (and a Tool) for a new tool.
const ToolDesc kTools[ToolWindows::Count] = {
    { "CheatEditor", QT_TR_NOOP("&Cheat Editor..."), "ToolCheatEditor", NeedsGame, 0, true, true,
      makeCheatEditor, nullptr, nullptr, nullptr, nullptr },
    { "CheatSearch", QT_TR_NOOP("Cheat Searc&h..."), "ToolCheatSearch", NeedsGame, 0, true, true,
      make<CheatSearchWindow>, nullptr, QT_TR_NOOP("Appl&y Cheats"), applyCheats, nullptr, cheatsApplied },
    { "TileViewer", QT_TR_NOOP("SNES &Tile Viewer..."), "ToolTileViewer", NeedsSNES, 1, true, false,
      make<TileViewerWindow>, nullptr, nullptr, nullptr, nullptr },
    { "TilemapViewer", QT_TR_NOOP("SNES Tile&map Viewer..."), "ToolTilemapViewer", NeedsSNES, 1, true, false,
      make<TilemapViewerWindow>, nullptr, nullptr, nullptr, nullptr },
    { "SpriteViewer", QT_TR_NOOP("SNES &Sprite Viewer..."), "ToolSpriteViewer", NeedsSNES, 1, true, false,
      make<SpriteViewerWindow>, nullptr, nullptr, nullptr, nullptr },
    { "GBTileViewer", QT_TR_NOOP("GB T&ile Viewer..."), "ToolGBTileViewer", NeedsGB, 2, true, false,
      make<GBTileViewerWindow>, nullptr, nullptr, nullptr, nullptr },
    { "GBTilemapViewer", QT_TR_NOOP("GB Tilem&ap Viewer..."), "ToolGBTilemapViewer", NeedsGB, 2, true, false,
      make<GBTilemapViewerWindow>, nullptr, nullptr, nullptr, nullptr },
    { "GBSpriteViewer", QT_TR_NOOP("GB Sp&rite Viewer..."), "ToolGBSpriteViewer", NeedsGB, 2, true, false,
      make<GBSpriteViewerWindow>, nullptr, nullptr, nullptr, nullptr },
    { "HexEditor", QT_TR_NOOP("He&x Editor..."), "ToolHexEditor", NeedsGame, 3, true, false,
      make<HexEditorWindow>, nullptr, nullptr, nullptr, nullptr },
    // Its own place and close (it hides); its menu bar goes into the tab with it.
    { "LuaScripting", QT_TR_NOOP("&Lua Scripting..."), "ToolLuaScripting", NeedsNothing, 4, true, false,
      makeLua, existingLua, QT_TR_NOOP("Stop All Scri&pts"), stopAllScripts, scriptsRunning },
};

/* The Tool Window. For "pause emulation when unfocused" it is part of the
 * main window, as the viewers are. */
class ToolHost : public QWidget
{
  public:
    ToolHost(QWidget *owner, EmuMainWindow *main_window_)
        : QWidget(owner, Qt::Window), main_window(main_window_)
    {
    }

    std::function<void()> on_close;

  protected:
    bool event(QEvent *event) override
    {
        switch (event->type())
        {
        case QEvent::WindowActivate:
            main_window->handleFocusChange(true);
            break;
        case QEvent::WindowDeactivate:
            if (isVisible() && QApplication::activeWindow() != main_window)
                main_window->handleFocusChange(false);
            break;
        default:
            break;
        }
        return QWidget::event(event);
    }

    void closeEvent(QCloseEvent *event) override
    {
        if (on_close)
            on_close();
        QWidget::closeEvent(event);
    }

  private:
    EmuMainWindow *main_window;
};

/* Tools > Show Tooltips: off, the controls' ToolTip events are swallowed. */
class TipFilter : public QObject
{
  public:
    using QObject::QObject;
    bool enabled = true;

  protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        return !enabled && event->type() == QEvent::ToolTip;
    }
};

TipFilter *tip_filter()
{
    static TipFilter *filter = new TipFilter(qApp);
    return filter;
}

// A taskbar button even while owned (kept above the game window), as win32 gives it.
void keepTaskbarButton(QWidget *w)
{
#ifdef Q_OS_WIN
    if (!w || !w->isWindow() || !w->parentWidget())
        return;
    HWND hwnd = (HWND)w->winId();
    const LONG_PTR ex = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
    if (!(ex & WS_EX_APPWINDOW))
        SetWindowLongPtr(hwnd, GWL_EXSTYLE, ex | WS_EX_APPWINDOW);
#else
    (void)w; // X11 window managers decide for transient windows themselves
#endif
}

} // namespace

void setControlTip(QWidget *widget, const QString &text)
{
    if (!widget)
        return;
    widget->setToolTip(text);
    widget->installEventFilter(tip_filter());
}

ToolWindows::ToolWindows(EmuMainWindow *main_window_, EmuApplication *app_)
    : QObject(main_window_), main_window(main_window_), app(app_)
{
    tip_filter()->enabled = app->config->tools_show_tooltips;
    loadHosts();
}

ToolWindows::~ToolWindows()
{
    // Unowned windows aren't the main window's children: delete them here.
    for (auto &h : hosts)
        if (h->window && !h->window->parent())
            delete h->window.data();
    for (auto &s : instances)
        if (s->widget && !s->widget->parent())
            delete s->widget.data();
}

const char *ToolWindows::configKey(int tool)
{
    return kTools[tool].config_key;
}

int ToolWindows::toolByKey(const std::string &key)
{
    for (int t = 0; t < Count; t++)
        if (QString::fromStdString(key).compare(QLatin1String(kTools[t].config_key), Qt::CaseInsensitive) == 0)
            return t;
    return -1;
}

bool ToolWindows::dockable(int tool)
{
    return kTools[tool].dockable;
}

bool ToolWindows::keepsPlace(int tool)
{
    return kTools[tool].existing == nullptr;
}

bool ToolWindows::singleInstance(int tool)
{
    return kTools[tool].cheat || kTools[tool].existing;
}

QWidget *ToolWindows::owner() const
{
    // Unowned, a tool can go behind the game window; owned, it stays above it.
    return (app->config->tools_keep_above || app->config->always_on_top) ? main_window : nullptr;
}

bool ToolWindows::available(int t) const
{
    const bool rom = app->isCoreActive();
    switch (kTools[t].needs)
    {
    case NeedsGame:
        return rom;
    // SGB BIOS mode runs the real S-PPU too, so an SGB game has both.
    case NeedsSNES:
        return rom && (!Settings.SuperGameBoy || Settings.SGB_BIOSModeActive);
    case NeedsGB:
        return rom && (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive);
    default:
        return true;
    }
}

bool ToolWindows::opensQuietly(int t) const
{
#ifdef RETROACHIEVEMENTS_SUPPORT
    if (kTools[t].cheat && RA_IsHardcoreModeActive())
        return false;
#endif
    return available(t);
}

/* ---- The Tool Windows -------------------------------------------------- */

int ToolWindows::hostIndex(const Host *h) const
{
    for (size_t k = 0; k < hosts.size(); k++)
        if (hosts[k].get() == h)
            return (int)k;
    return -1;
}

ToolWindows::Host *ToolWindows::hostAt(int index) const
{
    return index >= 0 && index < (int)hosts.size() ? hosts[index].get() : nullptr;
}

QString ToolWindows::defaultHostName(int index) const
{
    return tr("Tabbed Window #%1").arg(index + 1);
}

QString ToolWindows::hostName(const Host *h, bool) const
{
    return h->name.isEmpty() ? defaultHostName(hostIndex(h)) : h->name;
}

static bool hasTool(const std::vector<int> &tools, int t)
{
    return std::find(tools.begin(), tools.end(), t) != tools.end();
}

static void dropTool(std::vector<int> &tools, int t)
{
    tools.erase(std::remove(tools.begin(), tools.end(), t), tools.end());
}

std::vector<ToolWindows::Host *> ToolWindows::hostsOf(int t) const
{
    std::vector<Host *> out;
    for (auto &h : hosts)
        if (hasTool(h->tools, t))
            out.push_back(h.get());
    return out;
}

ToolWindows::Host *ToolWindows::hostOfWindow(const QWidget *window) const
{
    for (auto &h : hosts)
        if (window && h->window == window)
            return h.get();
    return nullptr;
}

// The Tool Window under a screen point.
ToolWindows::Host *ToolWindows::hostUnder(const QPoint &global_position) const
{
    QWidget *under = QApplication::widgetAt(global_position);
    return hostOfWindow(under ? under->window() : nullptr);
}

bool ToolWindows::anyHost() const
{
    for (auto &h : hosts)
        if (h->window)
            return true;
    return false;
}

void ToolWindows::loadHosts()
{
    hosts.clear();
    for (const auto &w : app->config->tool_windows)
    {
        if ((int)hosts.size() >= kMaxHosts)
            break;
        auto h = std::make_unique<Host>();
        h->name = QString::fromStdString(w.name);
        for (int t : w.tools)
            if (t >= 0 && t < Count && kTools[t].dockable && !hasTool(h->tools, t))
                h->tools.push_back(t);
        h->x = w.x;
        h->y = w.y;
        h->width = w.width;
        h->height = w.height;
        h->front = w.front;
        h->open = w.open;
        hosts.push_back(std::move(h));
    }
    if (hosts.empty())
        hosts.push_back(std::make_unique<Host>());
    // A one-place tool stays in the first Tool Window that has it.
    for (int t = 0; t < Count; t++)
    {
        if (!singleInstance(t))
            continue;
        bool seen = false;
        for (auto &h : hosts)
            if (hasTool(h->tools, t))
            {
                if (seen)
                    dropTool(h->tools, t);
                seen = true;
            }
    }
}

void ToolWindows::storeHosts()
{
    auto &list = app->config->tool_windows;
    list.clear();
    for (auto &h : hosts)
    {
        EmuConfig::ToolWindow w;
        w.name = h->name.toStdString();
        w.tools = h->tools;
        w.x = h->x;
        w.y = h->y;
        w.width = h->width;
        w.height = h->height;
        w.front = h->front;
        w.open = h->open;
        list.push_back(w);
    }
}

/* ---- Copies of the tools ----------------------------------------------- */

ToolWindows::Instance *ToolWindows::find(int t, const Host *h) const
{
    for (auto &s : instances)
        if (s->widget && s->tool == t && s->host == h)
            return s.get();
    return nullptr;
}

std::vector<ToolWindows::Instance *> ToolWindows::copiesOf(int t) const
{
    std::vector<Instance *> out;
    for (auto &s : instances)
        if (s->widget && s->tool == t)
            out.push_back(s.get());
    return out;
}

ToolWindows::Instance *ToolWindows::instanceOf(const QWidget *w) const
{
    for (auto &s : instances)
        if (w && s->widget == w)
            return s.get();
    return nullptr;
}

bool ToolWindows::isOpen(const Instance *s) const
{
    return s->widget && (s->host || s->widget->isVisible());
}

static QString tabText(int t)
{
    QString text = QObject::tr(kTools[t].menu_text);
    text.remove(QLatin1Char('&'));
    if (text.endsWith(QStringLiteral("...")))
        text.chop(3);
    else if (text.endsWith(QChar(0x2026)))
        text.chop(1);
    return text;
}

// Takes charge of a tool's window: made here, or (Lua) made where it lives.
ToolWindows::Instance *ToolWindows::track(int t, QWidget *w)
{
    auto made = std::make_unique<Instance>();
    Instance *s = made.get();
    s->tool = t;
    s->widget = w;
    s->float_flags = w->windowFlags();
    instances.push_back(std::move(made));
    if (!kTools[t].existing)
        adopt(w); // Lua's is adopted where it is made
    connect(w, &QObject::destroyed, this, [this, s] {
        auto it = std::find_if(instances.begin(), instances.end(),
                               [s](const std::unique_ptr<Instance> &i) { return i.get() == s; });
        if (it == instances.end())
            return;
        Host *h = s->host;
        instances.erase(it);
        if (h && hostIndex(h) >= 0)
            closeHostIfEmpty(h);
    });
    restorePlace(s);
    return s;
}

// A new copy of tool t, hidden; a one-place tool hands back the copy it has.
ToolWindows::Instance *ToolWindows::create(int t)
{
    const ToolDesc &d = kTools[t];
    if (singleInstance(t))
    {
        std::vector<Instance *> have = copiesOf(t);
        if (!have.empty())
            return have[0];
        if (d.existing)
            if (QWidget *w = d.existing(main_window))
                return track(t, w);
    }
    QWidget *w = d.create(main_window, app);
    if (!w)
        return nullptr;
    if (Instance *s = instanceOf(w)) // Lua: the one window again
        return s;
    return track(t, w);
}

// Closing a copy: one that deletes itself on close leaves its tab first; one
// that hides (the Cheats dialog, Lua) floats back hidden.
void ToolWindows::closeInstance(Instance *s)
{
    QWidget *w = s->widget;
    if (!w)
        return;
    if (w->testAttribute(Qt::WA_DeleteOnClose))
    {
        Host *h = s->host;
        removeTab(s);
        s->host = nullptr;
        moving = true;
        w->setParent(nullptr, s->float_flags); // not deleted with the Tool Window first
        moving = false;
        w->close();
        if (h)
            closeHostIfEmpty(h);
        return;
    }
    if (s->host)
        undock(s);
    w->close();
}

void ToolWindows::adopt(QWidget *w)
{
    if (!w)
        return;
    QWidget *o = owner();
    if (w->isWindow() && w->parentWidget() != o)
        w->setParent(o, w->windowFlags());
    w->installEventFilter(this); // its hides: closing itself as a tab
}

// Own-window places are per tool; only its own window copy keeps one.
void ToolWindows::savePlace(Instance *s)
{
    QWidget *w = s->widget;
    if (!keepsPlace(s->tool) || s->host || !w || !w->isWindow() ||
        (w->windowState() & (Qt::WindowMinimized | Qt::WindowMaximized | Qt::WindowFullScreen)))
        return;
    auto &place = app->config->tools[s->tool];
    place.x = w->pos().x();
    place.y = w->pos().y();
    place.width = w->width();
    place.height = w->height();
}

void ToolWindows::restorePlace(Instance *s)
{
    QWidget *w = s->widget;
    if (!keepsPlace(s->tool) || !w)
        return;
    const auto &place = app->config->tools[s->tool];
    if (place.width > 0 && place.height > 0)
        w->resize(place.width, place.height);
    if (place.x != INT_MIN && place.y != INT_MIN)
        w->move(place.x, place.y);
}

void ToolWindows::bringUp(QWidget *w, bool activate)
{
    if (!w)
        return;
    if (!activate)
        w->setAttribute(Qt::WA_ShowWithoutActivating, true);
    if (w->isMinimized())
        w->showNormal();
    else
        w->show();
    if (activate)
    {
        w->raise();
        w->activateWindow();
    }
    else
        w->setAttribute(Qt::WA_ShowWithoutActivating, false);
}

// Tool t in its own window.
void ToolWindows::openOwn(int t, bool activate)
{
    own_pending[t] = false;
    Instance *s = find(t, nullptr);
    if (!s)
    {
        s = create(t);
        if (!s)
            return;
        if (s->host) // a one-place tool still in a Tool Window: out of it
            undock(s);
    }
    bringUp(s->widget, activate);
}

// Tool t as a tab of Tool Window h.
ToolWindows::Instance *ToolWindows::openIn(Host *h, int t, bool activate)
{
    Instance *s = find(t, h);
    if (!s)
        s = create(t);
    if (s)
        dock(s, h, activate);
    return s;
}

// A Tool Window with its tools: `clicked` (-1: none) whatever, the rest when they can show something.
// The front tab comes in first and shows; the rest dock behind it, the window shown once.
void ToolWindows::openHost(Host *h, int clicked, bool activate)
{
    std::vector<int> tools = h->tools;
    const int want = clicked >= 0 ? clicked : h->front;
    auto front = std::find(tools.begin(), tools.end(), want);
    if (front != tools.end())
        std::rotate(tools.begin(), front, front + 1);
    h->batch = true;
    bool shown = h->window && h->window->isVisible();
    for (int t : tools)
    {
        if (t != clicked && !opensQuietly(t))
            continue;
        if (openIn(h, t, false))
            dropTool(h->pending, t);
        if (!shown && h->window && h->tabs && h->tabs->count())
        {
            shown = true;
            bringUp(h->window, activate);
        }
    }
    h->batch = false;
    if (!h->window || !h->tabs)
        return;
    if (Instance *f = find(want, h))
        h->tabs->setCurrentWidget(f->widget);
    updateHostTitle(h);
    bringUp(h->window, activate);
}

// A tool's menu entry or shortcut: every Tool Window it is in, else its own window.
void ToolWindows::showTool(int t, bool activate)
{
    const std::vector<Host *> in = hostsOf(t);
    if (in.empty())
    {
        openOwn(t, activate);
        return;
    }
    for (auto it = in.rbegin(); it != in.rend(); ++it) // the first ends in front
        openHost(*it, t, activate);
}

void ToolWindows::show(int tool)
{
    if (tool >= 0 && tool < Count)
        showTool(tool, true);
}

void ToolWindows::raise(int tool)
{
    if (tool < 0 || tool >= Count)
        return;
    // Only its own tab or window, not the rest of a Tool Window.
    const std::vector<Host *> in = hostsOf(tool);
    if (in.empty())
        openOwn(tool, true);
    else
        openIn(in[0], tool, true);
}

void ToolWindows::close(int tool)
{
    for (Instance *s : copiesOf(tool))
        closeInstance(s);
}

// Tools > Tool Window: every Tool Window with a tool that can show something now.
void ToolWindows::openToolWindows()
{
    for (auto it = hosts.rbegin(); it != hosts.rend(); ++it) // the first ends in front
    {
        Host *h = it->get();
        bool any = h->window != nullptr;
        for (int t : h->tools)
            any = any || opensQuietly(t);
        if (any)
            openHost(h, -1, true);
    }
}

void ToolWindows::openPending()
{
    QWidget *front = QApplication::activeWindow();
    bool opened = false;
    for (int t = 0; t < Count; t++)
    {
        if (!own_pending[t] || !available(t))
            continue;
        own_pending[t] = false;
        if (opensQuietly(t) && hostsOf(t).empty())
            openOwn(t, false);
        opened = true;
    }
    for (auto &h : hosts)
    {
        // Its front tab first, shown; the rest dock behind it.
        std::vector<int> waiting = h->pending;
        auto first = std::find(waiting.begin(), waiting.end(), h->front);
        if (first != waiting.end())
            std::rotate(waiting.begin(), first, first + 1);
        h->batch = true;
        bool shown = h->window && h->window->isVisible();
        for (int t : waiting)
        {
            if (!available(t))
                continue;
            dropTool(h->pending, t);
            if (opensQuietly(t) && hasTool(h->tools, t))
                openIn(h.get(), t, false);
            opened = true;
            if (!shown && h->window && h->tabs && h->tabs->count())
            {
                shown = true;
                bringUp(h->window, false);
            }
        }
        h->batch = false;
        if (h->tabs)
            if (Instance *f = find(h->front, h.get()))
                h->tabs->setCurrentWidget(f->widget);
        updateHostTitle(h.get());
    }
    if (opened && front)
        front->activateWindow(); // the game keeps the keyboard
}

void ToolWindows::ensureHost(Host *h, QWidget *first)
{
    if (h->window)
        return;
    auto w = new ToolHost(owner(), main_window);
    w->setAttribute(Qt::WA_DeleteOnClose);
    w->setWindowTitle(hostName(h));
    w->setWindowIcon(main_window->windowIcon());
    w->installEventFilter(this); // its shows: a taskbar button while owned
    QPointer<QWidget> self = w;
    // The Host is looked up by its window each time: the manager may have removed it.
    w->on_close = [this, self] {
        if (Host *host = hostOfWindow(self))
            hostClosing(host);
    };

    auto layout = new QVBoxLayout(w);
    layout->setContentsMargins(4, 4, 4, 4);
    auto tab_widget = new QTabWidget;
    layout->addWidget(tab_widget);
    // Tabs drag left and right, the order kept for next time; dropped on another
    // Tool Window, a tab moves there.
    tab_widget->setMovable(true);
    tab_widget->tabBar()->installEventFilter(this);
    connect(tab_widget->tabBar(), &QTabBar::tabMoved, this, [this, self] {
        Host *host = hostOfWindow(self);
        if (host && !moving && !host->closing)
        {
            saveTabOrder(host);
            order_dirty = true; // written to the config file when the tab is let go
        }
    });
    tab_widget->tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tab_widget->tabBar(), &QWidget::customContextMenuRequested, this, [this, self](const QPoint &position) {
        if (Host *host = hostOfWindow(self))
            tabMenu(host, position);
    });
    connect(tab_widget, &QTabWidget::currentChanged, this, [this, self] {
        Host *host = hostOfWindow(self);
        if (!host || host->closing || !host->tabs)
            return;
        updateHostTitle(host);
        if (moving)
            return;
        if (Instance *s = instanceOf(host->tabs->currentWidget()))
            host->front = s->tool;
    });

    // Ctrl+Tab / Ctrl+Shift+Tab: next / previous tab.
    auto next = new QShortcut(w);
    next->setKeys(QKeySequence::NextChild);
    connect(next, &QShortcut::activated, this, [this, self] {
        if (Host *host = hostOfWindow(self))
            cycleTabs(host, 1);
    });
    auto previous = new QShortcut(w);
    previous->setKeys(QKeySequence::PreviousChild);
    connect(previous, &QShortcut::activated, this, [this, self] {
        if (Host *host = hostOfWindow(self))
            cycleTabs(host, -1);
    });

    h->window = w;
    h->tabs = tab_widget;
    h->closing = false;

    if (h->width > 0 && h->height > 0)
        w->resize(h->width, h->height);
    else
        w->resize(first->size() + QSize(8, 40)); // fits the first tab
    if (h->x != INT_MIN && h->y != INT_MIN)
        w->move(h->x, h->y);
}

void ToolWindows::removeTab(Instance *s)
{
    Host *h = s->host;
    if (!h || !h->tabs || !s->widget)
        return;
    moving = true;
    const int index = h->tabs->indexOf(s->widget);
    if (index >= 0)
        h->tabs->removeTab(index);
    moving = false;
}

// Into Tool Window h: from its own window, or from another Tool Window.
void ToolWindows::dock(Instance *s, Host *h, bool activate)
{
    QWidget *w = s->widget;
    if (!w || !h)
        return;
    if (s->host && s->host != h)
    {
        Host *from = s->host;
        removeTab(s);
        s->host = nullptr;
        closeHostIfEmpty(from);
    }
    ensureHost(h, w);
    QTabWidget *tabs = h->tabs;
    if (!s->host)
    {
        if (w->isWindow())
        {
            if (w->isVisible())
                savePlace(s);
            s->float_flags = w->windowFlags();
            s->float_pos = w->pos();
            s->float_size = w->size();
            s->float_pos_valid = w->isVisible();
        }
        // The tabs keep the Tool Window's order.
        auto rank = [h](int t) { return std::find(h->tools.begin(), h->tools.end(), t) - h->tools.begin(); };
        int index = 0;
        for (int i = 0; i < tabs->count(); i++)
            if (Instance *o = instanceOf(tabs->widget(i)))
                if (rank(o->tool) < rank(s->tool))
                    index = i + 1;
        moving = true;
        tabs->insertTab(index, w, tabText(s->tool));
        moving = false;
        s->host = h;
    }
    if (activate || tabs->count() == 1)
        tabs->setCurrentWidget(w);
    updateHostTitle(h);
    if (h->batch)
        return; // the opener brings it up once its front tab is in
    bringUp(h->window, activate);
}

void ToolWindows::undock(Instance *s)
{
    QWidget *w = s->widget;
    if (!w || !s->host)
        return;
    Host *h = s->host;
    removeTab(s);
    moving = true;
    w->setParent(owner(), s->float_flags);
    moving = false;
    s->host = nullptr;
    // Where it was, else wherever the window manager puts it (not the page's spot).
    w->setAttribute(Qt::WA_Moved, false);
    if (keepsPlace(s->tool))
        restorePlace(s);
    else if (s->float_size.isValid())
    {
        w->resize(s->float_size);
        if (s->float_pos_valid)
            w->move(s->float_pos);
    }
    closeHostIfEmpty(h);
}

void ToolWindows::closeHostIfEmpty(Host *h)
{
    if (!h->window || h->closing || (h->tabs && h->tabs->count() > 0))
        return;
    QPointer<QWidget> w = h->window;
    QPointer<QTabWidget> tabs = h->tabs;
    QTimer::singleShot(0, this, [w, tabs] {
        if (w && (!tabs || tabs->count() == 0)) // a tab may have come back meanwhile
            w->close();
    });
}

void ToolWindows::hostClosing(Host *h)
{
    // The tab in front as the user left it, before tabs start leaving.
    if (h->tabs && !h->closing)
        if (Instance *s = instanceOf(h->tabs->currentWidget()))
            h->front = s->tool;
    h->closing = true;
    // A tool that hides on close leaves first; the rest go down with the Tool Window.
    for (auto &s : instances)
        if (s->widget && s->host == h && kTools[s->tool].existing)
        {
            QWidget *w = s->widget;
            undock(s.get());
            w->close();
        }
    if (h->window && !(h->window->windowState() & (Qt::WindowMinimized | Qt::WindowMaximized | Qt::WindowFullScreen)))
    {
        h->x = h->window->pos().x();
        h->y = h->window->pos().y();
        h->width = h->window->width();
        h->height = h->window->height();
    }
    storeHosts();
}

// This copy into Tool Window `to`: the tool leaves the one it was in.
void ToolWindows::moveTo(Instance *s, Host *to, bool activate)
{
    const int t = s->tool;
    if (s->host)
        dropTool(s->host->tools, t);
    if (!hasTool(to->tools, t))
        to->tools.push_back(t);
    Instance *there = find(t, to);
    if (there && there != s) // it was there already
    {
        closeInstance(s);
        if (to->tabs)
            to->tabs->setCurrentWidget(there->widget);
        bringUp(to->window, activate);
    }
    else
        dock(s, to, activate);
    storeHosts();
}

// Out of every Tool Window, into its own: its other copies close.
void ToolWindows::moveOut(Instance *s)
{
    const int t = s->tool;
    for (auto &h : hosts)
        dropTool(h->tools, t);
    for (Instance *o : copiesOf(t))
        if (o != s)
            closeInstance(o);
    undock(s);
    bringUp(s->widget, true);
    storeHosts();
}

void ToolWindows::tabMenu(Host *h, const QPoint &position)
{
    QTabWidget *tabs = h->tabs;
    if (!tabs)
        return;
    const int index = tabs->tabBar()->tabAt(position);
    Instance *s = index >= 0 ? instanceOf(tabs->widget(index)) : nullptr;
    if (!s)
        return;
    QMenu menu;
    QMenu *move_to = menu.addMenu(tr("Move To"));
    std::vector<QAction *> move_actions;
    for (size_t k = 0; k < hosts.size(); k++)
    {
        QAction *action = move_to->addAction(hostName(hosts[k].get()));
        action->setCheckable(true);
        action->setChecked(hosts[k].get() == h);
        action->setEnabled(hosts[k].get() != h);
        move_actions.push_back(action);
    }
    auto move_out = menu.addAction(tr("Move Out of Tool Window"));
    auto close_tab = menu.addAction(tr("Close"));
    QPointer<QWidget> tool = s->widget;
    auto chosen = menu.exec(tabs->tabBar()->mapToGlobal(position));
    s = instanceOf(tool); // the menu ran an event loop
    if (!s || !chosen)
        return;
    if (chosen == move_out)
        moveOut(s);
    else if (chosen == close_tab)
        closeInstance(s);
    else
        for (size_t k = 0; k < move_actions.size(); k++)
            if (chosen == move_actions[k])
                if (Host *to = hostAt((int)k))
                    moveTo(s, to, true);
}

// After a drag: its tools in the order the tabs now stand, closed ones keeping their places.
void ToolWindows::saveTabOrder(Host *h)
{
    if (!h->tabs)
        return;
    std::vector<int> shown;
    for (int i = 0; i < h->tabs->count(); i++)
        if (Instance *s = instanceOf(h->tabs->widget(i)))
            shown.push_back(s->tool);
    size_t next = 0;
    for (int &t : h->tools)
        if (next < shown.size() && hasTool(shown, t))
            t = shown[next++];
    storeHosts();
}

// Its caption: the tab in front, else its name.
void ToolWindows::updateHostTitle(Host *h)
{
    if (!h->window)
        return;
    Instance *s = h->tabs ? instanceOf(h->tabs->currentWidget()) : nullptr;
    const QString title = s ? tabText(s->tool) : hostName(h);
    if (h->window->windowTitle() != title)
        h->window->setWindowTitle(title);
}

void ToolWindows::cycleTabs(Host *h, int step)
{
    QTabWidget *tabs = h->tabs;
    if (!tabs || tabs->count() < 2)
        return;
    const int count = tabs->count();
    tabs->setCurrentIndex((tabs->currentIndex() + step + count) % count);
}

// A tab dragged and let go over another Tool Window moves there. QTabBar
// finishes its own drag first (the tab snaps back), then the tool moves.
bool ToolWindows::tabBarEvent(Host *h, QEvent *event)
{
    QTabBar *bar = h->tabs ? h->tabs->tabBar() : nullptr;
    if (!bar)
        return false;
    switch (event->type())
    {
    case QEvent::MouseButtonPress:
    {
        auto mouse = static_cast<QMouseEvent *>(event);
        drag_host = mouse->button() == Qt::LeftButton && bar->tabAt(mouse->position().toPoint()) >= 0 ? h : nullptr;
        drag_from = mouse->globalPosition().toPoint();
        drag_far = false;
        break;
    }
    case QEvent::MouseMove:
        if (drag_host == h)
        {
            auto mouse = static_cast<QMouseEvent *>(event);
            const QPoint at = mouse->globalPosition().toPoint();
            if ((at - drag_from).manhattanLength() >= QApplication::startDragDistance())
                drag_far = true;
            Host *to = drag_far ? hostUnder(at) : nullptr;
            if (to && to != h)
                bar->setCursor(Qt::DragMoveCursor);
            else
                bar->unsetCursor();
        }
        break;
    case QEvent::MouseButtonRelease:
        if (order_dirty)
        {
            // A drag reordered the tabs: kept now, not only at exit.
            order_dirty = false;
            app->config->saveFile(EmuConfig::findConfigFile());
        }
        if (drag_host == h)
        {
            auto mouse = static_cast<QMouseEvent *>(event);
            Host *to = drag_far ? hostUnder(mouse->globalPosition().toPoint()) : nullptr;
            Instance *s = instanceOf(h->tabs->currentWidget()); // a press selects the tab
            drag_host = nullptr;
            bar->unsetCursor();
            if (to && to != h && s)
            {
                QPointer<QWidget> tool = s->widget, target = to->window;
                QTimer::singleShot(0, this, [this, tool, target] {
                    Instance *moved = instanceOf(tool);
                    Host *into = hostOfWindow(target);
                    if (moved && into)
                        moveTo(moved, into, true);
                });
            }
        }
        break;
    default:
        break;
    }
    return false;
}

bool ToolWindows::eventFilter(QObject *object, QEvent *event)
{
    for (auto &h : hosts)
        if (h->tabs && object == h->tabs->tabBar())
            return tabBarEvent(h.get(), event);

    if (event->type() == QEvent::Show)
    {
        keepTaskbarButton(qobject_cast<QWidget *>(object));
        return false;
    }
    if (event->type() != QEvent::Hide || event->spontaneous())
        return false;
    auto w = qobject_cast<QWidget *>(object);
    Instance *s = instanceOf(w);
    if (!s)
        return false;
    if (w->isWindow())
        savePlace(s);
    else if (s->host && !moving)
    {
        const Host *h = s->host;
        if (!h->closing && h->window && h->window->isVisible() && h->tabs)
        {
            // The tool hid itself (a dialog's Close button): its tab goes. Switching
            // tabs hides the old page too, but then it is no longer the current one.
            QPointer<QWidget> tool = w;
            QTimer::singleShot(0, this, [this, tool] {
                Instance *i = instanceOf(tool);
                if (!i || !i->host || !tool->isHidden() || !i->host->tabs)
                    return;
                if (i->host->tabs->currentWidget() == tool)
                    undock(i);
            });
        }
    }
    return false;
}

// Open copies of tool t to the places the Tool Window Manager now gives it.
void ToolWindows::syncTool(int t)
{
    std::vector<Instance *> open;
    for (Instance *s : copiesOf(t))
        if (isOpen(s))
            open.push_back(s);
    if (open.empty())
        return;
    const std::vector<Host *> targets = hostsOf(t);
    if (targets.empty())
    {
        Instance *keep = open[0];
        for (Instance *s : open)
            if (!s->host)
                keep = s;
        for (Instance *s : open)
            if (s != keep)
                closeInstance(s);
        if (keep->host)
        {
            undock(keep);
            bringUp(keep->widget, false);
        }
        return;
    }
    std::vector<Host *> lacking;
    for (Host *h : targets)
        if (!find(t, h))
            lacking.push_back(h);
    for (Instance *s : open)
    {
        if (s->host && std::find(targets.begin(), targets.end(), s->host) != targets.end())
            continue;
        if (!lacking.empty())
        {
            dock(s, lacking.front(), false);
            lacking.erase(lacking.begin());
        }
        else
            closeInstance(s);
    }
    for (Host *h : lacking)
        if (opensQuietly(t))
            openIn(h, t, false);
}

/* ---- Tool Window Manager ------------------------------------------------ */

// A row per tool; a column for its own window, then one per Tool Window. A tool
// ticked in a Tool Window has no own window; ticked in several, it opens in each.
void ToolWindows::manager()
{
    struct Column
    {
        Host *host; // null: added here, made on OK
        QString name;
    };
    struct Model
    {
        std::vector<Column> cols;
        std::vector<std::vector<char>> in; // [tool][column]
        std::vector<int> rows;
    } m;
    for (auto &h : hosts)
        m.cols.push_back({ h.get(), h->name });
    m.in.assign(Count, std::vector<char>(m.cols.size(), 0));
    for (int t = 0; t < Count; t++)
    {
        if (kTools[t].dockable)
            m.rows.push_back(t);
        for (size_t c = 0; c < m.cols.size(); c++)
            m.in[t][c] = hasTool(m.cols[c].host->tools, t);
    }

    QDialog dialog(main_window);
    dialog.setWindowTitle(tr("Tool Windows"));
    auto layout = new QVBoxLayout(&dialog);
    auto info = new QLabel(tr("Tick where each tool runs: its own window, or as a tab of one or more Tool Windows. "
                              "The cheat tools and Lua run in one place."));
    info->setWordWrap(true);
    layout->addWidget(info);
    auto grid_holder = new QWidget;
    layout->addWidget(grid_holder);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    setControlTip(buttons->button(QDialogButtonBox::Ok), tr("Move the open tools to their new places."));
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    std::vector<QLineEdit *> names;
    std::vector<std::vector<QCheckBox *>> boxes; // [tool][0 own, 1.. columns]
    QGridLayout *grid = nullptr;

    // The typed names; a column's own default name counts as none, so it keeps its number.
    auto readNames = [&] {
        for (size_t c = 0; c < m.cols.size() && c < names.size(); c++)
        {
            const QString text = names[c]->text().trimmed();
            m.cols[c].name = (text.isEmpty() || text == defaultHostName((int)c)) ? QString() : text;
        }
    };
    auto showRow = [&](int t) {
        bool any = false;
        for (size_t c = 0; c < m.cols.size(); c++)
        {
            boxes[t][c + 1]->setChecked(m.in[t][c]);
            any = any || m.in[t][c];
        }
        boxes[t][0]->setChecked(!any);
    };
    std::function<void()> build;
    build = [&] {
        delete grid_holder->layout();
        for (QWidget *child : grid_holder->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
        {
            child->hide();
            child->deleteLater();
        }
        names.clear();
        boxes.assign(Count, std::vector<QCheckBox *>(m.cols.size() + 1, nullptr));
        grid = new QGridLayout(grid_holder);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setHorizontalSpacing(10);
        grid->addWidget(new QLabel(tr("Single Window")), 0, 1, 2, 1, Qt::AlignHCenter | Qt::AlignVCenter);
        const int columns = (int)m.cols.size();
        for (int c = 0; c < columns; c++)
        {
            auto name = new QLineEdit(m.cols[c].name.isEmpty() ? defaultHostName(c) : m.cols[c].name);
            name->setAlignment(Qt::AlignHCenter);
            name->setMaxLength(100);
            name->setMinimumWidth(110);
            setControlTip(name, tr("This Tool Window's name. Type to rename it."));
            grid->addWidget(name, 0, 2 + c);
            names.push_back(name);
            auto remove = new QPushButton(tr("Remove"));
            remove->setEnabled(columns > 1); // there is always one
            setControlTip(remove, tr("Remove this Tool Window. A tool left in no Tool Window gets its own window."));
            grid->addWidget(remove, 1, 2 + c, Qt::AlignHCenter);
            connect(remove, &QPushButton::clicked, &dialog, [&, c] {
                readNames();
                m.cols.erase(m.cols.begin() + c);
                for (auto &row : m.in)
                    row.erase(row.begin() + c);
                QTimer::singleShot(0, &dialog, [&] { build(); }); // not from inside the button's own signal
            });
        }
        auto add = new QPushButton(tr("Add Tool Window"));
        add->setEnabled(columns < kMaxHosts);
        setControlTip(add, tr("Add a Tool Window, then tick the tools it holds."));
        grid->addWidget(add, 0, 2 + columns);
        connect(add, &QPushButton::clicked, &dialog, [&] {
            readNames();
            m.cols.push_back({ nullptr, QString() });
            for (auto &row : m.in)
                row.push_back(0);
            QTimer::singleShot(0, &dialog, [&] { build(); });
        });

        int row = 2;
        for (int t : m.rows)
        {
            grid->addWidget(new QLabel(tabText(t)), row, 0);
            for (int c = 0; c <= columns; c++)
            {
                auto box = new QCheckBox;
                boxes[t][c] = box;
                grid->addWidget(box, row, 1 + c, Qt::AlignHCenter);
                // Its own window clears the row; a Tool Window clears its own window, and the
                // other Tool Windows too for a tool that runs in one place.
                connect(box, &QCheckBox::clicked, &dialog, [&, t, c](bool checked) {
                    std::vector<char> &in = m.in[t];
                    if (c == 0)
                        std::fill(in.begin(), in.end(), 0);
                    else
                    {
                        if (checked && singleInstance(t))
                            std::fill(in.begin(), in.end(), 0);
                        in[c - 1] = checked;
                    }
                    showRow(t);
                });
            }
            showRow(t);
            row++;
        }
        dialog.adjustSize();
    };
    build();

    if (dialog.exec() != QDialog::Accepted)
        return;
    readNames();

    // The Tool Windows as listed: each one's tools in their old order, newly ticked ones after.
    std::vector<std::unique_ptr<Host>> next, removed;
    for (size_t c = 0; c < m.cols.size(); c++)
    {
        std::unique_ptr<Host> h;
        for (auto &old : hosts)
            if (old && old.get() == m.cols[c].host)
                h = std::move(old);
        if (!h)
            h = std::make_unique<Host>();
        h->name = m.cols[c].name;
        std::vector<int> tools;
        for (int t : h->tools)
            if (m.in[t][c])
                tools.push_back(t);
        for (int t = 0; t < Count; t++)
            if (m.in[t][c] && !hasTool(tools, t))
                tools.push_back(t);
        h->tools = tools;
        Host *raw = h.get();
        h->pending.erase(std::remove_if(h->pending.begin(), h->pending.end(),
                                        [raw](int t) { return !hasTool(raw->tools, t); }),
                         h->pending.end());
        next.push_back(std::move(h));
    }
    for (auto &old : hosts)
        if (old)
        {
            old->tools.clear();
            removed.push_back(std::move(old));
        }
    hosts = std::move(next);
    for (int t = 0; t < Count; t++)
        syncTool(t);
    for (auto &h : removed) // emptied by syncTool
        if (h->window)
        {
            h->closing = true;
            h->window->close();
        }
    removed.clear();
    for (auto &h : hosts)
        updateHostTitle(h.get());
    storeHosts();
}

QMenu *ToolWindows::createMenu()
{
    auto menu = new QMenu(tr("&Tools"));

    std::array<QAction *, Count> open_actions{}, extra_actions{};
    for (int t = 0; t < Count; t++)
    {
        const ToolDesc &d = kTools[t];
        if (t && d.group != kTools[t - 1].group)
            menu->addSeparator();
        open_actions[t] = menu->addAction(tr(d.menu_text));
        connect(open_actions[t], &QAction::triggered, this, [this, t] { showTool(t, true); });
        if (d.extra)
        {
            extra_actions[t] = menu->addAction(tr(d.extra_text));
            extra_actions[t]->setCheckable(d.extra_checked != nullptr);
            connect(extra_actions[t], &QAction::triggered, this, [this, t] { kTools[t].extra(app); });
        }
    }

    menu->addSeparator();
    auto window_action = menu->addAction(tr("Tool &Window"));
    window_action->setCheckable(true);
    connect(window_action, &QAction::triggered, this, [this] { openToolWindows(); });
    auto manager_action = menu->addAction(tr("Tool Window Ma&nager..."));
    connect(manager_action, &QAction::triggered, this, [this] { manager(); });

    menu->addSeparator();
    auto keep_above_action = menu->addAction(tr("Tool Window Always &on Top"));
    keep_above_action->setCheckable(true);
    connect(keep_above_action, &QAction::triggered, this, [this](bool checked) {
        app->config->tools_keep_above = checked;
        updateOwners();
    });
    auto reopen_action = menu->addAction(tr("Reopen Tool Window at &Game Load"));
    reopen_action->setCheckable(true);
    connect(reopen_action, &QAction::triggered, this,
            [this](bool checked) { app->config->tools_reopen = checked; });
    auto tooltips_action = menu->addAction(tr("Show Tooltips"));
    tooltips_action->setCheckable(true);
    connect(tooltips_action, &QAction::triggered, this, [this](bool checked) {
        app->config->tools_show_tooltips = checked;
        tip_filter()->enabled = checked;
    });

    /* Tools > Tests, as win32: the GB test packs (Acid Tests, Gambatte's
     * hwtests) ship separately, so the submenu shows when either is near the
     * emulator, each entry greyed without its own. */
    auto tests_separator = menu->addSeparator();
    auto tests_menu = menu->addMenu(tr("T&ests"));
    auto acid_action = tests_menu->addAction(tr("&Acid Tests..."));
    connect(acid_action, &QAction::triggered, this, [this] { ShowAcidTestsWindow(main_window, app, false); });
    auto gambatte_action = tests_menu->addAction(tr("&Gambatte Tests..."));
    connect(gambatte_action, &QAction::triggered, this, [this] { ShowAcidTestsWindow(main_window, app, true); });
    auto tests_action = tests_menu->menuAction();

    connect(menu, &QMenu::aboutToShow, this,
            [this, open_actions, extra_actions, window_action, keep_above_action, reopen_action, tooltips_action,
             tests_separator, tests_action, acid_action, gambatte_action] {
        bool ready = false;
        for (int t = 0; t < Count; t++)
        {
            open_actions[t]->setEnabled(available(t));
            if (extra_actions[t])
            {
                extra_actions[t]->setEnabled(!kTools[t].extra_enabled || kTools[t].extra_enabled());
                if (kTools[t].extra_checked)
                    extra_actions[t]->setChecked(kTools[t].extra_checked());
            }
        }
        const bool have_acid = AcidTestsPackPresent(false);
        const bool have_gambatte = AcidTestsPackPresent(true);
        acid_action->setEnabled(have_acid);
        gambatte_action->setEnabled(have_gambatte);
        tests_separator->setVisible(have_acid || have_gambatte);
        tests_action->setVisible(have_acid || have_gambatte);
        for (auto &h : hosts)
            for (int t : h->tools)
                ready = ready || opensQuietly(t);
        window_action->setEnabled(ready || anyHost());
        window_action->setChecked(anyHost());
        keep_above_action->setChecked(app->config->tools_keep_above);
        reopen_action->setChecked(app->config->tools_reopen);
        tooltips_action->setChecked(app->config->tools_show_tooltips);
    });

    return menu;
}

bool ToolWindows::owns(const QWidget *w) const
{
    const QWidget *top = w ? w->window() : nullptr;
    return top && (hostOfWindow(top) || instanceOf(top));
}

bool ToolWindows::shortcut(const std::string &name)
{
    // Through the same checks as the menu, so a greyed tool stays closed.
    if (name == "ToolWindow")
    {
        bool ready = anyHost();
        for (auto &h : hosts)
            for (int t : h->tools)
                ready = ready || opensQuietly(t);
        if (ready)
            openToolWindows();
        return true;
    }
    for (int t = 0; t < Count; t++)
        if (name == kTools[t].shortcut)
        {
            if (available(t))
                showTool(t, true);
            return true;
        }
    return false;
}

void ToolWindows::startup()
{
    const bool reopen = app->config->tools_reopen;
    for (int t = 0; t < Count; t++)
        own_pending[t] = reopen && app->config->tools[t].open && hostsOf(t).empty();
    for (auto &h : hosts)
        h->pending = reopen && h->open ? h->tools : std::vector<int>();
    QTimer::singleShot(0, this, [this] { openPending(); });
}

void ToolWindows::gameChanging()
{
    if (app->emu_thread)
        app->emu_thread->runOnThread([] { S9xMemClearFreezes(); }, true);
    else
        S9xMemClearFreezes();
}

void ToolWindows::contentChanged()
{
    // A load or reload, the same ROM too: Cheat Search starts a fresh search.
    CheatSearchWindow::gameLoaded();
    for (Instance *s : copiesOf(HexEditor))
        if (auto editor = qobject_cast<HexEditorWindow *>(s->widget.data()))
            editor->contentChanged();
    openPending();
}

void ToolWindows::shutdown()
{
    for (int t = 0; t < Count; t++)
    {
        Instance *own = find(t, nullptr);
        app->config->tools[t].open = (own && isOpen(own)) || own_pending[t];
        if (own && own->widget->isWindow() && own->widget->isVisible())
            savePlace(own);
    }
    for (auto &h : hosts)
    {
        h->open = h->window != nullptr || !h->pending.empty();
        if (h->window)
            h->window->close(); // notes its place and tab; its tabs go with it
    }
    storeHosts();
    // The Lua window is the main window's to close.
    std::vector<QPointer<QWidget>> own;
    for (auto &s : instances)
        if (s->widget && !kTools[s->tool].existing)
            own.push_back(s->widget);
    for (auto &w : own)
        if (w)
            w->close();
}

void ToolWindows::updateOwners()
{
    QWidget *o = owner();
    auto reown = [&](QWidget *w) {
        if (!w || !w->isWindow() || w->parentWidget() == o)
            return;
        const bool shown = w->isVisible();
        const QPoint position = w->pos();
        const QSize size = w->size();
        moving = true;
        w->setParent(o, w->windowFlags()); // hides it
        moving = false;
        w->resize(size);
        w->move(position);
        if (shown)
            bringUp(w, false);
    };
    for (auto &s : instances)
        if (s->widget && !s->host)
            reown(s->widget);
    for (auto &h : hosts)
        reown(h->window);
}
