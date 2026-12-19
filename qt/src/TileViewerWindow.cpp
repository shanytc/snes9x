#include "TileViewerWindow.hpp"
#include "EmuApplication.hpp"
#include "EmuConfig.hpp"
#include "ToolWindows.hpp"
#include "EmuMainWindow.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QVBoxLayout>

namespace pv = ppuviewer;

namespace
{

QString hex(uint32_t value, int digits)
{
    return QStringLiteral("0x") +
           QString::number(value, 16).toUpper().rightJustified(digits, QLatin1Char('0'));
}

} // namespace

TileViewerWindow::TileViewerWindow(EmuMainWindow *parent, EmuApplication *app_)
    : PPUViewerWindow(parent, app_, tr("SNES Tile Viewer"))
{
    const auto &prefs = app->config->viewers[EmuConfig::eViewerTile];
    state.show_grid = prefs.grid;
    if (prefs.background >= 0 && prefs.background < pv::kTilemapBackgroundCount)
        state.background = prefs.background;
    createWidgets();
    resize(700, 620);
    refresh();
}

void TileViewerWindow::createWidgets()
{
    auto &prefs = app->config->viewers[EmuConfig::eViewerTile];
    auto outer = new QHBoxLayout(this);

    auto side = new QVBoxLayout;
    side->setSpacing(6);

    auto top_row = new QHBoxLayout;
    top_row->addWidget(new QLabel(tr("Zoom:")));
    auto zoom_combo = new QComboBox;
    ppuFillZoomCombo(zoom_combo, prefs.zoom);
    connect(zoom_combo, &QComboBox::currentIndexChanged, this, [this](int index) {
        canvas->setZoom(index + 1);
        app->config->viewers[EmuConfig::eViewerTile].zoom = index + 1;
    });
    setControlTip(zoom_combo, tr("Zoom of the picture."));
    top_row->addWidget(zoom_combo);
    auto grid_check = new QCheckBox(tr("Show Grid"));
    grid_check->setChecked(state.show_grid);
    connect(grid_check, &QCheckBox::toggled, this, [this](bool checked) {
        state.show_grid = checked;
        app->config->viewers[EmuConfig::eViewerTile].grid = checked;
        rerender();
    });
    setControlTip(grid_check, tr("Draw lines between tiles. Copy and Export leave them out."));
    top_row->addWidget(grid_check);
    top_row->addStretch();
    side->addLayout(top_row);

    auto update_row = new QHBoxLayout;
    auto auto_update_check = new QCheckBox(tr("Auto update"));
    auto_update_check->setChecked(true);
    connect(auto_update_check, &QCheckBox::toggled, this,
            [this](bool checked) { setAutoUpdate(checked); });
    setControlTip(auto_update_check, tr("Redraw as the game runs. Off: the picture stays on the current frame, whatever you click, until Refresh."));
    update_row->addWidget(auto_update_check);
    auto refresh_button = new QPushButton(tr("Refresh"));
    connect(refresh_button, &QPushButton::clicked, this, [this] { refreshNow(); });
    setControlTip(refresh_button, tr("Redraw now. With Auto update off, this takes the current frame."));
    update_row->addWidget(refresh_button);
    update_row->addStretch();
    side->addLayout(update_row);

    auto rate_row = new QHBoxLayout;
    rate_row->addWidget(new QLabel(tr("Rate:")));
    auto rate_combo = makeRateCombo(&prefs.rate_ms);
    setControlTip(rate_combo, tr("How often Auto update redraws: every frame, or at most once per 0.25 to 2 seconds. A slower rate costs less speed."));
    rate_row->addWidget(rate_combo);
    rate_row->addStretch();
    side->addLayout(rate_row);

    auto form = new QGridLayout;
    form->setHorizontalSpacing(6);
    int row = 0;

    form->addWidget(new QLabel(tr("Source:")), row, 0);
    source_combo = new QComboBox;
    for (int i = 0; i < pv::kSourceCount; i++)
        source_combo->addItem(tr(pv::source_name(i)));
    connect(source_combo, &QComboBox::currentIndexChanged, this, [this](int index) {
        state.source = index;
        state.address = 0;
        selected_tile = -1;
        showAddress();
        showTileInfo();
        rerender();
    });
    setControlTip(source_combo, tr("Where the tile bytes come from: video RAM, the CPU's address space, the cartridge's ROM or RAM, or the SA-1 / Super FX chip's bus."));
    form->addWidget(source_combo, row++, 1, 1, 2);

    form->addWidget(new QLabel(tr("Address:")), row, 0);
    auto address_row = new QHBoxLayout;
    address_edit = new QLineEdit;
    connect(address_edit, &QLineEdit::textEdited, this, [this](const QString &text) {
        uint32_t value;
        if (!pv::parse_hex(text.toStdString(), &value))
            return;
        state.address = pv::align_address(state.bit_depth,
                                          value & pv::address_mask(state.source));
        rerender();
    });
    setControlTip(address_edit, tr("The first byte shown, in hex."));
    address_row->addWidget(address_edit);
    /* The auto-repeat matches win32's subclassed step buttons: hold one down
     * and it keeps walking through the source. */
    auto prev_button = new QPushButton(QStringLiteral("<"));
    prev_button->setAutoRepeat(true);
    prev_button->setMaximumWidth(28);
    connect(prev_button, &QPushButton::clicked, this, [this] {
        pv::step_address(state, false);
        showAddress();
        rerender();
    });
    setControlTip(prev_button, tr("Back one screen of tiles; hold to keep going."));
    address_row->addWidget(prev_button);
    auto next_button = new QPushButton(QStringLiteral(">"));
    next_button->setAutoRepeat(true);
    next_button->setMaximumWidth(28);
    connect(next_button, &QPushButton::clicked, this, [this] {
        pv::step_address(state, true);
        showAddress();
        rerender();
    });
    setControlTip(next_button, tr("Forward one screen of tiles; hold to keep going."));
    address_row->addWidget(next_button);
    form->addLayout(address_row, row++, 1, 1, 2);

    form->addWidget(new QLabel(tr("Bit Depth:")), row, 0);
    bit_depth_combo = new QComboBox;
    for (int i = 0; i < pv::kBitDepthCount; i++)
        bit_depth_combo->addItem(tr(pv::bit_depth_name(i)));
    bit_depth_combo->setCurrentIndex(state.bit_depth);
    connect(bit_depth_combo, &QComboBox::currentIndexChanged, this, [this](int index) {
        state.bit_depth = index;
        selected_tile = -1;
        showTileInfo();
        rerender();
    });
    setControlTip(bit_depth_combo, tr("How the bytes are read as pixels: 2, 4 or 8 bits per pixel (4, 16 or 256 colors), or Mode 7's layout. Pick the depth the layer or sprite uses."));
    form->addWidget(bit_depth_combo, row++, 1, 1, 2);

    form->addWidget(new QLabel(tr("Width:")), row, 0);
    auto width_spin = new QSpinBox;
    width_spin->setRange(8, 64);
    width_spin->setValue(state.width_tiles);
    connect(width_spin, &QSpinBox::valueChanged, this, [this](int value) {
        state.width_tiles = value;
        rerender();
    });
    setControlTip(width_spin, tr("Tiles per row, 8 to 64."));
    form->addWidget(width_spin, row++, 1);

    form->addWidget(new QLabel(tr("Layout:")), row, 0);
    auto layout_combo = new QComboBox;
    for (int i = 0; i < pv::kTileLayoutCount; i++)
        layout_combo->addItem(tr(pv::tile_layout_name(i)));
    connect(layout_combo, &QComboBox::currentIndexChanged, this, [this](int index) {
        state.layout = index;
        selected_tile = -1;
        showTileInfo();
        rerender();
    });
    setControlTip(layout_combo, tr("Normal: tiles in memory order. 8x16 and 16x16 put the tiles of each 8x16 or 16x16 sprite together, as the PPU joins them."));
    form->addWidget(layout_combo, row++, 1, 1, 2);

    side->addLayout(form);

    cgram_check = new QCheckBox(tr("Use CGRAM"));
    cgram_check->setChecked(state.use_cgram);
    connect(cgram_check, &QCheckBox::toggled, this, [this](bool checked) {
        state.use_cgram = checked;
        rerender();
    });
    setControlTip(cgram_check, tr("Color the tiles with the game's palette (CGRAM). Off: shades of grey, handy when the palette is black."));
    side->addWidget(cgram_check);

    auto background_row = new QHBoxLayout;
    background_row->addWidget(new QLabel(tr("Background:")));
    auto background_combo = new QComboBox;
    for (int i = 0; i < pv::kTilemapBackgroundCount; i++)
        background_combo->addItem(tr(pv::tilemap_background_name(i)));
    background_combo->setCurrentIndex(state.background);
    connect(background_combo, &QComboBox::currentIndexChanged, this, [this](int index) {
        state.background = index;
        app->config->viewers[EmuConfig::eViewerTile].background = index;
        rerender();
    });
    setControlTip(background_combo, tr("What shows where a tile has no pixel: the game's backdrop color, or a key color. Transparent exports as see-through PNG pixels."));
    background_row->addWidget(background_combo, 1);
    side->addLayout(background_row);

    auto palette_box = new QGroupBox(tr("Palette (click to select offset)"));
    auto palette_layout = new QVBoxLayout(palette_box);
    palette_view = new PPUPaletteView;
    connect(palette_view, &PPUPaletteView::selectionChanged, this, [this](int index) {
        state.palette_offset = index;
        // Picking a colour block only means something through the real palette.
        state.use_cgram = true;
        cgram_check->setChecked(true);
        rerender();
    });
    setControlTip(palette_view, tr("The game's 256 colors. Click one to color the tiles from that color on."));
    palette_layout->addWidget(palette_view);
    side->addWidget(palette_box);

    auto base_box = new QGroupBox(tr("Base Tile Addresses"));
    auto base_layout = new QGridLayout(base_box);
    static const char *base_labels[pv::kBaseAddressCount] = {
        QT_TR_NOOP("BG1:"), QT_TR_NOOP("BG2:"), QT_TR_NOOP("BG3:"),
        QT_TR_NOOP("BG4:"), QT_TR_NOOP("OAM1:"), QT_TR_NOOP("OAM2:"),
    };
    const QString goto_tips[pv::kBaseAddressCount] = {
        tr("Show BG1's tiles: jumps to its tile data and depth."),
        tr("Show BG2's tiles: jumps to its tile data and depth."),
        tr("Show BG3's tiles: jumps to its tile data and depth."),
        tr("Show BG4's tiles: jumps to its tile data and depth."),
        tr("Show the sprites' first tile table."),
        tr("Show the sprites' second tile table."),
    };
    for (int i = 0; i < pv::kBaseAddressCount; i++)
    {
        base_layout->addWidget(new QLabel(tr(base_labels[i])), i, 0);
        base_address_edits[i] = new QLineEdit;
        base_address_edits[i]->setReadOnly(true);
        base_layout->addWidget(base_address_edits[i], i, 1);
        auto button = new QPushButton(tr("goto"));
        connect(button, &QPushButton::clicked, this, [this, i] { gotoBaseAddress(i); });
        setControlTip(button, goto_tips[i]);
        base_layout->addWidget(button, i, 2);
    }
    side->addWidget(base_box);

    tile_info = new QLabel;
    tile_info->setTextInteractionFlags(Qt::TextSelectableByMouse);
    side->addWidget(tile_info);
    side->addStretch();

    auto side_widget = new QWidget;
    side_widget->setLayout(side);
    side_widget->setFixedWidth(260);
    outer->addWidget(side_widget);

    auto canvas_box = new QGroupBox(tr("Tiles"));
    auto canvas_layout = new QVBoxLayout(canvas_box);
    canvas_layout->setContentsMargins(4, 4, 4, 4);
    canvas = new PPUImageView;
    canvas->setZoom(prefs.zoom);
    connect(canvas, &PPUImageView::clicked, this, [this](int x, int y) {
        const int tile = pv::tile_at_pixel(state, x, y);
        if (tile < 0)
            return;
        selected_tile = tile;
        showTileInfo();
    });
    connect(canvas, &PPUImageView::contextMenuAt, this, [this](const QPoint &position) {
        QMenu menu;
        auto export_action = menu.addAction(tr("Export to PNG..."));
        auto copy_action = menu.addAction(tr("Copy to Clipboard"));
        auto chosen = menu.exec(position);
        if (chosen == export_action)
            exportFromCanvas();
        else if (chosen == copy_action)
            copyFromCanvas();
    });
    ppuConnectWheelZoom(canvas, zoom_combo);
    canvas_layout->addWidget(marqueeArea(canvas, [this] { return exportPicture(); }, QStringLiteral("tiles.png")));
    outer->addWidget(canvas_box, 1);

    showAddress();
}

