#include "StereoTalkWidget.h"
#include <windows.h>

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDialog>
#include <QFileDialog>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QScrollArea>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>
#include <QtMath>
#include <cmath>

namespace {
    const char* kCardStyle =
        "QFrame { background-color: rgba(255,255,255,0.045); border: 1px solid rgba(255,255,255,0.09); border-radius: 12px; }";
    const char* kPrimaryBtn =
        "QPushButton { background-color: #24D37F; color: #052014; border: none; border-radius: 8px; padding: 6px 14px; font-weight: 700; font-size: 12px; }"
        "QPushButton:hover { background-color: #3AE090; }"
        "QPushButton:disabled { background-color: rgba(255,255,255,0.12); color: rgba(255,255,255,0.45); }";
    const char* kSecondaryBtn =
        "QPushButton { background-color: rgba(255,255,255,0.08); color: #F0F5FF; border: 1px solid rgba(255,255,255,0.16); border-radius: 8px; padding: 6px 12px; font-weight: 600; font-size: 12px; }"
        "QPushButton:hover { background-color: rgba(96,205,255,0.18); border-color: rgba(96,205,255,0.40); }";
    const char* kDangerBtn =
        "QPushButton { background-color: rgba(255,95,86,0.16); color: #FF8C85; border: 1px solid rgba(255,95,86,0.40); border-radius: 8px; padding: 6px 12px; font-weight: 600; font-size: 12px; }"
        "QPushButton:hover { background-color: rgba(255,95,86,0.28); color: #FFFFFF; }";
    const char* kTableStyle =
        "QTableWidget { background-color: rgba(255,255,255,0.025); alternate-background-color: rgba(255,255,255,0.04); color: #EEF4FF; "
        "gridline-color: rgba(255,255,255,0.07); border: 1px solid rgba(255,255,255,0.09); border-radius: 10px; font-size: 12px; }"
        "QHeaderView::section { background-color: rgba(255,255,255,0.06); color: #C9D6E8; border: none; border-bottom: 1px solid rgba(255,255,255,0.10); padding: 6px 8px; font-weight: 600; }";
    const char* kInputStyle =
        "QLineEdit, QTextEdit, QComboBox { background-color: rgba(255,255,255,0.07); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.16); border-radius: 7px; padding: 5px 9px; font-size: 12px; }"
        "QLineEdit:focus, QTextEdit:focus, QComboBox:focus { border-color: #24D37F; }";

    QString makeSubNavStyle(bool active) {
        if (active) {
            return "QPushButton { text-align: left; background-color: rgba(36, 211, 127, 0.16); color: #FFFFFF; "
                   "border: none; border-left: 3px solid #24D37F; border-radius: 8px; padding: 8px 10px; font-size: 12.5px; font-weight: 600; }";
        }
        return "QPushButton { text-align: left; background: transparent; color: rgba(255,255,255,0.75); "
               "border: none; border-left: 3px solid transparent; border-radius: 8px; padding: 8px 10px; font-size: 12.5px; font-weight: 500; }"
               "QPushButton:hover { background-color: rgba(255,255,255,0.07); color: #FFFFFF; }";
    }

    QString actionTypeLabel(const QString& type) {
        if (type == "url") return "Открыть ссылку";
        if (type == "program") return "Запустить программу";
        if (type == "hotkey") return "Нажать клавиши";
        if (type == "translate_en") return "Перевести буфер (EN)";
        return "Вставить текст";
    }

    QString formatBytesShort(qint64 b) {
        if (b >= 1024LL * 1024) return QString("%1 МБ").arg(b / (1024.0 * 1024.0), 0, 'f', 1);
        if (b >= 1024) return QString("%1 КБ").arg(b / 1024.0, 0, 'f', 0);
        return QString("%1 Б").arg(b);
    }

    QLabel* makeSectionLabel(const QString& text, QWidget* parent) {
        auto* l = new QLabel(text, parent);
        l->setStyleSheet("color: rgba(155,240,185,0.82); font-size: 11px; font-weight: 700; letter-spacing: 0.7px; background: transparent; border: none;");
        return l;
    }

    QFrame* makeSettingRow(const QString& title, const QString& subtitle, QWidget* control, QWidget* parent) {
        auto* row = new QFrame(parent);
        row->setStyleSheet("QFrame { background-color: rgba(255,255,255,0.03); border: 1px solid rgba(255,255,255,0.07); border-radius: 9px; }");
        auto* hl = new QHBoxLayout(row);
        hl->setContentsMargins(14, 9, 14, 9);
        hl->setSpacing(12);
        auto* col = new QVBoxLayout();
        col->setSpacing(2);
        auto* t = new QLabel(title, row);
        t->setStyleSheet("color: #FFFFFF; font-size: 12.5px; font-weight: 600; background: transparent; border: none;");
        auto* s = new QLabel(subtitle, row);
        s->setWordWrap(true);
        s->setStyleSheet("color: rgba(255,255,255,0.58); font-size: 11px; background: transparent; border: none;");
        col->addWidget(t);
        col->addWidget(s);
        hl->addLayout(col, 1);
        hl->addWidget(control);
        return row;
    }
}

// ============================================================
// StereoTalkIndicatorWidget — круглый микрофон с горизонтальной
// S-бесконечностью и живой волновой анимацией
// ============================================================
StereoTalkIndicatorWidget::StereoTalkIndicatorWidget(QWidget* parent)
    : QWidget(parent, Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus) {
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setFixedSize(118, 126);
    setCursor(Qt::PointingHandCursor);
    setToolTip("StereoTalk — нажмите для отмены записи (или Escape)");

    m_animTimer = new QTimer(this);
    m_animTimer->setInterval(25); // 40 FPS
    connect(m_animTimer, &QTimer::timeout, this, [this]() {
        m_phase += 0.16;
        m_smoothLevel += (m_level - m_smoothLevel) * 0.28f;
        update();
    });

    m_hideDelayTimer = new QTimer(this);
    m_hideDelayTimer->setSingleShot(true);
    m_hideDelayTimer->setInterval(1200);
    connect(m_hideDelayTimer, &QTimer::timeout, this, &StereoTalkIndicatorWidget::hideSmoothly);

    m_fadeAnim = new QPropertyAnimation(this, "visualOpacity", this);
    m_fadeAnim->setDuration(320);
    m_fadeAnim->setEasingCurve(QEasingCurve::InOutCubic);
}

void StereoTalkIndicatorWidget::setVisualOpacity(qreal v) {
    m_visualOpacity = qBound(0.0, v, 1.0);
    update();
}

void StereoTalkIndicatorWidget::setMicLevel(float level) {
    m_level = qBound(0.0f, level, 1.0f);
}

void StereoTalkIndicatorWidget::setElapsedMs(qint64 ms) {
    m_elapsedMs = ms;
    update();
}

void StereoTalkIndicatorWidget::showState(StereoTalkEngine::State st, const QString& hintText) {
    m_state = st;
    m_hint = hintText;
    m_hideDelayTimer->stop();

    if (st == StereoTalkEngine::State::Idle) {
        if (hintText.startsWith("Готово") || hintText.startsWith("Команда") || hintText.startsWith("Отменено")) {
            m_hideDelayTimer->start();
            update();
        } else {
            hideSmoothly();
        }
        return;
    }

    QScreen* scr = QGuiApplication::screenAt(QCursor::pos());
    if (!scr) scr = QGuiApplication::primaryScreen();
    QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);
    const int x = avail.center().x() - width() / 2;
    const int y = avail.bottom() - height() - 28;
    move(x, y);

    disconnect(m_fadeAnim, &QPropertyAnimation::finished, this, nullptr);
    m_fadeAnim->stop();
    show();
    HWND hwnd = reinterpret_cast<HWND>(winId());
    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex | WS_EX_TOPMOST | WS_EX_TOOLWINDOW);
    SetWindowPos(hwnd, HWND_TOPMOST, x, y, width(), height(), SWP_NOACTIVATE | SWP_SHOWWINDOW);

    m_fadeAnim->setDuration(180);
    m_fadeAnim->setStartValue(m_visualOpacity);
    m_fadeAnim->setEndValue(1.0);
    m_fadeAnim->start();

    if (!m_animTimer->isActive()) m_animTimer->start();
    update();
}

void StereoTalkIndicatorWidget::hideSmoothly() {
    m_hideDelayTimer->stop();
    if (!isVisible()) return;
    disconnect(m_fadeAnim, &QPropertyAnimation::finished, this, nullptr);
    m_fadeAnim->stop();
    connect(m_fadeAnim, &QPropertyAnimation::finished, this, [this]() {
        if (m_visualOpacity <= 0.04) {
            m_animTimer->stop();
            hide();
        }
    });
    m_fadeAnim->setDuration(170);
    m_fadeAnim->setStartValue(m_visualOpacity);
    m_fadeAnim->setEndValue(0.0);
    m_fadeAnim->start();
}

void StereoTalkIndicatorWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && m_state == StereoTalkEngine::State::Recording) {
        emit cancelRequested();
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void StereoTalkIndicatorWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setOpacity(m_visualOpacity);

    const QPointF c(width() * 0.5, 48.0);
    const bool isRec = (m_state == StereoTalkEngine::State::Recording);
    const bool isBusy = (m_state == StereoTalkEngine::State::Recognizing || m_state == StereoTalkEngine::State::Translating);
    const QColor accent = isRec ? QColor("#24D37F") : (isBusy ? QColor("#60CDFF") : QColor("#A5B4FC"));

    // Внешние пульсирующие волны от уровня микрофона
    if (isRec || isBusy) {
        const qreal pulse1 = 36.0 + (isRec ? m_smoothLevel * 18.0 : 4.0) + std::sin(m_phase) * 3.0;
        const qreal pulse2 = 42.0 + (isRec ? m_smoothLevel * 22.0 : 6.0) + std::cos(m_phase * 0.8) * 3.5;
        QColor g1 = accent; g1.setAlpha(isRec ? qRound(40 + m_smoothLevel * 55) : 34);
        QColor g2 = accent; g2.setAlpha(isRec ? qRound(20 + m_smoothLevel * 32) : 18);
        p.setPen(Qt::NoPen);
        p.setBrush(g2);
        p.drawEllipse(c, pulse2, pulse2);
        p.setBrush(g1);
        p.drawEllipse(c, pulse1, pulse1);
    }

    // Круглый тёмный стеклянный корпус
    p.setBrush(QColor(15, 22, 30, 238));
    p.setPen(QPen(accent, isRec ? 2.2 : 1.7));
    p.drawEllipse(c, 32.0, 32.0);

    // Дуга прогресса для распознавания/перевода
    if (isBusy) {
        p.setPen(QPen(QColor("#FFFFFF"), 2.4, Qt::SolidLine, Qt::RoundCap));
        const int startDeg = static_cast<int>(qRound(m_phase * 70.0)) % 360;
        p.drawArc(QRectF(c.x() - 32.0, c.y() - 32.0, 64.0, 64.0), -startDeg * 16, 85 * 16);
    }

    // Силуэт микрофона в центре круга
    p.setBrush(accent);
    p.setPen(Qt::NoPen);
    p.drawRoundedRect(QRectF(c.x() - 10.5, c.y() - 19.0, 21.0, 29.0), 10.5, 10.5);

    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(accent, 2.5, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(QRectF(c.x() - 16.0, c.y() - 8.0, 32.0, 24.0), 180 * 16, 180 * 16);
    p.drawLine(QPointF(c.x(), c.y() + 16.0), QPointF(c.x(), c.y() + 23.0));
    p.drawLine(QPointF(c.x() - 9.0, c.y() + 23.0), QPointF(c.x() + 9.0, c.y() + 23.0));

    // Горизонтальная «S»-бесконечность (знак ∞ / лежащая S) внутри микрофона, живая от голоса!
    const qreal amp = isRec ? (3.5 + m_smoothLevel * 4.2) : 3.2;
    const qreal waveShift = std::sin(m_phase * 1.4) * (isRec ? (0.8 + m_smoothLevel * 1.6) : 0.4);
    QPainterPath inf;
    const qreal cy = c.y() - 4.5;
    inf.moveTo(c.x() - 15.0, cy);
    inf.cubicTo(c.x() - 8.0, cy - amp - waveShift, c.x() - 3.0, cy - amp, c.x(), cy);
    inf.cubicTo(c.x() + 3.0, cy + amp, c.x() + 8.0, cy + amp + waveShift, c.x() + 15.0, cy);
    p.setPen(QPen(QColor(12, 20, 24, 245), 2.8, Qt::SolidLine, Qt::RoundCap));
    p.drawPath(inf);
    p.setPen(QPen(QColor(235, 255, 245, 225), 1.35, Qt::SolidLine, Qt::RoundCap));
    p.drawPath(inf);

    // Аккуратная подпись под кругом (таймер записи или статус)
    QString caption = m_hint;
    if (isRec) {
        int sec = static_cast<int>(m_elapsedMs / 1000);
        caption = QString("%1:%2 • Esc").arg(sec / 60).arg(sec % 60, 2, 10, QChar('0'));
    }
    if (!caption.isEmpty()) {
        QRectF pill(6.0, 91.0, width() - 12.0, 25.0);
        p.setPen(QPen(QColor(255, 255, 255, 36), 1.0));
        p.setBrush(QColor(14, 20, 28, 225));
        p.drawRoundedRect(pill, 10, 10);
        p.setPen(QColor(240, 248, 255));
        p.setFont(QFont("Segoe UI", 9, QFont::DemiBold));
        p.drawText(pill, Qt::AlignCenter, caption);
    }
}

// ============================================================
// StereoTalkActivityChart — гистограмма активности за 14 дней
// ============================================================
StereoTalkActivityChart::StereoTalkActivityChart(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(140);
}

void StereoTalkActivityChart::setData(const QVector<QPair<QString, int>>& days) {
    m_days = days;
    update();
}

void StereoTalkActivityChart::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    p.setBrush(QColor(255, 255, 255, 9));
    p.setPen(QPen(QColor(255, 255, 255, 20), 1.0));
    p.drawRoundedRect(rect().adjusted(1, 1, -1, -1), 10, 10);

    if (m_days.isEmpty()) return;

    int maxV = 1;
    for (const auto& d : m_days) if (d.second > maxV) maxV = d.second;

    const qreal left = 18.0, right = width() - 18.0;
    const qreal top = 20.0, bottom = height() - 28.0;
    const qreal slotW = (right - left) / m_days.size();
    const qreal barW = qMax(8.0, slotW * 0.56);

    for (int i = 0; i < m_days.size(); ++i) {
        const qreal cx = left + slotW * (i + 0.5);
        const qreal ratio = static_cast<qreal>(m_days[i].second) / maxV;
        const qreal bh = (m_days[i].second > 0) ? qMax(8.0, ratio * (bottom - top)) : 4.0;
        QRectF bar(cx - barW * 0.5, bottom - bh, barW, bh);

        QLinearGradient grad(bar.topLeft(), bar.bottomLeft());
        if (m_days[i].second > 0) {
            grad.setColorAt(0.0, QColor("#24D37F"));
            grad.setColorAt(1.0, QColor(36, 211, 127, 70));
        } else {
            grad.setColorAt(0.0, QColor(255, 255, 255, 34));
            grad.setColorAt(1.0, QColor(255, 255, 255, 16));
        }
        p.setPen(Qt::NoPen);
        p.setBrush(grad);
        p.drawRoundedRect(bar, 4, 4);

        if (m_days[i].second > 0) {
            p.setPen(QColor("#BFF8DA"));
            p.setFont(QFont("Segoe UI", 8, QFont::Bold));
            p.drawText(QRectF(cx - slotW * 0.5, bar.top() - 15, slotW, 14), Qt::AlignCenter, QString::number(m_days[i].second));
        }
        if (i % 2 == 1 || i == m_days.size() - 1) {
            p.setPen(QColor(255, 255, 255, 130));
            p.setFont(QFont("Segoe UI", 8));
            p.drawText(QRectF(cx - slotW * 0.8, bottom + 5, slotW * 1.6, 16), Qt::AlignCenter, m_days[i].first);
        }
    }
}

