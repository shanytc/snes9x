/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "gtk_layer_stack_list.h"
#include "gtk_s9x.h"
#include "gtk_tool_windows.h"
#include "fscompat.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <memory>

PPULayerStackList::PPULayerStackList(layerstack::Order &order, int profile_system)
    : Gtk::Box(Gtk::ORIENTATION_VERTICAL, 4), order(order), profile_system(profile_system)
{
    store = Gtk::ListStore::create(columns);
    view.set_model(store);
    view.set_headers_visible(false);
    view.set_reorderable(true);
    view.get_selection()->set_mode(Gtk::SELECTION_MULTIPLE);

    auto toggle = Gtk::manage(new Gtk::CellRendererToggle());
    toggle->set_activatable(true);
    toggle->signal_toggled().connect([this](const Glib::ustring &path) {
        auto row = *store->get_iter(path);
        const bool was = row[columns.visible];
        const int id = row[columns.id];
        row[columns.visible] = !was;
        layerstack::set_row_visible(this->order, id, !was);
        listed_hidden = this->order.hidden;
        signal_changed.emit();
    });
    auto toggle_column = Gtk::manage(new Gtk::TreeViewColumn("", *toggle));
    toggle_column->add_attribute(toggle->property_active(), columns.visible);
    view.append_column(*toggle_column);
    view.append_column("", columns.name);

    /* A drag lands as an insert then a delete; read the order once it settles. */
    store->signal_row_deleted().connect([this](const Gtk::TreeModel::Path &) {
        if (rebuilding || drop_connection.connected())
            return;
        drop_connection = Glib::signal_idle().connect(sigc::mem_fun(*this, &PPULayerStackList::apply_drop));
    });

    auto frame = Gtk::manage(new Gtk::Frame());
    frame->add(view);
    pack_start(*frame, Gtk::PACK_SHRINK);

    up_button.set_label(_("Up"));
    down_button.set_label(_("Down"));
    reset_button.set_label(_("Reset"));
    up_button.signal_clicked().connect([this] { step(-1); });
    down_button.signal_clicked().connect([this] { step(+1); });
    reset_button.signal_clicked().connect([this] { reset(); });
    buttons.pack_start(up_button, Gtk::PACK_EXPAND_WIDGET);
    buttons.pack_start(down_button, Gtk::PACK_EXPAND_WIDGET);
    buttons.pack_start(reset_button, Gtk::PACK_EXPAND_WIDGET);
    pack_start(buttons, Gtk::PACK_SHRINK);

    copy_check.set_label(_("Copy highlighted layers only"));
    copy_check.signal_toggled().connect([this] { signal_copy_highlighted_changed.emit(); });
    pack_start(copy_check, Gtk::PACK_SHRINK);

    // Picking a saved name loads it; typing a name only names the next Save.
    profile_combo.get_entry()->set_max_length(120);
    profile_combo.signal_changed().connect([this] {
        if (filling || profile_combo.get_active_row_number() < 0)
            return;
        load_named(profile_combo.get_active_text().raw());
    });
    auto profile_label = Gtk::manage(new Gtk::Label(_("Layer Stack Profile:")));
    profile_label->set_halign(Gtk::ALIGN_START);
    pack_start(*profile_label, Gtk::PACK_SHRINK);
    profile_row.pack_start(profile_combo, Gtk::PACK_EXPAND_WIDGET);
    pack_start(profile_row, Gtk::PACK_SHRINK);

    save_button.set_label(_("Save"));
    load_button.set_label(_("Load"));
    delete_button.set_label(_("Delete"));
    save_button.signal_clicked().connect([this] { save_profile(); });
    load_button.signal_clicked().connect([this] { load_named(combo_name()); });
    delete_button.signal_clicked().connect([this] { delete_profile(); });
    profile_buttons.pack_start(save_button, Gtk::PACK_EXPAND_WIDGET);
    profile_buttons.pack_start(load_button, Gtk::PACK_EXPAND_WIDGET);
    profile_buttons.pack_start(delete_button, Gtk::PACK_EXPAND_WIDGET);
    pack_start(profile_buttons, Gtk::PACK_SHRINK);

    S9xToolTip(view, _("The layers, front first. Drag rows (or use Up/Down) to change which covers which; untick a row to hide it. Ctrl/Shift+click highlights several rows."));
    S9xToolTip(up_button, _("Move the highlighted rows one place to the front."));
    S9xToolTip(down_button, _("Move the highlighted rows one place to the back."));
    S9xToolTip(reset_button, _("Back to the hardware's order, every row shown."));
    S9xToolTip(copy_check, _("Copy and Export take only the highlighted rows of the Layer stack, without unticking the others. With no row highlighted, every shown row."));
    S9xToolTip(profile_combo, _("A saved layer order (with its hidden rows). Type a name and Save, or pick one to load it."));
    S9xToolTip(save_button, _("Save the current order under the typed name."));
    S9xToolTip(load_button, _("Load the named order."));
    S9xToolTip(delete_button, _("Delete the named order."));

    fill_profiles("");
}

