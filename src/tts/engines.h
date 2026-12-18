#pragma once

#include <QProcess>

#include "ttsengine.h"

// Runs a command per chunk; subclasses build the command line.
class ProcessEngine : public TtsEngine {
    Q_OBJECT
public:
    void speak(const QString &text, double wpm) override;
    void stop() override;

protected:
    virtual void start(const QString &text, double wpm) = 0;
    QProcess *m_last = nullptr;       // the process whose exit means "chunk done"
    QList<QProcess *> m_running;
    void track(QProcess *p, bool last);
};

// Piper (offline ONNX voices) piped into aplay.
class PiperEngine : public ProcessEngine {
    Q_OBJECT
public:
    // binary may be bundled (absolute): it then runs from its own folder with
    // its libs on LD_LIBRARY_PATH.
    explicit PiperEngine(const QString &model, const QString &binary = "piper") : m_model(model), m_binary(binary) {}
protected:
    void start(const QString &text, double wpm) override;
private:
    QString m_model, m_binary;
};

// speech-dispatcher's client, the fallback when Piper or a voice is missing.
class SpdEngine : public ProcessEngine {
    Q_OBJECT
protected:
    void start(const QString &text, double wpm) override;
};
