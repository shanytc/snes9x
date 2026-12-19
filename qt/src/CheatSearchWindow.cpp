#include "CheatSearchWindow.hpp"
#include "CheatsDialog.hpp"
#include "EmuApplication.hpp"
#include "EmuMainWindow.hpp"
#include "ToolWindows.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QRadioButton>
#include <QValidator>
#include <QVBoxLayout>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>

#include "snes9x.h"
#include "memmap.h"
#include "cheats.h"
#include "fscompat.h"
#include "lua/lua_engine.h"

namespace {

#define CS_TEST_BIT(a, v) ((a)[(v) >> 5] & (1 << ((v) & 31)))

/* What win32 keeps in statics, so a reopened window comes back as it was. */
S9xCheatDataSize s_bytes = S9X_8_BITS;
int s_val_type = 1;      // 1 unsigned, 2 signed, 3 hexadecimal
int s_use_entered = 0;   // 0 previous value, 1 entered value, 2 entered address
S9xCheatComparisonType s_comp_type = S9X_LESS_THAN;
// A search ran since load/Reset; opening the window keeps the list then.
bool s_narrowed = false;
int s_sort_column = -1;
bool s_sort_ascending = true;
std::set<int> s_masked;
// The game the search state belongs to.
std::string s_game_key;
std::vector<QPointer<CheatSearchWindow>> s_windows;
// Prev. Value: what the last search compared against (RAM, SRAM, IRAM), as the base
// moves on to that search's values. Empty: the base itself.
std::vector<uint8_t> s_prev_shown[3];
// Curr. Value follows the game; off, it shows the values of the last search.
bool s_live_values = true;

// Emulation thread: the base the search just compared against, kept for Prev. Value.
void KeepPrev()
{
    s_prev_shown[0].assign(Cheat.CWRAM, Cheat.CWRAM + (Cheat.RAM ? Cheat.ram_size : 0));
    s_prev_shown[1].assign(Cheat.CSRAM, Cheat.CSRAM + (Cheat.SRAM ? Cheat.sram_size : 0));
    s_prev_shown[2].assign(Cheat.CIRAM, Cheat.CIRAM + (Cheat.IRAM ? Cheat.iram_size : 0));
}

void ClearPrev()
{
    for (auto &v : s_prev_shown)
        v.clear();
}

// win32's ScanAddress: "s"/"i" prefix for SRAM / I-RAM, an optional 0x, hex.
template <typename IntType>
int ScanAddress(const QString &text, IntType &value)
{
    const std::string s = text.toStdString();
    const char *str = s.c_str();
    unsigned int v = 0;
    int ret = 0;
    if (tolower((unsigned char)*str) == 's')
    {
        ret = sscanf(str + 1, "%x", &v);
        v += 0x7E0000 + 0x20000;
    }
    else if (tolower((unsigned char)*str) == 'i')
    {
        ret = sscanf(str + 1, "%x", &v);
        v += 0x7E0000 + 0x30000;
    }
    else
    {
        const int plus = (str[0] == '0' && tolower((unsigned char)str[1]) == 'x') ? 2 : 0;
        ret = sscanf(str + plus, "%x", &v);
    }
    value = (IntType)v;
    return ret;
}

bool TestRange(int val_type, S9xCheatDataSize bytes, uint32_t value)
{
    if (val_type != 2)
    {
        if (bytes == S9X_8_BITS)
            return value < 256;
        if (bytes == S9X_16_BITS)
            return value < 65536;
        if (bytes == S9X_24_BITS)
            return value < 16777216;
        return true; // if it reads in, it's a valid 32-bit unsigned
    }
    if (bytes == S9X_8_BITS)
        return (int32_t)value < 128 && (int32_t)value >= -128;
    if (bytes == S9X_16_BITS)
        return (int32_t)value < 32768 && (int32_t)value >= -32768;
    if (bytes == S9X_24_BITS)
        return (int32_t)value < 8388608 && (int32_t)value >= -8388608;
    return true;
}

QString FormatAddress(int addr, bool gb_mode)
{
    char buf[16];
    if (gb_mode)
        snprintf(buf, sizeof buf, "%04X", S9xCheatFlatToAddress(addr));
    else if (addr < 0x20000)
        snprintf(buf, sizeof buf, "%06X", addr + 0x7E0000);
    else if (addr < 0x30000)
        snprintf(buf, sizeof buf, "s%05X", addr - 0x20000);
    else
        snprintf(buf, sizeof buf, "i%05X", addr - 0x30000);
    return QString::fromLatin1(buf);
}

QString FormatValue(int q, int val_type, S9xCheatDataSize bytes)
{
    char buf[16];
    switch (val_type)
    {
    case 1:
        snprintf(buf, sizeof buf, "%u", (unsigned)q);
        break;
    case 3:
        switch (bytes)
        {
        default:
        case S9X_8_BITS:  snprintf(buf, sizeof buf, "%02X", q & 0xFF); break;
        case S9X_16_BITS: snprintf(buf, sizeof buf, "%04X", q & 0xFFFF); break;
        case S9X_24_BITS: snprintf(buf, sizeof buf, "%06X", q & 0xFFFFFF); break;
        case S9X_32_BITS: snprintf(buf, sizeof buf, "%08X", (unsigned)q); break;
        }
        break;
    case 2:
    default:
        switch (bytes)
        {
        default:
        case S9X_8_BITS:
            snprintf(buf, sizeof buf, "%d", (q - 128) < 0 ? (q & 0xFF) : q - 256);
            break;
        case S9X_16_BITS:
            snprintf(buf, sizeof buf, "%d", (q - 32768) < 0 ? (q & 0xFFFF) : q - 65536);
            break;
        case S9X_24_BITS:
            snprintf(buf, sizeof buf, "%d", (q - 0x800000) < 0 ? (q & 0xFFFFFF) : q - 0x1000000);
            break;
        case S9X_32_BITS:
            snprintf(buf, sizeof buf, "%d", q);
            break;
        }
        break;
    }
    return QString::fromLatin1(buf);
}

// The watch's name as win32 gives it.
void WatchName(char *out, size_t size, uint32_t address, int flat)
{
    if (Cheat.gb_mode)
        snprintf(out, size, "%04X", S9xCheatFlatToAddress(flat));
    else if (address < 0x7E0000 + 0x20000)
        snprintf(out, size, "%6X", address);
    else if (address < 0x7E0000 + 0x30000)
        snprintf(out, size, "s%05X", address - 0x7E0000 - 0x20000);
    else
        snprintf(out, size, "i%05X", address - 0x7E0000 - 0x30000);
}

std::string GameKey()
{
    return Memory.ROMFilename + ":" + std::to_string(Memory.ROMCRC32) + ":" +
           std::to_string((int)Cheat.gb_mode) + ":" + std::to_string(Cheat.ram_size);
}

/* win32 copies each watched address into CWatchRAM every frame; the on-screen
 * list draws from there. Here a timer does it on the emulation thread, for as
 * long as a watch is on, whether or not the window is still open. */
void CopyWatchedMemory()
{
    if (!watches[0].on)
        return;
    for (unsigned int i = 0; i < sizeof(watches) / sizeof(*watches); i++)
    {
        if (!watches[i].on)
            continue;
        const int address = (int)watches[i].address - 0x7E0000;
        if (address < 0 || address >= 0x32000)
            continue;
        const uint8_t *source = nullptr;
        if (address < 0x20000)
        {
            if (Cheat.RAM && address + watches[i].size <= (int)Cheat.ram_size)
                source = Cheat.RAM + address;
        }
        else if (address < 0x30000)
        {
            if (Cheat.SRAM && (address - 0x20000) + watches[i].size <= (int)Cheat.sram_size)
                source = Cheat.SRAM + address - 0x20000;
        }
        else
        {
            if (Cheat.IRAM && (address - 0x30000) + watches[i].size <= (int)Cheat.iram_size)
                source = Cheat.IRAM + address - 0x30000;
        }
        if (source)
            memcpy(Cheat.CWatchRAM + address, source, watches[i].size);
    }
}

// Emulation thread: a watch of `size` bytes at cheat-search address `flat`; false: no slot free.
bool PutWatch(int flat, int size, int format)
{
    const unsigned int max_watches = sizeof(watches) / sizeof(*watches);
    const uint32_t address = flat + 0x7E0000;
    unsigned int i;
    for (i = 0; i < max_watches; i++)
        if (!watches[i].on || watches[i].address == address)
            break;
    if (i >= max_watches)
        return false;
    watches[i].on = true;
    watches[i].size = size;
    watches[i].format = format;
    watches[i].address = address;
    watches[i].buf[0] = '\0';
    WatchName(watches[i].desc, sizeof watches[i].desc, address, flat);
    // win32 shows watches by default; here nothing else turns the list on.
    Settings.DisplayWatchedAddresses = TRUE;
    return true;
}

void StartWatchUpdates(EmuApplication *app)
{
    static QPointer<QTimer> timer;
    if (timer)
        return;
    timer = new QTimer(qApp);
    QObject::connect(timer, &QTimer::timeout, timer, [app] {
        bool any = false;
        for (auto &w : watches)
            any = any || w.on;
        if (!any)
            return;
        if (app->emu_thread)
            app->emu_thread->runOnThread([] { CopyWatchedMemory(); });
        else
            CopyWatchedMemory();
    });
    timer->start(1000 / 60);
}

/* Cheat Details: a cheat from one search result, with a value to hold. */
class CheatFromSearchDialog : public QDialog
{
  public:
    CheatFromSearchDialog(QWidget *parent, uint32_t address, uint32_t new_val, uint32_t saved_val,
                          int size, int format)
        : QDialog(parent), size(size), format(format)
    {
        setWindowTitle(tr("Cheat Details"));
        auto grid = new QGridLayout(this);
        address_edit = new QLineEdit;
        current_edit = new QLineEdit;
        previous_edit = new QLineEdit;
        new_edit = new QLineEdit;
        desc_edit = new QLineEdit;
        desc_edit->setMaxLength(21);
        address_edit->setMaxLength(6);
        const char *labels[] = { QT_TR_NOOP("Address"), QT_TR_NOOP("Current Value"), QT_TR_NOOP("Previous Value"),
                                 QT_TR_NOOP("New Value"), QT_TR_NOOP("Description") };
        QLineEdit *edits[] = { address_edit, current_edit, previous_edit, new_edit, desc_edit };
        for (int i = 0; i < 5; i++)
        {
            auto label = new QLabel(tr(labels[i]));
            label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            grid->addWidget(label, i, 0);
            grid->addWidget(edits[i], i, 1);
        }
        auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        grid->addWidget(buttons, 5, 0, 1, 2);
        connect(buttons, &QDialogButtonBox::accepted, this, &CheatFromSearchDialog::onOk);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

        char buf[24];
        snprintf(buf, sizeof buf, Cheat.gb_mode ? "%04X" : "%06X", address);
        address_edit->setText(QString::fromLatin1(buf));

        int limit = 0;
        switch (format)
        {
        default:
        case 1: // unsigned
            snprintf(buf, sizeof buf, "%u", new_val);
            current_edit->setText(buf);
            new_edit->setText(buf);
            snprintf(buf, sizeof buf, "%u", saved_val);
            previous_edit->setText(buf);
            limit = size == 1 ? 3 : size == 2 ? 5 : size == 3 ? 8 : 10;
            for (QLineEdit *e : { current_edit, previous_edit, new_edit })
                e->setValidator(new QRegularExpressionValidatorDigits(e));
            break;
        case 3: // hex
        {
            char formatstring[10];
            snprintf(formatstring, sizeof formatstring, "%%%02dX", size * 2);
            snprintf(buf, sizeof buf, formatstring, new_val);
            current_edit->setText(buf);
            new_edit->setText(buf);
            snprintf(buf, sizeof buf, formatstring, saved_val);
            previous_edit->setText(buf);
            limit = size * 2;
            break;
        }
        case 2: // signed
        {
            const int shift = 32 - size * 8;
            snprintf(buf, sizeof buf, "%d", (int32_t)(new_val << shift) >> shift);
            current_edit->setText(buf);
            new_edit->setText(buf);
            snprintf(buf, sizeof buf, "%d", (int32_t)(saved_val << shift) >> shift);
            previous_edit->setText(buf);
            limit = size == 1 ? 4 : size == 2 ? 6 : size == 3 ? 8 : 11;
            break;
        }
        }
        for (QLineEdit *e : { current_edit, previous_edit, new_edit })
            e->setMaxLength(limit);
    }

