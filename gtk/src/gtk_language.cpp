/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "gtk_language.h"
#include "gtk_i18n.h"
#include "common/i18n_catalog.hpp"
#include "common/language_names.hpp"

#include <algorithm>
#include <clocale>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace fs = std::filesystem;

static std::string g_i18n_dir = DATADIR "/i18n";
static std::string g_language;
static S9xI18nCatalog g_catalog;
static std::mutex g_mutex;
// Translations handed out, kept for the program's life: callers hold the pointers.
static std::unordered_map<std::string, const char *> g_lookups;
static std::unordered_set<std::string> g_strings;

static bool HasCatalogs(const fs::path &dir)
{
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
        if (it->path().extension() == ".po")
            return true;
    return false;
}

void S9xBindTranslations()
{
    std::vector<fs::path> candidates;
    std::error_code ec;
    const fs::path exe = fs::read_symlink("/proc/self/exe", ec);
    if (!ec)
    {
        const fs::path dir = exe.parent_path();
        candidates.push_back(dir / ".." / ".." / "i18n");                // gtk/build in the source tree
        candidates.push_back(dir / ".." / "share" / "snes9x" / "i18n"); // a relocated prefix, the AppImage
    }
    candidates.push_back(DATADIR "/i18n");
    for (const auto &dir : candidates)
    {
        if (HasCatalogs(dir))
        {
            const fs::path clean = fs::weakly_canonical(dir, ec);
            g_i18n_dir = ec ? dir.string() : clean.string();
            break;
        }
    }
}

// gettext's order: LANGUAGE (unless the locale is C), then the messages locale.
static std::vector<std::string> SystemLanguages()
{
    std::vector<std::string> list;
    const char *messages = setlocale(LC_MESSAGES, nullptr);
    if (!messages || !strcmp(messages, "C") || !strcmp(messages, "POSIX"))
        return list;
    if (const char *language = getenv("LANGUAGE"))
    {
        std::string s = language;
        for (size_t at = 0; at <= s.size();)
        {
            size_t end = std::min(s.find(':', at), s.size());
            if (end > at)
                list.push_back(s.substr(at, end - at));
            at = end + 1;
        }
    }
    list.push_back(messages);
    return list;
}

// he_IL.UTF-8@mod -> he_IL@mod, he@mod, he_IL, he.
static std::vector<std::string> CatalogNames(std::string locale)
{
    std::string modifier;
    size_t at = locale.find('@');
    if (at != std::string::npos)
    {
        modifier = locale.substr(at);
        locale.resize(at);
    }
    locale = locale.substr(0, locale.find('.'));
    const std::string language = locale.substr(0, locale.find('_'));
    std::vector<std::string> names;
    for (const std::string &name : { locale + modifier, language + modifier, locale, language })
        if (!name.empty() && std::find(names.begin(), names.end(), name) == names.end())
            names.push_back(name);
    return names;
}

void S9xApplyLanguage(const std::string &code)
{
    const std::vector<std::string> wanted = code.empty() ? SystemLanguages() : std::vector<std::string>{ code };
    for (const auto &locale : wanted)
    {
        for (const auto &name : CatalogNames(locale))
        {
            if (fs::exists(g_i18n_dir + "/" + name + ".po") && g_catalog.load(g_i18n_dir + "/" + name + ".po"))
            {
                g_language = name;
                break;
            }
        }
        if (!g_language.empty())
            break;
    }

    if (code.empty())
        return;
    // GTK's own strings (file chooser, stock buttons) still come from gettext.
    setenv("LANGUAGE", code.c_str(), 1);
    const char *messages = setlocale(LC_MESSAGES, nullptr);
    if (!messages || !strcmp(messages, "C") || !strcmp(messages, "POSIX"))
        setlocale(LC_MESSAGES, "C.UTF-8");
}

std::string S9xCurrentLanguage()
{
    return g_language;
}

std::vector<std::pair<std::string, std::string>> S9xAvailableLanguages()
{
    std::vector<std::pair<std::string, std::string>> list;
    std::error_code ec;
    for (fs::directory_iterator it(g_i18n_dir, ec), end; !ec && it != end; it.increment(ec))
    {
        if (it->path().extension() != ".po")
            continue;
        const std::string code = it->path().stem().string();
        const char *name = S9xLanguageAutonym(code.c_str());
        list.emplace_back(code, name ? name : code);
    }
    std::sort(list.begin(), list.end());
    list.insert(list.begin(), { "en", "English" });
    return list;
}

// One lookup per distinct request; plurals and contexts get their own keys.
template <typename Translate>
static const char *Lookup(const std::string &key, const char *english, Translate translate)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    auto it = g_lookups.find(key);
    if (it != g_lookups.end())
        return it->second ? it->second : english;
    std::string out;
    const char *result = translate(out) ? g_strings.insert(out).first->c_str() : nullptr;
    g_lookups.emplace(key, result);
    return result ? result : english;
}

