#include "TilemapViewerWindow.hpp"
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
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QSplitter>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

// Last, so snes9x.h's macros don't leak into the Qt headers above.
#include "snes9x.h"
#include "ppu.h"
#include "common/video/viewer_source.hpp"

namespace pv = ppuviewer;

namespace
{

QString hex16(uint32_t value)
{
    return QStringLiteral("0x") +
           QString::number(value & 0xFFFF, 16).toUpper().rightJustified(4, QLatin1Char('0'));
}

/* The grid over the Layer stack, in the viewers' grid colour. */
void draw_grid(pv::Image &image, int cell)
{
    for (int y = 0; y < image.height; y++)
        for (int x = 0; x < image.width; x++)
            if (x % cell == 0 || y % cell == 0)
                image.row(y)[x] = 0x80808080u;
}

const int kPanelWidth = 260; // the info panel as made

// The bar between the panel and the map: a double-click brings the whole panel back.
class PanelSplitter : public QSplitter
{
  public:
    using QSplitter::QSplitter;
    std::function<void()> on_double_click;

  protected:
    QSplitterHandle *createHandle() override
    {
        return new Handle(orientation(), this);
    }

  private:
    class Handle : public QSplitterHandle
    {
      public:
        using QSplitterHandle::QSplitterHandle;

      protected:
        void mouseDoubleClickEvent(QMouseEvent *) override
        {
            auto owner = static_cast<PanelSplitter *>(splitter());
            if (owner->on_double_click)
                owner->on_double_click();
        }
    };
};

} // namespace

TilemapViewerWindow::TilemapViewerWindow(EmuMainWindow *parent, EmuApplication *app_)
    : PPUViewerWindow(parent, app_, tr("SNES Tilemap Viewer"))
{
    const auto &prefs = app->config->viewers[EmuConfig::eViewerTilemap];
    state.show_grid = prefs.grid;
    if (prefs.background >= 0 && prefs.background < pv::kTilemapBackgroundCount)
        state.background = prefs.background;
    stack = prefs.layer_stack;
    createWidgets();
    resize(800, 620);
    refresh();
}

