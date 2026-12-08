/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "gtk_ppu_viewer.h"
#include "gtk_s9x.h"
#include "gtk_s9xwindow.h"
#include "gtk_tool_windows.h"
#include "fscompat.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace
{

void set_source_rgb(const Cairo::RefPtr<Cairo::Context> &cr, ppuviewer::Pixel color)
{
    cr->set_source_rgb(((color >> 16) & 0xFF) / 255.0, ((color >> 8) & 0xFF) / 255.0,
                       (color & 0xFF) / 255.0);
}

} // namespace

/* ---- PPUImageArea -------------------------------------------------------- */

PPUImageArea::PPUImageArea()
{
    add_events(Gdk::BUTTON_PRESS_MASK);
}

void PPUImageArea::set_image(const ppuviewer::Image &image)
{
    if (image.empty())
    {
        surface.clear();
        apply_size();
        queue_draw();
        return;
    }

    if (!surface || surface->get_width() != image.width || surface->get_height() != image.height)
        surface = Cairo::ImageSurface::create(Cairo::FORMAT_ARGB32, image.width, image.height);

    surface->flush();
    unsigned char *data = surface->get_data();
    const int stride = surface->get_stride();
    for (int y = 0; y < image.height; y++)
        memcpy(data + (size_t)y * stride, image.row(y), (size_t)image.width * 4);
    surface->mark_dirty();

    apply_size();
    queue_draw();
}

void PPUImageArea::set_zoom(int new_zoom)
{
    zoom = std::max(1, new_zoom);
    apply_size();
    queue_draw();
}

void PPUImageArea::set_fit_to_widget(bool fit)
{
    fit_to_widget = fit;
    apply_size();
    queue_draw();
}

void PPUImageArea::set_background(ppuviewer::Pixel color)
{
    background = color;
    queue_draw();
}

void PPUImageArea::apply_size()
{
    if (fit_to_widget || !surface)
        return;
    set_size_request(surface->get_width() * zoom, surface->get_height() * zoom);
}

int PPUImageArea::fitted_scale() const
{
    if (!surface)
        return 1;
    return std::max(1, std::min(get_allocated_width() / std::max(1, surface->get_width()),
                                get_allocated_height() / std::max(1, surface->get_height())));
}

bool PPUImageArea::on_draw(const Cairo::RefPtr<Cairo::Context> &cr)
{
    set_source_rgb(cr, background);
    cr->paint();

    if (!surface)
        return true;

    const int scale = fit_to_widget ? fitted_scale() : zoom;
    const int x = fit_to_widget ? (get_allocated_width() - surface->get_width() * scale) / 2 : 0;
    const int y = fit_to_widget ? (get_allocated_height() - surface->get_height() * scale) / 2 : 0;

    auto pattern = Cairo::SurfacePattern::create(surface);
    /* Whole-number zoom of 8x8 tiles: anything but nearest would blur them. */
    pattern->set_filter(Cairo::FILTER_NEAREST);

    cr->save();
    cr->translate(x, y);
    cr->scale(scale, scale);
    cr->set_source(pattern);
    cr->paint();
    cr->restore();
    return true;
}

bool PPUImageArea::on_button_press_event(GdkEventButton *event)
{
    if (event->button == 3)
    {
        signal_menu_requested.emit(event);
        return true;
    }
    if (event->button != 1 || !surface)
        return false;

    const int scale = fit_to_widget ? fitted_scale() : zoom;
    const int origin_x =
        fit_to_widget ? (get_allocated_width() - surface->get_width() * scale) / 2 : 0;
    const int origin_y =
        fit_to_widget ? (get_allocated_height() - surface->get_height() * scale) / 2 : 0;

    const int x = ((int)event->x - origin_x) / scale;
    const int y = ((int)event->y - origin_y) / scale;
    if (x >= 0 && x < surface->get_width() && y >= 0 && y < surface->get_height())
        signal_pixel_clicked.emit(x, y);
    return true;
}

/* ---- PPUPaletteArea ------------------------------------------------------ */

PPUPaletteArea::PPUPaletteArea()
{
    add_events(Gdk::BUTTON_PRESS_MASK);
    set_size_request(-1, 80);
    for (auto &color : colors)
        color = 0xFF000000u;
}

void PPUPaletteArea::set_colors(const ppuviewer::Pixel new_colors[256])
{
    std::copy(new_colors, new_colors + 256, colors);
    queue_draw();
}

