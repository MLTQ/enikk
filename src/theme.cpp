// Theme watching follows Omacut (MIT, David Heinemeier Hansson).
#include "theme.h"

#include <QColor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>
#include <cmath>

namespace {

QString blendHex(const QString &baseHex, const QString &mixHex, double weight) {
    const QColor a(baseHex);
    const QColor b(mixHex);
    if (!a.isValid() || !b.isValid())
        return baseHex;
    const auto lerp = [weight](int x, int y) {
        return qBound(0, static_cast<int>(std::lround(x * (1.0 - weight) + y * weight)), 255);
    };
    return QColor(lerp(a.red(), b.red()), lerp(a.green(), b.green()), lerp(a.blue(), b.blue())).name();
}

} // namespace

Theme::Theme(const QString &directory, QObject *parent, const QString &hyprctl)
    : QObject(parent),
      m_directory(directory.isEmpty() ? QDir::homePath() + "/.local/state/omarchy/current" : directory) {
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(80);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_debounce.start(); });
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_debounce.start(); });
    connect(&m_debounce, &QTimer::timeout, this, &Theme::reload);

    // Corners follow Hyprland's effective rounding, which themes and personal
    // overrides can both set, so ask hyprctl rather than reading its config.
    // Without Hyprland the corners stay sharp, like Omarchy's default.
    m_hyprctl = !hyprctl.isEmpty() ? hyprctl
              : directory.isEmpty() && !qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE")
                  ? QStandardPaths::findExecutable("hyprctl") : QString();
    m_roundingTimeout.setSingleShot(true);
    m_roundingTimeout.setInterval(500);
    connect(&m_roundingTimeout, &QTimer::timeout, &m_roundingProcess, &QProcess::kill);
    connect(&m_roundingProcess, &QProcess::errorOccurred, this, [this] { m_roundingTimeout.stop(); });
    connect(&m_roundingProcess, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        m_roundingTimeout.stop();
        const auto value = QJsonDocument::fromJson(m_roundingProcess.readAllStandardOutput()).object().value("int");
        if (code != 0 || status != QProcess::NormalExit || !value.isDouble() || value.toInt(-1) < 0)
            return;
        if (value.toInt() != m_radius) {
            m_radius = value.toInt();
            emit changed();
        }
    });
    m_roundingPoll.setInterval(1000);
    connect(&m_roundingPoll, &QTimer::timeout, this, &Theme::refreshRounding);
    if (!m_hyprctl.isEmpty())
        m_roundingPoll.start();
    reload();
}

Theme::~Theme() {
    if (m_roundingProcess.state() != QProcess::NotRunning) {
        m_roundingProcess.kill();
        m_roundingProcess.waitForFinished(1000);
    }
}

void Theme::refreshRounding() {
    if (m_hyprctl.isEmpty() || m_roundingProcess.state() != QProcess::NotRunning)
        return;
    m_roundingProcess.start(m_hyprctl, {"-j", "getoption", "decoration:rounding"});
    m_roundingTimeout.start();
}

QString Theme::readColorKey(const QString &content, const QString &key, const QString &fallback) {
    const QRegularExpression expression(
        QStringLiteral(R"re(^\s*%1\s*=\s*["'](#[0-9a-fA-F]{6})["'])re").arg(QRegularExpression::escape(key)),
        QRegularExpression::MultilineOption);
    const auto match = expression.match(content);
    return match.hasMatch() ? match.captured(1) : fallback;
}

QString Theme::readAccent(const QString &path) {
    QFile file(path);
    if (file.open(QIODevice::ReadOnly))
        return readColorKey(QString::fromUtf8(file.readAll()), "accent", "#FFD60A");
    return "#FFD60A";
}

// Black or white, whichever reads on the accent (WCAG relative luminance).
QString Theme::accentForeground() const {
    const QColor c(m_accent);
    auto linear = [](double v) { return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
    const double luminance = .2126 * linear(c.redF()) + .7152 * linear(c.greenF()) + .0722 * linear(c.blueF());
    return luminance > .179 ? "black" : "white";
}

void Theme::reload() {
    refreshRounding();
    const auto paths = m_watcher.files() + m_watcher.directories();
    if (!paths.isEmpty())
        m_watcher.removePaths(paths);

    // A theme switch replaces symlinks and files, so watch the parents too and
    // re-arm after every change. Watching the nearest existing ancestor means
    // installing Omarchy later works without restarting the app.
    QString ancestor = m_directory;
    while (!QFileInfo::exists(ancestor) && ancestor != "/")
        ancestor = QFileInfo(ancestor).absolutePath();
    QStringList candidates{ancestor, QFileInfo(ancestor).absolutePath(), m_directory,
                           m_directory + "/theme", m_directory + "/theme/colors.toml"};
    candidates.removeDuplicates();
    for (const auto &path : candidates)
        if (QFileInfo::exists(path))
            m_watcher.addPath(path);

    QString content;
    QFile file(m_directory + "/theme/colors.toml");
    if (file.open(QIODevice::ReadOnly))
        content = QString::fromUtf8(file.readAll());

    const QString accent = readColorKey(content, "accent", "#FFD60A");
    const QString bg = readColorKey(content, "darker_background", readColorKey(content, "background", "#0e0e10"));
    const QString fg = readColorKey(content, "foreground", "#edf2f7");
    const QString surface = readColorKey(content, "background", blendHex(bg, fg, 0.04));
    const QString raised = readColorKey(content, "lighter_background", blendHex(surface, fg, 0.08));
    const QString border = blendHex(raised, fg, 0.14);
    const QString muted = readColorKey(content, "muted", blendHex(surface, fg, 0.45));
    const QString cyan = readColorKey(content, "bright_cyan", readColorKey(content, "cyan", "#5cc8e6"));
    const QString green = readColorKey(content, "bright_green", readColorKey(content, "green", "#63d48c"));
    const QString yellow = readColorKey(content, "bright_yellow", readColorKey(content, "yellow", "#e5b85b"));
    const QString red = readColorKey(content, "bright_red", readColorKey(content, "red", "#e06c75"));
    const QString magenta = readColorKey(content, "bright_magenta", readColorKey(content, "magenta", "#b48ead"));

    const bool anyChanged = accent != m_accent || bg != m_background || surface != m_surface
        || raised != m_surfaceRaised || border != m_border || fg != m_foreground
        || muted != m_muted || cyan != m_cyan || green != m_green
        || yellow != m_yellow || red != m_red || magenta != m_magenta;
    if (anyChanged) {
        m_accent = accent;
        m_background = bg;
        m_surface = surface;
        m_surfaceRaised = raised;
        m_border = border;
        m_foreground = fg;
        m_muted = muted;
        m_cyan = cyan;
        m_green = green;
        m_yellow = yellow;
        m_red = red;
        m_magenta = magenta;
        emit changed();
    }
}
