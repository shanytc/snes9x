/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

// Tool windows: the table every tool comes from, the tabbed Tool Windows the
// Tool Window Manager sets up (a tool can be a tab of several, a copy in each),
// and reopening them at the next launch.

#include "gtk_tool_windows.h"
#include "gtk_s9x.h"
#include "gtk_s9xwindow.h"
#include "gtk_config.h"
#include "gtk_ppu_viewer.h"
#include "gtk_cheat.h"
#include "gtk_cheat_search.h"
#include "gtk_acid_tests.h"
#include "gtk_lua_window.h"
#include "gtk_hex_editor.h"
#include "gtk_control.h"
#include "controls.h"
#include "lua/lua_engine.h"

#include "snes9x.h"
#include "display.h"
#include "conffile.h"
#include "cheats.h"
#ifdef RETROACHIEVEMENTS_SUPPORT
#include "retroachievements.h"
#endif

#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstring>
#include <strings.h>
#include <memory>

namespace
{

enum ToolNeeds { NEEDS_NOTHING, NEEDS_GAME, NEEDS_SNES, NEEDS_GB };

struct ToolDesc
{
    const char *config_key;      // [Tools] <key>Open, <key>X, ...
    const char *menu_text;       // marked for gettext, translated where it is shown
    const char *hotkey_name;     // its [Shortcuts] entry
    ToolNeeds needs;
    int group;                   // the Tools menu separates groups
    Gtk::Window *(*create)();    // a new copy, hidden; a one-place tool: the one there is
    Gtk::Window *(*window)();    // a one-place tool's window, or nullptr; the others make copies
    void (*close)(Gtk::Window *);
    bool keeps_place;            // sizes and places itself: no geometry here
    bool dockable;
    bool cheat;                  // never opened quietly in hardcore mode
    const char *extra_text;      // a command of the tool's, below it on the menu
    void (*extra)();
    bool (*extra_enabled)();
    bool (*extra_checked)();     // set: the command is a check item showing this
};

// Tools -> Apply Cheats, as win32's: whether enabled cheats are applied at all.
void ToggleApplyCheats()
{
#ifdef RETROACHIEVEMENTS_SUPPORT
    if (!Settings.ApplyCheats && !RA_WarnDisableHardcore("Enabling cheats"))
        return;
#endif
    Settings.ApplyCheats = !Settings.ApplyCheats;
    if (!Settings.ApplyCheats)
    {
        S9xCheatsDisable();
        S9xMessage(S9X_INFO, S9X_GAME_GENIE_CODE_ERROR, "Cheats disabled.");
        return;
    }
    S9xCheatsEnable();
    bool on = false;
    for (uint32 i = 0; i < Cheat.group.size() && !on; i++)
        if (Cheat.group[i].enabled)
            on = true;
    S9xMessage(S9X_INFO, S9X_GAME_GENIE_CODE_ERROR, on ? "Cheats enabled." : "Cheats enabled. (None are active.)");
}

// The tools, in Tools menu order. Add a row (and a ToolId) for a new tool.
const ToolDesc kTools[TOOL_COUNT] = {
    // One cheat list, one window: one place.
    { "CheatEditor", N_("_Cheat Editor..."), "ToolCheatEditor", NEEDS_GAME, 0,
      S9xCreateCheatsWindow, S9xCheatsWindow, [](Gtk::Window *) { S9xCloseCheatsWindow(); }, false, true, true },
    // One search, one window; Apply Cheats below it, as on win32.
    { "CheatSearch", N_("Cheat Searc_h..."), "ToolCheatSearch", NEEDS_GAME, 0,
      S9xCreateCheatSearchWindow, S9xCheatSearchWindow, [](Gtk::Window *) { S9xCloseCheatSearchWindow(); }, false, true, true,
      N_("Appl_y Cheats"), ToggleApplyCheats, [] { return !Settings.StopEmulation; }, [] { return (bool) Settings.ApplyCheats; } },
    { "TileViewer", N_("SNES _Tile Viewer..."), "ToolTileViewer", NEEDS_SNES, 1,
      S9xCreateTileViewer, nullptr, S9xCloseTileViewer, false, true, false },
    { "TilemapViewer", N_("SNES Tile_map Viewer..."), "ToolTilemapViewer", NEEDS_SNES, 1,
      S9xCreateTilemapViewer, nullptr, S9xCloseTilemapViewer, false, true, false },
    { "SpriteViewer", N_("SNES _Sprite Viewer..."), "ToolSpriteViewer", NEEDS_SNES, 1,
      S9xCreateSpriteViewer, nullptr, S9xCloseSpriteViewer, false, true, false },
    { "GBTileViewer", N_("GB T_ile Viewer..."), "ToolGBTileViewer", NEEDS_GB, 2,
      S9xCreateGBTileViewer, nullptr, S9xCloseGBTileViewer, false, true, false },
    { "GBTilemapViewer", N_("GB Tilem_ap Viewer..."), "ToolGBTilemapViewer", NEEDS_GB, 2,
      S9xCreateGBTilemapViewer, nullptr, S9xCloseGBTilemapViewer, false, true, false },
    { "GBSpriteViewer", N_("GB Sp_rite Viewer..."), "ToolGBSpriteViewer", NEEDS_GB, 2,
      S9xCreateGBSpriteViewer, nullptr, S9xCloseGBSpriteViewer, false, true, false },
    { "HexEditor", N_("He_x Editor..."), "ToolHexEditor", NEEDS_GAME, 3,
      S9xCreateHexEditor, nullptr, S9xCloseHexEditor, false, true, false },
    // Keeps its own place and size; closing it only hides it, so its scripts live on.
    { "LuaScripting", N_("_Lua Scripting..."), "ToolLuaScripting", NEEDS_NOTHING, 4,
      S9xCreateLuaWindow, S9xLuaWindow, [](Gtk::Window *) { S9xCloseLuaWindow(); }, true, true, false,
      N_("Stop All Scri_pts"), [] { S9xLuaStop(0); }, [] { return !S9xLuaScripts().empty(); } },
};

const char kWindowHotkey[] = "ToolWindow";

struct Host;

// One open copy of a tool: in its own window, or a tab of a Tool Window.
struct Instance
{
    int tool = 0;
    Gtk::Window *window = nullptr;         // its own window; holds the content while it floats
    Host *host = nullptr;                  // the Tool Window it is a tab of; null: its own window
    Gtk::Widget *content = nullptr;        // while a tab: its page
    std::vector<GtkAccelGroup *> accels;   // while a tab: its shortcuts, lent to the Tool Window
};

class ToolHost : public Gtk::Window
{
  public:
    explicit ToolHost(Host *host);
    Gtk::Notebook notebook;
    Host *host;                            // null once it is being destroyed