void TileViewerWindow::showAddress()
{
    const int digits = state.source == pv::kSourceVRAM ? 4 : 6;
    const QSignalBlocker blocker(address_edit);
    address_edit->setText(hex(state.address & pv::address_mask(state.source), digits));
}

void TileViewerWindow::showTileInfo()
{
    if (selected_tile < 0)
    {
        tile_info->clear();
        return;
    }
    const int digits = state.source == pv::kSourceVRAM ? 4 : 6;
    tile_info->setText(tr("Selected tile #%1\nAddress %2")
                           .arg(selected_tile)
                           .arg(hex(pv::tile_address(state, selected_tile), digits)));
}

void TileViewerWindow::gotoBaseAddress(int which)
{
    uint32_t addresses[pv::kBaseAddressCount];
    int bit_depth = state.bit_depth;
    runOnCore([&] {
        pv::base_addresses(addresses);
        bit_depth = pv::base_address_bit_depth(which);
    });

    state.bit_depth = bit_depth;
    bit_depth_combo->setCurrentIndex(bit_depth);
    // The base addresses name places in VRAM, wherever the view was pointed.
    state.source = pv::kSourceVRAM;
    source_combo->setCurrentIndex(pv::kSourceVRAM);
    state.address = pv::align_address(bit_depth, addresses[which]);
    selected_tile = -1;

    showAddress();
    showTileInfo();
    rerender();
}

