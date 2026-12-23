#include "GBPrinterWindow.hpp"
#include "EmuApplication.hpp"
#include "EmuConfig.hpp"
#include "PPUViewerWindow.hpp"

#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QApplication>
#include <QBasicTimer>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QScreen>
#include <QScrollBar>
#include <QTimerEvent>
#include <QVBoxLayout>
#ifdef HAVE_QT_PRINTSUPPORT
#include <QPrintDialog>
#include <QPrinter>
#include <QPrinterInfo>
#endif
#include <algorithm>
#include <memory>

#include "snes9x.h"
#include "display.h"
#include "sgb/sgb.h"

namespace gp = gbprintout;

/* Top to bottom: the desk, the paper with its torn edge, the printer's slot. */
class GBPrinterWindow::PaperView : public QAbstractScrollArea
{
  public:
    explicit PaperView(GBPrinterWindow *owner)
        : QAbstractScrollArea(owner), owner(owner)
    {
        setMinimumSize(380, 320);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        verticalScrollBar()->setSingleStep(32);
        horizontalScrollBar()->setSingleStep(32);
    }

    int zoom() const { return owner->zoom(); }
    int rows() const { return owner->paper.rows(); }
    int tornEdge() const { return rows() ? 6 : 0; }
    int page() const { return std::max(1, viewport()->height() - kSlot); }
    bool atEnd() const { return verticalScrollBar()->value() >= verticalScrollBar()->maximum(); }

    // Ranges for the paper as it is; to_end follows a print coming out.
    void sync(bool to_end)
    {
        auto v = verticalScrollBar(), h = horizontalScrollBar();
        v->setPageStep(page());
        v->setRange(0, std::max(0, rows() * zoom() + tornEdge() - page()));
        h->setPageStep(viewport()->width());
        h->setRange(0, std::max(0, gp::kWidth * zoom() - viewport()->width()));
        if (to_end)
            v->setValue(v->maximum());
        viewport()->update();
    }

    // Where the paper's first dot is: blank paper leads it, as long as what is still in the case.
    QPoint origin() const
    {
        const int w = gp::kWidth * zoom(), h = rows() * zoom(), edge = tornEdge();
        return { w < viewport()->width() ? (viewport()->width() - w) / 2 : -horizontalScrollBar()->value(),
                 (h + edge < page() ? page() - h : edge - verticalScrollBar()->value()) + gp::kInside * zoom() };
    }

    // The paper's row under a point, or -1.
    int rowAt(const QPoint &pos) const
    {
        const QPoint at = origin();
        if (pos.y() < at.y() || pos.y() >= page() || pos.x() < at.x() || pos.x() >= at.x() + gp::kWidth * zoom())
            return -1;
        const int row = (pos.y() - at.y()) / zoom();
        return row < rows() ? row : -1;
    }

  protected:
    void paintEvent(QPaintEvent *) override;

    void resizeEvent(QResizeEvent *) override
    {
        sync(at_end);
    }

    void scrollContentsBy(int, int) override
    {
        at_end = atEnd();
        viewport()->update();
    }

    void wheelEvent(QWheelEvent *event) override
    {
        if (event->modifiers() & Qt::ControlModifier)
        {
            if (event->angleDelta().y())
                owner->setZoom(zoom() + (event->angleDelta().y() > 0 ? 1 : -1));
            event->accept();
            return;
        }
        QAbstractScrollArea::wheelEvent(event);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton)
            return;
        if (bodyPart(gp::kPowerX, gp::kSwitchX + gp::kSwitchW - gp::kPowerX).contains(event->pos()))
            flipPower();
        else if (feedButton().contains(event->pos()))
        {
            feed_down = S9xSGBPrinterPower() || !feed_down;
            if (S9xSGBPrinterPower())
            {
                feed_held.start(gp::kFeedAgainMs, this);
                feed();
            }
        }
        viewport()->update();
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton || !feed_held.isActive())
            return;
        feed_held.stop();
        feed_down = false;
        viewport()->update();
    }

    void timerEvent(QTimerEvent *event) override
    {
        if (event->timerId() == feed_held.timerId())
            feed();
        else
            QAbstractScrollArea::timerEvent(event);
    }

    void contextMenuEvent(QContextMenuEvent *event) override
    {
        if (viewport()->rect().contains(event->pos()))
            owner->contextMenu(rowAt(event->pos()), event->globalPos());
    }

  private:
    static constexpr int kSlot = gp::kBodyHeight;
    QRect bodyPart(int x, int w) const { return { x, page() + gp::kFeedY, w, gp::kFeedH }; }
    QRect feedButton() const { return bodyPart(gp::kFeedX, gp::kFeedW); }

    void feed()
    {
        bool fed = false;
        owner->onEmuThread([&fed] { fed = S9xSGBPrinterFeed(); });
        if (fed)
            sync(true);
    }

    void flipPower()
    {
        const bool on = !S9xSGBPrinterPower(), test = on && feed_down;
        owner->onEmuThread([on, test] {
            S9xSGBPrinterSetPower(on);
            if (test)
                S9xSGBPrinterSelfTest();
        });
        feed_held.stop();
        feed_down = false;
        if (test)
            sync(true);
    }

    GBPrinterWindow *owner;
    bool at_end = true;
    QBasicTimer feed_held;
    bool feed_down = false;
};

