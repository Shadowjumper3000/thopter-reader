#include "backend.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QNetworkReply>
#include <QPdfDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QXmlStreamReader>
#include <algorithm>

Backend::Backend(QObject *parent) : QObject(parent) {
    m_feedUrl = QSettings().value("feedUrl").toString();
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
    else if (kind == "pdf")
        download(href, entry.value("title").toString());
    else
        setError(tr("Only PDFs can be read, this book is %1.").arg(entry.value("type").toString()));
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
    QNetworkReply *reply = m_network.get(QNetworkRequest(m_searchUrl));
    connect(reply, &QNetworkReply::finished, this, [this, reply, query] {
        reply->deleteLater();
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
    QNetworkReply *reply = m_network.get(QNetworkRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, url] {
        reply->deleteLater();
        setBusy(false);
        if (reply->error() != QNetworkReply::NoError)
            return setError(reply->errorString());
        const QByteArray xml = reply->readAll();
        const QVariantList entries = parseFeed(xml, url);
        if (entries.isEmpty()) {
            // An empty section (On Deck before reading anything) is normal, so
            // say so and stay on the list the user came from.
            setError(xml.contains("<feed") ? tr("Nothing in there yet.") : tr("That address is not an OPDS feed."));
            if (!m_entries.isEmpty())
                return;
        }
        m_history.append(url);
        // The search link lives on the root feed, so keep it while browsing deeper.
        if (m_searchUrl.isEmpty())
            m_searchUrl = searchLink(xml, url);
        m_entries = entries;
        emit entriesChanged();
    });
}

void Backend::download(const QUrl &url, const QString &title) {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    QDir().mkpath(dir);
    const QString path = dir + "/" + QCryptographicHash::hash(url.toEncoded(), QCryptographicHash::Sha1).toHex() + ".pdf";
    if (QFileInfo::exists(path)) {
        openFile(path, title);
        return;
    }

    setBusy(true);
    setError({});
    QNetworkReply *reply = m_network.get(QNetworkRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, path, title] {
        reply->deleteLater();
        setBusy(false);
        if (reply->error() != QNetworkReply::NoError)
            return setError(reply->errorString());
        // Written beside the target and renamed, so a failed download never
        // leaves a half file that the cache would later treat as the book.
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(reply->readAll()) < 0 || !file.commit())
            return setError(tr("Could not save the book: %1").arg(file.errorString()));
        openFile(path, title);
    });
}

// shortcut: text is extracted on the UI thread, so a huge PDF freezes the window
// for a moment; move to QtConcurrent if that gets annoying.
bool Backend::openFile(const QString &path, const QString &title) {
    QPdfDocument doc;
    if (doc.load(path) != QPdfDocument::Error::None) {
        setError(tr("Could not open %1 as a PDF.").arg(QFileInfo(path).fileName()));
        return false;
    }
    m_words.clear();
    m_pageStarts.clear();
    for (int page = 0; page < doc.pageCount(); ++page) {
        m_pageStarts.append(m_words.size());
        m_words += splitWords(doc.getAllText(page).text());
    }
    if (m_words.isEmpty())
        setError(tr("This PDF has no text layer (a scan?), so only normal reading works."));
    else
        setError({});
    m_bookPath = QFileInfo(path).absoluteFilePath();
    m_bookTitle = title.isEmpty() ? QFileInfo(path).completeBaseName() : title;
    emit bookChanged();
    return true;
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

QVariantList Backend::parseFeed(const QByteArray &xml, const QUrl &base) {
    QVariantList entries, next;
    QXmlStreamReader r(xml);
    bool inEntry = false;
    QString title, navHref, acqHref, acqType;
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement() && r.name() == u"entry") {
            inEntry = true;
            title.clear(); navHref.clear(); acqHref.clear(); acqType.clear();
        } else if (r.isStartElement() && r.name() == u"title" && inEntry) {
            title = r.readElementText().simplified();
        } else if (r.isStartElement() && r.name() == u"link") {
            const auto a = r.attributes();
            const QString rel = a.value("rel").toString(), type = a.value("type").toString();
            const QString href = base.resolved(QUrl(a.value("href").toString())).toString();
            if (!inEntry) {
                if (rel == "next")
                    next.append(QVariantMap{{"title", tr("Next page")}, {"kind", "nav"}, {"href", href}});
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
            if (!acqHref.isEmpty())
                entries.append(QVariantMap{{"title", title}, {"href", acqHref}, {"type", acqType},
                                           {"kind", acqType.contains("pdf") ? "pdf" : "other"}});
            else if (!navHref.isEmpty())
                entries.append(QVariantMap{{"title", title}, {"href", navHref}, {"kind", "nav"}});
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

// The optimal recognition point: the letter the eye fixes on, slightly left
// of the middle, which is drawn in the accent and kept at the center.
int Backend::pivotIndex(const QString &word) {
    const int n = word.size();
    const int index = n <= 1 ? 0 : n <= 5 ? 1 : n <= 9 ? 2 : n <= 13 ? 3 : 4;
    return std::min(index, std::max(0, n - 1));
}

void Backend::setBusy(bool busy) {
    if (busy != m_busy) {
        m_busy = busy;
        emit busyChanged();
    }
}

void Backend::setError(const QString &error) {
    if (error != m_error) {
        m_error = error;
        emit errorChanged();
    }
}
