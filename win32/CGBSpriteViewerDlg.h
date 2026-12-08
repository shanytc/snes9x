#ifndef CGBSPRITEVIEWERDLG_H
#define CGBSPRITEVIEWERDLG_H

#include <windows.h>

void WinShowGBSpriteViewerDialog();
HWND WinCreateGBSpriteViewerDialog(HWND owner);   // hidden: tool_windows.cpp places and shows it
extern HWND gGBSpriteViewerHWND;

#endif
