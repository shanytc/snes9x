/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "snes9x.h"
#include "ppu.h"
#include "tile.h"
#include "controls.h"
#include "crosshairs.h"
#include "cheats.h"
#include "movie.h"
#include "screenshot.h"
#include "snapshot.h"
#include "display.h"
#include "sgb/sgb.h"   // S9xSGBOverlayBiosBorder — runs after FLUSH_REDRAW
#include "sfcbox.h"    // S9xSFCBoxRenderOSD — MB90082 overlay plane
#include "nss.h"       // S9xNSSRenderOSD    — M50458 overlay plane
                        // so the BIOS-mode custom-border overlay isn't
                        // clobbered by the PPU's final blit.
#ifdef LUA_SUPPORT
#include "lua/lua_hooks.h"
#endif

extern struct SCheatData		Cheat;
extern S9X_MACHINE struct SLineData			LineData[240];
extern S9X_MACHINE struct SLineMatrixData	LineMatrixData[240];

void S9xComputeClipWindows (void);

bool8 S9xInterlacedBGRows (void)
{
	return (IPPU.Interlace && IPPU.DoubleWidthPixels &&
	        (PPU.BGMode == 5 || PPU.BGMode == 6));
}

void (*S9xCustomDisplayString) (const char *, int, int, bool, int) = NULL;

static void SetupOBJ (void);
static void DrawOBJS (int);
static void DisplayTime (void);
static void DisplayFrameRate (void);
static void DisplayFrameNumber (void);
static void DisplayPressedKeys (void);
static void DisplayWatchedAddresses (void);
static void DisplayStringFromBottom (const char *, int, int, bool);
static void DrawBackground (int, uint8, uint8);
static void DrawBackgroundMosaic (int, uint8, uint8);
static void DrawBackgroundOffset (int, uint8, uint8, int);
static void DrawBackgroundOffsetMosaic (int, uint8, uint8, int);
static inline void DrawBackgroundMode7 (int, void (*DrawMath) (uint32, uint32, int), void (*DrawNomath) (uint32, uint32, int), int);
static inline void DrawBackdrop (void);
static inline void RenderScreen (bool8);
static void StartLayerCapture (void);
static void CaptureLayers (void);
static void FinishLayerCapture (void);
static uint16 get_crosshair_color (uint8);
static void S9xDisplayStringType (const char *, int, int, bool, int);

#define TILE_PLUS(t, x)	(((t) & 0xfc00) | ((t + x) & 0x3ff))


// --- Widescreen -------------------------------------------------------------
//
// See widescreen.h for what this is and why the settings look the way they
// do. Everything here answers one of three questions: how many columns are we
// adding, which layer is allowed into them on a given line, and what did the
// hack's table row ask for.

struct SWidescreen	Widescreen;

void S9xSetWidescreenDefaults (struct SWidescreen *ws)
{
	ws->Mode             = WS_MODE_OFF;
	ws->Aspect           = 48;		// the width picked, as columns a side: 352 wide
	ws->Sprites          = WS_OBJ_SAFE;
	ws->BG[0] = ws->BG[1] = ws->BG[2] = ws->BG[3] = WS_BG_AUTO_HV;
	ws->StretchWindow    = FALSE;
	ws->IgnoreWindow     = WS_WINDOW_OUTSIDE;
	ws->IgnoreWindowX    = 128;
	ws->Backdrop         = TRUE;
	ws->Overscan         = FALSE;
	ws->AspectCorrection = FALSE;
}

// bsnes-hd's HdToolkit::determineWsExt, so a hack's aspect ratio lands on the
// same column count the patch was made against. Anything at or below 200 is
// already a column count; above that it is the aspect ratio itself.
int S9xWidescreenColumns (void)
{
	// The Super Game Boy composites its border into a 256-wide frame of its
	// own, and there is nothing off its edges to show.
	if (Widescreen.Mode == WS_MODE_OFF || Settings.SuperGameBoy)
		return (0);

	double	val = Widescreen.Aspect;

	if (Widescreen.Aspect > 200)
	{
		const int	w = Widescreen.Aspect / 100;
		const int	h = Widescreen.Aspect % 100;

		val  = Widescreen.Overscan ? 224.0 : 216.0;
		val *= w;
		val /= h;

		if (Widescreen.AspectCorrection)
		{
			val *= 7;
			val /= 8;
		}

		if (val <= SNES_WIDTH)
			return (0);

		val -= SNES_WIDTH;
		val /= 2;
	}

	// Columns come in whole tiles.
	val /= 8;
	if (Widescreen.Overscan || Widescreen.AspectCorrection)
		val += 0.5;

	int	columns = (int) val;
	if (columns <= 0)
		return (0);

	columns *= 8;
	if (columns > MAX_WS_EXTENT)
		columns = MAX_WS_EXTENT;

	return (columns);
}

void S9xUpdateWidescreen (void)
{
	Widescreen = Settings.Widescreen;

	// Only the hack itself is widened: its row says how, the user's switch
	// says whether. The retail cart it patches stays as it is until then.
	const struct SWidescreenGame	*game = S9xWidescreenGame();

	if (!game || !S9xWidescreenPatched() || Settings.Widescreen.Mode == WS_MODE_OFF)
	{
		Widescreen.Mode = WS_MODE_OFF;
		return;
	}

	Widescreen.Mode          = game->Mode;
	Widescreen.Aspect        = game->Aspect;
	Widescreen.Sprites       = game->Sprites;
	for (int i = 0; i < 4; i++)
		Widescreen.BG[i] = game->BG[i];
	Widescreen.StretchWindow = game->StretchWindow;
	Widescreen.IgnoreWindow  = game->IgnoreWindow;
	Widescreen.IgnoreWindowX = game->IgnoreWindowX;
}

// Whether the side columns take the backdrop colour. Under "Mode 7 scenes
// only" they stay black while a scene we do not widen is up, so the picture
// reads as bars rather than as a band of colour belonging to nothing.
bool S9xWideBackdropFills (void)
{
	if (!Widescreen.Backdrop)
		return (false);

	if (Widescreen.Mode == WS_MODE_MODE7 && PPU.BGMode != 7)
		return (false);

	return (true);
}

// Layers the hack's row switched off entirely, as a $212c/$212d layer mask.
static inline uint8 WideDisabledLayers (void)
{
	if (!IPPU.WideExtent)
		return (0);

	uint8	mask = 0;

	for (int bg = 0; bg < 4; bg++)
		if (Widescreen.BG[bg] == WS_BG_DISABLE)
			mask |= 1 << bg;

	if (Widescreen.Sprites == WS_OBJ_DISABLE)
		mask |= 0x10;

	return (mask);
}

// The columns one background may draw into on line Y, in screen coordinates
// (0 is the leftmost column of the widened picture, IPPU.WideExtent the
// leftmost column the SNES itself would have scanned out).
static void WideBGBounds (int bg, uint32 Y, int &left, int &right)
{
	const int	ext = IPPU.WideExtent;

	left  = 0;
	right = SNES_WIDTH + 2 * ext;

	if (!ext)
		return;

	// Mode 7 has no tilemap to run off the end of and no scroll registers for
	// the heuristics below to read - its matrix is defined everywhere - so
	// only the settings that plainly say yes or no apply to it.
	const bool		mode7 = (PPU.BGMode == 7);
	const uint16	conf  = Widescreen.BG[bg];
	int				ws    = ext;

	if (Widescreen.Mode == WS_MODE_MODE7 && !mode7)
		ws = 0;		// not the kind of scene this setting widens
	else
	if (conf >= WS_BG_ABOVE && conf < WS_BG_BELOW + 1000)
	{
		// A layer that carries a HUD down to some scanline and scenery below
		// it (or the other way round) is widened over only one of the two.
		const int	line  = conf % 1000;
		const bool	above = (conf < WS_BG_BELOW);

		if (above != ((int) Y < line))
			ws = 0;
	}
	else
	switch (conf)
	{
		case WS_BG_ON:
			break;

		// bsnes-hd's guess at a HUD layer, and the default: 8x8 tiles parked
		// at the origin is what a status bar looks like, and widening one
		// drags the end of its tilemap into view. LineData holds VOffset
		// biased by one, so 1 there is a vertical position of 0.
		case WS_BG_AUTO_H:
		case WS_BG_AUTO_HV:
			if (!mode7 && !PPU.BG[bg].BGSize && LineData[Y].BG[bg].HOffset == 0 &&
				(conf == WS_BG_AUTO_H || LineData[Y].BG[bg].VOffset == 1))
				ws = 0;
			break;

		// Backgrounds that blank their own edge columns leave a black seam
		// against the new ones, so drop those columns instead.
		case WS_BG_CROP:
		case WS_BG_CROP_AUTO:
			if (!mode7)
				ws = -8;
			break;

		default:	// WS_BG_OFF, and anything we don't recognise
			ws = 0;
			break;
	}

	left  = ext - ws;
	right = ext + SNES_WIDTH + ws;
}

// Narrow one clip segment to the columns this layer may use. False when
// there is nothing of it left to draw.
static inline bool WideClip (int bg, uint32 Y, uint32 &Left, uint32 &Right)
{
	if (IPPU.WideExtent)
	{
		int	left, right;
		WideBGBounds(bg, Y, left, right);

		if ((int) Left  < left)  Left  = left;
		if ((int) Right > right) Right = right;
	}

	return (Left < Right);
}

// How far into a mosaic block a column sits. The grid is anchored on the
// SNES's own column 0, so the blocks in the side columns line up with the
// ones the hardware drew.
static inline int MosaicOffset (int x)
{
	const int	m = x % (int) PPU.Mosaic;
	return (m < 0) ? m + (int) PPU.Mosaic : m;
}

// Where an object sits once the side columns exist. Object coordinates are
// 9 bits, and bsnes-hd reads everything up to 352 as standing to the right
// rather than having wrapped around to the left - which is also why 96 is the
// widest side column that can still hold objects.
static inline int WideOBJHPos (int HPos)
{
	if (!IPPU.WideExtent)
		return (HPos);

	const int	raw = HPos & 0x1ff;
	return ((raw > 352) ? raw - 512 : raw);
}

// An object that never reaches the SNES's own columns is one the game parked
// out of sight. Only "unsafe" takes it at face value and draws it where it
// says it is; the others leave it out, slot and all.
static inline bool WideOBJUnseen (int HPos, int width)
{
	if (!IPPU.WideExtent || Widescreen.Sprites == WS_OBJ_UNSAFE)
		return (false);

	const int	raw = HPos & 0x1ff;
	return (raw > SNES_WIDTH && raw + width - 1 < 512);
}

// A row can hand a layer the side columns from one scanline on, so a run of
// lines drawn as one tile row must not span the switch.
static inline bool WideSpanBreaks (int bg, uint32 Y, uint32 Y2)
{
	if (!IPPU.WideExtent)
		return (false);

	int	l1, r1, l2, r2;
	WideBGBounds(bg, Y,  l1, r1);
	WideBGBounds(bg, Y2, l2, r2);

	return (l1 != l2 || r1 != r2);
}



bool8 S9xGraphicsInit (void)
{
	S9xInitTileRenderer();
	memset(BlackColourMap, 0, 256 * sizeof(uint16));

	IPPU.OBJChanged = TRUE;
	Settings.BG_Forced = 0;
	Settings.ForcedBackdrop = 0;
	Settings.ForcedBackdropChecker = FALSE;
	S9xFixColourBrightness();
	S9xBuildDirectColourMaps();

	GFX.ScreenBuffer.resize(GFX_SCREEN_PITCH * (MAX_SNES_HEIGHT + 64));
	GFX.Screen = &GFX.ScreenBuffer[GFX.RealPPL * 32];
	GFX.ZERO = (uint16 *) malloc(sizeof(uint16) * 0x10000);
	GFX.SubScreen  = (uint16 *) malloc(GFX.ScreenSize * sizeof(uint16));
	GFX.ZBuffer    = (uint8 *)  malloc(GFX.ScreenSize);
	GFX.SubZBuffer = (uint8 *)  malloc(GFX.ScreenSize);

	if (!GFX.ZERO || !GFX.SubScreen || !GFX.ZBuffer || !GFX.SubZBuffer)
	{
		S9xGraphicsDeinit();
		return (FALSE);
	}

	// Lookup table for 1/2 color subtraction
	memset(GFX.ZERO, 0, 0x10000 * sizeof(uint16));
	for (uint32 r = 0; r <= MAX_RED; r++)
	{
		uint32	r2 = r;
		if (r2 & 0x10)
			r2 &= ~0x10;
		else
			r2 = 0;

		for (uint32 g = 0; g <= MAX_GREEN; g++)
		{
			uint32	g2 = g;
			if (g2 & GREEN_HI_BIT)
				g2 &= ~GREEN_HI_BIT;
			else
				g2 = 0;

			for (uint32 b = 0; b <= MAX_BLUE; b++)
			{
				uint32	b2 = b;
				if (b2 & 0x10)
					b2 &= ~0x10;
				else
					b2 = 0;

				GFX.ZERO[BUILD_PIXEL2(r, g, b)] = BUILD_PIXEL2(r2, g2, b2);
				GFX.ZERO[BUILD_PIXEL2(r, g, b) & ~ALPHA_BITS_MASK] = BUILD_PIXEL2(r2, g2, b2);
			}
		}
	}

	return (TRUE);
}

void S9xGraphicsDeinit (void)
{
	if (GFX.ZERO)       { free(GFX.ZERO);       GFX.ZERO       = NULL; }
	if (GFX.SubScreen)  { free(GFX.SubScreen);  GFX.SubScreen  = NULL; }
	if (GFX.ZBuffer)    { free(GFX.ZBuffer);    GFX.ZBuffer    = NULL; }
	if (GFX.SubZBuffer) { free(GFX.SubZBuffer); GFX.SubZBuffer = NULL; }
}

void S9xGraphicsScreenResize (void)
{
	IPPU.MaxBrightness = PPU.Brightness;

	IPPU.Interlace    = Memory.FillRAM[0x2133] & 1;
	IPPU.InterlaceOBJ = Memory.FillRAM[0x2133] & 2;
	IPPU.PseudoHires = Memory.FillRAM[0x2133] & 8;

	// The frame's width is settled here and nowhere else: a game can turn
	// hires on halfway down a frame, but the picture cannot get wider or
	// narrower under the lines already drawn.
	IPPU.WideExtent = S9xWidescreenColumns();

	// Interlaced frames render double-width too: the field-aware tile
	// renderers live on the 512-wide path (see S9xSelectTileRenderers).
	if (PPU.BGMode == 5 || PPU.BGMode == 6 || IPPU.PseudoHires || IPPU.Interlace)
	{
		IPPU.DoubleWidthPixels = TRUE;
		IPPU.RenderedScreenWidth = S9xWideWidth() << 1;
	}
	else
	{
		IPPU.DoubleWidthPixels = FALSE;
		IPPU.RenderedScreenWidth = S9xWideWidth();
	}

	if (IPPU.Interlace)
	{
		GFX.PPL = GFX.RealPPL << 1;
		IPPU.DoubleHeightPixels = TRUE;
		IPPU.RenderedScreenHeight = PPU.ScreenHeight << 1;
		GFX.DoInterlace++;
	}
	else
	{
		GFX.PPL = GFX.RealPPL;
		IPPU.DoubleHeightPixels = FALSE;
		IPPU.RenderedScreenHeight = PPU.ScreenHeight;
	}
}

void S9xBuildDirectColourMaps (void)
{
	IPPU.XB = mul_brightness[PPU.Brightness];

	for (uint32 p = 0; p < 8; p++)
	{
		for (uint32 c = 0; c < 256; c++)
		{
			uint8 r = IPPU.XB[((c & 7) << 2) | ((p & 1) << 1)];
			uint8 g = IPPU.XB[((c & 0x38) >> 1) | (p & 2)];
			uint8 b = IPPU.XB[((c & 0xc0) >> 3) | (p & 4)];
			S9xApplyColorAdjustments(r, g, b, 0x1f);
			DirectColourMaps[p][c] = BUILD_PIXEL(r, g, b);
		}
	}
}

// Mid-scanline INIDISP brightness windows. A.S.P. Air Strike Patrol draws the
// aircraft shadow by dimming $2100 for ~10 dots in the middle of a scanline
// and restoring it before HBlank; a line renderer can't split a line, so the
// events are recorded here and the mismatching pixel spans are re-scaled
// once the line is done (S9xApplyMidLineEvents). RenderLine snapshots the
// brightness each line was actually drawn with, so the pass is exact for
// any Timings.RenderPos.
#define MAX_BRIGHT_EVENTS 64
static S9X_MACHINE struct
{
	uint8	line, x, oldB, newB;
}	bright_events[MAX_BRIGHT_EVENTS];
static S9X_MACHINE int		bright_event_count = 0;
static S9X_MACHINE uint8	line_brightness[240];

void S9xRecordMidLineBrightness (int line, int x, uint8 oldBright, uint8 newBright)
{
	if (bright_event_count >= MAX_BRIGHT_EVENTS || line > 239)
		return;
	bright_events[bright_event_count].line = (uint8) line;
	bright_events[bright_event_count].x    = (uint8) x;
	bright_events[bright_event_count].oldB = oldBright;
	bright_events[bright_event_count].newB = newBright;
	bright_event_count++;
}

static void S9xApplyMidLineBrightness (void);

// Mid-scanline raster spans. A.S.P. also rewrites window-select bytes
// ($2123/$2125, the pause-map transparency stripes) and BG scroll registers
// ($2112, the GOOD LUCK wave) inside the visible line and restores them
// before HBlank, bounding the effect horizontally by write timing. The
// per-line latch applies the rastered value to the whole line, so the events
// are recorded here and the outer spans are re-rendered with the pre-raster
// state at the line's HBlank, clipped through the normal window-segment lists.
#define MAX_RASTER_EVENTS 64
static S9X_MACHINE struct
{
	uint8	line, x, cls, reg;   // cls 0 = $2123+reg window byte, 1 = $210d+reg scroll
	uint16	oldV, newV;
}	raster_events[MAX_RASTER_EVENTS];
static S9X_MACHINE int	raster_event_count = 0;

static S9X_MACHINE int		raster_span_count = 0;   // re-render clip restriction, consumed by S9xUpdateScreen
static S9X_MACHINE uint16	raster_span_l[2], raster_span_r[2];

// Window positions and the backdrop color are HDMA-driven per line (gauge
// shapes, the radar sweep, the ambient-light gradient on CGRAM entry 0);
// RenderLine snapshots what each line actually latched.
static S9X_MACHINE uint8	line_windows[240][4];
static S9X_MACHINE uint16	line_backdrop[240];

static bool mid_line_event_pos (int &line, int &x)
{
	if (!IPPU.RenderThisFrame || raster_event_count >= MAX_RASTER_EVENTS)
		return (false);
	if (CPU.V_Counter < FIRST_VISIBLE_LINE || CPU.V_Counter >= PPU.ScreenHeight + FIRST_VISIBLE_LINE)
		return (false);
	// Writes from HBlank onward (HBlank-IRQ splits, HDMA) belong to the next
	// line and stay on the ordinary per-line latch path.
	if (CPU.Cycles >= Timings.HBlankStart)
		return (false);
	line = CPU.V_Counter - FIRST_VISIBLE_LINE;
	x = CPU.Cycles / ONE_DOT_CYCLE - 22;
	return (x >= 1 && x <= 255 && line <= 239);
}

