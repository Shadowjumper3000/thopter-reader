#pragma once

#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <functional>
#include <QUrl>
#include <QVariantList>

// Browses an OPDS catalog (Kavita, Komga, Calibre-Web), downloads a PDF or EPUB
// into the cache, and splits its text into words for the speed reader.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString feedUrl READ feedUrl WRITE setFeedUrl NOTIFY feedUrlChanged)
    Q_PROPERTY(QVariantList entries READ entries NOTIFY entriesChanged)
    Q_PROPERTY(bool canGoBack READ canGoBack NOTIFY entriesChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(QUrl bookUrl READ bookUrl NOTIFY bookChanged)
    Q_PROPERTY(QString bookTitle READ bookTitle NOTIFY bookChanged)
    Q_PROPERTY(int wordCount READ wordCount NOTIFY bookChanged)
    Q_PROPERTY(int pageCount READ pageCount NOTIFY bookChanged)
    Q_PROPERTY(bool isEpub READ isEpub NOTIFY bookChanged)
    Q_PROPERTY(bool hasNext READ hasNext NOTIFY bookChanged)
    Q_PROPERTY(int readRevision READ readRevision NOTIFY readChanged)
    Q_PROPERTY(bool canSearch READ canSearch NOTIFY entriesChanged)

public:
    explicit Backend(QObject *parent = nullptr);

    QString feedUrl() const { return m_feedUrl; }
    void setFeedUrl(const QString &url);
    QVariantList entries() const { return m_entries; }
    bool canGoBack() const { return m_history.size() > 1; }
    bool busy() const { return m_busy; }
    QString error() const { return m_error; }
    QUrl bookUrl() const { return m_bookPath.isEmpty() ? QUrl() : QUrl::fromLocalFile(m_bookPath); }
    QString bookTitle() const { return m_bookTitle; }
    int wordCount() const { return m_words.size(); }
    int pageCount() const { return m_pageStarts.size(); }
    bool isEpub() const { return !m_sections.isEmpty(); }
    bool canSearch() const { return !m_searchUrl.isEmpty(); }

    bool hasNext() const { return nextIndex() >= 0; }

    // Marks the open chapter finished and opens the one after it.
    Q_INVOKABLE void nextChapter();
    int readRevision() const { return m_readRevision; }
    // Whether entry i is a Kavita book, which can be marked, and whether it is finished.
    Q_INVOKABLE bool canMark(int i) const;
    Q_INVOKABLE bool isRead(int i) const { return m_entries.value(i).toMap().value("read").toBool(); }
    Q_INVOKABLE void setRead(int i, bool read);
    Q_INVOKABLE void reload();
    Q_INVOKABLE void back();
    Q_INVOKABLE void activate(int index);
    Q_INVOKABLE void search(const QString &query);
    Q_INVOKABLE void saveProgress(int page);
    Q_INVOKABLE bool openFile(const QString &path, const QString &title = {});

    Q_INVOKABLE QString word(int i) const { return m_words.value(i); }
    Q_INVOKABLE int pivot(int i) const { return pivotIndex(m_words.value(i)); }
    Q_INVOKABLE double pauseFactor(int i) const;
    Q_INVOKABLE int pageOfWord(int i) const;
    Q_INVOKABLE int firstWordOfPage(int page) const;
    Q_INVOKABLE QString sectionText(int i) const { return m_sections.value(i); }
    // The sentence that starts at word i: exclusive end index and its text.
    Q_INVOKABLE int sentenceEnd(int i) const;
    Q_INVOKABLE QString text(int from, int to) const { return m_words.mid(from, to - from).join(' '); }

    static QVariantList parseFeed(const QByteArray &xml, const QUrl &base);
    static QUrl searchLink(const QByteArray &xml, const QUrl &base);
    static QString searchTemplate(const QByteArray &openSearchXml, const QUrl &base);
    static QUrl fillTemplate(const QString &searchTemplate, const QString &query);
    struct KavitaBook { QUrl server; QString apiKey; int series = 0, volume = 0, chapter = 0; };
    static KavitaBook kavitaBook(const QUrl &download);
    // Hides the Kavita API key, which sits in OPDS URLs, from errors and logs.
    static QString redact(QString text);
    static QStringList splitWords(const QString &text);
    static QStringList epubSections(const QString &path);
    static int pivotIndex(const QString &word);

signals:
    void feedUrlChanged();
    void entriesChanged();
    void busyChanged();
    void errorChanged();
    void bookChanged();
    void readChanged();
    // The page Kavita has as read for the open book, so reading resumes there.
    void progressLoaded(int page);

private:
    int nextIndex() const;
    void browse(const QUrl &url);
    void download(const QUrl &url, const QString &title, const QString &suffix, const KavitaBook &book, int gen);
    bool loadFile(const QString &path, const QString &title);
    void openDownloaded(const QString &path, const QString &title, const QUrl &href, const KavitaBook &book);
    // A Kavita book only if it lives on the server the feed came from, so its key goes nowhere else.
    KavitaBook kavitaOf(const QUrl &href) const;
    static QString origin(const QUrl &url); // scheme, host and port
    void kavita(const KavitaBook &book, const QString &path, const QByteArray &body, std::function<void(const QByteArray &)> done);
    void kavitaSend(const KavitaBook &book, const QString &path, const QByteArray &body,
                    std::function<void(const QByteArray *)> end, bool retry);
    void fetchProgress();
    void sendProgress();
    void flushProgress();
    void mark(const KavitaBook &book, bool read);
    void setBusy(bool busy);
    void setError(const QString &error);

    QNetworkAccessManager m_network;
    QString m_feedUrl;
    QList<QUrl> m_history;
    QUrl m_openHref;
    QUrl m_searchUrl;
    QString m_searchTemplate;
    QVariantList m_entries;
    bool m_busy = false;
    QString m_error;
    QString m_bookPath, m_bookTitle;
    KavitaBook m_kavitaBook;
    QByteArray m_token;
    QString m_tokenFor; // server and key the token was issued for
    QString m_feedOrigin;
    int m_openGen = 0, m_browseGen = 0;
    int m_libraryId = 0, m_pendingPage = -1;
    bool m_progressReady = false;
    QTimer m_progressTimer;
    int m_saving = 0, m_readRevision = 0;
    QStringList m_words;
    QList<int> m_pageStarts;
    QStringList m_sections;
};