void TilemapViewerWindow::createWidgets()
{
    auto &prefs = app->config->viewers[EmuConfig::eViewerTilemap];
    auto outer = new QHBoxLayout(this);

    auto side = new QVBoxLayout;
    side->setSpacing(6);

    auto top_row = new QHBoxLayout;
    top_row->addWidget(new QLabel(tr("Zoom:")));
    auto zoom_combo = new QComboBox;
    ppuFillZoomCombo(zoom_combo, prefs.zoom);
    connect(zoom_combo, &QComboBox::currentIndexChanged, this, [this](int index) {
        canvas->setZoom(index + 1);
        app->config->viewers[EmuConfig::eViewerTilemap].zoom = index + 1;
    });
    setControlTip(zoom_combo, tr("Zoom of the picture."));
    top_row->addWidget(zoom_combo);
    auto grid_check = new QCheckBox(tr("Show Grid"));
    grid_check->setChecked(state.show_grid);
    connect(grid_check, &QCheckBox::toggled, this, [this](bool checked) {
        state.show_grid = checked;
        app->config->viewers[EmuConfig::eViewerTilemap].grid = checked;
        rerender();
    });
    setControlTip(grid_check, tr("Draw lines between tiles. Copy and Export leave them out."));
    top_row->addWidget(grid_check);
    top_row->addStretch();
    side->addLayout(top_row);

    auto background_row = new QHBoxLayout;
    background_row->addWidget(new QLabel(tr("Background:")));
    auto background_combo = new QComboBox;
    for (int i = 0; i < pv::kTilemapBackgroundCount; i++)
        background_combo->addItem(tr(pv::tilemap_background_name(i)));
    background_combo->setCurrentIndex(state.background);
    connect(background_combo, &QComboBox::currentIndexChanged, this, [this](int index) {
        state.background = index;
        app->config->viewers[EmuConfig::eViewerTilemap].background = index;
        rerender();
    });
    setControlTip(background_combo, tr("What shows where no tile has a pixel: the game's backdrop color, or a key color. Transparent exports as see-through PNG pixels."));
    background_row->addWidget(background_combo, 1);
    side->addLayout(background_row);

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

    auto custom_mode_check = new QCheckBox(tr("Custom Screen Mode"));
    connect(custom_mode_check, &QCheckBox::toggled, this, [this](bool checked) {
        state.custom_screen_mode = checked;
        if (checked)
            state.custom_mode = mode_spin->value();
        applyEnabledState();
        rerender();
    });
    setControlTip(custom_mode_check, tr("Draw the map in a screen mode (0-7) of your choice instead of the game's."));
    side->addWidget(custom_mode_check);

    auto mode_row = new QHBoxLayout;
    mode_row->addWidget(new QLabel(tr("Mode:")));
    mode_spin = new QSpinBox;
    mode_spin->setRange(0, 7);
    mode_spin->setValue(state.custom_mode);
    connect(mode_spin, &QSpinBox::valueChanged, this, [this](int value) {
        if (!state.custom_screen_mode)
            return;
        state.custom_mode = value;
        rerender();
    });
    setControlTip(mode_spin, tr("The screen mode to draw with, 0-7."));
    mode_row->addWidget(mode_spin);
    mode_row->addStretch();
    side->addLayout(mode_row);

    auto bg_row = new QHBoxLayout;
    bg_row->addWidget(new QLabel(tr("BG:")));
    QRadioButton *bg_radios[4];
    const QString bg_tips[4] = {
        tr("Show background layer 1. In the Layer stack, the layer whose map and scroll the picture follows."),
        tr("Show background layer 2. In the Layer stack, the layer whose map and scroll the picture follows."),
        tr("Show background layer 3. In the Layer stack, the layer whose map and scroll the picture follows."),
        tr("Show background layer 4. In the Layer stack, the layer whose map and scroll the picture follows."),
    };
    for (int i = 0; i < 4; i++)
    {
        bg_radios[i] = new QRadioButton(QString::number(i + 1));
        setControlTip(bg_radios[i], bg_tips[i]);
        bg_row->addWidget(bg_radios[i]);
    }
    // Picked before the connections, so the initial state does not render
    // through a canvas that does not exist yet.
    bg_radios[0]->setChecked(true);
    for (int i = 0; i < 4; i++)
        connect(bg_radios[i], &QRadioButton::toggled, this, [this, i](bool checked) {
            if (!checked)
                return;
            state.bg = i;
            rerender();
        });
    bg_row->addStretch();
    side->addLayout(bg_row);

    override_check = new QCheckBox(tr("Override Tilemap"));
    connect(override_check, &QCheckBox::toggled, this, [this](bool checked) {
        state.override_tilemap = checked;
        if (checked)
            readOverrideFields();
        applyEnabledState();
        rerender();
    });
    setControlTip(override_check, tr("Read the map from settings of your own instead of the layer's registers: depth, map size and address, tile size and address."));
    side->addWidget(override_check);

    auto form = new QGridLayout;
    int row = 0;

    form->addWidget(new QLabel(tr("Bit Depth:")), row, 0);
    bit_depth_combo = new QComboBox;
    bit_depth_combo->addItems({ tr("2bpp"), tr("4bpp"), tr("8bpp"), tr("Mode 7") });
    bit_depth_combo->setCurrentIndex(state.override_bit_depth);
    form->addWidget(bit_depth_combo, row++, 1);

    form->addWidget(new QLabel(tr("Map Size:")), row, 0);
    map_size_combo = new QComboBox;
    map_size_combo->addItems({ QStringLiteral("32x32"), QStringLiteral("64x32"),
                               QStringLiteral("32x64"), QStringLiteral("64x64") });
    form->addWidget(map_size_combo, row++, 1);

    form->addWidget(new QLabel(tr("Map Addr:")), row, 0);
    map_address_edit = new QLineEdit(QStringLiteral("0x0000"));
    form->addWidget(map_address_edit, row++, 1);

    form->addWidget(new QLabel(tr("Tile Size:")), row, 0);
    tile_size_combo = new QComboBox;
    tile_size_combo->addItems({ QStringLiteral("8x8"), QStringLiteral("16x16") });
    form->addWidget(tile_size_combo, row++, 1);

    form->addWidget(new QLabel(tr("Tile Addr:")), row, 0);
    tile_address_edit = new QLineEdit(QStringLiteral("0x0000"));
    form->addWidget(tile_address_edit, row++, 1);

    for (auto *combo : { bit_depth_combo, map_size_combo, tile_size_combo })
        connect(combo, &QComboBox::currentIndexChanged, this, [this](int) {
            if (!state.override_tilemap)
                return;
            readOverrideFields();
            rerender();
        });
    for (auto *edit : { map_address_edit, tile_address_edit })
        connect(edit, &QLineEdit::textEdited, this, [this](const QString &) {
            if (!state.override_tilemap)
                return;
            readOverrideFields();
            rerender();
        });

    setControlTip(bit_depth_combo, tr("Bits per pixel of the tiles."));
    setControlTip(map_size_combo, tr("The map's size in tiles."));
    setControlTip(map_address_edit, tr("Where the map starts in VRAM, in hex."));
    setControlTip(tile_size_combo, tr("8x8 or 16x16 tiles."));
    setControlTip(tile_address_edit, tr("Where the tiles start in VRAM, in hex."));
    side->addLayout(form);

    auto priority_row = new QHBoxLayout;
    priority_row->addWidget(new QLabel(tr("Priority:")));
    low_check = new QCheckBox(tr("Low"));
    low_check->setChecked(state.show_low);
    high_check = new QCheckBox(tr("High"));
    high_check->setChecked(state.show_high);
    connect(low_check, &QCheckBox::toggled, this, [this](bool checked) {
        state.show_low = checked;
        rerender();
    });
    connect(high_check, &QCheckBox::toggled, this, [this](bool checked) {
        state.show_high = checked;
        rerender();
    });
    setControlTip(low_check, tr("Show the tiles drawn behind (priority bit clear)."));
    setControlTip(high_check, tr("Show the tiles drawn in front (priority bit set)."));
    priority_row->addWidget(low_check);
    priority_row->addWidget(high_check);
    priority_row->addStretch();
    side->addLayout(priority_row);

    // Every layer at once, front to back in an order the user rearranges.
    auto stack_check = new QCheckBox(tr("Layer stack (drag to reorder)"));
    stack_check->setChecked(stack);
    connect(stack_check, &QCheckBox::toggled, this, [this](bool checked) {
        stack = checked;
        app->config->viewers[EmuConfig::eViewerTilemap].layer_stack = checked;
        applyEnabledState();
        rerender();
    });
    setControlTip(stack_check, tr("Draw every layer, sprites included, in one picture, front to back in the list's order."));
    side->addWidget(stack_check);
    stack_list = new LayerStackListWidget(&order, layerstack::snes_row_name, layerstack::kProfileSnes);
    connect(stack_list, &LayerStackListWidget::changed, this, [this] { rerender(); });
    side->addWidget(stack_list);
    copy_check = new QCheckBox(tr("Copy highlighted layers only"));
    copy_check->setChecked(prefs.copy_highlighted);
    connect(copy_check, &QCheckBox::toggled, this, [this](bool checked) {
        app->config->viewers[EmuConfig::eViewerTilemap].copy_highlighted = checked;
    });
    setControlTip(copy_check, tr("Copy and Export take only the highlighted rows of the Layer stack, without unticking the others. With no row highlighted, every shown row."));
    side->addWidget(copy_check);

    info_label = new QLabel;
    info_label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    info_label->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    side->addWidget(info_label);
    side->addStretch();

    auto side_widget = new QWidget;
    side_widget->setLayout(side);

    auto canvas_box = new QGroupBox(tr("Tilemap"));
    auto canvas_layout = new QVBoxLayout(canvas_box);
    canvas_layout->setContentsMargins(4, 4, 4, 4);
    canvas = new PPUImageView;
    canvas->setZoom(prefs.zoom);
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
    canvas_layout->addWidget(marqueeArea(canvas, [this] { return exportPicture(); }, QStringLiteral("tilemap.png")));

    // A draggable bar between the panel and the map; dragged to the edge, the panel hides.
    auto splitter = new PanelSplitter(Qt::Horizontal);
    splitter->addWidget(side_widget);
    splitter->addWidget(canvas_box);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setCollapsible(0, true);
    splitter->setCollapsible(1, false);
    const int width = prefs.panel_width >= 0 ? prefs.panel_width : kPanelWidth;
    splitter->setSizes({ width, std::max(1, 800 - width) });
    connect(splitter, &QSplitter::splitterMoved, this, [this, splitter] {
        app->config->viewers[EmuConfig::eViewerTilemap].panel_width = splitter->sizes().value(0);
    });
    splitter->on_double_click = [this, splitter] {
        const QList<int> sizes = splitter->sizes();
        const int total = sizes.value(0) + sizes.value(1);
        splitter->setSizes({ kPanelWidth, std::max(1, total - kPanelWidth) });
        app->config->viewers[EmuConfig::eViewerTilemap].panel_width = splitter->sizes().value(0);
    };
    outer->addWidget(splitter);

    applyEnabledState();
}

