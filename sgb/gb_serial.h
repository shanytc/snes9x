/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#ifndef _SGB_GB_SERIAL_H_
#define _SGB_GB_SERIAL_H_

#include <cstdint>
#include <cstddef>

namespace SGB {

struct Memory;

// Transfer machinery for the serial port at 0xFF01/0xFF02. SB and SC
// themselves stay in Memory, which the save-state layout depends on.
struct Serial
{
	bool     cgb = false;          // CGB carts can select the fast shift clock

	bool     active     = false;   // internal clock: we drive, 8 bits counting down
	int32_t  bit_timer  = 0;       // T-cycles until the next bit shifts
	int32_t  bit_period = 512;     // T-cycles per bit for the transfer in flight
	int32_t  bits_left  = 0;

	bool     passive    = false;   // external clock: armed, waiting to be clocked

	// SO pin: the last bit shifted out, held until the next transfer (SB writes don't move it).
	bool     so_bit     = false;

	// Split cable: real cycles left of a fast-clock exchange, while the cores interleave finely.
	int32_t  burst      = 0;

	// Split screen: cycles a finished master countdown waits for the
	// lagging peer core to arm before ruling the wire idle. The cores
	// interleave in scanline slices, so "not armed right now" can mean
	// "arms a few hundred cycles into its near future".
	int32_t  split_grace = 0;

	bool     peer_valid = false;   // peer answered our active transfer
	uint8_t  peer_data  = 0xFF;
	// True only when that answer carried a byte. An ack meaning "nothing
	// armed here" also releases the transfer, but nobody was listening.
	bool     peer_supplied = false;

	// Peer transfers that landed before our game armed, held in arrival
	// order: the emulators run in frame bursts, so several clocks can turn
	// up while our game had no cycles to re-arm, and the game then drains
	// them as fast as it answers. Each clock's sync1 i1 rides along and is
	// echoed in whatever answers it, so a DMG-07 host can match replies to
	// clocks by sequence number. Overflow acks the oldest away — a slow
	// game misses those bytes on hardware just the same.
	static constexpr int kPendingCap = 32;
	uint8_t  pending_data[kPendingCap] = {0};
	uint32_t pending_i1[kPendingCap]   = {0};
	int64_t  pending_born[kPendingCap] = {0};   // real_cycles at arrival
	uint8_t  pending_head = 0;
	uint8_t  pending_len  = 0;
	int32_t  pending_age  = 0;   // age of the oldest held clock

	// Held clocks complete no faster than hardware ever spaces them, or a
	// burst overwrites SB before the game's main loop has read it.
	int32_t  ext_gap_timer = 0;

	// BGB timestamps are 2 MiHz; this counts real-time GB T-cycles (4 MiHz),
	// so double-speed cycles are halved back into real time before use.
	int64_t  real_cycles   = 0;
	int32_t  ds_remainder  = 0;
	int32_t  ts_send_timer = 0;
	int32_t  poll_timer    = 0;

	// Byte period the hub declared for this wire (0 = none declared):
	// queued bursts replay at the wire's true cadence, never a guess.
	int32_t  clk_gap_fixed = 0;

	// Barrier lockstep: the session host grants an emulated-time horizon
	// (2 MiHz units, this instance's clock); we never run past it.
	uint32_t grant_horizon = 0;
	bool     grant_valid   = false;

	// Split screen: a peer core's clock finished our byte between our
	// instructions; its IRQ is raised on our next M-cycle instead.
	bool     irq_due       = false;

	// The last peer clock we answered: our real_cycles then, its timestamp.
	int64_t  clk_last_at   = -1;
	uint32_t clk_last_ts   = 0;

