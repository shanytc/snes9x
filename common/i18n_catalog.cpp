/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "i18n_catalog.hpp"

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

namespace
{

const char kEllipsis[] = "\xE2\x80\xA6";
const char kFullwidthColon[] = "\xEF\xBC\x9A";

bool IsSpace(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

bool EndsWith(const std::string &s, const char *suffix)
{
    size_t n = strlen(suffix);
    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

void RTrim(std::string &s)
{
    while (!s.empty() && IsSpace(s.back()))
        s.pop_back();
}

std::string Trim(const std::string &s)
{
    size_t a = 0, b = s.size();
    while (a < b && IsSpace(s[a]))
        a++;
    while (b > a && IsSpace(s[b - 1]))
        b--;
    return s.substr(a, b - a);
}

// ASCII spaces plus the no-break and ideographic ones translations end with.
void RTrimText(std::string &s)
{
    for (;;)
    {
        RTrim(s);
        if (EndsWith(s, "\xC2\xA0"))
            s.resize(s.size() - 2);
        else if (EndsWith(s, "\xE2\x80\xAF") || EndsWith(s, "\xE3\x80\x80"))
            s.resize(s.size() - 3);
        else
            return;
    }
}

bool EndsWithColon(std::string s)
{
    RTrimText(s);
    return EndsWith(s, ":") || EndsWith(s, kFullwidthColon);
}

void StripColon(std::string &s)
{
    RTrimText(s);
    if (EndsWith(s, ":"))
        s.pop_back();
    else if (EndsWith(s, kFullwidthColon))
        s.resize(s.size() - 3);
    RTrimText(s);
}

// Placeholders: Qt's %1, printf's %s/%.1f, fmt's {} / {0:x}.
enum Style { None, Qt, Printf, Fmt };

struct Token
{
    size_t pos, len;
    int arg;
};

size_t PrintfLength(const std::string &s, size_t i)
{
    size_t j = i + 1, n = s.size();
    while (j < n && s[j] && strchr("-+#0", s[j]))
        j++;
    if (j < n && s[j] == '*')
        j++;
    else
        while (j < n && s[j] >= '0' && s[j] <= '9')
            j++;
    if (j < n && s[j] == '.')
    {
        j++;
        if (j < n && s[j] == '*')
            j++;
        else
            while (j < n && s[j] >= '0' && s[j] <= '9')
                j++;
    }
    if (s.compare(j, 2, "hh") == 0 || s.compare(j, 2, "ll") == 0)
        j += 2;
    else if (j < n && s[j] && strchr("hlzjtL", s[j]))
        j++;
    if (j < n && s[j] && strchr("diouxXeEfFgGaAcsSp", s[j]))
        return j + 1 - i;
    return 0;
}

size_t FmtLength(const std::string &s, size_t i, int &arg)
{
    size_t j = i + 1, n = s.size();
    arg = -1;
    if (j < n && s[j] >= '0' && s[j] <= '9')
    {
        arg = 0;
        while (j < n && s[j] >= '0' && s[j] <= '9')
            arg = arg * 10 + (s[j++] - '0');
    }
    if (j < n && s[j] == ':')
        while (j < n && s[j] != '{' && s[j] != '}')
            j++;
    if (j < n && s[j] == '}')
        return j + 1 - i;
    return 0;
}

Style DetectStyle(const std::string &s)
{
    bool printf_token = false, digit_token = false, fmt_token = false;
    for (size_t i = 0; i < s.size(); i++)
    {
        if (s[i] == '%')
        {
            if (i + 1 < s.size() && s[i + 1] == '%')
            {
                i++;
                continue;
            }
            // %1 is Qt's, or a printf width: printf only if the rest says so.
            if (i + 1 < s.size() && s[i + 1] >= '1' && s[i + 1] <= '9')
                digit_token = true;
            else if (PrintfLength(s, i))
                printf_token = true;
        }
        else if (s[i] == '{' || s[i] == '}')
        {
            int arg;
            if (i + 1 < s.size() && s[i + 1] == s[i])
                i++;
            else if (s[i] == '{' && FmtLength(s, i, arg))
                fmt_token = true;
        }
    }
    if (printf_token)
        return Printf;
    if (digit_token)
        return Qt;
    return fmt_token ? Fmt : None;
}

std::vector<Token> Tokenize(const std::string &s, Style style)
{
    std::vector<Token> out;
    int next = 0;
    for (size_t i = 0; i < s.size(); i++)
    {
        if (style == Fmt && (s[i] == '{' || s[i] == '}'))
        {
            int arg;
            size_t len;
            if (i + 1 < s.size() && s[i + 1] == s[i])
                i++;
            else if (s[i] == '{' && (len = FmtLength(s, i, arg)))
            {
                out.push_back({ i, len, arg >= 0 ? arg : next++ });
                i += len - 1;
            }
        }
        else if ((style == Qt || style == Printf) && s[i] == '%')
        {
            if (i + 1 < s.size() && s[i + 1] == '%')
            {
                i++;
                continue;
            }
            if (style == Qt)
            {
                size_t j = i + 1;
                if (j < s.size() && s[j] == 'L')
                    j++;
                if (j < s.size() && s[j] >= '1' && s[j] <= '9')
                {
                    out.push_back({ i, j + 1 - i, s[j] - '1' });
                    i = j;
                }
            }
            else if (size_t len = PrintfLength(s, i))
            {
                out.push_back({ i, len, next++ });
                i += len - 1;
            }
        }
    }
    return out;
}

// Literal text between placeholders, from one style's escapes to another's.
std::string Unescape(const std::string &s, Style style)
{
    std::string out;
    for (size_t i = 0; i < s.size(); i++)
    {
        out += s[i];
        if (i + 1 < s.size() && s[i + 1] == s[i] &&
            ((style == Printf && s[i] == '%') || (style == Fmt && (s[i] == '{' || s[i] == '}'))))
            i++;
    }
    return out;
}

std::string Escape(const std::string &s, Style style)
{
    std::string out;
    for (char c : s)
    {
        out += c;
        if ((style == Printf && c == '%') || (style == Fmt && (c == '{' || c == '}')))
            out += c;
    }
    return out;
}

std::string StripUnderscoreMnemonics(const std::string &s)
{
    std::string out;
    for (size_t i = 0; i < s.size(); i++)
    {
        if (s[i] != '_' || i + 1 == s.size())
            out += s[i];
        else if (s[i + 1] == '_')
            out += s[i++];
    }
    return out;
}

// Splits a source string into outer spaces, its key, ellipsis and accelerator.
struct Parts
{
    std::string lead, key, ell, trail, tail;
};

Parts Split(const std::string &source, S9xI18nCatalog::Mnemonics m)
{
    Parts p;
    std::string head = source;
    size_t tp = source.find('\t');
    if (tp != std::string::npos)
    {
        p.tail = source.substr(tp);
        head = source.substr(0, tp);
    }
    size_t a = 0, b = head.size();
    while (a < b && IsSpace(head[a]))
        a++;
    while (b > a && IsSpace(head[b - 1]))
        b--;
    p.lead = head.substr(0, a);
    p.trail = head.substr(b);
    head = head.substr(a, b - a);

    if (EndsWith(head, kEllipsis))
    {
        p.ell = kEllipsis;
        head.resize(head.size() - 3);
    }
    else
    {
        size_t e = head.size(), dots = 0;
        while (e > 0 && head[e - 1] == '.')
        {
            e--;
            dots++;
        }
        if (dots >= 3)
        {
            p.ell = head.substr(e);
            head.resize(e);
        }
    }
    p.key = S9xI18n::NormalizeKey(m == S9xI18nCatalog::Underscore ? S9xI18n::GtkToAmpersand(head) : head);
    return p;
}

// Whether s[b, e) (UTF-8) holds Hebrew, Arabic or another RTL script.
bool HasRtl(const std::string &s, size_t b, size_t e)
{
    for (size_t i = b; i < e;)
    {
        unsigned char c = s[i];
        unsigned cp = c;
        int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
        if (n > 1 && i + n <= e)
        {
            cp = c & (0x7F >> n);
            for (int k = 1; k < n; k++)
                cp = (cp << 6) | (s[i + k] & 0x3F);
        }
        if ((cp >= 0x0590 && cp <= 0x08FF) || (cp >= 0xFB1D && cp <= 0xFDFF) || (cp >= 0xFE70 && cp <= 0xFEFF))
            return true;
        i += n;
    }
    return false;
}

// RLE..PDF around each line with RTL text: win32 controls lay text out left to right,
// and Qt/GTK take a line's direction from its first letter, so "SNES ..." would read LTR.
std::string EmbedRtlLines(const std::string &s)
{
    static const std::string rle = "\xE2\x80\xAB", pdf = "\xE2\x80\xAC";
    std::string out;
    size_t b = 0;
    for (;;)
    {
        size_t e = s.find_first_of("\r\n", b);
        if (e == std::string::npos)
            e = s.size();
        if (HasRtl(s, b, e))
            out += rle + s.substr(b, e - b) + pdf;
        else
            out += s.substr(b, e - b);
        if (e == s.size())
            return out;
        out += s[e];   // a line break ends an embedding, so each line gets its own
        b = e + 1;
    }
}

// The accelerator after a tab stays outside the embedding. File-dialog filters stay
// as they are: Qt reads the "(*.ext)" patterns from the end of the string.
std::string EmbedRtl(const std::string &s)
{
    if (s.find("(*") != std::string::npos)
        return s;
    size_t tab = s.find('\t');
    return tab == std::string::npos ? EmbedRtlLines(s) : EmbedRtlLines(s.substr(0, tab)) + s.substr(tab);
}

std::string Assemble(const Parts &p, const std::string &translation)
{
    return EmbedRtl(p.lead + translation + p.ell + p.trail + p.tail);
}

// A Plural-Forms expression (C syntax over n) evaluated for one n.
struct PluralEval
{
    const char *p;
    unsigned long n;

    void skip()
    {
        while (*p == ' ' || *p == '\t')
            p++;
    }
    bool eat(const char *op)
    {
        skip();
        size_t len = strlen(op);
        if (strncmp(p, op, len))
            return false;
        // "<" must not take "<=", "!" not "!=".
        if (len == 1 && (*op == '<' || *op == '>' || *op == '!') && p[1] == '=')
            return false;
        p += len;
        return true;
    }
    unsigned long primary()
    {
        skip();
        if (eat("("))
        {
            unsigned long v = ternary();
            eat(")");
            return v;
        }
        if (*p == 'n')
        {
            p++;
            return n;
        }
        char *end;
        unsigned long v = strtoul(p, &end, 10);
        p = end;
        return v;
    }
    unsigned long unary()
    {
        if (eat("!"))
            return !unary();
        return primary();
    }
    unsigned long mul()
    {
        unsigned long v = unary();
        for (;;)
        {
            if (eat("*"))
                v *= unary();
            else if (eat("/"))
            {
                unsigned long d = unary();
                v = d ? v / d : 0;
            }
            else if (eat("%"))
            {
                unsigned long d = unary();
                v = d ? v % d : 0;
            }
            else
                return v;
        }
    }
    unsigned long add()
    {
        unsigned long v = mul();
        for (;;)
        {
            if (eat("+"))
                v += mul();
            else if (eat("-"))
                v -= mul();
            else
                return v;
        }
    }
    unsigned long rel()
    {
        unsigned long v = add();
        for (;;)
        {
            if (eat("<="))
                v = v <= add();
            else if (eat(">="))
                v = v >= add();
            else if (eat("<"))
                v = v < add();
            else if (eat(">"))
                v = v > add();
            else
                return v;
        }
    }
    unsigned long eq()
    {
        unsigned long v = rel();
        for (;;)
        {
            if (eat("=="))
                v = v == rel();
            else if (eat("!="))
                v = v != rel();
            else
                return v;
        }
    }
    unsigned long land()
    {
        unsigned long v = eq();
        while (eat("&&"))
        {
            unsigned long r = eq();
            v = v && r;
        }
        return v;
    }
    unsigned long lor()
    {
        unsigned long v = land();
        while (eat("||"))
        {
            unsigned long r = land();
            v = v || r;
        }
        return v;
    }
    unsigned long ternary()
    {
        unsigned long c = lor();
        if (!eat("?"))
            return c;
        unsigned long a = ternary();
        eat(":");
        unsigned long b = ternary();
        return c ? a : b;
    }
};

std::string PoUnescape(const std::string &line)
{
    size_t a = line.find('"'), b = line.rfind('"');
    if (a == std::string::npos || b <= a)
        return std::string();
    std::string out;
    for (size_t i = a + 1; i < b; i++)
    {
        if (line[i] == '\\' && i + 1 < b)
        {
            char c = line[++i];
            out += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c;
        }
        else
            out += line[i];
    }
    return out;
}

} // namespace

namespace S9xI18n
{

std::string NormalizeKey(const std::string &text)
{
    std::string head = text.substr(0, text.find('\t'));
    RTrim(head);
    if (EndsWith(head, kEllipsis))
        head.resize(head.size() - 3);
    else
    {
        size_t e = head.size(), dots = 0;
        while (e > 0 && head[e - 1] == '.')
        {
            e--;
            dots++;
        }
        if (dots >= 3)
            head.resize(e);
    }
    std::string key;
    for (size_t i = 0; i < head.size(); i++)
    {
        if (head[i] != '&')
            key += head[i];
        else if (i + 1 < head.size() && head[i + 1] == '&')
            key += head[i++];
    }
    return Trim(key);
}

std::string GtkToAmpersand(const std::string &text)
{
    std::string out;
    for (size_t i = 0; i < text.size(); i++)
    {
        char c = text[i];
        if (c == '&')
            out += "&&";
        else if (c != '_' || i + 1 == text.size())
            out += c;
        else if (text[i + 1] == '_')
            out += text[i++];
        else
            out += '&';
    }
    return out;
}

std::string FoldKey(const std::string &key)
{
    std::string k = StripUnderscoreMnemonics(NormalizeKey(key));
    RTrim(k);
    while (!k.empty() && k.back() == ':')
        k.pop_back();
    RTrim(k);

    Style style = DetectStyle(k);
    std::string out;
    size_t at = 0;
    for (const Token &t : Tokenize(k, style))
    {
        out += Unescape(k.substr(at, t.pos - at), style) + '\x01';
        at = t.pos + t.len;
    }
    out += Unescape(k.substr(at), style);
    // Title vs sentence case folds; the first letter's case and ALL CAPS
    // (frames/Frames, UP/Up) keep strings apart.
    int lower = 0, upper = 0;
    for (char c : out)
    {
        lower += c >= 'a' && c <= 'z';
        upper += c >= 'A' && c <= 'Z';
    }
    if (lower || upper < 2)
    {
        bool first = true;
        for (char &c : out)
        {
            bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
            if (letter && !first && c <= 'Z')
                c += 'a' - 'A';
            first = first && !letter;
        }
    }
    return out;
}

bool AdaptTranslation(const std::string &source_key, const std::string &entry_id,
                      const std::string &translation, std::string &out)
{
    std::string t = translation;
    bool source_colon = EndsWithColon(source_key), entry_colon = EndsWithColon(entry_id);
    if (entry_colon && !source_colon)
        StripColon(t);
    else if (source_colon && !entry_colon && !EndsWithColon(t))
        t += ':';

    Style ss = DetectStyle(source_key), es = DetectStyle(entry_id);
    std::vector<Token> src = Tokenize(source_key, ss), ent = Tokenize(entry_id, es);
    if (src.size() != ent.size())
        return false;
    bool same = ss == es;
    for (size_t j = 0; same && j < src.size(); j++)
        same = source_key.compare(src[j].pos, src[j].len, entry_id, ent[j].pos, ent[j].len) == 0;
    if (same)
    {
        out = t;
        return true;
    }

    // The entry's argument at each position is the source's at that position.
    std::vector<int> to_source(32, -1);
    for (size_t j = 0; j < ent.size(); j++)
    {
        if (ent[j].arg < 0 || ent[j].arg >= 32 || to_source[ent[j].arg] >= 0)
            return false;
        to_source[ent[j].arg] = src[j].arg;
    }
    std::vector<Token> tr = Tokenize(t, es);
    if (tr.size() != src.size())
        return false;
    std::string res;
    size_t at = 0;
    for (size_t k = 0; k < tr.size(); k++)
    {
        int a = tr[k].arg >= 0 && tr[k].arg < 32 ? to_source[tr[k].arg] : -1;
        if (a < 0)
            return false;
        res += Escape(Unescape(t.substr(at, tr[k].pos - at), es), ss);
        if (ss == Qt)
            res += "%" + std::to_string(a + 1);
        else if (ss == Fmt)
        {
            // Numbered, so the translation may reorder: {:.1f} -> {1:.1f}.
            std::string spec;
            for (const Token &s : src)
                if (s.arg == a)
                {
                    std::string text = source_key.substr(s.pos, s.len);
                    size_t colon = text.find(':');
                    if (colon != std::string::npos)
                        spec = text.substr(colon, text.size() - 1 - colon);
                }
            res += "{" + std::to_string(a) + spec + "}";
        }
        else if (a == src[k].arg)   // printf takes its arguments in order
            res += source_key.substr(src[k].pos, src[k].len);
        else
            return false;
        at = tr[k].pos + tr[k].len;
    }
    res += Escape(Unescape(t.substr(at), es), ss);
    out = res;
    return true;
}

} // namespace S9xI18n

void S9xI18nCatalog::clear()
{
    exact.clear();
    folded.clear();
    plurals.clear();
    ids.clear();
    plural_forms = "n != 1";
}

bool S9xI18nCatalog::load(const std::string &path)
{
    clear();
    std::ifstream f(path.c_str(), std::ios::binary);   // win32 maps ifstream to a char*/wchar_t* one
    if (!f)
        return false;
    std::stringstream data;
    data << f.rdbuf();
    return load_data(data.str());
}

bool S9xI18nCatalog::load_data(const std::string &data)
{
    clear();
    std::istringstream text(data);

    std::string ctx, id, plural;
    std::vector<std::string> strs;
    std::string *field = nullptr;
    bool has_ctx = false, is_plural = false, fuzzy = false, seen_str = false;

    auto flush = [&]() {
        if (id.empty() && !has_ctx)
        {
            // The header: Plural-Forms: nplurals=2; plural=(n != 1);
            size_t at = strs.empty() ? std::string::npos : strs[0].find("plural=");
            if (at != std::string::npos)
                plural_forms = strs[0].substr(at + 7, strs[0].find(';', at) - at - 7);
        }
        else if (!id.empty())
        {
            const std::string key = has_ctx ? ctx + '\x04' + id : id;
            ids.insert(key);
            if (!has_ctx && !is_plural)
                ids.insert(S9xI18n::FoldKey(id));
            if (!fuzzy && is_plural)
            {
                bool any = false;
                for (auto &s : strs)
                    any |= !s.empty();
                if (any)
                    plurals.emplace(S9xI18n::NormalizeKey(id), strs);
            }
            else if (!fuzzy && !strs.empty() && !strs[0].empty())
            {
                exact.emplace(key, strs[0]);
                if (!has_ctx)
                    folded.emplace(S9xI18n::FoldKey(id), Entry{ id, strs[0] });
            }
        }
        ctx.clear();
        id.clear();
        plural.clear();
        strs.clear();
        field = nullptr;
        has_ctx = is_plural = fuzzy = seen_str = false;
    };

    std::string raw;
    bool first = true;
    while (std::getline(text, raw))
    {
        if (first && raw.compare(0, 3, "\xEF\xBB\xBF") == 0)
            raw.erase(0, 3);
        first = false;
        std::string t = Trim(raw);
        if (t.empty())
        {
            flush();
            continue;
        }
        bool starts_entry = t[0] == '#' || t.compare(0, 8, "msgctxt ") == 0 ||
                            (t.compare(0, 6, "msgid ") == 0);
        if (seen_str && starts_entry)
            flush();
        if (t[0] == '#')
        {
            if (t.compare(0, 2, "#,") == 0 && t.find("fuzzy") != std::string::npos)
                fuzzy = true;
            continue;
        }
        if (t.compare(0, 8, "msgctxt ") == 0)
        {
            has_ctx = true;
            ctx = PoUnescape(t);
            field = &ctx;
        }
        else if (t.compare(0, 13, "msgid_plural ") == 0)
        {
            is_plural = true;
            plural = PoUnescape(t);
            field = &plural;
        }
        else if (t.compare(0, 6, "msgid ") == 0)
        {
            id = PoUnescape(t);
            field = &id;
        }
        else if (t.compare(0, 6, "msgstr") == 0)
        {
            size_t index = 0;
            if (t.size() > 6 && t[6] == '[')
            {
                is_plural = true;
                index = strtoul(t.c_str() + 7, nullptr, 10);
            }
            if (index < 16)
            {
                if (strs.size() <= index)
                    strs.resize(index + 1);
                strs[index] = PoUnescape(t);
                field = &strs[index];
            }
            else
                field = nullptr;
            seen_str = true;
        }
        else if (t[0] == '"' && field)
            *field += PoUnescape(t);
    }
    flush();
    return !empty();
}

bool S9xI18nCatalog::lookup_key(const std::string &key, std::string &out) const
{
    if (key.empty())
        return false;
    auto it = exact.find(key);
    if (it != exact.end())
    {
        out = it->second;
        return true;
    }
    auto f = folded.find(S9xI18n::FoldKey(key));
    return f != folded.end() && S9xI18n::AdaptTranslation(key, f->second.id, f->second.str, out);
}

bool S9xI18nCatalog::translate(const std::string &source, std::string &out, Mnemonics m) const
{
    Parts p = Split(source, m);
    std::string t;
    if (!lookup_key(p.key, t))
        return false;
    out = Assemble(p, t);
    return true;
}

bool S9xI18nCatalog::translate_context(const std::string &context, const std::string &source,
                                       std::string &out, Mnemonics m) const
{
    Parts p = Split(source, m);
    auto it = exact.find(context + '\x04' + p.key);
    std::string t;
    if (it != exact.end())
        t = it->second;
    else if (!lookup_key(p.key, t))
        return false;
    out = Assemble(p, t);
    return true;
}

bool S9xI18nCatalog::translate_plural(const std::string &singular, const std::string &plural,
                                      unsigned long n, std::string &out, Mnemonics m) const
{
    Parts p = Split(singular, m);
    auto it = plurals.find(p.key);
    if (it != plurals.end())
    {
        PluralEval eval{ plural_forms.c_str(), n };
        unsigned long index = eval.ternary();
        if (index < it->second.size() && !it->second[index].empty())
        {
            out = Assemble(p, it->second[index]);
            return true;
        }
    }
    return translate(n == 1 ? singular : plural, out, m);
}

bool S9xI18nCatalog::knows(const std::string &source, Mnemonics m) const
{
    Parts p = Split(source, m);
    return !p.key.empty() && (ids.count(p.key) || ids.count(S9xI18n::FoldKey(p.key)));
}