  protected:
    bool on_delete_event(GdkEventAny *event) override;
    bool on_key_press_event(GdkEventKey *event) override;
    bool on_configure_event(GdkEventConfigure *event) override;
};

// A Tool Window: a tabbed window holding the tools the Tool Window Manager put in it.
struct Host
{
    std::string name;                  // UTF-8; empty: "Tabbed Window #n"
    std::vector<int> tools;            // its tools, in tab order
    int x = INT_MIN, y = INT_MIN, width = 0, height = 0;
    int front = -1;                    // the tool in front
    bool open = false;                 // config: open when the emulator closed
    std::vector<int> pending;          // its tools that open once what they show is loaded
    bool closing = false;
    bool batch = false;                // opening several tabs: shown once all are in (ShowFront)
    std::unique_ptr<ToolHost> window;
};

// A tool in no Tool Window has its own window.
struct ToolState
{
    bool open = false;                 // config: its own window was open when the emulator closed
    bool pending = false;              // reopens once what it shows is loaded
    int x = INT_MIN, y = INT_MIN;      // its own window's place, INT_MIN = not saved
    int width = 0, height = 0;
};

const int kMaxHosts = 8;

ToolState s_tools[TOOL_COUNT];
std::vector<std::unique_ptr<Host>> s_hosts;          // never empty once loaded
std::vector<std::unique_ptr<Instance>> s_instances;
bool s_keep_above = false;
bool s_reopen = true;
bool s_tool_tips = true;
std::unique_ptr<Gtk::Menu> s_tab_menu;

Gtk::MenuItem *s_menu_items[TOOL_COUNT] = {};
Gtk::MenuItem *s_extra_items[TOOL_COUNT] = {};
Gtk::CheckMenuItem *s_window_item = nullptr;
Gtk::MenuItem *s_tests_separator = nullptr;   // Tests: shown while a test pack is near the program
Gtk::MenuItem *s_tests_item = nullptr;
Gtk::MenuItem *s_test_items[2] = {};          // Acid Tests, Gambatte Tests
Gtk::CheckMenuItem *s_keep_above_item = nullptr;
Gtk::CheckMenuItem *s_reopen_item = nullptr;
Gtk::CheckMenuItem *s_tool_tips_item = nullptr;
bool s_setting_tick = false;   // set_active emits activate: a tick set from code is not a click

void SetTick(Gtk::CheckMenuItem *item, bool on)
{
    s_setting_tick = true;
    item->set_active(on);
    s_setting_tick = false;
}

const char kTipKey[] = "s9x-tool-tip";
const char kNotebookGroup[] = "SuperSnes9xToolWindows";

void Dock(Instance *i, Host *h, bool activate);
void Float(Instance *i, bool activate);
void CloseHost(Host *h);

bool Available(int t)
{
    // A cart whose BIOS is missing is mapped but cannot run: no game.
    const bool rom = gui_config->rom_loaded && !S9xBiosMissing();
    switch (kTools[t].needs)
    {
    case NEEDS_GAME: return rom;
    // SGB BIOS mode runs the real S-PPU too, so an SGB game has both.
    case NEEDS_SNES: return rom && (!Settings.SuperGameBoy || Settings.SGB_BIOSModeActive);
    case NEEDS_GB:   return rom && (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive);
    default:         return true;
    }
}

// Opened by something other than its own menu entry: only when it can show
// something, and never a cheat tool in hardcore mode.
bool OpensQuietly(int t)
{
#ifdef RETROACHIEVEMENTS_SUPPORT
    if (kTools[t].cheat && RA_IsHardcoreModeActive())
        return false;
#endif
    return Available(t);
}

// The cheat list and Lua have one window each: one place.
bool SingleInstance(int t)
{
    return kTools[t].window != nullptr;
}

int HostIndex(const Host *h)
{
    for (size_t k = 0; k < s_hosts.size(); k++)
        if (s_hosts[k].get() == h)
            return (int)k;
    return -1;
}

Host *HostAt(int k)
{
    return k >= 0 && k < (int)s_hosts.size() ? s_hosts[k].get() : nullptr;
}

Glib::ustring DefaultHostName(int k)
{
    char name[128];
    snprintf(name, sizeof(name), _("Tabbed Window #%d"), k + 1);
    return name;
}

Glib::ustring HostName(const Host *h)
{
    return h->name.empty() ? DefaultHostName(HostIndex(h)) : Glib::ustring(h->name);
}

bool InHost(const Host *h, int t)
{
    return std::find(h->tools.begin(), h->tools.end(), t) != h->tools.end();
}

void LeaveHost(Host *h, int t)
{
    h->tools.erase(std::remove(h->tools.begin(), h->tools.end(), t), h->tools.end());
    h->pending.erase(std::remove(h->pending.begin(), h->pending.end(), t), h->pending.end());
}

std::vector<Host *> HostsOf(int t)
{
    std::vector<Host *> out;
    for (auto &h : s_hosts)
        if (InHost(h.get(), t))
            out.push_back(h.get());
    return out;
}

bool HostAlive(const Host *h)
{
    return HostIndex(h) >= 0;
}

// Tool t's copy in Tool Window h (null: its own window).
Instance *FindInstance(int t, const Host *h)
{
    for (auto &i : s_instances)
        if (i->tool == t && i->host == h)
            return i.get();
    return nullptr;
}

std::vector<Instance *> InstancesOf(int t)
{
    std::vector<Instance *> out;
    for (auto &i : s_instances)
        if (i->tool == t)
            out.push_back(i.get());
    return out;
}

Instance *InstanceOfWindow(const Gtk::Window *w)
{
    for (auto &i : s_instances)
        if (i->window == w)
            return i.get();
    return nullptr;
}

Instance *InstanceOfPage(const Gtk::Widget *page)
{
    for (auto &i : s_instances)
        if (i->host && i->content == page)
            return i.get();
    return nullptr;
}

bool InstanceAlive(const Instance *i)
{
    for (auto &o : s_instances)
        if (o.get() == i)
            return true;
    return false;
}

bool InstanceOpen(const Instance *i)
{
    return i->host || (i->window && i->window->get_visible());
}

void ApplyOwner(Gtk::Window *w)
{
    if (Gtk::Window *owner = S9xToolWindowsOwner())
        w->set_transient_for(*owner);
    else
        w->unset_transient_for();
}

void BringUp(Gtk::Window *w, bool activate)
{
    if (activate)
    {
        w->present();
        return;
    }
    // Shown without taking the keyboard from the game.
    w->set_focus_on_map(false);
    w->show();
    w->set_focus_on_map(true);
}

// Menu text as a tab label: no mnemonic, no trailing ellipsis.
Glib::ustring TabText(int t)
{
    const Glib::ustring s = _(kTools[t].menu_text);
    Glib::ustring out;
    for (auto it = s.begin(); it != s.end(); ++it)
    {
        if (*it == '_')
        {
            auto next = it;
            if (++next != s.end() && *next == '_')
                out += *++it;
            continue;
        }
        out += *it;
    }
    while (!out.empty() && (out[out.size() - 1] == '.' || out[out.size() - 1] == ' ' ||
                            out[out.size() - 1] == 0x2026))
        out.erase(out.size() - 1);
    return out;
}

// Tools > Show Tooltips on every marked widget, through each window's children.
void ApplyToolTips(GtkWidget *widget, gpointer shown)
{
    if (g_object_get_data(G_OBJECT(widget), kTipKey))
        gtk_widget_set_has_tooltip(widget, GPOINTER_TO_INT(shown));
    if (GTK_IS_CONTAINER(widget))
        gtk_container_forall(GTK_CONTAINER(widget), ApplyToolTips, shown);
}

void SetToolTipsShown(bool shown)
{
    s_tool_tips = shown;
    GList *windows = gtk_window_list_toplevels();
    for (GList *l = windows; l; l = l->next)
        ApplyToolTips(GTK_WIDGET(l->data), GINT_TO_POINTER(shown ? 1 : 0));
    g_list_free(windows);
}

// ------------------------------------------------------------ floating

// Its own window's moves and sizes are kept while it floats.
void Track(int t, Gtk::Window *w)
{
    w->signal_configure_event().connect([t, w](GdkEventConfigure *) {
        const Instance *i = InstanceOfWindow(w);
        if (i && !i->host && w->get_visible())
        {
            ToolState &s = s_tools[t];
            w->get_position(s.x, s.y);
            w->get_size(s.width, s.height);
        }
        return false;
    }, false);
}

// First time open: over the game window, each one a step down from the one before.
void DefaultPlace(Gtk::Window *w, int index)
{
    if (!top_level || !top_level->window)
        return;
    int x = 0, y = 0;
    top_level->window->get_position(x, y);
    w->move(x + 48 + 30 * index, y + 48 + 30 * index);
}

void PlaceFloating(int t, Gtk::Window *w)
{
    const ToolState &s = s_tools[t];
    if (s.width > 0 && s.height > 0)
        w->resize(s.width, s.height);
    if (s.x != INT_MIN && s.y != INT_MIN)
        w->move(s.x, s.y);
    else
        DefaultPlace(w, t);
}

// A Tools hotkey pressed in a tool window: as from the game window, so a tool in another
// Tool Window comes forward on its tab. Plain keys still type into fields.
bool ToolHotkeyKey(Gtk::Window *w, GdkEventKey *event)
{
    static guint held = 0;   // a held key's repeats fire once
    if (event->type == GDK_KEY_RELEASE)
    {
        if (event->keyval == held)
            held = 0;
        return false;
    }
    Binding b(event);
    const s9xcommand_t cmd = S9xGetMapping(b.hex());
    // Save screenshot with a viewer in front: the viewer saves its selection.
    const s9xcommand_t shot = S9xGetCommandT("Screenshot");
    if (cmd.type == shot.type && cmd.button.command == shot.button.command)
    {
        if (event->keyval == held || !S9xViewerSaveHotkey(w))
            return event->keyval == held;
        held = event->keyval;
        return true;
    }
    if (cmd.type != S9xButtonPort || cmd.port[0] < PORT_TOOL0 || cmd.port[0] >= PORT_TOOL0 + TOOL_HOTKEY_COUNT)
        return false;
    Gtk::Widget *focus = w->get_focus();
    if (!(event->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK)) &&
        (dynamic_cast<Gtk::Entry *>(focus) || dynamic_cast<Gtk::TextView *>(focus)))
        return false;
    if (event->keyval != held)
    {
        held = event->keyval;
        S9xToolHotkey(cmd.port[0] - PORT_TOOL0);
    }
    return true;
}