void S9xRecordMidLineWindowSel (int reg, uint8 oldVal, uint8 newVal)
{
	int	line, x;
	if (oldVal == newVal || !mid_line_event_pos(line, x))
		return;
	raster_events[raster_event_count].line = (uint8) line;
	raster_events[raster_event_count].x    = (uint8) x;
	raster_events[raster_event_count].cls  = 0;
	raster_events[raster_event_count].reg  = (uint8) reg;
	raster_events[raster_event_count].oldV = oldVal;
	raster_events[raster_event_count].newV = newVal;
	raster_event_count++;
}

void S9xRecordMidLineScroll (int reg, uint16 oldVal, uint16 newVal)
{
	int	line, x;
	if (oldVal == newVal || PPU.BGMode == 7 || !mid_line_event_pos(line, x))
		return;
	raster_events[raster_event_count].line = (uint8) line;
	raster_events[raster_event_count].x    = (uint8) x;
	raster_events[raster_event_count].cls  = 1;
	raster_events[raster_event_count].reg  = (uint8) reg;
	raster_events[raster_event_count].oldV = oldVal;
	raster_events[raster_event_count].newV = newVal;
	raster_event_count++;
}

// Same field decode as the $2123-$2125/$2106 handlers, without flush/record.
// reg 0-2 = W12SEL/W34SEL/WOBJSEL, reg 3 = MOSAIC (the map grow-in effect).
static void apply_byte_reg (int reg, uint8 byte)
{
	if (reg == 3)
	{
		PPU.Mosaic     = (byte >> 4) + 1;
		PPU.BGMosaic[0] = (byte & 1);
		PPU.BGMosaic[1] = (byte & 2);
		PPU.BGMosaic[2] = (byte & 4);
		PPU.BGMosaic[3] = (byte & 8);
		return;
	}

	const int	n = reg * 2;
	PPU.ClipWindow1Enable[n]     = !!(byte & 0x02);
	PPU.ClipWindow1Enable[n + 1] = !!(byte & 0x20);
	PPU.ClipWindow2Enable[n]     = !!(byte & 0x08);
	PPU.ClipWindow2Enable[n + 1] = !!(byte & 0x80);
	PPU.ClipWindow1Inside[n]     = !(byte & 0x01);
	PPU.ClipWindow1Inside[n + 1] = !(byte & 0x10);
	PPU.ClipWindow2Inside[n]     = !(byte & 0x04);
	PPU.ClipWindow2Inside[n + 1] = !(byte & 0x40);
}

static inline uint16 byte_reg_addr (int reg)
{
	return (reg == 3) ? 0x2106 : (0x2123 + reg);
}

// Re-render one line's [x0,x1) span through the normal compositor, using the
// line's own HDMA-written window positions and backdrop color rather than the
// frame's last values. The caller swaps in whatever other state the span
// should render with. Clobbers IPPU.PreviousLine/CurrentLine.
static void rerender_line_span (int line, int x0, int x1)
{
	// x0/x1 name the SNES's own columns; the clip regions they restrict are
	// in the widened picture's. A span that ran to a screen edge runs to the
	// new one, so a re-rendered line covers its side columns too.
	const int	ext = IPPU.WideExtent;

	raster_span_l[0] = (uint16) ((x0 <= 0) ? 0 : x0 + ext);
	raster_span_r[0] = (uint16) ((x1 >= SNES_WIDTH) ? S9xWideWidth() : x1 + ext);
	raster_span_count = 1;

	const uint8	savedWin[4] =
	{
		Memory.FillRAM[0x2126], Memory.FillRAM[0x2127],
		Memory.FillRAM[0x2128], Memory.FillRAM[0x2129],
	};
	PPU.Window1Left  = line_windows[line][0];
	PPU.Window1Right = line_windows[line][1];
	PPU.Window2Left  = line_windows[line][2];
	PPU.Window2Right = line_windows[line][3];

	const uint16	savedBackdrop = PPU.CGDATA[0];
	const uint16	savedScreen0  = IPPU.ScreenColors[0];
	const uint8	savedR0 = IPPU.Red[0], savedG0 = IPPU.Green[0], savedB0 = IPPU.Blue[0];
	{
		const uint16	c = line_backdrop[line];
		uint8	rr = IPPU.XB[c & 0x1f];
		uint8	gg = IPPU.XB[(c >> 5) & 0x1f];
		uint8	bb = IPPU.XB[(c >> 10) & 0x1f];
		S9xApplyColorAdjustments(rr, gg, bb, 0x1f);
		PPU.CGDATA[0] = c;
		IPPU.Red[0]   = rr;
		IPPU.Green[0] = gg;
		IPPU.Blue[0]  = bb;
		IPPU.ScreenColors[0] = (uint16) BUILD_PIXEL(rr, gg, bb);
	}

	// depth values from the first pass would reject the re-render
	uint32	zrow = line * GFX.PPL + ((GFX.DoInterlace && S9xInterlaceField()) ? GFX.RealPPL : 0);
	memset(GFX.ZBuffer + zrow, 0, IPPU.RenderedScreenWidth);
	memset(GFX.SubZBuffer + zrow, 0, IPPU.RenderedScreenWidth);
	if (LayerCapture.On)   // 3D View's layers are drawn again with it
		for (int l = 0; l < S9X_LAYER_COUNT; l++)
			memset(LayerCapture.Depth[l] + line * GFX.PPL, 0, IPPU.RenderedScreenWidth);

	IPPU.PreviousLine = line;
	IPPU.CurrentLine  = line + 1;
	PPU.RecomputeClipWindows = TRUE;
	S9xUpdateScreen();
	raster_span_count = 0;

	PPU.Window1Left  = savedWin[0];
	PPU.Window1Right = savedWin[1];
	PPU.Window2Left  = savedWin[2];
	PPU.Window2Right = savedWin[3];
	PPU.CGDATA[0]        = savedBackdrop;
	IPPU.ScreenColors[0] = savedScreen0;
	IPPU.Red[0]   = savedR0;
	IPPU.Green[0] = savedG0;
	IPPU.Blue[0]  = savedB0;
}

static void S9xApplyMidLineBrightness (void)
{
	if (!bright_event_count)
		return;

	const uint32	savedPrev = IPPU.PreviousLine;
	const uint32	savedCur  = IPPU.CurrentLine;
	const int	xscale = IPPU.DoubleWidthPixels ? 2 : 1;

	for (int i = 0; i < bright_event_count; )
	{
		const int	line = bright_events[i].line;
		int	end = i;
		while (end < bright_event_count && bright_events[end].line == line)
			end++;

		if (line >= (int) PPU.ScreenHeight)
			{ i = end; continue; }

		// the brightness at line start rules outside the raced window
		const uint8	base = bright_events[i].oldB;

		// If the line latch caught a mid-window value, the whole line was
		// rendered with it. Re-render at the base brightness rather than
		// scaling pixels back up - the round trip through the brightness
		// LUT leaves a visible band across the line otherwise.
		if (line_brightness[line] != base)
		{
			const uint8	savedBright = PPU.Brightness;
			PPU.Brightness = base;
			S9xFixColourBrightness();
			S9xBuildDirectColourMaps();
			rerender_line_span(line, 0, 256);
			PPU.Brightness = savedBright;
			S9xFixColourBrightness();
			S9xBuildDirectColourMaps();
		}

		// darken each span whose true brightness differs from the base
		for (int j = i; j < end; j++)
		{
			const int	trueB = bright_events[j].newB;
			const int	x0 = bright_events[j].x;
			const int	x1 = (j + 1 < end) ? bright_events[j + 1].x : 256;
			if (trueB == base || x1 <= x0)
				continue;

			const int	num = trueB + 1;
			const int	den = base + 1;

			uint16	*p = GFX.Screen + line * GFX.PPL;
			if (GFX.DoInterlace && S9xInterlaceField())
				p += GFX.RealPPL;

			// Same edge rule as rerender_line_span above.
			const int	xl = (x0 <= 0) ? 0 : (x0 + IPPU.WideExtent);
			const int	xr = (x1 >= SNES_WIDTH) ? S9xWideWidth() : (x1 + IPPU.WideExtent);

			for (int x = xl * xscale; x < xr * xscale; x++)
			{
				uint32	r, g, b;
				DECOMPOSE_PIXEL(p[x], r, g, b);
				r = r * num / den; if (r > 31) r = 31;
				g = g * num / den; if (g > 31) g = 31;
				b = b * num / den; if (b > 31) b = 31;
				p[x] = BUILD_PIXEL(r, g, b);
			}
		}

		i = end;
	}

	IPPU.PreviousLine = savedPrev;
	IPPU.CurrentLine  = savedCur;
}

// Intersect every layer's clip segments with the allowed re-render spans.
static void RestrictClipWindows (void)
{
	for (int s = 0; s <= 1; s++)
	{
		for (int l = 0; l < 6; l++)
		{
			struct ClipData	*c = &IPPU.Clip[s][l];
			if (!c->Count)
				continue;

			uint16	L[6], R[6];
			uint8	M[6];
			int		n = 0;

			for (int sp = 0; sp < raster_span_count; sp++)
			{
				for (int k = 0; k < c->Count && n < 6; k++)
				{
					uint16	a = c->Left[k]  > raster_span_l[sp] ? c->Left[k]  : raster_span_l[sp];
					uint16	b = c->Right[k] < raster_span_r[sp] ? c->Right[k] : raster_span_r[sp];
					if (a < b)
					{
						L[n] = a;
						R[n] = b;
						M[n] = c->DrawMode[k];
						n++;
					}
				}
			}

			c->Count = (uint8) n;
			for (int k = 0; k < n; k++)
			{
				c->Left[k] = L[k];
				c->Right[k] = R[k];
				c->DrawMode[k] = M[k];
			}
		}
	}
}

static void S9xApplyMidLineRaster (void)
{
	if (!raster_event_count)
		return;

	const uint32	savedPrev = IPPU.PreviousLine;
	const uint32	savedCur  = IPPU.CurrentLine;

	for (int i = 0; i < raster_event_count; )
	{
		const int	line = raster_events[i].line;
		int	end = i;
		while (end < raster_event_count && raster_events[end].line == line)
			end++;

		for (int cls = 0; line < (int) PPU.ScreenHeight && cls < 2; cls++)
		{
			uint16	firstOld[8], firstNew[8], lastNew[8], savedOfs[8];
			uint8	firstXPerReg[8], lastXPerReg[8];
			bool	touched[8] = { false };
			int		maxFirstX = 0, minFirstX = 256;
			bool	any = false;

			for (int j = i; j < end; j++)
			{
				if (raster_events[j].cls != cls)
					continue;
				const int	r = raster_events[j].reg;
				if (!touched[r])
				{
					touched[r] = true;
					firstOld[r] = raster_events[j].oldV;
					firstNew[r] = raster_events[j].newV;
					firstXPerReg[r] = raster_events[j].x;
					if (raster_events[j].x > maxFirstX)
						maxFirstX = raster_events[j].x;
					if (raster_events[j].x < minFirstX)
						minFirstX = raster_events[j].x;
				}
				lastNew[r] = raster_events[j].newV;
				lastXPerReg[r] = raster_events[j].x;
				any = true;
			}
			if (!any)
				continue;

			// True timeline: the raster state is fully in effect once its
			// last register is set and stops when the first one reverts,
			// each taking effect ~2 dots after the write. Scroll restores
			// act through the BG fetch pipeline: HOFS gets a one-tile
			// margin, and a VOFS-only raster keeps the line latch on the
			// right - the game restores within a tile of its last glyph and
			// IRQ jitter would otherwise expose the raw tilemap there.
			int	minLastX = 256;
			for (int r = 0; r < 8; r++)
				if (touched[r] && (cls == 0 || !(r & 1)) && lastXPerReg[r] < minLastX)
					minLastX = lastXPerReg[r];
			// Windows switch as a set (both regs written before the effect
			// shows); scroll offsets each take effect at their own write;
			// mosaic starts at its next block-grid boundary, which keeps the
			// grow-in's box border clear of the 14x14 blocks like hardware.
			int	leftEnd = minFirstX + 2;
			if (cls == 0)
			{
				for (int r = 0; r < 3; r++)
					if (touched[r] && firstXPerReg[r] + 2 > leftEnd)
						leftEnd = firstXPerReg[r] + 2;
				if (touched[3])
				{
					// a mid-line mosaic enable takes roughly a max-size block
					// to engage; A.S.P. times the grow-in's write so that
					// latency spares the box border (block size animates, so
					// grid rounding alone lands mid-border on small blocks)
					const int	onset = firstXPerReg[3] + 14;
					if (onset > leftEnd)
						leftEnd = onset;
				}
			}
			int	rightStart = (minLastX >= 256) ? 256 : minLastX + (cls ? 8 : 2);
			if (rightStart < leftEnd)
				rightStart = leftEnd;

			for (int side = 0; side < 2; side++)
			{
				raster_span_count = 0;
				if (side == 0 && maxFirstX > 1 && leftEnd < 256)
					{ raster_span_l[0] = 0; raster_span_r[0] = leftEnd; raster_span_count = 1; }
				if (side == 1 && rightStart < 255)
					{ raster_span_l[0] = rightStart; raster_span_r[0] = 256; raster_span_count = 1; }
				if (!raster_span_count)
					continue;

				const uint16	*vals = side ? lastNew : firstOld;
				for (int r = 0; r < 8; r++)
				{
					if (!touched[r])
						continue;
					if (cls == 0)
						apply_byte_reg(r, (uint8) vals[r]);
					else if (r & 1)
					{
						savedOfs[r] = LineData[line].BG[r >> 1].VOffset;
						LineData[line].BG[r >> 1].VOffset = vals[r] + 1;
					}
					else
					{
						savedOfs[r] = LineData[line].BG[r >> 1].HOffset;
						LineData[line].BG[r >> 1].HOffset = vals[r];
					}
				}

				rerender_line_span(line, raster_span_l[0], raster_span_r[0]);

				for (int r = 0; r < 8; r++)
				{
					if (!touched[r])
						continue;
					if (cls == 0)
						apply_byte_reg(r, Memory.FillRAM[byte_reg_addr(r)]);
					else if (r & 1)
						LineData[line].BG[r >> 1].VOffset = savedOfs[r];
					else
						LineData[line].BG[r >> 1].HOffset = savedOfs[r];
				}
			}
			PPU.RecomputeClipWindows = TRUE;
		}

		i = end;
	}

	IPPU.PreviousLine = savedPrev;
	IPPU.CurrentLine  = savedCur;
}

// HBlank of every line: re-render a line written mid-scanline now, while the
// PPU still holds the state the beam saw (end-of-frame OAM broke FF VI).
void S9xApplyMidLineEvents (void)
{
	if (!raster_event_count && !bright_event_count)
		return;

	if (IPPU.RenderThisFrame)
	{
		FLUSH_REDRAW();
		S9xApplyMidLineRaster();
		S9xApplyMidLineBrightness();
	}

	raster_event_count = 0;
	bright_event_count = 0;
}

void S9xStartScreenRefresh (void)
{
	// Interlaced output is drawn one field per frame: this frame fills the
	// even rows of the doubled-height buffer, the next one fills the odd
	// rows. Dropping a frame therefore leaves its field unwritten, and a
	// steady every-other-frame skip never renders the second field at all -
	// half the scanlines stay black for as long as the interlaced screen is
	// up (SHVC/SNSP Aging's hires BG mode screens, PSS-61's intro). Frame
	// skipping is driven by how fast the host can present, so this only
	// shows on machines slow enough for auto-frameskip to engage.
	// Never drop a frame while an interlaced field pair is in flight.
	if (!IPPU.RenderThisFrame && !Settings.InRunAhead && (IPPU.Interlace || GFX.DoInterlace))
		IPPU.RenderThisFrame = TRUE;

	if (GFX.DoInterlace)
		GFX.DoInterlace--;

	if (IPPU.RenderThisFrame)
	{
		if (!GFX.DoInterlace || !S9xInterlaceField())
		{
			if (!S9xInitUpdate())
			{
				IPPU.RenderThisFrame = FALSE;
				return;
			}

			S9xGraphicsScreenResize();

			IPPU.RenderedFramesCount++;
		}

		PPU.MosaicStart = 0;
		PPU.RecomputeClipWindows = TRUE;
		IPPU.PreviousLine = IPPU.CurrentLine = 0;
		bright_event_count = 0;
		raster_event_count = 0;

		memset(GFX.ZBuffer, 0, GFX.ScreenSize);
		memset(GFX.SubZBuffer, 0, GFX.ScreenSize);
		if (LayerCapture.On)
			StartLayerCapture();
	}

	if (++IPPU.FrameCount == (uint32)Memory.ROMFramesPerSecond)
	{
		IPPU.DisplayedRenderedFrameCount = IPPU.RenderedFramesCount;
		IPPU.RenderedFramesCount = 0;
		IPPU.FrameCount = 0;
	}

	if (GFX.InfoStringTimeout > 0 && --GFX.InfoStringTimeout == 0)
		GFX.InfoString.clear();

	IPPU.TotalEmulatedFrames++;
}

// Temporal frame-blend for the Game Boy display (Settings.GBFrameBlend):
//   1 = "Simple Blend"  — average the two most recent DISTINCT GB frames 50/50,
//                       fully cancelling flicker-based fake transparency.
//   2 = "LCD Blend"     — IIR decay (out = 3/8 cur + 5/8 accumulator) that
//                       mimics an LCD's slow pixel response: softer, with light
//                       ghost trails, robust without exact frame pairing.
//
// The hard part is pairing. The GB and the SNES present at slightly different
// rates, so in BIOS mode a GB frame is periodically duplicated (SGB2/DMG, GB a
// touch slower) or skipped (SGB1, GB a touch faster). Blending "this SNES
// frame" with "last SNES frame" then pairs a frame with itself (dup) or with a
// same-phase frame (skip) — neither cancels flicker, so it shows through.
//
// We can't drive this off the GB-VBlank counter alone: that counter ticks at
// SNES VBlank, but the displayed picture is composited earlier (during the
// visible scanlines), so there's a variable phase offset that makes "is this a
// fresh GB frame?" misfire by a frame. Instead:
//   * DUPLICATES are detected by comparing the freshly composited image to the
//     previous one — phase-immune and exact. On a dup we re-present the last
//     blended frame (the composite is unchanged, so there is nothing new to
//     pair with).
//   * SKIPS are detected from the GB-frame count elapsed BETWEEN two distinct
//     composites. Both samples are taken at the same point in the SNES frame,
//     so the phase offset cancels: a delta of 1 is a normal step, >=2 means a
//     GB frame was dropped. On a skip we hold the last blended frame and adopt
//     the current image as the next pair partner so the following frame
//     realigns to opposite phase.
// BIOS-less mode is frame-locked 1:1 by RunFrame, so every frame is a clean
// distinct step here.
// GB picture placement: centered in the frame — (48,40) inside the 256x224
// SGB composite (BIOS mode), (0,0) in the borderless 160x144 frame.
#define GB_BLEND_W 160
#define GB_BLEND_H 144

