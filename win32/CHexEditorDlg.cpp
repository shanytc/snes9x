// Tools > Hex Editor: any memory domain (memdomains.h) as rows of hex bytes and
// characters, edited in place, searched and frozen. Mesen's memory viewer is the model.

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <tchar.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <string>
#include <vector>

#include "CHexEditorDlg.h"
#include "debug_viewer_common.h"
#include "tool_windows.h"
#include "wsnes9x.h"
#include "wlocale.h"
#include "rsrc/resource.h"
#include "../snes9x.h"
#include "../memdomains.h"

extern HINSTANCE g_hInst;

namespace {

typedef std::basic_string<TCHAR> tstring;

const TCHAR    kGridClass[]  = TEXT("Snes9xHexGrid");
const COLORREF kFrozenColor  = RGB(255, 170, 255);   // Mesen's frozen magenta, lightened
const COLORREF kSelectColor  = RGB(204, 232, 255);
const UINT_PTR kEditSubclass = 0x4E58;

struct Entry { int system, domain; };

struct HexState
{
	HWND dlg = NULL, grid = NULL, tip = NULL;
	bool autoUpdate = true;
	std::vector<Entry> list;      // the Memory combo, in order
	int system = -1, domain = -1;
	uint32 size = 0;
	bool readOnly = true;
	uint32 top = 0;               // first row shown
	uint32 cursor = 0, anchor = 0;
	bool textSide = false;
	int pending = -1;             // a typed high nibble
	std::vector<uint8> shown;     // the bytes on screen, from shownStart
	uint32 shownStart = 0;
	HFONT font = NULL;
	int cw = 8, ch = 16;          // one character cell
	uint32 hover = 0xFFFFFFFF;    // the tooltip's byte
	int wheel = 0;
	tstring message;              // a search result, until the cursor moves
	tstring status;
};

HexState g;

const S9xMemDomain *Current()
{
	if (g.system < 0)
		return NULL;
	int count = 0;
	const S9xMemDomain *d = S9xMemDomains(g.system, &count);
	return g.domain >= 0 && g.domain < count ? &d[g.domain] : NULL;
}

int Columns()
{
	return GUI.HexEditorColumns == 8 || GUI.HexEditorColumns == 32 ? GUI.HexEditorColumns : 16;
}

int Digits()
{
	int digits = 4;
	while (digits < 8 && g.size > 1 && ((g.size - 1) >> (digits * 4)))
		digits++;
	return digits;
}

int LineHeight()
{
	return GUI.HexEditorDense ? g.ch : g.ch + 4;
}

uint32 RowCount()
{
	return (g.size + Columns() - 1) / Columns();
}

int VisibleRows()
{
	RECT cr;
	GetClientRect(g.grid, &cr);
	return (std::max)(1, (int)(cr.bottom - LineHeight()) / LineHeight());
}

int HexX()
{
	return 4 + (Digits() + 2) * g.cw;
}

int ByteX(int i)
{
	return HexX() + i * 3 * g.cw;
}

int CharX(int i)
{
	return HexX() + Columns() * 3 * g.cw + g.cw + i * g.cw;
}

uint8 ByteAt(uint32 offset)
{
	if (offset >= g.shownStart && offset - g.shownStart < g.shown.size())
		return g.shown[offset - g.shownStart];
	const S9xMemDomain *d = Current();
	return d && offset < g.size ? d->read(offset) : 0;
}

// The rows on screen, read again.
void ReadShown()
{
	const S9xMemDomain *d = Current();
	g.shown.clear();
	if (!d)
		return;
	g.size = d->size();
	g.shownStart = g.top * Columns();
	if (g.shownStart >= g.size)
		return;
	const uint32 count = (std::min)(g.size - g.shownStart, (uint32)(VisibleRows() + 1) * Columns());
	g.shown.resize(count);
	for (uint32 i = 0; i < count; i++)
		g.shown[i] = d->read(g.shownStart + i);
}

void SetStatus()
{
	tstring s;
	if (Current() && g.size)
	{
		TCHAR buf[128];
		const uint8 v = ByteAt(g.cursor);
		_stprintf_s(buf, TEXT("%s $%0*X    %s $%02X (%u)"), _L(TEXT("Location:")), Digits(), g.cursor,
		            _L(TEXT("Value:")), v, v);
		s = buf;
		const uint32 count = (g.cursor > g.anchor ? g.cursor - g.anchor : g.anchor - g.cursor) + 1;
		if (count > 1)
		{
			_stprintf_s(buf, _L(TEXT("Selection: %u bytes")), count);
			s += TEXT("    ");
			s += buf;
		}
		if (g.readOnly)
		{
			s += TEXT("    ");
			s += _L(TEXT("Read-only"));
		}
	}
	if (!g.message.empty())
		s += (s.empty() ? TEXT("") : TEXT("    ")) + g.message;
	if (s != g.status)
	{
		g.status = s;
		SetDlgItemText(g.dlg, IDC_HEX_STATUS, s.c_str());
	}
}

void UpdateScroll()
{
	const uint32 rows = RowCount();
	const uint32 page = (uint32)VisibleRows();
	const uint32 maxTop = rows > page ? rows - page : 0;
	if (g.top > maxTop)
		g.top = maxTop;
	SCROLLINFO si = { sizeof(si) };
	si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL;
	si.nMin = 0;
	si.nMax = rows ? (int)rows - 1 : 0;
	si.nPage = page;
	si.nPos = (int)g.top;
	SetScrollInfo(g.grid, SB_VERT, &si, TRUE);
}

void Redraw()
{
	ReadShown();
	InvalidateRect(g.grid, NULL, FALSE);
	SetStatus();
}

void ScrollTo(int64 top)
{
	const int64 rows = RowCount(), page = VisibleRows();
	top = (std::max)((int64)0, (std::min)(top, rows - page));
	if ((uint32)top == g.top)
		return;
	g.top = (uint32)top;
	UpdateScroll();
	Redraw();
}

void EnsureVisible(uint32 offset)
{
	const int64 row = offset / Columns(), page = VisibleRows();
	if (row < g.top)
		ScrollTo(row);
	else if (row >= (int64)g.top + page)
		ScrollTo(row - page + 1);
}

void MoveCursor(int64 offset, bool extend)
{
	if (!g.size)
		return;
	offset = (std::max)((int64)0, (std::min)(offset, (int64)g.size - 1));
	g.cursor = (uint32)offset;
	if (!extend)
		g.anchor = g.cursor;
	g.pending = -1;
	g.message.clear();
	EnsureVisible(g.cursor);
	InvalidateRect(g.grid, NULL, FALSE);
	SetStatus();
}

void SelectionRange(uint32 *lo, uint32 *hi)
{
	*lo = (std::min)(g.cursor, g.anchor);
	*hi = (std::max)(g.cursor, g.anchor);
}

// The domains the running game has: "SNES - Work RAM", "GB - Video RAM"...
void RefreshList()
{
	std::vector<Entry> list;
	for (int system = 0; system < S9X_MEM_SYSTEMS; system++)
	{
		if (Settings.StopEmulation || !S9xMemSystemActive(system))
			continue;
		int count = 0;
		const S9xMemDomain *d = S9xMemDomains(system, &count);
		for (int i = 0; i < count; i++)
			if (d[i].size())
				list.push_back({ system, i });
	}
	const bool same = list.size() == g.list.size() &&
	                  std::equal(list.begin(), list.end(), g.list.begin(), [](const Entry &a, const Entry &b) {
		                  return a.system == b.system && a.domain == b.domain;
	                  });
	HWND combo = GetDlgItem(g.dlg, IDC_HEX_MEMORY);
	if (!same)
	{
		g.list = list;
		SendMessage(combo, CB_RESETCONTENT, 0, 0);
		for (const Entry &e : list)
		{
			int count = 0;
			const S9xMemDomain &d = S9xMemDomains(e.system, &count)[e.domain];
			const tstring title(d.title, d.title + strlen(d.title));
			const tstring text = tstring(e.system == S9X_MEM_GB ? TEXT("GB - ") : TEXT("SNES - ")) + _L(title.c_str());
			SendMessage(combo, CB_ADDSTRING, 0, (LPARAM)text.c_str());
		}
	}
	int sel = -1;
	for (size_t i = 0; i < g.list.size(); i++)
		if (g.list[i].system == g.system && g.list[i].domain == g.domain)
			sel = (int)i;
	if (sel < 0 && !g.list.empty())
	{
		// Gone, or nothing picked yet: the first.
		sel = 0;
		g.system = g.list[0].system;
		g.domain = g.list[0].domain;
		g.top = g.cursor = g.anchor = 0;
		g.pending = -1;
	}
	if (g.list.empty())
		g.system = g.domain = -1;
	// Not while it's dropped down: the frame refresh would move the highlight.
	if (!SendMessage(combo, CB_GETDROPPEDSTATE, 0, 0) && SendMessage(combo, CB_GETCURSEL, 0, 0) != sel)
		SendMessage(combo, CB_SETCURSEL, sel, 0);
	const S9xMemDomain *d = Current();
	const uint32 oldSize = g.size;
	g.size = d ? d->size() : 0;
	g.readOnly = !d || !d->write;
	if (g.cursor >= g.size)
		g.cursor = g.anchor = g.size ? g.size - 1 : 0;
	if (!same || g.size != oldSize)
		UpdateScroll();
}

void SelectEntry(int index)
{
	if (index < 0 || index >= (int)g.list.size())
		return;
	g.system = g.list[index].system;
	g.domain = g.list[index].domain;
	g.top = g.cursor = g.anchor = 0;
	g.pending = -1;
	g.message.clear();
	RefreshList();
	UpdateScroll();
	Redraw();
}

bool WriteByte(uint32 offset, uint8 value)
{
	const S9xMemDomain *d = Current();
	if (!d || !d->write || offset >= g.size)
	{
		g.message = _L(TEXT("Read-only"));
		SetStatus();
		return false;
	}
	d->write(offset, value);
	if (S9xMemIsFrozen(g.system, g.domain, offset))
		S9xMemFreeze(g.system, g.domain, offset, value);   // frozen at the new value
	if (offset >= g.shownStart && offset - g.shownStart < g.shown.size())
		g.shown[offset - g.shownStart] = d->read(offset);
	InvalidateRect(g.grid, NULL, FALSE);
	return true;
}

// "A9 00 8D" in Hex mode, the characters themselves in Text mode.
bool Pattern(std::vector<uint8> *out)
{
	TCHAR text[256];
	GetDlgItemText(g.dlg, IDC_HEX_FIND, text, _countof(text));
	out->clear();
	if (SendDlgItemMessage(g.dlg, IDC_HEX_FIND_MODE, CB_GETCURSEL, 0, 0) == 1)
	{
		for (const TCHAR *p = text; *p; p++)
			out->push_back((uint8)*p);
		return !out->empty();
	}
	int nibble = -1;
	for (const TCHAR *p = text; *p; p++)
	{
		if (*p == ' ')
			continue;
		if (!_istxdigit(*p))
			return false;
		const int v = _istdigit(*p) ? *p - '0' : (_totupper(*p) - 'A' + 10);
		if (nibble < 0)
			nibble = v;
		else
		{
			out->push_back((uint8)(nibble << 4 | v));
			nibble = -1;
		}
	}
	return nibble < 0 && !out->empty();
}

void Find(bool forward)
{
	const S9xMemDomain *d = Current();
	std::vector<uint8> pattern;
	if (!d || !Pattern(&pattern) || pattern.size() > g.size)
		return;
	std::vector<uint8> data(g.size);
	for (uint32 i = 0; i < g.size; i++)
		data[i] = d->read(i);
	const uint32 n = (uint32)pattern.size();
	auto match = [&](uint32 at) { return memcmp(&data[at], pattern.data(), n) == 0; };
	const uint32 last = g.size - n;
	int64 found = -1;
	for (uint32 step = 1; step <= last + 1 && found < 0; step++)
	{
		// Wrapping round from the cursor, one way or the other.
		const uint32 at = forward ? (uint32)((g.cursor + step) % (last + 1))
		                          : (uint32)(((int64)g.cursor - step % (last + 1) + last + 1) % (last + 1));
		if (match(at))
			found = at;
	}
	if (found < 0)
	{
		g.message = _L(TEXT("Not found."));
		SetStatus();
		return;
	}
	MoveCursor(found, false);
	g.anchor = (uint32)found + n - 1;
	InvalidateRect(g.grid, NULL, FALSE);
	SetStatus();
}

void GoTo()
{
	TCHAR text[32];
	GetDlgItemText(g.dlg, IDC_HEX_GOTO, text, _countof(text));
	uint32 offset;
	if (ParseHex(text[0] == '$' ? text + 1 : text, &offset))
		MoveCursor(offset, false);
	SetFocus(g.grid);
}

void Copy()
{
	uint32 lo, hi;
	SelectionRange(&lo, &hi);
	if (!g.size)
		return;
	std::wstring text;
	for (uint32 i = lo; i <= hi; i++)
	{
		wchar_t b[4];
		swprintf_s(b, i < hi ? L"%02X " : L"%02X", ByteAt(i));
		text += b;
	}
	if (!OpenClipboard(g.dlg))
		return;
	EmptyClipboard();
	if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t)))
	{
		memcpy(GlobalLock(mem), text.c_str(), (text.size() + 1) * sizeof(wchar_t));
		GlobalUnlock(mem);
		SetClipboardData(CF_UNICODETEXT, mem);
	}
	CloseClipboard();
}

