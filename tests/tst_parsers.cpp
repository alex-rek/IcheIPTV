// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/AdultFilter.h"
#include "core/HlsMaster.h"
#include "core/M3uParser.h"
#include "core/RutubeTv.h"
#include "core/StreamPage.h"
#include "core/SentenceBuilder.h"
#include "core/TextDecoding.h"
#include "core/XmltvParser.h"

#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>

#include <zlib.h>

class TestParsers : public QObject
{
    Q_OBJECT
private slots:
    void vkLive()
    {
        QCOMPARE(vkLiveChannel(QUrl("https://live.vkvideo.ru/some_channel-1/")), "some_channel-1");
        QCOMPARE(vkLiveChannel(QUrl("https://live.vkvideo.ru/app/embed/jove?x=1")), "jove");
        for (const char *other : {"https://live.vkvideo.ru/", "https://live.vkvideo.ru/jove/record/12", "https://vkvideo.ru/jove",
                                  "https://live.vkvideo.ru.example.com/jove", "ftp://live.vkvideo.ru/jove"})
            QVERIFY(vkLiveChannel(QUrl(QLatin1String(other))).isEmpty());
        const QUrl page("https://live.vkvideo.ru/jove");
        QCOMPARE(pageStreamRequest(page), QUrl("https://api.live.vkvideo.ru/v1/blog/jove/public_video_stream"));
        QCOMPARE(pageStreamRequest(QUrl("https://rutube.ru/live/video/" + QString(32, u'a') + "/")).host(), "rutube.ru");
        QVERIFY(pageStreamRequest(QUrl("https://example.com/a.m3u8")).isEmpty());

        const QByteArray video = "\"data\":[{\"sharedPlayerUrls\":[{\"type\":\"live_dash\",\"url\":\"https://v/d\"},{\"type\":\"live_hls\",\"url\":\"\"},"
                                 "{\"type\":\"live_hls\",\"url\":\"https://v/1.m3u8/sig/2\"}]}]}";
        QCOMPARE(parsePageStream(page, "{\"isOnline\":true," + video).url, QUrl("https://v/1.m3u8/sig/2"));
        QVERIFY(parsePageStream(page, "{\"isOnline\":false," + video).url.isEmpty());
        QCOMPARE(parsePageStream(page, "{\"isOnline\":false}").refusal, "Канал сейчас не в эфире");
        QVERIFY(parsePageStream(page, "{\"isOnline\":true,\"hasAccess\":false," + video).url.isEmpty());
        QVERIFY(!parsePageStream(page, "{\"error\":\"blog_not_found\"}").refusal.isEmpty());
        // Not an answer about the channel: worth another try, so no refusal.
        QVERIFY(parsePageStream(page, "{\"error\":\"internal\"}").refusal.isEmpty());
        QVERIFY(parsePageStream(page, "").refusal.isEmpty());
    }
    void rutubeChannels()
    {
        const QByteArray id(32, 'a'), film(32, 'b'), known(32, 'c');
        const auto item = [](const QByteArray &id, const char *title, bool official) {
            return "{\"id\":\"" + id + "\",\"title\":\"" + title + "\",\"is_livestream\":true,\"is_paid\":false,\"author\":{\"name\":\"A\",\"is_official\":"
                + (official ? "true" : "false") + ",\"avatar_url\":\"https://x/a.jpg\"},\"broadcast_category\":[{\"id\":1,\"name\":\"Все\"},{\"id\":4,\"name\":\"Федеральные\"}]}";
        };
        const QByteArray names = "{\"has_next\":true,\"results\":[" + item(id, "Прямой эфир телеканала «Известия»", true) + ","
            + item(film, "ФИЛЬМЫ 24/7", false) + "," + item(known, "\\\"Вся, Уфа\\\". Прямой эфир", false) + "," + item(id, "again", true) + "]}";
        const QByteArray programmes = "{\"has_next\":false,\"results\":[{\"id\":\"" + known
            + "\",\"schedule\":[{\"title\":\"Новости <1>\",\"start\":\"2026-12-22T13:45:00+03:00\",\"stop\":\"2026-12-22T15:30:00+03:00\",\"description\":\"\"}]}]}";
        QVERIFY(rutubeHasMore(names));
        QVERIFY(!rutubeHasMore(programmes));
        const RutubeTv tv = makeRutubeTv({names}, {programmes});
        const Playlist list = parseM3u(tv.playlist, QUrl());
        QCOMPARE(list.channels.size(), 2);
        QCOMPARE(list.channels[0].name, "Известия");
        QCOMPARE(list.channels[0].groups, QStringList{"Федеральные"});
        QCOMPARE(list.channels[0].logo, "https://x/a.jpg");
        QCOMPARE(rutubeVideoId(QUrl(list.channels[0].url)), QString::fromLatin1(id));
        QCOMPARE(list.channels[1].name, "Вся, Уфа");
        QVERIFY(tv.guide.contains("start=\"20261222104500 +0000\""));
        QVERIFY(tv.guide.contains("Новости &lt;1&gt;"));
        QVERIFY(makeRutubeTv({"<html>"}, {}).playlist.isEmpty());

        QVERIFY(rutubeVideoId(QUrl("https://notrutube.ru/video/" + id + "/")).isEmpty());
        QVERIFY(rutubeVideoId(QUrl("https://rutube.ru/video/abc/")).isEmpty());
        QCOMPARE(parseRutubeStream("{\"live_streams\":{\"hls\":[{\"url\":\"https://bl/i.m3u8?s=1\"}]}}").url, QUrl("https://bl/i.m3u8?s=1"));
        QCOMPARE(parseRutubeStream("{\"detail\":{\"languages\":[{\"title\":\"Нельзя\"}]}}").refusal, "Нельзя");
        QVERIFY(!parseRutubeStream("{}").refusal.isEmpty());
        QVERIFY(parseRutubeStream("{\"detail\":{\"type\":\"blocking_rule\",\"languages\":[]}}").refusal.contains("VPN"));
        QVERIFY(parseRutubeStream("<html>").refusal.isEmpty());
    }
    void rollingCaptions()
    {
        SentenceBuilder b;
        QStringList got;
        const auto take = [&](const QList<SentenceBuilder::Sentence> &list) { for (const auto &s : list) got << s.text; };
        take(b.add("SATURDAY. I THINK THE", 0));
        QCOMPARE(got, QStringList{"Saturday."});
        take(b.add("SATURDAY. I THINK THE\nMUCH MORE INT", 100));
        take(b.add("SATURDAY. I THINK THE\nMUCH MORE INTERESTING", 200)); // the last word has grown
        take(b.add("", 250));
        take(b.add("MUCH MORE INTERESTING\nWEATHER IS NEXT WEEK.", 300)); // rolled up
        QCOMPARE(got.size(), 1); // the end mark may turn out to be a point inside a number
        take(b.add("WEATHER IS NEXT WEEK.\n>> THANK YOU, MATT.", 400));
        QCOMPARE(got.last(), "I think the much more interesting weather is next week.");
        QCOMPARE(b.idle(900).size(), 0);
        const auto last = b.idle(1200);
        QCOMPARE(last.size(), 1);
        QCOMPARE(last[0].text, "Thank you, Matt.");
        QCOMPARE(last[0].start, 400);
        QVERIFY(last[0].speaker);
        QVERIFY(b.idle(9999).isEmpty());
    }