static void S9xBlendGameBoyFrames (void)
{
	static S9X_MACHINE uint16 prev[SNES_WIDTH * SNES_HEIGHT_EXTENDED];     // raw composite of last DISTINCT frame
	static S9X_MACHINE uint16 lastout[SNES_WIDTH * SNES_HEIGHT_EXTENDED];  // last presented blended frame
	static S9X_MACHINE uint8  prevLayer[GB_BLEND_W * GB_BLEND_H];          // GB layer map of last distinct frame
	static S9X_MACHINE uint32 prevW = 0, prevH = 0;
	static S9X_MACHINE uint32 gbPrev = 0;
	static S9X_MACHINE uint32 dupRun = 0;
	static S9X_MACHINE bool   primed = false;

	// Suppress blending during fast-forward: the GB races many frames per
	// displayed frame, so pairing/skip-holding stutters. Present raw frames and
	// resume the saved mode (we only gate here, never change GBFrameBlend) once
	// fast-forward is released.
	// Nor under Toggle Backdrop: it is for looking at single layers, and the blend
	// smears every moving sprite across the forced colour.
	if (!Settings.GBFrameBlend ||
	    !(Settings.SuperGameBoy || Settings.SGB_BIOSModeActive) ||
	    Settings.TurboMode || Settings.ForcedBackdrop)
	{
		primed = false;
		return;
	}

	const uint32 w = IPPU.RenderedScreenWidth;
	const uint32 h = IPPU.RenderedScreenHeight;
	if (w == 0 || h == 0 || w > SNES_WIDTH || h > SNES_HEIGHT_EXTENDED)
	{
		primed = false;
		return;
	}

	const uint32 pitch = GFX.RealPPL;
	const uint32 gbNow = S9xSGBGetGBFrameCount();
	const uint8  mode  = Settings.GBFrameBlend;

	// Layer-selective blend (Settings.GBFrameBlendLayer): 0=all, 1=background
	// (BG), 2=window, 3=sprites. S9xSGBGetGBLayerMask() gives the per-pixel
	// source layer (0=BG, 1=window, 2=OBJ) for the 160x144 GB picture.
	//   * BG/window flicker alternates COLOR (the pixel stays that layer), so we
	//     blend a pixel only when it is the selected layer in BOTH this and the
	//     previous frame — flicker cancels while moving sprites and the trails
	//     they vacate stay crisp.
	//   * Sprite flicker-transparency alternates PRESENCE (object drawn every
	//     other frame), so "sprites" blends when OBJ appears in EITHER frame.
	const uint8  layerSel = Settings.GBFrameBlendLayer;
	const uint8 *curLayer = (layerSel != GB_BLEND_LAYER_ALL) ? S9xSGBGetGBLayerMask() : NULL;
	const bool   useLayer = curLayer && w >= GB_BLEND_W && h >= GB_BLEND_H;
	const uint32 gbX = useLayer ? (w - GB_BLEND_W) / 2 : 0;
	const uint32 gbY = useLayer ? (h - GB_BLEND_H) / 2 : 0;

	// In BIOS mode the GB is held in reset during the boot/reset splash (control
	// bit 7 clear) and produces no frames while the BIOS animates its own logo.
	// That animation must NOT be blended (it stutters), so treat "GB not
	// released" as not running. BIOS-less mode has no such line — the GB runs as
	// soon as it is loaded, so the gate is bypassed there.
	const bool gbRunning = !Settings.SGB_BIOSModeActive || S9xSGBBIOSGBIsReleased();

	// (Re)prime — and pass the raw image straight through — on the first frame, a
	// resolution change, a counter reset (game reset / savestate load), or while
	// the GB is not running (boot/reset splash). Blending resumes from the next
	// real gameplay frame.
	if (!primed || w != prevW || h != prevH || gbNow < gbPrev || !gbRunning)
	{
		for (uint32 y = 0; y < h; y++)
		{
			const uint16 *line = GFX.Screen + y * pitch;
			uint16 *p = prev + y * w, *o = lastout + y * w;
			for (uint32 x = 0; x < w; x++)
				p[x] = o[x] = line[x];
		}
		if (curLayer) memcpy(prevLayer, curLayer, sizeof prevLayer);
		prevW = w; prevH = h; gbPrev = gbNow; dupRun = 0; primed = gbRunning;
		return;
	}

	// GB frames elapsed in THIS SNES frame (gbNow and gbPrev both sampled here,
	// so the counter's phase offset cancels): 0/1 under SGB2/DMG, occasionally 2
	// under SGB1 (the dropped frame). Measured per SNES frame — not since the
	// last distinct composite — so a long static stretch can't masquerade as a
	// skip when motion resumes.
	const uint32 gbDelta = gbNow - gbPrev;
	gbPrev = gbNow;

	// Duplicate detection: is the freshly composited image identical to the
	// previous distinct one? (Assumes the surrounding border/HUD is static
	// frame-to-frame, which holds for the flicker games this targets.)
	bool identical = true;
	for (uint32 y = 0; y < h && identical; y++)
	{
		const uint16 *line = GFX.Screen + y * pitch;
		const uint16 *p    = prev + y * w;
		for (uint32 x = 0; x < w; x++)
			if (line[x] != p[x]) { identical = false; break; }
	}

	if (identical)
	{
		// A lone duplicate is the GB<->SNES refresh beat re-showing a flicker
		// frame: re-present the last blended frame so the flicker stays
		// cancelled. But once the picture has held still for a couple of frames
		// it is genuinely static (a game title/menu, or a scene that has
		// settled), not a flicker phase — continuing to show the stale blend
		// freezes a "ghost" of whatever preceded it (e.g. doubled title text).
		// So converge to the raw still image, matching the crisp look of
		// blend-off on static screens.
		if (++dupRun >= 2)
		{
			for (uint32 y = 0; y < h; y++)
			{
				const uint16 *line = GFX.Screen + y * pitch;
				uint16 *p = prev + y * w, *o = lastout + y * w;
				for (uint32 x = 0; x < w; x++)
					p[x] = o[x] = line[x];
			}
			if (curLayer) memcpy(prevLayer, curLayer, sizeof prevLayer);
		}
		else
		{
			for (uint32 y = 0; y < h; y++)
			{
				uint16 *line = GFX.Screen + y * pitch;
				const uint16 *o = lastout + y * w;
				for (uint32 x = 0; x < w; x++)
					line[x] = o[x];
			}
		}
		return;
	}

	// First changed frame after the picture was static (e.g. game title -> play,
	// or a scene cut): don't cross-fade the new content with the stale still
	// image — present it raw and start a fresh pairing. dupRun still holds the
	// just-ended static run here; gameplay/flicker never reach 2 consecutive
	// identical frames, so this only fires leaving a genuinely static screen.
	const bool wasStatic = dupRun >= 2;
	dupRun = 0;
	if (wasStatic)
	{
		for (uint32 y = 0; y < h; y++)
		{
			const uint16 *line = GFX.Screen + y * pitch;
			uint16 *p = prev + y * w, *o = lastout + y * w;
			for (uint32 x = 0; x < w; x++)
				p[x] = o[x] = line[x];
		}
		if (curLayer) memcpy(prevLayer, curLayer, sizeof prevLayer);
		return;
	}

	// Skip: a GB frame was dropped, so the current image is the same flicker
	// phase as our pair partner. Blending would not cancel — hold the last good
	// frame and adopt the current image as the next partner to realign phase.
	if (gbDelta >= 2)
	{
		for (uint32 y = 0; y < h; y++)
		{
			uint16 *line = GFX.Screen + y * pitch;
			uint16 *p = prev + y * w;
			const uint16 *o = lastout + y * w;
			for (uint32 x = 0; x < w; x++)
			{
				p[x]    = line[x];
				line[x] = o[x];
			}
		}
		if (curLayer) memcpy(prevLayer, curLayer, sizeof prevLayer);
		return;
	}

	// Normal distinct frame: blend.
	for (uint32 y = 0; y < h; y++)
	{
		uint16 *line = GFX.Screen + y * pitch;
		uint16 *p = prev + y * w, *o = lastout + y * w;

		// Per-row layer pointers (only the GB picture rows carry a layer map;
		// the surrounding border is treated as background).
		const bool   yIn = useLayer && y >= gbY && y < gbY + GB_BLEND_H;
		const uint8 *clr = yIn ? curLayer  + (y - gbY) * GB_BLEND_W : NULL;
		const uint8 *plr = yIn ? prevLayer + (y - gbY) * GB_BLEND_W : NULL;

		for (uint32 x = 0; x < w; x++)
		{
			const uint16 cur = line[x];

			// Decide whether THIS pixel's layer is selected for blending.
			bool blendPixel = true;
			if (useLayer)
			{
				uint8 cl = 0, pl = 0;   // border defaults to background (0)
				if (yIn && x >= gbX && x < gbX + GB_BLEND_W)
				{
					const uint32 gi = x - gbX;
					cl = clr[gi];
					pl = plr[gi];
				}
				if (layerSel == GB_BLEND_LAYER_SPRITES)
					blendPixel = ((cl & GB_PIXEL_LAYER) == GB_PIXEL_OBJ ||
					              (pl & GB_PIXEL_LAYER) == GB_PIXEL_OBJ);  // OBJ in either frame
				else
				{
					const uint8 want = (layerSel == GB_BLEND_LAYER_WINDOW) ? GB_PIXEL_WINDOW : GB_PIXEL_BG;
					blendPixel = ((cl & GB_PIXEL_LAYER) == want &&
					              (pl & GB_PIXEL_LAYER) == want);  // that layer in both frames
				}
			}

			if (blendPixel)
			{
				uint32 rc, gc, bc, ra, ga, ba;
				DECOMPOSE_PIXEL(cur,  rc, gc, bc);
				if (mode == GB_BLEND_LCD)
				{
					DECOMPOSE_PIXEL(o[x], ra, ga, ba);   // accumulator
					const uint16 out = (uint16) BUILD_PIXEL((rc * 3 + ra * 5) >> 3,
					                                        (gc * 3 + ga * 5) >> 3,
					                                        (bc * 3 + ba * 5) >> 3);
					line[x] = out;
					o[x]    = out;
				}
				else
				{
					DECOMPOSE_PIXEL(p[x], ra, ga, ba);   // previous distinct frame
					const uint16 out = (uint16) BUILD_PIXEL((rc + ra) >> 1,
					                                        (gc + ga) >> 1,
					                                        (bc + ba) >> 1);
					line[x] = out;
					o[x]    = out;
				}
			}
			else
			{
				// Excluded layer: leave the raw pixel (line[x] is already cur)
				// and resync the accumulator so it carries no stale ghost.
				o[x] = cur;
			}
			p[x] = cur;
		}
	}
	if (curLayer) memcpy(prevLayer, curLayer, sizeof prevLayer);
}

void S9xEndScreenRefresh (void)
{
	if (IPPU.RenderThisFrame)
	{
		FLUSH_REDRAW();
		if (LayerCapture.On)
			FinishLayerCapture();

		// SGB BIOS-mode custom-border overlay. FLUSH_REDRAW above
		// finalized the SNES PPU output (including the SGB2 BIOS's
		// default device-frame border) into GFX.Screen. If the loaded
		// GB game uploaded a custom border via PCT_TRN/CHR_TRN — which
		// our packet decoder captures even in BIOS mode — replace the
		// outer ring with the captured border. Runs BEFORE
		// S9xDisplayMessages so the snes9x OSD still draws on top.
		// No-op until both halves of CHR_TRN + PCT_TRN have arrived.
		if (Settings.SGB_BIOSModeActive)
		{
			S9xSGBOverlayBiosBorder(GFX.Screen, GFX.RealPPL);
			// Toggle Backdrop on hidden GB layers only; before the CGB pass,
			// which repaints the backdrop pixels this hands back.
			S9xSGBOverlayForcedBackdrop(GFX.Screen, GFX.RealPPL);
			// SGB+GBC hack: real CGB colour inside the BIOS's default frame.
			S9xSGBOverlayCgbScreen(GFX.Screen, GFX.RealPPL);
			// MASK_EN pane cover — the BIOS's own freeze doesn't
			// engage under our slaving (see Emulator::OverlayBiosMask).
			S9xSGBOverlayBiosMask(GFX.Screen, GFX.RealPPL);
			// Boot logo the user has no BIOS for: covered here, not suppressed,
			// so the ring still carries the cart's border payload.
			S9xSGBOverlayBootLogo(GFX.Screen, GFX.RealPPL);
		}

		// SFC-Box: the MB90082 superimposes its character plane on the
		// composite output — draw it over the finished SNES frame (and
		// over the black frames while the SNES sits in reset).
		if (Settings.SFCBox)
		{
			// The 12-dot OSD cells lose stroke columns when squeezed into
			// 8 SNES pixels; while the character plane is visible, double
			// a lores frame in place (as hires games do) so every cell
			// gets 16 output pixels and each dot column survives.
			if (S9xSFCBoxOSDHires() && IPPU.RenderedScreenWidth <= 256)
			{
				for (int y = 0; y < IPPU.RenderedScreenHeight; y++)
				{
					uint16	*line = GFX.Screen + y * GFX.RealPPL;
					for (int x = IPPU.RenderedScreenWidth - 1; x >= 0; x--)
						line[x * 2] = line[x * 2 + 1] = line[x];
				}
				IPPU.RenderedScreenWidth *= 2;
			}
			S9xSFCBoxRenderOSD(GFX.Screen, GFX.RealPPL, IPPU.RenderedScreenWidth, IPPU.RenderedScreenHeight);
		}

		// NSS: the M50458 superimposes the menu, the timer and the coin
		// prompts the same way, and over the blank frames while the game
		// sits in reset. Same doubling trick for its 12-dot cells.
		if (Settings.NSS)
		{
			if (S9xNSSOSDHires() && IPPU.RenderedScreenWidth <= 256)
			{
				for (int y = 0; y < IPPU.RenderedScreenHeight; y++)
				{
					uint16	*line = GFX.Screen + y * GFX.RealPPL;
					for (int x = IPPU.RenderedScreenWidth - 1; x >= 0; x--)
						line[x * 2] = line[x * 2 + 1] = line[x];
				}
				IPPU.RenderedScreenWidth *= 2;
			}
			S9xNSSRenderOSD(GFX.Screen, GFX.RealPPL, IPPU.RenderedScreenWidth, IPPU.RenderedScreenHeight);
		}

		S9xBlendGameBoyFrames();

		if (GFX.DoInterlace && S9xInterlaceField() == 0)
		{
			S9xControlEOF();
#ifdef LUA_SUPPORT
			if (!S9xLuaDeferPresent(true))
#endif
			S9xContinueUpdate(IPPU.RenderedScreenWidth, IPPU.RenderedScreenHeight);
		}
		else
		{
			if (IPPU.ColorsChanged)
			{
				uint32 saved = PPU.CGDATA[0];
				IPPU.ColorsChanged = FALSE;
				PPU.CGDATA[0] = saved;
			}

			S9xControlEOF();

			// Settings is shared: a link seat's own SNES must leave the request to the master.
			if (Settings.TakeScreenshot && !S9xSGBIsSeatMachine())
				S9xDoScreenshot(IPPU.RenderedScreenWidth, IPPU.RenderedScreenHeight);

#ifdef LUA_SUPPORT
			// Scripts draw on this frame once it's finished: S9xLuaFrameEnd shows it.
			if (!S9xLuaDeferPresent())
#endif
			{
				if (Settings.AutoDisplayMessages)
					S9xDisplayMessages(GFX.Screen, GFX.RealPPL, IPPU.RenderedScreenWidth, IPPU.RenderedScreenHeight, 1);

				S9xDeinitUpdate(IPPU.RenderedScreenWidth, IPPU.RenderedScreenHeight);
			}
		}
	}
	else
		S9xControlEOF();

	S9xUpdateCheatsInMemory ();

#ifdef DEBUGGER
	if (CPU.Flags & FRAME_ADVANCE_FLAG)
	{
		if (ICPU.FrameAdvanceCount)
		{
			ICPU.FrameAdvanceCount--;
			IPPU.RenderThisFrame = TRUE;
			IPPU.FrameSkip = 0;
		}
		else
		{
			CPU.Flags &= ~FRAME_ADVANCE_FLAG;
			CPU.Flags |= DEBUG_MODE_FLAG;
		}
	}
#endif

	if (S9xSGBTakeSramDirty())
		CPU.SRAMModified = TRUE;

	if (CPU.SRAMModified)
	{
		if (!CPU.AutoSaveTimer)
		{
			if (!(CPU.AutoSaveTimer = Settings.AutoSaveDelay * Memory.ROMFramesPerSecond))
				CPU.SRAMModified = FALSE;
		}
		else
		{
			if (!--CPU.AutoSaveTimer)
			{
				S9xAutoSaveSRAM();
				CPU.SRAMModified = FALSE;
			}
		}
	}
}

// The brightness and backdrop a line was rendered with, for a compositor that
// runs after the frame: by then INIDISP may already be force-blanked for
// VBlank and PPU.Brightness reads 0 (the SGB BIOS does exactly that).
int S9xGetBackdropStep (void)
{
	if (Settings.ForcedBackdropChecker)
		return 4;
	switch (Settings.ForcedBackdrop)
	{
		case 0xf81f:	return 1;
		case 0x07e0:	return 2;
		case 0x07ff:	return 3;
		default:		return 0;
	}
}

// The checker keeps a colour in ForcedBackdrop: under the SGB BIOS it marks the GB pane's colour 0.
void S9xSetBackdropStep (int step, bool announce)
{
	static const uint16	colours[S9X_BACKDROP_STEPS] = { 0, 0xf81f, 0x07e0, 0x07ff, 0xf81f };
	if (step < 0 || step >= S9X_BACKDROP_STEPS)
		step = 0;
	Settings.ForcedBackdrop = colours[step];
	Settings.ForcedBackdropChecker = step == 4;
	if (!announce)
		return;

	char	buf[64];
	if (step == 4)
		snprintf(buf, sizeof(buf), "Setting backdrop to checkerboard");
	else
		snprintf(buf, sizeof(buf), "Setting backdrop to 0x%04x", Settings.ForcedBackdrop);
	S9xSetInfoString(buf);
}

S9xBackdropCycle S9xDefaultBackdropCycle (void)
{
	S9xBackdropCycle	c;
	for (int i = 0; i < S9X_BACKDROP_STEPS; i++)
	{
		c.step[i] = i;
		c.on[i] = true;
	}
	return c;
}

bool S9xParseBackdropCycle (const char *p, S9xBackdropCycle &c)
{
	c = S9xDefaultBackdropCycle();
	if (!p)
		return false;
	S9xBackdropCycle	t = c;
	int	seen = 1;
	for (int i = 1; i < S9X_BACKDROP_STEPS; i++)
	{
		while (*p == ' ') p++;
		t.on[i] = *p != '-';
		if (*p == '-') p++;
		const int	step = *p++ - '0';
		if (step < 1 || step >= S9X_BACKDROP_STEPS || (seen & (1 << step)))
			return false;
		seen |= 1 << step;
		t.step[i] = step;
		while (*p == ' ') p++;
		if (*p != (i + 1 < S9X_BACKDROP_STEPS ? ',' : '\0'))
			return false;
		if (*p) p++;
	}
	c = t;
	return true;
}

