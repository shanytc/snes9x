/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#pragma once

/* Tools > Tests: the GB Emulator Shootout runner ("Acid Tests", sgb/acid.h)
 * and Gambatte's hardware tests, as win32's Acid Tests window. A pack lives
 * in tests/<acid|gambatte> next to the program, or one or two levels up. */
bool S9xAcidTestsPackPresent(bool gambatte);   // a complete pack is there: manifest, ROMs, references
void S9xShowAcidTestsWindow(bool gambatte);    // opens that window, or brings the open one up
