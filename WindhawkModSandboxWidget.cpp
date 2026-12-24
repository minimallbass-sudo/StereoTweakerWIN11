#include "WindhawkModSandboxWidget.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPainter>
#include <QPainterPath>
#include <QLinearGradient>
#include <QRadialGradient>
#include <QDesktopServices>
#include <QUrl>
#include <QTime>
#include <QDialog>
#include <QMovie>
#include <QBuffer>
#include <QGuiApplication>
#include <QScreen>
#include <cmath>

// ============================================================
// WindhawkModSandboxCanvas — анимированная живая песочница
// ============================================================
WindhawkModSandboxCanvas::WindhawkModSandboxCanvas(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(162);
    setMaximumHeight(186);
    setCursor(Qt::PointingHandCursor);
    setToolTip("Нажмите, чтобы проиграть анимацию открытия/применения мода");

    m_animTimer = new QTimer(this);
    m_animTimer->setInterval(33); // ~30 FPS — плавно и почти 0% CPU
    connect(m_animTimer, &QTimer::timeout, this, [this]() {
        m_phase += 0.065;
        if (m_phase > 628.318) m_phase = 0.0;
        if (m_openProgress < 1.0) {
            m_openProgress = qMin(1.0, m_openProgress + 0.075);
        }
        m_hoverIdx = 2.5 + std::sin(m_phase * 0.85) * 2.1;
        update();
    });
}

void WindhawkModSandboxCanvas::updateTimerState() {
    if (m_animating && isVisible()) {
        if (!m_animTimer->isActive()) m_animTimer->start();
    } else {
        m_animTimer->stop();
    }
}

void WindhawkModSandboxCanvas::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    updateTimerState();
}

void WindhawkModSandboxCanvas::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    m_animTimer->stop();
}

void WindhawkModSandboxCanvas::setAnimating(bool on) {
    m_animating = on;
    updateTimerState();
    update();
}

void WindhawkModSandboxCanvas::triggerReplay() {
    m_openProgress = 0.08;
    update();
}

void WindhawkModSandboxCanvas::mousePressEvent(QMouseEvent*) {
    triggerReplay();
}

void WindhawkModSandboxCanvas::updateState(const QString& modId,
                                           const QString& title,
                                           const QString& description,
                                           const QString& targetProc,
                                           bool enabled,
                                           int wallpaperIdx,
                                           const QHash<QString, QString>& values) {
    bool changed = (m_modId != modId.toLower()) || (m_values != values) || (m_enabled != enabled);
    m_modId = modId.toLower();
    m_title = title;
    m_description = description;
    m_targetProc = targetProc;
    m_enabled = enabled;
    m_wallpaperIdx = wallpaperIdx;
    m_values = values;
    if (changed) m_openProgress = 0.25;
    update();
}

void WindhawkModSandboxCanvas::drawWallpaper(QPainter& p, const QRectF& r) {
    qreal drift = std::sin(m_phase * 0.35) * 18.0;
    if (m_wallpaperIdx == 1) {
        QLinearGradient bg(r.topLeft(), r.bottomRight());
        bg.setColorAt(0.0, QColor("#0E2244"));
        bg.setColorAt(0.5, QColor("#1B4C89"));
        bg.setColorAt(1.0, QColor("#0A192F"));
        p.fillRect(r, bg);
        QRadialGradient bloom(r.center() + QPointF(drift, 12), r.width() * 0.44);
        bloom.setColorAt(0.0, QColor(96, 205, 255, 138));
        bloom.setColorAt(0.5, QColor(45, 120, 235, 68));
        bloom.setColorAt(1.0, QColor(15, 35, 70, 0));
        p.fillRect(r, bloom);
    } else if (m_wallpaperIdx == 2) {
        QLinearGradient bg(r.topLeft(), r.bottomRight());
        bg.setColorAt(0.0, QColor("#3B1C5A"));
        bg.setColorAt(0.48, QColor("#1E6091"));
        bg.setColorAt(1.0, QColor("#168AAD"));
        p.fillRect(r, bg);
        QRadialGradient orb1(r.left() + r.width() * 0.25 + drift * 0.8, r.top() + r.height() * 0.35, 92);
        orb1.setColorAt(0.0, QColor(255, 110, 199, 140));
        orb1.setColorAt(1.0, QColor(255, 110, 199, 0));
        p.fillRect(r, orb1);
        QRadialGradient orb2(r.left() + r.width() * 0.78 - drift * 0.6, r.top() + r.height() * 0.65, 96);
        orb2.setColorAt(0.0, QColor(72, 219, 251, 128));
        orb2.setColorAt(1.0, QColor(72, 219, 251, 0));
        p.fillRect(r, orb2);
    } else if (m_wallpaperIdx == 3) {
        QLinearGradient bg(r.topLeft(), r.bottomRight());
        bg.setColorAt(0.0, QColor("#DCE8F8"));
        bg.setColorAt(0.5, QColor("#C6DDF5"));
        bg.setColorAt(1.0, QColor("#E4ECF7"));
        p.fillRect(r, bg);
    } else {
        QLinearGradient bg(r.topLeft(), r.bottomRight());
        bg.setColorAt(0.0, QColor("#111622"));
        bg.setColorAt(0.6, QColor("#172033"));
        bg.setColorAt(1.0, QColor("#0F172A"));
        p.fillRect(r, bg);
        QRadialGradient glow(r.center() + QPointF(drift, 0), r.width() * 0.45);
        glow.setColorAt(0.0, QColor(96, 205, 255, 50));
        glow.setColorAt(1.0, QColor(0, 0, 0, 0));
        p.fillRect(r, glow);
    }
}

