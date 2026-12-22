/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

// Tools > Cheat Search, ported from win32's dialog (DlgCheatSearch in
// wsnes9x.cpp): narrow the RAM down by comparisons, then make cheats or
// on-screen watches of what is left. The search state outlives the window, as
// win32's statics do.

#include "gtk_cheat_search.h"
#include "gtk_cheat.h"
#include "gtk_tool_windows.h"
#include "gtk_s9x.h"

#include "snes9x.h"
#include "memmap.h"
#include "cheats.h"
#include "fscompat.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <vector>

namespace
{

#define TEST_BIT(a, v) ((a)[(v) >> 5] & (1u << ((v) & 31)))

/* ------------------------------------------------------------ search state */

// The search's settings and results, kept while the window is closed.
S9xCheatDataSize       bytes       = S9X_8_BITS;
int                    val_type    = 1;   // 1 unsigned, 2 signed, 3 hex
int                    use_entered = 0;   // 0 previous value, 1 entered value, 2 entered address
S9xCheatComparisonType comp_type   = S9X_LESS_THAN;

std::vector<int> search_addrs;   // flat addresses still matching, in list order
int              sort_column    = -1;
bool             sort_ascending = true;
std::set<int>    masked_addrs;

// A search ran since the game loaded or Reset: opening the window keeps the list then.
bool        narrowed = false;
std::string search_game;   // the game the search's previous values came from

// Prev. Value: what the last search compared against (RAM, SRAM, IRAM), as the base
// moves on to that search's values. Empty: the base itself.
std::vector<uint8> prev_shown[3];
// Curr. Value follows the game; off, it shows the values of the last search.
bool live_values = true;

void KeepPrevShown()
{
    prev_shown[0].assign(Cheat.CWRAM, Cheat.CWRAM + (Cheat.RAM ? Cheat.ram_size : 0));
    prev_shown[1].assign(Cheat.CSRAM, Cheat.CSRAM + (Cheat.SRAM ? Cheat.sram_size : 0));
    prev_shown[2].assign(Cheat.CIRAM, Cheat.CIRAM + (Cheat.IRAM ? Cheat.iram_size : 0));
}

void ClearPrevShown()
{
    for (auto &v : prev_shown)
        v.clear();
}

// The running game, to notice a load (win32 restarts the search in LoadROM).
std::string GameKey()
{
    char tail[32];
    snprintf(tail, sizeof tail, "|%08X|%d", (unsigned)Memory.ROMCRC32, (int)Cheat.gb_mode);
    return Memory.ROMFilename + tail;
}

void StartSearch()
{
    S9xStartCheatSearch(&Cheat);
    narrowed = false;
    search_game = GameKey();
    ClearPrevShown();
}

std::string FormatAddress(int addr)
{
    char buf[16];
    if (Cheat.gb_mode)
        snprintf(buf, sizeof buf, "%04X", (unsigned)S9xCheatFlatToAddress(addr));
    else if (addr < 0x20000)
        snprintf(buf, sizeof buf, "%06X", addr + 0x7E0000);
    else if (addr < 0x30000)
        snprintf(buf, sizeof buf, "s%05X", addr - 0x20000);
    else
        snprintf(buf, sizeof buf, "i%05X", addr - 0x30000);
    return buf;
}

// win32's ScanAddress: "s" and "i" prefix SRAM and I-RAM, else hex with an optional 0x.
int ScanAddress(const char *str, uint32 &value)
{
    unsigned int v = 0;
    int ret;
    if (tolower((unsigned char)*str) == 's')
    {
        ret = sscanf(str + 1, "%x", &v);
        v += 0x7E0000 + 0x20000;
    }
    else if (tolower((unsigned char)*str) == 'i')
    {
        ret = sscanf(str + 1, "%x", &v);
        v += 0x7E0000 + 0x30000;
    }
    else
    {
        const int plus = (str[0] == '0' && tolower((unsigned char)str[1]) == 'x') ? 2 : 0;
        ret = sscanf(str + plus, "%x", &v);
    }
    value = v;
    return ret;
}

uint32 GetValue(int addr, int byteSz, const uint8 *ram, const uint8 *sram, const uint8 *iram)
{
    uint32 q = 0;
    for (int r = 0; r <= byteSz; r++)
    {
        if (addr < 0x20000)
            q += (uint32)ram[addr + r] << (8 * r);
        else if (addr < 0x30000)
            q += (uint32)sram[(addr - 0x20000) + r] << (8 * r);
        else
            q += (uint32)iram[(addr - 0x30000) + r] << (8 * r);
    }
    return q;
}

bool AddrLive(int addr, int byteSz)
{
    if (addr < 0x20000)
        return Cheat.RAM && addr + byteSz < (int)Cheat.ram_size;
    if (addr < 0x30000)
        return Cheat.SRAM && (addr - 0x20000) + byteSz < (int)Cheat.sram_size;
    return Cheat.IRAM && (addr - 0x30000) + byteSz < (int)Cheat.iram_size;
}

// Curr. Value: the game's, or with live values off the last search's.
uint32 CurrentValue(int addr)
{
    if (!live_values)
        return GetValue(addr, bytes, Cheat.CWRAM, Cheat.CSRAM, Cheat.CIRAM);
    return AddrLive(addr, bytes) ? GetValue(addr, bytes, Cheat.RAM, Cheat.SRAM, Cheat.IRAM) : 0;
}

// Prev. Value: what the last search compared against, else (none kept there) the base.
uint32 PreviousValue(int addr)
{
    const int region = addr < 0x20000 ? 0 : addr < 0x30000 ? 1 : 2;
    const int offset = addr - (region == 0 ? 0 : region == 1 ? 0x20000 : 0x30000);
    if (offset + (int)bytes < (int)prev_shown[region].size())
        return GetValue(addr, bytes, prev_shown[0].data(), prev_shown[1].data(), prev_shown[2].data());
    return GetValue(addr, bytes, Cheat.CWRAM, Cheat.CSRAM, Cheat.CIRAM);
}

void BuildIndex()
{
    const int byteSub = bytes;
    search_addrs.clear();
    auto scan = [byteSub](int base, int size) {
        for (int a = base; a < base + size - byteSub; a++)
            if (TEST_BIT(Cheat.ALL_BITS, a) && masked_addrs.find(a) == masked_addrs.end())
                search_addrs.push_back(a);
    };
    scan(0x00000, (int)Cheat.ram_size);
    scan(0x20000, (int)Cheat.sram_size);
    if (Cheat.gb_mode)
        scan(0x30000, (int)Cheat.iram_size);
}

void SortIndex()
{
    if (sort_column < 0)
        return;
    const int column = sort_column;
    const bool ascending = sort_ascending;
    std::sort(search_addrs.begin(), search_addrs.end(), [column, ascending](int a, int b) {
        uint32 va, vb;
        if (column == 0)
        {
            va = a;
            vb = b;
        }
        else if (column == 1)
        {
            va = CurrentValue(a);
            vb = CurrentValue(b);
        }
        else
        {
            va = PreviousValue(a);
            vb = PreviousValue(b);
        }
        return ascending ? ((int)va < (int)vb) : ((int)va > (int)vb);
    });
}

// A value as the Data Type shows it.
std::string ValueText(uint32 q)
{
    char buf[16];
    if (val_type == 1)
        snprintf(buf, sizeof buf, "%u", q);
    else if (val_type == 3)
    {
        switch (bytes)
        {
            default:
            case S9X_8_BITS:  snprintf(buf, sizeof buf, "%02X", q & 0xFF); break;
            case S9X_16_BITS: snprintf(buf, sizeof buf, "%04X", q & 0xFFFF); break;
            case S9X_24_BITS: snprintf(buf, sizeof buf, "%06X", q & 0xFFFFFF); break;
            case S9X_32_BITS: snprintf(buf, sizeof buf, "%08X", q); break;
        }
    }
    else
    {
        switch (bytes)
        {
            default:
            case S9X_8_BITS:  snprintf(buf, sizeof buf, "%d", q < 0x80 ? (int)(q & 0xFF) : (int)q - 0x100); break;
            case S9X_16_BITS: snprintf(buf, sizeof buf, "%d", q < 0x8000 ? (int)(q & 0xFFFF) : (int)q - 0x10000); break;
            case S9X_24_BITS: snprintf(buf, sizeof buf, "%d", q < 0x800000 ? (int)(q & 0xFFFFFF) : (int)q - 0x1000000); break;
            case S9X_32_BITS: snprintf(buf, sizeof buf, "%d", (int32)q); break;
        }
    }
    return buf;
}

bool TestRange(int type, S9xCheatDataSize size, uint32 value)
{
    if (type != 2)
    {
        if (size == S9X_8_BITS)
            return value < 256;
        if (size == S9X_16_BITS)
            return value < 65536;
        if (size == S9X_24_BITS)
            return value < 16777216;
        return true;   // if it reads in, it's a valid 32-bit unsigned
    }
    if (size == S9X_8_BITS)
        return (int32)value < 128 && (int32)value >= -128;
    if (size == S9X_16_BITS)
        return (int32)value < 32768 && (int32)value >= -32768;
    if (size == S9X_24_BITS)
        return (int32)value < 8388608 && (int32)value >= -8388608;
    return true;
}

int SizeBytes()
{
    return bytes == S9X_16_BITS ? 2 : bytes == S9X_24_BITS ? 3 : bytes == S9X_32_BITS ? 4 : 1;
}

// "addr:byte+addr+1:byte..." for a cheat of `size` bytes, low byte first.
std::string CheatCode(uint32 address, uint32 value, int size)
{
    std::string code_string;
    char code[24];
    for (int byteIndex = 0; byteIndex < size; byteIndex++)
    {
        if (byteIndex > 0)
            code_string += '+';
        snprintf(code, sizeof code, "%x:%x", address + byteIndex, (value >> (8 * byteIndex)) & 0xFF);
        code_string += code;
    }
    return code_string;
}

// The current values become the previous ones (the modeless dialog's Search and OK).
void KeepCurrentAsPrevious()
{
    if (Cheat.RAM && Cheat.ram_size)
        memcpy(Cheat.CWRAM, Cheat.RAM, Cheat.ram_size);
    if (Cheat.SRAM && Cheat.sram_size)
        memcpy(Cheat.CSRAM, Cheat.SRAM, Cheat.sram_size);
    if (Cheat.IRAM && Cheat.iram_size)
        memcpy(Cheat.CIRAM, Cheat.IRAM, Cheat.iram_size);
}

void ShowMessage(Gtk::Window &parent, const Glib::ustring &title, const Glib::ustring &text)
{
    Gtk::MessageDialog box(parent, text, false, Gtk::MESSAGE_OTHER, Gtk::BUTTONS_OK, true);
    box.set_title(title);
    box.run();
    box.hide();
}

// An on-screen watch of `size` bytes at cheat-search address `flat`; false: all slots in use.
bool AddWatch(int flat, int size, int format)
{
    const unsigned int max_watches = sizeof(watches) / sizeof(*watches);
    const uint32 address = flat + 0x7E0000;
    unsigned int i;
    for (i = 0; i < max_watches; i++)
        if (!watches[i].on || watches[i].address == address)
            break;
    if (i >= max_watches)
        return false;

    watches[i].on = true;
    watches[i].size = size;
    watches[i].format = format;
    watches[i].address = address;
    watches[i].buf[0] = '\0';
    if (Cheat.gb_mode)
        snprintf(watches[i].desc, sizeof watches[i].desc, "%04X", (unsigned)S9xCheatFlatToAddress(flat));
    else if (address < 0x7E0000 + 0x20000)
        snprintf(watches[i].desc, sizeof watches[i].desc, "%6X", address);
    else if (address < 0x7E0000 + 0x30000)
        snprintf(watches[i].desc, sizeof watches[i].desc, "s%05X", address - 0x7E0000 - 0x20000);
    else
        snprintf(watches[i].desc, sizeof watches[i].desc, "i%05X", address - 0x7E0000 - 0x30000);
    return true;
}

std::string WatchName(uint32 address)
{
    char name[32];
    if (Cheat.gb_mode)
        snprintf(name, sizeof name, "%04X", (unsigned)S9xCheatFlatToAddress(address - 0x7E0000));
    else if (address < 0x7E0000 + 0x20000)
        snprintf(name, sizeof name, "%06X", address);
    else if (address < 0x7E0000 + 0x30000)
        snprintf(name, sizeof name, "s%05X", address - 0x7E0000 - 0x20000);
    else
        snprintf(name, sizeof name, "i%05X", address - 0x7E0000 - 0x30000);
    return name;
}

/* ------------------------------------------------------- Masked Addresses */

// win32's IDD_CHEAT_MASK: the addresses kept out of the results.
class MaskDialog : public Gtk::Dialog
{
  public:
    explicit MaskDialog(Gtk::Window &parent)
        : Gtk::Dialog("", parent, true),
          add_address_button(_("_Add"), true),
          clear_button(_("_Clear All"), true),
          remove_item(_("_Remove Selected"), true),
          clear_item(_("_Clear All"), true)
    {
        set_default_size(300, 320);
        store = Gtk::ListStore::create(columns);
        view.set_model(store);
        view.append_column(_("Address"), columns.text);
        view.get_selection()->set_mode(Gtk::SELECTION_MULTIPLE);
        scroll.set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
        scroll.set_shadow_type(Gtk::SHADOW_IN);
        scroll.add(view);

        auto area = get_content_area();
        area->set_spacing(6);
        area->set_border_width(6);
        area->pack_start(scroll, Gtk::PACK_EXPAND_WIDGET);
        auto row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
        entry.set_activates_default(true);
        row->pack_start(entry, Gtk::PACK_EXPAND_WIDGET);
        row->pack_start(add_address_button, Gtk::PACK_SHRINK);
        row->pack_start(clear_button, Gtk::PACK_SHRINK);
        area->pack_start(*row, Gtk::PACK_SHRINK);
        Gtk::Dialog::add_button(_("_OK"), Gtk::RESPONSE_OK);
        set_default_response(Gtk::RESPONSE_OK);

        add_address_button.signal_clicked().connect([this] { add_address(); });
        clear_button.signal_clicked().connect([this] { clear(); });
        clear_item.signal_activate().connect([this] { clear(); });
        remove_item.signal_activate().connect([this] {
            for (auto &path : view.get_selection()->get_selected_rows())
            {
                const Gtk::TreeModel::iterator it = store->get_iter(path);
                if (it)
                    masked_addrs.erase((int)(*it)[columns.flat]);
            }
            refresh();
        });
        menu.append(remove_item);
        menu.append(clear_item);
        menu.show_all();
        menu.attach_to_widget(view);
        view.signal_button_press_event().connect([this](GdkEventButton *event) {
            if (event->type != GDK_BUTTON_PRESS || event->button != 3)
                return false;
            Gtk::TreeModel::Path path;
            Gtk::TreeViewColumn *column;
            int cx, cy;
            if (view.get_path_at_pos((int)event->x, (int)event->y, path, column, cx, cy) &&
                !view.get_selection()->is_selected(path))
            {
                view.get_selection()->unselect_all();
                view.get_selection()->select(path);
            }
            remove_item.set_sensitive(view.get_selection()->count_selected_rows() > 0);
            menu.popup_at_pointer((GdkEvent *)event);
            return true;
        }, false);

        refresh();
        show_all();
    }

