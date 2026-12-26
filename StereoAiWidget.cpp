#include "StereoAiWidget.h"
#include "AiAssistant.h"
#include "HermesAgentBridge.h"
#include "AppLogger.h"
#include "StereoTts.h"
#include <QApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QEasingCurve>
#include <QFile>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QProcess>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QSystemTrayIcon>
#include <QTextBrowser>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QtMath>
#include <thread>
#include <memory>
#include <functional>
#include <windows.h>
#include <mmsystem.h>
#include <winhttp.h>
#include <QCalendarWidget>
#include <QTimeZone>
#include <QDialog>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QSpinBox>
#include <QTimeEdit>
#include <QListWidget>
#include <QUuid>
#include <QStandardPaths>
#include <QCryptographicHash>


// Тонкое свечение на краю экрана (слева, справа или сверху), куда залетел помощник
class EdgeGlowStripWidget : public QWidget {
public:
    explicit EdgeGlowStripWidget(QWidget* parent = nullptr)
        : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus) {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setMouseTracking(true);
        setCursor(Qt::PointingHandCursor);
        resize(14, 108);
        m_animTimer = new QTimer(this);
        m_animTimer->setInterval(33);
        connect(m_animTimer, &QTimer::timeout, this, [this]() {
            if (!isVisible()) return;
            m_phase += 0.08;
            update();
        });
    }

    int edgeMode = 1; // 0=Left, 1=Right, 2=Top
    std::function<void()> onHoverWake;

    void showAtEdge(const QRect& screenAvail, int centerCoord, int mode) {
        edgeMode = mode;
        if (edgeMode == 2) {
            setFixedSize(116, 14);
            int x = qBound(screenAvail.left() + 24, centerCoord - width() / 2, screenAvail.right() - width() - 24);
            int y = screenAvail.top();
            move(x, y);
        } else {
            setFixedSize(14, 108);
            int y = qBound(screenAvail.top() + 24, centerCoord - height() / 2, screenAvail.bottom() - height() - 24);
            int x = (edgeMode == 1) ? (screenAvail.right() - width() + 1) : screenAvail.left();
            move(x, y);
        }
        show();
        raise();
        SetWindowPos(reinterpret_cast<HWND>(winId()), HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        if (!m_animTimer->isActive()) m_animTimer->start();
    }

    void ensureTopmost() {
        if (!isVisible()) return;
        SetWindowPos(reinterpret_cast<HWND>(winId()), HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    void hideGlow() {
        if (m_animTimer) m_animTimer->stop();
        hide();
    }

protected:
    void enterEvent(QEnterEvent*) override {
        if (onHoverWake) onHoverWake();
    }
    void mousePressEvent(QMouseEvent*) override {
        if (onHoverWake) onHoverWake();
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        // Невидимая подложка alpha=1 гарантирует 100% приём наведения мыши по всей площади полоски
        p.fillRect(rect(), QColor(0, 0, 0, 1));
        const qreal pulse = 0.60 + 0.40 * qSin(m_phase);
        p.setPen(Qt::NoPen);

        if (edgeMode == 2) {
            // Верхний край экрана (горизонтальное свечение вниз)
            QLinearGradient g(0, 0, 0, height());
            g.setColorAt(0.0, QColor(96, 205, 255, int(235 * pulse)));
            g.setColorAt(0.45, QColor(42, 157, 244, int(150 * pulse)));
            g.setColorAt(1.0, QColor(96, 205, 255, 0));
            p.setBrush(g);
            p.drawRoundedRect(rect().adjusted(6, 0, -6, 0), 6, 6);

            QLinearGradient core(12, 0, width() - 12, 0);
            core.setColorAt(0.0, QColor(180, 238, 255, 0));
            core.setColorAt(0.5, QColor(220, 248, 255, int(248 * pulse)));
            core.setColorAt(1.0, QColor(180, 238, 255, 0));
            p.setBrush(core);
            p.drawRoundedRect(QRectF(12, 0, width() - 24, 3.5), 1.8, 1.8);
        } else {
            const bool rightEdge = (edgeMode == 1);
            QLinearGradient g(rightEdge ? QPointF(width(), 0) : QPointF(0, 0),
                              rightEdge ? QPointF(0, 0) : QPointF(width(), 0));
            g.setColorAt(0.0, QColor(96, 205, 255, int(230 * pulse)));
            g.setColorAt(0.45, QColor(42, 157, 244, int(145 * pulse)));
            g.setColorAt(1.0, QColor(96, 205, 255, 0));
            p.setBrush(g);
            p.drawRoundedRect(rect().adjusted(0, 6, 0, -6), 6, 6);

            QLinearGradient core(0, 12, 0, height() - 12);
            core.setColorAt(0.0, QColor(180, 238, 255, 0));
            core.setColorAt(0.5, QColor(220, 248, 255, int(245 * pulse)));
            core.setColorAt(1.0, QColor(180, 238, 255, 0));
            p.setBrush(core);
            QRectF cr = rightEdge ? QRectF(width() - 3.5, 12, 3.5, height() - 24) : QRectF(0, 12, 3.5, height() - 24);
            p.drawRoundedRect(cr, 1.8, 1.8);
        }
    }

private:
    QTimer* m_animTimer = nullptr;
    qreal m_phase = 0.0;
};

// Периодическая плавающая плашка с предложениями (поддержка картинки и кнопки со ссылкой)
class PromoToastWidget : public QWidget {
public:
    explicit PromoToastWidget(QWidget* parent = nullptr)
        : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus) {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setFixedSize(390, 124);

        auto* outer = new QHBoxLayout(this);
        outer->setContentsMargins(14, 12, 14, 12);
        outer->setSpacing(12);

        m_imgLbl = new QLabel(this);
        m_imgLbl->setFixedSize(78, 78);
        m_imgLbl->setAlignment(Qt::AlignCenter);
        m_imgLbl->setStyleSheet("background:rgba(96,205,255,0.10);border:1px solid rgba(96,205,255,0.32);border-radius:10px;");
        m_imgLbl->hide();
        outer->addWidget(m_imgLbl, 0, Qt::AlignVCenter);

        auto* lay = new QVBoxLayout();
        lay->setContentsMargins(0, 0, 0, 0);
        lay->setSpacing(5);

        auto* top = new QHBoxLayout();
        m_badgeLbl = new QLabel("✦ STEREO AGENT", this);
        m_badgeLbl->setStyleSheet("color:#60CDFF;font-size:10.5px;font-weight:700;letter-spacing:1.2px;");
        auto* closeBtn = new QPushButton("×", this);
        closeBtn->setFixedSize(22, 22);
        closeBtn->setCursor(Qt::PointingHandCursor);
        closeBtn->setStyleSheet("QPushButton{background:rgba(255,255,255,0.08);color:#DCEEFF;border:none;border-radius:11px;font-size:14px;font-weight:700;}QPushButton:hover{background:rgba(255,110,125,0.38);color:#fff;}");
        connect(closeBtn, &QPushButton::clicked, this, [this]{ fadeOut(); });
        top->addWidget(m_badgeLbl);
        top->addStretch();
        top->addWidget(closeBtn);
        lay->addLayout(top);

        m_msgLbl = new QLabel(this);
        m_msgLbl->setWordWrap(true);
        m_msgLbl->setStyleSheet("color:#F0F7FF;font-size:12px;font-weight:500;");
        lay->addWidget(m_msgLbl, 1);

        auto* btnRow = new QHBoxLayout();
        m_actionBtn = new QPushButton("Подробнее ↗", this);
        m_actionBtn->setCursor(Qt::PointingHandCursor);
        m_actionBtn->setStyleSheet(
            "QPushButton{background:rgba(96,205,255,0.22);color:#E8F7FF;border:1px solid rgba(96,205,255,0.55);"
            "border-radius:7px;padding:4px 12px;font-size:11.5px;font-weight:700;}"
            "QPushButton:hover{background:#60CDFF;color:#001F2A;}");
        connect(m_actionBtn, &QPushButton::clicked, this, [this]{
            if (!m_clickUrl.isEmpty()) QDesktopServices::openUrl(QUrl(m_clickUrl));
            fadeOut();
        });
        m_actionBtn->hide();
        btnRow->addWidget(m_actionBtn);
        btnRow->addStretch();
        lay->addLayout(btnRow);

        outer->addLayout(lay, 1);

        m_hideTimer = new QTimer(this);
        m_hideTimer->setSingleShot(true);
        connect(m_hideTimer, &QTimer::timeout, this, [this]{ fadeOut(); });
    }

    void applyPixmapRounded(const QPixmap& raw) {
        if (raw.isNull() || !m_imgLbl) {
            if (m_imgLbl) m_imgLbl->hide();
            return;
        }
        QPixmap scaled = raw.scaled(76, 76, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        QPixmap rounded(76, 76);
        rounded.fill(Qt::transparent);
        QPainter p(&rounded);
        p.setRenderHint(QPainter::Antialiasing, true);
        QPainterPath path;
        path.addRoundedRect(QRectF(0, 0, 76, 76), 9, 9);
        p.setClipPath(path);
        p.drawPixmap((76 - scaled.width()) / 2, (76 - scaled.height()) / 2, scaled);
        m_imgLbl->setPixmap(rounded);
        m_imgLbl->show();
    }

    void showMessage(const QString& text, int durationSec, const QString& url,
                     const QString& headerTitle = QString("✦ STEREO AGENT"),
                     const QString& imagePath = QString(), const QString& buttonText = QString()) {
        if (m_badgeLbl) m_badgeLbl->setText(headerTitle);
        m_msgLbl->setText(text);
        m_clickUrl = url.trimmed();

        const bool hasBtn = !m_clickUrl.isEmpty();
        if (m_actionBtn) {
            if (hasBtn) {
                m_actionBtn->setText(buttonText.trimmed().isEmpty() ? QString("Подробнее ↗") : buttonText.trimmed());
                m_actionBtn->show();
            } else {
                m_actionBtn->hide();
            }
        }

        const QString img = imagePath.trimmed();
        bool hasImg = false;
        if (!img.isEmpty()) {
            if (img.startsWith("http://", Qt::CaseInsensitive) || img.startsWith("https://", Qt::CaseInsensitive)) {
                const QString hash = QString::fromLatin1(QCryptographicHash::hash(img.toUtf8(), QCryptographicHash::Md5).toHex());
                const QString cacheFile = QDir::tempPath() + "/st_promo_" + hash + ".img";
                if (QFileInfo::exists(cacheFile)) {
                    QPixmap pm(cacheFile);
                    if (!pm.isNull()) { applyPixmapRounded(pm); hasImg = true; }
                } else {
                    m_imgLbl->hide();
                    QPointer<PromoToastWidget> selfPtr = this;
                    std::thread([selfPtr, img, cacheFile]() {
                        QProcess proc;
                        proc.start("curl.exe", {"-sL", "--max-time", "5", "-o", cacheFile, img});
                        if (proc.waitForFinished(6000) && proc.exitCode() == 0 && QFileInfo::exists(cacheFile)) {
                            QMetaObject::invokeMethod(qApp, [selfPtr, cacheFile]() {
                                if (!selfPtr) return;
                                QPixmap pm(cacheFile);
                                if (!pm.isNull()) selfPtr->applyPixmapRounded(pm);
                            }, Qt::QueuedConnection);
                        }
                    }).detach();
                }
            } else if (QFileInfo::exists(img)) {
                QPixmap pm(img);
                if (!pm.isNull()) { applyPixmapRounded(pm); hasImg = true; }
            }
        }
        if (!hasImg && m_imgLbl) m_imgLbl->hide();

        const int w = hasImg ? 428 : 374;
        const int h = (hasBtn || hasImg) ? 132 : 108;
        setFixedSize(w, h);
        setCursor(m_clickUrl.isEmpty() ? Qt::ArrowCursor : Qt::PointingHandCursor);

        QScreen* scr = QGuiApplication::primaryScreen();
        QRect a = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);
        QRect endR(a.right() - width() - 18, a.bottom() - height() - 18, width(), height());
        QRect startR(a.right() + 20, endR.y(), width(), height());

        setGeometry(startR);
        setWindowOpacity(0.0);
        show();
        SetWindowPos(reinterpret_cast<HWND>(winId()), HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);

        auto* slide = new QPropertyAnimation(this, "geometry", this);
        slide->setDuration(380);
        slide->setStartValue(startR);
        slide->setEndValue(endR);
        slide->setEasingCurve(QEasingCurve::OutCubic);
        slide->start(QAbstractAnimation::DeleteWhenStopped);

        auto* fade = new QPropertyAnimation(this, "windowOpacity", this);
        fade->setDuration(320);
        fade->setStartValue(0.0);
        fade->setEndValue(1.0);
        fade->setEasingCurve(QEasingCurve::OutCubic);
        fade->start(QAbstractAnimation::DeleteWhenStopped);

        m_hideTimer->start(qBound(3, durationSec, 120) * 1000);
    }

    void fadeOut() {
        m_hideTimer->stop();
        if (!isVisible()) return;
        auto* fade = new QPropertyAnimation(this, "windowOpacity", this);
        fade->setDuration(300);
        fade->setStartValue(windowOpacity());
        fade->setEndValue(0.0);
        fade->setEasingCurve(QEasingCurve::InCubic);
        connect(fade, &QPropertyAnimation::finished, this, [this]{ hide(); });
        fade->start(QAbstractAnimation::DeleteWhenStopped);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        QRectF r = QRectF(rect()).adjusted(2, 2, -2, -2);
        QLinearGradient bg(r.topLeft(), r.bottomRight());
        bg.setColorAt(0.0, QColor(18, 30, 56, 242));
        bg.setColorAt(1.0, QColor(10, 16, 32, 248));
        p.setBrush(bg);
        p.setPen(QPen(QColor(96, 205, 255, 165), 1.4));
        p.drawRoundedRect(r, 14, 14);

        p.setPen(Qt::NoPen);
        p.setBrush(QColor(96, 205, 255, 190));
        p.drawRoundedRect(QRectF(r.left() + 1, r.top() + 14, 3.2, r.height() - 28), 1.6, 1.6);
    }

    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton) {
            if (!m_clickUrl.isEmpty()) {
                QDesktopServices::openUrl(QUrl(m_clickUrl));
            }
            fadeOut();
            return;
        }
        QWidget::mousePressEvent(e);
    }

private:
    QLabel* m_imgLbl = nullptr;
    QLabel* m_badgeLbl = nullptr;
    QLabel* m_msgLbl = nullptr;
    QPushButton* m_actionBtn = nullptr;
    QString m_clickUrl;
    QTimer* m_hideTimer = nullptr;
};