// ============================================================
// StereoTalkWidget
// ============================================================
StereoTalkWidget::StereoTalkWidget(StereoTalkEngine* engine, QWidget* parent)
    : QWidget(parent), m_engine(engine) {
    setStyleSheet("background: transparent;");

    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(0, 2, 0, 0);
    root->setSpacing(12);

    // Левое подменю StereoTalk (в стиле «Говори»)
    auto* navFrame = new QFrame(this);
    navFrame->setFixedWidth(210);
    navFrame->setStyleSheet("QFrame { background-color: rgba(16, 20, 26, 0.72); border: 1px solid rgba(255,255,255,0.08); border-radius: 12px; }");
    auto* navLay = new QVBoxLayout(navFrame);
    navLay->setContentsMargins(10, 12, 10, 10);
    navLay->setSpacing(4);

    // Шапка бренда StereoTalk
    auto* brandRow = new QHBoxLayout();
    auto* brandIcon = new QLabel(navFrame);
    brandIcon->setPixmap(StereoTalkEngine::createCrispMicrophoneIcon(false).pixmap(34, 34));
    brandIcon->setStyleSheet("border: none; background: transparent;");
    auto* brandTitle = new QLabel("StereoTalk", navFrame);
    brandTitle->setStyleSheet("color: #FFFFFF; font-size: 16px; font-weight: 700; border: none; background: transparent;");
    brandRow->addWidget(brandIcon);
    brandRow->addWidget(brandTitle, 1);
    navLay->addLayout(brandRow);
    navLay->addSpacing(6);

    const QStringList subNames = {
        "⊞  Обзор",
        "◷  История",
        ">_  Команды",
        "⇄  Автозамена",
        "▤  Словарь",
        "◫  Аудио и видео",
        "⚙  Настройки",
        "?  Как пользоваться?"
    };
    for (int i = 0; i < subNames.size(); ++i) {
        auto* btn = new QPushButton(subNames[i], navFrame);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setMinimumHeight(34);
        btn->setStyleSheet(makeSubNavStyle(i == 0));
        connect(btn, &QPushButton::clicked, this, [this, i]() { switchSubpage(i); });
        navLay->addWidget(btn);
        m_subNavButtons.append(btn);
    }

    navLay->addStretch();

    // Импорт и экспорт настроек
    auto* impExpBtn = new QPushButton("⇄  Импорт / экспорт", navFrame);
    impExpBtn->setCursor(Qt::PointingHandCursor);
    impExpBtn->setStyleSheet(kSecondaryBtn);
    connect(impExpBtn, &QPushButton::clicked, this, [this]() {
        QMessageBox box(this);
        box.setWindowTitle("Импорт и экспорт настроек StereoTalk");
        box.setText("Сохраните или загрузите все настройки, команды, словарь и правила автозамены в JSON-файл.");
        QPushButton* expB = box.addButton("Экспорт в JSON…", QMessageBox::AcceptRole);
        QPushButton* impB = box.addButton("Импорт из JSON…", QMessageBox::ActionRole);
        box.addButton("Отмена", QMessageBox::RejectRole);
        box.exec();
        if (box.clickedButton() == expB) {
            QString path = QFileDialog::getSaveFileName(this, "Экспорт настроек StereoTalk", "StereoTalk_settings.json", "JSON (*.json)");
            if (!path.isEmpty()) {
                QString err;
                if (m_engine->exportSettingsToFile(path, &err)) {
                    QMessageBox::information(this, "StereoTalk", "Настройки успешно сохранены:\n" + path);
                } else {
                    QMessageBox::warning(this, "StereoTalk", err);
                }
            }
        } else if (box.clickedButton() == impB) {
            QString path = QFileDialog::getOpenFileName(this, "Импорт настроек StereoTalk", "", "JSON (*.json)");
            if (!path.isEmpty()) {
                QString err;
                if (m_engine->importSettingsFromFile(path, &err)) {
                    refreshAll();
                    QMessageBox::information(this, "StereoTalk", "Настройки, команды, словарь и автозамена успешно импортированы!");
                } else {
                    QMessageBox::warning(this, "StereoTalk", err);
                }
            }
        }
    });
    navLay->addWidget(impExpBtn);

    m_footerModelLbl = new QLabel("v1.0  •  ● GigaAM v3", navFrame);
    m_footerModelLbl->setStyleSheet("color: #24D37F; font-size: 10.5px; font-weight: 600; padding: 4px 2px; border: none; background: transparent;");
    navLay->addWidget(m_footerModelLbl);

    root->addWidget(navFrame);

    // Правая рабочая область
    m_subStack = new QStackedWidget(this);
    m_subStack->setStyleSheet("background: transparent;");
    m_subStack->addWidget(createOverviewPage());
    m_subStack->addWidget(createHistoryPage());
    m_subStack->addWidget(createCommandsPage());
    m_subStack->addWidget(createAutoReplacePage());
    m_subStack->addWidget(createDictionaryPage());
    m_subStack->addWidget(createMediaPage());
    m_subStack->addWidget(createSettingsPage());
    m_subStack->addWidget(createHelpPage());
    root->addWidget(m_subStack, 1);

    // Подписки на сигналы движка
    connect(m_engine, &StereoTalkEngine::historyChanged, this, [this]() {
        refreshOverview();
        refreshHistory();
    });
    connect(m_engine, &StereoTalkEngine::modelsChanged, this, [this]() {
        refreshModelsUi();
        refreshOverview();
    });
    connect(m_engine, &StereoTalkEngine::settingsChanged, this, [this]() {
        syncSettingsUiFromEngine();
        refreshOverview();
    });
    connect(m_engine, &StereoTalkEngine::micLevelChanged, this, [this](float lvl) {
        if (m_micLevelBar) m_micLevelBar->setValue(qRound(lvl * 100.0f));
    });
    connect(m_engine, &StereoTalkEngine::stateChanged, this, [this](StereoTalkEngine::State st, const QString& msg) {
        if (m_quickRecBtn) {
            if (st == StereoTalkEngine::State::Recording) {
                m_quickRecBtn->setText("■ Остановить запись");
                m_quickRecBtn->setStyleSheet(kDangerBtn);
            } else if (st == StereoTalkEngine::State::Recognizing || st == StereoTalkEngine::State::Translating) {
                m_quickRecBtn->setText(msg.isEmpty() ? "⏳ Обработка…" : msg);
                m_quickRecBtn->setStyleSheet(kSecondaryBtn);
            } else {
                m_quickRecBtn->setText("● Начать диктовку");
                m_quickRecBtn->setStyleSheet(kPrimaryBtn);
            }
        }
        if (m_footerModelLbl) {
            m_footerModelLbl->setText(QString("v1.0  •  ● %1").arg(m_engine->activeModelShortName()));
        }
    });
    connect(m_engine, &StereoTalkEngine::dictationCompleted, this, [this](const QString& finalText, const QString& raw, const QString& en, bool isTest) {
        if (m_testLineEdit && (isTest || m_testLineEdit->hasFocus())) {
            m_testLineEdit->setText(finalText);
        }
        if (m_testResultLbl) {
            QString info = "Распознано: «" + raw + "»";
            if (!en.isEmpty()) info += "\nEN: «" + en + "»";
            m_testResultLbl->setText(info);
        }
    });
    connect(m_engine, &StereoTalkEngine::testTranslationReady, this, [this](const QString& en, const QString& prov) {
        if (m_testResultLbl) {
            m_testResultLbl->setText(en.isEmpty()
                ? "Не удалось перевести (проверьте интернет или локальный ИИ)."
                : QString("Перевод EN (%1): «%2»").arg(prov.isEmpty() ? "Онлайн" : prov, en));
        }
    });
    connect(m_engine, &StereoTalkEngine::downloadProgress, this, [this](const QString& lbl, int pct, qint64 rec, qint64 tot) {
        if (m_dlProgBar) { m_dlProgBar->setVisible(true); m_dlProgBar->setValue(pct); }
        if (m_dlCancelBtn) m_dlCancelBtn->setVisible(true);
        if (m_dlStatusLbl) {
            QString extra = (tot > 0) ? QString(" (%1 / %2)").arg(formatBytesShort(rec), formatBytesShort(tot)) : "";
            m_dlStatusLbl->setText(lbl + extra);
        }
    });
    connect(m_engine, &StereoTalkEngine::downloadFinished, this, [this](bool ok, const QString& msg) {
        if (m_dlCancelBtn) m_dlCancelBtn->setVisible(false);
        if (m_dlProgBar) m_dlProgBar->setValue(ok ? 100 : 0);
        if (m_dlStatusLbl) {
            m_dlStatusLbl->setStyleSheet(ok ? "color: #24D37F; font-size: 12px;" : "color: #FF8C85; font-size: 12px;");
            m_dlStatusLbl->setText(msg);
        }
        refreshModelsUi();
    });
    connect(m_engine, &StereoTalkEngine::fileTranscribeProgress, this, [this](const QString& status, int pct) {
        if (m_mediaProgBar) m_mediaProgBar->setValue(pct);
        if (m_mediaStatusLbl) m_mediaStatusLbl->setText(status);
    });
    connect(m_engine, &StereoTalkEngine::fileTranscribeFinished, this, [this](bool ok, const QString& text, const QString& en, const QString& err) {
        if (!ok) {
            if (m_mediaProgBar) m_mediaProgBar->setValue(0);
            if (m_mediaStatusLbl) {
                m_mediaStatusLbl->setStyleSheet("color: #FF8C85; font-size: 12px;");
                m_mediaStatusLbl->setText(err);
            }
            return;
        }
        if (m_mediaStatusLbl) {
            m_mediaStatusLbl->setStyleSheet("color: #24D37F; font-size: 12px;");
            m_mediaStatusLbl->setText("Расшифровка завершена и сохранена в историю.");
        }
        if (m_mediaOutEdit) m_mediaOutEdit->setPlainText(text);
        if (m_mediaEnEdit) m_mediaEnEdit->setPlainText(en);
    });
    connect(m_engine, &StereoTalkEngine::errorOccurred, this, [this](const QString& msg) {
        if (m_dlStatusLbl && isVisible()) m_dlStatusLbl->setText("⚠ " + msg);
    });

    refreshAll();
}

void StereoTalkWidget::switchSubpage(int idx) {
    if (!m_subStack || idx < 0 || idx >= m_subStack->count()) return;
    m_subStack->setCurrentIndex(idx);
    for (int i = 0; i < m_subNavButtons.size(); ++i) {
        m_subNavButtons[i]->setStyleSheet(makeSubNavStyle(i == idx));
    }
    if (idx == 0) refreshOverview();
    else if (idx == 1) refreshHistory();
    else if (idx == 6) refreshModelsUi();
}

void StereoTalkWidget::openSettingsSubpage() { switchSubpage(6); }
void StereoTalkWidget::openHelpSubpage() { switchSubpage(7); }

void StereoTalkWidget::refreshAll() {
    syncSettingsUiFromEngine();
    refreshModelsUi();
    refreshOverview();
    refreshHistory();
    refreshCommands();
    refreshAutoReplace();
    refreshDictionary();
    if (m_footerModelLbl) {
        m_footerModelLbl->setText(QString("v1.0  •  ● %1").arg(m_engine->activeModelShortName()));
    }
}

QWidget* StereoTalkWidget::createOverviewPage() {
    auto* page = new QWidget(this);
    auto* vl = new QVBoxLayout(page);
    vl->setContentsMargins(2, 2, 2, 2);
    vl->setSpacing(10);

    auto* hdr = new QHBoxLayout();
    auto* title = new QLabel("StereoTalk — Обзор активности", page);
    title->setStyleSheet("color: #FFFFFF; font-size: 19px; font-weight: 700;");
    m_quickRecBtn = new QPushButton("● Начать диктовку", page);
    m_quickRecBtn->setCursor(Qt::PointingHandCursor);
    m_quickRecBtn->setStyleSheet(kPrimaryBtn);
    connect(m_quickRecBtn, &QPushButton::clicked, this, [this]() { m_engine->toggleRecording(false); });
    hdr->addWidget(title);
    hdr->addStretch();
    hdr->addWidget(m_quickRecBtn);
    vl->addLayout(hdr);

    m_overviewEngineLbl = new QLabel(page);
    m_overviewEngineLbl->setStyleSheet("color: rgba(255,255,255,0.72); font-size: 12px;");
    vl->addWidget(m_overviewEngineLbl);

    auto* grid = new QGridLayout();
    grid->setSpacing(10);
    auto makeCard = [page](const QString& lbl, QLabel** outVal, const QString& color) {
        auto* f = new QFrame(page);
        f->setStyleSheet(kCardStyle);
        auto* fl = new QVBoxLayout(f);
        fl->setContentsMargins(14, 10, 14, 10);
        auto* l = new QLabel(lbl, f);
        l->setStyleSheet("color: rgba(255,255,255,0.60); font-size: 11.5px; border: none; background: transparent;");
        auto* v = new QLabel("0", f);
        v->setStyleSheet(QString("color: %1; font-size: 22px; font-weight: 700; border: none; background: transparent;").arg(color));
        fl->addWidget(l);
        fl->addWidget(v);
        *outVal = v;
        return f;
    };
    grid->addWidget(makeCard("Всего диктовок", &m_statCountLbl, "#FFFFFF"), 0, 0);
    grid->addWidget(makeCard("Сегодня", &m_statTodayLbl, "#24D37F"), 0, 1);
    grid->addWidget(makeCard("Распознано слов", &m_statWordsLbl, "#60CDFF"), 0, 2);
    grid->addWidget(makeCard("Сэкономлено времени", &m_statSavedLbl, "#FCE100"), 0, 3);
    vl->addLayout(grid);

    vl->addWidget(makeSectionLabel("АКТИВНОСТЬ ЗА 14 ДНЕЙ", page));
    m_chart = new StereoTalkActivityChart(page);
    vl->addWidget(m_chart);

    vl->addWidget(makeSectionLabel("ПОСЛЕДНИЕ ДИКТОВКИ", page));
    m_recentTable = new QTableWidget(0, 4, page);
    m_recentTable->setHorizontalHeaderLabels({"Время", "Источник", "Текст", "Модель"});
    m_recentTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_recentTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_recentTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_recentTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_recentTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_recentTable->setAlternatingRowColors(true);
    m_recentTable->setStyleSheet(kTableStyle);
    vl->addWidget(m_recentTable, 1);
    return page;
}

