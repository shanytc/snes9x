/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

// Tool windows: the table every tool comes from, the tabbed Tool Window that
// can hold them, and reopening them at the next launch.

#include "gtk_tool_windows.h"
#include "gtk_s9x.h"
#include "gtk_s9xwindow.h"
#include "gtk_config.h"
#include "gtk_ppu_viewer.h"
#include "gtk_cheat.h"
#include "gtk_lua_window.h"
#include "gtk_hex_editor.h"
#include "lua/lua_engine.h"

#include "snes9x.h"
#include "display.h"
#ifdef RETROACHIEVEMENTS_SUPPORT
#include "retroachievements.h"
#endif

#include <algorithm>
#include <climits>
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
    Gtk::Window *(*create)();    // makes it hidden, or returns the one there is
    Gtk::Window *(*window)();    // the one there is, or nullptr
    void (*close)();
    bool keeps_place;            // sizes and places itself: no geometry here
    bool dockable;
    bool cheat;                  // never opened quietly in hardcore mode
    const char *extra_text;      // a command of the tool's, below it on the menu
    void (*extra)();
    bool (*extra_enabled)();
};

// The tools, in Tools menu order. Add a row (and a ToolId) for a new tool.
const ToolDesc kTools[TOOL_COUNT] = {
    { "CheatEditor", N_("_Cheat Editor..."), "ToolCheatEditor", NEEDS_GAME, 0,
      S9xCreateCheatsWindow, S9xCheatsWindow, S9xCloseCheatsWindow, false, true, true },
    { "TileViewer", N_("SNES _Tile Viewer..."), "ToolTileViewer", NEEDS_SNES, 1,
      S9xCreateTileViewer, S9xTileViewerWindow, S9xCloseTileViewer, false, true, false },
    { "TilemapViewer", N_("SNES Tile_map Viewer..."), "ToolTilemapViewer", NEEDS_SNES, 1,
      S9xCreateTilemapViewer, S9xTilemapViewerWindow, S9xCloseTilemapViewer, false, true, false },
    { "SpriteViewer", N_("SNES _Sprite Viewer..."), "ToolSpriteViewer", NEEDS_SNES, 1,
      S9xCreateSpriteViewer, S9xSpriteViewerWindow, S9xCloseSpriteViewer, false, true, false },
    { "GBTileViewer", N_("GB T_ile Viewer..."), "ToolGBTileViewer", NEEDS_GB, 2,
      S9xCreateGBTileViewer, S9xGBTileViewerWindow, S9xCloseGBTileViewer, false, true, false },
    { "GBTilemapViewer", N_("GB Tilem_ap Viewer..."), "ToolGBTilemapViewer", NEEDS_GB, 2,
      S9xCreateGBTilemapViewer, S9xGBTilemapViewerWindow, S9xCloseGBTilemapViewer, false, true, false },
    { "GBSpriteViewer", N_("GB Sp_rite Viewer..."), "ToolGBSpriteViewer", NEEDS_GB, 2,
      S9xCreateGBSpriteViewer, S9xGBSpriteViewerWindow, S9xCloseGBSpriteViewer, false, true, false },
    { "HexEditor", N_("He_x Editor..."), "ToolHexEditor", NEEDS_GAME, 3,
      S9xCreateHexEditor, S9xHexEditorWindow, S9xCloseHexEditor, false, true, false },
    // Keeps its own place and size; closing it only hides it, so its scripts live on.
    { "LuaScripting", N_("_Lua Scripting..."), "ToolLuaScripting", NEEDS_NOTHING, 4,
      S9xCreateLuaWindow, S9xLuaWindow, S9xCloseLuaWindow, true, true, false,
      N_("Stop All Scri_pts"), [] { S9xLuaStop(0); }, [] { return !S9xLuaScripts().empty(); } },
};

const char kWindowHotkey[] = "ToolWindow";

struct ToolState
{
    bool docked = false;
    bool in_tool_window = false;       // config: it opens in the Tool Window
    int tab_order = -1;                // config: its place among the tabs (-1: the Tools menu's)
    bool open = false;                 // config: it was open when the emulator closed
    bool pending = false;              // reopens once what it shows is loaded
    int x = INT_MIN, y = INT_MIN;      // floating place, INT_MIN = not saved
    int width = 0, height = 0;
    Gtk::Widget *content = nullptr;    // while docked: its page
    std::vector<GtkAccelGroup *> accels;   // while docked: its shortcuts, lent to the Tool Window
};

