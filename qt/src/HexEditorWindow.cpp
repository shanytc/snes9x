#include "HexEditorWindow.hpp"
#include "CheatSearchWindow.hpp"
#include "ToolWindows.hpp"
#include "EmuApplication.hpp"
#include "EmuConfig.hpp"
#include "memdomains.h"
#ifdef RETROACHIEVEMENTS_SUPPORT
#include "retroachievements.h"
#endif

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QShortcut>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cstring>

namespace {

QString hex(uint32_t value, int digits)
{
    return QString::number(value, 16).toUpper().rightJustified(digits, QLatin1Char('0'));
}

// A combo that asks for its items again each time it opens.
class DomainCombo : public QComboBox
{
  public:
    std::function<void()> before_popup;

    void showPopup() override
    {
        if (before_popup)
            before_popup();
        QComboBox::showPopup();
    }
};

const QColor kFrozen(255, 0, 255, 110); // Mesen's frozen-address magenta

} // namespace

/* ---- HexView ------------------------------------------------------------- */

HexView::HexView(QWidget *parent)
    : QAbstractScrollArea(parent)
{
    setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    setFocusPolicy(Qt::StrongFocus);
    viewport()->setMouseTracking(true);
    verticalScrollBar()->setSingleStep(1);
    updateMetrics();
}

const S9xMemDomain *HexView::liveDomain() const
{
    if (system < 0 || !S9xMemSystemActive(system))
        return nullptr;
    int count = 0;
    const S9xMemDomain *domains = S9xMemDomains(system, &count);
    return domain >= 0 && domain < count ? &domains[domain] : nullptr;
}

void HexView::onCore(const std::function<void()> &function)
{
    if (run_on_core) // not before the window hands it over
        run_on_core(function);
}

void HexView::setDomain(int system_, int domain_)
{
    system = system_;
    domain = domain_;
    cursor = anchor = 0;
    pending = -1;
    message.clear();
    verticalScrollBar()->setValue(0);
    if (!live)
        takeCopy();
    reload();
}

void HexView::setColumns(int columns_)
{
    const uint32_t keep = cursor;
    columns = std::max(1, columns_);
    updateMetrics();
    ensureVisible(keep);
    reload();
}

void HexView::setShowCharacters(bool show)
{
    show_chars = show;
    if (!show)
        text_side = false;
    updateMetrics();
    viewport()->update();
}

void HexView::setHighDensity(bool dense_)
{
    dense = dense_;
    updateMetrics();
    reload();
}

void HexView::setShowTooltips(bool show)
{
    tooltips = show;
    if (!show)
        QToolTip::hideText();
}

void HexView::setLive(bool live_)
{
    live = live_;
    if (live)
        copy.clear();
    else
        takeCopy();
    reload();
}

void HexView::refresh()
{
    if (!live)
        takeCopy();
    reload();
}

void HexView::setMessage(const QString &text)
{
    message = text;
    if (on_status)
        on_status();
}

// Not live: the whole domain, read once, is what the grid and Find use.
void HexView::takeCopy()
{
    onCore([this] {
        const S9xMemDomain *d = liveDomain();
        size = d ? d->size() : 0;
        writable = d && d->write;
        copy.resize(size);
        for (uint32_t i = 0; i < size; i++)
            copy[i] = d->read(i);
    });
}

