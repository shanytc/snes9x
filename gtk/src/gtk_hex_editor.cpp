/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

// Tools > Hex Editor: a byte grid over the memory domains of memdomains.h, with
// editing, search, go to and frozen bytes, as Mesen's memory viewer offers.

#include "gtk_hex_editor.h"
#include "gtk_tool_windows.h"
#include "gtk_cheat_search.h"
#include "gtk_config.h"
#include "gtk_s9x.h"
#include "memdomains.h"
#include "lua/lua_engine.h"
#ifdef RETROACHIEVEMENTS_SUPPORT
#include "retroachievements.h"
#endif

#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{

class Snes9xHexEditor;

// The byte grid: it draws the rows in view and hands input to the editor.
class HexArea : public Gtk::DrawingArea
{
  public:
    explicit HexArea(Snes9xHexEditor &editor) : editor(editor) {}

  protected:
    bool on_draw(const Cairo::RefPtr<Cairo::Context> &cr) override;
    bool on_button_press_event(GdkEventButton *event) override;
    bool on_motion_notify_event(GdkEventMotion *event) override;
    bool on_scroll_event(GdkEventScroll *event) override;
    bool on_key_press_event(GdkEventKey *event) override;

  private:
    Snes9xHexEditor &editor;
};

class Snes9xHexEditor : public Gtk::Window
{
  public:
    Snes9xHexEditor();
    ~Snes9xHexEditor() override;

    void shutdown();
    void content_changed();

    // HexArea's side.
    void draw(const Cairo::RefPtr<Cairo::Context> &cr);
    void press(GdkEventButton *event);
    void drag(GdkEventMotion *event);
    void scroll_by(double rows);
    bool key(GdkEventKey *event);

  private:
    struct Choice
    {
        int system, domain;
    };

    const S9xMemDomain *current() const;
    uint32_t size() const;
    uint8_t value(uint32_t offset) const;
    bool read_only() const;
    void write(uint32_t offset, uint8_t byte);

    std::string list_signature() const;
    void rebuild_memory_list();
    void select_memory(int index);
    void take_snapshot();
    void set_auto_update(bool on);
    void refresh();
    bool tick();

    int columns() const;
    int address_digits() const;
    int hex_x() const;
    int chars_x() const;
    int rows_y() const;
    int visible_rows() const;
    int64_t total_rows() const;
    int64_t first_row() const;
    void measure();
    void update_scroll();
    void ensure_visible();
    bool hit(double x, double y, uint32_t &offset, bool &text) const;
    void move_to(int64_t offset, bool extend);
    uint32_t selection_low() const { return std::min(anchor, cursor); }
    uint32_t selection_high() const { return std::max(anchor, cursor); }

    void go_to();
    void find(bool forward);
    void freeze_selection(bool freeze);
    void copy_selection();
    void add_cheat();
    void add_watch();
    void popup_menu(GdkEventButton *event);
    bool query_tooltip(int x, int y, const Glib::RefPtr<Gtk::Tooltip> &tooltip);
    void update_status();

    Gtk::Box outer, top_row, find_row, option_row, grid_row;
    Gtk::ComboBoxText memory_combo, find_mode, columns_combo;
    Gtk::Entry goto_entry, find_entry;
    Gtk::CheckButton auto_update_check, chars_check, density_check, tooltips_check;
    Gtk::Button refresh_button, next_button, previous_button;
    HexArea area;
    Glib::RefPtr<Gtk::Adjustment> adjustment;
    Gtk::Scrollbar scrollbar;
    Gtk::Label status;
    Gtk::Menu menu;
    Gtk::MenuItem freeze_item, unfreeze_item, unfreeze_all_item, copy_item, goto_item, add_cheat_item, add_watch_item;
    Gtk::SeparatorMenuItem menu_separator, cheat_separator;
    // What the menu's Add Cheat / Add Watch act on: 1-4 selected bytes from cheat_from.
    uint32_t cheat_from = 0, cheat_address = 0;
    int cheat_bytes = 0, watch_flat = -1;

    std::vector<Choice> choices;
    std::string signature;
    int system = -1, domain = -1;
    bool syncing = false;

    // Auto update off: every listed domain as it was then, until Refresh.
    bool auto_update = true;
    std::map<std::pair<int, int>, std::vector<uint8_t>> snapshot;

    uint32_t cursor = 0, anchor = 0;
    bool text_side = false;
    int pending = -1;            // a typed high nibble, waiting for the low one
    std::string message;         // the last search's outcome

    Pango::FontDescription font;
    int char_w = 8, char_h = 16, line_h = 20;
    sigc::connection tick_connection;
};

const int kMargin = 4;

