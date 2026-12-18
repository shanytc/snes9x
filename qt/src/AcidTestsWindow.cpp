/* Tools > Tests > Acid Tests / Gambatte Tests: win32's Acid Tests window
 * (win32/AcidTestsDlg.cpp) on the shared runner in sgb/acid.h.
 *
 * The tests are independent ROMs, so the runner keeps one emulator core busy
 * per worker thread; the Threads box picks how many. The run itself goes on a
 * thread of its own so the game keeps running, and every runner callback is
 * carried to this window's thread, where the list lives. Rows show RUN while a
 * worker holds them.
 *
 * The filter bar narrows the list the way the shootout's --test/--model flags
 * do, plus a by-result filter for re-running failures; Run covers whatever is
 * shown, and Export writes that same set as .txt/.json/.html.
 *
 * Diffing every test against every baseline is thousands of files, so that
 * runs on a thread too, behind the progress bar: the window is up and usable
 * first, and the baseline columns arrive when they are ready. */

#include "AcidTestsWindow.hpp"
#include "EmuApplication.hpp"
#include "EmuMainWindow.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QShortcut>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "snes9x.h"
#include "memmap.h"
#include "biosmanager.h"
#include "sgb/acid.h"
#include "sgb/acid_report.h"
#include "sgb/acid_baseline.h"

namespace {

// Filter menu entries for the two fixed lists.
const char *kModelNames[]  = { "DMG", "CGB", "SGB", "SGB2" };
const char *kStatusNames[] = { "PASS", "FAIL", "INFO", "ERROR" };
// Slots 0-3 line up with Status; the rest are the runner's own states.
const char *kShowNames[]   = { "Passed", "Failed", "Informational",
                               "Errors", "Not run",
                               "Differs from baseline", "Missing from baseline" };
constexpr int kShowCount   = 7;
constexpr int kShowPending = 4;
constexpr int kShowDiffers = 5;
constexpr int kShowMissing = 6;

// Fixed list columns; one per baseline follows, then Detail last.
enum { kColNum, kColTest, kColModel, kColResult, kColBaseline };

constexpr int kPending = -1;
constexpr int kRunning = -2;

QString U8(const std::string &s)
{
    return QString::fromStdString(s);
}

std::string BaseName(const std::string &path)
{
    const size_t cut = path.find_last_of("\\/");
    return cut == std::string::npos ? path : path.substr(cut + 1);
}

// A BIOS Manager slot's path when the loader could use it, else empty.
std::string UsableBiosPath(int slot)
{
    return S9xBiosPathUsable(slot) ? S9xResolveBiosPath(slot) : std::string();
}

// A suite's folder: tests/<name> next to the program, or one or two levels up
// (a build tree). Acid also answers at its old place, <program>/acid.
std::string FindSuiteDir(const char *name)
{
    const QString dir = QCoreApplication::applicationDirPath();
    if (dir.isEmpty())
        return std::string();
    const QString n = QString::fromLatin1(name);
    QStringList cands = { "/tests/" + n, "/../tests/" + n, "/../../tests/" + n };
    if (n == "acid")
        cands << "/acid" << "/../acid" << "/../../acid";
    for (const QString &cand : cands)
    {
        const QString p = QDir::cleanPath(dir + cand);
        if (QFileInfo::exists(p + "/manifest.txt"))
            return QDir::toNativeSeparators(p).toStdString();
    }
    return std::string();
}

std::string ResolveAcidDir()
{
    const std::string found = FindSuiteDir("acid");
    return found.empty() ? std::string("acid") : found;
}

// A complete pack: manifest, ROMs under tests/, references under baseline/default/.
// Half an unpack leaves the menu entry off.
bool SuitePackAvailable(const std::string &dir)
{
    if (dir.empty())
        return false;
    const std::string need[] = {
        dir + "/" + AcidTests::kRomDir,
        AcidTests::BaselinePath(dir, AcidTests::kDefaultBaseline)
    };
    for (const std::string &p : need)
        if (!QFileInfo(U8(p)).isDir())
            return false;
    return true;
}

bool AnyOn(const std::vector<char> &v)
{
    return std::find(v.begin(), v.end(), 1) != v.end();
}

// One scan's output. Built on the worker, adopted by the window's thread.
struct ScanResult
{
    std::vector<AcidTests::Baseline>           baselines;
    std::vector<std::vector<AcidTests::Match>> match;
    std::vector<std::vector<int>>              diff_px;
};

// One frame the pane can show: ours, or a baseline that has one. -1 is ours,
// so the source survives a change of row.
struct ShotSource
{
    int         id;      // -1 = ours, else index into baselines
    std::string label;
};

class AcidTestsWindow;

/* The preview: one frame at a time, named above it, with < and > stepping
 * between them. Flipping beats stacking for this: the frames land on the same
 * pixels, so a difference blinks out at you. Clicking steps on. */
class ShotView : public QWidget
{
  public:
    explicit ShotView(AcidTestsWindow *owner) : owner(owner)
    {
        setMinimumSize(AcidTests::kShotWidth + 4, AcidTests::kShotHeight + 40);
    }

  protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;

  private:
    AcidTestsWindow *owner;
};

class AcidTestsWindow : public QWidget
{
  public:
    AcidTestsWindow(EmuMainWindow *main_window, EmuApplication *app, bool gambatte);
    ~AcidTestsWindow() override;

    void paintShot(QPainter &p, const QRect &rc);
    void stepShot(int delta);

  protected:
    bool event(QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

  private:
    // State, as win32's AcidDlgState.
    std::vector<AcidTests::Test> tests;
    std::vector<int> status;   // kPending / kRunning, else (int)AcidTests::Status
    std::vector<AcidTests::Result> results;
    std::string acid_dir;

    std::vector<AcidTests::Baseline>           baselines;
    std::vector<std::vector<AcidTests::Match>> match;
    std::vector<std::vector<int>>              diff_px;
    int col_detail = kColBaseline;

    std::string              search;
    std::vector<std::string> suites;
    std::vector<char>        suite_on;
    std::vector<char>        model_on;
    std::vector<char>        show_on;

    std::vector<int> rows;     // list row -> test index
    std::vector<int> row_of;   // test index -> list row, -1 when hidden
    std::vector<int> run_map;  // index handed to the callbacks -> test index

    bool running = false;
    bool cancelled = false;
    bool close_when_done = false;
    std::atomic<bool> paused{false};

    std::thread       scan_thread;
    std::atomic<bool> scan_abort{false};
    bool        scanning = false;
    bool        scan_announce = false;
    std::string scan_status;

    int  threads = 1;
    int  in_flight = 0;
    int  shown = -1;
    int  shot_src = -1;
    QElapsedTimer started;
    double last_secs = 0.0;

    std::vector<uint8_t> dmg_boot, cgb_boot;
    std::string sgb1_bios, sgb2_bios, sgb1_boot, sgb2_boot;
    std::string boot_desc;
    bool        boot_on = false;
    bool        nrx_on = false;
    int         cgb_rev = 0;
    int         dmg_rev = 0;
    bool        gambatte = false;

    std::thread       run_thread;
    std::vector<AcidTests::Test> run_tests;
    std::atomic<bool> run_live{false};
    std::atomic<bool> dying{false};

    EmuMainWindow *main_window;
    EmuApplication *app;

    // Widgets.
    QLabel *status_label;
    QProgressBar *progress;
    QLineEdit *search_edit;
    QPushButton *suites_button, *models_button, *show_button, *clear_button, *revision_button;
    QTreeWidget *list;
    ShotView *shot;
    QPushButton *prev_button, *next_button;
    QPlainTextEdit *caption;
    QPushButton *run_button, *pause_button, *export_button, *savebase_button, *rescan_button, *diag_button;
    QComboBox *threads_combo;
    QCheckBox *bootroms_check;
    QLabel *nrx_label;

    void setStatus(const QString &text) { status_label->setText(text); }
    bool hasResult(int test) const { return status[test] >= 0; }
    bool haveBaseline() const { return !baselines.empty(); }
    bool hasBootSet() const
    {
        return !dmg_boot.empty() || !cgb_boot.empty() || !sgb1_bios.empty() || !sgb2_bios.empty();
    }

    void showNrxState();
    void updateRevisionButton();
    bool canExport() const;
    void updateExportButton();
    void recomputeMatch(int test);
    bool matchIsAny(int test, AcidTests::Match want) const;
    QString baselineText(int test, size_t b) const;
    void setBaselineCells(int row, int test, bool clear);
    void setRowColor(int row, int test);
    AcidTests::Filter coreFilter() const;
    std::string filterDescription() const;
    bool showStatus(int test) const;
    void rebuildColumns();
    void populateList();
    void updateFilterButtons();
    void applyFilter();
    void checkMenu(QPushButton *button, const std::vector<std::string> &items, std::vector<char> &on,
                   const QString &all_text);

    std::vector<size_t> baselinesWithFrame(int test) const;
    std::vector<ShotSource> shotSources(int test) const;
    bool loadShotFrame(int test, const ShotSource &src, std::vector<uint8_t> &out) const;
    void updateShotCaption();
    void selectShot(int test);
    void updateShotNav();

    bool callUi(std::function<bool()> function);
    int testOf(int run_index) const;
    bool onProgress(int done, int test_count);
    void onStart(int run_index);
    void onRunning(int run_index, int frames_done, int frames_total);
    void onResult(int run_index, const AcidTests::Result &result);

    std::vector<AcidTests::ReportRow> reportRows();
    AcidTests::ReportInfo makeReportInfo();
    void exportResults();
    void saveBaseline();

    void startScan(bool announce);
    void stopScan();
    void scanDone(const std::shared_ptr<ScanResult> &res);

    void showDiagnosis();
    void enableFilterBar(bool on);
    void runSuite();
    void finishRun(const AcidTests::Summary &sum);
    void abandonRun();
    void pickRevision();
    void clearFilter();
};

/*--------------------------------------------------------------------------
  Building the window
--------------------------------------------------------------------------*/

AcidTestsWindow::AcidTestsWindow(EmuMainWindow *main_window_, EmuApplication *app_, bool gambatte_)
    : QWidget(main_window_, Qt::Window), gambatte(gambatte_), main_window(main_window_), app(app_)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(gambatte ? tr("Gambatte Tests - CPU CGB C / DMG-CPU-08")
                            : tr("Acid Tests - Test SGB/GB/GBC Cores"));

