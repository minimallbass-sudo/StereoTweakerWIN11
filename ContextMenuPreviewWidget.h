#pragma once
#include <QWidget>
#include <QVBoxLayout>
#include <QScrollArea>
#include <QLabel>
#include <QFrame>
#include <QVector>
#include <QHash>
#include <QPixmap>
#include <QPointer>
#include <QPropertyAnimation>
#include "ContextMenuEditor.h"

class ContextMenuPreviewWidget : public QWidget {
    Q_OBJECT

public:
    explicit ContextMenuPreviewWidget(QWidget* parent = nullptr);

    void setPreviewState(bool modernStyle,
                         ContextTarget target,
                         const QString& fileOrExt,
                         const QVector<ScannedMenuEntry>& entries);
    void setTopBarLabelsVisible(bool visible);
    void setExpandedEntryIndex(int index);
    void triggerFlyIn();

    static QPixmap loadMenuIcon(const QString& iconSpec, int size = 16);

signals:
    void entryToggled(int entryIndex, bool visible);
    void entryEditRequested(int entryIndex);
    void entryDeleteRequested(int entryIndex);
    void entrySeparatorRequested(int entryIndex);
    void showMoreOptionsClicked();

private:
    void rebuildMenuUi();
    void clearLayout(QLayout* layout);

    bool m_modernStyle = true;
    bool m_showTopLabels = true;
    ContextTarget m_target = ContextTarget::DesktopBackground;
    QString m_fileOrExt;
    int m_expandedIndex = -1;
    QVector<ScannedMenuEntry> m_entries;

    QLabel* m_headerLabel = nullptr;
    QLabel* m_hintLabel = nullptr;
    QFrame* m_menuCard = nullptr;
    QWidget* m_topBarWidget = nullptr;
    QWidget* m_itemsContainer = nullptr;
    QVBoxLayout* m_itemsLayout = nullptr;
    QPointer<QPropertyAnimation> m_flyAnim;

    static QHash<QString, QPixmap> s_iconCache;
};
