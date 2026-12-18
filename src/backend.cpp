#include "backend.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QPdfDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTextDocument>
#include <QXmlStreamReader>
#include <private/qzipreader_p.h>
#include <algorithm>

#include "tts/tts.h"

Backend::Backend(QObject *parent) : QObject(parent) {
    m_feedUrl = QSettings().value("feedUrl").toString();
    // Pages turn every few seconds at speed, so send only once reading settles.
    m_progressTimer.setSingleShot(true);
    m_progressTimer.setInterval(1500);
    connect(&m_progressTimer, &QTimer::timeout, this, &Backend::sendProgress);
    // Closing right after the last word must not lose that save.
    if (QCoreApplication::instance())
        connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, [this] {
            flushProgress();
            QDeadlineTimer deadline(3000);
            while (m_saving > 0 && !deadline.hasExpired())
                QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);
        });
}

void Backend::setFeedUrl(const QString &url) {
    if (url == m_feedUrl)
        return;
    m_feedUrl = url;
    QSettings().setValue("feedUrl", url);
    emit feedUrlChanged();
}

void Backend::reload() {
    m_history.clear();
    m_entries.clear();
    m_searchUrl.clear();
    m_searchTemplate.clear();
    const QUrl url = QUrl::fromUserInput(m_feedUrl);
    if (!url.isValid() || m_feedUrl.isEmpty())
        return setError(tr("Enter your OPDS feed URL."));
    browse(url);
}

void Backend::back() {
    if (m_history.size() < 2)
        return;
    m_history.removeLast();
    browse(m_history.takeLast());
}

void Backend::activate(int index) {
    const QVariantMap entry = m_entries.value(index).toMap();
    const QUrl href = entry.value("href").toUrl();
    const QString kind = entry.value("kind").toString();
    if (kind == "nav")
        browse(href);
    else if (kind == "pdf" || kind == "epub") {
        // Nothing of the open book changes until the new one has really opened.
        download(href, entry.value("title").toString(), kind, kavitaOf(href), ++m_openGen);
    }
    else
        setError(tr("Only PDFs and EPUBs can be read, this book is %1.").arg(entry.value("type").toString()));
}

// The book listed after the open one; for Kavita, only within the same series.
// shortcut: only looks at the loaded list, so no next at the end of a feed page or
// from a mixed list like On Deck; fetch the series feed if that bites.
int Backend::nextIndex() const {
    const int chapter = kavitaOf(m_openHref).chapter, series = kavitaOf(m_openHref).series;
    // From the back: Kavita repeats the current chapter at the top as "Continue Reading".
    int i = m_entries.size() - 1;
    for (; i >= 0; --i) {
        const QUrl href = m_entries[i].toMap().value("href").toUrl();
        if (chapter ? kavitaOf(href).chapter == chapter : href == m_openHref)
            break;
    }
    if (i < 0)
        return -1;
    for (++i; i < m_entries.size(); ++i) {
        const QVariantMap entry = m_entries[i].toMap();
        const QString kind = entry.value("kind").toString();
        if ((kind == "pdf" || kind == "epub") && kavitaOf(entry.value("href").toUrl()).series == series)
            return i;
    }
    return -1;
}

void Backend::nextChapter() {
    const int next = nextIndex();
    if (next < 0)
        return;
    m_progressTimer.stop(); // an older page must not land after the mark
    mark(m_kavitaBook, true);
    activate(next);
}

void Backend::search(const QString &query) {
    if (query.trimmed().isEmpty() || m_searchUrl.isEmpty())
        return;
    // OPDS points either straight at a URL template or at an OpenSearch
    // description that holds the template; fetch that once and keep it.
    const QString direct = m_searchUrl.toString();
    if (m_searchTemplate.isEmpty() && (direct.contains("{searchTerms}") || direct.contains("%7BsearchTerms%7D")))
        m_searchTemplate = direct;
    if (!m_searchTemplate.isEmpty())
        return browse(fillTemplate(m_searchTemplate, query));

    setBusy(true);
    setError({});
    const int gen = ++m_browseGen;
    QNetworkReply *reply = m_network.get(QNetworkRequest(m_searchUrl));
    connect(reply, &QNetworkReply::finished, this, [this, reply, query, gen] {
        reply->deleteLater();
        if (gen != m_browseGen) // a newer browse owns the busy state
            return;
        setBusy(false);
        if (reply->error() != QNetworkReply::NoError)
            return setError(reply->errorString());
        m_searchTemplate = searchTemplate(reply->readAll(), m_searchUrl);
        if (m_searchTemplate.isEmpty())
            return setError(tr("This library does not offer search."));
        browse(fillTemplate(m_searchTemplate, query));
    });
}

