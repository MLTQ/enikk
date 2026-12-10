#pragma once

#include <QColor>
#include <QPainterPath>
#include <QQuickPaintedItem>
#include <QVariantList>
#include <QVector>

// Renders smooth cubic Bezier topology edges with arrowheads, animated active
// traffic pulses, decay trails, dashed spawn relationships, and hit-testing.
class EdgeCanvas : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QVariantList edges READ edges WRITE setEdges NOTIFY edgesChanged)
    Q_PROPERTY(QString selectedEdgeId READ selectedEdgeId WRITE setSelectedEdgeId NOTIFY selectedEdgeIdChanged)
    Q_PROPERTY(QString hoveredEdgeId READ hoveredEdgeId WRITE setHoveredEdgeId NOTIFY hoveredEdgeIdChanged)
    Q_PROPERTY(qreal pulsePhase READ pulsePhase WRITE setPulsePhase NOTIFY pulsePhaseChanged)
    Q_PROPERTY(QColor accentColor READ accentColor WRITE setAccentColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor cyanColor READ cyanColor WRITE setCyanColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor greenColor READ greenColor WRITE setGreenColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor mutedColor READ mutedColor WRITE setMutedColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor surfaceColor READ surfaceColor WRITE setSurfaceColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor foregroundColor READ foregroundColor WRITE setForegroundColor NOTIFY colorsChanged)

public:
    explicit EdgeCanvas(QQuickItem *parent = nullptr);

    QVariantList edges() const { return m_edges; }
    void setEdges(const QVariantList &edges);

    QString selectedEdgeId() const { return m_selectedEdgeId; }
    void setSelectedEdgeId(const QString &id);

    QString hoveredEdgeId() const { return m_hoveredEdgeId; }
    void setHoveredEdgeId(const QString &id);

    qreal pulsePhase() const { return m_pulsePhase; }
    void setPulsePhase(qreal phase);

    QColor accentColor() const { return m_accent; }
    void setAccentColor(const QColor &c) { m_accent = c; emit colorsChanged(); update(); }
    QColor cyanColor() const { return m_cyan; }
    void setCyanColor(const QColor &c) { m_cyan = c; emit colorsChanged(); update(); }
    QColor greenColor() const { return m_green; }
    void setGreenColor(const QColor &c) { m_green = c; emit colorsChanged(); update(); }
    QColor mutedColor() const { return m_muted; }
    void setMutedColor(const QColor &c) { m_muted = c; emit colorsChanged(); update(); }
    QColor surfaceColor() const { return m_surface; }
    void setSurfaceColor(const QColor &c) { m_surface = c; emit colorsChanged(); update(); }
    QColor foregroundColor() const { return m_foreground; }
    void setForegroundColor(const QColor &c) { m_foreground = c; emit colorsChanged(); update(); }

    Q_INVOKABLE QString hitTest(qreal x, qreal y) const;

    void paint(QPainter *painter) override;

signals:
    void edgesChanged();
    void selectedEdgeIdChanged();
    void hoveredEdgeIdChanged();
    void pulsePhaseChanged();
    void colorsChanged();

private:
    struct ComputedEdge {
        QString id;
        QPainterPath path;
        QPointF midPoint;
        QPointF endPoint;
        QPointF endTangent;
        QString kind;
        QString label;
        bool activeNow = false;
        qreal intensity = 0.0;
    };

    void rebuildGeometry();

    QVariantList m_edges;
    QVector<ComputedEdge> m_computed;
    QString m_selectedEdgeId;
    QString m_hoveredEdgeId;
    qreal m_pulsePhase = 0.0;
    QColor m_accent = QColor("#FFD60A");
    QColor m_cyan = QColor("#5cc8e6");
    QColor m_green = QColor("#63d48c");
    QColor m_muted = QColor("#8b93a0");
    QColor m_surface = QColor("#16161a");
    QColor m_foreground = QColor("#edf2f7");
};
