#pragma once
#include <QWidget>
#include <QString>
#include <QVector>
#include <QHash>
#include <QRectF>
#include <memory>
#include <atomic>

class QTreeWidget;
class QTreeWidgetItem;
class QTableWidget;
class QComboBox;
class QLabel;
class QPushButton;
class QProgressBar;
class QTabWidget;

struct StereoTreeNode {
    QString name;
    QString fullPath;
    quint64 sizeBytes = 0;
    quint64 fileCount = 0;
    quint64 dirCount = 0;
    qint64 lastModifiedMs = 0;
    bool isDir = true;
    StereoTreeNode* parent = nullptr;
    QVector<std::shared_ptr<StereoTreeNode>> children;
};

struct StereoTreeBigFile {
    QString path;
    QString name;
    quint64 sizeBytes = 0;
    QString ext;
};

struct StereoTreeCategoryStat {
    QString name;
    QString colorHex;
    quint64 sizeBytes = 0;
    quint64 count = 0;
};

// Интерактивная карта блоков (Treemap) в стиле TreeSize
class StereoTreemapWidget : public QWidget {
    Q_OBJECT
public:
    explicit StereoTreemapWidget(QWidget* parent = nullptr);
    void setNode(StereoTreeNode* node);

signals:
    void nodeClicked(StereoTreeNode* node);
    void nodeDoubleClicked(StereoTreeNode* node);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    struct Tile {
        QRectF rect;
        StereoTreeNode* node = nullptr;
        QColor color;
        double pct = 0.0;
    };
    void rebuildTiles();
    void layoutSlice(const QVector<StereoTreeNode*>& items, int start, int end,
                     const QRectF& bounds, quint64 totalBytes, int depth);

    StereoTreeNode* m_root = nullptr;
    QVector<Tile> m_tiles;
    int m_hoverIdx = -1;
};

// Stereo Tree — быстрый анализатор дискового пространства (аналог TreeSize)
class StereoTreeWidget : public QWidget {
    Q_OBJECT
public:
    explicit StereoTreeWidget(QWidget* parent = nullptr);
    ~StereoTreeWidget() override;

    void startScan(const QString& rootPath);
    void stopScan();

private:
    void setupUi();
    void refreshDrivesCombo();
    void populateTreeRoot();
    void populateChildren(QTreeWidgetItem* item, StereoTreeNode* node);
    void updateCategoriesAndTopFiles();
    void openSelectedInExplorer();
    void deleteSelectedToRecycleBin();
    void exportCsvReport();
    StereoTreeNode* currentSelectedNode() const;

    QComboBox* m_driveCombo = nullptr;
    QPushButton* m_browseBtn = nullptr;
    QPushButton* m_scanBtn = nullptr;
    QPushButton* m_stopBtn = nullptr;
    QPushButton* m_exportBtn = nullptr;
    QProgressBar* m_progressBar = nullptr;
    QLabel* m_statusLbl = nullptr;
    QLabel* m_summaryLbl = nullptr;

    QTreeWidget* m_tree = nullptr;
    StereoTreemapWidget* m_treemap = nullptr;
    QTableWidget* m_topFilesTable = nullptr;
    QTableWidget* m_catTable = nullptr;
    QTabWidget* m_rightTabs = nullptr;

    std::shared_ptr<StereoTreeNode> m_rootNode;
    QVector<StereoTreeBigFile> m_topFiles;
    QVector<StereoTreeCategoryStat> m_catStats;
    QHash<QTreeWidgetItem*, StereoTreeNode*> m_itemMap;

    std::atomic_bool m_scanning{false};
    std::atomic_bool m_cancel{false};
};