  private:
    // ES_NUMBER: digits only.
    class QRegularExpressionValidatorDigits : public QValidator
    {
      public:
        using QValidator::QValidator;
        State validate(QString &input, int &) const override
        {
            for (QChar c : input)
                if (!c.isDigit())
                    return Invalid;
            return Acceptable;
        }
    };

    int scanValue(const QString &text, uint32_t &value) const
    {
        const std::string s = text.toStdString();
        if (format == 2)
            return sscanf(s.c_str(), "%d", (int *)&value);
        if (format == 1)
            return sscanf(s.c_str(), "%u", &value);
        if (format == 3)
            return sscanf(s.c_str(), "%x", &value);
        return 0;
    }

    void onOk()
    {
        const S9xCheatDataSize tmp = size == 2 ? S9X_16_BITS : size == 3 ? S9X_24_BITS
                                   : size == 4 ? S9X_32_BITS : S9X_8_BITS;
        uint32_t address = 0;
        ScanAddress(address_edit->text().left(6), address);

        if (new_edit->text().isEmpty())
        {
            QMessageBox::warning(this, tr("Range Error"),
                                 tr("You have entered an out of range or invalid value for the new value"));
            return;
        }
        uint32_t new_val = 0;
        if (scanValue(new_edit->text(), new_val) != 1 || !TestRange(format, tmp, new_val))
        {
            QMessageBox::warning(this, tr("Range Error"),
                                 tr("You have entered an out of range or invalid value for the new value"));
            return;
        }
        if (!current_edit->text().isEmpty())
        {
            uint32_t current = 0;
            if (scanValue(current_edit->text(), current) != 1 || !TestRange(format, tmp, current))
            {
                QMessageBox::warning(this, tr("Range Error"),
                                     QStringLiteral("You have entered an out of range or invalid value for\n"
                                        "the current value. This value is used when a cheat is unapplied.\n"
                                        "(If left blank, no value is restored when the cheat is unapplied)"));
                return;
            }
        }

        name = desc_edit->text().left(21).toStdString();
        code.clear();
        char part[16];
        for (int byte_index = 0; byte_index < size; byte_index++)
        {
            if (byte_index > 0)
                code += '+';
            snprintf(part, sizeof part, "%x:%x", address + byte_index, (new_val >> (8 * byte_index)) & 0xFF);
            code += part;
        }
        accept();
    }

