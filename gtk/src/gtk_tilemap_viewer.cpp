/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "gtk_ppu_viewer.h"
#include "gtk_layer_stack_list.h"
#include "gtk_s9x.h"
#include "gtk_tool_windows.h"

#include "snes9x.h"
#include "memmap.h"
#include "ppu.h"
#include "common/video/viewer_source.hpp"

#include <algorithm>
#include <memory>

namespace pv = ppuviewer;

namespace
{

std::string hex16(uint32_t value)
{
    char buffer[16];
    snprintf(buffer, sizeof(buffer), "0x%04X", value & 0xFFFF);
    return buffer;
}

/* The grid over the layer stack, the same grey ppuviewer draws. */
void draw_grid(pv::Image &image, int cell)
{
    for (int y = 0; y < image.height; y++)
        for (int x = 0; x < image.width; x++)
            if (!(x % cell) || !(y % cell))
                image.row(y)[x] = 0x80808080u;
}

/* Tools > SNES Tilemap Viewer, as win32's CTilemapViewerDlg offers
 * it: one background layer drawn whole, either as the PPU has it set up or
 * as a screen mode, map and character addresses the user names instead. */
class Snes9xTilemapViewer : public PPUViewerWindow
{
  public:
    Snes9xTilemapViewer();

  protected:
    void refresh() override;

  private:
    void apply_enabled_state();
    void seed_automatic_fields(const pv::TilemapInfo &info);
    void read_override_fields();
    int current_mode() const;
    int render_stack(pv::Image &out, bool for_export);
    void rerender();
    void render_export(pv::Image &out);
    void show_canvas_menu(GdkEventButton *event);

    pv::TilemapViewerState state;
    pv::Image picture;
    bool syncing = false;
    bool stack = false; // Layer stack: every layer, in `order`
    layerstack::Order order{ layerstack::kSnesRowCount };
    layerstack::Canvas stack_canvas;
    pv::Pixel stack_fill = 0xFF000000u; // the stack's background on screen

