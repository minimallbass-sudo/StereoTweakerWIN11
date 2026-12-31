#pragma once
#include <QWidget>
#include <QStackedWidget>
#include <QPushButton>
#include <QLabel>
#include <QTableWidget>
#include <QLineEdit>
#include <QTextEdit>
#include <QComboBox>
#include <QCheckBox>
#include <QProgressBar>
#include <QTimer>
#include <QVBoxLayout>
#include <QPropertyAnimation>
#include "StereoTalkEngine.h"
#include "Win11UiKit.h"

// Круглый анимированный индикатор записи поверх всех окон
// (силуэт микрофона + горизонтальная S-бесконечность, реагирует на громкость)
class StereoTalkIndicatorWidget : public QWidget {
    Q_OBJECT
    Q_PROPERTY(qreal visualOpacity READ visualOpacity WRITE setVisualOpacity)
public:
    explicit StereoTalkIndicatorWidget(QWidget* parent = nullptr);

    void showState(StereoTalkEngine::State st, const QString& hintText = QString());
    void setMicLevel(float level);
    void setElapsedMs(qint64 ms);
    void hideSmoothly();

    qreal visualOpacity() const { return m_visualOpacity; }
    void setVisualOpacity(qreal v);

signals:
    void cancelRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    StereoTalkEngine::State m_state = StereoTalkEngine::State::Idle;
    float m_level = 0.0f;
    float m_smoothLevel = 0.0f;
    qint64 m_elapsedMs = 0;
    qreal m_phase = 0.0;
    qreal m_visualOpacity = 0.0;
    QString m_hint;
    QTimer* m_animTimer = nullptr;
    QTimer* m_hideDelayTimer = nullptr;
    QPropertyAnimation* m_fadeAnim = nullptr;
};

// Простая плавная диаграмма активности за 14 дней для вкладки «Обзор»
class StereoTalkActivityChart : public QWidget {
    Q_OBJECT
public:
    explicit StereoTalkActivityChart(QWidget* parent = nullptr);
    void setData(const QVector<QPair<QString, int>>& days);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QVector<QPair<QString, int>> m_days;
};

// Основной виджет модуля StereoTalk (боковое меню как в «Говори»)
class StereoTalkWidget : public QWidget {
    Q_OBJECT
public:
    explicit StereoTalkWidget(StereoTalkEngine* engine, QWidget* parent = nullptr);
    void refreshAll();
    void openSettingsSubpage();
    void openHelpSubpage();

private:
    QWidget* createOverviewPage();
    QWidget* createHistoryPage();
    QWidget* createCommandsPage();
    QWidget* createAutoReplacePage();
    QWidget* createDictionaryPage();
    QWidget* createMediaPage();
    QWidget* createSettingsPage();
    QWidget* createHelpPage();

    void switchSubpage(int idx);
    void refreshOverview();
    void refreshHistory();
    void refreshCommands();
    void refreshAutoReplace();
    void refreshDictionary();
    void refreshModelsUi();
    void syncSettingsUiFromEngine();
    void pushSettingsFromUi();

    StereoTalkEngine* m_engine = nullptr;
    QStackedWidget* m_subStack = nullptr;
    QVector<QPushButton*> m_subNavButtons;
    QLabel* m_footerModelLbl = nullptr;

    // Обзор
    QLabel* m_statCountLbl = nullptr;
    QLabel* m_statTodayLbl = nullptr;
    QLabel* m_statWordsLbl = nullptr;
    QLabel* m_statSavedLbl = nullptr;
    QLabel* m_overviewEngineLbl = nullptr;
    QPushButton* m_quickRecBtn = nullptr;
    StereoTalkActivityChart* m_chart = nullptr;
    QTableWidget* m_recentTable = nullptr;

    // История
    QLineEdit* m_histSearchEdit = nullptr;
    QTableWidget* m_histTable = nullptr;

    // Команды
    QTableWidget* m_cmdTable = nullptr;

    // Автозамена
    QTableWidget* m_replaceTable = nullptr;

    // Словарь
    QTableWidget* m_dictTable = nullptr;

    // Аудио и видео
    QLineEdit* m_mediaPathEdit = nullptr;
    Win11ToggleSwitch* m_mediaTransEnChk = nullptr;
    QProgressBar* m_mediaProgBar = nullptr;
    QLabel* m_mediaStatusLbl = nullptr;
    QTextEdit* m_mediaOutEdit = nullptr;
    QTextEdit* m_mediaEnEdit = nullptr;

    // Настройки
    bool m_syncingUi = false;
    QComboBox* m_hotkeyCombo = nullptr;
    Win11ToggleSwitch* m_holdModeChk = nullptr;
    Win11ToggleSwitch* m_escCancelChk = nullptr;
    Win11ToggleSwitch* m_soundCueChk = nullptr;
    Win11ToggleSwitch* m_enableTrEnChk = nullptr;
    Win11ToggleSwitch* m_alwaysTrEnChk = nullptr;
    Win11ToggleSwitch* m_showTrPopupChk = nullptr;
    QLineEdit* m_testLineEdit = nullptr;
    QLabel* m_testResultLbl = nullptr;
    QComboBox* m_micCombo = nullptr;
    QProgressBar* m_micLevelBar = nullptr;
    QPushButton* m_micTestBtn = nullptr;
    Win11ToggleSwitch* m_remHesitationsChk = nullptr;
    Win11ToggleSwitch* m_remParasitesChk = nullptr;
    QComboBox* m_insertModeCombo = nullptr;
    QLabel* m_engineStatusLbl = nullptr;
    QPushButton* m_installEngineBtn = nullptr;
    QProgressBar* m_dlProgBar = nullptr;
    QLabel* m_dlStatusLbl = nullptr;
    QPushButton* m_dlCancelBtn = nullptr;
    QWidget* m_modelsListHost = nullptr;
    QVBoxLayout* m_modelsListLayout = nullptr;
    Win11ToggleSwitch* m_autostartChk = nullptr;
    Win11ToggleSwitch* m_startMinChk = nullptr;
    Win11ToggleSwitch* m_minToTrayChk = nullptr;
    Win11ToggleSwitch* m_saveHistChk = nullptr;
    QComboBox* m_retentionCombo = nullptr;
};
