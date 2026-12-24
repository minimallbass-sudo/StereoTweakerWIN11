#include "ContextMenuSandboxWidget.h"
#include "ContextMenuPreviewWidget.h"
#include "ContextMenuPresets.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QPushButton>
#include <QMenu>
#include <QWidgetAction>
#include <QTimer>
#include <QFileInfo>
#include <functional>

namespace {
    class ClickableMockTile : public QFrame {
    public:
        std::function<void()> onLeftClick;
        std::function<void(const QPoint&)> onRightClick;

        explicit ClickableMockTile(QWidget* parent = nullptr) : QFrame(parent) {}

    protected:
        void mousePressEvent(QMouseEvent* event) override {
            if (event->button() == Qt::LeftButton && onLeftClick) {
                onLeftClick();
                event->accept();
                return;
            }
            if (event->button() == Qt::RightButton && onRightClick) {
                onRightClick(event->globalPosition().toPoint());
                event->accept();
                return;
            }
            QFrame::mousePressEvent(event);
        }
    };
}

ContextMenuSandboxWidget::ContextMenuSandboxWidget(QWidget* parent) : QFrame(parent) {
    setObjectName("SandboxStage");
    setStyleSheet(
        "QFrame#SandboxStage { "
        "background: qlineargradient(x1:0,y1:0,x2:1,y2:1, stop:0 #141926, stop:0.55 #182235, stop:1 #111827); "
        "border: 1px solid rgba(96,205,255,0.22); border-radius: 12px; }"
    );

    m_items = {
        {"desktop", "Рабочий стол\n(пустой фон)", "\uE7F4", "#60CDFF", ContextTarget::DesktopBackground, ""},
        {"folder_bg", "Фон внутри\nпапки", "\uE8DA", "#7AD6FF", ContextTarget::FolderBackground, ""},
        {"folder", "Новая папка", "\uE8B7", "#FCD116", ContextTarget::Folders, ""},
        {"all_files", "Все файлы (*)", "\uE8A5", "#CBD5E1", ContextTarget::AllFiles, ""},
        {"txt", "документ.txt", "\uE8A5", "#E2E8F0", ContextTarget::FileExtension, ".txt"},
        {"png", "фото.png", "\uEB9F", "#60CDFF", ContextTarget::FileExtension, ".png"},
        {"jpg", "снимок.jpg", "\uEB9F", "#38BDF8", ContextTarget::FileExtension, ".jpg"},
        {"mp4", "видео.mp4", "\uE714", "#A78BFA", ContextTarget::FileExtension, ".mp4"},
        {"zip", "архив.zip", "\uE7B8", "#FBBF24", ContextTarget::FileExtension, ".zip"},
        {"rar", "архив.rar", "\uE7B8", "#F59E0B", ContextTarget::FileExtension, ".rar"},
        {"exe", "программа.exe", "\uE756", "#34D399", ContextTarget::FileExtension, ".exe"},
        {"pdf", "отчёт.pdf", "\uEA90", "#FB7185", ContextTarget::FileExtension, ".pdf"},
        {"py", "скрипт.py", "\uE943", "#4ADE80", ContextTarget::FileExtension, ".py"},
        {"psd", "макет.psd", "\uE790", "#60A5FA", ContextTarget::FileExtension, ".psd"}
    };

    buildUi();
    updateSelectionVisuals();
}

