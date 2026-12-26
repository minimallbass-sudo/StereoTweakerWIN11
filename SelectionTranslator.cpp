#include "SelectionTranslator.h"
#include "StereoSwitcher.h"
#include "AiAssistant.h"
#include <windows.h>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QCursor>
#include <QDialog>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QTextBrowser>
#include <QTextEdit>
#include <QTextLayout>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <cmath>
#include <thread>

namespace {
    std::atomic_uint64_t g_suppressClipUntilMs{0};

    QString getWindowClassStr(HWND hwnd) {
        if (!hwnd) return {};
        wchar_t buf[256]{};
        int n = GetClassNameW(hwnd, buf, 255);
        return (n > 0) ? QString::fromWCharArray(buf, n) : QString();
    }

    bool isLikelyTextWindow(HWND hwnd) {
        QString cls = getWindowClassStr(hwnd).toLower();
        return cls.contains("chrome") || cls.contains("mozilla") || cls.contains("edge") ||
               cls.contains("opera") || cls.contains("qt") || cls.contains("edit") ||
               cls.contains("scintilla") || cls.contains("richedit") || cls.contains("sumatra") ||
               cls.contains("acrobat") || cls.contains("telegram") || cls.contains("discord") ||
               cls.contains("electron") || cls.contains("opusapp") || cls.contains("notepad") ||
               cls.contains("cef") || cls.contains("applicationframe") || cls.contains("win32");
    }

    void sendCtrlKey(WORD vk) {
        INPUT inputs[4]{};
        inputs[0].type = INPUT_KEYBOARD;
        inputs[0].ki.wVk = VK_CONTROL;
        inputs[1].type = INPUT_KEYBOARD;
        inputs[1].ki.wVk = vk;
        inputs[2].type = INPUT_KEYBOARD;
        inputs[2].ki.wVk = vk;
        inputs[2].ki.dwFlags = KEYEVENTF_KEYUP;
        inputs[3].type = INPUT_KEYBOARD;
        inputs[3].ki.wVk = VK_CONTROL;
        inputs[3].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(4, inputs, sizeof(INPUT));
    }

    void sendCtrlC() { sendCtrlKey('C'); }
    void sendCtrlX() { sendCtrlKey('X'); }

    bool readClipboardUnicode(QString& out) {
        out.clear();
        if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return false;
        for (int attempt = 0; attempt < 4; ++attempt) {
            if (OpenClipboard(nullptr)) {
                HANDLE hData = GetClipboardData(CF_UNICODETEXT);
                bool ok = false;
                if (hData) {
                    const wchar_t* wstr = static_cast<const wchar_t*>(GlobalLock(hData));
                    if (wstr) {
                        out = QString::fromWCharArray(wstr);
                        GlobalUnlock(hData);
                        ok = true;
                    }
                }
                CloseClipboard();
                return ok;
            }
            Sleep(12);
        }
        return false;
    }

    void writeClipboardUnicode(const QString& text) {
        for (int attempt = 0; attempt < 4; ++attempt) {
            if (OpenClipboard(nullptr)) {
                EmptyClipboard();
                std::wstring w = text.toStdWString();
                size_t bytes = (w.size() + 1) * sizeof(wchar_t);
                HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
                if (hMem) {
                    void* dst = GlobalLock(hMem);
                    if (dst) {
                        memcpy(dst, w.c_str(), bytes);
                        GlobalUnlock(hMem);
                        SetClipboardData(CF_UNICODETEXT, hMem);
                    } else {
                        GlobalFree(hMem);
                    }
                }
                CloseClipboard();
                return;
            }
            Sleep(10);
        }
    }

    // Вычисляем направление, куда откроется стандартное контекстное меню Windows,
    // и возвращаем противоположное направление для иконки и окна переводчика.
    QPoint contextMenuOppositeDir(const QPoint& cursor, const QRect& avail) {
        // Стандартное меню ~240×320 px: открывается вправо, если хватает места, иначе влево;
        // открывается вниз, если хватает места, иначе вверх.
        const int menuDirX = (cursor.x() + 250 > avail.right()) ? -1 : 1;
        const int menuDirY = (cursor.y() + 320 > avail.bottom()) ? -1 : 1;
        return QPoint(-menuDirX, -menuDirY);
    }

    void applyWin32TopmostToolStyle(HWND hwnd) {
        if (!hwnd) return;
        LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        ex |= WS_EX_TOPMOST | WS_EX_TOOLWINDOW;
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
}

    bool hasAlphaChars(const QString& text) {
        for (const QChar& c : text) {
            if (c.isLetter()) return true;
        }
        return false;
    }

    // ============================================================
// LensScrollTextWidget — плавная прокрутка с полупрозрачными краями
// и мягким оптическим увеличением текста в центре просмотра
// ============================================================
LensScrollTextWidget::LensScrollTextWidget(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_TranslucentBackground);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    m_animTimer = new QTimer(this);
    m_animTimer->setInterval(12); // ~83 Гц
    connect(m_animTimer, &QTimer::timeout, this, &LensScrollTextWidget::tickSmoothScroll);
}

void LensScrollTextWidget::setText(const QString& text) {
    m_text = text;
    relayoutLines();
    resetScroll();
    update();
}

void LensScrollTextWidget::setFontSizePx(int px) {
    m_fontSizePx = qBound(11, px, 18);
    relayoutLines();
    m_targetY = qBound(0.0, m_targetY, maxScrollOffset());
    m_currentY = qBound(0.0, m_currentY, maxScrollOffset());
    update();
}

void LensScrollTextWidget::setEdgeFadeZoom(bool enabled) {
    m_edgeFadeZoom = enabled;
    update();
}

void LensScrollTextWidget::relayoutLines() {
    m_lines.clear();
    QFont f("Segoe UI Variable", 10);
    f.setPixelSize(m_fontSizePx);
    m_lineHeight = m_fontSizePx * 1.56;

    const qreal availW = qMax(140.0, static_cast<qreal>(width() - 20));
    const QStringList paragraphs = m_text.split('\n');
    for (const QString& para : paragraphs) {
        if (para.trimmed().isEmpty()) {
            m_lines.append(QString());
            continue;
        }
        QTextLayout layout(para, f);
        layout.beginLayout();
        while (true) {
            QTextLine line = layout.createLine();
            if (!line.isValid()) break;
            line.setLineWidth(availW);
            m_lines.append(para.mid(line.textStart(), line.textLength()));
        }
        layout.endLayout();
    }
}

qreal LensScrollTextWidget::maxScrollOffset() const {
    const qreal contentH = m_lines.size() * m_lineHeight + 28.0;
    return qMax(0.0, contentH - static_cast<qreal>(height()));
}

int LensScrollTextWidget::recommendedContentHeight(int maxHeight) const {
    const int needed = qCeil(m_lines.size() * m_lineHeight + 34.0);
    return qBound(58, needed, maxHeight);
}

bool LensScrollTextWidget::isScrollable() const {
    return maxScrollOffset() > 2.0;
}

void LensScrollTextWidget::resetScroll() {
    m_animTimer->stop();
    m_currentY = 0.0;
    m_targetY = 0.0;
    update();
}

void LensScrollTextWidget::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    relayoutLines();
    m_targetY = qBound(0.0, m_targetY, maxScrollOffset());
    m_currentY = qBound(0.0, m_currentY, maxScrollOffset());
}

void LensScrollTextWidget::wheelEvent(QWheelEvent* event) {
    const qreal maxOff = maxScrollOffset();
    if (maxOff <= 0.5) {
        event->ignore();
        return;
    }

    qreal delta = 0.0;
    if (!event->pixelDelta().isNull()) {
        delta = -event->pixelDelta().y() * 1.15;
    } else {
        delta = -(event->angleDelta().y() / 120.0) * (m_lineHeight * 2.6);
    }

    m_targetY = qBound(0.0, m_targetY + delta, maxOff);
    if (!m_animTimer->isActive()) m_animTimer->start();
    event->accept();
}

void LensScrollTextWidget::tickSmoothScroll() {
    const qreal diff = m_targetY - m_currentY;
    if (std::abs(diff) < 0.35) {
        m_currentY = m_targetY;
        m_animTimer->stop();
        update();
        return;
    }
    m_currentY += diff * 0.20;
    update();
}

void LensScrollTextWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);

    const qreal viewH = height();
    const qreal viewW = width();
    if (viewH <= 2.0 || viewW <= 2.0) return;

    p.setClipRect(rect());

    QFont f("Segoe UI Variable", 10);
    f.setPixelSize(m_fontSizePx);
    p.setFont(f);

    const qreal topFadeZone = qMin(40.0, viewH * 0.26);
    const qreal botFadeZone = qMin(44.0, viewH * 0.28);
    const qreal maxOff = maxScrollOffset();
    const bool scrollable = maxOff > 2.0;

    // Начальный вертикальный отступ (если текст короткий — без лишнего сдвига)
    const qreal topPad = 14.0;
    for (int i = 0; i < m_lines.size(); ++i) {
        const qreal lineCenterY = topPad + i * m_lineHeight + m_lineHeight * 0.5 - m_currentY;
        if (lineCenterY < -m_lineHeight || lineCenterY > viewH + m_lineHeight) continue;

        qreal alpha = 1.0;
        qreal scale = 1.0;

        if (m_edgeFadeZoom && scrollable) {
            // Плавная полупрозрачность сверху (когда текст уходит вверх)
            if (m_currentY > 2.0 && lineCenterY < topFadeZone) {
                qreal t = qBound(0.0, lineCenterY / topFadeZone, 1.0);
                alpha *= (0.16 + 0.84 * t * t);
                scale *= (0.90 + 0.10 * t);
            }
            // Плавная полупрозрачность снизу (когда текст заходит снизу)
            if (m_currentY < maxOff - 2.0 && lineCenterY > viewH - botFadeZone) {
                qreal t = qBound(0.0, (viewH - lineCenterY) / botFadeZone, 1.0);
                alpha *= (0.16 + 0.84 * t * t);
                scale *= (0.90 + 0.10 * t);
            }
            // Лёгкое увеличение по центру ("поднимается с увеличенным видом")
            const qreal distFromCenter = std::abs(lineCenterY - viewH * 0.48) / (viewH * 0.5);
            const qreal focusBoost = qMax(0.0, 1.0 - distFromCenter);
            scale *= (1.0 + 0.045 * focusBoost * focusBoost);
        }

        p.save();
        p.setOpacity(alpha);
        const qreal drawY = lineCenterY - m_lineHeight * 0.5;
        p.translate(10.0, lineCenterY);
        p.scale(scale, scale);
        p.setPen(QColor(244, 248, 255));
        p.drawText(QRectF(0.0, -m_lineHeight * 0.5, (viewW - 22.0) / scale, m_lineHeight),
                   Qt::AlignVCenter | Qt::AlignLeft, m_lines[i]);
        p.restore();
        Q_UNUSED(drawY);
    }

    // Тонкий полупрозрачный индикатор прокрутки справа
    if (scrollable) {
        const qreal trackH = viewH - 16.0;
        const qreal visibleRatio = qBound(0.14, viewH / (m_lines.size() * m_lineHeight + 28.0), 1.0);
        const qreal thumbH = qMax(22.0, trackH * visibleRatio);
        const qreal thumbY = 8.0 + (trackH - thumbH) * (m_currentY / maxOff);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(150, 215, 255, 110));
        p.drawRoundedRect(QRectF(viewW - 5.5, thumbY, 3.5, thumbH), 1.8, 1.8);
    }
}

// ============================================================
// TranslatorBadgeWidget — плавающая иконка рядом с курсором
// ============================================================
TranslatorBadgeWidget::TranslatorBadgeWidget(QWidget* parent)
    : QWidget(parent, Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus) {
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setCursor(Qt::PointingHandCursor);
    setToolTip("A⇄Я Перевести • Копировать (Ctrl+C) • Вырезать (Ctrl+X) • Раскладка (⇄) • ИИ-правка (✨)");
    // Главный круг переводчика (44×44) + мини-кружки: Копировать, Вырезать, Раскладка, ИИ
    setFixedSize(188, 58);

    m_opacityAnim = new QPropertyAnimation(this, "visualOpacity", this);
    m_opacityAnim->setDuration(190);
    m_opacityAnim->setEasingCurve(QEasingCurve::OutBack);

    m_autoHideTimer = new QTimer(this);
    m_autoHideTimer->setSingleShot(true);
    m_autoHideTimer->setInterval(10000);
    connect(m_autoHideTimer, &QTimer::timeout, this, &TranslatorBadgeWidget::fadeOutAndHide);

    m_idleTimer = new QTimer(this);
    m_idleTimer->setInterval(24); // ~42 FPS плавное дыхание и орбитальный блик
    connect(m_idleTimer, &QTimer::timeout, this, [this]() {
        if (!isVisible()) { m_idleTimer->stop(); return; }
        m_idlePhase += 0.09;
        update();
    });

    m_spinTimer = new QTimer(this);
    m_spinTimer->setInterval(16); // ~60 FPS вращение при клике
    connect(m_spinTimer, &QTimer::timeout, this, [this]() {
        m_spinAngle += 18.0;
        if (m_spinAngle >= 360.0) {
            m_spinTimer->stop();
            m_thinking = false;
            m_spinAngle = 0.0;
            hide();
            emit clicked();
            return;
        }
        update();
    });
}

void TranslatorBadgeWidget::setShowSwitcherActions(bool show) {
    m_showSwitcherActions = show;
    setFixedSize(show ? 188 : 124, 58);
    setToolTip(show
        ? "A⇄Я Перевести • Копировать (Ctrl+C) • Вырезать (Ctrl+X) • Раскладка (⇄) • ИИ-правка (✨)"
        : "A⇄Я Перевести • Копировать (Ctrl+C) • Вырезать (Ctrl+X)");
    update();
}

void TranslatorBadgeWidget::setVisualOpacity(qreal v) {
    m_visualOpacity = qBound(0.0, v, 1.0);
    update();
}

void TranslatorBadgeWidget::showAtCursor(const QPoint& globalPos, bool oppositeToContextMenu) {
    QScreen* scr = QGuiApplication::screenAt(globalPos);
    if (!scr) scr = QGuiApplication::primaryScreen();
    QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);

    QPoint pos;
    const int pad = 7; // внутренний отступ холста вокруг круга 44×44
    if (oppositeToContextMenu) {
        // Стрелка курсора — центр: меню в одну сторону, край круга переводчика в 2 px с другой стороны
        QPoint opp = contextMenuOppositeDir(globalPos, avail);
        const int gap = 2;
        int x = (opp.x() < 0) ? (globalPos.x() - width() + pad - gap) : (globalPos.x() - pad + gap);
        int y = (opp.y() < 0) ? (globalPos.y() - height() + pad - gap) : (globalPos.y() - pad + gap);
        pos = QPoint(x, y);
    } else {
        pos = globalPos + QPoint(4 - pad, -height() + pad - 2);
        if (pos.y() < avail.top() + 4) pos.setY(globalPos.y() + 4 - pad);
    }
    if (pos.x() + width() > avail.right() - 4) pos.setX(avail.right() - width() - 4);
    if (pos.x() < avail.left() + 4) pos.setX(avail.left() + 4);
    if (pos.y() + height() > avail.bottom() - 4) pos.setY(avail.bottom() - height() - 4);
    if (pos.y() < avail.top() + 4) pos.setY(avail.top() + 4);
    move(pos);

    disconnect(m_opacityAnim, &QPropertyAnimation::finished, this, nullptr);
    m_opacityAnim->stop();
    m_visualOpacity = 0.08;
    show();
    HWND hwnd = reinterpret_cast<HWND>(winId());
    applyWin32TopmostToolStyle(hwnd);
    // НЕ передаём логические координаты в SetWindowPos (иначе при DPI 125%/150% окно улетает и обрезается!)
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    m_opacityAnim->setDuration(200);
    m_opacityAnim->setStartValue(0.08);
    m_opacityAnim->setEndValue(1.0);
    m_opacityAnim->start();
    m_idleTimer->start();
    m_autoHideTimer->start();
    update();
}

void TranslatorBadgeWidget::fadeOutAndHide() {
    m_autoHideTimer->stop();
    if (!isVisible()) return;
    disconnect(m_opacityAnim, &QPropertyAnimation::finished, this, nullptr);
    m_opacityAnim->stop();
    connect(m_opacityAnim, &QPropertyAnimation::finished, this, [this]() {
        if (m_visualOpacity <= 0.05) hide();
    });
    m_opacityAnim->setDuration(140);
    m_opacityAnim->setStartValue(m_visualOpacity);
    m_opacityAnim->setEndValue(0.0);
    m_opacityAnim->start();
}