void Backend::browse(const QUrl &url) {
    setBusy(true);
    setError({});
    const int gen = ++m_browseGen;
    QNetworkReply *reply = m_network.get(QNetworkRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, url, gen] {
        reply->deleteLater();
        if (gen != m_browseGen) // a newer browse is in flight and owns the busy state
            return;
        setBusy(false);
        if (reply->error() != QNetworkReply::NoError)
            return setError(reply->errorString());
        const QByteArray xml = reply->readAll();
        // Links resolve against where the feed really came from. Following them from an
        // http:// feed URL would hit the https redirect every time, and a redirect turns
        // the POSTs of the Kavita API into GETs.
        const QVariantList entries = parseFeed(xml, reply->url());
        if (entries.isEmpty()) {
            // An empty section (On Deck before reading anything) is normal, so
            // say so and stay on the list the user came from.
            setError(xml.contains("<feed") ? tr("Nothing in there yet.") : tr("That address is not an OPDS feed."));
            if (!m_entries.isEmpty())
                return;
        }
        m_history.append(url);
        m_feedOrigin = origin(reply->url());
        // The search link lives on the root feed, so keep it while browsing deeper.
        if (m_searchUrl.isEmpty())
            m_searchUrl = searchLink(xml, reply->url());
        m_entries = entries;
        emit entriesChanged();
    });
}

void Backend::download(const QUrl &url, const QString &title, const QString &suffix, const KavitaBook &book, int gen) {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    QDir().mkpath(dir);
    const QString path = dir + "/" + QCryptographicHash::hash(url.toEncoded(), QCryptographicHash::Sha1).toHex() + "." + suffix;
    if (QFileInfo::exists(path)) {
        setBusy(false); // a download this replaces is dropped and would never clear it
        openDownloaded(path, title, url, book);
        return;
    }

    setBusy(true);
    setError({});
    QNetworkReply *reply = m_network.get(QNetworkRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, path, title, url, book, gen] {
        reply->deleteLater();
        if (gen != m_openGen) // the user has clicked another book since
            return;
        setBusy(false);
        if (reply->error() != QNetworkReply::NoError)
            return setError(reply->errorString());
        // Written beside the target and renamed, so a failed download never
        // leaves a half file that the cache would later treat as the book.
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(reply->readAll()) < 0 || !file.commit())
            return setError(tr("Could not save the book: %1").arg(file.errorString()));
        openDownloaded(path, title, url, book);
    });
}

// The one place a book becomes the open one. On failure the old book and its state stay.
void Backend::openDownloaded(const QString &path, const QString &title, const QUrl &href, const KavitaBook &book) {
    if (!loadFile(path, title)) {
        QFile::remove(path); // a bad file must not be served from the cache again
        return;
    }
    flushProgress(); // the old book's last page, still under the old state
    m_openHref = href;
    m_kavitaBook = book;
    m_libraryId = 0;
    m_progressReady = false;
    m_pendingPage = -1;
    emit bookChanged();
    fetchProgress();
}

bool Backend::openFile(const QString &path, const QString &title) {
    if (!loadFile(path, title))
        return false;
    m_pendingPage = -1; // a page of the previous book
    emit bookChanged();
    return true;
}

