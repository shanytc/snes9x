/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "layer_3d.hpp"

#include "snes9x.h"
#include "memmap.h"
#include "gfx.h"
#include "ppu.h"
#include "fscompat.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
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
inline Vec Normalize (Vec a) { const float l = std::sqrt(Dot(a, a)); return l > 0.0f ? a * (1.0f / l) : a; }

const float kGap   = 40.0f;    // between planes at spread 1, in SNES lines
const float kStack = 240.0f;   // the deepest the stack gets at spread 1: many planes sit closer
const float kNear  = 4.0f;     // the closest a plane is drawn to the eye
const float kLens  = 1.5f;     // focal length in frame heights: a plane this many plane heights off fills the frame
const int   kMaxPlanes = 16;   // backdrop, BG1-4 high and low, OBJ 0-3: 13 at most
const int   kBand  = 8;        // rows a worker takes at a time
const int   kChunks = 8;       // depth: each layer's walls are found in this many strips of rows at once
const float kPi = 3.14159265f;

const char *const kNames[S9X_LAYER_COUNT] = { "BG1", "BG2", "BG3", "BG4", "OBJ", "Backdrop" };

// Sprite sizes for each $2101 size select: small width and height, then large.
const uint8_t kSpriteSizes[8][4] = { { 8, 8, 16, 16 }, { 8, 8, 32, 32 }, { 8, 8, 64, 64 }, { 16, 16, 32, 32 },
                                     { 16, 16, 64, 64 }, { 32, 32, 64, 64 }, { 16, 32, 32, 64 }, { 16, 32, 32, 32 } };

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

// ---- Colours, 5 bits a channel.

inline uint16_t Light (uint16_t c, int k)   // k of 32
{
	int r, g, b;
	DECOMPOSE_PIXEL(c, r, g, b);
	return (uint16_t) BUILD_PIXEL((r * k) >> 5, (g * k) >> 5, (b * k) >> 5);
}

inline uint16_t Scale (uint16_t c, int k)   // k of 32, brighter past it
{
	int r, g, b;
	DECOMPOSE_PIXEL(c, r, g, b);
	return (uint16_t) BUILD_PIXEL(std::min(31, (r * k) >> 5), std::min(31, (g * k) >> 5), std::min(31, (b * k) >> 5));
}

inline uint16_t Mix (uint16_t a, uint16_t b, float t)   // a toward b by t, 0-1
{
	int ar, ag, ab, br, bg, bb;
	DECOMPOSE_PIXEL(a, ar, ag, ab);
	DECOMPOSE_PIXEL(b, br, bg, bb);
	const int k = (int) (t * 256.0f + 0.5f);
	return (uint16_t) BUILD_PIXEL(ar + (br - ar) * k / 256, ag + (bg - ag) * k / 256, ab + (bb - ab) * k / 256);
}

inline uint16_t AddSat (uint16_t a, uint16_t b)
{
	int ar, ag, ab, br, bg, bb;
	DECOMPOSE_PIXEL(a, ar, ag, ab);
	DECOMPOSE_PIXEL(b, br, bg, bb);
	return (uint16_t) BUILD_PIXEL(std::min(31, ar + br), std::min(31, ag + bg), std::min(31, ab + bb));
}

inline uint16_t SubSat (uint16_t a, uint16_t b)
{
	int ar, ag, ab, br, bg, bb;
	DECOMPOSE_PIXEL(a, ar, ag, ab);
	DECOMPOSE_PIXEL(b, br, bg, bb);
	return (uint16_t) BUILD_PIXEL(std::max(0, ar - br), std::max(0, ag - bg), std::max(0, ab - bb));
}

// Game Lights: how a layer mixes with what is behind it, as the SNES's colour math does.
enum { kBlendOpaque, kBlendAdd, kBlendHalfAdd, kBlendSub, kBlendHalfSub };

inline uint16_t Blend (uint16_t back, uint16_t c, int mode)
{
	switch (mode)
	{
		case kBlendAdd:     return AddSat(back, c);
		case kBlendHalfAdd: return Mix(back, c, 0.5f);
		case kBlendSub:     return SubSat(back, c);
		case kBlendHalfSub: return Half(SubSat(back, c));
		default:            return c;
	}
}

inline int Luma (uint16_t c)   // 0-248
{
	int r, g, b;
	DECOMPOSE_PIXEL(c, r, g, b);
	return 2 * r + 5 * g + b;
}

// Voxels: a texel's lit top and left edges and shaded bottom and right, as a small cube's.
inline uint16_t Bevel (uint16_t c, float fu, float fv)
{
	const float e = 0.16f;
	if (fu < e || fv < e)
		return Scale(c, 38);
	if (fu > 1.0f - e || fv > 1.0f - e)
		return Scale(c, 22);
	return c;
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
	float	wz;         // its place in the stack, the back plane highest
	uint8_t	blend;      // Game Lights: kBlend*
};

// One frame's camera and texture, as every row needs them.
struct Frame
{
	float f, cx, cy, a, b0;
	Vec ex, ey, ez;
	float Ku, Kv;            // texels per world unit across and down
	unsigned tw, th;
	uint32 ppl;
	float lu, lv;            // the light's direction across the layers, in texels (v down)
	bool litAll;             // Shadows: every wall lit from it
};

// One plane (or a part, or a copy of it pushed back) as its rows need it.
struct Draw
{
	const uint16_t *pix = nullptr;
	const uint8 *dep = nullptr;
	uint8 pz = 0;
	bool whole = false;          // all of it in front of the eye: drawn inside its outline
	int npoly = 0;
	float px[4] = {}, py[4] = {};   // its outline on screen, when whole
	float nO = 0.0f;             // the distance along its normal to its centre (flat) or face (depth)
	float ku = 0.0f, kv = 0.0f;
	float Ku = 1.0f, Kv = 1.0f;  // texels per world unit (a copy pushed back has fewer)
	const uint8_t *lev = nullptr;   // depth: each texel's height level (0: none)
	uint8_t level = 0;           // the level a face pass draws
	uint16_t id = 0;             // AntiAliasing: the surface it draws, telling its edges
	int umin = 0, umax = 1 << 30, vmin = 0, vmax = 1 << 30;   // the texels drawn
	const uint8_t *skipRow = nullptr;   // Mode 7 Floor: rows drawn as ground instead
	const uint8_t *skip = nullptr;      // Mode 7 Floor: sprites drawn standing instead
	bool dressed = false;        // any of the next three
	const uint8_t *mul = nullptr;   // each texel's brightness, of 32: shadows, clay
	const uint16_t *glow = nullptr; // Game Lights: the light falling on each texel
	int glowK = 0;               // how much of it, of 32
	bool voxel = false;          // Voxels: each texel bevelled
	uint8_t blend = 0;           // Game Lights: how it mixes with what is behind
	const uint8_t *reach = nullptr;   // Round Sharp Edges: each texel's runs to its outline (RimReach)
	float rimClip = 0.0f;        // Round Sharp Edges: the face left out this many texels in from its edge
};

// Round Sharp Edges: how far a point of texel `off` (fx, fy across it) lies in from its level's
// outline, by the straight runs left, right, up and down (255 texels: a higher level or the frame).
inline float RimDistance (const uint8_t *reach, uint32 off, float fx, float fy)
{
	const uint8_t *r = reach + 4 * (size_t) off;
	return std::min(std::min(r[0] - 1 + fx, r[1] - fx), std::min(r[2] - 1 + fy, r[3] - fy));
}

inline bool Inside (const Draw &D, unsigned ix, unsigned iy)
{
	return (int) ix >= D.umin && (int) ix < D.umax && (int) iy >= D.vmin && (int) iy < D.vmax &&
	       !(D.skipRow && D.skipRow[iy]);
}

// A texel's colour as drawn: shadowed, lit, bevelled.
inline uint16_t Dress (const Draw &D, uint32 off, uint16_t c, float tu, float tv)
{
	if (D.mul)
		c = Scale(c, D.mul[off]);
	if (D.glow)
		c = AddSat(c, Light(D.glow[off], D.glowK));
	if (D.voxel)
		c = Bevel(c, tu - std::floor(tu), tv - std::floor(tv));
	return c;
}

