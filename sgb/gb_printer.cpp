/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

// Game Boy Printer. Packets per Pan Docs and Dan Docs; the status bytes and
// print times follow the captures of a real printer in mofosyne's
// GameboyPrinterSniffer (RealCapture).
//
//   88 33, command, compression, length lo/hi, data, checksum lo/hi, 00, 00
//   the last two bytes read back $81 and the status

#include "gb_printer.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>

namespace SGB {

namespace {

enum : uint8_t { kInit = 0x01, kPrint = 0x02, kData = 0x04, kBreak = 0x08, kInquiry = 0x0F };

enum : uint8_t
{
	kChecksumError = 0x01,
	kBusy          = 0x02,
	kFull          = 0x04,   // the image is complete, or being printed
	kUnprocessed   = 0x08,
	kPacketError   = 0x10,
	kPaperJam      = 0x20,
	kOtherError    = 0x40,   // the temperature, to the games
	kLowBattery    = 0x80,
	kFaults        = kPaperJam | kOtherError | kLowBattery
};

enum : uint8_t
{
	kMagic1, kMagic2, kCommand, kCompression, kLengthLo, kLengthHi,
	kPayload, kSumLo, kSumHi, kAlive, kStatus
};

constexpr int kMaxPayload = 640;                 // two rows of 20 tiles
constexpr int kTileRow    = 320;
constexpr int kImageBytes = 8192 / kTileRow * kTileRow;   // 8 KiB of RAM: 160x200
constexpr int kFeedRows   = 18;                  // a 2.64 mm line feed in 0.14-0.15 mm dots
constexpr int kMaxPaper   = 32768;               // rows kept: more than a roll holds

constexpr int32_t kSecond  = 4194304;
constexpr int32_t kTimeout = kSecond / 10;       // idle this long, the printer starts over
constexpr int32_t kJamAfter = 4610000 * 5 / 2;   // two and a half bands
constexpr int32_t kFaultHold = kSecond;          // idle this long, a fault is forgotten until the next print
constexpr int32_t kStart   = kSecond / 40;       // from the print command to reading busy

// What the printer itself remembers; a savestate carries it.
struct State
{
	uint8_t  phase      = kMagic1;
	uint8_t  command    = 0;
	uint8_t  compressed = 0;
	uint8_t  status     = 0;      // as of the last inquiry; other packets read it as it stands
	uint8_t  reply      = 0;      // what the game's byte shifts back
	uint8_t  fault      = 0;      // the kFaults bit that stopped a print
	uint8_t  complete   = 0;      // an empty data packet closed the image
	uint16_t length     = 0;
	uint16_t got        = 0;
	uint16_t sum        = 0;
	uint16_t wire_sum   = 0;
	uint16_t image_len  = 0;
	int32_t  idle       = kTimeout;
	int32_t  left       = 0;      // T-cycles of printing to go
	int32_t  total      = 0;
	uint32_t prints     = 0;      // numbers the print in progress on the paper
	uint8_t  payload[kMaxPayload] = {};
	uint8_t  image[kImageBytes]   = {};
};

constexpr size_t kStateBytes = 6 + 5 * 2 + 4 * 4 + kMaxPayload + kImageBytes;

State g_state;
bool  g_connected = false;
std::atomic<int>      g_fault{ kFaultNone };
std::atomic<unsigned> g_cuts{ 0 };
void (*g_log)(uint8_t, const uint8_t *, int, uint8_t) = nullptr;

// The paper. The frontend may read it from another thread.
struct Sheet { uint32_t print; int64_t born; int rows; std::vector<uint8_t> cut; };

std::mutex           g_lock;
std::vector<uint8_t> g_paper;
unsigned             g_trimmed = 0;   // rows kMaxPaper has cut off its front, ever
std::vector<Sheet>   g_sheets;      // prints not yet settled on the paper, oldest first
uint32_t             g_revision = 0;
int64_t              g_ran      = 0;   // never rewound, unlike the state

// Run-ahead and netplay replay a few frames: a print this fresh comes off the
// paper again when a state from before it loads.
constexpr int64_t kReplay = 70224 * 10;

// Rows of the last sheet still inside the printer.
int Pending()
{
	const State &st = g_state;
	if (st.left <= 0 || st.total <= 0 || g_sheets.empty() || g_sheets.back().print != st.prints) return 0;
	const int rows = g_sheets.back().rows;
	const int left = static_cast<int>((static_cast<int64_t>(rows) * st.left + st.total - 1) / st.total);
	return std::min(left, static_cast<int>(g_paper.size() / kPrinterWidth));   // it may be torn off
}

int Shown() { return static_cast<int>(g_paper.size() / kPrinterWidth) - Pending(); }

void DropLastRows(int rows)
{
	const size_t n = std::min(g_paper.size(), static_cast<size_t>(rows) * kPrinterWidth);
	g_paper.resize(g_paper.size() - n);
	++g_revision;
}

// Density 0-127 burns 25% lighter to 25% darker; from 128 up it is the default.
uint8_t Grey(int shade, uint8_t density)
{
	const int d = (density & 0x80) ? 64 : density;
	const int dark = 85 * shade * (192 + d) / 256;
	return static_cast<uint8_t>(255 - std::min(dark, 255));
}

// T-cycles a print takes. A real printer answers busy to Crystal's 6-frame
// polls 98 times for eight 16-row bands and a feed, 77 for four and three.
int32_t PrintCycles(int feeds, int bands)
{
	return (feeds + bands) * 4610000;
}

void Print(State &st)
{
	const int     sheets  = st.payload[0];
	const int     before  = st.payload[1] >> 4;
	const int     after   = st.payload[1] & 0x0F;
	const uint8_t palette = st.payload[2] ? st.payload[2] : 0xE4;   // 00 is the default too
	const uint8_t density = st.payload[3];
	const int     tiles   = sheets ? st.image_len / kTileRow : 0;
	const int     copies  = sheets ? sheets : 1;

	uint8_t grey[4];
	for (int c = 0; c < 4; ++c) grey[c] = Grey((palette >> (2 * c)) & 3, density);

	std::vector<uint8_t> sheet;
	sheet.reserve(static_cast<size_t>(tiles) * 8 * kPrinterWidth);
	sheet.resize(static_cast<size_t>(before) * kFeedRows * kPrinterWidth, kPrinterFed);
	for (int y = 0; y < tiles * 8; ++y)
	{
		const uint8_t *row = st.image + (y / 8) * kTileRow + (y & 7) * 2;
		for (int x = 0; x < kPrinterWidth; ++x)
		{
			const uint8_t *t   = row + (x / 8) * 16;
			const int      bit = 7 - (x & 7);
			sheet.push_back(grey[((t[0] >> bit) & 1) | (((t[1] >> bit) & 1) << 1)]);
		}
	}
	sheet.resize(sheet.size() + static_cast<size_t>(after) * kFeedRows * kPrinterWidth, kPrinterFed);

	st.image_len = 0;
	st.complete  = 0;
	if (sheet.empty()) return;

	const int rows = static_cast<int>(sheet.size() / kPrinterWidth) * copies;
	st.total = st.left = PrintCycles((before + after) * copies, (tiles + 1) / 2 * copies);
	st.status = kFull;
	++st.prints;

	std::lock_guard<std::mutex> hold(g_lock);
	for (int i = 0; i < copies; ++i) g_paper.insert(g_paper.end(), sheet.begin(), sheet.end());
	if (g_paper.size() > static_cast<size_t>(kMaxPaper) * kPrinterWidth)
	{
		g_trimmed += static_cast<unsigned>(g_paper.size() / kPrinterWidth) - kMaxPaper;
		g_paper.erase(g_paper.begin(), g_paper.end() - static_cast<ptrdiff_t>(kMaxPaper) * kPrinterWidth);
	}
	// Older prints can no longer be replayed; only the newest few matter.
	while (!g_sheets.empty() && g_ran - g_sheets.front().born > kReplay) g_sheets.erase(g_sheets.begin());
	g_sheets.push_back({ st.prints, g_ran, std::min(rows, kMaxPaper), {} });
	++g_revision;
}

// The data packet's tiles, run-length coded or plain, onto the image.
void Store(State &st)
{
	uint8_t out[kMaxPayload];
	int     n = 0;
	if (st.compressed)
	{
		for (int i = 0; i < st.length && n < kMaxPayload;)
		{
			const uint8_t c = st.payload[i++];
			if (c & 0x80)
			{
				if (i >= st.length) break;
				const uint8_t v = st.payload[i++];
				for (int k = (c & 0x7F) + 2; k > 0 && n < kMaxPayload; --k) out[n++] = v;
			}
			else
				for (int k = c + 1; k > 0 && i < st.length && n < kMaxPayload; --k) out[n++] = st.payload[i++];
		}
	}
	else
	{
		n = st.length;
		std::memcpy(out, st.payload, n);
	}
	n = std::min(n, kImageBytes - st.image_len);
	std::memcpy(st.image + st.image_len, out, n);
	st.image_len = static_cast<uint16_t>(st.image_len + n);
}

void StartOver(State &st)
{
	st.fault     = 0;
	st.phase     = kMagic1;
	st.reply     = 0;
	st.status    = 0;
	st.complete  = 0;
	st.image_len = 0;
}

// The print in progress ends here; what is not out yet never comes.
void CutPrint(State &st)
{
	std::lock_guard<std::mutex> hold(g_lock);
	const int rows = Pending();
	st.left = 0;
	if (rows)
	{
		// Kept for a replay of these frames, which starts with the print still going.
		g_sheets.back().cut.assign(g_paper.end() - static_cast<ptrdiff_t>(rows) * kPrinterWidth, g_paper.end());
		DropLastRows(rows);
	}
	++g_cuts;
}

// Batteries and temperature fail a print as it starts; paper jams a little way in.
void CheckFault(State &st)
{
	const int     fault = g_fault;
	const int32_t done  = st.total - st.left;
	const uint8_t bit   = fault == kFaultBattery ? kLowBattery : fault == kFaultJam ? kPaperJam : fault == kFaultTemperature ? kOtherError : 0;
	if (!bit || done < (fault == kFaultJam ? std::min(kJamAfter, st.total / 2) : kStart)) return;
	CutPrint(st);
	st.image_len = 0;
	st.complete  = 0;
	st.fault     = bit;
	st.idle      = 0;
}

// The checksum is in: what the status byte will say. An inquiry looks at the
// printer; the other packets read back what the last one left.
void Judge(State &st)
{
	st.status &= static_cast<uint8_t>(~(kChecksumError | kPacketError));
	if (st.sum != st.wire_sum)          st.status |= kChecksumError;
	else if (st.length > kMaxPayload)   st.status |= kPacketError;
	else if (st.command == kInquiry)
	{
		if (st.fault) st.status = static_cast<uint8_t>(st.fault | kFull);
		else if (st.left > 0) st.status |= st.total - st.left < kStart ? kFull : kFull | kBusy;   // a refused packet's 08 stays
		else             st.status = st.complete ? kFull : 0;
	}
	else if (st.left > 0 && st.command != kBreak)
		st.status |= kFull | kBusy | kUnprocessed;
}

// The status is out: now the packet takes effect.
void Execute(State &st)
{
	if (st.status & (kChecksumError | kPacketError)) return;
	if (st.command == kBreak)
	{
		if (st.left > 0) CutPrint(st);
		StartOver(st);
		return;
	}
	if (st.left > 0) return;   // busy: only an inquiry or a break gets in
	if (st.fault && st.command != kInit) return;

	switch (st.command)
	{
	case kInit:
		StartOver(st);
		break;
	case kData:
		if (st.length)
		{
			Store(st);
			st.complete = 0;
			st.status   = static_cast<uint8_t>((st.status & ~kFull) | kUnprocessed);
		}
		else if (st.image_len)
			st.complete = 1;
		break;
	case kPrint:
		// Ignored until an empty data packet closed the image.
		if (st.length >= 4 && (st.complete || !st.payload[0])) Print(st);
		break;
	default:
		break;
	}
}

void Finished(State &st)
{
	// The last status stays up until the printer is left alone or reset.
	st.left     = 0;
	st.status   = kFull;
	st.complete = 1;
	st.idle     = 0;
}

void Put16(uint8_t *&p, uint16_t v) { *p++ = static_cast<uint8_t>(v); *p++ = static_cast<uint8_t>(v >> 8); }
void Put32(uint8_t *&p, uint32_t v) { Put16(p, static_cast<uint16_t>(v)); Put16(p, static_cast<uint16_t>(v >> 16)); }
uint16_t Get16(const uint8_t *&p) { const uint16_t v = static_cast<uint16_t>(p[0] | (p[1] << 8)); p += 2; return v; }
uint32_t Get32(const uint8_t *&p) { const uint32_t lo = Get16(p); return lo | (static_cast<uint32_t>(Get16(p)) << 16); }

} // anonymous

void PrinterConnect(bool on)
{
	if (on == g_connected) return;
	g_connected = on;
	g_fault     = kFaultNone;
	if (on) return;
	// Unplugged: the print in progress still comes out, the rest is forgotten.
	std::lock_guard<std::mutex> hold(g_lock);
	const uint32_t prints = g_state.prints;
	g_state        = State();
	g_state.prints = prints;
}

bool PrinterConnected() { return g_connected; }

uint32_t PrinterPaperRevision() { std::lock_guard<std::mutex> hold(g_lock); return g_revision; }
int      PrinterPaperRows()     { std::lock_guard<std::mutex> hold(g_lock); return Shown(); }
bool     PrinterPrinting()      { return g_state.left > 0; }

int PrinterProgress()
{
	const int64_t left = g_state.left, total = g_state.total;
	return left > 0 && total > 0 ? static_cast<int>(100 - left * 100 / total) : 0;
}

void PrinterPaperCopy(std::vector<uint8_t> &out)
{
	std::lock_guard<std::mutex> hold(g_lock);
	out.assign(g_paper.begin(), g_paper.begin() + static_cast<ptrdiff_t>(Shown()) * kPrinterWidth);
}

unsigned PrinterPaperTrimmed() { return g_trimmed; }

int      PrinterGetFault() { return g_fault; }
unsigned PrinterCuts()     { return g_cuts; }

void PrinterSetFault(int fault)
{
	const int was = g_fault.exchange(g_connected ? fault : kFaultNone);
	std::lock_guard<std::mutex> hold(g_lock);
	// Fixed: the spoiled print is wound clear of the next one.
	if (was == kFaultNone || fault != kFaultNone || g_sheets.empty() || g_sheets.back().cut.empty()) return;
	if (g_paper.empty() || g_paper.back() == kPrinterFed) return;
	g_paper.resize(g_paper.size() + static_cast<size_t>(kFeedRows) * kPrinterWidth, kPrinterFed);
	++g_revision;
}

void PrinterTearOff()
{
	std::lock_guard<std::mutex> hold(g_lock);
	g_paper.erase(g_paper.begin(), g_paper.begin() + static_cast<ptrdiff_t>(Shown()) * kPrinterWidth);
	++g_revision;
}

void PrinterHurry()
{
	if (g_state.left <= 0) return;
	std::lock_guard<std::mutex> hold(g_lock);
	Finished(g_state);
}

uint8_t PrinterExchange(uint8_t in)
{
	State &st = g_state;
	if (g_fault == kFaultCable)
	{
		st.phase = kMagic1;   // a loose cable: the game reads an open port
		return st.reply = 0xFF;
	}
	st.idle = 0;
	const uint8_t answer =
		st.phase == kAlive ? 0x81 : st.phase == kStatus ? st.status : 0x00;

	switch (st.phase)
	{
	case kMagic1:
		if (in == 0x88) st.phase = kMagic2;
		break;
	case kMagic2:
		st.phase = in == 0x33 ? kCommand : in == 0x88 ? kMagic2 : kMagic1;
		st.sum   = 0;
		st.got   = 0;
		break;
	case kCommand:
		st.command = in;
		st.sum     = in;
		st.phase   = kCompression;
		break;
	case kCompression:
		st.compressed = in & 1;
		st.sum        = static_cast<uint16_t>(st.sum + in);
		st.phase      = kLengthLo;
		break;
	case kLengthLo:
		st.length = in;
		st.sum    = static_cast<uint16_t>(st.sum + in);
		st.phase  = kLengthHi;
		break;
	case kLengthHi:
		st.length = static_cast<uint16_t>(st.length | (in << 8));
		st.sum    = static_cast<uint16_t>(st.sum + in);
		st.phase  = st.length ? kPayload : kSumLo;
		break;
	case kPayload:
		if (st.got < kMaxPayload) st.payload[st.got] = in;
		st.sum = static_cast<uint16_t>(st.sum + in);
		if (++st.got >= st.length) st.phase = kSumLo;
		break;
	case kSumLo:
		st.wire_sum = in;
		st.phase    = kSumHi;
		break;
	case kSumHi:
		st.wire_sum = static_cast<uint16_t>(st.wire_sum | (in << 8));
		st.phase    = kAlive;
		break;
	case kAlive:
		Judge(st);
		st.phase = kStatus;
		break;
	default:
		if (g_log) g_log(st.command, st.payload, std::min<int>(st.length, kMaxPayload), st.status);
		st.phase = kMagic1;
		Execute(st);
		break;
	}
	st.reply = answer;
	return answer;
}

uint8_t PrinterReply() { return g_state.reply; }

void PrinterClock(int32_t cycles)
{
	State &st = g_state;
	g_ran += cycles;
	if (st.left > 0)
	{
		st.left -= cycles;
		if (st.left <= 0) Finished(st);
		else              CheckFault(st);
		return;
	}
	if (st.fault && g_fault == kFaultNone) StartOver(st);   // fixed, and switched off and on for it
	const int32_t timeout = st.fault ? kFaultHold : kTimeout;
	if (st.idle >= timeout) return;
	st.idle += cycles;
	if (st.idle >= timeout)
	{
		st.idle = kTimeout;
		StartOver(st);
	}
}

size_t PrinterStateBytes() { return kStateBytes; }

void PrinterStateSave(uint8_t *out)
{
	const State &st = g_state;
	uint8_t *p = out;
	*p++ = st.phase;
	*p++ = st.command;
	*p++ = st.compressed | st.fault;
	*p++ = st.status;
	*p++ = st.reply;
	*p++ = st.complete;
	Put16(p, st.length);
	Put16(p, st.got);
	Put16(p, st.sum);
	Put16(p, st.wire_sum);
	Put16(p, st.image_len);
	Put32(p, static_cast<uint32_t>(st.idle));
	Put32(p, static_cast<uint32_t>(st.left));
	Put32(p, static_cast<uint32_t>(st.total));
	Put32(p, st.prints);
	std::memcpy(p, st.payload, kMaxPayload); p += kMaxPayload;
	std::memcpy(p, st.image, kImageBytes);
}

void PrinterStateLoad(const uint8_t *in)
{
	std::lock_guard<std::mutex> hold(g_lock);
	State &st = g_state;
	const uint8_t *p = in;
	st.phase      = *p++;
	st.command    = *p++;
	st.fault      = *p & kFaults;
	st.compressed = *p++ & 1;
	st.status     = *p++;
	st.reply      = *p++;
	st.complete   = *p++ ? 1 : 0;
	st.length     = Get16(p);
	st.got        = Get16(p);
	st.sum        = Get16(p);
	st.wire_sum   = Get16(p);
	st.image_len  = Get16(p);
	st.idle       = static_cast<int32_t>(Get32(p));
	st.left       = static_cast<int32_t>(Get32(p));
	st.total      = static_cast<int32_t>(Get32(p));
	st.prints     = Get32(p);
	std::memcpy(st.payload, p, kMaxPayload); p += kMaxPayload;
	std::memcpy(st.image, p, kImageBytes);

	// A damaged state leaves the printer idle.
	if (st.phase > kStatus || st.image_len > kImageBytes || st.idle < 0 || st.left < 0 || st.left > st.total)
	{
		const uint32_t prints = st.prints;
		st        = State();
		st.prints = prints;
	}

	// Prints made in the few frames being replayed come out again.
	while (!g_sheets.empty() && g_sheets.back().print > st.prints && g_ran - g_sheets.back().born <= kReplay)
	{
		DropLastRows(g_sheets.back().rows - static_cast<int>(g_sheets.back().cut.size() / kPrinterWidth));
		g_sheets.pop_back();
	}
	// One cut short in them is still going.
	if (st.left > 0 && !g_sheets.empty() && g_sheets.back().print == st.prints && !g_sheets.back().cut.empty())
	{
		g_paper.insert(g_paper.end(), g_sheets.back().cut.begin(), g_sheets.back().cut.end());
		g_sheets.back().cut.clear();
		++g_revision;
	}
}

void PrinterSetLog(void (*log)(uint8_t, const uint8_t *, int, uint8_t)) { g_log = log; }

} // namespace SGB
