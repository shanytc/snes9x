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
#include <unordered_set>

namespace S9xTr
{

namespace
{
// Frames a changed cell must stay still before its text counts as settled
// (typewriter text pauses at commas; scanning mid-sentence wastes a pass).
// A game that pauses longer between words or lines teaches its own (up to
// 1 s, kept 30 s after it last showed).
constexpr int kSettleFrames = 20;
constexpr int kMaxSettleFrames = 60;
constexpr int kForgetSettleFrames = 1800;
// Changes in the last 32 frames that make a cell animation, not text.
constexpr int kAnimatedChanges = 8;
// Longest wait for something changing beside new text to stop (2 s), and
// for the rest of a screen being drawn (1 s: past that it's motion).
constexpr int kMaxHoldFrames = 120;
constexpr int kDrawingFrames = 60;
// A cell moving fast again this soon after it stopped is drifting (clouds,
// water stop and go) and stays moving this long after: text stays put.
constexpr int kRecurFrames = 120;
// Changes in a row back to pictures it showed before that make a cell a
// blinking mark: a text cell back to empty once (the box cleared) is not one.
constexpr int kBlinkRepeats = 3;
// A mark goes round within this; a cell back to a picture after longer (the same
// glyph there on the next page, the box cleared between) doesn't count.
constexpr int kBlinkGapFrames = 90;
// Scan Game: what changes within this of the reader reading is what it drew.
constexpr int kDrawnFrames = 30;

int PopCount(uint64 v)
{
	v = v - ((v >> 1) & 0x5555555555555555ull);
	v = (v & 0x3333333333333333ull) + ((v >> 2) & 0x3333333333333333ull);
	v = (v + (v >> 4)) & 0x0F0F0F0F0F0F0F0Full;
	return (int)((v * 0x0101010101010101ull) >> 56);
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

// The picture's shape: which pixels match their left and upper neighbours.
// Palette animation (a pulsing highlight, flashing, a fade) only recolours.
uint64 HashPixels(const uint16 *p, int pitch, int w, int h)
{
	// Four pixels a step: a lane's top bit says it differs from its neighbour.
	const uint64 lo = 0x7FFF7FFF7FFF7FFFull, hi = 0x8000800080008000ull;
	auto differs = [&](uint64 d) { return (((d & lo) + lo) | d) & hi; };
	uint64 hsh = 0xcbf29ce484222325ull ^ ((uint64)(uint32)w << 32) ^ (uint32)h;
	for (int y = 0; y < h; y++, p += pitch)
	{
		const uint16 *up = y ? p - pitch : p;
		uint64 prev = p[0];
		int x = 0;
		for (; x + 4 <= w; x += 4)
		{
			uint64 a, u;
			memcpy(&a, p + x, sizeof a);
			memcpy(&u, up + x, sizeof u);
			const uint64 l = (a << 16) | prev;   // each one's left neighbour
			prev = p[x + 3];
			hsh = (hsh ^ differs(a ^ l) ^ (differs(a ^ u) >> 1)) * 0x100000001b3ull;
			hsh ^= hsh >> 32;
		}
		for (; x < w; x++)
			hsh = (hsh ^ (uint64)((p[x] != (x ? p[x - 1] : p[x])) << 1 | (p[x] != up[x]))) * 0x100000001b3ull;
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

// A colour's hue in twelve steps, or 12 for greys (black and white too).
static int Hue(uint16 v)
{
	const int r = (v >> 11) * 255 / 31, g = ((v >> 5) & 63) * 255 / 63, b = (v & 31) * 255 / 31;
	const int mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b)), c = mx - mn;
	if (c < 32)
		return 12;
	int h;   // degrees
	if (mx == r)
		h = 60 * (g - b) / c;
	else if (mx == g)
		h = 120 + 60 * (b - r) / c;
	else
		h = 240 + 60 * (r - g) / c;
	return ((h + 360) % 360) / 30;
}

std::vector<TextBox> FindTextBoxes(const Snapshot &snap)
{
	std::vector<TextBox> out;
	const Rect &c = snap.geo.crop;
	const int W = c.w, H = c.h, dx = snap.geo.dx, dy = snap.geo.dy;
	if (W <= 0 || H <= 0 || (int)snap.px.size() < W * H)
		return out;
	const uint16 *px = snap.px.data();
	std::vector<Rect> blinks;
	for (const Rect &b : snap.blinks)
		blinks.push_back({ b.x - c.x, b.y - c.y, b.w, b.h });

	auto luma = [](uint16 v) {
		return (((v >> 11) * 255 / 31) * 299 + (((v >> 5) & 63) * 255 / 63) * 587 + ((v & 31) * 255 / 31) * 114) / 1000;
	};

	// A gradient drawn a scanline at a time (HDMA on the backdrop, the fixed
	// colour or a palette) gives a box's fill a new colour every row: two rows
	// of near colours whose long runs lie over each other are one fill there.
	std::unordered_set<uint64> stripe;   // row << 32 | colour above << 16 | colour below
	{
		struct Run { int x0, x1; uint16 c; };
		const int min_run = 8 * dx;
		auto runs_of = [&](int y, std::vector<Run> &out) {
			out.clear();
			const uint16 *row = px + (size_t)y * W;
			for (int x = 0; x < W;)
			{
				int e = x + 1;
				while (e < W && row[e] == row[x])
					e++;
				if (e - x >= min_run)
					out.push_back({ x, e, row[x] });
				x = e;
			}
		};
		auto near_hue = [](int a, int b) { return a == b || (a < 12 && b < 12 && (abs(a - b) == 1 || abs(a - b) == 11)); };
		std::vector<Run> above, below;
		runs_of(0, above);
		for (int y = 0; y + 1 < H; y++)
		{
			runs_of(y + 1, below);
			size_t j = 0;
			for (const Run &a : above)
			{
				while (j < below.size() && below[j].x1 <= a.x0)
					j++;
				for (size_t k = j; k < below.size() && below[k].x0 < a.x1; k++)
				{
					const Run &b = below[k];
					if (a.c != b.c && std::min(a.x1, b.x1) - std::max(a.x0, b.x0) >= min_run && near_hue(Hue(a.c), Hue(b.c)) &&
					    abs(luma(a.c) - luma(b.c)) <= 24)
						stripe.insert(((uint64)y << 32) | ((uint64)a.c << 16) | b.c);
				}
			}
			above.swap(below);
		}
	}

	// Areas of one fill (4-connected): a box's fill is one, the glyphs on it
	// only make holes.
	struct Comp
	{
		uint16 color;
		int n, x0, y0, x1, y1;
		bool joined;
		bool ink;          // no plain fill: everything but the ink colour counts as it
		uint16 ink_color;
		bool striped;      // the fill's colour changes row by row
	};
	std::vector<int> label((size_t)W * H, -1);
	std::vector<Comp> comps;
	std::vector<int> stack;
	for (int i = 0; i < W * H; i++)
	{
		if (label[i] >= 0)
			continue;
		const int id = (int)comps.size();
		Comp cp = { px[i], 0, W, H, -1, -1, false, false, 0, false };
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
			{
				if (k < 0 || label[k] >= 0)
					continue;
				bool same = px[k] == px[q];
				if (!same && (k == q - W || k == q + W))
				{
					const int top = k < q ? y - 1 : y;
					const uint16 a = k < q ? px[k] : px[q], b = k < q ? px[q] : px[k];
					same = stripe.count(((uint64)top << 32) | ((uint64)a << 16) | b) != 0;
					cp.striped |= same;
				}
				if (same)
				{
					label[k] = id;
					stack.push_back(k);
				}
			}
		}
		comps.push_back(cp);
	}

	// Glyphs that fill a narrow box from wall to wall (a scroll title, a
	// button) cut its fill into pieces at strokes running across it. Along
	// the box, strips holding some of that fill still belong to it, and a few
	// strips of glyph alone between them, whatever colours the glyphs use;
	// its frame, or the open screen past it, ends it.
	for (size_t id = 0; id < comps.size(); id++)
	{
		Comp &k = comps[id];
		if (k.x1 < 0 || k.striped)
			continue;
		const int kw = k.x1 - k.x0 + 1, kh = k.y1 - k.y0 + 1;
		for (int vert = 1; vert >= 0; vert--)
		{
			// Across the box (its thickness) and along it.
			const int da = vert ? dx : dy, dl = vert ? dy : dx;
			const int a0 = vert ? k.x0 : k.y0, a1 = vert ? k.x1 : k.y1;
			const int l0 = vert ? k.y0 : k.x0, l1 = vert ? k.y1 : k.x1;
			const int amax = vert ? W - 1 : H - 1, lmax = vert ? H - 1 : W - 1;
			const int thick = vert ? kw : kh, length = vert ? kh : kw;
			if (thick < 4 * da || thick > 24 * da || length < 8 * dl || a0 == 0 || a1 == amax)
				continue;
			auto at = [&](int l, int a) { return vert ? l * W + a : a * W + l; };
			// Walled in on both long sides by a frame: a straight line of one
			// colour each (not more of its fill, nor the edges of art).
			std::unordered_map<uint16, int> side0, side1;
			for (int l = l0; l <= l1; l++)
			{
				side0[px[at(l, a0 - 1)]]++;
				side1[px[at(l, a1 + 1)]]++;
			}
			auto mode = [](const std::unordered_map<uint16, int> &m) {
				uint16 c = 0;
				int n = -1;
				for (auto &kv : m)
					if (kv.second > n || (kv.second == n && kv.first < c))
					{
						c = kv.first;
						n = kv.second;
					}
				return c;
			};
			const uint16 wall0 = mode(side0), wall1 = mode(side1);
			int walled = 0;
			for (int l = l0; l <= l1; l++)
				walled += px[at(l, a0 - 1)] == wall0 && px[at(l, a1 + 1)] == wall1;
			if (wall0 == k.color || wall1 == k.color || walled * 5 < length * 4)
				continue;
			auto strip_kind = [&](int l) {   // 2: holds fill, 1: glyph alone, 0: past its frame
				if (px[at(l, a0 - 1)] != wall0 || px[at(l, a1 + 1)] != wall1)
					return 0;
				bool fill = false;
				for (int a = a0; a <= a1; a++)
				{
					const int i = at(l, a);
					if (px[i] != k.color)
						continue;
					const Comp &o = comps[label[i]];
					if ((vert ? o.x0 : o.y0) < a0 || (vert ? o.x1 : o.y1) > a1)
						return 0;
					fill = true;
				}
				return fill ? 2 : 1;
			};
			auto grow = [&](int from, int step) {
				int last = from - step, bare = 0;
				for (int l = from; l >= 0 && l <= lmax; l += step)
				{
					const int kind = strip_kind(l);
					if (kind == 0 || (kind == 1 && ++bare > 3 * dl))
						break;
					if (kind == 2)
					{
						last = l;
						bare = 0;
					}
				}
				return last;
			};
			const int n1 = grow(l1 + 1, 1), n0 = grow(l0 - 1, -1);
			if (n1 <= l1 && n0 >= l0)
				continue;
			const int g0 = std::min(l0, n0), g1 = std::max(l1, n1);
			// Pieces of its fill in the new strips join it.
			std::vector<int> eaten;
			for (int l = g0; l <= g1; l++)
			{
				if (l >= l0 && l <= l1)
					continue;
				for (int a = a0; a <= a1; a++)
				{
					const int i = at(l, a);
					const int lb = label[i];
					if (lb == (int)id || px[i] != k.color || std::find(eaten.begin(), eaten.end(), lb) != eaten.end())
						continue;
					const Comp &o = comps[lb];
					const int oa0 = vert ? o.x0 : o.y0, oa1 = vert ? o.x1 : o.y1;
					const int ol0 = vert ? o.y0 : o.x0, ol1 = vert ? o.y1 : o.x1;
					if (oa0 >= a0 && oa1 <= a1 && ol0 >= g0 && ol1 <= g1)
						eaten.push_back(lb);
				}
			}
			for (int lb : eaten)
			{
				Comp &o = comps[lb];
				for (int y = o.y0; y <= o.y1; y++)
					for (int x = o.x0; x <= o.x1; x++)
						if (label[y * W + x] == lb)
							label[y * W + x] = (int)id;
				k.n += o.n;
				o.x1 = -1;   // now part of this box
			}
			if (vert)
			{
				k.y0 = g0;
				k.y1 = g1;
			}
			else
			{
				k.x0 = g0;
				k.x1 = g1;
			}
			k.joined = true;
			break;
		}
	}

	// Text with no plain fill behind it (a see-through window over a picture,
	// a gradient): glyph-sized pieces of one colour that stand out from all
	// around them, close together, make a box of their own whose "fill" is
	// every other colour.
	{
		struct Ink
		{
			uint16 color;
			int n, x0, y0, x1, y1;
			int ring, darker, brighter;   // neighbours, and how many contrast
		};
		std::vector<int> ilab((size_t)W * H, -1);
		std::vector<Ink> inks;
		for (int i = 0; i < W * H; i++)
		{
			if (ilab[i] >= 0)
				continue;
			const int id = (int)inks.size();
			Ink k = { px[i], 0, W, H, -1, -1, 0, 0, 0 };
			ilab[i] = id;
			stack.push_back(i);
			while (!stack.empty())
			{
				const int q = stack.back();
				stack.pop_back();
				const int x = q % W, y = q / W;
				k.n++;
				k.x0 = std::min(k.x0, x);
				k.x1 = std::max(k.x1, x);
				k.y0 = std::min(k.y0, y);
				k.y1 = std::max(k.y1, y);
				for (int oy = -1; oy <= 1; oy++)
					for (int ox = -1; ox <= 1; ox++)
					{
						const int nx = x + ox, ny = y + oy;
						if (nx < 0 || nx >= W || ny < 0 || ny >= H)
							continue;
						const int r = ny * W + nx;
						if (ilab[r] < 0 && px[r] == k.color)
						{
							ilab[r] = id;
							stack.push_back(r);
						}
					}
			}
			inks.push_back(k);
		}
		std::vector<uint8> lum((size_t)W * H);
		for (int i = 0; i < W * H; i++)
			lum[i] = (uint8)luma(px[i]);
		for (int y = 0; y < H; y++)
			for (int x = 0; x < W; x++)
			{
				const int i = y * W + x;
				Ink &k = inks[ilab[i]];
				const int nb[4] = { x > 0 ? i - 1 : -1, x < W - 1 ? i + 1 : -1, y > 0 ? i - W : -1, y < H - 1 ? i + W : -1 };
				for (int r : nb)
					if (r >= 0 && ilab[r] != ilab[i])
					{
						k.ring++;
						k.darker += lum[r] + 48 <= lum[i];
						k.brighter += lum[r] >= lum[i] + 48;
					}
			}
		auto stands_out = [&](const Ink &k) { return k.ring && (k.darker * 100 >= k.ring * 85 || k.brighter * 100 >= k.ring * 85); };
		// Whole glyphs or big strokes start a cluster (a picture's lights are dots).
		std::vector<int> cand;
		for (size_t l = 0; l < inks.size(); l++)
		{
			const Ink &k = inks[l];
			const int kw = k.x1 - k.x0 + 1, kh = k.y1 - k.y0 + 1;
			if (k.n >= 3 * dx * dy && std::max(kw, kh) >= 5 * std::max(dx, dy) && kw <= 24 * dx && kh <= 24 * dy && stands_out(k))
				cand.push_back((int)l);
		}
		std::vector<int> parent(cand.size());
		for (size_t a = 0; a < cand.size(); a++)
			parent[a] = (int)a;
		auto root = [&](int a) {
			while (parent[a] != a)
				a = parent[a] = parent[parent[a]];
			return a;
		};
		for (size_t a = 0; a < cand.size(); a++)
			for (size_t b = a + 1; b < cand.size(); b++)
			{
				const Ink &p = inks[cand[a]], &q = inks[cand[b]];
				if (p.color != q.color)
					continue;
				const int gx = std::max(p.x0, q.x0) - std::min(p.x1, q.x1) - 1;
				const int gy = std::max(p.y0, q.y0) - std::min(p.y1, q.y1) - 1;
				const int size = std::max(std::max(p.x1 - p.x0, p.y1 - p.y0), std::max(q.x1 - q.x0, q.y1 - q.y0)) + 1;
				if (std::max(gx, gy) <= size + size / 4)   // the next glyph, or the next line
					parent[root((int)a)] = root((int)b);
			}
		std::unordered_map<int, Comp> clusters;
		std::unordered_map<int, int> members;
		for (size_t a = 0; a < cand.size(); a++)
		{
			const Ink &k = inks[cand[a]];
			const int r = root((int)a);
			auto it = clusters.find(r);
			if (it == clusters.end())
				clusters[r] = { 0, 0, k.x0, k.y0, k.x1, k.y1, false, true, k.color, false };
			else
			{
				Comp &v = it->second;
				v.x0 = std::min(v.x0, k.x0);
				v.y0 = std::min(v.y0, k.y0);
				v.x1 = std::max(v.x1, k.x1);
				v.y1 = std::max(v.y1, k.y1);
			}
			members[r]++;
		}
		// One line can fall apart at a wide gap (glyphs drawn as thin outline
		// strokes): clusters of one colour side by side in a band, no further
		// apart than the band is thick, are one.
		std::vector<std::pair<Comp, int>> cl;
		for (auto &kv : clusters)
			cl.push_back({ kv.second, members[kv.first] });
		std::sort(cl.begin(), cl.end(), [](const std::pair<Comp, int> &a, const std::pair<Comp, int> &b) {
			return a.first.y0 != b.first.y0 ? a.first.y0 < b.first.y0 : a.first.x0 < b.first.x0;
		});
		for (bool merged = true; merged;)
		{
			merged = false;
			for (size_t i = 0; i < cl.size() && !merged; i++)
				for (size_t j = i + 1; j < cl.size() && !merged; j++)
				{
					Comp &a = cl[i].first;
					const Comp &b = cl[j].first;
					if (a.ink_color != b.ink_color)
						continue;
					const int ah = a.y1 - a.y0 + 1, bh = b.y1 - b.y0 + 1, aw = a.x1 - a.x0 + 1, bw = b.x1 - b.x0 + 1;
					const int oy = std::min(a.y1, b.y1) - std::max(a.y0, b.y0) + 1, ox = std::min(a.x1, b.x1) - std::max(a.x0, b.x0) + 1;
					const int gx = std::max(a.x0, b.x0) - std::min(a.x1, b.x1) - 1, gy = std::max(a.y0, b.y0) - std::min(a.y1, b.y1) - 1;
					const bool row = oy * 10 >= std::min(ah, bh) * 7 && gx <= std::max(ah, bh);
					const bool col = ox * 10 >= std::min(aw, bw) * 7 && gy <= std::max(aw, bw);
					if (!row && !col)
						continue;
					a.x0 = std::min(a.x0, b.x0);
					a.y0 = std::min(a.y0, b.y0);
					a.x1 = std::max(a.x1, b.x1);
					a.y1 = std::max(a.y1, b.y1);
					cl[i].second += cl[j].second;
					cl.erase(cl.begin() + j);
					merged = true;
				}
		}
		std::vector<Comp> found;
		for (auto &ck : cl)
		{
			if (ck.second < 3)
				continue;
			Comp v = ck.first;
			v.x0 = std::max(0, v.x0 - 4 * dx);
			v.y0 = std::max(0, v.y0 - 4 * dy);
			v.x1 = std::min(W - 1, v.x1 + 4 * dx);
			v.y1 = std::min(H - 1, v.y1 + 4 * dy);
			// Its "fill" colour, for the layout: the commonest one at its edge.
			std::unordered_map<uint16, int> edge;
			for (int y = v.y0; y <= v.y1; y++)
				for (int x = v.x0; x <= v.x1; x++)
				{
					const uint16 p = px[y * W + x];
					if (p == v.ink_color)
						continue;
					v.n++;
					if (y == v.y0 || y == v.y1 || x == v.x0 || x == v.x1)
						edge[p]++;
				}
			int best = -1;
			for (auto &e : edge)
				if (e.second > best || (e.second == best && e.first < v.color))
				{
					v.color = e.first;
					best = e.second;
				}
			found.push_back(v);
		}
		// Where clusters overlap (an embossed glyph's highlight and its
		// shadow), the one covering more of the text comes first.
		std::sort(found.begin(), found.end(), [](const Comp &a, const Comp &b) {
			const int sa = (a.x1 - a.x0 + 1) * (a.y1 - a.y0 + 1), sb = (b.x1 - b.x0 + 1) * (b.y1 - b.y0 + 1);
			return sa != sb ? sa > sb : a.y0 != b.y0 ? a.y0 < b.y0 : a.x0 < b.x0;
		});
		comps.insert(comps.end(), found.begin(), found.end());
	}

	struct Blob
	{
		int n = 0, x0, y0, x1, y1;
		bool edge = false;
		int sides = 0;   // box sides it touches
		uint64 shape = 0;
		int parts = 1;   // characters in it (outlined glyphs touch their neighbours)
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
		if (cp.x1 < 0 || (!cp.ink && (bw < 32 * dx || bh < 10 * dy) && (bh < 32 * dy || bw < 10 * dx)))
			continue;
		{
			// Text in a plain box was found as that; and a "box" lying in text
			// already found is part of that text (a glyph's highlight colour).
			const Rect r = { c.x + cp.x0, c.y + cp.y0, bw, bh };
			bool dup = false;
			for (const TextBox &t : out)
			{
				const Rect in = t.text.Intersect(r);
				dup |= cp.ink ? !in.Empty() : (int64)in.w * in.h * 2 >= (int64)bw * bh;
			}
			if (dup)
				continue;
		}
		auto is_fill = [&](int i) { return cp.ink ? px[i] != cp.ink_color : label[i] == (int)id; };

		// Everything else inside it, in 8-connected blobs.
		std::vector<Blob> blobs;
		std::vector<int> touched;
		for (int y = cp.y0; y <= cp.y1; y++)
			for (int x = cp.x0; x <= cp.x1; x++)
			{
				const int i = y * W + x;
				if (is_fill(i) || seen[i])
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
							if (!is_fill(k) && !seen[k])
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
				// A long piece is characters that touch: where one ends, its ink
				// across the line dips to a pixel or so.
				const bool along_x = b.W() >= b.H();
				const int len = along_x ? b.W() : b.H(), thick = along_x ? b.H() : b.W();
				if (len * 2 >= thick * 3)
				{
					std::vector<int> prof(len, 0);
					for (int q : pixels)
						prof[along_x ? q % W - b.x0 : q / W - b.y0]++;
					const int top = *std::max_element(prof.begin(), prof.end());
					int parts = 0, run = 0;
					for (int v : prof)
					{
						if (v * 3 > top)
							run++;
						else
						{
							parts += run * 3 >= thick;
							run = 0;
						}
					}
					parts += run * 3 >= thick;
					b.parts = std::max(1, parts);
				}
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
		int glyph_px = 0, speck_px = 0, chars = 0;
		for (const Blob &b : blobs)
		{
			// Something that blinks (a "more" hand) is the game's mark, not text.
			bool blinking = false;
			for (const Rect &r : blinks)
				blinking |= b.x0 >= r.x - 1 && b.x1 <= r.Right() && b.y0 >= r.y - 1 && b.y1 <= r.Bottom();
			if (blinking)
				continue;
			// A scroll title's glyphs fill it wall to wall and end to end.
			const bool border = !cp.joined && b.edge && (b.sides > 1 || shape_count[b.shape] >= 3 || b.n < speck);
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
				chars += b.parts;
			}
		}
		if (chars < 3)
			continue;
		// The box: its colour plus the text on it fill most of the rectangle.
		if ((int64)(cp.n + glyph_px + speck_px) * 100 < (int64)bw * bh * 65)
			continue;
		// A box is a rectangle: its outline is mostly its own fill, unlike a
		// pocket of background closed in by art.
		if (!cp.ink && !cp.joined)
		{
			int edge = 0, edge_fill = 0;
			for (int x = cp.x0; x <= cp.x1; x++)
				for (int y : { cp.y0, cp.y1 })
				{
					edge++;
					edge_fill += label[y * W + x] == (int)id;
				}
			for (int y = cp.y0 + 1; y < cp.y1; y++)
				for (int x : { cp.x0, cp.x1 })
				{
					edge++;
					edge_fill += label[y * W + x] == (int)id;
				}
			if (edge_fill * 10 < edge * 6)
				continue;
		}

		// Glyphs side by side in lines: rows, or columns (Japanese is often
		// set top to bottom, right to left). Both groupings are made; text
		// fills its own lines and only grazes the other kind.
		struct Line
		{
			int a0, a1;   // across the reading direction
			std::vector<const Blob *> blobs;
		};
		std::vector<int> cells;
		for (const Blob *b : glyphs)
			cells.push_back(std::max(b->W(), b->H()));
		std::sort(cells.begin(), cells.end());
		const int cell = cells.empty() ? 8 : cells[cells.size() * 3 / 4];   // whole glyphs, not their strokes
		auto group = [&](bool vert) {
			auto c0 = [vert](const Blob *b) { return vert ? b->x0 : b->y0; };
			auto c1 = [vert](const Blob *b) { return vert ? b->x1 : b->y1; };
			auto s0 = [vert](const Blob *b) { return vert ? b->y0 : b->x0; };
			auto s1 = [vert](const Blob *b) { return vert ? b->y1 : b->x1; };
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
			// Glyphs made of side-by-side strokes (は and い in a column) can
			// split into two thin lines: join neighbours no thicker together
			// than a glyph that run alongside each other.
			const int d = vert ? dx : dy;
			for (bool merged = true; merged;)
			{
				merged = false;
				for (size_t i = 0; i < ls.size() && !merged; i++)
					for (size_t j = 0; j < ls.size() && !merged; j++)
					{
						Line &a = ls[i], &b = ls[j];
						if (i == j || b.a0 < a.a0 || b.a0 - a.a1 - 1 > 2 * d)
							continue;
						int widest = cell * 5 / 4;   // a glyph, or the widest other line
						for (size_t k = 0; k < ls.size(); k++)
							if (k != i && k != j)
								widest = std::max(widest, ls[k].a1 - ls[k].a0 + 1 + d);
						if (std::max(a.a1, b.a1) - a.a0 + 1 > widest)
							continue;
						int a_s0 = INT32_MAX, a_s1 = INT32_MIN, b_s0 = INT32_MAX, b_s1 = INT32_MIN;
						for (const Blob *g : a.blobs)
						{
							a_s0 = std::min(a_s0, s0(g));
							a_s1 = std::max(a_s1, s1(g));
						}
						for (const Blob *g : b.blobs)
						{
							b_s0 = std::min(b_s0, s0(g));
							b_s1 = std::max(b_s1, s1(g));
						}
						const int along = std::min(a_s1, b_s1) - std::max(a_s0, b_s0) + 1;
						if (along * 2 < std::min(a_s1 - a_s0 + 1, b_s1 - b_s0 + 1))
							continue;
						a.a1 = std::max(a.a1, b.a1);
						a.blobs.insert(a.blobs.end(), b.blobs.begin(), b.blobs.end());
						ls.erase(ls.begin() + j);
						merged = true;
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
		// Lines of the other kind run together make lines several glyphs
		// thick (columns whose glyphs sit at uneven heights, read as rows).
		auto run_together = [&](const std::vector<Line> &ls) {
			int thick = 0, n = 0;
			for (const Line &l : ls)
				if (l.blobs.size() >= 2)
				{
					n++;
					thick += l.a1 - l.a0 + 1 > cell * 3 / 2;
				}
			return thick * 2 > n;
		};
		const bool rt_rows = run_together(rows), rt_cols = run_together(cols);
		const bool vertical = rt_rows != rt_cols ? rt_rows : count_runs(cols, true) < count_runs(rows, false);
		std::vector<Line> lines = vertical ? cols : rows;

		int in_lines = 0;
		for (const Line &l : lines)
		{
			int n = 0;
			for (const Blob *b : l.blobs)
				n += b->parts;
			if (n >= 2)
				in_lines += n;
		}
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
		// Or shades of one hue (embossed or shaded glyphs; greys count as one).
		std::unordered_map<int, int> hues;
		for (auto &kv : colors)
			hues[Hue(kv.first)] += kv.second;
		int hue_n = 0;
		for (auto &kv : hues)
			hue_n = std::max(hue_n, kv.second);
		if (fg_n * 100 < glyph_px * 60 && hue_n * 100 < glyph_px * 85)
			continue;
		// Text stands out from its box: a dark patch of a photo, with lights a
		// shade brighter than it, is no box.
		if (!cp.ink && abs(luma(fg) - luma(cp.color)) < 32)
			continue;
		int most_shape = 0;
		for (auto &kv : shapes)
			most_shape = std::max(most_shape, kv.second);
		if (glyphs.size() >= 6 && (shapes.size() * 100 < glyphs.size() * 35 || most_shape * 100 > (int)glyphs.size() * 50))
			continue;
		if (cp.ink)
		{
			// With no box to vouch for it, art passes for text too easily: a
			// row of window panes repeats one solid shape, strokes are thin.
			int solid = 0;
			for (const Blob *b : glyphs)
				solid += b->n * 10 >= b->W() * b->H() * 7;
			if (most_shape * 3 > (int)glyphs.size() || solid * 2 > (int)glyphs.size())
				continue;
		}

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
		// One glyph alone: far from every other line (a status mark), or
		// last, where no line starts (a blinking "more" hand or arrow).
		auto one_glyph = [&](size_t i) { return runs[i].size() == 1 && LS(runs[i][0].r) * 2 <= AS(runs[i][0].r) * 3; };
		std::vector<char> lone(lines.size(), 0);
		for (size_t i = 0; i < lines.size() && lines.size() > 1; i++)
		{
			if (!one_glyph(i))
				continue;
			int gap = INT32_MAX;
			for (size_t j = 0; j < lines.size(); j++)
				if (j != i)
					gap = std::min(gap, std::max(lines[j].a0 - lines[i].a1, lines[i].a0 - lines[j].a1) - 1);
			lone[i] = gap > 2 * std::max(gw, lines[i].a1 - lines[i].a0 + 1);
		}
		auto starts_like_another = [&](size_t i, int pos) {
			for (size_t j = 0; j < lines.size(); j++)
			{
				if (j == i || runs[j].empty() || lone[j])
					continue;
				if (abs(L0(runs[j][0].r) - pos) <= tol)
					return true;
				if (runs[j].size() >= 2 && runs[j][0].n == 1 && abs(L0(runs[j][1].r) - pos) <= tol)
					return true;
			}
			return false;
		};
		size_t last_line = lines.size(), text_lines = 0;
		for (size_t i = 0; i < lines.size(); i++)
			if (!lone[i])
			{
				last_line = i;
				text_lines++;
			}
		if (text_lines >= 2 && one_glyph(last_line))
		{
			// More than a glyph's room from the text: a mark (the screen's ○).
			int gap = INT32_MAX;
			for (size_t j = 0; j < lines.size(); j++)
				if (j != last_line && !lone[j])
					gap = std::min(gap, std::max(lines[j].a0 - lines[last_line].a1, lines[last_line].a0 - lines[j].a1) - 1);
			if (gap > gw || !starts_like_another(last_line, L0(runs[last_line][0].r)))
				lone[last_line] = 1;
		}
		std::vector<Rect> markers, line_rects;
		bool cursor = false;
		for (size_t i = 0; i < lines.size(); i++)
		{
			if (lone[i])
			{
				markers.push_back(runs[i][0].r);
				continue;
			}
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
		if (cp.ink)
		{
			// Text with no box is lines of it: nearly all its pieces on them,
			// five or more running together on one at least (three blue
			// feathers in a row are art).
			int best_run = 0, on_lines = 0;
			for (const std::vector<Run> &rs : runs)
				for (const Run &r : rs)
					best_run = std::max(best_run, r.n);
			for (const Blob *b : glyphs)
				for (const Rect &lr : line_rects)
				{
					const Rect in = lr.Intersect(rect_of(b));
					if (in.w == b->W() && in.h == b->H())
					{
						on_lines += b->n;
						break;
					}
				}
			if (best_run < 5 || on_lines * 10 < glyph_px * 7)
				continue;
			// Lines of one text are about as thick as each other.
			std::vector<int> th;
			for (const Rect &lr : line_rects)
				th.push_back(AS(lr));
			std::sort(th.begin(), th.end());
			const int mid = th[th.size() / 2];
			if (th.front() * 2 < mid || th.back() > mid * 2)
				continue;
		}

		// Glyphs touching across neighbouring lines make one piece too big
		// for a glyph (や考 joined to 合 beside it): the lines it crosses
		// still run through it.
		{
			Rect inside;
			int widest = 0;
			for (const Rect &lr : line_rects)
			{
				inside = inside.Union(lr);
				widest = std::max(widest, AS(lr));
			}
			for (const Blob *b : art)
			{
				const Rect r = rect_of(b);
				const auto ink = b->colors.find(fg);
				if (b->edge || ink == b->colors.end() || ink->second * 10 < b->n * 8 || AS(r) <= widest || AS(r) > 3 * widest ||
				    r.Intersect(inside).w != r.w || r.Intersect(inside).h != r.h)
					continue;
				for (Rect &lr : line_rects)
				{
					const int over = std::min(A1(r), A1(lr)) - std::max(A0(r), A0(lr));
					if (over * 2 < AS(lr))
						continue;
					const int s0 = std::min(L0(r), L0(lr)), s1 = std::max(L1(r), L1(lr));
					if (vertical)
					{
						lr.y = s0;
						lr.h = s1 - s0;
					}
					else
					{
						lr.x = s0;
						lr.w = s1 - s0;
					}
				}
			}
		}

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
		// Text touching both sides across the lines is no text in a box: the
		// gap between strokes of glyphs as wide as their box (a scroll title).
		if (!cp.joined && (vertical ? text.x <= cp.x0 && text.Right() > cp.x1 : text.y <= cp.y0 && text.Bottom() > cp.y1))
			continue;

		TextBox tb;
		tb.box = { c.x + cp.x0, c.y + cp.y0, bw, bh };
		tb.bg = cp.color;
		tb.fg = fg;
		tb.vertical = vertical;
		tb.inpaint = cp.ink;
		tb.striped = cp.striped;
		std::vector<int> thick, starts;
		for (const Rect &lr : line_rects)
		{
			thick.push_back(AS(lr));
			// Columns: centre to centre (glyphs are centred in a column).
			starts.push_back(vertical ? A0(lr) + AS(lr) / 2 : A0(lr));
		}
		std::sort(thick.begin(), thick.end());
		tb.line_h = thick[thick.size() / 2];
		if (cp.ink && tb.line_h < 5 * (vertical ? dx : dy))
			continue;   // a dashed border, not a line of text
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
		// With a cursor, a question first (やめますか？) needn't line up.
		if (line_rects.size() >= 2)
		{
			bool aligned = true, items_aligned = true, short_lines = true;
			for (size_t i = 0; i < line_rects.size(); i++)
			{
				const Rect &lr = line_rects[i];
				aligned &= abs(L0(lr) - L0(line_rects[0])) <= tol;
				if (i >= 1)
					items_aligned &= abs(L0(lr) - L0(line_rects[1])) <= tol;
				short_lines &= L1(lr) <= L1(room) - LS(room) / 4;
			}
			const bool heading = line_rects.size() >= 3 && items_aligned && cursor;
			tb.list = (aligned && (cursor || short_lines)) || heading;
		}

		for (const Rect &r : blinks)
			if (r.x >= cp.x0 && r.Right() <= cp.x1 + 1 && r.y >= cp.y0 && r.Bottom() <= cp.y1 + 1)
				markers.push_back(r);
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

// Wrapping breaks between words: each word fits a line whole. Text in a
// script written without spaces (CJK) breaks anywhere.
static bool WordsFit(const std::string &utf8, int px, int len, int dx, int dy, bool rtl, const Rasterizer &raster)
{
	for (size_t i = 0; i < utf8.size(); i++)
	{
		const unsigned char c = (unsigned char)utf8[i];
		if (c >= 0xE2 && c < 0xF8 && !(c == 0xE2 && i + 1 < utf8.size() && (unsigned char)utf8[i + 1] < 0xBA))
			return true;   // U+2E80 and up
	}
	size_t from = 0;
	while (from < utf8.size())
	{
		size_t sp = utf8.find(' ', from);
		if (sp == std::string::npos)
			sp = utf8.size();
		if (sp > from)
		{
			TextMask w;
			if (!raster(utf8.substr(from, sp - from), px, 4096, dx, dy, rtl, 0, w) || w.lines != 1 || w.w > len)
				return false;
		}
		from = sp + 1;
	}
	return true;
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
		if (box && box->striped)
		{
			// A gradient box: this row's own fill, the commonest colour along it.
			std::unordered_map<uint16, int> n;
			for (int x = box->box.x; x < box->box.Right(); x++)
				if (snap.At(x, y) != box->fg)
					n[snap.At(x, y)]++;
			uint16 c = box->bg;
			int best = 0;
			for (auto &kv : n)
				if (kv.second > best || (kv.second == best && kv.first < c))
				{
					c = kv.first;
					best = kv.second;
				}
			return c;
		}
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
			if (c != bg[y - text.y] && (!box || box->ink.empty() || std::binary_search(box->ink.begin(), box->ink.end(), c)))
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
		area_bg.resize(area.h);
		for (int i = 0; i < area.h; i++)
			area_bg[i] = row_bg(area.y + i);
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

	// The same gap at the end as the text had before it: on the right for
	// rows, at the bottom for columns (a box border never gets touched, and
	// right-to-left text lines up like the original).
	if (box && box->vertical)
		area.h = std::max(text.Bottom() - area.y, area.h - std::min(text.y - area.y, 16 * dy));
	else
	{
		int margin = box ? std::min(text.x - area.x, 16 * dx) : 0;
		for (int x = text.x - 1; !box && x >= crop.x && margin < 16 * dx; x--, margin++)
		{
			bool ok = true;
			for (int i = 0; i < text.h && ok; i++)
				ok = snap.At(x, text.y + i) == bg[i];
			if (!ok)
				break;
		}
		area.w = std::max(text.Right() - area.x, area.w - margin);
	}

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
	// cursor stay where the game has them. A menu gets an item per column; one
	// too long for its column wraps into thinner columns in its place. Never
	// laid out as rows: at worst the smallest size, clipped to the room.
	const bool columns = box && box->vertical && !box->lines.empty();
	struct ColumnPage
	{
		TextMask m;
		int ox, oy;
	};
	std::vector<ColumnPage> col_pages;   // a passage too long for the box, a box-full each
	if (columns)
	{
		const std::vector<Rect> &cols = box->lines;
		const int pitch = box->line_pitch > 0 ? box->line_pitch : cols[0].w + 2 * dx;
		auto turned_lines = [](const TextMask &t) {
			std::vector<TextMask> v;
			for (int k = 0; k < t.lines; k++)
			{
				TextMask one;
				one.w = t.w;
				one.h = std::min(t.line_h, t.h - k * t.line_h);
				one.lines = 1;
				one.line_h = one.h;
				if (one.h <= 0)
					break;
				one.ink.assign(t.ink.begin() + (size_t)k * t.line_h * t.w, t.ink.begin() + (size_t)(k * t.line_h + one.h) * t.w);
				v.push_back(RotateCW(one));
			}
			return v;
		};
		// Pass 0: one column per item; 1: long items wrap; 2: forced.
		for (int pass = 0; pass < 3 && !listed; pass++)
		{
			if (pass == 1 && items.empty())
				continue;
			const bool wrap = pass >= 1, force = pass == 2;
			for (int px = force ? opt.min_px : start; px >= opt.min_px && !listed; px--)
			{
				std::vector<TextMask> lm;
				std::vector<int> lx, ly;
				bool ok = true;
				// Turned lines side by side, right to left, centred on center_x.
				auto place = [&](const std::vector<TextMask> &turned, int center_x, int top, int step) {
					const int n = (int)turned.size();
					int x0 = INT32_MAX, x1 = INT32_MIN;
					for (int k = 0; k < n; k++)
					{
						int ix0, iy0, ix1, iy1;
						if (!InkBounds(turned[k], ix0, iy0, ix1, iy1))
							continue;
						const int cx = center_x + (n - 1) * step / 2 - k * step;
						lm.push_back(turned[k]);
						lx.push_back(cx - (ix0 + ix1 + 1) / 2);
						ly.push_back(top - iy0);
						x0 = std::min(x0, lx.back() + ix0);
						x1 = std::max(x1, lx.back() + ix1);
					}
					if (!force && cols.size() > 1 && x1 >= x0 && x1 - x0 + 1 > pitch)
						ok = false;   // too thick for the spacing between columns
				};
				if (!items.empty())
				{
					for (size_t i = 0; i < items.size() && ok; i++)
					{
						TextMask t;
						const int len = area.Bottom() - cols[i].y;
						if (!raster(items[i], px, len, dy, dx, opt.rtl, 0, t) || (t.lines != 1 && !wrap) ||
						    (t.lines != 1 && !force && !WordsFit(items[i], px, len, dy, dx, opt.rtl, raster)))
							ok = false;
						else
							place(turned_lines(t), cols[i].x + cols[i].w / 2, cols[i].y, t.line_h);
					}
				}
				else
				{
					// As long as the shortest column: any line fits any slot.
					int lowest = text.y;
					for (const Rect &cl : cols)
						lowest = std::max(lowest, cl.y);
					TextMask t;
					if (!raster(translation, px, area.Bottom() - lowest, dy, dx, opt.rtl, 0, t))
						return false;
					const std::vector<TextMask> tl = turned_lines(t);
					const size_t n = cols.size();
					// The game's columns, then more at its spacing to the left.
					auto slot_x = [&](size_t k) {
						return k < n ? cols[k].x + cols[k].w / 2 : cols[n - 1].x + cols[n - 1].w / 2 - pitch * (int)(k - n + 1);
					};
					auto slot_top = [&](size_t k) { return k < n ? cols[k].y : cols[n - 1].y; };
					// Never over the game's cursor or "more" hand.
					auto slot_free = [&](size_t k) {
						const Rect r = { slot_x(k) - pitch / 2, slot_top(k), pitch, area.Bottom() - slot_top(k) };
						if (r.x < area.x)
							return false;
						for (const Rect &mk : box->markers)
							if (r.Intersects(mk))
								return false;
						return true;
					};
					size_t slots = n;
					while (slot_free(slots))
						slots++;
					if (tl.size() <= slots)
						for (size_t k = 0; k < tl.size(); k++)
							place({ tl[k] }, slot_x(k), slot_top(k), 0);
					else if (!force)
						ok = false;   // more lines than columns fit: smaller
					else
					{
						// Too long even at the smallest size: it pages.
						for (size_t first = 0; first < tl.size(); first += slots)
						{
							lm.clear();
							lx.clear();
							ly.clear();
							for (size_t k = first; k < std::min(tl.size(), first + slots); k++)
								place({ tl[k] }, slot_x(k - first), slot_top(k - first), 0);
							if (compose(lm, lx, ly))
								col_pages.push_back({ m, ox, oy });
						}
						if (!col_pages.empty())
						{
							m = col_pages[0].m;
							ox = col_pages[0].ox;
							oy = col_pages[0].oy;
							listed = fit = true;
						}
						ok = false;
					}
				}
				if (ok && compose(lm, lx, ly))
					listed = fit = true;
			}
		}
	}

	for (int px = start; !items.empty() && !columns && px >= opt.min_px && !listed; px--)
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

	for (int px = start; !listed && !columns && px >= opt.min_px; px--)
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
	if (!fit && !columns)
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
	const bool paged_columns = col_pages.size() > 1;
	const int pages = paged_columns ? (int)col_pages.size() : (m.lines + per_page - 1) / per_page;
	const int page_h = std::min(m.h, per_page * m.line_h);
	Rect paint = text.Union({ ox, oy, std::min(m.w, area.Right() - ox), std::min(page_h, max_h) });
	for (const ColumnPage &cpg : col_pages)
		paint = paint.Union({ cpg.ox, cpg.oy, cpg.m.w, cpg.m.h });
	paint = paint.Intersect(area);

	// Over a picture there is no plain colour to erase with: each original
	// glyph pixel (and its shadow) is filled in from the nearest picture on
	// either side, and the rest stays the game's.
	const bool inpaint = box && box->inpaint;
	std::vector<uint16> clean;
	std::vector<uint32> clean_src, clean_src2;   // the picture pixels it was taken from
	auto pos = [](int x, int y) { return ((uint32)y << 16) | (uint32)x; };
	if (inpaint)
	{
		std::vector<uint8> is_text((size_t)area.w * area.h, 0);
		auto fg_near = [&](int x, int y) {
			for (int oy = -dy; oy <= dy; oy += dy)
				for (int ox = -dx; ox <= dx; ox += dx)
					if (crop.Contains(x + ox, y + oy) && snap.At(x + ox, y + oy) == fg)
						return true;
			return false;
		};
		for (const Rect &L : box->lines)
		{
			const Rect l = Rect{ L.x - dx, L.y - dy, L.w + 2 * dx, L.h + 2 * dy }.Intersect(area);
			for (int y = l.y; y < l.Bottom(); y++)
				for (int x = l.x; x < l.Right(); x++)
				{
					const uint16 v = snap.At(x, y);
					if (v == fg || (shadow != SH_NONE && v == second && fg_near(x, y)) ||
					    std::binary_search(box->ink.begin(), box->ink.end(), v))
						is_text[(size_t)(y - area.y) * area.w + (x - area.x)] = 1;
				}
		}
		auto text_at = [&](int x, int y) { return is_text[(size_t)(y - area.y) * area.w + (x - area.x)] != 0; };
		auto mix = [](uint16 a, uint16 b) {
			return (uint16)(((((a >> 11) + (b >> 11)) / 2) << 11) | (((((a >> 5) & 63) + ((b >> 5) & 63)) / 2) << 5) | (((a & 31) + (b & 31)) / 2));
		};
		clean.resize((size_t)area.w * area.h);
		clean_src.assign(clean.size(), kNoSrc);
		clean_src2.assign(clean.size(), kNoSrc);
		for (int y = area.y; y < area.Bottom(); y++)
			for (int x = area.x; x < area.Right(); x++)
			{
				const size_t ci = (size_t)(y - area.y) * area.w + (x - area.x);
				uint16 &o = clean[ci];
				if (!text_at(x, y))
				{
					o = snap.At(x, y);
					clean_src[ci] = pos(x, y);
					continue;
				}
				int l = x - 1, r = x + 1, u = y - 1, d = y + 1;
				while (l >= area.x && text_at(l, y))
					l--;
				while (r < area.Right() && text_at(r, y))
					r++;
				while (u >= area.y && text_at(x, u))
					u--;
				while (d < area.Bottom() && text_at(x, d))
					d++;
				const bool hl = l >= area.x, hr = r < area.Right(), hu = u >= area.y, hd = d < area.Bottom();
				uint32 &s1 = clean_src[ci], &s2 = clean_src2[ci];
				if (hl && hr && (!hu || !hd || r - l <= d - u))
				{
					o = mix(snap.At(l, y), snap.At(r, y));
					s1 = pos(l, y);
					s2 = pos(r, y);
				}
				else if (hu && hd)
				{
					o = mix(snap.At(x, u), snap.At(x, d));
					s1 = pos(x, u);
					s2 = pos(x, d);
				}
				else if (hl || hr)
				{
					o = snap.At(hl ? l : r, y);
					s1 = pos(hl ? l : r, y);
				}
				else if (hu || hd)
				{
					o = snap.At(x, hu ? u : d);
					s1 = pos(x, hu ? u : d);
				}
				else
					o = box->bg;
			}
	}

	out = Replacement();
	out.geo = snap.geo;
	out.serial = snap.serial;
	if (box)
		out.markers = box->markers;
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
	for (int y = paint.y; y < paint.Bottom() && !inpaint; y++)
	{
		const uint16 c = area_bg[y - area.y];
		if (y < text.y || y >= text.Bottom())
		{
			keep(y, paint.x, paint.Right(), c);
			continue;
		}
		// In the text's rows too, what no line covers (past a short line, between lines):
		// the rest of a page printed there after the read is no text of ours.
		std::vector<std::pair<int, int>> spans;
		for (const Rect &p : out.probes)
			if (y >= p.y && y < p.Bottom())
				spans.push_back({ p.x, p.Right() });
		if (out.probes.empty())
			spans.push_back({ text.x, text.Right() });
		std::sort(spans.begin(), spans.end());
		int x = paint.x;
		for (const auto &sp : spans)
		{
			if (sp.first > x)
				keep(y, x, sp.first, c);
			x = std::max(x, sp.second);
		}
		if (x < paint.Right())
			keep(y, x, paint.Right(), c);
	}

	// Where each colour comes from every frame: the original glyphs' own pixels
	// for the text and its shadow; for the erase, the fill on that same row
	// (a gradient's) nearest the text's middle, away from cursors at its ends.
	auto find_src = [&](uint16 want) -> uint32 {
		const std::vector<Rect> where = box && !box->lines.empty() ? box->lines : std::vector<Rect>{ text };
		for (const Rect &L : where)
			for (int y = std::max(L.y, crop.y); y < std::min(L.Bottom(), crop.Bottom()); y++)
				for (int x = std::max(L.x, crop.x); x < std::min(L.Right(), crop.Right()); x++)
					if (snap.At(x, y) == want && !in_marker(x, y))
						return pos(x, y);
		return kNoSrc;
	};
	const uint32 fg_src = find_src(fg), second_src = has_second ? find_src(second) : kNoSrc;
	std::vector<uint32> row_src(area.h, kNoSrc);
	for (int y = area.y; y < area.Bottom() && !inpaint; y++)
	{
		const int cx = text.x + text.w / 2;
		for (int d = 0; d < area.w * 2 && row_src[y - area.y] == kNoSrc; d++)
		{
			const int x = d & 1 ? cx + (d + 1) / 2 : cx - d / 2;
			if (x >= area.x && x < area.Right() && snap.At(x, y) == area_bg[y - area.y] && !in_marker(x, y))
				row_src[y - area.y] = pos(x, y);
		}
	}

	for (int p = 0; p < pages; p++)
	{
		const TextMask &pm = paged_columns ? col_pages[p].m : m;
		const int pox = paged_columns ? col_pages[p].ox : ox, poy = paged_columns ? col_pages[p].oy : oy;
		const int row0 = paged_columns ? 0 : p * per_page * m.line_h;
		const int row1 = paged_columns ? pm.h : std::min(m.h, row0 + per_page * m.line_h);
		auto ink = [&](int mx, int my) -> bool {
			my += row0;
			if (mx < 0 || mx >= pm.w || my < row0 || my >= row1)
				return false;
			return pm.ink[(size_t)my * pm.w + mx] != 0;
		};

		Page pg;
		pg.area = paint;
		pg.color.assign((size_t)paint.w * paint.h, 0);
		pg.on.assign((size_t)paint.w * paint.h, 0);
		pg.src.assign((size_t)paint.w * paint.h, kNoSrc);
		pg.src2.assign((size_t)paint.w * paint.h, kNoSrc);
		for (int y = paint.y; y < paint.Bottom(); y++)
		{
			const uint16 b = area_bg[y - area.y];
			for (int x = paint.x; x < paint.Right(); x++)
			{
				if (in_marker(x, y))
					continue;   // a cursor or arrow stays the game's
				const size_t i = (size_t)(y - paint.y) * paint.w + (x - paint.x);
				const size_t ci = (size_t)(y - area.y) * area.w + (x - area.x);
				const int mx = x - pox, my = y - poy;
				uint16 c = inpaint ? clean[ci] : b;
				uint32 s = inpaint ? clean_src[ci] : row_src[y - area.y], s2 = inpaint ? clean_src2[ci] : kNoSrc;
				const bool outline = shadow == SH_OUTLINE &&
				                     (ink(mx - dx, my) || ink(mx + dx, my) || ink(mx, my - dy) || ink(mx, my + dy) ||
				                      ink(mx - dx, my - dy) || ink(mx + dx, my - dy) || ink(mx - dx, my + dy) || ink(mx + dx, my + dy));
				if (ink(mx, my))
				{
					c = fg;
					s = fg_src;
					s2 = kNoSrc;
				}
				else if ((shadow == SH_OFFSET && ink(mx - sx, my - sy)) || outline)
				{
					c = second;
					s = second_src;
					s2 = kNoSrc;
				}
				if (c != snap.At(x, y))
				{
					pg.color[i] = c;
					pg.on[i] = 1;
					pg.src[i] = s;
					pg.src2[i] = s2;
				}
			}
		}
		out.pages.push_back(std::move(pg));
	}
	return true;
}

namespace
{
// A text line's pixels along its reading direction ("along": x in rows, y
// in columns). Ink is what isn't the box's fill, or the ink colour of text
// with no plain fill; the box's cursors and arrows are none.
struct LineScan
{
	const Snapshot &s;
	const TextBox &b;
	bool vert;
	int L0, L1, A0, A1;   // along and across, half-open

	LineScan(const Snapshot &snap, const TextBox &box, const Rect &line) : s(snap), b(box), vert(box.vertical)
	{
		const Rect r = line.Intersect(snap.geo.crop);
		L0 = vert ? r.y : r.x;
		L1 = vert ? r.Bottom() : r.Right();
		A0 = vert ? r.x : r.y;
		A1 = vert ? r.Right() : r.Bottom();
	}
	bool InkXY(int x, int y) const
	{
		for (const Rect &m : b.markers)
			if (m.Contains(x, y))
				return false;
		const uint16 v = s.At(x, y);
		return b.inpaint || b.striped ? v == b.fg : v != b.bg;
	}
	bool Ink(int l, int a) const { return vert ? InkXY(a, l) : InkXY(l, a); }
	bool Any(int l) const
	{
		for (int a = A0; a < A1; a++)
			if (Ink(l, a))
				return true;
		return false;
	}
	// [l0, l1) along, trimmed across to its ink; keyed by its pixels.
	GlyphCell Cell(int l0, int l1) const
	{
		GlyphCell c;
		int a0 = A1, a1 = A0 - 1;
		for (int l = l0; l < l1; l++)
			for (int a = A0; a < A1; a++)
				if (Ink(l, a))
				{
					a0 = std::min(a0, a);
					a1 = std::max(a1, a);
				}
		if (a1 < a0)
			return c;
		c.r = vert ? Rect{ a0, l0, a1 - a0 + 1, l1 - l0 } : Rect{ l0, a0, l1 - l0, a1 - a0 + 1 };
		uint64 h = 1469598103934665603ull ^ ((uint64)c.r.w << 32) ^ (uint64)c.r.h;
		for (int y = c.r.y; y < c.r.Bottom(); y++)
			for (int x = c.r.x; x < c.r.Right(); x++)
				h = (h ^ (InkXY(x, y) ? 0x9Eu : 0x3Bu)) * 1099511628211ull;
		c.key = h ? h : 1;
		return c;
	}
};
}

std::vector<GlyphCell> SplitLine(const Snapshot &snap, const TextBox &box, const Rect &line, int chars, bool even)
{
	std::vector<GlyphCell> out;
	const LineScan ls(snap, box, line);
	if (chars <= 0 || ls.L1 <= ls.L0 || ls.A1 <= ls.A0)
		return out;
	std::vector<std::pair<int, int>> runs;   // stretches with ink, along
	for (int l = ls.L0; l < ls.L1;)
	{
		while (l < ls.L1 && !ls.Any(l))
			l++;
		if (l >= ls.L1)
			break;
		const int r0 = l;
		while (l < ls.L1 && ls.Any(l))
			l++;
		runs.push_back({ r0, l });
	}
	if (runs.empty() || ((int)runs.size() < chars && !even))
		return out;   // glyphs touching, in a font of varied widths
	std::vector<std::pair<int, int>> cells;
	if ((int)runs.size() < chars)
	{
		// Touching glyphs (め against ま, embossed shadows joined) of a
		// monospaced script: equal cells, each trimmed to its ink.
		const int first = runs.front().first, len = runs.back().second - first;
		for (int k = 0; k < chars; k++)
		{
			const int c0 = first + (int)((int64)k * len / chars), c1 = first + (int)((int64)(k + 1) * len / chars);
			int t0 = c0, t1 = c1;
			while (t0 < c1 && !ls.Any(t0))
				t0++;
			while (t1 > t0 && !ls.Any(t1 - 1))
				t1--;
			if (t1 <= t0)
				return out;   // an empty cell: not that many glyphs
			cells.push_back({ t0, t1 });
		}
	}
	else if ((int)runs.size() == chars)
		cells = runs;
	else
	{
		// More pieces than characters (い, ハ: strokes side by side): equal
		// cells, a monospaced font's, every piece inside one.
		const int first = runs.front().first, len = runs.back().second - first;
		const int tol = 2 * (ls.vert ? snap.geo.dy : snap.geo.dx);
		cells.assign(chars, { INT32_MAX, INT32_MIN });
		for (const auto &r : runs)
		{
			const int mid = (r.first + r.second) / 2;
			const int k = std::min(chars - 1, (int)((int64)(mid - first) * chars / len));
			const int c0 = first + (int)((int64)k * len / chars), c1 = first + (int)((int64)(k + 1) * len / chars);
			if (r.first < c0 - tol || r.second > c1 + tol)
				return out;
			cells[k].first = std::min(cells[k].first, r.first);
			cells[k].second = std::max(cells[k].second, r.second);
		}
		for (size_t k = 0; k < cells.size(); k++)
			if (cells[k].first == INT32_MAX || (k && cells[k].first < cells[k - 1].second))
				return out;
	}
	int prev = INT32_MIN;
	for (const auto &c : cells)
	{
		GlyphCell g = ls.Cell(c.first, c.second);
		if (!g.key)
			return std::vector<GlyphCell>();
		g.gap = prev == INT32_MIN ? 0 : c.first - prev;
		prev = c.second;
		out.push_back(g);
	}
	return out;
}

std::vector<GlyphCell> TileLine(const Snapshot &snap, const TextBox &box, const Rect &line,
                                const std::function<bool(uint64)> &known, const std::vector<int> &lengths)
{
	std::vector<GlyphCell> out;
	const LineScan ls(snap, box, line);
	int l = ls.L0, prev = INT32_MIN;
	for (;;)
	{
		while (l < ls.L1 && !ls.Any(l))
			l++;
		if (l >= ls.L1)
			break;
		bool found = false;
		for (int len : lengths)
		{
			if (len <= 0 || l + len > ls.L1 || !ls.Any(l + len - 1))
				continue;
			GlyphCell g = ls.Cell(l, l + len);
			if (!g.key || !known(g.key))
				continue;
			g.gap = prev == INT32_MIN ? 0 : l - prev;
			prev = l + len;
			out.push_back(g);
			l += len;
			found = true;
			break;
		}
		if (!found)
			return std::vector<GlyphCell>();
	}
	return out;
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

bool TextBoxFor(const Snapshot &snap, const std::vector<Rect> &rough, bool vertical, TextBox &out)
{
	const Rect crop = snap.geo.crop;
	const int dx = snap.geo.dx, dy = snap.geo.dy;
	auto luma = [](uint16 v) {
		return (((v >> 11) * 255 / 31) * 299 + (((v >> 5) & 63) * 255 / 63) * 587 + ((v & 31) * 255 / 31) * 114) / 1000;
	};
	// A model's box is rough (off by a few pixels, short): a line's thickness
	// all round, so its glyphs are inside.
	std::vector<Rect> wide;
	int thick_px = 0;
	for (const Rect &l : rough)
	{
		const int t = vertical ? l.w / dx : l.h / dy;
		const int m = std::max(3, t);
		const Rect r = Rect{ l.x - m * dx, l.y - m * dy, l.w + 2 * m * dx, l.h + 2 * m * dy }.Intersect(crop);
		if (r.Empty())
			continue;
		wide.push_back(r);
		thick_px = std::max(thick_px, t);
	}
	if (wide.empty())
		return false;
	Rect all;
	for (const Rect &r : wide)
		all = all.Union(r);
	auto in_any = [&](int x, int y) {
		for (const Rect &r : wide)
			if (r.Contains(x, y))
				return true;
		return false;
	};

	// One-colour pieces (8-connected) inside: a glyph's body stands out from
	// all that touches it (its outline, or the fill), a picture's patches don't.
	struct Piece
	{
		uint16 c;
		int n = 0, x0, y0, x1, y1, ring = 0, darker = 0, brighter = 0;
	};
	std::vector<int> lab((size_t)all.w * all.h, -1);
	auto at = [&](int x, int y) -> int & { return lab[(size_t)(y - all.y) * all.w + (x - all.x)]; };
	std::vector<Piece> pieces;
	std::vector<std::pair<int, int>> stack;
	for (int y = all.y; y < all.Bottom(); y++)
		for (int x = all.x; x < all.Right(); x++)
		{
			if (at(x, y) >= 0 || !in_any(x, y))
				continue;
			Piece p;
			p.c = snap.At(x, y);
			p.x0 = p.x1 = x;
			p.y0 = p.y1 = y;
			const int id = (int)pieces.size();
			at(x, y) = id;
			stack.push_back({ x, y });
			while (!stack.empty())
			{
				const int qx = stack.back().first, qy = stack.back().second;
				stack.pop_back();
				p.n++;
				p.x0 = std::min(p.x0, qx);
				p.x1 = std::max(p.x1, qx);
				p.y0 = std::min(p.y0, qy);
				p.y1 = std::max(p.y1, qy);
				for (int oy = -1; oy <= 1; oy++)
					for (int ox = -1; ox <= 1; ox++)
					{
						const int nx = qx + ox, ny = qy + oy;
						if ((ox || oy) && all.Contains(nx, ny) && in_any(nx, ny) && at(nx, ny) < 0 && snap.At(nx, ny) == p.c)
						{
							at(nx, ny) = id;
							stack.push_back({ nx, ny });
						}
					}
			}
			pieces.push_back(p);
		}
	for (int y = all.y; y < all.Bottom(); y++)
		for (int x = all.x; x < all.Right(); x++)
		{
			const int id = at(x, y);
			if (id < 0)
				continue;
			Piece &p = pieces[id];
			const int l = luma(p.c);
			const int nb[4][2] = { { x - 1, y }, { x + 1, y }, { x, y - 1 }, { x, y + 1 } };
			for (const auto &q : nb)
			{
				if (!crop.Contains(q[0], q[1]) || snap.At(q[0], q[1]) == p.c)
					continue;
				const int lq = luma(snap.At(q[0], q[1]));
				p.ring++;
				p.darker += lq + 48 <= l;
				p.brighter += lq >= l + 48;
			}
		}
	const int big = std::max(2 * thick_px, 6) * std::max(dx, dy);
	auto glyph_body = [&](const Piece &p) {
		return p.n >= 2 * dx * dy && p.x1 - p.x0 < big && p.y1 - p.y0 < big && p.ring &&
		       (p.darker * 100 >= p.ring * 85 || p.brighter * 100 >= p.ring * 85);
	};
	std::unordered_map<uint16, int> score;
	for (const Piece &p : pieces)
		if (glyph_body(p))
			score[p.c] += p.n;
	uint16 fg = 0;
	int best = 0;
	for (auto &kv : score)
		if (kv.second > best || (kv.second == best && kv.first < fg))
		{
			fg = kv.first;
			best = kv.second;
		}
	if (!best)
		return false;

	// Around the box: fill or picture. What touches the glyphs and isn't
	// that is their outline, shadow or shading.
	std::unordered_map<uint16, int> ring;
	for (const Rect &r : wide)
		for (int y = r.y - 2 * dy; y < r.Bottom() + 2 * dy; y++)
			for (int x = r.x - 2 * dx; x < r.Right() + 2 * dx; x++)
				if (crop.Contains(x, y) && !in_any(x, y))
					ring[snap.At(x, y)]++;
	std::vector<uint16> ink(1, fg);
	std::vector<Rect> lines(wide.size());
	for (int y = all.y; y < all.Bottom(); y++)
		for (int x = all.x; x < all.Right(); x++)
		{
			const int id = at(x, y);
			if (id < 0 || pieces[id].c != fg || !glyph_body(pieces[id]))
				continue;
			for (size_t i = 0; i < wide.size(); i++)
				if (wide[i].Contains(x, y))
					lines[i] = lines[i].Union({ x, y, 1, 1 });
			for (int oy = -1; oy <= 1; oy++)
				for (int ox = -1; ox <= 1; ox++)
				{
					if (!crop.Contains(x + ox, y + oy))
						continue;
					const uint16 v = snap.At(x + ox, y + oy);
					auto r = ring.find(v);
					if (v != fg && (r == ring.end() || r->second < 2) && std::find(ink.begin(), ink.end(), v) == ink.end())
						ink.push_back(v);
				}
		}
	std::sort(ink.begin(), ink.end());
	// Each line around its glyph bodies, and their outline a pixel beyond.
	std::vector<Rect> kept;
	for (const Rect &l : lines)
		if (!l.Empty())
			kept.push_back(Rect{ l.x - dx, l.y - dy, l.w + 2 * dx, l.h + 2 * dy }.Intersect(crop));
	if (kept.empty())
		return false;
	std::sort(kept.begin(), kept.end(), [vertical](const Rect &a, const Rect &b) { return vertical ? a.x > b.x : a.y < b.y; });
	Rect text;
	for (const Rect &l : kept)
		text = text.Union(l);

	uint16 around = 0;
	int around_n = -1;
	for (auto &kv : ring)
		if (kv.second > around_n || (kv.second == around_n && kv.first < around))
		{
			around = kv.first;
			around_n = kv.second;
		}
	out = TextBox();
	out.text = text;
	out.box = Rect{ text.x - 2 * dx, text.y - 2 * dy, text.w + 4 * dx, text.h + 4 * dy }.Intersect(crop);
	out.room = out.box;
	out.lines = kept;
	out.fg = fg;
	out.bg = around;
	out.inpaint = true;
	out.ink = ink;
	out.vertical = vertical;
	std::vector<int> thick, gaps;
	for (size_t i = 0; i < kept.size(); i++)
	{
		thick.push_back(vertical ? kept[i].w : kept[i].h);
		if (i)
			gaps.push_back(vertical ? (kept[i - 1].x + kept[i - 1].w / 2) - (kept[i].x + kept[i].w / 2) : kept[i].y - kept[i - 1].y);
	}
	std::sort(thick.begin(), thick.end());
	std::sort(gaps.begin(), gaps.end());
	out.line_h = thick[thick.size() / 2];
	out.line_pitch = gaps.empty() ? 0 : gaps[gaps.size() / 2];
	return true;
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
	scanned_px.clear();
	scan_requested = false;
	settle = kSettleFrames;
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
	cell_drawn.assign(n, 0);
	read_mark = 0;
	cell_px_read.assign(n, 0);
	motion.assign(n, Motion());
	grid_px.clear();
	holding = false;
	busy_since = last_busy = 0;
	read_area = Rect();
	grew_pause = 0;
	reread_for.clear();
}

void Overlay::UpdateGrid(const uint16 *screen, int pitch)
{
	grid_frame = frame_no;
	std::swap(cell_prev, cell_now);
	const Rect &c = geo.crop;
	const bool have_px = grid_px.size() == (size_t)c.w * c.h;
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
			Motion &m = motion[i];
			if (!have_px)
			{
				m = Motion();
				m.seen[0] = cell_now[i];
				m.count = m.next = 1;
				continue;
			}
			cell_history[i] = (cell_history[i] << 1) | (cell_now[i] != cell_prev[i] ? 1u : 0u);
			if (cell_now[i] == cell_prev[i])
				continue;
			// Changed as Scan Game's reader read: drawn by it; long after: not that any more.
			if (read_mark)
				cell_drawn[i] = frame_no - read_mark <= (uint64)kDrawnFrames;
			// Fast again after a pause: stop-and-go drift (one burst is a fade or a
			// wipe, done when it stops).
			if (PopCount(cell_history[i] & 0xFFFFFFFFull) >= kAnimatedChanges)
			{
				const uint64 gap = frame_no - m.fast_last;
				if (frame_no < m.moving_until || (m.fast_last && gap > (uint64)kSettleFrames && gap < (uint64)kRecurFrames))
					m.moving_until = frame_no + kRecurFrames;
				m.fast_last = frame_no;
			}
			const uint64 since = frame_no - m.last_change;
			m.last_change = frame_no;
			// What changed, was it all one colour (ink landing on empty fill),
			// and is the cell back to a picture it showed lately?
			Rect d;
			bool onto_fill = true;
			uint16 fill = 0;
			for (int y = y0; y < y0 + hh; y++)
				for (int x = x0; x < x0 + ww; x++)
				{
					uint16 &o = grid_px[(size_t)(y - c.y) * c.w + (x - c.x)];
					const uint16 v = screen[(size_t)y * pitch + x];
					if (o != v)
					{
						if (d.Empty())
							fill = o;
						onto_fill &= o == fill;
						d = d.Union({ x, y, 1, 1 });
						o = v;
					}
				}
			int now_at = -1, prev_at = -1;
			for (int s = 0; s < m.count; s++)
			{
				now_at = m.seen[s] == cell_now[i] ? s : now_at;
				prev_at = m.seen[s] == cell_prev[i] ? s : prev_at;
			}
			// Text growing where it was just read (a word or line at a time):
			// the game paused longer than we waited. A logo's shine isn't that.
			if (now_at < 0 && onto_fill && !d.Empty() && !read_area.Empty() && read_area.Intersects(Rect{ x0, y0, ww, hh }) &&
			    PopCount(cell_history[i] & 0xFFFFFFFFull) < kAnimatedChanges && frame_no >= m.moving_until)
			{
				const uint64 pause = frame_no - read_change;
				if (pause > (uint64)settle && pause < (uint64)kMaxSettleFrames)
				{
					grew_cell = i;
					grew_serial = read_serial;
					grew_pause = (int)pause;
					grew_frame = frame_no;
					grew_by_text = false;
					for (const Active &a : active)
						grew_by_text |= a.r.serial == grew_serial && NextTo(a.r.probe, i);
				}
				read_area = Rect();
			}
			if (now_at >= 0)
			{
				// Back only after long (the same glyph there on the next page): no blink.
				if (since <= (uint64)kBlinkGapFrames)
				{
					m.loop |= (uint8)((1 << now_at) | (prev_at >= 0 ? 1 << prev_at : 0));
					m.repeats = (uint8)std::min(255, m.repeats + 1);
					m.flip = m.flip.Union(d);
				}
			}
			else
			{
				m.seen[m.next] = cell_now[i];
				m.next = (uint8)((m.next + 1) % 8);
				m.count = (uint8)std::min(8, m.count + 1);
				m.loop = 0;
				m.repeats = 0;
				m.flip = d;
			}
		}
	}
	if (!have_px)
	{
		grid_px.resize((size_t)c.w * c.h);
		for (int y = 0; y < c.h; y++)
			memcpy(&grid_px[(size_t)y * c.w], screen + (size_t)(c.y + y) * pitch + c.x, c.w * sizeof(uint16));
	}
}

std::vector<Rect> Overlay::Blinks() const
{
	std::vector<Rect> out;
	for (size_t i = 0; i < motion.size(); i++)
		if (motion[i].repeats >= kBlinkRepeats && cell_history[i] && !motion[i].flip.Empty())
			out.push_back(motion[i].flip);
	// One spot across cells is one rect.
	for (bool merged = true; merged;)
	{
		merged = false;
		for (size_t i = 0; i < out.size() && !merged; i++)
			for (size_t j = i + 1; j < out.size() && !merged; j++)
				if (Rect{ out[i].x - 1, out[i].y - 1, out[i].w + 2, out[i].h + 2 }.Intersects(out[j]))
				{
					out[i] = out[i].Union(out[j]);
					out.erase(out.begin() + j);
					merged = true;
				}
	}
	// Glyph-sized only: a whole box of text changing back is a page, not a mark.
	out.erase(std::remove_if(out.begin(), out.end(), [&](const Rect &r) {
		return r.w > 32 * geo.dx || r.h > 32 * geo.dy;
	}), out.end());
	return out;
}

void Overlay::MarkRead(bool fresh)
{
	if (fresh)
		std::fill(cell_drawn.begin(), cell_drawn.end(), (uint8)0);
	read_mark = frame_no + 1;   // the grid is next looked at on frame_no + 1
}

Rect Overlay::Drawn() const
{
	Rect r;
	for (size_t i = 0; i < cell_drawn.size() && cols > 0; i++)
		if (cell_drawn[i])
			r = r.Union(Rect{ geo.crop.x + (int)(i % cols) * cw, geo.crop.y + (int)(i / cols) * ch, cw, ch }.Intersect(geo.crop));
	return r;
}

bool Overlay::TrySubmit(const uint16 *screen, int pitch, bool forced)
{
	if (!submit || geo.crop.Empty())
		return false;

	const size_t n = cell_now.size();
	auto cell_rect = [&](size_t i) {
		return Rect{ geo.crop.x + (int)(i % cols) * cw, geo.crop.y + (int)(i / cols) * ch, cw, ch }.Intersect(geo.crop);
	};
	// Text grew right after it was read and stayed: this game pauses longer
	// (for a while: an intro's slow reveal shouldn't slow its menus).
	if (grew_pause && grew_cell < n && frame_no - grew_frame >= (uint64)kSettleFrames)
	{
		if (grew_by_text && !motion[grew_cell].repeats && !Moving(grew_cell))
		{
			settle = std::min(kMaxSettleFrames, std::max(settle, grew_pause + 8));
			settle_learned = frame_no;
		}
		if (grew_by_text || frame_no - grew_frame > 300)
			grew_pause = 0;
	}
	if (settle != kSettleFrames && frame_no - settle_learned > (uint64)kForgetSettleFrames)
		settle = kSettleFrames;
	// Each cell: 1 = new and still (text that appeared), 2 = still being drawn
	// or moving slowly, 3 = moving fast or drifting (scrolling, flapping).
	// Loops (a blinking arrow) are none, and the picture a loop was read in
	// is not new.
	const uint64 settle_mask = (1ull << settle) - 1;
	std::vector<uint8> &state = state_buf;
	state.assign(n, 0);
	bool any_new = false;
	for (size_t i = 0; i < n; i++)
	{
		if (Moving(i))
		{
			state[i] = 3;
			continue;
		}
		if ((cell_history[i] & settle_mask) && !Looping(i))
			state[i] = 2;
		else if (cell_now[i] != cell_scanned[i] && !InLoop(i, cell_scanned[i]))
		{
			state[i] = 1;
			any_new = true;
		}
	}
	// Something started changing a moment ago: a screen being drawn, read
	// whole once done. What keeps changing past that (a walking sprite) is
	// motion and holds nothing back.
	const bool any_busy = std::find(state.begin(), state.end(), 2) != state.end();
	if (any_busy)
	{
		if (frame_no - last_busy > (uint64)settle)
			busy_since = frame_no;
		last_busy = frame_no;
	}
	const bool drawing = any_busy && frame_no - busy_since < (uint64)kDrawingFrames;
	// New areas (8-connected). One that something still changing touches
	// where it just changed is still being written (a typewriter): it waits.
	std::vector<int> &region = region_buf;
	std::vector<uint8> &held = held_buf;
	std::vector<size_t> &stack = stack_buf;
	region.assign(n, -1);
	held.clear();
	for (size_t i = 0; i < n && any_new; i++)
	{
		if (state[i] != 1 || region[i] >= 0)
			continue;
		const int id = (int)held.size();
		held.push_back(0);
		stack.assign(1, i);
		region[i] = id;
		while (!stack.empty())
		{
			const size_t q = stack.back();
			stack.pop_back();
			const int qr = (int)(q / cols), qk = (int)(q % cols);
			for (int oy = -1; oy <= 1; oy++)
				for (int ox = -1; ox <= 1; ox++)
				{
					const int r = qr + oy, k = qk + ox;
					if (r < 0 || r >= rows || k < 0 || k >= cols)
						continue;
					const size_t j = (size_t)r * cols + k;
					if (state[j] == 2 && cell_history[q])
						held[id] = 1;
					if (state[j] == 1 && region[j] < 0)
					{
						region[j] = id;
						stack.push_back(j);
					}
				}
		}
	}
	const bool any_held = std::find(held.begin(), held.end(), 1) != held.end();
	if (!any_held)
		holding = false;
	else if (!holding)
	{
		holding = true;
		hold_since = frame_no;
	}
	else if (frame_no - hold_since >= (uint64)kMaxHoldFrames)
		std::fill(held.begin(), held.end(), 0);   // something moves beside it for good

	Rect dirty;
	std::vector<size_t> fresh;
	if (forced)
		dirty = geo.crop;
	else
	{
		if (frame_no - last_submit < (uint64)min_interval || drawing)
			return false;
		for (size_t i = 0; i < n; i++)
			if (state[i] == 1 && !held[region[i]])
			{
				fresh.push_back(i);
				dirty = dirty.Union(cell_rect(i));
			}
		if (fresh.empty())
			return false;
		// A cursor or "more" arrow blinking by translated text is no new text.
		if (OnlyMarkersChanged(screen, pitch, fresh))
		{
			for (size_t i : fresh)
				cell_scanned[i] = cell_now[i];
			return false;
		}
	}

	if (ready && !ready())
		return false;

	Snapshot s;
	s.geo = geo;
	s.dirty = dirty;
	s.blinks = Blinks();
	for (size_t i = 0; i < n; i++)
		if (state[i] == 2)
			s.busy.push_back(cell_rect(i));
	s.forced = forced;
	s.serial = ++serial;
	s.px.resize((size_t)geo.crop.w * geo.crop.h);
	for (int y = 0; y < geo.crop.h; y++)
		memcpy(&s.px[(size_t)y * geo.crop.w], screen + (size_t)(geo.crop.y + y) * pitch + geo.crop.x,
		       geo.crop.w * sizeof(uint16));
	std::vector<uint16> px = s.px;
	if (!submit(s))
		return false;

	// What is still moving or being written is looked at again once it stops
	// (a sprite that walks off leaves the picture that was read). Each cell
	// keeps the pixels it was read with.
	const bool all = scanned_px.size() != px.size();
	if (all)
		scanned_px.swap(px);
	for (size_t i = 0; i < n; i++)
		if (forced || (state[i] != 2 && state[i] != 3 && !(state[i] == 1 && held[region[i]])))
		{
			cell_scanned[i] = cell_now[i];
			cell_px_read[i] = 1;
			if (all)
				continue;
			const Rect r = cell_rect(i);
			for (int y = r.y; y < r.Bottom(); y++)
			{
				const size_t at = (size_t)(y - geo.crop.y) * geo.crop.w + (r.x - geo.crop.x);
				memcpy(&scanned_px[at], &px[at], r.w * sizeof(uint16));
			}
		}
	last_submit = frame_no;
	holding = false;
	read_area = Rect();
	read_change = 0;
	read_serial = serial;   // the snapshot just handed over
	// Only what was just written, a few changes like typing (not a drift's burst).
	for (size_t i : fresh)
		if (cell_history[i] && PopCount(cell_history[i]) <= 6)
		{
			read_area = read_area.Union(Rect{ cell_rect(i).x - cw, cell_rect(i).y - ch, 3 * cw, 3 * ch });
			read_change = std::max(read_change, motion[i].last_change);
		}
	return true;
}

bool Overlay::NextTo(const Rect &text, size_t cell) const
{
	const Rect c{ geo.crop.x + (int)(cell % cols) * cw, geo.crop.y + (int)(cell / cols) * ch, cw, ch };
	return Rect{ text.x - cw, text.y - ch, text.w + 2 * cw, text.h + 2 * ch }.Intersects(c);
}

// Fast (scrolling, flapping) or drifting, and not back and forth.
bool Overlay::Moving(size_t i) const
{
	return PopCount(cell_history[i] & 0xFFFFFFFFull) >= kAnimatedChanges || (frame_no < motion[i].moving_until && !Looping(i));
}

// Changing, but back and forth between pictures it showed lately.
bool Overlay::Looping(size_t i) const
{
	return motion[i].repeats >= 1 && PopCount(cell_history[i]) >= 2;
}

// Whether `picture` is one the cell keeps going round (so no new text).
bool Overlay::InLoop(size_t i, uint64 picture) const
{
	const Motion &m = motion[i];
	if (m.repeats < kBlinkRepeats || !cell_history[i])
		return false;
	for (int s = 0; s < m.count; s++)
		if ((m.loop >> s & 1) && m.seen[s] == picture)
			return true;
	return false;
}

// Whether all that changed under a block since it was read is cells going round
// pictures they keep showing (a "more" arrow blinking in the box): no new text.
bool Overlay::OnlyBlinked(const Replacement &r) const
{
	if (grid_frame != frame_no || r.geo != geo)
		return false;
	Rect area = r.probe;
	for (const Page &p : r.pages)
		area = area.Union(p.area);
	bool blinked = false;
	for (size_t i = 0; i < cell_now.size(); i++)
	{
		const Rect cell{ geo.crop.x + (int)(i % cols) * cw, geo.crop.y + (int)(i / cols) * ch, cw, ch };
		if (!cell.Intersects(area) || cell_now[i] == cell_scanned[i])
			continue;
		if (!cell_scanned[i] || !InLoop(i, cell_now[i]) || !InLoop(i, cell_scanned[i]))
			return false;
		blinked = true;
	}
	return blinked;
}

bool Overlay::OnlyMarkersChanged(const uint16 *screen, int pitch, const std::vector<size_t> &cells) const
{
	const Rect &c = geo.crop;
	if (active.empty() || scanned_px.size() != (size_t)c.w * c.h)
		return false;
	auto in_marker = [&](int x, int y) {
		for (const Active &a : active)
			for (const Rect &m : a.r.markers)
				if (m.Contains(x, y))
					return true;
		return false;
	};
	for (size_t i : cells)
	{
		if (!cell_px_read[i])
			return false;   // never read: whatever it shows is news
		const Rect cell = Rect{ c.x + (int)(i % cols) * cw, c.y + (int)(i / cols) * ch, cw, ch }.Intersect(c);
		for (int y = cell.y; y < cell.Bottom(); y++)
			for (int x = cell.x; x < cell.Right(); x++)
			{
				// Shapes, not colours (a pulsing highlight changed nothing);
				// a mark's own pixels may change, and so its edge with the rest.
				const uint16 *s = screen + (size_t)y * pitch + x;
				const uint16 *o = &scanned_px[(size_t)(y - c.y) * c.w + (x - c.x)];
				const bool left = x > c.x && (s[0] == s[-1]) != (o[0] == o[-1]) && !in_marker(x - 1, y);
				const bool up = y > c.y && (s[0] == s[-pitch]) != (o[0] == o[-c.w]) && !in_marker(x, y - 1);
				if ((left || up) && !in_marker(x, y))
					return false;
			}
	}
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
	// Still plain, in whatever colour the palette gives it now.
	for (const BgRun &run : r.keep_bg)
	{
		const uint16 *p = screen + (size_t)run.y * pitch;
		for (int x = run.x0 + 1; x < run.x1; x++)
			if (p[x] != p[run.x0])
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
	const std::vector<Rect> blinks = in.empty() ? std::vector<Rect>() : Blinks();
	for (auto &r : in)
	{
		grew_by_text |= grew_pause && r.serial == grew_serial && NextTo(r.probe, grew_cell);
		if (r.again && r.geo == geo)
			Unread(r.probe);
		if (r.geo != geo || r.pages.empty())
			continue;
		if (!StillThere(r, screen, pitch) && !OnlyBlinked(r))
		{
			Unread(r.probe);   // changed while it was read: what is there now wasn't
			continue;
		}
		// Read before a mark was seen blinking, it took the mark for text: read
		// it again, once per mark (one the reader can't leave out stays in).
		bool stale = false;
		for (const Rect &b : blinks)
		{
			bool known = false;
			for (const Rect &m : r.markers)
				known |= m.Intersects(b);
			for (const Rect &done : reread_for)
				known |= done.Intersects(b);
			bool in_text = false;
			for (const Rect &p : r.probes)
				in_text |= p.Intersects(b);
			if (!known && in_text)
			{
				stale = true;
				reread_for.push_back(b);
			}
		}
		if (stale)
		{
			std::fill(cell_scanned.begin(), cell_scanned.end(), 0);
			std::fill(cell_px_read.begin(), cell_px_read.end(), 0);
			continue;
		}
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
	// What replaces gone text is read, even if it is a picture shown before
	// (a blinking mark the block took for text).
	active.erase(std::remove_if(active.begin(), active.end(), [&](const Active &a) {
		if (StillThere(a.r, screen, pitch) || OnlyBlinked(a.r))
			return false;
		Unread(a.r.probe);
		return true;
	}), active.end());
}

void Overlay::Unread(const Rect &r)
{
	for (size_t i = 0; i < cell_scanned.size(); i++)
		if (Rect{ geo.crop.x + (int)(i % cols) * cw, geo.crop.y + (int)(i / cols) * ch, cw, ch }.Intersects(r))
		{
			cell_scanned[i] = 0;
			cell_px_read[i] = 0;
		}
}

void Overlay::Paint(uint16 *screen, int pitch)
{
	auto page_of = [&](const Active &a) -> const Page & {
		const size_t n = a.r.pages.size();
		return a.r.pages[n > 1 ? (size_t)((frame_no / (uint64)std::max(1, a.r.page_frames)) % n) : 0];
	};
	auto at = [&](uint32 s) { return screen[(size_t)(s >> 16) * pitch + (s & 0xFFFF)]; };
	auto mix = [](uint16 a, uint16 b) {
		return (uint16)(((((a >> 11) + (b >> 11)) / 2) << 11) | (((((a >> 5) & 63) + ((b >> 5) & 63)) / 2) << 5) | (((a & 31) + (b & 31)) / 2));
	};
	// This frame's colours, all read before anything is painted over.
	for (auto &a : active)
	{
		const Page &pg = page_of(a);
		a.live = pg.color;
		if (pg.src.size() != pg.color.size())
			continue;
		for (size_t i = 0; i < a.live.size(); i++)
			if (pg.on[i] && pg.src[i] != kNoSrc)
				a.live[i] = pg.src2[i] != kNoSrc ? mix(at(pg.src[i]), at(pg.src2[i])) : at(pg.src[i]);
	}
	for (auto &a : active)
	{
		const Page &pg = page_of(a);
		const Rect &ar = pg.area;
		a.clean.resize((size_t)ar.w * ar.h);
		for (int y = 0; y < ar.h; y++)
		{
			uint16 *line = screen + (size_t)(ar.y + y) * pitch + ar.x;
			memcpy(&a.clean[(size_t)y * ar.w], line, ar.w * sizeof(uint16));
			const uint16 *color = &a.live[(size_t)y * ar.w];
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
	if (frame_end)
		frame_end();
	const Geometry g = CurrentGeometry(w, h);
	if (g != geo)
	{
		active.clear();
		ResetGrid(g);
	}
	frame_no++;
	for (auto &a : active)
		a.is_painted = false;   // the frame was drawn afresh

	// Fast-forward and rewind race through text: what is still on screen
	// stays translated, but nothing new is watched for or scanned. The grid
	// is watched first: a block isn't dropped for a mark blinking in it.
	const bool watch = !Settings.TurboMode && !Settings.Rewinding;
	if (watch)
		UpdateGrid(screen, pitch);
	TakePending(screen, pitch);
	Validate(screen, pitch);

	if (watch)
	{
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