    void captionPauses()
    {
        SentenceBuilder b;
        QVERIFY(b.add("RATES ROSE 3.", 0).isEmpty());
        QVERIFY(b.add("RATES ROSE 3.5 PERCENT", 300).isEmpty());
        QVERIFY(b.idle(2000).isEmpty());
        const auto s = b.idle(2900);
        QCOMPARE(s.size(), 1);
        QCOMPARE(s[0].text, "Rates rose 3.5 percent");
        QVERIFY(b.add("[MUSIC PLAYING]", 4000).isEmpty());
        QVERIFY(b.idle(9000).isEmpty());
    }

    void captionHurry()
    {
        const QString text = "WE HAVE A LOT OF WARM AIR COMING UP FROM THE SOUTH AND IT WILL RAIN HERE BY";
        SentenceBuilder b;
        QVERIFY(b.add(text, 0).isEmpty());
        b.clear();
        const auto s = b.add(text, 0, true);
        QCOMPARE(s.size(), 1);
        QCOMPARE(s[0].text, "We have a lot of warm air coming up from the south");
    }

    void captionLanguage()
    {
        SentenceBuilder b;
        b.add("EL PRESIDENTE DE LA REPUBLICA HABLA CON LOS PERIODISTAS SOBRE LA ECONOMIA DEL PAIS.", 0);
        const auto s = b.idle(1000);
        QCOMPARE(s.size(), 1);
        QVERIFY(!s[0].english);
        b.clear();
        b.add("We think you should keep that in mind as well for the weekend.", 0);
        QVERIFY(b.idle(1000).at(0).english);
    }

