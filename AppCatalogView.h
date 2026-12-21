#pragma once
#include <QWidget>
#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QGridLayout>
#include <QVBoxLayout>
#include <QTimer>
#include <QPropertyAnimation>
#include <QPointer>
#include <QHash>
#include <QSet>
#include <QVector>
#include <memory>
#include <atomic>
#include "AppUninstaller.h"

enum class AppSafetyLevel {
    Safe,            // Обычная программа — можно безопасно удалить
    UnusedCandidate, // Не использовалась / дубль — кандидат на удаление
    SystemCritical   // Системный компонент / драйвер / рантайм — нежелательно удалять
};

enum class AppViewMode {
    Tiles,   // Крупные Apple-карточки в ряд
    Grid,    // Сетка иконок в стиле Launchpad
    Compact, // Компактные строки с иконками
    Table    // Классическая таблица
};

struct AppSafetyReport {
    AppSafetyLevel level = AppSafetyLevel::Safe;
    QString badgeText;
    QString reasonRu;
};

struct InstalledAppGroup {
    QString groupKey;
    QString displayTitle;
    QString publisher;
    QVector<int> memberIndices; // индексы в m_installedPrograms
    AppSafetyReport safety;
    int maxLaunchCount = 0;
    qint64 newestLastUsed = 0;
    bool isMultiGroup() const { return memberIndices.size() > 1; }
};

class AppCatalogHelper {
public:
    static QString computeGroupKey(const InstalledProgram& app, QString* cleanTitleOut = nullptr);
    static AppSafetyReport analyzeSafety(const InstalledProgram& app);
    static QVector<InstalledAppGroup> buildGroups(const QVector<InstalledProgram>& allApps,
                                                  const QVector<int>& filteredIndices,
                                                  bool enableGrouping);
    static QString fetchOnlineDescriptionRu(const QString& appName, const QString& publisher, bool* fromInternetOut = nullptr);
};

class AppHoverCardWidget : public QWidget {
    Q_OBJECT
    Q_PROPERTY(qreal visualOpacity READ visualOpacity WRITE setVisualOpacity)
public:
    explicit AppHoverCardWidget(QWidget* parent = nullptr);

    void showForProgram(const InstalledProgram& app,
                        const AppSafetyReport& safety,
                        int groupCount,
                        const QPoint& globalAnchor);
    void hideSmoothly();

    qreal visualOpacity() const { return m_visualOpacity; }
    void setVisualOpacity(qreal v);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QRect clampToScreen(const QPoint& anchor, const QSize& sz) const;

    QLabel* m_iconLbl = nullptr;
    QLabel* m_titleLbl = nullptr;
    QLabel* m_metaLbl = nullptr;
    QLabel* m_safetyLbl = nullptr;
    QLabel* m_descLbl = nullptr;
    QLabel* m_sourceLbl = nullptr;

    qreal m_visualOpacity = 0.0;
    QPropertyAnimation* m_anim = nullptr;
    std::shared_ptr<std::atomic_uint64_t> m_reqId;
};

class AppCatalogWidget : public QWidget {
    Q_OBJECT
public:
    explicit AppCatalogWidget(QWidget* parent = nullptr);
    ~AppCatalogWidget() override;

    void setPrograms(const QVector<InstalledProgram>& allApps,
                     const QVector<int>& filteredIndices,
                     const QSet<int>& queuedIndices,
                     AppViewMode mode,
                     bool groupingEnabled);
    int selectedProgramIndex() const { return m_selectedProgramIdx; }
    void showHoverForIndex(int appIdx, const QPoint& globalPos);
    void hideHoverCard();

signals:
    void selectionChanged(int programIdx);
    void programDoubleClicked(int programIdx);

private:
    void rebuildLayout();
    void scheduleHover(int appIdx, int groupCount, const QPoint& globalPos);
    void cancelHover();

    QVector<InstalledProgram> m_allApps;
    QVector<int> m_filteredIndices;
    QSet<int> m_queuedIndices;
    AppViewMode m_mode = AppViewMode::Tiles;
    bool m_groupingEnabled = true;

    QString m_openGroupKey;
    QString m_openGroupTitle;
    int m_selectedProgramIdx = -1;

    QWidget* m_crumbBar = nullptr;
    QPushButton* m_backBtn = nullptr;
    QLabel* m_crumbLbl = nullptr;
    QScrollArea* m_scroll = nullptr;
    QWidget* m_gridHost = nullptr;
    QGridLayout* m_grid = nullptr;
    QVector<InstalledAppGroup> m_groups;

    QTimer* m_hoverDelayTimer = nullptr;
    int m_pendingHoverIdx = -1;
    int m_pendingHoverGroupCount = 1;
    QPoint m_pendingHoverPos;
    QPointer<AppHoverCardWidget> m_hoverCard;
};
