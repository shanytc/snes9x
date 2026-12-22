/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "gtk_ppu_viewer.h"
#include "gtk_layer_stack_list.h"
#include "gtk_s9x.h"
#include "gtk_tool_windows.h"
#include "common/video/gb_ppu_viewer.hpp"
#include "common/video/viewer_source.hpp"
#include "sgb/sgb.h"

#include <algorithm>
#include <memory>

namespace gv = gbviewer;
namespace pv = ppuviewer;

namespace
{

std::string hex(uint32_t value, int digits)
{
    char buffer[16];
    snprintf(buffer, sizeof(buffer), "0x%0*X", digits, value);
    return buffer;
}

/* Zoom, Auto update, Refresh and Rate: the rows every GB viewer opens with,
 * from and back to `viewer`'s saved options. */
Gtk::Box *make_update_rows(int viewer, Gtk::ComboBoxText &zoom_combo, PPUImageArea &canvas,
                           Gtk::CheckButton &auto_update_check,
                           const std::function<void(bool)> &set_auto_update,
                           Gtk::Button &refresh_button, const std::function<void()> &refresh,
                           Gtk::Widget *beside_zoom, Gtk::ComboBoxText &rate_combo,
                           const std::function<void(int)> &set_rate)
{
    const S9xViewerPrefs &pref = S9xViewerPref(viewer);
    auto rows = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 6));

    auto top_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
    top_row->pack_start(*Gtk::manage(new Gtk::Label(_("Zoom:"))), Gtk::PACK_SHRINK);
    S9xFillZoomCombo(zoom_combo, pref.zoom);
    canvas.set_zoom(std::clamp(pref.zoom, 1, 9));
    zoom_combo.signal_changed().connect([&zoom_combo, &canvas, viewer] {
        const int index = zoom_combo.get_active_row_number();
        if (index >= 0)
        {
            canvas.set_zoom(index + 1);
            S9xViewerPref(viewer).zoom = index + 1;
        }
    });
    top_row->pack_start(zoom_combo, Gtk::PACK_SHRINK);
    if (beside_zoom)
        top_row->pack_start(*beside_zoom, Gtk::PACK_SHRINK);
    rows->pack_start(*top_row, Gtk::PACK_SHRINK);

    auto update_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
    auto_update_check.set_active(true);
    auto_update_check.signal_toggled().connect(
        [&auto_update_check, set_auto_update] { set_auto_update(auto_update_check.get_active()); });
    update_row->pack_start(auto_update_check, Gtk::PACK_SHRINK);
    refresh_button.signal_clicked().connect([refresh] { refresh(); });
    update_row->pack_start(refresh_button, Gtk::PACK_SHRINK);
    rows->pack_start(*update_row, Gtk::PACK_SHRINK);

    auto rate_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
    rate_row->pack_start(*Gtk::manage(new Gtk::Label(_("Rate:"))), Gtk::PACK_SHRINK);
    S9xFillRateCombo(rate_combo, pref.rate_ms);
    set_rate(S9xRateFromCombo(rate_combo));
    rate_combo.signal_changed().connect([&rate_combo, set_rate, viewer] {
        const int rate = S9xRateFromCombo(rate_combo);
        S9xViewerPref(viewer).rate_ms = rate;
        set_rate(rate);
    });
    rate_row->pack_start(rate_combo, Gtk::PACK_SHRINK);
    rows->pack_start(*rate_row, Gtk::PACK_SHRINK);

    S9xToolTip(zoom_combo, S9xViewerTipText(S9X_TIP_ZOOM));
    S9xToolTip(auto_update_check, S9xViewerTipText(S9X_TIP_AUTO_UPDATE));
    S9xToolTip(refresh_button, S9xViewerTipText(S9X_TIP_REFRESH));
    S9xToolTip(rate_combo, S9xViewerTipText(S9X_TIP_RATE));
    return rows;
}

/* The canvas half: a titled frame around a scrolling picture with the
 * selection tools, and the right-click Export / Copy menu. `picture` renders
 * what those take; `what` and `export_name` as PPUImageArea::attach_tools. */
