#pragma once
#include <QObject>
#include <QWidget>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QPropertyAnimation>
#include <QPoint>
#include <QPointer>
#include <QElapsedTimer>
#include <QStringList>
#include <memory>
#include <atomic>

class StereoSwitcherEngine;

struct TranslatorSettings {
    bool enabled = true;
    bool triggerOnSelect = true;
    bool triggerOnCopy = true;
    bool triggerOnPaste = true;
    bool edgeFadeZoom = true;
    int opacityPercent = 88;    // 55..98
    int fontSizePx = 13;        // 11..18
    QString targetMode = "auto"; // "auto", "ru", "en"
};

class LensScrollTextWidget : public QWidget {
    Q_OBJECT
public:
    explicit LensScrollTextWidget(QWidget* parent = nullptr);

    void setText(const QString& text);
    void setFontSizePx(int px);
    void setEdgeFadeZoom(bool enabled);
    int recommendedContentHeight(int maxHeight = 250) const;
    bool isScrollable() const;
    void resetScroll();

protected:
    void paintEvent(QPaintEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void relayoutLines();
    void tickSmoothScroll();
    qreal maxScrollOffset() const;

    QString m_text;
    QStringList m_lines;
    int m_fontSizePx = 13;
    bool m_edgeFadeZoom = true;
    qreal m_lineHeight = 22.0;
    qreal m_currentY = 0.0;
    qreal m_targetY = 0.0;
    QTimer* m_animTimer = nullptr;
};

class TranslatorBadgeWidget : public QWidget {
    Q_OBJECT
    Q_PROPERTY(qreal visualOpacity READ visualOpacity WRITE setVisualOpacity)
public:
    explicit TranslatorBadgeWidget(QWidget* parent = nullptr);
    void setShowSwitcherActions(bool show);
    void showAtCursor(const QPoint& globalPos, bool oppositeToContextMenu = false);
    void fadeOutAndHide();

    qreal visualOpacity() const { return m_visualOpacity; }
    void setVisualOpacity(qreal v);

signals:
    void clicked();
    void switchLayoutClicked();
    void aiFixClicked();
    void disableRequested();
    void openSettingsRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    bool m_hovered = false;
    bool m_thinking = false;
    bool m_showSwitcherActions = true;
    int m_hoverBtn = 0; // 0=translate, 1=copy, 2=cut, 3=layout, 4=ai
    qreal m_spinAngle = 0.0;
    qreal m_idlePhase = 0.0;
    qreal m_visualOpacity = 1.0;
    QPropertyAnimation* m_opacityAnim = nullptr;
    QTimer* m_spinTimer = nullptr;
    QTimer* m_idleTimer = nullptr;
    QTimer* m_autoHideTimer = nullptr;
};

class TranslatorPopupWidget : public QWidget {
    Q_OBJECT
    Q_PROPERTY(qreal openProgress READ openProgress WRITE setOpenProgress)
public:
    explicit TranslatorPopupWidget(QWidget* parent = nullptr);
    void applySettings(const TranslatorSettings& s);
    void openFromPoint(const QPoint& originGlobalPos, const QString& sourceText, bool oppositeToContextMenu = false,
                       const QString& forcedTargetMode = QString());
    void closeSmoothly();
    bool isPinned() const { return m_pinned; }
    bool wasJustOpened() const { return m_openClock.isValid() && m_openClock.elapsed() < 380; }

