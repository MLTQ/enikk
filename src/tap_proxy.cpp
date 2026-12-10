#include "tap_proxy.h"

#include <QDateTime>
#include <QHostAddress>

namespace {

constexpr int kMaxCapturedReqBytes = 262144;
constexpr int kMaxCapturedResBytes = 524288;

} // namespace

TapProxy::TapProxy(QObject *parent) : QObject(parent) {}

TapProxy::~TapProxy() {
    for (auto &entry : m_routes) {
        if (entry.server) {
            entry.server->close();
            entry.server->deleteLater();
        }
    }
    m_routes.clear();
}

QString TapProxy::addRoute(quint16 listenPort, const QString &targetHost, quint16 targetPort, const QString &label) {
    if (listenPort == 0 || targetPort == 0)
        return {};

    // Replace existing route on same listenPort if any.
    for (auto it = m_routes.begin(); it != m_routes.end(); ++it) {
        if (it->rule.listenPort == listenPort) {
            removeRoute(it.key());
            break;
        }
    }

    const QString id = QStringLiteral("proxy-%1-%2").arg(listenPort).arg(targetPort);
    RouteEntry entry;
    entry.rule.id = id;
    entry.rule.listenPort = listenPort;
    entry.rule.targetHost = targetHost.isEmpty() ? QStringLiteral("127.0.0.1") : targetHost;
    entry.rule.targetPort = targetPort;
    entry.rule.label = label.isEmpty() ? QStringLiteral(":%1 -> :%2").arg(listenPort).arg(targetPort) : label;

    entry.server = new QTcpServer(this);
    if (entry.server->listen(QHostAddress::LocalHost, listenPort)) {
        entry.rule.active = true;
        connect(entry.server, &QTcpServer::newConnection, this, [this, id] { handleNewConnection(id); });
    } else {
        entry.rule.active = false;
        entry.rule.error = entry.server->errorString();
    }

    m_routes.insert(id, entry);
    emit routesChanged();
    return id;
}

bool TapProxy::removeRoute(const QString &id) {
    if (!m_routes.contains(id))
        return false;
    RouteEntry entry = m_routes.take(id);
    if (entry.server) {
        entry.server->close();
        entry.server->deleteLater();
    }
    emit routesChanged();
    return true;
}

QVector<ProxyRule> TapProxy::routes() const {
    QVector<ProxyRule> list;
    list.reserve(m_routes.size());
    for (const auto &entry : m_routes)
        list.append(entry.rule);
    return list;
}

QVector<quint16> TapProxy::activeListenPorts() const {
    QVector<quint16> ports;
    for (const auto &entry : m_routes) {
        if (entry.rule.active)
            ports.append(entry.rule.listenPort);
    }
    return ports;
}

void TapProxy::startNewExchange(ConnectionState *st) {
    if (st->hasExchange)
        finalizeExchange(st);

    st->reqBuf.clear();
    st->resBuf.clear();
    st->hasExchange = true;
    st->current = ParsedExchange{};
    st->current.id = QStringLiteral("px-%1").arg(m_nextExchangeSeq++);
    st->current.timestampMs = QDateTime::currentMSecsSinceEpoch();
    st->current.source = QStringLiteral("proxy");
    st->current.srcPort = st->client ? st->client->peerPort() : 0;
    st->current.dstPort = st->targetPort;
    st->current.dstName = st->targetLabel;
    if (m_pidResolver && st->current.srcPort > 0)
        st->current.srcPid = m_pidResolver(st->current.srcPort);

    if (m_routes.contains(st->routeId)) {
        m_routes[st->routeId].rule.requestCount++;
        emit routesChanged();
    }
}

