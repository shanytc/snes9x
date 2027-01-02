/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "gtk_gb_printer.h"
#include "gtk_barcodes.h"
#include "gtk_compat.h"
#include "gtk_config.h"
#include "gtk_control.h"
#include "gtk_i18n.h"
#include "gtk_ppu_viewer.h"
#include "gtk_s9x.h"
#include "gtk_s9xwindow.h"

#include <gtk/gtkunixprint.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "common/video/gb_printout.hpp"
#include "controls.h"
#include "display.h"
#include "sgb/sgb.h"
#include "snes9x.h"

namespace gp = gbprintout;

namespace
{

constexpr int kSlot = gp::kBodyHeight;   // the printer below the paper
const char *const kWindowOnly = "window";   // the list's id for GBPrinterSendTo's blank

Cairo::RefPtr<Cairo::ImageSurface> make_surface(const std::vector<uint32_t> &pixels, int w, int h)
{
    auto surface = Cairo::ImageSurface::create(Cairo::FORMAT_RGB24, w, h);
    surface->flush();
    for (int y = 0; y < h; y++)
        memcpy(surface->get_data() + (size_t)y * surface->get_stride(), pixels.data() + (size_t)y * w, (size_t)w * 4);
    surface->mark_dirty();
    return surface;
}

void draw_surface(const Cairo::RefPtr<Cairo::Context> &cr, const Cairo::RefPtr<Cairo::ImageSurface> &surface,
                  double x, double y, double scale)
{
    auto pattern = Cairo::SurfacePattern::create(surface);
    pattern->set_filter(Cairo::FILTER_NEAREST);
    cr->save();
    cr->translate(x, y);
    cr->scale(scale, scale);
    cr->set_source(pattern);
    cr->paint();
    cr->restore();
}

/* The strip on printer pages: real size times the magnification, as far as the page is wide. */
Glib::RefPtr<Gtk::PrintOperation> make_operation(const gp::Strip &strip, int zoom, int ink)
{
    auto op = Gtk::PrintOperation::create();
    op->set_job_name(_("Game Boy Printer"));
    gtk_print_operation_set_unit(op->gobj(), GTK_UNIT_POINTS);
    auto pages = std::make_shared<std::vector<gp::Page>>();
    GtkPrintOperation *raw = op->gobj();   // a RefPtr in its own signal would never let go
    op->signal_begin_print().connect([=](const Glib::RefPtr<Gtk::PrintContext> &context) {
        const double dot = gp::dot_size(context->get_width(), 72, zoom);
        *pages = gp::pages(strip, (int)(context->get_height() / dot));
        gtk_print_operation_set_n_pages(raw, std::max(1, (int)pages->size()));
    });
    op->signal_draw_page().connect([=](const Glib::RefPtr<Gtk::PrintContext> &context, int number) {
        if (number < 0 || number >= (int)pages->size())
            return;
        const gp::Page page = (*pages)[number];
        const double dot = gp::dot_size(context->get_width(), 72, zoom);
        std::vector<uint32_t> dots;
        gp::enlarged(strip, ink, page.first, page.last, dots);
        draw_surface(context->get_cairo_context(),
                     make_surface(dots, gp::kWidth * gp::kDotPixels, (page.last - page.first) * gp::kDotPixels),
                     (context->get_width() - gp::kWidth * dot) / 2, 0, dot / gp::kDotPixels);
    });
    return op;
}

/* The printers GTK knows, by name, as they answer; `done` comes last. Print to File is left out. */
struct PrinterSearch
{
    std::function<void(const std::string &)> found;
    std::function<void()> done;
};

gboolean printer_found(GtkPrinter *printer, gpointer data)
{
    if (!gtk_printer_is_virtual(printer))
        static_cast<PrinterSearch *>(data)->found(gtk_printer_get_name(printer));
    return FALSE;
}

void printers_done(gpointer data)
{
    std::unique_ptr<PrinterSearch> search(static_cast<PrinterSearch *>(data));
    search->done();
}

void find_printers(const std::function<void(const std::string &)> &found, const std::function<void()> &done)
{
    gtk_enumerate_printers(printer_found, new PrinterSearch{ found, done }, printers_done, FALSE);
}

} // namespace

class Snes9xGBPrinter : public Gtk::Window
{
  public:
    Snes9xGBPrinter();
    ~Snes9xGBPrinter() override;
    /* Stops the timer and unplugs the printer; safe to call twice. */
    void shutdown();
    /* A dialog or a print of ours is still running the main loop. */
    bool in_use() const { return busy > 0; }

  protected:
    bool on_key_press_event(GdkEventKey *event) override;

  private:
    using Strip = gp::Strip;

    /* The dialogs run the main loop: the window must outlive them. */
    struct Busy
    {
        explicit Busy(int &count_) : count(count_) { count++; }
        ~Busy() { count--; }
        int &count;
    };

    int zoom() const { return std::clamp(gui_config->gb_printer_zoom, 1, gp::kMaxZoom); }
    int ink() const
    {
        const int i = gui_config->gb_printer_ink;
        return i >= 0 && i < gp::kInkCount ? i : 0;
    }