  private:
    struct Columns : Gtk::TreeModelColumnRecord
    {
        Gtk::TreeModelColumn<Glib::ustring> text;
        Gtk::TreeModelColumn<int> flat;
        Columns() { add(text); add(flat); }
    } columns;

    void add_address()
    {
        const std::string text = entry.get_text();
        uint32 address = 0;
        if (ScanAddress(text.c_str(), address) != 1)
            return;
        int internal;
        if (Cheat.gb_mode)
            internal = S9xCheatGBToFlat(address);
        else if (address >= 0x7E0000 && address < 0x7E0000 + 0x20000)
            internal = address - 0x7E0000;
        else if (address < 0x10000)
            internal = address + 0x20000;
        else
            internal = address + 0x30000;
        if (internal >= 0)
        {
            masked_addrs.insert(internal);
            refresh();
            entry.set_text("");
        }
    }

    void clear()
    {
        masked_addrs.clear();
        refresh();
    }

    void refresh()
    {
        store->clear();
        for (int a : masked_addrs)
        {
            auto row = *store->append();
            row[columns.text] = FormatAddress(a);
            row[columns.flat] = a;
        }
        char title[96];
        snprintf(title, sizeof title, _("Masked Addresses - %s"),
                 Glib::ustring::format((int)masked_addrs.size()).c_str());
        set_title(title);
    }