void Freeze(bool on)
{
	uint32 lo, hi;
	SelectionRange(&lo, &hi);
	for (uint32 i = lo; i <= hi && i < g.size; i++)
	{
		if (on)
			S9xMemFreeze(g.system, g.domain, i, ByteAt(i));
		else
			S9xMemUnfreeze(g.system, g.domain, i);
	}
	InvalidateRect(g.grid, NULL, FALSE);
}

// The byte under a point in the grid, and which side it's on.
bool HitTest(int x, int y, uint32 *offset, bool *text)
{
	const int lh = LineHeight(), cols = Columns();
	if (y < lh || !g.size)
		return false;
	const int64 row = g.top + (y - lh) / lh;
	int col = -1;
	if (x >= HexX() && x < ByteX(cols))
	{
		col = (x - HexX()) / (3 * g.cw);
		*text = false;
	}
	else if (GUI.HexEditorShowChars && x >= CharX(0) && x < CharX(cols))
	{
		col = (x - CharX(0)) / g.cw;
		*text = true;
	}
	if (col < 0)
		return false;
	const int64 at = row * cols + col;
	if (at >= g.size)
		return false;
	*offset = (uint32)at;
	return true;
}

void PaintGrid(HWND w)
{
	PAINTSTRUCT ps;
	HDC dc = BeginPaint(w, &ps);
	RECT cr;
	GetClientRect(w, &cr);
	HDC mem = CreateCompatibleDC(dc);
	HBITMAP bmp = CreateCompatibleBitmap(dc, (std::max)(1L, cr.right), (std::max)(1L, cr.bottom));
	HGDIOBJ oldBmp = SelectObject(mem, bmp);
	HGDIOBJ oldFont = SelectObject(mem, g.font);
	FillRect(mem, &cr, GetSysColorBrush(COLOR_WINDOW));
	SetBkMode(mem, TRANSPARENT);

	const int lh = LineHeight(), cols = Columns(), digits = Digits(), ty = (lh - g.ch) / 2;
	TCHAR t[16];
	SetTextColor(mem, GetSysColor(COLOR_GRAYTEXT));
	for (int i = 0; i < cols; i++)
	{
		_stprintf_s(t, TEXT("%02X"), i);
		TextOut(mem, ByteX(i), ty, t, 2);
	}

	uint32 lo, hi;
	SelectionRange(&lo, &hi);
	const bool focused = GetFocus() == w;
	auto cell = [&](int x, int y, int width, COLORREF color) {
		HBRUSH b = CreateSolidBrush(color);
		RECT r = { x - 1, y, x + width + 1, y + lh };
		FillRect(mem, &r, b);
		DeleteObject(b);
	};
	const int rows = VisibleRows() + 1;
	for (int r = 0; r < rows; r++)
	{
		const int64 first = (int64)(g.top + r) * cols;
		if (first >= g.size)
			break;
		const int y = (r + 1) * lh;
		SetTextColor(mem, GetSysColor(COLOR_GRAYTEXT));
		_stprintf_s(t, TEXT("%0*X"), digits, (uint32)first);
		TextOut(mem, 4, y + ty, t, (int)_tcslen(t));
		for (int i = 0; i < cols && first + i < g.size; i++)
		{
			const uint32 at = (uint32)first + i;
			const uint8 v = ByteAt(at);
			const bool selected = at >= lo && at <= hi;
			const bool frozen = S9xMemIsFrozen(g.system, g.domain, at);
			// The side being typed into shows the cursor strongest.
			for (int side = 0; side < 2; side++)
			{
				if (side == 1 && !GUI.HexEditorShowChars)
					break;
				const int x = side ? CharX(i) : ByteX(i);
				const int width = side ? g.cw : 2 * g.cw;
				COLORREF text = GetSysColor(COLOR_WINDOWTEXT);
				if (at == g.cursor && focused && (side == 1) == g.textSide)
				{
					cell(x, y, width, GetSysColor(COLOR_HIGHLIGHT));
					text = GetSysColor(COLOR_HIGHLIGHTTEXT);
				}
				else if (selected)
					cell(x, y, width, kSelectColor);
				else if (frozen)
					cell(x, y, width, kFrozenColor);
				SetTextColor(mem, text);
				if (side)
				{
					t[0] = v >= 0x20 && v < 0x7F ? (TCHAR)v : TEXT('.');
					TextOut(mem, x, y + ty, t, 1);
				}
				else
				{
					if (at == g.cursor && g.pending >= 0 && !g.textSide)
						_stprintf_s(t, TEXT("%X_"), g.pending);
					else
						_stprintf_s(t, TEXT("%02X"), v);
					TextOut(mem, x, y + ty, t, 2);
				}
			}
		}
	}

	BitBlt(dc, 0, 0, cr.right, cr.bottom, mem, 0, 0, SRCCOPY);
	SelectObject(mem, oldFont);
	SelectObject(mem, oldBmp);
	DeleteObject(bmp);
	DeleteDC(mem);
	EndPaint(w, &ps);
}

