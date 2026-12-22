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
#include "../sgb/gb_printer.h"

#include <commctrl.h>
#include <commdlg.h>
#include <winspool.h>
#include <tchar.h>
#include <windowsx.h>
#include <zlib.h>
#include <algorithm>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "winspool.lib")

extern HINSTANCE g_hInst;

unsigned int GBPrinterMagnification = 2;
unsigned int GBPrinterInk           = 0;
char         GBPrinterSendTo[768]   = "";

namespace {

typedef std::basic_string<TCHAR> tstring;

const UINT_PTR kTimer   = 1;
const UINT     kSent    = WM_APP + 1;   // a print job ended: wParam = it worked
const int      kPatience = 30 * 20;     // timer ticks a print without a feed waits for its next part
const int      kMaxZoom = 8;
const int      kWidth   = SGB::kPrinterWidth;
const TCHAR    kPaperClass[] = TEXT("SuperSnes9xPrinterPaper");

HWND                 g_dlg      = NULL;
unsigned             g_revision = 0;
std::vector<uint8_t> g_paper;          // what is out of the printer, 8-bit grey
int                  g_scrollX  = 0;
int                  g_scrollY  = 0;
int                  g_minW     = 0;
int                  g_minH     = 0;
int                  g_sent     = 0;   // rows of the paper already sent on, or there before
unsigned             g_trimmed  = 0;
int                  g_waited   = 0;
unsigned             g_cuts     = 0;
int                  g_markFrom = 0;   // the rows a right-click menu is about, outlined
int                  g_markTo   = 0;
tstring              g_notice;         // how the last sent print went, until the next one

SIZE                 g_paperGap;       // the window's client size beyond the paper view

// A print has shades but no color of its own. Ink is what its black comes out as.
struct Ink { const TCHAR *name; BYTE r, g, b; };
const Ink kInks[] = {
	{ TEXT("Shades of gray"), 0, 0, 0 }, { TEXT("Black and white"), 0, 0, 0 }, { TEXT("Green ink"), 15, 72, 30 },
	{ TEXT("Sepia ink"), 84, 48, 20 }, { TEXT("Blue ink"), 16, 40, 128 }, { TEXT("Red ink"), 150, 16, 28 } };
const int kBlackWhite = 1;

int InkNow() { return GBPrinterInk < _countof(kInks) ? (int)GBPrinterInk : 0; }

// A dot of the strip as a level, 0 = ink to 255 = paper; black and white dithers it.
uint8_t Level(uint8_t v, int row, int col, int ink)
{
	static const uint8_t bayer[2][2] = { { 32, 160 }, { 224, 96 } };
	if (v == SGB::kPrinterFed)
		return 0xFF;
	return ink != kBlackWhite ? v : v > bayer[row & 1][col & 1] ? 0xFF : 0;
}

RGBQUAD Shade(int level, int ink)
{
	const Ink &i = kInks[ink];
	auto       mix = [&](int c) { return (BYTE)(c + (255 - c) * level / 255); };
	RGBQUAD    q = { mix(i.b), mix(i.g), mix(i.r), 0 };
	return q;
}

int Zoom() { return std::max(1, std::min<int>(GBPrinterMagnification, kMaxZoom)); }
int Rows() { return (int)(g_paper.size() / kWidth); }

// The view, top to bottom: the desk, the paper with its torn edge, the printer's slot.
int Px(int at96)
{
	HDC       dc  = GetDC(NULL);
	const int dpi = GetDeviceCaps(dc, LOGPIXELSY);
	ReleaseDC(NULL, dc);
	return MulDiv(at96, dpi, 96);
}
int TornEdge() { return Rows() ? Px(6) : 0; }
int SlotHeight() { return Px(20); }
int ViewHeight(HWND view)
{
	RECT rc;
	GetClientRect(view, &rc);
	return std::max(1, (int)rc.bottom - SlotHeight());
}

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

// Where the paper's first dot is in the view.
POINT PaperOrigin(HWND view)
{
	RECT rc;
	GetClientRect(view, &rc);
	const int w = kWidth * Zoom(), h = Rows() * Zoom(), edge = TornEdge(), page = ViewHeight(view);
	return { w < rc.right ? (rc.right - w) / 2 : -g_scrollX,
	         h + edge < page ? page - h : edge - g_scrollY };   // it comes out at the bottom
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
	const int   x = at.x, y = at.y;
	if (h)
	{
		box(x + Px(4), y, x + w + Px(4), page, shadow);
		// Torn off the last strip: a row of teeth above the first line.
		HGDIOBJ pen = SelectObject(mem, GetStockObject(NULL_PEN)), brush = SelectObject(mem, GetStockObject(WHITE_BRUSH));
		for (int t = 0; t < w; t += edge)
		{
			const POINT tooth[3] = { { x + t, y + 1 }, { x + std::min(w, t + edge / 2), y - edge + 1 }, { x + std::min(w, t + edge) + 1, y + 1 } };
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
			dots[i] = Level(g_paper[(size_t)first * kWidth + i], first + i / kWidth, i % kWidth, ink);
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
	const COLORREF lamp = S9xSGBPrinterGetFault() ? ((GetTickCount() / 400) & 1 ? RGB(255, 70, 50) : RGB(90, 40, 40))
	                    : S9xSGBPrinterPrinting() ? RGB(70, 200, 90) : RGB(150, 60, 70);
	box(rc.right - Px(18), page + Px(9), rc.right - Px(10), page + Px(14), lamp);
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

LRESULT CALLBACK PaperProc(HWND view, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
		case WM_PAINT:      PaintPaper(view); return 0;
		case WM_ERASEBKGND: return 1;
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

const TCHAR *StatusText()
{
	const bool gb = !Settings.StopEmulation && (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive);
	if (!gb)
		return _L(TEXT("Waiting for a Game Boy game."));
	if (!S9xSGBBarcodeBoyHasPort())
		return _L(TEXT("The Super Game Boy (SGB1) has no link port."));
	if (S9xSGBLinkIsEnabled() || S9xSGBSplitActive())
		return _L(TEXT("A Game Boy Link session holds the link port."));
	switch (S9xSGBPrinterGetFault())
	{
		case SGB::kFaultBattery:     return _L(TEXT("Error 01: the batteries are low."));
		case SGB::kFaultCable:       return _L(TEXT("Error 02: the cable is loose."));
		case SGB::kFaultJam:         return _L(TEXT("Error 03: the paper is jammed."));
		case SGB::kFaultTemperature: return _L(TEXT("Error 04: it is too hot or too cold."));
	}
	if (S9xSGBPrinterPrinting())
	{
		g_notice.clear();
		return _L(TEXT("Printing..."));
	}
	return !g_notice.empty() ? g_notice.c_str() : _L(TEXT("Ready. Print from the game."));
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
	const unsigned revision = S9xSGBPrinterPaperRevision();
	const int      rows     = S9xSGBPrinterPaperRows();
	const bool     printing = S9xSGBPrinterPrinting();
	static bool    was_printing = false;
	if (printing != was_printing || S9xSGBPrinterGetFault())
		InvalidateRect(PaperView(), NULL, FALSE);   // the lamp
	was_printing = printing;
	SendDlgItemMessage(g_dlg, IDC_GBPRINTER_PROGRESS, PBM_SETPOS, S9xSGBPrinterProgress(), 0);
	if (force || revision != g_revision || rows != Rows())
	{
		HWND       view = PaperView();
		const bool end  = force || AtEnd(view);
		g_revision = revision;
		S9xSGBPrinterPaperCopy(g_paper);
		// Torn off, taken back by a loaded state, or cut for length: the mark moves along.
		const unsigned trimmed = S9xSGBPrinterPaperTrimmed();
		g_sent    = std::min(std::max(0, g_sent - (int)(trimmed - g_trimmed)), Rows());
		g_trimmed = trimmed;
		g_waited  = 0;
		SyncScroll(view, end);
		TCHAR info[64] = {};
		_sntprintf(info, _countof(info) - 1, _L(TEXT("%d mm of paper")), (int)(rows * 2.64 / 18 + 0.5));
		SetDlgItemText(g_dlg, IDC_GBPRINTER_INFO, info);
	}
	EnableItem(IDC_GBPRINTER_HURRY, printing);
	EnableItem(IDC_GBPRINTER_TEAR,  rows > 0 && !printing);
	EnableItem(IDC_GBPRINTER_COPY,  rows > 0 && !printing);
	EnableItem(IDC_GBPRINTER_SAVE,  rows > 0 && !printing);
	EnableItem(IDC_GBPRINTER_PDF,   rows > 0 && !printing);
	EnableItem(IDC_GBPRINTER_PRINT, rows > 0 && !printing);

	TCHAR        now[128] = {};
	const TCHAR *text = StatusText();
	GetDlgItemText(g_dlg, IDC_GBPRINTER_STATUS, now, _countof(now));
	if (_tcscmp(now, text))
		SetDlgItemText(g_dlg, IDC_GBPRINTER_STATUS, text);
}

// The strip as a picture, without the blank paper fed before and after it.
int Picture(const std::vector<uint8_t> &strip, std::vector<uint32> &out)
{
	const size_t w = kWidth;
	size_t first = 0, last = strip.size() / w;
	while (last > first && strip[(last - 1) * w] == SGB::kPrinterFed) last--;
	while (first < last && strip[first * w] == SGB::kPrinterFed) first++;
	out.clear();
	out.reserve((last - first) * w);
	for (size_t i = first * w; i < last * w; i++)
	{
		const RGBQUAD q = Shade(Level(strip[i], (int)(i / w), (int)(i % w), InkNow()), InkNow());
		out.push_back(0xFF000000u | (q.rgbRed << 16) | (q.rgbGreen << 8) | q.rgbBlue);
	}
	return (int)(last - first);
}

// Rows [first, first + rows) for a PDF image, compressed. Each dot is kPdfDot pixels
// square: viewers blur a small picture they enlarge.
const int kPdfDot = 8;
bool PdfImage(const std::vector<uint32> &pic, int first, int rows, bool color, std::string &out)
{
	z_stream z = {};
	if (deflateInit(&z, Z_DEFAULT_COMPRESSION) != Z_OK)
		return false;
	const int          parts = color ? 3 : 1;
	std::vector<Bytef> line(kWidth * kPdfDot * parts), buf(65536);
	int status = Z_OK;
	for (int y = 0; y < rows * kPdfDot && status == Z_OK; y++)
	{
		for (int x = 0; x < kWidth * kPdfDot; x++)
		{
			const uint32 dot = pic[(size_t)(first + y / kPdfDot) * kWidth + x / kPdfDot];
			for (int part = 0; part < parts; part++)
				line[x * parts + part] = (Bytef)(dot >> (8 * (parts - 1 - part)));
		}
		z.next_in  = line.data();
		z.avail_in = (uInt)line.size();
		const int flush = y == rows * kPdfDot - 1 ? Z_FINISH : Z_NO_FLUSH;
		do
		{
			z.next_out  = buf.data();
			z.avail_out = (uInt)buf.size();
			status = deflate(&z, flush);
			out.append((const char *)buf.data(), buf.size() - z.avail_out);
		} while (z.avail_out == 0 && status == Z_OK);
	}
	deflateEnd(&z);
	return status == Z_STREAM_END;
}

// The strip at the real paper's size: 38 mm wide, dots 2.64 mm / 18 apart, a feed's
// margin at both ends. One page, unless it outgrows the longest page PDF allows.
bool WritePdfFile(const TCHAR *path, const std::vector<uint32> &pic, int h)
{
	const double mm = 72 / 25.4, dot = 2.64 / 18 * mm, page_w = 38 * mm, margin = 2.64 * mm;
	const int    most  = (int)((14400 - 2 * margin) / dot);
	const int    pages = (h + most - 1) / most;
	const bool   color = InkNow() > kBlackWhite;

	std::string         pdf = "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n", kids;
	std::vector<size_t> at;
	char                s[512];
	auto object = [&](const std::string &body) {
		at.push_back(pdf.size());
		pdf += std::to_string(at.size()) + " 0 obj\n" + body + "\nendobj\n";
	};
	object("<< /Type /Catalog /Pages 2 0 R >>");
	for (int p = 0; p < pages; p++)
		kids += std::to_string(3 + p * 3) + " 0 R ";
	object("<< /Type /Pages /Kids [ " + kids + "] /Count " + std::to_string(pages) + " >>");
	for (int p = 0; p < pages; p++)
	{
		const int    first = p * most, rows = std::min(most, h - first), id = 3 + p * 3;
		const double w = kWidth * dot, ph = rows * dot;
		snprintf(s, sizeof(s), "<< /Type /Page /Parent 2 0 R /MediaBox [ 0 0 %.3f %.3f ] /Contents %d 0 R "
		         "/Resources << /XObject << /Im %d 0 R >> >> >>", page_w, ph + 2 * margin, id + 1, id + 2);
		object(s);
		snprintf(s, sizeof(s), "q %.3f 0 0 %.3f %.3f %.3f cm /Im Do Q", w, ph, (page_w - w) / 2, margin);
		const std::string draw = s;
		object("<< /Length " + std::to_string(draw.size()) + " >>\nstream\n" + draw + "\nendstream");
		std::string image;
		if (!PdfImage(pic, first, rows, color, image))
			return false;
		snprintf(s, sizeof(s), "<< /Type /XObject /Subtype /Image /Width %d /Height %d /ColorSpace /%s "
		         "/BitsPerComponent 8 /Filter /FlateDecode /Length %u >>\nstream\n",
		         kWidth * kPdfDot, rows * kPdfDot, color ? "DeviceRGB" : "DeviceGray", (unsigned)image.size());
		object(s + image + "\nendstream");
	}
	const size_t xref = pdf.size();
	pdf += "xref\n0 " + std::to_string(at.size() + 1) + "\n0000000000 65535 f \n";
	for (size_t offset : at)
	{
		snprintf(s, sizeof(s), "%010u 00000 n \n", (unsigned)offset);
		pdf += s;
	}
	pdf += "trailer\n<< /Size " + std::to_string(at.size() + 1) + " /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";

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
	const int pw = kWidth * kPdfDot, ph = (last - first) * kPdfDot;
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
			const int row = last - 1 - py / kPdfDot, col = px / kPdfDot;
			dots[(size_t)py * pw + px] = Level(strip[(size_t)row * kWidth + col], row, col, ink);
		}
	SetStretchBltMode(dc, COLORONCOLOR);
	return StretchDIBits(dc, x, y, w, h, 0, 0, pw, ph, dots.data(), (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY) > 0;
}

// The strip on the pages of a Windows printer, real size times the magnification as far
// as the page is wide. A page ends at the blank paper between two prints when it can.
bool PrintStrip(HDC dc, const std::vector<uint8_t> &strip, int zoom, int ink, const TCHAR *title)
{
	const int    rows  = (int)(strip.size() / kWidth);
	const int    pageW = GetDeviceCaps(dc, HORZRES), pageH = GetDeviceCaps(dc, VERTRES);
	const double dot   = 2.64 / 18 / 25.4 * zoom;   // inches
	const double scale = std::min(1.0, pageW / (kWidth * dot * GetDeviceCaps(dc, LOGPIXELSX)));
	const double dx    = dot * scale * GetDeviceCaps(dc, LOGPIXELSX), dy = dot * scale * GetDeviceCaps(dc, LOGPIXELSY);
	const int    most  = std::max(1, (int)(pageH / dy));
	auto fed = [&](int row) { return strip[(size_t)row * kWidth] == SGB::kPrinterFed; };

	DOCINFO doc = { sizeof(doc) };
	doc.lpszDocName = title;
	if (StartDoc(dc, &doc) <= 0)
		return false;
	for (int first = 0; first < rows; )
	{
		if (fed(first))
		{
			first++;
			continue;
		}
		int last = std::min(rows, first + most);
		if (last < rows)
			for (int row = last; row > first; row--)
				if (fed(row))
				{
					last = row;
					break;
				}
		const int next = last;
		while (fed(last - 1))
			last--;
		const int w = (int)(kWidth * dx + 0.5), h = (int)((last - first) * dy + 0.5);
		if (StartPage(dc) <= 0 || !PrintRows(dc, strip, ink, first, last, (pageW - w) / 2, 0, w, h) || EndPage(dc) <= 0)
		{
			AbortDoc(dc);
			return false;
		}
		first = next;
	}
	return EndDoc(dc) > 0;
}

// By value, as in Save: the game may print on behind the dialog.
void Print(HWND hDlg, const std::vector<uint8_t> strip)
{
	std::vector<uint32> pic;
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
	std::vector<uint32> pic;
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
	std::vector<uint32> pic;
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
	auto        fed = [](int i) { return g_paper[(size_t)i * kWidth] == SGB::kPrinterFed; };
	int         from = 0, to = Rows();
	const bool  one  = row >= 0 && row < Rows() && in.x >= at.x && in.x < at.x + kWidth * Zoom() && !fed(row);
	if (one)
	{
		for (from = row; from > 0 && !fed(from - 1); from--) {}
		for (to = row + 1; to < Rows() && !fed(to); to++) {}
	}
	const std::vector<uint8_t> strip(g_paper.begin() + (size_t)from * kWidth, g_paper.begin() + (size_t)to * kWidth);

	enum { COPY = 1, PRINT, PNG, PDF, TEAR, INK };
	const UINT usable = Rows() > 0 && !S9xSGBPrinterPrinting() ? MF_ENABLED : MF_GRAYED;
	HMENU      menu   = CreatePopupMenu(), inks = CreatePopupMenu();
	for (int i = 0; i < (int)_countof(kInks); i++)
		AppendMenu(inks, MF_STRING | (i == InkNow() ? MF_CHECKED : 0), INK + i, _L(kInks[i].name));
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
	std::vector<uint32> pic;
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
	AppendMenu(menu, MF_STRING, SGB::kFaultBattery,     _L(TEXT("Error 01: Low batteries")));
	AppendMenu(menu, MF_STRING, SGB::kFaultCable,       _L(TEXT("Error 02: Loose cable")));
	AppendMenu(menu, MF_STRING, SGB::kFaultJam,         _L(TEXT("Error 03: Paper jam")));
	AppendMenu(menu, MF_STRING, SGB::kFaultTemperature, _L(TEXT("Error 04: Too hot or too cold")));
	RECT rc;
	GetWindowRect(button, &rc);
	const int pick = (int)TrackPopupMenu(menu, TPM_RETURNCMD, rc.left, rc.bottom, 0, g_dlg, NULL);
	DestroyMenu(menu);
	if (pick && g_dlg)
		SetFault(pick);
}

// A print is over once the paper is fed out behind it. Games print tall pictures in parts
// with no feed between them; one that never feeds goes after a while.
void SendFinished()
{
	// A print stopped half way is spoiled: it stays on the paper only.
	if (g_cuts != S9xSGBPrinterCuts())
	{
		g_cuts = S9xSGBPrinterCuts();
		g_sent = Rows();
	}
	if (g_sent >= Rows() || S9xSGBPrinterPrinting())
		return;
	if (g_paper[g_paper.size() - 1] != SGB::kPrinterFed && (Settings.Paused || ++g_waited < kPatience))
		return;
	const std::vector<uint8_t> strip(g_paper.begin() + (size_t)g_sent * kWidth, g_paper.end());
	g_sent = Rows();
	if (GBPrinterSendTo[0])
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
	g_sent = Rows();   // what is out already stays here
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
			for (const Ink &ink : kInks)
				SendDlgItemMessage(hDlg, IDC_GBPRINTER_INK, CB_ADDSTRING, 0, (LPARAM)_L(ink.name));
			SendDlgItemMessage(hDlg, IDC_GBPRINTER_INK, CB_SETCURSEL, InkNow(), 0);
			FitWidth(hDlg);
			g_notice.clear();
			FillSendTo(GetDlgItem(hDlg, IDC_GBPRINTER_SENDTO));
			SetWindowSubclass(GetDlgItem(hDlg, IDC_GBPRINTER_SENDTO), ListProc, 0, 0);
			SetWindowSubclass(GetDlgItem(hDlg, IDC_GBPRINTER_ZOOM), ListProc, 0, 0);
			SetWindowSubclass(GetDlgItem(hDlg, IDC_GBPRINTER_INK), ListProc, 0, 0);
			Refresh(true);
			g_sent = Rows();
			g_cuts = S9xSGBPrinterCuts();
			SetTimer(hDlg, kTimer, 50, NULL);
			return TRUE;
		}

		case WM_TIMER:
			// Another device took the port: the printer is out of it.
			if (!S9xSGBPrinterConnected())
				Close();
			else
			{
				// No Game Boy runs its clock any more: the print just finishes.
				if (Settings.StopEmulation || !(Settings.SuperGameBoy || Settings.SGB_BIOSModeActive))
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
			g_dlg  = NULL;
			g_minH = 0;
			if (S9xSGBPrinterConnected())
			{
				S9xSGBPrinterConnect(false);
				// The Mobile Adapter it pushed out goes back in.
				if (GBMobileAdapter)
					S9xSGBMobileConnect(true);
			}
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

	S9xSGBPrinterConnect(true);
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