// The rows on screen, and which of them are frozen.
void HexView::reload()
{
    const uint64_t start = (uint64_t)verticalScrollBar()->value() * columns;
    const uint64_t want = (uint64_t)(visibleRows() + 1) * columns;
    onCore([&] {
        const S9xMemDomain *d = liveDomain();
        if (live)
        {
            size = d ? d->size() : 0;
            writable = d && d->write;
        }
        view_start = (uint32_t)std::min<uint64_t>(start, size);
        const uint32_t n = (uint32_t)std::min<uint64_t>(want, size - view_start);
        view_bytes.resize(n);
        view_frozen.assign(n, 0);
        cursor_value = -1;
        if (live && d)
        {
            for (uint32_t i = 0; i < n; i++)
                view_bytes[i] = d->read(view_start + i);
            if (cursor < size)
                cursor_value = d->read(cursor);
        }
        if (S9xMemFrozenCount())
            for (uint32_t i = 0; i < n; i++)
                view_frozen[i] = S9xMemIsFrozen(system, domain, view_start + i);
    });
    if (!live)
    {
        for (uint32_t i = 0; i < view_bytes.size(); i++)
            view_bytes[i] = view_start + i < copy.size() ? copy[view_start + i] : 0;
        cursor_value = cursor < copy.size() ? copy[cursor] : -1;
    }
    if (size != laid_out_size)
    {
        laid_out_size = size; // first: the new scroll range may call back in here
        if (size == 0)
            cursor = anchor = 0;
        else
        {
            cursor = std::min(cursor, size - 1);
            anchor = std::min(anchor, size - 1);
        }
        updateMetrics();
    }
    viewport()->update();
    if (on_status)
        on_status();
}

std::vector<uint8_t> HexView::readRange(uint32_t first, uint32_t count)
{
    std::vector<uint8_t> out;
    if (!live)
    {
        for (uint32_t i = 0; i < count && first + i < copy.size(); i++)
            out.push_back(copy[first + i]);
        return out;
    }
    onCore([&] {
        const S9xMemDomain *d = liveDomain();
        if (!d)
            return;
        const uint32_t n = d->size();
        out.reserve(std::min(count, n));
        for (uint32_t i = 0; i < count && first + i < n; i++)
            out.push_back(d->read(first + i));
    });
    return out;
}

void HexView::writeByte(uint32_t offset, uint8_t value)
{
    int now = -1;
    onCore([&] {
        const S9xMemDomain *d = liveDomain();
        if (d && d->write && offset < d->size())
        {
            d->write(offset, value);
            now = d->read(offset); // what it holds now (CG RAM drops bit 15)
        }
    });
    if (!live && now >= 0 && offset < copy.size())
        copy[offset] = (uint8_t)now;
    reload();
}

int HexView::visibleRows() const
{
    return std::max(1, (viewport()->height() - row_h) / row_h); // the header takes a row
}

int HexView::hexX() const
{
    return char_w / 2 + (addr_digits + 2) * char_w;
}

int HexView::textX() const
{
    return hexX() + columns * 3 * char_w + char_w;
}

void HexView::updateMetrics()
{
    const QFontMetrics metrics(font());
    char_w = std::max(1, metrics.horizontalAdvance(QLatin1Char('0')));
    ascent = metrics.ascent();
    row_h = metrics.height() + (dense ? 0 : 4);
    addr_digits = 4;
    for (uint32_t last = size ? size - 1 : 0; last >> (addr_digits * 4); )
        addr_digits++;
    updateScroll();
    viewport()->update();
}

void HexView::updateScroll()
{
    const uint64_t rows = ((uint64_t)size + columns - 1) / columns;
    const int visible = visibleRows();
    verticalScrollBar()->setPageStep(visible);
    verticalScrollBar()->setRange(0, (int)std::max<int64_t>(0, (int64_t)rows - visible));
    const int width = (show_chars ? textX() + columns * char_w : hexX() + columns * 3 * char_w) + char_w / 2;
    horizontalScrollBar()->setPageStep(viewport()->width());
    horizontalScrollBar()->setRange(0, std::max(0, width - viewport()->width()));
}

void HexView::ensureVisible(uint32_t offset)
{
    const int row = (int)(offset / columns);
    const int first = verticalScrollBar()->value();
    const int visible = visibleRows();
    if (row < first)
        verticalScrollBar()->setValue(row);
    else if (row >= first + visible)
        verticalScrollBar()->setValue(row - visible + 1);
}

void HexView::moveCursor(int64_t to, bool extend)
{
    if (!size)
        return;
    cursor = (uint32_t)std::clamp<int64_t>(to, 0, (int64_t)size - 1);
    if (!extend)
        anchor = cursor;
    pending = -1;
    message.clear();
    ensureVisible(cursor);
    reload();
}

