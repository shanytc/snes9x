#pragma once
#include <QColor>
#include <QImage>
#include <QTimer>
#include <QWidget>
#include <functional>
#include <memory>

#include "common/video/ppu_viewer.hpp"

class EmuApplication;
class EmuMainWindow;
class QAbstractScrollArea;
class QComboBox;
class QKeyEvent;
struct ViewerFrozen;

/* The picture half of the Tools menu's viewers: a canvas that paints
 * one ppuviewer::Image at a whole-number zoom, reports clicks back in source
 * pixels, and asks for a context menu. Put it in a QScrollArea and it pans
 * itself; win32's dialogs drag-pan a fixed canvas instead.
 *
 * With the selection tools on (PPUViewerWindow::marqueeArea), as win32's
 * marquee: Hand (H) drags to pan and clicks as before; Rectangle Select (M)
 * draws, moves, scales on the handles and rotates just outside a corner;
 * Lasso (L) draws freehand; Magic Wand (W) picks the touching pixels of one
 * colour, a click inside deselects. Ctrl+drag adds a shape, Alt+drag cuts one
 * (the wand: Ctrl/Shift+click, Alt+click). Esc, Delete or Ctrl+D deselects,
 * Ctrl+A selects all, Ctrl+C copies, arrows nudge (Shift or Snap to Grid: a
 * cell), G toggles Snap to Grid. Space+drag and middle drag pan with any tool.
 * Ctrl+wheel steps the zoom about the pointer. */
class PPUImageView : public QWidget
{
    Q_OBJECT

  public:
    explicit PPUImageView(QWidget *parent = nullptr);
    ~PPUImageView() override;

    void setImage(const ppuviewer::Image &image);
    void setZoom(int zoom);
    int zoom() const { return zoom_factor; }
    /* Scale to the widget at the largest whole multiple that fits, centered,
     * rather than to the zoom factor. What the sprite preview wants. */
    void setFitToWidget(bool fit);
    void setBackground(QColor color);
    /* The same colour in the scroll area around the picture too, as win32 fills its canvas. */
    void setBackgroundAround(QColor color);

    const QImage &image() const { return picture; }

    /* The selection tools; `picture` renders the export picture (no grid or
     * outline), which the wand, Copy and Export read. */
    void enableMarquee(std::function<ppuviewer::Image()> picture,
                       std::function<void()> copy, std::function<void()> save_as);
    bool hasMarquee() const { return mq != nullptr; }
    /* Snap to Grid's cell in source pixels (8 unless set). */
    void setMarqueeGrid(int cell);
    bool hasSelection() const;
    /* The selected pixels of the export picture, cropped to it, alpha 0
     * outside the shape; false (and a beep) when none of the picture is in it. */
    bool selectionPicture(ppuviewer::Image &out);
    /* The export picture whole. */
    ppuviewer::Image fullPicture();

    /* The selection tools' panel calls these. */
    enum Tool { ToolHand, ToolRect, ToolLasso, ToolWand };
    Tool tool() const;
    void setTool(Tool tool);
    void runCopy();
    void runExport();

  Q_SIGNALS:
    void clicked(int x, int y); // in source pixels
    void contextMenuAt(const QPoint &global_position);
    /* Ctrl+wheel asks for this zoom (1-9); connect it to the zoom combo. */
    void wheelZoom(int zoom);

  protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

  private:
    friend class PPUViewerWindow; // hands the canvas its tool panel
    struct Marquee;
    void applySize();
    QAbstractScrollArea *scrollArea() const;
    bool sourcePixel(const QPoint &position, int *x, int *y) const;
    void marqueeChanged();
    void refreshCursor();
    void paintMarquee(QPainter &painter);

    QImage picture;
    int zoom_factor = 1;
    bool fit_to_widget = false;
    QColor background = QColor(0, 0, 0);
    int wheel_zoom = 0; // sub-notch wheel deltas, added up
    std::unique_ptr<Marquee> mq;
};

