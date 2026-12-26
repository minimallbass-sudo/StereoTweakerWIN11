#pragma once
#include <QMainWindow>
#include <QAbstractButton>
#include <QPropertyAnimation>
#include <QVBoxLayout>
#include <QStackedWidget>
#include <QPushButton>
#include <QComboBox>
#include <QLineEdit>
#include <QCheckBox>
#include <QTreeWidget>
#include <QTableWidget>
#include <QProgressBar>
#include <QSlider>
#include <QScrollArea>
#include <QLabel>
#include <QListWidget>
#include <QTabWidget>
#include <QTextEdit>
#include <QSystemTrayIcon>
#include <QMenu>
#include <functional>
#include "WinVersionInfo.h"
#include "SystemTweaks.h"
#include "ContextMenuEditor.h"
#include "ContextMenuPresets.h"
#include "ContextMenuPreviewWidget.h"
#include "ContextMenuSandboxWidget.h"
#include "BuiltinAppsManager.h"
#include "UpdatesManager.h"
#include "RecommendedSoftware.h"
#include "ServicesManager.h"
#include "SystemCleaner.h"
#include "ProcessManager.h"
#include "ResourceWaveGraphWidget.h"
#include "AiAssistant.h"
#include "SelectionTranslator.h"
#include "StereoSwitcher.h"
#include "StereoSwitcherWidget.h"
#include "StereoTreeWidget.h"
#include "StereoPartitionTools.h"
#include "PillExpandButton.h"
#include "StereoTalkEngine.h"
#include "StereoTalkWidget.h"
#include "WindhawkBridge.h"
#include "NativeModEngine.h"
#include "StartupManager.h"
#include "AppUninstaller.h"
#include "AppCatalogView.h"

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

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);

protected:
    void closeEvent(QCloseEvent* event) override;
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;

