// Video > Translate: languages, the GDI text renderer that draws the
// translation in crisp game-sized pixels, and small text/picture helpers.

#include "wtranslate_internal.h"
#include "wsnes9x.h"

#include <png.h>
#include <string.h>
#include <wctype.h>
#include <objbase.h>
#include <msime.h>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace WinTr
{

// File > Language codes (English is "" there, "en" here). Fonts are tried in
// order; the bitmap faces (MS Gothic, SimSun, MingLiU, Gulim) give the
// cleanest small glyphs, GDI falls back per character when one lacks a script.
static const LangInfo kLanguages[] = {
	{ "en",       "English",                 L"en",      L"Tahoma",             10, false, false },
	{ "en_GB",    "British English",         L"en",      L"Tahoma",             10, false, false },
	{ "ja",       "Japanese",                L"ja",      L"MS Gothic",          10, false, true },
	{ "zh_CN",    "Simplified Chinese",      L"zh-Hans", L"SimSun",             12, false, true },
	{ "zh_TW",    "Traditional Chinese",     L"zh-Hant", L"MingLiU",            12, false, true },
	{ "ko",       "Korean",                  L"ko",      L"Gulim",              12, false, false },
	{ "fr",       "French",                  L"fr",      L"Tahoma",             10, false, false },
	{ "de",       "German",                  L"de",      L"Tahoma",             10, false, false },
	{ "es",       "Spanish",                 L"es",      L"Tahoma",             10, false, false },
	{ "it",       "Italian",                 L"it",      L"Tahoma",             10, false, false },
	{ "pt_BR",    "Brazilian Portuguese",    L"pt",      L"Tahoma",             10, false, false },
	{ "pt_PT",    "European Portuguese",     L"pt",      L"Tahoma",             10, false, false },
	{ "ru",       "Russian",                 L"ru",      L"Tahoma",             10, false, false },
	{ "uk",       "Ukrainian",               NULL,       L"Tahoma",             10, false, false },
	{ "sr@latin", "Serbian (Latin script)",  L"sr-Latn", L"Tahoma",             10, false, false },
	{ "pl",       "Polish",                  L"pl",      L"Tahoma",             10, false, false },
	{ "cs",       "Czech",                   L"cs",      L"Tahoma",             10, false, false },
	{ "hu",       "Hungarian",               L"hu",      L"Tahoma",             10, false, false },
	{ "ro",       "Romanian",                L"ro",      L"Tahoma",             10, false, false },
	{ "nl",       "Dutch",                   L"nl",      L"Tahoma",             10, false, false },
	{ "da",       "Danish",                  L"da",      L"Tahoma",             10, false, false },
	{ "nb",       "Norwegian Bokmal",        L"nb",      L"Tahoma",             10, false, false },
	{ "sv",       "Swedish",                 L"sv",      L"Tahoma",             10, false, false },
	{ "fi",       "Finnish",                 L"fi",      L"Tahoma",             10, false, false },
	{ "el",       "Greek",                   L"el",      L"Tahoma",             10, false, false },
	{ "tr",       "Turkish",                 L"tr",      L"Tahoma",             10, false, false },
	{ "id",       "Indonesian",              NULL,       L"Tahoma",             10, false, false },
	{ "vi",       "Vietnamese",              NULL,       L"Tahoma",             11, false, false },
	{ "ar",       "Arabic",                  L"ar",      L"Tahoma",             11, true,  false },
	{ "fa",       "Persian",                 NULL,       L"Tahoma",             11, true,  false },
	{ "he",       "Hebrew",                  NULL,       L"Tahoma",             11, true,  false },
	{ "hi",       "Hindi",                   NULL,       L"Nirmala UI",         12, false, false },
	{ "bn",       "Bengali",                 NULL,       L"Nirmala UI",         12, false, false },
};

// Games come in far fewer languages than the UI.
static const char *const kSourceCodes[] = { "ja", "en", "zh_CN", "zh_TW", "ko", "fr", "de", "es", "it", "pt_BR", "ru" };

const LangInfo *FindLanguage(const char *code)
{
	if (!code || !*code)
		code = "en";
	for (const LangInfo &l : kLanguages)
		if (!strcmp(l.code, code))
			return &l;
	return NULL;
}

const LangInfo &TargetLanguage()
{
	const std::string code = ToUtf8(GUI.UILanguage);
	const LangInfo *l = FindLanguage(code.c_str());
	return l ? *l : kLanguages[0];
}

const std::vector<LangInfo> &SourceLanguages()
{
	static std::vector<LangInfo> list;
	if (list.empty())
		for (const char *c : kSourceCodes)
			if (const LangInfo *l = FindLanguage(c))
				list.push_back(*l);
	return list;
}

const wchar_t *OcrTagFor(const char *source_code)
{
	if (source_code && *source_code)
	{
		const LangInfo *l = FindLanguage(source_code);
		return l ? l->ocr_tag : NULL;
	}
	// Auto: a CJK recognizer reads Latin letters too; most games that need
	// translating are Japanese.
	static const wchar_t *const order[] = { L"ja", L"zh-Hans", L"zh-Hant", L"ko", L"en" };
	for (const wchar_t *t : order)
		if (OcrHasLanguage(t))
			return t;
	return NULL;
}

std::string ToUtf8(const std::wstring &w)
{
	if (w.empty())
		return std::string();
	int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL);
	std::string s(n, '\0');
	WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, NULL, NULL);
	return s;
}

