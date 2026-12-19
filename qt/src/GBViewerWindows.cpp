#include "GBViewerWindows.hpp"
#include "EmuApplication.hpp"
#include "EmuConfig.hpp"
#include "ToolWindows.hpp"
#include "EmuMainWindow.hpp"
#include "LayerStackListWidget.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QVBoxLayout>

#include "sgb/sgb.h"

namespace gv = gbviewer;
namespace pv = ppuviewer;

namespace
{

const char *gb_row_name(int id, int)
{
    return layerstack::gb_row_name(id);
}

/* The Layer stack's overlays, as gbviewer::render_tilemap draws them. */
void draw_map_grid(pv::Image &out)
{
    for (int y = 0; y < out.height; y++)
        for (int x = 0; x < out.width; x++)
            if (!(x & 7) || !(y & 7))
                out.row(y)[x] = 0x80808080u;
}

void outline_viewport(pv::Image &out, int scx, int scy)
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

QString hex(uint32_t value, int digits)
{
    return QStringLiteral("0x") +
           QString::number(value, 16).toUpper().rightJustified(digits, QLatin1Char('0'));
}

/* The layout every GB viewer shares: the controls on the left, then the
 * picture in a titled, scrolling box with the selection tools, and the Export
 * to PNG and Copy to Clipboard context menu. `picture` renders the export
 * picture, `export_name` names it. Returns the left column. */
QVBoxLayout *buildFrame(PPUViewerWindow *window, const QString &canvas_title, PPUImageView *canvas,
                        std::function<pv::Image()> picture, const QString &export_name)
{
    auto outer = new QHBoxLayout(window);

    auto side = new QVBoxLayout;
    side->setSpacing(6);
    auto side_widget = new QWidget;
    side_widget->setLayout(side);
    side_widget->setFixedWidth(230);
    outer->addWidget(side_widget);

    auto canvas_box = new QGroupBox(canvas_title);
    auto canvas_layout = new QVBoxLayout(canvas_box);
    canvas_layout->setContentsMargins(4, 4, 4, 4);
    QObject::connect(canvas, &PPUImageView::contextMenuAt, window,
                     [window](const QPoint &position) {
                         QMenu menu;
                         auto export_action = menu.addAction(PPUViewerWindow::tr("Export to PNG..."));
                         auto copy_action = menu.addAction(PPUViewerWindow::tr("Copy to Clipboard"));
                         auto chosen = menu.exec(position);
                         if (chosen == export_action)
                             window->exportFromCanvas();
                         else if (chosen == copy_action)
                             window->copyFromCanvas();
                     });
    canvas_layout->addWidget(window->marqueeArea(canvas, std::move(picture), export_name));
    outer->addWidget(canvas_box, 1);

    return side;
}

/* Zoom, the checkbox beside it, Auto update, Refresh and Rate; the zoom and
 * rate come from and go back to `prefs`. */
void addUpdateRows(PPUViewerWindow *window, QVBoxLayout *side, PPUImageView *canvas,
                   EmuConfig::ViewerPrefs *prefs, QWidget *beside_zoom)
{
    auto top_row = new QHBoxLayout;
    top_row->addWidget(new QLabel(PPUViewerWindow::tr("Zoom:")));
    auto zoom_combo = new QComboBox;
    ppuFillZoomCombo(zoom_combo, prefs->zoom);
    canvas->setZoom(prefs->zoom);
    QObject::connect(zoom_combo, &QComboBox::currentIndexChanged, window, [canvas, prefs](int index) {
        canvas->setZoom(index + 1);
        prefs->zoom = index + 1;
    });
    setControlTip(zoom_combo, PPUViewerWindow::tr("Zoom of the picture."));
    ppuConnectWheelZoom(canvas, zoom_combo);
    top_row->addWidget(zoom_combo);
    if (beside_zoom)
        top_row->addWidget(beside_zoom);
    top_row->addStretch();
    side->addLayout(top_row);

    auto update_row = new QHBoxLayout;
    auto auto_update_check = new QCheckBox(PPUViewerWindow::tr("Auto update"));
    auto_update_check->setChecked(true);
    QObject::connect(auto_update_check, &QCheckBox::toggled, window,
                     [window](bool checked) { window->setAutoUpdate(checked); });
    setControlTip(auto_update_check, PPUViewerWindow::tr("Redraw as the game runs. Off: the picture stays on the current frame, whatever you click, until Refresh."));
    update_row->addWidget(auto_update_check);
    auto refresh_button = new QPushButton(PPUViewerWindow::tr("Refresh"));
    QObject::connect(refresh_button, &QPushButton::clicked, window, [window] { window->refreshNow(); });
    setControlTip(refresh_button, PPUViewerWindow::tr("Redraw now. With Auto update off, this takes the current frame."));
    update_row->addWidget(refresh_button);
    update_row->addStretch();
    side->addLayout(update_row);

    auto rate_row = new QHBoxLayout;
    rate_row->addWidget(new QLabel(PPUViewerWindow::tr("Rate:")));
    auto rate_combo = window->makeRateCombo(&prefs->rate_ms);
    setControlTip(rate_combo, PPUViewerWindow::tr("How often Auto update redraws: every frame, or at most once per 0.25 to 2 seconds. A slower rate costs less speed."));
    rate_row->addWidget(rate_combo);
    rate_row->addStretch();
    side->addLayout(rate_row);
}

QLabel *addInfoLabel(QVBoxLayout *side)
{
    auto label = new QLabel;
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    side->addWidget(label);
    side->addStretch();
    return label;
}

} // namespace

