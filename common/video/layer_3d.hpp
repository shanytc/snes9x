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

enum Shape { kShapeSlabs, kShapeClay, kShapeVoxels, kShapeCount };                        // Shape submenu
enum Stereo { kStereoOff, kStereoAnaglyph, kStereoSideBySide, kStereoCrossEye, kStereoCount };   // Stereo 3D submenu

struct Options
{
	// The menu's switches.
	bool frames = false;      // Toggle Backgrounds OSD: each plane's outline and name
	bool depth = false;       // Apply Depth: the layers' pixels stand out
	bool smooth = false;      // Apply Smoothing: outlines rounded, pixel steps straightened
	bool antialias = false;   // Apply AntiAliasing: the edges between surfaces smoothed (FXAA)
	bool shadows = false;     // Apply Shadows: each layer's shadow on those behind it, from the light
	bool gameLights = false;  // Apply Game Lights: colour-math layers blend as in 2D, glows light what is behind
	bool occlusion = false;   // Apply Ambient Occlusion: creases and what lies just behind an edge darkened
	bool diorama = false;     // Diorama Mode: the stack in a box on a stand
	bool tiltShift = false;   // Apply Tilt-Shift: what is nearer or farther than the play layer blurred
	bool haze = false;        // Apply Haze: farther surfaces fade toward the backdrop's colour
	bool turntable = false;   // Turntable: the view turns slowly round
	bool leanMouse = false;   // Motion > Lean with Mouse: the view leans toward the pointer
	bool sway = false;        // Motion > Sway: a gentle sway, depth without glasses
	bool leanScroll = false;  // Motion > Lean with Scrolling: the view leans the way the game scrolls
	bool leanTilt = false;    // Motion > Lean with Controller Tilt: the view leans with the pad (SetTilt)
	bool mode7Floor = false;  // Mode 7 Floor: a Mode 7 ground laid flat, the sprites standing on it
	bool painter = false;     // Tile Painter: clicks raise and lower tiles (Paint), kept per game
	int stereo = kStereoOff;  // Stereo 3D

	// The Settings dialog's amounts (Per-Game Settings can keep them for one game).
	bool tiles = true;        // depth by tile and sprite: solid tiles and bigger sprites stand out further
	int layerDepth[kLayers] = { 8, 8, 8, 8, 8, 8 };   // each layer's thickness, in pixels (0: flat)
	int solidTiles = 200;     // a solid tile's thickness, in percent of its layer's
	int roundness = 4;        // Smoothing: corners rounded over this many quarter pixels
	int shape = kShapeSlabs;  // Shape
	int lightDirection = 315; // degrees clockwise from straight above: where the light comes from
	int lightHeight = 60;     // degrees up from the layers' plane
	int layerShadow[kLayers] = { 50, 50, 50, 50, 50, 0 };   // how dark each layer's shadow is, percent (0: none)
	int shadowTilt = 0;       // degrees: 0 on the layers behind, 90 lying on the ground from each shape's foot
	int blur = 4;             // Tilt-Shift
	int hazeAmount = 50;      // percent
	int eyeDistance = 6;      // Stereo 3D
};

// The Settings dialog's ranges.
const int kLayerDepthMin = 0, kLayerDepthMax = 32;
const int kSolidTilesMin = 100, kSolidTilesMax = 400;
const int kRoundnessMin = 1, kRoundnessMax = 12;
const int kLightDirectionMin = 0, kLightDirectionMax = 359;
const int kLightHeightMin = 10, kLightHeightMax = 80;
const int kShadowStrengthMin = 0, kShadowStrengthMax = 100;   // each layer's (layerShadow)
const int kShadowTiltMin = 0, kShadowTiltMax = 90;
const int kBlurMin = 1, kBlurMax = 10;
const int kHazeAmountMin = 0, kHazeAmountMax = 100;
const int kEyeDistanceMin = 1, kEyeDistanceMax = 20;

// The last captured frame's layers into dst: w x h pixels, `pitch` pixels a line, the
// core's pixel format. par: how wide a pixel of dst shows next to its height. aspect: the
// picture's shape as the flat view shows it (width over height); straight on, the front
// layer takes that shape, as large as fits. False when there is no captured frame to draw.
// The Motion switches, Turntable and this game's own amounts (Resolve) are applied here.
bool Render (const View &v, uint16_t *dst, int pitch, int w, int h, float par, float aspect, const Options &o);

// True while the picture changes with time alone (Turntable, Sway, Lean with Mouse or
// Controller Tilt, or a lean easing back): paused, the frontend redraws about 30 times a second.
bool Animating (const Options &o);

// The pointer over the 3D frame, in fractions of it (0-1 across and down); inside false when it
// leaves. For Lean with Mouse and the Tile Painter's highlight.
void SetPointer (float fx, float fy, bool inside);

// Lean with Controller Tilt: the pad's tilt as the frontend's motion reader gives it (x, y in g);
// have false when there is no motion sensor. The rest position follows slowly, so it recentres.
void SetTilt (float x, float y, bool have);

// Tile Painter: the tile (or sprite) under (fx, fy) of the last frame drawn raised (step 1) or
// lowered (-1) two pixels, or (0) given its next shape: box, dome, ramps right, left, up, down.
// Kept in this game's profile. False: nothing paintable there.
bool Paint (float fx, float fy, int step);
void ClearPaint ();   // Clear Painted Tiles: this game's painted tiles forgotten

// Per-Game Settings: this game's own Settings amounts, kept in its profile with its painted
// tiles (CHEAT_DIR, <rom>.3dp) and used while it runs.
bool HasGameSettings ();
void SetGameSettings (bool on, const Options &o);   // on: Resolve(o)'s amounts kept; off: forgotten
Options Resolve (const Options &o);                 // o with this game's own amounts, if it has them
// The Settings dialog changed amounts: into this game's profile when it has its own, else into o.
void Store (Options &o, const Options &edited);

// Save Turntable GIF...: the last frame turned once round, an animated GIF. Export 3D Model...:
// the last frame's layers as a model, .obj (a .mtl and a .bmp for each layer beside it) or .stl by
// the path's extension. Paths in UTF-8. Called where Render is, never alongside it.
bool SaveTurntable (const char *path, const View &v, const Options &o, float aspect);
bool ExportModel (const char *path, const Options &o, float aspect);

}

#endif
