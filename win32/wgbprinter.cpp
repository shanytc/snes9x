#define NOMINMAX 1   // before windows.h, as port.h defines it
#include "wgbprinter.h"
#include "wsnes9x.h"
#include "wlocale.h"
#include "win32_display.h"
#include "debug_viewer_export.h"
#include "rsrc/resource.h"

#include "../snes9x.h"
#include "../display.h"
#include "../sgb/sgb.h"
#include "../common/video/gb_printout.hpp"

#include <commctrl.h>
#include <commdlg.h>
#include <winspool.h>
#include <tchar.h>
#include <windowsx.h>
#include <algorithm>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "winspool.lib")

extern HINSTANCE g_hInst;

unsigned int GBPrinterMagnification = 2;
unsigned int GBPrinterInk           = 0;
bool         GBPrinterInstant       = false;
int          GBPrinterWindow[4]     = {};
char         GBPrinterSendTo[768]   = "";

namespace {

namespace gp = gbprintout;
typedef std::basic_string<TCHAR> tstring;

const UINT_PTR kTimer   = 1;
const UINT     kSent    = WM_APP + 1;   // a print job ended: wParam = it worked
using gp::kMaxZoom;
using gp::kWidth;
const TCHAR    kPaperClass[] = TEXT("SuperSnes9xPrinterPaper");

HWND                 g_dlg      = NULL;
gp::Paper            g_out;            // what is out of the printer
std::vector<uint8_t> &g_paper = g_out.strip;
int                  g_scrollX  = 0;
int                  g_scrollY  = 0;
int                  g_minW     = 0;
int                  g_minH     = 0;
int                  g_markFrom = 0;   // the rows a right-click menu is about, outlined
int                  g_markTo   = 0;
bool                 g_feedDown = false;
tstring              g_notice;         // how the last sent print went, until the next one

SIZE                 g_paperGap;       // the window's client size beyond the paper view

int InkNow() { return GBPrinterInk < (unsigned)gp::kInkCount ? (int)GBPrinterInk : 0; }

RGBQUAD Shade(int level, int ink)
{
	const gp::Color c = gp::shade(level, ink);
	RGBQUAD         q = { c.b, c.g, c.r, 0 };
	return q;
}

int Zoom() { return std::max(1, std::min<int>(GBPrinterMagnification, kMaxZoom)); }
int Rows() { return g_out.rows(); }

// The view, top to bottom: the desk, the paper with its torn edge, the printer's slot.
int Px(int at96)
{
	HDC       dc  = GetDC(NULL);
	const int dpi = GetDeviceCaps(dc, LOGPIXELSY);
	ReleaseDC(NULL, dc);
	return MulDiv(at96, dpi, 96);
}
int TornEdge() { return Rows() ? Px(6) : 0; }
int SlotHeight() { return Px(gp::kBodyHeight); }
int ViewHeight(HWND view)
{
	RECT rc;
	GetClientRect(view, &rc);
	return std::max(1, (int)rc.bottom - SlotHeight());
}

RECT BodyPart(HWND view, int x, int w)
{
	const int y = ViewHeight(view) + Px(gp::kFeedY);
	return { Px(x), y, Px(x + w), y + Px(gp::kFeedH) };
}
RECT FeedButton(HWND view) { return BodyPart(view, gp::kFeedX, gp::kFeedW); }
RECT PowerSwitch(HWND view) { return BodyPart(view, gp::kPowerX, gp::kSwitchX + gp::kSwitchW - gp::kPowerX); }   // its label too

HWND PaperView() { return g_dlg ? GetDlgItem(g_dlg, IDC_GBPRINTER_PAPER) : NULL; }

// Ranges for the paper as it is; to_end follows a print coming out.
void SyncScroll(HWND view, bool to_end)
{
	// Showing one bar narrows the view for the other: twice settles both.
	for (int pass = 0; pass < 2; pass++)
	{
		RECT rc;
		GetClientRect(view, &rc);
		const int w = kWidth * Zoom(), h = Rows() * Zoom() + TornEdge(), page = ViewHeight(view);
		g_scrollX = std::max(0, std::min(g_scrollX, w - (int)rc.right));
		g_scrollY = std::max(0, std::min(to_end ? h : g_scrollY, h - page));
		SCROLLINFO si = { sizeof(si), SIF_RANGE | SIF_PAGE | SIF_POS };
		si.nMax  = w - 1;
		si.nPage = rc.right;
		si.nPos  = g_scrollX;
		SetScrollInfo(view, SB_HORZ, &si, TRUE);
		si.fMask |= SIF_DISABLENOSCROLL;   // always there: the paper would jump sideways as it came
		si.nMax  = std::max(0, h - 1);
		si.nPage = page;
		si.nPos  = g_scrollY;
		SetScrollInfo(view, SB_VERT, &si, TRUE);
	}
	InvalidateRect(view, NULL, FALSE);
}

bool AtEnd(HWND view)
{
	return g_scrollY >= Rows() * Zoom() + TornEdge() - ViewHeight(view);
}

// Where the paper's first dot is in the view: blank paper leads it, as long as what is still in the case.
POINT PaperOrigin(HWND view)
{
	RECT rc;
	GetClientRect(view, &rc);
	const int w = kWidth * Zoom(), h = Rows() * Zoom(), edge = TornEdge(), page = ViewHeight(view);
	return { w < rc.right ? (rc.right - w) / 2 : -g_scrollX,
	         (h + edge < page ? page - h : edge - g_scrollY) + gp::kInside * Zoom() };   // it comes out at the bottom
}

void PaintPaper(HWND view)
{
	PAINTSTRUCT ps;
	HDC dc = BeginPaint(view, &ps);
	RECT rc;
	GetClientRect(view, &rc);
	HDC     mem = CreateCompatibleDC(dc);
	HBITMAP bmp = CreateCompatibleBitmap(dc, std::max(1L, rc.right), std::max(1L, rc.bottom));
	HGDIOBJ old = SelectObject(mem, bmp);
	auto box = [&](int x0, int y0, int x1, int y1, COLORREF colour) {
		RECT b = { x0, y0, x1, y1 };
		SetBkColor(mem, colour);
		ExtTextOut(mem, 0, 0, ETO_OPAQUE, &b, NULL, 0, NULL);
	};
	const COLORREF desk = RGB(44, 52, 66), shadow = RGB(30, 36, 47), body = RGB(196, 198, 204);
	box(0, 0, rc.right, rc.bottom, desk);

	const int zoom = Zoom(), w = kWidth * zoom, h = Rows() * zoom, edge = TornEdge(), page = ViewHeight(view);
	const POINT at = PaperOrigin(view);
	const int   x = at.x, y = at.y, top = y - gp::kInside * zoom;
	if (h)
	{
		box(x + Px(4), top, x + w + Px(4), page, shadow);
		box(x, top, x + w, page, RGB(255, 255, 255));
		// Torn off the last strip: a row of teeth above the first line.
		HGDIOBJ pen = SelectObject(mem, GetStockObject(NULL_PEN)), brush = SelectObject(mem, GetStockObject(WHITE_BRUSH));
		for (int t = 0; t < w; t += edge)
		{
			const POINT tooth[3] = { { x + t, top + 1 }, { x + std::min(w, t + edge / 2), top - edge + 1 }, { x + std::min(w, t + edge) + 1, top + 1 } };
			Polygon(mem, tooth, 3);
		}
		SelectObject(mem, pen);
		SelectObject(mem, brush);
	}
	const int first = std::max(0, -y / zoom);
	const int count = std::min(Rows() - first, (int)rc.bottom / zoom + 2);
	if (count > 0)
	{
		const int            ink = InkNow();
		std::vector<uint8_t> dots((size_t)count * kWidth);
		for (int i = 0; i < count * kWidth; i++)
			dots[i] = gp::level(g_paper[(size_t)first * kWidth + i], first + i / kWidth, i % kWidth, ink);
		struct { BITMAPINFOHEADER h; RGBQUAD shade[256]; } bi = {};
		bi.h.biSize     = sizeof(bi.h);
		bi.h.biWidth    = kWidth;
		bi.h.biHeight   = -count;
		bi.h.biPlanes   = 1;
		bi.h.biBitCount = 8;
		for (int i = 0; i < 256; i++)
			bi.shade[i] = Shade(i, ink);
		SetStretchBltMode(mem, COLORONCOLOR);
		StretchDIBits(mem, x, y + first * zoom, w, count * zoom, 0, 0, kWidth, count,
		              dots.data(), (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY);
	}
	if (g_markTo > g_markFrom)
	{
		RECT mark = { x, y + g_markFrom * zoom, x + w, y + g_markTo * zoom };
		SetDCBrushColor(mem, RGB(255, 140, 0));
		for (int i = 0; i < Px(3); i++, InflateRect(&mark, -1, -1))
			FrameRect(mem, &mark, (HBRUSH)GetStockObject(DC_BRUSH));
	}

	// The printer the paper rises from.
	const int lip = Px(5), mid = rc.right / 2, half = std::min<int>(rc.right / 2, kWidth * zoom / 2 + Px(12));
	box(0, page, rc.right, rc.bottom, body);
	box(0, page, rc.right, page + 1, RGB(232, 233, 236));
	box(mid - half, page, mid + half, page + lip, RGB(58, 60, 68));
	const bool     power = S9xSGBPrinterPower();
	const COLORREF lamp = !power ? RGB(96, 92, 98) : S9xSGBPrinterGetFault() ? ((GetTickCount() / 400) & 1 ? RGB(255, 70, 50) : RGB(90, 40, 40))
	                    : S9xSGBPrinterPrinting() ? RGB(70, 200, 90) : RGB(150, 60, 70);
	const int lx = rc.right - Px(gp::kLampX), ly = page + Px(gp::kLampY);
	box(lx, ly, lx + Px(gp::kLampW), ly + Px(gp::kLampH), lamp);
	RECT feed = FeedButton(view);
	box(feed.left, feed.top, feed.right, feed.bottom, g_feedDown ? RGB(104, 20, 74) : RGB(158, 34, 112));
	HFONT   font = CreateFont(-Px(10), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, TEXT("Tahoma"));
	HGDIOBJ was  = SelectObject(mem, font);
	SetBkMode(mem, TRANSPARENT);
	SetTextColor(mem, RGB(255, 255, 255));
	const UINT middle = DT_CENTER | DT_VCENTER | DT_SINGLELINE;
	DrawText(mem, TEXT("FEED"), -1, &feed, middle);   // the words as on the real one
	RECT word = BodyPart(view, gp::kPowerX, gp::kSwitchX - gp::kPowerX), sw = BodyPart(view, gp::kSwitchX, gp::kSwitchW), knob = sw;
	SetTextColor(mem, RGB(70, 72, 80));
	DrawText(mem, TEXT("POWER"), -1, &word, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
	box(sw.left, sw.top, sw.right, sw.bottom, RGB(120, 122, 130));
	InflateRect(&knob, -Px(1), -Px(1));
	(power ? knob.left : knob.right) = power ? knob.right - Px(13) : knob.left + Px(13);
	box(knob.left, knob.top, knob.right, knob.bottom, RGB(236, 237, 240));
	(power ? sw.right : sw.left) = power ? knob.left : knob.right;
	SetBkMode(mem, TRANSPARENT);
	SetTextColor(mem, RGB(255, 255, 255));
	DrawText(mem, power ? TEXT("ON") : TEXT("OFF"), -1, &sw, middle);
	DeleteObject(SelectObject(mem, was));
	BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
	SelectObject(mem, old);
	DeleteObject(bmp);
	DeleteDC(mem);
	EndPaint(view, &ps);
}

void Scroll(HWND view, int bar, int code)
{
	SCROLLINFO si = { sizeof(si), SIF_ALL };
	GetScrollInfo(view, bar, &si);
	int       pos  = si.nPos;
	const int line = 16 * Zoom();
	switch (code)
	{
		case SB_LINEUP:        pos -= line; break;
		case SB_LINEDOWN:      pos += line; break;
		case SB_PAGEUP:        pos -= (int)si.nPage; break;
		case SB_PAGEDOWN:      pos += (int)si.nPage; break;
		case SB_THUMBTRACK:
		case SB_THUMBPOSITION: pos = si.nTrackPos; break;
		case SB_TOP:           pos = 0; break;
		case SB_BOTTOM:        pos = si.nMax; break;
		default:               return;
	}
	(bar == SB_VERT ? g_scrollY : g_scrollX) = pos;
	SyncScroll(view, false);
}

void SetZoom(int zoom);
void ShowMenu(HWND view, POINT pt);

const UINT_PTR kFeedTimer = 1;

void Feed(HWND view)
{
	if (S9xSGBPrinterFeed())
		SyncScroll(view, true);
}

void FlipPower(HWND view)
{
	const bool on = !S9xSGBPrinterPower();
	S9xSGBPrinterSetPower(on);
	if (on && g_feedDown && S9xSGBPrinterSelfTest())
		SyncScroll(view, true);
	g_feedDown = false;
}

LRESULT CALLBACK PaperProc(HWND view, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
		case WM_PAINT:      PaintPaper(view); return 0;
		case WM_ERASEBKGND: return 1;
		case WM_LBUTTONDOWN:
		{
			const POINT at = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
			const RECT  feed = FeedButton(view), power = PowerSwitch(view);
			if (PtInRect(&power, at))
				FlipPower(view);
			else if (PtInRect(&feed, at) && !S9xSGBPrinterPower())
				g_feedDown = !g_feedDown;
			else if (PtInRect(&feed, at))
			{
				g_feedDown = true;
				SetCapture(view);
				SetTimer(view, kFeedTimer, gp::kFeedAgainMs, NULL);
				Feed(view);
			}
			InvalidateRect(view, NULL, FALSE);
			return 0;
		}
		case WM_LBUTTONUP:
			if (GetCapture() == view)
				ReleaseCapture();
			return 0;
		case WM_CAPTURECHANGED:
			KillTimer(view, kFeedTimer);
			g_feedDown = false;
			InvalidateRect(view, NULL, FALSE);
			return 0;
		case WM_TIMER:
			Feed(view);
			return 0;
		case WM_CONTEXTMENU:
		{
			POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) }, in = pt;
			RECT  rc;
			GetClientRect(view, &rc);
			ScreenToClient(view, &in);
			if (!PtInRect(&rc, in))
				break;   // the scroll bars have their own
			ShowMenu(view, pt);
			return 0;
		}
		case WM_VSCROLL:    Scroll(view, SB_VERT, LOWORD(wParam)); return 0;
		case WM_HSCROLL:    Scroll(view, SB_HORZ, LOWORD(wParam)); return 0;
		case WM_MOUSEWHEEL:
			if (LOWORD(wParam) & MK_CONTROL)
			{
				SetZoom(Zoom() + (GET_WHEEL_DELTA_WPARAM(wParam) > 0 ? 1 : -1));
				return 0;
			}
			g_scrollY -= GET_WHEEL_DELTA_WPARAM(wParam) * 48 * Zoom() / WHEEL_DELTA;
			SyncScroll(view, false);
			return 0;
	}
	return DefWindowProc(view, msg, wParam, lParam);
}

