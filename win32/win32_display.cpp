/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

/* win32_display.cpp
	Contains most of the display related functions of the win32 port.
	Delegates relevant function calls to the currently selected IS9xDisplayOutput object.
*/

#include "../snes9x.h"
#include "../ppu.h"
#include "../memmap.h"
#include "../font.h"
#include "../sgb/sgb.h"
#include "../acidsgb.h"
#include "../sfcbox.h"
#include <shellapi.h>
#include "wsnes9x.h"
#include "win32_display.h"
#include "wlocale.h"
#include "CDirect3D.h"
#if DIRECTDRAW_SUPPORT
#include "CDirectDraw.h"
#endif
#include "COpenGL.h"
#include "CVulkan.h"
#include "IS9xDisplayOutput.h"
#include "../common/video/layer_3d.hpp"
#include "../fscompat.h"
#include "../display.h"
#include "wlanguage.h"
#include "control_tips.h"
#include "SDLInput.h"
#include "rsrc/resource.h"
#include <commctrl.h>
#include <tchar.h>
#include <algorithm>
#include <windowsx.h>

#include "../filter/hq2x.h"
#include "../filter/2xsai.h"
#include "../apu/apu.h"

// available display output methods
CDirect3D Direct3D;
#if DIRECTDRAW_SUPPORT
CDirectDraw DirectDraw;
#endif
COpenGL OpenGL;
CVulkan VulkanDriver;
SSurface Src = {0};
extern BYTE *ScreenBufferBlend;
HWND g_hWndRender = NULL;

static const TCHAR RENDER_WINDOW_CLASS[] = TEXT("Snes9x: Render Window");

typedef HRESULT (*DWMFLUSHPROC)();
typedef HRESULT (*DWMISCOMPOSITIONENABLEDPROC)(BOOL *);
DWMFLUSHPROC DwmFlushProc = NULL;
DWMISCOMPOSITIONENABLEDPROC DwmIsCompositionEnabledProc = NULL;

// Interface used to access the display output
IS9xDisplayOutput *S9xDisplayOutput=&Direct3D;

#ifndef max
#define max(a,b)            (((a) > (b)) ? (a) : (b))
#endif
#ifndef min
#define min(a,b)            (((a) < (b)) ? (a) : (b))
#endif

bool8 S9xDeinitUpdate (int, int);
void DoAVIVideoFrame();

// cut off both top and bottom if overscan is disabled and game outputs extended height,
// center image if overscan is enabled and game outputs regular height
static void CheckOverscanOffset()
{
	int lines_to_skip = 0;
	if (!Settings.ShowOverscan)
	{
		if (Src.Height == SNES_HEIGHT_EXTENDED)
			lines_to_skip = 7;
		else if (Src.Height == SNES_HEIGHT_EXTENDED << 1)
			lines_to_skip = 14;
	}
	else
	{
		if (Src.Height == SNES_HEIGHT)
			lines_to_skip = -8;
		else if (Src.Height == SNES_HEIGHT << 1)
			lines_to_skip = -16;
	}

	Src.Surface = (BYTE*)(GFX.Screen + lines_to_skip * (int)GFX.RealPPL);
}

// ------------------------------------------------------------ Video > 3D View

static bool s_view3D = false;
static layer3d::Options s_options;   // the menu's switches and the Settings dialog's amounts
static layer3d::View s_view = layer3d::DefaultView();
static std::vector<uint16> s_buffer3D;   // as GFX.ScreenBuffer: room above for the overscan offset

bool Win3DView()
{
	return s_view3D;
}

// How wide a pixel of the w x h 3D frame shows next to its height, and the 2D picture's shape.
static void Shape3D(int w, int h, float *par, float *aspect)
{
	RECT r;
	GetClientRect(g_hWndRender ? g_hWndRender : GUI.hWnd, &r);
	if (!GUI.Stretch || r.right <= 0 || r.bottom <= 0)
	{
		*par = 1.0f;
		*aspect = (float)w / h;
		return;
	}
	const float window = (float)r.right / r.bottom;
	*par = window / ((float)w / h);
	unsigned int cw, ch;
	WinGetContentSize(&cw, &ch);
	*aspect = GUI.AspectRatio && cw && ch ? (float)cw / ch : window;   // stretched to fit: the window's
}

// The layers stacked in 3D in place of the picture, OSD over them; false: show the picture.
static bool Render3D()
{
	if (Settings.StopEmulation || !LayerCapture.Valid || s_buffer3D.empty())
		return false;

	// Twice the picture's own size, so it fills the same frame on screen.
	const int w = (SNES_WIDTH + 2 * S9xWidescreenColumns()) * 2;
	const int h = (Settings.ShowOverscan ? SNES_HEIGHT_EXTENDED : SNES_HEIGHT) * 2;
	uint16 *dst = &s_buffer3D[GFX.RealPPL * 32];
	float par, aspect;
	Shape3D(w, h, &par, &aspect);
	if (!layer3d::Render(s_view, dst, GFX.RealPPL, w, h, par, aspect, s_options))
		return false;

	// The OSD, the filter choice and the drivers take the frame from GFX.Screen and its
	// size from IPPU: lent the 3D frame's while it is shown, the game's given back after.
	uint16 *screen = GFX.Screen;
	const int rw = IPPU.RenderedScreenWidth, rh = IPPU.RenderedScreenHeight;
	GFX.Screen = dst;
	IPPU.RenderedScreenWidth = w;
	IPPU.RenderedScreenHeight = h;

	if (Settings.AutoDisplayMessages)
		S9xDisplayMessages(dst, GFX.RealPPL, w, h, 1);
	SelectRenderMethod();
	SSurface frame = Src;
	frame.Surface = (BYTE *)dst;
	frame.Pitch = GFX.Pitch;
	frame.Width = w;
	frame.Height = h;
	// Stretched, the 3D frame takes the whole window, so turned layers have the room the 2D
	// picture's bars leave: shown as with Keep Aspect Ratio off, for this frame alone.
	const bool keepAspect = GUI.AspectRatio;
	GUI.AspectRatio = false;
	S9xDisplayOutput->Render(frame);
	GUI.AspectRatio = keepAspect;

	GFX.Screen = screen;
	IPPU.RenderedScreenWidth = rw;
	IPPU.RenderedScreenHeight = rh;
	return true;
}

// Running, the next frame shows a change; paused or stopped, nothing else would.
static void Show3DChange()
{
	if (Settings.Paused || Settings.ForcedPause || Settings.StopEmulation)
		WinRefreshDisplay();
}

static void Run3DTimer(bool on);

static HWND s_3dSettings = NULL;          // Video > 3D Display > Settings..., while open
static void Show3DSettings(HWND dlg);

// A switch flipped from the menu or a hotkey: the dialog, if open, follows.
static void Sync3DSettings()
{
	if (s_3dSettings)
		Show3DSettings(s_3dSettings);
}

bool WinSet3DView(bool on)
{
	if (on == s_view3D)
		return true;
	if (on)
	{
		if (!S9xSetLayerCapture(TRUE))
			return false;
		s_buffer3D.assign(GFX.ScreenBuffer.size(), 0);
		S9xCaptureLayersStill();   // shown at once, not from the next frame on
	}
	else
	{
		S9xSetLayerCapture(FALSE);
		s_buffer3D.clear();
		s_buffer3D.shrink_to_fit();
	}
	s_view3D = on;
	Run3DTimer(on);
	Show3DChange();
	Sync3DSettings();
	return true;
}

void WinReset3DView()
{
	s_view = layer3d::DefaultView();
	if (s_view3D)
		Show3DChange();
}

bool Win3DViewFrames()
{
	return s_options.frames;
}

void WinSet3DViewFrames(bool on)
{
	s_options.frames = on;
	if (s_view3D)
		Show3DChange();
}

bool Win3DViewDepth()
{
	return s_options.depth;
}

void WinSet3DViewDepth(bool on)
{
	s_options.depth = on;
	if (s_view3D)
		Show3DChange();
	Sync3DSettings();
}

bool Win3DViewSmooth()
{
	return s_options.smooth;
}

void WinSet3DViewSmooth(bool on)
{
	s_options.smooth = on;
	if (s_view3D)
		Show3DChange();
	Sync3DSettings();
}

bool Win3DViewAntiAlias()
{
	return s_options.antialias;
}

void WinSet3DViewAntiAlias(bool on)
{
	s_options.antialias = on;
	if (s_view3D)
		Show3DChange();
	Sync3DSettings();
}

bool Win3DSwitch(bool layer3d::Options::*flag)
{
	return s_options.*flag;
}

void WinSet3DSwitch(bool layer3d::Options::*flag, bool on)
{
	s_options.*flag = on;
	if (flag == &layer3d::Options::painter && on)
		S9xSetInfoString(VIDEO_INFO_3D_PAINTER);
	if (s_view3D)
		Show3DChange();
	Sync3DSettings();
}

int Win3DShape()
{
	return s_options.shape;
}

void WinSet3DShape(int shape)
{
	s_options.shape = shape;
	if (s_view3D)
		Show3DChange();
	Sync3DSettings();
}

int Win3DStereo()
{
	return s_options.stereo;
}

void WinSet3DStereo(int mode)
{
	s_options.stereo = mode;
	if (s_view3D)
		Show3DChange();
	Sync3DSettings();
}

void Win3DClearPaint()
{
	layer3d::ClearPaint();
	if (s_view3D)
		Show3DChange();
}

layer3d::Options &Win3DOptions()
{
	return s_options;
}