Gtk::Frame *make_canvas_frame(const char *title, PPUImageArea &canvas, Gtk::ScrolledWindow &scroller,
                              Gtk::Menu &menu, PPUViewerWindow &owner, Gtk::ComboBoxText &zoom_combo,
                              const PPUPictureFn &picture, const char *what, const char *export_name)
{
    auto frame = Gtk::manage(new Gtk::Frame(title));
    canvas.signal_menu_requested.connect(
        [&menu](GdkEventButton *event) { menu.popup_at_pointer((GdkEvent *)event); });
    scroller.add(canvas);
    scroller.set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
    frame->add(canvas.attach_tools(owner, scroller, zoom_combo, picture, what, export_name));

    auto export_item = Gtk::manage(new Gtk::MenuItem(_("Export to PNG..."), true));
    export_item->signal_activate().connect([&canvas] { canvas.export_picture(); });
    menu.append(*export_item);
    auto copy_item = Gtk::manage(new Gtk::MenuItem(_("Copy to Clipboard"), true));
    copy_item->signal_activate().connect([&canvas] { canvas.copy_picture(); });
    menu.append(*copy_item);
    menu.attach_to_widget(owner);
    menu.show_all();
    return frame;
}

Gtk::Label *form_label(const char *text)
{
    return Gtk::manage(new Gtk::Label(text, Gtk::ALIGN_START));
}

void setup_info_label(Gtk::Label &label)
{
    label.set_xalign(0.0f);
    label.set_yalign(0.0f);
    label.set_selectable(true);
}

/* The Layer stack's overlays, as gb_ppu_viewer draws them on a single map:
 * an 8-pixel grid and the 160x144 screen at SCX,SCY, wrapping. */
void draw_map_grid(pv::Image &out)
{
    for (int y = 0; y < out.height; y++)
        for (int x = 0; x < out.width; x++)
            if (!(x & 7) || !(y & 7))
                out.row(y)[x] = 0x80808080u;
}

void outline_screen(pv::Image &out, int scx, int scy)
{
    const pv::Pixel color = 0xFFFF3030u;
    for (int i = 0; i < 160; i++)
    {
        const int x = (scx + i) & 255;
        out.row(scy & 255)[x] = color;
        out.row((scy + 143) & 255)[x] = color;
    }
    for (int i = 0; i < 144; i++)
    {
        const int y = (scy + i) & 255;
        out.row(y)[scx & 255] = color;
        out.row(y)[(scx + 159) & 255] = color;
    }
}

const char *stack_row_name(int id, int)
{
    return layerstack::gb_row_name(id);
}

/* ---- GB Tile Viewer ------------------------------------------------------ */

/* Tools > GB Tile Viewer, as win32's CGBTileViewerDlg offers it:
 * the 384 tiles of one VRAM bank through a DMG, CGB or SGB palette. */
class Snes9xGBTileViewer : public PPUViewerWindow
{
  public:
    Snes9xGBTileViewer();

  protected:
    void refresh() override;

  private:
    void show_tile_info();
    void render_export(pv::Image &out);

    gv::TileViewerState state;
    pv::Image picture;
    int selected_tile = -1;

    Gtk::Box outer{ Gtk::ORIENTATION_HORIZONTAL, 8 };
    Gtk::Box side{ Gtk::ORIENTATION_VERTICAL, 6 };
    Gtk::ComboBoxText zoom_combo;
    Gtk::CheckButton grid_check{ _("Show Grid") };
    Gtk::CheckButton auto_update_check{ _("Auto update") };
    Gtk::Button refresh_button{ _("Refresh") };
    Gtk::ComboBoxText rate_combo;
    Gtk::ComboBoxText palette_combo;
    Gtk::SpinButton index_spin;
    Gtk::ComboBoxText bank_combo;
    Gtk::SpinButton width_spin;
    Gtk::ComboBoxText background_combo;
    Gtk::Label tile_info;
    PPUImageArea canvas;
    Gtk::ScrolledWindow scroller;
    Gtk::Menu canvas_menu;
};