private:
    void setupUi();
    QWidget* createSystemSettingsTab();
    QWidget* createContextMenuTab();
    QWidget* createBuiltinAppsTab();
    QWidget* createUpdatesTab();
    QWidget* createRecommendedSoftTab();
    QWidget* createUninstallerTab();
    QWidget* createStartupTab();
    QWidget* createServicesTab();
    QWidget* createCleanerBoostTab();
    QWidget* createProcessesTab();
    QWidget* createModsTab();
    QWidget* createStereoOptimaizerTab();
    QWidget* createQuickLookTab();
    QWidget* createAppSettingsTab();
    QWidget* createAiTab();

    void switchTab(int index);
    void showTabLoadingOverlay(int tabIndex, const QString& text);
    void hideTabLoadingOverlay(int tabIndex);
    void reloadSystemTweaksList(const QString& categoryFilter = QString());

    ContextTarget currentTarget() const;
    QString currentFileOrExt() const;
    MenuViewLayer currentMenuLayer() const;
    bool isModernViewSelected() const;
    void scanAndPopulateTree(bool flyIn = false);
    void selectEntryInInspector(int idx);
    void openEditContextMenuEntryDialog(int idx);
    void openAddCustomContextItemDialog();
    void refreshInstalledCandidatesCombo();
    void registerContextHotkeys(QString* errorOut = nullptr);
    void executeContextHotkey(int hotkeyIndex);
    void reloadContextConfigsCombo();
    void saveContextConfigDialog();
    void loadSelectedContextConfig();
    void deleteSelectedContextConfig();

    void reloadBuiltinAppsTable(const QString& categoryFilter = QString());
    void reloadUpdatesStatus();
    void reloadRecommendedSoftTable();
    void reloadUninstallerTable(const QString& filter = QString());
    void reloadStartupTable();
    void reloadServicesTable();
    void setupRecycleBinTray();
    void refreshRecycleBinTray(bool forceIconUpdate = false);
    void setRecycleBinAutoCleanInterval(int minutes);
    void openRecycleBinPreviewDialog();
    void refreshCleanerAndRam(bool animateBar = false);
    void runCleanerScanAsync();
    void runCleanerExecAsync();
    void runPcBoostAsync();
    void refreshProcessesTable();
    void refreshAiStatus();
    void openAddCustomTweakDialog();
    void openAddCustomModDialog();
    void reloadModsTable();
    void rebuildModCategoryRail();
    void syncModCategoryComboAndRail(const QString& selectCatName = QString());
    void openModCategoryDialog(const QString& editCatId = QString(), const QString& autoAssignModId = QString());
    void showSendModToCategoryMenu(const QString& modId, const QString& modTitle, const QString& currentCat, const QPoint& globalPos);
    void openModConflictsDialog();
    void loadWindhawkCatalogAsync(bool forceRefresh = false);
    void populateCatalogTable();
    void rebuildCatalogModInspector(int catalogIdx);
    void updateWindhawkEngineBadge();
    void updateRestoreLastModsButton();
    void applyCompactViewState();
    void rebuildModInspectorWindow(int modIndex);
    void openDonateDialog();
    void openDefenderExclusionsDialog();
    void restartAsAdministrator();
    void openSystemRestoreDialog();
    void showFirstRunDisclaimerAndRestorePrompt();
    bool promptRestoreBeforeCriticalChange(const QString& actionTitle);

    QStackedWidget* m_stack = nullptr;
    class CircularLoadingOverlay* m_tabLoadingOverlay = nullptr;
    int m_loadingTabIndex = -1;
    bool m_builtinAppsLoading = false;
    bool m_uninstLoading = false;
    bool m_startupLoading = false;
    bool m_servicesLoading = false;
    QFrame* m_sidebar = nullptr;
    QLabel* m_brandTitleLbl = nullptr;
    QLabel* m_brandSubLbl = nullptr;
    QLabel* m_pageHeaderTitle = nullptr;
    QLabel* m_osVersionBadge = nullptr;
    QPushButton* m_headerAdminBtn = nullptr;
    QPushButton* m_headerRestoreBtn = nullptr;
    QPushButton* m_headerTranslatorBtn = nullptr;
    bool m_sessionRestoreCreated = false;
    bool m_skipRestorePromptThisSession = false;
    SelectionTranslator* m_selTranslator = nullptr;
    StereoSwitcherEngine* m_stereoSwitcherEngine = nullptr;
    StereoSwitcherWidget* m_stereoSwitcherWidget = nullptr;
    StereoTreeWidget* m_stereoTreeWidget = nullptr;
    StereoTalkEngine* m_stereoTalkEngine = nullptr;
    StereoTalkWidget* m_stereoTalkWidget = nullptr;
    StereoTalkIndicatorWidget* m_stereoTalkIndicator = nullptr;
    QSystemTrayIcon* m_stereoTalkTray = nullptr;
    QSystemTrayIcon* m_switcherTray = nullptr;
    QSystemTrayIcon* m_translatorTray = nullptr;
    QAction* m_trayToggleAct = nullptr;
    bool m_sidebarCollapsed = false;
    bool m_compactView = false;
    QVector<QPushButton*> m_navButtons;
    QPushButton* m_donateSideBtn = nullptr;
    QPushButton* m_avExclSideBtn = nullptr;
    QPushButton* m_statusBadge = nullptr;

    // Вкладка "Настройки системы"
    QTreeWidget* m_sysCatTree = nullptr;
    QVBoxLayout* m_sysCardsLayout = nullptr;
    QLabel* m_sysFeedbackLabel = nullptr;
    QVector<SystemTweakItem> m_systemTweaks;

    // Вкладка "Контекстное меню" (Песочница + Инспектор)
    QComboBox* m_viewModeCombo = nullptr;
    QPushButton* m_globalClassicToggleBtn = nullptr;
    QComboBox* m_targetCombo = nullptr;
    QComboBox* m_quickExtCombo = nullptr;
    QLineEdit* m_filePathEdit = nullptr;
    QTreeWidget* m_entriesTree = nullptr;
    ContextMenuSandboxWidget* m_sandboxWidget = nullptr;
    int m_selectedCtxIdx = -1;
    QLabel* m_inspBadgeLbl = nullptr;
    QLabel* m_inspNoteLbl = nullptr;
    QLabel* m_inspIconPreview = nullptr;
    QLabel* m_inspKeyPathLbl = nullptr;
    QLineEdit* m_inspTitleEdit = nullptr;
    QLineEdit* m_inspCmdEdit = nullptr;
    QLineEdit* m_inspIconEdit = nullptr;
    QLineEdit* m_inspAppliesToEdit = nullptr;
    QComboBox* m_inspPosCombo = nullptr;
    class QKeySequenceEdit* m_inspHotkeyEdit = nullptr;
    QComboBox* m_ctxConfigCombo = nullptr;
    struct ContextHotkeyBinding {
        QString entryKey;
        QString title;
        QString command;
        QString sequence;
    };
    QVector<ContextHotkeyBinding> m_ctxHotkeys;
    class QAbstractNativeEventFilter* m_hotkeyEventFilter = nullptr;
    QCheckBox* m_inspVisibleChk = nullptr;
    QCheckBox* m_inspSepBeforeChk = nullptr;
    QCheckBox* m_inspSepAfterChk = nullptr;
    QCheckBox* m_inspExtendedChk = nullptr;
    QCheckBox* m_inspUacChk = nullptr;
    QCheckBox* m_inspNoWorkDirChk = nullptr;
    QPushButton* m_inspSaveBtn = nullptr;
    QPushButton* m_inspDupBtn = nullptr;
    QPushButton* m_inspRegeditBtn = nullptr;
    QPushButton* m_inspDelBtn = nullptr;
    QPushButton* m_inspUpBtn = nullptr;
    QPushButton* m_inspDownBtn = nullptr;
    QPushButton* m_ctxMoveUpBtn = nullptr;
    QPushButton* m_ctxMoveDownBtn = nullptr;
    QPushButton* m_ctxRenameBtn = nullptr;
    QPushButton* m_ctxSepBtn = nullptr;
    QPushButton* m_ctxDelBtn = nullptr;
    QTabWidget* m_ctxSideTabs = nullptr;
    QListWidget* m_quickFoldersList = nullptr;
    QComboBox* m_installedAppsCombo = nullptr;
    QLineEdit* m_customTitleEdit = nullptr;
    QLineEdit* m_customCmdEdit = nullptr;
    QLineEdit* m_customSubEdit = nullptr;
    QCheckBox* m_customSepCheck = nullptr;
    QCheckBox* m_topLabelsCheck = nullptr;
    QComboBox* m_presetsCombo = nullptr;
    QLineEdit* m_quickTitleEdit = nullptr;
    QLineEdit* m_quickCmdEdit = nullptr;
    QCheckBox* m_quickAdminCheck = nullptr;
    QComboBox* m_quickFoldersCombo = nullptr;
    QLabel* m_ctxFeedbackLabel = nullptr;
    QTimer* m_ctxRescanTimer = nullptr;
    ContextMenuPreviewWidget* m_previewWidget = nullptr;

    // Вкладка "Программы Win 11"
    QTreeWidget* m_appsCatTree = nullptr;
    QComboBox* m_appsProfileCombo = nullptr;
    QComboBox* m_appsViewCombo = nullptr;
    QStackedWidget* m_appsViewStack = nullptr;
    QScrollArea* m_appsTileScroll = nullptr;
    QWidget* m_appsTileHost = nullptr;
    QGridLayout* m_appsTileGrid = nullptr;
    QProgressBar* m_appsProgressBar = nullptr;
    QTableWidget* m_builtinAppsTable = nullptr;
    QLabel* m_appsFeedbackLabel = nullptr;

    // Вкладка "Обновления и драйверы"
    QLabel* m_wuStatusLbl = nullptr;
    QPushButton* m_wuToggleBtn = nullptr;
    FluentAnimatedProgressBar* m_wuAnimBar = nullptr;
    QProgressBar* m_wuProgressBar = nullptr;
    QTableWidget* m_wuTable = nullptr;
    QVector<AvailableUpdateItem> m_wuFoundItems;
    QLabel* m_wuFeedbackLabel = nullptr;
    bool m_wuBusy = false;

    // Вкладка "Рекомендуемый софт"
    QComboBox* m_recSoftCatCombo = nullptr;
    QLineEdit* m_recSoftSearchEdit = nullptr;
    FluentAnimatedProgressBar* m_recSoftProgressBar = nullptr;
    QTableWidget* m_recSoftTable = nullptr;
    QStackedWidget* m_recSoftViewStack = nullptr;
    QScrollArea* m_recSoftCardsScroll = nullptr;
    QWidget* m_recSoftCardsContainer = nullptr;
    QPushButton* m_recSoftViewBtns[4]{};
    int m_recSoftViewMode = 0; // 0=Плитки(56px), 1=Сетка(64px), 2=Список(36px), 3=Таблица(28px)
    QSet<QString> m_recSoftCheckedIds;
    QString m_recSoftSelectedId;
    PillExpandButton* m_recSoftInstallBtn = nullptr;
    QLabel* m_recSoftFeedHint = nullptr;
    QLabel* m_recSoftFeedbackLabel = nullptr;
    bool m_recSoftBusy = false;
    bool m_recSoftIconsFetching = false;
    QVector<RecommendedAppItem> m_recSoftItems;
    void openRecommendedAdminDialog();
    void updateRecommendedInstallBtn();

    // Вкладка "Удаление программ" (Apple Tiles / Grid / Compact / Table + группировка + автоанализ)
    QComboBox* m_uninstDriveCombo = nullptr;
    QComboBox* m_uninstViewCombo = nullptr;
    QComboBox* m_uninstSafetyCombo = nullptr;
    QCheckBox* m_uninstGroupChk = nullptr;
    QCheckBox* m_uninstCleanLeftoversChk = nullptr;
    QLineEdit* m_uninstSearchEdit = nullptr;
    QLabel* m_uninstAnalysisLbl = nullptr;
    QStackedWidget* m_uninstViewStack = nullptr;
    AppCatalogWidget* m_uninstCatalog = nullptr;
    QTableWidget* m_uninstTable = nullptr;
    int m_uninstSelectedIdx = -1;
    QPushButton* m_addToQueueBtn = nullptr;
    QListWidget* m_uninstQueueList = nullptr;
    QPushButton* m_runQueueBtn = nullptr;
    QPushButton* m_clearQueueBtn = nullptr;
    QLabel* m_uninstFeedbackLabel = nullptr;
    QVector<int> m_uninstQueueIndices;

    // Вкладка "Автозапуск" (плитки профилей + индивидуальные таймеры + иконка в трее)
    QTableWidget* m_startupTable = nullptr;
    QComboBox* m_startupProfileCombo = nullptr;
    QString m_selectedStartupProfId;
    QWidget* m_startupTilesHost = nullptr;
    QHBoxLayout* m_startupTilesLayout = nullptr;
    QTimer* m_startupRestoreTimer = nullptr;
    QTimer* m_startupItemTickTimer = nullptr;
    QHash<QString, qint64> m_startupItemTimerEndMs;
    QHash<QString, bool> m_startupItemTimerTargetEnable;
    QLabel* m_startupFeedbackLabel = nullptr;
    QSystemTrayIcon* m_startupTray = nullptr;

    // Вкладка "Службы" (плитки пресетов + все службы Windows + поиск)
    FluentAnimatedProgressBar* m_svcTotalLoadBar = nullptr;
    QLineEdit* m_svcSearchEdit = nullptr;
    QComboBox* m_svcFilterCombo = nullptr;
    QTableWidget* m_servicesTable = nullptr;
    QLabel* m_svcDetailsLabel = nullptr;
    QLabel* m_svcFeedbackLabel = nullptr;

    // Вкладка "Очистка и ОЗУ"
    QSystemTrayIcon* m_recycleBinTray = nullptr;
    QAction* m_rbTrayStatusAct = nullptr;
    QAction* m_rbTrayEmptyAct = nullptr;
    class QActionGroup* m_rbTimerGroup = nullptr;
    QTimer* m_rbPollTimer = nullptr;
    QTimer* m_rbAutoCleanTimer = nullptr;
    QLabel* m_cleanerBinBadgeLbl = nullptr;
    QCheckBox* m_cleanerBinTrayCheck = nullptr;
    QComboBox* m_cleanerBinTimerCombo = nullptr;
    qint64 m_lastRbBytes = -1;
    qint64 m_lastRbItems = -1;
    QProgressBar* m_ramBar = nullptr;
    QPropertyAnimation* m_ramAnim = nullptr;
    QLabel* m_ramStatsLabel = nullptr;
    TurboBoostButton* m_boostBtn = nullptr;
    QPushButton* m_runCleanBtn = nullptr;
    QPushButton* m_rescanCleanBtn = nullptr;
    QProgressBar* m_cleanerProgressBar = nullptr;
    QTableWidget* m_cleanupTable = nullptr;
    QLabel* m_cleanerFeedbackLabel = nullptr;
    bool m_cleanerBusy = false;

    // Вкладка "Диспетчер процессов" (плавные волны CPU/RAM/VRAM + анализ процессов)
    class Win11PerformanceWidget* m_win11PerfWidget = nullptr;
    QTimer* m_procTimer = nullptr;
    ResourceWaveGraphWidget* m_procCpuWave = nullptr;
    ResourceWaveGraphWidget* m_procRamWave = nullptr;
    ResourceWaveGraphWidget* m_procVramWave = nullptr;
    QProgressBar* m_procCpuBar = nullptr;
    QProgressBar* m_procRamBar = nullptr;
    QPropertyAnimation* m_procCpuAnim = nullptr;
    QPropertyAnimation* m_procRamAnim = nullptr;
    QLabel* m_procSummaryLabel = nullptr;
    QLineEdit* m_procSearchEdit = nullptr;
    QCheckBox* m_procPauseCheck = nullptr;
    QTableWidget* m_processTable = nullptr;
    QLabel* m_procFeedbackLabel = nullptr;
    QVector<RunningProcessInfo> m_processes;

    // Вкладка "Моды / Windhawk" + управление движком + фильтры и сортировка
    QLabel* m_whEngineStatusLbl = nullptr;
    QPushButton* m_whIconBtn = nullptr;
    QFrame* m_modsRecBar = nullptr;
    QLabel* m_modsRecDescLbl = nullptr;
    QPushButton* m_disableAllModsBtn = nullptr;
    QPushButton* m_restoreLastModsBtn = nullptr;
    QProgressBar* m_modsProgressBar = nullptr;
    bool m_modsBusy = false;
    QComboBox* m_recommendedPackCombo = nullptr;
    QComboBox* m_modsCategoryCombo = nullptr;
    QWidget* m_modCatRailHost = nullptr;
    QHBoxLayout* m_modCatRailLayout = nullptr;
    QVector<PillExpandButton*> m_modCatPillBtns;
    QComboBox* m_modsStateFilterCombo = nullptr;
    QComboBox* m_modsSortCombo = nullptr;
    QLineEdit* m_modsSearchEdit = nullptr;
    QCheckBox* m_onlyFavoritesCheck = nullptr;
    QTableWidget* m_modsTable = nullptr;
    class QSplitter* m_modsMainSplitter = nullptr;
    class QTabWidget* m_modsTabWidget = nullptr;
    QTableWidget* m_catalogTable = nullptr;
    QComboBox* m_catalogFilterCombo = nullptr;
    QLabel* m_catalogStatusLbl = nullptr;
    QPushButton* m_catalogRefreshBtn = nullptr;
    QVector<WindhawkCatalogMod> m_catalogMods;
    bool m_catalogLoading = false;
    QScrollArea* m_modRightWindowScroll = nullptr;
    QVBoxLayout* m_modRightWindowLayout = nullptr;
    QLabel* m_modsFeedbackLabel = nullptr;
    bool m_syncingModControls = false;

    // Вкладка "ИИ-помощник"
    QLabel* m_aiStatusLbl = nullptr;
    QLineEdit* m_aiEndpointEdit = nullptr;
    QLineEdit* m_aiModelEdit = nullptr;
    QLineEdit* m_aiPromptEdit = nullptr;
    QTextEdit* m_aiOutputEdit = nullptr;
    QCheckBox* m_aiGlobalTrCheck = nullptr;
    QProgressBar* m_aiProgressBar = nullptr;
    bool m_aiBusy = false;
    QHash<QString, QHash<QString, QString>> m_modSettingsBackup;

    QVector<ScannedMenuEntry> m_scannedEntries;
    QVector<InstalledAppCandidate> m_installedCandidates;
    QVector<ContextPresetItem> m_presets;
    QVector<BuiltinAppEntry> m_builtinApps;
    QVector<InstalledProgram> m_installedPrograms;
    QVector<StartupEntry> m_startupEntries;
    QVector<WindowsServiceInfo> m_services;
    QVector<CleanupCategory> m_cleanupCats;
    QVector<SystemModItem> m_mods;
};