// The save dialog for an export; false when cancelled. path: UTF-8.
static bool Ask3DFile(HWND owner, const TCHAR *filter, const TCHAR *ext, const char *suffix, std::string &path)
{
	TCHAR file[MAX_PATH] = {};
	const std::string name = S9xBasenameNoExt(Memory.ROMFilename) + suffix;
	lstrcpyn(file, _tFromChar(name.c_str()), MAX_PATH);
	OPENFILENAME ofn = { sizeof(ofn) };
	ofn.hwndOwner = owner;
	ofn.lpstrFilter = filter;
	ofn.lpstrFile = file;
	ofn.nMaxFile = MAX_PATH;
	ofn.lpstrInitialDir = S9xGetDirectoryT(SCREENSHOT_DIR);
	ofn.lpstrDefExt = ext;
	ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
	if (!GetSaveFileName(&ofn))
		return false;
	path = _tToChar(file);
	return true;
}

// Paused while asked, so the frame saved is the one shown.
void Win3DSaveTurntable(HWND owner)
{
	if (!s_view3D || Settings.StopEmulation)
		return;
	std::string path;
	S9xSetPause(PAUSE_FREEZE_FILE);
	const bool asked = Ask3DFile(owner, TEXT("Animated GIF\0*.gif\0\0"), TEXT("gif"), "-turntable.gif", path);
	if (asked)
	{
		float par, aspect;
		Shape3D((SNES_WIDTH + 2 * S9xWidescreenColumns()) * 2, (Settings.ShowOverscan ? SNES_HEIGHT_EXTENDED : SNES_HEIGHT) * 2, &par, &aspect);
		HCURSOR old = SetCursor(LoadCursor(NULL, IDC_WAIT));
		const bool ok = layer3d::SaveTurntable(path.c_str(), s_view, s_options, aspect);
		SetCursor(old);
		if (ok)
			S9xSetInfoString(VIDEO_INFO_3D_GIF_SAVED);
		else
			MessageBox(owner, VIDEO_3D_SAVE_FAILED, TEXT("SuperSnes9x"), MB_OK | MB_ICONWARNING);
	}
	S9xClearPause(PAUSE_FREEZE_FILE);
}

void Win3DExportModel(HWND owner)
{
	if (!s_view3D || Settings.StopEmulation)
		return;
	std::string path;
	S9xSetPause(PAUSE_FREEZE_FILE);
	const bool asked = Ask3DFile(owner, TEXT("Wavefront OBJ (*.obj)\0*.obj\0STL (*.stl)\0*.stl\0\0"), TEXT("obj"), "-3d.obj", path);
	if (asked)
	{
		float par, aspect;
		Shape3D((SNES_WIDTH + 2 * S9xWidescreenColumns()) * 2, (Settings.ShowOverscan ? SNES_HEIGHT_EXTENDED : SNES_HEIGHT) * 2, &par, &aspect);
		HCURSOR old = SetCursor(LoadCursor(NULL, IDC_WAIT));
		const bool ok = layer3d::ExportModel(path.c_str(), s_options, aspect);
		SetCursor(old);
		if (ok)
			S9xSetInfoString(VIDEO_INFO_3D_MODEL_SAVED);
		else
			MessageBox(owner, VIDEO_3D_SAVE_FAILED, TEXT("SuperSnes9x"), MB_OK | MB_ICONWARNING);
	}
	S9xClearPause(PAUSE_FREEZE_FILE);
}

// While 3D is on, about 30 times a second: the pad's tilt read, and paused, the picture redrawn
// as long as it moves by itself.
static const UINT_PTR kAnimate3DTimer = 0x3D3D;
static void CALLBACK Animate3D(HWND, UINT, UINT_PTR, DWORD)
{
	if (!s_view3D)
		return;
	if (s_options.leanTilt)
	{
		float x = 0.0f, y = 0.0f;
		const bool have = SDLInput_GetTiltMotion(&x, &y);
		layer3d::SetTilt(x, y, have);
	}
	if (layer3d::Animating(s_options))
		Show3DChange();
}

static void Run3DTimer(bool on)
{
	if (on)
		SetTimer(GUI.hWnd, kAnimate3DTimer, 33, Animate3D);
	else
		KillTimer(GUI.hWnd, kAnimate3DTimer);
}

// ------------------------------------------------------------ Video > 3D Display > Settings...

extern HINSTANCE g_hInst;

HWND Win3DSettingsWindow()
{
	return s_3dSettings;
}

// A Settings slider: its number box (typed into too), range, page step and default, and the
// amount it sets.
struct Amount3D
{
	int slider, number;
	int *value;
	int low, high, page, fallback;
	const TCHAR *unit;
	bool sign;   // "+" before a nearer position
};

static std::vector<Amount3D> Amounts3D(layer3d::Options &o)
{
	using namespace layer3d;
	static const Options d;
	std::vector<Amount3D> list;
	for (int l = 0; l < kLayers; l++)
	{
		list.push_back({ IDC_3D_DEPTH_FIRST + l, IDC_3D_DEPTH_VAL_FIRST + l, &o.layerDepth[l], kLayerDepthMin, kLayerDepthMax, 0, d.layerDepth[l], TEXT(""), false });
		list.push_back({ IDC_3D_POSITION_FIRST + l, IDC_3D_POSITION_VAL_FIRST + l, &o.layerPosition[l], kLayerPositionMin, kLayerPositionMax, 10, d.layerPosition[l], TEXT(""), true });
	}
	list.push_back({ IDC_3D_SOLIDTILES, IDC_3D_SOLIDTILES_VAL, &o.solidTiles, kSolidTilesMin, kSolidTilesMax, 25, d.solidTiles, TEXT("%"), false });
	list.push_back({ IDC_3D_ROUNDNESS, IDC_3D_ROUNDNESS_VAL, &o.roundness, kRoundnessMin, kRoundnessMax, 0, d.roundness, TEXT(""), false });
	list.push_back({ IDC_3D_EDGERADIUS, IDC_3D_EDGERADIUS_VAL, &o.edgeRadius, kEdgeRadiusMin, kEdgeRadiusMax, 0, d.edgeRadius, TEXT(""), false });
	list.push_back({ IDC_3D_LIGHTDIR, IDC_3D_LIGHTDIR_VAL, &o.lightDirection, kLightDirectionMin, kLightDirectionMax, 15, d.lightDirection, TEXT("\xb0"), false });
	list.push_back({ IDC_3D_LIGHTHEIGHT, IDC_3D_LIGHTHEIGHT_VAL, &o.lightHeight, kLightHeightMin, kLightHeightMax, 5, d.lightHeight, TEXT("\xb0"), false });
	list.push_back({ IDC_3D_SHADOWTILT, IDC_3D_SHADOWTILT_VAL, &o.shadowTilt, kShadowTiltMin, kShadowTiltMax, 10, d.shadowTilt, TEXT("\xb0"), false });
	for (int l = 0; l < kLayers - 1; l++)   // the backdrop casts none
		list.push_back({ IDC_3D_SHADOW_FIRST + l, IDC_3D_SHADOW_VAL_FIRST + l, &o.layerShadow[l], kShadowStrengthMin, kShadowStrengthMax, 10, d.layerShadow[l], TEXT("%"), false });
	list.push_back({ IDC_3D_BLUR, IDC_3D_BLUR_VAL, &o.blur, kBlurMin, kBlurMax, 0, d.blur, TEXT(""), false });
	list.push_back({ IDC_3D_HAZE, IDC_3D_HAZE_VAL, &o.hazeAmount, kHazeAmountMin, kHazeAmountMax, 10, d.hazeAmount, TEXT("%"), false });
	list.push_back({ IDC_3D_EYE, IDC_3D_EYE_VAL, &o.eyeDistance, kEyeDistanceMin, kEyeDistanceMax, 0, d.eyeDistance, TEXT(""), false });
	return list;
}

static void Format3DNumber(const Amount3D &m, int value, TCHAR text[24])
{
	_stprintf(text, m.sign && value > 0 ? TEXT("+%d%s") : TEXT("%d%s"), value, m.unit);
}

static void Show3DNumber(HWND dlg, const Amount3D &m)
{
	TCHAR text[24];
	Format3DNumber(m, *m.value, text);
	SetDlgItemText(dlg, m.number, text);
}

// The number typed into m's box, clamped to its range; false while it is no number yet ("", "-").
static bool Typed3DNumber(HWND dlg, const Amount3D &m)
{
	TCHAR text[32], *end;
	GetDlgItemText(dlg, m.number, text, 32);
	const long typed = _tcstol(text, &end, 10);
	if (end == text)
		return false;
	*m.value = (int)std::clamp(typed, (long)m.low, (long)m.high);
	return true;
}