Snes9xGBTileViewer::Snes9xGBTileViewer()
    : PPUViewerWindow(_("GB Tile Viewer"))
{
    set_default_size(670, 540);

    state.show_grid = S9xViewerPref(S9X_VIEWER_GB_TILE).grid;
    const int background = S9xViewerPref(S9X_VIEWER_GB_TILE).background;
    if (background >= 0 && background < gv::kMapBackgroundCount)
        state.background = background;
    grid_check.set_active(state.show_grid);
    grid_check.signal_toggled().connect([this] {
        state.show_grid = S9xViewerPref(S9X_VIEWER_GB_TILE).grid = grid_check.get_active();
        refresh();
    });
    // GB tiles are small, so this one opens at 3x (its saved option's default).
    side.pack_start(*make_update_rows(S9X_VIEWER_GB_TILE, zoom_combo, canvas, auto_update_check,
                                      [this](bool on) { set_auto_update(on); }, refresh_button,
                                      [this] { take_frame(); refresh(); }, &grid_check, rate_combo,
                                      [this](int rate) { set_rate(rate); }),
                    Gtk::PACK_SHRINK);

    auto form = Gtk::manage(new Gtk::Grid());
    form->set_row_spacing(4);
    form->set_column_spacing(6);
    int row = 0;

    form->attach(*form_label(_("Palette:")), 0, row, 1, 1);
    for (int i = 0; i < gv::kPaletteModeCount; i++)
        palette_combo.append(_(gv::palette_mode_name(i)));
    palette_combo.set_active(state.palette_mode);
    palette_combo.signal_changed().connect([this] {
        const int index = palette_combo.get_active_row_number();
        if (index < 0)
            return;
        state.palette_mode = index;
        refresh();
    });
    form->attach(palette_combo, 1, row++, 3, 1);

    form->attach(*form_label(_("Index:")), 0, row, 1, 1);
    index_spin.set_adjustment(Gtk::Adjustment::create(state.palette_index, 0, 7, 1, 1));
    index_spin.signal_value_changed().connect([this] {
        state.palette_index = index_spin.get_value_as_int();
        refresh();
    });
    form->attach(index_spin, 1, row, 1, 1);
    form->attach(*form_label(_("Bank:")), 2, row, 1, 1);
    bank_combo.append("0");
    bank_combo.append("1");
    bank_combo.set_active(state.bank);
    bank_combo.signal_changed().connect([this] {
        const int index = bank_combo.get_active_row_number();
        if (index < 0)
            return;
        state.bank = index;
        show_tile_info();
        refresh();
    });
    form->attach(bank_combo, 3, row++, 1, 1);

    form->attach(*form_label(_("Width:")), 0, row, 1, 1);
    width_spin.set_adjustment(Gtk::Adjustment::create(state.width_tiles, 8, 32, 1, 8));
    width_spin.signal_value_changed().connect([this] {
        state.width_tiles = width_spin.get_value_as_int();
        selected_tile = -1;
        show_tile_info();
        refresh();
    });
    form->attach(width_spin, 1, row++, 1, 1);

    // Where a tile has colour 0: the palette's own, or a key colour.
    form->attach(*form_label(_("Background:")), 0, row, 1, 1);
    for (int i = 0; i < gv::kMapBackgroundCount; i++)
        background_combo.append(_(gv::map_background_name(i)));
    background_combo.set_active(state.background);
    background_combo.signal_changed().connect([this] {
        const int index = background_combo.get_active_row_number();
        if (index < 0)
            return;
        state.background = S9xViewerPref(S9X_VIEWER_GB_TILE).background = index;
        refresh();
    });
    form->attach(background_combo, 1, row++, 3, 1);
    side.pack_start(*form, Gtk::PACK_SHRINK);

    setup_info_label(tile_info);
    side.pack_start(tile_info, Gtk::PACK_SHRINK);

    side.set_size_request(240, -1);
    outer.set_border_width(6);
    outer.pack_start(side, Gtk::PACK_SHRINK);

    canvas.signal_pixel_clicked.connect([this](int x, int y) {
        const int tile = gv::tile_at_pixel(state, x, y);
        if (tile < 0)
            return;
        selected_tile = tile;
        show_tile_info();
    });
    outer.pack_start(*make_canvas_frame(_("Tiles"), canvas, scroller, canvas_menu, *this, zoom_combo,
                                        [this](pv::Image &out) { render_export(out); },
                                        "Tile Viewer", "gb_tiles.png"),
                     Gtk::PACK_EXPAND_WIDGET);
    add(outer);

    signal_delete_event().connect([this](GdkEventAny *) -> bool {
        S9xToolWindowsCloseWindow(this);
        return true;
    });

    S9xToolTip(grid_check, S9xViewerTipText(S9X_TIP_GRID_COPY));
    S9xToolTip(palette_combo, _("The colors for the tiles: Auto follows the game, or pick a Game Boy palette register, a Game Boy Color palette, or the Super Game Boy's."));
    S9xToolTip(index_spin, _("Which of the Game Boy Color's 8 palettes, 0-7."));
    S9xToolTip(bank_combo, _("VRAM bank. The Game Boy Color has a second bank of tiles."));
    S9xToolTip(width_spin, _("Tiles per row, 8 to 32."));
    S9xToolTip(background_combo, _("Palette: color 0 as the game shows it. A key color replaces color 0; Transparent exports as see-through PNG pixels."));

    outer.show_all();   // the window itself is shown by gtk_tool_windows.cpp
    refresh();
}