class ToolHost : public Gtk::Window
{
  public:
    ToolHost();
    Gtk::Notebook notebook;

  protected:
    bool on_delete_event(GdkEventAny *event) override;
    bool on_key_press_event(GdkEventKey *event) override;
    bool on_configure_event(GdkEventConfigure *event) override;
};

ToolState s_tools[TOOL_COUNT];
bool s_keep_above = false;
bool s_reopen = true;
int s_host_x = INT_MIN, s_host_y = INT_MIN, s_host_width = 0, s_host_height = 0;
int s_host_tab = -1;                   // the tab in front, by Tools menu place
std::unique_ptr<ToolHost> s_host;
bool s_closing_host = false;
std::unique_ptr<Gtk::Menu> s_tab_menu;

Gtk::MenuItem *s_menu_items[TOOL_COUNT] = {};
Gtk::MenuItem *s_extra_items[TOOL_COUNT] = {};
Gtk::CheckMenuItem *s_tab_items[TOOL_COUNT] = {};
Gtk::CheckMenuItem *s_window_item = nullptr;
Gtk::CheckMenuItem *s_keep_above_item = nullptr;
Gtk::CheckMenuItem *s_reopen_item = nullptr;

void Dock(int t, bool activate);
void Float(int t, bool activate);
void CloseHost();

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

bool InToolWindow(int t)
{
    return kTools[t].dockable && s_tools[t].in_tool_window;
}

Gtk::Window *ToolWindowOf(int t)
{
    return kTools[t].window();
}