void WindhawkModSandboxCanvas::drawStartMenuPreview(QPainter& p, const QRectF& r) {
    QString theme = m_values.value("theme").toLower();
    QString sizePreset = m_values.value("sizePreset").toLower();
    QString align = m_values.value("alignment").toLower();

    bool isTranslucent = theme.contains("translucent") || theme.contains("glass") || theme.contains("fluid") ||
                         theme.contains("frosty") || theme.contains("tinted") || theme.contains("tahoe") ||
                         theme.contains("micaui") || theme.contains("clear");
    bool noRec = theme.contains("norecommended");
    bool sideBySide = theme.contains("sidebyside");
    bool onlySearch = theme.contains("onlysearch");
    bool win10 = theme.contains("windows10") || theme.contains("metro10");
    bool borderless = theme.contains("borderless");

    QColor panelFill = QColor(32, 34, 42, 232);
    QColor borderCol = QColor(255, 255, 255, 48);
    if (!m_enabled) {
        panelFill = QColor(32, 34, 42, 240);
    } else if (theme.contains("rosepine")) {
        panelFill = QColor(35, 33, 54, 222);
        borderCol = QColor(235, 111, 146, 165);
    } else if (theme.contains("everblush")) {
        panelFill = QColor(24, 30, 35, 225);
        borderCol = QColor(140, 200, 150, 145);
    } else if (theme.contains("tinted")) {
        panelFill = QColor(24, 52, 82, 165);
        borderCol = QColor(120, 210, 255, 155);
    } else if (isTranslucent) {
        panelFill = QColor(26, 32, 46, 128);
        borderCol = QColor(255, 255, 255, 105);
    }

    qreal menuW = sideBySide ? 254 : (onlySearch ? 196 : 206);
    qreal menuH = onlySearch ? 56 : 124;
    if (sizePreset.contains("широк") || sizePreset.contains("wide")) menuW += 28;
    if (sizePreset.contains("компакт") || sizePreset.contains("compact")) { menuW -= 18; menuH -= 12; }

    // Плавный выезд меню снизу (easeOutCubic)
    qreal inv = 1.0 - m_openProgress;
    qreal eased = 1.0 - inv * inv * inv;
    qreal slideY = (1.0 - eased) * 28.0 + std::sin(m_phase * 0.9) * 1.4;

    p.save();
    p.setOpacity(qBound(0.2, eased, 1.0));
    QRectF menuRect(r.center().x() - menuW / 2.0, r.bottom() - menuH - 18 + slideY, menuW, menuH);
    p.setBrush(panelFill);
    p.setPen(borderless ? Qt::NoPen : QPen(borderCol, 1.25));
    qreal corner = win10 ? 2 : 9;
    p.drawRoundedRect(menuRect, corner, corner);

    // Анимированный блик стекла при прозрачных темах
    if (isTranslucent && m_enabled) {
        qreal sx = menuRect.left() + (std::fmod(m_phase * 28.0, menuRect.width() + 80.0)) - 40.0;
        QLinearGradient shimmer(sx - 30, menuRect.top(), sx + 30, menuRect.bottom());
        shimmer.setColorAt(0.0, QColor(255, 255, 255, 0));
        shimmer.setColorAt(0.5, QColor(255, 255, 255, 24));
        shimmer.setColorAt(1.0, QColor(255, 255, 255, 0));
        p.save();
        QPainterPath mp;
        mp.addRoundedRect(menuRect, corner, corner);
        p.setClipPath(mp);
        p.fillRect(menuRect, shimmer);
        p.restore();
    }

    // Строка поиска
    QRectF searchRect(menuRect.left() + 10, menuRect.top() + 8, menuRect.width() - 20, 15);
    p.setBrush(QColor(255, 255, 255, isTranslucent ? 34 : 22));
    p.setPen(QPen(QColor(96, 205, 255, 115), 0.9));
    p.drawRoundedRect(searchRect, 7, 7);
    p.setPen(QColor(255, 255, 255, 180));
    p.setFont(QFont("Segoe UI", 7));
    QString cursorGlyph = (static_cast<int>(m_phase * 1.4) % 2 == 0) ? "|" : "";
    p.drawText(searchRect.adjusted(8, 0, -4, 0), Qt::AlignVCenter | Qt::AlignLeft, "Поиск приложений " + cursorGlyph);

    if (!onlySearch) {
        int cols = win10 ? 4 : (sideBySide ? 4 : 5);
        int rows = noRec ? 3 : 2;
        qreal startX = menuRect.left() + 14;
        qreal startY = menuRect.top() + 30;
        qreal areaW = sideBySide ? (menuRect.width() * 0.52) : (menuRect.width() - 28);
        qreal cellW = areaW / cols;
        const QColor palette[] = {
            QColor("#60CDFF"), QColor("#6CCB5F"), QColor("#FCE100"),
            QColor("#FF9F43"), QColor("#B4A0FF"), QColor("#FF6E7D")
        };
        int activeIdx = static_cast<int>(std::fmod(m_phase * 1.1, rows * cols));
        for (int ry = 0; ry < rows; ++ry) {
            for (int cx = 0; cx < cols; ++cx) {
                int idx = ry * cols + cx;
                qreal bump = (m_enabled && idx == activeIdx) ? -2.0 : 0.0;
                QRectF tile(startX + cx * cellW + 4, startY + ry * 22 + bump, cellW - 8, 13.5);
                QColor tc = palette[idx % 6];
                if (m_enabled && idx == activeIdx) tc = tc.lighter(120);
                p.setBrush(tc);
                p.setPen(Qt::NoPen);
                p.drawRoundedRect(tile, win10 ? 1 : 3, win10 ? 1 : 3);
            }
        }

        if (!noRec && m_enabled) {
            if (sideBySide) {
                qreal rx = menuRect.left() + menuRect.width() * 0.58;
                p.setPen(QColor(255, 255, 255, 140));
                p.setFont(QFont("Segoe UI", 6.5, QFont::Bold));
                p.drawText(QRectF(rx, startY - 2, 82, 12), "Рекомендуем");
                for (int i = 0; i < 3; ++i) {
                    p.setBrush(QColor(255, 255, 255, 36));
                    p.setPen(Qt::NoPen);
                    p.drawRoundedRect(QRectF(rx, startY + 12 + i * 16, menuRect.right() - rx - 10, 11), 3, 3);
                }
            } else {
                qreal ry = startY + 48;
                p.setPen(QColor(255, 255, 255, 140));
                p.setFont(QFont("Segoe UI", 6.5, QFont::Bold));
                p.drawText(QRectF(startX, ry, 90, 10), "Рекомендуем");
                p.setBrush(QColor(255, 255, 255, 34));
                p.setPen(Qt::NoPen);
                p.drawRoundedRect(QRectF(startX, ry + 12, menuRect.width() - 28, 9), 3, 3);
            }
        }

        qreal barY = menuRect.bottom() - 18;
        p.setBrush(QColor(0, 0, 0, isTranslucent ? 55 : 85));
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(QRectF(menuRect.left() + 1, barY, menuRect.width() - 2, 17), 4, 4);

        qreal btnX = menuRect.right() - 48;
        if (align.contains("лев") || align.contains("left")) btnX = menuRect.left() + 10;
        else if (align.contains("центр") || align.contains("center")) btnX = menuRect.center().x() - 19;
        for (int b = 0; b < 3; ++b) {
            p.setBrush(QColor(255, 255, 255, 155));
            p.drawEllipse(QPointF(btnX + b * 14 + 5, barY + 8.5), 3.3, 3.3);
        }
    }
    p.restore();

    // Панель задач внизу
    p.setBrush(QColor(20, 24, 34, 200));
    p.setPen(Qt::NoPen);
    p.drawRect(QRectF(r.left(), r.bottom() - 14, r.width(), 14));
    for (int i = 0; i < 6; ++i) {
        p.setBrush(i == 0 ? QColor("#60CDFF") : QColor(255, 255, 255, 145));
        p.drawRoundedRect(QRectF(r.center().x() - 36 + i * 13, r.bottom() - 10, 7, 6), 1.5, 1.5);
    }

    QString activeTheme = m_values.value("theme");
    p.setPen(QColor("#A5E8FF"));
    p.setFont(QFont("Segoe UI", 7.5, QFont::Bold));
    p.drawText(r.adjusted(10, 6, -10, -4), Qt::AlignTop | Qt::AlignLeft,
               activeTheme.isEmpty() ? "Меню «Пуск» • Живая анимация" : QString("Тема: %1").arg(activeTheme));
}