// shortcut: text is extracted on the UI thread, so a huge book freezes the window
// for a moment; move to QtConcurrent if that gets annoying.
bool Backend::loadFile(const QString &path, const QString &title) {
    QStringList pages;
    const bool epub = QFileInfo(path).suffix().compare("epub", Qt::CaseInsensitive) == 0;
    if (epub) {
        pages = epubSections(path);
        if (pages.isEmpty()) {
            setError(tr("Could not open %1 as an EPUB.").arg(QFileInfo(path).fileName()));
            return false;
        }
    } else {
        QPdfDocument doc;
        if (doc.load(path) != QPdfDocument::Error::None) {
            setError(tr("Could not open %1 as a PDF.").arg(QFileInfo(path).fileName()));
            return false;
        }
        for (int page = 0; page < doc.pageCount(); ++page)
            pages.append(doc.getAllText(page).text());
    }
    m_words.clear();
    m_pageStarts.clear();
    m_sections = epub ? pages : QStringList();
    for (const QString &page : pages) {
        m_pageStarts.append(m_words.size());
        m_words += splitWords(page);
    }
    if (m_words.isEmpty())
        setError(epub ? tr("This EPUB has no text.") : tr("This PDF has no text layer (a scan?), so only normal reading works."));
    else
        setError({});
    m_bookPath = QFileInfo(path).absoluteFilePath();
    m_bookTitle = title.isEmpty() ? QFileInfo(path).completeBaseName() : title;
    return true;
}

// The plain text of each spine item, in reading order. Each one counts as a
// page, which is also how Kavita numbers an EPUB's reading progress. Empty when
// the file is not a readable EPUB.
QStringList Backend::epubSections(const QString &path) {
    QZipReader zip(path);
    if (!zip.isReadable())
        return {};
    QString opfPath;
    QXmlStreamReader container(zip.fileData("META-INF/container.xml"));
    while (!container.atEnd() && opfPath.isEmpty())
        if (container.readNext() == QXmlStreamReader::StartElement && container.name() == u"rootfile")
            opfPath = container.attributes().value("full-path").toString();
    if (opfPath.isEmpty())
        return {};

    const QString opfDir = QFileInfo(opfPath).path() + "/";
    QHash<QString, QString> manifest;
    QStringList spine;
    QXmlStreamReader opf(zip.fileData(opfPath));
    while (!opf.atEnd()) {
        if (opf.readNext() != QXmlStreamReader::StartElement)
            continue;
        const auto a = opf.attributes();
        if (opf.name() == u"item")
            manifest.insert(a.value("id").toString(), a.value("href").toString());
        else if (opf.name() == u"itemref")
            spine.append(a.value("idref").toString());
    }

    QStringList sections;
    for (const QString &id : spine) {
        const QString file = QDir::cleanPath(opfDir + QUrl::fromPercentEncoding(manifest.value(id).toUtf8()));
        // shortcut: assumes UTF-8, as nearly all EPUBs are; decode by the XML header if a UTF-16 book turns up.
        // QTextDocument rather than an XML parser, as books use HTML entities like &nbsp; that XML rejects.
        QTextDocument html;
        html.setHtml(QString::fromUtf8(zip.fileData(file)));
        // Images come through as a placeholder character that would flash as a word.
        sections.append(html.toPlainText().remove(QChar::ObjectReplacementCharacter).replace(QChar('\n'), "\n\n"));
    }
    return sections;
}

// Kavita's OPDS download links carry the ids its reading-progress API wants:
// <server>/api/opds/<api key>/series/<id>/volume/<id>/chapter/<id>/download/...
Backend::KavitaBook Backend::kavitaBook(const QUrl &download) {
    static const QRegularExpression link(R"re(^(.*)/api/opds/([^/]+)/series/(\d+)/volume/(\d+)/chapter/(\d+)/)re");
    const auto m = link.match(download.toString());
    if (!m.hasMatch())
        return {};
    return {QUrl(m.captured(1)), m.captured(2), m.captured(3).toInt(), m.captured(4).toInt(), m.captured(5).toInt()};
}

QString Backend::origin(const QUrl &url) {
    return url.scheme() + "://" + url.host() + ":" + QString::number(url.port(url.scheme() == "https" ? 443 : 80));
}