void GBPrinterWindow::PaperView::paintEvent(QPaintEvent *)
{
    QPainter p(viewport());
    const int right = viewport()->width(), bottom = viewport()->height();
    const int w = gp::kWidth * zoom(), h = rows() * zoom(), edge = tornEdge(), end = page();
    const QPoint at = origin();
    const int top = at.y() - gp::kInside * zoom();
    p.fillRect(viewport()->rect(), QColor(44, 52, 66));

    if (h)
    {
        p.fillRect(at.x() + 4, top, w, end - top, QColor(30, 36, 47));
        p.fillRect(at.x(), top, w, end - top, Qt::white);
        // Torn off the last strip: a row of teeth above the first line.
        p.setPen(Qt::NoPen);
        p.setBrush(Qt::white);
        for (int t = 0; t < w; t += edge)
        {
            const QPoint tooth[3] = { { at.x() + t, top + 1 },
                                      { at.x() + std::min(w, t + edge / 2), top - edge + 1 },
                                      { at.x() + std::min(w, t + edge) + 1, top + 1 } };
            p.drawPolygon(tooth, 3);
        }
        p.setBrush(Qt::NoBrush);

        const int first = std::max(0, -at.y() / zoom());
        const int count = std::min(rows() - first, bottom / zoom() + 2);
        if (count > 0)
        {
            const int ink = owner->ink();
            QImage picture(gp::kWidth, count, QImage::Format_RGB32);
            for (int y = 0; y < count; y++)
            {
                auto line = reinterpret_cast<QRgb *>(picture.scanLine(y));
                const uint8_t *grey = owner->paper.strip.data() + (size_t)(first + y) * gp::kWidth;
                for (int x = 0; x < gp::kWidth; x++)
                    line[x] = gp::argb(gp::shade(gp::level(grey[x], first + y, x, ink), ink));
            }
            p.drawImage(QRect(at.x(), at.y() + first * zoom(), w, count * zoom()), picture);
        }
        if (owner->mark_to > owner->mark_from)
        {
            p.setPen(QPen(QColor(255, 140, 0), 3, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
            p.drawRect(QRect(at.x(), at.y() + owner->mark_from * zoom(), w,
                             (owner->mark_to - owner->mark_from) * zoom()).adjusted(1, 1, -2, -2));
        }
    }

    // The printer the paper rises from.
    const int mid = right / 2, half = std::min(right / 2, w / 2 + 12);
    p.fillRect(0, end, right, bottom - end, QColor(196, 198, 204));
    p.fillRect(0, end, right, 1, QColor(232, 233, 236));
    p.fillRect(mid - half, end, half * 2, 5, QColor(58, 60, 68));
    static QElapsedTimer blink;
    if (!blink.isValid())
        blink.start();
    p.fillRect(feedButton(), feed_down ? QColor(104, 20, 74) : QColor(158, 34, 112));
    QFont font = p.font();
    font.setPixelSize(10);
    font.setBold(true);
    p.setFont(font);
    p.setPen(Qt::white);
    p.drawText(feedButton(), Qt::AlignCenter, QStringLiteral("FEED")); // the words as on the real one
    const bool power = S9xSGBPrinterPower();
    p.setPen(QColor(70, 72, 80));
    p.drawText(bodyPart(gp::kPowerX, gp::kSwitchX - gp::kPowerX), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("POWER"));
    const QRect sw = bodyPart(gp::kSwitchX, gp::kSwitchW);
    p.fillRect(sw, QColor(120, 122, 130));
    p.fillRect(power ? sw.right() - 13 : sw.x() + 1, sw.y() + 1, 13, sw.height() - 2, QColor(236, 237, 240));
    p.setPen(Qt::white);
    p.drawText(sw.adjusted(power ? 0 : 14, 0, power ? -14 : 0, 0), Qt::AlignCenter, power ? QStringLiteral("ON") : QStringLiteral("OFF"));
    p.fillRect(right - gp::kLampX, end + gp::kLampY, gp::kLampW, gp::kLampH,
               !power ? QColor(96, 92, 98)
               : S9xSGBPrinterGetFault() ? ((blink.elapsed() / 400) & 1 ? QColor(255, 70, 50) : QColor(90, 40, 40))
               : S9xSGBPrinterPrinting() ? QColor(70, 200, 90) : QColor(150, 60, 70));
}

#ifdef HAVE_QT_PRINTSUPPORT
/* Real size times the magnification, as far as the page is wide. */
static bool printStrip(QPrinter &printer, const gp::Strip &strip, int zoom, int ink)
{
    const QRectF area = printer.pageLayout().paintRectPixels(printer.resolution());
    const double dot = gp::dot_size(area.width(), printer.resolution(), zoom);
    QPainter painter;
    if (!painter.begin(&printer))
        return false;
    bool ok = true, started = false;
    std::vector<uint32_t> dots;
    for (const gp::Page &page : gp::pages(strip, (int)(area.height() / dot)))
    {
        if (started && !(ok = printer.newPage()))
            break;
        started = true;
        gp::enlarged(strip, ink, page.first, page.last, dots);
        const QImage picture((const uchar *)dots.data(), gp::kWidth * gp::kDotPixels,
                             (page.last - page.first) * gp::kDotPixels, QImage::Format_RGB32);
        const double w = gp::kWidth * dot;
        painter.drawImage(QRectF((area.width() - w) / 2, 0, w, (page.last - page.first) * dot), picture);
    }
    ok = painter.end() && ok;
    return ok && printer.printerState() != QPrinter::Error && printer.printerState() != QPrinter::Aborted;
}
#endif

GBPrinterWindow::GBPrinterWindow(QWidget *parent, EmuApplication *app_)
    : QWidget(parent, Qt::Window), app(app_)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Game Boy Printer"));

    auto button = [this](const QString &text, auto action) {
        auto b = new QPushButton(text);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, action);
        return b;
    };
    auto group = [](const QString &title) {
        auto box = new QGroupBox(title);
        auto grid = new QGridLayout(box);
        grid->setColumnStretch(0, 1);
        grid->setColumnStretch(1, 1);
        return std::make_pair(box, grid);
    };

    auto [printer_box, printer_grid] = group(tr("Printer"));
    status_label = new QLabel;
    status_label->setWordWrap(true);
    status_label->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    status_label->setMinimumHeight(status_label->fontMetrics().lineSpacing() * 2 + 2);
    progress = new QProgressBar;
    progress->setRange(0, 100);
    progress->setTextVisible(false);
    progress->setMaximumHeight(10);
    hurry_button = button(tr("&Finish Now"), [this] {
        onEmuThread([] { S9xSGBPrinterHurry(); });
        refresh(false);
    });
    fault_button = button(tr("Simulate &Error"), [this] { faultButton(); });
    printer_grid->addWidget(status_label, 0, 0, 1, 2);
    printer_grid->addWidget(progress, 1, 0, 1, 2);
    printer_grid->addWidget(hurry_button, 2, 0);
    printer_grid->addWidget(fault_button, 2, 1);
    auto instant_check = new QCheckBox(tr("Always finish &instantly"));
    instant_check->setChecked(app->config->gb_printer_instant);
    connect(instant_check, &QCheckBox::toggled, this, [this](bool on) {
        app->config->gb_printer_instant = on;
        S9xSGBPrinterSetInstant(on);
    });
    printer_grid->addWidget(instant_check, 3, 0, 1, 2);

    auto [paper_box, paper_grid] = group(tr("Paper"));
    zoom_combo = new QComboBox;
    for (int i = 1; i <= gp::kMaxZoom; i++)
        zoom_combo->addItem(QStringLiteral("%1x").arg(i));
    zoom_combo->setCurrentIndex(zoom() - 1);
    connect(zoom_combo, &QComboBox::activated, this, [this](int index) { setZoom(index + 1); });
    ink_combo = new QComboBox;
    for (const gp::Ink &i : gp::kInks)
        ink_combo->addItem(tr(i.name));
    ink_combo->setCurrentIndex(ink());
    connect(ink_combo, &QComboBox::activated, this, [this](int index) { setInk(index); });
    info_label = new QLabel;
    tear_button = button(tr("&Tear Off"), [this] { tearOff(); });
    copy_button = button(tr("&Copy"), [this] { copy(paper.strip); });
    paper_grid->addWidget(new QLabel(tr("Zoom:")), 0, 0);
    paper_grid->addWidget(zoom_combo, 0, 1);
    paper_grid->addWidget(new QLabel(tr("Color:")), 1, 0);
    paper_grid->addWidget(ink_combo, 1, 1);
    paper_grid->addWidget(info_label, 2, 0, 1, 2);
    paper_grid->addWidget(tear_button, 3, 0);
    paper_grid->addWidget(copy_button, 3, 1);

    auto [send_box, send_grid] = group(tr("Send each print to"));
    send_combo = new QComboBox;
    // Printer names run long: the list is as wide as they need, the box is not.
    send_combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    send_combo->setMinimumContentsLength(18);
    send_grid->addWidget(send_combo, 0, 0, 1, 2);
    connect(send_combo, &QComboBox::activated, this, [this](int index) {
        const std::string to = send_combo->itemData(index).toString().toStdString();
        if (to == app->config->gb_printer_send_to)
            return;
        app->config->gb_printer_send_to = to;
        paper.skip(); // what is out already stays here
        last_notice.clear();
    });

    auto [whole_box, whole_grid] = group(tr("The whole paper"));
    print_button = button(tr("P&rint..."), [this] { print(paper.strip); });
    png_button = button(tr("Save P&NG..."), [this] { save(paper.strip, false); });
    pdf_button = button(tr("Save P&DF..."), [this] { save(paper.strip, true); });
    whole_grid->addWidget(print_button, 0, 0, 1, 2);
    whole_grid->addWidget(png_button, 1, 0);
    whole_grid->addWidget(pdf_button, 1, 1);
#ifndef HAVE_QT_PRINTSUPPORT
    print_button->hide();
#endif

    auto side = new QVBoxLayout;
    for (QGroupBox *box : { printer_box, paper_box, send_box, whole_box })
    {
        box->setFixedWidth(230);
        side->addWidget(box);
    }
    side->addStretch(1);
    view = new PaperView(this);
    view->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn); // the paper would jump sideways as it came
    auto layout = new QHBoxLayout(this);
    layout->addLayout(side);
    layout->addWidget(view, 1);

    // The wheel scrolls the paper, not a closed list: it could pick another printer.
    for (QComboBox *combo : { zoom_combo, ink_combo, send_combo })
        combo->installEventFilter(this);

    S9xSGBPrinterSetInstant(app->config->gb_printer_instant);
    onEmuThread([] { S9xSGBPrinterConnect(true); });
    fillSendTo();
    paper.open();
    resize(sizeHint().expandedTo(QSize(640, 480)));
    setZoom(zoom());
    const auto &at = *app->config;
    if (at.gb_printer_width > 0 && at.gb_printer_height > 0)
    {
        const QRect place(at.gb_printer_x, at.gb_printer_y, at.gb_printer_width, at.gb_printer_height);
        resize(place.size());
        if (QGuiApplication::screenAt(place.topLeft() + QPoint(place.width() / 2, 10)))
            move(place.topLeft());
    }
    refresh(true);
    connect(&timer, &QTimer::timeout, this, [this] { tick(); });
    timer.start(gp::kTickMs);
}