    // The bar between the panel and the map narrows the panel, to nothing if dragged that far.
    Gtk::Paned outer{ Gtk::ORIENTATION_HORIZONTAL };
    Gtk::ScrolledWindow side_scroller;
    Gtk::Box side{ Gtk::ORIENTATION_VERTICAL, 6 };
    Gtk::ComboBoxText zoom_combo;
    Gtk::CheckButton grid_check{ _("Show Grid") };
    Gtk::ComboBoxText background_combo;
    Gtk::CheckButton auto_update_check{ _("Auto update") };
    Gtk::Button refresh_button{ _("Refresh") };
    Gtk::ComboBoxText rate_combo;
    Gtk::CheckButton custom_mode_check{ _("Custom Screen Mode") };
    Gtk::SpinButton mode_spin;
    Gtk::RadioButton bg_radios[4];
    Gtk::CheckButton override_check{ _("Override Tilemap") };
    Gtk::ComboBoxText bit_depth_combo;
    Gtk::ComboBoxText map_size_combo;
    Gtk::ComboBoxText tile_size_combo;
    Gtk::Entry map_address_entry;
    Gtk::Entry tile_address_entry;
    Gtk::CheckButton low_check{ _("Low") };
    Gtk::CheckButton high_check{ _("High") };
    Gtk::CheckButton stack_check{ _("Layer stack (drag to reorder)") };
    PPULayerStackList stack_list{ order, layerstack::kProfileSnes };
    Gtk::Label info_label;
    PPUImageArea canvas;
    Gtk::ScrolledWindow scroller;
    Gtk::Menu canvas_menu;
};

Snes9xTilemapViewer::Snes9xTilemapViewer()
    : PPUViewerWindow(_("SNES Tilemap Viewer"))
{
    set_default_size(740, 580);
    S9xViewerPrefs &pref = S9xViewerPref(S9X_VIEWER_TILEMAP);

    auto top_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
    top_row->pack_start(*Gtk::manage(new Gtk::Label(_("Zoom:"))), Gtk::PACK_SHRINK);
    S9xFillZoomCombo(zoom_combo, pref.zoom);
    canvas.set_zoom(std::clamp(pref.zoom, 1, 9));
    zoom_combo.signal_changed().connect([this] {
        const int index = zoom_combo.get_active_row_number();
        if (index >= 0)
        {
            canvas.set_zoom(index + 1);
            S9xViewerPref(S9X_VIEWER_TILEMAP).zoom = index + 1;
        }
    });
    top_row->pack_start(zoom_combo, Gtk::PACK_SHRINK);
    state.show_grid = pref.grid;
    grid_check.set_active(state.show_grid);
    grid_check.signal_toggled().connect([this] {
        state.show_grid = S9xViewerPref(S9X_VIEWER_TILEMAP).grid = grid_check.get_active();
        rerender();
    });
    top_row->pack_start(grid_check, Gtk::PACK_SHRINK);
    side.pack_start(*top_row, Gtk::PACK_SHRINK);

    auto background_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
    background_row->pack_start(*Gtk::manage(new Gtk::Label(_("Background:"))), Gtk::PACK_SHRINK);
    for (int i = 0; i < pv::kTilemapBackgroundCount; i++)
        background_combo.append(_(pv::tilemap_background_name(i)));
    if (pref.background >= 0 && pref.background < pv::kTilemapBackgroundCount)
        state.background = pref.background;
    background_combo.set_active(state.background);
    background_combo.signal_changed().connect([this] {
        const int index = background_combo.get_active_row_number();
        if (index < 0)
            return;
        state.background = S9xViewerPref(S9X_VIEWER_TILEMAP).background = index;
        rerender();
    });
    background_row->pack_start(background_combo, Gtk::PACK_EXPAND_WIDGET);
    side.pack_start(*background_row, Gtk::PACK_SHRINK);

    auto update_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
    auto_update_check.set_active(true);
    auto_update_check.signal_toggled().connect(
        [this] { set_auto_update(auto_update_check.get_active()); });
    update_row->pack_start(auto_update_check, Gtk::PACK_SHRINK);
    refresh_button.signal_clicked().connect([this] {
        take_frame();
        refresh();
    });
    update_row->pack_start(refresh_button, Gtk::PACK_SHRINK);
    side.pack_start(*update_row, Gtk::PACK_SHRINK);

    auto rate_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
    rate_row->pack_start(*Gtk::manage(new Gtk::Label(_("Rate:"))), Gtk::PACK_SHRINK);
    S9xFillRateCombo(rate_combo, pref.rate_ms);
    set_rate(S9xRateFromCombo(rate_combo));
    rate_combo.signal_changed().connect([this] {
        const int rate = S9xRateFromCombo(rate_combo);
        S9xViewerPref(S9X_VIEWER_TILEMAP).rate_ms = rate;
        set_rate(rate);
    });
    rate_row->pack_start(rate_combo, Gtk::PACK_SHRINK);
    side.pack_start(*rate_row, Gtk::PACK_SHRINK);

    custom_mode_check.signal_toggled().connect([this] {
        state.custom_screen_mode = custom_mode_check.get_active();
        if (state.custom_screen_mode)
            state.custom_mode = mode_spin.get_value_as_int();
        apply_enabled_state();
        rerender();
    });
    side.pack_start(custom_mode_check, Gtk::PACK_SHRINK);

    auto mode_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
    mode_row->pack_start(*Gtk::manage(new Gtk::Label(_("Mode:"))), Gtk::PACK_SHRINK);
    mode_spin.set_adjustment(Gtk::Adjustment::create(state.custom_mode, 0, 7, 1, 1));
    mode_spin.signal_value_changed().connect([this] {
        if (syncing || !state.custom_screen_mode)
            return;
        state.custom_mode = mode_spin.get_value_as_int();
        rerender();
    });
    mode_row->pack_start(mode_spin, Gtk::PACK_SHRINK);
    side.pack_start(*mode_row, Gtk::PACK_SHRINK);

    auto bg_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 4));
    bg_row->pack_start(*Gtk::manage(new Gtk::Label(_("BG:"))), Gtk::PACK_SHRINK);
    for (int i = 0; i < 4; i++)
    {
        bg_radios[i].set_label(std::to_string(i + 1));
        if (i > 0)
            bg_radios[i].join_group(bg_radios[0]);
        bg_radios[i].signal_toggled().connect([this, i] {
            if (!bg_radios[i].get_active())
                return;
            state.bg = i;
            rerender();
        });
        bg_row->pack_start(bg_radios[i], Gtk::PACK_SHRINK);
    }
    bg_radios[0].set_active(true);
    side.pack_start(*bg_row, Gtk::PACK_SHRINK);

    override_check.signal_toggled().connect([this] {
        state.override_tilemap = override_check.get_active();
        if (state.override_tilemap)
            read_override_fields();
        apply_enabled_state();
        rerender();
    });
    side.pack_start(override_check, Gtk::PACK_SHRINK);

    auto form = Gtk::manage(new Gtk::Grid());
    form->set_row_spacing(4);
    form->set_column_spacing(6);
    int row = 0;

    auto on_override_changed = [this] {
        if (syncing || !state.override_tilemap)
            return;
        read_override_fields();
        rerender();
    };

    form->attach(*Gtk::manage(new Gtk::Label(_("Bit Depth:"), Gtk::ALIGN_START)), 0, row, 1, 1);
    bit_depth_combo.append(_("2bpp"));
    bit_depth_combo.append(_("4bpp"));
    bit_depth_combo.append(_("8bpp"));
    bit_depth_combo.append(_("Mode 7"));
    bit_depth_combo.set_active(state.override_bit_depth);
    bit_depth_combo.signal_changed().connect(on_override_changed);
    form->attach(bit_depth_combo, 1, row++, 1, 1);

    form->attach(*Gtk::manage(new Gtk::Label(_("Map Size:"), Gtk::ALIGN_START)), 0, row, 1, 1);
    for (const char *size : { "32x32", "64x32", "32x64", "64x64" })
        map_size_combo.append(size);
    map_size_combo.set_active(0);
    map_size_combo.signal_changed().connect(on_override_changed);
    form->attach(map_size_combo, 1, row++, 1, 1);

    form->attach(*Gtk::manage(new Gtk::Label(_("Map Addr:"), Gtk::ALIGN_START)), 0, row, 1, 1);
    map_address_entry.set_text("0x0000");
    map_address_entry.set_width_chars(8);
    map_address_entry.signal_changed().connect(on_override_changed);
    form->attach(map_address_entry, 1, row++, 1, 1);

    form->attach(*Gtk::manage(new Gtk::Label(_("Tile Size:"), Gtk::ALIGN_START)), 0, row, 1, 1);
    for (const char *size : { "8x8", "16x16" })
        tile_size_combo.append(size);
    tile_size_combo.set_active(0);
    tile_size_combo.signal_changed().connect(on_override_changed);
    form->attach(tile_size_combo, 1, row++, 1, 1);

    form->attach(*Gtk::manage(new Gtk::Label(_("Tile Addr:"), Gtk::ALIGN_START)), 0, row, 1, 1);
    tile_address_entry.set_text("0x0000");
    tile_address_entry.set_width_chars(8);
    tile_address_entry.signal_changed().connect(on_override_changed);
    form->attach(tile_address_entry, 1, row++, 1, 1);

    side.pack_start(*form, Gtk::PACK_SHRINK);

    auto priority_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
    priority_row->pack_start(*Gtk::manage(new Gtk::Label(_("Priority:"))), Gtk::PACK_SHRINK);
    low_check.set_active(state.show_low);
    high_check.set_active(state.show_high);
    auto on_priority_changed = [this] {
        state.show_low = low_check.get_active();
        state.show_high = high_check.get_active();
        rerender();
    };
    low_check.signal_toggled().connect(on_priority_changed);
    high_check.signal_toggled().connect(on_priority_changed);
    priority_row->pack_start(low_check, Gtk::PACK_SHRINK);
    priority_row->pack_start(high_check, Gtk::PACK_SHRINK);
    side.pack_start(*priority_row, Gtk::PACK_SHRINK);

    stack = pref.stack;
    stack_check.set_active(stack);
    stack_check.signal_toggled().connect([this] {
        stack = S9xViewerPref(S9X_VIEWER_TILEMAP).stack = stack_check.get_active();
        apply_enabled_state();
        rerender();
    });
    side.pack_start(stack_check, Gtk::PACK_SHRINK);
    stack_list.signal_changed.connect([this] { rerender(); });
    stack_list.set_copy_highlighted(pref.copy_highlighted);
    stack_list.signal_copy_highlighted_changed.connect([this] {
        S9xViewerPref(S9X_VIEWER_TILEMAP).copy_highlighted = stack_list.copy_highlighted();
    });
    side.pack_start(stack_list, Gtk::PACK_SHRINK);

    info_label.set_xalign(0.0f);
    info_label.set_yalign(0.0f);
    info_label.set_selectable(true);
    side.pack_start(info_label, Gtk::PACK_SHRINK);

    side.set_size_request(280, -1);
    side.set_margin_end(8);
    outer.set_border_width(6);
    // Clipped, not scrolled, across: the bar can take the panel down to nothing.
    side_scroller.set_policy(Gtk::POLICY_EXTERNAL, Gtk::POLICY_AUTOMATIC);
    side_scroller.set_propagate_natural_width(true);
    side_scroller.add(side);
    outer.pack1(side_scroller, false, true);
    if (pref.panel_width >= 0)
        outer.set_position(pref.panel_width);
    // Kept when the user moves the bar (set from the config or by GTK itself: not mapped or not set).
    outer.property_position().signal_changed().connect([this] {
        if (outer.get_mapped() && outer.property_position_set())
            S9xViewerPref(S9X_VIEWER_TILEMAP).panel_width = outer.get_position();
    });
    // A double-click on the bar brings the whole panel back, as on win32.
    outer.signal_button_press_event().connect([this](GdkEventButton *event) {
        auto handle = outer.get_handle_window();
        if (event->type != GDK_2BUTTON_PRESS || event->button != 1 || !handle || event->window != handle->gobj())
            return false;
        outer.property_position_set() = false;
        S9xViewerPref(S9X_VIEWER_TILEMAP).panel_width = -1;
        return true;
    }, false);

    auto canvas_frame = Gtk::manage(new Gtk::Frame(_("Tilemap")));
    canvas.signal_menu_requested.connect(
        sigc::mem_fun(*this, &Snes9xTilemapViewer::show_canvas_menu));
    scroller.add(canvas);
    scroller.set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
    canvas_frame->add(canvas.attach_tools(*this, scroller, zoom_combo,
                                          [this](pv::Image &out) { render_export(out); },
                                          "Tilemap Viewer", "tilemap.png"));
    outer.pack2(*canvas_frame, true, false);

    auto export_item = Gtk::manage(new Gtk::MenuItem(_("Export to PNG..."), true));
    export_item->signal_activate().connect([this] { canvas.export_picture(); });
    canvas_menu.append(*export_item);
    auto copy_item = Gtk::manage(new Gtk::MenuItem(_("Copy to Clipboard"), true));
    copy_item->signal_activate().connect([this] { canvas.copy_picture(); });
    canvas_menu.append(*copy_item);
    canvas_menu.attach_to_widget(*this);
    canvas_menu.show_all();

    add(outer);

    signal_delete_event().connect([this](GdkEventAny *) -> bool {
        S9xToolWindowsCloseWindow(this);
        return true;
    });

    S9xToolTip(zoom_combo, S9xViewerTipText(S9X_TIP_ZOOM));
    S9xToolTip(grid_check, S9xViewerTipText(S9X_TIP_GRID_COPY));
    S9xToolTip(auto_update_check, S9xViewerTipText(S9X_TIP_AUTO_UPDATE));
    S9xToolTip(refresh_button, S9xViewerTipText(S9X_TIP_REFRESH));
    S9xToolTip(rate_combo, S9xViewerTipText(S9X_TIP_RATE));
    S9xToolTip(stack_check, S9xViewerTipText(S9X_TIP_STACK));
    S9xToolTip(background_combo, _("What shows where no tile has a pixel: the game's backdrop color, or a key color. Transparent exports as see-through PNG pixels."));
    S9xToolTip(custom_mode_check, _("Draw the map in a screen mode (0-7) of your choice instead of the game's."));
    S9xToolTip(mode_spin, _("The screen mode to draw with, 0-7."));
    S9xToolTip(bg_radios[0], _("Show background layer 1. In the Layer stack, the layer whose map and scroll the picture follows."));
    S9xToolTip(bg_radios[1], _("Show background layer 2. In the Layer stack, the layer whose map and scroll the picture follows."));
    S9xToolTip(bg_radios[2], _("Show background layer 3. In the Layer stack, the layer whose map and scroll the picture follows."));
    S9xToolTip(bg_radios[3], _("Show background layer 4. In the Layer stack, the layer whose map and scroll the picture follows."));
    S9xToolTip(override_check, _("Read the map from settings of your own instead of the layer's registers: depth, map size and address, tile size and address."));
    S9xToolTip(bit_depth_combo, _("Bits per pixel of the tiles."));
    S9xToolTip(map_size_combo, _("The map's size in tiles."));
    S9xToolTip(map_address_entry, _("Where the map starts in VRAM, in hex."));
    S9xToolTip(tile_size_combo, _("8x8 or 16x16 tiles."));
    S9xToolTip(tile_address_entry, _("Where the tiles start in VRAM, in hex."));
    S9xToolTip(low_check, _("Show the tiles drawn behind (priority bit clear)."));
    S9xToolTip(high_check, _("Show the tiles drawn in front (priority bit set)."));

    apply_enabled_state();
    outer.show_all();   // the window itself is shown by gtk_tool_windows.cpp
    refresh();
}

