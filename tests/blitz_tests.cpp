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
    }
};

QTEST_MAIN(BlitzTests)
#include "blitz_tests.moc"
