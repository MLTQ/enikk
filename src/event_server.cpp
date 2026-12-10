#include "event_server.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <unistd.h>

namespace {

constexpr int kMaxTapReqBytes = 262144;
constexpr int kMaxTapResBytes = 524288;

QString defaultSocketPath() {
    const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (!runtime.isEmpty() && QFileInfo::exists(runtime))
        return runtime + QStringLiteral("/enikk.sock");
    return QStringLiteral("/tmp/enikk-%1.sock").arg(static_cast<qint64>(getuid()));
}

} // namespace

EventServer::EventServer(const QString &socketPath, QObject *parent)
    : QObject(parent),
      m_socketPath(socketPath.isEmpty() ? defaultSocketPath() : socketPath) {
    QLocalServer::removeServer(m_socketPath);
    if (m_server.listen(m_socketPath)) {
        connect(&m_server, &QLocalServer::newConnection, this, &EventServer::onNewClient);
    }

    m_tapBinaryPath = locateTapBinary();
    m_tapStatusMessage = m_tapBinaryPath.isEmpty()
        ? QStringLiteral("enikk-tap helper not built")
        : QStringLiteral("Loopback tap idle");

    connect(&m_tapProcess, &QProcess::readyReadStandardOutput, this, &EventServer::onTapStdout);
    connect(&m_tapProcess, &QProcess::finished, this, [this](int code, QProcess::ExitStatus) {
        m_tapActive = false;
        if (code == 13) {
            m_tapNeedsPrivilege = true;
            if (m_tapStatusMessage.isEmpty() || m_tapStatusMessage == QLatin1String("Loopback tap idle"))
                m_tapStatusMessage = QStringLiteral("CAP_NET_RAW needed on enikk-tap for zero-config prompt capture");
        } else if (m_tapStatusMessage.isEmpty()) {
            m_tapStatusMessage = QStringLiteral("enikk-tap exited (%1)").arg(code);
        }
        emit tapStatusChanged();
    });
    connect(&m_tapProcess, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) {
        m_tapActive = false;
        m_tapStatusMessage = QStringLiteral("enikk-tap failed to launch: %1").arg(m_tapProcess.errorString());
        emit tapStatusChanged();
    });
}

EventServer::~EventServer() {
    stopTapHelper();
    const auto clients = m_clientBuffers.keys();
    m_clientBuffers.clear();
    for (QLocalSocket *sock : clients) {
        if (sock)
            sock->disconnect(this);
    }
    m_server.close();
    QLocalServer::removeServer(m_socketPath);
}

QString EventServer::locateTapBinary() const {
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        appDir + QStringLiteral("/enikk-tap"),
        QStringLiteral("/usr/lib/enikk/enikk-tap"),
        QStringLiteral("/usr/bin/enikk-tap"),
        QDir::currentPath() + QStringLiteral("/build/enikk-tap")
    };
    for (const QString &path : candidates) {
        const QFileInfo fi(path);
        if (fi.exists() && fi.isExecutable())
            return fi.absoluteFilePath();
    }
    return {};
}

void EventServer::startTapHelper(const QVector<quint16> &ignorePorts) {
    stopTapHelper();
    m_tapBinaryPath = locateTapBinary();
    if (m_tapBinaryPath.isEmpty()) {
        m_tapActive = false;
        m_tapNeedsPrivilege = false;
        m_tapStatusMessage = QStringLiteral("enikk-tap binary not found");
        emit tapStatusChanged();
        return;
    }

    QStringList args;
    for (quint16 p : ignorePorts) {
        args << QStringLiteral("--ignore-port") << QString::number(p);
    }

    m_tapNeedsPrivilege = false;
    m_tapStatusMessage = QStringLiteral("Starting loopback tap…");
    emit tapStatusChanged();
    m_tapProcess.start(m_tapBinaryPath, args);
}

void EventServer::stopTapHelper() {
    if (m_tapProcess.state() != QProcess::NotRunning) {
        m_tapProcess.terminate();
        if (!m_tapProcess.waitForFinished(400)) {
            m_tapProcess.kill();
            m_tapProcess.waitForFinished(400);
        }
    }
    m_tapActive = false;
    m_tapFlows.clear();
}