    void captionCase()
    {
        QCOMPARE(sentenceCase("DARREN'S STORM HITS SAN FRANCISCO AT 5 A.M. ON MONDAY."), "Darren's storm hits San Francisco at 5 a.m. on Monday.");
        QCOMPARE(sentenceCase("THE U.S. AND I'M SURE DR. SMITH"), "The U.S. and I'm sure Dr. Smith");
        QCOMPARE(sentenceCase("Already in Normal case, NATO."), "Already in Normal case, NATO.");
    }

    void m3uAttributes()
    {
        const Playlist p = parseM3u(
            "\xEF\xBB\xBF#EXTM3U url-tvg=\"http://epg.test/a.xml.gz,https://epg.test/b.xml\"\r\n"
            "#EXTINF:-1 tvg-id=\"one\" tvg-name=\"One TV\" tvg-logo=\"http://l.test/1.png\" group-title=\"News, World\" tvg-shift=\"-2\",One, the first\r\n"
            "http://s.test/1.m3u8?token=a%2Fb\r\n"
            "#EXTINF:0,Two\r\n#EXTGRP:Кино\r\n#EXTVLCOPT:http-user-agent=Box/1.0\r\n#EXTVLCOPT:http-referrer=http://r.test/\r\nudp://@239.0.0.1:1234\r\n"
            "#EXTINF:0,Three\r\nhttp://s.test/3|User-Agent=My%20Box&Referer=http://x.test/\r\n",
            QUrl("http://host.test/list.m3u"));
        QCOMPARE(p.channels.size(), 3);
        QCOMPARE(p.epgUrls, QStringList({"http://epg.test/a.xml.gz", "https://epg.test/b.xml"}));
        const Channel &one = p.channels[0];
        QCOMPARE(one.name, "One, the first");
        QCOMPARE(one.group, "News, World");
        QCOMPARE(one.tvgId, "one");
        QCOMPARE(one.logo, "http://l.test/1.png");
        QCOMPARE(one.tvgShiftHours, -2.0);
        QCOMPARE(one.url, "http://s.test/1.m3u8?token=a%2Fb");
        QCOMPARE(p.channels[1].group, QString::fromUtf8("Кино"));
        QCOMPARE(p.channels[1].userAgent, "Box/1.0");
        QCOMPARE(p.channels[1].referrer, "http://r.test/");
        QCOMPARE(p.channels[2].url, "http://s.test/3");
        QCOMPARE(p.channels[2].userAgent, "My Box");
        QCOMPARE(p.channels[2].referrer, "http://x.test/");
        QCOMPARE(p.groups, QStringList({"News, World", QString::fromUtf8("Кино")}));
    }

