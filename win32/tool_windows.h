#ifndef TOOL_WINDOWS_H
#define TOOL_WINDOWS_H

#include <windows.h>
#include <vector>

// Every tool window comes from one table (tool_windows.cpp). The Tools menu,
// the Tools hotkey tab, the Tool Windows and reopening at launch all read it,
// so a tool is added or removed there.
enum ToolId {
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

// Hotkey slots: one per tool, then the Tool Window's (CustomKeys.Tools).
#define TOOL_HOTKEY_COUNT (TOOL_COUNT + 1)

struct SCustomKey;
struct SCustomKeyExtra;

struct ToolHotkey {
	SCustomKey      *key;
	SCustomKeyExtra *extra;
	const TCHAR     *label;       // the hotkey window's text
	const char      *configName;  // "Key:<name>" in the config, NULL when wconfig.cpp has it already
	UINT             command;     // the menu command the key sends
};
bool ToolWindows_Hotkey(int slot, ToolHotkey *out);

// A config item for wconfig.cpp; name is the full "<category>::<key>".
struct ToolConfigItem {
	const char *name;
	void       *addr;
	int         size;
	int         def;
	const char *comment;
	bool        isBool;
};
const std::vector<ToolConfigItem> &ToolWindows_ConfigItems(const char *category);

HWND ToolWindows_Owner();             // owner for a floating tool window: none unless kept above
void ToolWindows_Show(int tool);      // opens it, or brings it forward
void ToolWindows_Raise(int tool);     // the same, without opening its Tool Window tab group
bool ToolWindows_Command(UINT id);    // a Tools menu command; true when taken
void ToolWindows_Init();              // startup: fills the Tools menu, reopens last session's tools
void ToolWindows_UpdateMenu();        // greys and checks the Tools menu
void ToolWindows_OnContentChanged();  // after a load: opens the tools that waited for it
void ToolWindows_Shutdown();          // at exit: notes what is open, then closes it all
void ToolWindows_UpdateOwners();      // Always on Top changed
void ToolWindows_UpdateIcons();       // File > Choose Icon changed
bool ToolWindows_TakesKey(const MSG *msg);   // Ctrl+(Shift+)Tab in a Tool Window: next/previous tab
bool ToolWindows_Owns(HWND w);               // w is in a Tool Window or a tool's own window

// The Tool Windows (how many, their names and tabs) live in a config section of their own.
class ConfigFile;
void ToolWindows_LoadConfig(ConfigFile &conf);   // after the config items are read
void ToolWindows_SaveConfig(ConfigFile &conf);   // before they are written

#endif