void HexView::gotoOffset(uint32_t offset)
{
    if (!size)
        return;
    moveCursor(std::min(offset, size - 1), false);
    setFocus();
}

bool HexView::find(const std::vector<uint8_t> &needle, bool forward)
{
    if (needle.empty() || !size)
        return false;
    const std::vector<uint8_t> all = live ? readRange(0, size) : copy;
    const uint64_t n = all.size(), m = needle.size();
    if (m > n)
        return false;
    // From just past the cursor, round to it again.
    for (uint64_t step = 1; step <= n; step++)
    {
        const uint64_t at = forward ? (cursor + step) % n : (cursor + n - step) % n;
        if (at + m > n || all[at] != needle[0] || memcmp(&all[at], needle.data(), m))
            continue;
        anchor = (uint32_t)(at + m - 1);
        cursor = (uint32_t)at;
        pending = -1;
        message.clear();
        ensureVisible(anchor);
        ensureVisible(cursor);
        reload();
        return true;
    }
    return false;
}

void HexView::copySelection()
{
    const std::vector<uint8_t> bytes = readRange(selectionFirst(), selectionLast() - selectionFirst() + 1);
    QStringList parts;
    for (uint8_t b : bytes)
        parts << hex(b, 2);
    QApplication::clipboard()->setText(parts.join(QLatin1Char(' ')));
}

// At the values they hold now; a read-only domain can't be written back.
void HexView::freezeSelection(bool freeze)
{
    const uint32_t first = selectionFirst(), last = selectionLast();
    onCore([&] {
        const S9xMemDomain *d = liveDomain();
        if (!d || !d->write)
            return;
        const uint32_t n = d->size();
        for (uint32_t a = first; a <= last && a < n; a++)
        {
            if (freeze)
                S9xMemFreeze(system, domain, a, d->read(a));
            else
                S9xMemUnfreeze(system, domain, a);
        }
    });
    reload();
}

void HexView::unfreezeAll()
{
    onCore([] { S9xMemClearFreezes(); });
    reload();
}

QString HexView::statusText() const
{
    if (!size)
        return message;
    QString text = tr("Location: $%1").arg(hex(cursor, addr_digits));
    if (cursor_value >= 0)
        text += QStringLiteral("  ") + tr("Value: $%1 (%2)").arg(hex(cursor_value, 2)).arg(cursor_value);
    if (selectionLast() > selectionFirst())
        text += QStringLiteral("  ") + tr("Selection: %1 bytes").arg(selectionLast() - selectionFirst() + 1);
    if (!writable)
        text += QStringLiteral("  ") + tr("Read-only");
    if (!message.isEmpty())
        text += QStringLiteral("  ") + message;
    return text;
}

bool HexView::hitTest(const QPoint &position, uint32_t *offset, bool *text) const
{
    const int x = position.x() + horizontalScrollBar()->value();
    if (position.y() < row_h)
        return false;
    const uint64_t row = (uint64_t)verticalScrollBar()->value() + (position.y() - row_h) / row_h;
    int column = -1;
    if (x >= hexX() && x < hexX() + columns * 3 * char_w)
    {
        column = (x - hexX()) / (3 * char_w);
        *text = false;
    }
    else if (show_chars && x >= textX() && x < textX() + columns * char_w)
    {
        column = (x - textX()) / char_w;
        *text = true;
    }
    if (column < 0)
        return false;
    const uint64_t at = row * columns + column;
    if (at >= size)
        return false;
    *offset = (uint32_t)at;
    return true;
}

bool HexView::event(QEvent *event)
{
    // Tab moves between the hex and text sides instead of to the next control.
    if (event->type() == QEvent::KeyPress)
    {
        auto key = static_cast<QKeyEvent *>(event);
        if ((key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab) &&
            !(key->modifiers() & (Qt::ControlModifier | Qt::AltModifier)))
        {
            if (show_chars)
                text_side = !text_side;
            pending = -1;
            viewport()->update();
            return true;
        }
    }
    return QAbstractScrollArea::event(event);
}

