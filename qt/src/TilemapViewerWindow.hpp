#pragma once
#include "PPUViewerWindow.hpp"
#include "common/video/layer_stack.hpp"

class LayerStackListWidget;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QSpinBox;

/* Tools > SNES Tilemap Viewer, as win32's CTilemapViewerDlg offers
 * it: one background layer drawn whole, either as the PPU has it set up or
 * as a screen mode, map and character addresses the user names instead. */
class TilemapViewerWindow : public PPUViewerWindow
{
    Q_OBJECT

  public:
    TilemapViewerWindow(EmuMainWindow *parent, EmuApplication *app);

  protected:
    void refresh() override;

  private:
    void createWidgets();
    void applyEnabledState();
    void seedAutomaticFields(const ppuviewer::TilemapInfo &info);
    void readOverrideFields();
    void rerender();
    /* The picture without overlays, for Copy, Export and the selection tools. */
    ppuviewer::Image exportPicture();

    /* What the Layer stack was drawn from, for the info text. */
    struct StackInfo
    {
        int mode = 0, base = 0, tile = 8, hofs = 0, vofs = 0;
    };
    /* Every layer in `rows`, in the selected BG's map space. Core thread. */
    StackInfo renderStack(ppuviewer::Image &out, bool for_export, const layerstack::Order &rows);

    ppuviewer::TilemapViewerState state;
    ppuviewer::Image picture;
    bool stack = false;
    layerstack::Order order{ layerstack::kSnesRowCount };
    layerstack::Canvas stack_canvas;

    /* Only the controls something outside createWidgets() reads or writes. */
    QCheckBox *override_check = nullptr;
    QCheckBox *low_check = nullptr;
    QCheckBox *high_check = nullptr;
    QCheckBox *copy_check = nullptr;
    LayerStackListWidget *stack_list = nullptr;
    QSpinBox *mode_spin = nullptr;
    QComboBox *bit_depth_combo = nullptr;
    QComboBox *map_size_combo = nullptr;
    QComboBox *tile_size_combo = nullptr;
    QLineEdit *map_address_edit = nullptr;
    QLineEdit *tile_address_edit = nullptr;
    QLabel *info_label = nullptr;
    PPUImageView *canvas = nullptr;
};