void ContextMenu(HWND w, int x, int y)
{
	if (x == -1 && y == -1)
	{
		RECT r;
		GetWindowRect(w, &r);
		x = r.left + 8;
		y = r.top + 8;
	}
	else
	{
		POINT p = { x, y };
		ScreenToClient(w, &p);
		uint32 at;
		bool text;
		uint32 lo, hi;
		SelectionRange(&lo, &hi);
		if (HitTest(p.x, p.y, &at, &text) && (at < lo || at > hi))
		{
			g.textSide = text;
			MoveCursor(at, false);
		}
	}
	const UINT writable = g.readOnly ? MF_GRAYED : 0;
	HMENU menu = CreatePopupMenu();
	AppendMenu(menu, MF_STRING | writable, 1, _L(TEXT("Freeze")));
	AppendMenu(menu, MF_STRING, 2, _L(TEXT("Unfreeze")));
	AppendMenu(menu, MF_STRING | (S9xMemFrozenCount() ? 0 : MF_GRAYED), 3, _L(TEXT("Unfreeze All")));
	AppendMenu(menu, MF_SEPARATOR, 0, NULL);
	AppendMenu(menu, MF_STRING | (g.size ? 0 : MF_GRAYED), 4, _L(TEXT("Copy")));
	AppendMenu(menu, MF_STRING, 5, _L(TEXT("Go To...")));
	const int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, x, y, 0, w, NULL);
	DestroyMenu(menu);
	switch (cmd)
	{
	case 1: Freeze(true); break;
	case 2: Freeze(false); break;
	case 3: S9xMemClearFreezes(); InvalidateRect(g.grid, NULL, FALSE); break;
	case 4: Copy(); break;
	case 5:
		SetFocus(GetDlgItem(g.dlg, IDC_HEX_GOTO));
		SendDlgItemMessage(g.dlg, IDC_HEX_GOTO, EM_SETSEL, 0, -1);
		break;
	}
}