void Snes9xGBTileViewer::show_tile_info()
{
    if (selected_tile < 0)
    {
        tile_info.set_text("");
        return;
    }
    tile_info.set_text(Glib::ustring::compose(_("Tile #%1  bank %2\nVRAM %3"), selected_tile,
                                              state.bank, hex(gv::tile_address(selected_tile), 4)));
}

void Snes9xGBTileViewer::refresh()
{
    S9xViewFrozenScope scope(frozen_view());
    canvas.set_background(gv::render_tiles(state, picture));   // around the tiles too
    canvas.set_image(picture);
}

// What Copy, Export and the selection tools take: the grid is a reading aid, not part of the tiles;
// a Transparent background comes out as alpha 0.
void Snes9xGBTileViewer::render_export(pv::Image &out)
{
    S9xViewFrozenScope scope(frozen_view());
    gv::TileViewerState without_grid = state;
    without_grid.show_grid = false;
    gv::render_tiles(without_grid, out, true);
}

/* ---- GB Tilemap Viewer --------------------------------------------------- */

/* Tools > GB Tilemap Viewer, as win32's CGBTilemapViewerDlg
 * offers it: the BG or window map, with the screen the game is scrolled to. */
class Snes9xGBTilemapViewer : public PPUViewerWindow
{
  public:
    Snes9xGBTilemapViewer();

  protected:
    void refresh() override;

  private:
    void show_cell_info();
    void render_stack(pv::Image &out, bool for_export);
    void render_export(pv::Image &out);

    gv::TilemapViewerState state;
    pv::Image picture;
    int cell_x = -1, cell_y = -1; // source pixel of the picked cell
    bool stack = false; // Layer stack: BG, window and sprites in `order`
    layerstack::Order order{ layerstack::kGbRowCount };
    layerstack::Canvas stack_canvas;

    Gtk::Box outer{ Gtk::ORIENTATION_HORIZONTAL, 8 };
    Gtk::Box side{ Gtk::ORIENTATION_VERTICAL, 6 };
    Gtk::ComboBoxText zoom_combo;
    Gtk::CheckButton grid_check{ _("Show Grid") };
    Gtk::CheckButton auto_update_check{ _("Auto update") };
    Gtk::Button refresh_button{ _("Refresh") };
    Gtk::ComboBoxText rate_combo;
    Gtk::ComboBoxText map_combo;
    Gtk::ComboBoxText tile_data_combo;
    Gtk::CheckButton viewport_check{ _("Show viewport") };
    Gtk::ComboBoxText background_combo;
    Gtk::Label cell_info;
    Gtk::CheckButton stack_check{ _("Layer stack (drag to reorder)") };
    PPULayerStackList stack_list{ order, layerstack::gb_profile_system() };
    PPUImageArea canvas;
    Gtk::ScrolledWindow scroller;
    Gtk::Menu canvas_menu;
};