tstring Translated(const char *english) { return _L(Utf8ToWide(english)); }

bool GameBoyRunning() { return !Settings.StopEmulation && (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive); }

tstring StatusText()
{
	const gp::State now = gp::state(GameBoyRunning());
	if (now.printing)
		g_notice.clear();
	return now.ready && !g_notice.empty() ? g_notice : Translated(now.text);
}

void EnableItem(int id, bool on)
{
	HWND item = GetDlgItem(g_dlg, id);
	if ((IsWindowEnabled(item) != FALSE) == on)
		return;
	if (!on && GetFocus() == item)
		SetFocus(GetDlgItem(g_dlg, IDC_GBPRINTER_ZOOM));
	EnableWindow(item, on);
}

void Refresh(bool force)
{
	const bool  printing = S9xSGBPrinterPrinting();
	static bool was_printing = false;
	if (printing != was_printing || S9xSGBPrinterGetFault())
		InvalidateRect(PaperView(), NULL, FALSE);   // the lamp
	was_printing = printing;
	SendDlgItemMessage(g_dlg, IDC_GBPRINTER_PROGRESS, PBM_SETPOS, S9xSGBPrinterProgress(), 0);
	HWND       view = PaperView();
	const bool end  = force || AtEnd(view);
	if (g_out.update(force))
	{
		SyncScroll(view, end);
		TCHAR info[64] = {};
		_sntprintf(info, _countof(info) - 1, _L(TEXT("%d mm of paper")), g_out.millimeters());
		SetDlgItemText(g_dlg, IDC_GBPRINTER_INFO, info);
	}
	const int rows = Rows();
	EnableItem(IDC_GBPRINTER_HURRY, printing);
	EnableItem(IDC_GBPRINTER_TEAR,  rows > 0 && !printing);
	EnableItem(IDC_GBPRINTER_COPY,  rows > 0 && !printing);
	EnableItem(IDC_GBPRINTER_SAVE,  rows > 0 && !printing);
	EnableItem(IDC_GBPRINTER_PDF,   rows > 0 && !printing);
	EnableItem(IDC_GBPRINTER_PRINT, rows > 0 && !printing);

	TCHAR         now[128] = {};
	const tstring text = StatusText();
	GetDlgItemText(g_dlg, IDC_GBPRINTER_STATUS, now, _countof(now));
	if (text != now)
		SetDlgItemText(g_dlg, IDC_GBPRINTER_STATUS, text.c_str());
}

