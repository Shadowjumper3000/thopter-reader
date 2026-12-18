#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>

// The Piper voices on offer and where their files live. Nothing is bundled;
// a voice is downloaded once, on request, into <dir>/<id>.onnx (+ .onnx.json).
struct VoiceStore {
    struct Voice { QString id, name, path; };

    explicit VoiceStore(const QString &dir) : dir(dir) {}

    static QList<Voice> catalog();
    QString modelPath(const QString &id) const { return dir + "/" + id + ".onnx"; }
    bool installed(const QString &id) const;
    // Ids of every *.onnx in dir that has its .onnx.json, catalog or not.
    QStringList onDisk() const;
    // The model (config=false) or its config (config=true) on Hugging Face.
    static QUrl url(const Voice &voice, bool config);

    QString dir;
};
