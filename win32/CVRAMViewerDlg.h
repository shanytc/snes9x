#ifndef CVRAMVIEWERDLG_H
#define CVRAMVIEWERDLG_H

#include <windows.h>

void WinShowVRAMViewerDialog();
HWND WinCreateVRAMViewerDialog(HWND owner);   // hidden: tool_windows.cpp places and shows it
extern HWND gVRAMViewerHWND;

#endif
