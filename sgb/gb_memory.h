/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#ifndef _SGB_GB_MEMORY_H_
#define _SGB_GB_MEMORY_H_

#include <cstdint>

#include "gb_serial.h"

namespace SGB {

struct Cart;
struct Ppu;
struct Apu;
struct Timer;
struct Joypad;
struct CpuState;

// GB address space — flat 16-bit. All access goes through this one bus.
//   0x0000-0x3FFF  ROM bank 0
//   0x4000-0x7FFF  ROM bank N (MBC-switched)
//   0x8000-0x9FFF  VRAM
//   0xA000-0xBFFF  External RAM (cart)
//   0xC000-0xDFFF  WRAM
//   0xE000-0xFDFF  Echo RAM (mirror of C000-DDFF)
//   0xFE00-0xFE9F  OAM
//   0xFEA0-0xFEFF  Unusable
//   0xFF00-0xFF7F  I/O
//   0xFF80-0xFFFE  HRAM
//   0xFFFF         IE register
// Callback fires each time the CPU initiates a serial transfer (write
// 0x80/0x81 to 0xFF02). The byte passed is whatever was in 0xFF01 at
// the moment. Used by the test harness to capture Blargg output; P6a
// may hook it too. nullptr disables.
using SerialByteCallback = void (*)(void *user, uint8_t byte);

struct Memory
{
	Cart   *cart   = nullptr;
	Ppu    *ppu    = nullptr;
	Apu    *apu    = nullptr;
	Timer  *timer  = nullptr;
	Joypad *joypad = nullptr;
	Serial *serial = nullptr;
	// CPU clock, for PPU-register write-time reconstruction. In the per-dot
	// interleave the CPU trails the PPU by up to kMaxOpcodeTCycles, so at the
	// moment a store reaches PpuWriteReg the PPU has already rendered dots the
	// write should have affected; cpu->t_cycles gives the store's true dot.
	// Transient wiring like ppu/apu above — never serialized.
	const CpuState *cpu = nullptr;

	uint8_t wram[0x8000];
	uint8_t hram[0x7F];
	uint8_t ie;             // 0xFFFF
	uint8_t if_;            // 0xFF0F
	uint8_t serial_data;    // 0xFF01 last written byte
	uint8_t serial_control; // 0xFF02 last written; bit 7 stays set on external-clock waits
	uint8_t serial_bits = 0; // internal-clock transfer: bits left to shift (0 = idle)
	uint8_t serial_guard = 0; // ticks after arming during which edges don't clock

	// Boot ROM overlay, cleared by the first write to 0xFF50. boot_rom_size
	// picks the layout: 0x100 = DMG/SGB (0x0000-0x00FF), 0x900 = CGB (also
	// 0x0200-0x08FF, leaving the cart header at 0x0100-0x01FF visible).
	uint8_t  boot_rom[0x900];
	uint16_t boot_rom_size;
	bool     boot_rom_enabled;

	uint8_t  svbk = 1;            // 0xFF70
	bool     key1_armed   = false;
	bool     double_speed = false;
	// True only for the core wired to the SGB BIOS - the primary. A seat
	// has its own sniffers but nothing driving them from the SNES side,
	// so this is what tells it to answer for itself.
	bool     sgb_feed     = true;
	// The Emulator these $FF00 writes belong to. Each core sniffs its own
	// packets; before this they all landed on the primary's assemblers,
	// which is why seats had to be cut out of the path entirely.
	void    *sgb_owner    = nullptr;

	// CGB undocumented registers ($FF72/$FF73/$FF74 R/W, $FF75 bits 6-4).
	uint8_t  ff72 = 0, ff73 = 0, ff74 = 0, ff75 = 0;
	// KEY0 $FF4C: boot ROM CPU-mode select; bit 2 = DMG-compat. Locked at $FF50.
	uint8_t  key0 = 0;

	// RP $FF56 (gb_infrared.cpp): LED bit 0 + read enable bits 6-7, and the
	// PPU time the LED last lit, which the facing sensor fades against.
	uint8_t  rp = 0;
	int64_t  rp_lit_at = -1;
	// HuC1 cartridge infrared LED, bit 0 (gb_infrared.cpp).
	uint8_t  cart_ir = 0;

	// True when the machine is CGB hardware, including its DMG-compat
	// mode (ppu->cgb is false there). STOP display + speed-switch gates.
	bool     cgb_hw = false;

