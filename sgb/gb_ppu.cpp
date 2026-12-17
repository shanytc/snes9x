/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

// Game Boy PPU — per-pixel implementation (one render call per dot).
//
// Timing (T-cycles, per Pan Docs):
//   line = 456 dots, split as
//     mode 2 (OAM scan)       : 80 dots
//     mode 3 (pixel transfer) : 172 + sprite_count*6 + (SCX & 7) dots
//                               (12-dot setup + 6 dots per OAM-scan-hit
//                               sprite + 1 dot per pixel the BG fetcher
//                               has to discard for SCX-fine alignment,
//                               then 160 pixels emit, total 172..239)
//     mode 0 (HBlank)         : 204 - sprite_count*6 - (SCX & 7) dots
//   144 visible lines + 10 VBlank lines = 154 total. Frame = 70224 dots.
//
// Mode 3 timing model:
//   The first 12 dots of mode 3 are setup (BG fetcher fills its 16-pixel
//   shift register with two tiles before pixel 0 emits). On lines with
//   sprites, the fetcher additionally stalls ~6 dots per sprite covering
//   the scanline while reading sprite tile data. When SCX is not
//   tile-aligned (SCX & 7 != 0), the fetcher discards (SCX & 7) pixels
//   from the first tile before emitting pixel 0 — each discarded pixel
//   costs 1 dot. Pixels start emitting at
//     mode_clock = 12 + sprite_count*6 + (SCX & 7)
//   and the LAST pixel emits 160 dots later. Mode 0 shrinks by the same
//   total to keep the scanline at 456 dots. We model the stall as a
//   single upfront block (computed at mode 2 → 3 transition from
//   sprite_count and the SCX latched at that boundary) rather than the
//   per-sprite-position pipeline — close enough that STAT-IRQ handler
//   writes land at the same effective pixel boundary as real HW.
//
// PpuStep iterates one GB t-cycle at a time. During mode 3 the renderer
// emits ONE pixel per dot (RenderPixel), re-sampling LCDC/SCX/SCY/OBP0/
// OBP1/WY at each pixel — this catches mid-LY register writes that some
// games use for parallax (Animaniacs cloud strip), palette effects, and
// partial-line scroll. WX is an exception: it is latched at mode 2 → 3
// and held for the line, so STAT-handler-driven mid-mode-3 writes apply
// to the NEXT line. This matches the 8-dot tile-boundary granularity
// real DMG uses for window engage (rather than per-pixel). Without WX
// latching, games that toggle WX from a STAT IRQ to engage/disengage
// the window for a dialog overlay (One Piece - Maboroshi no Grand Line)
// tear the boundary scanlines. BGP is also latched at mode 2 → 3 but a
// write landing during mode 3 re-latches immediately (applies from the
// current pixel on) — see Ppu::latched_bgp for the Initial D Gaiden /
// RoboCop trade-off this resolves.
//
// OBJ-over-BG priority: the per-pixel BG raw value (scanline_bg_raw) is
// tracked alongside the palette-mapped framebuffer so SampleSpritePixel
// can respect the "BG wins when BG color != 0" flag.
//
// STAT IRQ uses edge detection: the four sources (LYC match / mode 2 /
// mode 1 / mode 0) are ORed into a single "stat line"; we raise
// IRQ_LCDSTAT only on the 0 → 1 transition, matching real HW's single-
// wire behavior.

#include "gb_ppu.h"
#include "gb_memory.h"
#include "gb_knob.h"
#include "gb_cart.h"
#include "gb_joypad.h"
#include "gb_kisslink.h"
#include "gb_tvremote.h"
#include "gb_irpet.h"
#include "gb_cpu.h"
#include "sgb.h"

#include <cstring>
#include <string>
#include <utility>
#include <initializer_list>

// Per-dot helpers that must stay inside their one hot caller.
#if defined(_MSC_VER)
#define SGB_HOT_INLINE __forceinline
#elif defined(__GNUC__)
#define SGB_HOT_INLINE inline __attribute__((always_inline))
#else
#define SGB_HOT_INLINE inline
#endif
#include <cstdio>
#include <cstdlib>

