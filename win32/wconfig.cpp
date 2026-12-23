/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

// all windows-specific command line and config file parsing/saving/loading
// this stuff was moved out of wsnes.cpp, to keep things a little tidier

// note:
//  if you want to force all users of a new version to have a
//  particular setting reset to its given default,
//  change the name string of that setting (in WinRegisterConfigItems)
//  to something a little different...
//  but if it's not in a windows-specific category, make sure you change its name elsewhere too

#include "../port.h"
#include "../snes9x.h"
#include "../apu/apu.h"
#include "wsnes9x.h"
#include "wlua.h"
#include "wgbprinter.h"
#include "tool_windows.h"
#include "debug_viewer_common.h"
#include "debug_viewer_marquee.h"
#include "wlanguage.h"
#include "win32_display.h"
#include "../display.h"
#include "../conffile.h"
#include "../biosmanager.h"
#include "../memmap.h"
#include "../spc7110.h"
#include "../gfx.h"
#include "../snapshot.h"
#include "../sgb/gb_viewer.h"
#include "../sgb/sgb.h"
#ifdef NETPLAY_SUPPORT
	#include "../netplay.h"
	extern SNPServer NPServer;
#endif
#include <assert.h>
#include <deque>
#include <string>

static void WinDeleteRegistryEntries ();
void WinSetDefaultValues ();
void WinDeleteRecentGamesList ();

HANDLE configMutex = NULL;

extern TCHAR multiRomA[MAX_PATH]; // lazy, should put in sGUI and add init to {0} somewhere
extern TCHAR multiRomB[MAX_PATH];

void S9xParseArg (char **argv, int &i, int argc)
{
	if (strcasecmp (argv [i], "-removeregistrykeys") == 0)
	{
		// clear the flag first or LoadExts/startup re-adds the keys we just removed
		GUI.AddToRegistry = false;
		S9xWinRemoveRegistryKeys();
	}
	else if (strcasecmp (argv [i], "-restore") == 0)
	{
		WinDeleteRegistryEntries ();
		WinSetDefaultValues	();
	}
	else if (strcasecmp (argv[i], "-hidemenu") == 0)
	{
		GUI.HideMenu = true;
	}
	else if ((strcasecmp (argv[i], "-lua") == 0 || strcasecmp (argv[i], "--lua") == 0) && i + 1 < argc)
	{
		WinLuaAddCommandLineScript (argv[++i]);
	}
	else if (strcasecmp (argv[i], "-fullscreen") == 0)
	{
		GUI.FullScreen = true;
	}
	else if (!strcasecmp(argv[i], "-cartb"))
	{
		Settings.Multi = TRUE; // only used to signal winmain
		if (i + 1 < argc)
		{
			lstrcpyn(multiRomB, _tFromChar(argv[++i]), MAX_PATH);
		}
	}
}

void WinSetDefaultValues ()
{
	// TODO: delete the parts that are already covered by the default values in WinRegisterConfigItems

	char temp[4];
	strcpy(temp,"C:\\");

	GUI.ControllerOption = SNES_JOYPAD;
	GUI.ValidControllerOptions = 0xFFFF;
	GUI.SuperScopeCrosshairVisible = true;
	GUI.IgnoreNextMouseMove	= false;

	GUI.DoubleBuffered = false;
	GUI.FullScreen = false;
	GUI.Stretch	= false;
	GUI.FlipCounter	= 0;
	GUI.NumFlipFrames =	1;
	Settings.BilinearFilter	= false;
	Settings.RunAhead = 0;
	Settings.InRunAhead = false;
	Settings.ColorCorrection = false;
	Settings.ColorCorrectionGBC = false;
	Settings.AdjustmentsEnabled = false;
	Settings.Gamma = 0;
	Settings.Contrast = 0;
	Settings.Saturation = 0;
	GUI.LockDirectories = false;
	GUI.window_maximized = false;
	GUI.EmulatedFullscreen = false;
	GUI.FullscreenOnOpen = false;

	WinDeleteRecentGamesList ();

	GUI.SoundChannelEnable=255;
	GUI.GBChannelEnable=0x0F;

	// Tracing options
	Settings.TraceDMA =	false;
	Settings.TraceHDMA = false;
	Settings.TraceVRAM = false;
	Settings.TraceUnknownRegisters = false;
	Settings.TraceDSP =	false;

	// ROM timing options (see also	H_Max above)
	Settings.PAL = false;
	Settings.FrameTimePAL =	20000;
	Settings.FrameTimeNTSC = 16667;
	Settings.FrameTime = 16667;

	// CPU options
	Settings.Paused	= false;

#ifdef NETPLAY_SUPPORT
	Settings.Port =	1996;
	NetPlay.MaxFrameSkip = 10;
	NetPlay.MaxBehindFrameCount	= 10;
	NPServer.SyncByReset = true;
	NPServer.SendROMImageOnConnect = false;
#endif

	Settings.TakeScreenshot=false;

	GUI.Language=0;
    GUI.AllowSoundSync = true;
	GUI.CurrentSaveBank = 0;
}


static bool	try_save(const char	*fname,	ConfigFile &conf){
	STREAM fp;
	if((fp=OPEN_STREAM(fname, "w"))!=NULL){
		fprintf(stdout,	"Saving	config file	%s\n", fname);
		CLOSE_STREAM(fp);
		conf.SaveTo(fname);
		return true;
	}
	return false;
}

static bool S9xSaveConfigFile(ConfigFile &conf){

	configMutex = CreateMutex(NULL, FALSE, TEXT("Snes9xConfigMutex"));
	int times = 0;
	DWORD waitVal = WAIT_TIMEOUT;
	while(waitVal == WAIT_TIMEOUT && ++times <= 150) // wait at most 15 seconds
		waitVal = WaitForSingleObject(configMutex, 100);

	// save over the .conf file if it already exists, otherwise save over the .cfg file
	std::string	fname;
	fname=S9xGetDirectory(DEFAULT_DIR);
	fname+=SLASH_STR S9X_CONF_FILE_NAME;

	// ensure previous config file is not lost if we crash while writing the new one
	std::string	ftemp;
	{
		CopyFileA(fname.c_str(), (fname + ".autobak").c_str(), FALSE);

		ftemp=S9xGetDirectory(DEFAULT_DIR);
		ftemp+=SLASH_STR "config_error";
		FILE* tempfile = fopen(ftemp.c_str(), "wb");
		if(tempfile) fclose(tempfile);
	}

	bool ret = try_save(fname.c_str(), conf);

	remove(ftemp.c_str());
	remove((fname + ".autobak").c_str());

	ReleaseMutex(configMutex);
	CloseHandle(configMutex);

	return ret;
}


static void	WinDeleteRegistryEntries ()
{
//	WinDeleteRegKey (HKEY_CURRENT_USER, S9X_REG_KEY_BASE);
}

static inline char *SkipSpaces (char *p)
{
	while (*p && isspace (*p))
		p++;

	return (p);
}

const TCHAR*	WinParseCommandLineAndLoadConfigFile (TCHAR *line)
{
	// Break the command line up into an array of string pointers, each	pointer
	// points at a separate	word or	character sequence enclosed	in quotes.

    int count = 0;
    static TCHAR return_filename[MAX_PATH];

#ifdef UNICODE
    // split params into argv
	TCHAR **params = CommandLineToArgvW(line, &count);

    // convert all parameters to utf8
	char **parameters = new char*[count];
    for(int i = 0; i < count; i++) {
        int requiredChars = WideCharToMultiByte(CP_UTF8, 0, params[i], -1, NULL, 0, NULL, NULL);
	    parameters[i] = new char[requiredChars];
	    WideCharToMultiByte(CP_UTF8, 0, params[i], -1, parameters[i], requiredChars, NULL, NULL);
    }
    LocalFree(params);
#else
#define	MAX_PARAMETERS 100
	char *p	= line;
	char *parameters[MAX_PARAMETERS];
	while (count < MAX_PARAMETERS && *p)
	{
		p =	SkipSpaces (p);
		if (*p == '"')
		{
			p++;
			parameters [count++] = p;
			while (*p && *p	!= '"')
				p++;
			*p++ = 0;
		}
		else
			if (*p == '\'')
			{
				p++;
				parameters [count++] = p;
				while (*p && *p	!= '\'')
					p++;
				*p++ = 0;
			}
			else
			{
				parameters [count++] = p;
				while (*p && !isspace (*p))
					p++;
				if (!*p)
					break;
				*p++ = 0;
			}
	}

#endif
	configMutex = CreateMutex(NULL, FALSE, TEXT("Snes9xConfigMutex"));
	int times = 0;
	DWORD waitVal = WAIT_TIMEOUT;
	while(waitVal == WAIT_TIMEOUT && ++times <= 150) // wait at most 15 seconds
		waitVal = WaitForSingleObject(configMutex, 100);

	// ensure previous config file is not lost if we crashed while writing a new one
	{
		std::string	ftemp;
		ftemp=S9xGetDirectory(DEFAULT_DIR);
		ftemp+=SLASH_STR "config_error";
		FILE* tempfile = fopen(ftemp.c_str(), "rb");
		if(tempfile)
		{
			fclose(tempfile);

			std::string	fname;
			for(int i=0; i<2; i++)
			{
				fname=S9xGetDirectory(DEFAULT_DIR);
				if(i == 0)      fname+=SLASH_STR S9X_CONF_FILE_NAME;
				else if(i == 1) fname+=SLASH_STR "snes9x.cfg";

				tempfile = fopen((fname + ".autobak").c_str(), "rb");
				if(tempfile)
				{
					fclose(tempfile);
					MoveFileExA((fname + ".autobak").c_str(), fname.c_str(), MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);
				}
			}
		  remove(ftemp.c_str());
		}
	}

	S9xLoadConfigFiles(parameters, count);

	if (GUI.CurrentSaveSlot < 0 || GUI.CurrentSaveSlot > LAST_SAVE_SLOT_IN_BANK)
		GUI.CurrentSaveSlot = 0;

	ReleaseMutex(configMutex);
	CloseHandle(configMutex);

	// check some additional common help switches
	for (int i = 0; i < count; i++)
	{
		if(!strcasecmp(parameters[i], "/?") || !strcasecmp(parameters[i], "-h"))
			S9xUsage();
	}

	// A viewer seat: map the master's session before anything else runs, so
	// the whole GUI comes up already knowing it never emulates.
	const size_t gbview_len = strlen(GBVIEW_SWITCH_A);
	for (int i = 0; i < count; i++)
	{
		if (strncasecmp(parameters[i], GBVIEW_SWITCH_A, gbview_len) != 0 ||
		    parameters[i][gbview_len] != '=')
			continue;

		char *end = NULL;
		const unsigned long pid = strtoul(parameters[i] + gbview_len + 1, &end, 10);
		long seat = 0, players = 0;
		if (end && *end == ',') seat    = strtol(end + 1, &end, 10);
		if (end && *end == ',') players = strtol(end + 1, &end, 10);
		if (seat < 2) seat = 2;
		if (seat > SGB_MAX_LINK_PLAYERS) seat = SGB_MAX_LINK_PLAYERS;
		if (players < 2) players = 2;
		if (players > SGB_MAX_LINK_PLAYERS) players = SGB_MAX_LINK_PLAYERS;

		// Peer housekeeping applies (muting, placement, no hosting).
		// A viewer never emulates, so it runs as a plain Game Boy whatever
		// the master boots; the config file keeps the user's own model.
		Settings.GBLinkPeerInstance = TRUE;
		Settings.GBLinkPlayerIndex  = (uint8)seat;
		GBLinkUserModel             = Settings.GBBootPolicy;
		Settings.GBBootPolicy       = S9X_GBBOOT_GB;
		GBLinkPartnerPid     = (DWORD)pid;
		GBLinkLauncherIndex  = 1;
		GBLinkSessionPlayers = (int)players;
		S9xSGBViewerClientStart(pid, (int)seat, (int)players);

		for (int j = i; j + 1 < count; j++)
			parameters[j] = parameters[j + 1];
		count--;
		break;
	}

	// Strip before the portable parser sees it: S9xParseArgs would take the
	// unknown option for a ROM name.
	const size_t gblink_len = strlen(GBLINK_PEER_SWITCH_A);
	for (int i = 0; i < count; i++)
	{
		if (strncasecmp(parameters[i], GBLINK_PEER_SWITCH_A, gblink_len) != 0)
			continue;

		Settings.GBLinkPeerInstance = TRUE;
		if (parameters[i][gblink_len] == '=')
		{
			char *end = NULL;
			GBLinkPartnerPid = (DWORD)strtoul(parameters[i] + gblink_len + 1, &end, 10);

			// "<pid>,<launcher>,<index>,<players>,<model>": our own index is
			// spelled out so a hub seat keeps its player number. The old
			// two-value form only names the launcher; we are the other half
			// of that pair, so {1,2} still falls out.
			long launcher = 0, index = 0, players = 0, model = -1;
			if (end && *end == ',') launcher = strtol(end + 1, &end, 10);
			if (end && *end == ',') index    = strtol(end + 1, &end, 10);
			if (end && *end == ',') players  = strtol(end + 1, &end, 10);
			if (end && *end == ',') model    = strtol(end + 1, &end, 10);

			if (index < 1) index = (launcher == 1) ? 2 : 1;
			if (index > 4) index = 4;
			Settings.GBLinkPlayerIndex = (uint8)index;

			if (launcher < 1) launcher = 1;
			if (launcher > 4) launcher = 4;
			GBLinkLauncherIndex = (int)launcher;

			// The master's Game Boy Model overrides the shared config, which
			// may have been saved under a different pick.
			if (model >= 0 && model < S9X_NUM_GBBOOT_POLICIES)
			{
				GBLinkUserModel       = Settings.GBBootPolicy;
				Settings.GBBootPolicy = S9xNormalizeGBBootPolicy((int)model);
			}

			if (players < 2) players = 2;
			if (players > 4) players = 4;
			GBLinkSessionPlayers = (int)players;
		}

		for (int j = i; j + 1 < count; j++)
			parameters[j] = parameters[j + 1];
		count--;
		break;
	}

	const char* rf = S9xParseArgs (parameters, count);

    if(rf) // save rom_filename as TCHAR if available
        lstrcpy(return_filename, _tFromChar(rf));

#ifdef UNICODE
    // free parameters
    for(int i = 0; i < count; i++) {
        delete [] parameters[i];
    }
    delete [] parameters;
#endif

    return rf ? return_filename : NULL;
}