std::wstring FromUtf8(const std::string &s)
{
	if (s.empty())
		return std::wstring();
	int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0);
	std::wstring w(n, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
	return w;
}

static bool IsCjk(wchar_t c)
{
	return (c >= 0x3000 && c <= 0x30FF) ||   // CJK punctuation, kana
	       (c >= 0x3400 && c <= 0x4DBF) ||
	       (c >= 0x4E00 && c <= 0x9FFF) ||
	       (c >= 0xF900 && c <= 0xFAFF) ||
	       (c >= 0xFF00 && c <= 0xFFEF);     // full-width forms
}

static bool IsHangul(wchar_t c)
{
	return (c >= 0xAC00 && c <= 0xD7AF) || (c >= 0x1100 && c <= 0x11FF) || (c >= 0x3130 && c <= 0x318F);
}

std::string TidyOcrText(const std::string &s, bool cjk)
{
	std::wstring w = FromUtf8(s), out;
	for (size_t i = 0; i < w.size(); i++)
	{
		wchar_t c = w[i];
		if (c == L'\t' || c == L'\r')
			c = L' ';
		if (c == 0x3000)
		{
			// A word gap: kept wide next to CJK text, a plain space elsewhere.
			const wchar_t next = (i + 1 < w.size()) ? w[i + 1] : 0;
			if (out.empty() || out.back() == L' ' || out.back() == L'\n' || out.back() == 0x3000)
				continue;
			if (!cjk || (!IsCjk(out.back()) && !(IsCjk(next) && next != 0x3000)))
				c = L' ';
		}
		if (c == L' ')
		{
			if (out.empty() || out.back() == L' ' || out.back() == L'\n')
				continue;
			const wchar_t next = (i + 1 < w.size()) ? w[i + 1] : 0;
			if (cjk && (IsCjk(out.back()) || IsCjk(next)))
				continue;
		}
		out.push_back(c);
	}
	while (!out.empty() && (out.back() == L' ' || out.back() == L'\n' || out.back() == 0x3000))
		out.pop_back();
	return ToUtf8(out);
}

bool HasLetters(const std::string &utf8)
{
	const std::wstring w = FromUtf8(utf8);
	int letters = 0;
	for (wchar_t c : w)
	{
		if ((c >= 0x3040 && c <= 0x30FF) || (c >= 0x4E00 && c <= 0x9FFF) || IsHangul(c))
			return true;   // one kana or kanji is a word
		if (iswalpha(c))
			letters++;
	}
	return letters >= 2;
}

// No line may start with closing punctuation or end with an opening one.
static bool NoLineStart(wchar_t c)
{
	return wcschr(L"\x3001\x3002\xFF0C\xFF0E\x30FB\xFF1A\xFF1B\xFF1F\xFF01\x30FC\x300D\x300F\xFF09\x3011\x3009\x300B\x3015\xFF5D"
	              L"\x3041\x3043\x3045\x3047\x3049\x3063\x3083\x3085\x3087\x30A1\x30A3\x30A5\x30A7\x30A9\x30C3\x30E3\x30E5\x30E7"
	              L",.!?:;)]}\x2026", c) != NULL;
}

static bool NoLineEnd(wchar_t c)
{
	return wcschr(L"\x300C\x300E\xFF08\x3010\x3008\x300A\x3014\xFF5B([{", c) != NULL;
}

