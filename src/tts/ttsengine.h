#pragma once

#include <QObject>

// Speaks one chunk of text. finished() fires only when the chunk played to the
// end, never after stop(), so callers can chain the next chunk from it.
class TtsEngine : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    virtual void speak(const QString &text, double wpm) = 0;
    virtual void stop() = 0;
signals:
    void finished();
    void failed(const QString &reason); // could not start, e.g. no player installed
};