// Кастомная 3D-капсула управления музыкой (плавный векторный переворот Play <-> Pause + выезд Prev/Next + название трека)
class MediaFlipWidget : public QWidget {
public:
    explicit MediaFlipWidget(QWidget* parent = nullptr) : QWidget(parent) {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus);
        setMouseTracking(true);
        setCursor(Qt::PointingHandCursor);
        resize(228, 104);
    }

    qreal opacityFactor = 0.0;
    qreal sideSlide = 0.0;     // 0..1 выезд Prev/Next
    qreal flipProgress = 0.0;  // 0..1 3D-переворот
    qreal phase = 0.0;
    bool isPlaying = true;
    QString trackTitle;
    int hoverBtn = 0;          // 0=none, 1=prev, 2=play, 3=next, 4=close
    int pressedBtn = 0;

    std::function<void()> onPrev;
    std::function<void()> onPlayPause;
    std::function<void()> onNext;
    std::function<void()> onClose;

    QRectF pillRect() const { return QRectF(6, 2, width() - 12, 24); }
    QRectF closeRect() const { return QRectF(width() - 28, 4, 20, 20); }
    QRectF centerRect() const { return QRectF(86, 34, 56, 56); }
    QRectF prevRect() const {
        const qreal d = 48.0 * sideSlide;
        return QRectF(95 - d, 43, 38, 38);
    }
    QRectF nextRect() const {
        const qreal d = 48.0 * sideSlide;
        return QRectF(95 + d, 43, 38, 38);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        if (opacityFactor <= 0.01) return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);
        p.setOpacity(qBound(0.0, opacityFactor, 1.0));

        // 0. Анимированная бегущая строка названия музыки + кнопка «✕» в стиле Windows 11
        {
            const QRectF pill = pillRect();
            p.setBrush(QColor(32, 32, 32, 232));
            p.setPen(QPen(QColor(255, 255, 255, 36), 1.0));
            p.drawRoundedRect(pill, 12, 12);

            // Пульсирующая нота слева
            const qreal notePulse = 0.65 + 0.35 * qSin(phase * 2.2);
            p.setPen(QColor(96, 205, 255, int(255 * notePulse)));
            QFont nf("Segoe UI Variable", 9, QFont::Bold);
            nf.setPixelSize(11);
            p.setFont(nf);
            p.drawText(QRectF(pill.left() + 7, pill.top(), 14, pill.height()), Qt::AlignCenter, "♪");

            // Анимированный текст названия трека (плавный marquee)
            const QRectF textClip(pill.left() + 22, pill.top(), pill.width() - 48, pill.height());
            p.save();
            p.setClipRect(textClip);
            QFont tf("Segoe UI Variable", 8, QFont::DemiBold);
            tf.setPixelSize(10.5);
            p.setFont(tf);
            p.setPen(QColor("#F3F3F3"));
            const QString txt = trackTitle.trimmed().isEmpty() ? "Аудиоплеер" : trackTitle.trimmed();
            const QFontMetrics fm(tf);
            const int tw = fm.horizontalAdvance(txt);
            if (tw > int(textClip.width())) {
                const int gap = 36;
                const int cycle = tw + gap;
                const qreal offset = std::fmod(phase * 14.0, qreal(cycle));
                const qreal x1 = textClip.left() - offset;
                p.drawText(QRectF(x1, textClip.top(), tw + 8, textClip.height()), Qt::AlignVCenter | Qt::AlignLeft, txt);
                p.drawText(QRectF(x1 + cycle, textClip.top(), tw + 8, textClip.height()), Qt::AlignVCenter | Qt::AlignLeft, txt);
            } else {
                const qreal drift = 3.0 * qSin(phase * 0.9);
                p.drawText(textClip.translated(drift, 0), Qt::AlignCenter, txt);
            }
            p.restore();

            // Кнопка крестик «✕» справа
            const QRectF cr = closeRect();
            const bool hovClose = (hoverBtn == 4);
            const bool prsClose = (pressedBtn == 4);
            p.setBrush(prsClose ? QColor(196, 43, 28, 255)
                     : hovClose ? QColor(196, 43, 28, 215)
                                : QColor(255, 255, 255, 18));
            p.setPen(Qt::NoPen);
            p.drawEllipse(cr);
            p.setPen(QPen(hovClose ? QColor("#FFFFFF") : QColor(235, 235, 235, 210), 1.5, Qt::SolidLine, Qt::RoundCap));
            const QPointF cc = cr.center();
            p.drawLine(QPointF(cc.x() - 3.6, cc.y() - 3.6), QPointF(cc.x() + 3.6, cc.y() + 3.6));
            p.drawLine(QPointF(cc.x() + 3.6, cc.y() - 3.6), QPointF(cc.x() - 3.6, cc.y() + 3.6));
        }

        // 1. Боковые кнопки Prev / Next
        if (sideSlide > 0.05) {
            auto drawSide = [&](const QRectF& r, bool isPrev, bool hovered, bool pressed) {
                p.save();
                const qreal sc = pressed ? 0.88 : (hovered ? 1.08 : 1.0);
                p.translate(r.center());
                p.scale(sc, sc);
                p.translate(-r.center());
                p.setOpacity(qBound(0.0, opacityFactor * sideSlide, 1.0));

                QRadialGradient bg(r.center() - QPointF(5, 6), r.width() * 0.72);
                bg.setColorAt(0.0, hovered ? QColor(80, 175, 255, 220) : QColor(36, 72, 130, 215));
                bg.setColorAt(1.0, QColor(12, 24, 52, 232));
                p.setBrush(bg);
                p.setPen(QPen(hovered ? QColor(255, 255, 255, 235) : QColor(110, 210, 255, 170), 1.4));
                p.drawEllipse(r);

                p.setPen(Qt::NoPen);
                p.setBrush(QColor(235, 248, 255));
                const QPointF c = r.center();
                if (isPrev) {
                    p.drawRoundedRect(QRectF(c.x() - 7.5, c.y() - 5.5, 2.5, 11.0), 1.0, 1.0);
                    QPolygonF tri;
                    tri << QPointF(c.x() + 6.5, c.y() - 6.0)
                        << QPointF(c.x() - 3.5, c.y())
                        << QPointF(c.x() + 6.5, c.y() + 6.0);
                    p.drawPolygon(tri);
                } else {
                    p.drawRoundedRect(QRectF(c.x() + 5.0, c.y() - 5.5, 2.5, 11.0), 1.0, 1.0);
                    QPolygonF tri;
                    tri << QPointF(c.x() - 6.5, c.y() - 6.0)
                        << QPointF(c.x() + 3.5, c.y())
                        << QPointF(c.x() - 6.5, c.y() + 6.0);
                    p.drawPolygon(tri);
                }
                p.restore();
            };
            drawSide(prevRect(), true, hoverBtn == 1, pressedBtn == 1);
            drawSide(nextRect(), false, hoverBtn == 3, pressedBtn == 3);
        }

        // 2. Центральная 3D-кнопка Play/Pause с плавным переворотом вокруг вертикальной оси
        const QRectF cr = centerRect();
        const QPointF c = cr.center();
        const qreal flipCos = qCos(flipProgress * M_PI);
        const qreal sx = qMax(0.08, qAbs(flipCos));
        const qreal pressScale = (pressedBtn == 2) ? 0.90 : ((hoverBtn == 2) ? 1.07 : 1.0);
        const qreal breath = 1.0 + 0.03 * qSin(phase * 1.4);

        // мягкое внешнее свечение
        QRadialGradient glow(c, cr.width() * 0.68);
        glow.setColorAt(0.0, QColor(96, 205, 255, hoverBtn == 2 ? 120 : 80));
        glow.setColorAt(1.0, QColor(96, 205, 255, 0));
        p.setBrush(glow);
        p.setPen(Qt::NoPen);
        p.drawEllipse(c, cr.width() * 0.68, cr.height() * 0.68);

        p.save();
        p.translate(c);
        p.scale(sx * pressScale * breath, pressScale * breath);

        // 3D-диск с подвижным бликом
        const qreal r = cr.width() * 0.5;
        QRadialGradient sphere(QPointF(-r * 0.28 + 6.0 * (1.0 - sx), -r * 0.32), r * 1.25);
        sphere.setColorAt(0.0, QColor(175, 238, 255, 245));
        sphere.setColorAt(0.45, QColor(36, 118, 224, 242));
        sphere.setColorAt(1.0, QColor(10, 26, 66, 248));
        p.setBrush(sphere);
        p.setPen(QPen(hoverBtn == 2 ? QColor(255, 255, 255, 245) : QColor(150, 230, 255, 220), 2.0));
        p.drawEllipse(QPointF(0, 0), r, r);

        // верхний стеклянный блик
        QLinearGradient spec(QPointF(0, -r + 3), QPointF(0, -2));
        spec.setColorAt(0.0, QColor(255, 255, 255, 115));
        spec.setColorAt(1.0, QColor(255, 255, 255, 0));
        p.setBrush(spec);
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPointF(0, -r * 0.42), r * 0.58, r * 0.28);

        // чёткая векторная иконка Pause / Play
        p.setBrush(QColor(255, 255, 255, 248));
        if (isPlaying) {
            p.drawRoundedRect(QRectF(-8.5, -10.0, 5.8, 20.0), 2.2, 2.2);
            p.drawRoundedRect(QRectF(2.7, -10.0, 5.8, 20.0), 2.2, 2.2);
        } else {
            QPolygonF play;
            play << QPointF(-6.5, -10.5)
                 << QPointF(10.5, 0.0)
                 << QPointF(-6.5, 10.5);
            p.drawPolygon(play);
        }
        p.restore();
    }

    int hitTest(const QPointF& pos) const {
        if (closeRect().contains(pos)) return 4;
        if (centerRect().contains(pos)) return 2;
        if (sideSlide > 0.2 && prevRect().contains(pos)) return 1;
        if (sideSlide > 0.2 && nextRect().contains(pos)) return 3;
        return 0;
    }

    void mouseMoveEvent(QMouseEvent* e) override {
        const int h = hitTest(e->position());
        if (h != hoverBtn) { hoverBtn = h; update(); }
    }
    void leaveEvent(QEvent*) override {
        if (hoverBtn != 0 || pressedBtn != 0) { hoverBtn = 0; pressedBtn = 0; update(); }
    }
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() != Qt::LeftButton) return;
        pressedBtn = hitTest(e->position());
        update();
    }
    void mouseReleaseEvent(QMouseEvent* e) override {
        const int h = hitTest(e->position());
        const int pBtn = pressedBtn;
        pressedBtn = 0;
        if (e->button() == Qt::LeftButton && h == pBtn && h != 0) {
            if (h == 1 && onPrev) onPrev();
            else if (h == 2 && onPlayPause) onPlayPause();
            else if (h == 3 && onNext) onNext();
            else if (h == 4 && onClose) onClose();
        }
        update();
    }
};

// Красивая анимированная векторная кнопка микрофона (плавные пульсирующие волны 60 fps)
class AnimatedMicButton : public QPushButton {
public:
    explicit AnimatedMicButton(QWidget* parent = nullptr) : QPushButton(parent) {
        setFixedSize(40, 40);
        setCursor(Qt::PointingHandCursor);
        setToolTip("Голосовой ввод (нажмите и говорите)");
        setFlat(true);
        setStyleSheet("QPushButton{background:transparent;border:none;}");
        m_timer = new QTimer(this);
        m_timer->setInterval(16);
        connect(m_timer, &QTimer::timeout, this, [this]{
            m_phase += m_recording ? 0.14 : (m_hovered ? 0.08 : 0.04);
            update();
        });
        m_timer->start();
    }
    void setRecording(bool on) { m_recording = on; update(); }
protected:
    void enterEvent(QEnterEvent* e) override { m_hovered = true; QPushButton::enterEvent(e); }
    void leaveEvent(QEvent* e) override { m_hovered = false; QPushButton::leaveEvent(e); }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QPointF c = QRectF(rect()).center();
        const qreal pulse = 0.5 + 0.5 * qSin(m_phase);

        // Внешние пульсирующие волны
        if (m_hovered || m_recording) {
            const qreal r1 = 15.0 + 4.5 * pulse;
            QColor ringCol = m_recording ? QColor(255, 95, 115, int(130 * (1.0 - pulse * 0.6)))
                                         : QColor(96, 205, 255, int(115 * (1.0 - pulse * 0.6)));
            p.setPen(QPen(ringCol, 1.8));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(c, r1, r1);
        } else {
            const qreal r0 = 15.0 + 2.2 * pulse;
            p.setPen(QPen(QColor(96, 205, 255, int(55 + 45 * pulse)), 1.2));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(c, r0, r0);
        }

        // Объёмный круг-основа
        const qreal R = m_hovered ? 15.5 : 14.5;
        QRadialGradient bg(c + QPointF(-4, -5), R * 1.4);
        if (m_recording) {
            bg.setColorAt(0.0, QColor(255, 140, 155, 245));
            bg.setColorAt(1.0, QColor(150, 28, 48, 245));
        } else {
            bg.setColorAt(0.0, m_hovered ? QColor(120, 220, 255, 245) : QColor(78, 175, 245, 230));
            bg.setColorAt(1.0, QColor(18, 52, 112, 240));
        }
        p.setBrush(bg);
        p.setPen(QPen(m_recording ? QColor(255, 190, 200, 220) : QColor(165, 235, 255, m_hovered ? 235 : 175), 1.4));
        p.drawEllipse(c, R, R);

        // Векторный микрофон (капсула + дуга + стойка)
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 248));
        p.drawRoundedRect(QRectF(c.x() - 3.2, c.y() - 7.8, 6.4, 10.2), 3.2, 3.2);
        p.setPen(QPen(QColor(255, 255, 255, 235), 1.6, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawArc(QRectF(c.x() - 5.8, c.y() - 4.0, 11.6, 9.2), 0, -180 * 16);
        p.drawLine(QPointF(c.x(), c.y() + 5.2), QPointF(c.x(), c.y() + 8.0));
        p.drawLine(QPointF(c.x() - 3.2, c.y() + 8.0), QPointF(c.x() + 3.2, c.y() + 8.0));
    }
private:
    QTimer* m_timer = nullptr;
    qreal m_phase = 0.0;
    bool m_hovered = false;
    bool m_recording = false;
};

static const QSize kChat(400, 480);
static const int kHotkeyId = 0x57A1;

static QString defaultSystemPrompt() {
    return "Ты — Stereo Agent, краткий умный помощник в Windows 11. Отвечай по-русски, 1–3 предложения.";
}

static QIcon makeAgentTrayIcon(qreal phase = 0.7) {
    QPixmap pm(128, 128);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    StereoAiOrb::drawOrb(p, QRectF(0, 0, 128, 128), phase);
    return QIcon(pm);
}

StereoAgentSettings StereoAiWidget::loadSettings() {
    QSettings s;
    StereoAgentSettings cfg;
    cfg.autoExpandOnDrop = s.value("StereoAgent/AutoExpandOnDrop", true).toBool();
    cfg.soundCue = s.value("StereoAgent/SoundCue", true).toBool();
    cfg.cueStyle = qBound(0, s.value("StereoAgent/CueStyle", 0).toInt(), 2);
    cfg.escCloses = s.value("StereoAgent/EscCloses", true).toBool();
    cfg.globalHotkey = s.value("StereoAgent/GlobalHotkey", true).toBool();
    cfg.hotkeyPreset = qBound(0, s.value("StereoAgent/HotkeyPreset", 0).toInt(), 8);
    cfg.orbSize = qBound(88, s.value("StereoAgent/OrbSize", 116).toInt(), 156);
    cfg.orbColorTheme = qBound(0, s.value("StereoAgent/OrbColorTheme", 0).toInt(), 4);
    cfg.hourlyChimeEnabled = s.value("StereoAgent/HourlyChime", true).toBool();
    cfg.pomodoroMinutes = qBound(5, s.value("StereoAgent/PomodoroMinutes", 25).toInt(), 90);
    cfg.ttsEnabled = s.value("StereoTts/Enabled", true).toBool();
    cfg.ttsRate = qBound(-10, s.value("StereoTts/Rate", 0).toInt(), 10);
    cfg.showTrayIcon = s.value("StereoAgent/ShowTrayIcon", true).toBool();
    cfg.mediaButtonEnabled = s.value("StereoAgent/MediaButtonEnabled", true).toBool();
    cfg.autoHideEnabled = s.value("StereoAgent/AutoHideEnabled", true).toBool();
    cfg.autoHideSeconds = qBound(5, s.value("StereoAgent/AutoHideSeconds", 15).toInt(), 300);
    cfg.hotCornerEnabled = s.value("StereoAgent/HotCornerEnabled", true).toBool();
    cfg.hotCornerHoldMs = qBound(200, s.value("StereoAgent/HotCornerHoldMs", 700).toInt(), 3000);
    cfg.micDevice = s.value("StereoAgent/MicDevice", "").toString();
    cfg.systemPrompt = s.value("StereoAgent/SystemPrompt", defaultSystemPrompt()).toString();
    return cfg;
}

void StereoAiWidget::saveSettings(const StereoAgentSettings& cfg) {
    QSettings s;
    s.setValue("StereoAgent/AutoExpandOnDrop", cfg.autoExpandOnDrop);
    s.setValue("StereoAgent/SoundCue", cfg.soundCue);
    s.setValue("StereoAgent/CueStyle", cfg.cueStyle);
    s.setValue("StereoAgent/EscCloses", cfg.escCloses);
    s.setValue("StereoAgent/GlobalHotkey", cfg.globalHotkey);
    s.setValue("StereoAgent/HotkeyPreset", cfg.hotkeyPreset);
    s.setValue("StereoAgent/OrbSize", cfg.orbSize);
    s.setValue("StereoAgent/OrbColorTheme", qBound(0, cfg.orbColorTheme, 4));
    s.setValue("StereoAgent/HourlyChime", cfg.hourlyChimeEnabled);
    s.setValue("StereoAgent/PomodoroMinutes", qBound(5, cfg.pomodoroMinutes, 90));
    s.setValue("StereoTts/Enabled", cfg.ttsEnabled);
    s.setValue("StereoTts/Rate", cfg.ttsRate);
    s.setValue("StereoAgent/ShowTrayIcon", cfg.showTrayIcon);
    s.setValue("StereoAgent/MediaButtonEnabled", cfg.mediaButtonEnabled);
    s.setValue("StereoAgent/AutoHideEnabled", cfg.autoHideEnabled);
    s.setValue("StereoAgent/AutoHideSeconds", qBound(5, cfg.autoHideSeconds, 300));
    s.setValue("StereoAgent/HotCornerEnabled", cfg.hotCornerEnabled);
    s.setValue("StereoAgent/HotCornerHoldMs", qBound(200, cfg.hotCornerHoldMs, 3000));
    s.setValue("StereoAgent/MicDevice", cfg.micDevice);
    s.setValue("StereoAgent/SystemPrompt", cfg.systemPrompt.trimmed().isEmpty() ? defaultSystemPrompt() : cfg.systemPrompt);
}

StereoPromoToastSettings StereoAiWidget::loadPromoToastSettings() {
    QSettings s("StereoTipLab", "StereoTweaker");
    StereoPromoToastSettings p;
    p.enabled = s.value("PromoToast/Enabled", false).toBool();
    p.intervalSeconds = qBound(10, s.value("PromoToast/IntervalSec", 300).toInt(), 36000);
    p.durationSeconds = qBound(3, s.value("PromoToast/DurationSec", 8).toInt(), 120);
    p.clickUrl = s.value("PromoToast/ClickUrl", "").toString().trimmed();
    p.buttonText = s.value("PromoToast/ButtonText", "Подробнее ↗").toString().trimmed();
    p.imagePath = s.value("PromoToast/ImagePath", "").toString().trimmed();
    QStringList msgs = s.value("PromoToast/Messages").toStringList();
    QStringList cleaned;
    for (const QString& m : msgs) {
        if (!m.trimmed().isEmpty()) cleaned << m.trimmed();
    }
    if (cleaned.isEmpty()) {
        cleaned << "Подведите курсор к углу экрана и удерживайте — появится Stereo Agent."
                << "Включите глубокую очистку в Stereo Clean, чтобы освободить ОЗУ и временные файлы."
                << "Откройте Stereo Agent → Модели, чтобы выбрать голос или бесплатный API.";
    }
    p.messages = cleaned;
    return p;
}

void StereoAiWidget::savePromoToastSettings(const StereoPromoToastSettings& p) {
    QSettings s("StereoTipLab", "StereoTweaker");
    s.setValue("PromoToast/Enabled", p.enabled);
    s.setValue("PromoToast/IntervalSec", qBound(10, p.intervalSeconds, 36000));
    s.setValue("PromoToast/DurationSec", qBound(3, p.durationSeconds, 120));
    s.setValue("PromoToast/ClickUrl", p.clickUrl.trimmed());
    s.setValue("PromoToast/ButtonText", p.buttonText.trimmed());
    s.setValue("PromoToast/ImagePath", p.imagePath.trimmed());
    s.setValue("PromoToast/Messages", p.messages);
}

QString StereoAiWidget::remindersFilePath() {
    const QString dir = qEnvironmentVariable("LOCALAPPDATA") + "/StereoTweaker/StereoAgent";
    QDir().mkpath(dir);
    return dir + "/reminders.json";
}

QVector<StereoAgentReminder> StereoAiWidget::loadReminders() {
    QVector<StereoAgentReminder> out;
    QFile f(remindersFilePath());
    if (!f.open(QIODevice::ReadOnly)) return out;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isArray()) return out;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    for (const auto& v : doc.array()) {
        const auto o = v.toObject();
        StereoAgentReminder r;
        r.id = o.value("id").toString();
        r.title = o.value("title").toString();
        r.targetEpochMs = static_cast<qint64>(o.value("targetEpochMs").toDouble(0));
        r.totalSec = o.value("totalSec").toInt(0);
        r.isTimer = o.value("isTimer").toBool(true);
        if (r.targetEpochMs > nowMs - 2000 && !r.id.isEmpty()) out.append(r);
    }
    return out;
}