void S9xFormatBackdropCycle (const S9xBackdropCycle &c, char *out, size_t size)
{
	size_t	n = 0;
	out[0] = 0;
	for (int i = 1; i < S9X_BACKDROP_STEPS && n < size; i++)
		n += snprintf(out + n, size - n, "%s%s%d", i > 1 ? "," : "", c.on[i] ? "" : "-", c.step[i]);
}

static S9xBackdropCycle	backdrop_cycle = S9xDefaultBackdropCycle();

void S9xSetBackdropCycle (const char *text)
{
	S9xParseBackdropCycle(text, backdrop_cycle);
}

// A step outside the cycle (picked from a menu) goes on from its row.
int S9xNextBackdropStep (int step)
{
	int	at = 0;
	for (int i = 0; i < S9X_BACKDROP_STEPS; i++)
		if (backdrop_cycle.step[i] == step)
			at = i;
	for (int k = 1; k <= S9X_BACKDROP_STEPS; k++)
	{
		const int	i = (at + k) % S9X_BACKDROP_STEPS;
		if (backdrop_cycle.on[i])
			return backdrop_cycle.step[i];
	}
	return 0;
}

bool S9xScreenHasTransparency (void)
{
	if (!Settings.ForcedBackdropChecker || !GFX.Screen)
		return false;
	if (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive)
		return S9xSGBScreenHasTransparency();
	return true;
}

// SNES: the backdrop is drawn last at depth 1, where no layer drew; a checker colour
// still there (no colour math, OSD) is a checker square.
bool S9xScreenTransparentAt (int x, int y)
{
	if (!S9xScreenHasTransparency())
		return false;
	if (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive)
		return S9xSGBScreenTransparentAt(x, y);
	const int	zy = GFX.DoInterlace ? (y & ~1) : y;	// both fields share the even rows' depth
	const uint16	pix = GFX.Screen[y * GFX.RealPPL + x];
	return GFX.ZBuffer[zy * GFX.RealPPL + x] == 1 &&
	       (pix == BUILD_PIXEL(31, 31, 31) || pix == BUILD_PIXEL(24, 24, 24));
}

void S9xGetLineRenderState (int line, uint8 &brightness, uint16 &backdrop)
{
	if (line < 0 || line >= 240)
	{
		brightness = PPU.Brightness;
		backdrop   = PPU.CGDATA[0];
		return;
	}
	brightness = line_brightness[line];
	backdrop   = line_backdrop[line];
}

void RenderLine (uint8 C)
{
	if (IPPU.RenderThisFrame)
	{
		if (C < 240)
		{
			line_brightness[C] = PPU.Brightness;
			line_windows[C][0] = Memory.FillRAM[0x2126];
			line_windows[C][1] = Memory.FillRAM[0x2127];
			line_windows[C][2] = Memory.FillRAM[0x2128];
			line_windows[C][3] = Memory.FillRAM[0x2129];
			line_backdrop[C]   = PPU.CGDATA[0];
		}

		LineData[C].BG[0].VOffset = PPU.BG[0].VOffset + 1;
		LineData[C].BG[0].HOffset = PPU.BG[0].HOffset;
		LineData[C].BG[1].VOffset = PPU.BG[1].VOffset + 1;
		LineData[C].BG[1].HOffset = PPU.BG[1].HOffset;

		if (PPU.BGMode == 7)
		{
			S9xPPULatchM7(PPU.M7HOFSLatch, PPU.M7HOFS, PPU.M7HOFSLatched);
			S9xPPULatchM7(PPU.M7VOFSLatch, PPU.M7VOFS, PPU.M7VOFSLatched);
			S9xPPULatchM7(PPU.CentreXLatch, PPU.CentreX, PPU.CentreXLatched);
			S9xPPULatchM7(PPU.CentreYLatch, PPU.CentreY, PPU.CentreYLatched);

			struct SLineMatrixData *p = &LineMatrixData[C];
			p->MatrixA = PPU.MatrixA;
			p->MatrixB = PPU.MatrixB;
			p->MatrixC = PPU.MatrixC;
			p->MatrixD = PPU.MatrixD;
			p->CentreX = PPU.CentreXLatch;
			p->CentreY = PPU.CentreYLatch;
			p->M7HOFS  = PPU.M7HOFSLatch;
			p->M7VOFS  = PPU.M7VOFSLatch;
		}
		else
		{
			LineData[C].BG[2].VOffset = PPU.BG[2].VOffset + 1;
			LineData[C].BG[2].HOffset = PPU.BG[2].HOffset;
			LineData[C].BG[3].VOffset = PPU.BG[3].VOffset + 1;
			LineData[C].BG[3].HOffset = PPU.BG[3].HOffset;
		}

		IPPU.CurrentLine = C + 1;
	}
	else
	{
		// if we're not rendering this frame, we still need to update this
		// XXX: Check ForceBlank? Or anything else?
		if (IPPU.OBJChanged)
			SetupOBJ();
		PPU.RangeTimeOver |= GFX.OBJLines[C].RTOFlags;
	}
}

// The layers in BGActive onto GFX.S / GFX.DB / GFX.Clip as set; without math, each pixel as it is.
static inline void DrawLayers (bool8 sub, bool8 math, uint8 BGActive, int D)
{
	if (BGActive & 0x10)
	{
		BG.TileAddress = PPU.OBJNameBase;
		BG.NameSelect = PPU.OBJNameSelect;
		BG.EnableMath = math && (Memory.FillRAM[0x2131] & 0x10);
		BG.StartPalette = 128;
		S9xSelectTileConverter(4, FALSE, sub, FALSE);
		S9xSelectTileRenderers(PPU.BGMode, sub, TRUE);
		DrawOBJS(D + 4);
	}

	BG.NameSelect = 0;
	S9xSelectTileRenderers(PPU.BGMode, sub, FALSE);

	#define DO_BG(n, pal, depth, hires, offset, Zh, Zl, voffoff) \
		if (BGActive & (1 << n)) \
		{ \
			BG.StartPalette = pal; \
			BG.EnableMath = math && (Memory.FillRAM[0x2131] & (1 << n)); \
			BG.TileSizeH = (!hires && PPU.BG[n].BGSize) ? 16 : 8; \
			BG.TileSizeV = (PPU.BG[n].BGSize) ? 16 : 8; \
			S9xSelectTileConverter(depth, hires, sub, PPU.BGMosaic[n]); \
			\
			if (offset) \
			{ \
				BG.OffsetSizeH = (!hires && PPU.BG[2].BGSize) ? 16 : 8; \
				BG.OffsetSizeV = (PPU.BG[2].BGSize) ? 16 : 8; \
				\
				if (PPU.BGMosaic[n] && (hires || PPU.Mosaic > 1)) \
					DrawBackgroundOffsetMosaic(n, D + Zh, D + Zl, voffoff); \
				else \
					DrawBackgroundOffset(n, D + Zh, D + Zl, voffoff); \
			} \
			else \
			{ \
				if (PPU.BGMosaic[n] && (hires || PPU.Mosaic > 1)) \
					DrawBackgroundMosaic(n, D + Zh, D + Zl); \
				else \
					DrawBackground(n, D + Zh, D + Zl); \
			} \
		}

	switch (PPU.BGMode)
	{
		case 0:
			DO_BG(0,  0, 2, FALSE, FALSE, 15, 11, 0);
			DO_BG(1, 32, 2, FALSE, FALSE, 14, 10, 0);
			DO_BG(2, 64, 2, FALSE, FALSE,  7,  3, 0);
			DO_BG(3, 96, 2, FALSE, FALSE,  6,  2, 0);
			break;

		case 1:
			DO_BG(0,  0, 4, FALSE, FALSE, 15, 11, 0);
			DO_BG(1,  0, 4, FALSE, FALSE, 14, 10, 0);
			DO_BG(2,  0, 2, FALSE, FALSE, (PPU.BG3Priority ? 17 : 7), 3, 0);
			break;

		case 2:
			DO_BG(0,  0, 4, FALSE, TRUE,  15,  7, 8);
			DO_BG(1,  0, 4, FALSE, TRUE,  11,  3, 8);
			break;

		case 3:
			DO_BG(0,  0, 8, FALSE, FALSE, 15,  7, 0);
			DO_BG(1,  0, 4, FALSE, FALSE, 11,  3, 0);
			break;

		case 4:
			DO_BG(0,  0, 8, FALSE, TRUE,  15,  7, 0);
			DO_BG(1,  0, 2, FALSE, TRUE,  11,  3, 0);
			break;

		case 5:
			DO_BG(0,  0, 4, TRUE,  FALSE, 15,  7, 0);
			DO_BG(1,  0, 2, TRUE,  FALSE, 11,  3, 0);
			break;

		case 6:
			DO_BG(0,  0, 4, TRUE,  TRUE,  15,  7, 8);
			break;

		case 7:
			if (BGActive & 0x01)
			{
				BG.EnableMath = math && (Memory.FillRAM[0x2131] & 1);
				DrawBackgroundMode7(0, GFX.DrawMode7BG1Math, GFX.DrawMode7BG1Nomath, D);
			}

			if ((Memory.FillRAM[0x2133] & 0x40) && (BGActive & 0x02))
			{
				BG.EnableMath = math && (Memory.FillRAM[0x2131] & 2);
				DrawBackgroundMode7(1, GFX.DrawMode7BG2Math, GFX.DrawMode7BG2Nomath, D);
			}

			break;
	}

	#undef DO_BG
}

static inline void RenderScreen (bool8 sub)
{
	uint8	BGActive;
	int		D;

	if (!sub)
	{
		GFX.S = GFX.Screen;
		if (GFX.DoInterlace && S9xInterlaceField())
			GFX.S += GFX.RealPPL;
		GFX.DB = GFX.ZBuffer;
		GFX.Clip = IPPU.Clip[0];
		BGActive = Memory.FillRAM[0x212c] & ~Settings.BG_Forced & ~WideDisabledLayers();
		D = 32;
	}
	else
	{
		GFX.S = GFX.SubScreen;
		GFX.DB = GFX.SubZBuffer;
		GFX.Clip = IPPU.Clip[1];
		BGActive = Memory.FillRAM[0x212d] & ~Settings.BG_Forced & ~WideDisabledLayers();
		D = (Memory.FillRAM[0x2130] & 2) << 4; // 'do math' depth flag
	}

	DrawLayers(sub, !sub, BGActive, D);

	BG.EnableMath = !sub && (Memory.FillRAM[0x2131] & 0x20);

	DrawBackdrop();
}

// ------------------------------------------------------------ 3D View's layers

struct SLayerCapture	LayerCapture;
static uint8			*NoSubDepth = NULL;   // a sub screen with nothing drawn: the backdrop's math meets the fixed colour

static void FreeLayerCapture (void)
{
	for (int l = 0; l < S9X_LAYER_COUNT; l++)
	{
		free(LayerCapture.Pixels[l]);
		free(LayerCapture.Depth[l]);
		LayerCapture.Pixels[l] = NULL;
		LayerCapture.Depth[l] = NULL;
	}
	free(NoSubDepth);
	NoSubDepth = NULL;
	LayerCapture.On = LayerCapture.Valid = FALSE;
}

bool8 S9xSetLayerCapture (bool8 on)
{
	if (!on)
	{
		FreeLayerCapture();
		return (TRUE);
	}
	if (LayerCapture.On)
		return (TRUE);

	for (int l = 0; l < S9X_LAYER_COUNT; l++)
	{
		LayerCapture.Pixels[l] = (uint16 *) calloc(GFX.ScreenSize, sizeof(uint16));
		LayerCapture.Depth[l]  = (uint8 *)  calloc(GFX.ScreenSize, 1);
		if (!LayerCapture.Pixels[l] || !LayerCapture.Depth[l])
		{
			FreeLayerCapture();
			return (FALSE);
		}
	}
	NoSubDepth = (uint8 *) calloc(GFX.ScreenSize, 1);
	if (!NoSubDepth)
	{
		FreeLayerCapture();
		return (FALSE);
	}
	LayerCapture.Drawn = LayerCapture.Dirty = LayerCapture.Shown = 0;
	LayerCapture.Rendering = LayerCapture.Valid = FALSE;
	memset(LayerCapture.Recent, 0, sizeof(LayerCapture.Recent));
	LayerCapture.On = TRUE;
	return (TRUE);
}

static void StartLayerCapture (void)
{
	for (int l = 0; l < S9X_LAYER_COUNT; l++)   // a layer that drew nothing has nothing to clear
		if (LayerCapture.Dirty & (1 << l))
			memset(LayerCapture.Depth[l], 0, GFX.ScreenSize);
	LayerCapture.Dirty = LayerCapture.Drawn = 0;
	LayerCapture.Rendering = FALSE;
}

// Line y's BG tile grid, for depth by tile: its scroll and Mode 7 matrix as the line began
// (LineData, LineMatrixData), the rest as the PPU stands now.
static void NoteTileGrid (uint32 y)
{
	const bool kept = y < 240;
	for (int bg = 0; bg < 4; bg++)
	{
		LayerCapture.HOfs[bg][y] = kept ? LineData[y].BG[bg].HOffset : PPU.BG[bg].HOffset;
		LayerCapture.VOfs[bg][y] = kept ? (uint16) (LineData[y].BG[bg].VOffset - 1) : PPU.BG[bg].VOffset;
		LayerCapture.BigTiles[bg][y] = PPU.BG[bg].BGSize;
		LayerCapture.SCBase[bg][y] = PPU.BG[bg].SCBase;
		LayerCapture.NameBase[bg][y] = PPU.BG[bg].NameBase;
		LayerCapture.SCSize[bg][y] = (uint8) PPU.BG[bg].SCSize;
	}
	LayerCapture.Mode[y] = PPU.BGMode;
	LayerCapture.MainOn[y] = Memory.FillRAM[0x212c];
	LayerCapture.SubOn[y] = Memory.FillRAM[0x212d];
	LayerCapture.MathCtl[y] = Memory.FillRAM[0x2130];
	LayerCapture.MathSel[y] = Memory.FillRAM[0x2131];
	LayerCapture.M7A[y] = kept ? LineMatrixData[y].MatrixA : PPU.MatrixA;
	LayerCapture.M7C[y] = kept ? LineMatrixData[y].MatrixC : PPU.MatrixC;
}

// The lines just drawn, again one layer at a time: main or sub screen, each with its own windows.
static void CaptureLayers (void)
{
	const uint8		onMain = Memory.FillRAM[0x212c], onSub = Memory.FillRAM[0x212d];
	const uint8		active = (onMain | onSub) & ~Settings.BG_Forced & ~WideDisabledLayers();
	const uint32	field = (GFX.DoInterlace && S9xInterlaceField()) ? GFX.RealPPL : 0;

	for (uint32 y = GFX.StartY; y <= GFX.EndY && y <= SNES_HEIGHT_EXTENDED; y++)   // these lines' tile grid
		NoteTileGrid(y);

	LayerCapture.Rendering = TRUE;
	for (int l = 0; l < S9X_LAYER_COUNT; l++)
	{
		const uint8	bit = 1 << l;   // BG1-4, OBJ and the backdrop: $212c's bits, then the colour window's
		if (l != S9X_LAYER_BACKDROP && !(active & bit))
			continue;
		GFX.S = LayerCapture.Pixels[l] + field;
		GFX.DB = LayerCapture.Depth[l];
		GFX.Clip = IPPU.Clip[(l == S9X_LAYER_BACKDROP || (onMain & bit)) ? 0 : 1];
		if (l == S9X_LAYER_BACKDROP)
		{
			// As it shows where no sub-screen layer is drawn: with its colour math on the fixed
			// colour (Yoshi's Island's sky: a black backdrop plus a fixed colour gradient).
			S9xSelectTileRenderers(PPU.BGMode, FALSE, FALSE);
			BG.EnableMath = !(PPU.BGMode == 5 || PPU.BGMode == 6 || IPPU.PseudoHires) && (Memory.FillRAM[0x2131] & 0x20);
			uint8	*subDepth = GFX.SubZBuffer;
			GFX.SubZBuffer = NoSubDepth;
			DrawBackdrop();
			GFX.SubZBuffer = subDepth;
		}
		else
			DrawLayers(FALSE, FALSE, bit, 32);
		LayerCapture.Drawn |= bit;
	}
	LayerCapture.Dirty |= LayerCapture.Drawn;
}

// The layer that drew a main-screen pixel at depth z (the depths above), in the BG mode on screen.
static int LayerOfDepth (uint8 z)
{
	static const uint8	depths[8][4][2] = {   // BG1-4's high and low priority
		{ { 15, 11 }, { 14, 10 }, { 7, 3 }, { 6, 2 } }, { { 15, 11 }, { 14, 10 }, { 7, 3 }, { 0, 0 } },
		{ { 15,  7 }, { 11,  3 }, { 0, 0 }, { 0, 0 } }, { { 15,  7 }, { 11,  3 }, { 0, 0 }, { 0, 0 } },
		{ { 15,  7 }, { 11,  3 }, { 0, 0 }, { 0, 0 } }, { { 15,  7 }, { 11,  3 }, { 0, 0 }, { 0, 0 } },
		{ { 15,  7 }, {  0,  0 }, { 0, 0 }, { 0, 0 } }, { {  7,  7 }, { 11,  3 }, { 0, 0 }, { 0, 0 } } };

	if (z == 1)
		return (S9X_LAYER_BACKDROP);
	const int	rel = z - 32;
	if (rel == 4 || rel == 8 || rel == 12 || rel == 16)
		return (S9X_LAYER_OBJ);
	for (int bg = 0; bg < 4; bg++)
	{
		int	hi = depths[PPU.BGMode & 7][bg][0];
		if (PPU.BGMode == 1 && bg == 2 && PPU.BG3Priority)
			hi = 17;
		if (hi && (rel == hi || rel == depths[PPU.BGMode & 7][bg][1]))
			return (bg);
	}
	return (-1);
}

