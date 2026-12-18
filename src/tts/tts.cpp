#include "tts.h"

#include <QNetworkReply>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QDir>
#include <algorithm>
#include <functional>
#include <memory>

#include "engines.h"

static constexpr double kNaturalWpm = 170;

Tts::Tts(const QString &dir, TtsEngine *engine, QObject *parent)
    : QObject(parent), m_store(dir), m_injected(engine) {
    QSettings s;
    m_enabled = s.value("tts/enabled", false).toBool();
    m_voice = s.value("tts/voice", VoiceStore::catalog().first().id).toString();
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
    if (id == m_voice || std::none_of(catalog.begin(), catalog.end(), [&](const auto &v) { return v.id == id; }))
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
    return out;
}

TtsEngine *Tts::engine() {
    if (m_injected)
        return m_injected;
    const bool piper = m_store.installed(m_voice) && !QStandardPaths::findExecutable("piper").isEmpty()
                       && !QStandardPaths::findExecutable("aplay").isEmpty();
    const QString key = piper ? m_voice : QString();
    if (!m_engine || key != m_engineVoice) {
        if (piper)
            m_engine.reset(new PiperEngine(m_store.modelPath(m_voice)));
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
    setStatus(reason + " " + tr("Install piper and aplay, or speech-dispatcher."));
}

void Tts::stop() {
    if (m_injected)
        m_injected->stop();
    else if (m_engine)
        m_engine->stop();
}

void Tts::download(const QString &id) {
    const auto catalog = VoiceStore::catalog();
    const auto it = std::find_if(catalog.begin(), catalog.end(), [&](const auto &v) { return v.id == id; });
    if (it == catalog.end())
        return;
    QDir().mkpath(m_store.dir);
    setStatus(tr("Downloading %1…").arg(it->name));
    // Config first: the model's presence is what marks a voice installed, so
    // a partial download is never mistaken for a usable one.
    const QString model = m_store.modelPath(id);
    const QList<QPair<QUrl, QString>> files{{VoiceStore::url(*it, true), model + ".json"}, {VoiceStore::url(*it, false), model}};
    auto fetch = std::make_shared<std::function<void(int)>>();
    *fetch = [this, files, fetch, name = it->name](int i) {
        if (i == files.size()) {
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
                return setStatus(tr("Could not download %1: %2").arg(name, reply->errorString()));
            if (!file.open(QIODevice::WriteOnly) || file.write(reply->readAll()) < 0 || !file.commit())
                return setStatus(tr("Could not save %1: %2").arg(name, file.errorString()));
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
