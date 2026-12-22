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

namespace pv = ppuviewer;

namespace
{

std::string hex(uint32_t value, int digits)
{
    char buffer[16];
    snprintf(buffer, sizeof(buffer), "0x%0*X", digits, value);
    return buffer;
}

/* Tools > SNES Tile Viewer, as win32's CVRAMViewerDlg offers it:
 * decode any of the tile sources at 2/4/8bpp or Mode 7, at a chosen address,
 * width and object layout, through CGRAM or a grayscale ramp. The palette
 * strip picks the colour block, and the base-address readout jumps to what
 * the PPU is currently pointing each layer at. */
class Snes9xTileViewer : public PPUViewerWindow
{
  public:
    Snes9xTileViewer();

  protected:
    void refresh() override;

  private:
    void show_address();
    void show_tile_info();
    void rerender();
    void goto_base_address(int which);
    void render_export(pv::Image &out);
    void show_canvas_menu(GdkEventButton *event);

    pv::TileViewerState state;
    pv::Image picture;
    int selected_tile = -1;
    bool syncing = false;

    Gtk::Box outer{ Gtk::ORIENTATION_HORIZONTAL, 8 };
    Gtk::Box side{ Gtk::ORIENTATION_VERTICAL, 6 };
    Gtk::ComboBoxText zoom_combo;
    Gtk::CheckButton grid_check{ _("Show Grid") };
    Gtk::CheckButton auto_update_check{ _("Auto update") };
    Gtk::CheckButton cgram_check{ _("Use CGRAM") };
    Gtk::ComboBoxText background_combo;
    Gtk::Button refresh_button{ _("Refresh") };
    Gtk::ComboBoxText rate_combo;
    Gtk::ComboBoxText source_combo;
    Gtk::ComboBoxText bit_depth_combo;
    Gtk::ComboBoxText layout_combo;
    Gtk::Entry address_entry;
    std::unique_ptr<PPURepeatButton> prev_button;
    std::unique_ptr<PPURepeatButton> next_button;
    Gtk::SpinButton width_spin;
    PPUPaletteArea palette_area;
    Gtk::Entry base_entries[pv::kBaseAddressCount];
    Gtk::Label tile_info;
    PPUImageArea canvas;
    Gtk::ScrolledWindow scroller;
    Gtk::Menu canvas_menu;
};

Snes9xTileViewer::Snes9xTileViewer()
    : PPUViewerWindow(_("SNES Tile Viewer"))
{
    set_default_size(760, 620);
    const S9xViewerPrefs &pref = S9xViewerPref(S9X_VIEWER_TILE);

    auto top_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
    top_row->pack_start(*Gtk::manage(new Gtk::Label(_("Zoom:"))), Gtk::PACK_SHRINK);
    S9xFillZoomCombo(zoom_combo, pref.zoom);
    canvas.set_zoom(std::clamp(pref.zoom, 1, 9));
    zoom_combo.signal_changed().connect([this] {
        const int index = zoom_combo.get_active_row_number();
        if (index >= 0)
        {
            canvas.set_zoom(index + 1);
            S9xViewerPref(S9X_VIEWER_TILE).zoom = index + 1;
        }
    });
    top_row->pack_start(zoom_combo, Gtk::PACK_SHRINK);
    state.show_grid = pref.grid;
    grid_check.set_active(state.show_grid);
    grid_check.signal_toggled().connect([this] {
        state.show_grid = S9xViewerPref(S9X_VIEWER_TILE).grid = grid_check.get_active();
        rerender();
    });
    top_row->pack_start(grid_check, Gtk::PACK_SHRINK);
    side.pack_start(*top_row, Gtk::PACK_SHRINK);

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
        S9xViewerPref(S9X_VIEWER_TILE).rate_ms = rate;
        set_rate(rate);
    });
    rate_row->pack_start(rate_combo, Gtk::PACK_SHRINK);
    side.pack_start(*rate_row, Gtk::PACK_SHRINK);

    auto form = Gtk::manage(new Gtk::Grid());
    form->set_row_spacing(4);
    form->set_column_spacing(6);
    int row = 0;

    form->attach(*Gtk::manage(new Gtk::Label(_("Source:"), Gtk::ALIGN_START)), 0, row, 1, 1);
    for (int i = 0; i < pv::kSourceCount; i++)
        source_combo.append(_(pv::source_name(i)));
    source_combo.set_active(state.source);
    source_combo.signal_changed().connect([this] {
        const int index = source_combo.get_active_row_number();
        if (syncing || index < 0)
            return;
        state.source = index;
        state.address = 0;
        selected_tile = -1;
        show_address();
        show_tile_info();
        rerender();
    });
    form->attach(source_combo, 1, row++, 2, 1);

    form->attach(*Gtk::manage(new Gtk::Label(_("Address:"), Gtk::ALIGN_START)), 0, row, 1, 1);
    auto address_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 2));
    address_entry.set_width_chars(10);
    address_entry.signal_changed().connect([this] {
        if (syncing)
            return;
        uint32_t value;
        if (!pv::parse_hex(address_entry.get_text(), &value))
            return;
        state.address = pv::align_address(state.bit_depth,
                                          value & pv::address_mask(state.source));
        rerender();
    });
    address_row->pack_start(address_entry, Gtk::PACK_EXPAND_WIDGET);
    prev_button = std::make_unique<PPURepeatButton>("<", [this] {
        pv::step_address(state, false);
        show_address();
        rerender();
    });
    next_button = std::make_unique<PPURepeatButton>(">", [this] {
        pv::step_address(state, true);
        show_address();
        rerender();
    });
    address_row->pack_start(*prev_button, Gtk::PACK_SHRINK);
    address_row->pack_start(*next_button, Gtk::PACK_SHRINK);
    form->attach(*address_row, 1, row++, 2, 1);

    form->attach(*Gtk::manage(new Gtk::Label(_("Bit Depth:"), Gtk::ALIGN_START)), 0, row, 1, 1);
    for (int i = 0; i < pv::kBitDepthCount; i++)
        bit_depth_combo.append(_(pv::bit_depth_name(i)));
    bit_depth_combo.set_active(state.bit_depth);
    bit_depth_combo.signal_changed().connect([this] {
        const int index = bit_depth_combo.get_active_row_number();
        if (syncing || index < 0)
            return;
        state.bit_depth = index;
        selected_tile = -1;
        show_tile_info();
        rerender();
    });
    form->attach(bit_depth_combo, 1, row++, 2, 1);

    form->attach(*Gtk::manage(new Gtk::Label(_("Width:"), Gtk::ALIGN_START)), 0, row, 1, 1);
    width_spin.set_adjustment(Gtk::Adjustment::create(state.width_tiles, 8, 64, 1, 8));
    width_spin.signal_value_changed().connect([this] {
        state.width_tiles = width_spin.get_value_as_int();
        rerender();
    });
    form->attach(width_spin, 1, row++, 1, 1);

    form->attach(*Gtk::manage(new Gtk::Label(_("Layout:"), Gtk::ALIGN_START)), 0, row, 1, 1);
    for (int i = 0; i < pv::kTileLayoutCount; i++)
        layout_combo.append(_(pv::tile_layout_name(i)));
    layout_combo.set_active(state.layout);
    layout_combo.signal_changed().connect([this] {
        const int index = layout_combo.get_active_row_number();
        if (syncing || index < 0)
            return;
        state.layout = index;
        selected_tile = -1;
        show_tile_info();
        rerender();
    });
    form->attach(layout_combo, 1, row++, 2, 1);

    side.pack_start(*form, Gtk::PACK_SHRINK);

    cgram_check.set_active(state.use_cgram);
    cgram_check.signal_toggled().connect([this] {
        if (syncing)
            return;
        state.use_cgram = cgram_check.get_active();
        rerender();
    });
    side.pack_start(cgram_check, Gtk::PACK_SHRINK);

    // Where a tile has no pixel: the backdrop (colour 0) or a key colour.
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
        state.background = S9xViewerPref(S9X_VIEWER_TILE).background = index;
        rerender();
    });
    background_row->pack_start(background_combo, Gtk::PACK_EXPAND_WIDGET);
    side.pack_start(*background_row, Gtk::PACK_SHRINK);

    auto palette_frame = Gtk::manage(new Gtk::Frame(_("Palette (click to select offset)")));
    palette_area.signal_selection_changed.connect([this](int index) {
        state.palette_offset = index;
        /* Picking a colour block only means something through the real
         * palette, so this turns the grayscale ramp back off. */
        state.use_cgram = true;
        syncing = true;
        cgram_check.set_active(true);
        syncing = false;
        rerender();
    });
    palette_frame->add(palette_area);
    side.pack_start(*palette_frame, Gtk::PACK_SHRINK);

    auto base_frame = Gtk::manage(new Gtk::Frame(_("Base Tile Addresses")));
    auto base_grid = Gtk::manage(new Gtk::Grid());
    base_grid->set_row_spacing(2);
    base_grid->set_column_spacing(4);
    base_grid->set_border_width(4);
    static const char *base_labels[pv::kBaseAddressCount] = { N_("BG1:"),  N_("BG2:"),  N_("BG3:"),
                                                              N_("BG4:"),  N_("OAM1:"), N_("OAM2:") };
    static const char *const base_tips[pv::kBaseAddressCount] = {
        N_("Show BG1's tiles: jumps to its tile data and depth."),
        N_("Show BG2's tiles: jumps to its tile data and depth."),
        N_("Show BG3's tiles: jumps to its tile data and depth."),
        N_("Show BG4's tiles: jumps to its tile data and depth."),
        N_("Show the sprites' first tile table."),
        N_("Show the sprites' second tile table."),
    };
    for (int i = 0; i < pv::kBaseAddressCount; i++)
    {
        base_grid->attach(*Gtk::manage(new Gtk::Label(_(base_labels[i]), Gtk::ALIGN_START)), 0, i, 1, 1);
        base_entries[i].set_width_chars(8);
        base_entries[i].set_editable(false);
        base_grid->attach(base_entries[i], 1, i, 1, 1);
        auto button = Gtk::manage(new Gtk::Button(_("goto")));
        button->signal_clicked().connect([this, i] { goto_base_address(i); });
        S9xToolTip(*button, _(base_tips[i]));
        base_grid->attach(*button, 2, i, 1, 1);
    }
    base_frame->add(*base_grid);
    side.pack_start(*base_frame, Gtk::PACK_SHRINK);

    tile_info.set_xalign(0.0f);
    tile_info.set_yalign(0.0f);
    tile_info.set_selectable(true);
    side.pack_start(tile_info, Gtk::PACK_SHRINK);

    side.set_size_request(280, -1);
    outer.set_border_width(6);
    outer.pack_start(side, Gtk::PACK_SHRINK);

    auto canvas_frame = Gtk::manage(new Gtk::Frame(_("Tiles")));
    canvas.signal_pixel_clicked.connect([this](int x, int y) {
        const int tile = pv::tile_at_pixel(state, x, y);
        if (tile < 0)
            return;
        selected_tile = tile;
        show_tile_info();
    });
    canvas.signal_menu_requested.connect(
        sigc::mem_fun(*this, &Snes9xTileViewer::show_canvas_menu));
    scroller.add(canvas);
    scroller.set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
    canvas_frame->add(canvas.attach_tools(*this, scroller, zoom_combo,
                                          [this](pv::Image &out) { render_export(out); },
                                          "Tile Viewer", "tiles.png"));
    outer.pack_start(*canvas_frame, Gtk::PACK_EXPAND_WIDGET);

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
    S9xToolTip(source_combo, _("Where the tile bytes come from: video RAM, the CPU's address space, the cartridge's ROM or RAM, or the SA-1 / Super FX chip's bus."));
    S9xToolTip(address_entry, _("The first byte shown, in hex."));
    S9xToolTip(*prev_button, _("Back one screen of tiles; hold to keep going."));
    S9xToolTip(*next_button, _("Forward one screen of tiles; hold to keep going."));
    S9xToolTip(bit_depth_combo, _("How the bytes are read as pixels: 2, 4 or 8 bits per pixel (4, 16 or 256 colors), or Mode 7's layout. Pick the depth the layer or sprite uses."));
    S9xToolTip(width_spin, _("Tiles per row, 8 to 64."));
    S9xToolTip(layout_combo, _("Normal: tiles in memory order. 8x16 and 16x16 put the tiles of each 8x16 or 16x16 sprite together, as the PPU joins them."));
    S9xToolTip(cgram_check, _("Color the tiles with the game's palette (CGRAM). Off: shades of grey, handy when the palette is black."));
    S9xToolTip(background_combo, _("What shows where a tile has no pixel: the game's backdrop color, or a key color. Transparent exports as see-through PNG pixels."));
    S9xToolTip(palette_area, _("The game's 256 colors. Click a row to color the tiles with that palette."));

    show_address();
    outer.show_all();   // the window itself is shown by gtk_tool_windows.cpp
    refresh();
}

