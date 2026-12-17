/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

// Tools > Tests > Acid Tests / Gambatte Tests, ported from win32's
// AcidTestsDlg.cpp: the GB Emulator Shootout runner (see sgb/acid.h).
// Modeless. The run and the baseline scan each go on a thread of their own;
// their callbacks are copied onto a queue the main loop drains, so the list
// stays live and the emulator keeps running beside the suite.
//
// The filter bar narrows the list the way the shootout's --test/--model
// flags do, plus a by-result filter for re-running failures; Run covers
// whatever is shown, and Export writes that same set as .txt/.json/.html.

#include "gtk_acid_tests.h"
#include "gtk_tool_windows.h"
#include "gtk_s9x.h"

#include "snes9x.h"
#include "memmap.h"
#include "biosmanager.h"

// Xlib (via gdk/gdkx.h) #defines these, clashing with AcidTests::Status and Match::None.
#undef None
#undef Status

#include "sgb/acid.h"
#include "sgb/acid_report.h"
#include "sgb/acid_baseline.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <strings.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace
{

// Filter menu entries for the two fixed lists. Model names are the suite's own.
const char *kModelNames[]  = { "DMG", "CGB", "SGB", "SGB2" };
const char *kStatusNames[] = { "PASS", "FAIL", "INFO", "ERROR" };
// Slots 0-3 line up with Status; the rest are the runner's own states. In
// English in reports; translated where the window shows them.
const char *kShowNames[]   = { N_("Passed"), N_("Failed"), N_("Informational"), N_("Errors"),
                               N_("Not run"), N_("Differs from baseline"),
                               N_("Missing from baseline") };
constexpr int kShowCount   = 7;
constexpr int kShowPending = 4;
constexpr int kShowDiffers = 5;
constexpr int kShowMissing = 6;

constexpr int kPending = -1;
constexpr int kRunning = -2;

std::string BaseName(const std::string &path)
{
    const size_t cut = path.find_last_of("\\/");
    return cut == std::string::npos ? path : path.substr(cut + 1);
}

bool IsDir(const std::string &path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool IsFile(const std::string &path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

// This program: SGB tests run in a child copy of it.
std::string SelfExePath()
{
    char path[4096];
    const ssize_t n = readlink("/proc/self/exe", path, sizeof path - 1);
    if (n <= 0)
        return std::string();
    path[n] = '\0';
    return path;
}

// A suite's folder: tests/<name> next to the program, or one or two levels up
// (a build tree). Acid also answers at its old place, <program dir>/acid.
std::string FindSuiteDir(const char *name)
{
    std::string dir = SelfExePath();
    const size_t slash = dir.find_last_of('/');
    if (slash == std::string::npos)
        return std::string();
    dir.resize(slash);
    const std::string n(name);
    std::vector<std::string> cands = { "/tests/" + n, "/../tests/" + n, "/../../tests/" + n };
    if (n == "acid")
        cands.insert(cands.end(), { "/acid", "/../acid", "/../../acid" });
    for (const std::string &cand : cands)
    {
        const std::string p = dir + cand;
        if (IsFile(p + "/manifest.txt"))
            return p;
    }
    return std::string();
}

// A complete pack: manifest, ROMs under tests/, references under baseline/default/.
// Half an unpack leaves the menu entry off.
bool SuitePackAvailable(const std::string &dir)
{
    if (dir.empty())
        return false;
    return IsDir(dir + "/" + AcidTests::kRomDir) &&
           IsDir(AcidTests::BaselinePath(dir, AcidTests::kDefaultBaseline));
}

// A BIOS Manager slot's path when the loader could use it, else empty.
std::string UsableBiosPath(int slot)
{
    return S9xBiosPathUsable(slot) ? S9xResolveBiosPath(slot) : std::string();
}

bool AnyOn(const std::vector<char> &v)
{
    return std::find(v.begin(), v.end(), 1) != v.end();
}

std::string Format(const char *fmt, ...) G_GNUC_PRINTF(1, 2);
std::string Format(const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    return buf;
}

// One scan's output. Built on the worker, adopted by the main loop.
struct ScanResult
{
    std::vector<AcidTests::Baseline>           baselines;
    std::vector<std::vector<AcidTests::Match>> match;
    std::vector<std::vector<int>>              diff_px;
};

// What the run's and the scan's threads hand the main loop.
struct Event
{
    enum Kind { ScanProg, ScanDone, Progress, Start, Running, Finished, RunDone } kind;
    int index = 0, a = 0, b = 0;
    AcidTests::Result  result;                 // Finished
    AcidTests::Summary summary;                // RunDone
    std::unique_ptr<ScanResult> scan;          // ScanDone
};

// One frame the preview can show: ours, or a baseline that has one.
struct ShotSource
{
    int         id;      // -1 = ours, else index into baselines
    std::string label;
};

class AcidWindow;
AcidWindow *s_acid = nullptr;       // the Acid Tests window
AcidWindow *s_gambatte = nullptr;   // the Gambatte Tests window

class ShotArea : public Gtk::DrawingArea
{
  public:
    explicit ShotArea(AcidWindow &owner) : owner(owner) {}

  protected:
    bool on_draw(const Cairo::RefPtr<Cairo::Context> &cr) override;

  private:
    AcidWindow &owner;
};

class AcidWindow : public Gtk::Window
{
  public:
    explicit AcidWindow(bool gambatte);
    ~AcidWindow() override;

    void shutdown();                         // closing, or the program ending: no thread outlives this
    void paint_shot(const Cairo::RefPtr<Cairo::Context> &cr, int width, int height);

  private:
    // The list's columns: fixed ones, one per baseline, then Detail.
    struct ListColumns : Gtk::TreeModelColumnRecord
    {
        Gtk::TreeModelColumn<int> test;
        Gtk::TreeModelColumn<Glib::ustring> num, name, model, result, detail, color;
        Gtk::TreeModelColumn<bool> color_set;
        std::vector<std::unique_ptr<Gtk::TreeModelColumn<Glib::ustring>>> base;

        explicit ListColumns(size_t baselines)
        {
            add(test);
            add(num);
            add(name);
            add(model);
            add(result);
            for (size_t b = 0; b < baselines; b++)
            {
                base.emplace_back(new Gtk::TreeModelColumn<Glib::ustring>);
                add(*base.back());
            }
            add(detail);
            add(color);
            add(color_set);
        }
    };

    // Runner callbacks, on the run's thread.
    static bool ThunkProgress(void *user, int done, int count, const AcidTests::Test &, int, int);
    static void ThunkStart(void *user, int run_index, const AcidTests::Test &);
    static void ThunkRunning(void *user, int run_index, int done, int total);
    static void ThunkResult(void *user, int run_index, const AcidTests::Test &, const AcidTests::Result &r);

    void post(Event &&e);
    void drain();
    void handle(Event &e);

    bool has_boot_set() const;
    bool has_result(int test) const { return status[test] >= 0; }
    bool have_baseline() const { return !baselines.empty(); }
    bool can_export() const;
    void update_export_button();
    void show_nrx_state();
    void update_revision_button();
    void set_status(const std::string &text);
    void set_progress(int done, int total);

    void recompute_match(int test);
    bool match_is_any(int test, AcidTests::Match want) const;
    std::string baseline_text(int test, size_t b) const;

    AcidTests::Filter core_filter() const;
    std::string filter_description() const;
    bool show_status(int test) const;

    Gtk::TreeModel::Row row_at(int row) { return *row_iters[row]; }
    void set_row_status(int row, int test);
    void set_baseline_cells(int row, int test, bool clear);
    void rebuild_columns();
    void populate_list();
    void update_filter_buttons();
    void apply_filter();
    void check_menu(Gtk::Button &button, const std::vector<std::string> &items, std::vector<char> &on,
                    const char *all_text);
    void revision_menu();

    std::vector<ShotSource> shot_sources(int test) const;
    std::vector<size_t> baselines_with_frame(int test) const;
    bool load_shot_frame(int test, const ShotSource &src, std::vector<uint8_t> &out) const;
    void update_shot_caption();
    void update_shot_nav();
    void select_shot(int test);
    void step_shot(int delta);

    void run_suite();
    void finish_run(const AcidTests::Summary &sum);
    void enable_filter_bar(bool on);
    int test_of(int run_index) const;
    void on_progress(int done, int test_count);
    void on_start(int run_index);
    void on_running(int run_index, int frames_done, int frames_total);
    void on_result(int run_index, const AcidTests::Result &result);

    std::vector<AcidTests::ReportRow> report_rows();
    AcidTests::ReportInfo make_report_info();
    bool ask_export_path(std::string &path, AcidTests::Format &fmt);
    void export_results();
    void save_baseline();
    void show_diagnosis();

    void start_scan(bool announce);
    void stop_scan();
    void scan_thread_main(ScanResult *out);
    void scan_done(std::unique_ptr<ScanResult> res);

    void request_close();
    void close_now();
    bool question(const Glib::ustring &title, const Glib::ustring &text, Gtk::MessageType type, bool default_no);
    void message(const Glib::ustring &title, const Glib::ustring &text, Gtk::MessageType type);

    // The suite and how it went.
    std::vector<AcidTests::Test> tests;
    std::vector<int> status;   // kPending / kRunning, else (int)AcidTests::Status
    std::vector<AcidTests::Result> results;
    std::string acid_dir;

    // Every folder under baseline/, one list column each, and how each test
    // came out against each of them - indexed [test][baseline].
    std::vector<AcidTests::Baseline>           baselines;
    std::vector<std::vector<AcidTests::Match>> match;
    std::vector<std::vector<int>>              diff_px;

    // Filter state. An all-clear vector means "no restriction".
    std::string              search;
    std::vector<std::string> suites;
    std::vector<char>        suite_on, model_on, show_on;

    std::vector<int> rows;      // list row -> test index
    std::vector<int> row_of;    // test index -> list row, -1 when hidden
    std::vector<int> run_map;   // index handed to the callbacks -> test index
    std::vector<Gtk::TreeModel::iterator> row_iters;

    bool running = false;
    std::atomic<bool> cancelled{false};
    bool close_when_done = false;   // Close pressed mid-run
    std::atomic<bool> paused{false};

    // The baseline scan reads tests and captured frames and writes only its
    // own tables; a run, the one thing that rewrites those, cannot start while
    // it is going.
    std::thread       scan_thread;
    std::atomic<bool> scan_abort{false};
    bool        scanning = false;
    bool        scan_announce = false;
    std::string scan_status;   // status line to restore afterwards

    int threads = 1;
    int in_flight = 0;
    int shown = -1;       // test the preview is showing
    int shot_src = -1;    // which frame of it: -1 ours, 0+ a baseline
    std::chrono::steady_clock::time_point started;
    double last_secs = 0.0;

    // The boot ROMs File > Load Game would stage, from the BIOS Manager.
    std::vector<uint8_t> dmg_boot, cgb_boot;
    std::string sgb1_bios, sgb2_bios, sgb1_boot, sgb2_boot;
    std::string boot_desc;
    bool boot_on = false;
    bool nrx_on = false;
    // RunOptions numbering: CGB 0 = CPU CGB E, 1 = C, 2 = D; DMG 0 = automatic, 1 = DMG-CPU-08.
    int cgb_rev = 0;
    int dmg_rev = 0;
    bool gambatte = false;

    std::thread run_thread;
    std::vector<AcidTests::Test> run_tests;   // what it runs; outlives the thread
    std::atomic<bool> dying{false};

    std::mutex queue_mutex;
    std::deque<Event> queue;
    Glib::Dispatcher dispatcher;

    // Widgets.
    std::unique_ptr<ListColumns> cols;
    Glib::RefPtr<Gtk::ListStore> store;
    Gtk::Box outer, filter_row, middle, right, nav_row, bottom_row;
    Gtk::Label status_label, find_label, threads_label, nrx_label;
    Gtk::ProgressBar progress;
    Gtk::Entry search_entry;
    Gtk::Button suites_button, models_button, show_button, clear_button, revision_button;
    Gtk::ScrolledWindow list_scroll, caption_scroll;
    Gtk::TreeView view;
    ShotArea shot;
    Gtk::Button shot_prev, shot_next;
    Gtk::TextView caption;
    Gtk::Button run_button, pause_button, export_button, savebase_button, rescan_button, diag_button, close_button;
    Gtk::ComboBoxText threads_combo;
    Gtk::CheckButton bootroms_check;
    std::unique_ptr<Gtk::Menu> popup;
    bool syncing = false;
    std::vector<uint8_t> frame_buf;   // the frame the preview shows, kept for its pixbuf
};

bool ShotArea::on_draw(const Cairo::RefPtr<Cairo::Context> &cr)
{
    owner.paint_shot(cr, get_allocated_width(), get_allocated_height());
    return true;
}

/* ---------------------------------------------------------------- set up */

AcidWindow::AcidWindow(bool gambatte_)
    : gambatte(gambatte_),
      outer(Gtk::ORIENTATION_VERTICAL, 6),
      filter_row(Gtk::ORIENTATION_HORIZONTAL, 4),
      middle(Gtk::ORIENTATION_HORIZONTAL, 6),
      right(Gtk::ORIENTATION_VERTICAL, 4),
      nav_row(Gtk::ORIENTATION_HORIZONTAL, 4),
      bottom_row(Gtk::ORIENTATION_HORIZONTAL, 4),
      status_label(_("Ready.")),
      find_label(_("_Find:"), true),
      threads_label(_("_Threads:"), true),
      suites_button(_("_Suites: all"), true),
      models_button(_("_Models: all"), true),
      show_button(_("Sho_w: all"), true),
      clear_button(_("_Clear"), true),
      revision_button(_("Re_vision: E"), true),
      shot(*this),
      shot_prev("<"),
      shot_next(">"),
      run_button(_("_Run All"), true),
      pause_button(_("_Pause"), true),
      export_button(_("_Export..."), true),
      savebase_button(_("Save _Baseline..."), true),
      rescan_button(_("Re_scan"), true),
      diag_button(_("_Diagnosis"), true),
      close_button(_("Close")),
      bootroms_check(_("Boot _ROMs"), true)
{
    set_title(gambatte ? _("Gambatte Tests - CPU CGB C / DMG-CPU-08") : _("Acid Tests - Test SGB/GB/GBC Cores"));
    set_default_size(1180, 560);
    if (Gtk::Window *owner = S9xToolWindowsOwner())
        set_transient_for(*owner);
    dispatcher.connect(sigc::mem_fun(*this, &AcidWindow::drain));

    outer.set_border_width(6);
    status_label.set_xalign(0.0f);
    status_label.set_ellipsize(Pango::ELLIPSIZE_END);
    outer.pack_start(status_label, Gtk::PACK_SHRINK);
    outer.pack_start(progress, Gtk::PACK_SHRINK);

    find_label.set_mnemonic_widget(search_entry);
    search_entry.set_width_chars(20);
    filter_row.pack_start(find_label, Gtk::PACK_SHRINK);
    filter_row.pack_start(search_entry, Gtk::PACK_SHRINK);
    for (Gtk::Button *b : { &suites_button, &models_button, &show_button, &clear_button, &revision_button })
        filter_row.pack_start(*b, Gtk::PACK_SHRINK);
    outer.pack_start(filter_row, Gtk::PACK_SHRINK);

    view.get_selection()->set_mode(Gtk::SELECTION_SINGLE);
    list_scroll.set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
    list_scroll.set_shadow_type(Gtk::SHADOW_IN);
    list_scroll.add(view);
    middle.pack_start(list_scroll, Gtk::PACK_EXPAND_WIDGET);
    shot.set_size_request(320, 288);
    shot.add_events(Gdk::BUTTON_PRESS_MASK);
    right.pack_start(shot, Gtk::PACK_SHRINK);
    nav_row.pack_start(shot_prev, Gtk::PACK_SHRINK);
    nav_row.pack_end(shot_next, Gtk::PACK_SHRINK);
    right.pack_start(nav_row, Gtk::PACK_SHRINK);
    caption.set_editable(false);
    caption.set_cursor_visible(false);
    caption.set_can_focus(false);
    caption_scroll.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    caption_scroll.set_size_request(-1, 90);
    caption_scroll.add(caption);
    right.pack_start(caption_scroll, Gtk::PACK_EXPAND_WIDGET);
    middle.pack_start(right, Gtk::PACK_SHRINK);
    outer.pack_start(middle, Gtk::PACK_EXPAND_WIDGET);

    threads_label.set_mnemonic_widget(threads_combo);
    bottom_row.pack_start(run_button, Gtk::PACK_SHRINK);
    bottom_row.pack_start(pause_button, Gtk::PACK_SHRINK);
    bottom_row.pack_start(threads_label, Gtk::PACK_SHRINK);
    bottom_row.pack_start(threads_combo, Gtk::PACK_SHRINK);
    for (Gtk::Widget *w : std::initializer_list<Gtk::Widget *>{ &export_button, &savebase_button, &rescan_button,
                                                               &diag_button, &bootroms_check })
        bottom_row.pack_start(*w, Gtk::PACK_SHRINK);
    nrx_label.set_xalign(0.0f);
    nrx_label.set_ellipsize(Pango::ELLIPSIZE_END);
    bottom_row.pack_start(nrx_label, Gtk::PACK_EXPAND_WIDGET);
    bottom_row.pack_end(close_button, Gtk::PACK_SHRINK);
    outer.pack_start(bottom_row, Gtk::PACK_SHRINK);
    add(outer);
    pause_button.set_sensitive(false);

    // One core per hardware thread by default: the ROMs are independent.
    const int cores = AcidTests::DefaultThreadCount();
    for (int i = 1; i <= cores; ++i)
        threads_combo.append(std::to_string(i));
    threads_combo.set_active(cores - 1);
    threads = cores;

    // Boot the way File > Load Game does: through the BIOS Manager's boot
    // ROMs. Off, and greyed, when it has none to stage.
    {
        std::string dmg_path, cgb_path;
        S9xGetGBBootROM(false, dmg_boot, &dmg_path);
        S9xGetGBBootROM(true, cgb_boot, &cgb_path);
        sgb1_bios = UsableBiosPath(S9X_BIOS_SGB1);
        sgb2_bios = UsableBiosPath(S9X_BIOS_SGB2);
        sgb1_boot = UsableBiosPath(S9X_BIOS_SGB1_BOOT);
        sgb2_boot = UsableBiosPath(S9X_BIOS_SGB2_BOOT);
        auto add_desc = [&](const char *what, const std::string &path) {
            if (!path.empty())
                boot_desc += (boot_desc.empty() ? "" : ", ") + std::string(what) + " " + BaseName(path);
        };
        add_desc("DMG", dmg_path);
        add_desc("CGB", cgb_path);
        add_desc("SGB", sgb1_bios);
        add_desc("SGB2", sgb2_bios);
        const bool any = has_boot_set() && !gambatte;
        bootroms_check.set_active(any);
        bootroms_check.set_sensitive(any);
    }
    if (gambatte)
    {
        // Gambatte's references come from a CPU CGB C and a DMG-CPU-08, run
        // without a boot ROM: none of that is the user's to change.
        cgb_rev = dmg_rev = 1;
        update_revision_button();
        revision_button.set_sensitive(false);
    }
    show_nrx_state();

    acid_dir = gambatte ? FindSuiteDir("gambatte") : FindSuiteDir("acid");
    if (acid_dir.empty() && !gambatte)
        acid_dir = "acid";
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

    // Signals.
    search_entry.signal_changed().connect([this] {
        if (running || syncing)
            return;
        search = search_entry.get_text();
        apply_filter();
    });
    suites_button.signal_clicked().connect([this] {
        check_menu(suites_button, suites, suite_on, N_("All suites"));
    });
    models_button.signal_clicked().connect([this] {
        const std::vector<std::string> names(kModelNames, kModelNames + AcidTests::kModelCount);
        check_menu(models_button, names, model_on, N_("All models"));
    });
    show_button.signal_clicked().connect([this] {
        std::vector<std::string> names;
        for (int i = 0; i < (have_baseline() ? kShowCount : kShowPending + 1); i++)
            names.push_back(_(kShowNames[i]));
        check_menu(show_button, names, show_on, N_("All results"));
    });
    clear_button.signal_clicked().connect([this] {
        if (running)
            return;
        search.clear();
        std::fill(suite_on.begin(), suite_on.end(), (char)0);
        std::fill(model_on.begin(), model_on.end(), (char)0);
        std::fill(show_on.begin(), show_on.end(), (char)0);
        syncing = true;
        search_entry.set_text("");
        syncing = false;
        apply_filter();
    });
    revision_button.signal_clicked().connect([this] { revision_menu(); });
    run_button.signal_clicked().connect([this] { run_suite(); });
    pause_button.signal_clicked().connect([this] {
        if (!running)
            return;
        const bool now = !paused.load();
        paused.store(now);
        pause_button.set_label(now ? _("_Resume") : _("_Pause"));
    });
    export_button.signal_clicked().connect([this] {
        if (can_export())
            export_results();
    });
    savebase_button.signal_clicked().connect([this] {
        if (!running)
            save_baseline();
    });
    rescan_button.signal_clicked().connect([this] { start_scan(true); });
    diag_button.signal_clicked().connect([this] {
        if (!running && have_baseline())
            show_diagnosis();
    });
    shot_prev.signal_clicked().connect([this] { step_shot(-1); });
    shot_next.signal_clicked().connect([this] { step_shot(1); });
    // Clicking the frame steps on, the quickest way to blink one against the next.
    shot.signal_button_press_event().connect([this](GdkEventButton *event) {
        if (event->type == GDK_BUTTON_PRESS && event->button == 1)
            step_shot(1);
        return true;
    });
    view.get_selection()->signal_changed().connect([this] {
        auto it = view.get_selection()->get_selected();
        if (!it)
            return;
        const int test = (*it)[cols->test];
        select_shot(test);
    });
    close_button.signal_clicked().connect([this] { request_close(); });
    signal_delete_event().connect([this](GdkEventAny *) {
        request_close();
        return true;
    });
    // The run follows the emulator's Sound setting, which may change meanwhile.
    signal_focus_in_event().connect([this](GdkEventFocus *) {
        show_nrx_state();
        return false;
    });

    // The list first, so the window comes up with it filled in; the
    // baselines are a thread's worth of work behind it.
    rebuild_columns();
    apply_filter();
    if (loaded)
        start_scan(false);
    else
    {
        set_status(Format(_("Cannot load manifest: %s"), err.c_str()));
        run_button.set_sensitive(false);
        enable_filter_bar(false);
    }
    update_shot_caption();
    show_all();
}

AcidWindow::~AcidWindow()
{
    shutdown();
    if (this == s_acid)
        s_acid = nullptr;
    if (this == s_gambatte)
        s_gambatte = nullptr;
}

// Cancel a run and the scan, and wait for them. Their callbacks see `dying` and post nothing more.
void AcidWindow::shutdown()
{
    dying.store(true);
    cancelled.store(true);
    paused.store(false);
    if (run_thread.joinable())
        run_thread.join();
    stop_scan();
}

bool AcidWindow::has_boot_set() const
{
    return !dmg_boot.empty() || !cgb_boot.empty() || !sgb1_bios.empty() || !sgb2_bios.empty();
}

// A report covers whatever is shown, so it is only worth writing once every
// shown test has a verdict.
bool AcidWindow::can_export() const
{
    if (running || scanning || rows.empty())
        return false;
    for (int i : rows)
        if (!has_result(i))
            return false;
    return true;
}

void AcidWindow::update_export_button()
{
    export_button.set_sensitive(can_export());
}

void AcidWindow::show_nrx_state()
{
    if (gambatte)
        nrx_label.set_text(_("NRx2 glitches: as hardware"));
    else
        nrx_label.set_text(Settings.GBSuppressNRxGlitches ? _("NRx2 glitch suppression: enabled")
                                                          : _("NRx2 glitch suppression: disabled"));
}

// "Revision: E", or "Revision: E/08" with the DMG-CPU-08 picked.
void AcidWindow::update_revision_button()
{
    revision_button.set_label(Format(_("Re_vision: %s%s"), AcidTests::CgbRevisionName(cgb_rev),
                                     dmg_rev == 1 ? "/08" : ""));
}

void AcidWindow::set_status(const std::string &text)
{
    status_label.set_text(text);
}

void AcidWindow::set_progress(int done, int total)
{
    progress.set_fraction(total > 0 ? std::min(1.0, (double)done / total) : 0.0);
}

void AcidWindow::message(const Glib::ustring &title, const Glib::ustring &text, Gtk::MessageType type)
{
    Gtk::MessageDialog box(*this, text, false, type, Gtk::BUTTONS_OK, true);
    box.set_title(title);
    box.run();
    box.hide();
}

bool AcidWindow::question(const Glib::ustring &title, const Glib::ustring &text, Gtk::MessageType type, bool default_no)
{
    Gtk::MessageDialog box(*this, text, false, type, Gtk::BUTTONS_YES_NO, true);
    box.set_title(title);
    box.set_default_response(default_no ? Gtk::RESPONSE_NO : Gtk::RESPONSE_YES);
    const int r = box.run();
    box.hide();
    return r == Gtk::RESPONSE_YES;
}

/* ------------------------------------------------------------- baselines */

void AcidWindow::recompute_match(int test)
{
    match[test].assign(baselines.size(), AcidTests::Match::None);
    diff_px[test].assign(baselines.size(), 0);
    for (size_t b = 0; b < baselines.size(); ++b)
        match[test][b] = AcidTests::CompareToBaseline(baselines[b], tests[test], results[test].shot, diff_px[test][b]);
}

bool AcidWindow::match_is_any(int test, AcidTests::Match want) const
{
    for (AcidTests::Match m : match[test])
        if (m == want)
            return true;
    return false;
}

std::string AcidWindow::baseline_text(int test, size_t b) const
{
    const AcidTests::Match m = b < match[test].size() ? match[test][b] : AcidTests::Match::None;
    switch (m)
    {
        case AcidTests::Match::Same:    return "SAME";
        case AcidTests::Match::NoImage: return "MISSING";
        case AcidTests::Match::NoRef:   return "n/a";
        case AcidTests::Match::NoFrame: return "-";
        case AcidTests::Match::Differs: return Format("DIFF %d px", diff_px[test][b]);
        default:                        return std::string();
    }
}

/* ------------------------------------------------------------- filtering */

// Name/suite/model half of the filter, in the form the core and the report
// headers understand.
AcidTests::Filter AcidWindow::core_filter() const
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

std::string AcidWindow::filter_description() const
{
    std::string d = core_filter().Describe();
    if (!AnyOn(show_on))
        return d;
    std::string list;
    for (size_t i = 0; i < show_on.size(); ++i)
    {
        if (!show_on[i])
            continue;
        if (!list.empty())
            list += "+";
        list += kShowNames[i];
    }
    if (d == "all tests")
        return "showing " + list;
    return d + ", showing " + list;
}

// Checked entries are OR-ed, so Failed plus Differs shows both sets.
bool AcidWindow::show_status(int test) const
{
    if (!AnyOn(show_on))
        return true;
    const int s = status[test];
    const int slot = (s == kPending || s == kRunning) ? kShowPending : s;
    if (show_on[slot])
        return true;
    if (show_on[kShowDiffers] && match_is_any(test, AcidTests::Match::Differs))
        return true;
    if (show_on[kShowMissing] && match_is_any(test, AcidTests::Match::NoImage))
        return true;
    return false;
}

// The result cell and the row's colour.
void AcidWindow::set_row_status(int row, int test)
{
    const int s = status[test];
    auto r = row_at(row);
    r[cols->result] = s == kRunning ? "RUN" : s == kPending ? "" : kStatusNames[s];
    const char *color = s == kRunning ? "#b06000"
                      : s == (int)AcidTests::Status::Pass ? "#008000"
                      : (s == (int)AcidTests::Status::Fail || s == (int)AcidTests::Status::Error) ? "#c00000"
                      : s == (int)AcidTests::Status::Info ? "#0000c0" : "";
    r[cols->color] = color;
    r[cols->color_set] = color[0] != '\0';
}

void AcidWindow::set_baseline_cells(int row, int test, bool clear)
{
    auto r = row_at(row);
    for (size_t b = 0; b < baselines.size() && b < cols->base.size(); ++b)
        r[*cols->base[b]] = clear ? std::string() : baseline_text(test, b);
}

// Fixed columns, then one per baseline, then Detail. Rebuilt whenever the
// baseline folder is rescanned.
void AcidWindow::rebuild_columns()
{
    view.remove_all_columns();
    view.unset_model();
    row_iters.clear();
    cols.reset(new ListColumns(baselines.size()));
    store = Gtk::ListStore::create(*cols);

    auto add_column = [this](const Glib::ustring &title, const Gtk::TreeModelColumn<Glib::ustring> &col, int width) {
        auto cell = Gtk::manage(new Gtk::CellRendererText);
        auto column = Gtk::manage(new Gtk::TreeViewColumn(title));
        column->pack_start(*cell, true);
        column->add_attribute(cell->property_text(), col);
        column->add_attribute(cell->property_foreground(), cols->color);
        column->add_attribute(cell->property_foreground_set(), cols->color_set);
        column->set_sizing(Gtk::TREE_VIEW_COLUMN_FIXED);
        column->set_fixed_width(width);
        column->set_resizable(true);
        view.append_column(*column);
    };
    add_column("#", cols->num, 50);
    add_column(_("Test"), cols->name, 420);
    add_column(_("Model"), cols->model, 60);
    add_column(_("Result"), cols->result, 70);
    for (size_t b = 0; b < baselines.size(); b++)
        add_column(baselines[b].name, *cols->base[b], 120);
    add_column(_("Detail"), cols->detail, 280);
    view.set_fixed_height_mode(true);
    view.set_model(store);
}

void AcidWindow::populate_list()
{
    view.unset_model();
    store->clear();
    row_iters.clear();
    row_iters.reserve(rows.size());
    for (size_t row = 0; row < rows.size(); ++row)
    {
        const int i = rows[row];
        const AcidTests::Test &t = tests[i];
        auto it = store->append();
        row_iters.push_back(it);
        auto r = *it;
        r[cols->test] = i;
        r[cols->num] = std::to_string(i + 1);
        r[cols->name] = t.name;
        r[cols->model] = AcidTests::ModelName(t.model);
        set_row_status((int)row, i);
        set_baseline_cells((int)row, i, false);
        std::string det;
        if (has_result(i))
        {
            const AcidTests::Result &res = results[i];
            det = Format(_("%d frames"), res.frames) + (res.detail.empty() ? "" : "; " + res.detail);
        }
        r[cols->detail] = det;
    }
    view.set_model(store);
}

// Button captions say what is selected: the name when it is a single pick,
// otherwise a count.
void AcidWindow::update_filter_buttons()
{
    struct Bar
    {
        Gtk::Button *button;
        const char *base;
        const std::vector<char> *on;
        bool show_names;
    } bars[] = {
        { &suites_button, N_("Suites"), &suite_on, false },
        { &models_button, N_("Models"), &model_on, false },
        { &show_button,   N_("Show"),   &show_on,  true  },
    };
    for (const Bar &b : bars)
    {
        const int n = (int)std::count(b.on->begin(), b.on->end(), 1);
        std::string text = std::string(_(b.base)) + ": ";
        if (n == 0)
            text += _("all");
        else if (n == 1)
        {
            const size_t k = std::find(b.on->begin(), b.on->end(), 1) - b.on->begin();
            text += b.button == &suites_button ? suites[k]
                  : b.button == &models_button ? std::string(kModelNames[k])
                  : std::string(_(kShowNames[k]));
        }
        else
            text += std::to_string(n);
        b.button->set_use_underline(false);
        b.button->set_label(text);
    }
}

// Recompute which tests are listed and rebuild the view around them.
void AcidWindow::apply_filter()
{
    const AcidTests::Filter f = core_filter();
    rows.clear();
    row_of.assign(tests.size(), -1);
    for (size_t i = 0; i < tests.size(); ++i)
    {
        if (!f.Matches(tests[i]) || !show_status((int)i))
            continue;
        row_of[i] = (int)rows.size();
        rows.push_back((int)i);
    }
    populate_list();
    update_filter_buttons();

    const bool filtered = rows.size() != tests.size();
    run_button.set_label(filtered ? _("_Run Shown") : _("_Run All"));
    run_button.set_sensitive(!rows.empty() && !scanning);
    // Filtering can bring un-run tests into view, which takes Export away again.
    update_export_button();

    if (!running)
    {
        if (filtered)
            set_status(Format(_("%d of %d tests shown (%s)"), (int)rows.size(), (int)tests.size(),
                              filter_description().c_str()));
        else
            set_status(Format(_("%d tests loaded from %s"), (int)tests.size(), acid_dir.c_str()));
    }

    // Keep the preview on its test when it survived the filter.
    if (shown >= 0 && row_of[shown] >= 0)
        view.get_selection()->select(row_iters[row_of[shown]]);
}

// A check-list under the button that stays open while boxes are ticked. The
// first entry clears the lot.
void AcidWindow::check_menu(Gtk::Button &button, const std::vector<std::string> &items, std::vector<char> &on,
                            const char *all_text)
{
    popup.reset(new Gtk::Menu);
    auto all = Gtk::manage(new Gtk::CheckMenuItem(_(all_text)));
    all->set_active(!AnyOn(on));
    popup->append(*all);
    popup->append(*Gtk::manage(new Gtk::SeparatorMenuItem));
    std::vector<Gtk::CheckMenuItem *> boxes;
    for (size_t i = 0; i < items.size(); ++i)
    {
        auto item = Gtk::manage(new Gtk::CheckMenuItem(items[i]));
        item->set_active(on[i] != 0);
        popup->append(*item);
        boxes.push_back(item);
    }
    std::vector<char> *state = &on;   // a member: outlives the menu
    auto resync = [this, all, boxes, state] {
        syncing = true;
        all->set_active(!AnyOn(*state));
        for (size_t i = 0; i < boxes.size(); ++i)
            boxes[i]->set_active((*state)[i] != 0);
        syncing = false;
    };
    all->signal_toggled().connect([this, state, resync] {
        if (syncing)
            return;
        std::fill(state->begin(), state->end(), (char)0);
        resync();
        apply_filter();
    });
    for (size_t i = 0; i < boxes.size(); ++i)
        boxes[i]->signal_toggled().connect([this, state, i, resync] {
            if (syncing)
                return;
            (*state)[i] = !(*state)[i];
            resync();
            apply_filter();
        });
    // A click flips it in place instead of closing the menu.
    for (Gtk::CheckMenuItem *item : boxes)
        item->signal_button_release_event().connect([item](GdkEventButton *event) {
            if (event->button != 1)
                return false;
            item->set_active(!item->get_active());
            return true;
        }, false);
    all->signal_button_release_event().connect([all](GdkEventButton *event) {
        if (event->button != 1)
            return false;
        all->set_active(!all->get_active());
        return true;
    }, false);
    popup->show_all();
    popup->attach_to_widget(button);
    popup->popup_at_widget(&button, Gdk::GRAVITY_SOUTH_WEST, Gdk::GRAVITY_NORTH_WEST, nullptr);
}

// Verdicts belong to the chip they ran on, so a new pick clears them.
void AcidWindow::revision_menu()
{
    if (running || scanning)
        return;
    popup.reset(new Gtk::Menu);
    struct Item { int cmd; const char *text; bool on; } items[] = {
        { 1,  N_("Game Boy Color: CPU CGB E (default)"), cgb_rev == 0 },
        { 3,  N_("Game Boy Color: CPU CGB D"),           cgb_rev == 2 },
        { 2,  N_("Game Boy Color: CPU CGB C"),           cgb_rev == 1 },
        { 0,  nullptr, false },
        { 10, N_("Game Boy: automatic (default)"),       dmg_rev == 0 },
        { 11, N_("Game Boy: DMG-CPU-08"),                dmg_rev == 1 },
    };
    for (const Item &it : items)
    {
        if (!it.text)
        {
            popup->append(*Gtk::manage(new Gtk::SeparatorMenuItem));
            continue;
        }
        auto item = Gtk::manage(new Gtk::CheckMenuItem(_(it.text)));
        item->set_draw_as_radio(true);
        item->set_active(it.on);
        const int cmd = it.cmd;
        item->signal_activate().connect([this, cmd] {
            const int cgb = cmd >= 1 && cmd <= 3 ? cmd - 1 : cgb_rev;
            const int dmg = cmd >= 10 ? cmd - 10 : dmg_rev;
            if (cgb == cgb_rev && dmg == dmg_rev)
                return;
            cgb_rev = cgb;
            dmg_rev = dmg;
            update_revision_button();
            std::fill(status.begin(), status.end(), kPending);
            results.assign(tests.size(), AcidTests::Result());
            match.assign(tests.size(), std::vector<AcidTests::Match>());
            diff_px.assign(tests.size(), std::vector<int>());
            apply_filter();
            update_shot_caption();
            update_export_button();
            set_status(Format(_("Revision: %s. Run to test it."),
                              AcidTests::RevisionDescription(cgb_rev, dmg_rev).c_str()));
            shot.queue_draw();
        });
        popup->append(*item);
    }
    popup->show_all();
    popup->attach_to_widget(revision_button);
    popup->popup_at_widget(&revision_button, Gdk::GRAVITY_SOUTH_WEST, Gdk::GRAVITY_NORTH_WEST, nullptr);
}

/* ---------------------------------------------------------- preview pane */

// Baselines with a frame for this test, in column order.
std::vector<size_t> AcidWindow::baselines_with_frame(int test) const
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
            continue;   // nothing on disk to draw
        out.push_back(b);
    }
    return out;
}

std::vector<ShotSource> AcidWindow::shot_sources(int test) const
{
    std::vector<ShotSource> out;
    if (test < 0 || test >= (int)tests.size())
        return out;
    if (!results[test].shot.empty())
        out.push_back({ -1, _("ours") });
    for (size_t b : baselines_with_frame(test))
        out.push_back({ (int)b, baselines[b].name });
    return out;
}

// Where shot_src sits in that list, 0 when it is not in it any more.
size_t ShotPos(const std::vector<ShotSource> &src, int want)
{
    for (size_t i = 0; i < src.size(); ++i)
        if (src[i].id == want)
            return i;
    return 0;
}

bool AcidWindow::load_shot_frame(int test, const ShotSource &src, std::vector<uint8_t> &out) const
{
    if (src.id < 0)
    {
        out = results[test].shot;
        return !out.empty();
    }
    return AcidTests::LoadBaselineFrame(baselines[src.id], tests[test], out);
}

void AcidWindow::update_shot_caption()
{
    // Every baseline's verdict, whether or not it has a frame to show.
    std::string cap;
    if (shown >= 0 && shown < (int)tests.size())
    {
        const int s = status[shown];
        cap = tests[shown].name + "\n" +
              (s == kRunning ? std::string(_("running...")) : s == kPending ? std::string(_("not run yet")) : kStatusNames[s]);
        for (size_t b = 0; b < baselines.size(); ++b)
            cap += "\n" + baselines[b].name + ": " + baseline_text(shown, b);
    }
    caption.get_buffer()->set_text(cap);
    update_shot_nav();
}

// The arrows only mean anything with more than one frame to step between.
void AcidWindow::update_shot_nav()
{
    const bool on = shot_sources(shown).size() > 1;
    shot_prev.set_sensitive(on);
    shot_next.set_sensitive(on);
}

void AcidWindow::select_shot(int test)
{
    if (test == shown)
        return;
    shown = test;
    update_shot_caption();
    shot.queue_draw();
}

void AcidWindow::step_shot(int delta)
{
    const std::vector<ShotSource> src = shot_sources(shown);
    if (src.size() < 2)
        return;
    size_t pos = ShotPos(src, shot_src);
    pos = (pos + src.size() + delta) % src.size();
    shot_src = src[pos].id;
    shot.queue_draw();
    update_shot_caption();
}

// One frame at a time, named above it, with < and > stepping between them:
// the frames land on the same pixels, so a difference blinks out at you.
void AcidWindow::paint_shot(const Cairo::RefPtr<Cairo::Context> &cr, int width, int height)
{
    cr->set_source_rgb(0.0, 0.0, 0.0);
    cr->paint();

    auto draw_text = [&](const Glib::ustring &text, double grey, int y, bool center_v) {
        auto layout = shot.create_pango_layout(text);
        int tw, th;
        layout->get_pixel_size(tw, th);
        cr->set_source_rgb(grey, grey, grey);
        cr->move_to((width - tw) / 2.0, center_v ? (height - th) / 2.0 : y);
        layout->show_in_cairo_context(cr);
        return th;
    };

    const std::vector<ShotSource> src = shot_sources(shown);
    const size_t pos = ShotPos(src, shot_src);
    if (src.empty() || !load_shot_frame(shown, src[pos], frame_buf) ||
        frame_buf.size() < (size_t)AcidTests::kShotWidth * AcidTests::kShotHeight * 3)
    {
        draw_text(_("No screenshot"), 140 / 255.0, 0, true);
        return;
    }

    // Named on the image itself, with the same word as the column header.
    const int line = draw_text(src[pos].label, 230 / 255.0, 2, false);
    if (src.size() > 1)
        draw_text(Format("%d / %d", (int)pos + 1, (int)src.size()), 150 / 255.0, height - 2 - line, false);

    const int top = line + 4, bot = height - line - 4;
    const int ch = bot - top;
    int scale = std::min(width / AcidTests::kShotWidth, ch / AcidTests::kShotHeight);
    if (scale < 1)
        scale = 1;
    const int w = AcidTests::kShotWidth * scale, h = AcidTests::kShotHeight * scale;
    auto pixbuf = Gdk::Pixbuf::create_from_data(frame_buf.data(), Gdk::COLORSPACE_RGB, false, 8,
                                                AcidTests::kShotWidth, AcidTests::kShotHeight,
                                                AcidTests::kShotWidth * 3);
    cr->save();
    cr->translate((width - w) / 2, top + (ch - h) / 2);
    cr->scale(scale, scale);
    Gdk::Cairo::set_source_pixbuf(cr, pixbuf, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr->cobj()), CAIRO_FILTER_NEAREST);   // crisp pixels
    cr->paint();
    cr->restore();
}