void TileViewerWindow::rerender()
{
    pv::Pixel palette[256];
    pv::Pixel fill = 0;
    runOnCore([&] {
        fill = pv::render_tiles(state, picture);
        pv::snapshot_palette(palette);
    });

    canvas->setImage(picture);
    canvas->setBackgroundAround(QColor::fromRgb(fill));
    palette_view->setPalette(palette);
    palette_view->setSelected(state.palette_offset);
}

void TileViewerWindow::refresh()
{
    uint32_t addresses[pv::kBaseAddressCount];
    pv::Pixel palette[256];
    pv::Pixel fill = 0;
    runOnCore([&] {
        fill = pv::render_tiles(state, picture);
        pv::base_addresses(addresses);
        pv::snapshot_palette(palette);
    });

    canvas->setImage(picture);
    canvas->setBackgroundAround(QColor::fromRgb(fill));
    palette_view->setPalette(palette);
    palette_view->setSelected(state.palette_offset);

    for (int i = 0; i < pv::kBaseAddressCount; i++)
        base_address_edits[i]->setText(hex(addresses[i], 4));
}

pv::Image TileViewerWindow::exportPicture()
{
    /* The grid is a reading aid, not part of the tiles: leave it out of the
     * file however the checkbox is set. */
    pv::Image exported;
    pv::TileViewerState without_grid = state;
    without_grid.show_grid = false;
    runOnCore([&] { pv::render_tiles(without_grid, exported, true); }); // Transparent: alpha 0
    return exported;
}