// Where a line may break: after spaces, and between CJK characters.
static std::vector<std::wstring> BreakUnits(const std::wstring &para)
{
	std::vector<std::wstring> units;
	std::wstring cur;
	auto flush = [&]() {
		if (!cur.empty())
		{
			units.push_back(cur);
			cur.clear();
		}
	};
	for (size_t i = 0; i < para.size(); i++)
	{
		const wchar_t c = para[i];
		const bool pair = c >= 0xD800 && c <= 0xDBFF && i + 1 < para.size();
		const std::wstring ch = pair ? para.substr(i, 2) : std::wstring(1, c);
		if (pair)
			i++;
		if (c == L' ')
		{
			cur += ch;
			flush();
			continue;
		}
		if (!cur.empty() && cur.back() != L' ' && !NoLineEnd(cur.back()) && !NoLineStart(c) &&
		    (IsCjk(c) || IsCjk(cur.back())))
			flush();   // before a CJK character, or from CJK into Latin
		cur += ch;
	}
	flush();
	return units;
}

static bool FontInstalled(const wchar_t *face)
{
	HDC dc = GetDC(NULL);
	LOGFONTW lf = {};
	lf.lfCharSet = DEFAULT_CHARSET;
	wcsncpy(lf.lfFaceName, face, LF_FACESIZE - 1);
	bool found = false;
	EnumFontFamiliesExW(dc, &lf, [](const LOGFONTW *, const TEXTMETRICW *, DWORD, LPARAM p) -> int {
		*(bool *)p = true;
		return 0;
	}, (LPARAM)&found, 0);
	ReleaseDC(NULL, dc);
	return found;
}

// Windows outside Asia may not have the bitmap CJK faces; these always ship.
static std::wstring ResolveFace(const std::wstring &want)
{
	static const wchar_t *const fallbacks[][2] = {
		{ L"MS Gothic", L"Yu Gothic UI" },
		{ L"SimSun", L"Microsoft YaHei UI" },
		{ L"MingLiU", L"Microsoft JhengHei UI" },
		{ L"Gulim", L"Malgun Gothic" },
		{ L"Nirmala UI", L"Mangal" },
	};
	if (want.empty() || FontInstalled(want.c_str()))
		return want;
	for (auto &f : fallbacks)
		if (want == f[0])
			return f[1];
	return L"Tahoma";
}

std::wstring FontFor(const std::wstring &want)
{
	return ResolveFace(want);
}