void S9xCaptureLayersStill (void)
{
	// The Game Boy core draws its own picture: no S-PPU layers to take.
	if (!LayerCapture.On || Settings.StopEmulation || (Settings.SuperGameBoy && !Settings.SGB_BIOSModeActive) ||
	    IPPU.RenderedScreenWidth <= 0 || IPPU.RenderedScreenHeight <= 0)
		return;

	// Paused, the next frame drawn in place has every layer whole, also where another covers it.
	if ((Settings.Paused || Settings.ForcedPause) && S9xRedrawFrameInPlace() && LayerCapture.Valid)
		return;

	// Otherwise taken from the finished frame, with holes where a layer was covered, but each
	// line as it was drawn (its layers drawn again would have the registers as they stand now):
	// the main screen's pixels onto the planes their depths name, the sub screen's (blended in
	// by colour math) onto theirs, and each line's backdrop.
	SLayerCapture	&c = LayerCapture;
	const int		width = IPPU.RenderedScreenWidth;
	const int		height = IPPU.DoubleHeightPixels ? IPPU.RenderedScreenHeight >> 1 : IPPU.RenderedScreenHeight;
	const uint32	field = (GFX.DoInterlace && S9xInterlaceField()) ? GFX.RealPPL : 0;
	auto			put = [&c, field](int l, uint32 off, uint8 z, uint16 colour) {
		c.Pixels[l][off + field] = colour;
		c.Depth[l][off] = z;
		c.Drawn |= 1 << l;
	};

	// The backdrop where the screen shows it bare (no sub-screen layer blended in): with its colour
	// math. Under the layers, the last bare colour to its left (the line's first), or a line above's.
	const bool		hires = PPU.BGMode == 5 || PPU.BGMode == 6 || IPPU.PseudoHires;
	int				lastBare = -1;

	StartLayerCapture();
	for (int y = 0; y < height; y++)
	{
		if (y <= SNES_HEIGHT_EXTENDED)   // each line's grid, from what the lines kept as they began
			NoteTileGrid(y);
		const uint16	b = y < 240 ? line_backdrop[y] : PPU.CGDATA[0];
		uint8			rr = IPPU.XB[b & 0x1f], gg = IPPU.XB[(b >> 5) & 0x1f], bb = IPPU.XB[(b >> 10) & 0x1f];
		S9xApplyColorAdjustments(rr, gg, bb, 0x1f);
		uint16			backdrop = BUILD_PIXEL(rr, gg, bb);
		const bool		math = !hires && ((y <= SNES_HEIGHT_EXTENDED ? c.MathSel[y] : Memory.FillRAM[0x2131]) & 0x20);
		auto			bare = [math](uint32 off) { return math && GFX.ZBuffer[off] == 1 && GFX.SubZBuffer[off] <= 1; };
		int				first = 0;
		while (first < width && !bare(y * GFX.PPL + first))
			first++;
		if (first < width)
			lastBare = backdrop = GFX.Screen[y * GFX.PPL + first + field];
		else if (math && lastBare >= 0)
			backdrop = (uint16) lastBare;

		for (int x = 0; x < width; x++)
		{
			const uint32	off = y * GFX.PPL + x;
			const uint8		zm = GFX.ZBuffer[off];
			if (!zm)   // a blanked line
				continue;
			if (bare(off))
				backdrop = GFX.Screen[off + field];
			put(S9X_LAYER_BACKDROP, off, 1, backdrop);
			const int	lm = LayerOfDepth(zm);
			if (lm >= 0 && lm != S9X_LAYER_BACKDROP)
				put(lm, off, zm, GFX.Screen[off + field]);
			uint8		zs = GFX.SubZBuffer[off];   // cleared each frame: only this frame's
			if (zs > 1 && zs < 32)
				zs += 32;   // drawn without the math flag's depth step
			const int	ls = LayerOfDepth(zs);
			if (ls >= 0 && ls != S9X_LAYER_BACKDROP && ls != lm)
				put(ls, off, zs, GFX.SubScreen[off]);
		}
	}
	c.Dirty |= c.Drawn;
	c.Rendering = TRUE;
	FinishLayerCapture();
}

static void FinishLayerCapture (void)
{
	SLayerCapture	&c = LayerCapture;

	c.Valid   = c.Rendering;
	c.Width   = IPPU.RenderedScreenWidth;
	c.Height  = IPPU.DoubleHeightPixels ? IPPU.RenderedScreenHeight >> 1 : IPPU.RenderedScreenHeight;
	c.Columns = IPPU.DoubleWidthPixels ? c.Width >> 1 : c.Width;
	c.PPL     = GFX.PPL;
	c.Field   = (GFX.DoInterlace && S9xInterlaceField()) ? GFX.RealPPL : 0;
	c.Serial++;
	if (!c.Drawn)   // a wholly blanked frame keeps the planes, empty, so fades don't flash them
		return;
	c.Shown = c.Drawn;

	// The depths each layer drew at are its planes; one not drawn at again stays two seconds,
	// so the stack doesn't shift as sprites of one priority come and go.
	for (int l = 0; l < S9X_LAYER_COUNT; l++)
	{
		uint8	seen[64] = {};
		if (c.Drawn & (1 << l))
			for (int y = 0; y < c.Height; y++)
			{
				const uint8	*z = c.Depth[l] + y * c.PPL;
				for (int x = 0; x < c.Width; x++)
					seen[z[x] & 63] = 1;
			}
		for (int z = 1; z < 64; z++)
			if (seen[z])
				c.Recent[l][z] = 120;
			else if (c.Recent[l][z])
				c.Recent[l][z]--;
	}
}

void S9xUpdateScreen (void)
{
	if (IPPU.OBJChanged || IPPU.InterlaceOBJ)
		SetupOBJ();

	// XXX: Check ForceBlank? Or anything else?
	PPU.RangeTimeOver |= GFX.OBJLines[GFX.EndY].RTOFlags;

	GFX.StartY = IPPU.PreviousLine;
	if ((GFX.EndY = IPPU.CurrentLine - 1) >= PPU.ScreenHeight)
		GFX.EndY = PPU.ScreenHeight - 1;

	if (!PPU.ForcedBlanking)
	{
		// If force blank, may as well completely skip all this. We only did
		// the OBJ because (AFAWK) the RTO flags are updated even during force-blank.

		if (PPU.RecomputeClipWindows)
		{
			S9xComputeClipWindows();
			PPU.RecomputeClipWindows = FALSE;
		}

		if (raster_span_count)
			RestrictClipWindows();

		if (!IPPU.DoubleWidthPixels && (PPU.BGMode == 5 || PPU.BGMode == 6 || IPPU.PseudoHires || IPPU.Interlace))
		{
			// Have to back out of the regular speed hack
			const int	width = S9xWideWidth();

			for (uint32 y = 0; y < GFX.StartY; y++)
			{
				uint16	*p = GFX.Screen + y * GFX.PPL + (width - 1);
				uint16	*q = GFX.Screen + y * GFX.PPL + (width - 1) * 2;

				for (int x = width - 1; x >= 0; x--, p--, q -= 2)
					*q = *(q + 1) = *p;
			}

			if (LayerCapture.On)   // 3D View's layers widen with it
				for (int l = 0; l < S9X_LAYER_COUNT; l++)
					for (uint32 y = 0; y < GFX.StartY; y++)
					{
						uint16	*p = LayerCapture.Pixels[l] + y * GFX.PPL;
						uint8	*z = LayerCapture.Depth[l] + y * GFX.PPL;
						for (int x = width - 1; x >= 0; x--)
						{
							p[x * 2] = p[x * 2 + 1] = p[x];
							z[x * 2] = z[x * 2 + 1] = z[x];
						}
					}

			IPPU.DoubleWidthPixels = TRUE;
			IPPU.RenderedScreenWidth = width << 1;
		}

		if (!IPPU.DoubleHeightPixels && IPPU.Interlace)
		{
			IPPU.DoubleHeightPixels = TRUE;
			IPPU.RenderedScreenHeight = PPU.ScreenHeight << 1;
			GFX.PPL = GFX.RealPPL << 1;
			GFX.DoInterlace = 2;

			for (int32 y = (int32) GFX.StartY - 2; y >= 0; y--)
				memmove(GFX.Screen + (y + 1) * GFX.PPL, GFX.Screen + y * GFX.RealPPL, GFX.PPL * sizeof(uint16));

			if (LayerCapture.On)   // 3D View reads line y at y * PPL now
				for (int l = 0; l < S9X_LAYER_COUNT; l++)
					for (int32 y = (int32) GFX.StartY - 1; y > 0; y--)
					{
						memmove(LayerCapture.Pixels[l] + y * GFX.PPL, LayerCapture.Pixels[l] + y * GFX.RealPPL, GFX.RealPPL * sizeof(uint16));
						memmove(LayerCapture.Depth[l] + y * GFX.PPL, LayerCapture.Depth[l] + y * GFX.RealPPL, GFX.RealPPL);
					}
		}

		if ((Memory.FillRAM[0x2130] & 0x30) != 0x30 && (Memory.FillRAM[0x2131] & 0x3f))
			GFX.FixedColour = BUILD_PIXEL(IPPU.XB[PPU.FixedColourRed], IPPU.XB[PPU.FixedColourGreen], IPPU.XB[PPU.FixedColourBlue]);

		if (PPU.BGMode == 5 || PPU.BGMode == 6 || IPPU.PseudoHires ||
			((Memory.FillRAM[0x2130] & 0x30) != 0x30 && (Memory.FillRAM[0x2130] & 2) && (Memory.FillRAM[0x2131] & 0x3f) && (Memory.FillRAM[0x212d] & 0x1f)))
			// If hires (Mode 5/6 or pseudo-hires) or math is to be done
			// involving the subscreen, then we need to render the subscreen...
			RenderScreen(TRUE);

		RenderScreen(FALSE);

		if (LayerCapture.On)
			CaptureLayers();
	}
	else
	{
		if (LayerCapture.On)
			LayerCapture.Rendering = TRUE;   // a blanked line leaves 3D View's layers empty there
		const uint16	black = BUILD_PIXEL(0, 0, 0);

		GFX.S = GFX.Screen + GFX.StartY * GFX.PPL;
		if (GFX.DoInterlace && S9xInterlaceField())
			GFX.S += GFX.RealPPL;

		for (uint32 l = GFX.StartY; l <= GFX.EndY; l++, GFX.S += GFX.PPL)
			for (int x = 0; x < IPPU.RenderedScreenWidth; x++)
				GFX.S[x] = black;
	}

	IPPU.PreviousLine = IPPU.CurrentLine;
}

static void SetupOBJ (void)
{
	int	SmallWidth, SmallHeight, LargeWidth, LargeHeight;

	switch (PPU.OBJSizeSelect)
	{
		case 0:
			SmallWidth = SmallHeight = 8;
			LargeWidth = LargeHeight = 16;
			break;

		case 1:
			SmallWidth = SmallHeight = 8;
			LargeWidth = LargeHeight = 32;
			break;

		case 2:
			SmallWidth = SmallHeight = 8;
			LargeWidth = LargeHeight = 64;
			break;

		case 3:
			SmallWidth = SmallHeight = 16;
			LargeWidth = LargeHeight = 32;
			break;

		case 4:
			SmallWidth = SmallHeight = 16;
			LargeWidth = LargeHeight = 64;
			break;

		case 5:
		default:
			SmallWidth = SmallHeight = 32;
			LargeWidth = LargeHeight = 64;
			break;

		case 6:
			SmallWidth = 16; SmallHeight = 32;
			LargeWidth = 32; LargeHeight = 64;
			break;

		case 7:
			SmallWidth = 16; SmallHeight = 32;
			LargeWidth = LargeHeight = 32;
			break;
	}

	int	inc = IPPU.InterlaceOBJ ? 2 : 1;

	int startline = (IPPU.InterlaceOBJ && S9xInterlaceField()) ? 1 : 0;

	// OK, we have three cases here. Either there's no priority, priority is
	// normal FirstSprite, or priority is FirstSprite+Y. The first two are
	// easy, the last is somewhat more ... interesting. So we split them up.

	int		Height;
	uint8	S;
	int sprite_limit = (Settings.MaxSpriteTilesPerLine == 128) ? 128 : 32;

	if (!PPU.OAMPriorityRotation || !(PPU.OAMFlip & PPU.OAMAddr & 1)) // normal case
	{
		uint8	LineOBJ[SNES_HEIGHT_EXTENDED];
		memset(LineOBJ, 0, sizeof(LineOBJ));

		for (int i = 0; i < SNES_HEIGHT_EXTENDED; i++)
		{
			GFX.OBJLines[i].RTOFlags = 0;
			GFX.OBJLines[i].Tiles = Settings.MaxSpriteTilesPerLine;
			for (int j = 0; j < sprite_limit; j++)
				GFX.OBJLines[i].OBJ[j].Sprite = -1;
		}

		uint8	FirstSprite = PPU.FirstSprite;
		S = FirstSprite;

		do
		{
			if (PPU.OBJ[S].Size)
			{
				GFX.OBJWidths[S] = LargeWidth;
				Height = LargeHeight;
			}
			else
			{
				GFX.OBJWidths[S] = SmallWidth;
				Height = SmallHeight;
			}

			const int	wl = -IPPU.WideExtent;
			const int	wr = SNES_WIDTH + IPPU.WideExtent;

			int	HPos = PPU.OBJ[S].HPos;
			if (IPPU.WideExtent)
				HPos = WideOBJHPos(HPos);
			else
			if (HPos == -256)
				HPos = 0;

			if (HPos + GFX.OBJWidths[S] > wl && HPos <= wr &&
				!WideOBJUnseen(PPU.OBJ[S].HPos, GFX.OBJWidths[S]))
			{
				if (HPos < wl)
					GFX.OBJVisibleTiles[S] = (GFX.OBJWidths[S] + (HPos - wl) + 7) >> 3;
				else if (HPos + GFX.OBJWidths[S] > wr - 1)
					GFX.OBJVisibleTiles[S] = (wr - HPos + 7) >> 3;
				else
					GFX.OBJVisibleTiles[S] = GFX.OBJWidths[S] >> 3;

				for (uint8 line = startline, Y = (uint8) (PPU.OBJ[S].VPos & 0xff); line < Height; Y++, line += inc)
				{
					if (Y >= SNES_HEIGHT_EXTENDED)
						continue;

					if (LineOBJ[Y] >= sprite_limit)
					{
						GFX.OBJLines[Y].RTOFlags |= 0x40;
						continue;
					}

					GFX.OBJLines[Y].Tiles -= GFX.OBJVisibleTiles[S];
					if (GFX.OBJLines[Y].Tiles < 0)
						GFX.OBJLines[Y].RTOFlags |= 0x80;

					GFX.OBJLines[Y].OBJ[LineOBJ[Y]].Sprite = S;
					if (PPU.OBJ[S].VFlip)
						// Yes, Width not Height. It so happens that the
						// sprites with H=2*W flip as two WxW sprites.
						GFX.OBJLines[Y].OBJ[LineOBJ[Y]].Line = line ^ (GFX.OBJWidths[S] - 1);
					else
						GFX.OBJLines[Y].OBJ[LineOBJ[Y]].Line = line;

					LineOBJ[Y]++;
				}
			}

			S = (S + 1) & 0x7f;
		} while (S != FirstSprite);

		for (int Y = 1; Y < SNES_HEIGHT_EXTENDED; Y++)
			GFX.OBJLines[Y].RTOFlags |= GFX.OBJLines[Y - 1].RTOFlags;
	}
	else // evil FirstSprite+Y case
	{
		// First, find out which sprites are on which lines
		uint8 OBJOnLine[SNES_HEIGHT_EXTENDED][128];
		// memset(OBJOnLine, 0, sizeof(OBJOnLine));
		/* Hold on here, that's a lot of bytes to initialise at once!
		 * So we only initialise them per line, as needed. [Neb]
		 * Bonus: We can quickly avoid looping if a line has no OBJs.
		 */
        bool8 AnyOBJOnLine[SNES_HEIGHT_EXTENDED];
        memset(AnyOBJOnLine, FALSE, sizeof(AnyOBJOnLine)); // better

		for (S = 0; S < 128; S++)
		{
			if (PPU.OBJ[S].Size)
			{
				GFX.OBJWidths[S] = LargeWidth;
				Height = LargeHeight;
			}
			else
			{
				GFX.OBJWidths[S] = SmallWidth;
				Height = SmallHeight;
			}

			const int	wl = -IPPU.WideExtent;
			const int	wr = SNES_WIDTH + IPPU.WideExtent;

			int	HPos = PPU.OBJ[S].HPos;
			if (IPPU.WideExtent)
				HPos = WideOBJHPos(HPos);
			else
			if (HPos == -256)
				HPos = 256;

			if (HPos + GFX.OBJWidths[S] > wl && HPos <= wr &&
				!WideOBJUnseen(PPU.OBJ[S].HPos, GFX.OBJWidths[S]))
			{
				if (HPos < wl)
					GFX.OBJVisibleTiles[S] = (GFX.OBJWidths[S] + (HPos - wl) + 7) >> 3;
				else if (HPos + GFX.OBJWidths[S] >= wr + 1)
					GFX.OBJVisibleTiles[S] = (wr + 1 - HPos + 7) >> 3;
				else
					GFX.OBJVisibleTiles[S] = GFX.OBJWidths[S] >> 3;

				for (uint8 line = startline, Y = (uint8) (PPU.OBJ[S].VPos & 0xff); line < Height; Y++, line += inc)
				{
					if (Y >= SNES_HEIGHT_EXTENDED)
						continue;

					if (!AnyOBJOnLine[Y]) {
						memset(OBJOnLine[Y], 0, sizeof(OBJOnLine[Y]));
						AnyOBJOnLine[Y] = TRUE;
					}

					if (PPU.OBJ[S].VFlip)
						// Yes, Width not Height. It so happens that the
						// sprites with H=2*W flip as two WxW sprites.
						OBJOnLine[Y][S] = (line ^ (GFX.OBJWidths[S] - 1)) | 0x80;
					else
						OBJOnLine[Y][S] = line | 0x80;
				}
			}
		}

		// Now go through and pull out those OBJ that are actually visible.
		int	j;
		for (int Y = 0; Y < SNES_HEIGHT_EXTENDED; Y++)
		{
			GFX.OBJLines[Y].RTOFlags = Y ? GFX.OBJLines[Y - 1].RTOFlags : 0;
			GFX.OBJLines[Y].Tiles = Settings.MaxSpriteTilesPerLine;

			uint8	FirstSprite = (PPU.FirstSprite + Y) & 0x7f;
			S = FirstSprite;
			j = 0;

			if (AnyOBJOnLine[Y])
			{
				do
				{
					if (OBJOnLine[Y][S])
					{
						if (j >= sprite_limit)
						{
							GFX.OBJLines[Y].RTOFlags |= 0x40;
							break;
						}

						GFX.OBJLines[Y].Tiles -= GFX.OBJVisibleTiles[S];
						if (GFX.OBJLines[Y].Tiles < 0)
							GFX.OBJLines[Y].RTOFlags |= 0x80;
						GFX.OBJLines[Y].OBJ[j].Sprite = S;
						GFX.OBJLines[Y].OBJ[j++].Line = OBJOnLine[Y][S] & ~0x80;
					}

					S = (S + 1) & 0x7f;
				} while (S != FirstSprite);
			}

			if (j < sprite_limit)
				GFX.OBJLines[Y].OBJ[j].Sprite = -1;
		}
	}

	IPPU.OBJChanged = FALSE;
}

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize ("no-tree-vrp")
#endif
static void DrawOBJS (int D)
{
	void (*DrawTile) (uint32, uint32, uint32, uint32) = NULL;
	void (*DrawClippedTile) (uint32, uint32, uint32, uint32, uint32, uint32) = NULL;

	int	PixWidth = IPPU.DoubleWidthPixels ? 2 : 1;
	BG.InterlaceLine = S9xInterlaceField() ? 8 : 0;
	GFX.Z1 = 2;
	int sprite_limit = (Settings.MaxSpriteTilesPerLine == 128) ? 128 : 32;

	for (uint32 Y = GFX.StartY, Offset = Y * GFX.PPL; Y <= GFX.EndY; Y++, Offset += GFX.PPL)
	{
		int	I = 0;
		int	tiles = GFX.OBJLines[Y].Tiles;

		for (int S = GFX.OBJLines[Y].OBJ[I].Sprite; S >= 0 && I < sprite_limit; S = GFX.OBJLines[Y].OBJ[++I].Sprite)
		{
			tiles += GFX.OBJVisibleTiles[S];
			if (tiles <= 0)
				continue;

			int	BaseTile = (((GFX.OBJLines[Y].OBJ[I].Line << 1) + (PPU.OBJ[S].Name & 0xf0)) & 0xf0) | (PPU.OBJ[S].Name & 0x100) | (PPU.OBJ[S].Palette << 10);
			int	TileX = PPU.OBJ[S].Name & 0x0f;
			int	TileLine = (GFX.OBJLines[Y].OBJ[I].Line & 7) * 8;
			int	TileInc = 1;

			if (PPU.OBJ[S].HFlip)
			{
				TileX = (TileX + (GFX.OBJWidths[S] >> 3) - 1) & 0x0f;
				BaseTile |= H_FLIP;
				TileInc = -1;
			}

			GFX.Z2 = D + PPU.OBJ[S].Priority * 4;

			int	DrawMode = 3;
			int	clip = 0, next_clip = -1000;

			// X counts in the SNES's own columns, the clip windows and the
			// buffer in the widened picture's; ext is the distance between
			// the two. Object clipping to the classic 256 ("clip" mode) is
			// the clip window's job, not this loop's.
			const int	ext = IPPU.WideExtent;
			const int	wl  = -ext;
			const int	wr  = SNES_WIDTH + ext;

			int	HStart = ext ? WideOBJHPos(PPU.OBJ[S].HPos) : PPU.OBJ[S].HPos;
			int	X = HStart;
			if (!ext && X == -256)
				X = 256;

			for (int t = tiles, O = Offset + (X + ext) * PixWidth; X <= wr && X < HStart + GFX.OBJWidths[S]; TileX = (TileX + TileInc) & 0x0f, X += 8, O += 8 * PixWidth)
			{
				if (X < wl - 7 || --t < 0 || X == wr)
					continue;

				const int	TileLeft = X + ext;

				for (int x = TileLeft; x < TileLeft + 8;)
				{
					if (x >= next_clip)
					{
						for (; clip < GFX.Clip[4].Count && GFX.Clip[4].Left[clip] <= x; clip++) ;
						if (clip == 0 || x >= GFX.Clip[4].Right[clip - 1])
						{
							DrawMode = 0;
							next_clip = ((clip < GFX.Clip[4].Count) ? GFX.Clip[4].Left[clip] : 1000);
						}
						else
						{
							DrawMode = GFX.Clip[4].DrawMode[clip - 1];
							next_clip = GFX.Clip[4].Right[clip - 1];
							GFX.ClipColors = !(DrawMode & 1);

							if (BG.EnableMath && (PPU.OBJ[S].Palette & 4) && (DrawMode & 2))
							{
								DrawTile = GFX.DrawTileMath;
								DrawClippedTile = GFX.DrawClippedTileMath;
							}
							else
							{
								DrawTile = GFX.DrawTileNomath;
								DrawClippedTile = GFX.DrawClippedTileNomath;
							}
						}
					}

					if (x == TileLeft && x + 8 < next_clip)
					{
						if (DrawMode)
							DrawTile(BaseTile | TileX, O, TileLine, 1);
						x += 8;
					}
					else
					{
						int	w = (next_clip <= TileLeft + 8) ? next_clip - x : TileLeft + 8 - x;
						if (DrawMode)
							DrawClippedTile(BaseTile | TileX, O, x - TileLeft, w, TileLine, 1);
						x += w;
					}
				}
			}
		}
	}
}
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif

