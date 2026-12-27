#include "edge_canvas.h"

#include <QFontMetricsF>
#include <QPainter>
#include <QPen>
#include <QVariantMap>
#include <cmath>

EdgeCanvas::EdgeCanvas(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
    setRenderTarget(QQuickPaintedItem::FramebufferObject);
}

void EdgeCanvas::setEdges(const QVariantList &edges) {
    m_edges = edges;
    rebuildGeometry();
    emit edgesChanged();
    update();
}

void EdgeCanvas::setSelectedEdgeId(const QString &id) {
    if (m_selectedEdgeId == id)
        return;
    m_selectedEdgeId = id;
    emit selectedEdgeIdChanged();
    update();
}

void EdgeCanvas::setHoveredEdgeId(const QString &id) {
    if (m_hoveredEdgeId == id)
        return;
    m_hoveredEdgeId = id;
    emit hoveredEdgeIdChanged();
    update();
}

void EdgeCanvas::setPulsePhase(qreal phase) {
    m_pulsePhase = phase;
    emit pulsePhaseChanged();
    update();
}

void EdgeCanvas::rebuildGeometry() {
    m_computed.clear();
    m_computed.reserve(m_edges.size());

    // Offset parallel edges sharing the same endpoints slightly so they stay distinct.
    QHash<QString, int> pairIndex;

    for (const QVariant &v : m_edges) {
        const QVariantMap m = v.toMap();
        const QRectF src(m.value(QStringLiteral("srcX")).toDouble(),
                         m.value(QStringLiteral("srcY")).toDouble(),
                         m.value(QStringLiteral("srcW")).toDouble(),
                         m.value(QStringLiteral("srcH")).toDouble());
        const QRectF dst(m.value(QStringLiteral("dstX")).toDouble(),
                         m.value(QStringLiteral("dstY")).toDouble(),
                         m.value(QStringLiteral("dstW")).toDouble(),
                         m.value(QStringLiteral("dstH")).toDouble());
        if (src.width() <= 0 || dst.width() <= 0)
            continue;

        const QString pairKey = m.value(QStringLiteral("srcNodeId")).toString()
            + QLatin1Char('|') + m.value(QStringLiteral("dstNodeId")).toString();
        const int idx = pairIndex[pairKey]++;
        const qreal offset = (idx == 0) ? 0.0 : ((idx % 2 == 1 ? 1.0 : -1.0) * 18.0 * ((idx + 1) / 2));

        const QPointF sc = src.center();
        const QPointF dc = dst.center();
        const qreal dx = dc.x() - sc.x();
        const qreal dy = dc.y() - sc.y();
        const int srcCol = m.value(QStringLiteral("srcCol"), 0).toInt();
        const int dstCol = m.value(QStringLiteral("dstCol"), 0).toInt();
        const QString srcZone = m.value(QStringLiteral("srcZone")).toString();
        const QString dstZone = m.value(QStringLiteral("dstZone")).toString();
        const bool agentsAtBottom = m.value(QStringLiteral("agentsAtBottom"), false).toBool();
        const int colDelta = std::abs(dstCol - srcCol);

        QPointF p0, p3, c1, c2;
        qreal labelPercent = 0.5;
        if (agentsAtBottom && srcZone != dstZone) {
            // Vertical flow between bottom Agents dock and top GPU bays.
            const bool bottomToTop = dy < 0;
            p0 = QPointF(sc.x() + offset * 0.45, bottomToTop ? src.top() : src.bottom());
            p3 = QPointF(dc.x() + offset * 0.45, bottomToTop ? dst.bottom() : dst.top());
            const qreal bend = qBound(42.0, std::abs(p3.y() - p0.y()) * 0.48, 170.0);
            c1 = QPointF(p0.x() + offset * 0.6, p0.y() + (bottomToTop ? -bend : bend));
            c2 = QPointF(p3.x() + offset * 0.6, p3.y() + (bottomToTop ? bend : -bend));
            labelPercent = 0.42;
        } else if (agentsAtBottom && srcZone == QLatin1String("agents") && dstZone == QLatin1String("agents")) {
            // Agent <-> Agent inside the horizontal bottom grid.
            if (std::abs(dy) < 24.0) {
                const bool leftToRight = dx >= 0;
                if (colDelta <= 1) {
                    p0 = QPointF(leftToRight ? src.right() : src.left(), sc.y() + offset * 0.3);
                    p3 = QPointF(leftToRight ? dst.left() : dst.right(), dc.y() + offset * 0.3);
                    const qreal bend = qBound(14.0, std::abs(p3.x() - p0.x()) * 0.45, 48.0);
                    c1 = QPointF(p0.x() + (leftToRight ? bend : -bend), p0.y() - 12.0 + offset * 0.4);
                    c2 = QPointF(p3.x() + (leftToRight ? -bend : bend), p3.y() - 12.0 + offset * 0.4);
                } else {
                    p0 = QPointF(sc.x(), src.top());
                    p3 = QPointF(dc.x(), dst.top());
                    const qreal arch = 24.0 + std::abs(offset) * 0.6;
                    c1 = QPointF(sc.x(), src.top() - arch);
                    c2 = QPointF(dc.x(), dst.top() - arch);
                }
            } else {
                const bool topToBottom = dy >= 0;
                p0 = QPointF(sc.x() + offset * 0.4, topToBottom ? src.bottom() : src.top());
                p3 = QPointF(dc.x() + offset * 0.4, topToBottom ? dst.top() : dst.bottom());
                const qreal bend = qBound(22.0, std::abs(p3.y() - p0.y()) * 0.45, 72.0);
                c1 = QPointF(p0.x() + offset * 0.5, p0.y() + (topToBottom ? bend : -bend));
                c2 = QPointF(p3.x() + offset * 0.5, p3.y() + (topToBottom ? -bend : bend));
            }
        } else if (srcZone == QLatin1String("agents") && dstZone == QLatin1String("agents") && colDelta >= 1) {
            // Multi-column Left-mode Agents bay: gentle tight curve across the narrow sub-column gap.
            const bool leftToRight = dx >= 0;
            p0 = QPointF(leftToRight ? src.right() : src.left(), sc.y() + offset * 0.25);
            p3 = QPointF(leftToRight ? dst.left() : dst.right(), dc.y() + offset * 0.25);
            const qreal horizGap = std::abs(p3.x() - p0.x());
            const qreal bend = qBound(10.0, horizGap * 0.45 + 6.0, 42.0);
            c1 = QPointF(p0.x() + (leftToRight ? bend : -bend), p0.y() + offset * 0.4);
            c2 = QPointF(p3.x() + (leftToRight ? -bend : bend), p3.y() + offset * 0.4);
            labelPercent = 0.5;
        } else if (colDelta == 0) {
            // Same column: route cleanly along the right gutter so curves never slice across cards.
            const qreal bow = 22.0 + std::abs(offset) + qMin(18.0, std::abs(dy) * 0.05);
            p0 = QPointF(src.right(), sc.y());
            p3 = QPointF(dst.right(), dc.y());
            c1 = QPointF(src.right() + bow, sc.y());
            c2 = QPointF(dst.right() + bow, dc.y());
            labelPercent = 0.5;
        } else {
            // Cross-column horizontal flow (Agents -> GPU bays, GPU 0 <-> GPU 1).
            const bool leftToRight = dx >= 0;
            p0 = QPointF(leftToRight ? src.right() : src.left(), sc.y() + offset * 0.35);
            p3 = QPointF(leftToRight ? dst.left() : dst.right(), dc.y() + offset * 0.35);
            const bool skipColumn = colDelta > 1;
            const qreal bend = skipColumn
                ? qBound(80.0, std::abs(p3.x() - p0.x()) * 0.34, 260.0)
                : qBound(24.0, std::abs(p3.x() - p0.x()) * 0.48, 90.0);
            const qreal arcY = skipColumn ? -36.0 : 0.0;
            c1 = QPointF(p0.x() + (leftToRight ? bend : -bend), p0.y() + offset + arcY);
            c2 = QPointF(p3.x() + (leftToRight ? -bend : bend), p3.y() + offset + arcY);
            // Place pills cleanly in the open gutter beside the destination bay for skip edges.
            labelPercent = skipColumn ? 0.86 : 0.5;
        }

        QPainterPath path;
        path.moveTo(p0);
        path.cubicTo(c1, c2, p3);

        ComputedEdge ce;
        ce.id = m.value(QStringLiteral("id")).toString();
        ce.path = path;
        ce.midPoint = path.pointAtPercent(labelPercent);
        ce.endPoint = p3;
        const QPointF beforeEnd = path.pointAtPercent(0.95);
        ce.endTangent = p3 - beforeEnd;
        ce.kind = m.value(QStringLiteral("kind")).toString();
        ce.label = m.value(QStringLiteral("label")).toString();
        ce.activeNow = m.value(QStringLiteral("activeNow")).toBool();
        ce.intensity = qBound(0.0, m.value(QStringLiteral("intensity")).toDouble(), 1.0);
        m_computed.append(ce);
    }
}

