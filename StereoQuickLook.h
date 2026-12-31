#pragma once
#include <QWidget>
#include <QString>
#include <QStringList>
#include <QPoint>
#include <QImage>
#include <QTimer>
#include <QRect>
#include <atomic>
#include <windows.h>

class QLabel;
class QPushButton;
class QSlider;
class QPlainTextEdit;
class QStackedWidget;
class QMovie;
class QPropertyAnimation;
class QTextBrowser;
class QHBoxLayout;
class QTreeWidget;

struct StereoQuickLookSettings {
    bool enabled = true;
    int hotkeyPreset = 0;         // 0=Space, 1=Alt+Space, 2=F3, 3=Ctrl+Q, 4=Off, 5=Double Alt, 6=Double Ctrl, 7=Double Shift, 8=F4, 9=Tab
    bool hoverTriggerEnabled = true;
    int hoverDelayMs = 700;       // 250..3000 мс задержки при наведении на файл
    QString ffmpegPath;           // Пусто = автопоиск ffmpeg.exe на дисках и в PATH
    bool useFfmpegForVideo = true;
    bool useFfmpegForAudio = true;
    bool useFfmpegForImages = true;
    bool autoPlayMedia = true;
    bool showWaveform = true;
    int defaultVolume = 85;       // 0..100
    int windowSizePreset = 1;     // 0=Компактный (580x440), 1=Обычный (740x560), 2=Крупный (940x680), 3=Свой размер
    int customWidth = 760;        // 360..1600
    int customHeight = 560;       // 280..1100
    bool closeOnOutsideClick = true;    // Закрывать окно предпросмотра при клике вне окна
    bool audioCompactPlayerOnly = true; // Аудио открывать только кнопками Play/Prev/Next на помощнике без окна

    // Vision AI (распознавание фото)
    int visionProvider = 0;       // 0=Авто (API -> Ollama -> Pollinations Free), 1=Бесплатный Pollinations, 2=Свой API (Groq/Gemini/OpenRouter/OpenAI), 3=Локальная Ollama
    QString visionApiUrl;
    QString visionApiKey;
    QString visionModel;
};

// Холст предпросмотра изображений с поворотом, зумом колёсиком, FFmpeg-декодером и экранной лупой
class QuickLookImageCanvas : public QWidget {
    Q_OBJECT
public:
    explicit QuickLookImageCanvas(QWidget* parent = nullptr);
    void setImagePath(const QString& path);
    void setDirectImage(const QImage& img);
    void rotateBy(int deltaDeg);
    void setLoupeEnabled(bool on);
    bool isLoupeEnabled() const { return m_loupeOn; }
    void resetZoom();
    void adjustZoom(double factor);
    int rotationDegrees() const { return m_rotDeg; }
    QImage currentRenderedImage() const;
    QSize naturalImageSize() const;

signals:
    void openRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    QImage m_origImg;
    QMovie* m_movie = nullptr;
    int m_rotDeg = 0;
    double m_zoom = 1.0;
    bool m_loupeOn = false;
    bool m_mouseInside = false;
    QPoint m_mousePos;
};

// Векторные иконки кнопок нижней панели предпросмотра (Windows 11 Fluent 2)
enum class QuickLookIcon {
    Prev,
    Next,
    RotateLeft,
    RotateRight,
    Loupe,
    Copy,
    Edit,
    AiSparkle,
    SeekBack10,
    SeekFwd10,
    Camera,
    AudioNote,
    GifFilm,
    Play,
    LinkPath,
    OpenExternal,
    Folder,
    Trash
};

// Плавающая нижняя панель инструментов (кнопки плавно раздвигаются в пилюли с подписями при наведении)
class QuickLookBottomDock : public QWidget {
    Q_OBJECT
public:
    explicit QuickLookBottomDock(QWidget* parent = nullptr);
    void clearButtons();
    QPushButton* addToolButton(QuickLookIcon icon, const QString& pillLabel, const QString& tooltip, bool accent = false, bool checkable = false);
    void flyOutUnder(const QRect& popupRect);
    void flyInAndHide(const QRect& popupRect);
    void recenterForDynamicWidth();

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QHBoxLayout* m_row = nullptr;
    QPropertyAnimation* m_geoAnim = nullptr;
    QPropertyAnimation* m_opAnim = nullptr;
    int m_anchorCenterX = 0;
    int m_anchorY = 0;
    bool m_isFlying = false;
};

// Всплывающее окно предпросмотра Stereo Quick Look (Windows 11 Fluent 2 + 4 3D-квадратика по углам + FFmpeg)
class StereoQuickLookPopup : public QWidget {
    Q_OBJECT
public:
    explicit StereoQuickLookPopup(QWidget* parent = nullptr);
    ~StereoQuickLookPopup() override;