    status_label = new QLabel(tr("Ready."));
    progress = new QProgressBar;
    progress->setTextVisible(false);
    progress->setMaximumHeight(14);
    progress->setRange(0, 1);
    progress->setValue(0);

    auto find_label = new QLabel(tr("&Find:"));
    search_edit = new QLineEdit;
    find_label->setBuddy(search_edit);
    suites_button = new QPushButton(tr("&Suites: all"));
    models_button = new QPushButton(tr("&Models: all"));
    show_button = new QPushButton(tr("Sho&w: all"));
    clear_button = new QPushButton(tr("&Clear"));
    revision_button = new QPushButton(tr("Re&vision: E"));
    auto filter_row = new QHBoxLayout;
    filter_row->addWidget(find_label);
    filter_row->addWidget(search_edit, 2);
    filter_row->addWidget(suites_button, 2);
    filter_row->addWidget(models_button, 2);
    filter_row->addWidget(show_button, 2);
    filter_row->addWidget(clear_button);
    filter_row->addWidget(revision_button);

    list = new QTreeWidget;
    list->setRootIsDecorated(false);
    list->setUniformRowHeights(true);
    list->setSelectionMode(QAbstractItemView::SingleSelection);
    list->setAllColumnsShowFocus(true);
    list->setSortingEnabled(false);
    list->header()->setSectionsClickable(false);
    list->header()->setStretchLastSection(true);

    shot = new ShotView(this);
    prev_button = new QPushButton("<");
    next_button = new QPushButton(">");
    prev_button->setMaximumWidth(36);
    next_button->setMaximumWidth(36);
    caption = new QPlainTextEdit;
    caption->setReadOnly(true);
    caption->setFrameShape(QFrame::NoFrame);
    caption->setFocusPolicy(Qt::NoFocus);
    caption->setMaximumHeight(80);
    auto nav = new QHBoxLayout;
    nav->addWidget(prev_button);
    nav->addStretch(1);
    nav->addWidget(next_button);
    auto preview = new QVBoxLayout;
    preview->addWidget(shot, 1);
    preview->addLayout(nav);
    preview->addWidget(caption);
    auto preview_widget = new QWidget;
    preview_widget->setLayout(preview);
    preview->setContentsMargins(0, 0, 0, 0);
    preview_widget->setFixedWidth(300);

    auto middle = new QHBoxLayout;
    middle->addWidget(list, 1);
    middle->addWidget(preview_widget);

    run_button = new QPushButton(tr("&Run All"));
    pause_button = new QPushButton(tr("&Pause"));
    auto threads_label = new QLabel(tr("&Threads:"));
    threads_combo = new QComboBox;
    threads_label->setBuddy(threads_combo);
    export_button = new QPushButton(tr("&Export..."));
    savebase_button = new QPushButton(tr("Save &Baseline..."));
    rescan_button = new QPushButton(tr("Re&scan"));
    diag_button = new QPushButton(tr("&Diagnosis"));
    bootroms_check = new QCheckBox(tr("Boot &ROMs"));
    nrx_label = new QLabel;
    auto close_button = new QPushButton(tr("Close"));
    auto bottom = new QHBoxLayout;
    bottom->addWidget(run_button);
    bottom->addWidget(pause_button);
    bottom->addWidget(threads_label);
    bottom->addWidget(threads_combo);
    bottom->addWidget(export_button);
    bottom->addWidget(savebase_button);
    bottom->addWidget(rescan_button);
    bottom->addWidget(diag_button);
    bottom->addWidget(bootroms_check);
    bottom->addWidget(nrx_label, 1);
    bottom->addWidget(close_button);

    auto outer = new QVBoxLayout(this);
    outer->addWidget(status_label);
    outer->addWidget(progress);
    outer->addLayout(filter_row);
    outer->addLayout(middle, 1);
    outer->addLayout(bottom);

    pause_button->setEnabled(false);

    // One core per hardware thread by default: the ROMs are independent.
    const int cores = AcidTests::DefaultThreadCount();
    for (int i = 1; i <= cores; ++i)
        threads_combo->addItem(QString::number(i));
    threads_combo->setCurrentIndex(cores - 1);
    threads = cores;

    // Boot the way File > Load Game does: through the BIOS Manager's boot
    // ROMs. Off, and greyed, when it has none to stage.
    {
        std::string dmg_path, cgb_path;
        auto read = [&] {
            S9xGetGBBootROM(false, dmg_boot, &dmg_path);
            S9xGetGBBootROM(true, cgb_boot, &cgb_path);
            sgb1_bios = UsableBiosPath(S9X_BIOS_SGB1);
            sgb2_bios = UsableBiosPath(S9X_BIOS_SGB2);
            sgb1_boot = UsableBiosPath(S9X_BIOS_SGB1_BOOT);
            sgb2_boot = UsableBiosPath(S9X_BIOS_SGB2_BOOT);
        };
        if (app->emu_thread)
            app->emu_thread->runOnThread(read, true);
        else
            read();
        auto add = [&](const char *what, const std::string &path) {
            if (!path.empty())
                boot_desc += (boot_desc.empty() ? "" : ", ") + std::string(what) + " " + BaseName(path);
        };
        add("DMG", dmg_path);
        add("CGB", cgb_path);
        add("SGB", sgb1_bios);
        add("SGB2", sgb2_bios);
        const bool any = hasBootSet() && !gambatte;
        bootroms_check->setChecked(any);
        bootroms_check->setEnabled(any);
    }
    if (gambatte)
    {
        // Gambatte's references come from a CPU CGB C and a DMG-CPU-08, run
        // without a boot ROM: none of that is the user's to change.
        cgb_rev = dmg_rev = 1;
        updateRevisionButton();
        revision_button->setEnabled(false);
    }
    showNrxState();

    acid_dir = gambatte ? FindSuiteDir("gambatte") : ResolveAcidDir();
    std::string err;
    const bool loaded = AcidTests::LoadManifest(acid_dir.c_str(), tests, err);
    status.assign(tests.size(), kPending);
    results.assign(tests.size(), AcidTests::Result());
    match.assign(tests.size(), std::vector<AcidTests::Match>());
    diff_px.assign(tests.size(), std::vector<int>());
    suites = AcidTests::SuitesOf(tests);
    suite_on.assign(suites.size(), 0);
    model_on.assign(AcidTests::kModelCount, 0);
    show_on.assign(kShowCount, 0);