void StereoTalkWidget::refreshOverview() {
    if (!m_engine || !m_statCountLbl) return;
    const auto st = m_engine->computeStats();
    m_statCountLbl->setText(QString::number(st.totalCount));
    m_statTodayLbl->setText(QString::number(st.todayCount));
    m_statWordsLbl->setText(QString::number(st.totalWords));
    const int savedMin = qRound(st.totalWords / 35.0); // ~35 слов/мин разница скорости набора и речи
    m_statSavedLbl->setText(QString("~%1 мин").arg(savedMin));
    if (m_chart) m_chart->setData(st.last14Days);

    const bool engOk = StereoTalkEngine::isSherpaInstalled();
    if (m_overviewEngineLbl) {
        m_overviewEngineLbl->setText(
            QString("Горячая клавиша: %1  •  Модель: %2  •  Движок: %3")
                .arg(m_engine->hotkeyDisplayName(),
                     m_engine->activeModelShortName(),
                     engOk ? "установлен (офлайн)" : "не установлен — откройте «Настройки»"));
    }

    if (m_recentTable) {
        const auto hist = m_engine->history();
        const int rows = qMin(8, hist.size());
        m_recentTable->setRowCount(rows);
        for (int r = 0; r < rows; ++r) {
            m_recentTable->setItem(r, 0, new QTableWidgetItem(hist[r].timestamp.toString("dd.MM HH:mm")));
            m_recentTable->setItem(r, 1, new QTableWidgetItem(hist[r].source));
            m_recentTable->setItem(r, 2, new QTableWidgetItem(hist[r].text));
            m_recentTable->setItem(r, 3, new QTableWidgetItem(hist[r].modelName));
        }
    }
}

QWidget* StereoTalkWidget::createHistoryPage() {
    auto* page = new QWidget(this);
    auto* vl = new QVBoxLayout(page);
    vl->setContentsMargins(2, 2, 2, 2);
    vl->setSpacing(10);

    auto* hdr = new QHBoxLayout();
    auto* title = new QLabel("История диктовок", page);
    title->setStyleSheet("color: #FFFFFF; font-size: 19px; font-weight: 700;");
    m_histSearchEdit = new QLineEdit(page);
    m_histSearchEdit->setPlaceholderText("Поиск по истории…");
    m_histSearchEdit->setStyleSheet(kInputStyle);
    m_histSearchEdit->setMaximumWidth(260);
    connect(m_histSearchEdit, &QLineEdit::textChanged, this, &StereoTalkWidget::refreshHistory);

    auto* copyBtn = new QPushButton("Копировать", page);
    copyBtn->setStyleSheet(kSecondaryBtn);
    auto* delBtn = new QPushButton("Удалить запись", page);
    delBtn->setStyleSheet(kSecondaryBtn);
    auto* clearBtn = new QPushButton("Очистить всё", page);
    clearBtn->setStyleSheet(kDangerBtn);

    hdr->addWidget(title);
    hdr->addStretch();
    hdr->addWidget(m_histSearchEdit);
    hdr->addWidget(copyBtn);
    hdr->addWidget(delBtn);
    hdr->addWidget(clearBtn);
    vl->addLayout(hdr);

    m_histTable = new QTableWidget(0, 4, page);
    m_histTable->setHorizontalHeaderLabels({"Дата и время", "Текст", "Перевод (EN)", "Модель / источник"});
    m_histTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_histTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_histTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_histTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_histTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_histTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_histTable->setAlternatingRowColors(true);
    m_histTable->setStyleSheet(kTableStyle);
    vl->addWidget(m_histTable, 1);

    connect(copyBtn, &QPushButton::clicked, this, [this]() {
        int r = m_histTable->currentRow();
        if (r < 0) return;
        QString txt = m_histTable->item(r, 1)->text();
        QGuiApplication::clipboard()->setText(txt);
    });
    connect(delBtn, &QPushButton::clicked, this, [this]() {
        int r = m_histTable->currentRow();
        if (r < 0) return;
        m_engine->deleteHistoryItem(m_histTable->item(r, 0)->data(Qt::UserRole).toString());
    });
    connect(clearBtn, &QPushButton::clicked, this, [this]() {
        if (QMessageBox::question(this, "Очистить историю", "Удалить все записи истории StereoTalk?") == QMessageBox::Yes) {
            m_engine->clearHistory();
        }
    });
    return page;
}

void StereoTalkWidget::refreshHistory() {
    if (!m_histTable || !m_engine) return;
    const QString q = m_histSearchEdit ? m_histSearchEdit->text().trimmed().toLower() : QString();
    const auto hist = m_engine->history();
    m_histTable->setRowCount(0);
    for (const auto& h : hist) {
        if (!q.isEmpty() && !h.text.toLower().contains(q) && !h.translatedEn.toLower().contains(q)) continue;
        int r = m_histTable->rowCount();
        m_histTable->insertRow(r);
        auto* dtIt = new QTableWidgetItem(h.timestamp.toString("dd.MM.yyyy HH:mm"));
        dtIt->setData(Qt::UserRole, h.id);
        m_histTable->setItem(r, 0, dtIt);
        m_histTable->setItem(r, 1, new QTableWidgetItem(h.text));
        m_histTable->setItem(r, 2, new QTableWidgetItem(h.translatedEn));
        m_histTable->setItem(r, 3, new QTableWidgetItem(h.modelName + " • " + h.source));
    }
}

QWidget* StereoTalkWidget::createCommandsPage() {
    auto* page = new QWidget(this);
    auto* vl = new QVBoxLayout(page);
    vl->setContentsMargins(2, 2, 2, 2);
    vl->setSpacing(10);

    auto* hdr = new QHBoxLayout();
    auto* title = new QLabel("Голосовые команды", page);
    title->setStyleSheet("color: #FFFFFF; font-size: 19px; font-weight: 700;");
    auto* addBtn = new QPushButton("+ Добавить команду", page);
    addBtn->setStyleSheet(kPrimaryBtn);
    auto* delBtn = new QPushButton("Удалить", page);
    delBtn->setStyleSheet(kDangerBtn);
    hdr->addWidget(title);
    hdr->addStretch();
    hdr->addWidget(addBtn);
    hdr->addWidget(delBtn);
    vl->addLayout(hdr);

    m_cmdTable = new QTableWidget(0, 4, page);
    m_cmdTable->setHorizontalHeaderLabels({"Вкл", "Фраза", "Действие", "Значение / URL / программа"});
    m_cmdTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_cmdTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_cmdTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_cmdTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    m_cmdTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_cmdTable->setAlternatingRowColors(true);
    m_cmdTable->setStyleSheet(kTableStyle);
    vl->addWidget(m_cmdTable, 1);

    connect(addBtn, &QPushButton::clicked, this, [this]() {
        QDialog dlg(this);
        dlg.setWindowTitle("Новая голосовая команда");
        dlg.setMinimumWidth(420);
        dlg.setStyleSheet("QDialog { background-color: #181E29; color: #FFFFFF; } QLabel { color: #FFFFFF; } " + QString(kInputStyle));
        auto* form = new QFormLayout(&dlg);
        auto* phraseEdit = new QLineEdit(&dlg);
        auto* typeCombo = new QComboBox(&dlg);
        typeCombo->addItem("Открыть ссылку (URL)", "url");
        typeCombo->addItem("Запустить программу", "program");
        typeCombo->addItem("Вставить текст-шаблон", "text");
        typeCombo->addItem("Нажать клавиши (enter / ctrl+c / ctrl+v / ctrl+z / ctrl+a)", "hotkey");
        typeCombo->addItem("Перевести буфер на EN", "translate_en");
        auto* valEdit = new QLineEdit(&dlg);
        form->addRow("Произносимая фраза:", phraseEdit);
        form->addRow("Тип действия:", typeCombo);
        form->addRow("Значение:", valEdit);
        auto* okB = new QPushButton("Добавить", &dlg);
        okB->setStyleSheet(kPrimaryBtn);
        form->addRow(okB);
        connect(okB, &QPushButton::clicked, &dlg, &QDialog::accept);
        if (dlg.exec() == QDialog::Accepted && !phraseEdit->text().trimmed().isEmpty()) {
            auto cmds = m_engine->commands();
            cmds.append({QUuid::createUuid().toString(QUuid::WithoutBraces),
                         phraseEdit->text().trimmed(),
                         typeCombo->currentData().toString(),
                         valEdit->text().trimmed(), true});
            m_engine->setCommands(cmds);
            refreshCommands();
        }
    });
    connect(delBtn, &QPushButton::clicked, this, [this]() {
        int r = m_cmdTable->currentRow();
        if (r < 0) return;
        auto cmds = m_engine->commands();
        if (r < cmds.size()) { cmds.removeAt(r); m_engine->setCommands(cmds); refreshCommands(); }
    });
    connect(m_cmdTable, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* it) {
        if (!it || it->column() != 0) return;
        int r = it->row();
        auto cmds = m_engine->commands();
        if (r >= 0 && r < cmds.size()) {
            cmds[r].enabled = (it->checkState() == Qt::Checked);
            m_engine->setCommands(cmds);
        }
    });
    return page;
}