static void DrawBackground (int bg, uint8 Zh, uint8 Zl)
{
	BG.TileAddress = PPU.BG[bg].NameBase << 1;

	uint32	Tile;
	uint16	*SC0, *SC1, *SC2, *SC3;

	SC0 = (uint16 *) &Memory.VRAM[PPU.BG[bg].SCBase << 1];
	SC1 = (PPU.BG[bg].SCSize & 1) ? SC0 + 1024 : SC0;
	if (SC1 >= (uint16 *) (Memory.VRAM + 0x10000))
		SC1 -= 0x8000;
	SC2 = (PPU.BG[bg].SCSize & 2) ? SC1 + 1024 : SC0;
	if (SC2 >= (uint16 *) (Memory.VRAM + 0x10000))
		SC2 -= 0x8000;
	SC3 = (PPU.BG[bg].SCSize & 1) ? SC2 + 1024 : SC2;
	if (SC3 >= (uint16 *) (Memory.VRAM + 0x10000))
		SC3 -= 0x8000;

	uint32	Lines;
	int		OffsetMask  = (BG.TileSizeH == 16) ? 0x3ff : 0x1ff;
	int		OffsetShift = (BG.TileSizeV == 16) ? 4 : 3;
	int		PixWidth = IPPU.DoubleWidthPixels ? 2 : 1;
	bool8	HiresInterlace = S9xInterlacedBGRows();

	void (*DrawTile) (uint32, uint32, uint32, uint32);
	void (*DrawClippedTile) (uint32, uint32, uint32, uint32, uint32, uint32);

	for (int clip = 0; clip < GFX.Clip[bg].Count; clip++)
	{
		GFX.ClipColors = !(GFX.Clip[bg].DrawMode[clip] & 1);

		if (BG.EnableMath && (GFX.Clip[bg].DrawMode[clip] & 2))
		{
			DrawTile = GFX.DrawTileMath;
			DrawClippedTile = GFX.DrawClippedTileMath;
		}
		else
		{
			DrawTile = GFX.DrawTileNomath;
			DrawClippedTile = GFX.DrawClippedTileNomath;
		}

		for (uint32 Y = GFX.StartY; Y <= GFX.EndY; Y += Lines)
		{
			uint32	Y2 = HiresInterlace ? Y * 2 + S9xInterlaceField() : Y;
			uint32	VOffset = LineData[Y].BG[bg].VOffset + (HiresInterlace ? 1 : 0);
			uint32	HOffset = LineData[Y].BG[bg].HOffset;
			int		VirtAlign = ((Y2 + VOffset) & 7) >> (HiresInterlace ? 1 : 0);

			for (Lines = 1; Lines < GFX.LinesPerTile - VirtAlign; Lines++)
			{
				if ((VOffset != LineData[Y + Lines].BG[bg].VOffset) || (HOffset != LineData[Y + Lines].BG[bg].HOffset))
					break;
				if (WideSpanBreaks(bg, Y, Y + Lines))
					break;
			}

			if (Y + Lines > GFX.EndY)
				Lines = GFX.EndY - Y + 1;

			VirtAlign <<= 3;

			uint32	t1, t2;
			uint32	TilemapRow = (VOffset + Y2) >> OffsetShift;
			BG.InterlaceLine = ((VOffset + Y2) & 1) << 3;

			if ((VOffset + Y2) & 8)
			{
				t1 = 16;
				t2 = 0;
			}
			else
			{
				t1 = 0;
				t2 = 16;
			}

			uint16	*b1, *b2;

			if (TilemapRow & 0x20)
			{
				b1 = SC2;
				b2 = SC3;
			}
			else
			{
				b1 = SC0;
				b2 = SC1;
			}

			b1 += (TilemapRow & 0x1f) << 5;
			b2 += (TilemapRow & 0x1f) << 5;

			uint32	Left   = GFX.Clip[bg].Left[clip];
			uint32	Right  = GFX.Clip[bg].Right[clip];

			if (!WideClip(bg, Y, Left, Right))
				continue;

			uint32	Offset = Left * PixWidth + Y * GFX.PPL;
			uint32	HPos   = (HOffset + Left - IPPU.WideExtent) & OffsetMask;
			uint32	HTile  = HPos >> 3;
			uint16	*t;

			if (BG.TileSizeH == 8)
			{
				if (HTile > 31)
					t = b2 + (HTile & 0x1f);
				else
					t = b1 + HTile;
			}
			else
			{
				if (HTile > 63)
					t = b2 + ((HTile >> 1) & 0x1f);
				else
					t = b1 + (HTile >> 1);
			}

			uint32	Width = Right - Left;

			// A widened line can cross both screen seams, so the column
			// counter has to stay inside the map for the seam checks.
			if (HPos & 7)
			{
				uint32	l = HPos & 7;
				uint32	w = 8 - l;
				if (w > Width)
					w = Width;

				Offset -= l * PixWidth;
				Tile = READ_WORD(t);
				GFX.Z1 = GFX.Z2 = (Tile & 0x2000) ? Zh : Zl;

				if (BG.TileSizeV == 16)
					Tile = TILE_PLUS(Tile, ((Tile & V_FLIP) ? t2 : t1));

				if (BG.TileSizeH == 8)
				{
					DrawClippedTile(Tile, Offset, l, w, VirtAlign, Lines);
					t++;
					if (HTile == 31)
						t = b2;
					else
					if (HTile == 63)
						t = b1;
				}
				else
				{
					if (!(Tile & H_FLIP))
						DrawClippedTile(TILE_PLUS(Tile, (HTile & 1)), Offset, l, w, VirtAlign, Lines);
					else
						DrawClippedTile(TILE_PLUS(Tile, 1 - (HTile & 1)), Offset, l, w, VirtAlign, Lines);
					t += HTile & 1;
					if (HTile == 63)
						t = b2;
					else
					if (HTile == 127)
						t = b1;
				}

				HTile = (HTile + 1) & ((BG.TileSizeH == 8) ? 0x3f : 0x7f);
				Offset += 8 * PixWidth;
				Width -= w;
			}

			while (Width >= 8)
			{
				Tile = READ_WORD(t);
				GFX.Z1 = GFX.Z2 = (Tile & 0x2000) ? Zh : Zl;

				if (BG.TileSizeV == 16)
					Tile = TILE_PLUS(Tile, ((Tile & V_FLIP) ? t2 : t1));

				if (BG.TileSizeH == 8)
				{
					DrawTile(Tile, Offset, VirtAlign, Lines);
					t++;
					if (HTile == 31)
						t = b2;
					else
					if (HTile == 63)
						t = b1;
				}
				else
				{
					if (!(Tile & H_FLIP))
						DrawTile(TILE_PLUS(Tile, (HTile & 1)), Offset, VirtAlign, Lines);
					else
						DrawTile(TILE_PLUS(Tile, 1 - (HTile & 1)), Offset, VirtAlign, Lines);
					t += HTile & 1;
					if (HTile == 63)
						t = b2;
					else
					if (HTile == 127)
						t = b1;
				}

				HTile = (HTile + 1) & ((BG.TileSizeH == 8) ? 0x3f : 0x7f);
				Offset += 8 * PixWidth;
				Width -= 8;
			}

			if (Width)
			{
				Tile = READ_WORD(t);
				GFX.Z1 = GFX.Z2 = (Tile & 0x2000) ? Zh : Zl;

				if (BG.TileSizeV == 16)
					Tile = TILE_PLUS(Tile, ((Tile & V_FLIP) ? t2 : t1));

				if (BG.TileSizeH == 8)
					DrawClippedTile(Tile, Offset, 0, Width, VirtAlign, Lines);
				else
				{
					if (!(Tile & H_FLIP))
						DrawClippedTile(TILE_PLUS(Tile, (HTile & 1)), Offset, 0, Width, VirtAlign, Lines);
					else
						DrawClippedTile(TILE_PLUS(Tile, 1 - (HTile & 1)), Offset, 0, Width, VirtAlign, Lines);
				}
			}
		}
	}
}

static void DrawBackgroundMosaic (int bg, uint8 Zh, uint8 Zl)
{
	BG.TileAddress = PPU.BG[bg].NameBase << 1;

	uint32	Tile;
	uint16	*SC0, *SC1, *SC2, *SC3;

	SC0 = (uint16 *) &Memory.VRAM[PPU.BG[bg].SCBase << 1];
	SC1 = (PPU.BG[bg].SCSize & 1) ? SC0 + 1024 : SC0;
	if (SC1 >= (uint16 *) (Memory.VRAM + 0x10000))
		SC1 -= 0x8000;
	SC2 = (PPU.BG[bg].SCSize & 2) ? SC1 + 1024 : SC0;
	if (SC2 >= (uint16 *) (Memory.VRAM + 0x10000))
		SC2 -= 0x8000;
	SC3 = (PPU.BG[bg].SCSize & 1) ? SC2 + 1024 : SC2;
	if (SC3 >= (uint16 *) (Memory.VRAM + 0x10000))
		SC3 -= 0x8000;

	int	Lines;
	int	OffsetMask  = (BG.TileSizeH == 16) ? 0x3ff : 0x1ff;
	int	OffsetShift = (BG.TileSizeV == 16) ? 4 : 3;
	int	PixWidth = IPPU.DoubleWidthPixels ? 2 : 1;
	bool8	HiresInterlace = S9xInterlacedBGRows();

	void (*DrawPix) (uint32, uint32, uint32, uint32, uint32, uint32);

	int	MosaicStart = ((uint32) GFX.StartY - PPU.MosaicStart) % PPU.Mosaic;

	for (int clip = 0; clip < GFX.Clip[bg].Count; clip++)
	{
		GFX.ClipColors = !(GFX.Clip[bg].DrawMode[clip] & 1);

		if (BG.EnableMath && (GFX.Clip[bg].DrawMode[clip] & 2))
			DrawPix = GFX.DrawMosaicPixelMath;
		else
			DrawPix = GFX.DrawMosaicPixelNomath;

		for (uint32 Y = GFX.StartY - MosaicStart; Y <= GFX.EndY; Y += PPU.Mosaic)
		{
			uint32	Y2 = HiresInterlace ? Y * 2 : Y;
			uint32	VOffset = LineData[Y + MosaicStart].BG[bg].VOffset + (HiresInterlace ? 1 : 0);
			uint32	HOffset = LineData[Y + MosaicStart].BG[bg].HOffset;

			Lines = PPU.Mosaic - MosaicStart;
			if (Y + MosaicStart + Lines > GFX.EndY)
				Lines = GFX.EndY - Y - MosaicStart + 1;

			int	VirtAlign = (((Y2 + VOffset) & 7) >> (HiresInterlace ? 1 : 0)) << 3;

			uint32	t1, t2;
			uint32	TilemapRow = (VOffset + Y2) >> OffsetShift;
			BG.InterlaceLine = ((VOffset + Y2) & 1) << 3;

			if ((VOffset + Y2) & 8)
			{
				t1 = 16;
				t2 = 0;
			}
			else
			{
				t1 = 0;
				t2 = 16;
			}

			uint16	*b1, *b2;

			if (TilemapRow & 0x20)
			{
				b1 = SC2;
				b2 = SC3;
			}
			else
			{
				b1 = SC0;
				b2 = SC1;
			}

			b1 += (TilemapRow & 0x1f) << 5;
			b2 += (TilemapRow & 0x1f) << 5;

			uint32	Left   = GFX.Clip[bg].Left[clip];
			uint32	Right  = GFX.Clip[bg].Right[clip];

			if (!WideClip(bg, Y + MosaicStart, Left, Right))
				continue;

			int		SnesLeft = (int) Left - IPPU.WideExtent;
			uint32	Offset = Left * PixWidth + (Y + MosaicStart) * GFX.PPL;
			uint32	HPos   = (HOffset + SnesLeft - MosaicOffset(SnesLeft)) & OffsetMask;
			uint32	HTile  = HPos >> 3;
			uint16	*t;

			if (BG.TileSizeH == 8)
			{
				if (HTile > 31)
					t = b2 + (HTile & 0x1f);
				else
					t = b1 + HTile;
			}
			else
			{
				if (HTile > 63)
					t = b2 + ((HTile >> 1) & 0x1f);
				else
					t = b1 + (HTile >> 1);
			}

			uint32	Width = Right - Left;

			HPos &= 7;

			while (Left < Right)
			{
				uint32	w = PPU.Mosaic - MosaicOffset((int) Left - IPPU.WideExtent);
				if (w > Width)
					w = Width;

				Tile = READ_WORD(t);
				GFX.Z1 = GFX.Z2 = (Tile & 0x2000) ? Zh : Zl;

				if (BG.TileSizeV == 16)
					Tile = TILE_PLUS(Tile, ((Tile & V_FLIP) ? t2 : t1));

				if (BG.TileSizeH == 8)
					DrawPix(Tile, Offset, VirtAlign, HPos & 7, w, Lines);
				else
				{
					if (!(Tile & H_FLIP))
						DrawPix(TILE_PLUS(Tile, (HTile & 1)), Offset, VirtAlign, HPos & 7, w, Lines);
					else
						DrawPix(TILE_PLUS(Tile, 1 - (HTile & 1)), Offset, VirtAlign, HPos & 7, w, Lines);
				}

				HPos += PPU.Mosaic;

				while (HPos >= 8)
				{
					HPos -= 8;

					if (BG.TileSizeH == 8)
					{
						t++;
						if (HTile == 31)
							t = b2;
						else
						if (HTile == 63)
							t = b1;
					}
					else
					{
						t += HTile & 1;
						if (HTile == 63)
							t = b2;
						else
						if (HTile == 127)
							t = b1;
					}

					HTile = (HTile + 1) & ((BG.TileSizeH == 8) ? 0x3f : 0x7f);
				}

				Offset += w * PixWidth;
				Width -= w;
				Left += w;
			}

			MosaicStart = 0;
		}
	}
}