    // The paper's view: the desk, the paper with its torn edge, the printer's slot.
    int torn_edge() const { return paper.rows() ? 6 : 0; }
    int page() const { return std::max(1, area.get_allocated_height() - kSlot); }
    bool at_end() const { return v_adjust->get_value() + v_adjust->get_page_size() >= v_adjust->get_upper() - 0.5; }
    void sync(bool to_end);
    int origin_x() const;
    int origin_y() const;
    bool draw(const Cairo::RefPtr<Cairo::Context> &cr);
    bool scroll(GdkEventScroll *event);
    bool button_press(GdkEventButton *event);
    bool button_release(GdkEventButton *event);
    bool on_body(const GdkEventButton *event, int left, int wide) const;
    void feed();
    void flip_power();
    void restore_place();
    void keep_place();

    void set_zoom(int zoom);
    void set_ink(int ink);
    bool tick();
    void refresh(bool force);
    void notice(const std::string &text);
    void set_fault(int fault);
    void fault_button_clicked();
    void fill_send_to();
    void add_send_to(const std::string &id, const std::string &text);
    void send(const Strip &strip);
    void send_to_printer(const Strip &strip, const std::string &name);
    void copy(const Strip &strip);
    void save(const Strip &strip, bool as_pdf);
    void print(const Strip &strip);
    bool save_picture(const std::string &path, const Strip &strip, bool as_pdf);
    void tear_off();
    void context_menu(int row, GdkEventButton *event);
    void error(const char *text);

    gp::Paper paper;
    int mark_from = 0, mark_to = 0;   // the rows a right-click menu is about, outlined
    bool was_printing = false;
    bool stick_to_end = true;
    bool filling = false;
    int busy = 0;
    double smooth_zoom = 0;
    std::string last_notice;          // how the last sent print went, until the next one
    std::set<std::string> send_ids;
    std::shared_ptr<int> alive = std::make_shared<int>(0);   // for what answers later
    sigc::connection tick_connection;
    sigc::connection feed_held;
    bool feed_down = false;
    std::unique_ptr<Gtk::Menu> menu;

    Glib::RefPtr<Gtk::Adjustment> h_adjust = Gtk::Adjustment::create(0, 0, 1, 32, 100, 1);
    Glib::RefPtr<Gtk::Adjustment> v_adjust = Gtk::Adjustment::create(0, 0, 1, 32, 100, 1);
    Gtk::Box columns{ Gtk::ORIENTATION_HORIZONTAL, 8 };
    Gtk::Box side{ Gtk::ORIENTATION_VERTICAL, 8 };
    Gtk::Grid view;
    Gtk::DrawingArea area;
    Gtk::Scrollbar h_bar{ h_adjust, Gtk::ORIENTATION_HORIZONTAL };
    Gtk::Scrollbar v_bar{ v_adjust, Gtk::ORIENTATION_VERTICAL };
    Gtk::Label status_label, info_label;
    Gtk::ProgressBar progress;
    Gtk::Button hurry_button{ _("_Finish Now"), true };
    Gtk::Button fault_button{ _("Simulate _Error"), true };
    Gtk::CheckButton instant_check{ _("Always Print _Instantly"), true };
    Gtk::Button tear_button{ _("_Tear Off"), true };
    Gtk::Button copy_button{ _("_Copy"), true };
    Gtk::Button print_button{ _("P_rint..."), true };
    Gtk::Button png_button{ _("Save P_NG..."), true };
    Gtk::Button pdf_button{ _("Save P_DF..."), true };
    Gtk::ComboBoxText zoom_combo, ink_combo, send_combo;
};