void KeyDown(WPARAM key)
{
	const bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
	const int64 cols = Columns(), page = (int64)VisibleRows() * cols, at = g.cursor;
	switch (key)
	{
	case VK_LEFT:  MoveCursor(at - 1, shift); break;
	case VK_RIGHT: MoveCursor(at + 1, shift); break;
	case VK_UP:    MoveCursor(at - cols, shift); break;
	case VK_DOWN:  MoveCursor(at + cols, shift); break;
	case VK_PRIOR: MoveCursor(at - page, shift); break;
	case VK_NEXT:  MoveCursor(at + page, shift); break;
	case VK_HOME:  MoveCursor(ctrl ? 0 : at - at % cols, shift); break;
	case VK_END:   MoveCursor(ctrl ? (int64)g.size - 1 : at - at % cols + cols - 1, shift); break;
	case VK_TAB:
		g.textSide = !g.textSide && GUI.HexEditorShowChars;
		g.pending = -1;
		InvalidateRect(g.grid, NULL, FALSE);
		break;
	case VK_ESCAPE:
		g.pending = -1;
		InvalidateRect(g.grid, NULL, FALSE);
		break;
	case VK_F3:
		Find(!shift);
		break;
	case 'C':
		if (ctrl)
			Copy();
		break;
	case 'G':
	case 'F':
		if (ctrl)
		{
			const int id = key == 'G' ? IDC_HEX_GOTO : IDC_HEX_FIND;
			SetFocus(GetDlgItem(g.dlg, id));
			SendDlgItemMessage(g.dlg, id, EM_SETSEL, 0, -1);
		}
		break;
	}
}

