/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "textscan.h"
#include "memmap.h"
#include "ppu.h"
#include "cpuexec.h"
#include "snapshot.h"
#include "movie.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <tuple>

namespace S9xTr
{
namespace
{
constexpr uint32 kWaitFrames = 20;   // a pause this long after a code: the game waits for the player
constexpr int kReaderFrames = 10;    // frames a routine must go on reading from where it left off
constexpr int kMinLetters = 16;      // letters understood before the rules count
constexpr size_t kMaxEvents = 4000, kMaxTileFrames = 2400;
constexpr size_t kMaxWatched = 32;     // routines watched at once
constexpr size_t kMaxPics = 65536, kMaxShownCells = 1200;
constexpr uint32 kNoPic = 0xFFFFFFFFu;
constexpr size_t kMaxSpots = 40;       // frozen copies Scan Game's play goes back to

void Hook(const uint8 *p, int bytes)
{
	TheScanner().OnRead(p, bytes);
}

void WriteHook(const uint8 *p, int bytes)
{
	TheScanner().OnWrite(p, bytes);
}

int BgBpp(int mode, int bg)
{
	static const int bpp[8][4] = { { 2, 2, 2, 2 }, { 4, 4, 2, 0 }, { 4, 4, 0, 0 }, { 8, 4, 0, 0 },
	                               { 8, 2, 0, 0 }, { 4, 2, 0, 0 }, { 4, 0, 0, 0 }, { 0, 0, 0, 0 } };
	return bpp[mode & 7][bg & 3];
}

// One 8x8 tile into ink at (ox, oy): 1bpp rows, or SNES planar 2/4/8 bpp.
void Tile(const uint8 *t, int bpp, std::vector<uint8> &ink, int w, int ox, int oy)
{
	for (int y = 0; y < 8; y++)
		for (int x = 0; x < 8; x++)
		{
			int on = 0;
			if (bpp == 1)
				on = (t[y] >> (7 - x)) & 1;
			else
				for (int p = 0; p < bpp / 2 && !on; p++)
					on = ((t[p * 16 + y * 2] | t[p * 16 + y * 2 + 1]) >> (7 - x)) & 1;
			ink[(size_t)(oy + y) * w + ox + x] = (uint8)on;
		}
}

// How a ROM font lays out one glyph's bytes.
enum { L_ROWS8, L_ROWS16, L_ROWS12, L_TILES1_Z, L_TILES1_N, L_SNES2_Z, L_SNES2_N, L_SNES4, L_COUNT };

bool DrawLayout(const uint8 *g, int size, int layout, std::vector<uint8> &ink, int &w, int &h)
{
	static const int z[4][2] = { { 0, 0 }, { 8, 0 }, { 0, 8 }, { 8, 8 } }, n[4][2] = { { 0, 0 }, { 0, 8 }, { 8, 0 }, { 8, 8 } };
	auto tiles = [&](int bpp, int count, const int (*at)[2]) {
		w = count == 4 ? 16 : 8;
		h = count == 1 ? 8 : 16;
		ink.assign((size_t)w * h, 0);
		for (int t = 0; t < count; t++)
			Tile(g + t * 8 * bpp, bpp, ink, w, count == 2 ? 0 : at[t][0], count == 2 ? t * 8 : at[t][1]);
		return true;
	};
	switch (layout)
	{
	case L_ROWS8:
	case L_ROWS16:
	case L_ROWS12:
	{
		w = layout == L_ROWS8 ? 8 : layout == L_ROWS16 ? 16 : 12;
		if ((size * 8) % w)
			return false;
		h = size * 8 / w;
		if (h < 8 || h > 32)
			return false;
		ink.assign((size_t)w * h, 0);
		for (int y = 0; y < h; y++)
			for (int x = 0; x < w; x++)
			{
				const int bit = y * w + x;
				ink[(size_t)y * w + x] = (g[bit / 8] >> (7 - bit % 8)) & 1;
			}
		return true;
	}
	case L_TILES1_Z:
	case L_TILES1_N:
		return size == 32 && tiles(1, 4, layout == L_TILES1_Z ? z : n);
	case L_SNES2_Z:
	case L_SNES2_N:
		if (size == 16 || size == 32)
			return layout == L_SNES2_Z && tiles(2, size / 16, z);
		return size == 64 && tiles(2, 4, layout == L_SNES2_Z ? z : n);
	case L_SNES4:
		return (size == 32 || size == 128) && tiles(4, size / 32, z);
	}
	return false;
}

// How much more often ink touches ink than chance: strokes (a glyph) well
// above 1, noise about 1. fill = the share of ink.
double Lift(const std::vector<uint8> &ink, int w, int h, double &fill)
{
	int on = 0, both = 0, pairs = 0;
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++)
		{
			const size_t i = (size_t)y * w + x;
			on += ink[i];
			if (x + 1 < w)
			{
				pairs++;
				both += ink[i] & ink[i + 1];
			}
			if (y + 1 < h)
			{
				pairs++;
				both += ink[i] & ink[i + w];
			}
		}
	fill = (double)on / ((double)w * h);
	if (!on || !pairs)
		return 0;
	return ((double)both / pairs) / (fill * fill);
}

}

// Strokes run on where the 8x8 tiles meet when they are put together right.
double GlyphScore(const std::vector<uint8> &ink, int w, int h)
{
	double fill;
	const double lift = Lift(ink, w, h, fill);
	int both = 0, pairs = 0;
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++)
		{
			const size_t i = (size_t)y * w + x;
			if (x % 8 == 7 && x + 1 < w)
			{
				pairs++;
				both += ink[i] & ink[i + 1];
			}
			if (y % 8 == 7 && y + 1 < h)
			{
				pairs++;
				both += ink[i] & ink[i + w];
			}
		}
	const double seam = pairs && fill > 0 ? ((double)both / pairs) / (fill * fill) : lift;
	return lift + seam;
}

namespace
{
bool LooksLikeGlyph(const std::vector<uint8> &ink, int w, int h)
{
	double fill;
	const double lift = Lift(ink, w, h, fill);
	return fill >= 0.02 && fill <= 0.6 && lift >= 1.5;
}

uint32 UnitAt(const uint8 *rom, size_t o, int w)
{
	return w == 2 ? (uint32)(rom[o] | rom[o + 1] << 8) : rom[o];
}
}

// ---- Rules ----

bool ScanRules::IsGlyph(uint32 code, size_t rom_size) const
{
	if (commands.count(code))
		return false;
	// Pictures: the letters seen, the rest of their range, a lead's glyphs.
	if (font == FONT_PICS)
		return pics.count(code) || seen.count(code) || (code > 0xFF && width == 1 && leads.count(code >> 8)) ||
		       (code <= 0xFF && !leads.count(code) && code >= glyph_lo && code <= glyph_hi) || (width == 2 && code >= glyph_lo && code <= glyph_hi);
	uint32 hi = width == 2 ? 0x10000 : 0x100;
	for (const auto &c : commands)
		if (c.first > glyph_hi)
			hi = std::min(hi, c.first);
	if (code >= hi)
		return false;
	if (font == FONT_ROM)
		return (uint64)font_base + (uint64)(code >> font_shift) * glyph_size + glyph_size <= rom_size;
	return code >= glyph_lo;
}

uint32 ScanRules::CodeAt(const uint8 *rom, size_t size, size_t at, size_t &len) const
{
	len = 0;
	if (at + width > size)
		return 0;
	const uint32 u = UnitAt(rom, at, width);
	len = width;
	if (width == 1 && leads.count(u) && at + 2 <= size)
	{
		len = 2;
		return u << 8 | rom[at + 1];
	}
	auto c = commands.find(u);
	if (c != commands.end())
		len += c->second.params;
	return u;
}

bool ScanRules::Draw(const uint8 *rom, size_t rom_size, uint32 code, std::vector<uint8> &ink, int &w, int &h) const
{
	if (font == FONT_PICS)
	{
		auto p = pics.find(code);
		if (p == pics.end())
			return false;
		ink = p->second.ink;
		w = p->second.w;
		h = p->second.h;
		return true;
	}
	if (font == FONT_ROM)
	{
		const uint64 at = (uint64)font_base + (uint64)(code >> font_shift) * glyph_size;
		return glyph_size > 0 && at + glyph_size <= rom_size && DrawLayout(rom + at, glyph_size, layout, ink, w, h);
	}
	if (font != FONT_VRAM || vram.size() != 0x10000 || cells.empty() || (bpp != 2 && bpp != 4 && bpp != 8))
		return false;
	int r0 = cells[0].row, r1 = r0, c0 = cells[0].col, c1 = c0;
	for (const ScanCell &c : cells)
	{
		r0 = std::min(r0, c.row);
		r1 = std::max(r1, c.row);
		c0 = std::min(c0, c.col);
		c1 = std::max(c1, c.col);
	}
	w = (c1 - c0 + 1) * 8;
	h = (r1 - r0 + 1) * 8;
	ink.assign((size_t)w * h, 0);
	const uint32 tile_bytes = 8 * bpp;
	for (const ScanCell &c : cells)
	{
		const uint32 tile = (code + tile_delta + c.dtile) & 0x3FF;
		const uint32 at = (char_base + tile * tile_bytes) & 0xFFFF;
		if (at + tile_bytes <= 0x10000)
			Tile(&vram[at], bpp, ink, w, (c.col - c0) * 8, (c.row - r0) * 8);
	}
	return true;
}

void ScanRules::CellWidths(std::vector<uint8> &out, uint32 values) const
{
	out.assign(values, 1);
	if (font != FONT_PICS)
		return;
	// The widths of each kind's letters (one byte: 0, else its lead).
	std::map<uint32, std::map<int, int>> kinds;
	auto kind = [&](uint32 c) { return width == 1 && c > 0xFF ? c >> 8 : 0; };
	for (const auto &p : pics)
		if (std::find(p.second.ink.begin(), p.second.ink.end(), 1) != p.second.ink.end())
			kinds[kind(p.first)][std::max(1, (p.second.w + 7) / 8)]++;
	for (const auto &k : kinds)
	{
		int most = 0, cw = 1;
		for (const auto &n : k.second)
			if (n.second > most)
			{
				most = n.second;
				cw = n.first;
			}
		const uint32 lo = k.first ? k.first << 8 : 0, hi = k.first ? lo + 0x100 : width == 2 ? 0x10000 : 0x100;
		for (uint32 u = lo; u < hi && u < values; u++)
			out[u] = (uint8)cw;
	}
	for (const auto &p : pics)
		if (p.first < values)
			out[p.first] = (uint8)std::max(1, (p.second.w + 7) / 8);
}

std::string ScanRules::Save() const
{
	std::ostringstream o;
	o << std::hex << "scan 1\n";
	o << "reader " << reader_pc << " " << width << "\n";
	o << "glyphs " << glyph_lo << " " << glyph_hi << "\n";
	o << "font " << font << " " << font_base << " " << font_shift << " " << glyph_size << " " << layout << " "
	  << (uint32)tile_delta << " " << bpp << " " << char_base << "\n";
	for (const ScanCell &c : cells)
		o << "cell " << (uint32)c.row << " " << (uint32)c.col << " " << (uint32)c.dtile << "\n";
	for (const auto &c : commands)
		o << "cmd " << c.first << " " << c.second.kind << " " << c.second.params << "\n";
	int n = 0;
	for (uint32 s : seen)
		o << (n++ % 32 ? " " : n > 1 ? "\nseen " : "seen ") << s;
	if (n)
		o << "\n";
	for (uint32 s : starts)
		o << "start " << s << "\n";
	for (uint32 l : leads)
		o << "lead " << l << "\n";
	if (record)
		o << "record " << record << "\n";
	if (wrap)
		o << "wrap " << wrap << "\n";
	n = 0;
	for (const auto &f : freq)
		o << (n++ % 16 ? " " : n > 1 ? "\nfreq " : "freq ") << f.first << " " << f.second;
	if (n)
		o << "\n";
	// A picture's rows, four pixels a digit.
	for (const auto &p : pics)
	{
		o << "pic " << p.first << " " << p.second.w << " " << p.second.h << " ";
		for (int y = 0; y < p.second.h; y++)
			for (int x = 0; x < p.second.w; x += 4)
			{
				int v = 0;
				for (int b = 0; b < 4; b++)
					v = v << 1 | (x + b < p.second.w && p.second.ink[(size_t)y * p.second.w + x + b]);
				o << "0123456789abcdef"[v];
			}
		o << "\n";
	}
	return o.str();
}