void PPUPaletteArea::set_selected(int index)
{
    selected = std::clamp(index, 0, 255);
    queue_draw();
}

bool PPUPaletteArea::on_draw(const Cairo::RefPtr<Cairo::Context> &cr)
{
    const double cell_w = get_allocated_width() / 16.0;
    const double cell_h = get_allocated_height() / 16.0;

    for (int i = 0; i < 256; i++)
    {
        set_source_rgb(cr, colors[i]);
        cr->rectangle((i % 16) * cell_w, (i / 16) * cell_h, cell_w, cell_h);
        cr->fill();
    }

    cr->set_source_rgb(1.0, 1.0, 1.0);
    cr->set_line_width(1.0);
    cr->rectangle((selected % 16) * cell_w + 0.5, (selected / 16) * cell_h + 0.5, cell_w - 1,
                  cell_h - 1);
    cr->stroke();
    return true;
}

bool PPUPaletteArea::on_button_press_event(GdkEventButton *event)
{
    if (event->button != 1)
        return false;

    const int column =
        std::clamp((int)(event->x * 16 / std::max(1, get_allocated_width())), 0, 15);
    const int row = std::clamp((int)(event->y * 16 / std::max(1, get_allocated_height())), 0, 15);
    set_selected(row * 16 + column);
    signal_selection_changed.emit(selected);
    return true;
}

/* ---- PPUViewerWindow ----------------------------------------------------- */

PPUViewerWindow::PPUViewerWindow(const char *title)
{
    set_title(title);
    if (Gtk::Window *owner = S9xToolWindowsOwner())
        set_transient_for(*owner);
    set_update_interval(interval);
}

PPUViewerWindow::~PPUViewerWindow()
{
    shutdown();
}

void PPUViewerWindow::shutdown()
{
    tick_connection.disconnect();
}

void PPUViewerWindow::set_rate(int rate_ms)
{
    set_update_interval(rate_ms > 0 ? rate_ms : 1000 / 60);
}

void PPUViewerWindow::set_update_interval(int milliseconds)
{
    interval = std::max(1, milliseconds);
    tick_connection.disconnect();
    tick_connection = Glib::signal_timeout().connect(sigc::mem_fun(*this, &PPUViewerWindow::tick),
                                                     interval);
}

bool PPUViewerWindow::tick()
{
    // Not while frozen, a background tab or minimized; the next tick on screen catches up.
    if (!auto_update || !S9xToolWindowsShowing(this))
        return true;

    refresh();
    return true;
}

void PPUViewerWindow::export_image(const ppuviewer::Image &image, const char *default_name)
{
    if (image.empty())
        return;

    Gtk::Window &parent = *S9xToolWindowsDialogParent(this);
    Gtk::FileChooserDialog dialog(parent, _("Export to PNG..."), Gtk::FILE_CHOOSER_ACTION_SAVE);
    dialog.add_button(_("_Cancel"), Gtk::RESPONSE_CANCEL);
    dialog.add_button(_("_Save"), Gtk::RESPONSE_ACCEPT);
    dialog.set_do_overwrite_confirmation(true);
    S9xNumberExportDialog(dialog, default_name);

    auto filter = Gtk::FileFilter::create();
    filter->set_name(_("PNG Image"));
    filter->add_pattern("*.png");
    dialog.add_filter(filter);

    if (dialog.run() != Gtk::RESPONSE_ACCEPT)
        return;

    std::string filename = dialog.get_filename();
    dialog.hide();
    S9xRememberExportDir(filename);

    if (filename.size() < 4 ||
        filename.compare(filename.size() - 4, 4, ".png") != 0)
        filename += ".png";

    if (!ppuviewer::write_png(filename, image))
        Gtk::MessageDialog(parent, _("Failed to save PNG."), false, Gtk::MESSAGE_ERROR,
                           Gtk::BUTTONS_CLOSE, true)
            .run();
}

