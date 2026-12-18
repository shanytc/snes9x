/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#pragma once
#include <cstring>

// The UI languages by catalog code (i18n/<code>.po), each in its own words (UTF-8).
inline const char *S9xLanguageAutonym(const char *code)
{
    static const struct { const char *code, *name; } kAutonyms[] = {
        { "de", "Deutsch" },
        { "es", "Espa\xC3\xB1ol" },
        { "fr", "Fran\xC3\xA7" "ais" },
        { "it", "Italiano" },
        { "ja", "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E" },
        { "ko", "\xED\x95\x9C\xEA\xB5\xAD\xEC\x96\xB4" },
        { "nl", "Nederlands" },
        { "pl", "Polski" },
        { "pt", "Portugu\xC3\xAAs" },
        { "pt_BR", "Portugu\xC3\xAAs (Brasil)" },
        { "ru", "\xD0\xA0\xD1\x83\xD1\x81\xD1\x81\xD0\xBA\xD0\xB8\xD0\xB9" },
        { "sr@latin", "Srpski" },
        { "sv", "Svenska" },
        { "uk", "\xD0\xA3\xD0\xBA\xD1\x80\xD0\xB0\xD1\x97\xD0\xBD\xD1\x81\xD1\x8C\xD0\xBA\xD0\xB0" },
        { "zh", "\xE4\xB8\xAD\xE6\x96\x87" },
        { "zh_CN", "\xE4\xB8\xAD\xE6\x96\x87 (\xE7\xAE\x80\xE4\xBD\x93)" },
        { "en_GB", "English (UK)" },
        { "pt_PT", "Portugu\xC3\xAAs (Portugal)" },
        { "zh_TW", "\xE4\xB8\xAD\xE6\x96\x87 (\xE7\xB9\x81\xE9\xAB\x94)" },
        { "vi", "Ti\xE1\xBA\xBFng Vi\xE1\xBB\x87t" },
        { "tr", "T\xC3\xBCrk\xC3\xA7" "e" },
        { "id", "Bahasa Indonesia" },
        { "cs", "\xC4\x8C" "e\xC5\xA1tina" },
        { "hu", "Magyar" },
        { "ro", "Rom\xC3\xA2n\xC4\x83" },
        { "el", "\xCE\x95\xCE\xBB\xCE\xBB\xCE\xB7\xCE\xBD\xCE\xB9\xCE\xBA\xCE\xAC" },
        { "fi", "Suomi" },
        { "da", "Dansk" },
        { "nb", "Norsk bokm\xC3\xA5l" },
        { "ar", "\xD8\xA7\xD9\x84\xD8\xB9\xD8\xB1\xD8\xA8\xD9\x8A\xD8\xA9" },
        { "he", "\xD7\xA2\xD7\x91\xD7\xA8\xD7\x99\xD7\xAA" },
        { "fa", "\xD9\x81\xD8\xA7\xD8\xB1\xD8\xB3\xDB\x8C" },
        { "hi", "\xE0\xA4\xB9\xE0\xA4\xBF\xE0\xA4\xA8\xE0\xA5\x8D\xE0\xA4\xA6\xE0\xA5\x80" },
        { "bn", "\xE0\xA6\xAC\xE0\xA6\xBE\xE0\xA6\x82\xE0\xA6\xB2\xE0\xA6\xBE" },
    };
    for (const auto &a : kAutonyms)
        if (!strcmp(code, a.code))
            return a.name;
    return nullptr;
}

// Hebrew, Arabic and Persian lay out right to left ("he", "ar_EG", ...).
inline bool S9xLanguageIsRightToLeft(const char *code)
{
    for (const char *rtl : { "he", "ar", "fa" })
        if (!strncmp(code, rtl, 2) && (code[2] == '\0' || code[2] == '_' || code[2] == '@' || code[2] == '.'))
            return true;
    return false;
}
