#pragma once
#include <QFrame>
#include <QLabel>
#include <QComboBox>
#include <QPushButton>
#include <QStackedWidget>
#include <QTimer>
#include <QVector>
#include <QHash>
#include <QImage>
#include <QPixmap>
#include <QByteArray>
#include "WindhawkBridge.h"
#include "WindhawkSourceParser.h"

struct SandboxScreenshot {
    QString url;
    QImage image;
    QByteArray rawBytes;
};

class WindhawkModSandboxCanvas : public QWidget {
    Q_OBJECT
public:
    explicit WindhawkModSandboxCanvas(QWidget* parent = nullptr);

    void updateState(const QString& modId,
                     const QString& title,
                     const QString& description,
                     const QString& targetProc,
                     bool enabled,
                     int wallpaperIdx,
                     const QHash<QString, QString>& values);
    void setAnimating(bool on);
    void triggerReplay();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    void drawWallpaper(QPainter& p, const QRectF& r);
    void drawStartMenuPreview(QPainter& p, const QRectF& r);
    void drawTaskbarPreview(QPainter& p, const QRectF& r);
    void drawWindowStylerPreview(QPainter& p, const QRectF& r, const QString& kind);
    void drawGenericCardPreview(QPainter& p, const QRectF& r);
    void updateTimerState();

    QTimer* m_animTimer = nullptr;
    qreal m_phase = 0.0;        // непрерывная фаза для живых волн/бликов
    qreal m_openProgress = 1.0; // анимация открытия/появления (0..1)
    qreal m_hoverIdx = 2.0;     // бегущий фокус по иконкам дока
    bool m_animating = true;

    QString m_modId;
    QString m_title;
    QString m_description;
    QString m_targetProc;
    bool m_enabled = false;
    int m_wallpaperIdx = 0;
    QHash<QString, QString> m_values;
};

class WindhawkScreenshotStage : public QWidget {
    Q_OBJECT
public:
    explicit WindhawkScreenshotStage(QWidget* parent = nullptr);
    void setScreenshots(const QVector<SandboxScreenshot>& shots);
    void addOrUpdateScreenshot(const QString& url, const QImage& img, const QByteArray& rawBytes = QByteArray());
    void setStatusMessage(const QString& msg);
    int count() const { return m_shots.size(); }
    int currentIndex() const { return m_index; }
    void step(int delta);
    QString currentUrl() const;
    void openFullscreenViewer();

signals:
    void countChanged(int count);
    void fullscreenRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    void syncInlineMovie();
    QVector<SandboxScreenshot> m_shots;
    int m_index = 0;
    QString m_statusMsg;
    class QMovie* m_inlineMovie = nullptr;
    class QBuffer* m_inlineBuf = nullptr;
};

class WindhawkModSandboxWidget : public QFrame {
    Q_OBJECT
public:
    explicit WindhawkModSandboxWidget(QWidget* parent = nullptr);

    void setModState(const QString& modId,
                     const QString& title,
                     const QString& description,
                     const QString& targetProc,
                     bool enabled,
                     const QVector<WhParsedSetting>& settings);
    void updateSettingValue(const QString& key, const QString& value);
    void setModEnabled(bool enabled);

    // Загрузка/добавление реальных скриншотов из Readme (i.imgur.com и др.)
    void clearScreenshots();
    void addScreenshot(const QString& url, const QImage& image, const QByteArray& rawBytes = QByteArray());
    void setScreenshotStatus(const QString& status);
    void switchToScreenshotsMode(bool on);

private:
    void refreshShotNav();

    QLabel* m_captionLbl = nullptr;
    QLabel* m_summaryLbl = nullptr;
    QPushButton* m_modeAnimBtn = nullptr;
    QPushButton* m_modeShotBtn = nullptr;
    QPushButton* m_playPauseBtn = nullptr;
    QComboBox* m_wallCombo = nullptr;
    QStackedWidget* m_stageStack = nullptr;
    WindhawkModSandboxCanvas* m_canvas = nullptr;
    QWidget* m_shotPage = nullptr;
    WindhawkScreenshotStage* m_shotStage = nullptr;
    QPushButton* m_prevShotBtn = nullptr;
    QPushButton* m_nextShotBtn = nullptr;
    QPushButton* m_openShotBtn = nullptr;
    QPushButton* m_fullscreenShotBtn = nullptr;
    QLabel* m_shotCounterLbl = nullptr;

    QString m_modId;
    QString m_title;
    QString m_description;
    QString m_targetProc;
    bool m_enabled = false;
    bool m_autoSwitchedToShots = false;
    QHash<QString, QString> m_values;
};
