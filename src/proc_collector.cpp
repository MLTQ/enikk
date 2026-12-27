#include "proc_collector.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

#include <arpa/inet.h>
#include <cstring>
#include <dirent.h>
#include <linux/inet_diag.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <linux/sock_diag.h>
#include <linux/tcp.h>
#include <linux/unix_diag.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {

constexpr quint8 kTcpEstablished = 1;
constexpr quint8 kTcpSynSent = 2;
constexpr quint8 kTcpListen = 10;
constexpr quint8 kTcpCloseWait = 8;

struct RawInetSocket {
    int family = AF_INET;
    quint8 state = 0;
    QString srcAddr;
    QString dstAddr;
    quint16 srcPort = 0;
    quint16 dstPort = 0;
    quint32 inode = 0;
    quint64 bytesSent = 0;
    quint64 bytesReceived = 0;
    quint32 rttUs = 0;
};

struct RawUnixSocket {
    quint32 inode = 0;
    quint32 peerInode = 0;
    QString path;
};

bool isLoopbackAddr(const QString &addr) {
    return addr == QLatin1String("127.0.0.1")
        || addr == QLatin1String("::1")
        || addr == QLatin1String("::ffff:127.0.0.1")
        || addr.startsWith(QLatin1String("127."));
}

QString formatIp(int family, const quint32 addr[4]) {
    char buf[INET6_ADDRSTRLEN] = {};
    if (family == AF_INET) {
        in_addr a{};
        a.s_addr = addr[0];
        if (inet_ntop(AF_INET, &a, buf, sizeof(buf)))
            return QString::fromLatin1(buf);
    } else if (family == AF_INET6) {
        in6_addr a{};
        std::memcpy(&a, addr, sizeof(a));
        if (inet_ntop(AF_INET6, &a, buf, sizeof(buf))) {
            QString s = QString::fromLatin1(buf);
            if (s.startsWith(QLatin1String("::ffff:")))
                return s.mid(7);
            return s;
        }
    }
    return {};
}

void queryInetDiag(int fd, int family, QVector<RawInetSocket> &out) {
    struct {
        nlmsghdr nlh;
        inet_diag_req_v2 req;
    } msg{};

    msg.nlh.nlmsg_len = sizeof(msg);
    msg.nlh.nlmsg_type = SOCK_DIAG_BY_FAMILY;
    msg.nlh.nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
    msg.nlh.nlmsg_seq = static_cast<quint32>(family);

    msg.req.sdiag_family = static_cast<quint8>(family);
    msg.req.sdiag_protocol = IPPROTO_TCP;
    msg.req.idiag_ext = 1u << (INET_DIAG_INFO - 1);
    msg.req.idiag_states = (1u << kTcpEstablished) | (1u << kTcpListen)
                         | (1u << kTcpSynSent) | (1u << kTcpCloseWait);

    if (send(fd, &msg, sizeof(msg), 0) < 0)
        return;

    alignas(8) char buffer[65536];
    while (true) {
        ssize_t len = recv(fd, buffer, sizeof(buffer), 0);
        if (len <= 0)
            break;

        bool done = false;
        for (auto *nlh = reinterpret_cast<nlmsghdr *>(buffer);
             NLMSG_OK(nlh, static_cast<size_t>(len));
             nlh = NLMSG_NEXT(nlh, len)) {
            if (nlh->nlmsg_type == NLMSG_DONE) {
                done = true;
                break;
            }
            if (nlh->nlmsg_type == NLMSG_ERROR) {
                done = true;
                break;
            }
            if (nlh->nlmsg_len < NLMSG_LENGTH(sizeof(inet_diag_msg)))
                continue;

            const auto *diag = static_cast<const inet_diag_msg *>(NLMSG_DATA(nlh));
            RawInetSocket s;
            s.family = diag->idiag_family;
            s.state = diag->idiag_state;
            s.srcPort = ntohs(diag->id.idiag_sport);
            s.dstPort = ntohs(diag->id.idiag_dport);
            s.srcAddr = formatIp(diag->idiag_family, diag->id.idiag_src);
            s.dstAddr = formatIp(diag->idiag_family, diag->id.idiag_dst);
            s.inode = diag->idiag_inode;

            int rtaLen = static_cast<int>(nlh->nlmsg_len) - static_cast<int>(NLMSG_LENGTH(sizeof(inet_diag_msg)));
            for (auto *rta = reinterpret_cast<const rtattr *>(diag + 1);
                 RTA_OK(rta, rtaLen);
                 rta = RTA_NEXT(rta, rtaLen)) {
                if (rta->rta_type == INET_DIAG_INFO && RTA_PAYLOAD(rta) >= offsetof(tcp_info, tcpi_bytes_received) + sizeof(__u64)) {
                    const auto *ti = static_cast<const tcp_info *>(RTA_DATA(rta));
                    s.rttUs = ti->tcpi_rtt;
                    s.bytesReceived = ti->tcpi_bytes_received;
                    if (RTA_PAYLOAD(rta) >= offsetof(tcp_info, tcpi_bytes_sent) + sizeof(__u64))
                        s.bytesSent = ti->tcpi_bytes_sent;
                    else
                        s.bytesSent = ti->tcpi_bytes_acked;
                }
            }
            out.append(s);
        }
        if (done)
            break;
    }
}