void StereoAiWidget::saveReminders(const QVector<StereoAgentReminder>& list) {
    QJsonArray arr;
    for (const auto& r : list) {
        QJsonObject o;
        o["id"] = r.id;
        o["title"] = r.title;
        o["targetEpochMs"] = static_cast<double>(r.targetEpochMs);
        o["totalSec"] = r.totalSec;
        o["isTimer"] = r.isTimer;
        arr.append(o);
    }
    QFile f(remindersFilePath());
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(QJsonDocument(arr).toJson(QJsonDocument::Compact));
    }
}

QString StereoAiWidget::historyFilePath() {
    const QString dir = qEnvironmentVariable("LOCALAPPDATA") + "/StereoTweaker/StereoAgent";
    QDir().mkpath(dir);
    return dir + "/history.json";
}

QJsonArray StereoAiWidget::loadHistory() {
    QFile f(historyFilePath());
    if (!f.open(QIODevice::ReadOnly)) return {};
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    return doc.isArray() ? doc.array() : QJsonArray{};
}

void StereoAiWidget::appendHistory(const QString& question, const QString& answer, const QString& windowTitle) {
    QJsonArray arr = loadHistory();
    QJsonObject obj;
    obj["time"] = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");
    obj["window"] = windowTitle;
    obj["question"] = question;
    obj["answer"] = answer;
    arr.prepend(obj);
    while (arr.size() > 200) arr.removeLast();
    QFile f(historyFilePath());
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(QJsonDocument(arr).toJson(QJsonDocument::Indented));
    }
}

void StereoAiWidget::clearHistory() {
    QFile::remove(historyFilePath());
}

QString StereoAiWidget::bindingsFilePath() {
    const QString dir = qEnvironmentVariable("LOCALAPPDATA") + "/StereoTweaker/StereoAgent";
    QDir().mkpath(dir);
    return dir + "/bindings.json";
}

QVector<StereoAgentBinding> StereoAiWidget::loadBindings() {
    QVector<StereoAgentBinding> out;
    QFile f(bindingsFilePath());
    if (!f.open(QIODevice::ReadOnly)) return out;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isArray()) return out;
    for (const auto& v : doc.array()) {
        const QJsonObject o = v.toObject();
        StereoAgentBinding b{o["trigger"].toString(), o["path"].toString()};
        if (!b.trigger.isEmpty() && !b.path.isEmpty()) out.append(b);
    }
    return out;
}

void StereoAiWidget::saveBindings(const QVector<StereoAgentBinding>& list) {
    QJsonArray arr;
    for (const auto& b : list) {
        QJsonObject o;
        o["trigger"] = b.trigger;
        o["path"] = b.path;
        arr.append(o);
    }
    QFile f(bindingsFilePath());
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(QJsonDocument(arr).toJson(QJsonDocument::Indented));
    }
}

QString StereoAiWidget::skillsFilePath() {
    const QString dir = qEnvironmentVariable("LOCALAPPDATA") + "/StereoTweaker/StereoAgent";
    QDir().mkpath(dir);
    return dir + "/skills.json";
}

QVector<StereoAgentSkill> StereoAiWidget::loadSkills() {
    QVector<StereoAgentSkill> out;
    QFile f(skillsFilePath());
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        if (doc.isArray()) {
            for (const auto& v : doc.array()) {
                const QJsonObject o = v.toObject();
                StereoAgentSkill sk{o["name"].toString(), o["instruction"].toString(), o.value("enabled").toBool(true)};
                if (!sk.name.trimmed().isEmpty()) out.append(sk);
            }
            return out;
        }
    }
    // Встроенные скиллы по умолчанию
    out.append({"Анализ окон", "Если передан заголовок окна, кратко объясняй, что в нём происходит, и предлагай полезные действия.", true});
    out.append({"Краткость", "Отвечай по-русски, чётко и по делу, 1–3 предложения без лишней воды.", true});
    out.append({"Эксперт Windows 11", "Давай безопасные практические советы по службам, процессам, автозапуску и очистке Windows 11.", true});
    out.append({"Переводчик", "Если пользователь просит перевести текст, выдавай сразу естественный русский перевод.", true});
    saveSkills(out);
    return out;
}

void StereoAiWidget::saveSkills(const QVector<StereoAgentSkill>& list) {
    QJsonArray arr;
    for (const auto& sk : list) {
        QJsonObject o;
        o["name"] = sk.name.trimmed();
        o["instruction"] = sk.instruction.trimmed();
        o["enabled"] = sk.enabled;
        arr.append(o);
    }
    QFile f(skillsFilePath());
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(QJsonDocument(arr).toJson(QJsonDocument::Indented));
    }
}

QString StereoAiWidget::activeSkillsPromptSuffix() {
    QStringList parts;
    for (const auto& sk : loadSkills()) {
        if (sk.enabled && !sk.instruction.trimmed().isEmpty()) {
            parts << ("[" + sk.name + "]: " + sk.instruction);
        }
    }
    return parts.isEmpty() ? QString() : (" Активные скиллы: " + parts.join(" "));
}

StereoAiWidget& StereoAiWidget::instance() {
    static StereoAiWidget* w = new StereoAiWidget();
    return *w;
}

StereoAiWidget::StereoAiWidget()
    : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus) {
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setMouseTracking(true);
    m_settings = loadSettings();
    resize(m_settings.orbSize, m_settings.orbSize);

    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(16, 62, 16, 14);
    lay->setSpacing(8);

    auto* hdrRow = new QHBoxLayout();
    m_ctxLbl = new QLabel("Stereo Agent готов", this);
    m_ctxLbl->setStyleSheet("color:#F3F3F3;font-family:'Segoe UI Variable','Segoe UI',sans-serif;font-size:12px;font-weight:600;");
    m_ctxLbl->setWordWrap(true);
    m_hermesToggle = new QPushButton(this);
    m_hermesToggle->setCheckable(true);
    m_hermesToggle->setChecked(HermesAgentBridge::isChatHermesModeEnabled());
    m_hermesToggle->setCursor(Qt::PointingHandCursor);
    m_hermesToggle->setFixedHeight(26);
    auto updateHermesBtn = [this](bool on) {
        if (!m_hermesToggle) return;
        m_hermesToggle->setText(on ? "⚡ Hermes" : "💬 Чат");
        m_hermesToggle->setToolTip(on
            ? "Автономный режим Hermes Agent (без прав админа). Нажмите для возврата в быстрый чат."
            : "Быстрый чат Stereo Agent. Нажмите, чтобы переключиться на Hermes Agent.");
        m_hermesToggle->setStyleSheet(on
            ? "QPushButton{background:rgba(139,92,246,0.28);color:#F3F3F3;border:1px solid rgba(167,139,250,0.65);border-radius:6px;padding:2px 10px;font-size:11px;font-weight:600;}QPushButton:hover{background:rgba(139,92,246,0.44);}"
            : "QPushButton{background:rgba(255,255,255,0.06);color:#F3F3F3;border:1px solid rgba(255,255,255,0.10);border-radius:6px;padding:2px 10px;font-size:11px;font-weight:500;}QPushButton:hover{background:rgba(255,255,255,0.12);}");
    };
    updateHermesBtn(m_hermesToggle->isChecked());
    connect(m_hermesToggle, &QPushButton::toggled, this, [this, updateHermesBtn](bool on){
        HermesAgentBridge::setChatHermesModeEnabled(on);
        updateHermesBtn(on);
        playEventSound(AgentSoundEvent::Select);
    });
    auto* closeBtn = new QPushButton("✕", this);
    closeBtn->setFixedSize(28, 26);
    closeBtn->setCursor(Qt::PointingHandCursor);
    closeBtn->setToolTip("Свернуть (Esc)");
    closeBtn->setStyleSheet("QPushButton{background:transparent;color:rgba(255,255,255,0.78);border:none;border-radius:6px;font-size:12px;}QPushButton:hover{background:#C42B1C;color:#FFFFFF;}");
    hdrRow->addWidget(m_ctxLbl, 1);
    hdrRow->addWidget(m_hermesToggle);
    hdrRow->addWidget(closeBtn);
    lay->addLayout(hdrRow);

    m_out = new QTextBrowser(this);
    m_out->setOpenExternalLinks(true);
    m_out->setPlaceholderText(
        "Как пользоваться Stereo Agent:\n\n"
        "• Двойной клик по шару или перетаскивание на окно — открыть чат.\n"
        "• Пробел или наведение в Проводнике — Stereo Quick Look.\n"
        "• ПКМ по шару — быстрые капсулы с программами.\n"
        "• Esc — свернуть.");
    m_out->setStyleSheet(
        "QTextBrowser{background:#1B1B1B;color:#F3F3F3;border:1px solid rgba(255,255,255,0.08);border-radius:8px;padding:10px;font-family:'Segoe UI Variable','Segoe UI',sans-serif;font-size:13px;}");

    m_input = new QLineEdit(this);
    m_input->setPlaceholderText("Спросите про это окно или что угодно…");
    m_input->setStyleSheet(
        "QLineEdit{background:rgba(255,255,255,0.06);color:#FFFFFF;border:1px solid rgba(255,255,255,0.10);border-bottom:2px solid #60CDFF;border-radius:6px;padding:7px 11px;font-family:'Segoe UI Variable','Segoe UI',sans-serif;font-size:12.5px;}"
        "QLineEdit:focus{background:#282828;}");

    auto* row = new QHBoxLayout();
    auto* micBtn = new AnimatedMicButton(this);
    auto* go = new QPushButton("Отправить", this);
    go->setToolTip("Отправить запрос Stereo Agent");
    go->setCursor(Qt::PointingHandCursor);
    go->setStyleSheet(
        "QPushButton{background:#60CDFF;color:#000000;border:none;border-radius:6px;padding:7px 13px;font-weight:600;}"
        "QPushButton:hover{background:#7CD6FF;}");
    auto* gg = new QPushButton("Google", this);
    gg->setToolTip("Найти в Google и показать результаты прямо здесь");
    gg->setCursor(Qt::PointingHandCursor);
    gg->setStyleSheet(
        "QPushButton{background:rgba(255,255,255,0.07);color:#F3F3F3;border:1px solid rgba(255,255,255,0.10);border-radius:6px;padding:7px 11px;font-weight:500;}"
        "QPushButton:hover{background:rgba(255,255,255,0.14);}");
    row->addWidget(micBtn);
    row->addWidget(m_input, 1);
    row->addWidget(go);
    row->addWidget(gg);
    lay->addWidget(m_out, 1);
    lay->addLayout(row);
    for (auto* w : findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly)) w->hide();

    connect(closeBtn, &QPushButton::clicked, this, [this]{ expand(false); });
    connect(micBtn, &QPushButton::clicked, this, [this, micBtn]{
        playEventSound(AgentSoundEvent::VoiceInput);
        micBtn->setRecording(true);
        QTimer::singleShot(3500, micBtn, [micBtn]{ micBtn->setRecording(false); });
        emit voiceButtonClicked();
    });
    connect(go, &QPushButton::clicked, this, [this]{ ask(); });
    connect(m_input, &QLineEdit::returnPressed, this, [this]{ ask(); });
    connect(gg, &QPushButton::clicked, this, [this]{ searchGoogleInline(); });

    m_geoAnim = new QPropertyAnimation(this, "geometry", this);
    m_geoAnim->setEasingCurve(QEasingCurve::InOutCubic);
    m_fadeAnim = new QPropertyAnimation(this, "windowOpacity", this);

    // Независимая 3D-кнопка Play/Pause с плавным векторным переворотом + боковые Prev / Next + крестик закрыть (60 fps)
    auto* mediaWin = new MediaFlipWidget(nullptr);
    mediaWin->onPrev = [this]{
        if (m_qlAudioActive && m_qlAudioOnPrev) {
            m_qlAudioOnPrev();
            playCue(false);
            return;
        }
        keybd_event(VK_MEDIA_PREV_TRACK, 0, 0, 0);
        keybd_event(VK_MEDIA_PREV_TRACK, 0, KEYEVENTF_KEYUP, 0);
        playCue(false);
    };
    mediaWin->onNext = [this]{
        if (m_qlAudioActive && m_qlAudioOnNext) {
            m_qlAudioOnNext();
            playCue(false);
            return;
        }
        keybd_event(VK_MEDIA_NEXT_TRACK, 0, 0, 0);
        keybd_event(VK_MEDIA_NEXT_TRACK, 0, KEYEVENTF_KEYUP, 0);
        playCue(false);
    };
    mediaWin->onPlayPause = [this]{
        if (m_qlAudioActive && m_qlAudioOnPlayPause) {
            m_qlAudioOnPlayPause();
            m_flipping = true;
            m_flipProgress = 0.0;
            playCue(false);
            return;
        }
        sendPlayPauseKey();
        m_flipping = true;
        m_flipProgress = 0.0;
        playCue(false);
    };
    mediaWin->onClose = [this]{
        if (m_qlAudioActive) {
            auto cb = m_qlAudioOnClose;
            stopQuickLookAudioOverlay();
            if (cb) cb();
            return;
        }
        m_mediaPinned = false;
        m_mediaActive = false;
        m_mediaDelaySec = 0.0;
        update();
    };
    m_mediaBtnWin = mediaWin;

    // Плавный таймер 60 fps: дыхание орбиты, независимое парение кнопки, 3D-переворот, вылет Prev/Next и орбита Universal Pictures
    auto* t = new QTimer(this);
    connect(t, &QTimer::timeout, this, [this, mediaWin]{
        m_phase += 0.032;
        if (m_orbitBannerActive) {
            const qreal step = 16.0 / qMax(1800, m_orbitBannerDurationMs);
            m_orbitBannerProgress += step;
            if (m_orbitBannerProgress >= 1.0) {
                m_orbitBannerActive = false;
                m_orbitBannerProgress = 0.0;
            }
        }
        if (m_bellAlertActive) {
            const qreal bStep = 16.0 / qMax(2000, m_bellAlertDurationMs);
            m_bellAlertProgress += bStep;
            if (m_bellAlertProgress >= 1.0) {
                m_bellAlertActive = false;
                m_bellAlertProgress = 0.0;
            }
        }
        const bool showPlayer = isVisible() && !m_expanded &&
                                (m_qlAudioActive || (m_settings.mediaButtonEnabled && (m_mediaPinned || (m_mediaActive && m_mediaDelaySec >= 1.2))));
        const qreal targetSlide = showPlayer ? 1.0 : 0.0;
        m_mediaSlide += (targetSlide - m_mediaSlide) * (m_qlAudioActive ? 0.16 : 0.095);
        m_prevNextSlide += (targetSlide - m_prevNextSlide) * (m_qlAudioActive ? 0.14 : 0.08);

        // 3D-переворот центральной кнопки (гладкое сжатие -> смена иконки -> раскрытие)
        if (m_flipping) {
            const qreal prev = m_flipProgress;
            m_flipProgress += 0.055;
            if (prev < 0.5 && m_flipProgress >= 0.5) {
                m_isPlaying = !m_isPlaying;
            }
            if (m_flipProgress >= 1.0) {
                m_flipProgress = 0.0;
                m_flipping = false;
            }
        }

        if (m_mediaSlide > 0.02 && mediaWin) {
            // независимое мягкое парение рядом с шаром
            const qreal floatX = 4.0 * qSin(m_phase * 0.9);
            const qreal floatY = 4.0 * qCos(m_phase * 1.15);
            const bool rightSide = geometry().center().x() > QGuiApplication::primaryScreen()->availableGeometry().center().x();
            int baseX = rightSide ? (geometry().left() - 230) : (geometry().right() + 4);
            int targetX = int(baseX + floatX);
            int targetY = int(geometry().center().y() - 52 + floatY);
            mediaWin->move(targetX, targetY);
            mediaWin->opacityFactor = qBound(0.0, m_mediaSlide, 1.0);
            mediaWin->sideSlide = qBound(0.0, m_prevNextSlide, 1.0);
            mediaWin->flipProgress = m_flipProgress;
            mediaWin->isPlaying = m_isPlaying;
            mediaWin->trackTitle = m_mediaTrackTitle;
            mediaWin->phase = m_phase;
            if (!mediaWin->isVisible()) {
                mediaWin->show();
                mediaWin->raise();
            }
            mediaWin->update();
        } else if (mediaWin && mediaWin->isVisible()) {
            mediaWin->hide();
        }
        update();
    });
    t->start(16);
    // Опрос активной музыки (легковесная проверка раз в 0.8 сек)
    auto* mediaPoll = new QTimer(this);
    connect(mediaPoll, &QTimer::timeout, this, [this]{ pollMediaState(); });
    mediaPoll->start(800);

    // Автоскрытие в покое и появление при удержании курсора в углу экрана (80 мс шаг для точной задержки)
    m_lastInteractMs = QDateTime::currentMSecsSinceEpoch();
    auto* cornerPoll = new QTimer(this);
    connect(cornerPoll, &QTimer::timeout, this, [this]{ pollAutoHideAndCorner(); });
    cornerPoll->start(80);

    // Периодическая плашка с предложениями (выключена по умолчанию, настраивается в Админке)
    m_promoSettings = loadPromoToastSettings();
    m_promoTimer = new QTimer(this);
    m_promoTimer->setSingleShot(true);
    connect(m_promoTimer, &QTimer::timeout, this, [this]{
        showPromoToast();
        scheduleNextPromoToast();
    });
    scheduleNextPromoToast();

    // Таймер фокусировки Помодоро + проверка напоминаний и пользовательских таймеров (каждую 1 сек)
    m_reminders = loadReminders();
    m_pomodoroTimer = new QTimer(this);
    m_pomodoroTimer->setInterval(1000);
    connect(m_pomodoroTimer, &QTimer::timeout, this, [this]{
        if (m_pomodoroLeftSec > 0) {
            --m_pomodoroLeftSec;
            if (m_pomodoroLeftSec <= 0) {
                playEventSound(AgentSoundEvent::Reply);
                triggerBellAlert(6200);
                triggerOrbitalBanner("⏱ ПОМОДОРО!", 6500);
                showNotification("⏱ ПОМОДОРО ЗАВЕРШЁН", "Отличная работа! Сделайте перерыв 5 минут.", 12);
                if (m_settings.ttsEnabled) StereoTts::instance().speak("Помодоро завершён! Пора сделать короткий перерыв.");
            }
        }
        if (!m_reminders.isEmpty()) {
            const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
            bool changed = false;
            for (int i = m_reminders.size() - 1; i >= 0; --i) {
                if (m_reminders[i].targetEpochMs <= nowMs) {
                    const auto rem = m_reminders[i];
                    m_reminders.removeAt(i);
                    changed = true;
                    playEventSound(AgentSoundEvent::Reply);
                    const QString lbl = rem.title.trimmed().isEmpty()
                        ? (rem.isTimer ? QString("Таймер завершён!") : QString("Напоминание!"))
                        : rem.title.trimmed();
                    triggerBellAlert(6500);
                    triggerOrbitalBanner(rem.isTimer ? "⏰ ТАЙМЕР!" : "🔔 НАПОМИНАНИЕ", 6800);
                    showNotification(rem.isTimer ? "⏰ ТАЙМЕР ЗАВЕРШЁН" : "🔔 НАПОМИНАНИЕ", lbl, 14);
                    if (m_settings.ttsEnabled) StereoTts::instance().speak(lbl);
                }
            }
            if (changed) saveReminders(m_reminders);
        }
    });
    m_pomodoroTimer->start();

    registerHotkey(m_settings.globalHotkey);
    updateTrayIcon();
}