void TranslatorBadgeWidget::enterEvent(QEnterEvent*) {
    m_hovered = true;
    m_autoHideTimer->stop();
    update();
}

void TranslatorBadgeWidget::leaveEvent(QEvent*) {
    m_hovered = false;
    m_autoHideTimer->start();
    update();
}

void TranslatorBadgeWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        if (m_thinking) return;
        const QPointF p = event->position();
        const QPointF copyC(72.0, 29.0);
        const QPointF cutC(104.0, 29.0);
        const QPointF layoutC(136.0, 29.0);
        const QPointF aiC(168.0, 29.0);
        if (QLineF(p, copyC).length() <= 15.0) {
            hide();
            sendCtrlC();
            event->accept();
            return;
        }
        if (QLineF(p, cutC).length() <= 15.0) {
            hide();
            sendCtrlX();
            event->accept();
            return;
        }
        if (m_showSwitcherActions && QLineF(p, layoutC).length() <= 15.0) {
            hide();
            emit switchLayoutClicked();
            event->accept();
            return;
        }
        if (m_showSwitcherActions && QLineF(p, aiC).length() <= 15.0) {
            hide();
            emit aiFixClicked();
            event->accept();
            return;
        }
        m_autoHideTimer->stop();
        m_thinking = true;
        m_spinAngle = 0.0;
        m_spinTimer->start();
        update();
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void TranslatorBadgeWidget::contextMenuEvent(QContextMenuEvent* event) {
    m_autoHideTimer->stop();
    QMenu menu(this);
    menu.setStyleSheet(
        "QMenu { background-color: #1D2432; color: #FFFFFF; border: 1px solid rgba(96,205,255,0.40); border-radius: 7px; padding: 4px; }"
        "QMenu::item { padding: 5px 12px; border-radius: 4px; }"
        "QMenu::item:selected { background-color: rgba(96,205,255,0.25); }"
    );
    QAction* cfgAct = menu.addAction("⚙ Настройки переводчика…");
    QAction* offAct = menu.addAction("Выключить переводчик");
    QAction* chosen = menu.exec(event->globalPos());
    if (chosen == cfgAct) {
        hide();
        emit openSettingsRequested();
    } else if (chosen == offAct) {
        hide();
        emit disableRequested();
    } else {
        m_autoHideTimer->start();
    }
}

void TranslatorBadgeWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setOpacity(qBound(0.0, m_visualOpacity, 1.0));

    const QPointF c(29.0, height() * 0.5);
    const qreal breath = 0.5 + 0.5 * std::sin(m_idlePhase);
    const qreal popScale = 0.72 + 0.28 * qBound(0.0, m_visualOpacity, 1.0);
    const qreal hoverBoost = m_hovered ? 1.06 : (1.0 + 0.025 * breath);
    const qreal R = 21.0 * popScale * hoverBoost;
    const QRectF r(c.x() - R, c.y() - R, R * 2.0, R * 2.0);

    // Мягкий пульсирующий неоновый ореол вокруг значка
    QRadialGradient halo(c, R + 7.0);
    halo.setColorAt(0.55, QColor(96, 205, 255, int(45 + 55 * breath + (m_hovered ? 45 : 0))));
    halo.setColorAt(1.0, QColor(96, 205, 255, 0));
    p.setPen(Qt::NoPen);
    p.setBrush(halo);
    p.drawEllipse(c, R + 7.0, R + 7.0);

    // Глубокий объёмный градиент круга
    QRadialGradient bg(c + QPointF(-R * 0.25, -R * 0.28), R * 1.45);
    if (m_thinking || m_hovered) {
        bg.setColorAt(0.0, QColor(64, 148, 245, 252));
        bg.setColorAt(0.55, QColor(24, 52, 96, 250));
        bg.setColorAt(1.0, QColor(12, 22, 42, 252));
    } else {
        bg.setColorAt(0.0, QColor(42, 92, 168, 248));
        bg.setColorAt(0.58, QColor(18, 34, 64, 246));
        bg.setColorAt(1.0, QColor(10, 18, 34, 248));
    }
    p.setBrush(bg);
    p.setPen(QPen(QColor(125, 222, 255, m_hovered ? 255 : int(175 + 65 * breath)), m_hovered ? 2.0 : 1.5));
    p.drawEllipse(r);

    // Бегущая световая дуга по контуру (живая анимация)
    const int arcStart = m_thinking ? (-static_cast<int>(m_spinAngle) * 16) : (-static_cast<int>(m_idlePhase * 48.0) * 16);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor("#8BE7FF"), m_thinking ? 2.8 : 2.0, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(r.adjusted(-1.2, -1.2, 1.2, 1.2), arcStart, (m_thinking ? 140 : 75) * 16);

    p.save();
    if (m_thinking) {
        p.translate(c);
        p.rotate(m_spinAngle);
        p.translate(-c);
    }
    p.setPen(QColor("#F4FBFF"));
    QFont f("Segoe UI", 10, QFont::Bold);
    f.setPixelSize(13);
    p.setFont(f);
    p.drawText(r.adjusted(0, -1, 0, 0), Qt::AlignCenter, "A⇄Я");
    p.restore();

    // Два компактных кружка справа от основного переводчика: «Копировать» и «Вырезать»
    auto drawMiniAction = [&](const QPointF& center, const QString& glyph, const QColor& base, const QColor& ring) {
        const qreal mr = 13.0 * popScale;
        QRectF mrRect(center.x() - mr, center.y() - mr, mr * 2.0, mr * 2.0);
        p.setBrush(base);
        p.setPen(QPen(ring, 1.4));
        p.drawEllipse(mrRect);
        p.setPen(QColor("#F4FBFF"));
        QFont mf("Segoe UI Symbol", 10, QFont::Bold);
        mf.setPixelSize(12);
        p.setFont(mf);
        p.drawText(mrRect.adjusted(0, -0.5, 0, 0), Qt::AlignCenter, glyph);
    };
    drawMiniAction(QPointF(72.0, 29.0), "⧉", QColor(20, 68, 86, 240), QColor(96, 224, 210, 225));
    drawMiniAction(QPointF(104.0, 29.0), "✂", QColor(86, 38, 48, 240), QColor(255, 148, 130, 225));
    if (m_showSwitcherActions) {
        drawMiniAction(QPointF(136.0, 29.0), "⇄", QColor(24, 54, 98, 244), QColor(96, 205, 255, 235));
        drawMiniAction(QPointF(168.0, 29.0), "✨", QColor(52, 34, 96, 244), QColor(180, 140, 255, 235));
    }
}

