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
#include "../cheats.h"
#ifdef RETROACHIEVEMENTS_SUPPORT
#include "../retroachievements.h"
#endif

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

// One HexState per Hex Editor window; G() is the one whose message is being handled.
HexState *g_hex = nullptr;
const TCHAR kHexProp[] = TEXT("SuperSnes9xHexState");

HexState &G()
{
	return *g_hex;
}

struct HexScope
{
	HexState *prev, *self;
	explicit HexScope(HWND dlg) : prev(g_hex), self(dlg ? (HexState *)GetProp(dlg, kHexProp) : nullptr)
	{
		if (self)
			g_hex = self;
	}
	~HexScope() { g_hex = prev; }
};

const S9xMemDomain *Current()
{
	if (G().system < 0)
		return NULL;
	int count = 0;
	const S9xMemDomain *d = S9xMemDomains(G().system, &count);
	return G().domain >= 0 && G().domain < count ? &d[G().domain] : NULL;
}

int Columns()
{
	return GUI.HexEditorColumns == 8 || GUI.HexEditorColumns == 32 ? GUI.HexEditorColumns : 16;
}

int Digits()
{
	int digits = 4;
	while (digits < 8 && G().size > 1 && ((G().size - 1) >> (digits * 4)))
		digits++;
	return digits;
}

int LineHeight()
{
	return GUI.HexEditorDense ? G().ch : G().ch + 4;
}

uint32 RowCount()
{
	return (G().size + Columns() - 1) / Columns();
}

int VisibleRows()
{
	RECT cr;
	GetClientRect(G().grid, &cr);
	return (std::max)(1, (int)(cr.bottom - LineHeight()) / LineHeight());
}

int HexX()
{
	return 4 + (Digits() + 2) * G().cw;
}

int ByteX(int i)
{
	return HexX() + i * 3 * G().cw;
}

int CharX(int i)
{
	return HexX() + Columns() * 3 * G().cw + G().cw + i * G().cw;
}

uint8 ByteAt(uint32 offset)
{
	if (offset >= G().shownStart && offset - G().shownStart < G().shown.size())
		return G().shown[offset - G().shownStart];
	const S9xMemDomain *d = Current();
	return d && offset < G().size ? d->read(offset) : 0;
}

// The rows on screen, read again.
void ReadShown()
{
	const S9xMemDomain *d = Current();
	G().shown.clear();
	if (!d)
		return;
	G().size = d->size();
	G().shownStart = G().top * Columns();
	if (G().shownStart >= G().size)
		return;
	const uint32 count = (std::min)(G().size - G().shownStart, (uint32)(VisibleRows() + 1) * Columns());
	G().shown.resize(count);
	for (uint32 i = 0; i < count; i++)
		G().shown[i] = d->read(G().shownStart + i);
}

void SetStatus()
{
	tstring s;
	if (Current() && G().size)
	{
		TCHAR buf[128];
		const uint8 v = ByteAt(G().cursor);
		_stprintf_s(buf, TEXT("%s $%0*X    %s $%02X (%u)"), _L(TEXT("Location:")), Digits(), G().cursor,
		            _L(TEXT("Value:")), v, v);
		s = buf;
		const uint32 count = (G().cursor > G().anchor ? G().cursor - G().anchor : G().anchor - G().cursor) + 1;
		if (count > 1)
		{
			_stprintf_s(buf, _L(TEXT("Selection: %u bytes")), count);
			s += TEXT("    ");
			s += buf;
		}
		if (G().readOnly)
		{
			s += TEXT("    ");
			s += _L(TEXT("Read-only"));
		}
	}
	if (!G().message.empty())
		s += (s.empty() ? TEXT("") : TEXT("    ")) + G().message;
	if (s != G().status)
	{
		G().status = s;
		SetDlgItemText(G().dlg, IDC_HEX_STATUS, s.c_str());
	}
}

void UpdateScroll()
{
	const uint32 rows = RowCount();
	const uint32 page = (uint32)VisibleRows();
	const uint32 maxTop = rows > page ? rows - page : 0;
	if (G().top > maxTop)
		G().top = maxTop;
	SCROLLINFO si = { sizeof(si) };
	si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL;
	si.nMin = 0;
	si.nMax = rows ? (int)rows - 1 : 0;
	si.nPage = page;
	si.nPos = (int)G().top;
	SetScrollInfo(G().grid, SB_VERT, &si, TRUE);
}