GBPrinterWindow::~GBPrinterWindow()
{
    for (auto &job : jobs)
        if (job)
            job->wait(10000);
}

/* Where the window is when neither maximized nor minimized, for the next time. */
void GBPrinterWindow::keepPlace()
{
    if (!isVisible() || isMaximized() || isFullScreen() || isMinimized())
        return;
    app->config->gb_printer_x = pos().x();
    app->config->gb_printer_y = pos().y();
    app->config->gb_printer_width = width();
    app->config->gb_printer_height = height();
}

void GBPrinterWindow::moveEvent(QMoveEvent *event)
{
    QWidget::moveEvent(event);
    keepPlace();
}

void GBPrinterWindow::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    keepPlace();
}

void GBPrinterWindow::closeEvent(QCloseEvent *event)
{
    timer.stop();
    if (S9xSGBPrinterConnected())
        onEmuThread([] { S9xSGBPrinterConnect(false); });
    event->accept();
}

void GBPrinterWindow::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape)
        close();
    else
        QWidget::keyPressEvent(event);
}

bool GBPrinterWindow::eventFilter(QObject *object, QEvent *event)
{
    if (event->type() == QEvent::Wheel)
    {
        QCoreApplication::sendEvent(view->viewport(), event);
        return true;
    }
    if (object == send_combo && event->type() == QEvent::MouseButtonPress)
        fillSendTo(); // printers come and go
    return QWidget::eventFilter(object, event);
}

