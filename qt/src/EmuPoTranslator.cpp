#include "EmuPoTranslator.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <cstring>

#include "common/language_names.hpp"

QString EmuPoTranslator::autonymFor(const QString &code)
{
    if (const char *name = S9xLanguageAutonym(code.toUtf8().constData()))
        return QString::fromUtf8(name);
    return code;
}

// The catalogs: beside the exe, in the repo's i18n/ from a build folder
// (qt/build), or where make install puts them (<prefix>/share/snes9x/i18n).
QString EmuPoTranslator::i18nDir()
{
    QString base = QCoreApplication::applicationDirPath();
    const char *cands[] = {"/i18n", "/../i18n", "/../../i18n", "/../share/snes9x/i18n", "/../Resources/i18n"};
    for (const char *c : cands)
    {
        QDir dir(base + QString::fromLatin1(c));
        if (dir.exists() && !dir.entryList(QStringList() << QStringLiteral("*.po"), QDir::Files).isEmpty())
            return dir.absolutePath();
    }
    return base + QStringLiteral("/i18n");
}

std::vector<EmuLanguageInfo> EmuPoTranslator::availableLanguages()
{
    std::vector<EmuLanguageInfo> list;
    list.push_back({QString(), QStringLiteral("English")});

    QDir dir(i18nDir());
    const QStringList files =
        dir.entryList(QStringList() << QStringLiteral("*.po"), QDir::Files, QDir::Name);
    for (const QString &f : files)
    {
        QString code = f.left(f.size() - 3);
        if (code.isEmpty())
            continue;
        list.push_back({code, autonymFor(code)});
    }
    return list;
}

bool EmuPoTranslator::isRightToLeftLanguage(const QString &code)
{
    return S9xLanguageIsRightToLeft(code.toUtf8().constData());
}

bool EmuPoTranslator::loadLanguage(const QString &code)
{
    catalog.clear();
    rtl = false;
    if (code.isEmpty())
        return false;

    QFile f(i18nDir() + QStringLiteral("/") + code + QStringLiteral(".po"));
    if (!f.open(QIODevice::ReadOnly) || !catalog.load_data(f.readAll().toStdString()))
        return false;
    rtl = isRightToLeftLanguage(code);
    return true;
}

bool EmuPoTranslator::isEmpty() const
{
    return catalog.empty();
}

QString EmuPoTranslator::translate(const char *, const char *sourceText,
                                   const char *, int) const
{
    if (catalog.empty() || sourceText == nullptr || sourceText[0] == '\0')
        return QString();

    // What Qt asks a translation for its layout direction.
    if (!strcmp(sourceText, "QT_LAYOUT_DIRECTION"))
        return rtl ? QStringLiteral("RTL") : QStringLiteral("LTR");

    std::string out;
    if (!catalog.translate(sourceText, out))
        return QString();
    return QString::fromStdString(out);
}
