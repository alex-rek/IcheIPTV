// SPDX-License-Identifier: GPL-3.0-or-later
#include "SentenceBuilder.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <utility>

namespace {

constexpr int EndedPause = 700;    // the last word may still be growing: "3." -> "3.5"
constexpr int UnendedPause = 2500;
constexpr int MaxWords = 32;
constexpr int MaxWordsInHurry = 20;
constexpr int EnoughWords = 9; // in a hurry

bool endsSentence(const QString &word)
{
    static const QSet<QString> abbreviations{QStringLiteral("MR."), QStringLiteral("MRS."), QStringLiteral("MS."), QStringLiteral("DR."),
        QStringLiteral("ST."), QStringLiteral("VS."), QStringLiteral("NO."), QStringLiteral("GEN."), QStringLiteral("SEN."),
        QStringLiteral("REP."), QStringLiteral("GOV."), QStringLiteral("LT."), QStringLiteral("SGT."), QStringLiteral("JR.")};
    QString w = word;
    while (!w.isEmpty() && (w.back() == u'"' || w.back() == u'\u201D' || w.back() == u')' || w.back() == u'\''))
        w.chop(1);
    if (w.isEmpty())
        return false;
    if (w.back() == u'?' || w.back() == u'!' || w.back() == u'\u2026')
        return true;
    if (w.back() != u'.')
        return false;
    static const QRegularExpression initials(QStringLiteral("^(\\p{L}\\.)+$")); // U.S., J.
    return !abbreviations.contains(w.toUpper()) && !initials.match(w).hasMatch();
}

bool canCut(const QString &last, const QString &next)
{
    static const QSet<QString> conjunctions{QStringLiteral("and"), QStringLiteral("but"), QStringLiteral("so"), QStringLiteral("because"),
        QStringLiteral("which"), QStringLiteral("when"), QStringLiteral("while"), QStringLiteral("where"), QStringLiteral("if")};
    return last.endsWith(u',') || last.endsWith(u';') || last.endsWith(u':') || conjunctions.contains(next.toLower());
}

bool isCommonEnglish(const QString &word)
{
    static const QSet<QString> common = [] {
        const QStringList list = QStringLiteral("the a an and or but of to in on at for with from by is are was were be been it its it's "
            "this that that's these those i i'm i've you you're he she we we're they they're his her our your my their what who when "
            "where how why not don't can will would could should have has had do does did as if so all just about there here now "
            "up out more one some get got go going know think like").split(u' ');
        return QSet<QString>(list.cbegin(), list.cend());
    }();
    QString w = word.toLower();
    while (!w.isEmpty() && w.back().isPunct())
        w.chop(1);
    return common.contains(w);
}

// How many words at the start of "now" are the last words of "before"? The very last one may have grown.
qsizetype overlap(const QStringList &before, const QStringList &now)
{
    for (qsizetype n = std::min(before.size(), now.size()); n > 0; --n) {
        const qsizetype from = before.size() - n;
        if (std::equal(now.cbegin(), now.cbegin() + n - 1, before.cbegin() + from) && now[n - 1].startsWith(before.back()))
            return n;
    }
    return 0;
}

} // namespace

QList<SentenceBuilder::Sentence> SentenceBuilder::add(const QString &screen, qint64 now, bool hurry)
{
    QList<Sentence> out = idle(now);
    static const QRegularExpression spaces(QStringLiteral("\\s+"));
    static const QRegularExpression sounds(QStringLiteral("\\[[^\\]]*\\]|\\([A-Z ]+\\)|[\\x{266A}\\x{266B}#*]")); // [MUSIC PLAYING], notes
    QString text = screen;
    text.remove(sounds);
    text.replace(QLatin1String(">>"), QLatin1String(" >> "));
    const QStringList words = text.split(spaces, Qt::SkipEmptyParts);
    if (words.isEmpty()) // the screen is cleared for a moment between two captions as well
        return out;
    const qsizetype known = overlap(m_shown, words);
    if (known > 0 && words[known - 1] != m_shown.back()) {
        if (!m_words.isEmpty())
            m_words.back() = words[known - 1];
        m_changed = now;
    }
    for (qsizetype i = known; i < words.size(); ++i) {
        const QString &word = words[i];
        if (!m_words.isEmpty() && (word.startsWith(u'>') || endsSentence(m_words.back())
                                 || m_words.size() >= (hurry ? MaxWordsInHurry : MaxWords)
                                 || (hurry && m_words.size() >= EnoughWords && canCut(m_words.back(), word))))
            finish(out);
        if (word.startsWith(u'>')) {
            m_speaker = true;
        } else {
            if (m_words.isEmpty())
                m_start = now;
            m_words.append(word);
        }
        m_changed = now;
    }
    m_shown = words;
    return out;
}

QList<SentenceBuilder::Sentence> SentenceBuilder::idle(qint64 now)
{
    QList<Sentence> out;
    if (!m_words.isEmpty() && now - m_changed >= (endsSentence(m_words.back()) ? EndedPause : UnendedPause))
        finish(out);
    return out;
}

