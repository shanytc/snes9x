/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#ifndef _SGB_GB_PPU_H_
#define _SGB_GB_PPU_H_

#include <cstdint>

namespace SGB {

struct Memory;

// GB screen is 160x144. Pixel values are 0-3 (2-bit shade index).
// SGB attribute layer adds a 4-bit palette index per 8x8 tile cell later.
constexpr int GB_SCREEN_WIDTH  = 160;
constexpr int GB_SCREEN_HEIGHT = 144;

constexpr int32_t GB_MODE3_SETUP_DOTS = 12;

// Objects the hardware OAM scan can hold for one scanline. Everything past
// this is dropped, which is what makes sprite-heavy lines flicker on a real
// Game Boy. Ppu::no_sprite_limit overrides it for rendering only.
constexpr int GB_OAM_SCAN_LIMIT = 10;

enum class PpuMode : uint8_t
{
	HBlank     = 0,  // 204-cycle mode 0
	VBlank     = 1,  // 4560 cycles covering lines 144-153
	OamScan    = 2,  // 80 cycles (mode 2)
	Transfer   = 3   // 172-289 cycles (mode 3)
};

// One instance of the mode-3 dot machine. The PPU runs two of these: a
// timing skeleton that decides when mode 3 ends — and therefore STAT, LY,
// the interrupts and the CPU's memory locks — and an output machine that
// starts a machine cycle later so its register and VRAM reads land on the
// hardware dots. A mid-line register write can make the two diverge (a
// window that activates in one and not the other), which is exactly what
// the LCDC/WX pulse tests measure. Coffee GB splits the same way.
struct PixelMachine
{
	uint8_t  bgf_color[8] = {0};   // BG FIFO — 2-bit colors
	uint8_t  bgf_attr[8]  = {0};   // CGB map attribute byte
	uint8_t  bgf_layer[8] = {0};   // bit 0: window; bit 1: odd checker square (map col ^ row)
	uint8_t  bgf_head  = 0;
	uint8_t  bgf_count = 0;
	bool     bgf_insert = false;   // one blank pixel pops first (WX re-match glitch)

	uint8_t  objf_color[8] = {0};  // OBJ FIFO, aligned to the next 8 pops
	uint8_t  objf_flags[8] = {0};  // raw OAM flags of the owning sprite
	uint8_t  objf_owner[8] = {0};  // OAM index of the owning sprite (CGB priority)
	uint8_t  objf_valid[8] = {0};  // slot holds a fetched (maybe 0) pixel
	uint8_t  objf_head = 0;        // ring cursor (a rewind steps it back)
	uint8_t  objf_size = 0;
	uint8_t  objf_uflow = 0;       // pops taken while empty (rewind cancels these first)

	uint8_t  fetch_stage   = 0;    // 0 tile#, 1 data lo, 2 data hi, 3 push
	uint8_t  fetch_dot     = 0;    // first/second dot of the stage
	uint8_t  fetch_tile    = 0;
	uint8_t  fetch_attr    = 0;
	uint8_t  fetch_lo      = 0;
	uint8_t  fetch_hi      = 0;
	uint8_t  fetch_tile_x  = 0;    // fetcher's tile-column counter
	bool     fetch_is_window = false;
	uint8_t  fetch_pause   = 0;    // idle fetcher dots (re-activation starts late)
	uint16_t fetch_map_addr  = 0;  // latched on the fetch stage's first dot
	uint16_t fetch_data_addr = 0;
	uint8_t  fetch_y_latch = 0;    // CGB caches the fetcher Y at the tile stage

