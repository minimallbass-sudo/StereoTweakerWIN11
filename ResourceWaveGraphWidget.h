#pragma once
#include <QWidget>
#include <QColor>
#include <QVector>
#include <QTimer>

// Плавный график нагрузки в виде волны с историей (ЦП / ОЗУ / Видеопамять VRAM)
class ResourceWaveGraphWidget : public QWidget {
    Q_OBJECT
public:
    explicit ResourceWaveGraphWidget(const QString& title,
                                     const QColor& accent,
                                     int maxSamples = 56,
                                     QWidget* parent = nullptr);

    void pushSample(double percent, const QString& detailText = QString());
    void setDetailText(const QString& detailText);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString m_title;
    QString m_detail;
    QColor m_accent;
    int m_maxSamples = 56;
    QVector<double> m_history;
    double m_displayValue = 0.0;
    double m_targetValue = 0.0;
    QTimer* m_smoothTimer = nullptr;
};

// Анимированная шкала прогресса с плавным свечением и процентами
class FluentAnimatedProgressBar : public QWidget {
    Q_OBJECT
public:
    explicit FluentAnimatedProgressBar(const QColor& accent = QColor("#60CDFF"), QWidget* parent = nullptr);

    void setValue(int percent);
    int value() const { return qRound(m_targetPct); }
    void setLabel(const QString& text);
    void setAccent(const QColor& color);
    void setIndeterminate(bool on);

protected:
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    QColor m_accent;
    QString m_label;
    double m_displayPct = 0.0;
    double m_targetPct = 0.0;
    double m_shimmerPos = 0.0;
    bool m_indeterminate = false;
    QTimer* m_animTimer = nullptr;
};