    Glib::RefPtr<Gtk::ListStore> store;
    Gtk::TreeView view;
    Gtk::ScrolledWindow scroll;
    Gtk::Entry entry;
    Gtk::Button add_address_button, clear_button;
    Gtk::Menu menu;
    Gtk::MenuItem remove_item, clear_item;
};

/* ----------------------------------------------------------- Cheat Details */

// win32's IDD_CHEAT_FROM_SEARCH: one address made into a cheat. Returns true
// when one was added.
bool AddCheatDialog(Gtk::Window &parent, uint32 address, uint32 cur_val, uint32 prev_val, int size, int format)
{
    Gtk::Dialog dialog(_("Cheat Details"), parent, true);
    auto grid = Gtk::manage(new Gtk::Grid);
    grid->set_row_spacing(6);
    grid->set_column_spacing(8);
    grid->set_border_width(8);
    const char *labels[] = { N_("Address"), N_("Current Value"), N_("Previous Value"), N_("New Value"), N_("Description") };
    Gtk::Entry entries[5];
    for (int i = 0; i < 5; i++)
    {
        auto label = Gtk::manage(new Gtk::Label(_(labels[i])));
        label->set_xalign(1.0f);
        grid->attach(*label, 0, i, 1, 1);
        entries[i].set_hexpand(true);
        grid->attach(entries[i], 1, i, 1, 1);
    }
    Gtk::Entry &addr_entry = entries[0], &curr_entry = entries[1], &prev_entry = entries[2],
               &new_entry = entries[3], &desc_entry = entries[4];
    dialog.get_content_area()->pack_start(*grid, Gtk::PACK_EXPAND_WIDGET);
    dialog.add_button(_("_OK"), Gtk::RESPONSE_OK);
    dialog.add_button(_("_Cancel"), Gtk::RESPONSE_CANCEL);

    char buf[24];
    snprintf(buf, sizeof buf, Cheat.gb_mode ? "%04X" : "%06X", address);
    addr_entry.set_text(buf);
    addr_entry.set_max_length(6);
    desc_entry.set_max_length(21);

    int limit;
    auto set3 = [&](const char *fmt, uint32 cur, uint32 prev) {
        snprintf(buf, sizeof buf, fmt, cur);
        curr_entry.set_text(buf);
        new_entry.set_text(buf);
        snprintf(buf, sizeof buf, fmt, prev);
        prev_entry.set_text(buf);
    };
    if (format == 3)
    {
        char fmt[8];
        snprintf(fmt, sizeof fmt, "%%0%dX", size * 2);
        set3(fmt, cur_val, prev_val);
        limit = size * 2;
    }
    else if (format == 2)
    {
        const int shift = 32 - size * 8;
        set3("%d", (uint32)((int32)(cur_val << shift) >> shift), (uint32)((int32)(prev_val << shift) >> shift));
        limit = size == 1 ? 4 : size == 2 ? 6 : size == 3 ? 8 : 11;
    }
    else
    {
        set3("%u", cur_val, prev_val);
        limit = size == 1 ? 3 : size == 2 ? 5 : size == 3 ? 8 : 10;
        for (Gtk::Entry *e : { &curr_entry, &prev_entry, &new_entry })
            e->set_input_purpose(Gtk::INPUT_PURPOSE_DIGITS);
    }
    for (Gtk::Entry *e : { &curr_entry, &prev_entry, &new_entry })
        e->set_max_length(limit);
    dialog.show_all();

    const S9xCheatDataSize tmp = size == 2 ? S9X_16_BITS : size == 3 ? S9X_24_BITS : size == 4 ? S9X_32_BITS : S9X_8_BITS;
    const char *scan = format == 2 ? "%d" : format == 3 ? "%x" : "%u";
    while (dialog.run() == Gtk::RESPONSE_OK)
    {
        uint32 new_address = 0;
        ScanAddress(addr_entry.get_text().c_str(), new_address);

        const std::string new_text = new_entry.get_text();
        uint32 new_val = 0;
        if (new_text.empty() || sscanf(new_text.c_str(), scan, &new_val) != 1 || !TestRange(format, tmp, new_val))
        {
            ShowMessage(dialog, _("Range Error"), _("You have entered an out of range or invalid value for the new value"));
            continue;
        }

        // Checked as win32 checks it; the cheat groups keep no restore value of their own.
        const std::string cur_text = curr_entry.get_text();
        if (!cur_text.empty())
        {
            uint32 cur = 0;
            if (sscanf(cur_text.c_str(), scan, &cur) != 1 || !TestRange(format, tmp, cur))
            {
                ShowMessage(dialog, _("Range Error"),
                            "You have entered an out of range or invalid value for\n"
                            "the current value. This value is used when a cheat is unapplied.\n"
                            "(If left blank, no value is restored when the cheat is unapplied)");
                continue;
            }
        }

        const int index = S9xAddCheatGroup(desc_entry.get_text(), CheatCode(new_address, new_val, size));
        if (index >= 0)
            S9xEnableCheatGroup(index);
        dialog.hide();
        return true;
    }
    dialog.hide();
    return false;
}

/* ------------------------------------------------------------- the window */

class CheatSearchWindow : public Gtk::Window
{
  public:
    CheatSearchWindow();
    ~CheatSearchWindow() override;