    int size, format;
    QLineEdit *address_edit, *current_edit, *previous_edit, *new_edit, *desc_edit;

  public:
    std::string name, code;
};

/* Masked Addresses: addresses the results leave out. */
class CheatMaskDialog : public QDialog
{
  public:
    explicit CheatMaskDialog(QWidget *parent) : QDialog(parent)
    {
        auto layout = new QVBoxLayout(this);
        list = new QListWidget;
        list->setSelectionMode(QAbstractItemView::ExtendedSelection);
        list->setContextMenuPolicy(Qt::CustomContextMenu);
        layout->addWidget(list, 1);
        auto row = new QHBoxLayout;
        address = new QLineEdit;
        connect(address, &QLineEdit::textEdited, this, [this](const QString &text) {
            if (text != text.toUpper())
            {
                const int at = address->cursorPosition();
                address->setText(text.toUpper());
                address->setCursorPosition(at);
            }
        });
        auto add = new QPushButton(tr("&Add"));
        auto clear = new QPushButton(tr("&Clear All"));
        row->addWidget(address, 1);
        row->addWidget(add);
        row->addWidget(clear);
        layout->addLayout(row);
        auto ok = new QPushButton(tr("&OK"));
        ok->setDefault(false);
        auto ok_row = new QHBoxLayout;
        ok_row->addStretch(1);
        ok_row->addWidget(ok);
        layout->addLayout(ok_row);

        connect(add, &QPushButton::clicked, this, &CheatMaskDialog::addAddress);
        connect(address, &QLineEdit::returnPressed, this, &CheatMaskDialog::addAddress);
        connect(clear, &QPushButton::clicked, this, [this] { s_masked.clear(); refresh(); });
        connect(ok, &QPushButton::clicked, this, &QDialog::accept);
        connect(list, &QListWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
            QMenu menu;
            auto remove = menu.addAction(tr("&Remove Selected"));
            remove->setEnabled(!list->selectedItems().isEmpty());
            auto clear_all = menu.addAction(tr("&Clear All"));
            QAction *picked = menu.exec(list->viewport()->mapToGlobal(pos));
            if (picked == remove)
                removeSelected();
            else if (picked == clear_all)
            {
                s_masked.clear();
                refresh();
            }
        });
        resize(320, 340);
        refresh();
    }

  private:
    void refresh()
    {
        list->clear();
        for (int a : s_masked)
        {
            auto item = new QListWidgetItem(FormatAddress(a, Cheat.gb_mode));
            item->setData(Qt::UserRole, a);
            list->addItem(item);
        }
        setWindowTitle(tr("Masked Addresses - %1").arg(QLocale().toString((int)s_masked.size())));
    }

    void addAddress()
    {
        uint32_t value = 0;
        if (!ScanAddress(address->text(), value))
            return;
        int internal;
        if (Cheat.gb_mode)
            internal = S9xCheatGBToFlat(value);
        else if (value >= 0x7E0000 && value < 0x7E0000 + 0x20000)
            internal = value - 0x7E0000;
        else if (value < 0x10000)
            internal = value + 0x20000;
        else
            internal = value + 0x30000;
        if (internal >= 0)
        {
            s_masked.insert(internal);
            refresh();
            address->clear();
        }
    }

    void removeSelected()
    {
        for (QListWidgetItem *item : list->selectedItems())
            s_masked.erase(item->data(Qt::UserRole).toInt());
        refresh();
    }

    QListWidget *list;
    QLineEdit *address;
};

} // namespace

/*--------------------------------------------------------------------------
  The model and view
--------------------------------------------------------------------------*/

CheatSearchModel::CheatSearchModel(CheatSearchWindow *window_)
    : QAbstractTableModel(window_), window(window_)
{
}

int CheatSearchModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : window->resultCount();
}

int CheatSearchModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : 3;
}

QVariant CheatSearchModel::data(const QModelIndex &index, int role) const
{
    if (role != Qt::DisplayRole || !index.isValid())
        return QVariant();
    const int addr = window->addressAt(index.row());
    if (addr < 0)
        return QVariant();
    switch (index.column())
    {
    case 0: return window->addressText(addr);
    case 1: return window->valueText(addr, true);
    case 2: return window->valueText(addr, false);
    }
    return QVariant();
}

QVariant CheatSearchModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
        return QVariant();
    switch (section)
    {
    case 0: return QObject::tr("Address");
    case 1: return QObject::tr("Curr. Value");
    case 2: return QObject::tr("Prev. Value");
    }
    return QVariant();
}

void CheatSearchModel::reset()
{
    beginResetModel();
    endResetModel();
}

void CheatSearchModel::valuesChanged()
{
    const int rows = window->resultCount();
    if (rows > 0)
        Q_EMIT dataChanged(index(0, 1), index(rows - 1, 2), { Qt::DisplayRole });
}

void CheatSearchView::keyboardSearch(const QString &search)
{
    // Keys typed in quick succession build up one address.
    static QElapsedTimer since;
    static QString typed;
    if (!since.isValid() || since.elapsed() > QApplication::keyboardInputInterval())
        typed.clear();
    since.start();
    typed += search;
    if (on_find)
        on_find(typed);
}