#define S(x) GAMEDEVICE_VK_##x
#define SO(x) GAMEDEVICE_VK_OEM_##x
static const char* keyToString [256] =
{
	"Unassigned","LMB","RMB","Break","MMB","XMB1","XMB2","0x07",
	S(BACK),S(TAB),"0x0A","0x0B",S(CLEAR),S(RETURN),"0x0E","0x0F",
	S(SHIFT),S(CONTROL),S(MENU),S(PAUSE),S(CAPITAL),"Kana","0x16","Junja",
	"Final","Kanji","0x1A",S(ESCAPE),"Convert","NonConvert","Accept","ModeChange",
	S(SPACE),S(PRIOR),S(NEXT),S(END),S(HOME),S(LEFT),S(UP),S(RIGHT),
	S(DOWN),S(SELECT),S(PRINT),S(EXECUTE),S(SNAPSHOT),S(INSERT),S(DELETE),S(HELP),
	"0","1","2","3","4","5","6","7",
	"8","9","0x3A","0x3B","0x3C","0x3D","0x3E","0x3F",
	"0x40","A","B","C","D","E","F","G",
	"H","I","J","K","L","M","N","O",
	"P","Q","R","S","T","U","V","W",
	"X","Y","Z",S(LWIN),S(RWIN),S(APPS),"0x5E","Sleep",
	"Pad0","Pad1","Pad2","Pad3","Pad4","Pad5","Pad6","Pad7",
	"Pad8","Pad9",S(MULTIPLY),S(ADD),S(SEPARATOR),S(SUBTRACT),S(DECIMAL),S(DIVIDE),
	S(F1),S(F2),S(F3),S(F4),S(F5),S(F6),S(F7),S(F8),
	S(F9),S(F10),S(F11),S(F12),"F13","F14","F15","F16",
	"F17","F18","F19","F20","F21","F22","F23","F24",
	"0x88","0x89","0x8A","0x8B","0x8C","0x8D","0x8E","0x8F",
	S(NUMLOCK),S(SCROLL),"PadEqual","Masshou","Touroku","Loya","Roya","0x97",
	"0x98","0x99","0x9A","0x9B","0x9C","0x9D","0x9E","0x9F",
	S(LSHIFT),S(RSHIFT),S(LCONTROL),S(RCONTROL),S(LMENU),S(RMENU),"BrowserBack","BrowserForward",
	"BrowserRefresh","BrowserStop","BrowserSearch","BrowserFavorites","BrowserHome","VolumeMute","VolumeDown","VolumeUp",
	"MediaNextTrack","MediaPrevTrack","MediaStop","MediaPlayPause","LaunchMail","MediaSelect","LaunchApp1","LaunchApp2",
	"0xB8","0xB9",";","+",",",SO(MINUS),".",SO(2),
	SO(3),"0xC1","0xC2","0xC3","0xC4","0xC5","0xC6","0xC7",
	"0xC8","0xC9","0xCA","0xCB","0xCC","0xCD","0xCE","0xCF",
	"0xD0","0xD1","0xD2","0xD3","0xD4","0xD5","0xD6","0xD7",
	"0xD8","0xD9","0xDA",SO(4),"Backslash",SO(6),"'","OEM8",
	"0xE0","AX","<>","ICOHelp","ICO00","Process","ICOClear","Packet",
	"0xE8","Reset","Jump","PA1_2","PA2","PA3","WSCTRL","CUSEL",
	"Attention2","Finish","Copy","Auto","ENLW","Backtab","Attention","CRSEL",
	"EXSEL","EREOF","Play","Zoom","NoName","PA1","Clear2","0xFF"
};
static const char* keyToAlternateString [256] =
{
	"none","LeftClick","RightClick","Cancel","MiddleClick","","","","Back","","","","","Return","","",
	"","","Menu","","","","","","","","","Escape","","","","",
	"","PageUp","PageDown","","","","","","","","PrintScreen","","","Ins","Del","",
	"","","","","","","","","","","","","","","","",
	"","","","","","","","","","","","","","","","",
	"","","","","","","","","","","","","","","","",
	"","","","","","","","","","","","","","","","",
	"","","","","","","","","","","","","","","","",
	"","","","","","","","","","","","","","","","",
	"NumLock","ScrollLock","","","","","","","","","","","","","","",
	"","","","","","","","","","","","","","","","",
	"","","","","","","","","","",SO(1),SO(PLUS),SO(COMMA),"Minus",SO(PERIOD),"?",
	"","","","","","","","","","","","","","","","",
	"","","","oem_pa1","","","","","","","","LBracket","|","RBracket",SO(7),"",
	"ATTN2","","","","","","","","","","","","","","ATTN","",
	"","","","","","","","","","","","","","","",""
};
#undef S
#undef SO




// We will maintain	our	own	list of	items to put in	the	config file,
// so that each	config item	has	only one point of change across	both saving	and	loading
// and to allow us to manage custom types of config items, such as virtual key codes represented as strings

enum ConfigItemType	{
	CIT_BOOL, CIT_INT, CIT_UINT, CIT_STRING, CIT_ASTRING, CIT_INVBOOL, CIT_BOOLONOFF, CIT_INVBOOLONOFF, CIT_VKEY, CIT_VKEYMOD
};

struct ConfigItem
{
	const char* name;
	void* addr;
	int	size;
	void* def;
	const char*	comment;
	ConfigItemType type;

	ConfigItem(const char* nname, void*	naddr, int nsize, void*	ndef, const	char* ncomment,	ConfigItemType ntype) {
		addr = naddr; name = nname;	size = nsize; def =	ndef; comment =	ncomment; type = ntype;
	}

	void Get(ConfigFile& conf) {
		switch(type)
		{
			case CIT_BOOL:
			case CIT_BOOLONOFF:
				if(size	== 1) *(uint8 *)addr = (uint8) conf.GetBool(name, def!=0);
				if(size	== 2) *(uint16*)addr = (uint16)conf.GetBool(name, def!=0);
				if(size	== 4) *(uint32*)addr = (uint32)conf.GetBool(name, def!=0);
				if(size	== 8) *(uint64*)addr = (uint64)conf.GetBool(name, def!=0);
				break;
			case CIT_INT:
				if(size	== 1) *(uint8 *)addr = (uint8) conf.GetInt(name, PtrToInt(def));
				if(size	== 2) *(uint16*)addr = (uint16)conf.GetInt(name, PtrToInt(def));
				if(size	== 4) *(uint32*)addr = (uint32)conf.GetInt(name, PtrToInt(def));
				if(size	== 8) *(uint64*)addr = (uint64)conf.GetInt(name, PtrToInt(def));
				break;
			case CIT_UINT:
				if(size	== 1) *(uint8 *)addr = (uint8) conf.GetUInt(name, PtrToUint(def));
				if(size	== 2) *(uint16*)addr = (uint16)conf.GetUInt(name, PtrToUint(def));
				if(size	== 4) *(uint32*)addr = (uint32)conf.GetUInt(name, PtrToUint(def));
				if(size	== 8) *(uint64*)addr = (uint64)conf.GetUInt(name, PtrToUint(def));
				break;
			case CIT_STRING:
				lstrcpyn((TCHAR*)addr, _tFromChar(conf.GetString(name, reinterpret_cast<const char*>(def))), size-1);
				((TCHAR*)addr)[size-1] = TEXT('\0');
				break;
			case CIT_ASTRING:
				{
					// narrow char[] target: never widen, and treat size as a byte count
					const char* aval = conf.GetString(name, reinterpret_cast<const char*>(def));
					lstrcpynA((char*)addr, aval ? aval : "", size);
					((char*)addr)[size-1] = '\0';
				}
				break;
			case CIT_INVBOOL:
			case CIT_INVBOOLONOFF:
				if(size	== 1) *(uint8 *)addr = (uint8) !conf.GetBool(name, def!=0);
				if(size	== 2) *(uint16*)addr = (uint16)!conf.GetBool(name, def!=0);
				if(size	== 4) *(uint32*)addr = (uint32)!conf.GetBool(name, def!=0);
				if(size	== 8) *(uint64*)addr = (uint64)!conf.GetBool(name, def!=0);
				break;
			case CIT_VKEY:
				{
					uint16 keyNum = (uint16)conf.GetUInt(name, PtrToUint(def));
					const char* keyStr = conf.GetString(name);
					if(keyStr)
					{
						for(int i=0;i<512;i++)
						{
							if(i<256) // keys
							{
								if(!strcasecmp(keyStr,keyToString[i]) ||
								(*keyToAlternateString[i] && !strcasecmp(keyStr,keyToAlternateString[i])))
								{
									keyNum = i;
									break;
								}
							}
							else // joystick:
							{
								char temp [128];
								extern void TranslateKey(WORD keyz,char *out);
								TranslateKey(0x8000|(i-256),temp);
								if(strlen(keyStr)>3 && !strcasecmp(keyStr+3,temp+3))
								{
									for(int j = 0 ; j < 16 ; j++)
									{
										if(keyStr[2]-'0' == j || keyStr[2]-'a' == j-10)
										{
											keyNum = 0x8000|(i-256)|(j<<8);
											i = 512;
											break;
										}
									}
								}
							}
						}
					}
					if(size	== 1) *(uint8 *)addr = (uint8) keyNum;
					if(size	== 2) *(uint16*)addr = (uint16)keyNum;
					if(size	== 4) *(uint32*)addr = (uint32)keyNum;
					if(size	== 8) *(uint64*)addr = (uint64)keyNum;
				}
				break;
			case CIT_VKEYMOD:
				{
					uint16 modNum = 0;
					const char* modStr = conf.GetString(name);
					if(modStr) {
						if(strstr(modStr, "ft") || strstr(modStr, "FT")) modNum |= CUSTKEY_SHIFT_MASK;
						if(strstr(modStr, "tr") || strstr(modStr, "TR")) modNum |= CUSTKEY_CTRL_MASK;
						if(strstr(modStr, "lt") || strstr(modStr, "LT")) modNum |= CUSTKEY_ALT_MASK;
					}
					if(!modNum && (!modStr || strcasecmp(modStr, "none")))
						modNum = conf.GetUInt(name, PtrToUint(def));
					if(size	== 1) *(uint8 *)addr = (uint8) modNum;
					if(size	== 2) *(uint16*)addr = (uint16)modNum;
					if(size	== 4) *(uint32*)addr = (uint32)modNum;
					if(size	== 8) *(uint64*)addr = (uint64)modNum;
				}
				break;
		}

		// if it had a comment, override our own with it
		const char* newComment = conf.GetComment(name);
		if(newComment && *newComment)
			comment = newComment;
	}

	void Set(ConfigFile& conf) {
		switch(type)
		{
			case CIT_BOOL:
				if(size	== 1) conf.SetBool(name, 0!=(*(uint8 *)addr), "TRUE","FALSE", comment);
				if(size	== 2) conf.SetBool(name, 0!=(*(uint16*)addr), "TRUE","FALSE", comment);
				if(size	== 4) conf.SetBool(name, 0!=(*(uint32*)addr), "TRUE","FALSE", comment);
				if(size	== 8) conf.SetBool(name, 0!=(*(uint64*)addr), "TRUE","FALSE", comment);
				break;
			case CIT_BOOLONOFF:
				if(size	== 1) conf.SetBool(name, 0!=(*(uint8 *)addr), "ON","OFF", comment);
				if(size	== 2) conf.SetBool(name, 0!=(*(uint16*)addr), "ON","OFF", comment);
				if(size	== 4) conf.SetBool(name, 0!=(*(uint32*)addr), "ON","OFF", comment);
				if(size	== 8) conf.SetBool(name, 0!=(*(uint64*)addr), "ON","OFF", comment);
				break;
			case CIT_INT:
				if(size	== 1) conf.SetInt(name,	(int32)(*(uint8	*)addr), comment);
				if(size	== 2) conf.SetInt(name,	(int32)(*(uint16*)addr), comment);
				if(size	== 4) conf.SetInt(name,	(int32)(*(uint32*)addr), comment);
				if(size	== 8) conf.SetInt(name,	(int32)(*(uint64*)addr), comment);
				break;
			case CIT_UINT:
				if(size	== 1) conf.SetUInt(name, (uint32)(*(uint8 *)addr), 10, comment);
				if(size	== 2) conf.SetUInt(name, (uint32)(*(uint16*)addr), 10, comment);
				if(size	== 4) conf.SetUInt(name, (uint32)(*(uint32*)addr), 10, comment);
				if(size	== 8) conf.SetUInt(name, (uint32)(*(uint64*)addr), 10, comment);
				break;
			case CIT_STRING:
				if((TCHAR*)addr)
					conf.SetString(name, std::string(_tToChar((TCHAR*)addr)), comment);
				break;
			case CIT_ASTRING:
				if((char*)addr)
					conf.SetString(name, std::string((const char*)addr), comment);
				break;
			case CIT_INVBOOL:
				if(size	== 1) conf.SetBool(name, 0==(*(uint8 *)addr), "TRUE","FALSE", comment);
				if(size	== 2) conf.SetBool(name, 0==(*(uint16*)addr), "TRUE","FALSE", comment);
				if(size	== 4) conf.SetBool(name, 0==(*(uint32*)addr), "TRUE","FALSE", comment);
				if(size	== 8) conf.SetBool(name, 0==(*(uint64*)addr), "TRUE","FALSE", comment);
				break;
			case CIT_INVBOOLONOFF:
				if(size	== 1) conf.SetBool(name, 0==(*(uint8 *)addr), "ON","OFF", comment);
				if(size	== 2) conf.SetBool(name, 0==(*(uint16*)addr), "ON","OFF", comment);
				if(size	== 4) conf.SetBool(name, 0==(*(uint32*)addr), "ON","OFF", comment);
				if(size	== 8) conf.SetBool(name, 0==(*(uint64*)addr), "ON","OFF", comment);
				break;
			case CIT_VKEY:
				{
					uint16 keyNum = 0;
					if(size	== 1) keyNum = (uint8)(*(uint8 *)addr);
					if(size	== 2) keyNum = (uint16)(*(uint16*)addr);
					if(size	== 4) keyNum = (uint16)(*(uint32*)addr);
					if(size	== 8) keyNum = (uint16)(*(uint64*)addr);
					if(keyNum < 256) conf.SetString(name, keyToString[keyNum], comment);
					else if(keyNum & 0x8000) {
						char temp [128];
						extern void TranslateKey(WORD keyz,char *out);
						TranslateKey(keyNum,temp);
						conf.SetString(name, temp, comment);
					}
					else conf.SetUInt(name, keyNum, 16, comment);
				}
				break;
			case CIT_VKEYMOD:
				{
					uint16 modNum = 0;
					if(size	== 1) modNum = (uint8)(*(uint8 *)addr);
					if(size	== 2) modNum = (uint16)(*(uint16*)addr);
					if(size	== 4) modNum = (uint16)(*(uint32*)addr);
					if(size	== 8) modNum = (uint16)(*(uint64*)addr);
					std::string modStr;
					if(modNum & CUSTKEY_CTRL_MASK) modStr += "Ctrl ";
					if(modNum & CUSTKEY_ALT_MASK) modStr += "Alt ";
					if(modNum & CUSTKEY_SHIFT_MASK) modStr += "Shift ";
					if(!(modNum & (CUSTKEY_CTRL_MASK|CUSTKEY_ALT_MASK|CUSTKEY_SHIFT_MASK))) modStr = "none";
					else modStr.erase(modStr.length()-1);
					conf.SetString(name, modStr, comment);
				}
				break;
		}
	}
};

std::vector<ConfigItem> configItems;
// var must be a persistent variable. In the case of strings, it must point to a writeable character array.
#define AddItemC(name, var, def, comment, type) configItems.push_back(ConfigItem((const char*)(CATEGORY "::" name), (void*)(&var), sizeof(var), (void*)(pint)def, (const char*)comment, (ConfigItemType)type))
#define AddItem(name, var, def, type) AddItemC(name,var,def,"",type)
#define AddUInt(name, var, def) AddItem(name,var,def,CIT_UINT)
#define AddInt(name, var, def) AddItem(name,var,def,CIT_INT)
#define AddBool(name, var, def) AddItem(name,var,def,CIT_BOOL)
#define AddBool2(name, var, def) AddItem(name,var,def,CIT_BOOLONOFF)
#define AddInvBool(name, var, def) AddItem(name,var,def,CIT_INVBOOL)
#define AddInvBool2(name, var, def) AddItem(name,var,def,CIT_INVBOOLONOFF)
#define AddVKey(name, var, def) AddItem(name,var,def,CIT_VKEY)
#define AddVKMod(name, var, def) AddItem(name,var,def,CIT_VKEYMOD)
#define AddUIntC(name, var, def, comment) AddItemC(name,var,def,comment,CIT_UINT)
#define AddIntC(name, var, def, comment) AddItemC(name,var,def,comment,CIT_INT)
#define AddBoolC(name, var, def, comment) AddItemC(name,var,def,comment,CIT_BOOL)
#define AddBool2C(name, var, def, comment) AddItemC(name,var,def,comment,CIT_BOOLONOFF)
#define AddInvBoolC(name, var, def, comment) AddItemC(name,var,def,comment,CIT_INVBOOL)
#define AddInvBool2C(name, var, def, comment) AddItemC(name,var,def,comment,CIT_INVBOOLONOFF)
#define AddStringC(name, var, buflen, def, comment) configItems.push_back(ConfigItem((const char*)(CATEGORY "::" name), (void*)var, buflen, (void*)(pint)def, (const char*)comment, CIT_STRING))
#define AddString(name, var, buflen, def) AddStringC(name, var, buflen, def, "")
// For char[] members (not TCHAR[]): buflen is a byte count and the value is
// stored as-is, without the UTF-8 -> UTF-16 conversion CIT_STRING applies.
#define AddAStringC(name, var, buflen, def, comment) configItems.push_back(ConfigItem((const char*)(CATEGORY "::" name), (void*)var, buflen, (void*)(pint)def, (const char*)comment, CIT_ASTRING))

static char filterString [1024], filterString2 [1024], snapVerString [256];
static int backdropStep;   // Debug > Backdrop, kept between sessions
static bool niceAlignment, showComments, readOnlyConfig;
static int configSort;

void WinGBPaletteToText();

