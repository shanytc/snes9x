/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#pragma once

#include "gtk_compat.h"

/* Tools > Hex Editor: views and edits the memory domains of memdomains.h.
 * Create makes it hidden (or returns the open one) and gtk_tool_windows.cpp
 * shows it, on its own or as a tab; Window is the open one, or nullptr. */
Gtk::Window *S9xCreateHexEditor();
Gtk::Window *S9xHexEditorWindow();
void S9xCloseHexEditor();

/* After a load: the memory list follows the new game. */
void S9xHexEditorContentChanged();