    void opened();

  private:
    struct Columns : Gtk::TreeModelColumnRecord
    {
        Gtk::TreeModelColumn<int> row;   // index into search_addrs
        Columns() { add(row); }
    } columns;

    static void CellData(GtkTreeViewColumn *, GtkCellRenderer *cell, GtkTreeModel *model,
                         GtkTreeIter *iter, gpointer data);
    static gboolean SearchEqual(GtkTreeModel *, gint, const gchar *key, GtkTreeIter *iter, gpointer data);

    Gtk::RadioButton *radio(Gtk::RadioButton::Group &group, Gtk::Box &box, const char *text, const char *tip);
    Gtk::Box *group_box(Gtk::Box &parent, const char *title);
    Gtk::Window &dialog_parent() { return *S9xToolWindowsDialogParent(this); }

    void refresh_list();     // the row count followed the index
    void update_title();
    void update_buttons();
    void show_sort_arrows();
    void sort_by(int column);
    void after_index_change();
    std::vector<int> selected_addresses();
    void clear_selection();

    void search();
    void reset();
    void add_cheat();
    void add_watch();
    void clear_watches();
    void load_watches();
    void save_watches();
    void copy_address();
    void mask_selected();
    void edit_masks();
    void tick();

    Glib::RefPtr<Gtk::ListStore> store;
    Gtk::TreeView view;
    Gtk::TreeViewColumn *view_columns[3] = {};
    Gtk::ScrolledWindow scroll;
    Gtk::Box outer, top_row, side, options_row, middle, enter_row;
    Gtk::Button search_button, add_button, reset_button, mask_button, watch_button,
                clear_watch_button, load_watch_button, save_watch_button, ok_button, cancel_button;
    Gtk::RadioButton *comparison[6] = {};
    Gtk::RadioButton *compare_to[3] = {};
    Gtk::RadioButton *data_type[3] = {};
    Gtk::RadioButton *data_size[4] = {};
    Gtk::Label enter_label;
    Gtk::Entry value_entry;
    Gtk::CheckButton live_check;

    Gtk::Menu menu;
    Gtk::MenuItem menu_search, menu_reset, menu_add, menu_watch, menu_copy, menu_remove;
    Gtk::SeparatorMenuItem menu_sep1, menu_sep2;

    sigc::connection timer;
    int shown_rows = -1;      // rows the list holds
    std::string jump_key;     // typed-address jump: the text it was worked out for
    int jump_row = -1;
    bool syncing = false;     // radios set from the state, not by the user
};

CheatSearchWindow *s_window = nullptr;

Gtk::RadioButton *CheatSearchWindow::radio(Gtk::RadioButton::Group &group, Gtk::Box &box, const char *text, const char *tip)
{
    auto r = Gtk::manage(new Gtk::RadioButton(group, _(text), true));
    box.pack_start(*r, Gtk::PACK_SHRINK);
    if (tip)
        S9xToolTip(*r, _(tip));
    return r;
}

Gtk::Box *CheatSearchWindow::group_box(Gtk::Box &parent, const char *title)
{
    auto frame = Gtk::manage(new Gtk::Frame(_(title)));
    auto box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 2));
    box->set_border_width(4);
    frame->add(*box);
    parent.pack_start(*frame, Gtk::PACK_SHRINK);
    return box;
}

