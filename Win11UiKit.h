#pragma once
#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QApplication>
#include <QFrame>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QLabel>
#include <QHash>
#include <QPointer>
#include <QPropertyAnimation>
#include <QScrollBar>
#include <QString>
#include <QTimer>
#include <QWheelEvent>
#include <QtMath>

class Win11ToggleSwitch : public QAbstractButton {
    Q_OBJECT
    Q_PROPERTY(qreal knobPosition READ knobPosition WRITE setKnobPosition)

public:
    explicit Win11ToggleSwitch(QWidget* parent = nullptr);

    qreal knobPosition() const { return m_knobPos; }
    void setKnobPosition(qreal pos);
    void setCheckedInstant(bool checked);

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    qreal m_knobPos = 0.0;
    bool m_hovered = false;
    QPropertyAnimation* m_anim = nullptr;
};

namespace Win11Ui {

inline QString sectionCardStyle() {
    return QStringLiteral(
        "QFrame#Win11SectionCard { background: rgba(255,255,255,0.042); border: 1px solid rgba(255,255,255,0.085); border-radius: 10px; }"
        "QLabel { border: none; background: transparent; }"
    );
}

inline QString settingRowStyle() {
    return QStringLiteral(
        "QFrame#Win11SettingRow { background: rgba(255,255,255,0.036); border: 1px solid rgba(255,255,255,0.075); border-radius: 8px; }"
        "QFrame#Win11SettingRow:hover { background: rgba(255,255,255,0.058); border-color: rgba(255,255,255,0.12); }"
        "QLabel { border: none; background: transparent; }"
    );
}

inline QString comboStyle() {
    return QStringLiteral(
        "QComboBox { background: rgba(255,255,255,0.06); color: #F3F3F3; border: 1px solid rgba(255,255,255,0.11); border-bottom: 1.5px solid rgba(255,255,255,0.22); border-radius: 6px; padding: 5px 10px; font-size: 12.5px; }"
        "QComboBox:hover { background: rgba(255,255,255,0.09); }"
        "QComboBox:focus { border-bottom: 2px solid #60CDFF; }"
        "QComboBox::drop-down { border: none; width: 24px; }"
        "QComboBox QAbstractItemView { background: #2B2B2E; color: #F3F3F3; border: 1px solid rgba(255,255,255,0.14); selection-background-color: rgba(96,205,255,0.26); outline: none; padding: 4px; }"
    );
}

inline QString spinStyle() {
    return QStringLiteral(
        "QSpinBox, QDoubleSpinBox { background: rgba(255,255,255,0.06); color: #F3F3F3; border: 1px solid rgba(255,255,255,0.11); border-bottom: 1.5px solid rgba(255,255,255,0.22); border-radius: 6px; padding: 4px 8px; font-size: 12.5px; }"
        "QSpinBox:focus, QDoubleSpinBox:focus { border-bottom: 2px solid #60CDFF; }"
    );
}

inline QString inputStyle() {
    return QStringLiteral(
        "QLineEdit { background: rgba(255,255,255,0.06); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.10); border-bottom: 1.5px solid rgba(255,255,255,0.24); border-radius: 6px; padding: 6px 10px; font-size: 12.5px; }"
        "QLineEdit:focus { background: rgba(255,255,255,0.09); border-bottom: 2px solid #60CDFF; }"
    );
}

inline QString buttonStyle(bool accent = false) {
    if (accent) {
        return QStringLiteral(
            "QPushButton { background: #60CDFF; color: #08121E; border: none; border-radius: 6px; padding: 7px 14px; font-weight: 600; font-size: 12.5px; }"
            "QPushButton:hover { background: #7CD6FF; }"
            "QPushButton:pressed { background: #4CC2FF; }"
            "QPushButton:disabled { background: rgba(255,255,255,0.10); color: rgba(255,255,255,0.40); }"
        );
    }
    return QStringLiteral(
        "QPushButton { background: rgba(255,255,255,0.065); color: #F3F3F3; border: 1px solid rgba(255,255,255,0.10); border-radius: 6px; padding: 6px 12px; font-weight: 500; font-size: 12px; }"
        "QPushButton:hover { background: rgba(255,255,255,0.11); border-color: rgba(255,255,255,0.18); }"
        "QPushButton:pressed { background: rgba(255,255,255,0.05); }"
    );
}

// Универсальная строчная карточка в стиле Параметров Windows 11 с фирменным тумблером Win11ToggleSwitch справа
inline QFrame* makeToggleRow(QWidget* parent,
                             const QString& title,
                             const QString& subtitle,
                             bool checked,
                             Win11ToggleSwitch** outToggle = nullptr,
                             QWidget* extraWidget = nullptr) {
    auto* row = new QFrame(parent);
    row->setObjectName("Win11SettingRow");
    row->setStyleSheet(settingRowStyle());
    auto* hl = new QHBoxLayout(row);
    hl->setContentsMargins(14, 10, 14, 10);
    hl->setSpacing(12);

    auto* txtCol = new QVBoxLayout();
    txtCol->setContentsMargins(0, 0, 0, 0);
    txtCol->setSpacing(2);
    auto* tLbl = new QLabel(title, row);
    tLbl->setWordWrap(true);
    tLbl->setStyleSheet("color: #F5F7FA; font-size: 13px; font-weight: 600;");
    txtCol->addWidget(tLbl);
    if (!subtitle.isEmpty()) {
        auto* sLbl = new QLabel(subtitle, row);
        sLbl->setWordWrap(true);
        sLbl->setStyleSheet("color: rgba(255,255,255,0.62); font-size: 11.5px;");
        txtCol->addWidget(sLbl);
    }
    hl->addLayout(txtCol, 1);

    if (extraWidget) {
        hl->addWidget(extraWidget);
    }

    auto* stateLbl = new QLabel(checked ? "Вкл." : "Выкл.", row);
    stateLbl->setFixedWidth(40);
    stateLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    stateLbl->setStyleSheet(checked
        ? "color: #60CDFF; font-size: 12px; font-weight: 600;"
        : "color: rgba(255,255,255,0.52); font-size: 12px;");

    auto* tog = new Win11ToggleSwitch(row);
    tog->setCheckedInstant(checked);
    QObject::connect(tog, &Win11ToggleSwitch::toggled, stateLbl, [stateLbl](bool on) {
        stateLbl->setText(on ? "Вкл." : "Выкл.");
        stateLbl->setStyleSheet(on
            ? "color: #60CDFF; font-size: 12px; font-weight: 600;"
            : "color: rgba(255,255,255,0.52); font-size: 12px;");
    });

    hl->addWidget(stateLbl);
    hl->addWidget(tog);
    if (outToggle) *outToggle = tog;
    return row;
}

// Компактный вариант карточки-тумблера (1 строка, когда много настроек в одной секции)
inline QFrame* makeCompactToggleRow(QWidget* parent,
                                    const QString& title,
                                    bool checked,
                                    Win11ToggleSwitch** outToggle = nullptr) {
    return makeToggleRow(parent, title, QString(), checked, outToggle, nullptr);
}

// Глобальный 60 FPS инерционный скролл (как в Windows 11 / Edge) для всех QScrollArea, списков, таблиц и меню «Пуск» агента
class SmoothScrollFilter : public QObject {
public:
    explicit SmoothScrollFilter(QObject* parent = nullptr) : QObject(parent) {
        m_timer = new QTimer(this);
        m_timer->setInterval(16); // ~60 FPS
        connect(m_timer, &QTimer::timeout, this, &SmoothScrollFilter::step);
    }

protected:
    bool eventFilter(QObject* obj, QEvent* ev) override {
        if (ev->type() != QEvent::Wheel) return false;
        auto* we = static_cast<QWheelEvent*>(ev);
        if (we->modifiers() & Qt::ControlModifier) return false; // сохраняем зум Ctrl+колесо

        QWidget* w = qobject_cast<QWidget*>(obj);
        if (!w) return false;

        // Ищем ближайшую прокручиваемую область вверх по дереву
        QAbstractScrollArea* area = nullptr;
        for (QWidget* cur = w; cur; cur = cur->parentWidget()) {
            if (auto* a = qobject_cast<QAbstractScrollArea*>(cur)) {
                area = a;
                break;
            }
        }
        if (!area) return false;

        QScrollBar* sb = area->verticalScrollBar();
        if (!sb || !sb->isVisible() || sb->maximum() <= sb->minimum()) return false;

        // Включаем попиксельную прокрутку для списков/таблиц/деревьев, чтобы не было рывков по строкам
        if (auto* iv = qobject_cast<QAbstractItemView*>(area)) {
            if (iv->verticalScrollMode() != QAbstractItemView::ScrollPerPixel) {
                iv->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
            }
        }

        qreal deltaPx = 0.0;
        if (!we->pixelDelta().isNull()) {
            deltaPx = -we->pixelDelta().y();
        } else {
            const qreal steps = we->angleDelta().y() / 120.0;
            deltaPx = -steps * 88.0; // мягкий комфортный шаг прокрутки
        }
        if (qAbs(deltaPx) < 0.1) return false;

        auto& st = m_states[sb];
        if (!st.active) {
            st.bar = sb;
            st.current = sb->value();
            st.target = sb->value();
            st.active = true;
        }
        st.target = qBound<qreal>(sb->minimum(), st.target + deltaPx, sb->maximum());
        if (!m_timer->isActive()) m_timer->start();
        we->accept();
        return true;
    }

private:
    struct ScrollState {
        QPointer<QScrollBar> bar;
        qreal current = 0.0;
        qreal target = 0.0;
        bool active = false;
    };