// ============================================================
// TranslatorPopupWidget — полупрозрачное окно в стиле Windows 11
// ============================================================
TranslatorPopupWidget::TranslatorPopupWidget(QWidget* parent)
    : QWidget(parent, Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint) {
    setAttribute(Qt::WA_TranslucentBackground);
    setMinimumSize(200, 110);

    m_requestId = std::make_shared<std::atomic_uint64_t>(0);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(16, 14, 16, 14);
    outer->setSpacing(6);

    auto* header = new QHBoxLayout();
    header->setContentsMargins(4, 0, 2, 0);
    header->setSpacing(5);

    m_titleLbl = new QLabel("Перевод", this);
    m_titleLbl->setStyleSheet("color: #82DCFF; font-size: 11.5px; font-weight: 700; background: transparent;");

    m_badgeLbl = new QLabel("…", this);
    m_badgeLbl->setStyleSheet(
        "color: #E2D9FF; background: rgba(180, 160, 255, 0.22); "
        "border: 1px solid rgba(180, 160, 255, 0.35); border-radius: 5px; padding: 1px 6px; font-size: 9.5px; font-weight: 600;"
    );

    const QString miniBtnStyle =
        "QPushButton { background: rgba(255,255,255,0.06); color: rgba(255,255,255,0.90); "
        "border: 1px solid rgba(255,255,255,0.12); border-radius: 5px; padding: 2px 6px; font-size: 10.5px; }"
        "QPushButton:hover { background: rgba(96,205,255,0.22); color: #FFFFFF; }"
        "QPushButton:checked { background: rgba(96,205,255,0.30); color: #FFFFFF; border-color: rgba(96,205,255,0.62); }";

    m_origBtn = new QPushButton("Оригинал", this);
    m_origBtn->setCheckable(true);
    m_origBtn->setCursor(Qt::PointingHandCursor);
    m_origBtn->setStyleSheet(miniBtnStyle);

    m_layoutBtn = new QPushButton("⇄", this);
    m_layoutBtn->setFixedWidth(26);
    m_layoutBtn->setCursor(Qt::PointingHandCursor);
    m_layoutBtn->setToolTip("Переключить раскладку текста (Stereo Switcher) и обновить перевод");
    m_layoutBtn->setStyleSheet(miniBtnStyle);

    m_aiFixBtn = new QPushButton("✨ ИИ", this);
    m_aiFixBtn->setCursor(Qt::PointingHandCursor);
    m_aiFixBtn->setToolTip("Исправить орфографию, раскладку и пунктуацию через StereoTalk ИИ");
    m_aiFixBtn->setStyleSheet(miniBtnStyle);

    m_copyBtn = new QPushButton("Копировать", this);
    m_copyBtn->setCursor(Qt::PointingHandCursor);
    m_copyBtn->setStyleSheet(miniBtnStyle);

    m_pinBtn = new QPushButton("📌", this);
    m_pinBtn->setCheckable(true);
    m_pinBtn->setFixedWidth(24);
    m_pinBtn->setCursor(Qt::PointingHandCursor);
    m_pinBtn->setToolTip("Закрепить окно поверх всех окон");
    m_pinBtn->setStyleSheet(miniBtnStyle);

    m_closeBtn = new QPushButton("✕", this);
    m_closeBtn->setFixedWidth(24);
    m_closeBtn->setCursor(Qt::PointingHandCursor);
    m_closeBtn->setStyleSheet(
        "QPushButton { background: transparent; color: rgba(255,255,255,0.75); border: none; border-radius: 5px; font-size: 12px; }"
        "QPushButton:hover { background: rgba(255,95,115,0.35); color: #FFFFFF; }"
    );

    header->addWidget(m_titleLbl);
    header->addWidget(m_badgeLbl);
    header->addStretch();
    header->addWidget(m_layoutBtn);
    header->addWidget(m_aiFixBtn);
    header->addWidget(m_origBtn);
    header->addWidget(m_copyBtn);
    header->addWidget(m_pinBtn);
    header->addWidget(m_closeBtn);
    outer->addLayout(header);

    m_textCanvas = new LensScrollTextWidget(this);
    outer->addWidget(m_textCanvas, 1);

    m_statusLbl = new QLabel(this);
    m_statusLbl->setStyleSheet("color: rgba(255,255,255,0.56); font-size: 10px; background: transparent; padding-left: 4px;");
    outer->addWidget(m_statusLbl);

    m_geomAnim = new QPropertyAnimation(this, "geometry", this);
    m_geomAnim->setDuration(220);
    m_geomAnim->setEasingCurve(QEasingCurve::OutCubic);

    m_fadeAnim = new QPropertyAnimation(this, "openProgress", this);
    m_fadeAnim->setDuration(190);
    m_fadeAnim->setEasingCurve(QEasingCurve::OutCubic);

    connect(m_closeBtn, &QPushButton::clicked, this, &TranslatorPopupWidget::closeSmoothly);
    connect(m_pinBtn, &QPushButton::toggled, this, [this](bool on) { m_pinned = on; });
    connect(m_origBtn, &QPushButton::toggled, this, [this](bool showOrig) {
        m_showingOriginal = showOrig;
        m_origBtn->setText(showOrig ? "Перевод" : "Оригинал");
        updateContentAndFitSize(showOrig ? m_sourceText : m_translatedText, true);
    });
    connect(m_layoutBtn, &QPushButton::clicked, this, [this]() {
        if (m_sourceText.isEmpty()) return;
        const QString switched = StereoSwitcherEngine::convertLayoutSmart(m_sourceText);
        if (switched != m_sourceText) {
            openFromPoint(m_originPos, switched, m_oppositeSide);
        }
    });
    connect(m_aiFixBtn, &QPushButton::clicked, this, [this]() {
        if (m_sourceText.isEmpty()) return;
        const uint64_t req = ++(*m_requestId);
        const QString textCopy = m_sourceText.left(6000);
        m_badgeLbl->setText("✨ ИИ…");
        m_statusLbl->setText("ИИ-корректор StereoTalk проверяет текст…");
        std::shared_ptr<std::atomic_uint64_t> reqCounter = m_requestId;
        QPointer<TranslatorPopupWidget> selfPtr = this;
        std::thread([selfPtr, reqCounter, req, textCopy]() {
            const QString sys =
                "Ты корректор текста StereoTalk/Stereo Switcher. Исправь раскладку (если набрано в неверной раскладке RU/EN), "
                "орфографию, опечатки и пунктуацию. Верни ТОЛЬКО исправленный текст без пояснений.";
            bool usedLlm = false;
            QString prov;
            QString fixed = AiAssistant::ask(sys, textCopy, &usedLlm, &prov).trimmed();
            if (fixed.isEmpty()) fixed = StereoSwitcherEngine::convertLayoutSmart(textCopy);
            if (reqCounter->load() != req) return;
            QMetaObject::invokeMethod(qApp, [selfPtr, reqCounter, req, fixed, usedLlm, prov]() {
                if (!selfPtr || reqCounter->load() != req) return;
                selfPtr->m_showingOriginal = false;
                selfPtr->m_origBtn->blockSignals(true);
                selfPtr->m_origBtn->setChecked(false);
                selfPtr->m_origBtn->setText("Оригинал");
                selfPtr->m_origBtn->blockSignals(false);
                selfPtr->applyTranslationResult(fixed, usedLlm, prov.isEmpty() ? "StereoTalk ИИ" : prov);
            }, Qt::QueuedConnection);
        }).detach();
    });
    connect(m_copyBtn, &QPushButton::clicked, this, [this]() {
        QString txt = m_showingOriginal ? m_sourceText : m_translatedText;
        if (!txt.isEmpty()) {
            QGuiApplication::clipboard()->setText(txt);
            m_copyBtn->setText("Скопировано ✓");
            QTimer::singleShot(1400, this, [this]() {
                if (m_copyBtn) m_copyBtn->setText("Копировать");
            });
        }
    });
}

void TranslatorPopupWidget::applySettings(const TranslatorSettings& s) {
    m_settings = s;
    if (m_textCanvas) {
        m_textCanvas->setFontSizePx(s.fontSizePx);
        m_textCanvas->setEdgeFadeZoom(s.edgeFadeZoom);
    }
    update();
}

void TranslatorPopupWidget::setOpenProgress(qreal v) {
    m_openProgress = qBound(0.0, v, 1.0);
    update();
}

QRect TranslatorPopupWidget::clampToScreen(const QRect& r, const QPoint& refPoint) const {
    QScreen* scr = QGuiApplication::screenAt(refPoint);
    if (!scr) scr = QGuiApplication::primaryScreen();
    QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);

    QRect out = r;
    const int margin = 10;
    if (out.width() > avail.width() - margin * 2) out.setWidth(avail.width() - margin * 2);
    if (out.height() > avail.height() - margin * 2) out.setHeight(avail.height() - margin * 2);

    if (out.right() > avail.right() - margin) out.moveRight(avail.right() - margin);
    if (out.bottom() > avail.bottom() - margin) out.moveBottom(avail.bottom() - margin);
    if (out.left() < avail.left() + margin) out.moveLeft(avail.left() + margin);
    if (out.top() < avail.top() + margin) out.moveTop(avail.top() + margin);
    return out;
}

void TranslatorPopupWidget::enforceTopmost() {
    if (!isVisible()) return;
    HWND hwnd = reinterpret_cast<HWND>(winId());
    applyWin32TopmostToolStyle(hwnd);
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

QRect TranslatorPopupWidget::computeTargetGeometry(const QPoint& origin, const QSize& sz, bool oppositeToContextMenu) const {
    QScreen* scr = QGuiApplication::screenAt(origin);
    if (!scr) scr = QGuiApplication::primaryScreen();
    QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);

    int x = 0, y = 0;
    if (oppositeToContextMenu) {
        QPoint opp = contextMenuOppositeDir(origin, avail);
        const int gap = 6;
        x = (opp.x() < 0) ? (origin.x() - sz.width() - gap) : (origin.x() + gap);
        y = (opp.y() < 0) ? (origin.y() - sz.height() - gap) : (origin.y() + gap);
        // Если на противоположной стороне не помещается полностью, аккуратно сдвигаем внутрь экрана
        QRect candidate(x, y, sz.width(), sz.height());
        return clampToScreen(candidate, origin);
    }

    x = origin.x() + 8;
    y = origin.y() + 8;
    if (x + sz.width() > avail.right() - 10) x = origin.x() - sz.width() - 8;
    if (y + sz.height() > avail.bottom() - 10) y = origin.y() - sz.height() - 8;
    return clampToScreen(QRect(x, y, sz.width(), sz.height()), origin);
}

