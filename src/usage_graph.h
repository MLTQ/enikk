#pragma once

#include <QColor>
#include <QQuickPaintedItem>
#include <QString>
#include <QVariantList>

// Lightweight 60fps QPainter usage graph embedded directly inside NodeCard.
// Renders either a full telemetry chart (gridlines, SM% gradient area, Mem BW%
// overlay, peak readout, live dot) on spacious GPU cards, or a sleek compact
// sparkline on medium/tight GPU cards and CPU agents.
class UsageGraph : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QVariantList primarySeries READ primarySeries WRITE setPrimarySeries NOTIFY dataChanged)
    Q_PROPERTY(QVariantList secondarySeries READ secondarySeries WRITE setSecondarySeries NOTIFY dataChanged)
    Q_PROPERTY(QString primaryLabel READ primaryLabel WRITE setPrimaryLabel NOTIFY dataChanged)
    Q_PROPERTY(QString secondaryLabel READ secondaryLabel WRITE setSecondaryLabel NOTIFY dataChanged)
    Q_PROPERTY(QString peakLabel READ peakLabel WRITE setPeakLabel NOTIFY dataChanged)
    Q_PROPERTY(bool dualAxis READ dualAxis WRITE setDualAxis NOTIFY dataChanged)
    Q_PROPERTY(QString leftTopTickLabel READ leftTopTickLabel WRITE setLeftTopTickLabel NOTIFY dataChanged)
    Q_PROPERTY(QString leftMidTickLabel READ leftMidTickLabel WRITE setLeftMidTickLabel NOTIFY dataChanged)
    Q_PROPERTY(QString topTickLabel READ topTickLabel WRITE setTopTickLabel NOTIFY dataChanged)
    Q_PROPERTY(QString midTickLabel READ midTickLabel WRITE setMidTickLabel NOTIFY dataChanged)
    Q_PROPERTY(bool detailed READ detailed WRITE setDetailed NOTIFY dataChanged)
    Q_PROPERTY(QColor primaryColor READ primaryColor WRITE setPrimaryColor NOTIFY styleChanged)
    Q_PROPERTY(QColor secondaryColor READ secondaryColor WRITE setSecondaryColor NOTIFY styleChanged)
    Q_PROPERTY(QColor gridColor READ gridColor WRITE setGridColor NOTIFY styleChanged)
    Q_PROPERTY(QColor mutedColor READ mutedColor WRITE setMutedColor NOTIFY styleChanged)
    Q_PROPERTY(QColor foregroundColor READ foregroundColor WRITE setForegroundColor NOTIFY styleChanged)
    Q_PROPERTY(QColor backgroundColor READ backgroundColor WRITE setBackgroundColor NOTIFY styleChanged)

public:
    explicit UsageGraph(QQuickItem *parent = nullptr);

    QVariantList primarySeries() const { return m_primary; }
    void setPrimarySeries(const QVariantList &s);

    QVariantList secondarySeries() const { return m_secondary; }
    void setSecondarySeries(const QVariantList &s);

    QString primaryLabel() const { return m_primaryLabel; }
    void setPrimaryLabel(const QString &l);

    QString secondaryLabel() const { return m_secondaryLabel; }
    void setSecondaryLabel(const QString &l);

    QString peakLabel() const { return m_peakLabel; }
    void setPeakLabel(const QString &l);

    bool dualAxis() const { return m_dualAxis; }
    void setDualAxis(bool d);

    QString leftTopTickLabel() const { return m_leftTopTickLabel; }
    void setLeftTopTickLabel(const QString &l);

    QString leftMidTickLabel() const { return m_leftMidTickLabel; }
    void setLeftMidTickLabel(const QString &l);

    QString topTickLabel() const { return m_topTickLabel; }
    void setTopTickLabel(const QString &l);

    QString midTickLabel() const { return m_midTickLabel; }
    void setMidTickLabel(const QString &l);

    bool detailed() const { return m_detailed; }
    void setDetailed(bool d);

    QColor primaryColor() const { return m_primaryColor; }
    void setPrimaryColor(const QColor &c) { m_primaryColor = c; emit styleChanged(); update(); }
    QColor secondaryColor() const { return m_secondaryColor; }
    void setSecondaryColor(const QColor &c) { m_secondaryColor = c; emit styleChanged(); update(); }
    QColor gridColor() const { return m_gridColor; }
    void setGridColor(const QColor &c) { m_gridColor = c; emit styleChanged(); update(); }
    QColor mutedColor() const { return m_mutedColor; }
    void setMutedColor(const QColor &c) { m_mutedColor = c; emit styleChanged(); update(); }
    QColor foregroundColor() const { return m_foregroundColor; }
    void setForegroundColor(const QColor &c) { m_foregroundColor = c; emit styleChanged(); update(); }
    QColor backgroundColor() const { return m_backgroundColor; }
    void setBackgroundColor(const QColor &c) { m_backgroundColor = c; emit styleChanged(); update(); }

    void paint(QPainter *painter) override;

signals:
    void dataChanged();
    void styleChanged();

private:
    QVariantList m_primary;
    QVariantList m_secondary;
    QString m_primaryLabel;
    QString m_secondaryLabel;
    QString m_peakLabel;
    bool m_dualAxis = false;
    QString m_leftTopTickLabel;
    QString m_leftMidTickLabel;
    QString m_topTickLabel;
    QString m_midTickLabel;
    bool m_detailed = false;

    QColor m_primaryColor = QColor("#FFD60A");
    QColor m_secondaryColor = QColor("#5cc8e6");
    QColor m_gridColor = QColor("#2c2c34");
    QColor m_mutedColor = QColor("#8b93a0");
    QColor m_foregroundColor = QColor("#edf2f7");
    QColor m_backgroundColor = QColor("#0e0e10");
};