Snes9xGBPrinter::Snes9xGBPrinter()
{
    set_title(_("Game Boy Printer"));
    set_default_size(660, 480);
    if (top_level && top_level->window)
        set_transient_for(*top_level->window.get());

    auto group = [this](const char *title) {
        auto frame = Gtk::manage(new Gtk::Frame(title));
        auto grid = Gtk::manage(new Gtk::Grid());
        grid->set_border_width(8);
        grid->set_row_spacing(6);
        grid->set_column_spacing(6);
        grid->set_column_homogeneous(true);
        frame->add(*grid);
        side.pack_start(*frame, Gtk::PACK_SHRINK);
        return grid;
    };

    auto printer_grid = group(_("Printer"));
    status_label.set_line_wrap(true);
    status_label.set_xalign(0.0f);
    status_label.set_yalign(0.0f);
    status_label.set_lines(2);
    status_label.set_width_chars(28);
    status_label.set_max_width_chars(28);
    status_label.set_size_request(-1, 40);
    printer_grid->attach(status_label, 0, 0, 2, 1);
    printer_grid->attach(progress, 0, 1, 2, 1);
    printer_grid->attach(hurry_button, 0, 2, 1, 1);
    printer_grid->attach(fault_button, 1, 2, 1, 1);
    instant_check.set_active(gui_config->gb_printer_instant);
    printer_grid->attach(instant_check, 0, 3, 2, 1);

    auto paper_grid = group(_("Paper"));
    auto zoom_label = Gtk::manage(new Gtk::Label(_("Zoom:")));
    auto ink_label = Gtk::manage(new Gtk::Label(_("Color:")));
    for (Gtk::Label *label : { zoom_label, ink_label, &info_label })
        label->set_xalign(0.0f);
    for (int i = 1; i <= gp::kMaxZoom; i++)
        zoom_combo.append(std::to_string(i) + "x");
    zoom_combo.set_active(zoom() - 1);
    for (const gp::Ink &i : gp::kInks)
        ink_combo.append(_(i.name));
    ink_combo.set_active(ink());
    paper_grid->attach(*zoom_label, 0, 0, 1, 1);
    paper_grid->attach(zoom_combo, 1, 0, 1, 1);
    paper_grid->attach(*ink_label, 0, 1, 1, 1);
    paper_grid->attach(ink_combo, 1, 1, 1, 1);
    paper_grid->attach(info_label, 0, 2, 2, 1);
    paper_grid->attach(tear_button, 0, 3, 1, 1);
    paper_grid->attach(copy_button, 1, 3, 1, 1);

    auto send_grid = group(_("Send each print to"));
    // Printer names run long: they are cut short in the box, not in the list.
    for (Gtk::CellRenderer *cell : send_combo.get_cells())
        if (auto text = dynamic_cast<Gtk::CellRendererText *>(cell))
        {
            text->property_ellipsize() = Pango::ELLIPSIZE_END;
            text->property_width_chars() = 18;
        }
    send_combo.set_popup_fixed_width(false);
    send_combo.set_hexpand(true);
    send_grid->attach(send_combo, 0, 0, 2, 1);

    auto whole_grid = group(_("The whole paper"));
    whole_grid->attach(print_button, 0, 0, 2, 1);
    whole_grid->attach(png_button, 0, 1, 1, 1);
    whole_grid->attach(pdf_button, 1, 1, 1, 1);

    area.set_size_request(360, 320);
    area.set_hexpand(true);
    area.set_vexpand(true);
    view.attach(area, 0, 0, 1, 1);
    view.attach(v_bar, 1, 0, 1, 1);
    view.attach(h_bar, 0, 1, 1, 1);
    columns.set_border_width(8);
    columns.pack_start(side, Gtk::PACK_SHRINK);
    columns.pack_start(view, Gtk::PACK_EXPAND_WIDGET);
    add(columns);

    hurry_button.signal_clicked().connect([this] {
        S9xSGBPrinterHurry();
        refresh(false);
    });
    instant_check.signal_toggled().connect([this] {
        gui_config->gb_printer_instant = instant_check.get_active();
        S9xSGBPrinterSetInstant(gui_config->gb_printer_instant);
    });
    fault_button.signal_clicked().connect([this] { fault_button_clicked(); });
    tear_button.signal_clicked().connect([this] { tear_off(); });
    copy_button.signal_clicked().connect([this] { copy(paper.strip); });
    print_button.signal_clicked().connect([this] { print(paper.strip); });
    png_button.signal_clicked().connect([this] { save(paper.strip, false); });
    pdf_button.signal_clicked().connect([this] { save(paper.strip, true); });
    zoom_combo.signal_changed().connect([this] {
        if (zoom_combo.get_active_row_number() >= 0 && zoom_combo.get_active_row_number() != zoom() - 1)
            set_zoom(zoom_combo.get_active_row_number() + 1);
    });
    ink_combo.signal_changed().connect([this] {
        if (ink_combo.get_active_row_number() >= 0 && ink_combo.get_active_row_number() != ink())
            set_ink(ink_combo.get_active_row_number());
    });
    send_combo.signal_changed().connect([this] {
        if (filling)
            return;
        std::string to = send_combo.get_active_id();
        if (to == kWindowOnly)
            to.clear();
        if (to == gui_config->gb_printer_send_to)
            return;
        gui_config->gb_printer_send_to = to;
        paper.skip();   // what is out already stays here
        last_notice.clear();
    });
    send_combo.property_popup_shown().signal_changed().connect([this] {
        if (send_combo.property_popup_shown().get_value())
            fill_send_to();   // printers come and go
    });

    // The wheel scrolls the paper, not a closed list: it could pick another printer.
    for (Gtk::ComboBoxText *combo : { &zoom_combo, &ink_combo, &send_combo })
        combo->signal_scroll_event().connect(sigc::mem_fun(*this, &Snes9xGBPrinter::scroll), false);

    area.add_events(Gdk::BUTTON_PRESS_MASK | Gdk::BUTTON_RELEASE_MASK | Gdk::SCROLL_MASK | Gdk::SMOOTH_SCROLL_MASK);
    area.signal_draw().connect(sigc::mem_fun(*this, &Snes9xGBPrinter::draw));
    area.signal_scroll_event().connect(sigc::mem_fun(*this, &Snes9xGBPrinter::scroll));
    area.signal_button_press_event().connect(sigc::mem_fun(*this, &Snes9xGBPrinter::button_press));
    area.signal_button_release_event().connect(sigc::mem_fun(*this, &Snes9xGBPrinter::button_release));
    area.signal_size_allocate().connect([this](Gtk::Allocation &) { sync(stick_to_end); });
    for (auto &adjust : { h_adjust, v_adjust })
        adjust->signal_value_changed().connect([this] {
            stick_to_end = at_end();
            area.queue_draw();
        });

    // The printer's shortcut closes it from here too. The game window sees the key,
    // and its release, so a held key fires once and the next press counts.
    auto shortcut = [](GdkEventKey *event) -> bool {
        if (event->type == GDK_KEY_RELEASE)
        {
            if (event->keyval == top_level->last_key_pressed_keyval)
                top_level->event_key(event);
            return false;
        }
        const s9xcommand_t cmd = S9xGetMapping(Binding(event).hex());
        return cmd.type == S9xButtonPort && cmd.port[0] == PORT_GB_PRINTER && top_level->event_key(event);
    };
    signal_key_press_event().connect(shortcut, false);
    signal_key_release_event().connect(shortcut, false);

    signal_delete_event().connect([](GdkEventAny *) -> bool {
        S9xCloseGBPrinterWindow();
        return true;
    });

    // It takes the link port from a barcode reader.
    S9xBarcodeReaderConnect(false);
    S9xBarcodeConnectChanged();
    S9xSGBPrinterSetInstant(gui_config->gb_printer_instant);
    S9xSGBPrinterConnect(true);
    fill_send_to();
    paper.open();
    set_zoom(zoom());
    restore_place();
    refresh(true);
    tick_connection = Glib::signal_timeout().connect(sigc::mem_fun(*this, &Snes9xGBPrinter::tick), gp::kTickMs);
    show_all();
    signal_configure_event().connect([this](GdkEventConfigure *) -> bool {
        keep_place();
        return false;
    }, false);
}

