/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#pragma once

#include "gtk_compat.h"

#include <memory>
#include <string>
#include <vector>

class ConfigFile;

// Every tool window comes from one table (gtk_tool_windows.cpp). The Tools menu,
// the tool hotkeys, the Tool Windows and reopening all read it, so a tool is
// added or removed there (plus its b_links row and preferences entry).
enum ToolId
{
    TOOL_CHEAT_EDITOR,
    TOOL_CHEAT_SEARCH,
    TOOL_TILE_VIEWER,
    TOOL_TILEMAP_VIEWER,
    TOOL_SPRITE_VIEWER,
    TOOL_GB_TILE_VIEWER,
    TOOL_GB_TILEMAP_VIEWER,
    TOOL_GB_SPRITE_VIEWER,
    TOOL_HEX_EDITOR,
    TOOL_LUA_SCRIPTING,
    TOOL_COUNT
};

// Hotkeys: one per tool, then the Tool Window's.
#define TOOL_HOTKEY_COUNT (TOOL_COUNT + 1)

int S9xToolHotkeySlot(const char *name);   // "ToolTileViewer"...: its slot, or -1
void S9xToolHotkey(int slot);              // the Tools menu entry's action, unless it is greyed

// One [Tools] config entry; exactly one of the two pointers is set.
struct ToolConfigItem
{
    std::string name;
    int *int_value;
    bool *bool_value;
    const char *comment;
};
const std::vector<ToolConfigItem> &S9xToolWindowsConfigItems();
// The Tool Windows (how many, their names and tabs): a [ToolWindows] section of their own.
void S9xToolWindowsLoadConfig(ConfigFile &cf);   // after the [Tools] items are read
void S9xToolWindowsSaveConfig(ConfigFile &cf);

Gtk::MenuItem *S9xToolWindowsCreateMenu();         // the Tools menu, built from the table
Gtk::Window *S9xToolWindowsOwner();                // transient parent for a floating tool: none unless kept above
Gtk::Window *S9xToolWindowsDialogParent(Gtk::Window *tool);   // the tool, or the Tool Window holding it
bool S9xToolWindowsShowing(Gtk::Window *tool);     // on screen: not a background tab, not minimized
bool S9xToolWindowsDocked(Gtk::Window *tool);      // its content is a Tool Window tab
bool S9xToolWindowsPresent(Gtk::Window *tool);     // a tab (or set to be one): in front, Tool Window up; false when it floats
void S9xToolWindowsClose(int tool);                // a one-place tool: closes it, out of its Tool Window first
void S9xToolWindowsCloseWindow(Gtk::Window *tool); // that copy: a tool window's own close
void S9xToolWindowsInit();                         // startup: reopens last session's tools
void S9xToolWindowsOnContentChanged();             // after a load: opens the tools that waited for it
void S9xToolWindowsShutdown();                     // at exit: notes what is open, then closes it
void S9xToolWindowsUpdateOwners();                 // Always on Top changed

// Hover help on a tool's control (text already translated); Tools > Show Tooltips hides it all.
void S9xToolTip(Gtk::Widget &widget, const Glib::ustring &text);

// A tool that runs as several copies keeps them in a list: these close one, or all.
// Deleted from the main loop, as it may be inside its own delete-event handler.
template <typename Tool>
void S9xCloseToolCopy(std::vector<std::unique_ptr<Tool>> &copies, Gtk::Window *window)
{
    for (auto it = copies.begin(); it != copies.end(); ++it)
        if (static_cast<Gtk::Window *>(it->get()) == window)
        {
            Tool *tool = it->release();
            copies.erase(it);
            tool->shutdown();
            tool->hide();
            Glib::signal_idle().connect_once([tool] { delete tool; });
            return;
        }
}

template <typename Tool>
void S9xCloseToolCopies(std::vector<std::unique_ptr<Tool>> &copies)
{
    while (!copies.empty())
        S9xCloseToolCopy(copies, copies.back().get());
}
