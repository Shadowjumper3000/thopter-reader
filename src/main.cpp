// blitz — speed-read PDFs from your OPDS library, one word at a time.

#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QUrl>

#include "backend.h"
#include "theme.h"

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
    // A PDF on the command line opens straight in the reader, skipping the library.
    if (app.arguments().size() > 1)
        backend.openFile(app.arguments().at(1));

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    return app.exec();
}
