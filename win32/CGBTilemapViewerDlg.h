#ifndef CGBTILEMAPVIEWERDLG_H
#define CGBTILEMAPVIEWERDLG_H

#include <windows.h>

void WinShowGBTilemapViewerDialog();
HWND WinCreateGBTilemapViewerDialog(HWND owner);   // hidden: tool_windows.cpp places and shows it
extern HWND gGBTilemapViewerHWND;

#endif
