#pragma once

#include "http_parser.h"

#include <QHash>
#include <QObject>
#include <QString>
#include <QTcpServer>
#include <QTcpSocket>
#include <QVector>
#include <functional>

struct ProxyRule {
    QString id;
    quint16 listenPort = 0;
    QString targetHost = QStringLiteral("127.0.0.1");
    quint16 targetPort = 0;
    QString label;
    bool active = false;
    QString error;
    int requestCount = 0;
};

// Built-in unprivileged async HTTP/1.1 reverse proxy. Users can add a proxy
// route for any discovered model port to capture full prompts and streaming
// SSE responses immediately without CAP_NET_RAW.
class TapProxy : public QObject {
    Q_OBJECT

public:
    using PidResolver = std::function<qint64(quint16 localClientPort)>;

    explicit TapProxy(QObject *parent = nullptr);
    ~TapProxy() override;

    void setPidResolver(PidResolver resolver) { m_pidResolver = std::move(resolver); }

    QString addRoute(quint16 listenPort, const QString &targetHost, quint16 targetPort, const QString &label = {});
    bool removeRoute(const QString &id);
    QVector<ProxyRule> routes() const;
    QVector<quint16> activeListenPorts() const;

signals:
    void routesChanged();
    void exchangeUpdated(const ParsedExchange &exchange);

private:
    struct RouteEntry {
        ProxyRule rule;
        QTcpServer *server = nullptr;
    };

    struct ConnectionState {
        QString routeId;
        quint16 targetPort = 0;
        QString targetLabel;
        QTcpSocket *client = nullptr;
        QTcpSocket *upstream = nullptr;
        QByteArray reqBuf;
        QByteArray resBuf;
        ParsedExchange current;
        bool hasExchange = false;
        qint64 lastParseEmitMs = 0;
    };

    void handleNewConnection(const QString &routeId);
    void startNewExchange(ConnectionState *st);
    void finalizeExchange(ConnectionState *st);
    void emitExchange(ConnectionState *st, bool force);

    QHash<QString, RouteEntry> m_routes;
    PidResolver m_pidResolver;
    quint64 m_nextExchangeSeq = 1;
};
