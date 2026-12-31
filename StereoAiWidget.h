#pragma once
#include <QWidget>
#include <QPixmap>
#include <QRectF>
#include <QJsonArray>
#include <QVector>
#include <functional>

class QLineEdit;
class QTextBrowser;
class QPropertyAnimation;
class QLabel;
class QSystemTrayIcon;
class QPushButton;
class QComboBox;

struct StereoAgentBinding {
    QString trigger;
    QString path;
};

struct StereoAgentSkill {
    QString name;
    QString instruction;
    bool enabled = true;
};

enum class AgentSoundEvent {
    Click = 0,      // При нажатии на виджет
    Thinking = 1,   // Когда агент думает
    Reply = 2,      // При получении ответа
    Select = 3,     // При выборе пункта / капсулы
    Minimize = 4,   // При сворачивании
    Disable = 5,    // При отключении / скрытии
    Send = 6,       // При отправке запроса
    VoiceInput = 7  // При нажатии голосового ввода
};

struct StereoAgentSettings {
    bool autoExpandOnDrop = true;
    bool soundCue = true;
    int cueStyle = 0;           // 0=колокольчик, 1=мягкий импульс, 2=высокий пинг
    bool escCloses = true;
    bool globalHotkey = true;
    int hotkeyPreset = 0;       // 0=Ctrl+Alt+Space, 1=Ctrl+Shift+Space, 2=Alt+Space, 3=Ctrl+Alt+A, 4=Double Alt, 5=Double Ctrl, 6=Double Shift, 7=Right Alt, 8=F8
    int orbSize = 116;          // 96, 116, 136
    int orbColorTheme = 0;      // 0=Синий, 1=Изумрудный, 2=Фиолетовый, 3=Янтарный, 4=Коралловый
    bool hourlyChimeEnabled = true;
    bool hourlyVoiceTimeEnabled = false; // озвучивать время каждый час голосом
    int pomodoroMinutes = 25;   // 5..90 мин
    bool ttsEnabled = true;
    int ttsRate = 0;            // -10..+10
    bool showTrayIcon = true;
    bool mediaButtonEnabled = true;
    bool autoHideEnabled = true;
    int autoHideSeconds = 15;   // 5..300 сек до плавного исчезновения
    bool hotCornerEnabled = true; // появление при наведении и удержании в углу экрана
    int hotCornerHoldMs = 700;  // 200..3000 мс удержания в углу до появления
    int singleClickAction = 1;  // 0=Нет, 1=Stereo Start (полный), 2=Stereo Start (облегчённый), 3=Системный Пуск, 4=Быстрый чат
    bool pinnedPosition = false; // закрепить помощника к выбранному месту
    QPoint pinnedPoint;          // закреплённые координаты (topLeft)
    QStringList contextMenuOrder; // порядок пунктов ПКМ-меню
    QStringList hiddenContextMenuItems; // скрытые пункты ПКМ-меню
    QString micDevice;
    QString systemPrompt;
};

struct StereoAgentReminder {
    QString id;
    QString title;
    qint64 targetEpochMs = 0;
    int totalSec = 0;
    bool isTimer = true;
    QString soundPath;          // индивидуальный звук (.wav/.mp3); пусто = встроенный timer_bell.wav
    bool wakeFromSleep = true;  // будить ПК через SetWaitableTimer(fResume=TRUE)
    bool wakeTaskScheduler = false; // будить даже при закрытой программе (WakeToRun)
};

struct StereoPromoToastSettings {
    bool enabled = false;       // Выключено по умолчанию — включается в Админке
    int intervalSeconds = 300;  // как часто вылетает (10..36000 сек)
    int durationSeconds = 8;    // через сколько секунд исчезает (3..120 сек)
    QString clickUrl;           // ссылка для кнопки / клика (необязательно)
    QString buttonText;         // текст кнопки со ссылкой (напр. «Подробнее ↗»)
    QString imagePath;          // путь к картинке или URL (необязательно)
    QStringList messages;       // предложения (по одному на строку)
};

// Живой синий 3D-значок Stereo Agent (дыхание, покачивание, летающая горизонтальная «S»-бесконечность)
class StereoAiOrb : public QWidget {
public:
    explicit StereoAiOrb(QWidget* parent = nullptr, int sizePx = 112);
    static void drawOrb(class QPainter& p, QRectF box, qreal phase);
    static void drawSplitCornerTiles(class QPainter& p, QRectF windowRect, qreal phase, qreal tileSize = 16.0);
    static void drawAnimatedTiles(class QPainter& p, QRectF windowRect, qreal phase, qreal splitT, qreal bellT = 0.0, bool topRightCloseHover = false);
protected:
    void paintEvent(QPaintEvent*) override;
private:
    qreal m_phase = 0;
};

