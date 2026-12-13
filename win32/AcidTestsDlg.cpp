// Tests > Acid Tests — GB Emulator Shootout runner (see sgb/acid.h).
// Modal dialog. The tests are independent ROMs, so the runner keeps one
// emulator core busy per worker thread, each picking up the next test as it
// finishes; the Threads box picks how many and defaults to the machine's
// core count. Rows show RUN while a worker holds them. Start, result and
// progress callbacks all arrive on this thread, which pumps messages so the
// list stays live and Cancel works.
//
// The filter bar narrows the list the way the shootout's --test/--model
// flags do, plus a by-result filter for re-running failures; Run covers
// whatever is shown, and Export writes that same set as .txt/.json/.html.
//
// Diffing every test against every baseline is thousands of files, so it
// runs on its own thread behind the progress bar: the dialog is up and
// usable first, and the baseline columns arrive when they are ready.

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <tchar.h>
#include <stdio.h>
#include <algorithm>
#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include "AcidTestsDlg.h"
#include "wsnes9x.h"
#include "rsrc/resource.h"
#include "../snes9x.h"
#include "../memmap.h"
#include "../biosmanager.h"
#include "../sgb/acid.h"
#include "../sgb/acid_report.h"
#include "../sgb/acid_baseline.h"
#include "wlocale.h"

extern HINSTANCE g_hInst;

namespace {

// Filter menu entries for the two fixed lists.
const char *kModelNames[]  = { "DMG", "CGB", "SGB", "SGB2" };
const char *kStatusNames[] = { "PASS", "FAIL", "INFO", "ERROR" };
// Slots 0-3 line up with Status; the rest are the runner's own states.
const char *kShowNames[]   = { "Passed", "Failed", "Informational", "Errors",
                               "Not run", "Differs from baseline",
                               "Missing from baseline" };
constexpr int kShowCount   = 7;
constexpr int kShowPending = 4;
constexpr int kShowDiffers = 5;
constexpr int kShowMissing = 6;

// Fixed list columns; one per baseline follows, then Detail last.
enum { kColNum, kColTest, kColModel, kColResult, kColBaseline };

// Posted by the baseline scan thread: how far it has got, then the tables.
constexpr UINT WM_ACID_SCANPROG = WM_APP + 20;
constexpr UINT WM_ACID_SCANDONE = WM_APP + 21;
// The run's thread hands each runner callback to the UI thread (sent), and
// its Summary when the run ends (posted).
constexpr UINT WM_ACID_RUNCALL  = WM_APP + 22;
constexpr UINT WM_ACID_RUNDONE  = WM_APP + 23;

// The one open dialog; it is modeless so the emulator keeps running.
HWND s_hAcidDlg = NULL;
HWND s_hGbtDlg  = NULL;   // the Gambatte Tests window

// One scan's output. Built on the worker, adopted by the dialog thread.
struct ScanResult
{
	std::vector<AcidTests::Baseline>           baselines;
	std::vector<std::vector<AcidTests::Match>> match;
	std::vector<std::vector<int>>              diff_px;
};

struct AcidDlgState
{
	std::vector<AcidTests::Test> tests;
	// kPending / kRunning, else (int)AcidTests::Status
	std::vector<int>  status;
	// Verdict per test, including the captured frame. Meaningful once the
	// matching status is no longer pending/running.
	std::vector<AcidTests::Result> results;
	std::string       acid_dir;

	// Every folder under acid/baseline/, one list column each, and how each
	// test came out against each of them - indexed [test][baseline].
	std::vector<AcidTests::Baseline>           baselines;
	std::vector<std::vector<AcidTests::Match>> match;
	std::vector<std::vector<int>>              diff_px;
	int col_detail = kColBaseline;   // shifts right as baselines are found

	// Filter state. An all-clear vector means "no restriction".
	std::string              search;
	std::vector<std::string> suites;    // manifest order
	std::vector<char>        suite_on;
	std::vector<char>        model_on;  // DMG / CGB / SGB
	std::vector<char>        show_on;   // pass / fail / info / error / not run

	std::vector<int>  rows;     // list row -> test index
	std::vector<int>  row_of;   // test index -> list row, -1 when hidden
	std::vector<int>  run_map;  // index handed to the callbacks -> test index

	HWND hDlg = NULL, hList = NULL, hProg = NULL, hStat = NULL, hThreads = NULL;
	HWND hShot = NULL, hShotCap = NULL, hPause = NULL, hSearch = NULL;
	bool running   = false;
	bool cancelled = false;
	bool close_when_done = false;   // Close pressed mid-run
	std::atomic<bool> paused{false};

	// The baseline scan. It reads tests and captured frames and writes only
	// its own tables, so it needs no lock - a run, the one thing that
	// rewrites those, cannot start while it is going.
	std::thread       scan_thread;
	std::atomic<bool> scan_abort{false};
	bool        scanning = false;
	bool        scan_announce = false;   // Rescan says what it found
	std::string scan_status;             // status line to restore afterwards

	int  threads   = 1;
	int  in_flight = 0;   // tests currently held by a worker
	int  shown     = -1;  // test the preview pane is showing
	// Which frame of that test the pane is on: -1 is ours, 0+ indexes
	// baselines. Kept across rows so flipping down the list stays on the
	// same source.
	int  shot_src  = -1;
	DWORD started  = 0;   // GetTickCount at the start of the run
	double last_secs = 0.0;   // wall clock of the last finished run

	// The boot ROMs File -> Load Game would stage, from the BIOS Manager;
	// empty when none is assigned or the boot animation is off.
	std::vector<uint8_t> dmg_boot, cgb_boot;
	// SGB tests boot the BIOS Manager's Super Game Boy BIOSes in a child
	// copy of this exe (acidsgb.h); empty when the slot is unusable.
	std::string sgb1_bios, sgb2_bios, sgb1_boot, sgb2_boot;
	std::string boot_desc;      // "DMG dmg_boot.bin, CGB cgb_boot.bin, SGB sgb.sfc"
	bool        boot_on = false;   // the Boot ROMs box as of the last run
	bool        nrx_on  = false;   // NRx2 glitch suppression as of the last run
	// Chip revision the run uses (RunOptions numbering): CGB 0 = CPU CGB E,
	// 1 = C, 2 = D; DMG 0 = automatic, 1 = DMG-CPU-08. Per session.
	int         cgb_rev = 0;
	int         dmg_rev = 0;
	// The Gambatte Tests window: its own pack, revision C/08, BIOS-less.
	bool        gambatte = false;

