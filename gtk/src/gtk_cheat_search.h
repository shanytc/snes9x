/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#pragma once

#include "gtk_compat.h"

/* Tools > Cheat Search: narrows the game's RAM down by comparisons, as win32's
 * Cheat Search does. Modeless and one-place: gtk_tool_windows.cpp shows it, on
 * its own or as a tab of a Tool Window. */
Gtk::Window *S9xCreateCheatSearchWindow();   // made hidden, or the one there is; opening it with no search run yet compares against the RAM as it is now
Gtk::Window *S9xCheatSearchWindow();         // the one there is, or nullptr
void S9xCloseCheatSearchWindow();            // hides it and saves the game's cheats
void S9xCheatSearchGameLoaded();             // after a load: a new search, as win32's LoadROM starts one

/* The Hex Editor's Add Watch: `size` bytes at cheat-search address `flat` on the
 * game screen (format 1 unsigned, 2 signed, 3 hex); false when all slots are in use. */
bool S9xCheatSearchAddWatch(int flat, int size, int format);
/* Its Add Cheat: the Cheat Details dialog for `size` bytes at cheat address `address`, holding `value`. */
void S9xCheatSearchAddCheat(Gtk::Window &parent, unsigned int address, int size, unsigned int value);