void Redraw()
{
	ReadShown();
	InvalidateRect(G().grid, NULL, FALSE);
	SetStatus();
}

void ScrollTo(int64 top)
{
	const int64 rows = RowCount(), page = VisibleRows();
	top = (std::max)((int64)0, (std::min)(top, rows - page));
	if ((uint32)top == G().top)
		return;
	G().top = (uint32)top;
	UpdateScroll();
	Redraw();
}

void EnsureVisible(uint32 offset)
{
	const int64 row = offset / Columns(), page = VisibleRows();
	if (row < G().top)
		ScrollTo(row);
	else if (row >= (int64)G().top + page)
		ScrollTo(row - page + 1);
}

void MoveCursor(int64 offset, bool extend)
{
	if (!G().size)
		return;
	offset = (std::max)((int64)0, (std::min)(offset, (int64)G().size - 1));
	G().cursor = (uint32)offset;
	if (!extend)
		G().anchor = G().cursor;
	G().pending = -1;
	G().message.clear();
	EnsureVisible(G().cursor);
	InvalidateRect(G().grid, NULL, FALSE);
	SetStatus();
}

void SelectionRange(uint32 *lo, uint32 *hi)
{
	*lo = (std::min)(G().cursor, G().anchor);
	*hi = (std::max)(G().cursor, G().anchor);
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
	const bool same = list.size() == G().list.size() &&
	                  std::equal(list.begin(), list.end(), G().list.begin(), [](const Entry &a, const Entry &b) {
		                  return a.system == b.system && a.domain == b.domain;
	                  });
	HWND combo = GetDlgItem(G().dlg, IDC_HEX_MEMORY);
	if (!same)
	{
		G().list = list;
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
	for (size_t i = 0; i < G().list.size(); i++)
		if (G().list[i].system == G().system && G().list[i].domain == G().domain)
			sel = (int)i;
	if (sel < 0 && !G().list.empty())
	{
		// Gone, or nothing picked yet: the first.
		sel = 0;
		G().system = G().list[0].system;
		G().domain = G().list[0].domain;
		G().top = G().cursor = G().anchor = 0;
		G().pending = -1;
	}
	if (G().list.empty())
		G().system = G().domain = -1;
	// Not while it's dropped down: the frame refresh would move the highlight.
	if (!SendMessage(combo, CB_GETDROPPEDSTATE, 0, 0) && SendMessage(combo, CB_GETCURSEL, 0, 0) != sel)
		SendMessage(combo, CB_SETCURSEL, sel, 0);
	const S9xMemDomain *d = Current();
	const uint32 oldSize = G().size;
	G().size = d ? d->size() : 0;
	G().readOnly = !d || !d->write;
	if (G().cursor >= G().size)
		G().cursor = G().anchor = G().size ? G().size - 1 : 0;
	if (!same || G().size != oldSize)
		UpdateScroll();
}

void SelectEntry(int index)
{
	if (index < 0 || index >= (int)G().list.size())
		return;
	G().system = G().list[index].system;
	G().domain = G().list[index].domain;
	G().top = G().cursor = G().anchor = 0;
	G().pending = -1;
	G().message.clear();
	RefreshList();
	UpdateScroll();
	Redraw();
}

bool WriteByte(uint32 offset, uint8 value)
{
	const S9xMemDomain *d = Current();
	if (!d || !d->write || offset >= G().size)
	{
		G().message = _L(TEXT("Read-only"));
		SetStatus();
		return false;
	}
	d->write(offset, value);
	if (S9xMemIsFrozen(G().system, G().domain, offset))
		S9xMemFreeze(G().system, G().domain, offset, value);   // frozen at the new value
	if (offset >= G().shownStart && offset - G().shownStart < G().shown.size())
		G().shown[offset - G().shownStart] = d->read(offset);
	InvalidateRect(G().grid, NULL, FALSE);
	return true;
}

// "A9 00 8D" in Hex mode, the characters themselves in Text mode.
bool Pattern(std::vector<uint8> *out)
{
	TCHAR text[256];
	GetDlgItemText(G().dlg, IDC_HEX_FIND, text, _countof(text));
	out->clear();
	if (SendDlgItemMessage(G().dlg, IDC_HEX_FIND_MODE, CB_GETCURSEL, 0, 0) == 1)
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
	if (!d || !Pattern(&pattern) || pattern.size() > G().size)
		return;
	std::vector<uint8> data(G().size);
	for (uint32 i = 0; i < G().size; i++)
		data[i] = d->read(i);
	const uint32 n = (uint32)pattern.size();
	auto match = [&](uint32 at) { return memcmp(&data[at], pattern.data(), n) == 0; };
	const uint32 last = G().size - n;
	int64 found = -1;
	for (uint32 step = 1; step <= last + 1 && found < 0; step++)
	{
		// Wrapping round from the cursor, one way or the other.
		const uint32 at = forward ? (uint32)((G().cursor + step) % (last + 1))
		                          : (uint32)(((int64)G().cursor - step % (last + 1) + last + 1) % (last + 1));
		if (match(at))
			found = at;
	}
	if (found < 0)
	{
		G().message = _L(TEXT("Not found."));
		SetStatus();
		return;
	}
	MoveCursor(found, false);
	G().anchor = (uint32)found + n - 1;
	InvalidateRect(G().grid, NULL, FALSE);
	SetStatus();
}

void GoTo()
{
	TCHAR text[32];
	GetDlgItemText(G().dlg, IDC_HEX_GOTO, text, _countof(text));
	uint32 offset;
	if (ParseHex(text[0] == '$' ? text + 1 : text, &offset))
		MoveCursor(offset, false);
	SetFocus(G().grid);
}

void Copy()
{
	uint32 lo, hi;
	SelectionRange(&lo, &hi);
	if (!G().size)
		return;
	std::wstring text;
	for (uint32 i = lo; i <= hi; i++)
	{
		wchar_t b[4];
		swprintf_s(b, i < hi ? L"%02X " : L"%02X", ByteAt(i));
		text += b;
	}
	if (!OpenClipboard(G().dlg))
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
	for (uint32 i = lo; i <= hi && i < G().size; i++)
	{
		if (on)
			S9xMemFreeze(G().system, G().domain, i, ByteAt(i));
		else
			S9xMemUnfreeze(G().system, G().domain, i);
	}
	InvalidateRect(G().grid, NULL, FALSE);
}

// The byte under a point in the grid, and which side it's on.
bool HitTest(int x, int y, uint32 *offset, bool *text)
{
	const int lh = LineHeight(), cols = Columns();
	if (y < lh || !G().size)
		return false;
	const int64 row = G().top + (y - lh) / lh;
	int col = -1;
	if (x >= HexX() && x < ByteX(cols))
	{
		col = (x - HexX()) / (3 * G().cw);
		*text = false;
	}
	else if (GUI.HexEditorShowChars && x >= CharX(0) && x < CharX(cols))
	{
		col = (x - CharX(0)) / G().cw;
		*text = true;
	}
	if (col < 0)
		return false;
	const int64 at = row * cols + col;
	if (at >= G().size)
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
	HGDIOBJ oldFont = SelectObject(mem, G().font);
	FillRect(mem, &cr, GetSysColorBrush(COLOR_WINDOW));
	SetBkMode(mem, TRANSPARENT);

	const int lh = LineHeight(), cols = Columns(), digits = Digits(), ty = (lh - G().ch) / 2;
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
		const int64 first = (int64)(G().top + r) * cols;
		if (first >= G().size)
			break;
		const int y = (r + 1) * lh;
		SetTextColor(mem, GetSysColor(COLOR_GRAYTEXT));
		_stprintf_s(t, TEXT("%0*X"), digits, (uint32)first);
		TextOut(mem, 4, y + ty, t, (int)_tcslen(t));
		for (int i = 0; i < cols && first + i < G().size; i++)
		{
			const uint32 at = (uint32)first + i;
			const uint8 v = ByteAt(at);
			const bool selected = at >= lo && at <= hi;
			const bool frozen = S9xMemIsFrozen(G().system, G().domain, at);
			// The side being typed into shows the cursor strongest.
			for (int side = 0; side < 2; side++)
			{
				if (side == 1 && !GUI.HexEditorShowChars)
					break;
				const int x = side ? CharX(i) : ByteX(i);
				const int width = side ? G().cw : 2 * G().cw;
				COLORREF text = GetSysColor(COLOR_WINDOWTEXT);
				if (at == G().cursor && focused && (side == 1) == G().textSide)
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
					if (at == G().cursor && G().pending >= 0 && !G().textSide)
						_stprintf_s(t, TEXT("%X_"), G().pending);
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

// The selection for Add Cheat / Add Watch: 1-4 bytes from *at; 0: more than that.
int CheatBytes(uint32 *at)
{
	uint32 lo, hi;
	SelectionRange(&lo, &hi);
	*at = lo;
	return hi - lo < 4 && hi < G().size ? (int)(hi - lo + 1) : 0;
}

// Where a shown byte sits in the cheat search's memory (WRAM, SRAM, then I-RAM/HRAM); -1: elsewhere.
int CheatFlatOf(uint32 at)
{
	const S9xMemDomain *d = Current();
	if (!d || Settings.StopEmulation)
		return -1;
	const bool gb = G().system == S9X_MEM_GB;
	if (gb != S9xCheatsGBMode())   // the cheats are the other system's (SGB BIOS: the GB game's)
		return -1;
	int flat = -1;
	if (!strcmp(d->name, "wram"))
		flat = (int)at;
	else if (!strcmp(d->name, "sram"))
		flat = 0x20000 + (int)at;
	else if (gb && !strcmp(d->name, "hram"))
		flat = 0x30000 + (int)at;
	else if (!strcmp(d->name, "bus"))
	{
		if (gb)
			flat = S9xCheatGBToFlat(at);
		else if ((at >> 16) == 0x7E || (at >> 16) == 0x7F)
			flat = (int)(at - 0x7E0000);
		else if (!(at & 0x400000) && (at & 0xFFFF) < 0x2000)   // WRAM's low mirror
			flat = (int)(at & 0x1FFF);
	}
	if (flat < 0)
		return -1;
	if (flat < 0x20000)
		return flat < (int)Cheat.ram_size ? flat : -1;
	if (flat < 0x30000)
		return flat - 0x20000 < (int)Cheat.sram_size ? flat : -1;
	return flat - 0x30000 < (int)Cheat.iram_size ? flat : -1;
}

// `size` bytes from `at` as one run of the cheat search's memory; -1: not.
int CheatFlat(uint32 at, int size)
{
	const int flat = CheatFlatOf(at);
	for (int i = 1; i < size && flat >= 0; i++)
		if (CheatFlatOf(at + i) != flat + i)
			return -1;
	return flat;
}

// The cheat address of `size` bytes from `at`; false: no cheat can go there.
bool CheatAddress(uint32 at, int size, uint32 *address)
{
	const S9xMemDomain *d = Current();
	if (!d || Settings.StopEmulation)
		return false;
	if (G().system == S9X_MEM_SNES && !S9xCheatsGBMode() && !strcmp(d->name, "bus"))
	{
		*address = at;   // any S-CPU address, ROM included
		return (at & 0xFFFF) + size <= 0x10000;
	}
	const int flat = CheatFlat(at, size);
	if (flat < 0)
		return false;
	*address = S9xCheatFlatToAddress(flat);
	return true;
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
			G().textSide = text;
			MoveCursor(at, false);
		}
	}
	const UINT writable = G().readOnly ? MF_GRAYED : 0;
	HMENU menu = CreatePopupMenu();
	AppendMenu(menu, MF_STRING | writable, 1, _L(TEXT("Freeze")));
	AppendMenu(menu, MF_STRING, 2, _L(TEXT("Unfreeze")));
	AppendMenu(menu, MF_STRING | (S9xMemFrozenCount() ? 0 : MF_GRAYED), 3, _L(TEXT("Unfreeze All")));
	AppendMenu(menu, MF_SEPARATOR, 0, NULL);
	AppendMenu(menu, MF_STRING | (G().size ? 0 : MF_GRAYED), 4, _L(TEXT("Copy")));
	AppendMenu(menu, MF_STRING, 5, _L(TEXT("Go To...")));

	// The selected 1-4 bytes as a cheat (Cheat Editor) or a watch (on the game screen).
	uint32 at = 0, cheatAt = 0;
	const int bytes = CheatBytes(&at);
	bool hardcore = false;
#ifdef RETROACHIEVEMENTS_SUPPORT
	hardcore = RA_IsHardcoreModeActive();
#endif
	const bool canCheat = bytes && !hardcore && CheatAddress(at, bytes, &cheatAt);
	const int watchFlat = bytes ? CheatFlat(at, bytes) : -1;
	AppendMenu(menu, MF_SEPARATOR, 0, NULL);
	AppendMenu(menu, MF_STRING | (canCheat ? 0 : MF_GRAYED), 6, _L(TEXT("Add Cheat...")));
	AppendMenu(menu, MF_STRING | (watchFlat >= 0 ? 0 : MF_GRAYED), 7, _L(TEXT("Add Watch")));

	const int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, x, y, 0, w, NULL);
	DestroyMenu(menu);
	switch (cmd)
	{
	case 1: Freeze(true); break;
	case 2: Freeze(false); break;
	case 3: S9xMemClearFreezes(); InvalidateRect(G().grid, NULL, FALSE); break;
	case 4: Copy(); break;
	case 5:
		SetFocus(GetDlgItem(G().dlg, IDC_HEX_GOTO));
		SendDlgItemMessage(G().dlg, IDC_HEX_GOTO, EM_SETSEL, 0, -1);
		break;
	case 6:
	{
		uint32 value = 0;
		for (int i = 0; i < bytes; i++)
			value |= (uint32)ByteAt(at + i) << (8 * i);
		WinAddCheatDialog(G().dlg, cheatAt, bytes, value);
		break;
	}
	case 7:
		if (!WinAddWatch(watchFlat, bytes, 3))
		{
			G().message = _L(TEXT("All 16 watches are in use. Clear Watches in Cheat Search frees them."));
			SetStatus();
		}
		break;
	}
}

void KeyDown(WPARAM key)
{
	const bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
	const int64 cols = Columns(), page = (int64)VisibleRows() * cols, at = G().cursor;
	switch (key)
	{
	case VK_LEFT:  MoveCursor(at - 1, shift); break;
	case VK_RIGHT: MoveCursor(at + 1, shift); break;
	case VK_UP:    MoveCursor(at - cols, shift); break;
	case VK_DOWN:  MoveCursor(at + cols, shift); break;
	case VK_PRIOR: MoveCursor(at - page, shift); break;
	case VK_NEXT:  MoveCursor(at + page, shift); break;
	case VK_HOME:  MoveCursor(ctrl ? 0 : at - at % cols, shift); break;
	case VK_END:   MoveCursor(ctrl ? (int64)G().size - 1 : at - at % cols + cols - 1, shift); break;
	case VK_TAB:
		G().textSide = !G().textSide && GUI.HexEditorShowChars;
		G().pending = -1;
		InvalidateRect(G().grid, NULL, FALSE);
		break;
	case VK_ESCAPE:
		G().pending = -1;
		InvalidateRect(G().grid, NULL, FALSE);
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
			SetFocus(GetDlgItem(G().dlg, id));
			SendDlgItemMessage(G().dlg, id, EM_SETSEL, 0, -1);
		}
		break;
	}
}