CheatSearchWindow::CheatSearchWindow()
    : outer(Gtk::ORIENTATION_VERTICAL, 6),
      top_row(Gtk::ORIENTATION_HORIZONTAL, 6),
      side(Gtk::ORIENTATION_VERTICAL, 4),
      options_row(Gtk::ORIENTATION_HORIZONTAL, 6),
      middle(Gtk::ORIENTATION_VERTICAL, 4),
      enter_row(Gtk::ORIENTATION_HORIZONTAL, 6),
      search_button(_("_Search"), true),
      add_button(_("_Add Cheat"), true),
      reset_button(_("_Reset"), true),
      mask_button(_("_Mask..."), true),
      watch_button(_("_Watch"), true),
      clear_watch_button(_("_Clear Watches"), true),
      load_watch_button(_("_Load Watches"), true),
      save_watch_button(_("Sa_ve Watches"), true),
      ok_button(_("_OK"), true),
      cancel_button(_("_Cancel"), true),
      enter_label(_("Enter a Value:")),
      live_check(_("Update current values")),
      menu_search(_("_Search"), true),
      menu_reset(_("_Reset"), true),
      menu_add(_("Add C_heat"), true),
      menu_watch(_("Add to _Watch"), true),
      menu_copy(_("_Copy Address"), true),
      menu_remove(_("Re_move Selected"), true)
{
    set_title(_("Cheat Search"));
    set_default_size(560, 560);
    if (Gtk::Window *owner = S9xToolWindowsOwner())
        set_transient_for(*owner);
    outer.set_border_width(6);

    // The results, with the commands beside them.
    store = Gtk::ListStore::create(columns);
    const char *titles[3] = { N_("Address"), N_("Curr. Value"), N_("Prev. Value") };
    const int widths[3] = { 100, 130, 130 };
    for (int c = 0; c < 3; c++)
    {
        auto cell = Gtk::manage(new Gtk::CellRendererText);
        auto column = Gtk::manage(new Gtk::TreeViewColumn(_(titles[c])));
        column->pack_start(*cell, true);
        column->set_sizing(Gtk::TREE_VIEW_COLUMN_FIXED);
        column->set_fixed_width(widths[c]);
        column->set_resizable(true);
        column->set_clickable(true);
        gtk_tree_view_column_set_cell_data_func(column->gobj(), GTK_CELL_RENDERER(cell->gobj()),
                                                &CheatSearchWindow::CellData, GINT_TO_POINTER(c), nullptr);
        column->signal_clicked().connect([this, c] { sort_by(c); });
        view.append_column(*column);
        view_columns[c] = column;
    }
    view.set_fixed_height_mode(true);   // a full RAM is ~200,000 rows
    view.get_selection()->set_mode(Gtk::SELECTION_MULTIPLE);
    view.set_model(store);
    // Typing an address jumps to it.
    view.set_enable_search(true);
    view.set_search_column(columns.row);
    gtk_tree_view_set_search_equal_func(view.gobj(), &CheatSearchWindow::SearchEqual, this, nullptr);
    scroll.set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
    scroll.set_shadow_type(Gtk::SHADOW_IN);
    scroll.add(view);
    top_row.pack_start(scroll, Gtk::PACK_EXPAND_WIDGET);

    for (Gtk::Button *b : { &search_button, &add_button, &reset_button, &mask_button, &watch_button,
                            &clear_watch_button, &load_watch_button, &save_watch_button })
        side.pack_start(*b, Gtk::PACK_SHRINK);
    add_button.set_sensitive(false);
    watch_button.set_sensitive(false);
    top_row.pack_start(side, Gtk::PACK_SHRINK);
    outer.pack_start(top_row, Gtk::PACK_EXPAND_WIDGET);

    // Comparison Type | Compare To + Data Type | Data Size
    Gtk::RadioButton::Group comp_group, to_group, type_group, size_group;
    Gtk::Box *box = group_box(options_row, N_("Comparison Type"));
    comparison[0] = radio(comp_group, *box, N_("< (Less Than)"), nullptr);
    comparison[1] = radio(comp_group, *box, N_("> (Greater Than)"), nullptr);
    comparison[2] = radio(comp_group, *box, N_("<= (Less Than or Equal to)"), nullptr);
    comparison[3] = radio(comp_group, *box, N_(">= (Greater than or Equal To)"), nullptr);
    comparison[4] = radio(comp_group, *box, N_("= (Equal To)"), nullptr);
    comparison[5] = radio(comp_group, *box, N_("!= (Not Equal To)"), nullptr);
    options_row.pack_start(middle, Gtk::PACK_SHRINK);
    box = group_box(middle, N_("Compare To"));
    compare_to[0] = radio(to_group, *box, N_("Previous Value"), N_("Compare each value with what it was at the last search."));
    compare_to[1] = radio(to_group, *box, N_("Entered Value"), N_("Compare each value with the value entered below."));
    compare_to[2] = radio(to_group, *box, N_("Entered Address"), N_("Compare each value with the value at the address entered below."));
    box = group_box(middle, N_("Data Type"));
    data_type[0] = radio(type_group, *box, N_("Unsigned (>=0)"), N_("Read values as 0 and up."));
    data_type[1] = radio(type_group, *box, N_("Signed (+/-)"), N_("Read values as negative or positive."));
    data_type[2] = radio(type_group, *box, N_("Hexadecimal"), N_("Show and enter values in hex."));
    box = group_box(options_row, N_("Data Size"));
    data_size[0] = radio(size_group, *box, N_("1 byte"), N_("Values of one byte (0-255)."));
    data_size[1] = radio(size_group, *box, N_("2 bytes"), N_("Values of two bytes."));
    data_size[2] = radio(size_group, *box, N_("3 bytes"), N_("Values of three bytes."));
    data_size[3] = radio(size_group, *box, N_("4 bytes"), N_("Values of four bytes."));
    outer.pack_start(options_row, Gtk::PACK_SHRINK);

    // Off: Curr. Value holds the last search's values instead of following the game.
    live_check.set_active(live_values);
    live_check.signal_toggled().connect([this] {
        live_values = live_check.get_active();
        view.queue_draw();
    });
    outer.pack_start(live_check, Gtk::PACK_SHRINK);

    enter_row.pack_start(enter_label, Gtk::PACK_SHRINK);
    value_entry.set_width_chars(14);
    enter_row.pack_start(value_entry, Gtk::PACK_SHRINK);
    enter_row.pack_end(cancel_button, Gtk::PACK_SHRINK);
    enter_row.pack_end(ok_button, Gtk::PACK_SHRINK);
    outer.pack_start(enter_row, Gtk::PACK_SHRINK);
    add(outer);

    // The state as it was left (win32's statics outlive the dialog too).
    syncing = true;
    comparison[std::min((int)comp_type, 5)]->set_active(true);
    compare_to[use_entered]->set_active(true);
    data_type[val_type - 1]->set_active(true);
    data_size[(int)bytes]->set_active(true);
    syncing = false;
    enter_label.set_sensitive(use_entered != 0);
    value_entry.set_sensitive(use_entered != 0);

    for (int i = 0; i < 6; i++)
        comparison[i]->signal_toggled().connect([this, i] {
            if (!syncing && comparison[i]->get_active())
                comp_type = (S9xCheatComparisonType)i;
        });
    for (int i = 0; i < 3; i++)
        compare_to[i]->signal_toggled().connect([this, i] {
            if (syncing || !compare_to[i]->get_active())
                return;
            use_entered = i;
            enter_label.set_sensitive(i != 0);
            value_entry.set_sensitive(i != 0);
        });
    for (int i = 0; i < 3; i++)
        data_type[i]->signal_toggled().connect([this, i] {
            if (syncing || !data_type[i]->get_active())
                return;
            val_type = i + 1;
            view.queue_draw();
        });
    for (int i = 0; i < 4; i++)
        data_size[i]->signal_toggled().connect([this, i] {
            if (syncing || !data_size[i]->get_active())
                return;
            bytes = (S9xCheatDataSize)i;
            BuildIndex();
            SortIndex();
            refresh_list();
        });

    search_button.signal_clicked().connect([this] { search(); });
    add_button.signal_clicked().connect([this] { add_cheat(); });
    reset_button.signal_clicked().connect([this] { reset(); });
    mask_button.signal_clicked().connect([this] { edit_masks(); });
    watch_button.signal_clicked().connect([this] { add_watch(); });
    clear_watch_button.signal_clicked().connect([this] { clear_watches(); });
    load_watch_button.signal_clicked().connect([this] { load_watches(); });
    save_watch_button.signal_clicked().connect([this] { save_watches(); });
    // OK keeps the current values as the previous ones, then both close the tool.
    ok_button.signal_clicked().connect([this] {
        KeepCurrentAsPrevious();
        ClearPrevShown();
        S9xToolWindowsCloseWindow(this);
    });
    cancel_button.signal_clicked().connect([this] { S9xToolWindowsCloseWindow(this); });
    signal_delete_event().connect([this](GdkEventAny *) -> bool {
        S9xToolWindowsCloseWindow(this);
        return true;
    });

    view.get_selection()->signal_changed().connect([this] { update_buttons(); });
    view.signal_key_press_event().connect([this](GdkEventKey *event) {
        if (event->keyval != GDK_KEY_Delete || view.get_selection()->count_selected_rows() == 0)
            return false;
        mask_selected();
        clear_selection();
        return true;
    }, false);

    // The list's right-click menu.
    menu.append(menu_search);
    menu.append(menu_reset);
    menu.append(menu_sep1);
    menu.append(menu_add);
    menu.append(menu_watch);
    menu.append(menu_sep2);
    menu.append(menu_copy);
    menu.append(menu_remove);
    menu.show_all();
    menu.attach_to_widget(view);
    menu_search.signal_activate().connect([this] { search(); });
    menu_reset.signal_activate().connect([this] { reset(); });
    menu_add.signal_activate().connect([this] { add_cheat(); });
    menu_watch.signal_activate().connect([this] { add_watch(); });
    menu_copy.signal_activate().connect([this] { copy_address(); });
    menu_remove.signal_activate().connect([this] { mask_selected(); });
    // As on win32, the selection goes once the menu has done its work.
    menu.signal_deactivate().connect([this] {
        Glib::signal_idle().connect_once(sigc::track_obj([this] { clear_selection(); }, *this));
    });
    view.signal_button_press_event().connect([this](GdkEventButton *event) {
        if (event->type != GDK_BUTTON_PRESS || event->button != 3)
            return false;
        Gtk::TreeModel::Path path;
        Gtk::TreeViewColumn *column;
        int cx, cy;
        if (view.get_path_at_pos((int)event->x, (int)event->y, path, column, cx, cy) &&
            !view.get_selection()->is_selected(path))
        {
            view.get_selection()->unselect_all();
            view.get_selection()->select(path);
        }
        const int sel = view.get_selection()->count_selected_rows();
        menu_add.set_label(sel > 1 ? _("Add C_heats") : _("Add C_heat"));
        menu_add.set_sensitive(sel > 0);
        menu_watch.set_sensitive(sel > 0);
        menu_copy.set_sensitive(sel == 1);
        menu_remove.set_sensitive(sel > 0);
        menu.popup_at_pointer((GdkEvent *)event);
        return true;
    }, false);

    // Values change under the list; win32 redraws it on activation.
    signal_focus_in_event().connect([this](GdkEventFocus *) {
        view.queue_draw();
        return false;
    });

    S9xToolTip(view, _("The addresses that still match the searches so far."));
    S9xToolTip(search_button, _("Keep only the addresses whose value passes the comparison below."));
    S9xToolTip(add_button, _("Make a cheat of the selected address, with a value you choose."));
    S9xToolTip(reset_button, _("Start a new search: every address matches again."));
    S9xToolTip(mask_button, _("Hide addresses you don't want from the results."));
    S9xToolTip(watch_button, _("Show the selected address's value on the game screen as it plays."));
    S9xToolTip(clear_watch_button, _("Take every watch off the game screen."));
    S9xToolTip(load_watch_button, _("Load watches saved before."));
    S9xToolTip(save_watch_button, _("Save the watches to a file."));
    S9xToolTip(value_entry, _("The value (or address) to compare with."));
    S9xToolTip(live_check, _("Keep Curr. Value up to date as the game runs. Off: it shows the values of the last search."));

    timer = Glib::signal_timeout().connect([this] {
        tick();
        return true;
    }, 500);

    outer.show_all();
}