void TranslatorPopupWidget::updateContentAndFitSize(const QString& text, bool animateSize) {
    QScreen* scr = QGuiApplication::screenAt(m_originPos);
    if (!scr) scr = QGuiApplication::primaryScreen();
    QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);

    const int cardW = qMin(416, qMax(280, avail.width() - 28));
    m_textCanvas->resize(cardW - 32, m_textCanvas->height());
    m_textCanvas->setText(text);

    const int maxTextH = qMin(260, qMax(140, avail.height() - 160));
    const int contentH = m_textCanvas->recommendedContentHeight(maxTextH);
    const int targetH = qBound(132, contentH + 74, qMin(346, avail.height() - 24));

    if (contentH >= maxTextH - 4) {
        m_statusLbl->setText("Колёсико — плавная прокрутка с увеличением  •  Esc — закрыть");
    } else {
        m_statusLbl->setText("Esc — закрыть  •  Потяните за шапку, чтобы переместить");
    }

    if (animateSize && isVisible()) {
        QRect startG = geometry();
        QRect endG = computeTargetGeometry(m_originPos, QSize(cardW, targetH), m_oppositeSide);
        if ((startG.topLeft() - computeTargetGeometry(m_originPos, startG.size(), m_oppositeSide).topLeft()).manhattanLength() > 28) {
            endG = clampToScreen(QRect(startG.topLeft(), QSize(cardW, targetH)), startG.center());
        }
        m_geomAnim->stop();
        m_geomAnim->setDuration(190);
        m_geomAnim->setEasingCurve(QEasingCurve::OutCubic);
        m_geomAnim->setStartValue(startG);
        m_geomAnim->setEndValue(endG);
        m_geomAnim->start();
        enforceTopmost();
    }
}

void TranslatorPopupWidget::openFromPoint(const QPoint& originGlobalPos, const QString& sourceText, bool oppositeToContextMenu,
                                          const QString& forcedTargetMode) {
    m_originPos = originGlobalPos;
    m_oppositeSide = oppositeToContextMenu;
    m_sourceText = sourceText.trimmed();
    m_translatedText.clear();
    m_showingOriginal = false;
    m_closing = false;
    m_openClock.restart();
    m_origBtn->blockSignals(true);
    m_origBtn->setChecked(false);
    m_origBtn->setText("Оригинал");
    m_origBtn->blockSignals(false);
    if (m_titleLbl) m_titleLbl->setText(forcedTargetMode == "ru" ? "Перевод на русский (Ctrl×2)" : "Переводчик");
    m_badgeLbl->setText("…");
    m_statusLbl->setText(forcedTargetMode == "ru" ? "Перевод на русский…" : "Перевод текста…");

    const QSize initialSz(404, 144);
    m_textCanvas->setText("⏳ Переводим текст…");

    QRect endRect = computeTargetGeometry(originGlobalPos, initialSz, m_oppositeSide);
    // Плавное раскрытие из точки у курсора (без рывков и фризов)
    QRect startRect(endRect.center().x() - 60, endRect.center().y() - 32, 120, 64);
    if (m_oppositeSide) {
        QPoint anchor = originGlobalPos;
        startRect = clampToScreen(QRect(anchor.x() - 40, anchor.y() - 24, 96, 54), originGlobalPos);
    }

    disconnect(m_fadeAnim, &QPropertyAnimation::finished, this, nullptr);
    m_geomAnim->stop();
    m_fadeAnim->stop();
    m_openProgress = 0.22;
    setGeometry(startRect);
    show();
    HWND hwnd = reinterpret_cast<HWND>(winId());
    applyWin32TopmostToolStyle(hwnd);
    SetWindowPos(hwnd, HWND_TOPMOST, startRect.x(), startRect.y(), startRect.width(), startRect.height(),
                 SWP_SHOWWINDOW | SWP_NOACTIVATE);

    m_geomAnim->setDuration(320);
    m_geomAnim->setEasingCurve(QEasingCurve::InOutCubic);
    m_geomAnim->setStartValue(startRect);
    m_geomAnim->setEndValue(endRect);
    m_geomAnim->start();

    m_fadeAnim->setDuration(290);
    m_fadeAnim->setStartValue(0.22);
    m_fadeAnim->setEndValue(1.0);
    m_fadeAnim->start();

    QTimer::singleShot(60, this, [this]() { enforceTopmost(); });
    QTimer::singleShot(250, this, [this]() { enforceTopmost(); });

    const uint64_t req = ++(*m_requestId);
    const QString textCopy = m_sourceText.left(6000);
    std::shared_ptr<std::atomic_uint64_t> reqCounter = m_requestId;
    QPointer<TranslatorPopupWidget> selfPtr = this;

    std::thread([selfPtr, reqCounter, req, textCopy]() {
        bool ok = false;
        QString provider;
        QString ru = AiAssistant::translateTextToRu(textCopy, &ok, &provider);
        if (reqCounter->load() != req) return;
        QMetaObject::invokeMethod(qApp, [selfPtr, reqCounter, req, ru, ok, provider]() {
            if (!selfPtr || reqCounter->load() != req) return;
            selfPtr->applyTranslationResult(ru, ok, provider);
        }, Qt::QueuedConnection);
    }).detach();
}

void TranslatorPopupWidget::applyTranslationResult(const QString& result, bool ok, const QString& provider) {
    m_translatedText = result.trimmed().isEmpty() ? m_sourceText : result.trimmed();
    m_badgeLbl->setText(provider.isEmpty() ? (ok ? "Онлайн" : "Офлайн") : provider);
    m_badgeLbl->setStyleSheet(ok
        ? "color: #9BF08E; background: rgba(108,203,95,0.22); border: 1px solid rgba(108,203,95,0.40); border-radius: 5px; padding: 1px 6px; font-size: 9.5px; font-weight: 600;"
        : "color: #FCE100; background: rgba(252,225,0,0.16); border: 1px solid rgba(252,225,0,0.36); border-radius: 5px; padding: 1px 6px; font-size: 9.5px; font-weight: 600;");
    if (!m_showingOriginal) {
        updateContentAndFitSize(m_translatedText, true);
    }
}

void TranslatorPopupWidget::closeSmoothly() {
    if (!isVisible() || m_closing) return;
    m_closing = true;
    ++(*m_requestId);
    m_geomAnim->stop();
    m_fadeAnim->stop();
    disconnect(m_fadeAnim, &QPropertyAnimation::finished, this, nullptr);
    connect(m_fadeAnim, &QPropertyAnimation::finished, this, [this]() {
        m_closing = false;
        hide();
    });
    m_fadeAnim->setDuration(130);
    m_fadeAnim->setStartValue(m_openProgress);
    m_fadeAnim->setEndValue(0.0);
    m_fadeAnim->start();
}