/* ------------------------------------------------------ runner callbacks */

void AcidWindow::post(Event &&e)
{
    if (dying.load())
        return;
    bool wake;
    {
        std::lock_guard<std::mutex> lock(queue_mutex);
        wake = queue.empty();
        queue.push_back(std::move(e));
    }
    // One wake-up per batch: the main loop drains the whole queue.
    if (wake)
        dispatcher.emit();
}

void AcidWindow::drain()
{
    std::deque<Event> batch;
    {
        std::lock_guard<std::mutex> lock(queue_mutex);
        batch.swap(queue);
    }
    for (Event &e : batch)
    {
        if (dying.load())
            return;
        handle(e);
    }
}

void AcidWindow::handle(Event &e)
{
    switch (e.kind)
    {
    case Event::ScanProg:
        if (!scanning)
            return;
        set_progress(e.index, (int)tests.size());
        set_status(Format(_("Scanning baselines... %d/%d"), e.index, (int)tests.size()));
        return;
    case Event::ScanDone:
        if (scanning)
            scan_done(std::move(e.scan));
        return;
    case Event::Progress:  on_progress(e.index, e.a); return;
    case Event::Start:     on_start(e.index); return;
    case Event::Running:   on_running(e.index, e.a, e.b); return;
    case Event::Finished:  on_result(e.index, e.result); return;
    case Event::RunDone:   finish_run(e.summary); return;
    }
}