	// The run executes off the UI thread so the emulator keeps going.
	std::thread       run_thread;
	std::vector<AcidTests::Test> run_tests;   // what it runs; outlives the thread
	std::atomic<bool> run_live{false};
	std::atomic<bool> dying{false};           // dialog being destroyed mid-run
};

// One runner callback, carried to the UI thread by WM_ACID_RUNCALL.
struct RunCall
{
	enum Kind { Progress, Start, Running, Finished } kind;
	int index = 0, a = 0, b = 0;
	const AcidTests::Test   *test   = nullptr;
	const AcidTests::Result *result = nullptr;
	bool ret = true;
};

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

// Whether the Boot ROMs box has anything to boot through.
bool HasBootSet(const AcidDlgState *st)
{
	return !st->dmg_boot.empty() || !st->cgb_boot.empty() ||
	       !st->sgb1_bios.empty() || !st->sgb2_bios.empty();
}

// This exe, UTF-8: SGB tests run in a child copy of it.
std::string SelfExePath()
{
	wchar_t path[MAX_PATH * 4];
	const DWORD n = GetModuleFileNameW(NULL, path, sizeof path / sizeof path[0]);
	return (n && n < sizeof path / sizeof path[0]) ? std::string(WideToUtf8(path)) : std::string();
}

constexpr int kPending = -1;
constexpr int kRunning = -2;

AcidDlgState *GetState(HWND hDlg)
{
	return (AcidDlgState *)GetWindowLongPtr(hDlg, DWLP_USER);
}

// The pack unpacks next to the exe; also accept one or two levels up so a
// build tree finds the copy at the repo root. Empty when it is not there.
// A suite's folder: tests\<name> next to the exe, or one or two levels up
// (a build tree). Acid also answers at its old place, <exe>\acid.
std::string FindSuiteDir(const char *name)
{
	char exe[MAX_PATH];
	if (!GetModuleFileNameA(NULL, exe, MAX_PATH)) return std::string();
	std::string dir(exe);
	const size_t slash = dir.find_last_of("\\/");
	if (slash == std::string::npos) return std::string();
	dir.resize(slash);
	const std::string n(name);
	std::vector<std::string> cands = { "\\tests\\" + n, "\\..\\tests\\" + n, "\\..\\..\\tests\\" + n };
	if (n == "acid")
		cands.insert(cands.end(), { "\\acid", "\\..\\acid", "\\..\\..\\acid" });
	for (const std::string &cand : cands)
	{
		const std::string p = dir + cand;
		if (GetFileAttributesA((p + "\\manifest.txt").c_str()) != INVALID_FILE_ATTRIBUTES) return p;
	}
	return std::string();
}

std::string FindAcidDir()
{
	return FindSuiteDir("acid");
}

std::string ResolveAcidDir()
{
	const std::string found = FindAcidDir();
	return found.empty() ? std::string("acid") : found;
}

void SetItemText(HWND hList, int row, int col, const char *text)
{
	Utf8ToWide wtext(text);
	LVITEM lvi = {};
	lvi.iSubItem = col;
	lvi.pszText  = (LPTSTR)(const TCHAR *)wtext;
	SendMessage(hList, LVM_SETITEMTEXT, row, (LPARAM)&lvi);
}

void SetCtrlText(HWND ctrl, const char *text)
{
	Utf8ToWide wtext(text);
	SetWindowText(ctrl, wtext);
}

// The run follows the emulator's Sound setting. That dialog is modeless, so
// this is re-read on activation and at each run.
void ShowNrxState(AcidDlgState *st)
{
	if (st->gambatte)
	{
		SetCtrlText(GetDlgItem(st->hDlg, IDC_ACID_NRX), "NRx2 glitches: as hardware");
		return;
	}
	SetCtrlText(GetDlgItem(st->hDlg, IDC_ACID_NRX),
	            Settings.GBSuppressNRxGlitches ? "NRx2 glitch suppression: enabled"
	                                           : "NRx2 glitch suppression: disabled");
}

// "Revision: E", or "Revision: E/08" with the DMG-CPU-08 picked.
void UpdateRevisionButton(AcidDlgState *st)
{
	char buf[48];
	snprintf(buf, sizeof buf, "Re&vision: %s%s", AcidTests::CgbRevisionName(st->cgb_rev),
	         st->dmg_rev == 1 ? "/08" : "");
	SetCtrlText(GetDlgItem(st->hDlg, IDC_ACID_REVISION), buf);
}

bool AnyOn(const std::vector<char> &v)
{
	return std::find(v.begin(), v.end(), 1) != v.end();
}

// True once a test has a verdict to show or export.
bool HasResult(const AcidDlgState *st, int test)
{
	return st->status[test] >= 0;
}

bool HaveBaseline(const AcidDlgState *st)
{
	return !st->baselines.empty();
}

// A report covers whatever is shown, so it is only worth writing once every
// shown test has a verdict. A part-finished set would export as mostly
// SKIP.
bool CanExport(const AcidDlgState *st)
{
	if (st->running || st->scanning || st->rows.empty()) return false;
	for (int i : st->rows)
		if (!HasResult(st, i)) return false;
	return true;
}

void UpdateExportButton(AcidDlgState *st)
{
	EnableWindow(GetDlgItem(st->hDlg, IDC_ACID_EXPORT), CanExport(st));
}

// Re-diff one test against every baseline.
void RecomputeMatch(AcidDlgState *st, int test)
{
	st->match[test].assign(st->baselines.size(), AcidTests::Match::None);
	st->diff_px[test].assign(st->baselines.size(), 0);
	for (size_t b = 0; b < st->baselines.size(); ++b)
		st->match[test][b] = AcidTests::CompareToBaseline(
			st->baselines[b], st->tests[test], st->results[test].shot,
			st->diff_px[test][b]);
}

// True when any baseline says so - what the Show filter asks.
bool MatchIsAny(const AcidDlgState *st, int test, AcidTests::Match want)
{
	for (AcidTests::Match m : st->match[test])
		if (m == want) return true;
	return false;
}

void BaselineText(const AcidDlgState *st, int test, size_t b, char *buf, size_t n)
{
	const AcidTests::Match m = b < st->match[test].size()
	                           ? st->match[test][b] : AcidTests::Match::None;
	switch (m)
	{
		case AcidTests::Match::Same:    snprintf(buf, n, "SAME");    break;
		case AcidTests::Match::NoImage: snprintf(buf, n, "MISSING"); break;
		case AcidTests::Match::NoRef:   snprintf(buf, n, "n/a");     break;
		case AcidTests::Match::NoFrame: snprintf(buf, n, "-");       break;
		case AcidTests::Match::Differs:
			snprintf(buf, n, "DIFF %d px", st->diff_px[test][b]);    break;
		default: buf[0] = 0;
	}
}

// Fill or clear every baseline cell on one row.
void SetBaselineCells(AcidDlgState *st, int row, int test, bool clear)
{
	char buf[64];
	for (size_t b = 0; b < st->baselines.size(); ++b)
	{
		if (clear) buf[0] = 0;
		else       BaselineText(st, test, b, buf, sizeof buf);
		SetItemText(st->hList, row, kColBaseline + (int)b, buf);
	}
}

/*--------------------------------------------------------------------------
  Filtering
--------------------------------------------------------------------------*/

// Name/suite/model half of the filter, in the form the core and the report
// headers understand.
AcidTests::Filter CoreFilter(const AcidDlgState *st)
{
	AcidTests::Filter f;
	f.text = st->search;
	for (size_t i = 0; i < st->suites.size(); ++i)
		if (st->suite_on[i]) f.suites.push_back(st->suites[i]);
	for (int i = 0; i < AcidTests::kModelCount; ++i)
		if (st->model_on[i]) f.models |= AcidTests::ModelBit((AcidTests::Model)i);
	return f;
}

std::string FilterDescription(const AcidDlgState *st)
{
	std::string d = CoreFilter(st).Describe();
	if (!AnyOn(st->show_on)) return d;
	std::string list;
	for (size_t i = 0; i < st->show_on.size(); ++i)
	{
		if (!st->show_on[i]) continue;
		if (!list.empty()) list += "+";
		list += kShowNames[i];
	}
	if (d == "all tests") return "showing " + list;
	return d + ", showing " + list;
}

// Checked entries are OR-ed, so Failed plus Differs shows both sets.
bool ShowStatus(const AcidDlgState *st, int test)
{
	if (!AnyOn(st->show_on)) return true;
	const int s = st->status[test];
	const int slot = (s == kPending || s == kRunning) ? kShowPending : s;
	if (st->show_on[slot]) return true;
	if (st->show_on[kShowDiffers] &&
	    MatchIsAny(st, test, AcidTests::Match::Differs)) return true;
	if (st->show_on[kShowMissing] &&
	    MatchIsAny(st, test, AcidTests::Match::NoImage)) return true;
	return false;
}

void InsertCol(AcidDlgState *st, int idx, const char *name, int width)
{
	Utf8ToWide wname(name);
	LVCOLUMN lvc = {};
	lvc.mask    = LVCF_TEXT | LVCF_WIDTH;
	lvc.pszText = (LPTSTR)(const TCHAR *)wname;
	lvc.cx      = width;
	ListView_InsertColumn(st->hList, idx, &lvc);
}

// Fixed columns, then one per baseline, then Detail. Rebuilt whenever the
// baseline folder is rescanned.
void RebuildColumns(AcidDlgState *st)
{
	while (ListView_DeleteColumn(st->hList, 0)) {}
	struct { const char *name; int width; } fixed[] = {
		{ "#",      34 },
		{ "Test",  330 },
		{ "Model",  44 },
		{ "Result", 50 },
	};
	int col = 0;
	for (const auto &f : fixed) InsertCol(st, col++, f.name, f.width);
	for (const AcidTests::Baseline &b : st->baselines)
		InsertCol(st, col++, b.name.c_str(), 88);
	st->col_detail = col;
	InsertCol(st, col, "Detail", 200);
}

void PopulateList(AcidDlgState *st)
{
	SetWindowRedraw(st->hList, FALSE);
	ListView_DeleteAllItems(st->hList);
	char buf[288];
	for (size_t row = 0; row < st->rows.size(); ++row)
	{
		const int i = st->rows[row];
		const AcidTests::Test &t = st->tests[i];
		LVITEM lvi = {};
		lvi.mask    = LVIF_TEXT;
		lvi.iItem   = (int)row;
		snprintf(buf, sizeof buf, "%d", i + 1);
		Utf8ToWide wnum(buf);
		lvi.pszText = (LPTSTR)(const TCHAR *)wnum;
		ListView_InsertItem(st->hList, &lvi);
		SetItemText(st->hList, (int)row, kColTest, t.name.c_str());
		SetItemText(st->hList, (int)row, kColModel, AcidTests::ModelName(t.model));

		const int s = st->status[i];
		SetItemText(st->hList, (int)row, kColResult,
		            s == kRunning ? "RUN" : s == kPending ? "" : kStatusNames[s]);
		SetBaselineCells(st, (int)row, i, false);
		buf[0] = 0;
		if (HasResult(st, i))
		{
			const AcidTests::Result &r = st->results[i];
			snprintf(buf, sizeof buf, "%d frames%s%s", r.frames,
			         r.detail.empty() ? "" : "; ", r.detail.c_str());
		}
		SetItemText(st->hList, (int)row, st->col_detail, buf);
	}
	SetWindowRedraw(st->hList, TRUE);
}

// Button captions say what is selected: the name when it is a single pick,
// otherwise a count.
void UpdateFilterButtons(AcidDlgState *st)
{
	struct { int id; const char *base; const std::vector<char> *on;
	         const char *const *names; } bars[] = {
		{ IDC_ACID_SUITES, "Suites", &st->suite_on, nullptr },
		{ IDC_ACID_MODELS, "Models", &st->model_on, kModelNames },
		{ IDC_ACID_SHOW,   "Show",   &st->show_on,  kShowNames  },
	};
	char buf[128];
	for (const auto &b : bars)
	{
		const int n = (int)std::count(b.on->begin(), b.on->end(), 1);
		if (n == 0)
			snprintf(buf, sizeof buf, "%s: all", b.base);
		else if (n == 1)
		{
			const size_t k = std::find(b.on->begin(), b.on->end(), 1) - b.on->begin();
			const char *name = b.names ? b.names[k] : st->suites[k].c_str();
			snprintf(buf, sizeof buf, "%s: %s", b.base, name);
		}
		else
			snprintf(buf, sizeof buf, "%s: %d", b.base, n);
		SetCtrlText(GetDlgItem(st->hDlg, b.id), buf);
	}
}

void UpdateShotCaption(AcidDlgState *st);
void SelectShot(AcidDlgState *st, int test);
void UpdateShotNav(AcidDlgState *st);
std::vector<size_t> BaselinesWithFrame(const AcidDlgState *st, int test);
void StartScan(AcidDlgState *st, bool announce);

// Recompute which tests are listed and rebuild the view around them.
void ApplyFilter(AcidDlgState *st)
{
	const AcidTests::Filter f = CoreFilter(st);
	st->rows.clear();
	st->row_of.assign(st->tests.size(), -1);
	for (size_t i = 0; i < st->tests.size(); ++i)
	{
		if (!f.Matches(st->tests[i]) || !ShowStatus(st, (int)i)) continue;
		st->row_of[i] = (int)st->rows.size();
		st->rows.push_back((int)i);
	}
	PopulateList(st);
	UpdateFilterButtons(st);

	const bool filtered = st->rows.size() != st->tests.size();
	SetCtrlText(GetDlgItem(st->hDlg, IDC_ACID_RUN),
	            filtered ? "&Run Shown" : "&Run All");
	EnableWindow(GetDlgItem(st->hDlg, IDC_ACID_RUN),
	             !st->rows.empty() && !st->scanning);
	// Filtering can bring un-run tests into view, which takes it away again.
	UpdateExportButton(st);

	if (!st->running)
	{
		char buf[256];
		if (filtered)
			snprintf(buf, sizeof buf, "%d of %d tests shown (%s)",
			         (int)st->rows.size(), (int)st->tests.size(),
			         FilterDescription(st).c_str());
		else
			snprintf(buf, sizeof buf, "%d tests loaded from %s",
			         (int)st->tests.size(), st->acid_dir.c_str());
		SetCtrlText(st->hStat, buf);
	}

	// Keep the preview on its test when it survived the filter.
	if (st->shown >= 0 && st->row_of[st->shown] >= 0)
		ListView_SetItemState(st->hList, st->row_of[st->shown],
		                      LVIS_SELECTED | LVIS_FOCUSED,
		                      LVIS_SELECTED | LVIS_FOCUSED);
}

// Popup check-list under `btn`, reopening after each pick so several boxes
// can be ticked in one go. The first item clears the lot.
void CheckMenu(AcidDlgState *st, int btn_id, const std::vector<std::string> &items,
               std::vector<char> &on, const char *all_text)
{
	RECT rc;
	GetWindowRect(GetDlgItem(st->hDlg, btn_id), &rc);
	for (;;)
	{
		HMENU menu = CreatePopupMenu();
		if (!menu) return;
		AppendMenu(menu, MF_STRING | (AnyOn(on) ? MF_UNCHECKED : MF_CHECKED), 1,
		           Utf8ToWide(all_text));
		AppendMenu(menu, MF_SEPARATOR, 0, NULL);
		for (size_t i = 0; i < items.size(); ++i)
			AppendMenu(menu, MF_STRING | (on[i] ? MF_CHECKED : MF_UNCHECKED),
			           (UINT_PTR)(i + 2), Utf8ToWide(items[i].c_str()));
		const int cmd = (int)TrackPopupMenu(menu,
			TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTALIGN | TPM_TOPALIGN |
			TPM_LEFTBUTTON, rc.left, rc.bottom, 0, st->hDlg, NULL);
		DestroyMenu(menu);
		if (cmd == 0) break;
		if (cmd == 1) std::fill(on.begin(), on.end(), (char)0);
		else          on[cmd - 2] = !on[cmd - 2];
		ApplyFilter(st);
	}
}

/*--------------------------------------------------------------------------
  Preview pane
--------------------------------------------------------------------------*/

// One frame the pane can show: ours, or a baseline that has one. -1 is
// ours, so the source survives a change of row.
struct ShotSource
{
	int         id;      // -1 = ours, else index into baselines
	std::string label;
};

std::vector<ShotSource> ShotSources(const AcidDlgState *st, int test);

const std::vector<uint8_t> *ShotOf(AcidDlgState *st, int test)
{
	if (test < 0 || test >= (int)st->results.size()) return nullptr;
	const std::vector<uint8_t> &s = st->results[test].shot;
	return s.empty() ? nullptr : &s;
}

void UpdateShotCaption(AcidDlgState *st)
{
	// A scrolling read-only edit: every baseline's line fits, however many.
	std::string cap;
	if (st->shown >= 0 && st->shown < (int)st->tests.size())
	{
		const int s = st->status[st->shown];
		cap = st->tests[st->shown].name + "\r\n" +
		      (s == kRunning ? "running..." :
		       s == kPending ? "not run yet" : kStatusNames[s]);
		// Every baseline's verdict, whether or not it has a frame to show.
		for (size_t b = 0; b < st->baselines.size(); ++b)
		{
			char verdict[64];
			BaselineText(st, st->shown, b, verdict, sizeof verdict);
			cap += "\r\n" + st->baselines[b].name + ": " + verdict;
		}
	}
	SetCtrlText(st->hShotCap, cap.c_str());
	UpdateShotNav(st);
}

void SelectShot(AcidDlgState *st, int test)
{
	if (test == st->shown) return;
	st->shown = test;
	UpdateShotCaption(st);
	InvalidateRect(st->hShot, NULL, TRUE);
}

// The arrows only mean anything with more than one frame to step between.
void UpdateShotNav(AcidDlgState *st)
{
	const BOOL on = ShotSources(st, st->shown).size() > 1;
	EnableWindow(GetDlgItem(st->hDlg, IDC_ACID_SHOTPREV), on);
	EnableWindow(GetDlgItem(st->hDlg, IDC_ACID_SHOTNEXT), on);
}

// One frame drawn into x,y,w,h. The core hands back R,G,B; a DIB wants
// B,G,R.
void BlitShot(HDC dc, const std::vector<uint8_t> &rgb, int x, int y, int w, int h)
{
	static std::vector<uint8_t> bgr;
	bgr = rgb;
	for (size_t i = 0; i + 2 < bgr.size(); i += 3)
		std::swap(bgr[i], bgr[i + 2]);

	BITMAPINFO bi = {};
	bi.bmiHeader.biSize        = sizeof bi.bmiHeader;
	bi.bmiHeader.biWidth       = AcidTests::kShotWidth;
	bi.bmiHeader.biHeight      = -AcidTests::kShotHeight;   // top-down
	bi.bmiHeader.biPlanes      = 1;
	bi.bmiHeader.biBitCount    = 24;
	bi.bmiHeader.biCompression = BI_RGB;
	SetStretchBltMode(dc, COLORONCOLOR);   // keep the pixels crisp
	StretchDIBits(dc, x, y, w, h,
	              0, 0, AcidTests::kShotWidth, AcidTests::kShotHeight,
	              bgr.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
}

// Baselines with a frame for this test, in column order. NoImage and NoRef
// both mean there is nothing on disk to show.
std::vector<size_t> BaselinesWithFrame(const AcidDlgState *st, int test)
{
	std::vector<size_t> out;
	if (test < 0 || test >= (int)st->tests.size()) return out;
	for (size_t b = 0; b < st->baselines.size(); ++b)
	{
		if (b >= st->match[test].size()) continue;
		const AcidTests::Match m = st->match[test][b];
		if (m == AcidTests::Match::NoImage || m == AcidTests::Match::NoRef ||
		    m == AcidTests::Match::None)
			continue;   // nothing on disk to draw
		out.push_back(b);
	}
	return out;
}

std::vector<ShotSource> ShotSources(const AcidDlgState *st, int test)
{
	std::vector<ShotSource> out;
	if (test < 0 || test >= (int)st->tests.size()) return out;
	if (!st->results[test].shot.empty()) out.push_back({ -1, "ours" });
	for (size_t b : BaselinesWithFrame(st, test))
		out.push_back({ (int)b, st->baselines[b].name });
	return out;
}

// Where shot_src sits in that list, 0 when it is not in it any more.
size_t ShotPos(const std::vector<ShotSource> &src, int want)
{
	for (size_t i = 0; i < src.size(); ++i)
		if (src[i].id == want) return i;
	return 0;
}

bool LoadShotFrame(const AcidDlgState *st, int test, const ShotSource &src,
                   std::vector<uint8_t> &out)
{
	if (src.id < 0)
	{
		out = st->results[test].shot;
		return !out.empty();
	}
	return AcidTests::LoadBaselineFrame(st->baselines[src.id], st->tests[test],
	                                    out);
}

// Step the pane to another frame of the same test.
void StepShot(AcidDlgState *st, int delta)
{
	const std::vector<ShotSource> src = ShotSources(st, st->shown);
	if (src.size() < 2) return;
	size_t pos = ShotPos(src, st->shot_src);
	pos = (pos + src.size() + delta) % src.size();
	st->shot_src = src[pos].id;
	InvalidateRect(st->hShot, NULL, TRUE);
	UpdateShotCaption(st);
}

// One frame at a time, named above it, with < and > stepping between them.
// Flipping beats stacking for this: the frames land on the same pixels, so
// a difference blinks out at you rather than having to be hunted for.
void PaintShot(AcidDlgState *st, DRAWITEMSTRUCT *dis)
{
	RECT rc = dis->rcItem;
	FillRect(dis->hDC, &rc, (HBRUSH)GetStockObject(BLACK_BRUSH));
	SetBkMode(dis->hDC, TRANSPARENT);

	const std::vector<ShotSource> src = ShotSources(st, st->shown);
	std::vector<uint8_t> frame;
	const size_t pos = ShotPos(src, st->shot_src);
	if (src.empty() || !LoadShotFrame(st, st->shown, src[pos], frame))
	{
		SetTextColor(dis->hDC, RGB(140, 140, 140));
		DrawText(dis->hDC, _L(TEXT("No screenshot")), -1, &rc,
		         DT_CENTER | DT_VCENTER | DT_SINGLELINE);
		return;
	}

	HFONT font = (HFONT)SendMessage(st->hDlg, WM_GETFONT, 0, 0);
	HGDIOBJ old = font ? SelectObject(dis->hDC, font) : NULL;
	const int line = 14;

	// Named on the image itself, using the same word as the column header,
	// so which frame this is never has to be worked out from the order.
	RECT hr = { rc.left + 2, rc.top + 2, rc.right - 2, rc.top + 2 + line };
	SetTextColor(dis->hDC, RGB(230, 230, 230));
	Utf8ToWide whead(src[pos].label.c_str());
	DrawText(dis->hDC, whead, -1, &hr, DT_CENTER | DT_SINGLELINE);

	if (src.size() > 1)
	{
		char pos_text[32];
		snprintf(pos_text, sizeof pos_text, "%d / %d", (int)pos + 1,
		         (int)src.size());
		RECT pr = { rc.left + 2, rc.bottom - 2 - line, rc.right - 2, rc.bottom - 2 };
		SetTextColor(dis->hDC, RGB(150, 150, 150));
		Utf8ToWide wpos(pos_text);
		DrawText(dis->hDC, wpos, -1, &pr, DT_CENTER | DT_SINGLELINE);
	}
	if (old) SelectObject(dis->hDC, old);

	const int top = rc.top + line + 4, bot = rc.bottom - line - 4;
	const int cw = rc.right - rc.left, ch = bot - top;
	int scale = cw / AcidTests::kShotWidth;
	const int vscale = ch / AcidTests::kShotHeight;
	if (vscale < scale) scale = vscale;   // not std::min: windows.h took it
	if (scale < 1) scale = 1;
	const int w = AcidTests::kShotWidth * scale;
	const int h = AcidTests::kShotHeight * scale;
	BlitShot(dis->hDC, frame, rc.left + (cw - w) / 2, top + (ch - h) / 2, w, h);
}

/*--------------------------------------------------------------------------
  Runner callbacks
--------------------------------------------------------------------------*/

// Runner callbacks arrive on the run's thread; each is sent to the UI
// thread, which owns the list and the state they update.
bool SendRunCall(AcidDlgState *st, RunCall &c)
{
	if (st->dying.load()) return false;
	SendMessage(st->hDlg, WM_ACID_RUNCALL, 0, (LPARAM)&c);
	return c.ret;
}

bool ThunkProgress(void *user, int done, int count, const AcidTests::Test &t, int, int)
{
	RunCall c{ RunCall::Progress, done, count, 0, &t };
	return SendRunCall((AcidDlgState *)user, c);
}

void ThunkStart(void *user, int run_index, const AcidTests::Test &t)
{
	RunCall c{ RunCall::Start, run_index, 0, 0, &t };
	SendRunCall((AcidDlgState *)user, c);
}

void ThunkRunning(void *user, int run_index, int done, int total)
{
	RunCall c{ RunCall::Running, run_index, done, total };
	SendRunCall((AcidDlgState *)user, c);
}

void ThunkResult(void *user, int run_index, const AcidTests::Test &t,
                 const AcidTests::Result &r)
{
	RunCall c{ RunCall::Finished, run_index, 0, 0, &t, &r };
	SendRunCall((AcidDlgState *)user, c);
}

// Callbacks index the set that was handed to the runner, not the manifest.
int TestOf(AcidDlgState *st, int run_index)
{
	return (run_index >= 0 && run_index < (int)st->run_map.size())
	       ? st->run_map[run_index] : -1;
}

bool AcidProgress(void *user, int done, int test_count,
                  const AcidTests::Test &, int, int)
{
	AcidDlgState *st = (AcidDlgState *)user;
	if (st->close_when_done) return false;
	const double secs = (GetTickCount() - st->started) / 1000.0;
	char buf[256];
	snprintf(buf, sizeof buf, "%d/%d done, %d running on %d thread%s — %.1fs%s",
	         done, test_count, st->in_flight, st->threads,
	         st->threads == 1 ? "" : "s", secs,
	         st->paused.load() ? " — PAUSED" : "");
	SetCtrlText(st->hStat, buf);
	SendMessage(st->hProg, PBM_SETPOS, done, 0);
	return !st->cancelled;
}

// A worker just picked this test up: mark the row so all N in flight are
// visible at once.
void AcidStart(void *user, int run_index, const AcidTests::Test &)
{
	AcidDlgState *st = (AcidDlgState *)user;
	const int i = TestOf(st, run_index);
	if (i < 0) return;
	st->status[i] = kRunning;
	++st->in_flight;
	st->results[i] = AcidTests::Result();
	st->match[i].assign(st->baselines.size(), AcidTests::Match::None);
	const int row = st->row_of[i];
	if (row >= 0)
	{
		SetItemText(st->hList, row, kColResult, "RUN");
		SetBaselineCells(st, row, i, true);
		SetItemText(st->hList, row, st->col_detail, "");
		ListView_RedrawItems(st->hList, row, row);
	}
	if (i == st->shown) { UpdateShotCaption(st); InvalidateRect(st->hShot, NULL, TRUE); }
}

// Still going: show it advancing so a long ROM doesn't look wedged.
void AcidRunning(void *user, int run_index, int frames_done, int frames_total)
{
	AcidDlgState *st = (AcidDlgState *)user;
	const int i = TestOf(st, run_index);
	if (i < 0 || st->status[i] != kRunning || st->row_of[i] < 0) return;
	char det[64];
	snprintf(det, sizeof det, "frame %d/%d", frames_done, frames_total);
	SetItemText(st->hList, st->row_of[i], st->col_detail, det);
}

void AcidResult(void *user, int run_index, const AcidTests::Test &,
                const AcidTests::Result &result)
{
	AcidDlgState *st = (AcidDlgState *)user;
	const int i = TestOf(st, run_index);
	if (i < 0) return;
	if (st->status[i] == kRunning && st->in_flight > 0) --st->in_flight;
	st->status[i]  = (int)result.status;
	st->results[i] = result;
	RecomputeMatch(st, i);   // fills the Baseline column live during a run

	const int row = st->row_of[i];
	if (row >= 0)
	{
		SetItemText(st->hList, row, kColResult, kStatusNames[(int)result.status]);
		SetBaselineCells(st, row, i, false);
		char det[288];
		snprintf(det, sizeof det, "%d frames%s%s", result.frames,
		         result.detail.empty() ? "" : "; ", result.detail.c_str());
		SetItemText(st->hList, row, st->col_detail, det);
		ListView_RedrawItems(st->hList, row, row);
	}

	if (st->shown < 0) SelectShot(st, i);
	else if (i == st->shown)
	{
		UpdateShotCaption(st);
		InvalidateRect(st->hShot, NULL, TRUE);
	}
}

/*--------------------------------------------------------------------------
  Reports
--------------------------------------------------------------------------*/

// Every test currently shown, with its verdict when it has one.
std::vector<AcidTests::ReportRow> ReportRows(AcidDlgState *st)
{
	std::vector<AcidTests::ReportRow> rows;
	rows.reserve(st->rows.size());
	for (int i : st->rows)
	{
		AcidTests::ReportRow row;
		row.test    = &st->tests[i];
		row.result  = HasResult(st, i) ? &st->results[i] : nullptr;
		row.match   = st->match[i];
		row.diff_px = st->diff_px[i];
		rows.push_back(std::move(row));
	}
	return rows;
}

AcidTests::ReportInfo MakeReportInfo(AcidDlgState *st)
{
	AcidTests::ReportInfo info;
	info.env     = AcidTests::EnvOverrides();
	info.filter  = FilterDescription(st);
	info.boot    = st->boot_on ? st->boot_desc : "BIOS-less";
	info.suppress_nrx = st->nrx_on;
	info.revision = AcidTests::RevisionDescription(st->cgb_rev, st->dmg_rev);
	info.source  = st->acid_dir;
	info.threads = st->threads;
	info.seconds = st->last_secs;
	if (HaveBaseline(st)) info.baselines = &st->baselines;
	return info;
}

bool WriteReportTo(const TCHAR *path, AcidTests::Format fmt, AcidDlgState *st)
{
	const std::string doc =
		AcidTests::RenderReport(fmt, ReportRows(st), MakeReportInfo(st));
	FILE *f = _tfopen(path, TEXT("wb"));
	if (!f) return false;
	const bool ok = fwrite(doc.data(), 1, doc.size(), f) == doc.size();
	fclose(f);
	return ok;
}

// Save-As for the export. No lpstrDefExt: the extension comes from what the
// user typed, or from the filter they picked, so the format always matches.
bool AskExportPath(HWND hDlg, TCHAR *path, int len, AcidTests::Format &fmt)
{
	static const TCHAR kFilter[] =
		TEXT("HTML report (*.html)\0*.html\0")
		TEXT("JSON (*.json)\0*.json\0")
		TEXT("Text (*.txt)\0*.txt\0")
		TEXT("All files (*.*)\0*.*\0");
	_tcsncpy(path, TEXT("acid-results.html"), len - 1);
	path[len - 1] = 0;

	OPENFILENAME ofn = {};
	ofn.lStructSize  = sizeof ofn;
	ofn.hwndOwner    = hDlg;
	ofn.lpstrFilter  = kFilter;
	ofn.nFilterIndex = 1;
	ofn.lpstrFile    = path;
	ofn.nMaxFile     = len;
	ofn.Flags        = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
	if (!GetSaveFileName(&ofn)) return false;

	static const TCHAR *kExt[] = { TEXT(".html"), TEXT(".json"), TEXT(".txt"),
	                               TEXT(".html") };
	const TCHAR *dot = _tcsrchr(path, TEXT('.'));
	const bool known = dot && (!_tcsicmp(dot, TEXT(".html")) ||
	                           !_tcsicmp(dot, TEXT(".htm"))  ||
	                           !_tcsicmp(dot, TEXT(".json")) ||
	                           !_tcsicmp(dot, TEXT(".txt")));
	if (!known)
	{
		const int idx = (ofn.nFilterIndex >= 1 && ofn.nFilterIndex <= 4)
		                ? (int)ofn.nFilterIndex - 1 : 0;
		if ((int)_tcslen(path) + 6 < len) _tcscat(path, kExt[idx]);
	}
	dot = _tcsrchr(path, TEXT('.'));
	fmt = (dot && !_tcsicmp(dot, TEXT(".json"))) ? AcidTests::Format::Json
	    : (dot && !_tcsicmp(dot, TEXT(".txt")))  ? AcidTests::Format::Text
	    : AcidTests::Format::Html;

	if (GetFileAttributes(path) != INVALID_FILE_ATTRIBUTES &&
	    MessageBox(hDlg, _L(TEXT("That file already exists. Overwrite it?")),
	               _L(TEXT("Export results")), MB_YESNO | MB_ICONQUESTION) != IDYES)
		return false;
	return true;
}

void ExportResults(AcidDlgState *st)
{
	TCHAR path[MAX_PATH];
	AcidTests::Format fmt = AcidTests::Format::Html;
	if (!AskExportPath(st->hDlg, path, MAX_PATH, fmt)) return;

	if (WriteReportTo(path, fmt, st))
	{
		char buf[MAX_PATH + 64];
		WideToUtf8 upath(path);
		snprintf(buf, sizeof buf, "Exported %d test%s to %s",
		         (int)st->rows.size(), st->rows.size() == 1 ? "" : "s",
		         (const char *)upath);
		SetCtrlText(st->hStat, buf);
	}
	else
		MessageBox(st->hDlg, _L(TEXT("Could not write that file.")),
		           _L(TEXT("Export results")), MB_OK | MB_ICONERROR);
}

/*--------------------------------------------------------------------------
  Baselines
--------------------------------------------------------------------------*/

// Open the browser already sitting on `start`, so a new baseline lands
// beside the others by default.
int CALLBACK BrowseInitProc(HWND hwnd, UINT msg, LPARAM, LPARAM data)
{
	if (msg == BFFM_INITIALIZED && data)
		SendMessage(hwnd, BFFM_SETSELECTION, TRUE, data);
	return 0;
}

bool AskFolder(HWND hDlg, const TCHAR *title, const TCHAR *start,
               TCHAR *path, int len)
{
	path[0] = 0;
	TCHAR display[MAX_PATH] = { 0 };
	BROWSEINFO bi = {};
	bi.hwndOwner      = hDlg;
	bi.pszDisplayName = display;
	bi.lpszTitle      = title;
	bi.ulFlags        = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_EDITBOX;
	if (start && start[0])
	{
		bi.lpfn   = BrowseInitProc;
		bi.lParam = (LPARAM)start;
	}
	LPITEMIDLIST idl = SHBrowseForFolder(&bi);
	if (!idl) return false;
	const BOOL got = SHGetPathFromIDList(idl, path);
	LPMALLOC mal = NULL;
	if (SUCCEEDED(SHGetMalloc(&mal)) && mal) mal->Free(idl);
	if (!got) return false;
	path[len - 1] = 0;
	return path[0] != 0;
}

void SaveBaseline(AcidDlgState *st)
{
	// A folder dropped in here is picked up as a column on the next scan.
	Utf8ToWide wroot(AcidTests::BaselinePath(st->acid_dir, "").c_str());
	TCHAR dir[MAX_PATH];
	if (!AskFolder(st->hDlg,
	               TEXT("Save the captured frames as a baseline in a new folder under acid\\baseline:"),
	               wroot, dir, MAX_PATH))
		return;

	WideToUtf8 udir(dir);
	const std::vector<AcidTests::ReportRow> rows = ReportRows(st);

	// Saving into a folder that already holds frames replaces them, and the
	// index goes with them even for tests this save does not cover.
	const AcidTests::BaselineClash clash =
		AcidTests::CheckBaseline((const char *)udir, rows);
	if (clash.Any())
	{
		std::string msg = "Baseline already exists, override?\r\n\r\n";
		msg += (const char *)udir;
		msg += "\r\n";
		if (clash.images)
		{
			char n[64];
			snprintf(n, sizeof n, "Replaces %d frame%s. ", clash.images,
			         clash.images == 1 ? "" : "s");
			msg += n;
		}
		if (clash.index)
		{
			msg += "Replaces the existing index";
			std::string who = clash.title;
			if (!clash.created.empty())
				who += who.empty() ? clash.created : ", " + clash.created;
			if (!who.empty()) msg += " (" + who + ")";
			msg += ".";
		}
		Utf8ToWide wmsg(msg.c_str());
		if (MessageBox(st->hDlg, wmsg, _L(TEXT("Save baseline")),
		               MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
			return;
	}

	std::string err;
	const int n = AcidTests::WriteBaseline((const char *)udir, rows,
	                                       MakeReportInfo(st), err);
	if (n < 0)
	{
		Utf8ToWide werr(err.c_str());
		MessageBox(st->hDlg, werr, _L(TEXT("Save baseline")), MB_OK | MB_ICONERROR);
		return;
	}
	char buf[MAX_PATH + 64];
	snprintf(buf, sizeof buf, "Saved %d frame%s to %s", n, n == 1 ? "" : "s",
	         (const char *)udir);
	SetCtrlText(st->hStat, buf);
	MessageBox(st->hDlg, _L(TEXT("Test baseline saved!")), _L(TEXT("Save baseline")),
	           MB_OK | MB_ICONINFORMATION);
	// Saved under acid/baseline? Then it is a column now. The scan puts this
	// line back when it lands.
	st->scan_status = buf;
	StartScan(st, false);
}

void RebuildColumns(AcidDlgState *st);

/*--------------------------------------------------------------------------
  The baseline scan
--------------------------------------------------------------------------*/

// Diff every test against every folder under acid/baseline/. Twenty of them
// over 264 tests is thousands of files - about a second - which is why this
// is not on the message thread.
void ScanThread(AcidDlgState *st, ScanResult *out)
{
	out->baselines = AcidTests::DiscoverBaselines(st->acid_dir.c_str());
	// The Gambatte pack's baseline/default/ holds the pictures its tests
	// check against, not a screenshot per test: no column for it.
	if (st->gambatte)
		out->baselines.erase(std::remove_if(out->baselines.begin(), out->baselines.end(),
			[](const AcidTests::Baseline &b) { return b.name == AcidTests::kDefaultBaseline; }),
			out->baselines.end());
	const size_t n = st->tests.size(), nb = out->baselines.size();
	out->match.assign(n, std::vector<AcidTests::Match>(nb, AcidTests::Match::None));
	out->diff_px.assign(n, std::vector<int>(nb, 0));
	for (size_t i = 0; i < n; ++i)
	{
		if (st->scan_abort.load()) break;
		for (size_t b = 0; b < nb; ++b)
			out->match[i][b] = AcidTests::CompareToBaseline(
				out->baselines[b], st->tests[i], st->results[i].shot,
				out->diff_px[i][b]);
		if ((i & 15) == 15)
			PostMessage(st->hDlg, WM_ACID_SCANPROG, (WPARAM)(i + 1), 0);
	}
	// Aborted means the dialog is closing and will never read this.
	if (st->scan_abort.load()) { delete out; return; }
	PostMessage(st->hDlg, WM_ACID_SCANDONE, 0, (LPARAM)out);
}

// Kick one off. The buttons that would move the ground under it wait.
void StartScan(AcidDlgState *st, bool announce)
{
	if (st->running || st->scanning) return;
	if (st->scan_thread.joinable()) st->scan_thread.join();
	st->scanning      = true;
	st->scan_announce = announce;
	st->scan_abort.store(false);
	const int off[] = { IDC_ACID_RUN, IDC_ACID_SAVEBASE, IDC_ACID_RESCAN,
	                    IDC_ACID_DIAG };
	for (int id : off) EnableWindow(GetDlgItem(st->hDlg, id), FALSE);
	UpdateExportButton(st);
	SendMessage(st->hProg, PBM_SETRANGE32, 0, (LPARAM)st->tests.size());
	SendMessage(st->hProg, PBM_SETPOS, 0, 0);
	SetCtrlText(st->hStat, "Scanning baselines...");
	st->scan_thread = std::thread(ScanThread, st, new ScanResult);
}

// The worker is gone before the state it reads is.
void StopScan(AcidDlgState *st)
{
	if (!st->scan_thread.joinable()) return;
	st->scan_abort.store(true);
	st->scan_thread.join();
	// It may have posted the result just before it saw the flag.
	MSG msg;
	while (PeekMessage(&msg, st->hDlg, WM_ACID_SCANDONE, WM_ACID_SCANDONE,
	                   PM_REMOVE))
		delete (ScanResult *)msg.lParam;
}

// Swap the finished tables in and redraw around them - all of that on this
// thread, where the windows live.
void ScanDone(AcidDlgState *st, ScanResult *res)
{
	st->baselines.swap(res->baselines);
	st->match.swap(res->match);
	st->diff_px.swap(res->diff_px);
	delete res;
	if (st->scan_thread.joinable()) st->scan_thread.join();
	st->scanning = false;

	if (!HaveBaseline(st))
	{
		// Those two only make sense while a baseline does; left set they
		// would go on hiding rows with nothing to explain why.
		st->show_on[kShowDiffers] = 0;
		st->show_on[kShowMissing] = 0;
	}
	RebuildColumns(st);
	ApplyFilter(st);        // re-enables Run and Export
	InvalidateRect(st->hShot, NULL, TRUE);
	UpdateShotCaption(st);
	const int on[] = { IDC_ACID_SAVEBASE, IDC_ACID_RESCAN, IDC_ACID_DIAG };
	for (int id : on) EnableWindow(GetDlgItem(st->hDlg, id), TRUE);
	SendMessage(st->hProg, PBM_SETPOS, 0, 0);

	// Whatever asked for the scan has the last word on the status line.
	if (!st->scan_status.empty())
	{
		SetCtrlText(st->hStat, st->scan_status.c_str());
		st->scan_status.clear();
		return;
	}
	if (!st->scan_announce) return;

	// Just what was found - one line cannot hold a tally for twenty of
	// them, so those live in the Diagnosis dialog instead.
	if (!HaveBaseline(st))
	{
		SetCtrlText(st->hStat, ("No baselines in " +
			AcidTests::BaselinePath(st->acid_dir, "")).c_str());
		return;
	}
	std::string names;
	const size_t show = st->baselines.size() < 5 ? st->baselines.size() : 5;
	for (size_t b = 0; b < show; ++b)
	{
		if (b) names += ", ";
		names += st->baselines[b].name;
	}
	char more[32] = { 0 };
	if (st->baselines.size() > show)
		snprintf(more, sizeof more, " and %d more",
		         (int)(st->baselines.size() - show));
	char buf[320];
	snprintf(buf, sizeof buf, "%d baseline%s: %s%s", (int)st->baselines.size(),
	         st->baselines.size() == 1 ? "" : "s", names.c_str(), more);
	SetCtrlText(st->hStat, buf);
}

/*--------------------------------------------------------------------------
  Test Diagnosis - how the shown tests came out against every baseline
--------------------------------------------------------------------------*/

INT_PTR CALLBACK DiagDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	AcidDlgState *st = (AcidDlgState *)GetWindowLongPtr(hDlg, DWLP_USER);
	switch (msg)
	{
	case WM_INITDIALOG:
	{
		st = (AcidDlgState *)lParam;
		SetWindowLongPtr(hDlg, DWLP_USER, (LONG_PTR)st);
		HWND list = GetDlgItem(hDlg, IDC_ACID_DIAG_LIST);
		ListView_SetExtendedListViewStyle(list,
			LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_GRIDLINES);
		struct { const TCHAR *name; int width; int fmt; } cols[] = {
			{ TEXT("Baseline"), 130, LVCFMT_LEFT  },
			{ TEXT("Same"),      52, LVCFMT_RIGHT },
			{ TEXT("Differ"),    52, LVCFMT_RIGHT },
			{ TEXT("Missing"),   56, LVCFMT_RIGHT },
			{ TEXT("n/a"),       40, LVCFMT_RIGHT },
			{ TEXT("Not run"),   56, LVCFMT_RIGHT },
			{ TEXT("Frames"),    50, LVCFMT_RIGHT },
			{ TEXT("Emulator"), 150, LVCFMT_LEFT  },
		};
		for (int i = 0; i < (int)(sizeof cols / sizeof cols[0]); ++i)
		{
			LVCOLUMN lvc = {};
			lvc.mask    = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
			lvc.pszText = (LPTSTR)cols[i].name;
			lvc.cx      = cols[i].width;
			lvc.fmt     = cols[i].fmt;
			ListView_InsertColumn(list, i, &lvc);
		}

		char head[256];
		snprintf(head, sizeof head,
		         "%d of %d tests, against %d baseline%s.\r\n"
		         "Pick one to show its frame in the preview.",
		         (int)st->rows.size(), (int)st->tests.size(),
		         (int)st->baselines.size(),
		         st->baselines.size() == 1 ? "" : "s");
		SetCtrlText(GetDlgItem(hDlg, IDC_ACID_DIAG_HEAD), head);

		char buf[64];
		for (size_t b = 0; b < st->baselines.size(); ++b)
		{
			int n[5] = { 0, 0, 0, 0, 0 };   // same, differ, missing, n/a, pending
			for (int i : st->rows)
			{
				const AcidTests::Match m = b < st->match[i].size()
					? st->match[i][b] : AcidTests::Match::None;
				switch (m)
				{
					case AcidTests::Match::Same:    ++n[0]; break;
					case AcidTests::Match::Differs: ++n[1]; break;
					case AcidTests::Match::NoImage: ++n[2]; break;
					case AcidTests::Match::NoRef:   ++n[3]; break;
					default:                        ++n[4]; break;
				}
			}
			LVITEM lvi = {};
			lvi.mask  = LVIF_TEXT | LVIF_PARAM;
			lvi.iItem = (int)b;
			lvi.lParam = (LPARAM)b;
			Utf8ToWide wname(st->baselines[b].name.c_str());
			lvi.pszText = (LPTSTR)(const TCHAR *)wname;
			ListView_InsertItem(list, &lvi);
			for (int c = 0; c < 5; ++c)
			{
				snprintf(buf, sizeof buf, "%d", n[c]);
				SetItemText(list, (int)b, c + 1, buf);
			}
			// Frames it actually holds for the shown tests. Counting the
			// index would read 0 for default, which has no index but 313
			// screenshots.
			snprintf(buf, sizeof buf, "%d", n[0] + n[1] + n[4]);
			SetItemText(list, (int)b, 6, buf);
			SetItemText(list, (int)b, 7, st->baselines[b].title.c_str());
		}
		if (st->shot_src >= 0 && st->shot_src < (int)st->baselines.size())
			ListView_SetItemState(list, st->shot_src,
			                      LVIS_SELECTED | LVIS_FOCUSED,
			                      LVIS_SELECTED | LVIS_FOCUSED);
		return TRUE;
	}

	case WM_NOTIFY:
	{
		NMHDR *nm = (NMHDR *)lParam;
		if (st && nm->idFrom == IDC_ACID_DIAG_LIST && nm->code == NM_DBLCLK)
		{
			const int row = ((NMITEMACTIVATE *)lParam)->iItem;
			if (row >= 0) { st->shot_src = row; EndDialog(hDlg, 1); }
			return TRUE;
		}
		break;
	}

	case WM_COMMAND:
		if (LOWORD(wParam) == IDCANCEL)
		{
			// Whatever is selected on the way out is what the preview
			// shows, so the list doubles as a way to get to a baseline.
			HWND list = GetDlgItem(hDlg, IDC_ACID_DIAG_LIST);
			const int sel = ListView_GetNextItem(list, -1, LVNI_SELECTED);
			if (st && sel >= 0) st->shot_src = sel;
			EndDialog(hDlg, 0);
			return TRUE;
		}
		break;

	case WM_CLOSE:
		EndDialog(hDlg, 0);
		return TRUE;
	}
	return FALSE;
}

void ShowDiagnosis(AcidDlgState *st)
{
	DialogBoxParam(g_hInst, MAKEINTRESOURCE(IDD_ACID_DIAG), st->hDlg,
	               DiagDlgProc, (LPARAM)st);
	InvalidateRect(st->hShot, NULL, TRUE);
	UpdateShotCaption(st);
}

/*--------------------------------------------------------------------------
  The run
--------------------------------------------------------------------------*/

void EnableFilterBar(AcidDlgState *st, BOOL on)
{
	// Export is not in here: it follows whether a full set of results is
	// shown, not merely whether a run is in progress.
	const int ids[] = { IDC_ACID_SEARCH, IDC_ACID_SUITES, IDC_ACID_MODELS,
	                    IDC_ACID_SHOW, IDC_ACID_CLEAR, IDC_ACID_REVISION,
	                    IDC_ACID_SAVEBASE, IDC_ACID_RESCAN, IDC_ACID_DIAG };
	for (int id : ids) EnableWindow(GetDlgItem(st->hDlg, id), on);
	// The box stays off when the BIOS Manager has no boot ROM to offer.
	EnableWindow(GetDlgItem(st->hDlg, IDC_ACID_BOOTROMS), on && HasBootSet(st) && !st->gambatte);
	if (st->gambatte) EnableWindow(GetDlgItem(st->hDlg, IDC_ACID_REVISION), FALSE);
	UpdateExportButton(st);
}

void RunSuite(AcidDlgState *st)
{
	if (st->running || st->rows.empty()) return;

	// Only what is shown runs; verdicts outside the set are left alone so
	// re-running just the failures keeps the rest of the table.
	std::vector<AcidTests::Test> subset;
	st->run_map = st->rows;
	subset.reserve(st->run_map.size());
	for (int i : st->run_map)
	{
		subset.push_back(st->tests[i]);
		st->status[i]  = kPending;
		st->results[i] = AcidTests::Result();
		st->match[i].assign(st->baselines.size(), AcidTests::Match::None);
		SetItemText(st->hList, st->row_of[i], kColResult, "");
		SetBaselineCells(st, st->row_of[i], i, true);
		SetItemText(st->hList, st->row_of[i], st->col_detail, "");
	}

	st->running   = true;
	st->cancelled = false;
	st->in_flight = 0;
	st->shown     = -1;
	st->paused.store(false);
	SetWindowText(st->hPause, _L(TEXT("&Pause")));
	EnableWindow(GetDlgItem(st->hDlg, IDC_ACID_RUN), FALSE);
	EnableWindow(st->hThreads, FALSE);
	EnableWindow(st->hPause, TRUE);
	EnableFilterBar(st, FALSE);
	SendMessage(st->hProg, PBM_SETRANGE32, 0, (LPARAM)subset.size());
	SendMessage(st->hProg, PBM_SETPOS, 0, 0);
	UpdateShotCaption(st);
	InvalidateRect(st->hShot, NULL, TRUE);

	const int sel = (int)SendMessage(st->hThreads, CB_GETCURSEL, 0, 0);
	st->threads = (sel == CB_ERR) ? 1 : sel + 1;
	st->boot_on = IsDlgButtonChecked(st->hDlg, IDC_ACID_BOOTROMS) == BST_CHECKED && !st->gambatte;
	st->nrx_on  = Settings.GBSuppressNRxGlitches != FALSE && !st->gambatte;
	ShowNrxState(st);
	st->started = GetTickCount();

	AcidTests::RunOptions opts;
	opts.acid_dir  = st->acid_dir.c_str();
	if (st->boot_on)
	{
		opts.dmg_boot  = st->dmg_boot;
		opts.cgb_boot  = st->cgb_boot;
		opts.sgb1_bios = st->sgb1_bios;
		opts.sgb2_bios = st->sgb2_bios;
		opts.sgb1_boot = st->sgb1_boot;
		opts.sgb2_boot = st->sgb2_boot;
		opts.sgb_child = SelfExePath();
	}
	opts.suppress_nrx = st->nrx_on;
	opts.cgb_rev   = st->cgb_rev;
	opts.dmg_rev   = st->dmg_rev;
	opts.progress  = ThunkProgress;
	opts.on_result = ThunkResult;
	opts.on_start  = ThunkStart;
	opts.on_running = ThunkRunning;
	opts.user      = st;
	opts.threads   = st->threads;
	opts.pause     = &st->paused;
	opts.report    = nullptr;   // FinishRun writes it, with the filter described
	// Failing frames land in <acid dir>\_failures so they can be diffed
	// against the reference rather than eyeballed in the preview pane.
	opts.dump_failures = true;

	// Off the UI thread, so the emulator keeps running beside the suite.
	st->run_tests = std::move(subset);
	st->run_live.store(true);
	st->run_thread = std::thread([st, opts]() {
		AcidTests::Summary *sum =
			new AcidTests::Summary(AcidTests::RunTests(st->run_tests, opts));
		if (st->dying.load() ||
		    !PostMessage(st->hDlg, WM_ACID_RUNDONE, 0, (LPARAM)sum))
			delete sum;
		st->run_live.store(false);
	});
}

// The run's thread has ended: settle the rows, write the report, and close
// if Close was pressed mid-run.
void FinishRun(AcidDlgState *st, const AcidTests::Summary &sum)
{
	if (st->run_thread.joinable()) st->run_thread.join();

	// Cancelling drops whatever the workers were holding, so those rows
	// never get a verdict — put them back to pending.
	for (int i : st->run_map)
	{
		if (st->status[i] != kRunning) continue;
		st->status[i] = kPending;
		if (st->row_of[i] >= 0)
		{
			SetItemText(st->hList, st->row_of[i], kColResult, "");
			ListView_RedrawItems(st->hList, st->row_of[i], st->row_of[i]);
		}
	}
	st->in_flight = 0;
	st->last_secs = (GetTickCount() - st->started) / 1000.0;
	st->running   = false;

	const std::string report = st->acid_dir + "\\results.txt";
	std::string err;
	const bool wrote = AcidTests::WriteReport(report.c_str(),
		AcidTests::Format::Text, ReportRows(st), MakeReportInfo(st), err);

	char buf[256];
	// Informational tests have no reference image to match, so they count
	// as passing: a clean run is every test in the manifest, 264/264.
	const int ok = sum.passed + sum.info;
	if (sum.cancelled)
		snprintf(buf, sizeof buf, "Cancelled: %d/%d passed so far (%d failed, %d info, %d errors)",
		         ok, sum.total, sum.failed, sum.info, sum.errors);
	else
		snprintf(buf, sizeof buf,
		         "Done in %.1fs on %d thread%s, %s, %s, NRx2 suppression %s: %d/%d passed (%d failed, %d info, %d errors)%s",
		         st->last_secs, st->threads, st->threads == 1 ? "" : "s",
		         st->boot_on ? "boot ROMs" : "BIOS-less",
		         AcidTests::RevisionDescription(st->cgb_rev, st->dmg_rev).c_str(),
		         st->nrx_on ? "on" : "off",
		         ok, sum.total, sum.failed, sum.info, sum.errors,
		         wrote ? " — results.txt written" : "");
	SetCtrlText(st->hStat, buf);
	SendMessage(st->hProg, PBM_SETPOS, (WPARAM)st->run_tests.size(), 0);
	EnableWindow(st->hThreads, TRUE);
	EnableWindow(st->hPause, FALSE);
	SetWindowText(st->hPause, _L(TEXT("&Pause")));
	EnableFilterBar(st, TRUE);
	UpdateShotCaption(st);

	// A by-result or by-baseline filter now hides or reveals rows the run
	// just changed.
	if (AnyOn(st->show_on) && !st->close_when_done)
	{
		const std::string status = buf;
		ApplyFilter(st);
		SetCtrlText(st->hStat, status.c_str());
	}
	else
		EnableWindow(GetDlgItem(st->hDlg, IDC_ACID_RUN), TRUE);

	// Close pressed mid-run: the workers are joined now, so it is safe.
	if (st->close_when_done)
		DestroyWindow(st->hDlg);
}

// The emulator is closing under a run: cancel it and wait, still taking the
// callbacks it sends meanwhile (they see `dying` and return at once).
void AbandonRun(AcidDlgState *st)
{
	if (!st->run_thread.joinable()) return;
	st->dying.store(true);
	st->cancelled = true;
	st->paused.store(false);
	while (st->run_live.load())
	{
		MSG m;
		PeekMessage(&m, NULL, 0, 0, PM_NOREMOVE);   // delivers sent messages
		Sleep(1);
	}
	st->run_thread.join();
}

INT_PTR CALLBACK AcidDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
	case WM_INITDIALOG:
	{
		AcidDlgState *st = new AcidDlgState;
		SetWindowLongPtr(hDlg, DWLP_USER, (LONG_PTR)st);
		st->hDlg  = hDlg;
		st->gambatte = lParam == 1;
		st->hList = GetDlgItem(hDlg, IDC_ACID_LIST);
		st->hProg = GetDlgItem(hDlg, IDC_ACID_PROGRESS);
		st->hStat = GetDlgItem(hDlg, IDC_ACID_STATUS);
		st->hThreads = GetDlgItem(hDlg, IDC_ACID_THREADS);
		st->hShot    = GetDlgItem(hDlg, IDC_ACID_SHOT);
		st->hShotCap = GetDlgItem(hDlg, IDC_ACID_SHOTCAP);
		st->hPause   = GetDlgItem(hDlg, IDC_ACID_PAUSE);
		st->hSearch  = GetDlgItem(hDlg, IDC_ACID_SEARCH);
		EnableWindow(st->hPause, FALSE);

		// One core per hardware thread by default: the ROMs are
		// independent, so this is roughly a 5x saving on a 16-thread box.
		const int cores = AcidTests::DefaultThreadCount();
		for (int i = 1; i <= cores; ++i)
		{
			TCHAR num[16];
			_sntprintf(num, 16, TEXT("%d"), i);
			SendMessage(st->hThreads, CB_ADDSTRING, 0, (LPARAM)num);
		}
		SendMessage(st->hThreads, CB_SETCURSEL, cores - 1, 0);
		st->threads = cores;

		// Boot the way File -> Load Game does: through the BIOS Manager's
		// boot ROMs. Off, and greyed, when it has none to stage.
		{
			std::string dmg_path, cgb_path;
			S9xGetGBBootROM(false, st->dmg_boot, &dmg_path);
			S9xGetGBBootROM(true,  st->cgb_boot, &cgb_path);
			st->sgb1_bios = UsableBiosPath(S9X_BIOS_SGB1);
			st->sgb2_bios = UsableBiosPath(S9X_BIOS_SGB2);
			st->sgb1_boot = UsableBiosPath(S9X_BIOS_SGB1_BOOT);
			st->sgb2_boot = UsableBiosPath(S9X_BIOS_SGB2_BOOT);
			auto add = [&](const char *what, const std::string &path) {
				if (!path.empty())
					st->boot_desc += (st->boot_desc.empty() ? "" : ", ") + std::string(what) + " " + BaseName(path);
			};
			add("DMG", dmg_path);
			add("CGB", cgb_path);
			add("SGB", st->sgb1_bios);
			add("SGB2", st->sgb2_bios);
			const bool any = HasBootSet(st) && !st->gambatte;
			CheckDlgButton(hDlg, IDC_ACID_BOOTROMS, any ? BST_CHECKED : BST_UNCHECKED);
			EnableWindow(GetDlgItem(hDlg, IDC_ACID_BOOTROMS), any);
		}
		if (st->gambatte)
		{
			// Gambatte's references come from a CPU CGB C and a DMG-CPU-08,
			// run without a boot ROM: none of that is the user's to change.
			SetWindowText(hDlg, _L(TEXT("Gambatte Tests - CPU CGB C / DMG-CPU-08")));
			st->cgb_rev = st->dmg_rev = 1;
			UpdateRevisionButton(st);
			EnableWindow(GetDlgItem(hDlg, IDC_ACID_REVISION), FALSE);
		}
		ShowNrxState(st);

		ListView_SetExtendedListViewStyle(st->hList,
			LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);

		st->acid_dir = st->gambatte ? FindSuiteDir("gambatte") : ResolveAcidDir();
		std::string err;
		bool loaded = AcidTests::LoadManifest(st->acid_dir.c_str(), st->tests, err);
		st->status.assign(st->tests.size(), kPending);
		st->results.assign(st->tests.size(), AcidTests::Result());
		st->match.assign(st->tests.size(), std::vector<AcidTests::Match>());
		st->diff_px.assign(st->tests.size(), std::vector<int>());
		st->suites   = AcidTests::SuitesOf(st->tests);
		st->suite_on.assign(st->suites.size(), 0);
		st->model_on.assign(AcidTests::kModelCount, 0);
		st->show_on.assign(kShowCount, 0);

		// The list first, so the dialog comes up with it filled in; the
		// baselines are a thread's worth of work behind it.
		RebuildColumns(st);
		ApplyFilter(st);
		if (loaded)
			StartScan(st, false);
		else
		{
			SetCtrlText(st->hStat, ("Cannot load manifest: " + err).c_str());
			EnableWindow(GetDlgItem(hDlg, IDC_ACID_RUN), FALSE);
			EnableFilterBar(st, FALSE);
		}
		return TRUE;
	}

	case WM_ACID_SCANPROG:
	{
		AcidDlgState *st = GetState(hDlg);
		if (!st || !st->scanning) return TRUE;
		SendMessage(st->hProg, PBM_SETPOS, wParam, 0);
		char buf[96];
		snprintf(buf, sizeof buf, "Scanning baselines... %d/%d",
		         (int)wParam, (int)st->tests.size());
		SetCtrlText(st->hStat, buf);
		return TRUE;
	}

	case WM_ACID_SCANDONE:
	{
		AcidDlgState *st = GetState(hDlg);
		ScanResult *res = (ScanResult *)lParam;
		if (st && st->scanning) ScanDone(st, res);
		else                    delete res;
		return TRUE;
	}

	case WM_DRAWITEM:
	{
		DRAWITEMSTRUCT *dis = (DRAWITEMSTRUCT *)lParam;
		AcidDlgState *st = GetState(hDlg);
		if (st && dis->CtlID == IDC_ACID_SHOT)
		{
			PaintShot(st, dis);
			return TRUE;
		}
		break;
	}

	case WM_NOTIFY:
	{
		NMHDR *nm = (NMHDR *)lParam;
		if (nm->idFrom == IDC_ACID_LIST && nm->code == LVN_ITEMCHANGED)
		{
			NMLISTVIEW *lv = (NMLISTVIEW *)lParam;
			AcidDlgState *st = GetState(hDlg);
			if (st && (lv->uNewState & LVIS_SELECTED) &&
			    lv->iItem >= 0 && lv->iItem < (int)st->rows.size())
				SelectShot(st, st->rows[lv->iItem]);
			break;
		}
		if (nm->idFrom == IDC_ACID_LIST && nm->code == NM_CUSTOMDRAW)
		{
			NMLVCUSTOMDRAW *cd = (NMLVCUSTOMDRAW *)lParam;
			AcidDlgState *st = GetState(hDlg);
			switch (cd->nmcd.dwDrawStage)
			{
			case CDDS_PREPAINT:
				SetWindowLongPtr(hDlg, DWLP_MSGRESULT, CDRF_NOTIFYITEMDRAW);
				return TRUE;
			case CDDS_ITEMPREPAINT:
			{
				const int row = (int)cd->nmcd.dwItemSpec;
				const int s = (st && row < (int)st->rows.size())
				              ? st->status[st->rows[row]] : kPending;
				if      (s == kRunning)
					cd->clrText = RGB(176, 96, 0);
				else if (s == (int)AcidTests::Status::Pass)
					cd->clrText = RGB(0, 128, 0);
				else if (s == (int)AcidTests::Status::Fail ||
				         s == (int)AcidTests::Status::Error)
					cd->clrText = RGB(192, 0, 0);
				else if (s == (int)AcidTests::Status::Info)
					cd->clrText = RGB(0, 0, 192);
				SetWindowLongPtr(hDlg, DWLP_MSGRESULT, CDRF_DODEFAULT);
				return TRUE;
			}
			}
		}
		break;
	}

	case WM_ACTIVATE:
		if (LOWORD(wParam) != WA_INACTIVE)
			if (AcidDlgState *st = GetState(hDlg)) ShowNrxState(st);
		break;

	case WM_COMMAND:
		switch (LOWORD(wParam))
		{
		case IDC_ACID_RUN:
			RunSuite(GetState(hDlg));
			return TRUE;
		case IDC_ACID_SEARCH:
		{
			AcidDlgState *st = GetState(hDlg);
			if (!st || HIWORD(wParam) != EN_CHANGE || st->running) return TRUE;
			TCHAR text[128];
			GetWindowText(st->hSearch, text, 128);
			WideToUtf8 utf8(text);
			st->search = (const char *)utf8;
			ApplyFilter(st);
			return TRUE;
		}
		case IDC_ACID_SUITES:
		{
			AcidDlgState *st = GetState(hDlg);
			if (st) CheckMenu(st, IDC_ACID_SUITES, st->suites, st->suite_on,
			                  "All suites");
			return TRUE;
		}
		case IDC_ACID_MODELS:
		{
			AcidDlgState *st = GetState(hDlg);
			if (st)
			{
				const std::vector<std::string> names(kModelNames, kModelNames + AcidTests::kModelCount);
				CheckMenu(st, IDC_ACID_MODELS, names, st->model_on, "All models");
			}
			return TRUE;
		}
		case IDC_ACID_SHOW:
		{
			AcidDlgState *st = GetState(hDlg);
			if (st)
			{
				const std::vector<std::string> names(kShowNames,
					kShowNames + (HaveBaseline(st) ? kShowCount : kShowPending + 1));
				CheckMenu(st, IDC_ACID_SHOW, names, st->show_on, "All results");
			}
			return TRUE;
		}
		case IDC_ACID_SAVEBASE:
		{
			AcidDlgState *st = GetState(hDlg);
			if (st && !st->running) SaveBaseline(st);
			return TRUE;
		}
		case IDC_ACID_RESCAN:
		{
			AcidDlgState *st = GetState(hDlg);
			if (st) StartScan(st, true);
			return TRUE;
		}
		case IDC_ACID_DIAG:
		{
			AcidDlgState *st = GetState(hDlg);
			if (st && !st->running && HaveBaseline(st)) ShowDiagnosis(st);
			return TRUE;
		}
		case IDC_ACID_SHOTPREV:
		case IDC_ACID_SHOTNEXT:
		{
			AcidDlgState *st = GetState(hDlg);
			if (st) StepShot(st, LOWORD(wParam) == IDC_ACID_SHOTNEXT ? 1 : -1);
			return TRUE;
		}
		case IDC_ACID_SHOT:
		{
			// Clicking the frame steps on, which is the quickest way to
			// blink one against the next.
			AcidDlgState *st = GetState(hDlg);
			if (st && HIWORD(wParam) == STN_CLICKED) StepShot(st, 1);
			return TRUE;
		}
		case IDC_ACID_REVISION:
		{
			// Verdicts belong to the chip they ran on, so a new pick clears them.
			AcidDlgState *st = GetState(hDlg);
			if (!st || st->running) return TRUE;
			RECT rc;
			GetWindowRect(GetDlgItem(hDlg, IDC_ACID_REVISION), &rc);
			HMENU menu = CreatePopupMenu();
			if (!menu) return TRUE;
			struct { UINT cmd; const char *text; bool on; } items[] = {
				{ 1, "Game Boy Color: CPU CGB E (default)", st->cgb_rev == 0 },
				{ 3, "Game Boy Color: CPU CGB D",           st->cgb_rev == 2 },
				{ 2, "Game Boy Color: CPU CGB C",           st->cgb_rev == 1 },
				{ 0, nullptr, false },
				{ 10, "Game Boy: automatic (default)",      st->dmg_rev == 0 },
				{ 11, "Game Boy: DMG-CPU-08",               st->dmg_rev == 1 },
			};
			for (const auto &it : items)
			{
				if (!it.text) { AppendMenu(menu, MF_SEPARATOR, 0, NULL); continue; }
				AppendMenu(menu, MF_STRING | (it.on ? MF_CHECKED : MF_UNCHECKED), it.cmd,
				           Utf8ToWide(it.text));
			}
			const int cmd = (int)TrackPopupMenu(menu,
				TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTALIGN | TPM_TOPALIGN |
				TPM_LEFTBUTTON, rc.left, rc.bottom, 0, hDlg, NULL);
			DestroyMenu(menu);
			const int cgb = cmd >= 1 && cmd <= 3 ? cmd - 1 : st->cgb_rev;
			const int dmg = cmd >= 10 ? cmd - 10 : st->dmg_rev;
			if (cmd == 0 || (cgb == st->cgb_rev && dmg == st->dmg_rev)) return TRUE;
			st->cgb_rev = cgb;
			st->dmg_rev = dmg;
			UpdateRevisionButton(st);
			std::fill(st->status.begin(), st->status.end(), kPending);
			st->results.assign(st->tests.size(), AcidTests::Result());
			st->match.assign(st->tests.size(), std::vector<AcidTests::Match>());
			st->diff_px.assign(st->tests.size(), std::vector<int>());
			ApplyFilter(st);
			UpdateShotCaption(st);
			UpdateExportButton(st);
			char buf[96];
			snprintf(buf, sizeof buf, "Revision: %s. Run to test it.",
			         AcidTests::RevisionDescription(st->cgb_rev, st->dmg_rev).c_str());
			SetCtrlText(st->hStat, buf);
			return TRUE;
		}
		case IDC_ACID_CLEAR:
		{
			AcidDlgState *st = GetState(hDlg);
			if (!st || st->running) return TRUE;
			st->search.clear();
			std::fill(st->suite_on.begin(), st->suite_on.end(), (char)0);
			std::fill(st->model_on.begin(), st->model_on.end(), (char)0);
			std::fill(st->show_on.begin(), st->show_on.end(), (char)0);
			SetWindowText(st->hSearch, TEXT(""));   // re-enters as EN_CHANGE
			ApplyFilter(st);
			return TRUE;
		}
		case IDC_ACID_EXPORT:
		{
			AcidDlgState *st = GetState(hDlg);
			if (st && CanExport(st)) ExportResults(st);
			return TRUE;
		}
		case IDC_ACID_PAUSE:
		{
			AcidDlgState *st = GetState(hDlg);
			if (!st || !st->running) return TRUE;
			const bool now = !st->paused.load();
			st->paused.store(now);
			SetWindowText(st->hPause, now ? _L(TEXT("&Resume")) : _L(TEXT("&Pause")));
			return TRUE;
		}
		case IDCANCEL:
		{
			AcidDlgState *st = GetState(hDlg);
			if (st && st->running)
			{
				// Stop the pool first — closing out from under the
				// workers would leave them writing to a freed dialog.
				st->close_when_done = true;
				st->cancelled = true;
				st->paused.store(false);   // let paused workers see it
				SetWindowText(st->hStat, _L(TEXT("Stopping...")));
				return TRUE;
			}
			DestroyWindow(hDlg);
			return TRUE;
		}
		}
		break;

	case WM_CLOSE:
	{
		AcidDlgState *st = GetState(hDlg);
		if (st && st->running)
		{
			st->close_when_done = true;
			st->cancelled = true;
			st->paused.store(false);
			SetWindowText(st->hStat, _L(TEXT("Stopping...")));
			return TRUE;
		}
		DestroyWindow(hDlg);
		return TRUE;
	}

	case WM_ACID_RUNCALL:
	{
		RunCall &c = *(RunCall *)lParam;
		AcidDlgState *st = GetState(hDlg);
		if (!st || st->dying.load()) { c.ret = false; return TRUE; }
		switch (c.kind)
		{
		case RunCall::Progress: c.ret = AcidProgress(st, c.index, c.a, *c.test, 0, 0); break;
		case RunCall::Start:    AcidStart(st, c.index, *c.test); break;
		case RunCall::Running:  AcidRunning(st, c.index, c.a, c.b); break;
		case RunCall::Finished: AcidResult(st, c.index, *c.test, *c.result); break;
		}
		return TRUE;
	}

	case WM_ACID_RUNDONE:
	{
		AcidTests::Summary *sum = (AcidTests::Summary *)lParam;
		if (AcidDlgState *st = GetState(hDlg)) FinishRun(st, *sum);
		delete sum;
		return TRUE;
	}

	case WM_DESTROY:
	{
		AcidDlgState *st = GetState(hDlg);
		if (st) AbandonRun(st);   // before the state goes: its callbacks read it
		SetWindowLongPtr(hDlg, DWLP_USER, 0);
		if (st) StopScan(st);   // it reads the state, so it goes first
		delete st;
		if (hDlg == s_hGbtDlg) s_hGbtDlg = NULL;
		else                   s_hAcidDlg = NULL;
		return TRUE;
	}
	}
	return FALSE;
}

} // anonymous