// A tool's own window takes the Tools hotkeys too (once per window).
void HookToolKeys(Gtk::Window *w)
{
    if (g_object_get_data(G_OBJECT(w->gobj()), "s9x-tool-keys"))
        return;
    g_object_set_data(G_OBJECT(w->gobj()), "s9x-tool-keys", GINT_TO_POINTER(1));
    w->signal_key_press_event().connect([w](GdkEventKey *e) { return ToolHotkeyKey(w, e); }, false);
    w->signal_key_release_event().connect([w](GdkEventKey *e) { ToolHotkeyKey(w, e); return false; }, false);
}

// A new copy of tool t, hidden; a one-place tool hands back the copy it has.
Instance *Create(int t)
{
    const ToolDesc &d = kTools[t];
    if (SingleInstance(t))
    {
        const std::vector<Instance *> have = InstancesOf(t);
        if (!have.empty())
            return have[0];
    }
    const bool fresh = !d.window || !d.window();
    Gtk::Window *w = d.create();
    if (!w)
        return nullptr;
    if (fresh && !d.keeps_place)
        Track(t, w);
    ApplyOwner(w);
    HookToolKeys(w);
    auto made = std::make_unique<Instance>();
    made->tool = t;
    made->window = w;
    s_instances.push_back(std::move(made));
    return s_instances.back().get();
}

void Forget(Instance *i)
{
    s_instances.erase(std::remove_if(s_instances.begin(), s_instances.end(),
                                     [i](const std::unique_ptr<Instance> &o) { return o.get() == i; }),
                      s_instances.end());
}

bool Undock(Instance *i);

// Closes this copy: out of its Tool Window first.
void CloseInstance(Instance *i)
{
    Undock(i);
    Gtk::Window *w = i->window;
    const int t = i->tool;
    Forget(i);
    if (w && kTools[t].close)
        kTools[t].close(w);
}

// Tool t in its own window.
void OpenOwn(int t, bool activate)
{
    s_tools[t].pending = false;
    Instance *i = FindInstance(t, nullptr);
    if (!i)
    {
        i = Create(t);
        if (!i)
            return;
        if (i->host)   // a one-place tool still in a Tool Window: out of it
        {
            Float(i, activate);
            return;
        }
    }
    if (!kTools[t].keeps_place && !i->window->get_visible())
        PlaceFloating(t, i->window);
    BringUp(i->window, activate);
}

// Tool t as a tab of Tool Window h.
Instance *OpenIn(Host *h, int t, bool activate)
{
    Instance *i = FindInstance(t, h);
    if (!i)
        i = Create(t);
    if (i)
        Dock(i, h, activate);
    return i;
}

void SelectTab(Instance *i);
void ShowFront(Host *h, int want, bool activate);

// The tab to show first, so the window opens on it; the others join hidden behind it.
void FrontFirst(std::vector<int> &tools, int want)
{
    auto front = std::find(tools.begin(), tools.end(), want);
    if (front != tools.end())
        std::rotate(tools.begin(), front, front + 1);
}

// A Tool Window with its tools: `clicked` (-1: none) whatever, the rest when they can show something.
void OpenHost(Host *h, int clicked, bool activate)
{
    std::vector<int> tools = h->tools;
    const int want = clicked >= 0 ? clicked : h->front;
    FrontFirst(tools, want);
    h->batch = true;   // one tab shown at the end, not each as it comes in
    for (int t : tools)
    {
        if (t != clicked && !OpensQuietly(t))
            continue;
        if (OpenIn(h, t, false))
            h->pending.erase(std::remove(h->pending.begin(), h->pending.end(), t), h->pending.end());
    }
    h->batch = false;
    if (h->window)
        ShowFront(h, want, activate);
}

// A tool's menu entry or hotkey: every Tool Window it is in, else its own window.
void ShowTool(int t, bool activate)
{
    const std::vector<Host *> hosts = HostsOf(t);
    if (hosts.empty())
    {
        OpenOwn(t, activate);
        return;
    }
    for (auto it = hosts.rbegin(); it != hosts.rend(); ++it)   // the first ends in front
        OpenHost(*it, t, activate);
}

// ------------------------------------------------------------ Tool Window

Instance *SelectedInstance(const Host *h)
{
    if (!h->window)
        return nullptr;
    const int k = h->window->notebook.get_current_page();
    return k >= 0 ? InstanceOfPage(h->window->notebook.get_nth_page(k)) : nullptr;
}

void SelectTab(Instance *i)
{
    if (!i->host || !i->host->window || !i->content)
        return;
    const int k = i->host->window->notebook.page_num(*i->content);
    if (k >= 0)
        i->host->window->notebook.set_current_page(k);
}

// Its caption: the tab in front (`page`, else the selected one), else its name.
void UpdateHostTitle(Host *h, Gtk::Widget *page = nullptr)
{
    if (!h->window)
        return;
    const Instance *sel = page ? InstanceOfPage(page) : SelectedInstance(h);
    const Glib::ustring title = sel ? TabText(sel->tool) : HostName(h);
    if (h->window->get_title() != title)
        h->window->set_title(title);
}

// After tabs came in hidden: tool `want` in front (else the selected tab, else the first), the Tool Window up.
void ShowFront(Host *h, int want, bool activate)
{
    if (!h->window)
        return;
    Instance *f = FindInstance(want, h);
    if (!f)
        f = SelectedInstance(h);
    if (!f && h->window->notebook.get_n_pages() > 0)
        f = InstanceOfPage(h->window->notebook.get_nth_page(0));
    if (f)
        SelectTab(f);
    UpdateHostTitle(h);
    BringUp(h->window.get(), activate);
}

// The config written now, not only at exit: what is open as it stands.
void SaveConfigNow()
{
    for (int t = 0; t < TOOL_COUNT; t++)
    {
        const Instance *own = FindInstance(t, nullptr);
        s_tools[t].open = (own && InstanceOpen(own)) || s_tools[t].pending;
    }
    for (auto &h : s_hosts)
        h->open = h->window != nullptr || !h->pending.empty();
    gui_config->save_config_file();
}

// The tools of its tabs, in the order they stand.
std::vector<int> ShownTools(const Host *h)
{
    std::vector<int> shown;
    if (!h->window)
        return shown;
    const int n = h->window->notebook.get_n_pages();
    for (int k = 0; k < n; k++)
        if (Instance *i = InstanceOfPage(h->window->notebook.get_nth_page(k)))
            if (i->host == h)
                shown.push_back(i->tool);
    return shown;
}

// After a drag: its tools in the order the tabs now stand, closed ones keeping their places.
void SaveTabOrder(Host *h)
{
    const std::vector<int> shown = ShownTools(h);
    size_t next = 0;
    for (int &t : h->tools)
        if (next < shown.size() && std::find(shown.begin(), shown.end(), t) != shown.end())
            t = shown[next++];
}

// Where a tab for tool t goes: the Tool Window's order.
int TabPosition(const Host *h, int t)
{
    auto rank = [h](int tool) {
        return std::find(h->tools.begin(), h->tools.end(), tool) - h->tools.begin();
    };
    int at = 0;
    const int n = h->window->notebook.get_n_pages();
    for (int k = 0; k < n; k++)
        if (Instance *o = InstanceOfPage(h->window->notebook.get_nth_page(k)))
            if (rank(o->tool) < rank(t))
                at = k + 1;
    return at;
}

void DestroyHost(Host *h)
{
    if (!h->window)
        return;
    // Not from inside its own handlers: the main loop finishes with it first.
    ToolHost *window = h->window.release();
    window->host = nullptr;
    window->hide();
    Glib::signal_idle().connect_once([window] { delete window; });
}

// A Tool Window goes once its last tab has left.
void HostMaybeEmpty(Host *h)
{
    if (!h || h->closing || !h->window || h->window->notebook.get_n_pages() > 0)
        return;
    Glib::signal_idle().connect_once([h] {
        if (HostAlive(h) && h->window && h->window->notebook.get_n_pages() == 0)
            DestroyHost(h);
    });
}