// Плавающий виджет Stereo Agent:
// - крупный живой 3D-шар с орбитой-бесконечностью (60 fps)
// - при перетаскивании на окно сразу захватывает контекст и раскрывается в чат
// - при воспроизведении музыки через ~2.5 сек плавно выезжает 3D-кнопка паузы/плей
// - по правому клику вверх или вниз вылетают полупрозрачные капсулы быстрого запуска
class StereoAiWidget : public QWidget {
    Q_OBJECT
public:
    static StereoAiWidget& instance();
    void showWidget();
    void toggleWidget();
    void applySettings(const StereoAgentSettings& s);
    void playCue(bool startCue = true);
    void playEventSound(AgentSoundEvent ev);
    void triggerTest();
    void submitExternalPrompt(const QString& text);
    void setMediaPlayingHint(bool playing);
    void sendPlayPauseKey();
    void showPromoToastNow();
    void showNotification(const QString& title, const QString& message, int durationSec = 7,
                          const QString& clickUrl = QString(), const QString& imagePath = QString(),
                          const QString& buttonText = QString());
    void reloadPromoToastSettings();
    void triggerOrbitalBanner(const QString& text, int durationMs = 6200);
    void triggerBellAlert(int durationMs = 6000);
    void hideToNearestEdge();
    void flyOutFromEdge();
    void openRemindersDialog();
    void addTimer(int seconds, const QString& title, const QString& soundPath = QString(), bool wakeFromSleep = true, bool wakeTaskScheduler = false);
    void addReminder(qint64 targetEpochMs, const QString& title, const QString& soundPath = QString(), bool wakeFromSleep = true, bool wakeTaskScheduler = false);
    void removeReminderById(const QString& id);
    static void playReminderSoundFile(const QString& soundPath);
    void openStartMenu(bool open);
    void testStartMenu();
    void openMediaInsideTiles(bool open);
    void startPomodoro(int minutes = -1);
    void stopPomodoro();
    void flyToCursorForQuickLook(const QPoint& cursorPos, std::function<void()> onArrived);
    void returnFromQuickLook(const QPoint& fromCenterPos = QPoint());
    void startQuickLookAudioOverlay(const QPoint& cursorPos, const QString& trackTitle,
                                    std::function<void()> onPlayPause,
                                    std::function<void()> onPrev,
                                    std::function<void()> onNext,
                                    std::function<void()> onClose);
    void updateQuickLookAudioOverlay(const QString& trackTitle, bool isPlaying);
    void stopQuickLookAudioOverlay();

    static QString remindersFilePath();
    static QVector<StereoAgentReminder> loadReminders();
    static void saveReminders(const QVector<StereoAgentReminder>& list);

    static StereoPromoToastSettings loadPromoToastSettings();
    static void savePromoToastSettings(const StereoPromoToastSettings& p);
    static QVector<QPair<QString, QString>> defaultContextMenuSchema();

    static QString soundEventKey(AgentSoundEvent ev);
    static QString soundEventLabel(AgentSoundEvent ev);
    static QString customSoundPath(AgentSoundEvent ev);
    static void setCustomSoundPath(AgentSoundEvent ev, const QString& path);
    static void playGlassSoundByKey(const QString& key, bool isAppSound = true);
    static void openAllSoundsDialog(QWidget* parent = nullptr);

    static StereoAgentSettings loadSettings();
    static void saveSettings(const StereoAgentSettings& s);

    static QString historyFilePath();
    static QJsonArray loadHistory();
    static void appendHistory(const QString& question, const QString& answer, const QString& windowTitle);
    static void clearHistory();

    static QString bindingsFilePath();
    static QVector<StereoAgentBinding> loadBindings();
    static void saveBindings(const QVector<StereoAgentBinding>& list);