Backend::KavitaBook Backend::kavitaOf(const QUrl &href) const {
    const KavitaBook book = kavitaBook(href);
    return origin(book.server) == m_feedOrigin ? book : KavitaBook();
}

bool Backend::canMark(int i) const {
    return kavitaOf(m_entries.value(i).toMap().value("href").toUrl()).chapter != 0;
}

void Backend::setRead(int i, bool read) {
    if (canMark(i))
        mark(kavitaOf(m_entries[i].toMap().value("href").toUrl()), read);
}

// Tells Kavita directly, which unlike a page save needs nothing fetched first.
void Backend::mark(const KavitaBook &book, bool read) {
    if (book.chapter == 0)
        return;
    const QJsonObject body{{"seriesId", book.series}, {"volumeIds", QJsonArray()}, {"chapterIds", QJsonArray{book.chapter}}};
    kavita(book, read ? "/api/reader/mark-multiple-read" : "/api/reader/mark-multiple-unread",
           QJsonDocument(body).toJson(QJsonDocument::Compact), [this, chapter = book.chapter, read](const QByteArray &) {
        for (QVariant &value : m_entries) {
            QVariantMap entry = value.toMap();
            if (kavitaBook(entry.value("href").toUrl()).chapter == chapter) {
                entry["read"] = read;
                value = entry;
            }
        }
        // Not entriesChanged, which would scroll the library back to the top.
        ++m_readRevision;
        emit readChanged();
    });
}

// Calls Kavita's API as the feed's user. The OPDS API key buys a session token
// once; a rejected token is dropped and the call retried once with a fresh one.
// A write counts as pending from here until it finally succeeds or fails.
void Backend::kavita(const KavitaBook &book, const QString &path, const QByteArray &body, std::function<void(const QByteArray &)> done) {
    if (book.chapter == 0)
        return;
    const bool saving = !body.isNull();
    m_saving += saving;
    kavitaSend(book, path, body, [this, saving, done](const QByteArray *data) {
        m_saving -= saving;
        if (data)
            done(*data);
    }, true);
}

void Backend::kavitaSend(const KavitaBook &book, const QString &path, const QByteArray &body,
                         std::function<void(const QByteArray *)> end, bool retry) {
    const QString owner = book.server.toString() + "|" + book.apiKey;
    if (owner != m_tokenFor) // never send one server's token to another
        m_token.clear();
    if (m_token.isEmpty()) {
        QUrl auth(book.server.toString() + "/api/plugin/authenticate");
        auth.setQuery("apiKey=" + book.apiKey + "&pluginName=thopter-reader");
        QNetworkRequest authRequest(auth);
        authRequest.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
        QNetworkReply *reply = m_network.post(authRequest, QByteArray());
        connect(reply, &QNetworkReply::finished, this, [this, reply, book, path, body, end, retry, owner] {
            reply->deleteLater();
            const QByteArray token = QJsonDocument::fromJson(reply->readAll()).object().value("token").toString().toUtf8();
            if (token.isEmpty()) {
                const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                setError(status == 401 ? tr("Kavita refused the API key, so reading progress is not synced.")
                                       : tr("Could not sign in to Kavita (%1), so reading progress is not synced.").arg(reply->errorString()));
                return end(nullptr);
            }
            m_token = token;
            m_tokenFor = owner;
            kavitaSend(book, path, body, end, retry);
        });
        return;
    }
    QNetworkRequest request(QUrl(book.server.toString() + path));
    request.setRawHeader("Authorization", "Bearer " + m_token);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    // The token and key must never follow a redirect to another origin.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    QNetworkReply *reply = body.isNull() ? m_network.get(request) : m_network.post(request, body);
    connect(reply, &QNetworkReply::finished, this, [this, reply, book, path, body, end, retry, used = m_token] {
        reply->deleteLater();
        if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 401) {
            if (m_token == used) // a newer sign-in must not be thrown away by a late 401
                m_token.clear();
            if (retry)
                return kavitaSend(book, path, body, end, false);
        }
        if (reply->error() == QNetworkReply::NoError) {
            const QByteArray data = reply->readAll();
            return end(&data);
        }
        if (!body.isNull())
            setError(tr("Could not save to Kavita: %1").arg(reply->errorString()));
        end(nullptr);
    });
}