    connect(run_button, &QPushButton::clicked, this, [this] { runSuite(); });
    connect(search_edit, &QLineEdit::returnPressed, this, [this] {
        if (run_button->isEnabled())
            runSuite();
    });
    connect(search_edit, &QLineEdit::textChanged, this, [this](const QString &text) {
        if (running)
            return;
        search = text.toStdString();
        applyFilter();
    });
    connect(suites_button, &QPushButton::clicked, this, [this] {
        checkMenu(suites_button, suites, suite_on, QStringLiteral("All suites"));
    });
    connect(models_button, &QPushButton::clicked, this, [this] {
        const std::vector<std::string> names(kModelNames, kModelNames + AcidTests::kModelCount);
        checkMenu(models_button, names, model_on, QStringLiteral("All models"));
    });
    connect(show_button, &QPushButton::clicked, this, [this] {
        const std::vector<std::string> names(kShowNames,
                                             kShowNames + (haveBaseline() ? kShowCount : kShowPending + 1));
        checkMenu(show_button, names, show_on, QStringLiteral("All results"));
    });
    connect(savebase_button, &QPushButton::clicked, this, [this] {
        if (!running)
            saveBaseline();
    });
    connect(rescan_button, &QPushButton::clicked, this, [this] { startScan(true); });
    connect(diag_button, &QPushButton::clicked, this, [this] {
        if (!running && haveBaseline())
            showDiagnosis();
    });
    connect(prev_button, &QPushButton::clicked, this, [this] { stepShot(-1); });
    connect(next_button, &QPushButton::clicked, this, [this] { stepShot(1); });
    connect(revision_button, &QPushButton::clicked, this, [this] { pickRevision(); });
    connect(clear_button, &QPushButton::clicked, this, [this] { clearFilter(); });
    connect(export_button, &QPushButton::clicked, this, [this] {
        if (canExport())
            exportResults();
    });
    connect(pause_button, &QPushButton::clicked, this, [this] {
        if (!running)
            return;
        const bool now = !paused.load();
        paused.store(now);
        pause_button->setText(now ? tr("&Resume") : tr("&Pause"));
    });
    connect(close_button, &QPushButton::clicked, this, &QWidget::close);
    connect(new QShortcut(QKeySequence(Qt::Key_Escape), this), &QShortcut::activated, this, &QWidget::close);
    connect(list, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *item) {
        const int row = item ? list->indexOfTopLevelItem(item) : -1;
        if (row >= 0 && row < (int)rows.size())
            selectShot(rows[row]);
    });

    // The list first, so the window comes up with it filled in; the
    // baselines are a thread's worth of work behind it.
    rebuildColumns();
    applyFilter();
    if (loaded)
        startScan(false);
    else
    {
        setStatus(QStringLiteral("Cannot load manifest: %1").arg(U8(err)));
        run_button->setEnabled(false);
        enableFilterBar(false);
    }

    resize(1180, 600);
}

AcidTestsWindow::~AcidTestsWindow()
{
    abandonRun(); // before the state goes: its callbacks read it
    stopScan();   // it reads the state too
}

/*--------------------------------------------------------------------------
  Small pieces
--------------------------------------------------------------------------*/

// The run follows the emulator's Sound setting, re-read on activation and at each run.
void AcidTestsWindow::showNrxState()
{
    if (gambatte)
    {
        nrx_label->setText(QStringLiteral("NRx2 glitches: as hardware"));
        return;
    }
    nrx_label->setText(Settings.GBSuppressNRxGlitches ? QStringLiteral("NRx2 glitch suppression: enabled")
                                                      : QStringLiteral("NRx2 glitch suppression: disabled"));
}

// "Revision: E", or "Revision: E/08" with the DMG-CPU-08 picked.
void AcidTestsWindow::updateRevisionButton()
{
    revision_button->setText(QStringLiteral("Re&vision: %1%2")
                                 .arg(QString::fromLatin1(AcidTests::CgbRevisionName(cgb_rev)))
                                 .arg(dmg_rev == 1 ? QStringLiteral("/08") : QString()));
}

// A report covers whatever is shown, so it is only worth writing once every
// shown test has a verdict.
bool AcidTestsWindow::canExport() const
{
    if (running || scanning || rows.empty())
        return false;
    for (int i : rows)
        if (!hasResult(i))
            return false;
    return true;
}

void AcidTestsWindow::updateExportButton()
{
    export_button->setEnabled(canExport());
}

void AcidTestsWindow::recomputeMatch(int test)
{
    match[test].assign(baselines.size(), AcidTests::Match::None);
    diff_px[test].assign(baselines.size(), 0);
    for (size_t b = 0; b < baselines.size(); ++b)
        match[test][b] = AcidTests::CompareToBaseline(baselines[b], tests[test], results[test].shot,
                                                      diff_px[test][b]);
}

bool AcidTestsWindow::matchIsAny(int test, AcidTests::Match want) const
{
    for (AcidTests::Match m : match[test])
        if (m == want)
            return true;
    return false;
}

QString AcidTestsWindow::baselineText(int test, size_t b) const
{
    const AcidTests::Match m = b < match[test].size() ? match[test][b] : AcidTests::Match::None;
    switch (m)
    {
    case AcidTests::Match::Same:    return QStringLiteral("SAME");
    case AcidTests::Match::NoImage: return QStringLiteral("MISSING");
    case AcidTests::Match::NoRef:   return QStringLiteral("n/a");
    case AcidTests::Match::NoFrame: return QStringLiteral("-");
    case AcidTests::Match::Differs:
        return QStringLiteral("DIFF %1 px").arg(diff_px[test][b]);
    default:
        return QString();
    }
}

void AcidTestsWindow::setBaselineCells(int row, int test, bool clear)
{
    QTreeWidgetItem *item = list->topLevelItem(row);
    if (!item)
        return;
    for (size_t b = 0; b < baselines.size(); ++b)
        item->setText(kColBaseline + (int)b, clear ? QString() : baselineText(test, b));
}

// Running orange, passed green, failed and errors red, informational blue.
void AcidTestsWindow::setRowColor(int row, int test)
{
    QTreeWidgetItem *item = list->topLevelItem(row);
    if (!item)
        return;
    const int s = status[test];
    QBrush brush;
    if (s == kRunning)
        brush = QColor(176, 96, 0);
    else if (s == (int)AcidTests::Status::Pass)
        brush = QColor(0, 128, 0);
    else if (s == (int)AcidTests::Status::Fail || s == (int)AcidTests::Status::Error)
        brush = QColor(192, 0, 0);
    else if (s == (int)AcidTests::Status::Info)
        brush = QColor(0, 0, 192);
    for (int c = 0; c < list->columnCount(); c++)
    {
        if (brush.style() == Qt::NoBrush)
            item->setData(c, Qt::ForegroundRole, QVariant()); // the palette's colour
        else
            item->setForeground(c, brush);
    }
}

/*--------------------------------------------------------------------------
  Filtering
--------------------------------------------------------------------------*/

AcidTests::Filter AcidTestsWindow::coreFilter() const
{
    AcidTests::Filter f;
    f.text = search;
    for (size_t i = 0; i < suites.size(); ++i)
        if (suite_on[i])
            f.suites.push_back(suites[i]);
    for (int i = 0; i < AcidTests::kModelCount; ++i)
        if (model_on[i])
            f.models |= AcidTests::ModelBit((AcidTests::Model)i);
    return f;
}

std::string AcidTestsWindow::filterDescription() const
{
    std::string d = coreFilter().Describe();
    if (!AnyOn(show_on))
        return d;
    std::string shown_list;
    for (size_t i = 0; i < show_on.size(); ++i)
    {
        if (!show_on[i])
            continue;
        if (!shown_list.empty())
            shown_list += "+";
        shown_list += kShowNames[i];
    }
    if (d == "all tests")
        return "showing " + shown_list;
    return d + ", showing " + shown_list;
}

