/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#pragma once

#include <string>
#include <utility>
#include <vector>

/* File > Language. The shared i18n/<lang>.po catalogs are found in the source
 * tree's i18n/ (from gtk/build), under a relocated prefix (<exe>/../share/snes9x/i18n,
 * the AppImage) or where make install put them. */
void S9xBindTranslations();
// The config's language ("" = the system locale, as GTK always had), before any widget is built.
void S9xApplyLanguage(const std::string &code);
// The language the UI runs in now ("" = English, no catalog).
std::string S9xCurrentLanguage();
// "English" first (code "en"), then every catalog found, by code: { code, name in its own words }.
std::vector<std::pair<std::string, std::string>> S9xAvailableLanguages();
// snes9x.ui with its translatable="yes" strings translated, for GtkBuilder.
std::string S9xTranslateUi(const std::string &xml);