/* ---- GB Tile Viewer ------------------------------------------------------ */

GBTileViewerWindow::GBTileViewerWindow(EmuMainWindow *parent, EmuApplication *app_)
    : PPUViewerWindow(parent, app_, tr("GB Tile Viewer"))
{
    auto prefs = &app->config->viewers[EmuConfig::eViewerGBTile];
    canvas = new PPUImageView;
    auto side = buildFrame(this, tr("Tiles"), canvas, [this] { return exportPicture(); },
                           QStringLiteral("gb_tiles.png"));

    state.show_grid = prefs->grid;
    if (prefs->background >= 0 && prefs->background < gv::kMapBackgroundCount)
        state.background = prefs->background;
    auto grid_check = new QCheckBox(tr("Show Grid"));
    grid_check->setChecked(state.show_grid);
    connect(grid_check, &QCheckBox::toggled, this, [this, prefs](bool checked) {
        state.show_grid = checked;
        prefs->grid = checked;
        refresh();
    });
    setControlTip(grid_check, tr("Draw lines between tiles. Copy and Export leave them out."));
    // GB tiles are small, so this one opens at 3x.
    addUpdateRows(this, side, canvas, prefs, grid_check);

    auto form = new QGridLayout;
    form->setHorizontalSpacing(6);
    int row = 0;

    form->addWidget(new QLabel(tr("Palette:")), row, 0);
    auto palette_combo = new QComboBox;
    for (int i = 0; i < gv::kPaletteModeCount; i++)
        palette_combo->addItem(tr(gv::palette_mode_name(i)));
    palette_combo->setCurrentIndex(state.palette_mode);
    connect(palette_combo, &QComboBox::currentIndexChanged, this, [this](int index) {
        state.palette_mode = index;
        refresh();
    });
    setControlTip(palette_combo, tr("The colors for the tiles: Auto follows the game, or pick a Game Boy palette register, a Game Boy Color palette, or the Super Game Boy's."));
    form->addWidget(palette_combo, row++, 1, 1, 3);

    form->addWidget(new QLabel(tr("Index:")), row, 0);
    auto index_spin = new QSpinBox;
    index_spin->setRange(0, 7);
    index_spin->setValue(state.palette_index);
    connect(index_spin, &QSpinBox::valueChanged, this, [this](int value) {
        state.palette_index = value;
        refresh();
    });
    setControlTip(index_spin, tr("Which of the Game Boy Color's 8 palettes, 0-7."));
    form->addWidget(index_spin, row, 1);
    form->addWidget(new QLabel(tr("Bank:")), row, 2);
    auto bank_combo = new QComboBox;
    bank_combo->addItem(QStringLiteral("0"));
    bank_combo->addItem(QStringLiteral("1"));
    connect(bank_combo, &QComboBox::currentIndexChanged, this, [this](int index) {
        state.bank = index;
        showTileInfo();
        refresh();
    });
    setControlTip(bank_combo, tr("VRAM bank. The Game Boy Color has a second bank of tiles."));
    form->addWidget(bank_combo, row++, 3);

    form->addWidget(new QLabel(tr("Width:")), row, 0);
    auto width_spin = new QSpinBox;
    width_spin->setRange(8, 32);
    width_spin->setValue(state.width_tiles);
    connect(width_spin, &QSpinBox::valueChanged, this, [this](int value) {
        state.width_tiles = value;
        selected_tile = -1;
        showTileInfo();
        refresh();
    });
    setControlTip(width_spin, tr("Tiles per row, 8 to 32."));
    form->addWidget(width_spin, row++, 1);

    form->addWidget(new QLabel(tr("Background:")), row, 0);
    auto background_combo = new QComboBox;
    for (int i = 0; i < gv::kMapBackgroundCount; i++)
        background_combo->addItem(tr(gv::map_background_name(i)));
    background_combo->setCurrentIndex(state.background);
    connect(background_combo, &QComboBox::currentIndexChanged, this, [this, prefs](int index) {
        state.background = index;
        prefs->background = index;
        refresh();
    });
    setControlTip(background_combo, tr("Palette: color 0 as the game shows it. A key color replaces color 0; Transparent exports as see-through PNG pixels."));
    form->addWidget(background_combo, row++, 1, 1, 3);
    side->addLayout(form);

    tile_info = addInfoLabel(side);

    connect(canvas, &PPUImageView::clicked, this, [this](int x, int y) {
        const int tile = gv::tile_at_pixel(state, x, y);
        if (tile < 0)
            return;
        selected_tile = tile;
        showTileInfo();
    });

    resize(660, 480);
    refresh();
}

