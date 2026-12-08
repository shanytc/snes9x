/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#pragma once

#include "gtk_compat.h"

/* Tools > Hex Editor: views and edits the memory domains of memdomains.h.
 * Create makes a new copy, hidden, and gtk_tool_windows.cpp shows it, on its
 * own or as a tab; each copy has its own memory and place. */
Gtk::Window *S9xCreateHexEditor();
void S9xCloseHexEditor(Gtk::Window *window);
void S9xCloseHexEditors();   // every copy

/* After a load: the memory list follows the new game. */
void S9xHexEditorContentChanged();
