// blitz — speed-read PDFs from your OPDS library, one word at a time.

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

int main(int argc, char *argv[]) {
    QGuiApplication app(argc, argv);
    app.setApplicationName("blitz");
    app.setOrganizationName("blitz");
    app.setApplicationVersion("0.1.0");

    // Matches the window to blitz.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon.
    app.setDesktopFileName("blitz");
    app.setWindowIcon(QIcon::fromTheme("blitz"));

    QQuickStyle::setStyle("Material");

    Theme theme;
    Backend backend;
    Tts tts(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/voices");
    // A PDF on the command line opens straight in the reader, skipping the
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