bool AcidWindow::ThunkProgress(void *user, int done, int count, const AcidTests::Test &, int, int)
{
    auto w = static_cast<AcidWindow *>(user);
    Event e;
    e.kind = Event::Progress;
    e.index = done;
    e.a = count;
    w->post(std::move(e));
    return !w->cancelled.load() && !w->dying.load();
}

void AcidWindow::ThunkStart(void *user, int run_index, const AcidTests::Test &)
{
    Event e;
    e.kind = Event::Start;
    e.index = run_index;
    static_cast<AcidWindow *>(user)->post(std::move(e));
}

void AcidWindow::ThunkRunning(void *user, int run_index, int done, int total)
{
    Event e;
    e.kind = Event::Running;
    e.index = run_index;
    e.a = done;
    e.b = total;
    static_cast<AcidWindow *>(user)->post(std::move(e));
}

void AcidWindow::ThunkResult(void *user, int run_index, const AcidTests::Test &, const AcidTests::Result &r)
{
    Event e;
    e.kind = Event::Finished;
    e.index = run_index;
    e.result = r;
    static_cast<AcidWindow *>(user)->post(std::move(e));
}

// Callbacks index the set that was handed to the runner, not the manifest.
int AcidWindow::test_of(int run_index) const
{
    return (run_index >= 0 && run_index < (int)run_map.size()) ? run_map[run_index] : -1;
}