Snes9xGBPrinter::~Snes9xGBPrinter()
{
    menu.reset();   // one still open redraws the paper as it goes
    shutdown();
}

void Snes9xGBPrinter::shutdown()
{
    if (!alive)
        return;   // done before: the port may be a newer window's by now
    tick_connection.disconnect();
    feed_held.disconnect();
    alive.reset();
    if (S9xSGBPrinterConnected())
        S9xSGBPrinterConnect(false);
}

bool Snes9xGBPrinter::on_key_press_event(GdkEventKey *event)
{
    if (event->keyval == GDK_KEY_Escape)
    {
        S9xCloseGBPrinterWindow();
        return true;
    }
    return Gtk::Window::on_key_press_event(event);
}

/* Ranges for the paper as it is; to_end follows a print coming out. */
void Snes9xGBPrinter::sync(bool to_end)
{
    const int tall = paper.rows() * zoom() + torn_edge(), wide = gp::kWidth * zoom();
    const int w = std::max(1, area.get_allocated_width()), h = page();
    const double top = std::max(0, tall - h), left = std::max(0, wide - w);
    v_adjust->configure(to_end ? top : std::min(v_adjust->get_value(), top), 0, std::max(tall, h), 32, h, h);
    h_adjust->configure(std::min(h_adjust->get_value(), left), 0, std::max(wide, w), 32, w, w);
    h_bar.set_opacity(wide > w ? 1.0 : 0.0);   // hiding it would move the paper
    stick_to_end = at_end();
    area.queue_draw();
}

/* Where the paper's first dot is. It comes out at the bottom. */
int Snes9xGBPrinter::origin_x() const
{
    const int w = gp::kWidth * zoom(), room = area.get_allocated_width();
    return w < room ? (room - w) / 2 : -(int)h_adjust->get_value();
}

int Snes9xGBPrinter::origin_y() const
{
    const int h = paper.rows() * zoom(), edge = torn_edge();
    // Blank paper leads the first dot, as long as what is still in the case.
    return (h + edge < page() ? page() - h : edge - (int)v_adjust->get_value()) + gp::kInside * zoom();
}

