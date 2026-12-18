/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#pragma once
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// The key rule win32, Qt, GTK and i18n/extract_strings.py share (UTF-8).
namespace S9xI18n
{
// Drops a tab accelerator, a trailing ellipsis and & mnemonics ("&&" is a literal &).
std::string NormalizeKey(const std::string &text);
// GTK mnemonics in win32 syntax: "_X" -> "&X", "__" -> "_", "&" -> "&&".
std::string GtkToAmpersand(const std::string &text);
// One string in looser terms: case past the first letter (unless ALL CAPS), a
// trailing colon, _ mnemonics and the placeholder style (%1, %s, {}) don't count.
std::string FoldKey(const std::string &key);
// A translation of the catalog string `entry_id` fitted to `source_key`, which
// folds the same: colon and placeholders follow the source. False if it can't.
bool AdaptTranslation(const std::string &source_key, const std::string &entry_id,
                      const std::string &translation, std::string &out);
} // namespace S9xI18n

// One i18n/<code>.po. Lookups go by exact key, then by FoldKey.
class S9xI18nCatalog
{
  public:
    enum Mnemonics { Ampersand, Underscore }; // win32/Qt, GTK

    bool load(const std::string &path);
    // The .po text itself, for callers that read the file their own way.
    bool load_data(const std::string &text);
    void clear();
    bool empty() const { return exact.empty() && plurals.empty(); }

    // The translation of `source`, its ellipsis, accelerator and outer spaces kept.
    bool translate(const std::string &source, std::string &out, Mnemonics m = Ampersand) const;
    bool translate_context(const std::string &context, const std::string &source,
                           std::string &out, Mnemonics m = Ampersand) const;
    bool translate_plural(const std::string &singular, const std::string &plural,
                          unsigned long n, std::string &out, Mnemonics m = Ampersand) const;
    // Whether `source` is a catalog string, translated or not.
    bool knows(const std::string &source, Mnemonics m = Ampersand) const;

  private:
    struct Entry
    {
        std::string id, str;
    };
    bool lookup_key(const std::string &key, std::string &out) const;

    std::unordered_map<std::string, std::string> exact;         // msgid (with msgctxt) -> msgstr
    std::unordered_map<std::string, Entry> folded;              // FoldKey -> first translated entry
    std::unordered_map<std::string, std::vector<std::string>> plurals;
    std::unordered_set<std::string> ids;                        // every msgid and its FoldKey
    std::string plural_forms = "n != 1";
};
