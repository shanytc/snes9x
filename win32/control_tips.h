#ifndef CONTROL_TIPS_H
#define CONTROL_TIPS_H

#include <windows.h>

// Hover help for a dialog's controls, from control_tips.cpp's table.
// Call from WM_INITDIALOG; the tooltip goes with the dialog. greyedToo: tips over disabled
// controls as well, for a dialog that never moves its controls.
void AttachControlTips(HWND hDlg, int dialogId, bool greyedToo = false);
// One control's tip, for controls made in code; remove it before destroying the control.
void AddControlTip(HWND hDlg, HWND control, const TCHAR *text);
void RemoveControlTip(HWND hDlg, HWND control);

// Tools > Show Tooltips: every attached tooltip on or off.
bool ControlTipsEnabled();
void ControlTipsSetEnabled(bool on);
bool &ControlTipsSetting();   // the config's copy

#endif