void Snes9xTilemapViewer::apply_enabled_state()
{
    mode_spin.set_sensitive(state.custom_screen_mode);
    for (Gtk::Widget *widget : { (Gtk::Widget *)&bit_depth_combo, (Gtk::Widget *)&map_size_combo,
                                 (Gtk::Widget *)&map_address_entry,
                                 (Gtk::Widget *)&tile_size_combo,
                                 (Gtk::Widget *)&tile_address_entry })
        widget->set_sensitive(state.override_tilemap && !stack);

    // The stack draws every layer from the registers: no override or filter.
    override_check.set_sensitive(!stack);
    low_check.set_sensitive(!stack);
    high_check.set_sensitive(!stack);
    stack_list.set_sensitive(stack);
}

void Snes9xTilemapViewer::read_override_fields()
{
    state.override_bit_depth = bit_depth_combo.get_active_row_number();
    state.override_map_size = map_size_combo.get_active_row_number();
    state.override_tile_size = tile_size_combo.get_active_row_number();

    uint32_t value;
    if (pv::parse_hex(map_address_entry.get_text(), &value))
        state.override_map_address = value & 0xFFFF;
    if (pv::parse_hex(tile_address_entry.get_text(), &value))
        state.override_tile_address = value & 0xFFFF;
}

/* While the override is off the fields show what the PPU actually has, so
 * turning it on starts from the live configuration rather than from zero. */