void TapProxy::emitExchange(ConnectionState *st, bool force) {
    if (!st->hasExchange)
        return;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (!force && nowMs - st->lastParseEmitMs < 120)
        return;
    st->lastParseEmitMs = nowMs;

    st->current.durationMs = qMax<qint64>(0, nowMs - st->current.timestampMs);
    HttpParser::parseRequest(st->reqBuf, st->current);
    if (!st->resBuf.isEmpty())
        HttpParser::parseResponse(st->resBuf, st->current);
    emit exchangeUpdated(st->current);
}

void TapProxy::finalizeExchange(ConnectionState *st) {
    if (!st->hasExchange)
        return;
    st->current.completed = true;
    emitExchange(st, true);
    st->hasExchange = false;
}

void TapProxy::handleNewConnection(const QString &routeId) {
    if (!m_routes.contains(routeId))
        return;
    RouteEntry &route = m_routes[routeId];
    while (route.server && route.server->hasPendingConnections()) {
        QTcpSocket *client = route.server->nextPendingConnection();
        auto *upstream = new QTcpSocket(client);

        auto *st = new ConnectionState;
        st->routeId = routeId;
        st->targetPort = route.rule.targetPort;
        st->targetLabel = route.rule.label;
        st->client = client;
        st->upstream = upstream;

        // Buffer early client bytes until upstream connects.
        auto *pendingToUpstream = new QByteArray;

        connect(client, &QTcpSocket::readyRead, this, [this, st, pendingToUpstream] {
            const QByteArray chunk = st->client->readAll();
            if (chunk.isEmpty())
                return;

            // Detect new pipelined or keep-alive HTTP request on the same socket.
            if (!st->hasExchange || (!st->resBuf.isEmpty() && HttpParser::looksLikeHttpRequest(chunk))) {
                startNewExchange(st);
            }

            if (st->reqBuf.size() < kMaxCapturedReqBytes)
                st->reqBuf.append(chunk.left(kMaxCapturedReqBytes - st->reqBuf.size()));
            st->current.requestBytes += static_cast<quint64>(chunk.size());
            emitExchange(st, false);

            if (st->upstream->state() == QAbstractSocket::ConnectedState)
                st->upstream->write(chunk);
            else
                pendingToUpstream->append(chunk);
        });

        connect(upstream, &QTcpSocket::connected, this, [st, pendingToUpstream] {
            if (!pendingToUpstream->isEmpty()) {
                st->upstream->write(*pendingToUpstream);
                pendingToUpstream->clear();
            }
        });

        connect(upstream, &QTcpSocket::readyRead, this, [this, st] {
            const QByteArray chunk = st->upstream->readAll();
            if (chunk.isEmpty())
                return;
            if (st->hasExchange && st->current.ttftMs < 0)
                st->current.ttftMs = qMax<qint64>(0, QDateTime::currentMSecsSinceEpoch() - st->current.timestampMs);
            if (st->resBuf.size() < kMaxCapturedResBytes)
                st->resBuf.append(chunk.left(kMaxCapturedResBytes - st->resBuf.size()));
            st->current.responseBytes += static_cast<quint64>(chunk.size());
            emitExchange(st, false);
            if (st->client->state() == QAbstractSocket::ConnectedState)
                st->client->write(chunk);
        });

        auto cleanup = [this, st, pendingToUpstream]() mutable {
            if (!st)
                return;
            finalizeExchange(st);
            delete pendingToUpstream;
            delete st;
            st = nullptr;
        };

        connect(upstream, &QTcpSocket::disconnected, this, [this, st] {
            finalizeExchange(st);
            if (st->client && st->client->state() != QAbstractSocket::UnconnectedState)
                st->client->disconnectFromHost();
        });
        connect(client, &QTcpSocket::disconnected, this, [this, st] {
            finalizeExchange(st);
            if (st->upstream && st->upstream->state() != QAbstractSocket::UnconnectedState)
                st->upstream->disconnectFromHost();
            if (st->client)
                st->client->deleteLater();
        });
        connect(client, &QObject::destroyed, this, cleanup);

        upstream->connectToHost(route.rule.targetHost, route.rule.targetPort);
    }
}