void CheatSearchView::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Delete && selectionModel() && selectionModel()->hasSelection() && on_delete)
    {
        on_delete();
        return;
    }
    QTableView::keyPressEvent(event);
}

/*--------------------------------------------------------------------------
  The window
--------------------------------------------------------------------------*/

CheatSearchWindow::CheatSearchWindow(EmuMainWindow *main_window_, EmuApplication *app_)
    // Unowned: ToolWindows gives it an owner when tools stay above the game.
    : QWidget(nullptr, Qt::Window), main_window(main_window_), app(app_)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Cheat Search"));
    s_windows.push_back(this);

    model = new CheatSearchModel(this);
    view = new CheatSearchView;
    view->setModel(model);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view->verticalHeader()->hide();
    view->verticalHeader()->setDefaultSectionSize(view->fontMetrics().height() + 4);
    view->horizontalHeader()->setSectionsClickable(true);
    view->horizontalHeader()->setHighlightSections(false);
    view->horizontalHeader()->setStretchLastSection(true);
    view->setColumnWidth(0, 100);
    view->setColumnWidth(1, 150);
    view->setWordWrap(false);
    view->setContextMenuPolicy(Qt::CustomContextMenu);
    view->setTabKeyNavigation(false); // Tab moves on to the next control, as in win32's dialog
    view->setMinimumSize(300, 220);
    view->on_find = [this](const QString &text) { findAddress(text); };
    view->on_delete = [this] { maskSelected(); clearSelection(); };

    auto search_button = new QPushButton(tr("&Search"));
    add_button = new QPushButton(tr("&Add Cheat"));
    add_button->setEnabled(false);
    auto reset_button = new QPushButton(tr("&Reset"));
    auto mask_button = new QPushButton(tr("&Mask..."));
    watch_button = new QPushButton(tr("&Watch"));
    watch_button->setEnabled(false);
    auto clear_watch_button = new QPushButton(tr("&Clear Watches"));
    auto load_watch_button = new QPushButton(tr("&Load Watches"));
    auto save_watch_button = new QPushButton(tr("Sa&ve Watches"));

    auto side = new QVBoxLayout;
    for (QPushButton *b : { search_button, add_button, reset_button, mask_button, watch_button,
                            clear_watch_button, load_watch_button, save_watch_button })
        side->addWidget(b);
    side->addStretch(1);

    auto top = new QHBoxLayout;
    top->addWidget(view, 1);
    top->addLayout(side);

    auto comparison_box = new QGroupBox(tr("Comparison Type"));
    auto comparison_layout = new QVBoxLayout(comparison_box);
    const char *comparison_names[6] = {
        QT_TR_NOOP("< (Less Than)"), QT_TR_NOOP("> (Greater Than)"),
        QT_TR_NOOP("<= (Less Than or Equal to)"), QT_TR_NOOP(">= (Greater than or Equal To)"),
        QT_TR_NOOP("= (Equal To)"), QT_TR_NOOP("!= (Not Equal To)"),
    };
    for (int i = 0; i < 6; i++)
    {
        comparison[i] = new QRadioButton(tr(comparison_names[i]));
        comparison_layout->addWidget(comparison[i]);
    }

    auto compare_box = new QGroupBox(tr("Compare To"));
    auto compare_layout = new QVBoxLayout(compare_box);
    const char *compare_names[3] = { QT_TR_NOOP("Previous Value"), QT_TR_NOOP("Entered Value"),
                                     QT_TR_NOOP("Entered Address") };
    for (int i = 0; i < 3; i++)
    {
        compare_to[i] = new QRadioButton(tr(compare_names[i]));
        compare_layout->addWidget(compare_to[i]);
    }

    auto type_box = new QGroupBox(tr("Data Type"));
    auto type_layout = new QVBoxLayout(type_box);
    const char *type_names[3] = { QT_TR_NOOP("Unsigned (>=0)"), QT_TR_NOOP("Signed (+/-)"),
                                  QT_TR_NOOP("Hexadecimal") };
    for (int i = 0; i < 3; i++)
    {
        data_type[i] = new QRadioButton(tr(type_names[i]));
        type_layout->addWidget(data_type[i]);
    }

    auto size_box = new QGroupBox(tr("Data Size"));
    auto size_layout = new QVBoxLayout(size_box);
    const char *size_names[4] = { QT_TR_NOOP("1 byte"), QT_TR_NOOP("2 bytes"), QT_TR_NOOP("3 bytes"),
                                  QT_TR_NOOP("4 bytes") };
    for (int i = 0; i < 4; i++)
    {
        data_size[i] = new QRadioButton(tr(size_names[i]));
        size_layout->addWidget(data_size[i]);
    }
    size_layout->addStretch(1);

    auto middle_column = new QVBoxLayout;
    middle_column->addWidget(compare_box);
    middle_column->addWidget(type_box);

    auto groups = new QHBoxLayout;
    groups->addWidget(comparison_box);
    groups->addLayout(middle_column);
    groups->addWidget(size_box);

    enter_label = new QLabel(tr("Enter a Value:"));
    enter_value = new QLineEdit;
    connect(enter_value, &QLineEdit::textEdited, this, [this](const QString &text) {
        if (text != text.toUpper()) // ES_UPPERCASE
        {
            const int at = enter_value->cursorPosition();
            enter_value->setText(text.toUpper());
            enter_value->setCursorPosition(at);
        }
    });
    auto ok_button = new QPushButton(tr("&OK"));
    auto cancel_button = new QPushButton(tr("&Cancel"));
    auto bottom = new QHBoxLayout;
    bottom->addWidget(enter_label);
    bottom->addWidget(enter_value, 1);
    bottom->addStretch(1);
    bottom->addWidget(ok_button);
    bottom->addWidget(cancel_button);

    auto live_check = new QCheckBox(tr("Update current values"));
    live_check->setChecked(s_live_values);
    connect(live_check, &QCheckBox::toggled, this, [this](bool on) {
        s_live_values = on;
        model->valuesChanged();
    });

    auto outer = new QVBoxLayout(this);
    outer->addLayout(top, 1);
    outer->addLayout(groups);
    outer->addWidget(live_check);
    outer->addLayout(bottom);

    setControlTip(view, tr("The addresses that still match the searches so far."));
    setControlTip(search_button, tr("Keep only the addresses whose value passes the comparison below."));
    setControlTip(add_button, tr("Make a cheat of the selected address, with a value you choose."));
    setControlTip(reset_button, tr("Start a new search: every address matches again."));
    setControlTip(mask_button, tr("Hide addresses you don't want from the results."));
    setControlTip(watch_button, tr("Show the selected address's value on the game screen as it plays."));
    setControlTip(clear_watch_button, tr("Take every watch off the game screen."));
    setControlTip(load_watch_button, tr("Load watches saved before."));
    setControlTip(save_watch_button, tr("Save the watches to a file."));
    setControlTip(compare_to[0], tr("Compare each value with what it was at the last search."));
    setControlTip(compare_to[1], tr("Compare each value with the value entered below."));
    setControlTip(compare_to[2], tr("Compare each value with the value at the address entered below."));
    setControlTip(enter_value, tr("The value (or address) to compare with."));
    setControlTip(data_size[0], tr("Values of one byte (0-255)."));
    setControlTip(data_size[1], tr("Values of two bytes."));
    setControlTip(data_size[2], tr("Values of three bytes."));
    setControlTip(data_size[3], tr("Values of four bytes."));
    setControlTip(data_type[0], tr("Read values as 0 and up."));
    setControlTip(data_type[1], tr("Read values as negative or positive."));
    setControlTip(live_check, tr("Keep Curr. Value up to date as the game runs. Off: it shows the values of the last search."));

    // As win32's dialog comes up: the last choices, Less Than and Previous Value at first.
    comparison[s_comp_type]->setChecked(true);
    compare_to[s_use_entered]->setChecked(true);
    data_type[s_val_type - 1]->setChecked(true);
    data_size[s_bytes]->setChecked(true);
    enter_value->setEnabled(s_use_entered != 0);
    enter_label->setEnabled(s_use_entered != 0);

    for (auto b : comparison)
        connect(b, &QRadioButton::toggled, this, [this](bool on) { if (on) readControls(); });
    for (auto b : compare_to)
        connect(b, &QRadioButton::toggled, this, [this](bool on) {
            if (!on)
                return;
            readControls();
            enter_value->setEnabled(s_use_entered != 0);
            enter_label->setEnabled(s_use_entered != 0);
        });
    for (auto b : data_type)
        connect(b, &QRadioButton::toggled, this, [this](bool on) {
            if (!on)
                return;
            readControls();
            model->valuesChanged();
        });
    for (auto b : data_size)
        connect(b, &QRadioButton::toggled, this, [this](bool on) {
            if (!on)
                return;
            readControls();
            buildIndex();
            if (s_sort_column >= 0)
                sortIndex();
            model->reset();
            updateSelectionButtons();
        });

    connect(search_button, &QPushButton::clicked, this, &CheatSearchWindow::search);
    connect(add_button, &QPushButton::clicked, this, &CheatSearchWindow::addCheat);
    connect(reset_button, &QPushButton::clicked, this, &CheatSearchWindow::resetSearch);
    connect(mask_button, &QPushButton::clicked, this, &CheatSearchWindow::showMaskDialog);
    connect(watch_button, &QPushButton::clicked, this, &CheatSearchWindow::addWatch);
    connect(clear_watch_button, &QPushButton::clicked, this, &CheatSearchWindow::clearWatches);
    connect(load_watch_button, &QPushButton::clicked, this, &CheatSearchWindow::loadWatches);
    connect(save_watch_button, &QPushButton::clicked, this, &CheatSearchWindow::saveWatches);
    connect(ok_button, &QPushButton::clicked, this, &CheatSearchWindow::acceptAndClose);
    connect(cancel_button, &QPushButton::clicked, this, &QWidget::close);
    connect(view, &QWidget::customContextMenuRequested, this, &CheatSearchWindow::showContextMenu);
    connect(view->horizontalHeader(), &QHeaderView::sectionClicked, this, &CheatSearchWindow::sortBy);
    connect(view->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            [this] { updateSelectionButtons(); });

    // Opened with no search yet: compare against RAM as it is now.
    checkGame();
    if (!s_narrowed)
    {
        onCore([] { S9xStartCheatSearch(&Cheat); });
        ClearPrev();
    }
    takeSnapshot();
    buildIndex();
    if (s_sort_column >= 0)
    {
        sortIndex();
        view->horizontalHeader()->setSortIndicatorShown(true);
        view->horizontalHeader()->setSortIndicator(s_sort_column,
                                                   s_sort_ascending ? Qt::AscendingOrder : Qt::DescendingOrder);
    }
    model->reset();
    updateTitle();

    // The values in view follow the game; a sorted list is sorted again.
    connect(&timer, &QTimer::timeout, this, [this] {
        if (!s_live_values || !isVisible() || window()->isMinimized() || !app->isCoreActive() ||
            S9xLuaDebugStoppedScript())
            return;
        checkGame();
        takeSnapshot();
        if (s_sort_column >= 0)
        {
            model->layoutAboutToChange();
            sortIndex();
            model->layoutDone();
        }
        model->valuesChanged();
    });
    timer.start(500);

    resize(560, 560);
}