// A pixel drawn: in front of what was there, or mixed into it (a see-through layer keeps the depth).
inline void Put (const Draw &D, uint16_t *row, int x, uint16_t c, float *zr, float t, uint16_t *idr)
{
	if (D.blend)
	{
		row[x] = Blend(row[x], c, D.blend);
		return;
	}
	row[x] = c;
	if (zr)
		zr[x] = t;
	if (idr)
		idr[x] = D.id;
}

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
// u = su (d.ex) / (d.ez) + ku, v likewise: three sums and a divide a pixel. zr: behind what is
// nearer (null: painted back to front).
void FlatRow (const Frame &F, const Draw &D, int y, int x0, int x1, uint16_t *row, float *zr, uint16_t *idr)
{
	const float e = -(y + 0.5f - F.cy) / F.f;
	const float dx = F.ez.x * F.a, ux = F.ex.x * F.a, vx = F.ey.x * F.a;
	float den = F.ez.x * F.b0 + F.ez.y * e + F.ez.z + dx * x0;
	float nu  = F.ex.x * F.b0 + F.ex.y * e + F.ex.z + ux * x0;
	float nv  = F.ey.x * F.b0 + F.ey.y * e + F.ey.z + vx * x0;
	const float su = D.nO * D.Ku, sv = -D.nO * D.Kv;

	for (int x = x0; x <= x1; x++, den += dx, nu += ux, nv += vx)
	{
		const float r = 1.0f / den, t = D.nO * r;
		if ((!D.whole || zr) && t <= kNear)   // behind the eye, or too close
			continue;
		if (zr && t >= zr[x])
			continue;
		const float tu = su * nu * r + D.ku, tv = sv * nv * r + D.kv;
		if (tu < 0.0f || tv < 0.0f)
			continue;
		const unsigned ix = (unsigned) tu, iy = (unsigned) tv;
		if (ix >= F.tw || iy >= F.th || !Inside(D, ix, iy))
			continue;
		const uint32 off = iy * F.ppl + ix;
		if (D.dep[off] != D.pz || (D.skip && D.skip[off]))
			continue;
		uint16_t c = D.pix[off];
		if (D.dressed)
			c = Dress(D, off, c, tu, tv);
		Put(D, row, x, c, zr, t, idr);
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
	int light;               // how bright, of 32, by how it faces the light; -1: by shade
	uint16_t id;             // AntiAliasing: the surface it is
	// Round Sharp Edges: a strip of a rim, lit by how far in from the outline each pixel lies.
	bool rim = false;
	uint8_t rimLevel = 0;    // its slab's level
	float rimU = 0.0f, rimV = 0.0f, rimNu = 0.0f, rimNv = 0.0f;   // a point of the outline and its inward normal (texels)
	float rimR = 1.0f;       // texels in from the outline to the face
	float rimSlack = 0.0f;   // Smoothing: how far a strip may draw past where the outline's texels say
	float facing = 0.0f;     // how much the rim faces the light, -1 to 1
	int wallB = 32;          // the wall's brightness below it, of 32
};

// A plane's point at texel (u, v), s along its normal from its centre O.
inline Vec TexelPoint (const Frame &F, const Vec &O, float u, float v, float s)
{
	return O + F.ex * ((u - F.tw * 0.5f) / F.Ku) - F.ey * ((v - F.th * 0.5f) / F.Kv) + F.ez * s;
}

// A quad's outline on screen into W, what lies behind the near plane cut off; false: none of it
// on screen.
bool ProjectQuad (const Frame &F, const Vec q[4], float par, int h, PWall &W)
{
	Vec c[8];
	int m = 0;
	for (int i = 0; i < 4; i++)
	{
		const Vec &a = q[i], &b = q[(i + 1) & 3];
		if (a.z > kNear)
			c[m++] = a;
		if ((a.z > kNear) != (b.z > kNear))
			c[m++] = a + (b - a) * ((kNear - a.z) / (b.z - a.z));
	}
	if (m < 3)
		return false;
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
	return W.y0 <= W.y1;
}

// The side a wall faces, for its shading without Shadows.
inline int WallSide (float nu, float nv)
{
	return std::fabs(nu) >= std::fabs(nv) ? (nu < 0.0f ? kLeft : kRight) : (nv < 0.0f ? kTop : kBottom);
}

// The wall from texel-grid point a to b (the solid on its right), a quad from s0 to s1 along
// the plane's normal, if it faces the eye. lit: shaded smoothly by how it faces the light.
void AddWall (const Frame &F, const Vec &O, float s0, float s1, float par, int h, float au, float av, float bu,
              float bv, bool lit, std::vector<PWall> &out)
{
	auto Pt = [&](float u, float v, float s) { return TexelPoint(F, O, u, v, s); };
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
	PWall W;
	if (!ProjectQuad(F, q, par, h, W))
		return;
	W.N = N;
	W.NQ = NQ;
	W.inU = -nu * 0.5f;
	W.inV = -nv * 0.5f;
	W.shade = WallSide(nu, nv);
	W.light = lit ? (int) (22.0f + 6.0f * (nu * F.lu + nv * F.lv)) : -1;
	W.id = 0;
	out.push_back(W);
}

// ---- Apply Round Sharp Edges: each slab's walls stop short of its face, and strips curve from
// them in to it, the face left out where they are: its edge rounded, its pixels carried over.

const int kRimStrips = 4;   // the flat strips a rounded edge is made of

struct RimSpec
{
	float face;     // along the normal: the face the walls round into
	float drop;     // how far below it the rounding starts
	float inset;    // texels in from the outline it reaches the face
	float slack;    // Smoothing: how far past the texels' outline a strip still draws
};

// The wall from texel-grid point a to b (the solid on its right) from s0 or s1 (whichever is not
// the face) to where the rounding starts, then the rounding. ma, mb: how the strips' inner edge
// moves at a and b for each texel in, the run's ends mitred to its neighbours'.
void AddRoundedWall (const Frame &F, const Vec &O, float s0, float s1, const RimSpec &R, uint8_t level, float par, int h,
                     float au, float av, float bu, float bv, float mau, float mav, float mbu, float mbv, bool lit,
                     std::vector<PWall> &out)
{
	const float base = std::fabs(s1 - R.face) > std::fabs(s0 - R.face) ? s1 : s0;   // the end away from the face
	const float toward = R.face >= base ? 1.0f : -1.0f;   // from it to the face
	const float top = R.face - toward * R.drop;
	if (std::fabs(top - base) > 1e-4f)
		AddWall(F, O, base, top, par, h, au, av, bu, bv, lit, out);
	const float du = bu - au, dv = bv - av, len = std::sqrt(du * du + dv * dv);
	if (len <= 0.0f)
		return;
	const float tu = du / len, tv = dv / len, nu = tv, nv = -tu;   // along it; out of the solid
	// How far in the inner edge can go before its ends cross (a short run between two corners).
	const float shrink = (mbu - mau) * tu + (mbv - mav) * tv;
	const float deepest = shrink < 0.0f ? std::min(R.inset, len / -shrink) : R.inset;
	const float lu = lit ? F.lu : -0.7071f, lv = lit ? F.lv : -0.7071f;   // unlit walls: lit from the top left
	const float facing = nu * lu + nv * lv;
	static const int kSideB[5] = { 32, 24, 20, 28, 16 };   // Shade's sides, of 32
	const int wallB = lit ? (int) (22.0f + 6.0f * facing) : kSideB[WallSide(nu, nv)];
	auto Pt = [&](float u, float v, float s) { return TexelPoint(F, O, u, v, s); };
	const Vec out3 = F.ex * (nu / F.Ku) - F.ey * (nv / F.Kv);   // out of the solid, world
	for (int i = 0; i < kRimStrips; i++)
	{
		const float a0 = i * 0.5f * kPi / kRimStrips, a1 = (i + 1) * 0.5f * kPi / kRimStrips;
		float j0 = R.inset * (1.0f - std::cos(a0)), j1 = R.inset * (1.0f - std::cos(a1));
		if (j0 >= deepest)
			break;
		float h0 = std::sin(a0), h1 = std::sin(a1);
		if (j1 > deepest)   // cut where the ends cross: a triangle
		{
			j1 = deepest;
			h1 = std::sqrt(std::max(0.0f, 1.0f - (1.0f - deepest / R.inset) * (1.0f - deepest / R.inset)));
		}
		const float z0 = top + toward * R.drop * h0, z1 = top + toward * R.drop * h1;
		const Vec q[4] = { Pt(au + j0 * mau, av + j0 * mav, z0), Pt(bu + j0 * mbu, bv + j0 * mbv, z0),
		                   Pt(bu + j1 * mbu, bv + j1 * mbv, z1), Pt(au + j1 * mau, av + j1 * mav, z1) };
		Vec N = Cross(q[1] - q[0], q[3] - q[0]);
		const float mid = 0.5f * (a0 + a1);
		if (Dot(N, out3 * std::cos(mid) + F.ez * (toward * std::sin(mid))) < 0.0f)
			N = N * -1.0f;
		const float NQ = Dot(N, q[0]);
		if (NQ >= 0.0f || Dot(N, N) < 1e-12f)
			continue;
		PWall W;
		if (!ProjectQuad(F, q, par, h, W))
			continue;
		W.N = N;
		W.NQ = NQ;
		W.inU = -nu * 0.02f;   // the texel under it, just inside
		W.inV = -nv * 0.02f;
		W.shade = WallSide(nu, nv);
		W.light = -1;
		W.id = 0;
		W.rim = true;
		W.rimLevel = level;
		W.rimU = au;
		W.rimV = av;
		W.rimNu = -nu;
		W.rimNv = -nv;
		W.rimR = R.inset;
		W.rimSlack = R.slack;
		W.facing = facing;
		W.wallB = wallB;
		out.push_back(W);
	}
}

// Every wall, in one strip of rows, of the outline of the texels at level minLevel or higher
// that faces the eye: the outline read off in straight runs, each a quad from s0 to s1. rim:
// Round Sharp Edges, where the texel inside is at minLevel itself and not on the frame's edge.
void BuildWalls (const Frame &F, const Vec &O, const uint8_t *lev, uint8_t minLevel, float s0, float s1, float par,
                 int w, int h, int chunk, const RimSpec *rim, std::vector<PWall> &out)
{
	out.clear();
	const int Wd = (int) F.tw, Ht = (int) F.th, ppl = (int) F.ppl;
	const int rows = (Ht + kChunks - 1) / kChunks, ya = chunk * rows, yb = std::min(Ht, ya + rows);
	if (ya >= Ht)
		return;
	auto solid = [&](int x, int y) { return lev[y * ppl + x] >= minLevel; };
	auto top = [&](int x, int y) { return rim && lev[y * ppl + x] == minLevel; };
	// A grid point's corner: 1 the solid turns round it (or meets it only diagonally), -1 it
	// wraps round it, 0 straight on (or on the frame's edge).
	auto corner = [&](int px, int py) {
		if (px <= 0 || py <= 0 || px >= Wd || py >= Ht)
			return 0;
		const bool tl = solid(px - 1, py - 1), tr = solid(px, py - 1), bl = solid(px - 1, py), br = solid(px, py);
		const int count = tl + tr + bl + br;
		return count == 1 || (count == 2 && tl == br) ? 1 : count == 3 ? -1 : 0;
	};
	// kind 1 or 2: the solid on one side or the other; 3 or 4: the same, rounded.
	auto emit = [&](int kind, float au, float av, float bu, float bv) {
		if (kind <= 2)
		{
			AddWall(F, O, s0, s1, par, h, au, av, bu, bv, F.litAll, out);
			return;
		}
		const float len = std::fabs(bu - au) + std::fabs(bv - av);
		const float tu = (bu - au) / len, tv = (bv - av) / len, nu = -tv, nv = tu;   // along; into the solid
		const int ca = corner((int) au, (int) av), cb = corner((int) bu, (int) bv);
		AddRoundedWall(F, O, s0, s1, *rim, minLevel, par, h, au, av, bu, bv, nu + ca * tu, nv + ca * tv, nu - cb * tu,
		               nv - cb * tv, F.litAll, out);
	};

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
				o = r && !l ? (x > 0 && top(x, y) ? 3 : 1) : l && !r ? (x < Wd && top(x - 1, y) ? 4 : 2) : 0;
			}
			if (o != kind[x])
			{
				if (kind[x] == 1 || kind[x] == 3)
					emit(kind[x], (float) x, (float) y, (float) x, (float) start[x]);
				else if (kind[x])
					emit(kind[x], (float) x, (float) start[x], (float) x, (float) y);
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
				o = b && !a ? (y > 0 && top(x, y) ? 3 : 1) : a && !b ? (y < Ht && top(x, y - 1) ? 4 : 2) : 0;
			}
			if (o != run)
			{
				if (run == 1 || run == 3)
					emit(run, (float) from, (float) y, (float) x, (float) y);
				else if (run)
					emit(run, (float) x, (float) y, (float) from, (float) y);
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
                  float s0, float s1, float corner, float par, int h, const RimSpec *rim, uint8_t level,
                  std::vector<SEdge> &edges, bool *faceWhole, std::vector<PWall> &walls)
{
	thread_local FLoop sm;
	thread_local std::vector<float> mu, mv;   // Round Sharp Edges: each corner's mitre, inward
	edges.clear();
	walls.clear();
	*faceWhole = true;
	auto border = [&](float u, float v) { return u <= 1e-3f || v <= 1e-3f || u >= F.tw - 1e-3f || v >= F.th - 1e-3f; };
	for (size_t li = chunk; li < loops.size(); li += kChunks)
	{
		SmoothLoop(loops[li], (int) F.tw, (int) F.th, corner, sm);
		const int m = (int) sm.u.size();
		if (m < 3)
			continue;
		if (rim && solid)   // each corner's inner edges meet on its bisector
		{
			mu.assign(m, 0.0f);
			mv.assign(m, 0.0f);
			auto inward = [&](int i, float *nu, float *nv) {   // segment i to i + 1's: the solid on its right
				const int j = (i + 1) % m;
				const float du = sm.u[j] - sm.u[i], dv = sm.v[j] - sm.v[i], len = std::sqrt(du * du + dv * dv);
				*nu = len > 0.0f ? -dv / len : 0.0f;
				*nv = len > 0.0f ? du / len : 0.0f;
			};
			for (int i = 0; i < m; i++)
			{
				float au, av, bu, bv;
				inward((i + m - 1) % m, &au, &av);
				inward(i, &bu, &bv);
				const float k = 1.0f + au * bu + av * bv;
				mu[i] = k > 0.3f ? (au + bu) / k : bu;
				mv[i] = k > 0.3f ? (av + bv) / k : bv;
			}
		}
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
					if (rim && !(border(sm.u[p], sm.v[p]) && border(sm.u[j], sm.v[j])))   // the frame's sides stay square
					{
						float nu = 0.0f, nv = 0.0f;
						const float du = sm.u[j] - sm.u[p], dv = sm.v[j] - sm.v[p], len = std::sqrt(du * du + dv * dv);
						if (len > 0.0f)
						{
							nu = -dv / len;
							nv = du / len;
						}
						const bool bp = border(sm.u[p], sm.v[p]), bj = border(sm.u[j], sm.v[j]);
						AddRoundedWall(F, O, s0, s1, *rim, level, par, h, sm.u[p], sm.v[p], sm.u[j], sm.v[j], bp ? nu : mu[p],
						               bp ? nv : mv[p], bj ? nu : mu[j], bj ? nv : mv[j], true, walls);
					}
					else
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
	const float su = D.nO * D.Ku, sv = -D.nO * D.Kv;

	for (int x = x0; x <= x1; x++, den += dx, nu += ux, nv += vx)
	{
		const float r = 1.0f / den, t = D.nO * r;
		if (t <= kNear || (zr && t >= zr[x]))
			continue;
		const float tu = su * nu * r + D.ku, tv = sv * nv * r + D.kv;
		if (tu < 0.0f || tv < 0.0f)
			continue;
		const unsigned ix = (unsigned) tu, iy = (unsigned) tv;
		if (ix >= F.tw || iy >= F.th || !Inside(D, ix, iy))
			continue;
		const uint32 off = iy * F.ppl + ix;
		if (D.skip && D.skip[off])
			continue;
		if (D.rimClip > 0.0f && D.lev[off] <= D.level &&   // the rounding's (outside the texels: the edge)
		    (D.lev[off] < D.level || RimDistance(D.reach, off, tu - ix, tv - iy) < D.rimClip))
			continue;
		uint16_t colour;
		if (NearColour(F, D, (int) ix, (int) iy, &colour))
		{
			if (D.dressed)
				colour = Dress(D, off, colour, tu, tv);
			Put(D, row, x, colour, zr, t, idr);
		}
	}
}

// Depth: the face toward the eye, as the flat plane but behind what is nearer.
void FaceRow (const Frame &F, const Draw &D, int y, int x0, int x1, uint16_t *row, float *zr, uint16_t *idr)
{
	const float e = -(y + 0.5f - F.cy) / F.f;
	const float dx = F.ez.x * F.a, ux = F.ex.x * F.a, vx = F.ey.x * F.a;
	float den = F.ez.x * F.b0 + F.ez.y * e + F.ez.z + dx * x0;
	float nu  = F.ex.x * F.b0 + F.ex.y * e + F.ex.z + ux * x0;
	float nv  = F.ey.x * F.b0 + F.ey.y * e + F.ey.z + vx * x0;
	const float su = D.nO * D.Ku, sv = -D.nO * D.Kv;

	for (int x = x0; x <= x1; x++, den += dx, nu += ux, nv += vx)
	{
		const float r = 1.0f / den, t = D.nO * r;
		if (t <= kNear || t >= zr[x])
			continue;
		const float tu = su * nu * r + D.ku, tv = sv * nv * r + D.kv;
		if (tu < 0.0f || tv < 0.0f)
			continue;
		const unsigned ix = (unsigned) tu, iy = (unsigned) tv;
		if (ix >= F.tw || iy >= F.th || !Inside(D, ix, iy))
			continue;
		const uint32 off = iy * F.ppl + ix;
		if (D.lev[off] != D.level || (D.skip && D.skip[off]))
			continue;
		if (D.rimClip > 0.0f && RimDistance(D.reach, off, tu - ix, tv - iy) < D.rimClip)   // the rounding's
			continue;
		uint16_t c = D.pix[off];
		if (D.dressed)
			c = Dress(D, off, c, tu, tv);
		Put(D, row, x, c, zr, t, idr);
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
	const bool alongV = std::fabs(W.inU) > std::fabs(W.inV);   // Voxels: the seams cross the run

	for (int x = x0; x <= x1; x++, den += dN, nu += ux, nv += vx)
	{
		const float t = W.NQ / den;
		if (t <= kNear || t >= zr[x])
			continue;
		const float fu = D.ku + t * nu, fv = D.kv - t * nv;
		const int iu = std::min(tw, std::max(0, (int) std::floor(fu + W.inU)));
		const int iv = std::min(th, std::max(0, (int) std::floor(fv + W.inV)));
		uint16_t colour;
		if (W.rim)
		{
			// Drawn inside its slab and no deeper than the middle of the shape (where the other
			// side's strips take over); lit from the wall's shade to the face's by how far in.
			const uint32 off = (uint32) iv * F.ppl + iu;
			const float in = (fu - W.rimU) * W.rimNu + (fv - W.rimV) * W.rimNv;
			const uint8_t L = D.lev[off];
			if (L < W.rimLevel ? in > W.rimSlack :
			    L == W.rimLevel && in > RimDistance(D.reach, off, fu + W.inU - iu, fv + W.inV - iv) + W.rimSlack + 0.02f)
				continue;
			if (!NearColour(F, D, iu, iv, &colour))
				continue;
			const float c = 1.0f - std::min(1.0f, std::max(0.0f, in / W.rimR)), s = std::sqrt(1.0f - c * c);
			const float b = W.wallB + (32 - W.wallB) * s + 16.0f * W.facing * s * c;   // and a sheen where it faces the light
			colour = Scale(colour, (int) std::lround(std::min(44.0f, std::max(6.0f, b))));
			if (D.mul)
				colour = Scale(colour, D.mul[off]);
			if (D.glow)
				colour = AddSat(colour, Light(D.glow[off], D.glowK));
			row[x] = colour;
			zr[x] = t;
			if (idr)
				idr[x] = W.id;
			continue;
		}
		if (W.light >= 0)
		{
			if (!NearColour(F, D, iu, iv, &colour))
				continue;
			colour = Light(colour, W.light);
		}
		else
			colour = Shade(D.pix[(uint32) iv * F.ppl + iu], W.shade);
		if (D.mul || D.glow)
		{
			const uint32 off = (uint32) iv * F.ppl + iu;
			if (D.mul)
				colour = Scale(colour, D.mul[off]);
			if (D.glow)
				colour = AddSat(colour, Light(D.glow[off], D.glowK));
		}
		if (D.voxel)
		{
			const float s = alongV ? fv - std::floor(fv) : fu - std::floor(fu);
			if (s < 0.12f || s > 0.88f)
				colour = Light(colour, 22);
		}
		row[x] = colour;
		zr[x] = t;
		if (idr)
			idr[x] = W.id;
	}
}

// ---- Apply AntiAliasing: FXAA on the edges where one surface meets another or the background,
// the pixel art inside each surface left as it is.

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

// ---- Tile Painter: this game's tiles told apart by their graphics, wherever VRAM holds them.

// Each BG's bits a pixel in each mode (0: no tiles).
const uint8_t kBpp[8][4] = { { 2, 2, 2, 2 }, { 4, 4, 2, 0 }, { 4, 4, 0, 0 }, { 8, 4, 0, 0 },
                             { 8, 2, 0, 0 }, { 4, 2, 0, 0 }, { 4, 0, 0, 0 }, { 0, 0, 0, 0 } };

uint32_t TileHash (uint32_t addr, int bytes)   // FNV-1a over a tile's data
{
	uint32_t h = 2166136261u ^ (uint32_t) bytes;
	for (int i = 0; i < bytes; i++)
	{
		h ^= Memory.VRAM[(addr + i) & 0xffff];
		h *= 16777619u;
	}
	return h ? h : 1;
}

// A BG pixel's 8x8 tile: its data's address and depth, where in its cell (8x8 or 16x16) it lies,
// and the cell, in SNES columns and lines.
struct TileAt
{
	uint32_t addr;
	int bpp;
	float fx, fy;
	int col0, line0, sizeH, sizeV;
};

bool BGTileAt (const SLayerCapture &c, int bg, int col, int y, TileAt *t)
{
	if (y < 0 || y >= c.Height)
		return false;
	const int line = std::min(y, SNES_HEIGHT_EXTENDED);
	const int mode = c.Mode[line] & 7, bpp = kBpp[mode][bg];
	if (!bpp)
		return false;
	const int sizeH = (c.BigTiles[bg][line] || mode == 5 || mode == 6) ? 16 : 8, sizeV = c.BigTiles[bg][line] ? 16 : 8;
	const int sx = (col + c.HOfs[bg][line]) & 1023, sy = (y + c.VOfs[bg][line]) & 1023;
	const int tx = (sx / sizeH) & 63, ty = (sy / sizeV) & 63, scs = c.SCSize[bg][line];
	uint32_t a = c.SCBase[bg][line] + (ty & 31) * 32 + (tx & 31);
	if (tx >= 32 && (scs & 1))
		a += 1024;
	if (ty >= 32 && (scs & 2))
		a += (scs & 1) ? 2048 : 1024;
	a = (a << 1) & 0xffff;
	const unsigned entry = Memory.VRAM[a] | (Memory.VRAM[(a + 1) & 0xffff] << 8);
	int subx = (sx % sizeH) / 8, suby = (sy % sizeV) / 8;
	if (entry & 0x4000)
		subx = sizeH / 8 - 1 - subx;
	if (entry & 0x8000)
		suby = sizeV / 8 - 1 - suby;
	const int tile = ((entry & 0x3ff) + subx + suby * 16) & 0x3ff;
	t->addr = ((uint32_t) (c.NameBase[bg][line] << 1) + tile * bpp * 8) & 0xffff;
	t->bpp = bpp;
	t->fx = ((sx % sizeH) + 0.5f) / sizeH;
	t->fy = ((sy % sizeV) + 0.5f) / sizeV;
	t->col0 = col - sx % sizeH;
	t->line0 = y - sy % sizeV;
	t->sizeH = sizeH;
	t->sizeV = sizeV;
	return true;
}

// A sprite's 8x8 tile at (col, row) of it as stored: its data's address.
uint32_t SpriteTileAddr (const SOBJ &s, int col, int row)
{
	const int name = s.Name;
	const int tile = (((name & 0x0f) + col) & 0x0f) | (((name & 0xf0) + row * 16) & 0xf0) | (name & 0x100);
	return (PPU.OBJNameBase + (tile << 5) + ((tile & 0x100) ? PPU.OBJNameSelect : 0)) & 0xffff;
}

// The sprite of priority pri in front at SNES column col, line y; -1: none.
int SpriteAt (int pri, int col, int y, int *sw, int *sh, int *top)
{
	const uint8_t *sz = kSpriteSizes[PPU.OBJSizeSelect & 7];
	for (int i = 0; i < 128; i++)
	{
		const int idx = (PPU.FirstSprite + i) & 127;
		const SOBJ &s = PPU.OBJ[idx];
		if (s.Priority != pri)
			continue;
		const int w = s.Size ? sz[2] : sz[0], h = s.Size ? sz[3] : sz[1];
		if (col < s.HPos || col >= s.HPos + w)
			continue;
		int t = s.VPos;
		if (y < t)
			t -= 256;
		if (y < t || y >= t + h)
			continue;
		*sw = w;
		*sh = h;
		*top = t;
		return idx;
	}
	return -1;
}

// A painted height's share at (fx, fy) of its tile or sprite: box, dome, ramps right, left, up, down.
float ShapeFactor (int shape, float fx, float fy)
{
	switch (shape)
	{
		case 1:
		{
			const float dx = 2.0f * fx - 1.0f, dy = 2.0f * fy - 1.0f;
			return 1.0f - 0.3f * (dx * dx + dy * dy);
		}
		case 2: return 0.25f + 0.75f * fx;
		case 3: return 1.0f - 0.75f * fx;
		case 4: return 1.0f - 0.75f * fy;
		case 5: return 0.25f + 0.75f * fy;
		default: return 1.0f;
	}
}

// A painted tile: height plus one in the low byte, shape above.
inline uint8_t PaintThick (uint16_t p, float fx, float fy)
{
	return (uint8_t) (std::lround(((p & 0xff) - 1) * ShapeFactor(p >> 8, fx, fy)) + 1);
}

// The render thread's copy of this game's painted tiles.
std::unordered_map<uint32_t, uint16_t> g_paints;

// A tile's paint (0: none), looked up once a frame for each tile in VRAM.
uint16_t CachedPaint (std::vector<uint16_t> &cache, uint32_t addr, int bpp)
{
	uint16_t &slot = cache[(bpp == 2 ? 0 : bpp == 4 ? 1 : 2) * 4096 + ((addr >> 4) & 4095)];
	if (!slot)
	{
		const auto it = g_paints.find(TileHash(addr, bpp * 8));
		slot = it == g_paints.end() ? 0xffff : it->second;
	}
	return slot == 0xffff ? 0 : slot;
}

// ---- Depth by tile: each texel of a plane its own thickness, the plane a slab for each.

const int kMaxLevels = 12;   // the distinct thicknesses a plane keeps

// A layer's own thickness, from the Settings.
int LayerDepth (const Options &o, int layer)
{
	return std::max(kLayerDepthMin, std::min(kLayerDepthMax, o.layerDepth[layer]));
}

int LayerPosition (const Options &o, int layer)
{
	return std::max(kLayerPositionMin, std::min(kLayerPositionMax, o.layerPosition[layer]));
}

// The light, set for each frame before the workers read it: across, down (texels) and toward the eye.
float g_lightU = -0.5f, g_lightV = -0.5f, g_lightZ = 0.7f;

// Clay: thick puffed up from its outline, highest far from an edge, and each texel's shading.
void Clay (uint8_t *thick, int W, int H, int ppl, uint8_t *shade)
{
	thread_local std::vector<uint16_t> d;
	d.assign((size_t) W * H, 0);
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++)
			d[(size_t) y * W + x] = thick[y * ppl + x] ? 0xffff : 0;
	auto D = [&](int x, int y) -> int {   // past the frame counts as inside: its edges stay square
		return x < 0 || y < 0 || x >= W || y >= H ? 0xffff : d[(size_t) y * W + x];
	};
	for (int y = 0; y < H; y++)   // chamfer distance, 3 a step and 4 a diagonal
		for (int x = 0; x < W; x++)
		{
			uint16_t &v = d[(size_t) y * W + x];
			if (v)
				v = (uint16_t) std::min<int>(v, std::min(std::min(D(x - 1, y) + 3, D(x, y - 1) + 3),
				                                          std::min(D(x - 1, y - 1) + 4, D(x + 1, y - 1) + 4)));
		}
	for (int y = H - 1; y >= 0; y--)
		for (int x = W - 1; x >= 0; x--)
		{
			uint16_t &v = d[(size_t) y * W + x];
			if (v)
				v = (uint16_t) std::min<int>(v, std::min(std::min(D(x + 1, y) + 3, D(x, y + 1) + 3),
				                                          std::min(D(x + 1, y + 1) + 4, D(x - 1, y + 1) + 4)));
		}
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++)
		{
			uint8_t &t = thick[y * ppl + x];
			if (t <= 1)
				continue;
			const float dist = std::min(64.0f, d[(size_t) y * W + x] / 3.0f), reach = 1.0f + (t - 1) * 0.4f;
			const float f = std::max(0.3f, std::min(1.0f, std::sqrt(dist / reach)));
			t = (uint8_t) (std::lround((t - 1) * f) + 1);
		}
	if (!shade)
		return;
	auto Ht = [&](int x, int y) -> float {   // past the frame, the edge's own: no slope there
		const uint8_t t = thick[std::min(H - 1, std::max(0, y)) * ppl + std::min(W - 1, std::max(0, x))];
		return t ? (float) (t - 1) : 0.0f;
	};
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++)
		{
			uint8_t &s = shade[y * ppl + x];
			s = 32;
			if (!thick[y * ppl + x])
				continue;
			const float gx = Ht(x + 1, y) - Ht(x - 1, y), gy = Ht(x, y + 1) - Ht(x, y - 1);
			const Vec n = Normalize(Vec{ -gx, -gy, 2.0f });
			const float lit = (n.x * g_lightU + n.y * g_lightV + n.z * g_lightZ) / std::max(0.2f, g_lightZ);
			s = (uint8_t) std::max(12.0f, std::min(48.0f, 32.0f * (0.45f + 0.55f * lit)));
		}
}

