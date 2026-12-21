#include "ContextMenuPreviewWidget.h"
#include "ContextMenuPresets.h"
#include <windows.h>
#include <shellapi.h>
#include <QHBoxLayout>
#include <QCheckBox>
#include <QPushButton>
#include <QGraphicsOpacityEffect>
#include <QTimer>
#include <QImage>
#include <QFileInfo>
#include <vector>

QHash<QString, QPixmap> ContextMenuPreviewWidget::s_iconCache;

namespace {
    QString expandIconEnv(const QString& s) {
        if (!s.contains('%')) return s;
        std::wstring wIn = s.toStdWString();
        DWORD needed = ExpandEnvironmentStringsW(wIn.c_str(), nullptr, 0);
        if (needed == 0 || needed > 4096) return s;
        std::vector<wchar_t> buf(needed + 1, L'\0');
        if (ExpandEnvironmentStringsW(wIn.c_str(), buf.data(), needed) == 0) return s;
        return QString::fromWCharArray(buf.data());
    }

    QString fallbackGlyphForEntry(const ScannedMenuEntry& e) {
        QString key = e.regKeyPath.toLower();
        QString t = e.title.toLower();
        if (e.isShowMoreOptions) return "\uE70D"; // ChevronDown
        if (key.endsWith("::view") || t == "вид") return "\uE8A9";
        if (key.endsWith("::sort") || t.contains("сортиров")) return "\uE8CB";
        if (key.endsWith("::group") || t.contains("группиров")) return "\uE8A4";
        if (key.endsWith("::refresh") || t == "обновить") return "\uE72C";
        if (key.endsWith("::new") || t == "создать") return "\uE710";
        if (key.endsWith("::open") || t == "открыть") return "\uE8E5";
        if (key.endsWith("::open_with") || t.contains("открыть с помощью")) return "\uE7AC";
        if (key.endsWith("::share") || t.contains("поделиться")) return "\uE72D";
        if (key.endsWith("::fav") || t.contains("избранное")) return "\uE734";
        if (key.endsWith("::compress") || t.contains("сжать")) return "\uE7B8";
        if (key.endsWith("::copy_path") || t.contains("копировать как путь")) return "\uE8C8";
        if (key.endsWith("::props") || key.endsWith("::props_bg") || t == "свойства") return "\uE946";
        if (t.contains("экран") || t.contains("display")) return "\uE7F4";
        if (t.contains("персонализац") || t.contains("personalize")) return "\uE771";
        if (t.contains("терминал") || t.contains("powershell") || t.contains("команд") || t.contains("wsl")) return "\uE756";
        if (t.contains("nanazip") || t.contains("winrar") || t.contains("7-zip")) return "\uE7B8";
        if (e.hasSubmenu) return "\uE8B7";
        if (e.isHandler) return "\uE74C";
        return "\uE8A5";
    }

    void parseIconSpec(const QString& rawSpec, QString& outPath, int& outIndex) {
        outPath.clear();
        outIndex = 0;
        QString s = expandIconEnv(rawSpec.trimmed());
        if (s.isEmpty()) return;

        // Убираем внешние кавычки вокруг пути, сохраняя ",index" в конце
        int lastComma = s.lastIndexOf(',');
        if (lastComma > 1) {
            bool ok = false;
            int idx = s.mid(lastComma + 1).trimmed().toInt(&ok);
            if (ok) {
                outIndex = idx;
                s = s.left(lastComma).trimmed();
            }
        }
        if (s.startsWith('"') && s.endsWith('"') && s.size() >= 2) {
            s = s.mid(1, s.size() - 2);
        }
        outPath = s.trimmed();
    }
}