void TranslatorPopupWidget::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        closeSmoothly();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void TranslatorPopupWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && event->position().y() < 46) {
        m_dragging = true;
        m_dragOffset = event->globalPosition().toPoint() - frameGeometry().topLeft();
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void TranslatorPopupWidget::mouseMoveEvent(QMouseEvent* event) {
    if (m_dragging) {
        QPoint target = event->globalPosition().toPoint() - m_dragOffset;
        QRect clamped = clampToScreen(QRect(target, size()), event->globalPosition().toPoint());
        move(clamped.topLeft());
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void TranslatorPopupWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) m_dragging = false;
    QWidget::mouseReleaseEvent(event);
}

void TranslatorPopupWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setOpacity(m_openProgress);

    const QRectF body = rect().adjusted(8, 7, -8, -9);
    for (int i = 4; i >= 1; --i) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 15 + (5 - i) * 7));
        p.drawRoundedRect(body.adjusted(-i * 1.4, -i * 0.9, i * 1.4, i * 1.9), 15 + i, 15 + i);
    }

    const int alpha = qRound(255.0 * (qBound(55, m_settings.opacityPercent, 98) / 100.0));
    QLinearGradient bg(body.topLeft(), body.bottomRight());
    bg.setColorAt(0.0, QColor(20, 27, 40, alpha));
    bg.setColorAt(1.0, QColor(14, 19, 30, qMin(250, alpha + 8)));
    p.setBrush(bg);
    p.setPen(QPen(QColor(120, 210, 255, 138), 1.2));
    p.drawRoundedRect(body, 14, 14);

    // Мягкий блик стекла Windows 11 сверху
    QLinearGradient sheen(body.topLeft(), QPointF(body.left(), body.top() + 36));
    sheen.setColorAt(0.0, QColor(255, 255, 255, 26));
    sheen.setColorAt(1.0, QColor(255, 255, 255, 0));
    p.setPen(Qt::NoPen);
    p.setBrush(sheen);
    p.drawRoundedRect(body.adjusted(1, 1, -1, -(body.height() - 38)), 13, 13);

    p.setPen(QPen(QColor(255, 255, 255, 26), 1.0));
    p.drawLine(QPointF(body.left() + 10, body.top() + 37), QPointF(body.right() - 10, body.top() + 37));
}

// ============================================================
// SelectionTranslator — настройки, выделение, копирование, вставка
// ============================================================
TranslatorSettings SelectionTranslator::loadSettings() {
    QSettings st("StereoTipLab", "StereoTweaker");
    TranslatorSettings s;
    s.enabled = st.value("GlobalTranslatorEnabled", true).toBool();
    s.triggerOnSelect = st.value("Translator/OnSelect", true).toBool();
    s.triggerOnCopy = st.value("Translator/OnCopy", true).toBool();
    s.triggerOnPaste = st.value("Translator/OnPaste", true).toBool();
    s.edgeFadeZoom = st.value("Translator/EdgeFadeZoom", true).toBool();
    s.opacityPercent = qBound(55, st.value("Translator/OpacityPercent", 88).toInt(), 98);
    s.fontSizePx = qBound(11, st.value("Translator/FontSizePx", 13).toInt(), 18);
    s.targetMode = st.value("Translator/TargetMode", "auto").toString();
    return s;
}

void SelectionTranslator::saveSettings(const TranslatorSettings& s) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("GlobalTranslatorEnabled", s.enabled);
    st.setValue("Translator/OnSelect", s.triggerOnSelect);
    st.setValue("Translator/OnCopy", s.triggerOnCopy);
    st.setValue("Translator/OnPaste", s.triggerOnPaste);
    st.setValue("Translator/EdgeFadeZoom", s.edgeFadeZoom);
    st.setValue("Translator/OpacityPercent", s.opacityPercent);
    st.setValue("Translator/FontSizePx", s.fontSizePx);
    st.setValue("Translator/TargetMode", s.targetMode);
}

bool SelectionTranslator::loadEnabledSetting() {
    return loadSettings().enabled;
}

void SelectionTranslator::saveEnabledSetting(bool enabled) {
    TranslatorSettings s = loadSettings();
    s.enabled = enabled;
    saveSettings(s);
}

SelectionTranslator::SelectionTranslator(QObject* parent) : QObject(parent) {
    m_settings = loadSettings();
    m_badge = new TranslatorBadgeWidget();
    m_popup = new TranslatorPopupWidget();
    m_popup->applySettings(m_settings);

    connect(m_badge, &TranslatorBadgeWidget::clicked, this, &SelectionTranslator::onBadgeClicked);
    connect(m_badge, &TranslatorBadgeWidget::switchLayoutClicked, this, [this]() {
        if (m_switcher) m_switcher->convertSelectedTextInPlace();
    });
    connect(m_badge, &TranslatorBadgeWidget::aiFixClicked, this, [this]() {
        if (m_switcher) m_switcher->aiFixSelectedTextAsync();
    });
    connect(m_badge, &TranslatorBadgeWidget::disableRequested, this, [this]() { setEnabled(false); });
    connect(m_badge, &TranslatorBadgeWidget::openSettingsRequested, this, [this]() { openSettingsDialog(nullptr); });

    if (QClipboard* cb = QGuiApplication::clipboard()) {
        connect(cb, &QClipboard::dataChanged, this, [this]() {
            if (!m_settings.enabled || !m_settings.triggerOnCopy || m_internalCopyInFlight.load()) return;
            handleClipboardChanged(QCursor::pos(), false);
        });
    }

    m_lastClipSeq = GetClipboardSequenceNumber();
    m_releaseClock.start();
    m_lastProbeClock.start();
    m_lastBadgeClock.start();

    m_pollTimer = new QTimer(this);
    m_pollTimer->setInterval(45);
    connect(m_pollTimer, &QTimer::timeout, this, &SelectionTranslator::pollTick);

    if (m_settings.enabled) {
        m_prevLeftDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        m_pollTimer->start();
    }
}

SelectionTranslator::~SelectionTranslator() {
    if (m_pollTimer) m_pollTimer->stop();
    if (m_badge) m_badge->deleteLater();
    if (m_popup) m_popup->deleteLater();
}

void SelectionTranslator::updateSettings(const TranslatorSettings& s) {
    const bool enChanged = (m_settings.enabled != s.enabled);
    m_settings = s;
    saveSettings(m_settings);
    if (m_popup) m_popup->applySettings(m_settings);
    if (m_settings.enabled) {
        m_lastClipSeq = GetClipboardSequenceNumber();
        m_pollTimer->start();
    } else {
        m_pollTimer->stop();
        if (m_badge) m_badge->hide();
        if (m_popup) m_popup->hide();
    }
    if (enChanged) emit enabledChanged(m_settings.enabled);
    emit settingsChanged(m_settings);
}

void SelectionTranslator::setEnabled(bool enabled) {
    if (m_settings.enabled == enabled) return;
    TranslatorSettings s = m_settings;
    s.enabled = enabled;
    updateSettings(s);
}

void SelectionTranslator::translateTextNow(const QString& text, const QPoint& globalPos) {
    if (text.trimmed().isEmpty()) return;
    if (m_badge) m_badge->hide();
    if (m_popup) m_popup->openFromPoint(globalPos, text);
}

void SelectionTranslator::translateTextToRuNow(const QString& text, const QPoint& globalPos) {
    if (text.trimmed().isEmpty()) return;
    if (m_badge) m_badge->hide();
    if (m_popup) m_popup->openFromPoint(globalPos, text, false, QStringLiteral("ru"));
}

void SelectionTranslator::translateClipboardNow() {
    QString clipTxt;
    if (readClipboardUnicode(clipTxt) && !clipTxt.trimmed().isEmpty()) {
        translateTextNow(clipTxt.trimmed(), QCursor::pos());
    } else {
        translateTextNow("Буфер обмена пуст или не содержит текста. Скопируйте или выделите любой текст и повторите.", QCursor::pos());
    }
}

void SelectionTranslator::attachSwitcher(StereoSwitcherEngine* switcher) {
    m_switcher = switcher;
    if (m_switcher) {
        setSwitcherBridgeEnabled(m_switcher->settings().translatorBridgeEnabled);
        connect(m_switcher, &StereoSwitcherEngine::settingsChanged, this, [this](const StereoSwitcherSettings& s) {
            setSwitcherBridgeEnabled(s.translatorBridgeEnabled);
        });
        connect(m_switcher, &StereoSwitcherEngine::doubleCtrlTranslateToRu, this, [this](const QString& text, const QPoint& pos) {
            translateTextToRuNow(text, pos);
        });
    }
}

void SelectionTranslator::setSwitcherBridgeEnabled(bool enabled) {
    m_switcherBridgeEnabled = enabled;
    if (m_badge) m_badge->setShowSwitcherActions(enabled);
}

void SelectionTranslator::suppressClipboardNotificationsForMs(int ms) {
    g_suppressClipUntilMs.store(GetTickCount64() + static_cast<uint64_t>(qMax(0, ms)));
}

