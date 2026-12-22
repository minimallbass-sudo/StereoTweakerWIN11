#include "CleanupOrbWidget.h"
#include <QPainter>
#include <QMouseEvent>
#include <QTimer>
#include <QtMath>
#include <QLinearGradient>
#include <QRadialGradient>

static QString fmtBytesShort(qint64 b) {
    if (b >= 1024LL * 1024 * 1024) return QString::number(double(b) / (1024.0 * 1024.0 * 1024.0), 'f', 2) + " ГБ";
    if (b >= 1024LL * 1024) return QString::number(double(b) / (1024.0 * 1024.0), 'f', 1) + " МБ";
    if (b >= 1024LL) return QString::number(double(b) / 1024.0, 'f', 0) + " КБ";
    return QString::number(b) + " Б";
}

CleanupOrbWidget::CleanupOrbWidget(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setMinimumHeight(400);
    setCursor(Qt::ArrowCursor);

    m_timer = new QTimer(this);
    m_timer->setInterval(16); // ~60 fps
    connect(m_timer, &QTimer::timeout, this, &CleanupOrbWidget::tick);
    m_timer->start();
}

void CleanupOrbWidget::setCategories(const QVector<CleanupCategory>& cats) {
    QMap<QString, bool> prevSel;
    for (const auto& b : m_bubbles) prevSel[b.id] = b.selected;
    m_bubbles.clear();
    const int n = cats.size();
    for (int i = 0; i < n; ++i) {
        Bubble b;
        b.id = cats[i].id;
        b.name = cats[i].title;
        b.desc = cats[i].description;
        b.bytes = cats[i].bytesSize;
        b.selected = prevSel.contains(b.id) ? prevSel[b.id] : cats[i].selectedByDefault;
        b.baseAngle = (2.0 * M_PI * i) / qMax(1, n);
        b.radiusFactor = (i % 2 == 0) ? 0.94 : 1.06;
        b.selectAnim = b.selected ? 1.0 : 0.0;
        m_bubbles.append(b);
    }
    update();
}

void CleanupOrbWidget::setSpinning(bool on) {
    if (m_spinning && !on) {
        // Очистка завершилась — капсулы вылетают обратно из центрального шара чистыми!
        m_cleanedGlow = 1.0;
    }
    m_spinning = on;
    m_targetSpin = on ? 0.095 : 0.0022;
}

void CleanupOrbWidget::setRamUsage(int percent, double usedGb, double totalGb) {
    m_ramPct = qBound(0, percent, 100);
    m_ramUsedGb = usedGb;
    m_ramTotalGb = totalGb;
    update();
}

void CleanupOrbWidget::setSelectedIds(const QStringList& ids) {
    for (auto& b : m_bubbles) {
        b.selected = ids.contains(b.id);
    }
    update();
}

QStringList CleanupOrbWidget::selectedIds() const {
    QStringList out;
    for (const auto& b : m_bubbles) {
        if (b.selected) out << b.id;
    }
    return out;
}

QRectF CleanupOrbWidget::centerOrbRect() const {
    const qreal d = qBound(176.0, qMin(width(), height()) * 0.48, 224.0);
    return QRectF((width() - d) * 0.5, (height() - d) * 0.5, d, d);
}

void CleanupOrbWidget::tick() {
    m_pulse += m_spinning ? 0.14 : 0.032;
    // плавное ускорение / замедление вращения
    m_spinSpeed += (m_targetSpin - m_spinSpeed) * (m_spinning ? 0.08 : 0.04);
    m_orbitAngle += m_spinSpeed;

    // плавное затягивание выбранных капсул внутрь шара при очистке и обратный вылет после
    const qreal targetSuck = m_spinning ? 1.0 : 0.0;
    m_suckProgress += (targetSuck - m_suckProgress) * (m_spinning ? 0.055 : 0.065);
    if (m_suckProgress < 0.002 && !m_spinning) m_suckProgress = 0.0;
    if (m_cleanedGlow > 0.0 && !m_spinning) {
        m_cleanedGlow = qMax(0.0, m_cleanedGlow - 0.0045);
    }

    m_centerHover += ((m_hoverCenter ? 1.0 : 0.0) - m_centerHover) * 0.12;
    for (int i = 0; i < m_bubbles.size(); ++i) {
        auto& b = m_bubbles[i];
        const qreal th = (i == m_hoveredBubble) ? 1.0 : 0.0;
        const qreal ts = b.selected ? 1.0 : 0.0;
        b.hoverAnim += (th - b.hoverAnim) * 0.12;
        b.selectAnim += (ts - b.selectAnim) * 0.10;
    }
    if (isVisible()) update();
}

