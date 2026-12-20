/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "layer_3d.hpp"

#include "snes9x.h"
#include "gfx.h"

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
const float kDepth = 8.0f;     // Apply Depth: how thick a layer is, in SNES lines, at most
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
void FlatRow (const Frame &F, const Draw &D, int y, int x0, int x1, uint16_t *row)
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
			row[x] = D.pix[off];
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
};

// A plane's point at texel (u, v), s along its normal from its centre O.
inline Vec TexelPoint (const Frame &F, const Vec &O, float u, float v, float s)
{
	return O + F.ex * ((u - F.tw * 0.5f) / F.Ku) - F.ey * ((v - F.th * 0.5f) / F.Kv) + F.ez * s;
}

// The wall from texel-grid point a to b (the solid on its right), a quad through the layer's
// thickness, if it faces the eye. lit: shaded smoothly by how it faces the light.
void AddWall (const Frame &F, const Vec &O, float thick, float par, int h, float au, float av, float bu, float bv,
              bool lit, std::vector<PWall> &out)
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
		const Vec q[4] = { Pt(au, av, -thick * 0.5f), Pt(bu, bv, -thick * 0.5f),
		                   Pt(bu, bv, thick * 0.5f), Pt(au, av, thick * 0.5f) };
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

// Every wall of a layer's outline in one strip of its rows that faces the eye: the outline
// read off in straight runs, each a quad from the near face to the far one.
void BuildWalls (const Frame &F, const Vec &O, const uint8 *dep, uint8 pz, float thick, float par,
                 int w, int h, int chunk, std::vector<PWall> &out)
{
	out.clear();
	const int Wd = (int) F.tw, Ht = (int) F.th, ppl = (int) F.ppl;
	const int rows = (Ht + kChunks - 1) / kChunks, ya = chunk * rows, yb = std::min(Ht, ya + rows);
	if (ya >= Ht)
		return;
	auto emit = [&](float au, float av, float bu, float bv) {
		AddWall(F, O, thick, par, h, au, av, bu, bv, false, out);
	};

	auto solid = [&](int x, int y) { return dep[y * ppl + x] == pz; };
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
const float kCorner = 1.0f;       // how far a corner is cut back, in texels

struct Loop { std::vector<int> u, v; };
struct FLoop { std::vector<float> u, v; };

// An edge of a face's smoothed outline on screen.
struct SEdge
{
	float x0, y0, x1, y1;
	int ya, yb;   // the rows it crosses
};

// The outline of the texels at depth pz as closed loops on the texel grid, the solid on the right.
void Trace (const uint8 *dep, int ppl, int W, int H, uint8 pz, std::vector<Loop> &loops)
{
	const int VW = W + 1, NV = VW * (H + 1);
	// Kept between frames: tracing uses up every edge, so all are -1 again after.
	thread_local std::vector<int> out1, out2;
	if ((int) out1.size() < NV)
	{
		out1.assign(NV, -1);
		out2.assign(NV, -1);
	}
	auto solid = [&](int x, int y) { return dep[y * ppl + x] == pz; };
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
void SmoothLoop (const Loop &L, int W, int H, FLoop &out)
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
		const float r = pass == 0 ? kCorner : kCorner * 0.5f;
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

// One slice of a plane's loops for Smoothing: rounded, as its face's edges on screen and as walls.
void SmoothLoops (const Frame &F, const Vec &O, const std::vector<Loop> &loops, int chunk, float thick, float par,
                  int h, std::vector<SEdge> &edges, bool *faceWhole, std::vector<PWall> &walls)
{
	thread_local FLoop sm;
	edges.clear();
	walls.clear();
	*faceWhole = true;
	const float face = thick <= 0.0f ? 0.0f : Dot(F.ez, O) > 0.0f ? -thick * 0.5f : thick * 0.5f;
	for (size_t li = chunk; li < loops.size(); li += kChunks)
	{
		SmoothLoop(loops[li], (int) F.tw, (int) F.th, sm);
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
				if (thick > 0.0f)
				{
					const int p = (i - 1) % m;
					AddWall(F, O, thick, par, h, sm.u[p], sm.v[p], sm.u[j], sm.v[j], true, walls);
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
void SmoothFaceRow (const Frame &F, const Draw &D, int y, int x0, int x1, uint16_t *row, float *zr)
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
void FaceRow (const Frame &F, const Draw &D, int y, int x0, int x1, uint16_t *row, float *zr)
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
		if (D.dep[off] == D.pz)
		{
			row[x] = D.pix[off];
			zr[x] = t;
		}
	}
}

// Depth: a wall's pixels on row y, each the colour of the column it stands on, shaded.
void WallRow (const Frame &F, const Draw &D, const PWall &W, int y, int x0, int x1, uint16_t *row, float *zr)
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
	}
}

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

bool Render (const View &v, uint16_t *dst, int pitch, int w, int h, float par, float aspect, bool frames, bool depth,
             bool smooth)
{
	const SLayerCapture &c = LayerCapture;
	if (!c.On || !c.Valid || c.Width <= 0 || c.Height <= 0 || c.Columns <= 0 || w <= 0 || h <= 0)
		return false;

	const uint16_t back = BUILD_PIXEL(0, 0, 0);   // the emulator's own black around the picture
	for (int y = 0; y < h; y++)
		std::fill_n(dst + y * pitch, w, back);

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
	// Apply Depth: thick, though never into the next plane; thinner than half a line is flat.
	float thick = depth ? std::min(kDepth, 0.6f * gap) : 0.0f;
	if (thick < 0.5f)
		thick = 0.0f;

	Frame F;
	F.f = kLens * h;   // eye: output lines per unit at distance 1
	// The stack's centre, so far back that its front face fills the frame as the flat picture does.
	const float dist = kLens * planeH * fit / v.zoom + (n - 1) * 0.5f * gap + thick * 0.5f;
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
	const Vec hx = F.ex * (planeW * 0.5f), hy = F.ey * (planeH * 0.5f), ht = F.ez * (thick * 0.5f);

	// Depth: a depth buffer for the frame, and each plane's walls, found in strips on the workers.
	const bool solid = thick > 0.0f;
	static std::vector<float> zbuf;
	static std::vector<PWall> walls[kMaxPlanes][kChunks];
	if (solid)
	{
		zbuf.resize((size_t) w * h);
		Workers::Get().Run((h - 1) / kBand + 1, [&](int band) {
			const int ya = band * kBand, yb = std::min(h, ya + kBand);
			std::fill(zbuf.begin() + (size_t) ya * w, zbuf.begin() + (size_t) yb * w, 1e30f);
		});
		if (!smooth)
			Workers::Get().Run(n * kChunks, [&](int task) {
				const int k = task / kChunks, chunk = task % kChunks;
				BuildWalls(F, planes[k].centre, c.Depth[planes[k].layer], planes[k].z, thick, par, w, h, chunk, walls[k][chunk]);
			});
	}

	// Smoothing: each plane's outline traced on a worker, then its loops rounded in slices on all
	// of them, as its face's edges and its walls.
	static std::vector<Loop> sloops[kMaxPlanes];
	static std::vector<SEdge> sedges[kMaxPlanes][kChunks];
	static bool sfaceWhole[kMaxPlanes][kChunks];
	if (smooth)
	{
		Workers::Get().Run(n, [&](int k) {
			Trace(c.Depth[planes[k].layer], c.PPL, c.Width, c.Height, planes[k].z, sloops[k]);
		});
		Workers::Get().Run(n * kChunks, [&](int task) {
			const int k = task / kChunks, chunk = task % kChunks;
			SmoothLoops(F, planes[k].centre, sloops[k], chunk, thick, par, h, sedges[k][chunk],
			            &sfaceWhole[k][chunk], walls[k][chunk]);
		});
	}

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
		bool round = smooth;   // all of its rounded outline in front of the eye
		for (int chunk = 0; round && chunk < kChunks; chunk++)
			round = sfaceWhole[k][chunk];

		// Its corners on screen: top-left, top-right, bottom-right, bottom-left of each face.
		const int faces = solid ? 2 : 1;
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

		// Flat: the plane. Depth: its face toward the eye; the far one is hidden behind it.
		const int face = solid && D.nO <= 0.0f ? 1 : 0;
		if (solid)
			D.nO += face ? thick * 0.5f : -thick * 0.5f;
		D.whole = true;
		D.npoly = 4;
		for (int i = 0; i < 4; i++)
		{
			const Vec &q = corner[face * 4 + i];
			if (q.z <= kNear)
			{
				D.whole = false;
				break;
			}
			D.px[i] = F.cx + F.f * q.x / (q.z * par);
			D.py[i] = F.cy - F.f * q.y / q.z;
		}

		int y0 = 0, y1 = h - 1;
		if (D.whole)
		{
			float lo = 1e30f, hi = -1e30f;
			for (int i = 0; i < 4; i++)
			{
				lo = std::min(lo, D.py[i]);
				hi = std::max(hi, D.py[i]);
			}
			y0 = std::max(0, (int) std::ceil(lo - 0.5f));
			y1 = std::min(h - 1, (int) std::floor(hi - 0.5f));
			if (round)   // the rounded outline's rows
				for (const std::vector<SEdge> &slice : sedges[k])
					for (const SEdge &E : slice)
					{
						y0 = std::min(y0, E.ya);
						y1 = std::max(y1, E.yb);
					}
			if (solid)   // and the rows its walls reach
				for (const std::vector<PWall> &strip : walls[k])
					for (const PWall &W : strip)
					{
						y0 = std::min(y0, W.y0);
						y1 = std::max(y1, W.y1);
					}
		}

		if (y0 <= y1)
			Workers::Get().Run((y1 - y0) / kBand + 1, [&](int band) {
				const int ya = y0 + band * kBand, yb = std::min(y1, ya + kBand - 1);
				thread_local std::vector<const PWall *> mine;   // the walls crossing this band
				thread_local std::vector<const SEdge *> edges;   // Smoothing: the outline's edges crossing it
				thread_local std::vector<float> cuts;
				mine.clear();
				edges.clear();
				if (solid)
					for (const std::vector<PWall> &strip : walls[k])
						for (const PWall &W : strip)
							if (W.y1 >= ya && W.y0 <= yb)
								mine.push_back(&W);
				if (round)
					for (const std::vector<SEdge> &slice : sedges[k])
						for (const SEdge &E : slice)
							if (E.yb >= ya && E.ya <= yb)
								edges.push_back(&E);
				for (int y = ya; y <= yb; y++)
				{
					uint16_t *row = dst + y * pitch;
					float *zr = solid ? zbuf.data() + (size_t) y * w : nullptr;
					int x0, x1;
					if (round)   // inside the rounded outline, holes left out (even-odd)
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
								SmoothFaceRow(F, D, y, x0, x1, row, zr);
						}
					}
					else if (!solid)
					{
						if (Span(D, y, w, &x0, &x1))
							FlatRow(F, D, y, x0, x1, row);
						continue;
					}
					else if (Span(D, y, w, &x0, &x1))
						FaceRow(F, D, y, x0, x1, row, zr);
					if (!solid)
						continue;
					for (const PWall *W : mine)
						if (y >= W->y0 && y <= W->y1 && PolySpan(W->sx, W->sy, W->np, y, w, &x0, &x1))
							WallRow(F, D, *W, y, x0, x1, row, zr);
				}
			});

		if (whole && frames)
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

	return true;
}

}   // namespace layer3d