void Snes9xTilemapViewer::seed_automatic_fields(const pv::TilemapInfo &info)
{
    syncing = true;
    if (!state.custom_screen_mode)
        mode_spin.set_value(info.mode);
    if (!state.override_tilemap)
    {
        bit_depth_combo.set_active(info.mode7 ? pv::kTilemapMode7
                                              : pv::tilemap_bit_depth_index(info.bpp));
        map_size_combo.set_active((info.width_tiles == 64 ? 1 : 0) |
                                  (info.height_tiles == 64 ? 2 : 0));
        tile_size_combo.set_active(info.tile_size == 16 ? 1 : 0);
        map_address_entry.set_text(hex16(info.map_address));
        tile_address_entry.set_text(hex16(info.tile_address));
    }
    syncing = false;
}

int Snes9xTilemapViewer::current_mode() const
{
    return state.custom_screen_mode ? (state.custom_mode & 7) : (S9xViewPPU().BGMode & 7);
}

/* Every layer in the user's order, in the selected BG's map space; returns
 * the BG whose map it used. */
int Snes9xTilemapViewer::render_stack(pv::Image &out, bool for_export)
{
    pv::Pixel palette[256];
    pv::snapshot_palette(palette);

    layerstack::SnesParams params;
    params.mode = current_mode();
    params.base_bg = state.bg;
    params.palette = palette;
    params.background = pv::tilemap_background_color(state.background, palette, for_export);
    stack_fill = pv::tilemap_background_color(state.background, palette, false);
    const int base = for_export && stack_list.copy_highlighted()
                         ? layerstack::render_snes(params, stack_list.highlighted_order(), stack_canvas)
                         : layerstack::render_snes(params, order, stack_canvas);

    out.width = stack_canvas.width;
    out.height = stack_canvas.height;
    out.pixels.swap(stack_canvas.pixels);
    return base;
}