// Back into its own (hidden) window.
bool Undock(Instance *i)
{
    Host *h = i->host;
    if (!h || !i->window || !i->content || !h->window)
        return false;
    ToolHost *host = h->window.get();
    for (GtkAccelGroup *group : i->accels)
        gtk_window_remove_accel_group(host->gobj(), group);
    i->accels.clear();
    Gtk::Widget *content = i->content;
    g_object_ref(content->gobj());
    i->host = nullptr;   // before the page goes: the page-removed handler sees it gone
    i->content = nullptr;
    host->notebook.remove_page(*content);
    i->window->add(*content);
    g_object_unref(content->gobj());
    ApplyOwner(i->window);
    HostMaybeEmpty(h);
    return true;
}

void CloseHost(Host *h)
{
    if (!h->window)
        return;
    if (Instance *f = SelectedInstance(h))
        h->front = f->tool;
    h->closing = true;
    std::vector<Instance *> tabs;
    for (auto &i : s_instances)
        if (i->host == h)
            tabs.push_back(i.get());
    for (Instance *i : tabs)
        CloseInstance(i);
    h->closing = false;
    DestroyHost(h);
}

// This copy into Tool Window `to`: the tool leaves the one it was in.
void MoveTo(Instance *i, Host *to, bool activate)
{
    const int t = i->tool;
    if (i->host)
        LeaveHost(i->host, t);
    if (!InHost(to, t))
        to->tools.push_back(t);
    Instance *there = FindInstance(t, to);
    if (there && there != i)   // it was there already
    {
        CloseInstance(i);
        SelectTab(there);
        BringUp(to->window.get(), activate);
        return;
    }
    Dock(i, to, activate);
}

// Out of every Tool Window, into its own: its other copies close.
void MoveOut(Instance *i)
{
    const int t = i->tool;
    for (auto &h : s_hosts)
        LeaveHost(h.get(), t);
    for (Instance *o : InstancesOf(t))
        if (o != i)
            CloseInstance(o);
    Float(i, true);
}

void TabMenu(Instance *i, GdkEventButton *event)
{
    Host *h = i->host;
    if (!h || !h->window)
        return;
    s_tab_menu = std::make_unique<Gtk::Menu>();

    auto move_menu = Gtk::manage(new Gtk::Menu());
    for (auto &other : s_hosts)
    {
        Host *to = other.get();
        auto item = Gtk::manage(new Gtk::CheckMenuItem(HostName(to)));
        if (to == h)
        {
            item->set_active(true);
            item->set_sensitive(false);
        }
        else
            item->signal_activate().connect([i, to] {
                if (InstanceAlive(i) && HostAlive(to))
                    MoveTo(i, to, true);
            });
        move_menu->append(*item);
    }
    auto move = Gtk::manage(new Gtk::MenuItem(_("Move To"), true));
    move->set_submenu(*move_menu);
    s_tab_menu->append(*move);

    auto out = Gtk::manage(new Gtk::MenuItem(_("Move Out of Tool Window"), true));
    out->signal_activate().connect([i] {
        if (InstanceAlive(i))
            MoveOut(i);
    });
    s_tab_menu->append(*out);
    auto close = Gtk::manage(new Gtk::MenuItem(_("Close"), true));
    close->signal_activate().connect([i] {
        if (InstanceAlive(i))
            CloseInstance(i);
    });
    s_tab_menu->append(*close);
    s_tab_menu->show_all();
    s_tab_menu->attach_to_widget(*h->window);
    s_tab_menu->popup_at_pointer((GdkEvent *)event);
}

Gtk::Widget *TabLabel(Instance *i)
{
    // An event box, so a right click on the tab reaches its menu.
    auto box = Gtk::manage(new Gtk::EventBox());
    box->set_visible_window(false);
    box->add(*Gtk::manage(new Gtk::Label(TabText(i->tool))));
    box->add_events(Gdk::BUTTON_PRESS_MASK);
    box->signal_button_press_event().connect([i](GdkEventButton *event) {
        if (event->type != GDK_BUTTON_PRESS || event->button != 3 || !InstanceAlive(i))
            return false;
        TabMenu(i, event);
        return true;
    });
    box->show_all();
    return box;
}

ToolHost::ToolHost(Host *host_) : host(host_)
{
    set_title(HostName(host));
    signal_key_release_event().connect([this](GdkEventKey *e) { ToolHotkeyKey(this, e); return false; }, false);
    notebook.set_scrollable(true);
    // Tabs drag between Tool Windows: same group, detachable pages.
    notebook.set_group_name(kNotebookGroup);
    notebook.signal_switch_page().connect([this](Gtk::Widget *page, guint) {
        if (!host)
            return;
        UpdateHostTitle(host, page);
        if (host->closing)
            return;   // closing takes the tabs out one by one: the front stays as it was
        if (Instance *i = InstanceOfPage(page))
            host->front = i->tool;
    });
    // A tab dragged to a new place: kept for next time, in the config at once.
    notebook.signal_page_reordered().connect([this](Gtk::Widget *, guint) {
        if (!host || host->closing)
            return;
        SaveTabOrder(host);
        SaveConfigNow();
    });
    // A tab dropped here from another Tool Window: Move To, done by the drag.
    notebook.signal_page_added().connect([this](Gtk::Widget *page, guint) {
        Instance *i = InstanceOfPage(page);
        if (!host || !i || i->host == host)
            return;   // our own insert sets the host first
        Host *from = i->host;
        const int t = i->tool;
        if (from && from->window)
            for (GtkAccelGroup *group : i->accels)
                gtk_window_remove_accel_group(from->window->gobj(), group);
        for (GtkAccelGroup *group : i->accels)
            gtk_window_add_accel_group(gobj(), group);
        if (from)
            LeaveHost(from, t);
        if (!InHost(host, t))
            host->tools.push_back(t);
        i->host = host;
        SaveTabOrder(host);
        SaveConfigNow();
        bool twice = false;   // this Tool Window had a copy already: the dragged one goes
        for (auto &o : s_instances)
            twice = twice || (o.get() != i && o->tool == t && o->host == host);
        if (twice)
            Glib::signal_idle().connect_once([i] {
                if (InstanceAlive(i))
                    CloseInstance(i);
            });
        else
            SelectTab(i);
    });
    notebook.signal_page_removed().connect([this](Gtk::Widget *, guint) {
        if (!host)
            return;
        UpdateHostTitle(host);   // the last tab gone: its name again
        HostMaybeEmpty(host);
    });
    add(notebook);
    notebook.show();
}

bool ToolHost::on_delete_event(GdkEventAny *)
{
    if (host)
        CloseHost(host);
    return true;
}

bool ToolHost::on_key_press_event(GdkEventKey *event)
{
    if (ToolHotkeyKey(this, event))
        return true;
    // Ctrl+Tab / Ctrl+Shift+Tab: next / previous tab, before the tab's widgets see it.
    const bool tab = event->keyval == GDK_KEY_Tab || event->keyval == GDK_KEY_ISO_Left_Tab ||
                     event->keyval == GDK_KEY_KP_Tab;
    if (tab && (event->state & GDK_CONTROL_MASK))
    {
        const int count = notebook.get_n_pages();
        if (count > 1)
        {
            const bool back = (event->state & GDK_SHIFT_MASK) || event->keyval == GDK_KEY_ISO_Left_Tab;
            notebook.set_current_page((notebook.get_current_page() + (back ? count - 1 : 1)) % count);
        }
        return true;
    }
    return Gtk::Window::on_key_press_event(event);
}

bool ToolHost::on_configure_event(GdkEventConfigure *event)
{
    if (host && get_visible())
    {
        get_position(host->x, host->y);
        get_size(host->width, host->height);
    }
    return Gtk::Window::on_configure_event(event);
}

// True when it was just made: placed by the first tool it takes.
bool EnsureHost(Host *h)
{
    if (h->window)
        return false;
    h->window = std::make_unique<ToolHost>(h);
    ApplyOwner(h->window.get());
    return true;
}

// Saved, else sized for the tool it opened with.
void PlaceHost(Host *h, Gtk::Window *tool)
{
    ToolHost *host = h->window.get();
    if (h->width > 0 && h->height > 0)
        host->resize(h->width, h->height);
    else
    {
        int w = 0, ht = 0;
        tool->get_default_size(w, ht);
        if (w > 0 && ht > 0)
            host->resize(w, ht + 32);   // + the tab strip
    }
    if (h->x != INT_MIN && h->y != INT_MIN)
        host->move(h->x, h->y);
    else
        DefaultPlace(host, HostIndex(h) * 3);
}