bool ScanRules::Load(const std::string &text)
{
	*this = ScanRules();
	std::istringstream in(text);
	std::string line;
	bool ok = false;
	while (std::getline(in, line))
	{
		std::istringstream l(line);
		l >> std::hex;
		std::string tag;
		l >> tag;
		if (tag == "scan")
			ok = true;
		else if (tag == "reader")
			l >> reader_pc >> width;
		else if (tag == "glyphs")
			l >> glyph_lo >> glyph_hi;
		else if (tag == "font")
		{
			uint32 delta = 0;
			l >> font >> font_base >> font_shift >> glyph_size >> layout >> delta >> bpp >> char_base;
			tile_delta = (int)delta;
		}
		else if (tag == "cell")
		{
			uint32 r, c, d;
			if (l >> r >> c >> d)
				cells.push_back({ (int)r, (int)c, (int)d });
		}
		else if (tag == "cmd")
		{
			uint32 code;
			ScanCommand c;
			if (l >> code >> c.kind >> c.params)
				commands[code] = c;
		}
		else if (tag == "seen")
			for (uint32 s; l >> s;)
				seen.insert(s);
		else if (tag == "start")
		{
			uint32 s;
			if (l >> s)
				starts.push_back(s);
		}
		else if (tag == "lead")
		{
			uint32 s;
			if (l >> s)
				leads.insert(s);
		}
		else if (tag == "record")
			l >> record;
		else if (tag == "wrap")
			l >> wrap;
		else if (tag == "freq")
			for (uint32 c, k; l >> c >> k;)
				freq[c] = k;
		else if (tag == "pic")
		{
			uint32 code;
			int pw, ph;
			std::string bits;
			if (!(l >> code >> pw >> ph >> bits) || pw <= 0 || ph <= 0 || pw > 64 || ph > 64 || bits.size() != (size_t)ph * ((pw + 3) / 4))
				continue;
			ScanPic p;
			p.w = pw;
			p.h = ph;
			p.ink.assign((size_t)pw * ph, 0);
			for (int y = 0, i = 0; y < ph; y++)
				for (int x = 0; x < pw; x += 4, i++)
				{
					const int v = isdigit((uint8)bits[i]) ? bits[i] - '0' : (tolower((uint8)bits[i]) - 'a' + 10) & 15;
					for (int b = 0; b < 4 && x + b < pw; b++)
						p.ink[(size_t)y * pw + x + b] = (uint8)(v >> (3 - b) & 1);
				}
			pics[code] = std::move(p);
		}
	}
	return ok && font != FONT_NONE && (width == 1 || width == 2);
}

// ---- The whole script ----

std::vector<ScanPage> ScanRom(const ScanRules &r, const uint8 *rom, size_t size)
{
	std::vector<ScanPage> pages;
	const int w = r.width;
	if (r.font == ScanRules::FONT_NONE || (w != 1 && w != 2) || size < 256)
		return pages;
	// Every code value once: 0 junk, 1 a glyph not known to be one, 2 a glyph the font
	// draws, 3 a command, 4 a glyph seen printed. Text uses the letters seen often.
	enum { JUNK, GLYPH, DRAWN, COMMAND, SEEN };
	const uint32 values = w == 2 || !r.leads.empty() ? 0x10000 : 0x100;
	uint32 hi = values;
	for (const auto &c : r.commands)
		if (c.first > r.glyph_hi)
			hi = std::min(hi, c.first);
	if (!r.leads.empty())
		hi = values;   // a lead's glyphs sit above every one-byte code
	std::vector<uint8> cls(values, 0);
	for (uint32 u = 0; u < values; u++)
	{
		if (r.commands.count(u))
			cls[u] = COMMAND;
		else if (u < hi && r.IsGlyph(u, size))
			cls[u] = r.seen.count(u) ? SEEN : r.font == ScanRules::FONT_PICS && r.pics.count(u) ? DRAWN : GLYPH;
	}
	// A ROM font: unseen glyphs inside the font's stretch of ROM count as known.
	if (r.font == ScanRules::FONT_ROM && !r.seen.empty() && r.glyph_size > 0 && (uint64)r.font_base + r.glyph_size <= size)
	{
		const uint32 kmax = (uint32)std::min<uint64>((hi - 1) >> r.font_shift, (size - r.font_base) / r.glyph_size - 1);
		std::vector<uint8> good(kmax + 1, 0);
		std::vector<uint8> ink;
		int gw, gh;
		for (uint32 k = 0; k <= kmax; k++)
			good[k] = r.Draw(rom, size, k << r.font_shift, ink, gw, gh) && LooksLikeGlyph(ink, gw, gh);
		auto dense = [&](int64 from, int64 to) {   // half the keys look like glyphs
			int n = 0, g = 0;
			for (int64 k = std::max<int64>(0, from); k <= std::min<int64>(kmax, to); k++, n++)
				g += good[(size_t)k];
			return n && g * 2 >= n;
		};
		int64 lo = *r.seen.begin() >> r.font_shift, top = *r.seen.rbegin() >> r.font_shift;
		while (lo > 0 && dense(lo - 64, lo - 1))
			lo -= 64;
		while (top < (int64)kmax && dense(top + 1, top + 64))
			top += 64;
		for (uint32 u = 0; u < values; u++)
			if (cls[u] == GLYPH)
			{
				const int64 k = u >> r.font_shift;
				if (k >= lo && k <= top && k <= (int64)kmax && good[(size_t)k])
					cls[u] = DRAWN;
			}
	}

	// Seen letters a random byte hits this often: text must show them well above that (a
	// font of many one-byte letters makes any data look like text otherwise).
	double need = 0.2;
	if (w == 1)
	{
		int plain = 0;
		for (uint32 u = 0; u < 0x100; u++)
			plain += cls[u] == SEEN;
		need = std::min(0.8, std::max(0.2, plain / 256.0 * 1.6));
	}
	// The code at q (a lead's glyph, a command with its params) and where the next one is.
	auto code_at = [&](size_t q, size_t &n) {
		const uint32 c = r.CodeAt(rom, size, q, n);
		if (n == 0)
			n = w;
		return c < values ? c : 0;
	};
	// Each letter's weight as text: how much likelier it is in the text seen read than in
	// the ROM at large (tables and code are other codes, or the same ones in other shares).
	std::vector<float> lr;
	if (!r.freq.empty())
	{
		std::vector<uint32> bg(values, 0);
		uint64 all = 0, text = 0;
		for (size_t q = 0; q + w <= size; all++)
		{
			size_t n;
			bg[code_at(q, n)]++;
			q += n;
		}
		// Letters never seen get the share the ones seen once had (few strings seen: most).
		uint64 once = 0, unseen = 0;
		for (const auto &f : r.freq)
		{
			text += f.second;
			once += f.second == 1;
		}
		for (uint32 u = 0; u < values; u++)
			unseen += cls[u] >= GLYPH && cls[u] != COMMAND && !r.freq.count(u);
		const double rare = std::min(0.9, std::max(0.02, (double)once / std::max<uint64>(text, 1)));
		lr.assign(values, 0.f);
		for (uint32 u = 0; u < values; u++)
		{
			const double pb = (bg[u] + 1.0) / (double)(all + values);
			auto f = r.freq.find(u);
			const double pt = f != r.freq.end() ? (double)f->second / text * (1 - rare) : rare / std::max<uint64>(unseen, 1);
			lr[u] = (float)(std::log(0.5 * pt + 0.5 * pb) - std::log(pb));
		}
	}
	std::vector<uint8> covered(size, 0);
	std::vector<std::pair<size_t, size_t>> regions;
	// Forward from a start: on while the last 32 codes are mostly known, some seen.
	auto forward = [&](size_t q) {
		size_t end = q;
		int ring[32] = {}, at = 0, known = 0, junk = 0, seen = 0, n = 0;
		while (q + w <= size)
		{
			size_t len;
			const uint8 c = cls[code_at(q, len)];
			const int k = c >= DRAWN, j = c == JUNK, s = c == SEEN;
			if (n >= 32)
			{
				known -= ring[at] & 1;
				junk -= (ring[at] >> 1) & 1;
				seen -= ring[at] >> 2;
			}
			ring[at] = k | j << 1 | s << 2;
			at = (at + 1) & 31;
			known += k;
			junk += j;
			seen += s;
			n++;
			if ((n >= 32 && (known < 16 || seen < 3)) || junk >= 4)
				break;
			q += len;
			if (k)
				end = std::min(q, size);
		}
		return end;
	};
	// Backward: the farthest earlier offset that decodes into this one, mostly known.
	auto back = [&](size_t s) {
		for (;;)
		{
			size_t best = s;
			for (size_t d = 1; d <= 256 && d <= s; d++)
			{
				size_t q = s - d;
				int n = 0, known = 0, seen = 0;
				bool bad = false;
				while (q < s)
				{
					size_t len;
					const uint8 c = cls[code_at(q, len)];
					if (c == JUNK || covered[q])
					{
						bad = true;
						break;
					}
					known += c >= DRAWN;
					seen += c == SEEN;
					n++;
					q += len;
				}
				if (!bad && q == s && known * 4 >= n * 3 && seen * 5 >= n)
					best = s - d;
			}
			if (best == s)
				return s;
			s = best;
		}
	};
	auto grow = [&](size_t o) {
		const size_t s = back(o), e = forward(o);
		if (e <= s)
			return;
		std::fill(covered.begin() + s, covered.begin() + e, (uint8)1);
		regions.push_back({ s, e });
	};
	for (uint32 s : r.starts)
		if (s + w <= size && !covered[s])
			grow(s);
	const int kWin = 48;
	for (size_t o = 0; o + (size_t)kWin * 3 < size; o++)
	{
		if (covered[o])
			continue;
		// A start: most codes known, a fifth of them letters seen printed, varied
		// (not a fill or a table), few commands.
		size_t q = o;
		int n = 0, known = 0, seen = 0, commands = 0;
		uint32 units[kWin];
		while (n < kWin && q + w <= size)
		{
			size_t len;
			const uint32 u = code_at(q, len);
			const uint8 c = cls[u];
			known += c >= DRAWN;
			seen += c == SEEN;
			commands += c == COMMAND;
			units[n++] = u;
			if (n - known > kWin / 4 + 1)
				break;
			q += len;
		}
		if (n < kWin || known * 4 < kWin * 3 || seen < need * kWin || commands * 3 > kWin)
			continue;
		std::sort(units, units + kWin);
		int run = 1, most = 1;   // no one code over a third of them
		for (int i = 1; i < kWin; i++)
		{
			run = units[i] == units[i - 1] ? run + 1 : 1;
			most = std::max(most, run);
		}
		if (std::unique(units, units + kWin) - units >= 12 && most * 3 <= kWin)
			grow(o);
	}

	std::sort(regions.begin(), regions.end());
	std::vector<std::pair<size_t, size_t>> merged;
	for (const auto &rg : regions)
		if (!merged.empty() && rg.first <= merged.back().second)
			merged.back().second = std::max(merged.back().second, rg.second);
		else
			merged.push_back(rg);
	// Lines full at wrap cells break by themselves; strings read whole end every record cells,
	// and where one was seen to start.
	std::vector<uint8> cw;
	if (r.wrap || r.record)
		r.CellWidths(cw, values);
	std::vector<uint8> blank(values, 0);
	for (const auto &p : r.pics)
		if (p.first < values && std::find(p.second.ink.begin(), p.second.ink.end(), 1) == p.second.ink.end())
			blank[p.first] = 1;
	bool ends = false;
	for (const auto &c : r.commands)
		ends |= c.second.kind == ScanCommand::PAGE;
	std::set<uint32> resync;
	if (r.record || !ends)
		resync.insert(r.starts.begin(), r.starts.end());
	// Strings with no end code: tables of pointers to the starts seen point to the rest. 16
	// bit (LoROM: 8000 | the offset in its 32K bank; HiROM: in its 64K), or 24 with the bank;
	// the one way the game's pointers go is the way that finds far more seen starts.
	if (!ends && r.starts.size() >= 2)
	{
		const std::set<uint32> known(r.starts.begin(), r.starts.end());
		std::vector<uint32> found[4];
		std::set<uint32> explained[4];
		for (int way = 0; way < 4; way++)
		{
			const int hirom = way >> 1;
			const size_t stride = 2 + (way & 1);
			const uint32 span = hirom ? 0x10000 : 0x8000;
			auto bank_ok = [&](uint8 b, uint32 o) { return stride == 2 || (hirom ? (b & 0x3F) == (o >> 16 & 0x3F) : (b & 0x7F) == (o >> 15 & 0x7F)); };
			std::unordered_map<uint32, std::vector<uint32>> want;
			std::vector<uint8> wanted(0x10000, 0);
			for (uint32 s : known)
			{
				const uint32 v = hirom ? s & 0xFFFF : 0x8000 | (s & 0x7FFF);
				want[v].push_back(s);
				wanted[v] = 1;
			}
			size_t done = 0;   // a table is looked at once
			for (size_t p = 0; p + stride <= size; p++)
			{
				const uint32 v = rom[p] | rom[p + 1] << 8;
				if (p < done || !wanted[v])
					continue;
				for (uint32 s : want[v])
				{
					if (!bank_ok(rom[p + 2 < size ? p + 2 : p], s))
						continue;
					const uint32 base = s & ~(span - 1);
					// An entry: a pointer into the bank (-1 not one), and whether it's at text.
					auto target = [&](size_t q, bool &text) -> int64 {
						const uint32 e = rom[q] | rom[q + 1] << 8;
						if ((!hirom && e < 0x8000) || (stride == 3 && !bank_ok(rom[q + 2], s)))
							return -1;
						const uint32 o = base + (hirom ? e : e & 0x7FFF);
						text = o < size && covered[o];
						return o < size ? (int64)o : -1;
					};
					size_t a = p, b = p;
					bool text;
					for (int miss = 0; a >= stride && miss < 4 && target(a - stride, text) >= 0; a -= stride)
						miss = text ? 0 : miss + 1;
					for (int miss = 0; b + 2 * stride <= size && miss < 4 && target(b + stride, text) >= 0; b += stride)
						miss = text ? 0 : miss + 1;
					std::vector<uint32> all;
					std::set<uint32> hits;
					for (size_t q = a; q <= b; q += stride)
					{
						const int64 o = target(q, text);
						if (o >= 0 && text)
						{
							all.push_back((uint32)o);
							if (known.count((uint32)o))
								hits.insert((uint32)o);
						}
					}
					if (hits.size() >= 2 && all.size() >= 4)
					{
						found[way].insert(found[way].end(), all.begin(), all.end());
						explained[way].insert(hits.begin(), hits.end());
						done = b + stride;
						break;
					}
				}
			}
		}
		int best = 0;
		size_t second = 0;
		for (int way = 1; way < 4; way++)
			if (explained[way].size() > explained[best].size())
				best = way;
		for (int way = 0; way < 4; way++)
			if (way != best)
				second = std::max(second, explained[way].size());
		if (explained[best].size() >= 2 && explained[best].size() >= second * 2)
			resync.insert(found[best].begin(), found[best].end());
	}
	for (const auto &rg : merged)
	{
		ScanPage page;
		page.start = (uint32)rg.first;
		int line_cells = 0, page_cells = 0;
		auto flush = [&](size_t end) {
			page.end = (uint32)end;
			int letters = 0, seen = 0, top = 0;
			double weight = 0;
			std::map<uint32, int> uses;
			for (uint32 c : page.codes)
				if (c != kScanLine && c != kScanValue && !blank[c])   // padding says nothing
				{
					letters++;
					seen += cls[c] == SEEN;
					top = std::max(top, ++uses[c]);
					if (!lr.empty())
						weight += lr[c];
				}
			// Varied, as words are (a table of counts repeats a few values), and letters in the
			// shares the text seen read has them.
			const bool varied = letters < 8 || ((int)uses.size() * 4 >= std::min(letters, 32) && top * 100 <= letters * 35);
			const bool likely = lr.empty() || (weight >= 0.25 * letters && weight >= 4.0);
			if (letters >= 2 && seen >= need * 0.75 * letters && varied && likely && pages.size() < 50000)
				pages.push_back(std::move(page));
			page = ScanPage();
			page.start = (uint32)end;
			line_cells = page_cells = 0;
		};
		size_t q = rg.first;
		while (q + w <= rg.second)
		{
			if (q > page.start && ((r.record && page_cells >= (int)r.record) || resync.count((uint32)q)))
				flush(q);
			size_t len;
			const uint32 u = code_at(q, len);
			const uint8 c = cls[u];
			if (c == COMMAND)
			{
				const size_t at = q;
				q += len;
				const int kind = r.commands.find(u)->second.kind;
				if (kind == ScanCommand::PAGE)
					flush(q);
				else
				{
					page.codes.push_back(kind == ScanCommand::VALUE ? kScanValue : kScanLine);
					page.last = (uint32)at;
					if (kind == ScanCommand::LINE)
						line_cells = 0;
				}
			}
			else if (c == JUNK)
			{
				q += len;
				flush(q);
			}
			else
			{
				if (!cw.empty())
				{
					if (r.wrap && line_cells && line_cells + cw[u] > r.wrap)
					{
						page.codes.push_back(kScanLine);
						line_cells = 0;
					}
					line_cells += cw[u];
					page_cells += cw[u];
				}
				page.codes.push_back(u);
				page.last = (uint32)q;
				q += len;
			}
			if (page.codes.size() >= 1024)
				flush(q);
		}
		flush(std::min(q, rg.second));
	}
	return pages;
}

