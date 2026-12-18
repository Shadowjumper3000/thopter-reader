#include "tts.h"

#include <QFile>
#include <QFileInfo>
#include <QNetworkReply>
#include <QProcess>
#include <QTemporaryDir>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QDir>
#include <algorithm>
#include <functional>
#include <memory>

#include "engines.h"

static constexpr double kNaturalWpm = 170;
static const char *kPiperUrl = "https://github.com/rhasspy/piper/releases/download/2023.11.14-2/piper_linux_x86_64.tar.gz";

Tts::Tts(const QString &dir, TtsEngine *engine, QObject *parent, const QString &runtimeDir)
    : QObject(parent), m_store(dir), m_injected(engine),
      m_runtimeDir(runtimeDir.isEmpty() ? QDir::cleanPath(dir + "/../piper-runtime") : runtimeDir) {
    QSettings s;
    m_enabled = s.value("tts/enabled", false).toBool();
    m_voice = s.value("tts/voice", VoiceStore::catalog().first().id).toString();
    // Never leave the saved choice on a missing voice when another is on disk.
    if (!m_store.installed(m_voice)) {
        const auto have = m_store.onDisk();
        if (!have.isEmpty())
            m_voice = have.first();
    }
    if (m_injected) {
        m_injected->setParent(this);
        connect(m_injected, &TtsEngine::finished, this, &Tts::finished);
        connect(m_injected, &TtsEngine::failed, this, &Tts::fail);
    }
}

void Tts::setEnabled(bool on) {
    if (on == m_enabled)
        return;
    m_enabled = on;
    QSettings().setValue("tts/enabled", on);
    if (!on)
        stop();
    emit enabledChanged();
}

void Tts::setVoice(const QString &id) {
    const auto catalog = VoiceStore::catalog();
    if (id == m_voice || (std::none_of(catalog.begin(), catalog.end(), [&](const auto &v) { return v.id == id; })
                          && !m_store.installed(id)))
        return;
    m_voice = id;
    QSettings().setValue("tts/voice", id);
    stop();
    emit voiceChanged();
}

QVariantList Tts::voices() const {
    QVariantList out;
    for (const auto &v : VoiceStore::catalog())
        out.append(QVariantMap{{"id", v.id}, {"name", v.name}, {"installed", m_store.installed(v.id)}});
    for (const QString &id : m_store.onDisk()) { // downloaded by hand, not in the catalog
        const bool known = std::any_of(out.begin(), out.end(), [&](const QVariant &v) { return v.toMap()["id"].toString() == id; });
        if (!known)
            out.append(QVariantMap{{"id", id}, {"name", id}, {"installed", true}});
    }
    return out;
}

QString Tts::runtimeBinary(const QString &runtimeDir) {
    const QString path = runtimeDir + "/piper/piper";
    return QFileInfo(path).isExecutable() ? path : QString();
}

QString Tts::piperBinary() const {
    const QString own = runtimeBinary(m_runtimeDir);
    return own.isEmpty() ? QStandardPaths::findExecutable("piper") : own;
}

bool Tts::archSupported(const QString &arch) {
    return arch == "x86_64";
}

TtsEngine *Tts::engine() {
    if (m_injected)
        return m_injected;
    const QString binary = piperBinary();
    const bool piper = m_store.installed(m_voice) && !binary.isEmpty() && !QStandardPaths::findExecutable("aplay").isEmpty();
    const QString key = piper ? m_voice + "|" + binary : QString();
    if (!m_engine || key != m_engineVoice) {
        if (piper)
            m_engine.reset(new PiperEngine(m_store.modelPath(m_voice), binary));
        else
            m_engine.reset(new SpdEngine);
        m_engineVoice = key;
        connect(m_engine.get(), &TtsEngine::finished, this, &Tts::finished);
        connect(m_engine.get(), &TtsEngine::failed, this, &Tts::fail);
    }
    return m_engine.get();
}

void Tts::speak(const QString &text, double wpm) {
    if (!m_enabled || text.trimmed().isEmpty())
        return;
    setStatus(m_injected || m_store.installed(m_voice) ? QString() : tr("Voice not downloaded; using the system voice."));
    engine()->speak(text, wpm);
}

// Without this the reader would wait forever for a sentence that never plays.
void Tts::fail(const QString &reason) {
    setEnabled(false);
    setStatus(reason + " " + tr("Use Download in the Voice panel to install Piper (needs aplay), or install speech-dispatcher."));
}

void Tts::stop() {
    if (m_injected)
        m_injected->stop();
    else if (m_engine)
        m_engine->stop();
}

void Tts::failInstall(const QString &message) {
    m_busy = false;
    setStatus(message);
}

