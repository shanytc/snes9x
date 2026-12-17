// Video > Translate > Settings...: what this computer is, which llama.cpp
// build and model to download (into <exe dir>\translate), how text is read,
// and a test on the current screen. Modeless, so downloads don't stop the game.

#include "wtranslate_internal.h"
#include "wtranslate.h"
#include "wsnes9x.h"
#include "wlocale.h"
#include "win32_display.h"
#include "rsrc/resource.h"

#include <commctrl.h>
#include <shellapi.h>
#include <stdio.h>
#include <string.h>
#include <mutex>
#include <set>
#include <thread>

extern HINSTANCE g_hInst;

namespace WinTr
{
void TestNow();
uint32 ReportSerial();
std::wstring Report();
void ClearGameCache();
bool ServerBusyWith(const char *runtime, const char *model);
bool PacksReady(const WinTranslateConfig &cfg);
void ScanGame();
bool ScanBusy();
int ScanProgress();
void ScanCancel();
std::wstring ScanStatus();
}

namespace
{
using namespace WinTr;

const UINT WM_TR_DLDONE = WM_APP + 0x51;
const UINT_PTR kTimer = 1;

HWND g_dlg = NULL;
WinTranslateConfig g_edit;

// One download (or install) at a time, on its own thread.
std::thread *g_dl = NULL;
std::atomic<bool> g_dl_cancel{ false };
std::atomic<int> g_dl_phase{ 0 };
std::atomic<uint64> g_dl_done{ 0 }, g_dl_total{ 0 };
std::atomic<int> g_dl_index{ 0 }, g_dl_count{ 0 };
std::mutex g_dl_lock;
std::wstring g_dl_error, g_dl_what, g_dl_host;
double g_dl_speed = 0;          // bytes/s, smoothed, UI thread only
uint64 g_dl_last_done = 0;
ULONGLONG g_dl_last_tick = 0;

HANDLE g_ocr_install = NULL;
uint32 g_seen_report = 0;
bool g_waiting_test = false;

// Changes apply by themselves a moment after the last one (typing a number
// waits until it's done); there is no Apply button.
ULONGLONG g_apply_at = 0;
bool g_ready = false;   // past WM_INITDIALOG: control changes are the user's

void ApplySoon(DWORD ms)
{
	if (g_ready)
		g_apply_at = GetTickCount64() + ms;
}

void ShowAutomaticFont(HWND dlg);

std::wstring Fmt(const TCHAR *fmt, ...)
{
	TCHAR buf[512];
	va_list ap;
	va_start(ap, fmt);
	_vsntprintf(buf, ARRAYSIZE(buf) - 1, fmt, ap);
	va_end(ap);
	buf[ARRAYSIZE(buf) - 1] = 0;
	return buf;
}

std::wstring SizeText(uint64 bytes)
{
	if (bytes >= 1024ull * 1024 * 1024)
		return Fmt(TEXT("%.1f GB"), bytes / (1024.0 * 1024 * 1024));
	return Fmt(TEXT("%.0f MB"), bytes / (1024.0 * 1024));
}

std::wstring LanguageName(const char *code)
{
	const std::wstring wcode = FromUtf8(code ? code : "");
	if (wcode.empty() || wcode == L"en")
		return _L(TEXT("English"));
	for (const LocaleLanguage &l : LocaleAvailableLanguages())
		if (l.code == wcode)
			return l.name;
	return wcode;
}

const TCHAR *RuntimeLabel(const char *id)
{
	if (!strcmp(id, "cpu"))
		return _L(TEXT("CPU (works on any computer)"));
	if (!strcmp(id, "vulkan"))
		return _L(TEXT("Vulkan (NVIDIA, AMD or Intel GPU)"));
	if (!strcmp(id, "cuda"))
		return _L(TEXT("CUDA 12 (NVIDIA GTX 900 or newer)"));
	return TEXT("?");
}

std::vector<std::string> SourceCodes()
{
	std::vector<std::string> codes(1, std::string());
	for (const LangInfo &l : SourceLanguages())
		codes.push_back(l.code);
	return codes;
}

int ComboSel(HWND dlg, int id)
{
	return (int)SendDlgItemMessage(dlg, id, CB_GETCURSEL, 0, 0);
}

void ComboAdd(HWND dlg, int id, const std::wstring &text)
{
	SendDlgItemMessage(dlg, id, CB_ADDSTRING, 0, (LPARAM)text.c_str());
}

const LPARAM kPackItem = -10;   // "Translate with" item: the translation packs

std::wstring PackName(const PackInfo &p)
{
	auto name = [](const char *code) { return LanguageName(!strcmp(code, "zh") ? "zh_CN" : code); };
	return Fmt(_L(TEXT("%s to %s (translation pack)")), name(p.from).c_str(), name(p.to).c_str());
}

// The packs that take the game's language (the usual ones when it is found out
// by itself) into File > Language's, as indexes into Packs().
std::vector<int> PacksShown()
{
	std::vector<int> out;
	const std::string to = PackLang(TargetLanguage().code);
	const std::vector<std::string> from = g_edit.Source[0] ? std::vector<std::string>(1, PackLang(g_edit.Source))
	                                                       : std::vector<std::string>{ "ja", "zh", "ko", "en" };
	for (const std::string &f : from)
		for (const PackInfo *p : PackRoute(f, to))
		{
			const int k = (int)(p - &Packs()[0]);
			if (std::find(out.begin(), out.end(), k) == out.end())
				out.push_back(k);
		}
	return out;
}

// The models to pick from are the downloaded ones; each item keeps its catalog index.
void FillModelChoices(HWND dlg)
{
	auto add = [&](int id, const std::wstring &text, LPARAM data) {
		const LRESULT at = SendDlgItemMessage(dlg, id, CB_ADDSTRING, 0, (LPARAM)text.c_str());
		SendDlgItemMessage(dlg, id, CB_SETITEMDATA, at, data);
	};
	SendDlgItemMessage(dlg, IDC_TR_READ_MODEL, CB_RESETCONTENT, 0, 0);
	for (size_t i = 0; i < Models().size(); i++)
		if (ModelInstalled(Models()[i]))
			add(IDC_TR_READ_MODEL, Models()[i].name, (LPARAM)i);
	SendDlgItemMessage(dlg, IDC_TR_TRANSLATOR, CB_RESETCONTENT, 0, 0);
	for (size_t i = 0; i < Models().size(); i++)
		if (ModelFileInstalled(Models()[i]))
			add(IDC_TR_TRANSLATOR, Models()[i].name, (LPARAM)i);
	// Always offered: picking it shows the pack to download.
	add(IDC_TR_TRANSLATOR, _L(TEXT("Translation packs (no AI model)")), kPackItem);
}

// The item holding catalog index data, or -1 (nothing selected).
int ComboFind(HWND dlg, int id, LPARAM data)
{
	const int n = (int)SendDlgItemMessage(dlg, id, CB_GETCOUNT, 0, 0);
	for (int k = 0; k < n; k++)
		if ((LPARAM)SendDlgItemMessage(dlg, id, CB_GETITEMDATA, k, 0) == data)
			return k;
	return -1;
}

// The catalog model a combo item stands for: NULL for none.
const ModelInfo *ComboModel(HWND dlg, int id, bool *picked = NULL)
{
	const int k = ComboSel(dlg, id);
	if (picked)
		*picked = k >= 0;
	if (k < 0)
		return NULL;
	const LPARAM d = (LPARAM)SendDlgItemMessage(dlg, id, CB_GETITEMDATA, k, 0);
	return d >= 0 && d < (LPARAM)Models().size() ? &Models()[(size_t)d] : NULL;
}

void SelectModelChoices(HWND dlg)
{
	// No translator set: the reading model translates too (MakePlan), so it shows there.
	const char *translator = g_edit.Translator[0] ? g_edit.Translator : g_edit.Model;
	LPARAM mi = -2, ti = -2;
	for (size_t i = 0; i < Models().size(); i++)
	{
		if (!strcmp(Models()[i].id, g_edit.Model))
			mi = (LPARAM)i;
		if (!strcmp(Models()[i].id, translator))
			ti = (LPARAM)i;
	}
	if (!strcmp(g_edit.Translator, kPackTranslator))
		ti = kPackItem;
	// One that isn't downloaded shows nothing picked and stays the setting.
	SendDlgItemMessage(dlg, IDC_TR_READ_MODEL, CB_SETCURSEL, ComboFind(dlg, IDC_TR_READ_MODEL, mi), 0);
	SendDlgItemMessage(dlg, IDC_TR_TRANSLATOR, CB_SETCURSEL, ComboFind(dlg, IDC_TR_TRANSLATOR, ti), 0);
}

int GetInt(HWND dlg, int id, int fallback)
{
	BOOL ok = FALSE;
	const int v = (int)GetDlgItemInt(dlg, id, &ok, FALSE);
	return ok ? v : fallback;
}

const RuntimeInfo *SelectedRuntime(HWND dlg)
{
	const int i = ComboSel(dlg, IDC_TR_RUNTIME);
	const std::vector<RuntimeInfo> &rts = Runtimes();
	return (i >= 0 && i < (int)rts.size()) ? &rts[i] : NULL;
}

const ModelInfo *SelectedModel(HWND dlg)
{
	const int i = (int)SendDlgItemMessage(dlg, IDC_TR_MODELS, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
	return (i >= 0 && i < (int)Models().size()) ? &Models()[i] : NULL;
}

// The list's rows after the models are packs (PacksShown, as last filled).
std::vector<int> g_pack_rows;

const PackInfo *SelectedPack(HWND dlg)
{
	const int i = (int)SendDlgItemMessage(dlg, IDC_TR_MODELS, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED) - (int)Models().size();
	return (i >= 0 && i < (int)g_pack_rows.size()) ? &Packs()[(size_t)g_pack_rows[(size_t)i]] : NULL;
}

bool OcrReadyFor(const char *source)
{
	return OcrTagFor(source) != NULL && OcrHasLanguage(OcrTagFor(source));
}

void FillModels(HWND dlg)
{
	HWND lv = GetDlgItem(dlg, IDC_TR_MODELS);
	const int keep = (int)SendMessage(lv, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
	ListView_DeleteAllItems(lv);
	int sel = -1;
	for (size_t i = 0; i < Models().size(); i++)
	{
		const ModelInfo &m = Models()[i];
		LVITEM it = {};
		it.mask = LVIF_TEXT;
		it.iItem = (int)i;
		std::wstring name = m.name;
		it.pszText = (LPTSTR)name.c_str();
		ListView_InsertItem(lv, &it);
		std::wstring size = SizeText(m.model.size + m.mmproj.size);
		std::wstring needs = Fmt(_L(TEXT("%d GB RAM / %d GB GPU")), m.ram_gb, m.vram_gb);
		std::wstring have = ModelInstalled(m) ? _L(TEXT("Yes")) : TEXT("");
		ListView_SetItemText(lv, (int)i, 1, (LPTSTR)size.c_str());
		ListView_SetItemText(lv, (int)i, 2, (LPTSTR)needs.c_str());
		ListView_SetItemText(lv, (int)i, 3, (LPTSTR)have.c_str());
		if (!strcmp(m.id, g_edit.Model))
			sel = (int)i;
	}
	g_pack_rows = PacksShown();
	for (size_t k = 0; k < g_pack_rows.size(); k++)
	{
		const PackInfo &p = Packs()[(size_t)g_pack_rows[k]];
		const int row = (int)(Models().size() + k);
		uint64 bytes = 0;
		for (const RemoteFile &f : p.files)
			bytes += f.size;
		LVITEM it = {};
		it.mask = LVIF_TEXT;
		it.iItem = row;
		std::wstring name = PackName(p);
		it.pszText = (LPTSTR)name.c_str();
		ListView_InsertItem(lv, &it);
		std::wstring size = SizeText(bytes);
		std::wstring needs = _L(TEXT("CPU, 0.5 GB RAM"));
		std::wstring have = PackInstalled(p) ? _L(TEXT("Yes")) : TEXT("");
		ListView_SetItemText(lv, row, 1, (LPTSTR)size.c_str());
		ListView_SetItemText(lv, row, 2, (LPTSTR)needs.c_str());
		ListView_SetItemText(lv, row, 3, (LPTSTR)have.c_str());
	}
	if (keep >= 0 && keep < ListView_GetItemCount(lv))
		sel = keep;
	if (sel >= 0)
	{
		ListView_SetItemState(lv, sel, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
		ListView_EnsureVisible(lv, sel, FALSE);
	}
}

void ShowInList(HWND dlg, const char *id)
{
	HWND lv = GetDlgItem(dlg, IDC_TR_MODELS);
	int row = -1;
	for (size_t i = 0; i < Models().size(); i++)
		if (!strcmp(Models()[i].id, id))
			row = (int)i;
	// The packs: the first one still to download.
	if (!strcmp(id, kPackTranslator))
		for (size_t k = g_pack_rows.size(); k-- > 0;)
			if (!PackInstalled(Packs()[(size_t)g_pack_rows[k]]) || row < 0)
				row = (int)(Models().size() + k);
	if (row >= 0)
	{
		ListView_SetItemState(lv, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
		ListView_EnsureVisible(lv, row, FALSE);
	}
}

bool Downloading()
{
	return g_dl != NULL;
}

// Under "Read with": the OCR line while the reader uses Windows OCR (its
// button only while there is something to install), the vision model while
// one reads, then the translator; shown rows close up.
void LayoutReading(HWND dlg, int reader, bool install)
{
	const bool ocr = reader != TR_READER_VISION_SCREEN, vision = reader != TR_READER_OCR;
	ShowWindow(GetDlgItem(dlg, IDC_TR_OCR_STATUS), ocr ? SW_SHOW : SW_HIDE);
	ShowWindow(GetDlgItem(dlg, IDC_TR_OCR_INSTALL), ocr && install ? SW_SHOW : SW_HIDE);
	ShowWindow(GetDlgItem(dlg, IDC_TR_READ_MODEL_LABEL), vision ? SW_SHOW : SW_HIDE);
	ShowWindow(GetDlgItem(dlg, IDC_TR_READ_MODEL), vision ? SW_SHOW : SW_HIDE);
	// Dialog units below the OCR line's top (snes9x.rc): its row is 22 tall, the others 18.
	const int vision_dy = ocr ? 22 : 0, translator_dy = vision_dy + (vision ? 18 : 0);
	const struct { int id, dy; } rows[] = {
		{ IDC_TR_READ_MODEL_LABEL, vision_dy + 2 }, { IDC_TR_READ_MODEL, vision_dy },
		{ IDC_TR_TRANSLATOR_LABEL, translator_dy + 2 }, { IDC_TR_TRANSLATOR, translator_dy },
	};
	RECT a;
	GetWindowRect(GetDlgItem(dlg, IDC_TR_OCR_STATUS), &a);
	MapWindowPoints(NULL, dlg, (POINT *)&a, 2);
	for (const auto &r : rows)
	{
		RECT d = { 0, 0, 0, r.dy };
		MapDialogRect(dlg, &d);
		HWND c = GetDlgItem(dlg, r.id);
		RECT cr;
		GetWindowRect(c, &cr);
		MapWindowPoints(NULL, dlg, (POINT *)&cr, 2);
		if (cr.top != a.top + d.bottom)
			SetWindowPos(c, NULL, cr.left, a.top + d.bottom, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
	}
}

void UpdateStatus(HWND dlg)
{
	const Hardware &hw = DetectHardware();
	SetDlgItemText(dlg, IDC_TR_TARGET, Fmt(_L(TEXT("%s (set in File > Language)")), LanguageName(TargetLanguage().code).c_str()).c_str());
	ShowAutomaticFont(dlg);

	// Reading
	const std::vector<std::string> codes = SourceCodes();
	const int si = ComboSel(dlg, IDC_TR_SOURCE);
	const std::string source = (si >= 0 && si < (int)codes.size()) ? codes[si] : std::string();
	const wchar_t *tag = OcrTagFor(source.c_str());
	const LangInfo *src_lang = FindLanguage(source.c_str());
	std::wstring ocr;
	bool can_install = false;
	if (!OcrAvailable())
		ocr = _L(TEXT("Windows OCR isn't available on this Windows: use a vision model to read."));
	else if (!source.empty() && (!src_lang || !src_lang->ocr_tag))
		ocr = _L(TEXT("Windows OCR can't read this language: use a vision model to read."));
	else if (tag && OcrHasLanguage(tag))
		ocr = _L(TEXT("Windows OCR for this language is installed."));
	else
	{
		ocr = _L(TEXT("Windows OCR for this language isn't installed."));
		can_install = true;
	}
	if (g_ocr_install)
		ocr = _L(TEXT("Installing Windows OCR..."));
	SetDlgItemText(dlg, IDC_TR_OCR_STATUS, ocr.c_str());
	EnableWindow(GetDlgItem(dlg, IDC_TR_OCR_INSTALL), can_install && !g_ocr_install);
	LayoutReading(dlg, std::max(0, ComboSel(dlg, IDC_TR_READER)), can_install || g_ocr_install);

	// llama.cpp
	const RuntimeInfo *rt = SelectedRuntime(dlg);
	std::wstring rts;
	if (!hw.os64)
		rts = _L(TEXT("llama.cpp needs 64-bit Windows."));
	else if (rt && RuntimeInstalled(*rt))
		rts = _L(TEXT("Installed"));
	else if (rt)
	{
		uint64 size = 0;
		for (int i = 0; i < rt->file_count; i++)
			size += rt->files[i].size;
		rts = Fmt(_L(TEXT("Not installed (%s)")), SizeText(size).c_str());
	}
	SetDlgItemText(dlg, IDC_TR_RUNTIME_STATUS, rts.c_str());
	const bool rt_have = rt && RuntimeInstalled(*rt);
	EnableWindow(GetDlgItem(dlg, IDC_TR_RUNTIME_DL), rt && !rt_have && !Downloading());
	EnableWindow(GetDlgItem(dlg, IDC_TR_RUNTIME_DEL), rt_have && !Downloading());

	const ModelInfo *m = SelectedModel(dlg);
	const bool m_have = m && ModelInstalled(*m);
	const PackInfo *pk = SelectedPack(dlg);
	const bool pk_have = pk && PackInstalled(*pk);
	EnableWindow(GetDlgItem(dlg, IDC_TR_MODEL_DL), ((hw.os64 && m && !m_have) || (pk && !pk_have && OrtRuntime())) && !Downloading());
	EnableWindow(GetDlgItem(dlg, IDC_TR_MODEL_DEL), (m_have || pk_have) && !Downloading());

	// A model set (by a setup, say) that isn't downloaded yet: say so.
	if (!Downloading())
	{
		static bool noted = false;
		// Windows OCR reads with no vision model.
		const ModelInfo *read = ComboSel(dlg, IDC_TR_READER) != TR_READER_OCR ? FindModel(g_edit.Model) : NULL;
		const ModelInfo *tr = FindModel(g_edit.Translator[0] ? g_edit.Translator : g_edit.Model);
		std::wstring note;
		if (read && !ModelInstalled(*read))
			note = Fmt(_L(TEXT("%s isn't downloaded yet.")), read->name);
		else if (tr && !ModelFileInstalled(*tr))
			note = Fmt(_L(TEXT("%s isn't downloaded yet.")), tr->name);
		else if (!strcmp(g_edit.Translator, kPackTranslator) && PacksShown().empty())
			note = Fmt(_L(TEXT("No translation pack translates into %s yet.")), LanguageName(TargetLanguage().code).c_str());
		else if (!strcmp(g_edit.Translator, kPackTranslator) && !PacksReady(g_edit))
			for (int k : PacksShown())
				if (!PackInstalled(Packs()[(size_t)k]))
				{
					note = Fmt(_L(TEXT("%s isn't downloaded yet.")), PackName(Packs()[(size_t)k]).c_str());
					break;
				}
		if (!note.empty() || noted)
			SetDlgItemText(dlg, IDC_TR_PROGRESS_TEXT, note.c_str());
		noted = !note.empty();
	}

	const bool dl = Downloading();
	ShowWindow(GetDlgItem(dlg, IDC_TR_PROGRESS), dl ? SW_SHOW : SW_HIDE);
	ShowWindow(GetDlgItem(dlg, IDC_TR_CANCEL_DL), dl ? SW_SHOW : SW_HIDE);
	EnableWindow(GetDlgItem(dlg, IDC_TR_RUNTIME), !dl);

	const bool gpu = rt && rt->gpu;
	EnableWindow(GetDlgItem(dlg, IDC_TR_GPU_LAYERS), gpu);
	const int reader = ComboSel(dlg, IDC_TR_READER);
	EnableWindow(GetDlgItem(dlg, IDC_TR_DETAIL), reader != TR_READER_OCR);
}

void ShowHardware(HWND dlg)
{
	const Hardware &hw = DetectHardware();
	std::wstring cpu = hw.cpu.empty() ? std::wstring(_L(TEXT("Unknown CPU"))) : hw.cpu;
	std::wstring text = Fmt(_L(TEXT("CPU: %s, %d cores / %d threads%s")), cpu.c_str(), hw.cores, hw.threads,
	                        hw.avx2 ? TEXT(", AVX2") : TEXT(""));
	text += L"\r\n";
	text += Fmt(_L(TEXT("Memory: %s")), SizeText(hw.ram).c_str());
	const Gpu *g = BestGpu(hw);
	text += L"    ";
	if (g)
		text += Fmt(_L(TEXT("GPU: %s (%s)")), g->name.c_str(), SizeText(g->vram).c_str());
	else
		text += _L(TEXT("GPU: none found"));
	SetDlgItemText(dlg, IDC_TR_HWINFO, text.c_str());
}

void LoadControls(HWND dlg)
{
	const std::vector<std::string> codes = SourceCodes();
	int si = 0;
	for (size_t i = 0; i < codes.size(); i++)
		if (codes[i] == g_edit.Source)
			si = (int)i;
	SendDlgItemMessage(dlg, IDC_TR_SOURCE, CB_SETCURSEL, si, 0);

	SendDlgItemMessage(dlg, IDC_TR_READER, CB_SETCURSEL, std::max(0, std::min(g_edit.Reader, TR_READER_COUNT - 1)), 0);
	SendDlgItemMessage(dlg, IDC_TR_TRIGGER, CB_SETCURSEL, g_edit.Trigger == TR_TRIGGER_HOTKEY ? 1 : 0, 0);

	int ri = 0;
	for (size_t i = 0; i < Runtimes().size(); i++)
		if (!strcmp(Runtimes()[i].id, g_edit.Runtime))
			ri = (int)i;
	SendDlgItemMessage(dlg, IDC_TR_RUNTIME, CB_SETCURSEL, ri, 0);

	const int gl = g_edit.GpuLayers == TR_GPU_LAYERS_AUTO ? 0 : g_edit.GpuLayers == TR_GPU_LAYERS_NONE ? 2 : 1;
	SendDlgItemMessage(dlg, IDC_TR_GPU_LAYERS, CB_SETCURSEL, gl, 0);
	SendDlgItemMessage(dlg, IDC_TR_DETAIL, CB_SETCURSEL, std::max(0, std::min(2, g_edit.VisionDetail - 2)), 0);
	SendDlgItemMessage(dlg, IDC_TR_MIRROR, CB_SETCURSEL, std::max(0, std::min(SOURCE_COUNT - 1, g_edit.DownloadSource)), 0);
	SelectModelChoices(dlg);

	CheckDlgButton(dlg, IDC_TR_PAUSE, g_edit.PauseWhileTranslating ? BST_CHECKED : BST_UNCHECKED);
	SetDlgItemInt(dlg, IDC_TR_THREADS, std::max(0, g_edit.Threads), FALSE);
	SetDlgItemInt(dlg, IDC_TR_SCAN_MS, std::max(16, g_edit.ScanIntervalMs), FALSE);
	SetDlgItemInt(dlg, IDC_TR_MIN_TEXT, std::max(0, g_edit.MinTextPx), FALSE);

	// A font from another computer that isn't installed here stays listed.
	LRESULT fi = 0;
	if (g_edit.Font[0])
	{
		fi = SendDlgItemMessage(dlg, IDC_TR_FONT, CB_FINDSTRINGEXACT, 0, (LPARAM)g_edit.Font);
		if (fi == CB_ERR || fi == 0)
			fi = SendDlgItemMessage(dlg, IDC_TR_FONT, CB_ADDSTRING, 0, (LPARAM)g_edit.Font);
	}
	SendDlgItemMessage(dlg, IDC_TR_FONT, CB_SETCURSEL, fi == CB_ERR ? 0 : fi, 0);
	FillModels(dlg);
}

// Item 0 is "Automatic (<the face the translation language gets>)".
void ShowAutomaticFont(HWND dlg)
{
	const LRESULT sel = SendDlgItemMessage(dlg, IDC_TR_FONT, CB_GETCURSEL, 0, 0);
	const std::wstring label = Fmt(_L(TEXT("Automatic (%s)")), FontFor(TargetLanguage().font).c_str());
	if (SendDlgItemMessage(dlg, IDC_TR_FONT, CB_GETCOUNT, 0, 0) > 0)
	{
		wchar_t cur[128] = {};
		if (SendDlgItemMessage(dlg, IDC_TR_FONT, CB_GETLBTEXTLEN, 0, 0) < (LRESULT)ARRAYSIZE(cur))
			SendDlgItemMessage(dlg, IDC_TR_FONT, CB_GETLBTEXT, 0, (LPARAM)cur);
		if (label == cur)
			return;   // File > Language hasn't changed
		SendDlgItemMessage(dlg, IDC_TR_FONT, CB_DELETESTRING, 0, 0);
	}
	SendDlgItemMessage(dlg, IDC_TR_FONT, CB_INSERTSTRING, 0, (LPARAM)label.c_str());
	SendDlgItemMessage(dlg, IDC_TR_FONT, CB_SETCURSEL, sel == CB_ERR ? 0 : sel, 0);
}

void FillFonts(HWND dlg)
{
	std::set<std::wstring> faces;
	HDC dc = GetDC(NULL);
	LOGFONTW lf = {};
	lf.lfCharSet = DEFAULT_CHARSET;
	EnumFontFamiliesExW(dc, &lf, [](const LOGFONTW *f, const TEXTMETRICW *, DWORD, LPARAM p) -> int {
		if (f->lfFaceName[0] && f->lfFaceName[0] != L'@')   // '@' faces are for vertical text
			((std::set<std::wstring> *)p)->insert(f->lfFaceName);
		return 1;
	}, (LPARAM)&faces, 0);
	ReleaseDC(NULL, dc);
	ShowAutomaticFont(dlg);
	for (const std::wstring &f : faces)
		SendDlgItemMessage(dlg, IDC_TR_FONT, CB_ADDSTRING, 0, (LPARAM)f.c_str());
}

void SaveControls(HWND dlg)
{
	const std::vector<std::string> codes = SourceCodes();
	const int si = ComboSel(dlg, IDC_TR_SOURCE);
	strncpy(g_edit.Source, (si >= 0 && si < (int)codes.size()) ? codes[si].c_str() : "", sizeof(g_edit.Source) - 1);
	g_edit.Source[sizeof(g_edit.Source) - 1] = 0;
	g_edit.Reader = std::max(0, ComboSel(dlg, IDC_TR_READER));
	g_edit.Trigger = ComboSel(dlg, IDC_TR_TRIGGER) == 1 ? TR_TRIGGER_HOTKEY : TR_TRIGGER_AUTO;
	if (const RuntimeInfo *rt = SelectedRuntime(dlg))
	{
		strncpy(g_edit.Runtime, rt->id, sizeof(g_edit.Runtime) - 1);
		g_edit.Runtime[sizeof(g_edit.Runtime) - 1] = 0;
	}
	if (const ModelInfo *m = ComboModel(dlg, IDC_TR_READ_MODEL))
	{
		strncpy(g_edit.Model, m->id, sizeof(g_edit.Model) - 1);
		g_edit.Model[sizeof(g_edit.Model) - 1] = 0;
	}
	const int gl = ComboSel(dlg, IDC_TR_GPU_LAYERS);
	g_edit.GpuLayers = gl == 1 ? TR_GPU_LAYERS_ALL : gl == 2 ? TR_GPU_LAYERS_NONE : TR_GPU_LAYERS_AUTO;
	g_edit.VisionDetail = 2 + std::max(0, ComboSel(dlg, IDC_TR_DETAIL));
	g_edit.DownloadSource = std::max(0, ComboSel(dlg, IDC_TR_MIRROR));
	bool tr_picked = false;
	const ModelInfo *tr = ComboModel(dlg, IDC_TR_TRANSLATOR, &tr_picked);
	const int tk = ComboSel(dlg, IDC_TR_TRANSLATOR);
	const bool packs = tk >= 0 && (LPARAM)SendDlgItemMessage(dlg, IDC_TR_TRANSLATOR, CB_GETITEMDATA, tk, 0) == kPackItem;
	if (tr_picked)
	{
		strncpy(g_edit.Translator, packs ? kPackTranslator : tr ? tr->id : "", sizeof(g_edit.Translator) - 1);
		g_edit.Translator[sizeof(g_edit.Translator) - 1] = 0;
	}
	g_edit.PauseWhileTranslating = IsDlgButtonChecked(dlg, IDC_TR_PAUSE) == BST_CHECKED;
	g_edit.Threads = std::min(256, GetInt(dlg, IDC_TR_THREADS, 0));
	g_edit.ScanIntervalMs = std::max(16, std::min(60000, GetInt(dlg, IDC_TR_SCAN_MS, 300)));
	g_edit.MinTextPx = std::min(64, GetInt(dlg, IDC_TR_MIN_TEXT, 0));
	g_edit.Font[0] = 0;
	const LRESULT fi = SendDlgItemMessage(dlg, IDC_TR_FONT, CB_GETCURSEL, 0, 0);
	if (fi > 0 && SendDlgItemMessage(dlg, IDC_TR_FONT, CB_GETLBTEXTLEN, fi, 0) < (LRESULT)ARRAYSIZE(g_edit.Font))
		SendDlgItemMessage(dlg, IDC_TR_FONT, CB_GETLBTEXT, fi, (LPARAM)g_edit.Font);
}

bool SameConfig(const WinTranslateConfig &a, const WinTranslateConfig &b)
{
	return a.Enabled == b.Enabled && !strcmp(a.Source, b.Source) && a.Reader == b.Reader && a.Trigger == b.Trigger &&
	       !strcmp(a.Runtime, b.Runtime) && !strcmp(a.Model, b.Model) && a.PauseWhileTranslating == b.PauseWhileTranslating &&
	       a.Threads == b.Threads && a.GpuLayers == b.GpuLayers && a.VisionDetail == b.VisionDetail &&
	       a.ScanIntervalMs == b.ScanIntervalMs && a.MinTextPx == b.MinTextPx && !_tcscmp(a.Font, b.Font) && a.Preset == b.Preset &&
	       a.DownloadSource == b.DownloadSource && !strcmp(a.Translator, b.Translator);
}

void Apply(HWND dlg)
{
	SaveControls(dlg);
	const bool want_on = IsDlgButtonChecked(dlg, IDC_TR_ENABLE) == BST_CHECKED;
	const bool was_on = TranslateCfg.Enabled;
	WinTranslateConfig cfg = g_edit;
	cfg.Enabled = was_on;
	// A model or runtime still to be downloaded is switched to once it is:
	// picking one to download doesn't turn Translate off.
	const ModelInfo *m = FindModel(cfg.Model);
	if (!m || !ModelFileInstalled(*m))
		strcpy(cfg.Model, TranslateCfg.Model);
	const bool packs = !strcmp(cfg.Translator, kPackTranslator);
	const ModelInfo *t = cfg.Translator[0] && !packs ? FindModel(cfg.Translator) : NULL;
	if (packs ? !PacksReady(cfg) : cfg.Translator[0] && (!t || !ModelFileInstalled(*t)))
		strcpy(cfg.Translator, TranslateCfg.Translator);
	const RuntimeInfo *rt = FindRuntime(cfg.Runtime);
	if (!rt || !RuntimeInstalled(*rt))
		strcpy(cfg.Runtime, TranslateCfg.Runtime);
	// Applying clears what is shown: only when something changed.
	const bool changed = !SameConfig(cfg, TranslateCfg);
	if (changed)
	{
		TranslateCfg = cfg;
		WinTranslateSettingsChanged();
	}
	if (want_on != was_on)
		WinTranslateSetEnabled(want_on);
	CheckDlgButton(dlg, IDC_TR_ENABLE, TranslateCfg.Enabled ? BST_CHECKED : BST_UNCHECKED);
	if (changed || want_on != was_on)
		WinSaveConfigFile();
}

void DeleteTree(const std::wstring &dir)
{
	WIN32_FIND_DATAW fd;
	HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
	if (h != INVALID_HANDLE_VALUE)
	{
		do
		{
			const std::wstring name = fd.cFileName;
			if (name == L"." || name == L"..")
				continue;
			const std::wstring path = dir + L"\\" + name;
			if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
				DeleteTree(path);
			else
			{
				SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
				DeleteFileW(path.c_str());
			}
		} while (FindNextFileW(h, &fd));
		FindClose(h);
	}
	RemoveDirectoryW(dir.c_str());
}

bool CheckRoom(HWND dlg, uint64 bytes)
{
	const std::wstring dir = TranslateDir();
	if (!FolderWritable(dir))
	{
		MessageBox(dlg, Fmt(_L(TEXT("SuperSnes9x can't write to %s. Move SuperSnes9x to a folder you can write to, then try again.")),
		                    dir.c_str()).c_str(), _L(TEXT("Translate")), MB_OK | MB_ICONWARNING);
		return false;
	}
	ULARGE_INTEGER free_bytes;
	if (GetDiskFreeSpaceExW(dir.c_str(), &free_bytes, NULL, NULL) && free_bytes.QuadPart < bytes + bytes / 10)
	{
		MessageBox(dlg, Fmt(_L(TEXT("Not enough free disk space: %s is needed.")), SizeText(bytes).c_str()).c_str(),
		           _L(TEXT("Translate")), MB_OK | MB_ICONWARNING);
		return false;
	}
	return true;
}

bool Progress_(int phase, uint64 done, uint64 total)
{
	g_dl_phase = phase;
	g_dl_done = done;
	g_dl_total = total;
	return !g_dl_cancel.load();
}

void StartDownload(HWND dlg, const std::wstring &what, std::function<bool(std::wstring &)> work)
{
	if (g_dl)
		return;
	g_dl_cancel = false;
	g_dl_phase = PHASE_DOWNLOAD;
	g_dl_done = 0;
	g_dl_total = 1;
	g_dl_index = 1;
	g_dl_speed = 0;
	g_dl_last_done = 0;
	g_dl_last_tick = GetTickCount64();
	{
		std::lock_guard<std::mutex> lock(g_dl_lock);
		g_dl_what = what;
		g_dl_host.clear();
		g_dl_error.clear();
	}
	g_dl = new std::thread([dlg, work] {
		std::wstring err;
		const bool ok = work(err);
		{
			std::lock_guard<std::mutex> lock(g_dl_lock);
			g_dl_error = err;
		}
		PostMessage(dlg, WM_TR_DLDONE, ok ? 1 : 0, 0);
	});
	SendDlgItemMessage(dlg, IDC_TR_PROGRESS, PBM_SETRANGE32, 0, 1000);
	SendDlgItemMessage(dlg, IDC_TR_PROGRESS, PBM_SETPOS, 0, 0);
	UpdateStatus(dlg);
}

void DownloadRuntime(HWND dlg)
{
	const RuntimeInfo *rt = SelectedRuntime(dlg);
	if (!rt)
		return;
	if (ServerBusyWith(rt->id, NULL))
	{
		MessageBox(dlg, _L(TEXT("Turn off Video > Translate before replacing the llama.cpp it is using.")), _L(TEXT("Translate")),
		           MB_OK | MB_ICONINFORMATION);
		return;
	}
	uint64 size = 0;
	for (int i = 0; i < rt->file_count; i++)
		size += rt->files[i].size;
	if (!CheckRoom(dlg, size * 3))
		return;
	const RuntimeInfo info = *rt;
	g_dl_count = info.file_count;
	StartDownload(dlg, RuntimeLabel(info.id), [info](std::wstring &err) {
		const std::wstring tmp = TranslateDir() + L"\\downloads";
		std::vector<std::wstring> zips;
		for (int i = 0; i < info.file_count; i++)
		{
			g_dl_index = i + 1;
			const std::wstring zip = tmp + L"\\" + FromUtf8(info.files[i].name);
			if (!Download(info.files[i], zip, Progress_, err))
				return false;
			zips.push_back(zip);
		}
		// A clean folder: DLLs of an older build must not be picked up.
		const std::wstring dir = RuntimeDir(info);
		DeleteTree(dir);
		for (size_t i = 0; i < zips.size(); i++)
		{
			g_dl_phase = PHASE_UNPACK;
			g_dl_index = (int)i + 1;
			if (!Unzip(zips[i], dir, err))
				return false;
		}
		FILE *f = _wfopen((dir + L"\\installed.txt").c_str(), L"wb");
		if (!f)
		{
			err = L"could not write " + dir;
			return false;
		}
		fputs(kLlamaBuild, f);
		fclose(f);
		for (const std::wstring &z : zips)
			DeleteFileW(z.c_str());
		RemoveDirectoryW(tmp.c_str());
		return true;
	});
}

// A pack's five files, and ONNX Runtime first if this is the first pack.
void DownloadPack(HWND dlg, const PackInfo &p)
{
	const OrtRuntimeInfo *rt = OrtRuntime();
	if (!rt)
		return;
	const bool need_ort = !OrtInstalled();
	uint64 bytes = need_ort ? rt->zip.size * 3 : 0;   // the zip and what it unpacks to
	for (const RemoteFile &f : p.files)
		bytes += f.size;
	if (!CheckRoom(dlg, bytes))
		return;
	const PackInfo info = p;
	const OrtRuntimeInfo ort = *rt;
	const int source = std::max(0, ComboSel(dlg, IDC_TR_MIRROR));
	g_dl_count = PACK_FILES + (need_ort ? 1 : 0);
	StartDownload(dlg, PackName(info), [info, ort, need_ort, source](std::wstring &err) {
		int index = 1;
		if (need_ort)
		{
			// Only its DLL is kept, in a folder of its own.
			g_dl_index = index++;
			const std::wstring tmp = TranslateDir() + L"\\downloads";
			const std::wstring zip = tmp + L"\\" + FromUtf8(ort.zip.name), unpacked = tmp + L"\\onnxruntime";
			if (!Download(ort.zip, zip, Progress_, err))
				return false;
			g_dl_phase = PHASE_UNPACK;
			DeleteTree(unpacked);
			if (!Unzip(zip, unpacked, err))
				return false;
			std::wstring inner = FromUtf8(ort.dll_in_zip);
			std::replace(inner.begin(), inner.end(), L'/', L'\\');
			const std::wstring dll = OrtDll();
			CreateDirectoryW((TranslateDir() + L"\\bin").c_str(), NULL);
			CreateDirectoryW(dll.substr(0, dll.find_last_of(L'\\')).c_str(), NULL);
			if (!CopyFileW((unpacked + L"\\" + inner).c_str(), dll.c_str(), FALSE))
			{
				err = L"could not write " + dll;
				return false;
			}
			DeleteTree(unpacked);
			DeleteFileW(zip.c_str());
			RemoveDirectoryW(tmp.c_str());
		}
		// One server for every file; "fastest" tries each on the first.
		g_dl_phase = PHASE_PROBE;
		std::string host;
		for (int i = 0; i < PACK_FILES; i++)
		{
			std::string used;
			const std::string url = ModelUrl(info.files[i].url, i == 0 ? source : host == "hf-mirror.com" ? SOURCE_HF_MIRROR : SOURCE_HF, used);
			if (i == 0)
			{
				host = used;
				std::lock_guard<std::mutex> lock(g_dl_lock);
				g_dl_host = FromUtf8(host);
			}
			RemoteFile f = info.files[i];
			f.url = url.c_str();
			g_dl_index = index++;
			g_dl_phase = PHASE_DOWNLOAD;
			if (!Download(f, PackPath(info, i), Progress_, err))
				return false;
		}
		return true;
	});
}

void DownloadModel(HWND dlg)
{
	if (const PackInfo *p = SelectedPack(dlg))
	{
		DownloadPack(dlg, *p);
		return;
	}
	const ModelInfo *m = SelectedModel(dlg);
	if (!m)
		return;
	if (!CheckRoom(dlg, m->model.size + m->mmproj.size))
		return;
	const ModelInfo info = *m;
	const int source = std::max(0, ComboSel(dlg, IDC_TR_MIRROR));
	g_dl_count = 2;
	StartDownload(dlg, info.name, [info, source](std::wstring &err) {
		// One server for both files; "fastest" tries each on the big one.
		g_dl_phase = PHASE_PROBE;
		std::string host;
		const std::string model_url = ModelUrl(info.model.url, source, host);
		{
			std::lock_guard<std::mutex> lock(g_dl_lock);
			g_dl_host = FromUtf8(host);
		}
		std::string mmproj_host;
		const std::string mmproj_url = ModelUrl(info.mmproj.url, host == "hf-mirror.com" ? SOURCE_HF_MIRROR : SOURCE_HF, mmproj_host);
		RemoteFile model = info.model, mmproj = info.mmproj;
		model.url = model_url.c_str();
		mmproj.url = mmproj_url.c_str();
		g_dl_index = 1;
		g_dl_phase = PHASE_DOWNLOAD;
		if (!Download(model, ModelPath(info, false), Progress_, err))
			return false;
		g_dl_index = 2;
		return Download(mmproj, ModelPath(info, true), Progress_, err);
	});
}

void FinishDownload(HWND dlg, bool ok)
{
	if (g_dl)
	{
		g_dl->join();
		delete g_dl;
		g_dl = NULL;
	}
	std::wstring err;
	{
		std::lock_guard<std::mutex> lock(g_dl_lock);
		err = g_dl_error;
	}
	if (ok)
		SetDlgItemText(dlg, IDC_TR_PROGRESS_TEXT, _L(TEXT("Done.")));
	else if (g_dl_cancel)
		SetDlgItemText(dlg, IDC_TR_PROGRESS_TEXT, _L(TEXT("Stopped. Download again to continue where it left off.")));
	else
		SetDlgItemText(dlg, IDC_TR_PROGRESS_TEXT, (std::wstring(_L(TEXT("Download failed:"))) + L" " + err).c_str());
	FillModels(dlg);
	SaveControls(dlg);
	FillModelChoices(dlg);
	SelectModelChoices(dlg);
	UpdateStatus(dlg);
	if (ok)
		ApplySoon(0);   // now it can be used
}

// Scan Game's button and line: off and "Scanning..." until the scan is done.
void ShowScan(HWND dlg, bool force)
{
	static bool busy_shown = false;
	static std::wstring status_shown;
	const bool busy = ScanBusy();
	if (force || busy != busy_shown)
	{
		busy_shown = busy;
		HWND b = GetDlgItem(dlg, IDC_TR_SCAN);
		if (busy && GetFocus() == b)
			SendMessage(dlg, WM_NEXTDLGCTL, 0, FALSE);   // a disabled button can't keep the focus
		SetWindowText(b, busy ? _L(TEXT("Scanning...")) : _L(TEXT("Scan &Game")));
		EnableWindow(b, !busy);
	}
	const std::wstring status = ScanStatus();
	const bool changed = force || status != status_shown;
	if (changed)
	{
		status_shown = status;
		SetDlgItemText(dlg, IDC_TR_SCAN_STATUS, status.c_str());
	}
	// The progress row (bar, line, Stop) is the scan's while no download needs it.
	static bool row_shown = false;
	if (Downloading())
		row_shown = false;
	else if (busy)
	{
		const int progress = ScanProgress();
		ShowWindow(GetDlgItem(dlg, IDC_TR_PROGRESS), progress >= 0 ? SW_SHOW : SW_HIDE);
		ShowWindow(GetDlgItem(dlg, IDC_TR_CANCEL_DL), SW_SHOW);
		if (progress >= 0)
			SendDlgItemMessage(dlg, IDC_TR_PROGRESS, PBM_SETPOS, progress, 0);
		if (changed || !row_shown)
			SetDlgItemText(dlg, IDC_TR_PROGRESS_TEXT, status.c_str());
		row_shown = true;
	}
	else if (row_shown || force)
	{
		ShowWindow(GetDlgItem(dlg, IDC_TR_PROGRESS), SW_HIDE);
		ShowWindow(GetDlgItem(dlg, IDC_TR_CANCEL_DL), SW_HIDE);
		if (row_shown)
			SetDlgItemText(dlg, IDC_TR_PROGRESS_TEXT, status.c_str());   // "Scan complete" stays in view
		row_shown = false;
	}
}

void ShowProgress(HWND dlg)
{
	if (!g_dl)
		return;
	const uint64 done = g_dl_done, total = std::max<uint64>(1, g_dl_total);
	SendDlgItemMessage(dlg, IDC_TR_PROGRESS, PBM_SETPOS, (WPARAM)(done * 1000 / total), 0);
	std::wstring what, host;
	{
		std::lock_guard<std::mutex> lock(g_dl_lock);
		what = g_dl_what;
		host = g_dl_host;
	}
	std::wstring text;
	const int phase = g_dl_phase;
	const std::wstring part = g_dl_count > 1 ? Fmt(TEXT(" (%d/%d)"), (int)g_dl_index, (int)g_dl_count) : std::wstring();

	// Speed over the last second or so, to compare servers by.
	const ULONGLONG now = GetTickCount64();
	if (done < g_dl_last_done)
		g_dl_last_done = done;   // the next file began
	if (now - g_dl_last_tick >= 500)
	{
		const double rate = (done - g_dl_last_done) * 1000.0 / (double)(now - g_dl_last_tick);
		g_dl_speed = g_dl_speed > 0 ? g_dl_speed * 0.5 + rate * 0.5 : rate;
		g_dl_last_done = done;
		g_dl_last_tick = now;
	}
	const std::wstring speed = g_dl_speed > 0 ? Fmt(TEXT(", %.1f MB/s"), g_dl_speed / (1024.0 * 1024)) : std::wstring();

	if (phase == PHASE_PROBE)
		text = _L(TEXT("Finding the fastest server..."));
	else if (phase == PHASE_DOWNLOAD && !host.empty())
		text = Fmt(_L(TEXT("Downloading %s%s from %s: %s of %s")), what.c_str(), part.c_str(), host.c_str(), SizeText(done).c_str(),
		           SizeText(total).c_str()) + speed;
	else if (phase == PHASE_DOWNLOAD)
		text = Fmt(_L(TEXT("Downloading %s%s: %s of %s")), what.c_str(), part.c_str(), SizeText(done).c_str(), SizeText(total).c_str()) + speed;
	else if (phase == PHASE_VERIFY)
		text = Fmt(_L(TEXT("Checking %s%s...")), what.c_str(), part.c_str());
	else
		text = Fmt(_L(TEXT("Unpacking %s...")), what.c_str());
	SetDlgItemText(dlg, IDC_TR_PROGRESS_TEXT, text.c_str());
}

void DeleteSelected(HWND dlg, bool runtime)
{
	if (runtime)
	{
		const RuntimeInfo *rt = SelectedRuntime(dlg);
		if (!rt)
			return;
		if (ServerBusyWith(rt->id, NULL))
		{
			MessageBox(dlg, _L(TEXT("Turn off Video > Translate first: it is using this.")), _L(TEXT("Translate")), MB_OK | MB_ICONINFORMATION);
			return;
		}
		if (MessageBox(dlg, Fmt(_L(TEXT("Remove %s?")), RuntimeLabel(rt->id)).c_str(), _L(TEXT("Translate")), MB_YESNO | MB_ICONQUESTION) != IDYES)
			return;
		DeleteTree(RuntimeDir(*rt));
	}
	else if (const PackInfo *p = SelectedPack(dlg))
	{
		if (MessageBox(dlg, Fmt(_L(TEXT("Delete %s?")), PackName(*p).c_str()).c_str(), _L(TEXT("Translate")), MB_YESNO | MB_ICONQUESTION) != IDYES)
			return;
		PackUnload();   // let go of its files
		for (int i = 0; i < PACK_FILES; i++)
			DeleteFileW(PackPath(*p, i).c_str());
		const std::wstring path = PackPath(*p, 0);
		RemoveDirectoryW(path.substr(0, path.find_last_of(L'\\')).c_str());
	}
	else
	{
		const ModelInfo *m = SelectedModel(dlg);
		if (!m)
			return;
		if (ServerBusyWith(NULL, m->id))
		{
			MessageBox(dlg, _L(TEXT("Turn off Video > Translate first: it is using this.")), _L(TEXT("Translate")), MB_OK | MB_ICONINFORMATION);
			return;
		}
		if (MessageBox(dlg, Fmt(_L(TEXT("Delete %s?")), m->name).c_str(), _L(TEXT("Translate")), MB_YESNO | MB_ICONQUESTION) != IDYES)
			return;
		DeleteFileW(ModelPath(*m, false).c_str());
		DeleteFileW(ModelPath(*m, true).c_str());
		const std::wstring path = ModelPath(*m, false);
		RemoveDirectoryW(path.substr(0, path.find_last_of(L'\\')).c_str());
	}
	FillModels(dlg);
	SaveControls(dlg);
	FillModelChoices(dlg);
	SelectModelChoices(dlg);
	UpdateStatus(dlg);
}

bool ConfirmClose(HWND dlg)
{
	if (!g_dl)
		return true;
	if (MessageBox(dlg, _L(TEXT("Stop the download? It continues where it left off next time.")), _L(TEXT("Translate")),
	               MB_YESNO | MB_ICONQUESTION) != IDYES)
		return false;
	g_dl_cancel = true;
	g_dl->join();
	delete g_dl;
	g_dl = NULL;
	return true;
}

void Close(HWND dlg)
{
	KillTimer(dlg, kTimer);
	if (g_ocr_install)
	{
		CloseHandle(g_ocr_install);
		g_ocr_install = NULL;
	}
	DestroyWindow(dlg);
	RestoreSNESDisplay();
}

INT_PTR CALLBACK DlgProc(HWND dlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
	case WM_INITDIALOG:
	{
		LocalizeDialog(dlg);
		g_edit = TranslateCfg;
		const Hardware &hw = DetectHardware();

		ComboAdd(dlg, IDC_TR_SOURCE, _L(TEXT("Auto")));
		for (const LangInfo &l : SourceLanguages())
			ComboAdd(dlg, IDC_TR_SOURCE, LanguageName(l.code));

		const int rec = RecommendPreset(hw);
		if (g_edit.Preset == TR_PRESET_UNSET)   // first time: what suits this computer
			ApplyPreset(rec, g_edit, hw, OcrReadyFor(g_edit.Source));
		const TCHAR *presets[TR_PRESET_COUNT] = {
			_L(TEXT("Older computer (CPU only)")),
			_L(TEXT("Fast CPU, no GPU")),
			_L(TEXT("GPU with 3-6 GB")),
			_L(TEXT("GPU with 6 GB or more")),
		};
		for (int i = 0; i < TR_PRESET_COUNT; i++)
			ComboAdd(dlg, IDC_TR_PRESET, i == rec ? Fmt(_L(TEXT("%s (suggested)")), presets[i]) : std::wstring(presets[i]));
		SendDlgItemMessage(dlg, IDC_TR_PRESET, CB_SETCURSEL, g_edit.Preset >= 0 && g_edit.Preset < TR_PRESET_COUNT ? g_edit.Preset : rec, 0);

		ComboAdd(dlg, IDC_TR_READER, _L(TEXT("Windows OCR (fastest)")));
		ComboAdd(dlg, IDC_TR_READER, _L(TEXT("Vision model, on text Windows OCR finds")));
		ComboAdd(dlg, IDC_TR_READER, _L(TEXT("Vision model finds the text (no OCR)")));

		ComboAdd(dlg, IDC_TR_TRIGGER, _L(TEXT("By itself, when new text appears")));
		ComboAdd(dlg, IDC_TR_TRIGGER, _L(TEXT("Only with the Translate Now hotkey")));

		for (const RuntimeInfo &r : Runtimes())
			ComboAdd(dlg, IDC_TR_RUNTIME, RuntimeLabel(r.id));

		ComboAdd(dlg, IDC_TR_GPU_LAYERS, _L(TEXT("As many as fit")));
		ComboAdd(dlg, IDC_TR_GPU_LAYERS, _L(TEXT("All")));
		ComboAdd(dlg, IDC_TR_GPU_LAYERS, _L(TEXT("None")));

		ComboAdd(dlg, IDC_TR_DETAIL, _L(TEXT("Low (fast)")));
		ComboAdd(dlg, IDC_TR_DETAIL, _L(TEXT("Normal")));
		ComboAdd(dlg, IDC_TR_DETAIL, _L(TEXT("High (slow)")));

		FillModelChoices(dlg);

		// Same files everywhere; each download is checked against its SHA-256.
		ComboAdd(dlg, IDC_TR_MIRROR, _L(TEXT("Fastest")));
		ComboAdd(dlg, IDC_TR_MIRROR, TEXT("huggingface.co"));
		ComboAdd(dlg, IDC_TR_MIRROR, TEXT("hf-mirror.com"));

		HWND lv = GetDlgItem(dlg, IDC_TR_MODELS);
		ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
		// Widths in dialog units; the list is 227 wide.
		const struct { const TCHAR *title; int width; } cols[] = {
			{ _L(TEXT("Model")), 60 }, { _L(TEXT("Size")), 38 }, { _L(TEXT("Needs")), 78 }, { _L(TEXT("Downloaded")), 44 },
		};
		RECT r = { 0, 0, 4, 8 };
		MapDialogRect(dlg, &r);
		for (int i = 0; i < 4; i++)
		{
			LVCOLUMN c = {};
			c.mask = LVCF_TEXT | LVCF_WIDTH;
			c.pszText = (LPTSTR)cols[i].title;
			c.cx = cols[i].width * r.right / 4;
			ListView_InsertColumn(lv, i, &c);
		}

		CheckDlgButton(dlg, IDC_TR_ENABLE, TranslateCfg.Enabled ? BST_CHECKED : BST_UNCHECKED);
		ShowHardware(dlg);
		FillFonts(dlg);
		LoadControls(dlg);
		UpdateStatus(dlg);
		ShowScan(dlg, true);
		g_seen_report = ReportSerial();
		SetTimer(dlg, kTimer, 150, NULL);
		g_apply_at = 0;
		g_ready = true;
		return TRUE;
	}

	case WM_TIMER:
		if (wParam == kTimer)
		{
			if (g_apply_at && GetTickCount64() >= g_apply_at)
			{
				g_apply_at = 0;
				Apply(dlg);
				UpdateStatus(dlg);
			}
			ShowProgress(dlg);
			ShowScan(dlg, false);
			if (g_ocr_install && WaitForSingleObject(g_ocr_install, 0) == WAIT_OBJECT_0)
			{
				CloseHandle(g_ocr_install);
				g_ocr_install = NULL;
				OcrLanguages(true);
				UpdateStatus(dlg);
			}
			const uint32 serial = ReportSerial();
			if (serial != g_seen_report)
			{
				g_seen_report = serial;
				if (g_waiting_test)
				{
					g_waiting_test = false;
					SetDlgItemText(dlg, IDC_TR_TEST_OUT, Report().c_str());
				}
			}
		}
		return TRUE;

	case WM_TR_DLDONE:
		FinishDownload(dlg, wParam != 0);
		return TRUE;

	case WM_NOTIFY:
	{
		const NMHDR *nh = (const NMHDR *)lParam;
		// The list is for downloading; "Vision model" picks the one used.
		if (nh->idFrom == IDC_TR_MODELS && nh->code == LVN_ITEMCHANGED)
			UpdateStatus(dlg);
		break;
	}

	case WM_COMMAND:
		switch (LOWORD(wParam))
		{
		case IDC_TR_SOURCE:
			// Which packs are listed follows the game's language.
			if (HIWORD(wParam) == CBN_SELCHANGE)
			{
				SaveControls(dlg);
				FillModels(dlg);
				UpdateStatus(dlg);
				ApplySoon(150);
			}
			return TRUE;
		case IDC_TR_RUNTIME:
		case IDC_TR_READER:
		case IDC_TR_TRIGGER:
		case IDC_TR_GPU_LAYERS:
		case IDC_TR_DETAIL:
		case IDC_TR_MIRROR:
		case IDC_TR_FONT:
			if (HIWORD(wParam) == CBN_SELCHANGE)
			{
				UpdateStatus(dlg);
				ApplySoon(150);
			}
			return TRUE;
		case IDC_TR_READ_MODEL:
		case IDC_TR_TRANSLATOR:
			if (HIWORD(wParam) == CBN_SELCHANGE)
			{
				// Shown in the list too, ready to download if it isn't yet.
				SaveControls(dlg);
				ShowInList(dlg, LOWORD(wParam) == IDC_TR_TRANSLATOR && g_edit.Translator[0] ? g_edit.Translator : g_edit.Model);
				UpdateStatus(dlg);
				ApplySoon(150);
			}
			return TRUE;
		case IDC_TR_ENABLE:
		case IDC_TR_PAUSE:
			if (HIWORD(wParam) == BN_CLICKED)
				ApplySoon(0);
			return TRUE;
		case IDC_TR_THREADS:
		case IDC_TR_SCAN_MS:
		case IDC_TR_MIN_TEXT:
			if (HIWORD(wParam) == EN_CHANGE)
				ApplySoon(800);
			return TRUE;
		case IDC_TR_APPLY_PRESET:
		{
			SaveControls(dlg);
			const int p = ComboSel(dlg, IDC_TR_PRESET);
			ApplyPreset(p, g_edit, DetectHardware(), OcrReadyFor(g_edit.Source));
			LoadControls(dlg);
			UpdateStatus(dlg);
			ApplySoon(0);
			return TRUE;
		}
		case IDC_TR_OCR_INSTALL:
		{
			SaveControls(dlg);
			const LangInfo *l = FindLanguage(g_edit.Source[0] ? g_edit.Source : "ja");
			if (l && l->ocr_tag && !g_ocr_install)
				g_ocr_install = OcrInstallLanguage(dlg, l->ocr_tag);
			UpdateStatus(dlg);
			return TRUE;
		}
		case IDC_TR_RUNTIME_DL:
			DownloadRuntime(dlg);
			return TRUE;
		case IDC_TR_RUNTIME_DEL:
			DeleteSelected(dlg, true);
			return TRUE;
		case IDC_TR_MODEL_DL:
			DownloadModel(dlg);
			return TRUE;
		case IDC_TR_MODEL_DEL:
			DeleteSelected(dlg, false);
			return TRUE;
		case IDC_TR_CANCEL_DL:
			if (!Downloading() && ScanBusy())
				ScanCancel();
			else
				g_dl_cancel = true;
			return TRUE;
		case IDC_TR_SCAN:
			CheckDlgButton(dlg, IDC_TR_ENABLE, BST_CHECKED);
			Apply(dlg);
			if (TranslateCfg.Enabled)
			{
				// Shown at once: the look at the game holds this thread a while.
				HWND b = GetDlgItem(dlg, IDC_TR_SCAN);
				SendMessage(dlg, WM_NEXTDLGCTL, 0, FALSE);
				SetWindowText(b, _L(TEXT("Scanning...")));
				EnableWindow(b, FALSE);
				UpdateWindow(b);
				if (!Downloading())
				{
					SendDlgItemMessage(dlg, IDC_TR_PROGRESS, PBM_SETRANGE32, 0, 1000);
					SendDlgItemMessage(dlg, IDC_TR_PROGRESS, PBM_SETPOS, 0, 0);
					ShowWindow(GetDlgItem(dlg, IDC_TR_PROGRESS), SW_SHOW);
					UpdateWindow(GetDlgItem(dlg, IDC_TR_PROGRESS));
				}
				ScanGame();
				ShowScan(dlg, true);
			}
			return TRUE;
		case IDC_TR_CLEAR_CACHE:
			ClearGameCache();
			SetDlgItemText(dlg, IDC_TR_TEST_OUT, _L(TEXT("This game's saved translations and text map are gone.")));
			return TRUE;
		case IDC_TR_FOLDER:
		{
			const std::wstring dir = TranslateDir();
			CreateDirectoryW(dir.c_str(), NULL);
			ShellExecuteW(dlg, L"open", dir.c_str(), NULL, NULL, SW_SHOWNORMAL);
			return TRUE;
		}
		case IDC_TR_TEST:
			CheckDlgButton(dlg, IDC_TR_ENABLE, BST_CHECKED);
			Apply(dlg);
			if (TranslateCfg.Enabled)
			{
				SetDlgItemText(dlg, IDC_TR_TEST_OUT, _L(TEXT("Working... the first time, loading the model can take a while.")));
				g_seen_report = ReportSerial();
				g_waiting_test = true;
				TestNow();
			}
			return TRUE;
		case IDOK:       // Close
		case IDCANCEL:   // Esc, the title bar's X
			if (!ConfirmClose(dlg))
				return TRUE;
			if (g_apply_at)
				Apply(dlg);   // a number still being typed
			Close(dlg);
			return TRUE;
		}
		break;

	case WM_CLOSE:
		SendMessage(dlg, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), 0);
		return TRUE;

	case WM_DESTROY:
		g_dlg = NULL;
		g_ready = false;
		g_apply_at = 0;
		return TRUE;
	}
	return FALSE;
}
}

void WinShowTranslateDialog(HWND parent)
{
	if (g_dlg)
	{
		ShowWindow(g_dlg, SW_RESTORE);
		SetForegroundWindow(g_dlg);
		return;
	}
	INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_PROGRESS_CLASS };
	InitCommonControlsEx(&icc);
	RestoreGUIDisplay();
	g_dlg = CreateDialog(g_hInst, MAKEINTRESOURCE(IDD_TRANSLATE), parent, DlgProc);
	if (g_dlg)
		ShowWindow(g_dlg, SW_SHOW);
	else
		RestoreSNESDisplay();
}

HWND WinTranslateDialog()
{
	return g_dlg;
}
