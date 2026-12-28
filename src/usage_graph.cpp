#include "usage_graph.h"

#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPen>

namespace {

constexpr int kMinPlotSamples = 2;

void buildCurve(const QVariantList &series, const QRectF &plot, QPainterPath &linePath,
                QPainterPath &areaPath, QPointF &lastPt, int &peakOut) {
    peakOut = 0;
    const int n = series.size();
    if (n == 0)
        return;

    const qreal denom = static_cast<qreal>(qMax(1, n - 1));
    QPointF prev;
    for (int i = 0; i < n; ++i) {
        const int v = qBound(0, series[i].toInt(), 100);
        if (v > peakOut)
            peakOut = v;
        const qreal x = (n == 1) ? plot.right() : (plot.left() + (static_cast<qreal>(i) / denom) * plot.width());
        const qreal y = plot.bottom() - (static_cast<qreal>(v) / 100.0) * plot.height();
        const QPointF pt(x, y);
        if (i == 0) {
            linePath.moveTo(pt);
            areaPath.moveTo(x, plot.bottom());
            areaPath.lineTo(pt);
        } else {
            const qreal midX = (prev.x() + pt.x()) * 0.5;
            linePath.cubicTo(QPointF(midX, prev.y()), QPointF(midX, pt.y()), pt);
            areaPath.cubicTo(QPointF(midX, prev.y()), QPointF(midX, pt.y()), pt);
        }
        prev = pt;
        lastPt = pt;
    }
    if (n == 1) {
        // Single sample: render a flat baseline across the plot width.
        linePath = QPainterPath();
        linePath.moveTo(plot.left(), lastPt.y());
        linePath.lineTo(plot.right(), lastPt.y());
        areaPath = QPainterPath();
        areaPath.moveTo(plot.left(), plot.bottom());
        areaPath.lineTo(plot.left(), lastPt.y());
        areaPath.lineTo(plot.right(), lastPt.y());
        areaPath.lineTo(plot.right(), plot.bottom());
        areaPath.closeSubpath();
    } else {
        areaPath.lineTo(lastPt.x(), plot.bottom());
        areaPath.closeSubpath();
    }
}

} // namespace

UsageGraph::UsageGraph(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
    setRenderTarget(QQuickPaintedItem::FramebufferObject);
}

void UsageGraph::setPrimarySeries(const QVariantList &s) {
    m_primary = s;
    emit dataChanged();
    update();
}

void UsageGraph::setSecondarySeries(const QVariantList &s) {
    m_secondary = s;
    emit dataChanged();
    update();
}

void UsageGraph::setPrimaryLabel(const QString &l) {
    if (m_primaryLabel == l)
        return;
    m_primaryLabel = l;
    emit dataChanged();
    update();
}

void UsageGraph::setSecondaryLabel(const QString &l) {
    if (m_secondaryLabel == l)
        return;
    m_secondaryLabel = l;
    emit dataChanged();
    update();
}

void UsageGraph::setPeakLabel(const QString &l) {
    if (m_peakLabel == l)
        return;
    m_peakLabel = l;
    emit dataChanged();
    update();
}

void UsageGraph::setDualAxis(bool d) {
    if (m_dualAxis == d)
        return;
    m_dualAxis = d;
    emit dataChanged();
    update();
}

void UsageGraph::setLeftTopTickLabel(const QString &l) {
    if (m_leftTopTickLabel == l)
        return;
    m_leftTopTickLabel = l;
    emit dataChanged();
    update();
}

void UsageGraph::setLeftMidTickLabel(const QString &l) {
    if (m_leftMidTickLabel == l)
        return;
    m_leftMidTickLabel = l;
    emit dataChanged();
    update();
}

void UsageGraph::setTopTickLabel(const QString &l) {
    if (m_topTickLabel == l)
        return;
    m_topTickLabel = l;
    emit dataChanged();
    update();
}

void UsageGraph::setMidTickLabel(const QString &l) {
    if (m_midTickLabel == l)
        return;
    m_midTickLabel = l;
    emit dataChanged();
    update();
}

void UsageGraph::setDetailed(bool d) {
    if (m_detailed == d)
        return;
    m_detailed = d;
    emit dataChanged();
    update();
}