bool Rasterize(const std::string &utf8, int px, int max_w, int dx, int dy, bool rtl, int pitch,
               const std::wstring &font, S9xTr::TextMask &out)
{
	if (px <= 0 || max_w <= 0)
		return false;

	static std::wstring cached_want, cached_face;
	if (font != cached_want)
	{
		cached_want = font;
		cached_face = ResolveFace(font);
	}

	HDC dc = CreateCompatibleDC(NULL);
	if (!dc)
		return false;

	LOGFONTW lf = {};
	lf.lfHeight = -(px * dy);
	lf.lfWeight = FW_NORMAL;
	lf.lfCharSet = DEFAULT_CHARSET;
	lf.lfOutPrecision = OUT_DEFAULT_PRECIS;
	lf.lfQuality = NONANTIALIASED_QUALITY;
	wcsncpy(lf.lfFaceName, cached_face.c_str(), LF_FACESIZE - 1);
	HFONT hfont = CreateFontIndirectW(&lf);
	HGDIOBJ old_font = SelectObject(dc, hfont);
	TEXTMETRICW tm;
	GetTextMetricsW(dc, &tm);
	if (dx != dy)
	{
		// Hi-res columns: twice as many pixels across, same shape on screen.
		lf.lfWidth = tm.tmAveCharWidth * dx / dy;
		HFONT wide = CreateFontIndirectW(&lf);
		SelectObject(dc, wide);
		DeleteObject(hfont);
		hfont = wide;
		GetTextMetricsW(dc, &tm);
	}
	// The game's line spacing when known, never so tight the glyphs collide.
	const int line_h = pitch > 0 ? std::max<int>(pitch, tm.tmAscent + tm.tmDescent - tm.tmInternalLeading) : (int)tm.tmHeight;
	const UINT dir = rtl ? DT_RTLREADING : 0;

	auto width_of = [&](const std::wstring &s) -> int {
		if (s.empty())
			return 0;
		RECT r = { 0, 0, 0, 0 };
		DrawTextW(dc, s.c_str(), (int)s.size(), &r, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX | dir);
		return r.right - r.left;
	};
	auto trim_right = [](std::wstring s) {
		while (!s.empty() && s.back() == L' ')
			s.pop_back();
		return s;
	};

	std::wstring text = FromUtf8(utf8);
	std::vector<std::wstring> lines;
	size_t start = 0;
	while (start <= text.size())
	{
		size_t nl = text.find(L'\n', start);
		std::wstring para = text.substr(start, nl == std::wstring::npos ? std::wstring::npos : nl - start);
		std::wstring cur;
		for (const std::wstring &u : BreakUnits(para))
		{
			if (cur.empty() || width_of(trim_right(cur + u)) <= max_w)
				cur += u;
			else
			{
				lines.push_back(trim_right(cur));
				cur = u;
			}
			// A word wider than the box breaks between characters.
			while (cur.size() > 1 && width_of(trim_right(cur)) > max_w)
			{
				size_t cut = cur.size() - 1;
				while (cut > 1 && width_of(cur.substr(0, cut)) > max_w)
					cut--;
				lines.push_back(cur.substr(0, cut));
				cur = cur.substr(cut);
			}
		}
		if (!trim_right(cur).empty() || lines.empty())
			lines.push_back(trim_right(cur));
		if (nl == std::wstring::npos)
			break;
		start = nl + 1;
	}
	while (!lines.empty() && lines.back().empty())
		lines.pop_back();

	bool ok = !lines.empty();
	if (ok)
	{
		int w = 0;
		for (const std::wstring &l : lines)
			w = std::max(w, width_of(l));
		w = rtl ? max_w : std::min(std::max(w, 1), max_w);
		const int h = (int)lines.size() * line_h;

		BITMAPINFO bi = {};
		bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
		bi.bmiHeader.biWidth = w;
		bi.bmiHeader.biHeight = -h;
		bi.bmiHeader.biPlanes = 1;
		bi.bmiHeader.biBitCount = 32;
		bi.bmiHeader.biCompression = BI_RGB;
		void *bits = NULL;
		HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
		ok = bmp && bits;
		if (ok)
		{
			HGDIOBJ old_bmp = SelectObject(dc, bmp);
			memset(bits, 0, (size_t)w * h * 4);
			SetBkMode(dc, TRANSPARENT);
			SetTextColor(dc, RGB(255, 255, 255));
			for (size_t i = 0; i < lines.size(); i++)
			{
				RECT r = { 0, (LONG)(i * line_h), w, (LONG)((i + 1) * line_h) };
				DrawTextW(dc, lines[i].c_str(), (int)lines[i].size(), &r,
				          DT_SINGLELINE | DT_NOPREFIX | DT_NOCLIP | (rtl ? DT_RIGHT | DT_RTLREADING : DT_LEFT));
			}
			GdiFlush();
			out.w = w;
			out.h = h;
			out.line_h = line_h;
			out.lines = (int)lines.size();
			out.ink.assign((size_t)w * h, 0);
			const uint32 *p = (const uint32 *)bits;
			for (size_t i = 0; i < (size_t)w * h; i++)
				out.ink[i] = (p[i] & 0xFFFFFF) ? 1 : 0;
			SelectObject(dc, old_bmp);
		}
		if (bmp)
			DeleteObject(bmp);
	}

	SelectObject(dc, old_font);
	DeleteObject(hfont);
	DeleteDC(dc);
	return ok;
}

static void PngWrite(png_structp png, png_bytep data, png_size_t len)
{
	auto *buf = (std::vector<uint8> *)png_get_io_ptr(png);
	buf->insert(buf->end(), data, data + len);
}

static void PngFlush(png_structp) {}

