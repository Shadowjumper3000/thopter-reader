#include <QDir>
#include <QFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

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
        QCoreApplication::setOrganizationName("blitz-test");
        QCoreApplication::setApplicationName("blitz-test");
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
