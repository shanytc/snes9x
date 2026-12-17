/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#pragma once

#include <string>
#include <utility>
#include <vector>

/* File > Language. The catalogs are found beside the binary (the build
 * folder's locale/), under a relocated prefix (<exe>/../share/locale, the
 * AppImage) or where make install put them (SNES9XLOCALEDIR). */
void S9xBindTranslations();
// The config's language ("" = the system locale, as GTK always had), before any widget is built.
void S9xApplyLanguage(const std::string &code);
// The language the UI runs in now ("" = English, no catalog).
std::string S9xCurrentLanguage();
// "English" first (code "en"), then every catalog found, by code: { code, name in its own words }.
std::vector<std::pair<std::string, std::string>> S9xAvailableLanguages();
