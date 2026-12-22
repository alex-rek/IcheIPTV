// SPDX-License-Identifier: GPL-3.0-or-later
#include "XmltvParser.h"
#include "TextDecoding.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QTimeZone>

#include <algorithm>

#include <zlib.h>

QString normaliseChannelName(const QString &name)
{
    QStringList words;
    QString word;
    const QString lower = name.toLower();
    for (const QChar c : lower) {
        if (c.isLetterOrNumber() || c == u'+') {
            word += c == QChar(0x0451) ? QChar(0x0435) : c; // yo -> ye
        } else if (!word.isEmpty()) {
            words << word;
            word.clear();
        }
    }
    if (!word.isEmpty())
        words << word;
    static const QSet<QString> quality{QStringLiteral("hd"), QStringLiteral("fhd"), QStringLiteral("uhd"),
                                       QStringLiteral("sd"), QStringLiteral("4k"), QStringLiteral("hevc")};
    while (words.size() > 1 && quality.contains(words.last()))
        words.removeLast();
    return words.join(QString());
}

qint64 parseXmltvTime(QStringView text)
{
    text = text.trimmed();
    qsizetype digits = 0;
    while (digits < text.size() && text[digits] >= u'0' && text[digits] <= u'9')
        ++digits;
    if (digits < 8)
        return -1;
    const auto num = [&](qsizetype pos, qsizetype len) { return digits >= pos + len ? text.mid(pos, len).toInt() : 0; };
    const QDate date(num(0, 4), num(4, 2), num(6, 2));
    const QTime time(num(8, 2), num(10, 2), num(12, 2));
    if (!date.isValid() || !time.isValid())
        return -1;
    qint64 ms = QDateTime(date, time, QTimeZone::UTC).toMSecsSinceEpoch();
    const QStringView zone = text.mid(digits).trimmed();
    if (zone.size() >= 5 && (zone[0] == u'+' || zone[0] == u'-')) {
        const QString hhmm = zone.mid(1).toString().remove(u':');
        const qint64 offset = (hhmm.left(2).toInt() * 60 + hhmm.mid(2, 2).toInt()) * 60000LL;
        ms += zone[0] == u'+' ? -offset : offset;
    }
    return ms;
}

XmltvParser::XmltvParser(const QList<Channel> &channels, qint64 fromMs, qint64 toMs) : m_from(fromMs), m_to(toMs)
{
    for (const Channel &ch : channels) {
        if (!ch.tvgId.isEmpty())
            m_wantedIds.insert(ch.tvgId.toLower());
        m_wantedNames.insert(normaliseChannelName(ch.name));
        if (!ch.tvgName.isEmpty())
            m_wantedNames.insert(normaliseChannelName(ch.tvgName));
    }
    m_wantedNames.remove(QString());
}

bool XmltvParser::feed(const QByteArray &chunk)
{
    if (m_failed)
        return false;
    if (m_first) {
        m_first = false;
        m_cp1251 = chunk.left(200).toLower().contains("windows-1251");
    }
    if (m_cp1251)
        m_xml.addData(decodeCp1251(chunk));
    else
        m_xml.addData(chunk);
    process();
    return !m_failed;
}

void XmltvParser::process()
{
    while (!m_xml.atEnd()) {
        switch (m_xml.readNext()) {
        case QXmlStreamReader::StartElement: {
            const QStringView name = m_xml.name();
            const QXmlStreamAttributes attrs = m_xml.attributes();
            if (name == u"tv") {
                m_sawTv = true;
            } else if (name == u"channel") {
                m_channelId = attrs.value(QLatin1String("id")).toString().toLower();
                if (m_wantedIds.contains(m_channelId))
                    m_acceptedIds.insert(m_channelId);
            } else if (name == u"programme") {
                m_inProgramme = true;
                m_titleIsRussian = m_descIsRussian = false;
                m_channelId = attrs.value(QLatin1String("channel")).toString().toLower();
                m_programme = Programme();
                m_programme.start = parseXmltvTime(attrs.value(QLatin1String("start")));
                m_programme.stop = std::max<qint64>(0, parseXmltvTime(attrs.value(QLatin1String("stop"))));
                m_keepProgramme = m_programme.start >= 0 && m_programme.start < m_to
                    && (m_programme.stop == 0 ? m_programme.start >= m_from : m_programme.stop > m_from)
                    && (m_acceptedIds.contains(m_channelId) || m_wantedIds.contains(m_channelId));
            } else if (name == u"display-name" || (m_keepProgramme && (name == u"title" || name == u"desc"))) {
                m_collect = true;
                m_text.clear();
                m_textIsRussian = attrs.value(QLatin1String("lang")).startsWith(u"ru");
            }
            break;
        }
        case QXmlStreamReader::Characters:
            if (m_collect)
                m_text += m_xml.text();
            break;
        case QXmlStreamReader::EndElement:
            endElement(m_xml.name());
            break;
        default:
            break;
        }
    }
    if (m_xml.hasError() && m_xml.error() != QXmlStreamReader::PrematureEndOfDocumentError)
        m_failed = true;
}

