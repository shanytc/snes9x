#pragma once

class EmuApplication;
class EmuMainWindow;

/* Tools > Tests: the Acid Tests (GB Emulator Shootout) and Gambatte Tests
 * runners, win32's Acid Tests window on sgb/acid.h. */

// A complete pack (manifest, ROMs under tests/, references under
// baseline/default/) at tests/<acid|gambatte> next to the program or one or
// two levels up; acid also at its old <program>/acid place.
bool AcidTestsPackPresent(bool gambatte);

// Opens the window, or brings the open one forward. Modeless: the game keeps
// running beside it.
void ShowAcidTestsWindow(EmuMainWindow *main_window, EmuApplication *app, bool gambatte);