void CleanupOrbWidget::mouseMoveEvent(QMouseEvent* e) {
    const QPointF p = e->position();
    const QRectF cr = centerOrbRect();
    const QPointF d = p - cr.center();
    m_hoverCenter = (d.x() * d.x() + d.y() * d.y()) <= (cr.width() * 0.5) * (cr.width() * 0.5);

    m_hoveredBubble = -1;
    if (!m_hoverCenter) {
        for (int i = m_bubbles.size() - 1; i >= 0; --i) {
            if (m_bubbles[i].lastRect.contains(p)) {
                m_hoveredBubble = i;
                break;
            }
        }
    }
    setCursor((m_hoverCenter || m_hoveredBubble >= 0) ? Qt::PointingHandCursor : Qt::ArrowCursor);
}

void CleanupOrbWidget::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    mouseMoveEvent(e);
    if (m_hoverCenter) {
        emit deepCleanRequested();
        return;
    }
    if (m_hoveredBubble >= 0 && m_hoveredBubble < m_bubbles.size()) {
        m_bubbles[m_hoveredBubble].selected = !m_bubbles[m_hoveredBubble].selected;
        emit selectionChanged(selectedIds());
        update();
    }
}

void CleanupOrbWidget::leaveEvent(QEvent*) {
    m_hoverCenter = false;
    m_hoveredBubble = -1;
    setCursor(Qt::ArrowCursor);
}

void CleanupOrbWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QPointF center(width() * 0.5, height() * 0.5);
    const QRectF cr = centerOrbRect();
    const qreal orbR = cr.width() * 0.5;
    const qreal rx = qMax(orbR + 135.0, width() * 0.34);
    const qreal ry = qMax(orbR + 68.0, height() * 0.34);

    // мягкие орбитальные кольца
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(96, 205, 255, 36), 1.2, Qt::DashLine));
    p.drawEllipse(center, rx, ry);
    p.setPen(QPen(QColor(96, 205, 255, 22), 1.0));
    p.drawEllipse(center, orbR + 26 + 4 * qSin(m_pulse), orbR + 26 + 4 * qSin(m_pulse));

    // вычисляем общую массу мусора для наглядности
    qint64 maxBytes = 1;
    for (const auto& b : m_bubbles) maxBytes = qMax(maxBytes, b.bytes);

    // рисуем летающие капсулы-пузыри (сначала не-hovered, потом hovered сверху)
    auto drawBubble = [&](int i) {
        auto& b = m_bubbles[i];
        // Выбранные капсулы залетают по спирали внутрь центрального шара и потом вылетают обратно чистыми!
        const qreal suck = b.selected ? m_suckProgress : 0.0;
        const qreal spiralSwirl = suck * 2.4;
        const qreal radScale = 1.0 - suck * 0.96;
        const qreal ang = b.baseAngle + m_orbitAngle + spiralSwirl;
        const qreal floatY = (1.0 - suck) * 5.5 * qSin(m_pulse * 0.9 + b.baseAngle * 2.0);
        QPointF pos(center.x() + rx * b.radiusFactor * radScale * qCos(ang),
                    center.y() + ry * b.radiusFactor * radScale * qSin(ang) + floatY);

        const qreal bubbleScale = qMax(0.18, 1.0 - suck * 0.78);
        const qreal sizeW = (148.0 + 78.0 * b.hoverAnim) * bubbleScale;
        const qreal sizeH = (44.0 + 28.0 * b.hoverAnim) * bubbleScale;
        QRectF r(pos.x() - sizeW * 0.5, pos.y() - sizeH * 0.5, sizeW, sizeH);
        if (suck < 0.08) {
            if (r.left() < 8) r.moveLeft(8);
            if (r.right() > width() - 8) r.moveRight(width() - 8);
            if (r.top() < 8) r.moveTop(8);
            if (r.bottom() > height() - 8) r.moveBottom(height() - 8);
        }
        b.lastRect = r;
        if (suck > 0.92) return; // полностью внутри шара

        p.save();
        p.setOpacity(qBound(0.0, 1.0 - (suck > 0.65 ? (suck - 0.65) / 0.30 : 0.0), 1.0));

        // цвет капсулы зависит от её наполненности + изумрудное сияние «чистой» капсулы после вылета
        const qreal fillRatio = qBound(0.06, qSqrt(double(qMax<qint64>(0, b.bytes)) / double(maxBytes)), 1.0);
        const qreal blink = b.selected ? (0.72 + 0.28 * qSin(m_pulse * 2.2 + b.baseAngle * 3.0)) : 0.0;
        QColor baseCol;
        if (b.selected && m_cleanedGlow > 0.15) {
            baseCol = QColor(62, 232, 152); // чистая изумрудная капсула вылетает из шара!
        } else if (fillRatio >= 0.72) baseCol = QColor(255, 110, 125);       // много мусора — коралловый
        else if (fillRatio >= 0.40) baseCol = QColor(252, 205, 65);   // средне — янтарный
        else baseCol = QColor(96, 205, 255);                          // мало — голубой

        const int bgA = int((22 + 52 * b.selectAnim * blink) + 34 * b.hoverAnim);
        const QColor bgCol(baseCol.red(), baseCol.green(), baseCol.blue(), bgA);
        const QColor borderCol(baseCol.red(), baseCol.green(), baseCol.blue(), int(70 + 145 * b.selectAnim * blink + 55 * b.hoverAnim));

        if (b.selectAnim > 0.1 || b.hoverAnim > 0.1) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(baseCol.red(), baseCol.green(), baseCol.blue(), int(22 * b.selectAnim * blink + 24 * b.hoverAnim)));
            p.drawRoundedRect(r.adjusted(-4, -4, 4, 4), (sizeH + 8) * 0.5, (sizeH + 8) * 0.5);
        }

        p.setBrush(bgCol);
        p.setPen(QPen(borderCol, 1.4 + 0.8 * b.selectAnim));
        p.drawRoundedRect(r, sizeH * 0.5, sizeH * 0.5);

        // индикатор заполнения внутри капсулы
        if (b.bytes > 0) {
            QRectF fillR = r.adjusted(3, 3, -3, -3);
            fillR.setWidth(fillR.width() * fillRatio);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(baseCol.red(), baseCol.green(), baseCol.blue(), int(28 + 56 * b.selectAnim)));
            p.drawRoundedRect(fillR, fillR.height() * 0.5, fillR.height() * 0.5);
        }

        // текст с контрастом
        p.setPen(QColor(255, 255, 255, int(185 + 70 * b.selectAnim)));
        QFont f = p.font();
        f.setPixelSize(11);
        f.setBold(true);
        p.setFont(f);
        QRectF txtR = r.adjusted(14, 5, -14, b.hoverAnim > 0.25 ? -sizeH * 0.42 : -18);
        p.drawText(txtR, Qt::AlignLeft | Qt::AlignVCenter,
                   p.fontMetrics().elidedText(b.name, Qt::ElideRight, int(txtR.width())));

        f.setPixelSize(10);
        f.setBold(false);
        p.setFont(f);
        p.setPen(b.selectAnim > 0.5 ? QColor("#AEE7FF") : QColor(210, 225, 240, 180));
        QRectF szR = r.adjusted(14, 20, -14, -4);
        QString sub = fmtBytesShort(b.bytes) + (b.selected ? "  •  вкл" : "  •  выкл");
        if (b.hoverAnim > 0.35 && !b.desc.isEmpty()) {
            sub = fmtBytesShort(b.bytes) + " — " + p.fontMetrics().elidedText(b.desc, Qt::ElideRight, int(szR.width()) - 60);
        }
        p.drawText(szR, Qt::AlignLeft | Qt::AlignVCenter, sub);
        p.restore();
    };

    for (int i = 0; i < m_bubbles.size(); ++i) {
        if (i != m_hoveredBubble) drawBubble(i);
    }

    // центральный большой шар Stereo Clean «Глубокая очистка»
    const qreal breath = 0.5 + 0.5 * qSin(m_pulse);
    const qreal sc = 1.0 + 0.03 * breath + 0.05 * m_centerHover;
    QRectF orb(0, 0, cr.width() * sc, cr.height() * sc);
    orb.moveCenter(center);

    QRadialGradient halo(center, orb.width() * 0.78);
    halo.setColorAt(0.42, QColor(96, 205, 255, int(65 + 75 * breath + 60 * m_centerHover + (m_spinning ? 50 : 0))));
    halo.setColorAt(1.0, QColor(96, 205, 255, 0));
    p.setPen(Qt::NoPen);
    p.setBrush(halo);
    p.drawEllipse(center, orb.width() * 0.78, orb.height() * 0.78);

    QRadialGradient bg(orb.center() + QPointF(-orb.width() * 0.16, -orb.height() * 0.18), orb.width() * 0.75);
    bg.setColorAt(0.0, QColor(88, 175, 255, 240));
    bg.setColorAt(0.55, QColor(24, 68, 148, 245));
    bg.setColorAt(1.0, QColor(10, 22, 58, 252));
    p.setBrush(bg);
    p.setPen(QPen(QColor(150, 228, 255, int(170 + 70 * breath)), m_spinning ? 3.2 : 2.2));
    p.drawEllipse(orb);

    // дуга загрузки ОЗУ вокруг центрального шара
    QRectF arcR = orb.adjusted(7, 7, -7, -7);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(255, 255, 255, 36), 4.0, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(arcR, 0, 360 * 16);
    p.setPen(QPen(m_ramPct >= 80 ? QColor("#FF99A4") : QColor("#60CDFF"), 4.2, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(arcR, 90 * 16, -int((m_ramPct / 100.0) * 360.0 * 16));

    // крупная чистая иконка-надпись по центру круга Stereo Clean
    QFont f = p.font();
    f.setPixelSize(13);
    f.setBold(true);
    p.setFont(f);
    p.setPen(QColor("#AEE7FF"));
    p.drawText(QRectF(orb.left(), orb.center().y() - 56, orb.width(), 24), Qt::AlignCenter, "STEREO CLEAN");

    // минималистичный круглый символ очистки
    QRectF glyphR(orb.center().x() - 18, orb.center().y() - 26, 36, 36);
    p.setBrush(QColor(96, 205, 255, 36));
    p.setPen(QPen(QColor(175, 234, 255, 210), 2.0));
    p.drawEllipse(glyphR);
    p.setPen(QPen(Qt::white, 2.2, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(glyphR.adjusted(7, 7, -7, -7), 40 * 16, 260 * 16);

    f.setPixelSize(15);
    f.setBold(true);
    p.setFont(f);
    p.setPen(Qt::white);
    p.drawText(QRectF(orb.left(), orb.center().y() + 18, orb.width(), 24), Qt::AlignCenter,
               m_spinning ? "Очистка…" : "Глубокая очистка");

    f.setPixelSize(11);
    f.setBold(false);
    p.setFont(f);
    p.setPen(QColor(215, 238, 255, 215));
    p.drawText(QRectF(orb.left(), orb.center().y() + 44, orb.width(), 22), Qt::AlignCenter,
               QString("ОЗУ %1% • %2/%3 ГБ").arg(m_ramPct).arg(m_ramUsedGb, 0, 'f', 1).arg(m_ramTotalGb, 0, 'f', 1));

    // hovered капсула поверх всех остальных
    if (m_hoveredBubble >= 0 && m_hoveredBubble < m_bubbles.size()) {
        drawBubble(m_hoveredBubble);
    }
}
