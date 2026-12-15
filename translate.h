/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#ifndef _TRANSLATE_H_
#define _TRANSLATE_H_

// Video > Translate, the part every port can share: watch the finished frame
// for text that appeared and settled, hand a clean copy to the port's reader,
// and paint translated blocks over the original text (its own background and
// colours, no label). Display only; with no hook installed gfx.cpp skips it.

#include "port.h"
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace S9xTr
{

struct Rect
{
	int x = 0, y = 0, w = 0, h = 0;

	int Right() const { return x + w; }
	int Bottom() const { return y + h; }
	bool Empty() const { return w <= 0 || h <= 0; }
	bool Contains(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
	bool Intersects(const Rect &o) const;
	Rect Union(const Rect &o) const;
	Rect Intersect(const Rect &o) const;
};

// Where the game picture sits in the frame and how fine its pixels are.
struct Geometry
{
	int frame_w = 0, frame_h = 0;
	Rect crop;            // the game picture (the GB window inside an SGB border)
	int dx = 1, dy = 1;   // 2 = hi-res columns / interlaced rows

	bool operator==(const Geometry &o) const;
	bool operator!=(const Geometry &o) const { return !(*this == o); }
};

// The picture as the reader gets it, copied before anything was painted.
struct Snapshot
{
	Geometry geo;
	std::vector<uint16> px;   // crop.w * crop.h, RGB565
	Rect dirty;               // what changed since the last scan (frame coords)
	std::vector<Rect> blinks; // spots that blink (frame coords): never text
	bool forced = false;      // "translate now"
	uint32 serial = 0;

	uint16 At(int fx, int fy) const
	{
		return px[(size_t)(fy - geo.crop.y) * geo.crop.w + (fx - geo.crop.x)];
	}
	const uint16 *Ptr(int fx, int fy) const
	{
		return &px[(size_t)(fy - geo.crop.y) * geo.crop.w + (fx - geo.crop.x)];
	}
};

// One page of paint, frame coords.
constexpr uint32 kNoSrc = 0xFFFFFFFF;
struct Page
{
	Rect area;
	std::vector<uint16> color;   // area.w * area.h
	std::vector<uint8>  on;      // 1 = write this pixel
	// The game pixel (y << 16 | x) whose colour each one takes every frame, two
	// averaged if src2 is set; kNoSrc = color[]. Palette animation carries on.
	std::vector<uint32> src, src2;
};

// A row span that was plain background when the block was built.
struct BgRun
{
	int y, x0, x1;
	uint16 c;
};

// A translated block, painted while its original text is still on screen.
struct Replacement
{
	Geometry geo;
	Rect probe;                  // the original text, frame coords
	uint64 probe_hash = 0;
	std::vector<Rect> probes;    // its lines, checked one by one (a cursor or a
	std::vector<uint64> probe_hashes;   // blinking arrow between them is no change)
	std::vector<BgRun> keep_bg;  // painted-over background that must stay so
	std::vector<Rect> markers;   // the game's cursors and arrows, left alone
	std::vector<Page> pages;
	int page_frames = 180;
	std::string source, translation;
};

// Same shapes hash the same whatever their colours (palette animation).
uint64 HashPixels(const uint16 *p, int pitch, int w, int h);

// What the port's text renderer hands back: glyph pixels laid out in lines.
struct TextMask
{
	int w = 0, h = 0;
	int line_h = 0, lines = 0;
	std::vector<uint8> ink;      // w * h, 1 = glyph
};

// Lays utf8 out in lines no wider than max_w frame pixels with glyphs px
// pixels tall (dx/dy scale both to the frame's density), no anti-aliasing;
// pitch (frame pixels) spaces the lines like the game's, 0 = the font's own.
typedef std::function<bool(const std::string &utf8, int px, int max_w,
                           int dx, int dy, bool rtl, int pitch, TextMask &out)> Rasterizer;

struct LayoutOptions
{
	int min_px = 8;      // smallest glyph height tried, in game pixels
	bool rtl = false;
	int page_frames = 180;
};

// Text the game wrote into a plain box (a dialogue window, a menu, a black
// screen): one colour fills the box, glyph-sized blobs sit on it in lines.
struct TextBox
{
	Rect box;            // the box's plain colour, frame coords
	uint16 bg = 0;
	Rect text;           // all of its glyphs: replaced as one block
	Rect room;           // where a translation may go (art beside it left out)
	int line_h = 0;
	int line_pitch = 0;  // from one line's top to the next, 0 = one line
	uint16 fg = 0;
	std::vector<Rect> lines;    // each line's text, top to bottom
	std::vector<Rect> markers;  // cursors and arrows beside the text: left alone
	bool list = false;          // separate items (a menu): translated line by line
	bool vertical = false;      // lines are columns, right to left
	bool inpaint = false;       // no plain fill (over a picture): erased from beside each glyph
	bool striped = false;       // its fill changes colour each scanline (an HDMA gradient)
	std::vector<uint16> ink;    // inpaint: all its glyphs' colours (body, outline, shading); empty = fg
};

// Every text box on screen, found from the pixels alone.
std::vector<TextBox> FindTextBoxes(const Snapshot &snap);

// Builds the paint for one block: the source text (frame coords; line_h its
// line height) erased with its background, the translation drawn in the
// game's text colour with its drop shadow or outline when it has one. Shrinks
// the text to fit, grows into the empty part of the box, and pages what still
// doesn't fit. With a box, all of its text is replaced and only its room is
// used; without one, a block that doesn't look like text is refused.
bool BuildReplacement(const Snapshot &snap, const Rect &text, int line_h,
                      const std::string &translation, const LayoutOptions &opt,
                      const Rasterizer &raster, Replacement &out, const TextBox *box = nullptr);

// Pulls a rough box (a vision model's) onto the text pixels inside it.
Rect SnapToText(const Snapshot &snap, const Rect &rough);

// A box for text a vision model found (rough line rects) where the pixels
// show no box (over a picture, a textured window): its glyphs are every colour
// common in its lines and rare just around them, erased from beside each one.
// False if no such pixels.
bool TextBoxFor(const Snapshot &snap, const std::vector<Rect> &rough, bool vertical, TextBox &out);

// One character of a line: its ink (frame coords), its exact pixels as a
// key, and the empty run along the line before it. A game's font learned
// this way reads lines it has shown before without a model.
struct GlyphCell
{
	Rect r;
	uint64 key = 0;
	int gap = 0;
};

// A line read as `chars` characters (spaces left out) split into them; empty
// when its ink doesn't split that way. `even`: a monospaced script's (kana,
// kanji), whose touching glyphs may be cut into equal cells.
std::vector<GlyphCell> SplitLine(const Snapshot &snap, const TextBox &box, const Rect &line, int chars, bool even);

// A line tiled from its start with known glyphs: at each first ink, the
// longest of `lengths` (along the line, longest first) whose key `known`
// holds. Empty when a piece matches none.
std::vector<GlyphCell> TileLine(const Snapshot &snap, const TextBox &box, const Rect &line,
                                const std::function<bool(uint64)> &known, const std::vector<int> &lengths);

// The game picture of the current content in a frame of this size.
Geometry CurrentGeometry(int frame_w, int frame_h);

class Overlay
{
public:
	// Whether the reader can take a snapshot now (checked before copying).
	std::function<bool()> ready;
	// Hands the reader a snapshot; it moves from it and returns true, or
	// leaves it and returns false.
	std::function<bool(Snapshot &)> submit;

	void SetAuto(bool on)              { auto_scan = on; }
	void SetMinInterval(int frames)    { min_interval = frames < 1 ? 1 : frames; }
	void RequestScan()                 { scan_requested = true; }
	void SetPeek(bool on)              { peek = on; }
	bool Peeking() const               { return peek; }
	size_t ActiveCount() const         { return active.size(); }

	// Drops every block and the change history (game, language, settings).
	void Clear();
	// Finished blocks from the reader; any thread.
	void AddResults(std::vector<Replacement> &&r);

	// The gfx.cpp hook: validate, watch, maybe scan, paint.
	void OnFrame(uint16 *screen, int pitch, int w, int h);

	// While paused (GFX.Screen holds the shown frame): put the clean pixels
	// back, take what the reader sent, paint again unless peeking. The port
	// repaints the window afterwards.
	void Recomposite();
	// While paused: "translate now" on the frame that is shown.
	void ScanPaused();
	// Puts the clean pixels back into GFX.Screen (turning off, peeking).
	void Restore();

private:
	struct Active
	{
		Replacement r;
		std::vector<uint16> clean;   // what was under the paint
		std::vector<uint16> live;    // this frame's colours for the page
		Rect painted;
		bool is_painted = false;
	};

	void ResetGrid(const Geometry &g);
	void UpdateGrid(const uint16 *screen, int pitch);
	bool TrySubmit(const uint16 *screen, int pitch, bool forced);
	bool OnlyMarkersChanged(const uint16 *screen, int pitch) const;
	void TakePending(const uint16 *screen, int pitch);
	void Validate(const uint16 *screen, int pitch);
	void Paint(uint16 *screen, int pitch);

	bool auto_scan = true;
	bool scan_requested = false;
	bool peek = false;
	int min_interval = 15;

	Geometry geo;
	uint64 frame_no = 0;
	uint64 last_submit = 0;
	uint32 serial = 0;

	// Change grid over the game picture, one cell per 16x16 game pixels.
	int cols = 0, rows = 0, cw = 16, ch = 16;
	std::vector<uint64> cell_now, cell_prev, cell_scanned;
	std::vector<uint32> cell_history;   // bit n: changed n frames ago
	std::vector<uint16> scanned_px;     // the picture last sent for reading
	// Spots going back and forth between two pictures (a blinking hand).
	std::vector<uint16> grid_px;        // the last frame
	std::vector<uint64> cell_before;    // a cell's picture before its last change
	std::vector<Rect> cell_flip;        // the pixels its changes touched
	std::vector<uint8> cell_blink;      // times it went back to that picture
	std::vector<Rect> Blinks() const;

	std::vector<Active> active;
	std::mutex pending_lock;
	std::vector<Replacement> pending;
};

Overlay &TheOverlay();

// Installs or removes the gfx.cpp frame hook (S9xTranslateHook, gfx.h).
void Install(bool on);

}

#endif