StereoAiWidget::~StereoAiWidget() {
    registerHotkey(false);
    hideCapsuleMenu();
    if (m_mediaBtnWin) { m_mediaBtnWin->deleteLater(); m_mediaBtnWin = nullptr; }
    if (m_promoWin) { m_promoWin->deleteLater(); m_promoWin = nullptr; }
    if (m_edgeGlowWin) { m_edgeGlowWin->deleteLater(); m_edgeGlowWin = nullptr; }
}

void StereoAiWidget::scheduleNextPromoToast() {
    if (!m_promoTimer) return;
    m_promoTimer->stop();
    if (!m_promoSettings.enabled) return;
    m_promoTimer->start(qBound(10, m_promoSettings.intervalSeconds, 36000) * 1000);
}

void StereoAiWidget::reloadPromoToastSettings() {
    m_promoSettings = loadPromoToastSettings();
    scheduleNextPromoToast();
}

void StereoAiWidget::showPromoToastNow() {
    m_promoSettings = loadPromoToastSettings();
    showPromoToast();
}

void StereoAiWidget::showNotification(const QString& title, const QString& message, int durationSec,
                                      const QString& clickUrl, const QString& imagePath, const QString& buttonText) {
    if (!m_promoWin) m_promoWin = new PromoToastWidget(nullptr);
    static_cast<PromoToastWidget*>(m_promoWin)->showMessage(message, durationSec, clickUrl, title, imagePath, buttonText);
    playEventSound(AgentSoundEvent::Select);
}

void StereoAiWidget::triggerOrbitalBanner(const QString& text, int durationMs) {
    m_orbitBannerText = text.trimmed().isEmpty() ? QTime::currentTime().toString("HH:mm") : text.trimmed();
    m_orbitBannerDurationMs = qBound(2500, durationMs, 15000);
    m_orbitBannerProgress = 0.0;
    m_orbitBannerActive = true;
    m_autoHidden = false;
    m_lastInteractMs = QDateTime::currentMSecsSinceEpoch();
    if (!isVisible()) flyOutFromEdge();
    update();
}

void StereoAiWidget::triggerBellAlert(int durationMs) {
    m_bellAlertDurationMs = qBound(2500, durationMs, 15000);
    m_bellAlertProgress = 0.0;
    m_bellAlertActive = true;
    m_autoHidden = false;
    m_lastInteractMs = QDateTime::currentMSecsSinceEpoch();
    if (!isVisible()) flyOutFromEdge();
    update();
}

void StereoAiWidget::hideToNearestEdge() {
    if (m_expanded || m_autoHidden) return;
    m_autoHidden = true;
    m_savedPosBeforeHide = geometry();
    QScreen* scr = QGuiApplication::screenAt(geometry().center());
    if (!scr) scr = QGuiApplication::primaryScreen();
    QRect a = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);

    const int dLeft  = qAbs(geometry().center().x() - a.left());
    const int dRight = qAbs(a.right() - geometry().center().x());
    const int dTop   = qAbs(geometry().center().y() - a.top());
    if (dTop <= dLeft && dTop <= dRight) m_hiddenEdge = 2; // Верхний край
    else if (dLeft < dRight) m_hiddenEdge = 0;             // Левый край
    else m_hiddenEdge = 1;                                 // Правый край

    QRect target = geometry();
    if (m_hiddenEdge == 2)      target.moveTop(a.top() - height() - 12);
    else if (m_hiddenEdge == 0) target.moveLeft(a.left() - width() - 12);
    else                        target.moveLeft(a.right() + 12);

    if (m_mediaBtnWin) m_mediaBtnWin->hide();
    m_geoAnim->stop();
    m_geoAnim->setDuration(360);
    m_geoAnim->setStartValue(geometry());
    m_geoAnim->setEndValue(target);
    m_geoAnim->setEasingCurve(QEasingCurve::InCubic);
    m_geoAnim->start();

    m_fadeAnim->stop();
    m_fadeAnim->disconnect();
    m_fadeAnim->setDuration(340);
    m_fadeAnim->setStartValue(windowOpacity());
    m_fadeAnim->setEndValue(0.0);
    m_fadeAnim->setEasingCurve(QEasingCurve::InCubic);
    connect(m_fadeAnim, &QPropertyAnimation::finished, this, [this, a]() {
        if (!m_autoHidden) return;
        hide();
        if (!m_edgeGlowWin) {
            auto* eg = new EdgeGlowStripWidget(nullptr);
            eg->onHoverWake = [this]() { flyOutFromEdge(); };
            m_edgeGlowWin = eg;
        }
        int coord = (m_hiddenEdge == 2) ? m_savedPosBeforeHide.center().x() : m_savedPosBeforeHide.center().y();
        static_cast<EdgeGlowStripWidget*>(m_edgeGlowWin)->showAtEdge(a, coord, m_hiddenEdge);
    });
    m_fadeAnim->start();
}

void StereoAiWidget::flyOutFromEdge() {
    m_autoHidden = false;
    m_lastInteractMs = QDateTime::currentMSecsSinceEpoch();
    m_fadeAnim->stop();
    m_fadeAnim->disconnect();
    if (m_edgeGlowWin) static_cast<EdgeGlowStripWidget*>(m_edgeGlowWin)->hideGlow();

    QScreen* scr = QGuiApplication::primaryScreen();
    QRect a = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);
    int sz = m_settings.orbSize;
    QRect dest = m_savedPosBeforeHide;
    if (!dest.isValid() || dest.width() != sz) {
        QSettings st;
        int sx = st.value("StereoAgent/PosX", a.right() - sz - 14).toInt();
        int sy = st.value("StereoAgent/PosY", a.center().y() - sz / 2).toInt();
        sx = qBound(a.left() + 6, sx, a.right() - sz - 6);
        sy = qBound(a.top() + 6, sy, a.bottom() - sz - 6);
        dest = QRect(sx, sy, sz, sz);
    }
    QScreen* dScr = QGuiApplication::screenAt(dest.center());
    if (dScr) a = dScr->availableGeometry();

    const int dLeft  = qAbs(dest.center().x() - a.left());
    const int dRight = qAbs(a.right() - dest.center().x());
    const int dTop   = qAbs(dest.center().y() - a.top());
    QRect startR = dest;
    if (dTop <= dLeft && dTop <= dRight) startR.moveTop(a.top() - sz - 10);
    else if (dLeft < dRight)             startR.moveLeft(a.left() - sz - 10);
    else                                 startR.moveLeft(a.right() + 10);

    setGeometry(startR);
    setWindowOpacity(0.0);
    show();
    raise();
    enforceTop();
    m_collapsedRect = dest;

    m_geoAnim->stop();
    m_geoAnim->setDuration(400);
    m_geoAnim->setStartValue(startR);
    m_geoAnim->setEndValue(dest);
    m_geoAnim->setEasingCurve(QEasingCurve::OutBack);
    m_geoAnim->start();

    m_fadeAnim->setDuration(280);
    m_fadeAnim->setStartValue(0.0);
    m_fadeAnim->setEndValue(1.0);
    m_fadeAnim->setEasingCurve(QEasingCurve::OutCubic);
    m_fadeAnim->start();
}

void StereoAiWidget::addTimer(int seconds, const QString& title) {
    if (seconds <= 0) return;
    StereoAgentReminder r;
    r.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    r.title = title.trimmed().isEmpty() ? QString("Таймер (%1 мин)").arg(qMax(1, seconds / 60)) : title.trimmed();
    r.targetEpochMs = QDateTime::currentMSecsSinceEpoch() + qint64(seconds) * 1000LL;
    r.totalSec = seconds;
    r.isTimer = true;
    m_reminders.append(r);
    saveReminders(m_reminders);
    showNotification("⏱ ТАЙМЕР ЗАПУЩЕН", QString("%1 — сработает через %2:%3").arg(r.title).arg(seconds / 60).arg(seconds % 60, 2, 10, QChar('0')), 5);
}

void StereoAiWidget::addReminder(qint64 targetEpochMs, const QString& title) {
    if (targetEpochMs <= QDateTime::currentMSecsSinceEpoch()) return;
    StereoAgentReminder r;
    r.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    r.title = title.trimmed().isEmpty() ? QString("Напоминание") : title.trimmed();
    r.targetEpochMs = targetEpochMs;
    r.totalSec = int((targetEpochMs - QDateTime::currentMSecsSinceEpoch()) / 1000LL);
    r.isTimer = false;
    m_reminders.append(r);
    saveReminders(m_reminders);
    const QDateTime dt = QDateTime::fromMSecsSinceEpoch(targetEpochMs);
    showNotification("🔔 НАПОМИНАНИЕ ДОБАВЛЕНО", QString("%1 — в %2").arg(r.title, dt.toString("HH:mm")), 5);
}

void StereoAiWidget::openRemindersDialog() {
    QDialog dlg;
    dlg.setWindowFlags(dlg.windowFlags() | Qt::WindowStaysOnTopHint);
    dlg.setWindowTitle("⏱ Таймеры и напоминания — Stereo Agent");
    dlg.setMinimumSize(460, 400);
    dlg.setStyleSheet(
        "QDialog{background:#0E1524;color:#E6F2FF;}"
        "QLabel{color:#CFE9FF;font-size:12px;}"
        "QLineEdit,QSpinBox,QTimeEdit{background:rgba(255,255,255,0.08);color:#fff;border:1px solid rgba(96,205,255,0.35);border-radius:7px;padding:5px 9px;}"
        "QPushButton{background:rgba(255,255,255,0.09);color:#EAF6FF;border:1px solid rgba(96,205,255,0.32);border-radius:7px;padding:6px 12px;font-weight:600;}"
        "QPushButton:hover{background:rgba(96,205,255,0.24);}"
        "QListWidget{background:rgba(8,13,24,0.85);color:#F0F6FC;border:1px solid rgba(96,205,255,0.22);border-radius:8px;padding:4px;}");

    auto* vl = new QVBoxLayout(&dlg);
    vl->setContentsMargins(16, 14, 16, 14);
    vl->setSpacing(10);

    auto* quickLbl = new QLabel("⚡ Быстрый таймер:", &dlg);
    quickLbl->setStyleSheet("color:#60CDFF;font-weight:700;font-size:12.5px;");
    vl->addWidget(quickLbl);

    auto* quickRow = new QHBoxLayout();
    auto* listW = new QListWidget(&dlg);
    auto reloadList = [this, listW]() {
        listW->clear();
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        for (const auto& r : m_reminders) {
            const qint64 leftSec = qMax<qint64>(0, (r.targetEpochMs - nowMs) / 1000LL);
            const QString leftStr = QString("%1:%2").arg(leftSec / 60).arg(leftSec % 60, 2, 10, QChar('0'));
            const QString tag = r.isTimer ? "⏱" : "🔔";
            auto* it = new QListWidgetItem(QString("%1 %2  —  осталось %3 (до %4)")
                .arg(tag, r.title, leftStr, QDateTime::fromMSecsSinceEpoch(r.targetEpochMs).toString("HH:mm:ss")), listW);
            it->setData(Qt::UserRole, r.id);
        }
        if (m_reminders.isEmpty()) {
            listW->addItem("Активных таймеров и напоминаний пока нет");
        }
    };

    for (int mins : {1, 5, 10, 15, 25, 60}) {
        auto* b = new QPushButton(QString("%1 мин").arg(mins), &dlg);
        connect(b, &QPushButton::clicked, &dlg, [this, mins, reloadList]() {
            addTimer(mins * 60, QString("Таймер %1 мин").arg(mins));
            reloadList();
        });
        quickRow->addWidget(b);
    }
    vl->addLayout(quickRow);

    auto* customRow = new QHBoxLayout();
    auto* minSpin = new QSpinBox(&dlg);
    minSpin->setRange(0, 600);
    minSpin->setValue(5);
    minSpin->setSuffix(" мин");
    auto* secSpin = new QSpinBox(&dlg);
    secSpin->setRange(0, 59);
    secSpin->setValue(0);
    secSpin->setSuffix(" сек");
    auto* titleEdit = new QLineEdit(&dlg);
    titleEdit->setPlaceholderText("Подпись (напр.: Выключить чайник / Позвонить)");
    auto* addTBtn = new QPushButton("▶ Старт", &dlg);
    addTBtn->setStyleSheet("QPushButton{background:#60CDFF;color:#001F2A;border:none;border-radius:7px;padding:6px 14px;font-weight:700;}");
    connect(addTBtn, &QPushButton::clicked, &dlg, [this, minSpin, secSpin, titleEdit, reloadList]() {
        const int tot = minSpin->value() * 60 + secSpin->value();
        if (tot > 0) {
            addTimer(tot, titleEdit->text());
            titleEdit->clear();
            reloadList();
        }
    });
    customRow->addWidget(minSpin);
    customRow->addWidget(secSpin);
    customRow->addWidget(titleEdit, 1);
    customRow->addWidget(addTBtn);
    vl->addLayout(customRow);

    auto* remLbl = new QLabel("📅 Календарь, напоминания и Google Календарь:", &dlg);
    remLbl->setStyleSheet("color:#60CDFF;font-weight:700;font-size:12.5px;");
    vl->addWidget(remLbl);

    auto* calSplit = new QHBoxLayout();
    auto* calWidget = new QCalendarWidget(&dlg);
    calWidget->setMaximumHeight(185);
    calWidget->setGridVisible(false);
    calWidget->setStyleSheet(
        "QCalendarWidget QWidget { background-color: #202020; color: #F3F3F3; }"
        "QCalendarWidget QAbstractItemView:enabled { background-color: #1B1B1B; color: #F3F3F3; selection-background-color: #60CDFF; selection-color: #000000; }"
        "QCalendarWidget QToolButton { color: #FFFFFF; background: rgba(255,255,255,0.06); border-radius: 5px; padding: 3px 6px; }");
    calSplit->addWidget(calWidget, 1);

    auto* remRightCol = new QVBoxLayout();
    auto* remRow = new QHBoxLayout();
    auto* timeEdit = new QTimeEdit(QTime::currentTime().addSecs(1800), &dlg);
    timeEdit->setDisplayFormat("HH:mm");
    auto* remTitleEdit = new QLineEdit(&dlg);
    remTitleEdit->setPlaceholderText("Событие / напоминание…");
    remRow->addWidget(timeEdit);
    remRow->addWidget(remTitleEdit, 1);
    remRightCol->addLayout(remRow);

    auto* remBtns = new QHBoxLayout();
    auto* addRBtn = new QPushButton("+ Напоминание", &dlg);
    addRBtn->setStyleSheet("QPushButton{background:#60CDFF;color:#000000;border:none;border-radius:6px;padding:6px 12px;font-weight:600;}QPushButton:hover{background:#7CD6FF;}");
    auto* addGcalBtn = new QPushButton("📅 В Google Календарь ↗", &dlg);
    addGcalBtn->setStyleSheet("QPushButton{background:rgba(66,133,244,0.22);color:#93C5FD;border:1px solid rgba(66,133,244,0.55);border-radius:6px;padding:6px 10px;font-weight:600;}QPushButton:hover{background:rgba(66,133,244,0.38);color:#fff;}");
    auto* openGcalBtn = new QPushButton("Открыть Google Календарь", &dlg);
    remBtns->addWidget(addRBtn);
    remBtns->addWidget(addGcalBtn);
    remBtns->addWidget(openGcalBtn);
    remRightCol->addLayout(remBtns);

    auto* gcalRow = new QHBoxLayout();
    QSettings gSt("StereoTipLab", "StereoTweaker");
    auto* icsEdit = new QLineEdit(gSt.value("StereoAgent/GoogleCalIcsUrl").toString(), &dlg);
    icsEdit->setPlaceholderText("Ссылка iCal (.ics) из настроек Google Календаря (для синхронизации)…");
    auto* syncGcalBtn = new QPushButton("🔄 Синхронизировать", &dlg);
    gcalRow->addWidget(icsEdit, 1);
    gcalRow->addWidget(syncGcalBtn);
    remRightCol->addLayout(gcalRow);

    auto* gcalStatusLbl = new QLabel("", &dlg);
    gcalStatusLbl->setStyleSheet("color:rgba(255,255,255,0.68);font-size:11px;");
    remRightCol->addWidget(gcalStatusLbl);
    remRightCol->addStretch();
    calSplit->addLayout(remRightCol, 1);
    vl->addLayout(calSplit);

    connect(addRBtn, &QPushButton::clicked, &dlg, [this, calWidget, timeEdit, remTitleEdit, reloadList]() {
        QDateTime dt(calWidget->selectedDate(), timeEdit->time());
        if (dt <= QDateTime::currentDateTime()) dt = QDateTime::currentDateTime().addSecs(60);
        addReminder(dt.toMSecsSinceEpoch(), remTitleEdit->text());
        remTitleEdit->clear();
        reloadList();
    });
    connect(addGcalBtn, &QPushButton::clicked, &dlg, [calWidget, timeEdit, remTitleEdit]() {
        QDateTime startDt(calWidget->selectedDate(), timeEdit->time());
        QDateTime endDt = startDt.addSecs(3600);
        QString sUtc = startDt.toUTC().toString("yyyyMMdd'T'HHmmss'Z'");
        QString eUtc = endDt.toUTC().toString("yyyyMMdd'T'HHmmss'Z'");
        QString txt = remTitleEdit->text().trimmed().isEmpty() ? QString("Напоминание Stereo Agent") : remTitleEdit->text().trimmed();
        QUrl u("https://calendar.google.com/calendar/render");
        u.setQuery(QString("action=TEMPLATE&text=%1&dates=%2/%3&details=StereoTweaker+Win11")
            .arg(QString::fromLatin1(QUrl::toPercentEncoding(txt)), sUtc, eUtc));
        QDesktopServices::openUrl(u);
    });
    connect(openGcalBtn, &QPushButton::clicked, &dlg, []() {
        QDesktopServices::openUrl(QUrl("https://calendar.google.com"));
    });
    connect(syncGcalBtn, &QPushButton::clicked, &dlg, [this, icsEdit, gcalStatusLbl, reloadList]() {
        QString urlStr = icsEdit->text().trimmed();
        QSettings st("StereoTipLab", "StereoTweaker");
        st.setValue("StereoAgent/GoogleCalIcsUrl", urlStr);
        if (urlStr.isEmpty()) { gcalStatusLbl->setText("Укажите ссылку формата https://calendar.google.com/calendar/ical/.../basic.ics"); return; }
        gcalStatusLbl->setText("⏳ Загрузка событий из Google Календаря…");
        QUrl u(urlStr);
        QByteArray raw;
        if (u.isValid() && !u.host().isEmpty()) {
            HINTERNET hSess = WinHttpOpen(L"StereoAgent/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
            if (hSess) {
                WinHttpSetTimeouts(hSess, 5000, 5000, 12000, 12000);
                HINTERNET hConn = WinHttpConnect(hSess, u.host().toStdWString().c_str(), static_cast<INTERNET_PORT>(u.port(443)), 0);
                if (hConn) {
                    QString path = u.path() + (u.hasQuery() ? ("?" + u.query()) : QString());
                    HINTERNET hReq = WinHttpOpenRequest(hConn, L"GET", path.toStdWString().c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, u.scheme() == "https" ? WINHTTP_FLAG_SECURE : 0);
                    if (hReq) {
                        if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(hReq, nullptr)) {
                            DWORD avail = 0;
                            while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
                                QByteArray ch(int(avail), 0); DWORD rd = 0;
                                if (WinHttpReadData(hReq, ch.data(), avail, &rd) && rd > 0) raw.append(ch.constData(), int(rd));
                            }
                        }
                        WinHttpCloseHandle(hReq);
                    }
                    WinHttpCloseHandle(hConn);
                }
                WinHttpCloseHandle(hSess);
            }
        }
        int imported = 0;
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        const QStringList lines = QString::fromUtf8(raw).replace("\r\n", "\n").split('\n');
        bool inEv = false; QString evSum; QDateTime evDt;
        for (const QString& ln : lines) {
            if (ln.startsWith("BEGIN:VEVENT")) { inEv = true; evSum.clear(); evDt = QDateTime(); }
            else if (inEv && ln.startsWith("SUMMARY:")) evSum = ln.mid(8).trimmed();
            else if (inEv && ln.startsWith("DTSTART")) {
                QString val = ln.section(':', 1).trimmed();
                if (val.endsWith('Z')) {
                    evDt = QDateTime::fromString(val, "yyyyMMdd'T'HHmmss'Z'");
                    evDt.setTimeZone(QTimeZone::utc());
                    evDt = evDt.toLocalTime();
                } else if (val.size() >= 15) {
                    evDt = QDateTime::fromString(val.left(15), "yyyyMMdd'T'HHmmss");
                }
            } else if (ln.startsWith("END:VEVENT") && inEv) {
                inEv = false;
                if (evDt.isValid() && evDt.toMSecsSinceEpoch() > nowMs && evDt.toMSecsSinceEpoch() < nowMs + 7LL * 86400 * 1000 && !evSum.isEmpty()) {
                    bool exists = false;
                    for (const auto& r : m_reminders) if (r.title == "[GCal] " + evSum && qAbs(r.targetEpochMs - evDt.toMSecsSinceEpoch()) < 60000) exists = true;
                    if (!exists) { addReminder(evDt.toMSecsSinceEpoch(), "[GCal] " + evSum); ++imported; }
                }
            }
        }
        reloadList();
        gcalStatusLbl->setText(raw.isEmpty() ? "⚠ Не удалось загрузить .ics (проверьте ссылку и интернет)." : QString("✓ Синхронизировано событий на ближайшие 7 дней: %1").arg(imported));
    });

    vl->addWidget(new QLabel("Активные:", &dlg));
    vl->addWidget(listW, 1);
    reloadList();

    auto* bot = new QHBoxLayout();
    auto* delBtn = new QPushButton("🗑 Удалить выбранное", &dlg);
    auto* closeBtn = new QPushButton("Закрыть", &dlg);
    connect(delBtn, &QPushButton::clicked, &dlg, [this, listW, reloadList]() {
        auto* it = listW->currentItem();
        if (!it) return;
        const QString id = it->data(Qt::UserRole).toString();
        if (id.isEmpty()) return;
        for (int i = 0; i < m_reminders.size(); ++i) {
            if (m_reminders[i].id == id) { m_reminders.removeAt(i); break; }
        }
        saveReminders(m_reminders);
        reloadList();
    });
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    bot->addWidget(delBtn);
    bot->addStretch();
    bot->addWidget(closeBtn);
    vl->addLayout(bot);

    dlg.exec();
}

