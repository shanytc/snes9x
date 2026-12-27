/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "gb_memory.h"
#include "gb_knob.h"
#include "gb_cart.h"
#include "gb_cpu.h"
#include "gb_ppu.h"
#include "gb_apu.h"
#include "gb_timer.h"
#include "gb_joypad.h"
#include "gb_mbc.h"
#include "gb_serial.h"
#include "gb_infrared.h"
#include "sgb.h"

#include <cstring>

namespace SGB {

namespace {
}

// The OAM-scan clock on the grid the DMG lock thresholds were measured on:
// the dot-exact grid starts the pixel clock a few dots ahead.
static inline int ScanClk(const Memory &m)
{
	static ACID_CONST int adj = AcidKnob("ACID_SCLK_D", 0);
	return m.ppu->mode_clock - (m.ppu->cgb ? 0 : PpuCgbLead(*m.ppu, false) + adj);
}
// ... and for the OAM-bug row, as of the end of the access cycle.
static inline int BugClk(const Memory &m)
{
	return ScanClk(m) + (m.acc_early ? 4 : 0);
}

// CPU-visible unblock leads the render machine's mode-0 entry by a few
// dots, like the STAT mode bits (mooneye lcdon_timing access tables).
inline bool CpuVisibleMode0(const Memory &m)
{
	static ACID_CONST int ub = AcidKnob("ACID_UB", 0);
	return ub > 0 && !m.ppu->cgb && !m.ppu->lcdon_line &&
	       m.ppu->tm.lcd_x >= GB_SCREEN_WIDTH - ub;
}

// The LCD is still taking pixels for this line: the output machine trails
// the timing skeleton, and the CPU's locks follow the pixels.
inline bool PpuStillRendering(const Memory &m)
{
	return PpuLcdDraining(*m.ppu);
}

// CGB lock windows on the CPU-visible grid, as seen at the start of the
// access cycle (Gambatte hwtests oam_access/, vram_m3/, cgbpal_m3/).
enum class CgbLock : uint8_t { Vram, VramWrite, OamRead, OamWrite, Cram };
static bool CgbAccessRules(const Memory &m)
{
	static ACID_CONST int on = AcidKnob("ACID_CGBACC", 0);
	static ACID_CONST int on_d = AcidKnob("ACID_DMGACC", 0);
	return (m.ppu->cgb ? on : on_d) != 0;
}
static bool CgbBlocked(const Memory &m, CgbLock what)
{
	const Ppu &p = *m.ppu;
	const int ds = m.double_speed ? 1 : 0;
	switch (p.mode)
	{
	case PpuMode::OamScan:
		if (p.lcdon_first)
		{
			// ACID_ACCLOE_DS: CGB double speed - OAM writes lock this many dots into
			// the enable line, before its mode 3 (Gambatte hwtests
			// enable_display/ly0_late_oamw_ds_*).
			static ACID_CONST int loe = AcidKnob("ACID_ACCLOE_DS", 0);
			return loe > 0 && p.cgb && ds && what == CgbLock::OamWrite &&
			       p.mode_clock >= loe;
		}
		if (!p.cgb)
		{
			// DMG: VRAM reads lock three dots before writes do, and OAM
			// takes one write just before mode 3.
			static ACID_CONST int ow = AcidKnob("ACID_AOW_D", 3);
			static ACID_CONST int ow1 = AcidKnob("ACID_AOW1_D", 82);
			static ACID_CONST int vr = AcidKnob("ACID_AVR_D", 82);
			static ACID_CONST int vw = AcidKnob("ACID_AVW_D", 85);
			static ACID_CONST int orr = AcidKnob("ACID_AOR_D", 2);
			switch (what)
			{
			case CgbLock::OamRead:   return p.mode_clock >= orr;
			case CgbLock::OamWrite:  return p.mode_clock >= ow && p.mode_clock != ow1;
			case CgbLock::Vram:      return p.mode_clock >= vr;
			default:                 return p.mode_clock >= vw;
			}
		}
		switch (what)
		{
		case CgbLock::OamRead:  return p.mode_clock >= 2 + ds;
		case CgbLock::OamWrite: return p.mode_clock >= 2;
		case CgbLock::Vram:
		case CgbLock::VramWrite: return p.mode_clock >= 85 - ds;
		default:                return p.mode_clock >= 86 - ds;
		}
	case PpuMode::Transfer:
	{
		// The enable line reaches mode 3 early on our pipeline.
		static ACID_CONST int accl = AcidKnob("ACID_ACCL_D", 4);
		if (!p.cgb && p.lcdon_line) return p.mode_clock >= accl;
		if (p.cgb && p.lcdon_line)
		{
			// Same on the CGB, each bus at its own dot (Gambatte hwtests
			// enable_display/ly0_late_*).
			static ACID_CONST int lv = AcidKnob("ACID_ACCLV", 0);     // VRAM read
			static ACID_CONST int lvw = AcidKnob("ACID_ACCLVW", lv);   // VRAM write
			static ACID_CONST int lv_ds = AcidKnob("ACID_ACCLV_DS", lv);
			static ACID_CONST int lc = AcidKnob("ACID_ACCLC", 0);     // colour RAM
			static ACID_CONST int lo = AcidKnob("ACID_ACCLO", 0);     // OAM
			static ACID_CONST int lds = AcidKnob("ACID_ACCL_DS", 0);   // double-speed adjust
			const int adj = m.double_speed ? lds : 0;
			switch (what)
			{
			case CgbLock::Vram:      return p.mode_clock >= (m.double_speed ? lv_ds : lv) + adj;
			case CgbLock::VramWrite: return p.mode_clock >= lvw + adj;
			case CgbLock::Cram:      return p.mode_clock >= lc + adj;
			default:                 return p.mode_clock >= lo + adj;
			}
		}
		return true;
	}
	case PpuMode::HBlank:
	{
		// Colour RAM reopens a few dots after the rest; the enable line's
		// pipeline ends early (see M3XL).
		const int open = ((what == CgbLock::Cram) ? 4 - ds : ds) + (p.lcdon_line ? 4 : 0);
		return p.mode_clock < open;
	}
	default:
		return false;
	}
}
bool MemCgbCramBlocked(const Memory &m)
{
	return m.ppu && (m.ppu->lcdc & 0x80) && CgbBlocked(m, CgbLock::Cram);
}

inline bool VramBlocked(const Memory &m, bool write = false)
{
	if (m.dma_vram_bypass || !m.ppu || !(m.ppu->lcdc & 0x80)) return false;
	if (CgbAccessRules(m)) return CgbBlocked(m, write ? CgbLock::VramWrite : CgbLock::Vram);
	if (PpuStillRendering(m)) return !CpuVisibleMode0(m);
	// Only READS lock ahead of the transfer; writes pass until mode 3
	// (Coffee GB isVramAvailableForCpu; mooneye lcdon_write_timing).
	if (write) return false;
	// The lock engages a few dots before the machine's mode-3 entry, in
	// step with the visible STAT flip (mooneye lcdon_timing VRAM table).
	static ACID_CONST int vlk = AcidKnob("ACID_VLK", 5);
	return vlk > 0 && !m.ppu->cgb && m.ppu->mode == PpuMode::OamScan &&
	       !m.ppu->lcdon_first && ScanClk(m) >= 87 - vlk;
}

// OAM is CPU-inaccessible during the OAM scan and pixel transfer. The scan
// state is entered 4 dots early on our grid; the hardware lock engages at
// line dot 1 (SameBoy), i.e. mode_clock 1.
inline bool OamBlocked(const Memory &m)
{
	if (!m.ppu || !(m.ppu->lcdc & 0x80)) return false;
	if (CgbAccessRules(m)) return CgbBlocked(m, CgbLock::OamRead);
	if (PpuStillRendering(m)) return !CpuVisibleMode0(m);
	// The glitched first line after LCD enable never locks OAM until its
	// (early) mode 3 (mooneye lcdon_write_timing).
	static ACID_CONST int oe = AcidKnob("ACID_OE", 1);
	return m.ppu->mode == PpuMode::OamScan && !m.ppu->lcdon_first &&
	       ScanClk(m) >= oe;
}

// ------------------------------------------------------------------
// DMG OAM corruption bug (SameBoy memory.c port). A CPU access — or a
// 16-bit inc/dec whose register rides the bus — with an address in
// $FE00-$FEFF while the PPU scans OAM garbles the row being scanned.
// ------------------------------------------------------------------
static inline uint16_t BgGlitch(uint16_t a, uint16_t b, uint16_t c)
{
	return static_cast<uint16_t>(((a ^ c) & (b ^ c)) ^ c);
}
static inline uint16_t BgGlitchRead(uint16_t a, uint16_t b, uint16_t c)
{
	return static_cast<uint16_t>(b | (a & c));
}
static inline uint16_t BgGlitchReadSec(uint16_t a, uint16_t b, uint16_t c, uint16_t d)
{
	return static_cast<uint16_t>((b & (a | c | d)) | (a & c & d));
}
static inline uint16_t BgGlitchTert1(uint16_t a, uint16_t b, uint16_t c, uint16_t d, uint16_t e)
{
	return static_cast<uint16_t>(c | (a & b & d & e));
}
static inline uint16_t BgGlitchTert2(uint16_t a, uint16_t b, uint16_t c, uint16_t d, uint16_t e)
{
	return static_cast<uint16_t>((c & (a | b | d | e)) | (a & b & d & e));
}
static inline uint16_t BgGlitchTert3(uint16_t a, uint16_t b, uint16_t c, uint16_t d, uint16_t e)
{
	return static_cast<uint16_t>((c & (a | b | d | e)) | (b & d & e));
}
static inline uint16_t BgGlitchQuatDmg(uint16_t a, uint16_t b, uint16_t c, uint16_t d,
                                       uint16_t e, uint16_t f, uint16_t g, uint16_t h)
{
	(void)a;
	return static_cast<uint16_t>((e & (h | g | (~d & f) | c | b)) | (c & g & h));
}

static inline uint16_t OamW(const uint8_t *o) { return static_cast<uint16_t>(o[0] | (o[1] << 8)); }
static inline void OamWSet(uint8_t *o, uint16_t v) { o[0] = static_cast<uint8_t>(v); o[1] = static_cast<uint8_t>(v >> 8); }

// Row (byte offset) the OAM scan is currently touching, or -1.
static int AccessedOamRow(const Memory &m)
{
	const Ppu *p = m.ppu;
	if (!p || p->cgb || !(p->lcdc & 0x80)) return -1;
	if (p->mode != PpuMode::OamScan || p->lcdon_first) return -1;
	static ACID_CONST int obw = AcidKnob("ACID_OBW", -4);
	const int d = BugClk(m) + obw;       // true line dot on our -4 grid
	if (d < 0 || d >= 82) return -1;
	if (d < 2)  return 0;
	int i = (d - 2) >> 1;
	if (i > 39) i = 39;
	return (i & ~1) * 4 + 8;
}

static void OamBugWriteCorrupt(Memory &m)
{
	const int row = AccessedOamRow(m);
	if (row < 8 || row > 0x98) return;
	uint8_t *oam = m.ppu->oam;
	OamWSet(&oam[row], BgGlitch(OamW(&oam[row]), OamW(&oam[row - 8]), OamW(&oam[row - 4])));
	for (int i = 2; i < 8; ++i)
		oam[row + i] = oam[row - 8 + i];
}

static void OamBugReadCorrupt(Memory &m)
{
	const int row = AccessedOamRow(m);
	if (row < 8 || row > 0x98) return;
	uint8_t *oam = m.ppu->oam;
	if ((row & 0x18) == 0x10)
	{
		OamWSet(&oam[row - 8],
			BgGlitchReadSec(OamW(&oam[row - 0x10]), OamW(&oam[row - 8]),
			                OamW(&oam[row]), OamW(&oam[row - 4])));
		for (int i = 0; i < 8; ++i)
			oam[row - 0x10 + i] = oam[row - 0x08 + i];
	}
	else if ((row & 0x18) == 0x00)
	{
		if (row == 0x40)
		{
			OamWSet(&oam[row - 8],
				BgGlitchQuatDmg(OamW(&oam[0]), OamW(&oam[row]), OamW(&oam[row - 4]),
				                OamW(&oam[row - 6]), OamW(&oam[row - 8]),
				                OamW(&oam[row - 14]), OamW(&oam[row - 16]),
				                OamW(&oam[row - 32])));
		}
		else
		{
			uint16_t (*op)(uint16_t, uint16_t, uint16_t, uint16_t, uint16_t) =
				row == 0x20 ? BgGlitchTert2 : row == 0x60 ? BgGlitchTert3 : BgGlitchTert1;
			OamWSet(&oam[row - 8],
				op(OamW(&oam[row]), OamW(&oam[row - 4]), OamW(&oam[row - 8]),
				   OamW(&oam[row - 16]), OamW(&oam[row - 32])));
		}
		for (int i = 0; i < 8; ++i)
			oam[row - 0x10 + i] = oam[row - 0x20 + i] = oam[row - 0x08 + i];
	}
	else
	{
		const uint16_t v = BgGlitchRead(OamW(&oam[row]), OamW(&oam[row - 8]), OamW(&oam[row - 4]));
		OamWSet(&oam[row], v);
		OamWSet(&oam[row - 8], v);
	}
	for (int i = 0; i < 8; ++i)
		oam[row + i] = oam[row - 8 + i];
}

// OAM WRITE blocking differs from read blocking: it engages later in the
// scan and releases for the scan's last dots (Coffee GB
// isOamAvailableForCpu(write); mooneye lcdon_write_timing).
static bool OamWriteBlocked(const Memory &m)
{
	if (!m.ppu || !(m.ppu->lcdc & 0x80)) return false;
	const Ppu &p = *m.ppu;
	if (CgbAccessRules(m)) return CgbBlocked(m, CgbLock::OamWrite);
	if (p.cgb) return OamBlocked(m);
	if (PpuStillRendering(m)) return !CpuVisibleMode0(m);
	if (p.mode != PpuMode::OamScan || p.lcdon_first) return false;
	static ACID_CONST int oew = AcidKnob("ACID_OEW", 5);
	static ACID_CONST int owf = AcidKnob("ACID_OWF", 82);
	if (owf > 0 && ScanClk(m) >= owf && ScanClk(m) < owf + 4) return false;
	return ScanClk(m) >= oew;
}

// Hook for 16-bit inc/dec whose register value sits on the bus.
void MemOamBugIncDec(Memory &m, uint16_t value)
{
	if (value >= 0xFE00 && value < 0xFF00)
		OamBugWriteCorrupt(m);
}

inline bool CramBlocked(const Memory &m)
{
	if (m.cram_gate >= 0) return m.cram_gate != 0;
	return m.ppu && m.ppu->cgb &&
	       m.ppu->mode == PpuMode::Transfer && (m.ppu->lcdc & 0x80) &&
	       m.ppu->mode_clock > GB_MODE3_SETUP_DOTS;
}

void SetSerialCallback(Memory &m, SerialByteCallback cb, void *user)
{
	m.serial_cb   = cb;
	m.serial_user = user;
}

void MemReset(Memory &m, bool cgb)
{
	m.free_run = 0;
	std::memset(m.wram, 0, sizeof m.wram);
	std::memset(m.hram, 0, sizeof m.hram);
	// ACID_WRPAT_D: DMG work RAM powers up in 256-byte 00/FF stripes
	// (Gambatte hwtests oamdma_srcFE00_*).
	static ACID_CONST RevKnob wrpat("ACID_WRPAT_D", 0, 1);
	if (wrpat.at(m.rev_dmg_08) && !cgb)
		for (uint32_t a = 0; a < 0x2000; a += 0x100)
			std::memset(m.wram + a, (((a >> 8) ^ (a >> 11)) & 1) ? 0xFF : 0x00, 0x100);
	m.ie             = 0;
	m.if_            = 0xE1;   // bits 5-7 always set, VBlank latent
	m.serial_data    = 0;
	m.serial_control = 0;
	m.serial_bits    = 0;
	// Zeroed on reset; S9xSGBLoadBootROM refills before the GB CPU starts.
	std::memset(m.boot_rom, 0, sizeof m.boot_rom);
	m.boot_rom_size    = 0;
	m.boot_rom_enabled = false;
	m.dma_last         = cgb ? 0x00 : 0xFF;
	m.dma_vram_bypass  = false;

	m.svbk         = 1;
	m.key1_armed   = false;
	m.double_speed = false;
	m.ff72 = m.ff73 = m.ff74 = m.ff75 = 0;
	m.key0 = 0;
	m.rp        = 0;
	m.rp_lit_at = -1;
	m.cart_ir   = 0;
	m.hdma1 = m.hdma2 = m.hdma3 = m.hdma4 = 0;
	m.hdma5        = 0xFF;
	m.hdma_src = m.hdma_dst = m.hdma_len = 0;
	m.hdma_active  = false;
	m.hdma_hblank_latch = false;
	m.dma_stall    = 0;
	m.late_dots    = -1;
	m.hdma_req = m.halt_hdma = 0;
	m.hdma_req_at = 0;
	std::memset(m.oam_ext, 0, sizeof m.oam_ext);
	m.ds_tick_rem  = 0;
	m.cgb_hw       = cgb;
	m.dma_active   = false;
	m.dma_index    = 0;
	m.dma_src      = 0;
	m.dma_setup    = 0;
	m.dma_src_next = 0;
	m.dma_bus_byte = 0xFF;
	m.halt_rewind  = 0;
	m.pf_valid     = false;
	m.pf_op        = 0;
	m.hdma_busy_until = 0;
	m.apu_credit   = 0;
	m.late_td      = 0;
	m.halt_dot     = 0;
	m.apu_phase    = 0;
	m.apu_div_lag  = 0;
	m.apu_div_fresh = false;
	m.dma_hold     = false;
	m.dma_grace    = 0;
	m.dma_skip     = false;
	m.dma_hij_left = 0;
	m.dma_hij_src  = 0;
	m.dma_hij_i    = 0;
	m.dma_hij_wait = 0;
	m.serial_half  = false;
}

static uint8_t ReadIO(Memory &m, uint16_t addr);
static void    WriteIO(Memory &m, uint16_t addr, uint8_t value);
static void    HdmaTrigger(Memory &m, uint8_t value);

namespace {
inline uint32_t VramBankBase(const Memory &m)
{
	return (m.ppu && (m.ppu->vbk & 1)) ? 0x2000u : 0u;
}

inline uint32_t WramBankBase(const Memory &m)
{
	if (m.ppu && m.ppu->cgb)
	{
		const uint8_t b = m.svbk & 0x07;
		return static_cast<uint32_t>(b ? b : 1) * 0x1000u;
	}
	return 0x1000u;
}

// HDMA1-4 are the transfer's live address counters: a write while a block is
// armed moves that block (SameBoy; F1 Championship Season 2000's track).
inline void HdmaSyncAddr(Memory &m)
{
	m.hdma_src = static_cast<uint16_t>(((m.hdma1 << 8) | m.hdma2) & 0xFFF0);
	m.hdma_dst = static_cast<uint16_t>(((m.hdma3 << 8) | m.hdma4) & 0x1FF0);
}

inline void CgbWritePalette(uint8_t *pal, uint8_t &idx, uint8_t value, bool store)
{
	if (store) pal[idx & 0x3F] = value;
	if (idx & 0x80) idx = static_cast<uint8_t>((idx & 0x80) | ((idx + 1) & 0x3F));
}
} // namespace

// What the page written to $FF46 selects. DMG mirrors WRAM across
// $E0-$FF; CGB leaves those pages undriven and the transfer reads $FF.
enum class DmaSrc : uint8_t { Rom, Vram, Sram, Wram, Open };
static DmaSrc DmaSrcOf(const Memory &m)
{
	const unsigned page = m.dma_src >> 8;
	if (page < 0x80) return DmaSrc::Rom;
	if (page < 0xA0) return DmaSrc::Vram;
	if (page < 0xC0) return DmaSrc::Sram;
	if (page < (m.cgb_hw ? 0xE0u : 0x100u)) return DmaSrc::Wram;
	return DmaSrc::Open;
}

// True when a CPU access at addr shares a bus with the running transfer
// (Gambatte hwtests oamdma/busy*). VRAM is its own bus; CGB also splits
// WRAM off, but only a WRAM transfer leaves the cart bus alone.
static bool DmaConflict(const Memory &m, uint16_t addr)
{
	if (!m.dma_active || m.dma_vram_bypass || m.dma_index <= 0 || !m.ppu || addr >= 0xFE00)
		return false;
	const bool vram = addr >= 0x8000 && addr < 0xA000;
	switch (DmaSrcOf(m))
	{
	case DmaSrc::Vram: return vram;
	case DmaSrc::Wram: return m.cgb_hw ? addr >= 0xC000 : !vram;
	default:           return !vram;
	}
}

// CGB WRAM cell reached during a non-WRAM transfer: the DMA page drives
// the address line that picks the fixed or the switchable bank.
static uint8_t &DmaWramCell(Memory &m, uint16_t addr)
{
	return m.wram[((m.dma_src & 0x1000) ? WramBankBase(m) : 0) + (addr & 0x0FFF)];
}

// DMA's own source reads: no PPU blocking.
static uint8_t DmaReadByte(Memory &m, uint16_t addr)
{
	switch (DmaSrcOf(m))
	{
	case DmaSrc::Sram:
		if (IrCartSelected(m)) return IrReadCart(m);
		[[fallthrough]];
	case DmaSrc::Rom:
		return m.cart ? MbcRead(m.cart->mbc, m.cart->rom, m.cart->sram, addr, m.cart->mbc1_multicart, &m.cart->unl) : 0xFF;
	case DmaSrc::Vram:
		return m.ppu ? m.ppu->vram[(addr - 0x8000) + VramBankBase(m)] : 0xFF;
	case DmaSrc::Wram:
		return m.wram[((addr & 0x1000) ? WramBankBase(m) : 0) + (addr & 0x0FFF)];
	default:
		return 0xFF;
	}
}

static uint8_t VramDmaSource(Memory &m, uint16_t addr, uint32_t index);

static bool DmaCpuRules(const Memory &m)
{
	static ACID_CONST int on = AcidKnob("ACID_DMAHALT", 0);
	return on != 0;
}

// Advance the OAM DMA engine by one M-cycle.
static void DmaTickM(Memory &m)
{
	if (DmaCpuRules(m) && ((m.cpu && m.cpu->halted) || m.dma_hold))
	{
		if (!m.dma_grace) return;
		--m.dma_grace;
	}
	bool hij = false;
	uint32_t hij_i = 0;
	if (m.dma_hij_left > 0)
	{
		if (m.dma_hij_wait) --m.dma_hij_wait;
		else hij = true;
	}
	if (m.dma_skip)
	{
		m.dma_skip = false;
		if (DmaCpuRules(m)) return;
	}
	if (hij)
	{
		--m.dma_hij_left;
		// Single speed moves two bytes a cycle; the second one is driven.
		hij_i = m.double_speed ? m.dma_hij_i : m.dma_hij_i + 1;
		m.dma_hij_i += m.double_speed ? 1 : 2;
	}
	if (m.dma_setup > 0)
	{
		// The staged transfer goes live one M-cycle after the $FF46 write;
		// an already-running transfer keeps copying during that window.
		if (--m.dma_setup == 0)
		{
			if (m.ppu) PpuBreakLine(*m.ppu, m);
			m.dma_active = true;
			m.dma_index  = 0;
			if (m.ppu) { m.dma_start_dot = m.ppu->dot_time; m.dma_end_dot = 0; }
			m.dma_src    = m.dma_src_next;
			if (m.ppu)
				std::memcpy(m.dma_oam_old, m.ppu->oam, sizeof m.dma_oam_old);
		}
	}
	if (m.dma_active)
	{
		if (m.ppu) PpuBreakLine(*m.ppu, m);
		if (m.dma_index >= 0xA0)
		{
			m.dma_active = false;
			if (m.ppu) m.dma_end_dot = m.ppu->dot_time;
			return;
		}
		if (hij)
		{
			// The VRAM DMA owns the bus: its byte lands at its own low address.
			const uint16_t a = static_cast<uint16_t>(m.dma_hij_src + hij_i);
			const uint8_t  d = VramDmaSource(m, a, hij_i);
			const uint8_t  lo = static_cast<uint8_t>(a);
			if (lo < 0xA0) { if (m.ppu) m.ppu->oam[lo] = d; }
			else if (m.cgb_hw) m.oam_ext[(lo & 0xE7) - 0xA0] = d;
			m.dma_bus_byte = d;
			++m.dma_index;
			return;
		}
		const uint8_t b = DmaReadByte(m, static_cast<uint16_t>(m.dma_src + m.dma_index));
		m.dma_bus_byte  = b;
		if (m.ppu) m.ppu->oam[m.dma_index] = b;
		++m.dma_index;
		// The bus stays claimed through the last byte's M-cycle; the
		// head-of-tick check above releases it one cycle later
		// (mooneye oam_dma_timing wants the +161 cycle still blocked).
	}
}

// Hand a Cart::speaker_request to the APU.
static void SpeakerRequest(Memory &m, uint8_t req)
{
	if (!m.apu || !m.cart) return;
	if (req == kSpeakerStop)        ApuSpeakerStop(*m.apu);
	else if (req == kSpeakerMelody) ApuSpeakerStartMelody(*m.apu, &m.cart->huc3_ram[0x78 - 0x20]);
	else                            ApuSpeakerStart(*m.apu, static_cast<uint8_t>(req - 1));
}

// rt dots pass on the cartridge's clock chip.
static inline void CartClock(Memory &m, int32_t rt)
{
	if (!m.cart || !MbcHasClock(m.cart->mbc)) return;
	if (m.cart->mbc.type == MbcType::HuC3)
	{
		// A minute on: an alarm slot due now sounds the cart's speaker.
		const uint16_t minute = MbcHuc3Minutes(m.cart->mbc);
		MbcTickRtc(m.cart->mbc, rt);
		if (m.apu && MbcHuc3Minutes(m.cart->mbc) != minute)
			if (const uint8_t due = MbcHuc3AlarmDue(*m.cart))
				SpeakerRequest(m, due);
	}
	else if (m.cart->mbc.type == MbcType::TAMA5)
	{
		// A minute on: the last minute's chirp ends, an entry due now starts one.
		const uint8_t minute = MbcTama6Reg(m.cart->mbc, 0x2);
		MbcTickRtc(m.cart->mbc, rt);
		if (m.apu && MbcTama6Reg(m.cart->mbc, 0x2) != minute)
		{
			ApuSpeakerStop(*m.apu);
			if (const uint8_t pattern = MbcTama6AlarmDue(*m.cart))
			{
				uint8_t prog[24];   // the chip's two RAM pages hold the patterns
				std::memcpy(prog, m.cart->tama6_pages[1], 12);
				std::memcpy(prog + 12, m.cart->tama6_pages[2], 12);
				ApuSpeakerStartTama(*m.apu, pattern, prog);
			}
		}
	}
	else
		MbcTickRtc(m.cart->mbc, rt);
}

// Nothing staged, running or owed: DmaTickM would return without touching anything.
static inline bool DmaIdle(const Memory &m)
{
	return !m.dma_active && m.dma_setup <= 0 && !m.dma_skip && m.dma_hij_left <= 0 && !m.dma_grace;
}

static int32_t MemFreeRun(const Memory &m)
{
	if (!m.ppu || !m.apu || !m.timer || m.late_dots >= 0 || m.apu_credit || m.serial_bits ||
	    m.serial_guard || m.apu_div_fresh || !DmaIdle(m) || (m.cpu && m.cpu->stopped) ||
	    (m.serial && !SerialIdle(*m.serial)))
		return 0;
	return TimerQuiet(*m.timer, m);
}

static inline void MemPassClocks(Memory &m, int32_t tcycles, int32_t rt)
{
	m.free_run -= tcycles;
	m.timer->div_counter = static_cast<uint16_t>(m.timer->div_counter + tcycles);
	if (m.serial) SerialPassIdle(*m.serial, tcycles, m.double_speed);
	if (m.ppu->quiet >= rt) PpuPassQuiet(*m.ppu, rt);
	else                    PpuStep(*m.ppu, m, rt);
	ApuStep(*m.apu, rt);
	CartClock(m, rt);
}

int64_t MemSleep(Memory &m, int64_t max_dots)
{
	if (m.hdma_req_at || m.hdma_req || m.dma_stall > 0 || m.halt_rewind || !m.ppu || !m.apu) return 0;
	const int32_t rt = m.double_speed ? 2 : 4;
	int64_t n = (max_dots + rt - 1) / rt;
	if (m.free_run / 4 < n)     n = m.free_run / 4;
	if (m.ppu->quiet / rt < n)  n = m.ppu->quiet / rt;
	if (n <= 0) return 0;
	const int32_t cycles = static_cast<int32_t>(n) * 4, dots = static_cast<int32_t>(n) * rt;
	m.free_run -= cycles;
	m.timer->div_counter = static_cast<uint16_t>(m.timer->div_counter + cycles);
	if (m.serial) SerialPassIdle(*m.serial, cycles, m.double_speed);
	PpuPassQuiet(*m.ppu, dots);
	if (m.apu->lag_q != rt) ApuStepSlow(*m.apu, rt), m.apu->lag += dots - rt;
	else                    m.apu->lag += dots;
	CartClock(m, dots);
	return cycles;
}

void MemTick(Memory &m, int32_t tcycles, bool tick_dma)
{
	if (tcycles == 4 && m.free_run >= 4)
	{
		MemPassClocks(m, 4, m.double_speed ? 2 : 4);
		return;
	}
	m.free_run = 0;

	// A write deferred into this cycle lands after its dots; the rest of
	// the cycle then runs with the new value in place.
	if (m.late_dots >= 0 && tcycles > 0)
	{
		const int32_t first = m.late_dots;
		m.late_dots = -1;
		if (first > 0 && first < tcycles)
		{
			const int32_t td = m.late_td;
			m.late_td = 0;
			if (td > 0 && td <= first && m.ppu && m.late_addr == 0xFF40)
			{
				// LCDC.4 reaches the tile fetch ahead of the rest of the write.
				if (first > td) MemTick(m, first - td, tick_dma);
				PpuTouch(*m.ppu, m);
				m.ppu->td_val = m.late_value;
				m.ppu->td_on  = true;
				MemTick(m, td, first > td ? false : tick_dma);
			}
			else
			MemTick(m, first, tick_dma);
			MemWrite(m, m.late_addr, m.late_value);
			m.cram_gate = -1;
			MemTick(m, tcycles - first, false);
			return;
		}
		if (first <= 0) { MemWrite(m, m.late_addr, m.late_value); m.cram_gate = -1; }
		else            m.late_dots = static_cast<int8_t>(first - tcycles);
	}

	// STOP halts the oscillator: DIV/TIMA and OAM DMA freeze; the APU
	// freezes too on DMG (it keeps running on CGB hardware).
	const bool stopped = m.cpu && m.cpu->stopped;

	if (!stopped && m.timer) TimerStep(*m.timer, m, tcycles);
	// The link cable shares the timer's clock domain (DIV doubles in double speed).
	if (m.serial) SerialStep(*m.serial, m, tcycles);

	// One DMA byte per 4 CPU T-cycles (a split write cycle ticks DMA only
	// in its first half so the engine still sees whole M-cycles).
	if (!stopped && tick_dma && !DmaIdle(m))
		for (int32_t t = 0; t < tcycles; t += 4)
			DmaTickM(m);

	int32_t rt = tcycles;
	if (m.double_speed)
	{
		const int32_t acc = m.ds_tick_rem + tcycles;
		rt            = acc >> 1;
		m.ds_tick_rem = static_cast<uint8_t>(acc & 1);
	}
	if (rt > 0)
	{
		if (m.ppu) PpuStep(*m.ppu, m, rt);
		int32_t art = rt;
		if (m.apu_credit)
		{
			const int32_t c = art < m.apu_credit ? art : m.apu_credit;
			art -= c;
			m.apu_credit = static_cast<uint8_t>(m.apu_credit - c);
		}
		if (art > 0 && m.apu && !(stopped && !m.cgb_hw)) ApuStep(*m.apu, art);
		CartClock(m, rt);
	}
	m.free_run = MemFreeRun(m);
}


uint8_t MemRead(Memory &m, uint16_t addr)
{
	// OAM DMA bus conflict: a CPU read on the transfer's bus sees the OAM
	// byte being written (OAM itself reads $FF, handled below).
	if (DmaConflict(m, addr))
	{
		const DmaSrc src = DmaSrcOf(m);
		if (m.cgb_hw && addr >= 0xC000 && src != DmaSrc::Wram)
			return DmaWramCell(m, addr);
		uint8_t &cell = m.ppu->oam[m.dma_index - 1];
		const uint8_t r = cell;
		if (m.cgb_hw && src == DmaSrc::Vram) cell = 0;
		return r;
	}
	// Boot ROM overlay. A CGB boot ROM also covers 0x0200-0x08FF; the gap at
	// 0x0100-0x01FF stays cart ROM, which is where it reads the header from.
	if (m.boot_rom_enabled &&
	    (addr < 0x0100 || (addr >= 0x0200 && addr < m.boot_rom_size)))
	{
		return m.boot_rom[addr];
	}
	// While the boot ROM is mapped, a Sachen cart's mapper supplies the Nintendo
	// logo at 0x0104-0x0133 so the DMG/SGB boot logo check passes — what the
	// hardware does (logo-less single-game carts store none). Gated on
	// boot_rom_enabled, so once the boot hands off the running game reads its
	// real address-swapped header and the cart's own self-check still matches.
	if (m.boot_rom_enabled && m.cart)
	{
		uint8_t logo;
		if (SachenBootLogoByte(*m.cart, addr, logo)) return logo;
		// Rocket carts feed the logo morph only to a CGB boot (size > 256);
		// a DMG boot reads the raw Rocket logo and fails, as on hardware.
		if (m.boot_rom_size > 0x100 &&
		    RocketBootLogoByte(*m.cart, addr, logo)) return logo;
	}
	if (addr < 0x8000)
	{
		return m.cart ? MbcRead(m.cart->mbc, m.cart->rom, m.cart->sram, addr, m.cart->mbc1_multicart, &m.cart->unl) : 0xFF;
	}
	if (addr < 0xA000)
	{
		if (!m.ppu || VramBlocked(m)) return 0xFF;
		return m.ppu->vram[(addr - 0x8000) + VramBankBase(m)];
	}
	if (addr < 0xC000)
	{
		if (IrCartSelected(m)) return IrReadCart(m);
		return m.cart ? MbcRead(m.cart->mbc, m.cart->rom, m.cart->sram, addr, m.cart->mbc1_multicart, &m.cart->unl) : 0xFF;
	}
	if (addr < 0xD000)
	{
		return m.wram[addr - 0xC000];
	}
	if (addr < 0xE000)
	{
		return m.wram[WramBankBase(m) + (addr - 0xD000)];
	}
	if (addr < 0xF000)
	{
		return m.wram[addr - 0xE000];  // Echo of C000-CFFF
	}
	if (addr < 0xFE00)
	{
		return m.wram[WramBankBase(m) + (addr - 0xF000)];  // Echo of D000-DDFF
	}
	if (addr < 0xFF00)
	{
		if (!m.dma_active && AccessedOamRow(m) >= 0)
		{
			OamBugReadCorrupt(m);
			return 0xFF;
		}
		if (m.dma_active || OamBlocked(m)) return 0xFF;
		if (addr >= 0xFEA0)                // DMG reads 0; CGB has RAM here
			return m.cgb_hw ? m.oam_ext[((addr - 0xFE00) & 0xE7) - 0xA0] : 0x00;
		return m.ppu ? m.ppu->oam[addr - 0xFE00] : 0xFF;
	}
	if (addr < 0xFF80)
	{
		return ReadIO(m, addr);
	}
	if (addr < 0xFFFF)
	{
		return m.hram[addr - 0xFF80];
	}
	return m.ie;
}

void MemWrite(Memory &m, uint16_t addr, uint8_t value)
{
	// OAM DMA bus conflict: a CPU write on the transfer's bus lands in the
	// OAM byte being written instead of at its address.
	if (DmaConflict(m, addr))
	{
		static ACID_CONST int mbcw = AcidKnob("ACID_DMAMBC", 0);
		const DmaSrc src = DmaSrcOf(m);
		uint8_t &cell = m.ppu->oam[m.dma_index - 1];
		if (!m.cgb_hw)
			cell = (src == DmaSrc::Wram) ? static_cast<uint8_t>(cell & value) : value;
		else if (addr < 0xC000)
			cell = (src == DmaSrc::Vram) ? 0 : value;
		else if (src != DmaSrc::Wram)
			DmaWramCell(m, addr) = value;
		if (!(mbcw && addr < 0x8000))
			return;
	}
	if (addr < 0x8000)
	{
		if (m.cart)
		{
			if (m.cart->mbc5_rumble && (addr & 0xE000) == 0x4000 && m.ppu)
				CartRumbleWrite(*m.cart, value, m.ppu->t_cycles);
			MbcWrite(*m.cart, addr, value);
		}
		return;
	}
	if (m.cart && m.cart->mbc.type == MbcType::SachenMMC1)
	{
		MbcNotifyHighWrite(m.cart->mbc, addr, value);
	}
	if (addr < 0xA000)
	{
		if (m.ppu)
		{
			if (VramBlocked(m, true)) return;
			const uint32_t at = (addr - 0x8000) + VramBankBase(m);
			PpuVramTouch(*m.ppu, m, at);
			m.ppu->vram[at] = value;
			m.ppu->vram_writes++;
		}
		return;
	}
	if (addr < 0xC000)
	{
		if (IrCartSelected(m)) IrWriteCart(m, value);
		else if (m.cart)
		{
			MbcWrite(*m.cart, addr, value);
			if (m.cart->speaker_request)   // a HuC3 tone sounds (or a chirp stops) right away
			{
				SpeakerRequest(m, m.cart->speaker_request);
				m.cart->speaker_request = 0;
			}
		}
		return;
	}
	if (addr < 0xD000)
	{
		m.wram[addr - 0xC000] = value;
		return;
	}
	if (addr < 0xE000)
	{
		m.wram[WramBankBase(m) + (addr - 0xD000)] = value;
		return;
	}
	if (addr < 0xF000)
	{
		m.wram[addr - 0xE000] = value;
		return;
	}
	if (addr < 0xFE00)
	{
		m.wram[WramBankBase(m) + (addr - 0xF000)] = value;
		return;
	}
	if (addr < 0xFF00)
	{
		if (!m.dma_active && AccessedOamRow(m) >= 0)
		{
			// The scan's row reads finish a few dots before mode 2 ends; a
			// store landing after that goes through normally.
			static ACID_CONST int kw = AcidKnob("ACID_KW", 76);
			if (BugClk(m) < kw)
			{
				OamBugWriteCorrupt(m);
				return;
			}
		}
		if (m.dma_active) return;        // OAM writes lost during OAM DMA
		if (!m.ppu || OamWriteBlocked(m)) return;
		if (addr >= 0xFEA0)
		{
			if (m.cgb_hw) m.oam_ext[((addr - 0xFE00) & 0xE7) - 0xA0] = value;
			return;
		}
		PpuBreakLine(*m.ppu, m);
		m.ppu->oam[addr - 0xFE00] = value;
		return;
	}
	if (addr < 0xFF80)
	{
		WriteIO(m, addr, value);
		return;
	}
	if (addr < 0xFFFF)
	{
		m.hram[addr - 0xFF80] = value;
		return;
	}
	m.ie = value;
}

uint16_t MemRead16(Memory &m, uint16_t addr)
{
	uint16_t lo = MemRead(m, addr);
	uint16_t hi = MemRead(m, static_cast<uint16_t>(addr + 1));
	return static_cast<uint16_t>(lo | (hi << 8));
}

void MemWrite16(Memory &m, uint16_t addr, uint16_t value)
{
	MemWrite(m, addr,                              static_cast<uint8_t>(value & 0xFF));
	MemWrite(m, static_cast<uint16_t>(addr + 1),  static_cast<uint8_t>((value >> 8) & 0xFF));
}

// ---------------------------------------------------------------------------
// I/O register dispatch
// ---------------------------------------------------------------------------

static uint8_t ReadIO(Memory &m, uint16_t addr)
{
	switch (addr)
	{
		case 0xFF00: return m.joypad ? JoypadRead(*m.joypad) : 0xFF;
		case 0xFF01: return m.serial_data;
		case 0xFF02:
			return m.serial ? SerialReadSC(*m.serial, m)
			                : static_cast<uint8_t>((m.serial_control & 0x81) | 0x7E);
		case 0xFF04: case 0xFF05: case 0xFF06: case 0xFF07:
			return m.timer ? TimerRead(*m.timer, addr) : 0xFF;
		case 0xFF0F: return static_cast<uint8_t>(m.if_ | 0xE0);
		case 0xFF46: return m.dma_last;
		case 0xFF4C:
			return (m.ppu && m.ppu->cgb) ? m.key0 : 0xFF;
		case 0xFF4D:
			return (m.ppu && m.ppu->cgb)
				? static_cast<uint8_t>((m.double_speed ? 0x80 : 0x00) |
				                       (m.key1_armed   ? 0x01 : 0x00) | 0x7E)
				: 0xFF;
		case 0xFF4F:
			return (m.ppu && m.ppu->cgb) ? static_cast<uint8_t>(m.ppu->vbk | 0xFE) : 0xFF;
		case 0xFF55:
			return (m.ppu && m.ppu->cgb) ? m.hdma5 : 0xFF;
		case 0xFF68:
			return (m.ppu && m.ppu->cgb) ? static_cast<uint8_t>(m.ppu->bcps | 0x40) : 0xFF;
		case 0xFF69:
			if (m.ppu && m.ppu->cgb && CgbAccessRules(m) && MemCgbCramBlocked(m)) return 0xFF;
			return (m.ppu && m.ppu->cgb) ? m.ppu->bg_pal[m.ppu->bcps & 0x3F] : 0xFF;
		case 0xFF6A:
			return (m.ppu && m.ppu->cgb) ? static_cast<uint8_t>(m.ppu->ocps | 0x40) : 0xFF;
		case 0xFF6B:
			if (m.ppu && m.ppu->cgb && CgbAccessRules(m) && MemCgbCramBlocked(m)) return 0xFF;
			return (m.ppu && m.ppu->cgb) ? m.ppu->obj_pal[m.ppu->ocps & 0x3F] : 0xFF;
		case 0xFF56:
			return (m.ppu && m.ppu->cgb) ? IrReadRP(m) : 0xFF;
		case 0xFF70:
			return (m.ppu && m.ppu->cgb) ? static_cast<uint8_t>(m.svbk | 0xF8) : 0xFF;
		case 0xFF72:
			return (m.ppu && m.ppu->cgb) ? m.ff72 : 0xFF;
		case 0xFF73:
			return (m.ppu && m.ppu->cgb) ? m.ff73 : 0xFF;
		case 0xFF74:
			return (m.ppu && m.ppu->cgb) ? m.ff74 : 0xFF;
		case 0xFF75:
			return (m.ppu && m.ppu->cgb) ? static_cast<uint8_t>(m.ff75 | 0x8F) : 0xFF;
		case 0xFF76:
			return (m.ppu && m.ppu->cgb && m.apu) ? (ApuSettle(*m.apu), ApuReadPcm12(*m.apu)) : 0xFF;
		case 0xFF77:
			return (m.ppu && m.ppu->cgb && m.apu) ? (ApuSettle(*m.apu), ApuReadPcm34(*m.apu)) : 0xFF;
	}
	if (addr >= 0xFF10 && addr <= 0xFF3F)
	{
		return m.apu ? ApuRead(*m.apu, addr, m.ppu && m.ppu->cgb) : 0xFF;
	}
	if (addr >= 0xFF40 && addr <= 0xFF4B)
	{
		return m.ppu ? PpuReadReg(*m.ppu, addr) : 0xFF;
	}
	return 0xFF;
}

static void WriteIO(Memory &m, uint16_t addr, uint8_t value)
{
	m.free_run = 0;
	switch (addr)
	{
		case 0xFF00:
			if (m.joypad) JoypadWrite(*m.joypad, value);
			// Feed this core's own SGB command-packet sniffer. Benign when
			// SGB mode inactive.
			S9xSGBOnJoyserWriteCore(m.sgb_owner, value);
			if (m.joypad) JoypadLineEdges(*m.joypad, m);   // after any rotation step
			return;
		case 0xFF01:
			if (m.serial) SerialWriteSB(*m.serial, m, value);
			else          m.serial_data = value;
			return;
		case 0xFF02:
			// gb_serial.cpp owns what a start bit means: unlinked it keeps
			// the original instant-completion stub, linked it clocks eight
			// real bit periods and swaps a byte with the peer.
			if (m.serial) SerialWriteSC(*m.serial, m, value);
			else          m.serial_control = value;
			return;
		case 0xFF04: case 0xFF05: case 0xFF06: case 0xFF07:
			if (m.timer) TimerWrite(*m.timer, m, addr, value);
			return;
		case 0xFF0F:
			m.if_ = static_cast<uint8_t>((value & 0x1F) | 0xE0);
			return;
		case 0xFF46:
		{
			m.dma_last = value;
			// The new page drives the bus at once, even for the byte a
			// running transfer still copies before the restart.
			const uint16_t src = static_cast<uint16_t>(value << 8);
			m.dma_src_next = src;
			m.dma_src      = src;
			// Goes live after one free M-cycle (DmaTickM counts this down);
			// a transfer already running keeps copying until then.
			m.dma_setup = 2; /*DMASETUP*/
			return;
		}
		case 0xFF50:
			// Boot-ROM disable: writing any non-zero value (canonically 0x01)
			// latches off the boot overlay so the cart bytes at 0x0000-0x00FF
			// become visible. Real hardware: bit 0 disables, can't be re-enabled.
			if (value != 0)
			{
				m.boot_rom_enabled = false;
				if (m.cart && m.cart->sachen_runs_raw) m.cart->mbc.sachen_locked = false;
			}
			return;
		case 0xFF4C:
			// KEY0: only the boot ROM may pick the CPU mode; bit 2 flips the
			// renderer to DMG-through-palette-0 compat the way hardware does.
			if (m.ppu && m.ppu->cgb && m.boot_rom_enabled)
			{
				PpuTouch(*m.ppu, m);
				m.key0 = value;
				m.ppu->dmg_compat = (value & 0x04) != 0;
			}
			return;
		case 0xFF4D:
			if (m.ppu && m.ppu->cgb) m.key1_armed = (value & 0x01) != 0;
			return;
		case 0xFF4F:
			if (m.ppu && m.ppu->cgb) m.ppu->vbk = value & 0x01;
			return;
		case 0xFF51: if (m.ppu && m.ppu->cgb) { m.hdma1 = value; HdmaSyncAddr(m); } return;
		case 0xFF52: if (m.ppu && m.ppu->cgb) { m.hdma2 = value; HdmaSyncAddr(m); } return;
		case 0xFF53: if (m.ppu && m.ppu->cgb) { m.hdma3 = value; HdmaSyncAddr(m); } return;
		case 0xFF54: if (m.ppu && m.ppu->cgb) { m.hdma4 = value; HdmaSyncAddr(m); } return;
		case 0xFF55: if (m.ppu && m.ppu->cgb) HdmaTrigger(m, value); return;
		case 0xFF56: if (m.ppu && m.ppu->cgb) IrWriteRP(m, value); return;
		case 0xFF68: if (m.ppu && m.ppu->cgb) m.ppu->bcps = value; return;
		case 0xFF69: if (m.ppu && m.ppu->cgb) { PpuPaletteTouch(*m.ppu, m); CgbWritePalette(m.ppu->bg_pal, m.ppu->bcps, value, !CramBlocked(m)); m.ppu->cgb_pal_written = true; } return;
		case 0xFF6A: if (m.ppu && m.ppu->cgb) m.ppu->ocps = value; return;
		case 0xFF6B: if (m.ppu && m.ppu->cgb) { PpuPaletteTouch(*m.ppu, m); CgbWritePalette(m.ppu->obj_pal, m.ppu->ocps, value, !CramBlocked(m)); m.ppu->cgb_pal_written = true; } return;
		case 0xFF70: if (m.ppu && m.ppu->cgb) m.svbk = value & 0x07; return;
		case 0xFF72: if (m.ppu && m.ppu->cgb) m.ff72 = value; return;
		case 0xFF73: if (m.ppu && m.ppu->cgb) m.ff73 = value; return;
		case 0xFF74: if (m.ppu && m.ppu->cgb) m.ff74 = value; return;
		case 0xFF75: if (m.ppu && m.ppu->cgb) m.ff75 = static_cast<uint8_t>(value & 0x70); return;
	}
	if (addr >= 0xFF10 && addr <= 0xFF3F)
	{
		if (m.apu)
		{
			const bool was_on = m.apu->master_enabled;
			ApuSettle(*m.apu);   // owed cycles may hold a delayed CH4 start: it needs its own trig_dist
			m.apu->trig_dist = m.timer ? TimerApuStepDist(*m.timer, m) : 0xFFFF;
			ApuWrite(*m.apu, addr, value, m.ppu && m.ppu->cgb,
		                    m.timer ? m.timer->div_counter : 0, m.double_speed);
			// Power-on re-aligns the frame sequencer with DIV.
			if (!was_on && m.apu->master_enabled) m.apu_div_lag = 0;
		}
		return;
	}
	if (addr >= 0xFF40 && addr <= 0xFF4B)
	{
		if (m.ppu) PpuWriteReg(*m.ppu, m, addr, value);
		return;
	}
	// Remaining I/O addresses (CGB regs, etc.) are ignored.
}

// The CPU is held while a VRAM DMA moves its blocks: 8 M-cycles a block
// (16 in double speed) after a setup M-cycle. The bytes land at once here;
// only the hold is timed.
static void HdmaStall(Memory &m, uint32_t blocks)
{
	static ACID_CONST int ovh = AcidKnob("ACID_DMAOVH", 4);
	static ACID_CONST int ovh_ds = AcidKnob("ACID_DMAOVH_DS", 8);
	const int32_t per_block = m.double_speed ? 64 : 32;
	m.dma_stall += static_cast<int32_t>(blocks) * per_block + (m.double_speed ? ovh_ds : ovh);
}

// A VRAM DMA cannot read VRAM or $E000-$FFFF: it gets whatever is left on
// the cartridge bus - the opcode fetched just before it, which has decayed
// to $FF by the time the first byte moves except in double speed (Gambatte
// hwtests dma/dma_*_read).
static uint8_t VramDmaSource(Memory &m, uint16_t addr, uint32_t index)
{
	static ACID_CONST int on = AcidKnob("ACID_HDMAX", 0);
	if (on && m.cgb_hw && ((addr >= 0x8000 && addr < 0xA000) || addr >= 0xE000))
	{
		if (m.double_speed && index < 2 && m.cpu && m.cart)
			return MbcRead(m.cart->mbc, m.cart->rom, m.cart->sram, m.cpu->r.pc,
			               m.cart->mbc1_multicart, &m.cart->unl);
		return 0xFF;
	}
	return MemRead(m, addr);
}

static void DoGdma(Memory &m, uint16_t src, uint16_t dst, uint16_t blocks)
{
	const uint32_t n = static_cast<uint32_t>(blocks) * 0x10u;
	MemPrefetch(m);
	if (DmaCpuRules(m) && (m.dma_active || m.dma_setup > 0))
	{
		static ACID_CONST int hijw = AcidKnob("ACID_DMAHIJW", 1);
		m.dma_hij_left = static_cast<int32_t>(n) / (m.double_speed ? 1 : 2);
		m.dma_hij_src  = src;
		m.dma_hij_i    = 0;
		m.dma_hij_wait = static_cast<uint8_t>(hijw);
	}
	HdmaStall(m, blocks);
	m.dma_vram_bypass = true;
	for (uint32_t i = 0; i < n; ++i)
	{
		const uint8_t b = VramDmaSource(m, static_cast<uint16_t>(src + i), i);
		MemWrite(m, static_cast<uint16_t>(0x8000 + ((dst + i) & 0x1FFF)), b);
	}
	m.dma_vram_bypass = false;
}

// In double speed a 2 MHz step falls on the cycle's first edge, ahead of the
// CPU's register access (Gambatte hwtests sound/*_ds_*, speedchange/).
void MemApuPre(Memory &m)
{
	static ACID_CONST int pre0 = AcidKnob("ACID_APUPRE", 0);        // double speed, phase 0
	static ACID_CONST int pre1 = AcidKnob("ACID_APUPRE1", pre0);    // double speed, phase 1
	static ACID_CONST int pres1 = AcidKnob("ACID_APUPRE_S1", 0);     // single speed, phase 1
	const int pre = m.double_speed ? (m.apu_phase ? pre1 : pre0) : (m.apu_phase ? pres1 : 0);
	if (pre <= 0 || !m.apu || m.apu_credit) return;
	m.free_run = 0;
	ApuStep(*m.apu, pre);
	m.apu_credit = static_cast<uint8_t>(pre);
}

void MemApuSpeedSlip(Memory &m, bool up)
{
	static ACID_CONST int slip_up = AcidKnob("ACID_APUUP", 0);
	static ACID_CONST int slip_dn = AcidKnob("ACID_APUDN", 0);
	const int n = up ? slip_up : slip_dn;
	m.free_run = 0;
	if (n > 0 && m.apu) ApuStep(*m.apu, n);
	if (!up) m.apu_phase ^= 1;
	if (up && m.apu) m.apu_div_lag = m.apu->apu_tick_parity ? 1 : 0;
}

static bool PrefetchRules(const Memory &m)
{
	static ACID_CONST int on = AcidKnob("ACID_HALTP", 0);
	return on != 0 && m.cgb_hw;
}

void MemPrefetch(Memory &m)
{
	if (!PrefetchRules(m) || m.pf_valid || !m.cpu) return;
	m.pf_op    = MemRead(m, m.cpu->r.pc);
	m.pf_valid = true;
}

static void HdmaTransferBlock(Memory &m)
{
	m.free_run = 0;
	MemPrefetch(m);
	// A request raised while the block moves is lost.
	static ACID_CONST int busy = AcidKnob("ACID_HDBUSY", 0);
	if (m.ppu && busy) m.hdma_busy_until = m.ppu->dot_time + busy;
	if (DmaCpuRules(m) && (m.dma_active || m.dma_setup > 0) && !m.dma_hold)
	{
		static ACID_CONST int hij0 = AcidKnob("ACID_DMAHIJ0", 0);
		m.dma_hij_i = static_cast<uint32_t>(hij0);
		static ACID_CONST int hijw = AcidKnob("ACID_DMAHIJW", 1);
		m.dma_hij_left = m.double_speed ? 16 : 8;
		m.dma_hij_src  = m.hdma_src;
		m.dma_hij_wait = static_cast<uint8_t>(hijw);
	}
	HdmaStall(m, 1);
	m.dma_vram_bypass = true;
	for (uint32_t i = 0; i < 0x10; ++i)
	{
		const uint8_t b = VramDmaSource(m, static_cast<uint16_t>(m.hdma_src + i), i);
		MemWrite(m, static_cast<uint16_t>(0x8000 + ((m.hdma_dst + i) & 0x1FFF)), b);
	}
	m.dma_vram_bypass = false;
	m.hdma_src = static_cast<uint16_t>(m.hdma_src + 0x10);
	m.hdma_dst = static_cast<uint16_t>(m.hdma_dst + 0x10);
	m.hdma1 = static_cast<uint8_t>(m.hdma_src >> 8);
	m.hdma2 = static_cast<uint8_t>(m.hdma_src & 0xF0);
	m.hdma3 = static_cast<uint8_t>(m.hdma_dst >> 8);
	m.hdma4 = static_cast<uint8_t>(m.hdma_dst & 0xF0);
	--m.hdma_len;
	if (m.hdma_len == 0)
	{
		m.hdma_active = false;
		m.hdma5       = 0xFF;
	}
	else
	{
		m.hdma5 = static_cast<uint8_t>(((m.hdma_len - 1) & 0x7F) | (m.hdma_active ? 0 : 0x80));
	}
}

static bool HdmaRules(const Memory &m)
{
	static ACID_CONST int on = AcidKnob("ACID_HDMAX", 0);
	return on != 0 && m.cgb_hw;
}

// From the line's mode-0 time until just before the next line starts.
static bool HdmaPeriod(const Memory &m)
{
	const Ppu &p = *m.ppu;
	if (!(p.lcdc & 0x80)) return false;
	switch (p.mode)
	{
	case PpuMode::HBlank:  return p.mode_clock >= 2 + (p.lcdon_line ? 4 : 0);
	case PpuMode::OamScan: return p.ly != 0 && !p.lcdon_first && p.mode_clock <= 2;
	case PpuMode::VBlank:  return p.ly == GB_SCREEN_HEIGHT && p.mode_clock <= 2;
	default:               return false;
	}
}

static void HdmaTransferBlock(Memory &m);

void MemHdmaStep(Memory &m, bool halted)
{
	if (!HdmaRules(m) || !m.ppu) return;
	if (m.hdma_req_at && m.ppu->dot_time >= m.hdma_req_at)
	{
		const bool lost = m.hdma_req_at <= m.hdma_busy_until;
		m.hdma_req_at = 0;
		if (m.hdma_active && !halted && !lost) m.hdma_req = 1;
	}
	if (m.hdma_req && !halted)
	{
		m.hdma_req = 0;
		HdmaTransferBlock(m);
	}
}

void MemHdmaHalt(Memory &m, bool prefetch)
{
	if (!HdmaRules(m) || !m.ppu) return;
	if (m.hdma_req_at && m.ppu->dot_time >= m.hdma_req_at)
	{
		m.hdma_req_at = 0;
		if (m.hdma_active) m.hdma_req = 1;
	}
	m.halt_hdma = m.hdma_req ? 2 : (m.hdma_active && HdmaPeriod(m)) ? 1 : 0;
	// HALT has already fetched the next opcode when a request is pending.
	if (m.hdma_req && prefetch) MemPrefetch(m);
	m.hdma_req  = 0;
}

// The speed switch caught a pending request while speeding up: the block
// moves at once, inside the stall, and that ends the transfer (HDMA5 bit 7).
void MemHdmaStopBlock(Memory &m)
{
	if (!HdmaRules(m) || !m.ppu || m.halt_hdma != 2) return;
	m.halt_hdma = 1;
	const auto hold = m.dma_stall;
	const auto len  = m.hdma_len;
	const uint8_t h5 = m.hdma5;
	HdmaTransferBlock(m);
	m.dma_stall   = hold;              // the CPU is stalled anyway
	m.hdma_active = false;
	m.hdma_len    = len;               // the length is not counted down
	m.hdma5       = static_cast<uint8_t>(h5 | 0x80);
}

void MemHdmaUnhalt(Memory &m, bool from_stop)
{
	if (!HdmaRules(m) || !m.ppu) return;
	const bool late = m.halt_hdma == 2;
	// A request that came due before the wake was lost to the HALT.
	static ACID_CONST int uhd = AcidKnob("ACID_UHDROP", 0);
	if (uhd && m.hdma_req_at && m.ppu->dot_time - (uhd - 1) >= m.hdma_req_at)
		m.hdma_req_at = 0;
	if ((m.hdma_active && HdmaPeriod(m) && m.halt_hdma == 0) || late)
		m.hdma_req = 1;
	m.halt_hdma = 0;
	MemHdmaStep(m, false);
	// A request caught by the HALT itself runs one cycle sooner, and the
	// opcode after the HALT had been fetched without advancing PC.
	if (late && m.dma_stall >= 4) m.dma_stall -= 4;
	static ACID_CONST int haltp = AcidKnob("ACID_HALTP", 0);
	if (late && haltp && !from_stop) m.halt_rewind = 2;
}

static void HdmaTrigger(Memory &m, uint8_t value)
{
	const uint16_t src    = static_cast<uint16_t>(((m.hdma1 << 8) | m.hdma2) & 0xFFF0);
	const uint16_t dst    = static_cast<uint16_t>(((m.hdma3 << 8) | m.hdma4) & 0x1FF0);
	const uint16_t blocks = static_cast<uint16_t>((value & 0x7F) + 1);

	// Every HDMA5 write reloads the step counter — including the pause
	// write, whose low bits + 1 become the new remaining count (SameBoy;
	// samesuite hdma_mode0/hdma_lcd_off read $80 after pausing with $00).
	if (value & 0x80)
	{
		m.hdma_src    = src;
		m.hdma_dst    = dst;
		m.hdma_len    = blocks;
		m.hdma_active = true;
		m.hdma5       = static_cast<uint8_t>(value & 0x7F);
		if (m.ppu && !(m.ppu->lcdc & 0x80))
		{
			HdmaTransferBlock(m);
		}
		else if (HdmaRules(m))
		{
			if (m.ppu && HdmaPeriod(m)) m.hdma_req = 1;
		}
		else if (m.ppu && m.ppu->mode == PpuMode::HBlank &&
		         !m.hdma_hblank_latch)
		{
			HdmaTransferBlock(m);
			m.hdma_hblank_latch = true;
		}
	}
	else if (m.hdma_active)
	{
		// A request raised before this write's cycle began still runs.
		if (HdmaRules(m) && m.ppu)
		{
			const int cyc = m.double_speed ? 2 : 4;
			if (m.hdma_req_at && m.ppu->dot_time - cyc >= m.hdma_req_at)
				m.hdma_req = 1;
			m.hdma_req_at = 0;
		}
		m.hdma_active = false;
		m.hdma_len    = blocks;
		m.hdma5       = static_cast<uint8_t>(0x80 | ((m.hdma_len - 1) & 0x7F));
	}
	else
	{
		// ACID_DSTWRAP: the destination counter keeps all 16 bits; a transfer
		// reaching 0x10000 stops there (Gambatte hwtests dma/dma_dst_wrap_*).
		static ACID_CONST int dwrap = AcidKnob("ACID_DSTWRAP", 0);
		const uint32_t full = static_cast<uint32_t>((m.hdma3 << 8) | m.hdma4) & 0xFFF0u;
		uint16_t run = blocks;
		if (dwrap && full + blocks * 0x10u > 0x10000u) run = static_cast<uint16_t>((0x10000u - full) >> 4);
		DoGdma(m, src, dst, run);
		const uint16_t end_src = static_cast<uint16_t>(src + run * 0x10);
		const uint16_t end_dst = static_cast<uint16_t>((dwrap ? full : dst) + run * 0x10);
		m.hdma1 = static_cast<uint8_t>(end_src >> 8);
		m.hdma2 = static_cast<uint8_t>(end_src & 0xF0);
		m.hdma3 = static_cast<uint8_t>(end_dst >> 8);
		m.hdma4 = static_cast<uint8_t>(end_dst & 0xF0);
		m.hdma5 = run < blocks ? static_cast<uint8_t>(0x80 | ((blocks - run - 1) & 0x7F)) : 0xFF;
	}
}

bool MemLcdcPartial(Memory &m, uint8_t value, uint8_t *partial)
{
	if (!m.ppu || m.ppu->cgb) return false;
	const Ppu &p = *m.ppu;
	uint8_t old = p.lcdc;
	if (!(value & 0x02) && (p.om.pos == 0 || p.om.during_obj || p.tm.during_obj))
		old = static_cast<uint8_t>(old & ~0x02);
	*partial = static_cast<uint8_t>(old | (value & 0x01));
	return true;
}

void MemHdmaHBlank(Memory &m)
{
	m.hdma_hblank_latch = false;
	if (!m.hdma_active) return;
	if (HdmaRules(m) && m.ppu)
	{
		m.hdma_req_at = m.ppu->dot_time + 2 + (m.ppu->lcdon_line ? 4 : 0);
		return;
	}
	HdmaTransferBlock(m);
	m.hdma_hblank_latch = true;
}

void MemHdmaLcdOff(Memory &m)
{
	if (!m.hdma_active) return;
	HdmaTransferBlock(m);
}

} // namespace SGB
