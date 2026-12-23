/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#ifndef _SGB_H_
#define _SGB_H_

#include <cstdint>
#include <cstddef>
#include <vector>

namespace SGB {

struct FrameBuffer
{
	const uint8_t *pixels;  // 160x144 color-indexed (4 shades / SGB palette idx)
	uint32_t       width;
	uint32_t       height;
	uint32_t       pitch;
};

enum class RunMode : uint8_t
{
	DMG  = 0,  // Plain Game Boy, monochrome
	SGB  = 1,  // SGB1 — 4.295 MHz GB CPU, SGB features enabled
	SGB2 = 2   // SGB2 — exact 4.194 MHz GB CPU
};

struct CpuState;
struct Memory;
struct Ppu;
struct Apu;
struct Timer;
struct Joypad;
struct Cart;
struct SgbState;

class Emulator
{
public:
	Emulator();
	~Emulator();

	Emulator(const Emulator &) = delete;
	Emulator &operator=(const Emulator &) = delete;

	bool Init();
	void Deinit();
	void Reset();
	// Power-on for an SNES-side reset / new ROM load: Reset() plus the
	// link-cart patch state and the cart speaker.
	void ColdReset();

	// User-facing soft reset: warm Reset() that skips the staged boot-ROM
	// overlay (game restarts at $0100 with run-mode handoff registers) and
	// preserves the handoff state and the ICD2 $6003
	// control latch, so a live SGB BIOS session keeps running without
	// replaying the splash. Returns false (no reset performed) in BIOS
	// mode while the boot handshake hasn't completed yet — the caller
	// should fall back to a full power-cycle.
	bool SoftReset();

	bool LoadROM(const uint8_t *data, size_t size, const char *path = nullptr);
	void UnloadROM();
	bool HasROM() const;

	bool HasBattery() const;
	bool SaveBatteryToPath(const char *path) const;
	bool LoadBatteryFromPath(const char *path);
	bool TakeSramDirty();

	// Raw cart battery-RAM accessor so a host (e.g. the libretro core) can
	// expose it as a savable memory region. Returns nullptr / 0 when the
	// loaded cart has no SRAM.
	uint8_t       *GetSRAMData();
	size_t         GetSRAMSize() const;

	// Raw cart ROM accessor for hashing / external introspection. Returns
	// nullptr when no ROM is loaded.
	const uint8_t *GetROMData() const;
	size_t         GetROMSize() const;

	// Per-pixel source-layer map for the current GB frame (160x144, parallel
	// to the framebuffer): 0 = BG, 1 = window, 2 = sprite/OBJ. Used by the host
	// frame-blend to blend only selected layers. nullptr when no ROM is loaded.
	const uint8_t *GBLayerMask() const;

	bool IsCgb() const;

	// True when the CGB color render path is active (false in the CGB's
	// DMG-compatibility mode, where output is 2-bit shades). CgbColorFB
	// is the raw 160x144 BGR555 frame it produces.
	bool IsCgbRender() const;
	const uint16_t *CgbColorFB() const;

	// Override the cart-derived CGB mode: -1 auto, 0 force DMG, 1 force CGB.
	// Set before LoadROM; the BIOS Manager's console policy drives it.
	void SetCgbOverride(int mode);

	// Super Game Boy Color: keep CGB rendering on under the SGB2 BIOS.
	void SetSgbc(bool enabled);
	bool Sgbc() const;

	// Super Game Boy Color, after LoadROM: stamp the header marker the patched
	// BIOS keys its pane on, then the built-in per-game patch for this cart
	// (sgbc_patches.cpp). All in memory; the file stays pristine.
	void PrepareSgbcCart();
	// The per-game patch PrepareSgbcCart applied, or "" when none did.
	const char *SgbcPatchName() const;
	// After LoadROM under any SGB BIOS: PrepareSgbcCart when in Super Game
	// Boy Color, then the compatibility edit for this cart (sgbc_patches.cpp).
	void PrepareBiosCart();
	// The compatibility edit PrepareBiosCart applied, or "" when none did.
	const char *SgbPatchName() const;
	// Put this cart's link-cable rows (gb_patches.cpp) in or take them out.
	// ColdReset follows the session; call it directly only before the core runs.
	void SetLinkCartPatches(bool on);
	// Tools only: skip the built-in per-game table in PrepareSgbcCart, so a
	// candidate edit can be tested on the pristine image.
	void SetSgbcTable(bool enabled);

	// Pin whether this instance behaves as a BIOS-mode core: -1 follows
	// Settings.SGB_BIOSModeActive (the live core), 0/1 pins it. Private
	// cores (headless tools) pin 0 so they keep BIOS-less semantics even
	// while the app session runs the SGB BIOS.
	void SetHostBiosMode(int mode);

	// Whether an NRx2 rewrite on a live channel may raise its volume (the
	// DMG/CGB "zombie" glitch): -1 follows Settings.GBSuppressNRxGlitches,
	// 0/1 pins it. The Acid runner pins it to the emulator's setting.
	void SetSuppressNrxGlitches(int mode);

	// Chip revision from the next power-on. cgb_rev: 0 = CPU CGB E,
	// 1 = CPU CGB C, 2 = CPU CGB D; dmg_08: 0 = automatic, 1 = DMG-CPU-08.
	// -1 follows Settings.GBCgbRevision / GBDmgRevision (headless runners pin).
	void SetHwRevision(int cgb_rev, int dmg_08);

	// Whether the host discards this core's audio: -1 follows Settings.Mute,
	// 0/1 pins it. Muted, RunFrame leaves the APU at its authentic clock.
	void SetHostMute(int mode);

	// Cart-header flags $0143 (CGB) and $0146 (SGB); zeroed with false when
	// no cart. Describes the cart, not the mode it runs in (cf. IsCgb()).
	bool CartFlags(uint8_t *cgb_flag, uint8_t *sgb_flag) const;

	// The MBC's current $4000-$7FFF ROM bank, for trace tools that map a PC
	// back to a file offset. 0 when no cart.
	uint32_t CurrentRomBank() const;

	// Debug viewer accessors — side-effect-free reads of live PPU state.
	const uint8_t  *DebugVRAM() const;       // 0x4000: bank0 [0..0x1FFF], bank1 [0x2000..]
	const uint8_t  *DebugOAM() const;        // 0xA0
	const uint8_t  *DebugCgbBgPal() const;   // 64
	const uint8_t  *DebugCgbObjPal() const;  // 64
	// Overwrite CGB object palette RAM bytes [off, off+n) - its power-on
	// contents vary per unit; the Gambatte suite seeds its reference unit's.
	void SetCgbObjPaletteBytes(unsigned off, const uint8_t *data, unsigned n);
	const uint16_t *DebugSgbActivePalettes() const;  // 16 (4 palettes x 4 colors)
	// Border-probe events, all reset with the console: SGB commands
	// processed, border-plane mutations (CHR/PCT commits), PCT map uploads.
	uint32_t        BorderTransferCount() const;
	uint32_t        BorderPlaneVersion() const;
	uint32_t        BorderPctCount() const;
	const uint8_t  *DebugSgbAttrMap() const; // SGB_TILES (360)
	void            DebugGetPpuRegs(uint8_t out[12]) const;

	// Serial-out tap: fires when the CPU starts a transfer, with whatever
	// is in SB at that moment. Per instance, so parallel cores each
	// capture their own output. nullptr disables.
	void SetSerialSink(void (*fn)(void *user, uint8_t byte), void *user);


	// Live-frame layer visibility (0=BG, 1=window, 2=OBJ). Display-only.
	void SetLayerEnabled(int layer, bool enabled);
	bool GetLayerEnabled(int layer) const;
	void SetNoSpriteLimit(bool enabled);

	// When Settings.GBFrameBlendAuto is on, set Settings.GBFrameBlend/Layer from
	// the per-title table for the loaded cart (off for unlisted titles). Called
	// at LoadROM and re-runnable from the UI when the Auto toggle changes.
	void ApplyAutoBlend();