    void m3uSeveralGroups() // the iptv-org style
    {
        const Playlist p = parseM3u(
            "#EXTM3U\n"
            "#EXTINF:-1 tvg-id=\"A.ru@HD\" group-title=\"News;Religious; News;\" http-user-agent=\"Box/2\" http-referrer=\"http://r.test/\",A (720p)\nhttp://s.test/a.m3u8\n"
            "#EXTINF:-1 group-title=\"Religious\",B\nhttp://s.test/b.m3u8\n",
            QUrl("http://h.test/"));
        QCOMPARE(p.channels.size(), 2);
        QCOMPARE(p.channels[0].groups, QStringList({"News", "Religious"}));
        QCOMPARE(p.channels[0].userAgent, "Box/2");
        QCOMPARE(p.channels[0].referrer, "http://r.test/");
        QCOMPARE(p.groups, QStringList({"News", "Religious"}));
    }

    void hlsMaster()
    {
        const QUrl base("https://h.test/live/master.m3u8?t=1");
        const QByteArray two = "#EXTM3U\r\n#EXT-X-STREAM-INF:AVERAGE-BANDWIDTH=9000,BANDWIDTH=300,CODECS=\"a,b\"\r\nlow.m3u8\r\n"
                               "#EXT-X-STREAM-INF:BANDWIDTH=800\r\n\r\n/hi/hi.m3u8?k=2\r\n";
        QCOMPARE(bestHlsVariant(two, base), QUrl("https://h.test/hi/hi.m3u8?k=2"));
        QVERIFY(bestHlsVariant(two + "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"a\",URI=\"a.m3u8\"\n", base).isEmpty());
        QVERIFY(!bestHlsVariant(two + "#EXT-X-MEDIA:TYPE=CLOSED-CAPTIONS,GROUP-ID=\"c\"\n", base).isEmpty());
        QCOMPARE(bestHlsVariant("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1\none.m3u8\n", base), QUrl("https://h.test/live/one.m3u8"));
        QVERIFY(bestHlsVariant("#EXTM3U\n#EXTINF:6,\n1.ts\n#EXTINF:6,\n2.ts\n", base).isEmpty());
        QVERIFY(bestHlsVariant("<html>BANDWIDTH=1</html>", base).isEmpty());
        QCOMPARE(bestHlsVariant("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=9\nfile:///etc/x\n#EXT-X-STREAM-INF:BANDWIDTH=1\nb.m3u8\n", base),
                 QUrl("https://h.test/live/b.m3u8"));
    }

    void adultFilter()
    {
        const auto adult = [](const char *group, const char *name, const char *url = "http://s.test/1") {
            Channel ch;
            ch.group = QString::fromUtf8(group);
            ch.name = QString::fromUtf8(name);
            ch.url = QString::fromUtf8(url);
            return looksAdult(ch);
        };
        QVERIFY(adult("18+", "A"));
        QVERIFY(adult("Взрослые 18 +", "A"));
        QVERIFY(adult("Movies;XXX", "A"));
        QVERIFY(adult("Эротика", "A"));
        QVERIFY(adult("", "Русская ночь"));
        QVERIFY(adult("", "Playboy TV"));
        QVERIFY(adult("", "Adult Channel"));
        QVERIFY(adult("", "A", "http://cdn.adultiptv.net/a.m3u8"));
        QVERIFY(!adult("Animation", "Adult Swim (720p)"));
        QVERIFY(!adult("Кино", "Первый +1"));
        QVERIFY(!adult("Регионы", "ТНТ 118+"));
        QVERIFY(!adult("Детские", "Мульт 6+"));
        QVERIFY(!adult("News", "Sussex TV"));
        QVERIFY(parseM3u("#EXTM3U\n#EXTINF:-1 group-title=\"XXX\",A\nhttp://s.test/a\n", QUrl("http://h.test/")).channels[0].adult);
    }