void queryUnixDiag(int fd, QVector<RawUnixSocket> &out) {
    struct {
        nlmsghdr nlh;
        unix_diag_req req;
    } msg{};

    msg.nlh.nlmsg_len = sizeof(msg);
    msg.nlh.nlmsg_type = SOCK_DIAG_BY_FAMILY;
    msg.nlh.nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
    msg.nlh.nlmsg_seq = 99;

    msg.req.sdiag_family = AF_UNIX;
    msg.req.udiag_states = ~0u;
    msg.req.udiag_show = UDIAG_SHOW_NAME | UDIAG_SHOW_PEER;

    if (send(fd, &msg, sizeof(msg), 0) < 0)
        return;

    alignas(8) char buffer[65536];
    while (true) {
        ssize_t len = recv(fd, buffer, sizeof(buffer), 0);
        if (len <= 0)
            break;

        bool done = false;
        for (auto *nlh = reinterpret_cast<nlmsghdr *>(buffer);
             NLMSG_OK(nlh, static_cast<size_t>(len));
             nlh = NLMSG_NEXT(nlh, len)) {
            if (nlh->nlmsg_type == NLMSG_DONE || nlh->nlmsg_type == NLMSG_ERROR) {
                done = true;
                break;
            }
            if (nlh->nlmsg_len < NLMSG_LENGTH(sizeof(unix_diag_msg)))
                continue;

            const auto *diag = static_cast<const unix_diag_msg *>(NLMSG_DATA(nlh));
            RawUnixSocket u;
            u.inode = diag->udiag_ino;

            int rtaLen = static_cast<int>(nlh->nlmsg_len) - static_cast<int>(NLMSG_LENGTH(sizeof(unix_diag_msg)));
            for (auto *rta = reinterpret_cast<const rtattr *>(diag + 1);
                 RTA_OK(rta, rtaLen);
                 rta = RTA_NEXT(rta, rtaLen)) {
                if (rta->rta_type == UNIX_DIAG_PEER && RTA_PAYLOAD(rta) >= sizeof(quint32)) {
                    std::memcpy(&u.peerInode, RTA_DATA(rta), sizeof(quint32));
                } else if (rta->rta_type == UNIX_DIAG_NAME && RTA_PAYLOAD(rta) > 0) {
                    const char *name = static_cast<const char *>(RTA_DATA(rta));
                    const size_t nlen = RTA_PAYLOAD(rta);
                    if (name[0] == '\0' && nlen > 1) {
                        u.path = QStringLiteral("@") + QString::fromUtf8(name + 1, static_cast<int>(strnlen(name + 1, nlen - 1)));
                    } else {
                        u.path = QString::fromUtf8(name, static_cast<int>(strnlen(name, nlen)));
                    }
                }
            }
            if (u.inode != 0)
                out.append(u);
        }
        if (done)
            break;
    }
}

QString readTextFile(const QString &path, qint64 maxBytes = 65536) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(f.read(maxBytes));
}

QString readCmdline(qint64 pid) {
    QFile f(QStringLiteral("/proc/%1/cmdline").arg(pid));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    QByteArray raw = f.read(16384);
    if (raw.isEmpty())
        return {};
    while (!raw.isEmpty() && raw.back() == '\0')
        raw.chop(1);
    for (char &ch : raw) {
        if (ch == '\0')
            ch = ' ';
    }
    return QString::fromUtf8(raw);
}

QString readSymlinkTarget(const QString &path) {
    char buf[PATH_MAX] = {};
    const ssize_t n = readlink(path.toUtf8().constData(), buf, sizeof(buf) - 1);
    if (n <= 0)
        return {};
    buf[n] = '\0';
    return QString::fromUtf8(buf);
}

QString cleanModelBasename(const QString &rawPath) {
    QString p = rawPath.trimmed();
    while (p.endsWith('/'))
        p.chop(1);
    if (p.isEmpty())
        return {};
    const QFileInfo fi(p);
    // Recognize HuggingFace hub cache layout (models--org--repo/snapshots/<hash>/...) first.
    static const QRegularExpression hfRe(QStringLiteral(R"(models--([^/]+)/snapshots/)"));
    const auto hfMatch = hfRe.match(p);
    if (hfMatch.hasMatch())
        return hfMatch.captured(1).replace(QLatin1String("--"), QLatin1String("/"));

    QString base = fi.fileName();
    if (base.isEmpty())
        return {};
    // Strip generic shard/layer filenames (e.g. model-00001-of-00004.safetensors, layer_00.bin, embed.bin) to their parent model directory name.
    static const QRegularExpression shardRe(
        QStringLiteral(R"(^(model|pytorch_model|diffusion_pytorch_model|consolidated|adapter_model|weights|shard|layer|embed|lm_head|hot_.*_experts)([._-].*)?\.(safetensors|bin|pt|pth)$)"),
        QRegularExpression::CaseInsensitiveOption);
    if (shardRe.match(base).hasMatch()) {
        const QString parent = fi.dir().dirName();
        if (!parent.isEmpty() && parent != QLatin1String("snapshots") && !parent.startsWith(QLatin1String("models--")))
            return parent;
        if (parent.startsWith(QLatin1String("models--")))
            return parent.mid(8).replace(QLatin1String("--"), QLatin1String("/"));
    }
    return base;
}

bool isModelWeightPath(const QString &path) {
    if (path.isEmpty() || path.startsWith(QLatin1String("/usr/lib")) || path.startsWith(QLatin1String("/lib/")))
        return false;
    const QString lower = path.toLower();
    static const char *exts[] = {
        ".gguf", ".safetensors", ".ckpt", ".pt", ".pth", ".onnx", ".engine", ".ggml", ".mlx"
    };
    for (const char *ext : exts) {
        if (lower.endsWith(QLatin1String(ext)))
            return true;
    }
    if (lower.endsWith(QLatin1String(".bin")) && (lower.contains(QLatin1String("model")) || lower.contains(QLatin1String("whisper")) || lower.contains(QLatin1String("ggml"))))
        return true;
    return false;
}