// ---- Learning, and following the reader during play ----

Scanner &TheScanner()
{
	static Scanner s;
	return s;
}

void Scanner::Learn(bool on)
{
	request_ = on ? 1 : 2;
}

void Scanner::Track(const ScanRules *r)
{
	std::lock_guard<std::mutex> l(lock_);
	track_pending_ = true;
	track_next_ = r ? *r : ScanRules();
	if (!r)
		track_next_.font = ScanRules::FONT_NONE;
}

void Scanner::Stop()
{
	S9xTextScanHook = NULL;   // at once: no frame may come to take it off (translation off)
	S9xTextScanWriteHook = NULL;
	{
		std::lock_guard<std::mutex> l(lock_);
		track_pending_ = false;   // a Track() after this still counts
	}
	request_ = 3;
	phase_ = IDLE;
	tracking_ = false;
}

void Scanner::Reset()
{
	pcs_.clear();
	tried_.clear();
	rested_.clear();
	winner_ = 0;
	cands_.clear();
	tiles_.clear();
	vram_prev_.clear();
	pics_.assign(1, std::vector<uint8>(64, 0));   // 0: blank
	pic_ids_.clear();
	for (int bg = 0; bg < 4; bg++)
	{
		cell_pic_[bg].clear();
		cell_entry_[bg].clear();
		slot_[bg].clear();
	}
	shown_.clear();
	letters_ = 0;
	std::lock_guard<std::mutex> l(lock_);
	rules_ready_ = false;
}

void Scanner::InstallHook()
{
	const int ph = phase_.load();
	S9xTextScanHook = (ph == FINDING || ph == CHECKING || tracking_.load()) ? Hook : NULL;
	S9xTextScanWriteHook = ph == CHECKING ? WriteHook : NULL;   // only while routines are watched
}

bool Scanner::TakeRules(ScanRules &out, std::vector<uint8> &rom)
{
	std::lock_guard<std::mutex> l(lock_);
	if (!rules_ready_)
		return false;
	rules_ready_ = false;
	out = std::move(rules_);
	rom.assign(Memory.ROM, Memory.ROM + Memory.CalculatedSize);
	phase_ = IDLE;
	return true;
}

void Scanner::DiffTiles(std::vector<NewTile> &out, int only_bg)
{
	if (vram_prev_.size() != 0x10000)
	{
		vram_prev_.assign(Memory.VRAM, Memory.VRAM + 0x10000);
		return;
	}
	const int mode = PPU.BGMode & 7;
	for (int bg = 0; bg < 4; bg++)
	{
		if ((only_bg >= 0 && bg != only_bg) || !BgBpp(mode, bg))
			continue;
		const uint32 base = (uint32)PPU.BG[bg].SCBase << 1;
		const int screens = PPU.BG[bg].SCSize == 0 ? 1 : PPU.BG[bg].SCSize == 3 ? 4 : 2;
		for (int i = 0; i < screens * 1024; i++)
		{
			const uint32 a = (base + i * 2) & 0xFFFE;
			const uint16 now = Memory.VRAM[a] | Memory.VRAM[a + 1] << 8, was = vram_prev_[a] | vram_prev_[a + 1] << 8;
			if ((now & 0x3FF) != (was & 0x3FF))
				out.push_back({ (uint8)bg, (uint16)i, (uint16)(now & 0x3FF) });
		}
	}
	memcpy(vram_prev_.data(), Memory.VRAM, 0x10000);
}

void Scanner::FinishRun(Cand &c)
{
	if (c.run.len >= 8 && !c.events.empty() && c.events.back().runs.size() < 8)
		c.events.back().runs.push_back({ c.run.start, c.run.len });
	c.run.len = 0;
}