bool IsOpen(int t)
{
    Gtk::Window *w = ToolWindowOf(t);
    return w && (s_tools[t].docked || w->get_visible());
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

// ------------------------------------------------------------ floating

// Its moves and sizes are kept while it floats.
void Track(int t, Gtk::Window *w)
{
    w->signal_configure_event().connect([t, w](GdkEventConfigure *) {
        ToolState &s = s_tools[t];
        if (!s.docked && w->get_visible())
        {
            w->get_position(s.x, s.y);
            w->get_size(s.width, s.height);
        }
        return false;
    }, false);
}

// First time open: over the game window, each tool a step down from the one before.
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

void OpenOne(int t, bool activate)
{
    const ToolDesc &d = kTools[t];
    ToolState &s = s_tools[t];
    s.pending = false;
    Gtk::Window *w = ToolWindowOf(t);
    if (w && (s.docked || w->get_visible()))
    {
        if (s.docked)
            Dock(t, activate);   // selects its tab when activated
        else
            BringUp(w, activate);
        return;
    }

    const bool fresh = !w;
    w = d.create();
    if (!w)
        return;
    if (fresh && !d.keeps_place)
        Track(t, w);
    ApplyOwner(w);
    if (InToolWindow(t))
    {
        Dock(t, activate);
        return;
    }
    if (!d.keeps_place)
        PlaceFloating(t, w);
    BringUp(w, activate);
}

// A tab opens with the rest of the Tool Window, in Tools menu order so the
// first tab is in front; activated, it comes to the front instead.
void ShowTool(int t, bool activate)
{
    if (InToolWindow(t))
        for (int o = 0; o < TOOL_COUNT; o++)
            if (InToolWindow(o) && !IsOpen(o) && OpensQuietly(o))
                OpenOne(o, false);
    OpenOne(t, activate);
}

// ------------------------------------------------------------ Tool Window

int TabTool(Gtk::Widget *page)
{
    for (int t = 0; t < TOOL_COUNT; t++)
        if (s_tools[t].docked && s_tools[t].content == page)
            return t;
    return -1;
}

int SelectedTool()
{
    if (!s_host)
        return -1;
    const int i = s_host->notebook.get_current_page();
    return i >= 0 ? TabTool(s_host->notebook.get_nth_page(i)) : -1;
}

void SelectTab(int t)
{
    if (!s_host || !s_tools[t].docked)
        return;
    const int i = s_host->notebook.page_num(*s_tools[t].content);
    if (i >= 0)
        s_host->notebook.set_current_page(i);
}

void TabMenu(int t, GdkEventButton *event)
{
    s_tab_menu = std::make_unique<Gtk::Menu>();
    auto out = Gtk::manage(new Gtk::MenuItem(_("Move Out of Tool Window"), true));
    out->signal_activate().connect([t] {
        s_tools[t].in_tool_window = false;
        Float(t, true);
    });
    s_tab_menu->append(*out);
    auto close = Gtk::manage(new Gtk::MenuItem(_("Close"), true));
    close->signal_activate().connect([t] { S9xToolWindowsClose(t); });
    s_tab_menu->append(*close);
    s_tab_menu->show_all();
    s_tab_menu->attach_to_widget(*s_host);
    s_tab_menu->popup_at_pointer((GdkEvent *)event);
}

Gtk::Widget *TabLabel(int t)
{
    // An event box, so a right click on the tab reaches its menu.
    auto box = Gtk::manage(new Gtk::EventBox());
    box->set_visible_window(false);
    box->add(*Gtk::manage(new Gtk::Label(TabText(t))));
    box->add_events(Gdk::BUTTON_PRESS_MASK);
    box->signal_button_press_event().connect([t](GdkEventButton *event) {
        if (event->type != GDK_BUTTON_PRESS || event->button != 3)
            return false;
        TabMenu(t, event);
        return true;
    });
    box->show_all();
    return box;
}

// Tabs keep the Tools menu's order.
// The tabs' order: where they were dragged to, else the Tools menu's.
bool TabBefore(int a, int b)
{
    const int ra = s_tools[a].tab_order >= 0 ? s_tools[a].tab_order : a;
    const int rb = s_tools[b].tab_order >= 0 ? s_tools[b].tab_order : b;
    return ra != rb ? ra < rb : a < b;
}

int TabPosition(int t)
{
    int at = 0;   // tabs keep their saved order
    const int n = s_host->notebook.get_n_pages();
    for (int i = 0; i < n; i++)
    {
        const int o = TabTool(s_host->notebook.get_nth_page(i));
        if (o >= 0 && TabBefore(o, t))
            at = i + 1;
    }
    return at;
}

// After a drag: the tabs as they now stand, closed tools keeping their places between them.
void SaveTabOrder()
{
    if (!s_host)
        return;
    std::vector<int> all;
    for (int t = 0; t < TOOL_COUNT; t++)
        if (kTools[t].dockable)
            all.push_back(t);
    std::sort(all.begin(), all.end(), TabBefore);
    std::vector<int> shown;
    const int n = s_host->notebook.get_n_pages();
    for (int i = 0; i < n; i++)
    {
        const int t = TabTool(s_host->notebook.get_nth_page(i));
        if (t >= 0)
            shown.push_back(t);
    }
    size_t next = 0;
    for (int &t : all)
        if (s_tools[t].docked && next < shown.size())
            t = shown[next++];
    for (size_t i = 0; i < all.size(); i++)
        s_tools[all[i]].tab_order = (int)i;
}

void DestroyHost()
{
    if (!s_host)
        return;
    // Not from inside its own handlers: the main loop finishes with it first.
    ToolHost *host = s_host.release();
    host->hide();
    Glib::signal_idle().connect_once([host] { delete host; });
}

// The Tool Window goes once its last tab has left.
void HostMaybeEmpty()
{
    if (s_closing_host || !s_host || s_host->notebook.get_n_pages() > 0)
        return;
    Glib::signal_idle().connect_once([] {
        if (s_host && s_host->notebook.get_n_pages() == 0)
            DestroyHost();
    });
}

// Back into its own (hidden) window.
bool Undock(int t)
{
    ToolState &s = s_tools[t];
    Gtk::Window *w = ToolWindowOf(t);
    if (!s.docked || !w || !s.content || !s_host)
        return false;
    for (GtkAccelGroup *group : s.accels)
        gtk_window_remove_accel_group(s_host->gobj(), group);
    s.accels.clear();
    Gtk::Widget *content = s.content;
    g_object_ref(content->gobj());
    s_host->notebook.remove_page(*content);
    w->add(*content);
    g_object_unref(content->gobj());
    s.docked = false;
    s.content = nullptr;
    ApplyOwner(w);
    HostMaybeEmpty();
    return true;
}

void CloseTool(int t)
{
    Undock(t);
    if (kTools[t].close)
        kTools[t].close();
}

void CloseHost()
{
    if (!s_host)
        return;
    s_host_tab = SelectedTool();
    s_closing_host = true;
    for (int t = 0; t < TOOL_COUNT; t++)
        if (s_tools[t].docked)
            CloseTool(t);
    s_closing_host = false;
    DestroyHost();
}

ToolHost::ToolHost()
{
    set_title(_("Tool Window"));
    notebook.set_scrollable(true);
    notebook.signal_switch_page().connect([](Gtk::Widget *page, guint) {
        const int t = TabTool(page);
        if (t >= 0)
            s_host_tab = t;
    });
    // A tab dragged to a new place: kept for next time.
    notebook.signal_page_reordered().connect([](Gtk::Widget *, guint) {
        if (!s_closing_host)
            SaveTabOrder();
    });
    add(notebook);
    notebook.show();
}

bool ToolHost::on_delete_event(GdkEventAny *)
{
    CloseHost();
    return true;
}

bool ToolHost::on_key_press_event(GdkEventKey *event)
{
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
    if (get_visible())
    {
        get_position(s_host_x, s_host_y);
        get_size(s_host_width, s_host_height);
    }
    return Gtk::Window::on_configure_event(event);
}

// True when it was just made: placed by the first tool it takes.
bool EnsureHost()
{
    if (s_host)
        return false;
    s_host = std::make_unique<ToolHost>();
    ApplyOwner(s_host.get());
    return true;
}

// Saved, else sized for the tool it opened with.
void PlaceHost(Gtk::Window *tool)
{
    if (s_host_width > 0 && s_host_height > 0)
        s_host->resize(s_host_width, s_host_height);
    else
    {
        int w = 0, h = 0;
        tool->get_default_size(w, h);
        if (w > 0 && h > 0)
            s_host->resize(w, h + 32);   // + the tab strip
    }
    if (s_host_x != INT_MIN && s_host_y != INT_MIN)
        s_host->move(s_host_x, s_host_y);
    else
        DefaultPlace(s_host.get(), 0);
}

void Dock(int t, bool activate)
{
    ToolState &s = s_tools[t];
    Gtk::Window *w = ToolWindowOf(t);
    if (!w)
        return;
    const bool fresh = EnsureHost();
    if (!s.docked)
    {
        Gtk::Widget *content = w->get_child();
        if (!content)
            return;
        // A tool that keeps its own place gets it back when it floats out.
        if (kTools[t].keeps_place && w->get_visible())
        {
            w->get_position(s.x, s.y);
            w->get_size(s.width, s.height);
        }
        w->hide();
        g_object_ref(content->gobj());
        w->remove();
        s_host->notebook.insert_page(*content, *TabLabel(t), TabPosition(t));
        s_host->notebook.set_tab_reorderable(*content, true);   // dragged left and right
        g_object_unref(content->gobj());
        content->show();
        s.content = content;
        s.docked = true;
        // Its menu shortcuts live on its own window: lend them to the Tool Window.
        // They only fire while its tab is in front (a hidden tab's menu is unmapped).
        for (GSList *l = gtk_accel_groups_from_object(G_OBJECT(w->gobj())); l; l = l->next)
            s.accels.push_back(GTK_ACCEL_GROUP(l->data));
        for (GtkAccelGroup *group : s.accels)
            gtk_window_add_accel_group(s_host->gobj(), group);
        if (fresh)
            PlaceHost(w);
    }
    // Opened quietly with the rest, it leaves the tab in front as it is.
    if (activate || s_host->notebook.get_n_pages() == 1)
        SelectTab(t);
    BringUp(s_host.get(), activate);
}

void Float(int t, bool activate)
{
    if (!Undock(t))
        return;
    Gtk::Window *w = ToolWindowOf(t);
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

bool GroupReady()
{
    for (int t = 0; t < TOOL_COUNT; t++)
        if (InToolWindow(t) && OpensQuietly(t))
            return true;
    return false;
}

// Every tool that goes in the Tool Window and can show something now.
void OpenToolWindow()
{
    const int keep = s_host_tab;
    for (int t = 0; t < TOOL_COUNT; t++)
        if (InToolWindow(t) && OpensQuietly(t))
            OpenOne(t, false);
    if (!s_host)
        return;
    if (keep >= 0 && keep < TOOL_COUNT && s_tools[keep].docked)
        SelectTab(keep);
    BringUp(s_host.get(), true);
}

void OpenPending()
{
    const int keep = s_host_tab;
    bool opened = false;
    for (int t = 0; t < TOOL_COUNT; t++)
    {
        if (!s_tools[t].pending || !Available(t))
            continue;
        s_tools[t].pending = false;
        if (OpensQuietly(t))
            ShowTool(t, false);
        opened = true;
    }
    if (opened && keep >= 0 && keep < TOOL_COUNT && s_tools[keep].docked)
        SelectTab(keep);
}

// ------------------------------------------------------------ menu

void UpdateMenu()
{
    for (int t = 0; t < TOOL_COUNT; t++)
    {
        s_menu_items[t]->set_sensitive(Available(t));
        if (s_extra_items[t])
            s_extra_items[t]->set_sensitive(!kTools[t].extra_enabled || kTools[t].extra_enabled());
        if (s_tab_items[t])
            s_tab_items[t]->set_active(s_tools[t].in_tool_window);
    }
    s_window_item->set_sensitive(GroupReady() || s_host);
    s_window_item->set_active(s_host != nullptr);
    s_keep_above_item->set_active(s_keep_above);
    s_reopen_item->set_active(s_reopen);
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
    else if (slot == TOOL_COUNT && (GroupReady() || s_host))
        OpenToolWindow();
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
            s_extra_items[t] = Gtk::manage(new Gtk::MenuItem(_(d.extra_text), true));
            s_extra_items[t]->signal_activate().connect([t] { kTools[t].extra(); });
            menu->append(*s_extra_items[t]);
        }
    }
    separator();

    // Checked while it is open; opening it again brings it forward.
    s_window_item = Gtk::manage(new Gtk::CheckMenuItem(_("Tool _Window"), true));
    s_window_item->signal_activate().connect([] {
        OpenToolWindow();
        s_window_item->set_active(s_host != nullptr);
    });
    menu->append(*s_window_item);

    auto tabs_menu = Gtk::manage(new Gtk::Menu());
    for (int t = 0; t < TOOL_COUNT; t++)
    {
        if (!kTools[t].dockable)
            continue;
        s_tab_items[t] = Gtk::manage(new Gtk::CheckMenuItem(_(kTools[t].menu_text), true));
        s_tab_items[t]->signal_toggled().connect([t] {
            ToolState &s = s_tools[t];
            if (s.in_tool_window == s_tab_items[t]->get_active())
                return; // UpdateMenu setting the check
            s.in_tool_window = s_tab_items[t]->get_active();
            // Without activating anything: the menu stays open for the next one.
            if (ToolWindowOf(t) && IsOpen(t))
            {
                if (s.in_tool_window)
                    Dock(t, false);
                else
                    Float(t, false);
            }
        });
        // A click flips it in place instead of closing the menu (Space already does).
        s_tab_items[t]->signal_button_release_event().connect([t](GdkEventButton *event) {
            if (event->button != 1)
                return false;
            s_tab_items[t]->set_active(!s_tab_items[t]->get_active());
            return true;
        }, false);
        tabs_menu->append(*s_tab_items[t]);
    }
    auto tabs_item = Gtk::manage(new Gtk::MenuItem(_("Tool Window Ta_bs"), true));
    tabs_item->set_submenu(*tabs_menu);
    menu->append(*tabs_item);
    separator();

    s_keep_above_item = Gtk::manage(new Gtk::CheckMenuItem(_("Tool Window Always _on Top"), true));
    s_keep_above_item->signal_activate().connect([] {
        s_keep_above = s_keep_above_item->get_active();
        S9xToolWindowsUpdateOwners();
    });
    menu->append(*s_keep_above_item);

    s_reopen_item = Gtk::manage(new Gtk::CheckMenuItem(_("Reopen Tool Window at _Game Load"), true));
    s_reopen_item->signal_activate().connect([] { s_reopen = s_reopen_item->get_active(); });
    menu->append(*s_reopen_item);

    menu->signal_show().connect([] { UpdateMenu(); });

    auto item = Gtk::manage(new Gtk::MenuItem(_("_Tools"), true));
    item->set_submenu(*menu);
    item->show_all();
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
    for (int t = 0; t < TOOL_COUNT; t++)
        if (s_tools[t].docked && s_host && ToolWindowOf(t) == tool)
            return s_host.get();
    return tool;
}