/* CGRAM as a 16x16 grid of swatches; clicking one picks the palette offset
 * the Tile Viewer indexes tiles through. */
class PPUPaletteView : public QWidget
{
    Q_OBJECT

  public:
    explicit PPUPaletteView(QWidget *parent = nullptr);

    void setPalette(const ppuviewer::Pixel colors[256]);
    void setSelected(int index);
    int selected() const { return selected_index; }

  Q_SIGNALS:
    void selectionChanged(int index);

  protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;

  private:
    ppuviewer::Pixel colors[256] = {};
    int selected_index = 0;
};

/* What the three viewer windows share: they live beside the main window for
 * "pause emulation when unfocused", they re-render on a timer while Auto
 * update is on, and every render runs on the emulation thread so the PPU
 * state it reads cannot move underneath it. */
class PPUViewerWindow : public QWidget
{
    Q_OBJECT

  public:
    PPUViewerWindow(EmuMainWindow *parent, EmuApplication *app, const QString &title);
    ~PPUViewerWindow() override;

    /* A Rate combo for Auto update (Every frame, 0.25s .. 2s), set from and
     * saved to `rate_ms` (0 = every frame); it paces the timer. */
    QComboBox *makeRateCombo(int *rate_ms);

    /* Auto update off takes a copy of what the viewer draws from (as win32's
     * viewers do), and every render reads that copy until Refresh takes a new
     * one or Auto update goes back on, so nothing done here pulls in a newer frame. */
    void setAutoUpdate(bool on);
    /* The Refresh button: with Auto update off, a new copy first. */
    void refreshNow();

    /* `canvas` in a scroll area with the selection tools' panel on its left.
     * `picture` renders the export picture; `export_name` names it ("tiles.png"). */
    QWidget *marqueeArea(PPUImageView *canvas, std::function<ppuviewer::Image()> picture,
                         const QString &export_name, Qt::Alignment alignment = Qt::AlignLeft | Qt::AlignTop);
    /* The selection, or the whole picture with none: to the clipboard, through
     * Export to PNG, or (the Save screenshot shortcut) to a numbered PNG in the
     * screenshots folder. */
    void copyFromCanvas();
    void exportFromCanvas();
    void saveFromCanvas();

  protected:
    bool event(QEvent *event) override;

    /* Runs on the emulation thread and waits for it. */
    void runOnCore(const std::function<void()> &function);
    void setUpdateInterval(int milliseconds);
    /* Re-read the PPU and repaint. Called by the timer and the Refresh button. */
    virtual void refresh() = 0;

    /* Save-as dialog plus the PNG write, with a message box if it fails. */
    void exportImage(const ppuviewer::Image &image, const QString &default_name);
    /* The picture on the clipboard, alpha kept. */
    void copyImage(const ppuviewer::Image &image);

    EmuMainWindow *main_window = nullptr;
    EmuApplication *app = nullptr;
    bool auto_update = true;

  private:
    bool isScreenshotKey(QKeyEvent *key) const;
    void freeze();

    QTimer timer;
    std::unique_ptr<ViewerFrozen> frozen;
    PPUImageView *marquee_canvas = nullptr;
    QString marquee_export_name;
};

/* A zoom combo carrying 1x..9x, with `zoom` selected. */
void ppuFillZoomCombo(QComboBox *combo, int zoom);
/* Ctrl+wheel over `canvas` picks the zoom in `combo`, whose handler zooms. */
void ppuConnectWheelZoom(PPUImageView *canvas, QComboBox *combo);

/* Exports are numbered: `default_name` ("tiles.png") comes back as the first free
 * "tiles_NNN.png" in the folder the last export went to (the screenshots folder
 * at first). Call ppuRememberExportDir with each file that was saved. */
QString ppuNumberedExportPath(const QString &default_name);
QString ppuNumberedScreenshotPath(const QString &default_name); // the same in the screenshots folder; empty: none
void ppuRememberExportDir(const QString &filename);