void WindhawkModSandboxCanvas::drawTaskbarPreview(QPainter& p, const QRectF& r) {
    QString theme = m_values.value("theme").toLower();
    QString desktopStyle = m_values.value("desktopStyle").toLower();
    bool isDock = theme.contains("dock");
    bool isRounded = theme.contains("round");
    bool isClear = theme.contains("translucent") || desktopStyle.contains("clear") || desktopStyle.contains("прозрач");
    bool isBlur = desktopStyle.contains("blur") || desktopStyle.contains("размыт") || desktopStyle.contains("acrylic") || desktopStyle.contains("акрил");
    bool leftStart = (m_values.value("startMenuOnTheLeft") == "1" || m_modId.contains("start-button-position")) && m_enabled;
    bool showSysInfo = m_modId.contains("system-info");
    bool showClock = m_modId.contains("clock");
    bool showSep = m_modId.contains("separator");
    bool elastic = m_modId.contains("elastic");
    bool hasDockAnim = m_modId.contains("dock-animation");

    int maxScale = m_values.value("maxScale", hasDockAnim ? "135" : "118").toInt();
    maxScale = qBound(100, maxScale, 190);

    QColor startCol("#60CDFF");
    int hue = m_values.value("hue", "0").toInt();
    QString colName = m_values.value("color").toLower();
    if (colName == "red") startCol = QColor("#FF6E7D");
    else if (colName == "orange") startCol = QColor("#FF9F43");
    else if (colName == "yellow") startCol = QColor("#FCE100");
    else if (colName == "green") startCol = QColor("#6CCB5F");
    else if (colName == "purple") startCol = QColor("#B4A0FF");
    else if (colName == "blue") startCol = QColor("#54A0FF");
    else if (hue > 0) startCol = QColor::fromHsv(hue % 360, 195, 255);
    else if (m_modId.contains("colorizer") && m_enabled) {
        startCol = QColor::fromHsv(static_cast<int>(std::fmod(m_phase * 25.0, 360.0)), 195, 255);
    }

    // Небольшая карточка-окно на фоне для демонстрации прозрачности
    QRectF demoWin(r.center().x() - 120, r.top() + 34, 240, 68);
    p.setBrush(QColor(255, 255, 255, 20));
    p.setPen(QPen(QColor(255, 255, 255, 36), 1.0));
    p.drawRoundedRect(demoWin, 8, 8);
    p.setPen(QColor(255, 255, 255, 160));
    p.setFont(QFont("Segoe UI", 7.2));
    p.drawText(demoWin.adjusted(10, 8, -10, -8), Qt::AlignLeft | Qt::AlignTop,
               m_enabled ? "Рабочий стол • Мод применён к панели задач" : "Рабочий стол • Стандартная панель задач");
    p.setPen(QColor(255, 255, 255, 95));
    p.drawText(demoWin.adjusted(10, 26, -10, -8), Qt::AlignLeft | Qt::AlignTop,
               "Наведите взгляд на нижнюю панель — идёт живая анимация.");

    QRectF barRect(r.left(), r.bottom() - 44, r.width(), 44);
    qreal rad = 0;
    if (isDock && m_enabled) {
        barRect = QRectF(r.center().x() - 132, r.bottom() - 48, 264, 38);
        rad = 13;
    } else if (isRounded && m_enabled) {
        barRect = QRectF(r.left() + 14, r.bottom() - 46, r.width() - 28, 36);
        rad = 11;
    }

    QColor barFill = QColor(24, 28, 38, 228);
    if (m_enabled && isClear) barFill = QColor(24, 28, 38, 65);
    else if (m_enabled && isBlur) barFill = QColor(28, 34, 48, 138);

    p.setBrush(barFill);
    p.setPen(QPen(QColor(255, 255, 255, isClear ? 52 : 76), 1.0));
    p.drawRoundedRect(barRect, rad, rad);

    const int iconCount = 6;
    qreal spacing = 30;
    qreal startX = leftStart ? (barRect.left() + 20) : (barRect.center().x() - ((iconCount - 1) * spacing) / 2.0);
    qreal cy = barRect.center().y();
    const QColor iconCols[] = {startCol, QColor("#E2E8F0"), QColor("#FCD116"), QColor("#6CCB5F"), QColor("#B4A0FF"), QColor("#FF9F43")};

    for (int i = 0; i < iconCount; ++i) {
        qreal dist = std::abs(static_cast<qreal>(i) - m_hoverIdx);
        qreal boost = m_enabled ? qMax(0.0, 1.0 - dist / 1.8) : 0.0;
        qreal factor = 1.0 + boost * ((maxScale - 100.0) / 100.0);
        qreal sz = 18.0 * factor;
        qreal ix = startX + i * spacing;
        qreal lift = boost * (hasDockAnim ? 9.0 : 3.5);
        QRectF ir(ix - sz / 2.0, cy - sz / 2.0 - lift, sz, sz);
        p.setBrush(iconCols[i]);
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(ir, 4.5, 4.5);

        if (showSep && i == 2 && m_enabled) {
            p.setPen(QPen(QColor(255, 255, 255, 140), 1.5));
            p.drawLine(QPointF(ix + spacing * 0.5, barRect.top() + 8), QPointF(ix + spacing * 0.5, barRect.bottom() - 8));
        }

        if (i == 2) {
            p.setBrush(QColor("#60CDFF"));
            p.setPen(Qt::NoPen);
            qreal pulse = (elastic && m_enabled) ? (std::sin(m_phase * 2.2) * 5.0 + 18.0) : 10.0;
            p.drawRoundedRect(QRectF(ix - pulse / 2.0, barRect.bottom() - 5, pulse, 3), 1.5, 1.5);
        }
    }

    if (showSysInfo && m_enabled && !isDock) {
        int cpu = 14 + static_cast<int>(std::abs(std::sin(m_phase * 0.55)) * 12.0);
        p.setBrush(QColor(255, 255, 255, 24));
        p.setPen(QPen(QColor(96, 205, 255, 100), 0.8));
        QRectF infoRect(barRect.right() - 168, barRect.top() + 7, 88, barRect.height() - 14);
        p.drawRoundedRect(infoRect, 5, 5);
        p.setPen(QColor("#E8EEF7"));
        p.setFont(QFont("Segoe UI", 6.5, QFont::Bold));
        p.drawText(infoRect, Qt::AlignCenter, QString("CPU %1%  RAM 44%").arg(cpu));
    }

    if (!isDock) {
        bool showSec = m_values.value("ShowSeconds") == "1" || (showClock && m_values.value("TopLine").contains("time"));
        QString timeStr = QTime::currentTime().toString(showSec ? "HH:mm:ss" : "HH:mm");
        QString top = showClock && m_enabled ? (showSec ? timeStr : "21.12 / " + timeStr) : timeStr;
        p.setPen(QColor(255, 255, 255, 232));
        p.setFont(QFont("Segoe UI", 7.2, QFont::Bold));
        p.drawText(QRectF(barRect.right() - 80, barRect.top() + 4, 72, barRect.height() - 8),
                   Qt::AlignVCenter | Qt::AlignRight, top);
    }

    QStringList badges;
    if (!m_values.value("theme").isEmpty()) badges << ("Тема: " + m_values.value("theme"));
    if (hasDockAnim) badges << QString("Масштаб: %1%").arg(maxScale);
    if (!m_values.value("desktopStyle").isEmpty()) badges << m_values.value("desktopStyle");
    p.setPen(QColor("#A5E8FF"));
    p.setFont(QFont("Segoe UI", 7.5, QFont::Bold));
    p.drawText(r.adjusted(10, 8, -10, -4), Qt::AlignTop | Qt::AlignLeft,
               badges.isEmpty() ? QString("Панель задач • %1").arg(m_enabled ? "Живая анимация" : "Стандартная") : badges.join("  •  "));
}