	// Read a byte from the GB-side address space using the rcheevos
	// GameBoy / GameBoy Color memory map (0x0000-0xFFFF native + the
	// 0x10000-0x33FFF extended bank window). Side-effect-free; does not
	// touch I/O registers or PPU bus state. Returns 0 for unmapped or
	// out-of-range addresses.
	uint8_t        PeekRAByte(uint32_t addr) const;

	// Cheat-engine memory access. PeekRAByte's address layout, except
	// 0xA000-0xBFFF is cart SRAM bank 0 fixed (ignores the MBC RAM-enable
	// gate) and 0x01000000|offset addresses the cart ROM image by
	// physical byte offset (Game Genie ROM patches). Writes outside
	// writable regions are dropped.
	uint8_t        CheatRead(uint32_t addr) const;
	void           CheatWrite(uint32_t addr, uint8_t value);

	// Live region pointers + byte counts for the cheat-search engine;
	// nullptr / *size=0 when unavailable.
	uint8_t       *CheatWRAM(uint32_t *size) const;   // 0x2000 DMG / 0x8000 CGB
	uint8_t       *CheatSRAM(uint32_t *size) const;
	uint8_t       *CheatHRAM(uint32_t *size) const;   // 0x7F
	const uint8_t *CheatROM(uint32_t *size) const;

	// Install the GB-side boot ROM; takes effect on the next Reset. Sizes:
	// 256 (DMG/SGB), 2304 or 2048 (CGB). nullptr/0 clears, else rejected.
	// `silent` runs it with its video held off the panel — for the embedded
	// fallback, which the user never asked for. See Emulator::Reset.
	bool LoadBootROM(const uint8_t *data, size_t size);
	// True while a staged boot ROM is still mapped, i.e. until its $FF50 write.
	bool BootROMMapped() const;

	// Populate the 5-packet boot-ROM handshake from the current cart's
	// header and queue the first packet as if the GB boot ROM had sent
	// it. The SGB BIOS waits on these to transition past its splash;
	// the GB's dumped boot ROM typically doesn't generate them, so we
	// synthesize them ourselves. Requires a cart already loaded.
	void PrimeBIOSHandshake();

	void SetRunMode(RunMode m);
	RunMode GetRunMode() const;

	// Hardware-model override for the next LoadROM: 0 = follow the cart
	// header's CGB flag (default), 1 = force DMG, 2 = force CGB (a non-CGB
	// cart then runs in the CGB's DMG-compatibility mode). Acid-test runner
	// knob; not persisted.
	void SetForceModel(uint8_t m);

	// Advance the GB core by one whole video frame (ends at VBlank entry).
	void RunFrame();

	// Advance by N T-cycles. Used when snes9x drives the master clock directly.
	void RunCycles(int32_t tcycles);

	const FrameBuffer &GetFrameBuffer() const;

	// Consume pending audio samples. Returns the count written
	// (stereo frames — each frame stores L, R into out[2*i], out[2*i+1]).
	// speaker_out, if given, gets the cart speaker for the same frames.
	int32_t DrainAudio(int16_t *out, int32_t max_samples, int16_t *speaker_out = nullptr);
	// Times the unfiltered mixer output has changed since power-on.
	uint32_t AudioRawChanges() const;

	// Discard all pending audio samples without playing them. Consumer-side
	// (moves tail to head), so it is as thread-safe as DrainAudio.
	void    ClearAudio();
	int32_t GetAudioSampleRate() const;

	// Diagnostics: GB clock_hz and cycles_per_sample as currently
	// configured in the APU. Used by the SGB OSD to verify audio
	// rate math.
	int32_t GetAudioClockHz() const;
	int32_t GetAudioCyclesPerSample() const;
	int32_t GetAudioCpsRemainderStep() const;

	// Count of int16 values (NOT stereo frames) currently ready in the
	// ring buffer. Matches the convention S9xGetSampleCount uses —
	// useful when driving snes9x's host audio pull path.
	int32_t GetAudioSamplesAvailable() const;

	// Configure the APU's downsample target in Hz. Takes effect on the
	// next Reset(), or immediately for the next sample emitted.
	void    SetAudioRate(int32_t rate_hz);

	// Mapped from a SNES joypad bitmask — see sgb.cpp for the mapping table.
	void SetJoypad(uint16_t snes_pad_mask);

	// MBC7 accelerometer: the console's tilt in g, +x = left side down,
	// +y = top side down. The next $AA latch reads it.
	void SetTilt(float x, float y);

	// MBC5 rumble motor: RumbleFrame closes the frame, Rumble() is the share
	// of it the motor ran, 0-15 (0 without a rumble cart).
	void    RumbleFrame();
	uint8_t Rumble() const;

	// Called by the SNES $4016 write path; feeds the SGB command-packet sniffer.
	void OnJoyserWrite(uint8_t value);

	// Snapshot format — versioned block appended to snes9x's .state.
	size_t StateSize() const;
	void   StateSave(uint8_t *buffer) const;
	bool   StateLoad(const uint8_t *buffer, size_t size);

	// 1.0 = real hardware speed. <1 underclocks (ARM targets), >1 overclocks.
	void  SetClockMultiplier(float m);
	float GetClockMultiplier() const;

	// Internal — routes a decoded SGB command into the palette/attribute
	// state. Exposed because the packet callback trampoline needs it.
	void  OnSgbCommandInternal(uint8_t cmd, const uint8_t *data, uint32_t len);

	// Composite the SGB border + GB screen into a 256 × 224 BGR555
	// buffer. `pitch_pixels` is the stride in uint16_t units (use 256
	// for a tightly-packed buffer, or the SNES GFX.Screen's PPL).
	void  BlitScreen(uint16_t *dest, uint32_t pitch_pixels);
	void  BlitScreenGB(uint16_t *dest, uint32_t pitch_pixels);

	// BIOS-mode overlay path — see S9xSGBOverlayBiosBorder for the
	// full description. Renders the captured custom border on top of
	// the SNES-rendered output, sparing the central 20×18 GB area.
	void  OverlayBiosBorder(uint16_t *dest, uint32_t pitch_pixels);

	// BIOS-mode MASK_EN honored on the composed frame — see the .cpp note
	// on why the BIOS's own freeze does not engage under our slaving.
	void OverlayBiosMask(uint16_t *dest, uint32_t pitch_pixels);
	void OverlayForcedBackdrop(uint16_t *dest, uint32_t pitch_pixels);

	// Super Game Boy Color: fill the pane the patched BIOS keyed with the GB
	// core's CGB output, so the game keeps its SGB border and gains real color.
	void  OverlayCgbScreen(uint16_t *dest, uint32_t pitch_pixels);
	void  OverlayBootLogo(uint16_t *dest, uint32_t pitch_pixels);

	// Write a one-line status snapshot — PC, SP, A, halt/stop flag,
	// total T-cycles, illegal-op count.
	void  GetStatus(char *buf, size_t cap) const;

	// ICD2 (BIOS-mode cart chip) register access — 0x6000-0x7FFF on the
	// SNES side. See S9xSGBGetICD2 / S9xSGBSetICD2 below for the C facade.
	// Non-const because reading $7000-$700F drains a single-slot FIFO
	// (clears the packet-ready flag exposed at $6002).
	uint8_t GetICD2(uint16_t addr);
	void    SetICD2(uint8_t value, uint16_t addr);

	// True once the BIOS has released the GB CPU (bit 7 of $6003). Used
	// by cpuexec to gate per-frame GB core stepping.
	bool    IsGBReleased() const;
	bool    ShotTransparentAt(int x, int y) const;
	bool    ShotHasTransparency() const;

	// True while synth handshake packets are still pending drain.
	bool    IsHandshakePending() const;

	bool    IsBootHandoffCaptured() const;
	bool    IsBootSetupComplete() const;
	bool    IsScreenVisible() const;
	uint32_t GetPacketCount() const;

	// GB PPU scanline event hooks for SGB row/bank counter advance.
	void    OnPpuHBlank();
	void    OnPpuVBlank();
	void    CaptureScanline(const uint8_t *pixels);

	// Opaque implementation struct — forward-declared so file-local
	// helpers in sgb.cpp can reference the full type. External code
	// has no way to obtain one.
	struct Impl;

	Impl *DebugImpl() const { return impl_; }

private:
	// Per-frame hook for the boot-logo hold; see the definition.
	void UpdateBootLogoHold();