Snes9xGBTilemapViewer::Snes9xGBTilemapViewer()
    : PPUViewerWindow(_("GB Tilemap Viewer"))
{
    set_default_size(670, 600);
    const S9xViewerPrefs &pref = S9xViewerPref(S9X_VIEWER_GB_TILEMAP);
    state.show_grid = pref.grid;
    state.show_viewport = pref.overlay;
    if (pref.background >= 0 && pref.background < gv::kMapBackgroundCount)
        state.background = pref.background;
    stack = pref.stack;

    grid_check.set_active(state.show_grid);
    grid_check.signal_toggled().connect([this] {
        state.show_grid = S9xViewerPref(S9X_VIEWER_GB_TILEMAP).grid = grid_check.get_active();
        refresh();
    });
    side.pack_start(*make_update_rows(S9X_VIEWER_GB_TILEMAP, zoom_combo, canvas, auto_update_check,
                                      [this](bool on) { set_auto_update(on); }, refresh_button,
                                      [this] { take_frame(); refresh(); }, &grid_check, rate_combo,
                                      [this](int rate) { set_rate(rate); }),
                    Gtk::PACK_SHRINK);

    auto form = Gtk::manage(new Gtk::Grid());
    form->set_row_spacing(4);
    form->set_column_spacing(6);
    int row = 0;

    form->attach(*form_label(_("Map:")), 0, row, 1, 1);
    for (int i = 0; i < gv::kMapCount; i++)
        map_combo.append(_(gv::map_name(i)));
    map_combo.set_active(state.map);
    map_combo.signal_changed().connect([this] {
        const int index = map_combo.get_active_row_number();
        if (index < 0)
            return;
        state.map = index;
        show_cell_info();
        refresh();
    });
    form->attach(map_combo, 1, row++, 1, 1);

    form->attach(*form_label(_("Tile Data:")), 0, row, 1, 1);
    for (int i = 0; i < gv::kTileDataCount; i++)
        tile_data_combo.append(_(gv::tile_data_name(i)));
    tile_data_combo.set_active(state.tile_data);
    tile_data_combo.signal_changed().connect([this] {
        const int index = tile_data_combo.get_active_row_number();
        if (index < 0)
            return;
        state.tile_data = index;
        refresh();
    });
    form->attach(tile_data_combo, 1, row++, 1, 1);

    viewport_check.set_active(state.show_viewport);
    viewport_check.signal_toggled().connect([this] {
        state.show_viewport = S9xViewerPref(S9X_VIEWER_GB_TILEMAP).overlay = viewport_check.get_active();
        refresh();
    });
    form->attach(viewport_check, 0, row++, 2, 1);

    form->attach(*form_label(_("Background:")), 0, row, 1, 1);
    for (int i = 0; i < gv::kMapBackgroundCount; i++)
        background_combo.append(_(gv::map_background_name(i)));
    background_combo.set_active(state.background);
    background_combo.signal_changed().connect([this] {
        const int index = background_combo.get_active_row_number();
        if (index < 0)
            return;
        state.background = S9xViewerPref(S9X_VIEWER_GB_TILEMAP).background = index;
        refresh();
    });
    form->attach(background_combo, 1, row++, 1, 1);
    side.pack_start(*form, Gtk::PACK_SHRINK);

    setup_info_label(cell_info);
    side.pack_start(cell_info, Gtk::PACK_SHRINK);

    stack_check.set_active(stack);
    stack_check.signal_toggled().connect([this] {
        stack = S9xViewerPref(S9X_VIEWER_GB_TILEMAP).stack = stack_check.get_active();
        map_combo.set_sensitive(!stack);
        stack_list.set_sensitive(stack);
        refresh();
    });
    side.pack_start(stack_check, Gtk::PACK_SHRINK);
    stack_list.signal_changed.connect([this] { refresh(); });
    stack_list.set_copy_highlighted(pref.copy_highlighted);
    stack_list.signal_copy_highlighted_changed.connect([this] {
        S9xViewerPref(S9X_VIEWER_GB_TILEMAP).copy_highlighted = stack_list.copy_highlighted();
    });
    map_combo.set_sensitive(!stack);
    stack_list.set_sensitive(stack);
    side.pack_start(stack_list, Gtk::PACK_SHRINK);

    side.set_size_request(240, -1);
    outer.set_border_width(6);
    outer.pack_start(side, Gtk::PACK_SHRINK);

    canvas.signal_pixel_clicked.connect([this](int x, int y) {
        cell_x = x;
        cell_y = y;
        show_cell_info();
    });
    outer.pack_start(*make_canvas_frame(_("Map"), canvas, scroller, canvas_menu, *this, zoom_combo,
                                        [this](pv::Image &out) { render_export(out); },
                                        "Tilemap Viewer", "gb_tilemap.png"),
                     Gtk::PACK_EXPAND_WIDGET);
    add(outer);

    signal_delete_event().connect([this](GdkEventAny *) -> bool {
        S9xToolWindowsCloseWindow(this);
        return true;
    });

    S9xToolTip(grid_check, S9xViewerTipText(S9X_TIP_GRID_COPY));
    S9xToolTip(stack_check, S9xViewerTipText(S9X_TIP_STACK));
    S9xToolTip(map_combo, _("The background's map or the window's."));
    S9xToolTip(tile_data_combo, _("Where the map's tiles are read: as the game set it (LCDC), or 0x8000 / 0x8800."));
    S9xToolTip(viewport_check, _("Outline the part of the map on screen now."));
    S9xToolTip(background_combo, _("Palette: color 0 as the game shows it. A key color replaces color 0; Transparent exports as see-through PNG pixels."));

    outer.show_all();   // the window itself is shown by gtk_tool_windows.cpp
    refresh();
}

