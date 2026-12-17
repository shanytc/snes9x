/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

// The block protocol is the games' own (pokecrystal engine/link/mystery_gift.asm; Sakura
// Taisen GB 10:540C): a hello, then blocks of three messages ($5A + length, the bytes, a
// 16-bit sum), each answered by a one-byte status ($6C = fine). What each pet sends, and
// the gaps it leaves, come from GBE+'s recordings of both pets talking to Pokemon Crystal
// and Sakura Taisen GB (data/bin/infrared/*_db.bin), which hold both sides of the talk.

#include "gb_irpet.h"
#include "gb_cart.h"
#include "gb_memory.h"
#include "gb_ppu.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

namespace SGB {

namespace {

// Message shapes, as the games' sender makes them on a 65536 Hz timer (64 dots a tick):
// the fast timer interrupts every 2 ticks, the bit timer every 12.
constexpr int64_t kFast      = 128;
constexpr int64_t kPulse     = 4 * kFast;                    // hello, preamble and end pulses
constexpr int64_t kHelloGap  = 20 * kFast;
constexpr int64_t kBitOn     = 4 * 64;
constexpr int64_t kCell0     = 12 * 64, kCell1 = 24 * 64;    // one bit: its pulse to the next one's
constexpr int64_t kPreToBit  = kPulse + kHelloGap + 7 * kFast;   // a preamble to the first bit
constexpr int64_t kPreToEnd  = kPulse + kHelloGap + kFast;       // a preamble to the end, no bytes
constexpr int64_t kMessageGap = 20 * kFast;                  // an end pulse to the next preamble

// The gaps the pets leave before they send, after the last pulse before it.
constexpr int64_t kGapReplyToBlock = 8600;    // the console's hello reply -> the first message
constexpr int64_t kGapAckToBlock   = 10540;   // the console's status -> the next block
constexpr int64_t kGapBlockToAck   = 10270;   // the console's block -> the pet's status
constexpr int64_t kGapHelloToReply = 7750;    // the console's hello -> the pet's reply
constexpr int64_t kGapAckToHello[kIrPets] = { 10000, 12900 };   // the pet's own status -> its hello

// The console's sensor, as for another console's LED: a pulse [on, off) reads as
// [on + rise, off + fall).
constexpr int64_t kRiseDots = 24;
constexpr int64_t kFallDots = 40;

// Reading the console: its bit pulses are 4 ticks, the others 4 fast interrupts; a bit
// is 1 when its pulse is 18 ticks or more from the next one (the games' threshold).
constexpr int64_t kLongPulse = 6 * 64;
constexpr int64_t kOneCell   = 18 * 64;
// A console quiet this long has given up (it waits at most 256 fast interrupts itself).
constexpr int64_t kQuietDots = 419430;   // 100 ms

constexpr uint8_t kMessagePrefix = 0x5A;
constexpr uint8_t kStatusOkay    = 0x6C;

enum class Op : uint8_t { Hello, Reply, Block, Ack, WaitReply, WaitAck, WaitHello, WaitBlock };
// Block: what to send. WaitBlock: what to make of it.
enum : uint8_t { kAny, kPrefix, kEmpty, kRecord, kEcho, kKeepReply };
struct Step { Op op; uint8_t arg; };

#define PET_SENDS(x) { Op::Hello, 0 }, { Op::WaitReply, 0 }, { Op::Block, x }, { Op::WaitAck, 0 }, \
                     { Op::Block, kEmpty }, { Op::WaitAck, 0 }
#define PET_TAKES(x) { Op::WaitHello, 0 }, { Op::Reply, 0 }, { Op::WaitBlock, x }, { Op::Ack, 0 }, \
                     { Op::WaitBlock, kEmpty }, { Op::Ack, 0 }

// Mystery Gift as the side that starts: the region prefix out and the console's answer
// back, the pet's record, then the console's prefix (answered with the console's own
// answer), its record, and an empty block to close.
const Step kPikachuSteps[] =
{
	PET_SENDS(kPrefix), PET_TAKES(kKeepReply), PET_SENDS(kRecord),
	PET_TAKES(kAny),    PET_SENDS(kEcho),      PET_TAKES(kAny),
	{ Op::Hello, 0 }, { Op::WaitReply, 0 }, { Op::Block, kEmpty }, { Op::WaitAck, 0 },
};
// Sakura Taisen GB: $B7 out and back, then the pet's record.
const Step kSakuraSteps[] = { PET_SENDS(kPrefix), PET_TAKES(kAny), PET_SENDS(kRecord) };

#undef PET_SENDS
#undef PET_TAKES

const char *const kPetNames[kIrPets] = { "Pokemon Pikachu 2", "Pocket Sakura" };

// Watts to the index into the games' Mystery Gift item table (identical in every version).
struct WattTier { int from; uint8_t index; const char *item; };
const WattTier kWattTiers[] =
{
	{   0, 0x0D, "Eon Mail" },  { 100, 0x00, "Berry" },         { 200, 0x09, "Bitter Berry" },
	{ 300, 0x13, "Great Ball" }, { 400, 0x15, "Max Repel" },    { 500, 0x17, "Ether" },
	{ 600, 0x10, "Miracle Berry" }, { 700, 0x11, "Gold Berry" }, { 800, 0x16, "Elixir" },
	{ 900, 0x12, "Revive" },    { 999, 0x22, "Rare Candy" },
};

const WattTier &TierFor(int watts)
{
	const WattTier *t = &kWattTiers[0];
	for (const WattTier &w : kWattTiers)
		if (watts >= w.from) t = &w;
	return *t;
}

// The Pocket Sakura record recorded with 1 point; the game reads the points (bytes 0-1),
// the step total (bytes 8-10, BCD) and bit 4 of byte $37.
const uint8_t kSakuraRecord[61] =
{
	0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x03, 0x21, 0x00, 0x08, 0x24, 0x00, 0x08, 0x24, 0xFF, 0xFF,
	0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
	0xFF, 0xFF, 0xFF, 0x00, 0x17, 0x09, 0x80, 0x00, 0x49, 0x49, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10,
	0x00, 0x00, 0x07, 0x00, 0x00, 0x40, 0x00, 0x00, 0x80, 0x20, 0x04, 0x00, 0x00,
};

uint8_t Bcd(int v) { return static_cast<uint8_t>(((v / 10) % 10) << 4 | (v % 10)); }

struct Session
{
	bool        active = false;
	int         pet = -1;
	const Step *steps = nullptr;
	int         count = 0, at = 0;
	int64_t     start = 0;     // when the transfer began
	int64_t     mark = 0;      // where the last unit ended: its last pulse's fall
	int64_t     heard = 0;     // the console's last edge, or when listening began
	std::vector<int64_t> tx;   // the pet's LED: on, off, on, off, ...
	std::vector<int64_t> rise, fall;   // the console's pulses in the unit being read
	bool        led = false;   // the console's LED
	uint8_t     prefix = 0, reply = 0;
	std::vector<uint8_t> record;
	char        done[80] = "";
};

const Memory *g_face = nullptr;
int           g_pet = -1;
int           g_watts = 1, g_points = 1, g_steps = 0;
Session       g_s;
void        (*g_notify)(const char *) = nullptr;

int AutoPet(const Memory &m)
{
	if (!m.cart || m.cart->rom.size() < 0x150) return -1;
	static const struct { const char code[4]; int pet; } kRows[] =
	{
		{ "AAU", kIrPetPikachu2 },       // Pokemon Gold
		{ "AAX", kIrPetPikachu2 },       // Pokemon Silver
		{ "BYT", kIrPetPikachu2 },       // Pokemon Crystal
		{ "BXT", kIrPetPikachu2 },       // Pocket Monsters Crystal (Japan)
		{ "BRJ", kIrPetPocketSakura },   // Sakura Taisen GB
	};
	for (const auto &r : kRows)
		if (std::memcmp(&m.cart->rom[0x13F], r.code, 3) == 0) return r.pet;
	return -1;
}

void Notify(const char *what)
{
	char text[96];
	std::snprintf(text, sizeof text, "%s: %s", kPetNames[g_s.pet], what);
	if (g_notify) g_notify(text);
}

void Stop(const char *why)
{
	if (!g_s.active) return;
	g_s.active = false;
	g_s.tx.clear();
	if (why) Notify(why);
}

void Pulse(int64_t on, int64_t len)
{
	g_s.tx.push_back(on);
	g_s.tx.push_back(on + len);
}

// Each returns where its last pulse ends.
int64_t SendHello(int64_t t)
{
	Pulse(t, kPulse);
	Pulse(t + kPulse + kHelloGap, kPulse);
	return t + 2 * kPulse + kHelloGap;
}

int64_t SendMessage(int64_t t, const uint8_t *data, size_t n)
{
	Pulse(t, kPulse);
	if (!n)
	{
		Pulse(t + kPreToEnd, kPulse);
		return t + kPreToEnd + kPulse;
	}
	int64_t r = t + kPreToBit;
	for (size_t i = 0; i < n; ++i)
		for (int b = 7; b >= 0; --b)   // most significant bit first
		{
			Pulse(r, kBitOn);
			r += ((data[i] >> b) & 1) ? kCell1 : kCell0;
		}
	Pulse(r, kPulse);
	return r + kPulse;
}

int64_t SendBlock(int64_t t, const std::vector<uint8_t> &data)
{
	const uint8_t head[2] = { kMessagePrefix, static_cast<uint8_t>(data.size()) };
	unsigned sum = head[0] + head[1];
	for (uint8_t b : data) sum += b;
	const uint8_t check[2] = { static_cast<uint8_t>(sum), static_cast<uint8_t>(sum >> 8) };
	t = SendMessage(t, head, 2);
	t = SendMessage(t + kMessageGap, data.data(), data.size());
	return SendMessage(t + kMessageGap, check, 2);
}

// The console's whole messages so far: preamble, bits, end. false: not messages.
bool Messages(std::vector<std::vector<uint8_t>> &out)
{
	out.clear();
	const size_t n = g_s.fall.size();
	size_t i = 0;
	while (i < n)
	{
		if (g_s.fall[i] - g_s.rise[i] < kLongPulse) return false;   // no preamble
		size_t j = i + 1;
		while (j < n && g_s.fall[j] - g_s.rise[j] < kLongPulse) ++j;
		if (j >= n) return true;   // the end pulse is still to come
		const size_t bits = j - i - 1;
		if (bits % 8) return false;
		std::vector<uint8_t> bytes(bits / 8, 0);
		for (size_t k = 0; k < bits; ++k)
			if (g_s.rise[i + 2 + k] - g_s.rise[i + 1 + k] >= kOneCell)
				bytes[k / 8] |= static_cast<uint8_t>(0x80 >> (k % 8));
		out.push_back(bytes);
		i = j + 1;
	}
	return true;
}

void Advance();

// The unit being read is whole at t.
void Heard(int64_t t)
{
	g_s.mark = t;
	g_s.rise.clear();
	g_s.fall.clear();
	++g_s.at;
	Advance();
}

void Parse(int64_t t)
{
	const Step &st = g_s.steps[g_s.at];
	if (st.op == Op::WaitReply || st.op == Op::WaitHello)
	{
		if (g_s.fall.size() == 2) Heard(t);
		return;
	}
	std::vector<std::vector<uint8_t>> msg;
	if (!Messages(msg)) return Stop("garbled signal");
	if (st.op == Op::WaitAck)
	{
		if (msg.empty()) return;
		if (msg[0].size() != 1 || msg[0][0] != kStatusOkay) return Stop("the game reported an error");
		return Heard(t);
	}
	if (msg.size() < 3) return;
	unsigned sum = 0;
	for (int k = 0; k < 2; ++k)
		for (uint8_t b : msg[k]) sum += b;
	if (msg[0].size() != 2 || msg[0][0] != kMessagePrefix || msg[0][1] != msg[1].size() ||
	    msg[2].size() != 2 || static_cast<unsigned>(msg[2][0] | msg[2][1] << 8) != (sum & 0xFFFF))
		return Stop("garbled block");
	if (st.arg == kEmpty && !msg[1].empty()) return Stop("unexpected block");
	if (st.arg == kKeepReply)
	{
		if (msg[1].size() != 1) return Stop("unexpected block");
		g_s.reply = msg[1][0];
	}
	Heard(t);
}

// Sends what the pet sends next, up to where it listens again.
void Advance()
{
	while (g_s.active && g_s.at < g_s.count)
	{
		const Step &st = g_s.steps[g_s.at];
		const Op before = g_s.at ? g_s.steps[g_s.at - 1].op : Op::Hello;
		int64_t t = g_s.mark;
		switch (st.op)
		{
		case Op::Hello:
			if (g_s.at) t += kGapAckToHello[g_s.pet];
			g_s.mark = SendHello(t);
			break;
		case Op::Reply:
			g_s.mark = SendHello(t + kGapHelloToReply);
			break;
		case Op::Block:
		{
			t += before == Op::WaitReply ? kGapReplyToBlock : kGapAckToBlock;
			std::vector<uint8_t> data;
			if (st.arg == kPrefix)      data.assign(1, g_s.prefix);
			else if (st.arg == kEcho)   data.assign(1, g_s.reply);
			else if (st.arg == kRecord) data = g_s.record;
			g_s.mark = SendBlock(t, data);
			break;
		}
		case Op::Ack:
			g_s.mark = SendMessage(t + kGapBlockToAck, &kStatusOkay, 1);
			break;
		default:   // the console's turn
			g_s.heard = g_s.mark;
			g_s.rise.clear();
			g_s.fall.clear();
			return;
		}
		++g_s.at;
	}
	if (g_s.active)
	{
		Notify(g_s.done);
		g_s.active = false;
	}
}

// The clock went back (a reset or a loaded state): the transfer is gone.
bool Rewound(int64_t t)
{
	if (t >= g_s.start) return false;
	g_s.active = false;
	g_s.tx.clear();
	return true;
}

} // anonymous

const char *IrPetName(int pet) { return (pet >= 0 && pet < kIrPets) ? kPetNames[pet] : ""; }

void IrPetFace(const Memory *m, int pet)
{
	if (pet != kIrPetAuto && (pet < 0 || pet >= kIrPets)) { pet = -1; m = nullptr; }
	if (m == g_face && pet == g_pet) return;
	g_face = m;
	g_pet = pet;
	g_s = Session();
}

int IrPetDevice() { return g_pet; }

int IrPetInUse()
{
	if (g_pet != kIrPetAuto) return g_pet;
	return g_face ? AutoPet(*g_face) : -1;
}

void IrPetSetWatts(int watts)   { g_watts = std::clamp(watts, 1, 999); }
void IrPetSetPoints(int points) { g_points = std::clamp(points, 0, 999); }
void IrPetSetSteps(int steps)   { g_steps = std::clamp(steps, 0, 999999); }

const char *IrPetWattItem(int watts) { return TierFor(watts).item; }

bool IrPetSend(const char **why)
{
	const char *dummy;
	if (!why) why = &dummy;
	const int pet = IrPetInUse();
	if (!g_face || !g_face->ppu || !g_face->cart || g_face->cart->rom.size() < 0x150)
		*why = "no game is running";
	else if (pet < 0)
		*why = "no virtual pet works with this game";
	else if (g_s.active)
		*why = "a transfer is already running";
	else
		*why = nullptr;
	if (*why) return false;

	g_s = Session();
	g_s.active = true;
	g_s.pet = pet;
	g_s.start = g_s.mark = g_face->ppu->t_cycles;
	g_s.led = g_face->rp & 0x01;
	if (pet == kIrPetPikachu2)
	{
		// Japanese carts take the $CA prefix and a 6-byte name; the others $96 and 11.
		const bool jp = g_face->cart->rom[0x14A] == 0;
		const uint8_t item = TierFor(g_watts).index;
		g_s.prefix = jp ? 0xCA : 0x96;
		if (jp)   // version 3, no trainer ID, "PIKACHU" in katakana
			g_s.record = { 0x03, 0x00, 0x00, 0x41, 0x85, 0x90, 0xAE, 0x82, 0x50, 0x00, 0x00, item, 0x00, 0x00, 0x00 };
		else      // version 3, no trainer ID, "PIKACHU"
			g_s.record = { 0x03, 0x00, 0x00, 0x8F, 0x88, 0x8A, 0x80, 0x82, 0x87, 0x94, 0x50, 0x50, 0x50, 0x50,
			               0x00, 0x00, item, 0x00, 0x00, 0x00 };
		g_s.steps = kPikachuSteps;
		g_s.count = static_cast<int>(sizeof kPikachuSteps / sizeof kPikachuSteps[0]);
		std::snprintf(g_s.done, sizeof g_s.done, "sent %d W (%s)", g_watts, TierFor(g_watts).item);
	}
	else
	{
		g_s.prefix = 0xB7;
		g_s.record.assign(kSakuraRecord, kSakuraRecord + sizeof kSakuraRecord);
		g_s.record[0] = static_cast<uint8_t>(g_points / 100);
		g_s.record[1] = Bcd(g_points % 100);
		const uint8_t steps[3] = { Bcd(g_steps / 10000), Bcd(g_steps / 100 % 100), Bcd(g_steps % 100) };
		std::memcpy(&g_s.record[8], steps, 3);    // the total
		std::memcpy(&g_s.record[11], steps, 3);   // and the history it adds up, one day
		g_s.steps = kSakuraSteps;
		g_s.count = static_cast<int>(sizeof kSakuraSteps / sizeof kSakuraSteps[0]);
		std::snprintf(g_s.done, sizeof g_s.done, "sent %d point%s", g_points, g_points == 1 ? "" : "s");
	}
	Advance();
	return true;
}

bool IrPetBusy() { return g_s.active; }

bool IrPetSeen(const Memory &m)
{
	if (!g_s.active || &m != g_face || !m.ppu || g_s.tx.empty()) return false;
	const int64_t t = m.ppu->t_cycles;
	if (Rewound(t)) return false;
	// The last pulse that has risen at the sensor by now.
	const auto it = std::upper_bound(g_s.tx.begin(), g_s.tx.end(), t - kRiseDots);
	if (it == g_s.tx.begin()) return false;
	const size_t k = static_cast<size_t>(it - g_s.tx.begin() - 1) & ~static_cast<size_t>(1);
	return t < g_s.tx[k + 1] + kFallDots;
}

void IrPetLed(const Memory &m, bool on)
{
	if (!g_s.active || &m != g_face || !m.ppu || on == g_s.led) return;
	const int64_t t = m.ppu->t_cycles;
	if (Rewound(t)) return;
	g_s.led = on;
	const Op op = g_s.steps[g_s.at].op;
	if (op != Op::WaitReply && op != Op::WaitAck && op != Op::WaitHello && op != Op::WaitBlock) return;
	if (t < g_s.mark) return;   // over the pet's own signal
	g_s.heard = t;
	if (on)
	{
		g_s.rise.push_back(t);
		return;
	}
	if (g_s.fall.size() == g_s.rise.size()) return;   // lit before the pet listened
	g_s.fall.push_back(t);
	Parse(t);
}

void IrPetFrame(const Memory &m)
{
	if (!g_s.active || &m != g_face || !m.ppu) return;
	const int64_t t = m.ppu->t_cycles;
	if (Rewound(t) || t - g_s.heard <= kQuietDots) return;
	Stop(g_s.at == 1 ? "no answer (is the game waiting for it?)" : "the game stopped answering");
}

void IrPetSetNotify(void (*fn)(const char *text)) { g_notify = fn; }

} // namespace SGB