std::string PngBase64(const std::vector<uint8> &rgb, int w, int h)
{
	std::vector<uint8> png_data;
	png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
	if (!png)
		return std::string();
	png_infop info = png_create_info_struct(png);
	if (!info || setjmp(png_jmpbuf(png)))
	{
		png_destroy_write_struct(&png, info ? &info : NULL);
		return std::string();
	}
	png_set_write_fn(png, &png_data, PngWrite, PngFlush);
	png_set_IHDR(png, info, w, h, 8, PNG_COLOR_TYPE_RGB, PNG_INTERLACE_NONE,
	             PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
	png_set_compression_level(png, 1);
	png_write_info(png, info);
	for (int y = 0; y < h; y++)
		png_write_row(png, (png_bytep)&rgb[(size_t)y * w * 3]);
	png_write_end(png, info);
	png_destroy_write_struct(&png, &info);

	static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	std::string out;
	out.reserve((png_data.size() + 2) / 3 * 4);
	size_t i = 0;
	for (; i + 2 < png_data.size(); i += 3)
	{
		const uint32 v = (png_data[i] << 16) | (png_data[i + 1] << 8) | png_data[i + 2];
		out += tbl[v >> 18];
		out += tbl[(v >> 12) & 63];
		out += tbl[(v >> 6) & 63];
		out += tbl[v & 63];
	}
	if (i < png_data.size())
	{
		uint32 v = png_data[i] << 16;
		if (i + 1 < png_data.size())
			v |= png_data[i + 1] << 8;
		out += tbl[v >> 18];
		out += tbl[(v >> 12) & 63];
		out += (i + 1 < png_data.size()) ? tbl[(v >> 6) & 63] : '=';
		out += '=';
	}
	return out;
}

// ---- Kana to kanji (Windows's Japanese IME, IFELanguage) ----

// msime.h only declares the interface's id; this is it.
static const IID kIID_IFELanguage = { 0x019f7152, 0xe6db, 0x11d0, { 0x83, 0xc3, 0x00, 0xc0, 0x4f, 0xdd, 0xb8, 0x2e } };

// The IME only works in a single-threaded apartment, and the worker's is Windows
// OCR's multithreaded one: it lives on a thread of its own, a line at a time.
namespace
{
struct ImeThread
{
	std::mutex lock;
	std::condition_variable cv;
	bool started = false, ready = false, busy = false, asked = false, answered = false;
	IFELanguage *fe = NULL;
	std::wstring in, out;

	void Run()
	{
		CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
		CLSID clsid;
		IFELanguage *f = NULL;
		if (SUCCEEDED(CLSIDFromProgID(L"MSIME.Japan", &clsid)) &&
		    SUCCEEDED(CoCreateInstance(clsid, NULL, CLSCTX_SERVER, kIID_IFELanguage, (void **)&f)) && f)
		{
			if (SUCCEEDED(f->Open()))
				fe = f;
			else
				f->Release();
		}
		{
			std::lock_guard<std::mutex> l(lock);
			ready = true;
		}
		cv.notify_all();
		while (fe)
		{
			std::unique_lock<std::mutex> l(lock);
			cv.wait(l, [this] { return asked; });
			const std::wstring line = in;
			l.unlock();
			std::wstring res = line;
			BSTR b = SysAllocStringLen(line.data(), (UINT)line.size()), r = NULL;
			if (b && SUCCEEDED(fe->GetConversion(b, 1, -1, &r)) && r && SysStringLen(r))
				res.assign(r, SysStringLen(r));
			SysFreeString(b);
			SysFreeString(r);
			l.lock();
			out = res;
			asked = false;
			answered = true;
			l.unlock();
			cv.notify_all();
		}
	}

	// false when Windows has no Japanese IME.
	bool Convert(const std::wstring &line, std::wstring &result)
	{
		std::unique_lock<std::mutex> l(lock);
		if (!started)
		{
			started = true;
			std::thread([this] { Run(); }).detach();
		}
		cv.wait(l, [this] { return ready; });
		if (!fe)
			return false;
		cv.wait(l, [this] { return !busy; });
		busy = true;
		in = line;
		answered = false;
		asked = true;
		cv.notify_all();
		cv.wait(l, [this] { return answered; });
		result = out;
		busy = false;
		cv.notify_all();
		return true;
	}
};

ImeThread &Ime()
{
	static ImeThread *ime = new ImeThread;   // never destroyed: its thread outlives static teardown
	return *ime;
}
}

std::string KanaToKanji(const std::string &utf8)
{
	const std::wstring w = FromUtf8(utf8);
	std::wstring out;
	for (size_t from = 0; from <= w.size();)
	{
		size_t nl = w.find(L'\n', from);
		if (nl == std::wstring::npos)
			nl = w.size();
		// The game's spaces between kana words go: the IME finds the words itself.
		std::wstring line;
		for (size_t i = from; i < nl; i++)
		{
			const wchar_t c = w[i];
			if ((c == L' ' || c == 0x3000) && !line.empty() && i + 1 < nl && IsCjk(line.back()) && IsCjk(w[i + 1]))
				continue;
			line += c;
		}
		if (!line.empty() && !Ime().Convert(line, line))
			return std::string();
		out += line;
		if (nl < w.size())
			out += L'\n';
		from = nl + 1;
	}
	return ToUtf8(out);
}

}