void Snes9xTileViewer::show_address()
{
    syncing = true;
    address_entry.set_text(hex(state.address & pv::address_mask(state.source),
                               state.source == pv::kSourceVRAM ? 4 : 6));
    syncing = false;
}

void Snes9xTileViewer::show_tile_info()
{
    if (selected_tile < 0)
    {
        tile_info.set_text("");
        return;
    }
    const int digits = state.source == pv::kSourceVRAM ? 4 : 6;
    tile_info.set_text(Glib::ustring::compose(
        _("Selected tile #%1\nAddress %2"), selected_tile,
        hex(pv::tile_address(state, selected_tile), digits)));
}

void Snes9xTileViewer::goto_base_address(int which)
{
    S9xViewFrozenScope scope(frozen_view());
    uint32_t addresses[pv::kBaseAddressCount];
    pv::base_addresses(addresses);

    state.bit_depth = pv::base_address_bit_depth(which);
    /* The base addresses name places in VRAM, wherever the view was pointed. */
    state.source = pv::kSourceVRAM;
    state.address = pv::align_address(state.bit_depth, addresses[which]);
    selected_tile = -1;

    syncing = true;
    bit_depth_combo.set_active(state.bit_depth);
    source_combo.set_active(pv::kSourceVRAM);
    syncing = false;

    show_address();
    show_tile_info();
    rerender();
}