bool Snes9xGBPrinter::draw(const Cairo::RefPtr<Cairo::Context> &cr)
{
    const int right = area.get_allocated_width(), bottom = area.get_allocated_height();
    const int scale = zoom(), rows = paper.rows(), end = page(), edge = torn_edge();
    const int w = gp::kWidth * scale, x = origin_x(), y = origin_y(), top = y - gp::kInside * scale;
    auto box = [&](int left, int top, int wide, int high, int r, int g, int b) {
        cr->set_source_rgb(r / 255.0, g / 255.0, b / 255.0);
        cr->rectangle(left, top, wide, high);
        cr->fill();
    };
    box(0, 0, right, bottom, 44, 52, 66);
    if (rows)
    {
        box(x + 4, top, w, end - top, 30, 36, 47);
        box(x, top, w, end - top, 255, 255, 255);
        // Torn off the last strip: a row of teeth above the first line.
        cr->set_source_rgb(1, 1, 1);
        for (int t = 0; t < w; t += edge)
        {
            cr->move_to(x + t, top);
            cr->line_to(x + std::min(w, t + edge / 2), top - edge);
            cr->line_to(x + std::min(w, t + edge), top);
            cr->close_path();
        }
        cr->fill();

        const int first = std::max(0, -y / scale);
        const int count = std::min(rows - first, bottom / scale + 2);
        if (count > 0)
        {
            const int color = ink();
            std::vector<uint32_t> dots((size_t)count * gp::kWidth);
            for (int i = 0; i < count * gp::kWidth; i++)
                dots[i] = gp::argb(gp::shade(gp::level(paper.strip[(size_t)first * gp::kWidth + i], first + i / gp::kWidth,
                                                       i % gp::kWidth, color), color));
            draw_surface(cr, make_surface(dots, gp::kWidth, count), x, y + first * scale, scale);
        }
        if (mark_to > mark_from)
        {
            cr->set_source_rgb(1, 140 / 255.0, 0);
            cr->set_line_width(3);
            cr->rectangle(x + 1.5, y + mark_from * scale + 1.5, w - 3, (mark_to - mark_from) * scale - 3);
            cr->stroke();
        }
    }

    // The printer the paper rises from.
    const int mid = right / 2, half = std::min(right / 2, w / 2 + 12);
    box(0, end, right, bottom - end, 196, 198, 204);
    box(0, end, right, 1, 232, 233, 236);
    box(mid - half, end, half * 2, 5, 58, 60, 68);
    box(gp::kFeedX, end + gp::kFeedY, gp::kFeedW, gp::kFeedH, feed_down ? 104 : 158, feed_down ? 20 : 34, feed_down ? 74 : 112);
    auto word = [&](const char *text, int left, int wide, double grey) {
        auto label = area.create_pango_layout(text);
        Pango::FontDescription font("Sans Bold");
        font.set_absolute_size(10 * PANGO_SCALE);
        label->set_font_description(font);
        int text_w, text_h;
        label->get_pixel_size(text_w, text_h);
        cr->set_source_rgb(grey, grey, grey);
        cr->move_to(left + (wide - text_w) / 2, end + gp::kFeedY + (gp::kFeedH - text_h) / 2);
        label->show_in_cairo_context(cr);
    };
    word("FEED", gp::kFeedX, gp::kFeedW, 1);   // the words as on the real one
    const bool power = S9xSGBPrinterPower();
    word("POWER", gp::kPowerX, gp::kSwitchX - gp::kPowerX, 0.29);
    box(gp::kSwitchX, end + gp::kFeedY, gp::kSwitchW, gp::kFeedH, 120, 122, 130);
    box(power ? gp::kSwitchX + gp::kSwitchW - 14 : gp::kSwitchX + 1, end + gp::kFeedY + 1, 13, gp::kFeedH - 2, 236, 237, 240);
    word(power ? "ON" : "OFF", gp::kSwitchX + (power ? 0 : 14), gp::kSwitchW - 14, 1);
    const int lamp_x = right - gp::kLampX, lamp_y = end + gp::kLampY;
    if (!power)
        box(lamp_x, lamp_y, gp::kLampW, gp::kLampH, 96, 92, 98);
    else if (S9xSGBPrinterGetFault())
    {
        const bool lit = (g_get_monotonic_time() / 400000) & 1;
        box(lamp_x, lamp_y, gp::kLampW, gp::kLampH, lit ? 255 : 90, lit ? 70 : 40, lit ? 50 : 40);
    }
    else if (S9xSGBPrinterPrinting())
        box(lamp_x, lamp_y, gp::kLampW, gp::kLampH, 70, 200, 90);
    else
        box(lamp_x, lamp_y, gp::kLampW, gp::kLampH, 150, 60, 70);
    return true;
}

bool Snes9xGBPrinter::scroll(GdkEventScroll *event)
{
    double x = 0, y = 0;
    switch (event->direction)
    {
    case GDK_SCROLL_UP:     y = -1; break;
    case GDK_SCROLL_DOWN:   y = 1; break;
    case GDK_SCROLL_LEFT:   x = -1; break;
    case GDK_SCROLL_RIGHT:  x = 1; break;
    case GDK_SCROLL_SMOOTH: x = event->delta_x; y = event->delta_y; break;
    }
    if (event->state & GDK_CONTROL_MASK)
    {
        smooth_zoom += y;
        const int steps = (int)smooth_zoom;
        smooth_zoom -= steps;
        if (steps)
            set_zoom(zoom() - steps);
        return true;
    }
    v_adjust->set_value(v_adjust->get_value() + y * 48 * zoom());
    h_adjust->set_value(h_adjust->get_value() + x * 48 * zoom());
    return true;
}

bool Snes9xGBPrinter::button_press(GdkEventButton *event)
{
    if (event->type == GDK_BUTTON_PRESS && event->button == 1)
    {
        if (on_body(event, gp::kPowerX, gp::kSwitchX + gp::kSwitchW - gp::kPowerX))
            flip_power();
        else if (on_body(event, gp::kFeedX, gp::kFeedW))
        {
            feed_down = S9xSGBPrinterPower() || !feed_down;
            if (S9xSGBPrinterPower())
            {
                feed_held.disconnect();
                feed_held = Glib::signal_timeout().connect([this]() -> bool {
                    feed();
                    return true;
                }, gp::kFeedAgainMs);
                feed();
            }
        }
        area.queue_draw();
        return true;
    }
    if (event->type != GDK_BUTTON_PRESS || event->button != 3)
        return false;
    const int x = (int)event->x - origin_x(), y = (int)event->y - origin_y();
    const bool on_paper = x >= 0 && x < gp::kWidth * zoom() && y >= 0 && event->y < page();
    context_menu(on_paper ? y / zoom() : -1, event);
    return true;
}

bool Snes9xGBPrinter::button_release(GdkEventButton *event)
{
    if (event->button != 1 || !feed_held.connected())
        return false;
    feed_held.disconnect();
    feed_down = false;
    area.queue_draw();
    return true;
}

bool Snes9xGBPrinter::on_body(const GdkEventButton *event, int left, int wide) const
{
    const double x = event->x - left, y = event->y - page() - gp::kFeedY;
    return x >= 0 && x < wide && y >= 0 && y < gp::kFeedH;
}

void Snes9xGBPrinter::feed()
{
    if (S9xSGBPrinterFeed())
        sync(true);
}

