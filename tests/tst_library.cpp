// SPDX-License-Identifier: GPL-3.0-or-later
#include "Library.h"
#include "Settings.h"

#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

// Favourites and the last channel must not depend on the playlist that is open.
class TestLibrary : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;

    QString write(const QString &name, const QByteArray &channels)
    {
        QFile f(m_dir.filePath(name));
        const bool ok = f.open(QIODevice::WriteOnly);
        Q_ASSERT(ok);
        f.write("#EXTM3U\n" + channels);
        return f.fileName();
    }
    static QByteArray entry(const char *name, const char *url, const char *group = "G")
    {
        return QByteArray("#EXTINF:-1 group-title=\"") + group + "\"," + name + "\n" + url + "\n";
    }
    static QStringList names(Library &lib, const QString &group)
    {
        lib.channels()->setGroup(group);
        QStringList list;
        for (int row = 0; row < lib.channels()->count(); ++row)
            list << lib.channel(lib.channels()->indexAt(row)).value("name").toString();
        return list;
    }
    static QString sourceId(Library &lib, int n) { return lib.sources().at(n).toMap().value("id").toString(); }
    static int find(Library &lib, const QString &name)
    {
        for (int i = 0; i < lib.channelList().size(); ++i)
            if (lib.channelList()[i].name == name)
                return i;
        return -1;
    }

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName("t");
        QCoreApplication::setApplicationName("t");
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_dir.path());
    }
    void init() { openSettings().clear(); }

    void favoritesOfAllPlaylists()
    {
        const QString a = write("a.m3u", entry("One", "http://a/1") + entry("Same", "http://a/s"));
        const QString b = write("b.m3u", entry("Two", "http://b/2") + entry("Same", "http://b/s"));
        QString idA, idB;
        {
            Library lib;
            QCOMPARE(lib.saveSource({}, "A", a, {}, "AgentA"), QString());
            QTRY_COMPARE(lib.channelCount(), 2);
            idA = lib.activeSource();
            lib.toggleFavorite(find(lib, "Same"));
            lib.toggleFavorite(find(lib, "One"));
            lib.toggleProxied(find(lib, "One"));
            lib.saveSource({}, "B", b, {}, {});
            idB = lib.activeSource();
            QCOMPARE(names(lib, "*fav"), (QStringList{"Same", "One"})); // before the playlist is read
            QTRY_COMPARE(lib.channelCount(), 2);
            QCOMPARE(names(lib, "*fav"), (QStringList{"Same", "One"}));
            QCOMPARE(names(lib, ""), (QStringList{"Two", "Same"}));
            QVERIFY(!lib.isFavorite(1)); // the same name, but in the other playlist
            const QVariantMap one = lib.channel(find(lib, "One"));
            QCOMPARE(one.value("url").toString(), "http://a/1");
            QCOMPARE(one.value("userAgent").toString(), "AgentA");
            QVERIFY(one.value("foreign").toBool());
            QVERIFY(one.value("proxied").toBool());
            QCOMPARE(one.value("number").toInt(), 0);
            QCOMPARE(lib.visibleCount(), 2);

            // Taken out while it may be playing: its index stays valid.
            const int index = find(lib, "One");
            lib.toggleFavorite(index);
            QCOMPARE(names(lib, "*fav"), QStringList{"Same"});
            QCOMPARE(lib.channel(index).value("name").toString(), "One");
            lib.toggleFavorite(index);
            QCOMPARE(names(lib, "*fav"), (QStringList{"Same", "One"}));
        }
        Library lib; // after a restart
        QCOMPARE(lib.activeSource(), idB);
        QCOMPARE(names(lib, "*fav"), (QStringList{"Same", "One"}));
        lib.removeSource(idA);
        QTRY_COMPARE(lib.channelCount(), 2);
        QCOMPARE(names(lib, "*fav"), (QStringList{"Same", "One"}));
        QVERIFY(lib.channel(find(lib, "One")).value("proxied").toBool());

        // The playlist is added again: the favourites belong to it once more.
        lib.saveSource({}, "A2", a, {}, {});
        QTRY_COMPARE(lib.channelCount(), 2);
        QCOMPARE(names(lib, "*fav"), (QStringList{"Same", "One"}));
        QCOMPARE(lib.channelList().size(), 2);
        QVERIFY(lib.isFavorite(0) && lib.isFavorite(1) && lib.isProxied(0));
    }

    void refreshesAddresses()
    {
        const QString a = write("a.m3u", entry("One", "http://a/1?token=1"));
        const QString b = write("b.m3u", entry("Two", "http://b/2"));
        Library lib;
        lib.saveSource({}, "A", a, {}, {});
        QTRY_COMPARE(lib.channelCount(), 1);
        lib.toggleFavorite(0);
        lib.markWatched(0);
        write("a.m3u", entry("New", "http://a/0") + entry("One", "http://a/1?token=2"));
        lib.reload();
        QTRY_COMPARE(lib.channelCount(), 2);
        lib.saveSource({}, "B", b, {}, {});
        QTRY_COMPARE(lib.channelCount(), 1);
        QCOMPARE(lib.channel(find(lib, "One")).value("url").toString(), "http://a/1?token=2");
        QCOMPARE(lib.channelList().size(), 2); // the favourite and the last one are the same channel
    }

    void convertsOldFavorites()
    {
        const QString a = write("a.m3u", entry("One", "http://a/1"));
        const QString b = write("b.m3u", entry("Two", "http://b/2"));
        QString idA, idB;
        {
            Library lib;
            lib.saveSource({}, "A", a, {}, {});
            idA = lib.activeSource();
            lib.saveSource({}, "B", b, {}, {});
            idB = lib.activeSource();
        }
        openSettings().setValue("favorites/" + idA, QStringList{"|One", "|Gone"});
        openSettings().setValue("favorites/" + idB, QStringList{"|Two"});
        Library lib;
        QTRY_COMPARE(names(lib, "*fav").size(), 2);
        QCOMPARE(openSettings().value("favorites/" + idA).toStringList(), QStringList{"|Gone"});
        QVERIFY(!openSettings().contains("favorites/" + idB));
    }

    void lastChannel()
    {
        const QString a = write("a.m3u", entry("One", "http://a/1") + entry("Hot", "http://a/x", "XXX"));
        const QString b = write("b.m3u", entry("Two", "http://b/2"));
        QString key;
        {
            Library lib;
            lib.saveSource({}, "A", a, {}, {});
            QTRY_COMPARE(lib.channelCount(), 2);
            key = lib.channel(0).value("key").toString();
            lib.markWatched(0);
            lib.saveSource({}, "B", b, {}, {});
        }
        {
            Library lib; // ready before any playlist is read, and not a favourite
            QCOMPARE(lib.channel(lib.indexByKey(key)).value("url").toString(), "http://a/1");
            QVERIFY(names(lib, "*fav").isEmpty());
            QTRY_COMPARE(lib.channelCount(), 1);
            QVERIFY(lib.indexByKey(key) >= 0);
            QCOMPARE(names(lib, ""), QStringList{"Two"});
            QCOMPARE(lib.createPin("1234"), QString());
            lib.activateSource(sourceId(lib, 0));
            QTRY_COMPARE(lib.channelCount(), 2);
            lib.markWatched(1);
            lib.toggleFavorite(1);
            key = lib.channel(1).value("key").toString();
        }
        Library lib; // adult channels stay locked after a restart
        QVERIFY(lib.channel(lib.indexByKey(key)).isEmpty());
        QVERIFY(names(lib, "*fav").isEmpty());
        QTRY_COMPARE(lib.channelCount(), 2);
        QVERIFY(names(lib, "*fav").isEmpty());
        QCOMPARE(lib.hiddenCount(), 1);
        lib.removeSource(lib.activeSource());
        QVERIFY(!openSettings().contains("lastChannel"));
    }
};

QTEST_GUILESS_MAIN(TestLibrary)
#include "tst_library.moc"