bool HexView::viewportEvent(QEvent *event)
{
    if (event->type() == QEvent::ToolTip)
    {
        auto help = static_cast<QHelpEvent *>(event);
        uint32_t at;
        bool text;
        if (tooltips && hitTest(help->pos(), &at, &text) && at >= view_start &&
            at - view_start < view_bytes.size())
        {
            const uint8_t value = view_bytes[at - view_start];
            QString tip = tr("Address: $%1").arg(hex(at, addr_digits)) + QLatin1Char('\n') +
                          tr("Value: $%1 (%2)").arg(hex(value, 2)).arg(value);
            if (view_frozen[at - view_start])
                tip += QLatin1Char('\n') + tr("Frozen");
            QToolTip::showText(help->globalPos(), tip, viewport());
        }
        else
        {
            QToolTip::hideText();
            event->ignore();
        }
        return true;
    }
    return QAbstractScrollArea::viewportEvent(event);
}

void HexView::paintEvent(QPaintEvent *)
{
    QPainter painter(viewport());
    painter.fillRect(viewport()->rect(), palette().color(QPalette::Base));
    painter.setFont(font());
    painter.translate(-horizontalScrollBar()->value(), 0);

    const QColor text_colour = palette().color(QPalette::Text);
    const QColor dim = palette().color(QPalette::Disabled, QPalette::Text);
    QColor selection = palette().color(QPalette::Highlight);
    QColor other_side = selection;
    other_side.setAlpha(90);
    const int baseline = (row_h - QFontMetrics(font()).height()) / 2 + ascent;

    // The column offsets.
    painter.setPen(dim);
    for (int c = 0; c < columns; c++)
        painter.drawText(hexX() + c * 3 * char_w, baseline, hex(c & 0xff, 2));

    const uint32_t first = selectionFirst(), last = selectionLast();
    const int rows = visibleRows() + 1;
    const uint64_t first_row = verticalScrollBar()->value();
    for (int r = 0; r < rows; r++)
    {
        const uint64_t base = (first_row + r) * columns;
        if (base >= size)
            break;
        const int y = row_h * (r + 1);
        painter.setPen(dim);
        painter.drawText(char_w / 2, y + baseline, hex((uint32_t)base, addr_digits));

        for (int c = 0; c < columns; c++)
        {
            const uint64_t at = base + c;
            if (at >= size)
                break;
            const uint64_t i = at - view_start;
            const bool known = at >= view_start && i < view_bytes.size();
            const uint8_t value = known ? view_bytes[i] : 0;
            const QRect hex_cell(hexX() + c * 3 * char_w - char_w / 2, y, 3 * char_w, row_h);
            const QRect text_cell(textX() + c * char_w, y, char_w, row_h);

            if (known && view_frozen[i])
            {
                painter.fillRect(hex_cell, kFrozen);
                if (show_chars)
                    painter.fillRect(text_cell, kFrozen);
            }
            if (at >= first && at <= last)
            {
                painter.fillRect(hex_cell, text_side ? other_side : selection);
                if (show_chars)
                    painter.fillRect(text_cell, text_side ? selection : other_side);
            }
            const bool picked = at >= first && at <= last;
            QString digits = known ? hex(value, 2) : QStringLiteral("??");
            if (at == cursor && pending >= 0)
                digits = hex((uint32_t)pending, 1) + QLatin1Char('_');
            painter.setPen(picked && !text_side ? palette().color(QPalette::HighlightedText) : text_colour);
            painter.drawText(hexX() + c * 3 * char_w, y + baseline, digits);
            if (show_chars)
            {
                const QLatin1Char ch(known && value >= 0x20 && value < 0x7f ? (char)value : '.');
                painter.setPen(picked && text_side ? palette().color(QPalette::HighlightedText) : text_colour);
                painter.drawText(textX() + c * char_w, y + baseline, QString(ch));
            }
            if (at == cursor && hasFocus())
            {
                painter.setPen(text_colour);
                painter.drawRect((text_side ? text_cell : hex_cell).adjusted(0, 0, -1, -1));
            }
        }
    }
}

