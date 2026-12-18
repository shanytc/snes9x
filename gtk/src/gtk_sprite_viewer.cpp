/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "gtk_ppu_viewer.h"
#include "gtk_s9x.h"
#include "gtk_tool_windows.h"
#include "common/video/viewer_source.hpp"

#include <algorithm>
#include <memory>
#include <vector>

namespace pv = ppuviewer;

namespace
{

std::string hex3(uint32_t value)
{
    char buffer[16];
    snprintf(buffer, sizeof(buffer), "0x%03X", value & 0x1FF);
    return buffer;
}

std::string flags_text(const pv::Sprite &sprite)
{
    return std::string(sprite.hflip ? "H" : "-") + (sprite.vflip ? "V" : "-");
}

struct SpriteColumns : public Gtk::TreeModel::ColumnRecord
{
    Gtk::TreeModelColumn<bool> visible;
    Gtk::TreeModelColumn<int> index;
    Gtk::TreeModelColumn<Glib::ustring> size;
    Gtk::TreeModelColumn<int> x;
    Gtk::TreeModelColumn<int> y;
    Gtk::TreeModelColumn<Glib::ustring> character;
    Gtk::TreeModelColumn<int> priority;
    Gtk::TreeModelColumn<int> palette;
    Gtk::TreeModelColumn<Glib::ustring> flags;
    Gtk::TreeModelColumn<Glib::ustring> order;

    SpriteColumns()
    {
        add(visible);
        add(index);
        add(size);
        add(x);
        add(y);
        add(character);
        add(priority);
        add(palette);
        add(flags);
        add(order);
    }
};

/* Tools > SNES Sprite Viewer, as win32's CSpriteViewerDlg offers it:
 * every object composed where it sits at its priority, a list that can hide
 * them one at a time, and a preview of whichever one is selected. */
class Snes9xSpriteViewer : public PPUViewerWindow
{
  public:
    Snes9xSpriteViewer();

  protected:
    void refresh() override;

  private:
    void update_list();
    void draw_screen();
    void draw_preview();
    std::vector<int> selected_sprites() const;
    bool on_list_button_press(GdkEventButton *event);
    void apply_visibility_to_list();
    void set_draw_order(int8_t value);
    void export_selected();
    void render_screen_export(pv::Image &out);
    void render_preview_export(pv::Image &out);
    void export_preview();
    void copy_preview();

    pv::OAMSnapshot oam;
    pv::Image screen_picture;
    pv::Image preview_picture;
    bool visible[128] = {};
    unsigned priorities = 0x0F; // a bit per OBJ priority drawn in the Screen view
    int8_t draw_order[128] = {}; // +1 brought to front, -1 sent to back
    int selected = 0;
    int background = pv::kBackgroundTransparent;
    bool show_outline = true;   // overwritten by the saved option
    /* Guards the bulk check-state updates the list's context menu makes, so
     * the screen is redrawn once instead of 128 times. */
    bool updating_list = false;

    SpriteColumns columns;
    Glib::RefPtr<Gtk::ListStore> store;

