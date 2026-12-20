/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#ifndef WIN32_DISPLAY_H
#define WIN32_DISPLAY_H

#include "wsnes9x.h"
#include "port.h"
#include "render.h"
#include "../common/video/layer_3d.hpp"
#include <vector>
#include <functional>

#define IsHiRes(x) ((x.Height > SNES_HEIGHT_EXTENDED || x.Width == 512))
#define CurrentScale (IsHiRes(Src) ? GUI.ScaleHiRes : GUI.Scale)

#define IS_SLASH(x) ((x) == TEXT('\\') || (x) == TEXT('/'))

void WinRefreshDisplay(void);
// Video > 3D View: the layers stacked in 3D in place of the picture; the mouse turns them.
bool Win3DView();
bool WinSet3DView(bool on);
void WinReset3DView();    // straight on, as when first switched on
bool Win3DViewFrames();   // its planes' outlines and names (Toggle Backgrounds OSD)
void WinSet3DViewFrames(bool on);
bool Win3DViewDepth();    // Apply Depth: each layer a box, its pixels standing out
void WinSet3DViewDepth(bool on);
bool Win3DViewSmooth();   // Apply Smoothing: outlines rounded, pixel steps straightened
void WinSet3DViewSmooth(bool on);
bool Win3DViewAntiAlias();   // Apply AntiAliasing: the edges between surfaces smoothed
void WinSet3DViewAntiAlias(bool on);
bool Win3DSwitch(bool layer3d::Options::*flag);   // the other switches (Shadows, Diorama Mode, Motion...)
void WinSet3DSwitch(bool layer3d::Options::*flag, bool on);
int Win3DShape();                         // Shape (an amount: this game's when it has its own)
void WinSet3DShape(int shape);
int Win3DStereo();                        // Stereo 3D
void WinSet3DStereo(int mode);
bool Win3DGameSettings();                 // Per-Game Settings
void WinSet3DGameSettings(bool on);
void Win3DClearPaint();                   // Clear Painted Tiles
void Win3DSaveTurntable(HWND owner);      // Save Turntable GIF...
void Win3DExportModel(HWND owner);        // Export 3D Model...
layer3d::Options &Win3DOptions();         // the menu's switches and the Settings dialog's amounts
void Win3DSettingsDialog(HWND parent);    // Video > 3D Display > Settings..., modeless
HWND Win3DSettingsWindow();               // that dialog while it is open, for its keyboard
bool Win3DViewMouse(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
void S9xSetWinPixelFormat ();
void SwitchToGDI();
void SaveMainWinPos();
void RestoreMainWinPos();
void ToggleFullScreen ();
void RestoreGUIDisplay ();
void RestoreSNESDisplay ();
void WinChangeWindowSize(unsigned int newWidth, unsigned int newHeight);
// The unscaled picture for whatever is loaded, with GUI.AspectWidth's shape
// applied: what Video -> Window Size multiplies and what the blit is held to.
void WinGetContentSize(unsigned int *width, unsigned int *height);
// The same for whichever console is named, rather than the loaded one.
void WinGetContentSizeFor(bool gb, unsigned int *width, unsigned int *height);
bool WinDisplayReset(void);
void WinRecreateRenderWindow(void);
void WinDisplayApplyChanges();
RECT CalculateDisplayRect(unsigned int sourceWidth,unsigned int sourceHeight,
						  unsigned int displayWidth,unsigned int displayHeight);
void WinEnumDisplayModes(std::vector<dMode> *modeVector);
void ConvertDepth (SSurface *src, SSurface *dst, RECT *srect);
char *ReadShaderFileContents(const TCHAR *filename);
void ReduceToPath(TCHAR *filename);
double WinGetRefreshRate();
void S9xWinDisplayString(const char*, int, int, bool, int);
int WinGetAutomaticInputRate();
void WinThrottleFramerate();
std::vector<ShaderParam> *WinGetShaderParameters();
std::function<void(const char*)> WinGetShaderSaveFunction();

#endif