void StereoTalkWidget::refreshCommands() {
    if (!m_cmdTable || !m_engine) return;
    m_cmdTable->blockSignals(true);
    const auto cmds = m_engine->commands();
    m_cmdTable->setRowCount(cmds.size());
    for (int r = 0; r < cmds.size(); ++r) {
        auto* chk = new QTableWidgetItem();
        chk->setCheckState(cmds[r].enabled ? Qt::Checked : Qt::Unchecked);
        m_cmdTable->setItem(r, 0, chk);
        m_cmdTable->setItem(r, 1, new QTableWidgetItem(cmds[r].phrase));
        m_cmdTable->setItem(r, 2, new QTableWidgetItem(actionTypeLabel(cmds[r].actionType)));
        m_cmdTable->setItem(r, 3, new QTableWidgetItem(cmds[r].actionValue));
    }
    m_cmdTable->blockSignals(false);
}

QWidget* StereoTalkWidget::createAutoReplacePage() {
    auto* page = new QWidget(this);
    auto* vl = new QVBoxLayout(page);
    vl->setContentsMargins(2, 2, 2, 2);
    vl->setSpacing(10);

    auto* hdr = new QHBoxLayout();
    auto* title = new QLabel("Автозамена текста", page);
    title->setStyleSheet("color: #FFFFFF; font-size: 19px; font-weight: 700;");
    auto* addBtn = new QPushButton("+ Добавить правило", page);
    addBtn->setStyleSheet(kPrimaryBtn);
    auto* delBtn = new QPushButton("Удалить", page);
    delBtn->setStyleSheet(kDangerBtn);
    hdr->addWidget(title);
    hdr->addStretch();
    hdr->addWidget(addBtn);
    hdr->addWidget(delBtn);
    vl->addLayout(hdr);

    m_replaceTable = new QTableWidget(0, 3, page);
    m_replaceTable->setHorizontalHeaderLabels({"Вкл", "Если сказано", "Заменять на"});
    m_replaceTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_replaceTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_replaceTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_replaceTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_replaceTable->setAlternatingRowColors(true);
    m_replaceTable->setStyleSheet(kTableStyle);
    vl->addWidget(m_replaceTable, 1);

    connect(addBtn, &QPushButton::clicked, this, [this]() {
        QDialog dlg(this);
        dlg.setWindowTitle("Новое правило автозамены");
        dlg.setMinimumWidth(380);
        dlg.setStyleSheet("QDialog { background-color: #181E29; color: #FFFFFF; } QLabel { color: #FFFFFF; } " + QString(kInputStyle));
        auto* form = new QFormLayout(&dlg);
        auto* fromE = new QLineEdit(&dlg);
        auto* toE = new QLineEdit(&dlg);
        form->addRow("Если сказано:", fromE);
        form->addRow("Заменять на:", toE);
        auto* okB = new QPushButton("Добавить", &dlg);
        okB->setStyleSheet(kPrimaryBtn);
        form->addRow(okB);
        connect(okB, &QPushButton::clicked, &dlg, &QDialog::accept);
        if (dlg.exec() == QDialog::Accepted && !fromE->text().trimmed().isEmpty()) {
            auto rules = m_engine->autoReplaces();
            rules.append({QUuid::createUuid().toString(QUuid::WithoutBraces), fromE->text().trimmed(), toE->text(), true});
            m_engine->setAutoReplaces(rules);
            refreshAutoReplace();
        }
    });
    connect(delBtn, &QPushButton::clicked, this, [this]() {
        int r = m_replaceTable->currentRow();
        if (r < 0) return;
        auto rules = m_engine->autoReplaces();
        if (r < rules.size()) { rules.removeAt(r); m_engine->setAutoReplaces(rules); refreshAutoReplace(); }
    });
    connect(m_replaceTable, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* it) {
        if (!it || it->column() != 0) return;
        int r = it->row();
        auto rules = m_engine->autoReplaces();
        if (r >= 0 && r < rules.size()) {
            rules[r].enabled = (it->checkState() == Qt::Checked);
            m_engine->setAutoReplaces(rules);
        }
    });
    return page;
}

void StereoTalkWidget::refreshAutoReplace() {
    if (!m_replaceTable || !m_engine) return;
    m_replaceTable->blockSignals(true);
    const auto rules = m_engine->autoReplaces();
    m_replaceTable->setRowCount(rules.size());
    for (int r = 0; r < rules.size(); ++r) {
        auto* chk = new QTableWidgetItem();
        chk->setCheckState(rules[r].enabled ? Qt::Checked : Qt::Unchecked);
        m_replaceTable->setItem(r, 0, chk);
        m_replaceTable->setItem(r, 1, new QTableWidgetItem(rules[r].from));
        m_replaceTable->setItem(r, 2, new QTableWidgetItem(rules[r].to));
    }
    m_replaceTable->blockSignals(false);
}

QWidget* StereoTalkWidget::createDictionaryPage() {
    auto* page = new QWidget(this);
    auto* vl = new QVBoxLayout(page);
    vl->setContentsMargins(2, 2, 2, 2);
    vl->setSpacing(10);

    auto* hdr = new QHBoxLayout();
    auto* title = new QLabel("Словарь терминов и имён", page);
    title->setStyleSheet("color: #FFFFFF; font-size: 19px; font-weight: 700;");
    auto* addBtn = new QPushButton("+ Добавить слово", page);
    addBtn->setStyleSheet(kPrimaryBtn);
    auto* delBtn = new QPushButton("Удалить", page);
    delBtn->setStyleSheet(kDangerBtn);
    hdr->addWidget(title);
    hdr->addStretch();
    hdr->addWidget(addBtn);
    hdr->addWidget(delBtn);
    vl->addLayout(hdr);

    m_dictTable = new QTableWidget(0, 3, page);
    m_dictTable->setHorizontalHeaderLabels({"Вкл", "Как слышится", "Правильное написание"});
    m_dictTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_dictTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_dictTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_dictTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_dictTable->setAlternatingRowColors(true);
    m_dictTable->setStyleSheet(kTableStyle);
    vl->addWidget(m_dictTable, 1);

    connect(addBtn, &QPushButton::clicked, this, [this]() {
        QDialog dlg(this);
        dlg.setWindowTitle("Добавить слово в словарь");
        dlg.setMinimumWidth(380);
        dlg.setStyleSheet("QDialog { background-color: #181E29; color: #FFFFFF; } QLabel { color: #FFFFFF; } " + QString(kInputStyle));
        auto* form = new QFormLayout(&dlg);
        auto* fromE = new QLineEdit(&dlg);
        auto* toE = new QLineEdit(&dlg);
        form->addRow("Как распознаёт модель:", fromE);
        form->addRow("Правильно писать:", toE);
        auto* okB = new QPushButton("Добавить", &dlg);
        okB->setStyleSheet(kPrimaryBtn);
        form->addRow(okB);
        connect(okB, &QPushButton::clicked, &dlg, &QDialog::accept);
        if (dlg.exec() == QDialog::Accepted && !fromE->text().trimmed().isEmpty()) {
            auto dict = m_engine->dictionary();
            dict.append({QUuid::createUuid().toString(QUuid::WithoutBraces), fromE->text().trimmed(), toE->text(), true});
            m_engine->setDictionary(dict);
            refreshDictionary();
        }
    });
    connect(delBtn, &QPushButton::clicked, this, [this]() {
        int r = m_dictTable->currentRow();
        if (r < 0) return;
        auto dict = m_engine->dictionary();
        if (r < dict.size()) { dict.removeAt(r); m_engine->setDictionary(dict); refreshDictionary(); }
    });
    connect(m_dictTable, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* it) {
        if (!it || it->column() != 0) return;
        int r = it->row();
        auto dict = m_engine->dictionary();
        if (r >= 0 && r < dict.size()) {
            dict[r].enabled = (it->checkState() == Qt::Checked);
            m_engine->setDictionary(dict);
        }
    });
    return page;
}

void StereoTalkWidget::refreshDictionary() {
    if (!m_dictTable || !m_engine) return;
    m_dictTable->blockSignals(true);
    const auto dict = m_engine->dictionary();
    m_dictTable->setRowCount(dict.size());
    for (int r = 0; r < dict.size(); ++r) {
        auto* chk = new QTableWidgetItem();
        chk->setCheckState(dict[r].enabled ? Qt::Checked : Qt::Unchecked);
        m_dictTable->setItem(r, 0, chk);
        m_dictTable->setItem(r, 1, new QTableWidgetItem(dict[r].from));
        m_dictTable->setItem(r, 2, new QTableWidgetItem(dict[r].to));
    }
    m_dictTable->blockSignals(false);
}