// The sliders, their numbers and the switches as the options stand.
static void Show3DSettings(HWND dlg)
{
	const layer3d::Options &a = s_options;
	auto check = [dlg](int id, bool on) { CheckDlgButton(dlg, id, on ? BST_CHECKED : BST_UNCHECKED); };
	auto enable = [dlg](int id, bool on) { EnableWindow(GetDlgItem(dlg, id), s_view3D && on); };   // 3D off: all greyed, as in the menu
	for (const Amount3D &m : Amounts3D(s_options))
	{
		SendDlgItemMessage(dlg, m.slider, TBM_SETPOS, TRUE, *m.value);
		if (GetFocus() != GetDlgItem(dlg, m.number))   // being typed into: left as typed
			Show3DNumber(dlg, m);
	}
	SendDlgItemMessage(dlg, IDC_3D_SHAPE, CB_SETCURSEL, a.shape, 0);
	SendDlgItemMessage(dlg, IDC_3D_STEREO, CB_SETCURSEL, s_options.stereo, 0);
	check(IDC_3D_ENABLE, s_view3D);
	check(IDC_3D_TILES, a.tiles);
	check(IDC_3D_APPLYDEPTH, s_options.depth);
	check(IDC_3D_APPLYSMOOTH, s_options.smooth);
	check(IDC_3D_APPLYROUND, s_options.roundEdges);
	check(IDC_3D_APPLYAA, s_options.antialias);
	check(IDC_3D_APPLYSHADOWS, s_options.shadows);
	check(IDC_3D_APPLYTILT, s_options.tiltShift);
	check(IDC_3D_APPLYHAZE, s_options.haze);
	// A switched-off feature's amounts are greyed.
	for (int id : { IDC_3D_APPLYDEPTH, IDC_3D_APPLYSMOOTH, IDC_3D_APPLYROUND, IDC_3D_APPLYAA, IDC_3D_APPLYSHADOWS,
	                IDC_3D_APPLYTILT, IDC_3D_APPLYHAZE, IDC_3D_STEREO, IDC_3D_PROFILE, IDC_3D_PROFILE_SAVE,
	                IDC_3D_PROFILE_LOAD, IDC_3D_PROFILE_DELETE, IDC_3D_DEFAULTS })
		enable(id, true);
	for (int l = 0; l < layer3d::kLayers; l++)
	{
		enable(IDC_3D_POSITION_FIRST + l, true);
		enable(IDC_3D_POSITION_VAL_FIRST + l, true);
	}
	for (int l = 0; l < layer3d::kLayers; l++)
	{
		enable(IDC_3D_DEPTH_FIRST + l, s_options.depth);
		enable(IDC_3D_DEPTH_VAL_FIRST + l, s_options.depth);
	}
	enable(IDC_3D_TILES, s_options.depth);
	enable(IDC_3D_SOLIDTILES, s_options.depth && a.tiles);
	enable(IDC_3D_SOLIDTILES_VAL, s_options.depth && a.tiles);
	enable(IDC_3D_SHAPE, s_options.depth);
	enable(IDC_3D_ROUNDNESS, s_options.smooth);
	enable(IDC_3D_ROUNDNESS_VAL, s_options.smooth);
	enable(IDC_3D_EDGERADIUS, s_options.depth && s_options.roundEdges);   // edges only with depth
	enable(IDC_3D_EDGERADIUS_VAL, s_options.depth && s_options.roundEdges);
	for (int id : { IDC_3D_LIGHTDIR, IDC_3D_LIGHTDIR_VAL, IDC_3D_LIGHTHEIGHT, IDC_3D_LIGHTHEIGHT_VAL, IDC_3D_SHADOWTILT, IDC_3D_SHADOWTILT_VAL })
		enable(id, s_options.shadows);
	for (int l = 0; l < layer3d::kLayers - 1; l++)
	{
		enable(IDC_3D_SHADOW_FIRST + l, s_options.shadows);
		enable(IDC_3D_SHADOW_VAL_FIRST + l, s_options.shadows);
	}
	enable(IDC_3D_BLUR, s_options.tiltShift);
	enable(IDC_3D_BLUR_VAL, s_options.tiltShift);
	enable(IDC_3D_HAZE, s_options.haze);
	enable(IDC_3D_HAZE_VAL, s_options.haze);
	enable(IDC_3D_EYE, s_options.stereo != layer3d::kStereoOff);
	enable(IDC_3D_EYE_VAL, s_options.stereo != layer3d::kStereoOff);
}

// ---- Profile: named settings in the Profiles folder (layer3d::kProfileFile), as the tile
// viewers keep their layer stacks. Picking a name loads it; typing one names the next Save.

static std::string Combo3DProfile(HWND dlg)
{
	TCHAR buf[256];
	GetDlgItemText(dlg, IDC_3D_PROFILE, buf, 256);
	return layer3d::ProfileName(std::string(WideToUtf8(buf)));
}

static void Fill3DProfiles(HWND dlg, const std::string &keep)
{
	HWND combo = GetDlgItem(dlg, IDC_3D_PROFILE);
	SendMessage(combo, CB_RESETCONTENT, 0, 0);
	for (const std::string &name : layer3d::ProfileNames())
		SendMessage(combo, CB_ADDSTRING, 0, (LPARAM)(const TCHAR *)Utf8ToWide(name.c_str()));
	SetWindowText(combo, Utf8ToWide(keep.c_str()));
}

static void Load3DProfile(HWND dlg, const std::string &name)
{
	if (!layer3d::LoadProfile(name, s_options))
	{
		MessageBeep(MB_ICONWARNING);
		return;
	}
	Show3DSettings(dlg);
	if (s_view3D)
		Show3DChange();
}

static void Save3DProfile(HWND dlg)
{
	const std::string name = Combo3DProfile(dlg);
	if (name.empty())
	{
		MessageBox(dlg, _L(TEXT("Type a name for the profile first.")), _L(TEXT("3D Display Settings")), MB_OK | MB_ICONINFORMATION);
		return;
	}
	if (!layer3d::SaveProfile(name, s_options))
	{
		MessageBox(dlg, _L(TEXT("Could not write the profile to the Profiles folder.")), _L(TEXT("3D Display Settings")), MB_OK | MB_ICONERROR);
		return;
	}
	Fill3DProfiles(dlg, name);
}

static void Delete3DProfile(HWND dlg)
{
	const std::string name = Combo3DProfile(dlg);
	const std::vector<std::string> names = layer3d::ProfileNames();
	if (std::find(names.begin(), names.end(), name) == names.end())
	{
		MessageBeep(MB_ICONWARNING);
		return;
	}
	TCHAR msg[400];
	_sntprintf(msg, 400, _L(TEXT("Delete the profile \"%s\"?")), (const TCHAR *)Utf8ToWide(name.c_str()));
	msg[399] = 0;
	if (MessageBox(dlg, msg, _L(TEXT("3D Display Settings")), MB_YESNO | MB_ICONQUESTION) != IDYES)
		return;
	if (!layer3d::DeleteProfile(name))
	{
		MessageBox(dlg, _L(TEXT("Could not write the profile to the Profiles folder.")), _L(TEXT("3D Display Settings")), MB_OK | MB_ICONERROR);
		return;
	}
	Fill3DProfiles(dlg, "");
}

