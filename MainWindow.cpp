#include "MainWindow.h"
#include <windows.h>
#include <mmsystem.h>
#include <QApplication>
#include <QClipboard>
#include <QProcess>
#include <QFileIconProvider>
#include "StereoTts.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QStackedWidget>
#include <QButtonGroup>
#include <QActionGroup>
#include <QKeySequenceEdit>
#include <QInputDialog>
#include <QColorDialog>
#include <QAbstractNativeEventFilter>
#include "StereoAiWidget.h"
#include "StereoChatStore.h"
#include "StereoQuickLook.h"
#include "HermesAgentBridge.h"
#include "AntigravityBridge.h"
#include "StereoOptimaizerEngine.h"
#include "SystemRestoreManager.h"
#include "CleanupOrbWidget.h"
#include "AppLogger.h"
#include "AppUpdater.h"
#include "AppI18n.h"
#include <QFrame>
#include <QCheckBox>
#include "Win11Backdrop.h"
#include "WindhawkSourceParser.h"
#include "WindhawkModSandboxWidget.h"
#include "Win11PerformanceWidget.h"
#include "StereoDiskHealthWidget.h"

#include <QPainter>
// Плавный круговой индикатор загрузки поверх активной вкладки (60 FPS, не блокирует интерфейс)
class CircularLoadingOverlay : public QWidget {
public:
    explicit CircularLoadingOverlay(QWidget* parent = nullptr) : QWidget(parent) {
        setAttribute(Qt::WA_TransparentForMouseEvents, false);
        setStyleSheet("background: transparent;");
        hide();
        m_timer = new QTimer(this);
        m_timer->setInterval(16);
        connect(m_timer, &QTimer::timeout, this, [this]() {
            m_angle = (m_angle + 6) % 360;
            update();
        });
    }

    void start(const QString& text) {
        m_text = text;
        if (parentWidget()) setGeometry(parentWidget()->rect());
        raise();
        show();
        if (!m_timer->isActive()) m_timer->start();
        update();
    }

    void stop() {
        if (m_timer->isActive()) m_timer->stop();
        hide();
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == parentWidget() && event->type() == QEvent::Resize) {
            setGeometry(parentWidget()->rect());
        }
        return QWidget::eventFilter(watched, event);
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        // Полупрозрачная затемняющая подложка внутри окна вкладки
        p.fillRect(rect(), QColor(10, 15, 26, 178));

        const QPointF c = rect().center();
        const QRectF card(c.x() - 155, c.y() - 78, 310, 156);
        p.setBrush(QColor(18, 26, 44, 240));
        p.setPen(QPen(QColor(96, 205, 255, 85), 1.4));
        p.drawRoundedRect(card, 16, 16);

        // Круговой прогресс-индикатор
        const QRectF ring(c.x() - 26, c.y() - 50, 52, 52);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(255, 255, 255, 32), 4.5, Qt::SolidLine, Qt::RoundCap));
        p.drawEllipse(ring);

        // Внешнее мягкое свечение дуги
        p.setPen(QPen(QColor(96, 205, 255, 70), 8.0, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(ring, -m_angle * 16, 110 * 16);

        // Основная яркая дуга загрузки
        p.setPen(QPen(QColor("#60CDFF"), 4.5, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(ring, -m_angle * 16, 110 * 16);

        // Текст статуса загрузки
        QFont f = p.font();
        f.setPixelSize(13);
        f.setBold(true);
        p.setFont(f);
        p.setPen(QColor("#EAF4FF"));
        p.drawText(QRectF(card.left() + 14, c.y() + 14, card.width() - 28, 44),
                   Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
                   m_text.isEmpty() ? "Загрузка…" : m_text);
    }

private:
    QTimer* m_timer = nullptr;
    int m_angle = 0;
    QString m_text;
};

// Запрет случайного изменения значений модов колёсиком мыши — только кликом / стрелкой
class NoWheelFilter : public QObject {
public:
    explicit NoWheelFilter(QObject* parent = nullptr) : QObject(parent) {}
protected:
    bool eventFilter(QObject*, QEvent* e) override {
        if (e->type() == QEvent::Wheel) return true;
        return false;
    }
};

#include <QTextBrowser>
#include <QSpinBox>
#include <QPointer>
#include <QScrollBar>
#include <QSplitter>
#include <QTabWidget>
#include <QImage>
#include <atomic>
#include <cstdlib>
#include <mutex>

#include <QPainter>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QFrame>
#include <QScrollArea>
#include <QHeaderView>
#include <QFileDialog>
#include <QMessageBox>
#include <QSlider>
#include <QFont>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QPixmap>
#include <QDesktopServices>
#include <QUrl>
#include <QInputDialog>
#include <QCoreApplication>
#include <QGraphicsOpacityEffect>
#include <QTimer>
#include <QSettings>
#include <QDateTime>
#include <QDialog>
#include <QFormLayout>
#include <QMetaObject>
#include <thread>
#include <memory>

namespace {
    QIcon makeFluentGlyphIcon(const QString& glyph, const QColor& color = QColor("#60CDFF")) {
        QPixmap pm(24, 24);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(color);
        p.setFont(QFont("Segoe Fluent Icons", 14));
        p.drawText(pm.rect(), Qt::AlignCenter, glyph);
        return QIcon(pm);
    }

    QIcon makeCategorySpecIcon(const QString& iconSpec, const QColor& color = QColor("#60CDFF")) {
        const QString spec = iconSpec.trimmed();
        if (spec.isEmpty()) return makeFluentGlyphIcon("\uE950", color);
        if (spec.startsWith("file:")) {
            QIcon fi(spec.mid(5));
            if (!fi.isNull()) return fi;
            return makeFluentGlyphIcon("\uE950", color);
        }
        const ushort u0 = spec.at(0).unicode();
        if (spec.size() == 1 && u0 >= 0xE000 && u0 <= 0xF8FF) {
            return makeFluentGlyphIcon(spec, color);
        }
        QPixmap pm(28, 28);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(color);
        QFont f("Segoe UI Emoji", 14);
        p.setFont(f);
        p.drawText(pm.rect(), Qt::AlignCenter, spec.left(2));
        return QIcon(pm);
    }

    QString builtinAppCategory(const BuiltinAppEntry& a) {
        if (!a.category.isEmpty()) return a.category;
        if (a.kind == BuiltinAppKind::OptionalFeature) return "Компоненты Windows";
        return "Утилиты";
    }

    QIcon builtinAppWin11Icon(const BuiltinAppEntry& a) {
        if (a.id == "ms_store") return makeFluentGlyphIcon("\uE719", QColor("#60CDFF"));
        if (a.id == "onedrive") return makeFluentGlyphIcon("\uE753", QColor("#60CDFF"));
        if (a.id == "edge") return makeFluentGlyphIcon("\uE774", QColor("#60CDFF"));
        if (a.id == "copilot" || a.id == "recall_ai") return makeFluentGlyphIcon("\uE99A", QColor("#B4A0FF"));
        if (a.category == "Игры / Xbox") return makeFluentGlyphIcon("\uE7FC", QColor("#6CCB5F"));
        if (a.id == "photos") return makeFluentGlyphIcon("\uE91B", QColor("#60CDFF"));
        if (a.id == "paint") return makeFluentGlyphIcon("\uE790", QColor("#FF8C00"));
        if (a.id == "mail_calendar") return makeFluentGlyphIcon("\uE715", QColor("#60CDFF"));
        if (a.id == "snipping_tool") return makeFluentGlyphIcon("\uE8C6", QColor("#FCE100"));
        if (a.id == "movies_tv" || a.id == "media_player_new") return makeFluentGlyphIcon("\uE714", QColor("#FF8C00"));
        if (a.id == "calculator") return makeFluentGlyphIcon("\uE8EF", QColor("#6CCB5F"));
        if (a.id == "clipchamp") return makeFluentGlyphIcon("\uE786", QColor("#B4A0FF"));
        if (a.id == "soundrecorder") return makeFluentGlyphIcon("\uE720", QColor("#FF99A4"));
        if (a.id == "maps") return makeFluentGlyphIcon("\uE707", QColor("#6CCB5F"));
        if (a.id == "weather") return makeFluentGlyphIcon("\uE753", QColor("#FCE100"));
        if (a.id == "terminal") return makeFluentGlyphIcon("\uE756", QColor("#FFFFFF"));
        if (a.id == "notepad") return makeFluentGlyphIcon("\uE70B", QColor("#60CDFF"));
        return makeFluentGlyphIcon("\uE74C", QColor("#60CDFF"));
    }

    QIcon modCategoryFluentIcon(const QString& category) {
        const auto cats = WindhawkBridge::loadModCategories();
        for (const auto& c : cats) {
            if (c.name == category) {
                return makeCategorySpecIcon(c.iconSpec, QColor(c.colorHex.isEmpty() ? "#60CDFF" : c.colorHex));
            }
        }
        if (category.contains("Панель задач")) return makeFluentGlyphIcon("\uE75B", QColor("#60CDFF"));
        if (category.contains("Пуск")) return makeFluentGlyphIcon("\uE770", QColor("#B4A0FF"));
        if (category.contains("Проводник")) return makeFluentGlyphIcon("\uE8B7", QColor("#FCE100"));
        if (category.contains("Окна")) return makeFluentGlyphIcon("\uE737", QColor("#6CCB5F"));
        if (category.contains("Рабочий стол")) return makeFluentGlyphIcon("\uE91B", QColor("#FF8C00"));
        if (category.contains("Виртуальные")) return makeFluentGlyphIcon("\uE7C4", QColor("#60CDFF"));
        return makeFluentGlyphIcon("\uE950", QColor("#60CDFF"));
    }

    // Элемент таблицы, сортирующий числовые значения (байты, CPU %, PID, галочки) корректно
    class NumericSortItem : public QTableWidgetItem {
    public:
        using QTableWidgetItem::QTableWidgetItem;
        bool operator<(const QTableWidgetItem& other) const override {
            QVariant a = data(Qt::UserRole + 1);
            QVariant b = other.data(Qt::UserRole + 1);
            if (a.isValid() && b.isValid()) {
                return a.toDouble() < b.toDouble();
            }
            return text().localeAwareCompare(other.text()) < 0;
        }
    };
}

Win11ToggleSwitch::Win11ToggleSwitch(QWidget* parent) : QAbstractButton(parent) {
    setCheckable(true);
    setFixedSize(44, 22);
    setCursor(Qt::PointingHandCursor);

    m_anim = new QPropertyAnimation(this, "knobPosition", this);
    m_anim->setDuration(160);
    m_anim->setEasingCurve(QEasingCurve::OutCubic);

    connect(this, &QAbstractButton::toggled, this, [this](bool checked) {
        m_anim->stop();
        m_anim->setStartValue(m_knobPos);
        m_anim->setEndValue(checked ? 1.0 : 0.0);
        m_anim->start();
    });
}

void Win11ToggleSwitch::setKnobPosition(qreal pos) { m_knobPos = pos; update(); }

void Win11ToggleSwitch::setCheckedInstant(bool checked) {
    m_anim->stop();
    blockSignals(true);
    setChecked(checked);
    blockSignals(false);
    m_knobPos = checked ? 1.0 : 0.0;
    update();
}

void Win11ToggleSwitch::enterEvent(QEnterEvent* event) { m_hovered = true; update(); QAbstractButton::enterEvent(event); }
void Win11ToggleSwitch::leaveEvent(QEvent* event) { m_hovered = false; update(); QAbstractButton::leaveEvent(event); }

void Win11ToggleSwitch::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QRectF rect(0.5, 0.5, width() - 1.0, height() - 1.0);
    qreal radius = rect.height() / 2.0;

    if (isChecked()) {
        p.setPen(Qt::NoPen);
        p.setBrush(m_hovered ? QColor("#74D0F6") : QColor("#60CDFF"));
        p.drawRoundedRect(rect, radius, radius);
        p.setBrush(QColor("#001F2A"));
    } else {
        p.setPen(QPen(QColor(255, 255, 255, 140), 1.2));
        p.setBrush(m_hovered ? QColor(255, 255, 255, 22) : QColor(255, 255, 255, 10));
        p.drawRoundedRect(rect, radius, radius);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 210));
    }

    qreal knobDiameter = m_hovered ? 14.0 : 12.0;
    qreal margin = (height() - knobDiameter) / 2.0;
    qreal currentX = 5.0 + (width() - knobDiameter - 10.0) * m_knobPos;
    p.drawEllipse(QRectF(currentX, margin, knobDiameter, knobDiameter));
}

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle("StereoTweaker Win2027");
    setMinimumSize(1100, 740);
    resize(1260, 840);
    setAttribute(Qt::WA_TranslucentBackground);
    setupUi();
    Win11Backdrop::applyToWidget(this, Win11Backdrop::Material::Mica, true);

    // Мягкие стеклянные звуки во всей программе (кнопки и переключатели)
    class AppGlassSoundFilter : public QObject {
    public:
        explicit AppGlassSoundFilter(QWidget* ownerWin) : QObject(ownerWin), m_win(ownerWin) {}
    protected:
        bool eventFilter(QObject* obj, QEvent* ev) override {
            if (ev->type() == QEvent::MouseButtonRelease) {
                auto* w = qobject_cast<QWidget*>(obj);
                if (w && w->window() == m_win && w->isEnabled()) {
                    const qint64 now = QDateTime::currentMSecsSinceEpoch();
                    if (now - m_lastMs >= 65) {
                        if (auto* cb = qobject_cast<QCheckBox*>(w)) {
                            m_lastMs = now;
                            const bool willBeOn = !cb->isChecked();
                            StereoAiWidget::playGlassSoundByKey(willBeOn ? "app_toggle_on" : "app_toggle_off", true);
                        } else if (auto* pb = qobject_cast<QPushButton*>(w)) {
                            if (!pb->text().contains("▶")) {
                                m_lastMs = now;
                                StereoAiWidget::playGlassSoundByKey("app_button", true);
                            }
                        }
                    }
                }
            }
            return QObject::eventFilter(obj, ev);
        }
    private:
        QWidget* m_win = nullptr;
        qint64 m_lastMs = 0;
    };
    qApp->installEventFilter(new AppGlassSoundFilter(this));

    // Фоновая автопроверка обновлений программы через 6 секунд после запуска
    QTimer::singleShot(6000, this, [this]() {
        if (AppUpdater::isAutoCheckEnabled()) {
            AppUpdater::checkForUpdatesAsync(this, true);
        }
    });
}

void MainWindow::setupUi() {
    m_compactView = true;

    auto* central = new QWidget(this);
    central->setStyleSheet(
        "QWidget { background: transparent; font-family: 'Segoe UI Variable', 'Segoe UI', sans-serif; color: #F3F3F3; }"
        "QScrollBar:vertical { background: transparent; width: 6px; margin: 2px 0; }"
        "QScrollBar::handle:vertical { background: rgba(255,255,255,0.22); border-radius: 3px; min-height: 28px; }"
        "QScrollBar::handle:vertical:hover { background: rgba(255,255,255,0.42); }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }"
        "QScrollBar:horizontal { background: transparent; height: 6px; margin: 0 2px; }"
        "QScrollBar::handle:horizontal { background: rgba(255,255,255,0.22); border-radius: 3px; min-width: 28px; }"
        "QScrollBar::handle:horizontal:hover { background: rgba(255,255,255,0.42); }"
        "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }"
        "QHeaderView::section { background-color: rgba(255,255,255,0.045); color: rgba(255,255,255,0.86); font-weight: 600; border: none; border-bottom: 1px solid rgba(255,255,255,0.08); border-right: 1px solid rgba(255,255,255,0.06); padding: 6px 8px; }"
        "QHeaderView::section:hover { background-color: rgba(255,255,255,0.09); color: #FFFFFF; }"
        "QLineEdit, QSpinBox, QComboBox { background-color: rgba(255,255,255,0.055); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.09); border-bottom: 1px solid rgba(255,255,255,0.28); border-radius: 5px; padding: 4px 8px; }"
        "QLineEdit:focus, QSpinBox:focus, QComboBox:focus { border-bottom: 2px solid #60CDFF; background-color: rgba(32,32,32,0.88); }"
        "QComboBox QAbstractItemView { background-color: #2C2C2C; color: #FFFFFF; border: 1px solid rgba(255,255,255,0.12); border-radius: 6px; selection-background-color: rgba(96,205,255,0.22); }"
        "QCheckBox { spacing: 8px; color: #F3F3F3; }"
        "QCheckBox::indicator { width: 17px; height: 17px; border-radius: 4px; border: 1px solid rgba(255,255,255,0.36); background: rgba(255,255,255,0.04); }"
        "QCheckBox::indicator:hover { border-color: #60CDFF; }"
        "QCheckBox::indicator:checked { background: #60CDFF; border-color: #60CDFF; }"
        "QToolTip { background-color: #2C2C2C; color: #FFFFFF; border: 1px solid rgba(255,255,255,0.12); border-radius: 6px; padding: 5px 9px; font-size: 11.5px; }"
    );
    setCentralWidget(central);

    auto* shellLayout = new QHBoxLayout(central);
    shellLayout->setContentsMargins(12, 12, 14, 12);
    shellLayout->setSpacing(12);

    // --- Левая навигационная панель (Windows 11 Fluent 2) ---
    m_sidebar = new QFrame(central);
    m_sidebar->setMinimumWidth(216);
    m_sidebar->setMaximumWidth(216);
    m_sidebar->setStyleSheet(
        "QFrame#sidebar { background-color: rgba(32, 32, 32, 0.72); "
        "border: 1px solid rgba(255, 255, 255, 0.075); border-radius: 10px; }"
    );
    m_sidebar->setObjectName("sidebar");

    auto* sideLayout = new QVBoxLayout(m_sidebar);
    sideLayout->setContentsMargins(8, 10, 8, 10);
    sideLayout->setSpacing(5);

    auto* brandRow = new QHBoxLayout();
    brandRow->setSpacing(8);

    auto* hamburgerBtn = new QPushButton(m_sidebar);
    hamburgerBtn->setIcon(makeFluentGlyphIcon("\uE700", QColor("#E2EAF6")));
    hamburgerBtn->setIconSize(QSize(16, 16));
    hamburgerBtn->setFixedSize(36, 34);
    hamburgerBtn->setCursor(Qt::PointingHandCursor);
    hamburgerBtn->setToolTip("Свернуть / развернуть меню");
    hamburgerBtn->setStyleSheet(
        "QPushButton { background: transparent; border: none; border-radius: 7px; }"
        "QPushButton:hover { background-color: rgba(255,255,255,0.10); }"
    );
    brandRow->addWidget(hamburgerBtn);

    auto* logoLbl = new QLabel(m_sidebar);
    const QString appDir = QCoreApplication::applicationDirPath();
    QPixmap logoPx(QFileInfo::exists(appDir + "/assets/app.png") ? appDir + "/assets/app.png" : QString());
    if (!logoPx.isNull()) {
        logoLbl->setPixmap(logoPx.scaled(26, 26, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    } else {
        logoLbl->setPixmap(makeFluentGlyphIcon("\uE950", QColor("#60CDFF")).pixmap(24, 24));
    }
    logoLbl->setStyleSheet("border: none; background: transparent;");
    brandRow->addWidget(logoLbl);

    auto* brandTextCol = new QVBoxLayout();
    brandTextCol->setSpacing(0);
    m_brandTitleLbl = new QLabel("StereoTweaker", m_sidebar);
    m_brandTitleLbl->setStyleSheet("color: #FFFFFF; font-size: 13.5px; font-weight: 700; border: none; background: transparent;");
    m_brandSubLbl = new QLabel("Win2027", m_sidebar);
    m_brandSubLbl->setStyleSheet("color: rgba(96,205,255,0.85); font-size: 10.5px; font-weight: 500; border: none; background: transparent;");
    brandTextCol->addWidget(m_brandTitleLbl);
    brandTextCol->addWidget(m_brandSubLbl);
    brandRow->addLayout(brandTextCol, 1);
    sideLayout->addLayout(brandRow);

    auto* sepLine = new QFrame(m_sidebar);
    sepLine->setFixedHeight(1);
    sepLine->setStyleSheet("background-color: rgba(255,255,255,0.08); border: none; margin: 4px 2px;");
    sideLayout->addWidget(sepLine);

    auto makeTabStyle = [](bool active) {
        if (active) {
            return QString(
                "QPushButton { text-align: left; background-color: rgba(255, 255, 255, 0.075); color: #FFFFFF; "
                "border: none; border-left: 3px solid #60CDFF; border-radius: 6px; "
                "padding: 7px 10px; font-size: 12.5px; font-weight: 600; }"
                "QPushButton:hover { background-color: rgba(255, 255, 255, 0.11); }"
            );
        }
        return QString(
            "QPushButton { text-align: left; background: transparent; color: rgba(255, 255, 255, 0.78); "
            "border: none; border-left: 3px solid transparent; border-radius: 6px; "
            "padding: 7px 10px; font-size: 12.5px; font-weight: 500; }"
            "QPushButton:hover { background-color: rgba(255, 255, 255, 0.06); color: #FFFFFF; }"
        );
    };

    const QStringList tabNames = {
        "Настройки системы",
        "Stereo Context",
        "Программы Win 11",
        "Stereo Clean Program",
        "Автозапуск",
        "Службы",
        "Stereo BinRAM",
        "Stereo Диспетчер",
        "Обновления",
        "Рекомендуемый софт",
        "Stereo Mod",
        "Stereo Agent",
        "StereoTalk",
        "Stereo Partition Disk",
        "Stereo Switcher",
        "Stereo Tree",
        "Stereo Quick Look"
    };
    const QStringList tabGlyphs = {
        "\uE713", "\uE8FD", "\uE71D", "\uE74D",
        "\uE7E8", "\uE9F9", "\uE74C", "\uE9D9",
        "\uE895", "\uE719", "\uE950", "\uE99A",
        "\uE720", "\uEDA2", "\uE765", "\uE8B7",
        "\uE890"
    };

    m_navButtons.resize(tabNames.size());
    for (int i = 0; i < tabNames.size(); ++i) {
        auto* btn = new QPushButton("  " + tabNames[i], m_sidebar);
        btn->setIcon(makeFluentGlyphIcon(tabGlyphs[i], i == 0 ? QColor("#60CDFF") : QColor("#C8D4E6")));
        btn->setIconSize(QSize(15, 15));
        btn->setMinimumHeight(33);
        btn->setToolTip(tabNames[i]);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setStyleSheet(makeTabStyle(i == 0));
        m_navButtons[i] = btn;
    }

    struct NavGroupDef {
        QString title;
        QString glyph;
        QString accent;
        QList<int> indices;
    };
    const QVector<NavGroupDef> navGroups = {
        {"Персонализация", "\uE790", "#60CDFF", {1, 10}},
        {"Система",        "\uE9D9", "#6CCB5F", {0, 4, 5, 7, 8}},
        {"Память",         "\uEDA2", "#F59E0B", {13, 15, 6}},
        {"Программы Win",  "\uE71D", "#B4A0FF", {2, 3, 9}},
        {"Помощник",       "\uE99A", "#24D37F", {11, 12, 14, 16}}
    };

    auto groupBtns = std::make_shared<QVector<QPushButton*>>();
    auto groupBoxes = std::make_shared<QVector<QWidget*>>();
    auto groupTitles = std::make_shared<QStringList>();

    auto setActiveGroup = [groupBtns, groupBoxes, navGroups](int gIdx) {
        for (int g = 0; g < groupBoxes->size(); ++g) {
            auto* box = (*groupBoxes)[g];
            const bool open = (g == gIdx);
            const int targetH = open ? box->sizeHint().height() : 0;
            if (open) box->setVisible(true);
            auto* anim = new QPropertyAnimation(box, "maximumHeight", box);
            anim->setDuration(320);
            anim->setEasingCurve(QEasingCurve::InOutCubic);
            anim->setStartValue(box->maximumHeight() > 1000 ? box->height() : box->maximumHeight());
            anim->setEndValue(targetH);
            if (!open) {
                QObject::connect(anim, &QPropertyAnimation::finished, box, [box]() {
                    if (box->maximumHeight() == 0) box->setVisible(false);
                });
            }
            anim->start(QAbstractAnimation::DeleteWhenStopped);
            const QString& acc = navGroups[g].accent;
            (*groupBtns)[g]->setStyleSheet(open
                ? QString("QPushButton { text-align: left; background-color: rgba(255,255,255,0.09); color: #FFFFFF; border: 1px solid %1; border-radius: 8px; padding: 7px 10px; font-size: 12px; font-weight: 700; }").arg(acc)
                : QString("QPushButton { text-align: left; background-color: rgba(255,255,255,0.035); color: rgba(255,255,255,0.82); border: 1px solid rgba(255,255,255,0.09); border-radius: 8px; padding: 7px 10px; font-size: 12px; font-weight: 600; } QPushButton:hover { background-color: rgba(255,255,255,0.08); color: #FFFFFF; }"));
        }
    };

    for (int g = 0; g < navGroups.size(); ++g) {
        const auto& grp = navGroups[g];
        auto* gBtn = new QPushButton("  " + grp.title, m_sidebar);
        gBtn->setIcon(makeFluentGlyphIcon(grp.glyph, QColor(grp.accent)));
        gBtn->setIconSize(QSize(16, 16));
        gBtn->setMinimumHeight(36);
        gBtn->setToolTip(grp.title);
        gBtn->setCursor(Qt::PointingHandCursor);
        sideLayout->addWidget(gBtn);
        groupBtns->append(gBtn);
        groupTitles->append(grp.title);

        auto* box = new QWidget(m_sidebar);
        box->setStyleSheet("background: transparent; border: none;");
        auto* bl = new QVBoxLayout(box);
        bl->setContentsMargins(10, 2, 0, 4);
        bl->setSpacing(2);
        for (int tabIdx : grp.indices) {
            if (tabIdx >= 0 && tabIdx < m_navButtons.size() && m_navButtons[tabIdx]) {
                bl->addWidget(m_navButtons[tabIdx]);
            }
        }
        box->setMaximumHeight(0);
        box->setVisible(false);
        sideLayout->addWidget(box);
        groupBoxes->append(box);

        connect(gBtn, &QPushButton::clicked, this, [this, g, grp, groupBoxes, setActiveGroup]() {
            const bool alreadyOpen = (*groupBoxes)[g]->isVisible() && (*groupBoxes)[g]->maximumHeight() > 0;
            setActiveGroup(alreadyOpen ? -1 : g);
            if (alreadyOpen) return;
            if (!grp.indices.isEmpty()) {
                const int cur = m_stack ? m_stack->currentIndex() : 0;
                if (!grp.indices.contains(cur) && m_navButtons[grp.indices.first()]) {
                    m_navButtons[grp.indices.first()]->click();
                }
            }
        });
    }
    setActiveGroup(0);

    sideLayout->addStretch();

    auto* sepBottom = new QFrame(m_sidebar);
    sepBottom->setFixedHeight(1);
    sepBottom->setStyleSheet("background-color: rgba(255,255,255,0.08); border: none; margin: 2px;");
    sideLayout->addWidget(sepBottom);

    auto* sendLogsSideBtn = new QPushButton("  Отправить логи", m_sidebar);
    sendLogsSideBtn->setIcon(makeFluentGlyphIcon("\uE724", QColor("#60CDFF")));
    sendLogsSideBtn->setIconSize(QSize(15, 15));
    sendLogsSideBtn->setToolTip("Скопировать журнал событий/ошибок в буфер обмена и открыть ссылку администратора");
    sendLogsSideBtn->setCursor(Qt::PointingHandCursor);
    sendLogsSideBtn->setStyleSheet(
        "QPushButton { text-align: left; background-color: rgba(96, 205, 255, 0.10); color: #60CDFF; "
        "border: 1px solid rgba(96, 205, 255, 0.28); border-radius: 7px; "
        "padding: 6px 10px; font-size: 12px; font-weight: 600; }"
        "QPushButton:hover { background-color: rgba(96, 205, 255, 0.20); }"
    );
    connect(sendLogsSideBtn, &QPushButton::clicked, this, [this]() {
        QDialog dlg(this);
        dlg.setWindowTitle("Журнал логов StereoTweaker Win2027");
        dlg.resize(760, 500);
        dlg.setStyleSheet("QDialog{background:#0E1524;color:#E6F2FF;}QLabel{color:#CFE9FF;}");
        auto* vl = new QVBoxLayout(&dlg);
        vl->setContentsMargins(16, 14, 16, 14);
        vl->setSpacing(10);
        auto* info = new QLabel("Файл: " + AppLogger::logFilePath(), &dlg);
        info->setStyleSheet("color:#8BA3C0;font-size:11.5px;");
        info->setTextInteractionFlags(Qt::TextSelectableByMouse);
        vl->addWidget(info);

        auto* view = new QTextBrowser(&dlg);
        view->setOpenExternalLinks(false);
        view->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        view->setStyleSheet("QTextBrowser{background:#080D17;color:#D8E8FA;border:1px solid rgba(96,205,255,0.28);border-radius:10px;padding:10px;font-family:Consolas,monospace;font-size:11.5px;}");
        view->setPlainText(AppLogger::tailText(120000));
        vl->addWidget(view, 1);

        auto* btns = new QHBoxLayout();
        auto* refreshBtn = new QPushButton("Обновить", &dlg);
        auto* copyBtn = new QPushButton("Копировать логи", &dlg);
        auto* sendBtn = new QPushButton("Отправить разработчику", &dlg);
        auto* closeBtn = new QPushButton("Закрыть", &dlg);
        refreshBtn->setStyleSheet("QPushButton{background:rgba(255,255,255,0.08);color:#fff;border:1px solid rgba(255,255,255,0.18);border-radius:8px;padding:7px 14px;}");
        copyBtn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.16);color:#60CDFF;border:1px solid rgba(96,205,255,0.38);border-radius:8px;padding:7px 14px;font-weight:600;}");
        sendBtn->setStyleSheet("QPushButton{background:#60CDFF;color:#001F2A;border:none;border-radius:8px;padding:7px 16px;font-weight:700;}");
        closeBtn->setStyleSheet(refreshBtn->styleSheet());
        btns->addWidget(refreshBtn);
        btns->addWidget(copyBtn);
        btns->addStretch();
        btns->addWidget(sendBtn);
        btns->addWidget(closeBtn);
        vl->addLayout(btns);

        connect(refreshBtn, &QPushButton::clicked, &dlg, [view]{ view->setPlainText(AppLogger::tailText(120000)); });
        connect(copyBtn, &QPushButton::clicked, &dlg, [view]{
            QApplication::clipboard()->setText(view->toPlainText());
        });
        connect(sendBtn, &QPushButton::clicked, &dlg, [this, &dlg]{
            QMessageBox::information(this, "Отправка логов", AppLogger::sendLogs());
            dlg.accept();
        });
        connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
        dlg.exec();
    });
    sideLayout->addWidget(sendLogsSideBtn);

    m_donateSideBtn = new QPushButton("  ☕ Купить нам кофе", m_sidebar);
    m_donateSideBtn->setIcon(makeFluentGlyphIcon("\uEB52", QColor("#FCE100")));
    m_donateSideBtn->setIconSize(QSize(15, 15));
    m_donateSideBtn->setToolTip("Поддержать проект StereoTipLab");
    m_donateSideBtn->setCursor(Qt::PointingHandCursor);
    m_donateSideBtn->setStyleSheet(
        "QPushButton { text-align: left; background-color: rgba(252, 225, 0, 0.12); color: #FCE100; "
        "border: 1px solid rgba(252, 225, 0, 0.30); border-radius: 7px; "
        "padding: 6px 10px; font-size: 12px; font-weight: 600; }"
        "QPushButton:hover { background-color: rgba(252, 225, 0, 0.22); }"
    );
    auto* appSettingsSideBtn = new QPushButton("  Настройки программы", m_sidebar);
    appSettingsSideBtn->setIcon(makeFluentGlyphIcon("\uE713", QColor("#60CDFF")));
    appSettingsSideBtn->setIconSize(QSize(15, 15));
    appSettingsSideBtn->setToolTip("Единые настройки программы: автозапуск с Windows, Stereo Agent, переводчик А⇄Я, Hermes");
    appSettingsSideBtn->setCursor(Qt::PointingHandCursor);
    appSettingsSideBtn->setStyleSheet(
        "QPushButton { text-align: left; background-color: rgba(96, 205, 255, 0.14); color: #DFF4FF; "
        "border: 1px solid rgba(96, 205, 255, 0.34); border-radius: 7px; "
        "padding: 6px 10px; font-size: 12px; font-weight: 600; }"
        "QPushButton:hover { background-color: rgba(96, 205, 255, 0.26); color: #FFFFFF; }"
    );
    connect(appSettingsSideBtn, &QPushButton::clicked, this, [this, makeTabStyle, tabGlyphs]() {
        switchTab(17);
        if (m_pageHeaderTitle) m_pageHeaderTitle->setText("Настройки программы");
        for (int k = 0; k < m_navButtons.size(); ++k) {
            m_navButtons[k]->setStyleSheet(makeTabStyle(false));
            m_navButtons[k]->setIcon(makeFluentGlyphIcon(tabGlyphs[k], QColor("#C8D4E6")));
        }
    });
    sideLayout->addWidget(appSettingsSideBtn);

    connect(m_donateSideBtn, &QPushButton::clicked, this, [this]() { openDonateDialog(); });
    sideLayout->addWidget(m_donateSideBtn);

    m_avExclSideBtn = new QPushButton("  Исключения АВ", m_sidebar);
    m_avExclSideBtn->setIcon(makeFluentGlyphIcon("\uEA18", QColor("#6CCB5F")));
    m_avExclSideBtn->setIconSize(QSize(15, 15));
    m_avExclSideBtn->setToolTip("Добавить программу или Windhawk в исключения Защитника Windows");
    m_avExclSideBtn->setCursor(Qt::PointingHandCursor);
    m_avExclSideBtn->setStyleSheet(
        "QPushButton { text-align: left; background-color: rgba(108, 203, 95, 0.12); color: #6CCB5F; "
        "border: 1px solid rgba(108, 203, 95, 0.30); border-radius: 7px; "
        "padding: 6px 10px; font-size: 12px; font-weight: 600; }"
        "QPushButton:hover { background-color: rgba(108, 203, 95, 0.22); }"
    );
    connect(m_avExclSideBtn, &QPushButton::clicked, this, [this]() { openDefenderExclusionsDialog(); });
    sideLayout->addWidget(m_avExclSideBtn);

    const bool isAdminNow = SystemTweaks::isRunningAsAdmin();
    m_statusBadge = new QPushButton(isAdminNow ? "● Администратор" : "▲ Ограничено (вкл. Админ)", m_sidebar);
    m_statusBadge->setCursor(isAdminNow ? Qt::ArrowCursor : Qt::PointingHandCursor);
    m_statusBadge->setToolTip(isAdminNow
        ? "Запущено с правами администратора — доступны все твики, службы, точки восстановления и реестр"
        : "Нажмите, чтобы в 1 клик перезапустить StereoTweaker от имени администратора");
    m_statusBadge->setStyleSheet(isAdminNow
        ? "QPushButton { background-color: rgba(108, 203, 95, 0.14); color: #6CCB5F; border: 1px solid rgba(108, 203, 95, 0.32); border-radius: 7px; padding: 5px 8px; font-size: 11px; font-weight: 600; }"
        : "QPushButton { background-color: rgba(252, 225, 0, 0.16); color: #FCE100; border: 1px solid rgba(252, 225, 0, 0.42); border-radius: 7px; padding: 5px 8px; font-size: 11px; font-weight: 700; } QPushButton:hover { background-color: rgba(252, 225, 0, 0.28); color: #FFFFFF; }");
    if (!isAdminNow) {
        connect(m_statusBadge, &QPushButton::clicked, this, &MainWindow::restartAsAdministrator);
    }
    sideLayout->addWidget(m_statusBadge);

    auto* versionLbl = new QLabel("v1.5.48", m_sidebar);
    versionLbl->setAlignment(Qt::AlignCenter);
    versionLbl->setToolTip("Версия StereoTweaker Win2027 (StereoTipLab)");
    versionLbl->setStyleSheet("color: rgba(255,255,255,0.48); font-size: 10.5px; font-weight: 600; letter-spacing: 0.8px; padding: 1px 0 2px 0; background: transparent; border: none;");
    sideLayout->addWidget(versionLbl);

    auto* checkAppUpdateBtn = new QPushButton("Проверить обновления", m_sidebar);
    checkAppUpdateBtn->setCursor(Qt::PointingHandCursor);
    checkAppUpdateBtn->setToolTip("Проверить свежую версию StereoTweaker Win2027 на GitHub");
    checkAppUpdateBtn->setStyleSheet(
        "QPushButton{background:rgba(255,255,255,0.05);color:#9FD8FF;border:1px solid rgba(96,205,255,0.22);border-radius:7px;padding:4px 8px;font-size:10.5px;font-weight:600;}"
        "QPushButton:hover{background:rgba(96,205,255,0.16);color:#FFFFFF;}");
    connect(checkAppUpdateBtn, &QPushButton::clicked, this, [this]() {
        AppUpdater::checkForUpdatesAsync(this, false);
    });
    sideLayout->addWidget(checkAppUpdateBtn);

    shellLayout->addWidget(m_sidebar);

    // --- Правая рабочая область ---
    auto* contentCol = new QVBoxLayout();
    contentCol->setContentsMargins(0, 0, 0, 0);
    contentCol->setSpacing(8);

    auto* headerBar = new QFrame(central);
    headerBar->setStyleSheet(
        "QFrame { background-color: rgba(255,255,255,0.035); border: 1px solid rgba(255,255,255,0.08); border-radius: 10px; }"
    );
    auto* hb = new QHBoxLayout(headerBar);
    hb->setContentsMargins(14, 7, 14, 7);
    hb->setSpacing(10);

    m_pageHeaderTitle = new QLabel(tabNames.first(), headerBar);
    m_pageHeaderTitle->setStyleSheet("color: #FFFFFF; font-size: 15px; font-weight: 600; border: none; background: transparent;");
    hb->addWidget(m_pageHeaderTitle, 1);

    const WinOsDetails osInfo = WinVersionInfo::current();
    m_osVersionBadge = new QLabel(osInfo.shortBadge(), headerBar);
    m_osVersionBadge->setToolTip(osInfo.fullSummary() + "\nПоддержка: Windows 11 21H2 / 22H2 / 23H2 / 24H2 / 25H2 / 26H2+");
    m_osVersionBadge->setStyleSheet(
        "color: #60CDFF; background-color: rgba(96,205,255,0.12); "
        "border: 1px solid rgba(96,205,255,0.28); border-radius: 7px; "
        "padding: 3px 9px; font-size: 11px; font-weight: 600;"
    );
    hb->addWidget(m_osVersionBadge);

    if (!SystemTweaks::isRunningAsAdmin()) {
        m_headerAdminBtn = new QPushButton("🛡 Права админа (1 клик)", headerBar);
        m_headerAdminBtn->setCursor(Qt::PointingHandCursor);
        m_headerAdminBtn->setToolTip("Перезапустить StereoTweaker Win2027 от имени администратора в один клик");
        m_headerAdminBtn->setStyleSheet(
            "QPushButton { color: #001F2A; background-color: #FCE100; border: none; border-radius: 7px; padding: 3px 10px; font-size: 11px; font-weight: 700; }"
            "QPushButton:hover { background-color: #FFF066; }"
        );
        connect(m_headerAdminBtn, &QPushButton::clicked, this, &MainWindow::restartAsAdministrator);
        hb->addWidget(m_headerAdminBtn);
    }

    m_headerRestoreBtn = new QPushButton("🛡 Восстановление", headerBar);
    m_headerRestoreBtn->setCursor(Qt::PointingHandCursor);
    m_headerRestoreBtn->setToolTip("Создать точку восстановления Windows или откатить систему (доступно со всех вкладок)");
    m_headerRestoreBtn->setStyleSheet(
        "QPushButton { color: #FCE100; background-color: rgba(252,225,0,0.12); "
        "border: 1px solid rgba(252,225,0,0.34); border-radius: 7px; padding: 3px 9px; font-size: 11px; font-weight: 600; }"
        "QPushButton:hover { background-color: rgba(252,225,0,0.24); color: #FFFFFF; }"
    );
    connect(m_headerRestoreBtn, &QPushButton::clicked, this, &MainWindow::openSystemRestoreDialog);
    hb->addWidget(m_headerRestoreBtn);

    m_selTranslator = new SelectionTranslator(this);
    m_headerTranslatorBtn = new QPushButton(m_selTranslator->isEnabled() ? "A⇄Я Перевод: ВКЛ" : "A⇄Я Перевод: ВЫКЛ", headerBar);
    m_headerTranslatorBtn->setCheckable(true);
    m_headerTranslatorBtn->setChecked(m_selTranslator->isEnabled());
    m_headerTranslatorBtn->setCursor(Qt::PointingHandCursor);
    m_headerTranslatorBtn->setToolTip("Глобальный переводчик выделенного текста поверх всех окон (появляется иконка у курсора)");
    auto syncTrBtnStyle = [this](bool on) {
        if (!m_headerTranslatorBtn) return;
        m_headerTranslatorBtn->setText(on ? "A⇄Я Перевод: ВКЛ" : "A⇄Я Перевод: ВЫКЛ");
        m_headerTranslatorBtn->setStyleSheet(on
            ? "QPushButton { color: #9BF08E; background-color: rgba(108,203,95,0.16); border: 1px solid rgba(108,203,95,0.40); border-radius: 7px; padding: 3px 8px; font-size: 11px; font-weight: 600; }"
            : "QPushButton { color: rgba(255,255,255,0.68); background-color: rgba(255,255,255,0.06); border: 1px solid rgba(255,255,255,0.14); border-radius: 7px; padding: 3px 8px; font-size: 11px; }");
    };
    syncTrBtnStyle(m_selTranslator->isEnabled());
    connect(m_headerTranslatorBtn, &QPushButton::toggled, this, [this](bool on) {
        if (m_selTranslator) m_selTranslator->setEnabled(on);
    });
    connect(m_selTranslator, &SelectionTranslator::enabledChanged, this, [this, syncTrBtnStyle](bool on) {
        if (m_headerTranslatorBtn && m_headerTranslatorBtn->isChecked() != on) {
            m_headerTranslatorBtn->blockSignals(true);
            m_headerTranslatorBtn->setChecked(on);
            m_headerTranslatorBtn->blockSignals(false);
        }
        syncTrBtnStyle(on);
        if (m_aiGlobalTrCheck && m_aiGlobalTrCheck->isChecked() != on) {
            m_aiGlobalTrCheck->blockSignals(true);
            m_aiGlobalTrCheck->setChecked(on);
            m_aiGlobalTrCheck->blockSignals(false);
        }
        if (m_trayToggleAct && m_trayToggleAct->isChecked() != on) {
            m_trayToggleAct->blockSignals(true);
            m_trayToggleAct->setChecked(on);
            m_trayToggleAct->blockSignals(false);
        }
        if (m_translatorTray) {
            m_translatorTray->setToolTip(on ? "StereoTweaker Переводчик — ВКЛ (ПКМ: меню, настройки, донат)"
                                            : "StereoTweaker Переводчик — ВЫКЛ");
        }
    });
    hb->addWidget(m_headerTranslatorBtn);

    // Иконка переводчика в системном трее Windows 11 (крупная, суперсэмплированная 256×256)
    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        m_translatorTray = new QSystemTrayIcon(StereoTalkEngine::createCrispTranslatorIcon(), this);
        m_translatorTray->setToolTip(m_selTranslator->isEnabled()
            ? "StereoTweaker Переводчик — ВКЛ (ПКМ: меню, настройки, донат)"
            : "StereoTweaker Переводчик — ВЫКЛ");

        auto* trayMenu = new QMenu(this);
        trayMenu->setStyleSheet(
            "QMenu { background-color: #1B212E; color: #FFFFFF; border: 1px solid rgba(96,205,255,0.40); border-radius: 8px; padding: 4px; }"
            "QMenu::item { padding: 6px 14px; border-radius: 5px; font-size: 12px; }"
            "QMenu::item:selected { background-color: rgba(96,205,255,0.24); }"
            "QMenu::separator { height: 1px; background: rgba(255,255,255,0.12); margin: 4px 8px; }"
        );
        m_trayToggleAct = trayMenu->addAction("Переводчик включён (выделение / копирование / вставка)");
        m_trayToggleAct->setCheckable(true);
        m_trayToggleAct->setChecked(m_selTranslator->isEnabled());
        connect(m_trayToggleAct, &QAction::toggled, this, [this](bool on) {
            if (m_selTranslator) m_selTranslator->setEnabled(on);
        });

        QAction* trayTrClipAct = trayMenu->addAction("Перевести буфер обмена сейчас");
        connect(trayTrClipAct, &QAction::triggered, this, [this]() {
            if (m_selTranslator) m_selTranslator->translateClipboardNow();
        });

        QAction* trayCfgAct = trayMenu->addAction("⚙ Настройки переводчика…");
        connect(trayCfgAct, &QAction::triggered, this, [this]() {
            if (m_selTranslator) m_selTranslator->openSettingsDialog(this);
        });

        QAction* traySwitcherOpenAct = trayMenu->addAction("⌨ Открыть Stereo Switcher…");
        connect(traySwitcherOpenAct, &QAction::triggered, this, [this]() {
            showNormal(); raise(); activateWindow();
            if (m_navButtons.size() > 14) m_navButtons[14]->click();
        });

        QMenu* procsSub = trayMenu->addMenu("📊 Процессы (Live)");
        procsSub->setStyleSheet(trayMenu->styleSheet());
        connect(procsSub, &QMenu::aboutToShow, this, [this, procsSub]() {
            procsSub->clear();
            auto list = ProcessManager::sampleProcesses();
            std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) {
                return a.workingSetBytes > b.workingSetBytes;
            });
            double ramMbSum = 0.0;
            const int lim = qMin(8, list.size());
            for (int i = 0; i < lim; ++i) {
                const double mb = list[i].workingSetBytes / (1024.0 * 1024.0);
                ramMbSum += mb;
                QAction* pa = procsSub->addAction(QString("%1 — %2 МБ  (CPU %3%)")
                    .arg(list[i].name).arg(mb, 0, 'f', 0).arg(list[i].cpuPercent, 0, 'f', 1));
                connect(pa, &QAction::triggered, this, [this]() {
                    showNormal(); raise(); activateWindow();
                    if (m_navButtons.size() > 7) m_navButtons[7]->click();
                });
            }
            procsSub->addSeparator();
            QAction* openProcs = procsSub->addAction(QString("Открыть все процессы (%1 шт.)").arg(list.size()));
            connect(openProcs, &QAction::triggered, this, [this]() {
                showNormal(); raise(); activateWindow();
                if (m_navButtons.size() > 7) m_navButtons[7]->click();
            });
        });

        trayMenu->addSeparator();

        QAction* trayDonateAct = trayMenu->addAction("☕ Купить нам кофе");
        connect(trayDonateAct, &QAction::triggered, this, [this]() {
            showNormal();
            raise();
            activateWindow();
            openDonateDialog();
        });

        QAction* trayOpenAct = trayMenu->addAction("Открыть StereoTweaker");
        connect(trayOpenAct, &QAction::triggered, this, [this]() {
            showNormal();
            raise();
            activateWindow();
        });

        trayMenu->addSeparator();

        QAction* trayQuitAct = trayMenu->addAction("Выход");
        connect(trayQuitAct, &QAction::triggered, qApp, &QCoreApplication::quit);

        m_translatorTray->setContextMenu(trayMenu);
        connect(m_translatorTray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
            if (reason == QSystemTrayIcon::DoubleClick) {
                showNormal();
                raise();
                activateWindow();
            }
        });
        m_translatorTray->show();
    }

    contentCol->addWidget(headerBar);

    m_stack = new QStackedWidget(central);
    m_stack->setStyleSheet("background: transparent;");
    m_stack->addWidget(createSystemSettingsTab());
    m_stack->addWidget(createContextMenuTab());
    m_stack->addWidget(createBuiltinAppsTab());
    m_stack->addWidget(createUninstallerTab());
    m_stack->addWidget(createStartupTab());
    m_stack->addWidget(createServicesTab());
    m_stack->addWidget(createCleanerBoostTab());
    m_stack->addWidget(createProcessesTab());
    m_stack->addWidget(createUpdatesTab());
    m_stack->addWidget(createRecommendedSoftTab());
    m_stereoTalkEngine = new StereoTalkEngine(this);
    m_stereoTalkIndicator = new StereoTalkIndicatorWidget();
    connect(m_stereoTalkEngine, &StereoTalkEngine::micLevelChanged, m_stereoTalkIndicator, &StereoTalkIndicatorWidget::setMicLevel);
    connect(m_stereoTalkEngine, &StereoTalkEngine::recordingElapsedChanged, m_stereoTalkIndicator, &StereoTalkIndicatorWidget::setElapsedMs);
    connect(m_stereoTalkIndicator, &StereoTalkIndicatorWidget::cancelRequested, m_stereoTalkEngine, &StereoTalkEngine::cancelRecording);
    connect(m_stereoTalkEngine, &StereoTalkEngine::translationPopupRequested, this, [this](const QString& txt) {
        if (m_selTranslator) m_selTranslator->translateTextNow(txt, QCursor::pos());
    });
    connect(m_stereoTalkEngine, &StereoTalkEngine::stateChanged, this, [this](StereoTalkEngine::State st, const QString& msg) {
        if (m_stereoTalkIndicator) m_stereoTalkIndicator->showState(st, msg);
        if (m_stereoTalkTray) {
            m_stereoTalkTray->setIcon(StereoTalkEngine::createCrispMicrophoneIcon(st == StereoTalkEngine::State::Recording));
            m_stereoTalkTray->setToolTip(st == StereoTalkEngine::State::Recording
                ? "StereoTalk — Идёт запись… (Esc — отмена)"
                : QString("StereoTalk (%1 • %2)").arg(m_stereoTalkEngine->hotkeyDisplayName(), m_stereoTalkEngine->activeModelShortName()));
        }
    });

    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        m_stereoTalkTray = new QSystemTrayIcon(StereoTalkEngine::createCrispMicrophoneIcon(false), this);
        m_stereoTalkTray->setToolTip(QString("StereoTalk (%1 • %2)").arg(m_stereoTalkEngine->hotkeyDisplayName(), m_stereoTalkEngine->activeModelShortName()));
        auto* stMenu = new QMenu(this);
        stMenu->setStyleSheet(
            "QMenu { background-color: #162028; color: #FFFFFF; border: 1px solid rgba(36,211,127,0.45); border-radius: 8px; padding: 4px; }"
            "QMenu::item { padding: 6px 14px; border-radius: 5px; font-size: 12px; }"
            "QMenu::item:selected { background-color: rgba(36,211,127,0.22); }"
            "QMenu::separator { height: 1px; background: rgba(255,255,255,0.12); margin: 4px 8px; }"
        );
        QAction* stRecAct = stMenu->addAction("● Начать / остановить диктовку");
        connect(stRecAct, &QAction::triggered, m_stereoTalkEngine, [this]() { m_stereoTalkEngine->toggleRecording(false); });
        QAction* stOpenAct = stMenu->addAction("Открыть StereoTalk");
        connect(stOpenAct, &QAction::triggered, this, [this]() {
            showNormal(); raise(); activateWindow();
            if (m_navButtons.size() > 12) m_navButtons[12]->click();
        });
        QAction* stCfgAct = stMenu->addAction("⚙ Настройки StereoTalk…");
        connect(stCfgAct, &QAction::triggered, this, [this]() {
            showNormal(); raise(); activateWindow();
            if (m_navButtons.size() > 12) m_navButtons[12]->click();
            if (m_stereoTalkWidget) m_stereoTalkWidget->openSettingsSubpage();
        });
        QAction* stHelpAct = stMenu->addAction("? Как пользоваться?");
        connect(stHelpAct, &QAction::triggered, this, [this]() {
            showNormal(); raise(); activateWindow();
            if (m_navButtons.size() > 12) m_navButtons[12]->click();
            if (m_stereoTalkWidget) m_stereoTalkWidget->openHelpSubpage();
        });
        stMenu->addSeparator();
        QAction* stQuitAct = stMenu->addAction("Выйти полностью");
        connect(stQuitAct, &QAction::triggered, qApp, &QCoreApplication::quit);
        m_stereoTalkTray->setContextMenu(stMenu);
        connect(m_stereoTalkTray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
            if (reason == QSystemTrayIcon::DoubleClick) {
                showNormal(); raise(); activateWindow();
                if (m_navButtons.size() > 12) m_navButtons[12]->click();
            } else if (reason == QSystemTrayIcon::Trigger) {
                m_stereoTalkEngine->toggleRecording(false);
            }
        });
        m_stereoTalkTray->show();
    }

    m_stereoTalkWidget = new StereoTalkWidget(m_stereoTalkEngine, this);
    m_stereoSwitcherEngine = new StereoSwitcherEngine(this);
    m_stereoSwitcherEngine->attachStereoTalk(m_stereoTalkEngine);
    if (m_selTranslator) m_selTranslator->attachSwitcher(m_stereoSwitcherEngine);
    m_stereoSwitcherWidget = new StereoSwitcherWidget(m_stereoSwitcherEngine, this);

    // Отдельная динамическая иконка Stereo Switcher в системном трее (RU / EN + меню как в Caramba Switcher)
    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        const QString initLang = StereoSwitcherEngine::currentForegroundLayoutCode();
        m_switcherTray = new QSystemTrayIcon(StereoSwitcherEngine::createCrispTrayIcon(initLang, m_stereoSwitcherEngine->isEnabled()), this);
        auto refreshSwitcherTray = [this]() {
            if (!m_switcherTray || !m_stereoSwitcherEngine) return;
            const QString lang = StereoSwitcherEngine::currentForegroundLayoutCode();
            const bool en = m_stereoSwitcherEngine->isEnabled();
            m_switcherTray->setIcon(StereoSwitcherEngine::createCrispTrayIcon(lang, en));
            m_switcherTray->setToolTip(QString("Stereo Switcher — %1 (%2)\nЛКМ: вкл./выкл. • Двойной клик: настройки")
                .arg(en ? "Автопереключение ВКЛ" : "Автопереключение ВЫКЛ", lang));
        };
        refreshSwitcherTray();

        auto* swMenu = new QMenu(this);
        swMenu->setStyleSheet(
            "QMenu { background-color: #161D2A; color: #FFFFFF; border: 1px solid rgba(56,189,248,0.42); border-radius: 8px; padding: 4px; }"
            "QMenu::item { padding: 6px 14px; border-radius: 5px; font-size: 12px; }"
            "QMenu::item:selected { background-color: rgba(56,189,248,0.22); }"
            "QMenu::separator { height: 1px; background: rgba(255,255,255,0.12); margin: 4px 8px; }"
        );
        QAction* swAutoAct = swMenu->addAction("✓ Автопереключение (Shift+Shift)");
        swAutoAct->setCheckable(true);
        swAutoAct->setChecked(m_stereoSwitcherEngine->isEnabled());
        connect(swAutoAct, &QAction::toggled, this, [this](bool on) {
            if (m_stereoSwitcherEngine) m_stereoSwitcherEngine->setEnabled(on);
        });

        QAction* swSingleAct = swMenu->addAction("Single Shift — смена раскладки");
        swSingleAct->setCheckable(true);
        swSingleAct->setChecked(m_stereoSwitcherEngine->settings().singleShiftSwitch);
        connect(swSingleAct, &QAction::toggled, this, [this](bool on) {
            if (!m_stereoSwitcherEngine) return;
            auto s = m_stereoSwitcherEngine->settings();
            s.singleShiftSwitch = on;
            m_stereoSwitcherEngine->updateSettings(s);
        });

        QAction* swAiAct = swMenu->addAction("✨ ИИ-корректор StereoTalk (Alt+Shift+F)");
        swAiAct->setCheckable(true);
        swAiAct->setChecked(m_stereoSwitcherEngine->settings().aiAssistEnabled);
        connect(swAiAct, &QAction::toggled, this, [this](bool on) {
            if (!m_stereoSwitcherEngine) return;
            auto s = m_stereoSwitcherEngine->settings();
            s.aiAssistEnabled = on;
            m_stereoSwitcherEngine->updateSettings(s);
        });

        QAction* swBadgeAct = swMenu->addAction("🔵 Круглый бейдж раскладки у курсора");
        swBadgeAct->setCheckable(true);
        swBadgeAct->setChecked(m_stereoSwitcherEngine->settings().showLayoutBadge);
        connect(swBadgeAct, &QAction::toggled, this, [this](bool on) {
            if (!m_stereoSwitcherEngine) return;
            auto s = m_stereoSwitcherEngine->settings();
            s.showLayoutBadge = on;
            m_stereoSwitcherEngine->updateSettings(s);
        });

        swMenu->addSeparator();
        QAction* swOpenAct = swMenu->addAction("⚙ Настройки Stereo Switcher");
        connect(swOpenAct, &QAction::triggered, this, [this]() {
            showNormal(); raise(); activateWindow();
            if (m_navButtons.size() > 14) m_navButtons[14]->click();
        });
        QAction* swQuitAct = swMenu->addAction("Выход");
        connect(swQuitAct, &QAction::triggered, qApp, &QCoreApplication::quit);

        m_switcherTray->setContextMenu(swMenu);
        connect(m_switcherTray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
            if (reason == QSystemTrayIcon::DoubleClick) {
                showNormal(); raise(); activateWindow();
                if (m_navButtons.size() > 14) m_navButtons[14]->click();
            } else if (reason == QSystemTrayIcon::Trigger && m_stereoSwitcherEngine) {
                m_stereoSwitcherEngine->switchForegroundLayout();
            }
        });
        connect(m_stereoSwitcherEngine, &StereoSwitcherEngine::layoutChanged, this, [refreshSwitcherTray](const QString&) {
            refreshSwitcherTray();
        });
        connect(m_stereoSwitcherEngine, &StereoSwitcherEngine::settingsChanged, this,
                [refreshSwitcherTray, swAutoAct, swSingleAct, swAiAct, swBadgeAct](const StereoSwitcherSettings& s) {
            swAutoAct->blockSignals(true);   swAutoAct->setChecked(s.enabled);              swAutoAct->blockSignals(false);
            swSingleAct->blockSignals(true); swSingleAct->setChecked(s.singleShiftSwitch);  swSingleAct->blockSignals(false);
            swAiAct->blockSignals(true);     swAiAct->setChecked(s.aiAssistEnabled);        swAiAct->blockSignals(false);
            swBadgeAct->blockSignals(true);  swBadgeAct->setChecked(s.showLayoutBadge);     swBadgeAct->blockSignals(false);
            refreshSwitcherTray();
        });
        m_switcherTray->show();
    }

    m_stereoTreeWidget = new StereoTreeWidget(this);
    m_stack->addWidget(createModsTab());
    m_stack->addWidget(createAiTab());
    m_stack->addWidget(m_stereoTalkWidget);
    m_stack->addWidget(createStereoOptimaizerTab());
    m_stack->addWidget(m_stereoSwitcherWidget);
    m_stack->addWidget(m_stereoTreeWidget);
    m_stack->addWidget(createQuickLookTab());
    m_stack->addWidget(createAppSettingsTab());
    m_tabLoadingOverlay = new CircularLoadingOverlay(m_stack);
    m_stack->installEventFilter(m_tabLoadingOverlay);
    setupRecycleBinTray();
    registerContextHotkeys();
    contentCol->addWidget(m_stack, 1);

    // Первый запуск: предупреждение о рисках и предложение создать точку восстановления
    QTimer::singleShot(450, this, &MainWindow::showFirstRunDisclaimerAndRestorePrompt);

    shellLayout->addLayout(contentCol, 1);

    // Анимация сворачивания / разворачивания левой панели
    connect(hamburgerBtn, &QPushButton::clicked, this, [this, tabNames, logoLbl, groupBtns, groupTitles]() {
        m_sidebarCollapsed = !m_sidebarCollapsed;
        int startW = m_sidebar->width();
        int endW = m_sidebarCollapsed ? 60 : 216;
        auto* animMin = new QPropertyAnimation(m_sidebar, "minimumWidth", m_sidebar);
        animMin->setDuration(320);
        animMin->setStartValue(startW);
        animMin->setEndValue(endW);
        animMin->setEasingCurve(QEasingCurve::InOutCubic);
        auto* animMax = new QPropertyAnimation(m_sidebar, "maximumWidth", m_sidebar);
        animMax->setDuration(320);
        animMax->setStartValue(startW);
        animMax->setEndValue(endW);
        animMax->setEasingCurve(QEasingCurve::InOutCubic);
        animMin->start(QAbstractAnimation::DeleteWhenStopped);
        animMax->start(QAbstractAnimation::DeleteWhenStopped);

        m_brandTitleLbl->setVisible(!m_sidebarCollapsed);
        m_brandSubLbl->setVisible(!m_sidebarCollapsed);
        logoLbl->setVisible(!m_sidebarCollapsed);
        for (int g = 0; g < groupBtns->size(); ++g) {
            (*groupBtns)[g]->setText(m_sidebarCollapsed ? QString() : ("  " + (*groupTitles)[g]));
        }
        for (int i = 0; i < m_navButtons.size(); ++i) {
            m_navButtons[i]->setText(m_sidebarCollapsed ? QString() : ("  " + tabNames[i]));
        }
        m_donateSideBtn->setText(m_sidebarCollapsed ? QString() : "  ☕ Купить нам кофе");
        m_avExclSideBtn->setText(m_sidebarCollapsed ? QString() : "  Исключения АВ");
        m_statusBadge->setText(m_sidebarCollapsed
            ? (SystemTweaks::isRunningAsAdmin() ? "●" : "▲")
            : (SystemTweaks::isRunningAsAdmin() ? "● Администратор" : "▲ Ограничено"));
    });

    for (int i = 0; i < m_navButtons.size(); ++i) {
        connect(m_navButtons[i], &QPushButton::clicked, this, [this, i, makeTabStyle, tabGlyphs, tabNames]() {
            switchTab(i);
            if (m_pageHeaderTitle) m_pageHeaderTitle->setText(tabNames[i]);
            for (int k = 0; k < m_navButtons.size(); ++k) {
                m_navButtons[k]->setStyleSheet(makeTabStyle(k == i));
                m_navButtons[k]->setIcon(makeFluentGlyphIcon(tabGlyphs[k], k == i ? QColor("#60CDFF") : QColor("#C8D4E6")));
            }
            if (m_procTimer) {
                if (i == 7) m_procTimer->start();
                else m_procTimer->stop();
            }
            // Отложенный запуск обновления после мгновенной отрисовки переключения вкладки
            QTimer::singleShot(0, this, [this, i]() {
                if (m_stack && m_stack->currentIndex() != i) return;
                if (i == 0) reloadSystemTweaksList();
                else if (i == 1) scanAndPopulateTree(true);
                else if (i == 2) reloadBuiltinAppsTable();
                else if (i == 3) reloadUninstallerTable(m_uninstSearchEdit ? m_uninstSearchEdit->text() : QString());
                else if (i == 4) reloadStartupTable();
                else if (i == 5) reloadServicesTable();
                else if (i == 6) refreshCleanerAndRam(false);
                else if (i == 7) refreshProcessesTable();
                else if (i == 8) reloadUpdatesStatus();
                else if (i == 9) reloadRecommendedSoftTable();
                else if (i == 10) reloadModsTable();
                else if (i == 11) { refreshAiStatus(); StereoAiWidget::instance().showWidget(); }
                else if (i == 12 && m_stereoTalkWidget) m_stereoTalkWidget->refreshAll();
                else if (i == 14 && m_stereoSwitcherWidget) m_stereoSwitcherWidget->refreshFromEngine();
            });
        });
    }

    applyCompactViewState();
    StereoQuickLookEngine::instance().start();
}

void MainWindow::showTabLoadingOverlay(int tabIndex, const QString& text) {
    m_loadingTabIndex = tabIndex;
    if (m_tabLoadingOverlay && m_stack && m_stack->currentIndex() == tabIndex) {
        m_tabLoadingOverlay->start(text);
    }
}

void MainWindow::hideTabLoadingOverlay(int tabIndex) {
    if (m_loadingTabIndex == tabIndex || tabIndex < 0) {
        m_loadingTabIndex = -1;
        if (m_tabLoadingOverlay) m_tabLoadingOverlay->stop();
    }
}

void MainWindow::switchTab(int index) {
    if (!m_stack || index < 0 || index >= m_stack->count()) return;
    if (m_stack->currentIndex() == index) return;

    StereoAiWidget::playGlassSoundByKey("app_tab", true);
    m_stack->setCurrentIndex(index);
    if (m_tabLoadingOverlay) {
        if (m_loadingTabIndex == index) {
            m_tabLoadingOverlay->raise();
            m_tabLoadingOverlay->show();
        } else {
            m_tabLoadingOverlay->hide();
        }
    }
    if (QWidget* next = m_stack->currentWidget()) {
        if (AppI18n::isEnglish()) {
            AppI18n::translateWidgetTree(next);
        }
        auto* eff = qobject_cast<QGraphicsOpacityEffect*>(next->graphicsEffect());
        if (!eff) {
            eff = new QGraphicsOpacityEffect(next);
            next->setGraphicsEffect(eff);
        }
        auto* fade = new QPropertyAnimation(eff, "opacity", next);
        fade->setDuration(210);
        fade->setStartValue(0.72);
        fade->setEasingCurve(QEasingCurve::OutCubic);
        fade->setEndValue(1.0);
        fade->setEasingCurve(QEasingCurve::OutCubic);
        fade->start(QAbstractAnimation::DeleteWhenStopped);
    }
}

QWidget* MainWindow::createSystemSettingsTab() {
    auto* page = new QWidget(this);
    page->setStyleSheet("background: transparent;");

    auto* root = new QVBoxLayout(page);
    root->setContentsMargins(0, 4, 0, 0);
    root->setSpacing(10);

    auto* headerRow = new QHBoxLayout();
    const WinOsDetails curOsSys = WinVersionInfo::current();
    auto* titleLbl = new QLabel(QString("Настройки системы %1").arg(curOsSys.isWin11() ? "Windows 11" : "Windows 10"), page);
    titleLbl->setStyleSheet("color: #FFFFFF; font-size: 20px; font-weight: 600;");

    m_sysOsCompatOnlyCheck = new QCheckBox(
        QString("Только для %1").arg(curOsSys.isWin11() ? "Win 11" : "Win 10"), page);
    m_sysOsCompatOnlyCheck->setChecked(true);
    m_sysOsCompatOnlyCheck->setToolTip("Скрывать параметры, предназначенные только для другой версии Windows (Win 10 / Win 11).");
    m_sysOsCompatOnlyCheck->setStyleSheet("color: #60CDFF; font-size: 12px; font-weight: 600; margin-right: 10px;");

    auto* restartBtn = new PillExpandButton(makeFluentGlyphIcon("\uE777", QColor("#E2E8F0")), "Перезапустить Проводник", QColor("#94A3B8"), page);
    restartBtn->setCompactHeight(34);
    headerRow->addWidget(titleLbl, 1);
    headerRow->addWidget(m_sysOsCompatOnlyCheck);
    headerRow->addWidget(restartBtn);
    root->addLayout(headerRow);

    auto* splitRow = new QHBoxLayout();
    splitRow->setSpacing(12);



    m_sysCatTree = new QTreeWidget(page);
    m_sysCatTree->setHeaderHidden(true);
    m_sysCatTree->setAnimated(true);
    m_sysCatTree->setFixedWidth(210);
    m_sysCatTree->setStyleSheet(
        "QTreeWidget { background-color: rgba(255,255,255,0.045); color: #FFFFFF; "
        "border: 1px solid rgba(255,255,255,0.10); border-radius: 8px; padding: 6px; font-size: 12.5px; }"
        "QTreeWidget::item { padding: 5px 4px; }"
        "QTreeWidget::item:selected { background-color: rgba(96,205,255,0.22); border-radius: 4px; }"
    );

    auto* allRoot = new QTreeWidgetItem(m_sysCatTree, {"Все категории"});
    QStringList cats = {"UAC и безопасность", "Защитник Windows", "Панель задач", "Проводник", "Оформление", "Игры", "Производительность", "Питание", "Рабочий стол", "Виджеты", "Контекстное меню", "Файловая система", "Ярлыки", "Конфиденциальность", "Реклама", "Буфер обмена"};
    for (const QString& c : cats) new QTreeWidgetItem(allRoot, {c});
    allRoot->setExpanded(true);
    m_sysCatTree->setCurrentItem(allRoot);
    splitRow->addWidget(m_sysCatTree);

    auto* scrollArea = new QScrollArea(page);
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    scrollArea->setStyleSheet("background: transparent;");

    auto* container = new QWidget(scrollArea);
    container->setStyleSheet("background: transparent;");
    m_sysCardsLayout = new QVBoxLayout(container);
    m_sysCardsLayout->setContentsMargins(0, 0, 6, 0);
    m_sysCardsLayout->setSpacing(8);
    scrollArea->setWidget(container);
    splitRow->addWidget(scrollArea, 1);

    root->addLayout(splitRow, 1);

    m_sysFeedbackLabel = new QLabel(page);
    m_sysFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 12px;");
    root->addWidget(m_sysFeedbackLabel);

    connect(restartBtn, &QAbstractButton::clicked, this, [this]() {
        ContextMenuEditor::restartExplorer();
        m_sysFeedbackLabel->setText("Проводник перезапущен.");
    });

    connect(m_sysCatTree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* cur, QTreeWidgetItem*) {
        if (!cur) return;
        QString txt = cur->text(0);
        reloadSystemTweaksList(txt == "Все категории" ? QString() : txt);
    });
    connect(m_sysOsCompatOnlyCheck, &QCheckBox::toggled, this, [this](bool) {
        QString txt = m_sysCatTree && m_sysCatTree->currentItem() ? m_sysCatTree->currentItem()->text(0) : QString();
        reloadSystemTweaksList(txt == "Все категории" ? QString() : txt);
    });

    reloadSystemTweaksList();
    return page;
}

void MainWindow::reloadSystemTweaksList(const QString& categoryFilter) {
    if (!m_sysCardsLayout) return;
    m_systemTweaks = SystemTweaks::loadAllTweaks();
    const WinOsDetails curOs = WinVersionInfo::current();
    const bool filterCompat = m_sysOsCompatOnlyCheck && m_sysOsCompatOnlyCheck->isChecked();

    QLayoutItem* item;
    while ((item = m_sysCardsLayout->takeAt(0)) != nullptr) {
        delete item->widget();
        delete item;
    }

    int hiddenByOs = 0;
    for (int i = 0; i < m_systemTweaks.size(); ++i) {
        const auto& t = m_systemTweaks[i];
        if (!categoryFilter.isEmpty() && t.category != categoryFilter) continue;

        const bool isOtherOs = (t.osSupport == "win11" && !curOs.isWin11()) ||
                               (t.osSupport == "win10" && !curOs.isWin10());
        if (filterCompat && isOtherOs) {
            ++hiddenByOs;
            continue;
        }

        auto* card = new QFrame(this);
        card->setStyleSheet(
            isOtherOs
                ? "QFrame { background-color: rgba(255,196,60,0.045); border: 1px solid rgba(255,196,60,0.22); border-radius: 8px; }"
                : "QFrame { background-color: rgba(255,255,255,0.055); border: 1px solid rgba(255,255,255,0.09); border-radius: 8px; }"
                  "QFrame:hover { border-color: rgba(96,205,255,0.28); }"
        );
        auto* cardCol = new QVBoxLayout(card);
        cardCol->setContentsMargins(12, 6, 12, 6);
        cardCol->setSpacing(0);

        auto* row = new QHBoxLayout();
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(10);

        auto* expandBtn = new QPushButton(QString("▸  %1").arg(t.title), card);
        expandBtn->setCheckable(true);
        expandBtn->setCursor(Qt::PointingHandCursor);
        expandBtn->setStyleSheet(
            QString("QPushButton { text-align: left; color: %1; font-size: 13px; font-weight: 600; "
                    "border: none; background: transparent; padding: 4px 2px; }"
                    "QPushButton:hover { color: #7AD6FF; }")
                .arg(isOtherOs ? "rgba(255,255,255,0.62)" : "#FFFFFF")
        );

        QLabel* osBadge = nullptr;
        if (t.osSupport == "win11" || t.osSupport == "win10") {
            const bool is11 = (t.osSupport == "win11");
            osBadge = new QLabel(is11 ? (isOtherOs ? "⚠ Только Win 11" : "Win 11")
                                      : (isOtherOs ? "⚠ Только Win 10" : "Win 10"), card);
            const QString cHex = isOtherOs ? "#FBBF24" : (is11 ? "#A78BFA" : "#2DD4BF");
            const QString cBg  = isOtherOs ? "rgba(251,191,36,0.14)" : (is11 ? "rgba(167,139,250,0.16)" : "rgba(45,212,191,0.16)");
            osBadge->setStyleSheet(
                QString("color: %1; font-size: 10.5px; font-weight: 600; background: %2; "
                        "border: 1px solid %1; border-radius: 10px; padding: 2px 7px;").arg(cHex, cBg)
            );
            osBadge->setToolTip(isOtherOs
                ? QString("Этот параметр предназначен для %1 и может не работать в вашей текущей ОС.").arg(is11 ? "Windows 11" : "Windows 10")
                : QString("Специальный параметр для %1.").arg(is11 ? "Windows 11" : "Windows 10"));
        }

        auto* catBadge = new QLabel(t.category, card);
        catBadge->setStyleSheet(
            "color: #60CDFF; font-size: 11px; background: rgba(96,205,255,0.12); "
            "border: 1px solid rgba(96,205,255,0.24); border-radius: 10px; padding: 2px 8px;"
        );

        auto* toggle = new Win11ToggleSwitch(card);
        toggle->setCheckedInstant(t.isEnabled);

        auto* detailsWrap = new QWidget(card);
        detailsWrap->setStyleSheet("background: transparent; border: none;");
        auto* detLay = new QVBoxLayout(detailsWrap);
        detLay->setContentsMargins(20, 6, 8, 6);
        detLay->setSpacing(3);

        auto* descLbl = new QLabel(t.description, detailsWrap);
        descLbl->setWordWrap(true);
        descLbl->setStyleSheet("color: rgba(255,255,255,0.84); font-size: 12px; border: none; background: transparent;");

        auto* detailLbl = new QLabel(
            QString("<span style='color:#6CCB5F;'>Зачем нужно:</span> %1<br>"
                    "<span style='color:#FCE100;'>Последствия отключения:</span> %2").arg(t.whyNeeded, t.consequences), detailsWrap);
        detailLbl->setWordWrap(true);
        detailLbl->setStyleSheet("color: rgba(255,255,255,0.68); font-size: 11.5px; border: none; background: transparent;");
        detLay->addWidget(descLbl);
        detLay->addWidget(detailLbl);

        detailsWrap->setMaximumHeight(0);
        detailsWrap->setVisible(false);

        const QString titleSnap = t.title;
        connect(expandBtn, &QPushButton::toggled, this, [expandBtn, detailsWrap, titleSnap](bool open) {
            expandBtn->setText(QString("%1  %2").arg(open ? "▾" : "▸", titleSnap));
            int targetH = open ? qMax(54, detailsWrap->sizeHint().height() + 8) : 0;
            if (open) detailsWrap->setVisible(true);
            auto* anim = new QPropertyAnimation(detailsWrap, "maximumHeight", detailsWrap);
            anim->setDuration(200);
            anim->setEasingCurve(QEasingCurve::OutCubic);
            anim->setStartValue(detailsWrap->maximumHeight());
            anim->setEndValue(targetH);
            if (!open) {
                QObject::connect(anim, &QPropertyAnimation::finished, detailsWrap, [detailsWrap]() {
                    if (detailsWrap->maximumHeight() == 0) detailsWrap->setVisible(false);
                });
            }
            anim->start(QAbstractAnimation::DeleteWhenStopped);
        });

        connect(toggle, &QAbstractButton::toggled, this, [this, i, toggle, isOtherOs](bool checked) {
            if (i < 0 || i >= m_systemTweaks.size()) return;
            if (isOtherOs) {
                const QString targetOs = (m_systemTweaks[i].osSupport == "win11") ? "Windows 11" : "Windows 10";
                auto ans = QMessageBox::warning(this, "Несовместимый параметр",
                    QString("Параметр «%1» предназначен для %2.\nНа вашей текущей версии Windows он может не дать эффекта.\n\nВсё равно применить?")
                        .arg(m_systemTweaks[i].title, targetOs),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
                if (ans != QMessageBox::Yes) {
                    toggle->setCheckedInstant(!checked);
                    return;
                }
            }
            if (!promptRestoreBeforeCriticalChange(QString("Изменение системного параметра «%1»").arg(m_systemTweaks[i].title))) {
                toggle->setCheckedInstant(!checked);
                return;
            }
            QString err;
            if (!SystemTweaks::setTweakEnabled(m_systemTweaks[i], checked, &err)) {
                toggle->setCheckedInstant(!checked);
                m_sysFeedbackLabel->setStyleSheet("color: #FF99A4; font-size: 12px;");
                m_sysFeedbackLabel->setText(err);
                return;
            }
            m_sysFeedbackLabel->setStyleSheet("color: #6CCB5F; font-size: 12px;");
            m_sysFeedbackLabel->setText(QString("Параметр «%1» %2.").arg(m_systemTweaks[i].title, checked ? "включён" : "отключён"));
        });

        row->addWidget(expandBtn, 1);
        if (osBadge) row->addWidget(osBadge);
        row->addWidget(catBadge);
        cardCol->addLayout(row);
        cardCol->addWidget(detailsWrap);
        if (t.isCustom) {
            auto* delTweakBtn = new QPushButton(card);
            delTweakBtn->setIcon(makeFluentGlyphIcon("\uE74D", QColor("#FF99A4")));
            delTweakBtn->setIconSize(QSize(14, 14));
            delTweakBtn->setFixedSize(30, 30);
            delTweakBtn->setCursor(Qt::PointingHandCursor);
            delTweakBtn->setToolTip("Удалить пользовательский твик");
            delTweakBtn->setStyleSheet(
                "QPushButton { background-color: rgba(255,110,125,0.14); border: 1px solid rgba(255,110,125,0.32); border-radius: 6px; }"
                "QPushButton:hover { background-color: rgba(255,110,125,0.28); }"
            );
            QString tid = t.id;
            QString ttitle = t.title;
            connect(delTweakBtn, &QPushButton::clicked, this, [this, tid, ttitle, categoryFilter]() {
                if (QMessageBox::question(this, "Удалить твик", QString("Удалить пользовательский твик «%1»?").arg(ttitle)) == QMessageBox::Yes) {
                    QString err;
                    if (SystemTweaks::removeCustomTweak(tid, &err)) {
                        reloadSystemTweaksList(categoryFilter);
                        m_sysFeedbackLabel->setStyleSheet("color: #FCE100; font-size: 12px;");
                        m_sysFeedbackLabel->setText("Пользовательский твик удалён.");
                    } else {
                        m_sysFeedbackLabel->setStyleSheet("color: #FF99A4; font-size: 12px;");
                        m_sysFeedbackLabel->setText(err);
                    }
                }
            });
            row->addWidget(delTweakBtn);
        }
        row->addWidget(toggle, 0, Qt::AlignVCenter);
        m_sysCardsLayout->addWidget(card);
    }

    m_sysCardsLayout->addStretch();
}

QWidget* MainWindow::createContextMenuTab() {
    auto* page = new QWidget(this);
    page->setStyleSheet("background: transparent;");

    auto* root = new QVBoxLayout(page);
    root->setContentsMargins(0, 4, 0, 0);
    root->setSpacing(8);

    QString ctrlStyle =
        "QLineEdit, QComboBox { background-color: rgba(255,255,255,0.06); color: #FFFFFF; "
        "border: 1px solid rgba(255,255,255,0.14); border-radius: 6px; padding: 5px 8px; font-size: 12px; }";
    QString btnStyle =
        "QPushButton { background-color: rgba(255,255,255,0.08); color: #FFFFFF; "
        "border: 1px solid rgba(255,255,255,0.14); border-radius: 6px; padding: 5px 9px; font-size: 11.5px; }"
        "QPushButton:hover { background-color: rgba(255,255,255,0.15); }"
        "QPushButton:disabled { color: rgba(255,255,255,0.30); background-color: rgba(255,255,255,0.03); }";
    QString dangerBtnStyle =
        "QPushButton { background-color: rgba(255,110,125,0.16); color: #FF99A4; "
        "border: 1px solid rgba(255,110,125,0.35); border-radius: 6px; padding: 5px 9px; font-size: 11.5px; }"
        "QPushButton:hover { background-color: rgba(255,110,125,0.28); }"
        "QPushButton:disabled { color: rgba(255,255,255,0.26); border-color: rgba(255,255,255,0.08); background-color: transparent; }";
    QString primaryBtnStyle =
        "QPushButton { background-color: #60CDFF; color: #001F2A; border: none; "
        "border-radius: 6px; padding: 5px 11px; font-size: 11.5px; font-weight: 600; }"
        "QPushButton:hover { background-color: #7AD6FF; }"
        "QPushButton:disabled { color: rgba(0,31,42,0.45); background-color: rgba(96,205,255,0.32); }";

    // === 1. Верхняя панель управления видом меню и целью ===
    auto* topBar = new QHBoxLayout();
    topBar->setSpacing(6);

    auto* layerLbl = new QLabel("Вид:", page);
    layerLbl->setStyleSheet("color: rgba(255,255,255,0.78); font-size: 12px; font-weight: 600;");
    m_viewModeCombo = new QComboBox(page);
    m_viewModeCombo->addItem("Меню Windows 11 (основное)", static_cast<int>(MenuViewLayer::ModernWin11));
    m_viewModeCombo->addItem("Классическое меню (полное)", static_cast<int>(MenuViewLayer::ClassicFull));
    m_viewModeCombo->addItem("Все пункты (включая скрытые)", static_cast<int>(MenuViewLayer::AllEntries));
    m_viewModeCombo->setCurrentIndex(ContextMenuEditor::isClassicMenuForced() ? 1 : 0);
    m_viewModeCombo->setStyleSheet(ctrlStyle);

    auto* targetLbl = new QLabel("Где показывать:", page);
    targetLbl->setStyleSheet("color: rgba(255,255,255,0.72); font-size: 11.5px; font-weight: 600;");
    m_targetCombo = new QComboBox(page);
    m_targetCombo->addItem("Фон рабочего стола", static_cast<int>(ContextTarget::DesktopBackground));
    m_targetCombo->addItem("Пустое место в папке", static_cast<int>(ContextTarget::FolderBackground));
    m_targetCombo->addItem("При клике на папку", static_cast<int>(ContextTarget::Folders));
    m_targetCombo->addItem("При клике на любой файл", static_cast<int>(ContextTarget::AllFiles));
    m_targetCombo->addItem("Конкретный тип файла (.ext)", static_cast<int>(ContextTarget::FileExtension));
    m_targetCombo->setStyleSheet(ctrlStyle);
    m_targetCombo->setFixedWidth(185);

    m_quickExtCombo = new QComboBox(page);
    m_quickExtCombo->addItems({".txt", ".png", ".jpg", ".mp4", ".zip", ".rar", ".exe", ".pdf", ".py", ".psd"});
    m_quickExtCombo->setFixedWidth(68);
    m_quickExtCombo->setStyleSheet(ctrlStyle);
    m_quickExtCombo->setVisible(false);

    m_filePathEdit = new QLineEdit(".txt", page);
    m_filePathEdit->setFixedWidth(92);
    m_filePathEdit->setStyleSheet(ctrlStyle);
    m_filePathEdit->setVisible(false);

    m_globalClassicToggleBtn = new QPushButton(page);
    auto refreshGlobalModeBtn = [this, btnStyle, primaryBtnStyle]() {
        bool forced = ContextMenuEditor::isClassicMenuForced();
        m_globalClassicToggleBtn->setText(forced ? "✓ Классическое меню (вернуть Win 11)" : "Включить классическое меню");
        m_globalClassicToggleBtn->setStyleSheet(forced ? primaryBtnStyle : btnStyle);
        m_globalClassicToggleBtn->setToolTip("Глобально переключает меню Проводника Windows 11 между современным и классическим");
    };
    refreshGlobalModeBtn();

    auto* restartExpBtn = new QPushButton("Перезапустить Проводник", page);
    restartExpBtn->setStyleSheet(btnStyle);

    topBar->addWidget(layerLbl);
    topBar->addWidget(m_viewModeCombo, 1);
    topBar->addWidget(targetLbl);
    topBar->addWidget(m_targetCombo);
    topBar->addWidget(m_quickExtCombo);
    topBar->addWidget(m_filePathEdit);
    topBar->addWidget(m_globalClassicToggleBtn);
    topBar->addWidget(restartExpBtn);
    root->addLayout(topBar);

    // === 1.5 Быстрые пакетные пресеты + Сохранение/Загрузка своих конфигураций ===
    auto* ctxQuickBar = new QHBoxLayout();
    ctxQuickBar->setSpacing(6);
    auto* ctxQuickLbl = new QLabel("Готовые наборы:", page);
    ctxQuickLbl->setStyleSheet("color: rgba(255,255,255,0.72); font-size: 11.5px; font-weight: 600;");
    auto* ctxPresetClassicBtn = new QPushButton("⚡ Классика + Профи", page);
    ctxPresetClassicBtn->setCursor(Qt::PointingHandCursor);
    ctxPresetClassicBtn->setStyleSheet(btnStyle);
    auto* ctxPresetCleanBtn = new QPushButton("✨ Чистое Win 11", page);
    ctxPresetCleanBtn->setCursor(Qt::PointingHandCursor);
    ctxPresetCleanBtn->setStyleSheet(btnStyle);
    auto* ctxPresetDevBtn = new QPushButton("🛠 Всё для разработки", page);
    ctxPresetDevBtn->setCursor(Qt::PointingHandCursor);
    ctxPresetDevBtn->setStyleSheet(btnStyle);

    auto* cfgLbl = new QLabel("Конфигурации:", page);
    cfgLbl->setStyleSheet("color: #9FD8FF; font-size: 11.5px; font-weight: 600; margin-left: 8px;");
    m_ctxConfigCombo = new QComboBox(page);
    m_ctxConfigCombo->setStyleSheet(ctrlStyle);
    m_ctxConfigCombo->setMinimumWidth(140);
    auto* cfgSaveBtn = new QPushButton("💾 Сохранить", page);
    cfgSaveBtn->setCursor(Qt::PointingHandCursor);
    cfgSaveBtn->setStyleSheet(primaryBtnStyle);
    auto* cfgLoadBtn = new QPushButton("📂 Загрузить", page);
    cfgLoadBtn->setCursor(Qt::PointingHandCursor);
    cfgLoadBtn->setStyleSheet(btnStyle);
    auto* cfgDelBtn = new QPushButton("🗑", page);
    cfgDelBtn->setToolTip("Удалить выбранную конфигурацию");
    cfgDelBtn->setCursor(Qt::PointingHandCursor);
    cfgDelBtn->setStyleSheet(dangerBtnStyle);

    ctxQuickBar->addWidget(ctxQuickLbl);
    ctxQuickBar->addWidget(ctxPresetClassicBtn);
    ctxQuickBar->addWidget(ctxPresetDevBtn);
    ctxQuickBar->addWidget(ctxPresetCleanBtn);
    ctxQuickBar->addStretch();
    ctxQuickBar->addWidget(cfgLbl);
    ctxQuickBar->addWidget(m_ctxConfigCombo);
    ctxQuickBar->addWidget(cfgSaveBtn);
    ctxQuickBar->addWidget(cfgLoadBtn);
    ctxQuickBar->addWidget(cfgDelBtn);
    root->addLayout(ctxQuickBar);

    reloadContextConfigsCombo();
    connect(cfgSaveBtn, &QPushButton::clicked, this, &MainWindow::saveContextConfigDialog);
    connect(cfgLoadBtn, &QPushButton::clicked, this, [this, refreshGlobalModeBtn]() {
        loadSelectedContextConfig();
        refreshGlobalModeBtn();
    });
    connect(cfgDelBtn, &QPushButton::clicked, this, &MainWindow::deleteSelectedContextConfig);

    connect(ctxPresetClassicBtn, &QPushButton::clicked, this, [this, refreshGlobalModeBtn]() {
        ContextMenuEditor::setClassicMenuForced(true);
        refreshGlobalModeBtn();
        for (int i = 0; i < qMin(3, m_presets.size()); ++i) {
            ContextMenuPresets::setPresetEnabled(m_presets[i], true, nullptr);
            if (m_presetsCombo && i < m_presetsCombo->count()) m_presetsCombo->setItemText(i, "✓ " + m_presets[i].title);
        }
        scanAndPopulateTree(true);
    });
    connect(ctxPresetDevBtn, &QPushButton::clicked, this, [this]() {
        for (int i = 0; i < m_presets.size(); ++i) {
            ContextMenuPresets::setPresetEnabled(m_presets[i], true, nullptr);
            if (m_presetsCombo && i < m_presetsCombo->count()) m_presetsCombo->setItemText(i, "✓ " + m_presets[i].title);
        }
        scanAndPopulateTree(true);
    });
    connect(ctxPresetCleanBtn, &QPushButton::clicked, this, [this, refreshGlobalModeBtn]() {
        ContextMenuEditor::setClassicMenuForced(false);
        refreshGlobalModeBtn();
        for (int i = 0; i < m_presets.size(); ++i) {
            ContextMenuPresets::setPresetEnabled(m_presets[i], false, nullptr);
            if (m_presetsCombo && i < m_presetsCombo->count()) m_presetsCombo->setItemText(i, "+ " + m_presets[i].title);
        }
        scanAndPopulateTree(true);
    });

    // === 2. Интерактивная песочница (ПКМ по фейковым файлам / папке / фону!) ===
    m_sandboxWidget = new ContextMenuSandboxWidget(page);
    m_sandboxWidget->setCurrentLayer(currentMenuLayer());
    m_sandboxWidget->setSelectedTarget(currentTarget(), currentFileOrExt());
    root->addWidget(m_sandboxWidget);

    // === 3. Основная рабочая область: Список (слева) + Гибкий инспектор / Пресеты (справа) ===
    auto* workspace = new QHBoxLayout();
    workspace->setSpacing(12);

    auto* leftCol = new QVBoxLayout();
    leftCol->setSpacing(6);

    m_entriesTree = new QTreeWidget(page);
    m_entriesTree->setColumnCount(4);
    m_entriesTree->setHeaderLabels({"Пункт меню", "Вид / Тип", "Порядок и разделители", "Клавиша / Источник"});
    m_entriesTree->header()->setSectionResizeMode(QHeaderView::Interactive);
    m_entriesTree->header()->setStretchLastSection(true);
    m_entriesTree->setColumnWidth(0, 235);
    m_entriesTree->setColumnWidth(1, 118);
    m_entriesTree->setColumnWidth(2, 130);
    m_entriesTree->setColumnWidth(3, 115);
    m_entriesTree->setIconSize(QSize(16, 16));
    m_entriesTree->setStyleSheet(
        "QTreeWidget { background-color: rgba(255,255,255,0.045); color: #FFFFFF; "
        "border: 1px solid rgba(255,255,255,0.12); border-radius: 8px; font-size: 12px; }"
        "QTreeWidget::item { padding: 3px 2px; }"
        "QTreeWidget::item:selected { background-color: rgba(96,205,255,0.22); }"
        "QHeaderView::section { background-color: rgba(255,255,255,0.07); color: rgba(255,255,255,0.85); border: none; padding: 5px 7px; }"
    );
    leftCol->addWidget(m_entriesTree, 1);

    auto* listActions = new QHBoxLayout();
    listActions->setSpacing(5);
    m_ctxMoveUpBtn = new QPushButton("↑ Выше", page); m_ctxMoveUpBtn->setStyleSheet(btnStyle);
    m_ctxMoveDownBtn = new QPushButton("↓ Ниже", page); m_ctxMoveDownBtn->setStyleSheet(btnStyle);
    m_ctxRenameBtn = new QPushButton("✏ Переименовать", page); m_ctxRenameBtn->setStyleSheet(btnStyle);
    m_ctxSepBtn = new QPushButton("— Разделители ▾", page); m_ctxSepBtn->setStyleSheet(btnStyle);
    auto* dupBtn = new QPushButton("Копия", page); dupBtn->setStyleSheet(btnStyle);
    dupBtn->setToolTip("Создать редактируемую копию пункта в пользовательском реестре");
    auto* regeditBtn = new QPushButton("Реестр", page); regeditBtn->setStyleSheet(btnStyle);
    m_ctxDelBtn = new QPushButton("Удалить", page); m_ctxDelBtn->setStyleSheet(dangerBtnStyle);
    auto* moveUpBtn = m_ctxMoveUpBtn;
    auto* moveDownBtn = m_ctxMoveDownBtn;
    auto* renameBtn = m_ctxRenameBtn;
    auto* sepToggleBtn = m_ctxSepBtn;
    auto* delBtn = m_ctxDelBtn;
    listActions->addWidget(moveUpBtn);
    listActions->addWidget(moveDownBtn);
    listActions->addWidget(renameBtn);
    listActions->addWidget(sepToggleBtn);
    listActions->addWidget(dupBtn);
    listActions->addWidget(regeditBtn);
    listActions->addStretch();
    listActions->addWidget(delBtn);
    leftCol->addLayout(listActions);

    m_ctxFeedbackLabel = new QLabel(page);
    m_ctxFeedbackLabel->setWordWrap(true);
    m_ctxFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 11.5px;");
    leftCol->addWidget(m_ctxFeedbackLabel);

    workspace->addLayout(leftCol, 3);

    // --- Правая панель с двумя аккуратными вкладками ---
    m_ctxSideTabs = new QTabWidget(page);
    m_ctxSideTabs->setMinimumWidth(365);
    m_ctxSideTabs->setStyleSheet(
        "QTabWidget::pane { background-color: rgba(255,255,255,0.04); border: 1px solid rgba(255,255,255,0.12); border-radius: 8px; }"
        "QTabBar::tab { background: rgba(255,255,255,0.05); color: rgba(255,255,255,0.75); "
        "padding: 6px 12px; border-top-left-radius: 6px; border-top-right-radius: 6px; margin-right: 3px; font-size: 11.5px; }"
        "QTabBar::tab:selected { background: rgba(96,205,255,0.20); color: #FFFFFF; font-weight: 600; }"
    );

    // Вкладка 1: Гибкий инспектор выбранного пункта
    auto* inspPage = new QWidget(m_ctxSideTabs);
    inspPage->setStyleSheet("background: transparent;");
    auto* inspOuter = new QVBoxLayout(inspPage);
    inspOuter->setContentsMargins(10, 8, 10, 8);
    inspOuter->setSpacing(6);

    auto* badgeRow = new QHBoxLayout();
    m_inspIconPreview = new QLabel(inspPage);
    m_inspIconPreview->setFixedSize(26, 26);
    m_inspIconPreview->setAlignment(Qt::AlignCenter);
    m_inspIconPreview->setStyleSheet("background: rgba(255,255,255,0.07); border-radius: 6px;");
    badgeRow->addWidget(m_inspIconPreview);

    m_inspBadgeLbl = new QLabel("Выберите пункт в списке или через ПКМ в песочнице", inspPage);
    m_inspBadgeLbl->setWordWrap(true);
    m_inspBadgeLbl->setStyleSheet("color: #60CDFF; font-size: 11.5px; font-weight: 600;");
    badgeRow->addWidget(m_inspBadgeLbl, 1);
    inspOuter->addLayout(badgeRow);

    m_inspNoteLbl = new QLabel(inspPage);
    m_inspNoteLbl->setWordWrap(true);
    m_inspNoteLbl->setStyleSheet("color: rgba(255,255,255,0.62); font-size: 10.8px;");
    inspOuter->addWidget(m_inspNoteLbl);

    auto* form = new QFormLayout();
    form->setHorizontalSpacing(8);
    form->setVerticalSpacing(5);

    m_inspTitleEdit = new QLineEdit(inspPage); m_inspTitleEdit->setStyleSheet(ctrlStyle);
    m_inspCmdEdit = new QLineEdit(inspPage); m_inspCmdEdit->setStyleSheet(ctrlStyle);

    auto* cmdVarsRow = new QHBoxLayout();
    cmdVarsRow->setSpacing(4);
    auto* pickInspExeBtn = new QPushButton(".exe...", inspPage); pickInspExeBtn->setStyleSheet(btnStyle);
    auto* insArg1Btn = new QPushButton("+ %1 (файл)", inspPage); insArg1Btn->setStyleSheet(btnStyle);
    auto* insArgVBtn = new QPushButton("+ %V (папка)", inspPage); insArgVBtn->setStyleSheet(btnStyle);
    cmdVarsRow->addWidget(pickInspExeBtn);
    cmdVarsRow->addWidget(insArg1Btn);
    cmdVarsRow->addWidget(insArgVBtn);
    cmdVarsRow->addStretch();

    auto* iconRow = new QHBoxLayout();
    m_inspIconEdit = new QLineEdit(inspPage); m_inspIconEdit->setStyleSheet(ctrlStyle);
    auto* pickInspIconBtn = new QPushButton("Файл...", inspPage); pickInspIconBtn->setStyleSheet(btnStyle);
    iconRow->addWidget(m_inspIconEdit, 1);
    iconRow->addWidget(pickInspIconBtn);

    m_inspPosCombo = new QComboBox(inspPage);
    m_inspPosCombo->addItem("По умолчанию", "");
    m_inspPosCombo->addItem("Сверху (Top)", "Top");
    m_inspPosCombo->addItem("Снизу (Bottom)", "Bottom");
    m_inspPosCombo->setStyleSheet(ctrlStyle);

    m_inspAppliesToEdit = new QLineEdit(inspPage);
    m_inspAppliesToEdit->setPlaceholderText("напр.: System.FileExtension:=.txt (необяз.)");
    m_inspAppliesToEdit->setStyleSheet(ctrlStyle);

    auto* hotkeyRow = new QHBoxLayout();
    hotkeyRow->setSpacing(4);
    m_inspHotkeyEdit = new QKeySequenceEdit(inspPage);
    m_inspHotkeyEdit->setMaximumSequenceLength(1);
    m_inspHotkeyEdit->setStyleSheet(ctrlStyle);
    m_inspHotkeyEdit->setToolTip("Нажмите сочетание клавиш, например Alt+C или Alt+V");
    auto* bindHotkeyBtn = new QPushButton("✓ Назначить", inspPage);
    bindHotkeyBtn->setStyleSheet(primaryBtnStyle);
    auto* clearHotkeyBtn = new QPushButton("×", inspPage);
    clearHotkeyBtn->setFixedWidth(28);
    clearHotkeyBtn->setToolTip("Убрать горячую клавишу");
    clearHotkeyBtn->setStyleSheet(dangerBtnStyle);
    hotkeyRow->addWidget(m_inspHotkeyEdit, 1);
    hotkeyRow->addWidget(bindHotkeyBtn);
    hotkeyRow->addWidget(clearHotkeyBtn);

    form->addRow("Название:", m_inspTitleEdit);
    form->addRow("Команда:", m_inspCmdEdit);
    form->addRow("", cmdVarsRow);
    form->addRow("Иконка:", iconRow);
    form->addRow("Позиция:", m_inspPosCombo);
    form->addRow("Горячая клавиша:", hotkeyRow);
    form->addRow("Условие показа:", m_inspAppliesToEdit);
    inspOuter->addLayout(form);

    auto* chkGrid = new QGridLayout();
    chkGrid->setSpacing(4);
    m_inspVisibleChk = new QCheckBox("Показывать в меню", inspPage);
    m_inspSepBeforeChk = new QCheckBox("Разделитель сверху", inspPage);
    m_inspSepAfterChk = new QCheckBox("Разделитель снизу", inspPage);
    m_inspExtendedChk = new QCheckBox("Только с Shift+ПКМ", inspPage);
    m_inspUacChk = new QCheckBox("Щит админа (UAC)", inspPage);
    m_inspNoWorkDirChk = new QCheckBox("Без раб. папки", inspPage);
    for (QCheckBox* c : {m_inspVisibleChk, m_inspSepBeforeChk, m_inspSepAfterChk, m_inspExtendedChk, m_inspUacChk, m_inspNoWorkDirChk}) {
        c->setStyleSheet("color: #FFFFFF; font-size: 11px; background: transparent;");
    }
    chkGrid->addWidget(m_inspVisibleChk, 0, 0);
    chkGrid->addWidget(m_inspExtendedChk, 0, 1);
    chkGrid->addWidget(m_inspSepBeforeChk, 1, 0);
    chkGrid->addWidget(m_inspSepAfterChk, 1, 1);
    chkGrid->addWidget(m_inspUacChk, 2, 0);
    chkGrid->addWidget(m_inspNoWorkDirChk, 2, 1);
    inspOuter->addLayout(chkGrid);

    m_inspKeyPathLbl = new QLabel(inspPage);
    m_inspKeyPathLbl->setWordWrap(true);
    m_inspKeyPathLbl->setStyleSheet("color: rgba(255,255,255,0.42); font-size: 10px;");
    inspOuter->addWidget(m_inspKeyPathLbl);

    auto* inspBtnRow = new QHBoxLayout();
    inspBtnRow->setSpacing(5);
    m_inspSaveBtn = new QPushButton("Сохранить", inspPage); m_inspSaveBtn->setStyleSheet(primaryBtnStyle);
    m_inspUpBtn = new QPushButton("↑", inspPage); m_inspUpBtn->setStyleSheet(btnStyle); m_inspUpBtn->setFixedWidth(30);
    m_inspDownBtn = new QPushButton("↓", inspPage); m_inspDownBtn->setStyleSheet(btnStyle); m_inspDownBtn->setFixedWidth(30);
    m_inspDupBtn = new QPushButton("Копия", inspPage); m_inspDupBtn->setStyleSheet(btnStyle);
    m_inspRegeditBtn = new QPushButton("Реестр", inspPage); m_inspRegeditBtn->setStyleSheet(btnStyle);
    m_inspDelBtn = new QPushButton("×", inspPage); m_inspDelBtn->setStyleSheet(dangerBtnStyle); m_inspDelBtn->setFixedWidth(30);
    inspBtnRow->addWidget(m_inspSaveBtn);
    inspBtnRow->addWidget(m_inspUpBtn);
    inspBtnRow->addWidget(m_inspDownBtn);
    inspBtnRow->addWidget(m_inspDupBtn);
    inspBtnRow->addWidget(m_inspRegeditBtn);
    inspBtnRow->addWidget(m_inspDelBtn);
    inspOuter->addLayout(inspBtnRow);
    inspOuter->addStretch();

    m_ctxSideTabs->addTab(inspPage, "✎ Редактор пункта");

    // Вкладка 2: Простые пресеты, добавление своего пункта (в окне) и папки Переместить/Копировать в…
    auto* addTab = new QWidget(m_ctxSideTabs);
    addTab->setStyleSheet("background: transparent;");
    auto* addScroll = new QScrollArea(addTab);
    addScroll->setWidgetResizable(true);
    addScroll->setFrameShape(QFrame::NoFrame);
    addScroll->setStyleSheet("background: transparent;");
    auto* addTabOuter = new QVBoxLayout(addTab);
    addTabOuter->setContentsMargins(0, 0, 0, 0);
    addTabOuter->addWidget(addScroll);

    auto* addContent = new QWidget(addScroll);
    addContent->setStyleSheet("background: transparent;");
    auto* addCol = new QVBoxLayout(addContent);
    addCol->setContentsMargins(10, 8, 10, 8);
    addCol->setSpacing(9);

    // 1. Готовые пресеты (команды подставляются автоматически!)
    auto* presetHdr = new QLabel("⚡ Готовые пресеты (все команды подставляются сами)", addContent);
    presetHdr->setStyleSheet("color: #60CDFF; font-size: 12px; font-weight: 700;");
    addCol->addWidget(presetHdr);

    m_presetsCombo = new QComboBox(addContent);
    m_presetsCombo->setStyleSheet(ctrlStyle);
    m_presets = ContextMenuPresets::loadPresets();
    for (const auto& p : m_presets) m_presetsCombo->addItem((p.isEnabled ? "✓ " : "+ ") + p.title);
    addCol->addWidget(m_presetsCombo);

    auto* presetDescLbl = new QLabel(addContent);
    presetDescLbl->setWordWrap(true);
    presetDescLbl->setStyleSheet("color: rgba(255,255,255,0.78); font-size: 11px;");
    addCol->addWidget(presetDescLbl);

    auto* presetCmdPreview = new QLineEdit(addContent);
    presetCmdPreview->setReadOnly(true);
    presetCmdPreview->setStyleSheet("QLineEdit{background:rgba(0,0,0,0.22);color:#9FD8FF;border:1px solid rgba(96,205,255,0.20);border-radius:6px;padding:4px 7px;font-family:Consolas,monospace;font-size:10.5px;}");
    addCol->addWidget(presetCmdPreview);

    auto* togglePresetBtn = new QPushButton("✓ Включить пресет", addContent);
    togglePresetBtn->setCursor(Qt::PointingHandCursor);
    togglePresetBtn->setStyleSheet(primaryBtnStyle);
    addCol->addWidget(togglePresetBtn);

    auto refreshPresetPreview = [this, presetDescLbl, presetCmdPreview, togglePresetBtn, primaryBtnStyle, dangerBtnStyle]() {
        int idx = m_presetsCombo ? m_presetsCombo->currentIndex() : -1;
        if (idx < 0 || idx >= m_presets.size()) return;
        const auto& p = m_presets[idx];
        presetDescLbl->setText(p.description);
        presetCmdPreview->setText(p.command);
        togglePresetBtn->setText(p.isEnabled ? "✖ Отключить пресет" : "✓ Включить пресет");
        togglePresetBtn->setStyleSheet(p.isEnabled ? dangerBtnStyle : primaryBtnStyle);
    };
    refreshPresetPreview();
    connect(m_presetsCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [refreshPresetPreview](int) { refreshPresetPreview(); });

    // 2. Добавить свой пункт / команду (открывает чистое диалоговое окно!)
    auto* sep1 = new QFrame(addContent); sep1->setFixedHeight(1); sep1->setStyleSheet("background: rgba(255,255,255,0.10);");
    addCol->addWidget(sep1);

    auto* openAddCustomDlgBtn = new QPushButton("➕ Добавить свой пункт / команду…", addContent);
    openAddCustomDlgBtn->setCursor(Qt::PointingHandCursor);
    openAddCustomDlgBtn->setStyleSheet("QPushButton{background:rgba(108,203,95,0.20);color:#9BF08E;border:1px solid rgba(108,203,95,0.45);border-radius:7px;padding:8px 12px;font-size:12px;font-weight:700;}QPushButton:hover{background:rgba(108,203,95,0.32);color:#FFFFFF;}");
    connect(openAddCustomDlgBtn, &QPushButton::clicked, this, &MainWindow::openAddCustomContextItemDialog);
    addCol->addWidget(openAddCustomDlgBtn);

    // 3. Папки для «Переместить в…» и «Копировать в…»
    auto* sep2 = new QFrame(addContent); sep2->setFixedHeight(1); sep2->setStyleSheet("background: rgba(255,255,255,0.10);");
    addCol->addWidget(sep2);

    auto* foldersHdr = new QLabel("📁 Папки для «Переместить в…» и «Копировать в…»", addContent);
    foldersHdr->setStyleSheet("color: #FCE100; font-size: 12px; font-weight: 700;");
    addCol->addWidget(foldersHdr);

    m_quickFoldersList = new QListWidget(addContent);
    m_quickFoldersList->setMaximumHeight(115);
    m_quickFoldersList->setStyleSheet("QListWidget{background:rgba(255,255,255,0.04);color:#EAF4FF;border:1px solid rgba(255,255,255,0.14);border-radius:7px;font-size:11.5px;padding:3px;}QListWidget::item{padding:4px 6px;border-radius:4px;}QListWidget::item:selected{background:rgba(96,205,255,0.24);}");
    m_quickFoldersList->addItems(ContextMenuPresets::loadQuickFolders());
    addCol->addWidget(m_quickFoldersList);

    auto* mcRow = new QHBoxLayout();
    auto* addFolderBtn = new QPushButton("➕ Добавить папку…", addContent); addFolderBtn->setStyleSheet(primaryBtnStyle);
    auto* delFolderBtn = new QPushButton("➖ Убрать", addContent); delFolderBtn->setStyleSheet(dangerBtnStyle);
    auto* syncFoldersBtn = new QPushButton("↻ Обновить", addContent); syncFoldersBtn->setStyleSheet(btnStyle);
    mcRow->addWidget(addFolderBtn);
    mcRow->addWidget(delFolderBtn);
    mcRow->addWidget(syncFoldersBtn);
    addCol->addLayout(mcRow);

    m_topLabelsCheck = new QCheckBox("Подписи верхних кнопок в макете Win 11", addContent);
    m_topLabelsCheck->setChecked(ContextMenuPresets::isTopBarLabelsEnabled());
    m_topLabelsCheck->setStyleSheet("color: #FFFFFF; font-size: 11px;");
    addCol->addWidget(m_topLabelsCheck);
    addCol->addStretch();

    // Сохраняем null-указатели для старых скрытых полей
    m_installedAppsCombo = nullptr;
    m_customTitleEdit = nullptr;
    m_customCmdEdit = nullptr;
    m_customSubEdit = nullptr;
    m_customSepCheck = nullptr;
    m_quickTitleEdit = nullptr;
    m_quickCmdEdit = nullptr;
    m_quickAdminCheck = nullptr;
    m_quickFoldersCombo = nullptr;

    addScroll->setWidget(addContent);
    m_ctxSideTabs->addTab(addTab, "⚡ Пресеты и папки");

    workspace->addWidget(m_ctxSideTabs, 2);
    root->addLayout(workspace, 1);

    // === 4. Подключение сигналов (полностью безопасно, с отложенным обновлением) ===
    m_ctxRescanTimer = new QTimer(page);
    m_ctxRescanTimer->setSingleShot(true);
    m_ctxRescanTimer->setInterval(250);
    connect(m_ctxRescanTimer, &QTimer::timeout, this, [this]() { scanAndPopulateTree(false); });

    auto scheduleCtxRefresh = [this](int reselectRow = -1) {
        QTimer::singleShot(0, this, [this, reselectRow]() {
            scanAndPopulateTree(false);
            if (reselectRow >= 0 && reselectRow < m_scannedEntries.size()) {
                if (QTreeWidgetItem* it = m_entriesTree->topLevelItem(reselectRow)) {
                    m_entriesTree->setCurrentItem(it);
                }
                selectEntryInInspector(reselectRow);
            }
        });
    };

    auto setFeedback = [this](bool ok, const QString& msg) {
        m_ctxFeedbackLabel->setStyleSheet(ok ? "color: #6CCB5F; font-size: 11.5px;" : "color: #FF99A4; font-size: 11.5px;");
        m_ctxFeedbackLabel->setText(msg);
    };

    auto syncSandboxState = [this]() {
        if (m_sandboxWidget) {
            m_sandboxWidget->setCurrentLayer(currentMenuLayer());
            m_sandboxWidget->setSelectedTarget(currentTarget(), currentFileOrExt());
        }
    };

    connect(m_viewModeCombo, &QComboBox::currentIndexChanged, this, [this, syncSandboxState]() {
        syncSandboxState();
        scanAndPopulateTree(false);
    });

    connect(m_targetCombo, &QComboBox::currentIndexChanged, this, [this, syncSandboxState]() {
        bool isExt = (currentTarget() == ContextTarget::FileExtension);
        m_quickExtCombo->setVisible(isExt);
        m_filePathEdit->setVisible(isExt);
        syncSandboxState();
        scanAndPopulateTree(false);
    });

    connect(m_quickExtCombo, &QComboBox::currentTextChanged, this, [this](const QString& ext) {
        m_filePathEdit->setText(ext);
    });
    connect(m_filePathEdit, &QLineEdit::textChanged, this, [this]() {
        if (m_sandboxWidget && currentTarget() == ContextTarget::FileExtension) {
            m_sandboxWidget->setCustomFile(currentFileOrExt());
        }
        if (m_ctxRescanTimer) m_ctxRescanTimer->start();
    });

    connect(m_globalClassicToggleBtn, &QPushButton::clicked, this, [this, refreshGlobalModeBtn, setFeedback]() {
        bool forceClassic = !ContextMenuEditor::isClassicMenuForced();
        QString err;
        if (ContextMenuEditor::setClassicMenuForced(forceClassic, &err)) {
            refreshGlobalModeBtn();
            setFeedback(true, forceClassic
                ? "Классическое меню включено. Нажмите «Перезапустить Проводник» для применения!"
                : "Возвращено современное меню Windows 11. Нажмите «Перезапустить Проводник»!");
            m_viewModeCombo->setCurrentIndex(forceClassic ? 1 : 0);
        } else {
            setFeedback(false, err);
        }
    });

    connect(restartExpBtn, &QPushButton::clicked, this, [setFeedback]() {
        ContextMenuEditor::restartExplorer();
        setFeedback(true, "Проводник перезапущен.");
    });

    // Сигналы от интерактивной песочницы
    connect(m_sandboxWidget, &ContextMenuSandboxWidget::targetSelected, this, [this](ContextTarget tgt, const QString& ext) {
        int targetIdx = m_targetCombo->findData(static_cast<int>(tgt));
        m_targetCombo->blockSignals(true);
        if (targetIdx >= 0) m_targetCombo->setCurrentIndex(targetIdx);
        m_targetCombo->blockSignals(false);
        bool isExt = (tgt == ContextTarget::FileExtension);
        m_quickExtCombo->setVisible(isExt);
        m_filePathEdit->setVisible(isExt);
        if (isExt && !ext.isEmpty()) {
            m_filePathEdit->blockSignals(true);
            m_filePathEdit->setText(ext);
            m_filePathEdit->blockSignals(false);
        }
        scanAndPopulateTree(false);
    });

    connect(m_sandboxWidget, &ContextMenuSandboxWidget::layerSwitchRequested, this, [this](MenuViewLayer layer) {
        int li = m_viewModeCombo->findData(static_cast<int>(layer));
        if (li >= 0) m_viewModeCombo->setCurrentIndex(li);
    });

    connect(m_sandboxWidget, &ContextMenuSandboxWidget::customFilePickRequested, this, [this]() {
        QString file = QFileDialog::getOpenFileName(this, "Выберите любой файл для проверки его контекстного меню");
        if (file.isEmpty()) return;
        m_targetCombo->blockSignals(true);
        m_targetCombo->setCurrentIndex(m_targetCombo->findData(static_cast<int>(ContextTarget::FileExtension)));
        m_targetCombo->blockSignals(false);
        m_quickExtCombo->setVisible(true);
        m_filePathEdit->setVisible(true);
        m_filePathEdit->blockSignals(true);
        m_filePathEdit->setText(file);
        m_filePathEdit->blockSignals(false);
        m_sandboxWidget->setCustomFile(file);
        scanAndPopulateTree(false);
    });

    connect(m_sandboxWidget, &ContextMenuSandboxWidget::entryPickedFromPopup, this,
            [this](ContextTarget tgt, const QString& ext, MenuViewLayer layer, const ScannedMenuEntry& picked) {
        Q_UNUSED(tgt); Q_UNUSED(ext); Q_UNUSED(layer);
        for (int i = 0; i < m_scannedEntries.size(); ++i) {
            if (m_scannedEntries[i].regKeyPath == picked.regKeyPath &&
                m_scannedEntries[i].hiveName == picked.hiveName) {
                if (QTreeWidgetItem* it = m_entriesTree->topLevelItem(i)) {
                    m_entriesTree->setCurrentItem(it);
                }
                selectEntryInInspector(i);
                m_ctxSideTabs->setCurrentIndex(0);
                break;
            }
        }
    });

    // Дерево пунктов
    connect(m_entriesTree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* cur, QTreeWidgetItem*) {
        if (!cur) return;
        selectEntryInInspector(cur->data(0, Qt::UserRole).toInt());
    });

    connect(m_entriesTree, &QTreeWidget::itemChanged, this, [this, setFeedback, scheduleCtxRefresh](QTreeWidgetItem* item, int col) {
        if (col != 0 || !item) return;
        int entryIdx = item->data(0, Qt::UserRole).toInt();
        int subIdx = item->data(0, Qt::UserRole + 1).toInt();
        if (entryIdx < 0 || entryIdx >= m_scannedEntries.size()) return;
        bool checked = (item->checkState(0) == Qt::Checked);
        QTimer::singleShot(0, this, [this, entryIdx, subIdx, checked, setFeedback, scheduleCtxRefresh]() {
            if (entryIdx < 0 || entryIdx >= m_scannedEntries.size()) return;
            QString err;
            if (subIdx >= 0) {
                bool ok = ContextMenuEditor::setSubItemChecked(m_scannedEntries[entryIdx], subIdx, checked, &err);
                if (!ok && !err.isEmpty()) setFeedback(false, err);
                return;
            }
            const ScannedMenuEntry entry = m_scannedEntries[entryIdx];
            bool ok = (currentMenuLayer() == MenuViewLayer::ModernWin11)
                ? ContextMenuEditor::setEntryModernVisible(entry, checked, &err)
                : ContextMenuEditor::setEntryClassicVisible(entry, checked, &err);
            setFeedback(ok, ok
                ? QString("«%1» → %2. При необходимости нажмите «Перезапустить Проводник».").arg(entry.title, checked ? "показан" : "скрыт")
                : err);
            scheduleCtxRefresh(entryIdx);
        });
    });

    // Вспомогательные действия (Перемещение / Переименование / Разделители / Горячие клавиши / Копия / Реестр / Удалить)
    auto entryStableKey = [](const ScannedMenuEntry& e) -> QString {
        return e.hiveName + "|" + (e.regKeyPath.isEmpty() ? e.title : e.regKeyPath);
    };

    auto doMove = [this, setFeedback, scheduleCtxRefresh](int delta) {
        int idx = m_selectedCtxIdx;
        if (idx < 0 || idx >= m_scannedEntries.size()) return;
        QString msg, err;
        bool regOk = ContextMenuEditor::moveEntryRelative(m_scannedEntries, idx, delta, &msg, &err);
        setFeedback(regOk, regOk ? msg : err);
        if (regOk) scheduleCtxRefresh(qBound(0, idx + delta, m_scannedEntries.size() - 1));
    };
    connect(moveUpBtn, &QPushButton::clicked, this, [doMove]() { doMove(-1); });
    connect(moveDownBtn, &QPushButton::clicked, this, [doMove]() { doMove(+1); });
    connect(m_inspUpBtn, &QPushButton::clicked, this, [doMove]() { doMove(-1); });
    connect(m_inspDownBtn, &QPushButton::clicked, this, [doMove]() { doMove(+1); });

    auto doRename = [this, setFeedback, scheduleCtxRefresh, entryStableKey]() {
        int idx = m_selectedCtxIdx;
        if (idx < 0 || idx >= m_scannedEntries.size()) return;
        const ScannedMenuEntry entry = m_scannedEntries[idx];
        if (!entry.canEdit) {
            setFeedback(false, "🔒 Этот системный пункт недоступен для переименования.");
            return;
        }
        bool okInp = false;
        QString newName = QInputDialog::getText(this, "Переименовать пункт меню",
            QString("Новое название для «%1»:").arg(entry.title), QLineEdit::Normal, entry.title, &okInp).trimmed();
        if (!okInp || newName.isEmpty() || newName == entry.title) return;

        bool regSaved = false;
        QString err;
        if (entry.canEdit) {
            MenuEntryEditData d;
            d.title = newName;
            d.command = entry.command;
            d.iconPath = entry.iconPath;
            d.position = entry.position;
            d.appliesTo = entry.appliesTo;
            d.separatorBefore = entry.separatorBefore;
            d.separatorAfter = entry.separatorAfter;
            d.isExtended = entry.isExtended;
            d.hasUacShield = entry.hasUacShield;
            d.noWorkingDirectory = entry.noWorkingDirectory;
            regSaved = ContextMenuEditor::updateEntry(entry, d, &err);
        } else if (!entry.regKeyPath.isEmpty() && entry.hiveName != "SYS") {
            HKEY root = (entry.hiveName == "HKLM") ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
            HKEY hk = nullptr;
            if (RegOpenKeyExW(root, entry.regKeyPath.toStdWString().c_str(), 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &hk) == ERROR_SUCCESS) {
                std::wstring wn = newName.toStdWString();
                regSaved = (RegSetValueExW(hk, L"MUIVerb", 0, REG_SZ, reinterpret_cast<const BYTE*>(wn.c_str()),
                                           static_cast<DWORD>((wn.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS);
                RegCloseKey(hk);
            }
        }
        QSettings st("StereoTipLab", "StereoTweaker");
        st.setValue("ContextCustomTitles/" + entryStableKey(entry), newName);
        st.sync();
        setFeedback(true, regSaved
            ? QString("Пункт переименован в реестре: «%1».").arg(newName)
            : QString("Название «%1» сохранено в конфигурации (для системных пунктов можно сделать редактируемую копию).").arg(newName));
        scheduleCtxRefresh(idx);
    };
    connect(renameBtn, &QPushButton::clicked, this, doRename);
    connect(m_entriesTree, &QTreeWidget::itemDoubleClicked, this, [doRename](QTreeWidgetItem*, int) { doRename(); });

    // Меню управления разделителями: добавить сверху / снизу / убрать все
    auto* sepMenu = new QMenu(sepToggleBtn);
    sepMenu->setStyleSheet("QMenu{background:#1B212E;color:#FFFFFF;border:1px solid rgba(96,205,255,0.40);border-radius:8px;padding:4px;}QMenu::item{padding:6px 14px;border-radius:5px;font-size:12px;}QMenu::item:selected{background:rgba(96,205,255,0.24);}");
    auto applySepChange = [this, setFeedback, scheduleCtxRefresh, entryStableKey](int mode) {
        // mode: 1=toggleBefore, 2=toggleAfter, 3=addBefore, 4=addAfter, 0=clearAll
        int idx = m_selectedCtxIdx;
        if (idx < 0 || idx >= m_scannedEntries.size()) return;
        const ScannedMenuEntry entry = m_scannedEntries[idx];
        bool newBefore = entry.separatorBefore;
        bool newAfter = entry.separatorAfter;
        if (mode == 0) { newBefore = false; newAfter = false; }
        else if (mode == 1) newBefore = !newBefore;
        else if (mode == 2) newAfter = !newAfter;
        else if (mode == 3) newBefore = true;
        else if (mode == 4) newAfter = true;

        QString err;
        bool ok = ContextMenuPresets::setEntrySeparator(entry, newBefore, newAfter, &err);
        QSettings st("StereoTipLab", "StereoTweaker");
        st.setValue("ContextCustomSepBefore/" + entryStableKey(entry), newBefore);
        st.setValue("ContextCustomSepAfter/" + entryStableKey(entry), newAfter);
        st.sync();
        setFeedback(true, ok
            ? QString("Разделители у «%1» обновлены (%2).").arg(entry.title,
                  (newBefore && newAfter) ? "сверху и снизу" : (newBefore ? "сверху" : (newAfter ? "снизу" : "убраны")))
            : QString("Разделитель у «%1» сохранён в конфигурации (%2).").arg(entry.title, err));
        scheduleCtxRefresh(idx);
    };
    connect(sepMenu->addAction("➕ Добавить разделитель сверху"), &QAction::triggered, this, [applySepChange]() { applySepChange(3); });
    connect(sepMenu->addAction("➕ Добавить разделитель снизу"), &QAction::triggered, this, [applySepChange]() { applySepChange(4); });
    connect(sepMenu->addAction("🔄 Переключить разделитель сверху"), &QAction::triggered, this, [applySepChange]() { applySepChange(1); });
    connect(sepMenu->addAction("🔄 Переключить разделитель снизу"), &QAction::triggered, this, [applySepChange]() { applySepChange(2); });
    sepMenu->addSeparator();
    connect(sepMenu->addAction("✖ Убрать все разделители"), &QAction::triggered, this, [applySepChange]() { applySepChange(0); });
    sepToggleBtn->setMenu(sepMenu);

    // Привязка глобальной горячей клавиши к выбранному пункту
    auto saveHotkeysToSettings = [this]() {
        QJsonArray arr;
        for (const auto& hk : m_ctxHotkeys) {
            QJsonObject o;
            o["entryKey"] = hk.entryKey;
            o["title"] = hk.title;
            o["command"] = hk.command;
            o["sequence"] = hk.sequence;
            arr.append(o);
        }
        QSettings st("StereoTipLab", "StereoTweaker");
        st.setValue("ContextHotkeys/BindingsJson", QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact)));
        st.sync();
    };
    connect(bindHotkeyBtn, &QPushButton::clicked, this, [this, entryStableKey, saveHotkeysToSettings, setFeedback, scheduleCtxRefresh]() {
        int idx = m_selectedCtxIdx;
        if (idx < 0 || idx >= m_scannedEntries.size() || !m_inspHotkeyEdit) return;
        const ScannedMenuEntry& e = m_scannedEntries[idx];
        const QString seq = m_inspHotkeyEdit->keySequence().toString(QKeySequence::PortableText).trimmed();
        if (seq.isEmpty()) {
            setFeedback(false, "Нажмите сочетание клавиш (например Alt+C) в поле «Горячая клавиша».");
            return;
        }
        const QString key = entryStableKey(e);
        // Убираем предыдущую привязку этого пункта или эту же клавишу
        m_ctxHotkeys.erase(std::remove_if(m_ctxHotkeys.begin(), m_ctxHotkeys.end(), [&](const ContextHotkeyBinding& b) {
            return b.entryKey == key || b.sequence.compare(seq, Qt::CaseInsensitive) == 0;
        }), m_ctxHotkeys.end());
        m_ctxHotkeys.append({key, e.title, e.command, seq});
        saveHotkeysToSettings();
        QString hkErr;
        registerContextHotkeys(&hkErr);
        if (hkErr.isEmpty()) {
            setFeedback(true, QString("✓ Горячая клавиша %1 зарегистрирована на «%2» (работает глобально в Проводнике и на Рабочем столе!).").arg(seq, e.title));
        } else {
            setFeedback(false, hkErr);
        }
        scheduleCtxRefresh(idx);
    });
    connect(clearHotkeyBtn, &QPushButton::clicked, this, [this, entryStableKey, saveHotkeysToSettings, setFeedback, scheduleCtxRefresh]() {
        int idx = m_selectedCtxIdx;
        if (idx < 0 || idx >= m_scannedEntries.size()) return;
        const QString key = entryStableKey(m_scannedEntries[idx]);
        m_ctxHotkeys.erase(std::remove_if(m_ctxHotkeys.begin(), m_ctxHotkeys.end(), [&](const ContextHotkeyBinding& b) {
            return b.entryKey == key;
        }), m_ctxHotkeys.end());
        if (m_inspHotkeyEdit) m_inspHotkeyEdit->clear();
        saveHotkeysToSettings();
        registerContextHotkeys();
        setFeedback(true, "Горячая клавиша сброшена.");
        scheduleCtxRefresh(idx);
    });

    auto doDuplicate = [this, setFeedback, scheduleCtxRefresh]() {
        int idx = m_selectedCtxIdx;
        if (idx < 0 || idx >= m_scannedEntries.size()) return;
        const ScannedMenuEntry entry = m_scannedEntries[idx];
        QString copyTitle, err;
        bool ok = ContextMenuEditor::duplicateEntryToHkcu(entry, &copyTitle, &err);
        setFeedback(ok, ok ? QString("Создана редактируемая копия в HKCU: «%1».").arg(copyTitle) : err);
        if (ok) scheduleCtxRefresh(-1);
    };
    connect(dupBtn, &QPushButton::clicked, this, doDuplicate);
    connect(m_inspDupBtn, &QPushButton::clicked, this, doDuplicate);

    auto doRegedit = [this, setFeedback]() {
        int idx = m_selectedCtxIdx;
        if (idx < 0 || idx >= m_scannedEntries.size()) return;
        QString err;
        if (!ContextMenuEditor::openEntryInRegedit(m_scannedEntries[idx], &err)) setFeedback(false, err);
    };
    connect(regeditBtn, &QPushButton::clicked, this, doRegedit);
    connect(m_inspRegeditBtn, &QPushButton::clicked, this, doRegedit);

    auto doDelete = [this, setFeedback, scheduleCtxRefresh]() {
        int idx = m_selectedCtxIdx;
        if (idx < 0 || idx >= m_scannedEntries.size()) return;
        const ScannedMenuEntry entry = m_scannedEntries[idx];
        if (QMessageBox::question(this, "Удаление пункта",
                QString("Удалить «%1» (%2\\%3) навсегда?").arg(entry.title, entry.hiveName, entry.regKeyPath)) != QMessageBox::Yes) return;
        QString err;
        bool ok = ContextMenuEditor::deleteEntryPermanently(entry, &err);
        setFeedback(ok, ok ? QString("Удалено: «%1».").arg(entry.title) : err);
        if (ok) scheduleCtxRefresh(-1);
    };
    connect(delBtn, &QPushButton::clicked, this, doDelete);
    connect(m_inspDelBtn, &QPushButton::clicked, this, doDelete);

    // Инспектор — кнопки вставки и сохранения
    connect(pickInspExeBtn, &QPushButton::clicked, this, [this]() {
        QString f = QFileDialog::getOpenFileName(this, "Выберите программу", QString(), "Программы (*.exe)");
        if (!f.isEmpty()) m_inspCmdEdit->setText(QString("\"%1\" \"%2\"").arg(QDir::toNativeSeparators(f), "%1"));
    });
    connect(insArg1Btn, &QPushButton::clicked, this, [this]() { m_inspCmdEdit->insert(" \"%1\""); });
    connect(insArgVBtn, &QPushButton::clicked, this, [this]() { m_inspCmdEdit->insert(" \"%V\""); });
    connect(pickInspIconBtn, &QPushButton::clicked, this, [this]() {
        QString f = QFileDialog::getOpenFileName(this, "Выберите иконку", QString(), "Иконки / EXE / DLL (*.ico *.exe *.dll)");
        if (!f.isEmpty()) {
            QString spec = QDir::toNativeSeparators(f) + ",0";
            m_inspIconEdit->setText(spec);
            QPixmap pm = ContextMenuPreviewWidget::loadMenuIcon(spec, 20);
            if (!pm.isNull()) m_inspIconPreview->setPixmap(pm);
        }
    });
    connect(m_inspIconEdit, &QLineEdit::textChanged, this, [this](const QString& spec) {
        QPixmap pm = ContextMenuPreviewWidget::loadMenuIcon(spec, 20);
        if (!pm.isNull()) m_inspIconPreview->setPixmap(pm);
        else m_inspIconPreview->clear();
    });

    connect(m_inspSaveBtn, &QPushButton::clicked, this, [this, setFeedback, scheduleCtxRefresh]() {
        int idx = m_selectedCtxIdx;
        if (idx < 0 || idx >= m_scannedEntries.size()) return;
        const ScannedMenuEntry entry = m_scannedEntries[idx];
        QString err;
        bool ok = true;

        if (entry.canToggle) {
            bool vis = m_inspVisibleChk->isChecked();
            ok = (currentMenuLayer() == MenuViewLayer::ModernWin11)
                ? ContextMenuEditor::setEntryModernVisible(entry, vis, &err)
                : ContextMenuEditor::setEntryClassicVisible(entry, vis, &err);
        }

        if (ok && entry.canEdit) {
            MenuEntryEditData d;
            d.title = m_inspTitleEdit->text();
            d.command = m_inspCmdEdit->text();
            d.iconPath = m_inspIconEdit->text();
            d.position = m_inspPosCombo->currentData().toString();
            d.appliesTo = m_inspAppliesToEdit->text();
            d.separatorBefore = m_inspSepBeforeChk->isChecked();
            d.separatorAfter = m_inspSepAfterChk->isChecked();
            d.isExtended = m_inspExtendedChk->isChecked();
            d.hasUacShield = m_inspUacChk->isChecked();
            d.noWorkingDirectory = m_inspNoWorkDirChk->isChecked();
            ok = ContextMenuEditor::updateEntry(entry, d, &err);
        } else if (ok) {
            const QString ek = entry.hiveName + "|" + (entry.regKeyPath.isEmpty() ? entry.title : entry.regKeyPath);
            QSettings st("StereoTipLab", "StereoTweaker");
            const QString newTitle = m_inspTitleEdit->text().trimmed();
            if (!newTitle.isEmpty() && newTitle != entry.title) {
                st.setValue("ContextCustomTitles/" + ek, newTitle);
            }
            st.setValue("ContextCustomSepBefore/" + ek, m_inspSepBeforeChk->isChecked());
            st.setValue("ContextCustomSepAfter/" + ek, m_inspSepAfterChk->isChecked());
            st.sync();
            ContextMenuPresets::setEntrySeparator(entry, m_inspSepBeforeChk->isChecked(), m_inspSepAfterChk->isChecked(), nullptr);
        }

        setFeedback(ok, ok
            ? QString("Изменения для «%1» сохранены в реестр!").arg(entry.title)
            : err);
        if (ok) scheduleCtxRefresh(idx);
    });

    // Пресеты и папки «Переместить / Копировать в…»
    connect(m_topLabelsCheck, &QCheckBox::toggled, this, [this, setFeedback](bool checked) {
        QString info;
        ContextMenuPresets::setTopBarLabelsEnabled(checked, &info);
        setFeedback(true, info);
    });

    connect(togglePresetBtn, &QPushButton::clicked, this, [this, setFeedback, scheduleCtxRefresh, refreshPresetPreview]() {
        int idx = m_presetsCombo->currentIndex();
        if (idx < 0 || idx >= m_presets.size()) return;
        QString err;
        bool st = !m_presets[idx].isEnabled;
        if (ContextMenuPresets::setPresetEnabled(m_presets[idx], st, &err)) {
            m_presetsCombo->setItemText(idx, (st ? "✓ " : "+ ") + m_presets[idx].title);
            refreshPresetPreview();
            setFeedback(true, QString("Пресет «%1» %2.").arg(m_presets[idx].title, st ? "включён" : "выключен"));
            scheduleCtxRefresh(-1);
        } else setFeedback(false, err);
    });

    auto reloadQuickFoldersUi = [this]() {
        if (!m_quickFoldersList) return;
        m_quickFoldersList->clear();
        m_quickFoldersList->addItems(ContextMenuPresets::loadQuickFolders());
    };
    connect(addFolderBtn, &QPushButton::clicked, this, [this, setFeedback, scheduleCtxRefresh, reloadQuickFoldersUi]() {
        QString dir = QFileDialog::getExistingDirectory(this, "Выберите папку для «Переместить в…» и «Копировать в…»");
        if (dir.isEmpty()) return;
        QString err;
        if (ContextMenuPresets::addQuickFolder(dir, &err)) {
            reloadQuickFoldersUi();
            setFeedback(true, QString("✓ Папка «%1» добавлена в «Переместить в…» и «Копировать в…».").arg(QDir::toNativeSeparators(dir)));
            scheduleCtxRefresh(-1);
        } else if (!err.isEmpty()) setFeedback(false, err);
    });

    connect(delFolderBtn, &QPushButton::clicked, this, [this, setFeedback, scheduleCtxRefresh, reloadQuickFoldersUi]() {
        if (!m_quickFoldersList || !m_quickFoldersList->currentItem()) {
            setFeedback(false, "Выберите папку в списке выше, чтобы убрать её.");
            return;
        }
        const QString folder = m_quickFoldersList->currentItem()->text();
        QString err;
        if (ContextMenuPresets::removeQuickFolder(folder, &err)) {
            reloadQuickFoldersUi();
            setFeedback(true, QString("Папка «%1» убрана из «Переместить в…» и «Копировать в…».").arg(folder));
            scheduleCtxRefresh(-1);
        } else if (!err.isEmpty()) setFeedback(false, err);
    });

    connect(syncFoldersBtn, &QPushButton::clicked, this, [this, setFeedback, scheduleCtxRefresh]() {
        QString err;
        bool ok = ContextMenuPresets::syncMoveCopyMenus(&err);
        setFeedback(ok, ok ? "✓ Меню «Переместить в…» и «Копировать в…» обновлены в реестре." : err);
        if (ok) scheduleCtxRefresh(-1);
    });

    refreshInstalledCandidatesCombo();
    scanAndPopulateTree(false);
    return page;
}

QWidget* MainWindow::createBuiltinAppsTab() {
    auto* page = new QWidget(this);
    page->setStyleSheet("background: transparent;");
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 4, 0, 0);
    layout->setSpacing(10);

    auto* headerRow = new QHBoxLayout();
    auto* titleLabel = new QLabel("Стандартные программы и компоненты Windows 11", page);
    titleLabel->setStyleSheet("color: #FFFFFF; font-size: 19px; font-weight: 600;");
    m_appsViewCombo = new QComboBox(page);
    m_appsViewCombo->addItems({"Таблица", "Плитки", "Сетка"});
    m_appsViewCombo->setStyleSheet("QComboBox { background-color: rgba(255,255,255,0.08); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.16); border-radius: 6px; padding: 5px 8px; font-size: 12px; }");
    auto* refreshBtn = new QPushButton("Обновить", page);
    refreshBtn->setStyleSheet("QPushButton { background-color: rgba(255,255,255,0.08); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.14); border-radius: 6px; padding: 6px 12px; font-size: 12px; }");
    headerRow->addWidget(titleLabel, 1);
    headerRow->addWidget(m_appsViewCombo);
    headerRow->addWidget(refreshBtn);
    layout->addLayout(headerRow);

    // Панель профилей удаления/сохранения (Геймер, Монтажёр, Художник, Минимализм, Офис)
    auto* profBar = new QFrame(page);
    profBar->setStyleSheet("QFrame { background-color: rgba(96,205,255,0.06); border: 1px solid rgba(96,205,255,0.22); border-radius: 8px; }");
    auto* pbl = new QHBoxLayout(profBar);
    pbl->setContentsMargins(12, 7, 12, 7);
    pbl->setSpacing(8);

    auto* pTitle = new QLabel("Профиль для:", profBar);
    pTitle->setStyleSheet("color: #FFFFFF; font-size: 12px; font-weight: 600; border: none; background: transparent;");

    m_appsProfileCombo = new QComboBox(profBar);
    m_appsProfileCombo->setStyleSheet("QComboBox { background-color: rgba(255,255,255,0.08); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.16); border-radius: 5px; padding: 4px 10px; font-size: 12px; }");
    const auto appProfiles = BuiltinAppsManager::profiles();
    for (const auto& pr : appProfiles) m_appsProfileCombo->addItem(pr.titleRu, pr.id);

    auto* pDesc = new QLabel(appProfiles.isEmpty() ? QString() : appProfiles.first().descriptionRu, profBar);
    pDesc->setWordWrap(true);
    pDesc->setStyleSheet("color: rgba(255,255,255,0.78); font-size: 11.5px; border: none; background: transparent;");

    auto* applyProfBtn = new QPushButton("Применить профиль", profBar);
    applyProfBtn->setCursor(Qt::PointingHandCursor);
    applyProfBtn->setStyleSheet("QPushButton { background-color: #60CDFF; color: #001F2A; border: none; border-radius: 5px; padding: 5px 12px; font-size: 12px; font-weight: 700; }");

    connect(m_appsProfileCombo, &QComboBox::currentIndexChanged, this, [pDesc](int idx) {
        const auto all = BuiltinAppsManager::profiles();
        if (idx >= 0 && idx < all.size()) pDesc->setText(all[idx].descriptionRu);
    });
    connect(applyProfBtn, &QPushButton::clicked, this, [this, applyProfBtn]() {
        if (!m_appsProfileCombo) return;
        QString profId = m_appsProfileCombo->currentData().toString();
        QString profTitle = m_appsProfileCombo->currentText();
        if (QMessageBox::question(this, "Применить профиль",
                QString("Удалить лишние стандартные программы для профиля «%1»?\n(Store и нужные утилиты профиля останутся)").arg(profTitle)) != QMessageBox::Yes) {
            return;
        }
        if (!promptRestoreBeforeCriticalChange("Применение профиля встроенных программ Windows 11")) {
            return;
        }
        applyProfBtn->setEnabled(false);
        if (m_appsProgressBar) m_appsProgressBar->setVisible(true);
        m_appsFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 12px;");
        m_appsFeedbackLabel->setText("Применение профиля в фоне...");
        std::thread([this, profId, applyProfBtn]() {
            QString summary;
            BuiltinAppsManager::applyProfile(profId, &summary);
            QMetaObject::invokeMethod(this, [this, summary, applyProfBtn]() {
                applyProfBtn->setEnabled(true);
                if (m_appsProgressBar) m_appsProgressBar->setVisible(false);
                m_appsFeedbackLabel->setStyleSheet("color: #6CCB5F; font-size: 12px;");
                m_appsFeedbackLabel->setText(summary);
                m_builtinApps.clear();
                reloadBuiltinAppsTable();
            }, Qt::QueuedConnection);
        }).detach();
    });

    pbl->addWidget(pTitle);
    pbl->addWidget(m_appsProfileCombo);
    pbl->addWidget(pDesc, 1);
    pbl->addWidget(applyProfBtn);
    layout->addWidget(profBar);

    m_appsProgressBar = new QProgressBar(page);
    m_appsProgressBar->setRange(0, 0);
    m_appsProgressBar->setFixedHeight(5);
    m_appsProgressBar->setTextVisible(false);
    m_appsProgressBar->setVisible(false);
    m_appsProgressBar->setStyleSheet("QProgressBar { background-color: rgba(255,255,255,0.08); border-radius: 2px; } QProgressBar::chunk { background-color: #60CDFF; border-radius: 2px; }");
    layout->addWidget(m_appsProgressBar);

    auto* splitRow = new QHBoxLayout();
    splitRow->setSpacing(12);

    m_appsCatTree = new QTreeWidget(page);
    m_appsCatTree->setHeaderHidden(true);
    m_appsCatTree->setAnimated(true);
    m_appsCatTree->setFixedWidth(200);
    m_appsCatTree->setStyleSheet(
        "QTreeWidget { background-color: rgba(255,255,255,0.045); color: #FFFFFF; "
        "border: 1px solid rgba(255,255,255,0.10); border-radius: 8px; padding: 6px; font-size: 12.5px; }"
        "QTreeWidget::item:selected { background-color: rgba(96,205,255,0.22); border-radius: 4px; }"
    );
    auto* rootCat = new QTreeWidgetItem(m_appsCatTree, {"Все программы"});
    for (const QString& c : QStringList{"Система / ИИ", "Игры / Xbox", "Интернет", "Мультимедиа", "Утилиты", "Компоненты Windows"}) {
        new QTreeWidgetItem(rootCat, {c});
    }
    rootCat->setExpanded(true);
    m_appsCatTree->setCurrentItem(rootCat);
    splitRow->addWidget(m_appsCatTree);

    m_appsViewStack = new QStackedWidget(page);
    m_builtinAppsTable = new QTableWidget(m_appsViewStack);
    m_builtinAppsTable->setColumnCount(4);
    m_builtinAppsTable->setHorizontalHeaderLabels({"Режим", "Программа / Компонент", "Категория", "Описание"});
    m_builtinAppsTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_builtinAppsTable->horizontalHeader()->setStretchLastSection(true);
    m_builtinAppsTable->setColumnWidth(0, 128);
    m_builtinAppsTable->setColumnWidth(1, 220);
    m_builtinAppsTable->setColumnWidth(2, 138);
    m_builtinAppsTable->setColumnWidth(3, 350);
    m_builtinAppsTable->verticalHeader()->setVisible(false);
    m_builtinAppsTable->verticalHeader()->setDefaultSectionSize(30);
    m_builtinAppsTable->setIconSize(QSize(26, 26));
    m_builtinAppsTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_builtinAppsTable->setStyleSheet(
        "QTableWidget { background-color: rgba(255,255,255,0.05); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.12); border-radius: 6px; font-size: 12.5px; }"
        "QHeaderView::section { background-color: rgba(255,255,255,0.08); color: #FFFFFF; border: none; padding: 6px 10px; }"
    );
    m_appsViewStack->addWidget(m_builtinAppsTable);

    m_appsTileScroll = new QScrollArea(m_appsViewStack);
    m_appsTileScroll->setWidgetResizable(true);
    m_appsTileScroll->setFrameShape(QFrame::NoFrame);
    m_appsTileScroll->setStyleSheet("QScrollArea { background: rgba(255,255,255,0.03); border: 1px solid rgba(255,255,255,0.10); border-radius: 12px; }");
    m_appsTileHost = new QWidget(m_appsTileScroll);
    m_appsTileHost->setStyleSheet("background: transparent;");
    m_appsTileGrid = new QGridLayout(m_appsTileHost);
    m_appsTileGrid->setContentsMargins(12, 12, 12, 12);
    m_appsTileGrid->setSpacing(10);
    m_appsTileScroll->setWidget(m_appsTileHost);
    m_appsViewStack->addWidget(m_appsTileScroll);

    splitRow->addWidget(m_appsViewStack, 1);
    layout->addLayout(splitRow, 1);

    connect(m_appsViewCombo, &QComboBox::currentIndexChanged, this, [this]() {
        QString c = (m_appsCatTree && m_appsCatTree->currentItem()) ? m_appsCatTree->currentItem()->text(0) : QString();
        reloadBuiltinAppsTable(c == "Все программы" ? QString() : c);
    });

    m_appsFeedbackLabel = new QLabel(page);
    m_appsFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 12px;");
    layout->addWidget(m_appsFeedbackLabel);

    connect(refreshBtn, &QPushButton::clicked, this, [this]() { m_builtinApps.clear(); reloadBuiltinAppsTable(); });
    connect(m_appsCatTree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* cur, QTreeWidgetItem*) {
        if (!cur) return;
        QString c = cur->text(0);
        reloadBuiltinAppsTable(c == "Все программы" ? QString() : c);
    });

    return page;
}

void MainWindow::reloadBuiltinAppsTable(const QString& categoryFilter) {
    if (!m_builtinAppsTable) return;
    if (m_builtinApps.isEmpty()) {
        if (m_builtinAppsLoading) return;
        m_builtinAppsLoading = true;
        showTabLoadingOverlay(2, "Загрузка встроенных программ Windows 11…");
        std::thread([this, categoryFilter]() {
            auto loaded = BuiltinAppsManager::loadApps();
            QMetaObject::invokeMethod(this, [this, loaded, categoryFilter]() {
                m_builtinApps = loaded;
                m_builtinAppsLoading = false;
                hideTabLoadingOverlay(2);
                reloadBuiltinAppsTable(categoryFilter);
            }, Qt::QueuedConnection);
        }).detach();
        return;
    }

    m_builtinAppsTable->setSortingEnabled(false);
    m_builtinAppsTable->blockSignals(true);
    m_builtinAppsTable->setRowCount(0);

    auto makeIconWithPercent = [](const QIcon& base, int pct) -> QIcon {
        QPixmap pm(32, 32);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setOpacity(0.45);
        base.paint(&p, 2, 2, 28, 28);
        p.setOpacity(1.0);
        p.setPen(QPen(QColor(255, 255, 255, 50), 3.0));
        p.setBrush(QColor(10, 16, 28, 175));
        p.drawEllipse(3, 3, 26, 26);
        p.setPen(QPen(QColor("#38BDF8"), 3.0, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(3, 3, 26, 26, 90 * 16, -qRound(360.0 * qBound(0, pct, 100) / 100.0) * 16);
        p.setPen(QColor("#FFFFFF"));
        p.setFont(QFont("Segoe UI", 7, QFont::Bold));
        p.drawText(pm.rect(), Qt::AlignCenter, QString("%1%").arg(qBound(0, pct, 100)));
        return QIcon(pm);
    };

    for (int i = 0; i < m_builtinApps.size(); ++i) {
        const auto& a = m_builtinApps[i];
        QString cat = builtinAppCategory(a);
        if (!categoryFilter.isEmpty() && cat != categoryFilter) continue;

        int row = m_builtinAppsTable->rowCount();
        m_builtinAppsTable->insertRow(row);

        auto* sortStub = new NumericSortItem();
        sortStub->setData(Qt::UserRole, i);
        sortStub->setData(Qt::UserRole + 1, static_cast<int>(a.state));
        sortStub->setData(Qt::UserRole + 2, a.id);
        m_builtinAppsTable->setItem(row, 0, sortStub);

        QIcon baseIcon = BuiltinAppsManager::iconForApp(a);
        auto* titleItem = new NumericSortItem(baseIcon, a.title);
        m_builtinAppsTable->setItem(row, 1, titleItem);
        m_builtinAppsTable->setItem(row, 2, new NumericSortItem(cat));
        m_builtinAppsTable->setItem(row, 3, new NumericSortItem(a.description));

        auto* stateCombo = new QComboBox(m_builtinAppsTable);
        stateCombo->addItem("🟢 Установлен", static_cast<int>(BuiltinAppState::Installed));
        stateCombo->addItem("❄ Заморожен",  static_cast<int>(BuiltinAppState::Frozen));
        stateCombo->addItem("🔴 Удалён",     static_cast<int>(BuiltinAppState::Removed));
        stateCombo->setCurrentIndex(static_cast<int>(a.state));
        auto styleCombo = [](QComboBox* cb, BuiltinAppState st) {
            QString bd = (st == BuiltinAppState::Installed) ? "rgba(108,203,95,0.50)"
                       : (st == BuiltinAppState::Frozen)    ? "rgba(96,205,255,0.55)"
                                                            : "rgba(255,110,125,0.50)";
            cb->setStyleSheet(QString("QComboBox{background:rgba(16,22,34,0.92);color:#FFFFFF;border:1px solid %1;border-radius:5px;padding:2px 6px;font-size:11px;font-weight:600;}").arg(bd));
        };
        styleCombo(stateCombo, a.state);

        QString appId = a.id;
        connect(stateCombo, &QComboBox::currentIndexChanged, this, [this, appId, stateCombo, makeIconWithPercent, styleCombo](int newIdx) {
            int curIdx = -1;
            for (int k = 0; k < m_builtinApps.size(); ++k) {
                if (m_builtinApps[k].id == appId) { curIdx = k; break; }
            }
            if (curIdx < 0) return;
            auto target = static_cast<BuiltinAppState>(newIdx);
            if (m_builtinApps[curIdx].state == target) return;

            auto findRowByAppId = [this, appId]() -> int {
                if (!m_builtinAppsTable) return -1;
                for (int r = 0; r < m_builtinAppsTable->rowCount(); ++r) {
                    if (QTableWidgetItem* stIt = m_builtinAppsTable->item(r, 0)) {
                        if (stIt->data(Qt::UserRole + 2).toString() == appId) return r;
                    }
                }
                return -1;
            };

            stateCombo->setEnabled(false);
            int rNow = findRowByAppId();
            if (rNow >= 0) {
                if (QTableWidgetItem* tIt = m_builtinAppsTable->item(rNow, 1)) {
                    tIt->setIcon(makeIconWithPercent(BuiltinAppsManager::iconForApp(m_builtinApps[curIdx]), 5));
                }
            }
            if (m_appsFeedbackLabel) {
                m_appsFeedbackLabel->setStyleSheet("color:#60CDFF;font-size:12px;");
                m_appsFeedbackLabel->setText(QString("⏳ Применяем режим для «%1»…").arg(m_builtinApps[curIdx].title));
            }
            BuiltinAppEntry copyEntry = m_builtinApps[curIdx];
            QPointer<MainWindow> self(this);
            QPointer<QComboBox> cbPtr(stateCombo);
            // ВАЖНО: не захватываем QIcon/QPixmap в std::thread — только POD/QString/QPointer!
            std::thread([self, appId, copyEntry, target, cbPtr, makeIconWithPercent, styleCombo]() mutable {
                QString msg;
                bool ok = BuiltinAppsManager::setAppState(copyEntry, target,
                    [self, appId, makeIconWithPercent](int pct, const QString& stText) {
                        QMetaObject::invokeMethod(qApp, [self, appId, pct, stText, makeIconWithPercent]() {
                            if (!self || !self->m_builtinAppsTable) return;
                            for (int r = 0; r < self->m_builtinAppsTable->rowCount(); ++r) {
                                QTableWidgetItem* stIt = self->m_builtinAppsTable->item(r, 0);
                                if (stIt && stIt->data(Qt::UserRole + 2).toString() == appId) {
                                    int idx = stIt->data(Qt::UserRole).toInt();
                                    if (idx >= 0 && idx < self->m_builtinApps.size()) {
                                        if (QTableWidgetItem* tIt = self->m_builtinAppsTable->item(r, 1)) {
                                            tIt->setIcon(makeIconWithPercent(BuiltinAppsManager::iconForApp(self->m_builtinApps[idx]), pct));
                                        }
                                    }
                                    break;
                                }
                            }
                            if (self->m_appsFeedbackLabel) self->m_appsFeedbackLabel->setText("⏳ " + stText);
                        }, Qt::QueuedConnection);
                    }, &msg);
                QMetaObject::invokeMethod(qApp, [self, appId, copyEntry, ok, msg, cbPtr, styleCombo]() {
                    if (!self) return;
                    for (int k = 0; k < self->m_builtinApps.size(); ++k) {
                        if (self->m_builtinApps[k].id == appId) {
                            self->m_builtinApps[k] = copyEntry;
                            break;
                        }
                    }
                    if (self->m_builtinAppsTable) {
                        for (int r = 0; r < self->m_builtinAppsTable->rowCount(); ++r) {
                            QTableWidgetItem* stIt = self->m_builtinAppsTable->item(r, 0);
                            if (stIt && stIt->data(Qt::UserRole + 2).toString() == appId) {
                                stIt->setData(Qt::UserRole + 1, static_cast<int>(copyEntry.state));
                                if (QTableWidgetItem* tIt = self->m_builtinAppsTable->item(r, 1)) {
                                    tIt->setIcon(BuiltinAppsManager::iconForApp(copyEntry));
                                }
                                break;
                            }
                        }
                    }
                    if (cbPtr) {
                        cbPtr->blockSignals(true);
                        cbPtr->setCurrentIndex(static_cast<int>(copyEntry.state));
                        styleCombo(cbPtr, copyEntry.state);
                        cbPtr->setEnabled(true);
                        cbPtr->blockSignals(false);
                    }
                    if (self->m_appsFeedbackLabel) {
                        self->m_appsFeedbackLabel->setStyleSheet(ok ? "color:#6CCB5F;font-size:12px;" : "color:#FF99A4;font-size:12px;");
                        self->m_appsFeedbackLabel->setText(msg);
                    }
                }, Qt::QueuedConnection);
            }).detach();
        });
        m_builtinAppsTable->setCellWidget(row, 0, stateCombo);
    }
    m_builtinAppsTable->blockSignals(false);
    m_builtinAppsTable->setSortingEnabled(true);

    // Отображение в стиле Apple (Плитки / Сетка иконок) с настоящими иконками Windows 11
    int vMode = m_appsViewCombo ? m_appsViewCombo->currentIndex() : 0;
    if (m_appsViewStack && m_appsTileGrid && vMode > 0) {
        while (QLayoutItem* item = m_appsTileGrid->takeAt(0)) {
            if (QWidget* w = item->widget()) { w->hide(); w->deleteLater(); }
            delete item;
        }
        int cols = (vMode == 2) ? 5 : 3;
        int pos = 0;
        for (int i = 0; i < m_builtinApps.size(); ++i) {
            const auto& a = m_builtinApps[i];
            QString cat = builtinAppCategory(a);
            if (!categoryFilter.isEmpty() && cat != categoryFilter) continue;

            auto* card = new QFrame(m_appsTileHost);
            card->setStyleSheet(QString(
                "QFrame { background-color: rgba(255,255,255,0.055); border: 1px solid %1; border-radius: 14px; }"
                "QFrame:hover { background-color: rgba(255,255,255,0.10); border-color: rgba(96,205,255,0.55); }"
            ).arg(a.installedOrEnabled ? "rgba(108,203,95,0.45)" : "rgba(255,255,255,0.12)"));
            card->setToolTip(a.description);
            auto* icLbl = new QLabel(card);
            icLbl->setPixmap(BuiltinAppsManager::iconForApp(a).pixmap(vMode == 2 ? 44 : 36, vMode == 2 ? 44 : 36));
            icLbl->setAlignment(Qt::AlignCenter);
            icLbl->setStyleSheet("border: none; background: transparent;");
            auto* nameLbl = new QLabel(a.title, card);
            nameLbl->setWordWrap(true);
            nameLbl->setStyleSheet("color: #FFFFFF; font-size: 11.5px; font-weight: 600; border: none; background: transparent;");
            auto* tileCombo = new QComboBox(card);
            tileCombo->addItem("🟢 Установлен", static_cast<int>(BuiltinAppState::Installed));
            tileCombo->addItem("❄ Заморожен",  static_cast<int>(BuiltinAppState::Frozen));
            tileCombo->addItem("🔴 Удалён",     static_cast<int>(BuiltinAppState::Removed));
            tileCombo->setCurrentIndex(static_cast<int>(a.state));
            tileCombo->setStyleSheet("QComboBox{background:rgba(16,22,34,0.92);color:#FFFFFF;border:1px solid rgba(255,255,255,0.20);border-radius:5px;padding:2px 6px;font-size:10.5px;}");
            QString tileAppId = a.id;
            connect(tileCombo, &QComboBox::currentIndexChanged, this, [this, tileAppId, tileCombo, categoryFilter](int newIdx) {
                int curIdx = -1;
                for (int k = 0; k < m_builtinApps.size(); ++k) {
                    if (m_builtinApps[k].id == tileAppId) { curIdx = k; break; }
                }
                if (curIdx < 0) return;
                auto target = static_cast<BuiltinAppState>(newIdx);
                if (m_builtinApps[curIdx].state == target) return;
                tileCombo->setEnabled(false);
                if (m_appsFeedbackLabel) {
                    m_appsFeedbackLabel->setStyleSheet("color:#60CDFF;font-size:12px;");
                    m_appsFeedbackLabel->setText(QString("⏳ Применяем режим для «%1»…").arg(m_builtinApps[curIdx].title));
                }
                BuiltinAppEntry copyEntry = m_builtinApps[curIdx];
                QPointer<MainWindow> self(this);
                std::thread([self, tileAppId, copyEntry, target, categoryFilter]() mutable {
                    QString msg;
                    bool ok = BuiltinAppsManager::setAppState(copyEntry, target, nullptr, &msg);
                    QMetaObject::invokeMethod(qApp, [self, tileAppId, copyEntry, ok, msg, categoryFilter]() {
                        if (!self) return;
                        for (int k = 0; k < self->m_builtinApps.size(); ++k) {
                            if (self->m_builtinApps[k].id == tileAppId) { self->m_builtinApps[k] = copyEntry; break; }
                        }
                        if (self->m_appsFeedbackLabel) {
                            self->m_appsFeedbackLabel->setStyleSheet(ok ? "color:#6CCB5F;font-size:12px;" : "color:#FF99A4;font-size:12px;");
                            self->m_appsFeedbackLabel->setText(msg);
                        }
                        self->reloadBuiltinAppsTable(categoryFilter);
                    }, Qt::QueuedConnection);
                }).detach();
            });
            auto* chk = tileCombo;

            if (vMode == 2) {
                card->setFixedHeight(128);
                auto* vl = new QVBoxLayout(card);
                vl->setContentsMargins(8, 10, 8, 8);
                vl->setSpacing(4);
                nameLbl->setAlignment(Qt::AlignCenter);
                vl->addWidget(icLbl);
                vl->addWidget(nameLbl);
                vl->addWidget(chk, 0, Qt::AlignCenter);
            } else {
                card->setMinimumHeight(76);
                auto* hl = new QHBoxLayout(card);
                hl->setContentsMargins(12, 8, 12, 8);
                hl->setSpacing(10);
                auto* col = new QVBoxLayout();
                col->addWidget(nameLbl);
                col->addWidget(chk);
                hl->addWidget(icLbl);
                hl->addLayout(col, 1);
            }
            m_appsTileGrid->addWidget(card, pos / cols, pos % cols);
            ++pos;
        }
        m_appsTileGrid->setRowStretch((pos + cols - 1) / cols, 1);
        m_appsViewStack->setCurrentIndex(1);
    } else if (m_appsViewStack) {
        m_appsViewStack->setCurrentIndex(0);
    }
}

QWidget* MainWindow::createUninstallerTab() {
    auto* page = new QWidget(this);
    page->setStyleSheet("background: transparent;");
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 4, 0, 0);
    layout->setSpacing(10);

    auto* headerRow = new QHBoxLayout();
    headerRow->setSpacing(8);
    auto* titleLabel = new QLabel("Полное удаление программ + очистка хвостов и пустых папок", page);
    titleLabel->setStyleSheet("color: #FFFFFF; font-size: 18px; font-weight: 600;");

    m_uninstDriveCombo = new QComboBox(page);
    m_uninstDriveCombo->addItem("Все диски", QString());
    for (const QFileInfo& drv : QDir::drives()) {
        QString rootPath = QDir::toNativeSeparators(drv.absoluteFilePath());
        m_uninstDriveCombo->addItem(QString("Диск %1").arg(rootPath), rootPath);
    }
    m_uninstDriveCombo->setStyleSheet(
        "QComboBox { background-color: rgba(255,255,255,0.08); color: #FFFFFF; "
        "border: 1px solid rgba(255,255,255,0.16); border-radius: 6px; padding: 5px 10px; font-size: 12px; }"
    );

    m_uninstSearchEdit = new QLineEdit(page);
    m_uninstSearchEdit->setPlaceholderText("Поиск программы...");
    m_uninstSearchEdit->setFixedWidth(220);
    m_uninstSearchEdit->setStyleSheet(
        "QLineEdit { background-color: rgba(255,255,255,0.06); color: #FFFFFF; "
        "border: 1px solid rgba(255,255,255,0.14); border-radius: 6px; padding: 5px 9px; font-size: 12px; }"
    );

    auto* refreshBtn = new QPushButton("Обновить", page);
    refreshBtn->setStyleSheet(
        "QPushButton { background-color: rgba(255,255,255,0.08); color: #FFFFFF; "
        "border: 1px solid rgba(255,255,255,0.14); border-radius: 6px; padding: 6px 12px; font-size: 12px; }"
    );

    m_uninstViewCombo = new QComboBox(page);
    m_uninstViewCombo->addItems({"Плитки", "Сетка", "Список", "Таблица"});
    m_uninstViewCombo->setStyleSheet(
        "QComboBox { background-color: rgba(255,255,255,0.08); color: #FFFFFF; "
        "border: 1px solid rgba(255,255,255,0.16); border-radius: 6px; padding: 5px 8px; font-size: 11.5px; }"
    );

    m_uninstSafetyCombo = new QComboBox(page);
    m_uninstSafetyCombo->addItems({"Все программы", "🟡 Кандидаты на удаление", "🟢 Безопасно удалять", "🔴 Системные (не трогать)"});
    m_uninstSafetyCombo->setStyleSheet(
        "QComboBox { background-color: rgba(255,255,255,0.08); color: #FFFFFF; "
        "border: 1px solid rgba(255,255,255,0.16); border-radius: 6px; padding: 5px 8px; font-size: 11.5px; }"
    );

    m_uninstGroupChk = new QCheckBox("Группировать", page);
    m_uninstGroupChk->setChecked(true);
    m_uninstGroupChk->setToolTip("Объединяет повторяющиеся пакеты (Windows SDK, WinRT Intellisense, Visual C++, .NET) в одну карточку с выбором версий внутри");
    m_uninstGroupChk->setStyleSheet("color: rgba(255,255,255,0.90); font-size: 11.5px;");

    auto* analyzeAppsBtn = new PillExpandButton(makeFluentGlyphIcon("\uE721", QColor("#E2D9FF")), "Автоанализ", QColor("#B4A0FF"), page);
    analyzeAppsBtn->setCompactHeight(34);

    auto* scanOldBtn = new PillExpandButton(makeFluentGlyphIcon("\uE8B7", QColor("#60CDFF")), "Найти старые программы", QColor("#60CDFF"), page);
    scanOldBtn->setCompactHeight(34);
    scanOldBtn->setToolTip("Сканирует диски или выбранную папку на ранее установленные программы и связывает их с Windows");

    auto* moveDriveBtn = new PillExpandButton(makeFluentGlyphIcon("\uE8DE", QColor("#24D37F")), "Перенести на диск", QColor("#24D37F"), page);
    moveDriveBtn->setCompactHeight(34);
    moveDriveBtn->setToolTip("Переносит выбранную программу на другой диск с сохранением всех ярлыков (NTFS Junction)");

    auto* openAppDirBtn = new PillExpandButton(makeFluentGlyphIcon("\uE838", QColor("#FCE100")), "Открыть папку", QColor("#FCE100"), page);
    openAppDirBtn->setCompactHeight(34);
    openAppDirBtn->setToolTip("Открывает расположение выбранной программы в Проводнике Windows");
    connect(openAppDirBtn, &QAbstractButton::clicked, this, [this]() {
        int selIdx = m_uninstSelectedIdx;
        if (m_uninstTable && m_uninstViewStack && m_uninstViewStack->currentIndex() == 1 && m_uninstTable->currentRow() >= 0) {
            if (auto* it = m_uninstTable->item(m_uninstTable->currentRow(), 0)) selIdx = it->data(Qt::UserRole).toInt();
        }
        if (selIdx < 0 || selIdx >= m_installedPrograms.size()) {
            QMessageBox::information(this, "Открыть папку", "Сначала выберите программу.");
            return;
        }
        const QString loc = QDir::toNativeSeparators(m_installedPrograms[selIdx].installLocation.trimmed());
        if (loc.isEmpty() || !QDir(loc).exists()) {
            QMessageBox::information(this, "Открыть папку", "У этой программы не указана или не найдена папка установки.");
            return;
        }
        QDesktopServices::openUrl(QUrl::fromLocalFile(loc));
    });

    connect(scanOldBtn, &QAbstractButton::clicked, this, [this]() {
        QMessageBox modeBox(this);
        modeBox.setWindowTitle("Поиск ранее установленных программ");
        modeBox.setText("Где искать ранее установленные программы?");
        QPushButton* autoBtn = modeBox.addButton("Автоскан всех дисков", QMessageBox::AcceptRole);
        QPushButton* pickBtn = modeBox.addButton("Выбрать папку...", QMessageBox::ActionRole);
        modeBox.addButton("Отмена", QMessageBox::RejectRole);
        modeBox.exec();
        QString customDir;
        if (modeBox.clickedButton() == pickBtn) {
            customDir = QFileDialog::getExistingDirectory(this, "Выберите папку с ранее установленными программами");
            if (customDir.isEmpty()) return;
        } else if (modeBox.clickedButton() != autoBtn) {
            return;
        }
        const auto cands = AppUninstaller::scanOrphanedPrograms(customDir);
        if (cands.isEmpty()) {
            QMessageBox::information(this, "Поиск программ", "Новых незарегистрированных программ не найдено.");
            return;
        }
        QDialog dlg(this);
        dlg.setWindowTitle(QString("Найдено программ: %1 — связать с Windows").arg(cands.size()));
        dlg.resize(740, 480);
        dlg.setStyleSheet("QDialog { background: #141923; color: #FFFFFF; } QTableWidget { background: rgba(255,255,255,0.05); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.14); } QPushButton { background: #60CDFF; color: #001F2A; border: none; border-radius: 7px; padding: 7px 14px; font-weight: 700; }");
        auto* vl = new QVBoxLayout(&dlg);
        auto* tbl = new QTableWidget(&dlg);
        tbl->setColumnCount(3);
        tbl->setHorizontalHeaderLabels({"Программа", "Папка", "Исполняемый файл"});
        tbl->horizontalHeader()->setStretchLastSection(true);
        tbl->setColumnWidth(0, 190);
        tbl->setColumnWidth(1, 260);
        tbl->verticalHeader()->setVisible(false);
        for (int i = 0; i < cands.size(); ++i) {
            int r = tbl->rowCount();
            tbl->insertRow(r);
            auto* nIt = new QTableWidgetItem(cands[i].name);
            nIt->setFlags(nIt->flags() | Qt::ItemIsUserCheckable);
            nIt->setCheckState(Qt::Checked);
            nIt->setData(Qt::UserRole, i);
            tbl->setItem(r, 0, nIt);
            tbl->setItem(r, 1, new QTableWidgetItem(cands[i].folderPath));
            tbl->setItem(r, 2, new QTableWidgetItem(cands[i].mainExePath));
        }
        vl->addWidget(tbl, 1);
        auto* linkBtn = new QPushButton("Связать отмеченные с системой", &dlg);
        connect(linkBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
        vl->addWidget(linkBtn);
        if (dlg.exec() == QDialog::Accepted) {
            int linked = 0;
            for (int r = 0; r < tbl->rowCount(); ++r) {
                auto* it = tbl->item(r, 0);
                if (it && it->checkState() == Qt::Checked) {
                    int idx = it->data(Qt::UserRole).toInt();
                    if (idx >= 0 && idx < cands.size() && AppUninstaller::registerProgramInSystem(cands[idx])) ++linked;
                }
            }
            reloadUninstallerTable(m_uninstSearchEdit ? m_uninstSearchEdit->text() : QString());
            if (m_uninstFeedbackLabel) {
                m_uninstFeedbackLabel->setStyleSheet("color: #6CCB5F; font-size: 12px;");
                m_uninstFeedbackLabel->setText(QString("Связано с системой и добавлено в список: %1 программ(ы).").arg(linked));
            }
        }
    });

    connect(moveDriveBtn, &QAbstractButton::clicked, this, [this]() {
        int selIdx = m_uninstSelectedIdx;
        if (m_uninstTable && m_uninstViewStack && m_uninstViewStack->currentIndex() == 1 && m_uninstTable->currentRow() >= 0) {
            if (auto* it = m_uninstTable->item(m_uninstTable->currentRow(), 0)) selIdx = it->data(Qt::UserRole).toInt();
        }
        if (selIdx < 0 && !m_uninstQueueIndices.isEmpty()) selIdx = m_uninstQueueIndices.first();
        if (selIdx < 0 || selIdx >= m_installedPrograms.size()) {
            QMessageBox::information(this, "Перенос программы", "Сначала выберите программу в таблице (или добавьте в очередь справа), затем нажмите «Перенести на диск».");
            return;
        }
        const InstalledProgram app = m_installedPrograms[selIdx];
        QString targetDir = QFileDialog::getExistingDirectory(this, "Выберите папку на другом диске для переноса «" + app.displayName + "»");
        if (targetDir.isEmpty()) return;
        if (m_uninstFeedbackLabel) {
            m_uninstFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 12px;");
            m_uninstFeedbackLabel->setText("Перенос «" + app.displayName + "» на " + targetDir + "…");
        }
        std::thread([this, app, targetDir]() {
            QString rep;
            bool ok = AppUninstaller::moveProgramToDrive(app, targetDir, &rep);
            QMetaObject::invokeMethod(this, [this, ok, rep]() {
                if (m_uninstFeedbackLabel) {
                    m_uninstFeedbackLabel->setStyleSheet(ok ? "color: #6CCB5F; font-size: 12px;" : "color: #FF99A4; font-size: 12px;");
                    m_uninstFeedbackLabel->setText(rep);
                }
                if (ok) reloadUninstallerTable(m_uninstSearchEdit ? m_uninstSearchEdit->text() : QString());
                QMessageBox::information(this, ok ? "Перенос завершён" : "Ошибка переноса", rep);
            }, Qt::QueuedConnection);
        }).detach();
    });

    headerRow->addWidget(titleLabel, 1);
    headerRow->addWidget(m_uninstViewCombo);
    headerRow->addWidget(m_uninstGroupChk);
    headerRow->addWidget(m_uninstSafetyCombo);
    headerRow->addWidget(m_uninstDriveCombo);
    headerRow->addWidget(m_uninstSearchEdit);
    headerRow->addWidget(scanOldBtn);
    headerRow->addWidget(moveDriveBtn);
    headerRow->addWidget(openAppDirBtn);
    headerRow->addWidget(analyzeAppsBtn);
    headerRow->addWidget(refreshBtn);
    layout->addLayout(headerRow);

    m_uninstAnalysisLbl = new QLabel("Автоанализ: нажмите «Обновить» или «🔍 Автоанализ». Наведите курсор на любую программу для описания из интернета.", page);
    m_uninstAnalysisLbl->setStyleSheet("color: rgba(255,255,255,0.72); font-size: 11px; padding-left: 2px;");
    layout->addWidget(m_uninstAnalysisLbl);

    auto* splitRow = new QHBoxLayout();
    splitRow->setSpacing(12);

    m_uninstViewStack = new QStackedWidget(page);
    m_uninstCatalog = new AppCatalogWidget(m_uninstViewStack);
    m_uninstViewStack->addWidget(m_uninstCatalog); // index 0: Tiles / Grid / Compact

    m_uninstTable = new QTableWidget(m_uninstViewStack);
    m_uninstTable->setColumnCount(7);
    m_uninstTable->setHorizontalHeaderLabels({"Программа", "Безопасность", "Версия", "Последний запуск", "Запусков", "Описание / Издатель", "Папка установки"});
    m_uninstTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_uninstTable->horizontalHeader()->setStretchLastSection(true);
    m_uninstTable->setColumnWidth(0, 200);
    m_uninstTable->setColumnWidth(1, 105);
    m_uninstTable->setColumnWidth(2, 78);
    m_uninstTable->setColumnWidth(3, 120);
    m_uninstTable->setColumnWidth(4, 72);
    m_uninstTable->setColumnWidth(5, 195);
    m_uninstTable->setColumnWidth(6, 175);
    m_uninstTable->verticalHeader()->setVisible(false);
    m_uninstTable->setIconSize(QSize(20, 20));
    m_uninstTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_uninstTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_uninstTable->setStyleSheet(
        "QTableWidget { background-color: rgba(255,255,255,0.05); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.12); border-radius: 6px; font-size: 12px; }"
        "QHeaderView::section { background-color: rgba(255,255,255,0.08); color: #FFFFFF; border: none; padding: 6px 8px; }"
    );
    m_uninstViewStack->addWidget(m_uninstTable); // index 1: Table
    splitRow->addWidget(m_uninstViewStack, 3);

    // Правая колонка: очередь удаления и очистка остатков / пустых папок
    auto* queueCard = new QFrame(page);
    queueCard->setFixedWidth(320);
    queueCard->setStyleSheet(
        "QFrame { background-color: rgba(255,255,255,0.05); "
        "border: 1px solid rgba(96,205,255,0.25); border-radius: 8px; }"
    );
    auto* ql = new QVBoxLayout(queueCard);
    ql->setContentsMargins(12, 10, 12, 10);
    ql->setSpacing(8);

    auto* qTitle = new QLabel("Очередь удаления программ", queueCard);
    qTitle->setStyleSheet("color: #60CDFF; font-size: 13px; font-weight: 700; border: none; background: transparent;");
    ql->addWidget(qTitle);

    m_uninstCleanLeftoversChk = new QCheckBox("Очищать остатки и пустые папки", queueCard);
    m_uninstCleanLeftoversChk->setChecked(true);
    m_uninstCleanLeftoversChk->setStyleSheet("color: #FFFFFF; font-size: 12px; border: none; background: transparent;");
    ql->addWidget(m_uninstCleanLeftoversChk);

    m_addToQueueBtn = new QPushButton("+ Добавить выбранную в очередь", queueCard);
    m_addToQueueBtn->setStyleSheet(
        "QPushButton { background-color: rgba(96, 205, 255, 0.18); color: #60CDFF; "
        "border: 1px solid rgba(96, 205, 255, 0.40); border-radius: 6px; padding: 6px 10px; font-size: 12px; font-weight: 600; }"
    );
    ql->addWidget(m_addToQueueBtn);

    m_uninstQueueList = new QListWidget(queueCard);
    m_uninstQueueList->setStyleSheet(
        "QListWidget { background-color: rgba(0,0,0,0.22); color: #FFFFFF; "
        "border: 1px solid rgba(255,255,255,0.12); border-radius: 6px; font-size: 12px; padding: 4px; }"
    );
    ql->addWidget(m_uninstQueueList, 1);

    auto* qBtnsRow = new QHBoxLayout();
    m_runQueueBtn = new QPushButton("Удалить очередь", queueCard);
    m_runQueueBtn->setStyleSheet(
        "QPushButton { background-color: rgba(255,110,125,0.24); color: #FF99A4; "
        "border: 1px solid rgba(255,110,125,0.48); border-radius: 6px; padding: 7px 10px; font-size: 12px; font-weight: 700; }"
    );
    m_clearQueueBtn = new QPushButton("Очистить список", queueCard);
    m_clearQueueBtn->setStyleSheet(
        "QPushButton { background-color: rgba(255,255,255,0.08); color: #FFFFFF; "
        "border: 1px solid rgba(255,255,255,0.16); border-radius: 6px; padding: 7px 10px; font-size: 12px; }"
    );
    qBtnsRow->addWidget(m_runQueueBtn, 1);
    qBtnsRow->addWidget(m_clearQueueBtn);
    ql->addLayout(qBtnsRow);

    splitRow->addWidget(queueCard);
    layout->addLayout(splitRow, 1);

    auto* actionRow = new QHBoxLayout();
    auto* uninstBtn = new QPushButton("Удалить выбранную сразу + остатки и пустые папки", page);
    uninstBtn->setStyleSheet("QPushButton { background-color: rgba(255,110,125,0.20); color: #FF99A4; border: 1px solid rgba(255,110,125,0.45); border-radius: 6px; padding: 7px 14px; font-size: 12.5px; font-weight: 600; }");
    m_uninstFeedbackLabel = new QLabel(page);
    m_uninstFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 12px;");
    actionRow->addWidget(uninstBtn);
    actionRow->addWidget(m_uninstFeedbackLabel, 1);
    layout->addLayout(actionRow);

    connect(refreshBtn, &QPushButton::clicked, this, [this]() { m_installedPrograms.clear(); reloadUninstallerTable(m_uninstSearchEdit->text()); });
    connect(m_uninstDriveCombo, &QComboBox::currentIndexChanged, this, [this]() { reloadUninstallerTable(m_uninstSearchEdit->text()); });
    connect(m_uninstViewCombo, &QComboBox::currentIndexChanged, this, [this]() { reloadUninstallerTable(m_uninstSearchEdit->text()); });
    connect(m_uninstSafetyCombo, &QComboBox::currentIndexChanged, this, [this]() { reloadUninstallerTable(m_uninstSearchEdit->text()); });
    connect(m_uninstGroupChk, &QCheckBox::toggled, this, [this]() { reloadUninstallerTable(m_uninstSearchEdit->text()); });
    connect(m_uninstSearchEdit, &QLineEdit::textChanged, this, [this](const QString& txt) { reloadUninstallerTable(txt); });
    connect(m_uninstCatalog, &AppCatalogWidget::selectionChanged, this, [this](int idx) {
        m_uninstSelectedIdx = idx;
        if (idx >= 0 && idx < m_installedPrograms.size() && m_uninstFeedbackLabel) {
            const auto& a = m_installedPrograms[idx];
            auto sr = AppCatalogHelper::analyzeSafety(a);
            m_uninstFeedbackLabel->setText(QString("Выбрано: %1  •  %2 (%3)").arg(a.displayName, sr.badgeText, sr.reasonRu));
        }
    });
    connect(m_uninstCatalog, &AppCatalogWidget::programDoubleClicked, this, [this](int idx) {
        m_uninstSelectedIdx = idx;
        if (m_addToQueueBtn) m_addToQueueBtn->click();
    });
    connect(analyzeAppsBtn, &QAbstractButton::clicked, this, [this]() {
        if (m_installedPrograms.isEmpty()) m_installedPrograms = AppUninstaller::loadInstalledPrograms();
        int safeCnt = 0, unusedCnt = 0, critCnt = 0;
        for (const auto& p : m_installedPrograms) {
            auto r = AppCatalogHelper::analyzeSafety(p);
            if (r.level == AppSafetyLevel::SystemCritical) ++critCnt;
            else if (r.level == AppSafetyLevel::UnusedCandidate) ++unusedCnt;
            else ++safeCnt;
        }
        QMessageBox::information(this, "Автоанализ установленных программ",
            QString("Всего записей: %1\n\n"
                    "🟢 Безопасно удалять: %2\n"
                    "🟡 Редко используются / кандидаты на удаление: %3\n"
                    "🔴 Системные компоненты и драйверы (не удалять): %4\n\n"
                    "Совет: выберите в фильтре «🟡 Кандидаты на удаление», чтобы быстро убрать ненужные программы.")
                .arg(m_installedPrograms.size()).arg(safeCnt).arg(unusedCnt).arg(critCnt));
    });

    auto isProtectedSystemOrRootDir = [](const QString& rawPath) -> bool {
    QString cleaned = QDir::cleanPath(QDir::toNativeSeparators(rawPath)).toLower();
    if (cleaned.isEmpty()) return true;

    // Запрещаем любые корни дисков (например "c:/", "d:/", "c:")
    if (cleaned.size() <= 3 && cleaned.contains(':')) return true;
    QDir asDir(cleaned);
    if (asDir.isRoot()) return true;

    // Защищённые системные каталоги Windows
    QString winDir = QDir::cleanPath(qEnvironmentVariable("WINDIR", "C:/Windows")).toLower();
    QString progFiles = QDir::cleanPath(qEnvironmentVariable("ProgramFiles", "C:/Program Files")).toLower();
    QString progFilesX86 = QDir::cleanPath(qEnvironmentVariable("ProgramFiles(x86)", "C:/Program Files (x86)")).toLower();
    QString progData = QDir::cleanPath(qEnvironmentVariable("ProgramData", "C:/ProgramData")).toLower();
    QString userProfile = QDir::cleanPath(qEnvironmentVariable("USERPROFILE")).toLower();
    QString appData = QDir::cleanPath(qEnvironmentVariable("APPDATA")).toLower();
    QString localAppData = QDir::cleanPath(qEnvironmentVariable("LOCALAPPDATA")).toLower();

    QStringList protectedExact = {
        winDir,
        winDir + "/system32",
        winDir + "/syswow64",
        winDir + "/winsxs",
        winDir + "/temp",
        progFiles,
        progFilesX86,
        progData,
        progData + "/microsoft",
        progData + "/microsoft/windows",
        progData + "/microsoft/windows/start menu",
        progData + "/microsoft/windows/start menu/programs",
        localAppData + "/microsoft",
        localAppData + "/microsoft/windows",
        appData + "/microsoft",
        appData + "/microsoft/windows",
        userProfile
    };

    for (const QString& p : protectedExact) {
        if (!p.isEmpty() && cleaned == p) return true;
    }
    return false;
};

auto cleanEmptyDirsNearPath = [&isProtectedSystemOrRootDir](const QString& installPath) -> int {
    if (installPath.trimmed().isEmpty()) return 0;
    int removedDirs = 0;
    QString rootClean = QDir::cleanPath(QDir::toNativeSeparators(installPath));
    if (isProtectedSystemOrRootDir(rootClean)) return 0;

    QDir dir(rootClean);
    if (dir.exists()) {
        QDirIterator it(dir.absolutePath(), QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        QStringList subDirs;
        while (it.hasNext()) {
            QString candidate = QDir::cleanPath(it.next());
            if (!isProtectedSystemOrRootDir(candidate)) {
                subDirs.append(candidate);
            }
        }
        std::sort(subDirs.begin(), subDirs.end(), [](const QString& a, const QString& b) {
            return a.length() > b.length();
        });
        for (const QString& dPath : subDirs) {
            if (isProtectedSystemOrRootDir(dPath)) continue;
            QDir sub(dPath);
            if (sub.entryList(QDir::NoDotAndDotDot | QDir::AllEntries | QDir::Hidden | QDir::System).isEmpty()) {
                if (sub.rmdir(dPath)) ++removedDirs;
            }
        }
        if (!isProtectedSystemOrRootDir(dir.absolutePath()) &&
            dir.entryList(QDir::NoDotAndDotDot | QDir::AllEntries | QDir::Hidden | QDir::System).isEmpty()) {
            QString parentPath = QFileInfo(dir.absolutePath()).absolutePath();
            if (!isProtectedSystemOrRootDir(parentPath) && QDir(parentPath).rmdir(dir.absolutePath())) {
                ++removedDirs;
            }
        }
    }
    return removedDirs;
};

connect(m_addToQueueBtn, &QPushButton::clicked, this, [this]() {
        int idx = m_uninstSelectedIdx;
        if (m_uninstViewCombo && m_uninstViewCombo->currentIndex() == 3) {
            int row = m_uninstTable->currentRow();
            if (row >= 0 && m_uninstTable->item(row, 0)) idx = m_uninstTable->item(row, 0)->data(Qt::UserRole).toInt();
        }
        if (idx < 0 || idx >= m_installedPrograms.size()) return;
        if (!m_uninstQueueIndices.contains(idx)) {
            m_uninstQueueIndices.append(idx);
            const auto& app = m_installedPrograms[idx];
            QString loc = app.installLocation.isEmpty() ? QString("Диск не указан") : app.installLocation;
            m_uninstQueueList->addItem(QString("%1 — [%2]").arg(app.displayName, loc));
            m_uninstFeedbackLabel->setText(QString("Добавлено в очередь: %1 (всего в очереди: %2)").arg(app.displayName).arg(m_uninstQueueIndices.size()));
            reloadUninstallerTable(m_uninstSearchEdit ? m_uninstSearchEdit->text() : QString());
        }
    });

    connect(m_clearQueueBtn, &QPushButton::clicked, this, [this]() {
        m_uninstQueueIndices.clear();
        m_uninstQueueList->clear();
        m_uninstFeedbackLabel->setText("Очередь удаления очищена.");
    });

    connect(m_runQueueBtn, &QPushButton::clicked, this, [this, cleanEmptyDirsNearPath]() {
        if (m_uninstQueueIndices.isEmpty()) {
            m_uninstFeedbackLabel->setText("Очередь удаления пуста.");
            return;
        }
        if (QMessageBox::question(this, "Очередь удаления",
                                  QString("Запустить удаление программ из очереди (%1 шт.)?").arg(m_uninstQueueIndices.size())) != QMessageBox::Yes) {
            return;
        }

        bool doClean = m_uninstCleanLeftoversChk && m_uninstCleanLeftoversChk->isChecked();
        int totalRemovedLeftovers = 0;
        int totalRemovedEmptyDirs = 0;
        int processedCount = 0;

        for (int idx : m_uninstQueueIndices) {
            if (idx < 0 || idx >= m_installedPrograms.size()) continue;
            const InstalledProgram app = m_installedPrograms[idx];
            AppUninstaller::runStandardUninstaller(app, nullptr);
            ++processedCount;

            if (doClean) {
                auto leftovers = AppUninstaller::scanLeftovers(app);
                if (!leftovers.isEmpty()) {
                    totalRemovedLeftovers += AppUninstaller::cleanLeftovers(leftovers, app);
                }
                totalRemovedEmptyDirs += cleanEmptyDirsNearPath(app.installLocation);
            }
        }

        m_uninstQueueIndices.clear();
        m_uninstQueueList->clear();
        m_uninstFeedbackLabel->setStyleSheet("color: #6CCB5F; font-size: 12px;");
        m_uninstFeedbackLabel->setText(QString("Удалено из очереди: %1 | Очищено остатков: %2 | Пустых папок удалено: %3")
            .arg(processedCount).arg(totalRemovedLeftovers).arg(totalRemovedEmptyDirs));
        reloadUninstallerTable(m_uninstSearchEdit->text());
    });

    connect(uninstBtn, &QPushButton::clicked, this, [this, cleanEmptyDirsNearPath]() {
        int idx = m_uninstSelectedIdx;
        if (m_uninstViewCombo && m_uninstViewCombo->currentIndex() == 3) {
            int row = m_uninstTable->currentRow();
            if (row >= 0 && m_uninstTable->item(row, 0)) idx = m_uninstTable->item(row, 0)->data(Qt::UserRole).toInt();
        }
        if (idx < 0 || idx >= m_installedPrograms.size()) return;
        const InstalledProgram app = m_installedPrograms[idx];
        if (QMessageBox::question(this, "Удаление", QString("Удалить «%1» и очистить остатки и пустые папки?").arg(app.displayName)) != QMessageBox::Yes) return;
        AppUninstaller::runStandardUninstaller(app, nullptr);

        int cleanedItems = 0;
        int removedEmptyDirs = 0;
        if (!m_uninstCleanLeftoversChk || m_uninstCleanLeftoversChk->isChecked()) {
            auto leftovers = AppUninstaller::scanLeftovers(app);
            if (!leftovers.isEmpty() && QMessageBox::question(this, "Хвосты и остатки", QString("Найдено остатков: %1. Удалить?").arg(leftovers.size())) == QMessageBox::Yes) {
                cleanedItems = AppUninstaller::cleanLeftovers(leftovers, app);
            }
            removedEmptyDirs = cleanEmptyDirsNearPath(app.installLocation);
        }
        m_uninstFeedbackLabel->setText(QString("Очищено остатков: %1 | Пустых папок удалено: %2").arg(cleanedItems).arg(removedEmptyDirs));
        reloadUninstallerTable(m_uninstSearchEdit->text());
    });

    return page;
}

void MainWindow::reloadUninstallerTable(const QString& filter) {
    if (!m_uninstTable) return;
    if (m_installedPrograms.isEmpty()) {
        if (m_uninstLoading) return;
        m_uninstLoading = true;
        showTabLoadingOverlay(3, "Сканирование установленных программ…");
        std::thread([this, filter]() {
            auto loaded = AppUninstaller::loadInstalledPrograms();
            QMetaObject::invokeMethod(this, [this, loaded, filter]() {
                m_installedPrograms = loaded;
                m_uninstLoading = false;
                hideTabLoadingOverlay(3);
                reloadUninstallerTable(filter);
            }, Qt::QueuedConnection);
        }).detach();
        return;
    }
    QString selectedDrive = m_uninstDriveCombo ? m_uninstDriveCombo->currentData().toString() : QString();
    int safetyFilter = m_uninstSafetyCombo ? m_uninstSafetyCombo->currentIndex() : 0;
    int viewIdx = m_uninstViewCombo ? m_uninstViewCombo->currentIndex() : 0;
    bool grouping = m_uninstGroupChk ? m_uninstGroupChk->isChecked() : true;

    QVector<int> filteredIndices;
    int safeCnt = 0, unusedCnt = 0, critCnt = 0;
    for (int i = 0; i < m_installedPrograms.size(); ++i) {
        const auto& p = m_installedPrograms[i];
        auto sr = AppCatalogHelper::analyzeSafety(p);
        if (sr.level == AppSafetyLevel::SystemCritical) ++critCnt;
        else if (sr.level == AppSafetyLevel::UnusedCandidate) ++unusedCnt;
        else ++safeCnt;

        if (!filter.isEmpty() && !p.displayName.contains(filter, Qt::CaseInsensitive) &&
            !p.publisher.contains(filter, Qt::CaseInsensitive)) continue;
        if (!selectedDrive.isEmpty()) {
            QString normLoc = QDir::toNativeSeparators(p.installLocation);
            QString normUninst = QDir::toNativeSeparators(p.uninstallString);
            bool onDrive = normLoc.startsWith(selectedDrive, Qt::CaseInsensitive) ||
                           normUninst.startsWith(selectedDrive, Qt::CaseInsensitive);
            if (!onDrive) continue;
        }
        if (safetyFilter == 1 && sr.level != AppSafetyLevel::UnusedCandidate) continue;
        if (safetyFilter == 2 && sr.level != AppSafetyLevel::Safe) continue;
        if (safetyFilter == 3 && sr.level != AppSafetyLevel::SystemCritical) continue;
        filteredIndices.append(i);
    }

    auto groups = AppCatalogHelper::buildGroups(m_installedPrograms, filteredIndices, grouping);
    if (m_uninstAnalysisLbl) {
        m_uninstAnalysisLbl->setText(QString("Всего: %1 (%2 %3)  •  🟢 Безопасных: %4  •  🟡 Кандидатов (редко исп.): %5  •  🔴 Системных (не удалять): %6  •  Наведите на карточку для описания")
            .arg(m_installedPrograms.size())
            .arg(grouping ? "групп:" : "показано:")
            .arg(grouping ? groups.size() : filteredIndices.size())
            .arg(safeCnt).arg(unusedCnt).arg(critCnt));
    }

    QSet<int> queuedSet;
    for (int qIdx : m_uninstQueueIndices) queuedSet.insert(qIdx);

    if (m_uninstViewStack && m_uninstCatalog && viewIdx < 3) {
        AppViewMode mode = (viewIdx == 0) ? AppViewMode::Tiles
                         : (viewIdx == 1) ? AppViewMode::Grid
                         : AppViewMode::Compact;
        m_uninstViewStack->setCurrentIndex(0);
        m_uninstCatalog->setPrograms(m_installedPrograms, filteredIndices, queuedSet, mode, grouping);
        return;
    }

    if (m_uninstViewStack) m_uninstViewStack->setCurrentIndex(1);
    m_uninstTable->setSortingEnabled(false);
    m_uninstTable->setRowCount(0);
    for (int idx : filteredIndices) {
        const auto& p = m_installedPrograms[idx];
        auto sr = AppCatalogHelper::analyzeSafety(p);
        int row = m_uninstTable->rowCount();
        m_uninstTable->insertRow(row);
        auto* nameItem = new NumericSortItem(AppUninstaller::iconForProgram(p), p.displayName);
        nameItem->setData(Qt::UserRole, idx);

        auto* safeItem = new NumericSortItem(sr.badgeText);
        safeItem->setToolTip(sr.reasonRu);
        safeItem->setForeground(sr.level == AppSafetyLevel::SystemCritical ? QColor("#FF8A96")
                              : (sr.level == AppSafetyLevel::UnusedCandidate ? QColor("#FCE100") : QColor("#6CCB5F")));

        auto* lastUsedItem = new NumericSortItem(p.lastUsedLabel);
        lastUsedItem->setData(Qt::UserRole + 1, static_cast<double>(p.lastUsedEpoch));
        if (p.lastUsedEpoch == 0) {
            lastUsedItem->setForeground(QColor(255, 255, 255, 130));
        } else {
            qint64 daysAgo = (QDateTime::currentSecsSinceEpoch() - p.lastUsedEpoch) / 86400;
            if (daysAgo >= 90) lastUsedItem->setForeground(QColor("#FCE100"));
            else if (daysAgo <= 7) lastUsedItem->setForeground(QColor("#6CCB5F"));
        }

        auto* countItem = new NumericSortItem(QString::number(p.launchCount));
        countItem->setData(Qt::UserRole + 1, static_cast<double>(p.launchCount));
        countItem->setTextAlignment(Qt::AlignCenter);
        if (p.launchCount == 0) countItem->setForeground(QColor(255, 255, 255, 125));

        m_uninstTable->setItem(row, 0, nameItem);
        m_uninstTable->setItem(row, 1, safeItem);
        m_uninstTable->setItem(row, 2, new NumericSortItem(p.version));
        m_uninstTable->setItem(row, 3, lastUsedItem);
        m_uninstTable->setItem(row, 4, countItem);
        m_uninstTable->setItem(row, 5, new NumericSortItem(p.description));
        m_uninstTable->setItem(row, 6, new NumericSortItem(p.installLocation));
    }
    m_uninstTable->setSortingEnabled(true);
}

QWidget* MainWindow::createStartupTab() {
    auto* page = new QWidget(this);
    page->setStyleSheet("background: transparent;");
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 4, 0, 0);
    layout->setSpacing(8);

    // Заголовок и верхняя панель действий для выбранной программы
    auto* headerRow = new QHBoxLayout();
    headerRow->setSpacing(6);
    auto* titleLabel = new QLabel("Автозапуск Windows 11", page);
    titleLabel->setStyleSheet("color: #FFFFFF; font-size: 18px; font-weight: 600;");

    const QString topBtnStyle =
        "QPushButton { background-color: rgba(255,255,255,0.08); color: #FFFFFF; "
        "border: 1px solid rgba(255,255,255,0.14); border-radius: 6px; padding: 5px 9px; font-size: 11.5px; font-weight: 500; }"
        "QPushButton:hover { background-color: rgba(96,205,255,0.22); border-color: #60CDFF; }";

    auto* openLocBtn = new QPushButton("📂 Расположение файла", page);
    openLocBtn->setCursor(Qt::PointingHandCursor);
    openLocBtn->setStyleSheet(topBtnStyle);
    auto* itemTimerBtn = new QPushButton("⏱ Таймер откл.", page);
    itemTimerBtn->setCursor(Qt::PointingHandCursor);
    itemTimerBtn->setToolTip("Установить таймер отключения или временного отключения для выбранной программы");
    itemTimerBtn->setStyleSheet("QPushButton { background-color: rgba(180,160,255,0.16); color: #D5C8FF; border: 1px solid rgba(180,160,255,0.40); border-radius: 6px; padding: 5px 9px; font-size: 11.5px; font-weight: 600; } QPushButton:hover { background-color: rgba(180,160,255,0.30); }");
    auto* propsBtn = new QPushButton("⚙ Свойства", page);
    propsBtn->setCursor(Qt::PointingHandCursor);
    propsBtn->setStyleSheet(topBtnStyle);
    auto* regBtn = new QPushButton("🗂 Реестр", page);
    regBtn->setCursor(Qt::PointingHandCursor);
    regBtn->setStyleSheet(topBtnStyle);
    auto* delBtn = new QPushButton("🗑 Удалить", page);
    delBtn->setCursor(Qt::PointingHandCursor);
    delBtn->setStyleSheet("QPushButton { background-color: rgba(255,110,125,0.16); color: #FF99A4; border: 1px solid rgba(255,110,125,0.35); border-radius: 6px; padding: 5px 9px; font-size: 11.5px; font-weight: 600; } QPushButton:hover { background-color: rgba(255,110,125,0.28); }");
    auto* refreshBtn = new QPushButton("↻", page);
    refreshBtn->setToolTip("Обновить список автозапуска");
    refreshBtn->setCursor(Qt::PointingHandCursor);
    refreshBtn->setStyleSheet(topBtnStyle);

    headerRow->addWidget(titleLabel, 1);
    headerRow->addWidget(openLocBtn);
    headerRow->addWidget(itemTimerBtn);
    headerRow->addWidget(propsBtn);
    headerRow->addWidget(regBtn);
    headerRow->addWidget(delBtn);
    headerRow->addWidget(refreshBtn);
    layout->addLayout(headerRow);

    // Профили автозапуска в виде красивых плиток с иконками
    auto* profCard = new QFrame(page);
    profCard->setStyleSheet("QFrame { background-color: rgba(255,255,255,0.035); border: 1px solid rgba(96,205,255,0.20); border-radius: 10px; }");
    auto* profCardL = new QVBoxLayout(profCard);
    profCardL->setContentsMargins(10, 8, 10, 8);
    profCardL->setSpacing(6);

    auto* tilesScroll = new QScrollArea(profCard);
    tilesScroll->setWidgetResizable(true);
    tilesScroll->setFixedHeight(74);
    tilesScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    tilesScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tilesScroll->setFrameShape(QFrame::NoFrame);
    tilesScroll->setStyleSheet("QScrollArea{background:transparent;border:none;}QScrollBar:horizontal{height:4px;background:transparent;}QScrollBar::handle:horizontal{background:rgba(96,205,255,0.38);border-radius:2px;}");
    m_startupTilesHost = new QWidget(tilesScroll);
    m_startupTilesHost->setStyleSheet("background:transparent;");
    m_startupTilesLayout = new QHBoxLayout(m_startupTilesHost);
    m_startupTilesLayout->setContentsMargins(0, 0, 0, 0);
    m_startupTilesLayout->setSpacing(8);
    tilesScroll->setWidget(m_startupTilesHost);
    profCardL->addWidget(tilesScroll);

    auto* profActRow = new QHBoxLayout();
    profActRow->setSpacing(6);
    auto* applyProfBtn = new PillExpandButton(makeFluentGlyphIcon("\uE73E", QColor("#60CDFF")), "Применить профиль", QColor("#60CDFF"), profCard);
    applyProfBtn->setCompactHeight(30);
    auto* applyUnloadBtn = new PillExpandButton(makeFluentGlyphIcon("\uE7E8", QColor("#FFBA70")), "Выгрузить лишнее", QColor("#FF9F43"), profCard);
    applyUnloadBtn->setCompactHeight(30);
    applyUnloadBtn->setToolTip("Применяет выбранную плитку профиля и сразу закрывает запущенные программы вне профиля");
    auto* timerProfBtn = new PillExpandButton(makeFluentGlyphIcon("\uE916", QColor("#C084FC")), "Таймер 3ч", QColor("#B4A0FF"), profCard);
    timerProfBtn->setCompactHeight(30);
    timerProfBtn->setToolTip("Временно отключить всё лишнее и выгрузить из ОЗУ на 3 часа с автоматическим возвратом");
    auto* restoreBtn = new PillExpandButton(makeFluentGlyphIcon("\uE7A7", QColor("#6CCB5F")), "Вернуть всё", QColor("#6CCB5F"), profCard);
    restoreBtn->setCompactHeight(30);
    auto* saveProfBtn = new PillExpandButton(makeFluentGlyphIcon("\uE74E", QColor("#E2E8F0")), "+ Сохранить профиль", QColor("#94A3B8"), profCard);
    saveProfBtn->setCompactHeight(30);

    profActRow->addWidget(applyProfBtn);
    profActRow->addWidget(applyUnloadBtn);
    profActRow->addWidget(timerProfBtn);
    profActRow->addWidget(restoreBtn);
    profActRow->addStretch();
    profActRow->addWidget(saveProfBtn);
    profCardL->addLayout(profActRow);
    layout->addWidget(profCard);

    auto rebuildStartupProfileTiles = std::make_shared<std::function<void()>>();
    *rebuildStartupProfileTiles = [this, rebuildStartupProfileTiles]() {
        if (!m_startupTilesLayout || !m_startupTilesHost) return;
        while (QLayoutItem* it = m_startupTilesLayout->takeAt(0)) {
            if (QWidget* w = it->widget()) { w->hide(); w->deleteLater(); }
            delete it;
        }
        const auto profiles = StartupManager::loadProfiles();
        if (m_selectedStartupProfId.isEmpty() && !profiles.isEmpty()) {
            m_selectedStartupProfId = profiles.first().id;
        }
        struct TileMeta { QString glyph; QColor accent; QString sub; };
        auto metaFor = [](const StartupProfile& p) -> TileMeta {
            if (p.id == "mode_ai")     return {"\uE99A", QColor("#60CDFF"), "LLM и нейросети"};
            if (p.id == "mode_video")  return {"\uE714", QColor("#F472B6"), "Монтаж и рендер"};
            if (p.id == "mode_design") return {"\uE790", QColor("#A78BFA"), "Графика и 3D"};
            if (p.id == "mode_gaming") return {"\uE7FC", QColor("#6CCB5F"), "Максимум FPS"};
            if (p.id == "mode_base")   return {"\uE945", QColor("#FCE100"), "Минимум ОЗУ"};
            return {"\uE734", QColor("#38BDF8"), QString("Свой • %1 прог.").arg(p.enabledNames.size())};
        };

        for (const auto& p : profiles) {
            auto meta = metaFor(p);
            bool active = (p.id == m_selectedStartupProfId);
            QString cleanTitle = p.titleRu;
            cleanTitle.remove(QRegularExpression("^[^\\p{L}\\p{N}]+"));
            auto* tile = new QPushButton(m_startupTilesHost);
            tile->setCursor(Qt::PointingHandCursor);
            tile->setFixedHeight(62);
            tile->setMinimumWidth(152);
            tile->setStyleSheet(QString(
                "QPushButton { background: %1; border: 1.5px solid %2; border-radius: 10px; padding: 6px 10px; text-align: left; }"
                "QPushButton:hover { background: rgba(%3,%4,%5,0.22); border-color: %6; }"
            ).arg(active ? QString("rgba(%1,%2,%3,0.22)").arg(meta.accent.red()).arg(meta.accent.green()).arg(meta.accent.blue())
                         : "rgba(255,255,255,0.05)",
                  active ? meta.accent.name() : "rgba(255,255,255,0.12)")
             .arg(meta.accent.red()).arg(meta.accent.green()).arg(meta.accent.blue()).arg(meta.accent.name()));

            auto* tl = new QHBoxLayout(tile);
            tl->setContentsMargins(6, 4, 6, 4);
            tl->setSpacing(8);
            auto* icoLbl = new QLabel(tile);
            icoLbl->setPixmap(makeFluentGlyphIcon(meta.glyph, meta.accent).pixmap(22, 22));
            icoLbl->setFixedSize(28, 28);
            icoLbl->setAlignment(Qt::AlignCenter);
            icoLbl->setStyleSheet(QString("background: rgba(%1,%2,%3,0.18); border-radius: 7px; border: none;")
                .arg(meta.accent.red()).arg(meta.accent.green()).arg(meta.accent.blue()));

            auto* txtCol = new QVBoxLayout();
            txtCol->setContentsMargins(0, 0, 0, 0);
            txtCol->setSpacing(1);
            auto* t1 = new QLabel(cleanTitle, tile);
            t1->setStyleSheet("color:#FFFFFF;font-size:11.5px;font-weight:700;border:none;background:transparent;");
            auto* t2 = new QLabel(meta.sub, tile);
            t2->setStyleSheet("color:rgba(255,255,255,0.62);font-size:10px;border:none;background:transparent;");
            txtCol->addWidget(t1);
            txtCol->addWidget(t2);
            tl->addWidget(icoLbl);
            tl->addLayout(txtCol, 1);

            connect(tile, &QPushButton::clicked, this, [this, p, rebuildStartupProfileTiles]() {
                m_selectedStartupProfId = p.id;
                (*rebuildStartupProfileTiles)();
                QString sum;
                StartupManager::applyProfile(p, false, &sum);
                m_startupEntries.clear();
                reloadStartupTable();
                if (m_startupFeedbackLabel) {
                    m_startupFeedbackLabel->setStyleSheet("color: #6CCB5F; font-size: 12px;");
                    m_startupFeedbackLabel->setText("✓ Выбран и применён профиль: " + sum);
                }
            });
            m_startupTilesLayout->addWidget(tile);
        }
        m_startupTilesLayout->addStretch();
    };
    (*rebuildStartupProfileTiles)();

    m_startupRestoreTimer = new QTimer(this);
    m_startupRestoreTimer->setSingleShot(true);
    auto* startupTrayTick = new QTimer(this);
    startupTrayTick->setInterval(30000);
    connect(startupTrayTick, &QTimer::timeout, this, [this, startupTrayTick]() {
        if (!m_startupRestoreTimer || !m_startupRestoreTimer->isActive()) {
            startupTrayTick->stop();
            if (m_translatorTray) m_translatorTray->setToolTip("StereoTweaker Win2027");
            return;
        }
        int minsLeft = qMax(1, m_startupRestoreTimer->remainingTime() / 60000);
        if (m_translatorTray) {
            m_translatorTray->setToolTip(QString("StereoTweaker — Таймер автозапуска: осталось %1 мин").arg(minsLeft));
        }
    });
    connect(m_startupRestoreTimer, &QTimer::timeout, this, [this, startupTrayTick]() {
        startupTrayTick->stop();
        QString sum;
        StartupManager::restorePausedEntries(&sum);
        m_startupEntries.clear();
        reloadStartupTable();
        if (m_startupFeedbackLabel) {
            m_startupFeedbackLabel->setStyleSheet("color: #6CCB5F; font-size: 12px;");
            m_startupFeedbackLabel->setText("⏰ Таймер истёк: " + sum);
        }
        if (m_translatorTray) {
            m_translatorTray->setToolTip("StereoTweaker Win2027");
            m_translatorTray->showMessage("StereoTweaker — Автозапуск", "⏰ Таймер истёк: " + sum, QSystemTrayIcon::Information, 5000);
        }
    });

    // Индивидуальные таймеры отключения/возврата для отдельных программ автозапуска
    m_startupItemTickTimer = new QTimer(this);
    m_startupItemTickTimer->setInterval(5000);
    connect(m_startupItemTickTimer, &QTimer::timeout, this, [this]() {
        if (m_startupItemTimerEndMs.isEmpty()) {
            m_startupItemTickTimer->stop();
            return;
        }
        qint64 now = QDateTime::currentMSecsSinceEpoch();
        QStringList expired;
        for (auto it = m_startupItemTimerEndMs.begin(); it != m_startupItemTimerEndMs.end(); ++it) {
            if (now >= it.value()) expired << it.key();
        }
        bool anyChanged = false;
        for (const QString& key : expired) {
            bool targetEn = m_startupItemTimerTargetEnable.take(key);
            m_startupItemTimerEndMs.remove(key);
            for (auto& e : m_startupEntries) {
                QString ek = e.name + "|" + e.location;
                if (ek == key) {
                    QString err;
                    StartupManager::setEntryEnabled(e, targetEn, &err);
                    anyChanged = true;
                    if (m_startupFeedbackLabel) {
                        m_startupFeedbackLabel->setStyleSheet("color:#6CCB5F;font-size:12px;");
                        m_startupFeedbackLabel->setText(QString("⏰ Таймер сработал: «%1» %2.").arg(e.name, targetEn ? "включена обратно" : "отключена"));
                    }
                    if (m_startupTray) {
                        m_startupTray->showMessage("Таймер автозапуска",
                            QString("«%1» автоматически %2.").arg(e.name, targetEn ? "включена" : "отключена"),
                            QSystemTrayIcon::Information, 3500);
                    }
                    break;
                }
            }
        }
        if (anyChanged || !m_startupItemTimerEndMs.isEmpty()) reloadStartupTable();
    });

    auto applySelectedProf = [this, startupTrayTick](bool unload, int timerHours) {
        QString pid = m_selectedStartupProfId;
        for (const auto& pr : StartupManager::loadProfiles()) {
            if (pr.id == pid) {
                QString sum;
                StartupManager::applyProfile(pr, unload, &sum);
                if (timerHours > 0) {
                    m_startupRestoreTimer->start(timerHours * 3600 * 1000);
                    startupTrayTick->start();
                    sum += QString(" (автовозврат через %1 ч)").arg(timerHours);
                    if (m_translatorTray) {
                        m_translatorTray->setToolTip(QString("StereoTweaker — Таймер автозапуска: %1 ч").arg(timerHours));
                        m_translatorTray->showMessage("StereoTweaker — Игровой таймер",
                            QString("Профиль «%1» активен на %2 ч. После окончания автозапуск вернётся автоматически.").arg(pr.titleRu).arg(timerHours),
                            QSystemTrayIcon::Information, 5000);
                    }
                }
                m_startupEntries.clear();
                reloadStartupTable();
                if (m_startupFeedbackLabel) {
                    m_startupFeedbackLabel->setStyleSheet("color: #6CCB5F; font-size: 12px;");
                    m_startupFeedbackLabel->setText(sum);
                }
                break;
            }
        }
    };
    connect(applyProfBtn, &QAbstractButton::clicked, this, [applySelectedProf]() { applySelectedProf(false, 0); });
    connect(applyUnloadBtn, &QAbstractButton::clicked, this, [applySelectedProf]() { applySelectedProf(true, 0); });
    connect(timerProfBtn, &QAbstractButton::clicked, this, [applySelectedProf]() { applySelectedProf(true, 3); });
    connect(restoreBtn, &QAbstractButton::clicked, this, [this]() {
        m_startupRestoreTimer->stop();
        QString sum;
        StartupManager::restorePausedEntries(&sum);
        m_startupEntries.clear();
        reloadStartupTable();
        if (m_startupFeedbackLabel) m_startupFeedbackLabel->setText(sum);
    });
    connect(saveProfBtn, &QAbstractButton::clicked, this, [this, rebuildStartupProfileTiles]() {
        bool ok = false;
        QString name = QInputDialog::getText(this, "Сохранить профиль автозапуска",
            "Название режима (например: Монтаж + ИИ):", QLineEdit::Normal, QString(), &ok);
        if (!ok || name.trimmed().isEmpty()) return;
        StartupManager::saveCurrentAsProfile(name, m_startupEntries);
        (*rebuildStartupProfileTiles)();
        if (m_startupFeedbackLabel) m_startupFeedbackLabel->setText("Профиль автозапуска сохранён: " + name);
    });

    // Иконка профилей автозапуска в системном трее
    if (QSystemTrayIcon::isSystemTrayAvailable() && !m_startupTray) {
        m_startupTray = new QSystemTrayIcon(StereoTalkEngine::createCrispStartupIcon(), this);
        m_startupTray->setToolTip("StereoTweaker Win2027 — Профили автозапуска и разгрузка ОЗУ");
        auto* sMenu = new QMenu(this);
        sMenu->setStyleSheet("QMenu { background-color: #1B212E; color: #FFFFFF; border: 1px solid rgba(108,203,95,0.40); border-radius: 8px; padding: 4px; } QMenu::item { padding: 6px 14px; border-radius: 5px; } QMenu::item:selected { background-color: rgba(108,203,95,0.22); }");
        for (const auto& pr : StartupManager::loadProfiles()) {
            QAction* act = sMenu->addAction(pr.titleRu);
            connect(act, &QAction::triggered, this, [this, pr]() {
                QString sum;
                StartupManager::applyProfile(pr, true, &sum);
                m_startupEntries.clear();
                reloadStartupTable();
                if (m_startupTray) m_startupTray->showMessage("Профиль применён", sum, QSystemTrayIcon::Information, 2600);
            });
        }
        sMenu->addSeparator();
        QAction* t1 = sMenu->addAction("⏸ Разгрузить на 1 час");
        QAction* t3 = sMenu->addAction("⏸ Разгрузить на 3 часа");
        QAction* resAct = sMenu->addAction("↺ Вернуть всё из автозапуска");
        connect(t1, &QAction::triggered, this, [applySelectedProf]() { applySelectedProf(true, 1); });
        connect(t3, &QAction::triggered, this, [applySelectedProf]() { applySelectedProf(true, 3); });
        connect(resAct, &QAction::triggered, this, [this]() {
            m_startupRestoreTimer->stop();
            QString sum;
            StartupManager::restorePausedEntries(&sum);
            m_startupEntries.clear();
            reloadStartupTable();
        });
        sMenu->addSeparator();
        QAction* openAct = sMenu->addAction("Открыть StereoTweaker");
        connect(openAct, &QAction::triggered, this, [this]() { showNormal(); raise(); activateWindow(); });
        m_startupTray->setContextMenu(sMenu);
        m_startupTray->show();
    }

    m_startupTable = new QTableWidget(page);
    m_startupTable->setColumnCount(5);
    m_startupTable->setHorizontalHeaderLabels({"Вкл.", "Приложение", "Ветка", "Таймер откл.", "Описание / Путь"});
    m_startupTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_startupTable->horizontalHeader()->setStretchLastSection(true);
    m_startupTable->horizontalHeader()->setMinimumSectionSize(42);
    m_startupTable->setColumnWidth(0, 52);
    m_startupTable->setColumnWidth(1, 200);
    m_startupTable->setColumnWidth(2, 138);
    m_startupTable->setColumnWidth(3, 132);
    m_startupTable->setColumnWidth(4, 340);
    m_startupTable->verticalHeader()->setVisible(false);
    m_startupTable->verticalHeader()->setDefaultSectionSize(25);
    m_startupTable->setIconSize(QSize(18, 18));
    m_startupTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_startupTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_startupTable->setContextMenuPolicy(Qt::CustomContextMenu);
    m_startupTable->setStyleSheet(
        "QTableWidget { background-color: rgba(255,255,255,0.05); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.12); border-radius: 6px; font-size: 12px; }"
        "QTableWidget::item:selected { background-color: rgba(96,205,255,0.22); }"
        "QHeaderView::section { background-color: rgba(255,255,255,0.08); color: #FFFFFF; border: none; padding: 6px 8px; }"
    );
    layout->addWidget(m_startupTable, 1);

    m_startupFeedbackLabel = new QLabel("Совет: нажмите ПКМ по программе для открытия расположения файла, свойств, реестра или установки таймера.", page);
    m_startupFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 11.5px;");
    layout->addWidget(m_startupFeedbackLabel);

    auto currentStartupIdx = [this]() -> int {
        int row = m_startupTable ? m_startupTable->currentRow() : -1;
        if (row < 0) return -1;
        QTableWidgetItem* it = m_startupTable->item(row, 0);
        int idx = it ? it->data(Qt::UserRole).toInt() : -1;
        return (idx >= 0 && idx < m_startupEntries.size()) ? idx : -1;
    };

    auto openStartupLocation = [this](int idx) {
        if (idx < 0 || idx >= m_startupEntries.size()) return;
        const QString p = m_startupEntries[idx].exePath;
        if (!p.isEmpty() && QFileInfo::exists(p)) {
            ProcessManager::openFileLocation(p);
        } else if (m_startupFeedbackLabel) {
            m_startupFeedbackLabel->setStyleSheet("color:#FF99A4;font-size:11.5px;");
            m_startupFeedbackLabel->setText("Файл не найден на диске: " + p);
        }
    };

    auto openStartupProperties = [this](int idx) {
        if (idx < 0 || idx >= m_startupEntries.size()) return;
        const QString p = QDir::toNativeSeparators(m_startupEntries[idx].exePath);
        if (p.isEmpty() || !QFileInfo::exists(p)) return;
        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_INVOKEIDLIST;
        sei.lpVerb = L"properties";
        std::wstring wp = p.toStdWString();
        sei.lpFile = wp.c_str();
        sei.nShow = SW_SHOW;
        ShellExecuteExW(&sei);
    };

    auto openStartupRegistry = [this](int idx) {
        if (idx < 0 || idx >= m_startupEntries.size()) return;
        const auto& e = m_startupEntries[idx];
        QString key = e.isHkcu
            ? (e.isEnabled ? "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"
                           : "HKEY_CURRENT_USER\\Software\\StereoTipLab\\DisabledRun")
            : (e.isEnabled ? (e.isWow64 ? "HKEY_LOCAL_MACHINE\\SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Run"
                                        : "HKEY_LOCAL_MACHINE\\Software\\Microsoft\\Windows\\CurrentVersion\\Run")
                           : "HKEY_LOCAL_MACHINE\\Software\\StereoTipLab\\DisabledRun");
        QSettings regLast("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Applets\\Regedit", QSettings::NativeFormat);
        regLast.setValue("LastKey", key);
        QProcess::startDetached("regedit.exe", {});
    };

    auto configureItemTimer = [this](int idx) {
        if (idx < 0 || idx >= m_startupEntries.size()) return;
        auto& e = m_startupEntries[idx];
        QString ek = e.name + "|" + e.location;
        QStringList opts = {
            "Отключить сейчас → вернуть через 15 мин",
            "Отключить сейчас → вернуть через 30 мин",
            "Отключить сейчас → вернуть через 1 час",
            "Отключить сейчас → вернуть через 3 часа",
            "Отключить через 30 мин (таймер выключения)",
            "Отключить через 1 час (таймер выключения)",
            "Снять таймер"
        };
        bool ok = false;
        QString pick = QInputDialog::getItem(this, "Таймер для «" + e.name + "»",
            "Выберите действие по таймеру:", opts, 2, false, &ok);
        if (!ok) return;
        int chosen = opts.indexOf(pick);
        if (chosen == 6) {
            m_startupItemTimerEndMs.remove(ek);
            m_startupItemTimerTargetEnable.remove(ek);
            reloadStartupTable();
            if (m_startupFeedbackLabel) m_startupFeedbackLabel->setText("Таймер снят для «" + e.name + "».");
            return;
        }
        int mins = (chosen == 0) ? 15 : (chosen == 1 || chosen == 4) ? 30 : (chosen == 2 || chosen == 5) ? 60 : 180;
        bool pauseNowAndRestore = (chosen <= 3);
        if (pauseNowAndRestore && e.isEnabled) {
            QString err;
            StartupManager::setEntryEnabled(e, false, &err);
        }
        m_startupItemTimerEndMs[ek] = QDateTime::currentMSecsSinceEpoch() + static_cast<qint64>(mins) * 60000LL;
        m_startupItemTimerTargetEnable[ek] = pauseNowAndRestore ? true : false;
        if (!m_startupItemTickTimer->isActive()) m_startupItemTickTimer->start();
        reloadStartupTable();
        if (m_startupFeedbackLabel) {
            m_startupFeedbackLabel->setStyleSheet("color:#B4A0FF;font-size:12px;");
            m_startupFeedbackLabel->setText(QString("⏱ Таймер для «%1» установлен на %2 мин (%3).")
                .arg(e.name).arg(mins).arg(pauseNowAndRestore ? "автовозврат Вкл." : "автоотключение"));
        }
    };

    connect(refreshBtn, &QPushButton::clicked, this, [this]() { m_startupEntries.clear(); reloadStartupTable(); });
    connect(openLocBtn, &QPushButton::clicked, this, [currentStartupIdx, openStartupLocation]() { openStartupLocation(currentStartupIdx()); });
    connect(propsBtn, &QPushButton::clicked, this, [currentStartupIdx, openStartupProperties]() { openStartupProperties(currentStartupIdx()); });
    connect(regBtn, &QPushButton::clicked, this, [currentStartupIdx, openStartupRegistry]() { openStartupRegistry(currentStartupIdx()); });
    connect(itemTimerBtn, &QPushButton::clicked, this, [currentStartupIdx, configureItemTimer]() { configureItemTimer(currentStartupIdx()); });
    connect(delBtn, &QPushButton::clicked, this, [this, currentStartupIdx]() {
        int idx = currentStartupIdx();
        if (idx < 0) return;
        if (QMessageBox::question(this, "Удалить из автозапуска",
                QString("Удалить «%1» из автозапуска Windows?").arg(m_startupEntries[idx].name)) != QMessageBox::Yes) return;
        if (StartupManager::deleteEntry(m_startupEntries[idx], nullptr)) {
            m_startupEntries.clear();
            reloadStartupTable();
        }
    });

    connect(m_startupTable, &QTableWidget::cellDoubleClicked, this, [this, configureItemTimer](int row, int col) {
        if (row < 0) return;
        QTableWidgetItem* it = m_startupTable->item(row, 0);
        if (!it) return;
        int idx = it->data(Qt::UserRole).toInt();
        if (col == 3) configureItemTimer(idx);
    });

    connect(m_startupTable, &QTableWidget::customContextMenuRequested, this,
            [this, openStartupLocation, openStartupProperties, openStartupRegistry, configureItemTimer](const QPoint& pos) {
        QTableWidgetItem* clicked = m_startupTable->itemAt(pos);
        if (!clicked) return;
        int row = clicked->row();
        m_startupTable->selectRow(row);
        QTableWidgetItem* c0 = m_startupTable->item(row, 0);
        if (!c0) return;
        int idx = c0->data(Qt::UserRole).toInt();
        if (idx < 0 || idx >= m_startupEntries.size()) return;
        auto& e = m_startupEntries[idx];

        QMenu menu(this);
        menu.setStyleSheet("QMenu{background:#1B2230;color:#FFFFFF;border:1px solid rgba(96,205,255,0.35);border-radius:8px;padding:4px;}QMenu::item{padding:6px 16px;border-radius:5px;}QMenu::item:selected{background:rgba(96,205,255,0.22);}");
        QAction* actToggle = menu.addAction(e.isEnabled ? "⏸ Отключить в автозапуске" : "▶ Включить в автозапуске");
        QAction* actTimer  = menu.addAction("⏱ Таймер отключения / автовозврата...");
        menu.addSeparator();
        QAction* actLoc    = menu.addAction("📂 Открыть расположение файла");
        QAction* actProps  = menu.addAction("⚙ Свойства файла");
        QAction* actReg    = menu.addAction("🗂 Открыть ветку в реестре (Regedit)");
        menu.addSeparator();
        QAction* actCopyP  = menu.addAction("📋 Копировать путь к файлу");
        QAction* actCopyC  = menu.addAction("📋 Копировать команду запуска");
        QAction* actWeb    = menu.addAction("🌐 Найти программу в Google");
        menu.addSeparator();
        QAction* actDel    = menu.addAction("🗑 Удалить из автозапуска");

        QAction* chosen = menu.exec(m_startupTable->viewport()->mapToGlobal(pos));
        if (!chosen) return;
        if (chosen == actToggle) {
            QString err;
            if (!StartupManager::setEntryEnabled(m_startupEntries[idx], !e.isEnabled, &err) && m_startupFeedbackLabel) {
                m_startupFeedbackLabel->setText(err);
            }
            reloadStartupTable();
        } else if (chosen == actTimer) {
            configureItemTimer(idx);
        } else if (chosen == actLoc) {
            openStartupLocation(idx);
        } else if (chosen == actProps) {
            openStartupProperties(idx);
        } else if (chosen == actReg) {
            openStartupRegistry(idx);
        } else if (chosen == actCopyP) {
            QApplication::clipboard()->setText(e.exePath);
        } else if (chosen == actCopyC) {
            QApplication::clipboard()->setText(e.command);
        } else if (chosen == actWeb) {
            QDesktopServices::openUrl(QUrl("https://www.google.com/search?q=" + QUrl::toPercentEncoding(e.name + " windows startup")));
        } else if (chosen == actDel) {
            if (QMessageBox::question(this, "Удалить из автозапуска",
                    QString("Удалить «%1» из автозапуска?").arg(e.name)) == QMessageBox::Yes) {
                if (StartupManager::deleteEntry(e, nullptr)) { m_startupEntries.clear(); reloadStartupTable(); }
            }
        }
    });

    connect(m_startupTable, &QTableWidget::cellChanged, this, [this](int row, int col) {
        if (col != 0 || row < 0) return;
        QTableWidgetItem* it = m_startupTable->item(row, 0);
        if (!it) return;
        int idx = it->data(Qt::UserRole).toInt();
        if (idx < 0 || idx >= m_startupEntries.size()) return;
        bool en = (it->checkState() == Qt::Checked);
        QString err;
        if (!StartupManager::setEntryEnabled(m_startupEntries[idx], en, &err)) {
            m_startupFeedbackLabel->setStyleSheet("color:#FF99A4;font-size:12px;");
            m_startupFeedbackLabel->setText(err);
            reloadStartupTable();
        } else if (m_startupFeedbackLabel) {
            m_startupFeedbackLabel->setStyleSheet(en ? "color:#6CCB5F;font-size:12px;" : "color:#FCE100;font-size:12px;");
            m_startupFeedbackLabel->setText(QString("«%1» %2 в автозапуске.").arg(m_startupEntries[idx].name, en ? "включена" : "отключена"));
        }
    });

    return page;
}

void MainWindow::reloadStartupTable() {
    if (!m_startupTable) return;
    if (m_startupEntries.isEmpty()) {
        if (m_startupLoading) return;
        m_startupLoading = true;
        showTabLoadingOverlay(4, "Загрузка автозапуска Windows…");
        std::thread([this]() {
            auto loaded = StartupManager::loadEntries();
            QMetaObject::invokeMethod(this, [this, loaded]() {
                m_startupEntries = loaded;
                m_startupLoading = false;
                hideTabLoadingOverlay(4);
                reloadStartupTable();
            }, Qt::QueuedConnection);
        }).detach();
        return;
    }
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    m_startupTable->setSortingEnabled(false);
    m_startupTable->blockSignals(true);
    m_startupTable->setRowCount(m_startupEntries.size());
    for (int i = 0; i < m_startupEntries.size(); ++i) {
        const auto& e = m_startupEntries[i];
        auto* chk = new NumericSortItem();
        chk->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        chk->setCheckState(e.isEnabled ? Qt::Checked : Qt::Unchecked);
        chk->setData(Qt::UserRole, i);
        chk->setData(Qt::UserRole + 1, e.isEnabled ? 1 : 0);

        QString ek = e.name + "|" + e.location;
        QString timerTxt = "—";
        QColor timerCol(255, 255, 255, 110);
        if (m_startupItemTimerEndMs.contains(ek)) {
            qint64 remSec = qMax<qint64>(1, (m_startupItemTimerEndMs.value(ek) - nowMs) / 1000);
            int mins = static_cast<int>((remSec + 59) / 60);
            bool targetEn = m_startupItemTimerTargetEnable.value(ek, true);
            timerTxt = QString("⏱ %1 мин → %2").arg(mins).arg(targetEn ? "Вкл." : "Откл.");
            timerCol = targetEn ? QColor("#6CCB5F") : QColor("#B4A0FF");
        }
        auto* tItem = new NumericSortItem(timerTxt);
        tItem->setForeground(timerCol);
        tItem->setToolTip("Двойной клик или ПКМ — задать таймер отключения / автовозврата");

        m_startupTable->setItem(i, 0, chk);
        m_startupTable->setItem(i, 1, new NumericSortItem(StartupManager::iconForEntry(e), e.name));
        m_startupTable->setItem(i, 2, new NumericSortItem(e.location));
        m_startupTable->setItem(i, 3, tItem);
        m_startupTable->setItem(i, 4, new NumericSortItem(e.description));
    }
    m_startupTable->blockSignals(false);
    m_startupTable->setSortingEnabled(true);
}

QWidget* MainWindow::createServicesTab() {
    auto* page = new QWidget(this);
    page->setStyleSheet("background: transparent;");
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 4, 0, 0);
    layout->setSpacing(8);

    auto* headerRow = new QHBoxLayout();
    headerRow->setSpacing(6);
    auto* titleLabel = new QLabel("Службы Windows 11 (все службы системы)", page);
    titleLabel->setStyleSheet("color: #FFFFFF; font-size: 18px; font-weight: 600;");
    auto* openMscBtn = new QPushButton("⚙ services.msc", page);
    openMscBtn->setCursor(Qt::PointingHandCursor);
    openMscBtn->setStyleSheet("QPushButton{background:rgba(255,255,255,0.08);color:#FFFFFF;border:1px solid rgba(255,255,255,0.14);border-radius:6px;padding:5px 10px;font-size:11.5px;}QPushButton:hover{background:rgba(96,205,255,0.22);}");
    connect(openMscBtn, &QPushButton::clicked, this, []() {
        QProcess::startDetached("mmc.exe", {"services.msc"});
    });
    auto* refreshBtn = new PillExpandButton(makeFluentGlyphIcon("\uE72C", QColor("#60CDFF")), "Обновить службы", QColor("#60CDFF"), page);
    refreshBtn->setCompactHeight(32);
    headerRow->addWidget(titleLabel, 1);
    headerRow->addWidget(openMscBtn);
    headerRow->addWidget(refreshBtn);
    layout->addLayout(headerRow);

    m_svcTotalLoadBar = new FluentAnimatedProgressBar(QColor("#60CDFF"), page);
    m_svcTotalLoadBar->setLabel("Общая нагрузка служб");
    layout->addWidget(m_svcTotalLoadBar);

    // Пресеты служб Windows 11 в виде красивых плиток с иконками
    auto* svcTilesRow = new QHBoxLayout();
    svcTilesRow->setSpacing(8);

    auto makeSvcTile = [&](const QString& glyph, const QColor& accent, const QString& title, const QString& sub) -> QPushButton* {
        auto* tile = new QPushButton(page);
        tile->setCursor(Qt::PointingHandCursor);
        tile->setFixedHeight(58);
        tile->setStyleSheet(QString(
            "QPushButton { background: rgba(255,255,255,0.045); border: 1.5px solid rgba(%1,%2,%3,0.34); border-radius: 10px; padding: 6px 10px; text-align: left; }"
            "QPushButton:hover { background: rgba(%1,%2,%3,0.22); border-color: %4; }"
        ).arg(accent.red()).arg(accent.green()).arg(accent.blue()).arg(accent.name()));
        auto* hl = new QHBoxLayout(tile);
        hl->setContentsMargins(6, 4, 6, 4);
        hl->setSpacing(8);
        auto* ico = new QLabel(tile);
        ico->setPixmap(makeFluentGlyphIcon(glyph, accent).pixmap(20, 20));
        ico->setFixedSize(28, 28);
        ico->setAlignment(Qt::AlignCenter);
        ico->setStyleSheet(QString("background: rgba(%1,%2,%3,0.18); border-radius: 7px; border: none;")
            .arg(accent.red()).arg(accent.green()).arg(accent.blue()));
        auto* vl = new QVBoxLayout();
        vl->setContentsMargins(0, 0, 0, 0);
        vl->setSpacing(1);
        auto* l1 = new QLabel(title, tile);
        l1->setStyleSheet("color:#FFFFFF;font-size:11.5px;font-weight:700;border:none;background:transparent;");
        auto* l2 = new QLabel(sub, tile);
        l2->setStyleSheet("color:rgba(255,255,255,0.62);font-size:10px;border:none;background:transparent;");
        vl->addWidget(l1);
        vl->addWidget(l2);
        hl->addWidget(ico);
        hl->addLayout(vl, 1);
        return tile;
    };

    auto* svcSafeBtn  = makeSvcTile("\uEA18", QColor("#6CCB5F"), "Безопасная",  "Телеметрия, факс, карты");
    auto* svcGameBtn  = makeSvcTile("\uE7FC", QColor("#60CDFF"), "Игровой",     "Минимум нагрузки на диск");
    auto* svcPrivBtn  = makeSvcTile("\uE72E", QColor("#B4A0FF"), "Приватность", "Без слежки и гео");
    auto* svcFastBtn  = makeSvcTile("\uE945", QColor("#FCE100"), "Лёгкий старт","Быстрая загрузка ОС");
    auto* svcResetBtn = makeSvcTile("\uE7A7", QColor("#FF99A4"), "Вернуть все", "Исходные параметры");

    svcTilesRow->addWidget(svcSafeBtn, 1);
    svcTilesRow->addWidget(svcGameBtn, 1);
    svcTilesRow->addWidget(svcPrivBtn, 1);
    svcTilesRow->addWidget(svcFastBtn, 1);
    svcTilesRow->addWidget(svcResetBtn, 1);
    layout->addLayout(svcTilesRow);

    auto applySvcPreset = [this](const QString& title, const QStringList& disableNames, bool enableAll) {
        if (!promptRestoreBeforeCriticalChange(QString("Пресет служб Windows «%1»").arg(title))) return;
        int changed = 0;
        for (auto& s : m_services) {
            if (enableAll && !s.isCurated) continue;
            bool targetEn = enableAll ? true : !disableNames.contains(s.serviceName, Qt::CaseInsensitive);
            if (!enableAll && targetEn) continue;
            if (s.isEnabled != targetEn) {
                QString err;
                if (ServicesManager::setServiceEnabled(s, targetEn, &err)) ++changed;
            }
        }
        reloadServicesTable();
        if (m_svcFeedbackLabel) {
            m_svcFeedbackLabel->setStyleSheet("color:#6CCB5F;font-size:12px;");
            m_svcFeedbackLabel->setText(QString("Пресет «%1» применён (изменено служб: %2).").arg(title).arg(changed));
        }
    };
    connect(svcSafeBtn, &QPushButton::clicked, this, [applySvcPreset]() {
        applySvcPreset("Безопасная оптимизация", {"DiagTrack", "dmwappushservice", "MapsBroker", "RetailDemo", "Fax", "WerSvc"}, false);
    });
    connect(svcGameBtn, &QPushButton::clicked, this, [applySvcPreset]() {
        applySvcPreset("Игровой режим", {"DiagTrack", "dmwappushservice", "MapsBroker", "RetailDemo", "Fax", "WerSvc", "SysMain", "WSearch"}, false);
    });
    connect(svcPrivBtn, &QPushButton::clicked, this, [applySvcPreset]() {
        applySvcPreset("Приватность", {"DiagTrack", "dmwappushservice", "lfsvc", "MapsBroker", "WerSvc", "PcaSvc"}, false);
    });
    connect(svcFastBtn, &QPushButton::clicked, this, [applySvcPreset]() {
        applySvcPreset("Лёгкий старт", {"DiagTrack", "MapsBroker", "RetailDemo", "Fax", "WalletService", "AJRouter", "wisvc", "RemoteRegistry"}, false);
    });
    connect(svcResetBtn, &QPushButton::clicked, this, [applySvcPreset]() {
        applySvcPreset("Включить все обратно", {}, true);
    });

    // Поиск и фильтр по всем службам Windows
    auto* filterRow = new QHBoxLayout();
    filterRow->setSpacing(6);
    m_svcSearchEdit = new QLineEdit(page);
    m_svcSearchEdit->setPlaceholderText("Поиск по всем службам Windows (название, системное имя, описание)...");
    m_svcSearchEdit->setClearButtonEnabled(true);
    m_svcSearchEdit->setStyleSheet("QLineEdit{background:rgba(255,255,255,0.06);color:#FFFFFF;border:1px solid rgba(255,255,255,0.14);border-radius:6px;padding:5px 9px;font-size:12px;}");

    m_svcFilterCombo = new QComboBox(page);
    m_svcFilterCombo->addItems({"Все службы Windows", "Рекомендуемые к настройке", "Работающие сейчас", "Отключённые", "Безопасные к отключению"});
    m_svcFilterCombo->setStyleSheet("QComboBox{background:rgba(255,255,255,0.08);color:#FFFFFF;border:1px solid rgba(255,255,255,0.16);border-radius:6px;padding:5px 9px;font-size:12px;}");

    filterRow->addWidget(m_svcSearchEdit, 1);
    filterRow->addWidget(m_svcFilterCombo);
    layout->addLayout(filterRow);

    m_servicesTable = new QTableWidget(page);
    m_servicesTable->setColumnCount(7);
    m_servicesTable->setHorizontalHeaderLabels({"Вкл.", "Служба", "Статус", "Тип запуска", "Нагрузка", "Категория", "Кому можно отключать / Описание"});
    m_servicesTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_servicesTable->horizontalHeader()->setStretchLastSection(true);
    m_servicesTable->horizontalHeader()->setMinimumSectionSize(40);
    m_servicesTable->setColumnWidth(0, 48);
    m_servicesTable->setColumnWidth(1, 225);
    m_servicesTable->setColumnWidth(2, 92);
    m_servicesTable->setColumnWidth(3, 86);
    m_servicesTable->setColumnWidth(4, 128);
    m_servicesTable->setColumnWidth(5, 108);
    m_servicesTable->setColumnWidth(6, 260);
    m_servicesTable->verticalHeader()->setVisible(false);
    m_servicesTable->verticalHeader()->setDefaultSectionSize(25);
    m_servicesTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_servicesTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_servicesTable->setContextMenuPolicy(Qt::CustomContextMenu);
    m_servicesTable->setStyleSheet(
        "QTableWidget { background-color: rgba(255,255,255,0.05); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.12); border-radius: 6px; font-size: 12px; }"
        "QTableWidget::item:selected { background-color: rgba(96,205,255,0.22); }"
        "QHeaderView::section { background-color: rgba(255,255,255,0.08); color: #FFFFFF; border: none; padding: 6px 8px; }"
    );
    layout->addWidget(m_servicesTable, 1);

    auto* detailCard = new QFrame(page);
    detailCard->setStyleSheet("QFrame { background-color: rgba(255,255,255,0.055); border: 1px solid rgba(96,205,255,0.28); border-radius: 8px; }");
    auto* dl = new QVBoxLayout(detailCard);
    dl->setContentsMargins(10, 6, 10, 6);
    m_svcDetailsLabel = new QLabel("Выберите службу для подробного описания. ПКМ по строке — запуск, остановка и тип запуска.", detailCard);
    m_svcDetailsLabel->setWordWrap(true);
    m_svcDetailsLabel->setStyleSheet("color: #FFFFFF; font-size: 12px; border: none; background: transparent;");
    dl->addWidget(m_svcDetailsLabel);
    layout->addWidget(detailCard);

    m_svcFeedbackLabel = new QLabel(page);
    m_svcFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 11.5px;");
    layout->addWidget(m_svcFeedbackLabel);

    connect(refreshBtn, &QAbstractButton::clicked, this, [this]() { m_services.clear(); reloadServicesTable(); });
    connect(m_svcSearchEdit, &QLineEdit::textChanged, this, [this]() { reloadServicesTable(); });
    connect(m_svcFilterCombo, &QComboBox::currentIndexChanged, this, [this]() { reloadServicesTable(); });

    connect(m_servicesTable, &QTableWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QTableWidgetItem* clicked = m_servicesTable->itemAt(pos);
        if (!clicked) return;
        int row = clicked->row();
        m_servicesTable->selectRow(row);
        QTableWidgetItem* c0 = m_servicesTable->item(row, 0);
        if (!c0) return;
        int idx = c0->data(Qt::UserRole).toInt();
        if (idx < 0 || idx >= m_services.size()) return;
        auto& s = m_services[idx];

        QMenu menu(this);
        menu.setStyleSheet("QMenu{background:#1B2230;color:#FFFFFF;border:1px solid rgba(96,205,255,0.35);border-radius:8px;padding:4px;}QMenu::item{padding:6px 16px;border-radius:5px;}QMenu::item:selected{background:rgba(96,205,255,0.22);}");
        QAction* actStart   = menu.addAction("▶ Запустить службу");
        QAction* actStop    = menu.addAction("⏹ Остановить службу");
        QAction* actRestart = menu.addAction("↻ Перезапустить службу");
        actStart->setEnabled(!s.isRunning);
        actStop->setEnabled(s.isRunning);
        menu.addSeparator();
        QMenu* typeMenu = menu.addMenu("⚙ Тип запуска");
        QAction* actAuto = typeMenu->addAction("Автоматически");
        QAction* actMan  = typeMenu->addAction("Вручную");
        QAction* actDis  = typeMenu->addAction("Отключена");
        menu.addSeparator();
        QAction* actCopy = menu.addAction("📋 Копировать системное имя (" + s.serviceName + ")");
        QAction* actWeb  = menu.addAction("🌐 Найти в Google");

        QAction* chosen = menu.exec(m_servicesTable->viewport()->mapToGlobal(pos));
        if (!chosen) return;
        QString err;
        bool ok = true;
        if (chosen == actStart) {
            ok = ServicesManager::startServiceNow(s, &err);
            if (ok) m_svcFeedbackLabel->setText("▶ Служба «" + s.displayName + "» запущена.");
        } else if (chosen == actStop) {
            ok = ServicesManager::stopServiceNow(s, &err);
            if (ok) m_svcFeedbackLabel->setText("⏹ Служба «" + s.displayName + "» остановлена.");
        } else if (chosen == actRestart) {
            ServicesManager::stopServiceNow(s, nullptr);
            ok = ServicesManager::startServiceNow(s, &err);
            if (ok) m_svcFeedbackLabel->setText("↻ Служба «" + s.displayName + "» перезапущена.");
        } else if (chosen == actAuto) {
            ok = ServicesManager::setServiceStartType(s, 0, &err);
        } else if (chosen == actMan) {
            ok = ServicesManager::setServiceStartType(s, 1, &err);
        } else if (chosen == actDis) {
            ok = ServicesManager::setServiceStartType(s, 2, &err);
        } else if (chosen == actCopy) {
            QApplication::clipboard()->setText(s.serviceName);
            return;
        } else if (chosen == actWeb) {
            QDesktopServices::openUrl(QUrl("https://www.google.com/search?q=" + QUrl::toPercentEncoding(s.serviceName + " windows service")));
            return;
        }
        if (!ok && m_svcFeedbackLabel) {
            m_svcFeedbackLabel->setStyleSheet("color:#FF99A4;font-size:12px;");
            m_svcFeedbackLabel->setText(err);
        }
        reloadServicesTable();
    });

    connect(m_servicesTable, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (row < 0) return;
        QTableWidgetItem* it = m_servicesTable->item(row, 0);
        int idx = it ? it->data(Qt::UserRole).toInt() : row;
        if (idx < 0 || idx >= m_services.size()) return;
        const auto& s = m_services[idx];
        m_svcDetailsLabel->setText(QString("<b>%1</b> (%2 • %3)<br><span style='color:#60CDFF;'>Что делает:</span> %4<br><span style='color:#FCE100;'>Последствия:</span> %5<br><span style='color:#6CCB5F;'>Рекомендация:</span> %6")
            .arg(s.displayName, s.serviceName, s.startTypeText, s.whatItDoes, s.consequences, s.whoCanDisable));
    });
    connect(m_servicesTable, &QTableWidget::cellChanged, this, [this](int row, int col) {
        if (col != 0 || row < 0) return;
        QTableWidgetItem* it = m_servicesTable->item(row, 0);
        if (!it) return;
        int idx = it->data(Qt::UserRole).toInt();
        if (idx < 0 || idx >= m_services.size()) return;
        bool en = (it->checkState() == Qt::Checked);
        if (!en && m_services[idx].safetyTag == "Системная") {
            if (QMessageBox::warning(this, "Критическая служба Windows",
                    QString("Служба «%1» (%2) является критической системной службой Windows.\nЕё отключение может нарушить работу системы.\n\nВсё равно отключить?")
                        .arg(m_services[idx].displayName, m_services[idx].serviceName),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
                reloadServicesTable();
                return;
            }
        }
        const bool rebootFlag = m_services[idx].needsReboot;
        const QString dispName = m_services[idx].displayName;
        QString err;
        if (!ServicesManager::setServiceEnabled(m_services[idx], en, &err)) {
            m_svcFeedbackLabel->setStyleSheet("color: #FF99A4; font-size: 12px;");
            m_svcFeedbackLabel->setText(err);
        } else {
            m_svcFeedbackLabel->setStyleSheet(rebootFlag ? "color: #FCE100; font-size: 12px;" : "color: #6CCB5F; font-size: 12px;");
            m_svcFeedbackLabel->setText(rebootFlag
                ? QString("Служба «%1» изменена. Рекомендуется перезагрузить Windows для полного эффекта.").arg(dispName)
                : QString("Служба «%1» %2.").arg(dispName, en ? "включена" : "отключена"));
            if (rebootFlag) {
                auto ans = QMessageBox::information(this, "Рекомендуется перезагрузка",
                    QString("Для полного применения изменений службы «%1» требуется перезагрузка системы.\n\nПерезагрузить компьютер сейчас?").arg(dispName),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
                if (ans == QMessageBox::Yes) UpdatesManager::restartWindowsNow(nullptr);
            }
        }
        reloadServicesTable();
    });

    return page;
}

void MainWindow::reloadServicesTable() {
    if (!m_servicesTable) return;
    if (m_services.isEmpty()) {
        if (m_servicesLoading) return;
        m_servicesLoading = true;
        showTabLoadingOverlay(5, "Загрузка всех служб Windows…");
        std::thread([this]() {
            auto loaded = ServicesManager::loadServices();
            QMetaObject::invokeMethod(this, [this, loaded]() {
                m_services = loaded;
                m_servicesLoading = false;
                hideTabLoadingOverlay(5);
                reloadServicesTable();
            }, Qt::QueuedConnection);
        }).detach();
        return;
    }

    const QString query = m_svcSearchEdit ? m_svcSearchEdit->text().trimmed().toLower() : QString();
    const int fIdx = m_svcFilterCombo ? m_svcFilterCombo->currentIndex() : 0;

    QVector<int> visibleIdx;
    visibleIdx.reserve(m_services.size());
    int totalLoadSum = 0;
    int runningCount = 0;
    double totalRamMb = 0.0;
    for (int i = 0; i < m_services.size(); ++i) {
        const auto& s = m_services[i];
        totalLoadSum += s.loadPercent;
        if (s.isRunning) { ++runningCount; totalRamMb += s.ramMb; }

        if (fIdx == 1 && !s.isCurated) continue;
        if (fIdx == 2 && !s.isRunning) continue;
        if (fIdx == 3 && s.isEnabled) continue;
        if (fIdx == 4 && s.safetyTag != "Безопасно") continue;
        if (!query.isEmpty()) {
            if (!s.displayName.toLower().contains(query) &&
                !s.serviceName.toLower().contains(query) &&
                !s.whatItDoes.toLower().contains(query)) continue;
        }
        visibleIdx.append(i);
    }

    m_servicesTable->setSortingEnabled(false);
    m_servicesTable->blockSignals(true);
    m_servicesTable->setRowCount(visibleIdx.size());
    for (int row = 0; row < visibleIdx.size(); ++row) {
        int i = visibleIdx[row];
        const auto& s = m_services[i];
        auto* chk = new NumericSortItem();
        chk->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        chk->setCheckState(s.isEnabled ? Qt::Checked : Qt::Unchecked);
        chk->setData(Qt::UserRole, i);
        chk->setData(Qt::UserRole + 1, s.isEnabled ? 1 : 0);

        auto* tagItem = new NumericSortItem(s.safetyTag);
        if (s.safetyTag == "Безопасно") tagItem->setForeground(QColor("#6CCB5F"));
        else if (s.safetyTag == "Осторожно" || s.safetyTag == "Системная") tagItem->setForeground(QColor("#FF99A4"));
        else if (s.safetyTag == "Зависит от задач") tagItem->setForeground(QColor("#FCE100"));
        else tagItem->setForeground(QColor(255, 255, 255, 165));

        auto* stItem = new NumericSortItem(s.isEnabled ? (s.isRunning ? "Работает" : "Ожидание") : "Отключена");
        stItem->setForeground(s.isRunning ? QColor("#60CDFF") : (s.isEnabled ? QColor(255,255,255,170) : QColor(255,255,255,110)));

        QString loadTxt = s.ramMb > 0.1
            ? QString("%1 МБ • %2%").arg(s.ramMb, 0, 'f', 0).arg(s.loadPercent)
            : (s.isRunning ? "Активна" : (s.needsReboot ? "↻ Рестарт" : "—"));
        auto* loadItem = new NumericSortItem(loadTxt);
        loadItem->setData(Qt::UserRole + 1, s.loadPercent);
        loadItem->setForeground(s.loadPercent >= 50 ? QColor("#FF8A96") : (s.loadPercent >= 25 ? QColor("#FCE100") : QColor("#6CCB5F")));

        m_servicesTable->setItem(row, 0, chk);
        m_servicesTable->setItem(row, 1, new NumericSortItem(QString("%1 (%2)").arg(s.displayName, s.serviceName)));
        m_servicesTable->setItem(row, 2, stItem);
        m_servicesTable->setItem(row, 3, new NumericSortItem(s.startTypeText));
        m_servicesTable->setItem(row, 4, loadItem);
        m_servicesTable->setItem(row, 5, tagItem);
        m_servicesTable->setItem(row, 6, new NumericSortItem(s.isCurated ? s.whoCanDisable : s.whatItDoes));
    }
    if (m_svcTotalLoadBar && !m_services.isEmpty()) {
        int avgPct = qBound(0, totalLoadSum / m_services.size(), 100);
        m_svcTotalLoadBar->setValue(avgPct);
        m_svcTotalLoadBar->setLabel(QString("Всего служб: %1  •  Показано: %2  •  Активных: %3  •  ОЗУ: %4 МБ")
            .arg(m_services.size()).arg(visibleIdx.size()).arg(runningCount).arg(totalRamMb, 0, 'f', 0));
    }
    m_servicesTable->blockSignals(false);
    m_servicesTable->setSortingEnabled(true);
}

void MainWindow::openRecycleBinPreviewDialog() {
    QDialog dlg(this);
    dlg.setWindowTitle("Корзина Windows — предпросмотр и восстановление");
    dlg.resize(840, 520);
    dlg.setStyleSheet("QDialog{background:#111722;color:#FFFFFF;}QTableWidget{background:rgba(255,255,255,0.04);color:#EAF4FF;border:1px solid rgba(96,205,255,0.22);border-radius:8px;}QHeaderView::section{background:rgba(96,205,255,0.14);color:#9FD8FF;border:none;padding:6px;font-weight:700;}QPushButton{background:rgba(255,255,255,0.08);color:#fff;border:1px solid rgba(255,255,255,0.18);border-radius:7px;padding:6px 12px;font-weight:600;}QPushButton:hover{background:rgba(96,205,255,0.24);}");
    auto* vl = new QVBoxLayout(&dlg);
    auto* tbl = new QTableWidget(&dlg);
    tbl->setColumnCount(4);
    tbl->setHorizontalHeaderLabels({"Имя файла / папки", "Исходный путь", "Размер", "Дата удаления"});
    tbl->horizontalHeader()->setStretchLastSection(true);
    tbl->setColumnWidth(0, 220);
    tbl->setColumnWidth(1, 300);
    tbl->setColumnWidth(2, 100);
    tbl->setSelectionBehavior(QAbstractItemView::SelectRows);
    tbl->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tbl->verticalHeader()->setVisible(false);
    vl->addWidget(tbl, 1);

    auto* previewLbl = new QLabel("Выберите элемент для предпросмотра информации.", &dlg);
    previewLbl->setWordWrap(true);
    previewLbl->setStyleSheet("background:rgba(255,255,255,0.04);border:1px solid rgba(96,205,255,0.18);border-radius:8px;padding:8px 10px;color:#CFE9FF;font-size:12px;");
    vl->addWidget(previewLbl);

    auto* row = new QHBoxLayout();
    auto* refreshBtn = new QPushButton("↻ Обновить", &dlg);
    auto* openExplorerBtn = new QPushButton("📂 Открыть в Проводнике", &dlg);
    auto* restoreBtn = new QPushButton("↩ Восстановить", &dlg);
    restoreBtn->setStyleSheet("QPushButton{background:rgba(108,203,95,0.20);color:#7CE070;border:1px solid rgba(108,203,95,0.45);border-radius:7px;padding:6px 12px;font-weight:700;}");
    auto* restoreToBtn = new QPushButton("📁 Восстановить в папку…", &dlg);
    auto* emptyBtn = new QPushButton("🗑 Очистить корзину", &dlg);
    emptyBtn->setStyleSheet("QPushButton{background:rgba(255,110,125,0.18);color:#FF99A4;border:1px solid rgba(255,110,125,0.42);border-radius:7px;padding:6px 12px;font-weight:700;}");
    auto* closeBtn = new QPushButton("Закрыть", &dlg);
    row->addWidget(refreshBtn);
    row->addWidget(openExplorerBtn);
    row->addWidget(restoreBtn);
    row->addWidget(restoreToBtn);
    row->addWidget(emptyBtn);
    row->addStretch();
    row->addWidget(closeBtn);
    vl->addLayout(row);

    auto loadBin = [this, tbl, previewLbl]() {
        tbl->setRowCount(0);
        const QString ps =
            "[Console]::OutputEncoding=[System.Text.Encoding]::UTF8;"
            "$sh=New-Object -ComObject Shell.Application;"
            "$rb=$sh.Namespace(0x0A);"
            "$items=@();foreach($it in $rb.Items()){"
            "$items += [pscustomobject]@{Name=$it.Name;Orig=$rb.GetDetailsOf($it,1);Date=$rb.GetDetailsOf($it,2);Size=$rb.GetDetailsOf($it,3);Path=$it.Path}"
            "};$items|ConvertTo-Json -Compress";
        QProcess p;
        p.start("powershell.exe", {"-NoProfile", "-NonInteractive", "-Command", ps});
        if (!p.waitForFinished(12000)) return;
        const QByteArray out = p.readAllStandardOutput().trimmed();
        RecycleBinInfo info = SystemCleaner::getRecycleBinInfo();
        refreshRecycleBinTray(true);
        if (out.isEmpty()) {
            previewLbl->setText(info.itemCount > 0
                ? QString("В корзине элементов: %1 (%2)").arg(info.itemCount).arg(SystemCleaner::formatBytes(info.bytes))
                : "Корзина пуста.");
            return;
        }
        QJsonDocument doc = QJsonDocument::fromJson(out);
        QJsonArray arr;
        if (doc.isArray()) arr = doc.array();
        else if (doc.isObject()) arr.append(doc.object());
        tbl->setRowCount(arr.size());
        for (int i = 0; i < arr.size(); ++i) {
            const auto o = arr[i].toObject();
            auto* nIt = new QTableWidgetItem(o["Name"].toString());
            nIt->setData(Qt::UserRole, o["Path"].toString());
            tbl->setItem(i, 0, nIt);
            tbl->setItem(i, 1, new QTableWidgetItem(o["Orig"].toString()));
            tbl->setItem(i, 2, new QTableWidgetItem(o["Size"].toString()));
            tbl->setItem(i, 3, new QTableWidgetItem(o["Date"].toString()));
        }
        previewLbl->setText(arr.isEmpty()
            ? "Корзина пуста."
            : QString("В корзине элементов: %1  •  Общий размер: %2").arg(arr.size()).arg(SystemCleaner::formatBytes(info.bytes)));
    };
    connect(tbl, &QTableWidget::currentCellChanged, &dlg, [tbl, previewLbl](int r, int, int, int) {
        if (r < 0 || !tbl->item(r, 0)) return;
        previewLbl->setText(QString("<b>%1</b><br>Исходное место: %2  •  Размер: %3  •  Удалено: %4")
            .arg(tbl->item(r, 0)->text(), tbl->item(r, 1)->text(), tbl->item(r, 2)->text(), tbl->item(r, 3)->text()));
    });
    connect(refreshBtn, &QPushButton::clicked, &dlg, loadBin);
    connect(openExplorerBtn, &QPushButton::clicked, &dlg, []() { SystemCleaner::openRecycleBinFolder(); });
    connect(restoreBtn, &QPushButton::clicked, &dlg, [tbl, loadBin]() {
        const int r = tbl->currentRow();
        if (r < 0 || !tbl->item(r, 0)) return;
        QString name = tbl->item(r, 0)->text();
        QString orig = tbl->item(r, 1)->text();
        QString srcPath = tbl->item(r, 0)->data(Qt::UserRole).toString();
        if (orig.isEmpty()) return;
        QString ps = QString("Move-Item -LiteralPath '%1' -Destination '%2' -Force").arg(srcPath.replace("'", "''"), (orig + "\\" + name).replace("'", "''"));
        QProcess::execute("powershell.exe", {"-NoProfile", "-NonInteractive", "-Command", ps});
        loadBin();
    });
    connect(restoreToBtn, &QPushButton::clicked, &dlg, [&dlg, tbl, loadBin]() {
        const int r = tbl->currentRow();
        if (r < 0 || !tbl->item(r, 0)) return;
        QString dstDir = QFileDialog::getExistingDirectory(&dlg, "Выберите папку для восстановления");
        if (dstDir.isEmpty()) return;
        QString name = tbl->item(r, 0)->text();
        QString srcPath = tbl->item(r, 0)->data(Qt::UserRole).toString();
        QString ps = QString("Move-Item -LiteralPath '%1' -Destination '%2' -Force").arg(srcPath.replace("'", "''"), QDir::toNativeSeparators(dstDir + "/" + name).replace("'", "''"));
        QProcess::execute("powershell.exe", {"-NoProfile", "-NonInteractive", "-Command", ps});
        loadBin();
    });
    connect(emptyBtn, &QPushButton::clicked, &dlg, [this, &dlg, loadBin]() {
        if (QMessageBox::question(&dlg, "Очистить корзину", "Безвозвратно удалить все файлы из корзины?") != QMessageBox::Yes) return;
        qint64 freed = 0;
        SystemCleaner::emptyRecycleBin(&freed);
        loadBin();
        m_cleanupCats.clear();
        refreshCleanerAndRam(false);
    });
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    loadBin();
    dlg.exec();
}

void MainWindow::setupRecycleBinTray() {
    if (!QSystemTrayIcon::isSystemTrayAvailable() || m_recycleBinTray) return;

    QSettings st("StereoTipLab", "StereoTweaker");
    const bool trayEnabled = st.value("RecycleBin/TrayEnabled", true).toBool();
    const int savedInterval = st.value("RecycleBin/AutoCleanIntervalMin", 0).toInt();

    m_recycleBinTray = new QSystemTrayIcon(SystemCleaner::createRecycleBinTrayIcon(0, 0), this);

    auto* rbMenu = new QMenu(this);
    rbMenu->setStyleSheet(
        "QMenu { background-color: #1B212E; color: #FFFFFF; border: 1px solid rgba(96,205,255,0.40); border-radius: 8px; padding: 4px; }"
        "QMenu::item { padding: 6px 14px; border-radius: 5px; font-size: 12px; }"
        "QMenu::item:selected { background-color: rgba(96,205,255,0.24); }"
        "QMenu::item:disabled { color: #9FD8FF; font-weight: 700; }"
        "QMenu::separator { height: 1px; background: rgba(255,255,255,0.12); margin: 4px 8px; }"
    );

    m_rbTrayStatusAct = rbMenu->addAction("🗑 Корзина: проверка…");
    m_rbTrayStatusAct->setEnabled(false);
    rbMenu->addSeparator();

    QAction* openBinAct = rbMenu->addAction("📂 Открыть корзину");
    connect(openBinAct, &QAction::triggered, this, []() { SystemCleaner::openRecycleBinFolder(); });

    QAction* previewBinAct = rbMenu->addAction("👁 Предпросмотр и восстановление…");
    connect(previewBinAct, &QAction::triggered, this, [this]() {
        showNormal(); raise(); activateWindow();
        openRecycleBinPreviewDialog();
    });

    m_rbTrayEmptyAct = rbMenu->addAction("🧹 Очистить корзину сейчас");
    connect(m_rbTrayEmptyAct, &QAction::triggered, this, [this]() {
        qint64 freed = 0;
        if (SystemCleaner::emptyRecycleBin(&freed)) {
            refreshRecycleBinTray(true);
            if (m_recycleBinTray) {
                m_recycleBinTray->showMessage("Корзина очищена",
                    freed > 0 ? QString("Освобождено: %1").arg(SystemCleaner::formatBytes(freed)) : "Корзина пуста.",
                    QSystemTrayIcon::Information, 3200);
            }
            if (!m_cleanerBusy && m_stack && m_stack->currentIndex() == 6) {
                m_cleanupCats.clear();
                refreshCleanerAndRam(false);
            }
        }
    });

    rbMenu->addSeparator();

    QMenu* timerSub = rbMenu->addMenu("⏱ Таймер автоочистки");
    timerSub->setStyleSheet(rbMenu->styleSheet());
    m_rbTimerGroup = new QActionGroup(this);
    m_rbTimerGroup->setExclusive(true);

    const QVector<QPair<int, QString>> intervals = {
        {0, "Выключен"},
        {15, "Каждые 15 минут"},
        {30, "Каждые 30 минут"},
        {60, "Каждый час"},
        {180, "Каждые 3 часа"},
        {360, "Каждые 6 часов"},
        {1440, "Раз в день (24 часа)"},
        {10080, "Раз в неделю (7 дней)"}
    };
    for (const auto& iv : intervals) {
        QAction* act = timerSub->addAction(iv.second);
        act->setCheckable(true);
        act->setData(iv.first);
        if (iv.first == savedInterval) act->setChecked(true);
        m_rbTimerGroup->addAction(act);
        connect(act, &QAction::triggered, this, [this, mins = iv.first]() {
            setRecycleBinAutoCleanInterval(mins);
        });
    }

    QAction* refreshAct = rbMenu->addAction("🔄 Обновить состояние");
    connect(refreshAct, &QAction::triggered, this, [this]() { refreshRecycleBinTray(true); });

    QAction* openCleanerAct = rbMenu->addAction("⚡ Открыть «Stereo BinRAM»");
    connect(openCleanerAct, &QAction::triggered, this, [this]() {
        showNormal(); raise(); activateWindow();
        if (m_navButtons.size() > 6) m_navButtons[6]->click();
    });

    rbMenu->addSeparator();
    QAction* hideTrayAct = rbMenu->addAction("Скрыть иконку корзины из трея");
    connect(hideTrayAct, &QAction::triggered, this, [this]() {
        QSettings s("StereoTipLab", "StereoTweaker");
        s.setValue("RecycleBin/TrayEnabled", false);
        s.sync();
        if (m_recycleBinTray) m_recycleBinTray->hide();
        if (m_cleanerBinTrayCheck) {
            m_cleanerBinTrayCheck->blockSignals(true);
            m_cleanerBinTrayCheck->setChecked(false);
            m_cleanerBinTrayCheck->blockSignals(false);
        }
    });

    m_recycleBinTray->setContextMenu(rbMenu);

    // Один клик ЛКМ — сразу открывает Корзину Windows
    connect(m_recycleBinTray, &QSystemTrayIcon::activated, this, [](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger) {
            SystemCleaner::openRecycleBinFolder();
        }
    });

    m_rbAutoCleanTimer = new QTimer(this);
    connect(m_rbAutoCleanTimer, &QTimer::timeout, this, [this]() {
        RecycleBinInfo info = SystemCleaner::getRecycleBinInfo();
        if (info.bytes > 0 || info.itemCount > 0) {
            qint64 freed = 0;
            if (SystemCleaner::emptyRecycleBin(&freed)) {
                refreshRecycleBinTray(true);
                if (m_recycleBinTray && m_recycleBinTray->isVisible()) {
                    m_recycleBinTray->showMessage("Автоочистка корзины",
                        QString("Корзина автоматически очищена (освобождено %1).").arg(SystemCleaner::formatBytes(freed)),
                        QSystemTrayIcon::Information, 4000);
                }
                if (!m_cleanerBusy && m_stack && m_stack->currentIndex() == 6) {
                    m_cleanupCats.clear();
                    refreshCleanerAndRam(false);
                }
            }
        }
    });

    m_rbPollTimer = new QTimer(this);
    m_rbPollTimer->setInterval(5000);
    connect(m_rbPollTimer, &QTimer::timeout, this, [this]() { refreshRecycleBinTray(false); });
    m_rbPollTimer->start();

    setRecycleBinAutoCleanInterval(savedInterval);
    refreshRecycleBinTray(true);

    if (trayEnabled) m_recycleBinTray->show();
}

void MainWindow::setRecycleBinAutoCleanInterval(int minutes) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("RecycleBin/AutoCleanIntervalMin", minutes);
    st.sync();

    if (m_rbAutoCleanTimer) {
        m_rbAutoCleanTimer->stop();
        if (minutes > 0) {
            m_rbAutoCleanTimer->start(minutes * 60 * 1000);
        }
    }
    if (m_rbTimerGroup) {
        for (QAction* act : m_rbTimerGroup->actions()) {
            if (act->data().toInt() == minutes) {
                act->blockSignals(true);
                act->setChecked(true);
                act->blockSignals(false);
            }
        }
    }
    if (m_cleanerBinTimerCombo) {
        int idx = m_cleanerBinTimerCombo->findData(minutes);
        if (idx >= 0 && m_cleanerBinTimerCombo->currentIndex() != idx) {
            m_cleanerBinTimerCombo->blockSignals(true);
            m_cleanerBinTimerCombo->setCurrentIndex(idx);
            m_cleanerBinTimerCombo->blockSignals(false);
        }
    }
    refreshRecycleBinTray(true);
}

void MainWindow::refreshRecycleBinTray(bool forceIconUpdate) {
    RecycleBinInfo info = SystemCleaner::getRecycleBinInfo();
    const bool changed = forceIconUpdate || (info.bytes != m_lastRbBytes) || (info.itemCount != m_lastRbItems);
    if (!changed) return;
    m_lastRbBytes = info.bytes;
    m_lastRbItems = info.itemCount;

    const int intervalMin = QSettings("StereoTipLab", "StereoTweaker").value("RecycleBin/AutoCleanIntervalMin", 0).toInt();
    QString timerTxt = "выкл";
    if (intervalMin == 15) timerTxt = "каждые 15 мин";
    else if (intervalMin == 30) timerTxt = "каждые 30 мин";
    else if (intervalMin == 60) timerTxt = "каждый час";
    else if (intervalMin == 180) timerTxt = "каждые 3 ч";
    else if (intervalMin == 360) timerTxt = "каждые 6 ч";
    else if (intervalMin == 1440) timerTxt = "раз в день";
    else if (intervalMin == 10080) timerTxt = "раз в неделю";

    const bool isEmpty = (info.bytes <= 0 && info.itemCount <= 0);
    const QString statusLine = isEmpty
        ? "🗑 Корзина пуста"
        : QString("🗑 Корзина: %1 (%2 шт.)").arg(SystemCleaner::formatBytes(info.bytes)).arg(info.itemCount);

    if (m_recycleBinTray) {
        m_recycleBinTray->setIcon(SystemCleaner::createRecycleBinTrayIcon(info.bytes, info.itemCount));
        m_recycleBinTray->setToolTip(QString("%1\nАвтоочистка: %2\nЛКМ: открыть корзину • ПКМ: опции")
            .arg(statusLine, timerTxt));
    }
    if (m_rbTrayStatusAct) {
        m_rbTrayStatusAct->setText(statusLine + (intervalMin > 0 ? QString("  •  ⏱ %1").arg(timerTxt) : ""));
    }
    if (m_rbTrayEmptyAct) {
        m_rbTrayEmptyAct->setEnabled(!isEmpty);
    }
    if (m_cleanerBinBadgeLbl) {
        m_cleanerBinBadgeLbl->setText(statusLine);
        if (isEmpty) {
            m_cleanerBinBadgeLbl->setStyleSheet("color:#6CCB5F;background:rgba(108,203,95,0.12);border:1px solid rgba(108,203,95,0.34);border-radius:7px;padding:4px 10px;font-size:11.5px;font-weight:700;");
        } else if (info.bytes >= 1024LL * 1024 * 1024) {
            m_cleanerBinBadgeLbl->setStyleSheet("color:#FF99A4;background:rgba(255,95,109,0.16);border:1px solid rgba(255,95,109,0.42);border-radius:7px;padding:4px 10px;font-size:11.5px;font-weight:700;");
        } else {
            m_cleanerBinBadgeLbl->setStyleSheet("color:#FCE100;background:rgba(252,225,0,0.14);border:1px solid rgba(252,225,0,0.38);border-radius:7px;padding:4px 10px;font-size:11.5px;font-weight:700;");
        }
    }
}

QWidget* MainWindow::createCleanerBoostTab() {
    auto* page = new QWidget(this);
    page->setStyleSheet("background: transparent;");
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 4, 0, 0);
    layout->setSpacing(12);

    auto* titleLabel = new QLabel("Stereo Clean", page);
    titleLabel->setAlignment(Qt::AlignCenter);
    titleLabel->setStyleSheet("color: #60CDFF; font-size: 24px; font-weight: 700; letter-spacing: 1px;");
    layout->addWidget(titleLabel);

    auto* boostCard = new QFrame(page);
    boostCard->setStyleSheet("QFrame { background-color: rgba(255,255,255,0.045); border: 1px solid rgba(96,205,255,0.18); border-radius: 12px; }");
    auto* boostRow = new QVBoxLayout(boostCard);
    boostRow->setContentsMargins(16, 8, 16, 10);
    boostRow->setSpacing(6);

    auto* boostTopRow = new QHBoxLayout();
    boostTopRow->setSpacing(8);

    m_cleanerBinBadgeLbl = new QLabel("🗑 Корзина: проверка…", boostCard);
    m_cleanerBinBadgeLbl->setStyleSheet("color:#CFE9FF;background:rgba(96,205,255,0.12);border:1px solid rgba(96,205,255,0.32);border-radius:7px;padding:4px 10px;font-size:11.5px;font-weight:700;");

    auto* binBtn = new QPushButton("👁 Предпросмотр", boostCard);
    binBtn->setCursor(Qt::PointingHandCursor);
    binBtn->setToolTip("Открыть предпросмотр и восстановление файлов из Корзины");
    binBtn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.14);color:#CFE9FF;border:1px solid rgba(96,205,255,0.34);border-radius:7px;padding:4px 10px;font-size:11.5px;font-weight:600;}QPushButton:hover{background:rgba(96,205,255,0.28);color:#FFFFFF;}");
    connect(binBtn, &QPushButton::clicked, this, [this]() { openRecycleBinPreviewDialog(); });

    auto* quickEmptyBinBtn = new QPushButton("🧹 Очистить корзину", boostCard);
    quickEmptyBinBtn->setCursor(Qt::PointingHandCursor);
    quickEmptyBinBtn->setStyleSheet("QPushButton{background:rgba(255,110,125,0.16);color:#FF99A4;border:1px solid rgba(255,110,125,0.38);border-radius:7px;padding:4px 10px;font-size:11.5px;font-weight:600;}QPushButton:hover{background:rgba(255,110,125,0.28);color:#FFFFFF;}");
    connect(quickEmptyBinBtn, &QPushButton::clicked, this, [this]() {
        qint64 freed = 0;
        if (SystemCleaner::emptyRecycleBin(&freed)) {
            refreshRecycleBinTray(true);
            if (m_cleanerFeedbackLabel) {
                m_cleanerFeedbackLabel->setStyleSheet("color: #6CCB5F; font-size: 12.5px; font-weight: 600;");
                m_cleanerFeedbackLabel->setText(freed > 0
                    ? QString("Корзина очищена! Освобождено: %1").arg(SystemCleaner::formatBytes(freed))
                    : "Корзина уже пуста.");
            }
            m_cleanupCats.clear();
            refreshCleanerAndRam(false);
        }
    });

    m_cleanerBinTrayCheck = new QCheckBox("Иконка в трее", boostCard);
    m_cleanerBinTrayCheck->setChecked(QSettings("StereoTipLab", "StereoTweaker").value("RecycleBin/TrayEnabled", true).toBool());
    m_cleanerBinTrayCheck->setToolTip("Показывать иконку Корзины в системном трее с уровнем заполнения и автоочисткой");
    m_cleanerBinTrayCheck->setStyleSheet("color:#CFE9FF;font-size:11.5px;font-weight:600;border:none;background:transparent;");
    connect(m_cleanerBinTrayCheck, &QCheckBox::toggled, this, [this](bool on) {
        QSettings st("StereoTipLab", "StereoTweaker");
        st.setValue("RecycleBin/TrayEnabled", on);
        st.sync();
        if (m_recycleBinTray) {
            if (on) {
                refreshRecycleBinTray(true);
                m_recycleBinTray->show();
            } else {
                m_recycleBinTray->hide();
            }
        }
    });

    m_cleanerBinTimerCombo = new QComboBox(boostCard);
    m_cleanerBinTimerCombo->setToolTip("Таймер автоматической очистки Корзины");
    m_cleanerBinTimerCombo->setStyleSheet("QComboBox{background:rgba(255,255,255,0.07);color:#EAF4FF;border:1px solid rgba(96,205,255,0.30);border-radius:7px;padding:3px 8px;font-size:11.5px;}QComboBox QAbstractItemView{background:#1B212E;color:#FFFFFF;selection-background-color:rgba(96,205,255,0.32);}");
    m_cleanerBinTimerCombo->addItem("⏱ Автоочистка: Выкл", 0);
    m_cleanerBinTimerCombo->addItem("⏱ Каждые 15 мин", 15);
    m_cleanerBinTimerCombo->addItem("⏱ Каждые 30 мин", 30);
    m_cleanerBinTimerCombo->addItem("⏱ Каждый час", 60);
    m_cleanerBinTimerCombo->addItem("⏱ Каждые 3 часа", 180);
    m_cleanerBinTimerCombo->addItem("⏱ Каждые 6 часов", 360);
    m_cleanerBinTimerCombo->addItem("⏱ Раз в день", 1440);
    m_cleanerBinTimerCombo->addItem("⏱ Раз в неделю", 10080);
    {
        int curMin = QSettings("StereoTipLab", "StereoTweaker").value("RecycleBin/AutoCleanIntervalMin", 0).toInt();
        int idx = m_cleanerBinTimerCombo->findData(curMin);
        if (idx >= 0) m_cleanerBinTimerCombo->setCurrentIndex(idx);
    }
    connect(m_cleanerBinTimerCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (idx < 0 || !m_cleanerBinTimerCombo) return;
        setRecycleBinAutoCleanInterval(m_cleanerBinTimerCombo->itemData(idx).toInt());
    });

    boostTopRow->addWidget(m_cleanerBinBadgeLbl);
    boostTopRow->addWidget(binBtn);
    boostTopRow->addWidget(quickEmptyBinBtn);
    boostTopRow->addStretch();
    boostTopRow->addWidget(m_cleanerBinTrayCheck);
    boostTopRow->addWidget(m_cleanerBinTimerCombo);
    boostRow->addLayout(boostTopRow);

    m_ramStatsLabel = new QLabel("Оперативная память...", boostCard);
    m_ramStatsLabel->setAlignment(Qt::AlignCenter);
    m_ramStatsLabel->setStyleSheet("color: rgba(255,255,255,0.9); font-size: 12.5px; font-weight: 600; border: none; background: transparent;");
    m_ramBar = new QProgressBar(boostCard);
    m_ramBar->setRange(0, 100);
    m_ramBar->setFixedHeight(8);
    m_ramBar->setTextVisible(false);
    m_ramBar->setStyleSheet("QProgressBar { background-color: rgba(255,255,255,0.10); border-radius: 4px; } QProgressBar::chunk { background-color: #60CDFF; border-radius: 4px; }");
    m_ramAnim = new QPropertyAnimation(m_ramBar, "value", this);
    m_ramAnim->setDuration(650);
    m_ramAnim->setEasingCurve(QEasingCurve::OutCubic);
    boostRow->addWidget(m_ramStatsLabel);
    boostRow->addWidget(m_ramBar);

    m_boostBtn = nullptr;
    layout->addWidget(boostCard);
    auto* orb = new CleanupOrbWidget(page);
    orb->setObjectName("cleanupOrbWidget");
    layout->addWidget(orb, 3);
    connect(orb, &CleanupOrbWidget::deepCleanRequested, this, [this]() { runPcBoostAsync(); });
    connect(orb, &CleanupOrbWidget::selectionChanged, this, [this](const QStringList& ids) {
        if (!m_cleanupTable) return;
        const QSet<QString> sel(ids.begin(), ids.end());
        m_cleanupTable->blockSignals(true);
        for (int r = 0; r < m_cleanupTable->rowCount(); ++r) {
            auto* it = m_cleanupTable->item(r, 0);
            if (!it) continue;
            int idx = it->data(Qt::UserRole).toInt();
            if (idx >= 0 && idx < m_cleanupCats.size()) {
                it->setCheckState(sel.contains(m_cleanupCats[idx].id) ? Qt::Checked : Qt::Unchecked);
            }
        }
        m_cleanupTable->blockSignals(false);
    });

    m_cleanupTable = new QTableWidget(page);
    m_cleanupTable->setColumnCount(4);
    m_cleanupTable->setHorizontalHeaderLabels({"Очистить", "Категория", "Размер", "Описание"});
    m_cleanupTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_cleanupTable->horizontalHeader()->setStretchLastSection(true);
    m_cleanupTable->setColumnWidth(0, 82);
    m_cleanupTable->setColumnWidth(1, 270);
    m_cleanupTable->setColumnWidth(2, 110);
    m_cleanupTable->setColumnWidth(3, 400);
    m_cleanupTable->verticalHeader()->setVisible(false);
    m_cleanupTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_cleanupTable->setStyleSheet("QTableWidget { background-color: rgba(255,255,255,0.05); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.12); border-radius: 6px; font-size: 12.5px; } QHeaderView::section { background-color: rgba(255,255,255,0.08); color: #FFFFFF; border: none; padding: 6px 10px; }");
    m_cleanupTable->setMaximumHeight(175);
    layout->addWidget(m_cleanupTable, 1);

    m_cleanerProgressBar = new QProgressBar(page);
    m_cleanerProgressBar->setRange(0, 100);
    m_cleanerProgressBar->setValue(0);
    m_cleanerProgressBar->setFixedHeight(8);
    m_cleanerProgressBar->setTextVisible(false);
    m_cleanerProgressBar->setVisible(false);
    m_cleanerProgressBar->setStyleSheet(
        "QProgressBar { background-color: rgba(255,255,255,0.08); border-radius: 4px; }"
        "QProgressBar::chunk { background-color: qlineargradient(x1:0,y1:0,x2:1,y2:0, stop:0 #60CDFF, stop:1 #6CCB5F); border-radius: 4px; }"
    );
    layout->addWidget(m_cleanerProgressBar);

    auto* cleanActions = new QHBoxLayout();
    m_runCleanBtn = new QPushButton("Очистить выбранное", page);
    m_runCleanBtn->setIcon(makeFluentGlyphIcon("\uE74D", QColor("#002107")));
    m_runCleanBtn->setCursor(Qt::PointingHandCursor);
    m_runCleanBtn->setStyleSheet("QPushButton { background-color: #6CCB5F; color: #002107; border: none; border-radius: 6px; padding: 7px 16px; font-size: 12.5px; font-weight: 700; } QPushButton:disabled { background-color: rgba(255,255,255,0.12); color: rgba(255,255,255,0.40); }");

    m_rescanCleanBtn = new QPushButton("Пересканировать", page);
    m_rescanCleanBtn->setIcon(makeFluentGlyphIcon("\uE72C", QColor("#FFFFFF")));
    m_rescanCleanBtn->setCursor(Qt::PointingHandCursor);
    m_rescanCleanBtn->setStyleSheet("QPushButton { background-color: rgba(255,255,255,0.08); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.16); border-radius: 6px; padding: 7px 14px; font-size: 12px; } QPushButton:disabled { opacity: 0.4; }");

    m_cleanerFeedbackLabel = new QLabel(page);
    m_cleanerFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 12px;");
    cleanActions->addWidget(m_runCleanBtn);
    cleanActions->addWidget(m_rescanCleanBtn);
    cleanActions->addWidget(m_cleanerFeedbackLabel, 1);
    layout->addLayout(cleanActions);

    if (m_boostBtn) connect(m_boostBtn, &QAbstractButton::clicked, this, [this]() { runPcBoostAsync(); });
    connect(m_runCleanBtn, &QPushButton::clicked, this, [this]() { runCleanerExecAsync(); });
    connect(m_rescanCleanBtn, &QPushButton::clicked, this, [this]() { runCleanerScanAsync(); });
    connect(m_cleanupTable, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* it) {
        if (!it || it->column() != 0) return;
        if (auto* orb = findChild<CleanupOrbWidget*>("cleanupOrbWidget")) {
            QStringList ids;
            for (int r = 0; r < m_cleanupTable->rowCount(); ++r) {
                if (auto* ci = m_cleanupTable->item(r, 0); ci && ci->checkState() == Qt::Checked) {
                    int idx = ci->data(Qt::UserRole).toInt();
                    if (idx >= 0 && idx < m_cleanupCats.size()) ids << m_cleanupCats[idx].id;
                }
            }
            orb->setSelectedIds(ids);
        }
    });

    return page;
}

void MainWindow::refreshCleanerAndRam(bool animateBar) {
    MemoryStatusSnapshot ram = SystemCleaner::getMemorySnapshot();
    if (m_ramStatsLabel) {
        m_ramStatsLabel->setText(QString("Оперативная память: %1% занято (%2 ГБ из %3 ГБ, свободно %4 ГБ)")
            .arg(ram.usagePercent).arg(ram.usedGb, 0, 'f', 1).arg(ram.totalGb, 0, 'f', 1).arg(ram.freeGb, 0, 'f', 1));
    }
    if (m_ramBar) {
        if (animateBar && m_ramAnim) {
            m_ramAnim->stop();
            m_ramAnim->setStartValue(m_ramBar->value());
            m_ramAnim->setEndValue(ram.usagePercent);
            m_ramAnim->start();
        } else {
            m_ramBar->setValue(ram.usagePercent);
        }
    }
    if (auto* orb = findChild<CleanupOrbWidget*>("cleanupOrbWidget")) {
        orb->setRamUsage(ram.usagePercent, ram.usedGb, ram.totalGb);
    }
    if (!m_cleanerBusy && m_cleanupCats.isEmpty()) {
        runCleanerScanAsync();
    }
}

void MainWindow::runCleanerScanAsync() {
    if (m_cleanerBusy || !m_cleanupTable) return;
    m_cleanerBusy = true;
    if (m_boostBtn) { m_boostBtn->setEnabled(false); m_boostBtn->setSpinning(true); } if (auto* orb = findChild<CleanupOrbWidget*>("cleanupOrbWidget")) orb->setSpinning(true);
    if (m_runCleanBtn) m_runCleanBtn->setEnabled(false);
    if (m_rescanCleanBtn) m_rescanCleanBtn->setEnabled(false);
    if (m_cleanerProgressBar) {
        m_cleanerProgressBar->setVisible(true);
        m_cleanerProgressBar->setValue(0);
    }
    if (m_cleanerFeedbackLabel) {
        m_cleanerFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 12px;");
        m_cleanerFeedbackLabel->setText("Сканирование мусора в фоновом потоке...");
    }

    std::thread([this]() {
        auto cats = SystemCleaner::scanCleanupCategories([this](int pct, const QString& st) {
            QMetaObject::invokeMethod(this, [this, pct, st]() {
                if (m_cleanerProgressBar) m_cleanerProgressBar->setValue(pct);
                if (m_cleanerFeedbackLabel) m_cleanerFeedbackLabel->setText(st);
            }, Qt::QueuedConnection);
        });

        QMetaObject::invokeMethod(this, [this, cats]() {
            m_cleanupCats = cats;
            QSet<QString> syncedSel;
            if (auto* orb = findChild<CleanupOrbWidget*>("cleanupOrbWidget")) {
                orb->setCategories(m_cleanupCats);
                orb->setSpinning(false);
                const QStringList ids = orb->selectedIds();
                syncedSel = QSet<QString>(ids.begin(), ids.end());
            }
            m_cleanupTable->setSortingEnabled(false);
            m_cleanupTable->blockSignals(true);
            m_cleanupTable->setRowCount(m_cleanupCats.size());
            qint64 totalBytes = 0;
            qint64 maxBytes = 1;
            for (const auto& cc : m_cleanupCats) {
                totalBytes += cc.bytesSize;
                if (cc.bytesSize > maxBytes) maxBytes = cc.bytesSize;
            }
            for (int i = 0; i < m_cleanupCats.size(); ++i) {
                const auto& c = m_cleanupCats[i];
                const bool isChecked = syncedSel.isEmpty() ? c.selectedByDefault : syncedSel.contains(c.id);
                auto* chk = new NumericSortItem();
                chk->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
                chk->setCheckState(isChecked ? Qt::Checked : Qt::Unchecked);
                chk->setData(Qt::UserRole, i);
                chk->setData(Qt::UserRole + 1, isChecked ? 1 : 0);

                auto* szItem = new NumericSortItem();
                szItem->setData(Qt::UserRole + 1, c.bytesSize);

                auto* szBar = new FluentAnimatedProgressBar(c.bytesSize > 500LL * 1024 * 1024 ? QColor("#FCE100") : QColor("#60CDFF"), m_cleanupTable);
                int pct = c.id == "dns_cache" ? 0 : qBound(0, static_cast<int>((c.bytesSize * 100) / maxBytes), 100);
                szBar->setValue(pct);
                szBar->setLabel(c.id == "dns_cache" ? "Сброс кэша" : SystemCleaner::formatBytes(c.bytesSize));

                m_cleanupTable->setItem(i, 0, chk);
                m_cleanupTable->setItem(i, 1, new NumericSortItem(c.title));
                m_cleanupTable->setItem(i, 2, szItem);
                m_cleanupTable->setCellWidget(i, 2, szBar);
                m_cleanupTable->setItem(i, 3, new NumericSortItem(c.description));
            }
            m_cleanupTable->blockSignals(false);
            m_cleanupTable->setSortingEnabled(true);
            refreshRecycleBinTray(true);

            m_cleanerBusy = false;
            if (m_boostBtn) { m_boostBtn->setEnabled(true); m_boostBtn->setSpinning(false); } if (auto* orb = findChild<CleanupOrbWidget*>("cleanupOrbWidget")) orb->setSpinning(false);
            if (m_runCleanBtn) m_runCleanBtn->setEnabled(true);
            if (m_rescanCleanBtn) m_rescanCleanBtn->setEnabled(true);
            if (m_cleanerProgressBar) m_cleanerProgressBar->setVisible(false);
            if (m_cleanerFeedbackLabel) {
                m_cleanerFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 12px;");
                m_cleanerFeedbackLabel->setText(QString("Найдено всего: %1 (%2 категорий). Можно сортировать по столбцу «Размер».")
                    .arg(SystemCleaner::formatBytes(totalBytes)).arg(m_cleanupCats.size()));
            }
        }, Qt::QueuedConnection);
    }).detach();
}

void MainWindow::runCleanerExecAsync() {
    if (m_cleanerBusy || !m_cleanupTable || m_cleanupCats.isEmpty()) return;
    QVector<bool> flags(m_cleanupCats.size(), false);
    for (int r = 0; r < m_cleanupTable->rowCount(); ++r) {
        QTableWidgetItem* it = m_cleanupTable->item(r, 0);
        if (!it) continue;
        int idx = it->data(Qt::UserRole).toInt();
        if (idx >= 0 && idx < flags.size()) {
            flags[idx] = (it->checkState() == Qt::Checked);
        }
    }
    QVector<CleanupCategory> snapshot = m_cleanupCats;

    m_cleanerBusy = true;
    if (m_boostBtn) { m_boostBtn->setEnabled(false); m_boostBtn->setSpinning(true); } if (auto* orb = findChild<CleanupOrbWidget*>("cleanupOrbWidget")) orb->setSpinning(true);
    if (m_runCleanBtn) m_runCleanBtn->setEnabled(false);
    if (m_rescanCleanBtn) m_rescanCleanBtn->setEnabled(false);
    if (m_cleanerProgressBar) {
        m_cleanerProgressBar->setVisible(true);
        m_cleanerProgressBar->setValue(0);
    }

    std::thread([this, snapshot, flags]() {
        qint64 freed = SystemCleaner::runCleanup(snapshot, flags, [this](int pct, const QString& st) {
            QMetaObject::invokeMethod(this, [this, pct, st]() {
                if (m_cleanerProgressBar) m_cleanerProgressBar->setValue(pct);
                if (m_cleanerFeedbackLabel) m_cleanerFeedbackLabel->setText(st);
            }, Qt::QueuedConnection);
        });

        QMetaObject::invokeMethod(this, [this, freed]() {
            m_cleanerBusy = false;
            if (m_boostBtn) { m_boostBtn->setEnabled(true); m_boostBtn->setSpinning(false); } if (auto* orb = findChild<CleanupOrbWidget*>("cleanupOrbWidget")) orb->setSpinning(false);
            if (m_runCleanBtn) m_runCleanBtn->setEnabled(true);
            if (m_rescanCleanBtn) m_rescanCleanBtn->setEnabled(true);
            if (m_cleanerProgressBar) m_cleanerProgressBar->setVisible(false);
            if (m_cleanerFeedbackLabel) {
                m_cleanerFeedbackLabel->setStyleSheet("color: #6CCB5F; font-size: 12.5px; font-weight: 600;");
                m_cleanerFeedbackLabel->setText(QString("Очистка завершена! Освобождено: %1").arg(SystemCleaner::formatBytes(freed)));
            }
            m_cleanupCats.clear();
            refreshRecycleBinTray(true);
            refreshCleanerAndRam(true);
        }, Qt::QueuedConnection);
    }).detach();
}

void MainWindow::runPcBoostAsync() {
    if (m_cleanerBusy) return;

    // Собираем выбранные категории из таблицы/орбиты — «Глубокая очистка» чистит И выбранные категории (включая Корзину), И ОЗУ!
    QVector<CleanupCategory> snapshot = m_cleanupCats;
    QVector<bool> flags;
    if (!snapshot.isEmpty() && m_cleanupTable) {
        flags.fill(false, snapshot.size());
        for (int r = 0; r < m_cleanupTable->rowCount(); ++r) {
            QTableWidgetItem* it = m_cleanupTable->item(r, 0);
            if (!it) continue;
            int idx = it->data(Qt::UserRole).toInt();
            if (idx >= 0 && idx < flags.size()) {
                flags[idx] = (it->checkState() == Qt::Checked);
            }
        }
    }

    m_cleanerBusy = true;
    if (m_boostBtn) { m_boostBtn->setEnabled(false); m_boostBtn->setSpinning(true); } if (auto* orb = findChild<CleanupOrbWidget*>("cleanupOrbWidget")) orb->setSpinning(true);
    if (m_runCleanBtn) m_runCleanBtn->setEnabled(false);
    if (m_rescanCleanBtn) m_rescanCleanBtn->setEnabled(false);
    if (m_cleanerProgressBar) {
        m_cleanerProgressBar->setVisible(true);
        m_cleanerProgressBar->setValue(5);
    }

    std::thread([this, snapshot, flags]() mutable {
        auto reportProgress = [this](int pct, const QString& st) {
            QMetaObject::invokeMethod(this, [this, pct, st]() {
                if (m_cleanerProgressBar) m_cleanerProgressBar->setValue(pct);
                if (m_cleanerFeedbackLabel) {
                    m_cleanerFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 12px;");
                    m_cleanerFeedbackLabel->setText(st);
                }
            }, Qt::QueuedConnection);
        };

        // Если категории ещё не просканированы — просканируем по умолчанию
        if (snapshot.isEmpty()) {
            reportProgress(5, "Сканирование категорий перед глубокой очисткой...");
            snapshot = SystemCleaner::scanCleanupCategories();
            flags.resize(snapshot.size());
            for (int i = 0; i < snapshot.size(); ++i) flags[i] = snapshot[i].selectedByDefault;
        }

        // 1. Реальная очистка всех отмеченных категорий (Корзина, TEMP, кэши, логи и т.д.)
        int lockedFiles = 0;
        qint64 lockedBytes = 0;
        qint64 diskFreed = SystemCleaner::runCleanup(snapshot, flags, [&](int pct, const QString& st) {
            reportProgress(qBound(5, (pct * 55) / 100, 60), st);
        }, &lockedFiles, &lockedBytes);

        // 2. Глубокая очистка ОЗУ (Working Sets + Standby/Modified List) + DNS
        MemoryStatusSnapshot ramBefore = SystemCleaner::getMemorySnapshot();
        int trimmedCount = 0;
        int ntOk = SystemCleaner::purgeStandbyAndWorkingSets(true, &trimmedCount, [&](int pct, const QString& st) {
            reportProgress(qBound(60, 60 + (pct * 38) / 100, 98), st);
        });
        SystemCleaner::flushDnsCache();
        MemoryStatusSnapshot ramAfter = SystemCleaner::getMemorySnapshot();
        double freedRamGb = qMax(0.0, ramAfter.freeGb - ramBefore.freeGb);

        QString report = QString("Глубокая очистка завершена! Диск: -%1  •  ОЗУ: %2% → %3% (освобождено %4 ГБ, процессов: %5%6)")
            .arg(SystemCleaner::formatBytes(diskFreed))
            .arg(ramBefore.usagePercent)
            .arg(ramAfter.usagePercent)
            .arg(freedRamGb, 0, 'f', 2)
            .arg(trimmedCount)
            .arg(ntOk > 0 ? QString(", Standby: %1/4").arg(ntOk) : QString());
        if (lockedFiles > 0) {
            report += QString("  •  Занято программами: %1 ф. (%2 — удалятся при перезагрузке)")
                          .arg(lockedFiles).arg(SystemCleaner::formatBytes(lockedBytes));
        }

        QMetaObject::invokeMethod(this, [this, report]() {
            m_cleanerBusy = false;
            if (m_boostBtn) { m_boostBtn->setEnabled(true); m_boostBtn->setSpinning(false); } if (auto* orb = findChild<CleanupOrbWidget*>("cleanupOrbWidget")) orb->setSpinning(false);
            if (m_runCleanBtn) m_runCleanBtn->setEnabled(true);
            if (m_rescanCleanBtn) m_rescanCleanBtn->setEnabled(true);
            if (m_cleanerProgressBar) m_cleanerProgressBar->setVisible(false);
            if (m_cleanerFeedbackLabel) {
                m_cleanerFeedbackLabel->setStyleSheet("color: #6CCB5F; font-size: 12.5px; font-weight: 600;");
                m_cleanerFeedbackLabel->setText(report);
            }
            m_cleanupCats.clear();
            refreshRecycleBinTray(true);
            refreshCleanerAndRam(true);
        }, Qt::QueuedConnection);
    }).detach();
}

QWidget* MainWindow::createProcessesTab() {
    auto* outerPage = new QWidget(this);
    outerPage->setStyleSheet("background: transparent;");
    auto* outerLayout = new QVBoxLayout(outerPage);
    outerLayout->setContentsMargins(0, 2, 0, 0);
    outerLayout->setSpacing(6);

    auto* tmTabs = new QTabWidget(outerPage);
    tmTabs->setStyleSheet(
        "QTabWidget::pane { border: 1px solid rgba(255,255,255,0.10); border-radius: 10px; background: rgba(20,22,28,0.62); top: -1px; padding: 8px; }"
        "QTabBar::tab { background: rgba(255,255,255,0.06); color: rgba(255,255,255,0.78); padding: 7px 16px; border-top-left-radius: 8px; border-top-right-radius: 8px; margin-right: 4px; font-weight: 600; font-size: 12px; }"
        "QTabBar::tab:selected { background: rgba(96,205,255,0.22); color: #FFFFFF; border: 1px solid rgba(96,205,255,0.45); border-bottom: none; }"
        "QTabBar::tab:hover:!selected { background: rgba(255,255,255,0.11); color: #FFFFFF; }"
    );

    // Вкладка 1: Производительность (в точном стиле Диспетчера задач Windows 11)
    m_win11PerfWidget = new Win11PerformanceWidget(tmTabs);
    tmTabs->addTab(m_win11PerfWidget, "📊 Производительность");

    // Вкладка 2: Процессы (таблица всех процессов + анализ безопасности)
    auto* page = new QWidget(tmTabs);
    page->setStyleSheet("background: transparent;");
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 4, 0, 0);
    layout->setSpacing(8);

    // Верхняя панель мониторинга: живые плавные графики-волны CPU / ОЗУ / Видеопамять (VRAM)
    auto* dashCard = new QFrame(page);
    dashCard->setStyleSheet("QFrame { background-color: rgba(255,255,255,0.035); border: 1px solid rgba(255,255,255,0.10); border-radius: 12px; }");
    auto* dashOuter = new QVBoxLayout(dashCard);
    dashOuter->setContentsMargins(10, 8, 10, 8);
    dashOuter->setSpacing(6);

    auto* wavesRow = new QHBoxLayout();
    wavesRow->setSpacing(10);
    m_procCpuWave = new ResourceWaveGraphWidget("ЦП (CPU)", QColor("#60CDFF"), 56, dashCard);
    m_procRamWave = new ResourceWaveGraphWidget("Память (ОЗУ)", QColor("#B4A0FF"), 56, dashCard);
    m_procVramWave = new ResourceWaveGraphWidget("Видеопамять (VRAM)", QColor("#6CCB5F"), 56, dashCard);
    wavesRow->addWidget(m_procCpuWave, 1);
    wavesRow->addWidget(m_procRamWave, 1);
    wavesRow->addWidget(m_procVramWave, 1);
    dashOuter->addLayout(wavesRow);

    m_procSummaryLabel = new QLabel("Процессы: —", dashCard);
    m_procSummaryLabel->setStyleSheet("color: rgba(255,255,255,0.85); font-size: 11.5px; font-weight: 600; border: none; background: transparent; padding-left: 4px;");
    dashOuter->addWidget(m_procSummaryLabel);
    layout->addWidget(dashCard);

    // Фильтр и действия
    auto* bar = new QHBoxLayout();
    bar->setSpacing(8);

    m_procSearchEdit = new QLineEdit(page);
    m_procSearchEdit->setPlaceholderText("Поиск процесса по имени, PID или пути...");
    m_procSearchEdit->setClearButtonEnabled(true);
    m_procSearchEdit->setStyleSheet("QLineEdit { background-color: rgba(255,255,255,0.06); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.14); border-radius: 6px; padding: 5px 10px; font-size: 12px; }");

    m_procPauseCheck = new QCheckBox("Пауза", page);
    m_procPauseCheck->setStyleSheet("color: rgba(255,255,255,0.85); font-size: 12px;");

    auto* refreshBtn = new PillExpandButton(makeFluentGlyphIcon("\uE72C", QColor("#60CDFF")), "Обновить", QColor("#60CDFF"), page);
    refreshBtn->setCompactHeight(34);

    auto* trimBtn = new PillExpandButton(makeFluentGlyphIcon("\uE74C", QColor("#6CCB5F")), "Сбросить ОЗУ", QColor("#6CCB5F"), page);
    trimBtn->setCompactHeight(34);

    auto* openDirBtn = new PillExpandButton(makeFluentGlyphIcon("\uE8B7", QColor("#FCE100")), "Папка файла", QColor("#FCE100"), page);
    openDirBtn->setCompactHeight(34);

    auto* prioCombo = new QComboBox(page);
    prioCombo->addItems({"Приоритет...", "Низкий", "Ниже среднего", "Обычный", "Выше среднего", "Высокий"});
    prioCombo->setStyleSheet("QComboBox { background-color: rgba(255,255,255,0.08); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.16); border-radius: 6px; padding: 5px 8px; font-size: 12px; }");

    auto* killBtn = new PillExpandButton(makeFluentGlyphIcon("\uE711", QColor("#FF99A4")), "Завершить процесс", QColor("#FF6E7D"), page);
    killBtn->setCompactHeight(34);

    auto* analyzeProcBtn = new PillExpandButton(makeFluentGlyphIcon("\uE721", QColor("#E2D9FF")), "Анализ процессов", QColor("#B4A0FF"), page);
    analyzeProcBtn->setCompactHeight(34);
    analyzeProcBtn->setToolTip("Умный анализ запущенных процессов: системные, ресурсоёмкие и подозрительные пути");

    bar->addWidget(m_procSearchEdit, 1);
    bar->addWidget(m_procPauseCheck);
    bar->addWidget(analyzeProcBtn);
    bar->addWidget(refreshBtn);
    bar->addWidget(trimBtn);
    bar->addWidget(openDirBtn);
    bar->addWidget(prioCombo);
    bar->addWidget(killBtn);
    layout->addLayout(bar);

    m_processTable = new QTableWidget(page);
    m_processTable->setColumnCount(8);
    m_processTable->setHorizontalHeaderLabels({"Процесс", "PID", "CPU %", "ОЗУ (МБ)", "Статус / Безопасность", "Потоки", "Приоритет", "Путь к файлу"});
    m_processTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_processTable->horizontalHeader()->setStretchLastSection(true);
    m_processTable->setColumnWidth(0, 195);
    m_processTable->setColumnWidth(1, 64);
    m_processTable->setColumnWidth(2, 72);
    m_processTable->setColumnWidth(3, 92);
    m_processTable->setColumnWidth(4, 130);
    m_processTable->setColumnWidth(5, 62);
    m_processTable->setColumnWidth(6, 102);
    m_processTable->setColumnWidth(7, 290);

    connect(analyzeProcBtn, &QAbstractButton::clicked, this, [this]() {
        int sysCnt = 0, normCnt = 0, heavyCnt = 0, suspCnt = 0;
        QStringList suspList;
        QStringList heavyList;
        for (const auto& p : m_processes) {
            auto r = ProcessManager::analyzeProcess(p);
            if (r.level == ProcessSafetyLevel::SystemSafe) ++sysCnt;
            else if (r.level == ProcessSafetyLevel::Suspicious) {
                ++suspCnt;
                if (suspList.size() < 8) suspList << QString("• %1 (PID %2) — %3").arg(p.name).arg(p.pid).arg(r.reasonRu);
            } else if (r.level == ProcessSafetyLevel::HighLoadOrIdle) {
                ++heavyCnt;
                if (heavyList.size() < 6) heavyList << QString("• %1 (PID %2) — %3").arg(p.name).arg(p.pid).arg(r.reasonRu);
            } else ++normCnt;
        }
        QString body = QString("Всего процессов: %1\n\n"
                               "🟢 Системные / проверенные: %2\n"
                               "🔵 Обычные приложения: %3\n"
                               "🟡 Высокая нагрузка: %4\n"
                               "🔴 Подозрительные (проверить): %5")
            .arg(m_processes.size()).arg(sysCnt).arg(normCnt).arg(heavyCnt).arg(suspCnt);
        if (!suspList.isEmpty()) body += "\n\nТребуют проверки:\n" + suspList.join("\n");
        if (!heavyList.isEmpty()) body += "\n\nНаибольшая нагрузка:\n" + heavyList.join("\n");
        QMessageBox::information(this, "Умный анализ процессов", body);
    });
    m_processTable->verticalHeader()->setVisible(false);
    m_processTable->verticalHeader()->setDefaultSectionSize(m_compactView ? 24 : 30);
    m_processTable->setIconSize(QSize(18, 18));
    m_processTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_processTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_processTable->setSortingEnabled(true);
    m_processTable->setStyleSheet(
        "QTableWidget { background-color: rgba(255,255,255,0.045); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.12); border-radius: 8px; font-size: 12px; }"
        "QTableWidget::item:selected { background-color: rgba(96,205,255,0.22); }"
    );
    layout->addWidget(m_processTable, 1);

    m_procFeedbackLabel = new QLabel("Обновляется каждые 1.5 сек, когда открыта эта вкладка. Нажмите на заголовок столбца для сортировки.", page);
    m_procFeedbackLabel->setStyleSheet("color: rgba(255,255,255,0.70); font-size: 12px;");
    layout->addWidget(m_procFeedbackLabel);

    auto selectedPid = [this]() -> quint32 {
        int r = m_processTable->currentRow();
        if (r < 0) return 0;
        QTableWidgetItem* it = m_processTable->item(r, 1);
        return it ? it->data(Qt::UserRole + 1).toUInt() : 0;
    };

    connect(refreshBtn, &QAbstractButton::clicked, this, [this]() { refreshProcessesTable(); });
    connect(m_procSearchEdit, &QLineEdit::textChanged, this, [this]() { refreshProcessesTable(); });

    connect(trimBtn, &QAbstractButton::clicked, this, [this, selectedPid]() {
        quint32 pid = selectedPid();
        if (!pid) return;
        QString err;
        if (ProcessManager::trimProcessMemory(pid, &err)) {
            m_procFeedbackLabel->setStyleSheet("color: #6CCB5F; font-size: 12px;");
            m_procFeedbackLabel->setText(QString("ОЗУ процесса PID %1 сжато.").arg(pid));
            refreshProcessesTable();
        } else {
            m_procFeedbackLabel->setStyleSheet("color: #FF99A4; font-size: 12px;");
            m_procFeedbackLabel->setText(err);
        }
    });

    connect(openDirBtn, &QAbstractButton::clicked, this, [this]() {
        int r = m_processTable->currentRow();
        if (r < 0) return;
        QTableWidgetItem* pIt = m_processTable->item(r, 7);
        if (pIt) ProcessManager::openFileLocation(pIt->text());
    });

    connect(prioCombo, &QComboBox::currentIndexChanged, this, [this, prioCombo, selectedPid](int idx) {
        if (idx <= 0) return;
        quint32 pid = selectedPid();
        if (pid) {
            QString err;
            if (ProcessManager::setProcessPriority(pid, idx - 1, &err)) {
                m_procFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 12px;");
                m_procFeedbackLabel->setText(QString("Приоритет PID %1 изменён на «%2».").arg(pid).arg(prioCombo->currentText()));
                refreshProcessesTable();
            } else {
                m_procFeedbackLabel->setStyleSheet("color: #FF99A4; font-size: 12px;");
                m_procFeedbackLabel->setText(err);
            }
        }
        prioCombo->blockSignals(true);
        prioCombo->setCurrentIndex(0);
        prioCombo->blockSignals(false);
    });

    connect(killBtn, &QAbstractButton::clicked, this, [this, selectedPid]() {
        int r = m_processTable->currentRow();
        quint32 pid = selectedPid();
        if (r < 0 || !pid) return;
        QString name = m_processTable->item(r, 0) ? m_processTable->item(r, 0)->text() : QString::number(pid);
        if (QMessageBox::question(this, "Завершить процесс",
                QString("Завершить процесс «%1» (PID %2)?\nНесохранённые данные могут быть потеряны.").arg(name).arg(pid)) == QMessageBox::Yes) {
            QString err;
            if (ProcessManager::terminateProcess(pid, &err)) {
                m_procFeedbackLabel->setStyleSheet("color: #FCE100; font-size: 12px;");
                m_procFeedbackLabel->setText(QString("Процесс «%1» завершён.").arg(name));
                refreshProcessesTable();
            } else {
                m_procFeedbackLabel->setStyleSheet("color: #FF99A4; font-size: 12px;");
                m_procFeedbackLabel->setText(err);
            }
        }
    });

    m_processTable->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_processTable, &QTableWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QTableWidgetItem* clicked = m_processTable->itemAt(pos);
        if (!clicked) return;
        int row = clicked->row();
        m_processTable->selectRow(row);
        auto* nameIt = m_processTable->item(row, 0);
        auto* pidIt = m_processTable->item(row, 1);
        auto* pathIt = m_processTable->item(row, 7);
        if (!pidIt) return;
        quint32 pid = pidIt->data(Qt::UserRole + 1).toUInt();
        QString procName = nameIt ? nameIt->text() : QString::number(pid);
        QString exePath = pathIt ? pathIt->text() : QString();

        QMenu menu(this);
        menu.setStyleSheet("QMenu{background:#1B2230;color:#FFFFFF;border:1px solid rgba(96,205,255,0.35);border-radius:8px;padding:4px;}QMenu::item{padding:6px 18px;border-radius:5px;}QMenu::item:selected{background:rgba(96,205,255,0.22);}");
        QAction* actKill = menu.addAction("Завершить процесс");
        QAction* actTrim = menu.addAction("Сбросить ОЗУ (сжать память)");
        QAction* actDir = menu.addAction("Открыть папку файла");
        actDir->setEnabled(!exePath.isEmpty());
        QMenu* prioMenu = menu.addMenu("Приоритет");
        const QStringList pNames{"Низкий", "Ниже среднего", "Обычный", "Выше среднего", "Высокий"};
        QVector<QAction*> pActs;
        for (int i = 0; i < pNames.size(); ++i) pActs.append(prioMenu->addAction(pNames[i]));
        menu.addSeparator();
        QAction* actCopyName = menu.addAction("Копировать имя процесса");
        QAction* actCopyPath = menu.addAction("Копировать путь");
        actCopyPath->setEnabled(!exePath.isEmpty());
        QAction* actGoogle = menu.addAction("Найти в интернете (Google)");
        QAction* actAgent = menu.addAction("Объяснить с Stereo Agent");

        QAction* chosen = menu.exec(m_processTable->viewport()->mapToGlobal(pos));
        if (!chosen) return;
        if (chosen == actKill) {
            if (QMessageBox::question(this, "Завершить процесс",
                    QString("Завершить «%1» (PID %2)?").arg(procName).arg(pid)) == QMessageBox::Yes) {
                QString err;
                if (ProcessManager::terminateProcess(pid, &err)) refreshProcessesTable();
                else if (m_procFeedbackLabel) m_procFeedbackLabel->setText(err);
            }
        } else if (chosen == actTrim) {
            QString err;
            if (ProcessManager::trimProcessMemory(pid, &err)) refreshProcessesTable();
            else if (m_procFeedbackLabel) m_procFeedbackLabel->setText(err);
        } else if (chosen == actDir) {
            ProcessManager::openFileLocation(exePath);
        } else if (chosen == actCopyName) {
            QApplication::clipboard()->setText(procName);
        } else if (chosen == actCopyPath) {
            QApplication::clipboard()->setText(exePath);
        } else if (chosen == actGoogle) {
            QDesktopServices::openUrl(QUrl("https://www.google.com/search?q=" + QUrl::toPercentEncoding(procName + " windows process")));
        } else if (chosen == actAgent) {
            switchTab(11);
            if (m_aiPromptEdit) m_aiPromptEdit->setText("Объясни процесс " + procName + " — можно ли его закрыть?");
        } else {
            for (int i = 0; i < pActs.size(); ++i) {
                if (chosen == pActs[i]) {
                    QString err;
                    if (ProcessManager::setProcessPriority(pid, i, &err)) refreshProcessesTable();
                    break;
                }
            }
        }
    });

    m_procTimer = new QTimer(this);
    m_procTimer->setInterval(1500);
    connect(m_procTimer, &QTimer::timeout, this, [this]() {
        if (!m_procPauseCheck || !m_procPauseCheck->isChecked()) {
            refreshProcessesTable();
        }
    });

    tmTabs->addTab(page, "⚙ Процессы");
    outerLayout->addWidget(tmTabs, 1);
    return outerPage;
}

void MainWindow::refreshProcessesTable() {
    if (!m_processTable) return;
    quint32 prevSelectedPid = 0;
    if (m_processTable->currentRow() >= 0) {
        if (QTableWidgetItem* it = m_processTable->item(m_processTable->currentRow(), 1)) {
            prevSelectedPid = it->data(Qt::UserRole + 1).toUInt();
        }
    }

    SystemLoadSnapshot load;
    m_processes = ProcessManager::sampleProcesses(&load);

    if (m_procCpuWave) {
        m_procCpuWave->pushSample(load.cpuPercent, QString("%1 • Процессов: %2").arg(load.cpuName.left(28)).arg(load.processCount));
    }
    if (m_procRamWave) {
        m_procRamWave->pushSample(load.ramPercent, QString("ОЗУ: %1 / %2 ГБ").arg(load.ramUsedGb, 0, 'f', 1).arg(load.ramTotalGb, 0, 'f', 1));
    }
    if (m_procVramWave) {
        QString vDet = load.vramTotalGb > 0.0
            ? QString("%1 • %2 / %3 ГБ").arg(load.gpuName.left(26)).arg(load.vramUsedGb, 0, 'f', 1).arg(load.vramTotalGb, 0, 'f', 1)
            : QString("%1").arg(load.gpuName.left(34));
        m_procVramWave->pushSample(load.vramPercent, vDet);
    }
    if (m_procSummaryLabel) {
        int suspCnt = 0;
        for (const auto& pp : m_processes) {
            if (ProcessManager::analyzeProcess(pp).level == ProcessSafetyLevel::Suspicious) ++suspCnt;
        }
        m_procSummaryLabel->setText(QString("ЦП: " + load.cpuName.left(36) + " %1%   •   ОЗУ: %2% (%3/%4 ГБ)   •   GPU: " + load.gpuName.left(30) + " VRAM %5%   •   Процессов: %6   •   %7")
            .arg(load.cpuPercent, 0, 'f', 1)
            .arg(load.ramPercent)
            .arg(load.ramUsedGb, 0, 'f', 1)
            .arg(load.ramTotalGb, 0, 'f', 1)
            .arg(load.vramPercent)
            .arg(load.processCount)
            .arg(suspCnt > 0 ? QString("🔴 Проверить: %1").arg(suspCnt) : QString("🟢 Подозрительных: 0")));
    }

    QString query = m_procSearchEdit ? m_procSearchEdit->text().trimmed() : QString();
    int sortCol = m_processTable->horizontalHeader()->sortIndicatorSection();
    Qt::SortOrder sortOrder = m_processTable->horizontalHeader()->sortIndicatorOrder();

    m_processTable->setSortingEnabled(false);
    m_processTable->setRowCount(0);
    int restoreRow = -1;

    for (const auto& p : m_processes) {
        if (!query.isEmpty()) {
            bool match = p.name.contains(query, Qt::CaseInsensitive) ||
                         p.exePath.contains(query, Qt::CaseInsensitive) ||
                         QString::number(p.pid).contains(query);
            if (!match) continue;
        }
        int row = m_processTable->rowCount();
        m_processTable->insertRow(row);
        if (p.pid == prevSelectedPid) restoreRow = row;

        auto* nameItem = new NumericSortItem(ProcessManager::iconForProcess(p), p.name);
        auto* pidItem = new NumericSortItem(QString::number(p.pid));
        pidItem->setData(Qt::UserRole + 1, static_cast<double>(p.pid));

        auto* cpuItem = new NumericSortItem(QString("%1%").arg(p.cpuPercent, 0, 'f', 1));
        cpuItem->setData(Qt::UserRole + 1, p.cpuPercent);
        if (p.cpuPercent >= 25.0) cpuItem->setForeground(QColor("#FF99A4"));
        else if (p.cpuPercent >= 10.0) cpuItem->setForeground(QColor("#FCE100"));

        double ramMb = static_cast<double>(p.workingSetBytes) / (1024.0 * 1024.0);
        auto* ramItem = new NumericSortItem(QString("%1 МБ").arg(ramMb, 0, 'f', 1));
        ramItem->setData(Qt::UserRole + 1, ramMb);
        if (ramMb >= 1024.0) ramItem->setForeground(QColor("#FF99A4"));
        else if (ramMb >= 400.0) ramItem->setForeground(QColor("#FCE100"));

        auto sr = ProcessManager::analyzeProcess(p);
        auto* safeItem = new NumericSortItem(sr.badgeText);
        safeItem->setToolTip(sr.reasonRu);
        if (sr.level == ProcessSafetyLevel::Suspicious) safeItem->setForeground(QColor("#FF7A88"));
        else if (sr.level == ProcessSafetyLevel::HighLoadOrIdle) safeItem->setForeground(QColor("#FCE100"));
        else if (sr.level == ProcessSafetyLevel::SystemSafe) safeItem->setForeground(QColor("#6CCB5F"));
        else safeItem->setForeground(QColor("#7AD6FF"));

        auto* thrItem = new NumericSortItem(QString::number(p.threads));
        thrItem->setData(Qt::UserRole + 1, static_cast<double>(p.threads));

        auto* prioItem = new NumericSortItem(p.priorityLabel);
        auto* pathItem = new NumericSortItem(p.exePath);
        pathItem->setForeground(QColor(255, 255, 255, 165));

        m_processTable->setItem(row, 0, nameItem);
        m_processTable->setItem(row, 1, pidItem);
        m_processTable->setItem(row, 2, cpuItem);
        QColor pBarCol = p.cpuPercent >= 25.0 ? QColor("#FF8A96") : (p.cpuPercent >= 8.0 ? QColor("#FCE100") : QColor("#60CDFF"));
        auto* pCpuBar = new FluentAnimatedProgressBar(pBarCol, m_processTable);
        pCpuBar->setValue(qBound(0, static_cast<int>(qRound(p.cpuPercent)), 100));
        pCpuBar->setLabel(QString("%1%").arg(p.cpuPercent, 0, 'f', 1));
        m_processTable->setCellWidget(row, 2, pCpuBar);
        m_processTable->setItem(row, 3, ramItem);
        m_processTable->setItem(row, 4, safeItem);
        m_processTable->setItem(row, 5, thrItem);
        m_processTable->setItem(row, 6, prioItem);
        m_processTable->setItem(row, 7, pathItem);
    }

    m_processTable->setSortingEnabled(true);
    m_processTable->sortItems(sortCol >= 0 ? sortCol : 3, sortCol >= 0 ? sortOrder : Qt::DescendingOrder);
    if (restoreRow >= 0 && prevSelectedPid != 0) {
        for (int r = 0; r < m_processTable->rowCount(); ++r) {
            if (QTableWidgetItem* it = m_processTable->item(r, 1)) {
                if (it->data(Qt::UserRole + 1).toUInt() == prevSelectedPid) {
                    m_processTable->selectRow(r);
                    break;
                }
            }
        }
    }
}

void MainWindow::openAddCustomTweakDialog() {
    QDialog dlg(this);
    dlg.setWindowTitle("Добавить пользовательский твик реестра");
    dlg.setMinimumWidth(460);
    dlg.setStyleSheet("QDialog { background-color: #1B2028; color: #FFFFFF; } QLabel { color: #FFFFFF; font-size: 12px; } QLineEdit, QComboBox { background-color: rgba(255,255,255,0.08); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.18); border-radius: 5px; padding: 5px 8px; }");

    auto* form = new QFormLayout(&dlg);
    auto* titleEdit = new QLineEdit(&dlg);
    titleEdit->setPlaceholderText("Например: Отключить Bing в поиске");
    auto* catEdit = new QLineEdit("Пользовательские", &dlg);
    auto* descEdit = new QLineEdit(&dlg);
    auto* hiveCombo = new QComboBox(&dlg);
    hiveCombo->addItems({"HKCU", "HKLM"});
    auto* pathEdit = new QLineEdit(&dlg);
    pathEdit->setPlaceholderText("Software\\Policies\\Microsoft\\Windows\\Explorer");
    auto* valNameEdit = new QLineEdit(&dlg);
    valNameEdit->setPlaceholderText("DisableSearchBoxSuggestions");
    auto* typeCombo = new QComboBox(&dlg);
    typeCombo->addItems({"DWORD", "SZ"});
    auto* onEdit = new QLineEdit("1", &dlg);
    auto* offEdit = new QLineEdit("0", &dlg);

    form->addRow("Название:", titleEdit);
    form->addRow("Категория:", catEdit);
    form->addRow("Описание:", descEdit);
    form->addRow("Раздел реестра:", hiveCombo);
    form->addRow("Путь ключа:", pathEdit);
    form->addRow("Имя параметра:", valNameEdit);
    form->addRow("Тип значения:", typeCombo);
    form->addRow("Значение (ВКЛ):", onEdit);
    form->addRow("Значение (ВЫКЛ):", offEdit);

    auto* btns = new QHBoxLayout();
    auto* saveBtn = new QPushButton("Добавить", &dlg);
    saveBtn->setStyleSheet("QPushButton { background-color: #60CDFF; color: #001F2A; border: none; border-radius: 6px; padding: 6px 16px; font-weight: 700; }");
    auto* cancelBtn = new QPushButton("Отмена", &dlg);
    cancelBtn->setStyleSheet("QPushButton { background-color: rgba(255,255,255,0.09); color: #FFFFFF; border-radius: 6px; padding: 6px 14px; }");
    btns->addStretch();
    btns->addWidget(cancelBtn);
    btns->addWidget(saveBtn);
    form->addRow(btns);

    connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(saveBtn, &QPushButton::clicked, &dlg, [&]() {
        SystemTweakItem item;
        item.title = titleEdit->text().trimmed();
        item.category = catEdit->text().trimmed();
        item.description = descEdit->text().trimmed();
        item.regHive = hiveCombo->currentText();
        item.regPath = pathEdit->text().trimmed();
        item.regValueName = valNameEdit->text().trimmed();
        item.regType = typeCombo->currentText();
        item.enabledVal = onEdit->text();
        item.disabledVal = offEdit->text();
        QString err;
        if (!SystemTweaks::addCustomTweak(item, &err)) {
            QMessageBox::warning(&dlg, "Ошибка", err);
            return;
        }
        dlg.accept();
    });

    if (dlg.exec() == QDialog::Accepted) {
        reloadSystemTweaksList();
        if (m_sysFeedbackLabel) {
            m_sysFeedbackLabel->setStyleSheet("color: #6CCB5F; font-size: 12px;");
            m_sysFeedbackLabel->setText("Пользовательский твик добавлен.");
        }
    }
}

void MainWindow::openAddCustomModDialog() {
    QDialog dlg(this);
    dlg.setWindowTitle("Добавить / импортировать мод Windhawk");
    dlg.setMinimumWidth(480);
    dlg.setStyleSheet("QDialog { background-color: #1B2028; color: #FFFFFF; } QLabel { color: #FFFFFF; font-size: 12px; } QLineEdit, QComboBox { background-color: rgba(255,255,255,0.08); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.18); border-radius: 5px; padding: 5px 8px; }");

    auto* form = new QFormLayout(&dlg);
    auto* importBtn = new QPushButton("Импортировать метаданные из файла мода (.txt / .wh.cpp)...", &dlg);
    importBtn->setStyleSheet("QPushButton { background-color: rgba(180,160,255,0.18); color: #B4A0FF; border: 1px solid rgba(180,160,255,0.40); border-radius: 6px; padding: 6px 12px; font-weight: 600; }");
    form->addRow(importBtn);

    auto* idEdit = new QLineEdit(&dlg);
    idEdit->setPlaceholderText("например: accent-hl-color");
    auto* titleEdit = new QLineEdit(&dlg);
    titleEdit->setPlaceholderText("Название в каталоге");
    auto* catCombo = new QComboBox(&dlg);
    QStringList cats = WindhawkBridge::categories();
    cats.removeAll("Все категории");
    catCombo->addItems(cats);
    auto* procEdit = new QLineEdit("explorer.exe", &dlg);
    auto* descEdit = new QLineEdit(&dlg);

    form->addRow("ID мода Windhawk:", idEdit);
    form->addRow("Название:", titleEdit);
    form->addRow("Категория:", catCombo);
    form->addRow("Целевой процесс:", procEdit);
    form->addRow("Описание:", descEdit);

    auto* btns = new QHBoxLayout();
    auto* saveBtn = new QPushButton("Добавить мод", &dlg);
    saveBtn->setStyleSheet("QPushButton { background-color: #60CDFF; color: #001F2A; border: none; border-radius: 6px; padding: 6px 16px; font-weight: 700; }");
    auto* cancelBtn = new QPushButton("Отмена", &dlg);
    cancelBtn->setStyleSheet("QPushButton { background-color: rgba(255,255,255,0.09); color: #FFFFFF; border-radius: 6px; padding: 6px 14px; }");
    btns->addStretch();
    btns->addWidget(cancelBtn);
    btns->addWidget(saveBtn);
    form->addRow(btns);

    connect(importBtn, &QPushButton::clicked, &dlg, [&]() {
        QString file = QFileDialog::getOpenFileName(&dlg, "Выберите файл мода Windhawk", QString(), "Windhawk Mods (*.txt *.wh.cpp *.cpp);;Все файлы (*.*)");
        if (file.isEmpty()) return;
        SystemModItem imported;
        QString err;
        if (!WindhawkBridge::importModFromFile(file, &imported, &err)) {
            QMessageBox::warning(&dlg, "Ошибка импорта", err);
            return;
        }
        dlg.accept();
    });

    connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(saveBtn, &QPushButton::clicked, &dlg, [&]() {
        SystemModItem cm;
        cm.id = idEdit->text().trimmed();
        cm.windhawkModId = cm.id;
        cm.title = titleEdit->text().trimmed();
        cm.category = catCombo->currentText();
        cm.targetProcess = procEdit->text().trimmed();
        cm.description = descEdit->text().trimmed();
        QString err;
        if (!WindhawkBridge::addCustomMod(cm, &err)) {
            QMessageBox::warning(&dlg, "Ошибка", err);
            return;
        }
        dlg.accept();
    });

    if (dlg.exec() == QDialog::Accepted) {
        reloadModsTable();
        if (m_modsFeedbackLabel) {
            m_modsFeedbackLabel->setStyleSheet("color: #6CCB5F; font-size: 12px;");
            m_modsFeedbackLabel->setText("Мод добавлен в каталог.");
        }
    }
}

QWidget* MainWindow::createModsTab() {
    auto* page = new QWidget(this);
    page->setStyleSheet("background: transparent;");
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 4, 0, 0);
    layout->setSpacing(8);

    // Панель управления движком Windhawk: кликабельная иконка программы + компактные действия
    auto* engineBar = new QFrame(page);
    engineBar->setStyleSheet(
        "QFrame { background-color: rgba(255,255,255,0.045); "
        "border: 1px solid rgba(255,255,255,0.10); border-radius: 8px; }"
    );
    auto* ebl = new QHBoxLayout(engineBar);
    ebl->setContentsMargins(10, 5, 10, 5);
    ebl->setSpacing(8);

    m_whIconBtn = new QPushButton(engineBar);
    m_whIconBtn->setFixedSize(34, 34);
    m_whIconBtn->setIconSize(QSize(24, 24));
    m_whIconBtn->setCursor(Qt::PointingHandCursor);
    m_whIconBtn->setStyleSheet(
        "QPushButton { background-color: rgba(96,205,255,0.14); border: 1px solid rgba(96,205,255,0.40); border-radius: 8px; padding: 3px; }"
        "QPushButton:hover { background-color: rgba(96,205,255,0.28); border-color: #60CDFF; }"
    );
    connect(m_whIconBtn, &QPushButton::clicked, this, [this]() {
        if (!WindhawkBridge::isWindhawkInstalled()) {
            QDesktopServices::openUrl(QUrl(WindhawkBridge::windhawkDownloadUrl()));
            if (m_modsFeedbackLabel) {
                m_modsFeedbackLabel->setStyleSheet("color: #B4A0FF; font-size: 12px;");
                m_modsFeedbackLabel->setText("Windhawk не установлен — открыта официальная страница загрузки windhawk.net");
            }
            return;
        }
        QString msg;
        bool ok = WindhawkBridge::launchWindhawk(&msg);
        updateWindhawkEngineBadge();
        QTimer::singleShot(900, this, [this]() {
            updateWindhawkEngineBadge();
            reloadModsTable();
        });
        if (m_modsFeedbackLabel) {
            m_modsFeedbackLabel->setStyleSheet(ok ? "color: #6CCB5F; font-size: 12px;" : "color: #FF99A4; font-size: 12px;");
            m_modsFeedbackLabel->setText(msg.isEmpty() ? "Windhawk открыт." : msg);
        }
    });

    m_whEngineStatusLbl = new QLabel("Windhawk: проверка...", engineBar);
    m_whEngineStatusLbl->setStyleSheet("color: #60CDFF; font-size: 11.5px; font-weight: 600; border: none; background: transparent;");

    auto* stopWhBtn = new QPushButton("Стоп", engineBar);
    stopWhBtn->setCursor(Qt::PointingHandCursor);
    stopWhBtn->setToolTip("Остановить движок Windhawk");
    stopWhBtn->setStyleSheet(
        "QPushButton { background-color: rgba(255, 110, 125, 0.16); color: #FF99A4; "
        "border: 1px solid rgba(255, 110, 125, 0.35); border-radius: 5px; padding: 4px 9px; font-size: 11.5px; }"
        "QPushButton:hover { background-color: rgba(255, 110, 125, 0.28); }"
    );

    auto* restartExpBtn = new QPushButton("↻ Explorer", engineBar);
    restartExpBtn->setCursor(Qt::PointingHandCursor);
    restartExpBtn->setToolTip("Перезапустить Проводник Windows");
    restartExpBtn->setStyleSheet(
        "QPushButton { background-color: rgba(255,255,255,0.08); color: #FFFFFF; "
        "border: 1px solid rgba(255,255,255,0.14); border-radius: 5px; padding: 4px 9px; font-size: 11.5px; }"
        "QPushButton:hover { background-color: rgba(255,255,255,0.14); }"
    );

    auto* refreshModsListBtn = new QPushButton("↻ Обновить список", engineBar);
    refreshModsListBtn->setCursor(Qt::PointingHandCursor);
    refreshModsListBtn->setToolTip("Синхронизировать установленные моды и проверить обновления в каталоге Windhawk");
    refreshModsListBtn->setStyleSheet(
        "QPushButton { background-color: rgba(108,203,95,0.18); color: #7CE070; "
        "border: 1px solid rgba(108,203,95,0.42); border-radius: 5px; padding: 4px 10px; font-size: 11.5px; font-weight: 600; }"
        "QPushButton:hover { background-color: rgba(108,203,95,0.30); }"
    );
    connect(refreshModsListBtn, &QPushButton::clicked, this, [this]() {
        updateWindhawkEngineBadge();
        reloadModsTable();
        loadWindhawkCatalogAsync(true);
        if (m_modsFeedbackLabel) {
            m_modsFeedbackLabel->setStyleSheet("color: #7CE070; font-size: 12px;");
            m_modsFeedbackLabel->setText("Список модов и каталог обновлений Windhawk синхронизированы.");
        }
    });

    ebl->addWidget(m_whIconBtn);
    ebl->addWidget(m_whEngineStatusLbl, 1);
    ebl->addWidget(refreshModsListBtn);
    ebl->addWidget(stopWhBtn);
    ebl->addWidget(restartExpBtn);
    layout->addWidget(engineBar);

    m_modsProgressBar = new QProgressBar(page);
    m_modsProgressBar->setRange(0, 0);
    m_modsProgressBar->setFixedHeight(5);
    m_modsProgressBar->setTextVisible(false);
    m_modsProgressBar->setVisible(false);
    m_modsProgressBar->setStyleSheet(
        "QProgressBar { background-color: rgba(255,255,255,0.08); border-radius: 2px; }"
        "QProgressBar::chunk { background-color: #60CDFF; border-radius: 2px; }"
    );
    layout->addWidget(m_modsProgressBar);

    // Панель выбора рекомендованных модов под разные задачи (Производительность, Удобство, Внешний вид, Сбалансированный)
    m_modsRecBar = new QFrame(page);
    m_modsRecBar->setStyleSheet(
        "QFrame { background-color: rgba(96, 205, 255, 0.06); "
        "border: 1px solid rgba(96, 205, 255, 0.22); border-radius: 8px; }"
    );
    auto* rbl = new QHBoxLayout(m_modsRecBar);
    rbl->setContentsMargins(12, 7, 12, 7);
    rbl->setSpacing(8);

    auto* recTitle = new QLabel("Наборы:", m_modsRecBar);
    recTitle->setStyleSheet("color: #FFFFFF; font-size: 12px; font-weight: 600; border: none; background: transparent;");

    m_recommendedPackCombo = new QComboBox(m_modsRecBar);
    m_recommendedPackCombo->setStyleSheet(
        "QComboBox { background-color: rgba(255,255,255,0.08); color: #FFFFFF; "
        "border: 1px solid rgba(255,255,255,0.16); border-radius: 5px; padding: 4px 10px; font-size: 12px; }"
    );
    const auto packs = WindhawkBridge::recommendedPacks();
    for (const auto& pk : packs) {
        m_recommendedPackCombo->addItem(pk.titleRu, pk.id);
    }

    m_modsRecDescLbl = new QLabel(packs.isEmpty() ? QString() : packs.first().descriptionRu, m_modsRecBar);
    m_modsRecDescLbl->setWordWrap(true);
    m_modsRecDescLbl->setStyleSheet("color: rgba(255,255,255,0.78); font-size: 11.5px; border: none; background: transparent;");

    auto* applyPackAddBtn = new QPushButton("Включить набор", m_modsRecBar);
    applyPackAddBtn->setCursor(Qt::PointingHandCursor);
    applyPackAddBtn->setStyleSheet(
        "QPushButton { background-color: #60CDFF; color: #001F2A; border: none; "
        "border-radius: 5px; padding: 5px 10px; font-size: 12px; font-weight: 600; }"
        "QPushButton:hover { background-color: #7AD6FF; }"
    );

    auto* applyPackOnlyBtn = new QPushButton("Только этот", m_modsRecBar);
    applyPackOnlyBtn->setCursor(Qt::PointingHandCursor);
    applyPackOnlyBtn->setStyleSheet(
        "QPushButton { background-color: rgba(255,255,255,0.09); color: #FFFFFF; "
        "border: 1px solid rgba(255,255,255,0.18); border-radius: 5px; padding: 5px 10px; font-size: 12px; }"
        "QPushButton:hover { background-color: rgba(255,255,255,0.16); }"
    );

    m_disableAllModsBtn = new QPushButton("Отключить все", m_modsRecBar);
    m_disableAllModsBtn->setIcon(makeFluentGlyphIcon("\uE7E8", QColor("#FF99A4")));
    m_disableAllModsBtn->setIconSize(QSize(13, 13));
    m_disableAllModsBtn->setCursor(Qt::PointingHandCursor);
    m_disableAllModsBtn->setToolTip("Сохранить список текущих включённых модов и выключить все");
    m_disableAllModsBtn->setStyleSheet(
        "QPushButton { background-color: rgba(255, 110, 125, 0.16); color: #FF99A4; "
        "border: 1px solid rgba(255, 110, 125, 0.42); border-radius: 15px; padding: 5px 14px; font-size: 12px; font-weight: 600; }"
        "QPushButton:hover { background-color: rgba(255, 110, 125, 0.28); }"
    );

    m_restoreLastModsBtn = new QPushButton("Вернуть последние", m_modsRecBar);
    m_restoreLastModsBtn->setIcon(makeFluentGlyphIcon("\uE7A7", QColor("#6CCB5F")));
    m_restoreLastModsBtn->setIconSize(QSize(13, 13));
    m_restoreLastModsBtn->setCursor(Qt::PointingHandCursor);
    m_restoreLastModsBtn->setToolTip("Повторно включить моды, которые были активны до нажатия «Отключить все»");
    m_restoreLastModsBtn->setStyleSheet(
        "QPushButton { background-color: rgba(108, 203, 95, 0.16); color: #6CCB5F; "
        "border: 1px solid rgba(108, 203, 95, 0.42); border-radius: 15px; padding: 5px 14px; font-size: 12px; font-weight: 600; }"
        "QPushButton:hover { background-color: rgba(108, 203, 95, 0.28); }"
        "QPushButton:disabled { background-color: rgba(255,255,255,0.04); color: rgba(255,255,255,0.30); border-color: rgba(255,255,255,0.08); }"
    );

    connect(m_recommendedPackCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        const auto allPacks = WindhawkBridge::recommendedPacks();
        if (m_modsRecDescLbl && idx >= 0 && idx < allPacks.size()) {
            m_modsRecDescLbl->setText(allPacks[idx].descriptionRu);
        }
    });

    connect(applyPackAddBtn, &QPushButton::clicked, this, [this]() {
        if (!m_recommendedPackCombo) return;
        QString packId = m_recommendedPackCombo->currentData().toString();
        QString summary;
        WindhawkBridge::applyRecommendedPack(packId, false, &summary);
        reloadModsTable();
        m_modsFeedbackLabel->setStyleSheet("color: #6CCB5F; font-size: 12px;");
        m_modsFeedbackLabel->setText(summary + " (существующие моды сохранены)");
    });

    connect(applyPackOnlyBtn, &QPushButton::clicked, this, [this]() {
        if (!m_recommendedPackCombo) return;
        QString packId = m_recommendedPackCombo->currentData().toString();
        QString summary;
        WindhawkBridge::applyRecommendedPack(packId, true, &summary);
        reloadModsTable();
        m_modsFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 12px;");
        m_modsFeedbackLabel->setText(summary + " (остальные моды выключены)");
    });

    connect(m_disableAllModsBtn, &QPushButton::clicked, this, [this]() {
        if (m_modsBusy) return;
        m_modsBusy = true;
        if (m_disableAllModsBtn) m_disableAllModsBtn->setEnabled(false);
        if (m_restoreLastModsBtn) m_restoreLastModsBtn->setEnabled(false);
        if (m_modsProgressBar) m_modsProgressBar->setVisible(true);
        if (m_modsFeedbackLabel) {
            m_modsFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 12px;");
            m_modsFeedbackLabel->setText("Отключение всех модов в фоновом потоке...");
        }
        std::thread([this]() {
            QString summary;
            int n = WindhawkBridge::disableAllMods(&summary);
            QMetaObject::invokeMethod(this, [this, n, summary]() {
                m_modsBusy = false;
                if (m_disableAllModsBtn) m_disableAllModsBtn->setEnabled(true);
                if (m_modsProgressBar) m_modsProgressBar->setVisible(false);
                updateRestoreLastModsButton();
                reloadModsTable();
                m_modsFeedbackLabel->setStyleSheet(n > 0 ? "color: #FCE100; font-size: 12px;" : "color: rgba(255,255,255,0.75); font-size: 12px;");
                m_modsFeedbackLabel->setText(summary);
            }, Qt::QueuedConnection);
        }).detach();
    });

    connect(m_restoreLastModsBtn, &QPushButton::clicked, this, [this]() {
        if (m_modsBusy) return;
        m_modsBusy = true;
        if (m_disableAllModsBtn) m_disableAllModsBtn->setEnabled(false);
        if (m_restoreLastModsBtn) m_restoreLastModsBtn->setEnabled(false);
        if (m_modsProgressBar) m_modsProgressBar->setVisible(true);
        if (m_modsFeedbackLabel) {
            m_modsFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 12px;");
            m_modsFeedbackLabel->setText("Восстановление последних модов в фоновом потоке...");
        }
        std::thread([this]() {
            QString summary;
            int n = WindhawkBridge::restoreLastEnabledMods(&summary);
            QMetaObject::invokeMethod(this, [this, n, summary]() {
                m_modsBusy = false;
                if (m_disableAllModsBtn) m_disableAllModsBtn->setEnabled(true);
                if (m_modsProgressBar) m_modsProgressBar->setVisible(false);
                updateRestoreLastModsButton();
                reloadModsTable();
                m_modsFeedbackLabel->setStyleSheet(n > 0 ? "color: #6CCB5F; font-size: 12px;" : "color: #FF99A4; font-size: 12px;");
                m_modsFeedbackLabel->setText(summary);
            }, Qt::QueuedConnection);
        }).detach();
    });

    auto* editPackBtn = new PillExpandButton(makeFluentGlyphIcon("\uE70F", QColor("#FCE100")), "Настроить набор", QColor("#FCE100"), m_modsRecBar);
    editPackBtn->setCompactHeight(30);
    editPackBtn->setToolTip("Создать или настроить состав модов в наборе");
    auto* saveProfBtn = new PillExpandButton(makeFluentGlyphIcon("\uE74E", QColor("#D5C8FF")), "Сохранить", QColor("#B4A0FF"), m_modsRecBar);
    saveProfBtn->setCompactHeight(30);
    saveProfBtn->setToolTip("Сохранить текущие включённые моды и их настройки как свой профиль");
    auto* delProfBtn = new PillExpandButton(makeFluentGlyphIcon("\uE74D", QColor("#FF99A4")), "Удалить", QColor("#FF6E7D"), m_modsRecBar);
    delProfBtn->setCompactHeight(30);
    delProfBtn->setToolTip("Удалить выбранный пользовательский профиль");
    auto* exportProfBtn = new PillExpandButton(makeFluentGlyphIcon("\uEDE1", QColor("#60CDFF")), "Экспорт JSON", QColor("#60CDFF"), m_modsRecBar);
    exportProfBtn->setCompactHeight(30);
    exportProfBtn->setToolTip("Экспортировать сохранённые профили в файл StereoTweaker_ModProfiles.json (в Документы)");

    auto rebuildPacksCombo = [this]() {
        if (!m_recommendedPackCombo) return;
        QString prevId = m_recommendedPackCombo->currentData().toString();
        m_recommendedPackCombo->blockSignals(true);
        m_recommendedPackCombo->clear();
        const auto all = WindhawkBridge::recommendedPacks();
        int selIdx = 0;
        for (int i = 0; i < all.size(); ++i) {
            m_recommendedPackCombo->addItem(all[i].titleRu, all[i].id);
            if (all[i].id == prevId) selIdx = i;
        }
        m_recommendedPackCombo->setCurrentIndex(selIdx);
        m_recommendedPackCombo->blockSignals(false);
        if (m_modsRecDescLbl && selIdx >= 0 && selIdx < all.size()) {
            m_modsRecDescLbl->setText(all[selIdx].descriptionRu);
        }
    };

    connect(editPackBtn, &QAbstractButton::clicked, this, [this, rebuildPacksCombo]() {
        QString curId = m_recommendedPackCombo ? m_recommendedPackCombo->currentData().toString() : QString();
        RecommendedModPack curPack;
        for (const auto& pk : WindhawkBridge::recommendedPacks()) {
            if (pk.id == curId) { curPack = pk; break; }
        }
        QDialog dlg(this);
        dlg.setWindowTitle(curPack.isCustomProfile ? "Настройка пользовательского набора" : "Настройка набора модов (создаст свой набор)");
        dlg.resize(620, 560);
        dlg.setStyleSheet(
            "QDialog{background:#121826;color:#FFFFFF;}"
            "QLineEdit,QTextEdit{background:rgba(255,255,255,0.06);color:#FFFFFF;border:1px solid rgba(255,255,255,0.16);border-radius:6px;padding:6px 8px;font-size:12px;}"
            "QListWidget{background:rgba(255,255,255,0.04);color:#FFFFFF;border:1px solid rgba(255,255,255,0.14);border-radius:8px;padding:4px;font-size:12px;}"
            "QPushButton{background:rgba(255,255,255,0.08);color:#FFFFFF;border:1px solid rgba(255,255,255,0.16);border-radius:6px;padding:6px 12px;font-size:12px;font-weight:600;}"
            "QPushButton:hover{background:rgba(96,205,255,0.22);border-color:#60CDFF;}"
        );
        auto* vl = new QVBoxLayout(&dlg);
        vl->setSpacing(8);
        auto* nameEdit = new QLineEdit(curPack.isCustomProfile ? curPack.titleRu : (curPack.titleRu + " (мой)"), &dlg);
        nameEdit->setPlaceholderText("Название набора...");
        auto* descEdit = new QLineEdit(curPack.descriptionRu, &dlg);
        descEdit->setPlaceholderText("Краткое описание набора...");
        auto* searchEdit = new QLineEdit(&dlg);
        searchEdit->setPlaceholderText("Поиск модов по названию или категории...");
        searchEdit->setClearButtonEnabled(true);

        vl->addWidget(new QLabel("Название набора:", &dlg));
        vl->addWidget(nameEdit);
        vl->addWidget(new QLabel("Описание:", &dlg));
        vl->addWidget(descEdit);

        auto* quickRow = new QHBoxLayout();
        auto* selActiveBtn = new QPushButton("✓ Выбрать текущие активные", &dlg);
        auto* selAllBtn = new QPushButton("Выбрать все", &dlg);
        auto* selNoneBtn = new QPushButton("Снять все", &dlg);
        auto* cntLbl = new QLabel(&dlg);
        cntLbl->setStyleSheet("color:#60CDFF;font-weight:600;font-size:12px;");
        quickRow->addWidget(selActiveBtn);
        quickRow->addWidget(selAllBtn);
        quickRow->addWidget(selNoneBtn);
        quickRow->addStretch();
        quickRow->addWidget(cntLbl);
        vl->addLayout(quickRow);
        vl->addWidget(searchEdit);

        auto* modList = new QListWidget(&dlg);
        QSet<QString> initialSet(curPack.modIds.begin(), curPack.modIds.end());
        for (const auto& m : m_mods) {
            if (!m.isInstalled) continue;
            auto* it = new QListWidgetItem(QString("%1  [%2]%3").arg(m.title, m.category, m.isEnabled ? "  • Вкл" : ""), modList);
            it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
            bool inPack = initialSet.contains(m.id) || (!m.windhawkModId.isEmpty() && initialSet.contains(m.windhawkModId));
            it->setCheckState(inPack ? Qt::Checked : Qt::Unchecked);
            it->setData(Qt::UserRole, m.id);
            it->setData(Qt::UserRole + 1, m.isEnabled);
        }
        vl->addWidget(modList, 1);

        auto updateCount = [modList, cntLbl]() {
            int n = 0;
            for (int i = 0; i < modList->count(); ++i)
                if (modList->item(i)->checkState() == Qt::Checked) ++n;
            cntLbl->setText(QString("Выбрано модов: %1").arg(n));
        };
        updateCount();
        connect(modList, &QListWidget::itemChanged, &dlg, [updateCount](QListWidgetItem*) { updateCount(); });
        connect(selActiveBtn, &QPushButton::clicked, &dlg, [modList, updateCount]() {
            for (int i = 0; i < modList->count(); ++i)
                modList->item(i)->setCheckState(modList->item(i)->data(Qt::UserRole + 1).toBool() ? Qt::Checked : Qt::Unchecked);
            updateCount();
        });
        connect(selAllBtn, &QPushButton::clicked, &dlg, [modList, updateCount]() {
            for (int i = 0; i < modList->count(); ++i)
                if (!modList->item(i)->isHidden()) modList->item(i)->setCheckState(Qt::Checked);
            updateCount();
        });
        connect(selNoneBtn, &QPushButton::clicked, &dlg, [modList, updateCount]() {
            for (int i = 0; i < modList->count(); ++i)
                if (!modList->item(i)->isHidden()) modList->item(i)->setCheckState(Qt::Unchecked);
            updateCount();
        });
        connect(searchEdit, &QLineEdit::textChanged, &dlg, [modList](const QString& q) {
            QString low = q.trimmed().toLower();
            for (int i = 0; i < modList->count(); ++i) {
                auto* it = modList->item(i);
                it->setHidden(!low.isEmpty() && !it->text().toLower().contains(low));
            }
        });

        auto* btnRow = new QHBoxLayout();
        auto* saveOnlyBtn = new QPushButton("💾 Сохранить набор", &dlg);
        auto* saveApplyBtn = new QPushButton("⚡ Сохранить и применить", &dlg);
        saveApplyBtn->setStyleSheet("QPushButton{background:#60CDFF;color:#001F2A;border:none;border-radius:6px;padding:6px 14px;font-weight:700;}QPushButton:hover{background:#7AD6FF;}");
        auto* cancelBtn = new QPushButton("Отмена", &dlg);
        btnRow->addStretch();
        btnRow->addWidget(cancelBtn);
        btnRow->addWidget(saveOnlyBtn);
        btnRow->addWidget(saveApplyBtn);
        vl->addLayout(btnRow);

        bool applyNow = false;
        connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
        connect(saveOnlyBtn, &QPushButton::clicked, &dlg, [&]() { applyNow = false; dlg.accept(); });
        connect(saveApplyBtn, &QPushButton::clicked, &dlg, [&]() { applyNow = true; dlg.accept(); });

        if (dlg.exec() == QDialog::Accepted) {
            QStringList chosenIds;
            for (int i = 0; i < modList->count(); ++i) {
                if (modList->item(i)->checkState() == Qt::Checked)
                    chosenIds << modList->item(i)->data(Qt::UserRole).toString();
            }
            QString msg;
            QString editId = curPack.isCustomProfile ? curPack.id : QString();
            bool ok = WindhawkBridge::saveCustomProfileWithMods(editId, nameEdit->text(), descEdit->text(), chosenIds, m_mods, &msg);
            rebuildPacksCombo();
            if (ok && m_recommendedPackCombo) {
                // Выбрать сохранённый набор
                const auto packsNow = WindhawkBridge::recommendedPacks();
                QString targetTitle = nameEdit->text().trimmed();
                for (int i = 0; i < packsNow.size(); ++i) {
                    if (packsNow[i].titleRu.contains(targetTitle)) {
                        m_recommendedPackCombo->setCurrentIndex(i);
                        if (applyNow) {
                            QString sum;
                            WindhawkBridge::applyRecommendedPack(packsNow[i].id, true, &sum);
                            msg = sum;
                            reloadModsTable();
                        }
                        break;
                    }
                }
            }
            if (m_modsFeedbackLabel) {
                m_modsFeedbackLabel->setStyleSheet(ok ? "color:#6CCB5F;font-size:12px;" : "color:#FF99A4;font-size:12px;");
                m_modsFeedbackLabel->setText(msg);
            }
        }
    });

    connect(saveProfBtn, &QAbstractButton::clicked, this, [this, rebuildPacksCombo]() {
        bool ok = false;
        QString name = QInputDialog::getText(this, "Сохранить профиль модов",
            "Название нового профиля (например: Мой Liquid Glass):", QLineEdit::Normal, QString(), &ok);
        if (!ok || name.trimmed().isEmpty()) return;
        QString msg;
        bool saved = WindhawkBridge::saveCurrentAsCustomProfile(name, m_mods, &msg);
        rebuildPacksCombo();
        if (m_modsFeedbackLabel) {
            m_modsFeedbackLabel->setStyleSheet(saved ? "color: #6CCB5F; font-size: 12px;" : "color: #FF99A4; font-size: 12px;");
            m_modsFeedbackLabel->setText(msg);
        }
    });

    connect(delProfBtn, &QAbstractButton::clicked, this, [this, rebuildPacksCombo]() {
        if (!m_recommendedPackCombo) return;
        QString pid = m_recommendedPackCombo->currentData().toString();
        if (!pid.startsWith("custom_")) {
            if (m_modsFeedbackLabel) {
                m_modsFeedbackLabel->setStyleSheet("color: #FCE100; font-size: 12px;");
                m_modsFeedbackLabel->setText("Встроенные профили удалять нельзя — выберите свой сохранённый профиль (★).");
            }
            return;
        }
        if (WindhawkBridge::deleteCustomProfile(pid)) {
            rebuildPacksCombo();
            if (m_modsFeedbackLabel) {
                m_modsFeedbackLabel->setStyleSheet("color: #FCE100; font-size: 12px;");
                m_modsFeedbackLabel->setText("Пользовательский профиль удалён.");
            }
        }
    });

    connect(exportProfBtn, &QAbstractButton::clicked, this, [this]() {
        QString err;
        QString outPath = WindhawkBridge::exportCustomProfilesJsonPath(&err);
        if (!outPath.isEmpty()) {
            m_modsFeedbackLabel->setStyleSheet("color: #6CCB5F; font-size: 12px;");
            m_modsFeedbackLabel->setText("Профили экспортированы в: " + outPath);
            QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(outPath).absolutePath()));
        } else {
            m_modsFeedbackLabel->setStyleSheet("color: #FF99A4; font-size: 12px;");
            m_modsFeedbackLabel->setText(err);
        }
    });

    rbl->addWidget(recTitle);
    rbl->addWidget(m_recommendedPackCombo);
    rbl->addWidget(m_modsRecDescLbl, 1);
    rbl->addWidget(applyPackAddBtn);
    rbl->addWidget(applyPackOnlyBtn);
    rbl->addWidget(editPackBtn);
    rbl->addWidget(saveProfBtn);
    rbl->addWidget(delProfBtn);
    rbl->addWidget(exportProfBtn);
    rbl->addWidget(m_disableAllModsBtn);
    rbl->addWidget(m_restoreLastModsBtn);
    layout->addWidget(m_modsRecBar);
    updateRestoreLastModsButton();

    // Панель фильтров, поиска и сортировки модулей
    auto* filterRow = new QHBoxLayout();
    filterRow->setSpacing(6);

    QString comboStyle =
        "QComboBox { background-color: rgba(255,255,255,0.08); color: #FFFFFF; "
        "border: 1px solid rgba(255,255,255,0.16); border-radius: 6px; padding: 5px 10px; font-size: 12px; }";

    m_modsCategoryCombo = new QComboBox(page);
    m_modsCategoryCombo->addItems(WindhawkBridge::categories());
    m_modsCategoryCombo->setStyleSheet(comboStyle);

    m_modsStateFilterCombo = new QComboBox(page);
    m_modsStateFilterCombo->addItems({"Все статусы", "Включённые", "Выключенные", "Активные", "Неактивные", "Избранные ★", "С предпросмотром"});
    m_modsStateFilterCombo->setStyleSheet(comboStyle);

    m_modsSortCombo = new QComboBox(page);
    m_modsSortCombo->addItems({
        "Сортировка: по умолчанию",
        "Название (А → Я)",
        "Название (Я → А)",
        "Категория (А → Я)",
        "Сначала избранные ★",
        "Сначала включённые",
        "Сначала выключенные",
        "Процесс (А → Я)"
    });
    m_modsSortCombo->setStyleSheet(comboStyle);

    m_modsSearchEdit = new QLineEdit(page);
    m_modsSearchEdit->setPlaceholderText("Поиск по названию, процессу или описанию...");
    m_modsSearchEdit->setClearButtonEnabled(true);
    m_modsSearchEdit->setStyleSheet(
        "QLineEdit { background-color: rgba(255,255,255,0.06); color: #FFFFFF; "
        "border: 1px solid rgba(255,255,255,0.14); border-radius: 6px; padding: 5px 9px; font-size: 12px; }"
    );

    m_onlyFavoritesCheck = new QCheckBox("Избранные ★", page);
    m_onlyFavoritesCheck->setStyleSheet("color: #FCE100; font-size: 12px; font-weight: 600;");

    const WinOsDetails curOsMods = WinVersionInfo::current();
    m_modsOsCompatOnlyCheck = new QCheckBox(
        QString("Только для %1").arg(curOsMods.isWin11() ? "Win 11" : "Win 10"), page);
    m_modsOsCompatOnlyCheck->setChecked(true);
    m_modsOsCompatOnlyCheck->setToolTip("Скрывать моды Windhawk, предназначенные только для другой версии Windows (работает в обеих вкладках).");
    m_modsOsCompatOnlyCheck->setStyleSheet("color: #2DD4BF; font-size: 12px; font-weight: 600;");
    connect(m_modsOsCompatOnlyCheck, &QCheckBox::toggled, this, [this](bool) {
        reloadModsTable();
        populateCatalogTable();
    });

    auto* resetFiltersBtn = new QPushButton("Сбросить", page);
    resetFiltersBtn->setCursor(Qt::PointingHandCursor);
    resetFiltersBtn->setToolTip("Сбросить все фильтры, поиск и сортировку");
    resetFiltersBtn->setStyleSheet(
        "QPushButton { background-color: rgba(255,255,255,0.06); color: rgba(255,255,255,0.85); "
        "border: 1px solid rgba(255,255,255,0.14); border-radius: 6px; padding: 5px 9px; font-size: 12px; }"
        "QPushButton:hover { background-color: rgba(255,255,255,0.13); }"
    );
    connect(resetFiltersBtn, &QPushButton::clicked, this, [this]() {
        m_modsCategoryCombo->setCurrentIndex(0);
        m_modsStateFilterCombo->setCurrentIndex(0);
        m_modsSortCombo->setCurrentIndex(0);
        m_modsSearchEdit->clear();
        m_onlyFavoritesCheck->setChecked(false);
    });

    auto* conflictsBtn = new QPushButton("🛡 Конфликты", page);
    conflictsBtn->setCursor(Qt::PointingHandCursor);
    conflictsBtn->setToolTip("Проверить включённые моды на конфликты, сломанные привязки и получить рекомендации по исправлению");
    conflictsBtn->setStyleSheet(
        "QPushButton { background-color: rgba(252,225,0,0.14); color: #FCE100; "
        "border: 1px solid rgba(252,225,0,0.42); border-radius: 6px; padding: 5px 10px; font-size: 12px; font-weight: 600; }"
        "QPushButton:hover { background-color: rgba(252,225,0,0.28); color: #FFFFFF; }"
    );
    connect(conflictsBtn, &QPushButton::clicked, this, [this]() { openModConflictsDialog(); });

    filterRow->addWidget(m_modsCategoryCombo);
    filterRow->addWidget(m_modsStateFilterCombo);
    filterRow->addWidget(m_modsSortCombo);
    filterRow->addWidget(m_modsSearchEdit, 1);
    filterRow->addWidget(m_onlyFavoritesCheck);
    filterRow->addWidget(m_modsOsCompatOnlyCheck);
    filterRow->addWidget(conflictsBtn);
    filterRow->addWidget(resetFiltersBtn);
    layout->addLayout(filterRow);

    // Регулируемый разделитель (QSplitter): СЛЕВА предпросмотр и настройки, СПРАВА категории над списком модов
    m_modsMainSplitter = new QSplitter(Qt::Horizontal, page);
    m_modsMainSplitter->setChildrenCollapsible(false);
    m_modsMainSplitter->setHandleWidth(7);
    m_modsMainSplitter->setStyleSheet(
        "QSplitter::handle { background: rgba(96,205,255,0.16); border-radius: 3px; margin: 4px 2px; }"
        "QSplitter::handle:hover { background: rgba(96,205,255,0.68); }"
    );

    // 1) ЛЕВАЯ панель — предпросмотр, скриншоты/GIF и все настройки выбранного модуля
    m_modRightWindowScroll = new QScrollArea(m_modsMainSplitter);
    m_modRightWindowScroll->setMinimumWidth(340);
    m_modRightWindowScroll->setWidgetResizable(true);
    m_modRightWindowScroll->setFrameShape(QFrame::NoFrame);
    m_modRightWindowScroll->setStyleSheet(
        "QScrollArea { background-color: rgba(255,255,255,0.05); border: 1px solid rgba(96,205,255,0.28); border-radius: 8px; }"
    );

    auto* rightContainer = new QWidget(m_modRightWindowScroll);
    rightContainer->setStyleSheet("background: transparent;");
    m_modRightWindowLayout = new QVBoxLayout(rightContainer);
    m_modRightWindowLayout->setContentsMargins(14, 12, 14, 12);
    m_modRightWindowLayout->setSpacing(8);
    m_modRightWindowScroll->setWidget(rightContainer);
    m_modsMainSplitter->addWidget(m_modRightWindowScroll);

    // 2) ПРАВАЯ панель — кнопки категорий над списком + вкладки «Установленные» / «Каталог Windhawk»
    auto* rightModsPane = new QWidget(m_modsMainSplitter);
    rightModsPane->setMinimumWidth(360);
    auto* rightModsL = new QVBoxLayout(rightModsPane);
    rightModsL->setContentsMargins(0, 0, 0, 0);
    rightModsL->setSpacing(8);

    auto* modCatRailScroll = new QScrollArea(rightModsPane);
    modCatRailScroll->setWidgetResizable(true);
    modCatRailScroll->setFixedHeight(54);
    modCatRailScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    modCatRailScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    modCatRailScroll->setFrameShape(QFrame::NoFrame);
    modCatRailScroll->setStyleSheet(
        "QScrollArea{background:rgba(255,255,255,0.035);border:1px solid rgba(96,205,255,0.18);border-radius:12px;}"
        "QScrollBar:horizontal{height:4px;background:transparent;margin:0 8px;}"
        "QScrollBar::handle:horizontal{background:rgba(96,205,255,0.35);border-radius:2px;min-width:24px;}"
        "QScrollBar::add-line:horizontal,QScrollBar::sub-line:horizontal{width:0px;}"
    );
    m_modCatRailHost = new QWidget(modCatRailScroll);
    m_modCatRailHost->setStyleSheet("background:transparent;");
    m_modCatRailLayout = new QHBoxLayout(m_modCatRailHost);
    m_modCatRailLayout->setContentsMargins(8, 5, 8, 5);
    m_modCatRailLayout->setSpacing(6);
    modCatRailScroll->setWidget(m_modCatRailHost);
    rightModsL->addWidget(modCatRailScroll, 0);
    rebuildModCategoryRail();

    m_modsTabWidget = new QTabWidget(rightModsPane);
    m_modsTabWidget->setStyleSheet(
        "QTabWidget::pane { border: 1px solid rgba(255,255,255,0.12); border-radius: 10px; background: rgba(255,255,255,0.03); top: -1px; }"
        "QTabBar::tab { background: rgba(255,255,255,0.06); color: rgba(255,255,255,0.78); padding: 7px 14px; border-top-left-radius: 8px; border-top-right-radius: 8px; margin-right: 4px; font-weight: 600; font-size: 12px; }"
        "QTabBar::tab:selected { background: rgba(96,205,255,0.22); color: #FFFFFF; border: 1px solid rgba(96,205,255,0.45); border-bottom: none; }"
        "QTabBar::tab:hover:!selected { background: rgba(255,255,255,0.11); color: #FFFFFF; }"
    );

    m_modsTable = new QTableWidget(m_modsTabWidget);
    m_modsTable->setColumnCount(6);
    m_modsTable->setHorizontalHeaderLabels({"Вкл.", "Избр.", "Модуль", "Категория", "Статус", ""});
    m_modsTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_modsTable->horizontalHeader()->setStretchLastSection(false);
    m_modsTable->horizontalHeader()->setMinimumSectionSize(34);
    m_modsTable->setColumnWidth(0, 46);
    m_modsTable->setColumnWidth(1, 46);
    m_modsTable->setColumnWidth(2, 235);
    m_modsTable->setColumnWidth(3, 150);
    m_modsTable->setColumnWidth(4, 96);
    m_modsTable->setColumnWidth(5, 38);
    m_modsTable->setMouseTracking(true);
    m_modsTable->verticalHeader()->setVisible(false);
    m_modsTable->verticalHeader()->setDefaultSectionSize(m_compactView ? 24 : 33);
    m_modsTable->setIconSize(QSize(16, 16));
    m_modsTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_modsTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_modsTable->setStyleSheet(
        "QTableWidget { background-color: rgba(255,255,255,0.045); color: #FFFFFF; border: none; border-radius: 8px; font-size: 12px; gridline-color: rgba(255,255,255,0.05); }"
        "QTableWidget::item { padding: 4px 6px; }"
        "QTableWidget::item:hover { background-color: rgba(255,255,255,0.07); }"
        "QTableWidget::item:selected { background-color: rgba(96,205,255,0.22); color: #FFFFFF; }"
        "QHeaderView::section { background-color: rgba(255,255,255,0.07); color: rgba(255,255,255,0.88); font-weight: 600; border: none; padding: 7px 8px; }"
    );
    m_modsTabWidget->addTab(m_modsTable, "✓ Установленные");

    // Вкладка 2: Полный онлайн-каталог всех модов Windhawk (неустановленные + обновления)
    auto* catalogTab = new QWidget(m_modsTabWidget);
    auto* catTabL = new QVBoxLayout(catalogTab);
    catTabL->setContentsMargins(6, 6, 6, 6);
    catTabL->setSpacing(6);

    auto* catTopRow = new QHBoxLayout();
    m_catalogFilterCombo = new QComboBox(catalogTab);
    m_catalogFilterCombo->addItems({"Только неустановленные", "Все моды Windhawk", "Есть обновления"});
    m_catalogFilterCombo->setStyleSheet("QComboBox{background:rgba(255,255,255,0.08);color:#FFFFFF;border:1px solid rgba(96,205,255,0.3);border-radius:7px;padding:4px 10px;font-size:12px;}");
    m_catalogStatusLbl = new QLabel("Нажмите «Обновить каталог» или дождитесь загрузки…", catalogTab);
    m_catalogStatusLbl->setStyleSheet("color:#9BB4D4;font-size:11.5px;");
    m_catalogRefreshBtn = new QPushButton("↻ Обновить каталог", catalogTab);
    m_catalogRefreshBtn->setCursor(Qt::PointingHandCursor);
    m_catalogRefreshBtn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.20);color:#FFFFFF;border:1px solid rgba(96,205,255,0.45);border-radius:7px;padding:5px 11px;font-weight:600;font-size:11.5px;}QPushButton:hover{background:rgba(96,205,255,0.34);}");
    catTopRow->addWidget(m_catalogFilterCombo);
    catTopRow->addWidget(m_catalogStatusLbl, 1);
    catTopRow->addWidget(m_catalogRefreshBtn);
    catTabL->addLayout(catTopRow);

    m_catalogTable = new QTableWidget(catalogTab);
    m_catalogTable->setColumnCount(5);
    m_catalogTable->setHorizontalHeaderLabels({"Модуль Windhawk", "Категория", "Юзеры / ★", "Версия", "Действие"});
    m_catalogTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_catalogTable->horizontalHeader()->setStretchLastSection(false);
    m_catalogTable->horizontalHeader()->setMinimumSectionSize(44);
    m_catalogTable->setColumnWidth(0, 220);
    m_catalogTable->setColumnWidth(1, 145);
    m_catalogTable->setColumnWidth(2, 86);
    m_catalogTable->setColumnWidth(3, 70);
    m_catalogTable->setColumnWidth(4, 108);
    m_catalogTable->setMouseTracking(true);
    m_catalogTable->verticalHeader()->setVisible(false);
    m_catalogTable->verticalHeader()->setDefaultSectionSize(34);
    m_catalogTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_catalogTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_catalogTable->setStyleSheet(m_modsTable->styleSheet());
    catTabL->addWidget(m_catalogTable, 1);

    m_modsTabWidget->addTab(catalogTab, "🌐 Каталог Windhawk");
    rightModsL->addWidget(m_modsTabWidget, 1);
    m_modsMainSplitter->addWidget(rightModsPane);

    m_modsMainSplitter->setStretchFactor(0, 5);
    m_modsMainSplitter->setStretchFactor(1, 6);
    {
        QSettings spSt("StereoTipLab", "StereoTweaker");
        const QByteArray savedSplit = spSt.value("StereoMod/SplitterStateV2").toByteArray();
        if (!savedSplit.isEmpty()) m_modsMainSplitter->restoreState(savedSplit);
        else m_modsMainSplitter->setSizes({540, 560});
    }
    connect(m_modsMainSplitter, &QSplitter::splitterMoved, this, [this](int, int) {
        if (!m_modsMainSplitter) return;
        QSettings spSt("StereoTipLab", "StereoTweaker");
        spSt.setValue("StereoMod/SplitterStateV2", m_modsMainSplitter->saveState());
    });

    layout->addWidget(m_modsMainSplitter, 1);

    connect(m_catalogFilterCombo, &QComboBox::currentIndexChanged, this, [this]() { populateCatalogTable(); });
    connect(m_catalogRefreshBtn, &QPushButton::clicked, this, [this]() { loadWindhawkCatalogAsync(true); });
    connect(m_modsTabWidget, &QTabWidget::currentChanged, this, [this](int tabIdx) {
        if (tabIdx == 1 && m_catalogMods.isEmpty() && !m_catalogLoading) {
            loadWindhawkCatalogAsync(false);
        }
    });
    connect(m_catalogTable, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (row < 0) return;
        QTableWidgetItem* c = m_catalogTable->item(row, 0);
        if (c) rebuildCatalogModInspector(c->data(Qt::UserRole).toInt());
    });
    // Автообновление каталога Windhawk каждые 30 минут + мягкая фоновая предзагрузка через 2.5 сек
    QTimer::singleShot(2500, this, [this]() {
        if (m_catalogMods.isEmpty() && !m_catalogLoading) loadWindhawkCatalogAsync(false);
    });
    auto* catalogAutoTimer = new QTimer(page);
    connect(catalogAutoTimer, &QTimer::timeout, this, [this]() { loadWindhawkCatalogAsync(true); });
    catalogAutoTimer->start(30 * 60 * 1000);

    m_modsFeedbackLabel = new QLabel(page);
    m_modsFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 12px;");
    layout->addWidget(m_modsFeedbackLabel);

    connect(stopWhBtn, &QPushButton::clicked, this, [this]() {
        QString msg;
        bool ok = WindhawkBridge::stopWindhawk(&msg);
        updateWindhawkEngineBadge();
        QTimer::singleShot(900, this, [this]() {
            updateWindhawkEngineBadge();
            reloadModsTable();
        });
        m_modsFeedbackLabel->setStyleSheet(ok ? "color: #FCE100; font-size: 12px;" : "color: #FF99A4; font-size: 12px;");
        m_modsFeedbackLabel->setText(msg.isEmpty() ? "Движок Windhawk остановлен." : msg);
    });

    connect(restartExpBtn, &QPushButton::clicked, this, []() { ContextMenuEditor::restartExplorer(); });
    connect(m_modsCategoryCombo, &QComboBox::currentIndexChanged, this, [this]() {
        const QString curCat = m_modsCategoryCombo ? m_modsCategoryCombo->currentText() : QString("Все категории");
        for (PillExpandButton* b : m_modCatPillBtns) {
            if (!b) continue;
            b->setChecked(b->property("modCatName").toString() == curCat);
        }
        reloadModsTable();
        populateCatalogTable();
    });
    connect(m_modsStateFilterCombo, &QComboBox::currentIndexChanged, this, [this]() { reloadModsTable(); });
    connect(m_modsSortCombo, &QComboBox::currentIndexChanged, this, [this]() { reloadModsTable(); });
    connect(m_modsSearchEdit, &QLineEdit::textChanged, this, [this](const QString& txt) {
        if (!txt.trimmed().isEmpty() && m_catalogMods.isEmpty() && !m_catalogLoading) {
            loadWindhawkCatalogAsync(false);
        }
        reloadModsTable();
        populateCatalogTable();
        if (txt.trimmed().size() >= 2 && m_modsTabWidget && m_modsTabWidget->currentIndex() == 0 &&
            m_modsTable && m_modsTable->rowCount() == 0 && m_catalogTable && m_catalogTable->rowCount() > 0) {
            m_modsTabWidget->setCurrentIndex(1);
        }
    });
    connect(m_onlyFavoritesCheck, &QCheckBox::toggled, this, [this]() { reloadModsTable(); });

    m_modsTable->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_modsTable, &QTableWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QTableWidgetItem* it = m_modsTable->itemAt(pos);
        if (!it) return;
        QTableWidgetItem* c0 = m_modsTable->item(it->row(), 0);
        if (!c0) return;
        int idx = c0->data(Qt::UserRole).toInt();
        if (idx < 0 || idx >= m_mods.size()) return;
        const auto& m = m_mods[idx];
        showSendModToCategoryMenu(m.id, m.title, m.category, m_modsTable->viewport()->mapToGlobal(pos));
    });
    connect(m_modsTable, &QTableWidget::cellClicked, this, [this](int row, int col) {
        if (row < 0 || col != 3) return;
        QTableWidgetItem* c0 = m_modsTable->item(row, 0);
        if (!c0) return;
        int idx = c0->data(Qt::UserRole).toInt();
        if (idx < 0 || idx >= m_mods.size()) return;
        const auto& m = m_mods[idx];
        showSendModToCategoryMenu(m.id, m.title, m.category, QCursor::pos());
    });
    m_catalogTable->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_catalogTable, &QTableWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QTableWidgetItem* it = m_catalogTable->itemAt(pos);
        if (!it) return;
        QTableWidgetItem* c0 = m_catalogTable->item(it->row(), 0);
        if (!c0) return;
        int idx = c0->data(Qt::UserRole).toInt();
        if (idx < 0 || idx >= m_catalogMods.size()) return;
        const auto& cm = m_catalogMods[idx];
        const QString ov = WindhawkBridge::modCategoryOverride(cm.id);
        showSendModToCategoryMenu(cm.id, cm.name, ov.isEmpty() ? cm.category : ov, m_catalogTable->viewport()->mapToGlobal(pos));
    });

    connect(m_modsTable, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (row < 0) return;
        QTableWidgetItem* c = m_modsTable->item(row, 0);
        if (c) rebuildModInspectorWindow(c->data(Qt::UserRole).toInt());
    });

    connect(m_modsTable, &QTableWidget::cellChanged, this, [this](int row, int col) {
        if (row < 0) return;
        QTableWidgetItem* cell = m_modsTable->item(row, col);
        if (!cell) return;
        int idx = cell->data(Qt::UserRole).toInt();
        if (idx < 0 || idx >= m_mods.size()) return;
        if (col == 0) {
            QString err;
            bool enable = (cell->checkState() == Qt::Checked);
            if (!WindhawkBridge::setModEnabled(m_mods[idx], enable, &err)) {
                m_modsFeedbackLabel->setStyleSheet("color: #FF99A4; font-size: 12px;");
                m_modsFeedbackLabel->setText(err);
                reloadModsTable();
            } else {
                bool whRunning = WindhawkBridge::isWindhawkRunning();
                m_modsTable->blockSignals(true);
                if (QTableWidgetItem* stItem = m_modsTable->item(row, 4)) {
                    if (m_mods[idx].isEnabled) {
                        stItem->setText(whRunning ? "● Активен" : "○ Ожидает WH");
                        stItem->setForeground(whRunning ? QColor("#6CCB5F") : QColor("#FCE100"));
                    } else {
                        stItem->setText("Выключен");
                        stItem->setForeground(QColor(255, 255, 255, 130));
                    }
                }
                m_modsTable->blockSignals(false);
                m_modsFeedbackLabel->setStyleSheet(whRunning ? "color: #6CCB5F; font-size: 12px;" : "color: #FCE100; font-size: 12px;");
                m_modsFeedbackLabel->setText(QString("Мод «%1» %2 в Windhawk%3.")
                    .arg(m_mods[idx].title,
                         m_mods[idx].isEnabled ? "включён" : "выключен",
                         whRunning ? " (применено на лету)" : " — запустите Windhawk, чтобы увидеть эффект"));
            }
        } else if (col == 1) {
            WindhawkBridge::setModFavorite(m_mods[idx], cell->checkState() == Qt::Checked);
            if (m_onlyFavoritesCheck->isChecked()) reloadModsTable();
        }
    });

    return page;
}

void MainWindow::updateRestoreLastModsButton() {
    if (!m_restoreLastModsBtn) return;
    int count = WindhawkBridge::lastEnabledModIds().size();
    m_restoreLastModsBtn->setEnabled(count > 0);
    m_restoreLastModsBtn->setText(count > 0
        ? QString("Вернуть последние (%1)").arg(count)
        : "Вернуть последние");
}

void MainWindow::applyCompactViewState() {
    if (m_modsTable) {
        m_modsTable->verticalHeader()->setDefaultSectionSize(m_compactView ? 24 : 33);
    }
    if (m_builtinAppsTable) {
        m_builtinAppsTable->verticalHeader()->setDefaultSectionSize(m_compactView ? 25 : 34);
    }
    if (m_uninstTable) {
        m_uninstTable->verticalHeader()->setDefaultSectionSize(m_compactView ? 24 : 32);
    }
    if (m_startupTable) {
        m_startupTable->verticalHeader()->setDefaultSectionSize(m_compactView ? 24 : 32);
    }
    if (m_servicesTable) {
        m_servicesTable->verticalHeader()->setDefaultSectionSize(m_compactView ? 24 : 32);
    }
    if (m_cleanupTable) {
        m_cleanupTable->verticalHeader()->setDefaultSectionSize(m_compactView ? 24 : 32);
    }
    if (m_processTable) {
        m_processTable->verticalHeader()->setDefaultSectionSize(m_compactView ? 24 : 30);
    }
    if (m_wuTable) {
        m_wuTable->verticalHeader()->setDefaultSectionSize(m_compactView ? 24 : 31);
    }
    if (m_recSoftTable) {
        m_recSoftTable->verticalHeader()->setDefaultSectionSize(m_compactView ? 24 : 32);
    }
    if (m_modsRecDescLbl) {
        m_modsRecDescLbl->setVisible(!m_compactView);
    }
    reloadSystemTweaksList();
}

void MainWindow::updateWindhawkEngineBadge() {
    if (!m_whEngineStatusLbl) return;
    bool installed = WindhawkBridge::isWindhawkInstalled();
    bool running = WindhawkBridge::isWindhawkRunning();
    if (m_whIconBtn) {
        QString whPath = WindhawkBridge::windhawkExecutablePath();
        QIcon whIcon;
        if (!whPath.isEmpty() && QFileInfo::exists(whPath)) {
            static QFileIconProvider iconProv;
            whIcon = iconProv.icon(QFileInfo(whPath));
        }
        if (whIcon.isNull()) {
            whIcon = makeFluentGlyphIcon("\uE945", running ? QColor("#6CCB5F") : (installed ? QColor("#FCE100") : QColor("#B4A0FF")));
        }
        m_whIconBtn->setIcon(whIcon);
        if (!installed) {
            m_whIconBtn->setStyleSheet("QPushButton{background:rgba(255,110,125,0.16);border:1.5px solid rgba(255,110,125,0.55);border-radius:8px;padding:3px;}QPushButton:hover{background:rgba(255,110,125,0.28);}");
            m_whIconBtn->setToolTip("Windhawk не установлен — нажмите, чтобы скачать с windhawk.net");
        } else if (running) {
            m_whIconBtn->setStyleSheet("QPushButton{background:rgba(108,203,95,0.18);border:1.5px solid rgba(108,203,95,0.65);border-radius:8px;padding:3px;}QPushButton:hover{background:rgba(108,203,95,0.32);}");
            m_whIconBtn->setToolTip("Windhawk запущен — нажмите, чтобы открыть окно Windhawk");
        } else {
            m_whIconBtn->setStyleSheet("QPushButton{background:rgba(252,225,0,0.15);border:1.5px solid rgba(252,225,0,0.58);border-radius:8px;padding:3px;}QPushButton:hover{background:rgba(252,225,0,0.28);}");
            m_whIconBtn->setToolTip("Windhawk остановлен — нажмите, чтобы запустить Windhawk");
        }
    }
    if (!installed) {
        m_whEngineStatusLbl->setStyleSheet("color: #FF99A4; font-size: 12px; font-weight: 600; border: none; background: transparent;");
        m_whEngineStatusLbl->setText("Windhawk не установлен — нажмите на иконку слева для загрузки");
    } else if (running) {
        m_whEngineStatusLbl->setStyleSheet("color: #6CCB5F; font-size: 12px; font-weight: 600; border: none; background: transparent;");
        m_whEngineStatusLbl->setText("Windhawk запущен и активен");
    } else {
        m_whEngineStatusLbl->setStyleSheet("color: #FCE100; font-size: 12px; font-weight: 600; border: none; background: transparent;");
        m_whEngineStatusLbl->setText("Windhawk остановлен — нажмите на иконку слева для запуска");
    }
}

void MainWindow::rebuildModCategoryRail() {
    if (!m_modCatRailLayout || !m_modCatRailHost) return;
    m_modCatPillBtns.clear();
    while (QLayoutItem* item = m_modCatRailLayout->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }

    const QString curCat = m_modsCategoryCombo ? m_modsCategoryCombo->currentText() : QString("Все категории");

    // 1. Все моды
    auto* allBtn = new PillExpandButton(makeFluentGlyphIcon("\uE71D", QColor("#60CDFF")), "Все моды", QColor("#60CDFF"), m_modCatRailHost);
    allBtn->setCompactHeight(38);
    allBtn->setCheckable(true);
    allBtn->setChecked(curCat.isEmpty() || curCat == "Все категории");
    allBtn->setProperty("modCatName", QString("Все категории"));
    allBtn->setToolTip("Показать все установленные моды");
    connect(allBtn, &QAbstractButton::clicked, this, [this]() {
        if (m_modsCategoryCombo) m_modsCategoryCombo->setCurrentIndex(0);
    });
    m_modCatRailLayout->addWidget(allBtn, 0, Qt::AlignVCenter);
    m_modCatPillBtns.append(allBtn);

    // 2. Пользовательские и стандартные категории (кругляшки, раздвигающиеся при наведении)
    const auto cats = WindhawkBridge::loadModCategories();
    for (const auto& def : cats) {
        const QColor accent(def.colorHex.isEmpty() ? "#60CDFF" : def.colorHex);
        auto* cb = new PillExpandButton(makeCategorySpecIcon(def.iconSpec, accent), def.name, accent, m_modCatRailHost);
        cb->setCompactHeight(38);
        cb->setCheckable(true);
        cb->setChecked(curCat == def.name);
        cb->setProperty("modCatName", def.name);
        cb->setProperty("modCatId", def.id);
        cb->setToolTip(QString("%1\nЛКМ — фильтр по категории • ПКМ — изменить иконку, цвет, название или удалить").arg(def.name));
        connect(cb, &QAbstractButton::clicked, this, [this, catName = def.name]() {
            if (!m_modsCategoryCombo) return;
            int idx = m_modsCategoryCombo->findText(catName);
            if (idx >= 0) m_modsCategoryCombo->setCurrentIndex(idx);
        });
        cb->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(cb, &QWidget::customContextMenuRequested, this, [this, def, cb](const QPoint& p) {
            QMenu menu(this);
            menu.setStyleSheet(
                "QMenu{background:#182032;color:#FFFFFF;border:1px solid rgba(96,205,255,0.38);border-radius:8px;padding:4px;}"
                "QMenu::item{padding:6px 14px;border-radius:5px;font-size:12px;}"
                "QMenu::item:selected{background:rgba(96,205,255,0.24);}"
            );
            QAction* editAct = menu.addAction("✏ Изменить иконку, название и цвет…");
            QAction* newAct = menu.addAction("➕ Добавить новую категорию…");
            menu.addSeparator();
            QAction* delAct = menu.addAction("🗑 Удалить категорию");
            QAction* resetAct = menu.addAction("↺ Сбросить категории по умолчанию");

            QAction* chosen = menu.exec(cb->mapToGlobal(p));
            if (chosen == editAct) {
                openModCategoryDialog(def.id);
            } else if (chosen == newAct) {
                openModCategoryDialog();
            } else if (chosen == delAct) {
                auto allCats = WindhawkBridge::loadModCategories();
                if (allCats.size() <= 1) {
                    QMessageBox::information(this, "Категории Stereo Mod", "Нельзя удалить последнюю категорию.");
                    return;
                }
                if (QMessageBox::question(this, "Удалить категорию",
                    QString("Удалить категорию «%1»?\nМоды из неё не удалятся — они вернутся в общий список.").arg(def.name),
                    QMessageBox::Yes | QMessageBox::No) == QMessageBox::Yes) {
                    allCats.erase(std::remove_if(allCats.begin(), allCats.end(),
                        [&](const ModCategoryDef& c) { return c.id == def.id; }), allCats.end());
                    WindhawkBridge::saveModCategories(allCats);
                    syncModCategoryComboAndRail("Все категории");
                }
            } else if (chosen == resetAct) {
                if (QMessageBox::question(this, "Сброс категорий",
                    "Вернуть стандартный набор категорий Stereo Mod?",
                    QMessageBox::Yes | QMessageBox::No) == QMessageBox::Yes) {
                    WindhawkBridge::resetModCategoriesToDefault();
                    syncModCategoryComboAndRail("Все категории");
                }
            }
        });
        m_modCatRailLayout->addWidget(cb, 0, Qt::AlignVCenter);
        m_modCatPillBtns.append(cb);
    }

    // 3. Кнопка «+ Новая категория» — тоже кругляшок, раздвигающийся при наведении
    auto* addCatBtn = new PillExpandButton(makeFluentGlyphIcon("\uE710", QColor("#24D37F")), "Новая категория", QColor("#24D37F"), m_modCatRailHost);
    addCatBtn->setCompactHeight(38);
    addCatBtn->setToolTip("Создать новую категорию с выбором иконки, названия и цвета");
    connect(addCatBtn, &QAbstractButton::clicked, this, [this]() {
        openModCategoryDialog();
    });
    m_modCatRailLayout->addWidget(addCatBtn, 0, Qt::AlignVCenter);

    m_modCatRailLayout->addStretch();
}

void MainWindow::syncModCategoryComboAndRail(const QString& selectCatName) {
    if (m_modsCategoryCombo) {
        const QString target = selectCatName.isEmpty() ? m_modsCategoryCombo->currentText() : selectCatName;
        m_modsCategoryCombo->blockSignals(true);
        m_modsCategoryCombo->clear();
        m_modsCategoryCombo->addItems(WindhawkBridge::categories());
        int idx = m_modsCategoryCombo->findText(target);
        m_modsCategoryCombo->setCurrentIndex(idx >= 0 ? idx : 0);
        m_modsCategoryCombo->blockSignals(false);
    }
    rebuildModCategoryRail();
    reloadModsTable();
    populateCatalogTable();
}

void MainWindow::openModCategoryDialog(const QString& editCatId, const QString& autoAssignModId) {
    auto cats = WindhawkBridge::loadModCategories();
    int editIdx = -1;
    for (int i = 0; i < cats.size(); ++i) {
        if (!editCatId.isEmpty() && cats[i].id == editCatId) {
            editIdx = i;
            break;
        }
    }
    const bool isEdit = (editIdx >= 0);

    QDialog dlg(this);
    dlg.setWindowTitle(isEdit ? "Редактировать категорию Stereo Mod" : "Новая категория Stereo Mod");
    dlg.setMinimumWidth(520);
    dlg.setStyleSheet(
        "QDialog{background:#121826;color:#FFFFFF;}"
        "QLabel{color:#E2ECF8;font-size:12px;}"
        "QLineEdit{background:rgba(255,255,255,0.08);color:#FFFFFF;border:1px solid rgba(96,205,255,0.35);border-radius:7px;padding:6px 10px;font-size:12.5px;}"
        "QPushButton{background:rgba(255,255,255,0.08);color:#FFFFFF;border:1px solid rgba(255,255,255,0.18);border-radius:7px;padding:6px 12px;font-size:12px;}"
        "QPushButton:hover{background:rgba(96,205,255,0.22);border-color:rgba(96,205,255,0.55);}"
    );
    auto* lay = new QVBoxLayout(&dlg);
    lay->setContentsMargins(16, 14, 16, 14);
    lay->setSpacing(10);

    QString curName = isEdit ? cats[editIdx].name : QString();
    QString curIcon = isEdit ? cats[editIdx].iconSpec : QString("\uE734");
    QColor curColor(isEdit && !cats[editIdx].colorHex.isEmpty() ? cats[editIdx].colorHex : "#60CDFF");

    // Живой предпросмотр кругляшка
    auto* prevRow = new QHBoxLayout();
    auto* prevLbl = new QLabel("Предпросмотр кругляшка (наведите курсор):", &dlg);
    prevLbl->setStyleSheet("color:#9BB4D4;font-size:11.5px;");
    auto* previewPill = new PillExpandButton(makeCategorySpecIcon(curIcon, curColor), curName.isEmpty() ? "Моя категория" : curName, curColor, &dlg);
    previewPill->setCompactHeight(40);
    prevRow->addWidget(prevLbl);
    prevRow->addSpacing(8);
    prevRow->addWidget(previewPill);
    prevRow->addStretch();
    lay->addLayout(prevRow);

    auto updatePreview = [&]() {
        previewPill->setIcon(makeCategorySpecIcon(curIcon, curColor));
        previewPill->setAccentColor(curColor);
        const QString lbl = curName.trimmed().isEmpty() ? "Моя категория" : curName.trimmed();
        previewPill->setText(lbl);
        previewPill->setToolTip(lbl);
        previewPill->update();
    };

    // Название категории
    auto* nameEdit = new QLineEdit(curName, &dlg);
    nameEdit->setPlaceholderText("Например: Эффекты стекла, Игры, Панель задач, Избранные…");
    connect(nameEdit, &QLineEdit::textChanged, &dlg, [&](const QString& t) {
        curName = t;
        updatePreview();
    });
    lay->addWidget(new QLabel("Название категории:", &dlg));
    lay->addWidget(nameEdit);

    // Выбор цвета
    lay->addWidget(new QLabel("Цвет кругляшка и иконки:", &dlg));
    auto* colorRow = new QHBoxLayout();
    colorRow->setSpacing(6);
    const QStringList presetColors = {
        "#60CDFF", "#B4A0FF", "#24D37F", "#FCE100",
        "#FF99A4", "#FB923C", "#38BDF8", "#F472B6",
        "#A3E635", "#F87171", "#2DD4BF", "#E2E8F0"
    };
    auto* customColorBtn = new QPushButton("🎨 Свой цвет…", &dlg);
    customColorBtn->setCursor(Qt::PointingHandCursor);
    for (const QString& hex : presetColors) {
        auto* sw = new QPushButton(&dlg);
        sw->setFixedSize(26, 26);
        sw->setCursor(Qt::PointingHandCursor);
        sw->setToolTip(hex);
        sw->setStyleSheet(QString("QPushButton{background:%1;border:2px solid rgba(255,255,255,0.35);border-radius:13px;}QPushButton:hover{border:2px solid #FFFFFF;}").arg(hex));
        connect(sw, &QPushButton::clicked, &dlg, [&, hex]() {
            curColor = QColor(hex);
            updatePreview();
        });
        colorRow->addWidget(sw);
    }
    connect(customColorBtn, &QPushButton::clicked, &dlg, [&]() {
        QColor c = QColorDialog::getColor(curColor, &dlg, "Выберите цвет категории");
        if (c.isValid()) {
            curColor = c;
            updatePreview();
        }
    });
    colorRow->addWidget(customColorBtn);
    colorRow->addStretch();
    lay->addLayout(colorRow);

    // Выбор иконки (Fluent-глифы + эмодзи + свой файл)
    lay->addWidget(new QLabel("Иконка категории (нажмите или введите любой эмодзи / выберите файл):", &dlg));
    const QStringList iconChoices = {
        "\uE75B", "\uE770", "\uE713", "\uE8B7", "\uE737", "\uE91B", "\uE7C4", "\uE950",
        "\uE734", "\uE790", "\uE7FC", "\uE8D6", "\uE767", "\uE945", "\uE774", "\uE756",
        "🔥", "⚡", "✨", "🎨", "🎮", "🎵", "💎", "🚀",
        "🛡", "⚙", "📁", "🖥", "🌟", "❤", "🧩", "🔮"
    };
    auto* iconGrid = new QGridLayout();
    iconGrid->setSpacing(5);
    auto* customIconEdit = new QLineEdit(curIcon, &dlg);
    customIconEdit->setPlaceholderText("Свой эмодзи, символ или путь file:...");
    for (int i = 0; i < iconChoices.size(); ++i) {
        const QString ic = iconChoices[i];
        auto* ib = new QPushButton(&dlg);
        ib->setFixedSize(36, 34);
        ib->setCursor(Qt::PointingHandCursor);
        ib->setIcon(makeCategorySpecIcon(ic, QColor("#E8F2FF")));
        ib->setIconSize(QSize(20, 20));
        connect(ib, &QPushButton::clicked, &dlg, [&, ic]() {
            curIcon = ic;
            customIconEdit->setText(ic);
            updatePreview();
        });
        iconGrid->addWidget(ib, i / 8, i % 8);
    }
    lay->addLayout(iconGrid);

    auto* customIconRow = new QHBoxLayout();
    connect(customIconEdit, &QLineEdit::textChanged, &dlg, [&](const QString& t) {
        if (!t.trimmed().isEmpty()) {
            curIcon = t.trimmed();
            updatePreview();
        }
    });
    auto* pickFileBtn = new QPushButton("🖼 Из файла (.png/.ico)…", &dlg);
    pickFileBtn->setCursor(Qt::PointingHandCursor);
    connect(pickFileBtn, &QPushButton::clicked, &dlg, [&]() {
        QString fp = QFileDialog::getOpenFileName(&dlg, "Выберите иконку категории", QString(), "Изображения (*.png *.ico *.svg *.jpg)");
        if (!fp.isEmpty()) {
            curIcon = "file:" + fp;
            customIconEdit->setText(curIcon);
            updatePreview();
        }
    });
    customIconRow->addWidget(customIconEdit, 1);
    customIconRow->addWidget(pickFileBtn);
    lay->addLayout(customIconRow);

    // Кнопки сохранения / удаления / отмены
    auto* btnRow = new QHBoxLayout();
    if (isEdit && cats.size() > 1) {
        auto* delBtn = new QPushButton("🗑 Удалить", &dlg);
        delBtn->setCursor(Qt::PointingHandCursor);
        delBtn->setStyleSheet("QPushButton{background:rgba(255,100,120,0.18);color:#FF99A4;border:1px solid rgba(255,100,120,0.45);border-radius:7px;padding:6px 12px;font-weight:600;}QPushButton:hover{background:rgba(255,100,120,0.34);color:#FFFFFF;}");
        connect(delBtn, &QPushButton::clicked, &dlg, [&]() {
            if (QMessageBox::question(&dlg, "Удалить категорию",
                QString("Удалить категорию «%1»?").arg(cats[editIdx].name),
                QMessageBox::Yes | QMessageBox::No) == QMessageBox::Yes) {
                cats.removeAt(editIdx);
                WindhawkBridge::saveModCategories(cats);
                syncModCategoryComboAndRail("Все категории");
                dlg.reject();
            }
        });
        btnRow->addWidget(delBtn);
    }
    btnRow->addStretch();
    auto* cancelBtn = new QPushButton("Отмена", &dlg);
    auto* okBtn = new QPushButton(isEdit ? "✓ Сохранить категорию" : "➕ Создать категорию", &dlg);
    okBtn->setCursor(Qt::PointingHandCursor);
    okBtn->setStyleSheet("QPushButton{background:#60CDFF;color:#061320;border:none;border-radius:7px;padding:7px 16px;font-weight:700;}QPushButton:hover{background:#85DBFF;}");
    connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(okBtn, &QPushButton::clicked, &dlg, [&]() {
        const QString finalName = nameEdit->text().trimmed();
        if (finalName.isEmpty()) {
            QMessageBox::warning(&dlg, "Категория", "Введите название категории.");
            return;
        }
        if (finalName == "Все категории") {
            QMessageBox::warning(&dlg, "Категория", "Название «Все категории» зарезервировано.");
            return;
        }
        if (isEdit) {
            const QString oldName = cats[editIdx].name;
            cats[editIdx].name = finalName;
            cats[editIdx].iconSpec = curIcon.isEmpty() ? QString("\uE950") : curIcon;
            cats[editIdx].colorHex = curColor.name();
            WindhawkBridge::saveModCategories(cats);
            if (oldName != finalName) {
                // Переносим все привязанные моды со старого имени на новое
                QSettings st("StereoTipLab", "StereoTweaker");
                st.beginGroup("ModCategoryOverrides");
                const QStringList keys = st.childKeys();
                for (const QString& k : keys) {
                    if (st.value(k).toString() == oldName) {
                        st.setValue(k, finalName);
                    }
                }
                st.endGroup();
                st.sync();
            }
        } else {
            ModCategoryDef nd;
            nd.id = QString("custom_%1").arg(QDateTime::currentMSecsSinceEpoch());
            nd.name = finalName;
            nd.iconSpec = curIcon.isEmpty() ? QString("\uE734") : curIcon;
            nd.colorHex = curColor.name();
            nd.isBuiltin = false;
            cats.append(nd);
            WindhawkBridge::saveModCategories(cats);
        }
        if (!autoAssignModId.isEmpty()) {
            WindhawkBridge::setModCategoryOverride(autoAssignModId, finalName);
        }
        syncModCategoryComboAndRail();
        if (m_modsFeedbackLabel) {
            m_modsFeedbackLabel->setStyleSheet("color:#6CCB5F;font-size:12px;");
            m_modsFeedbackLabel->setText(isEdit
                ? QString("Категория «%1» обновлена.").arg(finalName)
                : QString("Создана категория «%1» и добавлена в панель кругляшков.").arg(finalName));
        }
        dlg.accept();
    });
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(okBtn);
    lay->addLayout(btnRow);

    dlg.exec();
}

void MainWindow::showSendModToCategoryMenu(const QString& modId, const QString& modTitle, const QString& currentCat, const QPoint& globalPos) {
    if (modId.isEmpty()) return;
    QMenu menu(this);
    menu.setStyleSheet(
        "QMenu{background:#161E30;color:#FFFFFF;border:1px solid rgba(96,205,255,0.42);border-radius:9px;padding:5px;}"
        "QMenu::item{padding:6px 14px;border-radius:6px;font-size:12px;}"
        "QMenu::item:selected{background:rgba(96,205,255,0.24);}"
        "QMenu::separator{height:1px;background:rgba(255,255,255,0.12);margin:4px 8px;}"
    );
    QAction* hdr = menu.addAction(QString("📁 Отправить «%1» в категорию:").arg(modTitle.left(34)));
    hdr->setEnabled(false);
    menu.addSeparator();

    const auto cats = WindhawkBridge::loadModCategories();
    for (const auto& c : cats) {
        const QColor col(c.colorHex.isEmpty() ? "#60CDFF" : c.colorHex);
        const QString lbl = (c.name == currentCat) ? ("✓ " + c.name) : c.name;
        QAction* act = menu.addAction(makeCategorySpecIcon(c.iconSpec, col), lbl);
        connect(act, &QAction::triggered, this, [this, modId, modTitle, catName = c.name]() {
            WindhawkBridge::setModCategoryOverride(modId, catName);
            reloadModsTable();
            populateCatalogTable();
            if (m_modsFeedbackLabel) {
                m_modsFeedbackLabel->setStyleSheet("color:#6CCB5F;font-size:12px;");
                m_modsFeedbackLabel->setText(QString("Мод «%1» отправлен в категорию «%2».").arg(modTitle, catName));
            }
        });
    }
    menu.addSeparator();
    QAction* createAct = menu.addAction(makeFluentGlyphIcon("\uE710", QColor("#24D37F")), "Создать новую категорию и отправить туда…");
    connect(createAct, &QAction::triggered, this, [this, modId]() {
        openModCategoryDialog(QString(), modId);
    });
    QAction* resetAct = menu.addAction(makeFluentGlyphIcon("\uE7A7", QColor("#FCE100")), "Сбросить категорию по умолчанию");
    connect(resetAct, &QAction::triggered, this, [this, modId, modTitle]() {
        WindhawkBridge::setModCategoryOverride(modId, QString());
        reloadModsTable();
        populateCatalogTable();
        if (m_modsFeedbackLabel) {
            m_modsFeedbackLabel->setStyleSheet("color:#FCE100;font-size:12px;");
            m_modsFeedbackLabel->setText(QString("Для мода «%1» возвращена категория по умолчанию.").arg(modTitle));
        }
    });

    menu.exec(globalPos);
}

void MainWindow::openModConflictsDialog() {
    QDialog dlg(this);
    dlg.setWindowTitle("Диагностика и конфликты модов Windhawk");
    dlg.setMinimumSize(720, 520);
    dlg.setStyleSheet(
        "QDialog{background:#101624;color:#FFFFFF;}"
        "QLabel{color:#E4EEF8;font-size:12px;}"
        "QScrollArea{background:transparent;border:none;}"
        "QPushButton{background:rgba(255,255,255,0.08);color:#FFFFFF;border:1px solid rgba(255,255,255,0.18);border-radius:7px;padding:6px 12px;font-size:12px;}"
        "QPushButton:hover{background:rgba(96,205,255,0.22);border-color:rgba(96,205,255,0.55);}"
    );
    auto* root = new QVBoxLayout(&dlg);
    root->setContentsMargins(16, 14, 16, 14);
    root->setSpacing(10);

    auto* hdr = new QLabel(
        "<b style='font-size:15px;color:#FFFFFF;'>🛡 Проверка конфликтов и привязки модов Windhawk</b><br>"
        "<span style='color:#9BB4D4;font-size:12px;'>Сканирует все включённые моды в реестре Windhawk, находит сломанные привязки процессов, дубликаты и прямые XAML/DWM-конфликты.</span>",
        &dlg);
    hdr->setWordWrap(true);
    root->addWidget(hdr);

    auto* topActions = new QHBoxLayout();
    auto* summaryLbl = new QLabel(&dlg);
    summaryLbl->setStyleSheet("color:#60CDFF;font-size:12px;font-weight:600;");
    auto* repairAllBtn = new QPushButton("🔧 Починить привязки", &dlg);
    repairAllBtn->setCursor(Qt::PointingHandCursor);
    repairAllBtn->setStyleSheet("QPushButton{background:rgba(36,211,127,0.20);color:#8AF0B8;border:1px solid rgba(36,211,127,0.55);border-radius:7px;padding:6px 12px;font-weight:700;}QPushButton:hover{background:rgba(36,211,127,0.35);color:#FFFFFF;}");
    auto* restartStartBtn = new QPushButton("🔄 Перезапустить «Пуск»", &dlg);
    restartStartBtn->setCursor(Qt::PointingHandCursor);
    restartStartBtn->setToolTip("Мягко перезапускает StartMenuExperienceHost.exe, чтобы темы меню «Пуск» применились мгновенно");
    auto* rescanBtn = new QPushButton("↻ Пересканировать", &dlg);
    rescanBtn->setCursor(Qt::PointingHandCursor);
    topActions->addWidget(summaryLbl, 1);
    topActions->addWidget(repairAllBtn);
    topActions->addWidget(restartStartBtn);
    topActions->addWidget(rescanBtn);
    root->addLayout(topActions);

    auto* scroll = new QScrollArea(&dlg);
    scroll->setWidgetResizable(true);
    auto* host = new QWidget(scroll);
    host->setStyleSheet("background:transparent;");
    auto* listLay = new QVBoxLayout(host);
    listLay->setContentsMargins(2, 2, 6, 2);
    listLay->setSpacing(9);
    scroll->setWidget(host);
    root->addWidget(scroll, 1);

    std::function<void()> rebuildList;
    rebuildList = [&]() {
        while (QLayoutItem* ch = listLay->takeAt(0)) {
            if (QWidget* w = ch->widget()) { w->hide(); w->deleteLater(); }
            delete ch;
        }
        const auto issues = WindhawkBridge::analyzeModConflicts();
        int brokenCnt = 0, critCnt = 0, warnCnt = 0;
        for (const auto& is : issues) {
            if (is.severity == "broken") ++brokenCnt;
            else if (is.severity == "critical") ++critCnt;
            else ++warnCnt;
        }
        if (issues.isEmpty()) {
            summaryLbl->setStyleSheet("color:#6CCB5F;font-size:12.5px;font-weight:700;");
            summaryLbl->setText("✓ Конфликтов и сломанных привязок не обнаружено!");
            auto* okCard = new QFrame(host);
            okCard->setStyleSheet("QFrame{background:rgba(36,211,127,0.10);border:1px solid rgba(36,211,127,0.38);border-radius:10px;}");
            auto* ol = new QVBoxLayout(okCard);
            ol->setContentsMargins(14, 12, 14, 12);
            auto* olbl = new QLabel("Все включённые моды Windhawk зарегистрированы корректно и не имеют известных прямых конфликтов.", okCard);
            olbl->setWordWrap(true);
            olbl->setStyleSheet("color:#C7F9DD;font-size:12.5px;border:none;background:transparent;");
            ol->addWidget(olbl);
            listLay->addWidget(okCard);
            listLay->addStretch();
            return;
        }

        summaryLbl->setStyleSheet("color:#FCE100;font-size:12px;font-weight:700;");
        summaryLbl->setText(QString("Найдено проблем: %1 (сломанных: %2 • конфликтов: %3 • предупреждений: %4)")
                                .arg(issues.size()).arg(brokenCnt).arg(critCnt).arg(warnCnt));

        for (const auto& iss : issues) {
            QString borderCol = (iss.severity == "critical") ? "rgba(255,105,125,0.55)"
                                : (iss.severity == "broken" ? "rgba(251,146,60,0.60)" : "rgba(252,225,0,0.45)");
            QString bgCol = (iss.severity == "critical") ? "rgba(255,105,125,0.09)"
                            : (iss.severity == "broken" ? "rgba(251,146,60,0.10)" : "rgba(252,225,0,0.07)");
            QString badge = (iss.severity == "critical") ? "🔴 КОНФЛИКТ"
                            : (iss.severity == "broken" ? "🟠 НЕ ПРИМЕНЯЕТСЯ" : "🟡 ВНИМАНИЕ");
            QString badgeCol = (iss.severity == "critical") ? "#FF99A4"
                               : (iss.severity == "broken" ? "#FDBA74" : "#FCE100");

            auto* card = new QFrame(host);
            card->setStyleSheet(QString("QFrame{background:%1;border:1px solid %2;border-radius:10px;}QLabel{border:none;background:transparent;}").arg(bgCol, borderCol));
            auto* cl = new QVBoxLayout(card);
            cl->setContentsMargins(12, 10, 12, 10);
            cl->setSpacing(6);

            auto* headLbl = new QLabel(
                QString("<span style='color:%1;font-weight:700;'>%2</span>  •  <b style='color:#FFFFFF;font-size:13px;'>%3</b><br>"
                        "<span style='color:#9BB4D4;font-size:11.5px;'>Моды: <code>%4</code>  |  Процесс: <code>%5</code></span>")
                    .arg(badgeCol, badge, iss.title.toHtmlEscaped(),
                         iss.modIds.join(", ").toHtmlEscaped(),
                         iss.processName.toHtmlEscaped()),
                card);
            headLbl->setWordWrap(true);
            cl->addWidget(headLbl);

            auto* expLbl = new QLabel("<b>Причина:</b> " + iss.explanation.toHtmlEscaped(), card);
            expLbl->setWordWrap(true);
            expLbl->setStyleSheet("color:#DCE8F7;font-size:12px;");
            cl->addWidget(expLbl);

            auto* recLbl = new QLabel("<b>Рекомендация:</b> " + iss.recommendation.toHtmlEscaped(), card);
            recLbl->setWordWrap(true);
            recLbl->setStyleSheet("color:#A7F3D0;font-size:12px;");
            cl->addWidget(recLbl);

            auto* actRow = new QHBoxLayout();
            actRow->setSpacing(8);
            if (iss.canAutoRepair) {
                auto* fixBtn = new QPushButton("🔧 Починить привязку сейчас", card);
                fixBtn->setCursor(Qt::PointingHandCursor);
                fixBtn->setStyleSheet("QPushButton{background:#24D37F;color:#052113;border:none;border-radius:7px;padding:5px 12px;font-weight:700;}QPushButton:hover{background:#4ADE80;}");
                connect(fixBtn, &QPushButton::clicked, &dlg, [&]() {
                    QString sum;
                    WindhawkBridge::repairBrokenModRegistries(&sum);
                    if (m_modsFeedbackLabel) {
                        m_modsFeedbackLabel->setStyleSheet("color:#6CCB5F;font-size:12px;");
                        m_modsFeedbackLabel->setText(sum);
                    }
                    reloadModsTable();
                    rebuildList();
                });
                actRow->addWidget(fixBtn);
            }
            if (!iss.disableModId.isEmpty()) {
                auto* disBtn = new QPushButton(QString("⏸ Отключить «%1»").arg(iss.disableModId), card);
                disBtn->setCursor(Qt::PointingHandCursor);
                disBtn->setStyleSheet("QPushButton{background:rgba(255,110,125,0.22);color:#FFC0C8;border:1px solid rgba(255,110,125,0.55);border-radius:7px;padding:5px 12px;font-weight:600;}QPushButton:hover{background:rgba(255,110,125,0.40);color:#FFFFFF;}");
                const QString targetDisId = iss.disableModId;
                connect(disBtn, &QPushButton::clicked, &dlg, [&, targetDisId]() {
                    SystemModItem tmp;
                    tmp.id = targetDisId;
                    tmp.windhawkModId = targetDisId;
                    QString err;
                    if (!WindhawkBridge::setModEnabled(tmp, false, &err)) {
                        QMessageBox::warning(&dlg, "Отключение мода", err.isEmpty() ? "Не удалось отключить мод (нужны права администратора)." : err);
                        return;
                    }
                    reloadModsTable();
                    rebuildList();
                });
                actRow->addWidget(disBtn);

                if (iss.severity == "broken") {
                    auto* delBtn = new QPushButton(QString("🗑 Удалить ключ «%1»").arg(iss.disableModId), card);
                    delBtn->setCursor(Qt::PointingHandCursor);
                    connect(delBtn, &QPushButton::clicked, &dlg, [&, targetDisId]() {
                        QString err;
                        if (!WindhawkBridge::uninstallMod(targetDisId, &err)) {
                            QMessageBox::warning(&dlg, "Удаление", err);
                            return;
                        }
                        reloadModsTable();
                        rebuildList();
                    });
                    actRow->addWidget(delBtn);
                }
            }
            actRow->addStretch();
            cl->addLayout(actRow);
            listLay->addWidget(card);
        }
        listLay->addStretch();
    };

    connect(repairAllBtn, &QPushButton::clicked, &dlg, [&]() {
        QString sum;
        int n = WindhawkBridge::repairBrokenModRegistries(&sum);
        QMessageBox::information(&dlg, "Починка привязок Windhawk", sum);
        if (n > 0) reloadModsTable();
        rebuildList();
    });
    connect(restartStartBtn, &QPushButton::clicked, &dlg, [&]() {
        WindhawkBridge::restartStartMenuHost();
        if (m_modsFeedbackLabel) {
            m_modsFeedbackLabel->setStyleSheet("color:#6CCB5F;font-size:12px;");
            m_modsFeedbackLabel->setText("StartMenuExperienceHost.exe перезапущен — откройте меню «Пуск», чтобы увидеть стиль.");
        }
    });
    connect(rescanBtn, &QPushButton::clicked, &dlg, [&]() { rebuildList(); });

    rebuildList();

    auto* closeRow = new QHBoxLayout();
    closeRow->addStretch();
    auto* closeBtn = new QPushButton("Закрыть", &dlg);
    closeBtn->setCursor(Qt::PointingHandCursor);
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    closeRow->addWidget(closeBtn);
    root->addLayout(closeRow);

    dlg.exec();
}

void MainWindow::reloadModsTable() {
    if (!m_modsTable) return;
    WindhawkBridge::repairBrokenModRegistries();
    updateWindhawkEngineBadge();
    m_mods = WindhawkBridge::loadMods();

    bool onlyFav = m_onlyFavoritesCheck && m_onlyFavoritesCheck->isChecked();
    const bool onlyOsCompat = m_modsOsCompatOnlyCheck && m_modsOsCompatOnlyCheck->isChecked();
    const WinOsDetails curOs = WinVersionInfo::current();
    QString selectedCat = m_modsCategoryCombo ? m_modsCategoryCombo->currentText() : QString("Все категории");
    int stateFilter = m_modsStateFilterCombo ? m_modsStateFilterCombo->currentIndex() : 0;
    int sortMode = m_modsSortCombo ? m_modsSortCombo->currentIndex() : 0;
    QString query = m_modsSearchEdit ? m_modsSearchEdit->text().trimmed() : QString();

    int totalInstalled = 0;
    auto collectInstalled = [&](bool ignoreCategory) {
        QVector<int> res;
        for (int i = 0; i < m_mods.size(); ++i) {
            const auto& m = m_mods[i];
            if (!m.isInstalled) continue;
            if (!ignoreCategory) ++totalInstalled;
            if (onlyFav && !m.isFavorite) continue;
            if (onlyOsCompat) {
                if (m.osCompat == "win11" && !curOs.isWin11()) continue;
                if (m.osCompat == "win10" && !curOs.isWin10()) continue;
            }
            const QString ovCat = WindhawkBridge::modCategoryOverride(m.id);
            const QString effCat = ovCat.isEmpty() ? m.category : ovCat;
            if (!ignoreCategory && !selectedCat.isEmpty() && selectedCat != "Все категории" && effCat != selectedCat) continue;
            if (stateFilter == 1 && !m.isEnabled) continue;
            if (stateFilter == 2 && m.isEnabled) continue;
            if (stateFilter == 3 && !m.hasPreview) continue;
            if (!query.isEmpty()) {
                bool match = m.title.contains(query, Qt::CaseInsensitive) ||
                             m.id.contains(query, Qt::CaseInsensitive) ||
                             m.windhawkModId.contains(query, Qt::CaseInsensitive) ||
                             effCat.contains(query, Qt::CaseInsensitive) ||
                             m.targetProcess.contains(query, Qt::CaseInsensitive) ||
                             m.description.contains(query, Qt::CaseInsensitive) ||
                             m.purposeRu.contains(query, Qt::CaseInsensitive);
                if (!match) continue;
            }
            res.append(i);
        }
        return res;
    };
    QVector<int> filteredIndices = collectInstalled(false);
    if (filteredIndices.isEmpty() && !query.isEmpty() && !selectedCat.isEmpty() && selectedCat != "Все категории") {
        filteredIndices = collectInstalled(true);
    }

    if (sortMode == 1) {
        std::sort(filteredIndices.begin(), filteredIndices.end(), [this](int a, int b) {
            return m_mods[a].title.localeAwareCompare(m_mods[b].title) < 0;
        });
    } else if (sortMode == 2) {
        std::sort(filteredIndices.begin(), filteredIndices.end(), [this](int a, int b) {
            return m_mods[a].title.localeAwareCompare(m_mods[b].title) > 0;
        });
    } else if (sortMode == 3) {
        std::sort(filteredIndices.begin(), filteredIndices.end(), [this](int a, int b) {
            int c = m_mods[a].category.localeAwareCompare(m_mods[b].category);
            return c != 0 ? (c < 0) : (m_mods[a].title.localeAwareCompare(m_mods[b].title) < 0);
        });
    } else if (sortMode == 4) {
        std::sort(filteredIndices.begin(), filteredIndices.end(), [this](int a, int b) {
            if (m_mods[a].isFavorite != m_mods[b].isFavorite) return m_mods[a].isFavorite > m_mods[b].isFavorite;
            return m_mods[a].title.localeAwareCompare(m_mods[b].title) < 0;
        });
    } else if (sortMode == 5) {
        std::sort(filteredIndices.begin(), filteredIndices.end(), [this](int a, int b) {
            if (m_mods[a].isEnabled != m_mods[b].isEnabled) return m_mods[a].isEnabled > m_mods[b].isEnabled;
            return m_mods[a].title.localeAwareCompare(m_mods[b].title) < 0;
        });
    } else if (sortMode == 6) {
        std::sort(filteredIndices.begin(), filteredIndices.end(), [this](int a, int b) {
            if (m_mods[a].isEnabled != m_mods[b].isEnabled) return m_mods[a].isEnabled < m_mods[b].isEnabled;
            return m_mods[a].title.localeAwareCompare(m_mods[b].title) < 0;
        });
    } else if (sortMode == 7) {
        std::sort(filteredIndices.begin(), filteredIndices.end(), [this](int a, int b) {
            int c = m_mods[a].targetProcess.localeAwareCompare(m_mods[b].targetProcess);
            return c != 0 ? (c < 0) : (m_mods[a].title.localeAwareCompare(m_mods[b].title) < 0);
        });
    }

    m_modsTable->setSortingEnabled(false);
    m_modsTable->blockSignals(true);
    m_modsTable->setRowCount(0);
    int firstIdx = filteredIndices.isEmpty() ? -1 : filteredIndices.first();

    bool whRunningNow = WindhawkBridge::isWindhawkRunning();
    for (int idx : filteredIndices) {
        const auto& m = m_mods[idx];
        int row = m_modsTable->rowCount();
        m_modsTable->insertRow(row);

        auto* chkEn = new NumericSortItem();
        chkEn->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        chkEn->setCheckState(m.isEnabled ? Qt::Checked : Qt::Unchecked);
        chkEn->setData(Qt::UserRole, idx);
        chkEn->setData(Qt::UserRole + 1, m.isEnabled ? 1 : 0);

        auto* chkFav = new NumericSortItem(m.isFavorite ? "★" : "☆");
        chkFav->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        chkFav->setCheckState(m.isFavorite ? Qt::Checked : Qt::Unchecked);
        chkFav->setData(Qt::UserRole, idx);
        chkFav->setData(Qt::UserRole + 1, m.isFavorite ? 1 : 0);
        chkFav->setForeground(m.isFavorite ? QColor("#FCE100") : QColor(255, 255, 255, 130));

        QString modDisplayTitle = m.title;
        if (m.osCompat == "win11") modDisplayTitle += "  [Win 11]";
        else if (m.osCompat == "win10") modDisplayTitle += "  [Win 10]";
        auto* titleItem = new NumericSortItem(modCategoryFluentIcon(m.category), modDisplayTitle);
        if (m.osCompat == "win11" && !curOs.isWin11()) titleItem->setForeground(QColor("#FBBF24"));
        else if (m.osCompat == "win10" && !curOs.isWin10()) titleItem->setForeground(QColor("#FBBF24"));
        auto* catItem = new NumericSortItem(m.category);
        catItem->setForeground(QColor("#9BD8FF"));
        catItem->setToolTip("Нажмите ЛКМ или ПКМ, чтобы отправить мод в другую категорию");

        auto* statusItem = new NumericSortItem();
        QString catNewVer;
        const QString effId = WindhawkBridge::resolveEffectiveModId(m);
        for (const auto& cm : m_catalogMods) {
            if (cm.id == effId && cm.hasUpdate) {
                catNewVer = cm.version;
                break;
            }
        }
        if (!catNewVer.isEmpty()) {
            statusItem->setText("⬆ Обновл. v" + catNewVer);
            statusItem->setData(Qt::UserRole + 1, 4);
            statusItem->setForeground(QColor("#60CDFF"));
            statusItem->setToolTip("В каталоге Windhawk доступна новая версия v" + catNewVer + ". Выберите мод, чтобы обновить прямо здесь.");
        } else if (m.isEnabled) {
            bool nativeOnly = (m.id == "menu_speed");
            if (nativeOnly) {
                statusItem->setText("● Win 11");
                statusItem->setData(Qt::UserRole + 1, 2);
                statusItem->setForeground(QColor("#60CDFF"));
            } else {
                statusItem->setText(whRunningNow ? "● Активен" : "○ Ожидает WH");
                statusItem->setData(Qt::UserRole + 1, whRunningNow ? 3 : 1);
                statusItem->setForeground(whRunningNow ? QColor("#6CCB5F") : QColor("#FCE100"));
            }
        } else {
            statusItem->setText("Выключен");
            statusItem->setData(Qt::UserRole + 1, 0);
            statusItem->setForeground(QColor(255, 255, 255, 130));
        }

        m_modsTable->setItem(row, 0, chkEn);
        m_modsTable->setItem(row, 1, chkFav);
        m_modsTable->setItem(row, 2, titleItem);
        m_modsTable->setItem(row, 3, catItem);
        m_modsTable->setItem(row, 4, statusItem);

        auto* rowDelBtn = new QPushButton("🗑", m_modsTable);
        rowDelBtn->setFixedSize(26, 24);
        rowDelBtn->setCursor(Qt::PointingHandCursor);
        rowDelBtn->setToolTip("Удалить мод «" + m.title + "»");
        rowDelBtn->setStyleSheet("QPushButton{background:rgba(255,110,125,0.12);color:#FF99A4;border:none;border-radius:6px;font-size:12px;}QPushButton:hover{background:rgba(255,110,125,0.34);color:#FFFFFF;}");
        connect(rowDelBtn, &QPushButton::clicked, this, [this, idx]() {
            if (idx < 0 || idx >= m_mods.size()) return;
            const auto modSnap = m_mods[idx];
            if (QMessageBox::question(this, "Удалить мод",
                QString("Удалить мод «%1» из списка и реестра Windhawk?").arg(modSnap.title),
                QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) return;
            QString err;
            if (WindhawkBridge::uninstallMod(modSnap.id, &err)) {
                reloadModsTable();
                loadWindhawkCatalogAsync(false);
                if (m_modsFeedbackLabel) {
                    m_modsFeedbackLabel->setStyleSheet("color: #FCE100; font-size: 12px;");
                    m_modsFeedbackLabel->setText(QString("Мод «%1» полностью удалён из Windhawk и перенесён в каталог.").arg(modSnap.title));
                }
            } else if (m_modsFeedbackLabel) {
                m_modsFeedbackLabel->setStyleSheet("color: #FF99A4; font-size: 12px;");
                m_modsFeedbackLabel->setText(err);
            }
        });
        m_modsTable->setCellWidget(row, 5, rowDelBtn);
    }

    m_modsTable->blockSignals(false);
    m_modsTable->setSortingEnabled(true);
    if (m_modsTabWidget) {
        m_modsTabWidget->setTabText(0, QString("✓ Установленные (%1)").arg(totalInstalled));
    }
    rebuildModInspectorWindow(firstIdx);
}

void MainWindow::loadWindhawkCatalogAsync(bool forceRefresh) {
    if (m_catalogLoading) return;
    m_catalogLoading = true;
    if (m_catalogRefreshBtn) {
        m_catalogRefreshBtn->setEnabled(false);
        m_catalogRefreshBtn->setText("⏳ Загрузка…");
    }
    if (m_catalogStatusLbl) {
        m_catalogStatusLbl->setText(forceRefresh ? "Обновляю официальный каталог Windhawk…" : "Загружаю каталог Windhawk…");
    }
    QPointer<MainWindow> self(this);
    std::thread([self, forceRefresh]() {
        QString status;
        auto list = WindhawkBridge::fetchOfficialCatalog(forceRefresh, &status);
        QMetaObject::invokeMethod(self.data(), [self, list, status]() {
            if (!self) return;
            self->m_catalogLoading = false;
            self->m_catalogMods = list;
            if (self->m_catalogRefreshBtn) {
                self->m_catalogRefreshBtn->setEnabled(true);
                self->m_catalogRefreshBtn->setText("↻ Обновить каталог");
            }
            if (self->m_catalogStatusLbl) {
                self->m_catalogStatusLbl->setText(status);
            }
            self->populateCatalogTable();
            if (self->m_modsTabWidget && self->m_modsTabWidget->currentIndex() == 0) {
                self->reloadModsTable();
            }
        }, Qt::QueuedConnection);
    }).detach();
}

void MainWindow::populateCatalogTable() {
    if (!m_catalogTable) return;
    const int filterMode = m_catalogFilterCombo ? m_catalogFilterCombo->currentIndex() : 0;
    const bool onlyOsCompat = m_modsOsCompatOnlyCheck && m_modsOsCompatOnlyCheck->isChecked();
    const WinOsDetails curOs = WinVersionInfo::current();
    const QString selectedCat = m_modsCategoryCombo ? m_modsCategoryCombo->currentText() : QString("Все категории");
    const QString query = m_modsSearchEdit ? m_modsSearchEdit->text().trimmed() : QString();

    int availCount = 0;
    int updCount = 0;
    auto collectCatalog = [&](bool ignoreCategory, bool includeInstalledOnSearch) {
        QVector<int> res;
        for (int i = 0; i < m_catalogMods.size(); ++i) {
            const auto& m = m_catalogMods[i];
            if (!ignoreCategory && !includeInstalledOnSearch) {
                if (!m.installed) ++availCount;
                if (m.hasUpdate) ++updCount;
            }
            if (filterMode == 0 && m.installed && !(includeInstalledOnSearch && !query.isEmpty())) continue;
            if (filterMode == 2 && !m.hasUpdate) continue;
            if (onlyOsCompat) {
                if (m.osCompat == "win11" && !curOs.isWin11()) continue;
                if (m.osCompat == "win10" && !curOs.isWin10()) continue;
            }
            const QString ovCat = WindhawkBridge::modCategoryOverride(m.id);
            const QString effCat = ovCat.isEmpty() ? m.category : ovCat;
            if (!ignoreCategory && !selectedCat.isEmpty() && selectedCat != "Все категории" && effCat != selectedCat) continue;
            if (!query.isEmpty()) {
                bool ok = m.name.contains(query, Qt::CaseInsensitive) ||
                          m.id.contains(query, Qt::CaseInsensitive) ||
                          m.description.contains(query, Qt::CaseInsensitive) ||
                          m.author.contains(query, Qt::CaseInsensitive) ||
                          effCat.contains(query, Qt::CaseInsensitive) ||
                          m.targetProcess.contains(query, Qt::CaseInsensitive);
                if (!ok) continue;
            }
            res.append(i);
        }
        return res;
    };
    QVector<int> shown = collectCatalog(false, !query.isEmpty());
    if (shown.isEmpty() && !query.isEmpty() && !selectedCat.isEmpty() && selectedCat != "Все категории") {
        shown = collectCatalog(true, true);
    }

    if (m_modsTabWidget) {
        QString tabLbl = query.isEmpty()
            ? QString("🌐 Каталог Windhawk (%1)").arg(availCount)
            : QString("🌐 Каталог Windhawk (Найдено: %1)").arg(shown.size());
        if (updCount > 0) tabLbl += QString(" • ⬆%1").arg(updCount);
        m_modsTabWidget->setTabText(1, tabLbl);
    }

    m_catalogTable->setSortingEnabled(false);
    m_catalogTable->setRowCount(0);
    const int cap = qMin(shown.size(), 350); // плавный рендер; поиск сразу сужает до точных совпадений
    for (int r = 0; r < cap; ++r) {
        const int idx = shown[r];
        const auto& m = m_catalogMods[idx];
        int row = m_catalogTable->rowCount();
        m_catalogTable->insertRow(row);

        QString catNameTxt = m.name;
        if (m.osCompat == "win11") catNameTxt += "  [Win 11]";
        else if (m.osCompat == "win10") catNameTxt += "  [Win 10]";
        auto* nameItem = new QTableWidgetItem(catNameTxt);
        nameItem->setData(Qt::UserRole, idx);
        if (m.osCompat == "win11" && !curOs.isWin11()) nameItem->setForeground(QColor("#FBBF24"));
        else if (m.osCompat == "win10" && !curOs.isWin10()) nameItem->setForeground(QColor("#FBBF24"));
        nameItem->setToolTip(m.id + "\n" + m.description);

        const QString ovCatRow = WindhawkBridge::modCategoryOverride(m.id);
        auto* catItem = new QTableWidgetItem(ovCatRow.isEmpty() ? m.category : ovCatRow);
        catItem->setForeground(QColor("#9BD8FF"));

        QString statsTxt = QString("%1 • ★%2").arg(m.users).arg(m.rating / 2.0, 0, 'f', 1);
        auto* statsItem = new QTableWidgetItem(statsTxt);
        statsItem->setForeground(QColor("#FCE100"));

        auto* verItem = new QTableWidgetItem(m.version.isEmpty() ? "—" : ("v" + m.version));
        verItem->setForeground(m.hasUpdate ? QColor("#60CDFF") : QColor(255, 255, 255, 165));

        m_catalogTable->setItem(row, 0, nameItem);
        m_catalogTable->setItem(row, 1, catItem);
        m_catalogTable->setItem(row, 2, statsItem);
        m_catalogTable->setItem(row, 3, verItem);

        auto* actBtn = new QPushButton(m.hasUpdate ? "⬆ Обновить" : (m.installed ? "✓ Установлен" : "⬇ Установить"), m_catalogTable);
        actBtn->setCursor(Qt::PointingHandCursor);
        actBtn->setFixedHeight(25);
        actBtn->setStyleSheet(m.hasUpdate
            ? "QPushButton{background:rgba(96,205,255,0.28);color:#FFFFFF;border:1px solid #60CDFF;border-radius:6px;font-size:11px;font-weight:700;padding:2px 6px;}QPushButton:hover{background:#60CDFF;color:#08121E;}"
            : (m.installed
                ? "QPushButton{background:rgba(108,203,95,0.18);color:#7CE070;border:1px solid rgba(108,203,95,0.45);border-radius:6px;font-size:11px;font-weight:600;padding:2px 6px;}"
                : "QPushButton{background:rgba(139,92,246,0.28);color:#EFE8FF;border:1px solid rgba(167,139,250,0.6);border-radius:6px;font-size:11px;font-weight:700;padding:2px 6px;}QPushButton:hover{background:#7C3AED;color:#FFFFFF;}"));
        const QString modIdSnap = m.id;
        const bool wasUpd = m.hasUpdate;
        const bool wasInst = m.installed;
        connect(actBtn, &QPushButton::clicked, this, [this, modIdSnap, actBtn, wasUpd, wasInst]() {
            actBtn->setEnabled(false);
            actBtn->setText("⏳ Сборка…");
            if (m_modsFeedbackLabel) {
                m_modsFeedbackLabel->setStyleSheet("color:#60CDFF;font-size:12px;");
                m_modsFeedbackLabel->setText(QString("Скачиваю и компилирую мод «%1» через движок Windhawk…").arg(modIdSnap));
            }
            QPointer<MainWindow> self(this);
            QPointer<QPushButton> btnPtr(actBtn);
            std::thread([self, modIdSnap, btnPtr, wasUpd, wasInst]() {
                QString msg;
                bool ok = WindhawkBridge::installOrUpdateModFromCatalog(modIdSnap, &msg);
                QMetaObject::invokeMethod(self.data(), [self, btnPtr, ok, msg, wasUpd, wasInst]() {
                    if (!self) return;
                    if (btnPtr) {
                        btnPtr->setEnabled(true);
                        btnPtr->setText(ok ? (wasUpd ? "✓ Обновлён" : "✓ Установлен")
                                           : (wasUpd ? "⬆ Обновить" : (wasInst ? "✓ Установлен" : "⬇ Установить")));
                    }
                    if (self->m_modsFeedbackLabel) {
                        self->m_modsFeedbackLabel->setStyleSheet(ok ? "color:#6CCB5F;font-size:12px;" : "color:#FF99A4;font-size:12px;");
                        self->m_modsFeedbackLabel->setText(msg);
                    }
                    self->reloadModsTable();
                    if (ok) self->loadWindhawkCatalogAsync(false);
                }, Qt::QueuedConnection);
            }).detach();
        });
        m_catalogTable->setCellWidget(row, 4, actBtn);
    }
    if (m_catalogStatusLbl && !m_catalogMods.isEmpty()) {
        m_catalogStatusLbl->setText(QString("Показано %1 из %2 (всего в Windhawk: %3)").arg(cap).arg(shown.size()).arg(m_catalogMods.size()));
    }
}

void MainWindow::rebuildCatalogModInspector(int catalogIdx) {
    if (!m_modRightWindowLayout) return;
    auto clearSafe = [](auto& self, QLayout* lay) -> void {
        if (!lay) return;
        while (QLayoutItem* child = lay->takeAt(0)) {
            if (QLayout* sub = child->layout()) {
                self(self, sub);
                delete sub;
            } else {
                if (QWidget* w = child->widget()) { w->hide(); w->deleteLater(); }
                delete child;
            }
        }
    };
    clearSafe(clearSafe, m_modRightWindowLayout);

    if (catalogIdx < 0 || catalogIdx >= m_catalogMods.size()) return;
    const auto m = m_catalogMods[catalogIdx];

    // 1. Заголовок и метаданные (как в Windhawk)
    auto* titleLbl = new QLabel(QString("<b style='font-size:16px;color:#FFFFFF;'>%1</b><br>"
                                        "<span style='color:#8FA8C8;font-size:11.5px;'>ID: <code>%2</code> • Автор: <b>%3</b> • Версия: <b>v%4</b> • ★ %5 (%6 польз.)</span>")
                                    .arg(m.name.toHtmlEscaped(), m.id.toHtmlEscaped(),
                                         m.author.isEmpty() ? "—" : m.author.toHtmlEscaped(),
                                         m.version.isEmpty() ? "—" : m.version.toHtmlEscaped(),
                                         QString::number(m.rating / 2.0, 'f', 1),
                                         QString::number(m.users)),
                                this);
    titleLbl->setWordWrap(true);
    m_modRightWindowLayout->addWidget(titleLbl);

    auto* metaLbl = new QLabel(QString("Целевые процессы: <code>%1</code>%2")
                                   .arg(m.targetProcess.toHtmlEscaped(),
                                        m.hasUpdate ? QString("  |  <span style='color:#60CDFF;font-weight:700;'>⬆ Обновление: v%1 → v%2</span>").arg(m.installedVersion.toHtmlEscaped(), m.version.toHtmlEscaped()) : QString()),
                               this);
    metaLbl->setWordWrap(true);
    metaLbl->setStyleSheet("color:#B5CBE6;font-size:12px;");
    m_modRightWindowLayout->addWidget(metaLbl);

    // Быстрое назначение категории прямо из карточки мода каталога
    {
        auto* catRow = new QHBoxLayout();
        catRow->setSpacing(6);
        auto* catLbl = new QLabel("📁 Категория:", this);
        catLbl->setStyleSheet("color:#9BB4D4;font-size:12px;font-weight:600;");
        auto* catCombo = new QComboBox(this);
        catCombo->setStyleSheet("QComboBox{background:rgba(255,255,255,0.08);color:#FFFFFF;border:1px solid rgba(96,205,255,0.35);border-radius:7px;padding:4px 9px;font-size:12px;}");
        const auto allCats = WindhawkBridge::loadModCategories();
        const QString ov = WindhawkBridge::modCategoryOverride(m.id);
        const QString curCatName = ov.isEmpty() ? m.category : ov;
        int selIdx = -1;
        for (int ci = 0; ci < allCats.size(); ++ci) {
            const auto& c = allCats[ci];
            catCombo->addItem(makeCategorySpecIcon(c.iconSpec, QColor(c.colorHex.isEmpty() ? "#60CDFF" : c.colorHex)), c.name);
            if (c.name == curCatName) selIdx = ci;
        }
        if (selIdx < 0 && !curCatName.isEmpty()) {
            catCombo->addItem(curCatName);
            selIdx = catCombo->count() - 1;
        }
        if (selIdx >= 0) catCombo->setCurrentIndex(selIdx);
        connect(catCombo, &QComboBox::currentTextChanged, this, [this, modId = m.id, modName = m.name](const QString& newCat) {
            WindhawkBridge::setModCategoryOverride(modId, newCat);
            populateCatalogTable();
            if (m_modsFeedbackLabel) {
                m_modsFeedbackLabel->setStyleSheet("color:#6CCB5F;font-size:12px;");
                m_modsFeedbackLabel->setText(QString("Мод «%1» отправлен в категорию «%2».").arg(modName, newCat));
            }
        });
        auto* newCatBtn = new QPushButton("➕ Новая…", this);
        newCatBtn->setCursor(Qt::PointingHandCursor);
        newCatBtn->setStyleSheet("QPushButton{background:rgba(36,211,127,0.16);color:#8AF0B8;border:1px solid rgba(36,211,127,0.45);border-radius:7px;padding:4px 10px;font-size:11.5px;font-weight:600;}QPushButton:hover{background:rgba(36,211,127,0.32);color:#FFFFFF;}");
        connect(newCatBtn, &QPushButton::clicked, this, [this, modId = m.id]() {
            openModCategoryDialog(QString(), modId);
        });
        catRow->addWidget(catLbl);
        catRow->addWidget(catCombo, 1);
        catRow->addWidget(newCatBtn);
        m_modRightWindowLayout->addLayout(catRow);
    }

    // 2. Кнопки действий
    auto* btnRow = new QHBoxLayout();
    auto* instBtn = new QPushButton(m.hasUpdate ? "⬆ Обновить в Windhawk" : (m.installed ? "✓ Открыть в Windhawk" : "⬇ Установить мод"), this);
    instBtn->setCursor(Qt::PointingHandCursor);
    instBtn->setStyleSheet("QPushButton{background:#60CDFF;color:#071320;border:none;border-radius:9px;padding:7px 14px;font-weight:700;font-size:12px;}QPushButton:hover{background:#85DBFF;}");
    auto* trBtn = new QPushButton("А⇄Я Перевести", this);
    trBtn->setCursor(Qt::PointingHandCursor);
    trBtn->setStyleSheet("QPushButton{background:rgba(255,255,255,0.10);color:#FFFFFF;border:1px solid rgba(96,205,255,0.35);border-radius:9px;padding:7px 12px;font-weight:600;font-size:12px;}QPushButton:hover{background:rgba(96,205,255,0.24);}");
    auto* ghBtn = new QPushButton("🌐 windhawk.net", this);
    ghBtn->setCursor(Qt::PointingHandCursor);
    ghBtn->setStyleSheet(trBtn->styleSheet());
    btnRow->addWidget(instBtn);
    btnRow->addWidget(trBtn);
    btnRow->addWidget(ghBtn);
    btnRow->addStretch();
    m_modRightWindowLayout->addLayout(btnRow);

    // 3. Интерактивное превью скриншотов и GIF-анимаций (как в Windhawk!)
    auto* sandbox = new WindhawkModSandboxWidget(this);
    sandbox->setModState(m.id, m.name, m.description, m.targetProcess, m.installed, {});
    sandbox->switchToScreenshotsMode(true);
    sandbox->setScreenshotStatus("Загружаю полные данные и скриншоты мода из Windhawk…");
    m_modRightWindowLayout->addWidget(sandbox);

    // 4. Полный Readme и список параметров мода (загружаются из .wh.cpp в фоне)
    auto* readmeBox = new QTextBrowser(this);
    readmeBox->setOpenExternalLinks(true);
    readmeBox->setMinimumHeight(180);
    readmeBox->setStyleSheet(
        "QTextBrowser{background:rgba(255,255,255,0.055);border:1px solid rgba(255,255,255,0.12);border-radius:10px;padding:10px;color:#E6F0FF;font-size:12.5px;}");
    readmeBox->setHtml(QString("<p>%1</p><p style='color:#8FA8C8;font-size:11.5px;'>⏳ Загружаю полное описание, настройки и скриншоты из исходника Windhawk…</p>")
                           .arg(m.description.toHtmlEscaped()));
    m_modRightWindowLayout->addWidget(readmeBox, 1);

    auto* settingsPreviewLbl = new QLabel(this);
    settingsPreviewLbl->setWordWrap(true);
    settingsPreviewLbl->setStyleSheet("color:#B8CEE8;font-size:11.5px;background:rgba(255,255,255,0.04);border:1px solid rgba(255,255,255,0.09);border-radius:8px;padding:8px;");
    settingsPreviewLbl->setVisible(false);
    m_modRightWindowLayout->addWidget(settingsPreviewLbl);

    const QString modIdSnap = m.id;
    const QString descSnap = m.description;
    QPointer<WindhawkModSandboxWidget> sbPtr(sandbox);
    QPointer<QTextBrowser> rmPtr(readmeBox);
    QPointer<QLabel> stPtr(settingsPreviewLbl);

    // Фоновая загрузка полного .wh.cpp + парсинг Readme, настроек и скачивание всех скриншотов/GIF
    std::thread([modIdSnap, descSnap, sbPtr, rmPtr, stPtr]() {
        const QString srcPath = WindhawkBridge::fetchModSourceToCache(modIdSnap);
        WhParsedModInfo parsed = srcPath.isEmpty() ? WhParsedModInfo{} : WindhawkSourceParser::parseSourceFile(srcPath);
        const QString md = parsed.readmeMarkdown.trimmed().isEmpty() ? descSnap : parsed.readmeMarkdown;
        const QStringList imgUrls = WindhawkSourceParser::extractImageUrls(md);
        const QString html = WindhawkSourceParser::markdownToDarkHtml(md);

        QString settingsSummary;
        if (!parsed.settings.isEmpty()) {
            settingsSummary = QString("<b>Доступные настройки мода (%1 шт.):</b> ").arg(parsed.settings.size());
            QStringList names;
            for (int i = 0; i < qMin(12, parsed.settings.size()); ++i) {
                names.append(parsed.settings[i].displayNameRu.isEmpty() ? parsed.settings[i].displayName : parsed.settings[i].displayNameRu);
            }
            settingsSummary += names.join(" • ");
            if (parsed.settings.size() > 12) settingsSummary += QString(" … и ещё %1").arg(parsed.settings.size() - 12);
        }

        QMetaObject::invokeMethod(qApp, [sbPtr, rmPtr, stPtr, html, settingsSummary, imgUrls]() {
            if (rmPtr) rmPtr->setHtml(html);
            if (stPtr && !settingsSummary.isEmpty()) {
                stPtr->setText(settingsSummary);
                stPtr->setVisible(true);
            }
            if (sbPtr) {
                if (imgUrls.isEmpty()) {
                    sbPtr->setScreenshotStatus("В Readme этого мода нет скриншотов — показана интерактивная анимация.");
                    sbPtr->switchToScreenshotsMode(false);
                } else {
                    sbPtr->setScreenshotStatus(QString("Загружаю скриншоты и GIF (%1 шт.)…").arg(imgUrls.size()));
                }
            }
        }, Qt::QueuedConnection);

        for (int i = 0; i < qMin(8, imgUrls.size()); ++i) {
            if (!sbPtr) break;
            const QString u = imgUrls[i];
            const QByteArray bytes = WindhawkSourceParser::loadOrDownloadImage(u);
            if (bytes.isEmpty()) continue;
            QImage img;
            img.loadFromData(bytes);
            if (img.isNull()) continue;
            QMetaObject::invokeMethod(qApp, [sbPtr, u, img, bytes]() {
                if (sbPtr) sbPtr->addScreenshot(u, img, bytes);
            }, Qt::QueuedConnection);
        }
    }).detach();

    connect(instBtn, &QPushButton::clicked, this, [this, modIdSnap, instBtn]() {
        instBtn->setEnabled(false);
        instBtn->setText("⏳ Компиляция…");
        if (m_modsFeedbackLabel) {
            m_modsFeedbackLabel->setStyleSheet("color:#60CDFF;font-size:12px;");
            m_modsFeedbackLabel->setText(QString("Скачиваю и компилирую мод «%1» через движок Windhawk…").arg(modIdSnap));
        }
        QPointer<MainWindow> self(this);
        QPointer<QPushButton> btnPtr(instBtn);
        std::thread([self, modIdSnap, btnPtr]() {
            QString msg;
            bool ok = WindhawkBridge::installOrUpdateModFromCatalog(modIdSnap, &msg);
            QMetaObject::invokeMethod(self.data(), [self, btnPtr, ok, msg]() {
                if (!self) return;
                if (btnPtr) { btnPtr->setEnabled(true); btnPtr->setText(ok ? "✓ Установлен в Windhawk" : "⬇ Установить мод"); }
                if (self->m_modsFeedbackLabel) {
                    self->m_modsFeedbackLabel->setStyleSheet(ok ? "color:#6CCB5F;font-size:12px;" : "color:#FF99A4;font-size:12px;");
                    self->m_modsFeedbackLabel->setText(msg);
                }
                self->reloadModsTable();
                if (ok) self->loadWindhawkCatalogAsync(false);
            }, Qt::QueuedConnection);
        }).detach();
    });
    connect(trBtn, &QPushButton::clicked, this, [this, rmPtr, trBtn]() {
        if (!rmPtr) return;
        const QString plain = rmPtr->toPlainText().left(1800);
        trBtn->setEnabled(false);
        trBtn->setText("Перевод…");
        QPointer<QPushButton> btnPtr(trBtn);
        std::thread([plain, rmPtr, btnPtr]() {
            QString ru = AiAssistant::translateTextToRu(plain);
            QMetaObject::invokeMethod(qApp, [rmPtr, btnPtr, ru]() {
                if (rmPtr && !ru.trimmed().isEmpty()) {
                    rmPtr->setHtml("<p style='color:#E6F0FF;'>" + ru.toHtmlEscaped().replace("\n", "<br>") + "</p>");
                }
                if (btnPtr) { btnPtr->setEnabled(true); btnPtr->setText("✓ Переведено"); }
            }, Qt::QueuedConnection);
        }).detach();
    });
    connect(ghBtn, &QPushButton::clicked, this, [modIdSnap]() {
        QDesktopServices::openUrl(QUrl("https://windhawk.net/mods/" + modIdSnap));
    });
}

void MainWindow::rebuildModInspectorWindow(int modIndex) {
    if (!m_modRightWindowLayout) return;

    // Безопасная очистка (без двойного удаления вложенных QLayout!)
    auto clearSafe = [](auto& self, QLayout* lay) -> void {
        if (!lay) return;
        while (QLayoutItem* child = lay->takeAt(0)) {
            if (QLayout* sub = child->layout()) {
                self(self, sub);
                delete sub;
            } else {
                if (QWidget* w = child->widget()) {
                    w->hide();
                    w->deleteLater();
                }
                delete child;
            }
        }
    };
    clearSafe(clearSafe, m_modRightWindowLayout);

    if (modIndex < 0 || modIndex >= m_mods.size()) {
        auto* emptyLbl = new QLabel("Выберите модуль слева — откроется интерактивная песочница, полное описание Readme, перевод на русский и все реальные настройки Windhawk.", this);
        emptyLbl->setWordWrap(true);
        emptyLbl->setStyleSheet("color: rgba(255,255,255,0.65); font-size: 12px; padding: 12px;");
        m_modRightWindowLayout->addWidget(emptyLbl);
        m_modRightWindowLayout->addStretch();
        return;
    }

    auto& mod = m_mods[modIndex];
    const QString realModId = WindhawkBridge::resolveEffectiveModId(mod);
    const QString modTitleSnap = mod.title;
    const QString modProcSnap = mod.targetProcess;
    m_syncingModControls = true;

    // Загружаем РЕАЛЬНЫЙ исходник .wh.cpp + метаданные + Readme + YAML-настройки + живые значения реестра!
    WhParsedModInfo parsed = WindhawkSourceParser::parseMod(realModId);

    // Если в официальном каталоге Windhawk есть более новая версия — показываем плашку обновления с кнопкой «Обновить сейчас»
    for (const auto& cm : m_catalogMods) {
        if (cm.id == realModId && cm.hasUpdate) {
            auto* updBar = new QFrame(this);
            updBar->setStyleSheet("QFrame{background:rgba(96,205,255,0.16);border:1px solid rgba(96,205,255,0.55);border-radius:10px;}QLabel{border:none;background:transparent;}");
            auto* ul = new QHBoxLayout(updBar);
            ul->setContentsMargins(10, 7, 10, 7);
            auto* ulbl = new QLabel(QString("⬆ Доступно обновление в Windhawk: <b>v%1 → v%2</b>")
                                        .arg(cm.installedVersion.isEmpty() ? parsed.version : cm.installedVersion, cm.version), updBar);
            ulbl->setStyleSheet("color:#DFF4FF;font-size:12px;");
            auto* ubtn = new QPushButton("⬆ Обновить сейчас", updBar);
            ubtn->setCursor(Qt::PointingHandCursor);
            ubtn->setStyleSheet("QPushButton{background:#60CDFF;color:#061220;border:none;border-radius:7px;padding:5px 12px;font-weight:700;font-size:11.5px;}QPushButton:hover{background:#85DBFF;}");
            connect(ubtn, &QPushButton::clicked, this, [this, realModId, ubtn]() {
                ubtn->setEnabled(false);
                ubtn->setText("⏳ Компиляция…");
                if (m_modsFeedbackLabel) {
                    m_modsFeedbackLabel->setStyleSheet("color:#60CDFF;font-size:12px;");
                    m_modsFeedbackLabel->setText(QString("Скачиваю и компилирую обновление «%1» через движок Windhawk…").arg(realModId));
                }
                QPointer<MainWindow> self(this);
                QPointer<QPushButton> btnPtr(ubtn);
                std::thread([self, realModId, btnPtr]() {
                    QString msg;
                    bool ok = WindhawkBridge::installOrUpdateModFromCatalog(realModId, &msg);
                    QMetaObject::invokeMethod(self.data(), [self, btnPtr, ok, msg]() {
                        if (!self) return;
                        if (btnPtr) { btnPtr->setEnabled(true); btnPtr->setText(ok ? "✓ Обновлено" : "⬆ Обновить сейчас"); }
                        if (self->m_modsFeedbackLabel) {
                            self->m_modsFeedbackLabel->setStyleSheet(ok ? "color:#6CCB5F;font-size:12px;" : "color:#FF99A4;font-size:12px;");
                            self->m_modsFeedbackLabel->setText(msg);
                        }
                        self->reloadModsTable();
                        if (ok) self->loadWindhawkCatalogAsync(false);
                    }, Qt::QueuedConnection);
                }).detach();
            });
            ul->addWidget(ulbl, 1);
            ul->addWidget(ubtn);
            m_modRightWindowLayout->addWidget(updBar);
            break;
        }
    }
    QVector<WhParsedSetting> liveSettings = parsed.settings;

    if (parsed.foundSource && !liveSettings.isEmpty()) {
        WindhawkSourceParser::applyLiveRegistryValues(realModId, liveSettings);
    } else {
        // Фолбэк на встроенные настройки каталога, если .wh.cpp ещё не скачан в Windhawk
        for (const auto& f : mod.detailedSettings) {
            WhParsedSetting s;
            s.key = f.key;
            s.displayName = f.labelRu;
            s.displayNameRu = f.labelRu;
            s.description = f.hintRu;
            s.type = f.type;
            s.defaultValue = f.value;
            s.currentValue = f.value;
            s.minInt = f.minInt;
            s.maxInt = f.maxInt;
            for (const auto& ch : f.choices) s.options.append({ch, ch});
            liveSettings.append(s);
        }
        WindhawkSourceParser::applyLiveRegistryValues(realModId, liveSettings);
    }

    QString btnStyle =
        "QPushButton { background-color: rgba(255,255,255,0.08); color: #FFFFFF; "
        "border: 1px solid rgba(255,255,255,0.16); border-radius: 5px; padding: 3px 8px; font-size: 11px; }"
        "QPushButton:hover { background-color: rgba(255,255,255,0.16); }";
    QString primaryBtnStyle =
        "QPushButton { background-color: #6CCB5F; color: #002107; border: none; "
        "border-radius: 5px; padding: 3px 10px; font-size: 11px; font-weight: 700; }"
        "QPushButton:hover { background-color: #7ED972; }";
    QString whBtnStyle =
        "QPushButton { background-color: rgba(96,205,255,0.16); color: #60CDFF; "
        "border: 1px solid rgba(96,205,255,0.40); border-radius: 5px; padding: 3px 8px; font-size: 11px; font-weight: 600; }"
        "QPushButton:hover { background-color: rgba(96,205,255,0.28); color: #FFFFFF; }";

    // === 1. Шапка карточки мода ===
    auto* headCard = new QFrame(this);
    headCard->setStyleSheet("QFrame { background-color: rgba(255,255,255,0.045); border: 1px solid rgba(255,255,255,0.10); border-radius: 9px; }");
    auto* hl = new QVBoxLayout(headCard);
    hl->setContentsMargins(12, 9, 12, 9);
    hl->setSpacing(6);

    QString dispTitle = !parsed.name.isEmpty() && mod.title.startsWith("Модуль Windhawk:") ? parsed.name : mod.title;
    QString badgeHtml = parsed.foundSource
        ? (parsed.isLocalSource
            ? "<span style='background:rgba(180,160,255,0.20); color:#D0C2FF; padding:1px 6px;'>Локальный @local</span>"
            : "<span style='background:rgba(108,203,95,0.20); color:#8AE07E; padding:1px 6px;'>Скачан в Windhawk</span>")
        : "<span style='background:rgba(255,255,255,0.10); color:#CBD5E1; padding:1px 6px;'>Каталог</span>";

    QString metaParts = QString("ID: <b>%1</b>  •  ").arg(realModId) + badgeHtml;
    if (!parsed.author.isEmpty()) metaParts += QString("  •  Автор: %1").arg(parsed.author);
    if (!parsed.version.isEmpty()) metaParts += QString("  •  v%1").arg(parsed.version);

    auto* titleLbl = new QLabel(
        QString("<div style='font-size:15px; font-weight:700; color:#FFFFFF;'>%1</div>"
                "<div style='font-size:11px; color:rgba(255,255,255,0.72); margin-top:2px;'>%2</div>"
                "<div style='font-size:11px; color:#60CDFF; margin-top:2px;'>Процессы: %3</div>")
            .arg(dispTitle, metaParts,
                 parsed.includes.isEmpty() ? mod.targetProcess : parsed.includes.join(", ")),
        headCard);
    titleLbl->setWordWrap(true);
    titleLbl->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse);
    titleLbl->setStyleSheet("background: transparent; border: none;");
    hl->addWidget(titleLbl);

    auto* descShort = new QLabel(parsed.foundSource && !parsed.description.isEmpty() ? parsed.description : mod.description, headCard);
    descShort->setWordWrap(true);
    descShort->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse);
    descShort->setStyleSheet("color: rgba(255,255,255,0.92); font-size: 13px; background: transparent; border: none;");
    hl->addWidget(descShort);

    // Быстрая отправка выбранного мода в любую категорию (в том числе свою)
    {
        auto* catAssignRow = new QHBoxLayout();
        catAssignRow->setSpacing(6);
        auto* catLbl = new QLabel("📁 Категория:", headCard);
        catLbl->setStyleSheet("color:#9BB4D4;font-size:12px;font-weight:600;border:none;background:transparent;");
        auto* catCombo = new QComboBox(headCard);
        catCombo->setStyleSheet("QComboBox{background:rgba(255,255,255,0.08);color:#FFFFFF;border:1px solid rgba(96,205,255,0.35);border-radius:7px;padding:4px 9px;font-size:12px;}");
        const auto allCats = WindhawkBridge::loadModCategories();
        int selIdx = -1;
        for (int ci = 0; ci < allCats.size(); ++ci) {
            const auto& c = allCats[ci];
            catCombo->addItem(makeCategorySpecIcon(c.iconSpec, QColor(c.colorHex.isEmpty() ? "#60CDFF" : c.colorHex)), c.name);
            if (c.name == mod.category) selIdx = ci;
        }
        if (selIdx < 0 && !mod.category.isEmpty()) {
            catCombo->addItem(mod.category);
            selIdx = catCombo->count() - 1;
        }
        if (selIdx >= 0) catCombo->setCurrentIndex(selIdx);
        connect(catCombo, &QComboBox::currentTextChanged, this, [this, modId = mod.id, modTitleSnap](const QString& newCat) {
            if (m_syncingModControls) return;
            WindhawkBridge::setModCategoryOverride(modId, newCat);
            reloadModsTable();
            if (m_modsFeedbackLabel) {
                m_modsFeedbackLabel->setStyleSheet("color:#6CCB5F;font-size:12px;");
                m_modsFeedbackLabel->setText(QString("Мод «%1» отправлен в категорию «%2».").arg(modTitleSnap, newCat));
            }
        });
        auto* newCatBtn = new QPushButton("➕ Новая…", headCard);
        newCatBtn->setCursor(Qt::PointingHandCursor);
        newCatBtn->setToolTip("Создать новую категорию с иконкой и цветом и сразу отправить туда этот мод");
        newCatBtn->setStyleSheet("QPushButton{background:rgba(36,211,127,0.16);color:#8AF0B8;border:1px solid rgba(36,211,127,0.45);border-radius:7px;padding:4px 10px;font-size:11.5px;font-weight:600;}QPushButton:hover{background:rgba(36,211,127,0.32);color:#FFFFFF;}");
        connect(newCatBtn, &QPushButton::clicked, this, [this, modId = mod.id]() {
            openModCategoryDialog(QString(), modId);
        });
        catAssignRow->addWidget(catLbl);
        catAssignRow->addWidget(catCombo, 1);
        catAssignRow->addWidget(newCatBtn);
        hl->addLayout(catAssignRow);
    }

    auto* actionRow = new QHBoxLayout();
    actionRow->setSpacing(6);

    auto* stateChk = new QCheckBox("Включён", headCard);
    stateChk->setChecked(mod.isEnabled);
    stateChk->setCursor(Qt::PointingHandCursor);
    stateChk->setStyleSheet("color: #6CCB5F; font-size: 12px; font-weight: 700; background: transparent; border: none;");
    actionRow->addWidget(stateChk);

    auto* openWhBtn = new QPushButton("↗ Открыть в Windhawk", headCard);
    openWhBtn->setCursor(Qt::PointingHandCursor);
    openWhBtn->setStyleSheet(whBtnStyle);
    actionRow->addWidget(openWhBtn);

    auto* openSrcBtn = new QPushButton(".wh.cpp", headCard);
    openSrcBtn->setCursor(Qt::PointingHandCursor);
    openSrcBtn->setStyleSheet(btnStyle);
    openSrcBtn->setEnabled(parsed.foundSource);
    openSrcBtn->setToolTip(parsed.foundSource ? parsed.sourceFilePath : "Исходник мода не найден в ModsSource");
    actionRow->addWidget(openSrcBtn);

    actionRow->addStretch();

    auto* restartExpChk = new QCheckBox("Рестарт Explorer", headCard);
    restartExpChk->setStyleSheet("color: rgba(255,255,255,0.72); font-size: 11px; background: transparent; border: none;");
    actionRow->addWidget(restartExpChk);

    auto* revertBtn = new QPushButton("↺ Откатить", headCard);
    revertBtn->setCursor(Qt::PointingHandCursor);
    revertBtn->setToolTip("Вернуть настройки мода к состоянию до нажатия «Применить» / открытия карточки");
    revertBtn->setStyleSheet(btnStyle);
    actionRow->addWidget(revertBtn);

    auto* applyBtn = new QPushButton("Применить", headCard);
    applyBtn->setCursor(Qt::PointingHandCursor);
    applyBtn->setStyleSheet(primaryBtnStyle);
    actionRow->addWidget(applyBtn);

    hl->addLayout(actionRow);
    m_modRightWindowLayout->addWidget(headCard);

    // Сохраняем резервный снимок текущих настроек мода для быстрого отката предпросмотра
    if (!m_modSettingsBackup.contains(realModId)) {
        QHash<QString, QString> snap;
        for (const auto& s : liveSettings) snap.insert(s.key, s.currentValue);
        m_modSettingsBackup.insert(realModId, snap);
    }

    // === 2. Живая интерактивная песочница мода (Анимация + Скриншоты из Readme) ===
    auto* sandbox = new WindhawkModSandboxWidget(this);
    QString sandboxDesc = parsed.description.isEmpty() ? mod.description : parsed.description;
    sandbox->setModState(realModId, dispTitle, sandboxDesc,
                         parsed.includes.isEmpty() ? mod.targetProcess : parsed.includes.join(", "),
                         mod.isEnabled, liveSettings);
    m_modRightWindowLayout->addWidget(sandbox);

    connect(revertBtn, &QPushButton::clicked, this, [this, modIndex, realModId, liveSettings]() {
        if (!m_modSettingsBackup.contains(realModId)) return;
        const auto snap = m_modSettingsBackup.value(realModId);
        int restored = 0;
        for (const auto& s : liveSettings) {
            if (!snap.contains(s.key)) continue;
            if (WindhawkSourceParser::writeLiveRegistrySetting(realModId, s.key, s.type, snap.value(s.key), nullptr)) {
                ++restored;
            }
        }
        rebuildModInspectorWindow(modIndex);
        if (m_modsFeedbackLabel) {
            m_modsFeedbackLabel->setStyleSheet("color: #FCE100; font-size: 12px;");
            m_modsFeedbackLabel->setText(QString("Настройки мода «%1» откачены к исходному снимку (%2 пар.).").arg(realModId).arg(restored));
        }
    });

    connect(stateChk, &QCheckBox::toggled, this, [this, modIndex, sandbox](bool checked) {
        if (m_syncingModControls || modIndex < 0 || modIndex >= m_mods.size()) return;
        QString err;
        bool ok = WindhawkBridge::setModFullState(m_mods[modIndex], checked, &err);
        sandbox->setModEnabled(checked);
        if (m_modsTable) {
            bool whRun = WindhawkBridge::isWindhawkRunning();
            m_modsTable->blockSignals(true);
            for (int r = 0; r < m_modsTable->rowCount(); ++r) {
                auto* it = m_modsTable->item(r, 0);
                if (it && it->data(Qt::UserRole).toInt() == modIndex) {
                    it->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
                    if (auto* stIt = m_modsTable->item(r, 4)) {
                        stIt->setText(checked ? (whRun ? "● Активен" : "○ Ожидает WH") : "Выключен");
                        stIt->setForeground(checked ? (whRun ? QColor("#6CCB5F") : QColor("#FCE100")) : QColor(255, 255, 255, 130));
                    }
                    break;
                }
            }
            m_modsTable->blockSignals(false);
        }
        if (m_modsFeedbackLabel) {
            m_modsFeedbackLabel->setStyleSheet(ok ? "color: #6CCB5F; font-size: 12px;" : "color: #FF99A4; font-size: 12px;");
            m_modsFeedbackLabel->setText(ok ? QString("Мод «%1» %2.").arg(m_mods[modIndex].title, checked ? "включён" : "выключен") : err);
        }
    });

    connect(openWhBtn, &QPushButton::clicked, this, [this, realModId]() {
        QString msg;
        bool ok = WindhawkBridge::openModInWindhawk(realModId, &msg);
        if (m_modsFeedbackLabel) {
            m_modsFeedbackLabel->setStyleSheet(ok ? "color: #60CDFF; font-size: 12px;" : "color: #FF99A4; font-size: 12px;");
            m_modsFeedbackLabel->setText(msg);
        }
    });

    connect(openSrcBtn, &QPushButton::clicked, this, [this, realModId]() {
        QString err;
        if (!WindhawkBridge::openModSourceFile(realModId, &err) && m_modsFeedbackLabel) {
            m_modsFeedbackLabel->setStyleSheet("color: #FF99A4; font-size: 12px;");
            m_modsFeedbackLabel->setText(err);
        }
    });

    connect(applyBtn, &QPushButton::clicked, this, [this, modIndex, restartExpChk]() {
        if (modIndex < 0 || modIndex >= m_mods.size()) return;
        QString msg;
        bool ok = WindhawkBridge::saveAndApplyMod(m_mods[modIndex], restartExpChk->isChecked(), &msg);
        if (m_modsFeedbackLabel) {
            m_modsFeedbackLabel->setStyleSheet(ok ? "color: #6CCB5F; font-size: 12px;" : "color: #FF99A4; font-size: 12px;");
            m_modsFeedbackLabel->setText(msg);
        }
    });

    // === 3. Вкладки: Настройки (выпадающие списки!) / Описание Readme (+ Перевод) / О моде ===
    auto* tabs = new QTabWidget(this);
    tabs->setStyleSheet(
        "QTabWidget::pane { background-color: rgba(255,255,255,0.035); border: 1px solid rgba(255,255,255,0.11); border-radius: 8px; }"
        "QTabBar::tab { background: rgba(255,255,255,0.05); color: rgba(255,255,255,0.75); "
        "padding: 6px 12px; border-top-left-radius: 6px; border-top-right-radius: 6px; margin-right: 3px; font-size: 11.5px; }"
        "QTabBar::tab:selected { background: rgba(96,205,255,0.20); color: #FFFFFF; font-weight: 600; }"
    );

    // --- Вкладка 1: Полные настройки с выпадающими списками ---
    auto* settingsTab = new QWidget(tabs);
    settingsTab->setStyleSheet("background: transparent;");
    auto* sOuter = new QVBoxLayout(settingsTab);
    sOuter->setContentsMargins(8, 8, 8, 8);
    sOuter->setSpacing(6);

    auto* filterEdit = new QLineEdit(settingsTab);
    filterEdit->setPlaceholderText("Поиск по настройкам (название, ключ или описание)...");
    filterEdit->setClearButtonEnabled(true);
    filterEdit->setStyleSheet("QLineEdit { background: rgba(255,255,255,0.07); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.15); border-radius: 6px; padding: 5px 9px; font-size: 11.5px; }");
    sOuter->addWidget(filterEdit);

    auto* sScroll = new QScrollArea(settingsTab);
    sScroll->setWidgetResizable(true);
    sScroll->setFrameShape(QFrame::NoFrame);
    sScroll->setStyleSheet("background: transparent;");
    auto* sContainer = new QWidget(sScroll);
    sContainer->setStyleSheet("background: transparent;");
    auto* sList = new QVBoxLayout(sContainer);
    sList->setContentsMargins(0, 0, 4, 0);
    sList->setSpacing(6);

    QVector<QPair<QString, QWidget*>> settingCards;

    if (liveSettings.isEmpty()) {
        auto* noSetLbl = new QLabel("У этого мода нет пользовательских настроек (работает автоматически при включении).", sContainer);
        noSetLbl->setWordWrap(true);
        noSetLbl->setStyleSheet("color: rgba(255,255,255,0.60); font-size: 12px; padding: 8px;");
        sList->addWidget(noSetLbl);
    }

    for (const auto& st : liveSettings) {
        auto* fCard = new QFrame(sContainer);
        fCard->setStyleSheet("QFrame { background-color: rgba(255,255,255,0.045); border: 1px solid rgba(255,255,255,0.09); border-radius: 7px; }");
        auto* fl = new QVBoxLayout(fCard);
        fl->setContentsMargins(10, 7, 10, 7);
        fl->setSpacing(4);

        auto* topRow = new QHBoxLayout();
        QString labelText = (st.displayNameRu != st.displayName && !st.displayNameRu.isEmpty())
            ? QString("<b>%1</b> <span style='color:rgba(255,255,255,0.48); font-size:10.5px;'>(%2 • %3)</span>").arg(st.displayNameRu, st.displayName, st.key)
            : QString("<b>%1</b> <span style='color:rgba(255,255,255,0.48); font-size:10.5px;'>(%2)</span>").arg(st.displayName, st.key);
        auto* lbl = new QLabel(labelText, fCard);
        lbl->setWordWrap(true);
        lbl->setStyleSheet("color: #FFFFFF; font-size: 12px; border: none; background: transparent;");
        topRow->addWidget(lbl, 1);

        auto* trSetBtn = new QPushButton("A⇄Я", fCard);
        trSetBtn->setFixedSize(34, 20);
        trSetBtn->setCursor(Qt::PointingHandCursor);
        trSetBtn->setToolTip("Перевести название и описание этой настройки на русский");
        trSetBtn->setStyleSheet("QPushButton { background: rgba(96,205,255,0.14); color: #8AE2FF; border: 1px solid rgba(96,205,255,0.32); border-radius: 4px; font-size: 10px; font-weight: 700; } QPushButton:hover { background: rgba(96,205,255,0.30); color: #FFFFFF; }");
        topRow->addWidget(trSetBtn);

        auto* resetBtn = new QPushButton("↺", fCard);
        resetBtn->setFixedSize(22, 20);
        resetBtn->setCursor(Qt::PointingHandCursor);
        resetBtn->setToolTip(QString("Сбросить к значению по умолчанию: %1").arg(st.defaultValue.isEmpty() ? "(пусто)" : st.defaultValue));
        resetBtn->setStyleSheet("QPushButton { background: rgba(255,255,255,0.06); color: rgba(255,255,255,0.72); border: none; border-radius: 4px; font-size: 12px; } QPushButton:hover { background: rgba(96,205,255,0.28); color: #FFFFFF; }");
        topRow->addWidget(resetBtn);
        fl->addLayout(topRow);

        connect(trSetBtn, &QPushButton::clicked, this, [this, lbl, trSetBtn, stName = st.displayName, stDesc = st.description, stKey = st.key]() {
            trSetBtn->setEnabled(false);
            const QString src = stName + (stDesc.isEmpty() ? QString() : ("\n" + stDesc));
            std::thread([this, lbl, trSetBtn, src, stKey]() {
                bool ok = false;
                QString prov;
                QString ru = AiAssistant::translateTextToRu(src, &ok, &prov);
                QMetaObject::invokeMethod(this, [lbl, trSetBtn, ru, stKey]() {
                    trSetBtn->setEnabled(true);
                    if (!ru.isEmpty()) {
                        lbl->setText(QString("<b>%1</b> <span style='color:rgba(255,255,255,0.48); font-size:10.5px;'>(%2)</span>").arg(ru.toHtmlEscaped().replace("\n", "<br>"), stKey));
                    }
                }, Qt::QueuedConnection);
            }).detach();
        });

        if (!st.description.isEmpty()) {
            auto* hint = new QLabel(st.description, fCard);
            hint->setWordWrap(true);
            hint->setStyleSheet("color: rgba(255,255,255,0.62); font-size: 10.8px; border: none; background: transparent;");
            fl->addWidget(hint);
        }

        auto writeSetting = [this, realModId, sandbox](const QString& key, const QString& type, const QString& rawVal) {
            sandbox->updateSettingValue(key, rawVal);
            QString err;
            bool ok = WindhawkSourceParser::writeLiveRegistrySetting(realModId, key, type, rawVal, &err);
            if (m_modsFeedbackLabel) {
                m_modsFeedbackLabel->setStyleSheet(ok ? "color: #6CCB5F; font-size: 11.5px;" : "color: #FF99A4; font-size: 11.5px;");
                m_modsFeedbackLabel->setText(ok ? QString("Применено: %1 = %2 (Windhawk обновится автоматически)").arg(key, rawVal.isEmpty() ? "(пусто)" : rawVal) : err);
            }
        };

        if (st.type == "choice" && !st.options.isEmpty()) {
            auto* cb = new QComboBox(fCard);
            cb->setFocusPolicy(Qt::StrongFocus);
            cb->installEventFilter(new NoWheelFilter(cb));
            cb->setMaxVisibleItems(18);
            cb->setStyleSheet(
                "QComboBox { background-color: rgba(255,255,255,0.09); color: #FFFFFF; "
                "border: 1px solid rgba(96,205,255,0.32); border-radius: 6px; padding: 5px 9px; font-size: 12px; }"
                "QComboBox QAbstractItemView { background-color: #20242D; color: #FFFFFF; selection-background-color: #1F5B7A; border: 1px solid rgba(96,205,255,0.35); }"
            );
            int curIdx = -1;
            for (int k = 0; k < st.options.size(); ++k) {
                cb->addItem(st.options[k].label, st.options[k].value);
                if (st.options[k].value == st.currentValue) curIdx = k;
            }
            if (curIdx >= 0) {
                cb->setCurrentIndex(curIdx);
            } else if (!st.currentValue.isEmpty()) {
                cb->addItem(st.currentValue + " (текущее)", st.currentValue);
                cb->setCurrentIndex(cb->count() - 1);
            }
            connect(cb, &QComboBox::currentIndexChanged, this, [this, cb, stKey = st.key, writeSetting](int idx) {
                if (m_syncingModControls || idx < 0) return;
                writeSetting(stKey, "choice", cb->itemData(idx).toString());
            });
            connect(resetBtn, &QPushButton::clicked, this, [cb, defVal = st.defaultValue]() {
                int i = cb->findData(defVal);
                if (i >= 0) cb->setCurrentIndex(i);
            });
            fl->addWidget(cb);
        } else if (st.type == "bool") {
            auto* chk = new QCheckBox("Включено", fCard);
            chk->setChecked(st.currentValue == "1" || st.currentValue.compare("true", Qt::CaseInsensitive) == 0);
            chk->setStyleSheet("color: #6CCB5F; font-size: 12px; border: none; background: transparent;");
            connect(chk, &QCheckBox::toggled, this, [this, stKey = st.key, writeSetting](bool checked) {
                if (m_syncingModControls) return;
                writeSetting(stKey, "bool", checked ? "1" : "0");
            });
            connect(resetBtn, &QPushButton::clicked, this, [chk, defVal = st.defaultValue]() {
                chk->setChecked(defVal == "1" || defVal.compare("true", Qt::CaseInsensitive) == 0);
            });
            fl->addWidget(chk);
        } else if (st.type == "int") {
            auto* row = new QHBoxLayout();
            auto* spin = new QSpinBox(fCard);
            spin->setFocusPolicy(Qt::StrongFocus);
            spin->installEventFilter(new NoWheelFilter(spin));
            spin->setRange(st.minInt, st.maxInt);
            spin->setValue(qBound(st.minInt, st.currentValue.toInt(), st.maxInt));
            spin->setStyleSheet("QSpinBox { background: rgba(255,255,255,0.08); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.16); border-radius: 5px; padding: 3px 6px; font-size: 12px; min-width: 78px; }");
            row->addWidget(spin);

            if (st.maxInt - st.minInt <= 1000 && st.maxInt - st.minInt > 0) {
                auto* sld = new QSlider(Qt::Horizontal, fCard);
                sld->setRange(st.minInt, st.maxInt);
                sld->setValue(spin->value());
                connect(sld, &QSlider::valueChanged, spin, &QSpinBox::setValue);
                connect(spin, QOverload<int>::of(&QSpinBox::valueChanged), sld, &QSlider::setValue);
                row->addWidget(sld, 1);
            } else {
                row->addStretch();
            }
            connect(spin, QOverload<int>::of(&QSpinBox::valueChanged), this, [this, stKey = st.key, writeSetting](int val) {
                if (m_syncingModControls) return;
                writeSetting(stKey, "int", QString::number(val));
            });
            connect(resetBtn, &QPushButton::clicked, this, [spin, defVal = st.defaultValue]() {
                spin->setValue(defVal.toInt());
            });
            fl->addLayout(row);
        } else {
            auto* ed = new QLineEdit(st.currentValue, fCard);
            ed->setStyleSheet("QLineEdit { background: rgba(255,255,255,0.08); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.16); border-radius: 5px; padding: 4px 8px; font-size: 12px; }");
            connect(ed, &QLineEdit::editingFinished, this, [this, ed, stKey = st.key, writeSetting]() {
                if (m_syncingModControls) return;
                writeSetting(stKey, "string", ed->text());
            });
            connect(resetBtn, &QPushButton::clicked, this, [ed, defVal = st.defaultValue, stKey = st.key, writeSetting]() {
                ed->setText(defVal);
                writeSetting(stKey, "string", defVal);
            });
            fl->addWidget(ed);
        }

        sList->addWidget(fCard);
        settingCards.append({(st.displayNameRu + " " + st.displayName + " " + st.key + " " + st.description).toLower(), fCard});
    }

    sList->addStretch();
    sScroll->setWidget(sContainer);
    sOuter->addWidget(sScroll, 1);

    connect(filterEdit, &QLineEdit::textChanged, this, [settingCards](const QString& q) {
        QString ql = q.trimmed().toLower();
        for (const auto& pair : settingCards) {
            pair.second->setVisible(ql.isEmpty() || pair.first.contains(ql));
        }
    });

    tabs->addTab(settingsTab, QString("⚙ Настройки (%1)").arg(liveSettings.size()));

    // --- Вкладка 2: Полное описание Readme + Скриншоты (i.imgur.com и др.) + Перевод ---
    auto* readmeTab = new QWidget(tabs);
    readmeTab->setStyleSheet("background: transparent;");
    auto* rl = new QVBoxLayout(readmeTab);
    rl->setContentsMargins(8, 8, 8, 8);
    rl->setSpacing(6);

    auto* rToolbar = new QHBoxLayout();
    auto* translateBtn = new QPushButton("🌐 Перевести", readmeTab);
    translateBtn->setCursor(Qt::PointingHandCursor);
    translateBtn->setStyleSheet(whBtnStyle);
    auto* origBtn = new QPushButton("Оригинал", readmeTab);
    origBtn->setStyleSheet(btnStyle);
    auto* reloadShotsBtn = new QPushButton("↻ Скриншоты", readmeTab);
    reloadShotsBtn->setCursor(Qt::PointingHandCursor);
    reloadShotsBtn->setToolTip("Повторно загрузить скриншоты из Readme (в т.ч. i.imgur.com / GitHub)");
    reloadShotsBtn->setStyleSheet(btnStyle);
    auto* trStatusLbl = new QLabel(readmeTab);
    trStatusLbl->setStyleSheet("color: rgba(255,255,255,0.60); font-size: 10.5px;");
    rToolbar->addWidget(translateBtn);
    rToolbar->addWidget(origBtn);
    rToolbar->addWidget(reloadShotsBtn);
    rToolbar->addWidget(trStatusLbl, 1);
    rl->addLayout(rToolbar);

    auto* browser = new QTextBrowser(readmeTab);
    browser->setOpenExternalLinks(true);
    browser->setStyleSheet("QTextBrowser { background: rgba(15,20,30,0.65); color: #E8EEF7; border: 1px solid rgba(255,255,255,0.10); border-radius: 6px; padding: 8px; }");
    QString rawReadme = parsed.readmeMarkdown.isEmpty() ? mod.description : parsed.readmeMarkdown;

    // Общее состояние скриншотов и активного текста Readme (сохраняет скриншоты при переводе!)
    struct ReadmeImageState {
        QString activeMarkdown;
        QHash<QString, QString> loadedResMap;
        QSet<QString> failedUrls;
        QStringList allUrls;
        std::atomic_bool cancelled{false};
    };
    auto imgState = std::make_shared<ReadmeImageState>();
    imgState->activeMarkdown = rawReadme;
    imgState->allUrls = WindhawkSourceParser::extractImageUrls(rawReadme);

    QPointer<QTextBrowser> browserPtr = browser;
    QPointer<QLabel> statusPtr = trStatusLbl;
    QPointer<QPushButton> trBtnPtr = translateBtn;
    QPointer<WindhawkModSandboxWidget> sandboxPtr = sandbox;

    auto rerenderReadme = [browserPtr, imgState]() {
        if (!browserPtr) return;
        int scrollPos = browserPtr->verticalScrollBar() ? browserPtr->verticalScrollBar()->value() : 0;
        browserPtr->setHtml(WindhawkSourceParser::markdownToDarkHtml(
            imgState->activeMarkdown, imgState->loadedResMap, imgState->failedUrls));
        if (browserPtr->verticalScrollBar()) {
            browserPtr->verticalScrollBar()->setValue(scrollPos);
        }
    };

    // Очищаем фоновую загрузку при уничтожении QTextBrowser (при переключении на другой мод)
    connect(browser, &QObject::destroyed, [imgState]() {
        imgState->cancelled.store(true);
    });

    auto startLoadScreenshots = [this, browserPtr, sandboxPtr, statusPtr, imgState, rerenderReadme](bool forceRefresh) {
        if (!browserPtr) return;
        if (imgState->allUrls.isEmpty()) {
            if (sandboxPtr) sandboxPtr->setScreenshotStatus("В описании Readme этого мода нет ссылок на скриншоты.");
            return;
        }
        if (forceRefresh) {
            imgState->loadedResMap.clear();
            imgState->failedUrls.clear();
            if (sandboxPtr) sandboxPtr->clearScreenshots();
        }

        QStringList toFetch;
        int cachedHit = 0;
        for (const QString& url : imgState->allUrls) {
            if (!forceRefresh) {
                QByteArray cached = WindhawkSourceParser::loadCachedImage(url);
                if (!cached.isEmpty()) {
                    QImage img = QImage::fromData(cached);
                    if (!img.isNull()) {
                        QImage scaled = (img.width() > 540) ? img.scaledToWidth(540, Qt::SmoothTransformation) : img;
                        QString resKey = "whimg://cache/" + QString::number(qHash(url));
                        browserPtr->document()->addResource(QTextDocument::ImageResource, QUrl(resKey), scaled);
                        imgState->loadedResMap.insert(url, resKey);
                        if (sandboxPtr) sandboxPtr->addScreenshot(url, img, cached);
                        ++cachedHit;
                        continue;
                    }
                }
            }
            toFetch.append(url);
        }

        rerenderReadme();

        if (toFetch.isEmpty()) {
            if (statusPtr) statusPtr->setText(QString("Скриншоты: %1 (из кэша)").arg(cachedHit));
            return;
        }

        if (statusPtr) statusPtr->setText(QString("Загрузка скриншотов: %1/%2…").arg(cachedHit).arg(imgState->allUrls.size()));
        if (sandboxPtr) sandboxPtr->setScreenshotStatus(QString("Загрузка скриншотов (i.imgur.com и др.): %1/%2…").arg(cachedHit).arg(imgState->allUrls.size()));

        std::thread([this, browserPtr, sandboxPtr, statusPtr, imgState, rerenderReadme, toFetch, forceRefresh]() {
            const int total = imgState->allUrls.size();
            for (const QString& url : toFetch) {
                if (imgState->cancelled.load()) return;
                int httpStatus = 0;
                QString err;
                QByteArray bytes = WindhawkSourceParser::loadOrDownloadImage(url, forceRefresh, &httpStatus, &err);
                if (imgState->cancelled.load()) return;

                QImage img;
                if (!bytes.isEmpty()) {
                    img = QImage::fromData(bytes);
                }
                QImage scaled;
                if (!img.isNull()) {
                    scaled = (img.width() > 540) ? img.scaledToWidth(540, Qt::SmoothTransformation) : img;
                }

                QMetaObject::invokeMethod(this, [browserPtr, sandboxPtr, statusPtr, imgState, rerenderReadme, url, img, scaled, bytes, total]() {
                    if (!browserPtr || imgState->cancelled.load()) return;
                    if (!scaled.isNull()) {
                        QString resKey = "whimg://cache/" + QString::number(qHash(url));
                        browserPtr->document()->addResource(QTextDocument::ImageResource, QUrl(resKey), scaled);
                        imgState->loadedResMap.insert(url, resKey);
                        imgState->failedUrls.remove(url);
                        if (sandboxPtr) sandboxPtr->addScreenshot(url, img, bytes);
                    } else {
                        imgState->failedUrls.insert(url);
                    }
                    rerenderReadme();

                    int okCnt = imgState->loadedResMap.size();
                    int failCnt = imgState->failedUrls.size();
                    if (statusPtr) {
                        if (okCnt + failCnt < total) {
                            statusPtr->setText(QString("Загрузка скриншотов: %1/%2…").arg(okCnt + failCnt).arg(total));
                        } else if (failCnt == 0) {
                            statusPtr->setText(QString("Скриншоты: %1 загружено").arg(okCnt));
                        } else {
                            statusPtr->setText(QString("Скриншоты: %1 ок, %2 не загрузились").arg(okCnt).arg(failCnt));
                        }
                    }
                    if (sandboxPtr && okCnt == 0 && okCnt + failCnt >= total) {
                        sandboxPtr->setScreenshotStatus("Не удалось загрузить скриншоты (проверьте доступность i.imgur.com или нажмите «↻ Скриншоты»).");
                    }
                }, Qt::QueuedConnection);
            }
        }).detach();
    };

    connect(reloadShotsBtn, &QPushButton::clicked, this, [startLoadScreenshots]() {
        startLoadScreenshots(true);
    });

    // Первый рендер + мгновенный подхват кэша и фоновая загрузка i.imgur.com
    rerenderReadme();
    startLoadScreenshots(false);

    // Если перевод уже есть в кэше QSettings — сразу показываем подсказку
    QSettings stCache("StereoTipLab", "StereoTweaker");
    const QString cacheKey = "AiTranslationCache/wh_readme_" + realModId;
    QString cachedRu = stCache.value(cacheKey).toString();
    if (!cachedRu.isEmpty() && imgState->allUrls.isEmpty()) {
        trStatusLbl->setText("Есть сохранённый перевод RU");
    }

    connect(origBtn, &QPushButton::clicked, this, [imgState, rerenderReadme, statusPtr, rawReadme]() {
        imgState->activeMarkdown = rawReadme;
        rerenderReadme();
        if (statusPtr) statusPtr->setText("Показан оригинал");
    });

    connect(translateBtn, &QPushButton::clicked, this, [this, browserPtr, statusPtr, trBtnPtr, rawReadme, cacheKey, imgState, rerenderReadme]() {
        QSettings sc("StereoTipLab", "StereoTweaker");
        QString cached = sc.value(cacheKey).toString();
        if (!cached.isEmpty()) {
            imgState->activeMarkdown = cached;
            rerenderReadme();
            if (statusPtr) statusPtr->setText("Показан перевод RU (из кэша)");
            return;
        }
        if (trBtnPtr) trBtnPtr->setEnabled(false);
        if (statusPtr) statusPtr->setText("Перевод через ИИ...");

        QString chunk = rawReadme.left(6000);
        std::thread([this, browserPtr, statusPtr, trBtnPtr, chunk, cacheKey, imgState, rerenderReadme]() {
            bool ok = false;
            QString provider;
            QString ru = AiAssistant::translateTextToRu(chunk, &ok, &provider);
            QMetaObject::invokeMethod(this, [browserPtr, statusPtr, trBtnPtr, ru, ok, provider, cacheKey, imgState, rerenderReadme]() {
                if (trBtnPtr) trBtnPtr->setEnabled(true);
                if (ok && !ru.trimmed().isEmpty()) {
                    QSettings sc("StereoTipLab", "StereoTweaker");
                    sc.setValue(cacheKey, ru);
                    imgState->activeMarkdown = ru;
                    rerenderReadme();
                    if (statusPtr) statusPtr->setText(QString("Переведено (%1, сохранено в кэш)").arg(provider.isEmpty() ? "Онлайн" : provider));
                } else {
                    imgState->activeMarkdown = ru;
                    rerenderReadme();
                    if (statusPtr) statusPtr->setText("Нет доступа к онлайн-переводу и локальному ИИ");
                }
            }, Qt::QueuedConnection);
        }).detach();
    });

    rl->addWidget(browser, 1);
    tabs->addTab(readmeTab, "📖 Описание (Readme)");

    // --- Вкладка 3: Информация о моде и пути ---
    auto* infoTab = new QWidget(tabs);
    infoTab->setStyleSheet("background: transparent;");
    auto* il = new QVBoxLayout(infoTab);
    il->setContentsMargins(10, 10, 10, 10);
    il->setSpacing(6);

    QString infoHtml = QString(
        "<div style='font-size:12px; color:#E8EEF7; line-height:1.5;'>"
        "<b>ID мода Windhawk:</b> <code>%1</code><br>"
        "<b>Ключ реестра:</b> <code>HKLM\\SOFTWARE\\Windhawk\\Engine\\Mods\\%1</code><br>"
        "<b>Исходник (.wh.cpp):</b> <code>%2</code><br>"
        "<b>Автор:</b> %3<br>"
        "<b>Версия:</b> %4<br>"
        "<b>Процессы:</b> %5<br>"
        "<b>Статус в каталоге:</b> %6"
        "</div>")
        .arg(realModId,
             parsed.foundSource ? parsed.sourceFilePath : "Не найден (мод ещё не скачан в Windhawk)",
             parsed.author.isEmpty() ? "—" : parsed.author,
             parsed.version.isEmpty() ? "—" : parsed.version,
             parsed.includes.isEmpty() ? mod.targetProcess : parsed.includes.join(", "),
             mod.sourceBadge);
    auto* infoLbl = new QLabel(infoHtml, infoTab);
    infoLbl->setWordWrap(true);
    infoLbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
    infoLbl->setStyleSheet("background: transparent;");
    il->addWidget(infoLbl);

    auto* pathBtnRow = new QHBoxLayout();
    auto* openFolderBtn = new QPushButton("Папка ModsSource", infoTab); openFolderBtn->setStyleSheet(btnStyle);
    auto* openRegBtn = new QPushButton("Открыть в Regedit", infoTab); openRegBtn->setStyleSheet(btnStyle);
    pathBtnRow->addWidget(openFolderBtn);
    pathBtnRow->addWidget(openRegBtn);
    pathBtnRow->addStretch();
    il->addLayout(pathBtnRow);

    connect(openFolderBtn, &QPushButton::clicked, this, [this]() {
        QString err;
        if (!WindhawkBridge::openModsSourceFolder(&err) && m_modsFeedbackLabel) {
            m_modsFeedbackLabel->setText(err);
        }
    });
    connect(openRegBtn, &QPushButton::clicked, this, [realModId]() {
        ScannedMenuEntry dummy;
        dummy.hiveName = "HKLM";
        dummy.regKeyPath = "SOFTWARE\\Windhawk\\Engine\\Mods\\" + realModId;
        ContextMenuEditor::openEntryInRegedit(dummy, nullptr);
    });

    if (!parsed.github.isEmpty() || !parsed.homepage.isEmpty()) {
        auto* linksLbl = new QLabel(infoTab);
        linksLbl->setOpenExternalLinks(true);
        QStringList lks;
        if (!parsed.github.isEmpty()) lks << QString("<a style='color:#60CDFF;' href='%1'>GitHub автора</a>").arg(parsed.github);
        if (!parsed.homepage.isEmpty()) lks << QString("<a style='color:#60CDFF;' href='%1'>Сайт автора</a>").arg(parsed.homepage);
        linksLbl->setText(lks.join("   •   "));
        il->addWidget(linksLbl);
    }

    il->addStretch();
    tabs->addTab(infoTab, "ℹ О моде и пути");

    m_modRightWindowLayout->addWidget(tabs, 1);
    m_syncingModControls = false;
}

ContextTarget MainWindow::currentTarget() const {
    return m_targetCombo ? static_cast<ContextTarget>(m_targetCombo->currentData().toInt()) : ContextTarget::DesktopBackground;
}
QString MainWindow::currentFileOrExt() const { return m_filePathEdit ? m_filePathEdit->text().trimmed() : QString(".txt"); }
MenuViewLayer MainWindow::currentMenuLayer() const {
    return m_viewModeCombo ? static_cast<MenuViewLayer>(m_viewModeCombo->currentData().toInt()) : MenuViewLayer::ModernWin11;
}
bool MainWindow::isModernViewSelected() const { return currentMenuLayer() == MenuViewLayer::ModernWin11; }

void MainWindow::scanAndPopulateTree(bool) {
    if (!m_entriesTree) return;
    ContextTarget target = currentTarget();
    QString fileOrExt = currentFileOrExt();
    MenuViewLayer layer = currentMenuLayer();
    const bool modernView = (layer == MenuViewLayer::ModernWin11);
    m_scannedEntries = ContextMenuEditor::scanEntriesForTarget(target, fileOrExt, layer);

    auto entryStableKey = [](const ScannedMenuEntry& e) -> QString {
        return e.hiveName + "|" + (e.regKeyPath.isEmpty() ? e.title : e.regKeyPath);
    };

    // Карта горячих клавиш для отображения в таблице
    QHash<QString, QString> hkMap;
    for (const auto& hk : m_ctxHotkeys) hkMap[hk.entryKey] = hk.sequence;

    m_entriesTree->blockSignals(true);
    m_entriesTree->clear();
    for (int i = 0; i < m_scannedEntries.size(); ++i) {
        const auto& e = m_scannedEntries[i];
        bool vis = modernView ? e.isModernVisible : e.isClassicVisible;
        auto* parentItem = new QTreeWidgetItem(m_entriesTree);
        const bool lockedItem = (!e.canEdit && !e.canReorder);
        QString dispTitle = e.hasSubmenu ? (e.title + "  ›") : e.title;
        if (lockedItem) dispTitle.prepend("🔒 ");
        parentItem->setText(0, dispTitle);
        if (lockedItem) {
            parentItem->setToolTip(0, "Системный пункт Windows — редактирование и изменение порядка ограничены ОС");
            for (int c = 0; c < 4; ++c) parentItem->setForeground(c, QColor(255, 255, 255, 118));
        }

        QString layerTag = e.category == MenuEntryCategory::ModernPackage ? "Win 11"
                         : (e.worksInModernMenu ? "Системный"
                         : (e.isHandler ? "Классика (COM)" : (e.hiveName == "HKCU" ? "Пользовательский" : "Системный")));
        parentItem->setText(1, layerTag);

        QStringList flags;
        if (e.position.compare("Top", Qt::CaseInsensitive) == 0) flags << "Сверху";
        else if (e.position.compare("Bottom", Qt::CaseInsensitive) == 0) flags << "Снизу";
        if (e.separatorBefore) flags << "Раздел. ↑";
        if (e.separatorAfter) flags << "Раздел. ↓";
        if (e.isExtended) flags << "Shift";
        if (e.hasUacShield) flags << "UAC";
        if (e.isHiddenByVelocity) flags << "Скрыт Win";
        if (e.isShowMoreOptions) flags << "Shift+F10";
        parentItem->setText(2, flags.isEmpty() ? "—" : flags.join(", "));
        const QString hkSeq = hkMap.value(entryStableKey(e));
        parentItem->setText(3, hkSeq.isEmpty() ? e.appName : ("⌨ " + hkSeq));
        if (!hkSeq.isEmpty()) parentItem->setForeground(3, QColor("#FCE100"));

        QPixmap pm = ContextMenuPreviewWidget::loadMenuIcon(e.iconPath, 16);
        if (!pm.isNull()) parentItem->setIcon(0, QIcon(pm));

        if (!vis) {
            for (int c = 0; c < 4; ++c) parentItem->setForeground(c, QColor(255, 255, 255, 105));
        } else if (e.isExtended) {
            parentItem->setForeground(0, QColor(255, 255, 255, 185));
        }

        Qt::ItemFlags itFlags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
        if (e.canToggle) {
            itFlags |= Qt::ItemIsUserCheckable;
            parentItem->setCheckState(0, vis ? Qt::Checked : Qt::Unchecked);
        }
        parentItem->setFlags(itFlags);
        parentItem->setData(0, Qt::UserRole, i);
        parentItem->setData(0, Qt::UserRole + 1, -1);

        for (int s = 0; s < e.subItems.size(); ++s) {
            auto* child = new QTreeWidgetItem(parentItem);
            child->setText(0, "↳ " + e.subItems[s].title);
            child->setText(1, e.subItems[s].readOnly ? "Справка" : "Подпункт");
            child->setText(2, "—");
            child->setText(3, e.appName);
            Qt::ItemFlags cf = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
            if (!e.subItems[s].readOnly) {
                cf |= Qt::ItemIsUserCheckable;
                child->setCheckState(0, e.subItems[s].checked ? Qt::Checked : Qt::Unchecked);
            }
            child->setFlags(cf);
            child->setData(0, Qt::UserRole, i);
            child->setData(0, Qt::UserRole + 1, s);
        }
    }
    m_entriesTree->blockSignals(false);

    if (m_scannedEntries.isEmpty()) {
        selectEntryInInspector(-1);
    } else if (m_selectedCtxIdx >= 0 && m_selectedCtxIdx < m_scannedEntries.size()) {
        selectEntryInInspector(m_selectedCtxIdx);
    } else {
        selectEntryInInspector(0);
    }
}

void MainWindow::selectEntryInInspector(int idx) {
    m_selectedCtxIdx = idx;
    if (!m_inspBadgeLbl || !m_inspTitleEdit) return;

    if (idx < 0 || idx >= m_scannedEntries.size()) {
        m_inspBadgeLbl->setText("Выберите пункт слева или через ПКМ в песочнице");
        m_inspBadgeLbl->setStyleSheet("color: rgba(255,255,255,0.65); font-size: 11.5px; font-weight: 600;");
        m_inspNoteLbl->clear();
        m_inspIconPreview->clear();
        m_inspTitleEdit->clear();
        m_inspCmdEdit->clear();
        m_inspIconEdit->clear();
        m_inspAppliesToEdit->clear();
        m_inspKeyPathLbl->clear();
        m_inspSaveBtn->setEnabled(false);
        m_inspUpBtn->setEnabled(false);
        m_inspDownBtn->setEnabled(false);
        m_inspDupBtn->setEnabled(false);
        m_inspRegeditBtn->setEnabled(false);
        m_inspDelBtn->setEnabled(false);
        return;
    }

    const ScannedMenuEntry& e = m_scannedEntries[idx];
    const bool modernView = (currentMenuLayer() == MenuViewLayer::ModernWin11);
    const bool vis = modernView ? e.isModernVisible : e.isClassicVisible;

    if (e.worksInModernMenu && e.category == MenuEntryCategory::ModernPackage) {
        m_inspBadgeLbl->setText("🟢 Работает в новом меню Win 11");
        m_inspBadgeLbl->setStyleSheet("color: #6CCB5F; font-size: 11.5px; font-weight: 600;");
    } else if (e.worksInModernMenu) {
        m_inspBadgeLbl->setText("🔒 Системный пункт Windows 11");
        m_inspBadgeLbl->setStyleSheet("color: #60CDFF; font-size: 11.5px; font-weight: 600;");
    } else {
        m_inspBadgeLbl->setText("🟡 Классическое меню (Shift+F10 / Доп. параметры)");
        m_inspBadgeLbl->setStyleSheet("color: #FCE100; font-size: 11.5px; font-weight: 600;");
    }
    m_inspNoteLbl->setText(e.menuLayerNote);

    QPixmap pm = ContextMenuPreviewWidget::loadMenuIcon(e.iconPath, 20);
    if (!pm.isNull()) m_inspIconPreview->setPixmap(pm);
    else m_inspIconPreview->setText("•");

    m_inspTitleEdit->setText(e.title);
    m_inspCmdEdit->setText(e.command);
    m_inspIconEdit->setText(e.iconPath);
    m_inspAppliesToEdit->setText(e.appliesTo);

    if (e.position.compare("Top", Qt::CaseInsensitive) == 0) m_inspPosCombo->setCurrentIndex(1);
    else if (e.position.compare("Bottom", Qt::CaseInsensitive) == 0) m_inspPosCombo->setCurrentIndex(2);
    else m_inspPosCombo->setCurrentIndex(0);

    m_inspVisibleChk->setChecked(vis);
    m_inspSepBeforeChk->setChecked(e.separatorBefore);
    m_inspSepAfterChk->setChecked(e.separatorAfter);
    m_inspExtendedChk->setChecked(e.isExtended);
    m_inspUacChk->setChecked(e.hasUacShield);
    m_inspNoWorkDirChk->setChecked(e.noWorkingDirectory);

    m_inspTitleEdit->setEnabled(e.canEdit);
    m_inspCmdEdit->setEnabled(e.canEdit);
    m_inspIconEdit->setEnabled(e.canEdit);
    m_inspAppliesToEdit->setEnabled(e.canEdit);
    m_inspPosCombo->setEnabled(e.canReorder);
    m_inspVisibleChk->setEnabled(e.canToggle);
    m_inspSepBeforeChk->setEnabled(e.canEdit);
    m_inspSepAfterChk->setEnabled(e.canEdit);
    m_inspExtendedChk->setEnabled(e.canEdit);
    m_inspUacChk->setEnabled(e.canEdit);
    m_inspNoWorkDirChk->setEnabled(e.canEdit);

    if (m_inspHotkeyEdit) {
        const QString ek = e.hiveName + "|" + (e.regKeyPath.isEmpty() ? e.title : e.regKeyPath);
        QString foundSeq;
        for (const auto& hk : m_ctxHotkeys) {
            if (hk.entryKey == ek) { foundSeq = hk.sequence; break; }
        }
        m_inspHotkeyEdit->setKeySequence(foundSeq.isEmpty() ? QKeySequence() : QKeySequence(foundSeq));
        m_inspHotkeyEdit->setEnabled(!e.command.isEmpty() || e.canEdit);
    }

    m_inspSaveBtn->setEnabled(e.canEdit || e.canToggle);
    m_inspUpBtn->setEnabled(e.canReorder);
    m_inspDownBtn->setEnabled(e.canReorder);
    if (m_ctxMoveUpBtn) m_ctxMoveUpBtn->setEnabled(e.canReorder);
    if (m_ctxMoveDownBtn) m_ctxMoveDownBtn->setEnabled(e.canReorder);
    if (m_ctxRenameBtn) m_ctxRenameBtn->setEnabled(e.canEdit);
    if (m_ctxSepBtn) m_ctxSepBtn->setEnabled(e.canEdit);
    if (m_ctxDelBtn) m_ctxDelBtn->setEnabled(e.canDeletePermanently);
    if (!e.canEdit && !e.canReorder) {
        m_inspNoteLbl->setText("🔒 Системный пункт Windows — недоступен для редактирования, переименования и перестановки.");
    } else if (e.verbKeyName.contains("StereoMoveTo", Qt::CaseInsensitive) || e.verbKeyName.contains("StereoCopyTo", Qt::CaseInsensitive)) {
        m_inspNoteLbl->setText("📁 Список папок для «Переместить в…» и «Копировать в…» настраивается на вкладке «⚡ Пресеты и папки».");
    }
    m_inspDupBtn->setEnabled(e.canEdit && !e.isHandler);
    m_inspRegeditBtn->setEnabled(e.hiveName != "SYS" && !e.regKeyPath.isEmpty());
    m_inspDelBtn->setEnabled(e.canDeletePermanently);

    m_inspKeyPathLbl->setText(e.hiveName == "SYS"
        ? "Системный элемент оболочки Explorer"
        : QString("Ключ: %1\\%2%3").arg(e.hiveName, e.regKeyPath,
            e.clsid.isEmpty() ? QString() : QString("\nCLSID: %1").arg(e.clsid)));
}

void MainWindow::openEditContextMenuEntryDialog(int idx) {
    selectEntryInInspector(idx);
    if (m_ctxSideTabs) m_ctxSideTabs->setCurrentIndex(0);
}

void MainWindow::refreshInstalledCandidatesCombo() {
    if (!m_installedAppsCombo) return;
    m_installedAppsCombo->clear();
    m_installedCandidates = ContextMenuEditor::scanInstalledCandidates();
    for (const auto& c : m_installedCandidates) m_installedAppsCombo->addItem(QString("%1 (%2)").arg(c.displayTitle, c.appName));
}

    void MainWindow::openDonateDialog() {
        QString currentUrl = WindhawkBridge::donateUrl().trimmed();
        if (currentUrl.isEmpty()) currentUrl = "https://pay.cloudtips.ru/p/4d5ce92c";
        QDesktopServices::openUrl(QUrl(currentUrl));
    }

void MainWindow::openDefenderExclusionsDialog() {
    QString exePath = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    QString appDir = QDir::toNativeSeparators(QCoreApplication::applicationDirPath());
    QStringList currentList = WindhawkBridge::defenderExclusionPaths();

    QString listPreview = currentList.isEmpty()
        ? QString("Пока не загружено или список пуст.")
        : currentList.mid(0, 12).join("\n");

    QMessageBox box(this);
    box.setWindowTitle("Исключения антивируса (Защитник Windows)");
    box.setIcon(QMessageBox::Information);
    box.setText("<b>Защита программы от ложного срабатывания и удаления антивирусом</b><br><br>"
                "Утилиты работы с реестром, процессами, автозапуском и внедрением модулей часто вызывают ложные срабатывания. "
                "Вы можете добавить файл программы или целую папку в исключения Защитника Windows прямо отсюда.");
    box.setInformativeText(QString("Файл программы:\n%1\n\nПапка программы:\n%2\n\nИзвестные исключения:\n%3")
        .arg(exePath, appDir, listPreview));

    QPushButton* addExeBtn = box.addButton("Добавить .exe в исключения", QMessageBox::AcceptRole);
    QPushButton* addDirBtn = box.addButton("Добавить папку программы", QMessageBox::ActionRole);
    QPushButton* pickCustomBtn = box.addButton("Выбрать путь/папку...", QMessageBox::ActionRole);
    QPushButton* adminBtn = !SystemTweaks::isRunningAsAdmin()
        ? box.addButton("🛡 Перезапустить от админа", QMessageBox::ActionRole)
        : nullptr;
    box.addButton("Закрыть", QMessageBox::RejectRole);

    box.exec();

    if (adminBtn && box.clickedButton() == adminBtn) {
        restartAsAdministrator();
        return;
    }

    QString chosenPath;
    if (box.clickedButton() == addExeBtn) {
        chosenPath = exePath;
    } else if (box.clickedButton() == addDirBtn) {
        chosenPath = appDir;
    } else if (box.clickedButton() == pickCustomBtn) {
        QString dir = QFileDialog::getExistingDirectory(this, "Выберите папку для исключения", appDir);
        if (!dir.isEmpty()) chosenPath = dir;
    }

    if (!chosenPath.isEmpty()) {
        QString msg;
        bool ok = WindhawkBridge::addDefenderExclusionPath(chosenPath, &msg);
        QMessageBox::information(this, ok ? "Готово" : "Требуется внимание", msg);
    }
}


QWidget* MainWindow::createAiTab() {
    auto* shell = new QWidget(this);
    shell->setStyleSheet("background: transparent;");
    auto* shellL = new QHBoxLayout(shell);
    shellL->setContentsMargins(0, 4, 0, 0);
    shellL->setSpacing(14);

    // Боковое меню в стиле StereoTalk, но в синей теме Stereo Agent
    auto* side = new QFrame(shell);
    side->setFixedWidth(214);
    side->setStyleSheet("QFrame{background:rgba(96,205,255,0.045);border:1px solid rgba(96,205,255,0.16);border-radius:14px;}");
    auto* sideL = new QVBoxLayout(side);
    sideL->setContentsMargins(12, 16, 12, 14);
    sideL->setSpacing(5);
    sideL->addWidget(new StereoAiOrb(side, 124), 0, Qt::AlignHCenter);

    auto* brandLbl = new QLabel("Stereo Agent", side);
    brandLbl->setAlignment(Qt::AlignCenter);
    brandLbl->setStyleSheet("color:#60CDFF;font-size:18px;font-weight:700;border:none;background:transparent;");
    auto* brandSub = new QLabel("Локальный ИИ-помощник", side);
    brandSub->setAlignment(Qt::AlignCenter);
    brandSub->setStyleSheet("color:#8A9BB5;font-size:11px;border:none;background:transparent;margin-bottom:6px;");
    sideL->addWidget(brandLbl);
    sideL->addWidget(brandSub);

    auto* pages = new QStackedWidget(shell);
    const QStringList navNames{"Чат", "История", "Команды", "Скиллы", "Модели", "Настройки", "Как пользоваться"};
    const QStringList navGlyphs{"\uE8BD", "\uE81C", "\uE756", "\uE945", "\uE950", "\uE713", "\uE897"};
    auto* grp = new QButtonGroup(side);
    for (int i = 0; i < navNames.size(); ++i) {
        auto* b = new QPushButton(navNames[i], side);
        b->setIcon(makeFluentGlyphIcon(navGlyphs[i], QColor(i == 0 ? "#60CDFF" : "#A9BCD6")));
        b->setCheckable(true);
        b->setChecked(i == 0);
        b->setCursor(Qt::PointingHandCursor);
        b->setStyleSheet(
            "QPushButton{text-align:left;padding:9px 13px;border:none;border-radius:10px;color:#C8D8EE;font-size:13px;background:transparent;}"
            "QPushButton:hover{background:rgba(96,205,255,0.10);color:#FFFFFF;}"
            "QPushButton:checked{background:rgba(96,205,255,0.22);color:#60CDFF;font-weight:700;}");
        grp->addButton(b, i);
        sideL->addWidget(b);
    }
    sideL->addStretch();

    auto* quickWidgetBtn = new QPushButton("Плавающий виджет", side);
    quickWidgetBtn->setIcon(makeFluentGlyphIcon("\uE8A7", QColor("#001F2A")));
    quickWidgetBtn->setCursor(Qt::PointingHandCursor);
    quickWidgetBtn->setStyleSheet(
        "QPushButton{background:#60CDFF;color:#001F2A;border:none;border-radius:10px;padding:9px 10px;font-size:12px;font-weight:700;}"
        "QPushButton:hover{background:#82DAFF;}");
    connect(quickWidgetBtn, &QPushButton::clicked, this, []{ StereoAiWidget::instance().toggleWidget(); });
    sideL->addWidget(quickWidgetBtn);

    const QString cardStyle = QString(
        "QFrame{background:rgba(96,205,255,0.05);border:1px solid rgba(96,205,255,0.18);border-radius:12px;}"
        "QLabel{border:none;background:transparent;}"
        "QCheckBox{border:none;background:transparent;color:#E6F2FF;font-size:12.5px;}");

    // ─── 0: ЧАТ (список чатов, папки, цвета, поиск, пароли + переписка) ───
    auto* overviewPage = new QWidget(pages);
    auto* chatRootH = new QHBoxLayout(overviewPage);
    chatRootH->setContentsMargins(0, 0, 0, 0);
    chatRootH->setSpacing(10);

    // Левая колонка: папки и список чатов
    auto* chatSideFrame = new QFrame(overviewPage);
    chatSideFrame->setFixedWidth(258);
    chatSideFrame->setStyleSheet("QFrame{background:rgba(255,255,255,0.035);border:1px solid rgba(96,205,255,0.16);border-radius:12px;}QLabel{border:none;background:transparent;}");
    auto* csL = new QVBoxLayout(chatSideFrame);
    csL->setContentsMargins(8, 8, 8, 8);
    csL->setSpacing(6);

    auto* csBtnRow = new QHBoxLayout();
    csBtnRow->setSpacing(5);
    auto* newChatBtn = new QPushButton("+ Чат", chatSideFrame);
    newChatBtn->setCursor(Qt::PointingHandCursor);
    newChatBtn->setStyleSheet("QPushButton{background:#60CDFF;color:#001F2A;border:none;border-radius:7px;padding:5px 10px;font-size:11.5px;font-weight:700;}QPushButton:hover{background:#82DAFF;}");
    auto* newFolderBtn = new QPushButton("+ Папка", chatSideFrame);
    newFolderBtn->setCursor(Qt::PointingHandCursor);
    newFolderBtn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.16);color:#CFE9FF;border:1px solid rgba(96,205,255,0.35);border-radius:7px;padding:5px 8px;font-size:11.5px;font-weight:600;}QPushButton:hover{background:rgba(96,205,255,0.28);}");
    auto* lockAllBtn = new QPushButton("🔒", chatSideFrame);
    lockAllBtn->setFixedWidth(30);
    lockAllBtn->setToolTip("Заблокировать все защищённые паролем чаты и папки");
    lockAllBtn->setCursor(Qt::PointingHandCursor);
    lockAllBtn->setStyleSheet("QPushButton{background:rgba(251,191,36,0.15);color:#FBBF24;border:1px solid rgba(251,191,36,0.35);border-radius:7px;padding:5px;}QPushButton:hover{background:rgba(251,191,36,0.28);}");
    csBtnRow->addWidget(newChatBtn, 1);
    csBtnRow->addWidget(newFolderBtn, 1);
    csBtnRow->addWidget(lockAllBtn);
    csL->addLayout(csBtnRow);

    auto* chatSearchEdit = new QLineEdit(chatSideFrame);
    chatSearchEdit->setPlaceholderText("Поиск чатов и слов…");
    chatSearchEdit->setClearButtonEnabled(true);
    chatSearchEdit->setStyleSheet("QLineEdit{background:rgba(255,255,255,0.06);color:#FFFFFF;border:1px solid rgba(96,205,255,0.22);border-radius:7px;padding:5px 8px;font-size:11.5px;}");
    csL->addWidget(chatSearchEdit);

    auto* chatColorFilter = new QComboBox(chatSideFrame);
    chatColorFilter->addItem("Все цвета", "__all__");
    const QVector<QPair<QString, QString>> chatColors = {
        {"Синий", "#60CDFF"}, {"Изумрудный", "#34D399"}, {"Фиолетовый", "#A78BFA"},
        {"Янтарный", "#FBBF24"}, {"Розовый", "#F472B6"}, {"Красный", "#F87171"}
    };
    for (const auto& cc : chatColors) chatColorFilter->addItem("● " + cc.first, cc.second);
    chatColorFilter->setStyleSheet("QComboBox{background:rgba(255,255,255,0.06);color:#E6F2FF;border:1px solid rgba(255,255,255,0.14);border-radius:7px;padding:4px 8px;font-size:11px;}");
    csL->addWidget(chatColorFilter);

    auto* chatTree = new QTreeWidget(chatSideFrame);
    chatTree->setHeaderHidden(true);
    chatTree->setIndentation(14);
    chatTree->setContextMenuPolicy(Qt::CustomContextMenu);
    chatTree->setStyleSheet(
        "QTreeWidget{background:transparent;color:#EAF4FF;border:none;font-size:12px;}"
        "QTreeWidget::item{padding:5px 4px;border-radius:6px;}"
        "QTreeWidget::item:hover{background:rgba(96,205,255,0.10);}"
        "QTreeWidget::item:selected{background:rgba(96,205,255,0.22);color:#FFFFFF;font-weight:600;}");
    csL->addWidget(chatTree, 1);
    chatRootH->addWidget(chatSideFrame);

    // Правая колонка: сам чат и быстрые инструменты
    auto* chatRightCol = new QWidget(overviewPage);
    auto* layout = new QVBoxLayout(chatRightCol);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);
    chatRootH->addWidget(chatRightCol, 1);

    auto* statusCard = new QFrame(chatRightCol);
    statusCard->setStyleSheet(cardStyle);
    auto* sl = new QHBoxLayout(statusCard);
    sl->setContentsMargins(12, 8, 12, 8);
    auto* activeChatLbl = new QLabel("💬 Новый чат", statusCard);
    activeChatLbl->setStyleSheet("color:#FFFFFF;font-size:13.5px;font-weight:700;");
    m_aiStatusLbl = new QLabel("ИИ: проверка...", statusCard);
    m_aiStatusLbl->setStyleSheet("color:#60CDFF;font-size:11.5px;font-weight:600;");
    auto* detectBtn = new QPushButton("↻", statusCard);
    detectBtn->setFixedSize(28, 28);
    detectBtn->setToolTip("Проверить подключение к ИИ");
    detectBtn->setStyleSheet("QPushButton{background:rgba(255,255,255,0.08);color:#FFFFFF;border:1px solid rgba(255,255,255,0.16);border-radius:7px;font-size:13px;}");
    auto* testWidgetBtn = new QPushButton("Тест виджета", statusCard);
    testWidgetBtn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.16);color:#60CDFF;border:1px solid rgba(96,205,255,0.35);border-radius:7px;padding:4px 10px;font-size:11.5px;font-weight:600;}");
    sl->addWidget(activeChatLbl, 1);
    sl->addWidget(m_aiStatusLbl);
    sl->addWidget(detectBtn);
    sl->addWidget(testWidgetBtn);
    layout->addWidget(statusCard);

    auto* actionsRow = new QHBoxLayout();
    auto* analyzeBtn = new QPushButton("Анализ системы", chatRightCol);
    analyzeBtn->setIcon(makeFluentGlyphIcon("\uE9D9", QColor("#001F2A")));
    analyzeBtn->setStyleSheet("QPushButton{background:#60CDFF;color:#001F2A;border:none;border-radius:8px;padding:6px 12px;font-size:12px;font-weight:700;}");
    auto* explainProcBtn = new QPushButton("Объяснить процесс…", chatRightCol);
    explainProcBtn->setStyleSheet("QPushButton{background:rgba(255,255,255,0.09);color:#FFFFFF;border:1px solid rgba(255,255,255,0.16);border-radius:8px;padding:6px 10px;font-size:11.5px;}");
    auto* translateBtn = new QPushButton("Перевести", chatRightCol);
    translateBtn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.14);color:#9FD8FF;border:1px solid rgba(96,205,255,0.35);border-radius:8px;padding:6px 10px;font-size:11.5px;font-weight:600;}");
    auto* voiceAiBtn = new QPushButton("Голос", chatRightCol);
    voiceAiBtn->setIcon(makeFluentGlyphIcon("\uE720", QColor("#001F2A")));
    voiceAiBtn->setCursor(Qt::PointingHandCursor);
    voiceAiBtn->setToolTip("Нажмите и говорите — Stereo Agent ответит текстом и голосом");
    voiceAiBtn->setStyleSheet(
        "QPushButton{background:qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 #38BDF8,stop:1 #60CDFF);color:#001F2A;border:none;border-radius:8px;padding:6px 12px;font-size:12px;font-weight:700;}"
        "QPushButton:hover{background:#82DAFF;}");
    m_aiGlobalTrCheck = new QCheckBox("Переводчик выделения", chatRightCol);
    m_aiGlobalTrCheck->setChecked(m_selTranslator ? m_selTranslator->isEnabled() : SelectionTranslator::loadEnabledSetting());
    m_aiGlobalTrCheck->setStyleSheet("color:#CFE9FF;font-size:11.5px;");
    auto* trTestBtn = new QPushButton("Тест", chatRightCol);
    trTestBtn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.14);color:#CFE9FF;border:1px solid rgba(96,205,255,0.3);border-radius:6px;padding:4px 8px;font-size:11px;}");
    actionsRow->addWidget(analyzeBtn);
    actionsRow->addWidget(explainProcBtn);
    actionsRow->addWidget(translateBtn);
    actionsRow->addWidget(voiceAiBtn);
    actionsRow->addStretch();
    actionsRow->addWidget(m_aiGlobalTrCheck);
    actionsRow->addWidget(trTestBtn);
    layout->addLayout(actionsRow);

    m_aiProgressBar = new QProgressBar(chatRightCol);
    m_aiProgressBar->setRange(0, 0);
    m_aiProgressBar->setFixedHeight(4);
    m_aiProgressBar->setTextVisible(false);
    m_aiProgressBar->setVisible(false);
    m_aiProgressBar->setStyleSheet("QProgressBar{background:rgba(255,255,255,0.08);border-radius:2px;}QProgressBar::chunk{background:#60CDFF;border-radius:2px;}");
    layout->addWidget(m_aiProgressBar);

    m_aiOutputEdit = new QTextEdit(chatRightCol);
    m_aiOutputEdit->setReadOnly(true);
    m_aiOutputEdit->setPlaceholderText(
        "Выберите чат слева или напишите первый вопрос — чат создастся и сохранится автоматически.\n\n"
        "• ПКМ по чату или папке — переименовать, выбрать цвет, перенести в папку или защитить паролем.");
    m_aiOutputEdit->setStyleSheet("QTextEdit{background:rgba(255,255,255,0.04);color:#FFFFFF;border:1px solid rgba(96,205,255,0.16);border-radius:12px;padding:12px;font-size:13px;}");
    layout->addWidget(m_aiOutputEdit, 1);

    auto* askRow = new QHBoxLayout();
    m_aiPromptEdit = new QLineEdit(chatRightCol);
    m_aiPromptEdit->setPlaceholderText("Напишите сообщение в чат Stereo Agent...");
    m_aiPromptEdit->setStyleSheet("QLineEdit{background:rgba(255,255,255,0.07);color:#FFFFFF;border:1px solid rgba(96,205,255,0.28);border-radius:10px;padding:9px 12px;font-size:12.5px;}");
    auto* sendBtn = new QPushButton("Отправить", chatRightCol);
    sendBtn->setIcon(makeFluentGlyphIcon("\uE724", QColor("#001F2A")));
    sendBtn->setStyleSheet("QPushButton{background:#60CDFF;color:#001F2A;border:none;border-radius:10px;padding:9px 18px;font-size:12.5px;font-weight:700;}");
    askRow->addWidget(m_aiPromptEdit, 1);
    askRow->addWidget(sendBtn);
    layout->addLayout(askRow);

    auto activeChatIdPtr = std::make_shared<QString>();
    auto makeColorDotIcon = [](const QString& hex, bool locked) -> QIcon {
        QPixmap pm(14, 14);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setBrush(QColor(hex.isEmpty() ? "#60CDFF" : hex));
        p.setPen(QPen(QColor(255, 255, 255, 110), 1));
        p.drawEllipse(2, 2, 10, 10);
        if (locked) {
            p.setBrush(QColor("#FBBF24"));
            p.setPen(Qt::NoPen);
            p.drawRect(5, 6, 4, 4);
        }
        return QIcon(pm);
    };

    auto renderActiveChat = [this, activeChatIdPtr, activeChatLbl]() {
        auto& store = StereoChatStore::instance();
        const ChatSession* s = store.findSession(*activeChatIdPtr);
        if (!s) {
            activeChatLbl->setText("💬 Новый чат");
            if (m_aiOutputEdit) m_aiOutputEdit->clear();
            return;
        }
        const bool locked = store.isSessionLocked(s->id);
        const bool prot = store.isSessionProtected(s->id);
        activeChatLbl->setText((prot ? (locked ? "🔒 " : "🔓 ") : "💬 ") + s->title);
        if (locked) {
            if (m_aiOutputEdit) {
                m_aiOutputEdit->setHtml("<div style='padding:24px;text-align:center;color:#FBBF24;'>"
                                        "<h3>🔒 Чат защищён паролем</h3>"
                                        "<p style='color:#9BB3CE;'>Нажмите на этот чат в списке слева, чтобы ввести пароль и расшифровать переписку.</p></div>");
            }
            return;
        }
        QString html;
        for (const auto& m : s->messages) {
            const QString ts = QDateTime::fromMSecsSinceEpoch(m.timestampMs).toString("dd.MM HH:mm");
            const bool isUser = (m.role == "user");
            html += QString("<div style='margin-bottom:10px;padding:10px 12px;background:%1;border-radius:10px;'>"
                            "<div style='color:%2;font-size:11px;font-weight:700;'>%3 <span style='color:#7E97B8;font-weight:400;'>· %4%5</span></div>"
                            "<div style='color:#EAF4FF;margin-top:4px;white-space:pre-wrap;'>%6</div></div>")
                        .arg(isUser ? "rgba(96,205,255,0.12)" : "rgba(255,255,255,0.055)",
                             isUser ? "#60CDFF" : "#7CE070",
                             isUser ? "Вы" : "Stereo Agent",
                             ts,
                             m.provider.isEmpty() ? QString() : (" · " + m.provider.toHtmlEscaped()),
                             m.text.toHtmlEscaped().replace("\n", "<br>"));
        }
        if (m_aiOutputEdit) {
            m_aiOutputEdit->setHtml(html.isEmpty()
                ? "<p style='color:#8A9BB5;'>Чат пуст. Напишите первый вопрос ниже.</p>"
                : html);
            QTextCursor tc = m_aiOutputEdit->textCursor();
            tc.movePosition(QTextCursor::End);
            m_aiOutputEdit->setTextCursor(tc);
        }
    };

    auto rebuildChatTree = [chatTree, chatSearchEdit, chatColorFilter, activeChatIdPtr, makeColorDotIcon]() {
        auto& store = StereoChatStore::instance();
        const QString q = chatSearchEdit->text().trimmed();
        const QString cFilter = chatColorFilter->currentData().toString();
        chatTree->blockSignals(true);
        chatTree->clear();

        auto sessionMatches = [&](const ChatSession& s) -> bool {
            const QString col = store.effectiveSessionColor(s);
            if (cFilter != "__all__" && col.compare(cFilter, Qt::CaseInsensitive) != 0) return false;
            if (q.isEmpty()) return true;
            if (store.isSessionLocked(s.id)) return false; // скрыты из поиска до разблокировки
            if (s.title.contains(q, Qt::CaseInsensitive)) return true;
            for (const auto& m : s.messages) {
                if (m.text.contains(q, Qt::CaseInsensitive)) return true;
            }
            return false;
        };

        QHash<QString, QTreeWidgetItem*> folderItems;
        for (const auto& f : store.folders()) {
            const bool fLocked = store.isFolderLocked(f.id);
            auto* fi = new QTreeWidgetItem(chatTree);
            fi->setText(0, QString("📁 %1%2").arg(f.name, f.hasPassword() ? (fLocked ? " 🔒" : " 🔓") : ""));
            fi->setIcon(0, makeColorDotIcon(f.colorHex, fLocked));
            fi->setData(0, Qt::UserRole, "folder");
            fi->setData(0, Qt::UserRole + 1, f.id);
            fi->setExpanded(true);
            folderItems.insert(f.id, fi);
        }

        QTreeWidgetItem* toSelect = nullptr;
        for (const auto& s : store.sessions()) {
            if (!sessionMatches(s)) continue;
            QTreeWidgetItem* parentIt = folderItems.value(s.folderId, nullptr);
            auto* si = parentIt ? new QTreeWidgetItem(parentIt) : new QTreeWidgetItem(chatTree);
            const bool locked = store.isSessionLocked(s.id);
            const bool prot = store.isSessionProtected(s.id);
            si->setText(0, (prot ? (locked ? "🔒 " : "🔓 ") : "") + s.title);
            si->setIcon(0, makeColorDotIcon(store.effectiveSessionColor(s), locked));
            si->setData(0, Qt::UserRole, "chat");
            si->setData(0, Qt::UserRole + 1, s.id);
            if (s.id == *activeChatIdPtr) toSelect = si;
        }
        if (toSelect) chatTree->setCurrentItem(toSelect);
        chatTree->blockSignals(false);
    };

    if (!StereoChatStore::instance().sessions().isEmpty()) {
        *activeChatIdPtr = StereoChatStore::instance().sessions().first().id;
    }
    rebuildChatTree();
    renderActiveChat();

    connect(newChatBtn, &QPushButton::clicked, this, [activeChatIdPtr, rebuildChatTree, renderActiveChat, chatTree]() {
        QString folderId;
        if (auto* cur = chatTree->currentItem()) {
            if (cur->data(0, Qt::UserRole).toString() == "folder") folderId = cur->data(0, Qt::UserRole + 1).toString();
            else if (auto* p = cur->parent()) folderId = p->data(0, Qt::UserRole + 1).toString();
        }
        *activeChatIdPtr = StereoChatStore::instance().createSession(QString(), folderId);
        rebuildChatTree();
        renderActiveChat();
        emit StereoAiWidget::instance().chatsChanged();
    });
    connect(newFolderBtn, &QPushButton::clicked, this, [this, rebuildChatTree]() {
        bool ok = false;
        QString name = QInputDialog::getText(this, "Новая папка чатов", "Название папки:", QLineEdit::Normal, "", &ok);
        if (ok && !name.trimmed().isEmpty()) {
            StereoChatStore::instance().createFolder(name.trimmed());
            rebuildChatTree();
            emit StereoAiWidget::instance().chatsChanged();
        }
    });
    connect(lockAllBtn, &QPushButton::clicked, this, [rebuildChatTree, renderActiveChat]() {
        StereoChatStore::instance().lockAll();
        rebuildChatTree();
        renderActiveChat();
    });
    connect(chatSearchEdit, &QLineEdit::textChanged, this, [rebuildChatTree](const QString&) { rebuildChatTree(); });
    connect(chatColorFilter, qOverload<int>(&QComboBox::currentIndexChanged), this, [rebuildChatTree](int) { rebuildChatTree(); });
    connect(&StereoAiWidget::instance(), &StereoAiWidget::chatsChanged, this, [rebuildChatTree, renderActiveChat]() {
        rebuildChatTree();
        renderActiveChat();
    });

    connect(chatTree, &QTreeWidget::itemClicked, this, [this, activeChatIdPtr, rebuildChatTree, renderActiveChat](QTreeWidgetItem* item, int) {
        if (!item) return;
        const QString kind = item->data(0, Qt::UserRole).toString();
        const QString id = item->data(0, Qt::UserRole + 1).toString();
        auto& store = StereoChatStore::instance();
        if (kind == "folder") {
            if (store.isFolderLocked(id)) {
                bool ok = false;
                QString pw = QInputDialog::getText(this, "Папка защищена паролем", "Введите пароль для разблокировки папки:", QLineEdit::Password, "", &ok);
                if (ok) {
                    if (!store.unlockFolder(id, pw)) QMessageBox::warning(this, "Пароль", "Неверный пароль.");
                    else { rebuildChatTree(); renderActiveChat(); }
                }
            }
            return;
        }
        if (kind == "chat") {
            if (store.isSessionLocked(id)) {
                bool ok = false;
                QString pw = QInputDialog::getText(this, "Чат защищён паролем", "Введите пароль для расшифровки чата:", QLineEdit::Password, "", &ok);
                if (!ok) return;
                if (!store.unlockSession(id, pw)) {
                    QMessageBox::warning(this, "Пароль", "Неверный пароль.");
                    return;
                }
                rebuildChatTree();
            }
            *activeChatIdPtr = id;
            renderActiveChat();
        }
    });

    connect(chatTree, &QTreeWidget::customContextMenuRequested, this, [this, chatTree, chatColors, activeChatIdPtr, rebuildChatTree, renderActiveChat](const QPoint& pos) {
        QTreeWidgetItem* item = chatTree->itemAt(pos);
        if (!item) return;
        const QString kind = item->data(0, Qt::UserRole).toString();
        const QString id = item->data(0, Qt::UserRole + 1).toString();
        auto& store = StereoChatStore::instance();
        QMenu menu(this);
        if (kind == "folder") {
            const ChatFolder* f = store.findFolder(id);
            if (!f) return;
            menu.addAction("✎ Переименовать папку", [this, id, f, rebuildChatTree]() {
                bool ok = false;
                QString n = QInputDialog::getText(this, "Переименовать папку", "Новое название:", QLineEdit::Normal, f->name, &ok);
                if (ok && !n.trimmed().isEmpty()) { StereoChatStore::instance().renameFolder(id, n); rebuildChatTree(); }
            });
            QMenu* colM = menu.addMenu("🎨 Цвет папки");
            for (const auto& cc : chatColors) {
                colM->addAction("● " + cc.first, [id, cc, rebuildChatTree]() {
                    StereoChatStore::instance().setFolderColor(id, cc.second);
                    rebuildChatTree();
                });
            }
            if (!store.isFolderLocked(id)) {
                menu.addAction(f->hasPassword() ? "🔓 Снять пароль с папки" : "🔒 Установить пароль на папку", [this, id, f, rebuildChatTree, renderActiveChat]() {
                    if (f->hasPassword()) {
                        StereoChatStore::instance().setFolderPassword(id, QString());
                    } else {
                        bool ok = false;
                        QString pw = QInputDialog::getText(this, "Пароль на папку", "Введите пароль (все чаты внутри зашифруются):", QLineEdit::Password, "", &ok);
                        if (ok && !pw.isEmpty()) StereoChatStore::instance().setFolderPassword(id, pw);
                    }
                    rebuildChatTree(); renderActiveChat();
                });
                if (f->hasPassword()) {
                    menu.addAction("🔒 Заблокировать папку сейчас", [id, rebuildChatTree, renderActiveChat]() {
                        StereoChatStore::instance().lockFolder(id); rebuildChatTree(); renderActiveChat();
                    });
                }
            }
            menu.addSeparator();
            if (store.isFolderLocked(id)) {
                QAction* lockInfo = menu.addAction("🔒 Папка заблокирована — удаление недоступно");
                lockInfo->setEnabled(false);
            } else {
                menu.addAction("🗑 Удалить папку (чаты перенесутся в корень)", [id, rebuildChatTree]() {
                    StereoChatStore::instance().deleteFolder(id, false); rebuildChatTree();
                });
            }
        } else if (kind == "chat") {
            const ChatSession* s = store.findSession(id);
            if (!s) return;
            menu.addAction("✎ Переименовать чат", [this, id, s, rebuildChatTree, renderActiveChat]() {
                bool ok = false;
                QString n = QInputDialog::getText(this, "Переименовать чат", "Новое название:", QLineEdit::Normal, s->title, &ok);
                if (ok && !n.trimmed().isEmpty()) { StereoChatStore::instance().renameSession(id, n); rebuildChatTree(); renderActiveChat(); }
            });
            QMenu* mvM = menu.addMenu("📁 Переместить в папку");
            mvM->addAction("(Без папки / корень)", [id, rebuildChatTree]() {
                StereoChatStore::instance().moveSessionToFolder(id, QString()); rebuildChatTree();
            });
            for (const auto& f : store.folders()) {
                mvM->addAction("📁 " + f.name, [id, f, rebuildChatTree]() {
                    StereoChatStore::instance().moveSessionToFolder(id, f.id); rebuildChatTree();
                });
            }
            QMenu* colM = menu.addMenu("🎨 Цвет чата");
            for (const auto& cc : chatColors) {
                colM->addAction("● " + cc.first, [id, cc, rebuildChatTree]() {
                    StereoChatStore::instance().setSessionColor(id, cc.second); rebuildChatTree();
                });
            }
            if (!store.isSessionLocked(id)) {
                menu.addAction(s->hasOwnPassword() ? "🔓 Снять пароль с чата" : "🔒 Установить пароль на чат", [this, id, s, rebuildChatTree, renderActiveChat]() {
                    if (s->hasOwnPassword()) {
                        StereoChatStore::instance().setSessionPassword(id, QString());
                    } else {
                        bool ok = false;
                        QString pw = QInputDialog::getText(this, "Пароль на чат", "Введите пароль для шифрования чата:", QLineEdit::Password, "", &ok);
                        if (ok && !pw.isEmpty()) StereoChatStore::instance().setSessionPassword(id, pw);
                    }
                    rebuildChatTree(); renderActiveChat();
                });
                if (store.isSessionProtected(id)) {
                    menu.addAction("🔒 Заблокировать сейчас", [id, rebuildChatTree, renderActiveChat]() {
                        StereoChatStore::instance().lockSession(id); rebuildChatTree(); renderActiveChat();
                    });
                }
            }
            menu.addSeparator();
            if (store.isSessionLocked(id)) {
                QAction* lockInfo = menu.addAction("🔒 Чат заблокирован — удаление недоступно");
                lockInfo->setEnabled(false);
            } else {
                menu.addAction("🗑 Удалить чат", [id, activeChatIdPtr, rebuildChatTree, renderActiveChat]() {
                    StereoChatStore::instance().deleteSession(id);
                    if (*activeChatIdPtr == id) {
                        *activeChatIdPtr = StereoChatStore::instance().sessions().isEmpty() ? QString() : StereoChatStore::instance().sessions().first().id;
                    }
                    rebuildChatTree(); renderActiveChat();
                    emit StereoAiWidget::instance().chatsChanged();
                });
            }
        }
        menu.exec(chatTree->viewport()->mapToGlobal(pos));
    });

    // ─── 1: ИСТОРИЯ (фильтры по папкам, цветам и ключевым словам) ───
    auto* historyPage = new QWidget(pages);
    auto* histL = new QVBoxLayout(historyPage);
    histL->setContentsMargins(0, 0, 0, 0);
    histL->setSpacing(10);
    auto* histTop = new QHBoxLayout();
    auto* histSearch = new QLineEdit(historyPage);
    histSearch->setPlaceholderText("Поиск по чатам и ключевым словам…");
    histSearch->setStyleSheet("QLineEdit{background:rgba(255,255,255,0.07);color:#FFFFFF;border:1px solid rgba(96,205,255,0.22);border-radius:10px;padding:7px 12px;}");
    auto* histFolderCombo = new QComboBox(historyPage);
    histFolderCombo->setStyleSheet("QComboBox{background:rgba(255,255,255,0.07);color:#E6F2FF;border:1px solid rgba(96,205,255,0.22);border-radius:8px;padding:6px 10px;font-size:12px;}");
    auto* histColorCombo = new QComboBox(historyPage);
    histColorCombo->addItem("Все цвета", "__all__");
    for (const auto& cc : chatColors) histColorCombo->addItem("● " + cc.first, cc.second);
    histColorCombo->setStyleSheet(histFolderCombo->styleSheet());
    auto* histCopy = new QPushButton("Копировать", historyPage);
    auto* histRefresh = new QPushButton("Обновить", historyPage);
    auto* histClear = new QPushButton("Очистить", historyPage);
    for (auto* b : {histCopy, histRefresh, histClear}) {
        b->setStyleSheet("QPushButton{background:rgba(96,205,255,0.14);color:#CFE9FF;border:1px solid rgba(96,205,255,0.3);border-radius:8px;padding:7px 12px;font-size:12px;}");
    }
    histTop->addWidget(histSearch, 1);
    histTop->addWidget(histFolderCombo);
    histTop->addWidget(histColorCombo);
    histTop->addWidget(histCopy);
    histTop->addWidget(histRefresh);
    histTop->addWidget(histClear);
    histL->addLayout(histTop);
    auto* histView = new QTextBrowser(historyPage);
    histView->setOpenLinks(false);
    histView->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard | Qt::LinksAccessibleByMouse);
    histView->setStyleSheet("QTextBrowser{background:rgba(255,255,255,0.04);color:#FFFFFF;border:1px solid rgba(96,205,255,0.16);border-radius:12px;padding:12px;font-size:13px;}");
    connect(histCopy, &QPushButton::clicked, this, [histView]() {
        const QString sel = histView->textCursor().selectedText();
        QApplication::clipboard()->setText(sel.isEmpty() ? histView->toPlainText() : sel);
    });
    connect(histView, &QTextBrowser::anchorClicked, this, [pages, grp, activeChatIdPtr, rebuildChatTree, renderActiveChat](const QUrl& url) {
        if (url.scheme() == "chat") {
            *activeChatIdPtr = url.host();
            rebuildChatTree();
            renderActiveChat();
            if (auto* b0 = grp->button(0)) b0->setChecked(true);
            pages->setCurrentIndex(0);
        }
    });
    histL->addWidget(histView, 1);

    auto reloadHistory = [histView, histSearch, histFolderCombo, histColorCombo]() {
        const QString prevF = histFolderCombo->currentData().toString();
        histFolderCombo->blockSignals(true);
        histFolderCombo->clear();
        histFolderCombo->addItem("Все папки", "__all__");
        histFolderCombo->addItem("Без папки", "__root__");
        for (const auto& f : StereoChatStore::instance().folders()) {
            histFolderCombo->addItem("📁 " + f.name, f.id);
        }
        int idxF = histFolderCombo->findData(prevF);
        histFolderCombo->setCurrentIndex(idxF >= 0 ? idxF : 0);
        histFolderCombo->blockSignals(false);

        const QString f = histSearch->text().trimmed();
        const QString fldF = histFolderCombo->currentData().toString();
        const QString colF = histColorCombo->currentData().toString();
        const auto hits = StereoChatStore::instance().searchMessages(f, fldF, colF);
        QString html;
        int shown = 0;
        for (const auto& h : hits) {
            const QString ts = QDateTime::fromMSecsSinceEpoch(h.timestampMs).toString("dd.MM.yyyy HH:mm");
            html += QString("<div style='margin-bottom:10px;padding:10px;background:rgba(96,205,255,0.06);border-left:3px solid %1;border-radius:8px;'>"
                            "<div style='color:#7E97B8;font-size:11px;'>%2 · <a href='chat://%3' style='color:#60CDFF;font-weight:700;text-decoration:none;'>%4 ↗</a></div>"
                            "<div style='color:#E6F2FF;margin-top:4px;'>%5</div></div>")
                        .arg(h.colorHex, ts, h.sessionId, h.sessionTitle.toHtmlEscaped(), h.snippet.toHtmlEscaped());
            ++shown;
        }
        // Дополнительно показываем старую ленту, если фильтры не сужены
        if (fldF == "__all__" && colF == "__all__") {
            const QJsonArray arr = StereoAiWidget::loadHistory();
            for (const auto& v : arr) {
                const QJsonObject o = v.toObject();
                const QString q = o["question"].toString();
                const QString a = o["answer"].toString();
                const QString t = o["time"].toString();
                if (!f.isEmpty() && !q.contains(f, Qt::CaseInsensitive) && !a.contains(f, Qt::CaseInsensitive)) continue;
                html += QString("<div style='margin-bottom:10px;padding:10px;background:rgba(255,255,255,0.04);border-radius:8px;'>"
                                "<div style='color:#7E97B8;font-size:11px;'>%1 · Быстрый запрос</div>"
                                "<div style='color:#60CDFF;margin-top:3px;'><b>Вы:</b> %2</div>"
                                "<div style='color:#E6F2FF;margin-top:3px;'><b>Stereo Agent:</b> %3</div></div>")
                            .arg(t.toHtmlEscaped(), q.toHtmlEscaped(), a.toHtmlEscaped().replace("\n", "<br>"));
                ++shown;
            }
        }
        histView->setHtml(shown ? html : "<p style='color:#8A9BB5;'>Ничего не найдено (заблокированные паролем чаты скрыты из поиска).</p>");
    };
    connect(histRefresh, &QPushButton::clicked, this, reloadHistory);
    connect(histSearch, &QLineEdit::textChanged, this, reloadHistory);
    connect(histFolderCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [reloadHistory](int){ reloadHistory(); });
    connect(histColorCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [reloadHistory](int){ reloadHistory(); });
    connect(histClear, &QPushButton::clicked, this, [reloadHistory]{ StereoAiWidget::clearHistory(); reloadHistory(); });
    connect(&StereoAiWidget::instance(), &StereoAiWidget::historyChanged, this, reloadHistory);
    connect(&StereoAiWidget::instance(), &StereoAiWidget::chatsChanged, this, reloadHistory);
    reloadHistory();

    // ─── 2: КОМАНДЫ ───
    auto* cmdsPage = new QWidget(pages);
    auto* cmdL = new QVBoxLayout(cmdsPage);
    cmdL->setContentsMargins(0, 0, 0, 0);
    cmdL->setSpacing(10);
    auto* cmdCard = new QFrame(cmdsPage);
    cmdCard->setStyleSheet(cardStyle);
    auto* cmdCL = new QVBoxLayout(cmdCard);
    cmdCL->setContentsMargins(16, 12, 16, 12);
    auto* cmdH = new QLabel("ПРИВЯЗКА ФАЙЛОВ И ПРОГРАММ К КОМАНДАМ STEREO AGENT", cmdCard);
    cmdH->setStyleSheet("color:#60CDFF;font-size:11px;font-weight:700;letter-spacing:1px;");
    cmdCL->addWidget(cmdH);
    auto* cmdAddRow = new QHBoxLayout();
    auto* cmdTriggerEdit = new QLineEdit(cmdCard);
    cmdTriggerEdit->setPlaceholderText("Команда / название (напр.: фотошоп, музыка, отчёт)");
    cmdTriggerEdit->setStyleSheet("QLineEdit{background:rgba(255,255,255,0.06);color:#fff;border:1px solid rgba(96,205,255,0.28);border-radius:8px;padding:6px 10px;}");
    auto* cmdPathEdit = new QLineEdit(cmdCard);
    cmdPathEdit->setPlaceholderText("Путь к файлу, .exe или ссылка https://...");
    cmdPathEdit->setStyleSheet("QLineEdit{background:rgba(255,255,255,0.06);color:#fff;border:1px solid rgba(96,205,255,0.28);border-radius:8px;padding:6px 10px;}");
    auto* cmdBrowseBtn = new QPushButton("Файл…", cmdCard);
    auto* cmdAddBtn = new QPushButton("Добавить", cmdCard);
    cmdBrowseBtn->setStyleSheet("QPushButton{background:rgba(255,255,255,0.09);color:#fff;border:1px solid rgba(255,255,255,0.18);border-radius:8px;padding:6px 12px;}");
    cmdAddBtn->setStyleSheet("QPushButton{background:#60CDFF;color:#001F2A;border:none;border-radius:8px;padding:6px 14px;font-weight:700;}");
    cmdAddRow->addWidget(cmdTriggerEdit, 1);
    cmdAddRow->addWidget(cmdPathEdit, 2);
    cmdAddRow->addWidget(cmdBrowseBtn);
    cmdAddRow->addWidget(cmdAddBtn);
    cmdCL->addLayout(cmdAddRow);
    cmdL->addWidget(cmdCard);

    auto* cmdTable = new QTableWidget(cmdsPage);
    cmdTable->setColumnCount(2);
    cmdTable->setHorizontalHeaderLabels({"Команда / триггер", "Файл / ссылка (появится и в капсулах ПКМ)"});
    cmdTable->horizontalHeader()->setStretchLastSection(true);
    cmdTable->setColumnWidth(0, 220);
    cmdTable->verticalHeader()->setVisible(false);
    cmdTable->setStyleSheet("QTableWidget{background:rgba(255,255,255,0.04);color:#fff;border:1px solid rgba(96,205,255,0.18);border-radius:10px;}");
    cmdL->addWidget(cmdTable, 1);
    auto* cmdDelBtn = new QPushButton("Удалить выбранную команду", cmdsPage);
    cmdDelBtn->setStyleSheet("QPushButton{background:rgba(255,110,125,0.16);color:#FF99A4;border:1px solid rgba(255,110,125,0.38);border-radius:8px;padding:7px 14px;}");
    cmdL->addWidget(cmdDelBtn, 0, Qt::AlignLeft);

    auto reloadBindings = [cmdTable]() {
        const auto list = StereoAiWidget::loadBindings();
        cmdTable->setRowCount(list.size());
        for (int i = 0; i < list.size(); ++i) {
            cmdTable->setItem(i, 0, new QTableWidgetItem(list[i].trigger));
            cmdTable->setItem(i, 1, new QTableWidgetItem(list[i].path));
        }
    };
    connect(cmdBrowseBtn, &QPushButton::clicked, this, [this, cmdPathEdit]() {
        QString p = QFileDialog::getOpenFileName(this, "Выберите файл или программу");
        if (!p.isEmpty()) cmdPathEdit->setText(p);
    });
    connect(cmdAddBtn, &QPushButton::clicked, this, [cmdTriggerEdit, cmdPathEdit, reloadBindings]() {
        if (cmdTriggerEdit->text().trimmed().isEmpty() || cmdPathEdit->text().trimmed().isEmpty()) return;
        auto list = StereoAiWidget::loadBindings();
        list.append({cmdTriggerEdit->text().trimmed(), cmdPathEdit->text().trimmed()});
        StereoAiWidget::saveBindings(list);
        cmdTriggerEdit->clear();
        cmdPathEdit->clear();
        reloadBindings();
    });
    connect(cmdDelBtn, &QPushButton::clicked, this, [cmdTable, reloadBindings]() {
        int r = cmdTable->currentRow();
        if (r < 0) return;
        auto list = StereoAiWidget::loadBindings();
        if (r < list.size()) { list.removeAt(r); StereoAiWidget::saveBindings(list); reloadBindings(); }
    });
    reloadBindings();

    // ─── 3: СКИЛЛЫ (навыки и прокачка Stereo Agent) ───
    auto* skillsPage = new QWidget(pages);
    auto* skL = new QVBoxLayout(skillsPage);
    skL->setContentsMargins(0, 0, 0, 0);
    skL->setSpacing(10);

    auto* skGuideCard = new QFrame(skillsPage);
    skGuideCard->setStyleSheet("QFrame{background:qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 rgba(20,42,76,0.75),stop:1 rgba(12,24,46,0.85));border:1px solid rgba(96,205,255,0.30);border-radius:12px;}QLabel{border:none;background:transparent;}");
    auto* skGL = new QVBoxLayout(skGuideCard);
    skGL->setContentsMargins(16, 12, 16, 12);
    skGL->setSpacing(6);
    auto* skGuideH = new QLabel("⚡ ЧТО ТАКОЕ СКИЛЛЫ И КАК ПРОКАЧАТЬ STEREO AGENT", skGuideCard);
    skGuideH->setStyleSheet("color:#60CDFF;font-size:11.5px;font-weight:700;letter-spacing:0.8px;");
    auto* skGuideTxt = new QLabel(
        "Скиллы — это постоянные навыки и правила поведения вашего помощника. Каждый включённый скилл (галочка «Вкл») "
        "автоматически добавляется в мозг Stereo Agent перед каждым вопросом.\n"
        "• Как прокачивать: добавляйте конкретные правила (стиль речи, специализацию, формат ответа) или выберите готовый навык ниже в 1 клик.\n"
        "• Вы можете редактировать любой скилл прямо в таблице двойным кликом и включать/выключать их под текущую задачу.", skGuideCard);
    skGuideTxt->setWordWrap(true);
    skGuideTxt->setStyleSheet("color:#DDEAF8;font-size:12px;line-height:1.4;");
    skGL->addWidget(skGuideH);
    skGL->addWidget(skGuideTxt);

    auto* skPresetsRow = new QHBoxLayout();
    skPresetsRow->setSpacing(8);
    auto* skPreLbl = new QLabel("Быстрая прокачка:", skGuideCard);
    skPreLbl->setStyleSheet("color:#9BB3CE;font-size:11.5px;font-weight:600;");
    skPresetsRow->addWidget(skPreLbl);
    const QVector<QPair<QString, QString>> skillPresets = {
        {"💻 Код и Windows", "Отвечай как опытный инженер Windows и C++/Python: давай точные команды, пути и готовый код без воды."},
        {"🎮 Геймер / FPS", "Помогай оптимизировать Windows 11 для игр: советуй настройки FPS, задержек, драйверов и процессов."},
        {"✍ Копирайтер", "Пиши живо, структурированно и грамотно на русском языке, предлагай короткие и сильные формулировки."},
        {"🎯 Краткость", "Всегда отвечай максимально сжато: 1–3 предложения или короткий список, только суть."}
    };
    QVector<QPushButton*> skPresetBtns;
    for (const auto& sp : skillPresets) {
        auto* pb = new QPushButton("+ " + sp.first, skGuideCard);
        pb->setCursor(Qt::PointingHandCursor);
        pb->setStyleSheet("QPushButton{background:rgba(96,205,255,0.14);color:#EAF6FF;border:1px solid rgba(96,205,255,0.34);border-radius:14px;padding:4px 11px;font-size:11px;font-weight:600;}QPushButton:hover{background:rgba(96,205,255,0.30);color:#FFFFFF;}");
        skPresetsRow->addWidget(pb);
        skPresetBtns.append(pb);
    }
    skPresetsRow->addStretch();
    skGL->addLayout(skPresetsRow);
    skL->addWidget(skGuideCard);

    auto* skAddCard = new QFrame(skillsPage);
    skAddCard->setStyleSheet(cardStyle);
    auto* skAddL = new QVBoxLayout(skAddCard);
    skAddL->setContentsMargins(16, 12, 16, 12);
    skAddL->setSpacing(8);
    auto* skH = new QLabel("СОЗДАТЬ СВОЙ СКИЛЛ", skAddCard);
    skH->setStyleSheet("color:#60CDFF;font-size:11px;font-weight:700;letter-spacing:1px;");
    skAddL->addWidget(skH);
    auto* skRow = new QHBoxLayout();
    auto* skNameEdit = new QLineEdit(skAddCard);
    skNameEdit->setPlaceholderText("Название навыка (напр.: Помощник по монтажу)");
    skNameEdit->setStyleSheet("QLineEdit{background:rgba(255,255,255,0.06);color:#fff;border:1px solid rgba(96,205,255,0.28);border-radius:8px;padding:7px 10px;}");
    auto* skInstrEdit = new QLineEdit(skAddCard);
    skInstrEdit->setPlaceholderText("Инструкция: что агент должен делать, как отвечать...");
    skInstrEdit->setStyleSheet("QLineEdit{background:rgba(255,255,255,0.06);color:#fff;border:1px solid rgba(96,205,255,0.28);border-radius:8px;padding:7px 10px;}");
    auto* skAddBtn = new QPushButton("+ Добавить скилл", skAddCard);
    skAddBtn->setCursor(Qt::PointingHandCursor);
    skAddBtn->setStyleSheet("QPushButton{background:#60CDFF;color:#001F2A;border:none;border-radius:8px;padding:7px 16px;font-weight:700;}QPushButton:hover{background:#82DAFF;}");
    skRow->addWidget(skNameEdit, 1);
    skRow->addWidget(skInstrEdit, 2);
    skRow->addWidget(skAddBtn);
    skAddL->addLayout(skRow);
    skL->addWidget(skAddCard);

    auto* skTable = new QTableWidget(skillsPage);
    skTable->setColumnCount(3);
    skTable->setHorizontalHeaderLabels({"Вкл", "Название скилла", "Инструкция / поведение"});
    skTable->setColumnWidth(0, 56);
    skTable->setColumnWidth(1, 210);
    skTable->horizontalHeader()->setStretchLastSection(true);
    skTable->verticalHeader()->setVisible(false);
    skTable->setAlternatingRowColors(true);
    skTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    skTable->setStyleSheet(
        "QTableWidget{background:rgba(14,22,38,0.85);alternate-background-color:rgba(96,205,255,0.04);color:#EAF4FF;border:1px solid rgba(96,205,255,0.22);border-radius:10px;gridline-color:rgba(96,205,255,0.10);}"
        "QHeaderView::section{background:rgba(96,205,255,0.14);color:#9FD8FF;border:none;padding:6px 8px;font-weight:700;font-size:11.5px;}"
        "QTableWidget::item:selected{background:rgba(96,205,255,0.26);color:#FFFFFF;}");
    skL->addWidget(skTable, 1);

    auto* skDelBtn = new QPushButton("Удалить выбранный скилл", skillsPage);
    skDelBtn->setStyleSheet("QPushButton{background:rgba(255,110,125,0.16);color:#FF99A4;border:1px solid rgba(255,110,125,0.38);border-radius:8px;padding:7px 14px;}");
    skL->addWidget(skDelBtn, 0, Qt::AlignLeft);

    auto skReloading = std::make_shared<bool>(false);
    auto reloadSkills = [skTable, skReloading]() {
        *skReloading = true;
        const auto list = StereoAiWidget::loadSkills();
        skTable->setRowCount(list.size());
        for (int i = 0; i < list.size(); ++i) {
            auto* chkItem = new QTableWidgetItem();
            chkItem->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            chkItem->setCheckState(list[i].enabled ? Qt::Checked : Qt::Unchecked);
            skTable->setItem(i, 0, chkItem);
            skTable->setItem(i, 1, new QTableWidgetItem(list[i].name));
            skTable->setItem(i, 2, new QTableWidgetItem(list[i].instruction));
        }
        *skReloading = false;
    };
    connect(skTable, &QTableWidget::itemChanged, this, [skTable, skReloading](QTableWidgetItem* item) {
        if (*skReloading || !item) return;
        const int r = item->row();
        auto list = StereoAiWidget::loadSkills();
        if (r < 0 || r >= list.size()) return;
        if (item->column() == 0) list[r].enabled = (item->checkState() == Qt::Checked);
        else if (item->column() == 1) list[r].name = item->text().trimmed();
        else if (item->column() == 2) list[r].instruction = item->text().trimmed();
        StereoAiWidget::saveSkills(list);
    });
    connect(skAddBtn, &QPushButton::clicked, this, [skNameEdit, skInstrEdit, reloadSkills]() {
        const QString n = skNameEdit->text().trimmed();
        const QString ins = skInstrEdit->text().trimmed();
        if (n.isEmpty() || ins.isEmpty()) return;
        auto list = StereoAiWidget::loadSkills();
        list.append({n, ins, true});
        StereoAiWidget::saveSkills(list);
        skNameEdit->clear();
        skInstrEdit->clear();
        reloadSkills();
    });
    connect(skDelBtn, &QPushButton::clicked, this, [skTable, reloadSkills]() {
        const int r = skTable->currentRow();
        if (r < 0) return;
        auto list = StereoAiWidget::loadSkills();
        if (r < list.size()) { list.removeAt(r); StereoAiWidget::saveSkills(list); reloadSkills(); }
    });
    for (int i = 0; i < skPresetBtns.size(); ++i) {
        const QString pName = skillPresets[i].first;
        const QString pInstr = skillPresets[i].second;
        connect(skPresetBtns[i], &QPushButton::clicked, this, [pName, pInstr, reloadSkills]() {
            auto list = StereoAiWidget::loadSkills();
            for (const auto& s : list) {
                if (s.name == pName) return;
            }
            list.append({pName, pInstr, true});
            StereoAiWidget::saveSkills(list);
            reloadSkills();
        });
    }
    reloadSkills();

    // ─── 4: МОДЕЛИ ───
    auto* modelsPage = new QWidget(pages);
    auto* modL = new QVBoxLayout(modelsPage);
    modL->setContentsMargins(0, 0, 0, 0);
    modL->setSpacing(10);

    auto* serverCard = new QFrame(modelsPage);
    serverCard->setStyleSheet(cardStyle);
    auto* svL = new QVBoxLayout(serverCard);
    svL->setContentsMargins(16, 12, 16, 12);
    svL->setSpacing(10);

    // 1. Главный переключатель режима работы ИИ (из коробки — бесплатные/облачные API, локальная LLM отключаема!)
    auto* svH = new QLabel("РЕЖИМ РАБОТЫ ИИ: БЕСПЛАТНЫЕ API ИЗ КОРОБКИ ИЛИ ЛОКАЛЬНАЯ LLM", serverCard);
    svH->setStyleSheet("color:#60CDFF;font-size:11px;font-weight:700;letter-spacing:1px;");
    svL->addWidget(svH);

    auto* modeRow = new QHBoxLayout();
    modeRow->addWidget(new QLabel("Режим ИИ:", serverCard));
    auto* aiModeCombo = new QComboBox(serverCard);
    aiModeCombo->addItem("Бесплатные / Облачные API (из коробки — локальная LLM отключена)", int(AiAssistant::ModeCloudFree));
    aiModeCombo->addItem("Только локальная LLM (Ollama / LM Studio / llama-server)", int(AiAssistant::ModeLocalOnly));
    aiModeCombo->addItem("Гибридный (Локальная LLM + облачный/бесплатный резерв)", int(AiAssistant::ModeHybrid));
    aiModeCombo->setCurrentIndex(AiAssistant::aiMode());
    modeRow->addWidget(aiModeCombo, 1);
    svL->addLayout(modeRow);

    // 2. Блок бесплатных и партнёрских API (активен по умолчанию из коробки)
    auto* cloudBox = new QFrame(serverCard);
    cloudBox->setStyleSheet("QFrame{background:rgba(96,205,255,0.05);border:1px solid rgba(96,205,255,0.22);border-radius:10px;}QLabel{border:none;background:transparent;}");
    auto* cbL = new QVBoxLayout(cloudBox);
    cbL->setContentsMargins(12, 10, 12, 10);
    cbL->setSpacing(8);

    auto* cbTitle = new QLabel("БЕСПЛАТНЫЕ И ПАРТНЁРСКИЕ ОБЛАЧНЫЕ API (РАБОТАЮТ ИЗ КОРОБКИ)", cloudBox);
    cbTitle->setStyleSheet("color:#7CE070;font-size:11px;font-weight:700;letter-spacing:0.6px;");
    cbL->addWidget(cbTitle);

    struct CloudApiPreset {
        QString label;
        QString endpoint;
        QString model;
        QString signupUrl;
    };
    const QVector<CloudApiPreset> apiPresets = {
        {"Встроенный бесплатный онлайн (без ключа и без VPN)", "", "", ""},
        {"ProxyAPI (РФ / рубли / без VPN)", "https://api.proxyapi.ru/openai/v1/chat/completions", "gpt-4o-mini", "https://proxyapi.ru/"},
        {"BotHub (РФ / рубли / без VPN)", "https://bothub.chat/api/v2/openai/v1/chat/completions", "gpt-4o-mini", "https://bothub.chat/"},
        {"APIMaster (РФ / рубли / без VPN)", "https://api.apimaster.ai/v1/chat/completions", "gpt-4o-mini", "https://apimaster.ai/"},
        {"VseGPT (РФ / рубли / без VPN)", "https://api.vsegpt.ru/v1/chat/completions", "openai/gpt-4o-mini", "https://vsegpt.ru/"},
        {"GPTunneL (РФ / рубли / без VPN)", "https://gptunnel.ru/v1/chat/completions", "gpt-4o-mini", "https://gptunnel.ru/"},
        {"DeepSeek API (без VPN)", "https://api.deepseek.com/v1/chat/completions", "deepseek-chat", "https://platform.deepseek.com/"},
        {"OpenRouter (есть :free модели)", "https://openrouter.ai/api/v1/chat/completions", "openrouter/free", "https://openrouter.ai/keys"},
        {"Google Gemini (OpenAI-совместимый)", "https://generativelanguage.googleapis.com/v1beta/openai/chat/completions", "gemini-2.5-flash", "https://aistudio.google.com/apikey"},
        {"OpenAI API", "https://api.openai.com/v1/chat/completions", "gpt-4o-mini", "https://platform.openai.com/api-keys"},
        {"Свой OpenAI-совместимый API (любой URL)", "", "", ""}
    };

    auto* presetRow = new QHBoxLayout();
    presetRow->addWidget(new QLabel("Провайдер:", cloudBox));
    auto* cloudPresetCombo = new QComboBox(cloudBox);
    for (const auto& pr : apiPresets) cloudPresetCombo->addItem(pr.label);
    const QString curCloudUrl = AiAssistant::cloudEndpointUrl();
    const QString curCloudKey = AiAssistant::cloudApiKey();
    int matchedPreset = curCloudKey.isEmpty() ? 0 : (apiPresets.size() - 1);
    if (!curCloudKey.isEmpty()) {
        for (int i = 1; i < apiPresets.size() - 1; ++i) {
            if (curCloudUrl.contains(QUrl(apiPresets[i].endpoint).host(), Qt::CaseInsensitive)) {
                matchedPreset = i;
                break;
            }
        }
    }
    cloudPresetCombo->setCurrentIndex(matchedPreset);
    auto* cloudRefBtn = new QPushButton("Сайт", cloudBox);
    cloudRefBtn->setVisible(false); // минималистичный режим без партнёрских кнопок
    auto* cloudTestBtn = new QPushButton("Проверить", cloudBox);
    cloudTestBtn->setStyleSheet("QPushButton{background:rgba(108,203,95,0.18);color:#7CE070;border:1px solid rgba(108,203,95,0.45);border-radius:7px;padding:5px 12px;font-weight:600;font-size:11.5px;}");
    presetRow->addWidget(cloudPresetCombo, 1);
    presetRow->addWidget(cloudTestBtn);
    cbL->addLayout(presetRow);

    auto* cloudRow = new QHBoxLayout();
    auto* cloudUrlEdit = new QLineEdit(curCloudUrl, cloudBox);
    cloudUrlEdit->setPlaceholderText("Cloud URL (напр. https://api.vsegpt.ru/v1/chat/completions)");
    cloudUrlEdit->setStyleSheet("QLineEdit{background:rgba(255,255,255,0.05);color:#FFFFFF;border:1px solid rgba(96,205,255,0.22);border-radius:7px;padding:6px 10px;font-size:11.5px;}");
    auto* cloudKeyEdit = new QLineEdit(curCloudKey, cloudBox);
    cloudKeyEdit->setPlaceholderText("API-ключ (оставьте пустым для встроенного бесплатного режима)");
    cloudKeyEdit->setEchoMode(QLineEdit::Password);
    cloudKeyEdit->setFixedWidth(220);
    cloudKeyEdit->setStyleSheet(cloudUrlEdit->styleSheet());
    auto* cloudModelEdit = new QLineEdit(AiAssistant::cloudModelName(), cloudBox);
    cloudModelEdit->setPlaceholderText("gpt-4o-mini");
    cloudModelEdit->setFixedWidth(155);
    cloudModelEdit->setStyleSheet(cloudUrlEdit->styleSheet());
    auto* cloudSaveBtn = new QPushButton("Сохранить API", cloudBox);
    cloudSaveBtn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.18);color:#60CDFF;border:1px solid rgba(96,205,255,0.42);border-radius:7px;padding:6px 12px;font-weight:600;font-size:11.5px;}");
    cloudRow->addWidget(cloudUrlEdit, 1);
    cloudRow->addWidget(cloudKeyEdit);
    cloudRow->addWidget(cloudModelEdit);
    cloudRow->addWidget(cloudSaveBtn);
    cbL->addLayout(cloudRow);

    auto* cloudNote = new QLabel(
        "Без VPN в РФ работают: Встроенный бесплатный онлайн, VseGPT, AI/ML API, GPTunneL, Novita AI и DeepSeek. "
        "Для Groq, OpenRouter и Google Gemini в РФ требуется VPN (иначе сервер вернёт HTTP 403).", cloudBox);
    cloudNote->setWordWrap(true);
    cloudNote->setStyleSheet("color:#9BB3CE;font-size:11px;");
    cbL->addWidget(cloudNote);
    svL->addWidget(cloudBox);

    // 3. Блок локальной LLM (включается по желанию) + пошаговая инструкция со ссылками
    auto* localBox = new QFrame(serverCard);
    localBox->setStyleSheet("QFrame{background:rgba(255,255,255,0.03);border:1px solid rgba(255,255,255,0.12);border-radius:10px;}QLabel{border:none;background:transparent;}");
    auto* lbL = new QVBoxLayout(localBox);
    lbL->setContentsMargins(12, 10, 12, 10);
    lbL->setSpacing(8);

    auto* lbTop = new QHBoxLayout();
    auto* lbTitle = new QLabel("ЛОКАЛЬНАЯ LLM НА ВАШЕМ ПК (OLLAMA / LM STUDIO / LLAMA-SERVER)", localBox);
    lbTitle->setStyleSheet("color:#60CDFF;font-size:11px;font-weight:700;letter-spacing:0.6px;");
    auto* localGuideBtn = new QPushButton("📖 Пошаговая инструкция", localBox);
    localGuideBtn->setCheckable(true);
    localGuideBtn->setChecked(true);
    localGuideBtn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.14);color:#CFE9FF;border:1px solid rgba(96,205,255,0.35);border-radius:7px;padding:4px 10px;font-size:11px;font-weight:600;}");
    lbTop->addWidget(lbTitle, 1);
    lbTop->addWidget(localGuideBtn);
    lbL->addLayout(lbTop);

    const AiHardwareInfo hwInfo = AiAssistant::checkHardwareRequirements();
    auto* hwLbl = new QLabel("Железо ПК: " + hwInfo.summaryRu, localBox);
    hwLbl->setStyleSheet(hwInfo.meetsLocalMin
        ? "color:#7CE070;font-size:11.5px;font-weight:600;"
        : "color:#FCD252;font-size:11.5px;font-weight:600;");
    lbL->addWidget(hwLbl);

    auto* cfgRow = new QHBoxLayout();
    m_aiEndpointEdit = new QLineEdit(AiAssistant::customEndpointUrl(), localBox);
    m_aiEndpointEdit->setPlaceholderText("Свой локальный URL (напр.: http://127.0.0.1:1234/v1)");
    m_aiEndpointEdit->setStyleSheet("QLineEdit{background:rgba(255,255,255,0.06);color:#FFFFFF;border:1px solid rgba(255,255,255,0.16);border-radius:8px;padding:7px 10px;}");
    m_aiModelEdit = new QLineEdit(AiAssistant::customModelName(), localBox);
    m_aiModelEdit->setPlaceholderText("Имя модели (напр. qwen2.5:3b)");
    m_aiModelEdit->setFixedWidth(210);
    m_aiModelEdit->setStyleSheet("QLineEdit{background:rgba(255,255,255,0.06);color:#FFFFFF;border:1px solid rgba(255,255,255,0.16);border-radius:8px;padding:7px 10px;}");
    auto* saveCfgBtn = new QPushButton("Сохранить", localBox);
    saveCfgBtn->setStyleSheet("QPushButton{background:#60CDFF;color:#001F2A;border:none;border-radius:8px;padding:7px 14px;font-weight:700;}");
    cfgRow->addWidget(m_aiEndpointEdit, 1);
    cfgRow->addWidget(m_aiModelEdit);
    cfgRow->addWidget(saveCfgBtn);
    lbL->addLayout(cfgRow);

    auto* srvBtns = new QHBoxLayout();
    auto* autoOllamaBtn = new QPushButton("Автоподключить Ollama / GGUF", localBox);
    autoOllamaBtn->setStyleSheet("QPushButton{background:rgba(108,203,95,0.18);color:#7CE070;border:1px solid rgba(108,203,95,0.45);border-radius:8px;padding:6px 12px;font-weight:700;}");
    auto* startLocalBtn = new QPushButton("Запустить llama-server", localBox);
    startLocalBtn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.16);color:#60CDFF;border:1px solid rgba(96,205,255,0.38);border-radius:8px;padding:6px 12px;font-weight:600;}");
    auto* stopLocalBtn = new QPushButton("Остановить", localBox);
    stopLocalBtn->setStyleSheet("QPushButton{background:rgba(255,110,125,0.14);color:#FF99A4;border:1px solid rgba(255,110,125,0.34);border-radius:8px;padding:6px 12px;}");
    auto* openAiDirBtn = new QPushButton("Папка моделей", localBox);
    openAiDirBtn->setStyleSheet("QPushButton{background:rgba(255,255,255,0.08);color:#FFFFFF;border:1px solid rgba(255,255,255,0.16);border-radius:8px;padding:6px 12px;}");
    srvBtns->addWidget(autoOllamaBtn);
    srvBtns->addWidget(startLocalBtn);
    srvBtns->addWidget(stopLocalBtn);
    srvBtns->addWidget(openAiDirBtn);
    srvBtns->addStretch();
    lbL->addLayout(srvBtns);

    auto* localGuideBrowser = new QTextBrowser(localBox);
    localGuideBrowser->setOpenExternalLinks(true);
    localGuideBrowser->setMinimumHeight(145);
    localGuideBrowser->setMaximumHeight(195);
    localGuideBrowser->setStyleSheet("QTextBrowser{background:rgba(8,14,26,0.65);border:1px solid rgba(96,205,255,0.2);border-radius:8px;color:#DDEAF8;font-size:12px;padding:6px;}");
    localGuideBrowser->setHtml(
        "<b style='color:#60CDFF;'>Пошаговая инструкция по подключению локальной LLM (бесплатно, офлайн):</b>"
        "<ol style='margin:6px 0 4px 16px;padding:0;'>"
        "<li><b>Проверьте ПК:</b> нужно от 8 ГБ ОЗУ (для быстрой работы желательна видеокарта NVIDIA/AMD от 4 ГБ VRAM).</li>"
        "<li><b>Установите движок (выберите один):</b> "
        "<a style='color:#75D4FF;' href='https://ollama.com/download/windows'>Скачать Ollama для Windows ↗</a> (проще всего) или "
        "<a style='color:#75D4FF;' href='https://lmstudio.ai/'>Скачать LM Studio ↗</a> (с графическим каталогом).</li>"
        "<li><b>Загрузите модель:</b> в командной строке выполните <code>ollama run qwen2.5:3b</code> (или <code>ollama run phi3:mini</code>), "
        "<b>либо</b> скачайте <code>.gguf</code> модель кнопкой ниже в этом окне и нажмите <b>«Автоподключить Ollama / GGUF»</b>.</li>"
        "<li><b>Для портативного режима без Ollama:</b> скачайте <a style='color:#75D4FF;' href='https://github.com/ggml-org/llama.cpp/releases'>llama-server.exe (llama.cpp) ↗</a> "
        "и положите вместе с <code>.gguf</code> в папку <code>" + AiAssistant::aiStorageDirectory().toHtmlEscaped() + "</code>, затем нажмите «Запустить llama-server».</li>"
        "</ol>");
    lbL->addWidget(localGuideBrowser);
    svL->addWidget(localBox);

    auto updateModeUi = [cloudBox, localBox](int mode) {
        cloudBox->setVisible(mode == AiAssistant::ModeCloudFree || mode == AiAssistant::ModeHybrid);
        localBox->setVisible(mode == AiAssistant::ModeLocalOnly || mode == AiAssistant::ModeHybrid);
    };
    updateModeUi(AiAssistant::aiMode());

    connect(localGuideBtn, &QPushButton::toggled, localGuideBrowser, &QWidget::setVisible);
    connect(aiModeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, updateModeUi](int idx) {
        AiAssistant::setAiMode(idx);
        AiAssistant::setCloudFallbackEnabled(idx != AiAssistant::ModeLocalOnly);
        updateModeUi(idx);
        refreshAiStatus();
    });
    connect(cloudPresetCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this, apiPresets, cloudUrlEdit, cloudKeyEdit, cloudModelEdit](int idx) {
        if (idx == 0) {
            // Встроенный бесплатный онлайн без ключа — очищаем ключ, чтобы работал сразу из коробки
            cloudKeyEdit->clear();
            AiAssistant::setCloudApiKey(QString());
            refreshAiStatus();
            return;
        }
        if (idx < 0 || idx >= apiPresets.size() - 1) return;
        cloudUrlEdit->setText(apiPresets[idx].endpoint);
        cloudModelEdit->setText(apiPresets[idx].model);
    });
    connect(cloudRefBtn, &QPushButton::clicked, this, [apiPresets, cloudPresetCombo]() {
        const QString adminRef = AiAssistant::partnerApiRefUrl();
        if (!adminRef.isEmpty()) {
            QDesktopServices::openUrl(QUrl(adminRef));
            return;
        }
        const int idx = cloudPresetCombo->currentIndex();
        const QString u = (idx >= 0 && idx < apiPresets.size() && !apiPresets[idx].signupUrl.isEmpty())
            ? apiPresets[idx].signupUrl
            : QString("https://vsegpt.ru/");
        QDesktopServices::openUrl(QUrl(u));
    });
    connect(cloudTestBtn, &QPushButton::clicked, this, [this, cloudTestBtn, cloudPresetCombo, cloudUrlEdit, cloudKeyEdit, cloudModelEdit]() {
        if (cloudPresetCombo->currentIndex() == 0 && cloudKeyEdit->text().trimmed().isEmpty()) {
            QMessageBox::information(this, "Проверка API", "Встроенный бесплатный онлайн-режим активен из коробки — ключ не требуется!");
            return;
        }
        const QString u = cloudUrlEdit->text().trimmed();
        const QString k = cloudKeyEdit->text().trimmed();
        const QString m = cloudModelEdit->text().trimmed();
        cloudTestBtn->setEnabled(false);
        cloudTestBtn->setText("Проверка…");
        std::thread([this, cloudTestBtn, u, k, m]() {
            bool ok = false;
            const QString res = AiAssistant::testCloudApiConnection(u, k, m, &ok);
            QMetaObject::invokeMethod(this, [this, cloudTestBtn, res, ok]() {
                cloudTestBtn->setEnabled(true);
                cloudTestBtn->setText("Проверить API");
                if (ok) QMessageBox::information(this, "Проверка API", res);
                else QMessageBox::warning(this, "Проверка API", res);
            }, Qt::QueuedConnection);
        }).detach();
    });
    connect(cloudSaveBtn, &QPushButton::clicked, this, [this, cloudUrlEdit, cloudKeyEdit, cloudModelEdit](){
        AiAssistant::setCloudEndpointUrl(cloudUrlEdit->text());
        AiAssistant::setCloudApiKey(cloudKeyEdit->text());
        AiAssistant::setCloudModelName(cloudModelEdit->text());
        refreshAiStatus();
        QMessageBox::information(this, "Облачный API", "Настройки API сохранены.");
    });
    connect(autoOllamaBtn, &QPushButton::clicked, this, [this, autoOllamaBtn](){
        autoOllamaBtn->setEnabled(false);
        autoOllamaBtn->setText("Подключаю…");
        std::thread([this, autoOllamaBtn](){
            QString msg;
            AiAssistant::ensureLocalLlmReady(&msg);
            QMetaObject::invokeMethod(this, [this, autoOllamaBtn, msg](){
                autoOllamaBtn->setEnabled(true);
                autoOllamaBtn->setText("Автоподключить Ollama / GGUF");
                refreshAiStatus();
                QMessageBox::information(this, "Автоподключение ИИ", msg);
            }, Qt::QueuedConnection);
        }).detach();
    });

    // Тихое автоподключение локальной LLM при старте — ТОЛЬКО если пользователь включил локальный/гибридный режим!
    if (AiAssistant::aiMode() != AiAssistant::ModeCloudFree && hwInfo.meetsLocalMin && !AiAssistant::findOllamaExe().isEmpty()) {
        QTimer::singleShot(3500, this, [this](){
            std::thread([this](){
                QString dummy;
                if (AiAssistant::ensureLocalLlmReady(&dummy)) {
                    QMetaObject::invokeMethod(this, [this](){ refreshAiStatus(); }, Qt::QueuedConnection);
                }
            }).detach();
        });
    }
    modL->addWidget(serverCard);

    // ─── Блок автономного агента Hermes (Nous Research, MIT) ───
    auto* hermesCard = new QFrame(modelsPage);
    hermesCard->setStyleSheet("QFrame{background:#101726;border:1px solid rgba(139,92,246,0.34);border-radius:14px;}QLabel{border:none;background:transparent;}");
    auto* hmL = new QVBoxLayout(hermesCard);
    hmL->setContentsMargins(16, 12, 16, 12);
    hmL->setSpacing(8);

    auto* hmTop = new QHBoxLayout();
    auto* hmTitle = new QLabel(
        "<b style='font-size:14.5px;color:#FFFFFF;'>⚡ Автономный агент Hermes (Nous Research, MIT)</b><br>"
        "<span style='color:#9BB2CE;font-size:11.5px;'>Устанавливается в %LOCALAPPDATA%\\hermes и автоматически синхронизирует ключи (.env + config.yaml) с выбранной выше моделью.</span>",
        hermesCard);
    hmTitle->setWordWrap(true);
    const HermesStatus hmInit = HermesAgentBridge::detect();
    auto* hmPill = new QLabel(hmInit.summaryRu, hermesCard);
    hmPill->setStyleSheet(hmInit.installed
        ? "background:rgba(108,203,95,0.16);color:#7CE070;border:1px solid rgba(108,203,95,0.45);border-radius:12px;padding:4px 12px;font-size:11px;font-weight:700;"
        : "background:rgba(139,92,246,0.16);color:#D8B4FE;border:1px solid rgba(139,92,246,0.45);border-radius:12px;padding:4px 12px;font-size:11px;font-weight:700;");
    hmTop->addWidget(hmTitle, 1);
    hmTop->addWidget(hmPill, 0, Qt::AlignTop);
    hmL->addLayout(hmTop);

    // Понятный переключатель активного движка: Обычный ИИ vs Hermes vs Antigravity
    auto* enginePickRow = new QHBoxLayout();
    auto* enginePickLbl = new QLabel("Кто отвечает в чате сейчас:", hermesCard);
    enginePickLbl->setStyleSheet("color:#FFFFFF;font-size:12.5px;font-weight:700;");
    auto* enginePickCombo = new QComboBox(hermesCard);
    enginePickCombo->addItem("🧠 Обычный ИИ (быстрый чат через выбранный выше API / Локальную модель)");
    enginePickCombo->addItem("⚡ Агент Hermes (выполнение задач, команд и скиллов через ту же модель)");
    enginePickCombo->addItem("🚀 Antigravity (умный агент через agy CLI, автооткат на API)");
    enginePickCombo->setCurrentIndex(AntigravityBridge::activeChatEngine());
    enginePickCombo->setStyleSheet("QComboBox{background:rgba(96,205,255,0.14);color:#FFFFFF;border:1px solid rgba(96,205,255,0.45);border-radius:8px;padding:6px 10px;font-size:12px;font-weight:600;}");
    enginePickRow->addWidget(enginePickLbl);
    enginePickRow->addWidget(enginePickCombo, 1);
    hmL->addLayout(enginePickRow);

    auto* hmModeRow = new QHBoxLayout();
    auto* hmModeLbl = new QLabel("Режим безопасности:", hermesCard);
    hmModeLbl->setStyleSheet("color:#CFE2FA;font-size:12px;font-weight:600;");
    auto* hmModeCombo = new QComboBox(hermesCard);
    hmModeCombo->addItem("🛡 Безопасный (чат, поиск, анализ окна и скиллы — по умолчанию)");
    hmModeCombo->addItem("⚡ Автономный агент (терминал, файлы и команды на ПК)");
    hmModeCombo->setCurrentIndex(HermesAgentBridge::safetyMode() == HermesSafetyMode::Autonomous ? 1 : 0);
    hmModeCombo->setStyleSheet("QComboBox{background:rgba(255,255,255,0.06);color:#FFFFFF;border:1px solid rgba(139,92,246,0.4);border-radius:8px;padding:5px 10px;font-size:12px;}");
    hmModeRow->addWidget(hmModeLbl);
    hmModeRow->addWidget(hmModeCombo, 1);
    hmL->addLayout(hmModeRow);

    // Тумблер Windows 11: Запуск Hermes с правами администратора (опционально)
    auto* hmAdminRow = new QHBoxLayout();
    auto* hmAdminLbl = new QLabel(
        "<b style='color:#F3F3F3;font-size:12px;'>🛡 Запускать Hermes с правами администратора</b><br>"
        "<span style='color:#9BB2CE;font-size:11px;'>Позволяет Hermes выполнять системные команды и ускоряет запуск (без понижения прав через explorer.exe).</span>",
        hermesCard);
    hmAdminLbl->setWordWrap(true);
    auto* hmAdminToggle = new Win11ToggleSwitch(hermesCard);
    hmAdminToggle->setCheckedInstant(HermesAgentBridge::runAsAdmin());
    hmAdminRow->addWidget(hmAdminLbl, 1);
    hmAdminRow->addWidget(hmAdminToggle);
    hmL->addLayout(hmAdminRow);

    auto* hmBtnRow = new QHBoxLayout();
    auto* hmInstallBtn = new QPushButton(hmInit.installed ? "↻ Обновить / Переустановить Hermes" : "⬇ Установить Hermes в 1 клик", hermesCard);
    hmInstallBtn->setCursor(Qt::PointingHandCursor);
    hmInstallBtn->setStyleSheet("QPushButton{background:#7C3AED;color:#FFFFFF;border:none;border-radius:9px;padding:7px 14px;font-weight:700;font-size:12px;}QPushButton:hover{background:#8B5CF6;}QPushButton:disabled{background:#3F3A56;color:#9CA3AF;}");
    auto* hmTestBtn = new QPushButton("🔍 Проверить Hermes", hermesCard);
    hmTestBtn->setCursor(Qt::PointingHandCursor);
    hmTestBtn->setStyleSheet("QPushButton{background:rgba(108,203,95,0.18);color:#7CE070;border:1px solid rgba(108,203,95,0.45);border-radius:9px;padding:7px 12px;font-weight:600;font-size:12px;}QPushButton:hover{background:rgba(108,203,95,0.32);}");
    auto* hmSyncBtn = new QPushButton("🔄 Синхронизировать .env", hermesCard);
    hmSyncBtn->setCursor(Qt::PointingHandCursor);
    hmSyncBtn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.16);color:#DFF4FF;border:1px solid rgba(96,205,255,0.4);border-radius:9px;padding:7px 12px;font-weight:600;font-size:12px;}QPushButton:hover{background:rgba(96,205,255,0.28);}");
    auto* hmSkillsBtn = new QPushButton("🧩 Скиллы StereoTweaker", hermesCard);
    hmSkillsBtn->setCursor(Qt::PointingHandCursor);
    hmSkillsBtn->setStyleSheet(hmSyncBtn->styleSheet());
    hmBtnRow->addWidget(hmInstallBtn);
    hmBtnRow->addWidget(hmTestBtn);
    hmBtnRow->addWidget(hmSyncBtn);
    hmBtnRow->addWidget(hmSkillsBtn);
    hmBtnRow->addStretch();
    hmL->addLayout(hmBtnRow);

    auto* hmNote = new QLabel(
        "💡 Hermes использует модель и API-ключ из блока «Провайдер API» выше (или локальный Ollama / LM Studio). "
        "Переключать режим «Чат / Hermes» можно как здесь, так и кнопкой «⚡ Hermes» в шапке плавающего агента.",
        hermesCard);
    hmNote->setWordWrap(true);
    hmNote->setStyleSheet("color:#8BA3C0;font-size:11px;");
    hmL->addWidget(hmNote);

    connect(enginePickCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [hmNote](int idx){
        AntigravityBridge::setActiveChatEngine(idx);
        if (idx == AntigravityBridge::EngineAntigravity) {
            QString d;
            AntigravityBridge::testConnection(&d);
            hmNote->setText("🚀 Активен умный агент Antigravity (agy CLI). " + d);
        } else if (idx == AntigravityBridge::EngineHermes) {
            QString d;
            HermesAgentBridge::syncConfigFromStereoAgent(&d);
            hmNote->setText("⚡ Активен режим агента Hermes. " + d);
        } else {
            hmNote->setText("🧠 Активен быстрый чат напрямую через выбранный API / локальную модель.");
        }
    });
    connect(hmAdminToggle, &QAbstractButton::toggled, this, [this, hmAdminToggle, hmNote](bool on){
        if (on) {
            auto ans = QMessageBox::warning(this, "Права администратора для Hermes",
                "Внимание: при включении этой опции Hermes Agent сможет выполнять команды с правами администратора Windows.\n\n"
                "Включайте только если доверяете выбранной модели и хотите разрешить системные действия. Продолжить?",
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (ans != QMessageBox::Yes) {
                hmAdminToggle->setCheckedInstant(false);
                return;
            }
        }
        HermesAgentBridge::setRunAsAdmin(on);
        QString details;
        HermesAgentBridge::syncConfigFromStereoAgent(&details);
        hmNote->setText((on ? "🛡 Права администратора для Hermes ВКЛЮЧЕНЫ. " : "✓ Права администратора для Hermes отключены. ") + details);
    });
    connect(hmTestBtn, &QPushButton::clicked, this, [this, hmNote](){
        QString details;
        bool ok = HermesAgentBridge::testConnection(&details);
        hmNote->setText(details);
        if (ok) QMessageBox::information(this, "Проверка Hermes", details);
        else QMessageBox::warning(this, "Проверка Hermes", details);
    });
    connect(hmModeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [hmNote](int idx){
        HermesAgentBridge::setSafetyMode(idx == 1 ? HermesSafetyMode::Autonomous : HermesSafetyMode::Safe);
        QString details;
        HermesAgentBridge::syncConfigFromStereoAgent(&details);
        hmNote->setText("✓ " + details);
    });
    connect(hmSyncBtn, &QPushButton::clicked, this, [this, hmNote](){
        QString details;
        bool ok = HermesAgentBridge::syncConfigFromStereoAgent(&details);
        hmNote->setText((ok ? "✓ " : "⚠ ") + details);
        if (ok) QMessageBox::information(this, "Hermes Agent", details + "\n\nФайл: " + HermesAgentBridge::configFilePath());
        else QMessageBox::warning(this, "Hermes Agent", details);
    });
    connect(hmSkillsBtn, &QPushButton::clicked, this, [this, hmNote](){
        QString details;
        bool ok = HermesAgentBridge::installStereoTweakerSkills(&details);
        hmNote->setText((ok ? "✓ " : "⚠ ") + details);
        QMessageBox::information(this, "Скиллы Hermes", details);
    });
    connect(hmInstallBtn, &QPushButton::clicked, this, [this, hmInstallBtn, hmPill, hmNote](){
        hmInstallBtn->setEnabled(false);
        hmInstallBtn->setText("⏳ Установка Hermes…");
        hmPill->setText("◐ Устанавливается (без прав админа)…");
        HermesAgentBridge::installAsync(
            [this, hmNote](const QString& line){
                QMetaObject::invokeMethod(this, [hmNote, line](){ hmNote->setText("⏳ " + line); }, Qt::QueuedConnection);
            },
            [this, hmInstallBtn, hmPill, hmNote](bool ok, const QString& summary){
                QMetaObject::invokeMethod(this, [this, hmInstallBtn, hmPill, hmNote, ok, summary](){
                    const HermesStatus st = HermesAgentBridge::detect();
                    hmInstallBtn->setEnabled(true);
                    hmInstallBtn->setText(st.installed ? "↻ Обновить / Переустановить Hermes" : "⬇ Установить Hermes в 1 клик");
                    hmPill->setText(st.summaryRu);
                    hmPill->setStyleSheet(st.installed
                        ? "background:rgba(108,203,95,0.16);color:#7CE070;border:1px solid rgba(108,203,95,0.45);border-radius:12px;padding:4px 12px;font-size:11px;font-weight:700;"
                        : "background:rgba(252,205,65,0.14);color:#FCD252;border:1px solid rgba(252,205,65,0.42);border-radius:12px;padding:4px 12px;font-size:11px;font-weight:700;");
                    hmNote->setText((ok ? "✓ " : "⚠ ") + summary);
                    if (ok) QMessageBox::information(this, "Hermes Agent", summary);
                    else QMessageBox::warning(this, "Hermes Agent", summary);
                }, Qt::QueuedConnection);
            }
        );
    });
    modL->addWidget(hermesCard);

    // Экран установки в стиле Mimvox (3 шага + выбор движка и моделей + прогресс)
    auto* mvWelcome = new QFrame(modelsPage);
    mvWelcome->setStyleSheet("QFrame{background:#101722;border:1px solid rgba(96,205,255,0.22);border-radius:14px;}QLabel{border:none;background:transparent;}");
    auto* mvwL = new QVBoxLayout(mvWelcome);
    mvwL->setContentsMargins(16, 12, 16, 12);
    mvwL->setSpacing(10);

    auto* mvTop = new QHBoxLayout();
    auto* mvTitle = new QLabel("<b style='font-size:15px;color:#FFFFFF;'>Установить свой голос</b><br><span style='color:#92A7C2;font-size:11.5px;'>Выберите готовый голос из коробки (живой или роботизированный) или запишите свой собственный голос в 3 шага.</span>", mvWelcome);
    mvTitle->setWordWrap(true);
    const StereoTts::MimvoxInfo mvDetected = StereoTts::detectMimvox();
    QString initPillTxt = mvDetected.installed
        ? QString("● Mimvox найден (%1 гол.)").arg(mvDetected.voices.size())
        : (StereoTts::isEdgeTtsAvailable() ? "● Edge Neural готов" : "● Движок не настроен");
    auto* mvStatusPill = new QLabel(initPillTxt, mvWelcome);
    mvStatusPill->setStyleSheet((mvDetected.installed || StereoTts::isEdgeTtsAvailable())
        ? "background:rgba(108,203,95,0.16);color:#7CE070;border:1px solid rgba(108,203,95,0.45);border-radius:12px;padding:4px 12px;font-size:11px;font-weight:700;"
        : "background:rgba(252,205,65,0.14);color:#FCD252;border:1px solid rgba(252,205,65,0.42);border-radius:12px;padding:4px 12px;font-size:11px;font-weight:700;");
    if (mvDetected.installed) {
        const QString savedVoice = StereoTts::cloneVoiceName().trimmed();
        if ((savedVoice.isEmpty() || savedVoice == "My voice") && !mvDetected.activeVoice.isEmpty()) {
            StereoTts::setCloneVoiceName(mvDetected.activeVoice);
        }
        // Фоновый прогрев OmniVoice на GPU при старте (только если окно Mimvox не открыто)
        QTimer::singleShot(2500, this, []{
            std::thread([]{ StereoTts::prewarmMimvox(); }).detach();
        });
    }
    mvTop->addWidget(mvTitle, 1);
    mvTop->addWidget(mvStatusPill, 0, Qt::AlignTop);
    mvwL->addLayout(mvTop);

    auto* voiceBoxRow = new QHBoxLayout();
    voiceBoxRow->addWidget(new QLabel("Активный голос помощника (все встроенные и добавленные):", mvWelcome));
    auto* builtinVoiceCombo = new QComboBox(mvWelcome);
    auto refillUnifiedCombo = [](QComboBox* cb) {
        if (!cb) return;
        cb->blockSignals(true);
        cb->clear();
        const auto allV = StereoTts::allUnifiedVoices();
        const QString curId = StereoTts::activeUnifiedVoiceId();
        int matchIdx = 0;
        for (int i = 0; i < allV.size(); ++i) {
            cb->addItem(allV[i].label, allV[i].id);
            if (allV[i].id.compare(curId, Qt::CaseInsensitive) == 0) matchIdx = i;
        }
        if (cb->count() > 0) cb->setCurrentIndex(matchIdx);
        cb->blockSignals(false);
    };
    refillUnifiedCombo(builtinVoiceCombo);
    auto* builtinRefreshBtn = new QPushButton("↻", mvWelcome);
    builtinRefreshBtn->setFixedWidth(30);
    builtinRefreshBtn->setToolTip("Обновить список всех голосов (включая новые Mimvox / Piper)");
    builtinRefreshBtn->setStyleSheet("QPushButton{background:rgba(255,255,255,0.08);color:#CFE9FF;border:1px solid rgba(96,205,255,0.3);border-radius:7px;padding:5px;}");
    auto* builtinApplyBtn = new QPushButton("Применить и прослушать", mvWelcome);
    builtinApplyBtn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.18);color:#60CDFF;border:1px solid rgba(96,205,255,0.42);border-radius:7px;padding:5px 12px;font-weight:600;font-size:11.5px;}");
    voiceBoxRow->addWidget(builtinVoiceCombo, 1);
    voiceBoxRow->addWidget(builtinRefreshBtn);
    voiceBoxRow->addWidget(builtinApplyBtn);
    mvwL->addLayout(voiceBoxRow);

    connect(builtinRefreshBtn, &QPushButton::clicked, this, [refillUnifiedCombo, builtinVoiceCombo]() {
        refillUnifiedCombo(builtinVoiceCombo);
    });
    connect(builtinVoiceCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [builtinVoiceCombo, mvStatusPill](int idx) {
        if (idx < 0) return;
        const QString uid = builtinVoiceCombo->itemData(idx).toString();
        if (uid.isEmpty()) return;
        QSettings().setValue("StereoTts/Enabled", true);
        StereoTts::setActiveUnifiedVoice(uid);
        mvStatusPill->setText("● Голос: " + builtinVoiceCombo->currentText().section(" —", 0, 0));
    });
    connect(builtinApplyBtn, &QPushButton::clicked, this, [builtinVoiceCombo, mvStatusPill]() {
        const QString uid = builtinVoiceCombo->currentData().toString();
        if (!uid.isEmpty()) StereoTts::setActiveUnifiedVoice(uid);
        QSettings().setValue("StereoTts/Enabled", true);
        mvStatusPill->setText("● Голос: " + builtinVoiceCombo->currentText().section(" —", 0, 0));
        StereoTts::instance().speak("Привет! Я Стерео Агент. Теперь я говорю выбранным голосом.");
    });

    auto* voiceHowTo = new QLabel(
        "<b>Как установить свой собственный голос (клонирование):</b> "
        "1) Установите бесплатный движок <b>Mimvox</b> (кнопка «Установить выбранное» ниже). "
        "2) Нажмите «1. Запись голоса» и надиктуйте 10–15 секунд ровным голосом (или выберите готовый .wav). "
        "3) Нажмите «2. Обучение профиля» и «3. Генерация и ответ» — выбранный здесь голос жёстко закрепляется за Stereo Agent и не сбрасывается даже при смене голоса в самом Mimvox.", mvWelcome);
    voiceHowTo->setWordWrap(true);
    voiceHowTo->setStyleSheet("color:#A9C0DA;font-size:11.5px;background:rgba(255,255,255,0.03);border:1px solid rgba(96,205,255,0.14);border-radius:8px;padding:7px 10px;");
    mvwL->addWidget(voiceHowTo);

    auto* stepsRow = new QHBoxLayout();
    stepsRow->setSpacing(10);
    auto makeStepBtn = [&](const QString& num, const QString& title, const QString& desc) {
        auto* b = new QPushButton(mvWelcome);
        b->setCursor(Qt::PointingHandCursor);
        b->setMinimumHeight(74);
        b->setStyleSheet(
            "QPushButton{background:rgba(255,255,255,0.045);border:1px solid rgba(96,205,255,0.28);border-radius:10px;text-align:left;padding:10px;color:#E6F2FF;}"
            "QPushButton:hover{background:rgba(96,205,255,0.16);border-color:#60CDFF;}");
        auto* bl = new QVBoxLayout(b);
        bl->setContentsMargins(8, 6, 8, 6);
        bl->setSpacing(3);
        auto* numL = new QLabel(QString("<span style='background:rgba(96,205,255,0.22);color:#60CDFF;padding:1px 7px;border-radius:8px;font-weight:700;'>%1</span> &nbsp;<b style='color:#fff;'>%2</b>").arg(num, title), b);
        numL->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto* descL = new QLabel(desc, b);
        descL->setWordWrap(true);
        descL->setAttribute(Qt::WA_TransparentForMouseEvents);
        descL->setStyleSheet("color:#9BB3CE;font-size:11px;");
        bl->addWidget(numL);
        bl->addWidget(descL);
        stepsRow->addWidget(b, 1);
        return std::pair<QPushButton*, QLabel*>(b, descL);
    };
    const bool hasSample = !QSettings().value("StereoTts/CloneRefWav").toString().isEmpty() && QFile::exists(QSettings().value("StereoTts/CloneRefWav").toString());
    auto [step1Btn, step1Desc] = makeStepBtn("1", "Запись голоса", hasSample ? "Образец сохранён ✓ (нажмите, чтобы перезаписать)" : "Нажмите, чтобы записать с микрофона или выбрать .wav");
    auto [step2Btn, step2Desc] = makeStepBtn("2", "Обучение профиля", "Сохранить голос для Mimvox API (127.0.0.1:8765)");
    auto [step3Btn, step3Desc] = makeStepBtn("3", "Генерация и ответ", "Запомнить этот голос для всех ответов Stereo Agent");
    mvwL->addLayout(stepsRow);

    // Шаг 1: Надёжная запись с выбранного микрофона (WinMM waveIn, PCM 16 кГц 16-бит моно + индикатор уровня)
    connect(step1Btn, &QPushButton::clicked, this, [this, step1Desc, mvStatusPill]() {
        QDialog dlg(this);
        dlg.setWindowTitle("Шаг 1 — Запись образца голоса");
        dlg.resize(500, 270);
        dlg.setStyleSheet("QDialog{background:#0E1524;color:#E6F2FF;}QLabel{color:#CFE9FF;}");
        auto* vl = new QVBoxLayout(&dlg);
        vl->setContentsMargins(18, 16, 18, 16);
        vl->setSpacing(10);

        const QString outDir = qEnvironmentVariable("LOCALAPPDATA") + "/StereoTweaker/StereoAgent";
        QDir().mkpath(outDir);
        const QString recPath = outDir + "/voice_sample.wav";

        auto* micRow = new QHBoxLayout();
        micRow->addWidget(new QLabel("Микрофон:", &dlg));
        auto* micBox = new QComboBox(&dlg);
        micBox->addItem("Системный по умолчанию", int(WAVE_MAPPER));
        for (const auto& d : StereoTalkEngine::availableMicrophones()) {
            micBox->addItem(d.name, d.index);
        }
        const QString savedMic = QSettings().value("StereoAgent/MicDevice", "").toString();
        if (!savedMic.isEmpty()) {
            const int mi = micBox->findData(savedMic.toInt());
            if (mi >= 0) micBox->setCurrentIndex(mi);
        }
        micRow->addWidget(micBox, 1);
        vl->addLayout(micRow);

        auto* stLbl = new QLabel("Говорите ровно 5–15 секунд или выберите готовый .wav.", &dlg);
        stLbl->setWordWrap(true);
        vl->addWidget(stLbl);

        auto* levelBar = new QProgressBar(&dlg);
        levelBar->setRange(0, 100);
        levelBar->setValue(0);
        levelBar->setTextVisible(false);
        levelBar->setFixedHeight(10);
        levelBar->setStyleSheet("QProgressBar{background:rgba(255,255,255,0.08);border-radius:5px;}QProgressBar::chunk{background:qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 #24D37F,stop:1 #60CDFF);border-radius:5px;}");
        vl->addWidget(levelBar);

        auto* row = new QHBoxLayout();
        auto* recBtn = new QPushButton("Начать запись", &dlg);
        auto* stopBtn = new QPushButton("Остановить и сохранить", &dlg);
        auto* pickBtn = new QPushButton("Выбрать .wav…", &dlg);
        stopBtn->setEnabled(false);
        recBtn->setStyleSheet("QPushButton{background:#60CDFF;color:#001F2A;border:none;border-radius:8px;padding:8px 14px;font-weight:700;}");
        stopBtn->setStyleSheet("QPushButton{background:rgba(255,110,125,0.22);color:#FF99A4;border:1px solid rgba(255,110,125,0.5);border-radius:8px;padding:8px 14px;font-weight:600;}");
        pickBtn->setStyleSheet("QPushButton{background:rgba(255,255,255,0.08);color:#fff;border:1px solid rgba(255,255,255,0.18);border-radius:8px;padding:8px 12px;}");
        row->addWidget(recBtn);
        row->addWidget(stopBtn);
        row->addWidget(pickBtn);
        vl->addLayout(row);

        struct WaveRecState {
            HWAVEIN hwi = nullptr;
            std::atomic<bool> active{false};
            std::atomic<int> peak{0};
            std::vector<qint16> pcm;
            std::mutex mtx;
            enum {
                kSampleRate = 16000,
                kBufSamples = 1600, // 100 ms
                kBufCount = 4
            };
            WAVEHDR hdr[kBufCount]{};
            std::vector<qint16> bufs[kBufCount];
            std::thread worker;
            static void CALLBACK cb(HWAVEIN, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR) {
                if (msg != WIM_DATA || !inst) return;
                auto* s = reinterpret_cast<WaveRecState*>(inst);
                auto* h = reinterpret_cast<WAVEHDR*>(p1);
                if (!h || h->dwBytesRecorded == 0) return;
                const int n = int(h->dwBytesRecorded / sizeof(qint16));
                const auto* ptr = reinterpret_cast<const qint16*>(h->lpData);
                int maxAmp = 0;
                {
                    std::lock_guard<std::mutex> lk(s->mtx);
                    if (s->pcm.size() < kSampleRate * 60) {
                        s->pcm.insert(s->pcm.end(), ptr, ptr + n);
                    }
                }
                for (int i = 0; i < n; ++i) {
                    const int a = std::abs(int(ptr[i]));
                    if (a > maxAmp) maxAmp = a;
                }
                s->peak.store(qBound(0, (maxAmp * 100) / 18000, 100));
                if (s->active.load() && s->hwi) {
                    h->dwBytesRecorded = 0;
                    waveInAddBuffer(s->hwi, h, sizeof(WAVEHDR));
                }
            }
            void stop() {
                if (!active.exchange(false) && !hwi) return;
                if (hwi) {
                    waveInStop(hwi);
                    waveInReset(hwi);
                    for (int i = 0; i < kBufCount; ++i) waveInUnprepareHeader(hwi, &hdr[i], sizeof(WAVEHDR));
                    waveInClose(hwi);
                    hwi = nullptr;
                }
                peak.store(0);
            }
            bool saveWav(const QString& path) {
                std::lock_guard<std::mutex> lk(mtx);
                if (pcm.size() < 800) return false;
                QFile f(path);
                if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
                const quint32 dataBytes = quint32(pcm.size() * sizeof(qint16));
                const quint32 riffSize = 36 + dataBytes;
                const quint32 sr = kSampleRate;
                const quint32 byteRate = sr * 2;
                const quint16 blockAlign = 2, bps = 16, channels = 1, fmt = 1;
                const quint32 fmtSize = 16;
                f.write("RIFF", 4); f.write(reinterpret_cast<const char*>(&riffSize), 4);
                f.write("WAVE", 4);
                f.write("fmt ", 4); f.write(reinterpret_cast<const char*>(&fmtSize), 4);
                f.write(reinterpret_cast<const char*>(&fmt), 2);
                f.write(reinterpret_cast<const char*>(&channels), 2);
                f.write(reinterpret_cast<const char*>(&sr), 4);
                f.write(reinterpret_cast<const char*>(&byteRate), 4);
                f.write(reinterpret_cast<const char*>(&blockAlign), 2);
                f.write(reinterpret_cast<const char*>(&bps), 2);
                f.write("data", 4); f.write(reinterpret_cast<const char*>(&dataBytes), 4);
                f.write(reinterpret_cast<const char*>(pcm.data()), dataBytes);
                f.close();
                return true;
            }
        };

        auto state = std::make_shared<WaveRecState>();
        auto ticks = std::make_shared<int>(0);
        auto* timer = new QTimer(&dlg);
        timer->setInterval(100);
        connect(timer, &QTimer::timeout, &dlg, [state, levelBar, stLbl, ticks]() {
            (*ticks)++;
            levelBar->setValue(state->peak.load());
            if (*ticks % 5 == 0) {
                stLbl->setText(QString("Идёт запись… %1.%2 сек (говорите в микрофон)").arg(*ticks / 10).arg(*ticks % 10));
            }
        });
        connect(recBtn, &QPushButton::clicked, &dlg, [state, micBox, recBtn, stopBtn, timer, ticks, stLbl]() {
            state->stop();
            { std::lock_guard<std::mutex> lk(state->mtx); state->pcm.clear(); }
            WAVEFORMATEX wf{};
            wf.wFormatTag = WAVE_FORMAT_PCM;
            wf.nChannels = 1;
            wf.nSamplesPerSec = WaveRecState::kSampleRate;
            wf.wBitsPerSample = 16;
            wf.nBlockAlign = 2;
            wf.nAvgBytesPerSec = wf.nSamplesPerSec * wf.nBlockAlign;
            const UINT devId = UINT(micBox->currentData().toInt());
            MMRESULT res = waveInOpen(&state->hwi, devId, &wf, reinterpret_cast<DWORD_PTR>(&WaveRecState::cb),
                                      reinterpret_cast<DWORD_PTR>(state.get()), CALLBACK_FUNCTION);
            if (res != MMSYSERR_NOERROR) {
                stLbl->setText(QString("Не удалось открыть микрофон (код WinMM: %1). Проверьте выбор микрофона и разрешения Windows.").arg(int(res)));
                state->hwi = nullptr;
                return;
            }
            state->active.store(true);
            for (int i = 0; i < WaveRecState::kBufCount; ++i) {
                state->bufs[i].assign(WaveRecState::kBufSamples, 0);
                state->hdr[i] = WAVEHDR{};
                state->hdr[i].lpData = reinterpret_cast<LPSTR>(state->bufs[i].data());
                state->hdr[i].dwBufferLength = DWORD(WaveRecState::kBufSamples * sizeof(qint16));
                waveInPrepareHeader(state->hwi, &state->hdr[i], sizeof(WAVEHDR));
                waveInAddBuffer(state->hwi, &state->hdr[i], sizeof(WAVEHDR));
            }
            waveInStart(state->hwi);
            *ticks = 0;
            recBtn->setEnabled(false);
            stopBtn->setEnabled(true);
            micBox->setEnabled(false);
            timer->start();
            stLbl->setText("Идёт запись… говорите в микрофон!");
        });
        connect(stopBtn, &QPushButton::clicked, &dlg, [&, state, recPath, timer, levelBar, stLbl, recBtn, stopBtn, micBox, step1Desc, mvStatusPill]() {
            timer->stop();
            state->stop();
            levelBar->setValue(0);
            recBtn->setEnabled(true);
            stopBtn->setEnabled(false);
            micBox->setEnabled(true);
            if (!state->saveWav(recPath) || QFileInfo(recPath).size() < 2000) {
                stLbl->setText("Аудио не записалось или запись слишком короткая. Проверьте, что шкала уровня двигается, и попробуйте ещё раз.");
                return;
            }
            QSettings().setValue("StereoTts/CloneRefWav", recPath);
            QSettings().setValue("StereoAgent/MicDevice", micBox->currentData().toInt() == int(WAVE_MAPPER) ? QString() : QString::number(micBox->currentData().toInt()));
            step1Desc->setText(QString("Образец записан ✓ (%1 КБ)").arg(QFileInfo(recPath).size() / 1024));
            mvStatusPill->setText("● Шаг 1 выполнен");
            dlg.accept();
        });
        connect(pickBtn, &QPushButton::clicked, &dlg, [this, &dlg, step1Desc, mvStatusPill]() {
            QString p = QFileDialog::getOpenFileName(this, "Выберите образец голоса (.wav)", QString(), "Audio (*.wav)");
            if (p.isEmpty()) return;
            QSettings().setValue("StereoTts/CloneRefWav", p);
            step1Desc->setText("Образец выбран ✓ " + QFileInfo(p).fileName());
            mvStatusPill->setText("● Шаг 1 выполнен");
            dlg.accept();
        });
        connect(&dlg, &QDialog::finished, &dlg, [state]() { state->stop(); });
        dlg.exec();
    });

    // Шаг 2: Подготовка и «обучение» профиля голоса для Mimvox API
    connect(step2Btn, &QPushButton::clicked, this, [this, step2Desc, mvStatusPill]() {
        const QString refWav = QSettings().value("StereoTts/CloneRefWav").toString();
        if (refWav.isEmpty() || !QFile::exists(refWav)) {
            QMessageBox::information(this, "Шаг 2 — Обучение", "Сначала выполните Шаг 1: запишите или выберите образец голоса (.wav).");
            return;
        }
        bool ok = false;
        const QString curName = StereoTts::cloneVoiceName().isEmpty() ? QString("My voice") : StereoTts::cloneVoiceName();
        const QString voiceName = QInputDialog::getText(this, "Шаг 2 — Имя голосового профиля", "Название вашего голоса:", QLineEdit::Normal, curName, &ok).trimmed();
        if (!ok || voiceName.isEmpty()) return;

        const QString profDir = qEnvironmentVariable("LOCALAPPDATA") + "/StereoTweaker/TTS/voices/" + voiceName;
        QDir().mkpath(profDir);
        const QString destWav = profDir + "/sample.wav";
        QFile::remove(destWav);
        QFile::copy(refWav, destWav);
        StereoTts::setCloneVoiceName(voiceName);

        const StereoTts::MimvoxInfo mv = StereoTts::detectMimvox();
        if (mv.installed) {
            // Создаём полноценный профиль голоса прямо в папке voices установленного Mimvox
            // (sample.wav + reference.wav + voice.json), чтобы OmniVoice сразу мог им говорить
            const QString mvVoiceDir = mv.dataDir + "/voices/" + voiceName;
            QDir().mkpath(mvVoiceDir);
            QFile::remove(mvVoiceDir + "/sample.wav");
            QFile::copy(refWav, mvVoiceDir + "/sample.wav");
            QFile::remove(mvVoiceDir + "/reference.wav");
            QFile::copy(refWav, mvVoiceDir + "/reference.wav");
            QJsonObject vj;
            vj["id"] = voiceName;
            vj["name"] = voiceName;
            vj["created"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
            vj["language"] = "ru";
            QFile vjf(mvVoiceDir + "/voice.json");
            if (vjf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                vjf.write(QJsonDocument(vj).toJson(QJsonDocument::Indented));
            }
            const bool guiOpen = StereoTts::isMimvoxGuiRunning();
            const bool up = guiOpen ? true : StereoTts::startMimvoxServerIfNeeded();
            step2Desc->setText("Профиль «" + voiceName + "» готов ✓ (" + (up ? "Mimvox прогревается" : "Mimvox найден") + ")");
            mvStatusPill->setText("● Mimvox подключён");
            mvStatusPill->setStyleSheet("background:rgba(108,203,95,0.16);color:#7CE070;border:1px solid rgba(108,203,95,0.45);border-radius:12px;padding:4px 12px;font-size:11px;font-weight:700;");
            QMessageBox::information(this, "Шаг 2 — Готово",
                "Mimvox автоматически найден в:\n" + mv.installDir +
                "\nПрофиль голоса «" + voiceName + "» создан (sample.wav + reference.wav + voice.json)!\nЧерез ~10–15 секунд OmniVoice загрузится и можно нажимать Шаг 3.");
        } else {
            step2Desc->setText("Профиль «" + voiceName + "» сохранён (Mimvox не найден)");
            mvStatusPill->setText("● Ожидает Mimvox");
            auto res = QMessageBox::question(this, "Шаг 2 — Профиль сохранён",
                "Образец голоса «" + voiceName + "» сохранён в:\n" + destWav +
                "\n\nMimvox не найден на ПК. Открыть страницу скачивания Mimvox на GitHub?");
            if (res == QMessageBox::Yes) {
                QDesktopServices::openUrl(QUrl("https://github.com/tarpetos/mimvox/releases/latest"));
            }
        }
    });

    // Шаг 3: Запомнить голос и озвучить тестовый ответ Stereo Agent
    connect(step3Btn, &QPushButton::clicked, this, [this, step3Desc, mvStatusPill]() {
        const QString voiceName = StereoTts::cloneVoiceName().isEmpty() ? QString("My voice") : StereoTts::cloneVoiceName();
        QSettings().setValue("StereoTts/Enabled", true);
        StereoTts::setActiveEngine(3); // Mimvox (с автоматическим откатом на SAPI, если Mimvox не запущен)
        step3Desc->setText("Активен ✓ «" + voiceName + "» для всех ответов");
        mvStatusPill->setText("● Голос запомнен");
        mvStatusPill->setStyleSheet("background:rgba(108,203,95,0.16);color:#7CE070;border:1px solid rgba(108,203,95,0.45);border-radius:12px;padding:4px 12px;font-size:11px;font-weight:700;");
        StereoTts::instance().speak("Привет! Я Стерео Агент. Этот голос запомнен, теперь я буду отвечать им.");
    });
    modL->addWidget(mvWelcome);

    auto* dlCard = new QFrame(modelsPage);
    dlCard->setObjectName("Win11SectionCard");
    dlCard->setStyleSheet(Win11Ui::sectionCardStyle());
    auto* dlL = new QVBoxLayout(dlCard);
    dlL->setContentsMargins(16, 14, 16, 14);
    dlL->setSpacing(8);
    auto* dlH = new QLabel("Движок и модели — выберите компоненты для установки", dlCard);
    dlH->setStyleSheet("color:#FFFFFF;font-size:14px;font-weight:600;");
    dlL->addWidget(dlH);

    Win11ToggleSwitch* chkEngine = nullptr;
    Win11ToggleSwitch* chkQwen = nullptr;
    Win11ToggleSwitch* chkPhi3 = nullptr;
    Win11ToggleSwitch* chkLlamaSrv = nullptr;
    Win11ToggleSwitch* chkPiper = nullptr;
    Win11ToggleSwitch* chkMimvox = nullptr;

    dlL->addWidget(Win11Ui::makeToggleRow(dlCard, "Speech Engine (обязательно)",
        "StereoTalk / Whisper для голосового ввода и базовые голоса SAPI", true, &chkEngine));
    chkEngine->setEnabled(false);
    dlL->addWidget(Win11Ui::makeToggleRow(dlCard, "Qwen2.5 1.5B Instruct (GGUF, ~1.1 ГБ)",
        "Быстрая локальная русская нейросеть (чат, ответы по окнам, от 8 ГБ ОЗУ)", true, &chkQwen));
    dlL->addWidget(Win11Ui::makeToggleRow(dlCard, "Microsoft Phi-3 Mini 4K (GGUF, ~2.3 ГБ)",
        "Продвинутая локальная модель для сложных вопросов и кода", false, &chkPhi3));
    dlL->addWidget(Win11Ui::makeToggleRow(dlCard, "Портативный llama-server (llama.cpp)",
        "Локальный движок для запуска .gguf моделей без Ollama (откроет релизы)", false, &chkLlamaSrv));
    dlL->addWidget(Win11Ui::makeToggleRow(dlCard, "Piper TTS — русский офлайн-голос (~65 МБ)",
        "Реалистичная озвучка без интернета и без видеокарты", false, &chkPiper));
    dlL->addWidget(Win11Ui::makeToggleRow(dlCard, "Mimvox (OmniVoice / VoxCPM)",
        mvDetected.installed
            ? ("Уже установлен в " + mvDetected.installDir + " ✓")
            : "Бесплатный движок для клонирования и озвучки вашим собственным голосом",
        !mvDetected.installed, &chkMimvox));
    chkMimvox->setEnabled(!mvDetected.installed);

    auto* dlRow = new QHBoxLayout();
    auto* dlStartBtn = new QPushButton("Установить выбранное", dlCard);
    dlStartBtn->setStyleSheet("QPushButton{background:#60CDFF;color:#001F2A;border:none;border-radius:9px;padding:8px 18px;font-weight:700;font-size:12.5px;}QPushButton:hover{background:#82DAFF;}");
    auto* dlMimvoxBtn = new QPushButton(mvDetected.installed ? "Запустить Mimvox" : "GitHub Mimvox Releases", dlCard);
    dlMimvoxBtn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.14);color:#CFE9FF;border:1px solid rgba(96,205,255,0.36);border-radius:9px;padding:8px 14px;font-weight:600;font-size:12px;}");
    auto* dlNoMimvoxBtn = new QPushButton("Без Mimvox (SAPI / Edge)", dlCard);
    dlNoMimvoxBtn->setStyleSheet("QPushButton{background:rgba(108,203,95,0.16);color:#7CE070;border:1px solid rgba(108,203,95,0.4);border-radius:9px;padding:8px 14px;font-weight:600;font-size:12px;}");
    dlRow->addWidget(dlStartBtn);
    dlRow->addWidget(dlMimvoxBtn);
    dlRow->addWidget(dlNoMimvoxBtn);
    dlRow->addStretch();
    dlL->addLayout(dlRow);

    auto* dlBar = new FluentAnimatedProgressBar(QColor("#60CDFF"), dlCard);
    dlBar->setValue(0);
    dlBar->setLabel("Готово к установке");
    dlBar->setVisible(false);
    dlL->addWidget(dlBar);
    modL->addWidget(dlCard);

    connect(dlNoMimvoxBtn, &QPushButton::clicked, this, [this, mvStatusPill]{
        StereoTts::setActiveEngine(StereoTts::isEdgeTtsAvailable() ? 1 : 0);
        mvStatusPill->setText(StereoTts::isEdgeTtsAvailable() ? "● Edge Neural активен" : "● Windows SAPI активен");
        mvStatusPill->setStyleSheet("background:rgba(108,203,95,0.16);color:#7CE070;border:1px solid rgba(108,203,95,0.45);border-radius:12px;padding:4px 12px;font-size:11px;font-weight:700;");
        QMessageBox::information(this, "Stereo Agent", "Режим без Mimvox включён:\n" + QString(StereoTts::isEdgeTtsAvailable() ? "Edge Neural TTS (живой голос)" : "Windows SAPI (встроенный офлайн-голос)"));
    });
    QComboBox* mvModelsVoiceCombo = nullptr;
    if (mvDetected.installed && !mvDetected.voices.isEmpty()) {
        auto* vRow = new QHBoxLayout();
        vRow->addWidget(new QLabel("Голос Mimvox для ответов Stereo Agent:", dlCard));
        auto* vCombo = new QComboBox(dlCard);
        mvModelsVoiceCombo = vCombo;
        vCombo->addItems(mvDetected.voices);
        const QString curV = StereoTts::cloneVoiceName();
        if (mvDetected.voices.contains(curV)) vCombo->setCurrentText(curV);
        else if (!mvDetected.activeVoice.isEmpty()) vCombo->setCurrentText(mvDetected.activeVoice);
        connect(vCombo, &QComboBox::currentTextChanged, this, [](const QString& v){
            StereoTts::setCloneVoiceName(v);
            StereoTts::setActiveEngine(3);
        });
        auto* unlockBtn = new QPushButton("Освободить Mimvox", dlCard);
        unlockBtn->setToolTip("Остановить фоновый mimvox-server.exe, чтобы открыть окно Mimvox без ошибки «занят»");
        unlockBtn->setStyleSheet("QPushButton{background:rgba(255,196,65,0.16);color:#FFD666;border:1px solid rgba(255,196,65,0.42);border-radius:8px;padding:4px 10px;font-size:11px;font-weight:600;}");
        connect(unlockBtn, &QPushButton::clicked, this, [this](){
            StereoTts::stopMimvoxServer();
            QMessageBox::information(this, "Mimvox", "Фоновый mimvox-server.exe остановлен — теперь можно свободно открыть окно Mimvox.");
        });
        vRow->addWidget(vCombo, 1);
        vRow->addWidget(unlockBtn);
        dlL->addLayout(vRow);
    }
    connect(qApp, &QCoreApplication::aboutToQuit, this, []{ StereoTts::stopMimvoxServer(); });
    connect(dlMimvoxBtn, &QPushButton::clicked, this, [mvDetected]{
        if (mvDetected.installed && !mvDetected.exePath.isEmpty()) {
            // Сначала освобождаем engine.lock от headless mimvox-server.exe!
            StereoTts::stopMimvoxServer();
            QTimer::singleShot(300, [mvDetected](){
                QProcess::startDetached(mvDetected.exePath, {}, mvDetected.installDir);
            });
        } else {
            QDesktopServices::openUrl(QUrl("https://github.com/tarpetos/mimvox/releases/latest"));
        }
    });
    connect(dlStartBtn, &QPushButton::clicked, this, [this, chkQwen, chkPhi3, chkLlamaSrv, chkPiper, chkMimvox, dlBar, dlStartBtn, mvStatusPill]{
        if (chkMimvox->isChecked()) {
            QDesktopServices::openUrl(QUrl("https://github.com/tarpetos/mimvox/releases/latest"));
        }
        if (chkLlamaSrv->isChecked()) {
            QDesktopServices::openUrl(QUrl("https://github.com/ggml-org/llama.cpp/releases/latest"));
        }
        QVector<QPair<QString, QString>> downloads; // {url, targetDir}
        const QString aiDir = AiAssistant::aiStorageDirectory();
        const QString piperDir = StereoTts::piperDir();
        if (chkQwen->isChecked()) downloads.append({"https://huggingface.co/Qwen/Qwen2.5-1.5B-Instruct-GGUF/resolve/main/qwen2.5-1.5b-instruct-q4_k_m.gguf", aiDir});
        if (chkPhi3->isChecked()) downloads.append({"https://huggingface.co/microsoft/Phi-3-mini-4k-instruct-gguf/resolve/main/Phi-3-mini-4k-instruct-q4.gguf", aiDir});
        if (chkPiper->isChecked()) {
            downloads.append({"https://huggingface.co/rhasspy/piper-voices/resolve/main/ru/ru_RU/dmitri/medium/ru_RU-dmitri-medium.onnx", piperDir});
            downloads.append({"https://huggingface.co/rhasspy/piper-voices/resolve/main/ru/ru_RU/dmitri/medium/ru_RU-dmitri-medium.onnx.json", piperDir});
        }
        if (downloads.isEmpty()) return;

        QDir().mkpath(aiDir);
        QDir().mkpath(piperDir);
        dlBar->setVisible(true);
        dlBar->setIndeterminate(true);
        dlBar->setLabel(QString("Скачивание компонентов (%1 шт.)…").arg(downloads.size()));
        dlStartBtn->setEnabled(false);
        std::thread([this, downloads, aiDir, dlBar, dlStartBtn, mvStatusPill]{
            int okCnt = 0;
            for (const auto& item : downloads) {
                const QString fileName = QUrl(item.first).fileName();
                const QString destPath = item.second + "/" + fileName;
                QMetaObject::invokeMethod(this, [dlBar, fileName]{ dlBar->setLabel("Скачивание: " + fileName); }, Qt::QueuedConnection);
                QProcess p;
                p.start("curl.exe", {"-L", "--fail", "-o", destPath, item.first});
                if (p.waitForFinished(-1) && p.exitCode() == 0 && QFileInfo(destPath).size() > 512) ++okCnt;
            }
            QMetaObject::invokeMethod(this, [this, okCnt, total = downloads.size(), aiDir, dlBar, dlStartBtn, mvStatusPill]{
                dlBar->setIndeterminate(false);
                dlBar->setValue(okCnt > 0 ? 100 : 0);
                dlBar->setLabel(QString("Готово: %1 из %2 файлов").arg(okCnt).arg(total));
                dlStartBtn->setEnabled(true);
                if (okCnt > 0) {
                    mvStatusPill->setText("● Модели скачаны");
                    mvStatusPill->setStyleSheet("background:rgba(108,203,95,0.16);color:#7CE070;border:1px solid rgba(108,203,95,0.45);border-radius:12px;padding:4px 12px;font-size:11px;font-weight:700;");
                    QMessageBox::information(this, "Stereo Agent", QString("Успешно скачано %1 из %2 компонентов.\nПапка LLM-моделей: %3").arg(okCnt).arg(total).arg(aiDir));
                }
            }, Qt::QueuedConnection);
        }).detach();
    });

    // ─── Карточка умного агента 🚀 Antigravity (agy CLI) ───
    auto* agyCard = new QFrame(modelsPage);
    agyCard->setStyleSheet("QFrame{background:#101726;border:1px solid rgba(45,212,191,0.34);border-radius:14px;}QLabel{border:none;background:transparent;}");
    auto* agyL = new QVBoxLayout(agyCard);
    agyL->setContentsMargins(16, 12, 16, 12);
    agyL->setSpacing(8);
    const AntigravityStatus agyInit = AntigravityBridge::detect();
    auto* agyTop = new QHBoxLayout();
    auto* agyTitle = new QLabel(
        "<b style='font-size:14px;color:#FFFFFF;'>🚀 Умный агент Antigravity (agy CLI)</b><br>"
        "<span style='color:#9BB2CE;font-size:11.5px;'>Подключает вашего установленного агента Antigravity прямо в Stereo Agent (с автооткатом на API, если agy не установлен).</span>",
        agyCard);
    agyTitle->setWordWrap(true);
    auto* agyPill = new QLabel(agyInit.summaryRu, agyCard);
    agyPill->setStyleSheet(agyInit.installed
        ? "background:rgba(45,212,191,0.16);color:#5EEAD4;border:1px solid rgba(45,212,191,0.45);border-radius:12px;padding:4px 12px;font-size:11px;font-weight:700;"
        : "background:rgba(255,255,255,0.08);color:#9BB2CE;border:1px solid rgba(255,255,255,0.18);border-radius:12px;padding:4px 12px;font-size:11px;font-weight:600;");
    agyTop->addWidget(agyTitle, 1);
    agyTop->addWidget(agyPill, 0, Qt::AlignTop);
    agyL->addLayout(agyTop);

    auto* agyCfgRow = new QHBoxLayout();
    agyCfgRow->addWidget(new QLabel("Модель (опц.):", agyCard));
    auto* agyModelEdit = new QLineEdit(AntigravityBridge::selectedModel(), agyCard);
    agyModelEdit->setPlaceholderText("По умолчанию (как в Antigravity)");
    agyModelEdit->setStyleSheet("QLineEdit{background:rgba(255,255,255,0.06);color:#FFFFFF;border:1px solid rgba(45,212,191,0.35);border-radius:7px;padding:5px 9px;font-size:12px;}");
    agyCfgRow->addWidget(agyModelEdit, 1);
    agyCfgRow->addWidget(new QLabel("Усилие:", agyCard));
    auto* agyEffortCombo = new QComboBox(agyCard);
    agyEffortCombo->addItems({"low", "medium", "high"});
    agyEffortCombo->setCurrentText(AntigravityBridge::effortLevel());
    agyEffortCombo->setStyleSheet("QComboBox{background:rgba(255,255,255,0.06);color:#FFFFFF;border:1px solid rgba(45,212,191,0.35);border-radius:7px;padding:5px 9px;font-size:12px;}");
    agyCfgRow->addWidget(agyEffortCombo);
    auto* agyTestBtn = new QPushButton("🔍 Проверить Antigravity", agyCard);
    agyTestBtn->setCursor(Qt::PointingHandCursor);
    agyTestBtn->setStyleSheet("QPushButton{background:rgba(45,212,191,0.18);color:#5EEAD4;border:1px solid rgba(45,212,191,0.45);border-radius:8px;padding:6px 12px;font-weight:600;font-size:12px;}QPushButton:hover{background:rgba(45,212,191,0.32);}");
    agyCfgRow->addWidget(agyTestBtn);
    agyL->addLayout(agyCfgRow);

    auto* agySbRow = new QHBoxLayout();
    auto* agySbLbl = new QLabel("<b style='color:#F3F3F3;font-size:12px;'>Песочница (--sandbox)</b> <span style='color:#9BB2CE;font-size:11px;'>— ограничить доступ к терминалу</span>", agyCard);
    auto* agySbToggle = new Win11ToggleSwitch(agyCard);
    agySbToggle->setCheckedInstant(AntigravityBridge::sandboxMode());
    agySbRow->addWidget(agySbLbl, 1);
    agySbRow->addWidget(agySbToggle);
    agyL->addLayout(agySbRow);

    connect(agyModelEdit, &QLineEdit::editingFinished, this, [agyModelEdit]{ AntigravityBridge::setSelectedModel(agyModelEdit->text()); });
    connect(agyEffortCombo, &QComboBox::currentTextChanged, this, [](const QString& t){ AntigravityBridge::setEffortLevel(t); });
    connect(agySbToggle, &QAbstractButton::toggled, this, [](bool on){ AntigravityBridge::setSandboxMode(on); });
    connect(agyTestBtn, &QPushButton::clicked, this, [this]{
        QString details;
        bool ok = AntigravityBridge::testConnection(&details);
        if (ok) QMessageBox::information(this, "Antigravity CLI", details);
        else QMessageBox::warning(this, "Antigravity CLI", details);
    });
    modL->addWidget(agyCard);

    modL->addStretch();

    // ─── 5: НАСТРОЙКИ ───
    auto* settingsPage = new QWidget(pages);
    auto* sLayout = new QVBoxLayout(settingsPage);
    sLayout->setContentsMargins(0, 0, 8, 8);
    sLayout->setSpacing(10);

    StereoAgentSettings cfg = StereoAiWidget::loadSettings();

    // Вспомогательный конструктор строк в стиле «Параметры Windows 11» (иконка + подпись + Win11ToggleSwitch)
    auto makeWin11SettingRow = [](QWidget* parent, const QString& title, const QString& subtitle, bool initial,
                                  Win11ToggleSwitch** outToggle, QWidget* extraRight = nullptr) -> QFrame* {
        auto* rowFrame = new QFrame(parent);
        rowFrame->setStyleSheet(
            "QFrame { background: rgba(255,255,255,0.04); border: 1px solid rgba(255,255,255,0.08); border-radius: 9px; }"
            "QFrame:hover { background: rgba(255,255,255,0.065); border-color: rgba(96,205,255,0.22); }"
            "QLabel { background: transparent; border: none; }"
        );
        auto* hl = new QHBoxLayout(rowFrame);
        hl->setContentsMargins(12, 8, 12, 8);
        hl->setSpacing(10);
        auto* txtLbl = new QLabel(
            subtitle.isEmpty()
                ? QString("<b style='color:#F3F3F3;font-size:12.5px;'>%1</b>").arg(title)
                : QString("<b style='color:#F3F3F3;font-size:12.5px;'>%1</b><br><span style='color:rgba(255,255,255,0.58);font-size:11px;'>%2</span>").arg(title, subtitle),
            rowFrame);
        txtLbl->setWordWrap(true);
        hl->addWidget(txtLbl, 1);
        if (extraRight) hl->addWidget(extraRight);
        auto* sw = new Win11ToggleSwitch(rowFrame);
        sw->setCheckedInstant(initial);
        hl->addWidget(sw);
        if (outToggle) *outToggle = sw;
        return rowFrame;
    };

    // ─── Карточка 1: Пуск Stereo Start (одиночный клик по 4 квадратикам) ───
    auto* startCard = new QFrame(settingsPage);
    startCard->setStyleSheet("QFrame{background:rgba(255,255,255,0.045);border:1px solid rgba(96,205,255,0.26);border-radius:12px;}QLabel{background:transparent;border:none;}");
    auto* stl = new QVBoxLayout(startCard);
    stl->setContentsMargins(16, 12, 16, 12);
    stl->setSpacing(8);
    auto* sth = new QLabel("⊞  ПУСК STEREO START (ОДИНОЧНЫЙ КЛИК ПО 4 КВАДРАТИКАМ)", startCard);
    sth->setStyleSheet("color:#60CDFF;font-size:11.5px;font-weight:700;letter-spacing:0.8px;");
    stl->addWidget(sth);

    Win11ToggleSwitch* startEnableSw = nullptr;
    stl->addWidget(makeWin11SettingRow(startCard,
        "Включить Stereo Start / действие по одиночному клику",
        "При одиночном нажатии на 4 квадратика плавно открывается встроенный Пуск, системный Пуск или чат.",
        cfg.singleClickAction != 0, &startEnableSw));

    auto* singleClickRow = new QHBoxLayout();
    singleClickRow->addWidget(new QLabel("Режим одиночного клика:", startCard));
    auto* singleClickCombo = new QComboBox(startCard);
    singleClickCombo->addItems({
        "Отключено (только перетягивание / двойной клик)",
        "Список установленных программ (Часто запускаемые + Недавние + Все)",
        "Стандартное меню «Пуск» Windows",
        "Меню «Пуск» из мода Windhawk",
        "Быстрый чат Stereo Agent"
    });
    singleClickCombo->setCurrentIndex(qBound(0, cfg.singleClickAction, 4));
    auto* testStartBtn = new QPushButton("▶ Тест Пуска", startCard);
    testStartBtn->setCursor(Qt::PointingHandCursor);
    testStartBtn->setStyleSheet("QPushButton{background:#60CDFF;color:#001F2A;border:none;border-radius:8px;padding:5px 12px;font-weight:700;font-size:11.5px;}QPushButton:hover{background:#82DAFF;}");
    connect(testStartBtn, &QPushButton::clicked, this, [](){ StereoAiWidget::instance().testStartMenu(); });
    singleClickRow->addWidget(singleClickCombo, 1);
    singleClickRow->addWidget(testStartBtn);
    stl->addLayout(singleClickRow);
    connect(startEnableSw, &QAbstractButton::toggled, this, [singleClickCombo](bool on){
        if (on && singleClickCombo->currentIndex() == 0) singleClickCombo->setCurrentIndex(1);
        else if (!on && singleClickCombo->currentIndex() != 0) singleClickCombo->setCurrentIndex(0);
    });
    connect(singleClickCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [startEnableSw](int idx){
        startEnableSw->setCheckedInstant(idx != 0);
    });
    sLayout->addWidget(startCard);

    // ─── Карточка 2: Управление, трей, поведение и время (стиль Windows 11) ───
    auto* ctrlCard = new QFrame(settingsPage);
    ctrlCard->setStyleSheet(cardStyle);
    auto* cl = new QVBoxLayout(ctrlCard);
    cl->setContentsMargins(16, 12, 16, 12);
    cl->setSpacing(6);
    auto* ch = new QLabel("УПРАВЛЕНИЕ, ТРЕЙ, ВРЕМЯ И ПОВЕДЕНИЕ STEREO AGENT", ctrlCard);
    ch->setStyleSheet("color:#60CDFF;font-size:11.5px;font-weight:700;letter-spacing:0.8px;");
    cl->addWidget(ch);

    Win11ToggleSwitch* widgetChk = nullptr;
    Win11ToggleSwitch* trayChk = nullptr;
    Win11ToggleSwitch* dropExpandChk = nullptr;
    Win11ToggleSwitch* mediaChk = nullptr;
    Win11ToggleSwitch* autoHideChk = nullptr;
    Win11ToggleSwitch* hotCornerChk = nullptr;
    Win11ToggleSwitch* chimeChk = nullptr;
    Win11ToggleSwitch* hourlyVoiceChk = nullptr;
    Win11ToggleSwitch* hotkeyChk = nullptr;
    Win11ToggleSwitch* escChk = nullptr;
    Win11ToggleSwitch* soundChk = nullptr;

    auto* autoHideSpin = new QSpinBox(ctrlCard);
    autoHideSpin->setRange(5, 300);
    autoHideSpin->setValue(cfg.autoHideSeconds);
    autoHideSpin->setSuffix(" сек");

    auto* hotCornerHoldSpin = new QSpinBox(ctrlCard);
    hotCornerHoldSpin->setRange(200, 3000);
    hotCornerHoldSpin->setSingleStep(100);
    hotCornerHoldSpin->setValue(cfg.hotCornerHoldMs);
    hotCornerHoldSpin->setPrefix("Удержание ");
    hotCornerHoldSpin->setSuffix(" мс");

    auto* chimeTestBtn = new QPushButton("🕒 Тест 3D", ctrlCard);
    chimeTestBtn->setCursor(Qt::PointingHandCursor);
    chimeTestBtn->setStyleSheet("QPushButton{background:rgba(255,210,80,0.16);color:#FFD966;border:1px solid rgba(255,210,80,0.42);border-radius:7px;padding:4px 10px;font-weight:600;}");
    connect(chimeTestBtn, &QPushButton::clicked, this, [](){
        StereoAiWidget::instance().triggerOrbitalBanner(QTime::currentTime().toString("HH:mm"), 6200);
    });

    auto* voiceTimeTestBtn = new QPushButton("🔊 Озвучить время", ctrlCard);
    voiceTimeTestBtn->setCursor(Qt::PointingHandCursor);
    voiceTimeTestBtn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.16);color:#60CDFF;border:1px solid rgba(96,205,255,0.42);border-radius:7px;padding:4px 10px;font-weight:600;}");
    connect(voiceTimeTestBtn, &QPushButton::clicked, this, [](){
        StereoAiWidget::instance().triggerOrbitalBanner(QTime::currentTime().toString("HH:mm"), 4500);
        StereoTts::instance().speakCurrentTime();
    });

    cl->addWidget(makeWin11SettingRow(ctrlCard, "Плавающий виджет поверх всех окон", "Отображать 4 объёмных 3D-квадратика Stereo Agent на экране.", StereoAiWidget::instance().isVisible(), &widgetChk));
    cl->addWidget(makeWin11SettingRow(ctrlCard, "Иконка Stereo Agent в системном трее", "Быстрый доступ к чату, таймерам и настройкам из трея.", cfg.showTrayIcon, &trayChk));
    cl->addWidget(makeWin11SettingRow(ctrlCard, "Раскрывать чат после перетаскивания на окно", "Автоматически захватывать контекст окна под помощником.", cfg.autoExpandOnDrop, &dropExpandChk));
    cl->addWidget(makeWin11SettingRow(ctrlCard, "Встроенный Windows 11 плеер при музыке", "Раскрывать объёмный медиа-плеер внутри 4 квадратиков при воспроизведении.", cfg.mediaButtonEnabled, &mediaChk));
    cl->addWidget(makeWin11SettingRow(ctrlCard, "Автоскрывать виджет к краю экрана в покое", "Прятать помощник за край экрана и подсвечивать полоску возврата.", cfg.autoHideEnabled, &autoHideChk, autoHideSpin));
    cl->addWidget(makeWin11SettingRow(ctrlCard, "Появляться при удержании курсора в углу экрана", "Вызывать скрытого помощника наведением в любой угол экрана.", cfg.hotCornerEnabled, &hotCornerChk, hotCornerHoldSpin));
    cl->addWidget(makeWin11SettingRow(ctrlCard, "3D-время каждый час (Universal)", "Показывать крупную объёмную анимацию времени в начале каждого часа.", cfg.hourlyChimeEnabled, &chimeChk, chimeTestBtn));
    cl->addWidget(makeWin11SettingRow(ctrlCard, "Озвучивать время каждый час голосом", "Произносить текущее время голосом в начале каждого часа.", cfg.hourlyVoiceTimeEnabled, &hourlyVoiceChk, voiceTimeTestBtn));
    cl->addWidget(makeWin11SettingRow(ctrlCard, "Глобальная горячая клавиша вызова", "Открывать или сворачивать помощник из любой программы.", cfg.globalHotkey, &hotkeyChk));
    cl->addWidget(makeWin11SettingRow(ctrlCard, "Клавиша Escape сворачивает виджет", "Быстрое сворачивание чата, Stereo Start и плеера по Esc.", cfg.escCloses, &escChk));
    cl->addWidget(makeWin11SettingRow(ctrlCard, "Мягкие звуки Liquid Glass", "Воспроизводить стеклянные системные сигналы агента.", cfg.soundCue, &soundChk));

    auto* hkRow = new QHBoxLayout();
    hkRow->addWidget(new QLabel("Сочетание клавиш:", ctrlCard));
    auto* hkCombo = new QComboBox(ctrlCard);
    hkCombo->addItems({
        "Ctrl + Alt + Space", "Ctrl + Shift + Space", "Alt + Space", "Ctrl + Alt + A",
        "Двойной Alt (Alt ×2)", "Двойной Ctrl (Ctrl ×2)", "Двойной Shift (Shift ×2)",
        "Правый Alt (AltGr)", "F8"
    });
    hkCombo->setCurrentIndex(qBound(0, cfg.hotkeyPreset, 8));
    hkRow->addWidget(hkCombo);
    hkRow->addSpacing(10);
    hkRow->addWidget(new QLabel("Сигнал:", ctrlCard));
    auto* cueCombo = new QComboBox(ctrlCard);
    cueCombo->addItems({"Двойной колокольчик", "Мягкий импульс", "Высокий пинг"});
    cueCombo->setCurrentIndex(cfg.cueStyle);
    hkRow->addWidget(cueCombo);
    auto* testBeepBtn = new QPushButton("Тест", ctrlCard);
    testBeepBtn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.16);color:#60CDFF;border:1px solid rgba(96,205,255,0.38);border-radius:8px;padding:4px 10px;}");
    auto* customSoundsBtn = new QPushButton("🔊 Все звуки (20 событий)…", ctrlCard);
    customSoundsBtn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.16);color:#60CDFF;border:1px solid rgba(96,205,255,0.40);border-radius:8px;padding:4px 12px;font-weight:600;}QPushButton:hover{background:#60CDFF;color:#000000;}");
    connect(customSoundsBtn, &QPushButton::clicked, this, [this](){
        StereoAiWidget::openAllSoundsDialog(this);
    });
    hkRow->addWidget(testBeepBtn);
    hkRow->addWidget(customSoundsBtn);
    hkRow->addStretch();

    auto* sizeRow = new QHBoxLayout();
    sizeRow->addWidget(new QLabel("Размер 3D-виджета:", ctrlCard));
    auto* sizeCombo = new QComboBox(ctrlCard);
    sizeCombo->addItem("Средний (96 px)", 96);
    sizeCombo->addItem("Крупный (116 px)", 116);
    sizeCombo->addItem("Очень крупный (136 px)", 136);
    sizeCombo->setCurrentIndex(cfg.orbSize >= 130 ? 2 : (cfg.orbSize <= 100 ? 0 : 1));
    sizeRow->addWidget(sizeCombo);
    sizeRow->addSpacing(10);
    sizeRow->addWidget(new QLabel("Цвет:", ctrlCard));
    auto* colorCombo = new QComboBox(ctrlCard);
    colorCombo->addItems({"Синий", "Изумрудный", "Фиолетовый", "Янтарный", "Коралловый"});
    colorCombo->setCurrentIndex(cfg.orbColorTheme);
    sizeRow->addWidget(colorCombo);
    sizeRow->addSpacing(10);
    sizeRow->addWidget(new QLabel("Микрофон:", ctrlCard));
    auto* micCombo = new QComboBox(ctrlCard);
    micCombo->addItem("Системный по умолчанию");
    for (const auto& d : StereoTalkEngine::availableMicrophones()) {
        micCombo->addItem(d.name, QString::number(d.index));
    }
    if (!cfg.micDevice.isEmpty()) {
        const int mi = micCombo->findData(cfg.micDevice);
        if (mi >= 0) micCombo->setCurrentIndex(mi);
    }
    sizeRow->addWidget(micCombo, 1);

    auto* extrasRow = new QHBoxLayout();
    auto* remOpenBtn = new QPushButton("🔔 Таймеры и напоминания…", ctrlCard);
    remOpenBtn->setCursor(Qt::PointingHandCursor);
    remOpenBtn->setStyleSheet("QPushButton{background:rgba(108,203,95,0.16);color:#7CE070;border:1px solid rgba(108,203,95,0.42);border-radius:7px;padding:5px 11px;font-weight:600;}");
    connect(remOpenBtn, &QPushButton::clicked, this, [](){
        StereoAiWidget::instance().openRemindersDialog();
    });
    auto* pomSpin = new QSpinBox(ctrlCard);
    pomSpin->setRange(5, 90);
    pomSpin->setValue(cfg.pomodoroMinutes);
    pomSpin->setPrefix("Помодоро ");
    pomSpin->setSuffix(" мин");
    auto* pomStartBtn = new QPushButton("▶ Старт", ctrlCard);
    pomStartBtn->setCursor(Qt::PointingHandCursor);
    pomStartBtn->setStyleSheet("QPushButton{background:rgba(108,203,95,0.18);color:#7CE070;border:1px solid rgba(108,203,95,0.42);border-radius:7px;padding:5px 10px;font-weight:600;}");
    auto* quickActsBtn = new QPushButton("⚙ Настроить меню ПКМ помощника…", ctrlCard);
    quickActsBtn->setCursor(Qt::PointingHandCursor);
    quickActsBtn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.18);color:#60CDFF;border:1px solid rgba(96,205,255,0.45);border-radius:7px;padding:5px 12px;font-weight:700;}QPushButton:hover{background:#60CDFF;color:#001F2A;}");
    connect(pomStartBtn, &QPushButton::clicked, this, [pomSpin](){ StereoAiWidget::instance().startPomodoro(pomSpin->value()); });
    connect(quickActsBtn, &QPushButton::clicked, this, [this](){
        QDialog d(this);
        d.setWindowTitle("Настройка меню ПКМ помощника — Stereo Agent");
        d.resize(470, 560);
        d.setStyleSheet("QDialog{background:#121826;color:#F3F3F3;font-family:'Segoe UI Variable','Segoe UI',sans-serif;}");
        auto* vl = new QVBoxLayout(&d);
        vl->setContentsMargins(16, 14, 16, 14);
        vl->setSpacing(8);
        auto* hint = new QLabel("Включайте/отключайте пункты тумблерами и меняйте их порядок стрелками ↑ ↓:", &d);
        hint->setWordWrap(true);
        hint->setStyleSheet("color:#9BB2CE;font-size:12px;");
        vl->addWidget(hint);

        auto schema = StereoAiWidget::defaultContextMenuSchema();
        QHash<QString, QString> labelById;
        for (const auto& kv : schema) labelById.insert(kv.first, kv.second);

        auto curCfg = StereoAiWidget::loadSettings();
        QStringList order = curCfg.contextMenuOrder;
        for (const auto& kv : schema) if (!order.contains(kv.first)) order << kv.first;
        QSet<QString> disabledSet(curCfg.hiddenContextMenuItems.begin(), curCfg.hiddenContextMenuItems.end());

        auto* scroll = new QScrollArea(&d);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setStyleSheet("background:transparent;");
        auto* host = new QWidget(scroll);
        host->setStyleSheet("background:transparent;");
        auto* listLay = new QVBoxLayout(host);
        listLay->setContentsMargins(0, 0, 4, 0);
        listLay->setSpacing(5);
        scroll->setWidget(host);
        vl->addWidget(scroll, 1);

        std::function<void()> rebuildRows;
        rebuildRows = [&]() {
            while (QLayoutItem* it = listLay->takeAt(0)) {
                delete it->widget();
                delete it;
            }
            for (int idx = 0; idx < order.size(); ++idx) {
                const QString id = order[idx];
                auto* rf = new QFrame(host);
                rf->setStyleSheet("QFrame{background:rgba(255,255,255,0.05);border:1px solid rgba(255,255,255,0.09);border-radius:8px;}QLabel{background:transparent;border:none;}");
                auto* rl = new QHBoxLayout(rf);
                rl->setContentsMargins(10, 5, 10, 5);
                rl->setSpacing(6);
                auto* lb = new QLabel(labelById.value(id, id), rf);
                lb->setStyleSheet("color:#F3F3F3;font-size:12.5px;");
                auto* upB = new QPushButton("↑", rf);
                auto* dnB = new QPushButton("↓", rf);
                for (auto* b : {upB, dnB}) {
                    b->setFixedSize(26, 24);
                    b->setCursor(Qt::PointingHandCursor);
                    b->setStyleSheet("QPushButton{background:rgba(255,255,255,0.08);color:#EAF4FF;border:1px solid rgba(255,255,255,0.14);border-radius:6px;font-weight:700;}QPushButton:hover{background:rgba(96,205,255,0.28);}");
                }
                upB->setEnabled(idx > 0);
                dnB->setEnabled(idx < order.size() - 1);
                QObject::connect(upB, &QPushButton::clicked, &d, [&, idx](){
                    order.swapItemsAt(idx, idx - 1);
                    rebuildRows();
                });
                QObject::connect(dnB, &QPushButton::clicked, &d, [&, idx](){
                    order.swapItemsAt(idx, idx + 1);
                    rebuildRows();
                });
                auto* sw = new Win11ToggleSwitch(rf);
                sw->setCheckedInstant(!disabledSet.contains(id));
                QObject::connect(sw, &QAbstractButton::toggled, &d, [&, id](bool on){
                    if (on) disabledSet.remove(id);
                    else disabledSet.insert(id);
                });
                rl->addWidget(lb, 1);
                rl->addWidget(upB);
                rl->addWidget(dnB);
                rl->addWidget(sw);
                listLay->addWidget(rf);
            }
            listLay->addStretch();
        };
        rebuildRows();

        auto* btnRow = new QHBoxLayout();
        auto* resetB = new QPushButton("↺ По умолчанию", &d);
        resetB->setStyleSheet("QPushButton{background:rgba(255,255,255,0.08);color:#CFE9FF;border:1px solid rgba(255,255,255,0.18);border-radius:8px;padding:7px 12px;}");
        QObject::connect(resetB, &QPushButton::clicked, &d, [&](){
            order.clear();
            for (const auto& kv : schema) order << kv.first;
            disabledSet.clear();
            rebuildRows();
        });
        auto* okB = new QPushButton("Сохранить", &d);
        okB->setStyleSheet("QPushButton{background:#60CDFF;color:#001F2A;border:none;border-radius:8px;padding:7px 18px;font-weight:700;}");
        QObject::connect(okB, &QPushButton::clicked, &d, [&](){
            auto sNow = StereoAiWidget::loadSettings();
            sNow.contextMenuOrder = order;
            sNow.hiddenContextMenuItems = QStringList(disabledSet.begin(), disabledSet.end());
            StereoAiWidget::instance().applySettings(sNow);
            d.accept();
        });
        btnRow->addWidget(resetB);
        btnRow->addStretch();
        btnRow->addWidget(okB);
        vl->addLayout(btnRow);
        d.exec();
    });
    extrasRow->addWidget(remOpenBtn);
    extrasRow->addSpacing(6);
    extrasRow->addWidget(pomSpin);
    extrasRow->addWidget(pomStartBtn);
    extrasRow->addWidget(quickActsBtn);
    extrasRow->addStretch();

    cl->addLayout(extrasRow);
    cl->addLayout(hkRow);
    cl->addLayout(sizeRow);
    sLayout->addWidget(ctrlCard);

    auto* voiceCard = new QFrame(settingsPage);
    voiceCard->setStyleSheet(cardStyle);
    auto* vl = new QVBoxLayout(voiceCard);
    vl->setContentsMargins(16, 10, 16, 10);
    vl->setSpacing(6);
    auto* vh = new QLabel("ГОЛОСОВОЙ ОТВЕТ: EDGE NEURAL / PIPER / SAPI / СВОЙ ГОЛОС (MIMICVOX)", voiceCard);
    vh->setStyleSheet("color:#60CDFF;font-size:11px;font-weight:700;letter-spacing:1px;");
    vl->addWidget(vh);

    Win11ToggleSwitch* ttsChk = nullptr;
    QFrame* ttsRowFrame = makeWin11SettingRow(voiceCard, "Озвучивать ответы помощника голосом", "Отключите, если нужен только текстовый чат без речи.", cfg.ttsEnabled, &ttsChk);

    auto* engRow = new QHBoxLayout();
    engRow->addWidget(new QLabel("Выбор голоса (все в одном списке):", voiceCard));
    auto* unifiedVoiceCombo = new QComboBox(voiceCard);
    refillUnifiedCombo(unifiedVoiceCombo);
    auto* unifiedRefreshBtn = new QPushButton("↻ Обновить", voiceCard);
    unifiedRefreshBtn->setStyleSheet("QPushButton{background:rgba(255,255,255,0.08);color:#CFE9FF;border:1px solid rgba(96,205,255,0.3);border-radius:7px;padding:4px 10px;font-size:11px;}");
    engRow->addWidget(unifiedVoiceCombo, 1);
    engRow->addWidget(unifiedRefreshBtn);

    connect(unifiedRefreshBtn, &QPushButton::clicked, this, [refillUnifiedCombo, unifiedVoiceCombo, builtinVoiceCombo]() {
        refillUnifiedCombo(unifiedVoiceCombo);
        refillUnifiedCombo(builtinVoiceCombo);
    });
    connect(unifiedVoiceCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [unifiedVoiceCombo, builtinVoiceCombo, refillUnifiedCombo](int idx) {
        if (idx < 0) return;
        const QString uid = unifiedVoiceCombo->itemData(idx).toString();
        if (uid.isEmpty()) return;
        StereoTts::setActiveUnifiedVoice(uid);
        refillUnifiedCombo(builtinVoiceCombo);
    });
    connect(builtinVoiceCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [refillUnifiedCombo, unifiedVoiceCombo](int) {
        refillUnifiedCombo(unifiedVoiceCombo);
    });

    // Скрытые совместимые ссылки для остальной логики ниже
    auto* engCombo = new QComboBox(voiceCard); engCombo->hide();
    auto* edgeVoiceCombo = new QComboBox(voiceCard); edgeVoiceCombo->hide();

    auto* ttsToolsRow = new QHBoxLayout();
    auto* ttsInstallEdgeBtn = new QPushButton("Установить Edge TTS", voiceCard);
    auto* ttsOpenDirBtn = new QPushButton("Папка Piper / TTS", voiceCard);
    auto* ttsPickCloneBtn = new QPushButton("Выбрать образец голоса (.wav)", voiceCard);
    for (auto* b : {ttsInstallEdgeBtn, ttsOpenDirBtn, ttsPickCloneBtn}) {
        b->setStyleSheet("QPushButton{background:rgba(255,255,255,0.08);color:#CFE9FF;border:1px solid rgba(96,205,255,0.3);border-radius:7px;padding:4px 10px;font-size:11px;}");
    }
    ttsToolsRow->addWidget(ttsInstallEdgeBtn);
    ttsToolsRow->addWidget(ttsOpenDirBtn);
    ttsToolsRow->addWidget(ttsPickCloneBtn);
    ttsToolsRow->addStretch();

    auto* cloneRow = new QHBoxLayout();
    cloneRow->addWidget(new QLabel("Mimvox URL:", voiceCard));
    auto* cloneUrlEdit = new QLineEdit(StereoTts::cloneServerUrl(), voiceCard);
    cloneUrlEdit->setPlaceholderText("http://127.0.0.1:8765/v1/audio/speech");
    cloneUrlEdit->setStyleSheet("QLineEdit{background:rgba(255,255,255,0.06);color:#fff;border:1px solid rgba(96,205,255,0.28);border-radius:7px;padding:4px 8px;font-size:11.5px;}");
    auto* cloneVoiceEdit = new QLineEdit(StereoTts::cloneVoiceName(), voiceCard);
    cloneVoiceEdit->setPlaceholderText("Имя голоса (напр. My voice)");
    cloneVoiceEdit->setFixedWidth(160);
    cloneVoiceEdit->setStyleSheet("QLineEdit{background:rgba(255,255,255,0.06);color:#fff;border:1px solid rgba(96,205,255,0.28);border-radius:7px;padding:4px 8px;font-size:11.5px;}");
    auto* mimvoxSiteBtn = new QPushButton("GitHub Mimvox", voiceCard);
    mimvoxSiteBtn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.16);color:#60CDFF;border:1px solid rgba(96,205,255,0.38);border-radius:7px;padding:4px 10px;font-size:11px;font-weight:600;}");
    cloneRow->addWidget(cloneUrlEdit, 1);
    cloneRow->addWidget(cloneVoiceEdit);
    cloneRow->addWidget(mimvoxSiteBtn);

    // Настройки голоса, модели (OmniVoice), скорости (0.8–1.3) и выразительности для Mimvox
    auto* mvCtrlRow = new QHBoxLayout();
    mvCtrlRow->addWidget(new QLabel("Голос Mimvox:", voiceCard));
    auto* mvVoiceCombo = new QComboBox(voiceCard);
    mvVoiceCombo->setMinimumWidth(140);
    auto* mvRefreshBtn = new QPushButton("Обновить", voiceCard);
    mvRefreshBtn->setStyleSheet("QPushButton{background:rgba(255,255,255,0.08);color:#CFE9FF;border:1px solid rgba(96,205,255,0.3);border-radius:7px;padding:4px 10px;font-size:11px;}");
    auto fillMvVoices = [mvVoiceCombo, cloneVoiceEdit]() {
        const auto info = StereoTts::detectMimvox();
        mvVoiceCombo->blockSignals(true);
        mvVoiceCombo->clear();
        if (!info.voices.isEmpty()) mvVoiceCombo->addItems(info.voices);
        else mvVoiceCombo->addItem(StereoTts::cloneVoiceName());
        const QString cur = StereoTts::cloneVoiceName();
        if (mvVoiceCombo->findText(cur) >= 0) mvVoiceCombo->setCurrentText(cur);
        else if (!info.activeVoice.isEmpty() && mvVoiceCombo->findText(info.activeVoice) >= 0) mvVoiceCombo->setCurrentText(info.activeVoice);
        cloneVoiceEdit->setText(mvVoiceCombo->currentText());
        mvVoiceCombo->blockSignals(false);
    };
    fillMvVoices();
    mvCtrlRow->addWidget(mvVoiceCombo, 1);
    mvCtrlRow->addWidget(mvRefreshBtn);
    mvCtrlRow->addSpacing(10);
    mvCtrlRow->addWidget(new QLabel("Модель:", voiceCard));
    auto* mvModelCombo = new QComboBox(voiceCard);
    mvModelCombo->addItems({"omnivoice", "voxcpm", "chatterbox"});
    mvModelCombo->setCurrentText(StereoTts::mimvoxModel());
    mvCtrlRow->addWidget(mvModelCombo);

    auto* mvExprRow = new QHBoxLayout();
    mvExprRow->addWidget(new QLabel("Скорость OmniVoice:", voiceCard));
    auto* mvSpeedSlider = new QSlider(Qt::Horizontal, voiceCard);
    mvSpeedSlider->setRange(80, 130); // 0.80 .. 1.30 (официальный диапазон Mimvox)
    mvSpeedSlider->setValue(int(qRound(StereoTts::mimvoxSpeed() * 100.0)));
    auto* mvSpeedLbl = new QLabel(QString("%1×").arg(StereoTts::mimvoxSpeed(), 0, 'f', 2), voiceCard);
    mvSpeedLbl->setMinimumWidth(42);
    mvExprRow->addWidget(mvSpeedSlider, 1);
    mvExprRow->addWidget(mvSpeedLbl);
    mvExprRow->addSpacing(12);
    mvExprRow->addWidget(new QLabel("Выразительность:", voiceCard));
    auto* mvExprSlider = new QSlider(Qt::Horizontal, voiceCard);
    mvExprSlider->setRange(0, 100);
    mvExprSlider->setValue(int(qRound(StereoTts::mimvoxExpressiveness() * 100.0)));
    auto* mvExprLbl = new QLabel(QString("%1%").arg(mvExprSlider->value()), voiceCard);
    mvExprLbl->setMinimumWidth(38);
    mvExprRow->addWidget(mvExprSlider, 1);
    mvExprRow->addWidget(mvExprLbl);

    connect(mvRefreshBtn, &QPushButton::clicked, this, fillMvVoices);
    connect(mvVoiceCombo, &QComboBox::currentTextChanged, this, [cloneVoiceEdit, engCombo, mvModelsVoiceCombo](const QString& v) {
        if (v.trimmed().isEmpty()) return;
        StereoTts::setCloneVoiceName(v);
        cloneVoiceEdit->setText(v);
        StereoTts::setActiveEngine(3);
        engCombo->setCurrentIndex(3);
        if (mvModelsVoiceCombo && mvModelsVoiceCombo->currentText() != v && mvModelsVoiceCombo->findText(v) >= 0) {
            mvModelsVoiceCombo->blockSignals(true);
            mvModelsVoiceCombo->setCurrentText(v);
            mvModelsVoiceCombo->blockSignals(false);
        }
    });
    if (mvModelsVoiceCombo) {
        connect(mvModelsVoiceCombo, &QComboBox::currentTextChanged, this, [mvVoiceCombo, cloneVoiceEdit, engCombo](const QString& v) {
            if (v.trimmed().isEmpty()) return;
            cloneVoiceEdit->setText(v);
            engCombo->setCurrentIndex(3);
            if (mvVoiceCombo->currentText() != v && mvVoiceCombo->findText(v) >= 0) {
                mvVoiceCombo->blockSignals(true);
                mvVoiceCombo->setCurrentText(v);
                mvVoiceCombo->blockSignals(false);
            }
        });
    }
    connect(mvModelCombo, &QComboBox::currentTextChanged, this, [](const QString& m) { StereoTts::setMimvoxModel(m); });
    connect(mvSpeedSlider, &QSlider::valueChanged, this, [mvSpeedLbl](int val) {
        const double sp = val / 100.0;
        StereoTts::setMimvoxSpeed(sp);
        mvSpeedLbl->setText(QString("%1×").arg(sp, 0, 'f', 2));
    });
    connect(mvExprSlider, &QSlider::valueChanged, this, [mvExprLbl](int val) {
        StereoTts::setMimvoxExpressiveness(val / 100.0);
        mvExprLbl->setText(QString("%1%").arg(val));
    });

    auto* rateRow = new QHBoxLayout();
    rateRow->addWidget(new QLabel("Скорость SAPI/Edge:", voiceCard));
    auto* rateSlider = new QSlider(Qt::Horizontal, voiceCard);
    rateSlider->setRange(-5, 5);
    rateSlider->setValue(cfg.ttsRate);
    auto* ttsTest = new QPushButton("Проверить голос", voiceCard);
    ttsTest->setStyleSheet("QPushButton{background:rgba(96,205,255,0.16);color:#60CDFF;border:1px solid rgba(96,205,255,0.38);border-radius:8px;padding:4px 12px;font-weight:600;}");
    rateRow->addWidget(rateSlider, 1);
    rateRow->addWidget(ttsTest);

    vl->addWidget(ttsRowFrame);
    vl->addLayout(engRow);
    vl->addLayout(ttsToolsRow);
    vl->addLayout(cloneRow);
    vl->addLayout(mvCtrlRow);
    vl->addLayout(mvExprRow);
    vl->addLayout(rateRow);
    sLayout->addWidget(voiceCard);

    connect(engCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [](int idx){ StereoTts::setActiveEngine(idx); });
    connect(edgeVoiceCombo, &QComboBox::currentTextChanged, this, [](const QString& v){ StereoTts::setEdgeVoice(v); });
    connect(cloneUrlEdit, &QLineEdit::editingFinished, this, [cloneUrlEdit]{ StereoTts::setCloneServerUrl(cloneUrlEdit->text()); });
    connect(cloneVoiceEdit, &QLineEdit::editingFinished, this, [cloneVoiceEdit]{ StereoTts::setCloneVoiceName(cloneVoiceEdit->text()); });
    connect(mimvoxSiteBtn, &QPushButton::clicked, this, []{ QDesktopServices::openUrl(QUrl("https://github.com/tarpetos/mimvox")); });
    connect(ttsOpenDirBtn, &QPushButton::clicked, this, []{ QDesktopServices::openUrl(QUrl::fromLocalFile(StereoTts::piperDir())); });
    connect(ttsPickCloneBtn, &QPushButton::clicked, this, [this]{
        QString p = QFileDialog::getOpenFileName(this, "Выберите чистый образец голоса (5–15 сек, WAV)", QString(), "Audio (*.wav)");
        if (!p.isEmpty()) {
            QSettings().setValue("StereoTts/CloneRefWav", p);
            QMessageBox::information(this, "Свой голос", "Образец голоса сохранён:\n" + p + "\n\nДля клонирования запустите локальный XTTS-v2 / OpenVoice / MimicVox-совместимый сервер на указанном URL.");
        }
    });
    connect(ttsInstallEdgeBtn, &QPushButton::clicked, this, [this]{
        if (StereoTts::isEdgeTtsAvailable()) {
            QMessageBox::information(this, "Edge Neural TTS", "edge-tts уже установлен и готов к работе!");
            return;
        }
        QProcess::startDetached("cmd.exe", {"/k", "pip install --upgrade edge-tts && echo. && echo Готово! Закройте окно и нажмите «Проверить голос»."});
    });

    auto* promptCard = new QFrame(settingsPage);
    promptCard->setStyleSheet(cardStyle);
    auto* pl = new QVBoxLayout(promptCard);
    pl->setContentsMargins(16, 10, 16, 10);
    auto* sysPromptEdit = new QLineEdit(cfg.systemPrompt, promptCard);
    sysPromptEdit->setStyleSheet("QLineEdit{background:rgba(255,255,255,0.06);color:#FFFFFF;border:1px solid rgba(96,205,255,0.28);border-radius:8px;padding:6px 10px;}");
    pl->addWidget(new QLabel("Системная инструкция (к ней автоматически добавляются активные скиллы):", promptCard));
    pl->addWidget(sysPromptEdit);
    sLayout->addWidget(promptCard);
    sLayout->addStretch();

    // ─── 6: КАК ПОЛЬЗОВАТЬСЯ ───
    auto* helpPage = new QWidget(pages);
    auto* hL = new QVBoxLayout(helpPage);
    hL->setContentsMargins(0, 0, 0, 0);
    auto* hView = new QTextBrowser(helpPage);
    hView->setStyleSheet("QTextBrowser{background:rgba(255,255,255,0.04);color:#E6F2FF;border:1px solid rgba(96,205,255,0.16);border-radius:12px;padding:16px;font-size:13.5px;}");
    hView->setHtml(
        "<h2 style='color:#60CDFF;margin-top:0;'>Как пользоваться Stereo Agent</h2>"
        "<p><b>1.</b> Нажмите «Плавающий виджет» слева или горячую клавишу <b>Ctrl+Alt+Space</b> (меняется в «Настройки»).</p>"
        "<p><b>2.</b> Перетащите синий 3D-шар на любое окно — агент увидит его и сразу раскроется в чат.</p>"
        "<p><b>3.</b> Нажмите <b>ПКМ по шару</b> — вверх или вниз вылетят полупрозрачные капсулы быстрого запуска программ и ваших команд.</p>"
        "<p><b>4.</b> Во вкладке «Команды» можно привязать любой файл, программу или сайт к короткой команде.</p>"
        "<p><b>5.</b> Во вкладке «Модели» подключите бесплатную локальную модель: Microsoft Phi-3 Mini, Qwen2.5 или Gemma 3.</p>"
        "<p><b>6.</b> Если при запуске музыки подождать 2–3 секунды, из-за виджета плавно выедет 3D-кнопка Пауза / Плей.</p>");
    hL->addWidget(hView, 1);

    auto applyAgentCfg = [trayChk, dropExpandChk, mediaChk, autoHideChk, autoHideSpin, hotCornerChk, hotCornerHoldSpin, chimeChk, hourlyVoiceChk, pomSpin, colorCombo, hotkeyChk, escChk, soundChk, hkCombo, cueCombo, sizeCombo, singleClickCombo, micCombo, ttsChk, rateSlider, sysPromptEdit]() {
        StereoAgentSettings s = StereoAiWidget::loadSettings();
        s.showTrayIcon = trayChk->isChecked();
        s.autoExpandOnDrop = dropExpandChk->isChecked();
        s.mediaButtonEnabled = mediaChk->isChecked();
        s.autoHideEnabled = autoHideChk->isChecked();
        s.autoHideSeconds = autoHideSpin->value();
        s.hotCornerEnabled = hotCornerChk->isChecked();
        s.hotCornerHoldMs = hotCornerHoldSpin->value();
        s.hourlyChimeEnabled = chimeChk->isChecked();
        s.hourlyVoiceTimeEnabled = hourlyVoiceChk->isChecked();
        s.pomodoroMinutes = pomSpin->value();
        s.orbColorTheme = colorCombo->currentIndex();
        s.globalHotkey = hotkeyChk->isChecked();
        s.escCloses = escChk->isChecked();
        s.soundCue = soundChk->isChecked();
        s.hotkeyPreset = hkCombo->currentIndex();
        s.cueStyle = cueCombo->currentIndex();
        s.orbSize = sizeCombo->currentData().toInt();
        s.singleClickAction = singleClickCombo->currentIndex();
        s.micDevice = micCombo->currentData().toString();
        s.ttsEnabled = ttsChk->isChecked();
        s.ttsRate = rateSlider->value();
        s.systemPrompt = sysPromptEdit->text();
        StereoAiWidget::instance().applySettings(s);
    };
    connect(widgetChk, &QAbstractButton::toggled, this, [](bool on){ on ? StereoAiWidget::instance().showWidget() : StereoAiWidget::instance().hide(); });
    for (Win11ToggleSwitch* chk : {trayChk, dropExpandChk, mediaChk, autoHideChk, hotCornerChk, chimeChk, hourlyVoiceChk, hotkeyChk, escChk, soundChk, ttsChk})
        connect(chk, &QAbstractButton::toggled, this, [applyAgentCfg]{ applyAgentCfg(); });
    for (auto* sp : {autoHideSpin, hotCornerHoldSpin, pomSpin})
        connect(sp, qOverload<int>(&QSpinBox::valueChanged), this, [applyAgentCfg]{ applyAgentCfg(); });
    for (auto* cb : {hkCombo, cueCombo, sizeCombo, colorCombo, micCombo, singleClickCombo})
        connect(cb, qOverload<int>(&QComboBox::currentIndexChanged), this, [applyAgentCfg]{ applyAgentCfg(); });
    connect(rateSlider, &QSlider::valueChanged, this, [applyAgentCfg]{ applyAgentCfg(); });
    connect(sysPromptEdit, &QLineEdit::editingFinished, this, [applyAgentCfg]{ applyAgentCfg(); });
    connect(testBeepBtn, &QPushButton::clicked, this, [applyAgentCfg]{ applyAgentCfg(); StereoAiWidget::instance().playCue(true); });
    connect(ttsTest, &QPushButton::clicked, this, [applyAgentCfg]{ applyAgentCfg(); StereoTts::instance().speak("Привет! Я Стерео Агент. Голос настроен и работает."); });

    auto runAiTask = [this, reloadHistory](const QString& labelQ, std::function<QString()> work) {
        if (m_aiBusy) return;
        m_aiBusy = true;
        if (m_aiProgressBar) m_aiProgressBar->setVisible(true);
        std::thread([this, labelQ, work, reloadHistory]() {
            QString result = work();
            QMetaObject::invokeMethod(this, [this, labelQ, result, reloadHistory]() {
                m_aiBusy = false;
                if (m_aiProgressBar) m_aiProgressBar->setVisible(false);
                if (m_aiOutputEdit) m_aiOutputEdit->setPlainText(result);
                if (!labelQ.isEmpty()) { StereoAiWidget::appendHistory(labelQ, result, "StereoTweaker"); reloadHistory(); }
                if (QSettings().value("StereoTts/Enabled", true).toBool()) StereoTts::instance().speak(result.left(320));
            }, Qt::QueuedConnection);
        }).detach();
    };

    connect(detectBtn, &QPushButton::clicked, this, [this]() { refreshAiStatus(); });
    connect(testWidgetBtn, &QPushButton::clicked, this, []() { StereoAiWidget::instance().triggerTest(); });
    connect(saveCfgBtn, &QPushButton::clicked, this, [this]() {
        AiAssistant::setCustomEndpointUrl(m_aiEndpointEdit->text());
        AiAssistant::setCustomModelName(m_aiModelEdit->text());
        refreshAiStatus();
    });
    connect(openAiDirBtn, &QPushButton::clicked, this, [this]() {
        QString dir = AiAssistant::aiStorageDirectory();
        QDir().mkpath(dir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    });
    connect(startLocalBtn, &QPushButton::clicked, this, [this]() {
        QString msg; AiAssistant::startPortableServer(&msg);
        if (m_aiOutputEdit) m_aiOutputEdit->setPlainText(msg);
        QTimer::singleShot(3500, this, [this]() { refreshAiStatus(); });
    });
    connect(stopLocalBtn, &QPushButton::clicked, this, [this]() {
        QString msg; AiAssistant::stopPortableServer(&msg);
        if (m_aiOutputEdit) m_aiOutputEdit->setPlainText(msg);
        QTimer::singleShot(600, this, [this]() { refreshAiStatus(); });
    });
    connect(analyzeBtn, &QPushButton::clicked, this, [this, runAiTask]() {
        runAiTask("Анализ системы и очистки", [this]() {
            auto procs = ProcessManager::sampleProcesses();
            auto cats = m_cleanupCats.isEmpty() ? SystemCleaner::scanCleanupCategories() : m_cleanupCats;
            bool usedLlm = false;
            QString ans = AiAssistant::analyzeSystemSmart(procs, cats, &usedLlm);
            return (usedLlm ? "[Ответ локальной нейросети]\n\n" : "[Мгновенный офлайн-анализ]\n\n") + ans;
        });
    });
    connect(explainProcBtn, &QPushButton::clicked, this, [this, runAiTask]() {
        bool ok = false;
        QString procName = QInputDialog::getText(this, "Объяснить процесс", "Имя процесса:", QLineEdit::Normal, "explorer.exe", &ok);
        if (!ok || procName.trimmed().isEmpty()) return;
        runAiTask("Процесс: " + procName, [procName]() {
            bool usedLlm = false;
            return AiAssistant::explainProcessSmart(procName, &usedLlm);
        });
    });
    connect(translateBtn, &QPushButton::clicked, this, [this, runAiTask]() {
        QString txt = m_aiPromptEdit->text().trimmed();
        if (txt.isEmpty()) {
            bool ok = false;
            txt = QInputDialog::getMultiLineText(this, "Перевести текст (EN → RU)", "Вставьте текст:", QString(), &ok);
            if (!ok || txt.trimmed().isEmpty()) return;
        }
        runAiTask("Перевод: " + txt.left(40), [txt]() {
            bool usedLlm = false;
            return AiAssistant::translateTextToRu(txt, &usedLlm);
        });
    });
    connect(voiceAiBtn, &QAbstractButton::clicked, this, [this]() { if (m_stereoTalkEngine) m_stereoTalkEngine->toggleRecording(true); });
    connect(&StereoAiWidget::instance(), &StereoAiWidget::voiceButtonClicked, this, [this]() {
        if (m_stereoTalkEngine) m_stereoTalkEngine->toggleRecording(true);
    });
    connect(&StereoAiWidget::instance(), &StereoAiWidget::openMainAppRequested, this, [this]() {
        showNormal();
        raise();
        activateWindow();
    });
    if (m_stereoTalkEngine) {
        connect(m_stereoTalkEngine, &StereoTalkEngine::dictationCompleted, this, [this](const QString& finalText, const QString&, const QString&, bool wasTest) {
            if (!wasTest || finalText.trimmed().isEmpty()) return;
            if (StereoAiWidget::instance().isVisible() || (m_stack && m_stack->currentIndex() == 11)) {
                StereoAiWidget::instance().submitExternalPrompt(finalText);
            }
        });
    }
    connect(m_aiGlobalTrCheck, &QCheckBox::toggled, this, [this](bool on) { if (m_selTranslator) m_selTranslator->setEnabled(on); });
    connect(trTestBtn, &QPushButton::clicked, this, [this]() {
        if (m_selTranslator) m_selTranslator->translateTextNow("Hello! Translucent popup test.", QCursor::pos());
    });
    auto sendFreePrompt = [this, activeChatIdPtr, rebuildChatTree, renderActiveChat, reloadHistory]() {
        QString q = m_aiPromptEdit->text().trimmed();
        if (q.isEmpty() || m_aiBusy) return;
        m_aiPromptEdit->clear();

        const QString qLow = q.toLower();
        for (const auto& b : StereoAiWidget::loadBindings()) {
            if (!b.trigger.isEmpty() && qLow.contains(b.trigger.toLower())) {
                if (b.path.startsWith("http://") || b.path.startsWith("https://")) QDesktopServices::openUrl(QUrl(b.path));
                else QDesktopServices::openUrl(QUrl::fromLocalFile(b.path));
                if (m_aiOutputEdit) m_aiOutputEdit->setPlainText("Открываю привязку «" + b.trigger + "»: " + b.path);
                return;
            }
        }

        auto& store = StereoChatStore::instance();
        if (activeChatIdPtr->isEmpty() || !store.findSession(*activeChatIdPtr) || store.isSessionLocked(*activeChatIdPtr)) {
            *activeChatIdPtr = store.createSession();
        }
        const QString sid = *activeChatIdPtr;
        QVector<ChatMessage> historyCopy;
        if (const ChatSession* s = store.findSession(sid)) historyCopy = s->messages;
        store.appendMessage(sid, "user", q);
        rebuildChatTree();
        renderActiveChat();

        m_aiBusy = true;
        if (m_aiProgressBar) m_aiProgressBar->setVisible(true);
        std::thread([this, sid, q, historyCopy, rebuildChatTree, renderActiveChat, reloadHistory]() {
            bool usedLlm = false;
            QString prov;
            QString ans;
            const int activeEng = AntigravityBridge::activeChatEngine();
            if (activeEng == AntigravityBridge::EngineAntigravity) {
                bool agOk = false;
                ans = AntigravityBridge::ask(q, "StereoTweaker Chat", sid, &agOk);
                if (agOk && !ans.isEmpty()) {
                    prov = "Antigravity";
                } else {
                    const QString sys = StereoAiWidget::loadSettings().systemPrompt + StereoAiWidget::activeSkillsPromptSuffix();
                    ans = AiAssistant::askChat(sys, historyCopy, q, &usedLlm, &prov);
                }
            } else if (activeEng == AntigravityBridge::EngineHermes) {
                bool hmOk = false;
                ans = HermesAgentBridge::runTask(q, "StereoTweaker Chat", &hmOk);
                if (hmOk && !ans.isEmpty()) {
                    prov = (HermesAgentBridge::safetyMode() == HermesSafetyMode::Autonomous)
                        ? "Hermes Autonomous" : "Hermes Safe";
                } else {
                    const QString sys = StereoAiWidget::loadSettings().systemPrompt + StereoAiWidget::activeSkillsPromptSuffix();
                    ans = AiAssistant::askChat(sys, historyCopy, q, &usedLlm, &prov);
                }
            } else {
                const QString sys = StereoAiWidget::loadSettings().systemPrompt + StereoAiWidget::activeSkillsPromptSuffix();
                ans = AiAssistant::askChat(sys, historyCopy, q, &usedLlm, &prov);
            }
            if (ans.trimmed().isEmpty()) {
                ans = "Не удалось получить ответ (нет сети и локальная LLM не запущена). Откройте вкладку «Модели».";
            }
            QMetaObject::invokeMethod(this, [this, sid, q, ans, prov, rebuildChatTree, renderActiveChat, reloadHistory]() {
                m_aiBusy = false;
                if (m_aiProgressBar) m_aiProgressBar->setVisible(false);
                StereoChatStore::instance().appendMessage(sid, "assistant", ans, prov);
                StereoAiWidget::appendHistory(q, ans, "StereoTweaker");
                rebuildChatTree();
                renderActiveChat();
                reloadHistory();
                emit StereoAiWidget::instance().chatsChanged();
                if (QSettings().value("StereoTts/Enabled", true).toBool()) StereoTts::instance().speak(ans.left(320));
            }, Qt::QueuedConnection);
        }).detach();
    };
    connect(sendBtn, &QPushButton::clicked, this, sendFreePrompt);
    connect(m_aiPromptEdit, &QLineEdit::returnPressed, this, sendFreePrompt);

    auto wrapInAdaptiveScroll = [&](QWidget* innerPage) -> QScrollArea* {
        auto* sc = new QScrollArea(pages);
        sc->setWidgetResizable(true);
        sc->setFrameShape(QFrame::NoFrame);
        sc->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        sc->setStyleSheet("QScrollArea{background:transparent;border:none;}");
        innerPage->setMinimumWidth(0);
        innerPage->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        sc->setWidget(innerPage);
        return sc;
    };

    pages->addWidget(overviewPage);
    pages->addWidget(historyPage);
    pages->addWidget(cmdsPage);
    pages->addWidget(skillsPage);
    pages->addWidget(wrapInAdaptiveScroll(modelsPage));
    pages->addWidget(wrapInAdaptiveScroll(settingsPage));
    pages->addWidget(helpPage);
    connect(grp, &QButtonGroup::idClicked, pages, &QStackedWidget::setCurrentIndex);

    shellL->addWidget(side);
    shellL->addWidget(pages, 1);
    return shell;
}

void MainWindow::refreshAiStatus() {
    if (!m_aiStatusLbl) return;
    m_aiStatusLbl->setStyleSheet("color: #60CDFF; font-size: 13px; font-weight: 600; border: none; background: transparent;");
    m_aiStatusLbl->setText("Поиск локальных ИИ-серверов...");
    std::thread([this]() {
        AiBackendStatus st = AiAssistant::detectActiveBackend();
        QMetaObject::invokeMethod(this, [this, st]() {
            if (!m_aiStatusLbl) return;
            if (st.available) {
                m_aiStatusLbl->setStyleSheet("color: #6CCB5F; font-size: 13px; font-weight: 600; border: none; background: transparent;");
                m_aiStatusLbl->setText("● Подключено: " + st.labelRu);
            } else {
                m_aiStatusLbl->setStyleSheet("color: #FCE100; font-size: 13px; font-weight: 600; border: none; background: transparent;");
                m_aiStatusLbl->setText("○ " + st.labelRu);
            }
        }, Qt::QueuedConnection);
    }).detach();
}


QWidget* MainWindow::createUpdatesTab() {
    auto* page = new QWidget(this);
    page->setStyleSheet("background: transparent;");
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 4, 0, 0);
    layout->setSpacing(10);

    // Карточка управления автообновлениями Windows 11
    auto* ctrlCard = new QFrame(page);
    ctrlCard->setStyleSheet("QFrame { background-color: rgba(255,255,255,0.05); border: 1px solid rgba(255,255,255,0.10); border-radius: 10px; }");
    auto* cl = new QHBoxLayout(ctrlCard);
    cl->setContentsMargins(14, 10, 14, 10);
    cl->setSpacing(10);

    m_wuStatusLbl = new QLabel("Статус обновлений: проверка...", ctrlCard);
    m_wuStatusLbl->setStyleSheet("color: #60CDFF; font-size: 13px; font-weight: 600; border: none; background: transparent;");

    m_wuToggleBtn = new QPushButton("Отключить обновления", ctrlCard);
    m_wuToggleBtn->setCursor(Qt::PointingHandCursor);
    m_wuToggleBtn->setStyleSheet("QPushButton { background-color: rgba(255,110,125,0.18); color: #FF99A4; border: 1px solid rgba(255,110,125,0.38); border-radius: 6px; padding: 6px 12px; font-size: 12px; font-weight: 600; }");

    auto* pause35Btn = new PillExpandButton(makeFluentGlyphIcon("\uE769", QColor("#FCE100")), "Пауза 35 дн.", QColor("#FCE100"), ctrlCard);
    pause35Btn->setCompactHeight(34);

    auto* resumeBtn = new PillExpandButton(makeFluentGlyphIcon("\uE768", QColor("#6CCB5F")), "Снять паузу", QColor("#6CCB5F"), ctrlCard);
    resumeBtn->setCompactHeight(34);

    auto* openWinWuBtn = new PillExpandButton(makeFluentGlyphIcon("\uE895", QColor("#60CDFF")), "Центр обновления Win 11", QColor("#60CDFF"), ctrlCard);
    openWinWuBtn->setCompactHeight(34);

    cl->addWidget(m_wuStatusLbl, 1);
    cl->addWidget(m_wuToggleBtn);
    cl->addWidget(pause35Btn);
    cl->addWidget(resumeBtn);
    cl->addWidget(openWinWuBtn);
    layout->addWidget(ctrlCard);

    // Действия проверки драйверов, компонентов Windows и приложений winget
    auto* scanRow = new QHBoxLayout();
    auto* checkBtn = new PillExpandButton(makeFluentGlyphIcon("\uE895", QColor("#60CDFF")), "Проверить обновления и драйверы", QColor("#60CDFF"), page);
    checkBtn->setCompactHeight(36);

    auto* upgradeAllBtn = new PillExpandButton(makeFluentGlyphIcon("\uE896", QColor("#6CCB5F")), "Обновить всё автоматически", QColor("#6CCB5F"), page);
    upgradeAllBtn->setCompactHeight(36);

    scanRow->addWidget(checkBtn);
    scanRow->addWidget(upgradeAllBtn);
    scanRow->addStretch();
    layout->addLayout(scanRow);

    m_wuAnimBar = new FluentAnimatedProgressBar(QColor("#60CDFF"), page);
    m_wuAnimBar->setVisible(false);
    layout->addWidget(m_wuAnimBar);

    m_wuProgressBar = new QProgressBar(page);
    m_wuProgressBar->setVisible(false);

    m_wuTable = new QTableWidget(page);
    m_wuTable->setColumnCount(4);
    m_wuTable->setHorizontalHeaderLabels({"Тип", "Название обновления / драйвера / программы", "Версия / Размер", "Прогресс / Статус"});
    m_wuTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_wuTable->horizontalHeader()->setStretchLastSection(true);
    m_wuTable->setColumnWidth(0, 145);
    m_wuTable->setColumnWidth(1, 415);
    m_wuTable->setColumnWidth(2, 165);
    m_wuTable->setColumnWidth(3, 210);
    m_wuTable->verticalHeader()->setVisible(false);
    m_wuTable->verticalHeader()->setDefaultSectionSize(m_compactView ? 26 : 33);
    m_wuTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_wuTable->setSortingEnabled(true);
    m_wuTable->setStyleSheet("QTableWidget { background-color: rgba(255,255,255,0.045); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.12); border-radius: 8px; font-size: 12px; }");
    layout->addWidget(m_wuTable, 1);

    m_wuFeedbackLabel = new QLabel("Нажмите «Проверить обновления», чтобы найти доступные обновления драйверов, компонентов Windows и программ.", page);
    m_wuFeedbackLabel->setStyleSheet("color: rgba(255,255,255,0.75); font-size: 12px;");
    layout->addWidget(m_wuFeedbackLabel);

    connect(m_wuToggleBtn, &QPushButton::clicked, this, [this]() {
        bool nowDisabled = UpdatesManager::areUpdatesDisabled();
        QString msg;
        bool ok = UpdatesManager::setUpdatesDisabled(!nowDisabled, &msg);
        reloadUpdatesStatus();
        m_wuFeedbackLabel->setStyleSheet(ok ? "color: #6CCB5F; font-size: 12px;" : "color: #FF99A4; font-size: 12px;");
        m_wuFeedbackLabel->setText(msg);
    });
    connect(pause35Btn, &QAbstractButton::clicked, this, [this]() {
        QString msg;
        bool ok = UpdatesManager::pauseUpdatesDays(35, &msg);
        m_wuFeedbackLabel->setStyleSheet(ok ? "color: #FCE100; font-size: 12px;" : "color: #FF99A4; font-size: 12px;");
        m_wuFeedbackLabel->setText(msg);
    });
    connect(resumeBtn, &QAbstractButton::clicked, this, [this]() {
        QString msg;
        UpdatesManager::resumeUpdates(&msg);
        reloadUpdatesStatus();
        m_wuFeedbackLabel->setStyleSheet("color: #6CCB5F; font-size: 12px;");
        m_wuFeedbackLabel->setText(msg);
    });
    connect(openWinWuBtn, &QAbstractButton::clicked, this, []() { UpdatesManager::openWindowsUpdateSettings(); });

    connect(checkBtn, &QAbstractButton::clicked, this, [this, checkBtn]() {
        if (m_wuBusy) return;
        m_wuBusy = true;
        checkBtn->setEnabled(false);
        if (m_wuAnimBar) {
            m_wuAnimBar->setAccent(QColor("#60CDFF"));
            m_wuAnimBar->setLabel("Проверка обновлений Windows, драйверов и программ");
            m_wuAnimBar->setValue(6);
            m_wuAnimBar->setVisible(true);
        }
        std::thread([this, checkBtn]() {
            QString note;
            auto found = UpdatesManager::checkAllUpdates([this](int pct, const QString& st) {
                QMetaObject::invokeMethod(this, [this, pct, st]() {
                    if (m_wuAnimBar) { m_wuAnimBar->setValue(pct); m_wuAnimBar->setLabel(st); }
                    m_wuFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 12px;");
                    m_wuFeedbackLabel->setText(st);
                }, Qt::QueuedConnection);
            }, &note);
            QMetaObject::invokeMethod(this, [this, found, checkBtn, note]() {
                m_wuBusy = false;
                checkBtn->setEnabled(true);
                if (m_wuAnimBar) {
                    m_wuAnimBar->setValue(100);
                    QTimer::singleShot(1400, this, [this]() { if (m_wuAnimBar && !m_wuBusy) m_wuAnimBar->setVisible(false); });
                }
                m_wuFoundItems = found;
                m_wuTable->setSortingEnabled(false);
                m_wuTable->setRowCount(found.size());
                for (int i = 0; i < found.size(); ++i) {
                    const auto& it = found[i];
                    auto* kindItem = new NumericSortItem(it.kind);
                    kindItem->setData(Qt::UserRole, i);
                    if (it.selectable) {
                        kindItem->setFlags(kindItem->flags() | Qt::ItemIsUserCheckable);
                        kindItem->setCheckState(Qt::Checked);
                    }
                    if (it.kind.contains("Драйвер")) kindItem->setForeground(QColor("#FCE100"));
                    else if (it.kind == "Компонент Windows") kindItem->setForeground(QColor("#60CDFF"));
                    else kindItem->setForeground(QColor("#6CCB5F"));
                    m_wuTable->setItem(i, 0, kindItem);
                    m_wuTable->setItem(i, 1, new NumericSortItem(it.title));
                    m_wuTable->setItem(i, 2, new NumericSortItem(it.versionInfo));
                    if (it.selectable) {
                        auto* rowBar = new FluentAnimatedProgressBar(it.kind.contains("Драйвер") ? QColor("#FCE100") : QColor("#60CDFF"), m_wuTable);
                        rowBar->setLabel("Готов к установке");
                        rowBar->setValue(0);
                        m_wuTable->setCellWidget(i, 3, rowBar);
                    } else {
                        // Вместо "Только вручную" — сразу кнопки поиска драйвера в интернете (Catalog / Google) и пересканирования PnP
                        auto* actBox = new QWidget(m_wuTable);
                        auto* al = new QHBoxLayout(actBox);
                        al->setContentsMargins(2, 1, 2, 1);
                        al->setSpacing(4);
                        auto* findWebBtn = new QPushButton("🌐 Найти в сети", actBox);
                        findWebBtn->setCursor(Qt::PointingHandCursor);
                        findWebBtn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.20);color:#FFFFFF;border:1px solid rgba(96,205,255,0.45);border-radius:4px;padding:2px 7px;font-size:10.5px;font-weight:600;}QPushButton:hover{background:rgba(96,205,255,0.38);}");
                        QString hwId = it.actionId;
                        QString devTitle = it.title;
                        connect(findWebBtn, &QPushButton::clicked, this, [hwId, devTitle]() {
                            QString q = hwId.contains('\\') ? hwId : (devTitle + " Windows 11 driver");
                            QDesktopServices::openUrl(QUrl("https://www.catalog.update.microsoft.com/Search.aspx?q=" + QUrl::toPercentEncoding(q)));
                            QDesktopServices::openUrl(QUrl("https://www.google.com/search?q=" + QUrl::toPercentEncoding(devTitle + " " + hwId + " driver Windows 11")));
                        });
                        auto* fixBtn = new QPushButton("🔧 Починить", actBox);
                        fixBtn->setCursor(Qt::PointingHandCursor);
                        fixBtn->setToolTip("Пересканировать оборудование и подхватить драйвер Windows (pnputil)");
                        fixBtn->setStyleSheet("QPushButton{background:rgba(108,203,95,0.18);color:#86EFAC;border:1px solid rgba(108,203,95,0.42);border-radius:4px;padding:2px 7px;font-size:10.5px;font-weight:600;}QPushButton:hover{background:rgba(108,203,95,0.34);}");
                        connect(fixBtn, &QPushButton::clicked, this, [this, devTitle]() {
                            QProcess::startDetached("pnputil.exe", {"/scan-devices"});
                            if (m_wuFeedbackLabel) {
                                m_wuFeedbackLabel->setStyleSheet("color:#6CCB5F;font-size:12px;");
                                m_wuFeedbackLabel->setText("🔧 Запущено пересканирование PnP для «" + devTitle + "».");
                            }
                        });
                        al->addWidget(findWebBtn);
                        al->addWidget(fixBtn);
                        m_wuTable->setCellWidget(i, 3, actBox);
                    }
                }
                m_wuTable->setSortingEnabled(true);
                if (found.isEmpty()) {
                    m_wuFeedbackLabel->setStyleSheet(note.isEmpty() ? "color: #6CCB5F; font-size: 12px;" : "color: #FCE100; font-size: 12px;");
                    m_wuFeedbackLabel->setText(note.isEmpty() ? "Обновления не найдены — система и программы актуальны." : note);
                } else {
                    m_wuFeedbackLabel->setStyleSheet("color: #6CCB5F; font-size: 12px;");
                    m_wuFeedbackLabel->setText(QString("Найдено обновлений: %1%2").arg(found.size()).arg(note.isEmpty() ? QString() : ("  •  " + note)));
                }
            }, Qt::QueuedConnection);
        }).detach();
    });

    connect(upgradeAllBtn, &QAbstractButton::clicked, this, [this, upgradeAllBtn]() {
        if (m_wuBusy) return;
        m_wuBusy = true;
        upgradeAllBtn->setEnabled(false);

        // Собираем отмеченные строки из таблицы (или, если таблица пустая — сначала ищем все обновления)
        QVector<AvailableUpdateItem> selectedItems;
        QVector<int> selectedRows;
        for (int r = 0; r < m_wuTable->rowCount(); ++r) {
            auto* kIt = m_wuTable->item(r, 0);
            if (!kIt) continue;
            const int origIdx = kIt->data(Qt::UserRole).toInt();
            if (origIdx < 0 || origIdx >= m_wuFoundItems.size()) continue;
            if (!m_wuFoundItems[origIdx].selectable) continue;
            if (kIt->checkState() == Qt::Checked) {
                selectedItems.append(m_wuFoundItems[origIdx]);
                selectedRows.append(r);
                if (auto* rb = qobject_cast<FluentAnimatedProgressBar*>(m_wuTable->cellWidget(r, 3))) {
                    rb->setValue(2);
                    rb->setLabel("В очереди…");
                }
            }
        }

        if (m_wuAnimBar) {
            m_wuAnimBar->setAccent(QColor("#6CCB5F"));
            m_wuAnimBar->setLabel(selectedItems.isEmpty()
                ? "Поиск и установка обновлений Windows, драйверов и программ…"
                : QString("Установка выбранных обновлений (%1 шт.)…").arg(selectedItems.size()));
            m_wuAnimBar->setValue(5);
            m_wuAnimBar->setVisible(true);
        }
        m_wuFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 12px;");
        m_wuFeedbackLabel->setText("Запуск загрузки и установки обновлений…");

        std::thread([this, upgradeAllBtn, selectedItems, selectedRows]() {
            UpdateInstallReport rep;
            auto overallCb = [this](int pct, const QString& st) {
                QMetaObject::invokeMethod(this, [this, pct, st]() {
                    if (m_wuAnimBar) { m_wuAnimBar->setValue(pct); m_wuAnimBar->setLabel(st); }
                    m_wuFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 12px;");
                    m_wuFeedbackLabel->setText(st);
                }, Qt::QueuedConnection);
            };
            auto itemCb = [this](int row, int pct, const QString& st, bool finished, bool ok) {
                QMetaObject::invokeMethod(this, [this, row, pct, st, finished, ok]() {
                    if (row < 0 || row >= m_wuTable->rowCount()) return;
                    if (auto* rb = qobject_cast<FluentAnimatedProgressBar*>(m_wuTable->cellWidget(row, 3))) {
                        rb->setIndeterminate(false);
                        rb->setValue(pct);
                        rb->setLabel(st);
                        if (finished) {
                            rb->setAccent(ok ? QColor("#6CCB5F") : QColor("#FF6E7D"));
                        }
                    }
                }, Qt::QueuedConnection);
            };

            if (!selectedItems.isEmpty()) {
                rep = UpdatesManager::installItemsWithProgress(selectedItems, selectedRows, itemCb, overallCb);
            } else {
                rep = UpdatesManager::upgradeAllAutomatically(overallCb);
            }

            QMetaObject::invokeMethod(this, [this, upgradeAllBtn, rep]() {
                m_wuBusy = false;
                upgradeAllBtn->setEnabled(true);
                if (m_wuAnimBar) {
                    m_wuAnimBar->setValue(100);
                    m_wuAnimBar->setLabel(rep.success ? "Обновление завершено ✓" : "Завершено с замечаниями");
                }
                m_wuFeedbackLabel->setStyleSheet(rep.success ? "color: #6CCB5F; font-size: 12px;" : "color: #FCE100; font-size: 12px;");
                m_wuFeedbackLabel->setText(rep.summary);

                QMessageBox dlg(this);
                dlg.setWindowTitle("Обновление завершено");
                dlg.setIcon(QMessageBox::Information);
                dlg.setStyleSheet("QMessageBox { background-color: #1B2028; color: #FFFFFF; } QLabel { color: #FFFFFF; font-size: 12.5px; } QPushButton { background-color: #60CDFF; color: #001F2A; border: none; border-radius: 6px; padding: 6px 14px; font-weight: 700; }");
                dlg.setText(QString("<b>Обновление системы, драйверов и программ завершено.</b><br><br>%1%2")
                    .arg(rep.summary,
                         rep.rebootRequired ? "<br><br><b>Требуется перезагрузка Windows</b> для завершения установки." : ""));
                auto* rebootBtn = rep.rebootRequired ? dlg.addButton("Перезагрузить сейчас", QMessageBox::AcceptRole) : nullptr;
                dlg.addButton("Закрыть", QMessageBox::RejectRole);
                dlg.exec();
                if (rebootBtn && dlg.clickedButton() == rebootBtn) {
                    QString err;
                    if (!UpdatesManager::restartWindowsNow(&err)) {
                        QMessageBox::warning(this, "Перезагрузка", err);
                    }
                }
            }, Qt::QueuedConnection);
        }).detach();
    });

    reloadUpdatesStatus();
    return page;
}

void MainWindow::reloadUpdatesStatus() {
    if (!m_wuStatusLbl || !m_wuToggleBtn) return;
    bool disabled = UpdatesManager::areUpdatesDisabled();
    if (disabled) {
        m_wuStatusLbl->setStyleSheet("color: #FCE100; font-size: 13px; font-weight: 600; border: none; background: transparent;");
        m_wuStatusLbl->setText("● Автообновления Windows: ОТКЛЮЧЕНЫ");
        m_wuToggleBtn->setText("Включить обновления");
        m_wuToggleBtn->setStyleSheet("QPushButton { background-color: rgba(108,203,95,0.18); color: #6CCB5F; border: 1px solid rgba(108,203,95,0.40); border-radius: 6px; padding: 6px 12px; font-size: 12px; font-weight: 600; }");
    } else {
        m_wuStatusLbl->setStyleSheet("color: #6CCB5F; font-size: 13px; font-weight: 600; border: none; background: transparent;");
        m_wuStatusLbl->setText("● Автообновления Windows: ВКЛЮЧЕНЫ");
        m_wuToggleBtn->setText("Отключить обновления");
        m_wuToggleBtn->setStyleSheet("QPushButton { background-color: rgba(255,110,125,0.18); color: #FF99A4; border: 1px solid rgba(255,110,125,0.38); border-radius: 6px; padding: 6px 12px; font-size: 12px; font-weight: 600; }");
    }
}

void MainWindow::updateRecommendedInstallBtn() {
    if (!m_recSoftInstallBtn) return;
    int cnt = m_recSoftCheckedIds.size();
    m_recSoftInstallBtn->setText(QString("Установить отмеченные (%1)").arg(cnt));
}

void MainWindow::openRecommendedAdminDialog() {
    // Проверка или первичная установка пароля администратора
    if (!RecommendedSoftware::hasAdminPassword()) {
        bool ok1 = false;
        QString p1 = QInputDialog::getText(
            this, "Первичная настройка админки",
            "Задайте пароль / PIN владельца для управления каталогом «Рекомендуемый софт».\n"
            "Добавлять, редактировать и удалять программы можно будет только с этим паролем:",
            QLineEdit::Password, "", &ok1);
        if (!ok1 || p1.trimmed().isEmpty()) return;
        bool ok2 = false;
        QString p2 = QInputDialog::getText(
            this, "Подтверждение пароля админки",
            "Повторите пароль / PIN владельца:",
            QLineEdit::Password, "", &ok2);
        if (!ok2 || p1 != p2) {
            QMessageBox::warning(this, "Админка", "Пароли не совпадают.");
            return;
        }
        RecommendedSoftware::setAdminPassword(p1);
    } else {
        bool ok = false;
        QString pwd = QInputDialog::getText(
            this, "Вход в админку каталога",
            "Введите пароль / PIN администратора:",
            QLineEdit::Password, "", &ok);
        if (!ok) return;
        if (!RecommendedSoftware::verifyAdminPassword(pwd)) {
            QMessageBox::warning(this, "Доступ запрещён", "Неверный пароль администратора.");
            return;
        }
    }

    QDialog dlg(this);
    dlg.setWindowTitle("Админка каталога «Рекомендуемый софт» — StereoTipLab");
    dlg.resize(920, 620);
    dlg.setStyleSheet(
        "QDialog { background-color: #141923; color: #FFFFFF; }"
        "QLabel { color: #FFFFFF; font-size: 12px; }"
        "QLineEdit, QComboBox, QTextEdit { background-color: rgba(255,255,255,0.07); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.16); border-radius: 6px; padding: 5px 8px; font-size: 12px; }"
        "QTableWidget { background-color: rgba(255,255,255,0.04); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.12); border-radius: 8px; font-size: 11.5px; }"
        "QTableWidget::item:selected { background-color: rgba(96,205,255,0.22); }"
        "QPushButton { background-color: rgba(255,255,255,0.08); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.16); border-radius: 7px; padding: 6px 12px; font-size: 11.5px; font-weight: 600; }"
        "QPushButton:hover { background-color: rgba(255,255,255,0.14); }"
    );

    auto* root = new QVBoxLayout(&dlg);
    root->setSpacing(10);

    // Верхняя строка: URL удалённого фида promos.json + экспорт/импорт + пароль
    auto* topBar = new QHBoxLayout();
    auto* feedUrlEdit = new QLineEdit(RecommendedSoftware::remoteFeedUrl(), &dlg);
    feedUrlEdit->setPlaceholderText("HTTPS URL вашего promos.json (GitHub Raw / Cloudflare / VPS)...");
    auto* saveFeedBtn = new QPushButton("Сохранить URL фида", &dlg);
    saveFeedBtn->setStyleSheet("QPushButton { background-color: rgba(180,160,255,0.18); color: #B4A0FF; border: 1px solid rgba(180,160,255,0.40); border-radius: 7px; padding: 6px 10px; font-weight: 600; }");
    auto* exportJsonBtn = new QPushButton("Экспорт promos.json", &dlg);
    exportJsonBtn->setStyleSheet("QPushButton { background-color: #6CCB5F; color: #002107; border: none; border-radius: 7px; padding: 6px 12px; font-weight: 700; }");
    auto* importJsonBtn = new QPushButton("Импорт JSON", &dlg);
    auto* webAdminBtn = new QPushButton("Веб-админка", &dlg);
    auto* changePinBtn = new QPushButton("Сменить пароль", &dlg);
    topBar->addWidget(new QLabel("URL фида:", &dlg));
    topBar->addWidget(feedUrlEdit, 1);
    topBar->addWidget(saveFeedBtn);
    topBar->addWidget(exportJsonBtn);
    topBar->addWidget(importJsonBtn);
    topBar->addWidget(webAdminBtn);
    topBar->addWidget(changePinBtn);
    root->addLayout(topBar);

    auto* donateAdminRow = new QHBoxLayout();
    auto* donateUrlEdit = new QLineEdit(WindhawkBridge::donateUrl(), &dlg);
    donateUrlEdit->setPlaceholderText("https://pay.cloudtips.ru/p/4d5ce92c");
    auto* saveDonateBtn = new QPushButton("Сохранить ссылку «Купить нам кофе»", &dlg);
    saveDonateBtn->setStyleSheet("QPushButton { background-color: rgba(252,225,0,0.16); color: #FCE100; border: 1px solid rgba(252,225,0,0.42); border-radius: 7px; padding: 6px 10px; font-weight: 600; }");
    donateAdminRow->addWidget(new QLabel("Ссылка доната:", &dlg));
    donateAdminRow->addWidget(donateUrlEdit, 1);
    donateAdminRow->addWidget(saveDonateBtn);
    root->addLayout(donateAdminRow);
    connect(saveDonateBtn, &QPushButton::clicked, &dlg, [&]() {
        if (!donateUrlEdit->text().trimmed().isEmpty()) {
            WindhawkBridge::setDonateUrl(donateUrlEdit->text().trimmed());
            QMessageBox::information(&dlg, "Админка", "Ссылка кнопки «Купить нам кофе» обновлена.");
        }
    });

    auto* logUrlRow = new QHBoxLayout();
    auto* logUrlEdit = new QLineEdit(AppLogger::sendUrl(), &dlg);
    logUrlEdit->setPlaceholderText("https://t.me/ваш_канал");
    auto* saveLogUrlBtn = new QPushButton("Сохранить ссылку для логов", &dlg);
    logUrlRow->addWidget(new QLabel("Ссылка для логов:", &dlg));
    logUrlRow->addWidget(logUrlEdit, 1);
    logUrlRow->addWidget(saveLogUrlBtn);
    root->addLayout(logUrlRow);
    connect(saveLogUrlBtn, &QPushButton::clicked, &dlg, [&]() {
        AppLogger::setSendUrl(logUrlEdit->text());
        QMessageBox::information(&dlg, "Админка", "Ссылка для отправки логов сохранена.");
    });

    auto* partnerApiRow = new QHBoxLayout();
    auto* partnerApiEdit = new QLineEdit(AiAssistant::partnerApiRefUrl(), &dlg);
    partnerApiEdit->setPlaceholderText("https://aimlapi.com/?via=ваш_код (или VseGPT / GPTunneL / Novita AI)");
    auto* savePartnerApiBtn = new QPushButton("Сохранить партнёрку API", &dlg);
    partnerApiRow->addWidget(new QLabel("Партнёрская ссылка API:", &dlg));
    partnerApiRow->addWidget(partnerApiEdit, 1);
    partnerApiRow->addWidget(savePartnerApiBtn);
    root->addLayout(partnerApiRow);
    connect(savePartnerApiBtn, &QPushButton::clicked, &dlg, [&]() {
        AiAssistant::setPartnerApiRefUrl(partnerApiEdit->text());
        QMessageBox::information(&dlg, "Админка", "Партнёрская ссылка API сохранена. Кнопка «Получить API-ключ / Тарифы» в Stereo Agent будет вести на неё.");
    });

    // Периодическая плашка с предложениями (вылетает даже если Stereo Agent отключён)
    auto* promoCfg = new StereoPromoToastSettings(StereoAiWidget::loadPromoToastSettings());
    auto* promoCard = new QFrame(&dlg);
    promoCard->setStyleSheet("QFrame{background:rgba(96,205,255,0.06);border:1px solid rgba(96,205,255,0.24);border-radius:9px;}QLabel{border:none;background:transparent;}");
    auto* promoL = new QVBoxLayout(promoCard);
    promoL->setContentsMargins(10, 8, 10, 8);
    promoL->setSpacing(6);
    auto* promoTop = new QHBoxLayout();
    auto* promoChk = new QCheckBox("Периодическая плашка с предложениями (работает даже при отключённом Stereo Agent)", promoCard);
    promoChk->setChecked(promoCfg->enabled);
    promoChk->setStyleSheet("color:#9FD8FF;font-weight:700;font-size:11.5px;");
    auto* promoIntSpin = new QSpinBox(promoCard);
    promoIntSpin->setRange(10, 36000);
    promoIntSpin->setValue(promoCfg->intervalSeconds);
    promoIntSpin->setPrefix("Каждые ");
    promoIntSpin->setSuffix(" сек");
    auto* promoDurSpin = new QSpinBox(promoCard);
    promoDurSpin->setRange(3, 120);
    promoDurSpin->setValue(promoCfg->durationSeconds);
    promoDurSpin->setPrefix("Показ ");
    promoDurSpin->setSuffix(" сек");
    promoTop->addWidget(promoChk, 1);
    promoTop->addWidget(promoIntSpin);
    promoTop->addWidget(promoDurSpin);
    promoL->addLayout(promoTop);

    auto* promoUrlRow = new QHBoxLayout();
    auto* promoBtnTextEdit = new QLineEdit(promoCfg->buttonText, promoCard);
    promoBtnTextEdit->setPlaceholderText("Текст кнопки (напр. Подробнее ↗)");
    promoBtnTextEdit->setFixedWidth(185);
    auto* promoUrlEdit = new QLineEdit(promoCfg->clickUrl, promoCard);
    promoUrlEdit->setPlaceholderText("Ссылка кнопки / клика (https://...)");
    auto* promoSaveBtn = new QPushButton("Сохранить плашку", promoCard);
    promoSaveBtn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.20);color:#60CDFF;border:1px solid rgba(96,205,255,0.42);border-radius:6px;padding:5px 12px;font-weight:700;}");
    auto* promoTestBtn = new QPushButton("Показать сейчас", promoCard);
    promoUrlRow->addWidget(promoBtnTextEdit);
    promoUrlRow->addWidget(promoUrlEdit, 1);
    promoUrlRow->addWidget(promoTestBtn);
    promoUrlRow->addWidget(promoSaveBtn);
    promoL->addLayout(promoUrlRow);

    auto* promoImgRow = new QHBoxLayout();
    auto* promoImgEdit = new QLineEdit(promoCfg->imagePath, promoCard);
    promoImgEdit->setPlaceholderText("Картинка плашки: путь к файлу (.png/.jpg/.webp) или URL https://...");
    auto* promoImgBrowseBtn = new QPushButton("🖼 Выбрать картинку…", promoCard);
    promoImgBrowseBtn->setStyleSheet("QPushButton{background:rgba(255,255,255,0.08);color:#E2E8F0;border:1px solid rgba(96,205,255,0.32);border-radius:6px;padding:5px 10px;font-size:11.5px;}");
    connect(promoImgBrowseBtn, &QPushButton::clicked, &dlg, [promoImgEdit, &dlg]() {
        const QString f = QFileDialog::getOpenFileName(&dlg, "Выберите картинку для уведомления", QString(), "Images (*.png *.jpg *.jpeg *.webp *.bmp)");
        if (!f.isEmpty()) promoImgEdit->setText(f);
    });
    promoImgRow->addWidget(promoImgEdit, 1);
    promoImgRow->addWidget(promoImgBrowseBtn);
    promoL->addLayout(promoImgRow);

    auto* promoMsgsEdit = new QTextEdit(promoCard);
    promoMsgsEdit->setMaximumHeight(68);
    promoMsgsEdit->setPlainText(promoCfg->messages.join("\n"));
    promoMsgsEdit->setPlaceholderText("Тексты предложений — по одному на строку...");
    promoL->addWidget(promoMsgsEdit);
    root->addWidget(promoCard);

    auto savePromoFn = [&]() {
        StereoPromoToastSettings p;
        p.enabled = promoChk->isChecked();
        p.intervalSeconds = promoIntSpin->value();
        p.durationSeconds = promoDurSpin->value();
        p.clickUrl = promoUrlEdit->text().trimmed();
        p.buttonText = promoBtnTextEdit->text().trimmed();
        p.imagePath = promoImgEdit->text().trimmed();
        for (const QString& ln : promoMsgsEdit->toPlainText().split('\n')) {
            if (!ln.trimmed().isEmpty()) p.messages << ln.trimmed();
        }
        StereoAiWidget::savePromoToastSettings(p);
        StereoAiWidget::instance().reloadPromoToastSettings();
    };
    connect(promoSaveBtn, &QPushButton::clicked, &dlg, [&]() {
        savePromoFn();
        QMessageBox::information(&dlg, "Админка", "Настройки периодической плашки сохранены.");
    });
    connect(promoTestBtn, &QPushButton::clicked, &dlg, [&]() {
        savePromoFn();
        StereoAiWidget::instance().showPromoToastNow();
    });
    connect(&dlg, &QDialog::finished, &dlg, [promoCfg]() { delete promoCfg; });

    // Таблица всех программ (включая скрытые/удалённые)
    auto* tbl = new QTableWidget(&dlg);
    tbl->setColumnCount(5);
    tbl->setHorizontalHeaderLabels({"ID", "Название", "Категория", "Winget ID / Ссылка", "Статус"});
    tbl->horizontalHeader()->setStretchLastSection(true);
    tbl->setColumnWidth(0, 130);
    tbl->setColumnWidth(1, 210);
    tbl->setColumnWidth(2, 145);
    tbl->setColumnWidth(3, 250);
    tbl->verticalHeader()->setVisible(false);
    tbl->setSelectionBehavior(QAbstractItemView::SelectRows);
    tbl->setEditTriggers(QAbstractItemView::NoEditTriggers);
    root->addWidget(tbl, 1);

    // Кнопки управления записями
    auto* actRow = new QHBoxLayout();
    auto* addModAdminBtn = new QPushButton("➕ Добавить мод + анонс", &dlg);
    addModAdminBtn->setStyleSheet("QPushButton { background-color: rgba(180,160,255,0.20); color: #D5C8FF; border: 1px solid rgba(180,160,255,0.45); border-radius: 7px; padding: 7px 14px; font-weight: 700; }");
    connect(addModAdminBtn, &QPushButton::clicked, &dlg, [this]() {
        openAddCustomModDialog();
        StereoAiWidget::instance().showNotification("🆕 НОВЫЙ МОД", "В каталог Stereo Mod добавлен новый мод! Проверьте раздел «Моды».", 10);
    });
    auto* addBtn = new QPushButton("➕ Добавить программу", &dlg);
    addBtn->setStyleSheet("QPushButton { background-color: #60CDFF; color: #001F2A; border: none; border-radius: 7px; padding: 7px 14px; font-weight: 700; }");
    auto* editBtn = new QPushButton("✏ Редактировать", &dlg);
    auto* delBtn = new QPushButton("🗑 Удалить / Скрыть", &dlg);
    delBtn->setStyleSheet("QPushButton { background-color: rgba(255,110,125,0.18); color: #FF99A4; border: 1px solid rgba(255,110,125,0.40); border-radius: 7px; padding: 7px 12px; font-weight: 600; }");
    auto* restoreBtn = new QPushButton("↺ Восстановить скрытую", &dlg);
    auto* resetAllBtn = new QPushButton("Сбросить правки", &dlg);
    auto* closeBtn = new QPushButton("Закрыть", &dlg);
    actRow->addWidget(addModAdminBtn);
    actRow->addWidget(addBtn);
    actRow->addWidget(editBtn);
    actRow->addWidget(delBtn);
    actRow->addWidget(restoreBtn);
    actRow->addStretch();
    actRow->addWidget(resetAllBtn);
    actRow->addWidget(closeBtn);
    root->addLayout(actRow);

    auto* statusLbl = new QLabel("Изменения сразу применяются локально. Нажмите «Экспорт promos.json» и загрузите файл на ваш сервер/GitHub, чтобы все пользователи получили обновлённый список.", &dlg);
    statusLbl->setStyleSheet("color: rgba(255,255,255,0.68); font-size: 11.5px;");
    statusLbl->setWordWrap(true);
    root->addWidget(statusLbl);

    QVector<RecommendedAppItem> adminList;
    auto refreshAdminTable = [&]() {
        adminList = RecommendedSoftware::adminAllItems();
        tbl->setRowCount(0);
        for (int i = 0; i < adminList.size(); ++i) {
            const auto& it = adminList[i];
            int r = tbl->rowCount();
            tbl->insertRow(r);
            auto* idIt = new QTableWidgetItem(it.id);
            idIt->setData(Qt::UserRole, i);
            auto* titleIt = new QTableWidgetItem(RecommendedSoftware::makeAppIcon(it, 24), it.title);
            auto* catIt = new QTableWidgetItem(it.category);
            QString src = !it.wingetId.isEmpty() ? ("winget: " + it.wingetId) : RecommendedSoftware::effectiveUrl(it);
            auto* srcIt = new QTableWidgetItem(src);
            QString stText = it.isDeleted ? "Удалена / скрыта" : (it.isPartner ? "Партнёр / Промо" : "Активна");
            auto* stIt = new QTableWidgetItem(stText);
            stIt->setForeground(it.isDeleted ? QColor("#FF99A4") : (it.isPartner ? QColor("#FCE100") : QColor("#6CCB5F")));
            tbl->setItem(r, 0, idIt);
            tbl->setItem(r, 1, titleIt);
            tbl->setItem(r, 2, catIt);
            tbl->setItem(r, 3, srcIt);
            tbl->setItem(r, 4, stIt);
        }
        reloadRecommendedSoftTable();
    };

    auto openItemEditor = [&](const RecommendedAppItem* existing) {
        QDialog ed(&dlg);
        ed.setWindowTitle(existing ? ("Редактировать: " + existing->title) : "Добавить программу в каталог");
        ed.setMinimumWidth(520);
        ed.setStyleSheet(dlg.styleSheet());
        auto* form = new QFormLayout(&ed);

        auto* idEd = new QLineEdit(existing ? existing->id : "", &ed);
        idEd->setPlaceholderText("латиницей, например: my_app_1");
        if (existing) idEd->setReadOnly(true);
        auto* titleEd = new QLineEdit(existing ? existing->title : "", &ed);
        auto* catCb = new QComboBox(&ed);
        QStringList cats = RecommendedSoftware::categories();
        cats.removeFirst(); // убираем "Все категории"
        catCb->addItems(cats);
        if (existing) {
            int ci = catCb->findText(existing->category);
            if (ci >= 0) catCb->setCurrentIndex(ci);
        }
        auto* wingetEd = new QLineEdit(existing ? existing->wingetId : "", &ed);
        wingetEd->setPlaceholderText("например: Valve.Steam (пусто — если прямая ссылка или сайт)");
        auto* urlEd = new QLineEdit(existing ? RecommendedSoftware::effectiveUrl(*existing) : "", &ed);
        urlEd->setPlaceholderText("https://... (сайт, партнёрка или прямая ссылка на .exe / .msi)");
        auto* descEd = new QLineEdit(existing ? existing->description : "", &ed);
        auto* eridEd = new QLineEdit(existing ? RecommendedSoftware::partnerErid(existing->id) : "", &ed);
        eridEd->setPlaceholderText("Токен erid (38-ФЗ РФ), если реклама");
        auto* advEd = new QLineEdit(existing ? existing->advertiser : "", &ed);
        advEd->setPlaceholderText("Рекламодатель (опционально)");
        auto* partnerChk = new QCheckBox("Партнёрская / рекламная карточка", &ed);
        partnerChk->setChecked(existing ? existing->isPartner : false);

        form->addRow("ID (уникальный):", idEd);
        form->addRow("Название:", titleEd);
        form->addRow("Категория:", catCb);
        form->addRow("Winget ID:", wingetEd);
        form->addRow("URL сайта / .exe:", urlEd);
        form->addRow("Описание:", descEd);
        form->addRow("Маркировка erid:", eridEd);
        form->addRow("Рекламодатель:", advEd);
        form->addRow("", partnerChk);

        auto* saveBtn = new QPushButton("Сохранить", &ed);
        saveBtn->setStyleSheet("QPushButton { background-color: #6CCB5F; color: #002107; border: none; border-radius: 7px; padding: 7px 18px; font-weight: 700; }");
        form->addRow(saveBtn);
        connect(saveBtn, &QPushButton::clicked, &ed, &QDialog::accept);

        if (ed.exec() == QDialog::Accepted) {
            RecommendedAppItem item;
            item.id = idEd->text().trimmed();
            if (item.id.isEmpty()) {
                item.id = "custom_" + QString::number(QDateTime::currentSecsSinceEpoch());
            }
            item.title = titleEd->text().trimmed();
            if (item.title.isEmpty()) {
                QMessageBox::warning(&dlg, "Админка", "Введите название программы.");
                return;
            }
            item.category = catCb->currentText();
            item.wingetId = wingetEd->text().trimmed();
            item.defaultUrl = urlEd->text().trimmed();
            item.description = descEd->text().trimmed();
            item.erid = eridEd->text().trimmed();
            item.advertiser = advEd->text().trimmed();
            item.isPartner = partnerChk->isChecked();
            item.isCommercial = item.isPartner;
            item.isDeleted = false;

            RecommendedSoftware::upsertAdminItem(item);
            RecommendedSoftware::setCustomPartnerUrl(item.id, item.defaultUrl, item.erid);
            statusLbl->setText("Сохранена карточка «" + item.title + "».");
            refreshAdminTable();
        }
    };

    connect(saveFeedBtn, &QPushButton::clicked, &dlg, [&]() {
        RecommendedSoftware::setRemoteFeedUrl(feedUrlEdit->text());
        if (m_recSoftFeedHint) {
            QString u = RecommendedSoftware::remoteFeedUrl();
            m_recSoftFeedHint->setText(u.isEmpty()
                ? "Удалённый фид promos.json: не задан (работает локальный список)"
                : QString("Фид: %1  •  Нажмите «Обновить с сервера»").arg(u));
        }
        statusLbl->setText("URL удалённого фида сохранён.");
    });
    connect(exportJsonBtn, &QPushButton::clicked, &dlg, [&]() {
        QString savePath = QFileDialog::getSaveFileName(&dlg, "Сохранить promos.json для сервера", "promos.json", "JSON (*.json)");
        if (savePath.isEmpty()) return;
        QFile f(savePath);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            f.write(RecommendedSoftware::exportPromosJson(true));
            f.close();
            statusLbl->setText("Экспортирован promos.json: " + savePath + " — загрузите его на сервер/GitHub.");
        }
    });
    connect(importJsonBtn, &QPushButton::clicked, &dlg, [&]() {
        QString openPath = QFileDialog::getOpenFileName(&dlg, "Импортировать promos.json", "", "JSON (*.json)");
        if (openPath.isEmpty()) return;
        QFile f(openPath);
        if (f.open(QIODevice::ReadOnly)) {
            QString msg;
            RecommendedSoftware::importPromosJson(f.readAll(), &msg);
            f.close();
            statusLbl->setText(msg);
            refreshAdminTable();
        }
    });
    connect(webAdminBtn, &QPushButton::clicked, &dlg, [&]() {
        QString htmlPath = QCoreApplication::applicationDirPath() + "/admin/index.html";
        if (!QFileInfo::exists(htmlPath)) htmlPath = "e:/StereoTweakerWIN11/admin/index.html";
        if (QFileInfo::exists(htmlPath)) QDesktopServices::openUrl(QUrl::fromLocalFile(htmlPath));
        else statusLbl->setText("Файл admin/index.html не найден.");
    });
    connect(changePinBtn, &QPushButton::clicked, &dlg, [&]() {
        bool ok = false;
        QString np = QInputDialog::getText(&dlg, "Новый пароль админки", "Введите новый пароль / PIN:", QLineEdit::Password, "", &ok);
        if (ok && !np.trimmed().isEmpty()) {
            RecommendedSoftware::setAdminPassword(np);
            statusLbl->setText("Пароль администратора обновлён.");
        }
    });
    connect(addBtn, &QPushButton::clicked, &dlg, [&]() { openItemEditor(nullptr); });
    connect(editBtn, &QPushButton::clicked, &dlg, [&]() {
        int r = tbl->currentRow();
        if (r < 0) return;
        int idx = tbl->item(r, 0)->data(Qt::UserRole).toInt();
        if (idx >= 0 && idx < adminList.size()) openItemEditor(&adminList[idx]);
    });
    connect(delBtn, &QPushButton::clicked, &dlg, [&]() {
        int r = tbl->currentRow();
        if (r < 0) return;
        int idx = tbl->item(r, 0)->data(Qt::UserRole).toInt();
        if (idx >= 0 && idx < adminList.size()) {
            RecommendedSoftware::deleteOrHideAdminItem(adminList[idx].id);
            statusLbl->setText("Удалена/скрыта программа «" + adminList[idx].title + "».");
            refreshAdminTable();
        }
    });
    connect(restoreBtn, &QPushButton::clicked, &dlg, [&]() {
        int r = tbl->currentRow();
        if (r < 0) return;
        int idx = tbl->item(r, 0)->data(Qt::UserRole).toInt();
        if (idx >= 0 && idx < adminList.size()) {
            RecommendedSoftware::restoreAdminItem(adminList[idx].id);
            statusLbl->setText("Восстановлена программа «" + adminList[idx].title + "».");
            refreshAdminTable();
        }
    });
    connect(resetAllBtn, &QPushButton::clicked, &dlg, [&]() {
        if (QMessageBox::question(&dlg, "Сброс админки", "Вернуть весь каталог к исходному списку?") == QMessageBox::Yes) {
            RecommendedSoftware::resetAllAdminOverrides();
            statusLbl->setText("Все локальные правки админки сброшены.");
            refreshAdminTable();
        }
    });
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);

    refreshAdminTable();
    dlg.exec();
}

QWidget* MainWindow::createRecommendedSoftTab() {
    auto* page = new QWidget(this);
    page->setStyleSheet("background: transparent;");
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 4, 0, 0);
    layout->setSpacing(10);

    auto* filterRow = new QHBoxLayout();
    filterRow->setSpacing(8);

    m_recSoftCatCombo = new QComboBox(page);
    m_recSoftCatCombo->addItems(RecommendedSoftware::categories());
    m_recSoftCatCombo->setStyleSheet("QComboBox { background-color: rgba(255,255,255,0.08); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.16); border-radius: 6px; padding: 5px 10px; font-size: 12px; }");

    m_recSoftSearchEdit = new QLineEdit(page);
    m_recSoftSearchEdit->setPlaceholderText("Поиск по названию или описанию...");
    m_recSoftSearchEdit->setClearButtonEnabled(true);
    m_recSoftSearchEdit->setStyleSheet("QLineEdit { background-color: rgba(255,255,255,0.06); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.14); border-radius: 6px; padding: 5px 10px; font-size: 12px; }");

    auto* presetRoleCombo = new QComboBox(page);
    presetRoleCombo->addItems({
        "Набор автоустановки…",
        "⚡ Базовый для Win 11",
        "🎮 Геймер",
        "🎨 Художник / 3D",
        "🎬 Монтажёр",
        "💻 Разработчик",
        "🤖 ИИ и нейросети",
        "☁ Офис и облака"
    });
    presetRoleCombo->setStyleSheet("QComboBox { background-color: rgba(96,205,255,0.14); color: #FFFFFF; border: 1px solid rgba(96,205,255,0.36); border-radius: 6px; padding: 5px 8px; font-size: 11px; }");

    m_recSoftInstallBtn = new PillExpandButton(makeFluentGlyphIcon("\uE896", QColor("#6CCB5F")), "Установить отмеченные (0)", QColor("#6CCB5F"), page);
    m_recSoftInstallBtn->setToolTip("Поочерёдно загружает и запускает установщики всех отмеченных программ с прогрессом");

    auto* openSiteBtn = new PillExpandButton(makeFluentGlyphIcon("\uE774", QColor("#60CDFF")), "Сайт / ссылка", QColor("#60CDFF"), page);
    auto* syncFeedBtn = new PillExpandButton(makeFluentGlyphIcon("\uE72C", QColor("#60CDFF")), "Обновить с сервера", QColor("#60CDFF"), page);
    syncFeedBtn->setToolTip("Загрузить актуальный список рекомендуемых программ с сервера админки");

    auto* adminBtn = new PillExpandButton(makeFluentGlyphIcon("\uE72E", QColor("#FCE100")), "Админка", QColor("#FCE100"), page);
    adminBtn->setToolTip("Закрытая админка владельца: добавление, редактирование, удаление программ и экспорт promos.json");

    filterRow->addWidget(m_recSoftCatCombo);
    filterRow->addWidget(presetRoleCombo);
    filterRow->addWidget(m_recSoftSearchEdit, 1);
    filterRow->addWidget(m_recSoftInstallBtn);
    filterRow->addWidget(openSiteBtn);
    filterRow->addWidget(syncFeedBtn);
    filterRow->addWidget(adminBtn);
    layout->addLayout(filterRow);

    // Вторая строка: переключатель видов иконок (Плитки / Сетка / Список / Таблица) + быстрые отметки + статус фида
    auto* subRow = new QHBoxLayout();
    subRow->setSpacing(6);

    const char* viewTitles[4] = {"Плитки", "Сетка", "Список", "Таблица"};
    const char* viewGlyphs[4] = {"\uF0E2", "\uE80A", "\uE8FD", "\uE71D"};
    auto updateViewBtnStyles = [this]() {
        for (int i = 0; i < 4; ++i) {
            if (!m_recSoftViewBtns[i]) continue;
            bool active = (m_recSoftViewMode == i);
            m_recSoftViewBtns[i]->setStyleSheet(active
                ? "QPushButton { background-color: rgba(96,205,255,0.24); color: #FFFFFF; border: 1px solid rgba(96,205,255,0.65); border-radius: 7px; padding: 4px 10px; font-size: 11px; font-weight: 700; }"
                : "QPushButton { background-color: rgba(255,255,255,0.06); color: rgba(255,255,255,0.78); border: 1px solid rgba(255,255,255,0.12); border-radius: 7px; padding: 4px 10px; font-size: 11px; }");
        }
    };
    for (int i = 0; i < 4; ++i) {
        auto* vb = new QPushButton(viewTitles[i], page);
        vb->setIcon(makeFluentGlyphIcon(QString::fromUtf8(viewGlyphs[i]), QColor("#60CDFF")));
        vb->setCursor(Qt::PointingHandCursor);
        connect(vb, &QPushButton::clicked, this, [this, i, updateViewBtnStyles]() {
            m_recSoftViewMode = i;
            updateViewBtnStyles();
            reloadRecommendedSoftTable();
        });
        m_recSoftViewBtns[i] = vb;
        subRow->addWidget(vb);
    }
    updateViewBtnStyles();

    auto* selFreeBtn = new QPushButton("Отметить бесплатные", page);
    selFreeBtn->setCursor(Qt::PointingHandCursor);
    selFreeBtn->setStyleSheet("QPushButton { background-color: rgba(255,255,255,0.07); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.14); border-radius: 7px; padding: 4px 9px; font-size: 11px; }");

    auto* clearChkBtn = new QPushButton("Снять все", page);
    clearChkBtn->setCursor(Qt::PointingHandCursor);
    clearChkBtn->setStyleSheet("QPushButton { background-color: rgba(255,255,255,0.05); color: rgba(255,255,255,0.78); border: 1px solid rgba(255,255,255,0.12); border-radius: 7px; padding: 4px 9px; font-size: 11px; }");

    m_recSoftFeedHint = new QLabel(
        RecommendedSoftware::remoteFeedUrl().isEmpty()
            ? "Каталог: локальный (настраивается в «Админка»)"
            : QString("Сервер: %1 • %2").arg(RecommendedSoftware::remoteFeedUrl(),
                RecommendedSoftware::lastSyncInfo().isEmpty() ? "не синхронизировано" : RecommendedSoftware::lastSyncInfo()),
        page);
    m_recSoftFeedHint->setStyleSheet("color: rgba(255,255,255,0.62); font-size: 11px;");

    subRow->addSpacing(8);
    subRow->addWidget(selFreeBtn);
    subRow->addWidget(clearChkBtn);
    subRow->addSpacing(8);
    subRow->addWidget(m_recSoftFeedHint, 1);
    layout->addLayout(subRow);

    // Анимированная шкала прогресса установки / синхронизации
    m_recSoftProgressBar = new FluentAnimatedProgressBar(QColor("#6CCB5F"), page);
    m_recSoftProgressBar->setFixedHeight(22);
    m_recSoftProgressBar->setVisible(false);
    layout->addWidget(m_recSoftProgressBar);

    // Стек видов: 0 = Карточки/Сетка/Список (QScrollArea), 1 = Таблица
    m_recSoftViewStack = new QStackedWidget(page);

    m_recSoftCardsScroll = new QScrollArea(m_recSoftViewStack);
    m_recSoftCardsScroll->setWidgetResizable(true);
    m_recSoftCardsScroll->setFrameShape(QFrame::NoFrame);
    m_recSoftCardsScroll->setStyleSheet("QScrollArea { background: transparent; border: none; }");
    m_recSoftCardsContainer = new QWidget(m_recSoftCardsScroll);
    m_recSoftCardsContainer->setStyleSheet("background: transparent;");
    m_recSoftCardsScroll->setWidget(m_recSoftCardsContainer);
    m_recSoftViewStack->addWidget(m_recSoftCardsScroll);

    m_recSoftTable = new QTableWidget(m_recSoftViewStack);
    m_recSoftTable->setColumnCount(4);
    m_recSoftTable->setHorizontalHeaderLabels({"Программа / Сервис", "Категория", "Тип", "Описание"});
    m_recSoftTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_recSoftTable->horizontalHeader()->setStretchLastSection(true);
    m_recSoftTable->setColumnWidth(0, 250);
    m_recSoftTable->setColumnWidth(1, 145);
    m_recSoftTable->setColumnWidth(2, 135);
    m_recSoftTable->setColumnWidth(3, 420);
    m_recSoftTable->verticalHeader()->setVisible(false);
    m_recSoftTable->verticalHeader()->setDefaultSectionSize(38);
    m_recSoftTable->setIconSize(QSize(28, 28));
    m_recSoftTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_recSoftTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_recSoftTable->setSortingEnabled(true);
    m_recSoftTable->setStyleSheet("QTableWidget { background-color: rgba(255,255,255,0.045); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.12); border-radius: 8px; font-size: 12px; } QTableWidget::item:selected { background-color: rgba(96,205,255,0.22); }");
    m_recSoftViewStack->addWidget(m_recSoftTable);

    layout->addWidget(m_recSoftViewStack, 1);

    m_recSoftFeedbackLabel = new QLabel("Отметьте нужные программы галочками и нажмите «Установить отмеченные» — установщики загрузятся и запустятся по очереди с отображением прогресса.", page);
    m_recSoftFeedbackLabel->setStyleSheet("color: rgba(255,255,255,0.75); font-size: 12px;");
    layout->addWidget(m_recSoftFeedbackLabel);

    auto findItemById = [this](const QString& id) -> int {
        for (int i = 0; i < m_recSoftItems.size(); ++i) {
            if (m_recSoftItems[i].id == id) return i;
        }
        return -1;
    };

    connect(adminBtn, &QAbstractButton::clicked, this, [this]() { openRecommendedAdminDialog(); });

    connect(syncFeedBtn, &QAbstractButton::clicked, this, [this, syncFeedBtn]() {
        if (m_recSoftBusy) return;
        m_recSoftBusy = true;
        syncFeedBtn->setEnabled(false);
        m_recSoftProgressBar->setAccent(QColor("#60CDFF"));
        m_recSoftProgressBar->setValue(35);
        m_recSoftProgressBar->setLabel("Синхронизация каталога с сервером…");
        m_recSoftProgressBar->setVisible(true);
        m_recSoftFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 12px;");
        m_recSoftFeedbackLabel->setText("Загрузка актуального списка программ с сервера...");
        std::thread([this, syncFeedBtn]() {
            QString msg;
            bool ok = RecommendedSoftware::syncRemotePromos(&msg);
            QMetaObject::invokeMethod(this, [this, syncFeedBtn, ok, msg]() {
                m_recSoftBusy = false;
                syncFeedBtn->setEnabled(true);
                m_recSoftProgressBar->setValue(100);
                m_recSoftProgressBar->setVisible(false);
                m_recSoftFeedbackLabel->setStyleSheet(ok ? "color: #6CCB5F; font-size: 12px;" : "color: #FCE100; font-size: 12px;");
                m_recSoftFeedbackLabel->setText(msg);
                if (ok && m_recSoftFeedHint) {
                    m_recSoftFeedHint->setText(QString("Сервер: %1 • %2")
                        .arg(RecommendedSoftware::remoteFeedUrl(), RecommendedSoftware::lastSyncInfo()));
                }
                reloadRecommendedSoftTable();
            }, Qt::QueuedConnection);
        }).detach();
    });

    connect(m_recSoftCatCombo, &QComboBox::currentIndexChanged, this, [this]() { reloadRecommendedSoftTable(); });
    connect(m_recSoftSearchEdit, &QLineEdit::textChanged, this, [this]() { reloadRecommendedSoftTable(); });

    connect(openSiteBtn, &QAbstractButton::clicked, this, [this, findItemById]() {
        int idx = findItemById(m_recSoftSelectedId);
        if (idx < 0 && m_recSoftTable && m_recSoftTable->currentRow() >= 0) {
            if (auto* it = m_recSoftTable->item(m_recSoftTable->currentRow(), 0)) idx = it->data(Qt::UserRole).toInt();
        }
        if (idx < 0 || idx >= m_recSoftItems.size()) return;
        QString url = RecommendedSoftware::effectiveUrl(m_recSoftItems[idx]);
        if (!url.isEmpty()) {
            QDesktopServices::openUrl(QUrl(url));
            m_recSoftFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 12px;");
            m_recSoftFeedbackLabel->setText("Открыто: " + url);
        }
    });

    connect(m_recSoftInstallBtn, &QAbstractButton::clicked, this, [this, findItemById]() {
        if (m_recSoftBusy) return;
        QVector<RecommendedAppItem> batch;
        for (const auto& item : m_recSoftItems) {
            if (m_recSoftCheckedIds.contains(item.id)) batch.append(item);
        }
        if (batch.isEmpty()) {
            int idx = findItemById(m_recSoftSelectedId);
            if (idx >= 0 && idx < m_recSoftItems.size()) batch.append(m_recSoftItems[idx]);
        }
        if (batch.isEmpty()) {
            m_recSoftFeedbackLabel->setStyleSheet("color: #FCE100; font-size: 12px;");
            m_recSoftFeedbackLabel->setText("Отметьте галочками программы для установки.");
            return;
        }

        m_recSoftBusy = true;
        m_recSoftInstallBtn->setEnabled(false);
        m_recSoftProgressBar->setAccent(QColor("#6CCB5F"));
        m_recSoftProgressBar->setValue(5);
        m_recSoftProgressBar->setLabel(QString("Подготовка автоустановки (%1 программ)…").arg(batch.size()));
        m_recSoftProgressBar->setVisible(true);
        m_recSoftFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 12px;");
        m_recSoftFeedbackLabel->setText(QString("Поочерёдная установка: %1 программ(ы)…").arg(batch.size()));

        std::thread([this, batch]() {
            int okCnt = 0, failCnt = 0, openedSites = 0;
            QStringList errs;
            for (int i = 0; i < batch.size(); ++i) {
                const auto& item = batch[i];
                const int pct = qBound(5, (i * 100) / qMax(1, static_cast<int>(batch.size())), 95);
                QMetaObject::invokeMethod(this, [this, i, pct, item, batch]() {
                    m_recSoftProgressBar->setValue(pct);
                    m_recSoftProgressBar->setLabel(QString("Установка %1 из %2: «%3»").arg(i + 1).arg(batch.size()).arg(item.title));
                    m_recSoftFeedbackLabel->setText(QString("Загрузка и запуск установщика (%1/%2): «%3»...").arg(i + 1).arg(batch.size()).arg(item.title));
                }, Qt::QueuedConnection);

                const QString effUrl = RecommendedSoftware::effectiveUrl(item);
                const bool directExe = effUrl.endsWith(".exe", Qt::CaseInsensitive)
                                    || effUrl.endsWith(".msi", Qt::CaseInsensitive)
                                    || effUrl.contains(".exe?", Qt::CaseInsensitive)
                                    || effUrl.contains(".msi?", Qt::CaseInsensitive);
                QString out;
                if (directExe) {
                    if (RecommendedSoftware::downloadAndLaunchInstaller(item, &out)) ++okCnt;
                    else { ++failCnt; errs << item.title; }
                } else if (!item.wingetId.isEmpty()) {
                    // Интерактивный режим: загружается и выскакивает родной установщик программы по очереди!
                    if (RecommendedSoftware::installViaWinget(item, &out, true)) ++okCnt;
                    else { ++failCnt; errs << item.title; }
                } else {
                    QMetaObject::invokeMethod(this, [effUrl]() {
                        if (!effUrl.isEmpty()) QDesktopServices::openUrl(QUrl(effUrl));
                    }, Qt::QueuedConnection);
                    ++openedSites;
                }
            }
            QMetaObject::invokeMethod(this, [this, okCnt, failCnt, openedSites, errs]() {
                m_recSoftBusy = false;
                m_recSoftInstallBtn->setEnabled(true);
                m_recSoftProgressBar->setValue(100);
                m_recSoftProgressBar->setLabel("Установка завершена");
                QTimer::singleShot(1400, this, [this]() {
                    if (m_recSoftProgressBar && !m_recSoftBusy) m_recSoftProgressBar->setVisible(false);
                });
                QStringList parts;
                if (okCnt > 0) parts << QString("Установлено: %1").arg(okCnt);
                if (openedSites > 0) parts << QString("Открыто сайтов: %1").arg(openedSites);
                if (failCnt > 0) parts << QString("Ошибок: %1 (%2)").arg(failCnt).arg(errs.join(", "));
                m_recSoftFeedbackLabel->setStyleSheet(failCnt == 0 ? "color: #6CCB5F; font-size: 12px;" : "color: #FCE100; font-size: 12px;");
                m_recSoftFeedbackLabel->setText(parts.isEmpty() ? "Готово." : parts.join("  •  "));
            }, Qt::QueuedConnection);
        }).detach();
    });

    connect(m_recSoftTable, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item) {
        if (!item || item->column() != 0) return;
        int idx = item->data(Qt::UserRole).toInt();
        if (idx >= 0 && idx < m_recSoftItems.size()) {
            if (item->checkState() == Qt::Checked) m_recSoftCheckedIds.insert(m_recSoftItems[idx].id);
            else m_recSoftCheckedIds.remove(m_recSoftItems[idx].id);
            updateRecommendedInstallBtn();
        }
    });
    connect(m_recSoftTable, &QTableWidget::currentCellChanged, this, [this](int r, int, int, int) {
        if (r < 0 || !m_recSoftTable) return;
        if (auto* it = m_recSoftTable->item(r, 0)) {
            int idx = it->data(Qt::UserRole).toInt();
            if (idx >= 0 && idx < m_recSoftItems.size()) m_recSoftSelectedId = m_recSoftItems[idx].id;
        }
    });

    connect(selFreeBtn, &QPushButton::clicked, this, [this]() {
        for (const auto& it : m_recSoftItems) {
            if (!it.wingetId.isEmpty()) m_recSoftCheckedIds.insert(it.id);
        }
        reloadRecommendedSoftTable();
    });
    connect(clearChkBtn, &QPushButton::clicked, this, [this]() {
        m_recSoftCheckedIds.clear();
        reloadRecommendedSoftTable();
    });

    connect(presetRoleCombo, &QComboBox::currentIndexChanged, this, [this, presetRoleCombo](int roleIdx) {
        if (roleIdx <= 0) return;
        QStringList ids;
        switch (roleIdx) {
            case 1: ids = {"windhawk", "chrome", "caramba_classic", "7zip", "telegram", "yandex_disk", "google_drive"}; break;
            case 2: ids = {"steam", "discord", "hwinfo", "afterburner", "obs", "windhawk"}; break;
            case 3: ids = {"krita", "blender", "gimp", "inkscape", "pureref", "comfyui"}; break;
            case 4: ids = {"capcut", "davinci", "handbrake", "audacity", "vlc", "ffmpeg"}; break;
            case 5: ids = {"vscode", "git", "notepadpp", "python", "everything"}; break;
            case 6: ids = {"lmstudio", "ollama", "comfyui", "python"}; break;
            case 7: ids = {"chrome", "yandex_disk", "google_drive", "libreoffice", "caramba_classic", "sharex"}; break;
            default: break;
        }
        m_recSoftCatCombo->setCurrentIndex(0);
        m_recSoftCheckedIds.clear();
        for (const QString& id : ids) m_recSoftCheckedIds.insert(id);
        reloadRecommendedSoftTable();
        m_recSoftFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 12px;");
        m_recSoftFeedbackLabel->setText("Отмечен набор «" + presetRoleCombo->currentText() + "». Нажмите «Установить отмеченные» для автоустановки.");
        presetRoleCombo->blockSignals(true);
        presetRoleCombo->setCurrentIndex(0);
        presetRoleCombo->blockSignals(false);
    });

    reloadRecommendedSoftTable();
    return page;
}

void MainWindow::reloadRecommendedSoftTable() {
    if (!m_recSoftTable || !m_recSoftViewStack) return;
    m_recSoftItems = RecommendedSoftware::catalog();
    QString cat = m_recSoftCatCombo ? m_recSoftCatCombo->currentText() : "Все категории";
    QString q = m_recSoftSearchEdit ? m_recSoftSearchEdit->text().trimmed() : QString();

    QVector<int> visibleIdx;
    for (int i = 0; i < m_recSoftItems.size(); ++i) {
        const auto& it = m_recSoftItems[i];
        if (!cat.isEmpty() && cat != "Все категории" && it.category != cat) continue;
        if (!q.isEmpty() && !it.title.contains(q, Qt::CaseInsensitive) && !it.description.contains(q, Qt::CaseInsensitive)) continue;
        visibleIdx.append(i);
    }

    // Фоновая загрузка реальных иконок с сайтов производителей (кэшируются на диске)
    if (!m_recSoftIconsFetching && !m_recSoftItems.isEmpty()) {
        QVector<RecommendedAppItem> missing;
        for (const auto& it : m_recSoftItems) {
            if (RecommendedSoftware::loadCachedSitePixmap(it, 32).isNull()) missing.append(it);
        }
        if (!missing.isEmpty()) {
            m_recSoftIconsFetching = true;
            std::thread([this, missing]() {
                int loaded = 0;
                for (const auto& it : missing) {
                    if (RecommendedSoftware::fetchSiteIconToCache(it)) ++loaded;
                }
                QMetaObject::invokeMethod(this, [this, loaded]() {
                    m_recSoftIconsFetching = false;
                    if (loaded > 0) reloadRecommendedSoftTable();
                }, Qt::QueuedConnection);
            }).detach();
        }
    }

    updateRecommendedInstallBtn();

    if (m_recSoftViewMode == 3) {
        // Классическая таблица с крупными иконками 28x28
        m_recSoftViewStack->setCurrentIndex(1);
        m_recSoftTable->blockSignals(true);
        m_recSoftTable->setSortingEnabled(false);
        m_recSoftTable->setRowCount(0);
        for (int idx : visibleIdx) {
            const auto& it = m_recSoftItems[idx];
            int row = m_recSoftTable->rowCount();
            m_recSoftTable->insertRow(row);
            auto* nameItem = new NumericSortItem(RecommendedSoftware::makeAppIcon(it, 28), it.title);
            nameItem->setData(Qt::UserRole, idx);
            nameItem->setFlags(nameItem->flags() | Qt::ItemIsUserCheckable);
            nameItem->setCheckState(m_recSoftCheckedIds.contains(it.id) ? Qt::Checked : Qt::Unchecked);

            QString erid = RecommendedSoftware::partnerErid(it.id);
            QString typeText = it.isPartner
                ? (erid.isEmpty() ? (it.isRemote ? "Промо (онлайн)" : "Партнёр / Лицензия") : "Реклама • erid")
                : (it.wingetId.isEmpty() ? "Веб / Установщик" : "Бесплатно (авто)");
            auto* typeItem = new NumericSortItem(typeText);
            if (!erid.isEmpty() || !it.advertiser.isEmpty()) {
                typeItem->setToolTip(QString("erid: %1\nРекламодатель: %2").arg(erid.isEmpty() ? "—" : erid, it.advertiser.isEmpty() ? "—" : it.advertiser));
            }
            typeItem->setForeground(it.isPartner ? (it.isRemote ? QColor("#B4A0FF") : QColor("#FCE100")) : QColor("#6CCB5F"));

            m_recSoftTable->setItem(row, 0, nameItem);
            m_recSoftTable->setItem(row, 1, new NumericSortItem(it.category));
            m_recSoftTable->setItem(row, 2, typeItem);
            m_recSoftTable->setItem(row, 3, new NumericSortItem(it.description));
        }
        m_recSoftTable->setSortingEnabled(true);
        m_recSoftTable->blockSignals(false);
        return;
    }

    // Виды: 0 = Плитки (Apple-карточки, иконка 56px), 1 = Сетка (Launchpad, иконка 64px), 2 = Список (строки, иконка 38px)
    m_recSoftViewStack->setCurrentIndex(0);
    auto* newContainer = new QWidget(m_recSoftCardsScroll);
    newContainer->setStyleSheet("background: transparent;");

    if (m_recSoftViewMode == 0 || m_recSoftViewMode == 1) {
        auto* grid = new QGridLayout(newContainer);
        grid->setContentsMargins(4, 4, 8, 12);
        grid->setSpacing(10);
        const int cols = (m_recSoftViewMode == 0) ? 3 : 5;
        const int iconSz = (m_recSoftViewMode == 0) ? 56 : 64;

        for (int k = 0; k < visibleIdx.size(); ++k) {
            const auto& it = m_recSoftItems[visibleIdx[k]];
            const bool checked = m_recSoftCheckedIds.contains(it.id);

            auto* card = new QFrame(newContainer);
            card->setCursor(Qt::PointingHandCursor);
            card->setStyleSheet(checked
                ? "QFrame { background-color: rgba(108,203,95,0.13); border: 1px solid rgba(108,203,95,0.55); border-radius: 14px; }"
                  "QFrame:hover { background-color: rgba(108,203,95,0.18); }"
                : "QFrame { background-color: rgba(255,255,255,0.05); border: 1px solid rgba(255,255,255,0.11); border-radius: 14px; }"
                  "QFrame:hover { background-color: rgba(255,255,255,0.09); border-color: rgba(96,205,255,0.42); }");

            if (m_recSoftViewMode == 0) {
                // Плитка Apple-стиль
                auto* cl = new QVBoxLayout(card);
                cl->setContentsMargins(12, 12, 12, 10);
                cl->setSpacing(8);

                auto* top = new QHBoxLayout();
                top->setSpacing(10);
                auto* ico = new QLabel(card);
                ico->setPixmap(RecommendedSoftware::makeAppPixmap(it, iconSz));
                ico->setFixedSize(iconSz, iconSz);
                ico->setStyleSheet("background: transparent; border: none;");

                auto* meta = new QVBoxLayout();
                meta->setSpacing(2);
                auto* titleLbl = new QLabel(it.title, card);
                titleLbl->setWordWrap(true);
                titleLbl->setStyleSheet("color: #FFFFFF; font-size: 13px; font-weight: 700; background: transparent; border: none;");
                auto* badgeLbl = new QLabel(it.category + (it.isPartner ? " • Партнёр" : (it.wingetId.isEmpty() ? " • Сайт" : " • Авто")), card);
                badgeLbl->setStyleSheet(QString("color: %1; font-size: 10.5px; font-weight: 600; background: transparent; border: none;")
                    .arg(it.isPartner ? "#FCE100" : "#60CDFF"));
                meta->addWidget(titleLbl);
                meta->addWidget(badgeLbl);

                auto* chk = new QCheckBox(card);
                chk->setChecked(checked);
                chk->setStyleSheet("QCheckBox { background: transparent; border: none; }");
                connect(chk, &QCheckBox::toggled, this, [this, id = it.id, card](bool on) {
                    if (on) m_recSoftCheckedIds.insert(id);
                    else m_recSoftCheckedIds.remove(id);
                    m_recSoftSelectedId = id;
                    card->setStyleSheet(on
                        ? "QFrame { background-color: rgba(108,203,95,0.13); border: 1px solid rgba(108,203,95,0.55); border-radius: 14px; }"
                        : "QFrame { background-color: rgba(255,255,255,0.05); border: 1px solid rgba(255,255,255,0.11); border-radius: 14px; }");
                    updateRecommendedInstallBtn();
                });

                top->addWidget(ico);
                top->addLayout(meta, 1);
                top->addWidget(chk, 0, Qt::AlignTop);
                cl->addLayout(top);

                auto* descLbl = new QLabel(it.description, card);
                descLbl->setWordWrap(true);
                descLbl->setStyleSheet("color: rgba(255,255,255,0.72); font-size: 11px; background: transparent; border: none;");
                cl->addWidget(descLbl, 1);

                auto* foot = new QHBoxLayout();
                auto* openBtn = new QPushButton("Сайт", card);
                openBtn->setCursor(Qt::PointingHandCursor);
                openBtn->setStyleSheet("QPushButton { background: rgba(96,205,255,0.14); color: #60CDFF; border: 1px solid rgba(96,205,255,0.32); border-radius: 6px; padding: 3px 9px; font-size: 10.5px; font-weight: 600; }");
                connect(openBtn, &QPushButton::clicked, this, [it]() {
                    QString u = RecommendedSoftware::effectiveUrl(it);
                    if (!u.isEmpty()) QDesktopServices::openUrl(QUrl(u));
                });
                foot->addStretch();
                foot->addWidget(openBtn);
                cl->addLayout(foot);
            } else {
                // Сетка Launchpad с крупными иконками 64px
                auto* cl = new QVBoxLayout(card);
                cl->setContentsMargins(10, 10, 10, 10);
                cl->setSpacing(6);

                auto* chkRow = new QHBoxLayout();
                chkRow->addStretch();
                auto* chk = new QCheckBox(card);
                chk->setChecked(checked);
                chk->setStyleSheet("QCheckBox { background: transparent; border: none; }");
                connect(chk, &QCheckBox::toggled, this, [this, id = it.id, card](bool on) {
                    if (on) m_recSoftCheckedIds.insert(id);
                    else m_recSoftCheckedIds.remove(id);
                    m_recSoftSelectedId = id;
                    card->setStyleSheet(on
                        ? "QFrame { background-color: rgba(108,203,95,0.13); border: 1px solid rgba(108,203,95,0.55); border-radius: 14px; }"
                        : "QFrame { background-color: rgba(255,255,255,0.05); border: 1px solid rgba(255,255,255,0.11); border-radius: 14px; }");
                    updateRecommendedInstallBtn();
                });
                chkRow->addWidget(chk);
                cl->addLayout(chkRow);

                auto* ico = new QLabel(card);
                ico->setAlignment(Qt::AlignCenter);
                ico->setPixmap(RecommendedSoftware::makeAppPixmap(it, iconSz));
                ico->setStyleSheet("background: transparent; border: none;");
                cl->addWidget(ico);

                auto* titleLbl = new QLabel(it.title, card);
                titleLbl->setAlignment(Qt::AlignCenter);
                titleLbl->setWordWrap(true);
                titleLbl->setStyleSheet("color: #FFFFFF; font-size: 11.5px; font-weight: 700; background: transparent; border: none;");
                cl->addWidget(titleLbl);

                auto* catLbl = new QLabel(it.category, card);
                catLbl->setAlignment(Qt::AlignCenter);
                catLbl->setStyleSheet(QString("color: %1; font-size: 10px; background: transparent; border: none;")
                    .arg(it.isPartner ? "#FCE100" : "rgba(255,255,255,0.58)"));
                cl->addWidget(catLbl);
                card->setToolTip(it.description);
            }

            grid->addWidget(card, k / cols, k % cols);
        }
        grid->setRowStretch((visibleIdx.size() / cols) + 1, 1);
    } else {
        // Компактный список с иконками 38px
        auto* vl = new QVBoxLayout(newContainer);
        vl->setContentsMargins(4, 4, 8, 12);
        vl->setSpacing(6);
        for (int idx : visibleIdx) {
            const auto& it = m_recSoftItems[idx];
            const bool checked = m_recSoftCheckedIds.contains(it.id);
            auto* rowF = new QFrame(newContainer);
            rowF->setStyleSheet(checked
                ? "QFrame { background-color: rgba(108,203,95,0.12); border: 1px solid rgba(108,203,95,0.48); border-radius: 10px; }"
                : "QFrame { background-color: rgba(255,255,255,0.045); border: 1px solid rgba(255,255,255,0.10); border-radius: 10px; }");
            auto* hl = new QHBoxLayout(rowF);
            hl->setContentsMargins(10, 7, 10, 7);
            hl->setSpacing(10);

            auto* chk = new QCheckBox(rowF);
            chk->setChecked(checked);
            chk->setStyleSheet("QCheckBox { background: transparent; border: none; }");
            connect(chk, &QCheckBox::toggled, this, [this, id = it.id, rowF](bool on) {
                if (on) m_recSoftCheckedIds.insert(id);
                else m_recSoftCheckedIds.remove(id);
                m_recSoftSelectedId = id;
                rowF->setStyleSheet(on
                    ? "QFrame { background-color: rgba(108,203,95,0.12); border: 1px solid rgba(108,203,95,0.48); border-radius: 10px; }"
                    : "QFrame { background-color: rgba(255,255,255,0.045); border: 1px solid rgba(255,255,255,0.10); border-radius: 10px; }");
                updateRecommendedInstallBtn();
            });

            auto* ico = new QLabel(rowF);
            ico->setPixmap(RecommendedSoftware::makeAppPixmap(it, 38));
            ico->setFixedSize(38, 38);
            ico->setStyleSheet("background: transparent; border: none;");

            auto* txt = new QVBoxLayout();
            txt->setSpacing(1);
            auto* tLbl = new QLabel(it.title + "   •   " + it.category, rowF);
            tLbl->setStyleSheet("color: #FFFFFF; font-size: 12.5px; font-weight: 700; background: transparent; border: none;");
            auto* dLbl = new QLabel(it.description, rowF);
            dLbl->setStyleSheet("color: rgba(255,255,255,0.68); font-size: 11px; background: transparent; border: none;");
            txt->addWidget(tLbl);
            txt->addWidget(dLbl);

            hl->addWidget(chk);
            hl->addWidget(ico);
            hl->addLayout(txt, 1);
            vl->addWidget(rowF);
        }
        vl->addStretch();
    }

    m_recSoftCardsContainer = newContainer;
    m_recSoftCardsScroll->setWidget(newContainer);
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (m_stereoTalkEngine && m_stereoTalkEngine->settings().minimizeToTrayOnClose &&
        QSystemTrayIcon::isSystemTrayAvailable() && isVisible()) {
        hide();
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
}

QWidget* MainWindow::createQuickLookTab() {
    auto* page = new QWidget(this);
    page->setStyleSheet("background: transparent;");
    auto* root = new QVBoxLayout(page);
    root->setContentsMargins(0, 4, 0, 0);
    root->setSpacing(10);

    auto* titleLbl = new QLabel("Stereo Quick Look", page);
    titleLbl->setStyleSheet("color:#FFFFFF;font-size:19px;font-weight:600;");
    auto* subLbl = new QLabel("Мгновенный предпросмотр файлов в стиле Windows 11 от летающего помощника на базе FFmpeg / FFprobe: фото, видео с перемоткой, аудио с волной, архивы и текст.", page);
    subLbl->setWordWrap(true);
    subLbl->setStyleSheet("color:rgba(255,255,255,0.68);font-size:12px;");
    root->addWidget(titleLbl);
    root->addWidget(subLbl);

    auto* scroll = new QScrollArea(page);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setStyleSheet("QScrollArea{background:transparent;border:none;}");
    auto* host = new QWidget(scroll);
    host->setStyleSheet("background:transparent;");
    auto* lay = new QVBoxLayout(host);
    lay->setContentsMargins(0, 0, 8, 12);
    lay->setSpacing(10);

    auto makeWin11Card = [&](const QString& hdr) -> QPair<QFrame*, QVBoxLayout*> {
        auto* c = new QFrame(host);
        c->setObjectName("Win11SectionCard");
        c->setStyleSheet(Win11Ui::sectionCardStyle());
        auto* cl = new QVBoxLayout(c);
        cl->setContentsMargins(16, 13, 16, 13);
        cl->setSpacing(9);
        auto* hl = new QLabel(hdr, c);
        hl->setStyleSheet("color:#FFFFFF;font-size:14px;font-weight:600;border:none;background:transparent;");
        cl->addWidget(hl);
        lay->addWidget(c);
        return {c, cl};
    };

    StereoQuickLookSettings s = StereoQuickLookEngine::loadSettings();

    // 1. Активация и триггеры
    auto [c1, l1] = makeWin11Card("Активация, горячие клавиши и размер окна");
    Win11ToggleSwitch* chkOn = nullptr;
    Win11ToggleSwitch* chkHover = nullptr;
    Win11ToggleSwitch* chkOutside = nullptr;
    Win11ToggleSwitch* chkAudioCompact = nullptr;

    l1->addWidget(Win11Ui::makeToggleRow(c1, "Включить Stereo Quick Look",
        "Летающий помощник подлетает к курсору и раскрывает предпросмотр файла или папки", s.enabled, &chkOn));

    auto* rowHk = new QHBoxLayout();
    auto* hkCombo = new QComboBox(c1);
    hkCombo->setStyleSheet(Win11Ui::comboStyle());
    hkCombo->addItems({
        "Пробел (Space)", "Alt + Пробел", "F3", "Ctrl + Q", "Отключено (только наведение)",
        "Двойной Alt (Alt ×2)", "Двойной Ctrl (Ctrl ×2)", "Двойной Shift (Shift ×2)",
        "F4", "Tab"
    });
    hkCombo->setCurrentIndex(qBound(0, s.hotkeyPreset, 9));
    rowHk->addWidget(new QLabel("Горячая клавиша в Проводнике / на Рабочем столе:", c1));
    rowHk->addWidget(hkCombo);
    rowHk->addStretch();

    l1->addLayout(rowHk);
    l1->addWidget(Win11Ui::makeToggleRow(c1, "Открывать автоматически при наведении курсора на файл",
        "Без нажатия горячей клавиши — достаточно задержать курсор на файле или папке", s.hoverTriggerEnabled, &chkHover));

    auto* rowDelay = new QHBoxLayout();
    auto* delaySpin = new QSpinBox(c1);
    delaySpin->setStyleSheet(Win11Ui::spinStyle());
    delaySpin->setRange(250, 3000);
    delaySpin->setSingleStep(50);
    delaySpin->setValue(s.hoverDelayMs);
    delaySpin->setSuffix(" мс");
    rowDelay->addWidget(new QLabel("Задержка перед открытием при наведении:", c1));
    rowDelay->addWidget(delaySpin);
    rowDelay->addSpacing(18);
    auto* sizeCombo = new QComboBox(c1);
    sizeCombo->setStyleSheet(Win11Ui::comboStyle());
    sizeCombo->addItems({"Компактный (580×440)", "Обычный Windows 11 (740×560)", "Крупный (940×680)", "Свой размер (задать ниже)"});
    sizeCombo->setCurrentIndex(qBound(0, s.windowSizePreset, 3));
    rowDelay->addWidget(new QLabel("Размер окна:", c1));
    rowDelay->addWidget(sizeCombo);
    rowDelay->addStretch();

    auto* rowCustomSz = new QHBoxLayout();
    auto* wSpin = new QSpinBox(c1);
    wSpin->setStyleSheet(Win11Ui::spinStyle());
    wSpin->setRange(360, 1600); wSpin->setSingleStep(20); wSpin->setValue(s.customWidth); wSpin->setSuffix(" px");
    auto* hSpin = new QSpinBox(c1);
    hSpin->setStyleSheet(Win11Ui::spinStyle());
    hSpin->setRange(280, 1100); hSpin->setSingleStep(20); hSpin->setValue(s.customHeight); hSpin->setSuffix(" px");
    rowCustomSz->addWidget(new QLabel("Макс. ширина (для «Свой размер»):", c1));
    rowCustomSz->addWidget(wSpin);
    rowCustomSz->addSpacing(12);
    rowCustomSz->addWidget(new QLabel("Макс. высота:", c1));
    rowCustomSz->addWidget(hSpin);
    rowCustomSz->addStretch();

    l1->addLayout(rowDelay);
    l1->addLayout(rowCustomSz);
    l1->addWidget(Win11Ui::makeToggleRow(c1, "Закрывать предпросмотр при клике вне окна",
        "Нажатие в любом месте экрана автоматически сворачивает окно предпросмотра", s.closeOnOutsideClick, &chkOutside));
    l1->addWidget(Win11Ui::makeToggleRow(c1, "Компактный плеер для аудиофайлов (без окна)",
        "Сразу вылетают кнопки Play / Пред. / След., анимированное название трека и крестик ✕", s.audioCompactPlayerOnly, &chkAudioCompact));

    // 2. Движок FFmpeg / FFprobe / FFplay
    auto [c2, l2] = makeWin11Card("Движок FFmpeg / FFprobe (видео, аудио и редкие форматы фото)");
    auto* ffStatusLbl = new QLabel(StereoQuickLookEngine::ffmpegVersionSummary(), c2);
    ffStatusLbl->setWordWrap(true);
    ffStatusLbl->setStyleSheet("color:#6CCB5F;background:rgba(255,255,255,0.04);border:1px solid rgba(255,255,255,0.07);border-radius:6px;padding:8px 10px;font-family:'Cascadia Mono','Consolas',monospace;font-size:11.5px;");
    if (StereoQuickLookEngine::findFfmpegPath().isEmpty()) {
        ffStatusLbl->setStyleSheet("color:#FCE100;background:rgba(252,225,0,0.08);border:1px solid rgba(252,225,0,0.28);border-radius:6px;padding:8px 10px;font-size:11.5px;");
    }

    auto* ffPathRow = new QHBoxLayout();
    auto* ffPathEdit = new QLineEdit(s.ffmpegPath, c2);
    ffPathEdit->setStyleSheet(Win11Ui::inputStyle());
    ffPathEdit->setPlaceholderText("Автопоиск на дисках и в PATH (оставьте пустым или укажите ffmpeg.exe)");
    auto* ffBrowseBtn = new QPushButton("Обзор…", c2);
    auto* ffRescanBtn = new QPushButton("🔍 Найти на дисках", c2);
    auto* ffInstallBtn = new QPushButton("⬇ Установить FFmpeg (winget)", c2);
    for (auto* b : {ffBrowseBtn, ffRescanBtn, ffInstallBtn}) {
        b->setCursor(Qt::PointingHandCursor);
        b->setStyleSheet(Win11Ui::buttonStyle(false));
    }
    ffPathRow->addWidget(ffPathEdit, 1);
    ffPathRow->addWidget(ffBrowseBtn);
    ffPathRow->addWidget(ffRescanBtn);
    ffPathRow->addWidget(ffInstallBtn);

    Win11ToggleSwitch* chkFfVid = nullptr;
    Win11ToggleSwitch* chkFfAud = nullptr;
    Win11ToggleSwitch* chkFfImg = nullptr;
    Win11ToggleSwitch* chkWave = nullptr;
    Win11ToggleSwitch* chkAutoPlay = nullptr;

    auto* volRow = new QHBoxLayout();
    auto* volSpin = new QSpinBox(c2);
    volSpin->setStyleSheet(Win11Ui::spinStyle());
    volSpin->setRange(0, 100);
    volSpin->setValue(s.defaultVolume);
    volSpin->setSuffix(" %");
    volRow->addWidget(new QLabel("Громкость плеера по умолчанию:", c2));
    volRow->addWidget(volSpin);
    volRow->addStretch();

    l2->addWidget(ffStatusLbl);
    l2->addLayout(ffPathRow);
    l2->addWidget(Win11Ui::makeToggleRow(c2, "Использовать FFmpeg для видео",
        "MP4, MKV, AVI, MOV, WebM — кадры, перемотка, снятие PNG, экспорт MP3/GIF", s.useFfmpegForVideo, &chkFfVid));
    l2->addWidget(Win11Ui::makeToggleRow(c2, "Использовать FFmpeg для аудио",
        "MP3, FLAC, OGG, OPUS, M4A — декодирование, теги и обложка", s.useFfmpegForAudio, &chkFfAud));
    l2->addWidget(Win11Ui::makeToggleRow(c2, "Использовать FFmpeg для редких изображений",
        "HEIC, AVIF, PSD, TGA, WebP", s.useFfmpegForImages, &chkFfImg));
    l2->addWidget(Win11Ui::makeToggleRow(c2, "Строить визуальную волну звука (Waveform)",
        "Отображается, если у аудиотрека нет встроенной обложки", s.showWaveform, &chkWave));
    l2->addWidget(Win11Ui::makeToggleRow(c2, "Автоматически начинать воспроизведение медиа",
        "Аудио и видео стартуют сразу при открытии предпросмотра", s.autoPlayMedia, &chkAutoPlay));
    l2->addLayout(volRow);

    // 2.5 ИИ-распознавание изображений (Vision AI: Бесплатный / API / Локальный Ollama)
    auto [cAi, lAi] = makeWin11Card("🤖 ИИ-распознавание изображений (Vision AI — API, Ollama и бесплатные облачные)");
    auto* aiModeRow = new QHBoxLayout();
    auto* visionProvCombo = new QComboBox(cAi);
    visionProvCombo->addItems({
        "Авто (Ваш API → Локальная Ollama → Бесплатный Pollinations.ai)",
        "Бесплатный облачный ИИ без ключа (Pollinations.ai Vision)",
        "Пользовательский API (Groq / Google Gemini / OpenRouter / OpenAI)",
        "Локальная Ollama Vision (автопоиск llava / llama3.2-vision / qwen2.5vl)"
    });
    visionProvCombo->setCurrentIndex(qBound(0, s.visionProvider, 3));
    aiModeRow->addWidget(new QLabel("Движок Vision AI:", cAi));
    aiModeRow->addWidget(visionProvCombo, 1);

    auto* aiPresetRow = new QHBoxLayout();
    auto* btnPresetPoll = new QPushButton("🆓 Pollinations (без ключа)", cAi);
    auto* btnPresetGroq = new QPushButton("⚡ Groq Vision (бесплатный ключ)", cAi);
    auto* btnPresetGem  = new QPushButton("✨ Google Gemini 2.0 Flash", cAi);
    auto* btnPresetOr   = new QPushButton("🌐 OpenRouter (:free)", cAi);
    for (auto* b : {btnPresetPoll, btnPresetGroq, btnPresetGem, btnPresetOr}) {
        b->setCursor(Qt::PointingHandCursor);
        b->setStyleSheet("QPushButton{background:rgba(255,255,255,0.07);color:#F3F3F3;border:1px solid rgba(255,255,255,0.12);border-radius:6px;padding:4px 9px;font-size:11px;}QPushButton:hover{background:rgba(96,205,255,0.22);border-color:#60CDFF;}");
        aiPresetRow->addWidget(b);
    }
    aiPresetRow->addStretch();

    auto* aiUrlEdit = new QLineEdit(s.visionApiUrl, cAi);
    aiUrlEdit->setPlaceholderText("URL API (оставьте пустым, чтобы брать из Stereo Agent или Pollinations)");
    auto* aiKeyEdit = new QLineEdit(s.visionApiKey, cAi);
    aiKeyEdit->setEchoMode(QLineEdit::PasswordEchoOnEdit);
    aiKeyEdit->setPlaceholderText("API-ключ (для Pollinations и Ollama не нужен)");
    auto* aiModEdit = new QLineEdit(s.visionModel, cAi);
    aiModEdit->setPlaceholderText("Модель (напр.: meta-llama/llama-4-scout-17b-16e-instruct, llava, openai)");

    auto* aiFieldsRow = new QHBoxLayout();
    aiFieldsRow->addWidget(aiUrlEdit, 2);
    aiFieldsRow->addWidget(aiModEdit, 1);
    aiFieldsRow->addWidget(aiKeyEdit, 1);

    connect(btnPresetPoll, &QPushButton::clicked, this, [visionProvCombo, aiUrlEdit, aiModEdit]() {
        visionProvCombo->setCurrentIndex(1);
        aiUrlEdit->setText("https://text.pollinations.ai/openai");
        aiModEdit->setText("openai");
    });
    connect(btnPresetGroq, &QPushButton::clicked, this, [visionProvCombo, aiUrlEdit, aiModEdit]() {
        visionProvCombo->setCurrentIndex(2);
        aiUrlEdit->setText("https://api.groq.com/openai/v1/chat/completions");
        aiModEdit->setText("meta-llama/llama-4-scout-17b-16e-instruct");
    });
    connect(btnPresetGem, &QPushButton::clicked, this, [visionProvCombo, aiUrlEdit, aiModEdit]() {
        visionProvCombo->setCurrentIndex(2);
        aiUrlEdit->setText("https://generativelanguage.googleapis.com/v1beta/models/gemini-2.0-flash:generateContent");
        aiModEdit->setText("gemini-2.0-flash");
    });
    connect(btnPresetOr, &QPushButton::clicked, this, [visionProvCombo, aiUrlEdit, aiModEdit]() {
        visionProvCombo->setCurrentIndex(2);
        aiUrlEdit->setText("https://openrouter.ai/api/v1/chat/completions");
        aiModEdit->setText("google/gemma-3-27b-it:free");
    });

    lAi->addLayout(aiModeRow);
    lAi->addLayout(aiPresetRow);
    lAi->addLayout(aiFieldsRow);

    // 3. Инструменты и тест
    auto [c3, l3] = makeWin11Card("Поддерживаемые инструменты предпросмотра");
    auto* featLbl = new QLabel(
        "• Фото и анимации: перелистывание ←/→ по папке, поворот ±90°, экранная лупа 2.8x, зум колёсиком, копирование в буфер, кнопка «Изменить (Фото Win 11)», кнопка «Распознать ИИ».\n"
        "• Видео (FFmpeg): чтение кодека/FPS/разрешения через FFprobe, перемотка по таймлайну и ±10с, «Снять кадр PNG», «Извлечь MP3», «Сделать GIF (5с)», запуск FFplay.\n"
        "• Аудио (FFmpeg): MP3, WAV, FLAC, OGG, OPUS, M4A, AAC — обложка альбома / волна сигнала, полная перемотка и регулировка громкости.\n"
        "• Архивы, текст и папки: просмотр списка файлов в ZIP/7z/TAR, чтение кода и логов с копированием, обзор содержимого папок.", c3);
    featLbl->setWordWrap(true);
    featLbl->setStyleSheet("color:rgba(255,255,255,0.78);font-size:12px;border:none;background:transparent;");
    l3->addWidget(featLbl);

    auto* qlFeedback = new QLabel("", host);
    qlFeedback->setStyleSheet("color:#6CCB5F;font-size:12px;font-weight:600;");

    auto* actRow = new QHBoxLayout();
    auto* saveBtn = new QPushButton("💾 Сохранить и применить настройки", host);
    saveBtn->setCursor(Qt::PointingHandCursor);
    saveBtn->setStyleSheet("QPushButton{background:#60CDFF;color:#000000;border:none;border-radius:6px;padding:7px 16px;font-size:12.5px;font-weight:600;}QPushButton:hover{background:#7CD6FF;}");
    auto* testBtn = new QPushButton("👁 Протестировать на файле…", host);
    testBtn->setCursor(Qt::PointingHandCursor);
    testBtn->setStyleSheet("QPushButton{background:rgba(255,255,255,0.08);color:#FFFFFF;border:1px solid rgba(255,255,255,0.14);border-radius:6px;padding:7px 14px;font-size:12.5px;font-weight:500;}QPushButton:hover{background:rgba(255,255,255,0.14);}");
    actRow->addWidget(saveBtn);
    actRow->addWidget(testBtn);
    actRow->addStretch();
    lay->addLayout(actRow);
    lay->addWidget(qlFeedback);
    lay->addStretch();

    connect(ffBrowseBtn, &QPushButton::clicked, this, [this, ffPathEdit]() {
        QString p = QFileDialog::getOpenFileName(this, "Укажите ffmpeg.exe", "", "FFmpeg (ffmpeg.exe);;Все файлы (*.*)");
        if (!p.isEmpty()) ffPathEdit->setText(QDir::toNativeSeparators(p));
    });
    connect(ffRescanBtn, &QPushButton::clicked, this, [ffPathEdit, ffStatusLbl, qlFeedback]() {
        StereoQuickLookSettings cur = StereoQuickLookEngine::loadSettings();
        cur.ffmpegPath = ffPathEdit->text().trimmed();
        StereoQuickLookEngine::saveSettings(cur);
        QString sum = StereoQuickLookEngine::ffmpegVersionSummary();
        ffStatusLbl->setText(sum);
        bool ok = !StereoQuickLookEngine::findFfmpegPath().isEmpty();
        ffStatusLbl->setStyleSheet(ok
            ? "color:#6CCB5F;background:rgba(255,255,255,0.04);border:1px solid rgba(255,255,255,0.07);border-radius:6px;padding:8px 10px;font-family:'Cascadia Mono','Consolas',monospace;font-size:11.5px;"
            : "color:#FCE100;background:rgba(252,225,0,0.08);border:1px solid rgba(252,225,0,0.28);border-radius:6px;padding:8px 10px;font-size:11.5px;");
        qlFeedback->setText(ok ? "✓ Модули FFmpeg обнаружены и подключены." : "⚠ FFmpeg не найден — нажмите «Установить FFmpeg (winget)».");
    });
    connect(ffInstallBtn, &QPushButton::clicked, this, [qlFeedback]() {
        qlFeedback->setText("⏳ Запущена установка Gyan.FFmpeg через winget…");
        QProcess::startDetached("cmd.exe", {"/c", "winget install --id Gyan.FFmpeg -e --accept-source-agreements --accept-package-agreements & pause"});
    });
    connect(saveBtn, &QPushButton::clicked, this, [chkOn, hkCombo, chkHover, delaySpin, sizeCombo, wSpin, hSpin, chkOutside, chkAudioCompact, visionProvCombo, aiUrlEdit, aiKeyEdit, aiModEdit, ffPathEdit, chkFfVid, chkFfAud, chkFfImg, chkWave, chkAutoPlay, volSpin, ffStatusLbl, qlFeedback]() {
        StereoQuickLookSettings ns;
        ns.enabled                = chkOn->isChecked();
        ns.hotkeyPreset           = hkCombo->currentIndex();
        ns.hoverTriggerEnabled    = chkHover->isChecked();
        ns.hoverDelayMs           = delaySpin->value();
        ns.windowSizePreset       = sizeCombo->currentIndex();
        ns.customWidth            = wSpin->value();
        ns.customHeight           = hSpin->value();
        ns.closeOnOutsideClick    = chkOutside->isChecked();
        ns.audioCompactPlayerOnly = chkAudioCompact->isChecked();
        ns.visionProvider         = visionProvCombo->currentIndex();
        ns.visionApiUrl           = aiUrlEdit->text().trimmed();
        ns.visionApiKey           = aiKeyEdit->text().trimmed();
        ns.visionModel            = aiModEdit->text().trimmed();
        ns.ffmpegPath             = ffPathEdit->text().trimmed();
        ns.useFfmpegForVideo      = chkFfVid->isChecked();
        ns.useFfmpegForAudio      = chkFfAud->isChecked();
        ns.useFfmpegForImages     = chkFfImg->isChecked();
        ns.showWaveform           = chkWave->isChecked();
        ns.autoPlayMedia          = chkAutoPlay->isChecked();
        ns.defaultVolume          = volSpin->value();
        StereoQuickLookEngine::instance().applySettings(ns);
        ffStatusLbl->setText(StereoQuickLookEngine::ffmpegVersionSummary());
        qlFeedback->setText("✓ Все настройки Stereo Quick Look, FFmpeg и Vision AI сохранены и применены.");
    });
    connect(testBtn, &QPushButton::clicked, this, [this]() {
        QString f = QFileDialog::getOpenFileName(this, "Выберите файл (фото, видео, аудио, архив, текст) для Stereo Quick Look");
        if (!f.isEmpty()) {
            StereoQuickLookEngine::instance().previewFileAtCursor(f, QCursor::pos());
        }
    });

    scroll->setWidget(host);
    root->addWidget(scroll, 1);
    return page;
}

QWidget* MainWindow::createAppSettingsTab() {
    auto* page = new QWidget(this);
    page->setStyleSheet("background: transparent;");
    auto* root = new QVBoxLayout(page);
    root->setContentsMargins(0, 4, 0, 0);
    root->setSpacing(10);

    auto* titleLbl = new QLabel("⚙ Настройки программы StereoTweaker Win2027", page);
    titleLbl->setStyleSheet("color: #FFFFFF; font-size: 20px; font-weight: 600;");
    root->addWidget(titleLbl);

    auto* subLbl = new QLabel("Единый центр настроек: автозапуск с Windows, параметры Stereo Agent, всплывающий переводчик А⇄Я, Hermes Agent и интерфейс.", page);
    subLbl->setWordWrap(true);
    subLbl->setStyleSheet("color: rgba(255,255,255,0.68); font-size: 12px;");
    root->addWidget(subLbl);

    auto* scroll = new QScrollArea(page);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setStyleSheet("background: transparent;");
    auto* content = new QWidget(scroll);
    content->setStyleSheet("background: transparent;");
    auto* vl = new QVBoxLayout(content);
    vl->setContentsMargins(0, 0, 8, 12);
    vl->setSpacing(12);

    auto makeCard = [&](const QString& heading, const QString&) -> QPair<QFrame*, QVBoxLayout*> {
        auto* card = new QFrame(content);
        card->setObjectName("Win11SectionCard");
        card->setStyleSheet(Win11Ui::sectionCardStyle());
        auto* cl = new QVBoxLayout(card);
        cl->setContentsMargins(16, 13, 16, 14);
        cl->setSpacing(9);
        auto* h = new QLabel(heading, card);
        h->setStyleSheet("color:#FFFFFF;font-size:14px;font-weight:600;");
        cl->addWidget(h);
        vl->addWidget(card);
        return {card, cl};
    };

    auto* feedbackLbl = new QLabel(page);
    feedbackLbl->setStyleSheet("color:#6CCB5F;font-size:12px;");

    // === 1. Автозапуск с Windows (Планировщик заданий ONLOGON + RL HIGHEST) и интерфейс ===
    auto [sysCard, sysL] = makeCard("🚀 Запуск вместе с Windows и интерфейс", "rgba(96,205,255,0.28)");
    auto isWinStartupEnabled = []() -> bool {
        QProcess p;
        p.start("schtasks.exe", {"/Query", "/TN", "StereoTweakerWin11AutoStart"});
        if (p.waitForFinished(2000) && p.exitCode() == 0) return true;
        return false;
    };
    auto setWinStartupEnabled = [](bool on) -> bool {
        // Всегда очищаем старый ключ HKCU\Run (Windows блокирует его для программ с requireAdministrator)
        QSettings runKey("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run", QSettings::NativeFormat);
        runKey.remove("StereoTweakerWin11");
        runKey.sync();

        QProcess p;
        if (on) {
            const QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
            const QString tr = QString("\"%1\" --autostart").arg(exe);
            p.start("schtasks.exe", {
                "/Create", "/TN", "StereoTweakerWin11AutoStart",
                "/SC", "ONLOGON", "/RL", "HIGHEST", "/F",
                "/TR", tr
            });
            p.waitForFinished(4000);
            return p.exitCode() == 0;
        } else {
            p.start("schtasks.exe", {"/Delete", "/TN", "StereoTweakerWin11AutoStart", "/F"});
            p.waitForFinished(3000);
            return true;
        }
    };

    // === 0. Язык интерфейса (Русский / English) ===
    auto* langRow = new QFrame(sysCard);
    langRow->setObjectName("Win11SettingRow");
    langRow->setStyleSheet(Win11Ui::settingRowStyle());
    auto* langHl = new QHBoxLayout(langRow);
    langHl->setContentsMargins(14, 10, 14, 10);
    langHl->setSpacing(12);
    auto* langTxt = new QVBoxLayout();
    langTxt->setSpacing(2);
    auto* langTitle = new QLabel("🌐 Язык интерфейса / Interface Language", langRow);
    langTitle->setStyleSheet("color:#F5F7FA;font-size:13px;font-weight:600;");
    auto* langSub = new QLabel("Мгновенное переключение всего приложения на русский или английский язык", langRow);
    langSub->setStyleSheet("color:rgba(255,255,255,0.62);font-size:11.5px;");
    langTxt->addWidget(langTitle);
    langTxt->addWidget(langSub);
    auto* langCombo = new QComboBox(langRow);
    langCombo->setStyleSheet(Win11Ui::comboStyle());
    langCombo->setMinimumWidth(190);
    langCombo->addItem("🇷🇺 Русский", "ru");
    langCombo->addItem("🇬🇧 English", "en");
    langCombo->setCurrentIndex(AppI18n::isEnglish() ? 1 : 0);
    connect(langCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [langCombo, feedbackLbl](int idx) {
        const QString code = langCombo->itemData(idx).toString();
        AppI18n::setLanguage(code);
        feedbackLbl->setText(code == "en"
            ? "✓ Interface language switched to English."
            : "✓ Язык интерфейса переключён на Русский.");
    });
    langHl->addLayout(langTxt, 1);
    langHl->addWidget(langCombo);
    sysL->addWidget(langRow);

    Win11ToggleSwitch* chkWinStart = nullptr;
    Win11ToggleSwitch* chkStartMin = nullptr;
    Win11ToggleSwitch* chkRbTray = nullptr;
    Win11ToggleSwitch* chkAutoUpd = nullptr;

    sysL->addWidget(Win11Ui::makeToggleRow(sysCard, "Запускать StereoTweaker Win2027 вместе с Windows",
        "Создаёт задачу Планировщика заданий с правами администратора (ONLOGON, без запроса UAC)",
        isWinStartupEnabled(), &chkWinStart));
    sysL->addWidget(Win11Ui::makeToggleRow(sysCard, "Сворачивать главное окно в трей только при автозапуске Windows",
        "При ручном запуске главное окно всегда открывается; плавающий помощник запускается сразу в обоих режимах",
        QSettings("StereoTipLab", "StereoTweaker").value("App/StartMinimizedOnAutostart", false).toBool(), &chkStartMin));
    sysL->addWidget(Win11Ui::makeToggleRow(sysCard, "Иконка Корзины в системном трее",
        "Отображает заполненность Корзины и позволяет настроить таймер автоочистки",
        QSettings("StereoTipLab", "StereoTweaker").value("RecycleBin/TrayEnabled", true).toBool(), &chkRbTray));

    auto* checkUpdNowBtn = new QPushButton("🔄 Проверить сейчас", sysCard);
    checkUpdNowBtn->setCursor(Qt::PointingHandCursor);
    checkUpdNowBtn->setStyleSheet(Win11Ui::buttonStyle(false));
    connect(checkUpdNowBtn, &QPushButton::clicked, this, [this]() {
        AppUpdater::checkForUpdatesAsync(this, false);
    });
    sysL->addWidget(Win11Ui::makeToggleRow(sysCard, "Автоматически проверять обновления программы",
        "При выходе новой версии на GitHub предложит скачать, тихо установить и перезапустить программу в 1 клик",
        AppUpdater::isAutoCheckEnabled(), &chkAutoUpd, checkUpdNowBtn));
    connect(chkAutoUpd, &Win11ToggleSwitch::toggled, this, [feedbackLbl](bool on) {
        AppUpdater::setAutoCheckEnabled(on);
        feedbackLbl->setText(on ? "✓ Автопроверка обновлений при запуске включена." : "Автопроверка обновлений отключена.");
    });

    // === 1.5. Мягкие стеклянные звуки программы и Stereo Agent (Liquid Glass) ===
    auto [sndCard, sndL] = makeCard("🔊 Звуки всей программы и Stereo Agent (Liquid Glass)", "rgba(96,205,255,0.32)");
    auto* sndDesc = new QLabel("Мягкие, плавные стеклянные звуки (20 событий, 48 кГц стерео) для вкладок, переключателей, кнопок, уведомлений, Stereo Agent и Quick Look.", sndCard);
    sndDesc->setWordWrap(true);
    sndDesc->setStyleSheet("color:rgba(255,255,255,0.68);font-size:12px;");
    sndL->addWidget(sndDesc);

    Win11ToggleSwitch* chkAppSnd = nullptr;
    Win11ToggleSwitch* chkAgentSnd = nullptr;
    sndL->addWidget(Win11Ui::makeToggleRow(sndCard, "Стеклянные звуки во всей программе",
        "Вкладки, переключатели, кнопки и системные уведомления",
        QSettings().value("AppSounds/Enabled", true).toBool(), &chkAppSnd));
    sndL->addWidget(Win11Ui::makeToggleRow(sndCard, "Стеклянные звуки Stereo Agent и Quick Look",
        "Озвучка действий помощника, предпросмотра и 3D-колокольчика таймеров",
        StereoAiWidget::loadSettings().soundCue, &chkAgentSnd));

    connect(chkAppSnd, &Win11ToggleSwitch::toggled, this, [feedbackLbl](bool on) {
        QSettings().setValue("AppSounds/Enabled", on);
        if (on) StereoAiWidget::playGlassSoundByKey("app_toggle_on", true);
        feedbackLbl->setText(on ? "✓ Стеклянные звуки программы включены." : "Стеклянные звуки программы отключены.");
    });
    connect(chkAgentSnd, &Win11ToggleSwitch::toggled, this, [feedbackLbl](bool on) {
        auto ag = StereoAiWidget::loadSettings();
        ag.soundCue = on;
        StereoAiWidget::instance().applySettings(ag);
        if (on) StereoAiWidget::playGlassSoundByKey("agent_select", false);
        feedbackLbl->setText(on ? "✓ Стеклянные звуки Stereo Agent включены." : "Звуки Stereo Agent отключены.");
    });

    auto* sndBtnsRow = new QHBoxLayout();
    auto* btnAllSnd = new QPushButton("🎛 Настроить все 20 звуков (прослушать / заменить)…", sndCard);
    btnAllSnd->setCursor(Qt::PointingHandCursor);
    btnAllSnd->setStyleSheet(Win11Ui::buttonStyle(true));
    connect(btnAllSnd, &QPushButton::clicked, this, [this]() { StereoAiWidget::openAllSoundsDialog(this); });

    auto addQuickTest = [&](const QString& lbl, const QString& key, bool isApp) {
        auto* b = new QPushButton(lbl, sndCard);
        b->setCursor(Qt::PointingHandCursor);
        b->setStyleSheet(Win11Ui::buttonStyle(false));
        connect(b, &QPushButton::clicked, this, [key, isApp]() { StereoAiWidget::playGlassSoundByKey(key, isApp); });
        sndBtnsRow->addWidget(b);
    };
    sndBtnsRow->addWidget(btnAllSnd);
    addQuickTest("▶ Вкладка", "app_tab", true);
    addQuickTest("▶ Успех", "app_success", true);
    addQuickTest("▶ Ответ ИИ", "agent_reply", false);
    addQuickTest("▶ Колокольчик", "timer_bell", false);
    sndBtnsRow->addStretch();
    sndL->addLayout(sndBtnsRow);

    connect(chkRbTray, &Win11ToggleSwitch::toggled, this, [this, feedbackLbl](bool on) {
        if (m_cleanerBinTrayCheck) {
            m_cleanerBinTrayCheck->setChecked(on);
        } else {
            QSettings st("StereoTipLab", "StereoTweaker");
            st.setValue("RecycleBin/TrayEnabled", on);
            st.sync();
            if (m_recycleBinTray) on ? m_recycleBinTray->show() : m_recycleBinTray->hide();
        }
        feedbackLbl->setText(on ? "✓ Иконка Корзины включена в системном трее." : "Иконка Корзины скрыта из системного трея.");
    });

    // === 1.5 Восстановление системы и дисклеймер ===
    auto [rpCard, rpL] = makeCard("🛡 Точки восстановления Windows и предупреждение о рисках", "rgba(252,225,0,0.34)");
    auto* riskLbl = new QLabel(
        "⚠ Внимание: все изменения в системе Windows (реестр, службы, системные папки, автозапуск, моды) вы выполняете на свой страх и риск. "
        "Рекомендуется регулярно создавать точку восстановления перед важными настройками.\n" + SystemRestoreManager::lastCreatedSummary(),
        rpCard);
    riskLbl->setWordWrap(true);
    riskLbl->setStyleSheet("color:#FFE082;font-size:12px;");
    rpL->addWidget(riskLbl);
    auto* openRpBtn = new QPushButton("🛡 Открыть центр точек восстановления / Откат системы", rpCard);
    openRpBtn->setCursor(Qt::PointingHandCursor);
    openRpBtn->setStyleSheet("QPushButton{background:rgba(252,225,0,0.18);color:#FFE082;border:1px solid rgba(252,225,0,0.42);border-radius:8px;padding:7px 14px;font-weight:700;}QPushButton:hover{background:rgba(252,225,0,0.30);color:#FFFFFF;}");
    connect(openRpBtn, &QPushButton::clicked, this, &MainWindow::openSystemRestoreDialog);
    rpL->addWidget(openRpBtn, 0, Qt::AlignLeft);

    connect(chkWinStart, &Win11ToggleSwitch::toggled, this, [setWinStartupEnabled, chkWinStart, feedbackLbl](bool on) {
        const bool ok = setWinStartupEnabled(on);
        if (on && !ok) {
            chkWinStart->setCheckedInstant(false);
            feedbackLbl->setText("⚠ Не удалось создать задачу Планировщика. Запустите программу от имени администратора.");
        } else {
            feedbackLbl->setText(on
                ? "✓ Автозапуск Windows включён через Планировщик заданий (StereoTweakerWin11AutoStart, наивысшие права)."
                : "Автозапуск StereoTweaker из Планировщика заданий удалён.");
        }
    });
    connect(chkStartMin, &Win11ToggleSwitch::toggled, this, [feedbackLbl](bool minOn) {
        QSettings st("StereoTipLab", "StereoTweaker");
        st.setValue("App/StartMinimizedOnAutostart", minOn);
        st.sync();
        feedbackLbl->setText(minOn
            ? "✓ При автозапуске Windows главное окно свернётся в трей (помощник останется на экране)."
            : "Главное окно будет открываться и при автозапуске, и при ручном запуске.");
    });

    // === 2. Настройки Stereo Agent (задержка, автоскрытие, внешний вид) ===
    auto [agCard, agL] = makeCard("🤖 Stereo Agent (3D-помощник и задержка скрытия)", "rgba(96,205,255,0.28)");
    StereoAgentSettings agSt = StereoAiWidget::loadSettings();

    Win11ToggleSwitch* chkAgAutoHide = nullptr;
    Win11ToggleSwitch* chkAgCorner = nullptr;
    Win11ToggleSwitch* chkAgTts = nullptr;
    Win11ToggleSwitch* chkAgChime = nullptr;

    agL->addWidget(Win11Ui::makeToggleRow(agCard, "Плавно скрывать 3D-помощника в покое (автоскрытие)",
        "Помощник улетает к ближайшему краю экрана после указанной паузы", agSt.autoHideEnabled, &chkAgAutoHide));

    auto* agDelayRow = new QHBoxLayout();
    auto* agDelayLbl = new QLabel("Задержка перед скрытием (сек):", agCard);
    agDelayLbl->setStyleSheet("color:#CFE2FA;font-size:12px;");
    auto* agDelaySpin = new QSpinBox(agCard);
    agDelaySpin->setRange(3, 300);
    agDelaySpin->setValue(qBound(3, agSt.autoHideSeconds, 300));
    agDelaySpin->setStyleSheet(Win11Ui::spinStyle());
    agDelayRow->addWidget(agDelayLbl);
    agDelayRow->addWidget(agDelaySpin);
    agDelayRow->addStretch();
    agL->addLayout(agDelayRow);

    agL->addWidget(Win11Ui::makeToggleRow(agCard, "Показывать 3D-помощника при наведении в угол экрана",
        "Вылетает обратно при удержании курсора в углу или на светящейся кромке", agSt.hotCornerEnabled, &chkAgCorner));
    agL->addWidget(Win11Ui::makeToggleRow(agCard, "Озвучивать ответы Stereo Agent голосом",
        "Используется выбранный голос (SAPI5 / Edge / Piper / Mimvox)", agSt.ttsEnabled, &chkAgTts));
    agL->addWidget(Win11Ui::makeToggleRow(agCard, "Мягкий почасовой сигнал (куранты)",
        "Каждый час показывает анимированное 3D-время на орбите помощника", agSt.hourlyChimeEnabled, &chkAgChime));

    auto* agThemeRow = new QHBoxLayout();
    auto* agThemeLbl = new QLabel("Цвет 3D-плиток:", agCard);
    agThemeLbl->setStyleSheet("color:#CFE2FA;font-size:12px;");
    auto* agThemeCombo = new QComboBox(agCard);
    agThemeCombo->addItems({"Синий", "Изумрудный", "Фиолетовый", "Янтарный", "Коралловый"});
    agThemeCombo->setCurrentIndex(qBound(0, agSt.orbColorTheme, 4));
    agThemeCombo->setStyleSheet(Win11Ui::comboStyle());
    auto* agSaveBtn = new QPushButton("Применить настройки агента", agCard);
    agSaveBtn->setCursor(Qt::PointingHandCursor);
    agSaveBtn->setStyleSheet(Win11Ui::buttonStyle(true));
    agThemeRow->addWidget(agThemeLbl);
    agThemeRow->addWidget(agThemeCombo);
    agThemeRow->addSpacing(12);
    agThemeRow->addWidget(agSaveBtn);
    agThemeRow->addStretch();
    agL->addLayout(agThemeRow);

    connect(agSaveBtn, &QPushButton::clicked, this, [chkAgAutoHide, agDelaySpin, chkAgCorner, chkAgTts, chkAgChime, agThemeCombo, feedbackLbl]() {
        StereoAgentSettings s = StereoAiWidget::loadSettings();
        s.autoHideEnabled = chkAgAutoHide->isChecked();
        s.autoHideSeconds = agDelaySpin->value();
        s.hotCornerEnabled = chkAgCorner->isChecked();
        s.ttsEnabled = chkAgTts->isChecked();
        s.hourlyChimeEnabled = chkAgChime->isChecked();
        s.orbColorTheme = agThemeCombo->currentIndex();
        StereoAiWidget::saveSettings(s);
        StereoAiWidget::instance().applySettings(s);
        feedbackLbl->setText("✓ Настройки Stereo Agent применены (задержка скрытия: " + QString::number(s.autoHideSeconds) + " сек).");
    });

    // === 2.5 Ссылка на Stereo Quick Look (перенесён в категорию «Помощник») ===
    auto [qlCard, qlL] = makeCard("👁 Stereo Quick Look (FFmpeg предпросмотр файлов)", "rgba(96,205,255,0.28)");
    auto* qlMoveRow = new QHBoxLayout();
    auto* qlMoveLbl = new QLabel("Все настройки Stereo Quick Look (FFmpeg/FFprobe, триггеры, медиа, лупа, ИИ Vision) находятся в разделе «Помощник → Stereo Quick Look».", qlCard);
    qlMoveLbl->setWordWrap(true);
    qlMoveLbl->setStyleSheet("color:rgba(255,255,255,0.75);font-size:12px;");
    auto* qlOpenTabBtn = new QPushButton("Открыть Stereo Quick Look →", qlCard);
    qlOpenTabBtn->setCursor(Qt::PointingHandCursor);
    qlOpenTabBtn->setStyleSheet(Win11Ui::buttonStyle(true));
    connect(qlOpenTabBtn, &QPushButton::clicked, this, [this]() {
        if (m_navButtons.size() > 16) m_navButtons[16]->click();
    });
    qlMoveRow->addWidget(qlMoveLbl, 1);
    qlMoveRow->addWidget(qlOpenTabBtn);
    qlL->addLayout(qlMoveRow);

    // === 3. Настройки переводчика А⇄Я ===
    auto [trCard, trL] = makeCard("🌐 Переводчик выделенного текста (А⇄Я)", "rgba(52,211,153,0.32)");
    Win11ToggleSwitch* chkTransOn = nullptr;
    trL->addWidget(Win11Ui::makeToggleRow(trCard, "Всплывающая кнопка перевода А⇄Я при выделении текста",
        "Появляется рядом с курсором при выделении текста в любых программах",
        m_selTranslator ? m_selTranslator->isEnabled() : true, &chkTransOn));
    connect(chkTransOn, &Win11ToggleSwitch::toggled, this, [this, feedbackLbl](bool on) {
        if (m_selTranslator) m_selTranslator->setEnabled(on);
        QSettings st("StereoTipLab", "StereoTweaker");
        st.setValue("Translator/Enabled", on);
        feedbackLbl->setText(on ? "✓ Всплывающий переводчик А⇄Я включён." : "Всплывающий переводчик А⇄Я отключён.");
    });

    // === 4. Настройки автономного агента Hermes ===
    auto [hmCard, hmL] = makeCard("⚡ Автономный агент Hermes (Nous Research, MIT)", "rgba(139,92,246,0.35)");
    auto* hmRow = new QHBoxLayout();
    auto* hmModeCombo = new QComboBox(hmCard);
    hmModeCombo->addItems({"🛡 Безопасный режим (по умолчанию, без прав админа)", "⚡ Автономный агент (терминал и файлы, без прав админа)"});
    hmModeCombo->setCurrentIndex(HermesAgentBridge::safetyMode() == HermesSafetyMode::Autonomous ? 1 : 0);
    hmModeCombo->setStyleSheet("QComboBox{background:rgba(255,255,255,0.08);color:#fff;border:1px solid rgba(139,92,246,0.45);border-radius:6px;padding:4px 10px;}");
    auto* hmSyncBtn = new QPushButton("🔄 Синхронизировать конфиг", hmCard);
    hmSyncBtn->setCursor(Qt::PointingHandCursor);
    hmSyncBtn->setStyleSheet("QPushButton{background:rgba(139,92,246,0.28);color:#EFE8FF;border:1px solid rgba(167,139,250,0.55);border-radius:8px;padding:6px 12px;font-weight:600;font-size:12px;}QPushButton:hover{background:#7C3AED;}");
    hmRow->addWidget(hmModeCombo, 1);
    hmRow->addWidget(hmSyncBtn);
    hmL->addLayout(hmRow);
    connect(hmModeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [feedbackLbl](int idx) {
        HermesAgentBridge::setSafetyMode(idx == 1 ? HermesSafetyMode::Autonomous : HermesSafetyMode::Safe);
        QString d;
        HermesAgentBridge::syncConfigFromStereoAgent(&d);
        feedbackLbl->setText("✓ Hermes: " + d);
    });
    connect(hmSyncBtn, &QPushButton::clicked, this, [feedbackLbl]() {
        QString d;
        HermesAgentBridge::syncConfigFromStereoAgent(&d);
        feedbackLbl->setText("✓ " + d);
    });

    vl->addStretch();
    scroll->setWidget(content);
    root->addWidget(scroll, 1);
    root->addWidget(feedbackLbl);
    return page;
}

QWidget* MainWindow::createStereoOptimaizerTab() {
    auto* page = new QWidget(this);
    page->setStyleSheet("background: transparent;");
    auto* root = new QVBoxLayout(page);
    root->setContentsMargins(0, 4, 0, 0);
    root->setSpacing(10);

    // ─── Шапка и понятное описание ───
    auto* hdrRow = new QHBoxLayout();
    auto* hdrTextCol = new QVBoxLayout();
    hdrTextCol->setSpacing(2);
    auto* titleLbl = new QLabel("💽 Stereo Partition Disk — Управление дисками, разделами, ОС и дубликатами", page);
    titleLbl->setStyleSheet("color: #FFFFFF; font-size: 20px; font-weight: 700;");
    auto* descLbl = new QLabel(
        "Полный комбайн работы с дисками: изменение размера и объединение томов, конвертация ФС (FAT32/NTFS/exFAT) и MBR→GPT, "
        "перенос ОС на другой SSD, создание загрузочной USB-флешки, умный поиск дубликатов (SHA-256 + ИИ) и перенос папок через NTFS Junction.",
        page);
    descLbl->setWordWrap(true);
    descLbl->setStyleSheet("color: rgba(255,255,255,0.72); font-size: 12px;");
    hdrTextCol->addWidget(titleLbl);
    hdrTextCol->addWidget(descLbl);

    auto* refreshDrivesBtn = new PillExpandButton(makeFluentGlyphIcon("\uE72C", QColor("#60CDFF")), "Обновить диски", QColor("#60CDFF"), page);
    refreshDrivesBtn->setCompactHeight(34);
    hdrRow->addLayout(hdrTextCol, 1);
    hdrRow->addWidget(refreshDrivesBtn, 0, Qt::AlignTop);
    root->addLayout(hdrRow);

    // ─── Карточки всех дисков (C:, D:, E:...) ───
    auto* drivesHost = new QWidget(page);
    drivesHost->setStyleSheet("background: transparent;");
    auto* drivesLay = new QHBoxLayout(drivesHost);
    drivesLay->setContentsMargins(0, 0, 0, 0);
    drivesLay->setSpacing(10);
    root->addWidget(drivesHost);

    auto rebuildDriveCards = [drivesHost, drivesLay]() {
        while (QLayoutItem* ch = drivesLay->takeAt(0)) {
            if (ch->widget()) ch->widget()->deleteLater();
            delete ch;
        }
        for (const auto& d : StereoOptimaizerEngine::scanDrives()) {
            auto* card = new QFrame(drivesHost);
            QString accent = d.usedPercent >= 90 ? "#FF6E7D" : (d.usedPercent >= 75 ? "#FCE100" : "#6CCB5F");
            card->setStyleSheet(QString(
                "QFrame{background:rgba(255,255,255,0.055);border:1px solid rgba(255,255,255,0.12);border-radius:11px;}"
                "QLabel{border:none;background:transparent;}"));
            auto* cl = new QVBoxLayout(card);
            cl->setContentsMargins(12, 8, 12, 8);
            cl->setSpacing(4);
            auto* top = new QLabel(QString("<b style='font-size:13.5px;color:#FFFFFF;'>%1</b> <span style='color:#9BB4D4;font-size:11.5px;'>%2%3</span>")
                                       .arg(d.letter, d.volumeLabel.toHtmlEscaped(), d.isSystemDrive ? " (Системный)" : ""), card);
            auto* bar = new QProgressBar(card);
            bar->setRange(0, 100);
            bar->setValue(d.usedPercent);
            bar->setTextVisible(false);
            bar->setFixedHeight(7);
            bar->setStyleSheet(QString("QProgressBar{background:rgba(255,255,255,0.10);border-radius:3px;}QProgressBar::chunk{background:%1;border-radius:3px;}").arg(accent));
            auto* foot = new QLabel(QString("Свободно: <b style='color:%1;'>%2 ГБ</b> из %3 ГБ (%4%)")
                                        .arg(accent).arg(d.freeGb, 0, 'f', 1).arg(d.totalGb, 0, 'f', 1).arg(d.usedPercent), card);
            foot->setStyleSheet("color:rgba(255,255,255,0.78);font-size:11px;");
            cl->addWidget(top);
            cl->addWidget(bar);
            cl->addWidget(foot);
            drivesLay->addWidget(card, 1);
        }
    };
    rebuildDriveCards();

    // ─── Вкладки Stereo Optimaizer ───
    auto* tabs = new QTabWidget(page);
    tabs->setStyleSheet(
        "QTabWidget::pane { border: 1px solid rgba(96,205,255,0.22); border-radius: 10px; background: rgba(255,255,255,0.035); top: -1px; }"
        "QTabBar::tab { background: rgba(255,255,255,0.06); color: rgba(255,255,255,0.78); padding: 7px 14px; border-top-left-radius: 8px; border-top-right-radius: 8px; margin-right: 4px; font-weight: 600; font-size: 12px; }"
        "QTabBar::tab:selected { background: rgba(96,205,255,0.22); color: #FFFFFF; border: 1px solid rgba(96,205,255,0.45); border-bottom: none; }"
        "QTabBar::tab:hover:!selected { background: rgba(255,255,255,0.11); color: #FFFFFF; }"
    );

    const QString tblStyle =
        "QTableWidget { background-color: rgba(255,255,255,0.04); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.10); border-radius: 8px; font-size: 12px; gridline-color: rgba(255,255,255,0.05); }"
        "QTableWidget::item { padding: 4px 6px; }"
        "QTableWidget::item:selected { background-color: rgba(96,205,255,0.22); }"
        "QHeaderView::section { background-color: rgba(255,255,255,0.07); color: rgba(255,255,255,0.88); font-weight: 600; border: none; padding: 6px 8px; }";
    const QString inputStyle =
        "QLineEdit, QComboBox, QSpinBox { background-color: rgba(255,255,255,0.08); color: #FFFFFF; border: 1px solid rgba(96,205,255,0.32); border-radius: 7px; padding: 5px 9px; font-size: 12px; }";
    const QString primaryBtn =
        "QPushButton { background: #60CDFF; color: #061220; border: none; border-radius: 8px; padding: 7px 14px; font-weight: 700; font-size: 12px; }"
        "QPushButton:hover { background: #85DBFF; } QPushButton:disabled { background: #334155; color: #94A3B8; }";
    const QString secBtn =
        "QPushButton { background: rgba(255,255,255,0.09); color: #FFFFFF; border: 1px solid rgba(96,205,255,0.35); border-radius: 8px; padding: 6px 12px; font-weight: 600; font-size: 12px; }"
        "QPushButton:hover { background: rgba(96,205,255,0.24); }";

    // Лог операций + прогресс-бар (внизу)
    auto* optProgress = new QProgressBar(page);
    optProgress->setRange(0, 0);
    optProgress->setFixedHeight(5);
    optProgress->setTextVisible(false);
    optProgress->setVisible(false);
    optProgress->setStyleSheet("QProgressBar{background:rgba(255,255,255,0.08);border-radius:2px;}QProgressBar::chunk{background:#60CDFF;border-radius:2px;}");

    auto* logBox = new QTextEdit(page);
    logBox->setReadOnly(true);
    logBox->setMaximumHeight(110);
    logBox->setPlaceholderText("Журнал операций Stereo Optimaizer: здесь в реальном времени отображаются шаги копирования, проверки целостности и создания NTFS Junction.");
    logBox->setStyleSheet("QTextEdit{background:rgba(6,10,18,0.82);color:#CFE9FF;border:1px solid rgba(96,205,255,0.22);border-radius:8px;padding:6px 8px;font-family:Consolas,'Cascadia Mono',monospace;font-size:11px;}");

    auto appendLog = [logBox](const QString& msg) {
        QMetaObject::invokeMethod(logBox, [logBox, msg]() {
            logBox->append("[" + QDateTime::currentDateTime().toString("HH:mm:ss") + "] " + msg);
        }, Qt::QueuedConnection);
    };

    // =========================================================================
    // ВКЛАДКА 1: Папки Windows (Автосохранение на другой диск)
    // =========================================================================
    auto* kfTab = new QWidget(tabs);
    auto* kfL = new QVBoxLayout(kfTab);
    kfL->setContentsMargins(12, 10, 12, 10);
    kfL->setSpacing(8);

    auto* kfInfo = new QLabel(
        "Перенаправьте стандартные папки Windows на диск D:/E: через официальный API <b>SHSetKnownFolderPath</b>. "
        "Все новые загрузки браузеров, скриншоты и сохранённые документы начнут автоматически сохраняться туда, не забивая диск C:.",
        kfTab);
    kfInfo->setWordWrap(true);
    kfInfo->setStyleSheet("color:#B8CEE8;font-size:12px;");
    kfL->addWidget(kfInfo);

    auto* kfTargetRow = new QHBoxLayout();
    auto* kfTargetEdit = new QLineEdit(StereoOptimaizerEngine::loadSettings().defaultTargetDrive, kfTab);
    kfTargetEdit->setStyleSheet(inputStyle);
    kfTargetEdit->setPlaceholderText("Целевая базовая папка (например: D:\\ или E:\\UserData)");
    auto* kfBrowseBtn = new QPushButton("Обзор…", kfTab);
    kfBrowseBtn->setStyleSheet(secBtn);
    kfBrowseBtn->setCursor(Qt::PointingHandCursor);
    auto* kfMigrateBtn = new QPushButton("🚀 Перенести выбранные папки", kfTab);
    kfMigrateBtn->setStyleSheet(primaryBtn);
    kfMigrateBtn->setCursor(Qt::PointingHandCursor);
    kfTargetRow->addWidget(new QLabel("Куда переносить:", kfTab));
    kfTargetRow->addWidget(kfTargetEdit, 1);
    kfTargetRow->addWidget(kfBrowseBtn);
    kfTargetRow->addWidget(kfMigrateBtn);
    kfL->addLayout(kfTargetRow);

    auto* kfTable = new QTableWidget(kfTab);
    kfTable->setColumnCount(4);
    kfTable->setHorizontalHeaderLabels({"Выбор", "Папка Windows", "Текущий путь", "Статус"});
    kfTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    kfTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    kfTable->setColumnWidth(0, 56);
    kfTable->setColumnWidth(1, 145);
    kfTable->setColumnWidth(3, 130);
    kfTable->verticalHeader()->setVisible(false);
    kfTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    kfTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    kfTable->setStyleSheet(tblStyle);
    kfL->addWidget(kfTable, 1);

    auto kfData = std::make_shared<QVector<KnownFolderInfo>>();
    auto reloadKnownTable = [kfTable, kfData]() {
        *kfData = StereoOptimaizerEngine::scanKnownFolders();
        kfTable->setRowCount(0);
        for (int i = 0; i < kfData->size(); ++i) {
            const auto& f = (*kfData)[i];
            int r = kfTable->rowCount();
            kfTable->insertRow(r);
            auto* chk = new QTableWidgetItem();
            chk->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            chk->setCheckState(f.isOnSystemDrive ? Qt::Checked : Qt::Unchecked);
            auto* nameIt = new QTableWidgetItem(f.titleRu);
            auto* pathIt = new QTableWidgetItem(f.currentPath);
            auto* stIt = new QTableWidgetItem(f.isOnSystemDrive ? "На системном C:" : "✓ Уже перенесена");
            stIt->setForeground(f.isOnSystemDrive ? QColor("#FCE100") : QColor("#6CCB5F"));
            kfTable->setItem(r, 0, chk);
            kfTable->setItem(r, 1, nameIt);
            kfTable->setItem(r, 2, pathIt);
            kfTable->setItem(r, 3, stIt);
        }
    };
    reloadKnownTable();

    connect(kfBrowseBtn, &QPushButton::clicked, this, [this, kfTargetEdit]() {
        QString dir = QFileDialog::getExistingDirectory(this, "Выберите диск/папку для переноса папок Windows", kfTargetEdit->text());
        if (!dir.isEmpty()) kfTargetEdit->setText(QDir::toNativeSeparators(dir));
    });
    connect(kfMigrateBtn, &QPushButton::clicked, this, [this, kfTable, kfData, kfTargetEdit, kfMigrateBtn, optProgress, appendLog, reloadKnownTable, rebuildDriveCards]() {
        QVector<KnownFolderInfo> selected;
        for (int r = 0; r < kfTable->rowCount() && r < kfData->size(); ++r) {
            if (kfTable->item(r, 0) && kfTable->item(r, 0)->checkState() == Qt::Checked) {
                selected.append((*kfData)[r]);
            }
        }
        if (selected.isEmpty()) {
            QMessageBox::information(this, "Stereo Optimaizer", "Отметьте галочками хотя бы одну папку для переноса.");
            return;
        }
        const QString baseDst = kfTargetEdit->text().trimmed();
        if (!promptRestoreBeforeCriticalChange("Перенос системных папок Windows (Stereo Optimaizer)")) return;
        if (QMessageBox::question(this, "Перенос папок Windows",
                QString("Перенести выбранные папки (%1 шт.) в %2?\nФайлы будут скопированы через robocopy с проверкой целостности.").arg(selected.size()).arg(baseDst)) != QMessageBox::Yes) return;

        kfMigrateBtn->setEnabled(false);
        optProgress->setVisible(true);
        const OptimaizerSettings cfg = StereoOptimaizerEngine::loadSettings();
        std::thread([this, selected, baseDst, cfg, kfMigrateBtn, optProgress, appendLog, reloadKnownTable, rebuildDriveCards]() {
            int okCnt = 0;
            for (const auto& f : selected) {
                QString err;
                if (StereoOptimaizerEngine::migrateKnownFolder(f, baseDst, cfg, appendLog, &err)) ++okCnt;
            }
            QMetaObject::invokeMethod(this, [this, okCnt, total = selected.size(), kfMigrateBtn, optProgress, reloadKnownTable, rebuildDriveCards]() {
                kfMigrateBtn->setEnabled(true);
                optProgress->setVisible(false);
                reloadKnownTable();
                rebuildDriveCards();
                QMessageBox::information(this, "Stereo Optimaizer", QString("Перенос завершён: успешно %1 из %2 папок.").arg(okCnt).arg(total));
            }, Qt::QueuedConnection);
        }).detach();
    });
    tabs->addTab(kfTab, "📁 Папки Windows");

    // =========================================================================
    // ВКЛАДКА 2: Перенос тяжёлых папок и программ (NTFS Junction)
    // =========================================================================
    auto* jTab = new QWidget(tabs);
    auto* jL = new QVBoxLayout(jTab);
    jL->setContentsMargins(12, 10, 12, 10);
    jL->setSpacing(8);

    auto* jInfo = new QLabel(
        "Переносит любую тяжёлую папку (игры, модели ИИ, эмуляторы, кэш монтажа) с C: на D:/E: и оставляет на старом месте "
        "<b>NTFS Junction (mklink /J)</b> — программы не замечают переезда и работают как раньше. Системные папки Windows защищены.",
        jTab);
    jInfo->setWordWrap(true);
    jInfo->setStyleSheet("color:#B8CEE8;font-size:12px;");
    jL->addWidget(jInfo);

    auto* jPickRow = new QHBoxLayout();
    auto* jSrcEdit = new QLineEdit(jTab);
    jSrcEdit->setStyleSheet(inputStyle);
    jSrcEdit->setPlaceholderText("Откуда (напр.: C:\\LDPlayer или папка моделей ИИ)");
    auto* jSrcBtn = new QPushButton("Обзор…", jTab);
    jSrcBtn->setStyleSheet(secBtn);
    auto* jDstEdit = new QLineEdit(StereoOptimaizerEngine::loadSettings().defaultTargetDrive + "Programs\\", jTab);
    jDstEdit->setStyleSheet(inputStyle);
    jDstEdit->setPlaceholderText("Куда (напр.: D:\\Programs\\LDPlayer)");
    auto* jDstBtn = new QPushButton("Обзор…", jTab);
    jDstBtn->setStyleSheet(secBtn);
    auto* jMoveBtn = new QPushButton("🔗 Перенести + Junction", jTab);
    jMoveBtn->setStyleSheet(primaryBtn);
    jMoveBtn->setCursor(Qt::PointingHandCursor);
    jPickRow->addWidget(jSrcEdit, 1);
    jPickRow->addWidget(jSrcBtn);
    jPickRow->addWidget(new QLabel("→", jTab));
    jPickRow->addWidget(jDstEdit, 1);
    jPickRow->addWidget(jDstBtn);
    jPickRow->addWidget(jMoveBtn);
    jL->addLayout(jPickRow);

    auto* jSubRow = new QHBoxLayout();
    auto* jScanBtn = new QPushButton("🔍 Найти тяжёлые папки в корне C:", jTab);
    jScanBtn->setStyleSheet(secBtn);
    jScanBtn->setCursor(Qt::PointingHandCursor);
    auto* jSubLbl = new QLabel("Активные переносы NTFS Junction (можно вернуть обратно в 1 клик):", jTab);
    jSubLbl->setStyleSheet("color:#9BB4D4;font-size:11.5px;font-weight:600;");
    jSubRow->addWidget(jSubLbl, 1);
    jSubRow->addWidget(jScanBtn);
    jL->addLayout(jSubRow);

    auto* jTable = new QTableWidget(jTab);
    jTable->setColumnCount(5);
    jTable->setHorizontalHeaderLabels({"Папка", "Ссылка (откуда)", "Данные (куда)", "Статус", "Действие"});
    jTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    jTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    jTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    jTable->setColumnWidth(0, 120);
    jTable->setColumnWidth(3, 96);
    jTable->setColumnWidth(4, 105);
    jTable->verticalHeader()->setVisible(false);
    jTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    jTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    jTable->setStyleSheet(tblStyle);
    jL->addWidget(jTable, 1);

    auto reloadJunctions = std::make_shared<std::function<void()>>();
    *reloadJunctions = [this, jTable, optProgress, appendLog, rebuildDriveCards, reloadJunctions]() {
        const auto recs = StereoOptimaizerEngine::loadJunctionRecords();
        jTable->setRowCount(0);
        for (const auto& r : recs) {
            int row = jTable->rowCount();
            jTable->insertRow(row);
            jTable->setItem(row, 0, new QTableWidgetItem(r.label));
            jTable->setItem(row, 1, new QTableWidgetItem(r.sourcePath));
            jTable->setItem(row, 2, new QTableWidgetItem(r.targetPath));
            auto* stIt = new QTableWidgetItem(r.junctionValid ? "● Связь ОК" : "⚠ Проверить");
            stIt->setForeground(r.junctionValid ? QColor("#6CCB5F") : QColor("#FCE100"));
            jTable->setItem(row, 3, stIt);

            auto* restBtn = new QPushButton("↩ Вернуть", jTable);
            restBtn->setCursor(Qt::PointingHandCursor);
            restBtn->setStyleSheet("QPushButton{background:rgba(255,190,80,0.18);color:#FFE2A8;border:1px solid rgba(255,190,80,0.45);border-radius:6px;padding:3px 8px;font-size:11px;font-weight:600;}QPushButton:hover{background:rgba(255,190,80,0.34);}");
            connect(restBtn, &QPushButton::clicked, this, [this, r, optProgress, appendLog, rebuildDriveCards, reloadJunctions]() {
                if (QMessageBox::question(this, "Вернуть папку обратно",
                        QString("Снять Junction и вернуть данные из %1 обратно в %2?").arg(r.targetPath, r.sourcePath)) != QMessageBox::Yes) return;
                optProgress->setVisible(true);
                const OptimaizerSettings cfg = StereoOptimaizerEngine::loadSettings();
                std::thread([this, r, cfg, optProgress, appendLog, rebuildDriveCards, reloadJunctions]() {
                    QString err;
                    bool ok = StereoOptimaizerEngine::restoreJunctionFolder(r, cfg, appendLog, &err);
                    QMetaObject::invokeMethod(this, [this, ok, err, optProgress, rebuildDriveCards, reloadJunctions]() {
                        optProgress->setVisible(false);
                        (*reloadJunctions)();
                        rebuildDriveCards();
                        if (!ok) QMessageBox::warning(this, "Stereo Optimaizer", err);
                    }, Qt::QueuedConnection);
                }).detach();
            });
            jTable->setCellWidget(row, 4, restBtn);
        }
    };
    (*reloadJunctions)();

    connect(jSrcBtn, &QPushButton::clicked, this, [this, jSrcEdit, jDstEdit]() {
        QString dir = QFileDialog::getExistingDirectory(this, "Выберите папку для переноса", "C:\\");
        if (!dir.isEmpty()) {
            jSrcEdit->setText(QDir::toNativeSeparators(dir));
            const QString base = StereoOptimaizerEngine::loadSettings().defaultTargetDrive + "Programs\\";
            jDstEdit->setText(QDir::toNativeSeparators(base + QFileInfo(dir).fileName()));
        }
    });
    connect(jDstBtn, &QPushButton::clicked, this, [this, jDstEdit]() {
        QString dir = QFileDialog::getExistingDirectory(this, "Выберите целевую папку", jDstEdit->text());
        if (!dir.isEmpty()) jDstEdit->setText(QDir::toNativeSeparators(dir));
    });
    connect(jScanBtn, &QPushButton::clicked, this, [this, jScanBtn, jSrcEdit, jDstEdit, appendLog]() {
        jScanBtn->setEnabled(false);
        jScanBtn->setText("⏳ Сканирую C:\\…");
        std::thread([this, jScanBtn, jSrcEdit, jDstEdit, appendLog]() {
            auto found = StereoOptimaizerEngine::scanHeavyFoldersOnSystemDrive(0.3);
            QMetaObject::invokeMethod(this, [this, found, jScanBtn, jSrcEdit, jDstEdit, appendLog]() {
                jScanBtn->setEnabled(true);
                jScanBtn->setText("🔍 Найти тяжёлые папки в корне C:");
                if (found.isEmpty()) {
                    appendLog("Тяжёлых незащищённых папок (>0.3 ГБ) в корне C:\\ не найдено.");
                    return;
                }
                QStringList items;
                for (const auto& c : found) {
                    items << (c.isAlreadyJunction
                        ? QString("%1  [уже NTFS Junction]").arg(c.path)
                        : QString("%1  (~%2 ГБ)").arg(c.path).arg(c.sizeGb, 0, 'f', 2));
                }
                bool ok = false;
                QString picked = QInputDialog::getItem(this, "Тяжёлые папки на C:\\", "Выберите папку для подстановки в перенос:", items, 0, false, &ok);
                if (ok && !picked.isEmpty()) {
                    QString pathOnly = picked.section("  ", 0, 0).trimmed();
                    jSrcEdit->setText(pathOnly);
                    jDstEdit->setText(QDir::toNativeSeparators(StereoOptimaizerEngine::loadSettings().defaultTargetDrive + "Programs\\" + QFileInfo(pathOnly).fileName()));
                }
            }, Qt::QueuedConnection);
        }).detach();
    });
    connect(jMoveBtn, &QPushButton::clicked, this, [this, jSrcEdit, jDstEdit, jMoveBtn, optProgress, appendLog, rebuildDriveCards, reloadJunctions]() {
        const QString src = jSrcEdit->text().trimmed();
        const QString dst = jDstEdit->text().trimmed();
        if (src.isEmpty() || dst.isEmpty()) {
            QMessageBox::warning(this, "Stereo Optimaizer", "Укажите исходную и целевую папки.");
            return;
        }
        if (!promptRestoreBeforeCriticalChange("Перенос папки с NTFS Junction (Stereo Optimaizer)")) return;
        if (QMessageBox::question(this, "Перенос с NTFS Junction",
                QString("Перенести:\n%1\n→ %2\n\nПеред переносом закройте программу, которая использует эту папку. Продолжить?").arg(src, dst)) != QMessageBox::Yes) return;

        jMoveBtn->setEnabled(false);
        optProgress->setVisible(true);
        const OptimaizerSettings cfg = StereoOptimaizerEngine::loadSettings();
        std::thread([this, src, dst, cfg, jMoveBtn, optProgress, appendLog, rebuildDriveCards, reloadJunctions]() {
            QString err;
            bool ok = StereoOptimaizerEngine::moveFolderWithJunction(src, dst, cfg, appendLog, &err);
            QMetaObject::invokeMethod(this, [this, ok, err, jMoveBtn, optProgress, rebuildDriveCards, reloadJunctions]() {
                jMoveBtn->setEnabled(true);
                optProgress->setVisible(false);
                (*reloadJunctions)();
                rebuildDriveCards();
                if (ok) QMessageBox::information(this, "Stereo Optimaizer", "Папка успешно перенесена и связана через NTFS Junction!");
                else QMessageBox::warning(this, "Stereo Optimaizer", err);
            }, Qt::QueuedConnection);
        }).detach();
    });
    tabs->addTab(jTab, "🔗 Перенос (NTFS Junction)");

    // =========================================================================
    // ВКЛАДКА 3: Умная раскладка установщиков и очистка дубликатов
    // =========================================================================
    auto* orgTab = new QWidget(tabs);
    auto* orgL = new QVBoxLayout(orgTab);
    orgL->setContentsMargins(12, 10, 12, 10);
    orgL->setSpacing(10);

    auto* orgDesc = new QLabel(
        "Автоматически находит скачанные установщики (<code>.exe</code>, <code>.msi</code>), переносит их в отдельную папку на другом диске "
        "и аккуратно удаляет пронумерованные дубликаты вроде <code>setup (1).exe</code>, если оригинал уже сохранён.",
        orgTab);
    orgDesc->setWordWrap(true);
    orgDesc->setStyleSheet("color:#B8CEE8;font-size:12px;");
    orgL->addWidget(orgDesc);

    QString dlPath;
    for (const auto& f : StereoOptimaizerEngine::scanKnownFolders()) {
        if (f.id == "Downloads") dlPath = f.currentPath;
    }
    auto* orgForm = new QFormLayout();
    auto* orgSrcEdit = new QLineEdit(dlPath, orgTab);
    orgSrcEdit->setStyleSheet(inputStyle);
    auto* orgDstEdit = new QLineEdit(StereoOptimaizerEngine::loadSettings().installersTargetDir, orgTab);
    orgDstEdit->setStyleSheet(inputStyle);
    orgForm->addRow("Папка-источник (Загрузки):", orgSrcEdit);
    orgForm->addRow("Куда складывать .exe / .msi:", orgDstEdit);
    orgL->addLayout(orgForm);

    auto* orgBtns = new QHBoxLayout();
    auto* orgDryBtn = new QPushButton("👁 Предпросмотр (без изменений)", orgTab);
    orgDryBtn->setStyleSheet(secBtn);
    orgDryBtn->setCursor(Qt::PointingHandCursor);
    auto* orgRunBtn = new QPushButton("🗂 Выполнить раскладку", orgTab);
    orgRunBtn->setStyleSheet(primaryBtn);
    orgRunBtn->setCursor(Qt::PointingHandCursor);
    orgBtns->addWidget(orgDryBtn);
    orgBtns->addWidget(orgRunBtn);
    orgBtns->addStretch();
    orgL->addLayout(orgBtns);
    orgL->addStretch();

    auto runOrg = [this, orgSrcEdit, orgDstEdit, optProgress, appendLog, rebuildDriveCards](bool dryRun) {
        optProgress->setVisible(true);
        const QString src = orgSrcEdit->text().trimmed();
        const QString dst = orgDstEdit->text().trimmed();
        const OptimaizerSettings cfg = StereoOptimaizerEngine::loadSettings();
        std::thread([this, src, dst, dryRun, cfg, optProgress, appendLog, rebuildDriveCards]() {
            QString sum;
            StereoOptimaizerEngine::organizeFiles(src, dst, dryRun, cfg, appendLog, &sum);
            QMetaObject::invokeMethod(this, [this, sum, optProgress, rebuildDriveCards]() {
                optProgress->setVisible(false);
                rebuildDriveCards();
                QMessageBox::information(this, "Stereo Optimaizer", sum);
            }, Qt::QueuedConnection);
        }).detach();
    };
    connect(orgDryBtn, &QPushButton::clicked, this, [runOrg]() { runOrg(true); });
    connect(orgRunBtn, &QPushButton::clicked, this, [runOrg]() { runOrg(false); });
    tabs->addTab(orgTab, "🗂 Раскладка и дубликаты");

    // =========================================================================
    // ВКЛАДКА 4: Расширенные настройки Stereo Optimaizer
    // =========================================================================
    auto* advTab = new QWidget(tabs);
    auto* advL = new QVBoxLayout(advTab);
    advL->setContentsMargins(14, 10, 14, 10);
    advL->setSpacing(9);

    OptimaizerSettings initCfg = StereoOptimaizerEngine::loadSettings();
    auto* advForm = new QFormLayout();
    advForm->setSpacing(8);

    auto* advDriveCombo = new QComboBox(advTab);
    advDriveCombo->setStyleSheet(inputStyle);
    for (const auto& d : StereoOptimaizerEngine::scanDrives()) {
        advDriveCombo->addItem(QString("%1 (%2 — свободно %3 ГБ)").arg(d.rootPath, d.volumeLabel).arg(d.freeGb, 0, 'f', 1), d.rootPath);
    }
    int curDrvIdx = advDriveCombo->findData(initCfg.defaultTargetDrive);
    if (curDrvIdx >= 0) advDriveCombo->setCurrentIndex(curDrvIdx);

    auto* advInstEdit = new QLineEdit(initCfg.installersTargetDir, advTab);
    advInstEdit->setStyleSheet(inputStyle);

    auto* advThreadsSpin = new QSpinBox(advTab);
    advThreadsSpin->setRange(1, 16);
    advThreadsSpin->setValue(initCfg.robocopyThreads);
    advThreadsSpin->setStyleSheet(inputStyle);

    auto* advReserveSpin = new QSpinBox(advTab);
    advReserveSpin->setRange(1, 100);
    advReserveSpin->setSuffix(" ГБ");
    advReserveSpin->setValue(initCfg.minFreeSpaceReserveGb);
    advReserveSpin->setStyleSheet(inputStyle);

    advForm->addRow("Целевой диск по умолчанию:", advDriveCombo);
    advForm->addRow("Папка для установщиков (.exe/.msi):", advInstEdit);
    advForm->addRow("Потоки копирования robocopy (/MT):", advThreadsSpin);
    advForm->addRow("Страховочный запас свободного места:", advReserveSpin);
    advL->addLayout(advForm);

    auto* chkUseJunc = new QCheckBox("Создавать NTFS Junction после переноса (отключите для режима «Только резервная копия»)", advTab);
    chkUseJunc->setChecked(initCfg.useJunction);
    auto* chkCleanKnown = new QCheckBox("Удалять перенесённые файлы со старого пути C: после успешного перенаправления папок Windows", advTab);
    chkCleanKnown->setChecked(initCfg.removeSourceAfterKnownMove);
    auto* chkDelDups = new QCheckBox("Автоматически удалять пронумерованные дубликаты вроде «setup (1).exe» при раскладке", advTab);
    chkDelDups->setChecked(initCfg.removeNumberedDuplicates);
    auto* chkRollback = new QCheckBox("Автооткат копии, если часть исходных файлов заблокирована запущенной программой", advTab);
    chkRollback->setChecked(initCfg.rollbackOnLock);
    for (auto* c : {chkUseJunc, chkCleanKnown, chkDelDups, chkRollback}) {
        c->setStyleSheet("color:#EAF2FF;font-size:12px;");
        advL->addWidget(c);
    }

    auto* protLbl = new QLabel("Защищённые системные пути (нельзя переносить): " + initCfg.protectedPaths.join(", "), advTab);
    protLbl->setWordWrap(true);
    protLbl->setStyleSheet("color:#8BA3C0;font-size:11px;");
    advL->addWidget(protLbl);

    auto* advSaveBtn = new QPushButton("💾 Сохранить расширенные настройки", advTab);
    advSaveBtn->setStyleSheet(primaryBtn);
    advSaveBtn->setCursor(Qt::PointingHandCursor);
    connect(advSaveBtn, &QPushButton::clicked, this, [this, advDriveCombo, advInstEdit, advThreadsSpin, advReserveSpin, chkUseJunc, chkCleanKnown, chkDelDups, chkRollback, kfTargetEdit, orgDstEdit, appendLog]() {
        OptimaizerSettings s = StereoOptimaizerEngine::loadSettings();
        if (advDriveCombo->currentIndex() >= 0) s.defaultTargetDrive = advDriveCombo->currentData().toString();
        s.installersTargetDir = advInstEdit->text().trimmed();
        s.robocopyThreads = advThreadsSpin->value();
        s.minFreeSpaceReserveGb = advReserveSpin->value();
        s.useJunction = chkUseJunc->isChecked();
        s.removeSourceAfterKnownMove = chkCleanKnown->isChecked();
        s.removeNumberedDuplicates = chkDelDups->isChecked();
        s.rollbackOnLock = chkRollback->isChecked();
        StereoOptimaizerEngine::saveSettings(s);
        kfTargetEdit->setText(s.defaultTargetDrive);
        orgDstEdit->setText(s.installersTargetDir);
        appendLog("✓ Расширенные настройки Stereo Optimaizer сохранены.");
        QMessageBox::information(this, "Stereo Optimaizer", "Расширенные настройки сохранены!");
    });
    advL->addWidget(advSaveBtn, 0, Qt::AlignLeft);
    advL->addStretch();

    // Новые расширенные вкладки Stereo Partition Disk
    auto* partTools = new StereoPartitionManagersWidget(page);
    auto* healthWidget = new StereoDiskHealthWidget(page);
    auto jumpToStereoTree = [this](const QString& rootPath) {
        switchTab(15);
        if (m_stereoTreeWidget && !rootPath.isEmpty()) {
            m_stereoTreeWidget->startScan(rootPath);
        }
    };
    connect(partTools, &StereoPartitionManagersWidget::openDriveInTreeRequested, this, jumpToStereoTree);
    connect(healthWidget, &StereoDiskHealthWidget::openDriveInTreeRequested, this, jumpToStereoTree);

    tabs->insertTab(0, partTools->createVolumesTab(), "💽 Тома и разделы");
    tabs->insertTab(1, healthWidget, "🩺 S.M.A.R.T. и тесты (CrystalDisk / Acronis)");
    tabs->insertTab(2, partTools->createOsAndUsbTab(), "🚀 Перенос ОС и USB");
    tabs->insertTab(3, partTools->createDuplicatesAiTab(), "🔍 Дубликаты (SHA-256 + ИИ)");
    tabs->addTab(advTab, "⚙ Расширенные настройки");
    tabs->setCurrentIndex(0);

    connect(refreshDrivesBtn, &QAbstractButton::clicked, this, [rebuildDriveCards, reloadKnownTable, reloadJunctions, appendLog]() {
        rebuildDriveCards();
        reloadKnownTable();
        (*reloadJunctions)();
        appendLog("Данные о дисках, папках Windows и Junction-ссылках обновлены.");
    });

    root->addWidget(tabs, 1);
    root->addWidget(optProgress);
    root->addWidget(logBox);
    return page;
}

void MainWindow::restartAsAdministrator() {
    const QString exePath = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    const QString workDir = QDir::toNativeSeparators(QCoreApplication::applicationDirPath());
    HINSTANCE res = ShellExecuteW(
        reinterpret_cast<HWND>(winId()),
        L"runas",
        exePath.toStdWString().c_str(),
        L"",
        workDir.toStdWString().c_str(),
        SW_SHOWNORMAL
    );
    if (reinterpret_cast<INT_PTR>(res) > 32) {
        qApp->quit();
    } else {
        QMessageBox::information(this, "Права администратора",
            "Запрос прав администратора был отменён пользователем.");
    }
}

void MainWindow::showFirstRunDisclaimerAndRestorePrompt() {
    QSettings st("StereoTipLab", "StereoTweaker");
    const bool discAccepted = st.value("App/DisclaimerAcceptedV1", false).toBool();
    const bool exclOffered = st.value("App/DefenderExclOfferedV1", false).toBool();
    if (discAccepted && exclOffered) return;

    if (discAccepted && !exclOffered) {
        st.setValue("App/DefenderExclOfferedV1", true);
        st.sync();
        QMessageBox box(this);
        box.setWindowTitle("🛡 Защита StereoTweaker от ложных срабатываний антивируса");
        box.setIcon(QMessageBox::Information);
        box.setText("<b>Добавить папку StereoTweaker Win2027 в исключения Защитника Windows?</b>");
        box.setInformativeText(
            "Программы для тонкой настройки реестра и служб иногда ошибочно помечаются антивирусом.\n"
            "Вы можете добавить папку программы в исключения прямо сейчас:\n" +
            QDir::toNativeSeparators(QCoreApplication::applicationDirPath()));
        QPushButton* addBtn = box.addButton("🛡 Добавить папку в исключения", QMessageBox::AcceptRole);
        QPushButton* adminBtn = !SystemTweaks::isRunningAsAdmin()
            ? box.addButton("Перезапустить от админа", QMessageBox::ActionRole)
            : nullptr;
        box.addButton("Позже", QMessageBox::RejectRole);
        box.exec();
        if (adminBtn && box.clickedButton() == adminBtn) {
            st.setValue("App/DefenderExclOfferedV1", false);
            st.sync();
            restartAsAdministrator();
        } else if (box.clickedButton() == addBtn) {
            QString msg;
            WindhawkBridge::addDefenderExclusionPath(QDir::toNativeSeparators(QCoreApplication::applicationDirPath()), &msg);
            QMessageBox::information(this, "Исключения Защитника Windows", msg);
        }
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle("StereoTweaker Win2027 — Предупреждение и защита системы");
    dlg.setMinimumWidth(540);
    dlg.setStyleSheet(
        "QDialog{background:#111722;color:#FFFFFF;}"
        "QLabel{color:#EAF4FF;background:transparent;border:none;}"
        "QCheckBox{color:#FFE082;font-size:12.5px;font-weight:600;spacing:8px;}"
        "QPushButton{border-radius:8px;padding:8px 16px;font-size:12.5px;font-weight:700;}"
    );
    auto* vl = new QVBoxLayout(&dlg);
    vl->setContentsMargins(20, 18, 20, 18);
    vl->setSpacing(12);

    auto* hdr = new QLabel("⚠ Внимание! Все изменения вы делаете на свой страх и риск", &dlg);
    hdr->setWordWrap(true);
    hdr->setStyleSheet("color:#FCE100;font-size:16px;font-weight:700;");
    vl->addWidget(hdr);

    auto* body = new QLabel(
        "StereoTweaker Win2027 управляет системными параметрами Windows 11 (реестр, службы, автозапуск, "
        "контекстное меню, перенос папок, очистка и моды интерфейса).\n\n"
        "Все изменения в системе вы выполняете на свой страх и риск. Автор программы не несёт ответственности "
        "за возможные сбои конфигурации.\n\n"
        "Перед началом работы настоятельно рекомендуется создать точку восстановления Windows — "
        "она позволит в любой момент безопасно откатить систему назад.",
        &dlg);
    body->setWordWrap(true);
    body->setStyleSheet("color:#D4E4F7;font-size:12.5px;line-height:1.4;");
    vl->addWidget(body);

    auto* chkCreate = new QCheckBox("🛡 Создать точку восстановления Windows прямо сейчас (рекомендуется)", &dlg);
    chkCreate->setChecked(SystemRestoreManager::isRunningAsAdmin());
    if (!SystemRestoreManager::isRunningAsAdmin()) {
        chkCreate->setToolTip("Для автоматического создания точки восстановления требуются права администратора.");
    }
    vl->addWidget(chkCreate);

    auto* chkExcl = new QCheckBox("🛡 Добавить папку программы в исключения Защитника Windows (чтобы антивирус не удалял программу)", &dlg);
    chkExcl->setChecked(SystemRestoreManager::isRunningAsAdmin());
    chkExcl->setStyleSheet("color:#9BF08E;font-size:12.5px;font-weight:600;spacing:8px;");
    vl->addWidget(chkExcl);

    auto* btnRow = new QHBoxLayout();
    auto* exitBtn = new QPushButton("Выйти из программы", &dlg);
    exitBtn->setCursor(Qt::PointingHandCursor);
    exitBtn->setStyleSheet("QPushButton{background:rgba(255,255,255,0.08);color:#CFD9E6;border:1px solid rgba(255,255,255,0.18);}QPushButton:hover{background:rgba(255,95,109,0.25);color:#FFFFFF;}");

    auto* adminFirstBtn = !SystemRestoreManager::isRunningAsAdmin()
        ? new QPushButton("🛡 Перезапустить от админа", &dlg)
        : nullptr;
    if (adminFirstBtn) {
        adminFirstBtn->setCursor(Qt::PointingHandCursor);
        adminFirstBtn->setStyleSheet("QPushButton{background:#FCE100;color:#001F2A;border:none;}QPushButton:hover{background:#FFF066;}");
        connect(adminFirstBtn, &QPushButton::clicked, &dlg, [this, &dlg]() {
            dlg.reject();
            restartAsAdministrator();
        });
    }

    auto* acceptBtn = new QPushButton("✓ Понимаю и принимаю риски", &dlg);
    acceptBtn->setCursor(Qt::PointingHandCursor);
    acceptBtn->setStyleSheet("QPushButton{background:#6CCB5F;color:#002107;border:none;}QPushButton:hover{background:#82DB76;}");

    btnRow->addWidget(exitBtn);
    if (adminFirstBtn) btnRow->addWidget(adminFirstBtn);
    btnRow->addStretch();
    btnRow->addWidget(acceptBtn);
    vl->addLayout(btnRow);

    connect(exitBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(acceptBtn, &QPushButton::clicked, &dlg, &QDialog::accept);

    if (dlg.exec() != QDialog::Accepted) {
        if (adminFirstBtn && !isVisible()) return;
        qApp->quit();
        return;
    }

    st.setValue("App/DisclaimerAcceptedV1", true);
    st.setValue("App/DefenderExclOfferedV1", true);
    st.sync();

    if (chkExcl->isChecked()) {
        QString exclMsg;
        WindhawkBridge::addDefenderExclusionPath(QDir::toNativeSeparators(QCoreApplication::applicationDirPath()), &exclMsg);
    }

    if (chkCreate->isChecked()) {
        if (!SystemRestoreManager::isRunningAsAdmin()) {
            QMessageBox::information(this, "Точка восстановления",
                "Для создания точки восстановления запустите StereoTweaker от имени администратора.\n"
                "Вы всегда можете создать её позже через кнопку «🛡 Восстановление» в верхней панели.");
            return;
        }
        if (m_headerRestoreBtn) {
            m_headerRestoreBtn->setText("⏳ Создание точки…");
            m_headerRestoreBtn->setEnabled(false);
        }
        std::thread([this]() {
            QString err;
            bool ok = SystemRestoreManager::createRestorePoint("StereoTweaker Win2027 — Первая точка", &err);
            QMetaObject::invokeMethod(this, [this, ok, err]() {
                if (m_headerRestoreBtn) {
                    m_headerRestoreBtn->setText("🛡 Восстановление");
                    m_headerRestoreBtn->setEnabled(true);
                }
                if (ok) {
                    m_sessionRestoreCreated = true;
                    if (m_translatorTray && m_translatorTray->isVisible()) {
                        m_translatorTray->showMessage("Точка восстановления создана",
                            "Начальная точка восстановления Windows успешно сохранена.",
                            QSystemTrayIcon::Information, 4000);
                    }
                } else {
                    QMessageBox::warning(this, "Точка восстановления",
                        "Не удалось создать начальную точку восстановления:\n" + err);
                }
            }, Qt::QueuedConnection);
        }).detach();
    }
}

bool MainWindow::promptRestoreBeforeCriticalChange(const QString& actionTitle) {
    if (m_sessionRestoreCreated || m_skipRestorePromptThisSession) return true;

    QDialog dlg(this);
    dlg.setWindowTitle("🛡 Создать точку восстановления?");
    dlg.setMinimumWidth(490);
    dlg.setStyleSheet(
        "QDialog{background:#111722;color:#FFFFFF;}"
        "QLabel{color:#EAF4FF;background:transparent;border:none;}"
        "QCheckBox{color:#CFE9FF;font-size:12px;spacing:6px;}"
        "QPushButton{border-radius:8px;padding:7px 14px;font-size:12px;font-weight:700;}"
    );
    auto* vl = new QVBoxLayout(&dlg);
    vl->setContentsMargins(18, 16, 18, 16);
    vl->setSpacing(10);

    auto* titleLbl = new QLabel("🛡 Критическое изменение системы", &dlg);
    titleLbl->setStyleSheet("color:#FCE100;font-size:15px;font-weight:700;");
    vl->addWidget(titleLbl);

    auto* infoLbl = new QLabel(
        QString("Вы собираетесь выполнить действие:\n<b>%1</b>\n\n"
                "Все изменения выполняются на ваш страх и риск. Создать точку восстановления Windows перед применением?").arg(actionTitle.toHtmlEscaped()),
        &dlg);
    infoLbl->setWordWrap(true);
    vl->addWidget(infoLbl);

    auto* statusLbl = new QLabel(&dlg);
    statusLbl->setStyleSheet("color:#60CDFF;font-size:12px;");
    statusLbl->setVisible(false);
    vl->addWidget(statusLbl);

    auto* skipChk = new QCheckBox("Не предлагать повторно в этой сессии", &dlg);
    vl->addWidget(skipChk);

    auto* row = new QHBoxLayout();
    auto* createAndRunBtn = new QPushButton("🛡 Создать точку и применить", &dlg);
    createAndRunBtn->setCursor(Qt::PointingHandCursor);
    createAndRunBtn->setStyleSheet("QPushButton{background:#6CCB5F;color:#002107;border:none;}QPushButton:hover{background:#82DB76;}");

    auto* runWithoutBtn = new QPushButton("Применить без точки", &dlg);
    runWithoutBtn->setCursor(Qt::PointingHandCursor);
    runWithoutBtn->setStyleSheet("QPushButton{background:rgba(255,255,255,0.10);color:#FFFFFF;border:1px solid rgba(255,255,255,0.22);}QPushButton:hover{background:rgba(96,205,255,0.24);}");

    auto* cancelBtn = new QPushButton("Отмена", &dlg);
    cancelBtn->setCursor(Qt::PointingHandCursor);
    cancelBtn->setStyleSheet("QPushButton{background:rgba(255,95,109,0.16);color:#FF99A4;border:1px solid rgba(255,95,109,0.38);}QPushButton:hover{background:rgba(255,95,109,0.28);color:#FFFFFF;}");

    row->addWidget(createAndRunBtn);
    row->addWidget(runWithoutBtn);
    row->addStretch();
    row->addWidget(cancelBtn);
    vl->addLayout(row);

    int decision = 0; // 0=cancel, 1=runWithout, 2=createAndRun
    connect(cancelBtn, &QPushButton::clicked, &dlg, [&]() { decision = 0; dlg.reject(); });
    connect(runWithoutBtn, &QPushButton::clicked, &dlg, [&]() { decision = 1; dlg.accept(); });
    connect(createAndRunBtn, &QPushButton::clicked, &dlg, [&]() {
        if (!SystemRestoreManager::isRunningAsAdmin()) {
            QMessageBox::warning(&dlg, "Требуются права администратора",
                "Для создания точки восстановления запустите StereoTweaker от имени администратора.");
            return;
        }
        createAndRunBtn->setEnabled(false);
        runWithoutBtn->setEnabled(false);
        cancelBtn->setEnabled(false);
        statusLbl->setVisible(true);
        statusLbl->setText("⏳ Создание точки восстановления Windows… (10–30 сек)");
        QApplication::processEvents();

        QString err;
        bool ok = SystemRestoreManager::createRestorePoint("StereoTweaker — Перед: " + actionTitle.left(50), &err);
        if (ok) {
            m_sessionRestoreCreated = true;
            decision = 2;
            dlg.accept();
        } else {
            createAndRunBtn->setEnabled(true);
            runWithoutBtn->setEnabled(true);
            cancelBtn->setEnabled(true);
            statusLbl->setStyleSheet("color:#FF99A4;font-size:12px;");
            statusLbl->setText("Ошибка создания точки: " + err);
        }
    });

    dlg.exec();
    if (skipChk->isChecked()) m_skipRestorePromptThisSession = true;
    return decision == 1 || decision == 2;
}

void MainWindow::openSystemRestoreDialog() {
    QDialog dlg(this);
    dlg.setWindowTitle("🛡 Восстановление системы и точки отката Windows");
    dlg.resize(820, 540);
    dlg.setStyleSheet(
        "QDialog{background:#111722;color:#FFFFFF;}"
        "QLabel{color:#EAF4FF;background:transparent;border:none;}"
        "QLineEdit{background:rgba(255,255,255,0.06);color:#FFFFFF;border:1px solid rgba(96,205,255,0.30);border-radius:7px;padding:6px 10px;font-size:12.5px;}"
        "QTableWidget{background:rgba(255,255,255,0.04);color:#EAF4FF;border:1px solid rgba(96,205,255,0.22);border-radius:8px;font-size:12.5px;}"
        "QHeaderView::section{background:rgba(96,205,255,0.14);color:#9FD8FF;border:none;padding:6px 8px;font-weight:700;}"
        "QPushButton{background:rgba(255,255,255,0.08);color:#FFFFFF;border:1px solid rgba(255,255,255,0.18);border-radius:7px;padding:6px 13px;font-size:12px;font-weight:600;}"
        "QPushButton:hover{background:rgba(96,205,255,0.24);}"
        "QPushButton:disabled{opacity:0.45;}"
    );
    auto* vl = new QVBoxLayout(&dlg);
    vl->setContentsMargins(16, 14, 16, 14);
    vl->setSpacing(10);

    auto* warnBanner = new QLabel(
        "⚠ Все изменения в системе вы выполняете на свой страх и риск. Создавайте точку восстановления перед "
        "изменением служб, реестра, переносом папок или удалением системных компонентов.",
        &dlg);
    warnBanner->setWordWrap(true);
    warnBanner->setStyleSheet("background:rgba(252,225,0,0.10);border:1px solid rgba(252,225,0,0.34);border-radius:8px;padding:8px 12px;color:#FFE082;font-size:12px;");
    vl->addWidget(warnBanner);

    auto* createRow = new QHBoxLayout();
    auto* descEdit = new QLineEdit(QString("StereoTweaker — %1").arg(QDateTime::currentDateTime().toString("dd.MM.yyyy HH:mm")), &dlg);
    descEdit->setPlaceholderText("Название новой точки восстановления...");
    auto* createBtn = new QPushButton("➕ Создать точку восстановления", &dlg);
    createBtn->setCursor(Qt::PointingHandCursor);
    createBtn->setStyleSheet("QPushButton{background:#6CCB5F;color:#002107;border:none;font-weight:700;}QPushButton:hover{background:#82DB76;}");
    createRow->addWidget(descEdit, 1);
    createRow->addWidget(createBtn);
    vl->addLayout(createRow);

    auto* tbl = new QTableWidget(&dlg);
    tbl->setColumnCount(4);
    tbl->setHorizontalHeaderLabels({"№", "Дата создания", "Описание точки восстановления", "Тип"});
    tbl->horizontalHeader()->setStretchLastSection(true);
    tbl->setColumnWidth(0, 56);
    tbl->setColumnWidth(1, 145);
    tbl->setColumnWidth(2, 410);
    tbl->setSelectionBehavior(QAbstractItemView::SelectRows);
    tbl->setSelectionMode(QAbstractItemView::SingleSelection);
    tbl->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tbl->verticalHeader()->setVisible(false);
    vl->addWidget(tbl, 1);

    auto* statusLbl = new QLabel("Загрузка списка точек восстановления Windows…", &dlg);
    statusLbl->setWordWrap(true);
    statusLbl->setStyleSheet("color:#60CDFF;font-size:12px;");
    vl->addWidget(statusLbl);

    auto* actionsRow = new QHBoxLayout();
    auto* refreshBtn = new QPushButton("↻ Обновить список", &dlg);
    auto* restoreBtn = new QPushButton("↩ Восстановить систему", &dlg);
    restoreBtn->setCursor(Qt::PointingHandCursor);
    restoreBtn->setStyleSheet("QPushButton{background:rgba(255,110,125,0.22);color:#FF99A4;border:1px solid rgba(255,110,125,0.48);font-weight:700;}QPushButton:hover{background:rgba(255,110,125,0.36);color:#FFFFFF;}");
    auto* wizardBtn = new QPushButton("🪟 Мастер Windows (rstrui)", &dlg);
    wizardBtn->setCursor(Qt::PointingHandCursor);
    auto* closeBtn = new QPushButton("Закрыть", &dlg);
    actionsRow->addWidget(refreshBtn);
    actionsRow->addWidget(restoreBtn);
    actionsRow->addWidget(wizardBtn);
    if (!SystemRestoreManager::isRunningAsAdmin()) {
        auto* adminRpBtn = new QPushButton("🛡 От админа", &dlg);
        adminRpBtn->setCursor(Qt::PointingHandCursor);
        adminRpBtn->setStyleSheet("QPushButton{background:#FCE100;color:#001F2A;border:none;font-weight:700;}");
        connect(adminRpBtn, &QPushButton::clicked, &dlg, [this, &dlg]() { dlg.reject(); restartAsAdministrator(); });
        actionsRow->addWidget(adminRpBtn);
    }
    actionsRow->addStretch();
    actionsRow->addWidget(closeBtn);
    vl->addLayout(actionsRow);

    auto alive = std::make_shared<bool>(true);
    QObject::connect(&dlg, &QObject::destroyed, [alive]() { *alive = false; });

    auto reloadPoints = [tbl, statusLbl, refreshBtn, alive]() {
        refreshBtn->setEnabled(false);
        statusLbl->setStyleSheet("color:#60CDFF;font-size:12px;");
        statusLbl->setText("⏳ Чтение точек восстановления Windows…");
        std::thread([tbl, statusLbl, refreshBtn, alive]() {
            QString err;
            auto pts = SystemRestoreManager::listRestorePoints(&err);
            QMetaObject::invokeMethod(qApp, [tbl, statusLbl, refreshBtn, alive, pts, err]() {
                if (!*alive) return;
                refreshBtn->setEnabled(true);
                tbl->setRowCount(pts.size());
                for (int i = 0; i < pts.size(); ++i) {
                    auto* numIt = new QTableWidgetItem(QString::number(pts[i].sequenceNumber));
                    numIt->setData(Qt::UserRole, pts[i].sequenceNumber);
                    tbl->setItem(i, 0, numIt);
                    tbl->setItem(i, 1, new QTableWidgetItem(pts[i].creationTime));
                    tbl->setItem(i, 2, new QTableWidgetItem(pts[i].description));
                    tbl->setItem(i, 3, new QTableWidgetItem(pts[i].restoreType));
                }
                if (!err.isEmpty()) {
                    statusLbl->setStyleSheet("color:#FF99A4;font-size:12px;");
                    statusLbl->setText(err);
                } else if (pts.isEmpty()) {
                    statusLbl->setStyleSheet("color:#FFE082;font-size:12px;");
                    statusLbl->setText("Точек восстановления пока нет. Нажмите «➕ Создать точку восстановления», чтобы создать первую точку.");
                } else {
                    statusLbl->setStyleSheet("color:#6CCB5F;font-size:12px;");
                    statusLbl->setText(QString("Найдено точек восстановления: %1. Выберите нужную строку и нажмите «↩ Восстановить систему».").arg(pts.size()));
                }
            }, Qt::QueuedConnection);
        }).detach();
    };

    connect(refreshBtn, &QPushButton::clicked, &dlg, reloadPoints);
    connect(createBtn, &QPushButton::clicked, &dlg, [this, descEdit, createBtn, statusLbl, reloadPoints, alive]() {
        const QString desc = descEdit->text().trimmed();
        createBtn->setEnabled(false);
        statusLbl->setStyleSheet("color:#60CDFF;font-size:12px;");
        statusLbl->setText("⏳ Создание точки восстановления Windows… Это может занять 10–30 секунд.");
        std::thread([this, desc, createBtn, statusLbl, reloadPoints, alive]() {
            QString err;
            bool ok = SystemRestoreManager::createRestorePoint(desc, &err);
            QMetaObject::invokeMethod(qApp, [this, ok, err, createBtn, statusLbl, reloadPoints, alive]() {
                if (!*alive) return;
                createBtn->setEnabled(true);
                if (ok) {
                    m_sessionRestoreCreated = true;
                    statusLbl->setStyleSheet("color:#6CCB5F;font-size:12px;font-weight:600;");
                    statusLbl->setText("✓ Точка восстановления успешно создана!");
                    reloadPoints();
                } else {
                    statusLbl->setStyleSheet("color:#FF99A4;font-size:12px;");
                    statusLbl->setText("Ошибка создания точки: " + err);
                }
            }, Qt::QueuedConnection);
        }).detach();
    });

    connect(restoreBtn, &QPushButton::clicked, &dlg, [&dlg, tbl, statusLbl]() {
        const int r = tbl->currentRow();
        if (r < 0 || !tbl->item(r, 0)) {
            QMessageBox::information(&dlg, "Восстановление системы", "Выберите точку восстановления в таблице выше.");
            return;
        }
        const int seq = tbl->item(r, 0)->data(Qt::UserRole).toInt();
        const QString desc = tbl->item(r, 2) ? tbl->item(r, 2)->text() : QString();
        const QString dt = tbl->item(r, 1) ? tbl->item(r, 1)->text() : QString();
        if (QMessageBox::warning(&dlg, "Подтверждение отката системы",
                QString("Восстановить Windows к точке #%1?\n\nОписание: %2\nДата: %3\n\n"
                        "Компьютер автоматически перезагрузится для выполнения отката. Сохраните все открытые документы перед продолжением!")
                    .arg(seq).arg(desc, dt),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
            return;
        }
        QString err;
        if (!SystemRestoreManager::restoreToPoint(seq, &err)) {
            statusLbl->setStyleSheet("color:#FF99A4;font-size:12px;");
            statusLbl->setText("Ошибка запуска отката: " + err);
            QMessageBox::warning(&dlg, "Восстановление системы", err + "\n\nВы можете воспользоваться кнопкой «Мастер Windows (rstrui)».");
        } else {
            statusLbl->setStyleSheet("color:#6CCB5F;font-size:12px;font-weight:600;");
            statusLbl->setText("Восстановление системы запущено — Windows выполнит перезагрузку.");
        }
    });

    connect(wizardBtn, &QPushButton::clicked, &dlg, []() { SystemRestoreManager::openWindowsRestoreWizard(); });
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);

    reloadPoints();
    dlg.exec();
}

static bool parseQtKeySequenceToWin32(const QString& seqStr, UINT& modsOut, UINT& vkOut) {
    modsOut = 0;
    vkOut = 0;
    QKeySequence ks(seqStr);
    if (ks.isEmpty()) return false;
    const QKeyCombination kc = ks[0];
    const Qt::KeyboardModifiers m = kc.keyboardModifiers();
    if (m & Qt::AltModifier) modsOut |= MOD_ALT;
    if (m & Qt::ControlModifier) modsOut |= MOD_CONTROL;
    if (m & Qt::ShiftModifier) modsOut |= MOD_SHIFT;
    if (m & Qt::MetaModifier) modsOut |= MOD_WIN;
    const int k = kc.key();
    if (k >= Qt::Key_A && k <= Qt::Key_Z) {
        vkOut = static_cast<UINT>('A' + (k - Qt::Key_A));
    } else if (k >= Qt::Key_0 && k <= Qt::Key_9) {
        vkOut = static_cast<UINT>('0' + (k - Qt::Key_0));
    } else if (k >= Qt::Key_F1 && k <= Qt::Key_F12) {
        vkOut = static_cast<UINT>(VK_F1 + (k - Qt::Key_F1));
    } else {
        switch (k) {
        case Qt::Key_Space: vkOut = VK_SPACE; break;
        case Qt::Key_Insert: vkOut = VK_INSERT; break;
        case Qt::Key_Delete: vkOut = VK_DELETE; break;
        case Qt::Key_Home: vkOut = VK_HOME; break;
        case Qt::Key_End: vkOut = VK_END; break;
        case Qt::Key_PageUp: vkOut = VK_PRIOR; break;
        case Qt::Key_PageDown: vkOut = VK_NEXT; break;
        default: return false;
        }
    }
    return modsOut != 0 && vkOut != 0;
}

class GlobalHotkeyEventFilter : public QAbstractNativeEventFilter {
public:
    explicit GlobalHotkeyEventFilter(std::function<void(int)> cb) : m_cb(std::move(cb)) {}
    bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override {
        if (eventType == "windows_generic_MSG" || eventType == "windows_dispatcher_MSG") {
            MSG* msg = static_cast<MSG*>(message);
            if (msg && msg->message == WM_HOTKEY) {
                const int id = static_cast<int>(msg->wParam);
                if (id >= 0x7100 && id < 0x7180) {
                    if (m_cb) m_cb(id - 0x7100);
                    if (result) *result = 0;
                    return true;
                }
            }
        }
        return false;
    }
private:
    std::function<void(int)> m_cb;
};

void MainWindow::registerContextHotkeys(QString* errorOut) {
    if (!m_hotkeyEventFilter) {
        m_hotkeyEventFilter = new GlobalHotkeyEventFilter([this](int idx) {
            executeContextHotkey(idx);
        });
        qApp->installNativeEventFilter(m_hotkeyEventFilter);
    }

    for (int id = 0x7100; id < 0x7180; ++id) {
        UnregisterHotKey(nullptr, id);
    }

    QSettings st("StereoTipLab", "StereoTweaker");
    const QString rawJson = st.value("ContextHotkeys/BindingsJson").toString();
    m_ctxHotkeys.clear();
    if (!rawJson.isEmpty()) {
        QJsonDocument doc = QJsonDocument::fromJson(rawJson.toUtf8());
        if (doc.isArray()) {
            for (const QJsonValue& v : doc.array()) {
                QJsonObject o = v.toObject();
                ContextHotkeyBinding b;
                b.entryKey = o["entryKey"].toString();
                b.title = o["title"].toString();
                b.command = o["command"].toString();
                b.sequence = o["sequence"].toString();
                if (!b.sequence.isEmpty()) m_ctxHotkeys.append(b);
            }
        }
    }

    QStringList failed;
    for (int i = 0; i < m_ctxHotkeys.size() && i < 120; ++i) {
        UINT mods = 0, vk = 0;
        if (parseQtKeySequenceToWin32(m_ctxHotkeys[i].sequence, mods, vk)) {
            if (!RegisterHotKey(nullptr, 0x7100 + i, mods | MOD_NOREPEAT, vk)) {
                failed << m_ctxHotkeys[i].sequence;
            }
        } else {
            failed << m_ctxHotkeys[i].sequence;
        }
    }
    if (errorOut && !failed.isEmpty()) {
        *errorOut = QString("Сочетание %1 занято системой или другой программой — выберите другое (например Alt+Shift+C).").arg(failed.join(", "));
    }
}

bool MainWindow::nativeEvent(const QByteArray& eventType, void* message, qintptr* result) {
    return QMainWindow::nativeEvent(eventType, message, result);
}

static QString grabSelectedPathViaCtrlC() {
    // Ждём до 180 мс пока пользователь отпустит Alt/Shift, затем посылаем Ctrl+C и читаем CF_HDROP
    for (int t = 0; t < 18; ++t) {
        if (!(GetAsyncKeyState(VK_MENU) & 0x8000) && !(GetAsyncKeyState(VK_SHIFT) & 0x8000)) break;
        Sleep(10);
    }
    // Сохраняем текущий текст буфера обмена на случай, если в буфере был текст для быстрого переименования
    QString savedText;
    if (OpenClipboard(nullptr)) {
        if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
            if (const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(h))) {
                savedText = QString::fromWCharArray(p);
                GlobalUnlock(h);
            }
        }
        CloseClipboard();
    }

    INPUT inp[6] = {};
    // Отпускаем Alt/Shift на всякий случай, затем Ctrl+C
    inp[0].type = INPUT_KEYBOARD; inp[0].ki.wVk = VK_MENU;    inp[0].ki.dwFlags = KEYEVENTF_KEYUP;
    inp[1].type = INPUT_KEYBOARD; inp[1].ki.wVk = VK_SHIFT;   inp[1].ki.dwFlags = KEYEVENTF_KEYUP;
    inp[2].type = INPUT_KEYBOARD; inp[2].ki.wVk = VK_CONTROL; inp[2].ki.dwFlags = 0;
    inp[3].type = INPUT_KEYBOARD; inp[3].ki.wVk = 'C';        inp[3].ki.dwFlags = 0;
    inp[4].type = INPUT_KEYBOARD; inp[4].ki.wVk = 'C';        inp[4].ki.dwFlags = KEYEVENTF_KEYUP;
    inp[5].type = INPUT_KEYBOARD; inp[5].ki.wVk = VK_CONTROL; inp[5].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(6, inp, sizeof(INPUT));
    Sleep(90);

    QString foundPath;
    if (OpenClipboard(nullptr)) {
        if (HANDLE hDrop = GetClipboardData(CF_HDROP)) {
            wchar_t fileBuf[MAX_PATH * 2] = {};
            if (DragQueryFileW(static_cast<HDROP>(hDrop), 0, fileBuf, MAX_PATH * 2) > 0) {
                foundPath = QString::fromWCharArray(fileBuf);
            }
        }
        // Восстанавливаем исходный текст в буфере, чтобы не сломать --quick-rename / --replace-from-clip
        if (!savedText.isEmpty()) {
            EmptyClipboard();
            std::wstring ws = savedText.toStdWString();
            HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, (ws.size() + 1) * sizeof(wchar_t));
            if (hMem) {
                void* dst = GlobalLock(hMem);
                if (dst) { memcpy(dst, ws.c_str(), (ws.size() + 1) * sizeof(wchar_t)); GlobalUnlock(hMem); SetClipboardData(CF_UNICODETEXT, hMem); }
                else GlobalFree(hMem);
            }
        }
        CloseClipboard();
    }
    return foundPath;
}

void MainWindow::executeContextHotkey(int hotkeyIndex) {
    if (hotkeyIndex < 0 || hotkeyIndex >= m_ctxHotkeys.size()) return;
    const ContextHotkeyBinding hk = m_ctxHotkeys[hotkeyIndex];

    const HWND fg = GetForegroundWindow();
    const qulonglong fgVal = reinterpret_cast<qulonglong>(fg);
    const QString exeSelf = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());

    std::thread([this, hk, fgVal, exeSelf]() {
        const QString cmdLower = hk.command.toLower();
        if (cmdLower.contains("--clear-clipboard")) {
            QMetaObject::invokeMethod(qApp, [this, hk]() {
                QApplication::clipboard()->clear();
                if (m_translatorTray && m_translatorTray->isVisible())
                    m_translatorTray->showMessage("Stereo Context", "Буфер обмена очищен (" + hk.sequence + ")", QSystemTrayIcon::Information, 1800);
            }, Qt::QueuedConnection);
            return;
        }
        if (cmdLower.contains("--toggle-hidden") || cmdLower.contains("--restart-explorer") || cmdLower.contains("--kill-hung")) {
            QString flag = cmdLower.contains("--toggle-hidden") ? "--toggle-hidden"
                         : (cmdLower.contains("--restart-explorer") ? "--restart-explorer" : "--kill-hung");
            QProcess::startDetached(exeSelf, {flag});
            return;
        }

        // 1. Сначала пробуем получить выделенный файл/папку через CF_HDROP (работает и в Проводнике с вкладками Win 11, и на Рабочем столе!)
        QString selectedPath = grabSelectedPathViaCtrlC();

        // 2. Резервный вариант через Shell.Application (если окно не отреагировало на Ctrl+C)
        if (selectedPath.isEmpty()) {
            QProcess p;
            const QString ps = QString(
                "[Console]::OutputEncoding=[System.Text.Encoding]::UTF8;"
                "$sh=New-Object -ComObject Shell.Application;"
                "$out='';"
                "foreach($w in $sh.Windows()){"
                "  if([uint64]$w.HWND -eq %1){"
                "    $sel=$w.Document.SelectedItems();"
                "    if($sel -and $sel.Count -gt 0){ $out=$sel.Item(0).Path; break }"
                "    if($w.Document.Folder){ $out=$w.Document.Folder.Self.Path; break }"
                "  }"
                "}"
                "if(-not $out){"
                "  foreach($w in $sh.Windows()){"
                "    $sel=$w.Document.SelectedItems();"
                "    if($sel -and $sel.Count -gt 0){ $out=$sel.Item(0).Path; break }"
                "  }"
                "}"
                "Write-Output $out"
            ).arg(fgVal);
            p.start("powershell.exe", {"-NoProfile", "-NonInteractive", "-WindowStyle", "Hidden", "-Command", ps});
            if (p.waitForFinished(3000)) {
                selectedPath = QString::fromUtf8(p.readAllStandardOutput()).trimmed();
            }
        }

        if (cmdLower.contains("--copy-name") || hk.title.contains("Копировать имя", Qt::CaseInsensitive)) {
            if (!selectedPath.isEmpty()) {
                QString name = QFileInfo(selectedPath).fileName();
                if (name.isEmpty()) name = selectedPath;
                QMetaObject::invokeMethod(qApp, [this, name, hk]() {
                    QApplication::clipboard()->setText(name);
                    if (m_translatorTray && m_translatorTray->isVisible())
                        m_translatorTray->showMessage("Скопировано (" + hk.sequence + ")", name, QSystemTrayIcon::Information, 2000);
                }, Qt::QueuedConnection);
            }
            return;
        }
        if (cmdLower.contains("--copy-path") || hk.title.contains("Копировать путь", Qt::CaseInsensitive)) {
            if (!selectedPath.isEmpty()) {
                QMetaObject::invokeMethod(qApp, [this, selectedPath, hk]() {
                    QApplication::clipboard()->setText(selectedPath);
                    if (m_translatorTray && m_translatorTray->isVisible())
                        m_translatorTray->showMessage("Путь скопирован (" + hk.sequence + ")", selectedPath, QSystemTrayIcon::Information, 2000);
                }, Qt::QueuedConnection);
            }
            return;
        }
        if ((cmdLower.contains("--quick-rename") || hk.title.contains("Быстро переименовать", Qt::CaseInsensitive)) && !selectedPath.isEmpty()) {
            QProcess::startDetached(exeSelf, {"--quick-rename", selectedPath});
            return;
        }
        if ((cmdLower.contains("--replace-from-clip") || hk.title.contains("заменой кода", Qt::CaseInsensitive)) && !selectedPath.isEmpty()) {
            QProcess::startDetached(exeSelf, {"--replace-from-clip", selectedPath});
            return;
        }
        if (cmdLower.contains("--copy-content") && !selectedPath.isEmpty()) {
            QProcess::startDetached(exeSelf, {"--copy-content", selectedPath});
            return;
        }

        // Общий запуск любой команды пункта меню (без окна cmd)
        if (!hk.command.trimmed().isEmpty()) {
            QString finalCmd = hk.command;
            if (!selectedPath.isEmpty()) {
                finalCmd.replace("%1", selectedPath);
                finalCmd.replace("%V", selectedPath);
            }
            STARTUPINFOW si{}; si.cb = sizeof(si);
            PROCESS_INFORMATION pi{};
            std::wstring wcmd = finalCmd.toStdWString();
            if (CreateProcessW(nullptr, wcmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
                CloseHandle(pi.hProcess);
                CloseHandle(pi.hThread);
            }
        }
    }).detach();
}

static QString contextConfigsDir() {
    QString dir = qEnvironmentVariable("ProgramData", "C:/ProgramData") + "/StereoTweaker/context_configs";
    QDir().mkpath(dir);
    return dir;
}

void MainWindow::reloadContextConfigsCombo() {
    if (!m_ctxConfigCombo) return;
    const QString prev = m_ctxConfigCombo->currentText();
    m_ctxConfigCombo->clear();
    QDir d(contextConfigsDir());
    const QStringList files = d.entryList({"*.json"}, QDir::Files, QDir::Name);
    if (files.isEmpty()) {
        m_ctxConfigCombo->addItem("(нет сохранённых)", "");
    } else {
        for (const QString& f : files) {
            m_ctxConfigCombo->addItem(QFileInfo(f).completeBaseName(), d.absoluteFilePath(f));
        }
        int idx = m_ctxConfigCombo->findText(prev);
        if (idx >= 0) m_ctxConfigCombo->setCurrentIndex(idx);
    }
}

void MainWindow::saveContextConfigDialog() {
    bool ok = false;
    QString name = QInputDialog::getText(this, "Сохранить конфигурацию меню",
        "Введите название конфигурации (сохранит режим, пресеты, горячие клавиши, порядок и названия):",
        QLineEdit::Normal, "Моя конфигурация", &ok).trimmed();
    if (!ok || name.isEmpty()) return;
    name.replace(QRegularExpression("[\\\\/:*?\"<>|]"), "_");

    QJsonObject root;
    root["name"] = name;
    root["savedAt"] = QDateTime::currentDateTime().toString(Qt::ISODate);
    root["classicMenuForced"] = ContextMenuEditor::isClassicMenuForced();
    root["topBarLabels"] = ContextMenuPresets::isTopBarLabelsEnabled();

    QJsonObject presetsObj;
    for (const auto& p : ContextMenuPresets::loadPresets()) {
        presetsObj[p.id] = p.isEnabled;
    }
    root["presets"] = presetsObj;

    QJsonArray qfArr;
    for (const QString& f : ContextMenuPresets::loadQuickFolders()) qfArr.append(f);
    root["quickFolders"] = qfArr;

    QJsonArray hkArr;
    for (const auto& hk : m_ctxHotkeys) {
        QJsonObject o;
        o["entryKey"] = hk.entryKey;
        o["title"] = hk.title;
        o["command"] = hk.command;
        o["sequence"] = hk.sequence;
        hkArr.append(o);
    }
    root["hotkeys"] = hkArr;

    QSettings st("StereoTipLab", "StereoTweaker");
    QJsonObject customTitles;
    st.beginGroup("ContextCustomTitles");
    for (const QString& k : st.allKeys()) customTitles[k] = st.value(k).toString();
    st.endGroup();
    root["customTitles"] = customTitles;

    QJsonObject customOrders;
    st.beginGroup("ContextCustomOrder");
    for (const QString& k : st.allKeys()) {
        QJsonArray arr;
        for (const QString& item : st.value(k).toStringList()) arr.append(item);
        customOrders[k] = arr;
    }
    st.endGroup();
    root["customOrders"] = customOrders;

    const QString outPath = contextConfigsDir() + "/" + name + ".json";
    QFile f(outPath);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
        f.close();
        reloadContextConfigsCombo();
        int idx = m_ctxConfigCombo ? m_ctxConfigCombo->findText(name) : -1;
        if (idx >= 0) m_ctxConfigCombo->setCurrentIndex(idx);
        if (m_ctxFeedbackLabel) {
            m_ctxFeedbackLabel->setStyleSheet("color: #6CCB5F; font-size: 11.5px;");
            m_ctxFeedbackLabel->setText(QString("✓ Конфигурация «%1» сохранена.").arg(name));
        }
    }
}

void MainWindow::loadSelectedContextConfig() {
    if (!m_ctxConfigCombo) return;
    const QString path = m_ctxConfigCombo->currentData().toString();
    if (path.isEmpty() || !QFileInfo::exists(path)) return;

    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return;
    QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) return;
    QJsonObject root = doc.object();

    ContextMenuEditor::setClassicMenuForced(root["classicMenuForced"].toBool(false));
    ContextMenuPresets::setTopBarLabelsEnabled(root["topBarLabels"].toBool(true));

    const QJsonObject presetsObj = root["presets"].toObject();
    m_presets = ContextMenuPresets::loadPresets();
    for (int i = 0; i < m_presets.size(); ++i) {
        if (presetsObj.contains(m_presets[i].id)) {
            bool want = presetsObj[m_presets[i].id].toBool();
            ContextMenuPresets::setPresetEnabled(m_presets[i], want, nullptr);
            if (m_presetsCombo && i < m_presetsCombo->count()) {
                m_presetsCombo->setItemText(i, (want ? "✓ " : "+ ") + m_presets[i].title);
            }
        }
    }

    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("ContextHotkeys/BindingsJson", QString::fromUtf8(QJsonDocument(root["hotkeys"].toArray()).toJson(QJsonDocument::Compact)));

    st.remove("ContextCustomTitles");
    const QJsonObject titlesObj = root["customTitles"].toObject();
    for (auto it = titlesObj.begin(); it != titlesObj.end(); ++it) {
        st.setValue("ContextCustomTitles/" + it.key(), it.value().toString());
    }
    st.remove("ContextCustomOrder");
    const QJsonObject ordersObj = root["customOrders"].toObject();
    for (auto it = ordersObj.begin(); it != ordersObj.end(); ++it) {
        QStringList lst;
        for (const QJsonValue& v : it.value().toArray()) lst << v.toString();
        st.setValue("ContextCustomOrder/" + it.key(), lst);
    }
    st.sync();

    registerContextHotkeys();
    scanAndPopulateTree(true);
    if (m_ctxFeedbackLabel) {
        m_ctxFeedbackLabel->setStyleSheet("color: #6CCB5F; font-size: 11.5px;");
        m_ctxFeedbackLabel->setText(QString("✓ Конфигурация «%1» загружена и применена!").arg(root["name"].toString()));
    }
}

void MainWindow::deleteSelectedContextConfig() {
    if (!m_ctxConfigCombo) return;
    const QString path = m_ctxConfigCombo->currentData().toString();
    const QString name = m_ctxConfigCombo->currentText();
    if (path.isEmpty() || !QFileInfo::exists(path)) return;
    if (QMessageBox::question(this, "Удалить конфигурацию",
            QString("Удалить сохранённую конфигурацию «%1»?").arg(name)) != QMessageBox::Yes) return;
    QFile::remove(path);
    reloadContextConfigsCombo();
    if (m_ctxFeedbackLabel) {
        m_ctxFeedbackLabel->setStyleSheet("color: #60CDFF; font-size: 11.5px;");
        m_ctxFeedbackLabel->setText(QString("Конфигурация «%1» удалена.").arg(name));
    }
}

void MainWindow::openAddCustomContextItemDialog() {
    QDialog dlg(this);
    dlg.setWindowTitle("➕ Добавить свой пункт в контекстное меню");
    dlg.setMinimumWidth(520);
    dlg.setStyleSheet(
        "QDialog{background:#111722;color:#FFFFFF;}"
        "QLabel{color:#EAF4FF;background:transparent;border:none;}"
        "QLineEdit,QComboBox{background:rgba(255,255,255,0.06);color:#FFFFFF;border:1px solid rgba(96,205,255,0.30);border-radius:7px;padding:6px 10px;font-size:12px;}"
        "QComboBox QAbstractItemView{background:#1B212E;color:#FFFFFF;selection-background-color:rgba(96,205,255,0.30);}"
        "QCheckBox{color:#EAF4FF;font-size:12px;spacing:6px;}"
        "QPushButton{background:rgba(255,255,255,0.08);color:#FFFFFF;border:1px solid rgba(255,255,255,0.18);border-radius:7px;padding:6px 12px;font-size:12px;font-weight:600;}"
        "QPushButton:hover{background:rgba(96,205,255,0.24);}"
    );
    auto* vl = new QVBoxLayout(&dlg);
    vl->setContentsMargins(18, 16, 18, 16);
    vl->setSpacing(10);

    auto* sub = new QLabel(
        QString("Пункт добавится для цели: <b>%1</b>.<br>"
                "Можно выбрать установленную программу (команда подставится сама) или прописать свою команду.").arg(
            ContextMenuEditor::targetDisplayName(currentTarget(), currentFileOrExt())),
        &dlg);
    sub->setWordWrap(true);
    sub->setStyleSheet("color:#9FD8FF;font-size:12px;");
    vl->addWidget(sub);

    auto* form = new QFormLayout();
    form->setSpacing(8);

    auto* appCombo = new QComboBox(&dlg);
    appCombo->addItem("— Ввести свою команду вручную —", -1);
    const auto candidates = ContextMenuEditor::scanInstalledCandidates();
    for (int i = 0; i < candidates.size(); ++i) {
        appCombo->addItem(QString("%1 (%2)").arg(candidates[i].displayTitle, candidates[i].appName), i);
    }

    auto* titleEdit = new QLineEdit(&dlg);
    titleEdit->setPlaceholderText("Например: Открыть в Блокноте или Проверить IP");

    auto* cmdRow = new QHBoxLayout();
    auto* cmdEdit = new QLineEdit(&dlg);
    cmdEdit->setPlaceholderText("Путь к .exe или команда (используйте %1 для файла, %V для папки)");
    auto* pickExeBtn = new QPushButton(".exe…", &dlg);
    cmdRow->addWidget(cmdEdit, 1);
    cmdRow->addWidget(pickExeBtn);

    auto* varsRow = new QHBoxLayout();
    auto* b1 = new QPushButton("+ %1 (файл)", &dlg);
    auto* bV = new QPushButton("+ %V (папка)", &dlg);
    varsRow->addWidget(b1);
    varsRow->addWidget(bV);
    varsRow->addStretch();

    auto* iconEdit = new QLineEdit(&dlg);
    iconEdit->setPlaceholderText("Необязательно: путь к .ico/.exe,0");

    auto* subEdit = new QLineEdit(&dlg);
    subEdit->setPlaceholderText("Необязательно: подпункты через ; для каскадного меню");

    auto* chkSep = new QCheckBox("Добавить разделитель сверху", &dlg);
    auto* chkAdmin = new QCheckBox("Запускать от имени администратора (UAC)", &dlg);

    form->addRow("Готовая программа:", appCombo);
    form->addRow("Название пункта:", titleEdit);
    form->addRow("Команда:", cmdRow);
    form->addRow("", varsRow);
    form->addRow("Иконка:", iconEdit);
    form->addRow("Подпункты:", subEdit);
    vl->addLayout(form);
    vl->addWidget(chkSep);
    vl->addWidget(chkAdmin);

    connect(appCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), &dlg, [this, appCombo, candidates, titleEdit, cmdEdit, iconEdit](int idx) {
        int cIdx = appCombo->itemData(idx).toInt();
        if (cIdx < 0 || cIdx >= candidates.size()) return;
        const auto& c = candidates[cIdx];
        ContextTarget t = currentTarget();
        QString cmd = (t == ContextTarget::Folders) ? c.folderCommand
                    : ((t == ContextTarget::FolderBackground || t == ContextTarget::DesktopBackground) ? c.backgroundCommand : c.fileCommand);
        titleEdit->setText(c.displayTitle);
        cmdEdit->setText(cmd);
        iconEdit->setText(c.iconPath);
    });
    connect(pickExeBtn, &QPushButton::clicked, &dlg, [&dlg, titleEdit, cmdEdit, iconEdit]() {
        QString exe = QFileDialog::getOpenFileName(&dlg, "Выберите программу", QString(), "Программы (*.exe)");
        if (!exe.isEmpty()) {
            const QString nat = QDir::toNativeSeparators(exe);
            cmdEdit->setText(QString("\"%1\" \"%2\"").arg(nat, "%1"));
            if (titleEdit->text().trimmed().isEmpty()) titleEdit->setText("Открыть в " + QFileInfo(exe).completeBaseName());
            if (iconEdit->text().trimmed().isEmpty()) iconEdit->setText(nat + ",0");
        }
    });
    connect(b1, &QPushButton::clicked, &dlg, [cmdEdit]() { cmdEdit->insert(" \"%1\""); });
    connect(bV, &QPushButton::clicked, &dlg, [cmdEdit]() { cmdEdit->insert(" \"%V\""); });

    auto* btnRow = new QHBoxLayout();
    auto* addBtn = new QPushButton("✓ Добавить в меню", &dlg);
    addBtn->setStyleSheet("QPushButton{background:#6CCB5F;color:#002107;border:none;font-weight:700;padding:8px 16px;}QPushButton:hover{background:#82DB76;}");
    auto* cancelBtn = new QPushButton("Отмена", &dlg);
    btnRow->addStretch();
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(addBtn);
    vl->addLayout(btnRow);

    connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(addBtn, &QPushButton::clicked, &dlg, [this, &dlg, titleEdit, cmdEdit, iconEdit, subEdit, chkSep, chkAdmin]() {
        const QString title = titleEdit->text().trimmed();
        const QString cmd = cmdEdit->text().trimmed();
        if (title.isEmpty() || cmd.isEmpty()) {
            QMessageBox::warning(&dlg, "Добавить пункт", "Укажите название пункта и команду запуска.");
            return;
        }
        QString err;
        bool ok = false;
        if (chkAdmin->isChecked() && subEdit->text().trimmed().isEmpty()) {
            ok = ContextMenuPresets::addQuickCommand(currentTarget(), title, cmd, true, &err);
        } else {
            QStringList subs;
            for (QString p : subEdit->text().split(';', Qt::SkipEmptyParts)) {
                subs.append(p.trimmed() + "|" + cmd);
            }
            ok = ContextMenuEditor::addCustomEntry(currentTarget(), currentFileOrExt(), title, cmd, iconEdit->text().trimmed(), chkSep->isChecked(), subs, &err);
        }
        if (ok) {
            if (m_ctxFeedbackLabel) {
                m_ctxFeedbackLabel->setStyleSheet("color: #6CCB5F; font-size: 11.5px;");
                m_ctxFeedbackLabel->setText(QString("✓ Добавлен свой пункт «%1».").arg(title));
            }
            scanAndPopulateTree(true);
            dlg.accept();
        } else {
            QMessageBox::warning(&dlg, "Ошибка добавления", err.isEmpty() ? "Не удалось добавить пункт." : err);
        }
    });

    dlg.exec();
}