QWidget* StereoTalkWidget::createMediaPage() {
    auto* page = new QWidget(this);
    auto* vl = new QVBoxLayout(page);
    vl->setContentsMargins(2, 2, 2, 2);
    vl->setSpacing(10);

    auto* title = new QLabel("Расшифровка аудио и видео файлов", page);
    title->setStyleSheet("color: #FFFFFF; font-size: 19px; font-weight: 700;");
    vl->addWidget(title);

    auto* pickRow = new QHBoxLayout();
    m_mediaPathEdit = new QLineEdit(page);
    m_mediaPathEdit->setPlaceholderText("Выберите .wav, .mp3, .mp4, .mkv, .m4a, .ogg, .flac…");
    m_mediaPathEdit->setStyleSheet(kInputStyle);
    auto* browseBtn = new QPushButton("Обзор…", page);
    browseBtn->setStyleSheet(kSecondaryBtn);
    auto* runBtn = new QPushButton("Расшифровать", page);
    runBtn->setStyleSheet(kPrimaryBtn);
    pickRow->addWidget(m_mediaPathEdit, 1);
    pickRow->addWidget(browseBtn);
    pickRow->addWidget(runBtn);
    vl->addLayout(pickRow);

    m_mediaTransEnChk = new QCheckBox("Также перевести расшифровку на английский", page);
    m_mediaTransEnChk->setStyleSheet("color: #E8F0FF; font-size: 12px;");
    vl->addWidget(m_mediaTransEnChk);

    m_mediaProgBar = new QProgressBar(page);
    m_mediaProgBar->setRange(0, 100);
    m_mediaProgBar->setValue(0);
    m_mediaProgBar->setStyleSheet("QProgressBar { background: rgba(255,255,255,0.08); border-radius: 6px; text-align: center; color: #FFF; height: 18px; } QProgressBar::chunk { background: #24D37F; border-radius: 6px; }");
    vl->addWidget(m_mediaProgBar);

    m_mediaStatusLbl = new QLabel("Для форматов MP3/MP4/MKV нужен FFmpeg (есть во вкладке «Рекомендуемый софт»). WAV 16 kHz моно работает сразу.", page);
    m_mediaStatusLbl->setWordWrap(true);
    m_mediaStatusLbl->setStyleSheet("color: rgba(255,255,255,0.62); font-size: 11.5px;");
    vl->addWidget(m_mediaStatusLbl);

    vl->addWidget(makeSectionLabel("РАСШИФРОВАННЫЙ ТЕКСТ", page));
    m_mediaOutEdit = new QTextEdit(page);
    m_mediaOutEdit->setStyleSheet(kInputStyle);
    vl->addWidget(m_mediaOutEdit, 1);

    vl->addWidget(makeSectionLabel("ПЕРЕВОД НА АНГЛИЙСКИЙ", page));
    m_mediaEnEdit = new QTextEdit(page);
    m_mediaEnEdit->setMaximumHeight(110);
    m_mediaEnEdit->setStyleSheet(kInputStyle);
    vl->addWidget(m_mediaEnEdit);

    auto* actRow = new QHBoxLayout();
    auto* copyOutBtn = new QPushButton("Копировать текст", page);
    copyOutBtn->setStyleSheet(kSecondaryBtn);
    auto* saveTxtBtn = new QPushButton("Сохранить в .txt…", page);
    saveTxtBtn->setStyleSheet(kSecondaryBtn);
    actRow->addStretch();
    actRow->addWidget(copyOutBtn);
    actRow->addWidget(saveTxtBtn);
    vl->addLayout(actRow);

    connect(browseBtn, &QPushButton::clicked, this, [this]() {
        QString p = QFileDialog::getOpenFileName(this, "Выберите аудио или видео", "",
                                                 "Аудио/Видео (*.wav *.mp3 *.mp4 *.mkv *.m4a *.ogg *.flac *.webm);;Все файлы (*.*)");
        if (!p.isEmpty()) m_mediaPathEdit->setText(p);
    });
    connect(runBtn, &QPushButton::clicked, this, [this]() {
        QString p = m_mediaPathEdit->text().trimmed();
        if (p.isEmpty() || !QFileInfo::exists(p)) {
            m_mediaStatusLbl->setText("⚠ Укажите существующий файл.");
            return;
        }
        m_engine->transcribeFileAsync(p, m_mediaTransEnChk->isChecked());
    });
    connect(copyOutBtn, &QPushButton::clicked, this, [this]() {
        QGuiApplication::clipboard()->setText(m_mediaOutEdit->toPlainText());
    });
    connect(saveTxtBtn, &QPushButton::clicked, this, [this]() {
        QString path = QFileDialog::getSaveFileName(this, "Сохранить расшифровку", "transcript.txt", "Текст (*.txt)");
        if (path.isEmpty()) return;
        QFile f(path);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            f.write(m_mediaOutEdit->toPlainText().toUtf8());
        }
    });
    return page;
}