void TilemapViewerWindow::applyEnabledState()
{
    mode_spin->setEnabled(state.custom_screen_mode);
    for (auto *widget : { (QWidget *)bit_depth_combo, (QWidget *)map_size_combo,
                          (QWidget *)map_address_edit, (QWidget *)tile_size_combo,
                          (QWidget *)tile_address_edit })
        widget->setEnabled(state.override_tilemap && !stack);

    // The stack draws every layer from the registers: no override or filter.
    override_check->setEnabled(!stack);
    low_check->setEnabled(!stack);
    high_check->setEnabled(!stack);
    stack_list->setEnabled(stack);
    copy_check->setEnabled(stack);
}

void TilemapViewerWindow::readOverrideFields()
{
    state.override_bit_depth = bit_depth_combo->currentIndex();
    state.override_map_size = map_size_combo->currentIndex();
    state.override_tile_size = tile_size_combo->currentIndex();

    uint32_t value;
    if (pv::parse_hex(map_address_edit->text().toStdString(), &value))
        state.override_map_address = value & 0xFFFF;
    if (pv::parse_hex(tile_address_edit->text().toStdString(), &value))
        state.override_tile_address = value & 0xFFFF;
}

/* While the override is off the fields show what the PPU actually has, so
 * turning it on starts from the live configuration rather than from zero. */