	// pos is the PPU's own X counter (starts at -16, unsigned wrap); lcd_x is
	// the panel's — a WX desync makes them diverge (strikethrough fill).
	uint8_t  pos = 0xF0;
	int16_t  lcd_x = 0;
	uint8_t  entry_wait = 0;       // dots between STAT mode 3 and this machine's first dot
	uint8_t  entry_delay = 0;      // this machine's fixed offset behind the skeleton
	bool     emits = false;        // writes pixels (output machine only)
	bool     iter_resume = false;  // WX=0+SCX&7 activation slept one dot mid-iteration
	bool     obj_overlay = false;  // fetched object row merges at next dot start
	bool     during_obj = false;   // object fetch in flight (CGB column, abort window)
	bool     win_carry = false;    // WX=166 at line end pre-arms next line's window
	bool     done = false;         // this machine finished the line

	uint8_t  obj_tile_bus = 0;     // OAM tile byte latched mid-fetch
	uint8_t  obj_flags_bus = 0;    // OAM flags byte latched mid-fetch
	uint8_t  obj_lo = 0, obj_hi = 0;
	uint8_t  obj_fetch_state = 0;  // 0 idle, 200 waiting on fetcher, 5..1 fetch dots
	uint8_t  obj_fetch_slot  = 0;  // sprites[] index being fetched
	uint64_t sprite_used_mask = 0; // sprites already fetched this line

	int32_t  window_line = -1;     // internal window line counter (per machine)
	bool     win_fresh = false;    // window activated, no pixel popped yet
	bool     win_insert_disable = false;  // LCDC.5 dropped mid-fetch: no insertion glitch
	bool     win_en_prev = true;   // window-enable view on the previous dot
	int16_t  win_catchup_pos = -1; // WX match masked by an LCDC.5-off pulse
	bool     win_activated_line = false;  // a re-activation starts its fetch a dot late
	uint8_t  win_pend = 0;         // activation held pending for one dot
	uint8_t  win_pend_wx = 0;
	uint8_t  win_pend_pos = 0;
	uint8_t  machine_stall = 0;    // full-dot stalls (WX=0 fine-scroll activation)
	bool     fetch_tileset = false; // LCDC.4 latched by this fetch's T1
	uint8_t  disc_step = 0;         // scroll-discard compares done this line
};

// CGB: what a pixel machine returns to when LCDC.5 drops during the
// window's start-up fetch (the pixels then keep coming from the old tile).
struct WinSnap
{
	uint8_t  bgf_color[8] = {0}, bgf_attr[8] = {0}, bgf_layer[8] = {0};
	uint8_t  bgf_head = 0, bgf_count = 0;
	uint8_t  fetch_stage = 0, fetch_dot = 0, fetch_tile = 0, fetch_attr = 0;
	uint8_t  fetch_lo = 0, fetch_hi = 0, fetch_tile_x = 0;
	uint16_t fetch_map_addr = 0, fetch_data_addr = 0;
	uint8_t  fetch_y_latch = 0, fetch_pause = 0;
	bool     fetch_tileset = false;
	uint8_t  left = 0;      // start-up dots still to run (0 = nothing pending)
	uint8_t  elapsed = 0;   // dots the start-up has already stalled the pixels
};

// STAT interrupt events: each source fires at one point of the line and sees
// its own copy of STAT / LYC, which a late write does not reach in time.
struct StatEv
{
	int16_t  lc = -1;            // line cycle, 0 where LY changes (-1: not picked up yet)
	uint8_t  ly = 0;
	uint8_t  stat = 0, lyc = 0;  // the registers as written (ahead of the display's own latency)
	bool     m0_sched = false;   // a mode-0 event is due
	bool     m0_passed = false;  // this line's mode-0 point is behind us
	uint8_t  ms_stat = 0, ms_stat_prev = 0;   // mode events' copy of STAT
	uint8_t  ms_lyc = 0,  ms_lyc_prev = 0;    // ... and of LYC
	uint8_t  li_stat = 0, li_stat_prev = 0;   // LYC event's copies
	uint8_t  li_lyc = 0,  li_lyc_prev = 0;
	int64_t  stat_w = -100000, lyc_w = -100000;   // half-dot stamps of the last writes
	int64_t  oneshot = 0;        // half-dot stamp a delayed interrupt fires at (0 = none)
	int8_t   m0_cnt = -1;        // dots until the mode-0 point, counted from the pixel counter (-1 idle)
};

// Everything the length of a mode-3 line depends on when no write lands in
// it, and what the dot machines measured for that line.
struct LineKey
{
	uint8_t x[GB_OAM_SCAN_LIMIT];   // raw object X, ascending; 0xFF = none
	uint8_t scx = 0;                // fine scroll
	uint8_t wx = 0;                 // 0xFF: no window on this line
	uint8_t flags = 0;              // bit 7 set on every real key
	uint8_t pad[3] = {0, 0, 0};
};
struct LineTiming
{
	int16_t d159 = 0;               // dot the timing machine has 159 pixels out
	int16_t d_tm = 0;               // dot the timing machine ends (mode 0)
	int16_t d_om = 0;               // dot the output machine ends
	int16_t win_x = 0;              // window_start_x left behind
	int16_t d_px  = 0;              // dot the first pixel is out
	int16_t d_mem = 0;              // dot of the last VRAM read that shows
	bool    tm_win = false, om_win = false;   // the window started
	uint8_t hi_col = 0;             // last tile column fetched, from the scroll / window origin
	bool    hi_win = false;
};
struct LineMemo { LineKey key; LineTiming t; };
constexpr int GB_LINE_MEMO = 1024;

struct Ppu
{
	uint8_t  vram[0x4000];
	uint8_t  oam[0xA0];