void GBTileViewerWindow::showTileInfo()
{
    if (selected_tile < 0)
    {
        tile_info->clear();
        return;
    }
    tile_info->setText(tr("Tile #%1  bank %2\nVRAM %3")
                           .arg(selected_tile)
                           .arg(state.bank)
                           .arg(hex(gv::tile_address(selected_tile), 4)));
}

void GBTileViewerWindow::refresh()
{
    pv::Pixel fill = 0;
    runOnCore([&] { fill = gv::render_tiles(state, picture); });
    canvas->setImage(picture);
    canvas->setBackgroundAround(QColor::fromRgb(fill));
}

pv::Image GBTileViewerWindow::exportPicture()
{
    // The grid is a reading aid, not part of the tiles.
    pv::Image exported;
    gv::TileViewerState without_grid = state;
    without_grid.show_grid = false;
    runOnCore([&] { gv::render_tiles(without_grid, exported, true); }); // Transparent: alpha 0
    return exported;
}

/* ---- GB Tilemap Viewer --------------------------------------------------- */

GBTilemapViewerWindow::GBTilemapViewerWindow(EmuMainWindow *parent, EmuApplication *app_)
    : PPUViewerWindow(parent, app_, tr("GB Tilemap Viewer"))
{
    auto prefs = &app->config->viewers[EmuConfig::eViewerGBTilemap];
    state.show_grid = prefs->grid;
    state.show_viewport = prefs->overlay;
    if (prefs->background >= 0 && prefs->background < gv::kMapBackgroundCount)
        state.background = prefs->background;
    stack = prefs->layer_stack;
    canvas = new PPUImageView;
    auto side = buildFrame(this, tr("Map"), canvas, [this] { return exportPicture(); },
                           QStringLiteral("gb_tilemap.png"));

    auto grid_check = new QCheckBox(tr("Show Grid"));
    grid_check->setChecked(state.show_grid);
    connect(grid_check, &QCheckBox::toggled, this, [this, prefs](bool checked) {
        state.show_grid = checked;
        prefs->grid = checked;
        refresh();
    });
    setControlTip(grid_check, tr("Draw lines between tiles. Copy and Export leave them out."));
    addUpdateRows(this, side, canvas, prefs, grid_check);

    auto form = new QGridLayout;
    form->setHorizontalSpacing(6);
    int row = 0;

    form->addWidget(new QLabel(tr("Map:")), row, 0);
    map_combo = new QComboBox;
    for (int i = 0; i < gv::kMapCount; i++)
        map_combo->addItem(tr(gv::map_name(i)));
    connect(map_combo, &QComboBox::currentIndexChanged, this, [this](int index) {
        state.map = index;
        refresh();
    });
    setControlTip(map_combo, tr("The background's map or the window's."));
    form->addWidget(map_combo, row++, 1);

    form->addWidget(new QLabel(tr("Tile Data:")), row, 0);
    auto tile_data_combo = new QComboBox;
    for (int i = 0; i < gv::kTileDataCount; i++)
        tile_data_combo->addItem(tr(gv::tile_data_name(i)));
    connect(tile_data_combo, &QComboBox::currentIndexChanged, this, [this](int index) {
        state.tile_data = index;
        refresh();
    });
    setControlTip(tile_data_combo, tr("Where the map's tiles are read: as the game set it (LCDC), or 0x8000 / 0x8800."));
    form->addWidget(tile_data_combo, row++, 1);

    auto viewport_check = new QCheckBox(tr("Show viewport"));
    viewport_check->setChecked(state.show_viewport);
    connect(viewport_check, &QCheckBox::toggled, this, [this, prefs](bool checked) {
        state.show_viewport = checked;
        prefs->overlay = checked;
        refresh();
    });
    setControlTip(viewport_check, tr("Outline the part of the map on screen now."));
    form->addWidget(viewport_check, row++, 0, 1, 2);

    form->addWidget(new QLabel(tr("Background:")), row, 0);
    auto background_combo = new QComboBox;
    for (int i = 0; i < gv::kMapBackgroundCount; i++)
        background_combo->addItem(tr(gv::map_background_name(i)));
    background_combo->setCurrentIndex(state.background);
    connect(background_combo, &QComboBox::currentIndexChanged, this, [this, prefs](int index) {
        state.background = index;
        prefs->background = index;
        refresh();
    });
    setControlTip(background_combo, tr("Palette: color 0 as the game shows it. A key color replaces color 0; Transparent exports as see-through PNG pixels."));
    form->addWidget(background_combo, row++, 1);
    side->addLayout(form);

    // BG, window and sprites at once, front to back in an order the user rearranges.
    auto stack_check = new QCheckBox(tr("Layer stack (drag to reorder)"));
    stack_check->setChecked(stack);
    connect(stack_check, &QCheckBox::toggled, this, [this, prefs](bool checked) {
        stack = checked;
        prefs->layer_stack = checked;
        map_combo->setEnabled(!stack);
        stack_list->setEnabled(stack);
        copy_check->setEnabled(stack);
        refresh();
    });
    setControlTip(stack_check, tr("Draw every layer, sprites included, in one picture, front to back in the list's order."));
    side->addWidget(stack_check);
    stack_list = new LayerStackListWidget(&order, gb_row_name, layerstack::kProfileGb);
    connect(stack_list, &LayerStackListWidget::changed, this, [this] { refresh(); });
    side->addWidget(stack_list);
    copy_check = new QCheckBox(tr("Copy highlighted layers only"));
    copy_check->setChecked(prefs->copy_highlighted);
    connect(copy_check, &QCheckBox::toggled, this,
            [prefs](bool checked) { prefs->copy_highlighted = checked; });
    setControlTip(copy_check, tr("Copy and Export take only the highlighted rows of the Layer stack, without unticking the others. With no row highlighted, every shown row."));
    side->addWidget(copy_check);
    map_combo->setEnabled(!stack);
    stack_list->setEnabled(stack);
    copy_check->setEnabled(stack);

    cell_info = addInfoLabel(side);

    connect(canvas, &PPUImageView::clicked, this, [this](int x, int y) {
        cell_x = x;
        cell_y = y;
        gv::TilemapCell cell;
        runOnCore([&] { cell = gv::tilemap_cell(shownState(), cell_x, cell_y); });
        showCellInfo(cell);
    });

    resize(560, 500);
    refresh();
}

