#pragma once

#include <QNetworkAccessManager>
#include <QObject>
#include <QStringList>
#include <QSysInfo>
#include <QVariantList>
#include <functional>
#include <memory>

#include "ttsengine.h"
#include "voicestore.h"

// Local text-to-speech for the speed reader: Piper when it and the chosen voice
// are present, speech-dispatcher otherwise. Speech runs per sentence; the QML
// side chains the next one from finished() so the flashed word follows it.
class Tts : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(QString voice READ voice WRITE setVoice NOTIFY voiceChanged)
    Q_PROPERTY(QVariantList voices READ voices NOTIFY voicesChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool runtimeInstalled READ runtimeInstalled NOTIFY runtimeInstalledChanged)

public:
    // An injected engine replaces the real ones (tests); dir holds the voices,
    // runtimeDir the downloaded Piper (default: ../piper-runtime beside dir).
    explicit Tts(const QString &dir, TtsEngine *engine = nullptr, QObject *parent = nullptr,
                 const QString &runtimeDir = QString());

    bool enabled() const { return m_enabled; }
    void setEnabled(bool on);
    QString voice() const { return m_voice; }
    void setVoice(const QString &id);
    QVariantList voices() const;
    QString status() const { return m_status; }
    bool runtimeInstalled() const { return !piperBinary().isEmpty(); }
    // The installed runtime's piper, else `piper` on PATH, else empty.
    QString piperBinary() const;
    // <runtimeDir>/piper/piper if it exists, else empty.
    static QString runtimeBinary(const QString &runtimeDir);
    // The automatic Piper install only ships an x86_64 build.
    static bool archSupported(const QString &arch = QSysInfo::currentCpuArchitecture());

    Q_INVOKABLE void speak(const QString &text, double wpm);
    Q_INVOKABLE void stop();
    // Explicit user action: the only place speech touches the network. Installs
    // the Piper runtime if none is usable, then the voice, skipping what exists.
    Q_INVOKABLE void download(const QString &id);

    // Piper length_scale (>1 is slower) and speech-dispatcher rate (-100..100)
    // that make speech run near the reader's pace; both are clamped, since
    // speech past ~2.5x natural speed is unintelligible.
    static double lengthScale(double wpm);
    static int spdRate(double wpm);
    // Exclusive end of the sentence (or maxWords chunk) that starts at `from`.
    static int sentenceEnd(const QStringList &words, int from, int maxWords = 40);

signals:
    void enabledChanged();
    void voiceChanged();
    void voicesChanged();
    void statusChanged();
    void runtimeInstalledChanged();
    void finished();

private:
    TtsEngine *engine();
    void fail(const QString &reason);
    void setStatus(const QString &status);
    void failInstall(const QString &message);
    void fetchVoice(const VoiceStore::Voice &voice);
    void installRuntime(std::function<void()> next);

    VoiceStore m_store;
    TtsEngine *m_injected;
    std::unique_ptr<TtsEngine> m_engine;
    QString m_engineVoice;
    bool m_enabled;
    QString m_voice, m_status;
    QString m_runtimeDir;
    bool m_busy = false;
    QNetworkAccessManager m_network;
};