void Char(TCHAR c)
{
	if (GetKeyState(VK_CONTROL) < 0 || !g.size)
		return;
	if (g.textSide)
	{
		if (c >= 0x20 && c < 0x7F && WriteByte(g.cursor, (uint8)c))
			MoveCursor((int64)g.cursor + 1, false);
		return;
	}
	if (!_istxdigit(c))
		return;
	const int v = _istdigit(c) ? c - '0' : (_totupper(c) - 'A' + 10);
	if (g.pending < 0)
	{
		if (g.readOnly)
		{
			WriteByte(g.cursor, 0);   // says why
			return;
		}
		g.pending = v;
		InvalidateRect(g.grid, NULL, FALSE);
		return;
	}
	const uint8 value = (uint8)(g.pending << 4 | v);
	g.pending = -1;
	if (WriteByte(g.cursor, value))
		MoveCursor((int64)g.cursor + 1, false);
}

LRESULT CALLBACK GridProc(HWND w, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
	case WM_GETDLGCODE:
		return DLGC_WANTALLKEYS | DLGC_WANTARROWS | DLGC_WANTCHARS | DLGC_WANTTAB;
	case WM_PAINT:
		PaintGrid(w);
		return 0;
	case WM_ERASEBKGND:
		return 1;
	case WM_SIZE:
		if (g.grid == w)
		{
			UpdateScroll();
			Redraw();
			if (g.tip)
			{
				TOOLINFO ti = { sizeof(ti) };
				ti.hwnd = w;
				ti.uId = 1;
				GetClientRect(w, &ti.rect);
				SendMessage(g.tip, TTM_NEWTOOLRECT, 0, (LPARAM)&ti);
			}
		}
		return 0;
	case WM_SETFOCUS:
	case WM_KILLFOCUS:
		InvalidateRect(w, NULL, FALSE);
		return 0;
	case WM_VSCROLL:
	{
		SCROLLINFO si = { sizeof(si) };
		si.fMask = SIF_ALL;
		GetScrollInfo(w, SB_VERT, &si);
		int64 top = g.top;
		switch (LOWORD(wParam))
		{
		case SB_LINEUP:        top--; break;
		case SB_LINEDOWN:      top++; break;
		case SB_PAGEUP:        top -= si.nPage; break;
		case SB_PAGEDOWN:      top += si.nPage; break;
		case SB_THUMBTRACK:
		case SB_THUMBPOSITION: top = si.nTrackPos; break;
		case SB_TOP:           top = 0; break;
		case SB_BOTTOM:        top = RowCount(); break;
		}
		ScrollTo(top);
		return 0;
	}
	case WM_MOUSEWHEEL:
		g.wheel += GET_WHEEL_DELTA_WPARAM(wParam);
		while (g.wheel >= WHEEL_DELTA || g.wheel <= -WHEEL_DELTA)
		{
			const int step = g.wheel > 0 ? -3 : 3;
			g.wheel += g.wheel > 0 ? -WHEEL_DELTA : WHEEL_DELTA;
			ScrollTo((int64)g.top + step);
		}
		return 0;
	case WM_LBUTTONDOWN:
	{
		SetFocus(w);
		uint32 at;
		bool text;
		if (HitTest(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), &at, &text))
		{
			g.textSide = text;
			MoveCursor(at, (wParam & MK_SHIFT) != 0);
			SetCapture(w);
		}
		return 0;
	}
	case WM_MOUSEMOVE:
	{
		uint32 at;
		bool text;
		const bool over = HitTest(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), &at, &text);
		if (GetCapture() == w && over && at != g.cursor)
			MoveCursor(at, true);
		const uint32 hover = over ? at : 0xFFFFFFFF;
		if (hover != g.hover && g.tip)
		{
			g.hover = hover;
			SendMessage(g.tip, TTM_POP, 0, 0);   // shows again for the new byte
		}
		return 0;
	}
	case WM_LBUTTONUP:
		if (GetCapture() == w)
			ReleaseCapture();
		return 0;
	case WM_CONTEXTMENU:
		ContextMenu(w, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
		return 0;
	case WM_KEYDOWN:
		KeyDown(wParam);
		return 0;
	case WM_CHAR:
		Char((TCHAR)wParam);
		return 0;
	case WM_NOTIFY:
	{
		NMTTDISPINFO *info = (NMTTDISPINFO *)lParam;
		if (info->hdr.code == TTN_GETDISPINFO)
		{
			static TCHAR text[128];
			text[0] = 0;
			if (g.hover < g.size)
			{
				const uint8 v = ByteAt(g.hover);
				_stprintf_s(text, TEXT("%s $%0*X\n%s $%02X (%u)%s%s"), _L(TEXT("Address:")), Digits(), g.hover,
				            _L(TEXT("Value:")), v, v,
				            S9xMemIsFrozen(g.system, g.domain, g.hover) ? TEXT("\n") : TEXT(""),
				            S9xMemIsFrozen(g.system, g.domain, g.hover) ? _L(TEXT("Frozen")) : TEXT(""));
			}
			info->lpszText = text;
			return 0;
		}
		break;
	}
	}
	return DefWindowProc(w, msg, wParam, lParam);
}