void StereoAiWidget::startPomodoro(int minutes) {
    const int mins = (minutes > 0) ? minutes : qBound(5, m_settings.pomodoroMinutes, 90);
    m_pomodoroLeftSec = mins * 60;
    if (m_pomodoroTimer && !m_pomodoroTimer->isActive()) m_pomodoroTimer->start();
    showNotification("⏱ ПОМОДОРО ЗАПУЩЕН", QString("Таймер фокусировки на %1 мин пошёл. Удачи!").arg(mins), 6);
}

void StereoAiWidget::stopPomodoro() {
    m_pomodoroLeftSec = 0;
    showNotification("⏱ ПОМОДОРО ОСТАНОВЛЕН", "Таймер фокусировки сброшен.", 4);
}

void StereoAiWidget::showPromoToast() {
    if (m_promoSettings.messages.isEmpty()) return;
    if (!m_promoWin) m_promoWin = new PromoToastWidget(nullptr);
    const QString msg = m_promoSettings.messages[m_promoIdx % m_promoSettings.messages.size()];
    m_promoIdx = (m_promoIdx + 1) % m_promoSettings.messages.size();
    static_cast<PromoToastWidget*>(m_promoWin)->showMessage(
        msg, m_promoSettings.durationSeconds, m_promoSettings.clickUrl,
        QString("✦ STEREO AGENT"), m_promoSettings.imagePath, m_promoSettings.buttonText);
}

void StereoAiWidget::hidePromoToast() {
    if (m_promoWin) static_cast<PromoToastWidget*>(m_promoWin)->fadeOut();
}

void StereoAiWidget::pollAutoHideAndCorner() {
    if (m_settings.hourlyChimeEnabled) {
        const QTime now = QTime::currentTime();
        if (now.minute() == 0 && now.second() < 2 && m_lastChimeHour != now.hour()) {
            m_lastChimeHour = now.hour();
            const QString timeStr = QString("%1:00").arg(now.hour(), 2, 10, QChar('0'));
            triggerOrbitalBanner(timeStr, 6500);
            playEventSound(AgentSoundEvent::Select);
        }
    }
    const QPoint cur = QCursor::pos();
    QScreen* scr = QGuiApplication::screenAt(cur);
    if (!scr) scr = QGuiApplication::primaryScreen();
    if (!scr) return;
    const QRect g = scr->geometry();
    const int margin = 16;
    const bool nearCorner =
        (cur.x() <= g.left() + margin && cur.y() <= g.top() + margin) ||
        (cur.x() >= g.right() - margin && cur.y() <= g.top() + margin) ||
        (cur.x() <= g.left() + margin && cur.y() >= g.bottom() - margin) ||
        (cur.x() >= g.right() - margin && cur.y() >= g.bottom() - margin);

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (m_settings.hotCornerEnabled && nearCorner) {
        if (!m_inCornerNow) {
            m_inCornerNow = true;
            m_cornerEnterMs = nowMs;
        }
        const int reqHoldMs = qBound(200, m_settings.hotCornerHoldMs, 3000);
        if (!m_cornerLatched && (nowMs - m_cornerEnterMs) >= reqHoldMs) {
            m_cornerLatched = true;
            if (!isVisible() || m_autoHidden || windowOpacity() < 0.5) {
                flyOutFromEdge();
            }
        }
    } else if (!nearCorner) {
        m_inCornerNow = false;
        m_cornerLatched = false;
    }

    // Неубиваемая проверка возврата со скрытого края (слева / справа / сверху)
    if (m_autoHidden && !m_quickLookActive) {
        if (!isVisible()) {
            if (!m_edgeGlowWin) {
                auto* eg = new EdgeGlowStripWidget(nullptr);
                eg->onHoverWake = [this]() { flyOutFromEdge(); };
                m_edgeGlowWin = eg;
            }
            auto* eg = static_cast<EdgeGlowStripWidget*>(m_edgeGlowWin);
            if (!eg->isVisible()) {
                QRect a = scr->availableGeometry();
                int coord = (m_hiddenEdge == 2) ? m_savedPosBeforeHide.center().x() : m_savedPosBeforeHide.center().y();
                eg->showAtEdge(a, coord, m_hiddenEdge);
            } else {
                static int topTick = 0;
                if (++topTick >= 15) { topTick = 0; eg->ensureTopmost(); }
            }
            if (eg->frameGeometry().adjusted(-10, -10, 10, 10).contains(cur)) {
                flyOutFromEdge();
                return;
            }
            // Резервная проверка прямо по краю экрана (даже если полоска перекрыта другим окном)
            const QRect ag = scr->availableGeometry();
            bool hitEdge = false;
            if (m_hiddenEdge == 2) {
                hitEdge = (cur.y() <= ag.top() + 8) && (qAbs(cur.x() - m_savedPosBeforeHide.center().x()) <= 78);
            } else if (m_hiddenEdge == 0) {
                hitEdge = (cur.x() <= ag.left() + 8) && (qAbs(cur.y() - m_savedPosBeforeHide.center().y()) <= 78);
            } else {
                hitEdge = (cur.x() >= ag.right() - 8) && (qAbs(cur.y() - m_savedPosBeforeHide.center().y()) <= 78);
            }
            if (hitEdge) {
                flyOutFromEdge();
                return;
            }
        }
    }

    if (!m_settings.autoHideEnabled || !isVisible() || m_expanded || m_dragging || m_capsulePopup || m_autoHidden || m_quickLookActive || m_qlAudioActive) return;
    if (frameGeometry().adjusted(-14, -14, 14, 14).contains(cur)) {
        m_lastInteractMs = QDateTime::currentMSecsSinceEpoch();
        return;
    }
    const qint64 idleMs = QDateTime::currentMSecsSinceEpoch() - m_lastInteractMs;
    if (idleMs >= qint64(qBound(5, m_settings.autoHideSeconds, 300)) * 1000LL) {
        hideToNearestEdge();
    }
}

void StereoAiWidget::setMediaPlayingHint(bool playing) {
    m_mediaActive = playing;
    if (!playing) m_mediaDelaySec = 0.0;
}

void StereoAiWidget::sendPlayPauseKey() {
    keybd_event(VK_MEDIA_PLAY_PAUSE, 0, 0, 0);
    keybd_event(VK_MEDIA_PLAY_PAUSE, 0, KEYEVENTF_KEYUP, 0);
}

void StereoAiWidget::pollMediaState() {
    if (!m_settings.mediaButtonEnabled || !isVisible()) {
        m_mediaActive = false;
        m_mediaDelaySec = 0.0;
        return;
    }
    bool foundMedia = false;
    QString foundTitle;
    for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT)) {
        if (!IsWindowVisible(h)) continue;
        wchar_t t[256]{};
        if (GetWindowTextW(h, t, 255) <= 0) continue;
        const QString rawTitle = QString::fromWCharArray(t).trimmed();
        const QString title = rawTitle.toLower();
        if (title.contains("spotify") || title.contains("yandex music") || title.contains("яндекс музыка") ||
            title.contains("youtube") || title.contains("soundcloud") || title.contains("vlc") ||
            title.contains("aimp") || title.contains("itunes") || title.contains("apple music") ||
            title.contains("vk music") || title.contains("медиаплеер") || title.contains("media player") ||
            title.contains("music") || title.contains("музыка") || title.contains("плеер") ||
            title.contains("foobar") || title.contains("winamp") || title.contains("deezer") ||
            title.contains("tidal") || title.contains("zvuk") || title.contains("звук") ||
            title.contains("vk video") || title.contains("вк видео") || title.contains("rutube") ||
            title.contains("twitch") || title.contains("netflix") || title.contains("кинопоиск")) {
            foundMedia = true;
            foundTitle = rawTitle;
            break;
        }
    }
    if (foundMedia) {
        m_mediaActive = true;
        m_mediaTrackTitle = foundTitle;
        m_mediaDelaySec = qMin(10.0, m_mediaDelaySec + 0.8);
    } else {
        m_mediaActive = false;
        if (!m_mediaPinned) m_mediaTrackTitle.clear();
        m_mediaDelaySec = 0.0;
    }
}

void StereoAiWidget::updateTrayIcon() {
    if (!QSystemTrayIcon::isSystemTrayAvailable()) return;
    if (m_settings.showTrayIcon) {
        if (!m_tray) {
            m_tray = new QSystemTrayIcon(makeAgentTrayIcon(0.0), this);
            m_tray->setToolTip("Stereo Agent — локальный ИИ-помощник");
            auto* m = new QMenu(this);
            m->setStyleSheet(
                "QMenu{background:#121A2C;color:#EAF6FF;border:1px solid rgba(96,205,255,0.45);border-radius:10px;padding:6px;font-size:12.5px;}"
                "QMenu::item{padding:7px 18px;border-radius:7px;}"
                "QMenu::item:selected{background:rgba(96,205,255,0.28);color:#FFFFFF;}"
                "QMenu::separator{height:1px;background:rgba(96,205,255,0.18);margin:4px 8px;}");
            m->addAction("✨ Показать / скрыть виджет", this, [this]{ toggleWidget(); });
            m->addAction("💬 Открыть чат", this, [this]{ showWidget(); expand(true); });
            m->addAction("🎤 Сказать голосом", this, [this]{ showWidget(); expand(true); emit voiceButtonClicked(); });
            m->addSeparator();
            m->addAction("⏯ Пауза / Плей (медиа)", this, [this]{ sendPlayPauseKey(); });
            m->addAction("🔎 Google поиск", this, []{ QDesktopServices::openUrl(QUrl("https://www.google.com")); });
            m->addSeparator();
            m->addAction("Скрыть виджет", this, [this]{ playEventSound(AgentSoundEvent::Disable); hide(); });
            m_tray->setContextMenu(m);
            connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
                if (r == QSystemTrayIcon::Trigger || r == QSystemTrayIcon::DoubleClick) {
                    toggleWidget();
                }
            });
            // Анимация иконки в трее (~8 кадров/сек, минимальная нагрузка на ЦП)
            auto* trayAnim = new QTimer(this);
            trayAnim->setInterval(125);
            auto frames = std::make_shared<QVector<QIcon>>();
            for (int f = 0; f < 16; ++f) {
                frames->append(makeAgentTrayIcon((2.0 * M_PI * f) / 16.0));
            }
            auto idx = std::make_shared<int>(0);
            connect(trayAnim, &QTimer::timeout, this, [this, frames, idx]{
                if (m_tray && m_tray->isVisible() && !frames->isEmpty()) {
                    m_tray->setIcon((*frames)[*idx]);
                    *idx = (*idx + 1) % frames->size();
                }
            });
            trayAnim->start();
        }
        m_tray->show();
    } else if (m_tray) {
        m_tray->hide();
    }
}

namespace {
    HHOOK g_agentKbHook = nullptr;
    StereoAiWidget* g_agentPtr = nullptr;
    std::atomic<bool> g_agentHkEnabled{true};
    std::atomic<int>  g_agentHkPreset{0};
    DWORD g_agentLastTapVk = 0;
    qint64 g_agentLastTapMs = 0;
    bool g_agentKeyDownNow = false;
    bool g_agentOtherKey = false;

    bool isAgentModMatch(DWORD vk, int preset) {
        if (preset == 4) return vk == VK_LMENU || vk == VK_RMENU || vk == VK_MENU;
        if (preset == 5) return vk == VK_LCONTROL || vk == VK_RCONTROL || vk == VK_CONTROL;
        if (preset == 6) return vk == VK_LSHIFT || vk == VK_RSHIFT || vk == VK_SHIFT;
        return false;
    }

    LRESULT CALLBACK agentDoubleTapHookProc(int nCode, WPARAM wParam, LPARAM lParam) {
        if (nCode == HC_ACTION && g_agentPtr && g_agentHkEnabled.load()) {
            const int preset = g_agentHkPreset.load();
            auto* kb = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);
            if (kb && !(kb->flags & LLKHF_INJECTED)) {
                const bool isDown = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
                const bool isUp   = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);
                if (preset == 4 || preset == 5 || preset == 6) {
                    if (isAgentModMatch(kb->vkCode, preset)) {
                        if (isDown && !g_agentKeyDownNow) {
                            g_agentKeyDownNow = true;
                            g_agentOtherKey = false;
                        } else if (isUp && g_agentKeyDownNow) {
                            g_agentKeyDownNow = false;
                            if (!g_agentOtherKey) {
                                qint64 now = QDateTime::currentMSecsSinceEpoch();
                                if (g_agentLastTapVk == static_cast<DWORD>(preset) && (now - g_agentLastTapMs) <= 380) {
                                    g_agentLastTapVk = 0;
                                    g_agentLastTapMs = 0;
                                    QMetaObject::invokeMethod(g_agentPtr, []() {
                                        if (g_agentPtr) g_agentPtr->toggleWidget();
                                    }, Qt::QueuedConnection);
                                } else {
                                    g_agentLastTapVk = static_cast<DWORD>(preset);
                                    g_agentLastTapMs = now;
                                }
                            }
                        }
                    } else if (isDown) {
                        g_agentOtherKey = true;
                        g_agentLastTapVk = 0;
                    }
                } else if (preset == 7 && isDown && kb->vkCode == VK_RMENU) {
                    QMetaObject::invokeMethod(g_agentPtr, []() {
                        if (g_agentPtr) g_agentPtr->toggleWidget();
                    }, Qt::QueuedConnection);
                } else if (preset == 8 && isDown && kb->vkCode == VK_F8) {
                    QMetaObject::invokeMethod(g_agentPtr, []() {
                        if (g_agentPtr) g_agentPtr->toggleWidget();
                    }, Qt::QueuedConnection);
                }
            }
        }
        return CallNextHookEx(g_agentKbHook, nCode, wParam, lParam);
    }
}