static INT_PTR CALLBACK Dlg3DSettings(HWND dlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	auto pos = [dlg](int id) { return (int)SendDlgItemMessage(dlg, id, TBM_GETPOS, 0, 0); };
	auto checked = [dlg](int id) { return IsDlgButtonChecked(dlg, id) == BST_CHECKED; };
	auto shown = [dlg] {   // an amount changed: the dialog and the picture follow
		Show3DSettings(dlg);
		if (s_view3D)
			Show3DChange();
	};
	switch (msg)
	{
	case WM_INITDIALOG:
		LocalizeDialog(dlg);
		AttachControlTips(dlg, IDD_3D_SETTINGS, true);   // greyed too: with 3D off, all but Enable is
		for (const Amount3D &m : Amounts3D(s_options))
		{
			// Not TBM_SETRANGE: its halves are unsigned, and a position goes below zero.
			SendDlgItemMessage(dlg, m.slider, TBM_SETRANGEMIN, FALSE, m.low);
			SendDlgItemMessage(dlg, m.slider, TBM_SETRANGEMAX, FALSE, m.high);
			// A small move doesn't place the thumb for the new range (0 stayed drawn at the left): moved
			// to the top, then the end away from the value, so Show3DSettings' move to it is a real one.
			SendDlgItemMessage(dlg, m.slider, TBM_SETPOS, TRUE, m.high);
			if (*m.value - m.low >= m.high - *m.value)
				SendDlgItemMessage(dlg, m.slider, TBM_SETPOS, TRUE, m.low);
			if (m.page)
				SendDlgItemMessage(dlg, m.slider, TBM_SETPAGESIZE, 0, m.page);
			SendDlgItemMessage(dlg, m.number, EM_LIMITTEXT, 8, 0);
		}
		for (const TCHAR *s : { SETTINGS_3D_SHAPE_SLABS, SETTINGS_3D_SHAPE_CLAY, SETTINGS_3D_SHAPE_VOXELS })
			SendDlgItemMessage(dlg, IDC_3D_SHAPE, CB_ADDSTRING, 0, (LPARAM)s);
		for (const TCHAR *s : { SETTINGS_3D_STEREO_OFF, SETTINGS_3D_STEREO_ANAGLYPH, SETTINGS_3D_STEREO_SBS, SETTINGS_3D_STEREO_CROSS })
			SendDlgItemMessage(dlg, IDC_3D_STEREO, CB_ADDSTRING, 0, (LPARAM)s);
		SendDlgItemMessage(dlg, IDC_3D_PROFILE, CB_LIMITTEXT, 120, 0);
		Fill3DProfiles(dlg, "");
		Show3DSettings(dlg);
		return TRUE;
	case WM_HSCROLL:   // a slider moved: the picture follows at once
		for (const Amount3D &m : Amounts3D(s_options))
			*m.value = pos(m.slider);
		shown();
		return TRUE;
	case WM_CONTEXTMENU:   // a slider right-clicked: a menu to put just that one back to its default
		for (const Amount3D &m : Amounts3D(s_options))
		{
			const HWND slider = GetDlgItem(dlg, m.slider);
			if ((HWND)wParam != slider)
				continue;
			TCHAR number[24], item[160];
			Format3DNumber(m, m.fallback, number);
			_sntprintf(item, 160, TEXT("%s (%s)"), _L(TEXT("Reset to Default")), number);
			item[159] = 0;
			HMENU menu = CreatePopupMenu();
			AppendMenu(menu, MF_STRING | (*m.value == m.fallback ? MF_GRAYED : 0), 1, item);
			POINT at = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
			if (at.x == -1 && at.y == -1)   // from the keyboard: below the slider
			{
				RECT r;
				GetWindowRect(slider, &r);
				at = { r.left, r.bottom };
			}
			const int chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, at.x, at.y, 0, dlg, NULL);
			DestroyMenu(menu);
			if (chosen == 1)
			{
				*m.value = m.fallback;
				shown();
			}
			return TRUE;
		}
		return FALSE;
	case WM_COMMAND:
		// A number box: what is typed applies at once; left, it shows the amount as it stands.
		if (HIWORD(wParam) == EN_CHANGE || HIWORD(wParam) == EN_KILLFOCUS)
			for (const Amount3D &m : Amounts3D(s_options))
			{
				if (LOWORD(wParam) != m.number)
					continue;
				if (HIWORD(wParam) == EN_KILLFOCUS)
					Show3DNumber(dlg, m);
				else if (GetFocus() == (HWND)lParam && Typed3DNumber(dlg, m))   // typed, not set by Show3DSettings
					shown();
				return TRUE;
			}
		switch (LOWORD(wParam))
		{
		case IDC_3D_TILES:
			s_options.tiles = checked(IDC_3D_TILES);
			break;
		case IDC_3D_SHAPE:
			if (HIWORD(wParam) != CBN_SELCHANGE)
				return FALSE;
			WinSet3DShape((int)SendDlgItemMessage(dlg, IDC_3D_SHAPE, CB_GETCURSEL, 0, 0));
			return TRUE;
		case IDC_3D_STEREO:
			if (HIWORD(wParam) != CBN_SELCHANGE)
				return FALSE;
			WinSet3DStereo((int)SendDlgItemMessage(dlg, IDC_3D_STEREO, CB_GETCURSEL, 0, 0));
			return TRUE;
		case IDC_3D_ENABLE:   // the menu's Enable
			if (WinSet3DView(checked(IDC_3D_ENABLE)))
				S9xMessage(S9X_INFO, S9X_MOVIE_INFO, s_view3D ? VIDEO_INFO_3D_VIEW_ON : VIDEO_INFO_3D_VIEW_OFF);
			break;
		case IDC_3D_APPLYDEPTH:   // the menu's switches: the same as there, the dialog following
			WinSet3DViewDepth(checked(IDC_3D_APPLYDEPTH));
			return TRUE;
		case IDC_3D_APPLYSMOOTH:
			WinSet3DViewSmooth(checked(IDC_3D_APPLYSMOOTH));
			return TRUE;
		case IDC_3D_APPLYAA:
			WinSet3DViewAntiAlias(checked(IDC_3D_APPLYAA));
			return TRUE;
		case IDC_3D_APPLYROUND:
			WinSet3DSwitch(&layer3d::Options::roundEdges, checked(IDC_3D_APPLYROUND));
			return TRUE;
		case IDC_3D_APPLYSHADOWS:
			WinSet3DSwitch(&layer3d::Options::shadows, checked(IDC_3D_APPLYSHADOWS));
			return TRUE;
		case IDC_3D_APPLYTILT:
			WinSet3DSwitch(&layer3d::Options::tiltShift, checked(IDC_3D_APPLYTILT));
			return TRUE;
		case IDC_3D_APPLYHAZE:
			WinSet3DSwitch(&layer3d::Options::haze, checked(IDC_3D_APPLYHAZE));
			return TRUE;
		case IDC_3D_PROFILE:
			if (HIWORD(wParam) == CBN_DROPDOWN)
				Fill3DProfiles(dlg, Combo3DProfile(dlg));   // saved from elsewhere since, maybe
			else if (HIWORD(wParam) == CBN_SELCHANGE)
			{
				const LRESULT sel = SendDlgItemMessage(dlg, IDC_3D_PROFILE, CB_GETCURSEL, 0, 0);
				TCHAR buf[256];
				if (sel >= 0 && SendDlgItemMessage(dlg, IDC_3D_PROFILE, CB_GETLBTEXTLEN, sel, 0) < 256)
				{
					SendDlgItemMessage(dlg, IDC_3D_PROFILE, CB_GETLBTEXT, sel, (LPARAM)buf);
					Load3DProfile(dlg, std::string(WideToUtf8(buf)));
				}
			}
			return TRUE;
		case IDC_3D_PROFILE_SAVE:
			Save3DProfile(dlg);
			return TRUE;
		case IDC_3D_PROFILE_LOAD:
			Load3DProfile(dlg, Combo3DProfile(dlg));
			return TRUE;
		case IDC_3D_PROFILE_DELETE:
			Delete3DProfile(dlg);
			return TRUE;
		case IDC_3D_DEFAULTS:   // the amounts only: the menu's switches stay as they are
		{
			const layer3d::Options defaults;
			layer3d::Options &edited = s_options;
			edited.tiles = defaults.tiles;
			std::copy(defaults.layerDepth, defaults.layerDepth + layer3d::kLayers, edited.layerDepth);
			std::copy(defaults.layerPosition, defaults.layerPosition + layer3d::kLayers, edited.layerPosition);
			edited.solidTiles = defaults.solidTiles;
			edited.roundness = defaults.roundness;
			edited.edgeRadius = defaults.edgeRadius;
			edited.shape = defaults.shape;
			edited.lightDirection = defaults.lightDirection;
			edited.lightHeight = defaults.lightHeight;
			std::copy(defaults.layerShadow, defaults.layerShadow + layer3d::kLayers, edited.layerShadow);
			edited.shadowTilt = defaults.shadowTilt;
			edited.blur = defaults.blur;
			edited.hazeAmount = defaults.hazeAmount;
			edited.eyeDistance = defaults.eyeDistance;
			break;
		}
		case IDOK:   // Enter in a number box: the number taken and selected, the dialog kept open
			for (const Amount3D &m : Amounts3D(s_options))
				if (GetFocus() == GetDlgItem(dlg, m.number))
				{
					Show3DNumber(dlg, m);
					SendDlgItemMessage(dlg, m.number, EM_SETSEL, 0, -1);
					return TRUE;
				}
			DestroyWindow(dlg);
			return TRUE;
		case IDCANCEL:
			DestroyWindow(dlg);
			return TRUE;
		default:
			return FALSE;
		}
		Show3DSettings(dlg);
		if (s_view3D)
			Show3DChange();
		return TRUE;
	case WM_CLOSE:
		DestroyWindow(dlg);
		return TRUE;
	case WM_DESTROY:
		s_3dSettings = NULL;
		return TRUE;
	}
	return FALSE;
}

void Win3DSettingsDialog(HWND parent)
{
	if (s_3dSettings)
	{
		SetForegroundWindow(s_3dSettings);
		return;
	}
	s_3dSettings = CreateDialogParam(g_hInst, MAKEINTRESOURCE(IDD_3D_SETTINGS), parent, Dlg3DSettings, 0);
}

// The mouse turns (left drag), moves (right or middle drag), zooms (wheel) and spreads
// (Ctrl+wheel) the stack; a double-click puts the view back. With the Tile Painter on, a click
// that doesn't move paints: left raises, right lowers, middle changes the shape. Every move tells
// the renderer where the pointer is. True: the message is taken.
bool Win3DViewMouse(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	static int drag = 0, lastX = 0, lastY = 0, wheel = 0;
	static DWORD lastClick = 0;
	static POINT clickAt = {}, pressAt = {};
	static bool moved = false, tracking = false;

	if (!s_view3D)
		return false;

	auto fraction = [hWnd](int x, int y, float *fx, float *fy) {
		RECT r;
		GetClientRect(hWnd, &r);
		*fx = r.right > 0 ? (float)x / r.right : 0.5f;
		*fy = r.bottom > 0 ? (float)y / r.bottom : 0.5f;
	};
	switch (msg)
	{
		case WM_LBUTTONDOWN:
		case WM_RBUTTONDOWN:
		case WM_MBUTTONDOWN:
		{
			const int x = GET_X_LPARAM(lParam), y = GET_Y_LPARAM(lParam);
			if (msg == WM_LBUTTONDOWN && !s_options.painter)
			{
				const DWORD now = GetMessageTime();
				if (lastClick && now - lastClick <= GetDoubleClickTime() &&
				    abs(x - clickAt.x) <= GetSystemMetrics(SM_CXDOUBLECLK) / 2 &&
				    abs(y - clickAt.y) <= GetSystemMetrics(SM_CYDOUBLECLK) / 2)
				{
					lastClick = 0;
					drag = 0;
					WinReset3DView();
					return true;
				}
				lastClick = now;
				clickAt = { x, y };
			}
			drag = msg == WM_LBUTTONDOWN ? 1 : 2;
			lastX = x;
			lastY = y;
			pressAt = { x, y };
			moved = false;
			SetCapture(hWnd);
			return true;
		}
		case WM_MOUSEMOVE:
		{
			SetCursor(GUI.Arrow);
			GUI.CursorTimer = 60;
			const int x = GET_X_LPARAM(lParam), y = GET_Y_LPARAM(lParam);
			if (!tracking)   // told when it leaves
			{
				TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hWnd, 0 };
				tracking = TrackMouseEvent(&tme) != FALSE;
			}
			float fx, fy;
			fraction(x, y, &fx, &fy);
			layer3d::SetPointer(fx, fy, true);
			if (!drag)
			{
				if (s_options.painter || s_options.leanMouse)
					Show3DChange();
				return true;
			}
			// Painting, a click only turns into a drag past 3 pixels.
			if (s_options.painter && !moved && abs(x - pressAt.x) <= 3 && abs(y - pressAt.y) <= 3)
				return true;
			moved = true;
			if (drag == 1)
				layer3d::Rotate(s_view, x - lastX, y - lastY);
			else
			{
				RECT r;
				GetClientRect(hWnd, &r);
				layer3d::Pan(s_view, x - lastX, y - lastY, r.right, r.bottom);
			}
			lastX = x;
			lastY = y;
			Show3DChange();
			return true;
		}
		case WM_MOUSELEAVE:
			tracking = false;
			layer3d::SetPointer(0.0f, 0.0f, false);
			if (s_options.painter || s_options.leanMouse)
				Show3DChange();
			return true;
		case WM_LBUTTONUP:
		case WM_RBUTTONUP:
		case WM_MBUTTONUP:
			if (drag && s_options.painter && !moved)
			{
				float fx, fy;
				fraction(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), &fx, &fy);
				if (layer3d::Paint(fx, fy, msg == WM_LBUTTONUP ? 1 : msg == WM_RBUTTONUP ? -1 : 0))
					Show3DChange();
			}
			drag = 0;
			if (GetCapture() == hWnd)
				ReleaseCapture();
			return true;
		case WM_CAPTURECHANGED:
			drag = 0;
			return false;
		case WM_MOUSEWHEEL:
		{
			wheel += GET_WHEEL_DELTA_WPARAM(wParam);
			const int notches = wheel / WHEEL_DELTA;
			wheel -= notches * WHEEL_DELTA;
			if (!notches)
				return true;
			if (GET_KEYSTATE_WPARAM(wParam) & MK_CONTROL)
				layer3d::Spread(s_view, notches);
			else
				layer3d::Zoom(s_view, notches);
			Show3DChange();
			return true;
		}
	}
	return false;
}