	Impl *impl_;
};

// Global singleton — snes9x keeps one active SGB core.
Emulator &Instance();

// The emulator whose frame is currently being run on this thread: the
// singleton unless a ScopedActiveEmulator says otherwise. The core's host
// hooks (scanline capture, HBlank/VBlank, JOYSER writes) route through it.
Emulator &ActiveEmulator();

// Binds ActiveEmulator() for the current thread. Parallel test runners
// wrap each RunFrame so a worker core never reaches into the singleton.
class ScopedActiveEmulator
{
public:
	explicit ScopedActiveEmulator(Emulator &e);
	~ScopedActiveEmulator();
	ScopedActiveEmulator(const ScopedActiveEmulator &) = delete;
	ScopedActiveEmulator &operator=(const ScopedActiveEmulator &) = delete;
private:
	Emulator *prev_;
};

} // namespace SGB

// C-style facade used by snes9x integration code (matches S9x* naming).
bool S9xSGBInit(void);
void S9xSGBDeinit(void);
void S9xSGBReset(void);
bool S9xSGBSoftReset(void);
bool S9xSGBLoadROM(const char *filename);

// Hand the GB-side boot ROM to the SGB core — 256 bytes for DMG/SGB, 2304
// (or 2048) for CGB. See Emulator::LoadBootROM.
bool S9xSGBLoadBootROMBytes(const unsigned char *data, size_t size);

// Install the built-in SGB1 (mode=1) or SGB2 (mode=2) boot ROM. Used
// as the default in BIOS mode — most publicly-dumped sgb*.boot.rom
// files are plain DMG boot ROMs without the handshake, so we ship the
// real SGB-specific variants (from LIJI32/SameBoy under MIT).
bool S9xSGBLoadEmbeddedBootROM(unsigned char mode);

// Prime the 5-packet SGB handshake from the loaded cart. Call after
// S9xSGBLoadROM/S9xSGBLoadROMBytes in BIOS mode — boot ROM dumps in
// the wild almost never contain the SGB-specific handshake code, so
// we synthesize the packets from cart header bytes $0104-$014F.
void S9xSGBPrimeBIOSHandshake(void);

// Load a GB ROM from an in-memory buffer. Callers that already have the
// bytes (e.g. after snes9x's FileLoader has unzipped a .zip/.jma/.7z
// container) use this to skip the stdio re-read.
bool S9xSGBLoadROMBytes(const unsigned char *data, size_t size, const char *path_for_sram);
void S9xSGBRunFrame(void);
void S9xSGBRunCycles(int tcycles);

// ---- Link cable ------------------------------------------------------------
// Links emulator instances on this PC over loopback TCP (BGB 1.4
// protocol). Two players is the direct cable, with the role sensed
// rather than chosen; three or four makes this instance host an emulated
// DMG-07 Four Player Adapter that the others dial into as ordinary
// clients. See gb_serial.h.
#define S9X_GBLINK_NONE   0
#define S9X_GBLINK_SERVER 1
#define S9X_GBLINK_CLIENT 2

// Bring the cable up on Settings.GBLinkPort for a session of `players`
// (2..4), returning the role taken. S9X_GBLINK_NONE means the socket
// could not be opened; `err` says why. `force_adapter` hosts the DMG-07
// even at 2 players (adapter-only games).
int  S9xSGBLinkAutoStart(char *err, size_t err_cap, int players, bool force_adapter,
                         bool client_only = false);

// The loaded cart's multiplayer exists only through the DMG-07 Four
// Player Adapter, so even a 2-player session must host it.
bool S9xSGBCartNeedsDmg07(void);

// Faceball 2000: the one cart whose dormant 16-player mode can ride the
// custom ring cable (5..15 seats).
bool S9xSGBCartIsFaceball(void);

// Players the loaded cart can seat: 4 (direct cable / DMG-07), Faceball's
// ring 15, and the take-turns games that register players one at a time -
// Shin Keiba Kizoku Pocket Jockey 18 (cable), Chousoku Spinner 10 (infrared).
int  S9xSGBCartMaxPlayers(void);

// Role of the live session, or S9X_GBLINK_NONE when unplugged.
int  S9xSGBLinkGetRole(void);

// Game Boys on the session including this one (0..4). Governs what a
// disconnect means: on a direct cable one side leaving ends it for both,
// on a hub only that seat empties.
int  S9xSGBLinkPlayerCount(void);

void S9xSGBLinkDisconnect(void);

// Service the socket while the emulation loop is parked.
void S9xSGBLinkPump(void);
bool S9xSGBLinkShouldHoldFrame(void);

// Enabled = a session exists (listening, connecting or connected).
// Connected = a peer is attached and the version handshake is done.
bool S9xSGBLinkIsEnabled(void);
bool S9xSGBLinkIsConnected(void);

// One-line state for the OSD, e.g. "Link cable: connected (Master)".
void S9xSGBLinkGetStatusText(char *buf, size_t cap);

// True once when the driving end changed and is worth re-announcing;
// fills `buf` with the text to show. Poll it from the frame loop.
bool S9xSGBLinkTakeStatusChange(char *buf, size_t cap);

// ---- Split screen -----------------------------------------------------------
// Runs 2-4 cores of the same game inside this process, tiled into one
// frame and linked in-process (direct cable at two seats, DMG-07 at
// three or four). BIOS-less GB mode only. Player N reads SNES joypad N;
// seats past the first save to <base>.savN. Mutually exclusive with the
// socket link.
// Past four seats only S9xSGBCartMaxPlayers' carts: Faceball 2000's ring
// cable (15), or a take-turns game whose host links one player at a time (18).
constexpr int SGB_MAX_LINK_PLAYERS = 18;
// places: bit p = player p sits at the table (players = the highest one); a
// place left out starts empty. 0 seats every place from 2 to players.
bool S9xSGBSplitStart(int players, const char *battery_base_path, unsigned places = 0);

// A seat may run a Game Boy Model of its own instead of the master's - a plain
// Game Boy on the cable of a Super Game Boy session, a Color beside a mono one.
// SGB_SEAT_MODEL_MASTER follows the master; anything else is S9X_GBBOOT_GB or
// S9X_GBBOOT_GBC. A Super Game Boy seat is not a model of the split engine at
// all: it is a whole SNES machine of its own (see the external seats below).
constexpr unsigned char SGB_SEAT_MODEL_MASTER = 0xFF;
void          S9xSGBSplitSetSeatModel(int player /*2..SGB_MAX_LINK_PLAYERS*/, unsigned char policy);
unsigned char S9xSGBSplitGetSeatModel(int player);

// External seats. A Super Game Boy seat is a second SNES running the real SGB
// BIOS on its own thread (the frontend owns that machine); its Game Boy is
// that machine's SGB::Instance(). The split engine keeps such a seat ON THE
// CABLE and does nothing else with it: no stepping (its SNES clocks it), no
// pad (its SNES reads its controller port), no picture (its own GFX.Screen),
// no reset (its machine resets). Cross-thread pointers are safe because the
// machines run cooperatively - one inside a frame at a time.
//
// Flag a seat external BEFORE S9xSGBSplitStart so no split core is built for
// it; hand its core over once its machine has loaded, which rewires the cable.
void S9xSGBSplitSetSeatExternal(int player /*2..SGB_MAX_LINK_PLAYERS*/, bool external);
bool S9xSGBSplitSeatIsExternal(int player);

// Link Other Game: a seat that plays its own cart instead of the master's,
// with that game's own battery file (none: the master's base + player). Set
// BEFORE S9xSGBSplitStart; data nullptr puts the seat back on the master's cart.
void S9xSGBSplitSetSeatRom(int player /*2..SGB_MAX_LINK_PLAYERS*/, const unsigned char *data, size_t size,
                           const char *battery_path);
bool S9xSGBSplitSeatHasRom(int player);
void S9xSGBSplitSetExternalCore(int player, SGB::Emulator *core);