void SelectionTranslator::openSettingsDialog(QWidget* parentWindow) {
    QDialog dlg(parentWindow);
    dlg.setWindowFlags(dlg.windowFlags() | Qt::WindowStaysOnTopHint);
    dlg.setWindowTitle("Настройки переводчика StereoTweaker");
    dlg.setMinimumWidth(400);
    dlg.setStyleSheet(
        "QDialog { background-color: #181E29; color: #FFFFFF; }"
        "QLabel { color: #E8EEF7; font-size: 12px; }"
        "QCheckBox { color: #FFFFFF; font-size: 12px; spacing: 6px; }"
        "QComboBox, QSpinBox { background-color: rgba(255,255,255,0.08); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.16); border-radius: 5px; padding: 4px 8px; }"
        "QPushButton { background-color: #60CDFF; color: #001F2A; border: none; border-radius: 6px; padding: 6px 14px; font-weight: 700; }"
    );

    auto* vl = new QVBoxLayout(&dlg);
    vl->setContentsMargins(16, 14, 16, 14);
    vl->setSpacing(10);

    auto* enChk = new QCheckBox("Включить переводчик поверх всех окон", &dlg);
    enChk->setChecked(m_settings.enabled);
    auto* selChk = new QCheckBox("Показывать иконку при выделении текста мышью", &dlg);
    selChk->setChecked(m_settings.triggerOnSelect);
    auto* copyChk = new QCheckBox("Показывать иконку при копировании (Ctrl+C / ПКМ)", &dlg);
    copyChk->setChecked(m_settings.triggerOnCopy);
    auto* pasteChk = new QCheckBox("Показывать иконку при вставке (Ctrl+V / Shift+Insert)", &dlg);
    pasteChk->setChecked(m_settings.triggerOnPaste);
    auto* lensChk = new QCheckBox("Полупрозрачность краёв и мягкое увеличение в центре при прокрутке", &dlg);
    lensChk->setChecked(m_settings.edgeFadeZoom);

    vl->addWidget(enChk);
    vl->addWidget(selChk);
    vl->addWidget(copyChk);
    vl->addWidget(pasteChk);
    vl->addWidget(lensChk);

    auto* form = new QFormLayout();
    form->setSpacing(8);
    auto* opSlider = new QSlider(Qt::Horizontal, &dlg);
    opSlider->setRange(55, 98);
    opSlider->setValue(m_settings.opacityPercent);
    auto* opLbl = new QLabel(QString("%1%").arg(m_settings.opacityPercent), &dlg);
    auto* opRow = new QHBoxLayout();
    opRow->addWidget(opSlider, 1);
    opRow->addWidget(opLbl);
    connect(opSlider, &QSlider::valueChanged, opLbl, [opLbl](int v) { opLbl->setText(QString("%1%").arg(v)); });
    form->addRow("Непрозрачность окна:", opRow);

    auto* fontSpin = new QSpinBox(&dlg);
    fontSpin->setRange(11, 18);
    fontSpin->setValue(m_settings.fontSizePx);
    fontSpin->setSuffix(" px");
    form->addRow("Размер шрифта:", fontSpin);
    vl->addLayout(form);

    auto* btnRow = new QHBoxLayout();
    auto* testBtn = new QPushButton("Тест окна", &dlg);
    testBtn->setStyleSheet("QPushButton { background-color: rgba(180,160,255,0.22); color: #E2D9FF; border: 1px solid rgba(180,160,255,0.40); border-radius: 6px; padding: 6px 12px; font-weight: 600; }");
    auto* saveBtn = new QPushButton("Сохранить", &dlg);
    btnRow->addWidget(testBtn);
    btnRow->addStretch();
    btnRow->addWidget(saveBtn);
    vl->addLayout(btnRow);

    connect(testBtn, &QPushButton::clicked, this, [this]() {
        translateTextNow(
            "Hello! This is a translucent Windows 11 translation popup with smooth edge fading and subtle center zoom. "
            "Scroll gently up and down with your mouse wheel to watch lines smoothly fade near the top and bottom edges "
            "while lifting into sharp focus in the center. It always stays inside the screen and above all windows.",
            QCursor::pos());
    });
    connect(saveBtn, &QPushButton::clicked, &dlg, &QDialog::accept);

    if (dlg.exec() == QDialog::Accepted) {
        TranslatorSettings ns = m_settings;
        ns.enabled = enChk->isChecked();
        ns.triggerOnSelect = selChk->isChecked();
        ns.triggerOnCopy = copyChk->isChecked();
        ns.triggerOnPaste = pasteChk->isChecked();
        ns.edgeFadeZoom = lensChk->isChecked();
        ns.opacityPercent = opSlider->value();
        ns.fontSizePx = fontSpin->value();
        updateSettings(ns);
    }
}

bool SelectionTranslator::isPointInsideOwnUi(const QPoint& globalPos) const {
    if (m_badge && m_badge->isVisible() && m_badge->frameGeometry().contains(globalPos)) return true;
    if (m_popup && m_popup->isVisible() && m_popup->frameGeometry().contains(globalPos)) return true;
    return false;
}

bool SelectionTranslator::isExcludedWindow(void* hwndVoid) const {
    HWND hwnd = static_cast<HWND>(hwndVoid);
    if (!hwnd) return true;
    QString cls = getWindowClassStr(hwnd).toLower();
    if (cls.contains("consolewindow") || cls.contains("cascadia_hosting") ||
        cls.contains("virtualconsole") || cls.contains("mintty") ||
        cls.contains("putty") || cls.contains("xterm") ||
        cls == "progman" || cls == "workerw" || cls == "shell_traywnd") {
        return true;
    }
    return false;
}

bool SelectionTranslator::isCursorIBeam() const {
    CURSORINFO ci{};
    ci.cbSize = sizeof(ci);
    if (!GetCursorInfo(&ci) || !(ci.flags & CURSOR_SHOWING)) return false;
    static const HCURSOR kIBeam = LoadCursorW(nullptr, IDC_IBEAM);
    return ci.hCursor == kIBeam;
}

bool SelectionTranslator::isCursorOverTextTarget(const QPoint& globalPos) const {
    // 1. Системный текстовый курсор I-beam — самый надёжный признак наведения на текст в браузерах, редакторах и документах
    if (isCursorIBeam()) return true;

    // 2. Проверяем окно под курсором (переводим логические Qt-координаты в физические Win32)
    qreal dpr = 1.0;
    if (QScreen* scr = QGuiApplication::screenAt(globalPos)) dpr = scr->devicePixelRatio();
    POINT pt{ qRound(globalPos.x() * dpr), qRound(globalPos.y() * dpr) };
    HWND hUnder = WindowFromPoint(pt);
    if (!hUnder) return false;
    HWND root = GetAncestor(hUnder, GA_ROOT);
    if (isExcludedWindow(root) || isExcludedWindow(hUnder)) return false;

    const QString cls = getWindowClassStr(hUnder).toLower();
    // Явно не текст: рабочий стол, иконки папок, проводник, панель задач, кнопки
    if (cls.contains("syslistview") || cls.contains("directuihwnd") ||
        cls.contains("folderview") || cls.contains("shell_tray") ||
        cls == "progman" || cls == "workerw" || cls == "button") {
        return false;
    }
    // Явные текстовые поля Win32
    if (cls == "edit" || cls.contains("richedit") || cls.contains("scintilla")) {
        return true;
    }
    return false;
}

QString SelectionTranslator::tryReadLocalQtSelection() const {
    QWidget* fw = QApplication::focusWidget();
    if (!fw) return {};
    if (auto* tb = qobject_cast<QTextBrowser*>(fw)) {
        return tb->textCursor().selectedText().replace(QChar(0x2029), '\n').trimmed();
    }
    if (auto* te = qobject_cast<QTextEdit*>(fw)) {
        return te->textCursor().selectedText().replace(QChar(0x2029), '\n').trimmed();
    }
    if (auto* le = qobject_cast<QLineEdit*>(fw)) {
        return le->selectedText().trimmed();
    }
    if (auto* lbl = qobject_cast<QLabel*>(fw)) {
        if (lbl->hasSelectedText()) return lbl->selectedText().trimmed();
    }
    return {};
}

void SelectionTranslator::handleClipboardChanged(const QPoint& cursorPos, bool forceEvenIfSameSeq) {
    if (!m_settings.enabled || m_internalCopyInFlight.load()) return;
    if (GetTickCount64() < g_suppressClipUntilMs.load()) {
        m_lastClipSeq = GetClipboardSequenceNumber();
        return;
    }
    if (isPointInsideOwnUi(cursorPos)) return;

    const quint32 seq = GetClipboardSequenceNumber();
    if (!forceEvenIfSameSeq) {
        if (seq == m_lastClipSeq || seq == m_ignoreClipSeq) return;
        m_lastClipSeq = seq;
    }

    QString clipTxt;
    if (!readClipboardUnicode(clipTxt)) return;
    clipTxt = clipTxt.trimmed();
    if (clipTxt.size() < 2 || clipTxt.size() > 8000 || !hasAlphaChars(clipTxt)) return;

    if (m_lastBadgeClock.elapsed() < 120 && clipTxt == m_pendingText) return;
    m_lastBadgeClock.restart();
    m_pendingText = clipTxt;
    m_pendingPos = cursorPos;
    m_pendingOpposite = true;
    if (m_badge) m_badge->showAtCursor(cursorPos, true);
}