	// Split cable: SB writes made mid-transfer, on the cores' shared clock.
	// SB is the shift register, so a rewrite only changes the bits not yet out.
	static constexpr int kSbLogCap = 4;
	int64_t  sb_log_t[kSbLogCap]   = {0};
	uint8_t  sb_log_old[kSbLogCap] = {0};
	uint8_t  sb_log_new[kSbLogCap] = {0};
	uint8_t  sb_log_n = 0;
	// The transfer we clock: its first bit edge on the shared clock and the
	// real-time bit period (0 = no shared clock, bytes swap whole).
	int64_t  xfer_edge1  = 0;
	int32_t  xfer_period = 0;
};

void SerialReset(Serial &s, bool cgb);

// Rebuilt, not restored: a state captures one side of a cable whose peer
// never rewound. Re-arms SC so the game can't hang on bit 7.
void SerialAfterStateLoad(Serial &s, Memory &mem);

// Bill T-cycles in the CPU clock domain, next to TimerStep, so double
// speed doubles the shift clock the way hardware does.
void SerialStep(Serial &s, Memory &mem, int32_t tcycles);
// True while SerialStep would only count time: no cable session, device,
// transfer or interrupt in hand. Whatever ends that writes an I/O register
// or happens between RunCycles calls, and both zero Memory::free_run.
bool SerialIdle(const Serial &s);
// SerialStep for an idle port, any number of cycles at once.
inline void SerialPassIdle(Serial &s, int32_t tcycles, bool double_speed)
{
	if (double_speed)
	{
		s.ds_remainder += tcycles;
		s.real_cycles  += s.ds_remainder >> 1;
		s.ds_remainder &= 1;
	}
	else
		s.real_cycles += tcycles;
}

// SC writes are what start a transfer. SB writes are plain stores, logged
// while a split-cable transfer is armed or in flight.
void    SerialWriteSC(Serial &s, Memory &mem, uint8_t value);
void    SerialWriteSB(Serial &s, Memory &mem, uint8_t value);
uint8_t SerialReadSC(const Serial &s, const Memory &mem);

// ---- Link session control (host UI facade) ---------------------------------
enum class LinkRole : uint8_t
{
	None   = 0,
	Server = 1,   // first one up: holds the port, waits for the peer
	Client = 2    // second one up: found the port taken and dialled in
};

// Bring the cable up on loopback. At `players` == 2 the role is sensed:
// binding the port is the probe, and the kernel arbitrates it so there is
// only ever one host. At 3 or 4 this instance hosts an emulated DMG-07
// Four Player Adapter: it must win the bind, every Game Boy on the
// session (this one included) runs as an external-clock slave of the
// adapter, and the joining instances are ordinary clients that never
// know a hub is on the other end. `force_hub` hosts the adapter even at
// 2 players, for games whose multiplayer only exists through it.
LinkRole SerialLinkAutoStart(uint16_t port, int players, bool force_hub,
                             char *err, size_t err_cap,
                             bool client_only = false);

void SerialLinkDisconnect();

// Role of the live session, or None when the cable is unplugged.
LinkRole SerialLinkGetRole();

bool SerialLinkIsEnabled();     // a session is listening, connecting or connected
bool SerialLinkIsConnected();   // a peer is attached and past the version handshake

// Service the socket from outside the emulation loop, for when that loop
// is parked and an accept/connect would otherwise never complete.
void SerialLinkPump();

// True while this side's emulated clock has outrun a linked peer's; the
// frame loop idles (socket still pumped) until the peer catches up.
bool SerialLinkShouldHoldFrame();

// Game Boys on the session including this one (0..4). On a direct cable
// one side leaving ends it for both; on a hub only that seat empties.
int SerialLinkPlayerCount();

// ---- Split screen (in-process multi-core link) ------------------------------
// Seats an in-process session can hold. 15 is the Faceball ring's nibble
// ceiling: enumeration returns $10+count, so a 16th player wraps to $20.
constexpr int kLinkMaxSeats = 15;

// Registers every core's serial port and bus, in player order, so the
// cable (2 seats) or the DMG-07 (3-4 seats, adapter clocked by seat 0's
// core) is resolved by direct exchange between the cores — no transport,
// no packets, no processes. Attach drops any socket session first.
// `force_hub` runs the adapter even with 2 seats (adapter-only games).
// `ring` wires the seats as Faceball 2000's custom shift-ring cable
// instead (up to kLinkMaxSeats); it overrides the hub.
void SerialSplitAttach(Serial *const serials[], Memory *const mems[], int count,
                       bool force_hub, bool ring = false);
// A seat joined or left a live session. A null port is an empty place, an
// unplugged Game Boy on the DMG-07; a running local adapter keeps its state
// and only the changed ports are re-plugged. Anything else attaches afresh.
void SerialSplitReplug(Serial *const serials[], Memory *const mems[], int count,
                       bool force_hub, bool ring = false);
void SerialSplitDetach();
// The split runner anchors each core to the shared clock before it runs a
// slice: its ppu t_cycles `local` is `common` on every core's timeline.
void SerialSplitSetClock(const Memory *m, int64_t local, int64_t common);
// Where on the shared clock the master's span a machine seat is paid for began
// (set before the frontend yield, read on the seat's thread).
void    SerialSplitNoteYield(int64_t common);
int64_t SerialSplitYieldCommon();
bool SerialSplitActive();
// This port is plugged into the split cable (direct, DMG-07 or ring).
bool SerialSplitWired(const Serial *s);
// A split seat is mid fast-clock exchange: answers come within ~100 cycles, not a scanline.
bool SerialSplitBurst();
// True while the game is using the split link: pulling a console now would
// strand the others mid-exchange.
bool SerialSplitInUse();
// True while the cable is still exactly as SerialSplitAttach left it. The
// ring/hub state is shared and lives outside the cores, so a core-only
// snapshot can only be restored at a moment this reports true.
bool SerialSplitPristine();
// The cable at a link session's save point: the adapter or ring, the wire's own
// bookkeeping and each attached port's byte in flight. Load refuses a cable
// wired differently from the one saved; it runs after the cores have loaded.
size_t SerialSplitCableBytes();
void   SerialSplitCableSave(uint8_t *out);
bool   SerialSplitCableLoad(const uint8_t *in, size_t size);
// A Super Game Boy seat in its own process: everything one machine's turn can
// change on the cable - the cable above, the direct link's state and each
// port's SB, SC, IF and PPU clock - so the next machine to run carries on from
// it. Both sides must be wired alike (same count, adapter and ring).
// The cable as wired: each port's bus (null = an empty place) and whether the
// DMG-07 or the Faceball ring carries it; returns the port count (0 = none).
int    SerialSplitWiring(const Memory *mems[kLinkMaxSeats], bool *hub, bool *ring);
size_t SerialSplitHandoffBytes();
void   SerialSplitHandoffSave(uint8_t *out);
bool   SerialSplitHandoffLoad(const uint8_t *in, size_t size);

// Emit one line into the SGB_LINK_TRACE log (no-op when tracing is off).
// Lets the split runner log per-core state the serial layer cannot see.
void SerialTraceMsg(const char *msg);

// Whether the wire trace is on, so callers can skip building a message
// that would only be thrown away.
bool SerialTraceEnabled();

// Stamp the trace file name with the loaded cartridge's name. A label
// derived from a file path outranks one from the cart's header title.
void SerialTraceSetRom(const char *label, bool from_path);

// The open trace file ("" when off); a seat process joins its master's, appending.
const char *SerialTraceFile();
void        SerialTraceJoin(const char *file);

// Tell the PC tracer which split seat is currently executing (-1 = none).
void SerialSetTraceSeat(int seat);
int  SerialGetTraceSeat();

// One-line state for the OSD, e.g. "Link cable: connected (Master)". The
// suffix appears only once a byte has crossed.
void SerialLinkStatusText(char *buf, size_t cap);

// True once when the driving end changed and is worth re-announcing;
// fills `buf`. Rate-limited so alternating games can't flood the OSD.
bool SerialLinkTakeStatusChange(char *buf, size_t cap);

} // namespace SGB

#endif