int GBPrinterWindow::zoom() const
{
    return std::clamp(app->config->gb_printer_zoom, 1, gp::kMaxZoom);
}

int GBPrinterWindow::ink() const
{
    const int i = app->config->gb_printer_ink;
    return i >= 0 && i < gp::kInkCount ? i : 0;
}

void GBPrinterWindow::setZoom(int value)
{
    app->config->gb_printer_zoom = std::clamp(value, 1, gp::kMaxZoom);
    zoom_combo->setCurrentIndex(zoom() - 1);
    // Wide enough for the paper, as far as the screen goes.
    if (!isMaximized() && !isFullScreen())
    {
        const int beside = isVisible() ? width() - view->viewport()->width() : 290;
        const int need = gp::kWidth * zoom() + 32 + beside;
        const int most = screen() ? screen()->availableGeometry().width() : need;
        if (need > width())
            resize(std::min(need, most), height());
    }
    view->sync(true);
}

void GBPrinterWindow::setInk(int value)
{
    app->config->gb_printer_ink = value;
    ink_combo->setCurrentIndex(ink());
    view->viewport()->update();
}

/* The printer's state is the core's. */
void GBPrinterWindow::onEmuThread(const std::function<void()> &func)
{
    if (app->emu_thread)
        app->emu_thread->runOnThread(func, true);
}