// A Super Game Boy seat in its own process. The master puts a stand-in on the
// cable in its place: a Game Boy that never runs, whose port each turn's
// handoff (SerialSplitHandoffSave/Load) keeps as the seat left it. The seat's
// process holds stand-ins for everyone else's and wires its copy of the cable
// from the master's topology: each port's player (0 = an empty place).
struct SgbCableTopology
{
	int           count;
	bool          hub, ring;
	unsigned char player[15];
};
SGB::Emulator *S9xSGBNewStandIn(void);
void S9xSGBFreeStandIn(SGB::Emulator *standin);
void S9xSGBSplitCableTopology(SgbCableTopology *out);
void S9xSGBSeatWireCable(const SgbCableTopology *t, int self_player);
size_t S9xSGBSplitHandoffBytes(void);
void   S9xSGBSplitHandoffSave(unsigned char *out);
bool   S9xSGBSplitHandoffLoad(const unsigned char *in, size_t size);
// The seat's process: its own Game Boy's battery file.
bool S9xSGBSeatLoadBattery(const char *path);
bool S9xSGBSeatSaveBattery(const char *path);
// Seat `player`'s battery file, with the master's save cloned there first when
// a same-game seat has none yet (as a seat core's load does). False = none.
bool S9xSGBSplitSeatBatteryFile(int player, char *path, size_t cap);
// SGB_LINK_TRACE: the master's trace file ("" when off), which a seat process joins.
const char *S9xSGBLinkTraceFile(void);
void S9xSGBLinkTraceJoin(const char *file);

// Seat machines run in step with the cable, not a frame behind it. The split
// engine calls the yield every `every_gb_cycles` of stepping, from both of its
// loops; the frontend then runs each seat machine until its Game Boy has
// advanced the same amount. Sub-frame link protocols (the DMG-07 hub, the
// Faceball ring) need this: a reply a frame late is no reply.
typedef void (*S9xSGBSplitYieldFn)(int gb_cycles);
void S9xSGBSplitSetYield(S9xSGBSplitYieldFn fn, int every_gb_cycles);

// Two consoles are never switched on together: a 2-player seat machine is
// owed a head start, which the yield spends as that machine's own slices
// while the master waits. Game Boy cycles still owed (once), else 0.
int32_t S9xSGBSplitTakeSeatHeadStart(int player);
// Master first instead: true while that machine seat still waits, which
// spends gb_cycles of the wait; the yield skips its turn.
bool S9xSGBSplitSeatHeld(int player, int32_t gb_cycles);
// Game Boy Link > Power On, in Game Boy cycles: > 0 seat first, < 0 master
// first, 0 together. Taken at the next power-on of a 2-player session.
void S9xSGBSplitSetHeadStart(int32_t cycles);

// Each console has its own crystal: the Game Boy cycles a seat runs while the
// master runs master_cycles (a fixed few tens of ppm apart, remainder carried).
int32_t S9xSGBSplitSeatCycles(int player, int32_t master_cycles);

// On a seat machine's own thread. The role keeps its SNES tick from stepping
// the master's split seats; the target makes S9xMainLoop return once this
// machine's SNES has run that many scanlines in total, mid-frame if need be.
// Scanlines, because they are the one clock that ticks on a BIOS-mode machine
// while the BIOS holds its Game Boy in reset through the splash - every
// SNES->GB sync is gated on the release.
void    S9xSGBSetSeatMachine(bool seat);
bool    S9xSGBIsSeatMachine(void);
void    S9xSGBMachineRunUntilLines(int64_t snes_lines);
int64_t S9xSGBMachineLines(void);

// The ungated per-scanline hook (cpuexec's scanline end, BIOS mode): this
// machine's line clock, and the engine's yield to seat machines.
void    S9xSGBOnSnesScanline(void);

// This machine's Game Boy clock, for pacing instruments.
int64_t S9xSGBMachineGbCycles(void);