    Gtk::Box outer{ Gtk::ORIENTATION_VERTICAL, 6 };
    Gtk::Box bottom{ Gtk::ORIENTATION_HORIZONTAL, 8 };
    Gtk::Box side{ Gtk::ORIENTATION_VERTICAL, 6 };
    PPUImageArea screen_view;
    Gtk::ScrolledWindow screen_scroller;
    Gtk::TreeView list;
    Gtk::ScrolledWindow list_scroller;
    PPUImageArea preview;
    Gtk::ComboBoxText zoom_combo;
    Gtk::CheckButton auto_update_check{ _("Auto update") };
    Gtk::Button refresh_button{ _("Refresh") };
    Gtk::ComboBoxText rate_combo;
    Gtk::CheckButton outline_check{ _("Show Screen Outline") };
    Gtk::ComboBoxText background_combo;
    Gtk::Label first_sprite_label;
    Gtk::CheckButton priority_checks[4];
    Gtk::Label details_label;
    Gtk::Menu list_menu;
    Gtk::Menu image_menu;
    /* Which of the two picture areas the export menu was asked for. */
    bool image_menu_is_screen = true;
};

Snes9xSpriteViewer::Snes9xSpriteViewer()
    : PPUViewerWindow(_("SNES Sprite Viewer"))
{
    set_default_size(850, 720);
    for (bool &shown : visible)
        shown = true;
    const S9xViewerPrefs &pref = S9xViewerPref(S9X_VIEWER_SPRITE);
    show_outline = pref.overlay;
    if (pref.background >= 0 && pref.background < pv::kSpriteBackgroundCount)
        background = pref.background;

    auto screen_frame = Gtk::manage(new Gtk::Frame(_("Screen")));
    screen_view.signal_menu_requested.connect([this](GdkEventButton *event) {
        image_menu_is_screen = true;
        image_menu.popup_at_pointer((GdkEvent *)event);
    });
    screen_scroller.add(screen_view);
    screen_scroller.set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
    screen_frame->add(screen_view.attach_tools(*this, screen_scroller, zoom_combo,
                                               [this](pv::Image &out) { render_screen_export(out); },
                                               "Sprite Viewer", "sprite_screen.png"));
    outer.pack_start(*screen_frame, Gtk::PACK_EXPAND_WIDGET);

    store = Gtk::ListStore::create(columns);
    for (int i = 0; i < 128; i++)
    {
        auto row = *store->append();
        row[columns.visible] = true;
        row[columns.index] = i;
    }
    list.set_model(store);

    auto toggle = Gtk::manage(new Gtk::CellRendererToggle());
    toggle->set_activatable(true);
    toggle->signal_toggled().connect([this](const Glib::ustring &path) {
        auto row = *store->get_iter(path);
        const int index = row[columns.index];
        if (index < 0 || index >= 128)
            return;
        visible[index] = !visible[index];
        row[columns.visible] = visible[index];
        draw_screen();
    });
    auto toggle_column = Gtk::manage(new Gtk::TreeViewColumn("", *toggle));
    toggle_column->add_attribute(toggle->property_active(), columns.visible);
    list.append_column(*toggle_column);

    list.append_column(_("#"), columns.index);
    list.append_column(_("Size"), columns.size);
    list.append_column(_("X"), columns.x);
    list.append_column(_("Y"), columns.y);
    list.append_column(_("Char"), columns.character);
    list.append_column(_("Pri"), columns.priority);
    list.append_column(_("Pal"), columns.palette);
    list.append_column(_("Flags"), columns.flags);
    list.append_column(_("Order"), columns.order);

    list.get_selection()->set_mode(Gtk::SELECTION_MULTIPLE);
    list.get_selection()->signal_changed().connect([this] {
        if (updating_list)
            return;
        const std::vector<int> indices = selected_sprites();
        if (indices.empty())
            return;
        selected = indices.front();
        draw_preview();
    });
    list.signal_button_press_event().connect(
        sigc::mem_fun(*this, &Snes9xSpriteViewer::on_list_button_press), false);
    list_scroller.add(list);
    list_scroller.set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
    bottom.pack_start(list_scroller, Gtk::PACK_EXPAND_WIDGET);

    auto preview_frame = Gtk::manage(new Gtk::Frame(_("Preview")));
    auto preview_box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
    preview_box->set_border_width(4);
    preview.set_fit_to_widget(true);
    /* Pinned, not expanded: on_draw floods the whole widget with the
     * background colour, so a wider widget means a wider block of colour
     * rather than more room around the sprite. The panel's spare width goes
     * to the gap before the controls instead. */
    preview.set_size_request(140, 140);
    preview.signal_menu_requested.connect([this](GdkEventButton *event) {
        image_menu_is_screen = false;
        image_menu.popup_at_pointer((GdkEvent *)event);
    });
    preview_box->pack_start(preview, Gtk::PACK_SHRINK);

    auto controls = Gtk::manage(new Gtk::Grid());
    controls->set_row_spacing(4);
    controls->set_column_spacing(6);
    /* Stacked at the image's top with the slack left below it, as win32 has
     * them, rather than spread down the whole height of the preview. */
    controls->set_valign(Gtk::ALIGN_START);
    int row = 0;
    controls->attach(*Gtk::manage(new Gtk::Label(_("Zoom:"), Gtk::ALIGN_START)), 0, row, 1, 1);
    S9xFillZoomCombo(zoom_combo, pref.zoom);
    screen_view.set_zoom(std::clamp(pref.zoom, 1, 9));
    zoom_combo.signal_changed().connect([this] {
        const int index = zoom_combo.get_active_row_number();
        if (index >= 0)
        {
            screen_view.set_zoom(index + 1);
            S9xViewerPref(S9X_VIEWER_SPRITE).zoom = index + 1;
        }
    });
    controls->attach(zoom_combo, 1, row++, 1, 1);

    auto_update_check.set_active(true);
    auto_update_check.signal_toggled().connect(
        [this] { set_auto_update(auto_update_check.get_active()); });
    controls->attach(auto_update_check, 0, row++, 2, 1);

    refresh_button.signal_clicked().connect([this] {
        take_frame();
        refresh();
    });
    controls->attach(refresh_button, 0, row++, 2, 1);

    controls->attach(*Gtk::manage(new Gtk::Label(_("Rate:"), Gtk::ALIGN_START)), 0, row, 1, 1);
    // The SNES rewrites OAM every frame: a slower rate makes the numbers readable.
    S9xFillRateCombo(rate_combo, pref.rate_ms);
    set_rate(S9xRateFromCombo(rate_combo));
    rate_combo.signal_changed().connect([this] {
        const int rate = S9xRateFromCombo(rate_combo);
        S9xViewerPref(S9X_VIEWER_SPRITE).rate_ms = rate;
        set_rate(rate);
    });
    controls->attach(rate_combo, 1, row++, 1, 1);
    preview_box->pack_end(*controls, Gtk::PACK_SHRINK);
    preview_frame->add(*preview_box);
    side.pack_start(*preview_frame, Gtk::PACK_SHRINK);

    outline_check.set_active(show_outline);
    outline_check.signal_toggled().connect([this] {
        show_outline = S9xViewerPref(S9X_VIEWER_SPRITE).overlay = outline_check.get_active();
        draw_screen();
    });
    side.pack_start(outline_check, Gtk::PACK_SHRINK);

    auto background_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
    background_row->pack_start(*Gtk::manage(new Gtk::Label(_("Background:"))), Gtk::PACK_SHRINK);
    for (int i = 0; i < pv::kSpriteBackgroundCount; i++)
    {
        const char *name = pv::sprite_background_name(i);
        if (name)
            background_combo.append(_(name));
        else
            background_combo.append(Glib::ustring::compose(_("Sprite Palette %1"),
                                                           i - pv::kBackgroundPalette0));
    }
    background_combo.set_active(background);
    background_combo.signal_changed().connect([this] {
        const int index = background_combo.get_active_row_number();
        if (index < 0)
            return;
        background = S9xViewerPref(S9X_VIEWER_SPRITE).background = index;
        draw_screen();
        draw_preview();
    });
    background_row->pack_start(background_combo, Gtk::PACK_EXPAND_WIDGET);
    side.pack_start(*background_row, Gtk::PACK_SHRINK);

    auto first_sprite_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
    first_sprite_row->pack_start(*Gtk::manage(new Gtk::Label(_("First Sprite:"))),
                                 Gtk::PACK_SHRINK);
    first_sprite_row->pack_start(first_sprite_label, Gtk::PACK_SHRINK);
    side.pack_start(*first_sprite_row, Gtk::PACK_SHRINK);

    auto priority_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
    priority_row->pack_start(*Gtk::manage(new Gtk::Label(_("Priority:"))), Gtk::PACK_SHRINK);
    for (int i = 0; i < 4; i++)
    {
        priority_checks[i].set_label(std::to_string(i));
        priority_checks[i].set_active(true);
        priority_checks[i].signal_toggled().connect([this] {
            priorities = 0;
            for (int p = 0; p < 4; p++)
                if (priority_checks[p].get_active())
                    priorities |= 1u << p;
            draw_screen();
        });
        priority_row->pack_start(priority_checks[i], Gtk::PACK_SHRINK);
    }
    side.pack_start(*priority_row, Gtk::PACK_SHRINK);

    details_label.set_xalign(0.0f);
    details_label.set_yalign(0.0f);
    details_label.set_selectable(true);
    side.pack_start(details_label, Gtk::PACK_SHRINK);

    side.set_size_request(380, -1);
    bottom.pack_start(side, Gtk::PACK_SHRINK);
    outer.pack_start(bottom, Gtk::PACK_EXPAND_WIDGET);
    outer.set_border_width(6);

    /* The list's menu: the visibility bulk actions plus the export, as on
     * win32's list context menu. */
    auto add_item = [](Gtk::Menu &menu, const char *label, const std::function<void()> &action) {
        auto item = Gtk::manage(new Gtk::MenuItem(label, true));
        item->signal_activate().connect(action);
        menu.append(*item);
    };
    add_item(list_menu, _("Toggle Visibility"), [this] {
        for (int index : selected_sprites())
            visible[index] = !visible[index];
        apply_visibility_to_list();
        draw_screen();
    });
    add_item(list_menu, _("Show Only Selected Objects"), [this] {
        const std::vector<int> indices = selected_sprites();
        for (bool &shown : visible)
            shown = false;
        for (int index : indices)
            visible[index] = true;
        apply_visibility_to_list();
        draw_screen();
    });
    add_item(list_menu, _("Show All Objects"), [this] {
        for (bool &shown : visible)
            shown = true;
        apply_visibility_to_list();
        draw_screen();
    });
    list_menu.append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
    add_item(list_menu, _("Bring to Front"), [this] { set_draw_order(1); });
    add_item(list_menu, _("Send to Back"), [this] { set_draw_order(-1); });
    add_item(list_menu, _("Normal Draw Order"), [this] { set_draw_order(0); });
    list_menu.append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
    add_item(list_menu, _("Export Selected to PNG..."), [this] { export_selected(); });
    list_menu.attach_to_widget(*this);
    list_menu.show_all();

    add_item(image_menu, _("Export to PNG..."), [this] {
        if (image_menu_is_screen)
            screen_view.export_picture();
        else
            export_preview();
    });
    add_item(image_menu, _("Copy to Clipboard"), [this] {
        if (image_menu_is_screen)
            screen_view.copy_picture();
        else
            copy_preview();
    });
    image_menu.attach_to_widget(*this);
    image_menu.show_all();

    add(outer);

    signal_delete_event().connect([this](GdkEventAny *) -> bool {
        S9xToolWindowsCloseWindow(this);
        return true;
    });

    S9xToolTip(list, _("Every sprite in OAM. Untick one to hide it on the screen above. Right-click: show only the selected, show all, bring to front, send to back, export."));
    S9xToolTip(preview, _("The selected sprite, fitted to the box."));
    S9xToolTip(zoom_combo, _("Zoom of the screen picture."));
    S9xToolTip(auto_update_check, S9xViewerTipText(S9X_TIP_AUTO_UPDATE));
    S9xToolTip(refresh_button, S9xViewerTipText(S9X_TIP_REFRESH));
    S9xToolTip(rate_combo, S9xViewerTipText(S9X_TIP_RATE));
    S9xToolTip(outline_check, _("Outline the 256x224 area the TV shows. Sprites outside it are off screen."));
    S9xToolTip(background_combo, _("What shows behind the sprites: see-through, a palette's first color, or a key color."));
    S9xToolTip(priority_checks[0], _("Show the sprites of priority 0 (furthest back)."));
    S9xToolTip(priority_checks[1], _("Show the sprites of priority 1."));
    S9xToolTip(priority_checks[2], _("Show the sprites of priority 2."));
    S9xToolTip(priority_checks[3], _("Show the sprites of priority 3 (furthest front)."));
    outer.show_all();   // the window itself is shown by gtk_tool_windows.cpp
    refresh();
    list.get_selection()->select(store->children().begin());
}

void Snes9xSpriteViewer::refresh()
{
    S9xViewFrozenScope scope(frozen_view());
    pv::snapshot_oam(oam);

    update_list();
    first_sprite_label.set_text(std::to_string(oam.first_sprite));
    draw_screen();
    draw_preview();
}

void Snes9xSpriteViewer::update_list()
{
    updating_list = true;
    int i = 0;
    for (auto row : store->children())
    {
        const pv::Sprite &sprite = oam.sprites[i];
        int width, height;
        pv::sprite_size(oam.size_select, sprite.large, &width, &height);

        row[columns.size] = Glib::ustring::compose("%1x%2", width, height);
        row[columns.x] = (int)sprite.x;
        row[columns.y] = (int)sprite.y;
        row[columns.character] = hex3(sprite.name);
        row[columns.priority] = (int)sprite.priority;
        row[columns.palette] = (int)sprite.palette;
        row[columns.flags] = flags_text(sprite);
        row[columns.order] = draw_order[i] > 0 ? _("front") : draw_order[i] < 0 ? _("back") : "";
        i++;
    }
    updating_list = false;
}

void Snes9xSpriteViewer::apply_visibility_to_list()
{
    updating_list = true;
    int i = 0;
    for (auto row : store->children())
        row[columns.visible] = visible[i++];
    updating_list = false;
}

/* The selected objects drawn over (+1) or under (-1) the rest of the Screen view. */
void Snes9xSpriteViewer::set_draw_order(int8_t value)
{
    for (int index : selected_sprites())
        draw_order[index] = value;
    update_list();
    draw_screen();
}

void Snes9xSpriteViewer::draw_screen()
{
    S9xViewFrozenScope scope(frozen_view());
    pv::render_sprite_screen(oam, visible, background, show_outline, false, screen_picture,
                             priorities, draw_order);

    pv::Pixel palette[256];
    pv::snapshot_palette(palette);
    screen_view.set_background(pv::sprite_background_color(background, palette));
    screen_view.set_image(screen_picture);
}

void Snes9xSpriteViewer::draw_preview()
{
    S9xViewFrozenScope scope(frozen_view());
    if (selected < 0 || selected >= 128)
    {
        details_label.set_text("");
        preview.set_image(pv::Image());
        return;
    }

    pv::render_sprite(oam, selected, preview_picture, background, false);

    pv::Pixel palette[256];
    pv::snapshot_palette(palette);
    preview.set_background(pv::sprite_background_color(background, palette));
    preview.set_image(preview_picture);

    const pv::Sprite &sprite = oam.sprites[selected];
    int width, height;
    pv::sprite_size(oam.size_select, sprite.large, &width, &height);
    details_label.set_text(Glib::ustring::compose(
        _("Sprite #%1\nsize %2x%3\npos (%4,%5)\ntile %6\npal %7  pri %8\nflags %9"), selected,
        width, height, (int)sprite.x, (int)sprite.y, hex3(sprite.name), (int)sprite.palette,
        (int)sprite.priority, flags_text(sprite)));
}

std::vector<int> Snes9xSpriteViewer::selected_sprites() const
{
    std::vector<int> indices;
    for (const auto &path : list.get_selection()->get_selected_rows())
    {
        auto row = *store->get_iter(path);
        const int index = row[columns.index];
        if (index >= 0 && index < 128)
            indices.push_back(index);
    }
    return indices;
}

bool Snes9xSpriteViewer::on_list_button_press(GdkEventButton *event)
{
    if (event->type != GDK_BUTTON_PRESS || event->button != 3)
        return false;

    /* Right-clicking outside the selection moves it there first, so the menu
     * always acts on what the user is pointing at. */
    Gtk::TreeModel::Path path;
    if (list.get_path_at_pos((int)event->x, (int)event->y, path) &&
        !list.get_selection()->is_selected(path))
    {
        list.get_selection()->unselect_all();
        list.get_selection()->select(path);
    }

    list_menu.popup_at_pointer((GdkEvent *)event);
    return true;
}

void Snes9xSpriteViewer::export_selected()
{
    S9xViewFrozenScope scope(frozen_view());
    const std::vector<int> indices = selected_sprites();
    if (indices.empty())
        return;

    /* One object goes out as a PNG; a set of them as a zip of PNGs, which is
     * what win32's list context menu does. */
    if (indices.size() == 1)
    {
        pv::Image exported;
        pv::render_sprite(oam, indices[0], exported, pv::kBackgroundTransparent, true);
        export_image(exported, ("sprite_" + std::to_string(indices[0]) + ".png").c_str());
        return;
    }

    std::vector<pv::ZipBlob> entries;
    for (int index : indices)
    {
        pv::Image exported;
        pv::render_sprite(oam, index, exported, pv::kBackgroundTransparent, true);
        pv::ZipBlob blob;
        blob.name = "sprite_" + std::to_string(index) + ".png";
        if (pv::write_png_memory(exported, blob.data))
            entries.push_back(std::move(blob));
    }
    if (entries.empty())
        return;

    Gtk::Window &parent = *S9xToolWindowsDialogParent(this);
    Gtk::FileChooserDialog dialog(parent, _("Export Selected to PNG..."),
                                  Gtk::FILE_CHOOSER_ACTION_SAVE);
    dialog.add_button(_("_Cancel"), Gtk::RESPONSE_CANCEL);
    dialog.add_button(_("_Save"), Gtk::RESPONSE_ACCEPT);
    dialog.set_do_overwrite_confirmation(true);
    S9xNumberExportDialog(dialog, "sprites.zip");

    auto filter = Gtk::FileFilter::create();
    filter->set_name(_("ZIP Archive"));
    filter->add_pattern("*.zip");
    dialog.add_filter(filter);

    if (dialog.run() != Gtk::RESPONSE_ACCEPT)
        return;

    std::string filename = dialog.get_filename();
    dialog.hide();
    S9xRememberExportDir(filename);
    if (filename.size() < 4 || filename.compare(filename.size() - 4, 4, ".zip") != 0)
        filename += ".zip";

    if (!pv::write_zip(filename, entries))
        Gtk::MessageDialog(parent, _("Failed to save ZIP."), false, Gtk::MESSAGE_ERROR,
                           Gtk::BUTTONS_CLOSE, true)
            .run();
}

/* What the Screen view's Copy, Export and selection tools take: no screen
 * outline, and a transparent background stays transparent rather than becoming
 * the viewer's gray. */
void Snes9xSpriteViewer::render_screen_export(pv::Image &out)
{
    S9xViewFrozenScope scope(frozen_view());
    pv::render_sprite_screen(oam, visible, background, false, true, out, priorities, draw_order);
}

void Snes9xSpriteViewer::render_preview_export(pv::Image &out)
{
    S9xViewFrozenScope scope(frozen_view());
    pv::render_sprite(oam, selected, out, pv::kBackgroundTransparent, true);
}

void Snes9xSpriteViewer::export_preview()
{
    if (selected < 0 || selected >= 128)
        return;
    pv::Image exported;
    render_preview_export(exported);
    export_image(exported, ("sprite_" + std::to_string(selected) + ".png").c_str());
}

void Snes9xSpriteViewer::copy_preview()
{
    if (selected < 0 || selected >= 128)
        return;
    pv::Image copied;
    render_preview_export(copied);
    copy_image(copied, ("Sprite " + std::to_string(selected)).c_str());
}

// Its copies: one per place the Tool Window Manager gives it.
std::vector<std::unique_ptr<Snes9xSpriteViewer>> sprite_viewers;

} // namespace

Gtk::Window *S9xCreateSpriteViewer()
{
    sprite_viewers.push_back(std::make_unique<Snes9xSpriteViewer>());
    return sprite_viewers.back().get();
}

void S9xCloseSpriteViewer(Gtk::Window *window)
{
    S9xCloseToolCopy(sprite_viewers, window);
}

void S9xCloseSpriteViewers()
{
    S9xCloseToolCopies(sprite_viewers);
}
