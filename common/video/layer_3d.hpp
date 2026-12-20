/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

// Video > 3D View: the layers the core captures (gfx.h, LayerCapture) drawn as planes
// stacked in depth, seen from a camera the mouse turns, moves and zooms.
#ifndef LAYER_3D_HPP
#define LAYER_3D_HPP

#include <cstdint>

namespace layer3d
{

struct View
{
	float yaw, pitch;   // radians
	float zoom;         // 1: the stack fits the picture
	float spread;       // 1: the usual gap between planes
	float panX, panY;   // fractions of the picture
};

View DefaultView ();
// Mouse moves in window pixels; wheel notches, forward positive.
void Rotate (View &v, int dx, int dy);
void Pan (View &v, int dx, int dy, int windowWidth, int windowHeight);
void Zoom (View &v, int notches);
void Spread (View &v, int notches);

// What 3D Display draws: its menu's switches and its Settings dialog's amounts.
const int kLayers = 6;   // gfx.h's S9X_LAYER_*: BG1-4, sprites, backdrop

struct Options
{
	bool frames = false;      // Toggle Backgrounds OSD: each plane's outline and name
	bool depth = false;       // Apply Depth: the layers' pixels stand out
	bool smooth = false;      // Apply Smoothing: outlines rounded, pixel steps straightened
	bool antialias = false;   // Apply AntiAliasing: the edges between surfaces smoothed (FXAA)
	bool tiles = true;        // depth by tile and sprite: solid tiles and bigger sprites stand out further
	int layerDepth[kLayers] = { 8, 8, 8, 8, 8, 8 };   // each layer's thickness, in pixels (0: flat)
	int solidTiles = 200;     // a solid tile's thickness, in percent of its layer's
	int roundness = 4;        // Smoothing: corners rounded over this many quarter pixels
};

// The Settings dialog's ranges.
const int kLayerDepthMin = 0, kLayerDepthMax = 32;
const int kSolidTilesMin = 100, kSolidTilesMax = 400;
const int kRoundnessMin = 1, kRoundnessMax = 12;

// The last captured frame's layers into dst: w x h pixels, `pitch` pixels a line, the
// core's pixel format. par: how wide a pixel of dst shows next to its height. aspect: the
// picture's shape as the flat view shows it (width over height); straight on, the front
// layer takes that shape, as large as fits. False when there is no captured frame to draw.
bool Render (const View &v, uint16_t *dst, int pitch, int w, int h, float par, float aspect, const Options &o);

}

#endif