QWidget* StereoTalkWidget::createSettingsPage() {
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setStyleSheet("background: transparent;");

    auto* inner = new QWidget(scroll);
    inner->setStyleSheet("background: transparent;");
    auto* vl = new QVBoxLayout(inner);
    vl->setContentsMargins(4, 2, 10, 12);
    vl->setSpacing(9);

    auto* title = new QLabel("Настройки StereoTalk", inner);
    title->setStyleSheet("color: #FFFFFF; font-size: 19px; font-weight: 700;");
    vl->addWidget(title);

    // --- ГОРЯЧАЯ КЛАВИША И ЗАПИСЬ ---
    vl->addWidget(makeSectionLabel("УПРАВЛЕНИЕ ЗАПИСЬЮ", inner));

    m_hotkeyCombo = new QComboBox(inner);
    m_hotkeyCombo->setStyleSheet(kInputStyle);
    m_hotkeyCombo->addItem("Ctrl + Space", "ctrl_space");
    m_hotkeyCombo->addItem("F9", "f9");
    m_hotkeyCombo->addItem("F8", "f8");
    m_hotkeyCombo->addItem("Правый Ctrl", "rctrl");
    m_hotkeyCombo->addItem("Правый Alt (AltGr)", "ralt");
    m_hotkeyCombo->addItem("Alt + Space", "alt_space");
    m_hotkeyCombo->addItem("Ctrl + Shift + D", "ctrl_shift_d");
    m_hotkeyCombo->addItem("Двойной Alt (Alt ×2)", "double_alt");
    m_hotkeyCombo->addItem("Двойной Ctrl (Ctrl ×2)", "double_ctrl");
    m_hotkeyCombo->addItem("Двойной Shift (Shift ×2)", "double_shift");
    m_hotkeyCombo->addItem("Caps Lock", "capslock");
    vl->addWidget(makeSettingRow("Сочетание клавиш", "Зажмите (или нажмите в режиме переключателя) для голосовой диктовки.", m_hotkeyCombo, inner));

    m_holdModeChk = new QCheckBox("Удерживать", inner);
    m_holdModeChk->setStyleSheet("color: #FFF;");
    vl->addWidget(makeSettingRow("Режим удержания", "Включено: диктуете пока зажата клавиша. Выключено: первое нажатие старт, второе — стоп.", m_holdModeChk, inner));

    m_escCancelChk = new QCheckBox("Вкл", inner);
    m_escCancelChk->setStyleSheet("color: #FFF;");
    vl->addWidget(makeSettingRow("Escape отменяет запись", "Быстро отменяет текущую диктовку без вставки текста.", m_escCancelChk, inner));

    m_soundCueChk = new QCheckBox("Вкл", inner);
    m_soundCueChk->setStyleSheet("color: #FFF;");
    vl->addWidget(makeSettingRow("Звуковой сигнал старта", "Короткий мягкий отклик Windows при начале записи.", m_soundCueChk, inner));

    // --- МИКРОФОН И ПРОВЕРКА ---
    vl->addWidget(makeSectionLabel("МИКРОФОН И ПРОВЕРКА", inner));
    m_micCombo = new QComboBox(inner);
    m_micCombo->setStyleSheet(kInputStyle);
    m_micCombo->setMinimumWidth(260);
    for (const auto& mic : StereoTalkEngine::availableMicrophones()) {
        m_micCombo->addItem(mic.name, mic.index);
    }
    vl->addWidget(makeSettingRow("Выбор микрофона", "Выберите устройство записи речи.", m_micCombo, inner));

    auto* testMicWrap = new QWidget(inner);
    auto* tmLay = new QHBoxLayout(testMicWrap);
    tmLay->setContentsMargins(0, 0, 0, 0);
    m_micLevelBar = new QProgressBar(testMicWrap);
    m_micLevelBar->setRange(0, 100);
    m_micLevelBar->setTextVisible(false);
    m_micLevelBar->setFixedWidth(160);
    m_micLevelBar->setStyleSheet("QProgressBar { background: rgba(255,255,255,0.10); border-radius: 5px; height: 12px; } QProgressBar::chunk { background: #24D37F; border-radius: 5px; }");
    m_micTestBtn = new QPushButton("Проверить", testMicWrap);
    m_micTestBtn->setCheckable(true);
    m_micTestBtn->setStyleSheet(kSecondaryBtn);
    tmLay->addWidget(m_micLevelBar);
    tmLay->addWidget(m_micTestBtn);
    vl->addWidget(makeSettingRow("Проверка микрофона", "Нажмите «Проверить» и произнесите фразу — шкала покажет уровень сигнала в реальном времени.", testMicWrap, inner));

    // --- ОБРАБОТКА ТЕКСТА И ВСТАВКА ---
    vl->addWidget(makeSectionLabel("ОБРАБОТКА ТЕКСТА И ВСТАВКА", inner));
    m_remHesitationsChk = new QCheckBox("Вкл", inner);
    m_remHesitationsChk->setStyleSheet("color: #FFF;");
    vl->addWidget(makeSettingRow("Убирать заминки речи", "Автоматически удаляет «э», «ээ», «мм», «эм», «эх», «ах», «гм», «хм» и лишние паузы.", m_remHesitationsChk, inner));

    m_remParasitesChk = new QCheckBox("Вкл", inner);
    m_remParasitesChk->setStyleSheet("color: #FFF;");
    vl->addWidget(makeSettingRow("Убирать слова-паразиты", "Очищает речь от «ну», «как бы», «типа», «короче», «в общем», «так сказать», «на самом деле».", m_remParasitesChk, inner));

    m_insertModeCombo = new QComboBox(inner);
    m_insertModeCombo->setStyleSheet(kInputStyle);
    m_insertModeCombo->addItem("Через буфер обмена (Ctrl + V)", "clipboard_paste");
    m_insertModeCombo->addItem("Только копировать в буфер", "clipboard_only");
    m_insertModeCombo->addItem("Посимвольный ввод (Unicode)", "type_unicode");
    vl->addWidget(makeSettingRow("Способ вставки текста", "Выберите, как вставлять готовый текст в активное окно.", m_insertModeCombo, inner));

    // --- ПЕРЕВОД НА АНГЛИЙСКИЙ + ТЕСТОВАЯ СТРОКА ---
    vl->addWidget(makeSectionLabel("ПЕРЕВОД НА АНГЛИЙСКИЙ (В СВЯЗКЕ С ПЕРЕВОДЧИКОМ)", inner));
    m_enableTrEnChk = new QCheckBox("Вкл", inner);
    m_enableTrEnChk->setStyleSheet("color: #FFF;");
    vl->addWidget(makeSettingRow("Включить перевод на английский", "Позволяет говорить «Переведи на английский …» и использует общий движок переводчика.", m_enableTrEnChk, inner));

    m_alwaysTrEnChk = new QCheckBox("Вкл", inner);
    m_alwaysTrEnChk->setStyleSheet("color: #FFF;");
    vl->addWidget(makeSettingRow("Всегда переводить на английский", "Каждая надиктованная фраза будет автоматически переводиться на английский язык.", m_alwaysTrEnChk, inner));

    m_showTrPopupChk = new QCheckBox("Вкл", inner);
    m_showTrPopupChk->setStyleSheet("color: #FFF;");
    vl->addWidget(makeSettingRow("Показывать в окне переводчика", "При переводе голосом также открывать плавающее полупрозрачное окно переводчика.", m_showTrPopupChk, inner));

    // Тестовая строка
    auto* testCard = new QFrame(inner);
    testCard->setStyleSheet(kCardStyle);
    auto* tcl = new QVBoxLayout(testCard);
    tcl->setContentsMargins(14, 10, 14, 10);
    auto* tTitle = new QLabel("Тестовая строка (проверка диктовки, очистки и перевода EN)", testCard);
    tTitle->setStyleSheet("color: #FFFFFF; font-weight: 600; font-size: 12.5px; border: none; background: transparent;");
    auto* tRow = new QHBoxLayout();
    m_testLineEdit = new QLineEdit(testCard);
    m_testLineEdit->setPlaceholderText("Введите фразу или нажмите «Тест голосом», чтобы проверить обработку…");
    m_testLineEdit->setStyleSheet(kInputStyle);
    auto* testCleanBtn = new QPushButton("Очистить / EN", testCard);
    testCleanBtn->setStyleSheet(kSecondaryBtn);
    auto* testVoiceBtn = new QPushButton("● Тест голосом", testCard);
    testVoiceBtn->setStyleSheet(kPrimaryBtn);
    tRow->addWidget(m_testLineEdit, 1);
    tRow->addWidget(testCleanBtn);
    tRow->addWidget(testVoiceBtn);
    m_testResultLbl = new QLabel(testCard);
    m_testResultLbl->setWordWrap(true);
    m_testResultLbl->setStyleSheet("color: #9BF0B9; font-size: 11.5px; border: none; background: transparent;");
    tcl->addWidget(tTitle);
    tcl->addLayout(tRow);
    tcl->addWidget(m_testResultLbl);
    vl->addWidget(testCard);

    // --- МОДЕЛИ РАСПОЗНАВАНИЯ ---
    vl->addWidget(makeSectionLabel("МОДЕЛИ РАСПОЗНАВАНИЯ РЕЧИ (ОФЛАЙН)", inner));
    auto* engCard = new QFrame(inner);
    engCard->setStyleSheet(kCardStyle);
    auto* el = new QHBoxLayout(engCard);
    el->setContentsMargins(14, 10, 14, 10);
    m_engineStatusLbl = new QLabel(engCard);
    m_engineStatusLbl->setWordWrap(true);
    m_engineStatusLbl->setStyleSheet("color: #E8F0FF; font-size: 12px; border: none; background: transparent;");
    m_installEngineBtn = new QPushButton("Установить движок", engCard);
    m_installEngineBtn->setStyleSheet(kPrimaryBtn);
    el->addWidget(m_engineStatusLbl, 1);
    el->addWidget(m_installEngineBtn);
    vl->addWidget(engCard);

    m_dlProgBar = new QProgressBar(inner);
    m_dlProgBar->setRange(0, 100);
    m_dlProgBar->setVisible(false);
    m_dlProgBar->setStyleSheet("QProgressBar { background: rgba(255,255,255,0.08); border-radius: 6px; text-align: center; color: #FFF; height: 18px; } QProgressBar::chunk { background: #24D37F; border-radius: 6px; }");
    auto* dlRow = new QHBoxLayout();
    m_dlStatusLbl = new QLabel(inner);
    m_dlStatusLbl->setStyleSheet("color: rgba(255,255,255,0.72); font-size: 11.5px;");
    m_dlCancelBtn = new QPushButton("Отмена", inner);
    m_dlCancelBtn->setStyleSheet(kDangerBtn);
    m_dlCancelBtn->setVisible(false);
    dlRow->addWidget(m_dlStatusLbl, 1);
    dlRow->addWidget(m_dlCancelBtn);
    vl->addWidget(m_dlProgBar);
    vl->addLayout(dlRow);

    m_modelsListHost = new QWidget(inner);
    m_modelsListLayout = new QVBoxLayout(m_modelsListHost);
    m_modelsListLayout->setContentsMargins(0, 0, 0, 0);
    m_modelsListLayout->setSpacing(8);
    vl->addWidget(m_modelsListHost);

    // --- СИСТЕМА И ДАННЫЕ ---
    vl->addWidget(makeSectionLabel("СИСТЕМА И ДАННЫЕ", inner));
    m_autostartChk = new QCheckBox("Вкл", inner); m_autostartChk->setStyleSheet("color: #FFF;");
    vl->addWidget(makeSettingRow("Запускать вместе с Windows", "Программа автоматически стартует и ждёт в системном трее.", m_autostartChk, inner));

    m_startMinChk = new QCheckBox("Вкл", inner); m_startMinChk->setStyleSheet("color: #FFF;");
    vl->addWidget(makeSettingRow("Запускать свёрнутой", "Окно не будет мешать при старте системы.", m_startMinChk, inner));

    m_minToTrayChk = new QCheckBox("Вкл", inner); m_minToTrayChk->setStyleSheet("color: #FFF;");
    vl->addWidget(makeSettingRow("Сворачивать в трей при закрытии", "Крестик скрывает окно, а диктовка и переводчик продолжают работать.", m_minToTrayChk, inner));

    m_saveHistChk = new QCheckBox("Вкл", inner); m_saveHistChk->setStyleSheet("color: #FFF;");
    vl->addWidget(makeSettingRow("Сохранять историю", "Тексты хранятся локально только на этом компьютере.", m_saveHistChk, inner));

    m_retentionCombo = new QComboBox(inner);
    m_retentionCombo->setStyleSheet(kInputStyle);
    m_retentionCombo->addItem("7 дней", 7);
    m_retentionCombo->addItem("30 дней", 30);
    m_retentionCombo->addItem("90 дней", 90);
    m_retentionCombo->addItem("Хранить всегда", 0);
    vl->addWidget(makeSettingRow("Сколько хранить историю", "Старые записи удаляются автоматически, статистика остаётся.", m_retentionCombo, inner));

    auto* openDirBtn = new QPushButton("Открыть папку", inner);
    openDirBtn->setStyleSheet(kSecondaryBtn);
    connect(openDirBtn, &QPushButton::clicked, this, []() {
        QDesktopServices::openUrl(QUrl::fromLocalFile(StereoTalkEngine::dataDirectory()));
    });
    vl->addWidget(makeSettingRow("Папка с данными", "Настройки, история, словарь, команды и загруженные модели.", openDirBtn, inner));

    vl->addStretch();
    scroll->setWidget(inner);

    // Подключение изменений настроек
    auto bindPush = [this](auto* w, auto sig) {
        connect(w, sig, this, &StereoTalkWidget::pushSettingsFromUi);
    };
    bindPush(m_hotkeyCombo, QOverload<int>::of(&QComboBox::currentIndexChanged));
    bindPush(m_holdModeChk, &QCheckBox::toggled);
    bindPush(m_escCancelChk, &QCheckBox::toggled);
    bindPush(m_soundCueChk, &QCheckBox::toggled);
    bindPush(m_micCombo, QOverload<int>::of(&QComboBox::currentIndexChanged));
    bindPush(m_remHesitationsChk, &QCheckBox::toggled);
    bindPush(m_remParasitesChk, &QCheckBox::toggled);
    bindPush(m_insertModeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged));
    bindPush(m_enableTrEnChk, &QCheckBox::toggled);
    bindPush(m_alwaysTrEnChk, &QCheckBox::toggled);
    bindPush(m_showTrPopupChk, &QCheckBox::toggled);
    bindPush(m_autostartChk, &QCheckBox::toggled);
    bindPush(m_startMinChk, &QCheckBox::toggled);
    bindPush(m_minToTrayChk, &QCheckBox::toggled);
    bindPush(m_saveHistChk, &QCheckBox::toggled);
    bindPush(m_retentionCombo, QOverload<int>::of(&QComboBox::currentIndexChanged));

    connect(m_micTestBtn, &QPushButton::toggled, this, [this](bool on) {
        if (on) {
            m_micTestBtn->setText("Остановить");
            m_engine->startMicTest(m_micCombo->currentData().toInt());
        } else {
            m_micTestBtn->setText("Проверить");
            m_engine->stopMicTest();
        }
    });
    connect(m_micCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
        if (m_engine && m_engine->isMicTesting()) {
            m_engine->stopMicTest();
            m_engine->startMicTest(m_micCombo->currentData().toInt());
        }
    });
    connect(testCleanBtn, &QPushButton::clicked, this, [this]() {
        QString txt = m_testLineEdit->text().trimmed();
        if (txt.isEmpty()) txt = "Ну, эээ, как бы привет, виндхавк и стерео твикер, короче работает отлично!";
        QString cleaned = m_engine->applyCleanupAndRules(txt);
        m_testLineEdit->setText(cleaned);
        m_testResultLbl->setText("Очищено: «" + cleaned + "» — перевод EN выполняется…");
        if (m_engine->settings().enableTranslateEn) {
            m_engine->testTranslateEnAsync(cleaned);
        }
    });
    connect(testVoiceBtn, &QPushButton::clicked, this, [this]() {
        m_engine->toggleRecording(true);
    });
    connect(m_installEngineBtn, &QPushButton::clicked, this, [this]() {
        m_engine->downloadSherpaRuntimeAsync();
    });
    connect(m_dlCancelBtn, &QPushButton::clicked, this, [this]() {
        m_engine->cancelDownload();
    });

    return scroll;
}

