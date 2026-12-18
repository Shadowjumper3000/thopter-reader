#include "voicestore.h"

#include <QDir>
#include <QFileInfo>

QList<VoiceStore::Voice> VoiceStore::catalog() {
    return {
        {"en_US-lessac-medium", "Lessac (US, female)", "en/en_US/lessac/medium"},
        {"en_US-ryan-medium", "Ryan (US, male)", "en/en_US/ryan/medium"},
        {"en_US-amy-medium", "Amy (US, female)", "en/en_US/amy/medium"},
        {"en_GB-alan-medium", "Alan (UK, male)", "en/en_GB/alan/medium"},
    };
}

bool VoiceStore::installed(const QString &id) const {
    return QFileInfo::exists(modelPath(id)) && QFileInfo::exists(modelPath(id) + ".json");
}

QStringList VoiceStore::onDisk() const {
    QStringList ids;
    for (const QString &f : QDir(dir).entryList({"*.onnx"}, QDir::Files, QDir::Name)) {
        const QString id = f.chopped(5);
        if (installed(id))
            ids << id;
    }
    return ids;
}

QUrl VoiceStore::url(const Voice &voice, bool config) {
    return QUrl("https://huggingface.co/rhasspy/piper-voices/resolve/main/" + voice.path + "/" + voice.id + ".onnx"
                + (config ? ".json" : ""));
}