void WindhawkModSandboxCanvas::drawWindowStylerPreview(QPainter& p, const QRectF& r, const QString& kind) {
    QString theme = m_values.value("theme");
    bool isGlass = theme.toLower().contains("glass") || theme.toLower().contains("translucent") || theme.toLower().contains("acrylic");
    qreal inv = 1.0 - m_openProgress;
    qreal eased = 1.0 - inv * inv * inv;
    qreal shiftX = (1.0 - eased) * 26.0;

    p.save();
    p.setOpacity(qBound(0.25, eased, 1.0));
    QRectF card(r.center().x() - 132 + shiftX, r.center().y() - 52, 264, 104);
    p.setBrush(QColor(28, 32, 42, (m_enabled && isGlass) ? 132 : 228));
    p.setPen(QPen(m_enabled ? QColor(96, 205, 255, 175) : QColor(255, 255, 255, 55), 1.25));
    p.drawRoundedRect(card, 10, 10);

    p.setPen(QColor("#FFFFFF"));
    p.setFont(QFont("Segoe UI", 8.5, QFont::Bold));
    p.drawText(card.adjusted(12, 10, -12, -10), Qt::AlignTop | Qt::AlignLeft, kind);

    int activeRow = static_cast<int>(std::fmod(m_phase * 0.9, 3.0));
    for (int i = 0; i < 3; ++i) {
        QRectF row(card.left() + 12, card.top() + 34 + i * 19, card.width() - 24, 14);
        bool hi = m_enabled && (i == activeRow);
        p.setBrush(hi ? QColor(96, 205, 255, 52) : QColor(255, 255, 255, 22));
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(row, 4, 4);
    }

    p.setPen(QColor("#A5E8FF"));
    p.setFont(QFont("Segoe UI", 7.2));
    p.drawText(card.adjusted(12, 10, -12, -8), Qt::AlignBottom | Qt::AlignLeft,
               theme.isEmpty() ? QString("Статус: %1").arg(m_enabled ? "Включён" : "Выключен")
                               : QString("Тема: %1").arg(theme));
    p.restore();
}