/*  WinRefreshDisplay
repeats the last rendered frame
*/
void WinRefreshDisplay(void)
{
	if(!Src.Width)
		return;

	CheckOverscanOffset();

	SelectRenderMethod ();

	if (!s_view3D || !Render3D())
		S9xDisplayOutput->Render(Src);
	GUI.FlipCounter++;
}

void WinChangeWindowSize(unsigned int newWidth, unsigned int newHeight)
{
    if (g_hWndRender)
        MoveWindow(g_hWndRender, 0, 0, newWidth, newHeight, FALSE);
	S9xDisplayOutput->ChangeRenderSize(newWidth,newHeight);
}

static LRESULT CALLBACK RenderWndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	switch (uMsg)
	{
		case WM_NCHITTEST:
			return HTTRANSPARENT; // pass on to parent for mouse/superscope
		case WM_DROPFILES:
			return SendMessage(GUI.hWnd, uMsg, wParam, lParam);
		case WM_PAINT:
		{
			PAINTSTRUCT ps;
			BeginPaint(hWnd, &ps);
			EndPaint(hWnd, &ps);
			WinRefreshDisplay();
			return 0;
		}
	}
	return DefWindowProc(hWnd, uMsg, wParam, lParam);
}

/*  WinRecreateRenderWindow
(re)creates the child window the display drivers present into.
Windows stops composing blt-model presents (windowed D3D9/DirectDraw/GDI)
to a window once a flip-model swapchain (Vulkan) has presented to it,
so the render window is recreated on every display reset.
*/
void WinRecreateRenderWindow(void)
{
	static bool classRegistered = false;

	if (g_hWndRender)
	{
		DestroyWindow(g_hWndRender);
		g_hWndRender = NULL;
	}

	if (!GUI.hWnd)
		return;

	if (!classRegistered)
	{
		WNDCLASSEX wc;
		memset(&wc, 0, sizeof(wc));
		wc.cbSize = sizeof(wc);
		wc.style = CS_OWNDC;
		wc.lpfnWndProc = RenderWndProc;
		wc.hInstance = GUI.hInstance;
		wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
		wc.lpszClassName = RENDER_WINDOW_CLASS;
		if (!RegisterClassEx(&wc))
			return;
		classRegistered = true;
	}

	RECT rect;
	GetClientRect(GUI.hWnd, &rect);
	g_hWndRender = CreateWindowEx(0, RENDER_WINDOW_CLASS, NULL,
		WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
		0, 0, rect.right, rect.bottom,
		GUI.hWnd, NULL, GUI.hInstance, NULL);

	if (g_hWndRender)
		DragAcceptFiles(g_hWndRender, TRUE);
}

/*  WinDisplayReset
initializes the currently selected display output and
reinitializes the core graphics rendering
-----
returns true if successful, false otherwise
*/
bool WinDisplayReset(void)
{
	const TCHAR* driverNames[] = { TEXT("DirectDraw"), TEXT("Direct3D"), TEXT("OpenGL"), TEXT("Vulkan") };
	S9xDisplayOutput->DeInitialize();
	WinRecreateRenderWindow();
	HWND hWndRender = g_hWndRender ? g_hWndRender : GUI.hWnd;

	switch(GUI.outputMethod) {
		default:
		case DIRECT3D:
			S9xDisplayOutput = &Direct3D;
			break;
#if DIRECTDRAW_SUPPORT
		case DIRECTDRAW:
			S9xDisplayOutput = &DirectDraw;
			break;
#endif
		case OPENGL:
			S9xDisplayOutput = &OpenGL;
			break;
		case VULKAN:
			S9xDisplayOutput = &VulkanDriver;
			break;
	}

	bool initialized = S9xDisplayOutput->Initialize(hWndRender);

	if (!initialized) {
		S9xDisplayOutput->DeInitialize();
		Sleep(500);

		auto oldDriverName = driverNames[GUI.outputMethod];

		if (GUI.outputMethod == VULKAN)
		{
			GUI.outputMethod = OPENGL;
			S9xDisplayOutput = &OpenGL;
		}
		else
		{
			GUI.outputMethod = DIRECT3D;
			S9xDisplayOutput = &Direct3D;
		}

		auto newDriverName = driverNames[GUI.outputMethod];
		TCHAR msg[512];
		_sntprintf_s(msg, _countof(msg), _TRUNCATE, _L(TEXT("Couldn't load selected driver: %s. Trying %s.")), oldDriverName, newDriverName);
		MessageBox(GUI.hWnd, msg, _L(TEXT("SuperSnes9x Display Driver")), MB_OK | MB_ICONERROR);

		initialized = S9xDisplayOutput->Initialize(hWndRender);
	}

	if (initialized) {
		const int backdrop = S9xGetBackdropStep();   // Debug > Backdrop outlives the reset
		S9xGraphicsDeinit();
		S9xSetWinPixelFormat();
		S9xGraphicsInit();
		S9xSetBackdropStep(backdrop, false);

		if (GUI.DWMSync)
		{
			HMODULE dwmlib = LoadLibrary(TEXT("dwmapi"));
            DwmFlushProc = (DWMFLUSHPROC)GetProcAddress(dwmlib, "DwmFlush");
            DwmIsCompositionEnabledProc = (DWMISCOMPOSITIONENABLEDPROC)GetProcAddress(dwmlib, "DwmIsCompositionEnabled");

            if (!DwmFlushProc || !DwmIsCompositionEnabledProc)
            {
                MessageBox(GUI.hWnd, _L(TEXT("Couldn't load DWM functions. DWM Sync is disabled.")), _L(TEXT("Warning")), MB_OK | MB_ICONWARNING);
                GUI.DWMSync = false;
            }
        }

		return true;
	} else {
		MessageBox (GUI.hWnd, Languages[ GUI.Language].errInitDD, _L(TEXT("SuperSnes9x - Display Failure")), MB_OK | MB_ICONSTOP);
		return false;
	}
}

void WinDisplayApplyChanges()
{
	S9xDisplayOutput->ApplyDisplayChanges();
}

void WinGetContentSize(unsigned int *width, unsigned int *height)
{
	// Without the Super Game Boy BIOS the Game Boy core renders its own
	// 160x144 picture into the frame buffer; with it, the SNES draws the
	// border and the screen is an ordinary SNES one.
	WinGetContentSizeFor(Settings.SuperGameBoy != FALSE, width, height);
}

void WinGetContentSizeFor(bool gb, unsigned int *width, unsigned int *height)
{
	unsigned int w, h;

	if (!gb)
	{
		h = Settings.ShowOverscan ? SNES_HEIGHT_EXTENDED : SNES_HEIGHT;
		// Widescreen hands us more columns for the same scanlines, and they
		// are meant to be seen, not squeezed back into the SNES's shape.
		w = (unsigned int)((double)GUI.AspectWidth * (SNES_WIDTH + 2 * S9xWidescreenColumns()) / SNES_WIDTH + 0.5);
	}
	else
	{
		// GUI.AspectWidth is the SNES's width at its nominal 224 lines: 256
		// leaves the picture unstretched, 299 makes it 4:3. The Game Boy takes
		// the shape that names, not the pixel count.
		h = SGB_GB_SCREEN_H;
		w = (GUI.AspectWidth == SNES_WIDTH)
		  ? SGB_GB_SCREEN_W
		  : (unsigned int)((double)h * GUI.AspectWidth / SNES_HEIGHT + 0.5);
	}

	if (width)  *width  = w;
	if (height) *height = h;
}

