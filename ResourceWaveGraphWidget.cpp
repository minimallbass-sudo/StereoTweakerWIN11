#include "ResourceWaveGraphWidget.h"
#include <QPainter>
#include <QPainterPath>
#include <QLinearGradient>
#include <cmath>

ResourceWaveGraphWidget::ResourceWaveGraphWidget(const QString& title,
                                                 const QColor& accent,
                                                 int maxSamples,
                                                 QWidget* parent)
    : QWidget(parent), m_title(title), m_accent(accent), m_maxSamples(qMax(12, maxSamples)) {
    setMinimumHeight(88);
    setMaximumHeight(112);
    setMinimumWidth(190);
    m_history.fill(0.0, m_maxSamples);

    m_smoothTimer = new QTimer(this);
    m_smoothTimer->setInterval(33); // ~30 FPS плавное сглаживание
    connect(m_smoothTimer, &QTimer::timeout, this, [this]() {
        double diff = m_targetValue - m_displayValue;
        if (std::abs(diff) < 0.15) {
            m_displayValue = m_targetValue;
            m_smoothTimer->stop();
        } else {
            m_displayValue += diff * 0.24;
        }
        update();
    });
}

void ResourceWaveGraphWidget::pushSample(double percent, const QString& detailText) {
    const double clamped = qBound(0.0, percent, 100.0);
    m_history.append(clamped);
    while (m_history.size() > m_maxSamples) m_history.removeFirst();
    m_targetValue = clamped;
    if (!detailText.isEmpty()) m_detail = detailText;
    if (!m_smoothTimer->isActive()) m_smoothTimer->start();
    update();
}

void ResourceWaveGraphWidget::setDetailText(const QString& detailText) {
    m_detail = detailText;
    update();
}

void ResourceWaveGraphWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    const QRectF r = rect().adjusted(1, 1, -1, -1);
    QPainterPath clip;
    clip.addRoundedRect(r, 11, 11);
    p.setClipPath(clip);

    // Мягкий стеклянный фон карточки
    p.fillRect(r, QColor(20, 26, 38, 175));

    // Тонкая сетка истории (горизонтальные линии 25/50/75%)
    p.setPen(QPen(QColor(255, 255, 255, 16), 1.0));
    for (int i = 1; i <= 3; ++i) {
        qreal gy = r.top() + (r.height() * i) / 4.0;
        p.drawLine(QPointF(r.left(), gy), QPointF(r.right(), gy));
    }

    // Построение плавной кубической волны
    const int n = m_history.size();
    if (n >= 2) {
        const qreal graphTop = r.top() + 26.0;
        const qreal graphBottom = r.bottom() - 4.0;
        const qreal graphH = qMax(10.0, graphBottom - graphTop);
        const qreal stepX = r.width() / static_cast<qreal>(n - 1);

        QVector<QPointF> pts;
        pts.reserve(n);
        for (int i = 0; i < n; ++i) {
            qreal x = r.left() + i * stepX;
            qreal y = graphBottom - (m_history[i] / 100.0) * graphH;
            pts.append(QPointF(x, y));
        }

        QPainterPath linePath;
        linePath.moveTo(pts.first());
        for (int i = 1; i < pts.size(); ++i) {
            const QPointF& prev = pts[i - 1];
            const QPointF& cur = pts[i];
            const qreal midX = (prev.x() + cur.x()) * 0.5;
            linePath.cubicTo(QPointF(midX, prev.y()), QPointF(midX, cur.y()), cur);
        }

        QPainterPath fillPath = linePath;
        fillPath.lineTo(pts.last().x(), r.bottom());
        fillPath.lineTo(pts.first().x(), r.bottom());
        fillPath.closeSubpath();

        QLinearGradient grad(r.left(), graphTop, r.left(), r.bottom());
        QColor topC = m_accent; topC.setAlpha(120);
        QColor botC = m_accent; botC.setAlpha(8);
        grad.setColorAt(0.0, topC);
        grad.setColorAt(1.0, botC);
        p.fillPath(fillPath, grad);

        p.setPen(QPen(m_accent, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(linePath);

        // Светящаяся точка текущего значения
        const QPointF last = pts.last();
        QColor glow = m_accent; glow.setAlpha(95);
        p.setPen(Qt::NoPen);
        p.setBrush(glow);
        p.drawEllipse(last, 5.5, 5.5);
        p.setBrush(QColor("#FFFFFF"));
        p.drawEllipse(last, 2.3, 2.3);
    }

    // Заголовок, крупный процент и подпись
    p.setPen(m_accent);
    p.setFont(QFont("Segoe UI", 8.5, QFont::Bold));
    p.drawText(r.adjusted(10, 6, -10, -4), Qt::AlignTop | Qt::AlignLeft, m_title);

    p.setPen(QColor("#FFFFFF"));
    p.setFont(QFont("Segoe UI", 12, QFont::Bold));
    p.drawText(r.adjusted(10, 4, -10, -4), Qt::AlignTop | Qt::AlignRight,
               QString("%1%").arg(qRound(m_displayValue)));

    if (!m_detail.isEmpty()) {
        p.setPen(QColor(255, 255, 255, 165));
        p.setFont(QFont("Segoe UI", 7.8));
        p.drawText(r.adjusted(10, 22, -10, -4), Qt::AlignTop | Qt::AlignLeft, m_detail);
    }

    p.setClipping(false);
    QColor border = m_accent; border.setAlpha(75);
    p.setPen(QPen(border, 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(r, 11, 11);
}

// ============================================================
// FluentAnimatedProgressBar — красивая анимированная шкала с %
// ============================================================
FluentAnimatedProgressBar::FluentAnimatedProgressBar(const QColor& accent, QWidget* parent)
    : QWidget(parent), m_accent(accent) {
    setMinimumHeight(20);
    setMaximumHeight(24);

    m_animTimer = new QTimer(this);
    m_animTimer->setInterval(28);
    connect(m_animTimer, &QTimer::timeout, this, [this]() {
        m_shimmerPos += 0.025;
        if (m_shimmerPos > 1.4) m_shimmerPos = -0.4;
        double diff = m_targetPct - m_displayPct;
        if (std::abs(diff) < 0.25) m_displayPct = m_targetPct;
        else m_displayPct += diff * 0.20;
        update();
    });
}

void FluentAnimatedProgressBar::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    m_animTimer->start();
}

void FluentAnimatedProgressBar::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    m_animTimer->stop();
}

void FluentAnimatedProgressBar::setValue(int percent) {
    m_indeterminate = false;
    m_targetPct = qBound(0.0, static_cast<double>(percent), 100.0);
    if (isVisible() && !m_animTimer->isActive()) m_animTimer->start();
    update();
}

void FluentAnimatedProgressBar::setLabel(const QString& text) {
    m_label = text;
    update();
}

void FluentAnimatedProgressBar::setAccent(const QColor& color) {
    m_accent = color;
    update();
}

void FluentAnimatedProgressBar::setIndeterminate(bool on) {
    m_indeterminate = on;
    update();
}

void FluentAnimatedProgressBar::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    const QRectF r = rect().adjusted(1, 1, -1, -1);
    const qreal rad = r.height() / 2.0;

    QPainterPath clip;
    clip.addRoundedRect(r, rad, rad);
    p.setClipPath(clip);

    // Дорожка
    p.fillRect(r, QColor(255, 255, 255, 22));

    // Заполненная часть
    QRectF fillRect;
    if (m_indeterminate) {
        qreal segW = r.width() * 0.36;
        qreal sx = r.left() + (m_shimmerPos) * r.width() - segW * 0.5;
        fillRect = QRectF(sx, r.top(), segW, r.height());
    } else {
        fillRect = QRectF(r.left(), r.top(), r.width() * (m_displayPct / 100.0), r.height());
    }

    if (fillRect.width() > 2.0) {
        QLinearGradient barGrad(fillRect.topLeft(), fillRect.topRight());
        barGrad.setColorAt(0.0, m_accent.darker(115));
        barGrad.setColorAt(1.0, m_accent.lighter(115));
        p.setBrush(barGrad);
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(fillRect, rad, rad);

        // Живой переливающийся блик
        qreal shX = r.left() + m_shimmerPos * r.width();
        QLinearGradient sh(shX - 45, r.top(), shX + 45, r.top());
        sh.setColorAt(0.0, QColor(255, 255, 255, 0));
        sh.setColorAt(0.5, QColor(255, 255, 255, 85));
        sh.setColorAt(1.0, QColor(255, 255, 255, 0));
        p.fillRect(fillRect, sh);
    }

    p.setClipping(false);
    p.setPen(QPen(QColor(255, 255, 255, 42), 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(r, rad, rad);

    // Чёткий текст + % с тонкой тёмной обводкой (хорошо читается и на жёлтом, и на голубом, и на тёмном фоне)
    QFont font("Segoe UI", 8.4, QFont::Bold);
    QFontMetricsF fm(font);
    QString caption = m_label;
    if (!m_indeterminate) {
        QString pctStr = QString("%1%").arg(qRound(m_displayPct));
        caption = caption.isEmpty() ? pctStr : (caption + "  •  " + pctStr);
    }
    const QRectF textBox = r.adjusted(8, 0, -8, 0);
    const QString elided = fm.elidedText(caption, Qt::ElideRight, textBox.width());
    const qreal textW = fm.horizontalAdvance(elided);
    const qreal tx = textBox.center().x() - textW * 0.5;
    const qreal ty = textBox.center().y() + (fm.ascent() - fm.descent()) * 0.5;

    QPainterPath textPath;
    textPath.addText(QPointF(tx, ty), font, elided);

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(8, 12, 18, 230), 2.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPath(textPath);
    p.fillPath(textPath, QColor("#FFFFFF"));
    p.restore();
}