// On a seat machine the SNES->GB tick only BANKS the Game Boy cycles the
// SNES produced; this pays them out. Called once per engine yield with the
// yield's own Game Boy cycles, so the seat's Game Boy steps in exactly the
// cable's dose - the SNES's DMA lumps and coasting never reach it.
void    S9xSGBMachinePayGb(int gb_cycles);
void S9xSGBSplitStop(const char *battery_base_path);  // saves seat batteries first
bool S9xSGBSplitActive(void);
int  S9xSGBSplitPlayers(void);   // places at the table, the master's included
// A table seats join and leave while it plays. A seat keeps its place (player
// number, pad, DMG-07 port): one that leaves empties it, and a join refills
// it. The rest play on, the cable re-plugged under them; a table that has had
// three players keeps the DMG-07 down to two. Add powers a Game Boy on in that
// place (a machine seat's comes with its machine); Remove saves its battery.
// A player leaving mid-game leaves a ghost: their Game Boy plays on unattended
// until the game stops using the link, so nobody else stalls; Remove then
// returns false and ReleaseGhosts (once a frame) unplugs it, returning the
// unplugged players as bits (1 << player). Add on a ghost's place takes it back.
bool S9xSGBSplitAddSeat(int player /*2..SGB_MAX_LINK_PLAYERS*/);
bool S9xSGBSplitRemoveSeat(int player /*2..SGB_MAX_LINK_PLAYERS*/);   // true = unplugged now
bool S9xSGBSplitSeatPresent(int player);
bool S9xSGBSplitSeatGhost(int player);
int  S9xSGBSplitPresentPlayers(void);   // the master and the seats present; 0 = off
int  S9xSGBSplitGhosts(void);
unsigned S9xSGBSplitReleaseGhosts(void);   // also takes mid-game unlinks off the wire
// A seated player unlinks without getting up: their Game Boy plays on, no reset,
// out of infrared range at once and off the cable now or, mid-game, once the game
// lets go (as a ghost). SetSeatLinked returns false when nothing changed.
bool S9xSGBSplitSetSeatLinked(int player, bool linked);
bool S9xSGBSplitSeatLinked(int player);
int  S9xSGBSplitUnlinkedSeats(void);
// The seat's Game Boy is plugged into the live cable right now.
bool S9xSGBSplitSeatOnCable(int player);
// Player 1 and the next linked player at the table face each other: Infrared is the
// Game Boy Color port, GB KISS the HuC1/HuC3 cart LEDs. Each holds across
// sessions until turned off.
void S9xSGBSetInfrared(bool on);
bool S9xSGBGetInfrared(void);
void S9xSGBSetGbKiss(bool on);
bool S9xSGBGetGbKiss(void);
// The loaded cart has an infrared LED of its own (a Hudson GB KISS cart).
bool S9xSGBCartHasGbKiss(void);
// Hudson's GB KISS LINK, the PC's infrared modem, facing player 1's cart: it
// sends a .gbf to the GB KISS menu, a Nectaris GB map (.nmd or a 512-byte
// record) to that game, or takes one back. Status: S9X_KISSLINK_IDLE..FAILED.
enum
{
	S9X_KISSLINK_SEND_FILE = 1, S9X_KISSLINK_SEND_MAP, S9X_KISSLINK_RECEIVE_MAP,
	S9X_KISSLINK_IDLE = 0, S9X_KISSLINK_WAITING, S9X_KISSLINK_BUSY, S9X_KISSLINK_DONE, S9X_KISSLINK_FAILED,
	S9X_KISSLINK_MAP_BYTES = 512
};
bool S9xSGBCartHasKissMenu(void);
bool S9xSGBCartIsNectaris(void);
bool S9xSGBKissLinkStart(int kind, const uint8_t *data, size_t size, const char **error);
void S9xSGBKissLinkCancel(void);
int  S9xSGBKissLinkStatus(int *kind, int *percent, unsigned *serial, const char **error);
bool S9xSGBKissLinkReceivedMap(uint8_t *out /* S9X_KISSLINK_MAP_BYTES */);
// A household TV remote aimed at player 1's Game Boy Color, sending its maker's real
// frames, and that TV: what the console's own LED sends shows as a message. Vendor -1
// puts both away; S9X_TVREMOTE_AUTO is the maker that does the most in the loaded game.
// One button sends at a time, repeating while it is held.
#define S9X_TVREMOTE_AUTO (-2)
enum
{
	S9X_TVKEY_POWER, S9X_TVKEY_MUTE, S9X_TVKEY_1, S9X_TVKEY_12 = S9X_TVKEY_1 + 11,
	S9X_TVKEY_CH_UP, S9X_TVKEY_CH_DOWN, S9X_TVKEY_VOL_UP, S9X_TVKEY_VOL_DOWN, S9X_TVREMOTE_KEYS
};
int         S9xSGBTvRemoteVendorCount(void);
const char *S9xSGBTvRemoteVendorName(int vendor);
bool        S9xSGBTvRemoteHasKey(int vendor, int key);
const char *S9xSGBTvRemoteKeyName(int key);
void S9xSGBSetTvRemote(int vendor);
int  S9xSGBGetTvRemote(void);
// The maker sending: the one set, or Auto's for the loaded game; -1 none.
int  S9xSGBTvRemoteInUse(void);
void S9xSGBTvRemoteKey(int key, bool down);
// The TV's last received command and how many it has had; false before the first.
bool S9xSGBTvReceived(unsigned *serial, const char **text);
// An infrared virtual pet at player 1's Game Boy Color: Pokemon Pikachu 2 (Mystery Gift
// in Pokemon Gold/Silver/Crystal) or Pocket Sakura (Sakura Taisen GB). -1 puts it away;
// S9X_IRPET_AUTO is the pet the loaded game takes. Send starts a transfer; the game must
// be waiting for it. Its outcome shows as a message.
#define S9X_IRPET_AUTO (-2)
enum { S9X_IRPET_PIKACHU2, S9X_IRPET_POCKET_SAKURA, S9X_IRPETS };
const char *S9xSGBIrPetName(int pet);
void S9xSGBSetIrPet(int pet);
int  S9xSGBGetIrPet(void);
// The pet sending: the one set, or Auto's for the loaded game; -1 none.
int  S9xSGBIrPetInUse(void);
// Pikachu 2 watts (1-999), Pocket Sakura points (0-999) and total steps (0-999999).
void S9xSGBIrPetSetWatts(int watts);
void S9xSGBIrPetSetPoints(int points);
void S9xSGBIrPetSetSteps(int steps);
// The Mystery Gift item a watt amount gets ("Rare Candy").
const char *S9xSGBIrPetWattItem(int watts);
// false and *why when nothing can be sent now.
bool S9xSGBIrPetSend(const char **why);
// Namcot's Barcode Boy on player 1's link port, while no Game Boy Link session
// holds it (sgb/gb_barcodeboy.h has the known cards). Scan takes 13 digits,
// connects it, and the card waits until the game asks for one; ReadCount
// goes up as a game takes a card whole. Game: the loaded cart's name when
// it reads the Barcode Boy, else NULL.
bool S9xSGBBarcodeBoyHasPort(void);
void S9xSGBBarcodeBoyConnect(bool on);
bool S9xSGBBarcodeBoyConnected(void);
bool S9xSGBBarcodeBoyScan(const char *code);
bool S9xSGBBarcodeBoyPending(void);
const char *S9xSGBBarcodeBoyLastCode(void);
unsigned S9xSGBBarcodeBoyReadCount(void);
const char *S9xSGBBarcodeBoyGame(void);
// Barcode Taisen Bardigun's card reader, on the same port (sgb/gb_bardigun.h).
// The calls match the Barcode Boy's; Scan also takes an 8-digit EAN-8, and
// connecting either scanner unplugs the other.
void S9xSGBBardigunConnect(bool on);
bool S9xSGBBardigunConnected(void);
bool S9xSGBBardigunScan(const char *code);
bool S9xSGBBardigunPending(void);
const char *S9xSGBBardigunLastCode(void);
unsigned S9xSGBBardigunReadCount(void);
const char *S9xSGBBardigunGame(void);
// Nintendo's Mobile Adapter GB on the same port, for Game Boy Color games,
// with a built-in server instead of a network (sgb/gb_mobile.h). Connecting
// it unplugs a card scanner. Paths: its config memory file and the folder
// the server's files come from.
void S9xSGBMobileConnect(bool on);
bool S9xSGBMobileConnected(void);
void S9xSGBMobileSetPaths(const char *config, const char *root);
// The Game Boy Printer on the same port (sgb/gb_printer.h); connecting it
// unplugs the devices above. The paper is one 8-bit grey strip 160 pixels wide:
// Rows grows while a print comes out, Revision changes with its contents.
void     S9xSGBPrinterConnect(bool on);
bool     S9xSGBPrinterConnected(void);
unsigned S9xSGBPrinterPaperRevision(void);
int      S9xSGBPrinterPaperRows(void);
unsigned S9xSGBPrinterPaperTrimmed(void);
void     S9xSGBPrinterPaperCopy(std::vector<uint8_t> &out);
void     S9xSGBPrinterTearOff(void);
bool     S9xSGBPrinterPrinting(void);
int      S9xSGBPrinterProgress(void);
void     S9xSGBPrinterHurry(void);
bool     S9xSGBPrinterFeed(void);         // its FEED button
bool     S9xSGBPrinterSelfTest(void);     // the printer's own test print
void     S9xSGBPrinterSetPower(bool on);  // its POWER switch
bool     S9xSGBPrinterPower(void);
void     S9xSGBPrinterSetInstant(bool on);   // no print time: each print finishes at once
void     S9xSGBPrinterSetFault(int fault);   // SGB::PrinterFault: 0 none, 1-4 the manual's errors
int      S9xSGBPrinterGetFault(void);
unsigned S9xSGBPrinterCuts(void);
void S9xSGBSplitSetJoypad(int player /*2..SGB_MAX_LINK_PLAYERS*/, uint16_t snes_pad_mask);
// Players 6+ past the frontend's SNES pads: their own Joypad #N, handed in
// once per host frame; present = that pad is enabled.
void     S9xSGBSplitSetOwnPad(int player /*6..*/, bool present, uint16_t snes_pad_mask);
// Push Joypad #5 once per host frame, then read each seat 5+ from here: its
// own pad when present, else Faceball's ring replays Joypad #5 (each seat
// (player-4)*kEchoStep frames behind, zero today: the bots move in unison).
void     S9xSGBSplitEchoPush(uint16_t pad);
uint16_t S9xSGBSplitSeatPad(int player /*5..SGB_MAX_LINK_PLAYERS*/);
// Debug peek at a seat's WRAM/HRAM (player 1 = primary). Returns 0xFF
// outside $C000-$DFFF / $FF80-$FFFE. Harness diagnostics only.
uint8_t  S9xSGBSplitPeek(int player, uint16_t addr);
void S9xSGBSplitRunFrame(void);

// Faceball ring stage warnings, once per host frame. RunFrame calls it
// itself; BIOS mode never reaches RunFrame and must call it directly.
void S9xSGBSplitRingWatch(void);

// Power-cycle the seats with the master. The SGB BIOS resets the GB partway
// through its boot; without this only the master reboots and the seats keep
// the head start that puts them ahead for the rest of the session.
void S9xSGBSplitResetSeats(void);

// Seat cores for the BIOS-mode soft-reset checkpoint. They are not in
// snes9x's freeze, and the unfreeze cold-resets them, so without these a
// warm restart drops every seat back to the cart while the master resumes
// mid-game. Only capture while S9xSGBSplitCheckpointable() — the shared
// ring/hub state is rebuilt on load, which is exact only when the cable
// has not arbitrated yet.
bool    S9xSGBSplitCheckpointable(void);
size_t  S9xSGBSplitStateSize(void);
bool    S9xSGBSplitStateSave(uint8_t *buf, size_t cap);
bool    S9xSGBSplitStateLoad(const uint8_t *buf, size_t size);

// Link session save states. Each seat's Game Boy is saved beside the master's
// state file as "<file>_p<player>". Masks have bit N set for player N.
void     S9xSGBSplitSeatStatePath(const char *state_file, int player, char *out, size_t cap);
// After the master's save: every seat, and the cable when the session is whole.
unsigned S9xSGBSplitSaveSeatStates(const char *state_file);
// Before a master load that power-cycles the seats (BIOS mode): seats without a
// file of their own then resume where they were. false lets go of them.
void     S9xSGBSplitHoldSeats(bool hold);
// After the master's load: every seat with a file. All of one save point
// restores the cable mid-byte; otherwise the cable plays on. `missing` = seats
// present with no usable file.
unsigned S9xSGBSplitLoadSeatStates(const char *state_file, unsigned *missing);
// One player's Game Boy alone (2..SGB_MAX_LINK_PLAYERS); the rest of the table plays on.
bool     S9xSGBSplitSaveSeatState(int player, const char *path);
bool     S9xSGBSplitLoadSeatState(int player, const char *path);
// The whole table's picture from a session save (every player's screen tiled),
// malloc'd for the caller to free; false when the slot has none.
bool     S9xSGBSplitStatePreview(const char *state_file, uint16_t **image, int *w, int *h);

