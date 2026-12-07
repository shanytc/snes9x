#ifndef CGBTILEVIEWERDLG_H
#define CGBTILEVIEWERDLG_H

#include <windows.h>

void WinShowGBTileViewerDialog();
HWND WinCreateGBTileViewerDialog(HWND owner);   // hidden: tool_windows.cpp places and shows it
extern HWND gGBTileViewerHWND;

#endif
