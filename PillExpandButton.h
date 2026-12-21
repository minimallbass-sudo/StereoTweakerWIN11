#pragma once
#include <QAbstractButton>
#include <QColor>
#include <QIcon>
#include <QPropertyAnimation>

// Круглая минималистичная кнопка с крупной иконкой, которая при наведении
// плавно раздвигается в пилюлю с подписью, аккуратно пододвигая соседние кнопки.
class PillExpandButton : public QAbstractButton {
    Q_OBJECT
    Q_PROPERTY(int animatedWidth READ animatedWidth WRITE setAnimatedWidth)
    Q_PROPERTY(qreal expandProgress READ expandProgress WRITE setExpandProgress)

public:
    explicit PillExpandButton(const QIcon& icon,
                              const QString& label,
                              const QColor& accent = QColor("#60CDFF"),
                              QWidget* parent = nullptr);

    int animatedWidth() const { return m_animWidth; }
    void setAnimatedWidth(int w);

    qreal expandProgress() const { return m_expand; }
    void setExpandProgress(qreal p);

    void setAccentColor(const QColor& accent);
    void setCompactHeight(int h);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    int collapsedWidth() const { return m_height; }
    int expandedWidth() const;
    void animateTo(bool expand);

    QColor m_accent;
    int m_height = 34;
    int m_animWidth = 34;
    qreal m_expand = 0.0;
    bool m_hovered = false;
    QPropertyAnimation* m_widthAnim = nullptr;
    QPropertyAnimation* m_expAnim = nullptr;
};

// Крупная круглая кнопка-турбина для «Глубокой очистки / Ускорения ОЗУ»
// с плавной раскруткой вихря при наведении и во время очистки.
class TurboBoostButton : public QAbstractButton {
    Q_OBJECT
public:
    explicit TurboBoostButton(const QString& label = "Глубокая очистка", QWidget* parent = nullptr);
    void setSpinning(bool active);

protected:
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    bool m_hovered = false;
    bool m_spinning = false;
    qreal m_angle = 0.0;
    qreal m_speed = 1.2;
    QTimer* m_timer = nullptr;
};
