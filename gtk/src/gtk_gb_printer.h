/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#pragma once

/* Emulation > Game Boy Printer, as on win32: a printer on player 1's link port
 * while the window is open, its controls on the left and the paper coming out
 * on the right. Prints can be copied, printed, or saved as PNG or PDF, the
 * whole paper or (its right-click menu) one print, and each finished print can
 * go straight to a file or a printer. The menu item toggles the window. */
void S9xToggleGBPrinterWindow();
/* A Game Boy has one link port: asks before what is in it comes out. */
bool S9xTakeGBLinkPort(const char *holder);
bool S9xGBPrinterWindowOpen();
void S9xCloseGBPrinterWindow();