// Enter in Go to jumps; in Find it finds (Shift: backwards).
LRESULT CALLBACK EditProc(HWND w, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR ref)
{
	if (msg == WM_GETDLGCODE && wParam == VK_RETURN)
		return DLGC_WANTALLKEYS;
	if (msg == WM_CHAR && (wParam == '\r' || wParam == '\n'))
		return 0;
	if (msg == WM_KEYDOWN && wParam == VK_RETURN)
	{
		if (ref == IDC_HEX_GOTO)
			GoTo();
		else
			Find(GetKeyState(VK_SHIFT) >= 0);
		return 0;
	}
	if (msg == WM_KEYDOWN && wParam == VK_F3 && ref == IDC_HEX_FIND)
	{
		Find(GetKeyState(VK_SHIFT) >= 0);
		return 0;
	}
	if (msg == WM_NCDESTROY)
		RemoveWindowSubclass(w, EditProc, kEditSubclass);
	return DefSubclassProc(w, msg, wParam, lParam);
}

INT_PTR CALLBACK DlgHexEditor(HWND hDlg, UINT msg, WPARAM wParam, LPARAM)
{
	switch (msg)
	{
	case WM_INITDIALOG:
	{
		g = HexState();
		g.dlg = hDlg;
		g.grid = GetDlgItem(hDlg, IDC_HEX_GRID);

		HDC dc = GetDC(hDlg);
		g.font = CreateFont(-MulDiv(9, GetDeviceCaps(dc, LOGPIXELSY), 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
		                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
		                    FIXED_PITCH | FF_MODERN, TEXT("Consolas"));
		HGDIOBJ old = SelectObject(dc, g.font);
		TEXTMETRIC tm;
		GetTextMetrics(dc, &tm);
		g.cw = tm.tmAveCharWidth;
		g.ch = tm.tmHeight;
		SelectObject(dc, old);
		ReleaseDC(hDlg, dc);

		HWND mode = GetDlgItem(hDlg, IDC_HEX_FIND_MODE);
		SendMessage(mode, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("Hex")));
		SendMessage(mode, CB_ADDSTRING, 0, (LPARAM)_L(TEXT("Text")));
		SendMessage(mode, CB_SETCURSEL, 0, 0);
		HWND columns = GetDlgItem(hDlg, IDC_HEX_COLUMNS);
		for (const TCHAR *c : { TEXT("8"), TEXT("16"), TEXT("32") })
			SendMessage(columns, CB_ADDSTRING, 0, (LPARAM)c);
		SendMessage(columns, CB_SETCURSEL, Columns() == 8 ? 0 : Columns() == 16 ? 1 : 2, 0);
		CheckDlgButton(hDlg, IDC_HEX_AUTOUPDATE, BST_CHECKED);
		CheckDlgButton(hDlg, IDC_HEX_SHOWCHARS, GUI.HexEditorShowChars ? BST_CHECKED : BST_UNCHECKED);
		CheckDlgButton(hDlg, IDC_HEX_DENSE, GUI.HexEditorDense ? BST_CHECKED : BST_UNCHECKED);
		CheckDlgButton(hDlg, IDC_HEX_TOOLTIPS, GUI.HexEditorTooltips ? BST_CHECKED : BST_UNCHECKED);
		SetWindowSubclass(GetDlgItem(hDlg, IDC_HEX_GOTO), EditProc, kEditSubclass, IDC_HEX_GOTO);
		SetWindowSubclass(GetDlgItem(hDlg, IDC_HEX_FIND), EditProc, kEditSubclass, IDC_HEX_FIND);

		g.tip = CreateWindowEx(WS_EX_TOPMOST, TOOLTIPS_CLASS, NULL, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP,
		                       CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, hDlg, NULL, g_hInst, NULL);
		if (g.tip)
		{
			TOOLINFO ti = { sizeof(ti) };
			ti.uFlags = TTF_SUBCLASS;
			ti.hwnd = g.grid;
			ti.uId = 1;
			ti.lpszText = LPSTR_TEXTCALLBACK;
			GetClientRect(g.grid, &ti.rect);
			SendMessage(g.tip, TTM_ADDTOOL, 0, (LPARAM)&ti);
			SendMessage(g.tip, TTM_SETMAXTIPWIDTH, 0, 400);
			SendMessage(g.tip, TTM_ACTIVATE, GUI.HexEditorTooltips, 0);
		}

		DebugViewers_Register(hDlg, &g.autoUpdate, NULL);
		RefreshList();
		Redraw();
		return TRUE;
	}
	case WM_USER_VIEWER_REFRESH:
		RefreshList();
		Redraw();
		return TRUE;
	case WM_COMMAND:
		switch (LOWORD(wParam))
		{
		case IDC_HEX_MEMORY:
			if (HIWORD(wParam) == CBN_DROPDOWN)
				RefreshList();
			else if (HIWORD(wParam) == CBN_SELCHANGE)
				SelectEntry((int)SendDlgItemMessage(hDlg, IDC_HEX_MEMORY, CB_GETCURSEL, 0, 0));
			return TRUE;
		case IDC_HEX_AUTOUPDATE:
			g.autoUpdate = IsDlgButtonChecked(hDlg, IDC_HEX_AUTOUPDATE) == BST_CHECKED;
			return TRUE;
		case IDC_HEX_REFRESH:
			RefreshList();
			Redraw();
			return TRUE;
		case IDC_HEX_FIND_NEXT:
		case IDC_HEX_FIND_PREV:
			Find(LOWORD(wParam) == IDC_HEX_FIND_NEXT);
			return TRUE;
		case IDC_HEX_COLUMNS:
			if (HIWORD(wParam) == CBN_SELCHANGE)
			{
				static const int kColumns[] = { 8, 16, 32 };
				const int sel = (int)SendDlgItemMessage(hDlg, IDC_HEX_COLUMNS, CB_GETCURSEL, 0, 0);
				GUI.HexEditorColumns = kColumns[sel >= 0 && sel < 3 ? sel : 1];
				g.top = g.cursor / Columns();
				UpdateScroll();
				EnsureVisible(g.cursor);
				Redraw();
			}
			return TRUE;
		case IDC_HEX_SHOWCHARS:
		case IDC_HEX_DENSE:
		case IDC_HEX_TOOLTIPS:
			GUI.HexEditorShowChars = IsDlgButtonChecked(hDlg, IDC_HEX_SHOWCHARS) == BST_CHECKED;
			GUI.HexEditorDense = IsDlgButtonChecked(hDlg, IDC_HEX_DENSE) == BST_CHECKED;
			GUI.HexEditorTooltips = IsDlgButtonChecked(hDlg, IDC_HEX_TOOLTIPS) == BST_CHECKED;
			if (!GUI.HexEditorShowChars)
				g.textSide = false;
			if (g.tip)
				SendMessage(g.tip, TTM_ACTIVATE, GUI.HexEditorTooltips, 0);
			UpdateScroll();
			Redraw();
			return TRUE;
		case IDOK:
		case IDCANCEL:
			return TRUE;   // Enter and Escape belong to the grid and fields
		}
		break;
	case WM_CLOSE:
		DestroyWindow(hDlg);
		return TRUE;
	case WM_DESTROY:
		DebugViewers_Unregister(hDlg);
		if (g.font)
			DeleteObject(g.font);
		g = HexState();
		return TRUE;
	}
	return FALSE;
}

} // namespace

HWND WinCreateHexEditorDialog(HWND owner)
{
	static bool registered = false;
	if (!registered)
	{
		WNDCLASSEX wc = { sizeof(wc) };
		wc.style = CS_DBLCLKS;
		wc.lpfnWndProc = GridProc;
		wc.hInstance = g_hInst;
		wc.hCursor = LoadCursor(NULL, IDC_IBEAM);
		wc.lpszClassName = kGridClass;
		registered = RegisterClassEx(&wc) != 0;
	}
	INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_WIN95_CLASSES };
	InitCommonControlsEx(&icc);
	return CreateDialog(g_hInst, MAKEINTRESOURCE(IDD_HEX_EDITOR), owner, DlgHexEditor);
}

void WinShowHexEditorDialog()
{
	ToolWindows_Show(TOOL_HEX_EDITOR);
}