void AcidWindow::on_progress(int done, int test_count)
{
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    std::string text = Format(_("%d/%d done, %d running on %d thread(s) — %.1fs"), done, test_count,
                              in_flight, threads, secs);
    if (paused.load())
        text += std::string(" — ") + _("PAUSED");
    set_status(text);
    set_progress(done, test_count);
}

// A worker just picked this test up: mark the row so all N in flight show at once.
void AcidWindow::on_start(int run_index)
{
    const int i = test_of(run_index);
    if (i < 0)
        return;
    status[i] = kRunning;
    ++in_flight;
    results[i] = AcidTests::Result();
    match[i].assign(baselines.size(), AcidTests::Match::None);
    const int row = row_of[i];
    if (row >= 0)
    {
        set_row_status(row, i);
        set_baseline_cells(row, i, true);
        row_at(row)[cols->detail] = "";
    }
    if (i == shown)
    {
        update_shot_caption();
        shot.queue_draw();
    }
}

// Still going: show it advancing so a long ROM doesn't look wedged.
void AcidWindow::on_running(int run_index, int frames_done, int frames_total)
{
    const int i = test_of(run_index);
    if (i < 0 || status[i] != kRunning || row_of[i] < 0)
        return;
    row_at(row_of[i])[cols->detail] = Format(_("frame %d/%d"), frames_done, frames_total);
}