void TilemapViewerWindow::seedAutomaticFields(const pv::TilemapInfo &info)
{
    if (!state.custom_screen_mode)
    {
        const QSignalBlocker blocker(mode_spin);
        mode_spin->setValue(info.mode);
    }
    if (state.override_tilemap)
        return;

    const QSignalBlocker depth_blocker(bit_depth_combo);
    const QSignalBlocker size_blocker(map_size_combo);
    const QSignalBlocker tile_blocker(tile_size_combo);
    const QSignalBlocker map_blocker(map_address_edit);
    const QSignalBlocker tile_address_blocker(tile_address_edit);

    bit_depth_combo->setCurrentIndex(info.mode7 ? pv::kTilemapMode7
                                                : pv::tilemap_bit_depth_index(info.bpp));
    map_size_combo->setCurrentIndex((info.width_tiles == 64 ? 1 : 0) |
                                    (info.height_tiles == 64 ? 2 : 0));
    tile_size_combo->setCurrentIndex(info.tile_size == 16 ? 1 : 0);
    map_address_edit->setText(hex16(info.map_address));
    tile_address_edit->setText(hex16(info.tile_address));
}

TilemapViewerWindow::StackInfo TilemapViewerWindow::renderStack(pv::Image &out, bool for_export,
                                                                 const layerstack::Order &rows)
{
    StackInfo s;
    // Through the viewer's copy while Auto update is off.
    const SPPU &ppu = S9xViewPPU();
    s.mode = state.custom_screen_mode ? (state.custom_mode & 7) : (ppu.BGMode & 7);

    pv::Pixel palette[256];
    pv::snapshot_palette(palette);
    layerstack::SnesParams params;
    params.mode = s.mode;
    params.base_bg = state.bg;
    params.palette = palette;
    params.background = pv::tilemap_background_color(state.background, palette, for_export);
    s.base = layerstack::render_snes(params, rows, stack_canvas);
    s.tile = (s.mode == 7 || !ppu.BG[s.base].BGSize) ? 8 : 16;
    s.hofs = ppu.BG[s.base].HOffset & 0x3FF;
    s.vofs = ppu.BG[s.base].VOffset & 0x3FF;

    out.pixels = stack_canvas.pixels;
    out.width = stack_canvas.width;
    out.height = stack_canvas.height;
    if (state.show_grid && !for_export)
        draw_grid(out, s.tile);
    return s;
}