// Player p's Game Boy (2..SGB_MAX_LINK_PLAYERS) power-cycled: unplugged, rebooted, plugged back
// (an unlinked seat stays off). False for a seat on a machine of its own.
bool     S9xSGBSplitResetSeat(int player);

// Apply Cheats per seat: the master's enabled cheat codes, applied to that
// seat's Game Boy each frame too. Only a seat on the master's own cart can.
struct SgbSeatCheat { uint32_t address; uint8_t byte; bool conditional; uint8_t cond_byte; };
bool     S9xSGBSplitSeatCanCheat(int player);
bool     S9xSGBSplitSeatCheats(int player);
bool     S9xSGBSplitSetSeatCheats(int player, bool on);   // off puts the replaced bytes back
// Once a frame with every enabled code (none: cheats off), after the master's.
void     S9xSGBSplitApplySeatCheats(const SgbSeatCheat *cheats, size_t count);
// "players 1-4", "players 1 and 3", "player 2".
void     S9xSGBSplitPlayersText(unsigned mask, char *out, size_t cap);
void S9xSGBSplitBlitScreen(uint16_t *dest, uint32_t pitch_pixels);
// One seat's frame (160x144) for its window. In BIOS mode the frame is the
// snapshot the measured pane delay selects; false = the seat has nothing of
// its own yet (master mid-boot) and its window should keep the master's pane.
bool S9xSGBSplitCopySeatFrame(int player /*2..4*/, uint16_t *dest);

// BIOS-mode pane-sync instrument. The master's pane crosses the ICD2 ring,
// the BIOS's VRAM lifts and the SNES PPU before it is seen; the seats' panes
// do not. MeasurePaneSync matches the presented SNES pane (per 8-pixel band)
// against recent master frames to find the frame age actually on screen, and
// derives the snapshot age seats present at so both show the same moment.
// Call once per host frame with the frame being presented.
struct SgbPaneSync
{
	bool     valid;         // a resolved measurement exists this frame
	uint32_t newest_frame;  // master frames completed at measure time
	int      lag_min;       // newest - matched frame, best band
	int      lag_max;       // newest - matched frame, worst band
	int      conf_pct;      // mean best-match percentage across bands
	int      seat_delay;    // snapshot age seats present at (frames)
	char     band_map[19];  // per-band lag digit, '=' ambiguous, '?' no match
};
void S9xSGBSplitMeasurePaneSync(const uint16_t *snes_frame, uint32_t pitch_pixels);
void S9xSGBSplitGetPaneSync(SgbPaneSync *out);
// Trace comparator: our decoded SGB palettes vs the BIOS's rendered truth.
void S9xSGBDebugSgbCompare(const uint16_t *snes_frame, uint32_t pitch_pixels,
                           const uint16_t *cgram);
// The primary core's decoded SGB state, for debug tooling.
namespace SGB { struct SgbState; struct PacketState; }
const SGB::SgbState *S9xSGBGetSgbState(void);
// Per-seat (1..N, 1 = primary). Null when that seat is not running.
const SGB::SgbState *S9xSGBSplitGetSgbState(int player);
const SGB::PacketState *S9xSGBGetPacketState(void);
int  S9xSGBSplitScreenWidth(void);
int  S9xSGBSplitScreenHeight(void);
void S9xSGBSplitLoadBatteries(const char *battery_base_path);
void S9xSGBSplitSaveBatteries(const char *battery_base_path);

// Accumulator-based SNES→GB cycle stepping for BIOS mode. Call per
// SNES opcode (or per H event) with the number of SNES master cycles
// just consumed. Internally divides by 5 (SGB1 clock ratio) and steps
// the GB core by the resulting GB T-cycle count, carrying the fractional
// remainder to the next call. Much finer-grained than per-scanline
// batch stepping — the BIOS's $B9BE row-diff check needs continuous
// row advancement to progress.
void S9xSGBTickSnes(int snes_master_cycles);
void S9xSGBResetClockSync(void);

// Coroutine-style mid-opcode catch-up. Call with current CPU.Cycles
// before every ICD2 register read/write and at end of each SNES
// opcode iteration. Internally tracks the last-synced anchor cycle;
// compensates for SNES scanline wrap using the h_max value set via
// S9xSGBSetHMax(). The GB core is always caught up to the SNES's
// exact master-cycle position before the host side reads $6000/
// $6002/etc., so cross-domain reads reflect the most recent GB PPU
// state — matches bsnes's libco thread sync-point semantics without
// the coroutine runtime.
void S9xSGBSyncToSnesCycle(int32_t cpu_cycles);

// Tell sgb.cpp the SNES scanline period (Timings.H_Max) so it can
// recover from CPU.Cycles wrap. Call once per frame from cpuexec.
// Kept out of S9xSGBSyncToSnesCycle's signature so getset.h inlines
// don't have to see the STimings struct.
void S9xSGBSetHMax(int32_t h_max);

// Reset the sync anchor to the given SNES cycle. Call at known-good
// restart points — start of each SNES frame, just after $6003 bit-7
// release (since Reset() zeroes the GB state). Without a reset, a
// stale anchor from before a scanline wrap can make the first delta
// appear huge (or negative beyond h_max correction).
void S9xSGBResetSyncAnchor(int32_t cpu_cycles);

// GB PPU scanline-event hooks used to advance the SGB row/bank counters
// exposed at $6000. Call at HBlank end of each visible line (mode 0 →
// mode 2 transition for lines 0..142) and at VBlank entry (line 143 →
// 144 transition). Benign no-ops in BIOS-less mode.
void S9xSGBOnPpuHBlank(void);
void S9xSGBOnPpuVBlank(void);
// Monotonic count of completed GB frames (PPU VBlank entries), valid in both
// BIOS and BIOS-less modes. The frame-blend hook reads it to pair frames
// correctly across the GB↔SNES refresh-rate beat. See g_gb_vblank_count.
uint32_t S9xSGBGetGBFrameCount(void);
uint32_t S9xSGBGetPacketCount(void);
// Source-layer tag values stored per pixel in the GB layer map (see GBLayerMask).
enum GBPixelLayer
{
	GB_PIXEL_BG     = 0,
	GB_PIXEL_WINDOW = 1,
	GB_PIXEL_OBJ    = 2,  // sprite

	// Flag beside the layer on a mono sprite pixel: it took OBP1 rather
	// than OBP0. That is all that separates the two Game Boy sprite
	// palettes once the shade is in the frame buffer, so mask a layer
	// value with GB_PIXEL_LAYER before comparing it.
	GB_PIXEL_OBJ_PAL1 = 4,
	// On a BG/window pixel: its map tile is an odd square of a checkerboard
	// ((column ^ row) & 1), for Toggle Backdrop's checker on hidden layers.
	GB_PIXEL_CHECKER  = 8,
	GB_PIXEL_LAYER    = 3
};

// Per-pixel source-layer map for the current GB frame (160x144), values per
// GBPixelLayer. nullptr when no ROM is loaded. See Emulator::GBLayerMask.
const uint8_t *S9xSGBGetGBLayerMask(void);
// Toggle Backdrop's checker in the last frame drawn: whether GFX.Screen's pixel at (x, y)
// is a checker square (a hidden GB layer), so a screenshot can make it transparent.
bool S9xSGBScreenTransparentAt(int x, int y);
bool S9xSGBScreenHasTransparency(void);
// Re-apply the per-title auto frame-blend selection (see Emulator::ApplyAutoBlend);
// used by the UI when the Auto toggle changes mid-session.
void S9xSGBApplyAutoBlend(void);