namespace SGB {

namespace {

// Mode 3 base lengths; per-scanline length shifts by p.mode3_sprite_stall.
constexpr int32_t MODE2_DOTS        = 80;
constexpr int32_t MODE3_DOTS        = 172;
constexpr int32_t MODE0_DOTS        = 204;
constexpr int32_t MODE3_SETUP_DOTS  = GB_MODE3_SETUP_DOTS;
constexpr int32_t SPRITE_STALL_DOTS = 6;

// The mode-2 STAT source is a pulse at the scanline boundary, not a level
// held across all 80 OAM-scan dots: SameBoy asserts its mode_for_interrupt
// = 2 around the LY increment and drops it to "no source" a T-cycle later
// (Core/display.c, "The OAM STAT interrupt occurs 1 T-cycle before STAT
// actually changes"). Holding it for the whole mode makes any STAT write
// landing in OAM scan look like an active source, and the DMG STAT-write
// quirk then fires an interrupt real hardware never would.
constexpr int32_t OAM_IRQ_DOTS = 4;
constexpr int32_t LINE_DOTS  = MODE2_DOTS + MODE3_DOTS + MODE0_DOTS;  // 456
constexpr int32_t VISIBLE_LINES = 144;
constexpr int32_t TOTAL_LINES   = 154;

// VBlank IF latches at the LY=144 dot minus this lead: cpu->t_cycles stamps
// instruction START but DMG samples IF on the LAST M-cycle (-8..-20 all match SameBoy).
static int64_t GB_VBLANK_IRQ_OFFSET = 7;   // env ACID_VB while tuning

// A timing knob of the dot-exact grid, with its own double-speed value
// (NAME_DS, default = NAME: the hardware edges sit on CPU cycles, so their
// dot offsets differ by speed) and its own DMG value (NAME_D).
struct SpeedKnob
{
	int ss, ds, dmg;
	constexpr int operator()(bool double_speed) const { return double_speed ? ds : ss; }
	constexpr int at(const Ppu &p) const { return !p.cgb ? dmg : p.ds ? ds : ss; }
};
ACID_CONSTEXPR SpeedKnob CgbKnob(const char *name, int def)
{
	const int ss = AcidKnob(name, def);
	return { ss, AcidKnob(name, ss, "_DS"), AcidKnob(name, ss, "_D") };
}

// Line points the per-dot code and the idle-dot batch (PpuIdleDots) share.
ACID_CONST SpeedKnob kVlyc   = CgbKnob("ACID_VLYC", 0);      // VBlank: dots before the line end LY moves on
ACID_CONST SpeedKnob kF153c  = CgbKnob("ACID_F153C", 4);     // line 153: clock where LY reads 0
ACID_CONST SpeedKnob kSevLc0 = CgbKnob("ACID_SEV_LC0", 6);   // scan/VBlank clock where LY changes
ACID_CONST SpeedKnob kSevO2  = CgbKnob("ACID_SEV_O2", 0);    // STAT event point offsets, dots
ACID_CONST SpeedKnob kSevO20 = CgbKnob("ACID_SEV_O20", 0);
ACID_CONST SpeedKnob kSevO1  = CgbKnob("ACID_SEV_O1", 0);
ACID_CONST SpeedKnob kSevOl  = CgbKnob("ACID_SEV_OL", 0);
ACID_CONST SpeedKnob kSevOl0 = CgbKnob("ACID_SEV_OL0", 0);
ACID_CONST SpeedKnob kWya    = CgbKnob("ACID_WYA", 0);       // OAM scan: clocks of the WY samples
ACID_CONST SpeedKnob kWyb    = CgbKnob("ACID_WYB", 4);
ACID_CONST SpeedKnob kWy0    = CgbKnob("ACID_WY0", 8);
// ACID_WYWE=n: the sample before the line change takes the enable bit as
// landed, n-1 dots on (0: as the timing logic sees it).
ACID_CONST SpeedKnob kWywe   = CgbKnob("ACID_WYWE", 0);
ACID_CONST int kScanLcdOn = AcidKnob("ACID_LCDON", 1);       // OAM scan: dots past 80 the STAT flip waits
ACID_CONST int kScanXv    = AcidKnob("ACID_XV", 7);
ACID_CONST int kScanXvc   = AcidKnob("ACID_XVC", kScanXv);

// The DMG runs on the same dot-exact grid as the CGB when asked to.
inline bool DmgGrid()
{
	static ACID_CONST int on = AcidKnob("ACID_DMGX", 0);
	return on != 0;
}
inline bool Grid(const Ppu &p) { return p.cgb || DmgGrid(); }

} // namespace

// CGB: the pixel clock leads the CPU-visible grid by a few dots.
int PpuCgbLead(const Ppu &p, bool double_speed)
{
	static ACID_CONST SpeedKnob leadc = CgbKnob("ACID_LEADC", 0);
	if (!p.cgb) return DmgGrid() ? leadc.dmg : 0;
	return leadc(double_speed);
}

static bool BlobPalUnit(const Memory &mem);

namespace {
inline uint8_t ApplyPalette(uint8_t palette, uint8_t color_idx)
{
	// BGP/OBP0/OBP1 are 2-bit mappings packed into 8 bits:
	//   bits 1:0 = shade for color 0, 3:2 for color 1, 5:4 for color 2, 7:6 for color 3.
	return static_cast<uint8_t>((palette >> (color_idx * 2)) & 0x03);
}

static bool IrqViewOn()
{
	static ACID_CONST int on = AcidKnob("ACID_IRQV", 0);
	return on != 0;
}

// CGB: the STAT interrupt line as the interrupt logic sees it. Each source
// switches at its own dot of the line and a register write takes a few dots
// to count (Gambatte hwtests m0enable/, m2enable/, lycEnable/, m1/).
// sym: LYC as the mode sources see it for blocking - one latency both ways.
static bool StatViewLine(const Ppu &p, uint8_t stat, bool sym = false)
{
	static ACID_CONST SpeedKnob k2 = CgbKnob("ACID_IV2", 2);    // mode-2 source: OamScan clock it rises at
	static ACID_CONST SpeedKnob k20 = CgbKnob("ACID_IV20", 4);   // same on line 0 out of VBlank
	static ACID_CONST SpeedKnob k0 = CgbKnob("ACID_IV0", 1);    // mode-0 source: HBlank clock it rises at
	static ACID_CONST SpeedKnob k0e = CgbKnob("ACID_IV0E", 3);   // ... and the next line's clock it holds to
	static ACID_CONST SpeedKnob k1 = CgbKnob("ACID_IV1", 4);    // mode-1 source: line-144 clock it rises at
	static ACID_CONST SpeedKnob kl = CgbKnob("ACID_IVL", 8);    // LYC compare lag behind an LY change
	static ACID_CONST SpeedKnob kl0 = CgbKnob("ACID_IVL0", 8);   // same for line 153's wrap to 0
	static ACID_CONST SpeedKnob kwl = CgbKnob("ACID_IVWL", 6);   // dots before an LYC write counts
	static ACID_CONST int d0l = AcidKnob("ACID_D0L", 0);
	bool line = false;
	if (stat & 0x78)
	{
		// An LYC write that creates a match needs longer to count than one
		// that removes it (ACID_IVWLD < ACID_IVWL): in between, neither
		// value matches.
		static ACID_CONST SpeedKnob kwld = CgbKnob("ACID_IVWLD", -1);
		const int64_t lyc_age = p.dot_time - p.lyc_wr_dot;
		const bool lyc_split = !sym && kwld.at(p) >= 0 && lyc_age >= kwld.at(p) && lyc_age < kwl.at(p);
		const uint8_t lyc = (lyc_age >= kwl.at(p)) ? p.lyc : p.lyc_prev;
		const int  clk  = p.mode_clock;
		const bool wrap = p.mode == PpuMode::OamScan && p.ly == 0 && !p.lcdon_first;
		const bool l144 = p.mode == PpuMode::VBlank && p.ly == VISIBLE_LINES;
		if (stat & 0x40)
		{
			const bool wrap0 = p.ly == 0 && p.ly_prev == 153 && p.mode == PpuMode::VBlank;
			// The source lets go of the old line a dot or so before the new
			// one takes over (ACID_IVLG), so an interrupt can follow on.
			static ACID_CONST SpeedKnob klg = CgbKnob("ACID_IVLG", 0);
			uint8_t cmp = p.ly;
			bool gap = false;
			if (p.ly == p.ly_prev + 1 || wrap0)
			{
				const int64_t dt  = p.dot_time - p.ly_change_dot;
				const int     lag = wrap0 ? kl0.at(p) : kl.at(p);
				if (dt < lag - klg.at(p)) cmp = p.ly_prev;
				else if (dt < lag)        gap = true;
			}
			if (!gap && cmp == lyc && !(lyc_split && cmp != p.lyc)) line = true;
		}
		if ((stat & 0x20) && !line)
		{
			// The mode-2 source is a short pulse at the start of the scan.
			static ACID_CONST SpeedKnob k2w = CgbKnob("ACID_IV2W", 0);
			const int on = wrap ? k20.at(p) : k2.at(p);
			if (p.mode == PpuMode::OamScan && !p.lcdon_first && clk >= on &&
			    (k2w.at(p) <= 0 || clk < on + k2w.at(p)))
				line = true;
			else if (l144 && clk >= k2.at(p) && clk < k2.at(p) + 4)
				line = true;                     // the pulse that opens VBlank
		}
		if ((stat & 0x10) && !line)
		{
			if (p.mode == PpuMode::VBlank && !(l144 && clk < k1.at(p))) line = true;
			else if (wrap && clk < k20.at(p))                            line = true;
		}
		if ((stat & 0x08) && !line)
		{
			if (p.mode == PpuMode::HBlank)
				line = clk >= k0.at(p) + (p.lcdon_line ? d0l : 0);
			else if (p.mode == PpuMode::OamScan && !wrap && !p.lcdon_first)
				line = clk < k0e.at(p);
			else if (l144)
				line = clk < k1.at(p);
		}
	}
	return line;
}

static void CgbStatIrqView(Ppu &p, Memory &mem)
{
	static ACID_CONST SpeedKnob kws = CgbKnob("ACID_IVWS", 2);   // dots before a STAT write counts
	const uint8_t stat = (p.dot_time - p.stat_wr_dot >= kws.at(p)) ? p.stat : p.stat_prev;
	const bool line  = StatViewLine(p, stat);
	const bool lineb = StatViewLine(p, stat, true);
	// A rising edge counts unless the line was already held up as the mode
	// sources see it (a late LYC write still blocks them for a while).
	if (line && !p.irqv_line && !p.irqv_line_b)
	{
		mem.if_ = static_cast<uint8_t>(mem.if_ | IRQ_LCDSTAT);
		mem.ppu_irq_dot = p.dot_time;
	}
	p.irqv_line   = line;
	p.irqv_line_b = lineb;
}

// The mode-2 STAT source, live only for the pulse at the top of the line.
inline bool OamIrqActive(const Ppu &p)
{
	return p.mode == PpuMode::OamScan && p.mode_clock < OAM_IRQ_DOTS;
}

void RecomputeStatLine(Ppu &p, Memory &mem, bool defer_irq = false)
{
	// Rebuild the low 3 bits of STAT (mode + LYC coincidence). With the LCD
	// off the PPU comparator is frozen, so the coincidence flag latches the
	// value it held when the LCD was disabled rather than being recomputed
	// from the parked LY. Mr. Do! disables the LCD at line 145 (LYC=145
	// match set), loads VRAM, then re-waits for that same match while the
	// LCD is still off before re-enabling it; recomputing here would see
	// LY(0) != LYC(145), clear bit 2 and hang the wait forever.
	const bool lyc_match = (p.ly == p.lyc) && !p.lyc_relatch;
	uint8_t new_stat = static_cast<uint8_t>((p.stat & 0xF8) | static_cast<uint8_t>(p.mode));
	if (p.lcdc & 0x80)
	{
		if (lyc_match) new_stat |= 0x04;
	}
	else
	{
		new_stat |= static_cast<uint8_t>(p.stat & 0x04);
	}
	p.stat = new_stat;

	// Compute the combined IRQ line from the four source-enable flags.
	// When the LCD is off (LCDC.bit7 = 0), real DMG holds the STAT IRQ
	// line low regardless of the source-enable bits and the PPU state
	// (mode/LY/LYC are parked). PpuStep mirrors this by forcing mode 0 /
	// LY=0 with the LCD off, but writes to FF41/FF44/FF45 also call
	// RecomputeStatLine — without this LCDC guard those writes would see
	// "mode 0 active + bit 3 enabled" or "LY=LYC=0 + bit 6 enabled" and
	// raise a STAT IRQ that real hardware never fires while the LCD is
	// disabled. Zerd no Densetsu's bank-1 init exposed this: it writes
	// STAT.bit6 inside a DI region with the LCD off via $02CF; without
	// the guard the spurious raise leaks into the post-EI flow.
	bool line_high = false;
	if (p.lcdc & 0x80)
	{
		if ((p.stat & 0x40) && lyc_match)                       line_high = true;
		if ((p.stat & 0x20) && OamIrqActive(p) && !p.lcdon_first) line_high = true;
		if ((p.stat & 0x10) && p.mode == PpuMode::VBlank)        line_high = true;
		if ((p.stat & 0x08) && p.mode == PpuMode::HBlank)        line_high = true;
	}
	else if ((p.stat & 0x40) && (p.stat & 0x04))
	{
		// LCD off: the comparator is frozen but its latched flag still
		// drives the LYC source, so re-enabling with a still-true match
		// produces no fresh edge (mooneye stat_lyc_onoff round 2).
		line_high = true;
	}

	// CGB with the interrupt-line view: the view owns the IRQ; with the LCD
	// off it simply follows the frozen level.
	if (Grid(p) && IrqViewOn())
	{
		if (!(p.lcdc & 0x80)) p.irqv_line = p.irqv_line_b = line_high;
		p.stat_line_high = line_high;
		return;
	}
	// Rising edge on the combined line raises LCDSTAT IRQ.
	if (line_high && !p.stat_line_high)
	{
		if (defer_irq)
		{
			static ACID_CONST int d2 = AcidKnob("ACID_D2", 7);
			static ACID_CONST int d0 = AcidKnob("ACID_D0", 0);
			static ACID_CONST int dv = AcidKnob("ACID_DV", 9);
			static ACID_CONST int dl = AcidKnob("ACID_DL", -1);
			static ACID_CONST SpeedKnob dlck = CgbKnob("ACID_DLC", dl);
			static ACID_CONST SpeedKnob d2ck = CgbKnob("ACID_D2C", d2);
			static ACID_CONST SpeedKnob d0ck = CgbKnob("ACID_D0C", d0);
			static ACID_CONST SpeedKnob dvck = CgbKnob("ACID_DVC", dv);
			const int dlc = dlck.at(p), d2c = d2ck.at(p);
			const int d0c = d0ck.at(p), dvc = dvck.at(p);
			// An edge driven purely by the LYC comparator reaches IF one
			// dot before the mode-2 source (daid ppu_scanline_bgp's
			// halt-wake grid is anchored to it, unquantized).
			const bool lyc_driven = (p.stat & 0x40) && lyc_match &&
				!(((p.stat & 0x20) && OamIrqActive(p) && !p.lcdon_first) ||
				  ((p.stat & 0x10) && p.mode == PpuMode::VBlank) ||
				  ((p.stat & 0x08) && p.mode == PpuMode::HBlank));
			// The CGB enable line's pipeline ends a few dots early (see M3XL).
			static ACID_CONST int d0l = AcidKnob("ACID_D0L", 0);
			int d = (p.mode == PpuMode::OamScan) ? (Grid(p) ? d2c : d2)
			      : (p.mode == PpuMode::HBlank)  ? (Grid(p) ? d0c + (p.lcdon_line ? d0l : 0) : d0)
			      :                                (Grid(p) ? dvc : dv);
			// Chosen per call, not cached: DMG and CGB want different
			// delays and cores can run different models at the same time.
			// LYC=0 matches on line 153's early wrap, which has its own lead.
			static ACID_CONST SpeedKnob dl0ck = CgbKnob("ACID_DL0C", -1);
			const bool wrap0 = p.ly == 0 && p.ly_prev == 153 && p.mode == PpuMode::VBlank;
			const int dl0c = dl0ck.at(p);
			const int dl_now = !Grid(p) ? dl : (wrap0 && dl0c >= 0) ? dl0c : dlc;
			if (lyc_driven && dl_now >= 0)
				d = dl_now;
			if (d <= 0)
				mem.if_ = static_cast<uint8_t>(mem.if_ | IRQ_LCDSTAT);
			else if (p.stat_irq_delay == 0)
				p.stat_irq_delay = d;
		}
		else
			mem.if_ = static_cast<uint8_t>(mem.if_ | IRQ_LCDSTAT);
	}
	p.stat_line_high = line_high;
}

// Re-latch the LY==LYC comparator at a scanline boundary. First recompute
// with the coincidence suppressed (drops the STAT line if LYC was the only
// source holding it high), then the caller's end-of-step RecomputeStatLine
// re-asserts it so a still-valid LY==LYC match produces a fresh 0->1 edge.
// Models the real-hardware "LyForCompare briefly = -1" window that lets a
// chained-LYC raster effect keep firing even while the HBlank STAT IRQ holds
// the line high otherwise. See Ppu::lyc_relatch.
inline void RelatchLyc(Ppu &p, Memory &mem)
{
	p.lyc_relatch = true;
	RecomputeStatLine(p, mem, true);
	p.lyc_relatch = false;
}

// Sample one BG pixel at (x, ly) using the CURRENT register values.
// Inlined so the per-dot path doesn't pay function-call overhead per pixel.
inline uint8_t SampleBgPixel(const Ppu &p, int x)
{
	const uint16_t map_base  = (p.lcdc & 0x08) ? 0x1C00 : 0x1800;
	const bool     tiles_un  = (p.lcdc & 0x10) != 0;
	const uint8_t  bg_y      = static_cast<uint8_t>(p.ly + p.fetch_scy);
	const uint32_t tile_row  = bg_y >> 3;
	const uint32_t fine_y    = bg_y & 7;
	const uint8_t  bg_x      = static_cast<uint8_t>(x + p.scx);
	const uint32_t tile_col  = bg_x >> 3;
	const uint32_t fine_x    = bg_x & 7;

	const uint8_t tile_num = p.vram[map_base + (tile_row * 32) + tile_col];

	uint16_t tile_addr;
	if (tiles_un)
		tile_addr = static_cast<uint16_t>(tile_num * 16);
	else
		tile_addr = static_cast<uint16_t>(0x1000 + static_cast<int8_t>(tile_num) * 16);
	tile_addr = static_cast<uint16_t>(tile_addr + fine_y * 2);

	const uint8_t lo  = p.vram[tile_addr];
	const uint8_t hi  = p.vram[tile_addr + 1];
	const uint8_t bit = static_cast<uint8_t>(7 - fine_x);
	return static_cast<uint8_t>((((hi >> bit) & 1) << 1) | ((lo >> bit) & 1));
}

// Sample one window pixel. Uses latched_wx (sampled at mode 2 → 3)
// rather than live p.wx — caller already confirmed engage with the
// same latched value.
inline uint8_t SampleWindowPixel(const Ppu &p, int x)
{
	const uint16_t map_base = (p.lcdc & 0x40) ? 0x1C00 : 0x1800;
	const bool     tiles_un = (p.lcdc & 0x10) != 0;
	const uint32_t win_y    = static_cast<uint32_t>(p.om.window_line);
	const uint32_t tile_row = win_y >> 3;
	const uint32_t fine_y   = win_y & 7;
	const int      wx       = static_cast<int>(p.latched_wx) - 7;
	const int      win_col  = x - wx;
	const uint32_t tile_col = static_cast<uint32_t>(win_col) >> 3;
	const uint32_t fine_x   = static_cast<uint32_t>(win_col) & 7;

	const uint8_t tile_num = p.vram[map_base + (tile_row * 32) + tile_col];

	uint16_t tile_addr;
	if (tiles_un)
		tile_addr = static_cast<uint16_t>(tile_num * 16);
	else
		tile_addr = static_cast<uint16_t>(0x1000 + static_cast<int8_t>(tile_num) * 16);
	tile_addr = static_cast<uint16_t>(tile_addr + fine_y * 2);

	const uint8_t lo  = p.vram[tile_addr];
	const uint8_t hi  = p.vram[tile_addr + 1];
	const uint8_t bit = static_cast<uint8_t>(7 - fine_x);
	return static_cast<uint8_t>((((hi >> bit) & 1) << 1) | ((lo >> bit) & 1));
}

// Pull a per-LY sprite list at mode 2 → mode 3. Up to 10 sprites in OAM
// scan order (matches DMG hardware), pre-sorted by DMG draw priority
// (lowest X first, ties by OAM index). Render-time uses this list to
// answer "is there a sprite covering pixel x?" with a linear scan.
void EvalSprites(Ppu &p, Memory &mem)
{
	const bool large    = (p.lcdc & 0x04) != 0;
	const int  sprite_h = large ? 16 : 8;

	// Scan slots that land while an OAM DMA runs read nothing at all: the
	// PPU's Y/X bus keeps its stale bytes and every such slot evaluates
	// them again (SameBoy add_object_from_index skips the reads during
	// DMA; ashiepaws/strikethrough). The scan already happened dot-by-dot
	// when we latch here, so rebuild per-slot DMA activity from the
	// transfer schedule (1 byte per 4 dots).
	static ACID_CONST int scb = AcidKnob("ACID_SCB", 4);
	static ACID_CONST int dph = AcidKnob("ACID_DPH", 0);
	const bool dma_scan = mem.dma_active && !p.cgb;
	const int  eval_dot = p.mode_clock + 80;
	// Slot-by-slot judgement against the transfer's span (ACID_DSX): a slot
	// scanned while it ran sees no object; one scanned before it started
	// sees OAM as it was (Gambatte hwtests oamdma/late_sp*).
	static ACID_CONST int szx = AcidKnob("ACID_SZX", 0);
	static ACID_CONST SpeedKnob szb = CgbKnob("ACID_SZB", 4);    // scan clock of slot 0 for the height
	const bool size_split = szx != 0 && p.dot_time - p.obj_size_dot < 100;
	static ACID_CONST int dsx = AcidKnob("ACID_DSX", 0);
	static ACID_CONST int dsx_d = AcidKnob("ACID_DSX_D", 0);
	static ACID_CONST SpeedKnob dsb = CgbKnob("ACID_DSB", 4);    // scan clock of slot 0
	static ACID_CONST SpeedKnob dse = CgbKnob("ACID_DSE", 0);    // slack at the transfer's end
	const bool span = (p.cgb ? dsx : dsx_d) != 0 && mem.dma_start_dot != 0 &&
	                  (mem.dma_active || p.dot_time - mem.dma_end_dot < 200);

	// Hardware keeps the first 10 hits in OAM index order and drops the rest,
	// so an over-budget line loses its highest-index objects. no_sprite_limit
	// keeps them all (Emulator Hacks): mode 3 still bills 10, see below.
	const int limit = p.no_sprite_limit
		? static_cast<int>(sizeof p.sprites / sizeof p.sprites[0])
		: GB_OAM_SCAN_LIMIT;

	p.sprite_count = 0;
	for (int i = 0; i < 40 && p.sprite_count < limit; ++i)
	{
		uint8_t oy, ox;
		bool stale = false;
		bool pre_dma = false;
		if (dma_scan)
		{
			const int back = eval_dot - (scb + 2 * i);
			const int dest = mem.dma_index - ((back + dph) >> 2);
			stale = dest >= 0 && dest <= 0xA0;
			pre_dma = !stale && dest < 0;
			if (pre_dma)
			{
				// Slot read before the transfer went live, so it saw OAM as
				// it was then. Reading p.oam here instead would hand it the
				// bytes the transfer has since landed — a table meant for a
				// later part of the screen, whose sprites then show up as
				// one-scanline slivers (Prehistorik Man's LY=50 swap).
				p.scan_y_bus = mem.dma_oam_old[i * 4 + 0];
				p.scan_x_bus = mem.dma_oam_old[i * 4 + 1];
			}
		}
		if (span)
		{
			const int64_t slot = p.dot_time - (eval_dot - (dsb.at(p) + 2 * i));
			const int64_t end  = mem.dma_end_dot ? mem.dma_end_dot + dse.at(p) : INT64_MAX;
			if (slot >= mem.dma_start_dot && slot < end)
			{
				// CGB reads nothing; the DMG's scan bus keeps its last bytes
				// (mode 2: ashiepaws strikethrough).
				if (p.cgb || dsx_d != 2) p.scan_y_bus = p.scan_x_bus = 0xFF;
				stale = true;
			}
			else if (slot < mem.dma_start_dot)
			{
				p.scan_y_bus = mem.dma_oam_old[i * 4 + 0];
				p.scan_x_bus = mem.dma_oam_old[i * 4 + 1];
				pre_dma = true;
			}
			else
				stale = pre_dma = false;
		}
		if (!stale && !pre_dma)
		{
			// No transfer in the way, or the slot read after it finished.
			p.scan_y_bus = p.oam[i * 4 + 0];
			p.scan_x_bus = p.oam[i * 4 + 1];
		}
		oy = p.scan_y_bus;
		ox = p.scan_x_bus;
		const int top = static_cast<int>(oy) - 16;
		const int ly  = static_cast<int>(p.ly);
		// A slot scanned before the latest LCDC.2 change used the old height
		// (Gambatte hwtests sprites/late_sizechange*).
		int slot_h = sprite_h;
		// ACID_SZBU: CGB ORs the bit over both scan dots, so a switch to 8x16
		// is still seen on a later dot than a switch back.
		static ACID_CONST SpeedKnob szbu = CgbKnob("ACID_SZBU", -1);
		const int sb = (p.cgb && large && szbu.at(p) >= 0) ? szbu.at(p) : szb.at(p);
		if (size_split && p.dot_time - (eval_dot - (sb + 2 * i)) < p.obj_size_dot)
			slot_h = large ? 8 : 16;
		if (ly < top || ly >= top + slot_h) continue;
		Ppu::SpriteHit &h = p.sprites[p.sprite_count++];
		h.x       = static_cast<int16_t>(static_cast<int>(ox) - 8);
		h.oam_idx = static_cast<uint8_t>(i);
		h.y       = oy;
	}

	// The list stays in OAM-scan order: the FIFO's fetch order gives DMG
	// X-priority and OAM-index priority naturally (first fetch wins the
	// opaque FIFO slots).
}

// Sample one sprite-covering-pixel value using CURRENT registers. Returns
// {covered, sprite_color_2bit, sprite_palette_8bit, bg_priority} via out
// args. covered=false means no sprite covers this pixel or all covering
// sprites are color-0 (transparent).
struct SpritePixel { bool covered; uint8_t color; uint8_t palette; bool bg_over;
                     bool pal1; };   // pal1: OBP1 rather than OBP0

SpritePixel SampleSpritePixel(const Ppu &p, int x)
{
	SpritePixel out{ false, 0, 0, false, false };
	if (!(p.lcdc & 0x02)) return out;

	const bool large    = (p.lcdc & 0x04) != 0;
	const int  sprite_h = large ? 16 : 8;

	// First sprite in priority order whose pixel at x is non-transparent wins.
	for (uint8_t i = 0; i < p.sprite_count; ++i)
	{
		const int sx = p.sprites[i].x;
		if (x < sx || x >= sx + 8) continue;

		const uint8_t oi    = p.sprites[i].oam_idx;
		const uint8_t oy    = p.oam[oi * 4 + 0];
		uint8_t       tile  = p.oam[oi * 4 + 2];
		const uint8_t flags = p.oam[oi * 4 + 3];

		int sprite_top = static_cast<int>(oy) - 16;
		int tile_row   = static_cast<int>(p.ly) - sprite_top;
		if (flags & 0x40) tile_row = sprite_h - 1 - tile_row;

		if (large) tile = static_cast<uint8_t>(tile & 0xFE);
		const uint8_t sub_tile = static_cast<uint8_t>(tile + (tile_row / 8));
		const int     fine_y   = tile_row & 7;

		const uint16_t tile_addr = static_cast<uint16_t>(sub_tile * 16 + fine_y * 2);
		const uint8_t  lo        = p.vram[tile_addr];
		const uint8_t  hi        = p.vram[tile_addr + 1];

		const int     px        = x - sx;
		const int     bit       = (flags & 0x20) ? px : (7 - px);
		const uint8_t color_idx = static_cast<uint8_t>(
			(((hi >> bit) & 1) << 1) | ((lo >> bit) & 1));
		if (color_idx == 0) continue;   // transparent — try next sprite

		out.covered  = true;
		out.color    = color_idx;
		out.palette  = (flags & 0x10) ? p.obp1 : p.obp0;
		out.pal1     = (flags & 0x10) != 0;
		out.bg_over  = (flags & 0x80) != 0;
		return out;
	}
	return out;
}

inline uint16_t CgbColor(const uint8_t *pal, uint8_t palette, uint8_t color)
{
	const int idx = palette * 8 + color * 2;
	return static_cast<uint16_t>((pal[idx] | (pal[idx + 1] << 8)) & 0x7FFF);
}

// Colour for the CGB renderers. In DMG-compatibility mode the cart wrote no
// CGB palettes or bank-1 attributes, so the index goes through the DMG
// palette register and lands in palette 0 (BG) or the one the DMG OBP-select
// flag picks (OBJ) — the entries the boot ROM set up.
inline uint16_t CgbBgColor(const Ppu &p, uint8_t bgp, uint8_t pal, uint8_t color)
{
	if (p.dmg_compat)
		return CgbColor(p.bg_pal, 0, ApplyPalette(bgp, color));
	return CgbColor(p.bg_pal, pal, color);
}

inline uint16_t CgbObjColor(const Ppu &p, uint8_t pal, uint8_t color, uint8_t flags)
{
	if (p.dmg_compat)
	{
		const uint8_t obp = (flags & 0x10) ? p.obp1 : p.obp0;
		return CgbColor(p.obj_pal, (flags & 0x10) ? 1 : 0, ApplyPalette(obp, color));
	}
	return CgbColor(p.obj_pal, pal, color);
}

struct BgPixelCgb { uint8_t color; uint8_t pal; bool priority; };

inline BgPixelCgb SampleBgPixelCgb(const Ppu &p, int x, bool window)
{
	uint32_t tile_row, fine_y, tile_col, fine_x;
	uint16_t map_base;
	if (window)
	{
		map_base = (p.lcdc & 0x40) ? 0x1C00 : 0x1800;
		const uint32_t win_y = static_cast<uint32_t>(p.om.window_line);
		tile_row = win_y >> 3;
		fine_y   = win_y & 7;
		const int win_col = x - (static_cast<int>(p.latched_wx) - 7);
		tile_col = static_cast<uint32_t>(win_col) >> 3;
		fine_x   = static_cast<uint32_t>(win_col) & 7;
	}
	else
	{
		map_base = (p.lcdc & 0x08) ? 0x1C00 : 0x1800;
		const uint8_t bg_y = static_cast<uint8_t>(p.ly + p.fetch_scy);
		tile_row = bg_y >> 3;
		fine_y   = bg_y & 7;
		const uint8_t bg_x = static_cast<uint8_t>(x + p.scx);
		tile_col = bg_x >> 3;
		fine_x   = bg_x & 7;
	}

	const uint16_t map_idx  = static_cast<uint16_t>(map_base + tile_row * 32 + tile_col);
	const uint8_t  tile_num = p.vram[map_idx];
	const uint8_t  attr     = p.vram[0x2000 + map_idx];

	const uint32_t databank = (attr & 0x08) ? 0x2000u : 0u;
	if (attr & 0x40) fine_y = 7 - fine_y;

	uint16_t tile_addr;
	if (p.lcdc & 0x10)
		tile_addr = static_cast<uint16_t>(tile_num * 16);
	else
		tile_addr = static_cast<uint16_t>(0x1000 + static_cast<int8_t>(tile_num) * 16);
	tile_addr = static_cast<uint16_t>(tile_addr + fine_y * 2);

	const uint8_t lo  = p.vram[databank + tile_addr];
	const uint8_t hi  = p.vram[databank + tile_addr + 1];
	const uint8_t bit = (attr & 0x20) ? static_cast<uint8_t>(fine_x)
	                                  : static_cast<uint8_t>(7 - fine_x);
	const uint8_t color = static_cast<uint8_t>((((hi >> bit) & 1) << 1) | ((lo >> bit) & 1));
	return BgPixelCgb{ color, static_cast<uint8_t>(attr & 0x07), (attr & 0x80) != 0 };
}

struct SpritePixelCgb { bool covered; uint8_t color; uint8_t pal; bool bg_over;
                        uint8_t flags; };

inline SpritePixelCgb SampleSpritePixelCgb(const Ppu &p, int x)
{
	SpritePixelCgb out{ false, 0, 0, false, 0 };
	if (!(p.lcdc & 0x02)) return out;

	const bool large    = (p.lcdc & 0x04) != 0;
	const int  sprite_h = large ? 16 : 8;

	for (uint8_t i = 0; i < p.sprite_count; ++i)
	{
		const int sx = p.sprites[i].x;
		if (x < sx || x >= sx + 8) continue;

		const uint8_t oi    = p.sprites[i].oam_idx;
		const uint8_t oy    = p.oam[oi * 4 + 0];
		uint8_t       tile  = p.oam[oi * 4 + 2];
		const uint8_t flags = p.oam[oi * 4 + 3];

		int sprite_top = static_cast<int>(oy) - 16;
		int tile_row   = static_cast<int>(p.ly) - sprite_top;
		if (flags & 0x40) tile_row = sprite_h - 1 - tile_row;

		if (large) tile = static_cast<uint8_t>(tile & 0xFE);
		const uint8_t  sub_tile = static_cast<uint8_t>(tile + (tile_row / 8));
		const int      fine_y   = tile_row & 7;
		const uint32_t databank = (flags & 0x08) ? 0x2000u : 0u;

		const uint16_t tile_addr = static_cast<uint16_t>(sub_tile * 16 + fine_y * 2);
		const uint8_t  lo        = p.vram[databank + tile_addr];
		const uint8_t  hi        = p.vram[databank + tile_addr + 1];

		const int     px        = x - sx;
		const int     bit       = (flags & 0x20) ? px : (7 - px);
		const uint8_t color_idx = static_cast<uint8_t>(
			(((hi >> bit) & 1) << 1) | ((lo >> bit) & 1));
		if (color_idx == 0) continue;

		out.covered = true;
		out.color   = color_idx;
		out.pal     = static_cast<uint8_t>(flags & 0x07);
		out.bg_over = (flags & 0x80) != 0;
		out.flags   = flags;
		return out;
	}
	return out;
}

void RenderPixelCgb(Ppu &p, int x)
{
	uint8_t  *const line  = &p.framebuffer[p.ly * GB_SCREEN_WIDTH];
	uint8_t  *const lay   = &p.layer[p.ly * GB_SCREEN_WIDTH];
	uint16_t *const cline = &p.color_fb[p.ly * GB_SCREEN_WIDTH];

	// Window engages once per scanline, latched at the WX trigger column
	// (real-hw x==WX comparator) rather than a running x>=WX test, so a
	// late mid-mode-3 LCDC.5 enable can't start the window partway across
	// and tear the line. See RenderPixel for the full rationale.
	const int wx        = static_cast<int>(p.latched_wx) - 7;
	const int trigger_x = wx < 0 ? 0 : wx;
	if (!p.window_active && x == trigger_x &&
		(p.lcdc & 0x20) != 0 &&
		p.wy_triggered)
	{
		p.window_active  = true;
		p.window_start_x = static_cast<int16_t>(x);
	}
	const bool win_active_here = p.window_active && (p.lcdc & 0x20) != 0;

	const BgPixelCgb bg = SampleBgPixelCgb(p, x, win_active_here);
	const bool bg_hidden = win_active_here ? !p.show_window : !p.show_bg;

	p.scanline_bg_raw[x] = bg.color;
	p.scanline_raw[x]    = bg.color;
	if (!p.present_hold)
	{
		line[x]  = bg.color;
		lay[x]   = win_active_here ? GB_PIXEL_WINDOW : GB_PIXEL_BG;
		cline[x] = bg_hidden ? CgbBgColor(p, p.bgp, 0, 0)
		                     : CgbBgColor(p, p.bgp, bg.pal, bg.color);
	}

	const SpritePixelCgb sp = SampleSpritePixelCgb(p, x);
	if (p.show_obj && sp.covered)
	{
		const bool bg_master = (p.lcdc & 0x01) != 0;
		const bool bg_wins   = !bg_hidden && bg_master && bg.color != 0 && (bg.priority || sp.bg_over);
		if (!bg_wins)
		{
			p.scanline_raw[x] = sp.color;
			if (!p.present_hold)
			{
				line[x]  = sp.color;
				lay[x]   = GB_PIXEL_OBJ;
				cline[x] = CgbObjColor(p, sp.pal, sp.color, sp.flags);
			}
		}
	}
}

// Render exactly one pixel at p.draw_x for the current LY. Re-samples
// every relevant register so mid-LY changes (SCX/SCY/BGP/LCDC/WX/etc.)
// take effect at the right pixel, matching real hardware's per-dot
// fetch behavior.
void RenderPixel(Ppu &p)
{
	const int x = static_cast<int>(p.draw_x);
	if (x < 0 || x >= GB_SCREEN_WIDTH) return;
	if (p.ly >= GB_SCREEN_HEIGHT)      return;

	if (p.cgb) { RenderPixelCgb(p, x); return; }

	uint8_t *const line = &p.framebuffer[p.ly * GB_SCREEN_WIDTH];
	uint8_t *const lay  = &p.layer[p.ly * GB_SCREEN_WIDTH];

	// BG / window resolve.
	uint8_t bg_color = 0;   // raw 2-bit pre-palette
	uint8_t bg_layer = GB_PIXEL_BG;   // GB_PIXEL_BG (or blank) / GB_PIXEL_WINDOW
	if (p.lcdc & 0x01)
	{
		// The window engages ONCE per scanline, latched the moment X reaches
		// the WX trigger column — matching real-hw's x==WX comparator, not a
		// running x>=WX test. A later mid-mode-3 LCDC.5 (window enable) write
		// can't start the window: its trigger column already passed. Without
		// this, a STAT handler that re-enables the window late tears the line
		// from the write pixel on — Star Trek 25th Anniversary's credit "TV
		// monitor" re-enables the window at ~pixel 48 of line 103, streaking
		// the screen's bottom edge.
		const int wx        = static_cast<int>(p.latched_wx) - 7;
		const int trigger_x = wx < 0 ? 0 : wx;
		if (!p.window_active && x == trigger_x &&
			(p.lcdc & 0x20) != 0 &&
			p.wy_triggered)
		{
			p.window_active  = true;
			p.window_start_x = static_cast<int16_t>(x);
		}
		const bool win_active_here = p.window_active && (p.lcdc & 0x20) != 0;

		if (win_active_here)
		{
			bg_color = SampleWindowPixel(p, x);
			bg_layer = GB_PIXEL_WINDOW;
		}
		else
		{
			// DMG window-to-background pixel-shift glitch (Windesync-validate
			// test ROM): once the window has been active earlier in the frame,
			// every later line on which the window is DISABLED gets one extra
			// blank pixel inserted into the BG FIFO at the window-X "hit"
			// column (WX-7) — shifting the rest of the BG line right by one —
			// when (WX & 7) == 7 - (SCX & 7). DMG only. Star Trek 25th
			// Anniversary's credit "TV monitor" relies on this: it puts the
			// frame's top/bottom on the window and the sides on the BG, and the
			// glitch is what lines the BG sides up with the window (without it
			// the inner screen is 1px left of the frame).
			const int hit = static_cast<int>(p.latched_wx) - 7;
			if (p.om.window_line > 1 && (p.lcdc & 0x20) == 0 &&
				hit >= 0 && hit < GB_SCREEN_WIDTH &&
				(static_cast<int>(p.latched_wx) & 7) ==
					7 - (static_cast<int>(p.scx) & 7))
			{
				if (x == hit)     bg_color = 0;                       // inserted blank
				else if (x > hit) bg_color = SampleBgPixel(p, x - 1); // shifted +1
				else              bg_color = SampleBgPixel(p, x);
			}
			else
			{
				bg_color = SampleBgPixel(p, x);
			}
		}
	}

	const bool bg_hidden = (bg_layer == GB_PIXEL_WINDOW) ? !p.show_window : !p.show_bg;
	const uint8_t disp_bg = bg_hidden ? 0 : bg_color;

	p.scanline_bg_raw[x] = bg_color;
	p.scanline_raw[x]    = bg_color;
	if (!p.present_hold)
	{
		line[x] = ApplyPalette(p.latched_bgp, disp_bg);
		lay[x]  = bg_layer;
	}

	// Sprite resolve — overwrite if visible.
	const SpritePixel sp = SampleSpritePixel(p, x);
	if (p.show_obj && sp.covered && (!sp.bg_over || disp_bg == 0))
	{
		p.scanline_raw[x] = sp.color;
		if (!p.present_hold)
		{
			line[x] = ApplyPalette(sp.palette, sp.color);
			lay[x]  = static_cast<uint8_t>(GB_PIXEL_OBJ |
			          (sp.pal1 ? GB_PIXEL_OBJ_PAL1 : 0));
		}
	}
}

// Called once at the mode 3 → HBlank transition (after all 160 pixels
// have been emitted by RenderPixel). Snapshots the raw indices for the
// SGB BIOS-less border-capture path and hands the post-palette LCD line
// to the SGB ICD2 char-transfer ring. window_line advances only when the
// window actually drew at least one pixel this LY (matches Pan Docs:
// Window Internal Line Counter).
void FinalizeScanline(Ppu &p)
{
	if (p.ly >= GB_SCREEN_HEIGHT) return;

	uint8_t *const line = &p.framebuffer[p.ly * GB_SCREEN_WIDTH];

	std::memcpy(&p.raw_framebuffer[p.ly * GB_SCREEN_WIDTH],
	            p.scanline_raw, GB_SCREEN_WIDTH);
	if (p.icd_feed) S9xSGBCaptureScanline(line);
}

// ===================================================================
// Mode-3 pixel pipeline — pandocs fetcher/FIFO model. The background
// fetcher cycles tile# / data-lo / data-hi (2 dots each) and then
// retries a push every dot until the BG FIFO drains; the LCD pops one
// pixel per dot; sprite hits pause popping, wait for the fetcher to
// latch its data-high byte, then steal it for a 6-dot object fetch.
// Registers are read live at their consuming stage, which reproduces
// the mid-scanline write artifacts the mealybug-tearoom tests verify.
// ===================================================================

inline void BgFifoClear(PixelMachine &m)
{
	m.bgf_head  = 0;
	m.bgf_count = 0;
}

inline void ObjFifoClear(PixelMachine &m)
{
	std::memset(m.objf_color, 0, sizeof m.objf_color);
	std::memset(m.objf_flags, 0, sizeof m.objf_flags);
	std::memset(m.objf_owner, 0xFF, sizeof m.objf_owner);
	std::memset(m.objf_valid, 0, sizeof m.objf_valid);
	m.objf_head = m.objf_size = m.objf_uflow = 0;
}

// Un-pop one pixel (window-activation rollback). The OBJ ring still holds
// the popped slot's data, so stepping head back restores alignment; pops
// taken while the ring was empty cancel first (Coffee GB SpriteFifo).
inline void RewindPixel(PixelMachine &m)
{
	if (m.lcd_x <= 0) return;
	if (m.objf_uflow > 0)
		--m.objf_uflow;
	else if (m.objf_size < 8)
	{
		m.objf_head = static_cast<uint8_t>((m.objf_head - 1) & 7);
		++m.objf_size;
	}
	--m.lcd_x;
}

// LCDC.4 as the tile-data fetch sees it.
inline bool TdSel(const Ppu &p)
{
	return ((p.td_on ? p.td_val : p.lcdc) & 0x10) != 0;
}

// ... and on the one dot where a cleared bit has reached the fetch but the
// rest of the write has not, the tile number is read as data (CPU CGB C).
inline bool TdGlitchNow(const Ppu &p)
{
	static ACID_CONST RevKnob tdg("ACID_TDG", 0, 1);
	return tdg.at(p.rev_cgb_c) != 0 && p.td_on && (p.lcdc & 0x10) && !(p.td_val & 0x10);
}

inline uint16_t FetchDataAddr(const Ppu &p, const PixelMachine &m, int hi)
{
	uint32_t fine_y;
	// CPU CGB D/E latch the row with the tile number; CPU CGB C and older
	// read SCY again for each data byte, like the DMG (ACID_YLATCH=0).
	static ACID_CONST int ylatch = AcidKnob("ACID_YLATCH", 1);
	if (p.cgb && ylatch)
		fine_y = m.fetch_y_latch & 7;
	else if (m.fetch_is_window)
		fine_y = static_cast<uint32_t>(m.window_line) & 7;
	else
		fine_y = static_cast<uint8_t>(p.ly + p.scy) & 7;

	uint32_t bank = 0;
	if (p.cgb)
	{
		if (m.fetch_attr & 0x08) bank = 0x2000;
		if (m.fetch_attr & 0x40) fine_y = 7 - fine_y;
	}
	uint16_t addr;
	if (TdSel(p))
		addr = static_cast<uint16_t>(m.fetch_tile * 16);
	else
		addr = static_cast<uint16_t>(0x1000 + static_cast<int8_t>(m.fetch_tile) * 16);
	return static_cast<uint16_t>(bank + addr + fine_y * 2 + hi);
}

// CGB: a tile-data read landing on the glitch dot left by an LCDC.4 change
// sees the tile number on the bus instead of the row - or, if the fetch had
// latched the 8800 set, whatever byte was driven last (SameBoy
// data_for_tile_sel_glitch; cgb-acid-hell).
inline uint8_t FetchDataByte(Ppu &p, const PixelMachine &m, bool high)
{
	const uint8_t bus = p.vram[m.fetch_data_addr];
	// CPU CGB C: on the one dot where a cleared LCDC.4 has reached the fetch
	// but the rest of the write has not, the tile number is read as data
	// (Gambatte hwtests bgtiledata/).
	if (p.cgb && p.td_glitch[m.emits ? 1 : 0])
		return (m.fetch_tile & 0x80) ? bus : m.fetch_tile;
	if (!p.cgb || !p.tile_sel_glitch)
	{
		if (high) p.sel_glitch_data = bus;
		return bus;
	}
	if (!m.fetch_tileset) return p.sel_glitch_data;
	if (p.rev_cgb_d)
	{
		// CPU CGB D: the tile number never reaches the data bus; the high
		// byte re-reads the low byte's row and the bus keeps VRAM byte 2.
		if (!high) { p.sel_glitch_data = bus; return bus; }
		p.sel_glitch_data = p.vram[2];
		return p.vram[(m.fetch_data_addr - 1) & 0x3FFF];
	}
	p.sel_glitch_data = bus;
	return (m.fetch_tile & 0x80) ? bus : m.fetch_tile;
}

// CGB: the window's vertical enable is sampled at fixed dots of each line
// instead of following every write (Gambatte hwtests window/late_wy*).
static bool WyFixedPoints(const Ppu &p)
{
	static ACID_CONST int on = AcidKnob("ACID_WYG", 0);
	return on != 0 && Grid(p);
}

// WY as the per-line fallback compare sees it: a few dots behind the write.
inline bool WyLineMatch(const Ppu &p)
{
	static ACID_CONST SpeedKnob wy2 = CgbKnob("ACID_WY2", 3);
	const int d = wy2.at(p);
	const uint8_t v = d <= 0 ? p.wy : d == 1 ? p.wy_d1 : d == 2 ? p.wy_d2
	                : d == 3 ? p.wy_d3 : p.wy_d4;
	return v == p.ly;
}

// LCDC / SCX as the mode-3 timing machine sees them: a write on its way to
// the pixels is already visible to it.
inline uint8_t LcdcTm(const Ppu &p, const PixelMachine &m)
{
	return (!m.emits && p.lcdc_early_on) ? p.lcdc_early : p.lcdc;
}
// ACID_SCXTD: dots from the write cycle's start to the timing logic's own
// copy of SCX (0: it follows the early / landed value).
inline int ScxTmDelay(const Ppu &p)
{
	static ACID_CONST SpeedKnob k = CgbKnob("ACID_SCXTD", 0);
	return k.at(p);
}

inline uint8_t ScxTm(const Ppu &p, const PixelMachine &m)
{
	if (!m.emits && ScxTmDelay(p) > 0) return p.scx_tm;
	return (!m.emits && p.scx_early_on) ? p.scx_early : p.scx;
}

inline bool WinEnView(const Ppu &p, const PixelMachine &m)
{
	static ACID_CONST int wd = AcidKnob("ACID_WD", 1);
	const int d = m.emits ? wd : 0;   // the skeleton reads the live register
	if (!m.emits && p.we_up_cnt) return false;
	if (!m.emits && p.lcdc_early_on) return (p.lcdc_early & 0x20) != 0;
	const uint8_t v = d == 0 ? p.lcdc
	                : d == 1 ? p.lcdc_shadow
	                : d == 2 ? p.lcdc_d2
	                : d == 3 ? p.lcdc_d3 : p.lcdc_d4;
	return (v & 0x20) != 0;
}

// WX as this machine sees it (same latch as the window-enable view).
inline uint8_t WxView(const Ppu &p, const PixelMachine &m)
{
	static ACID_CONST int wxd = AcidKnob("ACID_WXD", 0);
	const int d = m.emits ? wxd : 0;
	if (!m.emits && p.wx_early_on) return p.wx_early;
	return d == 0 ? p.wx
	     : d == 1 ? p.wx_d1
	     : d == 2 ? p.wx_d2
	     : d == 3 ? p.wx_d3 : p.wx_d4;
}

// Push attempt — retried every dot until the FIFO has drained. Returns
// without pushing while pixels remain.
void BgPushAttempt(Ppu &p, PixelMachine &m)
{
	if (m.bgf_count != 0)
		return;
	// Window-disable pixel insertion (SameBoy #278): with WY armed
	// but the window bit off, a WX match at the push slot injects a
	// single blank pixel instead of the tile row (m2_win_en_toggle).
	static ACID_CONST int wdi = AcidKnob("ACID_WDI", -1);
	const bool win_en_ins = wdi < 0 ? WinEnView(p, m) : ((p.lcdc & 0x20) != 0);
	if (!p.cgb && p.wy_triggered && !win_en_ins && !m.win_insert_disable)
	{
		uint8_t lp = static_cast<uint8_t>(m.pos + 7);
		if (lp > 167) lp = 0;
		if (WxView(p, m) == lp)
		{
			m.bgf_color[m.bgf_head] = 0;
			m.bgf_attr[m.bgf_head]  = 0;
			m.bgf_layer[m.bgf_head] = 0;
			m.bgf_count = 1;
			return;
		}
	}
	const bool flip = p.cgb && (m.fetch_attr & 0x20);
	const uint8_t square = static_cast<uint8_t>(((m.fetch_map_addr ^ (m.fetch_map_addr >> 5)) & 1) << 1);
	for (int i = 0; i < 8; ++i)
	{
		const int bit = flip ? i : (7 - i);
		const uint8_t c = static_cast<uint8_t>(
			(((m.fetch_hi >> bit) & 1) << 1) | ((m.fetch_lo >> bit) & 1));
		const int slot = (m.bgf_head + m.bgf_count) & 7;
		m.bgf_color[slot] = c;
		m.bgf_attr[slot]  = m.fetch_attr;
		m.bgf_layer[slot] = static_cast<uint8_t>((m.fetch_is_window ? 1 : 0) | square);
		++m.bgf_count;
	}
	m.fetch_stage = 0;
	m.fetch_dot   = 0;
}

// One dot of the background/window fetcher. Each 2-dot stage latches its
// address (register sampling instant) on the first dot and performs the
// VRAM read on the second — SameBoy's T1/T2 split, which is what decides
// exactly which mid-scanline register write lands in which tile. The
// data-high read falls through to a same-dot push attempt (SameBoy H2).
void FetcherDot(Ppu &p, PixelMachine &m)
{
	if (m.fetch_pause > 0)
	{
		--m.fetch_pause;
		return;
	}
	switch (m.fetch_stage)
	{
	case 0:  // tile number
		if (m.fetch_dot == 0)
		{
			// CGB: the window dies the instant LCDC.5 goes low (SameBoy T1).
			// DMG runs the early-fetch abort rule in the render loop instead.
			if (p.cgb && !(p.lcdc & 0x20))
				m.fetch_is_window = false;
			uint16_t map_base;
			uint32_t row, col;
			if (m.fetch_is_window)
			{
				map_base = (p.lcdc & 0x40) ? 0x1C00 : 0x1800;
				// The hardware window-line counter is 8 bits — double
				// activations per line can wrap it within a frame.
				row = (static_cast<uint32_t>(m.window_line) & 0xFF) >> 3;
				col = m.fetch_tile_x & 31;
			}
			else
			{
				map_base = (p.lcdc & 0x08) ? 0x1C00 : 0x1800;
				row = static_cast<uint8_t>(p.ly + p.scy) >> 3;
				if (static_cast<uint8_t>(m.pos + 16) < 8)
					col = p.scx >> 3;
				else
				{
					// Hardware derives the column from live SCX plus the
					// PPU position, so mid-line SCX writes (even the fine
					// bits) re-steer the fetch (mealybug m3_scx_*).
					const uint32_t adj = (p.cgb && !m.during_obj) ? 1 : 0;
					col = ((static_cast<uint32_t>(p.scx) + m.pos + 8 - adj) >> 3) & 31;
				}
			}
			m.fetch_map_addr = static_cast<uint16_t>(map_base + row * 32 + col);
			m.fetch_y_latch  = m.fetch_is_window
				? static_cast<uint8_t>(m.window_line)
				: static_cast<uint8_t>(p.ly + p.scy);
			m.fetch_dot = 1;
			return;
		}
		m.fetch_dot = 0;
		m.fetch_tile = p.vram[m.fetch_map_addr];
		m.fetch_attr = p.cgb ? p.vram[0x2000 + m.fetch_map_addr] : 0;
		m.fetch_stage = 1;
		return;
	case 1:  // data low
		if (m.fetch_dot == 0)
		{
			m.fetch_data_addr = FetchDataAddr(p, m, 0);
			m.fetch_tileset   = TdSel(p);
			p.td_glitch[m.emits ? 1 : 0] = TdGlitchNow(p);
			m.fetch_dot = 1;
			return;
		}
		m.fetch_dot = 0;
		m.fetch_lo = FetchDataByte(p, m, false);
		m.fetch_stage = 2;
		return;
	case 2:  // data high
		if (m.fetch_dot == 0)
		{
			m.fetch_data_addr = FetchDataAddr(p, m, 1);
			m.fetch_tileset   = TdSel(p);
			p.td_glitch[m.emits ? 1 : 0] = TdGlitchNow(p);
			m.fetch_dot = 1;
			return;
		}
		m.fetch_dot = 0;
		m.fetch_hi = FetchDataByte(p, m, true);
		if (m.emits)
		{
			p.line_mem_dot = static_cast<int16_t>(p.line_dot + 1);
			p.line_hi_win = m.fetch_is_window;
			p.line_hi_col = static_cast<uint8_t>((m.fetch_map_addr - (m.fetch_is_window ? 0 : p.scx >> 3)) & 31);
		}
		if (m.fetch_is_window)
			m.fetch_tile_x = static_cast<uint8_t>((m.fetch_tile_x + 1) & 31);
		m.fetch_stage = 3;
		BgPushAttempt(p, m);
		return;
	default: // parked at push
		BgPushAttempt(p, m);
		return;
	}
}

// Merge a fetched sprite row into the OBJ FIFO at slots 0-7 (slot 0 pops
// next). SameBoy fifo_overlay_object_row: the row is first padded with
// blanks, transparent pixels never write, an opaque pixel replaces a
// transparent slot, and on CGB also a slot owned by a higher OAM index —
// DMG first-opaque-wins and X/OAM priority fall out of the fetch order.
void ObjOverlayRow(Ppu &p, PixelMachine &m, uint8_t lo, uint8_t hi, uint8_t flags, uint8_t oi)
{
	m.objf_uflow = 0;
	while (m.objf_size < 8)
	{
		const int slot = (m.objf_head + m.objf_size) & 7;
		m.objf_color[slot] = 0;
		m.objf_flags[slot] = 0;
		m.objf_owner[slot] = 0xFF;
		m.objf_valid[slot] = 1;
		++m.objf_size;
	}
	for (int j = 0; j < 8; ++j)
	{
		const int bit  = (flags & 0x20) ? j : (7 - j);
		const int slot = (m.objf_head + j) & 7;
		const uint8_t c = static_cast<uint8_t>(
			(((hi >> bit) & 1) << 1) | ((lo >> bit) & 1));
		if (c == 0) continue;
		if (m.objf_color[slot] != 0)
		{
			if (!p.cgb) continue;
			if (m.objf_owner[slot] <= oi) continue;
		}
		m.objf_color[slot] = c;
		m.objf_flags[slot] = flags;
		m.objf_owner[slot] = oi;
	}
}

// VRAM address of the fetched object's current row — OBJ size and flip are
// sampled live at each data read (SameBoy get_object_line_address).
uint16_t ObjLineAddr(const Ppu &p, const PixelMachine &m, uint8_t raw_y)
{
	const bool h16 = (LcdcTm(p, m) & 0x04) != 0;
	uint8_t ty = static_cast<uint8_t>((p.ly - raw_y) & (h16 ? 15 : 7));
	if (m.obj_flags_bus & 0x40) ty ^= h16 ? 15 : 7;
	uint16_t la = static_cast<uint16_t>(
		(h16 ? (m.obj_tile_bus & 0xFE) : m.obj_tile_bus) * 16 + ty * 2);
	if (p.cgb && (m.obj_flags_bus & 0x08)) la = static_cast<uint16_t>(la + 0x2000);
	return la;
}

// no_sprite_limit extras merge in one shot so mode-3 timing ignores them.
void ObjFetchInstant(Ppu &p, PixelMachine &m, int s)
{
	const Ppu::SpriteHit &h = p.sprites[s];
	const uint8_t saved_t = m.obj_tile_bus, saved_f = m.obj_flags_bus;
	m.obj_tile_bus  = p.oam[h.oam_idx * 4 + 2];
	m.obj_flags_bus = p.oam[h.oam_idx * 4 + 3];
	const uint16_t la = ObjLineAddr(p, m, h.y);
	ObjOverlayRow(p, m, p.vram[la], p.vram[la + 1], m.obj_flags_bus, h.oam_idx);
	m.obj_tile_bus = saved_t;
	m.obj_flags_bus = saved_f;
}

// SameBoy x_for_object_match: raw OAM X the position counter is passing.
inline uint8_t XForObjMatch(const PixelMachine &m)
{
	const uint8_t ret = static_cast<uint8_t>(m.pos + 8);
	return (ret > 0xF0) ? 0 : ret;
}

// Retire sprites the position counter has passed — this runs even with
// OBJ disabled on DMG (m3_lcdc_obj_en_change: re-enabling never fetches
// stale sprites).
void SpriteDiscardPassed(const Ppu &p, PixelMachine &m, uint8_t x_match)
{
	for (uint8_t i = 0; i < p.sprite_count; ++i)
	{
		if (m.sprite_used_mask & (1ull << i)) continue;
		const uint8_t raw = static_cast<uint8_t>(p.sprites[i].x + 8);
		if (raw < x_match) m.sprite_used_mask |= 1ull << i;
	}
}

// First unfetched sprite at exactly x_match, in OAM-scan order.
int SpriteMatchAt(const Ppu &p, const PixelMachine &m, uint8_t x_match)
{
	for (uint8_t i = 0; i < p.sprite_count; ++i)
	{
		if (m.sprite_used_mask & (1ull << i)) continue;
		if (static_cast<uint8_t>(p.sprites[i].x + 8) == x_match) return i;
	}
	return -1;
}

// Rendering (and scroll adjustment) stalls while an OAM-X=0 object is
// still pending (SameBoy render_pixel_if_possible head).
bool SpritePendingAtRaw0(const Ppu &p, const PixelMachine &m)
{
	for (uint8_t i = 0; i < p.sprite_count; ++i)
	{
		if (m.sprite_used_mask & (1ull << i)) continue;
		if (static_cast<uint8_t>(p.sprites[i].x + 8) == 0) return true;
	}
	return false;
}

// One dot of the object fetch. The wait state advances the BG fetcher
// until it holds its data-high with pixels queued; the fetch proper is 6
// dots (SameBoy sleeps 1+2+2+1 plus the two fetcher advances) with the
// OAM/VRAM reads landing on their hardware dots. The row merges at the
// start of the following dot (obj_overlay).
void ObjMachineDot(Ppu &p, PixelMachine &m, Memory &mem)
{
	const Ppu::SpriteHit &h = p.sprites[m.obj_fetch_slot];
	if (p.obj_wait[m.emits ? 1 : 0] < 255) ++p.obj_wait[m.emits ? 1 : 0];
	switch (m.obj_fetch_state)
	{
	case 200:
		// The object fetch waits for the BG fetcher to reach its data-high
		// read with pixels queued (SameBoy), then steals it.
		if (((m.fetch_stage == 2 && m.fetch_dot == 1) || m.fetch_stage == 3) &&
		    m.bgf_count > 0)
		{
			FetcherDot(p, m);
			m.obj_fetch_state = 5;
			return;
		}
		FetcherDot(p, m);
		return;
	case 5:
		FetcherDot(p, m);
		if (mem.dma_active && !p.cgb && mem.dma_index > 0 && mem.dma_index < 0xA0)
		{
			// DMA holds the OAM bus during the fetch's OAM read too.
			m.obj_tile_bus  = p.oam[mem.dma_index & ~1];
			m.obj_flags_bus = p.oam[(mem.dma_index & ~1) | 1];
		}
		else
		{
			m.obj_tile_bus  = p.oam[h.oam_idx * 4 + 2];
			m.obj_flags_bus = p.oam[h.oam_idx * 4 + 3];
		}
		p.scan_y_bus = m.obj_tile_bus;
		m.obj_fetch_state = 4;
		return;
	case 4: m.obj_fetch_state = 3; return;
	case 3:
		m.obj_lo = p.vram[ObjLineAddr(p, m, h.y)];
		m.obj_fetch_state = 2;
		return;
	case 2: m.obj_fetch_state = 1; return;
	default:
		m.obj_hi = p.vram[static_cast<uint16_t>(ObjLineAddr(p, m, h.y) + 1)];
		p.obj_done_dot[m.emits ? 1 : 0] = p.dot_time;
		if (m.emits) p.line_mem_dot = static_cast<int16_t>(p.line_dot + 1);
		m.during_obj = false;
		m.obj_fetch_state = 0;
		m.obj_overlay = true;
		return;
	}
}

// Handle every unfetched sprite matching the current column. Returns true
// when a real fetch started and consumed this dot.
bool ObjHandleMatches(Ppu &p, PixelMachine &m, Memory &mem)
{
	// Later DMG units decide a couple of dots after our pipeline reaches the
	// object: LCDC.1 coming on in between still gets it fetched (timing
	// machine only; Gambatte hwtests sprites/sprite_late_enable_*).
	static ACID_CONST int objab = AcidKnob("ACID_OBJAB", 0);
	static ACID_CONST int lead = AcidKnob("ACID_OBJAL", 2);
	if (objab && !p.cgb && !m.emits && p.obj_defer_left)
	{
		--p.obj_defer_left;
		if (LcdcTm(p, m) & 0x02)
		{
			const int late = lead - p.obj_defer_left;
			p.obj_defer_left = 0;
			m.obj_fetch_slot = p.obj_defer_slot;
			m.sprite_used_mask |= 1ull << p.obj_defer_slot;
			m.during_obj = true;
			m.obj_fetch_state = 200;
			p.obj_wait[0] = 0;
			for (int i = 0; i < late; ++i) FetcherDot(p, m);   // the fetcher was not held meanwhile
			ObjMachineDot(p, m, mem);
			return true;
		}
	}
	if (!((LcdcTm(p, m) & 0x02) || p.cgb))
	{
		if (objab && !m.emits && !BlobPalUnit(mem))
		{
			const int s = SpriteMatchAt(p, m, XForObjMatch(m));
			if (s >= 0 && s < GB_OAM_SCAN_LIMIT)
			{
				p.obj_defer_slot = static_cast<uint8_t>(s);
				p.obj_defer_left = static_cast<uint8_t>(lead);
			}
		}
		return false;
	}
	int s;
	while ((s = SpriteMatchAt(p, m, XForObjMatch(m))) >= 0)
	{
		m.sprite_used_mask |= 1ull << s;
		if (s >= GB_OAM_SCAN_LIMIT)
		{
			ObjFetchInstant(p, m, s);
			continue;
		}
		m.obj_fetch_slot = static_cast<uint8_t>(s);
		m.during_obj = true;
		m.obj_fetch_state = 200;
		p.obj_wait[m.emits ? 1 : 0] = 0;
		ObjMachineDot(p, m, mem);
		return true;
	}
	return false;
}

// Emit the popped BG pixel (+ the popped OBJ FIFO pixel) to the framebuffer.
SGB_HOT_INLINE void EmitPixel(Ppu &p, PixelMachine &m, uint8_t bg_color, uint8_t bg_attr, bool is_window,
               uint8_t obj_c, uint8_t obj_flags, bool odd_square)
{
	const uint8_t bg_lay = static_cast<uint8_t>((is_window ? GB_PIXEL_WINDOW : GB_PIXEL_BG) |
	                                            (odd_square ? GB_PIXEL_CHECKER : 0));
	if (!m.emits) return;   // the timing skeleton produces no pixels
	const int x = m.lcd_x;
	if (x < 0 || x >= GB_SCREEN_WIDTH || p.ly >= GB_SCREEN_HEIGHT) return;

	uint8_t  *const line  = &p.framebuffer[p.ly * GB_SCREEN_WIDTH];
	uint8_t  *const lay   = &p.layer[p.ly * GB_SCREEN_WIDTH];
	uint16_t *const cline = &p.color_fb[p.ly * GB_SCREEN_WIDTH];

	const bool bg_hidden = is_window ? !p.show_window : !p.show_bg;

	if (!p.cgb)
	{
		// BGP is sampled live at emission; LCDC.0/.1 one dot behind — except
		// the line's FIRST pixel, whose enable mux resolves one dot later
		// (Coffee GB DmgPixelFifo first-pixel split; m3_lcdc_*_change at x=0).
		const uint8_t mux = (x == 0) ? p.lcdc : p.lcdc_shadow;
		const uint8_t bgc = (mux & 0x01) ? bg_color : 0;
		const uint8_t disp_bg = bg_hidden ? 0 : bgc;

		p.scanline_bg_raw[x] = bgc;
		p.scanline_raw[x]    = bgc;
		if (!p.present_hold)
		{
			line[x] = ApplyPalette(p.bgp, disp_bg);
			lay[x]  = bg_lay;
		}
		if (p.show_obj && (mux & 0x02) && obj_c != 0 &&
		    (!(obj_flags & 0x80) || disp_bg == 0))
		{
			p.scanline_raw[x] = obj_c;
			if (!p.present_hold)
			{
				line[x] = ApplyPalette((obj_flags & 0x10) ? p.obp1 : p.obp0, obj_c);
				lay[x]  = static_cast<uint8_t>(GB_PIXEL_OBJ |
				          ((obj_flags & 0x10) ? GB_PIXEL_OBJ_PAL1 : 0));
			}
		}
	}
	else
	{
		// DMG-compatibility mode: LCDC.0 off blanks BG and window as on a DMG
		// (Pan Docs LCDC.0) instead of only dropping their priority; the same
		// one-dot mux as the DMG path above.
		if (p.dmg_compat && !(((x == 0) ? p.lcdc : p.lcdc_shadow) & 0x01))
			bg_color = 0, bg_attr = 0;
		p.scanline_bg_raw[x] = bg_color;
		p.scanline_raw[x]    = bg_color;
		if (!p.present_hold)
		{
			line[x]  = bg_color;
			lay[x]   = bg_lay;
			cline[x] = bg_hidden ? CgbBgColor(p, p.bgp, 0, 0)
			                     : CgbBgColor(p, p.bgp, bg_attr & 0x07, bg_color);
		}
		if (p.show_obj && (p.lcdc & 0x02) && obj_c != 0)
		{
			const bool bg_master = (p.lcdc & 0x01) != 0;
			const bool bg_wins   = !bg_hidden && bg_master && bg_color != 0 &&
			                       ((bg_attr & 0x80) || (obj_flags & 0x80));
			if (!bg_wins)
			{
				p.scanline_raw[x] = obj_c;
				if (!p.present_hold)
				{
					line[x]  = obj_c;
					lay[x]   = GB_PIXEL_OBJ;
					cline[x] = CgbObjColor(p, obj_flags & 0x07, obj_c, obj_flags);
				}
			}
		}
	}
}

// LCDC.5 as the window comparator/disable machinery sees it — a few dots
// behind the CPU write (the LCD output-latch crossing; env ACID_WD).
// Window activation comparator (SameBoy render loop head). Runs once per
// loop iteration, before object handling. Returns true when the WX=0 +
// fine-scroll case burns the dot (the iteration resumes next dot).
bool WindowCheckDot(Ppu &p, PixelMachine &m)
{
	const uint8_t wxv = WxView(p, m);
	static ACID_CONST int wdc = AcidKnob("ACID_WDC", -1);
	const bool win_en_cmp = wdc < 0 ? WinEnView(p, m) : (wdc == 0 ? ((p.lcdc & 0x20) != 0)
	                                                              : ((p.lcdc_shadow & 0x20) != 0));
	const bool wy_ok = p.wy_triggered || (WyFixedPoints(p) && WyLineMatch(p));
	if (m.fetch_is_window || !wy_ok || !win_en_cmp)
		return false;
	// DMG LCD/PPU desync catch-up: a WX match was masked by an LCDC.5-off
	// pulse; re-enabling within 3 dots activates as if at the match dot,
	// rolling the emitted pixels back (Coffee GB windowCatchUpPos).
	if (!p.cgb && m.win_catchup_pos >= 0 && !m.win_activated_line)
	{
		static ACID_CONST RevKnob dmgk("ACID_DMG", 0, 2);
		const int dmg = dmgk.at(p.rev_dmg_08);
		const int gap = static_cast<int>(m.pos) - m.win_catchup_pos;
		if (gap >= 0 && gap <= dmg)
		{
			int target = m.win_catchup_pos;
			if (gap == dmg)
				++target;   // dmg_blob retains one more LCD pixel at max gap
			while (static_cast<int>(m.pos) > target)
			{
				RewindPixel(m);
				--m.pos;
			}
			m.win_catchup_pos = -1;
			++m.window_line;
			m.fetch_is_window = true;
			m.win_fresh       = true;
			m.fetch_tile_x    = 0;
			BgFifoClear(m);
			m.fetch_stage = 0;
			m.fetch_dot   = 0;
			p.window_active  = true;
			p.window_start_x = m.lcd_x;
			m.win_activated_line = true;
			FetcherDot(p, m);   // the fetch restarted back at the match dot
			return false;
		}
	}
	bool act = false;
	if (wxv == 0)
	{
		if (m.pos == 0xF9) act = true;                       // -7
		else if (m.pos == 0xF0 && (ScxTm(p, m) & 7)) act = true;   // -16 + fine scroll
		else if (m.pos >= 0xF1 && m.pos <= 0xF8) act = true; // -15..-8
	}
	else if (wxv < 166u + (p.cgb ? 1u : 0u))
	{
		// The timing machine commits to the window a few dots after the
		// position matches (ACID_WMD): a disable landing in between wins.
		static ACID_CONST SpeedKnob wmdk = CgbKnob("ACID_WMD", 0);
		const int wmd = m.emits ? 0 : wmdk.at(p);
		if (wxv == static_cast<uint8_t>(m.pos + 7 - wmd))
			act = true;
		else if (!p.cgb && wxv == static_cast<uint8_t>(m.pos + 6) &&
		         p.wx_write_cooldown == 0)
		{
			// DMG LCD/PPU desync: the comparator fires a dot early and
			// rolls the panel back one pixel (strikethrough).
			act = true;
			static ACID_CONST int wdsy = AcidKnob("ACID_WDSY", 0);
			if (wdsy && m.lcd_x > 0) --m.lcd_x;
		}
	}
	if (act)
	{
		static ACID_CONST int wld = AcidKnob("ACID_WLD", 0);
		static ACID_CONST int wld_d = AcidKnob("ACID_WLD_D", 0);
		if (p.cgb ? wld : wld_d)
		{
			WinSnap &w = p.wsnap[m.emits ? 1 : 0];
			std::memcpy(w.bgf_color, m.bgf_color, 8);
			std::memcpy(w.bgf_attr,  m.bgf_attr,  8);
			std::memcpy(w.bgf_layer, m.bgf_layer, 8);
			w.bgf_head = m.bgf_head; w.bgf_count = m.bgf_count;
			w.fetch_stage = m.fetch_stage; w.fetch_dot = m.fetch_dot;
			w.fetch_tile = m.fetch_tile; w.fetch_attr = m.fetch_attr;
			w.fetch_lo = m.fetch_lo; w.fetch_hi = m.fetch_hi; w.fetch_tile_x = m.fetch_tile_x;
			w.fetch_map_addr = m.fetch_map_addr; w.fetch_data_addr = m.fetch_data_addr;
			w.fetch_y_latch = m.fetch_y_latch; w.fetch_pause = m.fetch_pause;
			w.fetch_tileset = m.fetch_tileset;
			static ACID_CONST SpeedKnob wlds = CgbKnob("ACID_WLDS", 5);   // dots a disable can still undo it
			w.left = static_cast<uint8_t>(wlds.at(p)); w.elapsed = 1;      // this dot is the first stalled one
		}
		++m.window_line;
		m.fetch_tile_x = 0;
		BgFifoClear(m);
		m.fetch_is_window = true;
		m.fetch_stage = 0;
		m.fetch_dot   = 0;
		m.win_fresh   = true;
		p.window_active  = true;
		p.window_start_x = m.lcd_x;
		if (wxv == 0 && (p.scx & 7) && !p.cgb)
		{
			m.iter_resume = true;   // the activation itself costs a dot
			return true;
		}
	}
	else if (!p.cgb && wxv == 166 && wxv == static_cast<uint8_t>(m.pos + 7))
	{
		// WX=166 matches but never engages — the line counter still ticks
		// (dmg-acid2 WIL test).
		++m.window_line;
	}
	return false;
}

// SameBoy render_pixel_if_possible: pop one pixel, run the position
// machine's scroll-discard states, emit when on-screen.
SGB_HOT_INLINE void RenderDotHot(Ppu &p, PixelMachine &m, Memory &mem)
{
	if (((LcdcTm(p, m) & 0x02) || p.cgb) && SpritePendingAtRaw0(p, m))
		return;
	if (m.bgf_count == 0)
		return;

	uint8_t c, at;
	bool win, odd = false;
	if (m.bgf_insert)
	{
		m.bgf_insert = false;
		c = 0; at = 0; win = m.fetch_is_window;
	}
	else
	{
		c   = m.bgf_color[m.bgf_head];
		at  = m.bgf_attr[m.bgf_head];
		win = (m.bgf_layer[m.bgf_head] & 1) != 0;
		odd = (m.bgf_layer[m.bgf_head] & 2) != 0;
		m.bgf_head = static_cast<uint8_t>((m.bgf_head + 1) & 7);
		--m.bgf_count;
	}
	// The OBJ FIFO pops in step with every BG pop — dropped pixels consume
	// sprite pixels too (left-edge clipping falls out of this).
	uint8_t obj_c = 0, obj_fl = 0;
	if (m.objf_size > 0)
	{
		obj_c  = m.objf_color[m.objf_head];
		obj_fl = m.objf_flags[m.objf_head];
		m.objf_head = static_cast<uint8_t>((m.objf_head + 1) & 7);
		--m.objf_size;
	}
	else
	{
		++m.objf_uflow;
	}

	if (static_cast<uint8_t>(m.pos + 16) < 8)
	{
		if (!m.emits)
		{
			p.disc_dot = p.dot_time; p.disc_pos = m.pos; p.disc_fresh = m.win_fresh;
			p.disc_hit = (m.pos & 7) == (ScxTm(p, m) & 7) || (m.win_fresh && (m.pos & 7) == 6 && (ScxTm(p, m) & 7) == 7);
		}
		bool hit = (m.pos & 7) == (ScxTm(p, m) & 7) || (m.win_fresh && (m.pos & 7) == 6 && (ScxTm(p, m) & 7) == 7);
		// ACID_OMDISC: the output machine follows the timing machine's
		// compares - one pipeline on hardware (Gambatte M3Start).
		static ACID_CONST SpeedKnob omd = CgbKnob("ACID_OMDISC", 0);
		const uint8_t k = m.disc_step < 96 ? m.disc_step : 95;
		if (!m.emits) p.disc_rec[k] = hit ? 1 : 0;
		else if (omd.at(p) && m.disc_step < 96) hit = p.disc_rec[k] != 0;
		if (m.disc_step < 255) ++m.disc_step;
		if (hit)
			m.pos = 0xF8;
		else if (m.pos == 0xF7)
		{
			m.pos = 0xF0;
			return;
		}
	}
	m.win_fresh = false;

	if (m.pos >= 160)
	{
		++m.pos;
		return;
	}

	EmitPixel(p, m, c, at, win, obj_c, obj_fl, odd);
	++m.pos;
	++m.lcd_x;
	p.draw_x = m.lcd_x;
	// The mode-0 STAT source pulses a few dots before the visible flip
	// (SameBoy fires it at the last pixel; ours lands early to match the
	// CPU-observed grid).
	static ACID_CONST int m0pre = AcidKnob("ACID_M0PRE", -1);
	if (!m.emits && m.lcd_x == GB_SCREEN_WIDTH - m0pre &&
	    (p.lcdc & 0x80) && (p.stat & 0x08) && !p.stat_line_high)
	{
		mem.if_ = static_cast<uint8_t>(mem.if_ | IRQ_LCDSTAT);
		p.stat_line_high = true;
	}
}

// The catch-up paths, off the per-dot path.
void RenderDot(Ppu &p, PixelMachine &m, Memory &mem)
{
	RenderDotHot(p, m, mem);
}

} // anonymous

static bool StatEvOn(const Ppu &p);
static void StatEvDot(Ppu &p, Memory &mem);
static void StatEvLcdOn(Ppu &p, Memory &mem);

// True while the LCD is still receiving pixels for this line. The output
// machine trails the timing skeleton, so a write landing just after the
// skeleton's mode-3 ends is still a mid-line write as far as the pixels
// are concerned.
static bool PpuRendering(const Ppu &p)
{
	return p.mode == PpuMode::Transfer || !p.om.done;
}

bool PpuLcdDraining(const Ppu &p) { return PpuRendering(p); }

// The palette-write transition pixel only shows on "blob" DMG units.
static bool BlobPalUnit(const Memory &mem)
{
	// ACID_PALU: force the unit type (0 = the early glob-top DMG, 1 = later
	// units such as DMG-CPU-08, which Gambatte's references come from).
	static ACID_CONST RevKnob paluk("ACID_PALU", -1, 1);
	const int palu = paluk.at(mem.rev_dmg_08);
	if (palu >= 0) return palu == 0;
	return !mem.cart || mem.cart->pal_unit == 0;
}

// STAT's mode bits trail the machine by a fixed LCD lag, not by however
// far the output machine has drifted behind the timing skeleton.
static bool StatShowsTransfer(const Ppu &p)
{
	if (p.mode == PpuMode::Transfer) return true;
	static ACID_CONST int hold = AcidKnob("ACID_HOLDN", 1);
	static ACID_CONST int holdl = AcidKnob("ACID_HOLDL", 4);
	return !p.om.done && p.mode_clock < (p.lcdon_line ? holdl : hold);
}

void PpuReset(Ppu &p)
{
	{
		static ACID_CONST int bskew = AcidKnob("ACID_BSKEW", 1);
		p.boot_skew = static_cast<uint8_t>(bskew);
	}
	std::memset(p.vram,        0, sizeof p.vram);
	std::memset(p.oam,         0, sizeof p.oam);
	std::memset(p.framebuffer,     0, sizeof p.framebuffer);
	std::memset(p.raw_framebuffer, 0, sizeof p.raw_framebuffer);
	std::memset(p.layer,           0, sizeof p.layer);
	std::memset(p.scanline_bg_raw, 0, sizeof p.scanline_bg_raw);
	std::memset(p.scanline_raw,    0, sizeof p.scanline_raw);
	p.lcdc = 0x91;   // LCD on, BG on, BG tile data at 0x8000, BG map at 0x9800.
	p.stat = 0x85;
	p.scy = p.scx = p.ly = p.lyc = 0;
	p.bgp = 0xFC; p.obp0 = 0xFF; p.obp1 = 0xFF;
	p.wy = p.wx = 0;
	p.mode = PpuMode::OamScan;
	// Every line starts its OAM scan a few dots before LY advances; boot
	// has to start on that same phase or the first frames run skewed.
	{
		static ACID_CONST int lsw0 = AcidKnob("ACID_LSW", 4);
		static ACID_CONST int boot = AcidKnob("ACID_BOOT", 0);
		p.mode_clock = -lsw0 + boot;
	}
	p.line_mode = Ppu::LINE_DOTS_ONLY;
	p.quiet     = 0;
	p.tm = PixelMachine{};
	p.om = PixelMachine{};
	p.om.emits = true;
	p.wx_write_cooldown = 0;
	p.lcdon_first   = false;
	p.lcdon_pad     = 0;
	p.lcdon_line    = false;
	p.stop_display  = 0;
	p.mode3_hold    = -1;
	p.pal_glitch    = 0;
	p.ly_lag        = 0;
	p.scan_y_bus = p.scan_x_bus = 0;
	p.stat_line_high = false;
	p.vblank_irq_at = 0;
	p.stat_irq_delay = 0;
	p.present_hold  = false;
	p.blank_defer   = 0;
	p.boot_logo_hold = false;
	p.frame_ready   = false;
	p.t_cycles      = 0;
	p.draw_x        = 0;
	p.sprite_count  = 0;
	p.window_active = false;
	p.window_start_x = 0;
	p.wy_triggered  = false;
	p.mode3_sprite_stall = 0;
	p.latched_wx    = 0;
	p.latched_bgp   = p.bgp;
	std::memset(p.color_fb, 0, sizeof p.color_fb);
	p.vbk = 0;
	p.bcps = p.ocps = 0;
	std::memset(p.bg_pal,  0xFF, sizeof p.bg_pal);
	std::memset(p.obj_pal, 0xFF, sizeof p.obj_pal);
	p.cgb_pal_written = false;
	// Dot-exact timing state.
	p.ds = false;
	p.vly_early = false;
	p.stat_prev = p.stat; p.lyc_prev = p.lyc;
	p.stat_wr_dot = p.lyc_wr_dot = p.dot_time - 1000;
	p.irqv_line = p.irqv_line_b = false;
	p.ly_change_dot = p.dot_time - 1000;
	p.lcdc_early_on = p.wx_early_on = p.scx_early_on = false;
	p.wy_d1 = p.wy_d2 = p.wy_d3 = p.wy_d4 = p.wy;
	p.hist_run = 4;
	p.obj_size_dot = p.dot_time - 1000;
	p.tsg_arm = 0;
	p.wsnap[0] = WinSnap{};
	p.wsnap[1] = WinSnap{};
	p.td_on = false; p.td_cnt = 0;
	p.scx_tm = p.scx; p.scx_tm_pend = 0; p.scx_tm_cnt = 0;
	p.disc_dot = -1000; p.disc_hit = false;
	p.we_up_cnt = 0;
	p.wc_started[0] = p.wc_started[1] = false;
	p.sev = StatEv{};
	p.sev.stat = p.stat; p.sev.lyc = p.lyc;
}

// Mode-3 exit: strikethrough fill, WX=166 carry, stall math, HBlank.
// The output machine finished its line: fill any pixels the LCD never
// received (a WX desync leaves lcd_x short) and publish the scanline.
static void Mode3FillShort(Ppu &p, PixelMachine &m)
{
	if (m.lcd_x < GB_SCREEN_WIDTH && p.ly < GB_SCREEN_HEIGHT)
	{
		uint8_t  *const line  = &p.framebuffer[p.ly * GB_SCREEN_WIDTH];
		uint8_t  *const lay   = &p.layer[p.ly * GB_SCREEN_WIDTH];
		uint16_t *const cline = &p.color_fb[p.ly * GB_SCREEN_WIDTH];
		for (int x = m.lcd_x; x < GB_SCREEN_WIDTH; ++x)
		{
			p.scanline_raw[x]    = x ? p.scanline_raw[x - 1] : 0;
			p.scanline_bg_raw[x] = x ? p.scanline_bg_raw[x - 1] : 0;
			if (!p.present_hold)
			{
				line[x]  = x ? line[x - 1]
				             : (p.cgb ? 0 : ApplyPalette(p.bgp, 0));
				lay[x]   = x ? lay[x - 1] : GB_PIXEL_BG;
				cline[x] = x ? cline[x - 1] : CgbBgColor(p, p.bgp, 0, 0);
			}
		}
		m.lcd_x = GB_SCREEN_WIDTH;
	}
}

static void Mode3OutputExit(Ppu &p, PixelMachine &m)
{
	Mode3FillShort(p, m);
	FinalizeScanline(p);
}

// WX=166 at line end: the window pre-arms for the next line with
// tile_x=1 and the line counter ticks once more (SameBoy). Per machine.
static void Mode3WxCarry(Ppu &p, PixelMachine &m)
{
	// ACID_WCY: the request stands whatever LCDC.5 says now; the next line
	// start decides, and ticks the line counter there (Gambatte hwtests
	// window/on_screen/wxA6_*).
	static ACID_CONST int wcy = AcidKnob("ACID_WCY", 0);
	if (wcy)
	{
		if (!p.cgb && p.wy_triggered && p.wx == 166) m.win_carry = true;
		p.wc_started[m.emits ? 1 : 0] = m.fetch_is_window && (p.lcdc & 0x20);
		return;
	}
	if (!p.cgb && p.wy_triggered && (p.lcdc & 0x20) && p.wx == 166)
	{
		m.win_carry = true;
		++m.window_line;
	}
}

// The timing skeleton finished: mode 3 ends here, which is what STAT, LY,
// the interrupts and the CPU's memory locks follow.
static bool Mode3Exit(Ppu &p, PixelMachine &m, Memory &mem)
{
	Mode3WxCarry(p, m);
	// Mode-3 length is emergent; expose the overrun as the legacy
	// "sprite stall" so HBlank shrinks to keep the 456-dot line.
	p.mode3_sprite_stall = static_cast<int16_t>(p.mode_clock - MODE3_DOTS);
	p.mode_clock  = 0;
	p.mode        = PpuMode::HBlank;
	MemHdmaHBlank(mem);
	return true;
}

// One dot of one mode-3 machine. Returns true when this machine has
// finished the line (pos reached 160).
static bool Mode3Dot(Ppu &p, PixelMachine &m, Memory &mem)
{

	// --- SameBoy position_in_line render loop, one dot per call ---
	if (m.entry_wait > 0)
	{
		--m.entry_wait;
		return false;
	}
	if (m.machine_stall > 0)
	{
		--m.machine_stall;
		return false;
	}
	// ACID_XS=1: the mode-0 transition lands one dot after the last
	// pop (SameBoy sleeps once between the loop break and the STAT
	// flip); the extra dot renders nothing.
	{
		static ACID_CONST int xs = AcidKnob("ACID_XS", 0);
		if (xs > 0 && m.pos == 160 && m.entry_wait == 0)
		{
			if (p.mode3_hold < 0)
			{
				p.mode3_hold = static_cast<int16_t>(xs);
				return false;
			}
			if (p.mode3_hold > 0 && --p.mode3_hold > 0)
				return false;
			p.mode3_hold = -1;
			return true;
		}
	}

	// An in-flight object fetch owns the dot outright (pops paused).
	if (m.obj_fetch_state > 0)
	{
		ObjMachineDot(p, m, mem);
		return false;
	}

	bool to_render = false;
	if (m.obj_overlay)
	{
		// The fetched row lands now; a chained object at the same column
		// starts immediately, otherwise the iteration falls through to
		// the pop (the loop head does NOT re-run mid-iteration).
		m.obj_overlay = false;
		ObjOverlayRow(p, m, m.obj_lo, m.obj_hi, m.obj_flags_bus,
		              p.sprites[m.obj_fetch_slot].oam_idx);
		if (ObjHandleMatches(p, m, mem))
			return false;
		to_render = true;
	}

	if (!to_render)
	{
		const bool skip_head = m.iter_resume;
		m.iter_resume = false;
		// Commit or drop a pending window activation: the match dot's
		// register state must survive one dot or the fetch never starts
		// (Coffee GB windowPendingTicks). The pixel popped during the
		// pending dot rolls back so the activation lands at the match.
		if (m.win_pend)
		{
			m.win_pend = 0;
			if (p.wx == m.win_pend_wx && (p.cgb || WinEnView(p, m)))
			{
				static ACID_CONST int wroll = AcidKnob("ACID_WROLL", 1);
				if (wroll && m.pos != m.win_pend_pos)
				{
					RewindPixel(m);
					m.pos = m.win_pend_pos;
				}
				++m.window_line;
				m.fetch_tile_x = 0;
				BgFifoClear(m);
				m.fetch_is_window = true;
				m.fetch_stage = 0;
				m.fetch_dot   = 0;
				m.win_fresh   = true;
				p.window_active  = true;
				p.window_start_x = m.lcd_x;
				if (p.wx == 0 && (p.scx & 7) && !p.cgb)
					m.machine_stall = 1;
				if (!m.win_activated_line)
					FetcherDot(p, m);   // the fetch restarted back at the match dot
				m.win_activated_line = true;
			}
		}
		// A window dying while its first tile is still being fetched
		// disables the push-stage insertion glitch for the rest of the
		// line. This has to be sampled before the kill below, which
		// clears the very flag it keys off (SameBoy
		// disable_window_pixel_insertion_glitch).
		{
			const bool win_en_now = WinEnView(p, m);
			if (m.win_en_prev && !win_en_now && m.win_fresh)
				m.win_insert_disable = true;
			m.win_en_prev = win_en_now;
		}
		// CGB: LCDC.5 dropping during the window's start-up fetch undoes the
		// start; only the dots already stalled are lost (Gambatte hwtests
		// window/late_disable_*).
		// DMG: only a disable right on the match undoes it - the match then
		// never happened (no stall, no line tick); later ones run their course.
		static ACID_CONST int wldn_d = AcidKnob("ACID_WLDN_D", 1);
		if (p.wsnap[m.emits ? 1 : 0].left)
		{
			WinSnap &w = p.wsnap[m.emits ? 1 : 0];
			if (!m.fetch_is_window || m.done) w.left = 0;
			else if (!p.cgb && w.elapsed > wldn_d) w.left = 0;
			else if (!WinEnView(p, m))
			{
				if (!p.cgb) --m.window_line;
				static ACID_CONST SpeedKnob wldo = CgbKnob("ACID_WLDO", 0);
				std::memcpy(m.bgf_color, w.bgf_color, 8);
				std::memcpy(m.bgf_attr,  w.bgf_attr,  8);
				std::memcpy(m.bgf_layer, w.bgf_layer, 8);
				m.bgf_head = w.bgf_head; m.bgf_count = w.bgf_count;
				m.fetch_stage = w.fetch_stage; m.fetch_dot = w.fetch_dot;
				m.fetch_tile = w.fetch_tile; m.fetch_attr = w.fetch_attr;
				m.fetch_lo = w.fetch_lo; m.fetch_hi = w.fetch_hi; m.fetch_tile_x = w.fetch_tile_x;
				m.fetch_map_addr = w.fetch_map_addr; m.fetch_data_addr = w.fetch_data_addr;
				m.fetch_y_latch = w.fetch_y_latch; m.fetch_pause = w.fetch_pause;
				m.fetch_tileset = w.fetch_tileset;
				m.fetch_is_window = false;
				m.win_fresh       = false;
				// The background fetch lost nothing: catch it up.
				for (int i = 0; i < w.elapsed + wldo.at(p); ++i)
					FetcherDot(p, m);
				// Double speed: the write was already there a dot or two back.
				static ACID_CONST SpeedKnob wlde = CgbKnob("ACID_WLDE", 0);
				for (int i = 0; i < wlde.at(p) && i < w.elapsed; ++i)
				{
					RenderDot(p, m, mem);
					FetcherDot(p, m);
				}
				w.left = 0;
			}
			else { ++w.elapsed; --w.left; }
		}
		// How far into the tile a window fetch can still be killed.
		static ACID_CONST int wks = AcidKnob("ACID_WKS", 0);
		// DMG: clearing LCDC.5 kills the window fetch only while it is
		// still early (through the map read); later stages complete and
		// push their window tile (Coffee GB; m3_lcdc_win_en_change_multiple).
		if (!p.cgb && m.fetch_is_window && !WinEnView(p, m) &&
		    m.obj_fetch_state == 0 && m.fetch_stage <= wks)
		{
			if (m.fetch_stage != 0 || m.fetch_dot != 0)
			{
				m.fetch_stage = 0;
				m.fetch_dot   = 0;
			}
			m.fetch_is_window = false;
			m.win_fresh       = false;
		}
		// A window that dies while its first tile is still being fetched
		// disables the push-stage insertion glitch for the rest of the
		// line. Each machine sees the drop on its own dot, so latch it
		// here rather than at the CPU write (SameBoy
		// disable_window_pixel_insertion_glitch).
		// A WX match landing while the pulse has the window off arms the
		// desync catch-up (only before the line's first activation).
		if (!p.cgb && !m.fetch_is_window && !WinEnView(p, m) &&
		    !m.win_activated_line && p.wy_triggered &&
		    p.wx >= 7 && p.wx < 166 && p.wx_write_cooldown == 0 &&
		    p.wx == static_cast<uint8_t>(m.pos + 7))
			m.win_catchup_pos = static_cast<int16_t>(m.pos);
		if (!skip_head && WindowCheckDot(p, m))
			return false;
		// WX re-match while the window is active with a fresh tile fetch
		// queued: one blank pixel squeezes into the stream (SameBoy
		// insert_bg_pixel; mealybug m3_wx_4/5/6_change).
		if (p.wx == static_cast<uint8_t>(m.pos + 7) && (!p.cgb || p.wx == 0) &&
		    m.fetch_is_window && !m.win_fresh &&
		    m.fetch_stage == 0 && m.fetch_dot == 0 && m.bgf_count == 8)
			m.bgf_insert = true;

		SpriteDiscardPassed(p, m, XForObjMatch(m));
		if (ObjHandleMatches(p, m, mem))
			return false;
	}

	RenderDotHot(p, m, mem);
	FetcherDot(p, m);

	if (m.pos == 160)
	{
		{
			static ACID_CONST int xs2 = AcidKnob("ACID_XS", 0);
			if (xs2 > 0)
				return false;   // exit handled at the top of the next dot
		}
		return true;
	}

	return false;
}

// A machine at the start of mode 3: 8 junk pixels in its BG FIFO, which the
// position counter's prefix drops.
static void PrimeMachine(PixelMachine &pm, bool emits, int delay, int32_t wline, bool carry)
{
	pm = PixelMachine{};
	pm.emits       = emits;
	pm.entry_delay = static_cast<uint8_t>(delay);
	pm.entry_wait  = pm.entry_delay;
	pm.window_line = wline;
	pm.bgf_count   = 8;
	pm.fetch_is_window = carry;
	pm.fetch_tile_x    = carry ? 1 : 0;
	pm.win_activated_line = carry;
	std::memset(pm.objf_owner, 0xFF, sizeof pm.objf_owner);
}

// ---- Tile lines -----------------------------------------------------------
// The two dot machines decide how long a line takes and where a write lands
// in it. With no write in it, its length follows from LineKey alone, so the
// machines run once per distinct key (LINE_MEASURE) and later lines replay
// the measured dots and draw whole tiles (LINE_PLAN).

namespace {

// Bitplane byte -> 8 pixels of 0/1, leftmost first in memory; [1] X-flipped.
struct PlaneTable
{
	uint8_t px[2][256][8];
	PlaneTable()
	{
		for (int v = 0; v < 256; ++v)
			for (int i = 0; i < 8; ++i)
			{
				px[0][v][i] = static_cast<uint8_t>((v >> (7 - i)) & 1);
				px[1][v][i] = static_cast<uint8_t>((v >> i) & 1);
			}
	}
};
const PlaneTable g_planes;

inline uint64_t Px8(const uint8_t *s) { uint64_t v; std::memcpy(&v, s, 8); return v; }
inline void Put8(uint8_t *d, uint64_t v) { std::memcpy(d, &v, 8); }
constexpr uint64_t ALL8 = 0x0101010101010101ull;

inline uint64_t TileRow(uint8_t lo, uint8_t hi, bool flip)
{
	return Px8(g_planes.px[flip][lo]) | (Px8(g_planes.px[flip][hi]) << 1);
}

// A DMG palette register applied to 8 pixels at once.
inline uint64_t Shade8(uint64_t c, uint8_t pal)
{
	const uint64_t s0 = (pal & 3) * ALL8;
	const uint64_t d1 = (((pal >> 2) ^ pal) & 3) * ALL8;
	const uint64_t d2 = (((pal >> 4) ^ pal) & 3) * ALL8;
	const uint64_t d3 = ((pal ^ (pal >> 2) ^ (pal >> 4) ^ (pal >> 6)) & 3) * ALL8;
	const uint64_t b0 = (c & ALL8) * 0xFF, b1 = ((c >> 1) & ALL8) * 0xFF;
	return s0 ^ (b0 & d1) ^ (b1 & d2) ^ (b0 & b1 & d3);
}

struct LineBuf
{
	// Tiles overhang the line on both sides.
	uint8_t color[8 + GB_SCREEN_WIDTH + 16];
	uint8_t attr[8 + GB_SCREEN_WIDTH + 16];
	uint8_t layer[8 + GB_SCREEN_WIDTH + 16];
};

// VRAM offset of a map entry's row data (low plane).
inline uint32_t MapTileAddr(const Ppu &p, uint32_t map, uint32_t y, uint8_t &attr)
{
	const uint8_t tile = p.vram[map];
	attr = p.cgb ? p.vram[0x2000 + map] : 0;
	uint32_t fine = y & 7;
	if (attr & 0x40) fine = 7 - fine;
	const uint32_t base = (p.lcdc & 0x10) ? tile * 16u
	                                      : 0x1000u + static_cast<uint32_t>(static_cast<int8_t>(tile) * 16);
	return ((attr & 0x08) ? 0x2000u : 0u) + base + fine * 2;
}

// Tiles from screen x (may be < 0, > -8) to the right edge.
void DrawTiles(const Ppu &p, LineBuf &b, int x, uint32_t map_row, uint32_t col, uint32_t y, uint8_t lay)
{
	for (; x < GB_SCREEN_WIDTH; x += 8, col = (col + 1) & 31)
	{
		uint8_t attr;
		const uint32_t map = map_row + col;
		const uint32_t a = MapTileAddr(p, map, y, attr);
		const uint8_t square = ((map ^ (map >> 5)) & 1) ? GB_PIXEL_CHECKER : 0;
		Put8(&b.color[8 + x], TileRow(p.vram[a], p.vram[a + 1], (attr & 0x20) != 0));
		Put8(&b.attr[8 + x], attr * ALL8);
		Put8(&b.layer[8 + x], static_cast<uint8_t>(lay | square) * ALL8);
	}
}

// The scan's objects as one row of pixels; returns false if none shows.
bool DrawObjects(const Ppu &p, uint8_t *color, uint8_t *flags)
{
	if (!p.sprite_count || (!p.cgb && !(p.lcdc & 0x02))) return false;
	uint8_t order[40];
	const int n = p.sprite_count;
	for (int i = 0; i < n; ++i)
	{
		// DMG: leftmost first, then scan order. CGB: scan order.
		int j = i;
		if (!p.cgb)
			for (; j > 0 && p.sprites[order[j - 1]].x > p.sprites[i].x; --j) order[j] = order[j - 1];
		order[j] = static_cast<uint8_t>(i);
	}
	std::memset(color, 0, GB_SCREEN_WIDTH);
	const bool h16 = (p.lcdc & 0x04) != 0;
	bool any = false;
	for (int i = 0; i < n; ++i)
	{
		const Ppu::SpriteHit &h = p.sprites[order[i]];
		if (h.x <= -8 || h.x >= GB_SCREEN_WIDTH) continue;
		const uint8_t tile = p.oam[h.oam_idx * 4 + 2], fl = p.oam[h.oam_idx * 4 + 3];
		uint8_t ty = static_cast<uint8_t>((p.ly - h.y) & (h16 ? 15 : 7));
		if (fl & 0x40) ty ^= h16 ? 15 : 7;
		uint32_t a = (h16 ? (tile & 0xFE) : tile) * 16u + ty * 2u;
		if (p.cgb && (fl & 0x08)) a += 0x2000;
		if (!(p.vram[a] | p.vram[a + 1])) continue;
		uint8_t px[8];
		Put8(px, TileRow(p.vram[a], p.vram[a + 1], (fl & 0x20) != 0));
		for (int k = 0; k < 8; ++k)
		{
			const int x = h.x + k;
			if (x < 0 || x >= GB_SCREEN_WIDTH || !px[k] || color[x]) continue;
			color[x] = px[k];
			flags[x] = fl;
			any = true;
		}
	}
	return any;
}

// The whole line with the registers as they stand; EmitPixel's rules.
void DrawTileLine(Ppu &p, const LineTiming &t, int32_t window_line)
{
	if (p.ly >= GB_SCREEN_HEIGHT) return;
	LineBuf b;
	const uint32_t y = static_cast<uint8_t>(p.ly + p.scy);
	const int win_x = t.om_win ? static_cast<int>(p.wx) - 7 : GB_SCREEN_WIDTH;
	if (win_x > 0)
		DrawTiles(p, b, -(p.scx & 7), ((p.lcdc & 0x08) ? 0x1C00u : 0x1800u) + (y >> 3) * 32,
		          p.scx >> 3, y, GB_PIXEL_BG);
	if (t.om_win)
	{
		const uint32_t wy = static_cast<uint32_t>(window_line) & 0xFF;
		DrawTiles(p, b, win_x, ((p.lcdc & 0x40) ? 0x1C00u : 0x1800u) + (wy >> 3) * 32, 0, wy, GB_PIXEL_WINDOW);
	}

	uint8_t  *const line  = &p.framebuffer[p.ly * GB_SCREEN_WIDTH];
	uint8_t  *const lay   = &p.layer[p.ly * GB_SCREEN_WIDTH];
	uint16_t *const cline = &p.color_fb[p.ly * GB_SCREEN_WIDTH];
	const bool show = !p.present_hold;

	// LCDC.0 off blanks BG and window on the DMG and in compatibility mode.
	if ((!p.cgb || p.dmg_compat) && !(p.lcdc & 0x01))
	{
		std::memset(b.color, 0, sizeof b.color);
		std::memset(b.attr, 0, sizeof b.attr);
	}
	const uint8_t *const bg = b.color + 8;
	std::memcpy(p.scanline_bg_raw, bg, GB_SCREEN_WIDTH);
	std::memcpy(p.scanline_raw,    bg, GB_SCREEN_WIDTH);

	const bool hide = !p.show_bg || !p.show_window;   // a host layer toggle is off
	const auto hidden = [&](int x) {
		return (b.layer[8 + x] & GB_PIXEL_LAYER) == GB_PIXEL_WINDOW ? !p.show_window : !p.show_bg;
	};
	uint16_t lut[32];
	if (show)
	{
		std::memcpy(lay, b.layer + 8, GB_SCREEN_WIDTH);
		if (!p.cgb)
		{
			for (int x = 0; x < GB_SCREEN_WIDTH; x += 8)
				Put8(&line[x], Shade8(Px8(&bg[x]), p.bgp));
			if (hide)
				for (int x = 0; x < GB_SCREEN_WIDTH; ++x)
					if (hidden(x)) line[x] = ApplyPalette(p.bgp, 0);
		}
		else
		{
			std::memcpy(line, bg, GB_SCREEN_WIDTH);
			for (int i = 0; i < 32; ++i)
				lut[i] = CgbBgColor(p, p.bgp, static_cast<uint8_t>(i >> 2), static_cast<uint8_t>(i & 3));
			const uint8_t *const at = b.attr + 8;
			for (int x = 0; x < GB_SCREEN_WIDTH; ++x)
				cline[x] = lut[((at[x] & 7) << 2) | bg[x]];
			if (hide)
				for (int x = 0; x < GB_SCREEN_WIDTH; ++x)
					if (hidden(x)) cline[x] = lut[0];
		}
	}

	uint8_t oc[GB_SCREEN_WIDTH], of[GB_SCREEN_WIDTH];
	if (!p.show_obj || !(p.lcdc & 0x02) || !DrawObjects(p, oc, of)) return;
	for (int x = 0; x < GB_SCREEN_WIDTH; x += 8)
	{
		if (!Px8(&oc[x])) continue;
		for (int i = x; i < x + 8; ++i)
		{
			if (!oc[i]) continue;
			const uint8_t c = oc[i], fl = of[i];
			const bool hid = hide && hidden(i);
			if (!p.cgb)
			{
				if ((fl & 0x80) && !hid && bg[i]) continue;
				p.scanline_raw[i] = c;
				if (!show) continue;
				line[i] = ApplyPalette((fl & 0x10) ? p.obp1 : p.obp0, c);
				lay[i]  = static_cast<uint8_t>(GB_PIXEL_OBJ | ((fl & 0x10) ? GB_PIXEL_OBJ_PAL1 : 0));
			}
			else
			{
				if (!hid && (p.lcdc & 0x01) && bg[i] && ((b.attr[8 + i] | fl) & 0x80)) continue;
				p.scanline_raw[i] = c;
				if (!show) continue;
				line[i]  = c;
				lay[i]   = GB_PIXEL_OBJ;
				cline[i] = CgbObjColor(p, fl & 0x07, c, fl);
			}
		}
	}
}

// This line's key; false when it needs the dot machines (state in flight,
// or one of the cases where they do not draw plain tiles).
bool LineMakeKey(const Ppu &p, const Memory &mem, LineKey &k)
{
	if (p.lcdon_line || p.stop_display || mem.dma_active || p.ly >= GB_SCREEN_HEIGHT) return false;
	if (p.td_cnt | p.scx_tm_cnt | p.we_up_cnt | p.tsg_count | p.pal_glitch | p.wx_write_cooldown |
	    p.hist_run | p.tile_sel_glitch | p.obj_defer_left) return false;
	if (p.td_on || p.lcdc_early_on || p.wx_early_on || p.scx_early_on) return false;
	if (p.lcdc_shadow != p.lcdc || p.wx_d1 != p.wx || p.wy_d1 != p.wy) return false;
	if (p.tm.fetch_is_window || p.om.fetch_is_window) return false;   // WX=166 carried over
	if (p.scx_tm != p.scx) return false;

	const bool wy_ok = p.wy_triggered || (WyFixedPoints(p) && WyLineMatch(p));
	const bool win = wy_ok && (p.lcdc & 0x20) && p.wx < (p.cgb ? 167 : 166);
	if (win && p.wx < 7) return false;                  // starts inside the scroll prefix
	if (!p.cgb && wy_ok)
	{
		if (p.wx >= 166) { if (p.wx == 166) return false; }
		// Window off but armed: a WX match at a tile push slips a pixel in.
		else if (!win && (p.wx == 0 || ((p.wx + 1 + p.scx) & 7) == 0)) return false;
	}
	k.scx = p.scx & 7;
	k.wx  = win ? p.wx : 0xFF;
	const bool objs = p.cgb || (p.lcdc & 0x02);
	k.flags = static_cast<uint8_t>(0x80 | (p.cgb ? 1 : 0) | (p.ds ? 2 : 0));
	int n = 0;
	const int cnt = p.sprite_count < GB_OAM_SCAN_LIMIT ? p.sprite_count : GB_OAM_SCAN_LIMIT;
	for (int i = 0; i < cnt; ++i)
	{
		const uint8_t raw = static_cast<uint8_t>(p.sprites[i].x + 8);
		if (raw >= GB_SCREEN_WIDTH + 8) continue;
		if (!objs)
		{
			if (raw >= GB_SCREEN_WIDTH) return false;   // may leave a deferred fetch behind
			continue;
		}
		int j = n++;
		for (; j > 0 && k.x[j - 1] > raw; --j) k.x[j] = k.x[j - 1];
		k.x[j] = raw;
	}
	for (; n < GB_OAM_SCAN_LIMIT; ++n) k.x[n] = 0xFF;
	return true;
}

inline uint32_t LineSlot(const LineKey &k)
{
	uint64_t a, b;
	std::memcpy(&a, &k, 8);
	std::memcpy(&b, reinterpret_cast<const uint8_t *>(&k) + 8, 8);
	const uint64_t h = (a * 0x9E3779B97F4A7C15ull) ^ ((b + (a >> 32)) * 0xC2B2AE3D27D4EB4Full);
	return static_cast<uint32_t>((h ^ (h >> 29)) * 0x9E3779B97F4A7C15ull >> 54) & (GB_LINE_MEMO - 1);
}

} // namespace

// Mode 3 is about to start; both machines are primed.
static void LineBegin(Ppu &p, const Memory &mem)
{
	p.line_mode = Ppu::LINE_DOTS_ONLY;
#ifdef SGB_PPU_VERIFY
	if (p.dots_only) return;
#endif
	if (!LineMakeKey(p, mem, p.line_key)) return;
	p.line_slot = static_cast<uint16_t>(LineSlot(p.line_key));
	p.line_dot  = 0;
	p.line_mem_dot = 0;
	p.line_undo_n  = 0;
	p.line_wline[0] = p.tm.window_line;
	p.line_wline[1] = p.om.window_line;
	const LineMemo &e = p.line_memo[p.line_slot];
	if (std::memcmp(&e.key, &p.line_key, sizeof e.key) == 0)
	{
		p.line_t = e.t;
		p.line_mode = Ppu::LINE_PLAN;
	}
	else
	{
		p.line_t = LineTiming{};
		p.line_mode = Ppu::LINE_MEASURE;
	}
}

// After a dot of the real machines on a line being measured.
static void LineMeasureDot(Ppu &p)
{
	++p.line_dot;
	LineTiming &t = p.line_t;
	if (!t.d_px && p.om.lcd_x > 0)    t.d_px = p.line_dot;
	if (!t.d159 && p.tm.lcd_x >= 159) t.d159 = p.line_dot;
	if (!t.d_tm && p.tm.done)         t.d_tm = p.line_dot;
	if (!p.om.done) return;
	t.d_om   = p.line_dot;
	t.tm_win = p.tm.fetch_is_window;
	t.om_win = p.om.fetch_is_window;
	t.win_x  = p.window_start_x;
	t.d_mem  = p.line_mem_dot;
	t.hi_col = p.line_hi_col;
	t.hi_win = p.line_hi_win;
	p.line_mode = Ppu::LINE_DOTS_ONLY;
	LineMemo &e = p.line_memo[p.line_slot];
	e.key = p.line_key;
	e.t   = t;
}

// The machines from the line's start to its current dot. The registers are
// still what they were then; the line's interrupts have already been raised.
static void LineReplay(Ppu &p, Memory &mem)
{
	const int64_t now = p.dot_time;
	const int delay = p.om.entry_delay;
	PrimeMachine(p.tm, false, 0, p.line_wline[0], false);
	PrimeMachine(p.om, true, delay, p.line_wline[1], false);
	for (int i = 1; i <= p.line_dot; ++i)
	{
		p.dot_time = now - p.line_dot + i;
		if (!p.tm.done && Mode3Dot(p, p.tm, mem))
		{
			p.tm.done = true;
			Mode3WxCarry(p, p.tm);
		}
		if (!p.om.done && Mode3Dot(p, p.om, mem))
		{
			p.om.done = true;
			Mode3WxCarry(p, p.om);
			Mode3FillShort(p, p.om);
		}
	}
	p.dot_time      = now;
	p.draw_x        = p.om.lcd_x;
	p.window_active = p.om.fetch_is_window || p.om.win_carry;
}

// VRAM as the line fetched it, for the time of a replay or the drawing.
static void LineVramSwap(Ppu &p, bool old)
{
	const int n = p.line_undo_n;
	for (int i = 0; i < n; ++i)
	{
		auto &u = p.line_undo[old ? n - 1 - i : i];
		std::swap(p.vram[u.at], u.v);
	}
}

void PpuVramTouchSlow(Ppu &p, Memory &mem, uint32_t at)
{
	if (p.line_mode == Ppu::LINE_MEASURE) return;   // the dots do not depend on it
	if (p.line_dot >= p.line_t.d_mem && p.line_undo_n < sizeof p.line_undo / sizeof p.line_undo[0])
	{
		auto &u = p.line_undo[p.line_undo_n++];
		u.at = static_cast<uint16_t>(at);
		u.v  = p.vram[at];
		return;
	}
	PpuBreakLineSlow(p, mem);
}

void PpuBreakLineSlow(Ppu &p, Memory &mem)
{
	const uint8_t was = p.line_mode;
	p.line_mode = Ppu::LINE_DOTS_ONLY;
	p.quiet     = 0;
	if (was != Ppu::LINE_PLAN) return;
	LineVramSwap(p, true);
	LineReplay(p, mem);
	LineVramSwap(p, false);
	p.line_undo_n = 0;
}

// A machine as it stands once it has run its line.
static void LineMachineEnd(Ppu &p, PixelMachine &m, bool win)
{
	m.pos   = GB_SCREEN_WIDTH;
	m.lcd_x = GB_SCREEN_WIDTH;
	m.done  = true;
	m.fetch_is_window = win;
	if (win) ++m.window_line;
	Mode3WxCarry(p, m);
}

#ifdef SGB_PPU_VERIFY
static void LineVerify(const Ppu &p, const Ppu &ref);
#endif

// The output machine's last dot: the picture and everything the machines
// leave behind for the next line.
static void LineCommit(Ppu &p, Memory &mem)
{
	LineVramSwap(p, true);
#ifdef SGB_PPU_VERIFY
	static thread_local Ppu ref;
	ref = p;
	ref.line_mode = Ppu::LINE_DOTS_ONLY;
	LineReplay(ref, mem);
#endif
	(void)mem;
	const LineTiming &t = p.line_t;
	p.line_mode = Ppu::LINE_DOTS_ONLY;
	LineMachineEnd(p, p.om, t.om_win);
	DrawTileLine(p, t, p.om.window_line);
	p.draw_x        = GB_SCREEN_WIDTH;
	p.window_active = t.om_win;
	if (t.tm_win || t.om_win) p.window_start_x = t.win_x;
	p.wsnap[0].left = p.wsnap[1].left = 0;

	// The OAM bus keeps the last fetched object's tile byte.
	if (p.cgb || (p.lcdc & 0x02))
	{
		int last = -1;
		for (int i = 0; i < p.sprite_count && i < GB_OAM_SCAN_LIMIT; ++i)
			if (p.sprites[i].x < GB_SCREEN_WIDTH && (last < 0 || p.sprites[i].x >= p.sprites[last].x))
				last = i;
		if (last >= 0) p.scan_y_bus = p.oam[p.sprites[last].oam_idx * 4 + 2];
	}
	// ... and the tile-data bus the last plane byte (LCDC.4 glitch).
	if (p.cgb)
	{
		const uint32_t y = t.hi_win ? static_cast<uint32_t>(p.om.window_line) & 0xFF
		                            : static_cast<uint8_t>(p.ly + p.scy);
		const uint32_t map = ((p.lcdc & (t.hi_win ? 0x40 : 0x08)) ? 0x1C00u : 0x1800u) + (y >> 3) * 32 +
		                     ((t.hi_col + (t.hi_win ? 0 : p.scx >> 3)) & 31);
		uint8_t attr;
		p.sel_glitch_data = p.vram[MapTileAddr(p, map, y, attr) + 1];
	}
#ifdef SGB_PPU_VERIFY
	LineVerify(p, ref);
#endif
	LineVramSwap(p, false);
	p.line_undo_n = 0;
	FinalizeScanline(p);
}

// One dot of a planned line. Returns true when mode 3 ended on it.
static bool LinePlanDot(Ppu &p, Memory &mem)
{
	const LineTiming &t = p.line_t;
	++p.line_dot;
	bool ended = false;
	if (p.line_dot == t.d159) p.tm.lcd_x = 159;   // the mode-0 interrupt counts from here
	if (p.line_dot == t.d_tm)
	{
		LineMachineEnd(p, p.tm, t.tm_win);
		ended = Mode3Exit(p, p.tm, mem);
	}
	if (p.line_dot == t.d_om) LineCommit(p, mem);
	return ended;
}

#ifdef SGB_PPU_VERIFY
// Every tile line against the dot machines.
static void LineVerify(const Ppu &p, const Ppu &ref)
{
	static long lines = 0, bad = 0;
	const int o = p.ly * GB_SCREEN_WIDTH;
	const char *why = nullptr;
	if (!ref.tm.done || !ref.om.done) why = "length";
	else if (std::memcmp(p.framebuffer + o, ref.framebuffer + o, GB_SCREEN_WIDTH)) why = "framebuffer";
	else if (std::memcmp(p.color_fb + o, ref.color_fb + o, GB_SCREEN_WIDTH * 2)) why = "color_fb";
	else if (std::memcmp(p.layer + o, ref.layer + o, GB_SCREEN_WIDTH)) why = "layer";
	else if (std::memcmp(p.scanline_raw, ref.scanline_raw, GB_SCREEN_WIDTH)) why = "raw";
	else if (std::memcmp(p.scanline_bg_raw, ref.scanline_bg_raw, GB_SCREEN_WIDTH)) why = "bg_raw";
	else if (p.tm.window_line != ref.tm.window_line || p.om.window_line != ref.om.window_line) why = "window_line";
	else if (p.tm.fetch_is_window != ref.tm.fetch_is_window || p.om.fetch_is_window != ref.om.fetch_is_window) why = "is_window";
	else if (p.tm.win_carry != ref.tm.win_carry || p.om.win_carry != ref.om.win_carry) why = "carry";
	else if (p.wc_started[0] != ref.wc_started[0] || p.wc_started[1] != ref.wc_started[1]) why = "wc_started";
	else if (p.window_active != ref.window_active || p.window_start_x != ref.window_start_x) why = "window_x";
	else if (p.scan_y_bus != ref.scan_y_bus) why = "oam bus";
	else if (p.cgb && p.sel_glitch_data != ref.sel_glitch_data) why = "tile bus";
	else if (p.obj_defer_left != ref.obj_defer_left) why = "defer";
	++lines;
	if (why && ++bad <= 20)
		fprintf(stderr, "LINE %s: ly %d cgb %d lcdc %02X scx %02X scy %02X wx %02X wy %02X objs %d x0 %d d %d/%d/%d\n",
		        why, p.ly, p.cgb, p.lcdc, p.scx, p.scy, p.wx, p.wy, p.sprite_count,
		        p.sprite_count ? p.sprites[0].x + 8 : -1, p.line_t.d159, p.line_t.d_tm, p.line_t.d_om);
	struct Report { ~Report() { fprintf(stderr, "PPU VERIFY: %ld tile lines, %ld bad\n", lines, bad); } };
	static Report report;
}
#endif

// One GB t-cycle's worth of PPU work. Drives mode 2 sprite eval (latched
// at the mode 2→3 boundary), mode 3 per-pixel render (one pixel per dot,
// re-sampling registers fresh — fixes mid-LY scroll/palette/LCDC tricks),
// and mode 0/1 timing.
inline void ExecPpuDot(Ppu &p, Memory &mem)
{
	++p.dot_time;
	if (p.td_cnt && --p.td_cnt == 0) p.td_on = true;
	if (p.scx_tm_cnt && --p.scx_tm_cnt == 0) p.scx_tm = p.scx_tm_pend;
	if (p.we_up_cnt) --p.we_up_cnt;
	if (p.tsg_count == 0xFF)          // the glitch dot has passed
		p.tile_sel_glitch = p.tsg_count = 0;
	else if (p.tsg_count > 0 && --p.tsg_count == 0)
	{
		p.tile_sel_glitch = 1;
		p.tsg_count = 0xFF;
	}
	if (p.pal_glitch > 0 && --p.pal_glitch == 0)
	{
		uint8_t *r = p.pal_glitch_reg == 0 ? &p.bgp
		           : p.pal_glitch_reg == 1 ? &p.obp0 : &p.obp1;
		*r = p.pal_glitch_next;
	}
	p.mode_clock += 1;
	bool transitioned = false;

	// Deferred VBlank IRQ — latch IF.VBLANK once the CPU catches up to the
	// LY=144 dot (cycle-precise), see Ppu::vblank_irq_at for rationale.
	static ACID_CONST SpeedKnob vbck = CgbKnob("ACID_VBC", -1000);
	const bool vbc_on = Grid(p) && vbck.at(p) > -1000;
	if (p.vblank_irq_at != 0 && mem.cpu &&
	    (vbc_on ? p.t_cycles : mem.cpu->t_cycles) >= p.vblank_irq_at)
	{
		mem.if_ = static_cast<uint8_t>(mem.if_ | IRQ_VBLANK);
		mem.ppu_irq_dot = p.dot_time;
		p.vblank_irq_at = 0;
	}

	if (p.stat_irq_delay > 0)
	{
		--p.stat_irq_delay;
		if (p.stat_irq_delay == 0)
		{
			mem.if_ = static_cast<uint8_t>(mem.if_ | IRQ_LCDSTAT);
		}
	}

	switch (p.mode)
	{
	case PpuMode::OamScan:
		// Pulse over: let the line fall so a later source can edge again.
		// With the source off the line cannot change here.
		if (p.mode_clock == OAM_IRQ_DOTS && (p.stat & 0x20)) RecomputeStatLine(p, mem, true);
		// The WY comparator runs continuously while the window is enabled,
		// so a brief mode-2 enable pulse still arms it (m2_win_en_toggle).
		if (WyFixedPoints(p))
		{
			// Two samples around the line change (line dots 450 and 454 of
			// the line ending), one early in line 0.
			const int  n    = kWywe.at(p);
			const bool we   = ((p.lcdc_early_on ? p.lcdc_early : p.lcdc) & 0x20) != 0;
			const uint8_t wy_n = n <= 1 ? p.wy : n == 2 ? p.wy_d1 : n == 3 ? p.wy_d2 : n == 4 ? p.wy_d3 : p.wy_d4;
			if (p.ly == 0)
			{
				if (!p.lcdon_first && p.mode_clock == kWy0.at(p))
					p.wy_triggered = we && p.wy == 0;
			}
			else
			{
				if (n <= 0 && p.mode_clock == kWya.at(p) && we && p.wy == p.ly - 1) p.wy_triggered = true;
				if (n > 0 && p.mode_clock == kWya.at(p) + n - 1 && (p.lcdc & 0x20) && wy_n == p.ly - 1) p.wy_triggered = true;
				if (p.mode_clock == kWyb.at(p) && we && p.wy == p.ly) p.wy_triggered = true;
			}
		}
		else if ((p.lcdc & 0x20) && p.ly == p.wy)
			p.wy_triggered = true;
		// STAT flips to mode 3 at line dot 84 (SameBoy grid; entered at -4).
		// Keeping the subtraction at 80 hands mode 3 a 4-dot head start on
		// mode_clock, which the stall math turns into a 4-dot-shorter HBlank.
		{
			if (p.mode_clock < MODE2_DOTS + (p.lcdon_first ? kScanLcdOn : p.cgb ? kScanXvc : kScanXv))
				break;
			if (p.lcdon_first)
			{
				static ACID_CONST int lp = AcidKnob("ACID_LPAD", -4);
				p.lcdon_pad = static_cast<int16_t>(lp);
			}
		}
		{
			const bool was_lcdon = p.lcdon_first;
			p.lcdon_line  = was_lcdon;
			p.lcdon_first = false;
			p.mode_clock -= MODE2_DOTS;
			p.mode        = PpuMode::Transfer;
			// Latch the per-LY sprite list at the mode 2→3 boundary (the
			// hardware OAM scan's outcome) in scan order — the FIFO's
			// fetch order then produces X/OAM priority naturally.
			EvalSprites(p, mem);
			// The line the LCD comes on in had no OAM scan: no objects on it
			// (Gambatte hwtests enable_display/enable_display_ly0_sprites_*).
			static ACID_CONST int l0ns = AcidKnob("ACID_L0NS", 0);
			if (l0ns && was_lcdon) p.sprite_count = 0;

			// Prime both dot machines. Each starts with 8 junk pixels in
			// its BG FIFO (the position machine's prefix drops them). The
			// skeleton runs from the STAT flip; the output machine trails
			// it so its register and VRAM reads land on the hardware dots.
			static ACID_CONST int entry = AcidKnob("ACID_ENTRY", 4);
			static ACID_CONST int entryc = AcidKnob("ACID_ENTRYC", 4);
			static ACID_CONST int entryl = AcidKnob("ACID_ENTRYL", entry);
			const int odelay = was_lcdon ? entryl : p.cgb ? entryc : entry;
			for (int mi = 0; mi < 2; ++mi)
			{
				PixelMachine &pm = mi ? p.om : p.tm;
				static ACID_CONST int wcy = AcidKnob("ACID_WCY", 0);
				// ACID_WCE_D: an LCDC.5 switch-on still on its way counts here too.
				static ACID_CONST int wce_l = AcidKnob("ACID_WCE_D", 0);
				const bool lc5 = (wce_l && !p.cgb && p.lcdc_early_on) ? (p.lcdc_early & 0x20) != 0 : (p.lcdc & 0x20) != 0;
				const bool carry = pm.win_carry && (!wcy || lc5);
				const bool late_on = wce_l && !p.cgb && carry && !(p.lcdc & 0x20) && !p.wc_started[mi];
				const int32_t wline = pm.window_line + ((wcy && carry) ? 1 : 0) + (late_on ? 1 : 0);
				PrimeMachine(pm, mi != 0, mi ? odelay : 0, wline, carry);
			}
			p.draw_x        = 0;
			p.window_active = p.om.fetch_is_window;
			p.mode3_sprite_stall  = 0;

			// Legacy latches — kept for savestate layout and the SGB
			// capture consumers; the fetcher itself reads live registers.
			p.latched_wx  = p.wx;
			p.latched_bgp = p.bgp;
			p.fetch_scy   = p.scy;
			// Arm the window WY-trigger once LY == WY while it's enabled.
			if (!WyFixedPoints(p) && (p.lcdc & 0x20) && p.ly == p.wy)
				p.wy_triggered = true;
			LineBegin(p, mem);
			transitioned = true;
		}
		break;

	case PpuMode::Transfer:
	{
// Both machines advance on every mode-3 dot. The skeleton decides when
// mode 3 ends; the output machine trails it by entry_delay dots and keeps
// running into HBlank until it has produced all 160 pixels.
		if (p.line_mode == Ppu::LINE_PLAN)
		{
			transitioned = LinePlanDot(p, mem);
			break;
		}
		if (!p.tm.done && Mode3Dot(p, p.tm, mem))
		{
			p.tm.done = true;
			transitioned = Mode3Exit(p, p.tm, mem);
		}
		if (!p.om.done && Mode3Dot(p, p.om, mem))
		{
			p.om.done = true;
			Mode3WxCarry(p, p.om);
			Mode3OutputExit(p, p.om);
		}
		p.draw_x        = p.om.lcd_x;
		p.window_active = p.om.fetch_is_window || p.om.win_carry;
		if (p.line_mode) LineMeasureDot(p);
		break;
	}

	case PpuMode::HBlank:
	{
		// The output machine trails the skeleton, so it finishes its line a
		// few dots into HBlank.
		if (p.line_mode == Ppu::LINE_PLAN)
			LinePlanDot(p, mem);
		else if (!p.om.done)
		{
			if (Mode3Dot(p, p.om, mem))
			{
				p.om.done = true;
				Mode3WxCarry(p, p.om);
				Mode3OutputExit(p, p.om);
				p.draw_x = p.om.lcd_x;
			}
			if (p.line_mode) LineMeasureDot(p);
		}

		// Mode 0 absorbs the sprite stall so the scanline still totals 456
		// dots — including the 4-dot line-start window (below) during which
		// STAT still reads mode 0 while LY has already advanced.
		const int32_t mode0_length = MODE0_DOTS - 4 - p.mode3_sprite_stall +
		                             p.lcdon_pad;
		if (p.mode_clock >= mode0_length)
		{
			p.mode_clock -= mode0_length;
			p.mode_clock -= 4;
			p.lcdon_pad = 0;
			{
				// The LCD's output stage needs a few lines to settle after
				// an enable; those flips read back on the enable-line grid.
				static ACID_CONST int lyn = AcidKnob("ACID_LYN", 2);
				if (p.lcdon_line) p.ly_lag = static_cast<uint8_t>(lyn);
				else if (p.ly_lag) --p.ly_lag;
			}
			p.lcdon_line  = false;
			p.ly_prev     = p.ly;
			p.ly_change_t = p.t_cycles;
			p.ly_change_dot = p.dot_time;
			++p.ly;
			if (p.icd_feed) S9xSGBOnPpuHBlank();
			if (p.ly == VISIBLE_LINES)
			{
				p.mode          = PpuMode::VBlank;
				// The OAM STAT source also pulses at vblank start, on the
				// same cycle as the vblank IRQ (mooneye vblank_stat_intr).
				if ((p.stat & 0x20) && !p.stat_line_high && p.stat_irq_delay == 0 &&
				    !(Grid(p) && IrqViewOn()))
				{
					static ACID_CONST int vp = AcidKnob("ACID_VP", 8);
					static ACID_CONST SpeedKnob vpc = CgbKnob("ACID_VPC", vp);
					p.stat_irq_delay = static_cast<uint8_t>(Grid(p) ? vpc.at(p) : vp);
				}
				p.frame_ready   = true;
				++p.frame_no;
				p.present_hold  = false;
				p.tm.window_line = -1;
				p.om.window_line = -1;
				p.window_active = false;
				p.wy_triggered  = false;
				{
					static ACID_CONST SpeedKnob vbc = CgbKnob("ACID_VBC", -1000);
					p.vblank_irq_at = p.t_cycles + ((Grid(p) && vbc.at(p) > -1000) ? vbc.at(p) : GB_VBLANK_IRQ_OFFSET);
				}
				if (p.icd_feed) S9xSGBOnPpuVBlank();
				KissLinkFrame(mem);
				TvRemoteFrame(mem);
				IrPetFrame(mem);
			}
			else
			{
				p.mode = PpuMode::OamScan;
			}
			RelatchLyc(p, mem);
			transitioned = true;
		}
		break;
	}

	case PpuMode::VBlank:
		// LY=153 hardware quirk (Pan Docs §STAT.lyc-glitch):
		// On real DMG, LY only reads as 153 for the first 4 dots of
		// scanline 153, then visibly becomes 0 for the remaining 452
		// dots while the PPU stays in mode 1 (VBlank). That early LY=0
		// is the moment LYC=0 STAT IRQ rises on real hardware — not at
		// scanline 0 as a naive scanline-end counter would imply.
		// Models the LY transition; the actual end-of-scanline-153 →
		// scanline-0 mode transition happens 452 dots later.
		{
			const int vlyc = kVlyc.at(p);
			if (Grid(p) && vlyc > 0 && p.ly >= VISIBLE_LINES && p.ly < 153 && !p.vly_early &&
			    p.mode_clock == LINE_DOTS - vlyc)
			{
				p.vly_early   = true;
				p.ly_prev     = p.ly;
				p.ly_change_t = p.t_cycles;
				p.ly_change_dot = p.dot_time;
				++p.ly;
				RelatchLyc(p, mem);
				transitioned = true;
			}
		}
		if (p.ly == 153 && !p.vly_early && p.mode_clock == (Grid(p) ? kF153c.at(p) : 4))
		{
			p.ly_prev     = 153;
			p.ly_change_t = p.t_cycles;
			p.ly_change_dot = p.dot_time;
			p.ly = 0;
			RelatchLyc(p, mem);
			transitioned = true;
		}
		if (p.mode_clock >= LINE_DOTS)
		{
			p.mode_clock -= LINE_DOTS;
			if (p.ly == 0)
			{
				// Quirk already set LY=0; the scanline-153 → scanline-0
				// boundary just transitions mode to OamScan with LY
				// unchanged.
				p.mode = PpuMode::OamScan;
			}
			else
			{
				// CGB VBlank lines may already have raised LY a few dots early.
				if (!p.vly_early)
					++p.ly;
				p.vly_early = false;
				if (p.ly >= TOTAL_LINES)
				{
					// Safety fallback (shouldn't fire if the quirk did).
					p.ly   = 0;
					p.mode = PpuMode::OamScan;
				}
				RelatchLyc(p, mem);
			}
			// The WY latch clears at frame start, not at vblank entry:
			// LY already reads 0 for the last 452 dots of line 153, so a
			// window armed by a write in that gap must not reach line 0
			// (SameBoy clears it at current_line = 0).
			if (p.mode == PpuMode::OamScan) p.wy_triggered = false;
			transitioned = true;
		}
		break;
	}

	if (transitioned)
		RecomputeStatLine(p, mem, true);

	// WX-write suppression pulse (SameBoy wx_just_changed): a write between
	// dots must still read as "just changed" during the NEXT dot's window
	// comparator, so the decrement happens at end-of-dot, not entry.
	if (p.wx_write_cooldown > 0) --p.wx_write_cooldown;
	// The histories only move for the four dots after a register changes.
	if (p.lcdc_shadow != p.lcdc || p.wx_d1 != p.wx || p.wy_d1 != p.wy)
		p.hist_run = 4;
	if (p.hist_run)
	{
		--p.hist_run;
		p.lcdc_d4 = p.lcdc_d3;
		p.lcdc_d3 = p.lcdc_d2;
		p.lcdc_d2 = p.lcdc_shadow;
		p.lcdc_shadow = p.lcdc;
		p.wx_d4 = p.wx_d3;
		p.wx_d3 = p.wx_d2;
		p.wx_d2 = p.wx_d1;
		p.wx_d1 = p.wx;
		p.wy_d4 = p.wy_d3;
		p.wy_d3 = p.wy_d2;
		p.wy_d2 = p.wy_d1;
		p.wy_d1 = p.wy;
	}
	if (StatEvOn(p))
		StatEvDot(p, mem);
	else if (Grid(p) && IrqViewOn())
		CgbStatIrqView(p, mem);
}

// An LCD that is off shows a blank panel: white on CGB, the lightest shade
// on DMG (SameBoy GB_display_vblank, Mesen).
static void BlankPanel(Ppu &p)
{
	std::memset(p.framebuffer, 0, sizeof p.framebuffer);
	for (uint16_t &c : p.color_fb) c = 0x7FFF;
	std::memset(p.layer, GB_PIXEL_BG, sizeof p.layer);
}

void PpuOnCpuStop(Ppu &p, Memory &mem, bool cgb_hw)
{
	PpuTouch(p, mem);
	if (!cgb_hw)
	{
		// DMG: the oscillator halts and the panel drains to white.
		std::memset(p.framebuffer, 0, sizeof p.framebuffer);
		std::memset(p.layer, GB_PIXEL_BG, sizeof p.layer);
		p.stop_display = 1;
	}
	else if (p.mode == PpuMode::Transfer && (p.lcdc & 0x80))
	{
		// CGB stopped during mode 3: VRAM stays accessible, the panel
		// keeps showing the current picture.
		p.stop_display = 3;
	}
	else
	{
		// CGB: PPU keeps scanning but reads all-black.
		std::memset(p.framebuffer, 3, sizeof p.framebuffer);
		std::memset(p.color_fb, 0, sizeof p.color_fb);
		std::memset(p.layer, GB_PIXEL_BG, sizeof p.layer);
		p.stop_display = 2;
	}
}

void PpuOnCpuStopEnd(Ppu &p)
{
	p.quiet = 0;
	p.stop_display = 0;
}

// Dots ahead in which nothing is due: HBlank once the output machine and the
// mode-0 point are done with the line, VBlank and the OAM scan between their
// line points, a planned line up to its end. This mirrors ExecPpuDot step for
// step: every countdown, history and event it services must be idle.
static int32_t PpuQuietDots(const Ppu &p)
{
#ifdef SGB_PPU_VERIFY
	if (p.dots_only) return 0;
#endif
	if (p.mode == PpuMode::Transfer && p.line_mode != Ppu::LINE_PLAN) return 0;
	if (p.td_cnt | p.scx_tm_cnt | p.we_up_cnt | p.tsg_count | p.pal_glitch |
	    p.stat_irq_delay | p.wx_write_cooldown | p.hist_run)
		return 0;
	if (p.vblank_irq_at != 0) return 0;
	if (p.lcdc_shadow != p.lcdc || p.wx_d1 != p.wx || p.wy_d1 != p.wy) return 0;

	int32_t left = LINE_DOTS;
	// Stop short of clock t (as counted by now), if it is still ahead.
	const auto stop = [&left](int32_t now, int32_t t) {
		if (t > now && t - now - 1 < left) left = t - now - 1;
	};
	const int32_t c = p.mode_clock;
	switch (p.mode)
	{
	case PpuMode::Transfer:
		if (p.line_dot >= p.line_t.d159) return 0;
		stop(p.line_dot, p.line_t.d159);
		break;
	case PpuMode::HBlank:
	{
		if (!p.om.done) return 0;
		const int32_t end = MODE0_DOTS - 4 - p.mode3_sprite_stall + p.lcdon_pad;
		if (c >= end) return 0;
		stop(c, end);
		break;
	}
	case PpuMode::VBlank:
		if (c >= LINE_DOTS) return 0;
		stop(c, LINE_DOTS);
		stop(c, LINE_DOTS - kVlyc.at(p));
		stop(c, Grid(p) ? kF153c.at(p) : 4);
		break;
	default:
	{
		// OAM scan: short of the STAT flip, off the end of the mode-2 pulse
		// and off the WY samples.
		const int32_t end = MODE2_DOTS + (p.lcdon_first ? kScanLcdOn : p.cgb ? kScanXvc : kScanXv);
		if (c >= end) return 0;
		stop(c, end);
		stop(c, OAM_IRQ_DOTS);
		if (WyFixedPoints(p))
		{
			const int w = kWywe.at(p);
			stop(c, kWy0.at(p));
			stop(c, kWya.at(p));
			stop(c, kWya.at(p) + w - 1);
			stop(c, kWyb.at(p));
		}
		else if ((p.lcdc & 0x20) && p.ly == p.wy && !p.wy_triggered)
			return 0;
		break;
	}
	}

	if (StatEvOn(p))
	{
		const StatEv &e = p.sev;
		if (e.lc < 0 || e.oneshot || e.m0_cnt > 0) return 0;
		if (p.mode == PpuMode::HBlank)
		{
			if (!e.m0_passed) return 0;
		}
		else if (p.mode != PpuMode::Transfer)
			stop(c, kSevLc0.at(p));
		stop(e.lc, 452 + kSevO2.at(p));
		stop(e.lc, 454 + kSevO20.at(p));
		stop(e.lc, 454 + kSevO1.at(p));
		stop(e.lc, 454 + kSevOl.at(p));
		stop(e.lc, 6 + kSevOl0.at(p));
	}
	else
		return 0;
	return left;
}

void PpuStep(Ppu &p, Memory &mem, int32_t tcycles)
{
	if (tcycles <= 0) return;
	if (p.quiet >= tcycles)
	{
		PpuPassQuiet(p, tcycles);
		return;
	}
	p.quiet = 0;
	p.t_cycles += tcycles;
	p.ds = mem.double_speed;

	// STOP display override — keep the clock advancing (mode machinery
	// stays live for the host frame loop) but freeze pixel output.
	if (p.stop_display != 0)
	{
		while (tcycles-- > 0)
		{
			const int16_t save_x = p.draw_x;
			ExecPpuDot(p, mem);
			// Undo any pixel the dot emitted — the panel shows the
			// stop pattern, not fresh renders.
			if (p.draw_x != save_x && p.stop_display != 3 &&
			    p.ly < GB_SCREEN_HEIGHT)
			{
				const int x = p.draw_x - 1;
				if (x >= 0 && x < GB_SCREEN_WIDTH)
				{
					p.framebuffer[p.ly * GB_SCREEN_WIDTH + x] =
						(p.stop_display == 1) ? 0 : 3;
					p.color_fb[p.ly * GB_SCREEN_WIDTH + x] =
						(p.stop_display == 1) ? 0x7FFF : 0x0000;
				}
			}
			else if (p.draw_x != save_x && p.stop_display == 3)
			{
				// hold: ExecPpuDot already wrote a fresh pixel; that
				// matches "keeps displaying the same data" since VRAM
				// is untouched while the CPU is stopped.
			}
		}
		return;
	}

	// LCD master disable (LCDC bit 7). Real HW parks the PPU in mode 0
	// with LY=0 until the bit toggles back on; the panel shows blank (see
	// the LCDC write), the SGB keeps its last picture.
	//
	// Crucially: STAT IRQs do NOT fire while the LCD is off. The STAT
	// line is forced low, which means we must NOT call RecomputeStatLine
	// here — that function's "rising edge" detector would see a live
	// HBlank (mode=0) every call and raise IRQ_LCDSTAT on every CPU
	// instruction. Pokemon Yellow's Pikachu-voice routine disables the
	// LCD with STAT bit 3 (HBlank IRQ) still enabled, and we were
	// storm-firing its ISR forever at PC=15C1 (one instruction before
	// RETI, right after POP AF).
	if (!(p.lcdc & 0x80))
	{
		p.mode           = PpuMode::HBlank;
		p.ly             = 0;
		p.mode_clock     = 0;
		p.tm.window_line = -1;
		p.om.window_line = -1;
		p.stat_line_high = (p.stat & 0x40) && (p.stat & 0x04);
		p.irqv_line      = p.stat_line_high;
		p.irqv_line_b    = p.stat_line_high;
		p.vblank_irq_at = 0;
		p.stat_irq_delay = 0;
		p.draw_x         = 0;
		p.window_active  = false;
		p.wy_triggered   = false;
		p.mode3_sprite_stall = 0;
		p.latched_wx     = p.wx;
		p.latched_bgp    = p.bgp;
		// Clear the mode bits (parked mode 0) but latch the LYC coincidence
		// flag — the comparator is frozen while the LCD is off, so bit 2
		// holds its disable-time value (see RecomputeStatLine / Mr. Do!).
		p.stat = static_cast<uint8_t>(p.stat & 0xFC);
		// An LCD that gets switched on from here goes through the CPU's
		// write, which sets the grid on its own.
		p.boot_skew = 0;
		if (p.blank_defer > 0)
		{
			if (p.blank_defer > tcycles)
				p.blank_defer = static_cast<int16_t>(p.blank_defer - tcycles);
			else
			{
				p.blank_defer = 0;
				BlankPanel(p);
			}
		}
		(void)mem;
		return;
	}

	// Swallow the dots a CPU-driven LCD enable would have consumed before
	// its first one (Emulator::Reset decides how many).
	while (p.boot_skew > 0 && tcycles > 0) { --p.boot_skew; --tcycles; }
	while (tcycles > 0)
	{
		const int32_t span = PpuQuietDots(p);
		if (span > 0)
		{
			const int32_t n = span < tcycles ? span : tcycles;
			p.quiet     = span;
			p.t_cycles -= n;            // the whole step is counted already
			PpuPassQuiet(p, n);
			tcycles -= n;
			if (tcycles == 0) return;
		}
		ExecPpuDot(p, mem);
		--tcycles;
	}
}

uint8_t PpuReadReg(const Ppu &p, uint16_t addr)
{
	switch (addr)
	{
		case 0xFF40: return p.lcdc;
		case 0xFF41:
		{
			uint8_t v = static_cast<uint8_t>(p.stat | 0x80);   // bit 7 always 1
			// Line-start glitch: for the first 4 dots of each visible line
			// the mode bits still read 0 even though the OAM scan (and its
			// STAT interrupt) have begun (SameBoy / mooneye lcdon tests).
			{
				static ACID_CONST int msk = AcidKnob("ACID_MSK", -3);
				static ACID_CONST int v3 = AcidKnob("ACID_V3", 0);
				static ACID_CONST int v0 = AcidKnob("ACID_V0", 0);
				static ACID_CONST SpeedKnob v3ck = CgbKnob("ACID_V3C", 4);
				static ACID_CONST SpeedKnob mskck = CgbKnob("ACID_MSKC", 0);
				static ACID_CONST int l0c = AcidKnob("ACID_L0C", 0);
				static ACID_CONST SpeedKnob z0ck = CgbKnob("ACID_Z0C", 0);
				static ACID_CONST int m3xl = AcidKnob("ACID_M3XL", 0);
				const int z0c = z0ck.at(p);
				static ACID_CONST SpeedKnob m3xck = CgbKnob("ACID_M3XC", 0);
				static ACID_CONST SpeedKnob m1ck = CgbKnob("ACID_M1C", 0);
				const int v3c = v3ck.at(p), mskc = mskck.at(p), m3xc = m3xck.at(p), m1c = m1ck.at(p);
				if (!Grid(p) && p.mode == PpuMode::OamScan &&
				    (p.mode_clock <= -msk || p.lcdon_first))
					v = static_cast<uint8_t>(v & ~0x03);
				// The CPU-visible mode runs a few dots ahead of the render
				// machine (mooneye lcdon_timing pins the absolute grid).
				// On CGB, line 0 out of VBlank keeps reading mode 1 up to mode 2,
				// bar one dot of mode 0 in single speed (Gambatte hwtests m1/).
				else if (Grid(p) && p.mode == PpuMode::OamScan && mskc >= 0 &&
				         (p.mode_clock <= mskc || (l0c && p.lcdon_first)))
				{
					const bool wrap = p.ly == 0 && !p.lcdon_first;
					v = static_cast<uint8_t>((v & ~0x03) |
						((wrap && !(z0c && p.mode_clock == mskc)) ? 0x01 : 0x00));
				}
				else if (Grid(p) && p.mode == PpuMode::OamScan && v3c > 0 &&
				         p.mode_clock >= MODE2_DOTS + 7 - v3c)
					v = static_cast<uint8_t>((v & ~0x03) | 0x03);
				else if (Grid(p) && p.mode == PpuMode::HBlank && (p.lcdc & 0x80) && m3xc > 0 &&
				         p.mode_clock < m3xc)
					v = static_cast<uint8_t>((v & ~0x03) | 0x03);
				// The enable line draws a few dots longer than our pipeline runs it.
				else if (Grid(p) && p.mode == PpuMode::HBlank && (p.lcdc & 0x80) && p.lcdon_line &&
				         p.mode_clock < m3xl)
					v = static_cast<uint8_t>((v & ~0x03) | 0x03);
				else if (Grid(p) && p.mode == PpuMode::VBlank && p.ly == VISIBLE_LINES && m1c > 0 &&
				         p.dot_time - p.ly_change_dot < m1c)
					v = static_cast<uint8_t>(v & ~0x03);
				else if (!Grid(p) && !p.lcdon_line && p.mode == PpuMode::OamScan &&
				         p.mode_clock >= MODE2_DOTS + 7 - v3)
					v = static_cast<uint8_t>((v & ~0x03) | 0x03);
				else if (!Grid(p) && !p.lcdon_line && p.mode == PpuMode::Transfer &&
				         v0 > 0 && p.tm.lcd_x >= GB_SCREEN_WIDTH - v0)
					v = static_cast<uint8_t>(v & ~0x03);
				else if (!Grid(p) && p.mode == PpuMode::HBlank &&
				         (p.lcdc & 0x80) && p.stop_display == 0 && StatShowsTransfer(p))
				{
					// STAT keeps reading mode 3 while the LCD is still
					// taking this line's last pixels.
					v = static_cast<uint8_t>((v & ~0x03) | 0x03);
				}
			}
			// Around a line flip the coincidence flag walks old-LY compare,
			// then a matches-nothing gap, then the new LY (Mesen LyForCompare;
			// mooneye lcdon_timing).
			static ACID_CONST int cmp1d = AcidKnob("ACID_CMP1", 4);
			static ACID_CONST int cmp2d = AcidKnob("ACID_CMP2", 4);
			static ACID_CONST SpeedKnob cmp1c = CgbKnob("ACID_CMP1C", cmp1d);
			static ACID_CONST SpeedKnob cmp2c = CgbKnob("ACID_CMP2C", cmp2d);
			const int cmp1 = Grid(p) ? cmp1c.at(p) : cmp1d;
			const int cmp2 = Grid(p) ? cmp2c.at(p) : cmp2d;
			// CGB runs line 153's early wrap to 0 through the same walk.
			static ACID_CONST int c0c = AcidKnob("ACID_C0C", 0);
			if (p.ly == p.ly_prev + 1 ||
			    (c0c && Grid(p) && p.ly == 0 && p.ly_prev == 153 && p.mode == PpuMode::VBlank))
			{
				// CGB works to the dot; DMG keeps its cycle-grained calibration.
				const int64_t dt = Grid(p) ? p.dot_time - p.ly_change_dot
				                         : p.t_cycles - p.ly_change_t;
				if (dt < cmp1)
				{
					v = static_cast<uint8_t>(v & ~0x04);
					if (p.ly_prev == p.lyc)
						v = static_cast<uint8_t>(v | 0x04);
				}
				else if (dt < cmp1 + cmp2)
					v = static_cast<uint8_t>(v & ~0x04);
			}
			return v;
		}
		case 0xFF42: return p.scy;
		case 0xFF43: return p.scx;
		case 0xFF44:
		{
			// FF44 reads lag the internal counter by a few dots — the
			// LY flip lands mid-line-start pipeline (hblank_ly_scx).
			// The shortened line after an LCD enable reads its flip back a
			// dot earlier than a steady line does.
			static ACID_CONST int lyk = AcidKnob("ACID_LYK", 4);
			static ACID_CONST int lyks = AcidKnob("ACID_LYKS", 4);
			// The enable line owns both the reads inside it and the reads
			// just after the flip that ends it.
			static ACID_CONST SpeedKnob lykc = CgbKnob("ACID_LYKC", 0);
			const int lag = Grid(p) ? lykc.at(p) : (p.lcdon_line || p.ly_lag) ? lyk : lyks;
			const int64_t ldt = Grid(p) ? p.dot_time - p.ly_change_dot
			                          : p.t_cycles - p.ly_change_t;
			const bool oldv = ldt < lag && p.ly == p.ly_prev + 1;
			if (oldv)
				return p.ly_prev;
			// CGB: the counter reads old AND new for the dot it increments.
			static ACID_CONST int lyg = AcidKnob("ACID_LYG", 0);
			if (lyg && Grid(p) && p.ly == p.ly_prev + 1 && ldt == lag)
				return static_cast<uint8_t>(p.ly_prev & p.ly);
			// CGB: line 153 keeps reading 153 a little past its wrap to 0.
			static ACID_CONST SpeedKnob l153c = CgbKnob("ACID_L153C", 0);
			if (Grid(p) && p.ly == 0 && p.ly_prev == 153 && p.mode == PpuMode::VBlank &&
			    ldt < l153c.at(p))
				return 153;
			return p.ly;
		}
		case 0xFF45: return p.lyc;
		case 0xFF47: return p.bgp;
		case 0xFF48: return p.obp0;
		case 0xFF49: return p.obp1;
		case 0xFF4A: return p.wy;
		case 0xFF4B: return p.wx;
	}
	return 0xFF;
}

// The WY comparator is not a mode-2-only event: hardware re-runs it after
// every LCDC and WY write, so enabling the window mid-line on the WY line
// still arms it (SameBoy wy_check_scheduled). Toy Story's pause banner turns
// LCDC.5 on from a LY=WY raster interrupt, long past mode 2.
inline void WyRecheck(Ppu &p)
{
	if (WyFixedPoints(p)) return;
	if ((p.lcdc & 0x80) && (p.lcdc & 0x20) && p.ly == p.wy)
		p.wy_triggered = true;
}

// An LCDC write reaches the mode-3 timing machine ahead of the pixels.
// ---- STAT interrupt events ------------------------------------------------
// Each source fires at one point of the line, and a STAT / LYC write only
// reaches an event when it lands far enough ahead of it; a write can also
// raise the interrupt by itself (Gambatte hwtests m0enable/, m1/, m2enable/,
// lycEnable/, miscmstatirq/). Replaces the interrupt-line view (ACID_STATEV).
static bool StatEvOn(const Ppu &p)
{
	static ACID_CONST int on = AcidKnob("ACID_STATEV", 0);
	static ACID_CONST int on_d = AcidKnob("ACID_STATEV_D", on);
	return (p.cgb ? on : on_d) != 0 && Grid(p);
}

inline int64_t SevNow(const Ppu &p, const Memory &mem)
{
	return p.dot_time * 2 + (mem.double_speed ? mem.ds_tick_rem : 0);
}

// CPU cycles between two half-dot stamps at the current speed.
inline int64_t SevCc(const Ppu &p, int64_t from, int64_t to)
{
	return p.ds ? (to - from) : (to - from) / 2;
}

inline void SevRaise(Ppu &p, Memory &mem)
{
	mem.if_ = static_cast<uint8_t>(mem.if_ | IRQ_LCDSTAT);
	mem.ppu_irq_dot = p.dot_time;
}

// A write older than this has reached every copy.
inline void SevSettle(Ppu &p, int64_t now)
{
	StatEv &e = p.sev;
	if (SevCc(p, e.stat_w, now) > 16) { e.ms_stat_prev = e.ms_stat; e.li_stat_prev = e.li_stat; }
	if (SevCc(p, e.lyc_w, now) > 16)  { e.ms_lyc_prev = e.ms_lyc;   e.li_lyc_prev = e.li_lyc; }
}

// LY as the LYC comparison sees it, and the cycles until it changes.
struct SevCmp { int ly; int t; };
inline SevCmp SevLycCmp(const Ppu &p, int ly, int t)
{
	const int line = 456 << (p.ds ? 1 : 0);
	const int d    = p.ds ? 1 : 0;
	if (ly == 153)
	{
		t -= line - 6 - 6 * d;
		if (t <= 0) { ly = 0; t += line; }
	}
	else
	{
		t -= 2 + 2 * d;
		if (t <= 0) { ++ly; t += line; }
	}
	return { ly, t };
}

static void SevModeEventDone(Ppu &p)
{
	StatEv &e = p.sev;
	e.ms_stat = e.ms_stat_prev = e.stat;
	e.ms_lyc  = e.ms_lyc_prev  = e.lyc;
}

// One dot of the event machine; runs after the dot's display work.
static void StatEvDot(Ppu &p, Memory &mem)
{
	static ACID_CONST SpeedKnob km0 = CgbKnob("ACID_SEV_M0", 1);     // HBlank clock of the mode-0 point
	static ACID_CONST int d0l = AcidKnob("ACID_D0L", 0);
	StatEv &e = p.sev;
	const int cgb = p.cgb ? 1 : 0;
	const int d   = p.ds ? 1 : 0;

	if (e.lc < 0)
	{
		// Power-on / state load: pick the line position up from a scan line.
		if (!(p.mode == PpuMode::OamScan || p.mode == PpuMode::VBlank) || p.lcdon_first) return;
		int v  = p.mode_clock - kSevLc0.at(p);
		int ly = (p.mode == PpuMode::VBlank && p.ly == 0) ? 153 : p.ly;
		if (v < 0) { v += 456; ly = ly == 0 ? 153 : ly - 1; }
		e.lc = static_cast<int16_t>(v);
		e.ly = static_cast<uint8_t>(ly);
		e.stat = p.stat; e.lyc = p.lyc;
		e.ms_stat = e.ms_stat_prev = e.li_stat = e.li_stat_prev = e.stat;
		e.ms_lyc  = e.ms_lyc_prev  = e.li_lyc  = e.li_lyc_prev  = e.lyc;
		e.m0_sched = (e.stat & 0x08) != 0;
		e.m0_passed = false;
	}
	else if ((p.mode == PpuMode::OamScan || p.mode == PpuMode::VBlank) && !p.lcdon_first &&
	    p.mode_clock == kSevLc0.at(p))
	{
		e.lc = 0;
		e.ly = (p.mode == PpuMode::VBlank && p.ly == 0) ? 153 : p.ly;
		if (p.mode == PpuMode::OamScan && p.ly == 0) e.ly = 0;
		e.m0_passed = false;
		e.m0_cnt = -1;
	}
	else
		++e.lc;

	// Mode 0: the pixel counter reaches the end of the line - a window start
	// or an object fetch still to come there does not hold the event back.
	static ACID_CONST SpeedKnob mx = CgbKnob("ACID_SEV_MX", 0);   // pixels out when the count starts (0: off)
	static ACID_CONST SpeedKnob mk = CgbKnob("ACID_SEV_MK", 3);   // dots from there to the point

	// Most dots: no delayed interrupt, the mode-0 point is not due, and
	// the line is not at one of its event points.
	bool quiet = !e.oneshot && e.m0_cnt <= 0;
	if (quiet && !e.m0_passed)
	{
		if (p.mode == PpuMode::Transfer)
			quiet = !(e.m0_cnt < 0 && mx.at(p) > 0 && p.tm.lcd_x >= mx.at(p));
		else if (p.mode == PpuMode::HBlank)
			quiet = p.mode_clock < km0.at(p) + (p.lcdon_line ? d0l : 0);
	}
	if (quiet &&
	    e.lc != 452 + kSevO2.at(p) && e.lc != 454 + kSevO20.at(p) && e.lc != 454 + kSevO1.at(p) &&
	    e.lc != 454 + kSevOl.at(p) && e.lc != 6 + kSevOl0.at(p))
		return;

	const int64_t now = p.dot_time * 2;
	if (e.oneshot && now >= e.oneshot)
	{
		e.oneshot = 0;
		SevRaise(p, mem);
	}

	bool m0_now = false;
	if (e.m0_cnt > 0)
	{
		if (--e.m0_cnt == 0) m0_now = !e.m0_passed;
	}
	else if (e.m0_cnt < 0 && mx.at(p) > 0 && p.mode == PpuMode::Transfer && !e.m0_passed &&
	         p.tm.lcd_x >= mx.at(p))
		e.m0_cnt = static_cast<int8_t>(mk.at(p) + (p.lcdon_line ? d0l : 0));
	if (m0_now || (p.mode == PpuMode::HBlank && !e.m0_passed &&
	    p.mode_clock >= km0.at(p) + (p.lcdon_line ? d0l : 0)))
	{
		e.m0_passed = true;
		if (e.m0_sched)
		{
			SevSettle(p, now);
			const uint8_t st  = SevCc(p, e.stat_w, now) > 2 * cgb ? e.ms_stat : e.ms_stat_prev;
			const uint8_t lyc = SevCc(p, e.lyc_w, now) > 5 * cgb + 1 - d ? e.ms_lyc : e.ms_lyc_prev;
			if (((e.stat | st) & 0x08) && (!(st & 0x40) || e.ly != lyc))
				SevRaise(p, mem);
			SevModeEventDone(p);
			e.m0_sched = (e.stat & 0x08) != 0;
		}
	}

	// Mode 2: four cycles ahead of the line (two ahead of line 0).
	const bool m2_line = e.lc == 452 + kSevO2.at(p) && e.ly < 144 && !(e.stat & 0x08);
	const bool m2_ly0  = e.lc == 454 + kSevO20.at(p) && e.ly == 153;
	if ((e.stat & 0x20) && (m2_line || m2_ly0))
	{
		SevSettle(p, now);
		const int next = m2_ly0 ? 0 : e.ly + 1;
		const uint8_t st  = SevCc(p, e.stat_w, now) > 2 * cgb ? e.ms_stat : e.ms_stat_prev;
		const uint8_t lyc = SevCc(p, e.lyc_w, now) > 5 * cgb + 1 - d ? e.ms_lyc : e.ms_lyc_prev;
		const bool by_m1  = next == 0 && (st & 0x10);
		const bool by_lyc = (st & 0x40) && (next == 0 ? 0 : next - 1) == lyc;
		if (!by_m1 && !by_lyc) SevRaise(p, mem);
		SevModeEventDone(p);
	}

	// Mode 1: two cycles ahead of line 144.
	if (e.ly == 143 && e.lc == 454 + kSevO1.at(p))
	{
		SevSettle(p, now);
		const uint8_t st = SevCc(p, e.stat_w, now) > 2 * cgb ? e.ms_stat : e.ms_stat_prev;
		if ((e.stat & 0x10) && !(st & 0x28)) SevRaise(p, mem);
		e.ms_stat = e.ms_stat_prev = e.stat;
	}

	// LYC: two cycles ahead of its line; LYC 0 early in line 153.
	int cmp = -1;
	if (e.ly < 153 && e.lc == 454 + kSevOl.at(p))      cmp = e.ly + 1;
	else if (e.ly == 153 && e.lc == 6 + kSevOl0.at(p)) cmp = 0;
	if (cmp >= 0)
	{
		SevSettle(p, now);
		const bool by_new = (e.stat & 0x40) && e.lyc == cmp;
		const bool by_old = (e.li_stat_prev & 0x40) && e.li_lyc_prev == cmp;
		if (by_new || by_old)
		{
			const int64_t dl = SevCc(p, e.lyc_w, now);
			const int64_t ds_ = SevCc(p, e.stat_w, now);
			uint8_t lyc, st;
			if (p.cgb)
			{
				lyc = (dl > 6 + 4 * d || (!by_new && dl > 2)) ? e.li_lyc : e.li_lyc_prev;
				st  = ds_ > 2 ? e.li_stat : e.li_stat_prev;
			}
			else
			{
				lyc = (dl > 4 || !by_new) ? e.li_lyc : e.li_lyc_prev;
				st  = e.li_stat;
			}
			if ((st | e.stat) & 0x40)
			{
				const bool blocked = (lyc >= 1 && lyc <= 144) ? (st & 0x20) != 0 : (st & 0x10) != 0;
				if (lyc == cmp && !blocked) SevRaise(p, mem);
			}
			e.li_stat = e.li_stat_prev = e.stat;
			e.li_lyc  = e.li_lyc_prev  = e.lyc;
		}
	}
}

// LCD switched on: the events start over from the registers.
static void StatEvLcdOn(Ppu &p, Memory &mem)
{
	static ACID_CONST SpeedKnob lcon = CgbKnob("ACID_SEV_LCON", 0);
	StatEv &e = p.sev;
	e.stat = p.stat; e.lyc = p.lyc;
	e.li_stat = e.li_stat_prev = e.stat;
	e.li_lyc  = e.li_lyc_prev  = e.lyc;
	e.ms_lyc  = e.ms_lyc_prev  = e.lyc;
	e.ms_stat_prev = e.ms_stat;
	e.lc = static_cast<int16_t>(lcon.at(p));
	e.ly = 0;
	e.m0_passed = false;
	e.m0_sched  = (e.stat & 0x08) != 0;
	e.oneshot   = 0;
	// LYC 0 matches at once, unless the flag was already frozen high.
	if ((e.stat & 0x40) && e.lyc == 0 && !(p.stat & 0x04)) SevRaise(p, mem);
}

// A STAT or LYC write, seen at the start of its CPU cycle.
void PpuScxTmWrite(Ppu &p, Memory &mem, uint8_t value)
{
	p.quiet = 0;
	if (value != p.scx || value != p.scx_tm || p.scx_tm_cnt) PpuBreakLine(p, mem);
	// ACID_SCXPRE: the timing logic's scroll-discard compare on the dot just
	// before the write cycle already sees the new value (Gambatte hwtests
	// scx_m3_extend_ds_*).
	static ACID_CONST SpeedKnob pre = CgbKnob("ACID_SCXPRE", 0);
	if (pre.at(p) > 0 && p.disc_dot == p.dot_time && p.mode == PpuMode::Transfer)
	{
		const uint8_t q = p.disc_pos;
		const bool hit = (q & 7) == (value & 7) || (p.disc_fresh && (q & 7) == 6 && (value & 7) == 7);
		if (hit != p.disc_hit)
		{
			p.tm.pos = hit ? 0xF9 : (q == 0xF7 ? 0xF0 : static_cast<uint8_t>(q + 1));
			p.disc_hit = hit;
		}
	}
	const int n = ScxTmDelay(p);
	if (n <= 0) return;
	p.scx_tm_pend = value;
	p.scx_tm_cnt  = static_cast<uint8_t>(n);
}

void PpuStatEvWrite(Ppu &p, Memory &mem, uint16_t addr, uint8_t value)
{
	p.quiet = 0;
	if (!StatEvOn(p)) return;
	StatEv &e = p.sev;
	const int cgb = p.cgb ? 1 : 0;
	const int d   = mem.double_speed ? 1 : 0;
	p.ds = mem.double_speed;
	const int64_t now = SevNow(p, mem);

	if (!(p.lcdc & 0x80))
	{
		// LCD off: the comparison flag is frozen; switching its interrupt
		// on with the flag set raises it.
		if (addr == 0xFF41)
		{
			if ((p.stat & 0x04) && !(e.stat & 0x40) && (p.cgb ? (value & 0x40) != 0 : true))
				SevRaise(p, mem);
			e.stat = value;
		}
		else
			e.lyc = value;
		e.li_stat = e.li_stat_prev = e.ms_stat = e.ms_stat_prev = e.stat;
		e.li_lyc  = e.li_lyc_prev  = e.ms_lyc  = e.ms_lyc_prev  = e.lyc;
		return;
	}

	SevSettle(p, now);
	const int line = 456 << d;
	const int ly   = e.ly;
	const int t    = ((456 - e.lc) << d) - (mem.double_speed ? mem.ds_tick_rem : 0);
	const SevCmp c = SevLycCmp(p, ly, t);

	if (addr == 0xFF41)
	{
		const uint8_t old = e.stat;
		e.stat    = value;
		e.ms_stat = e.li_stat = value;
		e.stat_w  = now;
		if (value & 0x08) e.m0_sched = true;
		const bool m0_ahead = e.m0_sched && !e.m0_passed && ly < 144;
		bool fire = false;
		if (p.cgb)
		{
			if (value & ~old & 0x78)
			{
				const bool lycp = c.ly == e.lyc && c.t > 2;
				if (!(lycp && (old & 0x40)))
				{
					// mode 0 / LYC / mode 1
					if (ly < 143 || (ly == 143 && t > 2 * (1 + d)))
					{
						if (m0_ahead || t <= (ly < 143 ? 4 + 4 * d : 4 + 2 * d))
							fire = lycp && (value & 0x40);
						else if (!(old & 0x08))
							fire = (value & 0x08) || (lycp && (value & 0x40));
					}
					else if (!((old & 0x10) && (ly < 153 || t > 3 + 3 * d)))
						fire = ((value & 0x10) && (ly < 153 || t > 4 + 2 * d)) ||
						       (lycp && (value & 0x40));
					// mode 2
					if (!fire && !(old & 0x20) && (value & 0x28) == 0x20)
					{
						if (ly < 143)       fire = t <= 4 * (1 + d) && t > 2;
						else if (ly == 143) fire = t <= 4 * (1 + d) && t > 4 + 2 * d;
						else if (ly == 153) fire = t <= 2 * (1 + d) && t > 2;
					}
				}
			}
		}
		else
		{
			// DMG: every enable reads as set for an instant.
			const bool lycm = c.ly == e.lyc;
			if (ly < 144)
				fire = !e.m0_passed ? (lycm && !(old & 0x40))
				                    : (!(old & 0x08) && !(lycm && (old & 0x40)));
			else
				fire = !(old & 0x10) && !(lycm && (old & 0x40));
		}
		if (fire) SevRaise(p, mem);
		(void)line;
		return;
	}

	// LYC
	const uint8_t old = e.lyc;
	if (value == old) return;
	e.lyc    = value;
	e.ms_lyc = e.li_lyc = value;
	e.lyc_w  = now;
	if (!(e.stat & 0x40) || value >= 154) return;
	bool blocked;
	if (ly < 144)
		blocked = (e.stat & 0x08) && e.m0_passed && value == ly;
	else
		blocked = (e.stat & 0x10) && !(ly == 153 && t <= 2 + 2 * d + 2 * cgb);
	if (blocked) return;
	SevCmp k = c;
	if (k.t <= 4 + 4 * d + 2 * cgb)
	{
		if (old == k.ly && k.t > 2 * cgb) return;   // LY and LYC step together: no edge
		k.ly = k.ly == 153 ? 0 : k.ly + 1;
	}
	if (value != k.ly) return;
	if (p.cgb && !mem.double_speed) e.oneshot = now + 10;   // five cycles on
	else                            SevRaise(p, mem);
}

// DMG: LCDC.1 dropping with an object fetch in flight. The early glob-top
// units abort the fetch wherever it is (mealybug m3_lcdc_obj_en_change);
// later ones do too, but the dots our pipeline started ahead of theirs
// come back (Gambatte hwtests sprites/sprite_late_*).
static void DmgObjDisable(Ppu &p, PixelMachine &m, Memory &mem)
{
	static ACID_CONST int rule = AcidKnob("ACID_OBJAB", 0);
	static ACID_CONST int lead = AcidKnob("ACID_OBJAL", 2);
	static ACID_CONST int tail = AcidKnob("ACID_OBJAE", 0);
	if (!m.during_obj)
	{
		// Our fetch is over but theirs still has dots to run: those come back.
		const int64_t since = p.dot_time - p.obj_done_dot[m.emits ? 1 : 0];
		if (rule && !BlobPalUnit(mem) && since >= 0 && since < tail)
			for (int i = 0; i < tail - since; ++i)
			{
				RenderDot(p, m, mem);
				FetcherDot(p, m);
			}
		return;
	}
	if (!rule || BlobPalUnit(mem))
	{
		m.obj_fetch_state = 0;
		m.during_obj = false;
		return;
	}
	// Wherever the fetch is, the pixels move on from here.
	const int k = p.obj_wait[m.emits ? 1 : 0];
	m.obj_fetch_state = 0;
	m.during_obj = false;
	for (int i = 0; i < lead && i < k; ++i)
	{
		RenderDot(p, m, mem);
		FetcherDot(p, m);
	}
}

void PpuLcdcEarly(Ppu &p, Memory &mem, uint8_t value)
{
	PpuTouch(p, mem);
	if (!p.cgb && (p.lcdc & 0x02) && !(value & 0x02))
		DmgObjDisable(p, p.tm, mem);
	if (!p.cgb && (p.lcdc & 0x20) && !(value & 0x20) && PpuRendering(p) && p.tm.win_fresh)
		p.tm.win_insert_disable = true;
	// ACID_WEUP: CGB - setting LCDC.5 reaches the timing machine that many
	// dots after clearing it would (Gambatte hwtests window/late_reenable_*).
	static ACID_CONST SpeedKnob weup = CgbKnob("ACID_WEUP", 0);
	if (p.cgb && weup.at(p) > 0 && !(p.lcdc & 0x20) && (value & 0x20))
		p.we_up_cnt = static_cast<uint8_t>(weup.at(p));
	else if (!(value & 0x20))
		p.we_up_cnt = 0;
	p.lcdc_early    = value;
	p.lcdc_early_on = true;
}

void PpuWriteReg(Ppu &p, Memory &mem, uint16_t addr, uint8_t value)
{
	// STAT and LYC are not in the picture.
	p.quiet = 0;
	if (addr >= 0xFF47 && addr <= 0xFF49) PpuPaletteTouch(p, mem);
	else if (addr != 0xFF41 && addr != 0xFF44 && addr != 0xFF45 &&
	         !(addr == 0xFF42 && value == p.scy) &&
	         !(addr == 0xFF43 && value == p.scx && value == p.scx_tm))
		PpuBreakLine(p, mem);
	switch (addr)
	{
		case 0xFF40:
		{
			if (p.tsg_arm) { p.tsg_count = p.tsg_arm; p.tsg_arm = 0; }
			// ACID_WCE_D: DMG - switching LCDC.5 on after a line ended on a WX=166
			// match starts that window at once: it counts a line now, and again
			// at the next line start (Gambatte hwtests window/on_screen/wxA6_*).
			static ACID_CONST int wce_d = AcidKnob("ACID_WCE_D", 0);
			if (wce_d && !p.cgb && ((p.lcdc ^ value) & 0x20))
				for (int mi = 0; mi < 2; ++mi)
				{
					PixelMachine &pm = mi ? p.om : p.tm;
					if (!pm.done || !pm.win_carry) continue;
					if (!(value & 0x20)) p.wc_started[mi] = false;
					else if (!p.wc_started[mi]) { ++pm.window_line; p.wc_started[mi] = true; }
				}
			p.td_on = false; p.td_cnt = 0;
			if ((p.lcdc ^ value) & 0x04) p.obj_size_dot = p.dot_time;
			// The timing machine already acted on this write if it saw it early.
			const bool tm_done = p.lcdc_early_on;
			p.lcdc_early_on = false;
			const bool was_on = (p.lcdc & 0x80) != 0;
			// DMG: dropping OBJ enable mid-object-fetch aborts the fetch
			// (SameBoy object_fetch_aborted; m3_lcdc_obj_en_change).
			if (!p.cgb && (p.lcdc & 0x02) && !(value & 0x02))
			{
				for (PixelMachine *pm : { &p.tm, &p.om })
					if (!(tm_done && pm == &p.tm))
						DmgObjDisable(p, *pm, mem);
			}
			// Window bit dropped while the window row is still fetching:
			// the insertion glitch stays off for the rest of the line.
			if (!p.cgb && (p.lcdc & 0x20) && !(value & 0x20) &&
			    PpuRendering(p))
				for (PixelMachine *pm : { &p.tm, &p.om })
					if (pm->win_fresh && !(tm_done && pm == &p.tm)) pm->win_insert_disable = true;
			p.lcdc = value;
			const bool is_on  = (p.lcdc & 0x80) != 0;
			if (was_on && !is_on && p.cgb && p.mode != PpuMode::HBlank)
				MemHdmaLcdOff(mem);
			// The panel blanks; the frame being drawn is never shown.
			if (was_on && !is_on && p.lcd_panel)
			{
				const int since_vblank = (p.mode == PpuMode::VBlank && p.ly >= VISIBLE_LINES)
					? (p.ly - VISIBLE_LINES) * LINE_DOTS + p.mode_clock : -1;
				if (p.cgb && since_vblank >= 0 && since_vblank < 1820)
					p.blank_defer = static_cast<int16_t>(1820 - since_vblank);
				else
					BlankPanel(p);
			}
			// A palette glitch in flight resolves to the written value: with the
			// dots stopped it would leave old|new behind (Batseelor's BGP $E4|$3F).
			if (was_on && !is_on && p.pal_glitch)
			{
				uint8_t *r = p.pal_glitch_reg == 0 ? &p.bgp : p.pal_glitch_reg == 1 ? &p.obp0 : &p.obp1;
				*r = p.pal_glitch_next;
				p.pal_glitch = 0;
			}
			// LCD turn-on resets to line 0 / mode 2.
			if (!was_on && is_on)
			{
				p.ly          = 0;
				p.mode        = PpuMode::OamScan;
				p.mode_clock  = PpuCgbLead(p, mem.double_speed);
				p.tm.window_line = -1;
				p.om.window_line = -1;
				p.lcdon_first = true;
				p.present_hold = p.lcd_panel;
				p.blank_defer = 0;   // back on in time: the old picture stays
				// Line 0's window match is taken at the enable itself.
				if (StatEvOn(p)) StatEvLcdOn(p, mem);
				static ACID_CONST int wyon = AcidKnob("ACID_WYON", 0);
				if (wyon && WyFixedPoints(p))
					p.wy_triggered = (value & 0x20) && p.wy == 0;
			}
			if (is_on) RecomputeStatLine(p, mem);
			WyRecheck(p);
			break;
		}
		case 0xFF41:
		{
			// DMG STAT write quirk (Pan Docs §STAT.spurious-stat-interrupts):
			// On DMG, writing to STAT momentarily glitches the enable bits
			// to all-1 for one cycle. If a source condition (mode 0/1/2 or
			// LYC=LY) is currently active during that glitch AND the STAT
			// line was previously low, a spurious LCDSTAT IRQ is raised.
			//
			// Zerd no Densetsu's bank-1 init relies on this. At $62DB
			// (SET 6 / LDH ($41),A) the PPU is mid-VBlank (mode 1 active).
			// The quirk fires IF.STAT immediately — with IME=0 from the
			// surrounding DI region it sits pending; after the $62E7 EI
			// and the CALL into $021E, the IRQ dispatches with bank=1
			// still mapped, so the trampoline at $C2CC reads the real
			// handler in bank 1. Without the quirk, IF.STAT only sets on
			// the next LYC=0 edge ~3000 cycles later — by then the wait
			// loop has entered the bank-7 sound CALL ($4023) inside its
			// DI region, the trampoline reads bank 7 garbage ($7B), and
			// the CPU falls into RST 38 forever.
			//
			// Edge gate: only fire the quirk when the write ACTUALLY
			// newly-enables at least one source bit (3..6 going 0→1).
			// Idempotent rewrites (e.g. STAT=$40 → STAT=$40) don't
			// produce a hardware-visible edge — without this gate
			// Initial D Gaiden's racing-scene STAT handler over-fires
			// itself catastrophically: the handler does EI early then
			// writes STAT idempotently as part of its work, each write
			// quirk-firing a new STAT IRQ that nests on top of the
			// running handler, stack-bombing WRAM down hundreds of bytes
			// per frame and walking the per-scanline SCY/SCX/BGP table
			// way past one entry per line. The road perspective falls
			// apart into stripes.
			// DMG/SGB-only: CGB fixed the STAT-write spurious-IRQ bug. Gating on
			// !p.cgb stops NASCAR 2000's per-line STAT=$08 rewrite from double-
			// firing the handler (which scrambled the digitized title).
			const uint8_t old_enables = static_cast<uint8_t>(p.stat & 0x78);
			const uint8_t new_enables = static_cast<uint8_t>(value & 0x78);
			const bool    newly_set   = (~old_enables & new_enables) != 0;
			if (StatEvOn(p))
			{
				// The event model judged this write at its cycle start.
			}
			else if (!p.cgb && Grid(p) && IrqViewOn())
			{
				// DMG: a STAT write acts for a moment as if every source
				// were enabled (the mode-2 pulse aside): an interrupt
				// unless the line was already high.
				static ACID_CONST int sg = AcidKnob("ACID_IVSG_D", 1);
				if (sg && (p.lcdc & 0x80) && !p.irqv_line && StatViewLine(p, 0x58))
				{
					mem.if_ = static_cast<uint8_t>(mem.if_ | IRQ_LCDSTAT);
					mem.ppu_irq_dot = p.dot_time;
					p.irqv_line = true;
				}
			}
			else if (!p.cgb && newly_set && !p.stat_line_high && (p.lcdc & 0x80))
			{
				const bool any_source_active =
					p.mode == PpuMode::HBlank ||
					p.mode == PpuMode::VBlank ||
					OamIrqActive(p) ||
					p.ly == p.lyc;
				if (any_source_active)
					mem.if_ = static_cast<uint8_t>(mem.if_ | IRQ_LCDSTAT);
			}
			p.stat_prev   = p.stat;
			p.stat_wr_dot = p.dot_time;
			p.stat = static_cast<uint8_t>((p.stat & 0x07) | (value & 0x78));
			if (!(p.lcdc & 0x80)) p.stat_prev = p.stat;   // no dots pass while off
			RecomputeStatLine(p, mem);
			break;
		}
		case 0xFF42: p.scy = value; break;
		case 0xFF43:
		{
			// The enable line's pipeline starts a few dots early here, so a
			// fine-scroll write landing just after still lengthens the line
			// (Gambatte hwtests enable_display/ly0_late_scx7_m3stat_*).
			static ACID_CONST SpeedKnob l0sx = CgbKnob("ACID_L0SX", 0);
			static ACID_CONST SpeedKnob l0sk = CgbKnob("ACID_L0SK", 1);   // the old fine scroll keeps the window open that much longer
			if (l0sx.at(p) > 0 && p.lcdon_line && p.mode == PpuMode::Transfer &&
			    p.mode_clock <= l0sx.at(p) + l0sk.at(p) * (p.scx & 7) && (value & 7) > (p.scx & 7))
			{
				const uint8_t more = static_cast<uint8_t>((value & 7) - (p.scx & 7));
				p.tm.machine_stall = static_cast<uint8_t>(p.tm.machine_stall + more);
				p.om.machine_stall = static_cast<uint8_t>(p.om.machine_stall + more);
			}
			p.scx = value; p.scx_early_on = false;
			if (!p.scx_tm_cnt) p.scx_tm = value;
			break;
		}
		case 0xFF44: break;   // LY is read-only on hardware
		case 0xFF45:
			p.lyc_prev   = p.lyc;
			p.lyc_wr_dot = p.dot_time;
			p.lyc = value;
			if (!(p.lcdc & 0x80)) p.lyc_prev = p.lyc;
			RecomputeStatLine(p, mem);
			break;
		case 0xFF47:
		{
			// DMG palette-write glitch: the dot the store lands on renders
			// with (old | new); the clean value takes hold next dot.
			if (!p.cgb && (p.lcdc & 0x80) && PpuRendering(p) && BlobPalUnit(mem))
			{
				{ static ACID_CONST int pgl = AcidKnob("ACID_PGL", 2);
				  p.pal_glitch = static_cast<uint8_t>(pgl); }
				p.pal_glitch_reg= 0;
				p.pal_glitch_next = value;
				p.bgp = static_cast<uint8_t>(p.bgp | value);
			}
			else
				p.bgp = value;
			if (PpuRendering(p))
				p.latched_bgp = value;
			// DMG raster write-time reconstruction. In the per-dot interleave
			// the CPU trails the PPU by up to kMaxOpcodeTCycles, so by the
			// time this store reaches us the PPU has already emitted the
			// pixels the write was aimed at, using the stale palette.
			// Prehistorik Man's title streams BGP from a WRAM LD (HL),D/E
			// chain timed so its first write lands in the 2-dot window
			// before pixel 0 — landing a lag-window late instead exposed the
			// previous line's blackout palette as a black block on the left
			// edge. The raw 2-bit indices for the line are still in
			// scanline_bg_raw, so re-map the lag window's pixels with the
			// new palette. OBJ pixels keep their OBP colors. cpu->t_cycles
			// still holds the instruction-start time when the store lands
			// (cycles are added after Dispatch); +4 puts the effective dot
			// on the store's actual memory microcycle.
			if (!p.cgb && mem.cpu && !p.present_hold &&
			    p.ly < GB_SCREEN_HEIGHT && (p.lcdc & 0x80))
			{
				int64_t lag = p.t_cycles - (mem.cpu->t_cycles + 4);
				if (lag > 0 && lag <= 2 * kMaxOpcodeTCycles)
				{
					int x_end = -1;   // one past the last stale pixel
					if (p.mode == PpuMode::Transfer)
						x_end = static_cast<int>(p.draw_x);
					else if (p.mode == PpuMode::HBlank && lag > p.mode_clock)
					{
						// Store's dot falls back inside mode 3 — the line's
						// tail pixels were emitted with the stale palette.
						x_end = GB_SCREEN_WIDTH;
						lag  -= p.mode_clock;
					}
					if (x_end > 0)
					{
						int x0 = x_end - static_cast<int>(lag);
						if (x0 < 0) x0 = 0;
						uint8_t *const line = &p.framebuffer[p.ly * GB_SCREEN_WIDTH];
						const uint8_t *const lay = &p.layer[p.ly * GB_SCREEN_WIDTH];
						for (int x = x0; x < x_end; ++x)
						{
							if ((lay[x] & GB_PIXEL_LAYER) == GB_PIXEL_OBJ)
								continue;
							const bool hidden = ((lay[x] & GB_PIXEL_LAYER) == GB_PIXEL_WINDOW)
							                        ? !p.show_window : !p.show_bg;
							line[x] = ApplyPalette(value,
							                       hidden ? 0 : p.scanline_bg_raw[x]);
						}
						// The HBlank back-spill lands AFTER FinalizeScanline
						// already pushed this line into the SGB ICD2 capture
						// ring — the SGB BIOS displays the ring, not the
						// framebuffer, so without a re-push the correction is
						// invisible in BIOS mode (black band on the RIGHT
						// edge, mirror of the left-edge bug). Re-capture the
						// corrected line: sgb_row/bank haven't advanced yet
						// (that happens at HBlank end), so this overwrites
						// the same ring slot, and the BIOS can't have drained
						// this band yet — trailing raster writes arrive
						// within ~35 dots of HBlank entry. Idempotent memcpy;
						// no-op in BIOS-less mode and in the harness.
						if (x_end == GB_SCREEN_WIDTH && p.icd_feed)
							S9xSGBCaptureScanline(line);
					}
				}
			}
			break;
		}
		case 0xFF48:
			if (!p.cgb && (p.lcdc & 0x80) && PpuRendering(p) && BlobPalUnit(mem))
			{
				{ static ACID_CONST int pgl = AcidKnob("ACID_PGL", 2);
				  p.pal_glitch = static_cast<uint8_t>(pgl); }
				p.pal_glitch_reg= 1;
				p.pal_glitch_next = value;
				p.obp0 = static_cast<uint8_t>(p.obp0 | value);
			}
			else
				p.obp0 = value;
			break;
		case 0xFF49:
			if (!p.cgb && (p.lcdc & 0x80) && PpuRendering(p) && BlobPalUnit(mem))
			{
				{ static ACID_CONST int pgl = AcidKnob("ACID_PGL", 2);
				  p.pal_glitch = static_cast<uint8_t>(pgl); }
				p.pal_glitch_reg= 2;
				p.pal_glitch_next = value;
				p.obp1 = static_cast<uint8_t>(p.obp1 | value);
			}
			else
				p.obp1 = value;
			break;
		case 0xFF4A: p.wy = value; WyRecheck(p); break;
		case 0xFF4B:
			p.wx = value; p.wx_write_cooldown = 1; p.wx_early_on = false; break;
	}
}

} // namespace SGB
