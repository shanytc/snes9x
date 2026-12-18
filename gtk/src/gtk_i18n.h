/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#pragma once

// GTK's _() / gettext() / ngettext() read the shared i18n/<lang>.po through
// common/i18n_catalog, as win32 and Qt do, instead of a gettext .mo.
#include <libintl.h>
#include <glib/gi18n.h>

const char *S9xTr(const char *english);
const char *S9xTrContext(const char *context, const char *english);
const char *S9xTrPlural(const char *singular, const char *plural, unsigned long n);

#undef _
#undef C_
#undef gettext
#undef ngettext
#define _(String) S9xTr(String)
#define C_(Context, String) S9xTrContext(Context, String)
#define gettext(String) S9xTr(String)
#define ngettext(Singular, Plural, N) S9xTrPlural(Singular, Plural, (unsigned long)(N))