void PPUViewerWindow::copy_image(const ppuviewer::Image &image)
{
    if (image.empty())
        return;
    auto pixbuf = Gdk::Pixbuf::create(Gdk::COLORSPACE_RGB, true, 8, image.width, image.height);
    guint8 *pixels = pixbuf->get_pixels();
    const int stride = pixbuf->get_rowstride();
    for (int y = 0; y < image.height; y++)
    {
        const ppuviewer::Pixel *src = image.row(y);
        guint8 *dst = pixels + (size_t)y * stride;
        for (int x = 0; x < image.width; x++, dst += 4)
        {
            // 0xAARRGGBB to the pixbuf's R, G, B, A bytes.
            dst[0] = (src[x] >> 16) & 0xFF;
            dst[1] = (src[x] >> 8) & 0xFF;
            dst[2] = src[x] & 0xFF;
            dst[3] = (src[x] >> 24) & 0xFF;
        }
    }
    Gtk::Clipboard::get()->set_image(pixbuf);
}

/* ---- PPURepeatButton ----------------------------------------------------- */

namespace
{
constexpr int kRepeatDelayMs = 250;
constexpr int kRepeatRateMs = 50;
} // namespace

PPURepeatButton::PPURepeatButton(const Glib::ustring &label, const std::function<void()> &action_)
    : Gtk::Button(label), action(action_)
{
    signal_clicked().connect([this] { action(); });
}

PPURepeatButton::~PPURepeatButton()
{
    repeat.disconnect();
}

bool PPURepeatButton::on_button_press_event(GdkEventButton *event)
{
    const bool handled = Gtk::Button::on_button_press_event(event);
    if (event->button == 1)
    {
        repeat.disconnect();
        repeat = Glib::signal_timeout().connect(
            [this] {
                repeat.disconnect();
                repeat = Glib::signal_timeout().connect(
                    [this] {
                        action();
                        return true;
                    },
                    kRepeatRateMs);
                return false;
            },
            kRepeatDelayMs);
    }
    return handled;
}

bool PPURepeatButton::on_button_release_event(GdkEventButton *event)
{
    repeat.disconnect();
    return Gtk::Button::on_button_release_event(event);
}

/* Where the last export went; the next one starts there. */
static std::string export_dir;

void S9xNumberExportDialog(Gtk::FileChooserDialog &dialog, const char *default_name)
{
    if (export_dir.empty())
        export_dir = S9xGetDirectory(SCREENSHOT_DIR);
    const std::string name = default_name;
    const size_t dot = name.rfind('.');
    const std::string stem = name.substr(0, dot);
    const std::string ext = dot == std::string::npos ? "" : name.substr(dot);
    std::string numbered = name;
    for (int n = 1; n < 100000; n++)
    {
        char suffix[16];
        snprintf(suffix, sizeof(suffix), "_%03d", n);
        numbered = stem + suffix + ext;
        if (!Glib::file_test(Glib::build_filename(export_dir, numbered), Glib::FILE_TEST_EXISTS))
            break;
    }
    if (!export_dir.empty())
        dialog.set_current_folder(export_dir);
    dialog.set_current_name(numbered);
}

void S9xRememberExportDir(const std::string &filename)
{
    export_dir = Glib::path_get_dirname(filename);
}

void S9xFillZoomCombo(Gtk::ComboBoxText &combo, int zoom)
{
    for (int i = 1; i <= 9; i++)
        combo.append(std::to_string(i) + "x");
    combo.set_active(std::clamp(zoom, 1, 9) - 1);
}

namespace
{

struct RateOption
{
    const char *label;
    int rate_ms;
};

const RateOption kRates[] = {
    { N_("Every frame"), 0 }, { N_("0.25s"), 250 }, { N_("0.5s"), 500 },
    { N_("1s"), 1000 },       { N_("2s"), 2000 },
};
constexpr int kRateCount = sizeof(kRates) / sizeof(kRates[0]);

S9xViewerPrefs viewer_prefs[S9X_VIEWER_COUNT] = {
    { 3, false, 0, 0, false, false, false },     // SNES Tile Viewer
    { 1, false, 0, 0, false, false, false },     // SNES Tilemap Viewer
    { 1, false, 0, 1000, false, false, true },   // SNES Sprite Viewer: screen outline
    { 3, false, 0, 0, false, false, false },     // GB Tile Viewer
    { 1, false, 0, 0, false, false, true },      // GB Tilemap Viewer: viewport
    { 1, false, 0, 0, false, false, true },      // GB Sprite Viewer: screen
};

} // namespace

int S9xRateNearest(int rate_ms)
{
    int best = 0;
    for (int i = 1; i < kRateCount; i++)
        if (std::abs(kRates[i].rate_ms - rate_ms) < std::abs(kRates[best].rate_ms - rate_ms))
            best = i;
    return kRates[best].rate_ms;
}