// Checked entries are OR-ed, so Failed plus Differs shows both sets.
bool AcidTestsWindow::showStatus(int test) const
{
    if (!AnyOn(show_on))
        return true;
    const int s = status[test];
    const int slot = (s == kPending || s == kRunning) ? kShowPending : s;
    if (show_on[slot])
        return true;
    if (show_on[kShowDiffers] && matchIsAny(test, AcidTests::Match::Differs))
        return true;
    if (show_on[kShowMissing] && matchIsAny(test, AcidTests::Match::NoImage))
        return true;
    return false;
}

// Fixed columns, then one per baseline, then Detail. Rebuilt whenever the
// baseline folder is rescanned.
void AcidTestsWindow::rebuildColumns()
{
    QStringList headers = { QStringLiteral("#"), QStringLiteral("Test"), QStringLiteral("Model"),
                             QStringLiteral("Result") };
    for (const AcidTests::Baseline &b : baselines)
        headers << U8(b.name);
    col_detail = (int)headers.size();
    headers << QStringLiteral("Detail");
    list->clear();
    list->setColumnCount((int)headers.size());
    list->setHeaderLabels(headers);
    list->setColumnWidth(kColNum, 50);
    list->setColumnWidth(kColTest, 420);
    list->setColumnWidth(kColModel, 60);
    list->setColumnWidth(kColResult, 70);
    for (size_t b = 0; b < baselines.size(); ++b)
        list->setColumnWidth(kColBaseline + (int)b, 120);
}

void AcidTestsWindow::populateList()
{
    list->setUpdatesEnabled(false);
    const QSignalBlocker block(list);
    list->clear();
    QList<QTreeWidgetItem *> items;
    items.reserve((int)rows.size());
    for (size_t row = 0; row < rows.size(); ++row)
    {
        const int i = rows[row];
        const AcidTests::Test &t = tests[i];
        auto item = new QTreeWidgetItem;
        item->setText(kColNum, QString::number(i + 1));
        item->setText(kColTest, U8(t.name));
        item->setText(kColModel, QString::fromLatin1(AcidTests::ModelName(t.model)));
        const int s = status[i];
        item->setText(kColResult, s == kRunning ? QStringLiteral("RUN")
                                  : s == kPending ? QString() : QString::fromLatin1(kStatusNames[s]));
        for (size_t b = 0; b < baselines.size(); ++b)
            item->setText(kColBaseline + (int)b, baselineText(i, b));
        if (hasResult(i))
        {
            const AcidTests::Result &r = results[i];
            item->setText(col_detail, QStringLiteral("%1 frames%2%3")
                                          .arg(r.frames)
                                          .arg(r.detail.empty() ? QString() : QStringLiteral("; "))
                                          .arg(U8(r.detail)));
        }
        items.append(item);
    }
    list->addTopLevelItems(items);
    for (size_t row = 0; row < rows.size(); ++row)
        setRowColor((int)row, rows[row]);
    list->setUpdatesEnabled(true);
}

// Button captions say what is selected: the name when it is a single pick,
// otherwise a count.
void AcidTestsWindow::updateFilterButtons()
{
    struct
    {
        QPushButton *button;
        QString base;
        const std::vector<char> *on;
        const char *const *names;
    } bars[] = {
        { suites_button, QStringLiteral("&Suites"), &suite_on, nullptr },
        { models_button, QStringLiteral("&Models"), &model_on, kModelNames },
        { show_button, QStringLiteral("Sho&w"), &show_on, kShowNames },
    };
    for (const auto &b : bars)
    {
        const int n = (int)std::count(b.on->begin(), b.on->end(), 1);
        if (n == 0)
            b.button->setText(QStringLiteral("%1: all").arg(b.base));
        else if (n == 1)
        {
            const size_t k = std::find(b.on->begin(), b.on->end(), 1) - b.on->begin();
            const QString name = b.names ? QString::fromLatin1(b.names[k]) : U8(suites[k]);
            b.button->setText(QStringLiteral("%1: %2").arg(b.base, name));
        }
        else
            b.button->setText(QStringLiteral("%1: %2").arg(b.base).arg(n));
    }
}

// Recompute which tests are listed and rebuild the view around them.
void AcidTestsWindow::applyFilter()
{
    const AcidTests::Filter f = coreFilter();
    rows.clear();
    row_of.assign(tests.size(), -1);
    for (size_t i = 0; i < tests.size(); ++i)
    {
        if (!f.Matches(tests[i]) || !showStatus((int)i))
            continue;
        row_of[i] = (int)rows.size();
        rows.push_back((int)i);
    }
    populateList();
    updateFilterButtons();

    const bool filtered = rows.size() != tests.size();
    run_button->setText(filtered ? QStringLiteral("&Run Shown") : tr("&Run All"));
    run_button->setEnabled(!rows.empty() && !scanning);
    // Filtering can bring un-run tests into view, which takes Export away again.
    updateExportButton();

    if (!running)
    {
        if (filtered)
            setStatus(QStringLiteral("%1 of %2 tests shown (%3)")
                          .arg((int)rows.size())
                          .arg((int)tests.size())
                          .arg(U8(filterDescription())));
        else
            setStatus(QStringLiteral("%1 tests loaded from %2").arg((int)tests.size()).arg(U8(acid_dir)));
    }

    // Keep the preview on its test when it survived the filter.
    if (shown >= 0 && row_of[shown] >= 0)
        if (QTreeWidgetItem *item = list->topLevelItem(row_of[shown]))
        {
            const QSignalBlocker block(list);
            list->setCurrentItem(item);
        }
}

// A check list under the button, reopening after each pick so several boxes
// can be ticked in one go. The first item clears the lot.
void AcidTestsWindow::checkMenu(QPushButton *button, const std::vector<std::string> &items,
                                std::vector<char> &on, const QString &all_text)
{
    for (;;)
    {
        QMenu menu;
        QAction *all = menu.addAction(all_text);
        all->setCheckable(true);
        all->setChecked(!AnyOn(on));
        menu.addSeparator();
        std::vector<QAction *> actions;
        for (size_t i = 0; i < items.size(); ++i)
        {
            QAction *a = menu.addAction(U8(items[i]));
            a->setCheckable(true);
            a->setChecked(on[i] != 0);
            actions.push_back(a);
        }
        QAction *picked = menu.exec(button->mapToGlobal(QPoint(0, button->height())));
        if (!picked)
            break;
        if (picked == all)
            std::fill(on.begin(), on.end(), (char)0);
        else
            for (size_t i = 0; i < actions.size(); ++i)
                if (actions[i] == picked)
                    on[i] = !on[i];
        applyFilter();
    }
}

void AcidTestsWindow::clearFilter()
{
    if (running)
        return;
    search.clear();
    std::fill(suite_on.begin(), suite_on.end(), (char)0);
    std::fill(model_on.begin(), model_on.end(), (char)0);
    std::fill(show_on.begin(), show_on.end(), (char)0);
    {
        const QSignalBlocker block(search_edit);
        search_edit->clear();
    }
    applyFilter();
}

// Verdicts belong to the chip they ran on, so a new pick clears them.
void AcidTestsWindow::pickRevision()
{
    if (running || scanning)
        return;
    struct
    {
        int cmd;
        const char *text;
        bool on;
    } items[] = {
        { 1, QT_TR_NOOP("Game Boy Color: CPU CGB E (default)"), cgb_rev == 0 },
        { 3, QT_TR_NOOP("Game Boy Color: CPU CGB D"), cgb_rev == 2 },
        { 2, QT_TR_NOOP("Game Boy Color: CPU CGB C"), cgb_rev == 1 },
        { 0, nullptr, false },
        { 10, QT_TR_NOOP("Game Boy: automatic (default)"), dmg_rev == 0 },
        { 11, QT_TR_NOOP("Game Boy: DMG-CPU-08"), dmg_rev == 1 },
    };
    QMenu menu;
    for (const auto &it : items)
    {
        if (!it.text)
        {
            menu.addSeparator();
            continue;
        }
        QAction *a = menu.addAction(tr(it.text));
        a->setCheckable(true);
        a->setChecked(it.on);
        a->setData(it.cmd);
    }
    QAction *picked = menu.exec(revision_button->mapToGlobal(QPoint(0, revision_button->height())));
    const int cmd = picked ? picked->data().toInt() : 0;
    const int cgb = cmd >= 1 && cmd <= 3 ? cmd - 1 : cgb_rev;
    const int dmg = cmd >= 10 ? cmd - 10 : dmg_rev;
    if (cmd == 0 || (cgb == cgb_rev && dmg == dmg_rev))
        return;
    cgb_rev = cgb;
    dmg_rev = dmg;
    updateRevisionButton();
    std::fill(status.begin(), status.end(), kPending);
    results.assign(tests.size(), AcidTests::Result());
    match.assign(tests.size(), std::vector<AcidTests::Match>());
    diff_px.assign(tests.size(), std::vector<int>());
    applyFilter();
    updateShotCaption();
    updateExportButton();
    setStatus(QStringLiteral("Revision: %1. Run to test it.")
                  .arg(U8(AcidTests::RevisionDescription(cgb_rev, dmg_rev))));
}

