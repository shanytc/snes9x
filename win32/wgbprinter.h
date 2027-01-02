#ifndef WGBPRINTER_H
#define WGBPRINTER_H

#include <windows.h>

// Emulation > Game Boy Printer: the printer on player 1's link port and the
// paper coming out of it. Opening the window plugs it in, closing it unplugs
// it; the paper stays until it is torn off. Modeless, so the game goes on.
void WinShowGBPrinter(HWND parent);
HWND WinGBPrinterDialog();   // the open window, or NULL
void WinCloseGBPrinter();

extern unsigned int GBPrinterMagnification;   // 1-8, saved in the config
extern int          GBPrinterWindow[4];       // where the window was: x, y, width, height; no width = never opened
extern bool         GBPrinterInstant;         // every print finishes at once
extern unsigned int GBPrinterInk;             // 0 gray, 1 black and white, 2 up the colored inks
extern char         GBPrinterSendTo[768];     // where finished prints go: "", "png", "pdf" or "printer:<name>", UTF-8

#endif