void Backend::fetchProgress() {
    const int chapter = m_kavitaBook.chapter;
    kavita(m_kavitaBook, QString("/api/series/%1").arg(m_kavitaBook.series), QByteArray(), [this, chapter](const QByteArray &json) {
        if (chapter != m_kavitaBook.chapter)
            return;
        m_libraryId = QJsonDocument::fromJson(json).object().value("libraryId").toInt();
        // A page turned before this arrived was held back; send it now.
        if (m_pendingPage >= 0 && m_progressReady)
            m_progressTimer.start();
    });
    kavita(m_kavitaBook, QString("/api/reader/get-progress?chapterId=%1").arg(chapter), QByteArray(), [this, chapter](const QByteArray &json) {
        if (chapter != m_kavitaBook.chapter)
            return;
        const int page = QJsonDocument::fromJson(json).object().value("pageNum").toInt();
        // Until now saves were held back, so opening a book at page 1 never
        // overwrites the page Kavita already had.
        m_progressReady = true;
        if (page > 0)
            emit progressLoaded(page);
        else if (m_pendingPage >= 0)
            m_progressTimer.start();
    });
}

void Backend::saveProgress(int page) {
    if (m_kavitaBook.chapter == 0 || page < 0)
        return;
    m_pendingPage = page;
    m_progressTimer.start();
}

void Backend::sendProgress() {
    if (!m_progressReady || m_libraryId == 0 || m_pendingPage < 0)
        return;
    const QJsonObject progress{{"volumeId", m_kavitaBook.volume}, {"chapterId", m_kavitaBook.chapter},
                               {"seriesId", m_kavitaBook.series}, {"libraryId", m_libraryId},
                               {"pageNum", m_pendingPage}};
    kavita(m_kavitaBook, "/api/reader/progress", QJsonDocument(progress).toJson(QJsonDocument::Compact), [](const QByteArray &) {});
}

// Sends a save still waiting on the timer.
void Backend::flushProgress() {
    if (!m_progressTimer.isActive())
        return;
    m_progressTimer.stop();
    sendProgress();
}

double Backend::pauseFactor(int i) const {
    const QString w = m_words.value(i);
    if (w.isEmpty())
        return 1;
    const QChar last = w.back();
    if (last == '.' || last == '!' || last == '?')
        return 2.2;
    if (last == ',' || last == ';' || last == ':')
        return 1.5;
    return w.size() > 10 ? 1.3 : 1;
}

int Backend::pageOfWord(int i) const {
    const auto it = std::upper_bound(m_pageStarts.begin(), m_pageStarts.end(), i);
    return std::max(0, int(it - m_pageStarts.begin()) - 1);
}

int Backend::firstWordOfPage(int page) const {
    return std::min(m_pageStarts.value(page, 0), std::max(0, int(m_words.size()) - 1));
}

int Backend::sentenceEnd(int i) const { return Tts::sentenceEnd(m_words, i); }