/*--------------------------------------------------------------------------
  Preview pane
--------------------------------------------------------------------------*/

// Baselines with a frame for this test, in column order.
std::vector<size_t> AcidTestsWindow::baselinesWithFrame(int test) const
{
    std::vector<size_t> out;
    if (test < 0 || test >= (int)tests.size())
        return out;
    for (size_t b = 0; b < baselines.size(); ++b)
    {
        if (b >= match[test].size())
            continue;
        const AcidTests::Match m = match[test][b];
        if (m == AcidTests::Match::NoImage || m == AcidTests::Match::NoRef || m == AcidTests::Match::None)
            continue; // nothing on disk to draw
        out.push_back(b);
    }
    return out;
}

std::vector<ShotSource> AcidTestsWindow::shotSources(int test) const
{
    std::vector<ShotSource> out;
    if (test < 0 || test >= (int)tests.size())
        return out;
    if (!results[test].shot.empty())
        out.push_back({ -1, "ours" });
    for (size_t b : baselinesWithFrame(test))
        out.push_back({ (int)b, baselines[b].name });
    return out;
}

size_t ShotPos(const std::vector<ShotSource> &src, int want)
{
    for (size_t i = 0; i < src.size(); ++i)
        if (src[i].id == want)
            return i;
    return 0;
}

bool AcidTestsWindow::loadShotFrame(int test, const ShotSource &src, std::vector<uint8_t> &out) const
{
    if (src.id < 0)
    {
        out = results[test].shot;
        return !out.empty();
    }
    return AcidTests::LoadBaselineFrame(baselines[src.id], tests[test], out);
}

void AcidTestsWindow::updateShotCaption()
{
    QString cap;
    if (shown >= 0 && shown < (int)tests.size())
    {
        const int s = status[shown];
        cap = U8(tests[shown].name) + "\n" +
              (s == kRunning ? QStringLiteral("running...") : s == kPending ? QStringLiteral("not run yet")
                                                                 : QString::fromLatin1(kStatusNames[s]));
        // Every baseline's verdict, whether or not it has a frame to show.
        for (size_t b = 0; b < baselines.size(); ++b)
            cap += "\n" + U8(baselines[b].name) + ": " + baselineText(shown, b);
    }
    caption->setPlainText(cap);
    updateShotNav();
}

void AcidTestsWindow::selectShot(int test)
{
    if (test == shown)
        return;
    shown = test;
    updateShotCaption();
    shot->update();
}

// The arrows only mean anything with more than one frame to step between.
void AcidTestsWindow::updateShotNav()
{
    const bool on = shotSources(shown).size() > 1;
    prev_button->setEnabled(on);
    next_button->setEnabled(on);
}

void AcidTestsWindow::stepShot(int delta)
{
    const std::vector<ShotSource> src = shotSources(shown);
    if (src.size() < 2)
        return;
    size_t pos = ShotPos(src, shot_src);
    pos = (pos + src.size() + delta) % src.size();
    shot_src = src[pos].id;
    shot->update();
    updateShotCaption();
}

void AcidTestsWindow::paintShot(QPainter &p, const QRect &rc)
{
    p.fillRect(rc, Qt::black);

    const std::vector<ShotSource> src = shotSources(shown);
    std::vector<uint8_t> frame;
    const size_t pos = ShotPos(src, shot_src);
    if (src.empty() || !loadShotFrame(shown, src[pos], frame) ||
        frame.size() < (size_t)AcidTests::kShotWidth * AcidTests::kShotHeight * 3)
    {
        p.setPen(QColor(140, 140, 140));
        p.drawText(rc, Qt::AlignCenter, tr("No screenshot"));
        return;
    }

    const int line = p.fontMetrics().height();
    // Named on the image itself, with the column header's word, so which
    // frame this is never has to be worked out from the order.
    p.setPen(QColor(230, 230, 230));
    p.drawText(QRect(rc.left() + 2, rc.top() + 2, rc.width() - 4, line), Qt::AlignHCenter,
               U8(src[pos].label));
    if (src.size() > 1)
    {
        p.setPen(QColor(150, 150, 150));
        p.drawText(QRect(rc.left() + 2, rc.bottom() - 2 - line, rc.width() - 4, line), Qt::AlignHCenter,
                   QStringLiteral("%1 / %2").arg((int)pos + 1).arg((int)src.size()));
    }

    const int top = rc.top() + line + 4, bot = rc.bottom() - line - 4;
    const int cw = rc.width(), ch = bot - top;
    int scale = std::min(cw / AcidTests::kShotWidth, ch / AcidTests::kShotHeight);
    if (scale < 1)
        scale = 1;
    const int w = AcidTests::kShotWidth * scale;
    const int h = AcidTests::kShotHeight * scale;
    const QImage image(frame.data(), AcidTests::kShotWidth, AcidTests::kShotHeight,
                       AcidTests::kShotWidth * 3, QImage::Format_RGB888);
    p.setRenderHint(QPainter::SmoothPixmapTransform, false); // keep the pixels crisp
    p.drawImage(QRect(rc.left() + (cw - w) / 2, top + (ch - h) / 2, w, h), image);
}

void ShotView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    owner->paintShot(p, rect());
}

void ShotView::mousePressEvent(QMouseEvent *)
{
    // Clicking the frame steps on, the quickest way to blink one against the next.
    owner->stepShot(1);
}

/*--------------------------------------------------------------------------
  Runner callbacks
--------------------------------------------------------------------------*/

/* Runner callbacks arrive on the run's thread; each is carried to this
 * window's thread, which owns the list and the state they update, and the run
 * waits for it. Closing mid-run sets `dying`, and every wait gives up. */
bool AcidTestsWindow::callUi(std::function<bool()> function)
{
    if (dying.load())
        return false;
    auto done = std::make_shared<std::promise<bool>>();
    std::future<bool> result = done->get_future();
    QMetaObject::invokeMethod(
        this,
        [this, function = std::move(function), done] { done->set_value(dying.load() ? false : function()); },
        Qt::QueuedConnection);
    while (result.wait_for(std::chrono::milliseconds(10)) != std::future_status::ready)
        if (dying.load())
            return false;
    return result.get();
}

// Callbacks index the set that was handed to the runner, not the manifest.
int AcidTestsWindow::testOf(int run_index) const
{
    return (run_index >= 0 && run_index < (int)run_map.size()) ? run_map[run_index] : -1;
}

bool AcidTestsWindow::onProgress(int done, int test_count)
{
    if (close_when_done)
        return false;
    const double secs = started.elapsed() / 1000.0;
    const QString text = (threads == 1 ? QStringLiteral("%1/%2 done, %3 running on %4 thread — %5s")
                                       : QStringLiteral("%1/%2 done, %3 running on %4 threads — %5s"))
                             .arg(done)
                             .arg(test_count)
                             .arg(in_flight)
                             .arg(threads)
                             .arg(secs, 0, 'f', 1);
    setStatus(paused.load() ? text + QStringLiteral(" — PAUSED") : text);
    progress->setValue(done);
    return !cancelled;
}

// A worker just picked this test up: mark the row so all N in flight are
// visible at once.
void AcidTestsWindow::onStart(int run_index)
{
    const int i = testOf(run_index);
    if (i < 0)
        return;
    status[i] = kRunning;
    ++in_flight;
    results[i] = AcidTests::Result();
    match[i].assign(baselines.size(), AcidTests::Match::None);
    const int row = row_of[i];
    if (row >= 0)
        if (QTreeWidgetItem *item = list->topLevelItem(row))
        {
            item->setText(kColResult, QStringLiteral("RUN"));
            setBaselineCells(row, i, true);
            item->setText(col_detail, QString());
            setRowColor(row, i);
        }
    if (i == shown)
    {
        updateShotCaption();
        shot->update();
    }
}