	uint8_t  lcdc = 0;    // 0xFF40
	uint8_t  stat = 0;    // 0xFF41
	uint8_t  scy  = 0, scx = 0;
	uint8_t  ly   = 0;
	uint8_t  lyc  = 0;
	uint8_t  bgp  = 0, obp0 = 0, obp1 = 0;
	uint8_t  wy   = 0, wx  = 0;

	bool     cgb = false;
	bool     show_bg = true, show_window = true, show_obj = true;
	// Host hack (Emulator Hacks dialog): keep every OAM-scan hit instead of
	// the hardware 10. Off by default; mode-3 timing still bills only 10.
	bool     no_sprite_limit = false;

	uint8_t  vbk  = 0;            // 0xFF4F
	uint8_t  bcps = 0, ocps = 0;  // 0xFF68 / 0xFF6A
	uint8_t  bg_pal[64]  = {0};
	uint8_t  obj_pal[64] = {0};

	PpuMode  mode = PpuMode::OamScan;
	int32_t  mode_clock = 0;

	// Per-pixel rendering state (mode-3 active draw).
	// draw_x advances 0..160 across mode 3, one pixel per GB t-cycle dot.
	// Each pixel re-samples SCX/SCY/BGP/OBP0/OBP1/LCDC/WX/WY so games that
	// change those registers mid-scanline (Animaniacs cloud strip, Balloon
	// Kid title parallax, others) render with the right per-pixel state
	// instead of a single sample latched at mode-3 entry.
	int16_t  draw_x = 0;

	// Sprite list for the current LY, latched at mode 2 → mode 3 transition.
	// Up to 10 sprites overlap a scanline; we pre-sort by render priority
	// (lowest X first, ties by OAM index) so per-pixel coverage checks can
	// be a linear scan against sprite_x[i] / sprite_x_end[i].
	// Sized for all 40 objects because no_sprite_limit lifts the cap; the
	// savestate block still stores only the first GB_OAM_SCAN_LIMIT entries
	// so state files stay byte-compatible either way.
	struct SpriteHit {
		int16_t  x;        // OAM X-8 (screen-space leftmost pixel)
		uint8_t  oam_idx;  // 0..39
		uint8_t  y;        // raw OAM Y latched at scan (row source for the fetch)
	};
	SpriteHit sprites[40];
	uint8_t   sprite_count    = 0;
	bool      window_active   = false;   // window engaged on this LY
	int16_t   window_start_x  = 0;       // x at which window engaged
	// Window WY-trigger latch: set when LY == WY while the window is enabled,
	// held until frame start. The window engages only once this is set (not a
	// running LY>=WY test), so a window enabled AFTER WY has passed never arms.
	bool      wy_triggered    = false;