bool looksLikeMlKeyword(const QString &text) {
    static const QRegularExpression re(
        QStringLiteral(R"((llama|vllm|ollama|sglang|comfy|hermes|whisper|kokoro|chatterbox|tts|diffus|torch|train|finetune|accelerate|deepspeed|exllama|kobold|tabby|litellm|open-webui|uvicorn|fastapi|gunicorn|triton|-serve\b|-infer\b))"),
        QRegularExpression::CaseInsensitiveOption);
    return re.match(text).hasMatch();
}

} // namespace

ProcCollector::ProcCollector() {
    m_clkTck = sysconf(_SC_CLK_TCK);
    if (m_clkTck <= 0)
        m_clkTck = 100;
    m_pageSize = sysconf(_SC_PAGESIZE);
    if (m_pageSize <= 0)
        m_pageSize = 4096;

    const QString statText = readTextFile(QStringLiteral("/proc/stat"));
    static const QRegularExpression btimeRe(QStringLiteral(R"(^btime\s+(\d+))"), QRegularExpression::MultilineOption);
    const auto m = btimeRe.match(statText);
    if (m.hasMatch())
        m_bootTimeMs = m.captured(1).toLongLong() * 1000LL;
}

QString ProcCollector::parseSystemdUnit(const QString &cgroupContent) {
    const QStringList lines = cgroupContent.split('\n', Qt::SkipEmptyParts);
    for (const QString &line : lines) {
        const int secondColon = line.indexOf(':', line.indexOf(':') + 1);
        if (secondColon < 0)
            continue;
        const QString path = line.mid(secondColon + 1).trimmed();
        const QStringList segments = path.split('/', Qt::SkipEmptyParts);
        for (int i = segments.size() - 1; i >= 0; --i) {
            const QString &seg = segments[i];
            if (seg.endsWith(QLatin1String(".service"))
                && !seg.startsWith(QLatin1String("user@"))
                && !seg.startsWith(QLatin1String("app-com.mitchellh.ghostty"))
                && !seg.startsWith(QLatin1String("wayland-wm"))) {
                return seg;
            }
            if (seg.startsWith(QLatin1String("app-")) && seg.endsWith(QLatin1String(".scope"))) {
                return seg;
            }
        }
    }
    return {};
}

QStringList ProcCollector::extractModelsFromCmdline(const QString &cmdline) {
    QStringList models;
    QSet<QString> seen;
    auto addModel = [&](const QString &candidate) {
        const QString clean = cleanModelBasename(candidate);
        if (clean.isEmpty() || clean.size() < 2 || seen.contains(clean))
            return;
        seen.insert(clean);
        models.append(clean);
    };

    const QStringList tokens = cmdline.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    const bool isPythonCmd = !tokens.isEmpty() && QFileInfo(tokens[0]).fileName().startsWith(QLatin1String("python"));
    static const QSet<QString> valueFlags = {
        QStringLiteral("-m"),
        QStringLiteral("--model"),
        QStringLiteral("--model-dir"),
        QStringLiteral("--model-path"),
        QStringLiteral("--experts-quant"),
        QStringLiteral("--dflash-dir"),
        QStringLiteral("--draft-model"),
        QStringLiteral("--lora"),
        QStringLiteral("--checkpoint"),
        QStringLiteral("--ckpt"),
        QStringLiteral("--weights"),
        QStringLiteral("--mmproj"),
        QStringLiteral("--hf-repo"),
        QStringLiteral("--voice"),
        QStringLiteral("--tts-model")
    };

    for (int i = 0; i < tokens.size(); ++i) {
        const QString &tok = tokens[i];
        const int eq = tok.indexOf('=');
        if (eq > 0) {
            const QString flag = tok.left(eq);
            const QString val = tok.mid(eq + 1);
            if (valueFlags.contains(flag)) {
                addModel(val);
                continue;
            }
        }
        if (tok == QLatin1String("-m") && isPythonCmd) {
            // In "python -m pkg.mod", -m specifies a Python module, not a model weight file.
            if (i + 1 < tokens.size())
                ++i;
            continue;
        }
        if (valueFlags.contains(tok) && i + 1 < tokens.size() && !tokens[i + 1].startsWith('-')) {
            addModel(tokens[++i]);
            continue;
        }
        if (isModelWeightPath(tok)) {
            addModel(tok);
            continue;
        }
        // Catch directory paths clearly pointing at a model folder (e.g. /models/llm/Qwen4-35B).
        if (tok.contains(QLatin1String("/models/")) && !tok.startsWith('-')) {
            addModel(tok);
        }
    }
    return models;
}

QStringList ProcCollector::extractModelsFromPaths(const QStringList &paths) {
    QStringList models;
    QSet<QString> seen;
    for (const QString &p : paths) {
        if (!isModelWeightPath(p))
            continue;
        const QString clean = cleanModelBasename(p);
        if (clean.isEmpty() || seen.contains(clean))
            continue;
        seen.insert(clean);
        models.append(clean);
    }
    return models;
}