int Picture(const std::vector<uint8_t> &strip, std::vector<uint32_t> &out) { return gp::picture(strip, InkNow(), out); }

bool WritePdfFile(const TCHAR *path, const std::vector<uint32_t> &pic, int h)
{
	const std::string pdf = gp::pdf(pic, h, InkNow());
	if (pdf.empty())
		return false;
	HANDLE file = CreateFile(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	if (file == INVALID_HANDLE_VALUE)
		return false;
	DWORD      wrote = 0;
	const bool ok    = WriteFile(file, pdf.data(), (DWORD)pdf.size(), &wrote, NULL) && wrote == pdf.size();
	return CloseHandle(file) && ok;
}

// Rows [first, last) of the strip on a printer page, w device units wide. The dots go
// out enlarged: drivers smooth a small picture they stretch.
bool PrintRows(HDC dc, const std::vector<uint8_t> &strip, int ink, int first, int last, int x, int y, int w, int h)
{
	const int pw = kWidth * gp::kDotPixels, ph = (last - first) * gp::kDotPixels;
	struct { BITMAPINFOHEADER h; RGBQUAD shade[256]; } bi = {};
	bi.h.biSize     = sizeof(bi.h);
	bi.h.biWidth    = pw;
	bi.h.biHeight   = ph;   // bottom-up: some drivers refuse the other way
	bi.h.biPlanes   = 1;
	bi.h.biBitCount = 8;
	for (int i = 0; i < 256; i++)
		bi.shade[i] = Shade(i, ink);
	std::vector<uint8_t> dots((size_t)pw * ph);
	for (int py = 0; py < ph; py++)
		for (int px = 0; px < pw; px++)
		{
			const int row = last - 1 - py / gp::kDotPixels, col = px / gp::kDotPixels;
			dots[(size_t)py * pw + px] = gp::level(strip[(size_t)row * kWidth + col], row, col, ink);
		}
	SetStretchBltMode(dc, COLORONCOLOR);
	return StretchDIBits(dc, x, y, w, h, 0, 0, pw, ph, dots.data(), (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY) > 0;
}

// The strip on the pages of a Windows printer, real size times the magnification as far
// as the page is wide. A page ends at the blank paper between two prints when it can.
bool PrintStrip(HDC dc, const std::vector<uint8_t> &strip, int zoom, int ink, const TCHAR *title)
{
	const int    pageW = GetDeviceCaps(dc, HORZRES), pageH = GetDeviceCaps(dc, VERTRES);
	const double dot   = gp::kDotMm / 25.4 * zoom;   // inches
	const double scale = std::min(1.0, pageW / (kWidth * dot * GetDeviceCaps(dc, LOGPIXELSX)));
	const double dx    = dot * scale * GetDeviceCaps(dc, LOGPIXELSX), dy = dot * scale * GetDeviceCaps(dc, LOGPIXELSY);
	const int    most  = std::max(1, (int)(pageH / dy));

	DOCINFO doc = { sizeof(doc) };
	doc.lpszDocName = title;
	if (StartDoc(dc, &doc) <= 0)
		return false;
	for (const gp::Page &page : gp::pages(strip, most))
	{
		const int w = (int)(kWidth * dx + 0.5), h = (int)((page.last - page.first) * dy + 0.5);
		if (StartPage(dc) <= 0 || !PrintRows(dc, strip, ink, page.first, page.last, (pageW - w) / 2, 0, w, h) || EndPage(dc) <= 0)
		{
			AbortDoc(dc);
			return false;
		}
	}
	return EndDoc(dc) > 0;
}

// By value, as in Save: the game may print on behind the dialog.
void Print(HWND hDlg, const std::vector<uint8_t> strip)
{
	std::vector<uint32_t> pic;
	if (Picture(strip, pic) <= 0)
		return;
	PRINTDLG pd = { sizeof(pd) };
	pd.hwndOwner = hDlg;
	pd.Flags     = PD_RETURNDC | PD_NOPAGENUMS | PD_NOSELECTION | PD_USEDEVMODECOPIESANDCOLLATE;
	// Windows 11 runs this dialog in its own process: closing the emulator under it
	// would leave both hanging.
	HWND       main   = GetWindow(hDlg, GW_OWNER);
	const bool locked = main && !EnableWindow(main, FALSE);
	const BOOL picked = PrintDlg(&pd);
	if (locked)
		EnableWindow(main, TRUE);
	bool ok = true;
	if (picked)
		ok = pd.hDC && PrintStrip(pd.hDC, strip, Zoom(), InkNow(), _L(TEXT("Game Boy Printer")));
	else
		ok = CommDlgExtendedError() == 0;   // 0: cancelled
	const DWORD error = GetLastError();
	if (pd.hDC)      DeleteDC(pd.hDC);
	if (pd.hDevMode)  GlobalFree(pd.hDevMode);
	if (pd.hDevNames) GlobalFree(pd.hDevNames);
	// Cancelled at the driver's own prompt (a PDF printer's file name) is no failure.
	if (!ok && error != ERROR_CANCELLED && error != ERROR_PRINT_CANCELLED)
		MessageBox(hDlg, _L(TEXT("Failed to print the printout.")), _L(TEXT("Game Boy Printer")), MB_OK | MB_ICONERROR);
}

void Save(HWND hDlg, bool as_pdf, const std::vector<uint8_t> strip)
{
	std::vector<uint32_t> pic;
	const int h = Picture(strip, pic);
	TCHAR     path[MAX_PATH] = {};
	if (h <= 0 || !(as_pdf
	    ? ShowSaveDialog(hDlg, path, MAX_PATH, TEXT("printout.pdf"), TEXT("PDF (*.pdf)\0*.pdf\0\0"), TEXT("pdf"))
	    : ShowSaveDialog(hDlg, path, MAX_PATH, TEXT("printout.png"), TEXT("PNG (*.png)\0*.png\0\0"), TEXT("png"))))
		return;
	if (!(as_pdf ? WritePdfFile(path, pic, h) : WritePngFile(path, kWidth, h, kWidth, pic.data())))
		MessageBox(hDlg, _L(TEXT("Failed to save the printout.")), _L(TEXT("Game Boy Printer")), MB_OK | MB_ICONERROR);
}

void Copy(HWND hDlg, const std::vector<uint8_t> &strip)
{
	std::vector<uint32_t> pic;
	const int h = Picture(strip, pic);
	if (h > 0)
		CopyViewerImage(hDlg, kWidth, h, kWidth, pic.data(), "Printout");
}

void TearOff()
{
	S9xSGBPrinterTearOff();
	Refresh(true);
}

void PickInk(int ink)
{
	GBPrinterInk = (unsigned)ink;
	SendDlgItemMessage(g_dlg, IDC_GBPRINTER_INK, CB_SETCURSEL, ink, 0);
	InvalidateRect(PaperView(), NULL, FALSE);
}

// The paper's right-click menu, for the print under the mouse: the rows around it up to
// the blank paper fed between prints. On blank paper it is for the whole strip.
void ShowMenu(HWND view, POINT pt)
{
	POINT in = pt;
	ScreenToClient(view, &in);
	const POINT at  = PaperOrigin(view);
	const int   row = in.y >= at.y && in.y < ViewHeight(view) ? (in.y - at.y) / Zoom() : -1;
	int         from = 0, to = Rows();
	const bool  one  = in.x >= at.x && in.x < at.x + kWidth * Zoom() && gp::print_at(g_paper, row, from, to);
	const std::vector<uint8_t> strip(g_paper.begin() + (size_t)from * kWidth, g_paper.begin() + (size_t)to * kWidth);

	enum { COPY = 1, PRINT, PNG, PDF, TEAR, INK };
	const UINT usable = Rows() > 0 && !S9xSGBPrinterPrinting() ? MF_ENABLED : MF_GRAYED;
	HMENU      menu   = CreatePopupMenu(), inks = CreatePopupMenu();
	for (int i = 0; i < gp::kInkCount; i++)
		AppendMenu(inks, MF_STRING | (i == InkNow() ? MF_CHECKED : 0), INK + i, Translated(gp::kInks[i].name).c_str());
	AppendMenu(menu, MF_STRING | MF_GRAYED, 0, one ? _L(TEXT("This print")) : _L(TEXT("The whole paper")));
	AppendMenu(menu, MF_SEPARATOR, 0, NULL);
	AppendMenu(menu, MF_STRING | usable, COPY, _L(TEXT("&Copy")));
	AppendMenu(menu, MF_STRING | usable, PRINT, _L(TEXT("P&rint...")));
	AppendMenu(menu, MF_STRING | usable, PNG, _L(TEXT("Save P&NG...")));
	AppendMenu(menu, MF_STRING | usable, PDF, _L(TEXT("Save P&DF...")));
	AppendMenu(menu, MF_SEPARATOR, 0, NULL);
	AppendMenu(menu, MF_POPUP, (UINT_PTR)inks, _L(TEXT("C&olor")));
	AppendMenu(menu, MF_STRING | usable, TEAR, _L(TEXT("&Tear Off")));

	g_markFrom = one ? from : 0;
	g_markTo   = one ? to : 0;
	InvalidateRect(view, NULL, FALSE);
	const int pick = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_dlg, NULL);
	DestroyMenu(menu);
	g_markFrom = g_markTo = 0;
	if (!g_dlg)
		return;   // the port was taken meanwhile
	InvalidateRect(view, NULL, FALSE);
	switch (pick)
	{
		case 0:     break;
		case COPY:  Copy(g_dlg, strip); break;
		case PRINT: Print(g_dlg, strip); break;
		case PNG:   Save(g_dlg, false, strip); break;
		case PDF:   Save(g_dlg, true, strip); break;
		case TEAR:  TearOff(); break;
		default:    PickInk(pick - INK); break;
	}
}

void Notice(const TCHAR *text)
{
	g_notice = text;
	S9xSetInfoString(WideToUtf8(text));   // the game may cover this window
}

// A print on its way to where the list says. The Windows printer gets its own thread:
// one that is off or on the network can take seconds to answer.
void Send(const std::vector<uint8_t> &strip)
{
	std::vector<uint32_t> pic;
	const int h = Picture(strip, pic);
	if (h <= 0)
		return;   // only blank paper
	if (!strncmp(GBPrinterSendTo, "printer:", 8))
	{
		const tstring name  = (const TCHAR *)Utf8ToWide(GBPrinterSendTo + 8);
		const tstring title = _L(TEXT("Game Boy Printer"));
		const HWND    dlg   = g_dlg;
		const int     zoom  = Zoom(), ink = InkNow();
		g_notice = _L(TEXT("Sending to the printer..."));
		std::thread([=] {
			HDC  dc = CreateDC(TEXT("WINSPOOL"), name.c_str(), NULL, NULL);
			bool ok = dc && PrintStrip(dc, strip, zoom, ink, title.c_str());
			if (dc && !ok)
			{
				const DWORD error = GetLastError();
				ok = error == ERROR_CANCELLED || error == ERROR_PRINT_CANCELLED;
			}
			if (dc)
				DeleteDC(dc);
			PostMessage(dlg, kSent, ok, 0);
		}).detach();
		return;
	}
	const bool as_pdf = !strcmp(GBPrinterSendTo, "pdf");
	TCHAR      path[MAX_PATH] = {};
	const int  at = NumberedScreenshotPath(as_pdf ? TEXT("printout.pdf") : TEXT("printout.png"), path, MAX_PATH);
	if (as_pdf ? WritePdfFile(path, pic, h) : WritePngFile(path, kWidth, h, kWidth, pic.data()))
		Notice((tstring(_L(TEXT("Saved"))) + TEXT(" ") + (path + at)).c_str());
	else
		Notice(_L(TEXT("Failed to save the printout.")));
}

// Stands for whatever the real printer would need: new batteries, a cable pushed home.
void SetFault(int fault)
{
	S9xSGBPrinterSetFault(fault);
	SetDlgItemText(g_dlg, IDC_GBPRINTER_FAULT, fault ? _L(TEXT("Fix the &Error")) : _L(TEXT("Simulate &Error")));
	InvalidateRect(PaperView(), NULL, FALSE);
}

// The manual's error messages. With one on, the button is what fixes it.
void FaultButton(HWND button)
{
	if (S9xSGBPrinterGetFault())
	{
		SetFault(SGB::kFaultNone);
		return;
	}
	HMENU menu = CreatePopupMenu();
	for (int i = 0; i < gp::kFaultCount; i++)
		AppendMenu(menu, MF_STRING, i + 1, Translated(gp::kFaultMenu[i]).c_str());
	RECT rc;
	GetWindowRect(button, &rc);
	const int pick = (int)TrackPopupMenu(menu, TPM_RETURNCMD, rc.left, rc.bottom, 0, g_dlg, NULL);
	DestroyMenu(menu);
	if (pick && g_dlg)
		SetFault(pick);
}

void SendFinished()
{
	std::vector<uint8_t> strip;
	if (g_out.finished(strip, Settings.Paused) && GBPrinterSendTo[0])
		Send(strip);
}

const int kSendToFixed = 3;   // list items before the printers

void FillSendTo(HWND list)
{
	SendMessage(list, CB_RESETCONTENT, 0, 0);
	SendMessage(list, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("This window only")));
	SendMessage(list, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("PNG file")));
	SendMessage(list, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("PDF file")));

	const DWORD flags = PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS;
	DWORD       size = 0, count = 0;
	EnumPrinters(flags, NULL, 4, NULL, 0, &size, &count);
	std::vector<BYTE> buf(size + 1);
	if (size && EnumPrinters(flags, NULL, 4, buf.data(), size, &size, &count))
		for (DWORD i = 0; i < count; i++)
			SendMessage(list, CB_ADDSTRING, 0, (LPARAM)((PRINTER_INFO_4 *)buf.data())[i].pPrinterName);

	int pick = !strcmp(GBPrinterSendTo, "png") ? 1 : !strcmp(GBPrinterSendTo, "pdf") ? 2 : 0;
	if (!strncmp(GBPrinterSendTo, "printer:", 8))
	{
		// One that is gone keeps its place, for when it is back.
		Utf8ToWide name(GBPrinterSendTo + 8);
		pick = (int)SendMessage(list, CB_FINDSTRINGEXACT, kSendToFixed - 1, (LPARAM)(const TCHAR *)name);
		if (pick < kSendToFixed)
			pick = (int)SendMessage(list, CB_ADDSTRING, 0, (LPARAM)(const TCHAR *)name);
	}
	SendMessage(list, CB_SETCURSEL, pick, 0);

	// Printer names run long: the open list is as wide as they need.
	HDC     dc  = GetDC(list);
	HGDIOBJ old = SelectObject(dc, (HGDIOBJ)SendMessage(list, WM_GETFONT, 0, 0));
	int     w   = 0;
	for (int i = 0; i < (int)SendMessage(list, CB_GETCOUNT, 0, 0); i++)
	{
		tstring text(SendMessage(list, CB_GETLBTEXTLEN, i, 0) + 1, 0);
		SendMessage(list, CB_GETLBTEXT, i, (LPARAM)&text[0]);
		SIZE size_px;
		GetTextExtentPoint32(dc, text.c_str(), (int)text.size() - 1, &size_px);
		w = std::max(w, (int)size_px.cx);
	}
	SelectObject(dc, old);
	ReleaseDC(list, dc);
	SendMessage(list, CB_SETDROPPEDWIDTH, w + GetSystemMetrics(SM_CXVSCROLL) + 8, 0);
}

