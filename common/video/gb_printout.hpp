/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "../../sgb/gb_printer.h"

// Emulation > Game Boy Printer: everything about its window that is no
// toolkit's. A strip is 8-bit grey rows, SGB::kPrinterWidth wide, as
// S9xSGBPrinterPaperCopy gives them. Text comes back in English, to translate.
namespace gbprintout
{

constexpr int    kWidth   = SGB::kPrinterWidth;
constexpr int    kMaxZoom = 8;
constexpr double kDotMm   = 2.64 / 18;   // a dot on real paper
constexpr int    kDotPixels = 8;         // files and printers get the dots this large: they smooth small pictures
constexpr int    kInside  = 3 * 18;      // rows still in the case below the slot: the 3 line feeds the ROM's test print ends with
constexpr int    kFeedAgainMs = 300;     // FEED held down: how often it asks for one more line

// The printer drawn below the paper, in 96 dpi pixels: FEED and POWER from its top left, the lamp from its top
// right. Switched off, FEED stays down when clicked; switching on with it down prints the self-test.
constexpr int kBodyHeight = 28;
constexpr int kFeedX = 10, kFeedY = 9, kFeedW = 44, kFeedH = 14;
constexpr int kPowerX = 66, kSwitchX = 108, kSwitchW = 40;   // the word, then the switch beside it, level with FEED
constexpr int kLampX = 18, kLampY = 13, kLampW = 8, kLampH = 5;
constexpr int    kTickMs  = 50;          // how often the window calls Paper::update and finished

// A print has shades but no color of its own. Ink is what its black comes out as.
struct Ink { const char *name; uint8_t r, g, b; };
constexpr int kInkCount   = 6;
constexpr int kBlackWhite = 1;
extern const Ink kInks[kInkCount];

struct Color { uint8_t r, g, b; };
uint8_t level(uint8_t grey, int row, int col, int ink);   // 0 = ink to 255 = paper; black and white dithers
Color   shade(int level, int ink);
inline uint32_t argb(Color c) { return 0xFF000000u | (c.r << 16) | (c.g << 8) | c.b; }

using Strip = std::vector<uint8_t>;
inline int  rows(const Strip &strip) { return static_cast<int>(strip.size() / kWidth); }
inline bool fed(const Strip &strip, int row) { return strip[static_cast<size_t>(row) * kWidth] == SGB::kPrinterFed; }
bool print_at(const Strip &strip, int row, int &from, int &to);   // the print around a row; false on blank paper

// 0xAARRGGBB, without the blank paper fed before and after it. Returns the rows.
int picture(const Strip &strip, int ink, std::vector<uint32_t> &out);
// Rows [first, last) of the strip, each dot kDotPixels square.
void enlarged(const Strip &strip, int ink, int first, int last, std::vector<uint32_t> &out);

// A picture as a PDF of the real paper's size. Empty if it could not be made.
std::string pdf(const std::vector<uint32_t> &picture, int rows, int ink);

// The strip on printer pages of `most` rows, ending at the blank paper between prints when they can.
struct Page { int first, last; };
std::vector<Page> pages(const Strip &strip, int most);
// How many printer dots a paper dot takes, at a magnification, as far as the page is wide.
double dot_size(double page_width, double dpi_x, int zoom);

// What the window shows, and which prints it has yet to send on.
class Paper
{
  public:
    void  open();                       // what is out already is not sent
    bool  update(bool force = false);   // reads the paper; true when it changed
    bool  finished(Strip &print, bool paused);   // once per tick: a print to send on just ended
    void  skip() { sent = rows(); }     // what is out stays in the window
    int   rows() const { return gbprintout::rows(strip); }
    int   millimeters() const;

    Strip strip;

  private:
    unsigned revision = 0, trimmed = 0, cuts = 0;
    int      sent = 0, waited = 0;
};

constexpr int kFaultCount = 4;
extern const char *const kFaultMenu[kFaultCount];   // the manual's errors, 01 to 04

// What the printer is up to. "Ready" is the caller's cue to show how the last print went.
struct State { const char *text; bool printing, ready; };
State state(bool gb_running);

} // namespace gbprintout