void Scanner::OnRead(const uint8 *p, int bytes)
{
	if (CPU.InDMAorHDMA || p < Memory.ROM || p >= Memory.ROM + Memory.CalculatedSize)
		return;
	const uint32 off = (uint32)(p - Memory.ROM), pc = Registers.PBPC;
	const int ph = phase_.load(std::memory_order_relaxed);
	if (ph == FINDING || ph == CHECKING)
	{
		PcStat &s = pcs_[pc];
		// Reading on where it left off (as it prints), or a run in one frame (a string at
		// once); a two-byte read at every byte (looking ahead) is in sequence too.
		const bool on = s.reads && off > s.last && off <= s.next + 8;
		if (on && s.frame != frame_)
			s.cont++;
		if (on && s.frame == frame_ && off <= s.next + 4)
		{
			if (++s.run == 8)
				s.bursts++;
		}
		else
			s.run = 0;
		s.last = off;
		s.next = off + bytes;
		s.frame = frame_;
		s.reads++;
		s.words += bytes == 2;
		for (Cand &c : cands_)
		{
			if (pc == c.pc)
			{
				if (!c.events.empty() && c.events.back().off == off)
					continue;   // the same code again (waiting, looking ahead)
				FinishRun(c);
				// Read before (a redraw), or read enough: nothing new, nor the font reads after it.
				c.skipping = c.events.size() >= kMaxEvents || !c.offs.insert(off).second;
				if (c.skipping)
					continue;
				Event e;
				e.frame = frame_;
				e.off = off;
				e.val = off + 1 < Memory.CalculatedSize ? (uint32)(Memory.ROM[off] | Memory.ROM[off + 1] << 8) : p[0];
				c.events.push_back(std::move(e));
				c.last_event = frame_;
				fresh_++;
			}
			else if (!c.events.empty() && !c.skipping)
			{
				if (c.run.len && pc == c.run.pc && off == c.run.start + c.run.len)
					c.run.len += bytes;
				else
				{
					FinishRun(c);
					c.run.pc = pc;
					c.run.start = off;
					c.run.len = bytes;
				}
			}
		}
		return;
	}
	if (!tracking_.load(std::memory_order_relaxed))
		return;
	if (pc == trk_.reader_pc)
	{
		if (off == last_off_)
			return;
		last_off_ = off;
		auto finish_capture = [&] {
			if (trk_.font == ScanRules::FONT_ROM && cap_run_.len >= (uint32)trk_.glyph_size && cap_run_.start >= trk_.font_base &&
			    (cap_run_.start - trk_.font_base) % trk_.glyph_size == 0)
				for (uint32 k = 0; k < cap_run_.len / trk_.glyph_size; k++)
					cap_keys_.push_back((cap_run_.start - trk_.font_base) / trk_.glyph_size + k);
			cap_run_.len = 0;
		};
		if (capturing_)
		{
			finish_capture();
			values_.push_back(cap_keys_);
			capturing_ = false;
		}
		if (page_ended_)
		{
			values_.clear();
			page_ended_ = false;
		}
		const uint32 val = trk_.width == 2 && off + 1 < Memory.CalculatedSize ? (uint32)(p[0] | p[1] << 8) : p[0];
		auto it = trk_.commands.find(val);
		if (it != trk_.commands.end())
		{
			if (it->second.kind == ScanCommand::PAGE)
				page_ended_ = true;
			else if (it->second.kind == ScanCommand::VALUE)
			{
				capturing_ = true;
				cap_keys_.clear();
				cap_run_.len = 0;
				if (trk_.font == ScanRules::FONT_VRAM)
					vram_prev_.assign(Memory.VRAM, Memory.VRAM + 0x10000);
			}
		}
		position_ = off;
		moved_frame_ = frame_;
	}
	else if (capturing_ && trk_.font == ScanRules::FONT_ROM)
	{
		if (cap_run_.len && pc == cap_run_.pc && off == cap_run_.start + cap_run_.len)
			cap_run_.len += bytes;
		else
		{
			if (cap_run_.len >= (uint32)trk_.glyph_size && cap_run_.start >= trk_.font_base &&
			    (cap_run_.start - trk_.font_base) % trk_.glyph_size == 0)
				for (uint32 k = 0; k < cap_run_.len / trk_.glyph_size; k++)
					cap_keys_.push_back((cap_run_.start - trk_.font_base) / trk_.glyph_size + k);
			cap_run_.pc = pc;
			cap_run_.start = off;
			cap_run_.len = bytes;
		}
	}
}

// A watched routine's code read this frame: what WRAM is written next goes with it (its
// glyph's tilemap entries), up to 8 writes; not the stack nor the direct page.
void Scanner::OnWrite(const uint8 *p, int bytes)
{
	if (CPU.InDMAorHDMA || p < Memory.RAM || p + bytes > Memory.RAM + 0x20000)
		return;
	const uint32 off = (uint32)(p - Memory.RAM);
	if (off < 0x2000)
	{
		const uint32 s = Registers.S.W, d = Registers.D.W;
		if ((off + 64 >= s && off <= s + 16) || (off >= d && off < d + 0x100))
			return;
	}
	for (Cand &c : cands_)
	{
		if (c.events.empty() || c.skipping)
			continue;
		Event &e = c.events.back();
		if (e.frame == frame_ && e.writes.size() < 8)
			e.writes.push_back({ off, (uint16)(bytes == 2 ? p[0] | p[1] << 8 : p[0]), (uint8)bytes });
	}
}

void Scanner::EndFrame()
{
	frame_++;
	const int req = request_.exchange(0);
	if (req == 1)
	{
		Reset();
		tracking_ = false;
		phase_ = FINDING;
		phase_frame_ = frame_;
	}
	else if (req == 2 || req == 3)
	{
		Reset();
		if (phase_ != LEARNED || req == 3)
			phase_ = IDLE;
		if (req == 3)
			tracking_ = false;
	}
	{
		std::lock_guard<std::mutex> l(lock_);
		if (track_pending_)
		{
			track_pending_ = false;
			trk_ = std::move(track_next_);
			track_next_ = ScanRules();
			tracking_ = trk_.font != ScanRules::FONT_NONE && phase_ != FINDING && phase_ != CHECKING;
			position_ = -1;
			last_off_ = 0xFFFFFFFFu;
			values_.clear();
			capturing_ = page_ended_ = false;
		}
	}

	const int ph = phase_.load();
	if (ph == FINDING || ph == CHECKING)
	{
		// Every routine reading in sequence is watched at once; what came up on screen is
		// kept beside what they read.
		for (Cand &c : cands_)
			FinishRun(c);
		ShowCells();
		FrameTiles ft;
		ft.frame = frame_;
		DiffTiles(ft.tiles, -1);
		if (!ft.tiles.empty() && ft.tiles.size() <= 64)   // more: a new screen, not letters
			tiles_.push_back(std::move(ft));
		if (tiles_.size() > kMaxTileFrames)
			tiles_.erase(tiles_.begin(), tiles_.begin() + tiles_.size() / 2);
		if ((frame_ - phase_frame_) % 15 == 0)
			Watch();
		if ((frame_ - phase_frame_) % 30 == 0)
			Judge();
		if (phase_ == FINDING || phase_ == CHECKING)
			phase_ = cands_.empty() ? FINDING : CHECKING;
	}
	else if (tracking_ && capturing_ && trk_.font == ScanRules::FONT_VRAM && !trk_.cells.empty())
	{
		std::vector<NewTile> nt;
		DiffTiles(nt, -1);
		std::sort(nt.begin(), nt.end(), [](const NewTile &a, const NewTile &b) { return a.cell < b.cell; });
		for (const NewTile &t : nt)
		{
			const uint32 code = (uint32)(t.tile - trk_.tile_delta - trk_.cells[0].dtile) & 0x3FF;
			if (trk_.seen.count(code))
				cap_keys_.push_back(code);
		}
	}
	InstallHook();
}