void GBTilemapViewerWindow::showCellInfo(const gv::TilemapCell &cell)
{
    if (cell_x < 0)
    {
        cell_info->clear();
        return;
    }
    if (cell.cgb)
        cell_info->setText(tr("Cell %1,%2  map %3\nTile %4  attr %5 (pal %6 bank %7)")
                               .arg(cell.x)
                               .arg(cell.y)
                               .arg(hex(cell.map_address, 4))
                               .arg((int)cell.tile)
                               .arg(hex(cell.attr, 2))
                               .arg(cell.attr & 7)
                               .arg((cell.attr >> 3) & 1));
    else
        cell_info->setText(tr("Cell %1,%2  map %3\nTile %4")
                               .arg(cell.x)
                               .arg(cell.y)
                               .arg(hex(cell.map_address, 4))
                               .arg((int)cell.tile));
}

gv::TilemapViewerState GBTilemapViewerWindow::shownState() const
{
    gv::TilemapViewerState shown = state;
    if (stack)
        shown.map = gv::kMapBG;
    return shown;
}

pv::Pixel GBTilemapViewerWindow::renderMap(pv::Image &out, bool for_export, bool overlays,
                                           const layerstack::Order *rows)
{
    if (!stack)
    {
        gv::TilemapViewerState plain = state;
        if (!overlays)
        {
            plain.show_grid = false;
            plain.show_viewport = false;
        }
        return gv::render_tilemap(plain, out, for_export);
    }

    layerstack::GbParams params;
    params.tile_data = state.tile_data;
    params.key_color0 = state.background != gv::kMapBackgroundPalette;
    params.background = pv::viewer_bg_color(
        params.key_color0 ? state.background - 1 : pv::kViewerBgTransparent, for_export);
    const pv::Pixel fill = pv::viewer_bg_color(
        params.key_color0 ? state.background - 1 : pv::kViewerBgTransparent, false);
    layerstack::render_gb(params, rows ? *rows : order, stack_canvas);
    out.pixels = stack_canvas.pixels;
    out.width = stack_canvas.width;
    out.height = stack_canvas.height;

    if (!overlays)
        return fill;
    if (state.show_grid)
        draw_map_grid(out);
    if (state.show_viewport)
    {
        SgbPpuRegs r;
        S9xSGBGetPpuRegs(&r);
        outline_viewport(out, r.scx, r.scy);
    }
    return fill;
}