void HexView::resizeEvent(QResizeEvent *event)
{
    QAbstractScrollArea::resizeEvent(event);
    updateScroll();
    reload();
}

void HexView::scrollContentsBy(int, int)
{
    reload(); // new rows came into view
}

void HexView::keyPressEvent(QKeyEvent *event)
{
    const bool extend = event->modifiers().testFlag(Qt::ShiftModifier);
    const bool control = event->modifiers().testFlag(Qt::ControlModifier);
    const int64_t at = cursor;
    const int64_t page = (int64_t)visibleRows() * columns;
    if (event->matches(QKeySequence::Copy))
    {
        copySelection();
        return;
    }
    switch (event->key())
    {
    case Qt::Key_Left:
        moveCursor(at - 1, extend);
        return;
    case Qt::Key_Right:
        moveCursor(at + 1, extend);
        return;
    case Qt::Key_Up:
        moveCursor(at - columns, extend);
        return;
    case Qt::Key_Down:
        moveCursor(at + columns, extend);
        return;
    case Qt::Key_PageUp:
        moveCursor(at - page, extend);
        return;
    case Qt::Key_PageDown:
        moveCursor(at + page, extend);
        return;
    case Qt::Key_Home:
        moveCursor(control ? 0 : at - at % columns, extend);
        return;
    case Qt::Key_End:
        moveCursor(control ? (int64_t)size - 1 : at - at % columns + columns - 1, extend);
        return;
    case Qt::Key_Escape:
        pending = -1;
        viewport()->update();
        return;
    default:
        break;
    }

    const QString typed = event->text();
    if (typed.size() != 1 || control || !size)
    {
        QAbstractScrollArea::keyPressEvent(event);
        return;
    }
    if (!writable)
    {
        if (on_status)
            on_status(); // the status line already says Read-only
        return;
    }
    const QChar ch = typed.at(0);
    if (text_side)
    {
        if (ch.unicode() >= 0x20 && ch.unicode() < 0x7f)
        {
            anchor = cursor;
            writeByte(cursor, (uint8_t)ch.unicode());
            moveCursor(at + 1, false);
        }
        return;
    }
    bool ok = false;
    const int digit = QString(ch).toInt(&ok, 16);
    if (!ok)
        return;
    if (pending < 0)
    {
        pending = digit;
        anchor = cursor;
        viewport()->update();
        return;
    }
    const uint8_t value = (uint8_t)(pending << 4 | digit);
    pending = -1;
    writeByte(cursor, value);
    moveCursor(at + 1, false);
}

void HexView::mousePressEvent(QMouseEvent *event)
{
    uint32_t at;
    bool text;
    if (!hitTest(event->position().toPoint(), &at, &text))
        return;
    // A right click inside the selection keeps it for the menu.
    if (event->button() == Qt::RightButton && at >= selectionFirst() && at <= selectionLast())
        return;
    text_side = text;
    moveCursor(at, event->button() == Qt::LeftButton && event->modifiers().testFlag(Qt::ShiftModifier));
}

void HexView::mouseMoveEvent(QMouseEvent *event)
{
    uint32_t at;
    bool text;
    if ((event->buttons() & Qt::LeftButton) && hitTest(event->position().toPoint(), &at, &text))
        moveCursor(at, true);
}

void HexView::wheelEvent(QWheelEvent *event)
{
    const int steps = event->angleDelta().y() / 120;
    verticalScrollBar()->setValue(verticalScrollBar()->value() - steps * 3);
    event->accept();
}