void Snes9xTilemapViewer::rerender()
{
    S9xViewFrozenScope scope(frozen_view());
    const int mode = current_mode();
    stack_list.sync(layerstack::snes_hardware_rows(mode), layerstack::snes_row_name, mode);
    if (stack)
    {
        const int base = render_stack(picture, false);
        const int cell = (mode == 7 || !S9xViewPPU().BG[base].BGSize) ? 8 : 16;
        canvas.set_grid_cell(cell);
        if (state.show_grid)
            draw_grid(picture, cell);
        canvas.set_background(stack_fill);   // around the map too
        canvas.set_image(picture);
        seed_automatic_fields(pv::resolve_tilemap(state));

        if (mode == 7)
            info_label.set_text(Glib::ustring::compose(_("Layer stack  Mode 7\n%1x%2 px"),
                                                       picture.width, picture.height));
        else
            info_label.set_text(Glib::ustring::compose(
                _("Layer stack  Mode %1\nBG%2 map  %3x%4 px\nScroll %5,%6"), mode, base + 1,
                picture.width, picture.height, S9xViewPPU().BG[base].HOffset & 0x3FF,
                S9xViewPPU().BG[base].VOffset & 0x3FF));
        return;
    }

    pv::TilemapInfo info;
    canvas.set_background(pv::render_tilemap(state, picture, &info));   // around the map too

    canvas.set_grid_cell(info.mode7 ? 8 : info.tile_size);
    canvas.set_image(picture);
    seed_automatic_fields(info);

    if (!info.valid)
    {
        info_label.set_text(Glib::ustring::compose(_("BG%1 not valid in mode %2"), info.bg + 1,
                                                   info.mode));
        return;
    }
    if (info.mode7)
    {
        info_label.set_text(_("Mode 7  128x128  8bpp"));
        return;
    }
    info_label.set_text(Glib::ustring::compose(
        _("Mode %1  BG%2  %3bpp\n%4x%5 tiles  %6x%7 px\nMap @ %8\nTiles @ %9"), info.mode,
        info.bg + 1, info.bpp, info.width_tiles, info.height_tiles,
        info.width_tiles * info.tile_size, info.height_tiles * info.tile_size,
        hex16(info.map_address), hex16(info.tile_address)));
}