    static QString skillsFilePath();
    static QVector<StereoAgentSkill> loadSkills();
    static void saveSkills(const QVector<StereoAgentSkill>& list);
    static QString activeSkillsPromptSuffix();

signals:
    void historyChanged();
    void chatsChanged();
    void voiceButtonClicked();
    void openMainAppRequested();

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void changeEvent(QEvent*) override;
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;

private:
    StereoAiWidget();
    ~StereoAiWidget() override;
    void expand(bool on);
    void collapseAllModes();
    void setNoActivateStyle(bool noActivate);
    void refreshQuickChatList();
    void loadQuickChatSession(const QString& sessionId);
    void rebuildStartMenuResults(const QString& query);
    void rescheduleWakeTimers();
    static void registerWakeSchedulerTask(const StereoAgentReminder& r);
    static void removeWakeSchedulerTask(const QString& id);
    void snapToEdge();
    void animateTo(const QRect& r, int ms = 420);
    void captureUnder();
    void ask();
    void searchGoogleInline();
    void enforceTop();
    void registerHotkey(bool enable);
    void updateTrayIcon();
    void showCapsuleMenu();
    void hideCapsuleMenu();
    void pollMediaState();
    void pollAutoHideAndCorner();
    void showPromoToast();
    void hidePromoToast();
    void scheduleNextPromoToast();

    bool m_expanded = false, m_dragging = false, m_moved = false;
    bool m_startMenuOpen = false;
    QTimer* m_startOutsideTimer = nullptr;
    QTimer* m_singleClickTimer = nullptr;
    qint64 m_startOpenedMs = 0;
    bool m_mediaTileOpen = false;
    bool m_hotkeyRegistered = false;
    bool m_mediaActive = false;
    bool m_mediaPinned = false;
    bool m_isPlaying = true;
    QString m_mediaTrackTitle;
    bool m_autoHidden = false;
    bool m_cornerLatched = false;
    bool m_inCornerNow = false;
    qint64 m_cornerEnterMs = 0;
    qint64 m_lastInteractMs = 0;
    int m_promoIdx = 0;
    int m_lastChimeHour = -1;
    int m_pomodoroLeftSec = 0;
    QTimer* m_pomodoroTimer = nullptr;
    QVector<StereoAgentReminder> m_reminders;
    bool m_orbitBannerActive = false;
    qreal m_orbitBannerProgress = 0.0;
    int m_orbitBannerDurationMs = 6200;
    QString m_orbitBannerText;
    bool m_bellAlertActive = false;
    qreal m_bellAlertProgress = 0.0;
    int m_bellAlertDurationMs = 6000;
    QRect m_savedPosBeforeHide;
    int m_hiddenEdge = 1; // 0=Left, 1=Right, 2=Top
    bool m_topRightTileHover = false;
    QWidget* m_edgeGlowWin = nullptr;
    QPropertyAnimation* m_fadeAnim = nullptr;
    StereoPromoToastSettings m_promoSettings;
    qreal m_mediaDelaySec = 0.0;
    qreal m_mediaSlide = 0.0;
    qreal m_flipProgress = 0.0; // 0..1 плавный 3D-переворот Play <-> Pause
    bool m_flipping = false;
    qreal m_prevNextSlide = 0.0;
    QPoint m_dragOff;
    QRect m_collapsedRect;
    QRect m_quickLookReturnRect;
    bool m_quickLookActive = false;
    bool m_wasHiddenBeforeQuickLook = false;
    int m_qlFlyToken = 0;
    bool m_qlAudioActive = false;
    std::function<void()> m_qlAudioOnPlayPause;
    std::function<void()> m_qlAudioOnPrev;
    std::function<void()> m_qlAudioOnNext;
    std::function<void()> m_qlAudioOnClose;
    QPixmap m_shot;
    QString m_winInfo;
    StereoAgentSettings m_settings;
    QLineEdit* m_input = nullptr;
    QTextBrowser* m_out = nullptr;
    QLabel* m_ctxLbl = nullptr;
    QPushButton* m_hermesToggle = nullptr;
    QPushButton* m_chatVoiceBtn = nullptr;
    QWidget* m_chatPane = nullptr;
    QComboBox* m_quickChatCombo = nullptr;
    QString m_activeQuickChatId;
    QWidget* m_startPane = nullptr;
    QLineEdit* m_startSearchEdit = nullptr;
    QWidget* m_startAppsGridHost = nullptr;
    QWidget* m_mediaPane = nullptr;
    QLabel* m_mediaTileTitleLbl = nullptr;
    QPushButton* m_mediaTilePlayBtn = nullptr;
    QPropertyAnimation* m_geoAnim = nullptr;
    QSystemTrayIcon* m_tray = nullptr;
    QWidget* m_capsulePopup = nullptr;
    QWidget* m_mediaBtnWin = nullptr;
    QWidget* m_promoWin = nullptr;
    QTimer* m_promoTimer = nullptr;
    qreal m_phase = 0;
};