	uint8_t  hdma1 = 0, hdma2 = 0, hdma3 = 0, hdma4 = 0;  // 0xFF51-0xFF54
	uint8_t  hdma5 = 0xFF;        // 0xFF55 status
	uint16_t hdma_src = 0, hdma_dst = 0, hdma_len = 0;
	bool     hdma_active = false;
	bool     hdma_hblank_latch = false;
	// CPU T-cycles a VRAM DMA still holds the CPU for: 2 per byte plus its
	// setup, doubled in double speed (SameBoy GB_hdma_run). Cpu::Step burns it.
	int32_t  dma_stall = 0;
	// A register write that lands some T-cycles into the NEXT machine cycle
	// (SameBoy's GB_CONFLICT_WRITE_CPU shape); MemTick applies it on the way.
	uint16_t late_addr  = 0;
	uint8_t  late_value = 0;
	int8_t   late_dots  = -1;   // -1: none pending

	// Double-speed odd-cycle carry for MemTick's CPU→PPU/APU clock halving.
	// Transient (never serialized).
	uint8_t  ds_tick_rem = 0;

	// OAM DMA engine — one byte per M-cycle in the CPU clock domain, with
	// a 1-M-cycle startup delay after the $FF46 write. While a transfer
	// runs, CPU reads of OAM return $FF and reads on the bus the DMA
	// source occupies return the byte currently on the DMA bus.
	bool     dma_active   = false;  // a transfer is moving bytes
	int16_t  dma_index    = 0;      // next byte 0..159
	uint16_t dma_src      = 0;      // source base (page << 8, echo-folded)
	int8_t   dma_setup    = 0;      // M-cycles until dma_pending goes live
	uint16_t dma_src_next = 0;      // source staged by the latest $FF46 write
	uint8_t  dma_bus_byte = 0xFF;   // byte currently on the DMA bus
	uint8_t  dma_oam_old[0xA0];     // OAM content as of DMA start (scan-slot rewind)
	uint8_t  dma_last     = 0xFF;   // last byte written to $FF46; reads echo it
	// HBlank DMA request handling (CGB): a block is requested at the line's
	// mode-0 time and runs at the next instruction boundary; HALT holds
	// requests off (Gambatte hwtests dma/hdma_*).
	uint8_t  hdma_req = 0;          // a block is waiting for the boundary
	int64_t  hdma_req_at = 0;       // PPU dot_time the request appears at (0: none)
	uint8_t  halt_hdma = 0;         // at HALT: 0 outside the period, 1 inside, 2 request pending
	// Set while an access is being judged at the start of its cycle, so the
	// DMG OAM-bug row (measured at the cycle end) can add the cycle back.
	bool     acc_early = false;
	bool     serial_half = false;   // serial_bits counts half-clocks
	// The opcode after HALT was fetched without moving PC. 1: an interrupt
	// taken now returns to the HALT itself, otherwise that opcode runs twice.
	// 2: it runs twice, and the first run goes ahead of any interrupt.
	uint8_t  halt_rewind = 0;
	// Opcode fetched ahead of a VRAM DMA (or by HALT); the next fetch uses it.
	bool     pf_valid = false;
	uint8_t  pf_op = 0;
	int64_t  hdma_busy_until = 0;   // dot_time a running HBlank block swallows requests until
	// OAM DMA against the CPU and the VRAM DMA: it stands still while the CPU
	// sleeps (one last step after HALT/STOP), and a VRAM DMA moving bytes
	// drives its own data into OAM instead.
	int64_t  halt_dot = 0;           // dot_time HALT put the CPU to sleep
	uint8_t  late_td = 0;           // deferred LCDC write: T-cycles before landing its bit 4 counts from
	uint8_t  apu_credit = 0;        // dots the APU already ran ahead of this cycle
	uint8_t  apu_phase = 0;         // 2 MHz clock phase class against the CPU (flips per slow-down)
	uint8_t  apu_div_lag = 0;       // 2 MHz ticks the frame sequencer trails DIV by
	bool     apu_div_fresh = false; // DIV restarted: the lagged view has not caught up yet
	bool     dma_hold = false;      // speed-switch stall
	uint8_t  dma_grace = 0;
	bool     dma_skip = false;      // the first step after the wake is lost too
	uint8_t  dma_hij_wait = 0;      // VRAM DMA cycles before the hijack starts
	int32_t  dma_hij_left = 0;      // M-cycles of VRAM DMA still to hijack
	uint16_t dma_hij_src = 0;
	uint32_t dma_hij_i = 0;
	// PPU dot_time span of the latest OAM DMA (end = 0 while it still runs),
	// for judging each OAM-scan slot against it.
	int64_t  dma_start_dot = 0, dma_end_dot = 0;
	// PPU dot_time of the latest display interrupt (DMG HALT wake latency).
	int64_t  ppu_irq_dot = 0;
	// Colour-RAM lock as sampled at the start of a palette write cycle
	// (-1: use the live state). Transient, never serialized.
	int8_t   cram_gate = -1;
	// CGB (CPU CGB 0-D): $FEA0-$FEFF is RAM, address bits 3-4 ignored.
	uint8_t  oam_ext[0x60] = {};
	// Set while a DMA/HDMA block moves bytes, so its own reads and writes
	// bypass the CPU-visible VRAM/OAM locks. Transient (never serialized).
	bool     dma_vram_bypass = false;

