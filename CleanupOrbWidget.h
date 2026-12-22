#pragma once
#include <QWidget>
#include <QVector>
#include <QColor>
#include <QRectF>
#include "SystemCleaner.h"

// Анимированный центр «Stereo Clean»:
// большой круг «Глубокая очистка» в центре и летающие вокруг прозрачные капсулы
// (временные файлы, кэш, системные логи и т.д.). При наведении капсула плавно
// раскрывается, по клику переключается (синее свечение / полупрозрачная).
// Во время очистки капсулы быстро вращаются вокруг центра.
class CleanupOrbWidget : public QWidget {
    Q_OBJECT
public:
    explicit CleanupOrbWidget(QWidget* parent = nullptr);

    void setCategories(const QVector<CleanupCategory>& cats);
    void setSpinning(bool on);
    void setRamUsage(int percent, double usedGb, double totalGb);
    void setSelectedIds(const QStringList& ids);
    QStringList selectedIds() const;

signals:
    void deepCleanRequested();
    void selectionChanged(const QStringList& ids);

protected:
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;

private:
    struct Bubble {
        QString id;
        QString name;
        QString desc;
        qint64 bytes = 0;
        bool selected = true;
        qreal baseAngle = 0.0;
        qreal radiusFactor = 1.0;
        qreal hoverAnim = 0.0;    // 0..1 плавное раскрытие
        qreal selectAnim = 1.0;   // 0..1 плавная синяя подсветка
        QRectF lastRect;
    };

    QRectF centerOrbRect() const;
    void tick();

    QVector<Bubble> m_bubbles;
    qreal m_orbitAngle = 0.0;
    qreal m_spinSpeed = 0.0022;
    qreal m_targetSpin = 0.0022;
    qreal m_pulse = 0.0;
    qreal m_suckProgress = 0.0; // 0..1: затягивание выбранных капсул внутрь шара при очистке
    qreal m_cleanedGlow = 0.0;  // 0..1: изумрудное сияние «чистых» капсул при обратном вылете
    bool m_spinning = false;
    bool m_hoverCenter = false;
    qreal m_centerHover = 0.0;
    int m_hoveredBubble = -1;
    int m_ramPct = 0;
    double m_ramUsedGb = 0.0;
    double m_ramTotalGb = 0.0;
    QTimer* m_timer = nullptr;
};
