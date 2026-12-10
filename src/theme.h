#pragma once

#include <QFileSystemWatcher>
#include <QObject>
#include <QProcess>
#include <QTimer>

class Theme : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString accent READ accent NOTIFY changed)
    Q_PROPERTY(QString accentForeground READ accentForeground NOTIFY changed)
    Q_PROPERTY(int radius READ radius NOTIFY changed)
    Q_PROPERTY(QString background READ background NOTIFY changed)
    Q_PROPERTY(QString surface READ surface NOTIFY changed)
    Q_PROPERTY(QString surfaceRaised READ surfaceRaised NOTIFY changed)
    Q_PROPERTY(QString border READ border NOTIFY changed)
    Q_PROPERTY(QString foreground READ foreground NOTIFY changed)
    Q_PROPERTY(QString muted READ muted NOTIFY changed)
    Q_PROPERTY(QString cyan READ cyan NOTIFY changed)
    Q_PROPERTY(QString green READ green NOTIFY changed)
    Q_PROPERTY(QString yellow READ yellow NOTIFY changed)
    Q_PROPERTY(QString red READ red NOTIFY changed)
    Q_PROPERTY(QString magenta READ magenta NOTIFY changed)

public:
    explicit Theme(const QString &currentDirectory = {}, QObject *parent = nullptr, const QString &hyprctl = {});
    ~Theme() override;

    QString accent() const { return m_accent; }
    QString accentForeground() const;
    int radius() const { return m_radius; }
    QString background() const { return m_background; }
    QString surface() const { return m_surface; }
    QString surfaceRaised() const { return m_surfaceRaised; }
    QString border() const { return m_border; }
    QString foreground() const { return m_foreground; }
    QString muted() const { return m_muted; }
    QString cyan() const { return m_cyan; }
    QString green() const { return m_green; }
    QString yellow() const { return m_yellow; }
    QString red() const { return m_red; }
    QString magenta() const { return m_magenta; }

    static QString readAccent(const QString &path);
    static QString readColorKey(const QString &content, const QString &key, const QString &fallback);

signals:
    void changed();

private:
    void reload();
    void refreshRounding();

    QString m_directory;
    QString m_accent = "#FFD60A";
    QString m_background = "#0e0e10";
    QString m_surface = "#16161a";
    QString m_surfaceRaised = "#1e1e24";
    QString m_border = "#2c2c34";
    QString m_foreground = "#edf2f7";
    QString m_muted = "#8b93a0";
    QString m_cyan = "#5cc8e6";
    QString m_green = "#63d48c";
    QString m_yellow = "#e5b85b";
    QString m_red = "#e06c75";
    QString m_magenta = "#b48ead";
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    QString m_hyprctl;
    int m_radius = 0;
    QProcess m_roundingProcess;
    QTimer m_roundingPoll;
    QTimer m_roundingTimeout;
};