void Snes9xGBPrinter::flip_power()
{
    const bool on = !S9xSGBPrinterPower();
    S9xSGBPrinterSetPower(on);
    if (on && feed_down && S9xSGBPrinterSelfTest())
        sync(true);
    feed_held.disconnect();
    feed_down = false;
}

/* Where the window was the last time, if that screen is still there. */
void Snes9xGBPrinter::restore_place()
{
    const int w = gui_config->gb_printer_width, h = gui_config->gb_printer_height;
    if (w <= 0 || h <= 0)
        return;
    set_default_size(w, h);
    const int x = gui_config->gb_printer_x, y = gui_config->gb_printer_y, mid = x + w / 2, top = y + 10;
    GdkMonitor *monitor = gdk_display_get_monitor_at_point(gdk_display_get_default(), mid, top);
    GdkRectangle r;
    if (!monitor)
        return;
    gdk_monitor_get_geometry(monitor, &r);
    if (mid >= r.x && mid < r.x + r.width && top >= r.y && top < r.y + r.height)
        move(x, y);
}

void Snes9xGBPrinter::keep_place()
{
    if (!get_visible() || is_maximized())
        return;
    get_position(gui_config->gb_printer_x, gui_config->gb_printer_y);
    get_size(gui_config->gb_printer_width, gui_config->gb_printer_height);
}

void Snes9xGBPrinter::set_zoom(int value)
{
    gui_config->gb_printer_zoom = std::clamp(value, 1, gp::kMaxZoom);
    zoom_combo.set_active(zoom() - 1);
    // Wide enough for the paper, as far as the screen goes.
    int w, h;
    get_size(w, h);
    if (get_realized() && !is_maximized())
    {
        const int need = gp::kWidth * zoom() + 32 + w - area.get_allocated_width();
        const int most = get_screen()->get_width();
        if (need > w)
            resize(std::min(need, most), h);
    }
    sync(true);
}

void Snes9xGBPrinter::set_ink(int value)
{
    gui_config->gb_printer_ink = value;
    ink_combo.set_active(ink());
    area.queue_draw();
}

bool Snes9xGBPrinter::tick()
{
    // Another device took the port: the printer is out of it, once no dialog of ours is up.
    if (!S9xSGBPrinterConnected())
    {
        if (busy)
            return true;
        S9xCloseGBPrinterWindow();
        return false;
    }
    // No Game Boy runs its clock any more: the print just finishes.
    if (!gui_config->rom_loaded || !(Settings.SuperGameBoy || Settings.SGB_BIOSModeActive))
        S9xSGBPrinterHurry();
    refresh(false);
    Strip strip;
    if (paper.finished(strip, Settings.Paused) && !gui_config->gb_printer_send_to.empty())
        send(strip);
    return true;
}

void Snes9xGBPrinter::refresh(bool force)
{
    const bool printing = S9xSGBPrinterPrinting();
    if (printing != was_printing || S9xSGBPrinterGetFault())
        area.queue_draw();   // the lamp
    was_printing = printing;
    progress.set_fraction(S9xSGBPrinterProgress() / 100.0);

    const bool end = force || at_end();
    if (paper.update(force))
    {
        sync(end);
        char text[128];
        snprintf(text, sizeof(text), _("%d mm of paper"), paper.millimeters());
        info_label.set_text(text);
    }
    hurry_button.set_sensitive(printing);
    const bool usable = paper.rows() > 0 && !printing;
    for (Gtk::Button *button : { &tear_button, &copy_button, &print_button, &png_button, &pdf_button })
        button->set_sensitive(usable);

    const gp::State now = gp::state(gui_config->rom_loaded && (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive));
    if (now.printing)
        last_notice.clear();
    const Glib::ustring text = now.ready && !last_notice.empty() ? last_notice : std::string(_(now.text));
    if (status_label.get_text() != text)
        status_label.set_text(text);
}

void Snes9xGBPrinter::notice(const std::string &text)
{
    last_notice = text;
    S9xSetInfoString(text.c_str());   // the game may cover this window
}

void Snes9xGBPrinter::error(const char *text)
{
    Busy hold(busy);
    Gtk::MessageDialog(*this, text, false, Gtk::MESSAGE_ERROR, Gtk::BUTTONS_CLOSE, true).run();
}

/* Stands for whatever the real printer would need: new batteries, a cable pushed home. */
void Snes9xGBPrinter::set_fault(int fault)
{
    S9xSGBPrinterSetFault(fault);
    fault_button.set_label(fault ? _("Fix the _Error") : _("Simulate _Error"));
    area.queue_draw();
}

/* The manual's error messages. With one on, the button is what fixes it. */
void Snes9xGBPrinter::fault_button_clicked()
{
    if (S9xSGBPrinterGetFault())
    {
        set_fault(SGB::kFaultNone);
        return;
    }
    menu = std::make_unique<Gtk::Menu>();
    for (int i = 0; i < gp::kFaultCount; i++)
    {
        auto item = Gtk::manage(new Gtk::MenuItem(_(gp::kFaultMenu[i])));
        item->signal_activate().connect([this, i] { set_fault(i + 1); });
        menu->append(*item);
    }
    menu->show_all();
    menu->popup_at_widget(&fault_button, Gdk::GRAVITY_SOUTH_WEST, Gdk::GRAVITY_NORTH_WEST, nullptr);
}

