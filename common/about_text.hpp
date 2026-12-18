#pragma once

#include <string>

#include "snes9x.h"

// win32's About box text (DISCLAIMER_TEXT in win32/wlanguage.h) for Qt and GTK;
// keep the two in step. English, as on win32.
inline std::string S9xAboutText()
{
#if defined(_WIN32)
    const char *platform = "Windows";
#elif defined(__APPLE__)
    const char *platform = "macOS";
#else
    const char *platform = "Linux";
#endif
    return std::string("SuperSnes9x v") + VERSION_DISPLAY + " for " + platform + ".\n"
        "Based on Snes9x by Gary Henderson and Jerremy Koot.\n\n"
        "(c) Copyright 1996 - 2002  Gary Henderson and Jerremy Koot (jkoot@snes9x.com)\n"
        "(c) Copyright 2002 - 2004  Matthew Kendora\n"
        "(c) Copyright 2002 - 2005  Peter Bortas\n"
        "(c) Copyright 2004 - 2005  Joel Yliluoma\n"
        "(c) Copyright 2001 - 2006  John Weidman\n"
        "(c) Copyright 2002 - 2010  Brad Jorsch, funkyass, Kris Bleakley, Nach, zones\n"
        "(c) Copyright 2006 - 2007  nitsuja\n"
        "(c) Copyright 2009 - 2023  BearOso, OV2\n"
        "(c) Copyright 2026 - 2026  Shanytc\n\n"
        "Windows Port Authors: Matthew Kendora, funkyass, nitsuja, Nach, blip, OV2.\n\n"
        "SuperSnes9x is a Super Nintendo Entertainment System\n"
        "emulator that allows you\n"
        "to play most games designed for the SNES on your PC.\n\n"
        "Please visit http://www.snes9x.com for\n"
        "up-to-the-minute information and help on SuperSnes9x.\n\n"
        "Nintendo is a trademark.";
}