// Still going: show it advancing so a long ROM doesn't look wedged.
void AcidTestsWindow::onRunning(int run_index, int frames_done, int frames_total)
{
    const int i = testOf(run_index);
    if (i < 0 || status[i] != kRunning || row_of[i] < 0)
        return;
    if (QTreeWidgetItem *item = list->topLevelItem(row_of[i]))
        item->setText(col_detail, QStringLiteral("frame %1/%2").arg(frames_done).arg(frames_total));
}

void AcidTestsWindow::onResult(int run_index, const AcidTests::Result &result)
{
    const int i = testOf(run_index);
    if (i < 0)
        return;
    if (status[i] == kRunning && in_flight > 0)
        --in_flight;
    status[i] = (int)result.status;
    results[i] = result;
    recomputeMatch(i); // fills the baseline columns live during a run

    const int row = row_of[i];
    if (row >= 0)
        if (QTreeWidgetItem *item = list->topLevelItem(row))
        {
            item->setText(kColResult, QString::fromLatin1(kStatusNames[(int)result.status]));
            setBaselineCells(row, i, false);
            item->setText(col_detail, QStringLiteral("%1 frames%2%3")
                                          .arg(result.frames)
                                          .arg(result.detail.empty() ? QString() : QStringLiteral("; "))
                                          .arg(U8(result.detail)));
            setRowColor(row, i);
        }

    if (shown < 0)
        selectShot(i);
    else if (i == shown)
    {
        updateShotCaption();
        shot->update();
    }
}

/*--------------------------------------------------------------------------
  Reports
--------------------------------------------------------------------------*/

// Every test currently shown, with its verdict when it has one.
std::vector<AcidTests::ReportRow> AcidTestsWindow::reportRows()
{
    std::vector<AcidTests::ReportRow> out;
    out.reserve(rows.size());
    for (int i : rows)
    {
        AcidTests::ReportRow row;
        row.test = &tests[i];
        row.result = hasResult(i) ? &results[i] : nullptr;
        row.match = match[i];
        row.diff_px = diff_px[i];
        out.push_back(std::move(row));
    }
    return out;
}

AcidTests::ReportInfo AcidTestsWindow::makeReportInfo()
{
    AcidTests::ReportInfo info;
    info.env = AcidTests::EnvOverrides();
    info.filter = filterDescription();
    info.boot = boot_on ? boot_desc : "BIOS-less";
    info.suppress_nrx = nrx_on;
    info.revision = AcidTests::RevisionDescription(cgb_rev, dmg_rev);
    info.source = acid_dir;
    info.threads = threads;
    info.seconds = last_secs;
    if (haveBaseline())
        info.baselines = &baselines;
    return info;
}