static void DrawBackgroundOffset (int bg, uint8 Zh, uint8 Zl, int VOffOff)
{
	BG.TileAddress = PPU.BG[bg].NameBase << 1;

	uint32	Tile;
	uint16	*SC0, *SC1, *SC2, *SC3;
	uint16	*BPS0, *BPS1, *BPS2, *BPS3;

	BPS0 = (uint16 *) &Memory.VRAM[PPU.BG[2].SCBase << 1];
	BPS1 = (PPU.BG[2].SCSize & 1) ? BPS0 + 1024 : BPS0;
	if (BPS1 >= (uint16 *) (Memory.VRAM + 0x10000))
		BPS1 -= 0x8000;
	BPS2 = (PPU.BG[2].SCSize & 2) ? BPS1 + 1024 : BPS0;
	if (BPS2 >= (uint16 *) (Memory.VRAM + 0x10000))
		BPS2 -= 0x8000;
	BPS3 = (PPU.BG[2].SCSize & 1) ? BPS2 + 1024 : BPS2;
	if (BPS3 >= (uint16 *) (Memory.VRAM + 0x10000))
		BPS3 -= 0x8000;

	SC0 = (uint16 *) &Memory.VRAM[PPU.BG[bg].SCBase << 1];
	SC1 = (PPU.BG[bg].SCSize & 1) ? SC0 + 1024 : SC0;
	if (SC1 >= (uint16 *) (Memory.VRAM + 0x10000))
		SC1 -= 0x8000;
	SC2 = (PPU.BG[bg].SCSize & 2) ? SC1 + 1024 : SC0;
	if (SC2 >= (uint16 *) (Memory.VRAM + 0x10000))
		SC2 -= 0x8000;
	SC3 = (PPU.BG[bg].SCSize & 1) ? SC2 + 1024 : SC2;
	if (SC3 >= (uint16 *) (Memory.VRAM + 0x10000))
		SC3 -= 0x8000;

	int	OffsetMask   = (BG.TileSizeH   == 16) ? 0x3ff : 0x1ff;
	int	OffsetShift  = (BG.TileSizeV   == 16) ? 4 : 3;
	int	Offset2Mask  = (BG.OffsetSizeH == 16) ? 0x3ff : 0x1ff;
	int	Offset2Shift = (BG.OffsetSizeV == 16) ? 4 : 3;
	int	OffsetEnableMask = 0x2000 << bg;
	int	PixWidth = IPPU.DoubleWidthPixels ? 2 : 1;
	bool8	HiresInterlace = S9xInterlacedBGRows();

	void (*DrawClippedTile) (uint32, uint32, uint32, uint32, uint32, uint32);

	for (int clip = 0; clip < GFX.Clip[bg].Count; clip++)
	{
		GFX.ClipColors = !(GFX.Clip[bg].DrawMode[clip] & 1);

		if (BG.EnableMath && (GFX.Clip[bg].DrawMode[clip] & 2))
		{
			DrawClippedTile = GFX.DrawClippedTileMath;
		}
		else
		{
			DrawClippedTile = GFX.DrawClippedTileNomath;
		}

		for (uint32 Y = GFX.StartY; Y <= GFX.EndY; Y++)
		{
			uint32	Y2 = HiresInterlace ? Y * 2 + S9xInterlaceField() : Y;
			uint32	VOff = LineData[Y].BG[2].VOffset - 1;
			uint32	HOff = LineData[Y].BG[2].HOffset;
			uint32	HOffsetRow = VOff >> Offset2Shift;
			uint32	VOffsetRow = (VOff + VOffOff) >> Offset2Shift;
			uint16	*s, *s1, *s2;

			if (HOffsetRow & 0x20)
			{
				s1 = BPS2;
				s2 = BPS3;
			}
			else
			{
				s1 = BPS0;
				s2 = BPS1;
			}

			s1 += (HOffsetRow & 0x1f) << 5;
			s2 += (HOffsetRow & 0x1f) << 5;
			s = ((VOffsetRow & 0x20) ? BPS2 : BPS0) + ((VOffsetRow & 0x1f) << 5);
			int32	VOffsetOffset = s - s1;

			uint32	Left  = GFX.Clip[bg].Left[clip];
			uint32	Right = GFX.Clip[bg].Right[clip];

			if (!WideClip(bg, Y, Left, Right))
				continue;

			uint32	Offset = Left * PixWidth + Y * GFX.PPL;
			uint32	HScroll = LineData[Y].BG[bg].HOffset;
			uint32	Width = Right - Left;

			while (Left < Right)
			{
				uint32	VOffset, HOffset;
				// Screen coordinate as the SNES itself would number it: the
				// offset table is indexed from its column 0, and everything
				// left of that (the whole left side area included) is the
				// leftmost tile column as far as OPT is concerned.
				const int	SnesLeft = (int) Left - IPPU.WideExtent;

				if (SnesLeft < (int) (8 - (HScroll & 7)))
				{
					// SNES cannot do OPT for leftmost tile column
					VOffset = LineData[Y].BG[bg].VOffset;
					HOffset = HScroll;
				}
				else
				{
					int HOffTile = ((HOff + SnesLeft - 1) & Offset2Mask) >> 3;

					if (BG.OffsetSizeH == 8)
					{
						if (HOffTile > 31)
							s = s2 + (HOffTile & 0x1f);
						else
							s = s1 + HOffTile;
					}
					else
					{
						if (HOffTile > 63)
							s = s2 + ((HOffTile >> 1) & 0x1f);
						else
							s = s1 + (HOffTile >> 1);
					}

					uint16	HCellOffset = READ_WORD(s);
					uint16	VCellOffset;

					if (VOffOff)
						VCellOffset = READ_WORD(s + VOffsetOffset);
					else
					{
						if (HCellOffset & 0x8000)
						{
							VCellOffset = HCellOffset;
							HCellOffset = 0;
						}
						else
							VCellOffset = 0;
					}

					if (VCellOffset & OffsetEnableMask)
						VOffset = VCellOffset + 1;
					else
						VOffset = LineData[Y].BG[bg].VOffset;

					if (HCellOffset & OffsetEnableMask)
						HOffset = (HCellOffset & ~7) | (HScroll & 7);
					else
						HOffset = HScroll;
				}

				if (HiresInterlace)
					VOffset++;

				uint32	t1, t2;
				int		VirtAlign = (((Y2 + VOffset) & 7) >> (HiresInterlace ? 1 : 0)) << 3;
				int		TilemapRow = (VOffset + Y2) >> OffsetShift;
				BG.InterlaceLine = ((VOffset + Y2) & 1) << 3;

				if ((VOffset + Y2) & 8)
				{
					t1 = 16;
					t2 = 0;
				}
				else
				{
					t1 = 0;
					t2 = 16;
				}

				uint16	*b1, *b2;

				if (TilemapRow & 0x20)
				{
					b1 = SC2;
					b2 = SC3;
				}
				else
				{
					b1 = SC0;
					b2 = SC1;
				}

				b1 += (TilemapRow & 0x1f) << 5;
				b2 += (TilemapRow & 0x1f) << 5;

				uint32	HPos = (HOffset + SnesLeft) & OffsetMask;
				uint32	HTile = HPos >> 3;
				uint16	*t;

				if (BG.TileSizeH == 8)
				{
					if (HTile > 31)
						t = b2 + (HTile & 0x1f);
					else
						t = b1 + HTile;
				}
				else
				{
					if (HTile > 63)
						t = b2 + ((HTile >> 1) & 0x1f);
					else
						t = b1 + (HTile >> 1);
				}

				uint32	l = HPos & 7;
				uint32	w = 8 - l;
				if (w > Width)
					w = Width;

				Offset -= l * PixWidth;
				Tile = READ_WORD(t);
				GFX.Z1 = GFX.Z2 = (Tile & 0x2000) ? Zh : Zl;

				if (BG.TileSizeV == 16)
					Tile = TILE_PLUS(Tile, ((Tile & V_FLIP) ? t2 : t1));

				if (BG.TileSizeH == 8)
				{
					DrawClippedTile(Tile, Offset, l, w, VirtAlign, 1);
				}
				else
				{
					if (!(Tile & H_FLIP))
						DrawClippedTile(TILE_PLUS(Tile, (HTile & 1)), Offset, l, w, VirtAlign, 1);
					else
						DrawClippedTile(TILE_PLUS(Tile, 1 - (HTile & 1)), Offset, l, w, VirtAlign, 1);
				}

				Left += w;
				Offset += 8 * PixWidth;
				Width -= w;
			}
		}
	}
}

static void DrawBackgroundOffsetMosaic (int bg, uint8 Zh, uint8 Zl, int VOffOff)
{
	BG.TileAddress = PPU.BG[bg].NameBase << 1;

	uint32	Tile;
	uint16	*SC0, *SC1, *SC2, *SC3;
	uint16	*BPS0, *BPS1, *BPS2, *BPS3;

	BPS0 = (uint16 *) &Memory.VRAM[PPU.BG[2].SCBase << 1];
	BPS1 = (PPU.BG[2].SCSize & 1) ? BPS0 + 1024 : BPS0;
	if (BPS1 >= (uint16 *) (Memory.VRAM + 0x10000))
		BPS1 -= 0x8000;
	BPS2 = (PPU.BG[2].SCSize & 2) ? BPS1 + 1024 : BPS0;
	if (BPS2 >= (uint16 *) (Memory.VRAM + 0x10000))
		BPS2 -= 0x8000;
	BPS3 = (PPU.BG[2].SCSize & 1) ? BPS2 + 1024 : BPS2;
	if (BPS3 >= (uint16 *) (Memory.VRAM + 0x10000))
		BPS3 -= 0x8000;

	SC0 = (uint16 *) &Memory.VRAM[PPU.BG[bg].SCBase << 1];
	SC1 = (PPU.BG[bg].SCSize & 1) ? SC0 + 1024 : SC0;
	if (SC1 >= (uint16 *) (Memory.VRAM + 0x10000))
		SC1 -= 0x8000;
	SC2 = (PPU.BG[bg].SCSize & 2) ? SC1 + 1024 : SC0;
	if (SC2 >= (uint16 *) (Memory.VRAM + 0x10000))
		SC2 -= 0x8000;
	SC3 = (PPU.BG[bg].SCSize & 1) ? SC2 + 1024 : SC2;
	if (SC3 >= (uint16 *) (Memory.VRAM + 0x10000))
		SC3 -= 0x8000;

	int	Lines;
	int	OffsetMask   = (BG.TileSizeH   == 16) ? 0x3ff : 0x1ff;
	int	OffsetShift  = (BG.TileSizeV   == 16) ? 4 : 3;
	int	Offset2Shift = (BG.OffsetSizeV == 16) ? 4 : 3;
	int	OffsetEnableMask = 0x2000 << bg;
	int	PixWidth = IPPU.DoubleWidthPixels ? 2 : 1;
	bool8	HiresInterlace = S9xInterlacedBGRows();

	void (*DrawPix) (uint32, uint32, uint32, uint32, uint32, uint32);

	int	MosaicStart = ((uint32) GFX.StartY - PPU.MosaicStart) % PPU.Mosaic;

	for (int clip = 0; clip < GFX.Clip[bg].Count; clip++)
	{
		GFX.ClipColors = !(GFX.Clip[bg].DrawMode[clip] & 1);

		if (BG.EnableMath && (GFX.Clip[bg].DrawMode[clip] & 2))
			DrawPix = GFX.DrawMosaicPixelMath;
		else
			DrawPix = GFX.DrawMosaicPixelNomath;

		for (uint32 Y = GFX.StartY - MosaicStart; Y <= GFX.EndY; Y += PPU.Mosaic)
		{
			uint32	Y2 = HiresInterlace ? Y * 2 : Y;
			uint32	VOff = LineData[Y + MosaicStart].BG[2].VOffset - 1;
			uint32	HOff = LineData[Y + MosaicStart].BG[2].HOffset;

			Lines = PPU.Mosaic - MosaicStart;
			if (Y + MosaicStart + Lines > GFX.EndY)
				Lines = GFX.EndY - Y - MosaicStart + 1;

			uint32	HOffsetRow = VOff >> Offset2Shift;
			uint32	VOffsetRow = (VOff + VOffOff) >> Offset2Shift;
			uint16	*s, *s1, *s2;

			if (HOffsetRow & 0x20)
			{
				s1 = BPS2;
				s2 = BPS3;
			}
			else
			{
				s1 = BPS0;
				s2 = BPS1;
			}

			s1 += (HOffsetRow & 0x1f) << 5;
			s2 += (HOffsetRow & 0x1f) << 5;
			s = ((VOffsetRow & 0x20) ? BPS2 : BPS0) + ((VOffsetRow & 0x1f) << 5);
			int32	VOffsetOffset = s - s1;

			uint32	Left =  GFX.Clip[bg].Left[clip];
			uint32	Right = GFX.Clip[bg].Right[clip];

			if (!WideClip(bg, Y + MosaicStart, Left, Right))
				continue;

			uint32	Offset = Left * PixWidth + (Y + MosaicStart) * GFX.PPL;
			uint32	HScroll = LineData[Y + MosaicStart].BG[bg].HOffset;
			uint32	Width = Right - Left;

			while (Left < Right)
			{
				uint32	VOffset, HOffset;
				// See DrawBackgroundOffset: OPT is indexed from the SNES's
				// own column 0.
				const int	SnesLeft = (int) Left - IPPU.WideExtent;

				if (SnesLeft < (int) (8 - (HScroll & 7)))
				{
					// SNES cannot do OPT for leftmost tile column
					VOffset = LineData[Y + MosaicStart].BG[bg].VOffset;
					HOffset = HScroll;
				}
				else
				{
					int HOffTile = (((SnesLeft + (int) (HScroll & 7)) - 8) + (HOff & ~7)) >> 3;

					if (BG.OffsetSizeH == 8)
					{
						if (HOffTile > 31)
							s = s2 + (HOffTile & 0x1f);
						else
							s = s1 + HOffTile;
					}
					else
					{
						if (HOffTile > 63)
							s = s2 + ((HOffTile >> 1) & 0x1f);
						else
							s = s1 + (HOffTile >> 1);
					}

					uint16	HCellOffset = READ_WORD(s);
					uint16	VCellOffset;

					if (VOffOff)
						VCellOffset = READ_WORD(s + VOffsetOffset);
					else
					{
						if (HCellOffset & 0x8000)
						{
							VCellOffset = HCellOffset;
							HCellOffset = 0;
						}
						else
							VCellOffset = 0;
					}

					if (VCellOffset & OffsetEnableMask)
						VOffset = VCellOffset + 1;
					else
						VOffset = LineData[Y + MosaicStart].BG[bg].VOffset;

					if (HCellOffset & OffsetEnableMask)
						HOffset = (HCellOffset & ~7) | (HScroll & 7);
					else
						HOffset = HScroll;
				}

				if (HiresInterlace)
					VOffset++;

				uint32	t1, t2;
				int		VirtAlign = (((Y2 + VOffset) & 7) >> (HiresInterlace ? 1 : 0)) << 3;
				int		TilemapRow = (VOffset + Y2) >> OffsetShift;
				BG.InterlaceLine = ((VOffset + Y2) & 1) << 3;

				if ((VOffset + Y2) & 8)
				{
					t1 = 16;
					t2 = 0;
				}
				else
				{
					t1 = 0;
					t2 = 16;
				}

				uint16	*b1, *b2;

				if (TilemapRow & 0x20)
				{
					b1 = SC2;
					b2 = SC3;
				}
				else
				{
					b1 = SC0;
					b2 = SC1;
				}

				b1 += (TilemapRow & 0x1f) << 5;
				b2 += (TilemapRow & 0x1f) << 5;

				uint32	HPos = (HOffset + SnesLeft - MosaicOffset(SnesLeft)) & OffsetMask;
				uint32	HTile = HPos >> 3;
				uint16	*t;

				if (BG.TileSizeH == 8)
				{
					if (HTile > 31)
						t = b2 + (HTile & 0x1f);
					else
						t = b1 + HTile;
				}
				else
				{
					if (HTile > 63)
						t = b2 + ((HTile >> 1) & 0x1f);
					else
						t = b1 + (HTile >> 1);
				}

				uint32	w = PPU.Mosaic - MosaicOffset((int) Left - IPPU.WideExtent);
				if (w > Width)
					w = Width;

				Tile = READ_WORD(t);
				GFX.Z1 = GFX.Z2 = (Tile & 0x2000) ? Zh : Zl;

				if (BG.TileSizeV == 16)
					Tile = TILE_PLUS(Tile, ((Tile & V_FLIP) ? t2 : t1));

				if (BG.TileSizeH == 8)
					DrawPix(Tile, Offset, VirtAlign, HPos & 7, w, Lines);
				else
				{
					if (!(Tile & H_FLIP))
						DrawPix(TILE_PLUS(Tile, (HTile & 1)), Offset, VirtAlign, HPos & 7, w, Lines);
					else
						DrawPix(TILE_PLUS(Tile, 1 - (HTile & 1)), Offset, VirtAlign, HPos & 7, w, Lines);
				}

				Left += w;
				Offset += w * PixWidth;
				Width -= w;
			}

			MosaicStart = 0;
		}
	}
}

static inline void DrawBackgroundMode7 (int bg, void (*DrawMath) (uint32, uint32, int), void (*DrawNomath) (uint32, uint32, int), int D)
{
	for (int clip = 0; clip < GFX.Clip[bg].Count; clip++)
	{
		uint32	Left  = GFX.Clip[bg].Left[clip];
		uint32	Right = GFX.Clip[bg].Right[clip];

		// These renderers walk the whole line range themselves, so a
		// scanline-keyed row rule can only be read once, off the first
		// line of the run.
		if (!WideClip(bg, GFX.StartY, Left, Right))
			continue;

		GFX.ClipColors = !(GFX.Clip[bg].DrawMode[clip] & 1);

		if (BG.EnableMath && (GFX.Clip[bg].DrawMode[clip] & 2))
			DrawMath(Left, Right, D);
		else
			DrawNomath(Left, Right, D);
	}
}

static inline void DrawBackdrop (void)
{
	uint32	Offset = GFX.StartY * GFX.PPL;

	for (int clip = 0; clip < GFX.Clip[5].Count; clip++)
	{
		GFX.ClipColors = !(GFX.Clip[5].DrawMode[clip] & 1);

		if (BG.EnableMath && (GFX.Clip[5].DrawMode[clip] & 2))
			GFX.DrawBackdropMath(Offset, GFX.Clip[5].Left[clip], GFX.Clip[5].Right[clip]);
		else
			GFX.DrawBackdropNomath(Offset, GFX.Clip[5].Left[clip], GFX.Clip[5].Right[clip]);
	}

	// With the backdrop colour kept out of the side columns they still have
	// to be covered: nothing else writes them, so the last frame would show
	// through wherever no layer reached.
	if (IPPU.WideExtent && !S9xWideBackdropFills())
	{
		const int	ext = IPPU.WideExtent;

		GFX.ClipColors = TRUE;	// draws through BlackColourMap
		GFX.DrawBackdropNomath(Offset, 0, ext);
		GFX.DrawBackdropNomath(Offset, ext + SNES_WIDTH, SNES_WIDTH + 2 * ext);
	}
}

void S9xReRefresh (void)
{
	// Be careful when calling this function from the thread other than the emulation one...
	// Here it's assumed no drawing occurs from the emulation thread when Settings.Paused is TRUE.
	if (Settings.Paused)
		S9xDeinitUpdate(IPPU.RenderedScreenWidth, IPPU.RenderedScreenHeight);
}

void S9xSetInfoString (const char *string)
{
	if (Settings.InitialInfoStringTimeout > 0)
	{
		GFX.InfoString = string;
		GFX.InfoStringTimeout = Settings.InitialInfoStringTimeout;
		S9xReRefresh();
	}
}

static std::string s_bios_notice;
static bool8      s_bios_notice_fatal = FALSE;
static bool8      s_bios_missing = FALSE;

void S9xSetBiosNotice (const char *string, bool8 unrunnable)
{
	s_bios_notice = string ? string : "";
	s_bios_notice_fatal = !s_bios_notice.empty() && unrunnable;
	if (s_bios_notice.empty()) s_bios_missing = FALSE;
}

void S9xShowBiosNotice (void)
{
	if (s_bios_notice.empty()) return;
	if (s_bios_notice_fatal) s_bios_missing = TRUE;
	const uint32 saved = Settings.InitialInfoStringTimeout;
	Settings.InitialInfoStringTimeout = saved + saved / 2;
	S9xMessage(S9X_INFO, S9X_BIOS_NOTICE, s_bios_notice.c_str());
	Settings.InitialInfoStringTimeout = saved;
	s_bios_notice.clear();
}