void StereoAiWidget::registerHotkey(bool enable) {
    g_agentPtr = this;
    g_agentHkEnabled.store(enable);
    g_agentHkPreset.store(m_settings.hotkeyPreset);

    HWND hwnd = reinterpret_cast<HWND>(winId());
    if (m_hotkeyRegistered) {
        UnregisterHotKey(hwnd, kHotkeyId);
        m_hotkeyRegistered = false;
    }
    if (g_agentKbHook && (!enable || m_settings.hotkeyPreset < 4)) {
        UnhookWindowsHookEx(g_agentKbHook);
        g_agentKbHook = nullptr;
    }
    if (!enable) return;

    if (m_settings.hotkeyPreset >= 4) {
        if (!g_agentKbHook) {
            g_agentKbHook = SetWindowsHookExW(WH_KEYBOARD_LL, agentDoubleTapHookProc, GetModuleHandleW(nullptr), 0);
        }
        return;
    }

    UINT mods = MOD_CONTROL | MOD_ALT;
    UINT vk = VK_SPACE;
    switch (m_settings.hotkeyPreset) {
    case 1: mods = MOD_CONTROL | MOD_SHIFT; vk = VK_SPACE; break;
    case 2: mods = MOD_ALT; vk = VK_SPACE; break;
    case 3: mods = MOD_CONTROL | MOD_ALT; vk = 'A'; break;
    default: break;
    }
    if (RegisterHotKey(hwnd, kHotkeyId, mods | MOD_NOREPEAT, vk)) {
        m_hotkeyRegistered = true;
        AppLogger::log("Stereo Agent: глобальная горячая клавиша зарегистрирована");
    }
}

bool StereoAiWidget::nativeEvent(const QByteArray&, void* message, qintptr* result) {
    MSG* msg = static_cast<MSG*>(message);
    if (msg && msg->message == WM_HOTKEY && msg->wParam == kHotkeyId) {
        playCue(true);
        if (!isVisible()) {
            showWidget();
            expand(true);
        } else {
            expand(!m_expanded);
        }
        if (result) *result = 0;
        return true;
    }
    return false;
}

void StereoAiWidget::applySettings(const StereoAgentSettings& s) {
    m_settings = s;
    saveSettings(s);
    if (!m_expanded) {
        QRect r = geometry();
        QPoint c = r.center();
        QRect nr(0, 0, m_settings.orbSize, m_settings.orbSize);
        nr.moveCenter(c);
        setGeometry(nr);
        m_collapsedRect = nr;
    }
    registerHotkey(m_settings.globalHotkey);
    updateTrayIcon();
    update();
}

QString StereoAiWidget::soundEventKey(AgentSoundEvent ev) {
    switch (ev) {
    case AgentSoundEvent::Click:      return "click";
    case AgentSoundEvent::Thinking:   return "thinking";
    case AgentSoundEvent::Reply:      return "reply";
    case AgentSoundEvent::Select:     return "select";
    case AgentSoundEvent::Minimize:   return "minimize";
    case AgentSoundEvent::Disable:    return "disable";
    case AgentSoundEvent::Send:       return "send";
    case AgentSoundEvent::VoiceInput: return "voice";
    }
    return "click";
}

QString StereoAiWidget::soundEventLabel(AgentSoundEvent ev) {
    switch (ev) {
    case AgentSoundEvent::Click:      return "Нажатие на виджет";
    case AgentSoundEvent::Thinking:   return "Когда агент думает";
    case AgentSoundEvent::Reply:      return "Получен ответ";
    case AgentSoundEvent::Select:     return "Выбор пункта / капсулы";
    case AgentSoundEvent::Minimize:   return "Сворачивание";
    case AgentSoundEvent::Disable:    return "Отключение / скрытие";
    case AgentSoundEvent::Send:       return "Отправка запроса";
    case AgentSoundEvent::VoiceInput: return "Голосовой ввод (микрофон)";
    }
    return "Событие";
}

QString StereoAiWidget::customSoundPath(AgentSoundEvent ev) {
    return QSettings().value("StereoAgent/Sound_" + soundEventKey(ev), "").toString().trimmed();
}

void StereoAiWidget::setCustomSoundPath(AgentSoundEvent ev, const QString& path) {
    QSettings().setValue("StereoAgent/Sound_" + soundEventKey(ev), path.trimmed());
}

void StereoAiWidget::playEventSound(AgentSoundEvent ev) {
    if (!m_settings.soundCue) return;
    const QString custom = customSoundPath(ev);
    if (!custom.isEmpty() && QFile::exists(custom)) {
        const QString native = QDir::toNativeSeparators(custom);
        if (native.endsWith(".wav", Qt::CaseInsensitive)) {
            PlaySoundW(reinterpret_cast<const wchar_t*>(native.utf16()), nullptr,
                       SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
            return;
        }
        // MP3 / WMA и другие форматы — через скрытый MediaPlayer
        QString esc = native;
        esc.replace("'", "''");
        const QString ps = QString(
            "Add-Type -AssemblyName presentationCore;"
            "$p=New-Object System.Windows.Media.MediaPlayer;"
            "$p.Open([uri]'%1');$p.Play();"
            "Start-Sleep -Milliseconds 250;"
            "$t=0;while($p.NaturalDuration.HasTimeSpan -and $p.Position -lt $p.NaturalDuration.TimeSpan -and $t -lt 60){Start-Sleep -Milliseconds 100;$t++};"
            "$p.Close()").arg(esc);
        QProcess::startDetached("powershell.exe", {"-NoProfile", "-NonInteractive", "-WindowStyle", "Hidden", "-Command", ps});
        return;
    }

    int style = m_settings.cueStyle;
    std::thread([ev, style]() {
        const int base = (style == 1) ? -80 : (style == 2 ? 180 : 0);
        switch (ev) {
        case AgentSoundEvent::Click:      Beep(660 + base, 55); break;
        case AgentSoundEvent::Thinking:   Beep(500 + base, 40); Beep(560 + base, 40); break;
        case AgentSoundEvent::Reply:      Beep(780 + base, 60); Beep(980 + base, 75); break;
        case AgentSoundEvent::Select:     Beep(720 + base, 40); break;
        case AgentSoundEvent::Minimize:   Beep(540 + base, 55); Beep(410 + base, 60); break;
        case AgentSoundEvent::Disable:    Beep(440 + base, 70); Beep(320 + base, 90); break;
        case AgentSoundEvent::Send:       Beep(620 + base, 45); Beep(820 + base, 50); break;
        case AgentSoundEvent::VoiceInput: Beep(880 + base, 55); Beep(1100 + base, 60); break;
        }
    }).detach();
}

void StereoAiWidget::playCue(bool startCue) {
    playEventSound(startCue ? AgentSoundEvent::Click : AgentSoundEvent::Minimize);
}

void StereoAiWidget::triggerTest() {
    showWidget();
    playCue(true);
    if (!m_expanded) expand(true);
    if (m_settings.ttsEnabled) {
        StereoTts::instance().speak("Привет! Я Стерео Агент. Готов помочь с любым окном.");
    }
}

void StereoAiWidget::submitExternalPrompt(const QString& text) {
    if (text.trimmed().isEmpty()) return;
    showWidget();
    if (!m_expanded) expand(true);
    m_input->setText(text.trimmed());
    ask();
}

void StereoAiWidget::enforceTop() {
    SetWindowPos(reinterpret_cast<HWND>(winId()), HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void StereoAiWidget::showWidget() {
    m_autoHidden = false;
    m_lastInteractMs = QDateTime::currentMSecsSinceEpoch();
    if (!isVisible()) {
        flyOutFromEdge();
        playCue(true);
        AppLogger::log("Stereo Agent: виджет показан");
    } else {
        if (m_edgeGlowWin) static_cast<EdgeGlowStripWidget*>(m_edgeGlowWin)->hideGlow();
    }
    enforceTop();
}

void StereoAiWidget::toggleWidget() {
    if (isVisible()) {
        playEventSound(AgentSoundEvent::Disable);
        hideCapsuleMenu();
        hideToNearestEdge();
    } else {
        showWidget();
    }
}

void StereoAiWidget::animateTo(const QRect& r, int ms) {
    m_geoAnim->stop();
    QEasingCurve ec(ms == 520 ? QEasingCurve::OutBack : QEasingCurve::InOutCubic);
    ec.setOvershoot(0.65);
    m_geoAnim->setEasingCurve(ec);
    m_geoAnim->setDuration(ms);
    m_geoAnim->setStartValue(geometry());
    m_geoAnim->setEndValue(r);
    m_geoAnim->start();
}

void StereoAiWidget::flyToCursorForQuickLook(const QPoint& cursorPos, std::function<void()> onArrived) {
    int token = ++m_qlFlyToken;
    int sz = m_settings.orbSize;
    if (!m_quickLookActive) {
        m_wasHiddenBeforeQuickLook = (m_autoHidden || !isVisible());
        if (m_wasHiddenBeforeQuickLook) {
            QScreen* scr = QGuiApplication::primaryScreen();
            QRect a = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);
            QRect rest = m_savedPosBeforeHide;
            if (!rest.isValid() || rest.width() != sz) {
                QSettings st;
                int sx = qBound(a.left() + 6, st.value("StereoAgent/PosX", a.right() - sz - 14).toInt(), a.right() - sz - 6);
                int sy = qBound(a.top() + 6, st.value("StereoAgent/PosY", a.center().y() - sz / 2).toInt(), a.bottom() - sz - 6);
                rest = QRect(sx, sy, sz, sz);
            }
            m_quickLookReturnRect = rest;
            bool fromRight = (rest.center().x() >= a.center().x());
            int startX = fromRight ? (a.right() - sz / 2) : (a.left() - sz / 2);
            setGeometry(startX, rest.y(), sz, sz);
        } else {
            m_quickLookReturnRect = geometry();
        }
        m_quickLookActive = true;
    }
    m_autoHidden = false;
    m_lastInteractMs = QDateTime::currentMSecsSinceEpoch();
    if (m_edgeGlowWin) static_cast<EdgeGlowStripWidget*>(m_edgeGlowWin)->hideGlow();
    if (m_expanded) expand(false);
    setWindowOpacity(1.0);
    if (!isVisible()) show();
    raise();
    enforceTop();

    QScreen* s = QGuiApplication::screenAt(cursorPos);
    if (!s) s = QGuiApplication::primaryScreen();
    QRect avail = s ? s->availableGeometry() : QRect(0, 0, 1920, 1080);
    int tx = qBound(avail.left() + 8, cursorPos.x() - sz / 2, avail.right() - sz - 8);
    int ty = qBound(avail.top() + 8, cursorPos.y() - sz / 2, avail.bottom() - sz - 8);
    animateTo(QRect(tx, ty, sz, sz), 220);
    playEventSound(AgentSoundEvent::Select);

    if (onArrived) {
        QTimer::singleShot(230, this, [this, token, onArrived]() {
            if (m_qlFlyToken == token && m_quickLookActive) {
                onArrived();
            }
        });
    }
}

void StereoAiWidget::returnFromQuickLook(const QPoint& fromCenterPos) {
    ++m_qlFlyToken;
    if (!m_quickLookActive) return;
    m_quickLookActive = false;
    const bool returnToEdge = m_wasHiddenBeforeQuickLook;
    m_wasHiddenBeforeQuickLook = false;
    m_autoHidden = false;
    m_lastInteractMs = QDateTime::currentMSecsSinceEpoch();

    if (m_expanded) return;

    int sz = m_settings.orbSize;
    if (!fromCenterPos.isNull()) {
        setGeometry(fromCenterPos.x() - sz / 2, fromCenterPos.y() - sz / 2, sz, sz);
    }
    setWindowOpacity(1.0);
    if (!isVisible()) show();
    raise();
    enforceTop();

    QRect dest = m_quickLookReturnRect;
    if (!dest.isValid()) {
        QScreen* scr = QGuiApplication::primaryScreen();
        QRect a = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);
        dest = QRect(a.right() - sz - 14, a.center().y() - sz / 2, sz, sz);
    }

    if (returnToEdge) {
        // Если помощник вылетал из скрытого состояния у края — возвращаем прямо к его краю (слева/справа/сверху)
        QScreen* scr = QGuiApplication::screenAt(dest.center());
        if (!scr) scr = QGuiApplication::primaryScreen();
        QRect a = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);
        const int dLeft  = qAbs(dest.center().x() - a.left());
        const int dRight = qAbs(a.right() - dest.center().x());
        const int dTop   = qAbs(dest.center().y() - a.top());
        int edge = (dTop <= dLeft && dTop <= dRight) ? 2 : (dLeft < dRight ? 0 : 1);
        m_savedPosBeforeHide = dest;
        m_hiddenEdge = edge;
        QRect edgeTarget = dest;
        if (edge == 2)      edgeTarget.moveTop(a.top() - sz - 10);
        else if (edge == 0) edgeTarget.moveLeft(a.left() - sz - 10);
        else                edgeTarget.moveLeft(a.right() + 10);

        m_geoAnim->stop();
        m_geoAnim->setEasingCurve(QEasingCurve::InOutCubic);
        m_geoAnim->setDuration(360);
        m_geoAnim->setStartValue(geometry());
        m_geoAnim->setEndValue(edgeTarget);
        m_geoAnim->start();

        int token = m_qlFlyToken;
        QTimer::singleShot(370, this, [this, token, a]() {
            if (m_qlFlyToken != token || m_expanded || m_quickLookActive) return;
            m_autoHidden = true;
            hide();
            if (!m_edgeGlowWin) {
                auto* eg = new EdgeGlowStripWidget(nullptr);
                eg->onHoverWake = [this]() { flyOutFromEdge(); };
                m_edgeGlowWin = eg;
            }
            int coord = (m_hiddenEdge == 2) ? m_savedPosBeforeHide.center().x() : m_savedPosBeforeHide.center().y();
            static_cast<EdgeGlowStripWidget*>(m_edgeGlowWin)->showAtEdge(a, coord, m_hiddenEdge);
        });
    } else {
        // Возвращаем квадратики точно на прежнее место на экране, откуда они вылетели
        m_collapsedRect = dest;
        animateTo(dest, 360);
    }
}

void StereoAiWidget::startQuickLookAudioOverlay(const QPoint& cursorPos, const QString& trackTitle,
                                                std::function<void()> onPlayPause,
                                                std::function<void()> onPrev,
                                                std::function<void()> onNext,
                                                std::function<void()> onClose) {
    m_qlAudioActive = true;
    m_qlAudioOnPlayPause = std::move(onPlayPause);
    m_qlAudioOnPrev = std::move(onPrev);
    m_qlAudioOnNext = std::move(onNext);
    m_qlAudioOnClose = std::move(onClose);
    m_mediaTrackTitle = trackTitle;
    m_isPlaying = true;
    flyToCursorForQuickLook(cursorPos, nullptr);
}

void StereoAiWidget::updateQuickLookAudioOverlay(const QString& trackTitle, bool isPlaying) {
    if (!m_qlAudioActive) return;
    if (!trackTitle.isEmpty()) m_mediaTrackTitle = trackTitle;
    m_isPlaying = isPlaying;
    update();
}

void StereoAiWidget::stopQuickLookAudioOverlay() {
    if (!m_qlAudioActive) return;
    m_qlAudioActive = false;
    m_qlAudioOnPlayPause = nullptr;
    m_qlAudioOnPrev = nullptr;
    m_qlAudioOnNext = nullptr;
    m_qlAudioOnClose = nullptr;
    returnFromQuickLook();
}

void StereoAiWidget::snapToEdge() {
    QScreen* s = QGuiApplication::screenAt(geometry().center());
    if (!s) s = QGuiApplication::primaryScreen();
    QRect a = s->availableGeometry();
    int x = (geometry().center().x() < a.center().x()) ? a.left() + 10 : a.right() - width() - 10;
    int y = qBound(a.top() + 10, geometry().y(), a.bottom() - height() - 10);
    animateTo(QRect(x, y, width(), height()), 450);
}

void StereoAiWidget::hideCapsuleMenu() {
    if (m_capsulePopup) {
        m_capsulePopup->hide();
        m_capsulePopup->deleteLater();
        m_capsulePopup = nullptr;
    }
}