void Snes9xGBTilemapViewer::show_cell_info()
{
    S9xViewFrozenScope scope(frozen_view());
    if (cell_x < 0)
    {
        cell_info.set_text("");
        return;
    }
    // The stack is always in BG map space.
    gv::TilemapViewerState shown = state;
    if (stack)
        shown.map = gv::kMapBG;
    const gv::TilemapCell cell = gv::tilemap_cell(shown, cell_x, cell_y);
    if (cell.cgb)
        cell_info.set_text(Glib::ustring::compose(
            _("Cell %1,%2  map %3\nTile %4  attr %5 (pal %6 bank %7)"), cell.x, cell.y,
            hex(cell.map_address, 4), (int)cell.tile, hex(cell.attr, 2), cell.attr & 7,
            (cell.attr >> 3) & 1));
    else
        cell_info.set_text(Glib::ustring::compose(_("Cell %1,%2  map %3\nTile %4"), cell.x, cell.y,
                                                  hex(cell.map_address, 4), (int)cell.tile));
}

/* BG, window and sprites in the user's order, in BG map space. */
void Snes9xGBTilemapViewer::render_stack(pv::Image &out, bool for_export)
{
    layerstack::GbParams params;
    params.tile_data = state.tile_data;
    params.key_color0 = state.background != gv::kMapBackgroundPalette;
    params.background = pv::viewer_bg_color(
        params.key_color0 ? state.background - 1 : pv::kViewerBgTransparent, for_export);
    if (for_export && stack_list.copy_highlighted())
        layerstack::render_gb(params, stack_list.highlighted_order(), stack_canvas);
    else
        layerstack::render_gb(params, order, stack_canvas);

    out.width = stack_canvas.width;
    out.height = stack_canvas.height;
    out.pixels.swap(stack_canvas.pixels);
}

void Snes9xGBTilemapViewer::refresh()
{
    S9xViewFrozenScope scope(frozen_view());
    stack_list.sync(layerstack::gb_hardware_rows(), stack_row_name, 0);
    stack_list.set_profile_system(layerstack::gb_profile_system());
    if (stack)
    {
        render_stack(picture, false);
        // What the stack shows where nothing is drawn: the key colour, else its dark grey.
        canvas.set_background(pv::viewer_bg_color(
            state.background != gv::kMapBackgroundPalette ? state.background - 1 : pv::kViewerBgTransparent, false));
        if (state.show_grid)
            draw_map_grid(picture);
        if (state.show_viewport)
        {
            SgbPpuRegs r;
            S9xViewGBPpuRegs(&r);
            outline_screen(picture, r.scx, r.scy);
        }
    }
    else
        canvas.set_background(gv::render_tilemap(state, picture));   // around the map too
    canvas.set_image(picture);
    show_cell_info();
}

// What Export and Copy take: grid and viewport are reading aids, not part of the map.
void Snes9xGBTilemapViewer::render_export(pv::Image &out)
{
    S9xViewFrozenScope scope(frozen_view());
    if (stack)
    {
        render_stack(out, true);
        return;
    }
    gv::TilemapViewerState plain = state;
    plain.show_grid = false;
    plain.show_viewport = false;
    gv::render_tilemap(plain, out, true);
}

/* ---- GB Sprite Viewer ---------------------------------------------------- */

/* Tools > GB Sprite Viewer, as win32's CGBSpriteViewerDlg offers
 * it: all 40 objects where OAM puts them, the visible screen outlined, and one
 * picked out for its attributes. */
class Snes9xGBSpriteViewer : public PPUViewerWindow
{
  public:
    Snes9xGBSpriteViewer();

  protected:
    void refresh() override;

  private:
    void show_sprite_info();
    void render_export(pv::Image &out);

    gv::SpriteViewerState state;
    pv::Image picture;