void TilemapViewerWindow::rerender()
{
    pv::TilemapInfo info;
    StackInfo stacked;
    std::vector<int> hardware;
    pv::Pixel fill = 0;
    runOnCore([&] {
        if (stack)
        {
            info = pv::resolve_tilemap(state);
            stacked = renderStack(picture, false, order);
            pv::Pixel palette[256];
            pv::snapshot_palette(palette);
            fill = pv::tilemap_background_color(state.background, palette, false);
        }
        else
            fill = pv::render_tilemap(state, picture, &info);
        hardware = layerstack::snes_hardware_rows(info.mode);
    });

    stack_list->sync(hardware, info.mode);
    canvas->setImage(picture);
    canvas->setBackgroundAround(QColor::fromRgb(fill));
    // Snap to Grid's cell: the tiles shown.
    canvas->setMarqueeGrid(stack ? stacked.tile : (info.mode7 ? 8 : info.tile_size));
    seedAutomaticFields(info);

    if (stack)
    {
        if (stacked.mode == 7)
            info_label->setText(tr("Layer stack  Mode 7\n%1x%2 px").arg(picture.width).arg(picture.height));
        else
            info_label->setText(tr("Layer stack  Mode %1\nBG%2 map  %3x%4 px\nScroll %5,%6")
                                    .arg(stacked.mode)
                                    .arg(stacked.base + 1)
                                    .arg(picture.width)
                                    .arg(picture.height)
                                    .arg(stacked.hofs)
                                    .arg(stacked.vofs));
        return;
    }

    if (!info.valid)
    {
        info_label->setText(tr("BG%1 not valid in mode %2").arg(info.bg + 1).arg(info.mode));
        return;
    }
    if (info.mode7)
    {
        info_label->setText(tr("Mode 7  128x128  8bpp"));
        return;
    }
    info_label->setText(tr("Mode %1  BG%2  %3bpp\n%4x%5 tiles  %6x%7 px\nMap @ %8\nTiles @ %9")
                            .arg(info.mode)
                            .arg(info.bg + 1)
                            .arg(info.bpp)
                            .arg(info.width_tiles)
                            .arg(info.height_tiles)
                            .arg(info.width_tiles * info.tile_size)
                            .arg(info.height_tiles * info.tile_size)
                            .arg(hex16(info.map_address))
                            .arg(hex16(info.tile_address)));
}

void TilemapViewerWindow::refresh()
{
    rerender();
}

pv::Image TilemapViewerWindow::exportPicture()
{
    /* As in the Tile Viewer, the grid overlay stays out of the file, and a
     * Transparent background exports as alpha 0. */
    pv::Image exported;
    pv::TilemapViewerState without_grid = state;
    without_grid.show_grid = false;
    // Read on this thread: the list's highlight is a widget's.
    const layerstack::Order rows = (stack && copy_check->isChecked()) ? stack_list->highlightedOrder() : order;
    runOnCore([&] {
        if (stack)
            renderStack(exported, true, rows);
        else
            pv::render_tilemap(without_grid, exported, nullptr, true);
    });
    return exported;
}
