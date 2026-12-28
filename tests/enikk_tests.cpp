#include <QDir>
#include <QFile>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QProcess>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>
#include <unistd.h>

#include "backend.h"
#include "event_server.h"
#include "graph_model.h"
#include "http_parser.h"
#include "proc_collector.h"
#include "system_collector.h"
#include "tap_proxy.h"
#include "theme.h"
#include "translator.h"

class EnikkTests : public QObject {
    Q_OBJECT

private slots:
    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QStringLiteral("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QStringLiteral("black"));
    }

    void themeReadsAccentAndPalette() {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath(QStringLiteral("theme"));
        write(dir.path() + QStringLiteral("/theme/colors.toml"),
              "accent = \"#112233\"\nbackground = \"#10080B\"\nforeground = \"#E6F1F4\"\n");

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QStringLiteral("#112233"));
        QCOMPARE(theme.accentForeground(), QStringLiteral("white"));
        QCOMPARE(theme.surface(), QStringLiteral("#10080B"));
        QCOMPARE(theme.foreground(), QStringLiteral("#E6F1F4"));
    }

    void themeFollowsHyprlandRounding() {
        QTemporaryDir dir;
        const QString response = dir.filePath(QStringLiteral("response.json"));
        const QString command = dir.filePath(QStringLiteral("hyprctl"));
        write(command, "#!/bin/sh\ncat '" + response.toUtf8() + "'\n");
        QVERIFY(QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        write(response, "{\"int\":0}");

        Theme theme(dir.path(), nullptr, command);
        QCOMPARE(theme.radius(), 0);
        write(response, "{\"int\":6}");
        QTRY_COMPARE(theme.radius(), 6);
    }

    void translatorFallsBackAndTranslates() {
        QTemporaryDir dir;
        write(dir.path() + QStringLiteral("/language"), "da\n");
        write(dir.path() + QStringLiteral("/en.json"), R"({"%n processes":{"one":"%n process","other":"%n processes"}})");
        write(dir.path() + QStringLiteral("/da.json"), R"({"LIVE":"LIVE","%n processes":{"one":"%n proces","other":"%n processer"}})");

        Translator translator(dir.path() + QStringLiteral("/language"), dir.path());
        QCOMPARE(translator.language(), QStringLiteral("da"));
        QCOMPARE(translator.translate("Main", "%n processes", nullptr, 1), QStringLiteral("%n proces"));
        QCOMPARE(translator.translate("Main", "%n processes", nullptr, 4), QStringLiteral("%n processer"));
    }

    void procCollectorParsesSystemdAndModels() {
        const QString cgroup = QStringLiteral("0::/user.slice/user-1000.slice/user@1000.service/app.slice/local-llm.service\n");
        QCOMPARE(ProcCollector::parseSystemdUnit(cgroup), QStringLiteral("local-llm.service"));

        const QString srvCmd = QStringLiteral(
            "/opt/llm/bin/model-serve "
            "--model-dir /opt/models/Reasoning-32B-FP4 "
            "--draft-model /opt/models/Draft-2B --port 8004");
        const QStringList models = ProcCollector::extractModelsFromCmdline(srvCmd);
        QVERIFY(models.contains(QStringLiteral("Reasoning-32B-FP4")));
        QVERIFY(models.contains(QStringLiteral("Draft-2B")));

        const QStringList mapModels = ProcCollector::extractModelsFromPaths({
            QStringLiteral("/home/user/.cache/huggingface/hub/models--Qwen--Qwen2.5-3B/snapshots/abc123/model-00001-of-00002.safetensors"),
            QStringLiteral("/usr/lib/libcuda.so")
        });
        QCOMPARE(mapModels, QStringList{QStringLiteral("Qwen/Qwen2.5-3B")});

        // Verify >15-char Linux comm truncation is recovered from argv[0].
        QCOMPARE(ProcCollector::friendlyProcessName(
                     QStringLiteral("inference-serve"),
                     QStringLiteral("/usr/local/bin/inference-server-gpu --port 8000"),
                     {}),
                 QStringLiteral("inference-server-gpu"));

        ProcessInfo desktop;
        desktop.comm = QStringLiteral("brave");
        desktop.cmdline = QStringLiteral("/opt/brave-bin/brave --type=gpu-process");
        QCOMPARE(ProcCollector::classifyRole(desktop, true, false, false), QStringLiteral("desktop"));

        ProcessInfo server;
        server.comm = QStringLiteral("llama-server");
        server.listeningPorts = {8090};
        QCOMPARE(ProcCollector::classifyRole(server, true, true, false), QStringLiteral("server"));

        ProcessInfo trainer;
        trainer.comm = QStringLiteral("python");
        trainer.cmdline = QStringLiteral("python train.py --epochs 3");
        QCOMPARE(ProcCollector::classifyRole(trainer, true, true, false), QStringLiteral("compute"));
    }

    void httpParserExtractsOpenAiChatAndSse() {
        const QByteArray req =
            "POST /v1/chat/completions HTTP/1.1\r\n"
            "Host: 127.0.0.1:8004\r\n"
            "Content-Type: application/json\r\n"
            "\r\n"
            "{\"model\":\"Qwen4-35B\",\"stream\":true,\"messages\":["
            "{\"role\":\"system\",\"content\":\"Be brief.\"},"
            "{\"role\":\"user\",\"content\":\"What is 2+2?\"}"
            "]}";

        const QByteArray res =
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: text/event-stream\r\n"
            "\r\n"
            "data: {\"model\":\"Qwen4-35B\",\"choices\":[{\"delta\":{\"reasoning_content\":\"Add 2 and 2.\"}}]}\n\n"
            "data: {\"choices\":[{\"delta\":{\"content\":\"4\"}}]}\n\n"
            "data: {\"choices\":[{\"delta\":{\"content\":\"!\"}}],\"usage\":{\"prompt_tokens\":12,\"completion_tokens\":3}}\n\n"
            "data: [DONE]\n\n";

        ParsedExchange ex;
        QVERIFY(HttpParser::parseRequest(req, ex));
        QVERIFY(HttpParser::parseResponse(res, ex));
        QCOMPARE(ex.protocolKind, QStringLiteral("openai"));
        QCOMPARE(ex.model, QStringLiteral("Qwen4-35B"));
        QCOMPARE(ex.systemPrompt, QStringLiteral("Be brief."));
        QVERIFY(ex.promptText.contains(QStringLiteral("What is 2+2?")));
        QCOMPARE(ex.thinkingText, QStringLiteral("Add 2 and 2."));
        QCOMPARE(ex.responseText, QStringLiteral("4!"));
        QCOMPARE(ex.promptTokens, 12);
        QCOMPARE(ex.completionTokens, 3);
    }

    void httpParserExtractsComfyAndTtsAndThinkTags() {
        const QByteArray comfyReq =
            "POST /prompt HTTP/1.1\r\nContent-Type: application/json\r\n\r\n"
            "{\"prompt\":{\"1\":{\"class_type\":\"CheckpointLoaderSimple\",\"inputs\":{\"ckpt_name\":\"wan2.1.safetensors\"}},"
            "\"2\":{\"class_type\":\"CLIPTextEncode\",\"inputs\":{\"text\":\"cinematic neon rain\"}}}}";
        ParsedExchange cex;
        QVERIFY(HttpParser::parseRequest(comfyReq, cex));
        QCOMPARE(cex.protocolKind, QStringLiteral("comfyui"));
        QCOMPARE(cex.model, QStringLiteral("wan2.1.safetensors"));
        QVERIFY(cex.promptText.contains(QStringLiteral("cinematic neon rain")));

        QString think, ans;
        HttpParser::splitThinkTags(QStringLiteral("<think>step 1</think>final answer"), think, ans);
        QCOMPARE(think, QStringLiteral("step 1"));
        QCOMPARE(ans, QStringLiteral("final answer"));

        const QByteArray chunked = "5\r\nhello\r\n6\r\n world\r\n0\r\n\r\n";
        QCOMPARE(HttpParser::decodeChunked(chunked), QByteArray("hello world"));
    }

    void tapProxyCapturesEndToEndLoopbackExchange() {
        // Start a mock upstream model server.
        QTcpServer upstream;
        QVERIFY(upstream.listen(QHostAddress::LocalHost, 0));
        connect(&upstream, &QTcpServer::newConnection, &upstream, [&upstream] {
            while (QTcpSocket *s = upstream.nextPendingConnection()) {
                connect(s, &QTcpSocket::readyRead, s, [s] {
                    s->readAll();
                    const QByteArray reply =
                        "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\n\r\n"
                        "{\"model\":\"tiny-judge\",\"choices\":[{\"message\":{\"content\":\"<think>check</think>approved\"}}]}";
                    s->write(reply);
                    s->disconnectFromHost();
                });
            }
        });

        TapProxy proxy;
        // Pick an ephemeral free listen port by briefly probing.
        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
        const quint16 listenPort = probe.serverPort();
        probe.close();

        ParsedExchange captured;
        connect(&proxy, &TapProxy::exchangeUpdated, this, [&captured](const ParsedExchange &ex) {
            captured = ex;
        });

        const QString rid = proxy.addRoute(listenPort, QStringLiteral("127.0.0.1"), upstream.serverPort(), QStringLiteral("mock-llm"));
        QVERIFY(!rid.isEmpty());

        QTcpSocket client;
        QByteArray clientGot;
        connect(&client, &QTcpSocket::readyRead, this, [&client, &clientGot] {
            clientGot.append(client.readAll());
        });
        client.connectToHost(QHostAddress::LocalHost, listenPort);
        QTRY_VERIFY_WITH_TIMEOUT(client.state() == QAbstractSocket::ConnectedState, 2000);
        client.write(
            "POST /v1/chat/completions HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Type: application/json\r\n\r\n"
            "{\"model\":\"tiny-judge\",\"messages\":[{\"role\":\"user\",\"content\":\"Score this\"}]}");
        client.flush();

        QTRY_VERIFY_WITH_TIMEOUT(clientGot.contains("approved"), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(captured.completed && captured.responseText == QStringLiteral("approved"), 2000);
        QCOMPARE(captured.thinkingText, QStringLiteral("check"));
        QVERIFY(captured.promptText.contains(QStringLiteral("Score this")));
        QCOMPARE(captured.source, QStringLiteral("proxy"));
    }

    void eventServerAndGraphModelTrackDynamicSubModels() {
        QTemporaryDir dir;
        const QString sockPath = dir.filePath(QStringLiteral("enikk-test.sock"));
        EventServer server(sockPath);
        QVERIFY(server.socketListening());

        GraphModel model;
        connect(&server, &EventServer::customModelEvent, this, [&model](const CustomModelEvent &ev) {
            model.applyCustomModelEvent(ev);
        });
        connect(&server, &EventServer::exchangeUpdated, this, [&model](const ParsedExchange &ex) {
            model.upsertExchange(ex);
        });

        // Seed a synthetic training process node in GraphModel.
        ProcSnapshot ps;
        ProcessInfo p;
        p.pid = 4242;
        p.comm = QStringLiteral("python");
        p.displayName = QStringLiteral("rl-trainer");
        p.role = QStringLiteral("compute");
        ps.processes.insert(4242, p);
        model.updateSnapshot(1000000, {}, ps);

        // Send model_load, exchange, and model_unload over Unix socket.
        QLocalSocket cli;
        cli.connectToServer(sockPath);
        QTRY_VERIFY_WITH_TIMEOUT(cli.state() == QLocalSocket::ConnectedState, 2000);
        cli.write("{\"type\":\"model_load\",\"pid\":4242,\"model\":\"small-critic-1\",\"gpu\":0,\"vram_mb\":900,\"timestamp_ms\":1001000}\n");
        cli.write("{\"type\":\"exchange\",\"pid\":4242,\"target\":\"llm-server\",\"model\":\"Reasoning-32B\",\"prompt\":\"rate rollout\",\"response\":\"0.88\",\"latency_ms\":310,\"timestamp_ms\":1002000}\n");
        cli.flush();

        QTRY_VERIFY_WITH_TIMEOUT(model.exchanges().size() == 1, 2000);
        const NodeState *node = model.findNode(QStringLiteral("pid:4242"));
        QVERIFY(node != nullptr);
        QVERIFY(node->models.contains(QStringLiteral("small-critic-1")));
        QCOMPARE(model.exchanges().first().promptText, QStringLiteral("rate rollout"));
        QCOMPARE(model.exchanges().first().responseText, QStringLiteral("0.88"));

        // Verify tap JSONL ingestion decodes base64 req/res chunks cleanly.
        const QByteArray rawReq = "POST /v1/completions HTTP/1.1\r\nContent-Type: application/json\r\n\r\n{\"model\":\"twil\",\"prompt\":\"hello\"}";
        const QByteArray rawRes = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n\r\n{\"choices\":[{\"text\":\"world\"}]}";
        server.ingestTapJson("{\"type\":\"req\",\"flow\":7,\"sport\":51234,\"dport\":8090,\"data\":\"" + rawReq.toBase64() + "\"}");
        server.ingestTapJson("{\"type\":\"res\",\"flow\":7,\"sport\":51234,\"dport\":8090,\"data\":\"" + rawRes.toBase64() + "\"}");
        server.ingestTapJson("{\"type\":\"end\",\"flow\":7,\"sport\":51234,\"dport\":8090}");

        QCOMPARE(model.exchanges().size(), 2);
        QCOMPARE(model.exchanges().first().promptText, QStringLiteral("hello"));
        QCOMPARE(model.exchanges().first().responseText, QStringLiteral("world"));
    }

    void graphModelTracksMultiGpuSinglePid() {
        GraphModel model;

        GpuSnapshot g0;
        g0.index = 0;
        g0.name = QStringLiteral("RTX 2070 SUPER");
        g0.memTotalBytes = 8ULL * 1024 * 1024 * 1024;
        g0.memUsedBytes = 4600ULL * 1024 * 1024;
        GpuProcessSample gp0;
        gp0.pid = 7777;
        gp0.vramBytes = 4540ULL * 1024 * 1024;
        gp0.smUtil = 12;
        gp0.memUtil = 8;
        gp0.isCompute = true;
        g0.processes.append(gp0);

        GpuSnapshot g1;
        g1.index = 1;
        g1.name = QStringLiteral("RTX 4090");
        g1.memTotalBytes = 24ULL * 1024 * 1024 * 1024;
        g1.memUsedBytes = 19500ULL * 1024 * 1024;
        GpuProcessSample gp1;
        gp1.pid = 7777;
        gp1.vramBytes = 19014ULL * 1024 * 1024;
        gp1.smUtil = 84;
        gp1.memUtil = 41;
        gp1.isCompute = true;
        g1.processes.append(gp1);

        ProcSnapshot ps;
        ProcessInfo p;
        p.pid = 7777;
        p.comm = QStringLiteral("model-serve");
        p.displayName = QStringLiteral("model-serve");
        p.role = QStringLiteral("server");
        p.listeningPorts = {8005};
        ps.processes.insert(7777, p);

        model.updateSnapshot(2000000, {g0, g1}, ps);

        const NodeState *node = model.findNode(QStringLiteral("pid:7777"));
        QVERIFY(node != nullptr);
        QCOMPARE(node->gpuIndex, 1);
        QCOMPARE(node->gpuIndices, QVector<int>({0, 1}));
        QCOMPARE(node->gpuAllocations.size(), 2);
        QCOMPARE(node->gpuAllocations[0].gpuIndex, 0);
        QCOMPARE(node->gpuAllocations[0].vramBytes, gp0.vramBytes);
        QCOMPARE(node->gpuAllocations[0].smUtil, 12);
        QCOMPARE(node->gpuAllocations[1].gpuIndex, 1);
        QCOMPARE(node->gpuAllocations[1].vramBytes, gp1.vramBytes);
        QCOMPARE(node->gpuAllocations[1].smUtil, 84);

        // Verify stacked VRAM bar segments exist on BOTH GPUs with exact per-GPU slices.
        const QVariantList gpusVar = model.gpusToVariant();
        QCOMPARE(gpusVar.size(), 2);
        const QVariantList seg0 = gpusVar[0].toMap().value(QStringLiteral("segments")).toList();
        const QVariantList seg1 = gpusVar[1].toMap().value(QStringLiteral("segments")).toList();
        QCOMPARE(seg0.size(), 1);
        QCOMPARE(seg1.size(), 1);
        QVERIFY(seg0[0].toMap().value(QStringLiteral("ratio")).toDouble() > 0.50);
        QVERIFY(seg0[0].toMap().value(QStringLiteral("ratio")).toDouble() < 0.60);
        QVERIFY(seg1[0].toMap().value(QStringLiteral("ratio")).toDouble() > 0.75);
        QVERIFY(seg1[0].toMap().value(QStringLiteral("ratio")).toDouble() < 0.82);

        // Verify timeline creates residency spans on BOTH GPU 0 and GPU 1.
        const QVariantList spans = model.timelineToVariant(2000000, 300).value(QStringLiteral("spans")).toList();
        bool hasSpan0 = false, hasSpan1 = false;
        for (const QVariant &sv : spans) {
            const int gi = sv.toMap().value(QStringLiteral("gpuIndex"), -1).toInt();
            if (gi == 0) hasSpan0 = true;
            if (gi == 1) hasSpan1 = true;
        }
        QVERIFY(hasSpan0);
        QVERIFY(hasSpan1);
    }

    void systemCollectorParsesMemInfoAndMountPaths() {
        const QByteArray meminfo =
            "MemTotal:       65536000 kB\n"
            "MemFree:         8192000 kB\n"
            "MemAvailable:   36864000 kB\n"
            "Buffers:          512000 kB\n"
            "Cached:         28672000 kB\n"
            "Active(anon):   12288000 kB\n"
            "Inactive(anon):  4096000 kB\n"
            "SwapTotal:      32768000 kB\n"
            "SwapFree:       28672000 kB\n";

        const RamSnapshot ram = SystemCollector::parseMemInfo(meminfo);
        QCOMPARE(ram.totalBytes, 65536000ULL * 1024ULL);
        QCOMPARE(ram.usedBytes, (65536000ULL - 36864000ULL) * 1024ULL);
        QCOMPARE(ram.anonBytes, (12288000ULL + 4096000ULL) * 1024ULL);
        QCOMPARE(ram.cacheBytes, (28672000ULL + 512000ULL) * 1024ULL);
        QCOMPARE(ram.swapUsedBytes, (32768000ULL - 28672000ULL) * 1024ULL);

        QCOMPARE(SystemCollector::stripPartitionSuffix(QStringLiteral("/dev/nvme1n1p2")), QStringLiteral("nvme1n1"));
        QCOMPARE(SystemCollector::stripPartitionSuffix(QStringLiteral("sda1")), QStringLiteral("sda"));
        QCOMPARE(SystemCollector::stripPartitionSuffix(QStringLiteral("mmcblk0p3")), QStringLiteral("mmcblk0"));

        const QVector<MountEntry> mounts = {
            {QStringLiteral("/mnt/models"), QStringLiteral("nvme1n1"), QStringLiteral("/dev/nvme1n1p2"), QStringLiteral("ext4")},
            {QStringLiteral("/home"), QStringLiteral("nvme0n1"), QStringLiteral("/dev/mapper/root"), QStringLiteral("btrfs")},
            {QStringLiteral("/"), QStringLiteral("nvme0n1"), QStringLiteral("/dev/mapper/root"), QStringLiteral("btrfs")}
        };
        QCOMPARE(SystemCollector::resolveDriveForPath(QStringLiteral("/mnt/models/qwen/model.gguf"), mounts), QStringLiteral("nvme1n1"));
        QCOMPARE(SystemCollector::resolveDriveForPath(QStringLiteral("/home/user/train.py"), mounts), QStringLiteral("nvme0n1"));
        QCOMPARE(SystemCollector::resolveDriveForPath(QStringLiteral("/mnt/models-other/x"), mounts), QStringLiteral("nvme0n1"));

        // Verify GraphModel attributes drives + RAM breakdown cleanly to processes.
        GraphModel model;
        SystemSnapshot sys;
        sys.ram = ram;
        sys.mounts = mounts;
        DriveSample drv;
        drv.name = QStringLiteral("nvme1n1");
        drv.model = QStringLiteral("NVMe Test 2TB");
        drv.transport = QStringLiteral("NVMe");
        drv.isNvme = true;
        drv.sizeBytes = 2000ULL * 1024 * 1024 * 1024;
        drv.readBytesPerSec = 1800.0 * 1024.0 * 1024.0;
        drv.writeBytesPerSec = 42.0 * 1024.0 * 1024.0;
        drv.busyPct = 82;
        sys.drives.append(drv);

        ProcSnapshot ps;
        ProcessInfo p;
        p.pid = 8888;
        p.comm = QStringLiteral("llama-server");
        p.displayName = QStringLiteral("llama-server");
        p.role = QStringLiteral("server");
        p.rssBytes = 12ULL * 1024 * 1024 * 1024;
        p.rssAnonBytes = 4ULL * 1024 * 1024 * 1024;
        p.rssFileBytes = 8ULL * 1024 * 1024 * 1024;
        p.ioReadBytesPerSec = 1500.0 * 1024.0 * 1024.0;
        p.openModelPaths = {QStringLiteral("/mnt/models/qwen/model.gguf")};
        ps.processes.insert(8888, p);

        model.updateSnapshot(3000000, {}, ps, sys);
        const NodeState *nd = model.findNode(QStringLiteral("pid:8888"));
        QVERIFY(nd != nullptr);
        QCOMPARE(nd->driveNames, QStringList{QStringLiteral("nvme1n1")});
        const QVariantMap nv = model.nodeToVariant(*nd);
        QCOMPARE(nv.value(QStringLiteral("statusBadge")).toString(), QStringLiteral("LOADING"));
        const QVariantList drivesVar = model.drivesToVariant();
        QCOMPARE(drivesVar.size(), 1);
        const QVariantMap drvMap = drivesVar[0].toMap();
        QCOMPARE(drvMap.value(QStringLiteral("attachedNodes")).toList().size(), 1);
        // Verify Reads and Writes normalize independently against separate Y-axes.
        QVERIFY(drvMap.value(QStringLiteral("readTopTickLabel")).toString() != drvMap.value(QStringLiteral("writeTopTickLabel")).toString());
        QVERIFY(drvMap.value(QStringLiteral("readHistory")).toList().last().toInt() >= 80);
        QVERIFY(drvMap.value(QStringLiteral("writeHistory")).toList().last().toInt() >= 80);
    }

    void backendDemoModePopulatesSnapshot() {
        Backend backend(true, false);
        QCOMPARE(backend.gpus().size(), 2);
        QVERIFY(backend.drives().size() >= 3);
        QVERIFY(backend.ram().value(QStringLiteral("totalBytes")).toLongLong() > 0);
        QVERIFY(backend.ramNodes().size() >= 5);
        QVERIFY(backend.nodes().size() >= 6);
        QVERIFY(backend.edges().size() >= 4);
        QVERIFY(backend.exchanges().size() >= 3);

        // Verify per-node live usage graph histories are populated for both GPU and CPU nodes.
        bool sawGpuHistories = false;
        bool sawCpuHistory = false;
        for (const QVariant &nv : backend.nodes()) {
            const QVariantMap nm = nv.toMap();
            const int gpuIdx = nm.value(QStringLiteral("gpuIndex"), -1).toInt();
            const QVariantList smH = nm.value(QStringLiteral("smHistory")).toList();
            const QVariantList memH = nm.value(QStringLiteral("memUtilHistory")).toList();
            const QVariantList cpuH = nm.value(QStringLiteral("cpuHistory")).toList();
            if (gpuIdx >= 0 && smH.size() >= 20 && memH.size() >= 20)
                sawGpuHistories = true;
            if (gpuIdx < 0 && cpuH.size() >= 20)
                sawCpuHistory = true;
        }
        QVERIFY(sawGpuHistories);
        QVERIFY(sawCpuHistory);

        const QJsonDocument doc = QJsonDocument::fromJson(backend.snapshotJson());
        QVERIFY(doc.isObject());
        QVERIFY(doc.object().contains(QStringLiteral("gpus")));
        QVERIFY(doc.object().contains(QStringLiteral("nodes")));

        QCOMPARE(backend.agentsAtBottom(), false);
        backend.setAgentsAtBottom(true);
        QCOMPARE(backend.agentsAtBottom(), true);
    }

    void backendQmlMethodsAreInvokable() {
        Backend backend(true, false);
        const QMetaObject *mo = backend.metaObject();
        const char *methods[] = {
            "setAgentsAtBottom(bool)",
            "setActiveView(int)",
            "setShowDesktop(bool)",
            "setShowSpawnEdges(bool)",
            "setSearchQuery(QString)",
            "setTimelineWindowSec(int)",
            "setInspectorTab(int)",
            "togglePause()",
            "refreshNow()",
            "selectNode(QString)",
            "selectEdge(QString)",
            "selectExchange(QString)",
            "clearSelection()",
            "killProcess(qint64,bool)",
            "retryTap()",
            "clearExchanges()",
            "copyToClipboard(QString,QString)"
        };
        for (const char *sig : methods)
            QVERIFY2(mo->indexOfMethod(sig) >= 0, sig);

        QVERIFY(QMetaObject::invokeMethod(&backend, "setAgentsAtBottom", Q_ARG(bool, true)));
        QCOMPARE(backend.agentsAtBottom(), true);
        QVERIFY(QMetaObject::invokeMethod(&backend, "setAgentsAtBottom", Q_ARG(bool, false)));
        QCOMPARE(backend.agentsAtBottom(), false);
        QVERIFY(QMetaObject::invokeMethod(&backend, "setActiveView", Q_ARG(int, 3)));
        QCOMPARE(backend.activeView(), 3);
        QVERIFY(QMetaObject::invokeMethod(&backend, "setActiveView", Q_ARG(int, 0)));
        QCOMPARE(backend.activeView(), 0);
    }

    void backendKillProcessGuardsAndSigkillsChild() {
        Backend backend(false, false);
        QVERIFY(!backend.killProcess(0, true));
        QVERIFY(!backend.killProcess(1, true));
        QVERIFY(!backend.killProcess(static_cast<qint64>(getpid()), true));

        QProcess victim;
        victim.start(QStringLiteral("/bin/sleep"), {QStringLiteral("30")});
        QVERIFY(victim.waitForStarted(2000));
        const qint64 victimPid = victim.processId();
        QVERIFY(victimPid > 1);

        QVERIFY(backend.killProcess(victimPid, true));
        QVERIFY(victim.waitForFinished(2000));
        QCOMPARE(victim.exitStatus(), QProcess::CrashExit);
    }

private:
    static void write(const QString &path, const QByteArray &contents) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(contents), contents.size());
    }
};

QTEST_MAIN(EnikkTests)
#include "enikk_tests.moc"
