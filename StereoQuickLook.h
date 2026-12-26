#pragma once
#include <QWidget>
#include <QString>
#include <QStringList>
#include <QPoint>
#include <QImage>
#include <QTimer>
#include <atomic>

class QLabel;
class QPushButton;
class QSlider;
class QPlainTextEdit;
class QStackedWidget;
class QMovie;
class QPropertyAnimation;
class QTextBrowser;

struct StereoQuickLookSettings {
    bool enabled = true;
    int hotkeyPreset = 0;         // 0=Пробел (Space), 1=Alt+Пробел, 2=F3, 3=Ctrl+Q, 4=Отключено
    bool hoverTriggerEnabled = true;
    int hoverDelayMs = 700;       // 250..3000 мс задержки при наведении на файл
    QString ffmpegPath;           // Пусто = автопоиск ffmpeg.exe на дисках и в PATH
    bool useFfmpegForVideo = true;
    bool useFfmpegForAudio = true;
    bool useFfmpegForImages = true;
    bool autoPlayMedia = true;
    bool showWaveform = true;
    int defaultVolume = 85;       // 0..100
    int windowSizePreset = 1;     // 0=Компактный (580x440), 1=Обычный (720x540), 2=Крупный (900x660)
    bool closeOnOutsideClick = true;   // Закрывать окно предпросмотра при клике вне окна
    bool audioCompactPlayerOnly = true; // Аудио открывать только кнопками Play/Prev/Next на помощнике без окна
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

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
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

// Всплывающее окно предпросмотра Stereo Quick Look (Windows 11 Fluent 2 + FFmpeg)
class StereoQuickLookPopup : public QWidget {
    Q_OBJECT
public:
    explicit StereoQuickLookPopup(QWidget* parent = nullptr);
    ~StereoQuickLookPopup() override;

    void openForFile(const QString& filePath, const QPoint& anchorPos);
    void closeWithAnimation();

signals:
    void popupClosed();

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    void setupUi();
    void loadCurrentFile();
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

    QString m_filePath;
    QStringList m_siblingImages;
    int m_siblingIdx = -1;
    std::atomic<int> m_loadToken{0};

    QLabel* m_headerTitle = nullptr;
    QLabel* m_headerMeta = nullptr;
    QStackedWidget* m_stack = nullptr;

    // 0: Фото
    QuickLookImageCanvas* m_imgCanvas = nullptr;
    QPushButton* m_prevImgBtn = nullptr;
    QPushButton* m_nextImgBtn = nullptr;
    QPushButton* m_loupeBtn = nullptr;
    QPushButton* m_aiVisionBtn = nullptr;
    QTextBrowser* m_aiResultBox = nullptr;

    // 1: Аудио / Видео (FFmpeg + FFprobe + MCI)
    QLabel* m_mediaPreviewLbl = nullptr;
    QLabel* m_mediaInfoLbl = nullptr;
    QPushButton* m_playPauseBtn = nullptr;
    QPushButton* m_snapFrameBtn = nullptr;
    QPushButton* m_convMp3Btn = nullptr;
    QPushButton* m_convGifBtn = nullptr;
    QPushButton* m_ffplayBtn = nullptr;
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

    // 3: Прочие файлы / Папки
    QLabel* m_otherIconLbl = nullptr;
    QLabel* m_otherInfoLbl = nullptr;

    QLabel* m_statusLbl = nullptr;
    qint64 m_openedAtMs = 0;
};

// Глобальный движок Stereo Quick Look (горячая клавиша + наведение + автопоиск FFmpeg)
class StereoQuickLookEngine : public QObject {
    Q_OBJECT
public:
    static StereoQuickLookEngine& instance();

    static StereoQuickLookSettings loadSettings();
    static void saveSettings(const StereoQuickLookSettings& s);

    // Автопоиск FFmpeg / FFprobe / FFplay на дисках системы и в PATH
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
    QRect popupFrameGeometry() const;
    qint64 popupOpenedAtMs() const { return m_popupOpenedAtMs; }

    static QString queryExplorerSelectedFile(bool onlyIfForegroundOrUnderCursor, const QPoint& cursorPos);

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

    // Встроенный компактный аудиоплеер без окна (кнопки на помощнике)
    bool m_audioOverlayActive = false;
    bool m_audioOverlayPlaying = false;
    QStringList m_audioSiblings;
    int m_audioIdx = -1;
    QString m_audioMciAlias;
    QString m_audioTempWav;
    std::atomic<int> m_audioToken{0};
};
