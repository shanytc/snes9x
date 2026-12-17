/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "gtk_language.h"
#include "common/language_names.hpp"

#include <algorithm>
#include <clocale>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <libintl.h>

namespace fs = std::filesystem;

static std::string g_locale_dir = SNES9XLOCALEDIR;

// A folder laid out as <code>/LC_MESSAGES/<package>.mo with at least one language.
static bool HasCatalogs(const fs::path &dir)
{
    std::error_code ec;
    if (!fs::is_directory(dir, ec))
        return false;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
    {
        std::error_code missing;
        if (fs::exists(it->path() / "LC_MESSAGES" / (GETTEXT_PACKAGE ".mo"), missing))
            return true;
    }
    return false;
}

void S9xBindTranslations()
{
    std::vector<fs::path> candidates;
    std::error_code ec;
    const fs::path exe = fs::read_symlink("/proc/self/exe", ec);
    if (!ec)
    {
        candidates.push_back(exe.parent_path() / "locale");                // the build folder
        candidates.push_back(exe.parent_path() / ".." / "share" / "locale"); // a relocated prefix, the AppImage
    }
    candidates.push_back(SNES9XLOCALEDIR);
    for (const auto &dir : candidates)
    {
        if (HasCatalogs(dir))
        {
            const fs::path clean = fs::weakly_canonical(dir, ec);
            g_locale_dir = ec ? dir.string() : clean.string();
            break;
        }
    }

    bindtextdomain(GETTEXT_PACKAGE, g_locale_dir.c_str());
    bind_textdomain_codeset(GETTEXT_PACKAGE, "UTF-8");
    textdomain(GETTEXT_PACKAGE);
}

void S9xApplyLanguage(const std::string &code)
{
    if (code.empty())
        return;
    setenv("LANGUAGE", code.c_str(), 1);
    // gettext ignores LANGUAGE under the "C" locale.
    const char *messages = setlocale(LC_MESSAGES, nullptr);
    if (!messages || !strcmp(messages, "C") || !strcmp(messages, "POSIX"))
        setlocale(LC_MESSAGES, "C.UTF-8");
}

std::string S9xCurrentLanguage()
{
    // The catalog in use names itself in its header ("Language: he").
    const char *header = dgettext(GETTEXT_PACKAGE, "");
    const char *language = header ? strstr(header, "Language:") : nullptr;
    if (!language)
        return "";
    language += strlen("Language:");
    while (*language == ' ')
        language++;
    const size_t length = strcspn(language, " \r\n");
    return std::string(language, length);
}

std::vector<std::pair<std::string, std::string>> S9xAvailableLanguages()
{
    std::vector<std::pair<std::string, std::string>> list;
    std::error_code ec;
    for (fs::directory_iterator it(g_locale_dir, ec), end; !ec && it != end; it.increment(ec))
    {
        std::error_code missing;
        if (!fs::exists(it->path() / "LC_MESSAGES" / (GETTEXT_PACKAGE ".mo"), missing))
            continue;
        const std::string code = it->path().filename().string();
        const char *name = S9xLanguageAutonym(code.c_str());
        list.emplace_back(code, name ? name : code);
    }
    std::sort(list.begin(), list.end());
    list.insert(list.begin(), { "en", "English" });
    return list;
}