void Snes9xGBPrinter::add_send_to(const std::string &id, const std::string &text)
{
    if (send_ids.insert(id).second)
        send_combo.append(id, text);
}

/* Printers are added as they answer. One that is gone keeps its place, for when it is back. */
void Snes9xGBPrinter::fill_send_to()
{
    const std::string &to = gui_config->gb_printer_send_to;
    if (send_ids.empty())
    {
        filling = true;
        add_send_to(kWindowOnly, _("This window only"));
        add_send_to("png", _("PNG file"));
        add_send_to("pdf", _("PDF file"));
        if (!to.compare(0, 8, "printer:"))
            add_send_to(to, to.substr(8));
        send_combo.set_active_id(send_ids.count(to) ? to : std::string(kWindowOnly));
        filling = false;
    }
    std::weak_ptr<int> here = alive;
    find_printers([this, here](const std::string &name) {
        if (!here.expired())
            add_send_to("printer:" + name, name);
    }, [] {});
}

bool Snes9xGBPrinter::save_picture(const std::string &path, const Strip &strip, bool as_pdf)
{
    ppuviewer::Image image;
    image.width = gp::kWidth;
    image.height = gp::picture(strip, ink(), image.pixels);
    if (image.empty())
        return false;
    if (!as_pdf)
        return ppuviewer::write_png(path, image);
    const std::string pdf = gp::pdf(image.pixels, image.height, ink());
    std::ofstream file(path, std::ios::binary);
    file.write(pdf.data(), (std::streamsize)pdf.size());
    file.close();
    return !pdf.empty() && !file.fail();
}

/* A print on its way to where the list says. */
void Snes9xGBPrinter::send(const Strip &strip)
{
    std::vector<uint32_t> pic;
    if (gp::picture(strip, ink(), pic) <= 0)
        return;   // only blank paper
    const std::string &to = gui_config->gb_printer_send_to;
    if (!to.compare(0, 8, "printer:"))
    {
        send_to_printer(strip, to.substr(8));
        return;
    }
    const bool as_pdf = to == "pdf";
    const std::string path = S9xNumberedScreenshotPath(as_pdf ? "printout.pdf" : "printout.png");
    if (!path.empty() && save_picture(path, strip, as_pdf))
        notice(std::string(_("Saved")) + " " + Glib::path_get_basename(path));
    else
        notice(_("Failed to save the printout."));
}

/* Looked up first: GTK prints on another printer when the named one is gone. */
void Snes9xGBPrinter::send_to_printer(const Strip &strip, const std::string &name)
{
    last_notice = _("Sending to the printer...");
    std::weak_ptr<int> here = alive;
    auto there = std::make_shared<bool>(false);
    const int scale = zoom(), color = ink();
    auto done = [this, here](bool ok) {
        if (!here.expired())
            notice(ok ? _("Sent to the printer.") : _("The printer did not take the print. Try Print..."));
    };
    auto start = [there, strip, name, scale, color, done] {
        if (!*there)
        {
            done(false);
            return;
        }
        auto op = make_operation(strip, scale, color);
        auto settings = Gtk::PrintSettings::create();
        settings->set_printer(name);
        op->set_print_settings(settings);
        op->set_allow_async(true);
        op->signal_done().connect([done](Gtk::PrintOperationResult result) {
            done(result == Gtk::PRINT_OPERATION_RESULT_APPLY);
        });
        // Kept here, not in the window: a print goes on when that closes.
        static std::vector<Glib::RefPtr<Gtk::PrintOperation>> jobs;
        jobs.erase(std::remove_if(jobs.begin(), jobs.end(), [](const auto &job) { return job->is_finished(); }), jobs.end());
        jobs.push_back(op);
        try
        {
            op->run(Gtk::PRINT_OPERATION_ACTION_PRINT);
        }
        catch (const Glib::Error &)
        {
            done(false);
        }
    };
    // Not from inside the search, which printing starts another of.
    find_printers([there, name](const std::string &found) { *there |= found == name; },
                  [start] { Glib::signal_idle().connect_once(start); });
}

void Snes9xGBPrinter::copy(const Strip &strip)
{
    std::vector<uint32_t> pic;
    const int h = gp::picture(strip, ink(), pic);
    if (h > 0)
        Gtk::Clipboard::get()->set_image(
            Glib::wrap(gdk_pixbuf_get_from_surface(make_surface(pic, gp::kWidth, h)->cobj(), 0, 0, gp::kWidth, h)));
}

/* The strips below are copies: the game may print on behind the dialogs. */
void Snes9xGBPrinter::save(const Strip &from, bool as_pdf)
{
    const Strip strip = from;
    std::vector<uint32_t> pic;
    if (gp::picture(strip, ink(), pic) <= 0)
        return;
    const std::string suffix = as_pdf ? ".pdf" : ".png";
    std::string path;
    {
        Busy hold(busy);
        Gtk::FileChooserDialog dialog(*this, _("Game Boy Printer"), Gtk::FILE_CHOOSER_ACTION_SAVE);
        dialog.add_button(_("_Cancel"), Gtk::RESPONSE_CANCEL);
        dialog.add_button(_("_Save"), Gtk::RESPONSE_ACCEPT);
        dialog.set_do_overwrite_confirmation(true);
        S9xNumberExportDialog(dialog, ("printout" + suffix).c_str());
        auto filter = Gtk::FileFilter::create();
        filter->set_name(as_pdf ? "PDF (*.pdf)" : "PNG (*.png)");
        filter->add_pattern("*" + suffix);
        dialog.add_filter(filter);
        if (dialog.run() != Gtk::RESPONSE_ACCEPT)
            return;
        path = dialog.get_filename();
    }
    if (path.empty())
        return;
    if (path.size() < 4 || path.compare(path.size() - 4, 4, suffix) != 0)
        path += suffix;
    S9xRememberExportDir(path);
    if (!save_picture(path, strip, as_pdf))
        error(_("Failed to save the printout."));
}