void HexView::contextMenuEvent(QContextMenuEvent *event)
{
    QMenu menu;
    auto freeze = menu.addAction(tr("Freeze"));
    auto unfreeze = menu.addAction(tr("Unfreeze"));
    auto unfreeze_all = menu.addAction(tr("Unfreeze All"));
    menu.addSeparator();
    auto copy_action = menu.addAction(tr("Copy"));
    auto go_to = menu.addAction(tr("Go To..."));
    freeze->setEnabled(writable && size);
    unfreeze->setEnabled(writable && size);
    copy_action->setEnabled(size != 0);

    // The selected 1-4 bytes as a cheat (Cheat Editor) or a watch (on the game screen).
    const uint32_t first = selectionFirst(), last = selectionLast();
    const int bytes = size && last - first < 4 && last < size ? (int)(last - first + 1) : 0;
    uint32_t cheat_at = 0;
    bool can_cheat = false;
    int watch_flat = -1;
    if (bytes)
        onCore([&] {
            const S9xMemDomain *d = liveDomain();
            can_cheat = S9xMemCheatAddress(system, d, first, bytes, &cheat_at);
            watch_flat = S9xMemCheatFlat(system, d, first, bytes);
        });
#ifdef RETROACHIEVEMENTS_SUPPORT
    if (RA_IsHardcoreModeActive())
        can_cheat = false;
#endif
    menu.addSeparator();
    auto add_cheat = menu.addAction(tr("Add Cheat..."));
    auto add_watch = menu.addAction(tr("Add Watch"));
    add_cheat->setEnabled(can_cheat && on_add_cheat);
    add_watch->setEnabled(watch_flat >= 0 && on_add_watch);

    auto chosen = menu.exec(event->globalPos());
    if (chosen == freeze)
        freezeSelection(true);
    else if (chosen == unfreeze)
        freezeSelection(false);
    else if (chosen == unfreeze_all)
        unfreezeAll();
    else if (chosen == copy_action)
        copySelection();
    else if (chosen == go_to && on_goto)
        on_goto();
    else if (chosen == add_cheat)
    {
        const std::vector<uint8_t> held = readRange(first, bytes);
        uint32_t value = 0;
        for (size_t i = 0; i < held.size() && i < 4; i++)
            value |= (uint32_t)held[i] << (8 * i);
        on_add_cheat(cheat_at, bytes, value);
    }
    else if (chosen == add_watch && !on_add_watch(watch_flat, bytes))
        setMessage(tr("All 16 watches are in use. Clear Watches in Cheat Search frees them."));
}

/* ---- HexEditorWindow ----------------------------------------------------- */