void SelectionTranslator::pollTick() {
    if (!m_settings.enabled || m_internalCopyInFlight.load()) return;

    const bool leftDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    const bool rightDown = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
    const bool ctrlDown = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool shiftDown = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    const bool vDown = (GetAsyncKeyState('V') & 0x8000) != 0;
    const bool insDown = (GetAsyncKeyState(VK_INSERT) & 0x8000) != 0;
    const bool pasteNow = (ctrlDown && vDown) || (shiftDown && insDown);
    const QPoint cursor = QCursor::pos();

    // Поддерживаем окно поверх всех окон, даже если пользователь переключился на браузер/документ
    if (m_popup && m_popup->isVisible() && m_popup->isPinned()) {
        SetWindowPos(reinterpret_cast<HWND>(m_popup->winId()), HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    if (leftDown && !m_prevLeftDown) {
        m_pressPos = cursor;
        if (!isPointInsideOwnUi(cursor)) {
            m_hasActiveSelection = false;
        }
        if (m_popup && m_popup->isVisible() && !m_popup->isPinned() && !m_popup->wasJustOpened() && !isPointInsideOwnUi(cursor)) {
            m_popup->closeSmoothly();
        }
        if (m_badge && m_badge->isVisible() && !isPointInsideOwnUi(cursor)) {
            m_badge->fadeOutAndHide();
        }
    }

    // При нажатии ПКМ показываем панель (Переводчик / Копировать / Вырезать / Раскладка / ИИ)
    // ТОЛЬКО если курсор реально на тексте (I-beam / текстовое поле) ИЛИ только что выделен текст!
    if (m_settings.enabled && rightDown && !m_prevRightDown && !isPointInsideOwnUi(cursor)) {
        HWND fgNow = GetForegroundWindow();
        const bool overText = isCursorOverTextTarget(cursor);
        const bool freshSel = m_hasActiveSelection && !m_pendingText.isEmpty() &&
                              m_releaseClock.elapsed() < 8000 &&
                              (m_selectionHwnd == nullptr || m_selectionHwnd == fgNow);
        if (freshSel) {
            m_pendingPos = cursor;
            m_pendingOpposite = true;
            if (m_badge) m_badge->showAtCursor(cursor, true);
        } else if (overText && !isExcludedWindow(fgNow)) {
            // Курсор на тексте (I-beam / поле ввода): показываем мини-панель, если есть текст в буфере или свежее выделение
            QString clipTxt;
            if (!m_pendingText.isEmpty() && m_releaseClock.elapsed() < 12000) {
                m_pendingPos = cursor;
                m_pendingOpposite = true;
                if (m_badge) m_badge->showAtCursor(cursor, true);
            } else if (readClipboardUnicode(clipTxt) && clipTxt.trimmed().size() >= 2 && hasAlphaChars(clipTxt)) {
                m_pendingText = clipTxt.trimmed();
                m_pendingPos = cursor;
                m_pendingOpposite = true;
                if (m_badge) m_badge->showAtCursor(cursor, true);
            }
        }
    }

    if (m_settings.triggerOnSelect && !leftDown && m_prevLeftDown) {
        if (!isPointInsideOwnUi(cursor)) {
            const int dist = (cursor - m_pressPos).manhattanLength();
            const bool isDragSelect = dist >= 10;
            const bool isDblClick = (m_releaseClock.elapsed() <= static_cast<qint64>(GetDoubleClickTime()) + 60) &&
                                    ((cursor - m_lastReleasePos).manhattanLength() <= 8);
            m_lastReleasePos = cursor;
            m_releaseClock.restart();

            if (isDragSelect || isDblClick) {
                QTimer::singleShot(75, this, [this, cursor]() {
                    handleSelectionGestureEnded(cursor);
                });
            }
        }
    }

    if (m_settings.triggerOnCopy) {
        handleClipboardChanged(cursor, false);
    }

    if (m_settings.triggerOnPaste && pasteNow && !m_prevPasteDown && !isPointInsideOwnUi(cursor)) {
        QTimer::singleShot(30, this, [this, cursor]() {
            handleClipboardChanged(cursor, true);
        });
    }

    m_prevLeftDown = leftDown;
    m_prevRightDown = rightDown;
    m_prevPasteDown = pasteNow;
}

void SelectionTranslator::handleSelectionGestureEnded(const QPoint& releasePos) {
    if (!m_settings.enabled || !m_settings.triggerOnSelect || m_internalCopyInFlight.load()) return;
    if (isPointInsideOwnUi(releasePos)) return;
    if (m_lastProbeClock.elapsed() < 260) return;

    DWORD fgPid = 0;
    HWND fgHwnd = GetForegroundWindow();
    if (fgHwnd) GetWindowThreadProcessId(fgHwnd, &fgPid);
    if (fgPid == GetCurrentProcessId()) {
        QString localSel = tryReadLocalQtSelection();
        if (localSel.size() >= 2 && hasAlphaChars(localSel)) {
            m_lastProbeClock.restart();
            m_pendingText = localSel;
            m_pendingPos = releasePos;
            m_pendingOpposite = true;
            m_hasActiveSelection = true;
            m_selectionAnchorPos = releasePos;
            m_selectionHwnd = fgHwnd;
            if (m_badge) m_badge->showAtCursor(releasePos, true);
        }
        return;
    }

    if (isExcludedWindow(fgHwnd)) return;

    if ((GetAsyncKeyState(VK_CONTROL) & 0x8000) || (GetAsyncKeyState(VK_MENU) & 0x8000) ||
        (GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
        return;
    }

    m_lastProbeClock.restart();
    captureSelectedTextAsync(releasePos);
}

void SelectionTranslator::captureSelectedTextAsync(const QPoint& releasePos) {
    if (m_internalCopyInFlight.exchange(true)) return;
    QPointer<SelectionTranslator> selfPtr = this;

    std::thread([selfPtr, releasePos]() {
        QString oldClip;
        bool hadOldText = readClipboardUnicode(oldClip);
        DWORD seqBefore = GetClipboardSequenceNumber();

        sendCtrlC();

        QString captured;
        bool changed = false;
        for (int i = 0; i < 14; ++i) {
            Sleep(16);
            if (GetClipboardSequenceNumber() != seqBefore) {
                changed = true;
                break;
            }
        }
        if (changed) {
            readClipboardUnicode(captured);
            captured = captured.trimmed();
            if (hadOldText) writeClipboardUnicode(oldClip);
        }
        DWORD seqAfter = GetClipboardSequenceNumber();

        QMetaObject::invokeMethod(qApp, [selfPtr, captured, releasePos, seqAfter]() {
            if (!selfPtr) return;
            selfPtr->m_ignoreClipSeq = seqAfter;
            selfPtr->m_lastClipSeq = seqAfter;
            selfPtr->m_internalCopyInFlight.store(false);
            if (!selfPtr->m_settings.enabled || !selfPtr->m_settings.triggerOnSelect) return;
            if (captured.size() >= 2 && captured.size() <= 8000 && hasAlphaChars(captured)) {
                selfPtr->m_pendingText = captured;
                selfPtr->m_pendingPos = releasePos;
                selfPtr->m_pendingOpposite = true;
                selfPtr->m_hasActiveSelection = true;
                selfPtr->m_selectionAnchorPos = releasePos;
                selfPtr->m_selectionHwnd = GetForegroundWindow();
                selfPtr->m_lastBadgeClock.restart();
                if (selfPtr->m_badge) selfPtr->m_badge->showAtCursor(releasePos, true);
            }
        }, Qt::QueuedConnection);
    }).detach();
}

void SelectionTranslator::onBadgeClicked() {
    if (m_pendingText.isEmpty()) return;
    if (m_popup) {
        m_popup->openFromPoint(m_pendingPos, m_pendingText, m_pendingOpposite);
    }
}