void GBTilemapViewerWindow::refresh()
{
    gv::TilemapCell cell;
    std::vector<int> hardware;
    int profile_system = layerstack::kProfileGb;
    pv::Pixel fill = 0;
    runOnCore([&] {
        fill = renderMap(picture, false, true);
        hardware = layerstack::gb_hardware_rows();
        profile_system = layerstack::gb_profile_system();
        if (cell_x >= 0)
            cell = gv::tilemap_cell(shownState(), cell_x, cell_y);
    });
    stack_list->sync(hardware, 0);
    stack_list->setProfileSystem(profile_system);
    canvas->setImage(picture);
    canvas->setBackgroundAround(QColor::fromRgb(fill));
    showCellInfo(cell);
}

pv::Image GBTilemapViewerWindow::exportPicture()
{
    // Grid and viewport are reading aids, not part of the map.
    pv::Image exported;
    // Read on this thread: the list's highlight is a widget's.
    const layerstack::Order rows = copy_check->isChecked() ? stack_list->highlightedOrder() : order;
    runOnCore([&] { renderMap(exported, true, false, &rows); });
    return exported;
}

/* ---- GB Sprite Viewer ---------------------------------------------------- */

GBSpriteViewerWindow::GBSpriteViewerWindow(EmuMainWindow *parent, EmuApplication *app_)
    : PPUViewerWindow(parent, app_, tr("GB Sprite Viewer"))
{
    auto prefs = &app->config->viewers[EmuConfig::eViewerGBSprite];
    state.show_viewport = prefs->overlay;
    if (prefs->background >= 0 && prefs->background < pv::kViewerBgCount)
        state.background = prefs->background;
    canvas = new PPUImageView;
    auto side = buildFrame(this, tr("Sprites"), canvas, [this] { return exportPicture(); },
                           QStringLiteral("gb_sprites.png"));

    auto viewport_check = new QCheckBox(tr("Show screen"));
    viewport_check->setChecked(state.show_viewport);
    connect(viewport_check, &QCheckBox::toggled, this, [this, prefs](bool checked) {
        state.show_viewport = checked;
        prefs->overlay = checked;
        refresh();
    });
    setControlTip(viewport_check, tr("Outline the 160x144 screen. Sprites outside it are off screen."));
    addUpdateRows(this, side, canvas, prefs, viewport_check);

    auto form = new QGridLayout;
    form->setHorizontalSpacing(6);
    int row = 0;

    form->addWidget(new QLabel(tr("Sprite:")), row, 0);
    auto sprite_spin = new QSpinBox;
    sprite_spin->setRange(0, gv::kSpriteCount - 1);
    connect(sprite_spin, &QSpinBox::valueChanged, this, [this](int value) {
        state.selected = value;
        refresh();
    });
    setControlTip(sprite_spin, tr("The sprite to describe and highlight, 0-39."));
    form->addWidget(sprite_spin, row++, 1);

    form->addWidget(new QLabel(tr("Background:")), row, 0);
    auto background_combo = new QComboBox;
    for (int i = 0; i < pv::kViewerBgCount; i++)
        background_combo->addItem(tr(pv::viewer_bg_name(i)));
    background_combo->setCurrentIndex(state.background);
    connect(background_combo, &QComboBox::currentIndexChanged, this, [this, prefs](int index) {
        state.background = index;
        prefs->background = index;
        refresh();
    });
    setControlTip(background_combo, tr("What shows behind the sprites. Transparent exports as see-through PNG pixels."));
    form->addWidget(background_combo, row++, 1);

    // OAM flag bit 7 picks which side of the BG's colours 1-3 a sprite is on.
    auto above_check = new QCheckBox(tr("Above BG"));
    above_check->setChecked(state.show_above);
    connect(above_check, &QCheckBox::toggled, this, [this](bool checked) {
        state.show_above = checked;
        refresh();
    });
    setControlTip(above_check, tr("Show the sprites drawn above the background."));
    form->addWidget(above_check, row, 0);
    auto behind_check = new QCheckBox(tr("Behind BG"));
    behind_check->setChecked(state.show_behind);
    connect(behind_check, &QCheckBox::toggled, this, [this](bool checked) {
        state.show_behind = checked;
        refresh();
    });
    setControlTip(behind_check, tr("Show the sprites drawn behind the background's colors 1-3."));
    form->addWidget(behind_check, row++, 1);

    auto on_top_check = new QCheckBox(tr("Selected sprite on top"));
    on_top_check->setChecked(state.selected_on_top);
    connect(on_top_check, &QCheckBox::toggled, this, [this](bool checked) {
        state.selected_on_top = checked;
        refresh();
    });
    setControlTip(on_top_check, tr("Draw the selected sprite over the others."));
    form->addWidget(on_top_check, row++, 0, 1, 2);
    side->addLayout(form);

    sprite_info = addInfoLabel(side);

    resize(560, 440);
    refresh();
}

