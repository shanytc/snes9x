/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "translate.h"
#include "snes9x.h"
#include "gfx.h"
#include "ppu.h"

#include <algorithm>
#include <cstring>
#include <unordered_map>

namespace S9xTr
{

namespace
{
// Frames a changed cell must stay still before its text counts as settled
// (typewriter text pauses at commas; scanning mid-sentence wastes a pass).
constexpr int kSettleFrames = 20;
// Changes in the last 32 frames that make a cell animation, not text.
constexpr int kAnimatedChanges = 8;

int PopCount(uint32 v)
{
	int n = 0;
	for (; v; v &= v - 1)
		n++;
	return n;
}

uint16 RowMode(const Snapshot &s, int x0, int x1, int y)
{
	uint16 buf[1024];
	int n = std::min(x1 - x0, 1024);
	if (n <= 0)
		return 0;
	memcpy(buf, s.Ptr(x0, y), n * sizeof(uint16));
	std::sort(buf, buf + n);
	uint16 best = buf[0];
	int best_n = 0;
	for (int i = 0; i < n;)
	{
		int j = i;
		while (j < n && buf[j] == buf[i])
			j++;
		if (j - i > best_n)
		{
			best_n = j - i;
			best = buf[i];
		}
		i = j;
	}
	return best;
}

// Most common colour in a 2-pixel ring around r (inside the picture).
uint16 RingMode(const Snapshot &s, const Rect &r)
{
	const Rect &c = s.geo.crop;
	std::unordered_map<uint16, int> n;
	for (int y = r.y - 2; y < r.Bottom() + 2; y++)
		for (int x = r.x - 2; x < r.Right() + 2; x++)
		{
			if (y >= r.y && y < r.Bottom() && x >= r.x && x < r.Right())
				continue;
			if (x < c.x || x >= c.Right() || y < c.y || y >= c.Bottom())
				continue;
			n[s.At(x, y)]++;
		}
	if (n.empty())
		return RowMode(s, r.x, r.Right(), r.y + r.h / 2);
	uint16 best = 0;
	int best_n = -1;
	for (auto &kv : n)
		if (kv.second > best_n || (kv.second == best_n && kv.first < best))
		{
			best = kv.first;
			best_n = kv.second;
		}
	return best;
}
}

bool Rect::Intersects(const Rect &o) const
{
	return !Empty() && !o.Empty() && x < o.Right() && o.x < Right() && y < o.Bottom() && o.y < Bottom();
}

Rect Rect::Union(const Rect &o) const
{
	if (Empty())
		return o;
	if (o.Empty())
		return *this;
	Rect r;
	r.x = std::min(x, o.x);
	r.y = std::min(y, o.y);
	r.w = std::max(Right(), o.Right()) - r.x;
	r.h = std::max(Bottom(), o.Bottom()) - r.y;
	return r;
}

Rect Rect::Intersect(const Rect &o) const
{
	Rect r;
	r.x = std::max(x, o.x);
	r.y = std::max(y, o.y);
	r.w = std::max(0, std::min(Right(), o.Right()) - r.x);
	r.h = std::max(0, std::min(Bottom(), o.Bottom()) - r.y);
	return r;
}

bool Geometry::operator==(const Geometry &o) const
{
	return frame_w == o.frame_w && frame_h == o.frame_h && crop.x == o.crop.x && crop.y == o.crop.y &&
	       crop.w == o.crop.w && crop.h == o.crop.h && dx == o.dx && dy == o.dy;
}

uint64 HashPixels(const uint16 *p, int pitch, int w, int h)
{
	uint64 hsh = 0xcbf29ce484222325ull ^ ((uint64)(uint32)w << 32) ^ (uint32)h;
	for (int y = 0; y < h; y++, p += pitch)
	{
		const uint16 *q = p;
		int x = 0;
		for (; x + 4 <= w; x += 4, q += 4)
		{
			uint64 v;
			memcpy(&v, q, sizeof v);
			hsh = (hsh ^ v) * 0x100000001b3ull;
			hsh ^= hsh >> 32;
		}
		for (; x < w; x++, q++)
			hsh = (hsh ^ *q) * 0x100000001b3ull;
	}
	return hsh;
}

Geometry CurrentGeometry(int frame_w, int frame_h)
{
	Geometry g;
	g.frame_w = frame_w;
	g.frame_h = frame_h;
	g.dx = frame_w >= 512 ? 2 : 1;
	g.dy = frame_h >= 400 ? 2 : 1;

	const Rect frame = { 0, 0, frame_w, frame_h };
	if (Settings.SuperGameBoy)
	{
		g.dx = g.dy = 1;
		g.crop = frame;
	}
	else if (Settings.SGB_BIOSModeActive)
	{
		// The Game Boy screen inside the SGB border; the border is art.
		g.crop = { 48 * g.dx, 40 * g.dy, 160 * g.dx, 144 * g.dy };
		g.crop = g.crop.Intersect(frame);
	}
	else
		g.crop = frame;
	return g;
}

std::vector<TextBox> FindTextBoxes(const Snapshot &snap)
{
	std::vector<TextBox> out;
	const Rect &c = snap.geo.crop;
	const int W = c.w, H = c.h, dx = snap.geo.dx, dy = snap.geo.dy;
	if (W <= 0 || H <= 0 || (int)snap.px.size() < W * H)
		return out;
	const uint16 *px = snap.px.data();

	// Areas of one colour (4-connected): a box's fill is one, the glyphs on
	// it only make holes.
	struct Comp
	{
		uint16 color;
		int n, x0, y0, x1, y1;
	};
	std::vector<int> label((size_t)W * H, -1);
	std::vector<Comp> comps;
	std::vector<int> stack;
	for (int i = 0; i < W * H; i++)
	{
		if (label[i] >= 0)
			continue;
		const int id = (int)comps.size();
		Comp cp = { px[i], 0, W, H, -1, -1 };
		label[i] = id;
		stack.push_back(i);
		while (!stack.empty())
		{
			const int q = stack.back();
			stack.pop_back();
			const int x = q % W, y = q / W;
			cp.n++;
			cp.x0 = std::min(cp.x0, x);
			cp.x1 = std::max(cp.x1, x);
			cp.y0 = std::min(cp.y0, y);
			cp.y1 = std::max(cp.y1, y);
			const int nb[4] = { x > 0 ? q - 1 : -1, x < W - 1 ? q + 1 : -1, y > 0 ? q - W : -1, y < H - 1 ? q + W : -1 };
			for (int k : nb)
				if (k >= 0 && label[k] < 0 && px[k] == cp.color)
				{
					label[k] = id;
					stack.push_back(k);
				}
		}
		comps.push_back(cp);
	}

	struct Blob
	{
		int n = 0, x0, y0, x1, y1;
		bool edge = false;
		int sides = 0;   // box sides it touches
		uint64 shape = 0;
		std::unordered_map<uint16, int> colors;
		int W() const { return x1 - x0 + 1; }
		int H() const { return y1 - y0 + 1; }
	};
	std::vector<uint8> seen((size_t)W * H, 0);
	std::vector<int> pixels;
	for (size_t id = 0; id < comps.size(); id++)
	{
		const Comp &cp = comps[id];
		const int bw = cp.x1 - cp.x0 + 1, bh = cp.y1 - cp.y0 + 1;
		// Wide enough for a line of text, or tall enough for a column of it.
		if ((bw < 32 * dx || bh < 10 * dy) && (bh < 32 * dy || bw < 10 * dx))
			continue;

		// Everything else inside it, in 8-connected blobs.
		std::vector<Blob> blobs;
		std::vector<int> touched;
		for (int y = cp.y0; y <= cp.y1; y++)
			for (int x = cp.x0; x <= cp.x1; x++)
			{
				const int i = y * W + x;
				if (label[i] == (int)id || seen[i])
					continue;
				Blob b;
				b.x0 = b.x1 = x;
				b.y0 = b.y1 = y;
				pixels.clear();
				seen[i] = 1;
				touched.push_back(i);
				stack.push_back(i);
				while (!stack.empty())
				{
					const int q = stack.back();
					stack.pop_back();
					pixels.push_back(q);
					const int qx = q % W, qy = q / W;
					b.x0 = std::min(b.x0, qx);
					b.x1 = std::max(b.x1, qx);
					b.y0 = std::min(b.y0, qy);
					b.y1 = std::max(b.y1, qy);
					b.colors[px[q]]++;
					for (int oy = -1; oy <= 1; oy++)
						for (int ox = -1; ox <= 1; ox++)
						{
							const int nx = qx + ox, ny = qy + oy;
							if (nx < cp.x0 || nx > cp.x1 || ny < cp.y0 || ny > cp.y1)
								continue;
							const int k = ny * W + nx;
							if (label[k] != (int)id && !seen[k])
							{
								seen[k] = 1;
								touched.push_back(k);
								stack.push_back(k);
							}
						}
				}
				b.n = (int)pixels.size();
				b.sides = (b.x0 == cp.x0) + (b.x1 == cp.x1) + (b.y0 == cp.y0) + (b.y1 == cp.y1);
				b.edge = b.sides > 0;
				uint64 h = 1469598103934665603ull ^ ((uint64)b.W() << 20) ^ (uint64)b.H();
				std::sort(pixels.begin(), pixels.end());
				for (int q : pixels)
					h = (h ^ (uint64)((q % W - b.x0) * 64 + (q / W - b.y0))) * 1099511628211ull;
				b.shape = h;
				blobs.push_back(std::move(b));
			}
		for (int i : touched)
			seen[i] = 0;

		// Glyphs are small (16x16 kanji and bigger fonts included), apart
		// from the box's border, a few pixels at least. Characters touching
		// their neighbours make long pieces, but still a glyph thick.
		const int big_w = 24 * dx, big_h = 24 * dy, speck = 3 * dx * dy;
		auto glyph_sized = [&](const Blob &b) {
			if (b.W() <= big_w && b.H() <= big_h)
				return true;
			const bool tall = b.H() > big_h;
			const int thick = tall ? b.W() : b.H(), length = tall ? b.H() : b.W();
			return thick >= 6 * (tall ? dx : dy) && thick <= (tall ? big_w : big_h) && length <= 4 * (tall ? big_h : big_w);
		};
		// At the box's edge a piece is its border or a corner, unless it is a
		// glyph sitting against a side with no border (text at the screen's
		// edge): one side only, and a shape that doesn't repeat like dashes.
		std::unordered_map<uint64, int> shape_count;
		for (const Blob &b : blobs)
			shape_count[b.shape]++;
		std::vector<const Blob *> glyphs, specks, art;
		int glyph_px = 0, speck_px = 0;
		for (const Blob &b : blobs)
		{
			const bool border = b.edge && (b.sides > 1 || shape_count[b.shape] >= 3 || b.n < speck);
			if (border || !glyph_sized(b))
				art.push_back(&b);
			else if (b.n < speck)
			{
				specks.push_back(&b);
				speck_px += b.n;
			}
			else
			{
				glyphs.push_back(&b);
				glyph_px += b.n;
			}
		}
		if (glyphs.size() < 3)
			continue;
		// The box: its colour plus the text on it fill most of the rectangle.
		if ((int64)(cp.n + glyph_px + speck_px) * 100 < (int64)bw * bh * 65)
			continue;

		// Glyphs side by side in lines: rows, or columns (Japanese is often
		// set top to bottom, right to left). Both groupings are made; text
		// fills its own lines and only grazes the other kind.
		struct Line
		{
			int a0, a1;   // across the reading direction
			std::vector<const Blob *> blobs;
		};
		auto group = [&](bool vert) {
			auto c0 = [vert](const Blob *b) { return vert ? b->x0 : b->y0; };
			auto c1 = [vert](const Blob *b) { return vert ? b->x1 : b->y1; };
			std::vector<const Blob *> order = glyphs;
			std::sort(order.begin(), order.end(), [&](const Blob *a, const Blob *b) { return c0(a) + c1(a) < c0(b) + c1(b); });
			std::vector<Line> ls;
			for (const Blob *b : order)
			{
				Line *into = NULL;
				for (Line &l : ls)
				{
					const int overlap = std::min(l.a1, c1(b)) - std::max(l.a0, c0(b)) + 1;
					if (overlap * 2 >= std::min(l.a1 - l.a0 + 1, c1(b) - c0(b) + 1))
					{
						into = &l;
						break;
					}
				}
				if (into)
				{
					into->a0 = std::min(into->a0, c0(b));
					into->a1 = std::max(into->a1, c1(b));
					into->blobs.push_back(b);
				}
				else
					ls.push_back({ c0(b), c1(b), { b } });
			}
			// A thin stroke can start a line its glyph's other parts then miss:
			// join lines that grew into each other.
			for (bool merged = true; merged;)
			{
				merged = false;
				for (size_t i = 0; i < ls.size() && !merged; i++)
					for (size_t j = i + 1; j < ls.size() && !merged; j++)
					{
						Line &a = ls[i], &b = ls[j];
						const int overlap = std::min(a.a1, b.a1) - std::max(a.a0, b.a0) + 1;
						if (overlap * 2 >= std::min(a.a1 - a.a0 + 1, b.a1 - b.a0 + 1))
						{
							a.a0 = std::min(a.a0, b.a0);
							a.a1 = std::max(a.a1, b.a1);
							a.blobs.insert(a.blobs.end(), b.blobs.begin(), b.blobs.end());
							ls.erase(ls.begin() + j);
							merged = true;
						}
					}
			}
			return ls;
		};
		// Read the right way, a line is one run of glyphs or two; read across
		// the other way, every line crosses the gaps between lines.
		auto count_runs = [&](const std::vector<Line> &ls, bool vert) {
			auto s0 = [vert](const Blob *b) { return vert ? b->y0 : b->x0; };
			auto s1 = [vert](const Blob *b) { return vert ? b->y1 : b->x1; };
			std::vector<int> sz;
			for (const Blob *b : glyphs)
				sz.push_back(s1(b) - s0(b) + 1);
			std::sort(sz.begin(), sz.end());
			const int gap = std::max(4 * (vert ? dy : dx), sz[sz.size() / 2] * 6 / 10);
			int n = 0;
			for (const Line &l : ls)
			{
				std::vector<const Blob *> bl = l.blobs;
				std::sort(bl.begin(), bl.end(), [&](const Blob *a, const Blob *b) { return s0(a) < s0(b); });
				int end = INT32_MIN;
				for (const Blob *b : bl)
				{
					if (end == INT32_MIN || s0(b) - end - 1 > gap)
						n++;
					end = std::max(end, s1(b));
				}
			}
			return n;
		};
		const std::vector<Line> rows = group(false), cols = group(true);
		const bool vertical = count_runs(cols, true) < count_runs(rows, false);
		std::vector<Line> lines = vertical ? cols : rows;

		int in_lines = 0;
		for (const Line &l : lines)
			if (l.blobs.size() >= 2)
				in_lines += (int)l.blobs.size();
		if (in_lines < 3)
			continue;

		// Text is mostly one colour, and its shapes differ (a row of
		// identical bricks or windows is not text).
		std::unordered_map<uint16, int> colors;
		std::unordered_map<uint64, int> shapes;
		for (const Blob *b : glyphs)
		{
			for (auto &kv : b->colors)
				colors[kv.first] += kv.second;
			shapes[b->shape]++;
		}
		uint16 fg = 0;
		int fg_n = 0;
		for (auto &kv : colors)
			if (kv.second > fg_n || (kv.second == fg_n && kv.first < fg))
			{
				fg = kv.first;
				fg_n = kv.second;
			}
		if (fg_n * 100 < glyph_px * 60)
			continue;
		int most_shape = 0;
		for (auto &kv : shapes)
			most_shape = std::max(most_shape, kv.second);
		if (glyphs.size() >= 6 && (shapes.size() * 100 < glyphs.size() * 35 || most_shape * 100 > (int)glyphs.size() * 50))
			continue;

		// From here on "along" is the reading direction within a line and
		// "across" goes from line to line.
		auto L0 = [vertical](const Rect &r) { return vertical ? r.y : r.x; };
		auto L1 = [vertical](const Rect &r) { return vertical ? r.Bottom() : r.Right(); };
		auto A0 = [vertical](const Rect &r) { return vertical ? r.x : r.y; };
		auto A1 = [vertical](const Rect &r) { return vertical ? r.Right() : r.Bottom(); };
		auto LS = [vertical](const Rect &r) { return vertical ? r.h : r.w; };
		auto AS = [vertical](const Rect &r) { return vertical ? r.w : r.h; };
		auto rect_of = [](const Blob *b) { return Rect{ b->x0, b->y0, b->W(), b->H() }; };
		const int da = vertical ? dy : dx;

		// Lines in reading order: top to bottom, or right to left.
		std::sort(lines.begin(), lines.end(), [vertical](const Line &a, const Line &b) { return vertical ? a.a0 > b.a0 : a.a0 < b.a0; });
		std::vector<int> sizes;
		for (const Blob *b : glyphs)
			sizes.push_back(LS(rect_of(b)));
		std::sort(sizes.begin(), sizes.end());
		const int gw = std::max(1, sizes[sizes.size() / 2]);
		const int split = std::max(4 * da, gw * 6 / 10);
		const int tol = std::max(3 * da, gw / 2);

		// Each line as runs of glyphs; a wide gap starts a new run.
		struct Run
		{
			Rect r;
			int n;
		};
		auto make_runs = [&](const std::vector<const Blob *> &bl) {
			std::vector<Run> out_runs;
			for (const Blob *b : bl)
			{
				const Rect r = rect_of(b);
				if (!out_runs.empty() && L0(r) - L1(out_runs.back().r) <= split)
				{
					out_runs.back().r = out_runs.back().r.Union(r);
					out_runs.back().n++;
				}
				else
					out_runs.push_back({ r, 1 });
			}
			return out_runs;
		};
		std::vector<std::vector<const Blob *>> sorted(lines.size());
		std::vector<std::vector<Run>> runs(lines.size());
		for (size_t i = 0; i < lines.size(); i++)
		{
			sorted[i] = lines[i].blobs;
			std::sort(sorted[i].begin(), sorted[i].end(), [&](const Blob *a, const Blob *b) { return L0(rect_of(a)) < L0(rect_of(b)); });
			runs[i] = make_runs(sorted[i]);
		}

		// Cursors and arrows: a lone glyph at a line's start that, left out,
		// lets the line start where another one does (a menu pointer); a lone
		// glyph far past a line's end, or alone on a row at the right.
		auto starts_like_another = [&](size_t i, int pos) {
			for (size_t j = 0; j < lines.size(); j++)
			{
				if (j == i || runs[j].empty())
					continue;
				if (abs(L0(runs[j][0].r) - pos) <= tol)
					return true;
				if (runs[j].size() >= 2 && runs[j][0].n == 1 && abs(L0(runs[j][1].r) - pos) <= tol)
					return true;
			}
			return false;
		};
		std::vector<Rect> markers, line_rects;
		bool cursor = false;
		for (size_t i = 0; i < lines.size(); i++)
		{
			// A pointer close to its item joins the item's run: the line's
			// first piece, set apart by a clear gap (a hanging 「 isn't), whose
			// removal lines the rest up with another line.
			const std::vector<const Blob *> &bl = sorted[i];
			if (bl.size() >= 2)
			{
				const Rect head = rect_of(bl[0]), next = rect_of(bl[1]);
				if (L0(next) - L1(head) >= std::max(3 * da, gw / 3) && !starts_like_another(i, L0(head)) &&
				    starts_like_another(i, L0(next)))
				{
					markers.push_back(head);
					cursor = true;
					runs[i] = make_runs(std::vector<const Blob *>(bl.begin() + 1, bl.end()));
				}
			}
			const std::vector<Run> &rs = runs[i];
			size_t first = 0, last = rs.size();
			if (rs.size() >= 2 && rs[0].n == 1 && starts_like_another(i, L0(rs[1].r)))
			{
				markers.push_back(rs[0].r);
				first = 1;
				cursor = true;
			}
			if (last - first >= 2 && rs[last - 1].n == 1 && L0(rs[last - 1].r) - L1(rs[last - 2].r) >= 2 * gw)
			{
				markers.push_back(rs[last - 1].r);
				last--;
			}
			if (!vertical && lines.size() > 1 && rs.size() == 1 && rs[0].n == 1 && rs[0].r.x * 2 > cp.x0 + cp.x1)
			{
				markers.push_back(rs[0].r);
				continue;
			}
			Rect lr;
			for (size_t k = first; k < last; k++)
				lr = lr.Union(rs[k].r);
			if (!lr.Empty())
				line_rects.push_back(lr);
		}
		if (line_rects.empty())
			continue;

		// Dots and marks (dakuten, i-dots, full stops) go with their line.
		for (const Blob *b : specks)
		{
			const Rect r = rect_of(b);
			for (Rect &lr : line_rects)
			{
				const Rect near_line = { lr.x - 2 * dx, lr.y - 2 * dy, lr.w + 4 * dx, lr.h + 4 * dy };
				if (r.Intersects(near_line))
				{
					lr = lr.Union(r);
					break;
				}
			}
		}
		Rect text;
		for (const Rect &lr : line_rects)
			text = text.Union(lr);

		TextBox tb;
		tb.box = { c.x + cp.x0, c.y + cp.y0, bw, bh };
		tb.bg = cp.color;
		tb.fg = fg;
		tb.vertical = vertical;
		std::vector<int> thick, starts;
		for (const Rect &lr : line_rects)
		{
			thick.push_back(AS(lr));
			starts.push_back(A0(lr));
		}
		std::sort(thick.begin(), thick.end());
		tb.line_h = thick[thick.size() / 2];
		std::sort(starts.begin(), starts.end());
		std::vector<int> gaps;
		for (size_t i = 1; i < starts.size(); i++)
			gaps.push_back(starts[i] - starts[i - 1]);
		std::sort(gaps.begin(), gaps.end());
		tb.line_pitch = gaps.empty() ? 0 : gaps[gaps.size() / 2];

		// Room: the box, less any art (a portrait, a corner) beside the text.
		Rect room = { cp.x0, cp.y0, bw, bh };
		for (const Blob *b : art)
		{
			const int gl = text.x - (b->x1 + 1), gr = b->x0 - text.Right();
			const int gu = text.y - (b->y1 + 1), gd = b->y0 - text.Bottom();
			const int best = std::max(std::max(gl, gr), std::max(gu, gd));
			if (best < 0)
				continue;   // overlaps the text: an inline icon
			if (best == gl)
			{
				const int nx = b->x1 + 1;
				room.w -= nx - room.x;
				room.x = nx;
			}
			else if (best == gr)
				room.w = std::min(room.Right(), b->x0) - room.x;
			else if (best == gu)
			{
				const int ny = b->y1 + 1;
				room.h -= ny - room.y;
				room.y = ny;
			}
			else
				room.h = std::min(room.Bottom(), b->y0) - room.y;
		}
		room = room.Union(text);

		// A pointer drawn bigger than the glyphs (or touching the box edge)
		// came out as art: small, before the text, level with one line.
		for (const Blob *b : art)
		{
			const Rect r = rect_of(b);
			if (L1(r) > L0(text) || LS(r) > 3 * gw || AS(r) > 2 * tb.line_h)
				continue;
			int level = 0;
			for (const Rect &lr : line_rects)
				level += std::min(A1(r), A1(lr)) - std::max(A0(r), A0(lr)) >= AS(r) / 2;
			if (level == 1)
			{
				markers.push_back(r);
				cursor = true;
			}
		}

		// A list (menu): items start level with each other, with a cursor
		// beside one, or all stop well short of the box's far side.
		if (line_rects.size() >= 2)
		{
			bool aligned = true, short_lines = true;
			for (const Rect &lr : line_rects)
			{
				aligned &= abs(L0(lr) - L0(line_rects[0])) <= tol;
				short_lines &= L1(lr) <= L1(room) - LS(room) / 4;
			}
			tb.list = aligned && (cursor || short_lines);
		}

		tb.text = { c.x + text.x, c.y + text.y, text.w, text.h };
		tb.room = { c.x + room.x, c.y + room.y, room.w, room.h };
		for (const Rect &lr : line_rects)
			tb.lines.push_back({ c.x + lr.x, c.y + lr.y, lr.w, lr.h });
		for (const Rect &mk : markers)
			tb.markers.push_back({ c.x + mk.x, c.y + mk.y, mk.w, mk.h });
		out.push_back(tb);
	}
	return out;
}

// A quarter turn clockwise: text then reads top to bottom, tops to the right.
static TextMask RotateCW(const TextMask &in)
{
	TextMask out;
	out.w = in.h;
	out.h = in.w;
	out.lines = in.lines;
	out.line_h = in.line_h;
	out.ink.assign((size_t)out.w * out.h, 0);
	for (int y = 0; y < in.h; y++)
		for (int x = 0; x < in.w; x++)
			if (in.ink[(size_t)y * in.w + x])
				out.ink[(size_t)x * out.w + (in.h - 1 - y)] = 1;
	return out;
}

static bool InkBounds(const TextMask &t, int &x0, int &y0, int &x1, int &y1)
{
	x0 = t.w;
	y0 = t.h;
	x1 = -1;
	y1 = -1;
	for (int y = 0; y < t.h; y++)
		for (int x = 0; x < t.w; x++)
			if (t.ink[(size_t)y * t.w + x])
			{
				x0 = std::min(x0, x);
				x1 = std::max(x1, x);
				y0 = std::min(y0, y);
				y1 = std::max(y1, y);
			}
	return x1 >= x0;
}

bool BuildReplacement(const Snapshot &snap, const Rect &text_in, int line_h,
                      const std::string &translation, const LayoutOptions &opt,
                      const Rasterizer &raster, Replacement &out, const TextBox *box)
{
	const Rect crop = snap.geo.crop;
	const int dx = snap.geo.dx, dy = snap.geo.dy;
	// In a box the whole of its text goes, whatever part the reader saw.
	Rect text = (box ? box->text : text_in).Intersect(crop);
	if (text.Empty() || translation.empty())
		return false;
	if (box)
		line_h = box->line_h;

	// The background is read beside the text, not under it: on a dense row
	// the glyphs and their shadow can outnumber it. A row whose two sides
	// agree on another colour is a gradient box's.
	const uint16 ring_bg = RingMode(snap, text);
	auto row_bg = [&](int y) -> uint16 {
		if (box)
			return box->bg;
		const bool hl = text.x - 1 >= crop.x, hr = text.Right() < crop.Right();
		const uint16 l = hl ? snap.At(text.x - 1, y) : 0, r = hr ? snap.At(text.Right(), y) : 0;
		if ((hl && l == ring_bg) || (hr && r == ring_bg))
			return ring_bg;
		if (hl && hr && l == r)
			return l;
		return ring_bg;
	};
	std::vector<uint16> bg(text.h);
	for (int i = 0; i < text.h; i++)
		bg[i] = row_bg(text.y + i);

	// Everything that isn't row background: the most common is the text
	// colour, a frequent second one is its shadow or outline.
	std::unordered_map<uint16, int> census;
	for (int y = text.y; y < text.Bottom(); y++)
		for (int x = text.x; x < text.Right(); x++)
		{
			const uint16 c = snap.At(x, y);
			if (c != bg[y - text.y])
				census[c]++;
		}
	if (census.empty())
		return false;
	std::vector<std::pair<int, uint16>> ranked;
	for (auto &kv : census)
		ranked.push_back({ kv.second, kv.first });
	std::sort(ranked.begin(), ranked.end(), [](const std::pair<int, uint16> &a, const std::pair<int, uint16> &b) {
		return a.first != b.first ? a.first > b.first : a.second < b.second;
	});
	// In a box the text colour is its glyphs' (measured over every glyph),
	// so a stray pixel of art can't change it from one scan to the next.
	const uint16 fg = box ? box->fg : ranked[0].second;
	int fg_n = 0;
	const std::pair<int, uint16> *next = NULL;
	for (const auto &r : ranked)
	{
		if (r.second == fg)
			fg_n = r.first;
		else if (!next)
			next = &r;
	}
	const bool has_second = next && fg_n && next->first * 100 >= fg_n * 15;
	const uint16 second = has_second ? next->second : 0;
	auto is_ink = [&](uint16 c) { return c == fg || (has_second && c == second); };

	if (!box)
	{
		// Nothing to go by but the pixels: refuse what doesn't look like text
		// (a vision model's box on artwork). Text sits on a plain background,
		// covers a modest share of it, in one or two colours.
		int ring = 0, ring_bg_n = 0;
		for (int y = text.y - 2; y < text.Bottom() + 2; y++)
			for (int x = text.x - 2; x < text.Right() + 2; x++)
			{
				if ((y >= text.y && y < text.Bottom() && x >= text.x && x < text.Right()) ||
				    x < crop.x || x >= crop.Right() || y < crop.y || y >= crop.Bottom())
					continue;
				ring++;
				ring_bg_n += snap.At(x, y) == ring_bg;
			}
		int ink = 0;
		for (auto &r : ranked)
			ink += r.first;
		const int top2 = ranked[0].first + (ranked.size() > 1 ? ranked[1].first : 0);
		const int cells = text.w * text.h;
		if (!ring || ring_bg_n * 100 < ring * 60 || ink * 100 < cells * 2 || ink * 100 > cells * 60 || top2 * 100 < ink * 80)
			return false;
	}

	// OCR boxes can clip glyph edges: take in a column or row of ink.
	for (int pass = 0; pass < 2 && !box; pass++)
	{
		bool grew = false;
		auto col_has_ink = [&](int x) {
			for (int y = text.y; y < text.Bottom(); y++)
				if (is_ink(snap.At(x, y)))
					return true;
			return false;
		};
		auto row_has_ink = [&](int y) {
			for (int x = text.x; x < text.Right(); x++)
				if (is_ink(snap.At(x, y)))
					return true;
			return false;
		};
		if (text.x > crop.x && col_has_ink(text.x - 1))
		{
			text.x--;
			text.w++;
			grew = true;
		}
		if (text.Right() < crop.Right() && col_has_ink(text.Right()))
		{
			text.w++;
			grew = true;
		}
		if (text.y > crop.y && row_has_ink(text.y - 1))
		{
			text.y--;
			text.h++;
			bg.insert(bg.begin(), row_bg(text.y));
			grew = true;
		}
		if (text.Bottom() < crop.Bottom() && row_has_ink(text.Bottom()))
		{
			bg.push_back(row_bg(text.Bottom()));
			text.h++;
			grew = true;
		}
		if (!grew)
			break;
	}

	// Drop shadow (second colour down/right of the text) or outline (all round).
	enum { SH_NONE, SH_OFFSET, SH_OUTLINE } shadow = SH_NONE;
	int sx = 0, sy = 0;
	if (has_second)
	{
		auto fg_at = [&](int x, int y) {
			return x >= text.x && x < text.Right() && y >= text.y && y < text.Bottom() && snap.At(x, y) == fg;
		};
		// A shadow pixel always has text up-left of it; small dense glyphs put
		// text on its other side too, but far less often than with an outline.
		const int ox[3] = { dx, 0, dx }, oy[3] = { 0, dy, dy };
		int total = 0, off[3] = { 0, 0, 0 }, opp[3] = { 0, 0, 0 }, adjacent = 0;
		for (int y = text.y; y < text.Bottom(); y++)
			for (int x = text.x; x < text.Right(); x++)
			{
				if (snap.At(x, y) != second)
					continue;
				total++;
				for (int k = 0; k < 3; k++)
				{
					if (fg_at(x - ox[k], y - oy[k]))
						off[k]++;
					if (fg_at(x + ox[k], y + oy[k]))
						opp[k]++;
				}
				if (fg_at(x - dx, y) || fg_at(x + dx, y) || fg_at(x, y - dy) || fg_at(x, y + dy))
					adjacent++;
			}
		int best = 0;
		for (int k = 1; k < 3; k++)
			if (off[k] > off[best])
				best = k;
		if (total && off[best] * 100 >= total * 70 && off[best] >= 2 * opp[best])
		{
			shadow = SH_OFFSET;
			sx = ox[best];
			sy = oy[best];
		}
		else if (total && adjacent * 100 >= total * 60)
			shadow = SH_OUTLINE;
	}

	// Room to grow: the box's, or background columns to the right and
	// one-colour rows below.
	Rect area = text;
	std::vector<uint16> area_bg = bg;
	if (box)
	{
		area = box->room.Union(text).Intersect(crop);
		area_bg.assign(area.h, box->bg);
	}
	while (!box && area.Right() < crop.Right())
	{
		const int x = area.Right();
		bool ok = true;
		for (int i = 0; i < area.h && ok; i++)
			ok = snap.At(x, area.y + i) == area_bg[i];
		if (!ok)
			break;
		area.w++;
	}
	while (!box && area.Bottom() < crop.Bottom())
	{
		const int y = area.Bottom();
		const uint16 c = snap.At(area.x, y);
		bool ok = true;
		for (int x = area.x + 1; x < area.Right() && ok; x++)
			ok = snap.At(x, y) == c;
		if (!ok)
			break;
		area_bg.push_back(c);
		area.h++;
	}

	// The same gap on the right as the text had on its left (a box border
	// never gets touched, and right-to-left text lines up like the original).
	int margin = box ? std::min(text.x - area.x, 16 * dx) : 0;
	for (int x = text.x - 1; !box && x >= crop.x && margin < 16 * dx; x--, margin++)
	{
		bool ok = true;
		for (int i = 0; i < text.h && ok; i++)
			ok = snap.At(x, text.y + i) == bg[i];
		if (!ok)
			break;
	}
	area.w = std::max(text.w, area.w - margin);

	// Largest glyphs that fit, from the original's height down, spaced like
	// the original lines and shrinking together with them.
	const int max_w = area.Right() - text.x;
	int start = std::max(opt.min_px, line_h / dy);
	start = std::min(start, std::max(opt.min_px, 24));
	const int pitch0 = box ? box->line_pitch : 0;
	auto pitch_for = [&](int px) { return pitch0 > 0 ? std::max(1, (pitch0 * px + start / 2) / start) : 0; };

	// Ink starts where the original's did, not a font bearing away from it.
	TextMask m;
	int ox = text.x, oy = text.y;
	auto ink_origin = [](const TextMask &t, bool rtl, int &r0, int &c0) {
		r0 = 0;
		c0 = t.w;
		while (r0 < t.h && !std::any_of(&t.ink[(size_t)r0 * t.w], &t.ink[(size_t)r0 * t.w] + t.w, [](uint8 v) { return v != 0; }))
			r0++;
		for (int y = 0; y < t.h; y++)
			for (int x = 0; x < c0; x++)
				if (t.ink[(size_t)y * t.w + x])
					c0 = x;
		if (r0 >= t.h)
			r0 = 0;
		if (c0 >= t.w || rtl)
			c0 = 0;
	};
	auto place = [&]() {
		int r0, c0;
		ink_origin(m, opt.rtl, r0, c0);
		ox = std::max(area.x, text.x - c0);
		oy = std::max(area.y, text.y - r0);
	};
	bool fit = false;

	// A menu: one translated item per line, each where its original was,
	// one size for all, never wrapped.
	std::vector<std::string> items;
	if (box && box->list && box->lines.size() >= 2)
	{
		size_t from = 0;
		for (;;)
		{
			const size_t nl = translation.find('\n', from);
			items.push_back(translation.substr(from, nl == std::string::npos ? std::string::npos : nl - from));
			if (nl == std::string::npos)
				break;
			from = nl + 1;
		}
		if (items.size() != box->lines.size())
			items.clear();
	}
	bool listed = false;
	// Line masks placed one by one (frame coords of their top-left) become
	// one mask, clipped to the room.
	auto compose = [&](const std::vector<TextMask> &lm, const std::vector<int> &lx, const std::vector<int> &ly) {
		int x0 = INT32_MAX, y0 = INT32_MAX, x1 = INT32_MIN, y1 = INT32_MIN;
		for (size_t i = 0; i < lm.size(); i++)
		{
			x0 = std::min(x0, lx[i]);
			y0 = std::min(y0, ly[i]);
			x1 = std::max(x1, lx[i] + lm[i].w);
			y1 = std::max(y1, ly[i] + lm[i].h);
		}
		x0 = std::max(x0, area.x);
		y0 = std::max(y0, area.y);
		x1 = std::min(x1, area.Right());
		y1 = std::min(y1, area.Bottom());
		if (lm.empty() || x1 <= x0 || y1 <= y0)
			return false;
		m = TextMask();
		m.w = x1 - x0;
		m.h = y1 - y0;
		m.lines = (int)lm.size();
		m.line_h = m.h;
		m.ink.assign((size_t)m.w * m.h, 0);
		for (size_t i = 0; i < lm.size(); i++)
			for (int y = 0; y < lm[i].h; y++)
				for (int x = 0; x < lm[i].w; x++)
				{
					const int ty = ly[i] - y0 + y, tx = lx[i] - x0 + x;
					if (lm[i].ink[(size_t)y * lm[i].w + x] && ty >= 0 && ty < m.h && tx >= 0 && tx < m.w)
						m.ink[(size_t)ty * m.w + tx] = 1;
				}
		ox = x0;
		oy = y0;
		return true;
	};

	// Columns (text set top to bottom, right to left): each line of the
	// translation is turned to run down a column, so the layout and any
	// cursor stay where the game has them. A menu gets an item per column.
	if (box && box->vertical && !box->lines.empty())
	{
		const std::vector<Rect> &cols = box->lines;
		const int pitch = box->line_pitch > 0 ? box->line_pitch : cols[0].w + 2 * dx;
		for (int px = start; px >= opt.min_px && !listed; px--)
		{
			std::vector<TextMask> lm;
			std::vector<int> lx, ly;
			bool ok = true;
			auto place = [&](const TextMask &turned, int center_x, int top) {
				int ix0, iy0, ix1, iy1;
				if (!InkBounds(turned, ix0, iy0, ix1, iy1))
					return;
				if (cols.size() > 1 && ix1 - ix0 + 1 > pitch)
					ok = false;   // too thick for the spacing between columns
				lm.push_back(turned);
				lx.push_back(center_x - (ix0 + ix1 + 1) / 2);
				ly.push_back(top - iy0);
			};
			if (!items.empty())
			{
				for (size_t i = 0; i < items.size() && ok; i++)
				{
					TextMask t;
					if (!raster(items[i], px, area.Bottom() - cols[i].y, dy, dx, opt.rtl, 0, t) || t.lines != 1)
						ok = false;
					else
						place(RotateCW(t), cols[i].x + cols[i].w / 2, cols[i].y);
				}
			}
			else
			{
				TextMask t;
				if (!raster(translation, px, area.Bottom() - text.y, dy, dx, opt.rtl, 0, t))
					return false;
				for (int k = 0; k < t.lines && ok; k++)
				{
					TextMask one;
					one.w = t.w;
					one.h = std::min(t.line_h, t.h - k * t.line_h);
					one.lines = 1;
					one.line_h = one.h;
					if (one.h <= 0)
						break;
					one.ink.assign(t.ink.begin() + (size_t)k * t.line_h * t.w, t.ink.begin() + (size_t)(k * t.line_h + one.h) * t.w);
					const size_t n = cols.size();
					const int cx = k < (int)n ? cols[k].x + cols[k].w / 2 : cols[n - 1].x + cols[n - 1].w / 2 - pitch * (k - (int)n + 1);
					const int top = k < (int)n ? cols[k].y : cols[n - 1].y;
					if (cx - pitch / 2 < area.x)
						ok = false;   // more lines than columns fit: smaller
					else
						place(RotateCW(one), cx, top);
				}
			}
			if (ok && compose(lm, lx, ly))
				listed = fit = true;
		}
	}

	for (int px = start; !items.empty() && !(box && box->vertical) && px >= opt.min_px && !listed; px--)
	{
		std::vector<TextMask> lm(items.size());
		std::vector<int> lx(items.size()), ly(items.size());
		bool all = true;
		for (size_t i = 0; i < items.size() && all; i++)
		{
			const Rect &L = box->lines[i];
			if (!raster(items[i], px, area.Right() - L.x, dx, dy, opt.rtl, 0, lm[i]) || lm[i].lines != 1)
			{
				all = false;
				break;
			}
			int r0, c0;
			ink_origin(lm[i], opt.rtl, r0, c0);
			lx[i] = std::max(area.x, L.x - c0);
			ly[i] = std::max(area.y, L.y - r0);
			const int limit = i + 1 < items.size() ? box->lines[i + 1].y : area.Bottom();
			all = ly[i] + r0 + (lm[i].h - r0) <= std::max(limit + r0, area.Bottom()) && lx[i] + lm[i].w <= area.Right();
		}
		if (all && compose(lm, lx, ly))
			listed = fit = true;
	}

	for (int px = start; !listed && px >= opt.min_px; px--)
	{
		if (!raster(translation, px, max_w, dx, dy, opt.rtl, pitch_for(px), m))
			return false;
		place();
		if (oy + m.h <= area.Bottom())
		{
			fit = true;
			break;
		}
	}
	if (!fit)
	{
		if (!raster(translation, opt.min_px, max_w, dx, dy, opt.rtl, pitch_for(opt.min_px), m))
			return false;
		place();
	}
	auto in_marker = [&](int x, int y) {
		if (box)
			for (const Rect &mk : box->markers)
				if (x >= mk.x && x < mk.Right() && y >= mk.y && y < mk.Bottom())
					return true;
		return false;
	};
	if (m.w <= 0 || m.h <= 0 || m.line_h <= 0 || m.lines <= 0)
		return false;

	const int max_h = area.Bottom() - oy;
	const int per_page = fit ? m.lines : std::max(1, max_h / m.line_h);
	const int pages = (m.lines + per_page - 1) / per_page;
	const int page_h = std::min(m.h, per_page * m.line_h);
	Rect paint = text.Union({ ox, oy, std::min(m.w, area.Right() - ox), std::min(page_h, max_h) });
	paint = paint.Intersect(area);

	out = Replacement();
	out.geo = snap.geo;
	out.probe = text;
	out.probe_hash = HashPixels(snap.Ptr(text.x, text.y), crop.w, text.w, text.h);
	if (box)
		for (const Rect &L : box->lines)
		{
			const Rect l = L.Intersect(crop);
			out.probes.push_back(l);
			out.probe_hashes.push_back(HashPixels(snap.Ptr(l.x, l.y), crop.w, l.w, l.h));
		}
	out.page_frames = opt.page_frames;
	out.translation = translation;

	// Outside the original text the paint covered plain background; text
	// arriving there (more of a sentence, a new line) has to drop us. Only
	// what was background then is checked.
	auto keep = [&](int y, int x0, int x1, uint16 c) {
		for (int x = x0; x < x1;)
		{
			while (x < x1 && (snap.At(x, y) != c || in_marker(x, y)))
				x++;
			const int run = x;
			while (x < x1 && snap.At(x, y) == c && !in_marker(x, y))
				x++;
			if (x > run)
				out.keep_bg.push_back({ y, run, x, c });
		}
	};
	for (int y = paint.y; y < paint.Bottom(); y++)
	{
		const uint16 c = area_bg[y - area.y];
		if (y < text.y || y >= text.Bottom())
			keep(y, paint.x, paint.Right(), c);
		else if (paint.Right() > text.Right())
			keep(y, text.Right(), paint.Right(), c);
	}

	for (int p = 0; p < pages; p++)
	{
		const int row0 = p * per_page * m.line_h;
		const int row1 = std::min(m.h, row0 + per_page * m.line_h);
		auto ink = [&](int mx, int my) -> bool {
			my += row0;
			if (mx < 0 || mx >= m.w || my < row0 || my >= row1)
				return false;
			return m.ink[(size_t)my * m.w + mx] != 0;
		};

		Page pg;
		pg.area = paint;
		pg.color.assign((size_t)paint.w * paint.h, 0);
		pg.on.assign((size_t)paint.w * paint.h, 0);
		for (int y = paint.y; y < paint.Bottom(); y++)
		{
			const uint16 b = area_bg[y - area.y];
			for (int x = paint.x; x < paint.Right(); x++)
			{
				if (in_marker(x, y))
					continue;   // a cursor or arrow stays the game's
				const size_t i = (size_t)(y - paint.y) * paint.w + (x - paint.x);
				const int mx = x - ox, my = y - oy;
				uint16 c = b;
				if (ink(mx, my))
					c = fg;
				else if (shadow == SH_OFFSET && ink(mx - sx, my - sy))
					c = second;
				else if (shadow == SH_OUTLINE &&
				         (ink(mx - dx, my) || ink(mx + dx, my) || ink(mx, my - dy) || ink(mx, my + dy) ||
				          ink(mx - dx, my - dy) || ink(mx + dx, my - dy) || ink(mx - dx, my + dy) || ink(mx + dx, my + dy)))
					c = second;
				if (c != snap.At(x, y))
				{
					pg.color[i] = c;
					pg.on[i] = 1;
				}
			}
		}
		out.pages.push_back(std::move(pg));
	}
	return true;
}

Rect SnapToText(const Snapshot &snap, const Rect &rough)
{
	const Rect crop = snap.geo.crop;
	Rect r = { rough.x - 3 * snap.geo.dx, rough.y - 3 * snap.geo.dy, rough.w + 6 * snap.geo.dx, rough.h + 6 * snap.geo.dy };
	r = r.Intersect(crop);
	if (r.Empty())
		return r;
	int x0 = r.Right(), y0 = r.Bottom(), x1 = r.x - 1, y1 = r.y - 1;
	const uint16 ring = RingMode(snap, r);
	for (int y = r.y; y < r.Bottom(); y++)
	{
		const uint16 edge = snap.At(r.x, y);
		const uint16 b = edge == snap.At(r.Right() - 1, y) ? edge : ring;
		for (int x = r.x; x < r.Right(); x++)
			if (snap.At(x, y) != b)
			{
				x0 = std::min(x0, x);
				x1 = std::max(x1, x);
				y0 = std::min(y0, y);
				y1 = std::max(y1, y);
			}
	}
	if (x1 < x0 || y1 < y0)
		return rough.Intersect(crop);
	return { x0, y0, x1 - x0 + 1, y1 - y0 + 1 };
}

void Overlay::Clear()
{
	Restore();
	active.clear();
	{
		std::lock_guard<std::mutex> lock(pending_lock);
		pending.clear();
	}
	ResetGrid(Geometry());
	scan_requested = false;
}

void Overlay::AddResults(std::vector<Replacement> &&r)
{
	std::lock_guard<std::mutex> lock(pending_lock);
	for (auto &x : r)
		pending.push_back(std::move(x));
}

void Overlay::ResetGrid(const Geometry &g)
{
	geo = g;
	cw = 16 * g.dx;
	ch = 16 * g.dy;
	cols = g.crop.w > 0 ? (g.crop.w + cw - 1) / cw : 0;
	rows = g.crop.h > 0 ? (g.crop.h + ch - 1) / ch : 0;
	const size_t n = (size_t)cols * rows;
	cell_now.assign(n, 0);
	cell_prev.assign(n, 0);
	cell_scanned.assign(n, 0);
	cell_history.assign(n, 0);
}

void Overlay::UpdateGrid(const uint16 *screen, int pitch)
{
	std::swap(cell_prev, cell_now);
	const Rect &c = geo.crop;
	for (int r = 0; r < rows; r++)
	{
		const int y0 = c.y + r * ch;
		const int hh = std::min(ch, c.Bottom() - y0);
		for (int k = 0; k < cols; k++)
		{
			const int x0 = c.x + k * cw;
			const int ww = std::min(cw, c.Right() - x0);
			const size_t i = (size_t)r * cols + k;
			cell_now[i] = HashPixels(screen + (size_t)y0 * pitch + x0, pitch, ww, hh);
			cell_history[i] = (cell_history[i] << 1) | (cell_now[i] != cell_prev[i] ? 1u : 0u);
		}
	}
}

bool Overlay::TrySubmit(const uint16 *screen, int pitch, bool forced)
{
	if (!submit || geo.crop.Empty())
		return false;

	Rect dirty;
	if (forced)
		dirty = geo.crop;
	else
	{
		if (frame_no - last_submit < (uint64)min_interval)
			return false;
		const uint32 settle_mask = (1u << kSettleFrames) - 1;
		bool any = false;
		for (int r = 0; r < rows; r++)
			for (int k = 0; k < cols; k++)
			{
				const size_t i = (size_t)r * cols + k;
				if (cell_now[i] == cell_scanned[i] || PopCount(cell_history[i]) >= kAnimatedChanges)
					continue;
				if (cell_history[i] & settle_mask)
					return false;   // still changing
				any = true;
				dirty = dirty.Union({ geo.crop.x + k * cw, geo.crop.y + r * ch, cw, ch });
			}
		if (!any)
			return false;
		dirty = dirty.Intersect(geo.crop);
	}

	if (ready && !ready())
		return false;

	Snapshot s;
	s.geo = geo;
	s.dirty = dirty;
	s.forced = forced;
	s.serial = ++serial;
	s.px.resize((size_t)geo.crop.w * geo.crop.h);
	for (int y = 0; y < geo.crop.h; y++)
		memcpy(&s.px[(size_t)y * geo.crop.w], screen + (size_t)(geo.crop.y + y) * pitch + geo.crop.x,
		       geo.crop.w * sizeof(uint16));
	if (!submit(s))
		return false;

	cell_scanned = cell_now;
	last_submit = frame_no;
	return true;
}

static bool StillThere(const Replacement &r, const uint16 *screen, int pitch)
{
	if (r.probes.empty())
	{
		if (HashPixels(screen + (size_t)r.probe.y * pitch + r.probe.x, pitch, r.probe.w, r.probe.h) != r.probe_hash)
			return false;
	}
	else
		for (size_t i = 0; i < r.probes.size(); i++)
		{
			const Rect &p = r.probes[i];
			if (HashPixels(screen + (size_t)p.y * pitch + p.x, pitch, p.w, p.h) != r.probe_hashes[i])
				return false;
		}
	for (const BgRun &run : r.keep_bg)
	{
		const uint16 *p = screen + (size_t)run.y * pitch;
		for (int x = run.x0; x < run.x1; x++)
			if (p[x] != run.c)
				return false;
	}
	return true;
}

void Overlay::TakePending(const uint16 *screen, int pitch)
{
	std::vector<Replacement> in;
	{
		std::lock_guard<std::mutex> lock(pending_lock);
		in.swap(pending);
	}
	for (auto &r : in)
	{
		if (r.geo != geo || r.pages.empty() || !StillThere(r, screen, pitch))
			continue;
		const Rect area = r.pages[0].area;
		active.erase(std::remove_if(active.begin(), active.end(), [&](const Active &a) {
			return a.r.probe.Intersects(r.probe) || a.r.pages[0].area.Intersects(area);
		}), active.end());
		Active a;
		a.r = std::move(r);
		active.push_back(std::move(a));
	}
}

void Overlay::Validate(const uint16 *screen, int pitch)
{
	active.erase(std::remove_if(active.begin(), active.end(), [&](const Active &a) {
		return !StillThere(a.r, screen, pitch);
	}), active.end());
}

void Overlay::Paint(uint16 *screen, int pitch)
{
	for (auto &a : active)
	{
		const size_t n = a.r.pages.size();
		const Page &pg = a.r.pages[n > 1 ? (size_t)((frame_no / (uint64)std::max(1, a.r.page_frames)) % n) : 0];
		const Rect &ar = pg.area;
		a.clean.resize((size_t)ar.w * ar.h);
		for (int y = 0; y < ar.h; y++)
		{
			uint16 *line = screen + (size_t)(ar.y + y) * pitch + ar.x;
			memcpy(&a.clean[(size_t)y * ar.w], line, ar.w * sizeof(uint16));
			const uint16 *color = &pg.color[(size_t)y * ar.w];
			const uint8 *on = &pg.on[(size_t)y * ar.w];
			for (int x = 0; x < ar.w; x++)
				if (on[x])
					line[x] = color[x];
		}
		a.painted = ar;
		a.is_painted = true;
	}
}

void Overlay::Restore()
{
	if (!GFX.Screen)
		return;
	for (auto it = active.rbegin(); it != active.rend(); ++it)
	{
		if (!it->is_painted)
			continue;
		const Rect &ar = it->painted;
		for (int y = 0; y < ar.h; y++)
			memcpy(GFX.Screen + (size_t)(ar.y + y) * GFX.RealPPL + ar.x, &it->clean[(size_t)y * ar.w], ar.w * sizeof(uint16));
		it->is_painted = false;
	}
}

void Overlay::OnFrame(uint16 *screen, int pitch, int w, int h)
{
	const Geometry g = CurrentGeometry(w, h);
	if (g != geo)
	{
		active.clear();
		ResetGrid(g);
	}
	frame_no++;
	for (auto &a : active)
		a.is_painted = false;   // the frame was drawn afresh

	TakePending(screen, pitch);
	Validate(screen, pitch);

	// Fast-forward and rewind race through text: what is still on screen
	// stays translated, but nothing new is watched for or scanned.
	if (!Settings.TurboMode && !Settings.Rewinding)
	{
		if (auto_scan)
			UpdateGrid(screen, pitch);
		if (scan_requested)
		{
			if (TrySubmit(screen, pitch, true))
				scan_requested = false;
		}
		else if (auto_scan)
			TrySubmit(screen, pitch, false);
	}

	if (!peek)
		Paint(screen, pitch);
}

void Overlay::Recomposite()
{
	if (!GFX.Screen || IPPU.RenderedScreenWidth <= 0 || IPPU.RenderedScreenHeight <= 0)
		return;
	Restore();
	const Geometry g = CurrentGeometry(IPPU.RenderedScreenWidth, IPPU.RenderedScreenHeight);
	if (g != geo)
	{
		active.clear();
		ResetGrid(g);
	}
	TakePending(GFX.Screen, GFX.RealPPL);
	Validate(GFX.Screen, GFX.RealPPL);
	if (!peek)
		Paint(GFX.Screen, GFX.RealPPL);
}

void Overlay::ScanPaused()
{
	if (!GFX.Screen || IPPU.RenderedScreenWidth <= 0 || IPPU.RenderedScreenHeight <= 0)
		return;
	if (Settings.TurboMode || Settings.Rewinding)
	{
		scan_requested = true;   // once the race is over
		return;
	}
	Restore();
	const Geometry g = CurrentGeometry(IPPU.RenderedScreenWidth, IPPU.RenderedScreenHeight);
	if (g != geo)
	{
		active.clear();
		ResetGrid(g);
	}
	if (!TrySubmit(GFX.Screen, GFX.RealPPL, true))
		scan_requested = true;
	if (!peek)
		Paint(GFX.Screen, GFX.RealPPL);
}

Overlay &TheOverlay()
{
	static Overlay overlay;
	return overlay;
}

static void FrameHook(uint16 *screen, int pitch, int w, int h)
{
	TheOverlay().OnFrame(screen, pitch, w, h);
}

void Install(bool on)
{
	S9xTranslateHook = on ? FrameHook : NULL;
}

}