void WinPreSave(ConfigFile& conf)
{
	WinGBPaletteToText();
	backdropStep = S9xGetBackdropStep();
	ToolWindows_SaveConfig(conf);
	GUI.WidescreenColumns = (Settings.Widescreen.Mode != WS_MODE_OFF) ? Settings.Widescreen.Aspect : 0;
	strcpy(filterString, "output filter: ");
	for(int i=0;i<NUM_FILTERS;i++)
	{
		static char temp [256];
		sprintf(temp, "%d=%s%c ", i, GetFilterName((RenderFilter)i), i!=NUM_FILTERS-1?',':' ');
		strcat(filterString, temp);
	}
	strcpy(filterString2, "hi-res output filter: ");
	for(int i=0;i<NUM_FILTERS;i++)
	{
		if(GetFilterHiResSupport((RenderFilter)i))
		{
			static char temp [256];
			sprintf(temp, "%d=%s%c ", i, GetFilterName((RenderFilter)i), i!=NUM_FILTERS-1?',':' ');
			strcat(filterString2, temp);
		}
	}
	sprintf(snapVerString, "Snapshot save version. Must be between 1 and %d (inclusive)", SNAPSHOT_VERSION);

//	GetWindowRect (GUI.hWnd, &GUI.window_size);
	GUI.window_size.right -= GUI.window_size.left;
	GUI.window_size.bottom -= GUI.window_size.top;

	int extra_width  = 2*(GetSystemMetrics(SM_CXBORDER) +
						  GetSystemMetrics(SM_CXDLGFRAME));
	GUI.window_size.right -= extra_width;

	int extra_height = 2*(GetSystemMetrics(SM_CYBORDER) +
						  GetSystemMetrics(SM_CYDLGFRAME)) +
						 GetSystemMetrics(SM_CYCAPTION) +
						 GetSystemMetrics(SM_CYMENU) +
						 (GUI.HideMenu ? 0 : (
						  (GUI.window_size.right <= 392 ? GetSystemMetrics(SM_CYMENU) : 0) + // HACK: accounts for menu wrapping (when width is small)
						  (GUI.window_size.right <= 208 ? GetSystemMetrics(SM_CYMENU) : 0) +
						  (GUI.window_size.right <= 148 ? GetSystemMetrics(SM_CYMENU) : 0)));
	GUI.window_size.bottom -= extra_height;

	if(GUI.window_size.bottom < 10) GUI.window_size.bottom = 10;
	if(GUI.window_size.right < 10) GUI.window_size.right = 10;

	GUI.customRomDlgSettings.window_size.right -= GUI.customRomDlgSettings.window_size.left;
	GUI.customRomDlgSettings.window_size.bottom -= GUI.customRomDlgSettings.window_size.top;

	conf.DeleteKey("Sound::Mono");
	if(configSort == 2)
		conf.ClearLines();
}
void WinPostSave(ConfigFile& conf)
{
	int extra_width  = 2*(GetSystemMetrics(SM_CXBORDER) +
						  GetSystemMetrics(SM_CXDLGFRAME));
	int extra_height = 2*(GetSystemMetrics(SM_CYBORDER) +
						  GetSystemMetrics(SM_CYDLGFRAME)) +
						 GetSystemMetrics(SM_CYCAPTION) +
						 (GUI.HideMenu ? 0 : (GetSystemMetrics(SM_CYMENU) +
						  (GUI.window_size.right <= 392 ? GetSystemMetrics(SM_CYMENU) : 0) + // HACK: accounts for menu wrapping (when width is small)
						  (GUI.window_size.right <= 208 ? GetSystemMetrics(SM_CYMENU) : 0) +
						  (GUI.window_size.right <= 148 ? GetSystemMetrics(SM_CYMENU) : 0)));
	GUI.window_size.right += GUI.window_size.left;
	GUI.window_size.bottom += GUI.window_size.top;
	GUI.window_size.right += extra_width;
	GUI.window_size.bottom += extra_height;

	GUI.customRomDlgSettings.window_size.right += GUI.customRomDlgSettings.window_size.left;
	GUI.customRomDlgSettings.window_size.bottom += GUI.customRomDlgSettings.window_size.top;
}
// "RRGGBB,RRGGBB,RRGGBB,RRGGBB" per row, lightest shade first. Anything
// unparseable leaves that shade at the ramp the core falls back to, so a
// hand-edited typo costs one color rather than a black screen.
void WinGBPaletteFromText()
{
	static const uint32 ramp[4] = { 0xFFFFFF, 0xADADAD, 0x525252, 0x000000 };
	for (int reg = 0; reg < 3; reg++)
	{
		const char *p = GUI.GBPaletteText[reg];
		for (int shade = 0; shade < 4; shade++)
		{
			// commas are the field separators, so an empty field keeps its slot
			while (*p == ' ' || *p == '#') p++;
			char *end = NULL;
			const unsigned long v = strtoul(p, &end, 16);
			Settings.GBPalette[reg][shade] = (end != p) ? (uint32)(v & 0xFFFFFF)
			                                            : ramp[shade];
			p = (end != p) ? end : p;
			while (*p && *p != ',') p++;
			if (*p == ',') p++;
		}
	}
}

void WinGBPaletteToText()
{
	for (int reg = 0; reg < 3; reg++)
		sprintf(GUI.GBPaletteText[reg], "%06X,%06X,%06X,%06X",
		        (unsigned)Settings.GBPalette[reg][0], (unsigned)Settings.GBPalette[reg][1],
		        (unsigned)Settings.GBPalette[reg][2], (unsigned)Settings.GBPalette[reg][3]);
}

void WinPostLoad(ConfigFile& conf)
{
	WinGBPaletteFromText();
	S9xSetWidescreenDefaults(&Settings.Widescreen);
	Settings.Widescreen.Mode = GUI.WidescreenColumns ? WS_MODE_ON : WS_MODE_OFF;
	if (GUI.WidescreenColumns)
		Settings.Widescreen.Aspect = GUI.WidescreenColumns;
	// A file from before the shape was recorded: the window was last saved
	// with whatever the option was.
	if (GUI.WindowColumns < 0)
		GUI.WindowColumns = GUI.WidescreenColumns;
	int i;
	if(Settings.DisplayPressedKeys) Settings.DisplayPressedKeys = 2;
	for(i=0;i<8;i++) Joypad[i+8].Enabled = Joypad[i].Enabled;
	if(GUI.MaxRecentGames < 1) GUI.MaxRecentGames = 1;
	if(GUI.MaxRecentGames > MAX_RECENT_GAMES_LIST_SIZE) GUI.MaxRecentGames = MAX_RECENT_GAMES_LIST_SIZE;
    if(GUI.rewindGranularity==0) GUI.rewindGranularity = 1;
	// a cap below 1x would be slow motion
	if(GUI.FastForwardSpeed && GUI.FastForwardSpeed < 100) GUI.FastForwardSpeed = 100;
	if(GUI.FastForwardSpeedGB && GUI.FastForwardSpeedGB < 100) GUI.FastForwardSpeedGB = 100;
	for (unsigned int *sens : { &GUI.GBTiltSensitivity, &GUI.GBTiltSensitivityStick, &GUI.GBTiltSensitivityMotion })
		*sens = *sens < 10 ? 10 : *sens > 200 ? 200 : *sens;
	if(GUI.GBTiltSource > 2) GUI.GBTiltSource = 0;
	WinCheckBackdropCycle();
	S9xSetBackdropStep(backdropStep, false);
	ToolWindows_LoadConfig(conf);
	bool gap = false;
	for(i=0;i<MAX_RECENT_GAMES_LIST_SIZE;i++) // remove gaps in recent games list
	{
		if(!*GUI.RecentGames[i])
			gap = true;
		else if(gap)
		{
			memmove(GUI.RecentGames[i-1], GUI.RecentGames[i], MAX_PATH * sizeof(TCHAR));
			*GUI.RecentGames[i] = TEXT('\0');
			gap = false;
			i = -1;
		}
	}

    if (Settings.MaxSpriteTilesPerLine != 34 && Settings.MaxSpriteTilesPerLine != 128)
        Settings.MaxSpriteTilesPerLine = 34;

    // The core and the other ports read [Display]; honour it when win32's own key is absent.
    if (!conf.Exists("Settings::MessageDisplayTime") && conf.Exists("Display::MessageDisplayTime"))
        Settings.InitialInfoStringTimeout = conf.GetUInt("Display::MessageDisplayTime", 120);

    if (Settings.PF94TimerMinutes < 3 || Settings.PF94TimerMinutes > 18)
        Settings.PF94TimerMinutes = 6;

    if (Settings.PF94TimerDisplay < 0 || Settings.PF94TimerDisplay > 2)
        Settings.PF94TimerDisplay = 0;

    if (Settings.CC92TimerMinutes < 3 || Settings.CC92TimerMinutes > 18)
        Settings.CC92TimerMinutes = 6;

    if (Settings.CC92TimerDisplay < 0 || Settings.CC92TimerDisplay > 2)
        Settings.CC92TimerDisplay = 0;

    switch (Settings.OverclockMode)
    {
        default:
        case 0:
            Settings.OneClockCycle = 6;
            Settings.OneSlowClockCycle = 8;
            Settings.TwoClockCycles = 12;
            break;
        case 1:
            Settings.OneClockCycle = 6;
            Settings.OneSlowClockCycle = 6;
            Settings.TwoClockCycles = 12;
            break;
        case 2:
            Settings.OneClockCycle = 4;
            Settings.OneSlowClockCycle = 5;
            Settings.TwoClockCycles = 8;
            break;
        case 3:
            Settings.OneClockCycle = 3;
            Settings.OneSlowClockCycle = 4;
            Settings.TwoClockCycles = 6;
            break;
    }

	ConfigFile::SetNiceAlignment(niceAlignment);
	ConfigFile::SetShowComments(showComments);
	ConfigFile::SetAlphaSort(configSort==2);
	ConfigFile::SetTimeSort(configSort==1);

#ifdef RETROACHIEVEMENTS_SUPPORT
	// Repair configs written by builds that stored these char[] fields through
	// CIT_STRING, which widened them to UTF-16: reading them back narrow stopped
	// at the first embedded NUL, so "SuperSnes9x" was saved back out as "S" and
	// the user agent went out as "S/1.63". The user agent is always SuperSnes9x,
	// so anything else here is corrupt or the retired RASnes9x/1.2 identity.
	if (strcmp(GUI.RAEmulatorName, "SuperSnes9x") != 0)
		strcpy(GUI.RAEmulatorName, "SuperSnes9x");

	// A token truncated the same way can never authenticate — drop the saved
	// credentials so the user is prompted to log in again.
	if (GUI.RAApiToken[0] && strlen(GUI.RAApiToken) < 8)
	{
		GUI.RAApiToken[0] = '\0';
		GUI.RAUsername[0] = '\0';
	}
#endif

	// Same repair for the BIOS Manager paths: builds that stored them through
	// CIT_STRING wrote each pair of path bytes out as one UTF-8 character, so
	// widening the saved text back to UTF-16 recovers the original bytes.
	// Only adopt the result when it names a readable file of the expected size.
	for (int slot = 0; slot < S9X_NUM_BIOS_SLOTS; slot++)
	{
		char saved[S9X_BIOS_PATH_MAX];
		strncpy(saved, S9xGetBiosPath(slot), S9X_BIOS_PATH_MAX - 1);
		saved[S9X_BIOS_PATH_MAX - 1] = '\0';
		if (!saved[0] || S9xBiosPathUsable(slot))
			continue;

		wchar_t wide[S9X_BIOS_PATH_MAX] = { 0 };
		if (MultiByteToWideChar(CP_UTF8, 0, saved, -1, wide, S9X_BIOS_PATH_MAX / 2) <= 0)
			continue;

		char recovered[S9X_BIOS_PATH_MAX];
		strncpy(recovered, (const char *) wide, S9X_BIOS_PATH_MAX - 1);
		recovered[S9X_BIOS_PATH_MAX - 1] = '\0';

		S9xSetBiosPath(slot, recovered);
		if (!S9xBiosPathUsable(slot))
			S9xSetBiosPath(slot, saved);
	}

	// Emulation -> Game Boy Model is the console selector now, so a hand-edited
	// value has to be caught here rather than trusted straight out of the file.
	// This also folds the two retired Automatic entries onto the one that
	// replaced them.
	Settings.GBBootPolicy = S9xNormalizeGBBootPolicy(Settings.GBBootPolicy);
	// 0 was the old "No BIOS" entry, which the menu can no longer set.
	if (Settings.SGB_BIOSPreference == 0 || Settings.SGB_BIOSPreference > 2)
		Settings.SGB_BIOSPreference = 2;

	WinPostSave(conf);
}

void WinPreLoad(ConfigFile& conf)
{
	if(conf.Exists("Config::Sort"))
	{
		if(conf.GetUInt("Config::Sort") == 1)
		{
			configSort = 1;
			ConfigFile::SetAlphaSort(configSort==2);
			ConfigFile::SetTimeSort(configSort==1);
			conf.ClearLines();
		}
	}
	else
	{
		conf.DeleteKey("Config::Sort");
	}
}


