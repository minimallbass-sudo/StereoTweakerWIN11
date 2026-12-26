#pragma once
#include <QObject>
#include <QWidget>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QPair>
#include <QPoint>
#include <QPointer>
#include <QTimer>
#include <QElapsedTimer>
#include <QPropertyAnimation>
#include <QColor>
#include <atomic>

class StereoTalkEngine;

enum class SwitcherSoundEvent {
    AutoSwitch = 0,          // Автопереключение раскладки
    SpellFix = 1,            // Исправление орфографии / автозамена
    Undo = 2,                // Отмена исправления
    DoubleShift = 3,         // Двойной Shift
    AiFix = 4,               // Проверка ИИ / орфографии по клавише
    DoubleCtrlTranslate = 5  // Двойной Ctrl — перевод на русский
};

struct StereoSwitcherSettings {
    bool enabled = true;                    // Главное автопереключение раскладки
    bool singleShiftSwitch = false;         // Одиночный Shift меняет раскладку
    bool doubleShiftConvert = true;         // Двойной Shift конвертирует последнее слово / выделение
    bool bothShiftsToggle = true;           // Left+Right Shift вкл./выкл. автопереключение
    bool doubleCtrlTranslateRu = true;      // Двойной Ctrl — перевод на русский (в диктовке и в любом тексте)
    bool autoSwitchOnSpace = true;          // Автопереключение по пробелу / Enter / знакам препинания
    bool fixDoubleCaps = true;              // Исправлять двойные заглавные (ПРивет -> Привет)
    bool autoCorrectTypos = true;           // Автозамена пользовательских сниппетов
    bool autoFixSpellingOnSpace = true;     // Автоисправление опечаток по словарю Windows (ISpellChecker)
    bool undoSpellingOnBackspace = true;    // Отменять исправление орфографии нажатием Backspace сразу после замены
    bool learnExceptionsOnBackspace = false; // Отмена Backspace запоминает слово в исключения (выкл. по умолчанию)
    bool playSound = true;                  // Звуковой сигнал при замене и действиях
    int soundPreset = 0;                    // 0=Мягкий тон, 1=Чёткий клик, 2=Хрустальный аккорд, 3=Системный
    QString soundAutoSwitchWav;             // Свой WAV при автопереключении
    QString soundSpellFixWav;               // Свой WAV при исправлении орфографии / автозамене
    QString soundUndoWav;                   // Свой WAV при отмене исправления
    QString soundDoubleShiftWav;            // Свой WAV при Double Shift
    QString soundAiFixWav;                  // Свой WAV при проверке ИИ / переводе Double Ctrl

    // Интеграция со StereoTalk / ИИ и Переводчиком
    bool aiAssistEnabled = true;            // Связь со StereoTalk ИИ (пунктуация / стиль / сложные правки)
    bool aiHotkeyEnabled = true;            // Горячая клавиша проверки орфографии
    QString spellHotkey = "Alt+Shift+F";    // Настраиваемая горячая клавиша проверки орфографии
    bool syncStereoTalkReplaces = true;     // Синхронизировать автозамены со StereoTalk
    bool translatorBridgeEnabled = true;    // Добавить кнопки «Раскладка» и «ИИ» в мини-панель переводчика

    // Круглый анимированный бейдж раскладки
    bool showLayoutBadge = true;            // Показывать круглый анимированный бейдж
    int badgePositionMode = 2;              // 0 = у курсора, 1 = у линии ввода (каретки), 2 = умный режим
    int badgeVisibilityMode = 1;            // 0 = всегда, 1 = при смене/печати (автоскрытие), 2 = только в текстовых полях
    int badgeSizePx = 32;                   // 24..48
    int badgeOpacityPercent = 90;           // 45..100
    int badgeHideDelayMs = 1900;            // 600..6000
    bool badgePulseAnimation = true;        // Пульсация, орбитальный блик и вспышка

    QStringList excludedApps;               // Процессы-исключения (exe)
    QStringList userExceptions;             // Слова-исключения
    QVector<QPair<QString, QString>> customReplacements; // Свои автозамены (from -> to)
};

class LayoutCursorBadgeWidget : public QWidget {
    Q_OBJECT
    Q_PROPERTY(qreal visualOpacity READ visualOpacity WRITE setVisualOpacity)
    Q_PROPERTY(qreal flashProgress READ flashProgress WRITE setFlashProgress)
public:
    explicit LayoutCursorBadgeWidget(QWidget* parent = nullptr);

    void applySettings(const StereoSwitcherSettings& s);
    void showLayout(const QString& langCode, const QPoint& anchorGlobalPos, bool triggerFlash = false,
                    const QString& overrideTag = QString(), const QColor& overrideColor = QColor());
    void moveTargetTo(const QPoint& anchorGlobalPos);
    void fadeOutAndHide();

    qreal visualOpacity() const { return m_visualOpacity; }
    void setVisualOpacity(qreal v);
    qreal flashProgress() const { return m_flashProgress; }
    void setFlashProgress(qreal v);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QPoint computeClampedPos(const QPoint& anchor) const;
    void enforceOverlayFlags();

    StereoSwitcherSettings m_settings;
    QString m_langCode = "RU";
    QString m_overrideTag;
    QColor m_overrideColor;
    qreal m_visualOpacity = 0.0;
    qreal m_flashProgress = 0.0;
    qreal m_orbitPhase = 0.0;
    QPointF m_curPos;
    QPointF m_targetPos;
    bool m_hasPos = false;

    QPropertyAnimation* m_opacityAnim = nullptr;
    QPropertyAnimation* m_flashAnim = nullptr;
    QTimer* m_animTimer = nullptr;
    QTimer* m_autoHideTimer = nullptr;
};