    Gtk::Box outer{ Gtk::ORIENTATION_HORIZONTAL, 8 };
    Gtk::Box side{ Gtk::ORIENTATION_VERTICAL, 6 };
    Gtk::ComboBoxText zoom_combo;
    Gtk::CheckButton auto_update_check{ _("Auto update") };
    Gtk::Button refresh_button{ _("Refresh") };
    Gtk::ComboBoxText rate_combo;
    Gtk::CheckButton viewport_check{ _("Show screen") };
    Gtk::SpinButton sprite_spin;
    Gtk::ComboBoxText background_combo;
    Gtk::Label sprite_info;
    Gtk::CheckButton above_check{ _("Above BG") };
    Gtk::CheckButton behind_check{ _("Behind BG") };
    Gtk::CheckButton on_top_check{ _("Selected sprite on top") };
    PPUImageArea canvas;
    Gtk::ScrolledWindow scroller;
    Gtk::Menu canvas_menu;
};

Snes9xGBSpriteViewer::Snes9xGBSpriteViewer()
    : PPUViewerWindow(_("GB Sprite Viewer"))
{
    set_default_size(670, 480);
    const S9xViewerPrefs &pref = S9xViewerPref(S9X_VIEWER_GB_SPRITE);
    state.show_viewport = pref.overlay;
    if (pref.background >= 0 && pref.background < pv::kViewerBgCount)
        state.background = pref.background;

    viewport_check.set_active(state.show_viewport);
    viewport_check.signal_toggled().connect([this] {
        state.show_viewport = S9xViewerPref(S9X_VIEWER_GB_SPRITE).overlay = viewport_check.get_active();
        refresh();
    });
    side.pack_start(*make_update_rows(S9X_VIEWER_GB_SPRITE, zoom_combo, canvas, auto_update_check,
                                      [this](bool on) { set_auto_update(on); }, refresh_button,
                                      [this] { take_frame(); refresh(); }, &viewport_check, rate_combo,
                                      [this](int rate) { set_rate(rate); }),
                    Gtk::PACK_SHRINK);

    auto form = Gtk::manage(new Gtk::Grid());
    form->set_row_spacing(4);
    form->set_column_spacing(6);
    int row = 0;

    form->attach(*form_label(_("Sprite:")), 0, row, 1, 1);
    sprite_spin.set_adjustment(Gtk::Adjustment::create(state.selected, 0, gv::kSpriteCount - 1, 1, 8));
    sprite_spin.signal_value_changed().connect([this] {
        state.selected = sprite_spin.get_value_as_int();
        refresh();
    });
    form->attach(sprite_spin, 1, row++, 1, 1);

    form->attach(*form_label(_("Background:")), 0, row, 1, 1);
    for (int i = 0; i < pv::kViewerBgCount; i++)
        background_combo.append(_(pv::viewer_bg_name(i)));
    background_combo.set_active(state.background);
    background_combo.signal_changed().connect([this] {
        const int index = background_combo.get_active_row_number();
        if (index < 0)
            return;
        state.background = S9xViewerPref(S9X_VIEWER_GB_SPRITE).background = index;
        refresh();
    });
    form->attach(background_combo, 1, row++, 1, 1);
    side.pack_start(*form, Gtk::PACK_SHRINK);

    setup_info_label(sprite_info);
    side.pack_start(sprite_info, Gtk::PACK_SHRINK);

    above_check.set_active(state.show_above);
    behind_check.set_active(state.show_behind);
    on_top_check.set_active(state.selected_on_top);
    auto on_filter_changed = [this] {
        state.show_above = above_check.get_active();
        state.show_behind = behind_check.get_active();
        state.selected_on_top = on_top_check.get_active();
        refresh();
    };
    above_check.signal_toggled().connect(on_filter_changed);
    behind_check.signal_toggled().connect(on_filter_changed);
    on_top_check.signal_toggled().connect(on_filter_changed);
    auto filter_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
    filter_row->pack_start(above_check, Gtk::PACK_SHRINK);
    filter_row->pack_start(behind_check, Gtk::PACK_SHRINK);
    side.pack_start(*filter_row, Gtk::PACK_SHRINK);
    side.pack_start(on_top_check, Gtk::PACK_SHRINK);

    side.set_size_request(240, -1);
    outer.set_border_width(6);
    outer.pack_start(side, Gtk::PACK_SHRINK);

    outer.pack_start(*make_canvas_frame(_("Sprites"), canvas, scroller, canvas_menu, *this, zoom_combo,
                                        [this](pv::Image &out) { render_export(out); },
                                        "Sprite Viewer", "gb_sprites.png"),
                     Gtk::PACK_EXPAND_WIDGET);
    add(outer);

    signal_delete_event().connect([this](GdkEventAny *) -> bool {
        S9xToolWindowsCloseWindow(this);
        return true;
    });

    S9xToolTip(viewport_check, _("Outline the 160x144 screen. Sprites outside it are off screen."));
    S9xToolTip(sprite_spin, _("The sprite to describe and highlight, 0-39."));
    S9xToolTip(background_combo, _("What shows behind the sprites. Transparent exports as see-through PNG pixels."));
    S9xToolTip(above_check, _("Show the sprites drawn above the background."));
    S9xToolTip(behind_check, _("Show the sprites drawn behind the background's colors 1-3."));
    S9xToolTip(on_top_check, _("Draw the selected sprite over the others."));

    outer.show_all();   // the window itself is shown by gtk_tool_windows.cpp
    refresh();
}