    void m3uUnsafeAddresses()
    {
        const QByteArray list = "#EXTM3U\n#EXTINF:0,A\nfile:///etc/passwd\n#EXTINF:0,B\nedl://x\n#EXTINF:0,C\nlavf://file:x\n"
                                "#EXTINF:0,D\nsub/d.ts\n#EXTINF:0 tvg-logo=\"file:///x.png\",E\nhttp://s.test/e\n";
        const Playlist remote = parseM3u(list, QUrl("https://host.test/dir/list.m3u"));
        QCOMPARE(remote.skipped, 3);
        QCOMPARE(remote.channels.size(), 2);
        QCOMPARE(remote.channels[0].url, "https://host.test/dir/sub/d.ts");
        QVERIFY(remote.channels[1].logo.isEmpty());
        const Playlist local = parseM3u(list, QUrl::fromLocalFile(QDir::tempPath() + "/list.m3u"));
        QCOMPARE(local.channels.size(), 3);
        QVERIFY(local.channels[1].url.endsWith("/sub/d.ts"));
    }

    void m3uOddInput()
    {
        QCOMPARE(parseM3u("<html><a href=\"http://x.test/\">x</a>\n</html>", QUrl("http://h.test/")).channels.size(), 0);
        QCOMPARE(parseM3u("", QUrl("http://h.test/")).channels.size(), 0);
        const Playlist hls = parseM3u("#EXTM3U\n#EXT-X-TARGETDURATION:6\n#EXTINF:6,\na.ts\n", QUrl("http://h.test/live.m3u8"));
        QCOMPARE(hls.channels.size(), 1);
        QCOMPARE(hls.channels[0].url, "http://h.test/live.m3u8");
        // Broken quoting still gives a name.
        const Playlist broken = parseM3u("#EXTINF:-1 group-title=\"News,Name\nhttp://s.test/1\n", QUrl("http://h.test/"));
        QCOMPARE(broken.channels.value(0).name, "Name");
    }

    void cp1251()
    {
        // "Ёж Россия" in Windows-1251
        const QByteArray text("\xA8\xE6 \xD0\xEE\xF1\xF1\xE8\xFF");
        QCOMPARE(decodeCp1251(text), QString::fromUtf8("Ёж Россия"));
        QCOMPARE(parseM3u("#EXTINF:0," + text + "\nhttp://s.test/1\n", QUrl("http://h.test/")).channels.value(0).name,
                 QString::fromUtf8("Ёж Россия"));
    }

    void names()
    {
        QCOMPARE(normaliseChannelName(QString::fromUtf8("Первый канал HD")), normaliseChannelName(QString::fromUtf8("ПЕРВЫЙ Канал")));
        QCOMPARE(normaliseChannelName(QString::fromUtf8("Звёзда")), normaliseChannelName(QString::fromUtf8("Звезда (FHD)")));
        QVERIFY(normaliseChannelName(QString::fromUtf8("Первый +2")) != normaliseChannelName(QString::fromUtf8("Первый")));
        QCOMPARE(normaliseChannelName("HD"), "hd");
    }

    void times()
    {
        const qint64 expected = QDateTime(QDate(2026, 12, 21), QTime(15, 30), QTimeZone::UTC).toMSecsSinceEpoch();
        QCOMPARE(parseXmltvTime(u"20261221183000 +0300"), expected);
        QCOMPARE(parseXmltvTime(u"20261221103000 -05:00"), expected);
        QCOMPARE(parseXmltvTime(u"202612211530"), expected);
        QCOMPARE(parseXmltvTime(u"garbage"), -1);
        QCOMPARE(parseXmltvTime(u"20261399000000"), -1);
    }

    void guide_data()
    {
        QTest::addColumn<int>("chunk");
        QTest::newRow("whole") << (1 << 20);
        QTest::newRow("7 bytes") << 7;
    }

    void guide()
    {
        QFETCH(int, chunk);
        XmltvParser parser(channels(), ms(10), ms(20));
        const QByteArray xml = guideXml();
        for (qsizetype i = 0; i < xml.size(); i += chunk)
            QVERIFY(parser.feed(xml.mid(i, chunk)));
        checkGuide(parser.finish());
    }