// Into Tool Window h: from its own window, or from another Tool Window.
void Dock(Instance *i, Host *h, bool activate)
{
    if (!i->window || !h)
        return;
    if (i->host && i->host != h)
        Undock(i);   // back into its own window first
    const bool fresh = EnsureHost(h);
    ToolHost *host = h->window.get();
    if (!i->host)
    {
        Gtk::Window *w = i->window;
        Gtk::Widget *content = w->get_child();
        if (!content)
            return;
        const int t = i->tool;
        // A tool that keeps its own place gets it back when it floats out.
        if (kTools[t].keeps_place && w->get_visible())
        {
            w->get_position(s_tools[t].x, s_tools[t].y);
            w->get_size(s_tools[t].width, s_tools[t].height);
        }
        w->hide();
        const int at = TabPosition(h, t);
        g_object_ref(content->gobj());
        w->remove();
        i->host = h;   // before the insert: the page-added handler sees our own
        i->content = content;
        host->notebook.insert_page(*content, *TabLabel(i), at);
        host->notebook.set_tab_reorderable(*content, true);   // dragged left and right
        host->notebook.set_tab_detachable(*content, true);    // and onto another Tool Window
        g_object_unref(content->gobj());
        content->show();
        // Its menu shortcuts live on its own window: lend them to the Tool Window.
        // They only fire while its tab is in front (a hidden tab's menu is unmapped).
        for (GSList *l = gtk_accel_groups_from_object(G_OBJECT(w->gobj())); l; l = l->next)
            i->accels.push_back(GTK_ACCEL_GROUP(l->data));
        for (GtkAccelGroup *group : i->accels)
            gtk_window_add_accel_group(host->gobj(), group);
        if (fresh)
            PlaceHost(h, w);
    }
    if (h->batch)
        return;   // the opener shows its front tab once all are in
    // Opened quietly with the rest, it leaves the tab in front as it is.
    if (activate || host->notebook.get_n_pages() == 1)
        SelectTab(i);
    BringUp(host, activate);
}

void Float(Instance *i, bool activate)
{
    if (!Undock(i))
        return;
    const int t = i->tool;
    Gtk::Window *w = i->window;
    if (!kTools[t].keeps_place)
        PlaceFloating(t, w);
    else
    {
        const ToolState &s = s_tools[t];
        if (s.width > 0 && s.height > 0)
            w->resize(s.width, s.height);
        if (s.x != INT_MIN && s.y != INT_MIN)
            w->move(s.x, s.y);
    }
    BringUp(w, activate);
}

// ------------------------------------------------------------ groups, reopen

bool HostReady(const Host *h)
{
    for (int t : h->tools)
        if (OpensQuietly(t))
            return true;
    return false;
}

bool AnyHostReady()
{
    for (auto &h : s_hosts)
        if (HostReady(h.get()))
            return true;
    return false;
}

bool AnyHostOpen()
{
    for (auto &h : s_hosts)
        if (h->window)
            return true;
    return false;
}

// Tools > Tool Window: every Tool Window with a tool that can show something now.
void OpenToolWindows()
{
    for (auto it = s_hosts.rbegin(); it != s_hosts.rend(); ++it)   // the first ends in front
    {
        Host *h = it->get();
        if (h->window || HostReady(h))
            OpenHost(h, -1, true);
    }
}

void OpenPending()
{
    for (int t = 0; t < TOOL_COUNT; t++)
    {
        if (!s_tools[t].pending || !Available(t))
            continue;
        s_tools[t].pending = false;
        if (OpensQuietly(t) && HostsOf(t).empty())
            OpenOwn(t, false);
    }
    for (auto &h : s_hosts)
    {
        std::vector<int> waiting = h->pending;
        FrontFirst(waiting, h->front);
        bool docked = false;
        h->batch = true;   // shown once, on its front tab
        for (int t : waiting)
        {
            if (!Available(t))
                continue;
            h->pending.erase(std::remove(h->pending.begin(), h->pending.end(), t), h->pending.end());
            if (OpensQuietly(t) && InHost(h.get(), t) && OpenIn(h.get(), t, false))
                docked = true;
        }
        h->batch = false;
        if (docked)
            ShowFront(h.get(), h->front, false);
        else if (h->window)
            if (Instance *f = FindInstance(h->front, h.get()))
                SelectTab(f);
    }
}

// Open copies of tool t to the places the Tool Window Manager now gives it.
void SyncTool(int t)
{
    std::vector<Instance *> open;
    for (Instance *i : InstancesOf(t))
        if (InstanceOpen(i))
            open.push_back(i);
    if (open.empty())
        return;
    const std::vector<Host *> targets = HostsOf(t);
    if (targets.empty())
    {
        Instance *keep = open[0];
        for (Instance *i : open)
            if (!i->host)
                keep = i;
        for (Instance *i : open)
            if (i != keep)
                CloseInstance(i);
        if (keep->host)
            Float(keep, false);
        return;
    }
    std::vector<Host *> lacking;
    for (Host *h : targets)
        if (!FindInstance(t, h))
            lacking.push_back(h);
    for (Instance *i : open)
    {
        if (i->host && std::find(targets.begin(), targets.end(), i->host) != targets.end())
            continue;
        if (!lacking.empty())
        {
            Dock(i, lacking.front(), false);
            lacking.erase(lacking.begin());
        }
        else
            CloseInstance(i);
    }
    for (Host *h : lacking)
        if (OpensQuietly(t))
            OpenIn(h, t, false);
}

// ------------------------------------------------------------ Tool Window Manager

// A row per tool; a column for its own window, then one per Tool Window. A tool
// ticked in a Tool Window has no own window; ticked in several, it opens in each.
struct ManagerColumn
{
    Host *host;          // null: added here, made on OK
    std::string name;    // empty: "Tabbed Window #n"
};

struct Manager
{
    std::vector<ManagerColumn> cols;
    std::vector<std::vector<char>> in;                    // [tool][column]
    std::vector<int> rows;                                // the tools listed
    Gtk::Box *holder = nullptr;                           // where the grid goes
    std::unique_ptr<Gtk::Grid> grid;                      // remade on Add / Remove
    std::vector<Gtk::Entry *> names;
    std::vector<std::vector<Gtk::CheckButton *>> checks;  // [tool][column 0 = own window]
    bool updating = false;                                // setting the checks: not a click
    sigc::connection rebuild;                             // a remake waiting for the main loop
};

void ManagerBuild(Manager &m);

// Not from inside a button's own handler: the grid it is in goes.
void ManagerRebuildLater(Manager &m)
{
    m.grid->set_sensitive(false);   // no clicks on the old one meanwhile
    m.rebuild.disconnect();
    m.rebuild = Glib::signal_idle().connect([&m] {
        ManagerBuild(m);
        return false;
    });
}

// The typed names; a column's own default name counts as none, so it keeps its number.
void ManagerReadNames(Manager &m)
{
    for (size_t c = 0; c < m.cols.size() && c < m.names.size(); c++)
    {
        std::string name = m.names[c]->get_text().raw();
        name.erase(0, name.find_first_not_of(' '));
        name.erase(name.find_last_not_of(' ') + 1);
        m.cols[c].name = (name.empty() || name == DefaultHostName((int)c).raw()) ? std::string() : name;
    }
}

void ManagerShowRow(Manager &m, int t)
{
    m.updating = true;
    bool any = false;
    for (size_t c = 0; c < m.cols.size(); c++)
    {
        m.checks[t][c + 1]->set_active(m.in[t][c] != 0);
        any = any || m.in[t][c];
    }
    m.checks[t][0]->set_active(!any);
    m.updating = false;
}

// A tick: its own window clears the row; a Tool Window clears its own window, and the
// other Tool Windows too for a tool that runs in one place.
void ManagerClick(Manager &m, int t, int c)
{
    if (m.updating)
        return;
    std::vector<char> &row = m.in[t];
    if (c == 0)
        std::fill(row.begin(), row.end(), 0);
    else
    {
        const bool on = m.checks[t][c]->get_active();
        if (on && SingleInstance(t))
            std::fill(row.begin(), row.end(), 0);
        row[c - 1] = on;
    }
    ManagerShowRow(m, t);
}