void WindhawkModSandboxCanvas::drawGenericCardPreview(QPainter& p, const QRectF& r) {
    QRectF card(r.center().x() - 165, r.center().y() - 52, 330, 104);
    p.setBrush(QColor(20, 27, 40, 212));
    p.setPen(QPen(m_enabled ? QColor(108, 203, 95, 195) : QColor(255, 255, 255, 65), 1.3));
    p.drawRoundedRect(card, 11, 11);

    // Пульсирующий индикатор работы мода
    QPointF dotCenter(card.left() + 20, card.top() + 22);
    if (m_enabled) {
        qreal pulseR = 6.0 + (std::sin(m_phase * 2.1) * 0.5 + 0.5) * 6.5;
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(108, 203, 95, static_cast<int>(85.0 * (1.0 - (pulseR - 6.0) / 8.0))));
        p.drawEllipse(dotCenter, pulseR, pulseR);
        p.setBrush(QColor("#6CCB5F"));
        p.drawEllipse(dotCenter, 4.0, 4.0);
    } else {
        p.setPen(QPen(QColor(255, 255, 255, 130), 1.4));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(dotCenter, 4.0, 4.0);
    }

    p.setPen(m_enabled ? QColor("#8AE07E") : QColor(255, 255, 255, 165));
    p.setFont(QFont("Segoe UI", 8.2, QFont::Bold));
    p.drawText(card.adjusted(32, 13, -12, -10), Qt::AlignTop | Qt::AlignLeft,
               m_enabled ? "МОД АКТИВЕН В WINDHAWK" : "МОД ВЫКЛЮЧЕН");

    p.setPen(QColor("#FFFFFF"));
    p.setFont(QFont("Segoe UI", 9.0, QFont::Bold));
    p.drawText(card.adjusted(14, 33, -14, -30), Qt::AlignTop | Qt::AlignLeft, m_title);

    p.setPen(QColor(255, 255, 255, 175));
    p.setFont(QFont("Segoe UI", 7.6));
    QString desc = m_description.trimmed();
    if (desc.size() > 110) desc = desc.left(107) + "…";
    if (desc.isEmpty()) desc = "Откройте вкладку «Скриншоты» сверху или «Описание (Readme)», чтобы увидеть реальный вид мода.";
    p.drawText(card.adjusted(14, 52, -14, -22), Qt::AlignTop | Qt::AlignLeft | Qt::TextWordWrap, desc);

    p.setPen(QColor("#60CDFF"));
    p.setFont(QFont("Segoe UI", 7.2));
    p.drawText(card.adjusted(14, 10, -14, -8), Qt::AlignBottom | Qt::AlignLeft,
               QString("Процесс: %1").arg(m_targetProc.isEmpty() ? "Windhawk Engine" : m_targetProc));
}