    void guideFromGzip()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("g.xml.gz");
        // Two gzip members, as produced by appending.
        const QByteArray xml = guideXml();
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(gzip(xml.left(300)));
        file.write(gzip(xml.mid(300)));
        file.close();
        XmltvParser parser(channels(), ms(10), ms(20));
        QCOMPARE(readXmltvFile(path, parser), QString());
        checkGuide(parser.finish());
    }

    void guideBroken()
    {
        QTemporaryDir dir;
        QFile file(dir.filePath("g.xml"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("<html><body>404</body></html>");
        file.close();
        XmltvParser parser(channels(), ms(10), ms(20));
        QVERIFY(!readXmltvFile(file.fileName(), parser).isEmpty());

        // Cut off in the middle: what was read before stays.
        XmltvParser cut(channels(), ms(10), ms(20));
        const QByteArray xml = guideXml();
        cut.feed(xml.left(xml.indexOf("Second")));
        QCOMPARE(cut.finish().programmes.value("one").size(), 1);
    }

private:
    static QByteArray gzip(QByteArray data)
    {
        z_stream z{};
        deflateInit2(&z, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY);
        QByteArray out(data.size() + 1024, Qt::Uninitialized);
        z.next_in = reinterpret_cast<Bytef *>(data.data());
        z.avail_in = static_cast<uInt>(data.size());
        z.next_out = reinterpret_cast<Bytef *>(out.data());
        z.avail_out = static_cast<uInt>(out.size());
        deflate(&z, Z_FINISH);
        out.truncate(static_cast<qsizetype>(z.total_out));
        deflateEnd(&z);
        return out;
    }

    static qint64 ms(int hour) { return QDateTime(QDate(2026, 12, 21), QTime(hour, 0), QTimeZone::UTC).toMSecsSinceEpoch(); }

    static QList<Channel> channels()
    {
        Channel a;
        a.name = "Whatever";
        a.tvgId = "ONE";
        Channel b;
        b.name = QString::fromUtf8("Первый канал HD");
        return {a, b};
    }

    static QByteArray guideXml()
    {
        return "<?xml version=\"1.0\" encoding=\"UTF-8\"?><!DOCTYPE tv SYSTEM \"xmltv.dtd\"><tv>"
               "<channel id=\"one\"><display-name>One</display-name></channel>"
               "<channel id=\"77\"><display-name lang=\"ru\">Первый канал</display-name></channel>"
               "<channel id=\"78\"><display-name>Unwanted</display-name></channel>"
               "<programme start=\"20261221080000 +0000\" stop=\"20261221090000 +0000\" channel=\"one\"><title>Too early</title></programme>"
               "<programme start=\"20261221100000 +0000\" channel=\"one\"><title lang=\"en\">First &amp; best</title><title lang=\"ru\">Первая</title><desc>Text</desc></programme>"
               "<programme start=\"20261221120000 +0000\" channel=\"one\"><title>Second</title></programme>"
               "<programme start=\"20261221120000 +0000\" channel=\"one\"><title>Duplicate</title></programme>"
               "<programme start=\"20261221130000 +0300\" stop=\"20261221140000 +0300\" channel=\"77\"><title>Новости</title></programme>"
               "<programme start=\"20261221100000 +0000\" stop=\"20261221110000 +0000\" channel=\"78\"><title>No</title></programme>"
               "</tv>";
    }

    static void checkGuide(const EpgData &data)
    {
        QCOMPARE(data.programmes.size(), 2);
        const QList<Programme> one = data.programmes.value("one");
        QCOMPARE(one.size(), 2);
        QCOMPARE(one[0].title, QString::fromUtf8("Первая"));
        QCOMPARE(one[0].description, "Text");
        QCOMPARE(one[0].stop, ms(12)); // closed by the next programme
        QCOMPARE(one[1].title, "Second");
        QCOMPARE(one[1].stop, ms(13));
        QCOMPARE(data.idByName.value(normaliseChannelName(QString::fromUtf8("Первый канал"))), "77");
        QCOMPARE(data.programmes.value("77").value(0).start, ms(10));
    }
};

QTEST_GUILESS_MAIN(TestParsers)
#include "tst_parsers.moc"