void ContextMenuSandboxWidget::buildUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 10, 12, 10);
    root->setSpacing(8);

    auto* topRow = new QHBoxLayout();
    auto* titleLbl = new QLabel("Интерактивная песочница — нажмите ПКМ по любому файлу, папке или пустому фону", this);
    titleLbl->setStyleSheet("color: #FFFFFF; font-size: 12px; font-weight: 600; background: transparent; border: none;");
    topRow->addWidget(titleLbl, 1);

    auto* pickBtn = new QPushButton("+ Свой файл / формат...", this);
    pickBtn->setCursor(Qt::PointingHandCursor);
    pickBtn->setStyleSheet(
        "QPushButton { background: rgba(96,205,255,0.16); color: #60CDFF; "
        "border: 1px solid rgba(96,205,255,0.38); border-radius: 6px; padding: 3px 10px; font-size: 11px; font-weight: 600; }"
        "QPushButton:hover { background: rgba(96,205,255,0.28); color: #FFFFFF; }"
    );
    connect(pickBtn, &QPushButton::clicked, this, [this]() { emit customFilePickRequested(); });
    topRow->addWidget(pickBtn);
    root->addLayout(topRow);

    auto* grid = new QGridLayout();
    grid->setHorizontalSpacing(6);
    grid->setVerticalSpacing(6);
    constexpr int kCols = 7;

    m_tileFrames.clear();
    for (int i = 0; i < m_items.size(); ++i) {
        QWidget* tile = createMockTile(m_items[i]);
        grid->addWidget(tile, i / kCols, i % kCols);
        m_tileFrames.append(qobject_cast<QFrame*>(tile));
    }
    root->addLayout(grid);

    auto* bottomRow = new QHBoxLayout();
    m_selectionBadge = new QLabel(this);
    m_selectionBadge->setStyleSheet("color: rgba(255,255,255,0.72); font-size: 11px; background: transparent; border: none;");
    bottomRow->addWidget(m_selectionBadge, 1);

    m_customLabel = new QLabel(this);
    m_customLabel->setStyleSheet("color: #6CCB5F; font-size: 11px; background: transparent; border: none;");
    bottomRow->addWidget(m_customLabel);
    root->addLayout(bottomRow);
}

QWidget* ContextMenuSandboxWidget::createMockTile(const SandboxMockItem& item) {
    auto* tile = new ClickableMockTile(this);
    tile->setCursor(Qt::PointingHandCursor);
    tile->setFixedHeight(64);
    tile->setToolTip(QString("ЛКМ — выбрать «%1»\nПКМ — открыть реальное контекстное меню").arg(
        QString(item.label).replace('\n', ' ')));

    auto* vl = new QVBoxLayout(tile);
    vl->setContentsMargins(4, 6, 4, 4);
    vl->setSpacing(2);

    auto* ico = new QLabel(item.glyph, tile);
    ico->setAlignment(Qt::AlignCenter);
    ico->setStyleSheet(QString(
        "font-family: 'Segoe Fluent Icons', 'Segoe MDL2 Assets'; font-size: 20px; color: %1; background: transparent; border: none;"
    ).arg(item.accentHex));
    ico->setAttribute(Qt::WA_TransparentForMouseEvents);
    vl->addWidget(ico);

    auto* lbl = new QLabel(item.label, tile);
    lbl->setAlignment(Qt::AlignCenter);
    lbl->setWordWrap(true);
    lbl->setStyleSheet("color: #F1F5F9; font-size: 10px; background: transparent; border: none;");
    lbl->setAttribute(Qt::WA_TransparentForMouseEvents);
    vl->addWidget(lbl);

    tile->onLeftClick = [this, item]() {
        m_selectedTarget = item.target;
        m_selectedExt = item.extOrFile;
        updateSelectionVisuals();
        emit targetSelected(item.target, item.extOrFile);
    };

    tile->onRightClick = [this, item](const QPoint& globalPos) {
        m_selectedTarget = item.target;
        m_selectedExt = item.extOrFile;
        updateSelectionVisuals();
        emit targetSelected(item.target, item.extOrFile);
        QTimer::singleShot(0, this, [this, globalPos, item]() {
            showContextMenuAt(globalPos, item.target, item.extOrFile, m_layer);
        });
    };

    return tile;
}

void ContextMenuSandboxWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::RightButton) {
        // ПКМ по пустому месту песочницы открывает меню Рабочего стола!
        m_selectedTarget = ContextTarget::DesktopBackground;
        m_selectedExt.clear();
        updateSelectionVisuals();
        emit targetSelected(ContextTarget::DesktopBackground, QString());
        const QPoint gpos = event->globalPosition().toPoint();
        QTimer::singleShot(0, this, [this, gpos]() {
            showContextMenuAt(gpos, ContextTarget::DesktopBackground, QString(), m_layer);
        });
        event->accept();
        return;
    }
    QFrame::mousePressEvent(event);
}

void ContextMenuSandboxWidget::setSelectedTarget(ContextTarget target, const QString& extOrFile) {
    m_selectedTarget = target;
    m_selectedExt = extOrFile;
    updateSelectionVisuals();
}

void ContextMenuSandboxWidget::setCurrentLayer(MenuViewLayer layer) {
    m_layer = layer;
    updateSelectionVisuals();
}

