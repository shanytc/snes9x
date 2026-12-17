/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

// Video > Translate's Scan Game: learns how a game stores its text by watching
// it print (the routine reading the script, its codes, commands and font), then
// decodes the whole script straight from the ROM.

#ifndef _TEXTSCAN_H_
#define _TEXTSCAN_H_

#include "snes9x.h"
#include <atomic>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace S9xTr
{
struct ScanCommand
{
	enum { LINE, PAGE, VALUE };
	int kind = LINE;   // PAGE: the game waits after it; VALUE: it prints a name or number
	int params = 0;    // bytes after the code that belong to it
};

// One 8x8 tile of a glyph drawn from VRAM.
struct ScanCell
{
	int row, col, dtile;
};

// A glyph as the game drew it on screen (FONT_PICS), 1 = ink.
struct ScanPic
{
	int w = 0, h = 0;
	std::vector<uint8> ink;
};

struct ScanRules
{
	enum { FONT_NONE, FONT_ROM, FONT_VRAM, FONT_PICS };
	uint32 reader_pc = 0;   // the routine that reads the script
	int width = 1;          // bytes per code
	std::map<uint32, ScanCommand> commands;
	std::set<uint32> seen;           // glyph codes seen printed
	uint32 glyph_lo = 0, glyph_hi = 0;
	std::vector<uint32> starts;      // ROM offsets printing was seen to start at
	// Width 1: a lead byte and the byte after it are one glyph (code lead << 8 | next).
	std::set<uint32> leads;
	uint32 record = 0;               // strings read whole, no end code: this many cells each
	int wrap = 0;                    // lines wrap by themselves (no line code) at this many cells
	std::map<uint32, uint32> freq;   // how often each letter came up in the text seen read
	std::map<uint32, ScanPic> pics;  // FONT_PICS: the letters seen, as drawn

	int font = FONT_NONE;
	// FONT_ROM: glyph bytes at font_base + (code >> font_shift) * glyph_size.
	uint32 font_base = 0;
	int font_shift = 0, glyph_size = 0, layout = 0;
	// FONT_VRAM: 8x8 tiles numbered code + tile_delta + cell.dtile at char_base.
	int tile_delta = 0, bpp = 2;
	uint32 char_base = 0;
	std::vector<ScanCell> cells;
	std::vector<uint8> vram;   // VRAM as it was while text showed (not in Save)

	bool IsGlyph(uint32 code, size_t rom_size) const;
	// The code at rom[at] and the bytes it takes (a lead's glyph two, a command's its params).
	uint32 CodeAt(const uint8 *rom, size_t size, size_t at, size_t &len) const;
	// Codes drawing the same picture share a key: the font is read by key.
	uint32 Key(uint32 code) const { return font == FONT_ROM ? code >> font_shift : code; }
	// The glyph's pixels, 1 = ink.
	bool Draw(const uint8 *rom, size_t rom_size, uint32 code, std::vector<uint8> &ink, int &w, int &h) const;
	// The 8 px cells each code below `values` takes across (one unseen: as most of its kind).
	void CellWidths(std::vector<uint8> &out, uint32 values) const;
	std::string Save() const;
	bool Load(const std::string &text);
};

constexpr uint32 kScanLine = 0xFFFFFFFFu, kScanValue = 0xFFFFFFFEu;

// One stretch the game prints before waiting for the player.
struct ScanPage
{
	uint32 start = 0, end = 0;   // ROM offsets
	uint32 last = 0;             // its last code's offset: the reader past it, the page is all printed
	std::vector<uint32> codes;   // glyph codes, kScanLine, kScanValue
};

// How much a glyph picture hangs together (strokes, and across its tiles' seams).
double GlyphScore(const std::vector<uint8> &ink, int w, int h);

// Every stretch of the ROM that decodes as the game's text, in ROM order.
std::vector<ScanPage> ScanRom(const ScanRules &r, const uint8 *rom, size_t size);

class Scanner
{
public:
	enum { IDLE, FINDING, CHECKING, LEARNED };

	// Any thread: asks the emulation thread to start or stop learning, or to
	// follow the game's reader during play (NULL: stop).
	void Learn(bool on);
	void Track(const ScanRules *r);
	void Stop();                       // both, and the hook goes
	int Phase() const { return phase_.load(); }
	int Letters() const { return letters_.load(); }   // letters understood so far
	bool Tracking() const { return tracking_.load(); }

	// Emulation thread.
	bool TakeRules(ScanRules &out, std::vector<uint8> &rom);   // the learned rules, once
	bool HasRules() const { return rules_ready_; }             // learned (still learning more till taken)
	size_t Pictures() const { return pics_.size(); }           // different pictures seen so far
	uint64 Fresh() const { return fresh_; }                     // codes watched routines read for the first time
	void Jumped();                                              // the game went back to a saved state
	int64 Position() const { return position_; }              // last script offset read, -1 none
	int IdleFrames() const { return (int)(frame_ - moved_frame_); }   // since the reader last read
	const std::vector<std::vector<uint32>> &Values() const { return values_; }   // keys printed by VALUE codes this page
	void OnRead(const uint8 *p, int bytes);
	void OnWrite(const uint8 *p, int bytes);
	void EndFrame();

private:
	struct PcStat
	{
		uint32 last = 0, next = 0, frame = 0;
		int cont = 0, reads = 0, words = 0;
		int run = 0, bursts = 0;   // reads in sequence this frame; frames with a string's worth
	};
	struct Write
	{
		uint32 off;    // WRAM
		uint16 val;
		uint8 bytes;
	};
	struct Event
	{
		uint32 frame, off, val;   // val: the two bytes at off
		std::vector<std::pair<uint32, uint32>> runs;   // ROM read by other routines after it: start, length
		std::vector<Write> writes;                     // WRAM written after it (its glyph's tilemap entries)
	};
	struct Run
	{
		uint32 pc = 0, start = 0, len = 0;
	};
	// A routine that reads the ROM in sequence (as it goes, or a string at once): maybe the text's.
	struct Cand
	{
		uint32 pc = 0;
		int width = 1;
		std::vector<Event> events;
		std::unordered_set<uint32> offs;   // read before: a redraw adds nothing
		bool skipping = false;             // reading again what it read before
		Run run;
		uint32 since = 0, checked = 0;     // frame it was taken on; events at its last look
		uint32 last_event = 0;             // frame it last read a code
		int letters = 0;
		int hints = 0;                     // codes with pictures that came up with them
	};
	// A picture that came up in a tilemap cell (8x8 colour indices; pics_[0] is blank).
	struct Shown
	{
		uint8 bg;
		uint16 cell;
		uint32 pic;
		uint16 entry;   // the tilemap entry showing it
	};
	struct FrameShown
	{
		uint32 frame;
		std::vector<Shown> cells;
	};
	struct NewTile
	{
		uint8 bg;
		uint16 cell;   // screen * 1024 + row * 32 + col
		uint16 tile;
	};
	struct FrameTiles
	{
		uint32 frame;
		std::vector<NewTile> tiles;
	};

	void Reset();
	void InstallHook();
	void DiffTiles(std::vector<NewTile> &out, int only_bg);
	static void FinishRun(Cand &c);
	void Watch();
	void Judge();
	bool Analyze(Cand &c, ScanRules &out, int &letters);
	bool Associate(Cand &c, ScanRules &out, int &letters, bool exact);
	void ShowCells();
	uint32 PicOf(int bg, uint16 entry, int bpp, uint32 name_base);

	std::atomic<int> request_{ 0 };    // 1 learn, 2 stop learning, 3 stop all
	std::atomic<int> phase_{ IDLE };
	std::atomic<int> letters_{ 0 };
	std::atomic<bool> tracking_{ false };
	std::mutex lock_;
	bool track_pending_ = false;
	ScanRules track_next_;
	bool rules_ready_ = false;
	ScanRules rules_;

	uint32 frame_ = 0, phase_frame_ = 0;
	std::unordered_map<uint32, PcStat> pcs_;
	std::set<uint32> tried_;
	std::unordered_map<uint32, int> rested_;   // made way while quiet: its score then
	uint64 fresh_ = 0;
	uint32 winner_ = 0;                        // the text's reader, once found: watched alone
	std::vector<Cand> cands_;
	std::vector<FrameTiles> tiles_;
	std::vector<uint8> vram_prev_;
	// Every BG cell's picture, and the frames pictures came up in.
	std::vector<std::vector<uint8>> pics_;
	std::unordered_map<uint64, uint32> pic_ids_;
	std::vector<uint32> cell_pic_[4];
	std::vector<uint16> cell_entry_[4];
	uint32 cell_layout_[4] = {};
	std::vector<std::pair<uint32, uint32>> slot_[4];   // per tile: frame looked at, picture
	std::deque<FrameShown> shown_;

	// Following the reader during play.
	ScanRules trk_;
	int64 position_ = -1;
	uint32 moved_frame_ = 0;
	uint32 last_off_ = 0xFFFFFFFFu;
	bool page_ended_ = false, capturing_ = false;
	Run cap_run_;
	std::vector<uint32> cap_keys_;
	std::vector<std::vector<uint32>> values_;
};

Scanner &TheScanner();

// Scan Game's play, unseen (emulation thread, the pads the caller's to override): from
// the game as it is, then from power-on, presses that bring up something never shown
// are followed up, from frozen copies to go back to, until the text's rules are learned
// or `frames` are played. tick(percent) now and then; false stops. The game is left
// wherever play got to: the caller restores it.
bool ScanExplore(int frames, const std::function<bool(int)> &tick, ScanRules &rules, std::vector<uint8> &rom);
}

#endif