HexEditorWindow::HexEditorWindow(EmuMainWindow *parent, EmuApplication *app_)
    : PPUViewerWindow(parent, app_, tr("Hex Editor"))
{
    auto config = app->config.get();
    auto outer = new QVBoxLayout(this);

    auto top_row = new QHBoxLayout;
    top_row->addWidget(new QLabel(tr("Memory:")));
    auto combo = new DomainCombo;
    combo->before_popup = [this] { fillDomains(); };
    domain_combo = combo;
    top_row->addWidget(domain_combo, 1);
    top_row->addWidget(new QLabel(tr("Go to:")));
    goto_edit = new QLineEdit;
    goto_edit->setMaximumWidth(100);
    connect(goto_edit, &QLineEdit::returnPressed, this, [this] { gotoAddress(); });
    top_row->addWidget(goto_edit);
    auto auto_update_check = new QCheckBox(tr("Auto update"));
    auto_update_check->setChecked(true);
    top_row->addWidget(auto_update_check);
    auto refresh_button = new QPushButton(tr("Refresh"));
    top_row->addWidget(refresh_button);
    outer->addLayout(top_row);

    auto find_row = new QHBoxLayout;
    find_row->addWidget(new QLabel(tr("Find:")));
    find_edit = new QLineEdit;
    connect(find_edit, &QLineEdit::returnPressed, this, [this] { find(true); });
    find_row->addWidget(find_edit, 1);
    find_mode = new QComboBox;
    find_mode->addItems({ tr("Hex"), tr("Text") });
    find_row->addWidget(find_mode);
    auto next_button = new QPushButton(tr("Find Next"));
    connect(next_button, &QPushButton::clicked, this, [this] { find(true); });
    find_row->addWidget(next_button);
    auto previous_button = new QPushButton(tr("Find Previous"));
    connect(previous_button, &QPushButton::clicked, this, [this] { find(false); });
    find_row->addWidget(previous_button);
    outer->addLayout(find_row);

    auto options_row = new QHBoxLayout;
    options_row->addWidget(new QLabel(tr("Columns:")));
    auto columns_combo = new QComboBox;
    for (int n : { 8, 16, 32 })
        columns_combo->addItem(QString::number(n), n);
    columns_combo->setCurrentIndex(std::max(0, columns_combo->findData(config->hex_editor_columns)));
    options_row->addWidget(columns_combo);
    auto chars_check = new QCheckBox(tr("Show characters"));
    chars_check->setChecked(config->hex_editor_show_characters);
    options_row->addWidget(chars_check);
    auto dense_check = new QCheckBox(tr("High-density text"));
    dense_check->setChecked(config->hex_editor_high_density);
    options_row->addWidget(dense_check);
    auto tooltips_check = new QCheckBox(tr("Show tooltips"));
    tooltips_check->setChecked(config->hex_editor_show_tooltips);
    options_row->addWidget(tooltips_check);
    options_row->addStretch();
    outer->addLayout(options_row);

    setControlTip(domain_combo, tr("Which memory to show: the running game's RAM, ROM, video memory and more."));
    setControlTip(goto_edit, tr("An address in hex; Enter jumps to it. Ctrl+G comes here."));
    setControlTip(auto_update_check, tr("Show the values as the game changes them. Off: they stay as they are until Refresh."));
    setControlTip(refresh_button, tr("Read the memory again now."));
    setControlTip(find_edit, tr("Bytes in hex (A9 00 8D) or text to find. Enter or F3 finds the next, Shift+F3 the previous. Ctrl+F comes here."));
    setControlTip(find_mode, tr("Find hex bytes or text."));
    setControlTip(next_button, tr("Find the next match."));
    setControlTip(previous_button, tr("Find the previous match."));
    setControlTip(columns_combo, tr("Bytes per row."));
    setControlTip(chars_check, tr("Show each row's bytes as characters too."));
    setControlTip(dense_check, tr("Tighter rows: more of them on screen."));
    setControlTip(tooltips_check, tr("Show the address and value of the byte under the mouse."));

    // Before the view: its setters below already report status.
    status = new QLabel;
    status->setTextInteractionFlags(Qt::TextSelectableByMouse);

    view = new HexView;
    view->run_on_core = [this](const std::function<void()> &f) { runOnCore(f); };
    view->on_add_cheat = [this](uint32_t address, int size, uint32_t value) {
        CheatSearchWindow::addCheatDialog(this, app, address, size, value);
    };
    view->on_add_watch = [this](int flat, int size) {
        return CheatSearchWindow::addWatchAt(app, flat, size, 3); // hex
    };
    view->on_status = [this] { showStatus(); };
    view->on_goto = [this] {
        goto_edit->setFocus();
        goto_edit->selectAll();
    };
    view->setColumns(columns_combo->currentData().toInt());
    view->setShowCharacters(config->hex_editor_show_characters);
    view->setHighDensity(config->hex_editor_high_density);
    view->setShowTooltips(config->hex_editor_show_tooltips);
    outer->addWidget(view, 1);
    outer->addWidget(status);

    connect(domain_combo, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0 || index >= (int)domain_refs.size())
            return;
        current = domain_refs[index];
        view->setDomain(current.system, current.domain);
    });
    connect(auto_update_check, &QCheckBox::toggled, this, [this](bool checked) {
        auto_update = checked;
        view->setLive(checked);
    });
    connect(refresh_button, &QPushButton::clicked, this, [this] { view->refresh(); });
    connect(columns_combo, &QComboBox::currentIndexChanged, this, [this, columns_combo] {
        app->config->hex_editor_columns = columns_combo->currentData().toInt();
        view->setColumns(app->config->hex_editor_columns);
    });
    connect(chars_check, &QCheckBox::toggled, this, [this](bool checked) {
        app->config->hex_editor_show_characters = checked;
        view->setShowCharacters(checked);
    });
    connect(dense_check, &QCheckBox::toggled, this, [this](bool checked) {
        app->config->hex_editor_high_density = checked;
        view->setHighDensity(checked);
    });
    connect(tooltips_check, &QCheckBox::toggled, this, [this](bool checked) {
        app->config->hex_editor_show_tooltips = checked;
        view->setShowTooltips(checked);
    });

    // Within this window (or its Tool Window tab) only.
    auto shortcut = [this](const QKeySequence &keys, const std::function<void()> &action) {
        auto s = new QShortcut(keys, this);
        s->setContext(Qt::WidgetWithChildrenShortcut);
        connect(s, &QShortcut::activated, this, action);
    };
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_F), [this] {
        find_edit->setFocus();
        find_edit->selectAll();
    });
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_G), [this] {
        goto_edit->setFocus();
        goto_edit->selectAll();
    });
    shortcut(QKeySequence(Qt::Key_F3), [this] { find(true); });
    shortcut(QKeySequence(Qt::SHIFT | Qt::Key_F3), [this] { find(false); });

    resize(640, 560);
    fillDomains();
}

