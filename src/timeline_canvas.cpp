#include "timeline_canvas.h"

#include <QDateTime>
#include <QPainter>
#include <QPainterPath>
#include <QPen>

TimelineCanvas::TimelineCanvas(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
    setRenderTarget(QQuickPaintedItem::FramebufferObject);
}

void TimelineCanvas::setTimelineData(const QVariantMap &data) {
    m_data = data;
    emit timelineDataChanged();
    update();
}

QVariantMap TimelineCanvas::hitTest(qreal x, qreal y) const {
    const QPointF pt(x, y);
    for (int i = m_hitBoxes.size() - 1; i >= 0; --i) {
        if (m_hitBoxes[i].rect.contains(pt)) {
            QVariantMap m;
            m.insert(QStringLiteral("kind"), m_hitBoxes[i].kind);
            m.insert(QStringLiteral("nodeId"), m_hitBoxes[i].nodeId);
            m.insert(QStringLiteral("exchangeId"), m_hitBoxes[i].exchangeId);
            m.insert(QStringLiteral("label"), m_hitBoxes[i].label);
            return m;
        }
    }
    return {};
}

void TimelineCanvas::paint(QPainter *painter) {
    m_hitBoxes.clear();
    const qreal w = width();
    const qreal h = height();
    if (w < 60 || h < 40)
        return;

    painter->setRenderHint(QPainter::Antialiasing, true);

    const qint64 startMs = m_data.value(QStringLiteral("startMs")).toLongLong();
    const qint64 endMs = m_data.value(QStringLiteral("endMs")).toLongLong();
    const qint64 spanMs = qMax<qint64>(1000, endMs - startMs);

    const QVariantList gpus = m_data.value(QStringLiteral("gpus")).toList();
    const QVariantList ticks = m_data.value(QStringLiteral("ticks")).toList();
    const QVariantList spans = m_data.value(QStringLiteral("spans")).toList();

    constexpr qreal labelColW = 144.0;
    constexpr qreal axisH = 20.0;
    constexpr qreal rightPad = 12.0;
    const qreal plotX = labelColW;
    const qreal plotW = qMax<qreal>(40.0, w - labelColW - rightPad);

    auto timeToX = [&](qint64 ts) -> qreal {
        const qreal frac = qBound(0.0, static_cast<qreal>(ts - startMs) / static_cast<qreal>(spanMs), 1.0);
        return plotX + frac * plotW;
    };

    const int gpuLaneCount = (m_viewMode == 0 || m_viewMode == 3) ? qMax(1, gpus.size()) : 0;
    const bool showStorageLane = (m_viewMode == 1 || m_viewMode == 2 || m_viewMode == 3);
    const bool showRamLane = (m_viewMode == 1 || m_viewMode == 2);
    const int topLanes = gpuLaneCount + (showStorageLane ? 1 : 0) + (showRamLane ? 1 : 0);
    const int laneCount = topLanes + 1; // top telemetry lanes + 1 Traffic/Prompts lane
    const qreal bodyH = h - axisH;
    const qreal laneH = bodyH / static_cast<qreal>(laneCount);

    QFont smallFont = painter->font();
    smallFont.setPixelSize(10);
    painter->setFont(smallFont);

    // Draw vertical time grid & top axis ticks.
    constexpr int gridSteps = 5;
    for (int i = 0; i <= gridSteps; ++i) {
        const qreal frac = static_cast<qreal>(i) / static_cast<qreal>(gridSteps);
        const qreal x = plotX + frac * plotW;
        QColor gridCol = m_border;
        gridCol.setAlphaF(0.45);
        painter->setPen(QPen(gridCol, 1.0));
        painter->drawLine(QPointF(x, axisH), QPointF(x, h));

        const qint64 secsAgo = (spanMs / 1000) - static_cast<qint64>(frac * (spanMs / 1000));
        QString label;
        if (i == gridSteps)
            label = QStringLiteral("NOW");
        else if (secsAgo >= 60)
            label = QStringLiteral("-%1m").arg(secsAgo / 60);
        else
            label = QStringLiteral("-%1s").arg(secsAgo);

        painter->setPen(m_muted);
        const QRectF lr(i == gridSteps ? x - 34.0 : x - 20.0, 2.0, 40.0, axisH - 4.0);
        painter->drawText(lr, i == gridSteps ? Qt::AlignRight | Qt::AlignVCenter : Qt::AlignHCenter | Qt::AlignVCenter, label);
    }

    int curLane = 0;

    // Draw GPU swimlanes (GPU & Combined views).
    for (int g = 0; g < gpuLaneCount; ++g) {
        const qreal y0 = axisH + curLane * laneH;
        curLane++;
        const QRectF laneRect(0, y0, w, laneH);
        const QRectF plotRect(plotX, y0 + 2.0, plotW, laneH - 4.0);

        QColor sep = m_border;
        sep.setAlphaF(0.6);
        painter->setPen(QPen(sep, 1.0));
        painter->drawLine(QPointF(0, y0), QPointF(w, y0));

        QString gpuTitle = QStringLiteral("GPU %1").arg(g);
        if (g < gpus.size()) {
            QString name = gpus[g].toMap().value(QStringLiteral("name")).toString();
            name.remove(QStringLiteral("NVIDIA GeForce "));
            name.remove(QStringLiteral("NVIDIA "));
            gpuTitle = QStringLiteral("GPU %1 · %2").arg(g).arg(name);
        }
        const bool showSub = laneH >= 34.0;
        painter->setPen(m_foreground);
        painter->drawText(QRectF(10.0, showSub ? (y0 + 4.0) : y0, labelColW - 16.0, showSub ? 16.0 : laneH),
                          Qt::AlignLeft | Qt::AlignVCenter, gpuTitle);
        if (showSub) {
            painter->setPen(m_muted);
            painter->drawText(QRectF(10.0, y0 + 20.0, labelColW - 16.0, 14.0),
                              Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("VRAM / SM%"));
        }

        // Plot VRAM area + SM% waveform.
        if (ticks.size() >= 2 && g < gpus.size()) {
            QPainterPath vramArea;
            QPainterPath utilLine;
            bool started = false;
            qreal lastX = plotRect.left();

            for (const QVariant &tv : ticks) {
                const QVariantMap tm = tv.toMap();
                const qint64 ts = tm.value(QStringLiteral("t")).toLongLong();
                const QVariantList vr = tm.value(QStringLiteral("vram")).toList();
                const QVariantList ur = tm.value(QStringLiteral("util")).toList();
                if (g >= vr.size() || g >= ur.size())
                    continue;
                const qreal x = timeToX(ts);
                const qreal yVram = plotRect.bottom() - vr[g].toDouble() * (plotRect.height() - 6.0);
                const qreal yUtil = plotRect.bottom() - ur[g].toDouble() * (plotRect.height() - 6.0);
                if (!started) {
                    vramArea.moveTo(x, plotRect.bottom());
                    vramArea.lineTo(x, yVram);
                    utilLine.moveTo(x, yUtil);
                    started = true;
                } else {
                    vramArea.lineTo(x, yVram);
                    utilLine.lineTo(x, yUtil);
                }
                lastX = x;
            }
            if (started) {
                vramArea.lineTo(lastX, plotRect.bottom());
                vramArea.closeSubpath();
                QColor fill = (g % 2 == 0) ? m_cyan : m_accent;
                fill.setAlphaF(0.14);
                painter->setPen(Qt::NoPen);
                painter->setBrush(fill);
                painter->drawPath(vramArea);

                QColor lineCol = (g % 2 == 0) ? m_cyan : m_accent;
                lineCol.setAlphaF(0.85);
                painter->setPen(QPen(lineCol, 1.4));
                painter->setBrush(Qt::NoBrush);
                painter->drawPath(utilLine);
            }
        }

        // Draw model residency bars inside this GPU lane (stacked into up to 2 rows).
        int rowIdx = 0;
        for (const QVariant &sv : spans) {
            const QVariantMap sm = sv.toMap();
            if (sm.value(QStringLiteral("kind")).toString() != QLatin1String("model"))
                continue;
            if (sm.value(QStringLiteral("gpuIndex"), -1).toInt() != g)
                continue;
            const qint64 sMs = sm.value(QStringLiteral("startMs")).toLongLong();
            const qint64 eMs = sm.value(QStringLiteral("endMs")).toLongLong();
            const qreal x1 = timeToX(qMax(startMs, sMs));
            const qreal x2 = qMax(x1 + 6.0, timeToX(eMs));
            const qreal barH = 14.0;
            const qreal barY = plotRect.top() + 3.0 + (rowIdx % 2) * (barH + 3.0);
            rowIdx++;
            if (barY + barH > plotRect.bottom())
                continue;

            const QString nodeId = sm.value(QStringLiteral("nodeId")).toString();
            const bool selected = (!m_selectedNodeId.isEmpty() && nodeId == m_selectedNodeId);
            const bool active = sm.value(QStringLiteral("active")).toBool();

            QColor barCol = (g % 2 == 0) ? m_cyan : m_accent;
            barCol.setAlphaF(selected ? 0.55 : (active ? 0.30 : 0.18));
            QColor edgeCol = (g % 2 == 0) ? m_cyan : m_accent;
            edgeCol.setAlphaF(selected ? 1.0 : 0.65);

            const QRectF barRect(x1, barY, x2 - x1, barH);
            painter->setPen(QPen(edgeCol, selected ? 1.5 : 1.0));
            painter->setBrush(barCol);
            painter->drawRoundedRect(barRect, 3.0, 3.0);

            if (barRect.width() > 36.0) {
                painter->setPen(m_foreground);
                const QString lbl = sm.value(QStringLiteral("label")).toString();
                painter->drawText(barRect.adjusted(4.0, 0.0, -4.0, 0.0), Qt::AlignLeft | Qt::AlignVCenter,
                                  painter->fontMetrics().elidedText(lbl, Qt::ElideRight, static_cast<int>(barRect.width() - 8)));
            }

            m_hitBoxes.append({barRect, QStringLiteral("model"), nodeId, {}, sm.value(QStringLiteral("label")).toString()});
        }
        (void)laneRect;
    }

    // Draw System RAM / Page Cache swimlane (Storage & RAM views).
    if (showRamLane) {
        const qreal y0 = axisH + curLane * laneH;
        curLane++;
        const QRectF plotRect(plotX, y0 + 2.0, plotW, laneH - 4.0);

        QColor sep = m_border;
        sep.setAlphaF(0.6);
        painter->setPen(QPen(sep, 1.0));
        painter->drawLine(QPointF(0, y0), QPointF(w, y0));

        const bool showSub = laneH >= 34.0;
        painter->setPen(m_foreground);
        painter->drawText(QRectF(10.0, showSub ? (y0 + 4.0) : y0, labelColW - 16.0, showSub ? 16.0 : laneH),
                          Qt::AlignLeft | Qt::AlignVCenter, tr("System RAM"));
        if (showSub) {
            painter->setPen(m_muted);
            painter->drawText(QRectF(10.0, y0 + 20.0, labelColW - 16.0, 14.0),
                              Qt::AlignLeft | Qt::AlignVCenter, tr("Used / Page Cache"));
        }

        if (ticks.size() >= 2) {
            QPainterPath usedArea, usedLine, cacheLine;
            bool started = false;
            qreal lastX = plotRect.left();
            for (const QVariant &tv : ticks) {
                const QVariantMap tm = tv.toMap();
                const qint64 ts = tm.value(QStringLiteral("t")).toLongLong();
                const qreal x = timeToX(ts);
                const qreal yUsed = plotRect.bottom() - qBound(0.0, tm.value(QStringLiteral("ramUsed")).toDouble(), 1.0) * (plotRect.height() - 4.0);
                const qreal yCache = plotRect.bottom() - qBound(0.0, tm.value(QStringLiteral("ramCache")).toDouble(), 1.0) * (plotRect.height() - 4.0);
                if (!started) {
                    usedArea.moveTo(x, plotRect.bottom());
                    usedArea.lineTo(x, yUsed);
                    usedLine.moveTo(x, yUsed);
                    cacheLine.moveTo(x, yCache);
                    started = true;
                } else {
                    usedArea.lineTo(x, yUsed);
                    usedLine.lineTo(x, yUsed);
                    cacheLine.lineTo(x, yCache);
                }
                lastX = x;
            }
            if (started) {
                usedArea.lineTo(lastX, plotRect.bottom());
                usedArea.closeSubpath();
                QColor fill = m_accent;
                fill.setAlphaF(0.16);
                painter->setPen(Qt::NoPen);
                painter->setBrush(fill);
                painter->drawPath(usedArea);

                QColor cacheCol = m_cyan;
                cacheCol.setAlphaF(0.75);
                painter->setPen(QPen(cacheCol, 1.2, Qt::DashLine));
                painter->setBrush(Qt::NoBrush);
                painter->drawPath(cacheLine);

                QColor lineCol = m_accent;
                lineCol.setAlphaF(0.9);
                painter->setPen(QPen(lineCol, 1.5));
                painter->drawPath(usedLine);
            }
        }
    }

    // Draw Storage I/O swimlane (Storage, RAM, and Combined views).
    if (showStorageLane) {
        const qreal y0 = axisH + curLane * laneH;
        curLane++;
        const QRectF plotRect(plotX, y0 + 2.0, plotW, laneH - 4.0);

        QColor sep = m_border;
        sep.setAlphaF(0.6);
        painter->setPen(QPen(sep, 1.0));
        painter->drawLine(QPointF(0, y0), QPointF(w, y0));

        double peakReadMB = 64.0;
        double peakWriteMB = 32.0;
        for (const QVariant &tv : ticks) {
            const QVariantMap tm = tv.toMap();
            peakReadMB = qMax(peakReadMB, tm.value(QStringLiteral("diskRead")).toDouble());
            peakWriteMB = qMax(peakWriteMB, tm.value(QStringLiteral("diskWrite")).toDouble());
        }

        const bool showSub = laneH >= 34.0;
        painter->setPen(m_foreground);
        painter->drawText(QRectF(10.0, showSub ? (y0 + 4.0) : y0, labelColW - 16.0, showSub ? 16.0 : laneH),
                          Qt::AlignLeft | Qt::AlignVCenter,
                          m_viewMode == 3 ? tr("Storage / RAM") : tr("Storage I/O"));
        if (showSub) {
            painter->setPen(m_muted);
            auto fmtMb = [](double mb) -> QString {
                return mb >= 1024.0
                    ? QStringLiteral("%1G/s").arg(mb / 1024.0, 0, 'f', 1)
                    : QStringLiteral("%1M/s").arg(mb, 0, 'f', 0);
            };
            const QString peakStr = (m_viewMode == 3)
                ? QStringLiteral("R %1 · RAM %").arg(fmtMb(peakReadMB))
                : QStringLiteral("R %1 · W %2").arg(fmtMb(peakReadMB), fmtMb(peakWriteMB));
            painter->drawText(QRectF(10.0, y0 + 20.0, labelColW - 16.0, 14.0),
                              Qt::AlignLeft | Qt::AlignVCenter, peakStr);
        }

        if (ticks.size() >= 2) {
            QPainterPath readArea, readLine, writeLine;
            bool started = false;
            qreal lastX = plotRect.left();
            const double readScale = qMax(1.0, peakReadMB * 1.1);
            const double writeScale = qMax(1.0, peakWriteMB * 1.1);
            for (const QVariant &tv : ticks) {
                const QVariantMap tm = tv.toMap();
                const qint64 ts = tm.value(QStringLiteral("t")).toLongLong();
                const qreal x = timeToX(ts);
                const qreal yRead = plotRect.bottom() - qBound(0.0, tm.value(QStringLiteral("diskRead")).toDouble() / readScale, 1.0) * (plotRect.height() - 4.0);
                const qreal yWrite = (m_viewMode == 3)
                    ? (plotRect.bottom() - qBound(0.0, tm.value(QStringLiteral("ramUsed")).toDouble(), 1.0) * (plotRect.height() - 4.0))
                    : (plotRect.bottom() - qBound(0.0, tm.value(QStringLiteral("diskWrite")).toDouble() / writeScale, 1.0) * (plotRect.height() - 4.0));
                if (!started) {
                    readArea.moveTo(x, plotRect.bottom());
                    readArea.lineTo(x, yRead);
                    readLine.moveTo(x, yRead);
                    writeLine.moveTo(x, yWrite);
                    started = true;
                } else {
                    readArea.lineTo(x, yRead);
                    readLine.lineTo(x, yRead);
                    writeLine.lineTo(x, yWrite);
                }
                lastX = x;
            }
            if (started) {
                readArea.lineTo(lastX, plotRect.bottom());
                readArea.closeSubpath();
                QColor fill = m_cyan;
                fill.setAlphaF(0.16);
                painter->setPen(Qt::NoPen);
                painter->setBrush(fill);
                painter->drawPath(readArea);

                QColor wCol = m_accent;
                wCol.setAlphaF(0.75);
                painter->setPen(QPen(wCol, 1.2, Qt::DashLine));
                painter->setBrush(Qt::NoBrush);
                painter->drawPath(writeLine);

                QColor rCol = m_cyan;
                rCol.setAlphaF(0.9);
                painter->setPen(QPen(rCol, 1.5));
                painter->drawPath(readLine);
            }
        }
    }

    // Bottom swimlane: Traffic & Captured Exchanges.
    const qreal exY0 = axisH + curLane * laneH;
    QColor sep = m_border;
    sep.setAlphaF(0.6);
    painter->setPen(QPen(sep, 1.0));
    painter->drawLine(QPointF(0, exY0), QPointF(w, exY0));

    const bool showExSub = laneH >= 34.0;
    painter->setPen(m_foreground);
    painter->drawText(QRectF(10.0, showExSub ? (exY0 + 4.0) : exY0, labelColW - 16.0, showExSub ? 16.0 : laneH),
                      Qt::AlignLeft | Qt::AlignVCenter, tr("Prompts & Calls"));
    if (showExSub) {
        painter->setPen(m_muted);
        painter->drawText(QRectF(10.0, exY0 + 20.0, labelColW - 16.0, 14.0),
                          Qt::AlignLeft | Qt::AlignVCenter, tr("Click to inspect"));
    }

    int exRow = 0;
    for (const QVariant &sv : spans) {
        const QVariantMap sm = sv.toMap();
        if (sm.value(QStringLiteral("kind")).toString() != QLatin1String("exchange"))
            continue;
        const qint64 sMs = sm.value(QStringLiteral("startMs")).toLongLong();
        const qint64 eMs = sm.value(QStringLiteral("endMs")).toLongLong();
        const qreal x1 = timeToX(qMax(startMs, sMs));
        const qreal x2 = qMax(x1 + 10.0, timeToX(eMs));
        const qreal barH = 14.0;
        const qreal barY = exY0 + 5.0 + (exRow % 2) * (barH + 3.0);
        exRow++;
        if (barY + barH > h - 2.0)
            continue;

        const QString exId = sm.value(QStringLiteral("exchangeId")).toString();
        const int code = sm.value(QStringLiteral("statusCode"), 200).toInt();
        const bool selected = (!m_selectedExchangeId.isEmpty() && exId == m_selectedExchangeId);

        QColor col = m_green;
        if (code >= 400)
            col = m_red;
        else if (sm.value(QStringLiteral("active")).toBool())
            col = m_accent;

        QColor fill = col;
        fill.setAlphaF(selected ? 0.72 : 0.36);
        const QRectF barRect(x1, barY, x2 - x1, barH);
        painter->setPen(QPen(col, selected ? 1.8 : 1.0));
        painter->setBrush(fill);
        painter->drawRoundedRect(barRect, 3.0, 3.0);

        if (barRect.width() > 48.0) {
            painter->setPen(m_foreground);
            const QString lbl = sm.value(QStringLiteral("label")).toString();
            painter->drawText(barRect.adjusted(4.0, 0.0, -4.0, 0.0), Qt::AlignLeft | Qt::AlignVCenter,
                              painter->fontMetrics().elidedText(lbl, Qt::ElideRight, static_cast<int>(barRect.width() - 8)));
        }
        m_hitBoxes.append({barRect, QStringLiteral("exchange"), sm.value(QStringLiteral("nodeId")).toString(), exId, sm.value(QStringLiteral("label")).toString()});
    }

    // Hover cursor line + timestamp readout.
    if (m_hoverX >= plotX && m_hoverX <= plotX + plotW) {
        QColor cur = m_foreground;
        cur.setAlphaF(0.45);
        painter->setPen(QPen(cur, 1.0, Qt::DashLine));
        painter->drawLine(QPointF(m_hoverX, axisH), QPointF(m_hoverX, h));

        const qreal frac = (m_hoverX - plotX) / plotW;
        const qint64 ts = startMs + static_cast<qint64>(frac * spanMs);
        const QString tsText = QDateTime::fromMSecsSinceEpoch(ts).toString(QStringLiteral("HH:mm:ss"));
        const QRectF pill(qBound(plotX, m_hoverX - 28.0, plotX + plotW - 58.0), 1.0, 58.0, axisH - 2.0);
        painter->setPen(QPen(m_accent, 1.0));
        painter->setBrush(m_surface);
        painter->drawRoundedRect(pill, 3.0, 3.0);
        painter->setPen(m_foreground);
        painter->drawText(pill, Qt::AlignCenter, tsText);
    }
}