bool Scanner::Analyze(Cand &c, ScanRules &out, int &letters)
{
	letters = 0;
	if (c.events.size() < 8)
		return false;
	const int w = c.width;
	std::vector<Event> evw = c.events;   // the codes at the routine's width
	for (Event &e : evw)
		e.val &= w == 2 ? 0xFFFF : 0xFF;
	const std::vector<Event> &ev = evw;
	const uint8 *rom = Memory.ROM;
	const size_t rom_size = Memory.CalculatedSize;

	// A ROM font: after each letter's code another routine reads its glyph at
	// base + (code >> shift) * size. The run lengths say the size.
	std::map<uint32, int> lens;
	for (const Event &e : ev)
		for (const auto &rn : e.runs)
			if (rn.second <= 512)
				lens[rn.second]++;
	std::vector<std::pair<int, uint32>> by_count;
	for (const auto &l : lens)
		by_count.push_back({ l.second, l.first });
	std::sort(by_count.rbegin(), by_count.rend());
	uint32 size = 0, base = 0;
	int shift = 0, rom_votes = 0;
	for (size_t i = 0; i < by_count.size() && i < 4; i++)
	{
		const uint32 S = by_count[i].second;
		for (int s = 0; s <= 2; s++)
		{
			std::map<int64, int> votes;
			for (const Event &e : ev)
				for (const auto &rn : e.runs)
					if (rn.second % S == 0)
						votes[(int64)rn.first - (int64)(e.val >> s) * S]++;
			for (const auto &v : votes)
				if (v.first >= 0 && v.second > rom_votes)
				{
					rom_votes = v.second;
					base = (uint32)v.first;
					shift = s;
					size = S;
				}
		}
	}
	std::vector<bool> rom_ok(ev.size(), false);
	int rom_hits = 0;
	if (size)
		for (size_t i = 0; i < ev.size(); i++)
		{
			const uint64 want = (uint64)base + (uint64)(ev[i].val >> shift) * size;
			for (const auto &rn : ev[i].runs)
				if (want >= rn.first && want + size <= (uint64)rn.first + rn.second && (want - rn.first) % size == 0)
				{
					rom_ok[i] = true;
					rom_hits++;
					break;
				}
		}

	// A font already in VRAM: the code (plus a delta) is the tile put in a map.
	auto first_event = [&](uint32 frame) {
		return std::lower_bound(ev.begin(), ev.end(), frame, [](const Event &e, uint32 f) { return e.frame < f; });
	};
	std::map<int, int> dvotes;
	for (const FrameTiles &ft : tiles_)
	{
		std::set<int> ds;
		for (auto it = first_event(ft.frame >= 2 ? ft.frame - 2 : 0); it != ev.end() && it->frame <= ft.frame; ++it)
			for (const NewTile &t : ft.tiles)
				ds.insert((int)((t.tile - it->val) & 0x3FF));
		for (int d : ds)
			dvotes[d]++;
	}
	int delta = 0, most = 0;
	for (const auto &d : dvotes)
		if (d.second > most)
		{
			most = d.second;
			delta = d.first;
		}
	std::unordered_map<uint32, const FrameTiles *> by_frame;
	for (const FrameTiles &ft : tiles_)
		by_frame[ft.frame] = &ft;
	std::vector<bool> vram_ok(ev.size(), false);
	std::vector<std::pair<uint32, NewTile>> vram_at(ev.size());   // the tile each letter drew, and its frame
	int vram_hits = 0;
	std::map<int, int> bg_votes;
	if (most)
		for (size_t i = 0; i < ev.size(); i++)
			for (uint32 f = ev[i].frame; f <= ev[i].frame + 2 && !vram_ok[i]; f++)
			{
				auto it = by_frame.find(f);
				if (it == by_frame.end())
					continue;
				for (const NewTile &t : it->second->tiles)
					if (t.tile == ((ev[i].val + delta) & 0x3FF))
					{
						vram_ok[i] = true;
						vram_at[i] = { f, t };
						vram_hits++;
						bg_votes[t.bg]++;
						break;
					}
			}

	const bool use_rom = rom_hits >= vram_hits;
	const int hits = std::max(rom_hits, vram_hits);
	letters = hits;
	if (hits < 4)
		return false;
	const std::vector<bool> &ok = use_rom ? rom_ok : vram_ok;

	// Codes that draw their own glyph are letters; the rest are commands.
	std::map<uint32, std::pair<int, int>> per;
	for (size_t i = 0; i < ev.size(); i++)
	{
		per[ev[i].val].first++;
		per[ev[i].val].second += ok[i];
	}
	// A ROM glyph read at exactly base + code * size is proof enough (the game may
	// keep a recent glyph instead of reading it again); a tile number could be chance.
	std::set<uint32> glyphs;
	uint32 top_key = 0;
	for (const auto &p : per)
		if (p.second.second && (use_rom || p.second.second * 3 >= p.second.first))
		{
			glyphs.insert(p.first);
			top_key = std::max(top_key, p.first >> shift);
		}
	// A ROM font's layout: the one whose pictures hang together best.
	int layout = -1;
	if (use_rom)
	{
		double best = -1;
		for (int l = 0; l < L_COUNT; l++)
		{
			double sum = 0;
			int n = 0;
			bool fits = true;
			for (uint32 code : glyphs)
			{
				const uint64 at = (uint64)base + (uint64)(code >> shift) * size;
				std::vector<uint8> ink;
				int gw, gh;
				if (at + size > rom_size || !DrawLayout(rom + at, (int)size, l, ink, gw, gh) || gh > gw * 2 || gw > gh * 2)
				{
					fits = false;   // no such shape: text is never that thin
					break;
				}
				sum += GlyphScore(ink, gw, gh);
				if (++n >= 64)
					break;
			}
			if (fits && n && sum / n > best)
			{
				best = sum / n;
				layout = l;
			}
		}
		if (layout < 0)
			return false;
		// A letter the game never read again while watched (it keeps recent glyphs)
		// looks like a command: a code among the letters, taking no bytes after it and
		// never waited on, whose glyph is a real picture, is a letter.
		const uint32 lo = *glyphs.begin(), hi = *glyphs.rbegin();
		for (const auto &p : per)
		{
			if (glyphs.count(p.first) || p.first <= lo || p.first >= hi)
				continue;
			bool plain = true;
			for (size_t i = 0; i + 1 < ev.size() && plain; i++)
				if (ev[i].val == p.first)
					plain = ev[i + 1].off == ev[i].off + w && ev[i + 1].frame - ev[i].frame < kWaitFrames;
			const uint64 at = (uint64)base + (uint64)(p.first >> shift) * size;
			std::vector<uint8> ink;
			int gw, gh;
			if (plain && at + size <= rom_size && DrawLayout(rom + at, (int)size, layout, ink, gw, gh) && LooksLikeGlyph(ink, gw, gh))
				glyphs.insert(p.first);
		}
	}
	struct Tally
	{
		int n = 0, waits = 0, inserts = 0;
		std::map<int, int> params;
	};
	std::map<uint32, Tally> cmds;
	// Letters on screen this code's own glyph doesn't explain (VRAM fonts).
	auto unexplained = [&](uint32 f) {
		auto it = by_frame.find(f);
		if (it == by_frame.end())
			return false;
		for (const NewTile &t : it->second->tiles)
		{
			bool mine = false;
			for (auto e = first_event(f >= 2 ? f - 2 : 0); e != ev.end() && e->frame <= f && !mine; ++e)
				mine = glyphs.count(e->val) && t.tile == ((e->val + delta) & 0x3FF);
			if (!mine)
				return true;
		}
		return false;
	};
	for (size_t i = 0; i + 1 < ev.size(); i++)
	{
		const Event &e = ev[i], &n = ev[i + 1];
		if (glyphs.count(e.val))
			continue;
		Tally &t = cmds[e.val];
		t.n++;
		const int64 p = (int64)n.off - (int64)e.off - w;
		if (p >= 0 && p <= 16)
			t.params[(int)p]++;
		if (n.frame - e.frame >= kWaitFrames)
			t.waits++;
		bool insert = false;
		if (use_rom)
		{
			// Glyphs of the font read with no code of theirs (a name, a number).
			for (const auto &rn : e.runs)
				insert |= rn.second % size == 0 && rn.first >= base && (rn.first - base) % size == 0 &&
				          (rn.first - base) / size <= (uint64)top_key * 2 + 64;
		}
		else
			for (uint32 f = e.frame; f < n.frame && f < e.frame + 60 && !insert; f++)
				insert = unexplained(f);
		t.inserts += insert;
	}
	bool paged = false;
	for (const auto &t : cmds)
		paged |= t.second.waits * 2 >= t.second.n;
	// Text, as the pictures' way asks too: letters enough (codes drawn, not reads: one code read
	// over and over is no text), and no more commands than letters.
	if (hits < kMinLetters || !paged || glyphs.size() < (size_t)kMinLetters || cmds.size() > std::max<size_t>(32, glyphs.size()))
		return false;

	out = ScanRules();
	out.reader_pc = c.pc;
	out.width = w;
	for (const auto &t : cmds)
	{
		ScanCommand sc;
		int most_p = 0;
		for (const auto &p : t.second.params)
			if (p.second > most_p)
			{
				most_p = p.second;
				sc.params = p.first;
			}
		sc.kind = t.second.waits * 2 >= t.second.n ? ScanCommand::PAGE
		        : t.second.inserts * 2 >= t.second.n ? ScanCommand::VALUE : ScanCommand::LINE;
		out.commands[t.first] = sc;
	}
	out.seen = glyphs;
	out.glyph_lo = *glyphs.begin();
	out.glyph_hi = *glyphs.rbegin();
	for (size_t i = 0; i < ev.size(); i++)
		if (i == 0 || (out.commands.count(ev[i - 1].val) && out.commands[ev[i - 1].val].kind == ScanCommand::PAGE))
			out.starts.push_back(ev[i].off);

	if (use_rom)
	{
		out.font = ScanRules::FONT_ROM;
		out.font_base = base;
		out.font_shift = shift;
		out.glyph_size = (int)size;
		out.layout = layout;
	}
	else
	{
		out.font = ScanRules::FONT_VRAM;
		out.tile_delta = delta;
		int bg = 0, votes = 0;
		for (const auto &b : bg_votes)
			if (b.second > votes)
			{
				votes = b.second;
				bg = b.first;
			}
		out.bpp = BgBpp(PPU.BGMode, bg);
		if (!out.bpp)
			return false;
		out.char_base = (uint32)PPU.BG[bg].NameBase << 1;
		// Other tiles a glyph brings with it (8x16, 16x16): right, below, below-right.
		std::map<std::tuple<int, int, int>, int> shape;
		int drawn = 0;
		for (size_t i = 0; i < ev.size(); i++)
		{
			if (!vram_ok[i])
				continue;
			drawn++;
			const NewTile &t0 = vram_at[i].second;
			const auto it = by_frame.find(vram_at[i].first);
			if (it == by_frame.end())
				continue;
			const int r0 = (t0.cell % 1024) / 32, c0 = t0.cell % 32;
			for (const NewTile &t : it->second->tiles)
			{
				if (t.bg != t0.bg || t.cell / 1024 != t0.cell / 1024)
					continue;
				const int dr = (t.cell % 1024) / 32 - r0, dc = t.cell % 32 - c0;
				if ((dr == 0 && dc == 1) || (dr == 1 && dc == 0) || (dr == 1 && dc == 1))
					shape[std::make_tuple(dr, dc, (int)t.tile - (int)t0.tile)]++;
			}
		}
		out.cells.push_back({ 0, 0, 0 });
		for (const auto &s : shape)
			if (s.second * 10 >= drawn * 6)
				out.cells.push_back({ std::get<0>(s.first), std::get<1>(s.first), std::get<2>(s.first) });
		out.vram.assign(Memory.VRAM, Memory.VRAM + 0x10000);
	}
	return true;
}
// Routines reading on where they left off (as they print), or a string's worth in one
// frame (a menu, a name, drawn at once), are watched, all together; never one let go.
void Scanner::Watch()
{
	if (winner_)
		return;
	auto score_of = [](const PcStat &s) { return (s.cont >= kReaderFrames ? s.cont : 0) + (s.bursts >= 2 ? s.bursts * 4 : 0); };
	std::vector<std::pair<int, uint32>> order;
	for (const auto &p : pcs_)
	{
		const int score = score_of(p.second);
		auto r = rested_.find(p.first);
		if (score && !tried_.count(p.first) && (r == rested_.end() || score > r->second + 4) &&
		    std::none_of(cands_.begin(), cands_.end(), [&](const Cand &c) { return c.pc == p.first; }))
			order.push_back({ score, p.first });
	}
	std::sort(order.rbegin(), order.rend());
	for (const auto &o : order)
	{
		// No room: the one quiet longest (no letters yet) makes way, back when it reads on.
		if (cands_.size() >= kMaxWatched)
		{
			size_t quiet = cands_.size();
			for (size_t i = 0; i < cands_.size(); i++)
				if (cands_[i].letters < 2 && frame_ - cands_[i].since >= 300 &&
				    (quiet == cands_.size() || cands_[i].last_event < cands_[quiet].last_event))
					quiet = i;
			if (quiet == cands_.size())
				break;
			rested_[cands_[quiet].pc] = score_of(pcs_[cands_[quiet].pc]);
			cands_.erase(cands_.begin() + quiet);
		}
		Cand c;
		c.pc = o.second;
		c.since = c.last_event = frame_;
		cands_.push_back(std::move(c));
	}
}

// Each watched routine's codes against the screen: the font found (by the ROM reads
// after each code, or by the pictures that come up with it) makes it the text's. One
// that read plenty and never a letter is let go for good.
void Scanner::Judge()
{
	int best = 0;
	for (size_t i = 0; i < cands_.size();)
	{
		Cand &c = cands_[i];
		if (c.events.size() < c.checked + 16 && c.events.size() < kMaxEvents)
		{
			best = std::max(best, c.letters);
			i++;
			continue;
		}
		c.checked = (uint32)c.events.size();
		// Its width: codes a byte apart while it reads in sequence.
		int one = 0, two = 0;
		for (size_t k = 1; k < c.events.size(); k++)
		{
			const Event &a = c.events[k - 1], &b = c.events[k];
			if (b.frame - a.frame <= 3 && b.off > a.off)
			{
				one += b.off - a.off == 1;
				two += b.off - a.off == 2;
			}
		}
		const PcStat &s = pcs_[c.pc];
		c.width = one + two >= 4 ? (one * 4 >= two ? 1 : 2) : (s.words * 2 > s.reads ? 2 : 1);
		ScanRules ra, rp;
		int la = 0, lp = 0;
		// The pictures: by the tilemap entries it writes after each code (exact), else by
		// what comes up after its codes, counted.
		const bool a = Analyze(c, ra, la);
		bool p = Associate(c, rp, lp, true);
		if (!p)
		{
			ScanRules rs;
			int ls = 0;
			p = Associate(c, rs, ls, false);
			if (p || ls > lp)
			{
				rp = std::move(rs);
				lp = ls;
			}
		}
		c.letters = std::max(la, lp);
		best = std::max(best, c.letters);
		if (a || p)
		{
			// The text's reader: watched alone from now on, its rules better the more it reads
			// (more letters seen, more pictures), till they are taken.
			std::lock_guard<std::mutex> l(lock_);
			// A ROM font draws every letter, seen or not: it wins when it explains as many.
			rules_ = a && (!p || la * 5 >= lp * 4) ? std::move(ra) : std::move(rp);
			// How often each letter came up (once a place): the text's shares, for telling it
			// from tables and code.
			rules_.freq.clear();
			uint32 until = 0;
			for (size_t k = 0; k < c.events.size(); k++)
			{
				const Event &e = c.events[k];
				if (k && e.off > c.events[k - 1].off && e.off < until)
					continue;
				size_t l;
				const uint32 u = rules_.CodeAt(Memory.ROM, Memory.CalculatedSize, e.off, l);
				until = e.off + (uint32)l;
				if (l && rules_.IsGlyph(u, Memory.CalculatedSize))
					rules_.freq[u]++;
			}
			rules_ready_ = true;
			winner_ = c.pc;
			Cand keep = std::move(c);
			cands_.clear();
			cands_.push_back(std::move(keep));
			letters_ = best;
			return;
		}
		if (c.pc != winner_ && (c.events.size() >= kMaxEvents || (frame_ - c.since >= 600 && c.events.size() >= 256 && lp < 2 && la < 8 && c.hints < 4)))
		{
			tried_.insert(c.pc);
			cands_.erase(cands_.begin() + i);
			continue;
		}
		i++;
	}
	letters_ = best;
}