void Snes9xGBSpriteViewer::show_sprite_info()
{
    S9xViewFrozenScope scope(frozen_view());
    const gv::SpriteInfo s = gv::sprite_info(state.selected);
    if (!s.valid)
    {
        sprite_info.set_text("");
        return;
    }
    const Glib::ustring flips = Glib::ustring((s.flags & 0x40) ? "Yflip " : "") +
                                ((s.flags & 0x20) ? "Xflip " : "") +
                                ((s.flags & 0x80) ? "BGprio" : "");
    const Glib::ustring position = Glib::ustring::compose(
        _("Sprite %1\nX %2 Y %3 (screen %4,%5)\nTile %6  flags %7"), state.selected, s.x, s.y,
        s.x - 8, s.y - 16, s.tile, hex(s.flags, 2));
    if (s.cgb)
        sprite_info.set_text(position + Glib::ustring::compose(_("\npal %1 bank %2  %3"),
                                                               s.flags & 7, (s.flags >> 3) & 1, flips));
    else
        sprite_info.set_text(position +
                             Glib::ustring::compose(_("\nOBP%1  %2"), (s.flags >> 4) & 1, flips));
}

void Snes9xGBSpriteViewer::refresh()
{
    S9xViewFrozenScope scope(frozen_view());
    gv::render_sprites(state, picture);
    canvas.set_background(pv::viewer_bg_color(state.background, false));   // around the sprites too
    canvas.set_image(picture);
    show_sprite_info();
}

// What Copy, Export and the selection tools take: the screen outline is a
// reading aid, and Transparent comes out as alpha 0.
void Snes9xGBSpriteViewer::render_export(pv::Image &out)
{
    S9xViewFrozenScope scope(frozen_view());
    gv::SpriteViewerState plain = state;
    plain.show_viewport = false;
    gv::render_sprites(plain, out, true);
}

// Their copies: one per place the Tool Window Manager gives them.
std::vector<std::unique_ptr<Snes9xGBTileViewer>> gb_tile_viewers;
std::vector<std::unique_ptr<Snes9xGBTilemapViewer>> gb_tilemap_viewers;
std::vector<std::unique_ptr<Snes9xGBSpriteViewer>> gb_sprite_viewers;

} // namespace

Gtk::Window *S9xCreateGBTileViewer()
{
    gb_tile_viewers.push_back(std::make_unique<Snes9xGBTileViewer>());
    return gb_tile_viewers.back().get();
}

Gtk::Window *S9xCreateGBTilemapViewer()
{
    gb_tilemap_viewers.push_back(std::make_unique<Snes9xGBTilemapViewer>());
    return gb_tilemap_viewers.back().get();
}

Gtk::Window *S9xCreateGBSpriteViewer()
{
    gb_sprite_viewers.push_back(std::make_unique<Snes9xGBSpriteViewer>());
    return gb_sprite_viewers.back().get();
}

void S9xCloseGBTileViewer(Gtk::Window *window)
{
    S9xCloseToolCopy(gb_tile_viewers, window);
}

void S9xCloseGBTilemapViewer(Gtk::Window *window)
{
    S9xCloseToolCopy(gb_tilemap_viewers, window);
}

void S9xCloseGBSpriteViewer(Gtk::Window *window)
{
    S9xCloseToolCopy(gb_sprite_viewers, window);
}

void S9xCloseGBViewers()
{
    S9xCloseToolCopies(gb_tile_viewers);
    S9xCloseToolCopies(gb_tilemap_viewers);
    S9xCloseToolCopies(gb_sprite_viewers);
}
