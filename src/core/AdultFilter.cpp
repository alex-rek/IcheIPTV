// SPDX-License-Identifier: GPL-3.0-or-later
#include "AdultFilter.h"

#include <QRegularExpression>

bool looksAdult(const Channel &channel)
{
    constexpr auto options = QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption;
    // "Adult Swim" is a cartoon channel.
    static const QRegularExpression words(
        QStringLiteral("(?<!\\d)18\\s*\\+|\\+\\s*18(?!\\d)|\\bxxx\\b|\\badults?\\b(?!\\s*swim)|эроти[кч]|\\bпорно|\\bporn|"
                       "для взрослых|\\bnsfw\\b|\\berotic"),
        options);
    static const QRegularExpression brands(
        QStringLiteral("\\bplayboy\\b|\\bbrazzers\\b|\\bhustler\\b|\\bpenthouse\\b|\\bdorcel\\b|\\bredlight\\b|русская ночь"), options);
    return words.match(channel.group).hasMatch() || words.match(channel.name).hasMatch()
        || brands.match(channel.name).hasMatch() || channel.url.contains(QLatin1String("adultiptv."), Qt::CaseInsensitive);
}
