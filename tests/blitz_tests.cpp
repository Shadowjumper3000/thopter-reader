#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "theme.h"

class BlitzTests : public QObject {
    Q_OBJECT

private slots:
    void pivotSitsLeftOfMiddle()
    {
        QCOMPARE(Backend::pivotIndex(""), 0);
        QCOMPARE(Backend::pivotIndex("a"), 0);
        QCOMPARE(Backend::pivotIndex("read"), 1);
        QCOMPARE(Backend::pivotIndex("reading"), 2);
        QCOMPARE(Backend::pivotIndex("extraordinarily"), 4);
    }

    void splitRejoinsLineBreakHyphens()
    {
        QCOMPARE(Backend::splitWords("  The exam-\nple is well-known.\n\nNext-\nLine"),
                 QStringList({"The", "example", "is", "well-known.", "Next-", "Line"}));
    }

    void parsesKavitaStyleFeed()
    {
        QFile feed(QFINDTESTDATA("feed.xml"));
        QVERIFY(feed.open(QIODevice::ReadOnly));
        const QByteArray xml = feed.readAll();
        const auto entries = Backend::parseFeed(xml, QUrl("https://books.example.com/api/opds/key"));
        QCOMPARE(entries.size(), 4);
        auto e = [&](int i, const char *k) { return entries[i].toMap().value(k).toString(); };
        QCOMPARE(e(0, "kind"), QString("nav"));
        QCOMPARE(e(0, "href"), QString("https://books.example.com/api/opds/key/libraries/1"));
        QCOMPARE(e(1, "title"), QString("Dune"));
        QCOMPARE(e(1, "kind"), QString("pdf"));
        QCOMPARE(e(1, "href"), QString("https://books.example.com/dl/1.pdf"));
        QCOMPARE(e(2, "kind"), QString("other"));
        QCOMPARE(e(3, "kind"), QString("nav"));
        QCOMPARE(e(3, "href"), QString("https://books.example.com/api/opds/key?pageNumber=2"));
    }

    void findsSearchTemplate()
    {
        QFile feed(QFINDTESTDATA("feed.xml")), description(QFINDTESTDATA("opensearch.xml"));
        QVERIFY(feed.open(QIODevice::ReadOnly) && description.open(QIODevice::ReadOnly));
        const QUrl base("https://books.example.com/api/opds/key");
        const QUrl link = Backend::searchLink(feed.readAll(), base);
        QCOMPARE(link, QUrl("https://books.example.com/api/opds/key/search"));
        const QString tmpl = Backend::searchTemplate(description.readAll(), link);
        QCOMPARE(Backend::fillTemplate(tmpl, " dune & co ").toString(QUrl::FullyEncoded),
                 QString("https://books.example.com/api/opds/key/series?query=dune%20%26%20co"));
    }

    void readsKavitaIdsFromDownloadLink()
    {
        const auto book = Backend::kavitaBook(QUrl("https://books.example.com/api/opds/KEY/series/9/volume/8/chapter/7/download/Flowers.pdf"));
        QCOMPARE(book.server, QUrl("https://books.example.com"));
        QCOMPARE(book.apiKey, QString("KEY"));
        QCOMPARE(book.series, 9);
        QCOMPARE(book.volume, 8);
        QCOMPARE(book.chapter, 7);
        QCOMPARE(Backend::kavitaBook(QUrl("https://example.com/other.pdf")).chapter, 0);
    }

    void opensPdfAndMapsPages()
    {
        const QString pdf = QFINDTESTDATA("sample.pdf");
        QVERIFY(!pdf.isEmpty());
        Backend backend;
        QVERIFY(backend.openFile(pdf));
        QVERIFY(backend.wordCount() > 4);
        QCOMPARE(backend.word(0), QString("Page"));
        const int second = backend.firstWordOfPage(1);
        QVERIFY(second > 0);
        QCOMPARE(backend.pageOfWord(second), 1);
        QCOMPARE(backend.pageOfWord(second - 1), 0);
    }

    void themeFallsBack()
    {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#FFD60A"));
        QVERIFY(theme.dark());
    }

    void themeReadsPalette()
    {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath("theme");
        QFile colors(dir.path() + "/theme/colors.toml");
        QVERIFY(colors.open(QIODevice::WriteOnly));
        colors.write("mode = \"light\"\naccent = \"#112233\"\nbackground = \"#fafafa\"\nforeground = \"#222222\"\n");
        colors.close();
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#112233"));
        QCOMPARE(theme.background(), QString("#fafafa"));
        QCOMPARE(theme.foreground(), QString("#222222"));
        QVERIFY(!theme.dark());
    }
};

QTEST_MAIN(BlitzTests)
#include "blitz_tests.moc"
