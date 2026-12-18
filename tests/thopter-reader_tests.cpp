#include <QDir>
#include <QFile>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>
#include <functional>
#include <private/qzipwriter_p.h>

#include "backend.h"
#include "theme.h"
#include "tts/tts.h"

// Records what would be spoken; finish() plays the chunk to its end.
class FakeEngine : public TtsEngine {
public:
    QStringList spoken;
    QList<double> wpms;
    int stops = 0;
    void speak(const QString &text, double wpm) override { spoken << text; wpms << wpm; }
    void stop() override { ++stops; }
    void finish() { emit finished(); }
};

// A scripted HTTP server. The handler gets the whole request and answers {status, body};
// status 0 holds the answer (200) until release().
struct FakeServer {
    QTcpServer server;
    QList<QByteArray> requests;
    QList<QPair<QTcpSocket *, QByteArray>> held;
    std::function<QPair<int, QByteArray>(const QByteArray &)> handle;

    FakeServer(QObject *parent)
    {
        QVERIFY2(server.listen(QHostAddress::LocalHost), "listen");
        QObject::connect(&server, &QTcpServer::newConnection, parent, [this] {
            QTcpSocket *socket = server.nextPendingConnection();
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                const QByteArray request = socket->peek(65536);
                const int head = request.indexOf("\r\n\r\n");
                if (head < 0)
                    return;
                const int at = request.toLower().indexOf("content-length: ");
                const int length = at < 0 ? 0 : request.mid(at + 16, 10).split('\r')[0].toInt();
                if (request.size() < head + 4 + length)
                    return;
                socket->readAll();
                requests << request;
                const auto answer = handle(request);
                if (answer.first == 0)
                    held << qMakePair(socket, answer.second);
                else
                    send(socket, answer.first, answer.second);
            });
        });
    }
    static void send(QTcpSocket *socket, int status, const QByteArray &body)
    {
        // A body starting with "Location: " becomes a header, for redirects.
        const bool redirect = body.startsWith("Location: ");
        socket->write("HTTP/1.1 " + QByteArray::number(status) + " X\r\nConnection: close\r\n" + (redirect ? body + "\r\n" : QByteArray())
                      + "Content-Length: " + QByteArray::number(redirect ? 0 : body.size()) + "\r\n\r\n" + (redirect ? QByteArray() : body));
        socket->disconnectFromHost();
    }
    void release()
    {
        for (const auto &h : std::as_const(held))
            send(h.first, 200, h.second);
        held.clear();
    }
    QString root() const { return QString("http://127.0.0.1:%1").arg(server.serverPort()); }
    int count(const QByteArray &prefix) const
    {
        int n = 0;
        for (const QByteArray &r : requests)
            n += r.startsWith(prefix);
        return n;
    }
    // The first line and body of the requests starting with prefix.
    QByteArray bodies(const QByteArray &prefix) const
    {
        QByteArray all;
        for (const QByteArray &r : requests)
            if (r.startsWith(prefix))
                all += r.left(r.indexOf(" HTTP")) + r.mid(r.indexOf("\r\n\r\n") + 4) + "\n";
        return all;
    }
};

static QByteArray feedOf(const QStringList &hrefs, const char *type = "application/pdf")
{
    QByteArray body = "<feed>";
    for (const QString &href : hrefs)
        body += "<entry><title>A</title><link rel=\"http://opds-spec.org/acquisition\" type=\"" + QByteArray(type)
                + "\" href=\"" + href.toUtf8() + "\"/></entry>";
    return body + "</feed>";
}

static QString chapterLink(int chapter, const QString &host = {}, const QString &key = "k")
{
    return host + "/api/opds/" + key + "/series/1/volume/2/chapter/" + QString::number(chapter) + "/download/a.pdf";
}

static QByteArray samplePdf()
{
    QFile pdf(QFINDTESTDATA("sample.pdf"));
    return pdf.open(QIODevice::ReadOnly) ? pdf.readAll() : QByteArray();
}