	// Set at mode 2 → 3 transition. Real DMG extends mode 3 by ~6 dots
	// per OAM-scan-hit sprite and delays pixel emission by the same.
	int16_t   mode3_sprite_stall = 0;
	int16_t   mode3_hold = -1;    // STAT keeps reading mode 3 for 4 dots past the last pixel

	// WX snapshot taken at mode 2 → 3. The renderer uses this instead
	// of live p.wx so STAT-handler-driven mid-mode-3 WX writes don't tear
	// the current line (they apply to the next line instead). $FF4B reads
	// still return the live p.wx.
	uint8_t   latched_wx = 0;

	// SCY as sampled by the BG fetcher. Real hardware reads SCY at each
	// tile fetch (8-pixel granularity), so a mid-scanline SCY write takes
	// effect at the next tile, never mid-tile. Latched at mode 2 → 3 and
	// re-latched at every BG tile boundary during pixel emission
	// (Demotronic's per-column SCY waves). Transient — recomputed every
	// line, not serialized.
	uint8_t   fetch_scy = 0;

	// BGP snapshot taken at mode 2 → 3 — same rationale as latched_wx.
	// Initial D Gaiden's per-scanline raster effect handler can extend
	// into the next line's mode 2 / early mode 3 (handler is ~55 m-cycles,
	// HBlank with sprite/SCX-fine stalls can be as short as ~30 m-cycles).
	// Those late BGP writes were splitting the next scanline under our
	// per-pixel BGP sampling: pixels emitted before the write used the
	// previous line's BGP, pixels after used the new one. Latching at
	// the mode 2 → 3 boundary gives each line a single BGP for its
	// entire mode 3, matching how real DMG sources palette for the
	// majority of games. $FF47 reads still return live p.bgp.
	// A BGP write that lands DURING mode 3 re-latches immediately, so it
	// applies from the current pixel onward — real DMG applies BGP
	// per-pixel, and RoboCop's level-intro venetian blind depends on it
	// (its STAT handler alternates BGP $FF/$4B per scanline with the
	// write landing mid-mode-3; without the re-latch the blind renders
	// as a plain top-to-bottom reveal). Initial D stays protected: its
	// overrun write lands in the fetcher-setup dots before pixel 0
	// emits, so the re-latch still covers the whole line.
	uint8_t   latched_bgp = 0;

	// Monotonic GB t-cycle counter — advanced by PpuStep. Used by
	// AdvanceMasterCycles (sgb.cpp) to drive PPU exactly to the SNES
	// master-cycle target on each sync, decoupled from CPU instruction
	// boundaries. Required for cycle-exact $6000 reads.
	int64_t  t_cycles = 0;

	// Internal window line counter — increments only on lines where the
	// window was actually drawn, independent of LY (Pan Docs: Window
	// Internal Line Counter).
	int32_t  window_line = 0;

	// Per-scanline raw BG/window 2-bit color (pre-palette). Used by the
	// sprite renderer so the BG-priority flag can check "BG color was 0"
	// after the palette mapping has already been applied to framebuffer.
	uint8_t  scanline_bg_raw[GB_SCREEN_WIDTH];

	// Per-scanline FULL composited raw 2-bit color indices (BG + window
	// + sprites, all pre-palette). bsnes/Mesen2 feed these raw indices
	// to the SGB ICD2 $7800 readback — NOT BGP/OBP-mapped shades. If a
	// game sets BGP to anything other than identity ($E4), the captured
	// shades no longer match raw indices and CHR_TRN / live char-transfer
	// produces mangled tile output on the SGB side.
	uint8_t  scanline_raw[GB_SCREEN_WIDTH];