// A complete pack: manifest, ROMs under tests/, references under baseline/default/.
static bool SuitePackAvailable(const std::string &dir)
{
	if (dir.empty()) return false;
	// A manifest on its own is not a usable pack: the ROMs live under
	// tests/ and the screens that decide pass and fail under
	// baseline/default/. Half an unpack should leave the menu hidden.
	const std::string need[] = {
		dir + "\\" + AcidTests::kRomDir,
		AcidTests::BaselinePath(dir, AcidTests::kDefaultBaseline)
	};
	for (const std::string &p : need)
	{
		const DWORD a = GetFileAttributesA(p.c_str());
		if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY))
			return false;
	}
	return true;
}

bool WinAcidTestsAvailable()
{
	return SuitePackAvailable(FindAcidDir());
}

bool WinGambatteTestsAvailable()
{
	return SuitePackAvailable(FindSuiteDir("gambatte"));
}

void WinShowGambatteTestsDialog()
{
	if (s_hGbtDlg)
	{
		ShowWindow(s_hGbtDlg, SW_RESTORE);
		SetForegroundWindow(s_hGbtDlg);
		return;
	}
	s_hGbtDlg = CreateDialogParam(g_hInst, MAKEINTRESOURCE(IDD_ACID_TESTS), GUI.hWnd, AcidDlgProc, 1);
	if (s_hGbtDlg) ShowWindow(s_hGbtDlg, SW_SHOW);
}

HWND WinGambatteTestsDialog()
{
	return s_hGbtDlg;
}

void WinShowAcidTestsDialog()
{
	if (s_hAcidDlg)
	{
		ShowWindow(s_hAcidDlg, SW_RESTORE);
		SetForegroundWindow(s_hAcidDlg);
		return;
	}
	s_hAcidDlg = CreateDialog(g_hInst, MAKEINTRESOURCE(IDD_ACID_TESTS), GUI.hWnd, AcidDlgProc);
	if (s_hAcidDlg) ShowWindow(s_hAcidDlg, SW_SHOW);
}

HWND WinAcidTestsDialog()
{
	return s_hAcidDlg;
}