// The format comes from what the user typed, or from the filter they picked.
void AcidTestsWindow::exportResults()
{
    const QStringList filters = { QStringLiteral("HTML report (*.html)"), QStringLiteral("JSON (*.json)"),
                                  QStringLiteral("Text (*.txt)"),
                                  tr("All files (*)") };
    QString selected = filters[0];
    QString path = QFileDialog::getSaveFileName(this, tr("Export results"), "acid-results.html",
                                                filters.join(";;"), &selected,
                                                QFileDialog::DontConfirmOverwrite);
    if (path.isEmpty())
        return;

    static const char *kExt[] = { ".html", ".json", ".txt", ".html" };
    const QString suffix = QFileInfo(path).suffix().toLower();
    const bool known = suffix == "html" || suffix == "htm" || suffix == "json" || suffix == "txt";
    if (!known)
    {
        const int idx = std::max(0, (int)filters.indexOf(selected));
        path += QString::fromLatin1(kExt[idx < 4 ? idx : 0]);
    }
    const QString ext = QFileInfo(path).suffix().toLower();
    const AcidTests::Format fmt = ext == "json" ? AcidTests::Format::Json
                                : ext == "txt"  ? AcidTests::Format::Text
                                                : AcidTests::Format::Html;

    if (QFileInfo::exists(path) &&
        QMessageBox::question(this, tr("Export results"), tr("That file already exists. Overwrite it?"),
                              QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes)
        return;

    const std::string doc = AcidTests::RenderReport(fmt, reportRows(), makeReportInfo());
    bool ok = false;
    if (FILE *f = fopen(QFile::encodeName(path).constData(), "wb"))
    {
        ok = fwrite(doc.data(), 1, doc.size(), f) == doc.size();
        fclose(f);
    }
    if (ok)
        setStatus((rows.size() == 1 ? QStringLiteral("Exported %1 test to %2") : QStringLiteral("Exported %1 tests to %2"))
                      .arg((int)rows.size())
                      .arg(QDir::toNativeSeparators(path)));
    else
        QMessageBox::critical(this, tr("Export results"), tr("Could not write that file."));
}

void AcidTestsWindow::saveBaseline()
{
    // A folder dropped in here is picked up as a column on the next scan.
    const QString root = U8(AcidTests::BaselinePath(acid_dir, ""));
    const QString dir = QFileDialog::getExistingDirectory(
        this, QStringLiteral("Save the captured frames as a baseline in a new folder under acid/baseline:"), root);
    if (dir.isEmpty())
        return;
    const std::string udir = QDir::toNativeSeparators(dir).toStdString();
    const std::vector<AcidTests::ReportRow> report = reportRows();

    // Saving into a folder that already holds frames replaces them, and the
    // index goes with them even for tests this save does not cover.
    const AcidTests::BaselineClash clash = AcidTests::CheckBaseline(udir.c_str(), report);
    if (clash.Any())
    {
        QString msg = QStringLiteral("Baseline already exists, override?") + "\n\n" + U8(udir) + "\n";
        if (clash.images)
            msg += (clash.images == 1 ? QStringLiteral("Replaces %1 frame. ") : QStringLiteral("Replaces %1 frames. ")).arg(clash.images);
        if (clash.index)
        {
            std::string who = clash.title;
            if (!clash.created.empty())
                who += who.empty() ? clash.created : ", " + clash.created;
            msg += who.empty() ? QStringLiteral("Replaces the existing index.")
                               : QStringLiteral("Replaces the existing index (%1).").arg(U8(who));
        }
        if (QMessageBox::warning(this, tr("Save baseline"), msg, QMessageBox::Yes | QMessageBox::No,
                                 QMessageBox::No) != QMessageBox::Yes)
            return;
    }

    std::string err;
    const int n = AcidTests::WriteBaseline(udir.c_str(), report, makeReportInfo(), err);
    if (n < 0)
    {
        QMessageBox::critical(this, tr("Save baseline"), U8(err));
        return;
    }
    const QString line = (n == 1 ? QStringLiteral("Saved %1 frame to %2") : QStringLiteral("Saved %1 frames to %2")).arg(n).arg(U8(udir));
    setStatus(line);
    QMessageBox::information(this, tr("Save baseline"), tr("Test baseline saved!"));
    // Saved under acid/baseline? Then it is a column now. The scan puts this
    // line back when it lands.
    scan_status = line.toStdString();
    startScan(false);
}

/*--------------------------------------------------------------------------
  The baseline scan
--------------------------------------------------------------------------*/

// Kick one off. The buttons that would move the ground under it wait.
void AcidTestsWindow::startScan(bool announce)
{
    if (running || scanning)
        return;
    if (scan_thread.joinable())
        scan_thread.join();
    scanning = true;
    scan_announce = announce;
    scan_abort.store(false);
    for (QPushButton *b : { run_button, savebase_button, rescan_button, diag_button })
        b->setEnabled(false);
    updateExportButton();
    progress->setRange(0, std::max(1, (int)tests.size()));
    progress->setValue(0);
    setStatus(QStringLiteral("Scanning baselines..."));

    // Diff every test against every folder under baseline/: thousands of
    // files, which is why this is not on the window's thread.
    scan_thread = std::thread([this] {
        auto out = std::make_shared<ScanResult>();
        out->baselines = AcidTests::DiscoverBaselines(acid_dir.c_str());
        // The Gambatte pack's baseline/default/ holds the pictures its tests
        // check against, not a screenshot per test: no column for it.
        if (gambatte)
            out->baselines.erase(std::remove_if(out->baselines.begin(), out->baselines.end(),
                                                [](const AcidTests::Baseline &b) {
                                                    return b.name == AcidTests::kDefaultBaseline;
                                                }),
                                 out->baselines.end());
        const size_t n = tests.size(), nb = out->baselines.size();
        out->match.assign(n, std::vector<AcidTests::Match>(nb, AcidTests::Match::None));
        out->diff_px.assign(n, std::vector<int>(nb, 0));
        for (size_t i = 0; i < n; ++i)
        {
            if (scan_abort.load())
                break;
            for (size_t b = 0; b < nb; ++b)
                out->match[i][b] = AcidTests::CompareToBaseline(out->baselines[b], tests[i], results[i].shot,
                                                               out->diff_px[i][b]);
            if ((i & 15) == 15)
            {
                const int done = (int)(i + 1);
                QMetaObject::invokeMethod(this, [this, done] {
                    if (!scanning)
                        return;
                    progress->setValue(done);
                    setStatus(QStringLiteral("Scanning baselines... %1/%2").arg(done).arg((int)tests.size()));
                }, Qt::QueuedConnection);
            }
        }
        // Aborted means the window is closing and will never read this.
        if (scan_abort.load())
            return;
        QMetaObject::invokeMethod(this, [this, out] {
            if (scanning)
                scanDone(out);
        }, Qt::QueuedConnection);
    });
}

// The worker is gone before the state it reads is.
void AcidTestsWindow::stopScan()
{
    if (!scan_thread.joinable())
        return;
    scan_abort.store(true);
    scan_thread.join();
}

// Swap the finished tables in and redraw around them.
void AcidTestsWindow::scanDone(const std::shared_ptr<ScanResult> &res)
{
    baselines.swap(res->baselines);
    match.swap(res->match);
    diff_px.swap(res->diff_px);
    if (scan_thread.joinable())
        scan_thread.join();
    scanning = false;

    if (!haveBaseline())
    {
        // Those two only make sense while a baseline does; left set they
        // would go on hiding rows with nothing to explain why.
        show_on[kShowDiffers] = 0;
        show_on[kShowMissing] = 0;
    }
    rebuildColumns();
    applyFilter(); // re-enables Run and Export
    shot->update();
    updateShotCaption();
    for (QPushButton *b : { savebase_button, rescan_button, diag_button })
        b->setEnabled(true);
    progress->setValue(0);

    // Whatever asked for the scan has the last word on the status line.
    if (!scan_status.empty())
    {
        setStatus(U8(scan_status));
        scan_status.clear();
        return;
    }
    if (!scan_announce)
        return;

    // Just what was found; the Diagnosis window has the tallies.
    if (!haveBaseline())
    {
        setStatus(QStringLiteral("No baselines in %1").arg(U8(AcidTests::BaselinePath(acid_dir, ""))));
        return;
    }
    QString names;
    const size_t show = std::min<size_t>(baselines.size(), 5);
    for (size_t b = 0; b < show; ++b)
    {
        if (b)
            names += ", ";
        names += U8(baselines[b].name);
    }
    QString more;
    if (baselines.size() > show)
        more = QStringLiteral(" and %1 more").arg((int)(baselines.size() - show));
    setStatus((baselines.size() == 1 ? QStringLiteral("%1 baseline: %2%3") : QStringLiteral("%1 baselines: %2%3"))
                  .arg((int)baselines.size())
                  .arg(names, more));
}

/*--------------------------------------------------------------------------
  Test Diagnosis - how the shown tests came out against every baseline
--------------------------------------------------------------------------*/

void AcidTestsWindow::showDiagnosis()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Test Diagnosis"));
    auto layout = new QVBoxLayout(&dialog);
    auto head = new QLabel((baselines.size() == 1 ? QStringLiteral("%1 of %2 tests, against %3 baseline.")
                                                  : QStringLiteral("%1 of %2 tests, against %3 baselines."))
                               .arg((int)rows.size())
                               .arg((int)tests.size())
                               .arg((int)baselines.size()) +
                           "\n" + QStringLiteral("Pick one to show its frame in the preview."));
    layout->addWidget(head);
    auto table = new QTreeWidget;
    table->setRootIsDecorated(false);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAllColumnsShowFocus(true);
    table->header()->setSectionsClickable(false);
    table->setHeaderLabels({ QStringLiteral("Baseline"), QStringLiteral("Same"), QStringLiteral("Differ"),
                             QStringLiteral("Missing"), QStringLiteral("n/a"), QStringLiteral("Not run"),
                             tr("Frames"), QStringLiteral("Emulator") });
    const int widths[] = { 180, 70, 70, 75, 55, 75, 70, 200 };
    for (int c = 0; c < 8; c++)
        table->setColumnWidth(c, widths[c]);
    for (size_t b = 0; b < baselines.size(); ++b)
    {
        int n[5] = { 0, 0, 0, 0, 0 }; // same, differ, missing, n/a, pending
        for (int i : rows)
        {
            const AcidTests::Match m = b < match[i].size() ? match[i][b] : AcidTests::Match::None;
            switch (m)
            {
            case AcidTests::Match::Same:    ++n[0]; break;
            case AcidTests::Match::Differs: ++n[1]; break;
            case AcidTests::Match::NoImage: ++n[2]; break;
            case AcidTests::Match::NoRef:   ++n[3]; break;
            default:                        ++n[4]; break;
            }
        }
        auto item = new QTreeWidgetItem;
        item->setText(0, U8(baselines[b].name));
        for (int c = 0; c < 5; ++c)
        {
            item->setText(c + 1, QString::number(n[c]));
            item->setTextAlignment(c + 1, Qt::AlignRight | Qt::AlignVCenter);
        }
        // Frames it actually holds for the shown tests.
        item->setText(6, QString::number(n[0] + n[1] + n[4]));
        item->setTextAlignment(6, Qt::AlignRight | Qt::AlignVCenter);
        item->setText(7, U8(baselines[b].title));
        table->addTopLevelItem(item);
    }
    if (shot_src >= 0 && shot_src < (int)baselines.size())
        table->setCurrentItem(table->topLevelItem(shot_src));
    layout->addWidget(table, 1);
    auto close = new QPushButton(tr("Close"));
    close->setDefault(true);
    auto row = new QHBoxLayout;
    row->addStretch(1);
    row->addWidget(close);
    layout->addLayout(row);
    QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
    QObject::connect(table, &QTreeWidget::itemDoubleClicked, &dialog, [&](QTreeWidgetItem *item) {
        const int picked = table->indexOfTopLevelItem(item);
        if (picked >= 0)
        {
            shot_src = picked;
            dialog.accept();
        }
    });
    dialog.resize(860, 420);
    if (dialog.exec() != QDialog::Accepted)
    {
        // Whatever is selected on the way out is what the preview shows, so
        // the list doubles as a way to get to a baseline.
        const int sel = table->currentItem() ? table->indexOfTopLevelItem(table->currentItem()) : -1;
        if (sel >= 0)
            shot_src = sel;
    }
    shot->update();
    updateShotCaption();
}

/*--------------------------------------------------------------------------
  The run
--------------------------------------------------------------------------*/

void AcidTestsWindow::enableFilterBar(bool on)
{
    // Export is not in here: it follows whether a full set of results is
    // shown, not merely whether a run is in progress.
    for (QWidget *w : std::initializer_list<QWidget *>{ search_edit, suites_button, models_button, show_button,
                                                        clear_button, revision_button, savebase_button,
                                                        rescan_button, diag_button })
        w->setEnabled(on);
    // The box stays off when the BIOS Manager has no boot ROM to offer.
    bootroms_check->setEnabled(on && hasBootSet() && !gambatte);
    if (gambatte)
        revision_button->setEnabled(false);
    updateExportButton();
}