// True when the loaded cart runs in Game Boy Color mode (color output).
bool S9xSGBIsCgb(void);
// See Emulator::IsCgbRender / CgbColorFB.
bool S9xSGBIsCgbRender(void);
const uint16_t *S9xSGBGetCgbColorFB(void);

// -1 auto (cart header), 0 force DMG, 1 force CGB. Call before S9xSGBLoadROM*.
void S9xSGBSetCgbOverride(int mode);

// Super Game Boy Color: keep CGB rendering on while the SNES-side SGB2 BIOS
// drives the session — SGB border plus real CGB color, which real hardware
// can't do. Pairs with S9xSGBOverlayCgbScreen. Call before S9xSGBLoadROM*.
void S9xSGBSetSgbc(bool enabled);
bool S9xSGBSgbcActive(void);
// See Emulator::PrepareSgbcCart / SgbcPatchName.
void S9xSGBPrepareSgbcCart(void);
const char *S9xSGBSgbcPatchName(void);
// See Emulator::PrepareBiosCart / SgbPatchName.
void S9xSGBPrepareBiosCart(void);
const char *S9xSGBSgbPatchName(void);
void S9xSGBSetSgbcTable(bool enabled);

// Cart-header flags $0143 (CGB) and $0146 (SGB); either pointer may be null.
// Returns false with both zeroed when no GB cart is loaded.
bool S9xSGBGetCartFlags(unsigned char *cgb_flag, unsigned char *sgb_flag);

// ---- Debug viewer accessors (GB/GBC/SGB tile/tilemap/sprite viewers) --------
struct SgbPpuRegs
{
	uint8_t lcdc, stat, scy, scx, ly, lyc, bgp, obp0, obp1, wy, wx, vbk;
};

// VRAM is 0x4000 bytes: bank 0 at [0..0x1FFF], bank 1 (CGB) at [0x2000..0x3FFF].
const uint8_t  *S9xSGBGetVRAM(void);
const uint8_t  *S9xSGBGetOAM(void);            // 0xA0 bytes
const uint8_t  *S9xSGBGetCgbBgPal(void);       // 64 bytes, CGB BG palette RAM
const uint8_t  *S9xSGBGetCgbObjPal(void);      // 64 bytes, CGB OBJ palette RAM
const uint16_t *S9xSGBGetActivePalettes(void); // 16 RGB555 (4 SGB palettes x 4)
const uint8_t  *S9xSGBGetAttrMap(void);        // 360 bytes (20x18 SGB cells)
void            S9xSGBGetPpuRegs(struct SgbPpuRegs *out);

// Live-frame layer visibility (0=BG, 1=window, 2=OBJ) — debug show/hide.
void S9xSGBSetLayerEnabled(int layer, bool enabled);
// Emulator Hacks toggle: keep every OAM-scan hit for a scanline instead of
// the hardware 10, so sprite-dense lines stop shedding their highest-index
// objects. Rendering only — mode-3 length still bills the hardware cap.
void S9xSGBSetNoSpriteLimit(bool enabled);
bool S9xSGBGetLayerEnabled(int layer);

// Capture a drawn GB scanline (160 palette indices, 0..3) into the SGB
// char-transfer ring. Call immediately after RenderScanline; writes to
// lcd_ring[sgb_bank] at row (sgb_row & 7). Benign no-op in BIOS-less mode.
void S9xSGBCaptureScanline(const unsigned char *pixels);
void S9xSGBSetJoypad(uint16_t snes_pad_mask);
void S9xSGBOnJoyserWrite(uint8_t value);
// Same, for the core that owns the memory doing the write — a split-screen
// seat sniffs its own packets, not the primary's. Null owner is a no-op.
void S9xSGBOnJoyserWriteCore(void *core, uint8_t value);
bool S9xSGBIsActive(void);

// MBC7 tilt keys (Kirby Tilt 'n' Tumble, Command Master): the held
// S9X_GB_TILT_* bits, each tilting the console by `percent` of 1 g.
#define S9X_GB_TILT_LEFT  0x01
#define S9X_GB_TILT_RIGHT 0x02
#define S9X_GB_TILT_UP    0x04
#define S9X_GB_TILT_DOWN  0x08
void S9xSGBSetTiltKeys(unsigned dirs, int percent);
// What tilts the console besides the keys: nothing, an analog stick
// (x, y in -1..1, a full push = `percent` of 1 g) or a controller's
// accelerometer (x, y in g, scaled by `percent`). +x = left side down,
// +y = top side down.
#define S9X_GB_TILT_SRC_KEYS   0
#define S9X_GB_TILT_SRC_STICK  1
#define S9X_GB_TILT_SRC_MOTION 2
void S9xSGBSetTiltAnalog(int source, float x, float y, int percent);
// Where those inputs hold the console, in g: what S9xSGBTiltFrame steers to.
void S9xSGBTiltTarget(unsigned dirs, int key_percent, int source, float ax, float ay, int analog_percent, float *x, float *y);
// The word the cart's sensor reads at a tilt of g.
unsigned S9xSGBTiltSensorWord(float g);
// The flick that pops Kirby into the air: the top edge snapped up for a
// moment, on top of whatever tilt is held.
void S9xSGBTiltFlip(void);
// Once per frame: feeds the keys' tilt to the cart.
void S9xSGBTiltFrame(void);
// The loaded cart has a tilt sensor (MBC7).
bool S9xSGBCartHasTilt(void);

// MBC5 rumble carts: call once per emulated frame; the getter is the share
// of the last frame the motor ran, 0-15.
void     S9xSGBRumbleFrame(void);
unsigned S9xSGBGetRumble(void);

// Composite the current frame (border + GB screen + mask mode) into a
// 256 × 224 BGR555 buffer. `pitch_pixels` is the stride in uint16_t
// units. Call after S9xSGBRunFrame.
void S9xSGBBlitScreen(uint16_t *dest, uint32_t pitch_pixels);
void S9xSGBBlitScreenGB(uint16_t *dest, uint32_t pitch_pixels);
constexpr uint32_t SGB_GB_SCREEN_W = 160;
constexpr uint32_t SGB_GB_SCREEN_H = 144;

// BIOS-mode border overlay. In BIOS mode the SNES 65816 runs the SGB2
// BIOS, which renders its OWN device-frame border into GFX.Screen via
// normal SNES BG layers. Once the loaded GB game uploads a custom
// border via PCT_TRN/CHR_TRN (captured by our framebuffer-capture
// path even in BIOS mode), this routine overlays our captured border
// onto GFX.Screen — but ONLY the outer ring, leaving the central
// 20×18 GB area at offset (48,40) untouched so the BIOS's authentic
// GB rendering stays visible. No-op if no custom border has been
// captured yet (the BIOS's default frame stays).
//   `dest`         — must point at a 256-wide BGR555 buffer (typically
//                    GFX.Screen).
//   `pitch_pixels` — uint16 stride per row.
// Wired into S9xEndScreenRefresh AFTER FLUSH_REDRAW (which finalizes
// the PPU output into GFX.Screen) and BEFORE S9xDisplayMessages, so
// the overlay isn't clobbered by the PPU blit and the snes9x OSD
// still draws on top.
void S9xSGBOverlayBiosBorder(uint16_t *dest, uint32_t pitch_pixels);

// BIOS-mode half of the boot-logo hold — see Emulator::OverlayBootLogo.
void S9xSGBOverlayBootLogo(uint16_t *dest, uint32_t pitch_pixels);

// Super Game Boy Color — see Emulator::OverlayCgbScreen. No-op unless active.
void S9xSGBOverlayCgbScreen(uint16_t *dest, uint32_t pitch_pixels);

// BIOS-mode MASK_EN pane cover — see Emulator::OverlayBiosMask.
void S9xSGBOverlayBiosMask(uint16_t *dest, uint32_t pitch_pixels);
// SGB BIOS mode, Toggle Backdrop: the forced colour on hidden GB layers only.
void S9xSGBOverlayForcedBackdrop(uint16_t *dest, uint32_t pitch_pixels);