// The picture a tilemap entry shows (its tile's colour indices, flipped as the entry
// says), as an id: 0 blank, kNoPic past the limit.
uint32 Scanner::PicOf(int bg, uint16 entry, int bpp, uint32 name_base)
{
	const uint32 tile = entry & 0x3FF;
	std::vector<std::pair<uint32, uint32>> &slots = slot_[bg];
	if (slots.size() != 1024)
		slots.assign(1024, { 0xFFFFFFFFu, 0 });
	uint8 px[64];
	auto id_of = [&](uint64 h) -> uint32 {
		auto it = pic_ids_.find(h);
		if (it != pic_ids_.end())
			return it->second;
		if (pics_.size() >= kMaxPics)
			return kNoPic;
		pic_ids_[h] = (uint32)pics_.size();
		pics_.emplace_back(px, px + 64);
		return (uint32)pics_.size() - 1;
	};
	auto hash = [&](uint64 seed) {
		uint64 h = 1469598103934665603ull ^ seed;
		for (int i = 0; i < 64; i++)
			h = (h ^ px[i]) * 1099511628211ull;
		return h;
	};
	if (slots[tile].first != frame_)
	{
		const uint32 at = name_base + tile * 8 * bpp;
		bool any = false;
		for (int y = 0; y < 8; y++)
			for (int x = 0; x < 8; x++)
			{
				int v = 0;
				for (int pl = 0; pl < bpp; pl++)
					v |= ((Memory.VRAM[(at + (pl >> 1) * 16 + y * 2 + (pl & 1)) & 0xFFFF] >> (7 - x)) & 1) << pl;
				px[y * 8 + x] = (uint8)v;
				any |= v != 0;
			}
		slots[tile] = { frame_, any ? id_of(hash((uint64)bpp)) : 0 };
	}
	const uint32 id = slots[tile].second;
	const int flip = entry >> 14 & 3;
	if (!id || id == kNoPic || !flip)
		return id;
	const std::vector<uint8> &src = pics_[id];
	for (int y = 0; y < 8; y++)
		for (int x = 0; x < 8; x++)
			px[y * 8 + x] = src[(flip & 2 ? 7 - y : y) * 8 + (flip & 1 ? 7 - x : x)];
	return id_of(hash((uint64)bpp | (uint64)flip << 8));
}

// Every BG cell's picture; the ones that changed this frame came up (kept a while).
void Scanner::ShowCells()
{
	const int mode = PPU.BGMode & 7;
	FrameShown fs;
	fs.frame = frame_;
	for (int bg = 0; bg < 4; bg++)
	{
		const int bpp = BgBpp(mode, bg);
		std::vector<uint32> &cells = cell_pic_[bg];
		if (bpp != 2 && bpp != 4)
		{
			cells.clear();
			continue;
		}
		const uint32 sc = (uint32)PPU.BG[bg].SCBase << 1, nb = (uint32)PPU.BG[bg].NameBase << 1;
		const int screens = PPU.BG[bg].SCSize == 0 ? 1 : PPU.BG[bg].SCSize == 3 ? 4 : 2;
		const size_t n = (size_t)screens * 1024;
		const uint32 layout = (sc >> 10) | (nb >> 12) << 8 | (uint32)bpp << 16 | (uint32)screens << 24;
		std::vector<uint16> &entries = cell_entry_[bg];
		const bool fresh = cells.size() != n || entries.size() != n || cell_layout_[bg] != layout;
		if (fresh)
		{
			cells.assign(n, 0);
			entries.assign(n, 0);
			cell_layout_[bg] = layout;
		}
		// A blank coming up counts too (a space written), and a new entry with the same picture.
		for (size_t i = 0; i < n; i++)
		{
			const uint32 a = (sc + (uint32)i * 2) & 0xFFFE;
			const uint16 e = (uint16)(Memory.VRAM[a] | Memory.VRAM[a + 1] << 8);
			const uint32 p = PicOf(bg, e, bpp, nb);
			if (p == cells[i] && e == entries[i])
				continue;
			cells[i] = p;
			entries[i] = e;
			if (!fresh && p != kNoPic)
				fs.cells.push_back({ (uint8)bg, (uint16)i, p, e });
		}
	}
	if (!fs.cells.empty() && fs.cells.size() <= kMaxShownCells)
	{
		shown_.push_back(std::move(fs));
		while (shown_.size() > kMaxTileFrames)
			shown_.pop_front();
	}
}

namespace
{
// A glyph's ink from its colour indices: the fill of an outlined or shadowed font (the
// colour that hardly touches the background), else every coloured pixel.
std::vector<uint8> InkOf(const std::vector<uint8> &idx, int w, int h, int &colours)
{
	std::map<int, std::pair<int, int>> per;   // index: pixels, pixels beside the background
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++)
		{
			const int v = idx[(size_t)y * w + x];
			if (!v)
				continue;
			bool edge = false;
			const int dx[4] = { -1, 1, 0, 0 }, dy[4] = { 0, 0, -1, 1 };
			for (int k = 0; k < 4 && !edge; k++)
			{
				const int nx = x + dx[k], ny = y + dy[k];
				edge = nx < 0 || ny < 0 || nx >= w || ny >= h || !idx[(size_t)ny * w + nx];
			}
			per[v].first++;
			per[v].second += edge;
		}
	colours = (int)per.size();
	int all = 0, fill = 0;
	double least = 1;
	for (const auto &p : per)
	{
		all += p.second.first;
		const double touch = (double)p.second.second / p.second.first;
		if (touch < least)
		{
			least = touch;
			fill = p.first;
		}
	}
	const bool outlined = per.size() >= 2 && least < 0.7 && per[fill].first * 100 >= all * 15;
	std::vector<uint8> ink(idx.size(), 0);
	for (size_t i = 0; i < idx.size(); i++)
		ink[i] = idx[i] && (!outlined || idx[i] == fill);
	return ink;
}

#ifdef SCAN_DEBUG
}
void ScanDebugPic(uint32 pc, uint32 key, const ScanPic &p, int colours, bool ok);   // the harness's
namespace
{
#endif
// A letter of a font, not a piece of a picture: up to three colours (fill, outline,
// shadow), strokes, and ink kept off its cells' outer edge (art runs on into the next).
bool FontGlyph(const ScanPic &p, int colours)
{
	if (colours > 3 || !LooksLikeGlyph(p.ink, p.w, p.h))
		return false;
	// Strokes: thin (not a block), enough of them (not a dash or a corner).
	auto on = [&](int x, int y) { return x >= 0 && y >= 0 && x < p.w && y < p.h && p.ink[(size_t)y * p.w + x]; };
	int ink = 0, edge = 0, inside = 0;
	for (int y = 0; y < p.h; y++)
		for (int x = 0; x < p.w; x++)
			if (on(x, y))
			{
				ink++;
				edge += x == 0 || y == 0 || x == p.w - 1 || y == p.h - 1;
				inside += on(x - 1, y) && on(x + 1, y) && on(x, y - 1) && on(x, y + 1);
			}
	return ink >= 8 && edge * 100 <= ink * 35 && inside * 4 <= ink;
}
}

