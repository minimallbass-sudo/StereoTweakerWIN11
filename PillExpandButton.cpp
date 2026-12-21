#include "PillExpandButton.h"
#include <QPainter>
#include <QPainterPath>
#include <QFontMetrics>
#include <QEnterEvent>
#include <QEvent>
#include <QTimer>
#include <cmath>

PillExpandButton::PillExpandButton(const QIcon& icon,
                                   const QString& label,
                                   const QColor& accent,
                                   QWidget* parent)
    : QAbstractButton(parent), m_accent(accent) {
    setIcon(icon);
    setText(label);
    setToolTip(label);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setFixedHeight(m_height);
    m_animWidth = m_height;
    setFixedWidth(m_animWidth);

    m_widthAnim = new QPropertyAnimation(this, "animatedWidth", this);
    m_widthAnim->setDuration(340);
    m_widthAnim->setEasingCurve(QEasingCurve::InOutCubic);

    m_expAnim = new QPropertyAnimation(this, "expandProgress", this);
    m_expAnim->setDuration(340);
    m_expAnim->setEasingCurve(QEasingCurve::InOutCubic);
}

void PillExpandButton::setCompactHeight(int h) {
    m_height = qBound(28, h, 42);
    setFixedHeight(m_height);
    if (!m_hovered) {
        m_animWidth = m_height;
        setFixedWidth(m_animWidth);
    }
    updateGeometry();
    update();
}

void PillExpandButton::setAccentColor(const QColor& accent) {
    m_accent = accent;
    update();
}

int PillExpandButton::expandedWidth() const {
    if (text().trimmed().isEmpty()) return m_height;
    QFont f("Segoe UI", 9, QFont::DemiBold);
    QFontMetrics fm(f);
    return m_height + fm.horizontalAdvance(text()) + 16;
}

void PillExpandButton::setAnimatedWidth(int w) {
    m_animWidth = w;
    setFixedWidth(w);
    updateGeometry();
    update();
}

void PillExpandButton::setExpandProgress(qreal p) {
    m_expand = qBound(0.0, p, 1.0);
    update();
}

QSize PillExpandButton::sizeHint() const {
    return QSize(m_animWidth, m_height);
}

QSize PillExpandButton::minimumSizeHint() const {
    return QSize(collapsedWidth(), m_height);
}

void PillExpandButton::animateTo(bool expand) {
    m_widthAnim->stop();
    m_widthAnim->setStartValue(m_animWidth);
    m_widthAnim->setEndValue(expand ? expandedWidth() : collapsedWidth());
    m_widthAnim->start();

    m_expAnim->stop();
    m_expAnim->setStartValue(m_expand);
    m_expAnim->setEndValue(expand ? 1.0 : 0.0);
    m_expAnim->start();
}

void PillExpandButton::enterEvent(QEnterEvent* event) {
    m_hovered = true;
    animateTo(true);
    QAbstractButton::enterEvent(event);
}

void PillExpandButton::leaveEvent(QEvent* event) {
    m_hovered = false;
    animateTo(false);
    QAbstractButton::leaveEvent(event);
}

void PillExpandButton::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const QRectF r = rect().adjusted(1.0, 1.0, -1.0, -1.0);
    const qreal rad = r.height() * 0.5;

    QColor bg = m_hovered || (isCheckable() && isChecked())
        ? QColor(m_accent.red(), m_accent.green(), m_accent.blue(), isDown() ? 95 : 52)
        : QColor(255, 255, 255, 22);
    QColor border = m_hovered || (isCheckable() && isChecked())
        ? QColor(m_accent.red(), m_accent.green(), m_accent.blue(), 195)
        : QColor(m_accent.red(), m_accent.green(), m_accent.blue(), 95);

    p.setBrush(bg);
    p.setPen(QPen(border, m_hovered ? 1.35 : 1.1));
    p.drawRoundedRect(r, rad, rad);

    // Крупная чёткая иконка в круге слева
    const int iconSz = qBound(16, m_height - 14, 22);
    const qreal iconX = r.left() + (m_height - 2.0 - iconSz) * 0.5;
    const qreal iconY = r.center().y() - iconSz * 0.5;
    icon().paint(&p, QRect(qRound(iconX), qRound(iconY), iconSz, iconSz), Qt::AlignCenter,
                 isEnabled() ? QIcon::Normal : QIcon::Disabled);

    // Плавно проявляющаяся подпись справа
    if (m_expand > 0.08 && !text().trimmed().isEmpty()) {
        p.save();
        p.setClipRect(r.adjusted(m_height - 4.0, 0, -10.0, 0));
        p.setOpacity(qBound(0.0, (m_expand - 0.12) / 0.78, 1.0));
        p.setPen(QColor("#FFFFFF"));
        p.setFont(QFont("Segoe UI", 9, QFont::DemiBold));
        QRectF textRect(r.left() + m_height - 2.0, r.top(), r.width() - m_height - 6.0, r.height());
        p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, text());
        p.restore();
    }
}