void GBPrinterWindow::tick()
{
    // Another device took the port: the printer is out of it, once no menu or dialog of ours is up.
    if (!S9xSGBPrinterConnected())
    {
        if (!QApplication::activeModalWidget() && !QApplication::activePopupWidget())
            close();
        return;
    }
    const bool running = app->isCoreActive() && (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive);
    // No Game Boy runs its clock any more: the print just finishes.
    if (!running && S9xSGBPrinterPrinting())
        onEmuThread([] { S9xSGBPrinterHurry(); });
    refresh(false);
    Strip strip;
    if (paper.finished(strip, Settings.Paused) && !app->config->gb_printer_send_to.empty())
        send(strip);
}

void GBPrinterWindow::refresh(bool force)
{
    const bool printing = S9xSGBPrinterPrinting();
    if (printing != was_printing || S9xSGBPrinterGetFault())
        view->viewport()->update(); // the lamp
    was_printing = printing;
    progress->setValue(S9xSGBPrinterProgress());

    const bool end = force || view->atEnd();
    if (paper.update(force))
    {
        view->sync(end);
        info_label->setText(tr("%d mm of paper").replace(QStringLiteral("%d"), QString::number(paper.millimeters())));
    }
    hurry_button->setEnabled(printing);
    const bool usable = paper.rows() > 0 && !printing;
    for (QPushButton *b : { tear_button, copy_button, print_button, png_button, pdf_button })
        b->setEnabled(usable);

    const gp::State now = gp::state(app->isCoreActive() && (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive));
    if (now.printing)
        last_notice.clear();
    const QString text = now.ready && !last_notice.isEmpty() ? last_notice : tr(now.text);
    if (status_label->text() != text)
        status_label->setText(text);
}

void GBPrinterWindow::notice(const QString &text)
{
    last_notice = text;
    // The game may cover this window.
    if (app->emu_thread)
        app->emu_thread->runOnThread([message = text.toStdString()] { S9xSetInfoString(message.c_str()); });
}

/* Stands for whatever the real printer would need: new batteries, a cable pushed home. */
void GBPrinterWindow::setFault(int fault)
{
    onEmuThread([fault] { S9xSGBPrinterSetFault(fault); });
    fault_button->setText(fault ? tr("Fix the &Error") : tr("Simulate &Error"));
    view->viewport()->update();
}