void StereoTalkWidget::refreshModelsUi() {
    if (!m_modelsListLayout || !m_engine) return;
    const bool engOk = StereoTalkEngine::isSherpaInstalled();
    if (m_engineStatusLbl) {
        m_engineStatusLbl->setText(engOk
            ? "● Движок sherpa-onnx установлен (" + StereoTalkEngine::sherpaExePath() + ")"
            : "○ Движок sherpa-onnx не установлен. Нажмите «Установить движок» один раз (нужен интернет).");
    }
    if (m_installEngineBtn) {
        m_installEngineBtn->setText(engOk ? "Переустановить" : "Установить движок");
    }

    while (QLayoutItem* item = m_modelsListLayout->takeAt(0)) {
        if (item->widget()) item->widget()->deleteLater();
        delete item;
    }

    const QString activeId = m_engine->settings().activeModelId;
    for (const auto& m : StereoTalkEngine::availableModels()) {
        auto* card = new QFrame(m_modelsListHost);
        const bool isActive = (m.id == activeId);
        card->setStyleSheet(isActive
            ? "QFrame { background-color: rgba(36,211,127,0.10); border: 1px solid rgba(36,211,127,0.48); border-radius: 10px; }"
            : kCardStyle);
        auto* hl = new QHBoxLayout(card);
        hl->setContentsMargins(14, 10, 14, 10);
        auto* col = new QVBoxLayout();
        col->setSpacing(3);
        auto* head = new QLabel(QString("%1   •   %2   •   %3").arg(m.title, m.langBadge, m.sizeHint), card);
        head->setStyleSheet("color: #FFFFFF; font-size: 13px; font-weight: 700; border: none; background: transparent;");
        auto* desc = new QLabel(m.description, card);
        desc->setWordWrap(true);
        desc->setStyleSheet("color: rgba(255,255,255,0.68); font-size: 11.5px; border: none; background: transparent;");
        col->addWidget(head);
        col->addWidget(desc);
        hl->addLayout(col, 1);

        if (m.installed) {
            auto* selBtn = new QPushButton(isActive ? "✓ Активна" : "Выбрать", card);
            selBtn->setStyleSheet(isActive ? kPrimaryBtn : kSecondaryBtn);
            selBtn->setEnabled(!isActive);
            connect(selBtn, &QPushButton::clicked, this, [this, id = m.id]() {
                auto s = m_engine->settings();
                s.activeModelId = id;
                m_engine->updateSettings(s);
                refreshModelsUi();
            });
            hl->addWidget(selBtn);
        } else {
            auto* dlBtn = new QPushButton("Скачать", card);
            dlBtn->setStyleSheet(kPrimaryBtn);
            connect(dlBtn, &QPushButton::clicked, this, [this, id = m.id]() {
                m_engine->downloadModelAsync(id);
            });
            hl->addWidget(dlBtn);
        }
        m_modelsListLayout->addWidget(card);
    }
}

void StereoTalkWidget::syncSettingsUiFromEngine() {
    if (!m_hotkeyCombo || !m_engine) return;
    m_syncingUi = true;
    const auto s = m_engine->settings();
    int hk = m_hotkeyCombo->findData(s.hotkey);
    if (hk >= 0) m_hotkeyCombo->setCurrentIndex(hk);
    m_holdModeChk->setChecked(s.holdMode);
    m_escCancelChk->setChecked(s.escCancels);
    m_soundCueChk->setChecked(s.playSoundCue);
    int mi = m_micCombo->findData(s.micDeviceIndex);
    if (mi >= 0) m_micCombo->setCurrentIndex(mi);
    m_remHesitationsChk->setChecked(s.removeHesitations);
    m_remParasitesChk->setChecked(s.removeParasites);
    int im = m_insertModeCombo->findData(s.insertMode);
    if (im >= 0) m_insertModeCombo->setCurrentIndex(im);
    m_enableTrEnChk->setChecked(s.enableTranslateEn);
    m_alwaysTrEnChk->setChecked(s.alwaysTranslateEn);
    m_showTrPopupChk->setChecked(s.showInTranslatorPopup);
    m_autostartChk->setChecked(s.launchWithWindows);
    m_startMinChk->setChecked(s.startMinimized);
    m_minToTrayChk->setChecked(s.minimizeToTrayOnClose);
    m_saveHistChk->setChecked(s.saveHistory);
    int ri = m_retentionCombo->findData(s.historyRetentionDays);
    if (ri >= 0) m_retentionCombo->setCurrentIndex(ri);
    m_syncingUi = false;
}

void StereoTalkWidget::pushSettingsFromUi() {
    if (m_syncingUi || !m_engine) return;
    StereoTalkSettings s = m_engine->settings();
    s.hotkey = m_hotkeyCombo->currentData().toString();
    s.holdMode = m_holdModeChk->isChecked();
    s.escCancels = m_escCancelChk->isChecked();
    s.playSoundCue = m_soundCueChk->isChecked();
    s.micDeviceIndex = m_micCombo->currentData().toInt();
    s.removeHesitations = m_remHesitationsChk->isChecked();
    s.removeParasites = m_remParasitesChk->isChecked();
    s.insertMode = m_insertModeCombo->currentData().toString();
    s.enableTranslateEn = m_enableTrEnChk->isChecked();
    s.alwaysTranslateEn = m_alwaysTrEnChk->isChecked();
    s.showInTranslatorPopup = m_showTrPopupChk->isChecked();
    s.launchWithWindows = m_autostartChk->isChecked();
    s.startMinimized = m_startMinChk->isChecked();
    s.minimizeToTrayOnClose = m_minToTrayChk->isChecked();
    s.saveHistory = m_saveHistChk->isChecked();
    s.historyRetentionDays = m_retentionCombo->currentData().toInt();
    m_engine->updateSettings(s);
}

QWidget* StereoTalkWidget::createHelpPage() {
    auto* page = new QWidget(this);
    auto* vl = new QVBoxLayout(page);
    vl->setContentsMargins(2, 2, 2, 2);
    auto* title = new QLabel("Как пользоваться StereoTalk и StereoTweaker", page);
    title->setStyleSheet("color: #FFFFFF; font-size: 19px; font-weight: 700;");
    vl->addWidget(title);

    auto* guide = new QTextEdit(page);
    guide->setReadOnly(true);
    guide->setStyleSheet("QTextEdit { background-color: rgba(255,255,255,0.035); color: #EAF2FF; border: 1px solid rgba(255,255,255,0.09); border-radius: 12px; padding: 14px; font-size: 13px; line-height: 1.5; }");
    guide->setHtml(R"html(
<h3 style="color:#24D37F;">1. Быстрый старт StereoTalk (офлайн-диктовка)</h3>
<ol>
<li>Откройте <b>StereoTalk → Настройки</b> и один раз нажмите <b>«Установить движок»</b> (скачается локальный <code>sherpa-onnx</code>).</li>
<li>Выберите и скачайте модель:
  <ul>
    <li><b>GigaAM v3 — Русский с пунктуацией</b> (~320 МБ) — лучший выбор для русской речи (сам ставит точки и запятые).</li>
    <li><b>GigaAM v3 CTC — Русский (быстрее)</b> (~319 МБ) — ещё быстрее на слабых процессорах.</li>
    <li><b>Parakeet v3 — 25 европейских языков</b> (~640 МБ) — русский, английский и 23 языка Европы.</li>
  </ul>
</li>
<li>Выберите микрофон и нажмите <b>«Проверить»</b> — зелёная шкала подтвердит наличие сигнала.</li>
<li>В любом приложении (браузер, Word, Telegram) зажмите <b>Ctrl + Space</b> (или F9 / Правый Ctrl), продиктуйте текст и отпустите — готовый текст вставится прямо туда!</li>
<li>Нажмите <b>Escape</b> во время записи, чтобы отменить диктовку.</li>
</ol>

<h3 style="color:#60CDFF;">2. Очистка речи, команды, словарь и автозамена</h3>
<ul>
<li><b>Заминки и паразиты</b> («э», «мм», «эх», «ну», «как бы», «типа», «короче») вырезаются автоматически.</li>
<li>Во вкладке <b>Команды</b> добавьте фразы вроде «открой гугл» или «новая строка».</li>
<li>В <b>Словаре</b> и <b>Автозамене</b> укажите правильное написание терминов, имён и аббревиатур.</li>
<li>Во вкладке <b>Аудио и видео</b> можно расшифровать готовые записи (<code>.wav</code> работает сразу, для <code>.mp3/.mp4/.mkv</code> установите FFmpeg из раздела «Рекомендуемый софт»).</li>
</ul>

<h3 style="color:#FCE100;">3. Перевод на английский и плавающий переводчик</h3>
<ul>
<li>Включите <b>«Всегда переводить на английский»</b> или скажите: <i>«Переведи на английский …»</i>.</li>
<li>Плавающий переводчик работает по выделению текста, копированию, вставке и <b>правому клику (ПКМ)</b> по выделенному тексту — иконка и окно появляются в <b>противоположную сторону</b> от контекстного меню, всегда внутри экрана и поверх всех окон.</li>
</ul>

<h3 style="color:#C084FC;">4. Трей, автозапуск и перенос настроек</h3>
<ul>
<li>В трее живут 3 крупные чёткие иконки: <b>StereoTalk (микрофон)</b>, <b>Переводчик (AЯ)</b> и <b>Профили автозапуска (⚡)</b>.</li>
<li>Кнопка <b>«⇄ Импорт / экспорт»</b> в левом меню сохраняет все настройки, команды, словарь и автозамены в один JSON-файл для переноса на другой ПК.</li>
</ul>
)html");
    vl->addWidget(guide, 1);
    return page;
}
