// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Channel.h"

#include <QSet>
#include <QXmlStreamReader>

// Channel names differ slightly between playlists and guides ("Первый канал HD" / "Первый Канал").
QString normaliseChannelName(const QString &name);

// "20261221183000 +0300" -> ms since epoch, or -1. Without an offset the time is UTC.
qint64 parseXmltvTime(QStringView text);

// Push parser: guides of a hundred megabytes and more are read piece by piece, and only programmes of
// the wanted channels inside the wanted time span are kept.
class XmltvParser
{
public:
    XmltvParser(const QList<Channel> &channels, qint64 fromMs, qint64 toMs);

    bool feed(const QByteArray &chunk); // false: the XML is broken from here on
    EpgData finish();
    bool sawGuide() const { return m_sawTv; }

private:
    void process();
    void endElement(QStringView name);

    QXmlStreamReader m_xml;
    QSet<QString> m_wantedIds;
    QSet<QString> m_wantedNames;
    QSet<QString> m_acceptedIds;
    qint64 m_from;
    qint64 m_to;
    EpgData m_data;

    bool m_first = true;
    bool m_cp1251 = false;
    bool m_sawTv = false;
    bool m_failed = false;

    QString m_text;
    bool m_collect = false;
    bool m_textIsRussian = false;
    bool m_titleIsRussian = false;
    bool m_descIsRussian = false;
    QString m_channelId;
    bool m_inProgramme = false;
    bool m_keepProgramme = false;
    Programme m_programme;
};

// Reads a plain or gzip-compressed XMLTV file into the parser. Returns an error text, empty on success.
// A guide that breaks off in the middle is not an error as long as something was read.
QString readXmltvFile(const QString &path, XmltvParser &parser);
