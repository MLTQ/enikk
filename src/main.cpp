// enikk — Live GPU, model topology, and prompt/response visualizer for local ML stacks.

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QUrl>
#include <cstdio>
#include <cstring>

#include "backend.h"
#include "edge_canvas.h"
#include "theme.h"
#include "timeline_canvas.h"
#include "translator.h"
#include "usage_graph.h"

namespace {

bool isHeadlessCommand(int argc, char *argv[]) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "snapshot") == 0
            || std::strcmp(argv[i], "--help") == 0
            || std::strcmp(argv[i], "-h") == 0
            || std::strcmp(argv[i], "--version") == 0
            || std::strcmp(argv[i], "-v") == 0) {
            return true;
        }
    }
    return false;
}

} // namespace

int main(int argc, char *argv[]) {
    if (isHeadlessCommand(argc, argv) && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("enikk"));
    app.setApplicationVersion(QStringLiteral("0.1.0"));
    app.setDesktopFileName(QStringLiteral("enikk"));
    app.setWindowIcon(QIcon::fromTheme(QStringLiteral("enikk")));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Enikk — live multi-GPU ML topology & prompt visualizer"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("command"), QStringLiteral("Optional command: open (default) or snapshot"));

    QCommandLineOption jsonOpt({QStringLiteral("j"), QStringLiteral("json")}, QStringLiteral("Emit JSON output for CLI commands"));
    QCommandLineOption demoOpt(QStringLiteral("demo"), QStringLiteral("Launch with synthetic demo GPU/model telemetry"));
    QCommandLineOption proxyOpt(QStringLiteral("proxy"), QStringLiteral("Start a local tap proxy LISTEN=HOST:PORT (repeatable)"), QStringLiteral("spec"));
    parser.addOption(jsonOpt);
    parser.addOption(demoOpt);
    parser.addOption(proxyOpt);
    parser.process(app);

    const QStringList positional = parser.positionalArguments();
    const QString command = positional.isEmpty() ? QStringLiteral("open") : positional.first();
    const bool demoMode = parser.isSet(demoOpt);

    if (command == QStringLiteral("snapshot")) {
        Backend backend(demoMode, false);
        if (!demoMode)
            backend.refreshNow();
        const QByteArray payload = backend.snapshotJson();
        std::fwrite(payload.constData(), 1, static_cast<size_t>(payload.size()), stdout);
        std::fputc('\n', stdout);
        return 0;
    }

    QQuickStyle::setStyle(QStringLiteral("Material"));

    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    Backend backend(demoMode, true);

    for (const QString &spec : parser.values(proxyOpt)) {
        const int eq = spec.indexOf('=');
        const int colon = spec.lastIndexOf(':');
        if (eq > 0 && colon > eq) {
            const int listenPort = spec.left(eq).toInt();
            const QString host = spec.mid(eq + 1, colon - eq - 1);
            const int targetPort = spec.mid(colon + 1).toInt();
            backend.addProxy(listenPort, host, targetPort);
        }
    }

    qmlRegisterType<EdgeCanvas>("Enikk", 1, 0, "EdgeCanvas");
    qmlRegisterType<TimelineCanvas>("Enikk", 1, 0, "TimelineCanvas");
    qmlRegisterType<UsageGraph>("Enikk", 1, 0, "UsageGraph");

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty(QStringLiteral("translator"), &translator);
    engine.rootContext()->setContextProperty(QStringLiteral("theme"), &theme);
    engine.rootContext()->setContextProperty(QStringLiteral("backend"), &backend);
    engine.load(QUrl(QStringLiteral("qrc:/Main.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;

    return app.exec();
}
