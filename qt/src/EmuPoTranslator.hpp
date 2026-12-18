#pragma once
#include <QTranslator>
#include <QString>
#include <vector>

#include "common/i18n_catalog.hpp"

struct EmuLanguageInfo
{
    QString code;
    QString name;
};

class EmuPoTranslator : public QTranslator
{
  public:
    bool loadLanguage(const QString &code);
    QString translate(const char *context, const char *sourceText,
                      const char *disambiguation = nullptr, int n = -1) const override;
    bool isEmpty() const override;
    // Hebrew, Arabic and Persian lay out right to left (win32's list).
    bool isRightToLeft() const { return rtl; }
    static bool isRightToLeftLanguage(const QString &code);

    static QString i18nDir();
    static std::vector<EmuLanguageInfo> availableLanguages();
    static QString autonymFor(const QString &code);

  private:
    S9xI18nCatalog catalog;
    bool rtl = false;
};