void ManagerBuild(Manager &m)
{
    if (m.grid)
        m.holder->remove(*m.grid);
    m.grid = std::make_unique<Gtk::Grid>();
    m.names.clear();
    m.checks.assign(TOOL_COUNT, std::vector<Gtk::CheckButton *>());
    Gtk::Grid &grid = *m.grid;
    grid.set_row_spacing(4);
    grid.set_column_spacing(12);
    const int columns = (int)m.cols.size();

    auto own = Gtk::manage(new Gtk::Label(_("Single Window")));
    own->set_valign(Gtk::ALIGN_START);
    grid.attach(*own, 1, 0, 1, 1);
    for (int c = 0; c < columns; c++)
    {
        auto name = Gtk::manage(new Gtk::Entry());
        name->set_text(m.cols[c].name.empty() ? DefaultHostName(c) : Glib::ustring(m.cols[c].name));
        name->set_width_chars(14);
        name->set_max_length(100);
        name->set_alignment(0.5f);
        S9xToolTip(*name, _("This Tool Window's name. Type to rename it."));
        grid.attach(*name, 2 + c, 0, 1, 1);
        m.names.push_back(name);

        auto remove = Gtk::manage(new Gtk::Button(_("Remove")));
        remove->set_halign(Gtk::ALIGN_CENTER);
        remove->set_sensitive(columns > 1);   // there is always one
        S9xToolTip(*remove, _("Remove this Tool Window. A tool left in no Tool Window gets its own window."));
        remove->signal_clicked().connect([&m, c] {
            ManagerReadNames(m);
            if (m.cols.size() <= 1 || c >= (int)m.cols.size())
                return;
            m.cols.erase(m.cols.begin() + c);
            for (auto &row : m.in)
                row.erase(row.begin() + c);
            ManagerRebuildLater(m);
        });
        grid.attach(*remove, 2 + c, 1, 1, 1);
    }
    auto add = Gtk::manage(new Gtk::Button(_("Add Tool Window")));
    add->set_valign(Gtk::ALIGN_START);
    add->set_sensitive(columns < kMaxHosts);
    S9xToolTip(*add, _("Add a Tool Window, then tick the tools it holds."));
    add->signal_clicked().connect([&m] {
        ManagerReadNames(m);
        if ((int)m.cols.size() >= kMaxHosts)
            return;
        m.cols.push_back({ nullptr, std::string() });
        for (auto &row : m.in)
            row.push_back(0);
        ManagerRebuildLater(m);
    });
    grid.attach(*add, 2 + columns, 0, 1, 1);

    int row = 2;
    for (int t : m.rows)
    {
        grid.attach(*Gtk::manage(new Gtk::Label(TabText(t), Gtk::ALIGN_START)), 0, row, 1, 1);
        for (int c = 0; c <= columns; c++)
        {
            auto check = Gtk::manage(new Gtk::CheckButton());
            check->set_halign(Gtk::ALIGN_CENTER);
            check->signal_toggled().connect([&m, t, c] { ManagerClick(m, t, c); });
            grid.attach(*check, 1 + c, row, 1, 1);
            m.checks[t].push_back(check);
        }
        ManagerShowRow(m, t);
        row++;
    }
    m.holder->pack_start(grid, Gtk::PACK_SHRINK);
    grid.show_all();
}

// OK: the Tool Windows as listed, and the open tools moved to their places now.
void ManagerApply(Manager &m)
{
    ManagerReadNames(m);
    std::vector<std::unique_ptr<Host>> next, removed;
    for (size_t c = 0; c < m.cols.size(); c++)
    {
        std::unique_ptr<Host> h;
        for (auto &old : s_hosts)
            if (old && old.get() == m.cols[c].host)
                h = std::move(old);
        if (!h)
            h = std::make_unique<Host>();
        h->name = m.cols[c].name;
        // Its tools in their old order, the newly ticked ones after them.
        std::vector<int> tools;
        for (int t : h->tools)
            if (m.in[t][c])
                tools.push_back(t);
        for (int t = 0; t < TOOL_COUNT; t++)
            if (m.in[t][c] && std::find(tools.begin(), tools.end(), t) == tools.end())
                tools.push_back(t);
        h->tools = tools;
        Host *raw = h.get();
        h->pending.erase(std::remove_if(h->pending.begin(), h->pending.end(),
                                        [raw](int t) { return !InHost(raw, t); }), h->pending.end());
        next.push_back(std::move(h));
    }
    for (auto &old : s_hosts)
        if (old)
        {
            old->tools.clear();
            removed.push_back(std::move(old));
        }
    s_hosts = std::move(next);
    for (int t = 0; t < TOOL_COUNT; t++)
        SyncTool(t);
    // Emptied by SyncTool; their windows go from the main loop, so the Host lives on with them.
    for (auto &h : removed)
    {
        Host *gone = h.release();
        CloseHost(gone);
        Glib::signal_idle().connect_once([gone] { delete gone; });
    }
    for (auto &h : s_hosts)
        UpdateHostTitle(h.get());
}

void ShowManager()
{
    Gtk::Window *parent = top_level && top_level->window ? top_level->window.get() : nullptr;
    Gtk::Dialog dialog(_("Tool Windows"), true);
    if (parent)
        dialog.set_transient_for(*parent);
    dialog.add_button(_("_Cancel"), Gtk::RESPONSE_CANCEL);
    Gtk::Button *ok = dialog.add_button(_("_OK"), Gtk::RESPONSE_OK);
    S9xToolTip(*ok, _("Move the open tools to their new places."));
    dialog.set_default_response(Gtk::RESPONSE_OK);

    auto *content = dialog.get_content_area();
    content->set_spacing(8);
    content->set_border_width(10);
    auto *info = Gtk::manage(new Gtk::Label(
        _("Tick where each tool runs: its own window, or as a tab of one or more Tool Windows. The cheat tools and Lua run in one place.")));
    info->set_line_wrap(true);
    info->set_max_width_chars(60);
    info->set_xalign(0.0f);
    content->pack_start(*info, Gtk::PACK_SHRINK);

    Manager m;
    m.holder = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 0));
    content->pack_start(*m.holder, Gtk::PACK_SHRINK);
    for (auto &h : s_hosts)
        m.cols.push_back({ h.get(), h->name });
    m.in.assign(TOOL_COUNT, std::vector<char>(m.cols.size(), 0));
    for (int t = 0; t < TOOL_COUNT; t++)
    {
        if (kTools[t].dockable)
            m.rows.push_back(t);
        for (size_t c = 0; c < m.cols.size(); c++)
            m.in[t][c] = InHost(m.cols[c].host, t);
    }
    ManagerBuild(m);

    dialog.show_all();
    const int response = dialog.run();
    m.rebuild.disconnect();
    dialog.hide();
    if (response == Gtk::RESPONSE_OK)
        ManagerApply(m);
    if (m.grid)
        m.holder->remove(*m.grid);
}

// ------------------------------------------------------------ menu

void UpdateMenu()
{
    for (int t = 0; t < TOOL_COUNT; t++)
    {
        s_menu_items[t]->set_sensitive(Available(t));
        if (s_extra_items[t])
            s_extra_items[t]->set_sensitive(!kTools[t].extra_enabled || kTools[t].extra_enabled());
        if (kTools[t].extra_checked)
            SetTick(static_cast<Gtk::CheckMenuItem *>(s_extra_items[t]), kTools[t].extra_checked());
    }

    // Tests: on the menu only when a pack is near the program; each needs its own.
    const bool acid = S9xAcidTestsPackPresent(false), gambatte = S9xAcidTestsPackPresent(true);
    s_tests_separator->set_visible(acid || gambatte);
    s_tests_item->set_visible(acid || gambatte);
    s_test_items[0]->set_sensitive(acid);
    s_test_items[1]->set_sensitive(gambatte);
    s_window_item->set_sensitive(AnyHostReady() || AnyHostOpen());
    SetTick(s_window_item, AnyHostOpen());
    SetTick(s_keep_above_item, s_keep_above);
    SetTick(s_reopen_item, s_reopen);
    SetTick(s_tool_tips_item, s_tool_tips);
}

// ------------------------------------------------------------ config

const char kHostSection[] = "ToolWindows";

std::string HostKey(int n, const char *what)
{
    return std::string(kHostSection) + "::Window" + std::to_string(n) + what;
}

int ToolByKey(const std::string &key)
{
    for (int t = 0; t < TOOL_COUNT; t++)
        if (!strcasecmp(kTools[t].config_key, key.c_str()))
            return t;
    return -1;
}