// A font of pictures: the cells that come up within three frames of each code the
// routine reads. A code's own glyph comes with it every time, other pictures only as
// often as they come up anyway; so fonts in VRAM, by table, or drawn on demand all count.
bool Scanner::Associate(Cand &c, ScanRules &out, int &letters, bool exact)
{
	letters = 0;
	const std::vector<Event> &ev = c.events;
	const size_t n = ev.size();
	if (n < 8 || shown_.empty())
		return false;
	const int w = c.width;
	// Each read: its code, the bytes to the next one read in sequence, and its key (a
	// lead and its byte, as width 1 reads them, by both).
	std::vector<uint32> code(n), key(n);
	std::vector<int> len(n);
	for (size_t i = 0; i < n; i++)
	{
		code[i] = ev[i].val & (w == 2 ? 0xFFFF : 0xFF);
		len[i] = w;
		if (i + 1 < n && ev[i + 1].frame - ev[i].frame <= 3 && ev[i + 1].off > ev[i].off && ev[i + 1].off - ev[i].off <= 8)
			len[i] = (int)(ev[i + 1].off - ev[i].off);
		key[i] = w == 1 && len[i] == 2 && code[i] ? code[i] << 8 | (ev[i].val >> 8 & 0xFF) : code[i];
	}
	out = ScanRules();
	int glyphlike = 0, gw0 = 8, gh0 = 8;
	std::map<std::pair<int, int>, int> sizes;
	// Where each read's letter came up (exact: its cell, BG), when it drew its own picture.
	std::vector<int> ex(n, 0), ey(n, 0), ebg(n, -1);
	std::vector<uint64> eh(n, 0);
	std::unordered_map<uint32, uint64> chosen;
	if (exact)
	{
		// After each code the routine writes its glyph's tilemap entries (to a buffer the
		// screen is copied from): the cells that then show those entries are its picture.
		// One sighting does, whatever the font (in VRAM, by table, drawn on demand).
		auto at = [](const Shown &s, int &x, int &y) {
			const int scr = s.cell >> 10;
			x = (s.cell & 31) + (scr & 1) * 32;
			y = (s.cell >> 5 & 31) + (scr >> 1) * 32;
		};
		std::unordered_map<uint16, std::vector<std::pair<uint32, const Shown *>>> where;
		for (const FrameShown &fs : shown_)
			for (const Shown &s : fs.cells)
				where[s.entry].push_back({ fs.frame, &s });
		struct Got
		{
			int n = 0, colours = 0;
			ScanPic pic;
		};
		std::map<uint32, std::map<uint64, Got>> got;
		std::unordered_map<uint32, int> traced;
		std::vector<uint16> words;
		std::vector<const Shown *> cells;
		for (size_t i = 0; i < n; i++)
		{
			// Its words: two byte writes in a row are one.
			words.clear();
			const std::vector<Write> &wr = ev[i].writes;
			for (size_t k = 0; k < wr.size(); k++)
			{
				if (wr[k].bytes == 2)
					words.push_back(wr[k].val);
				else if (k + 1 < wr.size() && wr[k + 1].bytes == 1 && wr[k + 1].off == wr[k].off + 1)
				{
					words.push_back((uint16)(wr[k].val | wr[k + 1].val << 8));
					k++;
				}
			}
			// The cells showing them soon after, side by side.
			cells.clear();
			for (uint16 v : words)
			{
				auto it = where.find(v);
				if (it == where.end())
					continue;
				const Shown *pick = NULL;
				for (const auto &fp : it->second)
				{
					if (fp.first <= ev[i].frame || fp.first > ev[i].frame + 60)
						continue;
					if (cells.empty())
					{
						pick = fp.second;
						break;
					}
					int x0, y0, x1, y1;
					at(*cells[0], x0, y0);
					at(*fp.second, x1, y1);
					if (fp.second->bg == cells[0]->bg && abs(x1 - x0) <= 1 && abs(y1 - y0) <= 1)
					{
						pick = fp.second;
						break;
					}
				}
				if (pick && std::find(cells.begin(), cells.end(), pick) == cells.end())
					cells.push_back(pick);
			}
			if (cells.empty())
				continue;
			int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
			for (const Shown *s : cells)
			{
				int x, y;
				at(*s, x, y);
				x0 = std::min(x0, x);
				y0 = std::min(y0, y);
				x1 = std::max(x1, x);
				y1 = std::max(y1, y);
			}
			if (x1 - x0 > 1 || y1 - y0 > 1)
				continue;
			const int gw = (x1 - x0 + 1) * 8, gh = (y1 - y0 + 1) * 8;
			std::vector<uint8> idx((size_t)gw * gh, 0);
			for (const Shown *s : cells)
			{
				int x, y;
				at(*s, x, y);
				const std::vector<uint8> &px = pics_[s->pic];
				for (int yy = 0; yy < 8; yy++)
					for (int xx = 0; xx < 8; xx++)
						idx[(size_t)((y - y0) * 8 + yy) * gw + (x - x0) * 8 + xx] = px[yy * 8 + xx];
			}
			Got g;
			g.pic.w = gw;
			g.pic.h = gh;
			g.pic.ink = InkOf(idx, gw, gh, g.colours);
			uint64 h = 1469598103934665603ull ^ (uint64)gw << 8 ^ (uint64)gh;
			for (uint8 v : g.pic.ink)
				h = (h ^ v) * 1099511628211ull;
			ex[i] = x0;
			ey[i] = y0;
			ebg[i] = cells[0]->bg;
			eh[i] = h;
			traced[key[i]]++;
			Got &slot = got[key[i]][h];
			if (!slot.n)
				slot = g;
			slot.n++;
		}
		// A code's glyph: the picture it showed most, half the times at least.
		for (const auto &k : got)
		{
			const Got *best = NULL;
			uint64 best_h = 0;
			for (const auto &p : k.second)
				if (!best || p.second.n > best->n)
				{
					best = &p.second;
					best_h = p.first;
				}
			if (!best || best->n * 2 < traced[k.first])
				continue;
			if (std::find(best->pic.ink.begin(), best->pic.ink.end(), 1) != best->pic.ink.end())
			{
				chosen[k.first] = best_h;
#ifdef SCAN_DEBUG
				ScanDebugPic(c.pc, k.first, best->pic, best->colours, FontGlyph(best->pic, best->colours));
#endif
				if (FontGlyph(best->pic, best->colours))
				{
					glyphlike++;
					sizes[{ best->pic.w, best->pic.h }]++;
				}
				else if (best->colours > 3 || std::count(best->pic.ink.begin(), best->pic.ink.end(), 1) >= 8)
					continue;
				// else a mark (。、ー): a letter all the same, no sign of text by itself
			}
			out.pics[k.first] = best->pic;   // a blank one: a space
		}
		c.hints = (int)got.size();
	}
	else
	{
		// What came up after each read: the cells (a string's reads share one list), in
		// reading order (by BG, row, column).
		auto xy = [](const Shown &s, int &x, int &y) {
			const int scr = s.cell >> 10;
			x = (s.cell & 31) + (scr & 1) * 32;
			y = (s.cell >> 5 & 31) + (scr >> 1) * 32;
		};
		std::vector<int> win(n, -1);
		std::vector<std::vector<Shown>> lists;
		{
			size_t f0 = 0;
			uint32 last_frame = 0xFFFFFFFFu;
			for (size_t i = 0; i < n; i++)
			{
				if (ev[i].frame == last_frame)
				{
					win[i] = (int)lists.size() - 1;
					continue;
				}
				last_frame = ev[i].frame;
				while (f0 < shown_.size() && shown_[f0].frame <= ev[i].frame)
					f0++;
				// A string read at once may be drawn over many frames (glyphs rendered one by
				// one): its window runs until the drawing stops, each cell as it ends up.
				size_t read = 1;
				while (i + read < n && ev[i + read].frame == ev[i].frame)
					read++;
				const uint32 span = read >= 6 ? 60 : 3;
				std::map<std::pair<uint8, uint16>, uint32> last;
				uint32 prev = ev[i].frame;
				for (size_t f = f0; f < shown_.size() && shown_[f].frame <= ev[i].frame + span; f++)
				{
					if (read >= 6 && shown_[f].frame > prev + 3)
						break;
					prev = shown_[f].frame;
					for (const Shown &s : shown_[f].cells)
						last[{ s.bg, s.cell }] = s.pic;
				}
				std::vector<Shown> cs;
				for (const auto &l : last)
					if (l.second)   // blanks say nothing here
						cs.push_back({ l.first.first, l.first.second, l.second, 0 });
				if (cs.size() > 600)
					cs.clear();   // a new screen: says nothing of one code
				std::sort(cs.begin(), cs.end(), [&](const Shown &a, const Shown &b) {
					int ax, ay, bx, by;
					xy(a, ax, ay);
					xy(b, bx, by);
					return a.bg != b.bg ? a.bg < b.bg : ay != by ? ay < by : ax < bx;
				});
				lists.push_back(std::move(cs));
				win[i] = (int)lists.size() - 1;
			}
		}
		// The pictures a code may draw: ones that come up after nearly every read of it, more
		// often than at random.
		std::unordered_map<uint32, int> reads, pic_n;
		std::unordered_map<uint64, int> co;
		int windows = 0;
		std::vector<uint32> ps;
		for (size_t i = 0; i < n; i++)
		{
			const std::vector<Shown> &cs = lists[(size_t)win[i]];
			if (cs.empty())
				continue;
			ps.clear();
			for (const Shown &s : cs)
				ps.push_back(s.pic);
			std::sort(ps.begin(), ps.end());
			ps.erase(std::unique(ps.begin(), ps.end()), ps.end());
			windows++;
			reads[key[i]]++;
			for (uint32 p : ps)
			{
				pic_n[p]++;
				co[(uint64)key[i] << 32 | p]++;
			}
		}
		if (!windows)
			return false;
		std::unordered_map<uint32, std::vector<uint32>> may;
		{
			std::unordered_map<uint32, std::vector<std::pair<double, uint32>>> v;
			for (const auto &kv : co)
			{
				const uint32 k = (uint32)(kv.first >> 32), p = (uint32)kv.first;
				const double share = (double)kv.second / reads[k], base = (double)pic_n[p] / windows;
				if (kv.second >= 2 && share >= 0.75 && share >= base * 1.05)
					v[k].push_back({ share / base, p });
			}
			for (auto &kv : v)
			{
				std::sort(kv.second.rbegin(), kv.second.rend());
				for (size_t j = 0; j < kv.second.size() && j < 12; j++)
					may[kv.first].push_back(kv.second[j].second);
			}
		}
		c.hints = (int)may.size();
		// Which it does draw: walking a string's codes in order, each takes the next picture
		// on screen it may draw (glyphs come up in reading order); the votes tell.
		struct Hit
		{
			int votes = 0, list = -1;
			size_t cell = 0;
		};
		std::map<std::pair<uint32, uint32>, Hit> hits;
		for (size_t i = 0; i < n;)
		{
			const int l = win[i];
			size_t j = i;
			while (j < n && win[j] == l)
				j++;
			const std::vector<Shown> &cs = lists[(size_t)l];
			size_t cur = 0;
			for (size_t e = i; e < j && !cs.empty(); e++)
			{
				auto m = may.find(key[e]);
				if (m == may.end())
					continue;
				for (size_t q = cur; q < cs.size(); q++)
					if (std::find(m->second.begin(), m->second.end(), cs[q].pic) != m->second.end())
					{
						Hit &h = hits[{ key[e], cs[q].pic }];
						if (!h.votes)
						{
							h.list = l;
							h.cell = q;
						}
						h.votes++;
						cur = q + 1;
						break;
					}
			}
			i = j;
		}
		// A code's glyph: the picture it took most (one code's only, at least half its reads),
		// with the pictures beside that cell it may draw that no other code took (more tiles).
		std::unordered_map<uint32, std::pair<int, uint32>> owner;
		for (const auto &h : hits)
		{
			auto &o = owner[h.first.second];
			if (h.second.votes > o.first)
				o = { h.second.votes, h.first.first };
		}
		std::map<uint32, std::pair<int, std::pair<uint32, const Hit *>>> glyph;
		for (const auto &h : hits)
		{
			const uint32 k = h.first.first, p = h.first.second;
			if (owner[p].second != k || h.second.votes < 2 || h.second.votes * 2 < reads[k])
				continue;
			auto &g = glyph[k];
			if (h.second.votes > g.first)
				g = { h.second.votes, { p, &h.second } };
		}
		for (const auto &g : glyph)
		{
			const std::vector<Shown> &cs = lists[(size_t)g.second.second.second->list];
			const Shown &a = cs[g.second.second.second->cell];
			const std::vector<uint32> &mine = may[g.first];
			int ax, ay;
			xy(a, ax, ay);
			std::vector<Shown> best(1, a);
			for (const Shown &b : cs)
			{
				int bx, by;
				xy(b, bx, by);
				const int dx = bx - ax, dy = by - ay;
				if (b.bg != a.bg || dx < 0 || dy < 0 || dx > 1 || dy > 1 || (!dx && !dy))
					continue;
				auto o = owner.find(b.pic);
				if (std::find(mine.begin(), mine.end(), b.pic) != mine.end() && (o == owner.end() || o->second.second == g.first))
					best.push_back(b);   // its own, no other code's: this one's other tiles
			}
			int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
			for (const Shown &s : best)
			{
				int x, y;
				xy(s, x, y);
				x0 = std::min(x0, x);
				y0 = std::min(y0, y);
				x1 = std::max(x1, x);
				y1 = std::max(y1, y);
			}
			const int gw = (x1 - x0 + 1) * 8, gh = (y1 - y0 + 1) * 8;
			std::vector<uint8> idx((size_t)gw * gh, 0);
			for (const Shown &s : best)
			{
				int x, y;
				xy(s, x, y);
				const std::vector<uint8> &px = pics_[s.pic];
				for (int yy = 0; yy < 8; yy++)
					for (int xx = 0; xx < 8; xx++)
						idx[(size_t)((y - y0) * 8 + yy) * gw + (x - x0) * 8 + xx] = px[yy * 8 + xx];
			}
			int colours = 0;
			ScanPic pic;
			pic.w = gw;
			pic.h = gh;
			pic.ink = InkOf(idx, gw, gh, colours);
			if (!FontGlyph(pic, colours))
				continue;
			glyphlike++;
			sizes[{ gw, gh }]++;
			out.pics[g.first] = std::move(pic);
		}
	}
	// A font's letters are all different pictures; art repeats its tiles.
	{
		std::set<uint64> distinct;
		for (const auto &p : out.pics)
		{
			uint64 h = 1469598103934665603ull ^ (uint64)p.second.w << 8 ^ (uint64)p.second.h;
			bool inked = false;
			for (uint8 v : p.second.ink)
			{
				h = (h ^ v) * 1099511628211ull;
				inked |= v != 0;
			}
			if (inked)
				distinct.insert(h);
		}
		glyphlike = std::min(glyphlike, (int)distinct.size());
	}
	for (const auto &s : sizes)
		if (s.second > sizes[{ gw0, gh0 }])
		{
			gw0 = s.first.first;
			gh0 = s.first.second;
		}
	// A byte whose two-byte codes draw glyphs (and it none alone) leads them.
	if (w == 1)
	{
		std::map<uint32, int> led;
		for (const auto &p : out.pics)
			if (p.first > 0xFF)
				led[p.first >> 8]++;
		for (const auto &l : led)
			if (l.second >= 2 && !out.pics.count(l.first))
				out.leads.insert(l.first);
		for (auto it = out.pics.begin(); it != out.pics.end();)
			it = it->first > 0xFF && !out.leads.count(it->first >> 8) ? out.pics.erase(it) : std::next(it);
	}
	// The codes read among the letters that draw none: a blank (read twice running, never
	// waited on) or a command (waited on after it: a page's end).
	struct Tally
	{
		int n = 0, waits = 0, twice = 0;
		std::map<int, int> params;
	};
	std::map<uint32, Tally> cmds;
	for (size_t i = 0; i < n; i++)
	{
		const uint32 u = code[i];
		if (out.pics.count(key[i]) || (w == 1 && out.leads.count(u)))
			continue;
		Tally &t = cmds[u];
		t.n++;
		if (i + 1 < n)
		{
			const int64 p = (int64)ev[i + 1].off - (int64)ev[i].off - w;
			if (p >= 0 && p <= 16 && ev[i + 1].frame - ev[i].frame <= 3)
				t.params[(int)p]++;
			if (ev[i + 1].frame - ev[i].frame >= kWaitFrames)
				t.waits++;
			if (code[i + 1] == u && ev[i + 1].off == ev[i].off + (uint32)w)
				t.twice++;
		}
	}
	bool paged = false;
	for (const auto &t : cmds)
	{
		int params = 0, most = 0;
		for (const auto &p : t.second.params)
			if (p.second > most)
			{
				most = p.second;
				params = p.first;
			}
		const bool page = t.second.waits * 2 >= t.second.n;
		// Not waited on, no bytes of its own, and rare: a letter not made out yet.
		if (!page && !params && !t.second.twice && t.second.n < 8)
			continue;
		if (t.second.twice && !page && !params)
		{
			ScanPic blank;
			blank.w = gw0;
			blank.h = gh0;
			blank.ink.assign((size_t)gw0 * gh0, 0);
			out.pics[t.first] = std::move(blank);
			continue;
		}
		ScanCommand sc;
		sc.params = params;
		sc.kind = page ? ScanCommand::PAGE : ScanCommand::LINE;
		paged |= sc.kind == ScanCommand::PAGE;
		out.commands[t.first] = sc;
	}
	// A code the reader skips bytes after, every time, as it reads on: a name or number printed
	// in (whatever came up is the value's, its bytes read elsewhere), not a letter.
	{
		std::map<uint32, std::map<int, int>> skips;
		for (size_t i = 0; i + 1 < n; i++)
			if (key[i] == code[i] && out.pics.count(code[i]) && ev[i + 1].frame - ev[i].frame <= 3)
				skips[code[i]][(int)((int64)ev[i + 1].off - (int64)ev[i].off - w)]++;
		for (const auto &s : skips)
		{
			int all = 0, most = 0, params = 0;
			for (const auto &p : s.second)
			{
				all += p.second;
				if (p.second > most)
				{
					most = p.second;
					params = p.first;
				}
			}
			if (all >= 2 && most * 4 >= all * 3 && params >= 1 && params <= 4)
			{
				ScanCommand sc;
				sc.kind = ScanCommand::VALUE;
				sc.params = params;
				out.commands[s.first] = sc;
				out.pics.erase(s.first);
			}
		}
	}
	out.width = w;
	out.font = ScanRules::FONT_PICS;
	const uint8 *rom = Memory.ROM;
	const size_t rom_size = Memory.CalculatedSize;
	std::vector<uint8> cw;
	out.CellWidths(cw, w == 2 || !out.leads.empty() ? 0x10000 : 0x100);
	auto cells_of = [&](uint32 u) { return u < cw.size() ? (int)cw[u] : 1; };
	// Strings read at once: where each began, and their cells (records with no end code,
	// when most are one length).
	int strings = 0;
	std::map<uint32, int> lengths;
	for (size_t i = 0; i < n;)
	{
		size_t j = i;
		while (j + 1 < n && ev[j + 1].frame == ev[i].frame && ev[j + 1].off > ev[j].off && ev[j + 1].off - ev[j].off <= 8)
			j++;
		if (j - i + 1 >= 6)
		{
			strings++;
			out.starts.push_back(ev[i].off);
			size_t l = 0;
			out.CodeAt(rom, rom_size, ev[j].off, l);
			uint32 cells = 0;
			for (size_t q = ev[i].off; q < ev[j].off + l;)
			{
				size_t ql;
				const uint32 u = out.CodeAt(rom, rom_size, q, ql);
				if (!ql)
					break;
				if (!out.commands.count(u))
					cells += cells_of(u);
				q += ql;
			}
			lengths[cells]++;
		}
		i = j + 1;
	}
	for (size_t i = 1; i < n; i++)
		if (out.commands.count(code[i - 1]) && out.commands[code[i - 1]].kind == ScanCommand::PAGE)
			out.starts.push_back(ev[i].off);
	for (const auto &l : lengths)
		if (strings >= 3 && l.second >= 3 && l.second * 4 >= strings * 3 && l.first >= 2)
			out.record = l.first;
	// Lines that wrap by themselves (no line code): each run of codes read on in sequence is
	// laid out again at every width; the one putting most letters where they came up is it.
	if (exact)
	{
		struct Step
		{
			int cells, x, y, bg;
			bool placed;
		};
		std::vector<std::vector<Step>> runs(1);
		uint32 next_off = 0, last_frame = 0;
		for (size_t i = 0; i < n; i++)
		{
			if (i && ev[i].off > ev[i - 1].off && ev[i].off < next_off)
				continue;   // inside the code before (a lead's byte)
			size_t l;
			const uint32 u = out.CodeAt(rom, rom_size, ev[i].off, l);
			const bool on = i && l && ev[i].off == next_off && ev[i].frame - last_frame < kWaitFrames;
			next_off = ev[i].off + (uint32)l;
			last_frame = ev[i].frame;
			if (!on && !runs.back().empty())
				runs.emplace_back();
			if (!l || out.commands.count(u))
			{
				if (!runs.back().empty())
					runs.emplace_back();   // a command ends it
				continue;
			}
			auto ch = chosen.find(key[i]);
			const bool placed = ebg[i] >= 0 && ch != chosen.end() && ch->second == eh[i] && out.pics.count(key[i]);
			runs.back().push_back({ cells_of(u), ex[i], ey[i], ebg[i], placed });
		}
		// The line pitch: the step down most letters placed one after the other take.
		std::map<int, int> steps;
		for (const auto &r : runs)
		{
			const Step *prev = NULL;
			for (const Step &s : r)
				if (s.placed)
				{
					if (prev && prev->bg == s.bg && s.y > prev->y)
						steps[s.y - prev->y]++;
					prev = &s;
				}
		}
		int pitch = 0, most = 0;
		for (const auto &s : steps)
			if (s.second > most)
			{
				most = s.second;
				pitch = s.first;
			}
		// Letters a width puts where they were (per run, from wherever it began).
		auto fit = [&](int width) {
			int score = 0;
			for (const auto &r : runs)
			{
				std::map<std::tuple<int, int, int>, int> at;
				int best = 0, line = 0, col = 0;
				for (const Step &s : r)
				{
					if (width && col && col + s.cells > width)
					{
						line++;
						col = 0;
					}
					if (s.placed)
						best = std::max(best, ++at[std::make_tuple(s.bg, s.x - col, s.y - line * pitch)]);
					col += s.cells;
				}
				score += best;
			}
			return score;
		};
		int total = 0, wrapped = 0;
		for (const auto &r : runs)
		{
			std::set<int> rows;
			int placed = 0;
			for (const Step &s : r)
				if (s.placed)
				{
					placed++;
					rows.insert(s.y);
				}
			total += placed;
			wrapped += rows.size() >= 2;
		}
		int wrap = 0, best = 0;
		const int none = pitch ? fit(0) : 0;
		for (int width = 4; pitch && width <= 64; width++)
		{
			const int s = fit(width);
			if (s > best)
			{
				best = s;
				wrap = width;
			}
		}
		// Seen wrapping in a few strings, and it puts most letters right, many more than none.
		if (wrapped >= 3 && best * 5 >= total * 3 && best - none >= std::max(3, total / 5))
			out.wrap = wrap;
	}
	letters = glyphlike;
	// Text: a handful of commands among many letters, most codes traced being letters (a
	// decompressor's control bytes and runs are hundreds, its tiles few letters), and the
	// letters one or two sizes (a font), not pieces of all sizes.
	int top2 = 0, all = 0;
	{
		std::vector<int> counts;
		for (const auto &s : sizes)
		{
			counts.push_back(s.second);
			all += s.second;
		}
		std::sort(counts.rbegin(), counts.rend());
		for (size_t i = 0; i < counts.size() && i < 2; i++)
			top2 += counts[i];
	}
	if (letters < kMinLetters || !(paged || strings >= 3) || (int)out.commands.size() > std::max(32, letters) || letters * 3 < c.hints ||
	    top2 * 5 < all * 4)
		return false;
	out.reader_pc = c.pc;
	out.width = w;
	out.font = ScanRules::FONT_PICS;
	bool first = true;
	for (const auto &p : out.pics)
	{
		// A blank is drawn (a space) but no sign of text: zeros fill ROM everywhere.
		if (std::find(p.second.ink.begin(), p.second.ink.end(), 1) != p.second.ink.end())
			out.seen.insert(p.first);
		if (p.first <= (w == 2 ? 0xFFFFu : 0xFFu))
		{
			out.glyph_lo = first ? p.first : std::min(out.glyph_lo, p.first);
			out.glyph_hi = first ? p.first : std::max(out.glyph_hi, p.first);
			first = false;
		}
	}
	return true;
}