QString EdgeCanvas::hitTest(qreal x, qreal y) const {
    const QPointF pt(x, y);
    qreal bestDist = 14.0;
    QString bestId;

    for (const auto &ce : m_computed) {
        // Sample along the curve for fast, accurate hit testing.
        for (int i = 0; i <= 24; ++i) {
            const QPointF p = ce.path.pointAtPercent(static_cast<qreal>(i) / 24.0);
            const qreal d = std::hypot(p.x() - pt.x(), p.y() - pt.y());
            if (d < bestDist) {
                bestDist = d;
                bestId = ce.id;
            }
        }
    }
    return bestId;
}

void EdgeCanvas::paint(QPainter *painter) {
    painter->setRenderHint(QPainter::Antialiasing, true);

    QFont labelFont = painter->font();
    labelFont.setPixelSize(11);
    labelFont.setWeight(QFont::Medium);
    painter->setFont(labelFont);
    const QFontMetricsF fm(labelFont);

    for (const auto &ce : m_computed) {
        const bool isSpawn = (ce.kind == QLatin1String("spawn"));
        const bool isSplit = (ce.kind == QLatin1String("split"));
        const bool isSelected = (ce.id == m_selectedEdgeId);
        const bool isHovered = (ce.id == m_hoveredEdgeId);

        QColor base = m_cyan;
        if (isSpawn)
            base = m_muted;
        else if (isSplit)
            base = m_cyan;
        else if (ce.kind == QLatin1String("http"))
            base = m_accent;
        else if (ce.kind == QLatin1String("unix"))
            base = m_green;

        const qreal alpha = isSelected || isHovered
            ? 0.98
            : (isSpawn ? 0.38 : (isSplit ? 0.68 : qBound(0.22, 0.25 + ce.intensity * 0.72, 0.96)));

        // Soft outer glow for active or selected edges.
        if (ce.activeNow || isSelected || isHovered) {
            QColor glow = base;
            glow.setAlphaF(isSelected ? 0.32 : (isSplit ? 0.16 : 0.22));
            QPen glowPen(glow, isSelected ? 7.5 : (isSplit ? 4.5 : 5.5), Qt::SolidLine, Qt::RoundCap);
            painter->setPen(glowPen);
            painter->setBrush(Qt::NoBrush);
            painter->drawPath(ce.path);
        }

        // Main stroke.
        QColor stroke = base;
        stroke.setAlphaF(alpha);
        QPen pen(stroke, isSelected ? 2.6 : (isSplit ? 1.8 : (ce.activeNow ? 2.2 : (isSpawn ? 1.2 : 1.5))),
                 (isSpawn || isSplit) ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap);
        if (isSpawn)
            pen.setDashPattern({4.0, 5.0});
        else if (isSplit)
            pen.setDashPattern({6.0, 4.0});
        painter->setPen(pen);
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(ce.path);

        // Directional arrowhead (or twin anchor dots for bidirectional multi-GPU split bridges).
        if (isSplit) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(stroke);
            painter->drawEllipse(ce.path.pointAtPercent(0.0), 3.4, 3.4);
            painter->drawEllipse(ce.endPoint, 3.4, 3.4);
        } else {
            const qreal tLen = std::hypot(ce.endTangent.x(), ce.endTangent.y());
            if (tLen > 0.001) {
                const QPointF dir(ce.endTangent.x() / tLen, ce.endTangent.y() / tLen);
                const QPointF norm(-dir.y(), dir.x());
                const qreal headLen = isSpawn ? 6.5 : 8.5;
                const qreal headHalfW = isSpawn ? 3.5 : 4.5;
                QPolygonF arrow;
                arrow << ce.endPoint
                      << (ce.endPoint - dir * headLen + norm * headHalfW)
                      << (ce.endPoint - dir * headLen - norm * headHalfW);
                painter->setPen(Qt::NoPen);
                painter->setBrush(stroke);
                painter->drawPolygon(arrow);
            }
        }

        // Animated traffic pulses moving caller -> callee on active edges.
        if (ce.activeNow && !isSpawn && !isSplit) {
            for (int k = 0; k < 2; ++k) {
                const qreal t = std::fmod(m_pulsePhase + k * 0.5, 1.0);
                const QPointF p = ce.path.pointAtPercent(t);
                QColor halo = base;
                halo.setAlphaF(0.35);
                painter->setPen(Qt::NoPen);
                painter->setBrush(halo);
                painter->drawEllipse(p, 6.5, 6.5);
                painter->setBrush(m_foreground);
                painter->drawEllipse(p, 2.8, 2.8);
            }
        }

        // Compact pill label on hovered/selected edges, or short endpoint badge on active network edges
        // (storage "io" links keep their rate on the drive card and reveal details on hover/select).
        const bool isIo = (ce.kind == QLatin1String("io"));
        if (!ce.label.isEmpty() && (isHovered || isSelected || (ce.activeNow && !isSpawn && !isSplit && !isIo))) {
            QString text = ce.label;
            if (!isHovered && !isSelected) {
                text.replace(QStringLiteral("POST /v1/chat/completions"), QStringLiteral("/chat"));
                text.replace(QStringLiteral("POST /v1/completions"), QStringLiteral("/completions"));
                text.replace(QStringLiteral("POST /v1/audio/speech"), QStringLiteral("/speech"));
                text.replace(QStringLiteral("POST /v1/messages"), QStringLiteral("/messages"));
                text.replace(QStringLiteral("POST /prompt"), QStringLiteral("/prompt"));
                if (text.size() > 18)
                    text = text.left(17) + QStringLiteral("…");
            } else if (text.size() > 34) {
                text = text.left(33) + QStringLiteral("…");
            }
            const QRectF tr = fm.boundingRect(text);
            const QRectF pill(ce.midPoint.x() - tr.width() * 0.5 - 7.0,
                              ce.midPoint.y() - tr.height() * 0.5 - 3.0,
                              tr.width() + 14.0,
                              tr.height() + 6.0);
            QColor bg = m_surface;
            bg.setAlphaF(0.92);
            QColor border = base;
            border.setAlphaF(isSelected || isHovered ? 0.9 : 0.45);
            painter->setPen(QPen(border, 1.0));
            painter->setBrush(bg);
            painter->drawRoundedRect(pill, 4.0, 4.0);

            QColor txt = m_foreground;
            txt.setAlphaF(isSelected || isHovered || ce.activeNow ? 0.96 : 0.78);
            painter->setPen(txt);
            painter->drawText(pill, Qt::AlignCenter, text);
        }
    }
}