RECT CalculateDisplayRect(unsigned int sourceWidth,unsigned int sourceHeight,
						  unsigned int displayWidth,unsigned int displayHeight)
{
	double xFactor;
	double yFactor;
	double minFactor;
	double renderWidthCalc,renderHeightCalc;
	unsigned int contentWidth, contentHeight;
	WinGetContentSize(&contentWidth, &contentHeight);
	// The shape the picture is held to. Game Boy content keeps its own, so a
	// window sized from Video -> Window Size has no bars.
	double snesAspect = (double)contentWidth/contentHeight;
	RECT drawRect;

	// A split-screen session tiles square-pixel GB viewports into its own
	// geometry (320x144 side by side, 320x288 as a grid); forcing the SNES
	// preset onto that stretches every screen. The source itself is the
	// aspect, whatever filter scaling rode on top of it.
	if (S9xSGBSplitActive() && sourceWidth && sourceHeight)
		snesAspect = (double)sourceWidth / (double)sourceHeight;

	if(GUI.Stretch) {
		if(GUI.AspectRatio) {

			if (GUI.IntegerScaling && sourceHeight > 0 && sourceHeight <= displayHeight && (int)(sourceHeight * snesAspect) <= displayWidth) {
				int h;
				for (h = sourceHeight * 2; h <= displayHeight && (int)(h * snesAspect) <= displayWidth; h += sourceHeight) {}
				h -= sourceHeight;
				drawRect.right = (LONG)(h * snesAspect);
				drawRect.bottom = h;
			} else {
				//fix for hi-res images with FILTER_NONE
				//where we need to correct the aspect ratio
				renderWidthCalc = (double)sourceWidth;
				renderHeightCalc = (double)sourceHeight;
				if (renderWidthCalc / renderHeightCalc > snesAspect)
					renderWidthCalc = renderHeightCalc * snesAspect;
				else if (renderWidthCalc / renderHeightCalc < snesAspect)
					renderHeightCalc = renderWidthCalc / snesAspect;

				xFactor = (double)displayWidth / renderWidthCalc;
				yFactor = (double)displayHeight / renderHeightCalc;
				minFactor = xFactor < yFactor ? xFactor : yFactor;

				drawRect.right = (LONG)(renderWidthCalc * minFactor);
				drawRect.bottom = (LONG)(renderHeightCalc * minFactor);
			}

			drawRect.left = (displayWidth - drawRect.right) / 2;
			drawRect.top = (displayHeight - drawRect.bottom) / 2;
			drawRect.right += drawRect.left;
			drawRect.bottom += drawRect.top;

		} else {
			drawRect.top = 0;
			drawRect.left = 0;
			drawRect.right = displayWidth;
			drawRect.bottom = displayHeight;
		}
	} else {
		drawRect.left = ((int)(displayWidth) - (int)sourceWidth) / 2;
		drawRect.top = ((int)(displayHeight) - (int)sourceHeight) / 2;
		if(!GUI.AlwaysCenterImage) {
			if(drawRect.left < 0) drawRect.left = 0;
			if(drawRect.top < 0) drawRect.top = 0;
		}
		drawRect.right = drawRect.left + sourceWidth;
		drawRect.bottom = drawRect.top + sourceHeight;
	}
	return drawRect;
}

bool8 S9xInitUpdate (void)
{
	return (TRUE);
}

// only necessary for avi recording
// TODO: check if this can be removed
bool8 S9xContinueUpdate(int Width, int Height)
{
	if (S9xAcidSgbChild)
		return true;
	if (S9xMachineIsSeat) return (TRUE);   // a seat machine's frame is its own window's
	// called every other frame during interlace

    Src.Width = Width;
	Src.Height = Height;
    Src.Pitch = GFX.Pitch;

	CheckOverscanOffset();

	// avi writing
	DoAVIVideoFrame();

	WinThrottleFramerate();

	return true;
}

// do the actual rendering of a frame
bool8 S9xDeinitUpdate (int Width, int Height)
{
	if (S9xAcidSgbChild)
		return true;   // no window to draw into
	if (S9xMachineIsSeat) return (TRUE);   // a seat machine's frame is staged by GBSeatMachine
	if (PF94.active && S9xEventTimerDisplay() == 2)
	{
		static int lastShownSecs = -2;
		int secs = S9xPF94TimeRemaining();
		if (secs != lastShownSecs)
		{
			lastShownSecs = secs;
			S9xRestoreWindowTitle();
		}
	}
	if (SFCBox.Active)
	{
		// The box swaps games under the SNES; the title follows.
		static std::string lastBoxTitle;
		const char *title = S9xSFCBoxTitle();
		if (lastBoxTitle != title)
		{
			lastBoxTitle = title;
			S9xRestoreWindowTitle();
		}
	}
	{
		// Whether the game on screen runs its chip, and how, changes with a
		// board's game switch, a reload, or a state saved under the HLE; the title follows.
		static int lastChip = -1;
		const int  chip = S9xEnhancedChip();
		if (chip != lastChip)
		{
			lastChip = chip;
			S9xRestoreWindowTitle();
		}
	}

    Src.Width = Width;
	Src.Height = Height;
    Src.Pitch = GFX.Pitch;

	CheckOverscanOffset();

	// avi writing
	DoAVIVideoFrame();

	// Clear some of the old SNES rendered image
	// when the resolution becomes lower in x or y,
	// otherwise the image processors (filters) might access
	// some of the old rendered data at the edges.
    {
        static int LastWidth = 0;
        static int LastHeight = 0;

        if (Width < LastWidth)
        {
            const int hh = max(LastHeight, Height);
            for (int i = 0; i < hh; i++)
                memset (GFX.Screen + i * (GFX.Pitch>>1) + Width*1, 0, 4);
        }
        if (Height < LastHeight)
		{
            const int ww = max(LastWidth, Width);
            for (int i = Height; i < LastHeight ; i++)
                memset (GFX.Screen + i * (GFX.Pitch>>1), 0, ww * 2);

			// also old clear extended height stuff from drawing surface
			if((int)Src.Height > Height)
				for (int i = Height; i < (int)Src.Height ; i++)
					memset (Src.Surface + i * Src.Pitch, 0, Src.Pitch);
		}
        LastWidth = Width;
        LastHeight = Height;
    }

    if (GUI.DWMSync && GUI.outputMethod == OPENGL)
    {
        BOOL DWMEnabled = false;
        DwmIsCompositionEnabledProc(&DWMEnabled);

        if (GUI.FullScreen || !DWMEnabled)
            ((COpenGL *)S9xDisplayOutput)->SetSwapInterval(GUI.Vsync ? 1 : 0);
        else
            ((COpenGL *)S9xDisplayOutput)->SetSwapInterval(0);

        WinRefreshDisplay();

        if (DWMEnabled && !GUI.FullScreen)
            DwmFlushProc();
    }
    else
    {
        WinRefreshDisplay();
    }

    return (true);
}

/*  S9xSetWinPixelFormat
sets default settings and calls the appropriate display object
*/
void S9xSetWinPixelFormat ()
{
    GUI.NeedDepthConvert = FALSE;
	GUI.DepthConverted = !GUI.NeedDepthConvert;

	S9xBlit2xSaIFilterDeinit();
	S9xBlitHQ2xFilterDeinit();

	S9xDisplayOutput->SetSnes9xColorFormat();
}

char *ReadShaderFileContents(const TCHAR *filename)
{
	HANDLE hFile;
	DWORD size;
	DWORD bytesRead;
	char *contents;

	hFile = CreateFile(filename, GENERIC_READ, FILE_SHARE_READ, NULL,
				OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN , 0);
	if(hFile == INVALID_HANDLE_VALUE){
		return NULL;
	}
	size = GetFileSize(hFile,NULL);
	contents = new char[size+1];
	if(!ReadFile(hFile,contents,size,&bytesRead,NULL)) {
		CloseHandle(hFile);
		delete[] contents;
		return NULL;
	}
	CloseHandle(hFile);
	contents[size] = '\0';
	return contents;

}

void ReduceToPath(TCHAR *filename)
{
    for (int i = lstrlen(filename); i >= 0; i--) {
        if (IS_SLASH(filename[i])) {
            filename[i] = TEXT('\0');
            break;
        }
    }
}

// TODO: abstract the following functions in some way - only necessary for directdraw

/* DirectDraw only begin */
void SwitchToGDI()
{
#if DIRECTDRAW_SUPPORT
	if(GUI.outputMethod!=DIRECTDRAW)
		return;

    IPPU.ColorsChanged = true;
    DirectDraw.lpDD->FlipToGDISurface();
    GUI.FlipCounter = 0;
    DirectDraw.lpDDSPrimary2->SetPalette (NULL);
#endif
}

static void ClearSurface (LPDIRECTDRAWSURFACE2 lpDDSurface)
{
#if DIRECTDRAW_SUPPORT
    DDBLTFX fx;

    memset (&fx, 0, sizeof (fx));
    fx.dwSize = sizeof (fx);

    while (lpDDSurface->Blt (NULL, DirectDraw.lpDDSPrimary2, NULL, DDBLT_WAIT, NULL) == DDERR_SURFACELOST)
        lpDDSurface->Restore ();
#endif
}

void UpdateBackBuffer()
{
#if DIRECTDRAW_SUPPORT
    if (GUI.outputMethod==DIRECTDRAW && GUI.FullScreen)
    {
        SwitchToGDI();

        DDBLTFX fx;

        memset (&fx, 0, sizeof (fx));
        fx.dwSize = sizeof (fx);

        while (DirectDraw.lpDDSPrimary2->Blt (NULL, NULL, NULL, DDBLT_WAIT | DDBLT_COLORFILL, &fx) == DDERR_SURFACELOST)
            DirectDraw.lpDDSPrimary2->Restore ();

        if (GetMenu (GUI.hWnd) != NULL)
            DrawMenuBar (GUI.hWnd);

        GUI.FlipCounter = 0;
        DDSCAPS caps;
        caps.dwCaps = DDSCAPS_BACKBUFFER;

        LPDIRECTDRAWSURFACE2 pDDSurface;

        if (DirectDraw.lpDDSPrimary2->GetAttachedSurface (&caps, &pDDSurface) == DD_OK &&
            pDDSurface != NULL)
        {
            ClearSurface (pDDSurface);
			DirectDraw.lpDDSPrimary2->Flip (NULL, GUI.Vsync?DDFLIP_WAIT:DDFLIP_NOVSYNC);
            while (DirectDraw.lpDDSPrimary2->GetFlipStatus (DDGFS_ISFLIPDONE) != DD_OK)
                Sleep (0);
			if(DirectDraw.doubleBuffered)
	            ClearSurface (pDDSurface);
        }
    }
    else
    {
        if (GetMenu( GUI.hWnd) != NULL)
            DrawMenuBar (GUI.hWnd);
    }
#endif
}