void GBSpriteViewerWindow::refresh()
{
    gv::SpriteInfo s;
    runOnCore([&] {
        gv::render_sprites(state, picture);
        s = gv::sprite_info(state.selected);
    });
    canvas->setImage(picture);
    // Around the picture too: its background (Transparent's dark grey on screen).
    canvas->setBackgroundAround(QColor::fromRgb(pv::viewer_bg_color(state.background, false)));

    if (!s.valid)
    {
        sprite_info->clear();
        return;
    }
    const QString flips = QString((s.flags & 0x40) ? "Yflip " : "") +
                          ((s.flags & 0x20) ? "Xflip " : "") + ((s.flags & 0x80) ? "BGprio" : "");
    QString text = tr("Sprite %1\nX %2 Y %3 (screen %4,%5)\nTile %6  flags %7")
                       .arg(state.selected)
                       .arg(s.x)
                       .arg(s.y)
                       .arg(s.x - 8)
                       .arg(s.y - 16)
                       .arg(s.tile)
                       .arg(hex(s.flags, 2));
    if (s.cgb)
        text += tr("\npal %1 bank %2  %3").arg(s.flags & 7).arg((s.flags >> 3) & 1).arg(flips);
    else
        text += tr("\nOBP%1  %2").arg((s.flags >> 4) & 1).arg(flips);
    sprite_info->setText(text);
}

pv::Image GBSpriteViewerWindow::exportPicture()
{
    // The screen outline is a reading aid, and Transparent exports as alpha 0.
    pv::Image exported;
    gv::SpriteViewerState plain = state;
    plain.show_viewport = false;
    runOnCore([&] { gv::render_sprites(plain, exported, true); });
    return exported;
}
