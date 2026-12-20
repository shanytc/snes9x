/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "layer_3d.hpp"

#include "snes9x.h"
#include "gfx.h"
#include "ppu.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace layer3d
{

namespace
{

struct Vec
{
	float x, y, z;
};

inline Vec operator+ (Vec a, Vec b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline Vec operator- (Vec a, Vec b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline Vec operator* (Vec a, float s) { return { a.x * s, a.y * s, a.z * s }; }
inline float Dot (Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec Cross (Vec a, Vec b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }

const float kGap   = 40.0f;    // between planes at spread 1, in SNES lines
const float kStack = 240.0f;   // the deepest the stack gets at spread 1: many planes sit closer
const float kNear  = 4.0f;     // the closest a plane is drawn to the eye
const float kLens  = 1.5f;     // focal length in frame heights: a plane this many plane heights off fills the frame
const int   kMaxPlanes = 16;   // backdrop, BG1-4 high and low, OBJ 0-3: 13 at most
const int   kBand  = 8;        // rows a worker takes at a time
const int   kChunks = 8;       // depth: each layer's walls are found in this many strips of rows at once

const char *const kNames[S9X_LAYER_COUNT] = { "BG1", "BG2", "BG3", "BG4", "OBJ", "Backdrop" };

uint16_t LayerColour (int l)
{
	switch (l)
	{
		case S9X_LAYER_BG1: return BUILD_PIXEL(31, 10, 10);
		case S9X_LAYER_BG2: return BUILD_PIXEL(10, 28, 10);
		case S9X_LAYER_BG3: return BUILD_PIXEL(10, 18, 31);
		case S9X_LAYER_BG4: return BUILD_PIXEL(31, 28,  6);
		case S9X_LAYER_OBJ: return BUILD_PIXEL(31, 10, 31);
		default:            return BUILD_PIXEL(18, 18, 18);
	}
}

void Line (uint16_t *dst, int pitch, int w, int h, float x0, float y0, float x1, float y1, uint16_t colour)
{
	const int steps = (int) std::ceil(std::max(std::fabs(x1 - x0), std::fabs(y1 - y0)));
	if (steps <= 0 || steps > 4 * (w + h))
		return;
	const float sx = (x1 - x0) / steps, sy = (y1 - y0) / steps;
	for (int i = 0; i <= steps; i++, x0 += sx, y0 += sy)
	{
		const int x = (int) std::floor(x0), y = (int) std::floor(y0);
		if (x >= 0 && x < w && y >= 0 && y < h)
			dst[y * pitch + x] = colour;
	}
}

// The sides of an extruded pixel, lit from the top left; the face keeps its colour.
enum { kFace, kLeft, kRight, kTop, kBottom };

inline uint16_t Half (uint16_t c)
{
	return (uint16_t) ((c & RGB_REMOVE_LOW_BITS_MASK) >> 1);
}

inline uint16_t Shade (uint16_t c, int side)
{
	const uint16_t h = Half(c), q = Half(h), e = Half(q);
	switch (side)
	{
		case kLeft:   return (uint16_t) (h + q);   // 3/4
		case kRight:  return (uint16_t) (h + e);   // 5/8
		case kTop:    return (uint16_t) (c - e);   // 7/8
		case kBottom: return h;                    // 1/2
		default:      return c;
	}
}

// The rows of a plane are independent: workers draw bands of them beside the caller.
class Workers
{
public:
	static Workers &Get ()
	{
		static Workers *w = new Workers;   // never destroyed: the workers sleep until the process ends
		return *w;
	}

	// fn(i) for i in [0, count), shared with the caller; back when all are done.
	void Run (int count, const std::function<void(int)> &fn)
	{
		if (threads.empty() || count < 2)
		{
			for (int i = 0; i < count; i++)
				fn(i);
			return;
		}
		{
			std::lock_guard<std::mutex> lock(m);
			job = &fn;
			total = count;
			next = 0;
			busy = (int) threads.size();
			generation++;
		}
		wake.notify_all();
		Work(fn, count);
		std::unique_lock<std::mutex> lock(m);
		done.wait(lock, [this] { return busy == 0; });
		job = nullptr;
	}

private:
	Workers ()
	{
		const unsigned cores = std::max(1u, std::thread::hardware_concurrency());
		const unsigned n = std::min(4u, cores - 1);   // the emulation keeps a core of its own
		for (unsigned i = 0; i < n; i++)
			threads.emplace_back([this] { Loop(); });
	}

	void Work (const std::function<void(int)> &fn, int count)
	{
		for (int i; (i = next.fetch_add(1)) < count; )
			fn(i);
	}

	void Loop ()
	{
		uint64_t seen = 0;
		for (;;)
		{
			const std::function<void(int)> *fn;
			int count;
			{
				std::unique_lock<std::mutex> lock(m);
				wake.wait(lock, [&] { return generation != seen; });
				seen = generation;
				fn = job;
				count = total;
			}
			Work(*fn, count);
			std::lock_guard<std::mutex> lock(m);
			if (--busy == 0)
				done.notify_one();
		}
	}

	std::vector<std::thread> threads;
	std::mutex m;
	std::condition_variable wake, done;
	const std::function<void(int)> *job = nullptr;
	int total = 0, busy = 0;
	uint64_t generation = 0;
	std::atomic<int> next{ 0 };
};

struct Plane
{
	int		layer;
	uint8	z;          // the depth its pixels were drawn at: one priority of the layer
	char	name[16];
	Vec		centre;     // eye space
	float	depth;      // the centre's distance, for back-to-front order
};

// One frame's camera and texture, as every row needs them.
struct Frame
{
	float f, cx, cy, a, b0;
	Vec ex, ey, ez;
	float Ku, Kv;            // texels per world unit across and down
	unsigned tw, th;
	uint32 ppl;
};

// One plane as its rows need it.
struct Draw
{
	const uint16_t *pix;
	const uint8 *dep;
	uint8 pz;
	bool whole;              // all of it in front of the eye: drawn inside its outline
	int npoly;
	float px[4], py[4];      // its outline on screen, when whole
	float nO;                // the distance along its normal to its centre (flat) or face (depth)
	float ku, kv;
	const uint8_t *lev;      // depth: each texel's height level (0: none)
	uint8_t level;           // the level a face pass draws
	uint16_t id;             // AntiAliasing: the surface it draws, telling its edges
};

// The pixels of row y inside a convex outline of n corners; false: none.
bool PolySpan (const float *px, const float *py, int n, int y, int w, int *x0, int *x1)
{
	const float yc = y + 0.5f;
	float lo = 1e30f, hi = -1e30f;
	for (int i = 0; i < n; i++)
	{
		const int j = (i + 1) % n;
		if ((py[i] <= yc && yc < py[j]) || (py[j] <= yc && yc < py[i]))
		{
			const float xe = px[i] + (yc - py[i]) * (px[j] - px[i]) / (py[j] - py[i]);
			lo = std::min(lo, xe);
			hi = std::max(hi, xe);
		}
	}
	if (lo > hi)
		return false;
	*x0 = std::max(0, (int) std::ceil(lo - 0.5f));
	*x1 = std::min(w - 1, (int) std::floor(hi - 0.5f));
	return *x0 <= *x1;
}

// The pixels of row y inside a plane's outline (all of the row when it is not whole).
bool Span (const Draw &d, int y, int w, int *x0, int *x1)
{
	*x0 = 0;
	*x1 = w - 1;
	return !d.whole || PolySpan(d.px, d.py, d.npoly, y, w, x0, x1);
}

// Eye ray through pixel (x, y): d = (a x + b0, e, 1). Where it meets the plane, texel
// u = su (d.ex) / (d.ez) + ku, v likewise: three sums and a divide a pixel.
void FlatRow (const Frame &F, const Draw &D, int y, int x0, int x1, uint16_t *row, uint16_t *idr)
{
	const float e = -(y + 0.5f - F.cy) / F.f;
	const float dx = F.ez.x * F.a, ux = F.ex.x * F.a, vx = F.ey.x * F.a;
	float den = F.ez.x * F.b0 + F.ez.y * e + F.ez.z + dx * x0;
	float nu  = F.ex.x * F.b0 + F.ex.y * e + F.ex.z + ux * x0;
	float nv  = F.ey.x * F.b0 + F.ey.y * e + F.ey.z + vx * x0;
	const float su = D.nO * F.Ku, sv = -D.nO * F.Kv;

	for (int x = x0; x <= x1; x++, den += dx, nu += ux, nv += vx)
	{
		const float r = 1.0f / den;
		if (!D.whole && D.nO * r <= kNear)   // behind the eye, or too close
			continue;
		const float tu = su * nu * r + D.ku, tv = sv * nv * r + D.kv;
		if (tu < 0.0f || tv < 0.0f)
			continue;
		const unsigned ix = (unsigned) tu, iy = (unsigned) tv;
		if (ix >= F.tw || iy >= F.th)
			continue;
		const uint32 off = iy * F.ppl + ix;
		if (D.dep[off] == D.pz)
		{
			row[x] = D.pix[off];
			if (idr)
				idr[x] = D.id;
		}
	}
}

// Apply Depth: a wall of a layer, a quad standing on its outline through its thickness.
struct PWall
{
	float sx[8], sy[8];      // on screen, cut at the near plane
	int np, y0, y1;
	Vec N;
	float NQ;                // its plane: Dot(N, P) = NQ, eye space
	float inU, inV;          // half a texel into the solid side, for the colour
	int shade;
	int light;               // Smoothing: how bright, of 32, by how it faces the light; -1: by shade
	uint16_t id;             // AntiAliasing: the surface it is
};

// A plane's point at texel (u, v), s along its normal from its centre O.
inline Vec TexelPoint (const Frame &F, const Vec &O, float u, float v, float s)
{
	return O + F.ex * ((u - F.tw * 0.5f) / F.Ku) - F.ey * ((v - F.th * 0.5f) / F.Kv) + F.ez * s;
}

// The wall from texel-grid point a to b (the solid on its right), a quad from s0 to s1 along
// the plane's normal, if it faces the eye. lit: shaded smoothly by how it faces the light.
void AddWall (const Frame &F, const Vec &O, float s0, float s1, float par, int h, float au, float av, float bu,
              float bv, bool lit, std::vector<PWall> &out)
{
	auto Pt = [&](float u, float v, float s) { return TexelPoint(F, O, u, v, s); };
	{
		const float du = bu - au, dv = bv - av, len = std::sqrt(du * du + dv * dv);
		if (len <= 0.0f)
			return;
		const float nu = dv / len, nv = -du / len;   // out of the solid, in texels
		const Vec Q = Pt(au, av, 0.0f);
		Vec N = Cross(F.ez, Pt(bu, bv, 0.0f) - Q);
		if (Dot(N, F.ex * (nu / F.Ku) - F.ey * (nv / F.Kv)) < 0.0f)
			N = N * -1.0f;
		const float NQ = Dot(N, Q);
		if (NQ >= 0.0f)   // faces away from the eye
			return;
		const Vec q[4] = { Pt(au, av, s0), Pt(bu, bv, s0), Pt(bu, bv, s1), Pt(au, av, s1) };
		Vec c[8];
		int m = 0;
		for (int i = 0; i < 4; i++)   // what lies behind the near plane is cut off
		{
			const Vec &a = q[i], &b = q[(i + 1) & 3];
			if (a.z > kNear)
				c[m++] = a;
			if ((a.z > kNear) != (b.z > kNear))
				c[m++] = a + (b - a) * ((kNear - a.z) / (b.z - a.z));
		}
		if (m < 3)
			return;
		PWall W;
		W.np = m;
		float lo = 1e30f, hi = -1e30f;
		for (int i = 0; i < m; i++)
		{
			const float z = std::max(c[i].z, kNear);
			W.sx[i] = F.cx + F.f * c[i].x / (z * par);
			W.sy[i] = F.cy - F.f * c[i].y / z;
			lo = std::min(lo, W.sy[i]);
			hi = std::max(hi, W.sy[i]);
		}
		W.y0 = std::max(0, (int) std::ceil(lo - 0.5f));
		W.y1 = std::min(h - 1, (int) std::floor(hi - 0.5f));
		if (W.y0 > W.y1)
			return;
		W.N = N;
		W.NQ = NQ;
		W.inU = -nu * 0.5f;
		W.inV = -nv * 0.5f;
		W.shade = std::fabs(nu) >= std::fabs(nv) ? (nu < 0.0f ? kLeft : kRight) : (nv < 0.0f ? kTop : kBottom);
		W.light = lit ? (int) (22.0f + 6.0f * (nu * -0.6f + nv * -0.8f)) : -1;   // the light at the top left
		out.push_back(W);
	}
}

// Every wall, in one strip of rows, of the outline of the texels at level minLevel or higher
// that faces the eye: the outline read off in straight runs, each a quad from s0 to s1.
void BuildWalls (const Frame &F, const Vec &O, const uint8_t *lev, uint8_t minLevel, float s0, float s1, float par,
                 int w, int h, int chunk, std::vector<PWall> &out)
{
	out.clear();
	const int Wd = (int) F.tw, Ht = (int) F.th, ppl = (int) F.ppl;
	const int rows = (Ht + kChunks - 1) / kChunks, ya = chunk * rows, yb = std::min(Ht, ya + rows);
	if (ya >= Ht)
		return;
	auto emit = [&](float au, float av, float bu, float bv) {
		AddWall(F, O, s0, s1, par, h, au, av, bu, bv, false, out);
	};

	auto solid = [&](int x, int y) { return lev[y * ppl + x] >= minLevel; };
	thread_local std::vector<int> start, kind;   // per column boundary: the run going down it
	start.assign(Wd + 1, 0);
	kind.assign(Wd + 1, 0);
	for (int y = ya; y <= yb; y++)
	{
		for (int x = 0; x <= Wd; x++)   // walls down a column boundary: 1 solid right of it, 2 left
		{
			int o = 0;
			if (y < yb)
			{
				const bool l = x > 0 && solid(x - 1, y), r = x < Wd && solid(x, y);
				o = r && !l ? 1 : l && !r ? 2 : 0;
			}
			if (o != kind[x])
			{
				if (kind[x] == 1)
					emit((float) x, (float) y, (float) x, (float) start[x]);
				else if (kind[x] == 2)
					emit((float) x, (float) start[x], (float) x, (float) y);
				kind[x] = o;
				start[x] = y;
			}
		}
		if (y == yb && yb < Ht)   // that row boundary is the next strip's
			break;
		int run = 0, from = 0;   // walls along this row boundary: 1 solid below it, 2 above
		for (int x = 0; x <= Wd; x++)
		{
			int o = 0;
			if (x < Wd)
			{
				const bool a = y > 0 && solid(x, y - 1), b = y < Ht && solid(x, y);
				o = b && !a ? 1 : a && !b ? 2 : 0;
			}
			if (o != run)
			{
				if (run == 1)
					emit((float) from, (float) y, (float) x, (float) y);
				else if (run == 2)
					emit((float) x, (float) y, (float) from, (float) y);
				run = o;
				from = x;
			}
		}
	}
}

// ---- Smoothing: each layer's outline traced, its steps straightened, its corners rounded.

const float kStraighten = 0.6f;   // steps of up to this many texels become slopes

struct Loop { std::vector<int> u, v; };
struct FLoop { std::vector<float> u, v; };

// An edge of a face's smoothed outline on screen.
struct SEdge
{
	float x0, y0, x1, y1;
	int ya, yb;   // the rows it crosses
};

// The outline of the texels at level minLevel or higher as closed loops on the texel grid, the
// solid on the right.
void Trace (const uint8_t *lev, int ppl, int W, int H, uint8_t minLevel, std::vector<Loop> &loops)
{
	const int VW = W + 1, NV = VW * (H + 1);
	// Kept between frames: tracing uses up every edge, so all are -1 again after.
	thread_local std::vector<int> out1, out2;
	if ((int) out1.size() < NV)
	{
		out1.assign(NV, -1);
		out2.assign(NV, -1);
	}
	auto solid = [&](int x, int y) { return lev[y * ppl + x] >= minLevel; };
	auto add = [&](int x0, int y0, int x1, int y1) {
		const int a = y0 * VW + x0, b = y1 * VW + x1;
		if (out1[a] < 0)
			out1[a] = b;
		else
			out2[a] = b;
	};
	for (int y = 0; y < H; y++)
		for (int x = 0; x <= W; x++)
		{
			const bool l = x > 0 && solid(x - 1, y), r = x < W && solid(x, y);
			if (r && !l)
				add(x, y + 1, x, y);
			else if (l && !r)
				add(x, y, x, y + 1);
		}
	for (int y = 0; y <= H; y++)
		for (int x = 0; x < W; x++)
		{
			const bool a = y > 0 && solid(x, y - 1), b = y < H && solid(x, y);
			if (b && !a)
				add(x, y, x + 1, y);
			else if (a && !b)
				add(x + 1, y, x, y);
		}
	loops.clear();
	for (int s = 0; s < NV; s++)
		while (out1[s] >= 0)
		{
			Loop L;
			int cur = s, dx = 0, dy = 0;
			for (int guard = 0; guard < 4 * NV; guard++)
			{
				int t = out1[cur];
				if (t < 0)
					break;
				if (out2[cur] >= 0 && (dx || dy))   // two pixels touching at a corner: turn right
				{
					const int t2 = out2[cur];
					if (t2 % VW - cur % VW == -dy && t2 / VW - cur / VW == dx)
						t = t2;
				}
				if (t == out1[cur])
				{
					out1[cur] = out2[cur];
					out2[cur] = -1;
				}
				else
					out2[cur] = -1;
				L.u.push_back(cur % VW);
				L.v.push_back(cur / VW);
				dx = t % VW - cur % VW;
				dy = t / VW - cur / VW;
				cur = t;
				if (cur == s)
					break;
			}
			loops.push_back(std::move(L));
		}
}

float SegmentDistance (float px, float py, float ax, float ay, float bx, float by)
{
	const float dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
	const float t = l2 > 0.0f ? std::max(0.0f, std::min(1.0f, ((px - ax) * dx + (py - ay) * dy) / l2)) : 0.0f;
	const float ex = ax + t * dx - px, ey = ay + t * dy - py;
	return std::sqrt(ex * ex + ey * ey);
}

// A loop's corners, pixel steps straightened (Ramer-Douglas-Peucker), then its corners cut
// back twice: round where the pixels were square. Points on the layer's border stay put, so
// its frame keeps its square corners and straight sides.
void SmoothLoop (const Loop &L, int W, int H, float corner, FLoop &out)
{
	out.u.clear();
	out.v.clear();
	auto border = [&](float u, float v) {
		return u <= 1e-3f || v <= 1e-3f || u >= W - 1e-3f || v >= H - 1e-3f;
	};
	const int n = (int) L.u.size();
	std::vector<int> keep;
	for (int i = 0; i < n; i++)
	{
		const int a = (i + n - 1) % n, b = (i + 1) % n;
		if (L.u[i] - L.u[a] != L.u[b] - L.u[i] || L.v[i] - L.v[a] != L.v[b] - L.v[i])
			keep.push_back(i);
	}
	const int m = (int) keep.size();
	if (m < 3)
		return;
	auto U = [&](int i) { return (float) L.u[keep[i % m]]; };
	auto V = [&](int i) { return (float) L.v[keep[i % m]]; };

	// Kept for certain: the first corner, the one farthest from it, and those on the border.
	std::vector<char> on(m, 0);
	on[0] = 1;
	int farthest = 0;
	float best = -1.0f;
	for (int i = 1; i < m; i++)
	{
		const float du = U(i) - U(0), dv = V(i) - V(0);
		if (du * du + dv * dv > best)
		{
			best = du * du + dv * dv;
			farthest = i;
		}
		if (border(U(i), V(i)))
			on[i] = 1;
	}
	on[farthest] = 1;
	std::vector<std::pair<int, int>> todo;
	for (int i = 0, prev = 0; i <= m; i++)
		if (i == m || (i > 0 && on[i]))
		{
			todo.push_back({ prev, i });
			prev = i;
		}
	while (!todo.empty())
	{
		const auto [i, j] = todo.back();
		todo.pop_back();
		int k = -1;
		float worst = kStraighten;
		for (int q = i + 1; q < j; q++)
		{
			const float d = SegmentDistance(U(q), V(q), U(i), V(i), U(j), V(j));
			if (d > worst)
			{
				worst = d;
				k = q;
			}
		}
		if (k >= 0)
		{
			on[k] = 1;
			todo.push_back({ i, k });
			todo.push_back({ k, j });
		}
	}
	std::vector<float> u, v;
	for (int i = 0; i < m; i++)
		if (on[i])
		{
			u.push_back(U(i));
			v.push_back(V(i));
		}

	// Each corner cut a fixed distance along both its edges (at most half of either), twice:
	// round at the scale of a pixel however long the edges are.
	for (int pass = 0; pass < 2; pass++)
	{
		const float r = pass == 0 ? corner : corner * 0.5f;
		const int c = (int) u.size();
		out.u.clear();
		out.v.clear();
		for (int i = 0; i < c; i++)
		{
			if (border(u[i], v[i]))
			{
				out.u.push_back(u[i]);
				out.v.push_back(v[i]);
				continue;
			}
			const int p = (i + c - 1) % c, q = (i + 1) % c;
			const float pu = u[p] - u[i], pv = v[p] - v[i], qu = u[q] - u[i], qv = v[q] - v[i];
			const float lp = std::sqrt(pu * pu + pv * pv), lq = std::sqrt(qu * qu + qv * qv);
			const float sp = lp > 0.0f ? std::min(r, lp * 0.5f) / lp : 0.0f, sq = lq > 0.0f ? std::min(r, lq * 0.5f) / lq : 0.0f;
			out.u.push_back(u[i] + pu * sp);
			out.v.push_back(v[i] + pv * sp);
			out.u.push_back(u[i] + qu * sq);
			out.v.push_back(v[i] + qv * sq);
		}
		if (pass == 0)
		{
			u = out.u;
			v = out.v;
		}
	}
}

// One slice of a slab's loops for Smoothing: rounded, as its face's edges on screen (the face at
// `face` along the normal) and, with depth, as walls from s0 to s1.
void SmoothLoops (const Frame &F, const Vec &O, const std::vector<Loop> &loops, int chunk, float face, bool solid,
                  float s0, float s1, float corner, float par, int h, std::vector<SEdge> &edges, bool *faceWhole,
                  std::vector<PWall> &walls)
{
	thread_local FLoop sm;
	edges.clear();
	walls.clear();
	*faceWhole = true;
	for (size_t li = chunk; li < loops.size(); li += kChunks)
	{
		SmoothLoop(loops[li], (int) F.tw, (int) F.th, corner, sm);
		const int m = (int) sm.u.size();
		if (m < 3)
			continue;
		float pxp = 0.0f, pyp = 0.0f;
		for (int i = 0; i <= m; i++)
		{
			const int j = i % m;
			const Vec P = TexelPoint(F, O, sm.u[j], sm.v[j], face);
			if (P.z <= kNear)
				*faceWhole = false;
			const float z = std::max(P.z, kNear);
			const float px = F.cx + F.f * P.x / (z * par), py = F.cy - F.f * P.y / z;
			if (i > 0)
			{
				SEdge E = { pxp, pyp, px, py, 0, 0 };
				E.ya = std::max(0, (int) std::ceil(std::min(pyp, py) - 0.5f));
				E.yb = std::min(h - 1, (int) std::floor(std::max(pyp, py) - 0.5f));
				if (E.ya <= E.yb)
					edges.push_back(E);
				if (solid)
				{
					const int p = (i - 1) % m;
					AddWall(F, O, s0, s1, par, h, sm.u[p], sm.v[p], sm.u[j], sm.v[j], true, walls);
				}
			}
			pxp = px;
			pyp = py;
		}
	}
}

// Smoothing: a texel's colour, or where the rounded outline takes in an empty texel, a solid
// neighbour's; false: none near.
inline bool NearColour (const Frame &F, const Draw &D, int x, int y, uint16_t *colour)
{
	static const int nx[8] = { -1, 1, 0, 0, -1, 1, -1, 1 }, ny[8] = { 0, 0, -1, 1, -1, -1, 1, 1 };
	const uint32 off = (uint32) y * F.ppl + x;
	if (D.dep[off] == D.pz)
	{
		*colour = D.pix[off];
		return true;
	}
	for (int i = 0; i < 8; i++)
	{
		const int xx = x + nx[i], yy = y + ny[i];
		if (xx >= 0 && yy >= 0 && xx < (int) F.tw && yy < (int) F.th && D.dep[(uint32) yy * F.ppl + xx] == D.pz)
		{
			*colour = D.pix[(uint32) yy * F.ppl + xx];
			return true;
		}
	}
	return false;
}

// Smoothing: the face inside its rounded outline (zr: behind what is nearer; null: flat).
void SmoothFaceRow (const Frame &F, const Draw &D, int y, int x0, int x1, uint16_t *row, float *zr, uint16_t *idr)
{
	const float e = -(y + 0.5f - F.cy) / F.f;
	const float dx = F.ez.x * F.a, ux = F.ex.x * F.a, vx = F.ey.x * F.a;
	float den = F.ez.x * F.b0 + F.ez.y * e + F.ez.z + dx * x0;
	float nu  = F.ex.x * F.b0 + F.ex.y * e + F.ex.z + ux * x0;
	float nv  = F.ey.x * F.b0 + F.ey.y * e + F.ey.z + vx * x0;
	const float su = D.nO * F.Ku, sv = -D.nO * F.Kv;

	for (int x = x0; x <= x1; x++, den += dx, nu += ux, nv += vx)
	{
		const float r = 1.0f / den, t = D.nO * r;
		if (t <= kNear || (zr && t >= zr[x]))
			continue;
		const float tu = su * nu * r + D.ku, tv = sv * nv * r + D.kv;
		if (tu < 0.0f || tv < 0.0f)
			continue;
		const unsigned ix = (unsigned) tu, iy = (unsigned) tv;
		if (ix >= F.tw || iy >= F.th)
			continue;
		uint16_t colour;
		if (NearColour(F, D, (int) ix, (int) iy, &colour))
		{
			row[x] = colour;
			if (zr)
				zr[x] = t;
			if (idr)
				idr[x] = D.id;
		}
	}
}

inline uint16_t Light (uint16_t c, int k)
{
	int r, g, b;
	DECOMPOSE_PIXEL(c, r, g, b);
	return (uint16_t) BUILD_PIXEL((r * k) >> 5, (g * k) >> 5, (b * k) >> 5);
}

// Depth: the face toward the eye, as the flat plane but behind what is nearer.
void FaceRow (const Frame &F, const Draw &D, int y, int x0, int x1, uint16_t *row, float *zr, uint16_t *idr)
{
	const float e = -(y + 0.5f - F.cy) / F.f;
	const float dx = F.ez.x * F.a, ux = F.ex.x * F.a, vx = F.ey.x * F.a;
	float den = F.ez.x * F.b0 + F.ez.y * e + F.ez.z + dx * x0;
	float nu  = F.ex.x * F.b0 + F.ex.y * e + F.ex.z + ux * x0;
	float nv  = F.ey.x * F.b0 + F.ey.y * e + F.ey.z + vx * x0;
	const float su = D.nO * F.Ku, sv = -D.nO * F.Kv;

	for (int x = x0; x <= x1; x++, den += dx, nu += ux, nv += vx)
	{
		const float r = 1.0f / den, t = D.nO * r;
		if (t <= kNear || t >= zr[x])
			continue;
		const float tu = su * nu * r + D.ku, tv = sv * nv * r + D.kv;
		if (tu < 0.0f || tv < 0.0f)
			continue;
		const unsigned ix = (unsigned) tu, iy = (unsigned) tv;
		if (ix >= F.tw || iy >= F.th)
			continue;
		const uint32 off = iy * F.ppl + ix;
		if (D.lev[off] == D.level)
		{
			row[x] = D.pix[off];
			zr[x] = t;
			if (idr)
				idr[x] = D.id;
		}
	}
}

// Depth: a wall's pixels on row y, each the colour of the column it stands on, shaded.
void WallRow (const Frame &F, const Draw &D, const PWall &W, int y, int x0, int x1, uint16_t *row, float *zr,
              uint16_t *idr)
{
	const float e = -(y + 0.5f - F.cy) / F.f;
	const float dN = W.N.x * F.a, ux = F.ex.x * F.a * F.Ku, vx = F.ey.x * F.a * F.Kv;
	float den = W.N.x * F.b0 + W.N.y * e + W.N.z + dN * x0;
	float nu  = (F.ex.x * F.b0 + F.ex.y * e + F.ex.z) * F.Ku + ux * x0;   // d.ex in texels
	float nv  = (F.ey.x * F.b0 + F.ey.y * e + F.ey.z) * F.Kv + vx * x0;
	const int tw = (int) F.tw - 1, th = (int) F.th - 1;

	for (int x = x0; x <= x1; x++, den += dN, nu += ux, nv += vx)
	{
		const float t = W.NQ / den;
		if (t <= kNear || t >= zr[x])
			continue;
		const int iu = std::min(tw, std::max(0, (int) std::floor(D.ku + t * nu + W.inU)));
		const int iv = std::min(th, std::max(0, (int) std::floor(D.kv - t * nv + W.inV)));
		if (W.light >= 0)
		{
			uint16_t colour;
			if (!NearColour(F, D, iu, iv, &colour))
				continue;
			row[x] = Light(colour, W.light);
		}
		else
			row[x] = Shade(D.pix[(uint32) iv * F.ppl + iu], W.shade);
		zr[x] = t;
		if (idr)
			idr[x] = W.id;
	}
}

// ---- Apply AntiAliasing: FXAA on the edges where one surface meets another or the background,
// the pixel art inside each surface left as it is.

inline int Luma (uint16_t c)   // 0-248
{
	int r, g, b;
	DECOMPOSE_PIXEL(c, r, g, b);
	return 2 * r + 5 * g + b;
}

inline uint16_t Mix (uint16_t a, uint16_t b, float t)   // a toward b by t, 0-1
{
	int ar, ag, ab, br, bg, bb;
	DECOMPOSE_PIXEL(a, ar, ag, ab);
	DECOMPOSE_PIXEL(b, br, bg, bb);
	const int k = (int) (t * 256.0f + 0.5f);
	return (uint16_t) BUILD_PIXEL(ar + (br - ar) * k / 256, ag + (bg - ag) * k / 256, ab + (bb - ab) * k / 256);
}

// ids: the surface each pixel of dst came from (0: the background).
void AntiAlias (uint16_t *dst, int pitch, int w, int h, const uint16_t *ids)
{
	static std::vector<uint16_t> src;
	static std::vector<uint8_t> luma;
	src.resize((size_t) w * h);
	luma.resize((size_t) w * h);
	const int bands = (h - 1) / kBand + 1;
	Workers::Get().Run(bands, [&](int band) {
		for (int y = band * kBand; y < std::min(h, (band + 1) * kBand); y++)
			for (int x = 0; x < w; x++)
			{
				const uint16_t c = dst[y * pitch + x];
				src[(size_t) y * w + x] = c;
				luma[(size_t) y * w + x] = (uint8_t) Luma(c);
			}
	});

	static const int steps[] = { 1, 2, 3, 4, 5, 7, 9, 11, 13, 17, 25 };   // FXAA's widening search along an edge
	Workers::Get().Run(bands, [&](int band) {
		auto L = [&](int x, int y) {
			x = std::max(0, std::min(w - 1, x));
			y = std::max(0, std::min(h - 1, y));
			return (int) luma[(size_t) y * w + x];
		};
		for (int y = band * kBand; y < std::min(h, (band + 1) * kBand); y++)
			for (int x = 0; x < w; x++)
			{
				const size_t p = (size_t) y * w + x;
				const uint16_t id = ids[p];
				if ((x == 0 || ids[p - 1] == id) && (x == w - 1 || ids[p + 1] == id) &&
				    (y == 0 || ids[p - w] == id) && (y == h - 1 || ids[p + w] == id))
					continue;   // inside one surface
				const int M = L(x, y), N = L(x, y - 1), S = L(x, y + 1), Wl = L(x - 1, y), E = L(x + 1, y);
				const int lo = std::min(std::min(M, std::min(N, S)), std::min(Wl, E));
				const int hi = std::max(std::max(M, std::max(N, S)), std::max(Wl, E));
				const int range = hi - lo;
				if (range < std::max(8, hi / 8))   // no contrast to smooth
					continue;
				const int NW = L(x - 1, y - 1), NE = L(x + 1, y - 1), SW = L(x - 1, y + 1), SE = L(x + 1, y + 1);
				const int across = std::abs(N + S - 2 * M) * 2 + std::abs(NE + SE - 2 * E) + std::abs(NW + SW - 2 * Wl);
				const int down = std::abs(Wl + E - 2 * M) * 2 + std::abs(NW + NE - 2 * N) + std::abs(SW + SE - 2 * S);
				const bool horz = across >= down;   // the edge runs across: it is blended up or down
				const int l1 = horz ? N : Wl, l2 = horz ? S : E;
				const int g1 = std::abs(l1 - M), g2 = std::abs(l2 - M);
				const int side = g1 >= g2 ? -1 : 1;   // toward the steeper neighbour
				const float grad = (float) std::max(g1, g2), local = (M + (side < 0 ? l1 : l2)) * 0.5f;
				const int ax = horz ? 1 : 0, ay = horz ? 0 : 1, cx = horz ? 0 : side, cy = horz ? side : 0;

				// Along the edge both ways to where it ends: the brightness between this line and the next.
				float endN = local, endP = local;
				int dN = 0, dP = 0;
				bool doneN = false, doneP = false;
				for (int st : steps)
				{
					if (!doneN)
					{
						endN = 0.5f * (L(x - ax * st, y - ay * st) + L(x - ax * st + cx, y - ay * st + cy));
						dN = st;
						doneN = std::fabs(endN - local) >= grad * 0.25f;
					}
					if (!doneP)
					{
						endP = 0.5f * (L(x + ax * st, y + ay * st) + L(x + ax * st + cx, y + ay * st + cy));
						dP = st;
						doneP = std::fabs(endP - local) >= grad * 0.25f;
					}
					if (doneN && doneP)
						break;
				}
				const float end = dN < dP ? endN : endP;
				float offset = ((end - local < 0.0f) != (M < local)) ? 0.5f - (float) std::min(dN, dP) / (dN + dP) : 0.0f;
				// A pixel standing out from all around it, thinner than an edge.
				const float around = (2.0f * (N + S + Wl + E) + NW + NE + SW + SE) / 12.0f;
				float sub = std::min(1.0f, std::fabs(around - M) / range);
				sub = (-2.0f * sub + 3.0f) * sub * sub;
				offset = std::max(offset, sub * sub * 0.75f);
				if (offset <= 0.0f)
					continue;
				const int xo = std::max(0, std::min(w - 1, x + cx)), yo = std::max(0, std::min(h - 1, y + cy));
				dst[y * pitch + x] = Mix(src[p], src[(size_t) yo * w + xo], offset);
			}
	});
}

// ---- Depth by tile: each texel of a plane its own thickness, the plane a slab for each.

const int kMaxLevels = 8;   // the distinct thicknesses a plane keeps

// A layer's own thickness, from the Settings.
int LayerDepth (const Options &o, int layer)
{
	return std::max(kLayerDepthMin, std::min(kLayerDepthMax, o.layerDepth[layer]));
}

// Every texel of a plane a thickness: its layer's; a solid tile's (a BG tile whose every pixel
// on screen is the plane's), a share of that; or a sprite's, the layer's scaled by its width.
// The plane's levels are its distinct thicknesses, thinnest first, none past `cap`; lev gets
// each texel's level (0: not the plane's). thick holds a thickness plus one (0: not the plane's).
int PlaneHeights (const SLayerCapture &c, int layer, uint8 pz, const Options &o, float cap, uint8_t *lev,
                  float heights[kMaxLevels])
{
	const int W = c.Width, H = c.Height, ppl = c.PPL;
	const uint8 *dep = c.Depth[layer];
	thread_local std::vector<uint8_t> thick;
	thick.assign((size_t) ppl * H, 0);
	const int base = o.depth ? LayerDepth(o, layer) : 0;
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++)
			if (dep[y * ppl + x] == pz)
				thick[y * ppl + x] = (uint8_t) (base + 1);

	const int wide = std::max(0, (c.Columns - SNES_WIDTH) / 2);   // widescreen columns each side
	if (o.depth && o.tiles && layer < S9X_LAYER_OBJ)
	{
		// The tiles on each line's grid: counted where on screen, and where the plane's.
		thread_local std::vector<uint16_t> total, filled;
		total.assign(1 << 14, 0);
		filled.assign(1 << 14, 0);
		auto cell = [&](int x, int y) {
			const int line = std::min(y, SNES_HEIGHT_EXTENDED);
			const int size = c.BigTiles[layer][line] ? 16 : 8;
			const int sx = (x * c.Columns / W - wide + c.HOfs[layer][line]) & 1023;
			const int sy = (y + c.VOfs[layer][line]) & 1023;
			return ((sy / size) & 127) << 7 | ((sx / size) & 127);
		};
		const int share = std::max(kSolidTilesMin, std::min(kSolidTilesMax, o.solidTiles));
		const uint8_t block = (uint8_t) (std::min(64, (base * share + 50) / 100) + 1);
		for (int pass = 0; pass < 2; pass++)
			for (int y = 0; y < H; y++)
			{
				if (c.Mode[std::min(y, SNES_HEIGHT_EXTENDED)] == 7)   // Mode 7 has no tiles to stand out
					continue;
				for (int x = 0; x < W; x++)
				{
					const int k = cell(x, y), off = y * ppl + x;
					if (pass == 0)
					{
						total[k]++;
						filled[k] += thick[off] != 0;
					}
					else if (thick[off] && filled[k] == total[k])
						thick[off] = block;
				}
			}
	}
	else if (o.depth && o.tiles && layer == S9X_LAYER_OBJ && pz >= 36)
	{
		// Each sprite of this priority as thick as its width says, the one in front painted last.
		static const uint8_t sizes[8][4] = { { 8, 8, 16, 16 }, { 8, 8, 32, 32 }, { 8, 8, 64, 64 }, { 16, 16, 32, 32 },
		                                     { 16, 16, 64, 64 }, { 32, 32, 64, 64 }, { 16, 32, 32, 64 }, { 16, 32, 32, 32 } };
		const int pri = (pz - 36) / 4;
		const float across = (float) W / c.Columns;   // texels to a SNES column
		const uint8_t *sz = sizes[PPU.OBJSizeSelect & 7];
		for (int i = 127; i >= 0; i--)
		{
			const SOBJ &s = PPU.OBJ[(PPU.FirstSprite + i) & 127];
			if (s.Priority != pri)
				continue;
			const int sw = s.Size ? sz[2] : sz[0], sh = s.Size ? sz[3] : sz[1];
			const uint8_t t = (uint8_t) (std::min(64, (base * sw + 8) / 16) + 1);   // a 16-wide sprite: the layer's
			const int x0 = std::max(0, (int) ((s.HPos + wide) * across));
			const int x1 = std::min(W, (int) ((s.HPos + wide + sw) * across));
			for (int wrap = 0; wrap < 2; wrap++)   // one past the bottom comes in at the top
			{
				const int top = (int) s.VPos - wrap * 256;
				for (int y = std::max(0, top); y < std::min(H, top + sh); y++)
					for (int x = x0; x < x1; x++)
						if (dep[y * ppl + x] == pz)
							thick[y * ppl + x] = t;
			}
		}
	}

	// The distinct thicknesses, thinnest first; those past the cap share its level.
	bool used[256] = {};
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++)
			used[thick[y * ppl + x]] = true;
	uint8_t levelOf[256] = {};
	int count = 0;
	for (int t = 1; t < 256; t++)
		if (used[t])
		{
			const float ht = std::min((float) (t - 1), cap);
			if (!count || (ht > heights[count - 1] + 0.01f && count < kMaxLevels))   // a flat layer has one level, 0 thick
				heights[count++] = ht;
			levelOf[t] = (uint8_t) count;
		}
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++)
			lev[y * ppl + x] = levelOf[thick[y * ppl + x]];
	return count;
}

// One height of a plane: its face at `face` along the normal, its walls from s0 to s1.
struct Slab
{
	int k;                // its plane
	uint8_t level;
	float face, s0, s1;
	int box[4];           // texels at exactly this level: u0, v0, u1, v1 (inclusive)
};

}   // namespace

View DefaultView ()
{
	View v;   // straight on: (0, 0, 0)
	v.yaw = 0.0f;
	v.pitch = 0.0f;
	v.zoom = 1.0f;
	v.spread = 1.0f;
	v.panX = v.panY = 0.0f;
	return v;
}

void Rotate (View &v, int dx, int dy)
{
	// The near side follows the mouse, across and up and down.
	v.yaw -= dx * 0.008f;
	v.pitch = std::min(1.5f, std::max(-1.5f, v.pitch - dy * 0.008f));
}

void Pan (View &v, int dx, int dy, int windowWidth, int windowHeight)
{
	if (windowWidth > 0)
		v.panX += (float) dx / windowWidth;
	if (windowHeight > 0)
		v.panY += (float) dy / windowHeight;
}

void Zoom (View &v, int notches)
{
	v.zoom = std::min(8.0f, std::max(0.2f, v.zoom * std::pow(1.15f, (float) notches)));
}

void Spread (View &v, int notches)
{
	v.spread = std::min(5.0f, std::max(0.0f, v.spread + notches * 0.15f));
}

bool Render (const View &v, uint16_t *dst, int pitch, int w, int h, float par, float aspect, const Options &o)
{
	const SLayerCapture &c = LayerCapture;
	if (!c.On || !c.Valid || c.Width <= 0 || c.Height <= 0 || c.Columns <= 0 || w <= 0 || h <= 0)
		return false;

	const uint16_t back = BUILD_PIXEL(0, 0, 0);   // the emulator's own black around the picture
	for (int y = 0; y < h; y++)
		std::fill_n(dst + y * pitch, w, back);
	static std::vector<uint16_t> ids;   // AntiAliasing: the surface each pixel came from, 0 the background
	if (o.antialias)
		ids.assign((size_t) w * h, 0);

	// A plane for each depth a shown layer drew at lately: each priority of it, in the
	// hardware's own back-to-front order.
	Plane planes[kMaxPlanes];
	int n = 0, levels[S9X_LAYER_COUNT] = {};
	uint8 top[S9X_LAYER_COUNT] = {};
	for (int z = 1; z < 64; z++)
		for (int l = 0; l < S9X_LAYER_COUNT; l++)
			if ((c.Shown & (1 << l)) && c.Recent[l][z] && n < kMaxPlanes)
			{
				planes[n].layer = l;
				planes[n].z = (uint8) z;
				levels[l]++;
				top[l] = (uint8) z;
				n++;
			}
	if (!n)
		return true;
	for (int k = 0; k < n; k++)   // a layer with more than one priority is named for each
	{
		const int l = planes[k].layer, z = planes[k].z;
		if (levels[l] < 2)
			snprintf(planes[k].name, sizeof(planes[k].name), "%s", kNames[l]);
		else if (l == S9X_LAYER_OBJ)
			snprintf(planes[k].name, sizeof(planes[k].name), "OBJ %d", std::max(0, (z - 36) / 4));
		else
			snprintf(planes[k].name, sizeof(planes[k].name), "%s %s", kNames[l], z == top[l] ? "high" : "low");
	}

	// World units are SNES lines; the planes keep the flat picture's shape, a pixel of dst
	// showing `par` of a line across.
	const float planeH = (float) c.Height;
	const float planeW = planeH * (aspect > 0.0f ? aspect : (float) c.Columns / c.Height);
	// Straight on, the front plane fills the frame's height, or its width if that is narrower.
	const float fit = std::max(1.0f, planeW / par * h / (planeH * w));
	const float gap = (n > 1 ? std::min(kGap, kStack / (n - 1)) : kGap) * v.spread;
	// Apply Depth: each layer as thick as set, though never into the next plane. With every layer
	// thinner than half a line, all is flat.
	const float cap = n > 1 ? 0.9f * gap : 1e30f;
	auto layerThick = [&](int layer) { return o.depth ? std::min((float) LayerDepth(o, layer), cap) : 0.0f; };
	float thickest = 0.0f;
	for (int k = 0; k < n; k++)
		thickest = std::max(thickest, layerThick(planes[k].layer));
	const bool solid = thickest >= 0.5f;

	Frame F;
	F.f = kLens * h;   // eye: output lines per unit at distance 1
	// The stack's centre, so far back that its front face fills the frame as the flat picture does.
	const float front = solid ? layerThick(planes[n - 1].layer) : 0.0f;   // the hardware's front plane
	const float dist = kLens * planeH * fit / v.zoom + (n - 1) * 0.5f * gap + front * 0.5f;
	F.cx = w * 0.5f + v.panX * w;
	F.cy = h * 0.5f + v.panY * h;

	// Turned by yaw about the vertical, then pitch about the horizontal.
	const float cyw = std::cos(v.yaw), syw = std::sin(v.yaw);
	const float cp = std::cos(v.pitch), sp = std::sin(v.pitch);
	auto turn = [&](Vec p) -> Vec {
		const Vec q = { cyw * p.x + syw * p.z, p.y, -syw * p.x + cyw * p.z };
		return { q.x, cp * q.y - sp * q.z, sp * q.y + cp * q.z };
	};
	F.ex = turn({ 1, 0, 0 });
	F.ey = turn({ 0, 1, 0 });
	F.ez = turn({ 0, 0, 1 });

	for (int k = 0; k < n; k++)
	{
		const float z = ((n - 1) * 0.5f - k) * gap;   // the back plane farthest
		planes[k].centre = F.ez * z + Vec{ 0, 0, dist };
		planes[k].depth = planes[k].centre.z;
	}
	std::stable_sort(planes, planes + n, [](const Plane &a, const Plane &b) { return a.depth > b.depth; });

	F.a = par / F.f;
	F.b0 = (0.5f - F.cx) * par / F.f;
	F.Ku = c.Width / planeW;
	F.Kv = c.Height / planeH;
	F.tw = (unsigned) c.Width;
	F.th = (unsigned) c.Height;
	F.ppl = (uint32) c.PPL;
	const Vec hx = F.ex * (planeW * 0.5f), hy = F.ey * (planeH * 0.5f);

	// Depth and Smoothing: each plane's texels at their heights, a slab for each height. Flat,
	// a plane is one slab with no thickness.
	const bool slabs = solid || o.smooth;
	static std::vector<uint8_t> lev[kMaxPlanes];
	static float heights[kMaxPlanes][kMaxLevels];
	static int levelCount[kMaxPlanes];
	static int boxes[kMaxPlanes][kMaxLevels + 1][4];
	if (slabs)
		Workers::Get().Run(n, [&](int k) {
			lev[k].resize((size_t) c.PPL * c.Height);
			const int count = PlaneHeights(c, planes[k].layer, planes[k].z, o, solid ? cap : 0.0f, lev[k].data(), heights[k]);
			levelCount[k] = count;
			for (int i = 1; i <= count; i++)
			{
				boxes[k][i][0] = boxes[k][i][1] = 1 << 30;
				boxes[k][i][2] = boxes[k][i][3] = -1;
			}
			for (int y = 0; y < c.Height; y++)
				for (int x = 0; x < c.Width; x++)
					if (const uint8_t L = lev[k][(size_t) y * c.PPL + x])
					{
						int *b = boxes[k][L];
						b[0] = std::min(b[0], x);
						b[1] = std::min(b[1], y);
						b[2] = std::max(b[2], x);
						b[3] = std::max(b[3], y);
					}
		});
	std::vector<Slab> slab;
	if (slabs)
		for (int k = 0; k < n; k++)
		{
			const float side = Dot(F.ez, planes[k].centre) > 0.0f ? -1.0f : 1.0f;   // the eye's side
			for (int i = 1; i <= levelCount[k]; i++)
			{
				if (boxes[k][i][2] < 0)
					continue;
				Slab s;
				s.k = k;
				s.level = (uint8_t) i;
				const float hi = solid ? heights[k][i - 1] * 0.5f : 0.0f;
				s.face = side * hi;
				// The first height's walls run through the whole layer; a taller one's only from the
				// height below to its own, on the eye's side: the far side is hidden behind it.
				s.s0 = i > 1 ? side * heights[k][i - 2] * 0.5f : -hi;
				s.s1 = i > 1 ? side * hi : hi;
				std::copy(boxes[k][i], boxes[k][i] + 4, s.box);
				slab.push_back(s);
			}
		}
	const int ns = (int) slab.size();

	// Depth: a depth buffer for the frame, and each slab's walls, found in strips on the workers.
	static std::vector<float> zbuf;
	static std::vector<std::vector<PWall>> walls;
	walls.resize((size_t) std::max(ns, 1) * kChunks);
	for (auto &list : walls)
		list.clear();
	if (solid)
	{
		zbuf.resize((size_t) w * h);
		Workers::Get().Run((h - 1) / kBand + 1, [&](int band) {
			const int ya = band * kBand, yb = std::min(h, ya + kBand);
			std::fill(zbuf.begin() + (size_t) ya * w, zbuf.begin() + (size_t) yb * w, 1e30f);
		});
		if (!o.smooth)
			Workers::Get().Run(ns * kChunks, [&](int task) {
				const Slab &s = slab[task / kChunks];
				if (s.s0 == s.s1)   // a flat layer: no walls
					return;
				BuildWalls(F, planes[s.k].centre, lev[s.k].data(), s.level, s.s0, s.s1, par, w, h, task % kChunks,
				           walls[task]);
			});
	}

	// Smoothing: each slab's outline traced on a worker, then its loops rounded in slices on all
	// of them, as its face's edges and its walls.
	static std::vector<std::vector<Loop>> sloops;
	static std::vector<std::vector<SEdge>> sedges;
	static std::vector<char> sfaceWhole;
	if (o.smooth)
	{
		const float corner = std::max(kRoundnessMin, std::min(kRoundnessMax, o.roundness)) * 0.25f;
		sloops.resize(std::max(ns, 1));
		sedges.resize((size_t) std::max(ns, 1) * kChunks);
		sfaceWhole.assign((size_t) std::max(ns, 1) * kChunks, 1);
		Workers::Get().Run(ns, [&](int i) {
			Trace(lev[slab[i].k].data(), c.PPL, c.Width, c.Height, slab[i].level, sloops[i]);
		});
		Workers::Get().Run(ns * kChunks, [&](int task) {
			const Slab &s = slab[task / kChunks];
			bool whole = true;
			SmoothLoops(F, planes[s.k].centre, sloops[task / kChunks], task % kChunks, s.face, solid && s.s0 != s.s1, s.s0, s.s1,
			            corner, par, h, sedges[task], &whole, walls[task]);
			sfaceWhole[task] = whole;
		});
	}
	for (size_t t = 0; t < walls.size(); t++)   // a slab's walls are one surface, its face another
		for (PWall &W : walls[t])
			W.id = (uint16_t) (2 * (t / kChunks + 1) + 1);

	for (int k = 0; k < n; k++)
	{
		const int l = planes[k].layer;
		const Vec O = planes[k].centre;
		Draw D;
		D.pix = c.Pixels[l] + c.Field;
		D.dep = c.Depth[l];
		D.pz = planes[k].z;
		D.nO = Dot(F.ez, O);
		D.ku = c.Width * 0.5f - Dot(O, F.ex) * F.Ku;
		D.kv = c.Height * 0.5f + Dot(O, F.ey) * F.Kv;
		D.lev = slabs ? lev[k].data() : nullptr;
		D.level = 0;
		D.id = (uint16_t) (2 * (k + 1));

		// Its box on screen, for the outline: top-left, top-right, bottom-right, bottom-left of
		// each face of the layer's own thickness.
		const Vec ht = F.ez * (layerThick(l) * 0.5f);
		const int faces = layerThick(l) >= 0.5f ? 2 : 1;
		const Vec corner[8] = { O - hx + hy - ht, O + hx + hy - ht, O + hx - hy - ht, O - hx - hy - ht,
		                        O - hx + hy + ht, O + hx + hy + ht, O + hx - hy + ht, O - hx - hy + ht };
		float px[8], py[8];
		bool whole = true;
		for (int i = 0; i < 4 * faces; i++)
		{
			if (corner[i].z <= kNear)
			{
				whole = false;
				break;
			}
			px[i] = F.cx + F.f * corner[i].x / (corner[i].z * par);
			py[i] = F.cy - F.f * corner[i].y / corner[i].z;
		}

		// Each of its slabs (or, flat, the plane): the face on screen, rounded or within the box of
		// its texels, and the rows it and its walls cover.
		struct Face
		{
			int slab;
			Draw D;
			bool round;
		};
		std::vector<Face> faceList;
		int y0 = h, y1 = -1;
		auto rowsOf = [&](float lo, float hi) {
			y0 = std::min(y0, std::max(0, (int) std::ceil(lo - 0.5f)));
			y1 = std::max(y1, std::min(h - 1, (int) std::floor(hi - 0.5f)));
		};
		auto quad = [&](Draw &d, float u0, float v0, float u1, float v1, float s) {
			const Vec q[4] = { TexelPoint(F, O, u0, v0, s), TexelPoint(F, O, u1, v0, s), TexelPoint(F, O, u1, v1, s),
			                   TexelPoint(F, O, u0, v1, s) };
			d.whole = true;
			d.npoly = 4;
			for (int i = 0; i < 4; i++)
			{
				if (q[i].z <= kNear)
				{
					d.whole = false;
					return;
				}
				d.px[i] = F.cx + F.f * q[i].x / (q[i].z * par);
				d.py[i] = F.cy - F.f * q[i].y / q[i].z;
			}
		};
		if (!slabs)
		{
			Face f;
			f.slab = -1;
			f.D = D;
			f.round = false;
			quad(f.D, 0.0f, 0.0f, (float) c.Width, (float) c.Height, 0.0f);
			faceList.push_back(f);
		}
		else
			for (int i = 0; i < ns; i++)
			{
				if (slab[i].k != k)
					continue;
				Face f;
				f.slab = i;
				f.D = D;
				f.D.level = slab[i].level;
				f.D.nO = D.nO + slab[i].face;
				f.D.id = (uint16_t) (2 * (i + 1));
				f.round = o.smooth;
				for (int chunk = 0; f.round && chunk < kChunks; chunk++)
					f.round = sfaceWhole[(size_t) i * kChunks + chunk] != 0;
				const int *b = slab[i].box;
				quad(f.D, (float) b[0], (float) b[1], (float) b[2] + 1, (float) b[3] + 1, slab[i].face);
				faceList.push_back(f);
				for (int chunk = 0; chunk < kChunks; chunk++)
				{
					for (const PWall &W : walls[(size_t) i * kChunks + chunk])
						rowsOf((float) W.y0 + 0.5f, (float) W.y1 + 0.5f);
					if (f.round)
						for (const SEdge &E : sedges[(size_t) i * kChunks + chunk])
							rowsOf((float) E.ya + 0.5f, (float) E.yb + 0.5f);
				}
			}
		for (const Face &f : faceList)
		{
			if (!f.D.whole)
				rowsOf(0.0f, (float) h);
			else
				rowsOf(std::min(std::min(f.D.py[0], f.D.py[1]), std::min(f.D.py[2], f.D.py[3])),
				       std::max(std::max(f.D.py[0], f.D.py[1]), std::max(f.D.py[2], f.D.py[3])));
		}

		if (y0 <= y1)
			Workers::Get().Run((y1 - y0) / kBand + 1, [&](int band) {
				const int ya = y0 + band * kBand, yb = std::min(y1, ya + kBand - 1);
				thread_local std::vector<const PWall *> mine;   // the walls crossing this band
				thread_local std::vector<const SEdge *> edges;   // Smoothing: a face's edges crossing it
				thread_local std::vector<float> cuts;
				mine.clear();
				for (const Face &f : faceList)
					if (f.slab >= 0)
						for (int chunk = 0; chunk < kChunks; chunk++)
							for (const PWall &W : walls[(size_t) f.slab * kChunks + chunk])
								if (W.y1 >= ya && W.y0 <= yb)
									mine.push_back(&W);
				for (const Face &f : faceList)
				{
					edges.clear();
					if (f.round)
						for (int chunk = 0; chunk < kChunks; chunk++)
							for (const SEdge &E : sedges[(size_t) f.slab * kChunks + chunk])
								if (E.yb >= ya && E.ya <= yb)
									edges.push_back(&E);
					for (int y = ya; y <= yb; y++)
					{
						uint16_t *row = dst + y * pitch;
						float *zr = solid ? zbuf.data() + (size_t) y * w : nullptr;
						uint16_t *idr = o.antialias ? ids.data() + (size_t) y * w : nullptr;
						int x0, x1;
						if (f.round)   // inside the rounded outline, holes left out (even-odd)
						{
							const float yc = y + 0.5f;
							cuts.clear();
							for (const SEdge *E : edges)
								if ((E->y0 <= yc && yc < E->y1) || (E->y1 <= yc && yc < E->y0))
									cuts.push_back(E->x0 + (yc - E->y0) * (E->x1 - E->x0) / (E->y1 - E->y0));
							std::sort(cuts.begin(), cuts.end());
							for (size_t i = 0; i + 1 < cuts.size(); i += 2)
							{
								x0 = std::max(0, (int) std::ceil(cuts[i] - 0.5f));
								x1 = std::min(w - 1, (int) std::floor(cuts[i + 1] - 0.5f));
								if (x0 <= x1)
									SmoothFaceRow(F, f.D, y, x0, x1, row, zr, idr);
							}
						}
						else if (Span(f.D, y, w, &x0, &x1))
						{
							if (solid)
								FaceRow(F, f.D, y, x0, x1, row, zr, idr);
							else
								FlatRow(F, f.D, y, x0, x1, row, idr);
						}
					}
				}
				if (solid)
					for (int y = ya; y <= yb; y++)
					{
						uint16_t *row = dst + y * pitch;
						float *zr = zbuf.data() + (size_t) y * w;
						uint16_t *idr = o.antialias ? ids.data() + (size_t) y * w : nullptr;
						int x0, x1;
						for (const PWall *W : mine)
							if (y >= W->y0 && y <= W->y1 && PolySpan(W->sx, W->sy, W->np, y, w, &x0, &x1))
								WallRow(F, D, *W, y, x0, x1, row, zr, idr);
					}
			});

		if (whole && o.frames)
		{
			const uint16_t colour = LayerColour(l);
			for (int f = 0; f < faces; f++)
				for (int i = 0; i < 4; i++)
				{
					const int a = f * 4 + i, b = f * 4 + ((i + 1) & 3);
					Line(dst, pitch, w, h, px[a], py[a], px[b], py[b], colour);
				}
			if (faces == 2)   // the edges joining the faces: a box
				for (int i = 0; i < 4; i++)
					Line(dst, pitch, w, h, px[i], py[i], px[i + 4], py[i + 4], colour);
			S9xDrawText(dst, pitch, w, h, (int) px[0] + 3, (int) py[0] + 3, planes[k].name, colour);
		}
	}

	if (o.antialias)
		AntiAlias(dst, pitch, w, h, ids.data());
	return true;
}

}   // namespace layer3d