CheatSearchWindow::~CheatSearchWindow()
{
    timer.stop();
    s_windows.erase(std::remove_if(s_windows.begin(), s_windows.end(),
                                   [this](const QPointer<CheatSearchWindow> &w) { return !w || w == this; }),
                    s_windows.end());
}

void CheatSearchWindow::closeEvent(QCloseEvent *event)
{
    // As win32 does when the window goes. Not from the destructor: at exit the
    // emulation thread may already be gone, and the core saves cheats on unload.
    if (app->isCoreActive())
        onCore([] { S9xSaveCheatFile(S9xGetFilename(".cht", CHEAT_DIR)); });
    QWidget::closeEvent(event);
}

void CheatSearchWindow::gameLoaded()
{
    s_narrowed = false;
    s_game_key.clear();
    ClearPrev();
}

void CheatSearchWindow::onCore(const std::function<void()> &function)
{
    if (app->emu_thread)
        app->emu_thread->runOnThread(function, true);
    else
        function();
}

// A new game since the search began: its search starts over.
void CheatSearchWindow::checkGame()
{
    std::string key;
    onCore([&key] { key = GameKey(); });
    if (key == s_game_key)
        return;
    const bool had_game = !s_game_key.empty();
    s_game_key = key;
    if (!had_game && !s_narrowed)
        return;
    s_narrowed = false;
    onCore([] { S9xStartCheatSearch(&Cheat); });
    ClearPrev();
    takeSnapshot();
    buildIndex();
    if (s_sort_column >= 0)
        sortIndex();
    model->reset();
    updateTitle();
    updateSelectionButtons();
}