	// Fires each time the CPU starts a serial transfer. Per instance so
	// parallel cores can each capture their own output.
	SerialByteCallback serial_cb   = nullptr;
	void              *serial_user = nullptr;
	// Chip revision picked at power-on (Emulator::Reset): CPU CGB C, DMG-CPU-08.
	uint8_t rev_cgb_c  = 0;
	uint8_t rev_dmg_08 = 0;
	uint8_t rev_cgb_d  = 0;           // CPU CGB D
	// CPU T-cycles ahead in which the divider has no edge to deliver and no
	// serial, DMA, late write or STOP needs MemTick's full path. Zeroed by
	// whatever changes one of those. Transient.
	int32_t free_run = 0;
};

// Advance the world by `tcycles` CPU T-cycles: timer runs in the CPU clock
// domain, PPU and APU in real time (half rate under CGB double-speed). The
// CPU core calls this once per machine cycle BEFORE each bus access, so
// reads/writes observe hardware state at their exact M-cycle.
void MemTick(Memory &m, int32_t tcycles, bool tick_dma = true);
// The CPU sleeps: up to max_dots of display time in which nothing happens go
// at once. Returns the CPU T-cycles passed.
int64_t MemSleep(Memory &m, int64_t max_dots);
void MemOamBugIncDec(Memory &m, uint16_t value);

uint8_t MemRead(Memory &m, uint16_t addr);
void    MemWrite(Memory &m, uint16_t addr, uint8_t value);

// 16-bit helpers assume little-endian, two sequential 8-bit accesses.
uint16_t MemRead16(Memory &m, uint16_t addr);
void     MemWrite16(Memory &m, uint16_t addr, uint16_t value);

void MemReset(Memory &m, bool cgb);
bool MemCgbCramBlocked(const Memory &m);
void MemHdmaStep(Memory &m, bool halted);   // instruction boundary
void MemHdmaHalt(Memory &m, bool prefetch = true);                // HALT executed
void MemHdmaUnhalt(Memory &m, bool from_stop = false);   // HALT (or the speed-switch stall) left
void MemHdmaStopBlock(Memory &m);
void MemPrefetch(Memory &m);                // latch the opcode at PC
void MemApuPre(Memory &m);                  // double speed: the cycle's APU step precedes the access
void MemApuSpeedSlip(Memory &m, bool up);   // the 2 MHz clock slips against the CPU at a speed switch

// Transfer one 0x10-byte CGB HDMA block during HBlank. No-op when inactive.
void MemHdmaHBlank(Memory &m);

// DMG LCDC write conflict (SameBoy GB_CONFLICT_DMG_LCDC): one dot before
// the real value lands, the register briefly holds a blend — BG-enable
// applies early, and OBJ-disable applies early at pixel 0 or mid object
// fetch. Returns false when no conflict write is needed (CGB).
bool MemLcdcPartial(Memory &m, uint8_t value, uint8_t *partial);

// LCD turned off outside HBlank with an HBlank HDMA armed: the off edge
// counts as entering HBlank, so one pending block fires (SameBoy GB_lcd_off).
void MemHdmaLcdOff(Memory &m);

void SetSerialCallback(Memory &m, SerialByteCallback cb, void *user = nullptr);

} // namespace SGB

#endif
