#pragma once
#include <QWidget>
#include <QString>
#include <QStringList>
#include <QPoint>
#include <QImage>
#include <QTimer>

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
};

// Холст предпросмотра изображений с поворотом, зумом колёсиком и интерактивной экранной лупой
class QuickLookImageCanvas : public QWidget {
    Q_OBJECT
public:
    explicit QuickLookImageCanvas(QWidget* parent = nullptr);
    void setImagePath(const QString& path);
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

// Всплывающее окно предпросмотра Stereo Quick Look, раскрывающееся прямо из подлетевшего помощника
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

private:
    void setupUi();
    void loadCurrentFile();
    void stopMedia();
    void togglePlayPause();
    void seekMediaMs(qint64 ms);
    void updateMediaTick();
    void stepSiblingImage(int delta);
    void openInWin11PhotosEdit();
    void recognizeImageWithAi();

    QString m_filePath;
    QStringList m_siblingImages;
    int m_siblingIdx = -1;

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

    // 1: Аудио / Видео (с полосой перемотки MCI)
    QWidget* m_videoHost = nullptr;
    QLabel* m_mediaArtLbl = nullptr;
    QPushButton* m_playPauseBtn = nullptr;
    QSlider* m_seekSlider = nullptr;
    QLabel* m_timeLbl = nullptr;
    QSlider* m_volSlider = nullptr;
    QTimer* m_mediaTimer = nullptr;
    QString m_mciAlias;
    qint64 m_mediaDurationMs = 0;
    bool m_mediaPlaying = false;
    bool m_mediaIsVideo = false;
    bool m_seekingByUser = false;

    // 2: Текст / Код
    QPlainTextEdit* m_textEdit = nullptr;

    // 3: Прочие файлы / Папки
    QLabel* m_otherIconLbl = nullptr;
    QLabel* m_otherInfoLbl = nullptr;

    QLabel* m_statusLbl = nullptr;
};

// Глобальный движок Stereo Quick Look (горячая клавиша Space/F3/... + наведение на файл в Проводнике/Рабочем столе)
class StereoQuickLookEngine : public QObject {
    Q_OBJECT
public:
    static StereoQuickLookEngine& instance();

    static StereoQuickLookSettings loadSettings();
    static void saveSettings(const StereoQuickLookSettings& s);

    void applySettings(const StereoQuickLookSettings& s);
    void start();
    void stop();

    // Открыть предпросмотр для конкретного файла (с плавным подлётом помощника к курсору)
    void previewFileAtCursor(const QString& filePath, const QPoint& cursorPos);
    bool isPopupVisible() const;
    void closePopup();

    // Получить путь к текущему выделенному файлу в Проводнике Windows или на Рабочем столе
    static QString queryExplorerSelectedFile(bool onlyIfForegroundOrUnderCursor, const QPoint& cursorPos);

private:
    StereoQuickLookEngine();
    ~StereoQuickLookEngine() override;

    void installKeyboardHook();
    void uninstallKeyboardHook();
    void pollHoverTrigger();
    void handleHotkeyTrigger();

    StereoQuickLookSettings m_settings;
    StereoQuickLookPopup* m_popup = nullptr;
    QTimer* m_hoverTimer = nullptr;
    QPoint m_lastCursorPos;
    qint64 m_hoverStillSinceMs = 0;
    QString m_lastHoveredFile;
    bool m_hoverTriggeredForCurrentStop = false;
};