// Round Sharp Edges: for each texel of a plane, the texels from it to its level's outline going
// left, right, up and down through its own level (255: a higher level or the frame's edge first).
void RimReach (const uint8_t *lev, int W, int H, int ppl, uint8_t *reach)
{
	auto next = [&](uint32 off, uint32 prev, bool edge, int dir) -> uint8_t {
		const uint8_t L = lev[off];
		if (!L)
			return 0;
		if (edge || lev[prev] > L)
			return 255;
		if (lev[prev] < L)
			return 1;
		const uint8_t r = reach[4 * (size_t) prev + dir];
		return r >= 254 ? 255 : (uint8_t) (r + 1);
	};
	for (int y = 0; y < H; y++)
	{
		const uint32 row = (uint32) y * ppl;
		for (int x = 0; x < W; x++)
			reach[4 * (size_t) (row + x) + 0] = next(row + x, row + x - 1, x == 0, 0);
		for (int x = W - 1; x >= 0; x--)
			reach[4 * (size_t) (row + x) + 1] = next(row + x, row + x + 1, x == W - 1, 1);
	}
	for (int x = 0; x < W; x++)
	{
		for (int y = 0; y < H; y++)
			reach[4 * ((size_t) y * ppl + x) + 2] = next((uint32) y * ppl + x, (uint32) (y - 1) * ppl + x, y == 0, 2);
		for (int y = H - 1; y >= 0; y--)
			reach[4 * ((size_t) y * ppl + x) + 3] = next((uint32) y * ppl + x, (uint32) (y + 1) * ppl + x, y == H - 1, 3);
	}
}

// Every texel of a plane a thickness: its layer's; a solid tile's (a BG tile whose every pixel
// on screen is the plane's), a share of that; a sprite's, the layer's scaled by its width; or a
// painted tile's. The plane's levels are its distinct thicknesses, thinnest first, none past `cap`;
// lev gets each texel's level (0: not the plane's). Clay: shade gets each texel's shading.
int PlaneHeights (const SLayerCapture &c, int layer, uint8 pz, const Options &o, float cap, uint8_t *lev,
                  float heights[kMaxLevels], uint8_t *shade)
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
	const bool painted = o.depth && !g_paints.empty();
	thread_local std::vector<uint16_t> cache;
	if (painted)
		cache.assign(3 * 4096, 0);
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
	if (painted && layer < S9X_LAYER_OBJ)
	{
		for (int y = 0; y < H; y++)
			for (int x = 0; x < W; x++)
			{
				uint8_t &t = thick[y * ppl + x];
				TileAt ta;
				if (!t || !BGTileAt(c, layer, x * c.Columns / W - wide, y, &ta))
					continue;
				if (const uint16_t p = CachedPaint(cache, ta.addr, ta.bpp))
					t = PaintThick(p, ta.fx, ta.fy);
			}
	}
	else if (o.depth && (o.tiles || painted) && layer == S9X_LAYER_OBJ && pz >= 36)
	{
		// Each sprite of this priority as thick as its width says (or as painted), the one in front
		// painted last.
		const int pri = (pz - 36) / 4;
		const float across = (float) W / c.Columns;   // texels to a SNES column
		const uint8_t *sz = kSpriteSizes[PPU.OBJSizeSelect & 7];
		for (int i = 127; i >= 0; i--)
		{
			const SOBJ &s = PPU.OBJ[(PPU.FirstSprite + i) & 127];
			if (s.Priority != pri)
				continue;
			const int sw = s.Size ? sz[2] : sz[0], sh = s.Size ? sz[3] : sz[1];
			uint16_t paint = 0;
			for (int row = 0; painted && !paint && row < sh / 8; row++)
				for (int col = 0; !paint && col < sw / 8; col++)
					paint = CachedPaint(cache, SpriteTileAddr(s, col, row), 4);
			if (!paint && !o.tiles)
				continue;
			const uint8_t t = (uint8_t) (std::min(64, (base * sw + 8) / 16) + 1);   // a 16-wide sprite: the layer's
			const int x0 = std::max(0, (int) ((s.HPos + wide) * across));
			const int x1 = std::min(W, (int) ((s.HPos + wide + sw) * across));
			const float spanX = std::max(1.0f, sw * across);
			for (int wrap = 0; wrap < 2; wrap++)   // one past the bottom comes in at the top
			{
				const int top = (int) s.VPos - wrap * 256;
				for (int y = std::max(0, top); y < std::min(H, top + sh); y++)
					for (int x = x0; x < x1; x++)
						if (dep[y * ppl + x] == pz)
							thick[y * ppl + x] = paint ? PaintThick(paint, (x - (s.HPos + wide) * across + 0.5f) / spanX,
							                                         (y - top + 0.5f) / sh)
							                           : t;
			}
		}
	}
	if (o.depth && o.shape == kShapeClay)
		Clay(thick.data(), W, H, ppl, shade);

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
	float drop = 0.0f;    // Round Sharp Edges: how far below the face its edge's rounding starts
};

// ---- Lighting.

// Game Lights: how a layer mixes in, by its lines' colour math: a sub-screen layer added to (or
// taken from) the main screen is a light (or a shade), half added a see-through layer.
uint8_t LayerBlend (const SLayerCapture &c, int layer)
{
	if (layer == S9X_LAYER_BACKDROP)
		return kBlendOpaque;
	const int bit = 1 << layer;
	int onMain = 0, votes[5] = {};
	for (int y = 0; y < std::min(c.Height, SNES_HEIGHT_EXTENDED + 1); y++)
	{
		if (c.MainOn[y] & bit)
		{
			onMain++;
			continue;
		}
		if (!(c.SubOn[y] & bit) || !(c.MathCtl[y] & 2) || !(c.MathSel[y] & 0x3f))
			continue;
		const uint8 s = c.MathSel[y];
		votes[(s & 0x80) ? ((s & 0x40) ? kBlendHalfSub : kBlendSub) : ((s & 0x40) ? kBlendHalfAdd : kBlendAdd)]++;
	}
	int best = kBlendAdd;
	for (int m = kBlendHalfAdd; m <= kBlendHalfSub; m++)
		if (votes[m] > votes[best])
			best = m;
	return votes[best] > onMain ? (uint8_t) best : (uint8_t) kBlendOpaque;
}

// Apply Shadows: the light reaching each texel of plane b (32 all of it) past the planes nearer
// the front, each shadow su, sv texels across and down for each unit behind its caster.
bool ShadowMask (const SLayerCapture &c, const Plane *planes, int n, int b, float su, float sv, const Options &o,
                 uint8_t *out)
{
	const int W = c.Width, H = c.Height, ppl = c.PPL;
	thread_local std::vector<uint8_t> occ;   // how dark the darkest caster over each texel is, percent
	occ.assign((size_t) W * H, 0);
	bool any = false;
	for (int a = 0; a < n; a++)
	{
		const int k = std::max(kShadowStrengthMin, std::min(kShadowStrengthMax, o.layerShadow[planes[a].layer]));
		if (a == b || !k || planes[a].wz >= planes[b].wz || planes[a].blend || planes[a].layer == S9X_LAYER_BACKDROP)
			continue;
		const float dz = planes[b].wz - planes[a].wz;
		const int ox = (int) std::lround(su * dz), oy = (int) std::lround(sv * dz);
		if (std::abs(ox) >= W || std::abs(oy) >= H)
			continue;
		const uint8 *dep = c.Depth[planes[a].layer];
		const uint8 pz = planes[a].z;
		for (int y = std::max(0, oy); y < std::min(H, H + oy); y++)
		{
			const uint8 *src = dep + (y - oy) * ppl;
			uint8_t *row = &occ[(size_t) y * W];
			for (int x = std::max(0, ox); x < std::min(W, W + ox); x++)
				if (src[x - ox] == pz && row[x] < k)
					row[x] = (uint8_t) k;
		}
		any = true;
	}
	if (!any)
		return false;
	// Softened over 3x3, then that share of the light taken away.
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++)
		{
			int cover = 0;
			for (int yy = std::max(0, y - 1); yy <= std::min(H - 1, y + 1); yy++)
				for (int xx = std::max(0, x - 1); xx <= std::min(W - 1, x + 1); xx++)
					cover += occ[(size_t) yy * W + xx];
			out[y * ppl + x] = (uint8_t) (32 - cover * 22 / 900);
		}
	return true;
}

// Shadow tilt: a plane's shadow on a surface hinged at the foot of each of its shapes (the bottom of
// each column's run) and leaned back by tilt from upright to flat on the ground, laid where it falls
// in the frame in front of what is behind it. cover gets how dark, percent, each pixel is.
struct GroundCaster
{
	int layer;
	uint8 z;
	float wz;         // its place in the stack
	int strength;     // percent
};

void GroundShadow (const SLayerCapture &c, const Frame &F, const std::function<Vec(Vec)> &toEye, const GroundCaster &g,
                   float gap, const Vec &L, float tilt, float par, int w, int h, const float *zbuf, uint8_t *cover)
{
	const int W = c.Width, H = c.Height, ppl = c.PPL;
	const uint8 *dep = c.Depth[g.layer];
	const float st = std::sin(tilt), ct = std::cos(tilt);
	const float den = L.y * st - L.z * ct;   // L toward the light; the shadow falls away from it
	if (den <= 0.05f)                         // lit from below the ground: no shadow on it
		return;
	auto X = [&](float u) { return (u - W * 0.5f) / F.Ku; };
	auto Y = [&](float v) { return -(v - H * 0.5f) / F.Kv; };
	for (int x = 0; x < W; x++)
	{
		int base = -1, last = -100;
		for (int y = H - 1; y >= 0; y--)
		{
			if (dep[y * ppl + x] != g.z)
				continue;
			if (last - y > 3)   // a gap of more than two texels: a new shape's foot
				base = y;
			if (base < 0)
				base = y;
			last = y;
			const float yb = Y((float) base + 1);
			float lo[2] = { 1e30f, 1e30f }, hi[2] = { -1e30f, -1e30f }, zmin = 1e30f;
			bool seen = true;
			for (int corner = 0; corner < 4; corner++)   // the texel's corners, each to where it falls
			{
				const float u = (float) (x + (corner & 1)), v = (float) (y + (corner >> 1));
				const float ht = std::max(0.0f, Y(v) - yb);
				const float t = (ht * st + gap * ct) / den;
				const Vec E = toEye(Vec{ X(u) - L.x * t, Y(v) - L.y * t, g.wz - L.z * t });
				if (E.z <= kNear)
				{
					seen = false;
					break;
				}
				const float sx = F.cx + F.f * E.x / (E.z * par), sy = F.cy - F.f * E.y / E.z;
				lo[0] = std::min(lo[0], sx);
				hi[0] = std::max(hi[0], sx);
				lo[1] = std::min(lo[1], sy);
				hi[1] = std::max(hi[1], sy);
				zmin = std::min(zmin, E.z);
			}
			if (!seen)
				continue;
			const int x0 = std::max(0, (int) std::floor(lo[0])), x1 = std::min(w - 1, (int) std::ceil(hi[0]) - 1);
			const int y0 = std::max(0, (int) std::floor(lo[1])), y1 = std::min(h - 1, (int) std::ceil(hi[1]) - 1);
			if (x1 - x0 > 64 || y1 - y0 > 64)   // smeared across the frame near the eye
				continue;
			for (int py = y0; py <= y1; py++)
				for (int px = x0; px <= x1; px++)
				{
					const size_t i = (size_t) py * w + px;
					if (zmin < zbuf[i] - 0.01f && cover[i] < g.strength)   // in front of what is there
						cover[i] = (uint8_t) g.strength;
				}
		}
	}
}

// One running-sum box blur of three int channels along rows (step 1) or columns (step W).
void BoxPass (int *ch, int count, int lines, int step, int stride, int r)
{
	thread_local std::vector<int> line;
	line.resize(count);
	for (int l = 0; l < lines; l++)
	{
		int *p = ch + (size_t) l * stride;
		for (int i = 0; i < count; i++)
			line[i] = p[(size_t) i * step];
		int sum = 0;
		for (int i = -r; i <= r; i++)
			sum += line[std::max(0, std::min(count - 1, i))];
		for (int i = 0; i < count; i++)
		{
			p[(size_t) i * step] = sum / (2 * r + 1);
			sum += line[std::min(count - 1, i + r + 1)] - line[std::max(0, i - r)];
		}
	}
}

// Game Lights: the light the glowing layers and the brightest sprites give off, spread wide;
// false: nothing glows.
bool GlowMap (const SLayerCapture &c, const Plane *planes, int n, std::vector<uint16_t> &out)
{
	const int W = c.Width, H = c.Height, ppl = c.PPL;
	static std::vector<int> ch[3];
	for (auto &v : ch)
		v.assign((size_t) W * H, 0);
	bool any = false;
	for (int k = 0; k < n; k++)
	{
		const Plane &p = planes[k];
		const bool glows = p.blend == kBlendAdd || p.blend == kBlendHalfAdd;
		if (!glows && p.layer != S9X_LAYER_OBJ)
			continue;
		const uint16_t *pix = c.Pixels[p.layer] + c.Field;
		const uint8 *dep = c.Depth[p.layer];
		const int gain = glows ? (p.blend == kBlendAdd ? 2 : 1) : 4;   // halves: the sprites' only the hottest
		for (int y = 0; y < H; y++)
			for (int x = 0; x < W; x++)
			{
				const uint32 off = y * ppl + x;
				if (dep[off] != p.z)
					continue;
				int r, g, b;
				DECOMPOSE_PIXEL(pix[off], r, g, b);
				if (!glows && !(r >= 26 && g >= 18 && b <= 14))   // a fire's, a coin's: warm and bright
					continue;
				const size_t i = (size_t) y * W + x;
				ch[0][i] += r * gain;
				ch[1][i] += g * gain;
				ch[2][i] += b * gain;
				any = true;
			}
	}
	if (!any)
		return false;
	const int r = std::max(4, W / 40);
	Workers::Get().Run(3, [&](int i) {
		for (int pass = 0; pass < 3; pass++)
		{
			BoxPass(ch[i].data(), W, H, 1, W, r);
			BoxPass(ch[i].data(), H, W, W, 1, r);
		}
	});
	out.resize((size_t) ppl * H);
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++)
		{
			const size_t i = (size_t) y * W + x;
			out[y * ppl + x] = (uint16_t) BUILD_PIXEL(std::min(31, ch[0][i] / 2), std::min(31, ch[1][i] / 2),
			                                          std::min(31, ch[2][i] / 2));
		}
	return true;
}

// The backdrop's colour on the whole, for the diorama's box and the haze.
uint16_t BackdropColour (const SLayerCapture &c)
{
	const uint16_t *pix = c.Pixels[S9X_LAYER_BACKDROP] + c.Field;
	const uint8 *dep = c.Depth[S9X_LAYER_BACKDROP];
	long r = 0, g = 0, b = 0, count = 0;
	for (int y = 0; y < c.Height; y += 8)
		for (int x = 0; x < c.Width; x += 8)
			if (dep[y * c.PPL + x])
			{
				int rr, gg, bb;
				DECOMPOSE_PIXEL(pix[y * c.PPL + x], rr, gg, bb);
				r += rr;
				g += gg;
				b += bb;
				count++;
			}
	if (!count)
		return (uint16_t) BUILD_PIXEL(8, 10, 14);
	return (uint16_t) BUILD_PIXEL(r / count, g / count, b / count);
}

// ---- Effects on the finished frame, from its depths (1e30: nothing there).

