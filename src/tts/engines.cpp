#include "engines.h"

#include <QFileInfo>
#include <QProcessEnvironment>

#include "tts.h"

void ProcessEngine::track(QProcess *p, bool last) {
    m_running.append(p);
    if (last)
        m_last = p;
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            emit failed(tr("Could not run %1.").arg(p->program()));
    });
    connect(p, &QProcess::finished, this, [this, p](int code, QProcess::ExitStatus status) {
        const bool done = p == m_last && status == QProcess::NormalExit && code == 0;
        m_running.removeOne(p);
        if (p == m_last)
            m_last = nullptr;
        p->deleteLater();
        if (done)
            emit finished();
    });
}

void ProcessEngine::speak(const QString &text, double wpm) {
    stop();
    start(text, wpm);
}

void ProcessEngine::stop() {
    m_last = nullptr; // a killed chunk must not look finished
    const auto running = m_running;
    for (QProcess *p : running)
        p->kill();
}

void PiperEngine::start(const QString &text, double wpm) {
    auto *piper = new QProcess(this), *player = new QProcess(this);
    piper->setStandardOutputProcess(player);
    track(piper, false);
    track(player, true);
    if (QFileInfo(m_binary).isAbsolute()) {
        const QString folder = QFileInfo(m_binary).absolutePath();
        auto env = QProcessEnvironment::systemEnvironment();
        const QString old = env.value("LD_LIBRARY_PATH");
        env.insert("LD_LIBRARY_PATH", old.isEmpty() ? folder : folder + ":" + old);
        piper->setProcessEnvironment(env);
        piper->setWorkingDirectory(folder);
    }
    piper->start(m_binary, {"--model", m_model, "--output-raw", "--length_scale", QString::number(Tts::lengthScale(wpm))});
    player->start("aplay", {"-q", "-r", "22050", "-f", "S16_LE", "-t", "raw", "-"});
    piper->write(text.toUtf8());
    piper->closeWriteChannel();
}

void SpdEngine::start(const QString &text, double wpm) {
    auto *spd = new QProcess(this);
    track(spd, true);
    spd->start("spd-say", {"-w", "-r", QString::number(Tts::spdRate(wpm)), "--", text});
}