void HexEditorWindow::refresh()
{
    view->refresh();
}

void HexEditorWindow::contentChanged()
{
    fillDomains();
    view->refresh();
}

// Every non-empty domain of each system running now, the current one kept.
void HexEditorWindow::fillDomains()
{
    std::vector<DomainRef> refs;
    runOnCore([&] {
        for (int s = 0; s < S9X_MEM_SYSTEMS; s++)
        {
            if (!S9xMemSystemActive(s))
                continue;
            int count = 0;
            const S9xMemDomain *domains = S9xMemDomains(s, &count);
            for (int i = 0; i < count; i++)
                if (domains[i].size())
                    refs.push_back({ s, i });
        }
    });

    const QSignalBlocker blocker(domain_combo);
    domain_combo->clear();
    domain_refs = refs;
    int keep = -1;
    for (size_t i = 0; i < refs.size(); i++)
    {
        int count = 0;
        const S9xMemDomain *domains = S9xMemDomains(refs[i].system, &count);
        domain_combo->addItem(QStringLiteral("%1 - %2")
                                  .arg(refs[i].system == S9X_MEM_GB ? QStringLiteral("GB") : QStringLiteral("SNES"),
                                       tr(domains[refs[i].domain].title)));
        if (refs[i].system == current.system && refs[i].domain == current.domain)
            keep = (int)i;
    }
    if (keep >= 0)
    {
        domain_combo->setCurrentIndex(keep);
        return;
    }
    current = refs.empty() ? DomainRef{ -1, -1 } : refs[0];
    domain_combo->setCurrentIndex(refs.empty() ? -1 : 0);
    view->setDomain(current.system, current.domain);
}

void HexEditorWindow::gotoAddress()
{
    QString text = goto_edit->text().trimmed();
    if (text.startsWith(QLatin1Char('$')))
        text.remove(0, 1);
    else if (text.startsWith(QStringLiteral("0x"), Qt::CaseInsensitive))
        text.remove(0, 2);
    bool ok = false;
    const uint32_t offset = text.toUInt(&ok, 16);
    if (ok)
        view->gotoOffset(offset);
}

void HexEditorWindow::find(bool forward)
{
    std::vector<uint8_t> needle;
    if (find_mode->currentIndex() == 0)
    {
        QString digits = find_edit->text();
        digits.remove(QLatin1Char(' '));
        bool ok = digits.size() % 2 == 0;
        for (int i = 0; ok && i < digits.size(); i += 2)
            needle.push_back((uint8_t)digits.mid(i, 2).toUInt(&ok, 16));
        if (!ok)
            needle.clear();
    }
    else
    {
        const QByteArray text = find_edit->text().toLatin1();
        needle.assign(text.begin(), text.end());
    }
    if (!view->find(needle, forward))
        view->setMessage(tr("Not found."));
}

void HexEditorWindow::showStatus()
{
    status->setText(view->statusText());
}