void PickSendTo(HWND list)
{
	const int pick = (int)SendMessage(list, CB_GETCURSEL, 0, 0);
	if (pick < 0)
		return;
	std::string to = pick == 1 ? "png" : pick == 2 ? "pdf" : "";
	if (pick >= kSendToFixed)
	{
		tstring text(SendMessage(list, CB_GETLBTEXTLEN, pick, 0) + 1, 0);
		SendMessage(list, CB_GETLBTEXT, pick, (LPARAM)&text[0]);
		to = std::string("printer:") + (const char *)WideToUtf8(text.c_str());
	}
	if (to.size() >= sizeof(GBPrinterSendTo) || to == GBPrinterSendTo)
		return;
	strcpy(GBPrinterSendTo, to.c_str());
	g_out.skip();   // what is out already stays here
	g_notice.clear();
}

// The wheel scrolls the paper, not a closed list: it could pick another printer.
LRESULT CALLBACK ListProc(HWND list, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR)
{
	if (msg == WM_MOUSEWHEEL && !SendMessage(list, CB_GETDROPPEDSTATE, 0, 0))
		return SendMessage(PaperView(), msg, wParam, lParam);
	return DefSubclassProc(list, msg, wParam, lParam);
}

void Layout(HWND hDlg)
{
	RECT rc;
	GetClientRect(hDlg, &rc);
	if (!g_minH || !rc.right || !rc.bottom)
		return;   // not set up yet, or minimized
	HWND       view = GetDlgItem(hDlg, IDC_GBPRINTER_PAPER);
	const bool end  = AtEnd(view);
	SetWindowPos(view, NULL, 0, 0, rc.right - g_paperGap.cx, rc.bottom - g_paperGap.cy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
	SyncScroll(view, end);
}

// Wide enough for the paper at this magnification, as far as the screen goes.
void FitWidth(HWND hDlg)
{
	if (IsZoomed(hDlg) || IsIconic(hDlg))
		return;
	RECT wr, cr;
	GetWindowRect(hDlg, &wr);
	GetClientRect(hDlg, &cr);
	const int need = kWidth * Zoom() + g_paperGap.cx + GetSystemMetrics(SM_CXVSCROLL) + 2 * Px(16);
	if (need <= cr.right)
		return;
	MONITORINFO mi = { sizeof(mi) };
	GetMonitorInfo(MonitorFromWindow(hDlg, MONITOR_DEFAULTTONEAREST), &mi);
	const int w = std::min<int>(wr.right - wr.left + need - cr.right, mi.rcWork.right - mi.rcWork.left);
	const int x = std::max<int>(mi.rcWork.left, std::min<int>(wr.left, mi.rcWork.right - w));
	SetWindowPos(hDlg, NULL, x, wr.top, w, wr.bottom - wr.top, SWP_NOZORDER | SWP_NOACTIVATE);
}

void SetZoom(int zoom)
{
	GBPrinterMagnification = std::max(1, std::min(zoom, kMaxZoom));
	SendDlgItemMessage(g_dlg, IDC_GBPRINTER_ZOOM, CB_SETCURSEL, Zoom() - 1, 0);
	FitWidth(g_dlg);
	SyncScroll(PaperView(), true);
}

// Where the window is when neither maximized nor minimized, for the next time.
void KeepPlace(HWND hDlg)
{
	WINDOWPLACEMENT at = { sizeof(at) };
	if (!g_minH || !GetWindowPlacement(hDlg, &at))
		return;
	const RECT &r = at.rcNormalPosition;
	GBPrinterWindow[0] = r.left;
	GBPrinterWindow[1] = r.top;
	GBPrinterWindow[2] = r.right - r.left;
	GBPrinterWindow[3] = r.bottom - r.top;
}

void RestorePlace(HWND hDlg)
{
	const int *at = GBPrinterWindow;
	if (at[2] <= 0 || at[3] <= 0)
		return;
	const int w = std::max(at[2], g_minW), h = std::max(at[3], g_minH);
	const RECT title = { at[0], at[1], at[0] + w, at[1] + Px(30) };
	if (!MonitorFromRect(&title, MONITOR_DEFAULTTONULL))
		return;   // that screen is gone
	WINDOWPLACEMENT place = { sizeof(place) };
	place.showCmd          = SW_HIDE;
	place.rcNormalPosition = { at[0], at[1], at[0] + w, at[1] + h };
	SetWindowPlacement(hDlg, &place);
}

void Close()
{
	DestroyWindow(g_dlg);
	RestoreSNESDisplay();
}

INT_PTR CALLBACK DlgPrinter(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
		case WM_INITDIALOG:
		{
			g_dlg = hDlg;
			LocalizeDialog(hDlg);
			RECT rc, vr;
			GetClientRect(hDlg, &rc);
			GetWindowRect(GetDlgItem(hDlg, IDC_GBPRINTER_PAPER), &vr);
			g_paperGap.cx = rc.right - (vr.right - vr.left);
			g_paperGap.cy = rc.bottom - (vr.bottom - vr.top);
			RECT wr;
			GetWindowRect(hDlg, &wr);
			g_minW = wr.right - wr.left;
			g_minH = wr.bottom - wr.top;
			for (int i = 1; i <= kMaxZoom; i++)
			{
				TCHAR text[8];
				_sntprintf(text, 8, TEXT("%dx"), i);
				SendDlgItemMessage(hDlg, IDC_GBPRINTER_ZOOM, CB_ADDSTRING, 0, (LPARAM)text);
			}
			SendDlgItemMessage(hDlg, IDC_GBPRINTER_ZOOM, CB_SETCURSEL, Zoom() - 1, 0);
			for (const gp::Ink &ink : gp::kInks)
				SendDlgItemMessage(hDlg, IDC_GBPRINTER_INK, CB_ADDSTRING, 0, (LPARAM)Translated(ink.name).c_str());
			SendDlgItemMessage(hDlg, IDC_GBPRINTER_INK, CB_SETCURSEL, InkNow(), 0);
			CheckDlgButton(hDlg, IDC_GBPRINTER_INSTANT, GBPrinterInstant ? BST_CHECKED : BST_UNCHECKED);
			FitWidth(hDlg);
			RestorePlace(hDlg);
			g_notice.clear();
			FillSendTo(GetDlgItem(hDlg, IDC_GBPRINTER_SENDTO));
			SetWindowSubclass(GetDlgItem(hDlg, IDC_GBPRINTER_SENDTO), ListProc, 0, 0);
			SetWindowSubclass(GetDlgItem(hDlg, IDC_GBPRINTER_ZOOM), ListProc, 0, 0);
			SetWindowSubclass(GetDlgItem(hDlg, IDC_GBPRINTER_INK), ListProc, 0, 0);
			g_out.open();
			Refresh(true);
			SetTimer(hDlg, kTimer, gp::kTickMs, NULL);
			return TRUE;
		}

		case WM_TIMER:
			// Another device took the port: the printer is out of it.
			if (!S9xSGBPrinterConnected())
				Close();
			else
			{
				// No Game Boy runs its clock any more: the print just finishes.
				if (!GameBoyRunning())
					S9xSGBPrinterHurry();
				Refresh(false);
				SendFinished();
			}
			return TRUE;

		case kSent:
			Notice(wParam ? _L(TEXT("Sent to the printer.")) : _L(TEXT("The printer did not take the print. Try Print...")));
			return TRUE;

		case WM_SIZE:
			Layout(hDlg);
			return TRUE;

		case WM_EXITSIZEMOVE:
			KeepPlace(hDlg);
			return TRUE;

		case WM_GETMINMAXINFO:
			if (g_minH)
			{
				MINMAXINFO *mm = (MINMAXINFO *)lParam;
				mm->ptMinTrackSize.x = g_minW;
				mm->ptMinTrackSize.y = g_minH;
			}
			return TRUE;

		// The wheel goes to the focused button; the paper is what scrolls.
		case WM_MOUSEWHEEL:
			SendMessage(PaperView(), WM_MOUSEWHEEL, wParam, lParam);
			return TRUE;

		case WM_COMMAND:
			switch (LOWORD(wParam))
			{
				case IDC_GBPRINTER_HURRY:
					S9xSGBPrinterHurry();
					Refresh(false);
					return TRUE;

				case IDC_GBPRINTER_INSTANT:
					GBPrinterInstant = IsDlgButtonChecked(hDlg, IDC_GBPRINTER_INSTANT) == BST_CHECKED;
					S9xSGBPrinterSetInstant(GBPrinterInstant);
					return TRUE;

				case IDC_GBPRINTER_FAULT:
					FaultButton((HWND)lParam);
					return TRUE;

				case IDC_GBPRINTER_TEAR:
					TearOff();
					return TRUE;

				case IDC_GBPRINTER_COPY:
					Copy(hDlg, g_paper);
					return TRUE;

				case IDC_GBPRINTER_SAVE:
					Save(hDlg, false, g_paper);
					return TRUE;

				case IDC_GBPRINTER_PDF:
					Save(hDlg, true, g_paper);
					return TRUE;

				case IDC_GBPRINTER_PRINT:
					Print(hDlg, g_paper);
					return TRUE;

				case IDC_GBPRINTER_SENDTO:
					if (HIWORD(wParam) == CBN_DROPDOWN)
						FillSendTo((HWND)lParam);   // printers come and go
					else if (HIWORD(wParam) == CBN_SELCHANGE)
						PickSendTo((HWND)lParam);
					return TRUE;

				case IDC_GBPRINTER_INK:
					if (HIWORD(wParam) == CBN_SELCHANGE)
						PickInk((int)SendMessage((HWND)lParam, CB_GETCURSEL, 0, 0));
					return TRUE;

				case IDC_GBPRINTER_ZOOM:
					if (HIWORD(wParam) == CBN_SELCHANGE)
						SetZoom((int)SendMessage((HWND)lParam, CB_GETCURSEL, 0, 0) + 1);
					return TRUE;

				case IDCANCEL:
					Close();
					return TRUE;
			}
			break;

		// Modeless: the frame's X button has to close it itself.
		case WM_CLOSE:
			Close();
			return TRUE;

		case WM_DESTROY:
			KillTimer(hDlg, kTimer);
			KeepPlace(hDlg);
			g_dlg  = NULL;
			g_minH = 0;
			if (S9xSGBPrinterConnected())
				S9xSGBPrinterConnect(false);
			return TRUE;
	}
	return FALSE;
}

} // namespace

void WinShowGBPrinter(HWND parent)
{
	if (g_dlg)
	{
		ShowWindow(g_dlg, SW_RESTORE);
		SetForegroundWindow(g_dlg);
		return;
	}

	static ATOM s_class = 0;
	if (!s_class)
	{
		WNDCLASS wc = {};
		wc.lpfnWndProc   = PaperProc;
		wc.hInstance     = g_hInst;
		wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
		wc.lpszClassName = kPaperClass;
		s_class = RegisterClass(&wc);
	}
	INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_PROGRESS_CLASS };
	InitCommonControlsEx(&icc);

	S9xSGBPrinterSetInstant(GBPrinterInstant);
	S9xSGBPrinterConnect(true);
	g_feedDown = false;
	RestoreGUIDisplay();
	if (CreateDialog(g_hInst, MAKEINTRESOURCE(IDD_GBPRINTER), parent, DlgPrinter))
		ShowWindow(g_dlg, SW_SHOW);
	else
	{
		S9xSGBPrinterConnect(false);
		RestoreSNESDisplay();
	}
}

HWND WinGBPrinterDialog()
{
	return g_dlg;
}

void WinCloseGBPrinter()
{
	if (g_dlg)
		Close();
}