void Char(TCHAR c)
{
	if (GetKeyState(VK_CONTROL) < 0 || !G().size)
		return;
	if (G().textSide)
	{
		if (c >= 0x20 && c < 0x7F && WriteByte(G().cursor, (uint8)c))
			MoveCursor((int64)G().cursor + 1, false);
		return;
	}
	if (!_istxdigit(c))
		return;
	const int v = _istdigit(c) ? c - '0' : (_totupper(c) - 'A' + 10);
	if (G().pending < 0)
	{
		if (G().readOnly)
		{
			WriteByte(G().cursor, 0);   // says why
			return;
		}
		G().pending = v;
		InvalidateRect(G().grid, NULL, FALSE);
		return;
	}
	const uint8 value = (uint8)(G().pending << 4 | v);
	G().pending = -1;
	if (WriteByte(G().cursor, value))
		MoveCursor((int64)G().cursor + 1, false);
}

LRESULT CALLBACK GridProc(HWND w, UINT msg, WPARAM wParam, LPARAM lParam)
{
	HexScope scope(GetParent(w));
	if (!scope.self)   // made with the dialog, before its WM_INITDIALOG
		return DefWindowProc(w, msg, wParam, lParam);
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
		if (G().grid == w)
		{
			UpdateScroll();
			Redraw();
			if (G().tip)
			{
				TOOLINFO ti = { sizeof(ti) };
				ti.hwnd = w;
				ti.uId = 1;
				GetClientRect(w, &ti.rect);
				SendMessage(G().tip, TTM_NEWTOOLRECT, 0, (LPARAM)&ti);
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
		int64 top = G().top;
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
		G().wheel += GET_WHEEL_DELTA_WPARAM(wParam);
		while (G().wheel >= WHEEL_DELTA || G().wheel <= -WHEEL_DELTA)
		{
			const int step = G().wheel > 0 ? -3 : 3;
			G().wheel += G().wheel > 0 ? -WHEEL_DELTA : WHEEL_DELTA;
			ScrollTo((int64)G().top + step);
		}
		return 0;
	case WM_LBUTTONDOWN:
	{
		SetFocus(w);
		uint32 at;
		bool text;
		if (HitTest(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), &at, &text))
		{
			G().textSide = text;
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
		if (GetCapture() == w && over && at != G().cursor)
			MoveCursor(at, true);
		const uint32 hover = over ? at : 0xFFFFFFFF;
		if (hover != G().hover && G().tip)
		{
			G().hover = hover;
			SendMessage(G().tip, TTM_POP, 0, 0);   // shows again for the new byte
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
			if (G().hover < G().size)
			{
				const uint8 v = ByteAt(G().hover);
				_stprintf_s(text, TEXT("%s $%0*X\n%s $%02X (%u)%s%s"), _L(TEXT("Address:")), Digits(), G().hover,
				            _L(TEXT("Value:")), v, v,
				            S9xMemIsFrozen(G().system, G().domain, G().hover) ? TEXT("\n") : TEXT(""),
				            S9xMemIsFrozen(G().system, G().domain, G().hover) ? _L(TEXT("Frozen")) : TEXT(""));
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
	if (msg == WM_NCDESTROY)
		RemoveWindowSubclass(w, EditProc, kEditSubclass);
	HexScope scope(GetParent(w));
	if (!scope.self)
		return DefSubclassProc(w, msg, wParam, lParam);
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
	return DefSubclassProc(w, msg, wParam, lParam);
}

INT_PTR CALLBACK DlgHexEditor(HWND hDlg, UINT msg, WPARAM wParam, LPARAM)
{
	HexScope scope(hDlg);
	if (!scope.self && msg != WM_INITDIALOG)
		return FALSE;
	switch (msg)
	{
	case WM_INITDIALOG:
	{
		g_hex = new HexState();   // this window's own
		SetProp(hDlg, kHexProp, g_hex);
		G().dlg = hDlg;
		G().grid = GetDlgItem(hDlg, IDC_HEX_GRID);

		HDC dc = GetDC(hDlg);
		G().font = CreateFont(-MulDiv(9, GetDeviceCaps(dc, LOGPIXELSY), 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
		                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
		                    FIXED_PITCH | FF_MODERN, TEXT("Consolas"));
		HGDIOBJ old = SelectObject(dc, G().font);
		TEXTMETRIC tm;
		GetTextMetrics(dc, &tm);
		G().cw = tm.tmAveCharWidth;
		G().ch = tm.tmHeight;
		SelectObject(dc, old);
		ReleaseDC(hDlg, dc);

		AttachControlTips(hDlg, IDD_HEX_EDITOR);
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

		G().tip = CreateWindowEx(WS_EX_TOPMOST, TOOLTIPS_CLASS, NULL, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP,
		                       CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, hDlg, NULL, g_hInst, NULL);
		if (G().tip)
		{
			TOOLINFO ti = { sizeof(ti) };
			ti.uFlags = TTF_SUBCLASS;
			ti.hwnd = G().grid;
			ti.uId = 1;
			ti.lpszText = LPSTR_TEXTCALLBACK;
			GetClientRect(G().grid, &ti.rect);
			SendMessage(G().tip, TTM_ADDTOOL, 0, (LPARAM)&ti);
			SendMessage(G().tip, TTM_SETMAXTIPWIDTH, 0, 400);
			SendMessage(G().tip, TTM_ACTIVATE, GUI.HexEditorTooltips, 0);
		}

		DebugViewers_Register(hDlg, &G().autoUpdate, NULL);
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
			G().autoUpdate = IsDlgButtonChecked(hDlg, IDC_HEX_AUTOUPDATE) == BST_CHECKED;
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
				G().top = G().cursor / Columns();
				UpdateScroll();
				EnsureVisible(G().cursor);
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
				G().textSide = false;
			if (G().tip)
				SendMessage(G().tip, TTM_ACTIVATE, GUI.HexEditorTooltips, 0);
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
		if (G().font)
			DeleteObject(G().font);
		RemoveProp(hDlg, kHexProp);
		delete scope.self;
		scope.self = nullptr;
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