bool S9xToolWindowsShowing(Gtk::Window *tool)
{
    Gtk::Widget *content = tool->get_child();
    Gtk::Window *top = tool;
    for (int t = 0; t < TOOL_COUNT; t++)
        if (s_tools[t].docked && s_host && ToolWindowOf(t) == tool)
        {
            content = s_tools[t].content;
            top = s_host.get();
        }
    // A background tab's page and a hidden window are unmapped.
    if (!content || !content->get_mapped())
        return false;
    auto gdk_window = top->get_window();
    return !(gdk_window && (gdk_window->get_state() & Gdk::WINDOW_STATE_ICONIFIED));
}

bool S9xToolWindowsDocked(Gtk::Window *tool)
{
    for (int t = 0; t < TOOL_COUNT; t++)
        if (s_tools[t].docked && s_host && ToolWindowOf(t) == tool)
            return true;
    return false;
}

bool S9xToolWindowsPresent(Gtk::Window *tool)
{
    for (int t = 0; t < TOOL_COUNT; t++)
        if (ToolWindowOf(t) == tool && (s_tools[t].docked || InToolWindow(t)))
        {
            OpenOne(t, true);   // docks it if it isn't yet, its tab in front
            return true;
        }
    return false;
}

void S9xToolWindowsClose(int tool)
{
    if (tool >= 0 && tool < TOOL_COUNT)
        CloseTool(tool);
}