void AcidWindow::on_result(int run_index, const AcidTests::Result &result)
{
    const int i = test_of(run_index);
    if (i < 0)
        return;
    if (status[i] == kRunning && in_flight > 0)
        --in_flight;
    status[i] = (int)result.status;
    results[i] = result;
    recompute_match(i);   // fills the baseline columns live during a run

    const int row = row_of[i];
    if (row >= 0)
    {
        set_row_status(row, i);
        set_baseline_cells(row, i, false);
        row_at(row)[cols->detail] = Format(_("%d frames"), result.frames) +
                                    (result.detail.empty() ? "" : "; " + result.detail);
    }

    if (shown < 0)
        select_shot(i);
    else if (i == shown)
    {
        update_shot_caption();
        shot.queue_draw();
    }
}

/* --------------------------------------------------------------- reports */

// Every test currently shown, with its verdict when it has one.
std::vector<AcidTests::ReportRow> AcidWindow::report_rows()
{
    std::vector<AcidTests::ReportRow> out;
    out.reserve(rows.size());
    for (int i : rows)
    {
        AcidTests::ReportRow row;
        row.test = &tests[i];
        row.result = has_result(i) ? &results[i] : nullptr;
        row.match = match[i];
        row.diff_px = diff_px[i];
        out.push_back(std::move(row));
    }
    return out;
}