    void step() {
        bool anyActive = false;
        QList<QScrollBar*> toRemove;
        for (auto it = m_states.begin(); it != m_states.end(); ++it) {
            ScrollState& st = it.value();
            QScrollBar* sb = st.bar.data();
            if (!sb || !st.active) { toRemove.append(it.key()); continue; }

            // Если пользователь перетащил ползунок вручную — синхронизируемся
            if (sb->isSliderDown()) {
                st.current = sb->value();
                st.target = sb->value();
                st.active = false;
                toRemove.append(it.key());
                continue;
            }

            const qreal diff = st.target - st.current;
            if (qAbs(diff) < 0.6) {
                st.current = st.target;
                sb->setValue(qRound(st.target));
                st.active = false;
                toRemove.append(it.key());
            } else {
                st.current += diff * 0.22; // плавное затухание OutExpo
                sb->setValue(qRound(st.current));
                anyActive = true;
            }
        }
        for (QScrollBar* k : toRemove) m_states.remove(k);
        if (!anyActive && m_states.isEmpty()) {
            m_timer->stop();
        }
    }

    QTimer* m_timer = nullptr;
    QHash<QScrollBar*, ScrollState> m_states;
};

inline void installGlobalSmoothScroll(QApplication* app) {
    if (!app) return;
    static SmoothScrollFilter* s_filter = nullptr;
    if (!s_filter) {
        s_filter = new SmoothScrollFilter(app);
        app->installEventFilter(s_filter);
    }
}

} // namespace Win11Ui