void Snes9xGBPrinter::print(const Strip &strip)
{
    std::vector<uint32_t> pic;
    if (gp::picture(strip, ink(), pic) <= 0)
        return;
    auto op = make_operation(strip, zoom(), ink());
    bool ok = true;
    {
        Busy hold(busy);
        try
        {
            ok = op->run(Gtk::PRINT_OPERATION_ACTION_PRINT_DIALOG, *this) != Gtk::PRINT_OPERATION_RESULT_ERROR;
        }
        catch (const Glib::Error &)
        {
            ok = false;
        }
    }
    if (!ok && alive)   // closed while the pages went out: nothing to tell it to
        error(_("Failed to print the printout."));
}

void Snes9xGBPrinter::tear_off()
{
    S9xSGBPrinterTearOff();
    refresh(true);
}

/* For the print under the mouse; on blank paper, for the whole strip. */
void Snes9xGBPrinter::context_menu(int row, GdkEventButton *event)
{
    int from = 0, to = paper.rows();
    const bool one = gp::print_at(paper.strip, row, from, to);
    auto strip = std::make_shared<Strip>(paper.strip.begin() + (size_t)from * gp::kWidth,
                                         paper.strip.begin() + (size_t)to * gp::kWidth);
    const bool usable = paper.rows() > 0 && !S9xSGBPrinterPrinting();

    menu = std::make_unique<Gtk::Menu>();
    auto add = [this](const char *text, bool sensitive, const std::function<void()> &action) {
        auto item = Gtk::manage(new Gtk::MenuItem(text, true));
        item->set_sensitive(sensitive);
        item->signal_activate().connect([action] { action(); });
        menu->append(*item);
    };
    add(one ? _("This print") : _("The whole paper"), false, [] {});
    menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
    add(_("_Copy"), usable, [this, strip] { copy(*strip); });
    add(_("P_rint..."), usable, [this, strip] { print(*strip); });
    add(_("Save P_NG..."), usable, [this, strip] { save(*strip, false); });
    add(_("Save P_DF..."), usable, [this, strip] { save(*strip, true); });
    menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
    auto inks = Gtk::manage(new Gtk::Menu());
    for (int i = 0; i < gp::kInkCount; i++)
    {
        auto item = Gtk::manage(new Gtk::CheckMenuItem(_(gp::kInks[i].name)));
        item->set_draw_as_radio(true);
        item->set_active(i == ink());
        item->signal_activate().connect([this, i] { set_ink(i); });
        inks->append(*item);
    }
    auto ink_item = Gtk::manage(new Gtk::MenuItem(_("C_olor"), true));
    ink_item->set_submenu(*inks);
    menu->append(*ink_item);
    add(_("_Tear Off"), usable, [this] { tear_off(); });

    mark_from = one ? from : 0;
    mark_to = one ? to : 0;
    area.queue_draw();
    menu->signal_deactivate().connect([this] {
        mark_from = mark_to = 0;
        area.queue_draw();
    });
    menu->show_all();
    menu->popup_at_pointer((GdkEvent *)event);
}

static std::unique_ptr<Snes9xGBPrinter> printer_window;

bool S9xTakeGBLinkPort(const char *holder)
{
    std::string text = _("The Game Boy has one link port, and this is connected to it: %s.\n\nDisconnect it and continue?");
    const size_t at = text.find("%s");
    if (at != std::string::npos)
        text.replace(at, 2, holder);
    Gtk::MessageDialog msg(*top_level->window.get(), text, false, Gtk::MESSAGE_WARNING, Gtk::BUTTONS_OK_CANCEL, true);
    msg.set_title(_("Game Boy Link Port"));
    return msg.run() == Gtk::RESPONSE_OK;
}

void S9xToggleGBPrinterWindow()
{
    if (printer_window)
        S9xCloseGBPrinterWindow();
    else if (!S9xBarcodeReaderConnected() ||
             S9xTakeGBLinkPort(S9xBarcodeReaderName(S9xBarcodeReaderFor(gui_config->rom_loaded))))
        printer_window = std::make_unique<Snes9xGBPrinter>();
}

bool S9xGBPrinterWindowOpen()
{
    return printer_window != nullptr;
}

void S9xCloseGBPrinterWindow()
{
    if (!printer_window)
        return;
    printer_window->shutdown();
    printer_window->hide();
    // This may run from the window's own handlers, where destroying it is
    // unsafe, or while a print runs the main loop inside it: let those finish first.
    auto *window = printer_window.release();
    Glib::signal_timeout().connect([window]() -> bool {
        if (window->in_use())
            return true;
        delete window;
        return false;
    }, 50);
}