void SentenceBuilder::finish(QList<Sentence> &out)
{
    const QStringList words = std::exchange(m_words, {});
    Sentence s;
    s.speaker = std::exchange(m_speaker, false);
    s.start = m_start;
    const QString text = words.join(u' ');
    if (std::none_of(text.cbegin(), text.cend(), [](QChar c) { return c.isLetterOrNumber(); }))
        return;
    for (const QString &word : words)
        m_common.append(isCommonEnglish(word));
    if (m_common.size() > 60)
        m_common.remove(0, m_common.size() - 60);
    // English text consists of these words by a third or more, other languages hardly have them.
    s.english = m_common.size() < 10 || m_common.count(true) * 100 / m_common.size() >= 14;
    s.text = sentenceCase(text);
    out.append(s);
}

void SentenceBuilder::clear()
{
    *this = SentenceBuilder();
}

QString sentenceCase(const QString &text)
{
    int upper = 0, letters = 0;
    for (const QChar c : text) {
        letters += c.isLetter();
        upper += c.isUpper();
    }
    if (letters < 2 || upper * 10 < letters * 7)
        return text;

    // Words that need a capital or the translator takes them for something else ("let's go to matt").
    // Names that are ordinary words too (Will, Mark, Grant, Rose) are left out on purpose.
    static const QHash<QString, QString> names = [] {
        const QString list = QStringLiteral(
            "I|I'm|I've|I'll|I'd|Monday|Tuesday|Wednesday|Thursday|Friday|Saturday|Sunday|January|February|April|June|July|"
            "September|October|November|December|Christmas|Halloween|Easter|Thanksgiving|Hanukkah|"
            "America|American|Americans|English|British|French|German|Spanish|Mexican|Canadian|Russian|Ukrainian|Chinese|Japanese|"
            "Israeli|Iranian|Palestinian|Indian|Italian|European|Asian|African|Christian|Jewish|Muslim|Catholic|Republican|Republicans|"
            "Democrat|Democrats|Democratic|Congress|Senate|Pentagon|NATO|FBI|CIA|NASA|CBS|NBC|ABC|CNN|BBC|NFL|NBA|NHL|MLB|TV|DNA|GOP|"
            "USA|UK|EU|UN|CEO|AI|DMV|PG&E|BART|CHP|LAPD|"
            "California|Californians|Nevada|Oregon|Washington|Arizona|Texas|Florida|Alaska|Hawaii|Colorado|Utah|Idaho|Montana|Kansas|"
            "Missouri|Iowa|Illinois|Indiana|Ohio|Michigan|Minnesota|Wisconsin|Kentucky|Tennessee|Alabama|Mississippi|Louisiana|Arkansas|"
            "Oklahoma|Nebraska|Wyoming|Georgia|Virginia|Maryland|Delaware|Pennsylvania|Connecticut|Massachusetts|Vermont|Maine|"
            "Sacramento|Oakland|Berkeley|Fresno|Stockton|Modesto|Hollywood|Malibu|Chicago|Boston|Philadelphia|Seattle|Portland|Denver|"
            "Dallas|Houston|Austin|Atlanta|Miami|Detroit|Phoenix|Minneapolis|Baltimore|Pittsburgh|Cleveland|Cincinnati|Nashville|Memphis|"
            "Brooklyn|Manhattan|Galt|Roseville|Folsom|Rocklin|Natomas|Placerville|Vacaville|Vallejo|Fairfield|Hayward|Fremont|Antioch|"
            "Pleasanton|Livermore|Sunnyvale|Cupertino|Anaheim|Pasadena|Bakersfield|Tahoe|Napa|Sonoma|Yosemite|"
            "Canada|Mexico|Britain|England|Scotland|Ireland|France|Germany|Spain|Italy|Poland|Russia|Ukraine|Europe|Asia|Africa|"
            "Australia|Japan|Korea|India|Pakistan|Iran|Iraq|Israel|Gaza|Syria|Egypt|Afghanistan|Taiwan|Brazil|Venezuela|Cuba|"
            "London|Paris|Berlin|Moscow|Kyiv|Beijing|Tokyo|Rome|Jerusalem|"
            "Trump|Biden|Obama|Harris|Newsom|Putin|Zelenskyy|Netanyahu|Google|Facebook|YouTube|Instagram|TikTok|Netflix|Microsoft|"
            "Disney|Tesla|Uber|Costco|Walmart|Starbucks|Boeing|"
            "Raiders|Chargers|Seahawks|Broncos|Cowboys|Packers|Steelers|Niners|49ers|Warriors|Lakers|Clippers|Celtics|Dodgers|Padres|"
            "Yankees|Mets|Sharks|Arrowhead|"
            "James|John|Robert|Michael|David|William|Richard|Joseph|Thomas|Charles|Christopher|Daniel|Matthew|Matt|Anthony|Steven|Steve|"
            "Paul|Andrew|Joshua|Josh|Kenneth|Kevin|Brian|George|Timothy|Tim|Ronald|Edward|Jason|Jeffrey|Jeff|Ryan|Jacob|Gary|Nicholas|"
            "Eric|Jonathan|Stephen|Larry|Justin|Scott|Brandon|Benjamin|Ben|Samuel|Sam|Gregory|Greg|Alexander|Alex|Patrick|Jack|Dennis|"
            "Jerry|Tyler|Aaron|Jose|Adam|Nathan|Henry|Zachary|Kyle|Darren|Derek|Sean|Mike|Chris|Tom|Joe|Dave|Dan|Tony|Casey|Brock|"
            "Mary|Patricia|Jennifer|Jen|Linda|Elizabeth|Liz|Barbara|Susan|Jessica|Sarah|Karen|Lisa|Nancy|Betty|Sandra|Margaret|Ashley|"
            "Kimberly|Kim|Emily|Donna|Michelle|Carol|Amanda|Melissa|Deborah|Stephanie|Rebecca|Laura|Sharon|Cynthia|Amy|Kathleen|Angela|"
            "Shirley|Anna|Pamela|Emma|Nicole|Helen|Samantha|Katherine|Christine|Rachel|Carolyn|Janet|Maria|Heather|Diane|Julie|Olivia|"
            "Kelly|Christina|Lauren|Victoria|Megan|Andrea|Hannah|Jacqueline|Martha|Gloria|Teresa|Sara|Madison|Julia|Danielle|Kate|Katie");
        QHash<QString, QString> map;
        for (const QString &name : list.split(u'|'))
            map.insert(name.toLower(), name);
        return map;
    }();
    static const QList<std::pair<QString, QString>> phrases = [] {
        QList<std::pair<QString, QString>> all;
        for (const QString &name : QStringLiteral("San Francisco|San Jose|San Diego|San Mateo|Santa Clara|Santa Cruz|Santa Rosa|Los Angeles|"
                 "Las Vegas|New York|New Jersey|New Mexico|New Orleans|New Hampshire|New Year's Eve|New Year's|New Zealand|North Carolina|"
                 "South Carolina|North Dakota|South Dakota|West Virginia|Rhode Island|Bay Area|Bay Bridge|Golden Gate|Silicon Valley|"
                 "Palo Alto|Walnut Creek|Elk Grove|Citrus Heights|Rancho Cordova|El Dorado|Yuba City|Half Moon Bay|South Lake Tahoe|Daly City|"
                 "Redwood City|Mountain View|Long Beach|Santa Monica|Santa Barbara|Orange County|Kansas City|Salt Lake City|St. Louis|United States|United Kingdom|United Nations|Middle East|"
                 "South Korea|North Korea|Saudi Arabia|Hong Kong|White House|Supreme Court|Wall Street|Super Bowl|World Cup|World Series|"
                 "Black Friday|Bay Bridge|East Bay|South Bay|North Bay|Highway Patrol|Coast Guard|Red Cross").split(u'|'))
            all.append({name.toLower(), name});
        return all;
    }();

    QString s = text.toLower();
    static const QRegularExpression word(QStringLiteral("[\\p{L}\\p{N}][\\p{L}\\p{N}'&]*"));
    QString result;
    qsizetype at = 0;
    for (auto it = word.globalMatch(s); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        result += QStringView(s).sliced(at, m.capturedStart() - at);
        at = m.capturedEnd();
        QString w = m.captured();
        const QString base = w.endsWith(QLatin1String("'s")) ? w.chopped(2) : w; // Matt's
        if (const auto name = names.constFind(w); name != names.cend())
            w = *name;
        else if (const auto owner = names.constFind(base); owner != names.cend())
            w = *owner + QLatin1String("'s");
        result += w;
    }
    result += QStringView(s).sliced(at);
    s = result;
    for (const auto &[lower, name] : phrases) {
        for (qsizetype i = 0; (i = s.indexOf(lower, i, Qt::CaseInsensitive)) >= 0; i += name.size()) {
            const qsizetype end = i + lower.size();
            if ((i == 0 || !s[i - 1].isLetterOrNumber()) && (end == s.size() || !s[end].isLetterOrNumber()))
                s.replace(i, lower.size(), name);
        }
    }
    static const QRegularExpression initials(QStringLiteral("\\b(?:\\p{L}\\.){2,}")); // U.S., D.C.; but not a.m.
    for (auto it = initials.globalMatch(s); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        if (m.captured() != QLatin1String("a.m.") && m.captured() != QLatin1String("p.m."))
            s.replace(m.capturedStart(), m.capturedLength(), m.captured().toUpper());
    }
    static const QRegularExpression titles(QStringLiteral("\\b(mr|mrs|ms|dr|sen|gov|rep|sgt|lt)\\. (\\p{L})"));
    for (auto it = titles.globalMatch(s); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        s[m.capturedStart()] = s[m.capturedStart()].toUpper();
        s[m.capturedStart(2)] = s[m.capturedStart(2)].toUpper();
    }
    for (QChar &c : s) {
        if (c.isLetterOrNumber()) {
            c = c.toUpper();
            break;
        }
    }
    return s;
}
