#ifndef CTILEMAPVIEWERDLG_H
#define CTILEMAPVIEWERDLG_H

#include <windows.h>

void WinShowTilemapViewerDialog();
HWND WinCreateTilemapViewerDialog(HWND owner);   // hidden: tool_windows.cpp places and shows it
extern HWND gTilemapViewerHWND;

#endif