QPixmap ContextMenuPreviewWidget::loadMenuIcon(const QString& iconSpec, int size) {
    QString key = QString("%1|%2").arg(iconSpec.trimmed()).arg(size);
    if (s_iconCache.contains(key)) {
        return s_iconCache.value(key);
    }

    QString path;
    int idx = 0;
    parseIconSpec(iconSpec, path, idx);
    QPixmap result;

    if (!path.isEmpty()) {
        std::wstring wPath = path.toStdWString();
        HICON hSmall = nullptr;
        HICON hLarge = nullptr;
        UINT extracted = ExtractIconExW(wPath.c_str(), idx, &hLarge, &hSmall, 1);
        HICON chosen = (size <= 20 && hSmall) ? hSmall : (hLarge ? hLarge : hSmall);
        if (extracted > 0 && extracted != static_cast<UINT>(-1) && chosen) {
            QImage img = QImage::fromHICON(chosen);
            if (!img.isNull()) {
                result = QPixmap::fromImage(img.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            }
        }
        if (hSmall) DestroyIcon(hSmall);
        if (hLarge) DestroyIcon(hLarge);
    }

    s_iconCache.insert(key, result);
    return result;
}

ContextMenuPreviewWidget::ContextMenuPreviewWidget(QWidget* parent) : QWidget(parent) {
    m_showTopLabels = ContextMenuPresets::isTopBarLabelsEnabled();

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(6);

    m_headerLabel = new QLabel("Предпросмотр меню Windows 11", this);
    m_headerLabel->setStyleSheet("color: #60CDFF; font-size: 12.5px; font-weight: 600;");
    root->addWidget(m_headerLabel);

    m_hintLabel = new QLabel("Реальный порядок Windows 11  •  ✎ изменить  •  — разделитель  •  × удалить", this);
    m_hintLabel->setStyleSheet("color: rgba(255,255,255,0.52); font-size: 11px;");
    root->addWidget(m_hintLabel);

    m_menuCard = new QFrame(this);
    m_menuCard->setObjectName("MenuCard");
    m_menuCard->setStyleSheet(
        "QFrame#MenuCard { background-color: rgba(43, 43, 46, 0.96); "
        "border: 1px solid rgba(255, 255, 255, 0.13); border-radius: 10px; }"
    );

    auto* cardLayout = new QVBoxLayout(m_menuCard);
    cardLayout->setContentsMargins(6, 6, 6, 6);
    cardLayout->setSpacing(4);

    m_topBarWidget = new QWidget(m_menuCard);
    m_topBarWidget->setStyleSheet("background: transparent;");
    cardLayout->addWidget(m_topBarWidget);

    auto* scroll = new QScrollArea(m_menuCard);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setStyleSheet("background: transparent;");

    m_itemsContainer = new QWidget(scroll);
    m_itemsContainer->setStyleSheet("background: transparent;");
    m_itemsLayout = new QVBoxLayout(m_itemsContainer);
    m_itemsLayout->setContentsMargins(2, 2, 2, 2);
    m_itemsLayout->setSpacing(2);
    scroll->setWidget(m_itemsContainer);

    cardLayout->addWidget(scroll, 1);
    root->addWidget(m_menuCard, 1);
}

void ContextMenuPreviewWidget::clearLayout(QLayout* layout) {
    if (!layout) return;
    while (QLayoutItem* child = layout->takeAt(0)) {
        if (QLayout* subLayout = child->layout()) {
            clearLayout(subLayout);
            // Для вложенного QLayout сам subLayout и есть child — удаляем строго один раз!
            delete subLayout;
        } else {
            if (QWidget* w = child->widget()) {
                w->hide();
                w->deleteLater();
            }
            delete child;
        }
    }
}

void ContextMenuPreviewWidget::setPreviewState(bool modernStyle,
                                               ContextTarget target,
                                               const QString& fileOrExt,
                                               const QVector<ScannedMenuEntry>& entries) {
    m_modernStyle = modernStyle;
    m_target = target;
    m_fileOrExt = fileOrExt;
    m_entries = entries;
    m_headerLabel->setText(QString("Меню: %1  •  %2")
        .arg(modernStyle ? "Windows 11 (современное)" : "Классическое (полное)",
             ContextMenuEditor::targetDisplayName(target, fileOrExt)));
    rebuildMenuUi();
}

void ContextMenuPreviewWidget::setTopBarLabelsVisible(bool visible) {
    m_showTopLabels = visible;
    rebuildMenuUi();
}

void ContextMenuPreviewWidget::setExpandedEntryIndex(int index) {
    m_expandedIndex = index;
    rebuildMenuUi();
}

void ContextMenuPreviewWidget::triggerFlyIn() {
    if (!m_menuCard) return;
    if (m_flyAnim) {
        m_flyAnim->stop();
        m_flyAnim->deleteLater();
        m_flyAnim = nullptr;
    }

    auto* eff = new QGraphicsOpacityEffect(m_menuCard);
    m_menuCard->setGraphicsEffect(eff);

    auto* anim = new QPropertyAnimation(eff, "opacity", this);
    m_flyAnim = anim;
    anim->setDuration(160);
    anim->setStartValue(0.45);
    anim->setEndValue(1.0);
    QPointer<QFrame> cardPtr = m_menuCard;
    connect(anim, &QPropertyAnimation::finished, this, [this, cardPtr, anim]() {
        if (m_flyAnim == anim) m_flyAnim = nullptr;
        if (cardPtr && !m_flyAnim) {
            cardPtr->setGraphicsEffect(nullptr);
        }
    });
    anim->start(QAbstractAnimation::DeleteWhenStopped);
}

void ContextMenuPreviewWidget::rebuildMenuUi() {
    // 1. Верхняя панель действий Windows 11 (зависит от контекста!)
    if (QLayout* oldBar = m_topBarWidget->layout()) {
        clearLayout(oldBar);
        delete oldBar;
    }

    const bool isBg = (m_target == ContextTarget::DesktopBackground || m_target == ContextTarget::FolderBackground);
    const bool showTopBar = m_modernStyle;
    m_topBarWidget->setVisible(showTopBar);

    if (showTopBar) {
        auto* barOuter = new QVBoxLayout(m_topBarWidget);
        barOuter->setContentsMargins(2, 2, 2, 2);
        barOuter->setSpacing(4);

        auto* topRow = new QHBoxLayout();
        topRow->setContentsMargins(0, 0, 0, 0);
        topRow->setSpacing(3);

        struct TopBtn { QString glyph; QString label; };
        QVector<TopBtn> btns;
        if (isBg) {
            // На пустом месте рабочего стола / папки нет Вырезать/Копировать/Удалить
            btns = {
                {"\uE77F", "Вставить"},
                {"\uE7A7", "Отменить"},
                {"\uE72C", "Обновить"}
            };
        } else {
            btns = {
                {"\uE8C6", "Вырезать"},
                {"\uE8C8", "Копировать"},
                {"\uE8AC", "Переимен."},
                {"\uE72D", "Поделиться"},
                {"\uE74D", "Удалить"}
            };
        }

        for (const auto& b : btns) {
            auto* box = new QFrame(m_topBarWidget);
            box->setStyleSheet("QFrame { background-color: rgba(255,255,255,0.055); border-radius: 6px; }");
            auto* bl = new QVBoxLayout(box);
            bl->setContentsMargins(4, 5, 4, 5);
            bl->setSpacing(2);

            auto* ico = new QLabel(b.glyph, box);
            ico->setAlignment(Qt::AlignCenter);
            ico->setStyleSheet("font-family: 'Segoe Fluent Icons', 'Segoe MDL2 Assets'; font-size: 14px; color: #FFFFFF; background: transparent;");
            bl->addWidget(ico);

            if (m_showTopLabels) {
                auto* lbl = new QLabel(b.label, box);
                lbl->setAlignment(Qt::AlignCenter);
                lbl->setStyleSheet("font-size: 9.5px; color: rgba(255,255,255,0.78); background: transparent;");
                bl->addWidget(lbl);
            }
            topRow->addWidget(box, 1);
        }
        barOuter->addLayout(topRow);

        auto* sep = new QFrame(m_topBarWidget);
        sep->setFixedHeight(1);
        sep->setStyleSheet("background-color: rgba(255,255,255,0.10); border: none;");
        barOuter->addWidget(sep);
    }

    // 2. Очищаем список пунктов (deleteLater внутри clearLayout защищает от крашей)
    clearLayout(m_itemsLayout);

    QString miniBtnStyle =
        "QPushButton { background: rgba(255,255,255,0.06); color: rgba(255,255,255,0.82); "
        "border: none; border-radius: 4px; padding: 1px 4px; font-size: 11px; }"
        "QPushButton:hover { background: rgba(96,205,255,0.28); color: #FFFFFF; }";

    QString delBtnStyle =
        "QPushButton { background: rgba(255,110,125,0.12); color: #FF99A4; "
        "border: none; border-radius: 4px; padding: 1px 4px; font-size: 11px; }"
        "QPushButton:hover { background: rgba(255,110,125,0.34); color: #FFFFFF; }";

    auto addDivider = [&]() {
        auto* line = new QFrame(m_itemsContainer);
        line->setFixedHeight(1);
        line->setStyleSheet("background-color: rgba(255,255,255,0.10); border: none; margin: 3px 6px;");
        m_itemsLayout->addWidget(line);
    };

    int prevGroup = -1;
    bool prevHadSepAfter = false;

    for (int i = 0; i < m_entries.size(); ++i) {
        const auto& e = m_entries[i];

        // В современном меню Windows 11 пункты только с Shift (Extended) и скрытые velocity не показываются на 1-м экране
        // Но мы всё равно показываем их приглушённо с пометкой (Shift+ПКМ / скрыто), чтобы ими можно было управлять.
        bool visible = m_modernStyle ? e.isModernVisible : e.isClassicVisible;
        bool canToggle = !(e.hiveName == "SYS" && e.clsid.isEmpty()) &&
                         !e.isShowMoreOptions &&
                         !e.regKeyPath.endsWith("\\runas", Qt::CaseInsensitive);
        bool canSep = (e.hiveName != "SYS" && !e.isHandler && !e.regKeyPath.isEmpty());

        bool needDivider = false;
        if (i > 0) {
            if (e.separatorBefore || prevHadSepAfter) needDivider = true;
            if (e.sortGroup != prevGroup && (e.sortGroup >= 2 || prevGroup <= 1)) needDivider = true;
        }
        if (needDivider) addDivider();

        prevGroup = e.sortGroup;
        prevHadSepAfter = e.separatorAfter;

        auto* rowFrame = new QFrame(m_itemsContainer);
        if (e.isShowMoreOptions) {
            rowFrame->setCursor(Qt::PointingHandCursor);
            rowFrame->setStyleSheet(
                "QFrame { background-color: rgba(96,205,255,0.08); border-radius: 6px; }"
                "QFrame:hover { background-color: rgba(96,205,255,0.18); }"
            );
        } else {
            rowFrame->setStyleSheet(visible
                ? "QFrame { background-color: rgba(255,255,255,0.035); border-radius: 5px; }"
                  "QFrame:hover { background-color: rgba(255,255,255,0.09); }"
                : "QFrame { background-color: rgba(255,255,255,0.01); border-radius: 5px; }");
        }

        auto* rowLayout = new QHBoxLayout(rowFrame);
        rowLayout->setContentsMargins(6, 4, 6, 4);
        rowLayout->setSpacing(6);

        if (!e.isShowMoreOptions) {
            auto* chk = new QCheckBox(rowFrame);
            chk->setChecked(visible);
            chk->setEnabled(canToggle);
            chk->setToolTip(canToggle ? "Показать / скрыть пункт" : "Фиксированный системный пункт");
            connect(chk, &QCheckBox::toggled, this, [this, i](bool checked) {
                // Отложенный вызов: исключаем удаление QCheckBox внутри его собственного обработчика toggled!
                QTimer::singleShot(0, this, [this, i, checked]() {
                    emit entryToggled(i, checked);
                });
            });
            rowLayout->addWidget(chk);
        }

        // Реальная иконка пункта из реестра (или Fluent-глиф по умолчанию)
        auto* icoLbl = new QLabel(rowFrame);
        icoLbl->setFixedSize(18, 18);
        icoLbl->setAlignment(Qt::AlignCenter);
        icoLbl->setStyleSheet("background: transparent;");
        QPixmap pm = loadMenuIcon(e.iconPath, 16);
        if (!pm.isNull()) {
            icoLbl->setPixmap(pm);
        } else {
            icoLbl->setText(fallbackGlyphForEntry(e));
            icoLbl->setStyleSheet(QString(
                "font-family: 'Segoe Fluent Icons', 'Segoe MDL2 Assets'; font-size: 13px; color: %1; background: transparent;")
                .arg(visible ? "rgba(255,255,255,0.88)" : "rgba(255,255,255,0.32)"));
        }
        rowLayout->addWidget(icoLbl);

        if (e.isShowMoreOptions) {
            auto* moreBtn = new QPushButton(e.title, rowFrame);
            moreBtn->setCursor(Qt::PointingHandCursor);
            moreBtn->setStyleSheet(
                "QPushButton { background: transparent; color: #FFFFFF; border: none; "
                "text-align: left; font-size: 12px; font-weight: 500; padding: 1px 0; }"
            );
            connect(moreBtn, &QPushButton::clicked, this, [this]() {
                QTimer::singleShot(0, this, [this]() { emit showMoreOptionsClicked(); });
            });
            rowLayout->addWidget(moreBtn, 1);
        } else {
            QString text = e.title;
            if (e.hasUacShield) text.prepend("🛡 ");
            auto* titleLbl = new QLabel(text, rowFrame);
            QString color = visible ? "#FFFFFF" : "rgba(255,255,255,0.36)";
            if (e.isExtended && visible) color = "rgba(255,255,255,0.72)";
            titleLbl->setStyleSheet(QString(
                "color: %1; font-size: 12px; %2 background: transparent;")
                .arg(color, visible ? "" : "text-decoration: line-through;"));
            QString tip = QString("Источник: %1\nКлюч: %2").arg(e.appName, e.regKeyPath);
            if (!e.command.isEmpty()) tip += "\nКоманда: " + e.command;
            if (e.isExtended) tip += "\n(Показывается при Shift+ПКМ в классическом меню)";
            if (e.isHiddenByVelocity) tip += "\n(Скрыт системным флагом Windows 11)";
            titleLbl->setToolTip(tip);
            rowLayout->addWidget(titleLbl, 1);
        }

        // Подсказки справа (Shift, клавиша, стрелка подменю)
        QString rightTag;
        if (e.isExtended) rightTag = "Shift";
        else if (e.isHiddenByVelocity) rightTag = "Скрыт Win";
        else if (!e.shortcutHint.isEmpty()) rightTag = e.shortcutHint;

        if (!rightTag.isEmpty()) {
            auto* hintLbl = new QLabel(rightTag, rowFrame);
            hintLbl->setStyleSheet("color: rgba(255,255,255,0.45); font-size: 10.5px; background: transparent;");
            rowLayout->addWidget(hintLbl);
        }

        if (e.hasSubmenu) {
            auto* chevLbl = new QLabel("›", rowFrame);
            chevLbl->setStyleSheet("color: rgba(255,255,255,0.65); font-size: 14px; font-weight: 600; background: transparent;");
            rowLayout->addWidget(chevLbl);
        }

        if (e.canEdit) {
            auto* editBtn = new QPushButton("✎", rowFrame);
            editBtn->setFixedSize(22, 20);
            editBtn->setCursor(Qt::PointingHandCursor);
            editBtn->setToolTip("Изменить название, команду, иконку, позицию и разделители");
            editBtn->setStyleSheet(miniBtnStyle);
            connect(editBtn, &QPushButton::clicked, this, [this, i]() {
                QTimer::singleShot(0, this, [this, i]() { emit entryEditRequested(i); });
            });
            rowLayout->addWidget(editBtn);
        }

        if (canSep) {
            auto* sepBtn = new QPushButton(e.separatorBefore ? "═" : "—", rowFrame);
            sepBtn->setFixedSize(22, 20);
            sepBtn->setCursor(Qt::PointingHandCursor);
            sepBtn->setToolTip(e.separatorBefore ? "Убрать разделитель перед пунктом" : "Добавить разделитель перед пунктом");
            sepBtn->setStyleSheet(miniBtnStyle);
            connect(sepBtn, &QPushButton::clicked, this, [this, i]() {
                QTimer::singleShot(0, this, [this, i]() { emit entrySeparatorRequested(i); });
            });
            rowLayout->addWidget(sepBtn);
        }

        if (e.canDeletePermanently) {
            auto* delBtn = new QPushButton("×", rowFrame);
            delBtn->setFixedSize(22, 20);
            delBtn->setCursor(Qt::PointingHandCursor);
            delBtn->setToolTip("Удалить пункт навсегда");
            delBtn->setStyleSheet(delBtnStyle);
            connect(delBtn, &QPushButton::clicked, this, [this, i]() {
                QTimer::singleShot(0, this, [this, i]() { emit entryDeleteRequested(i); });
            });
            rowLayout->addWidget(delBtn);
        }

        m_itemsLayout->addWidget(rowFrame);

        if (i == m_expandedIndex && !e.subItems.isEmpty()) {
            for (const auto& sub : e.subItems) {
                auto* subLbl = new QLabel("        ↳ " + sub.title, m_itemsContainer);
                subLbl->setStyleSheet(sub.checked
                    ? "color: rgba(96,205,255,0.92); font-size: 11px; padding: 1px 0; background: transparent;"
                    : "color: rgba(255,255,255,0.32); font-size: 11px; padding: 1px 0; text-decoration: line-through; background: transparent;");
                m_itemsLayout->addWidget(subLbl);
            }
        }
    }

    m_itemsLayout->addStretch();
}