void Snes9xTileViewer::rerender()
{
    S9xViewFrozenScope scope(frozen_view());
    pv::Pixel palette[256];
    canvas.set_background(pv::render_tiles(state, picture));   // around the tiles too
    pv::snapshot_palette(palette);

    canvas.set_image(picture);
    palette_area.set_colors(palette);
    palette_area.set_selected(state.palette_offset);
}

void Snes9xTileViewer::refresh()
{
    S9xViewFrozenScope scope(frozen_view());
    rerender();

    uint32_t addresses[pv::kBaseAddressCount];
    pv::base_addresses(addresses);
    for (int i = 0; i < pv::kBaseAddressCount; i++)
        base_entries[i].set_text(hex(addresses[i], 4));
}

/* What Copy, Export and the selection tools take. The grid is a reading aid,
 * not part of the tiles: leave it out however the checkbox is set. A
 * Transparent background comes out as alpha 0. */
void Snes9xTileViewer::render_export(pv::Image &out)
{
    S9xViewFrozenScope scope(frozen_view());
    pv::TileViewerState without_grid = state;
    without_grid.show_grid = false;
    pv::render_tiles(without_grid, out, true);
}

void Snes9xTileViewer::show_canvas_menu(GdkEventButton *event)
{
    canvas_menu.popup_at_pointer((GdkEvent *)event);
}

// Its copies: one per place the Tool Window Manager gives it.
std::vector<std::unique_ptr<Snes9xTileViewer>> tile_viewers;

} // namespace

Gtk::Window *S9xCreateTileViewer()
{
    tile_viewers.push_back(std::make_unique<Snes9xTileViewer>());
    return tile_viewers.back().get();
}

void S9xCloseTileViewer(Gtk::Window *window)
{
    S9xCloseToolCopy(tile_viewers, window);
}

void S9xCloseTileViewers()
{
    S9xCloseToolCopies(tile_viewers);
}