	// Latched state of the STAT IRQ line — edge-triggered, so we fire an
	// LCDSTAT interrupt only when this transitions 0 → 1.
	bool     stat_line_high = false;

	// LY==LYC comparator re-latch. Real hardware momentarily de-asserts the
	// LYC coincidence at the very start of each scanline (Pan Docs / Mesen
	// "LyForCompare = -1" window) before re-asserting it against the new LY.
	// That produces a fresh STAT rising edge for an LY==LYC match even when
	// another enabled source (HBlank/OAM) was already holding the STAT line
	// high across the line boundary — without it a chained-LYC raster handler
	// stalls whenever the HBlank STAT IRQ is also enabled (Ken Griffey Jr.'s
	// Slugfest's per-scanline field-palette gradient). Transient: set true
	// only for the single suppressed RecomputeStatLine call at each scanline
	// boundary, so it is never observed between dots and is not serialized.
	bool     lyc_relatch = false;

	// CPU t_cycle at which VBlank IF latches (armed at LY=144, fires when the CPU
	// catches up — a fixed dot defer misfired Sumou Fighter's bank-switched tile copy). 0 = unarmed, transient.
	int64_t  vblank_irq_at = 0;

	// STAT counterpart of the VBlank defer above (PPU-originated edges only).
	uint8_t  stat_irq_delay = 0;

	// Output goes to a GB/GBC panel, not the SGB's ICD2: an LCD that is off
	// shows a blank panel, and the first frame after enable is never shown.
	bool     lcd_panel = true;
	bool     present_hold = false;

	// Holds a Nintendo logo the user never asked for off the panel. Set in
	// Emulator::Reset, released by Emulator::UpdateBootLogoHold.
	bool     boot_logo_hold = false;

	// STOP-mode display override: 0 = normal, 1 = white panel (DMG stop),
	// 2 = black (CGB stop outside mode 3), 3 = hold current frame (CGB
	// stop during mode 3). Set by the STOP opcode, cleared on wake.
	uint8_t  stop_display = 0;

	uint8_t  framebuffer[GB_SCREEN_WIDTH * GB_SCREEN_HEIGHT];

	// Per-frame raw 2-bit BG/window/sprite indices (pre-BGP/OBP). The
	// SGB BIOS-less border-capture path reads this when reconstructing
	// CHR_TRN / PCT_TRN data from the LCD, so non-identity BGP doesn't
	// mangle the byte stream the game intended to send.
	uint8_t  raw_framebuffer[GB_SCREEN_WIDTH * GB_SCREEN_HEIGHT];

	// Per-pixel source layer, parallel to framebuffer: 0 = BG, 1 = window,
	// 2 = sprite/OBJ. Lets the host frame-blend selectively blend only the
	// background (BG+window, where flicker-transparency lives) and leave
	// moving sprites crisp, or vice versa. Display-only, NOT serialized.
	uint8_t  layer[GB_SCREEN_WIDTH * GB_SCREEN_HEIGHT];

	uint16_t color_fb[GB_SCREEN_WIDTH * GB_SCREEN_HEIGHT];

	bool     frame_ready = false;
	// Feeds the SGB BIOS's ICD2 LCD ring. Process-global routing: only
	// the primary core may feed, or split seats shred the master's ring.
	bool     icd_feed = true;

	uint64_t vram_writes = 0;

	// ---- Mode-3 pixel pipeline ----------------------------------------
	// Two dot machines (see PixelMachine): `tm` is the timing skeleton and
	// `om` the output machine that trails it and produces the pixels.
	PixelMachine tm;
	PixelMachine om;