void S9xToolWindowsInit()
{
    for (int t = 0; t < TOOL_COUNT; t++)
        s_tools[t].pending = s_reopen && s_tools[t].open;
    OpenPending();
}

void S9xToolWindowsOnContentChanged()
{
    OpenPending();
}

void S9xToolWindowsShutdown()
{
    for (int t = 0; t < TOOL_COUNT; t++)
        s_tools[t].open = IsOpen(t) || s_tools[t].pending;
    CloseHost();   // takes Lua out of it too
    // The Lua window is the Lua code's to close (S9xLuaWindowShutdown).
    for (int t = 0; t < TOOL_COUNT; t++)
        if (kTools[t].close && !kTools[t].keeps_place && IsOpen(t))
            kTools[t].close();
}

void S9xToolWindowsUpdateOwners()
{
    for (int t = 0; t < TOOL_COUNT; t++)
        if (Gtk::Window *w = ToolWindowOf(t))
            if (!s_tools[t].docked)
                ApplyOwner(w);
    if (s_host)
        ApplyOwner(s_host.get());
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
        add_bool(key + "Open", s.open, "Open when the emulator last closed (reopens with Tools > Reopen Tool Window at Game Load)");
        if (d.dockable)
        {
            add_bool(key + "InToolWindow", s.in_tool_window, "Opens as a tab of the Tool Window");
            add_int(key + "TabOrder", s.tab_order, "Its place among the Tool Window's tabs, set by dragging them (-1 = the Tools menu's)");
        }
    }
    add_int("ToolWindowX", s_host_x, "Saved left position in screen pixels (-2147483648 = place it automatically)");
    add_int("ToolWindowY", s_host_y, "Saved top position in screen pixels (-2147483648 = place it automatically)");
    add_int("ToolWindowWidth", s_host_width, "Saved width (0 = fit the first tab)");
    add_int("ToolWindowHeight", s_host_height, "Saved height (0 = fit the first tab)");
    add_int("ToolWindowTab", s_host_tab, "The tab in front, by its place in the Tools menu");
    add_bool("KeepAboveGame", s_keep_above, "true to keep tool windows above the game window (Tools > Tool Window Always on Top)");
    add_bool("ReopenAtLaunch", s_reopen, "true to reopen the tools that were open when the emulator closed (Tools > Reopen Tool Window at Game Load)");
    return items;
}