void S9xFillRateCombo(Gtk::ComboBoxText &combo, int rate_ms)
{
    const int nearest = S9xRateNearest(rate_ms);
    for (int i = 0; i < kRateCount; i++)
    {
        combo.append(_(kRates[i].label));
        if (kRates[i].rate_ms == nearest)
            combo.set_active(i);
    }
}

int S9xRateFromCombo(const Gtk::ComboBoxText &combo)
{
    const int index = combo.get_active_row_number();
    return index >= 0 && index < kRateCount ? kRates[index].rate_ms : 0;
}

S9xViewerPrefs &S9xViewerPref(int viewer)
{
    return viewer_prefs[viewer >= 0 && viewer < S9X_VIEWER_COUNT ? viewer : 0];
}

const std::vector<ToolConfigItem> &S9xViewerConfigItems()
{
    static std::vector<ToolConfigItem> items;
    if (!items.empty())
        return items;
    static const char *const keys[S9X_VIEWER_COUNT] = { "TileViewer",   "TilemapViewer",   "SpriteViewer",
                                                        "GBTileViewer", "GBTilemapViewer", "GBSpriteViewer" };
    const char *rate = "Auto update at most once per this many ms: 0 (every frame), 250, 500, 1000 or 2000";
    for (int v = 0; v < S9X_VIEWER_COUNT; v++)
    {
        S9xViewerPrefs &p = viewer_prefs[v];
        const std::string key = keys[v];
        const bool sprite = v == S9X_VIEWER_SPRITE || v == S9X_VIEWER_GB_SPRITE;
        const bool tilemap = v == S9X_VIEWER_TILEMAP || v == S9X_VIEWER_GB_TILEMAP;
        const bool tiles = v == S9X_VIEWER_TILE || v == S9X_VIEWER_GB_TILE;
        items.push_back({ key + "Zoom", &p.zoom, nullptr, "Zoom, 1-9" });
        if (!sprite)
            items.push_back({ key + "Grid", nullptr, &p.grid, "true to show the tile grid" });
        if (!tiles)
            items.push_back({ key + "Background", &p.background, nullptr, "The Background list's entry, from 0" });
        items.push_back({ key + "RefreshRate", &p.rate_ms, nullptr, rate });
        if (tilemap)
        {
            items.push_back({ key + "LayerStack", nullptr, &p.stack, "true to open with the Layer stack on" });
            items.push_back({ key + "CopyHighlightedLayers", nullptr, &p.copy_highlighted,
                              "true for Copy and Export to take only the Layer stack's highlighted rows" });
        }
        if (v == S9X_VIEWER_SPRITE)
            items.push_back({ key + "ScreenOutline", nullptr, &p.overlay, "true to outline the visible screen" });
        else if (v == S9X_VIEWER_GB_TILEMAP)
            items.push_back({ key + "Viewport", nullptr, &p.overlay, "true to outline the screen's viewport" });
        else if (v == S9X_VIEWER_GB_SPRITE)
            items.push_back({ key + "ShowScreen", nullptr, &p.overlay, "true to show the screen area" });
    }
    return items;
}

const char *S9xViewerTipText(int tip)
{
    switch (tip)
    {
    case S9X_TIP_ZOOM:
        return _("Zoom: each pixel of the picture drawn this many times larger.");
    case S9X_TIP_GRID:
        return _("Draw lines between tiles. Export leaves them out.");
    case S9X_TIP_GRID_COPY:
        return _("Draw lines between tiles. Copy and Export leave them out.");
    case S9X_TIP_AUTO_UPDATE:
        return _("Redraw as the game runs. Off: the picture only changes when you press Refresh or change a setting.");
    case S9X_TIP_REFRESH:
        return _("Redraw now. With Auto update off, this takes the current frame.");
    case S9X_TIP_RATE:
        return _("How often Auto update redraws: every frame, or at most once per 0.25 to 2 seconds. A slower rate costs less speed.");
    case S9X_TIP_STACK:
        return _("Draw every layer, sprites included, in one picture, front to back in the list's order.");
    }
    return "";
}

void S9xClosePPUViewers()
{
    S9xCloseTileViewers();
    S9xCloseTilemapViewers();
    S9xCloseSpriteViewers();
    S9xCloseGBViewers();
}