void CheatSearchWindow::takeSnapshot()
{
    Snapshot &s = snap;
    onCore([&s] {
        s.gb_mode = Cheat.gb_mode;
        s.ram_size = Cheat.ram_size;
        s.sram_size = Cheat.sram_size;
        s.iram_size = Cheat.iram_size;
        s.have_ram = Cheat.RAM != nullptr;
        s.have_sram = Cheat.SRAM != nullptr;
        s.have_iram = Cheat.IRAM != nullptr;
        auto copy = [](std::vector<uint8_t> &to, const uint8_t *from, size_t size, size_t room) {
            to.assign(room, 0);
            if (from && size)
                memcpy(to.data(), from, std::min(size, room));
        };
        copy(s.ram, Cheat.RAM, Cheat.ram_size, std::max<size_t>(Cheat.ram_size, 4) + 4);
        copy(s.sram, Cheat.SRAM, Cheat.sram_size, std::max<size_t>(Cheat.sram_size, 4) + 4);
        copy(s.iram, Cheat.IRAM, Cheat.iram_size, std::max<size_t>(Cheat.iram_size, 4) + 4);
        copy(s.cram, Cheat.CWRAM, sizeof(Cheat.CWRAM), sizeof(Cheat.CWRAM) + 4);
        copy(s.csram, Cheat.CSRAM, sizeof(Cheat.CSRAM), sizeof(Cheat.CSRAM) + 4);
        copy(s.ciram, Cheat.CIRAM, sizeof(Cheat.CIRAM), sizeof(Cheat.CIRAM) + 4);
    });
}

bool CheatSearchWindow::addressLive(int addr) const
{
    const int byte_sz = s_bytes;
    if (addr < 0x20000)
        return snap.have_ram && addr + byte_sz < (int)snap.ram_size;
    if (addr < 0x30000)
        return snap.have_sram && (addr - 0x20000) + byte_sz < (int)snap.sram_size;
    return snap.have_iram && (addr - 0x30000) + byte_sz < (int)snap.iram_size;
}

// Curr. Value: the game's, or with live values off the last search's. Prev. Value: what
// the last search compared against, else (none kept there) the base.
int CheatSearchWindow::valueOf(int addr, bool current) const
{
    const bool live = current && s_live_values;
    if (live && !addressLive(addr))
        return 0;
    const int region = addr < 0x20000 ? 0 : addr < 0x30000 ? 1 : 2;
    const int offset = addr - (region == 0 ? 0 : region == 1 ? 0x20000 : 0x30000);
    const bool kept = !current && offset + (int)s_bytes < (int)s_prev_shown[region].size();
    const std::vector<uint8_t> &ram = live ? snap.ram : kept ? s_prev_shown[0] : snap.cram;
    const std::vector<uint8_t> &sram = live ? snap.sram : kept ? s_prev_shown[1] : snap.csram;
    const std::vector<uint8_t> &iram = live ? snap.iram : kept ? s_prev_shown[2] : snap.ciram;
    int q = 0;
    for (int r = 0; r <= (int)s_bytes; r++)
    {
        size_t at;
        const std::vector<uint8_t> *from;
        if (addr < 0x20000)
            from = &ram, at = addr + r;
        else if (addr < 0x30000)
            from = &sram, at = (addr - 0x20000) + r;
        else
            from = &iram, at = (addr - 0x30000) + r;
        if (at < from->size())
            q += (*from)[at] << (8 * r);
    }
    return q;
}

QString CheatSearchWindow::addressText(int addr) const
{
    return FormatAddress(addr, snap.gb_mode);
}

QString CheatSearchWindow::valueText(int addr, bool current) const
{
    return FormatValue(valueOf(addr, current), s_val_type, s_bytes);
}

void CheatSearchWindow::buildIndex()
{
    addrs.clear();
    const int byte_sub = s_bytes;
    auto scan = [this, byte_sub](int base, int size) {
        for (int a = base; a < base + size - byte_sub; a++)
            if (CS_TEST_BIT(Cheat.ALL_BITS, a) && s_masked.find(a) == s_masked.end())
                addrs.push_back(a);
    };
    scan(0x00000, (int)snap.ram_size);
    scan(0x20000, (int)snap.sram_size);
    if (snap.gb_mode)
        scan(0x30000, (int)snap.iram_size);
}

void CheatSearchWindow::sortIndex()
{
    const int column = s_sort_column;
    const bool ascending = s_sort_ascending;
    std::sort(addrs.begin(), addrs.end(), [this, column, ascending](int a, int b) {
        int va, vb;
        if (column == 0)
            va = a, vb = b;
        else
            va = valueOf(a, column == 1), vb = valueOf(b, column == 1);
        return ascending ? (va < vb) : (va > vb);
    });
}

void CheatSearchWindow::sortBy(int column)
{
    if (s_sort_column == column)
        s_sort_ascending = !s_sort_ascending;
    else
    {
        s_sort_column = column;
        s_sort_ascending = true;
    }
    sortIndex();
    view->horizontalHeader()->setSortIndicatorShown(true);
    view->horizontalHeader()->setSortIndicator(s_sort_column,
                                               s_sort_ascending ? Qt::AscendingOrder : Qt::DescendingOrder);
    model->reset();
    updateSelectionButtons();
}

void CheatSearchWindow::updateTitle()
{
    setWindowTitle(tr("Cheat Search - %1 Results").arg(QLocale().toString((int)addrs.size())));
}

void CheatSearchWindow::afterListChange()
{
    buildIndex();
    if (s_sort_column >= 0)
        sortIndex();
    model->reset();
    updateTitle();
    updateSelectionButtons();
}

void CheatSearchWindow::readControls()
{
    for (int i = 0; i < 6; i++)
        if (comparison[i]->isChecked())
            s_comp_type = (S9xCheatComparisonType)i;
    for (int i = 0; i < 3; i++)
        if (compare_to[i]->isChecked())
            s_use_entered = i;
    for (int i = 0; i < 3; i++)
        if (data_type[i]->isChecked())
            s_val_type = i + 1;
    for (int i = 0; i < 4; i++)
        if (data_size[i]->isChecked())
            s_bytes = (S9xCheatDataSize)i;
}

std::vector<int> CheatSearchWindow::selectedAddresses() const
{
    std::vector<int> out;
    QModelIndexList rows = view->selectionModel()->selectedRows();
    std::sort(rows.begin(), rows.end(), [](const QModelIndex &a, const QModelIndex &b) { return a.row() < b.row(); });
    for (const QModelIndex &i : rows)
        if (addressAt(i.row()) >= 0)
            out.push_back(addressAt(i.row()));
    return out;
}

void CheatSearchWindow::updateSelectionButtons()
{
    const int count = view->selectionModel() ? (int)view->selectionModel()->selectedRows().size() : 0;
    add_button->setEnabled(count > 0);
    watch_button->setEnabled(count > 0);
    add_button->setText(count > 1 ? tr("&Add Cheats") : tr("&Add Cheat"));
}

void CheatSearchWindow::clearSelection()
{
    view->clearSelection();
    view->selectionModel()->clearCurrentIndex();
    updateSelectionButtons();
}