void RestoreGUIDisplay ()
{
#if DIRECTDRAW_SUPPORT
	if(GUI.outputMethod!=DIRECTDRAW)
		return;

    S9xSetPause (PAUSE_RESTORE_GUI);

    if (GUI.FullScreen &&
        (GUI.FullscreenMode.width < 640 || GUI.FullscreenMode.height < 400) &&
        !DirectDraw.SetDisplayMode (640, 480, 1, 0, 60, !GUI.FullScreen, false))
    {
        MessageBox (GUI.hWnd, Languages[ GUI.Language].errModeDD, _L(TEXT("SuperSnes9x - DirectDraw(1)")), MB_OK | MB_ICONSTOP);
        S9xClearPause (PAUSE_RESTORE_GUI);
        return;
    }
    SwitchToGDI();
    S9xClearPause (PAUSE_RESTORE_GUI);
#endif
}

void RestoreSNESDisplay ()
{
#if DIRECTDRAW_SUPPORT
	if(GUI.outputMethod!=DIRECTDRAW)
		return;

	if (!DirectDraw.SetFullscreen(GUI.FullScreen))
    {
        MessageBox (GUI.hWnd, Languages[ GUI.Language].errModeDD, _L(TEXT("SuperSnes9x - DirectDraw(4)")), MB_OK | MB_ICONSTOP);
        return;
    }

    UpdateBackBuffer();
#endif
}

/* DirectDraw only end */

void SaveMainWinPos()
{
	WINDOWPLACEMENT wndPlacement={0};
	wndPlacement.length = sizeof(WINDOWPLACEMENT);
	GetWindowPlacement(GUI.hWnd,&wndPlacement);
	GUI.window_maximized = wndPlacement.showCmd == SW_SHOWMAXIMIZED;
	if(!GUI.FullScreen && !GUI.EmulatedFullscreen)
		GUI.window_size = wndPlacement.rcNormalPosition;
}

void RestoreMainWinPos()
{
	WINDOWPLACEMENT wndPlacement={0};
	wndPlacement.length = sizeof(WINDOWPLACEMENT);
	wndPlacement.showCmd = GUI.window_maximized?SW_SHOWMAXIMIZED:SW_SHOWNORMAL;
	wndPlacement.rcNormalPosition = GUI.window_size;
	SetWindowPlacement(GUI.hWnd,&wndPlacement);
}

/*  ToggleFullScreen
switches between fullscreen and window mode and saves the window position
if EmulateFullscreen is set we simply create a borderless window that spans the screen
*/
void ToggleFullScreen ()
{
    S9xSetPause (PAUSE_TOGGLE_FULL_SCREEN);

    SaveMainWinPos();

	if(GUI.EmulateFullscreen) {
		HMONITOR hm;
		MONITORINFO mi;
		GUI.EmulatedFullscreen = !GUI.EmulatedFullscreen;
		if(GUI.EmulatedFullscreen) {
			if(GetMenu(GUI.hWnd)!=NULL)
				SetMenu(GUI.hWnd,NULL);
			SetWindowLongPtr (GUI.hWnd, GWL_STYLE, WS_POPUP|WS_VISIBLE|WS_CLIPCHILDREN|WS_CLIPSIBLINGS);
			hm = MonitorFromWindow(GUI.hWnd,MONITOR_DEFAULTTONEAREST);
			mi.cbSize = sizeof(mi);
			GetMonitorInfo(hm,&mi);
			SetWindowPos (GUI.hWnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_DRAWFRAME|SWP_FRAMECHANGED);
		} else {
			SetWindowLongPtr( GUI.hWnd, GWL_STYLE, GUI.DisableResize
                   ? (WS_POPUPWINDOW|WS_CAPTION|WS_VISIBLE|WS_MINIMIZEBOX|WS_CLIPCHILDREN|WS_CLIPSIBLINGS)
                   : (WS_POPUPWINDOW|WS_CAPTION|WS_THICKFRAME|WS_VISIBLE|WS_MINIMIZEBOX|WS_MAXIMIZEBOX|WS_CLIPCHILDREN|WS_CLIPSIBLINGS));
			SetMenu(GUI.hWnd,GUI.hMenu);
			SetWindowPos (GUI.hWnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE|SWP_NOSIZE|SWP_DRAWFRAME|SWP_FRAMECHANGED);
			RestoreMainWinPos();
			WinApplyAlwaysOnTop();
			WinApplyContentWindowSize();
		}
	} else {
		GUI.FullScreen = !GUI.FullScreen;
		if(GUI.FullScreen) {
			if(GetMenu(GUI.hWnd)!=NULL)
				SetMenu(GUI.hWnd,NULL);
			SetWindowLongPtr(GUI.hWnd, GWL_STYLE, WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS);
            SetWindowLongPtr(GUI.hWnd, GWL_EXSTYLE, 0);
			if(!S9xDisplayOutput->SetFullscreen(true))
				GUI.FullScreen = false;
            else
                SetWindowPos(GUI.hWnd, HWND_TOPMOST, 0, 0, GUI.FullscreenMode.width, GUI.FullscreenMode.height, SWP_DRAWFRAME | SWP_FRAMECHANGED);
		}
		if(!GUI.FullScreen) {
			SetWindowLongPtr(GUI.hWnd, GWL_STYLE, GUI.DisableResize
                   ? (WS_POPUPWINDOW|WS_CAPTION|WS_VISIBLE|WS_MINIMIZEBOX|WS_CLIPCHILDREN|WS_CLIPSIBLINGS)
                   : (WS_POPUPWINDOW|WS_CAPTION|WS_THICKFRAME|WS_VISIBLE|WS_MINIMIZEBOX|WS_MAXIMIZEBOX|WS_CLIPCHILDREN|WS_CLIPSIBLINGS));
            SetWindowLongPtr(GUI.hWnd, GWL_EXSTYLE, WS_EX_ACCEPTFILES | WS_EX_APPWINDOW);
			SetMenu(GUI.hWnd,GUI.hMenu);
			S9xDisplayOutput->SetFullscreen(false);
			SetWindowPos (GUI.hWnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE|SWP_NOSIZE|SWP_DRAWFRAME|SWP_FRAMECHANGED);
			RestoreMainWinPos();
			WinApplyAlwaysOnTop();
			WinApplyContentWindowSize();
		}
		if (GUI.AutomaticInputRate)
		{
			int rate = WinGetAutomaticInputRate();
			if (rate)
			{
				Settings.SoundInputRate = rate;
				S9xUpdateDynamicRate(1, 2);
			}
		}
		const int backdrop = S9xGetBackdropStep();
		S9xGraphicsDeinit();
		S9xSetWinPixelFormat ();
		S9xInitUpdate();
		S9xGraphicsInit();
		S9xSetBackdropStep(backdrop, false);
	}
	IPPU.RenderThisFrame = true;

	S9xClearPause (PAUSE_TOGGLE_FULL_SCREEN);
}

/*  S9xOpenSoundDevice
ennumerates the available display modes of the currently selected output
*/
void WinEnumDisplayModes(std::vector<dMode> *modeVector)
{
	S9xDisplayOutput->EnumModes(modeVector);
}

double WinGetRefreshRate(void)
{
	typedef LONG(WINAPI *PGDCBS) (UINT32, UINT32 *, UINT32 *);
	typedef LONG(WINAPI *PQDC)   (UINT32, UINT32*, DISPLAYCONFIG_PATH_INFO *, UINT32*, DISPLAYCONFIG_MODE_INFO *, DISPLAYCONFIG_TOPOLOGY_ID *);
	static PGDCBS pGDCBS = NULL;
	static PQDC   pQDC   = NULL;
	static int firstrun = 1;

	if (firstrun)
	{
		HMODULE user32 = GetModuleHandleA("user32.dll");
		pQDC = (PQDC) GetProcAddress(user32, "QueryDisplayConfig");
		pGDCBS = (PGDCBS) GetProcAddress(user32, "GetDisplayConfigBufferSizes");
		firstrun = 0;
	}

	double refreshRate = 0.0;

	if (!pGDCBS || !pQDC)
		return refreshRate;

	OSVERSIONINFO ovi;
	DISPLAYCONFIG_TOPOLOGY_ID topologyID;
	unsigned int numPathArrayElements = 0;
	unsigned int numModeInfoArrayElements = 0;
	DISPLAYCONFIG_PATH_INFO * pathInfoArray = NULL;
	DISPLAYCONFIG_MODE_INFO * modeInfoArray = NULL;
	int result = 0;

	ovi.dwOSVersionInfoSize = sizeof(OSVERSIONINFO);
	if (!GetVersionEx(&ovi))
		return refreshRate;

	if (ovi.dwMajorVersion < 6 || (ovi.dwMajorVersion == 6 && ovi.dwMinorVersion < 1))
		return refreshRate;

	result = pGDCBS(QDC_DATABASE_CURRENT,
		&numPathArrayElements,
		&numModeInfoArrayElements);

	if (result != ERROR_SUCCESS)
		return refreshRate;

	pathInfoArray = (DISPLAYCONFIG_PATH_INFO *)
		malloc(sizeof(DISPLAYCONFIG_PATH_INFO) * numPathArrayElements);
	modeInfoArray = (DISPLAYCONFIG_MODE_INFO *)
		malloc(sizeof(DISPLAYCONFIG_MODE_INFO) * numModeInfoArrayElements);

	result = pQDC(QDC_DATABASE_CURRENT,
		&numPathArrayElements,
		pathInfoArray,
		&numModeInfoArrayElements,
		modeInfoArray,
		&topologyID);

	if (result == ERROR_SUCCESS && numPathArrayElements >= 1)
	{
		refreshRate = (float)pathInfoArray[0].targetInfo.refreshRate.Numerator /
			pathInfoArray[0].targetInfo.refreshRate.Denominator;
	}

	free(modeInfoArray);
	free(pathInfoArray);

	return refreshRate;
}