// Audio bridge — match snes9x's S9xGetSampleCount / S9xMixSamples
// contract. `count_int16s` is the number of int16 samples (stereo frame
// × 2), returning the number actually drained. speaker_dest, if given, gets
// the cart speaker (HuC3/TAMA5) for the same samples, which the GB volume
// leaves alone (S9xMixCartSpeaker).
int32_t S9xSGBGetSampleCount(void);
int32_t S9xSGBDrainSamples(int16_t *dest, int32_t count_int16s, int16_t *speaker_dest = nullptr);
void    S9xSGBClearSamples(void);
// The host runs faster than normal: fast-forward, or a speed above 100%.
bool    S9xSGBSpedUp(void);
// Host-ring I/O meters in stereo frames (PushSample / ApuDrain sides).
void    S9xSGBGetAudioRingStats(uint32_t *pushed, uint32_t *dropped, uint32_t *drained);
// Cumulative emulated SNES / GB cycles fed through the BIOS-mode slaving.
void    S9xSGBGetCycleMeters(uint64_t *snes, uint64_t *gb);
// Call when the H-event wraps CPU.Cycles (-= H_Max) to keep sync deltas continuous.
void    S9xSGBNotifyScanlineWrap(int32_t h_max);
// Host UI channel toggles (Sound > Channels): bits 0..3 enable GB
// CH1..CH4 (pulse A, pulse B, wave, noise). Not emulation state.
void    S9xSGBSetSoundChannelMask(uint8_t mask);
// Per-channel scope capture for the audio-waveform viewer. Enable while
// the window is open; GetChannelWaveform copies the newest mono samples
// (oldest first) for GB channel 0..3 and returns the count.
void    S9xSGBSetWaveCaptureEnabled(bool enabled);
int32_t S9xSGBGetChannelWaveform(int32_t channel, int16_t *out, int32_t max_samples);
// Recorder tap: samples since *cursor; *cursor = -1 latches to now.
int32_t S9xSGBReadChannelWaveformNew(int32_t channel, int *cursor, int16_t *out, int32_t max_samples);
void    S9xSGBSetAudioRate(int32_t rate_hz);
int32_t S9xSGBGetAudioRate(void);

// Diagnostics — see Emulator::GetAudioClockHz / GetAudioCyclesPerSample.
int32_t S9xSGBGetAudioClockHz(void);
int32_t S9xSGBGetAudioCyclesPerSample(void);
int32_t S9xSGBGetAudioCpsRemainderStep(void);

// Timing knobs — push Settings.GameBoyRunMode and GBClockMultiplier
// into the emulator from snes9x's per-frame dispatch. Both take effect
// from the next RunFrame forward; SetRunMode does NOT implicitly reset
// so applying it mid-game is harmless (but won't rewrite boot-state
// registers until the next Reset).
void    S9xSGBSetRunMode(uint8_t mode /* 0=DMG, 1=SGB1, 2=SGB2 */);
void    S9xSGBSetClockMultiplier(float mul);
// See Emulator::SetForceModel — 0=auto, 1=force DMG, 2=force CGB.
void    S9xSGBSetForceModel(unsigned char m);

// Save-state bridge — snapshot.cpp branches on Settings.SuperGameBoy
// and writes/reads the SGB state directly to/from the save file.
// Format: 4-byte "SGB!" magic + version + payload size + opaque blob.
size_t  S9xSGBStateSize(void);
void    S9xSGBStateSave(uint8_t *buffer);
bool    S9xSGBStateLoad(const uint8_t *buffer, size_t size);

// Fill `buf` with a one-line status snapshot:
//   "SGB PC=abcd T=xxxxxx(+nnnnn) HALT illegal=N"
// Used by cpuexec.cpp's periodic OSD hook to diagnose hangs. `cap`
// is the buffer size; truncated on overflow.
void    S9xSGBGetStatus(char *buf, size_t cap);

// Convenience file I/O wrappers — write the full blob to `filename`,
// or read it back. Return false on I/O error or format mismatch.
bool    S9xSGBSaveStateToFile(const char *filename);
bool    S9xSGBLoadStateFromFile(const char *filename);

// ---- P2 — ICD2 bridge ------------------------------------------------------
// The real SGB cart contains a custom "ICD2" chip that memory-maps a set of
// registers at 0x6000-0x7FFF on the SNES side. The BIOS reads/writes these
// to talk to the GB subsystem on the cart. Our bridge routes those accesses
// into our GB core.
//
// P2b scope: skeleton handlers that track register writes so the BIOS can
// read back consistent values. P2c+ add real semantics (packet FIFO,
// joypad routing, VRAM readback, reset gating).
unsigned char S9xSGBGetICD2 (unsigned short addr);
void          S9xSGBSetICD2 (unsigned char value, unsigned short addr);

// True when the BIOS has released the GB CPU from reset (via the ICD2
// reset register). cpuexec.cpp gates per-frame GB core stepping on this —
// before release the BIOS has sole control of the SNES, after release
// the GB runs in parallel. P2c defines the actual release bit.
bool          S9xSGBBIOSGBIsReleased (void);

// True while synth handshake packets are still queued in the single-slot
// FIFO. cpuexec uses this as an additional gate on GB core stepping —
// real GB packets must not clobber a pending synth packet before the
// BIOS reads it, so the GB is paused until the handshake drains out.
bool          S9xSGBBIOSHandshakePending (void);

bool          S9xSGBBootHandoffCaptured (void);
// True once the cart sent the MASK_EN cancel ending its power-on SGB setup.
bool          S9xSGBBootSetupComplete (void);
// Is the GB window on screen, or masked away by MASK_EN?
bool          S9xSGBScreenVisible (void);

// ---- Integration hooks for RetroAchievements -------------------------------
// Expose the loaded GB ROM so the platform can hash it under the GameBoy /
// GameBoy Color console IDs (the SNES Memory.ROM only holds the SGB BIOS in
// authentic-BIOS mode, and is empty in BIOS-less mode). Returns false if no
// GB ROM is loaded. The buffer is owned by the SGB module and is valid until
// the next LoadROM/Deinit.
bool          S9xSGBGetROMBytes (const unsigned char **out_data, size_t *out_size);

// One-byte read from the GB address space for RetroAchievements memory
// inspection. Reads are done against raw backing storage (WRAM, HRAM,
// cart ROM bank-mapped, cart SRAM bank-mapped) — no I/O side effects,
// no interrupt or PPU bus contention. `addr` is the rcheevos GameBoy /
// GameBoy Color memory map address (0x0000-0xFFFF for native space,
// 0x10000-0x33FFF for the extended SRAM/CGB-WRAM bank window). Returns
// 0 for unmapped or out-of-range addresses.
unsigned char S9xSGBPeekRAByte (unsigned int addr);

// Cheat-engine GB memory access — see Emulator::CheatRead/CheatWrite.
unsigned char S9xSGBCheatRead (unsigned int addr);
void          S9xSGBCheatWrite (unsigned int addr, unsigned char value);
unsigned char *S9xSGBCheatWRAMPtr (unsigned int *size);
unsigned char *S9xSGBCheatSRAMPtr (unsigned int *size);
unsigned char *S9xSGBCheatHRAMPtr (unsigned int *size);
const unsigned char *S9xSGBCheatROMPtr (unsigned int *size);

bool S9xSGBHasBattery(void);
bool S9xSGBSaveBatteryToPath(const char *path);
bool S9xSGBLoadBatteryFromPath(const char *path);
bool S9xSGBTakeSramDirty(void);
// The loaded cart keeps a clock (MBC3 with its RTC, HuC3 or TAMA5). The battery
// save carries it; Settings.GBRTCSeparate / GBRTCOff / GBRTCTime shape how.
bool S9xSGBCartHasClock(void);
// The loaded cart has its own speaker (HuC3 or TAMA5); Sound Settings'
// Speaker volume (S9xCartSpeakerVolume) sets its level.
bool S9xSGBCartHasSpeaker(void);

// Raw cart battery-RAM pointer + size, for hosts that persist save RAM via a
// memory-region API (e.g. libretro's RETRO_MEMORY_SAVE_RAM). nullptr / 0 when
// the loaded cart has no battery-backed SRAM.
unsigned char *S9xSGBGetSRAM(void);
size_t         S9xSGBGetSRAMSize(void);

#endif