void ContextMenuSandboxWidget::setCustomFile(const QString& extOrFilePath) {
    m_selectedTarget = ContextTarget::FileExtension;
    m_selectedExt = extOrFilePath;
    if (m_customLabel) {
        QString norm = ContextMenuEditor::normalizeExt(extOrFilePath);
        QString defApp = ContextMenuEditor::readDefaultAppForExt(norm);
        m_customLabel->setText(defApp.isEmpty()
            ? QString("Свой формат: %1").arg(norm)
            : QString("Формат %1 • По умолчанию: %2").arg(norm, defApp));
    }
    updateSelectionVisuals();
}

void ContextMenuSandboxWidget::updateSelectionVisuals() {
    setUpdatesEnabled(false);
    for (int i = 0; i < m_items.size() && i < m_tileFrames.size(); ++i) {
        const auto& it = m_items[i];
        bool selected = (it.target == m_selectedTarget);
        if (selected && m_selectedTarget == ContextTarget::FileExtension) {
            selected = (ContextMenuEditor::normalizeExt(it.extOrFile) == ContextMenuEditor::normalizeExt(m_selectedExt));
        }
        const QString targetStyle = selected
            ? "QFrame { background-color: rgba(255,255,255,0.13); border: 1px solid rgba(255,255,255,0.34); border-radius: 8px; }"
            : "QFrame { background-color: rgba(255,255,255,0.045); border: 1px solid rgba(255,255,255,0.08); border-radius: 8px; }"
              "QFrame:hover { background-color: rgba(255,255,255,0.10); border: 1px solid rgba(255,255,255,0.20); }";
        if (m_tileFrames[i]->styleSheet() != targetStyle) {
            m_tileFrames[i]->setStyleSheet(targetStyle);
        }
    }
    setUpdatesEnabled(true);

    if (m_selectionBadge) {
        QString layerName = (m_layer == MenuViewLayer::ModernWin11) ? "Новое меню Win 11"
                          : (m_layer == MenuViewLayer::ClassicFull ? "Классическое (Shift+F10)" : "Все пункты + скрытые");
        QString targetName = ContextMenuEditor::targetDisplayName(m_selectedTarget, m_selectedExt);
        QString extra;
        if (m_selectedTarget == ContextTarget::FileExtension) {
            QString defApp = ContextMenuEditor::readDefaultAppForExt(m_selectedExt);
            if (!defApp.isEmpty()) extra = QString("  •  Приложение: %1").arg(defApp);
        }
        m_selectionBadge->setText(QString("Выбрано: %1  •  Вид: %2%3").arg(targetName, layerName, extra));
    }
}