    qreal openProgress() const { return m_openProgress; }
    void setOpenProgress(qreal v);

protected:
    void paintEvent(QPaintEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    void applyTranslationResult(const QString& result, bool ok, const QString& provider);
    void updateContentAndFitSize(const QString& text, bool animateSize);
    QRect computeTargetGeometry(const QPoint& origin, const QSize& size, bool oppositeToContextMenu) const;
    QRect clampToScreen(const QRect& r, const QPoint& refPoint) const;
    void enforceTopmost();

    TranslatorSettings m_settings;
    QLabel* m_titleLbl = nullptr;
    QLabel* m_badgeLbl = nullptr;
    QLabel* m_statusLbl = nullptr;
    LensScrollTextWidget* m_textCanvas = nullptr;
    QPushButton* m_origBtn = nullptr;
    QPushButton* m_layoutBtn = nullptr;
    QPushButton* m_aiFixBtn = nullptr;
    QPushButton* m_copyBtn = nullptr;
    QPushButton* m_pinBtn = nullptr;
    QPushButton* m_closeBtn = nullptr;

    QPoint m_originPos;
    QPoint m_dragOffset;
    bool m_dragging = false;
    bool m_pinned = false;
    bool m_showingOriginal = false;
    bool m_closing = false;
    bool m_oppositeSide = false;
    qreal m_openProgress = 1.0;
    QElapsedTimer m_openClock;
    QString m_sourceText;
    QString m_translatedText;
    QPropertyAnimation* m_geomAnim = nullptr;
    QPropertyAnimation* m_fadeAnim = nullptr;
    std::shared_ptr<std::atomic_uint64_t> m_requestId;
};

class SelectionTranslator : public QObject {
    Q_OBJECT
public:
    explicit SelectionTranslator(QObject* parent = nullptr);
    ~SelectionTranslator() override;

    static TranslatorSettings loadSettings();
    static void saveSettings(const TranslatorSettings& s);
    static bool loadEnabledSetting();
    static void saveEnabledSetting(bool enabled);

    TranslatorSettings settings() const { return m_settings; }
    void updateSettings(const TranslatorSettings& s);
    bool isEnabled() const { return m_settings.enabled; }
    void setEnabled(bool enabled);

    void translateTextNow(const QString& text, const QPoint& globalPos);
    void translateTextToRuNow(const QString& text, const QPoint& globalPos);
    void translateClipboardNow();
    void openSettingsDialog(QWidget* parentWindow = nullptr);
    void attachSwitcher(StereoSwitcherEngine* switcher);
    void setSwitcherBridgeEnabled(bool enabled);
    static void suppressClipboardNotificationsForMs(int ms);

signals:
    void enabledChanged(bool enabled);
    void settingsChanged(const TranslatorSettings& s);

private:
    void pollTick();
    void handleClipboardChanged(const QPoint& cursorPos, bool forceEvenIfSameSeq);
    void handleSelectionGestureEnded(const QPoint& releasePos);
    void captureSelectedTextAsync(const QPoint& releasePos);
    void onBadgeClicked();
    bool isPointInsideOwnUi(const QPoint& globalPos) const;
    bool isExcludedWindow(void* hwndVoid) const;
    bool isCursorIBeam() const;
    bool isCursorOverTextTarget(const QPoint& globalPos) const;
    QString tryReadLocalQtSelection() const;

    TranslatorSettings m_settings;
    QPointer<StereoSwitcherEngine> m_switcher;
    bool m_switcherBridgeEnabled = true;
    bool m_hasActiveSelection = false;
    QPoint m_selectionAnchorPos;
    void* m_selectionHwnd = nullptr;
    QTimer* m_pollTimer = nullptr;
    bool m_prevLeftDown = false;
    bool m_prevRightDown = false;
    bool m_prevPasteDown = false;
    bool m_pendingOpposite = false;
    QPoint m_pressPos;
    QPoint m_lastReleasePos;
    QElapsedTimer m_releaseClock;
    QElapsedTimer m_lastProbeClock;
    QElapsedTimer m_lastBadgeClock;
    quint32 m_lastClipSeq = 0;
    quint32 m_ignoreClipSeq = 0;
    std::atomic_bool m_internalCopyInFlight{false};

    QString m_pendingText;
    QPoint m_pendingPos;

    QPointer<TranslatorBadgeWidget> m_badge;
    QPointer<TranslatorPopupWidget> m_popup;
};