AcidTests::ReportInfo AcidWindow::make_report_info()
{
    AcidTests::ReportInfo info;
    info.env = AcidTests::EnvOverrides();
    info.filter = filter_description();
    info.boot = boot_on ? boot_desc : "BIOS-less";
    info.suppress_nrx = nrx_on;
    info.revision = AcidTests::RevisionDescription(cgb_rev, dmg_rev);
    info.source = acid_dir;
    info.threads = threads;
    info.seconds = last_secs;
    if (have_baseline())
        info.baselines = &baselines;
    return info;
}

// Save-As for the export. The extension comes from what was typed, or from the
// filter picked, so the format always matches.
bool AcidWindow::ask_export_path(std::string &path, AcidTests::Format &fmt)
{
    Gtk::FileChooserDialog dialog(*this, _("Export results"), Gtk::FILE_CHOOSER_ACTION_SAVE);
    dialog.add_button(_("_Cancel"), Gtk::RESPONSE_CANCEL);
    dialog.add_button(_("_Save"), Gtk::RESPONSE_ACCEPT);
    const char *names[] = { N_("HTML report (*.html)"), N_("JSON (*.json)"), N_("Text (*.txt)"), N_("All files (*.*)") };
    const char *patterns[] = { "*.html", "*.json", "*.txt", "*" };
    const char *exts[] = { ".html", ".json", ".txt", ".html" };
    Glib::RefPtr<Gtk::FileFilter> filters[4];
    for (int i = 0; i < 4; i++)
    {
        filters[i] = Gtk::FileFilter::create();
        filters[i]->set_name(_(names[i]));
        filters[i]->add_pattern(patterns[i]);
        dialog.add_filter(filters[i]);
    }
    dialog.set_current_name("acid-results.html");
    if (dialog.run() != Gtk::RESPONSE_ACCEPT)
        return false;
    path = dialog.get_filename();
    int idx = 0;
    const Glib::RefPtr<Gtk::FileFilter> picked = dialog.get_filter();
    for (int i = 0; i < 4; i++)
        if (picked == filters[i])
            idx = i;
    dialog.hide();

    auto ext_of = [](const std::string &p) {
        const size_t slash = p.find_last_of('/');
        const size_t dot = p.find_last_of('.');
        return (dot == std::string::npos || (slash != std::string::npos && dot < slash)) ? std::string() : p.substr(dot);
    };
    std::string ext = ext_of(path);
    const bool known = !strcasecmp(ext.c_str(), ".html") || !strcasecmp(ext.c_str(), ".htm") ||
                       !strcasecmp(ext.c_str(), ".json") || !strcasecmp(ext.c_str(), ".txt");
    if (!known)
    {
        path += exts[idx];
        ext = exts[idx];
    }
    fmt = !strcasecmp(ext.c_str(), ".json") ? AcidTests::Format::Json
        : !strcasecmp(ext.c_str(), ".txt")  ? AcidTests::Format::Text
        : AcidTests::Format::Html;

    if (IsFile(path) &&
        !question(_("Export results"), _("That file already exists. Overwrite it?"), Gtk::MESSAGE_QUESTION, false))
        return false;
    return true;
}