void CheatSearchWindow::search()
{
    readControls();
    const S9xCheatComparisonType comp = s_comp_type;
    const S9xCheatDataSize bytes = s_bytes;
    const bool is_signed = s_val_type == 2;

    if (s_use_entered == 1 || s_use_entered == 2)
    {
        const QString text = enter_value->text().left(19);
        uint32_t value = 0;
        if (s_use_entered == 2)
        {
            ScanAddress(text, value);
            onCore([&value, comp, bytes] {
                if (Cheat.gb_mode)
                {
                    const int32_t flat = S9xCheatGBToFlat(value);
                    value = flat >= 0 ? (uint32_t)flat : 0xFFFFFFFF;
                }
                else
                    value -= 0x7E0000;
                S9xSearchForAddress(&Cheat, comp, bytes, value, FALSE);
            });
        }
        else
        {
            const std::string s = text.toStdString();
            int ret;
            if (s_val_type == 1)
                ret = sscanf(s.c_str(), "%ul", &value);
            else if (s_val_type == 2)
                ret = sscanf(s.c_str(), "%d", (int *)&value);
            else
                ret = sscanf(s.c_str(), "%x", &value);
            if (ret != 1 || !TestRange(s_val_type, bytes, value))
            {
                QMessageBox::warning(this, tr("SuperSnes9x Cheat Error"),
                                     tr("Please enter a valid value for a search!"));
                return;
            }
            onCore([value, comp, bytes, is_signed] {
                S9xSearchForValue(&Cheat, comp, bytes, value, is_signed, FALSE);
            });
        }
    }
    else
        onCore([comp, bytes, is_signed] { S9xSearchForChange(&Cheat, comp, bytes, is_signed, FALSE); });

    s_narrowed = true;
    // The next search compares against the values now; Prev. Value keeps showing
    // what this one compared against.
    onCore([] {
        KeepPrev();
        if (Cheat.RAM && Cheat.ram_size)
            memcpy(Cheat.CWRAM, Cheat.RAM, Cheat.ram_size);
        if (Cheat.SRAM && Cheat.sram_size)
            memcpy(Cheat.CSRAM, Cheat.SRAM, Cheat.sram_size);
        if (Cheat.IRAM && Cheat.iram_size)
            memcpy(Cheat.CIRAM, Cheat.IRAM, Cheat.iram_size);
    });
    takeSnapshot();
    afterListChange();
}

void CheatSearchWindow::resetSearch()
{
    onCore([] { S9xStartCheatSearch(&Cheat); });
    ClearPrev();
    s_narrowed = false;
    s_sort_column = -1;
    s_sort_ascending = true;
    view->horizontalHeader()->setSortIndicatorShown(false);
    takeSnapshot();
    afterListChange();
}

void CheatSearchWindow::refreshCheatEditors()
{
    for (QWidget *w : QApplication::allWidgets())
        if (auto editor = dynamic_cast<CheatsDialog *>(w))
            editor->refreshList();
}

void CheatSearchWindow::addCheat()
{
    const std::vector<int> selected = selectedAddresses();
    if (selected.empty())
        return;
    readControls();
    const int bytes = s_bytes;
    const int cheat_size = bytes + 1;

    if (selected.size() == 1)
    {
        // One address: Cheat Details for its value.
        const int addr = selected[0];
        uint32_t address = 0, new_val = 0, saved_val = 0;
        onCore([&] { address = S9xCheatFlatToAddress(addr); });
        new_val = addressLive(addr) ? (uint32_t)valueOf(addr, true) : 0;
        saved_val = (uint32_t)valueOf(addr, false);
        CheatFromSearchDialog dialog(this, address, new_val, saved_val, cheat_size, s_val_type);
        if (dialog.exec() != QDialog::Accepted)
            return;
        const std::string name = dialog.name, code = dialog.code;
        onCore([name, code] {
            const int index = S9xAddCheatGroup(name, code);
            if (index >= 0)
                S9xEnableCheatGroup(index);
        });
    }
    else
    {
        // Several: each added at once with the value it has now.
        std::vector<std::pair<int, int>> picks;
        for (int addr : selected)
            picks.push_back({ addr, addressLive(addr) ? valueOf(addr, true) : 0 });
        onCore([picks, cheat_size] {
            for (auto &p : picks)
            {
                const uint32_t address = S9xCheatFlatToAddress(p.first);
                std::string code_string;
                char code[16];
                for (int byte_index = 0; byte_index < cheat_size; byte_index++)
                {
                    if (byte_index > 0)
                        code_string += '+';
                    snprintf(code, sizeof code, "%x:%x", address + byte_index, (p.second >> (8 * byte_index)) & 0xFF);
                    code_string += code;
                }
                const int index = S9xAddCheatGroup("", code_string);
                if (index >= 0)
                    S9xEnableCheatGroup(index);
            }
        });
    }
    refreshCheatEditors();
}

void CheatSearchWindow::addWatch()
{
    const std::vector<int> selected = selectedAddresses();
    readControls();
    const int watch_size = s_bytes + 1;
    const int format = s_val_type;
    onCore([selected, watch_size, format] {
        for (int flat : selected)
            if (!PutWatch(flat, watch_size, format))
                break; // no more watch slots
    });
    StartWatchUpdates(app);
}

bool CheatSearchWindow::addWatchAt(EmuApplication *app, int flat, int size, int format)
{
    bool put = false;
    if (app->emu_thread)
        app->emu_thread->runOnThread([&] { put = PutWatch(flat, size, format); }, true);
    else
        put = PutWatch(flat, size, format);
    if (put)
        StartWatchUpdates(app);
    return put;
}

void CheatSearchWindow::addCheatDialog(QWidget *parent, EmuApplication *app, uint32_t address, int size,
                                       uint32_t value)
{
    CheatFromSearchDialog dialog(parent, address, value, value, size, 3); // hex
    if (dialog.exec() != QDialog::Accepted)
        return;
    const std::string name = dialog.name, code = dialog.code;
    auto add = [name, code] {
        const int index = S9xAddCheatGroup(name, code);
        if (index >= 0)
            S9xEnableCheatGroup(index);
    };
    if (app->emu_thread)
        app->emu_thread->runOnThread(add, true);
    else
        add();
    refreshCheatEditors();
}

void CheatSearchWindow::clearWatches()
{
    onCore([] {
        for (auto &w : watches)
            w.on = false;
    });
}