// Before the manager: each tool's "in the Tool Window" tick, tab order and window number.
void LoadLegacyHosts(ConfigFile &cf)
{
    struct Old { int tool, window, order; };
    std::vector<Old> old;
    int windows = 1;
    for (int t = 0; t < TOOL_COUNT; t++)
    {
        const std::string key = std::string("Tools::") + kTools[t].config_key;
        if (!kTools[t].dockable || !cf.Exists((key + "InToolWindow").c_str()) ||
            !cf.GetBool((key + "InToolWindow").c_str()))
            continue;
        int window = 1;
        if (cf.Exists((key + "ToolWindow").c_str()))
            window = std::clamp((int)cf.GetInt((key + "ToolWindow").c_str()), 1, kMaxHosts);
        int order = -1;
        if (cf.Exists((key + "TabOrder").c_str()))
            order = cf.GetInt((key + "TabOrder").c_str());
        old.push_back({ t, window, order });
        windows = std::max(windows, window);
    }
    std::sort(old.begin(), old.end(), [](const Old &a, const Old &b) {
        const int ra = a.order >= 0 ? a.order : a.tool, rb = b.order >= 0 ? b.order : b.tool;
        return ra != rb ? ra < rb : a.tool < b.tool;
    });
    for (int n = 1; n <= windows; n++)
    {
        auto h = std::make_unique<Host>();
        for (const Old &o : old)
            if (o.window == n)
                h->tools.push_back(o.tool);
        const std::string place = n == 1 ? std::string("Tools::ToolWindow")
                                         : "Tools::ToolWindow" + std::to_string(n);
        auto get = [&cf](const std::string &k, int &value) {
            if (cf.Exists(k.c_str()))
                value = cf.GetInt(k.c_str());
        };
        get(place + "X", h->x);
        get(place + "Y", h->y);
        get(place + "Width", h->width);
        get(place + "Height", h->height);
        int front = -1;
        get(place + "Tab", front);
        h->front = front >= 0 && front < TOOL_COUNT ? front : -1;
        // "<tool>Open" was the tool's, wherever it was: now its Tool Window's.
        for (int t : h->tools)
            if (s_tools[t].open)
            {
                h->open = true;
                s_tools[t].open = false;
            }
        if (n == 1 || !h->tools.empty())
            s_hosts.push_back(std::move(h));
    }
}

void SaveHostConfig(ConfigFile &cf, int n, const Host &h)
{
    std::string tools;
    for (int t : h.tools)
        tools += (tools.empty() ? "" : ",") + std::string(kTools[t].config_key);
    cf.SetString(HostKey(n, "Name").c_str(), h.name, "Empty = Tabbed Window #n");
    cf.SetString(HostKey(n, "Tools").c_str(), tools, "Its tabs, in order");
    cf.SetInt(HostKey(n, "X").c_str(), h.x, "Saved left position in screen pixels (-2147483648 = place it automatically)");
    cf.SetInt(HostKey(n, "Y").c_str(), h.y);
    cf.SetInt(HostKey(n, "Width").c_str(), h.width, "Saved size (0 = fit the first tab)");
    cf.SetInt(HostKey(n, "Height").c_str(), h.height);
    cf.SetString(HostKey(n, "Front").c_str(), h.front >= 0 && h.front < TOOL_COUNT ? kTools[h.front].config_key : "",
                 "The tab in front");
    cf.SetBool(HostKey(n, "Open").c_str(), h.open, "true", "false", "Open when the emulator last closed");
}

} // namespace

int S9xToolHotkeySlot(const char *name)
{
    for (int t = 0; t < TOOL_COUNT; t++)
        if (!strcasecmp(name, kTools[t].hotkey_name))
            return t;
    return strcasecmp(name, kWindowHotkey) ? -1 : TOOL_COUNT;
}

void S9xToolHotkey(int slot)
{
    // As the menu: a greyed entry does nothing.
    if (slot >= 0 && slot < TOOL_COUNT)
    {
        if (Available(slot))
            ShowTool(slot, true);
    }
    else if (slot == TOOL_COUNT && (AnyHostReady() || AnyHostOpen()))
        OpenToolWindows();
}

Gtk::MenuItem *S9xToolWindowsCreateMenu()
{
    auto menu = Gtk::manage(new Gtk::Menu());
    auto separator = [menu] { menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem())); };

    // The tools, a separator between groups.
    for (int t = 0; t < TOOL_COUNT; t++)
    {
        const ToolDesc &d = kTools[t];
        if (t && d.group != kTools[t - 1].group)
            separator();
        s_menu_items[t] = Gtk::manage(new Gtk::MenuItem(_(d.menu_text), true));
        s_menu_items[t]->signal_activate().connect([t] { ShowTool(t, true); });
        menu->append(*s_menu_items[t]);
        if (d.extra_text)
        {
            if (d.extra_checked)
            {
                s_extra_items[t] = Gtk::manage(new Gtk::CheckMenuItem(_(d.extra_text), true));
                s_extra_items[t]->signal_activate().connect([t] {
                    if (!s_setting_tick)
                        kTools[t].extra();
                });
            }
            else
            {
                s_extra_items[t] = Gtk::manage(new Gtk::MenuItem(_(d.extra_text), true));
                s_extra_items[t]->signal_activate().connect([t] { kTools[t].extra(); });
            }
            menu->append(*s_extra_items[t]);
        }
    }
    separator();

    // Checked while one is open; opening them again brings them forward.
    s_window_item = Gtk::manage(new Gtk::CheckMenuItem(_("Tool _Window"), true));
    s_window_item->signal_activate().connect([] {
        if (s_setting_tick)
            return;
        OpenToolWindows();
        SetTick(s_window_item, AnyHostOpen());
    });
    menu->append(*s_window_item);

    auto manager_item = Gtk::manage(new Gtk::MenuItem(_("Tool Window Ma_nager..."), true));
    manager_item->signal_activate().connect([] { ShowManager(); });
    menu->append(*manager_item);
    separator();

    s_keep_above_item = Gtk::manage(new Gtk::CheckMenuItem(_("Tool Window Always _on Top"), true));
    s_keep_above_item->signal_activate().connect([] {
        if (s_setting_tick)
            return;
        s_keep_above = s_keep_above_item->get_active();
        S9xToolWindowsUpdateOwners();
    });
    menu->append(*s_keep_above_item);

    s_reopen_item = Gtk::manage(new Gtk::CheckMenuItem(_("Reopen Tool Window at _Game Load"), true));
    s_reopen_item->signal_activate().connect([] {
        if (!s_setting_tick)
            s_reopen = s_reopen_item->get_active();
    });
    menu->append(*s_reopen_item);

    s_tool_tips_item = Gtk::manage(new Gtk::CheckMenuItem(_("Show Tooltips"), true));
    s_tool_tips_item->signal_activate().connect([] {
        if (!s_setting_tick && s_tool_tips_item->get_active() != s_tool_tips)
            SetToolTipsShown(s_tool_tips_item->get_active());
    });
    menu->append(*s_tool_tips_item);

    // Tests: the Game Boy core's test runners, over test packs distributed separately.
    s_tests_separator = Gtk::manage(new Gtk::SeparatorMenuItem());
    menu->append(*s_tests_separator);
    auto tests_menu = Gtk::manage(new Gtk::Menu());
    s_test_items[0] = Gtk::manage(new Gtk::MenuItem(_("_Acid Tests..."), true));
    s_test_items[0]->signal_activate().connect([] { S9xShowAcidTestsWindow(false); });
    tests_menu->append(*s_test_items[0]);
    s_test_items[1] = Gtk::manage(new Gtk::MenuItem(_("_Gambatte Tests..."), true));
    s_test_items[1]->signal_activate().connect([] { S9xShowAcidTestsWindow(true); });
    tests_menu->append(*s_test_items[1]);
    s_tests_item = Gtk::manage(new Gtk::MenuItem(_("T_ests"), true));
    s_tests_item->set_submenu(*tests_menu);
    menu->append(*s_tests_item);

    menu->signal_show().connect([] { UpdateMenu(); });

    auto item = Gtk::manage(new Gtk::MenuItem(_("_Tools"), true));
    item->set_submenu(*menu);
    item->show_all();
    s_tests_separator->hide();
    s_tests_item->hide();
    return item;
}

Gtk::Window *S9xToolWindowsOwner()
{
    // Not transient, a tool can go behind the game window; transient, it stays above it.
    if (!top_level || !top_level->window)
        return nullptr;
    return (s_keep_above || gui_config->always_on_top) ? top_level->window.get() : nullptr;
}