bool ProcCollector::isDesktopNoise(const QString &comm, const QString &cmdline) {
    if (cmdline.contains(QLatin1String("--type=gpu-process"))
        || cmdline.contains(QLatin1String("--type=renderer"))
        || cmdline.contains(QLatin1String("--type=utility"))
        || cmdline.contains(QLatin1String("--type=zygote"))
        || cmdline.contains(QLatin1String("--type=crashpad"))
        || cmdline.contains(QLatin1String("chrome_crashpad_handler"))) {
        return true;
    }
    static const QSet<QString> desktopComms = {
        QStringLiteral("brave"), QStringLiteral("chromium"), QStringLiteral("chrome"),
        QStringLiteral("chrome_crashpad"), QStringLiteral("firefox"), QStringLiteral("Discord"),
        QStringLiteral("signal-desktop"), QStringLiteral("1password"), QStringLiteral("nautilus"),
        QStringLiteral("steam"), QStringLiteral("steamwebhelper"), QStringLiteral("gitkraken"),
        QStringLiteral("antigravity"), QStringLiteral("Hyprland"), QStringLiteral("Xwayland"),
        QStringLiteral("waybar"), QStringLiteral("quickshell"), QStringLiteral("ghostty"),
        QStringLiteral("kitty"), QStringLiteral("alacritty"), QStringLiteral("WebKitNetworkPr"),
        QStringLiteral("WebKitWebProces"), QStringLiteral("xdg-desktop-por"), QStringLiteral("enikk"),
        QStringLiteral("dbus-broker"), QStringLiteral("dbus-broker-lau"),
        QStringLiteral("at-spi-dbus-bus"), QStringLiteral("at-spi2-registr"),
        QStringLiteral("omarchy-launch-")
    };
    if (desktopComms.contains(comm) || comm.startsWith(QLatin1String("omarchy-")))
        return true;
    // Shell wrappers and compilers aren't ML nodes.
    if (comm == QLatin1String("sh") || comm == QLatin1String("bash") || comm == QLatin1String("zsh")
        || comm == QLatin1String("c++") || comm == QLatin1String("cc1plus")
        || comm == QLatin1String("gcc") || comm == QLatin1String("clang")
        || comm == QLatin1String("cmake") || comm == QLatin1String("make")) {
        return true;
    }
    return false;
}

QString ProcCollector::friendlyProcessName(const QString &comm, const QString &cmdline, const QString &systemdUnit) {
    const QStringList parts = cmdline.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    if (comm == QLatin1String("python") || comm == QLatin1String("python3")
        || comm == QLatin1String("node") || comm == QLatin1String("node-MainThread")
        || comm == QLatin1String("MainThread")) {
        // Extract project name from venv path if present (e.g. /opt/ComfyUI/.venv/bin/python).
        if (!parts.isEmpty()) {
            static const QRegularExpression venvRe(QStringLiteral(R"(/([^/]+)/(\.?venv|sparse-venv)/bin/)"));
            const auto vm = venvRe.match(parts[0]);
            if (vm.hasMatch())
                return vm.captured(1);
        }
        if (!systemdUnit.isEmpty() && systemdUnit.endsWith(QLatin1String(".service"))) {
            QString unit = systemdUnit;
            unit.chop(8);
            if (!unit.startsWith(QLatin1String("dbus-")) && !unit.startsWith(QLatin1String("app-")))
                return unit;
        }
        // Check -m <module> or script path.
        for (int i = 1; i < parts.size(); ++i) {
            if (parts[i] == QLatin1String("-m") && i + 1 < parts.size())
                return parts[i + 1];
            if (parts[i] == QLatin1String("-c"))
                break;
            if (!parts[i].startsWith('-')) {
                const QFileInfo fi(parts[i]);
                if (fi.fileName() == QLatin1String("index.js") || fi.fileName() == QLatin1String("main.py")
                    || fi.fileName() == QLatin1String("server.py") || fi.fileName() == QLatin1String("app.py")) {
                    const QString parent = fi.dir().dirName();
                    if (!parent.isEmpty() && parent != QLatin1String("server") && parent != QLatin1String("src"))
                        return parent;
                }
                return fi.fileName();
            }
        }
    }
    // Recover full binary basename when Linux truncates /proc/<pid>/comm at 15 chars.
    if (comm.size() >= 15 && !parts.isEmpty()) {
        const QString base = QFileInfo(parts[0]).fileName();
        if (base.startsWith(comm))
            return base;
    }
    if (!systemdUnit.isEmpty() && systemdUnit.endsWith(QLatin1String(".service"))) {
        QString unit = systemdUnit;
        unit.chop(8);
        if (comm == QLatin1String("hermes") && unit == QLatin1String("hermes-gateway"))
            return unit;
    }
    return comm;
}