    void openForFile(const QString& filePath, const QPoint& anchorPos);
    void closeWithAnimation();
    HWND dockHwnd() const;
    bool isPointInsidePopupOrDockPhysical(POINT pt) const;

signals:
    void popupClosed(const QPoint& centerPos);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    void setupUi();
    void loadCurrentFile();
    void rebuildBottomDock();
    void adaptWindowRectForContent(const QSize& contentSz, const QPoint& anchorPos, bool animateOpen);
    void stopMedia();
    void togglePlayPause();
    void seekMediaMs(qint64 ms);
    void updateMediaTick();
    void requestVideoFrameAtMs(qint64 ms);
    void saveCurrentVideoFrame();
    void quickConvertMedia(const QString& targetExt);
    void stepSiblingImage(int delta);
    void openInWin11PhotosEdit();
    void recognizeImageWithAi();
    void deleteSelectedFolderItems();

    QString m_filePath;
    QPoint m_lastAnchorPos;
    QStringList m_siblingImages;
    int m_siblingIdx = -1;
    std::atomic<int> m_loadToken{0};
    qreal m_cornerPhase = 0.0;
    int m_targetPopupW = 740;
    QTimer* m_cornerTimer = nullptr;

    QLabel* m_headerTitle = nullptr;
    QLabel* m_headerMeta = nullptr;
    QStackedWidget* m_stack = nullptr;
    QuickLookBottomDock* m_dock = nullptr;

    // 0: Фото
    QuickLookImageCanvas* m_imgCanvas = nullptr;
    QPushButton* m_loupeBtn = nullptr;
    QPushButton* m_aiVisionBtn = nullptr;
    QTextBrowser* m_aiResultBox = nullptr;

    // 1: Аудио / Видео (FFmpeg + FFprobe + MCI)
    QLabel* m_mediaPreviewLbl = nullptr;
    QLabel* m_mediaInfoLbl = nullptr;
    QPushButton* m_playPauseBtn = nullptr;
    QSlider* m_seekSlider = nullptr;
    QLabel* m_timeLbl = nullptr;
    QSlider* m_volSlider = nullptr;
    QTimer* m_mediaTimer = nullptr;
    QString m_mciAlias;
    QString m_tempAudioWav;
    QImage m_lastVideoFrame;
    qint64 m_mediaDurationMs = 0;
    qint64 m_currentPosMs = 0;
    qint64 m_lastFrameFetchMs = -10000;
    bool m_mediaPlaying = false;
    bool m_mediaIsVideo = false;
    bool m_seekingByUser = false;
    bool m_frameFetchBusy = false;

    // 2: Текст / Код / Архивы
    QPlainTextEdit* m_textEdit = nullptr;

    // 3: Прочие файлы
    QLabel* m_otherIconLbl = nullptr;
    QLabel* m_otherInfoLbl = nullptr;

    // 4: Папки (список с весом файлов и асинхронным весом подпапок)
    QTreeWidget* m_folderTree = nullptr;

    QLabel* m_statusLbl = nullptr;
    qint64 m_openedAtMs = 0;
    bool m_closing = false;
    bool m_topRightTileHover = false;
};

// Глобальный движок Stereo Quick Look (горячая клавиша + точный hover по файлам + FFmpeg + Vision AI)
class StereoQuickLookEngine : public QObject {
    Q_OBJECT
public:
    static StereoQuickLookEngine& instance();

    static StereoQuickLookSettings loadSettings();
    static void saveSettings(const StereoQuickLookSettings& s);

    static QString findFfmpegPath(bool forceRescan = false);
    static QString findFfprobePath(bool forceRescan = false);
    static QString findFfplayPath(bool forceRescan = false);
    static QString ffmpegVersionSummary();

    void applySettings(const StereoQuickLookSettings& s);
    void start();
    void stop();

    void previewFileAtCursor(const QString& filePath, const QPoint& cursorPos);
    bool isPopupVisible() const;
    bool isAudioOverlayActive() const { return m_audioOverlayActive; }
    void closePopup();
    void stopAudioOverlay();
    bool isPhysicalPointInPopup(POINT pt) const;
    qint64 popupOpenedAtMs() const { return m_popupOpenedAtMs; }

    static QString queryExplorerSelectedFile(bool onlyIfForegroundOrUnderCursor, const QPoint& cursorPos);
    static QString queryFileDirectlyUnderCursor(const QPoint& cursorPos);

private:
    StereoQuickLookEngine();
    ~StereoQuickLookEngine() override;

    void installKeyboardHook();
    void uninstallKeyboardHook();
    void installMouseHook();
    void uninstallMouseHook();
    void pollHoverTrigger();
    void startAudioOverlayFile(const QString& filePath, const QPoint& cursorPos);
    void playAudioOverlayCurrent();
    void stepAudioOverlay(int delta);
    void toggleAudioOverlayPlayPause();

    StereoQuickLookSettings m_settings;
    StereoQuickLookPopup* m_popup = nullptr;
    QTimer* m_hoverTimer = nullptr;
    QPoint m_lastCursorPos;
    qint64 m_hoverStillSinceMs = 0;
    qint64 m_popupOpenedAtMs = 0;
    QString m_lastHoveredFile;
    bool m_hoverTriggeredForCurrentStop = false;

    bool m_audioOverlayActive = false;
    bool m_audioOverlayPlaying = false;
    QStringList m_audioSiblings;
    int m_audioIdx = -1;
    QString m_audioMciAlias;
    QString m_audioTempWav;
    std::atomic<int> m_audioToken{0};
};