QVariantList Backend::parseFeed(const QByteArray &xml, const QUrl &base) {
    QVariantList entries, next;
    QXmlStreamReader r(xml);
    bool inEntry = false;
    QString title, navHref, acqHref, acqType, image;
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement() && r.name() == u"entry") {
            inEntry = true;
            title.clear(); navHref.clear(); acqHref.clear(); acqType.clear(); image.clear();
        } else if (r.isStartElement() && r.name() == u"title" && inEntry) {
            title = r.readElementText().simplified();
        } else if (r.isStartElement() && r.name() == u"link") {
            const auto a = r.attributes();
            const QString rel = a.value("rel").toString(), type = a.value("type").toString();
            const QString href = base.resolved(QUrl(a.value("href").toString())).toString();
            if (!inEntry) {
                if (rel == "next")
                    next.append(QVariantMap{{"title", tr("Next page")}, {"kind", "nav"}, {"href", href}});
            } else if (rel.startsWith("http://opds-spec.org/image")) {
                if (image.isEmpty() || rel.endsWith("thumbnail"))
                    image = href;
            } else if (rel.startsWith("http://opds-spec.org/acquisition")) {
                // Prefer the PDF when a book is offered in several formats.
                if (acqHref.isEmpty() || type.contains("pdf")) {
                    acqHref = href;
                    acqType = type;
                }
            } else if (type.contains("atom+xml") && navHref.isEmpty()) {
                navHref = href;
            }
        } else if (r.isEndElement() && r.name() == u"entry") {
            inEntry = false;
            // Kavita writes the reading state into the title; keep it apart.
            static const QRegularExpression marker(QStringLiteral("^(Continue Reading from: )?([\u2B58\u2B24\u25D4\u25D1\u25D5]) *"));
            const auto state = marker.match(title);
            const bool resume = !state.captured(1).isEmpty(), read = state.captured(2) == u"\u2B24";
            title.remove(marker);
            if (!acqHref.isEmpty())
                entries.append(QVariantMap{{"title", title}, {"href", acqHref}, {"type", acqType}, {"image", image},
                                           {"read", read}, {"resume", resume},
                                           {"kind", acqType.contains("pdf") ? "pdf" : acqType.contains("epub") ? "epub" : "other"}});
            else if (!navHref.isEmpty())
                entries.append(QVariantMap{{"title", title}, {"href", navHref}, {"image", image}, {"kind", "nav"}});
        }
    }
    return entries + next;
}

QUrl Backend::searchLink(const QByteArray &xml, const QUrl &base) {
    QXmlStreamReader r(xml);
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement() && r.name() == u"entry")
            break;
        if (r.isStartElement() && r.name() == u"link" && r.attributes().value("rel") == u"search")
            return base.resolved(QUrl(r.attributes().value("href").toString()));
    }
    return {};
}

QString Backend::searchTemplate(const QByteArray &openSearchXml, const QUrl &base) {
    QXmlStreamReader r(openSearchXml);
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement() && r.name() == u"Url" && r.attributes().value("type").contains(u"atom"))
            return base.resolved(QUrl(r.attributes().value("template").toString())).toString();
    }
    return {};
}

QUrl Backend::fillTemplate(const QString &searchTemplate, const QString &query) {
    const QString terms = QString::fromUtf8(QUrl::toPercentEncoding(query.trimmed()));
    QString url = searchTemplate;
    url.replace("{searchTerms}", terms).replace("%7BsearchTerms%7D", terms);
    return QUrl(url, QUrl::StrictMode);
}

QStringList Backend::splitWords(const QString &text) {
    static const QRegularExpression space("\\s+");
    QStringList words = text.split(space, Qt::SkipEmptyParts);
    // Rejoin words the PDF hyphenated across a line break ("exam-" "ple").
    for (int i = 0; i + 1 < words.size(); ++i) {
        if (words[i].size() > 1 && words[i].endsWith('-') && words[i][words[i].size() - 2].isLower()
            && words[i + 1][0].isLower()) {
            words[i].chop(1);
            words[i] += words.takeAt(i + 1);
        }
    }
    return words;
}

// The middle letter (left of middle for even lengths), which is drawn in the
// accent and kept at the center, as speed-reader.com does.
int Backend::pivotIndex(const QString &word) {
    return std::max(0, (int(word.size()) - 1) / 2);
}

void Backend::setBusy(bool busy) {
    if (busy != m_busy) {
        m_busy = busy;
        emit busyChanged();
    }
}

QString Backend::redact(QString text) {
    static const QRegularExpression opds(R"re(/api/opds/[^/\s"'<>]+)re"), key(R"re(apiKey=[^&\s"'<>]+)re", QRegularExpression::CaseInsensitiveOption);
    return text.replace(opds, QStringLiteral("/api/opds/\u2026")).replace(key, QStringLiteral("apiKey=\u2026"));
}

void Backend::setError(const QString &message) {
    const QString error = redact(message);
    if (error != m_error) {
        m_error = error;
        emit errorChanged();
    }
}