PPULayerStackList::~PPULayerStackList()
{
    drop_connection.disconnect();
}

void PPULayerStackList::sync(const std::vector<int> &hw, NameFn fn, int m)
{
    hardware = hw;
    const std::vector<int> rows = layerstack::rows(order, hardware);
    if (rows == listed && fn == name && m == mode && order.hidden == listed_hidden)
        return;
    name = fn;
    mode = m;
    const std::vector<int> keep = selected_ids();
    listed = rows;
    rebuild(keep);
}

void PPULayerStackList::rebuild(const std::vector<int> &select_ids)
{
    rebuilding = true;
    store->clear();
    for (int id : listed)
    {
        auto it = store->append();
        auto row = *it;
        row[columns.visible] = layerstack::row_visible(order, id);
        const char *text = name ? name(id, mode) : "";
        row[columns.name] = *text ? _(text) : ""; // gettext("") is the catalog header
        row[columns.id] = id;
        if (std::find(select_ids.begin(), select_ids.end(), id) != select_ids.end())
            view.get_selection()->select(it);
    }
    listed_hidden = order.hidden;
    rebuilding = false;
}

layerstack::Order PPULayerStackList::highlighted_order()
{
    layerstack::Order shown = order;
    const std::vector<int> ids = selected_ids();
    if (ids.empty())
        return shown;
    for (int id = 0; id < shown.count; id++)
        if (std::find(ids.begin(), ids.end(), id) == ids.end())
            layerstack::set_row_visible(shown, id, false);
    return shown;
}

/* The selected rows. */
std::vector<int> PPULayerStackList::selected_ids()
{
    std::vector<int> ids;
    for (const Gtk::TreeModel::Path &path : view.get_selection()->get_selected_rows())
    {
        auto it = store->get_iter(path);
        if (!it)
            continue;
        const int id = (*it)[columns.id];
        ids.push_back(id);
    }
    return ids;
}

void PPULayerStackList::step(int delta)
{
    const std::vector<int> ids = selected_ids();
    if (ids.empty())
        return;
    layerstack::step_rows(order, hardware, ids, delta);
    listed = layerstack::rows(order, hardware);
    rebuild(ids);
    signal_changed.emit();
}

void PPULayerStackList::reset()
{
    const std::vector<int> ids = selected_ids();
    layerstack::reset(order);
    listed = layerstack::rows(order, hardware);
    rebuild(ids);
    signal_changed.emit();
}

/* Takes the store's new order as the user's, back to front. */
bool PPULayerStackList::apply_drop()
{
    std::vector<int> dropped;
    for (auto row : store->children())
    {
        const int id = row[columns.id];
        dropped.push_back(id);
    }

    if (dropped == listed)
        return false;
    if (!std::is_permutation(dropped.begin(), dropped.end(), listed.begin(), listed.end()))
        rebuild(selected_ids()); // not a plain move: put the list back
    else
    {
        int before = -1;
        for (auto it = dropped.rbegin(); it != dropped.rend(); ++it)
        {
            layerstack::move_row(order, hardware, *it, before);
            before = *it;
        }
        listed = layerstack::rows(order, hardware);
        rebuild(selected_ids());
        signal_changed.emit();
    }
    return false; // one shot
}