void WindhawkModSandboxCanvas::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QRectF r = rect().adjusted(1, 1, -1, -1);

    QPainterPath clip;
    clip.addRoundedRect(r, 9, 9);
    p.setClipPath(clip);
    drawWallpaper(p, r);

    if (m_modId.contains("start-menu") || m_modId.contains("startmenu")) {
        drawStartMenuPreview(p, r);
    } else if (m_modId.contains("taskbar") || m_modId.contains("dock")) {
        drawTaskbarPreview(p, r);
    } else if (m_modId.contains("notification-center")) {
        drawWindowStylerPreview(p, r, "Центр уведомлений Windows 11");
    } else if (m_modId.contains("explorer")) {
        drawWindowStylerPreview(p, r, "Проводник Windows 11");
    } else if (m_modId.contains("settings-styler")) {
        drawWindowStylerPreview(p, r, "Параметры Windows 11");
    } else if (m_modId.contains("context-menu")) {
        drawWindowStylerPreview(p, r, "Контекстное меню Windows 11");
    } else {
        drawGenericCardPreview(p, r);
    }

    p.setClipping(false);
    p.setPen(QPen(QColor(96, 205, 255, 78), 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(r, 9, 9);
}

// ============================================================
// WindhawkScreenshotStage — карусель реальных скриншотов мода
// ============================================================
WindhawkScreenshotStage::WindhawkScreenshotStage(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(162);
    setMaximumHeight(186);
    setCursor(Qt::PointingHandCursor);
    setToolTip("Нажмите на скриншот, чтобы открыть оригинал в браузере");
}

void WindhawkScreenshotStage::syncInlineMovie() {
    if (m_inlineMovie) {
        m_inlineMovie->stop();
        m_inlineMovie->deleteLater();
        m_inlineMovie = nullptr;
    }
    if (m_inlineBuf) {
        m_inlineBuf->close();
        m_inlineBuf->deleteLater();
        m_inlineBuf = nullptr;
    }
    if (m_shots.isEmpty() || m_index < 0 || m_index >= m_shots.size()) return;
    const auto& shot = m_shots[m_index];
    const bool isAnim = shot.url.contains(".gif", Qt::CaseInsensitive) ||
                        shot.url.contains(".webp", Qt::CaseInsensitive) ||
                        shot.rawBytes.startsWith("GIF87a") || shot.rawBytes.startsWith("GIF89a");
    if (!isAnim || shot.rawBytes.isEmpty()) return;

    m_inlineBuf = new QBuffer(this);
    m_inlineBuf->setData(shot.rawBytes);
    m_inlineBuf->open(QIODevice::ReadOnly);
    m_inlineMovie = new QMovie(m_inlineBuf, QByteArray(), this);
    if (m_inlineMovie->isValid() && m_inlineMovie->frameCount() != 1) {
        connect(m_inlineMovie, &QMovie::frameChanged, this, [this](int) { update(); });
        m_inlineMovie->start();
    } else {
        m_inlineMovie->deleteLater();
        m_inlineMovie = nullptr;
        m_inlineBuf->close();
        m_inlineBuf->deleteLater();
        m_inlineBuf = nullptr;
    }
}

void WindhawkScreenshotStage::setScreenshots(const QVector<SandboxScreenshot>& shots) {
    m_shots = shots;
    m_index = 0;
    syncInlineMovie();
    emit countChanged(m_shots.size());
    update();
}

void WindhawkScreenshotStage::addOrUpdateScreenshot(const QString& url, const QImage& img, const QByteArray& rawBytes) {
    if (img.isNull()) return;
    for (int i = 0; i < m_shots.size(); ++i) {
        if (m_shots[i].url == url) {
            m_shots[i].image = img;
            if (!rawBytes.isEmpty()) m_shots[i].rawBytes = rawBytes;
            if (i == m_index) syncInlineMovie();
            update();
            return;
        }
    }
    m_shots.append({url, img, rawBytes});
    if (m_shots.size() == 1) syncInlineMovie();
    emit countChanged(m_shots.size());
    update();
}

void WindhawkScreenshotStage::setStatusMessage(const QString& msg) {
    m_statusMsg = msg;
    update();
}

void WindhawkScreenshotStage::step(int delta) {
    if (m_shots.isEmpty()) return;
    m_index = (m_index + delta + m_shots.size()) % m_shots.size();
    syncInlineMovie();
    update();
}

QString WindhawkScreenshotStage::currentUrl() const {
    if (m_index < 0 || m_index >= m_shots.size()) return QString();
    return m_shots[m_index].url;
}

void WindhawkScreenshotStage::openFullscreenViewer() {
    if (m_shots.isEmpty() || m_index < 0 || m_index >= m_shots.size()) return;
    const auto& shot = m_shots[m_index];
    QDialog dlg(this);
    dlg.setWindowTitle("Просмотр скриншота — " + QUrl(shot.url).fileName());
    dlg.setStyleSheet("QDialog{background:#090E1A;color:#FFFFFF;}QPushButton{background:rgba(96,205,255,0.18);color:#EAF6FF;border:1px solid rgba(96,205,255,0.42);border-radius:7px;padding:6px 14px;font-weight:600;}QPushButton:hover{background:rgba(96,205,255,0.34);}");
    QRect screenGeo = QGuiApplication::primaryScreen() ? QGuiApplication::primaryScreen()->availableGeometry() : QRect(0, 0, 1280, 720);
    dlg.resize(qMin(1180, int(screenGeo.width() * 0.86)), qMin(820, int(screenGeo.height() * 0.86)));

    auto* vl = new QVBoxLayout(&dlg);
    vl->setContentsMargins(14, 14, 14, 14);
    vl->setSpacing(10);

    auto* viewer = new QLabel(&dlg);
    viewer->setAlignment(Qt::AlignCenter);
    viewer->setStyleSheet("background:#050811;border:1px solid rgba(96,205,255,0.22);border-radius:10px;");

    const bool isGif = shot.url.contains(".gif", Qt::CaseInsensitive) ||
                       shot.rawBytes.startsWith("GIF87a") || shot.rawBytes.startsWith("GIF89a");
    QBuffer* buf = nullptr;
    QMovie* movie = nullptr;
    if (isGif && !shot.rawBytes.isEmpty()) {
        buf = new QBuffer(&dlg);
        buf->setData(shot.rawBytes);
        buf->open(QIODevice::ReadOnly);
        movie = new QMovie(buf, "gif", &dlg);
        if (movie->isValid()) {
            viewer->setMovie(movie);
            movie->start();
        }
    }
    if (!movie || !movie->isValid()) {
        QSize targetSz(dlg.width() - 40, dlg.height() - 90);
        viewer->setPixmap(QPixmap::fromImage(shot.image).scaled(targetSz, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
    vl->addWidget(viewer, 1);

    auto* bot = new QHBoxLayout();
    auto* urlBtn = new QPushButton("↗ Открыть оригинал в браузере", &dlg);
    auto* closeBtn = new QPushButton("Закрыть", &dlg);
    connect(urlBtn, &QPushButton::clicked, &dlg, [u = shot.url](){ QDesktopServices::openUrl(QUrl(u)); });
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    bot->addWidget(urlBtn);
    bot->addStretch();
    bot->addWidget(closeBtn);
    vl->addLayout(bot);
    dlg.exec();
}

void WindhawkScreenshotStage::mousePressEvent(QMouseEvent*) {
    if (!m_shots.isEmpty()) {
        openFullscreenViewer();
        emit fullscreenRequested();
    }
}

void WindhawkScreenshotStage::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    QRectF r = rect().adjusted(1, 1, -1, -1);

    QPainterPath clip;
    clip.addRoundedRect(r, 9, 9);
    p.setClipPath(clip);
    p.fillRect(r, QColor(12, 16, 24, 235));

    if (m_shots.isEmpty() || m_index < 0 || m_index >= m_shots.size()) {
        p.setPen(QColor(255, 255, 255, 160));
        p.setFont(QFont("Segoe UI", 9.0));
        QString text = m_statusMsg.isEmpty() ? "В описании этого мода скриншоты не найдены.\nИспользуйте вкладку «Анимация»." : m_statusMsg;
        p.drawText(r.adjusted(14, 14, -14, -14), Qt::AlignCenter | Qt::TextWordWrap, text);
    } else {
        QImage frameImg;
        bool animPlaying = false;
        if (m_inlineMovie && m_inlineMovie->state() == QMovie::Running) {
            frameImg = m_inlineMovie->currentImage();
            animPlaying = !frameImg.isNull();
        }
        const QImage& img = animPlaying ? frameImg : m_shots[m_index].image;
        const QSizeF boxSz(qMax(1.0, r.width() - 12.0), qMax(1.0, r.height() - 16.0));
        QSizeF scaled = QSizeF(img.size()).scaled(boxSz, Qt::KeepAspectRatio);
        QRectF dst(r.center().x() - scaled.width() / 2.0,
                   r.center().y() - scaled.height() / 2.0,
                   scaled.width(), scaled.height());
        p.drawImage(dst, img);
        if (animPlaying) {
            QRectF badge(r.right() - 42, r.top() + 6, 34, 17);
            p.setBrush(QColor(12, 18, 30, 200));
            p.setPen(QColor(96, 205, 255, 180));
            p.drawRoundedRect(badge, 5, 5);
            p.setPen(QColor("#60CDFF"));
            p.setFont(QFont("Segoe UI", 7.5, QFont::Bold));
            p.drawText(badge, Qt::AlignCenter, "GIF");
        }

        // Индикаторы-точки внизу при нескольких скриншотах
        if (m_shots.size() > 1) {
            int maxDots = qMin(m_shots.size(), 12);
            qreal totalW = maxDots * 10.0;
            qreal sx = r.center().x() - totalW / 2.0 + 5.0;
            for (int i = 0; i < maxDots; ++i) {
                bool active = (i == (m_index % maxDots));
                p.setBrush(active ? QColor("#60CDFF") : QColor(255, 255, 255, 110));
                p.setPen(Qt::NoPen);
                p.drawEllipse(QPointF(sx + i * 10.0, r.bottom() - 8.0), active ? 3.2 : 2.3, active ? 3.2 : 2.3);
            }
        }
    }

    p.setClipping(false);
    p.setPen(QPen(QColor(96, 205, 255, 78), 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(r, 9, 9);
}

// ============================================================
// WindhawkModSandboxWidget — общий контейнер с переключателем режимов
// ============================================================
WindhawkModSandboxWidget::WindhawkModSandboxWidget(QWidget* parent) : QFrame(parent) {
    setObjectName("WhSandboxBox");
    setStyleSheet(
        "QFrame#WhSandboxBox { background-color: rgba(14, 22, 34, 0.72); "
        "border: 1px solid rgba(96, 205, 255, 0.28); border-radius: 10px; }"
    );

    auto* vl = new QVBoxLayout(this);
    vl->setContentsMargins(10, 8, 10, 8);
    vl->setSpacing(6);

    const QString segBtnStyle =
        "QPushButton { background: rgba(255,255,255,0.07); color: rgba(255,255,255,0.82); "
        "border: 1px solid rgba(255,255,255,0.14); border-radius: 5px; padding: 3px 8px; font-size: 10.5px; }"
        "QPushButton:hover { background: rgba(96,205,255,0.18); color: #FFFFFF; }"
        "QPushButton:checked { background: rgba(96,205,255,0.26); color: #FFFFFF; border-color: rgba(96,205,255,0.62); font-weight: 600; }";

    auto* top = new QHBoxLayout();
    top->setSpacing(5);
    m_modeAnimBtn = new QPushButton("🎬 Анимация", this);
    m_modeAnimBtn->setCheckable(true);
    m_modeAnimBtn->setChecked(true);
    m_modeAnimBtn->setCursor(Qt::PointingHandCursor);
    m_modeAnimBtn->setStyleSheet(segBtnStyle);

    m_modeShotBtn = new QPushButton("🖼 Скриншоты (0)", this);
    m_modeShotBtn->setCheckable(true);
    m_modeShotBtn->setCursor(Qt::PointingHandCursor);
    m_modeShotBtn->setStyleSheet(segBtnStyle);

    m_playPauseBtn = new QPushButton("⏸", this);
    m_playPauseBtn->setCheckable(true);
    m_playPauseBtn->setFixedWidth(28);
    m_playPauseBtn->setCursor(Qt::PointingHandCursor);
    m_playPauseBtn->setToolTip("Пауза / продолжить анимацию");
    m_playPauseBtn->setStyleSheet(segBtnStyle);

    m_captionLbl = new QLabel(this);
    m_captionLbl->setStyleSheet("color: rgba(255,255,255,0.55); font-size: 10.2px; background: transparent; border: none;");

    m_wallCombo = new QComboBox(this);
    m_wallCombo->addItems({"Тёмные обои", "Синие Win 11", "Градиент", "Светлые обои"});
    m_wallCombo->setStyleSheet(
        "QComboBox { background: rgba(255,255,255,0.08); color: #FFFFFF; "
        "border: 1px solid rgba(255,255,255,0.16); border-radius: 5px; padding: 2px 6px; font-size: 10.5px; }"
    );

    top->addWidget(m_modeAnimBtn);
    top->addWidget(m_modeShotBtn);
    top->addWidget(m_playPauseBtn);
    top->addWidget(m_captionLbl, 1);
    top->addWidget(m_wallCombo);
    vl->addLayout(top);

    m_stageStack = new QStackedWidget(this);
    m_canvas = new WindhawkModSandboxCanvas(m_stageStack);
    m_stageStack->addWidget(m_canvas);

    m_shotPage = new QWidget(m_stageStack);
    m_shotPage->setStyleSheet("background: transparent;");
    auto* spl = new QVBoxLayout(m_shotPage);
    spl->setContentsMargins(0, 0, 0, 0);
    spl->setSpacing(4);
    m_shotStage = new WindhawkScreenshotStage(m_shotPage);
    spl->addWidget(m_shotStage);

    auto* navRow = new QHBoxLayout();
    navRow->setSpacing(5);
    m_prevShotBtn = new QPushButton("‹ Назад", m_shotPage);
    m_prevShotBtn->setStyleSheet(segBtnStyle);
    m_shotCounterLbl = new QLabel("0 / 0", m_shotPage);
    m_shotCounterLbl->setStyleSheet("color: rgba(255,255,255,0.75); font-size: 10.5px; background: transparent; border: none;");
    m_nextShotBtn = new QPushButton("Вперёд ›", m_shotPage);
    m_nextShotBtn->setStyleSheet(segBtnStyle);
    m_openShotBtn = new QPushButton("↗ Оригинал", m_shotPage);
    m_openShotBtn->setStyleSheet(segBtnStyle);
    m_fullscreenShotBtn = new QPushButton("⛶ На весь экран", m_shotPage);
    m_fullscreenShotBtn->setStyleSheet(segBtnStyle);
    navRow->addWidget(m_prevShotBtn);
    navRow->addWidget(m_shotCounterLbl);
    navRow->addWidget(m_nextShotBtn);
    navRow->addStretch();
    navRow->addWidget(m_fullscreenShotBtn);
    navRow->addWidget(m_openShotBtn);
    spl->addLayout(navRow);
    m_stageStack->addWidget(m_shotPage);
    vl->addWidget(m_stageStack);

    m_summaryLbl = new QLabel(this);
    m_summaryLbl->setWordWrap(true);
    m_summaryLbl->setStyleSheet("color: rgba(255,255,255,0.68); font-size: 10.5px; background: transparent; border: none;");
    vl->addWidget(m_summaryLbl);

    connect(m_wallCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        m_canvas->updateState(m_modId, m_title, m_description, m_targetProc, m_enabled, idx, m_values);
    });
    connect(m_modeAnimBtn, &QPushButton::clicked, this, [this]() { switchToScreenshotsMode(false); });
    connect(m_modeShotBtn, &QPushButton::clicked, this, [this]() { switchToScreenshotsMode(true); });
    connect(m_playPauseBtn, &QPushButton::toggled, this, [this](bool paused) {
        m_playPauseBtn->setText(paused ? "▶" : "⏸");
        m_canvas->setAnimating(!paused);
    });
    connect(m_prevShotBtn, &QPushButton::clicked, this, [this]() { m_shotStage->step(-1); refreshShotNav(); });
    connect(m_nextShotBtn, &QPushButton::clicked, this, [this]() { m_shotStage->step(+1); refreshShotNav(); });
    connect(m_openShotBtn, &QPushButton::clicked, this, [this]() {
        QString u = m_shotStage->currentUrl();
        if (!u.isEmpty()) QDesktopServices::openUrl(QUrl(u));
    });
    connect(m_fullscreenShotBtn, &QPushButton::clicked, this, [this]() { m_shotStage->openFullscreenViewer(); });
    connect(m_shotStage, &WindhawkScreenshotStage::countChanged, this, [this](int) { refreshShotNav(); });
    refreshShotNav();
}

void WindhawkModSandboxWidget::switchToScreenshotsMode(bool on) {
    m_modeAnimBtn->setChecked(!on);
    m_modeShotBtn->setChecked(on);
    m_playPauseBtn->setVisible(!on);
    m_wallCombo->setVisible(!on);
    m_stageStack->setCurrentIndex(on ? 1 : 0);
}

void WindhawkModSandboxWidget::refreshShotNav() {
    int cnt = m_shotStage->count();
    m_modeShotBtn->setText(QString("🖼 Скриншоты (%1)").arg(cnt));
    m_shotCounterLbl->setText(cnt > 0 ? QString("%1 / %2").arg(m_shotStage->currentIndex() + 1).arg(cnt) : "0 / 0");
    m_prevShotBtn->setEnabled(cnt > 1);
    m_nextShotBtn->setEnabled(cnt > 1);
    m_openShotBtn->setEnabled(cnt > 0);
    if (m_fullscreenShotBtn) m_fullscreenShotBtn->setEnabled(cnt > 0);
}

void WindhawkModSandboxWidget::setModState(const QString& modId,
                                           const QString& title,
                                           const QString& description,
                                           const QString& targetProc,
                                           bool enabled,
                                           const QVector<WhParsedSetting>& settings) {
    m_modId = modId;
    m_title = title;
    m_description = description;
    m_targetProc = targetProc;
    m_enabled = enabled;
    m_autoSwitchedToShots = false;
    m_values.clear();
    for (const auto& s : settings) {
        m_values.insert(s.key, s.currentValue);
    }
    m_canvas->updateState(m_modId, m_title, m_description, m_targetProc, m_enabled, m_wallCombo->currentIndex(), m_values);
    m_summaryLbl->setText(QString("Параметров: %1  •  Состояние: %2  •  ID: %3  •  Клик по сцене — повтор анимации")
        .arg(settings.size()).arg(enabled ? "Включён" : "Выключен", modId));
}

void WindhawkModSandboxWidget::updateSettingValue(const QString& key, const QString& value) {
    m_values.insert(key, value);
    m_canvas->updateState(m_modId, m_title, m_description, m_targetProc, m_enabled, m_wallCombo->currentIndex(), m_values);
}

void WindhawkModSandboxWidget::setModEnabled(bool enabled) {
    m_enabled = enabled;
    m_canvas->updateState(m_modId, m_title, m_description, m_targetProc, m_enabled, m_wallCombo->currentIndex(), m_values);
}

void WindhawkModSandboxWidget::clearScreenshots() {
    m_shotStage->setScreenshots({});
    m_autoSwitchedToShots = false;
    refreshShotNav();
}

void WindhawkModSandboxWidget::addScreenshot(const QString& url, const QImage& image, const QByteArray& rawBytes) {
    m_shotStage->addOrUpdateScreenshot(url, image, rawBytes);
    refreshShotNav();
    // Для не-стайлеров автоматически показываем реальный скриншот, как только он подгрузился!
    QString idLow = m_modId.toLower();
    bool isVisualStyler = idLow.contains("start-menu") || idLow.contains("startmenu") ||
                          idLow.contains("taskbar") || idLow.contains("dock") ||
                          idLow.contains("notification-center") || idLow.contains("explorer") ||
                          idLow.contains("settings-styler") || idLow.contains("context-menu");
    if (!isVisualStyler && !m_autoSwitchedToShots && m_shotStage->count() == 1) {
        m_autoSwitchedToShots = true;
        switchToScreenshotsMode(true);
    }
}

void WindhawkModSandboxWidget::setScreenshotStatus(const QString& status) {
    m_shotStage->setStatusMessage(status);
}
