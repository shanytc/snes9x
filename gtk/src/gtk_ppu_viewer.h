/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#pragma once

#include "gtk_compat.h"
#include "gtk_tool_windows.h"
#include "common/video/ppu_viewer.hpp"

#include <functional>
#include <vector>

/* Tools > SNES Tile/Tilemap/Sprite Viewer. Create makes a new copy, hidden,
 * and gtk_tool_windows.cpp shows it, on its own or as a tab (a copy per place
 * the Tool Window Manager gives it); Close closes that copy. */
Gtk::Window *S9xCreateTileViewer();
Gtk::Window *S9xCreateTilemapViewer();
Gtk::Window *S9xCreateSpriteViewer();

void S9xCloseTileViewer(Gtk::Window *window);
void S9xCloseTilemapViewer(Gtk::Window *window);
void S9xCloseSpriteViewer(Gtk::Window *window);
void S9xCloseTileViewers();      // every copy
void S9xCloseTilemapViewers();
void S9xCloseSpriteViewers();

/* Tools > GB Tile/Tilemap/Sprite Viewer: the same three for the Game Boy core
 * (gtk_gb_viewer.cpp). */
Gtk::Window *S9xCreateGBTileViewer();
Gtk::Window *S9xCreateGBTilemapViewer();
Gtk::Window *S9xCreateGBSpriteViewer();

void S9xCloseGBTileViewer(Gtk::Window *window);
void S9xCloseGBTilemapViewer(Gtk::Window *window);
void S9xCloseGBSpriteViewer(Gtk::Window *window);
void S9xCloseGBViewers();        // every copy of the three
/* Shuts every open viewer, for when the main window goes away. */
void S9xClosePPUViewers();

/* The picture half of a viewer: paints one ppuviewer::Image at a whole-number
 * zoom and reports clicks back in source pixels. Sized to the picture, so a
 * Gtk::ScrolledWindow around it pans; win32's dialogs drag-pan instead. */
class PPUImageArea : public Gtk::DrawingArea
{
  public:
    PPUImageArea();

    void set_image(const ppuviewer::Image &image);
    void set_zoom(int zoom);
    /* Scale to the widget at the largest whole multiple that fits, centered,
     * rather than to the zoom factor. What the sprite preview wants. */
    void set_fit_to_widget(bool fit);
    void set_background(ppuviewer::Pixel color);

    /* Left click, in source pixels. */
    sigc::signal<void, int, int> signal_pixel_clicked;
    /* Right click, for the export menu. */
    sigc::signal<void, GdkEventButton *> signal_menu_requested;

  protected:
    bool on_draw(const Cairo::RefPtr<Cairo::Context> &cr) override;
    bool on_button_press_event(GdkEventButton *event) override;

  private:
    int fitted_scale() const;
    void apply_size();

    Cairo::RefPtr<Cairo::ImageSurface> surface;
    int zoom = 1;
    bool fit_to_widget = false;
    ppuviewer::Pixel background = 0xFF000000u;
};

/* CGRAM as a 16x16 grid of swatches; clicking one picks the palette offset
 * the Tile Viewer indexes tiles through. */
class PPUPaletteArea : public Gtk::DrawingArea
{
  public:
    PPUPaletteArea();

    void set_colors(const ppuviewer::Pixel colors[256]);
    void set_selected(int index);

    sigc::signal<void, int> signal_selection_changed;

  protected:
    bool on_draw(const Cairo::RefPtr<Cairo::Context> &cr) override;
    bool on_button_press_event(GdkEventButton *event) override;

  private:
    ppuviewer::Pixel colors[256] = {};
    int selected = 0;
};

/* What the viewer windows share: a title, and a timer that re-reads the PPU
 * while Auto update is on and the viewer is on screen. The GTK port runs the
 * core on this same main loop, so a render here always sees a settled frame. */
class PPUViewerWindow : public Gtk::Window
{
  public:
    explicit PPUViewerWindow(const char *title);
    ~PPUViewerWindow() override;

    /* Stops the timer; safe to call twice. */
    void shutdown();

  protected:
    void set_update_interval(int milliseconds);
    /* The Rate: combo's value, in ms; 0 = every frame. */
    void set_rate(int rate_ms);
    /* Re-read the PPU and repaint. Called by the timer and the Refresh button. */
    virtual void refresh() = 0;

    /* Save-as dialog plus the PNG write, with a message dialog if it fails. */
    void export_image(const ppuviewer::Image &image, const char *default_name);
    /* The picture onto the clipboard, alpha kept. */
    void copy_image(const ppuviewer::Image &image);

    bool auto_update = true;

  private:
    bool tick();

    sigc::connection tick_connection;
    int interval = 1000 / 60;
};

/* A button that keeps firing while it is held down, the way win32's address
 * step buttons do, so holding one walks through the source. */
class PPURepeatButton : public Gtk::Button
{
  public:
    PPURepeatButton(const Glib::ustring &label, const std::function<void()> &action);
    ~PPURepeatButton() override;

  protected:
    bool on_button_press_event(GdkEventButton *event) override;
    bool on_button_release_event(GdkEventButton *event) override;

  private:
    std::function<void()> action;
    sigc::connection repeat;
};

/* Adds "1x".."9x" to a combo and selects `zoom`. */
void S9xFillZoomCombo(Gtk::ComboBoxText &combo, int zoom);

/* The viewers' Rate: combo: Every frame, 0.25s, 0.5s, 1s, 2s (ms, 0 = every frame). */
void S9xFillRateCombo(Gtk::ComboBoxText &combo, int rate_ms);
int S9xRateFromCombo(const Gtk::ComboBoxText &combo);
int S9xRateNearest(int rate_ms);

/* Viewer options kept in the config ([Viewers]) between sessions, one set per viewer. */
enum S9xViewerId
{
    S9X_VIEWER_TILE,
    S9X_VIEWER_TILEMAP,
    S9X_VIEWER_SPRITE,
    S9X_VIEWER_GB_TILE,
    S9X_VIEWER_GB_TILEMAP,
    S9X_VIEWER_GB_SPRITE,
    S9X_VIEWER_COUNT
};
struct S9xViewerPrefs
{
    int zoom;               // 1..9
    bool grid;
    int background;         // the Background combo's entry
    int rate_ms;            // Auto update rate, 0 = every frame
    bool stack;             // Layer stack on
    bool copy_highlighted;  // Copy / Export take only the highlighted stack rows
    bool overlay;           // viewport / screen outline
};
S9xViewerPrefs &S9xViewerPref(int viewer);
const std::vector<ToolConfigItem> &S9xViewerConfigItems();

/* The viewers' shared hover help, the same text everywhere it appears. */
enum S9xViewerTip
{
    S9X_TIP_ZOOM,
    S9X_TIP_GRID,        // a viewer with Export only
    S9X_TIP_GRID_COPY,   // a viewer with Copy and Export
    S9X_TIP_AUTO_UPDATE,
    S9X_TIP_REFRESH,
    S9X_TIP_RATE,
    S9X_TIP_STACK
};
const char *S9xViewerTipText(int tip);

/* Exports are numbered: opens the dialog in the folder the last export went to (the
 * screenshots folder at first) with `default_name` ("tiles.png") as the first free
 * "tiles_NNN.png" there. Call S9xRememberExportDir with each file that was saved. */
void S9xNumberExportDialog(Gtk::FileChooserDialog &dialog, const char *default_name);
void S9xRememberExportDir(const std::string &filename);
