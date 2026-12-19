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

const float kGap   = 40.0f;    // between planes at spread 1, in SNES lines
const float kStack = 240.0f;   // the deepest the stack gets at spread 1: many planes sit closer
const float kNear  = 4.0f;     // the closest a plane is drawn to the eye
const float kLens  = 1.5f;     // focal length in frame heights: a plane this many plane heights off fills the frame
const float kDepth = 8.0f;     // Enable Depth: how thick a layer is, in SNES lines, at most
const int   kMaxPlanes = 16;   // backdrop, BG1-4 high and low, OBJ 0-3: 13 at most
const int   kBand  = 8;        // rows a worker takes at a time
const int   kBlock = 2;        // depth: texels are looked up in blocks of 4 x 4 first
const int   kMaxSteps = 256;   // depth: texels a ray crosses inside one layer, at most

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
	float px[8], py[8];      // its outline on screen, convex, when whole
	float nO, nA, nB;        // its centre's and its two faces' distance along its normal
	float ku, kv;
	const uint16_t *blocks;  // depth: 4 x 4 blocks holding its texels, summed from the top left
	int bw;                  // blocks across, plus one
};

// The convex hull of n points (n <= 8) into hx, hy; its point count.
int Hull (const float *x, const float *y, int n, float *hx, float *hy)
{
	int idx[8];
	for (int i = 0; i < n; i++)
		idx[i] = i;
	std::sort(idx, idx + n, [&](int a, int b) { return x[a] < x[b] || (x[a] == x[b] && y[a] < y[b]); });
	auto cross = [&](int o, int a, int b) {
		return (x[a] - x[o]) * (y[b] - y[o]) - (y[a] - y[o]) * (x[b] - x[o]);
	};
	int h[16], k = 0;
	for (int i = 0; i < n; i++)
	{
		while (k >= 2 && cross(h[k - 2], h[k - 1], idx[i]) <= 0)
			k--;
		h[k++] = idx[i];
	}
	for (int i = n - 2, lower = k + 1; i >= 0; i--)
	{
		while (k >= lower && cross(h[k - 2], h[k - 1], idx[i]) <= 0)
			k--;
		h[k++] = idx[i];
	}
	k = std::max(1, k - 1);
	for (int i = 0; i < k; i++)
	{
		hx[i] = x[h[i]];
		hy[i] = y[h[i]];
	}
	return k;
}