CheatSearchWindow::~CheatSearchWindow()
{
    timer.disconnect();
}

void CheatSearchWindow::CellData(GtkTreeViewColumn *, GtkCellRenderer *cell, GtkTreeModel *model,
                                 GtkTreeIter *iter, gpointer data)
{
    const int column = GPOINTER_TO_INT(data);
    int idx = -1;
    gtk_tree_model_get(model, iter, 0, &idx, -1);
    std::string text;
    if (idx >= 0 && idx < (int)search_addrs.size())
    {
        const int a = search_addrs[idx];
        text = column == 0 ? FormatAddress(a) : ValueText(column == 1 ? CurrentValue(a) : PreviousValue(a));
    }
    g_object_set(cell, "text", text.c_str(), nullptr);
}

// The typed address's row: that address, else the first one past it (win32's LVN_ODFINDITEM).
// GTK asks row by row; FALSE means "this one".
gboolean CheatSearchWindow::SearchEqual(GtkTreeModel *model, gint, const gchar *key, GtkTreeIter *iter, gpointer data)
{
    auto self = static_cast<CheatSearchWindow *>(data);
    if (self->jump_key != key)
    {
        self->jump_key = key;
        self->jump_row = -1;
        const char *s = key;
        while (s[0] == '0' && s[1] != '\0')   // ignore leading 0's
            s++;
        uint32 num = 0;
        ScanAddress(s, num);
        int search_num = (int)num;
        if (Cheat.gb_mode)
        {
            const int32_t flat = S9xCheatGBToFlat(num);
            if (flat >= 0)
                search_num = flat;
        }
        for (size_t pos = 0; pos < search_addrs.size(); pos++)
        {
            if (search_addrs[pos] == search_num)
            {
                self->jump_row = (int)pos;
                break;
            }
            if (search_addrs[pos] > search_num && self->jump_row == -1)
                self->jump_row = (int)pos;
        }
    }
    int idx = -1;
    gtk_tree_model_get(model, iter, 0, &idx, -1);
    return idx == self->jump_row ? FALSE : TRUE;
}