class StereoSwitcherEngine : public QObject {
    Q_OBJECT
public:
    explicit StereoSwitcherEngine(QObject* parent = nullptr);
    ~StereoSwitcherEngine() override;

    static StereoSwitcherSettings loadSettings();
    static void saveSettings(const StereoSwitcherSettings& s);
    static QStringList defaultExcludedApps();
    static QVector<QPair<QString, QString>> defaultReplacements();

    // Чистые функции конвертации раскладки и анализа (доступны также из Переводчика и UI)
    static QString convertRuToEn(const QString& text);
    static QString convertEnToRu(const QString& text);
    static QString convertLayoutSmart(const QString& text);
    static bool looksLikeWrongEnToRu(const QString& word, bool livePrefix = false);
    static bool looksLikeWrongRuToEn(const QString& word, bool livePrefix = false);
    static bool isDictionaryWord(const QString& word, const QString& langTag);
    static QString suggestSpellingWord(const QString& word, const QString& langTag = QString());
    static QString correctTextWithWindowsSpellChecker(const QString& text, int* fixedCountOut = nullptr);
    static QString spellCheckerStatusText();
    static QString fixDoubleCapitalWord(const QString& word);
    static QString currentForegroundLayoutCode();
    static QIcon createCrispTrayIcon(const QString& langCode, bool enabled);
    static bool queryCaretOrCursorAnchor(int positionMode, QPoint& outPos, bool* usedCaretOut = nullptr);

    StereoSwitcherSettings settings() const { return m_settings; }
    void updateSettings(const StereoSwitcherSettings& s);
    void setEnabled(bool enabled);
    bool isEnabled() const { return m_settings.enabled; }
    void attachStereoTalk(StereoTalkEngine* talkEngine);
    void syncReplacementsFromStereoTalk();
    void pushReplacementsToStereoTalk();

    // Ручные действия (из горячих клавиш, мини-панели переводчика или UI)
    void switchForegroundLayout();
    void convertLastWordOrSelection();
    void convertSelectedTextInPlace();
    void undoLastCorrection();
    void translateSelectionOrDictationToRuAsync();
    void aiFixSelectedTextAsync(const QString& preCapturedText = QString());
    void playSoundEvent(SwitcherSoundEvent ev);
    void previewBadgeAnimation();

    int switchesCount() const { return m_switchesCount; }
    int aiFixesCount() const { return m_aiFixesCount; }
    QString lastActionSummary() const { return m_lastActionSummary; }

signals:
    void settingsChanged(const StereoSwitcherSettings& s);
    void enabledChanged(bool enabled);
    void layoutChanged(const QString& langCode);
    void actionLogged(const QString& summary);
    void aiFixCompleted(const QString& originalText, const QString& fixedText, const QString& provider, bool replacedInPlace);
    void doubleCtrlTranslateToRu(const QString& text, const QPoint& pos);

private:
    void installOrRemoveHook();
    void pollLayoutAndBadge();
    void onHookCharacter(wchar_t ch, quint32 vk);
    void onHookDelimiter(wchar_t delimCh, quint32 vk);
    void onHookBackspace();
    void onHookResetWord();
    void onHookSingleShift();
    void onHookDoubleShift();
    void onHookBothShifts();
    void onHookDoubleCtrl();
    void onHookAiFixHotkey();

    bool isCurrentWindowExcluded();
    bool isCurrentFocusPasswordField() const;
    void replaceTypedWordInPlace(int eraseCharsCount, const QString& replacement, const QString& switchToLang = QString());
    void playSwitchCue(bool isAi = false);
    QString lookupCustomReplacement(const QString& word) const;

    static intptr_t __stdcall lowLevelKeyboardProc(int nCode, uintptr_t wParam, intptr_t lParam);
    static StereoSwitcherEngine* s_instance;

    StereoSwitcherSettings m_settings;
    QPointer<StereoTalkEngine> m_talkEngine;
    QPointer<LayoutCursorBadgeWidget> m_badge;
    QTimer* m_pollTimer = nullptr;

    void* m_kbHook = nullptr;
    void* m_wordWindowHwnd = nullptr;
    bool m_prevMouseLeftDown = false;
    QString m_currentWord;
    QString m_lastTypedWord;
    QString m_lastTypedDelim;
    QElapsedTimer m_lastTypedClock;
    QString m_lastConvertedOriginal;
    QString m_lastConvertedResult;
    QString m_lastConvertedDelim;
    QElapsedTimer m_lastConvertClock;
    int m_lastCorrectionKind = 0; // 0=none, 1=layout, 2=spell, 3=custom, 4=doubleCaps
    QString m_lastUndoOriginal;
    QString m_lastUndoReplaced;
    QString m_lastUndoDelim;
    QElapsedTimer m_lastUndoClock;
    QElapsedTimer m_lastTypingClock;
    QTimer* m_singleShiftTimer = nullptr;

    // Распарсенная горячая клавиша проверки орфографии (для быстрого доступа из хука)
    std::atomic_uint32_t m_spellHotkeyVk{'F'};
    std::atomic_bool m_spellHotkeyCtrl{false};
    std::atomic_bool m_spellHotkeyAlt{true};
    std::atomic_bool m_spellHotkeyShift{true};
    void updateParsedSpellHotkey();

    QString m_lastLayoutCode = "RU";
    QPoint m_lastMousePos;
    void* m_cachedExcludeHwnd = nullptr;
    bool m_cachedExcludeResult = false;

    int m_switchesCount = 0;
    int m_aiFixesCount = 0;
    QString m_lastActionSummary;

    std::atomic_bool m_injecting{false};
    std::atomic_bool m_aiBusy{false};
};