TurboBoostButton::TurboBoostButton(const QString& label, QWidget* parent)
    : QAbstractButton(parent) {
    setText(label);
    setCursor(Qt::PointingHandCursor);
    setFixedSize(118, 118);
    setToolTip("Глубокая очистка ОЗУ, Standby List и системного кэша");

    m_timer = new QTimer(this);
    m_timer->setInterval(16); // ~60 FPS
    connect(m_timer, &QTimer::timeout, this, [this]() {
        const qreal targetSpeed = m_spinning ? 14.0 : (m_hovered ? 4.2 : 0.9);
        m_speed += (targetSpeed - m_speed) * 0.12;
        m_angle = std::fmod(m_angle + m_speed, 360.0);
        update();
    });
    m_timer->start();
}

void TurboBoostButton::setSpinning(bool active) {
    m_spinning = active;
    update();
}

void TurboBoostButton::enterEvent(QEnterEvent* event) {
    m_hovered = true;
    update();
    QAbstractButton::enterEvent(event);
}

void TurboBoostButton::leaveEvent(QEvent* event) {
    m_hovered = false;
    update();
    QAbstractButton::leaveEvent(event);
}

void TurboBoostButton::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QPointF c(width() * 0.5, height() * 0.5);
    const qreal outerR = width() * 0.46;

    // Внешнее свечение
    QColor glow = m_spinning ? QColor(36, 211, 127, 72) : (m_hovered ? QColor(96, 205, 255, 65) : QColor(96, 205, 255, 28));
    p.setPen(Qt::NoPen);
    p.setBrush(glow);
    p.drawEllipse(c, outerR + 3.0, outerR + 3.0);

    // Стеклянный корпус
    QRadialGradient bg(c, outerR);
    bg.setColorAt(0.0, m_spinning ? QColor(18, 52, 42, 245) : QColor(20, 38, 60, 245));
    bg.setColorAt(1.0, QColor(12, 18, 28, 248));
    p.setBrush(bg);
    p.setPen(QPen(m_spinning ? QColor("#24D37F") : QColor("#60CDFF"), 2.0));
    p.drawEllipse(c, outerR - 3.0, outerR - 3.0);

    // Вращающиеся лопасти / вихревые дуги
    p.save();
    p.translate(c);
    p.rotate(m_angle);
    QColor arcCol = m_spinning ? QColor("#24D37F") : QColor("#60CDFF");
    for (int i = 0; i < 3; ++i) {
        p.setPen(QPen(arcCol, m_spinning ? 3.4 : 2.6, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(QRectF(-(outerR - 9.0), -(outerR - 9.0), (outerR - 9.0) * 2.0, (outerR - 9.0) * 2.0),
                  (i * 120) * 16, 68 * 16);
    }
    p.restore();

    // Центральный текст
    p.setPen(QColor("#FFFFFF"));
    p.setFont(QFont("Segoe UI", 8.5, QFont::Bold));
    QRectF tr(c.x() - 38.0, c.y() - 22.0, 76.0, 44.0);
    p.drawText(tr, Qt::AlignCenter | Qt::TextWordWrap, m_spinning ? "Очистка…" : text());
}
