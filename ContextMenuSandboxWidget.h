#pragma once
#include <QWidget>
#include <QFrame>
#include <QLabel>
#include <QVector>
#include <QPoint>
#include <QMouseEvent>
#include "ContextMenuEditor.h"

struct SandboxMockItem {
    QString id;
    QString label;
    QString glyph;
    QString accentHex;
    ContextTarget target;
    QString extOrFile;
};

class ContextMenuSandboxWidget : public QFrame {
    Q_OBJECT

public:
    explicit ContextMenuSandboxWidget(QWidget* parent = nullptr);

    void setSelectedTarget(ContextTarget target, const QString& extOrFile);
    void setCurrentLayer(MenuViewLayer layer);
    void setCustomFile(const QString& extOrFilePath);

    void showContextMenuAt(const QPoint& globalPos, ContextTarget target, const QString& extOrFile, MenuViewLayer layer);

signals:
    void targetSelected(ContextTarget target, const QString& extOrFile);
    void entryPickedFromPopup(ContextTarget target, const QString& extOrFile, MenuViewLayer layer, const ScannedMenuEntry& entry);
    void layerSwitchRequested(MenuViewLayer layer);
    void customFilePickRequested();

protected:
    void mousePressEvent(QMouseEvent* event) override;

private:
    void buildUi();
    void updateSelectionVisuals();
    QWidget* createMockTile(const SandboxMockItem& item);

    QVector<SandboxMockItem> m_items;
    QVector<QFrame*> m_tileFrames;
    ContextTarget m_selectedTarget = ContextTarget::DesktopBackground;
    QString m_selectedExt;
    MenuViewLayer m_layer = MenuViewLayer::ModernWin11;
    class QCheckBox* m_nativeMenuChk = nullptr;
    QLabel* m_customLabel = nullptr;
    QLabel* m_selectionBadge = nullptr;
};
