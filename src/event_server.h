#pragma once

#include "http_parser.h"

#include <QHash>
#include <QLocalServer>
#include <QLocalSocket>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QVector>
#include <functional>

struct CustomModelEvent {
    qint64 pid = 0;
    QString model;
    int gpuIndex = -1;
    quint64 vramBytes = 0;
    QString tag;
    bool loaded = true;
    qint64 timestampMs = 0;
};

struct CustomStageEvent {
    qint64 pid = 0;
    QString stage;
    QString detail;
    qint64 timestampMs = 0;
};

// Manages Enikk's local Unix telemetry socket ($XDG_RUNTIME_DIR/enikk.sock) for
// custom Python training scripts AND supervises the optional enikk-tap loopback
// HTTP capture helper.
class EventServer : public QObject {
    Q_OBJECT

public:
    using PidResolver = std::function<qint64(quint16 localClientPort)>;

    explicit EventServer(const QString &socketPath = {}, QObject *parent = nullptr);
    ~EventServer() override;

    QString socketPath() const { return m_socketPath; }
    bool socketListening() const { return m_server.isListening(); }

    void setPidResolver(PidResolver resolver) { m_pidResolver = std::move(resolver); }

    bool tapActive() const { return m_tapActive; }
    bool tapNeedsPrivilege() const { return m_tapNeedsPrivilege; }
    QString tapStatusMessage() const { return m_tapStatusMessage; }
    QString tapBinaryPath() const { return m_tapBinaryPath; }

    void startTapHelper(const QVector<quint16> &ignorePorts = {});
    void stopTapHelper();

    // Exposed for unit tests.
    void ingestEventJson(const QByteArray &line);
    void ingestTapJson(const QByteArray &line);

signals:
    void customModelEvent(const CustomModelEvent &event);
    void customStageEvent(const CustomStageEvent &event);
    void exchangeUpdated(const ParsedExchange &exchange);
    void tapStatusChanged();

private:
    struct TapFlow {
        QByteArray reqBuf;
        QByteArray resBuf;
        ParsedExchange ex;
        qint64 lastEmitMs = 0;
    };

    QString locateTapBinary() const;
    void onNewClient();
    void onTapStdout();

    QString m_socketPath;
    QHash<QLocalSocket *, QByteArray> m_clientBuffers;
    QLocalServer m_server;

    QProcess m_tapProcess;
    QByteArray m_tapStdoutBuf;
    QString m_tapBinaryPath;
    bool m_tapActive = false;
    bool m_tapNeedsPrivilege = false;
    QString m_tapStatusMessage;
    QHash<quint64, TapFlow> m_tapFlows;
    PidResolver m_pidResolver;
    quint64 m_sdkExchangeSeq = 1;
};