	uint8_t  wx_write_cooldown = 0; // dots since a WX write (suppresses the pos+6 trigger)
	bool     lcdon_first = false;   // first line after LCD enable: STAT reads mode 0, no OAM int
	int16_t  lcdon_pad = 0;         // HBlank pad keeping the glitched enable line at 456 dots
	int64_t  ly_change_t = 0;       // t_cycles of the last ly increment (read-side latch)
	bool     ds = false;            // CPU in double speed (mirror, set each PpuStep)
	bool     vly_early = false;     // this VBlank line already raised LY
	// CGB interrupt-line view: STAT/LYC as they were before the last write
	// and when that write landed, plus the line level it last computed.
	uint8_t  stat_prev = 0, lyc_prev = 0;
	int64_t  stat_wr_dot = 0, lyc_wr_dot = 0;
	bool     irqv_line = false;
	bool     irqv_line_b = false;   // the same line with LYC on its blocking latency
	int64_t  dot_time = 0;          // dots executed; t_cycles runs a step ahead
	int64_t  ly_change_dot = 0;     // dot_time of the last LY change
	uint8_t  ly_prev = 0;           // value FF44 returns until the latch expires
	uint8_t  pal_glitch = 0;        // dots left of the DMG palette-write OR window
	uint8_t  pal_glitch_reg = 0;    // 0=BGP 1=OBP0 2=OBP1
	uint8_t  pal_glitch_next = 0;
	// PPU OAM bus latches — the last Y/X bytes the scan read. A slot under
	// active OAM DMA reads nothing and keeps these stale values (SameBoy
	// mode2_y_bus/x_bus; ashiepaws/strikethrough).
	uint8_t  scan_y_bus = 0;
	uint8_t  scan_x_bus = 0;
	// True for the whole first line after LCD enable (its shifted machine
	// already reads at hardware dots, so the visible-mode lead is skipped).
	bool     lcdon_line = false;
	// FF44 read lag for the most recent LY flip (the enable line's flip
	// shows earlier than steady-state ones).
	uint8_t  ly_lag = 0;
	// LCDC as of the end of the previous dot — the DMG pixel mix samples
	// BG/OBJ enable one dot behind the register (m3_lcdc_bg_en_change).
	uint8_t  lcdc_shadow = 0x91;
	// Deeper history for the window machinery: LCDC.5 crosses an LCD
	// output latch before the comparator sees it (Coffee GB override).
	uint8_t  lcdc_d2 = 0x91, lcdc_d3 = 0x91, lcdc_d4 = 0x91;
	// WX history on the same clock. The skeleton reads the live register;
	// the output machine sees window control after it crosses the LCD
	// output latch, so a mid-line pulse can activate the window in one
	// machine and not the other (Coffee GB's windowDisplayOverride /
	// windowXOverride queues; mealybug win_en_change_multiple_wx).
	uint8_t  wx_d1 = 0, wx_d2 = 0, wx_d3 = 0, wx_d4 = 0;
	// Dots to swallow before the very first one, so a BIOS-less start
	// picks up the dot grid a CPU-driven LCD enable would have set.
	uint8_t  boot_skew = 0;
	// A CGB LCDC.4 change leaves the tile fetcher's bus glitched for one
	// dot; sel_glitch_data is the byte last driven onto it.
	uint8_t  tile_sel_glitch = 0;
	// CGB: an LCDC / WX write as the mode-3 timing logic already sees it
	// while the write is still on its way to the pixels. Transient.
	uint8_t  lcdc_early = 0, wx_early = 0, scx_early = 0;
	bool     lcdc_early_on = false, wx_early_on = false, scx_early_on = false;
	uint8_t  wy_d1 = 0, wy_d2 = 0, wy_d3 = 0, wy_d4 = 0;   // WY a few dots ago
	// Dots the LCDC / WX / WY histories still have to shift before every
	// stage holds the register again. Transient; a state load restarts it.
	uint8_t  hist_run = 4;
	int64_t  obj_size_dot = -1000;  // dot_time LCDC.2 last changed (per-slot scan height)
	WinSnap  wsnap[2];              // [0] timing machine, [1] output machine
	StatEv   sev;
	uint8_t  obj_wait[2] = {0, 0};  // dots each machine has spent on the object fetch in flight
	uint8_t  obj_defer_slot = 0;    // object passed over with LCDC.1 off ...
	uint8_t  obj_defer_left = 0;    // ... and the dots it can still be picked up in
	int64_t  obj_done_dot[2] = {-1000, -1000};   // dot_time each machine's last object fetch ended
	// CPU CGB C: LCDC.4 reaches the tile fetch a dot ahead of the other bits.
	uint8_t  td_cnt = 0;            // dots until the pending write's bit 4 counts (0 idle)
	bool     td_on = false;         // ... it counts now, ahead of the write landing
	uint8_t  td_val = 0;
	bool     td_glitch[2] = {false, false};   // per machine: this data byte reads the tile number
	uint8_t  scx_tm = 0;            // SCX as the mode-3 timing logic sees it (own landing delay)
	uint8_t  scx_tm_pend = 0, scx_tm_cnt = 0;
	int64_t  disc_dot = -1000;      // timing machine: dot_time of its last scroll-discard compare
	uint8_t  disc_pos = 0;          // ... pos before it
	bool     disc_fresh = false, disc_hit = false;
	uint8_t  we_up_cnt = 0;         // dots until a window enable reaches the timing machine
	bool     wc_started[2] = {false, false};   // per machine: the pending WX=166 start already counted a line
	uint8_t  disc_rec[96] = {0};    // timing machine's discard compares (1 = hit), replayed by the output
	uint8_t  tsg_arm = 0;           // glitch dot offset armed by the coming LCDC write
	uint8_t  tsg_count = 0;         // dots until that glitch dot
	uint8_t  sel_glitch_data = 0;