// Play jumped (a frozen copy put back): the screen is taken afresh, not as what came up,
// and what routines read next follows no code read before.
void Scanner::Jumped()
{
	for (int bg = 0; bg < 4; bg++)
	{
		cell_pic_[bg].clear();
		cell_entry_[bg].clear();
	}
	vram_prev_.clear();
	for (Cand &c : cands_)
	{
		FinishRun(c);
		c.skipping = true;
	}
}

bool ScanExplore(int frames, const std::function<bool(int)> &tick, ScanRules &rules, std::vector<uint8> &rom)
{
	Scanner &sc = TheScanner();
	const uint32 size = S9xFreezeSize();
	if (!size || frames <= 0)
		return false;
	struct Spot
	{
		std::vector<uint8> state;
		int visits = 0, yield = 0;   // times gone back to; what came of it
	};
	std::vector<Spot> spots;
	uint32 rng = 0x2545F491u;
	auto rnd = [&](uint32 n) {
		rng ^= rng << 13;
		rng ^= rng >> 17;
		rng ^= rng << 5;
		return rng % n;
	};
	int played = 0, learned = -1;
	bool found = false, stop = false;
	// Learned: a while longer (more letters seen, more pictures), then the rules are taken.
	const int more = std::min(6000, frames / 5);
	// One press held a few frames, then the game left to itself a while.
	auto press = [&](uint16 b, int len) {
		for (int f = 0; f < len && !found && !stop; f++)
		{
			MovieSetJoypad(0, f < 4 ? b : 0);
			IPPU.RenderThisFrame = FALSE;
			S9xMainLoop();
			sc.EndFrame();
			if (learned < 0 && sc.HasRules())
				learned = played;
			if (learned >= 0 && (played - learned >= more || played + 1 >= frames))
				found = sc.TakeRules(rules, rom);
			if (++played % 120 == 0 && tick && !tick((int)((int64)played * 100 / frames)))
				stop = true;
		}
	};
	auto keep = [&]() {
		if (spots.size() >= kMaxSpots)
			return;
		Spot s;
		s.state.resize(size);
		if (S9xFreezeGameMem(s.state.data(), size))
			spots.push_back(std::move(s));
	};
	// A most often (on through text), the rest to get round menus.
	static const uint16 kPress[] = { SNES_A_MASK, SNES_A_MASK, SNES_A_MASK, SNES_START_MASK, SNES_B_MASK,
	                                 SNES_UP_MASK, SNES_DOWN_MASK, SNES_LEFT_MASK, SNES_RIGHT_MASK, 0 };
	sc.Learn(true);
	sc.EndFrame();
	for (int from = 0; from < 2 && !found && !stop && played < frames; from++)
	{
		if (from == 1)
		{
			S9xReset();   // a game's opening shows text in most games
			sc.Jumped();
		}
		spots.clear();
		// The way a player starts: A, and Start now and then.
		for (int i = 0; i < 20 && !found && !stop; i++)
			press(i % 5 == 4 ? SNES_START_MASK : SNES_A_MASK, 30);
		keep();
		const int until = from == 0 ? frames / 2 : frames;
		while (!found && !stop && played < until && !spots.empty())
		{
			// Back to the spot whose presses brought up most (new spots first, then the
			// ones still giving), presses from there. New: pictures never seen, and codes
			// the watched routines never read (new text); a press bringing plenty is a spot.
			size_t pick = 0;
			auto worth = [&](const Spot &s) { return (double)(s.yield + 24) / (s.visits + 1); };
			for (size_t i = 1; i < spots.size(); i++)
				if (worth(spots[i]) >= worth(spots[pick]))
					pick = i;
			spots[pick].visits++;
			S9xUnfreezeGameMem(spots[pick].state.data(), size);
			sc.Jumped();
			uint16 again = 0;   // a press that brought something new is tried again (a list's next item)
			for (int k = 0; k < 8 && !found && !stop; k++)
			{
				const size_t pics = sc.Pictures();
				const uint64 fresh = sc.Fresh();
				const uint16 b = again && rnd(4) ? again : kPress[rnd(sizeof(kPress) / sizeof(kPress[0]))];
				press(b, 30);
				const int novel = (int)(sc.Pictures() - pics) + (int)std::min<uint64>(sc.Fresh() - fresh, 256) * 2;
				spots[pick].yield += novel;
				again = novel >= 12 ? b : 0;
				if (novel >= 12)
					keep();
			}
		}
	}
	MovieSetJoypad(0, 0);
	if (!found && sc.HasRules())
		found = sc.TakeRules(rules, rom);   // play ran out (or was stopped) after learning
	return found;
}

}