void EventServer::onNewClient() {
    while (QLocalSocket *sock = m_server.nextPendingConnection()) {
        m_clientBuffers.insert(sock, {});
        connect(sock, &QLocalSocket::readyRead, this, [this, sock] {
            auto &buf = m_clientBuffers[sock];
            buf.append(sock->readAll());
            int nl = -1;
            while ((nl = buf.indexOf('\n')) >= 0) {
                const QByteArray line = buf.left(nl).trimmed();
                buf.remove(0, nl + 1);
                if (!line.isEmpty())
                    ingestEventJson(line);
            }
        });
        connect(sock, &QLocalSocket::disconnected, this, [this, sock] {
            const QByteArray rem = m_clientBuffers.take(sock).trimmed();
            if (!rem.isEmpty())
                ingestEventJson(rem);
            sock->deleteLater();
        });
    }
}

void EventServer::ingestEventJson(const QByteArray &line) {
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(line, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return;

    const QJsonObject obj = doc.object();
    const QString type = obj.value(QLatin1String("type")).toString();
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();

    if (type == QLatin1String("model_load") || type == QLatin1String("model_unload")) {
        CustomModelEvent ev;
        ev.pid = obj.value(QLatin1String("pid")).toInteger();
        ev.model = obj.value(QLatin1String("model")).toString();
        ev.gpuIndex = obj.value(QLatin1String("gpu")).toInt(-1);
        ev.vramBytes = static_cast<quint64>(obj.value(QLatin1String("vram_mb")).toDouble(0.0) * 1024.0 * 1024.0);
        ev.tag = obj.value(QLatin1String("tag")).toString();
        ev.loaded = (type == QLatin1String("model_load"));
        ev.timestampMs = obj.value(QLatin1String("timestamp_ms")).toInteger(nowMs);
        if (!ev.model.isEmpty())
            emit customModelEvent(ev);
        return;
    }

    if (type == QLatin1String("stage")) {
        CustomStageEvent ev;
        ev.pid = obj.value(QLatin1String("pid")).toInteger();
        ev.stage = obj.value(QLatin1String("stage")).toString();
        ev.detail = obj.value(QLatin1String("detail")).toString();
        ev.timestampMs = obj.value(QLatin1String("timestamp_ms")).toInteger(nowMs);
        if (!ev.stage.isEmpty())
            emit customStageEvent(ev);
        return;
    }

    if (type == QLatin1String("exchange")) {
        ParsedExchange ex;
        ex.id = obj.value(QLatin1String("id")).toString();
        if (ex.id.isEmpty())
            ex.id = QStringLiteral("sdk-%1").arg(m_sdkExchangeSeq++);
        ex.timestampMs = obj.value(QLatin1String("timestamp_ms")).toInteger(nowMs);
        ex.durationMs = obj.value(QLatin1String("latency_ms")).toInteger(0);
        ex.ttftMs = obj.value(QLatin1String("ttft_ms")).toInteger(-1);
        ex.srcPid = obj.value(QLatin1String("pid")).toInteger();
        ex.dstPid = obj.value(QLatin1String("dst_pid")).toInteger();
        ex.srcName = obj.value(QLatin1String("source_name")).toString();
        ex.dstName = obj.value(QLatin1String("target")).toString();
        ex.dstPort = static_cast<quint16>(obj.value(QLatin1String("dst_port")).toInt(0));
        ex.source = QStringLiteral("sdk");
        ex.method = obj.value(QLatin1String("method")).toString(QStringLiteral("CALL"));
        ex.path = obj.value(QLatin1String("path")).toString(QStringLiteral("/sdk"));
        ex.statusCode = obj.value(QLatin1String("status")).toInt(200);
        ex.completed = obj.value(QLatin1String("completed")).toBool(true);
        ex.protocolKind = obj.value(QLatin1String("protocol")).toString(QStringLiteral("openai"));
        ex.model = obj.value(QLatin1String("model")).toString();
        ex.systemPrompt = obj.value(QLatin1String("system")).toString();
        ex.promptText = obj.value(QLatin1String("prompt")).toString();
        ex.thinkingText = obj.value(QLatin1String("thinking")).toString();
        ex.responseText = obj.value(QLatin1String("response")).toString();
        ex.promptTokens = obj.value(QLatin1String("prompt_tokens")).toInt();
        ex.completionTokens = obj.value(QLatin1String("completion_tokens")).toInt();
        ex.rawRequest = QString::fromUtf8(line);
        emit exchangeUpdated(ex);
    }
}

void EventServer::onTapStdout() {
    m_tapStdoutBuf.append(m_tapProcess.readAllStandardOutput());
    int nl = -1;
    while ((nl = m_tapStdoutBuf.indexOf('\n')) >= 0) {
        const QByteArray line = m_tapStdoutBuf.left(nl).trimmed();
        m_tapStdoutBuf.remove(0, nl + 1);
        if (!line.isEmpty())
            ingestTapJson(line);
    }
}

void EventServer::ingestTapJson(const QByteArray &line) {
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(line, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return;

    const QJsonObject obj = doc.object();
    const QString type = obj.value(QLatin1String("type")).toString();

    if (type == QLatin1String("status")) {
        m_tapActive = obj.value(QLatin1String("ok")).toBool(false);
        const int errNo = obj.value(QLatin1String("errno")).toInt(0);
        m_tapNeedsPrivilege = (!m_tapActive && (errNo == 1 || errNo == 13));
        m_tapStatusMessage = obj.value(QLatin1String("message")).toString();
        emit tapStatusChanged();
        return;
    }

    const quint64 flowId = static_cast<quint64>(obj.value(QLatin1String("flow")).toInteger(0));
    const quint16 sport = static_cast<quint16>(obj.value(QLatin1String("sport")).toInt(0));
    const quint16 dport = static_cast<quint16>(obj.value(QLatin1String("dport")).toInt(0));
    if (flowId == 0)
        return;

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();

    if (type == QLatin1String("req")) {
        const QByteArray bytes = QByteArray::fromBase64(obj.value(QLatin1String("data")).toString().toLatin1());
        auto &flow = m_tapFlows[flowId];
        if (flow.ex.id.isEmpty()) {
            flow.ex.id = QStringLiteral("tap-%1").arg(flowId);
            flow.ex.timestampMs = nowMs;
            flow.ex.source = QStringLiteral("tap");
            flow.ex.srcPort = sport;
            flow.ex.dstPort = dport;
            if (m_pidResolver && sport > 0)
                flow.ex.srcPid = m_pidResolver(sport);
        }
        if (flow.reqBuf.size() < kMaxTapReqBytes)
            flow.reqBuf.append(bytes.left(kMaxTapReqBytes - flow.reqBuf.size()));
        flow.ex.requestBytes += static_cast<quint64>(bytes.size());
        if (HttpParser::parseRequest(flow.reqBuf, flow.ex) && (nowMs - flow.lastEmitMs >= 100)) {
            flow.lastEmitMs = nowMs;
            flow.ex.durationMs = qMax<qint64>(0, nowMs - flow.ex.timestampMs);
            emit exchangeUpdated(flow.ex);
        }
        return;
    }

    if (type == QLatin1String("res")) {
        if (!m_tapFlows.contains(flowId))
            return;
        const QByteArray bytes = QByteArray::fromBase64(obj.value(QLatin1String("data")).toString().toLatin1());
        auto &flow = m_tapFlows[flowId];
        if (flow.ex.ttftMs < 0)
            flow.ex.ttftMs = qMax<qint64>(0, nowMs - flow.ex.timestampMs);
        if (flow.resBuf.size() < kMaxTapResBytes)
            flow.resBuf.append(bytes.left(kMaxTapResBytes - flow.resBuf.size()));
        flow.ex.responseBytes += static_cast<quint64>(bytes.size());
        if (nowMs - flow.lastEmitMs >= 120) {
            flow.lastEmitMs = nowMs;
            flow.ex.durationMs = qMax<qint64>(0, nowMs - flow.ex.timestampMs);
            HttpParser::parseRequest(flow.reqBuf, flow.ex);
            HttpParser::parseResponse(flow.resBuf, flow.ex);
            emit exchangeUpdated(flow.ex);
        }
        return;
    }

    if (type == QLatin1String("end")) {
        if (!m_tapFlows.contains(flowId))
            return;
        TapFlow flow = m_tapFlows.take(flowId);
        flow.ex.completed = true;
        flow.ex.durationMs = qMax<qint64>(0, nowMs - flow.ex.timestampMs);
        HttpParser::parseRequest(flow.reqBuf, flow.ex);
        if (!flow.resBuf.isEmpty())
            HttpParser::parseResponse(flow.resBuf, flow.ex);
        if (!flow.ex.path.isEmpty())
            emit exchangeUpdated(flow.ex);
    }
}