class ThopterReaderTests : public QObject {
    Q_OBJECT

private:
    // Answers like Kavita; extra gives each test its own twist and may claim a request first.
    void kavitaHandler(FakeServer &fake, const QByteArray &feed, std::function<QPair<int, QByteArray>(const QByteArray &)> extra = {})
    {
        const QByteArray pdf = samplePdf();
        fake.handle = [feed, pdf, extra](const QByteArray &r) -> QPair<int, QByteArray> {
            if (extra) {
                const auto answer = extra(r);
                if (answer.first != -1)
                    return answer;
            }
            if (r.startsWith("GET /feed"))
                return {200, feed};
            if (r.startsWith("GET /api/opds"))
                return {200, pdf};
            return {200, "{\"token\":\"t\",\"libraryId\":3,\"pageNum\":0}"};
        };
    }
    void freshCache()
    {
        QStandardPaths::setTestModeEnabled(true);
        QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation)).removeRecursively();
    }
    void loadFeed(Backend &backend, FakeServer &fake)
    {
        QSignalSpy loaded(&backend, &Backend::entriesChanged);
        backend.setFeedUrl(fake.root() + "/feed");
        backend.reload();
        QVERIFY(loaded.wait(5000));
    }
    void quit() { QMetaObject::invokeMethod(qApp, "aboutToQuit", Qt::DirectConnection); }