	// CGB hardware running a cart with no CGB flag — the boot ROM's DMG
	// compatibility mode. Colour still comes from CGB palette RAM, which the
	// boot ROM fills from the title hash, but the 2-bit index is routed
	// through BGP/OBP first, as the hardware does in this mode. Skipping that
	// renders any game that permutes BGP with its shades scrambled: Killer
	// Instinct writes $1B, a full inversion. New fields go at the END — a
	// mid-struct insert desynchronises anything compiled against the old
	// layout.
	bool     dmg_compat = false;

	// The cart has written CGB palette RAM, so its colour output is real.
	// The SGB+GBC hack needs this: a cart that takes its SGB path on the
	// second boot never writes these, and overlaying the reset-white palette
	// would hide the picture the BIOS is drawing perfectly well.
	bool     cgb_pal_written = false;

	// CGB keeps the old picture when the LCD goes off and back on within
	// 1820 dots of VBlank start (SameBoy frame_repeat_countdown): dots left
	// before the deferred blank lands, 0 = none pending.
	int16_t  blank_defer = 0;
	// Chip revision picked at power-on (Emulator::Reset): CPU CGB C, DMG-CPU-08.
	uint8_t rev_cgb_c  = 0;
	uint8_t rev_dmg_08 = 0;
	uint8_t rev_cgb_d  = 0;           // CPU CGB D
	// Completed frames since core creation (bumped where frame_ready
	// latches). Pane-sync bookkeeping only; monotonic, not serialized.
	uint32_t frame_no = 0;