/* The manual's error messages. With one on, the button is what fixes it. */
void GBPrinterWindow::faultButton()
{
    if (S9xSGBPrinterGetFault())
    {
        setFault(SGB::kFaultNone);
        return;
    }
    QMenu menu(this);
    for (int i = 0; i < gp::kFaultCount; i++)
        menu.addAction(tr(gp::kFaultMenu[i]))->setData(i + 1);
    QAction *pick = menu.exec(fault_button->mapToGlobal(QPoint(0, fault_button->height())));
    if (pick)
        setFault(pick->data().toInt());
}

void GBPrinterWindow::fillSendTo()
{
    const QString to = QString::fromStdString(app->config->gb_printer_send_to);
    const QString prefix = QStringLiteral("printer:");
    send_combo->clear();
    send_combo->addItem(tr("This window only"), QString());
    send_combo->addItem(tr("PNG file"), QStringLiteral("png"));
    send_combo->addItem(tr("PDF file"), QStringLiteral("pdf"));
#ifdef HAVE_QT_PRINTSUPPORT
    for (const QString &name : QPrinterInfo::availablePrinterNames())
        send_combo->addItem(name, prefix + name);
#endif
    int pick = send_combo->findData(to);
    if (pick < 0 && to.startsWith(prefix))
    {
        // One that is gone keeps its place, for when it is back.
        send_combo->addItem(to.mid(prefix.size()), to);
        pick = send_combo->count() - 1;
    }
    send_combo->setCurrentIndex(std::max(0, pick));
    int wide = 0;
    for (int i = 0; i < send_combo->count(); i++)
        wide = std::max(wide, send_combo->fontMetrics().horizontalAdvance(send_combo->itemText(i)));
    send_combo->view()->setMinimumWidth(wide + 40);
}

bool GBPrinterWindow::savePicture(const QString &path, const Strip &strip, bool as_pdf)
{
    ppuviewer::Image image;
    image.width  = gp::kWidth;
    image.height = gp::picture(strip, ink(), image.pixels);
    if (image.empty())
        return false;
    if (!as_pdf)
        return ppuviewer::write_png(path.toStdString(), image);
    const std::string pdf = gp::pdf(image.pixels, image.height, ink());
    QFile file(path);
    return !pdf.empty() && file.open(QIODevice::WriteOnly) &&
           file.write(pdf.data(), (qint64)pdf.size()) == (qint64)pdf.size() && file.flush();
}

/* A print on its way to where the list says. The printer gets its own thread:
 * one that is off or on the network can take seconds to answer. */
void GBPrinterWindow::send(const Strip &strip)
{
    std::vector<uint32_t> pic;
    if (gp::picture(strip, ink(), pic) <= 0)
        return; // only blank paper
    const QString to = QString::fromStdString(app->config->gb_printer_send_to);
    if (to.startsWith(QStringLiteral("printer:")))
    {
#ifdef HAVE_QT_PRINTSUPPORT
        last_notice = tr("Sending to the printer...");
        auto ok = std::make_shared<bool>(false);
        auto job = QThread::create([ok, strip, name = to.mid(8), title = tr("Game Boy Printer"), z = zoom(), i = ink()] {
            const QPrinterInfo info = QPrinterInfo::printerInfo(name);
            if (info.isNull())
                return; // gone: Qt would take another one, or a file
            QPrinter printer(info, QPrinter::HighResolution);
            printer.setDocName(title);
            *ok = printer.isValid() && printStrip(printer, strip, z, i);
        });
        connect(job, &QThread::finished, this, [this, ok] {
            notice(*ok ? tr("Sent to the printer.") : tr("The printer did not take the print. Try Print..."));
        });
        connect(job, &QThread::finished, job, &QObject::deleteLater);
        jobs.erase(std::remove_if(jobs.begin(), jobs.end(), [](const auto &j) { return j.isNull(); }), jobs.end());
        jobs.push_back(job);
        job->start();
#endif
        return;
    }
    const bool as_pdf = to == QStringLiteral("pdf");
    const QString path = ppuNumberedScreenshotPath(as_pdf ? QStringLiteral("printout.pdf") : QStringLiteral("printout.png"));
    if (!path.isEmpty() && savePicture(path, strip, as_pdf))
        notice(tr("Saved") + QStringLiteral(" ") + QFileInfo(path).fileName());
    else
        notice(tr("Failed to save the printout."));
}