void XmltvParser::endElement(QStringView name)
{
    if (name == u"programme") {
        if (m_keepProgramme && !m_programme.title.isEmpty())
            m_data.programmes[m_channelId].append(m_programme);
        m_inProgramme = m_keepProgramme = false;
        return;
    }
    if (!m_collect)
        return;
    if (name == u"display-name") {
        const QString key = normaliseChannelName(m_text);
        if (m_wantedNames.contains(key)) {
            m_acceptedIds.insert(m_channelId);
            if (!m_data.idByName.contains(key))
                m_data.idByName.insert(key, m_channelId);
        }
    } else if (name == u"title") {
        // Several languages: the first one, unless a Russian one follows.
        if (m_programme.title.isEmpty() || (m_textIsRussian && !m_titleIsRussian)) {
            m_programme.title = m_text.simplified();
            m_titleIsRussian = m_textIsRussian;
        }
    } else if (name == u"desc") {
        if (m_programme.description.isEmpty() || (m_textIsRussian && !m_descIsRussian)) {
            m_programme.description = m_text.trimmed();
            m_descIsRussian = m_textIsRussian;
        }
    } else {
        return;
    }
    m_collect = false;
}

EpgData XmltvParser::finish()
{
    for (QList<Programme> &list : m_data.programmes) {
        std::stable_sort(list.begin(), list.end(), [](const Programme &a, const Programme &b) { return a.start < b.start; });
        // Drop duplicates, close programmes without an end and cut overlaps.
        QList<Programme> clean;
        clean.reserve(list.size());
        for (const Programme &p : std::as_const(list)) {
            if (!clean.isEmpty()) {
                Programme &last = clean.last();
                if (last.start == p.start)
                    continue;
                if (last.stop <= last.start || last.stop > p.start)
                    last.stop = p.start;
            }
            clean.append(p);
        }
        if (!clean.isEmpty() && clean.last().stop <= clean.last().start)
            clean.last().stop = clean.last().start + 3600000;
        list = clean;
    }
    return std::move(m_data);
}

QString readXmltvFile(const QString &path, XmltvParser &parser)
{
    const auto tr = [](const char *s) { return QCoreApplication::translate("Epg", s); };
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return tr("не удалось открыть файл программы");

    constexpr qsizetype chunkSize = 256 * 1024;
    constexpr qint64 maxUnpacked = 4LL * 1024 * 1024 * 1024; // guards against a "zip bomb"
    QByteArray in = file.read(chunkSize);
    if (in.startsWith("\x1f\x8b")) {
        z_stream z{};
        if (inflateInit2(&z, 15 + 16) != Z_OK)
            return tr("не удалось распаковать программу");
        QByteArray out(chunkSize, Qt::Uninitialized);
        qint64 total = 0;
        bool go = true;
        while (go && !in.isEmpty()) {
            z.next_in = reinterpret_cast<Bytef *>(in.data());
            z.avail_in = static_cast<uInt>(in.size());
            while (go) {
                z.next_out = reinterpret_cast<Bytef *>(out.data());
                z.avail_out = static_cast<uInt>(out.size());
                const int rc = inflate(&z, Z_NO_FLUSH);
                const qsizetype got = out.size() - z.avail_out;
                total += got;
                if (got > 0 && !parser.feed(QByteArray(out.constData(), got)))
                    go = false;
                if (rc == Z_STREAM_END) {
                    inflateReset(&z); // several gzip members may follow each other in one file
                    if (z.avail_in == 0)
                        break;
                } else if (rc == Z_BUF_ERROR) {
                    break; // needs more input
                } else if (rc != Z_OK || total > maxUnpacked) {
                    go = false;
                } else if (z.avail_in == 0 && z.avail_out != 0) {
                    break;
                }
            }
            in = file.read(chunkSize);
        }
        inflateEnd(&z);
    } else {
        while (!in.isEmpty() && parser.feed(in))
            in = file.read(chunkSize);
    }
    return parser.sawGuide() ? QString() : tr("файл не похож на телепрограмму XMLTV");
}
