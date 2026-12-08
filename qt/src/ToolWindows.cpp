// Tool windows: the table every tool comes from, the tabbed Tool Window that
// can hold them, and reopening them at launch.

#include "ToolWindows.hpp"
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
#ifdef RETROACHIEVEMENTS_SUPPORT
#include "retroachievements.h"
#endif

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QShortcut>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <climits>
#include <functional>

static_assert(ToolWindows::Count == EmuConfig::num_tools, "EmuConfig::tools has a slot per tool");

namespace {

enum Needs { NeedsNothing, NeedsGame, NeedsSNES, NeedsGB };

struct ToolDesc
{
    const char *config_key;  // EmuConfig [Tools] <key>Open, <key>InToolWindow, ...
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

// The tools, in Tools menu order. Add a row (and a Tool) for a new tool.
const ToolDesc kTools[ToolWindows::Count] = {
    { "CheatEditor", QT_TR_NOOP("&Cheat Editor..."), "ToolCheatEditor", NeedsGame, 0, true, true,
      makeCheatEditor, nullptr, nullptr, nullptr, nullptr },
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

} // namespace

ToolWindows::ToolWindows(EmuMainWindow *main_window_, EmuApplication *app_)
    : QObject(main_window_), main_window(main_window_), app(app_)
{
}

ToolWindows::~ToolWindows()
{
    // Unowned windows aren't the main window's children: delete them here.
    if (host && !host->parent())
        delete host.data();
    for (auto &s : state)
        if (s.widget && !s.widget->parent())
            delete s.widget.data();
}

const char *ToolWindows::configKey(int tool)
{
    return kTools[tool].config_key;
}

bool ToolWindows::dockable(int tool)
{
    return kTools[tool].dockable;
}

bool ToolWindows::keepsPlace(int tool)
{
    return kTools[tool].existing == nullptr;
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

bool ToolWindows::inToolWindow(int t) const
{
    return kTools[t].dockable && app->config->tools[t].in_tool_window;
}

QWidget *ToolWindows::window(int t) const
{
    return kTools[t].existing ? kTools[t].existing(main_window) : state[t].widget.data();
}

bool ToolWindows::isOpen(int t) const
{
    QWidget *w = window(t);
    return w && (state[t].docked || w->isVisible());
}

int ToolWindows::toolOf(QWidget *w) const
{
    if (!w)
        return -1;
    for (int t = 0; t < Count; t++)
        if (window(t) == w)
            return t;
    return -1;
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

QWidget *ToolWindows::create(int t)
{
    const ToolDesc &d = kTools[t];
    QWidget *w = d.create(main_window, app);
    if (!w || d.existing)
        return w; // made and adopted where it lives
    state[t].widget = w;
    state[t].float_flags = w->windowFlags();
    adopt(w);
    connect(w, &QObject::destroyed, this, [this, t] {
        state[t].docked = false;
        closeHostIfEmpty();
    });
    restorePlace(t);
    return w;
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

void ToolWindows::savePlace(int t)
{
    QWidget *w = window(t);
    if (!keepsPlace(t) || !w || !w->isWindow() ||
        (w->windowState() & (Qt::WindowMinimized | Qt::WindowMaximized | Qt::WindowFullScreen)))
        return;
    auto &place = app->config->tools[t];
    place.x = w->pos().x();
    place.y = w->pos().y();
    place.width = w->width();
    place.height = w->height();
}

void ToolWindows::restorePlace(int t)
{
    QWidget *w = window(t);
    if (!keepsPlace(t) || !w)
        return;
    const auto &place = app->config->tools[t];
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

void ToolWindows::openOne(int t, bool activate)
{
    QWidget *w = window(t);
    if (!w && !(w = create(t)))
        return;
    if (inToolWindow(t))
    {
        dock(t, activate);
        return;
    }
    if (state[t].docked)
        undock(t);
    bringUp(w, activate);
}

void ToolWindows::showTool(int t, bool activate)
{
    // A tool in the Tool Window brings its tab group with it, in Tools menu
    // order so the first tab is in front; activated, it comes to the front instead.
    if (inToolWindow(t))
        for (int o = 0; o < Count; o++)
            if (inToolWindow(o) && !isOpen(o) && opensQuietly(o))
                openOne(o, false);
    openOne(t, activate);
}

void ToolWindows::show(int tool)
{
    if (tool >= 0 && tool < Count)
        showTool(tool, true);
}

void ToolWindows::raise(int tool)
{
    if (tool >= 0 && tool < Count)
        openOne(tool, true);
}

void ToolWindows::close(int tool)
{
    QWidget *w = window(tool);
    if (!w)
        return;
    if (state[tool].docked)
        undock(tool);
    w->close();
}

// Every tool that goes in the Tool Window and can show something now.
void ToolWindows::openToolWindow()
{
    const int keep = app->config->tool_window_tab;
    bool any = false;
    for (int t = 0; t < Count; t++)
    {
        if (!inToolWindow(t) || !opensQuietly(t))
            continue;
        openOne(t, false);
        any = true;
    }
    if (!any || !host)
        return;
    if (keep >= 0 && keep < Count && state[keep].docked && tabs)
        tabs->setCurrentWidget(window(keep));
    bringUp(host, true);
}

void ToolWindows::openPending()
{
    QWidget *front = QApplication::activeWindow();
    const int keep = app->config->tool_window_tab;
    bool opened = false;
    for (int t = 0; t < Count; t++)
    {
        if (!state[t].pending || !available(t))
            continue;
        state[t].pending = false;
        if (opensQuietly(t))
            showTool(t, false);
        opened = true;
    }
    if (!opened)
        return;
    if (keep >= 0 && keep < Count && state[keep].docked && tabs)
        tabs->setCurrentWidget(window(keep));
    if (front)
        front->activateWindow(); // the game keeps the keyboard
}

void ToolWindows::toggleInToolWindow(int t)
{
    auto &config = app->config->tools[t];
    config.in_tool_window = !config.in_tool_window;
    if (!isOpen(t))
        return;
    // Without activating anything: the Tabs menu stays open for the next one.
    if (config.in_tool_window)
        dock(t, false);
    else
    {
        undock(t);
        bringUp(window(t), false);
    }
}

void ToolWindows::ensureHost(QWidget *first)
{
    if (host)
        return;
    auto h = new ToolHost(owner(), main_window);
    h->setAttribute(Qt::WA_DeleteOnClose);
    h->setWindowTitle(tr("Tool Window"));
    h->setWindowIcon(main_window->windowIcon());
    h->on_close = [this] { hostClosing(); };

    auto layout = new QVBoxLayout(h);
    layout->setContentsMargins(4, 4, 4, 4);
    auto tab_widget = new QTabWidget;
    layout->addWidget(tab_widget);
    // Tabs drag left and right; the order is kept for next time.
    tab_widget->setMovable(true);
    connect(tab_widget->tabBar(), &QTabBar::tabMoved, this, [this] {
        if (!moving && !closing_host)
            saveTabOrder();
    });
    tab_widget->tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tab_widget->tabBar(), &QWidget::customContextMenuRequested, this,
            [this](const QPoint &position) { tabMenu(position); });
    connect(tab_widget, &QTabWidget::currentChanged, this, [this] {
        if (moving || closing_host || !tabs)
            return;
        const int t = toolOf(tabs->currentWidget());
        if (t >= 0)
            app->config->tool_window_tab = t;
    });

    // Ctrl+Tab / Ctrl+Shift+Tab: next / previous tab.
    auto next = new QShortcut(h);
    next->setKeys(QKeySequence::NextChild);
    connect(next, &QShortcut::activated, this, [this] { cycleTabs(1); });
    auto previous = new QShortcut(h);
    previous->setKeys(QKeySequence::PreviousChild);
    connect(previous, &QShortcut::activated, this, [this] { cycleTabs(-1); });

    connect(h, &QObject::destroyed, this, [this] {
        // Its tabs went with it.
        closing_host = false;
        for (auto &s : state)
            s.docked = false;
    });

    host = h;
    tabs = tab_widget;

    const auto &place = app->config->tool_window;
    if (place.width > 0 && place.height > 0)
        h->resize(place.width, place.height);
    else
        h->resize(first->size() + QSize(8, 40)); // fits the first tab
    if (place.x != INT_MIN && place.y != INT_MIN)
        h->move(place.x, place.y);
}

void ToolWindows::dock(int t, bool activate)
{
    QWidget *w = window(t);
    if (!w)
        return;
    ensureHost(w);
    if (!state[t].docked)
    {
        if (w->isWindow())
        {
            if (w->isVisible())
                savePlace(t);
            state[t].float_flags = w->windowFlags();
            state[t].float_pos = w->pos();
            state[t].float_size = w->size();
            state[t].float_pos_valid = w->isVisible();
        }
        int index = 0; // the tabs keep their saved order
        for (int i = 0; i < tabs->count(); i++)
            if (tabBefore(toolOf(tabs->widget(i)), t))
                index = i + 1;
        moving = true;
        tabs->insertTab(index, w, tabText(t));
        moving = false;
        state[t].docked = true;
    }
    if (activate || tabs->count() == 1)
        tabs->setCurrentWidget(w);
    bringUp(host, activate);
}

void ToolWindows::undock(int t)
{
    QWidget *w = window(t);
    if (!w || !state[t].docked)
        return;
    moving = true;
    if (tabs)
    {
        const int index = tabs->indexOf(w);
        if (index >= 0)
            tabs->removeTab(index);
    }
    w->setParent(owner(), state[t].float_flags);
    moving = false;
    state[t].docked = false;
    // Where it was, else wherever the window manager puts it (not the page's spot).
    w->setAttribute(Qt::WA_Moved, false);
    if (keepsPlace(t))
        restorePlace(t);
    else if (state[t].float_size.isValid())
    {
        w->resize(state[t].float_size);
        if (state[t].float_pos_valid)
            w->move(state[t].float_pos);
    }
    closeHostIfEmpty();
}

void ToolWindows::closeHostIfEmpty()
{
    if (!host || closing_host || (tabs && tabs->count() > 0))
        return;
    QPointer<QWidget> h = host;
    QTimer::singleShot(0, this, [h] {
        if (h)
            h->close();
    });
}

void ToolWindows::hostClosing()
{
    closing_host = true;
    // A tool that hides on close leaves first; the rest go down with the Tool Window.
    for (int t = 0; t < Count; t++)
        if (state[t].docked && kTools[t].existing)
            if (QWidget *w = window(t))
            {
                undock(t);
                w->close();
            }
    if (host && !(host->windowState() & (Qt::WindowMinimized | Qt::WindowMaximized | Qt::WindowFullScreen)))
    {
        auto &place = app->config->tool_window;
        place.x = host->pos().x();
        place.y = host->pos().y();
        place.width = host->width();
        place.height = host->height();
    }
    if (tabs)
    {
        const int t = toolOf(tabs->currentWidget());
        if (t >= 0)
            app->config->tool_window_tab = t;
    }
}

void ToolWindows::tabMenu(const QPoint &position)
{
    if (!tabs)
        return;
    const int index = tabs->tabBar()->tabAt(position);
    const int t = index >= 0 ? toolOf(tabs->widget(index)) : -1;
    if (t < 0)
        return;
    QMenu menu;
    auto move_out = menu.addAction(tr("Move Out of Tool Window"));
    auto close_tab = menu.addAction(tr("Close"));
    auto chosen = menu.exec(tabs->tabBar()->mapToGlobal(position));
    if (chosen == move_out)
    {
        app->config->tools[t].in_tool_window = false;
        undock(t);
        bringUp(window(t), true);
    }
    else if (chosen == close_tab)
        close(t);
}

// The tabs' order: where they were dragged to, else the Tools menu's.
bool ToolWindows::tabBefore(int a, int b) const
{
    if (a < 0 || b < 0)
        return a < b;
    const int ra = app->config->tools[a].tab_order >= 0 ? app->config->tools[a].tab_order : a;
    const int rb = app->config->tools[b].tab_order >= 0 ? app->config->tools[b].tab_order : b;
    return ra != rb ? ra < rb : a < b;
}

// After a drag: the tabs as they now stand, closed tools keeping their places between them.
void ToolWindows::saveTabOrder()
{
    if (!tabs)
        return;
    std::vector<int> all;
    for (int t = 0; t < Count; t++)
        if (kTools[t].dockable)
            all.push_back(t);
    std::sort(all.begin(), all.end(), [this](int a, int b) { return tabBefore(a, b); });
    std::vector<int> shown;
    for (int i = 0; i < tabs->count(); i++)
        shown.push_back(toolOf(tabs->widget(i)));
    size_t next = 0;
    for (int &t : all)
        if (state[t].docked && next < shown.size())
            t = shown[next++];
    for (size_t i = 0; i < all.size(); i++)
        app->config->tools[all[i]].tab_order = (int)i;
}

void ToolWindows::cycleTabs(int step)
{
    if (!tabs || tabs->count() < 2)
        return;
    const int count = tabs->count();
    tabs->setCurrentIndex((tabs->currentIndex() + step + count) % count);
}

bool ToolWindows::eventFilter(QObject *object, QEvent *event)
{
    if (object == tabs_menu && (event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::KeyPress))
    {
        // A Tool Window Tabs check toggles in place; the menu stays open.
        QAction *action = nullptr;
        if (event->type() == QEvent::MouseButtonRelease)
        {
            auto mouse = static_cast<QMouseEvent *>(event);
            if (mouse->button() == Qt::LeftButton)
                action = tabs_menu->actionAt(mouse->position().toPoint());
        }
        else
        {
            const int key = static_cast<QKeyEvent *>(event)->key();
            if (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Space)
                action = tabs_menu->activeAction();
        }
        if (!action || !action->isCheckable() || !action->isEnabled())
            return false;
        action->trigger();
        return true;
    }

    if (event->type() != QEvent::Hide || event->spontaneous())
        return false;
    auto w = qobject_cast<QWidget *>(object);
    const int t = toolOf(w);
    if (t < 0)
        return false;
    if (w->isWindow())
        savePlace(t);
    else if (state[t].docked && !moving && !closing_host && host && host->isVisible() && tabs)
    {
        // The tool hid itself (a dialog's Close button): its tab goes. Switching
        // tabs hides the old page too, but then it is no longer the current one.
        QTimer::singleShot(0, this, [this, t] {
            QWidget *tool = window(t);
            if (tool && state[t].docked && tool->isHidden() && tabs && tabs->currentWidget() == tool)
                undock(t);
        });
    }
    return false;
}

QMenu *ToolWindows::createMenu()
{
    auto menu = new QMenu(tr("&Tools"));

    std::array<QAction *, Count> open_actions{}, extra_actions{}, tab_actions{};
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
            connect(extra_actions[t], &QAction::triggered, this, [this, t] { kTools[t].extra(app); });
        }
    }

    menu->addSeparator();
    auto window_action = menu->addAction(tr("Tool &Window"));
    window_action->setCheckable(true);
    connect(window_action, &QAction::triggered, this, [this] { openToolWindow(); });

    tabs_menu = menu->addMenu(tr("Tool Window Ta&bs"));
    tabs_menu->installEventFilter(this);
    for (int t = 0; t < Count; t++)
    {
        if (!kTools[t].dockable)
            continue;
        tab_actions[t] = tabs_menu->addAction(tr(kTools[t].menu_text));
        tab_actions[t]->setCheckable(true);
        connect(tab_actions[t], &QAction::triggered, this, [this, t] { toggleInToolWindow(t); });
    }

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

    connect(menu, &QMenu::aboutToShow, this,
            [this, open_actions, extra_actions, tab_actions, window_action, keep_above_action, reopen_action] {
        bool group_ready = false;
        for (int t = 0; t < Count; t++)
        {
            open_actions[t]->setEnabled(available(t));
            if (extra_actions[t])
                extra_actions[t]->setEnabled(!kTools[t].extra_enabled || kTools[t].extra_enabled());
            if (tab_actions[t])
                tab_actions[t]->setChecked(inToolWindow(t));
            if (inToolWindow(t) && opensQuietly(t))
                group_ready = true;
        }
        window_action->setEnabled(group_ready || host);
        window_action->setChecked(host != nullptr);
        keep_above_action->setChecked(app->config->tools_keep_above);
        reopen_action->setChecked(app->config->tools_reopen);
    });

    return menu;
}

bool ToolWindows::shortcut(const std::string &name)
{
    // Through the same checks as the menu, so a greyed tool stays closed.
    if (name == "ToolWindow")
    {
        bool ready = host != nullptr;
        for (int t = 0; t < Count; t++)
            if (inToolWindow(t) && opensQuietly(t))
                ready = true;
        if (ready)
            openToolWindow();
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
    for (int t = 0; t < Count; t++)
        state[t].pending = app->config->tools_reopen && app->config->tools[t].open;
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
    if (auto editor = qobject_cast<HexEditorWindow *>(state[HexEditor].widget.data()))
        editor->contentChanged();
    openPending();
}

void ToolWindows::shutdown()
{
    for (int t = 0; t < Count; t++)
    {
        app->config->tools[t].open = isOpen(t) || state[t].pending;
        QWidget *w = window(t);
        if (w && w->isWindow() && w->isVisible())
            savePlace(t);
    }
    if (host)
        host->close(); // notes its place and tab; its tabs go with it
    // The Lua window is the main window's to close.
    for (auto &s : state)
        if (s.widget)
            s.widget->close();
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
    for (int t = 0; t < Count; t++)
        if (!state[t].docked)
            reown(window(t));
    reown(host);
}
