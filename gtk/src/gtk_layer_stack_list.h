/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#pragma once

#include "gtk_compat.h"
#include "common/video/layer_stack.hpp"

#include <string>
#include <vector>

/* The tilemap viewers' Layer stack list, as win32's CLayerStackList: a row per
 * layer and priority with a checkbox to show it, dragged (or stepped with
 * Up/Down, several at once if several are selected) into a new order, and
 * named orders saved to the Profiles folder. */
class PPULayerStackList : public Gtk::Box
{
  public:
    using NameFn = const char *(*)(int id, int mode);

    /* profile_system: a layerstack::ProfileSystem. */
    PPULayerStackList(layerstack::Order &order, int profile_system);
    ~PPULayerStackList() override;

    /* Lists `system`'s profiles from now on (GB, GBC or SGB as the game changes). */
    void set_profile_system(int system);

    /* Relists when the mode's rows, their names or their checkboxes changed. */
    void sync(const std::vector<int> &hardware, NameFn name, int mode);

    /* After the order or a checkbox changed. */
    sigc::signal<void> signal_changed;

    /* "Copy highlighted layers only": Copy and Export draw highlighted_order(). */
    bool copy_highlighted() const { return copy_check.get_active(); }
    void set_copy_highlighted(bool on) { copy_check.set_active(on); }
    sigc::signal<void> signal_copy_highlighted_changed;
    /* The order with only the highlighted (and ticked) rows shown; all of it with none highlighted. */
    layerstack::Order highlighted_order();

  private:
    struct Columns : public Gtk::TreeModel::ColumnRecord
    {
        Gtk::TreeModelColumn<bool> visible;
        Gtk::TreeModelColumn<Glib::ustring> name;
        Gtk::TreeModelColumn<int> id;

        Columns()
        {
            add(visible);
            add(name);
            add(id);
        }
    };

    void rebuild(const std::vector<int> &select_ids);
    std::vector<int> selected_ids();
    void step(int delta);
    void reset();
    bool apply_drop();

    std::string profile_text();
    bool write_profile_text(const std::string &text);
    void fill_profiles(const std::string &keep);
    std::string combo_name();
    bool load_named(const std::string &name);
    void save_profile();
    void delete_profile();
    int message(const Glib::ustring &text, Gtk::MessageType type, Gtk::ButtonsType buttons);

    layerstack::Order &order;
    std::vector<int> hardware;
    std::vector<int> listed; // row id per store row
    NameFn name = nullptr;
    int mode = -1;
    uint32_t listed_hidden = 0;
    bool rebuilding = false;

    Columns columns;
    Glib::RefPtr<Gtk::ListStore> store;
    Gtk::TreeView view;
    Gtk::Box buttons{ Gtk::ORIENTATION_HORIZONTAL, 4 };
    Gtk::Button up_button;
    Gtk::Button down_button;
    Gtk::Button reset_button;
    Gtk::CheckButton copy_check;
    sigc::connection drop_connection;

    int profile_system;
    bool filling = false; // refilling the combo: not a pick
    Gtk::Box profile_row{ Gtk::ORIENTATION_HORIZONTAL, 4 };
    Gtk::ComboBoxText profile_combo{ true };
    Gtk::Box profile_buttons{ Gtk::ORIENTATION_HORIZONTAL, 4 };
    Gtk::Button save_button;
    Gtk::Button load_button;
    Gtk::Button delete_button;
};