void UsageGraph::paint(QPainter *painter) {
    const qreal w = width();
    const qreal h = height();
    if (w < 16.0 || h < 10.0)
        return;

    painter->setRenderHint(QPainter::Antialiasing, true);

    const bool showDetails = m_detailed && h >= 52.0 && w >= 120.0;
    const bool showDualAxis = showDetails && m_dualAxis && w >= 176.0;
    const qreal topPad = showDualAxis ? 21.0 : (showDetails ? 18.0 : 2.0);
    const qreal bottomPad = showDetails ? 4.0 : 2.0;
    const qreal leftPad = showDualAxis ? 42.0 : (showDetails ? 6.0 : 1.0);
    const qreal rightPad = showDetails
        ? (showDualAxis ? 42.0 : ((m_topTickLabel.isEmpty() && m_midTickLabel.isEmpty()) ? 30.0 : 38.0))
        : 3.0;
    const QRectF plot(leftPad, topPad, qMax<qreal>(8.0, w - leftPad - rightPad),
                      qMax<qreal>(6.0, h - topPad - bottomPad));

    // Subtle inset chart frame on detailed cards.
    if (showDetails) {
        QColor bg = m_backgroundColor;
        bg.setAlphaF(0.68);
        QColor border = m_gridColor;
        border.setAlphaF(0.55);
        painter->setPen(QPen(border, 1.0));
        painter->setBrush(bg);
        painter->drawRoundedRect(QRectF(0.5, 0.5, w - 1.0, h - 1.0), 4.0, 4.0);

        // Color-coded vertical Y-axis spines in dual-axis mode (Left = primary, Right = secondary).
        if (showDualAxis) {
            QColor lAxis = m_primaryColor;
            lAxis.setAlphaF(0.45);
            painter->setPen(QPen(lAxis, 1.0));
            painter->drawLine(QPointF(plot.left(), plot.top()), QPointF(plot.left(), plot.bottom()));

            QColor rAxis = m_secondaryColor;
            rAxis.setAlphaF(0.45);
            painter->setPen(QPen(rAxis, 1.0));
            painter->drawLine(QPointF(plot.right(), plot.top()), QPointF(plot.right(), plot.bottom()));
        }

        // Horizontal guide lines at 25%, 50%, 75%, 100%.
        QFont gf = painter->font();
        gf.setPixelSize(9);
        gf.setFamily(QStringLiteral("monospace"));
        painter->setFont(gf);

        const int levels[] = {25, 50, 75, 100};
        const bool showMidTick = plot.height() >= 38.0;
        for (int lvl : levels) {
            const qreal y = plot.bottom() - (static_cast<qreal>(lvl) / 100.0) * plot.height();
            QColor gl = m_gridColor;
            gl.setAlphaF(lvl == 50 ? 0.45 : 0.24);
            painter->setPen(QPen(gl, 1.0, lvl == 50 ? Qt::DashLine : Qt::SolidLine));
            painter->drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));

            if (lvl == 100 || (lvl == 50 && showMidTick)) {
                const qreal tickTopY = (lvl == 100) ? (y - 3.0) : (y - 6.0);
                if (showDualAxis) {
                    // Left Y-axis tick (Primary series, e.g. Reads) in primaryColor.
                    QColor lCol = m_primaryColor;
                    lCol.setAlphaF(0.85);
                    painter->setPen(lCol);
                    const QString lTxt = (lvl == 100)
                        ? (m_leftTopTickLabel.isEmpty() ? QStringLiteral("100%") : m_leftTopTickLabel)
                        : (m_leftMidTickLabel.isEmpty() ? QStringLiteral("50%") : m_leftMidTickLabel);
                    painter->drawText(QRectF(2.0, tickTopY, leftPad - 6.0, 12.0),
                                      Qt::AlignRight | Qt::AlignVCenter, lTxt);

                    // Right Y-axis tick (Secondary series, e.g. Writes) in secondaryColor.
                    QColor rCol = m_secondaryColor;
                    rCol.setAlphaF(0.85);
                    painter->setPen(rCol);
                    const QString rTxt = (lvl == 100)
                        ? (m_topTickLabel.isEmpty() ? QStringLiteral("100%") : m_topTickLabel)
                        : (m_midTickLabel.isEmpty() ? QStringLiteral("50%") : m_midTickLabel);
                    painter->drawText(QRectF(plot.right() + 4.0, tickTopY, rightPad - 6.0, 12.0),
                                      Qt::AlignLeft | Qt::AlignVCenter, rTxt);
                } else {
                    QColor lblCol = m_mutedColor;
                    lblCol.setAlphaF(0.65);
                    painter->setPen(lblCol);
                    const QString tickTxt = (lvl == 100)
                        ? (m_topTickLabel.isEmpty() ? QStringLiteral("100%") : m_topTickLabel)
                        : (m_midTickLabel.isEmpty() ? QStringLiteral("50%") : m_midTickLabel);
                    painter->drawText(QRectF(plot.right() + 2.0, tickTopY, rightPad - 4.0, 12.0),
                                      Qt::AlignRight | Qt::AlignVCenter,
                                      tickTxt);
                }
            }
        }
    } else {
        // Sleek flat baseline for compact/inline sparklines.
        QColor base = m_gridColor;
        base.setAlphaF(0.45);
        painter->setPen(QPen(base, 1.0));
        painter->drawLine(QPointF(plot.left(), plot.bottom()), QPointF(plot.right(), plot.bottom()));
    }

    // Secondary series (GPU Mem BW%, Disk Writes, or Swap%) rendered underneath primary curve.
    if (m_secondary.size() >= kMinPlotSamples) {
        QPainterPath secLine, secArea;
        QPointF secLast;
        int secPeak = 0;
        buildCurve(m_secondary, plot, secLine, secArea, secLast, secPeak);

        QColor secFill = m_secondaryColor;
        secFill.setAlphaF(showDualAxis ? 0.13 : (showDetails ? 0.10 : 0.06));
        painter->setPen(Qt::NoPen);
        painter->setBrush(secFill);
        painter->drawPath(secArea);

        QColor secStroke = m_secondaryColor;
        secStroke.setAlphaF(showDualAxis ? 0.90 : (showDetails ? 0.72 : 0.55));
        QPen secPen(secStroke, showDualAxis ? 1.5 : (showDetails ? 1.2 : 1.0), Qt::DashLine, Qt::RoundCap);
        if (showDualAxis)
            secPen.setDashPattern({5.0, 3.0});
        painter->setPen(secPen);
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(secLine);

        // Live endpoint dot on secondary series in dual-axis mode when active.
        if (showDualAxis && m_secondary.last().toInt() > 0) {
            QColor sHalo = m_secondaryColor;
            sHalo.setAlphaF(0.30);
            painter->setPen(Qt::NoPen);
            painter->setBrush(sHalo);
            painter->drawEllipse(secLast, 3.6, 3.6);
            painter->setBrush(m_secondaryColor);
            painter->drawEllipse(secLast, 1.8, 1.8);
        }
    }

    // Primary series (SM% compute or Host CPU%).
    int peak = 0;
    if (!m_primary.isEmpty()) {
        QPainterPath priLine, priArea;
        QPointF priLast;
        buildCurve(m_primary, plot, priLine, priArea, priLast, peak);

        QLinearGradient grad(plot.left(), plot.top(), plot.left(), plot.bottom());
        QColor topCol = m_primaryColor;
        topCol.setAlphaF(showDetails ? 0.34 : 0.28);
        QColor botCol = m_primaryColor;
        botCol.setAlphaF(0.02);
        grad.setColorAt(0.0, topCol);
        grad.setColorAt(1.0, botCol);

        painter->setPen(Qt::NoPen);
        painter->setBrush(grad);
        painter->drawPath(priArea);

        QColor stroke = m_primaryColor;
        stroke.setAlphaF(0.95);
        painter->setPen(QPen(stroke, showDetails ? 1.8 : 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(priLine);

        // Live indicator dot on the latest value.
        if (m_primary.last().toInt() > 0 || showDetails) {
            QColor halo = m_primaryColor;
            halo.setAlphaF(0.32);
            painter->setPen(Qt::NoPen);
            painter->setBrush(halo);
            painter->drawEllipse(priLast, showDetails ? 4.5 : 3.2, showDetails ? 4.5 : 3.2);
            painter->setBrush(m_foregroundColor);
            painter->drawEllipse(priLast, showDetails ? 2.1 : 1.5, showDetails ? 2.1 : 1.5);
        }
    }

    // Top overlay legend inside detailed card chart.
    if (showDetails) {
        QFont lf = painter->font();
        lf.setPixelSize(10);
        lf.setFamily(QStringLiteral("monospace"));
        lf.setWeight(QFont::DemiBold);
        painter->setFont(lf);

        const qreal legendLeft = showDualAxis ? 6.0 : plot.left();
        const qreal legendRight = showDualAxis ? (w - 6.0) : plot.right();
        qreal xCursor = legendLeft;
        if (!m_primaryLabel.isEmpty()) {
            painter->setPen(m_primaryColor);
            const qreal pw = painter->fontMetrics().horizontalAdvance(m_primaryLabel) + 4.0;
            painter->drawText(QRectF(xCursor, 2.0, pw, 14.0), Qt::AlignLeft | Qt::AlignVCenter, m_primaryLabel);
            xCursor += pw + 10.0;
        }
        if (!m_secondaryLabel.isEmpty() && xCursor + 54.0 < legendRight) {
            painter->setPen(m_secondaryColor);
            const qreal sw = painter->fontMetrics().horizontalAdvance(m_secondaryLabel) + 4.0;
            painter->drawText(QRectF(xCursor, 2.0, qMin(sw, legendRight - xCursor), 14.0), Qt::AlignLeft | Qt::AlignVCenter, m_secondaryLabel);
            xCursor += sw + 8.0;
        }
        const QString peakStr = m_peakLabel.isEmpty() ? QStringLiteral("PEAK %1%").arg(peak) : m_peakLabel;
        const qreal peakW = painter->fontMetrics().horizontalAdvance(peakStr) + 6.0;
        if (w >= 210.0 && xCursor + peakW < legendRight) {
            painter->setPen(m_mutedColor);
            painter->drawText(QRectF(legendLeft, 2.0, legendRight - legendLeft, 14.0),
                              Qt::AlignRight | Qt::AlignVCenter,
                              peakStr);
        }
    }
}