Gtk::Window *S9xToolWindowsDialogParent(Gtk::Window *tool)
{
    if (Instance *i = InstanceOfWindow(tool))
        if (i->host && i->host->window)
            return i->host->window.get();
    return tool;
}

bool S9xToolWindowsShowing(Gtk::Window *tool)
{
    Gtk::Widget *content = tool->get_child();
    Gtk::Window *top = tool;
    if (Instance *i = InstanceOfWindow(tool))
        if (i->host && i->host->window)
        {
            content = i->content;
            top = i->host->window.get();
        }
    // A background tab's page and a hidden window are unmapped.
    if (!content || !content->get_mapped())
        return false;
    auto gdk_window = top->get_window();
    return !(gdk_window && (gdk_window->get_state() & Gdk::WINDOW_STATE_ICONIFIED));
}

bool S9xToolWindowsDocked(Gtk::Window *tool)
{
    Instance *i = InstanceOfWindow(tool);
    return i && i->host;
}

bool S9xToolWindowsPresent(Gtk::Window *tool)
{
    if (Instance *i = InstanceOfWindow(tool))
        if (Host *h = i->host)
        {
            SelectTab(i);
            BringUp(h->window.get(), true);
            return true;
        }
    // A one-place tool ticked in a Tool Window: there, as a tab.
    for (int t = 0; t < TOOL_COUNT; t++)
        if (kTools[t].window && kTools[t].window() == tool)
        {
            const std::vector<Host *> hosts = HostsOf(t);
            if (hosts.empty())
                return false;
            OpenIn(hosts[0], t, true);
            return true;
        }
    return false;
}

void S9xToolWindowsClose(int tool)
{
    if (tool < 0 || tool >= TOOL_COUNT)
        return;
    const std::vector<Instance *> copies = InstancesOf(tool);
    for (Instance *i : copies)
        CloseInstance(i);
    if (copies.empty() && kTools[tool].window && kTools[tool].window())
        kTools[tool].close(kTools[tool].window());   // shown outside the Tool Windows
}

void S9xToolWindowsCloseWindow(Gtk::Window *tool)
{
    if (Instance *i = InstanceOfWindow(tool))
        CloseInstance(i);
    else
        tool->hide();
}

void S9xToolWindowsInit()
{
    if (s_hosts.empty())
        s_hosts.push_back(std::make_unique<Host>());
    for (int t = 0; t < TOOL_COUNT; t++)
        s_tools[t].pending = s_reopen && s_tools[t].open && HostsOf(t).empty();
    for (auto &h : s_hosts)
        h->pending = s_reopen && h->open ? h->tools : std::vector<int>();
    OpenPending();
}

void S9xToolWindowsOnContentChanged()
{
    S9xCheatSearchGameLoaded();
    OpenPending();
}

void S9xToolWindowsShutdown()
{
    for (int t = 0; t < TOOL_COUNT; t++)
    {
        const Instance *own = FindInstance(t, nullptr);
        s_tools[t].open = (own && InstanceOpen(own)) || s_tools[t].pending;
    }
    for (auto &h : s_hosts)
    {
        h->open = h->window != nullptr || !h->pending.empty();
        CloseHost(h.get());   // takes Lua out of them too
    }
    // The Lua window is the Lua code's to close (S9xLuaWindowShutdown).
    std::vector<Instance *> own;
    for (auto &i : s_instances)
        if (!kTools[i->tool].keeps_place)
            own.push_back(i.get());
    for (Instance *i : own)
        CloseInstance(i);
}

void S9xToolWindowsUpdateOwners()
{
    for (auto &i : s_instances)
        if (!i->host && i->window)
            ApplyOwner(i->window);
    for (auto &h : s_hosts)
        if (h->window)
            ApplyOwner(h->window.get());
}

void S9xToolTip(Gtk::Widget &widget, const Glib::ustring &text)
{
    widget.set_tooltip_text(text);
    g_object_set_data(G_OBJECT(widget.gobj()), kTipKey, GINT_TO_POINTER(1));
    if (!s_tool_tips)
        widget.set_has_tooltip(false);
}

const std::vector<ToolConfigItem> &S9xToolWindowsConfigItems()
{
    static std::vector<ToolConfigItem> items;
    if (!items.empty())
        return items;
    auto add_int = [](const std::string &name, int &value, const char *comment) {
        items.push_back({ name, &value, nullptr, comment });
    };
    auto add_bool = [](const std::string &name, bool &value, const char *comment) {
        items.push_back({ name, nullptr, &value, comment });
    };

    // Each tool's own window; the Tool Windows have a section of their own.
    for (int t = 0; t < TOOL_COUNT; t++)
    {
        const ToolDesc &d = kTools[t];
        ToolState &s = s_tools[t];
        const std::string key = d.config_key;
        if (!d.keeps_place)
        {
            add_int(key + "X", s.x, "Saved left position in screen pixels (-2147483648 = place it automatically)");
            add_int(key + "Y", s.y, "Saved top position in screen pixels (-2147483648 = place it automatically)");
            add_int(key + "Width", s.width, "Saved width (0 = default)");
            add_int(key + "Height", s.height, "Saved height (0 = default)");
        }
        add_bool(key + "Open", s.open, "Open in its own window when the emulator last closed (reopens with Tools > Reopen Tool Window at Game Load)");
    }
    add_bool("KeepAboveGame", s_keep_above, "true to keep tool windows above the game window (Tools > Tool Window Always on Top)");
    add_bool("ReopenAtLaunch", s_reopen, "true to reopen the tools that were open when the emulator closed (Tools > Reopen Tool Window at Game Load)");
    add_bool("ShowTooltips", s_tool_tips, "true for the tools' hover help (Tools > Show Tooltips)");
    return items;
}

void S9xToolWindowsLoadConfig(ConfigFile &cf)
{
    s_hosts.clear();
    const std::string count_key = std::string(kHostSection) + "::Count";
    const int count = cf.Exists(count_key.c_str()) ? (int)cf.GetInt(count_key.c_str()) : 0;
    for (int n = 1; n <= count && n <= kMaxHosts; n++)
    {
        auto h = std::make_unique<Host>();
        h->name = cf.GetString(HostKey(n, "Name").c_str(), std::string());
        const std::string list = cf.GetString(HostKey(n, "Tools").c_str(), std::string());
        size_t start = 0;
        while (start <= list.size())
        {
            size_t end = list.find(',', start);
            if (end == std::string::npos)
                end = list.size();
            std::string key = list.substr(start, end - start);
            key.erase(0, key.find_first_not_of(' '));
            key.erase(key.find_last_not_of(' ') + 1);
            const int t = ToolByKey(key);
            if (t >= 0 && kTools[t].dockable && !InHost(h.get(), t))
                h->tools.push_back(t);
            start = end + 1;
        }
        auto get = [&cf, n](const char *what, int &value) {
            if (cf.Exists(HostKey(n, what).c_str()))
                value = cf.GetInt(HostKey(n, what).c_str());
        };
        get("X", h->x);
        get("Y", h->y);
        get("Width", h->width);
        get("Height", h->height);
        h->front = ToolByKey(cf.GetString(HostKey(n, "Front").c_str(), std::string()));
        h->open = cf.Exists(HostKey(n, "Open").c_str()) && cf.GetBool(HostKey(n, "Open").c_str());
        s_hosts.push_back(std::move(h));
    }
    if (count <= 0)
        LoadLegacyHosts(cf);
    if (s_hosts.empty())
        s_hosts.push_back(std::make_unique<Host>());
    // A one-place tool stays in the first Tool Window that has it.
    for (int t = 0; t < TOOL_COUNT; t++)
    {
        if (!SingleInstance(t))
            continue;
        bool seen = false;
        for (auto &h : s_hosts)
            if (InHost(h.get(), t))
            {
                if (seen)
                    LeaveHost(h.get(), t);
                seen = true;
            }
    }
}

void S9xToolWindowsSaveConfig(ConfigFile &cf)
{
    const int count = std::max(1, (int)s_hosts.size());
    cf.SetInt((std::string(kHostSection) + "::Count").c_str(), count,
              "The Tool Windows (Tools > Tool Window Manager); WindowNTools lists each one's tabs in order");
    if (s_hosts.empty())
        SaveHostConfig(cf, 1, Host());
    for (size_t k = 0; k < s_hosts.size(); k++)
        SaveHostConfig(cf, (int)k + 1, *s_hosts[k]);
}
