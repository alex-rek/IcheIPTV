// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

// Collects whole sentences from subtitles, which arrive in pieces: closed captions of live channels grow word by
// word (or letter by letter) and roll up line by line, so the same words are shown again and again.
class SentenceBuilder
{
public:
    struct Sentence {
        QString text;        // ready for the translator: normal case, no speaker marks
        qint64 start = 0;    // when its first word appeared, ms
        bool speaker = false; // another person begins to speak
        bool english = true;
        bool operator==(const Sentence &) const = default;
    };

    // The text on the screen has changed. Returns the sentences that are complete now.
    // hurry: long sentences are cut at a comma or a conjunction, for text that is not known in advance.
    QList<Sentence> add(const QString &screen, qint64 now, bool hurry = false);
    // Call every now and then: a sentence without an end mark is over when nothing has been added for a while.
    QList<Sentence> idle(qint64 now);
    void clear();

private:
    void finish(QList<Sentence> &out);

    QStringList m_shown;   // words on the screen
    QStringList m_words;   // of the unfinished sentence
    qint64 m_start = 0;
    qint64 m_changed = 0;
    bool m_speaker = false;
    QList<bool> m_common;  // for the latest words: is it a very common English one?
};

// Live captions are often all capitals, which translators handle badly. Text in normal case is left as it is.
QString sentenceCase(const QString &text);