	// ---- Tile lines ---------------------------------------------------
	// Mode 3 as one piece: while no write touches what the pixels are made
	// of, only the clocks move and the line is drawn from tiles at its end.
	// A write in the middle runs the dot machines up to that dot and leaves
	// the rest of the line to them (PpuBreakLine). All transient.
	enum : uint8_t { LINE_DOTS_ONLY = 0, LINE_PLAN = 1, LINE_MEASURE = 2 };
	uint8_t    line_mode = LINE_DOTS_ONLY;
	int16_t    line_dot = 0;            // dots of this line's mode 3 run so far
	int32_t    line_wline[2] = {-1, -1};   // window line counters the line started with
	uint16_t   line_slot = 0;           // memo entry being measured
	uint8_t    line_hi_col = 0;         // output machine's last tile-data-high column
	bool       line_hi_win = false;
	int16_t    line_mem_dot = 0;        // d_mem so far
	// VRAM bytes written over once a planned line had fetched its last tile
	// (HBlank DMA): the line is still drawn from the old ones.
	struct { uint16_t at; uint8_t v; } line_undo[48];
	uint8_t    line_undo_n = 0;
	LineKey    line_key;
	LineTiming line_t;
	int32_t    quiet = 0;               // dots ahead in which only the clocks move
	LineMemo   line_memo[GB_LINE_MEMO];
#ifdef SGB_PPU_VERIFY
	bool       dots_only = false;       // test twin: every dot through the machines
#endif
};

void PpuBreakLineSlow(Ppu &p, Memory &mem);
// Before anything the pixels are made of changes (VRAM, OAM, palettes).
inline void PpuBreakLine(Ppu &p, Memory &mem)
{
	if (p.line_mode) PpuBreakLineSlow(p, mem);
}
// Before a VRAM byte changes.
void PpuVramTouchSlow(Ppu &p, Memory &mem, uint32_t at);
inline void PpuVramTouch(Ppu &p, Memory &mem, uint32_t at)
{
	if (p.line_mode) PpuVramTouchSlow(p, mem, at);
}
// Before a palette changes: too early for the first pixel, the line stands.
inline void PpuPaletteTouch(Ppu &p, Memory &mem)
{
	if (p.line_mode == Ppu::LINE_MEASURE) return;
	if (p.line_mode && p.line_dot + 4 < p.line_t.d_px) { p.draw_x = 0; return; }
	PpuBreakLine(p, mem);
}
// Before a display register changes.
inline void PpuTouch(Ppu &p, Memory &mem)
{
	p.quiet = 0;
	PpuBreakLine(p, mem);
}

void PpuReset(Ppu &p);

// True while the LCD is still taking this line's pixels: mode 3, plus the
// few dots the output machine trails the timing skeleton by.
bool PpuLcdDraining(const Ppu &p);
void PpuStep(Ppu &p, Memory &mem, int32_t tcycles);

// n dots in which only the clocks move (n <= p.quiet, PpuStep's tally).
inline void PpuPassQuiet(Ppu &p, int32_t n)
{
	p.quiet      -= n;
	p.t_cycles   += n;
	p.dot_time   += n;
	p.mode_clock += n;
	p.sev.lc   = static_cast<int16_t>(p.sev.lc + n);
	p.line_dot = static_cast<int16_t>(p.line_dot + n);
}

// CPU entered STOP with the LCD on: DMG panels go white, CGB panels go
// black unless stopped during mode 3 (VRAM stays readable — the frame
// keeps displaying). Fills the framebuffer accordingly and freezes
// further pixel emission until PpuOnCpuStopEnd.
void PpuOnCpuStop(Ppu &p, Memory &mem, bool cgb_hw);
void PpuLcdcEarly(Ppu &p, Memory &mem, uint8_t value);
void PpuStatEvWrite(Ppu &p, Memory &mem, uint16_t addr, uint8_t value);   // STAT/LYC write at its cycle start
void PpuScxTmWrite(Ppu &p, Memory &mem, uint8_t value);                                // SCX write at its cycle start
int  PpuCgbLead(const Ppu &p, bool double_speed);   // dots the pixel clock starts ahead
void PpuOnCpuStopEnd(Ppu &p);

// Register I/O — 0xFF40 .. 0xFF4B (LCDC/STAT/SCY/SCX/LY/LYC/DMA/BGP/OBP0/OBP1/WY/WX).
uint8_t PpuReadReg(const Ppu &p, uint16_t addr);
void    PpuWriteReg(Ppu &p, Memory &mem, uint16_t addr, uint8_t value);

} // namespace SGB

#endif
