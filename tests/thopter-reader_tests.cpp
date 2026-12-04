#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>
#include <private/qzipwriter_p.h>

#include "backend.h"
#include "theme.h"

class ThopterReaderTests : public QObject {
    Q_OBJECT

private slots:
    void pivotIsTheMiddleLetter()
    {
        QCOMPARE(Backend::pivotIndex(""), 0);
        QCOMPARE(Backend::pivotIndex("a"), 0);
        QCOMPARE(Backend::pivotIndex("read"), 1);
        QCOMPARE(Backend::pivotIndex("reading"), 3);
        QCOMPARE(Backend::pivotIndex("extraordinarily"), 7);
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
        QCOMPARE(entries.size(), 5);
        auto e = [&](int i, const char *k) { return entries[i].toMap().value(k).toString(); };
        QCOMPARE(e(0, "kind"), QString("nav"));
        QCOMPARE(e(0, "href"), QString("https://books.example.com/api/opds/key/libraries/1"));
        QCOMPARE(e(1, "title"), QString("Dune"));
        QCOMPARE(e(1, "kind"), QString("pdf"));
        QCOMPARE(e(1, "href"), QString("https://books.example.com/dl/1.pdf"));
        QCOMPARE(e(2, "kind"), QString("epub"));
        QCOMPARE(e(2, "title"), QString("Shadow Slave"));
        QCOMPARE(e(2, "image"), QString("https://books.example.com/cover/3"));
        QVERIFY(entries[2].toMap().value("resume").toBool() && !entries[2].toMap().value("read").toBool());
        QCOMPARE(e(3, "kind"), QString("other"));
        QCOMPARE(e(4, "kind"), QString("nav"));
        QCOMPARE(e(4, "href"), QString("https://books.example.com/api/opds/key?pageNumber=2"));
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

    void linksResolveAgainstTheRedirectedFeed()
    {
        // Stands in for the http to https redirect, which only a real request exercises.
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, this, [&server] {
            QTcpSocket *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                const bool feed = socket->readAll().startsWith("GET /final/");
                const QByteArray body = "<feed><entry><title>A</title><link rel=\"http://opds-spec.org/acquisition\" type=\"application/pdf\" href=\"a.pdf\"/></entry></feed>";
                socket->write(feed ? "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body
                                   : QByteArray("HTTP/1.1 301 Moved\r\nConnection: close\r\nLocation: /final/feed\r\nContent-Length: 0\r\n\r\n"));
                socket->disconnectFromHost();
            });
        });
        Backend backend;
        QSignalSpy loaded(&backend, &Backend::entriesChanged);
        backend.setFeedUrl(QString("http://127.0.0.1:%1/start").arg(server.serverPort()));
        backend.reload();
        QVERIFY(loaded.wait(5000));
        QCOMPARE(backend.entries().value(0).toMap().value("href").toUrl().path(), QString("/final/a.pdf"));
    }

    void quittingSendsThePendingProgress()
    {
        QStandardPaths::setTestModeEnabled(true);
        QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation)).removeRecursively();
        QFile pdf(QFINDTESTDATA("sample.pdf"));
        QVERIFY(pdf.open(QIODevice::ReadOnly));
        const QByteArray book = pdf.readAll();
        QByteArray saved, marks;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, this, [&] {
            QTcpSocket *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
                const QByteArray request = socket->peek(65536);
                const int head = request.indexOf("\r\n\r\n");
                if (request.startsWith("POST /api/reader/") && !request.endsWith('}'))
                    return;
                socket->readAll();
                QByteArray body = "{\"token\":\"t\",\"libraryId\":3,\"pageNum\":0}";
                if (request.startsWith("GET /feed"))
                {
                    body = "<feed>";
                    for (const char *ids : {"1/volume/2/chapter/4", "1/volume/2/chapter/3", "1/volume/2/chapter/4", "9/volume/2/chapter/5"})
                        body += "<entry><title>A</title><link rel=\"http://opds-spec.org/acquisition\" type=\"application/pdf\" "
                                "href=\"/api/opds/k/series/" + QByteArray(ids) + "/download/a.pdf\"/></entry>";
                    body += "</feed>";
                }
                else if (request.startsWith("GET /api/opds"))
                    body = book;
                else if (request.startsWith("POST /api/reader/mark"))
                    marks += request.left(request.indexOf(" HTTP")) + request.mid(head + 4) + "\n";
                else if (request.startsWith("POST /api/reader/progress"))
                    saved = request.mid(head + 4);
                socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                socket->disconnectFromHost();
            });
        });
        Backend backend;
        QSignalSpy loaded(&backend, &Backend::entriesChanged), opened(&backend, &Backend::bookChanged);
        backend.setFeedUrl(QString("http://127.0.0.1:%1/feed").arg(server.serverPort()));
        backend.reload();
        QVERIFY(loaded.wait(5000));
        backend.activate(1); // chapter 3
        QVERIFY(opened.wait(5000));
        QVERIFY(backend.hasNext()); // pressed at once, before any progress is fetched
        backend.nextChapter();
        QTRY_VERIFY(marks.contains("mark-multiple-read{\"chapterIds\":[3],\"seriesId\":1"));
        QTRY_COMPARE(opened.count(), 2);
        QVERIFY(!backend.hasNext()); // only another series follows chapter 4
        QSignalSpy marked(&backend, &Backend::readChanged);
        backend.setRead(1, true);
        QVERIFY(marked.wait(5000));
        QVERIFY(backend.isRead(1));
        backend.setRead(1, false);
        QVERIFY(marked.wait(5000));
        QVERIFY(!backend.isRead(1) && marks.contains("mark-multiple-unread"));
        saved.clear();
        QTest::qWait(500);
        backend.saveProgress(backend.pageCount());
        QVERIFY(saved.isEmpty());
        QMetaObject::invokeMethod(qApp, "aboutToQuit", Qt::DirectConnection);
        QVERIFY(saved.contains("\"pageNum\":" + QByteArray::number(backend.pageCount())));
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

    void opensEpubInSpineOrder()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("book.EPUB");
        {
            QZipWriter zip(path);
            zip.addFile("mimetype", QByteArray("application/epub+zip"));
            zip.addFile("META-INF/container.xml", QByteArray("<container><rootfiles><rootfile full-path=\"OPS/content.opf\"/></rootfiles></container>"));
            zip.addFile("OPS/content.opf", QByteArray("<package><manifest>"
                "<item id=\"a\" href=\"text/one%20a.xhtml\"/><item id=\"b\" href=\"text/two.xhtml\"/><item id=\"c\" href=\"cover.xhtml\"/>"
                "</manifest><spine><itemref idref=\"c\"/><itemref idref=\"b\"/><itemref idref=\"a\"/></spine></package>"));
            zip.addFile("OPS/cover.xhtml", QByteArray("<html><body><img src=\"c.png\"/></body></html>"));
            zip.addFile("OPS/text/two.xhtml", QByteArray("<html><head><title>Hidden</title><style>p{}</style></head><body><p>Second&nbsp;caf\xc3\xa9</p><p>&amp; more</p></body></html>"));
            zip.addFile("OPS/text/one a.xhtml", QByteArray("<html><body><p>Third.</p></body></html>"));
        }
        Backend backend;
        QVERIFY(backend.openFile(path));
        QVERIFY(backend.isEpub());
        QCOMPARE(backend.pageCount(), 3);
        QCOMPARE(backend.wordCount(), 5);
        QCOMPARE(backend.word(0), QString("Second"));
        QCOMPARE(backend.word(1), QString::fromUtf8("caf\xc3\xa9"));
        QCOMPARE(backend.word(2), QString("&"));
        QCOMPARE(backend.word(3), QString("more"));
        QCOMPARE(backend.firstWordOfPage(2), 4);
        QCOMPARE(backend.pageOfWord(0), 1);
        QCOMPARE(backend.sectionText(0), QString());
        QVERIFY(backend.sectionText(1).contains("\n\n"));
        QVERIFY(!backend.sectionText(1).contains("Hidden"));

        // Opening a PDF afterwards must not stay in EPUB mode.
        QVERIFY(backend.openFile(QFINDTESTDATA("sample.pdf")));
        QVERIFY(!backend.isEpub());
    }

    void rejectsFileThatIsNotAnEpub()
    {
        QTemporaryDir dir;
        QFile file(dir.filePath("bad.epub"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("not a zip");
        file.close();
        Backend backend;
        QVERIFY(!backend.openFile(file.fileName()));
        QVERIFY(!backend.error().isEmpty());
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

QTEST_MAIN(ThopterReaderTests)
#include "thopter-reader_tests.moc"
