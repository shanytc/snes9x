/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#ifndef _SGB_GB_PRINTER_H_
#define _SGB_GB_PRINTER_H_

#include <cstddef>
#include <cstdint>
#include <vector>

namespace SGB {

// Nintendo's Game Boy Printer (MGB-007) on player 1's link port. The game
// clocks every byte; what it prints collects on one strip of paper, newest at
// the bottom, until the frontend tears it off.

constexpr int kPrinterWidth = 160;
constexpr uint8_t kPrinterFed = 0xFE;   // blank paper a line feed moved, not the picture's white

void PrinterConnect(bool on);   // unplugging keeps the paper
bool PrinterConnected();
bool PrinterJustLeft();                  // unplugged a moment ago: the port stays empty, so the game notices
void PrinterLeftClock(int32_t cycles);   // real T-cycles passing meanwhile

// The strip as it stands out of the printer: 8-bit grey, kPrinterWidth wide.
// Revision changes whenever its contents do; Rows grows as a print comes out.
uint32_t PrinterPaperRevision();
int      PrinterPaperRows();
unsigned PrinterPaperTrimmed();   // rows cut off the front of a paper grown too long, ever
void     PrinterPaperCopy(std::vector<uint8_t> &out);
void     PrinterTearOff();      // takes what is out; a print in progress goes on
bool     PrinterPrinting();
int      PrinterProgress();   // percent of the print in progress
void     PrinterHurry();        // finishes the print in progress at once
bool     PrinterFeed();         // the FEED button: one line feed; false while busy
bool     PrinterSelfTest();     // FEED held as it is switched on: the ROM's "Hello!" print; false while busy
void     PrinterSetPower(bool on);   // the POWER switch; plugging the printer in switches it on
bool     PrinterPower();
void     PrinterSetInstant(bool on);   // every print finishes once the game has read busy

// A fault to simulate, numbered as the printer's manual and the games' error
// screens do. It lasts until set back to none; unplugging clears it too.
enum PrinterFault : int { kFaultNone, kFaultBattery, kFaultCable, kFaultJam, kFaultTemperature };
void     PrinterSetFault(int fault);
int      PrinterGetFault();
unsigned PrinterCuts();         // prints stopped half way, by a fault or by the game, ever

// gb_serial, while the printer holds the port. Exchange: what shifts back for
// a byte the game clocks. Clock: `cycles` real T-cycles passing.
uint8_t PrinterExchange(uint8_t in);
uint8_t PrinterReply();
void    PrinterClock(int32_t cycles);

// Savestates carry the packet in flight, the image memory and the print's
// progress; the paper is the player's and stays.
size_t PrinterStateBytes();
void   PrinterStateSave(uint8_t *out);
void   PrinterStateLoad(const uint8_t *in);

// Every whole packet (payload unpacked from the wire) and the status it got, for test drivers.
void PrinterSetLog(void (*log)(uint8_t cmd, const uint8_t *data, int len, uint8_t status));

} // namespace SGB

#endif