void AcidTestsWindow::runSuite()
{
    if (running || rows.empty())
        return;

    // Only what is shown runs; verdicts outside the set are left alone, so
    // re-running just the failures keeps the rest of the table.
    std::vector<AcidTests::Test> subset;
    run_map = rows;
    subset.reserve(run_map.size());
    for (int i : run_map)
    {
        subset.push_back(tests[i]);
        status[i] = kPending;
        results[i] = AcidTests::Result();
        match[i].assign(baselines.size(), AcidTests::Match::None);
        if (QTreeWidgetItem *item = list->topLevelItem(row_of[i]))
        {
            item->setText(kColResult, QString());
            setBaselineCells(row_of[i], i, true);
            item->setText(col_detail, QString());
            setRowColor(row_of[i], i);
        }
    }

    running = true;
    cancelled = false;
    in_flight = 0;
    shown = -1;
    paused.store(false);
    pause_button->setText(tr("&Pause"));
    run_button->setEnabled(false);
    threads_combo->setEnabled(false);
    pause_button->setEnabled(true);
    enableFilterBar(false);
    progress->setRange(0, std::max(1, (int)subset.size()));
    progress->setValue(0);
    updateShotCaption();
    shot->update();

    threads = threads_combo->currentIndex() < 0 ? 1 : threads_combo->currentIndex() + 1;
    boot_on = bootroms_check->isChecked() && !gambatte;
    nrx_on = Settings.GBSuppressNRxGlitches != FALSE && !gambatte;
    showNrxState();
    started.start();

    AcidTests::RunOptions opts;
    opts.acid_dir = acid_dir.c_str();
    if (boot_on)
    {
        opts.dmg_boot = dmg_boot;
        opts.cgb_boot = cgb_boot;
        opts.sgb1_bios = sgb1_bios;
        opts.sgb2_bios = sgb2_bios;
        opts.sgb1_boot = sgb1_boot;
        opts.sgb2_boot = sgb2_boot;
        // SGB tests run in a child copy of this program (acidsgb.h).
        opts.sgb_child = QCoreApplication::applicationFilePath().toStdString();
    }
    opts.suppress_nrx = nrx_on;
    opts.cgb_rev = cgb_rev;
    opts.dmg_rev = dmg_rev;
    opts.progress = [](void *user, int done, int count, const AcidTests::Test &, int, int) {
        auto w = (AcidTestsWindow *)user;
        return w->callUi([w, done, count] { return w->onProgress(done, count); });
    };
    opts.on_start = [](void *user, int run_index, const AcidTests::Test &) {
        auto w = (AcidTestsWindow *)user;
        w->callUi([w, run_index] { w->onStart(run_index); return true; });
    };
    opts.on_running = [](void *user, int run_index, int done, int total) {
        auto w = (AcidTestsWindow *)user;
        w->callUi([w, run_index, done, total] { w->onRunning(run_index, done, total); return true; });
    };
    opts.on_result = [](void *user, int run_index, const AcidTests::Test &, const AcidTests::Result &r) {
        auto w = (AcidTestsWindow *)user;
        const AcidTests::Result *result = &r; // the run waits for the call
        w->callUi([w, run_index, result] { w->onResult(run_index, *result); return true; });
    };
    opts.user = this;
    opts.threads = threads;
    opts.pause = &paused;
    opts.report = nullptr; // finishRun writes it, with the filter described
    // Failing frames land in <acid dir>/_failures so they can be diffed
    // against the reference rather than eyeballed in the preview pane.
    opts.dump_failures = true;

    // Off the window's thread, so the emulator keeps running beside the suite.
    run_tests = std::move(subset);
    run_live.store(true);
    run_thread = std::thread([this, opts] {
        auto sum = std::make_shared<AcidTests::Summary>(AcidTests::RunTests(run_tests, opts));
        if (!dying.load())
            QMetaObject::invokeMethod(this, [this, sum] { finishRun(*sum); }, Qt::QueuedConnection);
        run_live.store(false);
    });
}

// The run's thread has ended: settle the rows, write the report, and close if
// Close was pressed mid-run.
void AcidTestsWindow::finishRun(const AcidTests::Summary &sum)
{
    if (run_thread.joinable())
        run_thread.join();

    // Cancelling drops whatever the workers were holding, so those rows never
    // get a verdict: put them back to pending.
    for (int i : run_map)
    {
        if (status[i] != kRunning)
            continue;
        status[i] = kPending;
        if (row_of[i] >= 0)
            if (QTreeWidgetItem *item = list->topLevelItem(row_of[i]))
            {
                item->setText(kColResult, QString());
                setRowColor(row_of[i], i);
            }
    }
    in_flight = 0;
    last_secs = started.elapsed() / 1000.0;
    running = false;

    const std::string report = acid_dir + "/results.txt";
    std::string err;
    const bool wrote = AcidTests::WriteReport(report.c_str(), AcidTests::Format::Text, reportRows(),
                                              makeReportInfo(), err);

    // Informational tests have no reference image to match, so they count as
    // passing: a clean run is every test in the manifest.
    const int ok = sum.passed + sum.info;
    QString text;
    if (sum.cancelled)
        text = QStringLiteral("Cancelled: %1/%2 passed so far (%3 failed, %4 info, %5 errors)")
                   .arg(ok)
                   .arg(sum.total)
                   .arg(sum.failed)
                   .arg(sum.info)
                   .arg(sum.errors);
    else
        text = (threads == 1
                    ? QStringLiteral("Done in %1s on %2 thread, %3, %4, NRx2 suppression %5: %6/%7 passed (%8 failed, %9 info, %10 errors)")
                    : QStringLiteral("Done in %1s on %2 threads, %3, %4, NRx2 suppression %5: %6/%7 passed (%8 failed, %9 info, %10 errors)"))
                   .arg(last_secs, 0, 'f', 1)
                   .arg(threads)
                   .arg(boot_on ? QStringLiteral("boot ROMs") : QStringLiteral("BIOS-less"))
                   .arg(U8(AcidTests::RevisionDescription(cgb_rev, dmg_rev)))
                   .arg(nrx_on ? QStringLiteral("on") : QStringLiteral("off"))
                   .arg(ok)
                   .arg(sum.total)
                   .arg(sum.failed)
                   .arg(sum.info)
                   .arg(sum.errors) +
               (wrote ? QStringLiteral(" — results.txt written") : QString());
    setStatus(text);
    progress->setValue((int)run_tests.size());
    threads_combo->setEnabled(true);
    pause_button->setEnabled(false);
    pause_button->setText(tr("&Pause"));
    enableFilterBar(true);
    updateShotCaption();

    // A by-result or by-baseline filter now hides or reveals rows the run
    // just changed.
    if (AnyOn(show_on) && !close_when_done)
    {
        applyFilter();
        setStatus(text);
    }
    else
        run_button->setEnabled(true);

    // Close pressed mid-run: the workers are joined now, so it is safe.
    if (close_when_done)
        close();
}

// The window is going under a run: cancel it and wait. The callbacks it is
// still making see `dying` and give up at once.
void AcidTestsWindow::abandonRun()
{
    if (!run_thread.joinable())
        return;
    dying.store(true);
    cancelled = true;
    paused.store(false);
    run_thread.join();
}

bool AcidTestsWindow::event(QEvent *event)
{
    switch (event->type())
    {
    case QEvent::WindowActivate:
        // The Sound setting can change while this is open.
        showNrxState();
        // As the viewers: part of the main window for "pause when unfocused".
        main_window->handleFocusChange(true);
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

void AcidTestsWindow::closeEvent(QCloseEvent *event)
{
    if (running)
    {
        // Stop the pool first: closing out from under the workers would leave
        // them reporting to a window that is gone.
        close_when_done = true;
        cancelled = true;
        paused.store(false); // let paused workers see it
        setStatus(tr("Stopping..."));
        event->ignore();
        return;
    }
    QWidget::closeEvent(event);
}

QPointer<AcidTestsWindow> s_acid_window, s_gambatte_window;

} // namespace

bool AcidTestsPackPresent(bool gambatte)
{
    return SuitePackAvailable(FindSuiteDir(gambatte ? "gambatte" : "acid"));
}

void ShowAcidTestsWindow(EmuMainWindow *main_window, EmuApplication *app, bool gambatte)
{
    QPointer<AcidTestsWindow> &window = gambatte ? s_gambatte_window : s_acid_window;
    if (window)
    {
        window->showNormal();
        window->raise();
        window->activateWindow();
        return;
    }
    window = new AcidTestsWindow(main_window, app, gambatte);
    window->show();
}
