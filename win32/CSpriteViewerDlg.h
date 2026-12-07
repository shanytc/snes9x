#ifndef CSPRITEVIEWERDLG_H
#define CSPRITEVIEWERDLG_H

#include <windows.h>

void WinShowSpriteViewerDialog();
HWND WinCreateSpriteViewerDialog(HWND owner);   // hidden: tool_windows.cpp places and shows it
extern HWND gSpriteViewerHWND;

#endif