void AcidWindow::export_results()
{
    std::string path;
    AcidTests::Format fmt = AcidTests::Format::Html;
    if (!ask_export_path(path, fmt))
        return;

    const std::string doc = AcidTests::RenderReport(fmt, report_rows(), make_report_info());
    FILE *f = fopen(path.c_str(), "wb");
    bool ok = f != nullptr;
    if (f)
    {
        ok = fwrite(doc.data(), 1, doc.size(), f) == doc.size();
        fclose(f);
    }
    if (ok)
        set_status(Format(_("Exported %d test(s) to %s"), (int)rows.size(), path.c_str()));
    else
        message(_("Export results"), _("Could not write that file."), Gtk::MESSAGE_ERROR);
}

void AcidWindow::save_baseline()
{
    // A folder made under baseline/ is picked up as a column on the next scan.
    Gtk::FileChooserDialog dialog(*this, _("Save the captured frames as a baseline in a new folder under acid/baseline:"),
                                  Gtk::FILE_CHOOSER_ACTION_SELECT_FOLDER);
    dialog.add_button(_("_Cancel"), Gtk::RESPONSE_CANCEL);
    dialog.add_button(_("_Select"), Gtk::RESPONSE_ACCEPT);
    dialog.set_create_folders(true);
    const std::string root = AcidTests::BaselinePath(acid_dir, "");
    if (IsDir(root))
        dialog.set_current_folder(root);
    if (dialog.run() != Gtk::RESPONSE_ACCEPT)
        return;
    const std::string dir = dialog.get_filename();
    dialog.hide();
    if (dir.empty())
        return;

    const std::vector<AcidTests::ReportRow> report = report_rows();
    // Saving into a folder that already holds frames replaces them, and the
    // index goes with them even for tests this save does not cover.
    const AcidTests::BaselineClash clash = AcidTests::CheckBaseline(dir.c_str(), report);
    if (clash.Any())
    {
        std::string msg = std::string(_("Baseline already exists, override?")) + "\n\n" + dir + "\n";
        if (clash.images)
            msg += Format(_("Replaces %d frame(s). "), clash.images);
        if (clash.index)
        {
            std::string who = clash.title;
            if (!clash.created.empty())
                who += who.empty() ? clash.created : ", " + clash.created;
            msg += who.empty() ? std::string(_("Replaces the existing index."))
                               : Format(_("Replaces the existing index (%s)."), who.c_str());
        }
        if (!question(_("Save baseline"), msg, Gtk::MESSAGE_WARNING, true))
            return;
    }

    std::string err;
    const int n = AcidTests::WriteBaseline(dir.c_str(), report, make_report_info(), err);
    if (n < 0)
    {
        message(_("Save baseline"), err, Gtk::MESSAGE_ERROR);
        return;
    }
    const std::string line = Format(_("Saved %d frame(s) to %s"), n, dir.c_str());
    set_status(line);
    message(_("Save baseline"), _("Test baseline saved!"), Gtk::MESSAGE_INFO);
    // Saved under baseline/? Then it is a column now. The scan puts this line back when it lands.
    scan_status = line;
    start_scan(false);
}

// Test Diagnosis: how the shown tests came out against every baseline. Picking
// one shows its frame in the preview.
void AcidWindow::show_diagnosis()
{
    Gtk::Dialog dialog(_("Test Diagnosis"), *this, true);
    dialog.set_default_size(720, 400);
    auto area = dialog.get_content_area();
    area->set_spacing(6);
    area->set_border_width(6);
    Gtk::Label head(Format(_("%d of %d tests, against %d baseline(s).\nPick one to show its frame in the preview."),
                           (int)rows.size(), (int)tests.size(), (int)baselines.size()));
    head.set_xalign(0.0f);
    area->pack_start(head, Gtk::PACK_SHRINK);

    struct DiagColumns : Gtk::TreeModelColumnRecord
    {
        Gtk::TreeModelColumn<Glib::ustring> name, emulator;
        Gtk::TreeModelColumn<int> same, differ, missing, na, pending, frames;
        DiagColumns()
        {
            add(name);
            add(same);
            add(differ);
            add(missing);
            add(na);
            add(pending);
            add(frames);
            add(emulator);
        }
    } dc;
    auto dstore = Gtk::ListStore::create(dc);
    Gtk::TreeView list(dstore);
    list.append_column(_("Baseline"), dc.name);
    list.append_column(_("Same"), dc.same);
    list.append_column(_("Differ"), dc.differ);
    list.append_column(_("Missing"), dc.missing);
    list.append_column("n/a", dc.na);
    list.append_column(_("Not run"), dc.pending);
    list.append_column(_("Frames"), dc.frames);
    list.append_column(_("Emulator"), dc.emulator);
    list.set_grid_lines(Gtk::TREE_VIEW_GRID_LINES_BOTH);
    for (size_t b = 0; b < baselines.size(); ++b)
    {
        int n[5] = { 0, 0, 0, 0, 0 };   // same, differ, missing, n/a, pending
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
        auto r = *dstore->append();
        r[dc.name] = baselines[b].name;
        r[dc.same] = n[0];
        r[dc.differ] = n[1];
        r[dc.missing] = n[2];
        r[dc.na] = n[3];
        r[dc.pending] = n[4];
        // Frames it actually holds for the shown tests.
        r[dc.frames] = n[0] + n[1] + n[4];
        r[dc.emulator] = baselines[b].title;
    }
    if (shot_src >= 0 && shot_src < (int)baselines.size())
        list.get_selection()->select(Gtk::TreeModel::Path(std::to_string(shot_src)));
    Gtk::ScrolledWindow scroll;
    scroll.set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
    scroll.set_shadow_type(Gtk::SHADOW_IN);
    scroll.add(list);
    area->pack_start(scroll, Gtk::PACK_EXPAND_WIDGET);
    dialog.add_button(_("Close"), Gtk::RESPONSE_CLOSE);
    list.signal_row_activated().connect([&](const Gtk::TreeModel::Path &path, Gtk::TreeViewColumn *) {
        shot_src = path[0];
        dialog.response(Gtk::RESPONSE_OK);
    });
    dialog.show_all();
    const int r = dialog.run();
    // Whatever is selected on the way out is what the preview shows.
    if (r != Gtk::RESPONSE_OK)
    {
        auto sel = list.get_selection()->get_selected();
        if (sel)
            shot_src = dstore->get_path(sel)[0];
    }
    dialog.hide();
    shot.queue_draw();
    update_shot_caption();
}

/* ------------------------------------------------------ the baseline scan */

// Diff every test against every folder under baseline/: thousands of files,
// so not on the main loop.
void AcidWindow::scan_thread_main(ScanResult *raw)
{
    std::unique_ptr<ScanResult> out(raw);
    out->baselines = AcidTests::DiscoverBaselines(acid_dir.c_str());
    // The Gambatte pack's baseline/default/ holds the pictures its tests check
    // against, not a screenshot per test: no column for it.
    if (gambatte)
        out->baselines.erase(std::remove_if(out->baselines.begin(), out->baselines.end(),
                                            [](const AcidTests::Baseline &b) { return b.name == AcidTests::kDefaultBaseline; }),
                             out->baselines.end());
    const size_t n = tests.size(), nb = out->baselines.size();
    out->match.assign(n, std::vector<AcidTests::Match>(nb, AcidTests::Match::None));
    out->diff_px.assign(n, std::vector<int>(nb, 0));
    for (size_t i = 0; i < n; ++i)
    {
        if (scan_abort.load())
            break;
        for (size_t b = 0; b < nb; ++b)
            out->match[i][b] = AcidTests::CompareToBaseline(out->baselines[b], tests[i], results[i].shot, out->diff_px[i][b]);
        if ((i & 15) == 15)
        {
            Event e;
            e.kind = Event::ScanProg;
            e.index = (int)(i + 1);
            post(std::move(e));
        }
    }
    // Aborted means the window is closing and will never read this.
    if (scan_abort.load())
        return;
    Event e;
    e.kind = Event::ScanDone;
    e.scan = std::move(out);
    post(std::move(e));
}