QString ProcCollector::classifyRole(const ProcessInfo &info, bool onGpu, bool isComputeGpu, bool connectedToMl) {
    if (isDesktopNoise(info.comm, info.cmdline))
        return QStringLiteral("desktop");

    // Electron/Chromium desktop shells without ML ports or compute contexts are UI wrappers.
    if (info.cmdline.contains(QLatin1String("electron")) && info.listeningPorts.isEmpty() && !isComputeGpu)
        return QStringLiteral("desktop");

    const QString combined = info.comm + QLatin1Char(' ') + info.cmdline + QLatin1Char(' ') + info.systemdUnit;
    static const QRegularExpression trainRe(
        QStringLiteral(R"(\b(train|trainer|finetune|torchrun|accelerate|deepspeed|axolotl|unsloth|trl|rlhf|grpo|ppo|sft|eval_loop)\b)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression serverRe(
        QStringLiteral(R"((llama-server|vllm|ollama|sglang|comfyui|whisper|kokoro|chatterbox|tts|text-generation|triton|exllama|kobold|tabby|uvicorn|gunicorn|fastapi|[a-z0-9]+-serve\b|[a-z0-9]+-infer\b))"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression agentRe(
        QStringLiteral(R"((hermes|litellm|open-webui|mcp-server|langchain|langgraph|autogen|crewai))"),
        QRegularExpression::CaseInsensitiveOption);

    const bool hasServicePort = !info.listeningPorts.isEmpty();
    if (trainRe.match(combined).hasMatch() && !serverRe.match(combined).hasMatch())
        return QStringLiteral("compute");
    if (serverRe.match(combined).hasMatch() || (isComputeGpu && hasServicePort && !agentRe.match(combined).hasMatch()))
        return QStringLiteral("server");
    if (agentRe.match(combined).hasMatch()) {
        if (info.comm != QLatin1String("hermes") && info.systemdUnit == QLatin1String("hermes-gateway.service")
            && !hasServicePort && !onGpu) {
            return QStringLiteral("system");
        }
        return QStringLiteral("agent");
    }
    if (isComputeGpu)
        return QStringLiteral("compute");
    if (onGpu && !isComputeGpu)
        return QStringLiteral("desktop");
    if (connectedToMl)
        return QStringLiteral("agent");
    return QStringLiteral("system");
}

qint64 ProcCollector::resolveLocalTcpClientPid(quint16 localPort) const {
    if (localPort == 0)
        return 0;

    // Query inet_diag for the exact established socket owning localPort.
    const int nl = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC, NETLINK_SOCK_DIAG);
    if (nl < 0)
        return 0;

    QVector<RawInetSocket> sockets;
    queryInetDiag(nl, AF_INET, sockets);
    queryInetDiag(nl, AF_INET6, sockets);
    close(nl);

    quint32 targetInode = 0;
    for (const auto &s : sockets) {
        if (s.state == kTcpEstablished && s.srcPort == localPort && isLoopbackAddr(s.srcAddr)) {
            targetInode = s.inode;
            break;
        }
    }
    if (targetInode == 0)
        return 0;

    const QString needle = QStringLiteral("socket:[%1]").arg(targetInode);
    DIR *procDir = opendir("/proc");
    if (!procDir)
        return 0;
    qint64 foundPid = 0;
    while (dirent *ent = readdir(procDir)) {
        if (ent->d_name[0] < '0' || ent->d_name[0] > '9')
            continue;
        const QString fdDirPath = QStringLiteral("/proc/%1/fd").arg(QString::fromLatin1(ent->d_name));
        DIR *fdDir = opendir(fdDirPath.toUtf8().constData());
        if (!fdDir)
            continue;
        while (dirent *fent = readdir(fdDir)) {
            if (fent->d_name[0] == '.')
                continue;
            const QString target = readSymlinkTarget(fdDirPath + QLatin1Char('/') + QString::fromLatin1(fent->d_name));
            if (target == needle) {
                foundPid = QByteArray(ent->d_name).toLongLong();
                break;
            }
        }
        closedir(fdDir);
        if (foundPid > 0)
            break;
    }
    closedir(procDir);
    return foundPid;
}

ProcSnapshot ProcCollector::sample(const QSet<qint64> &gpuPids, const QSet<qint64> &computeGpuPids) {
    ProcSnapshot snap;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();

    // Step 1: Query Linux kernel socket table via NETLINK_SOCK_DIAG.
    QVector<RawInetSocket> inetSockets;
    QVector<RawUnixSocket> unixSockets;
    const int nl = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC, NETLINK_SOCK_DIAG);
    if (nl >= 0) {
        queryInetDiag(nl, AF_INET, inetSockets);
        queryInetDiag(nl, AF_INET6, inetSockets);
        queryUnixDiag(nl, unixSockets);
        close(nl);
    }

    // Collect the set of inodes we actually care about so /proc/<pid>/fd lookup stays fast.
    QSet<quint32> interestingInodes;
    for (const auto &s : inetSockets) {
        if (s.inode != 0)
            interestingInodes.insert(s.inode);
    }
    for (const auto &u : unixSockets) {
        if (u.inode != 0 && (!u.path.isEmpty() || u.peerInode != 0))
            interestingInodes.insert(u.inode);
    }

    // Step 2: Walk /proc to collect process metadata and map socket inodes to PIDs.
    QHash<quint32, qint64> inodeToPid;
    QSet<qint64> livePids;

    DIR *procDir = opendir("/proc");
    if (procDir) {
        while (dirent *ent = readdir(procDir)) {
            if (ent->d_name[0] < '0' || ent->d_name[0] > '9')
                continue;
            const qint64 pid = QByteArray(ent->d_name).toLongLong();
            if (pid <= 0)
                continue;
            livePids.insert(pid);

            const QString statRaw = readTextFile(QStringLiteral("/proc/%1/stat").arg(pid), 4096);
            if (statRaw.isEmpty())
                continue;
            const int lparen = statRaw.indexOf('(');
            const int rparen = statRaw.lastIndexOf(')');
            if (lparen < 0 || rparen <= lparen)
                continue;

            const QString comm = statRaw.mid(lparen + 1, rparen - lparen - 1);
            const QStringList fields = statRaw.mid(rparen + 2).split(' ', Qt::SkipEmptyParts);
            if (fields.size() < 22)
                continue;

            const qint64 ppid = fields[1].toLongLong();
            const quint64 utime = fields[11].toULongLong();
            const quint64 stime = fields[12].toULongLong();
            const qint64 startTicks = fields[19].toLongLong();
            const quint64 rssPages = fields[21].toULongLong();

            auto &cached = m_cache[pid];
            if (cached.startTicks != startTicks) {
                cached = CachedStatic{};
                cached.startTicks = startTicks;
                cached.comm = comm;
                cached.cmdline = readCmdline(pid);
                cached.cwd = readSymlinkTarget(QStringLiteral("/proc/%1/cwd").arg(pid));
                cached.systemdUnit = parseSystemdUnit(readTextFile(QStringLiteral("/proc/%1/cgroup").arg(pid), 4096));
                cached.cmdlineModels = extractModelsFromCmdline(cached.cmdline);
                // Extract absolute paths passed on cmdline (e.g. --model-dir /mnt/nvme/...) for drive attribution.
                const QStringList cmdToks = cached.cmdline.split(' ', Qt::SkipEmptyParts);
                for (const QString &tok : cmdToks) {
                    QString candidate = tok;
                    const int eq = candidate.indexOf('=');
                    if (eq > 0 && candidate.startsWith('-'))
                        candidate = candidate.mid(eq + 1);
                    if (candidate.startsWith('/') && !candidate.startsWith(QLatin1String("/usr/"))
                        && !candidate.startsWith(QLatin1String("/lib/")) && !candidate.startsWith(QLatin1String("/bin/"))
                        && !candidate.startsWith(QLatin1String("/etc/")) && !candidate.startsWith(QLatin1String("/proc/"))) {
                        if (!cached.cmdlinePaths.contains(candidate))
                            cached.cmdlinePaths.append(candidate);
                    }
                }
            }

            ProcessInfo info;
            info.pid = pid;
            info.ppid = ppid;
            info.comm = comm;
            info.cmdline = cached.cmdline;
            info.cwd = cached.cwd;
            info.systemdUnit = cached.systemdUnit;
            info.rssBytes = rssPages * static_cast<quint64>(m_pageSize);
            info.startEpochMs = m_bootTimeMs + (startTicks * 1000LL) / m_clkTck;

            // Compute CPU utilization delta.
            const quint64 totalTicks = utime + stime;
            if (m_prevCpu.contains(pid)) {
                const auto &prev = m_prevCpu[pid];
                const qint64 dtMs = nowMs - prev.sampleMs;
                if (dtMs > 50 && totalTicks >= prev.totalTicks) {
                    const double cpuSec = static_cast<double>(totalTicks - prev.totalTicks) / static_cast<double>(m_clkTck);
                    info.cpuPercent = (cpuSec / (static_cast<double>(dtMs) / 1000.0)) * 100.0;
                }
            }
            m_prevCpu[pid] = CpuSample{totalTicks, nowMs};

            // Scan /proc/<pid>/fd for socket inodes (and model files for ML/GPU processes).
            const bool inspectModels = gpuPids.contains(pid) || looksLikeMlKeyword(comm) || looksLikeMlKeyword(info.cmdline);
            const bool inspectMemIo = inspectModels || info.rssBytes >= 32ULL * 1024 * 1024;

            if (inspectMemIo) {
                // Parse RssAnon / RssFile (mmap'd model weights) / VmSwap from /proc/<pid>/status.
                QFile stFile(QStringLiteral("/proc/%1/status").arg(pid));
                if (stFile.open(QIODevice::ReadOnly)) {
                    const QList<QByteArray> lines = stFile.read(4096).split('\n');
                    for (const QByteArray &line : lines) {
                        auto parseKb = [](const QByteArray &l) -> quint64 {
                            const int c = l.indexOf(':');
                            if (c < 0)
                                return 0ULL;
                            const QList<QByteArray> ps = l.mid(c + 1).trimmed().split(' ');
                            return ps.isEmpty() ? 0ULL : ps.first().toULongLong() * 1024ULL;
                        };
                        if (line.startsWith("RssAnon:"))
                            info.rssAnonBytes = parseKb(line);
                        else if (line.startsWith("RssFile:"))
                            info.rssFileBytes = parseKb(line);
                        else if (line.startsWith("VmSwap:"))
                            info.swapBytes = parseKb(line);
                    }
                }

                // Parse /proc/<pid>/io for live per-process physical disk read/write rates.
                QFile ioFile(QStringLiteral("/proc/%1/io").arg(pid));
                if (ioFile.open(QIODevice::ReadOnly)) {
                    quint64 rBytes = 0;
                    quint64 wBytes = 0;
                    const QList<QByteArray> lines = ioFile.read(1024).split('\n');
                    for (const QByteArray &line : lines) {
                        if (line.startsWith("read_bytes:"))
                            rBytes = line.mid(11).trimmed().toULongLong();
                        else if (line.startsWith("write_bytes:"))
                            wBytes = line.mid(12).trimmed().toULongLong();
                    }
                    info.ioReadTotalBytes = rBytes;
                    info.ioWriteTotalBytes = wBytes;
                    if (m_prevIo.contains(pid)) {
                        const auto &prevIo = m_prevIo[pid];
                        const qint64 dtMs = nowMs - prevIo.sampleMs;
                        if (dtMs > 50) {
                            const double dtSec = static_cast<double>(dtMs) / 1000.0;
                            if (rBytes >= prevIo.readBytes)
                                info.ioReadBytesPerSec = static_cast<double>(rBytes - prevIo.readBytes) / dtSec;
                            if (wBytes >= prevIo.writeBytes)
                                info.ioWriteBytesPerSec = static_cast<double>(wBytes - prevIo.writeBytes) / dtSec;
                        }
                    }
                    m_prevIo[pid] = IoSample{rBytes, wBytes, nowMs};
                }
            }

            QStringList openModelPaths;
            const QString fdDirPath = QStringLiteral("/proc/%1/fd").arg(pid);
            if (DIR *fdDir = opendir(fdDirPath.toUtf8().constData())) {
                while (dirent *fent = readdir(fdDir)) {
                    if (fent->d_name[0] == '.')
                        continue;
                    const QString target = readSymlinkTarget(fdDirPath + QLatin1Char('/') + QString::fromLatin1(fent->d_name));
                    if (target.startsWith(QLatin1String("socket:[")) && target.endsWith(']')) {
                        const quint32 ino = target.mid(8, target.size() - 9).toUInt();
                        if (interestingInodes.contains(ino) && !inodeToPid.contains(ino))
                            inodeToPid.insert(ino, pid);
                    } else if (inspectModels && isModelWeightPath(target)) {
                        openModelPaths.append(target);
                    }
                }
                closedir(fdDir);
            }

            // Periodically scan /proc/<pid>/maps for mmap'd model weights (safetensors/gguf)
            // on GPU or ML processes without scanning all system processes.
            if (inspectModels && (nowMs - cached.lastMapScanMs > 2000)) {
                cached.lastMapScanMs = nowMs;
                QStringList mapPaths;
                QFile mapsFile(QStringLiteral("/proc/%1/maps").arg(pid));
                if (mapsFile.open(QIODevice::ReadOnly)) {
                    int linesRead = 0;
                    while (!mapsFile.atEnd() && linesRead++ < 4000) {
                        const QByteArray line = mapsFile.readLine();
                        const int slash = line.indexOf('/');
                        if (slash > 0) {
                            const QString path = QString::fromUtf8(line.mid(slash)).trimmed();
                            if (isModelWeightPath(path))
                                mapPaths.append(path);
                        }
                    }
                }
                cached.mappedModels = extractModelsFromPaths(mapPaths);
                QStringList uniqMapPaths;
                for (const QString &mp : mapPaths) {
                    if (!uniqMapPaths.contains(mp))
                        uniqMapPaths.append(mp);
                    if (uniqMapPaths.size() >= 16)
                        break;
                }
                cached.mappedPaths = uniqMapPaths;
            }

            QStringList models = cached.cmdlineModels;
            for (const QString &m : extractModelsFromPaths(openModelPaths)) {
                if (!models.contains(m))
                    models.append(m);
            }
            for (const QString &m : cached.mappedModels) {
                if (!models.contains(m))
                    models.append(m);
            }
            info.detectedModels = models;

            QStringList allPaths = openModelPaths;
            for (const QString &mp : cached.mappedPaths) {
                if (!allPaths.contains(mp))
                    allPaths.append(mp);
            }
            for (const QString &cp : cached.cmdlinePaths) {
                if (!allPaths.contains(cp))
                    allPaths.append(cp);
            }
            info.openModelPaths = allPaths;
            info.displayName = friendlyProcessName(info.comm, info.cmdline, info.systemdUnit);

            snap.processes.insert(pid, info);
        }
        closedir(procDir);
    }

    // Prune exited PIDs from caches.
    for (auto it = m_cache.begin(); it != m_cache.end();) {
        if (!livePids.contains(it.key()))
            it = m_cache.erase(it);
        else
            ++it;
    }
    for (auto it = m_prevCpu.begin(); it != m_prevCpu.end();) {
        if (!livePids.contains(it.key()))
            it = m_prevCpu.erase(it);
        else
            ++it;
    }
    for (auto it = m_prevIo.begin(); it != m_prevIo.end();) {
        if (!livePids.contains(it.key()))
            it = m_prevIo.erase(it);
        else
            ++it;
    }

    // Step 3: Populate listening ports and build local TCP connection map.
    QHash<QString, qint64> localEndpointToPid; // "port->peerPort" -> pid
    for (const auto &s : inetSockets) {
        const qint64 pid = inodeToPid.value(s.inode, 0);
        if (pid <= 0 || !snap.processes.contains(pid))
            continue;
        if (s.state == kTcpListen) {
            auto &ports = snap.processes[pid].listeningPorts;
            if (!ports.contains(s.srcPort))
                ports.append(s.srcPort);
            snap.listeningPortToPid.insert(s.srcPort, pid);
        } else if (s.state == kTcpEstablished || s.state == kTcpSynSent || s.state == kTcpCloseWait) {
            if (isLoopbackAddr(s.srcAddr)) {
                snap.localTcpPortToPid.insert(s.srcPort, pid);
                const QString epKey = QStringLiteral("%1:%2->%3:%4")
                                          .arg(s.srcAddr).arg(s.srcPort).arg(s.dstAddr).arg(s.dstPort);
                localEndpointToPid.insert(epKey, pid);
            }
        }
    }

    // Step 4: Resolve directed TCP edges (caller -> listening server).
    QHash<QString, SocketEdgeSample> aggregatedEdges;
    for (const auto &s : inetSockets) {
        if (s.state != kTcpEstablished && s.state != kTcpSynSent)
            continue;
        const qint64 pid = inodeToPid.value(s.inode, 0);
        if (pid <= 0 || !snap.processes.contains(pid))
            continue;

        if (isLoopbackAddr(s.srcAddr) && isLoopbackAddr(s.dstAddr)) {
            const qint64 dstListener = snap.listeningPortToPid.value(s.dstPort, 0);
            const qint64 srcListener = snap.listeningPortToPid.value(s.srcPort, 0);

            // Process only the client side (where remote port is the server listener)
            // so each TCP pair produces one clean directed caller -> callee edge.
            if (dstListener > 0 && dstListener != pid && srcListener != pid) {
                const QString edgeKey = QStringLiteral("tcp:%1->%2:%3").arg(pid).arg(dstListener).arg(s.dstPort);
                auto &edge = aggregatedEdges[edgeKey];
                if (edge.key.isEmpty()) {
                    edge.key = edgeKey;
                    edge.srcPid = pid;
                    edge.dstPid = dstListener;
                    edge.protocol = QStringLiteral("tcp");
                    edge.srcAddr = s.srcAddr;
                    edge.dstAddr = s.dstAddr;
                    edge.srcPort = s.srcPort;
                    edge.dstPort = s.dstPort;
                }
                edge.bytesSent += s.bytesSent;
                edge.bytesReceived += s.bytesReceived;
                if (s.rttUs > 0)
                    edge.rttUs = s.rttUs;
            } else if (dstListener == 0 && srcListener == 0) {
                // Fallback: look up reverse tuple when listener binds another interface.
                const QString revKey = QStringLiteral("%1:%2->%3:%4")
                                           .arg(s.dstAddr).arg(s.dstPort).arg(s.srcAddr).arg(s.srcPort);
                const qint64 peerPid = localEndpointToPid.value(revKey, 0);
                if (peerPid > 0 && peerPid != pid && s.srcPort > s.dstPort) {
                    const QString edgeKey = QStringLiteral("tcp:%1->%2:%3").arg(pid).arg(peerPid).arg(s.dstPort);
                    auto &edge = aggregatedEdges[edgeKey];
                    if (edge.key.isEmpty()) {
                        edge.key = edgeKey;
                        edge.srcPid = pid;
                        edge.dstPid = peerPid;
                        edge.protocol = QStringLiteral("tcp");
                        edge.srcAddr = s.srcAddr;
                        edge.dstAddr = s.dstAddr;
                        edge.srcPort = s.srcPort;
                        edge.dstPort = s.dstPort;
                    }
                    edge.bytesSent += s.bytesSent;
                    edge.bytesReceived += s.bytesReceived;
                }
            }
        }
    }

    // Step 5: Resolve AF_UNIX peer connections between distinct ML-interesting processes.
    QHash<quint32, QString> unixPaths;
    for (const auto &u : unixSockets) {
        if (!u.path.isEmpty())
            unixPaths.insert(u.inode, u.path);
    }
    for (const auto &u : unixSockets) {
        if (u.peerInode == 0)
            continue;
        const qint64 pidA = inodeToPid.value(u.inode, 0);
        const qint64 pidB = inodeToPid.value(u.peerInode, 0);
        if (pidA <= 0 || pidB <= 0 || pidA == pidB)
            continue;
        const QString path = !u.path.isEmpty() ? u.path : unixPaths.value(u.peerInode);
        if (path.isEmpty())
            continue;
        // Skip noisy Wayland/D-Bus/PipeWire/accessibility desktop sockets.
        if (path.contains(QLatin1String("wayland")) || path.contains(QLatin1String("dbus"))
            || path.contains(QLatin1String("at-spi")) || path.endsWith(QLatin1String("/bus"))
            || path.endsWith(QLatin1String("/bus_0")) || path.contains(QLatin1String("pipewire"))
            || path.contains(QLatin1String("pulse")) || path.contains(QLatin1String("X11"))
            || path.contains(QLatin1String("hypr")) || path.contains(QLatin1String("systemd"))
            || path.contains(QLatin1String("keyring")) || path.contains(QLatin1String("fcitx"))
            || path.contains(QLatin1String("gvfs")) || path.contains(QLatin1String("dconf"))
            || path.contains(QLatin1String("portal"))) {
            continue;
        }
        const qint64 srcPid = u.path.isEmpty() ? pidA : pidB;
        const qint64 dstPid = u.path.isEmpty() ? pidB : pidA;
        const QString edgeKey = QStringLiteral("unix:%1->%2:%3").arg(srcPid).arg(dstPid).arg(path);
        if (!aggregatedEdges.contains(edgeKey)) {
            SocketEdgeSample edge;
            edge.key = edgeKey;
            edge.srcPid = srcPid;
            edge.dstPid = dstPid;
            edge.protocol = QStringLiteral("unix");
            edge.unixPath = path;
            aggregatedEdges.insert(edgeKey, edge);
        }
    }

    snap.edges = aggregatedEdges.values().toVector();

    // Step 6: Two-pass role classification so clients connected to ML servers
    // automatically promote from "system" to "agent".
    QSet<qint64> mlCorePids;
    for (auto it = snap.processes.begin(); it != snap.processes.end(); ++it) {
        const qint64 pid = it.key();
        it->role = classifyRole(it.value(), gpuPids.contains(pid), computeGpuPids.contains(pid), false);
        if (it->role == QLatin1String("server") || it->role == QLatin1String("compute")
            || it->role == QLatin1String("agent")) {
            mlCorePids.insert(pid);
        }
    }
    QSet<qint64> peersOfMl;
    for (const auto &e : snap.edges) {
        if (mlCorePids.contains(e.dstPid))
            peersOfMl.insert(e.srcPid);
        if (mlCorePids.contains(e.srcPid))
            peersOfMl.insert(e.dstPid);
    }
    for (const qint64 pid : peersOfMl) {
        if (snap.processes.contains(pid) && snap.processes[pid].role == QLatin1String("system")) {
            snap.processes[pid].role = classifyRole(
                snap.processes[pid], gpuPids.contains(pid), computeGpuPids.contains(pid), true);
        }
    }

    return snap;
}
