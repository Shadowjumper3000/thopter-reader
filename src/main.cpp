// thopter-reader — speed-read PDFs and EPUBs from your OPDS library, one word at a time.

#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QStandardPaths>
#include <QUrl>

#include "backend.h"
#include "theme.h"
#include "tts/tts.h"

static QtMessageHandler previousHandler;

// Log lines such as a failed cover load carry the API key in the URL.
static void redactingHandler(QtMsgType type, const QMessageLogContext &context, const QString &message) {
    const QString clean = Backend::redact(message);
    if (previousHandler)
        return previousHandler(type, context, clean);
    fprintf(stderr, "%s\n", qPrintable(qFormatLogMessage(type, context, clean)));
}

int main(int argc, char *argv[]) {
    previousHandler = qInstallMessageHandler(redactingHandler);
    QGuiApplication app(argc, argv);
    app.setApplicationName("thopter-reader");
    app.setOrganizationName("thopter-reader");
    app.setApplicationVersion("0.1.0");

    // Matches the window to thopter-reader.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon.
    app.setDesktopFileName("thopter-reader");
    app.setWindowIcon(QIcon::fromTheme("thopter-reader"));

    QQuickStyle::setStyle("Material");

    Theme theme;
    Backend backend;
    Tts tts(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/voices");
    // A book on the command line opens straight in the reader, skipping the
    // library; --search opens the library with the search box focused.
    const QStringList args = app.arguments().mid(1);
    const bool startInSearch = args.contains("--search");
    for (const QString &arg : args)
        if (!arg.startsWith("--"))
            backend.openFile(arg);

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("tts", &tts);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.rootContext()->setContextProperty("startInSearch", startInSearch);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    return app.exec();
}