bool8 S9xBiosNoticePending (void)
{
	return !s_bios_notice.empty();
}

bool8 S9xBiosMissing (void)
{
	return s_bios_missing;
}

// Half again the usual dwell, for a warning that has to be read rather
// than noticed — a sentence does not fit in MessageDisplayTime.
void S9xSetInfoStringLong (const char *string)
{
	if (Settings.InitialInfoStringTimeout > 0)
	{
		GFX.InfoString = string;
		GFX.InfoStringTimeout = Settings.InitialInfoStringTimeout * 3 / 2;
		S9xReRefresh();
	}
}

#include "var8x10font.h"
static const int font_width = 8;
static const int font_height = 10;

static inline int CharWidth(uint8 c)
{
	return font_width - var8x10font_kern[c - 32][0] - var8x10font_kern[c - 32][1];
}

static int StringWidth(const char* str)
{
	int length = strlen(str);
	int pixcount = 0;

	if (length > 0)
		pixcount++;

	for (int i = 0; i < length; i++)
	{
		pixcount += (CharWidth(str[i]) - 1);
	}

	return pixcount;
}

static void VariableDisplayChar(int x, int y, uint8 c, bool monospace = false, int overlap = 0, bool backdrop = false)
{
	int cindex = c - 32;
	int crow = cindex >> 4;
	int ccol = cindex & 15;
	int cwidth = font_width - (monospace ? 0 : (var8x10font_kern[cindex][0] + var8x10font_kern[cindex][1]));

	int	line = crow * font_height;
	int	offset = ccol * font_width + (monospace ? 0 : var8x10font_kern[cindex][0]);
	int scale = IPPU.RenderedScreenWidth / SNES_WIDTH;

	uint16* s = GFX.Screen + y * GFX.RealPPL + x * scale;

	for (int h = 0; h < font_height; h++, line++, s += GFX.RealPPL - cwidth * scale)
	{
		for (int w = 0; w < cwidth; w++)
		{
			const char px = var8x10font[line][offset + w];
			for (int k = 0; k < scale; k++, s++)
			{
				if (px == '#')
					*s = Settings.DisplayColor;
				else if (px == '.')
					*s = 0x0000;
				// Dim the empty cell to 25% so white text stays readable
				// over a white game screen; skip the kern-overlap column.
				else if (backdrop && w >= overlap)
					*s = (*s & 0xe79c) >> 2;
			}
		}
	}
}

void S9xDrawText (uint16 *screen, int ppl, int width, int height, int x, int y, const char *text, uint16 colour)
{
	for (; *text; text++)
	{
		const uint8	c = (uint8) *text;
		if (c < 32 || c > 127)
			continue;
		const int	cindex = c - 32;
		const int	cwidth = CharWidth(c);
		const int	line = (cindex >> 4) * font_height;
		const int	offset = (cindex & 15) * font_width + var8x10font_kern[cindex][0];

		for (int h = 0; h < font_height; h++)
		{
			if (y + h < 0 || y + h >= height)
				continue;
			uint16	*s = screen + (y + h) * ppl;
			for (int w = 0; w < cwidth; w++)
			{
				if (x + w < 0 || x + w >= width)
					continue;
				const char	px = var8x10font[line + h][offset + w];
				if (px == '#')
					s[x + w] = colour;
				else if (px == '.')
					s[x + w] = 0;
			}
		}
		x += cwidth - 1;
	}
}

void S9xVariableDisplayString(const char* string, int linesFromBottom,	int pixelsFromLeft, bool allowWrap, int type)
{
	if (GFX.ScreenBuffer.empty() || IPPU.RenderedScreenWidth == 0)
		return;

	bool monospace = true;
	const bool backdrop = (type == S9X_INFO_STRING);
	if (type == S9X_NO_INFO || type == S9X_INFO_STRING)
	{
		if (linesFromBottom <= 0)
			linesFromBottom = 1;

		if (linesFromBottom >= 5 && !Settings.DisplayPressedKeys)
		{
			if (!Settings.DisplayPressedKeys)
				linesFromBottom -= 3;
			else
				linesFromBottom -= 1;
		}

		if (pixelsFromLeft > 128)
			pixelsFromLeft = SNES_WIDTH - StringWidth(string);

		monospace = false;
	}

	int min_lines = 1;
	std::string msg(string);
	for (auto& c : msg)
		if (c == '\n')
			min_lines++;
	if (min_lines > linesFromBottom)
		linesFromBottom = min_lines;

	int dst_x = pixelsFromLeft;
	int dst_y = IPPU.RenderedScreenHeight - (font_height)*linesFromBottom;
	int len = strlen(string);

	if (IPPU.RenderedScreenHeight % 224 && !Settings.ShowOverscan)
		dst_y -= 8;
	else if (Settings.ShowOverscan)
		dst_y += 8;

	int overlap = 0;

	for (int i = 0; i < len; i++)
	{
		int cindex = (uint8)string[i] - 32;
		int char_width = font_width - (monospace ? 1 : (var8x10font_kern[cindex][0] + var8x10font_kern[cindex][1]));

		if (dst_x + char_width > SNES_WIDTH || string[i] == '\n')
		{
			if (!allowWrap)
				break;

			linesFromBottom--;
			dst_y = IPPU.RenderedScreenHeight - font_height * linesFromBottom;
			dst_x = pixelsFromLeft;
			overlap = 0;

			if (dst_y >= IPPU.RenderedScreenHeight)
				break;
		}

		if (string[i] == '\n')
			continue;

		VariableDisplayChar(dst_x, dst_y, string[i], monospace, overlap, backdrop);

		dst_x += char_width - 1;
		overlap = 1;
	}
}

static void DisplayStringFromBottom(const char* string, int linesFromBottom, int pixelsFromLeft, bool allowWrap)
{
	if (S9xCustomDisplayString)
	{
		S9xCustomDisplayString(string, linesFromBottom, pixelsFromLeft, allowWrap, S9X_NO_INFO);
		return;
	}

	S9xVariableDisplayString(string, linesFromBottom, pixelsFromLeft, allowWrap, S9X_NO_INFO);
}

static void S9xDisplayStringType(const char* string, int linesFromBottom, int pixelsFromLeft, bool allowWrap, int type)
{
	if (S9xCustomDisplayString)
	{
		S9xCustomDisplayString(string, linesFromBottom, pixelsFromLeft, allowWrap, type);
		return;
	}

	S9xVariableDisplayString(string, linesFromBottom, pixelsFromLeft, allowWrap, type);
}

static void DisplayTime (void)
{
	char string[10];

	time_t rawtime;
	struct tm *timeinfo;

	time (&rawtime);
	timeinfo = localtime(&rawtime);

	sprintf(string, "%02u:%02u", timeinfo->tm_hour, timeinfo->tm_min);
	S9xDisplayString(string, 0, 0, false);
}

static void DisplayFrameRate (void)
{
	char	string[10];
	static uint32 lastFrameCount = 0, calcFps = 0;
	static time_t lastTime = time(NULL);

	// With run-ahead enabled, each iteration emulates (RunAhead + 1) SNES
	// frames but only one of them is displayed. Divide both FPS metrics by
	// that multiplier so the counter reflects the logical game frame rate
	// (target ~60) instead of raw emulation throughput.
	uint32 runAheadMul = (Settings.RunAhead > 0) ? (uint32)Settings.RunAhead + 1 : 1;

	time_t currTime = time(NULL);
	if (lastTime != currTime) {
		if (lastFrameCount < IPPU.TotalEmulatedFrames) {
			calcFps = (IPPU.TotalEmulatedFrames - lastFrameCount) / (uint32)(currTime - lastTime);
		}
		lastTime = currTime;
		lastFrameCount = IPPU.TotalEmulatedFrames;
	}
	sprintf(string, "%u fps", calcFps / runAheadMul);
	S9xDisplayString(string, 2, IPPU.RenderedScreenWidth - (font_width - 1) * strlen(string) - 1, false);

	uint32 displayedRendered = IPPU.DisplayedRenderedFrameCount * runAheadMul;

#ifdef DEBUGGER
	const int	len = 8;
	sprintf(string, "%02d/%02d %02d", (int) displayedRendered, (int) Memory.ROMFramesPerSecond, (int) IPPU.FrameCount);
#else
	const int	len = 5;
	sprintf(string, "%02d/%02d",      (int) displayedRendered, (int) Memory.ROMFramesPerSecond);
#endif

	S9xDisplayString(string, 1, IPPU.RenderedScreenWidth - (font_width - 1) * len - 1, false);
}

static void DisplayFrameNumber (void)
{
	char string[32];
	sprintf(string, "#%u", (unsigned)IPPU.TotalEmulatedFrames);
	const int line = Settings.DisplayFrameRate ? 3 : 2;
	S9xDisplayString(string, line, IPPU.RenderedScreenWidth - (font_width - 1) * (int)strlen(string) - 1, false);
}

static void DisplayPressedKeys (void)
{
	static unsigned char	KeyMap[]   = { '0', '1', '2', 'R', 'L', 'X', 'A', 225, 224, 227, 226, 'S', 's', 'Y', 'B' };
	static int		KeyOrder[] = { 8, 10, 7, 9, 0, 6, 14, 13, 5, 1, 4, 3, 2, 11, 12 }; // < ^ > v   A B Y X  L R  S s

	enum controllers	controller;
    int					line = Settings.DisplayMovieFrame && S9xMovieActive() ? 2 : 1;
	int8				ids[4];
	char				string[255];

	for (int port = 0; port < 2; port++)
	{
		S9xGetController(port, &controller, &ids[0], &ids[1], &ids[2], &ids[3]);

		switch (controller)
		{
			case CTL_MOUSE:
			{
				uint8 buf[5];
				if (!MovieGetMouse(port, buf))
					break;
				int16 x = READ_WORD(buf);
				int16 y = READ_WORD(buf + 2);
				uint8 buttons = buf[4];
				sprintf(string, "#%d %d: (%03d,%03d) %c%c", port + 1, ids[0] + 1, x, y,
						(buttons & 0x40) ? 'L' : ' ', (buttons & 0x80) ? 'R' : ' ');
				S9xDisplayStringType(string, line++, 1, false, S9X_PRESSED_KEYS_INFO);
				break;
			}

			case CTL_SUPERSCOPE:
			{
				uint8 buf[6];
				if (!MovieGetScope(port, buf))
					break;
				int16 x = READ_WORD(buf);
				int16 y = READ_WORD(buf + 2);
				uint8 buttons = buf[4];
				sprintf(string, "#%d %d: (%03d,%03d) %c%c%c%c", port + 1, ids[0] + 1, x, y,
						(buttons & 0x80) ? 'F' : ' ', (buttons & 0x40) ? 'C' : ' ',
						(buttons & 0x20) ? 'T' : ' ', (buttons & 0x10) ? 'P' : ' ');
				S9xDisplayStringType(string, line++, 1, false, S9X_PRESSED_KEYS_INFO);
				break;
			}

			case CTL_JUSTIFIER:
			{
				uint8 buf[11];
				if (!MovieGetJustifier(port, buf))
					break;
				int16 x1 = READ_WORD(buf);
				int16 x2 = READ_WORD(buf + 2);
				int16 y1 = READ_WORD(buf + 4);
				int16 y2 = READ_WORD(buf + 6);
				uint8 buttons = buf[8];
				bool8 offscreen1 = buf[9];
				bool8 offscreen2 = buf[10];
				sprintf(string, "#%d %d: (%03d,%03d) %c%c%c / (%03d,%03d) %c%c%c", port + 1, ids[0] + 1,
						x1, y1, (buttons & 0x80) ? 'T' : ' ', (buttons & 0x20) ? 'S' : ' ', offscreen1 ? 'O' : ' ',
						x2, y2, (buttons & 0x40) ? 'T' : ' ', (buttons & 0x10) ? 'S' : ' ', offscreen2 ? 'O' : ' ');
				S9xDisplayStringType(string, line++, 1, false, S9X_PRESSED_KEYS_INFO);
				break;
			}

			case CTL_PACHINKO:
			{
				uint8 buf[2];
				if (!MovieGetPachinko(port, buf))
					break;
				sprintf(string, "#%d Pachinko: dial %03d %s", port + 1, buf[0], (buf[1] & 0x01) ? "Stop" : "");
				S9xDisplayStringType(string, line++, 1, false, S9X_PRESSED_KEYS_INFO);
				break;
			}

			case CTL_JOYPAD:
			{
				sprintf(string, "#%d %d:                  ", port + 1, ids[0] + 1);
				uint16 pad = MovieGetJoypad(ids[0]);
				for (int i = 0; i < 15; i++)
				{
					int j = KeyOrder[i];
					int mask = (1 << (j + 1));
					string[6 + i]= (pad & mask) ? KeyMap[j] : ' ';
				}

				S9xDisplayStringType(string, line++, 1, false, S9X_PRESSED_KEYS_INFO);
				break;
			}

			case CTL_MP5:
			{
				for (int n = 0; n < 4; n++)
				{
					if (ids[n] != -1)
					{
						sprintf(string, "#%d %d:                  ", port + 1, ids[n] + 1);
						uint16 pad = MovieGetJoypad(ids[n]);
						for (int i = 0; i < 15; i++)
						{
							int j = KeyOrder[i];
							int mask = (1 << (j + 1));
							string[6 + i]= (pad & mask) ? KeyMap[j] : ' ';
						}

						S9xDisplayStringType(string, line++, 1, false, S9X_PRESSED_KEYS_INFO);
					}
				}

				break;
			}

			case CTL_MACSRIFLE:
			{
				/*
				uint8 buf[6], *p = buf;
				MovieGetScope(port, buf);
				int16 x = READ_WORD(p);
				int16 y = READ_WORD(p + 2);
				uint8 buttons = buf[4];
				sprintf(string, "#%d %d: (%03d,%03d) %c%c%c%c", port, ids[0], x, y,
						(buttons & 0x80) ? 'F' : ' ', (buttons & 0x40) ? 'C' : ' ',
						(buttons & 0x20) ? 'T' : ' ', (buttons & 0x10) ? 'P' : ' ');
				S9xDisplayString(string, line++, 1, false);
				*/
				break;
			}

			case CTL_NONE:
			{
				// Display Nothing
				break;
			}
		}
	}
}

static void DisplayWatchedAddresses (void)
{
	for (unsigned int i = 0; i < sizeof(watches) / sizeof(watches[0]); i++)
	{
		if (!watches[i].on)
			break;

		int32	displayNumber = 0;
		char	buf[64];

		for (int r = 0; r < watches[i].size; r++)
			displayNumber += (Cheat.CWatchRAM[(watches[i].address - 0x7E0000) + r]) << (8 * r);

		if (watches[i].format == 1)
			sprintf(buf, "%s,%du = %u", watches[i].desc, watches[i].size, (unsigned int) displayNumber);
		else
		if (watches[i].format == 3)
			sprintf(buf, "%s,%dx = %X", watches[i].desc, watches[i].size, (unsigned int) displayNumber);
		else // signed
		{
			if (watches[i].size == 1)
				displayNumber = (int32) ((int8)  displayNumber);
			else if (watches[i].size == 2)
				displayNumber = (int32) ((int16) displayNumber);
			else if (watches[i].size == 3)
				if (displayNumber >= 8388608)
					displayNumber -= 16777216;

			sprintf(buf, "%s,%ds = %d", watches[i].desc, watches[i].size, (int) displayNumber);
		}

		S9xDisplayString(buf, 6 + i, 1, false);
	}
}

void S9xDisplayMessages (uint16 *screen, int ppl, int width, int height, int scale)
{
	if (Settings.DisplayTime)
		DisplayTime();

	if (Settings.DisplayFrameRate)
		DisplayFrameRate();

	if (Settings.DisplayFrameNumber)
		DisplayFrameNumber();

	if (Settings.DisplayWatchedAddresses)
		DisplayWatchedAddresses();

	if (Settings.DisplayPressedKeys)
		DisplayPressedKeys();

	if (Settings.DisplayMovieFrame && S9xMovieActive())
		S9xDisplayString(GFX.FrameDisplayString, 1, 1, false);

	if (!GFX.InfoString.empty())
		S9xDisplayStringType(GFX.InfoString.c_str(), 5, 1, true, S9X_INFO_STRING);
}

static uint16 get_crosshair_color (uint8 color)
{
	switch (color & 15)
	{
		case  0: return (BUILD_PIXEL( 0,  0,  0)); // transparent, shouldn't be used
		case  1: return (BUILD_PIXEL( 0,  0,  0)); // Black
		case  2: return (BUILD_PIXEL( 8,  8,  8)); // 25Grey
		case  3: return (BUILD_PIXEL(16, 16, 16)); // 50Grey
		case  4: return (BUILD_PIXEL(23, 23, 23)); // 75Grey
		case  5: return (BUILD_PIXEL(31, 31, 31)); // White
		case  6: return (BUILD_PIXEL(31,  0,  0)); // Red
		case  7: return (BUILD_PIXEL(31, 16,  0)); // Orange
		case  8: return (BUILD_PIXEL(31, 31,  0)); // Yellow
		case  9: return (BUILD_PIXEL( 0, 31,  0)); // Green
		case 10: return (BUILD_PIXEL( 0, 31, 31)); // Cyan
		case 11: return (BUILD_PIXEL( 0, 23, 31)); // Sky
		case 12: return (BUILD_PIXEL( 0,  0, 31)); // Blue
		case 13: return (BUILD_PIXEL(23,  0, 31)); // Violet
		case 14: return (BUILD_PIXEL(31,  0, 31)); // Magenta
		case 15: return (BUILD_PIXEL(31,  0, 16)); // Purple
	}

	return (0);
}

void S9xDrawCrosshair (const char *crosshair, uint8 fgcolor, uint8 bgcolor, int16 x, int16 y)
{
	if (!crosshair)
		return;

	int16	r, rx = 1, c, cx = 1, W = SNES_WIDTH, H = PPU.ScreenHeight;
	uint16	fg, bg;

	x -= 7;
	y -= 7;

	if (IPPU.DoubleWidthPixels)  { cx = 2; x *= 2; W *= 2; }
	if (IPPU.DoubleHeightPixels) { rx = 2; y *= 2; H *= 2; }

	fg = get_crosshair_color(fgcolor);
	bg = get_crosshair_color(bgcolor);

	uint16	*s = GFX.Screen + y * (int32)GFX.RealPPL + x;

	for (r = 0; r < 15 * rx; r++, s += GFX.RealPPL - 15 * cx)
	{
		if (y + r < 0)
		{
			s += 15 * cx;
			continue;
		}

		if (y + r >= H)
			break;

		for (c = 0; c < 15 * cx; c++, s++)
		{
			if (x + c < 0 || s < GFX.Screen)
				continue;

			if (x + c >= W)
			{
				s += 15 * cx - c;
				break;
			}

			uint8	p = crosshair[(r / rx) * 15 + (c / cx)];

			if (p == '#' && fgcolor)
				*s = (fgcolor & 0x10) ? COLOR_ADD::fn1_2(fg, *s) : fg;
			else
			if (p == '.' && bgcolor)
				*s = (bgcolor & 0x10) ? COLOR_ADD::fn1_2(*s, bg) : bg;
		}
	}
}