// and now for the important part,
// which determines what goes into and comes out of the config file:
// add all of the things we want to save and load to a list
// (but don't actually save or load anything yet)
void WinRegisterConfigItems()
{
#define CATEGORY "Config"
	AddBool2C("NiceAlignment", niceAlignment, true, "on to line up the =, :, and # in each section of this config file");
	AddBool2C("Comments", showComments, true, "on to keep comments such as this in this config file. To update/refresh all comments, set this to false and run Snes9x, then set it to true and run Snes9x again.");
	AddUIntC("Sort", configSort, 1, "ordering within sections: 0=allow reordering, 1=force default order, 2=sort alphabetically");
	AddBoolC("Lock", readOnlyConfig, false, "if true, prevents Snes9x from editing this configuration file (or making it read-only while it is running)");
#undef CATEGORY
#define CATEGORY "Display"
	AddBool2("Transparency", Settings.Transparency, true);
	AddBoolC("BilinearMode7", Settings.BilinearMode7, false, "true to smooth Mode 7 backgrounds (F-Zero, Super Mario Kart, Pilotwings) by blending neighbouring texels; a real SNES doesn't");
	AddBoolC("MessagesInImage", Settings.AutoDisplayMessages, false, "true to draw text inside the SNES image (will get into AVIs, screenshots, and filters)");
	AddBool2C("FrameRate", Settings.DisplayFrameRate, false, "on to display the framerate (will be inaccurate if AutoMaxSkipFrames is too small)");
	AddBoolC("DisplayInput", Settings.DisplayPressedKeys, false, "true to show which buttons are pressed");
	AddBoolC("DisplayFrameCount", Settings.DisplayMovieFrame, true, "true to show the frame count when a movie is playing");
	AddUIntC("BlendGBFrames", Settings.GBFrameBlend, 0, "Game Boy frame-blend mode: 0=off, 1=Simple Blend (mix each frame 50/50 with the previous, fixes flicker-based fake transparency e.g. Chikyuu Kaihou Gun ZAS), 2=LCD Blend (slow-decay LCD-style ghosting)");
	AddUIntC("BlendGBFramesLayer", Settings.GBFrameBlendLayer, 0, "which Game Boy layer the frame-blend applies to: 0=all, 1=background (BG, keeps moving sprites crisp), 2=window, 3=sprites");
	AddBoolC("BlendGBFramesAuto", Settings.GBFrameBlendAuto, true, "true to auto-pick the GB frame-blend per game from a built-in known-flicker-game table at load (and turn it off for unlisted games); false to apply the manual mode/layer to every GB game");
	AddBoolC("GBVideoCamera", Settings.GBVideoCamera, false, "true to feed a connected USB webcam into the Game Boy Camera (Pocket Camera) cart's image sensor");
	AddUIntC("GBVideoCameraIndex", Settings.GBVideoCameraIndex, 0, "index of the selected webcam in the system device list (set via Display Settings > Game Boy Image)");
#undef CATEGORY
#define CATEGORY "Display\\Win"
	AddUIntC("OutputMethod", GUI.outputMethod, 1, "0=DirectDraw, 1=Direct3D, 2=OpenGL");
	AddUIntC("FilterType", GUI.Scale, 0, filterString);
	AddUIntC("FilterHiRes", GUI.ScaleHiRes, 0, filterString2);
	AddBoolC("BlendHiRes", GUI.BlendHiRes, true, "true to horizontally blend Hi-Res images (better transparency effect on filters that do not account for this)");
	AddBoolC("NTSCScanlines", GUI.NTSCScanlines, true, "true to use scanlines with Blargg's NTSC filters");
	AddBoolC("ShaderEnabled", GUI.shaderEnabled, false, "true to use pixel shader (if supported by output method)");
	AddStringC("Direct3D:D3DShader", GUI.D3DshaderFileName, MAX_PATH, "", "shader filename for Direct3D mode (HLSL effect file or CG shader");
	AddStringC("OpenGL:OGLShader", GUI.OGLshaderFileName, MAX_PATH, "", "shader filename for OpenGL mode (bsnes-style XML shader or CG shader)");
	AddBoolC("OpenGL:DisablePBOs", GUI.OGLdisablePBOs, true, "do not use PBOs in OpenGL mode, even if the video card supports them");
	AddBoolC("ExtendHeight", Settings.ShowOverscan, false, "true to display an extra 15 pixels at the bottom, which few games use. Also increases AVI output size from 256x224 to 256x240.");
	AddIntC("Widescreen", GUI.WidescreenColumns, 0, "widescreen width for supported games, in extra columns per side: 0 (none), 48 (352 wide, 16:9), 64 (384, 2:1), 96 (448, experimental), 112 (480, experimental); the patch is applied in memory only");
	AddBoolC("AlwaysCenterImage", GUI.AlwaysCenterImage,false, "true to center the image even if larger than window");
	// Video > 3D Display > Settings...
	AddIntC("3DDisplay:BG1Depth", Win3DOptions().layerDepth[0], 8, "BG1's thickness under Apply Depth, in pixels (0-32, 0 flat)");
	AddIntC("3DDisplay:BG2Depth", Win3DOptions().layerDepth[1], 8, "BG2's thickness under Apply Depth, in pixels (0-32, 0 flat)");
	AddIntC("3DDisplay:BG3Depth", Win3DOptions().layerDepth[2], 8, "BG3's thickness under Apply Depth, in pixels (0-32, 0 flat)");
	AddIntC("3DDisplay:BG4Depth", Win3DOptions().layerDepth[3], 8, "BG4's thickness under Apply Depth, in pixels (0-32, 0 flat)");
	AddIntC("3DDisplay:SpritesDepth", Win3DOptions().layerDepth[4], 8, "the sprites' thickness under Apply Depth, in pixels (0-32, 0 flat); with DepthByTile, a 16-wide sprite's");
	AddIntC("3DDisplay:BackdropDepth", Win3DOptions().layerDepth[5], 8, "the backdrop's thickness under Apply Depth, in pixels (0-32, 0 flat)");
	AddIntC("3DDisplay:BG1Position", Win3DOptions().layerPosition[0], 0, "BG1's place in the stack, moved nearer (+) or farther (-), in lines (-120 to 120)");
	AddIntC("3DDisplay:BG2Position", Win3DOptions().layerPosition[1], 0, "BG2's place in the stack, moved nearer (+) or farther (-), in lines (-120 to 120)");
	AddIntC("3DDisplay:BG3Position", Win3DOptions().layerPosition[2], 0, "BG3's place in the stack, moved nearer (+) or farther (-), in lines (-120 to 120)");
	AddIntC("3DDisplay:BG4Position", Win3DOptions().layerPosition[3], 0, "BG4's place in the stack, moved nearer (+) or farther (-), in lines (-120 to 120)");
	AddIntC("3DDisplay:SpritesPosition", Win3DOptions().layerPosition[4], 0, "the sprites' place in the stack, moved nearer (+) or farther (-), in lines (-120 to 120)");
	AddIntC("3DDisplay:BackdropPosition", Win3DOptions().layerPosition[5], 0, "the backdrop's place in the stack, moved nearer (+) or farther (-), in lines (-120 to 120)");
	AddBoolC("3DDisplay:DepthByTile", Win3DOptions().tiles, true, "true to make solid tiles and bigger sprites stand out further under Apply Depth");
	AddIntC("3DDisplay:SolidTiles", Win3DOptions().solidTiles, 200, "a solid tile's thickness with DepthByTile, in percent of its layer's (100-400)");
	AddIntC("3DDisplay:Roundness", Win3DOptions().roundness, 4, "Apply Smoothing's corner rounding, in quarter pixels (1-12)");
	AddIntC("3DDisplay:EdgeRadius", Win3DOptions().edgeRadius, 2, "Apply Round Sharp Edges' radius, in pixels (1-12)");
	AddIntC("3DDisplay:Shape", Win3DOptions().shape, 0, "the layers' shape under Apply Depth: 0 slabs, 1 clay, 2 voxels");
	AddIntC("3DDisplay:LightDirection", Win3DOptions().lightDirection, 315, "where the light comes from, in degrees clockwise from straight above (0-359)");
	AddIntC("3DDisplay:LightHeight", Win3DOptions().lightHeight, 60, "how high the light is over the layers, in degrees (10-80)");
	AddIntC("3DDisplay:BG1Shadow", Win3DOptions().layerShadow[0], 50, "how dark BG1's shadow is under Apply Shadows, in percent (0-100, 0 none)");
	AddIntC("3DDisplay:BG2Shadow", Win3DOptions().layerShadow[1], 50, "how dark BG2's shadow is under Apply Shadows, in percent (0-100, 0 none)");
	AddIntC("3DDisplay:BG3Shadow", Win3DOptions().layerShadow[2], 50, "how dark BG3's shadow is under Apply Shadows, in percent (0-100, 0 none)");
	AddIntC("3DDisplay:BG4Shadow", Win3DOptions().layerShadow[3], 50, "how dark BG4's shadow is under Apply Shadows, in percent (0-100, 0 none)");
	AddIntC("3DDisplay:SpritesShadow", Win3DOptions().layerShadow[4], 50, "how dark the sprites' shadow is under Apply Shadows, in percent (0-100, 0 none)");
	AddIntC("3DDisplay:ShadowTilt", Win3DOptions().shadowTilt, 0, "shadows leaned back from the foot of each shape, in degrees: 0 on the layers behind, 90 on the ground (0-90)");
	AddIntC("3DDisplay:TiltShiftBlur", Win3DOptions().blur, 4, "Apply Tilt-Shift's blur (1-10)");
	AddIntC("3DDisplay:Haze", Win3DOptions().hazeAmount, 50, "Apply Haze's strength, in percent (0-100)");
	AddIntC("3DDisplay:EyeDistance", Win3DOptions().eyeDistance, 6, "Stereo 3D's distance between the eyes (1-20)");
	AddIntC("Window:Width", GUI.window_size.right, 512, "256=1x, 512=2x, 768=3x, 1024=4x, etc. (usually)");
	AddIntC("Window:Height", GUI.window_size.bottom, 448, "224=1x, 448=2x, 672=3x,  896=4x, etc. (usually)");
	AddIntC("Window:Left", GUI.window_size.left, 0, "in pixels from left edge of screen");
	AddIntC("Window:Top", GUI.window_size.top, 0, "in pixels from top edge of screen");
	AddBool("Window:Maximized", GUI.window_maximized, false);
	AddIntC("Window:Columns", GUI.WindowColumns, -1, "the shape Window:Width was saved in: 0 = the SNES's own 256 columns, else the widescreen columns per side it was widened for");
	AddIntC("Window:SizedFor", GUI.WindowSizedFor, 0, "which console Window:Width/Height belongs to: 0=SNES, 1=Game Boy");
	AddIntC("Window:SNESWidth", GUI.WindowSizeSnesW, 0, "client width the window returns to for SNES content (0 = keep the zoom it has)");
	AddIntC("Window:SNESHeight", GUI.WindowSizeSnesH, 0, "client height for SNES content");
	AddIntC("Window:GBWidth", GUI.WindowSizeGBW, 0, "client width the window returns to for Game Boy content (0 = keep the zoom it has)");
	AddIntC("Window:GBHeight", GUI.WindowSizeGBH, 0, "client height for Game Boy content");
	AddIntC("Window:Icon", GUI.IconIndex, 1, "selected window/taskbar icon (1-4), choose via File > Choose Icon");
	AddBoolC("Window:WriteIconToExe", GUI.ExeIconRewriteOK, false, "when true, choosing a logo also rewrites the .exe file icon on disk (toggle via Emulation > Hacks > Allow .exe icon replacement)");
	AddIntC("CustomRomDialog:Width", GUI.customRomDlgSettings.window_size.right, 660, "");
	AddIntC("CustomRomDialog:Height", GUI.customRomDlgSettings.window_size.bottom, 400, "");
	AddIntC("CustomRomDialog:Left", GUI.customRomDlgSettings.window_size.left, 50, "in pixels from left edge of screen");
	AddIntC("CustomRomDialog:Top", GUI.customRomDlgSettings.window_size.top, 50, "in pixels from top edge of screen");
	AddBool("CustomRomDialog:Maximized", GUI.customRomDlgSettings.window_maximized, false);
	AddIntC("CustomRomDialog:FolderPaneWidth", GUI.customRomDlgSettings.folderPaneWidth, 230, "");
	AddIntC("CustomRomDialog:DescColumnWidth", GUI.customRomDlgSettings.columnDescription, 112, "");
	AddIntC("CustomRomDialog:FilenameColumnWidth", GUI.customRomDlgSettings.columnFilename, 196, "");
	AddIntC("CustomRomDialog:SizeColumnWidth", GUI.customRomDlgSettings.columnSize, 67, "");
	// Tool windows (tool_windows.cpp): place, size, open at exit, in the Tool Window.
	for (const ToolConfigItem &t : ToolWindows_ConfigItems(CATEGORY))
		configItems.push_back(ConfigItem(t.name, t.addr, t.size, (void*)(pint)t.def, t.comment, t.isBool ? CIT_BOOL : CIT_INT));
	AddBoolC("Stretch:Enabled", GUI.Stretch, true, "true to stretch the game image to fill the window or screen");
	AddBoolC("Stretch:MaintainAspectRatio", GUI.AspectRatio, true, "prevents stretching from changing the aspect ratio");
	AddBoolC("Stretch:IntegerScaling", GUI.IntegerScaling, false, "scales image height to exact integer multiples");
	AddUIntC("Stretch:AspectRatioBaseWidth", GUI.AspectWidth, 256, "base width for aspect ratio calculation (AR=AspectRatioBaseWidth/224), default is 256 - set to 299 for 4:3 aspect ratio");
	AddBoolC("Stretch:BilinearFilter", Settings.BilinearFilter, true, "allows bilinear filtering of stretching. Depending on your video card and the window size, this may result in a lower framerate.");
	AddBoolC("Stretch:LocalVidMem", GUI.LocalVidMem, true, "determines the location of video memory in DirectDraw mode. May increase or decrease rendering performance, depending on your setup and which filter and stretching options are active.");
	AddBool("Fullscreen:Enabled", GUI.FullScreen, false);
	AddUInt("Fullscreen:Width", GUI.FullscreenMode.width, 640);
	AddUInt("Fullscreen:Height", GUI.FullscreenMode.height, 480);
	AddUInt("Fullscreen:Depth", GUI.FullscreenMode.depth, 16);
	AddUInt("Fullscreen:RefreshRate", GUI.FullscreenMode.rate, 60);
	AddBool("Fullscreen:DoubleBuffered", GUI.DoubleBuffered, false);
	AddBoolC("Fullscreen:FullscreenOnOpen", GUI.FullscreenOnOpen, false, "Change to fullscreen when opening a ROM.");
	AddBoolC("Fullscreen:EmulateFullscreen", GUI.EmulateFullscreen, true,"true makes snes9x create a window that spans the entire screen when going fullscreen");
	AddBoolC("HideMenu", GUI.HideMenu, false, "true to auto-hide the menu bar on startup.");
	AddBoolC("Vsync", GUI.Vsync, false, "true to enable Vsync");
	AddBoolC("ReduceInputLag", GUI.ReduceInputLag, false, "true to reduce input lag by hard synchronization");
    AddBoolC("DWMSync", GUI.DWMSync, false, "sync to DWM compositor if it is running");
	AddUIntC("OSDSize", GUI.OSDSize, 24, "Size of On-Screen Display");
	AddIntC("RunAhead", Settings.RunAhead, 0, "number of frames to run ahead for reduced input latency (0=off, 1-4)");
	AddBoolC("ColorCorrection", Settings.ColorCorrection, false, "true to put SNES output through the SNES CRT curve (Super Game Boy sessions too, where the SNES draws the picture)");
	AddBoolC("ColorCorrectionGBC", Settings.ColorCorrectionGBC, false, "true to put Game Boy Color output through that LCD panel's curve");
	AddBoolC("AdjustmentsEnabled", Settings.AdjustmentsEnabled, false, "true to apply gamma/contrast/saturation adjustments");
	AddIntC("Gamma", Settings.Gamma, 0, "gamma adjustment (-100..+100, 0=no change)");
	AddIntC("Contrast", Settings.Contrast, 0, "contrast adjustment (-100..+100, 0=no change)");
	AddIntC("Saturation", Settings.Saturation, 0, "saturation adjustment (-100..+100, 0=no change)");
#undef CATEGORY
#define CATEGORY "Settings"
	AddUIntC("FrameSkip", Settings.SkipFrames, AUTO_FRAMERATE, "200=automatic (limits at 50/60 fps), 0=none, 1=skip every other, ...");
	AddUIntC("AutoMaxSkipFramesAtOnce", Settings.AutoMaxSkipFrames, 0, "most frames to skip at once to maintain speed in automatic mode, don't set to more than 1 or 2 frames because the skipping algorithm isn't very smart");
	AddUIntC("TurboFrameSkip", Settings.TurboSkipFrames, 15, "how many frames to skip when in fast-forward mode");
	AddUIntC("FastForwardSpeed", GUI.FastForwardSpeed, 400, "fast-forward speed cap in percent of normal speed (e.g. 400 = 4x), 0 = unlimited");
	AddUIntC("FastForwardSpeedGB", GUI.FastForwardSpeedGB, 400, "the same cap for Game Boy games (GB, GBC, Super Game Boy)");
	AddUIntC("GBTiltSensitivity", GUI.GBTiltSensitivity, 100, "how far a Game Boy tilt hotkey tilts the console, in percent of 1 g (10-200)");
	AddUIntC("GBTiltSource", GUI.GBTiltSource, 0, "what tilts the Game Boy besides the tilt hotkeys: 0=nothing, 1=a gamepad's left stick, 2=a gamepad's motion sensor");
	AddUIntC("GBTiltSensitivityStick", GUI.GBTiltSensitivityStick, 100, "how far a full push of the stick tilts it, in percent of 1 g (10-200)");
	AddUIntC("GBTiltSensitivityMotion", GUI.GBTiltSensitivityMotion, 100, "how much of the motion sensor's tilt reaches it, in percent (10-200)");
	AddAStringC("BackdropCycle", GUI.BackdropCycle, sizeof(GUI.BackdropCycle), "1,2,3,4", "the colors the Toggle backdrop hotkey steps through after Game's Own, in order: 1=magenta, 2=green, 3=cyan, 4=checkerboard; a leading - skips one");
	AddIntC("Backdrop", backdropStep, 0, "the Debug > Backdrop color: 0=Game's Own, 1=magenta, 2=green, 3=cyan, 4=checkerboard");
	AddUInt("AutoSaveDelay", Settings.AutoSaveDelay, 30);
	AddBool("BlockInvalidVRAMAccess", Settings.BlockInvalidVRAMAccessMaster, true);
	AddBool2C("SnapshotScreenshots", Settings.SnapshotScreenshots, true, "on to save the screenshot in each snapshot, for loading-when-paused display");
	AddBoolC("MovieTruncateAtEnd", Settings.MovieTruncate, true, "true to truncate any leftover data in the movie file after the current frame when recording stops");
	AddBoolC("MovieNotifyIgnored", Settings.MovieNotifyIgnored, false, "true to display \"(ignored)\" in the frame counter when recording when the last frame of input was not used by the SNES (such as lag or loading frames)");
	AddBool("DisplayWatchedAddresses", Settings.DisplayWatchedAddresses, true);
	AddBool2C("WrongMovieStateProtection", Settings.WrongMovieStateProtection, true, "off to allow states to be loaded for recording from a different movie than they were made in");
	AddUIntC("MessageDisplayTime", Settings.InitialInfoStringTimeout, 120, "display length of messages, in frames. set to 0 to disable all message text");
#undef CATEGORY
#define CATEGORY "Settings\\Win"
    AddUIntC("RewindBufferSize", GUI.rewindBufferSize, 0, "rewind buffer size in MB - 0 disables rewind support");
    AddUIntC("RewindGranularity", GUI.rewindGranularity, 1, "rewind granularity - rewind takes a snapshot each x frames");
	AddBoolC("PauseWhenInactive", GUI.InactivePause, TRUE, "true to pause Snes9x when it is not the active window");
	AddBoolC("CustomRomOpenDialog", GUI.CustomRomOpen, false, "false to use standard Windows open dialog for the ROM open dialog");
	AddBoolC("AddToRegistry", GUI.AddToRegistry, false, "true to add file association entries to the registry at startup");
	AddBoolC("AssociateSfc", GUI.AssocSfc, true, "when AddToRegistry is set, associate .sfc ROMs with SuperSnes9x");
	AddBoolC("AssociateSmc", GUI.AssocSmc, true, "when AddToRegistry is set, associate .smc ROMs with SuperSnes9x");
	AddBoolC("AssociateSwc", GUI.AssocSwc, true, "when AddToRegistry is set, associate .swc ROMs with SuperSnes9x");
	AddBoolC("AssociateFig", GUI.AssocFig, true, "when AddToRegistry is set, associate .fig ROMs with SuperSnes9x");
	AddBoolC("AssociateBs", GUI.AssocBs, false, "when AddToRegistry is set, associate .bs (Satellaview) ROMs with SuperSnes9x");
	AddBoolC("AssociateSt", GUI.AssocSt, false, "when AddToRegistry is set, associate .st (Sufami Turbo) ROMs -- off by default, .st is also Atari ST disk images");
	AddBoolC("AssociateGb", GUI.AssocGb, true, "when AddToRegistry is set, associate .gb ROMs with SuperSnes9x");
	AddBoolC("AssociateGbc", GUI.AssocGbc, true, "when AddToRegistry is set, associate .gbc ROMs with SuperSnes9x");
	AddBoolC("AssociateUseExeIcon", GUI.AssocUseExeIcon, false, "when AddToRegistry is set, use the File > Choose Icon selection for every registered type instead of the per-type icons");
	AddBoolC("AVIHiRes", GUI.AVIHiRes, false, "true to record AVI in Hi-Res scale");
	AddBoolC("ConfirmSaveLoad", GUI.ConfirmSaveLoad, false, "true to ask for confirmation when saving/loading");
	AddBoolC("DisableResize", GUI.DisableResize, false, "true to lock the window size, so the frame cannot be dragged with the mouse (avoids accidental resizes in Super Scope games)");
	AddBoolC("AlwaysOnTop", GUI.AlwaysOnTop, false, "true to keep the window above all other windows");
	AddAStringC("GBPaletteBackground", GUI.GBPaletteText[0], sizeof(GUI.GBPaletteText[0]), "FFFFFF,ADADAD,525252,000000", "the four shades a plain Game Boy screen draws the background in, lightest first (Video > Color Correction)");
	AddAStringC("GBPaletteSprites1", GUI.GBPaletteText[1], sizeof(GUI.GBPaletteText[1]), "FFFFFF,ADADAD,525252,000000", "the same for sprites using OBP0");
	AddAStringC("GBPaletteSprites2", GUI.GBPaletteText[2], sizeof(GUI.GBPaletteText[2]), "FFFFFF,ADADAD,525252,000000", "the same for sprites using OBP1");
	AddStringC("Language", GUI.UILanguage, 64, "", "UI language: code matching a file in i18n\\<code>.po (e.g. ja, de, pt_BR); empty = English");
	AddBoolC("FrameAdvanceSkipsNonInput", GUI.FASkipsNonInput, false, "causes frame advance to fast-forward past frames where the game is definitely not checking input, such as during lag or loading time. EXPERIMENTAL");
	AddBool("MovieDefaultClearSRAM", GUI.MovieClearSRAM, false);
	AddBool("MovieDefaultStartFromReset", GUI.MovieStartFromReset, false);
	AddBool("MovieDefaultReadOnly", GUI.MovieReadOnly, true);
	AddUInt("CurrentSaveSlot", GUI.CurrentSaveSlot, 0);
	AddUIntC("MaxRecentGames", GUI.MaxRecentGames, 14, "max recent games to show in the recent games menu (must be <= 32)");
#undef CATEGORY
#define CATEGORY "Settings\\Win\\Files"
	AddStringC("Dir:Roms", GUI.RomDir, _MAX_PATH, ".\\Roms", "directory where the Open ROM dialog will start");
	AddStringC("Dir:Screenshots", GUI.ScreensDir, _MAX_PATH, ".\\Screenshots", "directory where screenshots will be saved");
	AddStringC("Dir:Movies", GUI.MovieDir, _MAX_PATH, ".\\Movies", "the default directory for recorded movie (.smv) files");
	AddStringC("Dir:SPCs", GUI.SPCDir, _MAX_PATH, ".\\SPCs", "directory where SPCs will be saved");
	AddStringC("Dir:Savestates", GUI.FreezeFileDir, _MAX_PATH, ".\\Saves", "directory where savestates will be created and loaded from");
	AddStringC("Dir:SRAM", GUI.SRAMFileDir, _MAX_PATH, ".\\Saves", "directory where battery saves will be created and loaded from");
	AddStringC("Dir:Cheats", GUI.CheatDir, _MAX_PATH, ".\\Cheats", "directory in which cheats (.cht files) will be looked for");
	AddStringC("Dir:Patches", GUI.PatchDir, _MAX_PATH, ".\\Patches", "directory in which ROM patches (.ips/.bps/.ups files) will be looked for");
	AddStringC("Dir:Bios", GUI.BiosDir, _MAX_PATH, ".\\BIOS", "folder the BIOS Manager's Select... dialog starts in; blank or missing = next to the executable");
	AddStringC("Dir:SatData", GUI.SatDir, _MAX_PATH, ".\\SatData", "directory where Satellaview Signal Data files will be located");
	AddStringC("Dir:Profiles", GUI.ProfileDir, _MAX_PATH, ".\\Profiles", "directory where saved profiles (such as the tilemap viewers' layer stacks) are kept");
	AddBoolC("Dir:Lock", GUI.LockDirectories, false, "true to prevent Snes9x from changing configured directories when you browse to a new location");
	#define ADD(n) AddString("Rom:RecentGame" #n, GUI.RecentGames[n-1], MAX_PATH, "")
		ADD(1);  ADD(2);  ADD(3);  ADD(4);  ADD(5);  ADD(6);  ADD(7);  ADD(8);
		ADD(9);  ADD(10); ADD(11); ADD(12); ADD(13); ADD(14); ADD(15); ADD(16);
		ADD(17); ADD(18); ADD(19); ADD(20); ADD(21); ADD(22); ADD(23); ADD(24);
		ADD(25); ADD(26); ADD(27); ADD(28); ADD(29); ADD(30); ADD(31); ADD(32);
		assert(MAX_RECENT_GAMES_LIST_SIZE == 32);
	#undef ADD
	AddString("Rom:MultiCartA", multiRomA, _MAX_PATH, "");
	AddString("Rom:MultiCartB", multiRomB, _MAX_PATH, "");
#undef CATEGORY
#define	CATEGORY "Lua"
	AddStringC("Dir", GUI.LuaDir, MAX_PATH, "", "folder last browsed for a Lua script");
	#define ADD(n) AddString("RecentScript" #n, GUI.LuaRecentScripts[n-1], MAX_PATH, "")
		ADD(1); ADD(2); ADD(3); ADD(4); ADD(5); ADD(6); ADD(7); ADD(8); ADD(9); ADD(10);
	#undef ADD
	#define ADD(n) AddString("OpenScript" #n, GUI.LuaOpenScripts[n-1], MAX_PATH, "")
		ADD(1);  ADD(2);  ADD(3);  ADD(4);  ADD(5);  ADD(6);  ADD(7);  ADD(8);
		ADD(9);  ADD(10); ADD(11); ADD(12); ADD(13); ADD(14); ADD(15); ADD(16);
	#undef ADD
	AddInt("WindowX", GUI.LuaWindowX, 0);
	AddInt("WindowY", GUI.LuaWindowY, 0);
	AddInt("WindowWidth", GUI.LuaWindowWidth, 0);
	AddInt("WindowHeight", GUI.LuaWindowHeight, 0);
	AddIntC("FontSize", GUI.LuaFontSize, 10, "Lua editor font size in points");
	AddBoolC("ShowReference", GUI.LuaShowReference, true, "true to show the API reference beside the Lua editor");
	AddBoolC("BreakOnError", GUI.LuaBreakOnError, false, "true to stop a Lua script in the debugger when it errors");
	AddIntC("PanelHeight", GUI.LuaPanelHeight, 0, "height of the panel under the Lua editor in pixels, 0 for the default");
#undef CATEGORY
#define	CATEGORY "HexEditor"
	AddIntC("Columns", GUI.HexEditorColumns, 16, "bytes per row in Tools > Hex Editor: 8, 16 or 32");
	AddBoolC("ShowCharacters", GUI.HexEditorShowChars, true, "true to show each row's bytes as characters too");
	AddBoolC("HighDensity", GUI.HexEditorDense, false, "true for tighter rows");
	AddBoolC("ShowTooltips", GUI.HexEditorTooltips, true, "true to show the address and value of the byte under the mouse");
#undef CATEGORY
#define	CATEGORY "Viewers"
	// The Tools viewers' options as last set (debug_viewer_common.h).
#define VIEWER_RATE_COMMENT "auto update at most once per this many ms: 0 (every frame), 250, 500, 1000 or 2000"
	AddBoolC("SnapToGrid", ViewerMarqueeSnap(), false, "true for the viewers' Snap to Grid: the Rectangle Select takes whole tiles");
	AddIntC("TileViewer:Zoom", ViewerPref(VP_TILE).zoom, 3, "SNES Tile Viewer zoom, 1-9");
	AddBoolC("TileViewer:Grid", ViewerPref(VP_TILE).grid, false, "true to show the tile grid");
	AddIntC("TileViewer:Background", ViewerPref(VP_TILE).bg, 0, "0=backdrop (color 0), 1=transparent, 2=magenta, 3=cyan, 4=white, 5=black");
	AddIntC("TileViewer:RefreshRate", ViewerPref(VP_TILE).rateMs, 0, VIEWER_RATE_COMMENT);
	AddIntC("TilemapViewer:Zoom", ViewerPref(VP_TILEMAP).zoom, 1, "SNES Tilemap Viewer zoom, 1-9");
	AddBoolC("TilemapViewer:Grid", ViewerPref(VP_TILEMAP).grid, false, "true to show the tile grid");
	AddIntC("TilemapViewer:Background", ViewerPref(VP_TILEMAP).bg, 0, "0=backdrop (color 0), 1=transparent, 2=magenta, 3=cyan, 4=white, 5=black");
	AddIntC("TilemapViewer:RefreshRate", ViewerPref(VP_TILEMAP).rateMs, 0, VIEWER_RATE_COMMENT);
	AddBoolC("TilemapViewer:LayerStack", ViewerPref(VP_TILEMAP).stack, false, "true to open with the Layer stack on");
	AddBoolC("TilemapViewer:CopyHighlightedLayers", ViewerPref(VP_TILEMAP).copyHighlighted, false, "true for Copy and Export to take only the Layer stack's highlighted rows");
	AddIntC("SpriteViewer:Zoom", ViewerPref(VP_SPRITE).zoom, 1, "SNES Sprite Viewer screen zoom, 1-9");
	AddIntC("SpriteViewer:Background", ViewerPref(VP_SPRITE).bg, 0, "0=transparent, 1-8=sprite palette 0-7, 9=magenta, 10=cyan, 11=white, 12=black");
	AddIntC("SpriteViewer:RefreshRate", ViewerPref(VP_SPRITE).rateMs, 1000, VIEWER_RATE_COMMENT);
	AddBoolC("SpriteViewer:ScreenOutline", ViewerPref(VP_SPRITE).overlay, true, "true to outline the visible screen");
	AddIntC("GBTileViewer:Zoom", ViewerPref(VP_GB_TILE).zoom, 3, "GB Tile Viewer zoom, 1-9");
	AddBoolC("GBTileViewer:Grid", ViewerPref(VP_GB_TILE).grid, false, "true to show the tile grid");
	AddIntC("GBTileViewer:Background", ViewerPref(VP_GB_TILE).bg, 0, "0=palette, 1=transparent, 2=magenta, 3=cyan, 4=white, 5=black");
	AddIntC("GBTileViewer:RefreshRate", ViewerPref(VP_GB_TILE).rateMs, 0, VIEWER_RATE_COMMENT);
	AddIntC("GBTilemapViewer:Zoom", ViewerPref(VP_GB_TILEMAP).zoom, 1, "GB Tilemap Viewer zoom, 1-9");
	AddBoolC("GBTilemapViewer:Grid", ViewerPref(VP_GB_TILEMAP).grid, false, "true to show the tile grid");
	AddIntC("GBTilemapViewer:Background", ViewerPref(VP_GB_TILEMAP).bg, 0, "0=palette, 1=transparent, 2=magenta, 3=cyan, 4=white, 5=black");
	AddIntC("GBTilemapViewer:RefreshRate", ViewerPref(VP_GB_TILEMAP).rateMs, 0, VIEWER_RATE_COMMENT);
	AddBoolC("GBTilemapViewer:LayerStack", ViewerPref(VP_GB_TILEMAP).stack, false, "true to open with the Layer stack on");
	AddBoolC("GBTilemapViewer:CopyHighlightedLayers", ViewerPref(VP_GB_TILEMAP).copyHighlighted, false, "true for Copy and Export to take only the Layer stack's highlighted rows");
	AddBoolC("GBTilemapViewer:Viewport", ViewerPref(VP_GB_TILEMAP).overlay, true, "true to outline the screen's viewport");
	AddIntC("GBSpriteViewer:Zoom", ViewerPref(VP_GB_SPRITE).zoom, 1, "GB Sprite Viewer zoom, 1-9");
	AddIntC("GBSpriteViewer:Background", ViewerPref(VP_GB_SPRITE).bg, 0, "0=transparent, 1=magenta, 2=cyan, 3=white, 4=black");
	AddIntC("GBSpriteViewer:RefreshRate", ViewerPref(VP_GB_SPRITE).rateMs, 0, VIEWER_RATE_COMMENT);
	AddBoolC("GBSpriteViewer:ShowScreen", ViewerPref(VP_GB_SPRITE).overlay, true, "true to show the screen area");
#undef VIEWER_RATE_COMMENT
#undef CATEGORY
#define	CATEGORY "Sound"
	AddIntC("Sync", Settings.SoundSync, 1, "1 to sync emulation to sound output, 0 to disable.");
	AddUIntC("Rate", Settings.SoundPlaybackRate, 48000, "sound playback quality, in Hz");
	AddUIntC("InputRate", Settings.SoundInputRate, 32040, "for each 'Input rate' samples generated by the SNES, 'Playback rate' samples will produced. If you experience crackling you can try to lower this setting.");
	AddBoolC("Mute", GUI.Mute, false, "true to mute sound output (does not disable the sound CPU)");
	AddBool("DynamicRateControl", Settings.DynamicRateControl, false);
	AddBool("AutomaticInputRate", GUI.AutomaticInputRate, false);
	AddBoolC("SuppressNRxGlitches", Settings.GBSuppressNRxGlitches, false, "Game Boy: hide the volume jump a channel makes when a game rewrites NRx2 while it is still enabled (the DMG/CGB 'zombie' glitch). false (default) = exact hardware behaviour, which clicks on every note in some games");
	AddIntC("InterpolationMethod", Settings.InterpolationMethod, 2, "0 = None, 1 = Linear, 2 = Gaussian (accurate), 3 = Cubic, 4 = Sinc");
	AddIntC("AudioFidelity", Settings.AudioFidelity, 1, "resampler used to convert the SPC's 32040 Hz to 'Rate': 0 = Hermite (legacy), 1 = Windowed-Sinc");
#undef CATEGORY
#define	CATEGORY "SGB"
	AddUIntC("BIOSPreference", Settings.SGB_BIOSPreference, 2, "which Super Game Boy BIOS the non-pinned consoles prefer: 1=SGB1, 2=SGB2 (default). The Super Game Boy and Super Game Boy 2 entries in Emulation -> Game Boy Model pin one outright.");
#undef CATEGORY
#define	CATEGORY "BIOS"
	// ConfigItem keeps `name` as a bare pointer, so the key strings need
	// storage that outlives this call — a temporary std::string would dangle.
	// CIT_ASTRING: the slots are narrow char[] and S9X_BIOS_PATH_MAX is a byte
	// count, so CIT_STRING would widen them and overrun the buffer.
	static char bios_keys[S9X_NUM_BIOS_SLOTS][64];
	for (int i = 0; i < S9X_NUM_BIOS_SLOTS; i++)
	{
		snprintf(bios_keys[i], sizeof bios_keys[i], "BIOS::%s", S9xGetBiosSlotInfo(i)->key);
		configItems.push_back(ConfigItem(
			bios_keys[i], (void *) S9xGetBiosPathBuffer(i), S9X_BIOS_PATH_MAX,
			(void *) "", S9xGetBiosSlotInfo(i)->label, CIT_ASTRING));
	}
	static char mode_keys[S9X_NUM_BIOS_SLOTS][64];
	for (int i = 0; i < S9X_NUM_BIOS_SLOTS; i++)
	{
		if (!S9xBiosSlotHasChipMode(i))
			continue;
		snprintf(mode_keys[i], sizeof mode_keys[i], "BIOS::%sMode", S9xGetBiosSlotInfo(i)->key);
		configItems.push_back(ConfigItem(
			mode_keys[i], (void *) S9xGetChipModeBuffer(i), 4, (void *) (pint) S9X_CHIP_AUTO,
			"chip emulation, picked in File -> BIOS Manager: 1 = Legacy (HLE), 2 = Native (LLE), 3 = Firmware (the file above), 0 = Native (the default)", CIT_UINT));
	}
#undef CATEGORY
#define	CATEGORY "SGB"
	AddBoolC("GBBIOSEnabled", Settings.GB_BIOSEnabled, true, "true to use dmg_boot.bin / cgb_boot.bin for the power-on logo animation when running as GB/GBC. No menu entry: set false here to always skip the boot animation.");
	AddUIntC("GBBootPolicy", Settings.GBBootPolicy, 7, "console for GB content, chosen in Emulation -> Game Boy Model: 0=GB, 1=GBC, 2=SGB, 4=SGB2, 7=automatic (default), 9=Super Game Boy Color. 5 and 6 were the old prefer-GB and prefer-GBC automatics and now load as 7; 3 and 8 were the SGB+GBC hacks and now load as 9.");
	AddBoolC("RTCSeparateFile", Settings.GBRTCSeparate, false, "where an MBC3/HuC3/TAMA5 cartridge's clock is saved (Emulation -> Real Time Clock): false (default) = after the RAM in the .sav (BGB/VBA format), true = in its own .rtc file beside it");
	AddBoolC("RTCOff", Settings.GBRTCOff, false, "false (default) = the cartridge clock follows the PC's clock; true = the RTC is off and RTCTime stands in for the PC's clock (Emulation -> Real Time Clock -> Settings)");
	AddUIntC("RTCTime", Settings.GBRTCTime, 0, "the date and time picked for the RTC-off clock, in Unix seconds (UTC); 0 = not picked yet");
	AddUIntC("RTCHuC3Format", Settings.GBRTCHuC3Format, 0, "how a HuC3 cartridge's clock (Robopon, Pocket Family) is saved (Emulation -> Real Time Clock -> Settings): 0 (default) = 24 bytes (VBA-M compatible), 1 = 17 bytes (BGB, SameBoy compatible), 2 = 136 bytes (mGBA compatible). Any of them loads.");
	AddUIntC("GBCgbRevision", Settings.GBCgbRevision, 0, "Game Boy Color chip revision, from the next power-on: 0 (default) = CPU CGB E, 1 = CPU CGB C (the unit Gambatte's hardware tests were recorded on), 2 = CPU CGB D (Emulation -> Game Boy Revision)");
	AddUIntC("GBDmgRevision", Settings.GBDmgRevision, 0, "Game Boy chip revision, from the next power-on: 0 (default) = automatic, 1 = DMG-CPU-08 (the unit Gambatte's hardware tests were recorded on) (Emulation -> Game Boy Revision)");
	AddUIntC("LinkPort", Settings.GBLinkPort, 8765, "loopback port used by Emulation > Game Boy Link. Only worth changing if something else on this PC already owns 8765.");
	AddBoolC("LinkSplitScreen", GBLinkSplitScreen, false, "Link Current Game runs its 2-4 players split screen in this window instead of spawning instances. BIOS-less GB mode only.");
	AddBoolC("LinkResetOnLink", GBLinkResetOnLink, true, "true to power-cycle the game when a link session starts (Emulation -> Game Boy Link -> Reset on Link). The other players always boot fresh.");
	AddBoolC("LinkResetOnUnlink", GBLinkResetOnUnlink, true, "true to power-cycle the game when a link session ends (Emulation -> Game Boy Link -> Reset on Unlink).");
	AddUIntC("LinkPowerOn", GBLinkPowerOnOrder, 0, "who switches on first in a 2-player link session (Emulation -> Game Boy Link -> Power On): 0 = the seat(s) (default), 1 = player 1 (the master), 2 = both at the same time. Taken at the next power-on.");
	AddUIntC("LinkPowerOnLead", GBLinkPowerOnLeadMs, 1000, "how far ahead the first console switches on, in milliseconds: 100, 200, 500 or 1000 (default). Unused with LinkPowerOn=2.");
	AddBoolC("LinkInfrared", GBLinkInfrared, true, "true to have players 1 and 2 face each other's Game Boy Color infrared port in a link session (Emulation -> Game Boy Link -> Infra-Red).");
	AddBoolC("MobileAdapterGB", GBMobileAdapter, false, "true to plug a Mobile Adapter GB into player 1's link port for Game Boy Color games, with a built-in server (Emulation -> Game Boy Link -> Mobile Adapter GB).");
	AddAStringC("PrinterSendTo", GBPrinterSendTo, sizeof(GBPrinterSendTo), "", "where the Game Boy Printer window sends each finished print: blank = nowhere, png or pdf = a file in the screenshots folder, printer:<name> = that Windows printer");
	AddBoolC("PrinterInstant", GBPrinterInstant, false, "finish every Game Boy Printer print at once instead of at the speed of the real printer");
	AddUIntC("PrinterInk", GBPrinterInk, 0, "color of the Game Boy Printer's prints: 0=shades of gray, 1=black and white, 2=green, 3=sepia, 4=blue, 5=red");
	AddInt("PrinterWindowX", GBPrinterWindow[0], 0);
	AddInt("PrinterWindowY", GBPrinterWindow[1], 0);
	AddInt("PrinterWindowWidth", GBPrinterWindow[2], 0);
	AddInt("PrinterWindowHeight", GBPrinterWindow[3], 0);
	AddUIntC("PrinterMagnification", GBPrinterMagnification, 2, "how large the Game Boy Printer window shows the paper (Emulation -> Game Boy Printer): 1 to 8.");
	AddBoolC("LinkGbKiss", GBLinkGbKiss, true, "true to have players 1 and 2 face each other's HuC1/HuC3 cartridge infrared in a link session (Emulation -> Game Boy Link -> GB KISS).");
#undef CATEGORY
#define	CATEGORY "Sound\\Win"
	AddUIntC("SoundDriver", GUI.SoundDriver, 4, "4=XAudio2 (recommended), 8=WaveOut");
	AddUIntC("BufferSize", GUI.SoundBufferSize, 64, "sound buffer size in ms - determines the internal and output sound buffer sizes. actual mixing is done every SoundBufferSize/4 samples");
	AddBoolC("MuteFrameAdvance", GUI.FAMute, false, "true to prevent Snes9x from outputting sound when the Frame Advance command or fast-forward is in use");
	AddUIntC("VolumeRegular", GUI.VolumeRegular, 100, "volume during regular play (percentage between 0 and 100)");
	AddUIntC("VolumeTurbo", GUI.VolumeTurbo, 100, "volume during turbo mode (percentage between 0 and 100)");
	AddUIntC("VolumeSGBMixSPC", S9xSGBMixVolumeSPC, 50, "SGB BIOS mix: SPC channel volume (percentage between 0 and 100, only active when a .gb/.gbc ROM is loaded in SGB BIOS mode)");
	AddUIntC("VolumeSGBMixGB", S9xSGBMixVolumeGB, 50, "SGB BIOS mix: GB channel volume (percentage between 0 and 100, only active when a .gb/.gbc ROM is loaded in SGB BIOS mode)");
	AddUIntC("VolumeCartSpeaker", S9xCartSpeakerVolume, 50, "a Game Boy cart's own speaker (HuC3/TAMA5: Pocket Family, Robopon, Tamagotchi), percentage between 0 and 100, apart from the GB volume (Sound Settings, SGB Mix > Speaker)");
	AddUIntC("GainRegular", GUI.GainRegular, 0, "master pre-amp applied after the volume percentages (whole dB between 0 and 12, 0 = unity)");
	AddUIntC("GainSGBMixSPC", S9xSGBMixGainSPC, 0, "SGB BIOS mix: SPC channel pre-amp (whole dB between 0 and 12, 0 = unity)");
	AddUIntC("GainSGBMixGB", S9xSGBMixGainGB, 0, "SGB BIOS mix: GB channel pre-amp (whole dB between 0 and 12, 0 = unity)");
	AddBoolC("PauseEmulation", GUI.SoundDlgPauseEmulation, false, "true to freeze emulation while the Sound Settings dialog is open, false to keep it running so changes can be heard live");
    AddStringC("OutputDevice", GUI.AudioDevice, MAX_AUDIO_NAME_LENGTH, "Default", "Name of the output audio device (substring matching, XAudio2 only atm), set to 'Default' for default audio device");
#undef CATEGORY
#define	CATEGORY "Controls"
	AddBoolC("AllowLeftRight", Settings.UpAndDown, false, "true to allow left+right and up+down");
	AddBoolC("AllowMultipleBindings", GUI.AllowMultipleBindings, true, "true to process all bindings per button, false to use only the first");
	AddBoolC("MultiBindingMode", GUI.MultiBindingMode, true, "true to use multi-binding mode in input config, false for single-binding mode");
	AddBoolC("AllowMultipleHotkeyBindings", GUI.AllowMultipleHotkeyBindings, false, "true to process all hotkey bindings, false to use only the first");
	AddBoolC("HotkeyMultiBindingMode", GUI.HotkeyMultiBindingMode, false, "true to use multi-binding mode in hotkey config, false for single-binding mode");
	AddBoolC("UseDirectInput", GUI.UseDirectInput, true, "true to let SDL use DirectInput for controllers; set false if plugging/unplugging USB devices causes stutter (restart required)");
	AddBoolC("JapaneseController", GUI.JapaneseController, false, "true to show the Euro/Japanese controller image in the Input Configuration dialog, false for the USA controller");
	AddBoolC("EuropeanController", GUI.EuropeanController, false, "with JapaneseController, true to show the European controller image rather than the Super Famicom one");
#undef CATEGORY
#define	CATEGORY "ROM"
	AddBoolC("Cheat", Settings.ApplyCheats, true, "true to allow enabled cheats to be applied");
	AddInvBoolC("Patch", Settings.NoPatch, true, "true to allow IPS/UPS patches to be applied (\"soft patching\")");
	AddBoolC("IgnorePatchChecksum", Settings.IgnorePatchChecksum, false, "true to allow BPS patches to be applied even if the checksum fails");
	AddBoolC("BS", Settings.BS, false, "Broadcast Satellaview emulation");
#undef CATEGORY
#ifdef NETPLAY_SUPPORT
#define	CATEGORY "Netplay"
	AddUInt("Port", Settings.Port, NP_DEFAULT_PORT);
	AddAStringC("Server", Settings.ServerName, 128, Settings.ServerName, "");
	AddBool2("SyncByReset", NPServer.SyncByReset, true);
	AddBool2("SendROMImageOnConnect", NPServer.SendROMImageOnConnect, false);
	AddUInt("MaxFrameSkip", NetPlay.MaxFrameSkip, 10);
	AddUInt("MaxBehindFrameCount", NetPlay.MaxBehindFrameCount, 10);
	AddBoolC("UseJoypad1", GUI.NetplayUseJoypad1, true, "if false, player 2 has to use their joypad #2 controls, etc.");
	#define ADD(n,d) AddString("RecentHost" #n, GUI.RecentHostNames[n-1], MAX_PATH, d)
		ADD(1,"localhost");  ADD(2,"");  ADD(3,"");  ADD(4,"");  ADD(5,"");  ADD(6,"");  ADD(7,"");  ADD(8,"");
		ADD(9,"");  ADD(10,"");  ADD(11,"");  ADD(12,"");  ADD(13,"");  ADD(14,"");  ADD(15,"");  ADD(16,"");
		assert(MAX_RECENT_HOSTS_LIST_SIZE == 16);
	#undef ADD
#undef CATEGORY
#endif
#define	CATEGORY "Controls\\Win"
#define ADD(n,x) AddVKey("Joypad" #n ":" #x, Joypad[JoypadBindIndex(n)].x, Joypad[JoypadBindIndex(n)].x)
#define ADDN(n,x,n2) AddVKey("Joypad" #n ":" #n2, Joypad[JoypadBindIndex(n)].x, Joypad[JoypadBindIndex(n)].x)
#define ADDB(n,x) AddBool("Joypad" #n ":" #x, Joypad[JoypadBindIndex(n)].x, Joypad[JoypadBindIndex(n)].x)
#define ADD2(n) ADDB(n,Enabled); ADD(n,Up); ADD(n,Down); ADD(n,Left); ADD(n,Right); ADD(n,A); ADD(n,B); ADD(n,Y); ADD(n,X); ADD(n,L); ADD(n,R); ADD(n,Start); ADD(n,Select); ADDN(n,Left_Up,Left+Up); ADDN(n,Right_Up,Right+Up); ADDN(n,Right_Down,Right+Down); ADDN(n,Left_Down,Left+Down)
#define ADDT(n,x) AddVKey("Joypad" #n "Turbo:" #x, Joypad[n-1+8].x, Joypad[n-1+8].x)
#define ADDTN(n,x,n2) AddVKey("Joypad" #n "Turbo:" #n2, Joypad[n-1+8].x, Joypad[n-1+8].x)
#define ADDT2(n) ADDTN(n,Down,AutoFire); ADDTN(n,Left,AutoHold); ADDTN(n,Up,TempTurbo); ADDTN(n,Right,ClearAll)
#define ADDT3(n) ADDT(n,A); ADDT(n,B); ADDT(n,Y); ADDT(n,X); ADDT(n,L); ADDT(n,R); ADDT(n,Start); ADDT(n,Select)
#define ADD2T2(n) ADD2(n); ADDT2(n)
	// The input dialog lists pads 1-5, and 6-18 only for a Game Boy cart that seats that many.
	ADD2T2(1); ADD2T2(2); ADD2T2(3); ADD2T2(4); ADD2T2(5); ADD2T2(6); ADD2T2(7); ADD2T2(8);
	ADDT3(1); ADDT3(2); ADDT3(3); ADDT3(4); ADDT3(5); ADDT3(6); ADDT3(7); ADDT3(8);
	// Pads 9-18: Game Boy link players only, so no turbo rows.
	ADD2(9); ADD2(10); ADD2(11); ADD2(12); ADD2(13); ADD2(14); ADD2(15); ADD2(16); ADD2(17); ADD2(18);
	static_assert(NUM_JOYPAD_PADS == 18, "one config row per pad");
#undef ADD
#undef ADD2
#undef ADDN
#undef ADDB
#undef ADDT
#undef ADDT2
#undef ADDT3
#undef ADDTN
#undef ADD2T2
	// Extra bindings (multi-bind support: up to 3 additional bindings per button)
#define ADDX(n,x,s) AddVKey("Joypad" #n ":" #x ":Extra" #s, JoypadExtra[JoypadBindIndex(n)].x[s-1], JoypadExtra[JoypadBindIndex(n)].x[s-1])
#define ADDXN(n,x,n2,s) AddVKey("Joypad" #n ":" #n2 ":Extra" #s, JoypadExtra[JoypadBindIndex(n)].x[s-1], JoypadExtra[JoypadBindIndex(n)].x[s-1])
#define ADDX3(n,x) ADDX(n,x,1); ADDX(n,x,2); ADDX(n,x,3)
#define ADDXN3(n,x,n2) ADDXN(n,x,n2,1); ADDXN(n,x,n2,2); ADDXN(n,x,n2,3)
#define ADDXALL(n) ADDX3(n,Up); ADDX3(n,Down); ADDX3(n,Left); ADDX3(n,Right); ADDX3(n,A); ADDX3(n,B); ADDX3(n,Y); ADDX3(n,X); ADDX3(n,L); ADDX3(n,R); ADDX3(n,Start); ADDX3(n,Select); ADDXN3(n,Left_Up,Left+Up); ADDXN3(n,Right_Up,Right+Up); ADDXN3(n,Right_Down,Right+Down); ADDXN3(n,Left_Down,Left+Down)
	ADDXALL(1); ADDXALL(2); ADDXALL(3); ADDXALL(4); ADDXALL(5); ADDXALL(6); ADDXALL(7); ADDXALL(8);
	ADDXALL(9); ADDXALL(10); ADDXALL(11); ADDXALL(12); ADDXALL(13); ADDXALL(14); ADDXALL(15); ADDXALL(16); ADDXALL(17); ADDXALL(18);
	// Extra bindings for turbo panel trigger keys
#define ADDXT(n,x,n2,s) AddVKey("Joypad" #n "Turbo:" #n2 ":Extra" #s, JoypadExtra[n-1+8].x[s-1], JoypadExtra[n-1+8].x[s-1])
#define ADDXT3(n,x,n2) ADDXT(n,x,n2,1); ADDXT(n,x,n2,2); ADDXT(n,x,n2,3)
#define ADDXTALL(n) ADDXT3(n,Down,AutoFire); ADDXT3(n,Left,AutoHold); ADDXT3(n,Up,TempTurbo); ADDXT3(n,Right,ClearAll)
	ADDXTALL(1); ADDXTALL(2); ADDXTALL(3); ADDXTALL(4); ADDXTALL(5); ADDXTALL(6); ADDXTALL(7); ADDXTALL(8);
	// Extra bindings for turbo button keys
#define ADDXTB(n,x,s) AddVKey("Joypad" #n "Turbo:" #x ":Extra" #s, JoypadExtra[n-1+8].x[s-1], JoypadExtra[n-1+8].x[s-1])
#define ADDXTB3(n,x) ADDXTB(n,x,1); ADDXTB(n,x,2); ADDXTB(n,x,3)
#define ADDXTBALL(n) ADDXTB3(n,A); ADDXTB3(n,B); ADDXTB3(n,Y); ADDXTB3(n,X); ADDXTB3(n,L); ADDXTB3(n,R); ADDXTB3(n,Start); ADDXTB3(n,Select)
	ADDXTBALL(1); ADDXTBALL(2); ADDXTBALL(3); ADDXTBALL(4); ADDXTBALL(5); ADDXTBALL(6); ADDXTBALL(7); ADDXTBALL(8);
#undef ADDX
#undef ADDXN
#undef ADDX3
#undef ADDXN3
#undef ADDXALL
#undef ADDXT
#undef ADDXT3
#undef ADDXTALL
#undef ADDXTB
#undef ADDXTB3
#undef ADDXTBALL
	// SDL device GUIDs for stable controller identification across sessions
#define ADDGUID(n) AddAStringC("Joypad" #n ":DeviceGUID", GUI.JoypadGUID[n-1], 64, "", "SDL device GUID for controller identity persistence")
	ADDGUID(1); ADDGUID(2); ADDGUID(3); ADDGUID(4); ADDGUID(5); ADDGUID(6); ADDGUID(7); ADDGUID(8);
#undef ADDGUID
#define ADDSERIAL(n) AddAStringC("Joypad" #n ":DeviceSerial", GUI.JoypadSerial[n-1], 64, "", "controller serial number, tells identical controllers apart (empty if it reports none)")
	ADDSERIAL(1); ADDSERIAL(2); ADDSERIAL(3); ADDSERIAL(4); ADDSERIAL(5); ADDSERIAL(6); ADDSERIAL(7); ADDSERIAL(8);
#undef ADDSERIAL
	// Sunsoft Pachinko (Joypad[PACHINKO_PAD]: Up = Stronger, Left = Weaker, Down = Stop)
#define ADDP(x,n) AddVKey("Pachinko:" #n, Joypad[PACHINKO_PAD].x, Joypad[PACHINKO_PAD].x); \
	AddVKey("Pachinko:" #n ":Extra1", JoypadExtra[PACHINKO_PAD].x[0], JoypadExtra[PACHINKO_PAD].x[0]); \
	AddVKey("Pachinko:" #n ":Extra2", JoypadExtra[PACHINKO_PAD].x[1], JoypadExtra[PACHINKO_PAD].x[1]); \
	AddVKey("Pachinko:" #n ":Extra3", JoypadExtra[PACHINKO_PAD].x[2], JoypadExtra[PACHINKO_PAD].x[2])
	ADDP(Up,Stronger); ADDP(Left,Weaker); ADDP(Down,Stop);
#undef ADDP
	AddIntC("TvRemote:Maker", GBTvRemoteVendor, -1, "the TV remote aimed at a Game Boy Color (Input -> TV Remote): -2 auto (the best maker for the loaded game), -1 none, 0 Sony, 1 Panasonic, 2 Toshiba, 3 Hitachi, 4 Sharp, 5 JVC, 6 Mitsubishi, 7 Sanyo, 8 Pioneer, 9 LG, 10 Samsung, 11 Philips.");
	AddIntC("IrPet:Device", GBIrPet, -2, "the infrared virtual pet aimed at a Game Boy Color (Input -> Virtual Pet): -2 auto (the pet the loaded game takes), -1 none, 0 Pokemon Pikachu 2, 1 Pocket Sakura.");
	AddIntC("IrPet:Watts", GBIrPetWatts, 999, "watts the Pokemon Pikachu 2 sends to Pokemon Gold/Silver/Crystal's Mystery Gift, 1-999; the amount picks the item.");
	AddIntC("IrPet:Points", GBIrPetPoints, 25, "points the Pocket Sakura sends to Sakura Taisen GB, 0-999.");
	AddIntC("IrPet:Steps", GBIrPetSteps, 0, "the Pocket Sakura's total steps, 0-999999; Sakura Taisen GB unlocks more at 200000, 400000, 600000 and 800000.");
	AddBool2C("Input:Background", GUI.BackgroundInput, false, "on to detect game keypresses and hotkeys while window is inactive, if PauseWhenInactive = FALSE.");
	AddBool2C("Input:EnableRumble", GUI.EnableRumble, true, "on to pass rumble-cart motor effects (LRG SNES releases, Game Boy rumble carts) to the port-1 gamepad.");
	AddBool2C("Input:SwapRumbleMotors", GUI.SwapRumbleMotors, false, "on to swap the left and right rumble motors, for gamepads wired the other way round.");
	AddBool2C("Input:BackgroundKeyHotkeys", GUI.BackgroundKeyHotkeys, true, "on to also detect keyboard hotkeys when backgroundinput is active");
#undef CATEGORY
#define	CATEGORY "Controls\\Win\\Hotkeys"
	AddBool2C("Handler:Joystick", GUI.JoystickHotkeys, true, "on to detect game controller buttons assigned to hotkeys. May impact performance.");
	AddBool2C("MasterHotkey:Enabled", GUI.MasterHotkeyEnabled, false, "on to require master key held for hotkeys to activate");
	AddVKey("Key:MasterHotkey", CustomKeys.MasterHotkey.key, CustomKeys.MasterHotkey.key);
	AddVKMod("Mods:MasterHotkey", CustomKeys.MasterHotkey.modifiers, CustomKeys.MasterHotkey.modifiers);
#define ADD(x) AddVKey("Key:" #x , CustomKeys.x.key, CustomKeys.x.key); AddVKMod("Mods:" #x, CustomKeys.x.modifiers, CustomKeys.x.modifiers)
#define ADDN(x,n2) AddVKey("Key:" #n2, CustomKeys.x.key, CustomKeys.x.key); AddVKMod("Mods:" #n2, CustomKeys.x.modifiers, CustomKeys.x.modifiers)
	ADD(SpeedUp); ADD(SpeedDown); ADD(ResetSpeed); ADD(Pause); ADD(FrameAdvance);
	ADD(SkipUp); ADD(SkipDown); ADD(ScopeTurbo); ADD(ScopePause);
	ADD(FrameCount); ADD(ReadOnly); ADD(FastForward); ADD(FastForwardToggle); ADD(ShowPressed);
	ADDN(Save[0],SaveSlot0); ADDN(Save[1],SaveSlot1); ADDN(Save[2],SaveSlot2); ADDN(Save[3],SaveSlot3); ADDN(Save[4],SaveSlot4); ADDN(Save[5],SaveSlot5); ADDN(Save[6],SaveSlot6); ADDN(Save[7],SaveSlot7); ADDN(Save[8],SaveSlot8); ADDN(Save[9],SaveSlot9);
	ADDN(Load[0],LoadSlot0); ADDN(Load[1],LoadSlot1); ADDN(Load[2],LoadSlot2); ADDN(Load[3],LoadSlot3); ADDN(Load[4],LoadSlot4); ADDN(Load[5],LoadSlot5); ADDN(Load[6],LoadSlot6); ADDN(Load[7],LoadSlot7); ADDN(Load[8],LoadSlot8); ADDN(Load[9],LoadSlot9);
	ADDN(SelectSave[0],SelectSlot0); ADDN(SelectSave[1],SelectSlot1); ADDN(SelectSave[2],SelectSlot2); ADDN(SelectSave[3],SelectSlot3); ADDN(SelectSave[4],SelectSlot4); ADDN(SelectSave[5],SelectSlot5); ADDN(SelectSave[6],SelectSlot6); ADDN(SelectSave[7],SelectSlot7); ADDN(SelectSave[8],SelectSlot8); ADDN(SelectSave[9],SelectSlot9);
    ADD(SaveScreenShot); ADD(SlotPlus); ADD(SlotMinus); ADD(SlotSave); ADD(SlotLoad); ADD(BankPlus); ADD(BankMinus); ADD(DialogSave); ADD(DialogLoad);
	AddVKey("Key:CopyScreenShot", CustomKeys.CopyScreenShot.key, VK_F12); AddVKMod("Mods:CopyScreenShot", CustomKeys.CopyScreenShot.modifiers, CUSTKEY_CTRL_MASK);
	ADD(BGL1); ADD(BGL2); ADD(BGL3); ADD(BGL4); ADD(BGL5);
	ADD(ClippingWindows); /*ADD(BGLHack);*/ ADD(Transparency); /*ADD(HDMA)*/; /*ADD(GLCube);*/
	/*ADD(InterpMode7);*/ ADD(JoypadSwap); ADD(SwitchControllers); ADD(ResetGame); ADD(SoftReset); ADD(ToggleCheats);
	ADD(TurboA); ADD(TurboB); ADD(TurboY); ADD(TurboX); ADD(TurboL); ADD(TurboR); ADD(TurboStart); ADD(TurboSelect); ADD(TurboUp); ADD(TurboDown); ADD(TurboLeft); ADD(TurboRight);
	ADD(QuitS9X);ADD(Rewind);
	ADD(SaveFileSelect); ADD(LoadFileSelect);
	ADD(Mute);
	ADD(ToggleBackdrop);
    ADD(AspectRatio);
    ADD(CheatEditorDialog);
    ADD(CheatSearchDialog);
    ADD(InsertCoin);
    ADD(BiosManager);
	ADDN(SFCBoxKeyswitch[0],SFCBoxKeyswitch1); ADDN(SFCBoxKeyswitch[1],SFCBoxKeyswitchOFF); ADDN(SFCBoxKeyswitch[2],SFCBoxKeyswitchON);
	ADDN(SFCBoxKeyswitch[3],SFCBoxKeyswitch2); ADDN(SFCBoxKeyswitch[4],SFCBoxKeyswitch3);
	ADD(NSSCoin2); ADD(NSSService); ADD(NSSInstructions);
	ADD(NSSPageUp); ADD(NSSPageDown); ADD(NSSRestart);
	ADD(SuperDiscInsert); ADD(SuperDiscEject);
	ADDN(NSSGame[0],NSSGame1); ADDN(NSSGame[1],NSSGame2); ADDN(NSSGame[2],NSSGame3);
	ADDN(NSSMountEject[0],NSSMountEject1); ADDN(NSSMountEject[1],NSSMountEject2); ADDN(NSSMountEject[2],NSSMountEject3);
	ADD(SFCBoxReset); ADD(SFCBoxTVGame);
	ADDN(SFCBoxMountEject[0],SFCBoxMountEject1); ADDN(SFCBoxMountEject[1],SFCBoxMountEject2);
	ADD(SFCBoxPowerOff);
	ADDN(GBModel[0],GBModelGB);      ADDN(GBModel[1],GBModelGBC);
	ADDN(GBModel[2],GBModelSGB);     ADDN(GBModel[3],GBModelSGB2);
	ADDN(GBModel[4],GBModelSGBC);
	ADD(Link2P); ADD(Link3P); ADD(Link4P);
	ADD(LinkOtherGame); ADD(LinkSplitToggle); ADD(LinkEnd);
	ADD(BarcodeConnect); ADD(BarcodeScan); ADD(BarcodeRescan);
	ADDN(GBTilt[0],GBTiltLeft);      ADDN(GBTilt[1],GBTiltRight);
	ADDN(GBTilt[2],GBTiltUp);        ADDN(GBTilt[3],GBTiltDown);
	ADD(GBTiltFlip);
	ADDN(GBTiltSens[0],GBTiltSensUp); ADDN(GBTiltSens[1],GBTiltSensDown);
	ADD(GBTiltMode);
	ADD(View3D); ADD(View3DOSD); ADD(View3DReset);
	ADDN(TvRemote[0],TvRemotePower); ADDN(TvRemote[1],TvRemoteMute); ADDN(TvRemote[2],TvRemoteKey1); ADDN(TvRemote[3],TvRemoteKey2); ADDN(TvRemote[4],TvRemoteKey3); ADDN(TvRemote[5],TvRemoteKey4);
	ADDN(TvRemote[6],TvRemoteKey5); ADDN(TvRemote[7],TvRemoteKey6); ADDN(TvRemote[8],TvRemoteKey7); ADDN(TvRemote[9],TvRemoteKey8); ADDN(TvRemote[10],TvRemoteKey9); ADDN(TvRemote[11],TvRemoteKey10);
	ADDN(TvRemote[12],TvRemoteKey11); ADDN(TvRemote[13],TvRemoteKey12); ADDN(TvRemote[14],TvRemoteChannelUp); ADDN(TvRemote[15],TvRemoteChannelDown); ADDN(TvRemote[16],TvRemoteVolumeUp); ADDN(TvRemote[17],TvRemoteVolumeDown);
	ADD(IrPetSend);
	ADDN(IrPet[0],IrPetNone); ADDN(IrPet[1],IrPetAuto); ADDN(IrPet[2],IrPetPikachu2); ADDN(IrPet[3],IrPetPocketSakura);
	ADDN(IrPetWatts[0],IrPetWattsUp); ADDN(IrPetWatts[1],IrPetWattsDown); ADDN(IrPetPoints[0],IrPetPointsUp); ADDN(IrPetPoints[1],IrPetPointsDown);
	ADDN(IrPetSteps[0],IrPetStepsUp); ADDN(IrPetSteps[1],IrPetStepsDown);
	ADD(GBPrinter);
#undef ADD
#undef ADDN

	// Extra hotkey bindings (multi-bind support)
#define ADDX(x,s) AddVKey("Key:" #x ":Extra" #s, CustomKeysExtra.x.extra[s-1].key, CustomKeysExtra.x.extra[s-1].key); AddVKMod("Mods:" #x ":Extra" #s, CustomKeysExtra.x.extra[s-1].modifiers, CustomKeysExtra.x.extra[s-1].modifiers)
#define ADDXN(x,n2,s) AddVKey("Key:" #n2 ":Extra" #s, CustomKeysExtra.x.extra[s-1].key, CustomKeysExtra.x.extra[s-1].key); AddVKMod("Mods:" #n2 ":Extra" #s, CustomKeysExtra.x.extra[s-1].modifiers, CustomKeysExtra.x.extra[s-1].modifiers)
#define ADDXALL(x) ADDX(x,1); ADDX(x,2); ADDX(x,3)
#define ADDXALLN(x,n2) ADDXN(x,n2,1); ADDXN(x,n2,2); ADDXN(x,n2,3)
	ADDXALL(SpeedUp); ADDXALL(SpeedDown); ADDXALL(ResetSpeed); ADDXALL(Pause); ADDXALL(FrameAdvance);
	ADDXALL(SkipUp); ADDXALL(SkipDown); ADDXALL(ScopeTurbo); ADDXALL(ScopePause);
	ADDXALL(FrameCount); ADDXALL(ReadOnly); ADDXALL(FastForward); ADDXALL(FastForwardToggle); ADDXALL(ShowPressed);
	ADDXALLN(Save[0],SaveSlot0); ADDXALLN(Save[1],SaveSlot1); ADDXALLN(Save[2],SaveSlot2); ADDXALLN(Save[3],SaveSlot3); ADDXALLN(Save[4],SaveSlot4);
	ADDXALLN(Save[5],SaveSlot5); ADDXALLN(Save[6],SaveSlot6); ADDXALLN(Save[7],SaveSlot7); ADDXALLN(Save[8],SaveSlot8); ADDXALLN(Save[9],SaveSlot9);
	ADDXALLN(Load[0],LoadSlot0); ADDXALLN(Load[1],LoadSlot1); ADDXALLN(Load[2],LoadSlot2); ADDXALLN(Load[3],LoadSlot3); ADDXALLN(Load[4],LoadSlot4);
	ADDXALLN(Load[5],LoadSlot5); ADDXALLN(Load[6],LoadSlot6); ADDXALLN(Load[7],LoadSlot7); ADDXALLN(Load[8],LoadSlot8); ADDXALLN(Load[9],LoadSlot9);
	ADDXALLN(SelectSave[0],SelectSlot0); ADDXALLN(SelectSave[1],SelectSlot1); ADDXALLN(SelectSave[2],SelectSlot2); ADDXALLN(SelectSave[3],SelectSlot3); ADDXALLN(SelectSave[4],SelectSlot4);
	ADDXALLN(SelectSave[5],SelectSlot5); ADDXALLN(SelectSave[6],SelectSlot6); ADDXALLN(SelectSave[7],SelectSlot7); ADDXALLN(SelectSave[8],SelectSlot8); ADDXALLN(SelectSave[9],SelectSlot9);
	ADDXALL(SaveScreenShot); ADDXALL(CopyScreenShot); ADDXALL(SlotPlus); ADDXALL(SlotMinus); ADDXALL(SlotSave); ADDXALL(SlotLoad); ADDXALL(BankPlus); ADDXALL(BankMinus); ADDXALL(DialogSave); ADDXALL(DialogLoad);
	ADDXALL(BGL1); ADDXALL(BGL2); ADDXALL(BGL3); ADDXALL(BGL4); ADDXALL(BGL5);
	ADDXALL(ClippingWindows); ADDXALL(Transparency);
	ADDXALL(JoypadSwap); ADDXALL(SwitchControllers); ADDXALL(ResetGame); ADDXALL(SoftReset); ADDXALL(ToggleCheats);
	ADDXALL(TurboA); ADDXALL(TurboB); ADDXALL(TurboY); ADDXALL(TurboX); ADDXALL(TurboL); ADDXALL(TurboR); ADDXALL(TurboStart); ADDXALL(TurboSelect); ADDXALL(TurboUp); ADDXALL(TurboDown); ADDXALL(TurboLeft); ADDXALL(TurboRight);
	ADDXALL(QuitS9X); ADDXALL(Rewind);
	ADDXALL(SaveFileSelect); ADDXALL(LoadFileSelect);
	ADDXALL(Mute);
	ADDXALL(ToggleBackdrop);
	ADDXALL(AspectRatio);
	ADDXALL(CheatEditorDialog);
	ADDXALL(CheatSearchDialog);
	ADDXALL(InsertCoin);
	ADDXALL(BiosManager);
	ADDXALLN(SFCBoxKeyswitch[0],SFCBoxKeyswitch1); ADDXALLN(SFCBoxKeyswitch[1],SFCBoxKeyswitchOFF); ADDXALLN(SFCBoxKeyswitch[2],SFCBoxKeyswitchON);
	ADDXALLN(SFCBoxKeyswitch[3],SFCBoxKeyswitch2); ADDXALLN(SFCBoxKeyswitch[4],SFCBoxKeyswitch3);
	ADDXALL(NSSCoin2); ADDXALL(NSSService); ADDXALL(NSSInstructions);
	ADDXALL(NSSPageUp); ADDXALL(NSSPageDown); ADDXALL(NSSRestart);
	ADDXALL(SuperDiscInsert); ADDXALL(SuperDiscEject);
	ADDXALLN(NSSGame[0],NSSGame1); ADDXALLN(NSSGame[1],NSSGame2); ADDXALLN(NSSGame[2],NSSGame3);
	ADDXALLN(NSSMountEject[0],NSSMountEject1); ADDXALLN(NSSMountEject[1],NSSMountEject2); ADDXALLN(NSSMountEject[2],NSSMountEject3);
	ADDXALL(SFCBoxReset); ADDXALL(SFCBoxTVGame);
	ADDXALLN(SFCBoxMountEject[0],SFCBoxMountEject1); ADDXALLN(SFCBoxMountEject[1],SFCBoxMountEject2);
	ADDXALL(SFCBoxPowerOff);
	ADDXALLN(GBModel[0],GBModelGB);      ADDXALLN(GBModel[1],GBModelGBC);
	ADDXALLN(GBModel[2],GBModelSGB);     ADDXALLN(GBModel[3],GBModelSGB2);
	ADDXALLN(GBModel[4],GBModelSGBC);
	ADDXALL(Link2P); ADDXALL(Link3P); ADDXALL(Link4P);
	ADDXALL(LinkOtherGame); ADDXALL(LinkSplitToggle); ADDXALL(LinkEnd);
	ADDXALL(BarcodeConnect); ADDXALL(BarcodeScan); ADDXALL(BarcodeRescan);
	ADDXALLN(GBTilt[0],GBTiltLeft);      ADDXALLN(GBTilt[1],GBTiltRight);
	ADDXALLN(GBTilt[2],GBTiltUp);        ADDXALLN(GBTilt[3],GBTiltDown);
	ADDXALL(GBTiltFlip);
	ADDXALLN(GBTiltSens[0],GBTiltSensUp); ADDXALLN(GBTiltSens[1],GBTiltSensDown);
	ADDXALL(GBTiltMode);
	ADDXALL(View3D); ADDXALL(View3DOSD); ADDXALL(View3DReset);
	ADDXALLN(TvRemote[0],TvRemotePower); ADDXALLN(TvRemote[1],TvRemoteMute); ADDXALLN(TvRemote[2],TvRemoteKey1); ADDXALLN(TvRemote[3],TvRemoteKey2); ADDXALLN(TvRemote[4],TvRemoteKey3); ADDXALLN(TvRemote[5],TvRemoteKey4);
	ADDXALLN(TvRemote[6],TvRemoteKey5); ADDXALLN(TvRemote[7],TvRemoteKey6); ADDXALLN(TvRemote[8],TvRemoteKey7); ADDXALLN(TvRemote[9],TvRemoteKey8); ADDXALLN(TvRemote[10],TvRemoteKey9); ADDXALLN(TvRemote[11],TvRemoteKey10);
	ADDXALLN(TvRemote[12],TvRemoteKey11); ADDXALLN(TvRemote[13],TvRemoteKey12); ADDXALLN(TvRemote[14],TvRemoteChannelUp); ADDXALLN(TvRemote[15],TvRemoteChannelDown); ADDXALLN(TvRemote[16],TvRemoteVolumeUp); ADDXALLN(TvRemote[17],TvRemoteVolumeDown);
	ADDXALL(IrPetSend);
	ADDXALLN(IrPet[0],IrPetNone); ADDXALLN(IrPet[1],IrPetAuto); ADDXALLN(IrPet[2],IrPetPikachu2); ADDXALLN(IrPet[3],IrPetPocketSakura);
	ADDXALLN(IrPetWatts[0],IrPetWattsUp); ADDXALLN(IrPetWatts[1],IrPetWattsDown); ADDXALLN(IrPetPoints[0],IrPetPointsUp); ADDXALLN(IrPetPoints[1],IrPetPointsDown);
	ADDXALLN(IrPetSteps[0],IrPetStepsUp); ADDXALLN(IrPetSteps[1],IrPetStepsDown);
	ADDXALL(GBPrinter);
#undef ADDX
#undef ADDXN
#undef ADDXALL
#undef ADDXALLN
	// The Tools menu's keys (the cheat tools' are above).
	{
		static std::deque<std::string> names;   // the config keeps the pointers
		auto name = [](const std::string &key) { names.push_back(CATEGORY "::" + key); return names.back().c_str(); };
		for (int slot = 0; slot < TOOL_HOTKEY_COUNT; slot++)
		{
			ToolHotkey tool;
			if (!ToolWindows_Hotkey(slot, &tool) || !tool.configName)
				continue;
			const std::string n = tool.configName;
			configItems.push_back(ConfigItem(name("Key:" + n), &tool.key->key, sizeof(tool.key->key), (void*)(pint)tool.key->key, "", CIT_VKEY));
			configItems.push_back(ConfigItem(name("Mods:" + n), &tool.key->modifiers, sizeof(tool.key->modifiers), (void*)(pint)tool.key->modifiers, "", CIT_VKEYMOD));
			for (int x = 0; x < MAX_EXTRA_BINDS; x++)
			{
				SCustomKey &e = tool.extra->extra[x];
				const std::string suffix = ":Extra" + std::to_string(x + 1);
				configItems.push_back(ConfigItem(name("Key:" + n + suffix), &e.key, sizeof(e.key), (void*)(pint)e.key, "", CIT_VKEY));
				configItems.push_back(ConfigItem(name("Mods:" + n + suffix), &e.modifiers, sizeof(e.modifiers), (void*)(pint)e.modifiers, "", CIT_VKEYMOD));
			}
		}
	}
#undef CATEGORY
#define	CATEGORY "Hack"
    AddUIntC("CPUOverclockMode", Settings.OverclockMode, 0, "CPU Overclock: 0=none, 1=min, 2=medium, 3=max");
    AddUIntC("MaxSpriteTilesPerLine", Settings.MaxSpriteTilesPerLine, 34, "Max sprite tiles rendered per line. Default = 34, Unlimited ~= 128");
	AddUIntC("SuperFXClockMultiplier", Settings.SuperFXClockMultiplier, 100, "SuperFX speed, in percent (default 100)");
    AddBoolC("SeparateEchoBuffer", Settings.SeparateEchoBuffer, false, "Separate echo buffer from APU ram. For old hacks only.");
    AddBoolC("GBNoSpriteLimit", Settings.GBNoSpriteLimit, false, "Game Boy: draw every object on a scanline instead of the hardware limit of 10, so sprite-heavy lines stop dropping their highest-index objects (Balloon Fight GB's title clouds). Not hardware-accurate; mode-3 timing is unchanged so raster effects still render correctly");
    AddBoolC("SFCBoxOSDBackdrop", Settings.SFCBoxOSDBackdrop, true, "Draw SFC-Box supervisor screens over the MB90082's solid background raster (blue boot screen, like NO$SNS) instead of superimposing on the SNES video");
    AddBoolC("SFCBoxOSDEnglish", Settings.SFCBoxOSDEnglish, false, "SFC-Box supervisor screen language: FALSE=Japanese (authentic), TRUE=English (render-time translation; the KROM firmware and savestates stay untouched)");
    AddBoolC("NSSJoypadWatchdog", Settings.NSSJoypadWatchdog, false, "Nintendo Super System: let the supervisor throw a game off the machine when it stops reading the joypads, as a real cabinet does with a crashed one. No menu entry on purpose - it is here for fidelity, not for playing, because our model of it has a confirmed false positive: Lethal Weapon goes quiet for 257 and then 451 frames uploading its sound driver, two frames past the BIOS's limit, and a reference core agrees the game really does that");
    AddUIntC("SFCBoxKeyswitch", Settings.SFCBoxKeyswitch, 1, "SFC-Box keyswitch position at power-on, as the port 80h bit it grounds: 4=Options, 0=OFF, 1=ON, 2=Check Play, 3=Self Test. Follows Emulation -> Super Famicom Box -> Keyswitch");
    AddUIntC("SFCBoxKROMVersion", Settings.SFCBoxKROMVersion, 1, "SFC-Box supervisor BIOS: 1=KROM 1.00, 2=KROM 2.00. 2.00 needs a KROM file that holds it (MAME's sfcbox.zip); otherwise 1.00 boots and this follows. Emulation -> Super Famicom Box -> BIOS");
    AddUIntC("NSSDipSwitches", Settings.NSSDipSwitches, 0x0c, "Nintendo Super System: the cartridge's eight DIP switches, as a bitmask the game reads at $4100. What each one does is per-game - kNSSDipInfo in nss.cpp, which the menu shows - and 0x0c is the factory setting on the Addams Family sheet");
    AddUIntC("PowerFest94TimeLimit", Settings.PF94TimerMinutes, 6, "PowerFest '94 event cart session length in minutes (DIP switches, 3-18)");
    AddUIntC("PowerFest94TimerDisplay", Settings.PF94TimerDisplay, 0, "PowerFest '94 session timer display: 0=none, 1=on screen, 2=window title");
    AddUIntC("CampusChallenge92TimeLimit", Settings.CC92TimerMinutes, 6, "Campus Challenge '92 event cart session length in minutes (DIP switches, 3-18)");
    AddUIntC("CampusChallenge92TimerDisplay", Settings.CC92TimerDisplay, 0, "Campus Challenge '92 session timer display: 0=none, 1=on screen, 2=window title");
#undef CATEGORY

#ifdef RETROACHIEVEMENTS_SUPPORT
#define CATEGORY "RetroAchievements"
    AddBoolC("Enabled", GUI.RAEnabled, false, "true to enable RetroAchievements support");
    AddBoolC("HardcoreMode", GUI.RAHardcoreMode, false, "true to enable hardcore mode (disables save state loading, rewind, cheats)");
    AddBoolC("ShowChallengeImages", GUI.RAShowChallengeImages, true, "true to show active challenge achievements as on-screen badge images, false to show them as text toasts");
    AddAStringC("Username", GUI.RAUsername, 256, "", "RetroAchievements username");
    AddAStringC("ApiToken", GUI.RAApiToken, 256, "", "RetroAchievements API token (set automatically on login)");
    AddAStringC("EmulatorName", GUI.RAEmulatorName, 64, "SuperSnes9x", "Emulator name sent to RetroAchievements");
#undef CATEGORY
#endif
}




// These let us give the config file read-only status to other applications while snes9x is running,
// to prevent the situation where the user saves a modified .cfg file while snes9x is running
// only to have the changes overwritten by snes9x upon closing snes9x.
static HANDLE locked_file = NULL;
void WinLockConfigFile ()
{
	if(readOnlyConfig) return; // if user has lock on file, don't let Snes9x lock it

	static std::string fname;
	fname=S9xGetDirectory(DEFAULT_DIR);
	fname+=SLASH_STR S9X_CONF_FILE_NAME;
	STREAM fp;
	if((fp=OPEN_STREAM(fname.c_str(), "r"))!=NULL){
		CLOSE_STREAM(fp);
		locked_file=CreateFileA(fname.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
	} else {
		fname=S9xGetDirectory(DEFAULT_DIR);
		fname+=SLASH_STR "snes9x.cfg";
		if((fp=OPEN_STREAM(fname.c_str(), "r"))!=NULL){
			CLOSE_STREAM(fp);
			locked_file=CreateFileA(fname.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
		}
	}
}
void WinUnlockConfigFile ()
{
	if(locked_file){
		CloseHandle(locked_file);
		locked_file=NULL;
	}
}


/*****************************************************************************/
/* WinSave/WinLoad - Save/Load the settings	to/from	the	registry			 */
/*****************************************************************************/



static ConfigFile loaded_config_file;

void WinLoadConfigFile(ConfigFile& conf)
{
	WinPreLoad(conf);

	WinSetDefaultValues();

	for(unsigned int i = 0 ; i < configItems.size()	; i++)
		configItems[i].Get(conf);

	loaded_config_file = conf;

	WinPostLoad(conf);
}

void WinSaveConfigFile()
{
	if(readOnlyConfig) return; // if user has lock on file, don't let Snes9x overwrite it

	// A spawned link seat shares the master's config file but loaded it at
	// spawn time: letting it save on exit would overwrite anything the user
	// changed in the master mid-session (fifteen Faceball windows = fourteen
	// stale writers racing the real one). Seats never own settings changes.
	if(Settings.GBLinkPeerInstance) return;

	ConfigFile&	conf = loaded_config_file;
	conf.ClearUnused();

	WinPreSave(conf);

	// The link session forces these two; the file keeps the user's own values.
	bool userPause = false, userBackground = false;
	const bool linkForced = GBLinkGetUserResponsiveSettings(&userPause, &userBackground);
	const bool livePause = GUI.InactivePause, liveBackground = GUI.BackgroundInput;
	if(linkForced)
	{
		GUI.InactivePause   = userPause;
		GUI.BackgroundInput = userBackground;
	}

	// Same for the spawned seat's forced Mute: the file keeps the user's.
	bool userMute = false;
	const bool muteForced = GBLinkGetUserMute(&userMute);
	const bool liveMute = GUI.Mute;
	if(muteForced) GUI.Mute = userMute;

	// And its forced Game Boy Model (a launch switch overrode the file's).
	const uint8 liveModel = Settings.GBBootPolicy;
	if(GBLinkUserModel >= 0)
		Settings.GBBootPolicy = (uint8)GBLinkUserModel;

	for(unsigned int i = 0 ; i < configItems.size()	; i++)
		configItems[i].Set(conf);

	if(linkForced)
	{
		GUI.InactivePause   = livePause;
		GUI.BackgroundInput = liveBackground;
	}
	if(muteForced) GUI.Mute = liveMute;
	if(GBLinkUserModel >= 0) Settings.GBBootPolicy = liveModel;

	bool wasLocked = locked_file!=NULL;
	if(wasLocked) WinUnlockConfigFile();

	S9xSaveConfigFile(conf);

	if(wasLocked) WinLockConfigFile();

	WinPostSave(conf);
}


void S9xParsePortConfig(ConfigFile &conf, int pass)
{
	WinLoadConfigFile(conf);
	return;
}

void WinCleanupConfigData()
{
	configItems.clear();
}