// WM_INITDIALOG: opened with no search yet, the search compares against RAM as it is now.
void CheatSearchWindow::opened()
{
    if (GameKey() != search_game)
        narrowed = false;
    if (!narrowed)
        StartSearch();
    BuildIndex();
    SortIndex();
    refresh_list();
}

void CheatSearchWindow::refresh_list()
{
    const int n = (int)search_addrs.size();
    if (n != shown_rows)
    {
        // Rows are only indices into search_addrs; refill detached, as it can be a full RAM.
        view.unset_model();
        store->clear();
        for (int i = 0; i < n; i++)
            gtk_list_store_insert_with_values(store->gobj(), nullptr, -1, 0, i, -1);
        view.set_model(store);
        shown_rows = n;
    }
    jump_key.clear();
    view.queue_draw();
    update_title();
    update_buttons();
}

void CheatSearchWindow::update_title()
{
    char title[128];
    snprintf(title, sizeof title, _("Cheat Search - %s Results"),
             Glib::ustring::format((int)search_addrs.size()).c_str());
    set_title(title);
}

void CheatSearchWindow::update_buttons()
{
    const int sel = view.get_selection()->count_selected_rows();
    add_button.set_sensitive(sel > 0);
    watch_button.set_sensitive(sel > 0);
    add_button.set_label(sel > 1 ? _("_Add Cheats") : _("_Add Cheat"));
}

void CheatSearchWindow::show_sort_arrows()
{
    for (int c = 0; c < 3; c++)
    {
        view_columns[c]->set_sort_indicator(c == sort_column);
        if (c == sort_column)
            view_columns[c]->set_sort_order(sort_ascending ? Gtk::SORT_ASCENDING : Gtk::SORT_DESCENDING);
    }
}

void CheatSearchWindow::sort_by(int column)
{
    if (sort_column == column)
        sort_ascending = !sort_ascending;
    else
    {
        sort_column = column;
        sort_ascending = true;
    }
    SortIndex();
    show_sort_arrows();
    refresh_list();
}

void CheatSearchWindow::after_index_change()
{
    BuildIndex();
    SortIndex();
    refresh_list();
}

std::vector<int> CheatSearchWindow::selected_addresses()
{
    std::vector<int> out;
    for (auto &path : view.get_selection()->get_selected_rows())
    {
        const int idx = path[0];
        if (idx >= 0 && idx < (int)search_addrs.size())
            out.push_back(search_addrs[idx]);
    }
    return out;
}

void CheatSearchWindow::clear_selection()
{
    view.get_selection()->unselect_all();
    update_buttons();
}

void CheatSearchWindow::search()
{
    if (use_entered != 0)
    {
        const std::string text = value_entry.get_text();
        uint32 value = 0;
        if (use_entered == 2)
        {
            ScanAddress(text.c_str(), value);
            if (Cheat.gb_mode)
            {
                const int32_t flat = S9xCheatGBToFlat(value);
                value = flat >= 0 ? (uint32)flat : 0xFFFFFFFF;
            }
            else
                value -= 0x7E0000;
            S9xSearchForAddress(&Cheat, comp_type, bytes, value, FALSE);
        }
        else
        {
            const char *scan = val_type == 1 ? "%u" : val_type == 2 ? "%d" : "%x";
            if (sscanf(text.c_str(), scan, &value) != 1 || !TestRange(val_type, bytes, value))
            {
                ShowMessage(dialog_parent(), _("SuperSnes9x Cheat Error"), _("Please enter a valid value for a search!"));
                return;
            }
            S9xSearchForValue(&Cheat, comp_type, bytes, value, val_type == 2, FALSE);
        }
    }
    else
        S9xSearchForChange(&Cheat, comp_type, bytes, val_type == 2, FALSE);

    narrowed = true;
    BuildIndex();
    SortIndex();
    // Modeless: the next search compares against these values; Prev. Value keeps
    // showing what this one compared against.
    KeepPrevShown();
    KeepCurrentAsPrevious();
    refresh_list();
}

void CheatSearchWindow::reset()
{
    StartSearch();
    sort_column = -1;
    sort_ascending = true;
    show_sort_arrows();
    after_index_change();
}

void CheatSearchWindow::add_cheat()
{
    const std::vector<int> addrs = selected_addresses();
    if (addrs.empty())
        return;
    const int size = SizeBytes();
    if (addrs.size() == 1)
    {
        const int addr = addrs[0];
        AddCheatDialog(dialog_parent(), S9xCheatFlatToAddress(addr), CurrentValue(addr), PreviousValue(addr),
                       size, val_type);
    }
    else
    {
        // Several: each added as it is now, no questions.
        for (int addr : addrs)
        {
            const int index = S9xAddCheatGroup("", CheatCode(S9xCheatFlatToAddress(addr), CurrentValue(addr), size));
            if (index >= 0)
                S9xEnableCheatGroup(index);
        }
    }
    S9xCheatsRefresh();   // the Cheat Editor's list, when it is open
}

