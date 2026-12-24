/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#ifndef _SGB_GB_IRPET_H_
#define _SGB_GB_IRPET_H_

#include <cstdint>

namespace SGB {

struct Memory;

// Infrared virtual pets aimed at a Game Boy Color: Pokemon Pikachu 2 (Mystery Gift in
// Pokemon Gold/Silver/Crystal) and Pocket Sakura (points for Sakura Taisen GB). Each
// speaks the games' IR block protocol as the side that starts, answering the console.
enum { kIrPetPikachu2, kIrPetPocketSakura, kIrPets };
constexpr int kIrPetAuto = -2;   // as a pet: the one the facing console's game takes

const char *IrPetName(int pet);

// The console the pet faces (nullptr: put away) and the pet, kIrPetAuto or -1.
void IrPetFace(const Memory *m, int pet);
int  IrPetDevice();
// The pet in use: the one chosen, or Auto's for the loaded game (-1: none).
int  IrPetInUse();

// What a transfer sends: Pikachu 2 watts (1-999), Pocket Sakura points (0-999) and
// its total steps (0-999999).
void IrPetSetWatts(int watts);
void IrPetSetPoints(int points);
void IrPetSetSteps(int steps);
// The Mystery Gift item a watt amount gets.
const char *IrPetWattItem(int watts);

// Starts a transfer now; false and *why when no pet faces a console or one is running.
bool IrPetSend(const char **why);
bool IrPetBusy();

// gb_infrared: the pet's LED as this console's sensor sees it now; this console's LED
// changed. gb_ppu, once a frame: a console that stopped answering ends the transfer.
bool IrPetSeen(const Memory &m);
void IrPetLed(const Memory &m, bool on);
void IrPetFrame(const Memory &m);

// Called with "Pokemon Pikachu 2: sent 500 W" and the like as a transfer ends.
void IrPetSetNotify(void (*fn)(const char *text));

} // namespace SGB

#endif