int HexDigit(guint32 c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

std::string Format(const char *format, ...) __attribute__((format(printf, 1, 2)));
std::string Format(const char *format, ...)
{
    char buffer[256];
    va_list args;
    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    return buffer;
}

/* ---- HexArea --------------------------------------------------------------- */

bool HexArea::on_draw(const Cairo::RefPtr<Cairo::Context> &cr)
{
    editor.draw(cr);
    return true;
}

bool HexArea::on_button_press_event(GdkEventButton *event)
{
    editor.press(event);
    return true;
}

bool HexArea::on_motion_notify_event(GdkEventMotion *event)
{
    editor.drag(event);
    return false;
}

bool HexArea::on_scroll_event(GdkEventScroll *event)
{
    if (event->direction == GDK_SCROLL_UP)
        editor.scroll_by(-3);
    else if (event->direction == GDK_SCROLL_DOWN)
        editor.scroll_by(3);
    else if (event->direction == GDK_SCROLL_SMOOTH)
        editor.scroll_by(event->delta_y * 3);
    return true;
}

bool HexArea::on_key_press_event(GdkEventKey *event)
{
    return editor.key(event) || Gtk::DrawingArea::on_key_press_event(event);
}

/* ---- Snes9xHexEditor -------------------------------------------------------- */

Snes9xHexEditor::Snes9xHexEditor()
    : outer(Gtk::ORIENTATION_VERTICAL, 6),
      top_row(Gtk::ORIENTATION_HORIZONTAL, 6),
      find_row(Gtk::ORIENTATION_HORIZONTAL, 6),
      option_row(Gtk::ORIENTATION_HORIZONTAL, 6),
      grid_row(Gtk::ORIENTATION_HORIZONTAL, 0),
      auto_update_check(_("Auto update")),
      chars_check(_("Show characters")),
      density_check(_("High-density text")),
      tooltips_check(_("Show tooltips")),
      refresh_button(_("Refresh")),
      next_button(_("Find Next")),
      previous_button(_("Find Previous")),
      area(*this),
      adjustment(Gtk::Adjustment::create(0, 0, 1, 1, 10, 10)),
      scrollbar(adjustment, Gtk::ORIENTATION_VERTICAL),
      freeze_item(_("Freeze")),
      unfreeze_item(_("Unfreeze")),
      unfreeze_all_item(_("Unfreeze All")),
      copy_item(_("Copy")),
      goto_item(_("Go To...")),
      add_cheat_item(_("Add Cheat...")),
      add_watch_item(_("Add Watch")),
      font("Monospace 10")
{
    set_title(_("Hex Editor"));
    set_default_size(640, 560);
    if (Gtk::Window *owner = S9xToolWindowsOwner())
        set_transient_for(*owner);

    outer.set_border_width(6);

    top_row.pack_start(*Gtk::manage(new Gtk::Label(_("Memory:"))), Gtk::PACK_SHRINK);
    top_row.pack_start(memory_combo, Gtk::PACK_SHRINK);
    top_row.pack_start(*Gtk::manage(new Gtk::Label(_("Go to:"))), Gtk::PACK_SHRINK);
    goto_entry.set_width_chars(10);
    top_row.pack_start(goto_entry, Gtk::PACK_SHRINK);
    auto_update_check.set_active(true);
    top_row.pack_start(auto_update_check, Gtk::PACK_SHRINK);
    top_row.pack_start(refresh_button, Gtk::PACK_SHRINK);
    outer.pack_start(top_row, Gtk::PACK_SHRINK);

    find_row.pack_start(*Gtk::manage(new Gtk::Label(_("Find:"))), Gtk::PACK_SHRINK);
    find_row.pack_start(find_entry, Gtk::PACK_EXPAND_WIDGET);
    find_mode.append(_("Hex"));
    find_mode.append(_("Text"));
    find_mode.set_active(0);
    find_row.pack_start(find_mode, Gtk::PACK_SHRINK);
    find_row.pack_start(next_button, Gtk::PACK_SHRINK);
    find_row.pack_start(previous_button, Gtk::PACK_SHRINK);
    outer.pack_start(find_row, Gtk::PACK_SHRINK);

    option_row.pack_start(*Gtk::manage(new Gtk::Label(_("Columns:"))), Gtk::PACK_SHRINK);
    for (const char *count : { "8", "16", "32" })
        columns_combo.append(count);
    const int saved = gui_config->hex_editor_columns;
    columns_combo.set_active(saved == 8 ? 0 : saved == 32 ? 2 : 1);
    option_row.pack_start(columns_combo, Gtk::PACK_SHRINK);
    chars_check.set_active(gui_config->hex_editor_show_characters);
    option_row.pack_start(chars_check, Gtk::PACK_SHRINK);
    density_check.set_active(gui_config->hex_editor_high_density);
    option_row.pack_start(density_check, Gtk::PACK_SHRINK);
    tooltips_check.set_active(gui_config->hex_editor_show_tooltips);
    option_row.pack_start(tooltips_check, Gtk::PACK_SHRINK);
    outer.pack_start(option_row, Gtk::PACK_SHRINK);

    area.set_can_focus(true);
    area.add_events(Gdk::BUTTON_PRESS_MASK | Gdk::POINTER_MOTION_MASK | Gdk::SCROLL_MASK |
                    Gdk::SMOOTH_SCROLL_MASK | Gdk::KEY_PRESS_MASK);
    area.set_has_tooltip(tooltips_check.get_active());
    grid_row.pack_start(area, Gtk::PACK_EXPAND_WIDGET);
    grid_row.pack_start(scrollbar, Gtk::PACK_SHRINK);
    outer.pack_start(grid_row, Gtk::PACK_EXPAND_WIDGET);

    status.set_xalign(0.0f);
    status.set_ellipsize(Pango::ELLIPSIZE_END);
    outer.pack_start(status, Gtk::PACK_SHRINK);

    menu.append(freeze_item);
    menu.append(unfreeze_item);
    menu.append(unfreeze_all_item);
    menu.append(menu_separator);
    menu.append(copy_item);
    menu.append(goto_item);
    menu.append(cheat_separator);
    menu.append(add_cheat_item);
    menu.append(add_watch_item);
    menu.attach_to_widget(area);
    menu.show_all();

    memory_combo.signal_changed().connect([this] {
        if (!syncing)
            select_memory(memory_combo.get_active_row_number());
    });
    goto_entry.signal_activate().connect([this] { go_to(); });
    auto_update_check.signal_toggled().connect([this] { set_auto_update(auto_update_check.get_active()); });
    refresh_button.signal_clicked().connect([this] { refresh(); });
    find_entry.signal_activate().connect([this] { find(true); });
    next_button.signal_clicked().connect([this] { find(true); });
    previous_button.signal_clicked().connect([this] { find(false); });
    columns_combo.signal_changed().connect([this] {
        gui_config->hex_editor_columns = columns();
        measure();
        update_scroll();
        ensure_visible();
        area.queue_draw();
    });
    chars_check.signal_toggled().connect([this] {
        gui_config->hex_editor_show_characters = chars_check.get_active();
        if (!chars_check.get_active())
            text_side = false;
        measure();
        area.queue_draw();
    });
    density_check.signal_toggled().connect([this] {
        gui_config->hex_editor_high_density = density_check.get_active();
        measure();
        update_scroll();
        area.queue_draw();
    });
    tooltips_check.signal_toggled().connect([this] {
        gui_config->hex_editor_show_tooltips = tooltips_check.get_active();
        area.set_has_tooltip(tooltips_check.get_active());
    });
    adjustment->signal_value_changed().connect([this] { area.queue_draw(); });
    area.signal_size_allocate().connect([this](Gtk::Allocation &) { update_scroll(); });
    area.signal_query_tooltip().connect(
        [this](int x, int y, bool, const Glib::RefPtr<Gtk::Tooltip> &tooltip) {
            return query_tooltip(x, y, tooltip);
        });

    freeze_item.signal_activate().connect([this] { freeze_selection(true); });
    unfreeze_item.signal_activate().connect([this] { freeze_selection(false); });
    unfreeze_all_item.signal_activate().connect([this] {
        S9xMemClearFreezes();
        area.queue_draw();
    });
    copy_item.signal_activate().connect([this] { copy_selection(); });
    goto_item.signal_activate().connect([this] { goto_entry.grab_focus(); });
    add_cheat_item.signal_activate().connect([this] { add_cheat(); });
    add_watch_item.signal_activate().connect([this] { add_watch(); });

    // The editor's own keys from anywhere in it: find, go to.
    outer.signal_key_press_event().connect([this](GdkEventKey *event) -> bool {
        const bool ctrl = event->state & GDK_CONTROL_MASK;
        if (event->keyval == GDK_KEY_F3)
        {
            find(!(event->state & GDK_SHIFT_MASK));
            return true;
        }
        if (ctrl && (event->keyval == GDK_KEY_f || event->keyval == GDK_KEY_F))
        {
            find_entry.grab_focus();
            return true;
        }
        if (ctrl && (event->keyval == GDK_KEY_g || event->keyval == GDK_KEY_G))
        {
            goto_entry.grab_focus();
            return true;
        }
        return false;
    });

    signal_delete_event().connect([this](GdkEventAny *) -> bool {
        S9xToolWindowsCloseWindow(this);
        return true;
    });

    S9xToolTip(memory_combo, _("Which memory to show: the running game's RAM, ROM, video memory and more."));
    S9xToolTip(goto_entry, _("An address in hex; Enter jumps to it. Ctrl+G comes here."));
    S9xToolTip(auto_update_check, _("Show the values as the game changes them. Off: they stay as they are until Refresh."));
    S9xToolTip(refresh_button, _("Read the memory again now."));
    S9xToolTip(find_entry, _("Bytes in hex (A9 00 8D) or text to find. Enter or F3 finds the next, Shift+F3 the previous. Ctrl+F comes here."));
    S9xToolTip(find_mode, _("Find hex bytes or text."));
    S9xToolTip(next_button, _("Find the next match."));
    S9xToolTip(previous_button, _("Find the previous match."));
    S9xToolTip(columns_combo, _("Bytes per row."));
    S9xToolTip(chars_check, _("Show each row's bytes as characters too."));
    S9xToolTip(density_check, _("Tighter rows: more of them on screen."));
    S9xToolTip(tooltips_check, _("Show the address and value of the byte under the mouse."));

    add(outer);
    measure();
    rebuild_memory_list();
    outer.show_all();   // the window itself is shown by gtk_tool_windows.cpp

    tick_connection = Glib::signal_timeout().connect(sigc::mem_fun(*this, &Snes9xHexEditor::tick), 1000 / 60);
}

Snes9xHexEditor::~Snes9xHexEditor()
{
    shutdown();
}

void Snes9xHexEditor::shutdown()
{
    tick_connection.disconnect();
}

const S9xMemDomain *Snes9xHexEditor::current() const
{
    if (system < 0)
        return nullptr;
    int count = 0;
    const S9xMemDomain *domains = S9xMemDomains(system, &count);
    return domain >= 0 && domain < count ? &domains[domain] : nullptr;
}

uint32_t Snes9xHexEditor::size() const
{
    if (!auto_update)
    {
        auto it = snapshot.find({ system, domain });
        return it == snapshot.end() ? 0 : (uint32_t)it->second.size();
    }
    const S9xMemDomain *d = current();
    return d && S9xMemSystemActive(system) ? d->size() : 0;
}

uint8_t Snes9xHexEditor::value(uint32_t offset) const
{
    if (!auto_update)
    {
        auto it = snapshot.find({ system, domain });
        return it != snapshot.end() && offset < it->second.size() ? it->second[offset] : 0;
    }
    const S9xMemDomain *d = current();
    return d && offset < size() ? d->read(offset) : 0;
}

bool Snes9xHexEditor::read_only() const
{
    const S9xMemDomain *d = current();
    return !d || !d->write;
}

void Snes9xHexEditor::write(uint32_t offset, uint8_t byte)
{
    const S9xMemDomain *d = current();
    if (!d || !d->write || offset >= size())
        return;
    d->write(offset, byte);
    if (S9xMemIsFrozen(system, domain, offset))
        S9xMemFreeze(system, domain, offset, byte);   // frozen at the new value
    // Frozen view: your own edit shows, nothing else does.
    auto it = snapshot.find({ system, domain });
    if (it != snapshot.end() && offset < it->second.size())
        it->second[offset] = byte;
}

// Which domains there are now: the list is rebuilt when this changes.
std::string Snes9xHexEditor::list_signature() const
{
    std::string s;
    for (int sys = 0; sys < S9X_MEM_SYSTEMS; sys++)
    {
        if (!S9xMemSystemActive(sys))
            continue;
        int count = 0;
        const S9xMemDomain *domains = S9xMemDomains(sys, &count);
        for (int i = 0; i < count; i++)
            s += domains[i].size() ? 'x' : '-';
        s += '/';
    }
    return s;
}

void Snes9xHexEditor::rebuild_memory_list()
{
    syncing = true;
    memory_combo.remove_all();
    choices.clear();
    int keep = -1;
    for (int sys = 0; sys < S9X_MEM_SYSTEMS; sys++)
    {
        if (!S9xMemSystemActive(sys))
            continue;
        int count = 0;
        const S9xMemDomain *domains = S9xMemDomains(sys, &count);
        for (int i = 0; i < count; i++)
        {
            if (!domains[i].size())
                continue;
            if (sys == system && i == domain)
                keep = (int)choices.size();
            choices.push_back({ sys, i });
            memory_combo.append(std::string(sys == S9X_MEM_GB ? "GB" : "SNES") + " - " + _(domains[i].title));
        }
    }
    signature = list_signature();
    syncing = false;
    select_memory(keep >= 0 ? keep : (choices.empty() ? -1 : 0));
}

void Snes9xHexEditor::select_memory(int index)
{
    syncing = true;
    memory_combo.set_active(index);
    syncing = false;
    const int old_system = system, old_domain = domain;
    if (index >= 0 && index < (int)choices.size())
    {
        system = choices[index].system;
        domain = choices[index].domain;
    }
    else
        system = domain = -1;
    if (system != old_system || domain != old_domain)
    {
        cursor = anchor = 0;
        pending = -1;
        message.clear();
        adjustment->set_value(0);
    }
    measure();
    update_scroll();
    area.queue_draw();
    update_status();
}

void Snes9xHexEditor::take_snapshot()
{
    snapshot.clear();
    for (const Choice &c : choices)
    {
        int count = 0;
        const S9xMemDomain &d = S9xMemDomains(c.system, &count)[c.domain];
        std::vector<uint8_t> bytes(d.size());
        for (uint32_t i = 0; i < bytes.size(); i++)
            bytes[i] = d.read(i);
        snapshot[{ c.system, c.domain }] = std::move(bytes);
    }
}

void Snes9xHexEditor::set_auto_update(bool on)
{
    // Off, the view holds still until Refresh: searches and copies use that view too.
    auto_update = on;
    snapshot.clear();
    refresh();
}

// The tick, the Refresh button: the current frame's memory (a new still view when off).
void Snes9xHexEditor::refresh()
{
    if (list_signature() != signature)
        rebuild_memory_list();
    if (!auto_update)
        take_snapshot();
    update_scroll();
    area.queue_draw();
    update_status();
}

bool Snes9xHexEditor::tick()
{
    // Not while frozen, a background tab or minimized; the next tick on screen catches up.
    if (!auto_update || S9xLuaDebugStoppedScript() || !S9xToolWindowsShowing(this))
        return true;
    refresh();
    return true;
}

void Snes9xHexEditor::content_changed()
{
    if (auto_update)
        rebuild_memory_list();
}

/* ---- Geometry --------------------------------------------------------------- */

int Snes9xHexEditor::columns() const
{
    const int index = columns_combo.get_active_row_number();
    return index == 0 ? 8 : index == 2 ? 32 : 16;
}

int Snes9xHexEditor::address_digits() const
{
    const uint32_t s = size();
    int digits = 4;
    while (s > 1 && digits < 8 && ((s - 1) >> (digits * 4)))
        digits++;
    return digits;
}

int Snes9xHexEditor::hex_x() const
{
    return kMargin + (address_digits() + 2) * char_w;
}

int Snes9xHexEditor::chars_x() const
{
    return hex_x() + (columns() * 3 + 1) * char_w;
}

int Snes9xHexEditor::rows_y() const
{
    return kMargin + line_h + 2;   // under the column header
}

int Snes9xHexEditor::visible_rows() const
{
    return std::max(1, (area.get_allocated_height() - rows_y()) / line_h);
}

int64_t Snes9xHexEditor::total_rows() const
{
    return ((int64_t)size() + columns() - 1) / columns();
}

int64_t Snes9xHexEditor::first_row() const
{
    return (int64_t)adjustment->get_value();
}

void Snes9xHexEditor::measure()
{
    auto layout = area.create_pango_layout("0");
    layout->set_font_description(font);
    int w = 0, h = 0;
    layout->get_pixel_size(w, h);
    char_w = std::max(1, w);
    char_h = std::max(1, h);
    line_h = char_h + (density_check.get_active() ? 0 : 4);
    const int width = chars_check.get_active() ? chars_x() + columns() * char_w : hex_x() + columns() * 3 * char_w;
    area.set_size_request(width + kMargin, rows_y() + 4 * line_h);
}

void Snes9xHexEditor::update_scroll()
{
    const uint32_t s = size();
    if (!s)
        cursor = anchor = 0;
    else
    {
        cursor = std::min(cursor, s - 1);
        anchor = std::min(anchor, s - 1);
    }
    const double rows = (double)total_rows(), page = visible_rows();
    const double top = std::max(0.0, std::min(adjustment->get_value(), rows - page));
    adjustment->configure(top, 0, std::max(rows, 1.0), 1, page, page);
}

void Snes9xHexEditor::ensure_visible()
{
    const int64_t row = cursor / columns(), first = first_row(), shown = visible_rows();
    if (row < first)
        adjustment->set_value((double)row);
    else if (row >= first + shown)
        adjustment->set_value((double)(row - shown + 1));
}

bool Snes9xHexEditor::hit(double x, double y, uint32_t &offset, bool &text) const
{
    if (y < rows_y())
        return false;
    const int64_t row = first_row() + (int64_t)((y - rows_y()) / line_h);
    int column;
    if (x >= hex_x() - char_w / 2 && x < hex_x() + columns() * 3 * char_w - char_w / 2)
    {
        column = (int)((x - hex_x() + char_w / 2) / (3 * char_w));
        text = false;
    }
    else if (chars_check.get_active() && x >= chars_x() && x < chars_x() + columns() * char_w)
    {
        column = (int)((x - chars_x()) / char_w);
        text = true;
    }
    else
        return false;
    const int64_t at = row * columns() + std::clamp(column, 0, columns() - 1);
    if (at < 0 || at >= (int64_t)size())
        return false;
    offset = (uint32_t)at;
    return true;
}

void Snes9xHexEditor::move_to(int64_t offset, bool extend)
{
    const uint32_t s = size();
    if (!s)
        return;
    cursor = (uint32_t)std::clamp<int64_t>(offset, 0, (int64_t)s - 1);
    if (!extend)
        anchor = cursor;
    pending = -1;
    message.clear();
    ensure_visible();
    area.queue_draw();
    update_status();
}

void Snes9xHexEditor::scroll_by(double rows)
{
    const double top = std::max(0.0, (double)total_rows() - visible_rows());
    adjustment->set_value(std::clamp(adjustment->get_value() + rows, 0.0, top));
}

/* ---- Drawing ---------------------------------------------------------------- */

void Snes9xHexEditor::draw(const Cairo::RefPtr<Cairo::Context> &cr)
{
    auto style = area.get_style_context();
    Gdk::RGBA base, selected;
    const Gdk::RGBA text = style->get_color(Gtk::STATE_FLAG_NORMAL);
    if (!style->lookup_color("theme_base_color", base))
        base.set("white");
    if (!style->lookup_color("theme_selected_bg_color", selected))
        selected.set("#3584e4");

    cr->set_source_rgb(base.get_red(), base.get_green(), base.get_blue());
    cr->paint();

    auto put = [&](int x, int y, const std::string &s, double alpha) {
        auto layout = area.create_pango_layout(s);
        layout->set_font_description(font);
        cr->set_source_rgba(text.get_red(), text.get_green(), text.get_blue(), alpha);
        cr->move_to(x, y + (line_h - char_h) / 2);
        layout->show_in_cairo_context(cr);
    };
    auto fill = [&](double x, double y, double w, double h, double r, double g, double b, double a) {
        cr->set_source_rgba(r, g, b, a);
        cr->rectangle(x, y, w, h);
        cr->fill();
    };

    const int cols = columns(), digits = address_digits(), hx = hex_x(), cx = chars_x();
    const bool chars = chars_check.get_active();
    const uint32_t s = size();

    std::string header;
    for (int i = 0; i < cols; i++)
        header += Format("%02X ", (unsigned)i);
    put(hx, kMargin, header, 0.6);
    if (!s)
        return;

    const bool any_frozen = S9xMemFrozenCount() > 0;
    const uint32_t low = selection_low(), high = selection_high();
    const int64_t first = first_row(), shown = visible_rows() + 1;
    for (int64_t r = 0; r < shown && first + r < total_rows(); r++)
    {
        const int y = rows_y() + (int)r * line_h;
        const uint32_t start = (uint32_t)((first + r) * cols);
        put(kMargin, y, Format("%0*X", digits, (unsigned)start), 0.6);

        std::string bytes, letters;
        for (int i = 0; i < cols; i++)
        {
            const uint32_t at = start + i;
            if (at >= s)
                break;
            const uint8_t v = value(at);
            const double bx = hx + i * 3 * char_w - char_w / 2.0, lx = cx + i * char_w;
            if (any_frozen && S9xMemIsFrozen(system, domain, at))
            {
                fill(bx, y, 3 * char_w, line_h, 0.85, 0.2, 0.85, 0.45);
                if (chars)
                    fill(lx, y, char_w, line_h, 0.85, 0.2, 0.85, 0.45);
            }
            if (at >= low && at <= high && (high > low || at == cursor))
            {
                // The cursor's own side is the strong one.
                const double hex_alpha = at == cursor && !text_side ? 0.75 : 0.35;
                const double chr_alpha = at == cursor && text_side ? 0.75 : 0.35;
                fill(bx, y, 3 * char_w, line_h, selected.get_red(), selected.get_green(), selected.get_blue(), hex_alpha);
                if (chars)
                    fill(lx, y, char_w, line_h, selected.get_red(), selected.get_green(), selected.get_blue(), chr_alpha);
            }
            if (at == cursor && pending >= 0)
                bytes += Format("%X_ ", (unsigned)pending);
            else
                bytes += Format("%02X ", (unsigned)v);
            letters += v >= 0x20 && v < 0x7f ? (char)v : '.';
        }
        put(hx, y, bytes, 1.0);
        if (chars)
            put(cx, y, letters, 1.0);
    }
}

/* ---- Input ------------------------------------------------------------------ */

void Snes9xHexEditor::press(GdkEventButton *event)
{
    area.grab_focus();
    if (event->type != GDK_BUTTON_PRESS)
        return;
    uint32_t at = 0;
    bool text = false;
    const bool on_byte = hit(event->x, event->y, at, text);
    if (event->button == 1 && on_byte)
    {
        text_side = text;
        move_to(at, event->state & GDK_SHIFT_MASK);
    }
    else if (event->button == 3)
    {
        if (on_byte && (at < selection_low() || at > selection_high()))
        {
            text_side = text;
            move_to(at, false);
        }
        popup_menu(event);
    }
}

void Snes9xHexEditor::drag(GdkEventMotion *event)
{
    if (!(event->state & GDK_BUTTON1_MASK))
        return;
    uint32_t at = 0;
    bool text = false;
    if (hit(event->x, event->y, at, text))
        move_to(at, true);
}

bool Snes9xHexEditor::key(GdkEventKey *event)
{
    const bool ctrl = event->state & GDK_CONTROL_MASK, shift = event->state & GDK_SHIFT_MASK;
    const int64_t cols = columns(), page = (int64_t)visible_rows() * cols, at = cursor;
    switch (event->keyval)
    {
    case GDK_KEY_Left:      move_to(at - 1, shift); return true;
    case GDK_KEY_Right:     move_to(at + 1, shift); return true;
    case GDK_KEY_Up:        move_to(at - cols, shift); return true;
    case GDK_KEY_Down:      move_to(at + cols, shift); return true;
    case GDK_KEY_Page_Up:   move_to(at - page, shift); return true;
    case GDK_KEY_Page_Down: move_to(at + page, shift); return true;
    case GDK_KEY_Home:      move_to(ctrl ? 0 : at - at % cols, shift); return true;
    case GDK_KEY_End:       move_to(ctrl ? (int64_t)size() - 1 : at - at % cols + cols - 1, shift); return true;
    case GDK_KEY_Tab:
    case GDK_KEY_ISO_Left_Tab:
        if (ctrl)
            return false;   // the Tool Window's tab cycling
        if (chars_check.get_active())
            text_side = !text_side;
        pending = -1;
        area.queue_draw();
        return true;
    case GDK_KEY_Escape:
        if (pending < 0)
            return false;
        pending = -1;
        area.queue_draw();
        return true;
    default:
        break;
    }

    if (ctrl && (event->keyval == GDK_KEY_c || event->keyval == GDK_KEY_C))
    {
        copy_selection();
        return true;
    }
    if (ctrl || (event->state & GDK_MOD1_MASK) || !size())
        return false;

    const guint32 c = gdk_keyval_to_unicode(event->keyval);
    if (!text_side)
    {
        const int digit = HexDigit(c);
        if (digit < 0)
            return false;
        if (read_only())
            return true;   // the status line already says so
        if (pending < 0)
        {
            pending = digit;
            area.queue_draw();
            return true;
        }
        write(cursor, (uint8_t)(pending << 4 | digit));
        move_to((int64_t)cursor + 1, false);
        return true;
    }
    if (c < 0x20 || c >= 0x7f)
        return false;
    if (!read_only())
    {
        write(cursor, (uint8_t)c);
        move_to((int64_t)cursor + 1, false);
    }
    return true;
}

void Snes9xHexEditor::popup_menu(GdkEventButton *event)
{
    const bool has = size() > 0;
    freeze_item.set_sensitive(has && !read_only());
    unfreeze_item.set_sensitive(has);
    unfreeze_all_item.set_sensitive(S9xMemFrozenCount() > 0);
    copy_item.set_sensitive(has);

    // The selected 1-4 bytes as a cheat (Cheat Editor) or a watch (on the game screen).
    const uint32_t lo = selection_low(), hi = selection_high();
    cheat_from = lo;
    cheat_bytes = has && hi - lo < 4 && hi < size() ? (int)(hi - lo + 1) : 0;
    bool hardcore = false;
#ifdef RETROACHIEVEMENTS_SUPPORT
    hardcore = RA_IsHardcoreModeActive();
#endif
    const bool can_cheat = cheat_bytes && !hardcore &&
                           S9xMemCheatAddress(system, current(), lo, cheat_bytes, &cheat_address);
    watch_flat = cheat_bytes ? S9xMemCheatFlat(system, current(), lo, cheat_bytes) : -1;
    add_cheat_item.set_sensitive(can_cheat);
    add_watch_item.set_sensitive(watch_flat >= 0);
    menu.popup_at_pointer((GdkEvent *)event);
}

void Snes9xHexEditor::add_cheat()
{
    if (!cheat_bytes)
        return;
    uint32_t v = 0;   // the bytes as they are now, low byte first
    for (int i = 0; i < cheat_bytes; i++)
        v |= (uint32_t)value(cheat_from + i) << (8 * i);
    S9xCheatSearchAddCheat(*S9xToolWindowsDialogParent(this), cheat_address, cheat_bytes, v);
}

void Snes9xHexEditor::add_watch()
{
    if (watch_flat < 0 || S9xCheatSearchAddWatch(watch_flat, cheat_bytes, 3))   // shown in hex
        return;
    message = _("All 16 watches are in use. Clear Watches in Cheat Search frees them.");
    update_status();
}

bool Snes9xHexEditor::query_tooltip(int x, int y, const Glib::RefPtr<Gtk::Tooltip> &tooltip)
{
    uint32_t at = 0;
    bool text = false;
    if (!tooltips_check.get_active() || !hit(x, y, at, text))
        return false;
    const uint8_t v = value(at);
    std::string tip = Format("%s $%0*X\n%s $%02X (%u)", _("Address:"), address_digits(), (unsigned)at, _("Value:"),
                             (unsigned)v, (unsigned)v);
    if (S9xMemIsFrozen(system, domain, at))
        tip += std::string("\n") + _("Frozen");
    tooltip->set_text(tip);
    return true;
}

/* ---- Commands --------------------------------------------------------------- */

void Snes9xHexEditor::go_to()
{
    std::string text = goto_entry.get_text();
    text.erase(std::remove_if(text.begin(), text.end(), [](char c) { return std::isspace((unsigned char)c) || c == '$'; }),
               text.end());
    if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
        text = text.substr(2);
    char *end = nullptr;
    const unsigned long address = std::strtoul(text.c_str(), &end, 16);
    if (text.empty() || *end || address >= size())
    {
        message = _("Not found.");
        update_status();
        return;
    }
    move_to((int64_t)address, false);
    area.grab_focus();
}

void Snes9xHexEditor::find(bool forward)
{
    const std::string text = find_entry.get_text();
    std::vector<uint8_t> pattern;
    bool valid = true;
    if (find_mode.get_active_row_number() == 1)
        pattern.assign(text.begin(), text.end());
    else
    {
        std::string digits;
        for (char c : text)
            if (!std::isspace((unsigned char)c))
                digits += c;
        valid = digits.size() % 2 == 0;
        for (size_t i = 0; valid && i < digits.size(); i += 2)
        {
            const int high = HexDigit((unsigned char)digits[i]), low = HexDigit((unsigned char)digits[i + 1]);
            valid = high >= 0 && low >= 0;
            pattern.push_back((uint8_t)(high << 4 | low));
        }
    }

    const uint32_t s = size();
    if (!valid || pattern.empty() || pattern.size() > s)
    {
        message = _("Not found.");
        update_status();
        return;
    }
    // From the byte after (or before) the cursor, round the whole domain once.
    const int64_t starts = (int64_t)s - (int64_t)pattern.size() + 1;
    for (int64_t n = 0; n < starts; n++)
    {
        int64_t at = forward ? ((int64_t)cursor + 1 + n) % starts : ((int64_t)cursor - 1 - n) % starts;
        if (at < 0)
            at += starts;
        size_t k = 0;
        while (k < pattern.size() && value((uint32_t)(at + k)) == pattern[k])
            k++;
        if (k == pattern.size())
        {
            cursor = (uint32_t)at;
            anchor = (uint32_t)(at + pattern.size() - 1);
            pending = -1;
            message.clear();
            ensure_visible();
            area.queue_draw();
            update_status();
            return;
        }
    }
    message = _("Not found.");
    update_status();
}

void Snes9xHexEditor::freeze_selection(bool freeze)
{
    if (!size() || (freeze && read_only()))
        return;
    for (uint32_t at = selection_low(); at <= selection_high(); at++)
    {
        if (freeze)
            S9xMemFreeze(system, domain, at, value(at));
        else
            S9xMemUnfreeze(system, domain, at);
    }
    area.queue_draw();
}

void Snes9xHexEditor::copy_selection()
{
    if (!size())
        return;
    std::string text;
    for (uint32_t at = selection_low(); at <= selection_high(); at++)
    {
        if (!text.empty())
            text += ' ';
        text += Format("%02X", (unsigned)value(at));
    }
    Gtk::Clipboard::get()->set_text(text);
}

void Snes9xHexEditor::update_status()
{
    std::string line;
    const uint32_t s = size();
    if (s)
    {
        const uint8_t v = value(cursor);
        line = Format("%s $%0*X  %s $%02X (%u)", _("Location:"), address_digits(), (unsigned)cursor, _("Value:"),
                      (unsigned)v, (unsigned)v);
        if (selection_high() > selection_low())
            line += "  " + Format(_("Selection: %u bytes"), (unsigned)(selection_high() - selection_low() + 1));
        if (read_only())
            line += std::string("  ") + _("Read-only");
    }
    if (!message.empty())
        line += (line.empty() ? "" : "  ") + message;
    status.set_text(line);
}

// Its copies, each on its own memory: one per place the Tool Window Manager gives it.
std::vector<std::unique_ptr<Snes9xHexEditor>> hex_editors;

} // namespace

Gtk::Window *S9xCreateHexEditor()
{
    hex_editors.push_back(std::make_unique<Snes9xHexEditor>());
    return hex_editors.back().get();
}

void S9xCloseHexEditor(Gtk::Window *window)
{
    S9xCloseToolCopy(hex_editors, window);
}

void S9xCloseHexEditors()
{
    S9xCloseToolCopies(hex_editors);
}

void S9xHexEditorContentChanged()
{
    for (auto &editor : hex_editors)
        editor->content_changed();
}