/* ---- Profiles: layer_profiles.cfg in the Profiles folder ----------------- */

static std::string profile_path()
{
    return S9xGetDirectory(PROFILE_DIR) + "/" + layerstack::kProfileFile;
}

std::string PPULayerStackList::profile_text()
{
    std::ifstream file(profile_path(), std::ios::binary);
    if (!file)
        return {};
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

bool PPULayerStackList::write_profile_text(const std::string &text)
{
    std::ofstream file(profile_path(), std::ios::binary | std::ios::trunc);
    if (!file || !file.write(text.data(), text.size()))
        return false;
    file.close();
    return !file.fail();
}

void PPULayerStackList::set_profile_system(int system)
{
    if (system == profile_system)
        return;
    profile_system = system;
    fill_profiles(combo_name());
}

void PPULayerStackList::fill_profiles(const std::string &keep)
{
    filling = true;
    profile_combo.remove_all();
    for (const layerstack::Profile &profile : layerstack::parse_profiles(profile_text(), profile_system))
        profile_combo.append(profile.name);
    profile_combo.get_entry()->set_text(keep);
    filling = false;
}

std::string PPULayerStackList::combo_name()
{
    return layerstack::profile_name(profile_combo.get_entry_text().raw());
}

bool PPULayerStackList::load_named(const std::string &name)
{
    for (const layerstack::Profile &profile : layerstack::parse_profiles(profile_text(), profile_system))
    {
        if (profile.name != name)
            continue;
        const std::vector<int> ids = selected_ids();
        order = profile.order;
        listed = layerstack::rows(order, hardware);
        rebuild(ids);
        signal_changed.emit();
        return true;
    }
    Gdk::Display::get_default()->beep();
    return false;
}

void PPULayerStackList::save_profile()
{
    const std::string name = combo_name();
    if (name.empty())
    {
        message(_("Type a name for the profile first."), Gtk::MESSAGE_INFO, Gtk::BUTTONS_OK);
        return;
    }
    if (!write_profile_text(layerstack::store_profile(profile_text(), profile_system, name, &order)))
    {
        message(_("Could not write the profile to the Profiles folder."), Gtk::MESSAGE_ERROR,
                Gtk::BUTTONS_OK);
        return;
    }
    fill_profiles(name);
}

void PPULayerStackList::delete_profile()
{
    const std::string name = combo_name();
    bool found = false;
    for (const layerstack::Profile &profile : layerstack::parse_profiles(profile_text(), profile_system))
        found |= profile.name == name;
    if (!found)
    {
        Gdk::Display::get_default()->beep();
        return;
    }

    Glib::ustring question = _("Delete the profile \"%s\"?");
    const auto at = question.find("%s");
    if (at != Glib::ustring::npos)
        question.replace(at, 2, Glib::ustring(name));
    if (message(question, Gtk::MESSAGE_QUESTION, Gtk::BUTTONS_YES_NO) != Gtk::RESPONSE_YES)
        return;

    if (!write_profile_text(layerstack::store_profile(profile_text(), profile_system, name, nullptr)))
    {
        message(_("Could not write the profile to the Profiles folder."), Gtk::MESSAGE_ERROR,
                Gtk::BUTTONS_OK);
        return;
    }
    fill_profiles("");
}

/* A modal message over the viewer, titled like win32's. */
int PPULayerStackList::message(const Glib::ustring &text, Gtk::MessageType type,
                               Gtk::ButtonsType buttons)
{
    std::unique_ptr<Gtk::MessageDialog> dialog;
    if (auto *owner = dynamic_cast<Gtk::Window *>(get_toplevel()))
        dialog = std::make_unique<Gtk::MessageDialog>(*owner, text, false, type, buttons, true);
    else
        dialog = std::make_unique<Gtk::MessageDialog>(text, false, type, buttons, true);
    dialog->set_title(_("Layer stack"));
    const int result = dialog->run();
    dialog->hide();
    return result;
}