void GBPrinterWindow::copy(const Strip &strip)
{
    std::vector<uint32_t> pic;
    const int h = gp::picture(strip, ink(), pic);
    if (h > 0)
        QGuiApplication::clipboard()->setImage(
            QImage((const uchar *)pic.data(), gp::kWidth, h, gp::kWidth * 4, QImage::Format_RGB32).copy());
}

/* The strips below are copies: the game may print on behind the dialogs. */
void GBPrinterWindow::save(const Strip &from, bool as_pdf)
{
    const Strip strip = from;
    std::vector<uint32_t> pic;
    if (gp::picture(strip, ink(), pic) <= 0)
        return;
    const QString suffix = as_pdf ? QStringLiteral(".pdf") : QStringLiteral(".png");
    QString path = QFileDialog::getSaveFileName(this, tr("Game Boy Printer"),
                                                ppuNumberedExportPath(QStringLiteral("printout") + suffix),
                                                as_pdf ? QStringLiteral("PDF (*.pdf)") : QStringLiteral("PNG (*.png)"));
    if (path.isEmpty())
        return;
    if (QFileInfo(path).suffix().isEmpty())
        path += suffix;
    ppuRememberExportDir(path);
    if (!savePicture(path, strip, as_pdf))
        QMessageBox::critical(this, tr("Game Boy Printer"), tr("Failed to save the printout."));
}

void GBPrinterWindow::print(const Strip &from)
{
#ifdef HAVE_QT_PRINTSUPPORT
    const Strip strip = from;
    std::vector<uint32_t> pic;
    if (gp::picture(strip, ink(), pic) <= 0)
        return;
    QPrinter printer(QPrinter::HighResolution);
    printer.setDocName(tr("Game Boy Printer"));
    QPrintDialog dialog(&printer, this);
    dialog.setOptions(QAbstractPrintDialog::PrintToFile | QAbstractPrintDialog::PrintShowPageSize);
    if (dialog.exec() == QDialog::Accepted && !printStrip(printer, strip, zoom(), ink()))
        QMessageBox::critical(this, tr("Game Boy Printer"), tr("Failed to print the printout."));
#endif
}

void GBPrinterWindow::tearOff()
{
    onEmuThread([] { S9xSGBPrinterTearOff(); });
    refresh(true);
}

/* For the print under the mouse; on blank paper, for the whole strip. */
void GBPrinterWindow::contextMenu(int row, const QPoint &at)
{
    int from = 0, to = paper.rows();
    const bool one = gp::print_at(paper.strip, row, from, to);
    const Strip strip(paper.strip.begin() + (size_t)from * gp::kWidth, paper.strip.begin() + (size_t)to * gp::kWidth);
    const bool usable = paper.rows() > 0 && !S9xSGBPrinterPrinting();

    QMenu menu(this);
    menu.addAction(one ? tr("This print") : tr("The whole paper"))->setEnabled(false);
    menu.addSeparator();
    QAction *copy_item = menu.addAction(tr("&Copy"));
    QAction *print_item = menu.addAction(tr("P&rint..."));
    QAction *png_item = menu.addAction(tr("Save P&NG..."));
    QAction *pdf_item = menu.addAction(tr("Save P&DF..."));
    menu.addSeparator();
    QMenu *inks = menu.addMenu(tr("C&olor"));
    for (int i = 0; i < gp::kInkCount; i++)
    {
        QAction *item = inks->addAction(tr(gp::kInks[i].name));
        item->setCheckable(true);
        item->setChecked(i == ink());
        item->setData(i);
    }
    QAction *tear_item = menu.addAction(tr("&Tear Off"));
    for (QAction *item : { copy_item, print_item, png_item, pdf_item, tear_item })
        item->setEnabled(usable);
#ifndef HAVE_QT_PRINTSUPPORT
    print_item->setVisible(false);
#endif

    mark_from = one ? from : 0;
    mark_to = one ? to : 0;
    view->viewport()->update();
    QAction *pick = menu.exec(at);
    mark_from = mark_to = 0;
    view->viewport()->update();
    if (!pick)
        return;
    if (pick == copy_item)
        copy(strip);
    else if (pick == print_item)
        print(strip);
    else if (pick == png_item)
        save(strip, false);
    else if (pick == pdf_item)
        save(strip, true);
    else if (pick == tear_item)
        tearOff();
    else
        setInk(pick->data().toInt());
}