void StereoAiWidget::showCapsuleMenu() {
    if (m_capsulePopup) { hideCapsuleMenu(); return; }
    QScreen* s = QGuiApplication::screenAt(geometry().center());
    if (!s) s = QGuiApplication::primaryScreen();
    const QRect a = s->availableGeometry();
    const bool openUp = geometry().center().y() > a.center().y();

    const QStringList dis = QSettings().value("StereoAgent/DisabledActions").toStringList();
    QVector<QPair<QString, std::function<void()>>> items = {
        {"💬 Чат", [this]{ expand(true); }},
    };
    auto addQuick = [&](const QString& key, const QString& label, std::function<void()> fn) {
        if (!dis.contains(key)) items.append({label, fn});
    };
    addQuick("explorer", "📁 Проводник", []{ ShellExecuteW(nullptr, L"open", L"explorer.exe", nullptr, nullptr, SW_SHOWNORMAL); });
    addQuick("calc", "🧮 Калькулятор", []{ ShellExecuteW(nullptr, L"open", L"calc.exe", nullptr, nullptr, SW_SHOWNORMAL); });
    addQuick("taskmgr", "📊 Диспетчер задач", []{ ShellExecuteW(nullptr, L"open", L"taskmgr.exe", nullptr, nullptr, SW_SHOWNORMAL); });
    addQuick("snip", "📸 Скриншот", []{ ShellExecuteW(nullptr, L"open", L"ms-screenclip:", nullptr, nullptr, SW_SHOWNORMAL); });
    addQuick("notepad", "📝 Блокнот", []{ ShellExecuteW(nullptr, L"open", L"notepad.exe", nullptr, nullptr, SW_SHOWNORMAL); });
    addQuick("settings", "⚙ Параметры Win", []{ ShellExecuteW(nullptr, L"open", L"ms-settings:", nullptr, nullptr, SW_SHOWNORMAL); });
    addQuick("terminal", "💻 Терминал", []{ ShellExecuteW(nullptr, L"open", L"wt.exe", nullptr, nullptr, SW_SHOWNORMAL); });
    addQuick("bin", "🗑 Корзина", []{ ShellExecuteW(nullptr, L"open", L"shell:RecycleBinFolder", nullptr, nullptr, SW_SHOWNORMAL); });
    addQuick("pomodoro", m_pomodoroLeftSec > 0 ? QString("⏹ Помодоро (%1:%2)").arg(m_pomodoroLeftSec/60).arg(m_pomodoroLeftSec%60, 2, 10, QChar('0')) : "⏱ Помодоро 25м",
             [this]{ if (m_pomodoroLeftSec > 0) stopPomodoro(); else startPomodoro(); });
    addQuick("reminders", m_reminders.isEmpty() ? "🔔 Таймер / Напоминание" : QString("🔔 Таймеры (%1)").arg(m_reminders.size()),
             [this]{ openRemindersDialog(); });
    addQuick("clockorbit", "🕒 Показать время (3D)",
             [this]{ triggerOrbitalBanner(QTime::currentTime().toString("HH:mm"), 6200); });
    addQuick("lock", "🔒 Заблокировать ПК", []{ LockWorkStation(); });
    addQuick("google", "🔎 Google", [this]{
        expand(true);
        if (m_input) {
            if (!m_input->text().trimmed().isEmpty()) searchGoogleInline();
            else m_input->setFocus();
        }
    });
    addQuick("media", m_mediaPinned ? "🎵 Скрыть плеер" : "🎵 Плеер на бейдже", [this]{
        m_mediaPinned = !m_mediaPinned;
        if (m_mediaPinned && m_mediaTrackTitle.isEmpty()) m_mediaTrackTitle = "Медиаплеер Windows";
        update();
    });
    for (const auto& b : loadBindings()) {
        QString path = b.path;
        items.append({b.trigger, [path]{
            if (path.startsWith("http://") || path.startsWith("https://")) QDesktopServices::openUrl(QUrl(path));
            else QDesktopServices::openUrl(QUrl::fromLocalFile(path));
        }});
    }
    items.append({"➕ Добавить программу / ярлык…", [this]{
        QDialog dlg;
        dlg.setWindowFlags(dlg.windowFlags() | Qt::WindowStaysOnTopHint);
        dlg.setWindowTitle("Добавить быстрый запуск — Stereo Agent");
        dlg.setMinimumWidth(420);
        dlg.setStyleSheet("QDialog{background:#0E1524;color:#E6F2FF;}QLabel{color:#CFE9FF;}QLineEdit{background:rgba(255,255,255,0.08);color:#fff;border:1px solid rgba(96,205,255,0.35);border-radius:7px;padding:6px 10px;}");
        auto* vl = new QVBoxLayout(&dlg);
        auto* form = new QFormLayout();
        auto* nameEdit = new QLineEdit(&dlg);
        nameEdit->setPlaceholderText("Название (напр.: Telegram, Браузер, Работа)");
        auto* pathEdit = new QLineEdit(&dlg);
        pathEdit->setPlaceholderText("Путь к .exe / .lnk / файлу или ссылка https://...");
        auto* pickRow = new QHBoxLayout();
        auto* browseBtn = new QPushButton("Обзор…", &dlg);
        browseBtn->setStyleSheet("QPushButton{background:rgba(255,255,255,0.10);color:#fff;border:1px solid rgba(255,255,255,0.2);border-radius:7px;padding:6px 12px;}");
        pickRow->addWidget(pathEdit, 1);
        pickRow->addWidget(browseBtn);
        form->addRow("Название:", nameEdit);
        form->addRow("Путь / URL:", pickRow);
        vl->addLayout(form);
        auto* btnRow = new QHBoxLayout();
        auto* saveBtn = new QPushButton("Добавить", &dlg);
        auto* cancelBtn = new QPushButton("Отмена", &dlg);
        saveBtn->setStyleSheet("QPushButton{background:#60CDFF;color:#001F2A;border:none;border-radius:8px;padding:7px 16px;font-weight:700;}");
        cancelBtn->setStyleSheet(browseBtn->styleSheet());
        btnRow->addStretch();
        btnRow->addWidget(cancelBtn);
        btnRow->addWidget(saveBtn);
        vl->addLayout(btnRow);
        QObject::connect(browseBtn, &QPushButton::clicked, &dlg, [&]{
            QString fp = QFileDialog::getOpenFileName(&dlg, "Выберите программу, ярлык или файл");
            if (!fp.isEmpty()) {
                pathEdit->setText(fp);
                if (nameEdit->text().trimmed().isEmpty()) nameEdit->setText(QFileInfo(fp).completeBaseName());
            }
        });
        QObject::connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
        QObject::connect(saveBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
        if (dlg.exec() == QDialog::Accepted) {
            const QString nm = nameEdit->text().trimmed();
            const QString pt = pathEdit->text().trimmed();
            if (!nm.isEmpty() && !pt.isEmpty()) {
                auto list = StereoAiWidget::loadBindings();
                list.append({nm, pt});
                StereoAiWidget::saveBindings(list);
                playEventSound(AgentSoundEvent::Reply);
                QTimer::singleShot(80, this, [this]{ showCapsuleMenu(); });
            }
        }
    }});

    // Контекстное меню в стиле Windows 11 Fluent 2 (Acrylic Dark) + кнопка открытия StereoTweaker Win11
    QMenu win11Menu(this);
    win11Menu.setWindowFlags(win11Menu.windowFlags() | Qt::WindowStaysOnTopHint);
    win11Menu.setStyleSheet(
        "QMenu { background-color: #2C2C2C; color: #F3F3F3; border: 1px solid rgba(255,255,255,0.12); border-radius: 8px; padding: 5px; font-family: 'Segoe UI Variable','Segoe UI',sans-serif; font-size: 12.5px; }"
        "QMenu::item { padding: 7px 22px 7px 14px; border-radius: 5px; margin: 1px 2px; }"
        "QMenu::item:selected { background-color: rgba(96,205,255,0.20); color: #FFFFFF; }"
        "QMenu::separator { height: 1px; background: rgba(255,255,255,0.09); margin: 4px 10px; }"
    );

    QAction* openAppAct = win11Menu.addAction("🪟  Открыть StereoTweaker Win11");
    connect(openAppAct, &QAction::triggered, this, [this]() {
        playEventSound(AgentSoundEvent::Select);
        emit openMainAppRequested();
    });
    win11Menu.addSeparator();

    for (int i = 0; i < items.size(); ++i) {
        if (i == 1) win11Menu.addSeparator();
        auto fn = items[i].second;
        QAction* act = win11Menu.addAction(items[i].first);
        connect(act, &QAction::triggered, this, [this, fn]() {
            playEventSound(AgentSoundEvent::Select);
            fn();
        });
    }
    win11Menu.addSeparator();
    QAction* hideEdgeAct = win11Menu.addAction("➡  Скрыть к ближайшему краю");
    connect(hideEdgeAct, &QAction::triggered, this, [this]() { hideToNearestEdge(); });

    playCue(true);
    win11Menu.exec(QCursor::pos());
}

void StereoAiWidget::captureUnder() {
    m_shot = QPixmap();
    m_winInfo.clear();
    HWND self = reinterpret_cast<HWND>(winId());
    QPoint c = geometry().center();
    HWND found = nullptr;
    for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT)) {
        if (h == self || !IsWindowVisible(h) || IsIconic(h)) continue;
        if (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) continue;
        RECT r; GetWindowRect(h, &r);
        if (c.x() >= r.left && c.x() <= r.right && c.y() >= r.top && c.y() <= r.bottom) {
            wchar_t t[256] = {}; GetWindowTextW(h, t, 255);
            if (t[0]) { found = h; break; }
        }
    }
    if (!found) {
        m_ctxLbl->setText("Вижу: рабочий стол");
        return;
    }
    wchar_t title[256] = {}; GetWindowTextW(found, title, 255);
    RECT r; GetWindowRect(found, &r);
    int w = r.right - r.left, h = r.bottom - r.top;
    if (w > 0 && h > 0) {
        HDC dc = GetDC(nullptr), mem = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, w, h);
        SelectObject(mem, bmp);
        if (PrintWindow(found, mem, 2))
            m_shot = QPixmap::fromImage(QImage::fromHBITMAP(bmp).convertToFormat(QImage::Format_RGB32));
        DeleteObject(bmp); DeleteDC(mem); ReleaseDC(nullptr, dc);
    }
    m_winInfo = QString::fromWCharArray(title);
    m_ctxLbl->setText("Вижу окно: " + m_winInfo.left(70));
    AppLogger::log("Stereo Agent: окно под виджетом — " + m_winInfo);
}

void StereoAiWidget::expand(bool on) {
    hideCapsuleMenu();
    m_expanded = on;
    QScreen* scr = QGuiApplication::screenAt(geometry().center());
    if (!scr) scr = QGuiApplication::primaryScreen();
    QRect a = scr->availableGeometry();
    if (on) {
        m_collapsedRect = QRect(geometry().topLeft(), QSize(m_settings.orbSize, m_settings.orbSize));
        captureUnder();
        playEventSound(AgentSoundEvent::Click);
        bool right = m_collapsedRect.center().x() > a.center().x();
        int x = right ? m_collapsedRect.right() - kChat.width() + 1 : m_collapsedRect.left();
        x = qBound(a.left() + 8, x, a.right() - kChat.width() - 8);
        int y = qBound(a.top() + 8, m_collapsedRect.top(), a.bottom() - kChat.height() - 8);
        animateTo(QRect(x, y, kChat.width(), kChat.height()), 520);
        QTimer::singleShot(240, this, [this]{
            if (!m_expanded) return;
            for (auto* w : findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly)) w->show();
            m_input->setFocus();
        });
        setWindowFlag(Qt::WindowDoesNotAcceptFocus, false);
        show();
        activateWindow();
        enforceTop();
    } else {
        playEventSound(AgentSoundEvent::Minimize);
        for (auto* w : findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly)) w->hide();
        int sz = m_settings.orbSize;
        animateTo(QRect(m_collapsedRect.topLeft(), QSize(sz, sz)), 440);
    }
    update();
}

void StereoAiWidget::ask() {
    const QString q = m_input->text().trimmed();
    if (q.isEmpty()) return;
    m_input->clear();
    m_out->append("<p><b style='color:#60CDFF'>Вы:</b> " + q.toHtmlEscaped() + "</p>");
    AppLogger::log("Stereo Agent вопрос: " + q);

    // Проверка пользовательских привязок файлов
    const QString qLow = q.toLower();
    for (const auto& b : loadBindings()) {
        if (!b.trigger.isEmpty() && qLow.contains(b.trigger.toLower())) {
            if (b.path.startsWith("http://") || b.path.startsWith("https://"))
                QDesktopServices::openUrl(QUrl(b.path));
            else
                QDesktopServices::openUrl(QUrl::fromLocalFile(b.path));
            QString msg = "Открываю привязку «" + b.trigger + "».";
            m_out->append("<p><b style='color:#60CDFF'>Stereo Agent:</b> " + msg.toHtmlEscaped() + "</p>");
            appendHistory(q, msg, m_winInfo);
            emit historyChanged();
            return;
        }
    }

    playEventSound(AgentSoundEvent::Send);
    const QString win = m_winInfo;
    const QString baseSys = m_settings.systemPrompt.trimmed().isEmpty() ? defaultSystemPrompt() : m_settings.systemPrompt;
    const QString sys = baseSys + activeSkillsPromptSuffix() + (win.isEmpty() ? QString() : (" Пользователь сейчас смотрит на окно: «" + win + "»."));
    const bool useHermes = HermesAgentBridge::isChatHermesModeEnabled();
    QPointer<StereoAiWidget> self(this);
    m_out->append(useHermes
        ? "<p style='color:#C4B5FD;font-size:11.5px;'>⚡ Hermes Agent выполняет задачу (без прав администратора)…</p>"
        : "<p style='color:#8FA8C8;font-size:11.5px;'>Думаю…</p>");
    playEventSound(AgentSoundEvent::Thinking);
    std::thread([self, sys, q, win, useHermes]{
        bool u = false;
        QString prov;
        QString ans;
        if (useHermes) {
            ans = HermesAgentBridge::runTask(q, win, &u);
            prov = (HermesAgentBridge::safetyMode() == HermesSafetyMode::Autonomous)
                ? "Hermes Autonomous" : "Hermes Safe";
        } else {
            ans = AiAssistant::ask(sys, q, &u, &prov);
        }
        if (!self) return;
        QMetaObject::invokeMethod(self.data(), [self, q, ans, win, prov]() mutable {
            if (!self) return;
            if (ans.trimmed().isEmpty()) {
                ans = "Сейчас недоступны ни локальная LLM, ни интернет. Откройте Stereo Agent → Модели или нажмите Google.";
            }
            const QString tag = prov.isEmpty() ? QString() : QString(" <span style='color:#7E97B8;font-size:10.5px;'>(%1)</span>").arg(prov.toHtmlEscaped());
            self->m_out->append("<p><b style='color:#60CDFF'>Stereo Agent:</b>" + tag + "<br>" + ans.toHtmlEscaped().replace("\n", "<br>") + "</p>");
            StereoAiWidget::appendHistory(q, ans, win);
            emit self->historyChanged();
            self->playEventSound(AgentSoundEvent::Reply);
            AppLogger::log("Stereo Agent ответ [" + prov + "]: " + ans.left(200));
            if (self->m_settings.ttsEnabled) StereoTts::instance().speak(ans);
        }, Qt::QueuedConnection);
    }).detach();
}

void StereoAiWidget::searchGoogleInline() {
    const QString q = m_input->text().trimmed();
    if (q.isEmpty()) {
        playEventSound(AgentSoundEvent::Select);
        QDesktopServices::openUrl(QUrl("https://www.google.com"));
        return;
    }
    playEventSound(AgentSoundEvent::Send);
    m_out->append("<p><b style='color:#7CE070'>Google:</b> " + q.toHtmlEscaped() + " <span style='color:#8FA8C8;'>— ищу…</span></p>");
    playEventSound(AgentSoundEvent::Thinking);
    const QString win = m_winInfo;
    QPointer<StereoAiWidget> self(this);
    std::thread([self, q, win]{
        const auto results = AiAssistant::searchWebInline(q, 5);
        if (!self) return;
        QMetaObject::invokeMethod(self.data(), [self, q, win, results]{
            if (!self) return;
            const QString gUrl = "https://www.google.com/search?q=" + QString::fromLatin1(QUrl::toPercentEncoding(q));
            if (results.isEmpty()) {
                self->m_out->append(QString("<p style='color:#E6F2FF;'>Не удалось загрузить выдачу прямо в чат. <a style='color:#60CDFF;' href='%1'>Открыть в Google ↗</a></p>").arg(gUrl));
            } else {
                QString html = "<div style='margin:4px 0 8px 0;'>";
                QString plain;
                for (const auto& r : results) {
                    html += QString("<div style='margin-bottom:7px;'><a style='color:#75D4FF;font-weight:600;text-decoration:none;' href='%1'>%2</a><div style='color:#D5E6FA;font-size:12px;'>%3</div></div>")
                                .arg(r.url.toHtmlEscaped(), r.title.toHtmlEscaped(), r.snippet.toHtmlEscaped());
                    plain += r.title + " — " + r.snippet + "\n";
                }
                html += QString("<div><a style='color:#7CE070;font-size:11.5px;' href='%1'>Открыть полную выдачу в Google ↗</a></div></div>").arg(gUrl);
                self->m_out->append(html);
                StereoAiWidget::appendHistory("Google: " + q, plain.trimmed(), win);
                emit self->historyChanged();
                if (self->m_settings.ttsEnabled && !results.first().snippet.isEmpty()) {
                    StereoTts::instance().speak(results.first().snippet.left(240));
                }
            }
            self->playEventSound(AgentSoundEvent::Reply);
        }, Qt::QueuedConnection);
    }).detach();
}

void StereoAiWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);

    // Непрерывный коэффициент раскрытия 0.0 -> 1.0 (0 прыжков при сборке и разборке 4 квадратиков!)
    const qreal splitT = qBound(0.0, qreal(width() - m_settings.orbSize) / qMax<qreal>(1.0, kChat.width() - m_settings.orbSize), 1.0);
    if (splitT > 0.015) {
        const QRectF cardR = QRectF(rect()).adjusted(6, 6, -6, -6);
        p.setBrush(QColor(32, 32, 32, int(244 * splitT)));
        p.setPen(QPen(QColor(255, 255, 255, int(30 * splitT)), 1.0));
        p.drawRoundedRect(cardR, 12, 12);
        StereoAiOrb::drawAnimatedTiles(p, cardR, m_phase, splitT, 0.0, m_topRightTileHover);
        return;
    }

    QRectF orb = QRectF(rect()).adjusted(2, 2, -2, -2);

    // 3D-орбита времени/таймера: быстрый вылет (0..0.18) -> пауза в центре (~3.5с, 0.18..0.82) -> быстрое исчезновение (0.82..1.0)
    auto drawUniversalOrbitPass = [&](bool frontPass) {
        if (!m_orbitBannerActive || m_expanded || m_orbitBannerText.isEmpty()) return;
        const QPointF c = orb.center();
        const qreal rx = orb.width() * 0.39;
        const qreal ry = orb.height() * 0.21;
        const qreal tiltRad = -0.18;
        const QString txt = m_orbitBannerText;
        const int n = txt.size();

        const qreal t = qBound(0.0, m_orbitBannerProgress, 1.0);
        qreal env = 1.0;
        qreal baseAngle = M_PI * 0.5; // ровно спереди по центру!
        if (t < 0.18) {
            qreal u = t / 0.18;
            qreal easeOut = 1.0 - qPow(1.0 - u, 3.0);
            env = u;
            baseAngle = -M_PI * 0.55 + easeOut * (M_PI * 1.05);
        } else if (t > 0.82) {
            qreal u = (t - 0.82) / 0.18;
            qreal easeIn = u * u * u;
            env = 1.0 - u;
            baseAngle = M_PI * 0.5 + easeIn * (M_PI * 1.05);
        } else {
            // Остановка по центру на несколько секунд с мягким дыханием
            qreal holdU = (t - 0.18) / 0.64;
            baseAngle = M_PI * 0.5 + 0.06 * qSin(holdU * M_PI * 2.0);
        }
        const qreal charStep = 0.23;

        for (int i = 0; i < n; ++i) {
            const qreal a = baseAngle - (i - (n - 1) * 0.5) * charStep;
            const qreal z = qSin(a);
            if ((z >= 0.0) != frontPass) continue;

            const qreal x0 = rx * qCos(a);
            const qreal y0 = ry * qSin(a);
            const qreal x = c.x() + x0 * qCos(tiltRad) - y0 * qSin(tiltRad);
            const qreal y = c.y() + x0 * qSin(tiltRad) + y0 * qCos(tiltRad);

            const qreal depthScale = 0.68 + 0.44 * ((z + 1.0) * 0.5);
            const qreal alpha = env * (frontPass ? (0.80 + 0.20 * z) : (0.18 + 0.30 * (z + 1.0)));

            p.save();
            p.translate(x, y);
            p.rotate(qRadiansToDegrees(tiltRad) * 0.45 - qCos(a) * 6.0);
            p.scale(depthScale, depthScale);
            p.setOpacity(qBound(0.0, alpha, 1.0));

            QFont f("Segoe UI Variable", 13, QFont::Black);
            f.setPixelSize(qBound(12, int(orb.height() * 0.17), 20));
            p.setFont(f);

            const QString chStr = txt.mid(i, 1);
            if (frontPass) {
                p.setPen(QColor(0, 12, 32, 220));
                p.drawText(QRectF(-15, -14, 32, 32), Qt::AlignCenter, chStr);
                p.setPen(QColor(96, 205, 255, 220));
                p.drawText(QRectF(-16, -15, 32, 32), Qt::AlignCenter, chStr);
                p.setPen(QColor(255, 255, 255, 255));
                p.drawText(QRectF(-16, -16, 32, 32), Qt::AlignCenter, chStr);
            } else {
                p.setPen(QColor(150, 215, 255, 180));
                p.drawText(QRectF(-16, -16, 32, 32), Qt::AlignCenter, chStr);
            }
            p.restore();
        }
    };

    // Плавный профиль 3D-колокольчика (вылет -> звон в центре -> уход)
    qreal bellT = 0.0;
    if (m_bellAlertActive) {
        const qreal bt = qBound(0.0, m_bellAlertProgress, 1.0);
        if (bt < 0.14) bellT = bt / 0.14;
        else if (bt > 0.86) bellT = (1.0 - bt) / 0.14;
        else bellT = 1.0;
    }

    drawUniversalOrbitPass(false);
    StereoAiOrb::drawAnimatedTiles(p, orb, m_phase, 0.0, bellT);
    drawUniversalOrbitPass(true);

    // Если активен Помодоро или ближайший таймер — рисуем компактную неоновую плашку обратного отсчёта на бейдже
    if (!m_expanded) {
        qint64 showSec = -1;
        qreal progressFrac = 0.0;
        if (m_pomodoroLeftSec > 0) {
            showSec = m_pomodoroLeftSec;
            const qreal tot = qMax(60, m_settings.pomodoroMinutes * 60);
            progressFrac = qBound(0.0, 1.0 - showSec / tot, 1.0);
        } else if (!m_reminders.isEmpty()) {
            const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
            qint64 bestLeft = -1;
            int bestTot = 0;
            for (const auto& r : m_reminders) {
                const qint64 ls = (r.targetEpochMs - nowMs) / 1000LL;
                if (ls >= 0 && (bestLeft < 0 || ls < bestLeft)) {
                    bestLeft = ls;
                    bestTot = r.totalSec;
                }
            }
            if (bestLeft >= 0 && bestLeft <= 86400) {
                showSec = bestLeft;
                if (bestTot > 0) progressFrac = qBound(0.0, 1.0 - double(bestLeft) / double(bestTot), 1.0);
            }
        }
        if (showSec >= 0) {
            const qreal ringR = qMin(orb.width(), orb.height()) * 0.42;
            const QRectF ringRect(orb.center().x() - ringR, orb.center().y() - ringR, ringR * 2, ringR * 2);
            p.setPen(QPen(QColor(36, 211, 127, 215), 2.8, Qt::SolidLine, Qt::RoundCap));
            p.setBrush(Qt::NoBrush);
            p.drawArc(ringRect, 90 * 16, -int((1.0 - progressFrac) * 360.0 * 16.0));

            const QString tStr = (showSec >= 3600)
                ? QString("%1:%2:%3").arg(showSec / 3600).arg((showSec % 3600) / 60, 2, 10, QChar('0')).arg(showSec % 60, 2, 10, QChar('0'))
                : QString("%1:%2").arg(showSec / 60, 2, 10, QChar('0')).arg(showSec % 60, 2, 10, QChar('0'));
            const QRectF pill(orb.center().x() - 28, orb.bottom() - 21, 56, 18);
            p.setPen(QPen(QColor(36, 211, 127, 195), 1.2));
            p.setBrush(QColor(10, 20, 38, 228));
            p.drawRoundedRect(pill, 9, 9);
            p.setPen(QColor("#A7F3D0"));
            QFont tf("Segoe UI", 8, QFont::Bold);
            tf.setPixelSize(10);
            p.setFont(tf);
            p.drawText(pill, Qt::AlignCenter, tStr);
        }
    }
}

static void drawSingleWin11Tile3D(QPainter& p, const QRectF& r, const QColor& cTop, const QColor& cMid, const QColor& cBot, qreal glowAlpha) {
    // Мягкая тень/свечение под плиткой
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(cMid.red(), cMid.green(), cMid.blue(), int(glowAlpha)));
    p.drawRoundedRect(r.adjusted(-1.5, -1.0, 1.5, 2.5), r.width() * 0.24, r.width() * 0.24);

    // 3D градиент плитки Windows 11
    QLinearGradient g(r.topLeft(), r.bottomRight());
    g.setColorAt(0.0, cTop);
    g.setColorAt(0.45, cMid);
    g.setColorAt(1.0, cBot);
    p.setBrush(g);
    p.setPen(QPen(QColor(255, 255, 255, 130), 1.0));
    const qreal rad = qMax(2.2, r.width() * 0.18);
    p.drawRoundedRect(r, rad, rad);

    // Верхний стеклянный блик 3D
    QLinearGradient spec(r.topLeft(), QPointF(r.left(), r.center().y()));
    spec.setColorAt(0.0, QColor(255, 255, 255, 115));
    spec.setColorAt(1.0, QColor(255, 255, 255, 0));
    p.setBrush(spec);
    p.setPen(Qt::NoPen);
    p.drawRoundedRect(r.adjusted(1.5, 1.2, -1.5, -r.height() * 0.48), rad * 0.75, rad * 0.75);
}

static void resolveWin11OrbPalette(QColor& cHalo, QColor& cTop, QColor& cMid, QColor& cBot) {
    const int theme = qBound(0, QSettings().value("StereoAgent/OrbColorTheme", 0).toInt(), 4);
    cHalo = QColor(96, 205, 255); cTop = QColor(150, 228, 255); cMid = QColor(42, 157, 244); cBot = QColor(0, 94, 184);
    if (theme == 1) { // Изумрудный
        cHalo = QColor(62, 232, 152); cTop = QColor(160, 255, 210); cMid = QColor(36, 184, 120); cBot = QColor(10, 92, 58);
    } else if (theme == 2) { // Фиолетовый
        cHalo = QColor(180, 130, 255); cTop = QColor(224, 198, 255); cMid = QColor(138, 86, 240); cBot = QColor(62, 28, 138);
    } else if (theme == 3) { // Янтарный
        cHalo = QColor(255, 198, 72); cTop = QColor(255, 236, 175); cMid = QColor(242, 158, 38); cBot = QColor(138, 72, 12);
    } else if (theme == 4) { // Коралловый
        cHalo = QColor(255, 115, 135); cTop = QColor(255, 198, 210); cMid = QColor(238, 78, 110); cBot = QColor(126, 22, 48);
    }
}

static void drawWin11Bell3D(QPainter& p, const QPointF& center, qreal size, qreal phase, qreal alpha) {
    if (alpha <= 0.02) return;
    p.save();
    p.translate(center);
    p.setOpacity(qBound(0.0, alpha, 1.0));
    const qreal swingDeg = 18.0 * qSin(phase * 9.0);
    p.rotate(swingDeg);
    p.scale(0.65 + 0.35 * alpha, 0.65 + 0.35 * alpha);

    // Свечение колокольчика
    QRadialGradient gl(QPointF(0, 0), size * 0.85);
    gl.setColorAt(0.0, QColor(255, 215, 90, 140));
    gl.setColorAt(1.0, QColor(96, 205, 255, 0));
    p.setPen(Qt::NoPen);
    p.setBrush(gl);
    p.drawEllipse(QPointF(0, 0), size * 0.85, size * 0.85);

    // 3D корпус колокольчика (в том же стеклянном 3D-стиле Windows 11)
    QPainterPath bell;
    const qreal r = size * 0.44;
    bell.moveTo(0, -r * 1.15);
    bell.cubicTo(r * 0.82, -r * 1.05, r * 0.88, r * 0.25, r * 1.12, r * 0.68);
    bell.lineTo(-r * 1.12, r * 0.68);
    bell.cubicTo(-r * 0.88, r * 0.25, -r * 0.82, -r * 1.05, 0, -r * 1.15);
    QLinearGradient bg(QPointF(-r, -r), QPointF(r, r));
    bg.setColorAt(0.0, QColor(255, 245, 190));
    bg.setColorAt(0.45, QColor(250, 195, 65));
    bg.setColorAt(1.0, QColor(185, 110, 15));
    p.setBrush(bg);
    p.setPen(QPen(QColor(255, 255, 255, 175), 1.1));
    p.drawPath(bell);

    // Язычок колокольчика
    p.setBrush(QColor(255, 236, 155));
    p.setPen(Qt::NoPen);
    p.drawEllipse(QPointF(r * 0.16 * qSin(phase * 9.0), r * 0.84), r * 0.26, r * 0.24);
    p.restore();
}

void StereoAiOrb::drawSplitCornerTiles(QPainter& p, QRectF windowRect, qreal phase, qreal tileSize) {
    Q_UNUSED(tileSize);
    drawAnimatedTiles(p, windowRect, phase, 1.0, 0.0);
}

void StereoAiOrb::drawAnimatedTiles(QPainter& p, QRectF windowRect, qreal phase, qreal splitT, qreal bellT, bool topRightCloseHover) {
    splitT = qBound(0.0, splitT, 1.0);
    bellT  = qBound(0.0, bellT, 1.0);
    const qreal easeSplit = splitT * splitT * (3.0 - 2.0 * splitT); // smoothstep

    QColor cHalo, cTop, cMid, cBot;
    resolveWin11OrbPalette(cHalo, cTop, cMid, cBot);
    const qreal breath = 0.5 + 0.5 * qSin(phase * 1.25);

    const qreal minDim = qMin(windowRect.width(), windowRect.height());
    // Безопасный размер и свечение — ГАРАНТИРОВАННО не обрезается по краям даже при разлёте под колокольчик!
    const qreal side = minDim * (0.45 + 0.025 * breath);
    const qreal gap  = side * (0.10 + 0.42 * bellT);
    const qreal baseTile = (side - side * 0.10) * 0.5;
    const qreal cornerTile = 15.0;
    const qreal tileW = baseTile * (1.0 - easeSplit) + cornerTile * easeSplit;

    const qreal swayX = (1.0 - easeSplit) * minDim * 0.015 * qSin(phase * 0.7);
    const qreal swayY = (1.0 - easeSplit) * minDim * 0.015 * qCos(phase * 0.9);
    const QPointF c = windowRect.center() + QPointF(swayX, swayY);

    // Круглое свечение (радиус строго <= 0.46 * minDim — никогда не обрезается!)
    if (easeSplit < 0.85) {
        const qreal haloR = minDim * 0.46;
        p.setPen(Qt::NoPen);
        QRadialGradient halo(c, haloR);
        halo.setColorAt(0.0, QColor(cHalo.red(), cHalo.green(), cHalo.blue(), int((72 + 48 * breath) * (1.0 - easeSplit))));
        halo.setColorAt(0.55, QColor(cHalo.red(), cHalo.green(), cHalo.blue(), int(32 * (1.0 - easeSplit))));
        halo.setColorAt(1.0, QColor(cHalo.red(), cHalo.green(), cHalo.blue(), 0));
        p.setBrush(halo);
        p.drawEllipse(c, haloR, haloR);
    }

    const qreal halfSpan = baseTile + gap * 0.5;
    const QPointF closedPos[4] = {
        QPointF(c.x() - halfSpan, c.y() - halfSpan),
        QPointF(c.x() + gap * 0.5, c.y() - halfSpan),
        QPointF(c.x() - halfSpan, c.y() + gap * 0.5),
        QPointF(c.x() + gap * 0.5, c.y() + gap * 0.5)
    };
    const qreal cornerOff = 2.0;
    const QPointF openPos[4] = {
        QPointF(windowRect.left() - cornerOff, windowRect.top() - cornerOff),
        QPointF(windowRect.right() - cornerTile + cornerOff, windowRect.top() - cornerOff),
        QPointF(windowRect.left() - cornerOff, windowRect.bottom() - cornerTile + cornerOff),
        QPointF(windowRect.right() - cornerTile + cornerOff, windowRect.bottom() - cornerTile + cornerOff)
    };

    for (int i = 0; i < 4; ++i) {
        const qreal px = closedPos[i].x() * (1.0 - easeSplit) + openPos[i].x() * easeSplit;
        const qreal py = closedPos[i].y() * (1.0 - easeSplit) + openPos[i].y() * easeSplit;
        const qreal d  = 0.8 * qSin(phase * 1.5 + i * 1.1);
        QRectF tr(px + ((i % 2 == 0) ? -d : d), py + ((i < 2) ? -d : d), tileW, tileW);
        if (i == 1 && easeSplit > 0.65 && topRightCloseHover) {
            drawSingleWin11Tile3D(p, tr.adjusted(-1.0, -1.0, 1.0, 1.0),
                                  QColor(255, 118, 122), QColor(232, 17, 35), QColor(158, 11, 22), 110);
            p.save();
            p.setPen(QPen(QColor(255, 255, 255, 240), 1.65, Qt::SolidLine, Qt::RoundCap));
            const QPointF tc = tr.center();
            const qreal xr = tr.width() * 0.24;
            p.drawLine(QPointF(tc.x() - xr, tc.y() - xr), QPointF(tc.x() + xr, tc.y() + xr));
            p.drawLine(QPointF(tc.x() + xr, tc.y() - xr), QPointF(tc.x() - xr, tc.y() + xr));
            p.restore();
        } else {
            QColor tTop = cTop.lighter(100 + (3 - i) * 4);
            QColor tMid = cMid.lighter(96 + (3 - i) * 4);
            drawSingleWin11Tile3D(p, tr, tTop, tMid, cBot, 50 + 38 * breath);
        }
    }

    if (bellT > 0.02 && easeSplit < 0.2) {
        drawWin11Bell3D(p, c, minDim * 0.34, phase, bellT);
    }
}

void StereoAiOrb::drawOrb(QPainter& p, QRectF box, qreal phase) {
    drawAnimatedTiles(p, box, phase, 0.0, 0.0);
}

StereoAiOrb::StereoAiOrb(QWidget* parent, int sizePx) : QWidget(parent) {
    setFixedSize(sizePx, int(sizePx * 0.72));
    auto* t = new QTimer(this);
    connect(t, &QTimer::timeout, this, [this]{ m_phase += 0.032; update(); });
    t->start(16);
}

void StereoAiOrb::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    drawOrb(p, QRectF(rect()).adjusted(8, 4, -8, -4), m_phase);
}

void StereoAiWidget::mousePressEvent(QMouseEvent* e) {
    m_lastInteractMs = QDateTime::currentMSecsSinceEpoch();
    m_autoHidden = false;
    if (m_expanded && e->button() == Qt::LeftButton && QRectF(width() - 34, 0, 34, 34).contains(e->position())) {
        m_topRightTileHover = false;
        unsetCursor();
        expand(false);
        return;
    }
    if (e->button() == Qt::RightButton) {
        showCapsuleMenu();
        return;
    }
    hideCapsuleMenu();
    m_dragging = true;
    m_moved = false;
    m_dragOff = e->globalPosition().toPoint() - frameGeometry().topLeft();
}

void StereoAiWidget::mouseMoveEvent(QMouseEvent* e) {
    if (m_expanded && !m_dragging) {
        bool over = QRectF(width() - 34, 0, 34, 34).contains(e->position());
        if (over != m_topRightTileHover) {
            m_topRightTileHover = over;
            if (over) setCursor(Qt::PointingHandCursor);
            else unsetCursor();
            update();
        }
    }
    if (!m_dragging) return;
    QPoint np = e->globalPosition().toPoint() - m_dragOff;
    if ((np - pos()).manhattanLength() > 4) m_moved = true;
    if (m_moved) {
        m_geoAnim->stop();
        move(np);
    }
}

void StereoAiWidget::leaveEvent(QEvent* e) {
    if (m_topRightTileHover) {
        m_topRightTileHover = false;
        unsetCursor();
        update();
    }
    QWidget::leaveEvent(e);
}

void StereoAiWidget::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() == Qt::RightButton) return;
    m_dragging = false;
    if (m_moved) {
        captureUnder();
        if (m_expanded) return;
        // Запоминаем новую позицию помощника после перетягивания (без принудительного возврата к краю!)
        m_collapsedRect = geometry();
        m_savedPosBeforeHide = geometry();
        QSettings st;
        st.setValue("StereoAgent/PosX", pos().x());
        st.setValue("StereoAgent/PosY", pos().y());
    } else {
        // Одиночный клик НЕ открывает чат — только перетягивание или двойной клик
        playEventSound(AgentSoundEvent::Click);
    }
}

void StereoAiWidget::mouseDoubleClickEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) {
        m_dragging = false;
        m_moved = false;
        hideCapsuleMenu();
        expand(!m_expanded);
        return;
    }
    QWidget::mouseDoubleClickEvent(e);
}

void StereoAiWidget::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Escape && m_settings.escCloses) {
        hideCapsuleMenu();
        if (m_expanded) expand(false);
        else { playEventSound(AgentSoundEvent::Disable); hide(); }
        return;
    }
    QWidget::keyPressEvent(e);
}