private slots:
    void failedNextChapterKeepsTheOldBook()
    {
        freshCache();
        FakeServer fake(this);
        kavitaHandler(fake, feedOf({chapterLink(3), chapterLink(4)}), [](const QByteArray &r) -> QPair<int, QByteArray> {
            return r.contains("chapter/4/download") ? qMakePair(404, QByteArray()) : qMakePair(-1, QByteArray());
        });
        Backend backend;
        loadFeed(backend, fake);
        QSignalSpy opened(&backend, &Backend::bookChanged);
        backend.activate(0);
        QVERIFY(opened.wait(5000));
        QTest::qWait(300);
        backend.nextChapter();
        QTRY_VERIFY(!backend.error().isEmpty());
        QTest::qWait(200);
        QCOMPARE(opened.count(), 1);
        QVERIFY(backend.hasNext());
        QVERIFY(!fake.bodies("POST /api/reader/mark").contains("[4]"));
        backend.saveProgress(1);
        quit();
        QVERIFY(fake.bodies("POST /api/reader/progress").contains("\"chapterId\":3"));
    }

    void overlappingDownloadsEndOnTheLastClick()
    {
        freshCache();
        FakeServer fake(this);
        kavitaHandler(fake, feedOf({chapterLink(3), chapterLink(4)}), [](const QByteArray &r) -> QPair<int, QByteArray> {
            return r.contains("chapter/3/download") ? qMakePair(0, samplePdf()) : qMakePair(-1, QByteArray());
        });
        Backend backend;
        loadFeed(backend, fake);
        QSignalSpy opened(&backend, &Backend::bookChanged);
        backend.activate(0); // slow
        backend.activate(1);
        QVERIFY(opened.wait(5000));
        QTest::qWait(300);
        fake.release();
        QTest::qWait(300);
        QCOMPARE(opened.count(), 1);
        QVERIFY(!backend.hasNext()); // chapter 4 is the last
        backend.saveProgress(1);
        quit();
        QVERIFY(fake.bodies("POST /api/reader/progress").contains("\"chapterId\":4"));
        QVERIFY(!fake.bodies("POST /api/reader/progress").contains("\"chapterId\":3"));
    }

    void bookOnAnotherHostIsNotKavita()
    {
        freshCache();
        FakeServer fake(this);
        kavitaHandler(fake, feedOf({chapterLink(3, "http://localhost:" + QString::number(fake.server.serverPort()))}));
        Backend backend;
        loadFeed(backend, fake);
        QVERIFY(!backend.canMark(0));
        backend.setRead(0, true);
        QSignalSpy opened(&backend, &Backend::bookChanged);
        backend.activate(0);
        QVERIFY(opened.wait(5000));
        backend.saveProgress(1);
        QTest::qWait(300);
        quit();
        QCOMPARE(fake.count("GET /api/opds"), 1);
        QCOMPARE(fake.count("POST"), 0);
        for (const QByteArray &r : fake.requests)
            QVERIFY(!r.contains("Authorization"));
    }

    void retriesOnceAfterA401()
    {
        freshCache();
        FakeServer fake(this);
        int signIns = 0;
        kavitaHandler(fake, feedOf({chapterLink(3)}), [&signIns](const QByteArray &r) -> QPair<int, QByteArray> {
            if (r.startsWith("POST /api/plugin/authenticate"))
                return {200, ++signIns == 1 ? "{\"token\":\"old\"}" : "{\"token\":\"new\"}"};
            if (r.startsWith("POST /api/reader/mark"))
                return r.contains("Bearer new") ? qMakePair(200, QByteArray("{}")) : qMakePair(401, QByteArray());
            return {-1, {}};
        });
        Backend backend;
        loadFeed(backend, fake);
        QSignalSpy marked(&backend, &Backend::readChanged);
        backend.setRead(0, true);
        QVERIFY(marked.wait(5000));
        QCOMPARE(signIns, 2);
        QVERIFY(backend.isRead(0));
    }

    void errorsDoNotShowTheApiKey()
    {
        freshCache();
        FakeServer fake(this);
        kavitaHandler(fake, feedOf({chapterLink(3, {}, "SECRETKEY")}), [](const QByteArray &r) -> QPair<int, QByteArray> {
            return r.startsWith("GET /api/opds") ? qMakePair(404, QByteArray()) : qMakePair(-1, QByteArray());
        });
        Backend backend;
        loadFeed(backend, fake);
        backend.activate(0);
        QTRY_VERIFY(!backend.error().isEmpty());
        QVERIFY2(!backend.error().contains("SECRETKEY"), qPrintable(backend.error()));
        QCOMPARE(Backend::redact("x/api/opds/KEY/series?apiKey=KEY&a=b"), QString::fromUtf8("x/api/opds/\u2026/series?apiKey=\u2026&a=b"));
    }

    void failedOpenRemovesTheCacheFile()
    {
        freshCache();
        FakeServer fake(this);
        kavitaHandler(fake, feedOf({"/api/opds/k/series/1/volume/2/chapter/3/download/a.epub"}, "application/epub+zip"),
                      [](const QByteArray &r) -> QPair<int, QByteArray> {
            return r.startsWith("GET /api/opds") ? qMakePair(200, QByteArray("not a zip")) : qMakePair(-1, QByteArray());
        });
        Backend backend;
        loadFeed(backend, fake);
        backend.activate(0);
        QTRY_VERIFY(!backend.error().isEmpty());
        QVERIFY(QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation)).entryList(QDir::Files).isEmpty());
    }

    void redactIgnoresCase()
    {
        QCOMPARE(Backend::redact("a?APIKEY=KEY&b ApiKey=K2"), QString::fromUtf8("a?apiKey=\u2026&b apiKey=\u2026"));
    }

    void late401DoesNotDropANewerToken()
    {
        freshCache();
        FakeServer fake(this);
        int signIns = 0;
        kavitaHandler(fake, feedOf({chapterLink(3), chapterLink(4)}), [&signIns](const QByteArray &r) -> QPair<int, QByteArray> {
            if (r.startsWith("POST /api/plugin/authenticate"))
                return {200, ++signIns == 1 ? "{\"token\":\"old\"}" : "{\"token\":\"new\"}"};
            if (r.startsWith("POST /api/reader/mark"))
                return r.contains("Bearer new") ? qMakePair(200, QByteArray("{}")) : qMakePair(401, QByteArray());
            return {-1, {}};
        });
        Backend backend;
        loadFeed(backend, fake);
        QSignalSpy marked(&backend, &Backend::readChanged);
        backend.setRead(0, true);
        backend.setRead(1, true); // both go out with the old token, both get 401
        QTRY_COMPARE(marked.count(), 2);
        QCOMPARE(signIns, 2); // the second 401 must not force a third sign-in
    }

    void bookOnAnotherPortIsNotKavita()
    {
        freshCache();
        FakeServer fake(this), other(this);
        kavitaHandler(fake, feedOf({chapterLink(3, other.root())}));
        Backend backend;
        loadFeed(backend, fake);
        QVERIFY(!backend.canMark(0));
    }

    void staleSearchDescriptionIsDropped()
    {
        freshCache();
        FakeServer fake(this);
        const QByteArray root = "<feed><link rel=\"search\" href=\"/os.xml\"/>" + feedOf({chapterLink(3)}).mid(6);
        kavitaHandler(fake, root, [](const QByteArray &r) -> QPair<int, QByteArray> {
            if (r.startsWith("GET /os.xml"))
                return {0, "<OpenSearchDescription><Url type=\"application/atom+xml\" template=\"/feed?q={searchTerms}\"/></OpenSearchDescription>"};
            return {-1, {}};
        });
        Backend backend;
        loadFeed(backend, fake);
        QVERIFY(backend.canSearch());
        backend.search("x"); // slow description
        QTRY_VERIFY(!fake.held.isEmpty());
        backend.reload(); // newer browse
        QTRY_VERIFY(!backend.busy() && fake.count("GET /feed") == 2);
        QSignalSpy entries(&backend, &Backend::entriesChanged);
        fake.release();
        QTest::qWait(300);
        QCOMPARE(entries.count(), 0); // the stale search must not browse
        QCOMPARE(fake.count("GET /feed"), 2);
    }

    void kavitaCallsDoNotFollowRedirectsToAnotherOrigin()
    {
        freshCache();
        FakeServer fake(this), other(this);
        kavitaHandler(fake, feedOf({chapterLink(3)}), [&other](const QByteArray &r) -> QPair<int, QByteArray> {
            if (r.startsWith("POST /api/"))
                return {302, "Location: " + other.root().toUtf8() + "/x"};
            return {-1, {}};
        });
        other.handle = [](const QByteArray &) -> QPair<int, QByteArray> { return {200, "{\"token\":\"t\"}"}; };
        Backend backend;
        loadFeed(backend, fake);
        backend.setRead(0, true);
        QTRY_VERIFY(!backend.error().isEmpty());
        QTest::qWait(300);
        QVERIFY(other.requests.isEmpty());
    }

    void quittingRightAfterSetReadStillSendsIt()
    {
        freshCache();
        FakeServer fake(this);
        kavitaHandler(fake, feedOf({chapterLink(3)}));
        Backend backend;
        loadFeed(backend, fake);
        backend.setRead(0, true); // no token yet, so it signs in first
        quit();
        QVERIFY(fake.bodies("POST /api/reader/mark").contains("mark-multiple-read"));
    }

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
        QTRY_VERIFY(backend.isRead(1)); // the mark from nextChapter lands before the manual ones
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

    void voiceCatalogHasSeveralVoicesAndTracksInstalls()
    {
        const auto voices = VoiceStore::catalog();
        QVERIFY(voices.size() >= 3);
        QTemporaryDir dir;
        VoiceStore store(dir.path());
        const QString id = voices[0].id;
        QVERIFY(!store.installed(id));
        for (const QString &path : {store.modelPath(id), store.modelPath(id) + ".json"}) {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
        }
        QVERIFY(store.installed(id));
        QVERIFY(!store.installed(voices[1].id));
        QVERIFY(VoiceStore::url(voices[0], true).toString().endsWith(id + ".onnx.json"));
    }

    void speechRateFollowsWpm()
    {
        QCOMPARE(Tts::lengthScale(170), 1.0);
        QVERIFY(Tts::lengthScale(100) > 1.0);
        QVERIFY(Tts::lengthScale(300) < 1.0);
        QCOMPARE(Tts::lengthScale(1000), 0.4);
        QCOMPARE(Tts::spdRate(170), 0);
        QCOMPARE(Tts::spdRate(1000), 100);
        QVERIFY(Tts::spdRate(100) < 0);
        QCOMPARE(Tts::spdRate(1), -99);
    }

    void chunksIntoSentences()
    {
        const QStringList w = Backend::splitWords("Hi there. \"Really?\" he said and left! Then no end");
        QCOMPARE(Tts::sentenceEnd(w, 0), 2);
        QCOMPARE(Tts::sentenceEnd(w, 2), 3);
        QCOMPARE(Tts::sentenceEnd(w, 3), 7);
        QCOMPARE(Tts::sentenceEnd(w, 7), int(w.size()));
        QCOMPARE(Tts::sentenceEnd(w, 7, 2), 9);
        QCOMPARE(Tts::sentenceEnd(w, int(w.size()) - 1), int(w.size()));
    }

    void speechUsesEngineAndPersistsChoices()
    {
        QCoreApplication::setOrganizationName("thopter-reader-test");
        QCoreApplication::setApplicationName("thopter-reader-test");
        QStandardPaths::setTestModeEnabled(true);
        QSettings().clear();
        QTemporaryDir dir;
        auto *engine = new FakeEngine;
        {
            Tts tts(dir.path(), engine);
            tts.speak("ignored while off", 300);
            QVERIFY(engine->spoken.isEmpty());
            tts.setEnabled(true);
            tts.setVoice("en_GB-alan-medium");
            tts.setVoice("no-such-voice");
            QCOMPARE(tts.voice(), QString("en_GB-alan-medium"));
            tts.speak("Hello world.", 300);
            QCOMPARE(engine->spoken, QStringList({"Hello world."}));
            QCOMPARE(engine->wpms.first(), 300.0);
            QSignalSpy done(&tts, &Tts::finished);
            engine->finish();
            QCOMPARE(done.count(), 1);
            tts.setEnabled(false);
            QVERIFY(engine->stops >= 1);
        }
        Tts again(dir.path(), new FakeEngine);
        QCOMPARE(again.voice(), QString("en_GB-alan-medium"));
        QVERIFY(!again.enabled());
        QSettings().clear();
    }

    void detectsLocalVoicesAndRuntime()
    {
        QCoreApplication::setOrganizationName("thopter-reader-test");
        QCoreApplication::setApplicationName("thopter-reader-test");
        QStandardPaths::setTestModeEnabled(true);
        QSettings().clear();
        QTemporaryDir dir;
        const QString voices = dir.path() + "/voices", runtime = dir.path() + "/piper-runtime";
        QVERIFY(QDir().mkpath(voices));
        auto touch = [](const QString &path) {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
        };
        touch(voices + "/custom-voice.onnx");
        touch(voices + "/custom-voice.onnx.json");
        touch(voices + "/half.onnx"); // no config: not installed
        VoiceStore store(voices);
        QCOMPARE(store.onDisk(), QStringList({"custom-voice"}));

        // path resolution: no runtime until the binary exists and is executable
        QVERIFY(Tts::runtimeBinary(runtime).isEmpty());
        QVERIFY(QDir().mkpath(runtime + "/piper"));
        touch(runtime + "/piper/piper");
        QVERIFY(Tts::runtimeBinary(runtime).isEmpty());
        QVERIFY(QFile::setPermissions(runtime + "/piper/piper", QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        QCOMPARE(Tts::runtimeBinary(runtime), runtime + "/piper/piper");

        // saved voice is the (missing) catalog default; the installed one wins
        Tts tts(voices, new FakeEngine, nullptr, runtime);
        QCOMPARE(tts.voice(), QString("custom-voice"));
        QCOMPARE(tts.piperBinary(), runtime + "/piper/piper");
        QVERIFY(tts.runtimeInstalled());
        bool listed = false;
        for (const QVariant &v : tts.voices())
            listed |= v.toMap()["id"].toString() == "custom-voice" && v.toMap()["installed"].toBool();
        QVERIFY(listed);

        // an installed voice with a runtime present is a synchronous no-op: no request is made
        const QString id = VoiceStore::catalog().first().id;
        touch(store.modelPath(id));
        touch(store.modelPath(id) + ".json");
        QSignalSpy changed(&tts, &Tts::voicesChanged);
        tts.download(id);
        QCOMPARE(changed.count(), 1);
        QVERIFY(tts.status().isEmpty());
        QSettings().clear();
    }

    void archGuard()
    {
        QVERIFY(Tts::archSupported("x86_64"));
        QVERIFY(!Tts::archSupported("arm64"));
        QVERIFY(!Tts::archSupported("aarch64"));
        QVERIFY(!Tts::archSupported(""));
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
