#pragma once

#include <QColor>
#include <QQuickPaintedItem>
#include <QVariantMap>
#include <QVector>

// Renders the synchronized rolling timeline: per-GPU VRAM/SM% waveforms,
// model load/unload residency spans, and clickable prompt/exchange markers.
class TimelineCanvas : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QVariantMap timelineData READ timelineData WRITE setTimelineData NOTIFY timelineDataChanged)
    Q_PROPERTY(int viewMode READ viewMode WRITE setViewMode NOTIFY viewModeChanged)
    Q_PROPERTY(QString selectedExchangeId READ selectedExchangeId WRITE setSelectedExchangeId NOTIFY selectionChanged)
    Q_PROPERTY(QString selectedNodeId READ selectedNodeId WRITE setSelectedNodeId NOTIFY selectionChanged)
    Q_PROPERTY(QColor accentColor READ accentColor WRITE setAccentColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor cyanColor READ cyanColor WRITE setCyanColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor greenColor READ greenColor WRITE setGreenColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor yellowColor READ yellowColor WRITE setYellowColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor redColor READ redColor WRITE setRedColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor mutedColor READ mutedColor WRITE setMutedColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor surfaceColor READ surfaceColor WRITE setSurfaceColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor borderColor READ borderColor WRITE setBorderColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor foregroundColor READ foregroundColor WRITE setForegroundColor NOTIFY colorsChanged)
    Q_PROPERTY(qreal hoverX READ hoverX WRITE setHoverX NOTIFY hoverChanged)

public:
    explicit TimelineCanvas(QQuickItem *parent = nullptr);

    QVariantMap timelineData() const { return m_data; }
    void setTimelineData(const QVariantMap &data);

    int viewMode() const { return m_viewMode; }
    void setViewMode(int mode) { if (m_viewMode == mode) return; m_viewMode = mode; emit viewModeChanged(); update(); }

    QString selectedExchangeId() const { return m_selectedExchangeId; }
    void setSelectedExchangeId(const QString &id) { m_selectedExchangeId = id; emit selectionChanged(); update(); }

    QString selectedNodeId() const { return m_selectedNodeId; }
    void setSelectedNodeId(const QString &id) { m_selectedNodeId = id; emit selectionChanged(); update(); }

    qreal hoverX() const { return m_hoverX; }
    void setHoverX(qreal x) { m_hoverX = x; emit hoverChanged(); update(); }

    QColor accentColor() const { return m_accent; }
    void setAccentColor(const QColor &c) { m_accent = c; emit colorsChanged(); update(); }
    QColor cyanColor() const { return m_cyan; }
    void setCyanColor(const QColor &c) { m_cyan = c; emit colorsChanged(); update(); }
    QColor greenColor() const { return m_green; }
    void setGreenColor(const QColor &c) { m_green = c; emit colorsChanged(); update(); }
    QColor yellowColor() const { return m_yellow; }
    void setYellowColor(const QColor &c) { m_yellow = c; emit colorsChanged(); update(); }
    QColor redColor() const { return m_red; }
    void setRedColor(const QColor &c) { m_red = c; emit colorsChanged(); update(); }
    QColor mutedColor() const { return m_muted; }
    void setMutedColor(const QColor &c) { m_muted = c; emit colorsChanged(); update(); }
    QColor surfaceColor() const { return m_surface; }
    void setSurfaceColor(const QColor &c) { m_surface = c; emit colorsChanged(); update(); }
    QColor borderColor() const { return m_border; }
    void setBorderColor(const QColor &c) { m_border = c; emit colorsChanged(); update(); }
    QColor foregroundColor() const { return m_foreground; }
    void setForegroundColor(const QColor &c) { m_foreground = c; emit colorsChanged(); update(); }

    Q_INVOKABLE QVariantMap hitTest(qreal x, qreal y) const;

    void paint(QPainter *painter) override;

signals:
    void timelineDataChanged();
    void viewModeChanged();
    void selectionChanged();
    void colorsChanged();
    void hoverChanged();

private:
    struct HitBox {
        QRectF rect;
        QString kind;
        QString nodeId;
        QString exchangeId;
        QString label;
    };

    QVariantMap m_data;
    int m_viewMode = 0; // 0=GPU, 1=Storage, 2=RAM, 3=All
    QVector<HitBox> m_hitBoxes;
    QString m_selectedExchangeId;
    QString m_selectedNodeId;
    qreal m_hoverX = -1.0;

    QColor m_accent = QColor("#FFD60A");
    QColor m_cyan = QColor("#5cc8e6");
    QColor m_green = QColor("#63d48c");
    QColor m_yellow = QColor("#e5b85b");
    QColor m_red = QColor("#e06c75");
    QColor m_muted = QColor("#8b93a0");
    QColor m_surface = QColor("#16161a");
    QColor m_border = QColor("#2c2c34");
    QColor m_foreground = QColor("#edf2f7");
};
