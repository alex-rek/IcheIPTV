// IcheIPTV - IPTV player for Windows and Linux
// Copyright (C) 2026 Artic Fox Apps
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

struct Channel
{
    QString name;
    QString url;
    QString logo;
    QString group;        // as written in the playlist
    QStringList groups;   // the same split at ";": a channel may belong to several
    QString tvgId;
    QString tvgName;
    QString userAgent;
    QString referrer;
    double tvgShiftHours = 0;
    QString source;       // id of the playlist it was saved from; empty for the channels of the open playlist

    // Identity that survives a playlist refresh: stream URLs often carry tokens that change.
    bool adult = false;   // shown only after the PIN
    QString key() const { return tvgId + QLatin1Char('|') + name; }
};

struct Playlist
{
    QList<Channel> channels;
    QStringList groups;   // in playlist order
    QStringList epgUrls;  // from the #EXTM3U header
    int skipped = 0;      // entries dropped because of an unsupported address
};

struct Programme
{
    qint64 start = 0; // ms since epoch
    qint64 stop = 0;
    QString title;
    QString description;
};

struct EpgData
{
    QHash<QString, QList<Programme>> programmes; // XMLTV channel id (lower case) -> sorted programmes
    QHash<QString, QString> idByName;            // normalised display name -> channel id
};