// Kick one off. The buttons that would move the ground under it wait.
void AcidWindow::start_scan(bool announce)
{
    if (running || scanning)
        return;
    if (scan_thread.joinable())
        scan_thread.join();
    scanning = true;
    scan_announce = announce;
    scan_abort.store(false);
    for (Gtk::Button *b : { &run_button, &savebase_button, &rescan_button, &diag_button })
        b->set_sensitive(false);
    update_export_button();
    set_progress(0, (int)tests.size());
    set_status(_("Scanning baselines..."));
    scan_thread = std::thread(&AcidWindow::scan_thread_main, this, new ScanResult);
}

// The worker is gone before the state it reads is.
void AcidWindow::stop_scan()
{
    if (!scan_thread.joinable())
        return;
    scan_abort.store(true);
    scan_thread.join();
}

void AcidWindow::scan_done(std::unique_ptr<ScanResult> res)
{
    baselines.swap(res->baselines);
    match.swap(res->match);
    diff_px.swap(res->diff_px);
    if (scan_thread.joinable())
        scan_thread.join();
    scanning = false;

    if (!have_baseline())
    {
        // Those two only make sense while a baseline does; left set they would
        // go on hiding rows with nothing to explain why.
        show_on[kShowDiffers] = 0;
        show_on[kShowMissing] = 0;
    }
    rebuild_columns();
    apply_filter();   // re-enables Run and Export
    shot.queue_draw();
    update_shot_caption();
    for (Gtk::Button *b : { &savebase_button, &rescan_button, &diag_button })
        b->set_sensitive(true);
    set_progress(0, 1);

    // Whatever asked for the scan has the last word on the status line.
    if (!scan_status.empty())
    {
        set_status(scan_status);
        scan_status.clear();
        return;
    }
    if (!scan_announce)
        return;

    if (!have_baseline())
    {
        set_status(Format(_("No baselines in %s"), AcidTests::BaselinePath(acid_dir, "").c_str()));
        return;
    }
    std::string names;
    const size_t show = baselines.size() < 5 ? baselines.size() : 5;
    for (size_t b = 0; b < show; ++b)
    {
        if (b)
            names += ", ";
        names += baselines[b].name;
    }
    if (baselines.size() > show)
        names += Format(_(" and %d more"), (int)(baselines.size() - show));
    set_status(Format(_("%d baseline(s): %s"), (int)baselines.size(), names.c_str()));
}

/* --------------------------------------------------------------- the run */

void AcidWindow::enable_filter_bar(bool on)
{
    // Export is not in here: it follows whether a full set of results is shown.
    for (Gtk::Widget *w : std::initializer_list<Gtk::Widget *>{ &search_entry, &suites_button, &models_button,
                                                               &show_button, &clear_button, &revision_button,
                                                               &savebase_button, &rescan_button, &diag_button })
        w->set_sensitive(on);
    // The box stays off when the BIOS Manager has no boot ROM to offer.
    bootroms_check.set_sensitive(on && has_boot_set() && !gambatte);
    if (gambatte)
        revision_button.set_sensitive(false);
    update_export_button();
}

void AcidWindow::run_suite()
{
    if (running || rows.empty())
        return;

    // Only what is shown runs; verdicts outside the set are left alone so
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
        set_row_status(row_of[i], i);
        set_baseline_cells(row_of[i], i, true);
        row_at(row_of[i])[cols->detail] = "";
    }

    running = true;
    cancelled.store(false);
    in_flight = 0;
    shown = -1;
    paused.store(false);
    pause_button.set_label(_("_Pause"));
    run_button.set_sensitive(false);
    threads_combo.set_sensitive(false);
    pause_button.set_sensitive(true);
    enable_filter_bar(false);
    set_progress(0, (int)subset.size());
    update_shot_caption();
    shot.queue_draw();

    const int sel = threads_combo.get_active_row_number();
    threads = sel < 0 ? 1 : sel + 1;
    boot_on = bootroms_check.get_active() && !gambatte;
    nrx_on = Settings.GBSuppressNRxGlitches != FALSE && !gambatte;
    show_nrx_state();
    started = std::chrono::steady_clock::now();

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
        opts.sgb_child = SelfExePath();
    }
    opts.suppress_nrx = nrx_on;
    opts.cgb_rev = cgb_rev;
    opts.dmg_rev = dmg_rev;
    opts.progress = ThunkProgress;
    opts.on_result = ThunkResult;
    opts.on_start = ThunkStart;
    opts.on_running = ThunkRunning;
    opts.user = this;
    opts.threads = threads;
    opts.pause = &paused;
    opts.report = nullptr;   // finish_run writes it, with the filter described
    // Failing frames land in <acid dir>/_failures to be diffed against the reference.
    opts.dump_failures = true;

    // Off the main loop, so the emulator keeps running beside the suite.
    run_tests = std::move(subset);
    run_thread = std::thread([this, opts]() {
        Event e;
        e.kind = Event::RunDone;
        e.summary = AcidTests::RunTests(run_tests, opts);
        post(std::move(e));
    });
}

// The run's thread has ended: settle the rows, write the report, and close
// if Close was pressed mid-run.
void AcidWindow::finish_run(const AcidTests::Summary &sum)
{
    if (run_thread.joinable())
        run_thread.join();

    // Cancelling drops whatever the workers were holding: those rows go back to pending.
    for (int i : run_map)
    {
        if (status[i] != kRunning)
            continue;
        status[i] = kPending;
        if (row_of[i] >= 0)
            set_row_status(row_of[i], i);
    }
    in_flight = 0;
    last_secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    running = false;

    const std::string report = acid_dir + "/results.txt";
    std::string err;
    const bool wrote = AcidTests::WriteReport(report.c_str(), AcidTests::Format::Text, report_rows(),
                                              make_report_info(), err);

    // Informational tests have no reference image to match, so they count as passing.
    const int ok = sum.passed + sum.info;
    std::string text;
    if (sum.cancelled)
        text = Format(_("Cancelled: %d/%d passed so far (%d failed, %d info, %d errors)"),
                      ok, sum.total, sum.failed, sum.info, sum.errors);
    else
    {
        text = Format(_("Done in %.1fs on %d thread(s), %s, %s, NRx2 suppression %s: %d/%d passed (%d failed, %d info, %d errors)"),
                      last_secs, threads, boot_on ? _("boot ROMs") : _("BIOS-less"),
                      AcidTests::RevisionDescription(cgb_rev, dmg_rev).c_str(),
                      nrx_on ? _("on") : _("off"), ok, sum.total, sum.failed, sum.info, sum.errors);
        if (wrote)
            text += std::string(" — ") + _("results.txt written");
    }
    set_status(text);
    set_progress(1, 1);
    threads_combo.set_sensitive(true);
    pause_button.set_sensitive(false);
    pause_button.set_label(_("_Pause"));
    enable_filter_bar(true);
    update_shot_caption();

    // A by-result or by-baseline filter now hides or reveals rows the run just changed.
    if (AnyOn(show_on) && !close_when_done)
    {
        apply_filter();
        set_status(text);
    }
    else
        run_button.set_sensitive(true);

    // Close pressed mid-run: the workers are joined now, so it is safe.
    if (close_when_done)
        close_now();
}

/* ----------------------------------------------------------------- close */

void AcidWindow::request_close()
{
    if (running)
    {
        // Stop the pool first: closing out from under the workers would leave
        // them writing to a freed window.
        close_when_done = true;
        cancelled.store(true);
        paused.store(false);   // let paused workers see it
        set_status(_("Stopping..."));
        return;
    }
    close_now();
}

void AcidWindow::close_now()
{
    hide();
    AcidWindow *self = this;
    Glib::signal_idle().connect_once([self] { delete self; });
}

// The program is ending: no run may outlive the emulator's globals.
void AbandonAll()
{
    for (AcidWindow *w : { s_acid, s_gambatte })
        if (w)
            w->shutdown();
}

} // namespace

bool S9xAcidTestsPackPresent(bool gambatte)
{
    return SuitePackAvailable(FindSuiteDir(gambatte ? "gambatte" : "acid"));
}

void S9xShowAcidTestsWindow(bool gambatte)
{
    static bool exit_hooked = false;
    if (!exit_hooked)
    {
        exit_hooked = true;
        atexit(AbandonAll);
    }
    AcidWindow *&w = gambatte ? s_gambatte : s_acid;
    if (!w)
        w = new AcidWindow(gambatte);
    w->present();
}