void CheatSearchWindow::add_watch()
{
    for (int flat : selected_addresses())
        if (!AddWatch(flat, SizeBytes(), val_type))
            break;   // no more watch slots
}

void CheatSearchWindow::clear_watches()
{
    for (unsigned int i = 0; i < sizeof(watches) / sizeof(*watches); i++)
        watches[i].on = false;
}

void CheatSearchWindow::load_watches()
{
    Gtk::FileChooserDialog dialog(dialog_parent(), _("Load Watches"), Gtk::FILE_CHOOSER_ACTION_OPEN);
    dialog.add_button(_("_Cancel"), Gtk::RESPONSE_CANCEL);
    dialog.add_button(_("_Open"), Gtk::RESPONSE_ACCEPT);
    auto text = Gtk::FileFilter::create();
    text->set_name(_("Text file"));
    text->add_pattern("*.txt");
    dialog.add_filter(text);
    auto all = Gtk::FileFilter::create();
    all->set_name(_("All files"));
    all->add_pattern("*");
    dialog.add_filter(all);
    dialog.set_current_folder(S9xGetDirectory(CHEAT_DIR));
    if (dialog.run() != Gtk::RESPONSE_ACCEPT)
        return;
    const std::string path = dialog.get_filename();
    dialog.hide();

    FILE *file = fopen(path.c_str(), "r");
    if (!file)
        return;
    const unsigned int max_watches = sizeof(watches) / sizeof(*watches);
    unsigned int i;
    for (i = 0; i < max_watches; i++)
        watches[i].on = false;
    for (i = 0; i < max_watches; i++)
    {
        char name[32];
        name[0] = '?';
        name[1] = '\0';
        if (fscanf(file, " address = 0x%x, name = \"%31[^\"]\", size = %d, format = %d\n",
                   &watches[i].address, name, &watches[i].size, &watches[i].format) == EOF && feof(file))
            break;
        if (name[0] == '\0' || name[0] == '?')
            snprintf(name, sizeof name, "%s", WatchName(watches[i].address).c_str());
        name[31] = '\0';
        if (!ferror(file))
        {
            watches[i].on = true;
            watches[i].buf[0] = '\0';
            strncpy(watches[i].desc, name, sizeof(watches[i].desc));
            watches[i].desc[sizeof(watches[i].desc) - 1] = '\0';
        }
        if (ferror(file) || feof(file))
            break;
    }
    fclose(file);
}

void CheatSearchWindow::save_watches()
{
    Gtk::FileChooserDialog dialog(dialog_parent(), _("Save Watches"), Gtk::FILE_CHOOSER_ACTION_SAVE);
    dialog.add_button(_("_Cancel"), Gtk::RESPONSE_CANCEL);
    dialog.add_button(_("_Save"), Gtk::RESPONSE_ACCEPT);
    auto text = Gtk::FileFilter::create();
    text->set_name(_("Text file"));
    text->add_pattern("*.txt");
    dialog.add_filter(text);
    auto all = Gtk::FileFilter::create();
    all->set_name(_("All files"));
    all->add_pattern("*");
    dialog.add_filter(all);
    dialog.set_current_folder(S9xGetDirectory(CHEAT_DIR));
    dialog.set_current_name("watches.txt");
    dialog.set_do_overwrite_confirmation(true);
    if (dialog.run() != Gtk::RESPONSE_ACCEPT)
        return;
    std::string path = dialog.get_filename();
    dialog.hide();
    if (path.find('.', path.find_last_of('/') + 1) == std::string::npos)
        path += ".txt";   // win32's default extension

    FILE *file = fopen(path.c_str(), "w");
    if (!file)
        return;
    for (unsigned int i = 0; i < sizeof(watches) / sizeof(*watches); i++)
        if (watches[i].on)
            fprintf(file, "address = 0x%x, name = \"?\", size = %d, format = %d\n",
                    watches[i].address, watches[i].size, watches[i].format);
    fclose(file);
}

void CheatSearchWindow::copy_address()
{
    const std::vector<int> addrs = selected_addresses();
    if (addrs.size() == 1)
        Gtk::Clipboard::get()->set_text(FormatAddress(addrs[0]));
}

void CheatSearchWindow::mask_selected()
{
    for (int addr : selected_addresses())
        masked_addrs.insert(addr);
    after_index_change();
}

void CheatSearchWindow::edit_masks()
{
    {
        MaskDialog dialog(dialog_parent());
        dialog.run();
        dialog.hide();
    }
    after_index_change();
}

// Every half second: a new game restarts the search (win32 does it in LoadROM),
// and with Update current values on, Curr. Value (and a list sorted by value) follows the game.
void CheatSearchWindow::tick()
{
    if (GameKey() != search_game)
    {
        StartSearch();
        after_index_change();
        return;
    }
    if (live_values && S9xToolWindowsShowing(this))
    {
        if (sort_column >= 0)
            SortIndex();
        view.queue_draw();
    }
}

} // namespace

Gtk::Window *S9xCreateCheatSearchWindow()
{
    if (!s_window)
        s_window = new CheatSearchWindow;
    s_window->opened();
    return s_window;
}

Gtk::Window *S9xCheatSearchWindow()
{
    return s_window;
}

bool S9xCheatSearchAddWatch(int flat, int size, int format)
{
    return AddWatch(flat, size, format);
}

void S9xCheatSearchAddCheat(Gtk::Window &parent, unsigned int address, int size, unsigned int value)
{
    if (AddCheatDialog(parent, address, value, value, size, 3))   // shown in hex
        S9xCheatsRefresh();   // the Cheat Editor's list, when it is open
}

void S9xCheatSearchGameLoaded()
{
    search_game.clear();   // a reload of the same game starts over too
    if (s_window)
        s_window->opened();
}

void S9xCloseCheatSearchWindow()
{
    if (!s_window)
        return;
    s_window->hide();
    // win32 saves on the dialog's destruction.
    if (!Memory.ROMFilename.empty())
        S9xSaveCheatFile(S9xGetFilename(".cht", CHEAT_DIR));
}