int WinGetAutomaticInputRate(void)
{
    double refreshRate = WinGetRefreshRate();

    if (refreshRate == 0.0)
        return 0;

    // Try for a close multiple of 60hz
    if (refreshRate > 119.0 && refreshRate < 121.0)
        refreshRate /= 2.0;
    if (refreshRate > 179.0 && refreshRate < 181.0)
        refreshRate /= 3.0;
    if (refreshRate > 239.0 && refreshRate < 241.0)
        refreshRate /= 4.0;

    double newInputRate = refreshRate * 32040.0 / 60.09881389744051 + 0.5;

    if (newInputRate > 32040.0 * 1.05 || newInputRate < 32040.0 * 0.95)
        newInputRate = 32040.0;

    return (int)newInputRate;
}

void WinThrottleFramerate()
{
	static HANDLE throttle_timer = nullptr;
	static int64_t PCBase, PCFrameTime, PCFrameTimeNTSC, PCFrameTimePAL, PCStart, PCEnd;
	static uint32 lastFrame;

	// Frames emulated since the last call; a capped fast-forward draws only some.
	uint32 frames = IPPU.TotalEmulatedFrames - lastFrame;
	lastFrame = IPPU.TotalEmulatedFrames;

	if (Settings.NetPlay || Settings.NetPlayServer)
		return;

	// Sound sync is off while fast-forwarding, so a capped one paces here.
	const unsigned int ffSpeed = WinFastForwardSpeed();
	const bool ffCapped = Settings.TurboMode && ffSpeed;
	if (!ffCapped)
	{
		if (Settings.SkipFrames != AUTO_FRAMERATE || Settings.TurboMode)
			return;

		// Yield pacing to the sound driver only while it is actually blocking.
		// Every driver's sync wait is gated on !Settings.Mute, so a muted GB/SGB
		// would otherwise have nothing throttling it and free-run.
		const bool sgb_owns_audio = Settings.SuperGameBoy ||
			(Settings.SGB_BIOSModeActive && S9xSGBBIOSGBIsReleased());
		if (sgb_owns_audio && Settings.SoundSync && GUI.AllowSoundSync && !Settings.Mute)
			return;
	}

	if (!throttle_timer)
	{
		QueryPerformanceFrequency((LARGE_INTEGER *)&PCBase);

		PCFrameTimeNTSC = (int64_t)(PCBase / NTSC_PROGRESSIVE_FRAME_RATE);
		PCFrameTimePAL = (int64_t)(PCBase / PAL_PROGRESSIVE_FRAME_RATE);

		throttle_timer = CreateWaitableTimer(NULL, true, NULL);
		QueryPerformanceCounter((LARGE_INTEGER *)&PCStart);
	}

    if (ffCapped)
    {
        // Relative to 100% speed, not the speed hotkeys' rate.
        const int64_t base = Settings.PAL ? PCFrameTimePAL : PCFrameTimeNTSC;
        PCFrameTime = base * (frames ? frames : 1) * 100 / ffSpeed;
    }
    else if (Settings.FrameTime == Settings.FrameTimeNTSC)
        PCFrameTime = PCFrameTimeNTSC;
    else if (Settings.FrameTime == Settings.FrameTimePAL)
        PCFrameTime = PCFrameTimePAL;
    else
        PCFrameTime = (__int64)(PCBase * Settings.FrameTime / 1e6);


	QueryPerformanceCounter((LARGE_INTEGER *)&PCEnd);
	int64_t time_left_us = ((PCFrameTime - (PCEnd - PCStart)) * 1000000) / PCBase;

	int64_t PCFrameTime_us = (int64_t)(PCFrameTime * 1000000.0 / PCBase);
	if (time_left_us < -PCFrameTime_us / 10)
	{
		QueryPerformanceCounter((LARGE_INTEGER *)&PCStart);
		return;
	}
	if (time_left_us > 0)
	{
		LARGE_INTEGER li;
		li.QuadPart = -time_left_us * 10;
		SetWaitableTimer(throttle_timer, &li, 0, NULL, NULL, false);
		WaitForSingleObject(throttle_timer, INFINITE);
	}
	PCStart += PCFrameTime;
}

std::vector<ShaderParam> *WinGetShaderParameters()
{
    return S9xDisplayOutput->GetShaderParameters();
}

std::function<void(const char*)> WinGetShaderSaveFunction()
{
    return S9xDisplayOutput->GetShaderParametersSaveFunction();
}

/* Depth conversion functions begin */

void Convert16To24 (SSurface *src, SSurface *dst, RECT *srect)
{
    const int height = srect->bottom - srect->top;
    const int width = srect->right - srect->left;
    const int offset1 = srect->top * src->Pitch + srect->left * 2;
    const int offset2 = ((dst->Height - height) >> 1) * dst->Pitch + ((dst->Width - width) >> 1) * 3;
	const int snesWidth = src->Width;
	const int snesHeight = src->Height;
	const bool doubledX = (snesWidth >= width*2) ? true : false;
	const bool doubledY = (snesHeight >= height*2) ? true : false;

    for (int y = 0; y < height; y++)
    {
		uint16 *s = (uint16 *) ((uint8 *) src->Surface + (doubledY ? y*2 : y) * src->Pitch + offset1);
        uint8 *d = ((uint8 *) dst->Surface + y * dst->Pitch + offset2);

		#define Interp(c1, c2) \
			(c1 == c2) ? c1 : \
			(((((c1 & 0x07E0)      + (c2 & 0x07E0)) >> 1) & 0x07E0) + \
			((((c1 & 0xF81F)      + (c2 & 0xF81F)) >> 1) & 0xF81F))

		if(y >= snesHeight)
		{
			// beyond SNES image - make the row black
			memset(d, 0, width*3);
		}
		else

#ifdef LSB_FIRST
		if (GUI.RedShift < GUI.BlueShift)
#else
		if (GUI.RedShift > GUI.BlueShift)
#endif
        {
			// Order is RGB
			if(!doubledX)
			{
				for (int x = 0; x < width; x++)
				{
					uint32 pixel = *s++;
					*(d + 0) = (pixel >> (11 - 3)) & 0xf8;
					*(d + 1) = (pixel >> (6 - 3)) & 0xf8;
					*(d + 2) = (pixel & 0x1f) << 3;
					d += 3;
				}
			}
			else // high-res x, blend:
			{
				for (int x = 0; x < width; x++)
				{
					uint32 pixel = Interp(s[0],s[1]);
					s += 2;
					*(d + 0) = (pixel >> (11 - 3)) & 0xf8;
					*(d + 1) = (pixel >> (6 - 3)) & 0xf8;
					*(d + 2) = (pixel & 0x1f) << 3;
					d += 3;
				}
			}
        }
        else
        {
			// Order is BGR
			if(!doubledX)
			{
				for (int x = 0; x < width; x++)
				{
					uint32 pixel = *s++;
					*(d + 0) = (pixel & 0x1f) << 3;
					*(d + 1) = (pixel >> (6 - 3)) & 0xf8;
					*(d + 2) = (pixel >> (11 - 3)) & 0xf8;
					d += 3;
				}
			}
			else // high-res x, blend:
			{
				for (int x = 0; x < width; x++)
				{
					uint32 pixel = Interp(s[0],s[1]);
					s += 2;
					*(d + 0) = (pixel & 0x1f) << 3;
					*(d + 1) = (pixel >> (6 - 3)) & 0xf8;
					*(d + 2) = (pixel >> (11 - 3)) & 0xf8;
					d += 3;
				}
			}
        }
    }
}

void Convert16To32 (SSurface *src, SSurface *dst, RECT *srect)
{
    int height = srect->bottom - srect->top;
    int width = srect->right - srect->left;
    int offset1 = srect->top * src->Pitch + srect->left * 2;
    int offset2 = 0;//((dst->Height - height) >> 1) * dst->Pitch +
        //((dst->Width - width) >> 1) * sizeof (uint32);

    for (int y = 0; y < height; y++)
    {
        uint16 *s = (uint16 *) ((uint8 *) src->Surface + y * src->Pitch + offset1);
        uint32 *d = (uint32 *) ((uint8 *) dst->Surface +
                                         y * dst->Pitch + offset2);
        for (int x = 0; x < width; x++)
        {
            uint32 pixel = *s++;
            *d++ = (((pixel >> 11) & 0x1f) << GUI.RedShift) |
                   (((pixel >> 6) & 0x1f) << GUI.GreenShift) |
                   ((pixel & 0x1f) << GUI.BlueShift);
        }
    }
}

void ConvertDepth (SSurface *src, SSurface *dst, RECT *srect)
{
    // SNES image has been rendered in 16-bit, RGB565 format
    switch (GUI.ScreenDepth)
    {
        case 15: // is this right?
        case 16:
            break;
        case 24:
            Convert16To24 (src, dst, srect);
            break;
        case 32:
            Convert16To32 (src, dst, srect);
            break;
    }
}

/* Depth conversion functions end */
#include "snes9x_imgui.h"
void S9xWinDisplayString(const char *string, int linesFromBottom, int pixelsFromLeft, bool allowWrap, int type)
{
	if (S9xImGuiRunning() && !Settings.AutoDisplayMessages)
	{
		return;
	}
	S9xVariableDisplayString(string, linesFromBottom, pixelsFromLeft, allowWrap, type);
}