void CheatSearchWindow::loadWatches()
{
    const QString dir = QString::fromStdString(S9xGetDirectory(CHEAT_DIR));
    const QString filename = QFileDialog::getOpenFileName(this, tr("Load Watches"),
                                                          QDir(dir).filePath("watches.txt"),
                                                          QStringLiteral("Text file (*.txt);;All files (*)"));
    if (filename.isEmpty())
        return;
    const std::string path = filename.toStdString();
    onCore([path] {
        FILE *file = fopen(path.c_str(), "r");
        if (!file)
            return;
        unsigned int i;
        for (i = 0; i < sizeof(watches) / sizeof(*watches); i++)
            watches[i].on = false;
        for (i = 0; i < sizeof(watches) / sizeof(*watches); i++)
        {
            char name[32];
            name[0] = '?';
            name[1] = '\0';
            if (fscanf(file, " address = 0x%x, name = \"%31[^\"]\", size = %d, format = %d\n",
                       &watches[i].address, name, &watches[i].size, &watches[i].format) < 0)
            {
            }
            if (name[0] == '\0' || name[0] == '?')
            {
                if (Cheat.gb_mode)
                    snprintf(name, sizeof name, "%04X", S9xCheatFlatToAddress(watches[i].address - 0x7E0000));
                else if (watches[i].address < 0x7E0000 + 0x20000)
                    snprintf(name, sizeof name, "%06X", watches[i].address);
                else if (watches[i].address < 0x7E0000 + 0x30000)
                    snprintf(name, sizeof name, "s%05X", watches[i].address - 0x7E0000 - 0x20000);
                else
                    snprintf(name, sizeof name, "i%05X", watches[i].address - 0x7E0000 - 0x30000);
            }
            name[31] = '\0';
            if (!ferror(file))
            {
                watches[i].on = true;
                watches[i].buf[0] = '\0';
                strncpy(watches[i].desc, name, sizeof(watches[i].desc));
                watches[i].desc[sizeof(watches[i].desc) - 1] = '\0';
            }
            if (ferror(file) || feof(file))
                break;
        }
        fclose(file);
        Settings.DisplayWatchedAddresses = TRUE;
    });
    StartWatchUpdates(app);
}

void CheatSearchWindow::saveWatches()
{
    const QString dir = QString::fromStdString(S9xGetDirectory(CHEAT_DIR));
    const QString filename = QFileDialog::getSaveFileName(this, tr("Save Watches"),
                                                          QDir(dir).filePath("watches.txt"),
                                                          QStringLiteral("Text file (*.txt);;All files (*)"));
    if (filename.isEmpty())
        return;
    const std::string path = filename.toStdString();
    onCore([path] {
        FILE *file = fopen(path.c_str(), "w");
        if (!file)
            return;
        for (unsigned int i = 0; i < sizeof(watches) / sizeof(*watches); i++)
            if (watches[i].on)
                fprintf(file, "address = 0x%x, name = \"?\", size = %d, format = %d\n",
                        watches[i].address, watches[i].size, watches[i].format);
        fclose(file);
    });
}

void CheatSearchWindow::copyAddress()
{
    const std::vector<int> selected = selectedAddresses();
    if (selected.size() != 1)
        return;
    QGuiApplication::clipboard()->setText(addressText(selected[0]));
}

void CheatSearchWindow::maskSelected()
{
    for (int addr : selectedAddresses())
        s_masked.insert(addr);
    afterListChange();
}

void CheatSearchWindow::showMaskDialog()
{
    CheatMaskDialog dialog(this);
    dialog.exec();
    afterListChange();
}

void CheatSearchWindow::acceptAndClose()
{
    // OK keeps what the values are now as the next search's previous values.
    onCore([] {
        if (Cheat.RAM && Cheat.ram_size)
            memcpy(Cheat.CWRAM, Cheat.RAM, Cheat.ram_size);
        if (Cheat.SRAM && Cheat.sram_size)
            memcpy(Cheat.CSRAM, Cheat.SRAM, Cheat.sram_size);
        if (Cheat.IRAM && Cheat.iram_size)
            memcpy(Cheat.CIRAM, Cheat.IRAM, Cheat.iram_size);
    });
    ClearPrev();
    close();
}

void CheatSearchWindow::showContextMenu(const QPoint &pos)
{
    const int count = (int)view->selectionModel()->selectedRows().size();
    QMenu menu;
    auto search_action = menu.addAction(tr("&Search"));
    auto reset_action = menu.addAction(tr("&Reset"));
    menu.addSeparator();
    auto add_action = menu.addAction(count > 1 ? tr("Add C&heats") : tr("Add C&heat"));
    add_action->setEnabled(count > 0);
    auto watch_action = menu.addAction(tr("Add to &Watch"));
    watch_action->setEnabled(count > 0);
    menu.addSeparator();
    auto copy_action = menu.addAction(tr("&Copy Address"));
    copy_action->setEnabled(count == 1);
    auto remove_action = menu.addAction(tr("Re&move Selected"));
    remove_action->setEnabled(count > 0);

    QAction *picked = menu.exec(view->viewport()->mapToGlobal(pos));
    if (picked == search_action)
        search();
    else if (picked == reset_action)
        resetSearch();
    else if (picked == add_action)
        addCheat();
    else if (picked == watch_action)
        addWatch();
    else if (picked == copy_action)
        copyAddress();
    else if (picked == remove_action)
        maskSelected();
    // win32 drops the selection after the menu, whatever was picked.
    clearSelection();
}

// Typing an address in the list goes to it: the address itself, or else the
// first one above it.
void CheatSearchWindow::findAddress(const QString &text)
{
    QString search = text;
    while (search.size() > 1 && search[0] == '0')
        search.remove(0, 1);
    int target = 0;
    ScanAddress(search, target);
    if (snap.gb_mode)
    {
        int32_t flat = 0;
        onCore([&flat, target] { flat = S9xCheatGBToFlat(target); });
        if (flat >= 0)
            target = flat;
    }

    const int start = view->currentIndex().isValid() ? view->currentIndex().row() : 0;
    const int count = (int)addrs.size();
    int found = -1;
    for (int n = 0; n < count; n++)
    {
        const int pos = (start + n) % count;
        if (addrs[pos] == target)
        {
            found = pos;
            break;
        }
        if (addrs[pos] > target && found == -1)
            found = pos;
    }
    if (found < 0)
        return;
    const QModelIndex index = model->index(found, 0);
    view->selectionModel()->setCurrentIndex(index, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    view->scrollTo(index);
}

bool CheatSearchWindow::event(QEvent *event)
{
    /* For "pause emulation when unfocused" this window is part of the main
     * window, as the viewers are. */
    switch (event->type())
    {
    case QEvent::WindowActivate:
        main_window->handleFocusChange(true);
        model->valuesChanged();
        break;
    case QEvent::WindowDeactivate:
        if (isVisible() && QApplication::activeWindow() != (QWidget *)main_window)
            main_window->handleFocusChange(false);
        break;
    default:
        break;
    }
    return QWidget::event(event);
}

void CheatSearchWindow::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (app->isCoreActive())
    {
        checkGame();
        takeSnapshot();
        model->valuesChanged();
    }
}