// The pixels of row y inside a plane's outline; false: none.
bool Span (const Draw &d, int y, int w, int *x0, int *x1)
{
	*x0 = 0;
	*x1 = w - 1;
	if (!d.whole)
		return true;
	const float yc = y + 0.5f;
	float lo = 1e30f, hi = -1e30f;
	for (int i = 0; i < d.npoly; i++)
	{
		const int j = (i + 1) % d.npoly;
		if ((d.py[i] <= yc && yc < d.py[j]) || (d.py[j] <= yc && yc < d.py[i]))
		{
			const float xe = d.px[i] + (yc - d.py[i]) * (d.px[j] - d.px[i]) / (d.py[j] - d.py[i]);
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

// Whether any texel of the plane lies in [u0, u1] x [v0, v1].
inline bool AnyTexel (const Draw &D, int u0, int v0, int u1, int v1)
{
	u0 >>= kBlock; v0 >>= kBlock; u1 = (u1 >> kBlock) + 1; v1 = (v1 >> kBlock) + 1;
	const uint16_t *b = D.blocks;
	return b[v1 * D.bw + u1] - b[v0 * D.bw + u1] - b[v1 * D.bw + u0] + b[v0 * D.bw + u0] != 0;
}

// Enable Depth: each texel a column as thick as the layer. The ray enters the layer at
// one face and leaves by the other; the first column it meets is what shows there.
void DepthRow (const Frame &F, const Draw &D, int y, int x0, int x1, uint16_t *row)
{
	const float e = -(y + 0.5f - F.cy) / F.f;
	const float dx = F.ez.x * F.a, ux = F.ex.x * F.a * F.Ku, vx = F.ey.x * F.a * F.Kv;
	float den = F.ez.x * F.b0 + F.ez.y * e + F.ez.z + dx * x0;
	float nu  = (F.ex.x * F.b0 + F.ex.y * e + F.ex.z) * F.Ku + ux * x0;   // d.ex in texels
	float nv  = (F.ey.x * F.b0 + F.ey.y * e + F.ey.z) * F.Kv + vx * x0;
	const float W = (float) F.tw - 1e-3f, H = (float) F.th - 1e-3f;

	for (int x = x0; x <= x1; x++, den += dx, nu += ux, nv += vx)
	{
		if (std::fabs(den) < 1e-7f)   // along the faces
			continue;
		const float r = 1.0f / den;
		const float ta = D.nA * r, tb = D.nB * r;
		float tin = std::min(ta, tb);
		const float tout = std::max(ta, tb);
		if (tout <= kNear)
			continue;
		bool face = true;
		if (tin < kNear)   // the eye between the faces' planes
		{
			tin = kNear;
			face = false;
		}
		const float ui = D.ku + tin * nu, vi = D.kv - tin * nv;

		// Most pixels: a texel on the face the ray comes in by.
		if (face && ui >= 0.0f && vi >= 0.0f && ui < W && vi < H)
		{
			const uint32 off = (uint32) vi * F.ppl + (uint32) ui;
			if (D.dep[off] == D.pz)
			{
				row[x] = D.pix[off];
				continue;
			}
		}

		// Through the layer: the segment in texels, kept to the layer's rectangle.
		const float uo = D.ku + tout * nu, vo = D.kv - tout * nv;
		const float du = uo - ui, dv = vo - vi;
		float l0 = 0.0f, l1 = 1.0f;
		int side = kFace;
		auto clip = [&](float p, float q, int s) {   // keeps p * l <= q
			if (p == 0.0f)
				return q >= 0.0f;
			const float l = q / p;
			if (p < 0.0f)
			{
				if (l > l1)
					return false;
				if (l > l0)
				{
					l0 = l;
					side = s;
				}
			}
			else
			{
				if (l < l0)
					return false;
				l1 = std::min(l1, l);
			}
			return true;
		};
		if (!clip(-du, ui, kLeft) || !clip(du, W - ui, kRight) || !clip(-dv, vi, kTop) || !clip(dv, H - vi, kBottom))
			continue;
		const float us = ui + l0 * du, vs = vi + l0 * dv, ue = ui + l1 * du, ve = vi + l1 * dv;
		if (!AnyTexel(D, (int) std::min(us, ue), (int) std::min(vs, ve), (int) std::max(us, ue), (int) std::max(vs, ve)))
			continue;

		int iu = std::min((int) us, (int) F.tw - 1), iv = std::min((int) vs, (int) F.th - 1);
		if (D.dep[(uint32) iv * F.ppl + iu] == D.pz)   // in at the rim, or the eye beside a column
		{
			const uint32 off = (uint32) iv * F.ppl + iu;
			row[x] = Shade(D.pix[off], side);
			continue;
		}
		const int su = du > 0.0f ? 1 : -1, sv = dv > 0.0f ? 1 : -1;
		const float adu = std::fabs(du), adv = std::fabs(dv);
		const float dtu = adu > 1e-9f ? 1.0f / adu : 1e30f, dtv = adv > 1e-9f ? 1.0f / adv : 1e30f;
		float tu = adu > 1e-9f ? l0 + (du > 0.0f ? iu + 1 - us : us - iu) * dtu : 1e30f;
		float tv = adv > 1e-9f ? l0 + (dv > 0.0f ? iv + 1 - vs : vs - iv) * dtv : 1e30f;
		for (int n = 0; n < kMaxSteps; n++)
		{
			if (tu < tv)
			{
				if (tu > l1)
					break;
				iu += su;
				tu += dtu;
				side = su > 0 ? kLeft : kRight;
			}
			else
			{
				if (tv > l1)
					break;
				iv += sv;
				tv += dtv;
				side = sv > 0 ? kTop : kBottom;
			}
			if ((unsigned) iu >= F.tw || (unsigned) iv >= F.th)
				break;
			const uint32 off = (uint32) iv * F.ppl + iu;
			if (D.dep[off] == D.pz)
			{
				row[x] = Shade(D.pix[off], side);
				break;
			}
		}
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

bool Render (const View &v, uint16_t *dst, int pitch, int w, int h, float par, bool frames, bool depth)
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

	// World units are SNES lines; a picture pixel shows `par` lines wide.
	const float planeH = (float) c.Height;
	const float planeW = (float) c.Columns * par;
	const float gap = (n > 1 ? std::min(kGap, kStack / (n - 1)) : kGap) * v.spread;
	// Enable Depth: thick, though never into the next plane; thinner than half a line is flat.
	float thick = depth ? std::min(kDepth, 0.6f * gap) : 0.0f;
	if (thick < 0.5f)
		thick = 0.0f;

	Frame F;
	F.f = kLens * h;   // eye: output lines per unit at distance 1
	// The stack's centre, so far back that its front face fills the frame as the flat picture does.
	const float dist = kLens * planeH / v.zoom + (n - 1) * 0.5f * gap + thick * 0.5f;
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

	// Depth: per plane, which 4 x 4 blocks of texels hold any of its pixels, summed.
	static std::vector<uint16_t> blocks[kMaxPlanes];
	static std::vector<uint8_t> used[kMaxPlanes];
	const int bw = (c.Width >> kBlock) + 2, bh = (c.Height >> kBlock) + 2;
	if (thick > 0.0f)
		Workers::Get().Run(n, [&](int k) {
			const uint8 *dep = c.Depth[planes[k].layer];
			const uint8 pz = planes[k].z;
			std::vector<uint8_t> &u = used[k];
			std::vector<uint16_t> &b = blocks[k];
			u.assign((size_t) bw * bh, 0);
			b.assign((size_t) (bw + 1) * (bh + 1), 0);
			for (int y = 0; y < c.Height; y++)
				for (int x = 0; x < c.Width; x++)
					if (dep[y * c.PPL + x] == pz)
						u[(y >> kBlock) * bw + (x >> kBlock)] = 1;
			for (int y = 0; y < bh; y++)
				for (int x = 0; x < bw; x++)
					b[(y + 1) * (bw + 1) + x + 1] = (uint16_t) (u[y * bw + x] + b[y * (bw + 1) + x + 1] +
					                                            b[(y + 1) * (bw + 1) + x] - b[y * (bw + 1) + x]);
		});

	for (int k = 0; k < n; k++)
	{
		const int l = planes[k].layer;
		const Vec O = planes[k].centre;
		Draw D;
		D.pix = c.Pixels[l] + c.Field;
		D.dep = c.Depth[l];
		D.pz = planes[k].z;
		D.nO = Dot(F.ez, O);
		D.nA = D.nO - thick * 0.5f;
		D.nB = D.nO + thick * 0.5f;
		D.ku = c.Width * 0.5f - Dot(O, F.ex) * F.Ku;
		D.kv = c.Height * 0.5f + Dot(O, F.ey) * F.Kv;
		D.blocks = thick > 0.0f ? blocks[k].data() : nullptr;
		D.bw = bw + 1;

		// Its corners on screen: top-left, top-right, bottom-right, bottom-left of each face.
		const int faces = thick > 0.0f ? 2 : 1;
		const Vec corner[8] = { O - hx + hy - ht, O + hx + hy - ht, O + hx - hy - ht, O - hx - hy - ht,
		                        O - hx + hy + ht, O + hx + hy + ht, O + hx - hy + ht, O - hx - hy + ht };
		float px[8], py[8];
		D.whole = true;
		for (int i = 0; i < 4 * faces; i++)
		{
			if (corner[i].z <= kNear)
			{
				D.whole = false;
				break;
			}
			px[i] = F.cx + F.f * corner[i].x / (corner[i].z * par);
			py[i] = F.cy - F.f * corner[i].y / corner[i].z;
		}

		int y0 = 0, y1 = h - 1;
		if (D.whole)
		{
			if (faces == 2)
				D.npoly = Hull(px, py, 8, D.px, D.py);
			else
			{
				D.npoly = 4;
				std::copy(px, px + 4, D.px);
				std::copy(py, py + 4, D.py);
			}
			float lo = 1e30f, hi = -1e30f;
			for (int i = 0; i < D.npoly; i++)
			{
				lo = std::min(lo, D.py[i]);
				hi = std::max(hi, D.py[i]);
			}
			y0 = std::max(0, (int) std::ceil(lo - 0.5f));
			y1 = std::min(h - 1, (int) std::floor(hi - 0.5f));
		}

		if (y0 <= y1)
			Workers::Get().Run((y1 - y0) / kBand + 1, [&](int band) {
				const int ya = y0 + band * kBand, yb = std::min(y1, ya + kBand - 1);
				for (int y = ya; y <= yb; y++)
				{
					int x0, x1;
					if (!Span(D, y, w, &x0, &x1))
						continue;
					if (faces == 2)
						DepthRow(F, D, y, x0, x1, dst + y * pitch);
					else
						FlatRow(F, D, y, x0, x1, dst + y * pitch);
				}
			});

		if (D.whole && frames)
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