// Apply Ambient Occlusion: a pixel with nearer surfaces close around it on screen, not far in front,
// is darkened: creases, and what lies just behind an edge.
void Occlusion (uint16_t *dst, int pitch, int w, int h, const float *z, float range)
{
	static const int dx[8] = { 1, -1, 0, 0, 1, 1, -1, -1 }, dy[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
	const int r = std::max(2, h / 128);
	Workers::Get().Run((h - 1) / kBand + 1, [&](int band) {
		for (int y = band * kBand; y < std::min(h, (band + 1) * kBand); y++)
			for (int x = 0; x < w; x++)
			{
				const float zp = z[(size_t) y * w + x];
				if (zp >= 1e29f)
					continue;
				float occ = 0.0f;
				for (int s = 1; s <= 2; s++)
					for (int i = 0; i < 8; i++)
					{
						const int xx = std::max(0, std::min(w - 1, x + dx[i] * r * s));
						const int yy = std::max(0, std::min(h - 1, y + dy[i] * r * s));
						const float zs = z[(size_t) yy * w + xx];
						if (zs < zp - 0.25f && zp - zs < range)
							occ += s == 1 ? 1.0f : 0.5f;
					}
				if (occ > 0.0f)
					dst[y * pitch + x] = Light(dst[y * pitch + x], 32 - (int) (occ * 16.0f / 12.0f));
			}
	});
}

// Apply Haze: farther pixels faded toward the haze's colour.
void Haze (uint16_t *dst, int pitch, int w, int h, const float *z, float zNear, float zFar, uint16_t colour, int amount)
{
	const float span = std::max(1.0f, zFar - zNear);
	const float k = std::max(kHazeAmountMin, std::min(kHazeAmountMax, amount)) / 100.0f * 0.85f;
	Workers::Get().Run((h - 1) / kBand + 1, [&](int band) {
		for (int y = band * kBand; y < std::min(h, (band + 1) * kBand); y++)
			for (int x = 0; x < w; x++)
			{
				const float zp = z[(size_t) y * w + x];
				if (zp >= 1e29f)
					continue;
				const float f = std::max(0.0f, std::min(1.0f, (zp - zNear) / span)) * k;
				if (f > 0.01f)
					dst[y * pitch + x] = Mix(dst[y * pitch + x], colour, f);
			}
	});
}

// A box blur of a w x h picture (pitch w), radius r, across then down.
void BoxBlur (const uint16_t *src, uint16_t *out, int w, int h, int r)
{
	static std::vector<int> ch[3];
	for (auto &v : ch)
		v.resize((size_t) w * h);
	for (size_t i = 0; i < (size_t) w * h; i++)
	{
		int rr, gg, bb;
		DECOMPOSE_PIXEL(src[i], rr, gg, bb);
		ch[0][i] = rr;
		ch[1][i] = gg;
		ch[2][i] = bb;
	}
	Workers::Get().Run(3, [&](int i) {
		BoxPass(ch[i].data(), w, h, 1, w, r);
		BoxPass(ch[i].data(), h, w, w, 1, r);
	});
	for (size_t i = 0; i < (size_t) w * h; i++)
		out[i] = (uint16_t) BUILD_PIXEL(ch[0][i], ch[1][i], ch[2][i]);
}

// Apply Tilt-Shift: in focus at the depth most of the frame's middle is at, blurred more the
// farther a pixel is in front of or behind it: the look of a miniature.
void TiltShift (uint16_t *dst, int pitch, int w, int h, const float *z, int blur)
{
	std::vector<float> mid;
	for (int y = h / 3; y < 2 * h / 3; y += 4)
		for (int x = w / 3; x < 2 * w / 3; x += 4)
			if (z[(size_t) y * w + x] < 1e29f)
				mid.push_back(z[(size_t) y * w + x]);
	if (mid.empty())
		return;
	std::nth_element(mid.begin(), mid.begin() + mid.size() / 2, mid.end());
	const float focus = std::max(1.0f, mid[mid.size() / 2]);
	const int b = std::max(kBlurMin, std::min(kBlurMax, blur));
	static std::vector<uint16_t> sharp, b1, b2;
	sharp.resize((size_t) w * h);
	b1.resize(sharp.size());
	b2.resize(sharp.size());
	for (int y = 0; y < h; y++)
		std::copy(dst + y * pitch, dst + y * pitch + w, sharp.begin() + (size_t) y * w);
	const int r1 = std::max(1, b * h / 600), r2 = r1 * 2 + 1;
	BoxBlur(sharp.data(), b1.data(), w, h, r1);
	BoxBlur(sharp.data(), b2.data(), w, h, r2);
	const float k = b * 0.75f;
	Workers::Get().Run((h - 1) / kBand + 1, [&](int band) {
		for (int y = band * kBand; y < std::min(h, (band + 1) * kBand); y++)
			for (int x = 0; x < w; x++)
			{
				const size_t i = (size_t) y * w + x;
				const float coc = z[i] >= 1e29f ? 2.0f : std::min(2.0f, std::fabs(z[i] - focus) / focus * k);
				dst[y * pitch + x] = coc <= 1.0f ? Mix(sharp[i], b1[i], coc) : Mix(b1[i], b2[i], coc - 1.0f);
			}
	});
}

// ---- Diorama Mode: the stack in an open box on a stand.

struct PQuad
{
	float sx[8], sy[8];
	int np, y0, y1;
	Vec N;
	float NQ;
	uint16_t colour, id;
};

// A quad (eye space, the visible side the one its corners turn counterclockwise on) if it faces
// the eye, cut at the near plane.
void AddQuad (const Frame &F, const Vec q[4], float par, int h, uint16_t colour, uint16_t id, std::vector<PQuad> &out)
{
	const Vec N = Cross(q[1] - q[0], q[3] - q[0]);
	const float NQ = Dot(N, q[0]);
	if (NQ >= 0.0f)
		return;
	Vec c[8];
	int m = 0;
	for (int i = 0; i < 4; i++)
	{
		const Vec &a = q[i], &b = q[(i + 1) & 3];
		if (a.z > kNear)
			c[m++] = a;
		if ((a.z > kNear) != (b.z > kNear))
			c[m++] = a + (b - a) * ((kNear - a.z) / (b.z - a.z));
	}
	if (m < 3)
		return;
	PQuad Q;
	Q.np = m;
	float lo = 1e30f, hi = -1e30f;
	for (int i = 0; i < m; i++)
	{
		const float z = std::max(c[i].z, kNear);
		Q.sx[i] = F.cx + F.f * c[i].x / (z * par);
		Q.sy[i] = F.cy - F.f * c[i].y / z;
		lo = std::min(lo, Q.sy[i]);
		hi = std::max(hi, Q.sy[i]);
	}
	Q.y0 = std::max(0, (int) std::ceil(lo - 0.5f));
	Q.y1 = std::min(h - 1, (int) std::floor(hi - 0.5f));
	if (Q.y0 > Q.y1)
		return;
	Q.N = N;
	Q.NQ = NQ;
	Q.colour = colour;
	Q.id = id;
	out.push_back(Q);
}

void QuadRow (const Frame &F, const PQuad &Q, int y, int x0, int x1, uint16_t *row, float *zr, uint16_t *idr)
{
	const float e = -(y + 0.5f - F.cy) / F.f;
	const float dN = Q.N.x * F.a;
	float den = Q.N.x * F.b0 + Q.N.y * e + Q.N.z + dN * x0;
	for (int x = x0; x <= x1; x++, den += dN)
	{
		const float t = Q.NQ / den;
		if (t <= kNear || t >= zr[x])
			continue;
		row[x] = Q.colour;
		zr[x] = t;
		if (idr)
			idr[x] = Q.id;
	}
}

// The box round a stack W2 x H2 (half sizes) from zFront to zBack (world), lit from Lw.
void BuildDiorama (const Frame &F, const std::function<Vec(Vec)> &toEye, float W2, float H2, float zFront,
                   float zBack, float unit, uint16_t backdrop, const Vec &Lw, float par, int h, std::vector<PQuad> &out)
{
	const float m = 0.08f * unit, t = 0.05f * unit, s = 0.06f * unit, sH = 0.16f * unit;
	const float xa = -W2 - m, xb = W2 + m, ya = -H2 - m, yb = H2 + m, za = zFront - m, zb = zBack + m;
	const uint16_t inner = Mix(backdrop, (uint16_t) BUILD_PIXEL(26, 24, 20), 0.5f);
	const uint16_t floorC = Light(inner, 26), wood = (uint16_t) BUILD_PIXEL(18, 11, 6);
	const uint16_t stand = (uint16_t) BUILD_PIXEL(10, 6, 4), standTop = (uint16_t) BUILD_PIXEL(13, 8, 5);
	uint16_t id = 0x8000;
	// An axis-aligned rectangle facing `sign` along its axis (0 x, 1 y, 2 z) at `at`, spanning the
	// other two axes in x, y, z order.
	auto rect = [&](int axis, float at, float lo1, float hi1, float lo2, float hi2, int sign, uint16_t colour) {
		auto P = [&](float a, float b) -> Vec {
			return axis == 0 ? Vec{ at, a, b } : axis == 1 ? Vec{ a, at, b } : Vec{ a, b, at };
		};
		Vec q[4] = { P(lo1, lo2), P(hi1, lo2), P(hi1, hi2), P(lo1, hi2) };
		const Vec want = { axis == 0 ? (float) sign : 0.0f, axis == 1 ? (float) sign : 0.0f, axis == 2 ? (float) sign : 0.0f };
		if (Dot(Cross(q[1] - q[0], q[3] - q[0]), want) < 0.0f)
			std::swap(q[1], q[3]);
		const int k = 14 + (int) (18.0f * std::max(0.0f, Dot(want, Lw)));
		Vec e[4];
		for (int i = 0; i < 4; i++)
			e[i] = toEye(q[i]);
		AddQuad(F, e, par, h, Light(colour, k), id++, out);
	};
	rect(2, zb, xa, xb, ya, yb, -1, inner);                   // inside: back, floor, ceiling, sides
	rect(1, ya, xa, xb, za, zb, 1, floorC);
	rect(1, yb, xa, xb, za, zb, -1, inner);
	rect(0, xa, ya, yb, za, zb, 1, inner);
	rect(0, xb, ya, yb, za, zb, -1, inner);
	rect(2, zb + t, xa - t, xb + t, ya - t, yb + t, 1, wood);   // outside
	rect(0, xa - t, ya - t, yb + t, za, zb + t, -1, wood);
	rect(0, xb + t, ya - t, yb + t, za, zb + t, 1, wood);
	rect(1, yb + t, xa - t, xb + t, za, zb + t, 1, wood);
	rect(2, za, xa - t, xb + t, yb, yb + t, -1, wood);           // the opening's rim
	rect(2, za, xa - t, xb + t, ya - t, ya, -1, wood);
	rect(2, za, xa - t, xa, ya, yb, -1, wood);
	rect(2, za, xb, xb + t, ya, yb, -1, wood);
	const float sx0 = xa - t - s, sx1 = xb + t + s, sy0 = ya - t - sH, sy1 = ya - t, sz0 = za - s, sz1 = zb + t + s;
	rect(1, sy1, sx0, sx1, sz0, sz1, 1, standTop);              // the stand
	rect(2, sz0, sx0, sx1, sy0, sy1, -1, stand);
	rect(2, sz1, sx0, sx1, sy0, sy1, 1, stand);
	rect(0, sx0, sy0, sy1, sz0, sz1, -1, stand);
	rect(0, sx1, sy0, sy1, sz0, sz1, 1, stand);
	rect(1, sy0, sx0, sx1, sz0, sz1, -1, stand);
}

// ---- Mode 7 Floor: a ground seen in perspective found in the lines' Mode 7 matrices.

struct Floor
{
	int top, bottom;   // its lines
	int farRow;          // lines above this one are too far off: drawn standing at smax
	float yh, smax;    // its horizon; how far back it is laid at most
};

// How far back line v (texel rows) of a floor lies, as a share of its bottom line's distance.
inline float FloorScale (const Floor &f, float v)
{
	return (f.bottom + 1 - f.yh) / std::max(1e-3f, v - f.yh);
}

// The runs of Mode 7 lines whose map step shrinks down the screen as a ground's does: its inverse
// a straight line in the line, zero at the horizon above.
int FindFloors (const SLayerCapture &c, Floor *out, int max)
{
	const int H = std::min(c.Height, SNES_HEIGHT_EXTENDED + 1);
	std::vector<float> s(H, 0.0f);
	for (int y = 0; y < H; y++)
		if ((c.Mode[y] & 7) == 7)
		{
			const float a = c.M7A[y], cc = c.M7C[y];
			s[y] = std::sqrt(a * a + cc * cc) / 256.0f;
		}
	int count = 0;
	for (int y = 0; y < H && count < max; )
	{
		if (s[y] <= 0.0f)
		{
			y++;
			continue;
		}
		int e = y + 1;
		while (e < H && s[e] > 0.0f && s[e] <= s[e - 1] * 1.02f)
			e++;
		const int len = e - y;
		if (len >= 24 && s[y] >= s[e - 1] * 1.4f)
		{
			double sx = 0, sy = 0, sxx = 0, sxy = 0;
			for (int i = y; i < e; i++)
			{
				const double q = 1.0 / s[i];
				sx += i;
				sy += q;
				sxx += (double) i * i;
				sxy += i * q;
			}
			const double den = len * sxx - sx * sx;
			const double al = den != 0.0 ? (len * sxy - sx * sy) / den : 0.0, be = (sy - al * sx) / len;
			double worst = 0.0;
			for (int i = y; i < e; i++)
				worst = std::max(worst, std::fabs(al * i + be - 1.0 / s[i]));
			if (al > 0.0 && worst < 0.08 * (sy / len))
			{
				Floor f;
				f.top = y;
				f.bottom = e - 1;
				f.yh = (float) (-be / al);
				f.smax = 4.0f;
				if (f.yh < y)
				{
					f.farRow = y;
					while (f.farRow <= f.bottom && FloorScale(f, f.farRow + 0.5f) > f.smax)
						f.farRow++;
					if (f.farRow < f.bottom)
						out[count++] = f;
				}
			}
		}
		y = e;
	}
	return count;
}

// A floor in the turned view: its plane in eye space, the way back to the straight-on view where
// the Mode 7 plane's texels lie, and its rows.
struct Ground
{
	Vec N;
	float NQ;
	Vec C;          // the stack's centre in eye space
	float Dk, dist; // the Mode 7 plane's distance straight on; the stack's
	int vmin, vmax; // texel rows, inclusive
	Draw D;         // its texels and its outline on screen
};

void GroundRow (const Frame &F, const Ground &G, int y, int x0, int x1, uint16_t *row, float *zr, uint16_t *idr)
{
	const float e = -(y + 0.5f - F.cy) / F.f;
	for (int x = x0; x <= x1; x++)
	{
		const Vec d = { F.a * x + F.b0, e, 1.0f };
		const float den = Dot(G.N, d);
		if (den == 0.0f)
			continue;
		const float t = G.NQ / den;
		if (t <= kNear || t >= zr[x])
			continue;
		const Vec Q = d * t - G.C;
		const float wz = Dot(Q, F.ez) + G.dist;   // straight on
		if (wz <= 1.0f)
			continue;
		const float k = G.Dk / wz;
		const float tu = F.tw * 0.5f + F.Ku * Dot(Q, F.ex) * k, tv = F.th * 0.5f - F.Kv * Dot(Q, F.ey) * k;
		if (tu < 0.0f || tv < 0.0f)
			continue;
		const unsigned ix = (unsigned) tu, iy = (unsigned) tv;
		if (ix >= F.tw || (int) iy < G.vmin || (int) iy > G.vmax)
			continue;
		const uint32 off = iy * F.ppl + ix;
		if (G.D.dep[off] != G.D.pz)
			continue;
		uint16_t c = G.D.pix[off];
		if (G.D.dressed)
			c = Dress(G.D, off, c, tu, tv);
		Put(G.D, row, x, c, zr, t, idr);
	}
}

// A draw beyond a plane's own: a copy pushed back (a far wall, a standing sprite) or a ground.
struct Extra
{
	bool ground;
	Draw D;
	Ground G;
};

// ---- Each game's painted tiles (the Tile Painter), in <rom>.3dp in the Cheats folder.

std::mutex g_state;   // the painted tiles, the pointer, the tilt and the last frame for picking

struct Profile
{
	std::string rom, path;
	std::unordered_map<uint32_t, uint16_t> paints;   // tile key: height plus one, shape above
	uint32_t version = 0;
};

Profile g_profile;
uint32_t g_versions = 0;
uint32_t g_paintsVersion = ~0u;   // the profile g_paints was copied from

template <class T> void Clamp (T &v, T lo, T hi) { v = std::max(lo, std::min(hi, v)); }

void ClampAmounts (Options &o)
{
	for (int &d : o.layerDepth)
		Clamp(d, kLayerDepthMin, kLayerDepthMax);
	for (int &d : o.layerPosition)
		Clamp(d, kLayerPositionMin, kLayerPositionMax);
	Clamp(o.solidTiles, kSolidTilesMin, kSolidTilesMax);
	Clamp(o.roundness, kRoundnessMin, kRoundnessMax);
	Clamp(o.edgeRadius, kEdgeRadiusMin, kEdgeRadiusMax);
	Clamp(o.shape, 0, kShapeCount - 1);
	Clamp(o.lightDirection, kLightDirectionMin, kLightDirectionMax);
	Clamp(o.lightHeight, kLightHeightMin, kLightHeightMax);
	for (int &v : o.layerShadow)
		Clamp(v, kShadowStrengthMin, kShadowStrengthMax);
	Clamp(o.shadowTilt, kShadowTiltMin, kShadowTiltMax);
	Clamp(o.blur, kBlurMin, kBlurMax);
	Clamp(o.hazeAmount, kHazeAmountMin, kHazeAmountMax);
	Clamp(o.eyeDistance, kEyeDistanceMin, kEyeDistanceMax);
	Clamp(o.stereo, 0, kStereoCount - 1);
}

// The folder a file goes in, made if it isn't there yet. path: UTF-8.
void MakeFolderFor (const std::string &path)
{
	std::error_code ec;
#ifdef __cpp_char8_t
	std::filesystem::create_directories(std::filesystem::path(reinterpret_cast<const char8_t *>(path.c_str())).parent_path(), ec);
#else
	std::filesystem::create_directories(std::filesystem::u8path(path).parent_path(), ec);
#endif
}

// Older files also kept Per-Game Settings' amounts: those lines are passed over.
void LoadPaints (Profile &p)
{
	FILE *f = fopen(p.path.c_str(), "r");
	if (!f)
		return;
	char line[256];
	while (fgets(line, sizeof(line), f))
	{
		unsigned key;
		int a, b;
		if (sscanf(line, "paint %x %d %d", &key, &a, &b) == 3)
			p.paints[key] = (uint16_t) ((std::max(0, std::min(32, a)) + 1) | (std::max(0, std::min(5, b)) << 8));
	}
	fclose(f);
}

void SavePaints (const Profile &p)
{
	if (p.path.empty())
		return;
	if (p.paints.empty())
	{
		remove(p.path.c_str());
		return;
	}
	MakeFolderFor(p.path);
	FILE *f = fopen(p.path.c_str(), "w");
	if (!f)
		return;
	fprintf(f, "# SuperSnes9x 3D Display: this game's painted tiles\n");
	for (const auto &kv : p.paints)
		fprintf(f, "paint %08x %d %d\n", (unsigned) kv.first, (kv.second & 0xff) - 1, kv.second >> 8);
	fclose(f);
}

std::string RomId ()
{
	if (Memory.ROMFilename.empty())
		return std::string();
	char crc[16];
	snprintf(crc, sizeof(crc), "|%08x", (unsigned) Memory.ROMCRC32);
	return Memory.ROMFilename + crc;
}

// The running game's profile, loaded when the game changes. g_state held.
void EnsureProfile ()
{
	const std::string id = RomId();
	if (id == g_profile.rom)
		return;
	g_profile = Profile();
	g_profile.rom = id;
	g_profile.version = ++g_versions;
	if (id.empty())
		return;
	g_profile.path = S9xGetFilename(".3dp", CHEAT_DIR);
	LoadPaints(g_profile);
}

// The render thread's copy of the painted tiles.
void SyncRender ()
{
	std::lock_guard<std::mutex> lock(g_state);
	EnsureProfile();
	if (g_profile.version != g_paintsVersion)
	{
		g_paints = g_profile.paints;
		g_paintsVersion = g_profile.version;
	}
}

// ---- Picking: the plane and texel under a point of the last frame drawn.

struct PickFrame
{
	bool valid = false;
	Frame F;
	Plane planes[kMaxPlanes];
	float face[kMaxPlanes];   // each plane's top face along its normal, toward the eye
	int n = 0, w = 0, h = 0;
	float par = 1.0f;
	Options o;
	std::vector<uint16_t> ids;   // the surface at each pixel (Tile Painter on)
	bool slabIds = false;        // ids name slabs (else flat planes)
	std::vector<std::pair<int, float>> slabs;   // each slab's plane and face along its normal
};

PickFrame g_pick;   // g_state
float g_pointerX = 0.5f, g_pointerY = 0.5f;
bool g_pointerIn = false;
float g_tiltX = 0.0f, g_tiltY = 0.0f;
bool g_tiltHave = false;

struct Hit
{
	int layer;
	uint8 z;
	float u, v;
	Vec O;   // the face hit: its centre, eye space
};

bool PickAt (const PickFrame &P, float fx, float fy, Hit *hit)
{
	const SLayerCapture &c = LayerCapture;
	if (!P.valid || !c.Valid || (unsigned) c.Width != P.F.tw || (unsigned) c.Height != P.F.th)
		return false;
	const Frame &F = P.F;
	const Vec d = { F.a * (fx * P.w - 0.5f) + F.b0, -(fy * P.h - F.cy) / F.f, 1.0f };
	const float den = Dot(F.ez, d);
	if (std::fabs(den) < 1e-6f)
		return false;
	// The plane and face drawn at that pixel, and the texel there (on a wall, the nearest of the solid).
	const int px = (int) (fx * P.w), py = (int) (fy * P.h);
	if (!P.ids.empty() && px >= 0 && py >= 0 && px < P.w && py < P.h)
	{
		const uint16_t id = P.ids[(size_t) py * P.w + px];
		int k = -1;
		float off = 0.0f;
		if (id && id < 0x7000)
		{
			const int s = id / 2 - 1;
			if (P.slabIds && s < (int) P.slabs.size())
			{
				k = P.slabs[s].first;
				off = P.slabs[s].second;
			}
			else if (!P.slabIds && s < P.n)
				k = s;
		}
		if (k >= 0)
		{
			const Plane &pl = P.planes[k];
			const Vec O = pl.centre + F.ez * off;
			const float t = Dot(F.ez, O) / den;
			const Vec Q = d * t - O;
			const float u = F.tw * 0.5f + Dot(Q, F.ex) * F.Ku, v = F.th * 0.5f - Dot(Q, F.ey) * F.Kv;
			for (int r = 0; r <= 2; r++)
				for (int dy = -r; dy <= r; dy++)
					for (int dx = -r; dx <= r; dx++)
					{
						const int iu = (int) std::floor(u) + dx, iv = (int) std::floor(v) + dy;
						if ((std::abs(dx) != r && std::abs(dy) != r) || iu < 0 || iv < 0 || iu >= (int) F.tw || iv >= (int) F.th)
							continue;
						if (c.Depth[pl.layer][(uint32) iv * F.ppl + iu] == pl.z)
						{
							*hit = { pl.layer, pl.z, iu + 0.5f, iv + 0.5f, O };
							return true;
						}
					}
		}
	}
	for (int k = P.n - 1; k >= 0; k--)   // nearest first
	{
		const Plane &pl = P.planes[k];
		const Vec O = pl.centre + F.ez * P.face[k];
		const float t = Dot(F.ez, O) / den;
		if (t <= kNear)
			continue;
		const Vec Q = d * t - O;
		const float u = F.tw * 0.5f + Dot(Q, F.ex) * F.Ku, v = F.th * 0.5f - Dot(Q, F.ey) * F.Kv;
		if (u < 0.0f || v < 0.0f || u >= F.tw || v >= F.th)
			continue;
		if (c.Depth[pl.layer][(uint32) v * F.ppl + (uint32) u] != pl.z)
			continue;
		*hit = { pl.layer, pl.z, u, v, O };
		return true;
	}
	return false;
}

// What the Tile Painter changes at a hit: a BG tile's cell or a sprite's box (texels), the keys of
// its 8x8 tiles, and the height it starts from.
bool HitCell (const Options &o, const Hit &h, float rect[4], std::vector<uint32_t> *keys, int *start)
{
	const SLayerCapture &c = LayerCapture;
	const int wide = std::max(0, (c.Columns - SNES_WIDTH) / 2);
	const float across = (float) c.Width / c.Columns;
	const int col = (int) (h.u / across) - wide, line = (int) h.v;
	if (h.layer < S9X_LAYER_OBJ)
	{
		TileAt t;
		if (!BGTileAt(c, h.layer, col, line, &t))
			return false;
		rect[0] = (t.col0 + wide) * across;
		rect[1] = (float) t.line0;
		rect[2] = (t.col0 + t.sizeH + wide) * across;
		rect[3] = (float) (t.line0 + t.sizeV);
		if (keys)
			for (int j = 0; j < t.sizeV / 8; j++)
				for (int i = 0; i < t.sizeH / 8; i++)
				{
					TileAt s;
					if (BGTileAt(c, h.layer, t.col0 + i * 8 + 4, std::max(0, t.line0 + j * 8 + 4), &s))
						keys->push_back(TileHash(s.addr, s.bpp * 8));
				}
		*start = LayerDepth(o, h.layer);
		return true;
	}
	if (h.layer == S9X_LAYER_OBJ && h.z >= 36)
	{
		int sw, sh, top;
		const int i = SpriteAt((h.z - 36) / 4, col, line, &sw, &sh, &top);
		if (i < 0)
			return false;
		const SOBJ &s = PPU.OBJ[i];
		rect[0] = (s.HPos + wide) * across;
		rect[1] = (float) top;
		rect[2] = (s.HPos + sw + wide) * across;
		rect[3] = (float) (top + sh);
		if (keys)
			for (int row = 0; row < sh / 8; row++)
				for (int cl = 0; cl < sw / 8; cl++)
					keys->push_back(TileHash(SpriteTileAddr(s, cl, row), 32));
		*start = o.tiles ? std::min(32, (LayerDepth(o, h.layer) * sw + 8) / 16) : LayerDepth(o, h.layer);
		return true;
	}
	return false;
}

// ---- Motion: Turntable, Sway and the leans, eased in and out.

struct Motion
{
	bool started = false;
	std::chrono::steady_clock::time_point last;
	float turn = 0.0f, swayTime = 0.0f;
	float yaw[5] = {}, pitch[5] = {};   // turntable, sway, mouse, tilt, scroll
	uint32 serial = 0;
	bool seen = false;
	int hofs[4] = {}, vofs[4] = {};
	float velX = 0.0f, velY = 0.0f;
	float restX = 0.0f, restY = 0.0f;
	bool rest = false;
};

Motion g_motion;                        // the render thread's
std::atomic<bool> g_settling{ false };  // a lean still easing back

View Moved (const View &v, const Options &o)
{
	Motion &m = g_motion;
	const auto now = std::chrono::steady_clock::now();
	float dt = m.started ? std::chrono::duration<float>(now - m.last).count() : 0.0f;
	m.started = true;
	m.last = now;
	dt = std::min(std::max(dt, 0.0f), 0.1f);
	float px, py, tx, ty;
	bool in, have;
	{
		std::lock_guard<std::mutex> lock(g_state);
		px = g_pointerX;
		py = g_pointerY;
		in = g_pointerIn;
		tx = g_tiltX;
		ty = g_tiltY;
		have = g_tiltHave;
	}
	float wantYaw[5] = {}, wantPitch[5] = {};

	if (o.turntable)
		m.turn += 0.45f * dt;
	else
		m.turn = std::remainder(m.turn, 2.0f * kPi) * std::exp(-dt * 3.0f);
	if (o.sway)
	{
		m.swayTime += dt;
		wantYaw[1] = 0.09f * std::sin(2.0f * kPi * m.swayTime / 4.5f);
		wantPitch[1] = 0.045f * std::sin(2.0f * kPi * m.swayTime / 6.1f + 1.0f);
	}
	if (o.leanMouse && in)
	{
		wantYaw[2] = -(px - 0.5f) * 0.5f;
		wantPitch[2] = -(py - 0.5f) * 0.35f;
	}
	if (o.leanTilt && have)
	{
		if (!m.rest)
		{
			m.restX = tx;
			m.restY = ty;
			m.rest = true;
		}
		const float k = 1.0f - std::exp(-dt / 3.0f);   // the rest follows: held still, it recentres
		m.restX += (tx - m.restX) * k;
		m.restY += (ty - m.restY) * k;
		wantYaw[3] = std::max(-0.5f, std::min(0.5f, (tx - m.restX) * 1.2f));
		wantPitch[3] = std::max(-0.4f, std::min(0.4f, (ty - m.restY) * 1.2f));
	}
	else
		m.rest = false;
	const SLayerCapture &c = LayerCapture;
	if (o.leanScroll && c.Serial != m.serial)
	{
		// The scroll that moved most this frame, within a run's: the playfield's.
		const int line = std::min(c.Height / 2, SNES_HEIGHT_EXTENDED);
		float bx = 0.0f, by = 0.0f;
		for (int bg = 0; bg < 4; bg++)
		{
			const int hh = c.HOfs[bg][line], vv = c.VOfs[bg][line];
			if ((c.Shown & (1 << bg)) && m.seen)
			{
				const int dx = ((hh - m.hofs[bg] + 512) & 1023) - 512, dy = ((vv - m.vofs[bg] + 512) & 1023) - 512;
				if (std::abs(dx) <= 24 && std::abs(dy) <= 24 && std::abs(dx) + std::abs(dy) > std::fabs(bx) + std::fabs(by))
				{
					bx = (float) dx;
					by = (float) dy;
				}
			}
			m.hofs[bg] = hh;
			m.vofs[bg] = vv;
		}
		m.seen = true;
		m.velX += (bx - m.velX) * 0.25f;
		m.velY += (by - m.velY) * 0.25f;
		m.serial = c.Serial;
	}
	if (!o.leanScroll)
	{
		m.velX = m.velY = 0.0f;
		m.seen = false;
	}
	wantYaw[4] = std::max(-0.3f, std::min(0.3f, m.velX * 0.03f));
	wantPitch[4] = std::max(-0.2f, std::min(0.2f, -m.velY * 0.03f));

	const float ease = 1.0f - std::exp(-dt / 0.2f);
	bool moving = std::fabs(m.turn) > 0.002f;
	View r = v;
	r.yaw += m.turn;
	for (int i = 1; i < 5; i++)
	{
		m.yaw[i] += (wantYaw[i] - m.yaw[i]) * ease;
		m.pitch[i] += (wantPitch[i] - m.pitch[i]) * ease;
		r.yaw += m.yaw[i];
		r.pitch += m.pitch[i];
		moving = moving || std::fabs(m.yaw[i]) > 0.002f || std::fabs(m.pitch[i]) > 0.002f;
	}
	r.pitch = std::max(-1.5f, std::min(1.5f, r.pitch));
	g_settling = moving;
	return r;
}

// ---- The stack's layout, eased: planes coming and going move the others smoothly, not at once.

struct Layout
{
	bool valid = false;
	int n = 0;
	uint16_t keys[kMaxPlanes];   // layer and depth
	float at[kMaxPlanes];        // place along the stack, lines at spread 1: the back plane farthest
	float reach = 0.0f;          // the front plane's place, the camera kept that far off it
};

Layout g_layout;      // the render thread's
bool g_layoutMoving = false;

// at (each plane's place) and reach eased from the last frame's by `ease` (0: kept, 1: there at
// once). A plane not in the last frame starts as far from its place as the camera is from its
// own, so it shows at once where it will stay while both ease there.
void Settle (const Plane *planes, int n, float *at, float &reach, float ease)
{
	Layout next;
	bool moving = false;
	auto step = [&](float was, float want) {
		const float now = was + (want - was) * ease;
		if (std::fabs(want - now) < 0.05f)
			return want;
		moving = true;
		return now;
	};
	const float wantReach = reach;
	if (g_layout.valid)
		reach = step(g_layout.reach, reach);
	for (int k = 0; k < n; k++)
	{
		next.keys[k] = (uint16_t) (planes[k].layer << 8 | planes[k].z);
		bool found = false;
		if (g_layout.valid)
			for (int i = 0; i < g_layout.n && !found; i++)
				if (g_layout.keys[i] == next.keys[k])
				{
					at[k] = step(g_layout.at[i], at[k]);
					found = true;
				}
		if (!found && reach != wantReach)
		{
			at[k] += wantReach - reach;
			moving = true;
		}
		next.at[k] = at[k];
	}
	next.n = n;
	next.reach = reach;
	next.valid = true;
	g_layout = next;
	g_layoutMoving = moving;
}

// ---- One eye's picture.

// eye: -1 the left, 1 the right, 0 both (mono). pickable: the frame the pointer and the Tile
// Painter work on. settle: how far the layout eases toward this frame's (Settle).
bool RenderEye (const View &v, uint16_t *dst, int pitch, int w, int h, float par, float aspect, const Options &o,
                int eye, bool pickable, float settle)
{
	const SLayerCapture &c = LayerCapture;
	const uint16_t back = BUILD_PIXEL(0, 0, 0);   // the emulator's own black around the picture
	for (int y = 0; y < h; y++)
		std::fill_n(dst + y * pitch, w, back);
	// AntiAliasing and the Tile Painter: the surface each pixel came from, 0 the background.
	static std::vector<uint16_t> ids;
	const bool wantIds = o.antialias || (pickable && o.painter);
	if (wantIds)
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
	uint8_t blendOf[S9X_LAYER_COUNT] = {};
	if (o.gameLights)
		for (int l = 0; l < S9X_LAYER_COUNT; l++)
			blendOf[l] = LayerBlend(c, l);
	for (int k = 0; k < n; k++)   // a layer with more than one priority is named for each
	{
		const int l = planes[k].layer, z = planes[k].z;
		planes[k].blend = blendOf[l];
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
	const float gap1 = n > 1 ? std::min(kGap, kStack / (n - 1)) : kGap;   // at spread 1
	const float gap = gap1 * v.spread;
	// Apply Depth: each layer as thick as set, though never into the next plane. With every layer
	// thinner than half a line, all is flat. A see-through layer is always flat.
	const float cap = n > 1 ? 0.9f * gap : 1e30f;
	auto layerThick = [&](int layer) { return o.depth ? std::min((float) LayerDepth(o, layer), cap) : 0.0f; };
	auto planeThick = [&](int k) { return planes[k].blend ? 0.0f : layerThick(planes[k].layer); };
	float thickest = 0.0f;
	for (int k = 0; k < n; k++)
		thickest = std::max(thickest, planeThick(k));
	const bool solid = thickest >= 0.5f;

	// Mode 7 Floor: grounds in the Mode 7 lines, laid flat under a BG1 plane.
	Floor floors[4];
	int nf = 0;
	if (o.mode7Floor)
		for (int k = 0; k < n && !nf; k++)
			if (planes[k].layer == S9X_LAYER_BG1)
				nf = FindFloors(c, floors, 4);
	const bool groundShadows = o.shadows && o.shadowTilt > 0;
	const bool zbuffered = solid || o.diorama || o.tiltShift || o.haze || o.occlusion || nf > 0 || groundShadows;

	Frame F;
	F.f = kLens * h;   // eye: output lines per unit at distance 1
	// Each plane's place, the back farthest, each layer moved nearer or farther as set (Position);
	// eased, with the camera's distance, as planes come and go. Lines at spread 1.
	float at[kMaxPlanes];
	for (int k = 0; k < n; k++)
		at[k] = ((n - 1) * 0.5f - k) * gap1 - LayerPosition(o, planes[k].layer);
	float reach = (n - 1) * 0.5f * gap1;
	Settle(planes, n, at, reach, settle);
	// The stack's centre, so far back that its front face fills the frame as the flat picture does.
	const float front = solid ? planeThick(n - 1) : 0.0f;   // the hardware's front plane
	float dist = kLens * planeH * fit / v.zoom + reach * v.spread + front * 0.5f;
	if (o.diorama)   // room for the box round it
		dist *= 1.3f;
	// Stereo: each eye half the eyes' distance aside, the stack's centre where they agree.
	const float eyeX = eye * dist * std::max(kEyeDistanceMin, std::min(kEyeDistanceMax, o.eyeDistance)) / 400.0f;
	F.cx = w * 0.5f + v.panX * w + eyeX * F.f / (dist * par);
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
	const Vec C = { -eyeX, 0.0f, dist };   // the stack's centre, eye space
	const std::function<Vec(Vec)> toEye = [&](Vec p) { return turn(p) + C; };

	for (int k = 0; k < n; k++)
	{
		const float z = at[k] * v.spread;
		planes[k].wz = z;
		planes[k].centre = toEye({ 0, 0, z });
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

	// The light: from lightDirection (clockwise from above) and lightHeight up off the layers.
	const float theta = std::max(kLightDirectionMin, std::min(kLightDirectionMax, o.lightDirection)) * kPi / 180.0f;
	const float phi = std::max(kLightHeightMin, std::min(kLightHeightMax, o.lightHeight)) * kPi / 180.0f;
	const float ldx = std::sin(theta), ldy = std::cos(theta);
	F.lu = ldx;
	F.lv = -ldy;
	F.litAll = o.shadows;
	g_lightU = ldx * std::cos(phi);
	g_lightV = -ldy * std::cos(phi);
	g_lightZ = std::sin(phi);
	const Vec Lw = { ldx * std::cos(phi), ldy * std::cos(phi), -std::sin(phi) };   // toward the light, world

	// Mode 7 Floor: the Mode 7 plane's ground rows and the sprites standing on them.
	static std::vector<uint8_t> skipRows, skipMask[kMaxPlanes];
	static std::vector<Extra> extras[kMaxPlanes];
	for (int k = 0; k < n; k++)
		extras[k].clear();
	int m7 = -1;   // the BG1 plane with most of the ground's pixels (Mode 1 lines give BG1 others)
	if (nf)
	{
		long best = 0;
		for (int k = 0; k < n; k++)
		{
			if (planes[k].layer != S9X_LAYER_BG1)
				continue;
			long count = 0;
			for (int i = 0; i < nf; i++)
				for (int y = floors[i].top; y <= floors[i].bottom; y++)
					for (int x = 0; x < c.Width; x += 4)
						count += c.Depth[S9X_LAYER_BG1][y * c.PPL + x] == planes[k].z;
			if (count > best)
			{
				best = count;
				m7 = k;
			}
		}
	}
	auto region = [&](Draw &d, const Vec q[4]) {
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
	if (m7 >= 0)
	{
		const float Dk = dist + planes[m7].wz;
		// Straight on, texel (u, v) of the Mode 7 plane pushed back s along the eye's ray: world.
		auto pushed = [&](float u, float v, float s) {
			return Vec{ (u - F.tw * 0.5f) / F.Ku * s, -(v - F.th * 0.5f) / F.Kv * s, Dk * s - dist };
		};
		auto pushedDraw = [&](Draw &d, float s) {
			const Vec O = toEye(Vec{ 0.0f, 0.0f, Dk * s - dist });
			d.nO = Dot(F.ez, O);
			d.Ku = F.Ku / s;
			d.Kv = F.Kv / s;
			d.ku = F.tw * 0.5f - Dot(O, F.ex) * d.Ku;
			d.kv = F.th * 0.5f + Dot(O, F.ey) * d.Kv;
		};
		const int l7 = planes[m7].layer;
		skipRows.assign(c.Height, 0);
		for (int i = 0; i < nf; i++)
		{
			const Floor &f = floors[i];
			for (int y = f.top; y <= f.bottom; y++)
				skipRows[y] = 1;
			Draw base;
			base.pix = c.Pixels[l7] + c.Field;
			base.dep = c.Depth[l7];
			base.pz = planes[m7].z;
			base.id = (uint16_t) (0x7000 + i * 2);
			if (f.farRow > f.top)   // the far rows standing at the back
			{
				Extra x;
				x.ground = false;
				x.D = base;
				pushedDraw(x.D, f.smax);
				x.D.vmin = f.top;
				x.D.vmax = f.farRow;
				const Vec q[4] = { toEye(pushed(0, (float) f.top, f.smax)), toEye(pushed((float) F.tw, (float) f.top, f.smax)),
				                   toEye(pushed((float) F.tw, (float) f.farRow, f.smax)), toEye(pushed(0, (float) f.farRow, f.smax)) };
				region(x.D, q);
				extras[m7].push_back(x);
			}
			Extra g;
			g.ground = true;
			g.D = base;
			g.D.id = (uint16_t) (base.id + 1);
			const float vb = (float) (f.bottom + 1), vf = f.farRow + 0.5f;
			const Vec A = pushed(0, vb, 1.0f), B = pushed((float) F.tw, vb, 1.0f);
			const Vec Cc = pushed(F.tw * 0.5f, vf, FloorScale(f, vf));
			Vec Nw = Normalize(Cross(B - A, Cc - A));
			if (Dot(Nw, Vec{ 0.0f, 0.0f, -dist } - A) < 0.0f)   // the side the straight-on eye is on
				Nw = Nw * -1.0f;
			g.G.N = F.ex * Nw.x + F.ey * Nw.y + F.ez * Nw.z;
			g.G.NQ = Dot(g.G.N, toEye(A));
			g.G.C = C;
			g.G.Dk = Dk;
			g.G.dist = dist;
			g.G.vmin = f.farRow;
			g.G.vmax = f.bottom;
			const float sf = FloorScale(f, (float) f.farRow);
			const Vec q[4] = { toEye(pushed(0, (float) f.farRow, sf)), toEye(pushed((float) F.tw, (float) f.farRow, sf)),
			                   toEye(B), toEye(A) };
			region(g.D, q);
			g.G.D = g.D;
			extras[m7].push_back(g);
		}
		// Each sprite whose feet are on a ground stands there, as tall as the ground is near.
		const int wide = std::max(0, (c.Columns - SNES_WIDTH) / 2);
		const float across = (float) c.Width / c.Columns;
		const uint8_t *sz = kSpriteSizes[PPU.OBJSizeSelect & 7];
		for (int k = 0; k < n; k++)
		{
			if (planes[k].layer != S9X_LAYER_OBJ || planes[k].z < 36 || planes[k].blend)
				continue;
			skipMask[k].assign((size_t) c.PPL * c.Height, 0);
			const int pri = (planes[k].z - 36) / 4;
			for (int i = 0; i < 128; i++)
			{
				const SOBJ &s = PPU.OBJ[(PPU.FirstSprite + i) & 127];
				if (s.Priority != pri)
					continue;
				const int sw = s.Size ? sz[2] : sz[0], sh = s.Size ? sz[3] : sz[1];
				int topLine = s.VPos;
				if (topLine + sh > 256 && topLine >= c.Height)
					topLine -= 256;
				const int feet = topLine + sh - 1;
				const Floor *on = nullptr;
				for (int j = 0; j < nf; j++)
					if (feet >= floors[j].top && feet <= floors[j].bottom)
						on = &floors[j];
				if (!on)
					continue;
				const float s0 = std::min(on->smax, FloorScale(*on, (float) (feet + 1)));
				const int u0 = std::max(0, (int) ((s.HPos + wide) * across)), u1 = std::min(c.Width, (int) ((s.HPos + wide + sw) * across));
				const int v0 = std::max(0, topLine), v1 = std::min(c.Height, topLine + sh);
				if (u0 >= u1 || v0 >= v1)
					continue;
				Extra x;
				x.ground = false;
				x.D.pix = c.Pixels[S9X_LAYER_OBJ] + c.Field;
				x.D.dep = c.Depth[S9X_LAYER_OBJ];
				x.D.pz = planes[k].z;
				x.D.id = (uint16_t) (0x7100 + i);
				pushedDraw(x.D, s0);
				x.D.umin = u0;
				x.D.umax = u1;
				x.D.vmin = v0;
				x.D.vmax = v1;
				const Vec q[4] = { toEye(pushed((float) u0, (float) v0, s0)), toEye(pushed((float) u1, (float) v0, s0)),
				                   toEye(pushed((float) u1, (float) v1, s0)), toEye(pushed((float) u0, (float) v1, s0)) };
				region(x.D, q);
				extras[k].push_back(x);
				for (int y = v0; y < v1; y++)
					for (int xx = u0; xx < u1; xx++)
						if (c.Depth[S9X_LAYER_OBJ][y * c.PPL + xx] == planes[k].z)
							skipMask[k][(size_t) y * c.PPL + xx] = 1;
			}
		}
	}

	// Depth and Smoothing: each plane's texels at their heights, a slab for each height. Flat,
	// a plane is one slab with no thickness.
	const bool slabs = zbuffered || o.smooth;
	const bool clay = o.depth && o.shape == kShapeClay;
	static std::vector<uint8_t> lev[kMaxPlanes], shade[kMaxPlanes];
	static float heights[kMaxPlanes][kMaxLevels];
	static int levelCount[kMaxPlanes];
	static int boxes[kMaxPlanes][kMaxLevels + 1][4];
	// Round Sharp Edges: how far in (texels) each edge rounds, and each texel's runs to its edge.
	const float rimInset = o.roundEdges && solid ? (float) std::max(kEdgeRadiusMin, std::min(kEdgeRadiusMax, o.edgeRadius)) : 0.0f;
	static std::vector<uint8_t> runs[kMaxPlanes];
	if (slabs)
		Workers::Get().Run(n, [&](int k) {
			lev[k].resize((size_t) c.PPL * c.Height);
			if (clay)
				shade[k].resize((size_t) c.PPL * c.Height);
			const float kcap = solid && !planes[k].blend ? cap : 0.0f;
			const int count = PlaneHeights(c, planes[k].layer, planes[k].z, o, kcap, lev[k].data(), heights[k],
			                               clay ? shade[k].data() : nullptr);
			if (m7 >= 0 && (k == m7 || planes[k].layer == S9X_LAYER_BACKDROP))   // Mode 7 Floor: the ground's rows
				for (int y = 0; y < c.Height; y++)
					if (skipRows[y])
						std::fill_n(lev[k].begin() + (size_t) y * c.PPL, c.Width, 0);
			if (m7 >= 0 && planes[k].layer == S9X_LAYER_OBJ && !extras[k].empty())   // the sprites standing
				for (size_t i = 0; i < lev[k].size(); i++)
					if (skipMask[k][i])
						lev[k][i] = 0;
			if (rimInset > 0.0f)
			{
				runs[k].resize((size_t) 4 * c.PPL * c.Height);
				RimReach(lev[k].data(), c.Width, c.Height, c.PPL, runs[k].data());
			}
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
			float below = 0.0f;   // Round Sharp Edges: the drop of the height below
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
				if (rimInset > 0.0f && s.s0 != s.s1)
				{
					s.drop = std::min(rimInset / F.Kv, std::fabs(s.s1 - s.s0));
					if (i > 1)   // down past the rounding below, so no notch shows under it
						s.s0 -= side * below;
					below = s.drop;
				}
				std::copy(boxes[k][i], boxes[k][i] + 4, s.box);
				slab.push_back(s);
			}
		}
	const int ns = (int) slab.size();

	// A depth buffer for the frame, and with depth each slab's walls, found in strips on the workers.
	static std::vector<float> zbuf;
	static std::vector<std::vector<PWall>> walls;
	walls.resize((size_t) std::max(ns, 1) * kChunks);
	for (auto &list : walls)
		list.clear();
	if (zbuffered)
	{
		zbuf.resize((size_t) w * h);
		Workers::Get().Run((h - 1) / kBand + 1, [&](int band) {
			const int ya = band * kBand, yb = std::min(h, ya + kBand);
			std::fill(zbuf.begin() + (size_t) ya * w, zbuf.begin() + (size_t) yb * w, 1e30f);
		});
		if (solid && !o.smooth)
			Workers::Get().Run(ns * kChunks, [&](int task) {
				const Slab &s = slab[task / kChunks];
				if (s.s0 == s.s1)   // a flat layer: no walls
					return;
				const RimSpec rim = { s.face, s.drop, rimInset, 0.0f };
				BuildWalls(F, planes[s.k].centre, lev[s.k].data(), s.level, s.s0, s.s1, par, w, h, task % kChunks,
				           s.drop > 0.0f ? &rim : nullptr, walls[task]);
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
			const RimSpec rim = { s.face, s.drop, rimInset, kStraighten + 0.15f };   // the rounded outline strays from the texels'
			SmoothLoops(F, planes[s.k].centre, sloops[task / kChunks], task % kChunks, s.face, solid && s.s0 != s.s1, s.s0, s.s1,
			            corner, par, h, s.drop > 0.0f ? &rim : nullptr, s.level, sedges[task], &whole, walls[task]);
			sfaceWhole[task] = whole;
		});
	}
	for (size_t t = 0; t < walls.size(); t++)   // a slab's walls are one surface, its face another
		for (PWall &W : walls[t])
			W.id = (uint16_t) (2 * (t / kChunks + 1) + 1);

	// Shadows and Clay: each plane's brightness texel by texel. Game Lights: the glow on them.
	static std::vector<uint8_t> mul[kMaxPlanes];
	bool hasMul[kMaxPlanes] = {};
	const bool wallShadows = o.shadows && o.shadowTilt <= 0;
	if (wallShadows || clay)
		Workers::Get().Run(n, [&](int k) {
			mul[k].resize((size_t) c.PPL * c.Height);
			const float tanPhi = std::max(0.1f, std::tan(phi));
			const bool shadowed = wallShadows && ShadowMask(c, planes, n, k, -ldx / tanPhi * F.Ku, ldy / tanPhi * F.Kv, o,
			                                                mul[k].data());
			if (clay && slabs)
			{
				if (shadowed)
					for (size_t i = 0; i < mul[k].size(); i++)
						mul[k][i] = (uint8_t) (mul[k][i] * shade[k][i] / 32);
				else
					mul[k] = shade[k];
				hasMul[k] = true;
			}
			else
				hasMul[k] = shadowed;
		});
	static std::vector<uint16_t> glow;
	const bool glowing = o.gameLights && GlowMap(c, planes, n, glow);
	float hottest = 1e30f;   // the nearest glowing layer
	if (glowing)
		for (int k = 0; k < n; k++)
			if (planes[k].blend == kBlendAdd || planes[k].blend == kBlendHalfAdd)
				hottest = std::min(hottest, planes[k].wz);
	const bool voxel = o.depth && o.shape == kShapeVoxels;

	// Diorama: the box, drawn first; the planes inside come after, nearer.
	std::vector<PQuad> box;
	const uint16_t backdrop = (o.diorama || o.haze) ? BackdropColour(c) : 0;
	if (o.diorama)
	{
		float zFront = 0.0f, zBack = 0.0f;   // the box round the planes as they are placed
		for (int k = 0; k < n; k++)
		{
			zFront = std::min(zFront, planes[k].wz);
			zBack = std::max(zBack, planes[k].wz);
		}
		BuildDiorama(F, toEye, planeW * 0.5f, planeH * 0.5f, zFront - thickest, zBack + thickest + 1.0f, planeH, backdrop,
		             Lw, par, h, box);
		Workers::Get().Run((h - 1) / kBand + 1, [&](int band) {
			const int ya = band * kBand, yb = std::min(h - 1, ya + kBand - 1);
			for (const PQuad &Q : box)
				for (int y = std::max(ya, Q.y0); y <= std::min(yb, Q.y1); y++)
				{
					int x0, x1;
					if (PolySpan(Q.sx, Q.sy, Q.np, y, w, &x0, &x1))
						QuadRow(F, Q, y, x0, x1, dst + y * pitch, zbuf.data() + (size_t) y * w,
						        wantIds ? ids.data() + (size_t) y * w : nullptr);
				}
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
		D.Ku = F.Ku;
		D.Kv = F.Kv;
		D.ku = c.Width * 0.5f - Dot(O, F.ex) * F.Ku;
		D.kv = c.Height * 0.5f + Dot(O, F.ey) * F.Kv;
		D.lev = slabs ? lev[k].data() : nullptr;
		D.reach = slabs && rimInset > 0.0f ? runs[k].data() : nullptr;
		D.level = 0;
		D.id = (uint16_t) (2 * (k + 1));
		D.blend = planes[k].blend;
		D.mul = hasMul[k] ? mul[k].data() : nullptr;
		if (glowing && !(planes[k].blend == kBlendAdd || planes[k].blend == kBlendHalfAdd))
		{
			D.glow = glow.data();
			D.glowK = planes[k].wz > hottest ? 24 : 10;
		}
		D.voxel = voxel && !planes[k].blend;
		D.dressed = D.mul || D.glow || D.voxel;
		if (k == m7 || (m7 >= 0 && l == S9X_LAYER_BACKDROP))
			D.skipRow = skipRows.data();
		if (m7 >= 0 && !extras[k].empty() && l == S9X_LAYER_OBJ)
			D.skip = skipMask[k].data();
		for (Extra &x : extras[k])
		{
			Draw &d = x.ground ? x.G.D : x.D;
			d.mul = D.mul;
			d.glow = D.glow;
			d.glowK = D.glowK;
			d.voxel = D.voxel;
			d.dressed = D.dressed;
			if (x.ground)
				x.D = x.G.D;
		}

		// Its box on screen, for the outline: top-left, top-right, bottom-right, bottom-left of
		// each face of the layer's own thickness.
		const Vec ht = F.ez * (planeThick(k) * 0.5f);
		const int faces = planeThick(k) >= 0.5f ? 2 : 1;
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
		auto rowsOfDraw = [&](const Draw &d) {
			if (!d.whole)
				rowsOf(0.0f, (float) h);
			else
				rowsOf(std::min(std::min(d.py[0], d.py[1]), std::min(d.py[2], d.py[3])),
				       std::max(std::max(d.py[0], d.py[1]), std::max(d.py[2], d.py[3])));
		};
		auto quad = [&](Draw &d, float u0, float v0, float u1, float v1, float s) {
			const Vec q[4] = { TexelPoint(F, O, u0, v0, s), TexelPoint(F, O, u1, v0, s), TexelPoint(F, O, u1, v1, s),
			                   TexelPoint(F, O, u0, v1, s) };
			region(d, q);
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
				if (slab[i].drop > 0.0f)   // the face stops where its rounded edge takes over
					f.D.rimClip = o.smooth ? std::max(0.0f, rimInset - kStraighten) : rimInset;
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
			rowsOfDraw(f.D);
		for (const Extra &x : extras[k])
			rowsOfDraw(x.D);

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
						float *zr = zbuffered ? zbuf.data() + (size_t) y * w : nullptr;
						uint16_t *idr = wantIds ? ids.data() + (size_t) y * w : nullptr;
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
							if (zbuffered)
								FaceRow(F, f.D, y, x0, x1, row, zr, idr);
							else
								FlatRow(F, f.D, y, x0, x1, row, nullptr, idr);
						}
					}
				}
				if (solid)
					for (int y = ya; y <= yb; y++)
					{
						uint16_t *row = dst + y * pitch;
						float *zr = zbuf.data() + (size_t) y * w;
						uint16_t *idr = wantIds ? ids.data() + (size_t) y * w : nullptr;
						int x0, x1;
						for (const PWall *W : mine)
							if (y >= W->y0 && y <= W->y1 && PolySpan(W->sx, W->sy, W->np, y, w, &x0, &x1))
								WallRow(F, D, *W, y, x0, x1, row, zr, idr);
					}
				for (const Extra &x : extras[k])
					for (int y = ya; y <= yb; y++)
					{
						int x0, x1;
						if (!Span(x.D, y, w, &x0, &x1))
							continue;
						uint16_t *row = dst + y * pitch;
						float *zr = zbuf.data() + (size_t) y * w;
						uint16_t *idr = wantIds ? ids.data() + (size_t) y * w : nullptr;
						if (x.ground)
							GroundRow(F, x.G, y, x0, x1, row, zr, idr);
						else
							FlatRow(F, x.D, y, x0, x1, row, zr, idr);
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

	// The finished frame's effects, by its depths. Shadow tilt: each casting plane's shadow laid
	// on its leaned surface, then softened and darkened in.
	if (groundShadows)
	{
		static std::vector<uint8_t> cover[kMaxPlanes], shade3;
		GroundCaster casters[kMaxPlanes];
		int nc = 0;
		for (int k = 0; k < n; k++)
		{
			const int s = std::max(kShadowStrengthMin, std::min(kShadowStrengthMax, o.layerShadow[planes[k].layer]));
			if (s && !planes[k].blend && planes[k].layer != S9X_LAYER_BACKDROP)
				casters[nc++] = { planes[k].layer, planes[k].z, planes[k].wz, s };
		}
		const float tilt = std::max(kShadowTiltMin, std::min(kShadowTiltMax, o.shadowTilt)) * kPi / 180.0f;
		Workers::Get().Run(nc, [&](int i) {
			cover[i].assign((size_t) w * h, 0);
			GroundShadow(c, F, toEye, casters[i], gap, Lw, tilt, par, w, h, zbuf.data(), cover[i].data());
		});
		if (nc)
		{
			shade3.assign((size_t) w * h, 0);
			for (int i = 0; i < nc; i++)
				for (size_t p = 0; p < shade3.size(); p++)
					shade3[p] = std::max(shade3[p], cover[i][p]);
			Workers::Get().Run((h - 1) / kBand + 1, [&](int band) {
				for (int y = band * kBand; y < std::min(h, (band + 1) * kBand); y++)
					for (int x = 0; x < w; x++)
					{
						int sum = 0;
						for (int yy = std::max(0, y - 1); yy <= std::min(h - 1, y + 1); yy++)
							for (int xx = std::max(0, x - 1); xx <= std::min(w - 1, x + 1); xx++)
								sum += shade3[(size_t) yy * w + xx];
						if (sum)
							dst[y * pitch + x] = Light(dst[y * pitch + x], 32 - sum * 22 / 900);
					}
			});
		}
	}
	if (zbuffered && o.occlusion)
		Occlusion(dst, pitch, w, h, zbuf.data(), 1.2f * gap);
	if (zbuffered && o.haze)
	{
		float zNear = 1e30f, zFar = -1e30f;
		for (int k = 0; k < n; k++)
		{
			zNear = std::min(zNear, planes[k].depth);
			zFar = std::max(zFar, planes[k].depth);
		}
		Haze(dst, pitch, w, h, zbuf.data(), zNear - gap * 0.5f, zFar + gap * (o.diorama ? 1.5f : 0.5f),
		     Mix(backdrop, (uint16_t) BUILD_PIXEL(28, 29, 31), 0.4f), o.hazeAmount);
	}
	if (o.antialias)
		AntiAlias(dst, pitch, w, h, ids.data());
	if (zbuffered && o.tiltShift)
		TiltShift(dst, pitch, w, h, zbuf.data(), o.blur);

	// The frame the pointer and the Tile Painter work on, and the painter's highlight.
	if (pickable)
	{
		PickFrame pf;
		pf.valid = true;
		pf.F = F;
		std::copy(planes, planes + n, pf.planes);
		for (int k = 0; k < n; k++)
		{
			const float side = Dot(F.ez, planes[k].centre) > 0.0f ? -1.0f : 1.0f;
			pf.face[k] = solid && slabs && levelCount[k] > 0 ? side * heights[k][levelCount[k] - 1] * 0.5f : 0.0f;
		}
		pf.n = n;
		pf.w = w;
		pf.h = h;
		pf.par = par;
		pf.o = o;
		if (o.painter)
		{
			pf.ids = ids;
			pf.slabIds = slabs;
			for (const Slab &sl : slab)
				pf.slabs.push_back({ sl.k, sl.face });
		}
		float fx, fy;
		bool in;
		{
			std::lock_guard<std::mutex> lock(g_state);
			g_pick = pf;
			fx = g_pointerX;
			fy = g_pointerY;
			in = g_pointerIn;
		}
		Hit hit;
		float r[4];
		int start;
		if (o.painter && in && PickAt(pf, fx, fy, &hit) && HitCell(o, hit, r, nullptr, &start))
		{
			const Vec q[4] = { TexelPoint(F, hit.O, r[0], r[1], 0), TexelPoint(F, hit.O, r[2], r[1], 0),
			                   TexelPoint(F, hit.O, r[2], r[3], 0), TexelPoint(F, hit.O, r[0], r[3], 0) };
			float sx[4], sy[4];
			bool seen = true;
			for (int i = 0; i < 4; i++)
			{
				seen = seen && q[i].z > kNear;
				sx[i] = F.cx + F.f * q[i].x / (std::max(q[i].z, kNear) * par);
				sy[i] = F.cy - F.f * q[i].y / std::max(q[i].z, kNear);
			}
			if (seen)
				for (int i = 0; i < 4; i++)
				{
					const int j = (i + 1) & 3;
					Line(dst, pitch, w, h, sx[i] + 1, sy[i] + 1, sx[j] + 1, sy[j] + 1, BUILD_PIXEL(0, 0, 0));
					Line(dst, pitch, w, h, sx[i], sy[i], sx[j], sy[j], BUILD_PIXEL(31, 31, 4));
				}
		}
	}
	return true;
}

// ---- Save Turntable GIF...

// Median cut: a palette of at most 256 colours for the 15-bit colours counted, and each one's entry.
void Palette (const std::vector<uint32_t> &counts, uint8_t pal[256][3], int *size, std::vector<uint8_t> &lut)
{
	struct Box { size_t from, to; };   // a run of `colours`
	std::vector<int> colours;
	for (int i = 0; i < 32768; i++)
		if (counts[i])
			colours.push_back(i);
	auto chan = [](int c, int k) { return k == 0 ? c >> 10 : k == 1 ? (c >> 5) & 31 : c & 31; };
	std::vector<Box> boxes = { { 0, colours.size() } };
	while (boxes.size() < 256)
	{
		int pick = -1, axis = 0;
		uint64_t best = 0;
		for (size_t b = 0; b < boxes.size(); b++)
		{
			if (boxes[b].to - boxes[b].from < 2)
				continue;
			int lo[3] = { 31, 31, 31 }, hi[3] = {};
			uint64_t total = 0;
			for (size_t i = boxes[b].from; i < boxes[b].to; i++)
			{
				for (int k = 0; k < 3; k++)
				{
					lo[k] = std::min(lo[k], chan(colours[i], k));
					hi[k] = std::max(hi[k], chan(colours[i], k));
				}
				total += counts[colours[i]];
			}
			int widest = 0;
			for (int k = 1; k < 3; k++)
				if (hi[k] - lo[k] > hi[widest] - lo[widest])
					widest = k;
			const uint64_t score = total * (uint64_t) (hi[widest] - lo[widest] + 1);
			if (hi[widest] > lo[widest] && score > best)
			{
				best = score;
				pick = (int) b;
				axis = widest;
			}
		}
		if (pick < 0)
			break;
		Box &b = boxes[pick];
		std::sort(colours.begin() + b.from, colours.begin() + b.to, [&](int x, int y) { return chan(x, axis) < chan(y, axis); });
		uint64_t total = 0, run = 0;
		for (size_t i = b.from; i < b.to; i++)
			total += counts[colours[i]];
		size_t cut = b.from + 1;
		for (size_t i = b.from; i < b.to - 1; i++)
		{
			run += counts[colours[i]];
			cut = i + 1;
			if (run * 2 >= total)
				break;
		}
		const Box rest = { cut, b.to };
		b.to = cut;
		boxes.push_back(rest);
	}
	lut.assign(32768, 0);
	*size = (int) boxes.size();
	for (size_t b = 0; b < boxes.size(); b++)
	{
		uint64_t sum[3] = {}, total = 0;
		for (size_t i = boxes[b].from; i < boxes[b].to; i++)
		{
			const uint32_t k = counts[colours[i]];
			for (int c = 0; c < 3; c++)
				sum[c] += (uint64_t) chan(colours[i], c) * k;
			total += k;
			lut[colours[i]] = (uint8_t) b;
		}
		for (int c = 0; c < 3; c++)
			pal[b][c] = (uint8_t) (total ? sum[c] * 255 / (total * 31) : 0);
	}
}

// GIF's LZW, 8-bit codes, as gif.h writes it: a clear when the table is full.
void Lzw (const uint8_t *data, size_t n, std::vector<uint8_t> &out)
{
	const int kClear = 256, kTable = 5003;
	std::vector<int32_t> keys(kTable, -1);
	std::vector<int16_t> codes(kTable, 0);
	uint32_t acc = 0;
	int bits = 0, size = 9, maxCode = kClear + 1;
	auto put = [&](int code, int width) {
		acc |= (uint32_t) code << bits;
		bits += width;
		while (bits >= 8)
		{
			out.push_back((uint8_t) acc);
			acc >>= 8;
			bits -= 8;
		}
	};
	put(kClear, size);
	int cur = -1;
	for (size_t i = 0; i < n; i++)
	{
		const int next = data[i];
		if (cur < 0)
		{
			cur = next;
			continue;
		}
		const int32_t key = (cur << 8) | next;
		int slot = (int) (((uint32_t) key * 2654435761u) % kTable);
		while (keys[slot] >= 0 && keys[slot] != key)
			slot = (slot + 1) % kTable;
		if (keys[slot] == key)
		{
			cur = codes[slot];
			continue;
		}
		put(cur, size);
		keys[slot] = key;
		codes[slot] = (int16_t) ++maxCode;
		if (maxCode >= (1 << size))
			size++;
		if (maxCode == 4095)
		{
			put(kClear, size);
			std::fill(keys.begin(), keys.end(), -1);
			size = 9;
			maxCode = kClear + 1;
		}
		cur = next;
	}
	if (cur >= 0)
		put(cur, size);
	put(kClear, size);
	put(kClear + 1, 9);
	if (bits)
		out.push_back((uint8_t) acc);
}

bool WriteGif (const char *path, const std::vector<std::vector<uint16_t>> &frames, int w, int h, int delay)
{
	std::vector<uint32_t> counts(32768, 0);
	auto index = [](uint16_t p) {
		int r, g, b;
		DECOMPOSE_PIXEL(p, r, g, b);
		return r << 10 | g << 5 | b;
	};
	for (const auto &f : frames)
		for (uint16_t p : f)
			counts[index(p)]++;
	uint8_t pal[256][3] = {};
	int size = 0;
	std::vector<uint8_t> lut;
	Palette(counts, pal, &size, lut);

	FILE *f = fopen(path, "wb");
	if (!f)
		return false;
	auto u16 = [&](int v) { fputc(v & 0xff, f); fputc((v >> 8) & 0xff, f); };
	fwrite("GIF89a", 1, 6, f);
	u16(w);
	u16(h);
	fputc(0xf7, f);   // a global table of 256
	fputc(0, f);
	fputc(0, f);
	fwrite(pal, 1, 768, f);
	const uint8_t loop[] = { 0x21, 0xff, 0x0b, 'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0', 0x03, 0x01, 0, 0, 0 };
	fwrite(loop, 1, sizeof(loop), f);
	std::vector<uint8_t> idx((size_t) w * h), packed;
	for (const auto &fr : frames)
	{
		fputc(0x21, f);
		fputc(0xf9, f);
		fputc(4, f);
		fputc(0x04, f);   // kept, the next drawn over it
		u16(delay);
		fputc(0, f);
		fputc(0, f);
		fputc(0x2c, f);
		u16(0);
		u16(0);
		u16(w);
		u16(h);
		fputc(0, f);
		for (size_t i = 0; i < idx.size(); i++)
			idx[i] = lut[index(fr[i])];
		packed.clear();
		Lzw(idx.data(), idx.size(), packed);
		fputc(8, f);
		for (size_t i = 0; i < packed.size(); i += 255)
		{
			const size_t len = std::min<size_t>(255, packed.size() - i);
			fputc((int) len, f);
			fwrite(&packed[i], 1, len, f);
		}
		fputc(0, f);
	}
	fputc(0x3b, f);
	const bool ok = !ferror(f);
	fclose(f);
	return ok;
}

// ---- Export 3D Model...

struct XQuad
{
	float p[4][3], uv[4][2];
	int plane;
};

// A quad with its corners turned so it faces `want`.
void AddXQuad (std::vector<XQuad> &out, int plane, Vec a, Vec b, Vec c, Vec d, const float uv[4][2], Vec want)
{
	XQuad q;
	q.plane = plane;
	Vec p[4] = { a, b, c, d };
	float t[4][2];
	std::memcpy(t, uv, sizeof(t));
	if (Dot(Cross(p[1] - p[0], p[3] - p[0]), want) < 0.0f)
	{
		std::swap(p[1], p[3]);
		std::swap(t[1], t[3]);
	}
	for (int i = 0; i < 4; i++)
	{
		q.p[i][0] = p[i].x;
		q.p[i][1] = p[i].y;
		q.p[i][2] = p[i].z;
		q.uv[i][0] = t[i][0];
		q.uv[i][1] = t[i][1];
	}
	out.push_back(q);
}

bool WriteBmp (const std::string &path, const uint16_t *pix, const uint8 *dep, uint8 pz, int w, int h, int ppl)
{
	FILE *f = fopen(path.c_str(), "wb");
	if (!f)
		return false;
	const int row = (w * 3 + 3) & ~3, size = 54 + row * h;
	unsigned char hd[54] = { 'B', 'M' };
	auto put32 = [&](int o, int v) { hd[o] = (unsigned char) v; hd[o + 1] = (unsigned char) (v >> 8); hd[o + 2] = (unsigned char) (v >> 16); hd[o + 3] = (unsigned char) (v >> 24); };
	put32(2, size);
	put32(10, 54);
	put32(14, 40);
	put32(18, w);
	put32(22, h);
	hd[26] = 1;
	hd[28] = 24;
	fwrite(hd, 1, 54, f);
	std::vector<unsigned char> line(row, 0);
	for (int y = h - 1; y >= 0; y--)
	{
		for (int x = 0; x < w; x++)
		{
			int r = 0, g = 0, b = 0;
			if (dep[y * ppl + x] == pz)
				DECOMPOSE_PIXEL(pix[y * ppl + x], r, g, b);
			line[x * 3 + 2] = (unsigned char) (r * 255 / 31);
			line[x * 3 + 1] = (unsigned char) (g * 255 / 31);
			line[x * 3 + 0] = (unsigned char) (b * 255 / 31);
		}
		fwrite(line.data(), 1, row, f);
	}
	const bool ok = !ferror(f);
	fclose(f);
	return ok;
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

bool Render (const View &v, uint16_t *dst, int pitch, int w, int h, float par, float aspect, const Options &o)
{
	const SLayerCapture &c = LayerCapture;
	if (!c.On || !c.Valid || c.Width <= 0 || c.Height <= 0 || c.Columns <= 0 || w <= 0 || h <= 0)
		return false;

	Options ro = o;
	SyncRender();
	const View ev = Moved(v, ro);
	static std::chrono::steady_clock::time_point last;
	static bool started = false;
	const auto now = std::chrono::steady_clock::now();
	const float dt = started ? std::chrono::duration<float>(now - last).count() : 1.0f;
	started = true;
	last = now;
	const float settle = 1.0f - std::exp(-std::max(0.0f, dt) / 0.15f);   // most of the way in half a second
	bool drawn = true;
	switch (ro.stereo)
	{
		case kStereoAnaglyph:
		{
			// The left eye in red, the right in green and blue.
			static std::vector<uint16_t> right;
			right.resize((size_t) w * h);
			RenderEye(ev, dst, pitch, w, h, par, aspect, ro, -1, false, settle);
			RenderEye(ev, right.data(), w, w, h, par, aspect, ro, 1, false, 0.0f);
			const uint16_t red = (uint16_t) BUILD_PIXEL(31, 0, 0);
			for (int y = 0; y < h; y++)
				for (int x = 0; x < w; x++)
				{
					uint16_t &p = dst[y * pitch + x];
					p = (uint16_t) ((p & red) | (right[(size_t) y * w + x] & ~red));
				}
			break;
		}
		case kStereoSideBySide:   // half each, squeezed: the glasses or TV stretch them back
		case kStereoCrossEye:     // half each, as they are: the right eye's on the left
		{
			const int half = w / 2;
			const float hp = ro.stereo == kStereoSideBySide ? par * 2.0f : par;
			const int first = ro.stereo == kStereoSideBySide ? -1 : 1;
			RenderEye(ev, dst, pitch, half, h, hp, aspect, ro, first, false, settle);
			RenderEye(ev, dst + half, pitch, w - half, h, hp, aspect, ro, -first, false, 0.0f);
			break;
		}
		default:
			drawn = RenderEye(ev, dst, pitch, w, h, par, aspect, ro, 0, true, settle);
			break;
	}
	if (g_layoutMoving)   // paused, redrawn until the stack has settled
		g_settling = true;
	return drawn;
}

bool Animating (const Options &o)
{
	return o.turntable || o.sway || o.leanMouse || o.leanTilt || g_settling.load();
}

void SetPointer (float fx, float fy, bool inside)
{
	std::lock_guard<std::mutex> lock(g_state);
	g_pointerX = std::max(0.0f, std::min(1.0f, fx));
	g_pointerY = std::max(0.0f, std::min(1.0f, fy));
	g_pointerIn = inside;
}

void SetTilt (float x, float y, bool have)
{
	std::lock_guard<std::mutex> lock(g_state);
	g_tiltX = x;
	g_tiltY = y;
	g_tiltHave = have;
}

bool Paint (float fx, float fy, int step)
{
	std::lock_guard<std::mutex> lock(g_state);
	EnsureProfile();
	if (g_profile.rom.empty())
		return false;
	Hit hit;
	float rect[4];
	std::vector<uint32_t> keys;
	int start = 0;
	if (!PickAt(g_pick, fx, fy, &hit) || !HitCell(g_pick.o, hit, rect, &keys, &start) || keys.empty())
		return false;
	int height = start, shape = 0;
	const auto it = g_profile.paints.find(keys[0]);
	if (it != g_profile.paints.end())
	{
		height = (it->second & 0xff) - 1;
		shape = it->second >> 8;
	}
	if (step > 0)
		height = std::min(32, height + 2);
	else if (step < 0)
		height = std::max(0, height - 2);
	else
		shape = (shape + 1) % 6;
	for (uint32_t k : keys)
		g_profile.paints[k] = (uint16_t) ((height + 1) | shape << 8);
	SavePaints(g_profile);
	g_profile.version = ++g_versions;
	return true;
}

void ClearPaint ()
{
	std::lock_guard<std::mutex> lock(g_state);
	EnsureProfile();
	if (g_profile.paints.empty())
		return;
	g_profile.paints.clear();
	SavePaints(g_profile);
	g_profile.version = ++g_versions;
}

// ---- Profiles: named settings in kProfileFile, a [name] line and then its settings.

namespace
{

// The switches a profile keeps, by their names in the file.
struct ProfileSwitch
{
	const char *key;
	bool Options::*field;
};

const ProfileSwitch kProfileSwitches[] = {
	{ "apply-depth", &Options::depth },          { "apply-smoothing", &Options::smooth },
	{ "apply-round-edges", &Options::roundEdges },
	{ "apply-antialiasing", &Options::antialias }, { "apply-shadows", &Options::shadows },
	{ "apply-game-lights", &Options::gameLights }, { "apply-occlusion", &Options::occlusion },
	{ "diorama", &Options::diorama },             { "apply-tilt-shift", &Options::tiltShift },
	{ "apply-haze", &Options::haze },             { "turntable", &Options::turntable },
	{ "lean-mouse", &Options::leanMouse },        { "sway", &Options::sway },
	{ "lean-scrolling", &Options::leanScroll },   { "lean-tilt", &Options::leanTilt },
	{ "mode7-floor", &Options::mode7Floor } };

struct NamedProfile
{
	std::string name;
	std::vector<std::string> lines;
};

std::string ProfilePath ()
{
	const std::string dir = S9xGetDirectory(PROFILE_DIR);
	return dir.empty() ? dir : dir + SLASH_STR + kProfileFile;
}

std::vector<NamedProfile> ReadProfiles ()
{
	std::vector<NamedProfile> all;
	const std::string path = ProfilePath();
	FILE *f = path.empty() ? nullptr : fopen(path.c_str(), "rb");
	if (!f)
		return all;
	char buf[512];
	while (fgets(buf, sizeof(buf), f))
	{
		std::string line = buf;
		while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
			line.pop_back();
		if (line.size() >= 2 && line.front() == '[' && line.back() == ']')
			all.push_back({ line.substr(1, line.size() - 2), {} });
		else if (!all.empty() && !line.empty() && line[0] != '#')
			all.back().lines.push_back(line);
	}
	fclose(f);
	return all;
}

bool WriteProfiles (const std::vector<NamedProfile> &all)
{
	const std::string path = ProfilePath();
	if (path.empty())
		return false;
	MakeFolderFor(path);
	FILE *f = fopen(path.c_str(), "wb");
	if (!f)
		return false;
	fprintf(f, "# SuperSnes9x 3D Display profiles\n");
	for (const NamedProfile &p : all)
	{
		fprintf(f, "\n[%s]\n", p.name.c_str());
		for (const std::string &line : p.lines)
			fprintf(f, "%s\n", line.c_str());
	}
	const bool ok = !ferror(f);
	return fclose(f) == 0 && ok;
}

std::vector<std::string> ProfileLines (const Options &o)
{
	std::vector<std::string> lines;
	char line[128];
	for (const ProfileSwitch &s : kProfileSwitches)
	{
		snprintf(line, sizeof(line), "%s %d", s.key, o.*s.field ? 1 : 0);
		lines.push_back(line);
	}
	snprintf(line, sizeof(line), "stereo %d", o.stereo);
	lines.push_back(line);
	snprintf(line, sizeof(line), "tiles %d", o.tiles ? 1 : 0);
	lines.push_back(line);
	snprintf(line, sizeof(line), "depth %d %d %d %d %d %d", o.layerDepth[0], o.layerDepth[1], o.layerDepth[2],
	         o.layerDepth[3], o.layerDepth[4], o.layerDepth[5]);
	lines.push_back(line);
	snprintf(line, sizeof(line), "position %d %d %d %d %d %d", o.layerPosition[0], o.layerPosition[1], o.layerPosition[2],
	         o.layerPosition[3], o.layerPosition[4], o.layerPosition[5]);
	lines.push_back(line);
	snprintf(line, sizeof(line), "solid %d", o.solidTiles);
	lines.push_back(line);
	snprintf(line, sizeof(line), "round %d", o.roundness);
	lines.push_back(line);
	snprintf(line, sizeof(line), "edge %d", o.edgeRadius);
	lines.push_back(line);
	snprintf(line, sizeof(line), "shape %d", o.shape);
	lines.push_back(line);
	snprintf(line, sizeof(line), "light %d %d %d", o.lightDirection, o.lightHeight, o.shadowTilt);
	lines.push_back(line);
	snprintf(line, sizeof(line), "shadows %d %d %d %d %d %d", o.layerShadow[0], o.layerShadow[1], o.layerShadow[2],
	         o.layerShadow[3], o.layerShadow[4], o.layerShadow[5]);
	lines.push_back(line);
	snprintf(line, sizeof(line), "blur %d", o.blur);
	lines.push_back(line);
	snprintf(line, sizeof(line), "haze %d", o.hazeAmount);
	lines.push_back(line);
	snprintf(line, sizeof(line), "eye %d", o.eyeDistance);
	lines.push_back(line);
	return lines;
}

// One line of a profile into o; a line it doesn't know leaves o as it is.
void ApplyProfileLine (const std::string &line, Options &o)
{
	char key[64];
	int n = 0;
	if (sscanf(line.c_str(), "%63s %n", key, &n) != 1)
		return;
	const char *rest = line.c_str() + n;
	int a, b, c, d, e, g;
	for (const ProfileSwitch &s : kProfileSwitches)
		if (!strcmp(key, s.key))
		{
			if (sscanf(rest, "%d", &a) == 1)
				o.*s.field = a != 0;
			return;
		}
	if (!strcmp(key, "stereo") && sscanf(rest, "%d", &a) == 1)
		o.stereo = a;
	else if (!strcmp(key, "tiles") && sscanf(rest, "%d", &a) == 1)
		o.tiles = a != 0;
	else if (!strcmp(key, "depth") && sscanf(rest, "%d %d %d %d %d %d", &a, &b, &c, &d, &e, &g) == 6)
	{
		const int v[kLayers] = { a, b, c, d, e, g };
		std::copy(v, v + kLayers, o.layerDepth);
	}
	else if (!strcmp(key, "position") && sscanf(rest, "%d %d %d %d %d %d", &a, &b, &c, &d, &e, &g) == 6)
	{
		const int v[kLayers] = { a, b, c, d, e, g };
		std::copy(v, v + kLayers, o.layerPosition);
	}
	else if (!strcmp(key, "solid") && sscanf(rest, "%d", &a) == 1)
		o.solidTiles = a;
	else if (!strcmp(key, "round") && sscanf(rest, "%d", &a) == 1)
		o.roundness = a;
	else if (!strcmp(key, "edge") && sscanf(rest, "%d", &a) == 1)
		o.edgeRadius = a;
	else if (!strcmp(key, "shape") && sscanf(rest, "%d", &a) == 1)
		o.shape = a;
	else if (!strcmp(key, "light") && sscanf(rest, "%d %d %d", &a, &b, &c) == 3)
	{
		o.lightDirection = a;
		o.lightHeight = b;
		o.shadowTilt = c;
	}
	else if (!strcmp(key, "shadows") && sscanf(rest, "%d %d %d %d %d %d", &a, &b, &c, &d, &e, &g) == 6)
	{
		const int v[kLayers] = { a, b, c, d, e, g };
		std::copy(v, v + kLayers, o.layerShadow);
	}
	else if (!strcmp(key, "blur") && sscanf(rest, "%d", &a) == 1)
		o.blur = a;
	else if (!strcmp(key, "haze") && sscanf(rest, "%d", &a) == 1)
		o.hazeAmount = a;
	else if (!strcmp(key, "eye") && sscanf(rest, "%d", &a) == 1)
		o.eyeDistance = a;
}

} // namespace

std::string ProfileName (const std::string &typed)
{
	std::string name;
	for (char ch : typed)
		if (ch != '\r' && ch != '\n' && ch != '[' && ch != ']')
			name += ch;
	const size_t first = name.find_first_not_of(" \t");
	if (first == std::string::npos)
		return std::string();
	return name.substr(first, name.find_last_not_of(" \t") - first + 1);
}

std::vector<std::string> ProfileNames ()
{
	std::vector<std::string> names;
	for (const NamedProfile &p : ReadProfiles())
		names.push_back(p.name);
	std::sort(names.begin(), names.end());
	names.erase(std::unique(names.begin(), names.end()), names.end());
	return names;
}

bool LoadProfile (const std::string &name, Options &o)
{
	for (const NamedProfile &p : ReadProfiles())
	{
		if (p.name != name)
			continue;
		Options loaded = o;   // Toggle Backgrounds OSD and the Tile Painter stay as they are
		for (const std::string &line : p.lines)
			ApplyProfileLine(line, loaded);
		ClampAmounts(loaded);
		o = loaded;
		return true;
	}
	return false;
}

bool SaveProfile (const std::string &name, const Options &o)
{
	if (name.empty())
		return false;
	std::vector<NamedProfile> all = ReadProfiles();
	const NamedProfile saved = { name, ProfileLines(o) };
	auto it = std::find_if(all.begin(), all.end(), [&](const NamedProfile &p) { return p.name == name; });
	if (it != all.end())
		*it = saved;
	else
		all.push_back(saved);
	return WriteProfiles(all);
}

bool DeleteProfile (const std::string &name)
{
	std::vector<NamedProfile> all = ReadProfiles();
	all.erase(std::remove_if(all.begin(), all.end(), [&](const NamedProfile &p) { return p.name == name; }), all.end());
	return WriteProfiles(all);
}

bool SaveTurntable (const char *path, const View &v, const Options &o, float aspect)
{
	const SLayerCapture &c = LayerCapture;
	if (!path || !c.On || !c.Valid || c.Width <= 0 || c.Height <= 0 || c.Columns <= 0)
		return false;
	Options ro = o;
	SyncRender();
	ro.stereo = kStereoOff;
	ro.painter = false;
	const int h = std::min(480, 2 * c.Height);
	const int w = std::max(2, (int) std::lround(h * (aspect > 0.0f ? aspect : (float) c.Columns / c.Height)) & ~1);
	const int count = 72;   // 5 degrees apart, 25 a second
	std::vector<std::vector<uint16_t>> frames(count, std::vector<uint16_t>((size_t) w * h));
	for (int i = 0; i < count; i++)
	{
		View step = v;
		step.yaw = v.yaw + 2.0f * kPi * i / count;
		RenderEye(step, frames[i].data(), w, w, h, 1.0f, aspect, ro, 0, false, 0.0f);
	}
	return WriteGif(path, frames, w, h, 4);
}

bool ExportModel (const char *path, const Options &o, float aspect)
{
	const SLayerCapture &c = LayerCapture;
	if (!path || !c.On || !c.Valid || c.Width <= 0 || c.Height <= 0 || c.Columns <= 0)
		return false;
	Options ro = o;
	SyncRender();
	const std::string file = path;
	const size_t dot = file.find_last_of('.'), slash = file.find_last_of("/\\");
	const bool stl = dot != std::string::npos && (slash == std::string::npos || dot > slash) &&
	                 (file.compare(dot, std::string::npos, ".stl") == 0 || file.compare(dot, std::string::npos, ".STL") == 0);
	const std::string stem = dot != std::string::npos && (slash == std::string::npos || dot > slash) ? file.substr(0, dot) : file;
	const std::string base = slash == std::string::npos ? stem : stem.substr(slash + 1);

	// The planes, as Render finds them, straight on.
	struct XPlane { int layer; uint8 z; char name[16]; };
	XPlane planes[kMaxPlanes];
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
		return false;
	for (int k = 0; k < n; k++)
	{
		const int l = planes[k].layer, z = planes[k].z;
		if (levels[l] < 2)
			snprintf(planes[k].name, sizeof(planes[k].name), "%s", kNames[l]);
		else if (l == S9X_LAYER_OBJ)
			snprintf(planes[k].name, sizeof(planes[k].name), "OBJ_%d", std::max(0, (z - 36) / 4));
		else
			snprintf(planes[k].name, sizeof(planes[k].name), "%s_%s", kNames[l], z == top[l] ? "high" : "low");
	}
	const float planeH = (float) c.Height;
	const float planeW = planeH * (aspect > 0.0f ? aspect : (float) c.Columns / c.Height);
	const float Ku = c.Width / planeW, Kv = c.Height / planeH;
	const float gap = n > 1 ? std::min(kGap, kStack / (n - 1)) : kGap;
	const float cap = n > 1 ? 0.9f * gap : 1e30f;
	const int W = c.Width, H = c.Height, ppl = c.PPL;

	std::vector<XQuad> quads;
	std::vector<uint8_t> lev((size_t) ppl * H);
	for (int k = 0; k < n; k++)
	{
		float heights[kMaxLevels];
		const int count = PlaneHeights(c, planes[k].layer, planes[k].z, ro, ro.depth ? cap : 0.0f, lev.data(), heights, nullptr);
		if (!count)
			continue;
		const float zc = -((n - 1) * 0.5f - k) * gap + LayerPosition(ro, planes[k].layer);   // toward the viewer: +z
		float frontOf[kMaxLevels + 1] = {};
		float backZ = zc - heights[0] * 0.5f;
		for (int i = 1; i <= count; i++)
			frontOf[i] = zc + heights[i - 1] * 0.5f;
		if (stl && heights[count - 1] < 1.0f)   // a print needs some thickness
		{
			for (int i = 1; i <= count; i++)
				frontOf[i] = zc + 0.5f;
			backZ = zc - 0.5f;
		}
		const bool flat = !stl && heights[count - 1] < 0.5f;
		auto X = [&](float u) { return (u - W * 0.5f) / Ku; };
		auto Y = [&](float v) { return -(v - H * 0.5f) / Kv; };
		auto L = [&](int x, int y) -> int { return x < 0 || y < 0 || x >= W || y >= H ? 0 : lev[(size_t) y * ppl + x]; };
		auto UV = [&](float u, float v, float t[2]) { t[0] = u / W; t[1] = 1.0f - v / H; };
		// Faces: runs of a level along each row, front; runs of the plane, back.
		for (int y = 0; y < H; y++)
			for (int x = 0; x < W; )
			{
				const int l0 = L(x, y);
				int e = x + 1;
				while (e < W && L(e, y) == l0)
					e++;
				if (l0)
				{
					float uv[4][2];
					UV((float) x, (float) y + 1, uv[0]);
					UV((float) e, (float) y + 1, uv[1]);
					UV((float) e, (float) y, uv[2]);
					UV((float) x, (float) y, uv[3]);
					const float zf = frontOf[l0];
					AddXQuad(quads, k, { X((float) x), Y((float) y + 1), zf }, { X((float) e), Y((float) y + 1), zf },
					         { X((float) e), Y((float) y), zf }, { X((float) x), Y((float) y), zf }, uv, { 0, 0, 1 });
				}
				x = e;
			}
		if (flat)
			continue;
		for (int y = 0; y < H; y++)
			for (int x = 0; x < W; )
			{
				const bool in = L(x, y) != 0;
				int e = x + 1;
				while (e < W && (L(e, y) != 0) == in)
					e++;
				if (in)
				{
					float uv[4][2];
					UV((float) x, (float) y + 1, uv[0]);
					UV((float) e, (float) y + 1, uv[1]);
					UV((float) e, (float) y, uv[2]);
					UV((float) x, (float) y, uv[3]);
					AddXQuad(quads, k, { X((float) x), Y((float) y + 1), backZ }, { X((float) e), Y((float) y + 1), backZ },
					         { X((float) e), Y((float) y), backZ }, { X((float) x), Y((float) y), backZ }, uv, { 0, 0, -1 });
				}
				x = e;
			}
		// Walls where neighbours' fronts differ, from the lower (or the back) to the higher, merged
		// along the edge while they stay the same.
		auto Front = [&](int x, int y) { const int l0 = L(x, y); return l0 ? frontOf[l0] : -1e30f; };
		for (int x = 0; x <= W; x++)   // edges down the columns
			for (int y = 0; y < H; )
			{
				const float a = Front(x - 1, y), b = Front(x, y);
				int e = y + 1;
				while (e < H && Front(x - 1, e) == a && Front(x, e) == b)
					e++;
				if (a != b)
				{
					const bool rightHigher = b > a;
					const float hi = std::max(a, b), lo = std::max(std::min(a, b), backZ);
					const int col = rightHigher ? x : x - 1;
					float uv[4][2];
					UV(col + 0.5f, (float) y, uv[0]);
					UV(col + 0.5f, (float) y, uv[1]);
					UV(col + 0.5f, (float) e, uv[2]);
					UV(col + 0.5f, (float) e, uv[3]);
					AddXQuad(quads, k, { X((float) x), Y((float) y), lo }, { X((float) x), Y((float) y), hi },
					         { X((float) x), Y((float) e), hi }, { X((float) x), Y((float) e), lo }, uv,
					         { rightHigher ? -1.0f : 1.0f, 0, 0 });
				}
				y = e;
			}
		for (int y = 0; y <= H; y++)   // edges along the rows
			for (int x = 0; x < W; )
			{
				const float a = Front(x, y - 1), b = Front(x, y);
				int e = x + 1;
				while (e < W && Front(e, y - 1) == a && Front(e, y) == b)
					e++;
				if (a != b)
				{
					const bool belowHigher = b > a;
					const float hi = std::max(a, b), lo = std::max(std::min(a, b), backZ);
					const int row = belowHigher ? y : y - 1;
					float uv[4][2];
					UV((float) x, row + 0.5f, uv[0]);
					UV((float) e, row + 0.5f, uv[1]);
					UV((float) e, row + 0.5f, uv[2]);
					UV((float) x, row + 0.5f, uv[3]);
					AddXQuad(quads, k, { X((float) x), Y((float) y), lo }, { X((float) e), Y((float) y), lo },
					         { X((float) e), Y((float) y), hi }, { X((float) x), Y((float) y), hi }, uv,
					         { 0, belowHigher ? 1.0f : -1.0f, 0 });
				}
				x = e;
			}
	}
	if (quads.empty())
		return false;

	if (stl)   // binary STL in millimetres, half a millimetre to a pixel
	{
		FILE *f = fopen(path, "wb");
		if (!f)
			return false;
		char header[80] = "SuperSnes9x 3D Display";
		fwrite(header, 1, 80, f);
		const uint32_t tris = (uint32_t) quads.size() * 2;
		fwrite(&tris, 4, 1, f);
		const float s = 0.5f;
		for (const XQuad &q : quads)
			for (int t = 0; t < 2; t++)
			{
				const int idx[3] = { 0, t ? 2 : 1, t ? 3 : 2 };
				Vec p[3];
				for (int i = 0; i < 3; i++)
					p[i] = { q.p[idx[i]][0] * s, q.p[idx[i]][1] * s, q.p[idx[i]][2] * s };
				const Vec nn = Normalize(Cross(p[1] - p[0], p[2] - p[0]));
				const float rec[12] = { nn.x, nn.y, nn.z, p[0].x, p[0].y, p[0].z, p[1].x, p[1].y, p[1].z, p[2].x, p[2].y, p[2].z };
				fwrite(rec, 4, 12, f);
				const uint16_t attr = 0;
				fwrite(&attr, 2, 1, f);
			}
		const bool ok = !ferror(f);
		fclose(f);
		return ok;
	}

	// OBJ, a .mtl and each plane's picture beside it; a unit is a hundred pixels.
	FILE *mtl = fopen((stem + ".mtl").c_str(), "w");
	if (!mtl)
		return false;
	for (int k = 0; k < n; k++)
	{
		const std::string tex = base + "_" + planes[k].name + ".bmp";
		WriteBmp(stem + "_" + planes[k].name + ".bmp", c.Pixels[planes[k].layer] + c.Field, c.Depth[planes[k].layer],
		         planes[k].z, W, H, ppl);
		fprintf(mtl, "newmtl %s\nKa 1 1 1\nKd 1 1 1\nKs 0 0 0\nd 1\nillum 1\nmap_Kd %s\n\n", planes[k].name, tex.c_str());
	}
	fclose(mtl);
	FILE *f = fopen(path, "w");
	if (!f)
		return false;
	fprintf(f, "# SuperSnes9x 3D Display\nmtllib %s.mtl\n", base.c_str());
	const float s = 0.01f;
	int current = -1;
	for (const XQuad &q : quads)
	{
		if (q.plane != current)
		{
			current = q.plane;
			fprintf(f, "o %s\nusemtl %s\n", planes[current].name, planes[current].name);
		}
		for (int i = 0; i < 4; i++)
			fprintf(f, "v %.4f %.4f %.4f\n", q.p[i][0] * s, q.p[i][1] * s, q.p[i][2] * s);
		for (int i = 0; i < 4; i++)
			fprintf(f, "vt %.5f %.5f\n", q.uv[i][0], q.uv[i][1]);
		fprintf(f, "f -4/-4 -3/-3 -2/-2 -1/-1\n");
	}
	const bool ok = !ferror(f);
	fclose(f);
	return ok;
}

}   // namespace layer3d