void Snes9xTilemapViewer::refresh()
{
    rerender();
}

/* What Export and Copy take: as in the Tile Viewer, the grid overlay stays
 * out, and a Transparent background comes out as alpha 0. */
void Snes9xTilemapViewer::render_export(pv::Image &out)
{
    S9xViewFrozenScope scope(frozen_view());
    if (stack)
    {
        render_stack(out, true);
        return;
    }
    pv::TilemapViewerState without_grid = state;
    without_grid.show_grid = false;
    pv::render_tilemap(without_grid, out, nullptr, true);
}

void Snes9xTilemapViewer::show_canvas_menu(GdkEventButton *event)
{
    canvas_menu.popup_at_pointer((GdkEvent *)event);
}

// Its copies: one per place the Tool Window Manager gives it.
std::vector<std::unique_ptr<Snes9xTilemapViewer>> tilemap_viewers;

} // namespace

Gtk::Window *S9xCreateTilemapViewer()
{
    tilemap_viewers.push_back(std::make_unique<Snes9xTilemapViewer>());
    return tilemap_viewers.back().get();
}

void S9xCloseTilemapViewer(Gtk::Window *window)
{
    S9xCloseToolCopy(tilemap_viewers, window);
}

void S9xCloseTilemapViewers()
{
    S9xCloseToolCopies(tilemap_viewers);
}