const char *S9xTr(const char *english)
{
    if (!english || !*english || g_catalog.empty())
        return english;
    return Lookup(english, english, [&](std::string &out) {
        return g_catalog.translate(english, out, S9xI18nCatalog::Underscore);
    });
}

const char *S9xTrContext(const char *context, const char *english)
{
    if (!english || !*english || g_catalog.empty())
        return english;
    return Lookup(std::string(context) + '\x04' + english, english, [&](std::string &out) {
        return g_catalog.translate_context(context, english, out, S9xI18nCatalog::Underscore);
    });
}

const char *S9xTrPlural(const char *singular, const char *plural, unsigned long n)
{
    const char *english = n == 1 ? singular : plural;
    if (!singular || g_catalog.empty())
        return english;
    std::string out;
    if (!g_catalog.translate_plural(singular, plural, n, out, S9xI18nCatalog::Underscore))
        return english;
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_strings.insert(out).first->c_str();
}

static std::string XmlUnescape(const std::string &s)
{
    std::string out;
    for (size_t i = 0; i < s.size(); i++)
    {
        size_t semi = s[i] == '&' ? s.find(';', i) : std::string::npos;
        if (semi == std::string::npos || semi - i > 10)
        {
            out += s[i];
            continue;
        }
        const std::string entity = s.substr(i + 1, semi - i - 1);
        unsigned long code = 0;
        if (entity == "amp")
            code = '&';
        else if (entity == "lt")
            code = '<';
        else if (entity == "gt")
            code = '>';
        else if (entity == "quot")
            code = '"';
        else if (entity == "apos")
            code = '\'';
        else if (entity.size() > 1 && entity[0] == '#')
            code = entity[1] == 'x' ? strtoul(entity.c_str() + 2, nullptr, 16) : strtoul(entity.c_str() + 1, nullptr, 10);
        if (!code)
        {
            out += s[i];
            continue;
        }
        // UTF-8 for the code point.
        if (code < 0x80)
            out += (char)code;
        else if (code < 0x800)
            out += { (char)(0xC0 | (code >> 6)), (char)(0x80 | (code & 0x3F)) };
        else if (code < 0x10000)
            out += { (char)(0xE0 | (code >> 12)), (char)(0x80 | ((code >> 6) & 0x3F)), (char)(0x80 | (code & 0x3F)) };
        else
            out += { (char)(0xF0 | (code >> 18)), (char)(0x80 | ((code >> 12) & 0x3F)),
                     (char)(0x80 | ((code >> 6) & 0x3F)), (char)(0x80 | (code & 0x3F)) };
        i = semi;
    }
    return out;
}

static std::string XmlEscape(const std::string &s)
{
    std::string out;
    for (char c : s)
    {
        if (c == '&')
            out += "&amp;";
        else if (c == '<')
            out += "&lt;";
        else if (c == '>')
            out += "&gt;";
        else
            out += c;
    }
    return out;
}

// The tag without one attribute: ` name="..."`.
static void DropAttribute(std::string &tag, const char *name, std::string *value = nullptr)
{
    const std::string needle = std::string(" ") + name + "=\"";
    size_t at = tag.find(needle);
    if (at == std::string::npos)
        return;
    size_t end = tag.find('"', at + needle.size());
    if (end == std::string::npos)
        return;
    if (value)
        *value = XmlUnescape(tag.substr(at + needle.size(), end - at - needle.size()));
    tag.erase(at, end + 1 - at);
}

std::string S9xTranslateUi(const std::string &xml)
{
    if (g_catalog.empty())
        return xml;
    std::string out;
    out.reserve(xml.size() + xml.size() / 4);
    size_t pos = 0;
    for (;;)
    {
        size_t mark = xml.find(" translatable=\"yes\"", pos);
        if (mark == std::string::npos)
            break;
        size_t open = xml.rfind('<', mark), close = xml.find('>', mark);
        if (open == std::string::npos || open < pos || close == std::string::npos || xml[close - 1] == '/')
        {
            out.append(xml, pos, mark + 1 - pos);
            pos = mark + 1;
            continue;
        }
        size_t end = xml.find('<', close + 1);
        if (end == std::string::npos)
            break;
        std::string tag = xml.substr(open, close + 1 - open), context;
        DropAttribute(tag, "translatable");
        DropAttribute(tag, "context", &context);
        DropAttribute(tag, "comments");
        const std::string text = XmlUnescape(xml.substr(close + 1, end - close - 1));
        out.append(xml, pos, open - pos);
        out += tag;
        out += XmlEscape(context.empty() ? S9xTr(text.c_str()) : S9xTrContext(context.c_str(), text.c_str()));
        pos = end;
    }
    out.append(xml, pos, std::string::npos);
    return out;
}
