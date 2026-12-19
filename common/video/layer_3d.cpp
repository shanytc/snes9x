/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "layer_3d.hpp"

#include "snes9x.h"
#include "gfx.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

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
const float kFit   = 2.6f;     // eye distance at zoom 1, in plane heights
const int   kMaxPlanes = 16;   // backdrop, BG1-4 high and low, OBJ 0-3: 13 at most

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

struct Plane
{
	int		layer;
	uint8	z;          // the depth its pixels were drawn at: one priority of the layer
	char	name[16];
	Vec		centre;     // eye space
	float	depth;      // the centre's distance, for back-to-front order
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

bool Render (const View &v, uint16_t *dst, int pitch, int w, int h, float par, bool frames)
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
	const float f = 1.5f * h;   // eye: output lines per unit at distance 1
	const float dist = kFit * planeH / v.zoom;
	const float cx = w * 0.5f + v.panX * w, cy = h * 0.5f + v.panY * h;

	// Turned by yaw about the vertical, then pitch about the horizontal.
	const float cyw = std::cos(v.yaw), syw = std::sin(v.yaw);
	const float cp = std::cos(v.pitch), sp = std::sin(v.pitch);
	auto turn = [&](Vec p) -> Vec {
		const Vec q = { cyw * p.x + syw * p.z, p.y, -syw * p.x + cyw * p.z };
		return { q.x, cp * q.y - sp * q.z, sp * q.y + cp * q.z };
	};
	const Vec ex = turn({ 1, 0, 0 }), ey = turn({ 0, 1, 0 }), ez = turn({ 0, 0, 1 });

	for (int k = 0; k < n; k++)
	{
		const float z = ((n - 1) * 0.5f - k) * gap;   // the back plane farthest
		planes[k].centre = ez * z + Vec{ 0, 0, dist };
		planes[k].depth = planes[k].centre.z;
	}
	std::stable_sort(planes, planes + n, [](const Plane &a, const Plane &b) { return a.depth > b.depth; });

	const float a = par / f, b0 = (0.5f - cx) * par / f;
	const Vec hx = ex * (planeW * 0.5f), hy = ey * (planeH * 0.5f);

	for (int k = 0; k < n; k++)
	{
		const int l = planes[k].layer;
		const uint8 pz = planes[k].z;
		const Vec O = planes[k].centre;
		const uint16_t *pix = c.Pixels[l] + c.Field;
		const uint8 *dep = c.Depth[l];

		// Its corners on screen: top-left, top-right, bottom-right, bottom-left.
		const Vec corner[4] = { O - hx + hy, O + hx + hy, O + hx - hy, O - hx - hy };
		float px[4], py[4];
		bool whole = true;
		for (int i = 0; i < 4; i++)
		{
			if (corner[i].z <= kNear)
			{
				whole = false;
				break;
			}
			px[i] = cx + f * corner[i].x / (corner[i].z * par);
			py[i] = cy - f * corner[i].y / corner[i].z;
		}

		int y0 = 0, y1 = h - 1;
		if (whole)
		{
			y0 = std::max(0, (int) std::ceil(std::min(std::min(py[0], py[1]), std::min(py[2], py[3])) - 0.5f));
			y1 = std::min(h - 1, (int) std::floor(std::max(std::max(py[0], py[1]), std::max(py[2], py[3])) - 0.5f));
		}

		// Eye ray through pixel (x, y): d = (a x + b0, e, 1). Where it meets the plane,
		// texel u = su (d.ex) / (d.ez) + ku, v likewise: three sums and a divide a pixel.
		const float nO = Dot(ez, O);
		const float su = nO * c.Width / planeW, ku = c.Width * 0.5f - Dot(O, ex) * c.Width / planeW;
		const float sv = -nO * c.Height / planeH, kv = c.Height * 0.5f + Dot(O, ey) * c.Height / planeH;
		const unsigned tw = (unsigned) c.Width, th = (unsigned) c.Height;

		for (int y = y0; y <= y1; y++)
		{
			int x0 = 0, x1 = w - 1;
			if (whole)
			{
				const float yc = y + 0.5f;
				float lo = 1e30f, hi = -1e30f;
				for (int i = 0; i < 4; i++)
				{
					const int j = (i + 1) & 3;
					if ((py[i] <= yc && yc < py[j]) || (py[j] <= yc && yc < py[i]))
					{
						const float xe = px[i] + (yc - py[i]) * (px[j] - px[i]) / (py[j] - py[i]);
						lo = std::min(lo, xe);
						hi = std::max(hi, xe);
					}
				}
				if (lo > hi)
					continue;
				x0 = std::max(0, (int) std::ceil(lo - 0.5f));
				x1 = std::min(w - 1, (int) std::floor(hi - 0.5f));
				if (x0 > x1)
					continue;
			}

			const float e = -(y + 0.5f - cy) / f;
			const float dx = ez.x * a, ux = ex.x * a, vx = ey.x * a;
			float den = ez.x * b0 + ez.y * e + ez.z + dx * x0;
			float nu  = ex.x * b0 + ex.y * e + ex.z + ux * x0;
			float nv  = ey.x * b0 + ey.y * e + ey.z + vx * x0;
			uint16_t *row = dst + y * pitch;

			for (int x = x0; x <= x1; x++, den += dx, nu += ux, nv += vx)
			{
				const float r = 1.0f / den;
				if (!whole && nO * r <= kNear)   // behind the eye, or too close
					continue;
				const float tu = su * nu * r + ku, tv = sv * nv * r + kv;
				if (tu < 0.0f || tv < 0.0f)
					continue;
				const unsigned ix = (unsigned) tu, iy = (unsigned) tv;
				if (ix >= tw || iy >= th)
					continue;
				const uint32 off = iy * c.PPL + ix;
				if (dep[off] == pz)
					row[x] = pix[off];
			}
		}

		if (whole && frames)
		{
			const uint16_t colour = LayerColour(l);
			for (int i = 0; i < 4; i++)
				Line(dst, pitch, w, h, px[i], py[i], px[(i + 1) & 3], py[(i + 1) & 3], colour);
			S9xDrawText(dst, pitch, w, h, (int) px[0] + 3, (int) py[0] + 3, planes[k].name, colour);
		}
	}

	return true;
}

}   // namespace layer3d
