// AH Film Database (AHDB): search your films and play the moment, through the Aces High film viewer's socket only.
//   --db <file>         the library file (default: library.db in the app's data folder)
//   --api [port]        a local API on 127.0.0.1 (default port 8781) for tests and automation
//   --pipe <name>       the private pipe its MCP server talks to (default AHDB-api; tests use their own)
//   --page, --film, --view, --aircraft   where the window opens (Main.qml)
//   --grab <file.png>   save a picture of the window after --grab-after seconds (default 2.5), then quit
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QDir>
#include <QTimer>
#include "core.h"
#include "http_api.h"
#include "local_api.h"

static QString arg(const QStringList &a, const QString &name, const QString &fallback = {}) {
    const int i = int(a.indexOf(name));
    return i > 0 && i + 1 < a.size() && !a.at(i + 1).startsWith("--") ? a.at(i + 1) : fallback;
}

int main(int argc, char *argv[]) {
    QGuiApplication app(argc, argv);
    app.setWindowIcon(QIcon(":/qt/qml/FilmLibrary/assets/app_icon.png"));   // Steely's logo (assets/AHFILMDB.jpeg)
    QGuiApplication::setOrganizationName("AHDB");
    QGuiApplication::setApplicationName("AH Film Database");
    QQuickStyle::setStyle("Basic");   // the stock controls take the library's dark palette (Main.qml)
    const QStringList args = app.arguments();

    const QString db = arg(args, "--db", QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath("library.db"));
    Core core(QDir::toNativeSeparators(db));
    HttpApi *api = args.contains("--api") ? new HttpApi(&core, quint16(arg(args, "--api", "8781").toUInt()), &app) : nullptr;
    Q_UNUSED(api);
    LocalApi pipe(&core, arg(args, "--pipe", LocalApi::defaultName()));

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("core", &core);
    engine.rootContext()->setContextProperty("startAt", QVariantMap{{"page", arg(args, "--page")}, {"film", arg(args, "--film")}, {"view", arg(args, "--view")}, {"aircraft", arg(args, "--aircraft")}});
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("FilmLibrary", "Main");
    auto *window = engine.rootObjects().isEmpty() ? nullptr : qobject_cast<QQuickWindow *>(engine.rootObjects().first());

    // Not for tests and pictures (their own pipe, API or --grab), unless they bring their own answer.
    if (qEnvironmentVariableIsSet("AHDB_UPDATE_API") || !(args.contains("--api") || args.contains("--pipe") || args.contains("--grab"))) core.checkForUpdate();
    if (!(args.contains("--api") || args.contains("--pipe") || args.contains("--grab"))) core.matchEvents();   // an event's log may have come since

    const QString grab = arg(args, "--grab");
    if (window && !grab.isEmpty()) {
        const int ms = int(arg(args, "--grab-after", "2.5").toDouble() * 1000);
        QTimer::singleShot(ms, &app, [window, grab] { window->grabWindow().save(grab); QCoreApplication::quit(); });
    }
    return app.exec();
}
