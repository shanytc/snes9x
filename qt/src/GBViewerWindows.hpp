#pragma once
#include "PPUViewerWindow.hpp"
#include "common/video/gb_ppu_viewer.hpp"
#include "common/video/layer_stack.hpp"

class LayerStackListWidget;
class QCheckBox;
class QComboBox;
class QLabel;

/* Tools > GB Tile Viewer, as win32's CGBTileViewerDlg offers it:
 * the 384 tiles of one VRAM bank through a DMG, CGB or SGB palette. */
class GBTileViewerWindow : public PPUViewerWindow
{
    Q_OBJECT

  public:
    GBTileViewerWindow(EmuMainWindow *parent, EmuApplication *app);

  protected:
    void refresh() override;

  private:
    void showTileInfo();
    void exportTiles(bool to_clipboard);

    gbviewer::TileViewerState state;
    ppuviewer::Image picture;
    int selected_tile = -1;

    QLabel *tile_info = nullptr;
    PPUImageView *canvas = nullptr;
};

/* Tools > GB Tilemap Viewer, as win32's CGBTilemapViewerDlg
 * offers it: the BG or window map, with the screen the game is scrolled to. */
class GBTilemapViewerWindow : public PPUViewerWindow
{
    Q_OBJECT

  public:
    GBTilemapViewerWindow(EmuMainWindow *parent, EmuApplication *app);

  protected:
    void refresh() override;

  private:
    void showCellInfo(const gbviewer::TilemapCell &cell);
    void exportMap(bool to_clipboard);
    /* The map, or the Layer stack in BG map space; `overlays` adds the grid
     * and viewport. Core thread. */
    void renderMap(ppuviewer::Image &out, bool for_export, bool overlays,
                   const layerstack::Order *rows = nullptr); // null: the list's order
    /* The state with the map the canvas shows: the stack is always the BG's. */
    gbviewer::TilemapViewerState shownState() const;

    gbviewer::TilemapViewerState state;
    ppuviewer::Image picture;
    int cell_x = -1, cell_y = -1; // source pixel of the picked cell
    bool stack = false;
    layerstack::Order order{ layerstack::kGbRowCount };
    layerstack::Canvas stack_canvas;

    QComboBox *map_combo = nullptr;
    LayerStackListWidget *stack_list = nullptr;
    QCheckBox *copy_check = nullptr;
    QLabel *cell_info = nullptr;
    PPUImageView *canvas = nullptr;
};

/* Tools > GB Sprite Viewer, as win32's CGBSpriteViewerDlg offers
 * it: all 40 objects where OAM puts them, the visible screen outlined, and one
 * picked out for its attributes. */
class GBSpriteViewerWindow : public PPUViewerWindow
{
    Q_OBJECT

  public:
    GBSpriteViewerWindow(EmuMainWindow *parent, EmuApplication *app);

  protected:
    void refresh() override;

  private:
    void exportSprites(bool to_clipboard);

    gbviewer::SpriteViewerState state;
    ppuviewer::Image picture;

    QLabel *sprite_info = nullptr;
    PPUImageView *canvas = nullptr;
};