void ContextMenuSandboxWidget::showContextMenuAt(const QPoint& globalPos,
                                                 ContextTarget target,
                                                 const QString& extOrFile,
                                                 MenuViewLayer layer) {
    QVector<ScannedMenuEntry> entries = ContextMenuEditor::scanEntriesForTarget(target, extOrFile, layer);
    const bool isModern = (layer == MenuViewLayer::ModernWin11);
    const bool isBg = (target == ContextTarget::DesktopBackground || target == ContextTarget::FolderBackground);

    QMenu menu(this);
    menu.setMinimumWidth(285);
    menu.setStyleSheet(
        "QMenu { background-color: #2B2B2E; color: #FFFFFF; "
        "border: 1px solid rgba(255,255,255,0.16); border-radius: 10px; padding: 6px; }"
        "QMenu::item { padding: 6px 22px 6px 10px; border-radius: 6px; font-size: 12.5px; }"
        "QMenu::item:selected { background-color: rgba(255,255,255,0.11); }"
        "QMenu::item:disabled { color: rgba(255,255,255,0.38); }"
        "QMenu::separator { height: 1px; background: rgba(255,255,255,0.11); margin: 4px 8px; }"
    );

    // Верхняя панель действий Windows 11 в современном меню
    if (isModern) {
        auto* barWidget = new QWidget(&menu);
        barWidget->setStyleSheet("background: transparent;");
        auto* barRow = new QHBoxLayout(barWidget);
        barRow->setContentsMargins(4, 2, 4, 4);
        barRow->setSpacing(3);
        const bool showLabels = ContextMenuPresets::isTopBarLabelsEnabled();

        struct TopBtn { QString glyph; QString label; };
        QVector<TopBtn> btns = isBg
            ? QVector<TopBtn>{{"\uE77F", "Вставить"}, {"\uE7A7", "Отменить"}, {"\uE72C", "Обновить"}}
            : QVector<TopBtn>{{"\uE8C6", "Вырезать"}, {"\uE8C8", "Копировать"}, {"\uE8AC", "Переимен."}, {"\uE72D", "Поделиться"}, {"\uE74D", "Удалить"}};

        for (const auto& b : btns) {
            auto* cell = new QFrame(barWidget);
            cell->setStyleSheet("QFrame { background: rgba(255,255,255,0.06); border-radius: 6px; } QFrame:hover { background: rgba(255,255,255,0.14); }");
            auto* cl = new QVBoxLayout(cell);
            cl->setContentsMargins(6, 5, 6, 5);
            cl->setSpacing(1);
            auto* ico = new QLabel(b.glyph, cell);
            ico->setAlignment(Qt::AlignCenter);
            ico->setStyleSheet("font-family: 'Segoe Fluent Icons', 'Segoe MDL2 Assets'; font-size: 14px; color: #FFFFFF; background: transparent;");
            cl->addWidget(ico);
            if (showLabels) {
                auto* lbl = new QLabel(b.label, cell);
                lbl->setAlignment(Qt::AlignCenter);
                lbl->setStyleSheet("font-size: 9px; color: rgba(255,255,255,0.75); background: transparent;");
                cl->addWidget(lbl);
            }
            barRow->addWidget(cell, 1);
        }

        auto* barAct = new QWidgetAction(&menu);
        barAct->setDefaultWidget(barWidget);
        menu.addAction(barAct);
        menu.addSeparator();
    }

    int prevGroup = -1;
    bool prevSepAfter = false;
    bool addedAny = false;

    for (const auto& e : entries) {
        const bool vis = isModern ? e.isModernVisible : e.isClassicVisible;
        if (!vis && layer != MenuViewLayer::AllEntries) continue;

        if (addedAny && (e.separatorBefore || prevSepAfter || (e.sortGroup != prevGroup && (e.sortGroup >= 2 || prevGroup <= 1)))) {
            menu.addSeparator();
        }
        prevGroup = e.sortGroup;
        prevSepAfter = e.separatorAfter;
        addedAny = true;

        QString text = e.title;
        if (e.hasUacShield) text.prepend("🛡 ");
        if (!e.shortcutHint.isEmpty()) text += "\t" + e.shortcutHint;
        else if (e.isExtended) text += "\tShift";
        else if (!vis) text += "\t(скрыт)";

        QIcon icon;
        QPixmap pm = ContextMenuPreviewWidget::loadMenuIcon(e.iconPath, 16);
        if (!pm.isNull()) icon = QIcon(pm);

        if (e.isShowMoreOptions) {
            QAction* moreAct = menu.addAction(icon, text);
            connect(moreAct, &QAction::triggered, this, [this, globalPos, target, extOrFile]() {
                QTimer::singleShot(0, this, [this, globalPos, target, extOrFile]() {
                    m_layer = MenuViewLayer::ClassicFull;
                    emit layerSwitchRequested(MenuViewLayer::ClassicFull);
                    updateSelectionVisuals();
                    showContextMenuAt(globalPos, target, extOrFile, MenuViewLayer::ClassicFull);
                });
            });
            continue;
        }

        if (e.hasSubmenu && !e.subItems.isEmpty()) {
            QMenu* subMenu = menu.addMenu(icon, text);
            subMenu->setStyleSheet(menu.styleSheet());
            QAction* editThis = subMenu->addAction("✎ Изменить этот пункт в редакторе");
            connect(editThis, &QAction::triggered, this, [this, target, extOrFile, layer, e]() {
                QTimer::singleShot(0, this, [this, target, extOrFile, layer, e]() {
                    emit entryPickedFromPopup(target, extOrFile, layer, e);
                });
            });
            subMenu->addSeparator();
            for (const auto& sub : e.subItems) {
                QIcon subIco;
                QPixmap spm = ContextMenuPreviewWidget::loadMenuIcon(sub.iconPath, 16);
                if (!spm.isNull()) subIco = QIcon(spm);
                QAction* sa = subMenu->addAction(subIco, sub.title);
                sa->setEnabled(sub.checked);
            }
        } else {
            QAction* act = menu.addAction(icon, text);
            connect(act, &QAction::triggered, this, [this, target, extOrFile, layer, e]() {
                QTimer::singleShot(0, this, [this, target, extOrFile, layer, e]() {
                    emit entryPickedFromPopup(target, extOrFile, layer, e);
                });
            });
        }
    }

    if (!addedAny) {
        QAction* empty = menu.addAction("Нет видимых пунктов для этого слоя");
        empty->setEnabled(false);
    }

    menu.exec(globalPos);
}