void Tts::download(const QString &id) {
    const auto catalog = VoiceStore::catalog();
    const auto it = std::find_if(catalog.begin(), catalog.end(), [&](const auto &v) { return v.id == id; });
    if (it == catalog.end() || m_busy)
        return;
    const auto voice = *it;
    if (!piperBinary().isEmpty()) // nothing to install but the voice (if missing)
        return fetchVoice(voice);
    if (!archSupported())
        return setStatus(tr("Automatic install supports x86_64 only; install piper yourself."));
    m_busy = true;
    installRuntime([this, voice] { fetchVoice(voice); });
}

// Download to a .part, unpack into a temp dir, then rename: only a complete
// install ever sits at <runtimeDir>/piper.
void Tts::installRuntime(std::function<void()> next) {
    QDir().mkpath(m_runtimeDir);
    setStatus(tr("Downloading Piper…"));
    QNetworkRequest request{QUrl(kPiperUrl)};
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply *reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, next] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError)
            return failInstall(tr("Could not download Piper: %1").arg(reply->errorString()));
        const QString part = m_runtimeDir + "/piper.tar.gz.part";
        QFile file(part);
        if (!file.open(QIODevice::WriteOnly) || file.write(reply->readAll()) < 0)
            return failInstall(tr("Could not save Piper: %1").arg(file.errorString()));
        file.close();
        auto *tmp = new QTemporaryDir(m_runtimeDir + "/unpack-XXXXXX");
        auto *tar = new QProcess(this);
        setStatus(tr("Installing Piper…"));
        connect(tar, &QProcess::finished, this, [this, tar, tmp, part, next](int code, QProcess::ExitStatus st) {
            tar->deleteLater();
            QFile::remove(part);
            const QString unpacked = tmp->path() + "/piper";
            const bool ok = st == QProcess::NormalExit && code == 0 && QFileInfo(unpacked + "/piper").exists()
                            && QDir().rename(unpacked, m_runtimeDir + "/piper");
            delete tmp;
            if (!ok)
                return failInstall(tr("Could not install Piper: unpacking failed."));
            emit runtimeInstalledChanged();
            next();
        });
        connect(tar, &QProcess::errorOccurred, this, [this, tar, tmp, part](QProcess::ProcessError e) {
            if (e != QProcess::FailedToStart)
                return;
            tar->deleteLater();
            QFile::remove(part);
            delete tmp;
            failInstall(tr("Could not install Piper: tar is not available."));
        });
        tar->start("tar", {"-xzf", part, "-C", tmp->path()});
    });
}

void Tts::fetchVoice(const VoiceStore::Voice &voice) {
    m_busy = true;
    if (m_store.installed(voice.id)) { // never fetch what is already there
        m_busy = false;
        setStatus({});
        return emit voicesChanged();
    }
    QDir().mkpath(m_store.dir);
    setStatus(tr("Downloading %1…").arg(voice.name));
    // Config first: the model's presence is what marks a voice installed, so
    // a partial download is never mistaken for a usable one.
    const QString model = m_store.modelPath(voice.id);
    const QList<QPair<QUrl, QString>> files{{VoiceStore::url(voice, true), model + ".json"}, {VoiceStore::url(voice, false), model}};
    auto fetch = std::make_shared<std::function<void(int)>>();
    *fetch = [this, files, fetch, name = voice.name](int i) {
        if (i == files.size()) {
            m_busy = false;
            setStatus({});
            return emit voicesChanged();
        }
        QNetworkRequest request(files[i].first);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        QNetworkReply *reply = m_network.get(request);
        connect(reply, &QNetworkReply::finished, this, [this, reply, files, fetch, i, name] {
            reply->deleteLater();
            QSaveFile file(files[i].second);
            if (reply->error() != QNetworkReply::NoError)
                return failInstall(tr("Could not download %1: %2").arg(name, reply->errorString()));
            if (!file.open(QIODevice::WriteOnly) || file.write(reply->readAll()) < 0 || !file.commit())
                return failInstall(tr("Could not save %1: %2").arg(name, file.errorString()));
            (*fetch)(i + 1);
        });
    };
    (*fetch)(0);
}

double Tts::lengthScale(double wpm) {
    return std::clamp(kNaturalWpm / std::max(wpm, 1.0), 0.4, 2.0);
}

int Tts::spdRate(double wpm) {
    return std::clamp(int((wpm / kNaturalWpm - 1) * 100), -100, 100);
}

int Tts::sentenceEnd(const QStringList &words, int from, int maxWords) {
    const int limit = std::min<int>(words.size(), from + maxWords);
    for (int i = from; i < limit; ++i) {
        QString w = words[i];
        while (!w.isEmpty() && QString("\"')]»”’").contains(w.back()))
            w.chop(1);
        if (w.endsWith('.') || w.endsWith('!') || w.endsWith('?'))
            return i + 1;
    }
    return std::max(limit, std::min<int>(words.size(), from + 1));
}

void Tts::setStatus(const QString &status) {
    if (status != m_status) {
        m_status = status;
        emit statusChanged();
    }
}
