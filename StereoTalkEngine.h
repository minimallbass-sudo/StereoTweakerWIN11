#pragma once
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QDateTime>
#include <QTimer>
#include <QElapsedTimer>
#include <QIcon>
#include <QMutex>
#include <QByteArray>
#include <atomic>

struct StereoTalkSettings {
    QString hotkey = "ctrl_space";        // "ctrl_space", "f9", "rctrl", "alt_space", "ctrl_shift_d"
    bool holdMode = true;                 // true = удерживать, false = нажать старт/стоп
    bool escCancels = true;               // Escape отменяет запись
    bool enableTranslateEn = true;        // Включить перевод на английский (совместно с переводчиком)
    bool alwaysTranslateEn = false;       // Всегда переводить на английский
    bool showInTranslatorPopup = false;   // Показывать перевод также в плавающем окне переводчика
    int micDeviceIndex = -1;              // -1 = по умолчанию Windows
    QString activeModelId = "gigaam_v3_e2e_ctc";
    bool removeHesitations = true;        // Убирать заминки речи (э, м, эх, гм...)
    bool removeParasites = true;          // Убирать слова-паразиты (ну, как бы, типа, короче...)
    QString insertMode = "clipboard_paste"; // "clipboard_paste", "clipboard_only", "type_unicode"
    bool saveHistory = true;
    int historyRetentionDays = 30;        // 0 = хранить всегда
    bool launchWithWindows = false;
    bool startMinimized = false;
    bool minimizeToTrayOnClose = true;
    bool playSoundCue = true;
};

struct StereoTalkModelInfo {
    QString id;
    QString title;
    QString shortName;
    QString description;
    QString langBadge;
    QString sizeHint;
    bool isTransducer = false;
    bool installed = false;
    QString primaryFile;
    QString tokensFile;
    QString decoderFile;
    QString joinerFile;
    QString dirName;
};

struct StereoTalkHistoryItem {
    QString id;
    QDateTime timestamp;
    QString rawText;
    QString text;
    QString translatedEn;
    QString modelName;
    QString source; // "mic" или имя файла
    int durationMs = 0;
};

struct StereoTalkCommand {
    QString id;
    QString phrase;
    QString actionType; // "text", "url", "program", "hotkey", "translate_en"
    QString actionValue;
    bool enabled = true;
};

struct StereoTalkReplaceRule {
    QString id;
    QString from;
    QString to;
    bool enabled = true;
};

struct StereoTalkMicInfo {
    int index = -1;
    QString name;
};

struct StereoTalkStats {
    int totalCount = 0;
    int todayCount = 0;
    qint64 totalWords = 0;
    qint64 totalChars = 0;
    qint64 totalDurationMs = 0;
    QVector<QPair<QString, int>> last14Days; // "dd.MM" -> count
};

class StereoTalkEngine : public QObject {
    Q_OBJECT
public:
    enum class State {
        Idle,
        Recording,
        Recognizing,
        Translating
    };
    Q_ENUM(State)

    explicit StereoTalkEngine(QObject* parent = nullptr);
    ~StereoTalkEngine() override;

    static QString dataDirectory();
    static QString voiceEngineDirectory();
    static QString sherpaExePath();
    static bool isSherpaInstalled();
    static QVector<StereoTalkMicInfo> availableMicrophones();
    static QVector<StereoTalkModelInfo> availableModels();
    static QIcon createCrispMicrophoneIcon(bool recording = false);
    static QIcon createCrispTranslatorIcon();
    static QIcon createCrispStartupIcon();

    static StereoTalkSettings loadSettings();
    static void saveSettings(const StereoTalkSettings& s);
    static void applyWindowsAutostart(bool enable);

    StereoTalkSettings settings() const { return m_settings; }
    void updateSettings(const StereoTalkSettings& s);
    State state() const { return m_state; }
    QString activeModelShortName() const;
    QString hotkeyDisplayName() const;

    // Запись и управление диктовкой
    void startRecording(bool isTestTarget = false);
    void stopRecordingAndRecognize();
    void cancelRecording();
    void toggleRecording(bool isTestTarget = false);

    // Проверка микрофона (без распознавания)
    void startMicTest(int deviceIndex);
    void stopMicTest();
    bool isMicTesting() const { return m_micTesting; }

    // Обработка текста (заминки, паразиты, словарь, автозамена)
    QString processText(const QString& rawText, bool* hadTranslationOut = nullptr) const;
    QString applyCleanupAndRules(const QString& rawText) const;

    // Данные: история, команды, автозамена, словарь
    QVector<StereoTalkHistoryItem> history() const { return m_history; }
    void deleteHistoryItem(const QString& id);
    void clearHistory();
    StereoTalkStats computeStats() const;

    QVector<StereoTalkCommand> commands() const { return m_commands; }
    void setCommands(const QVector<StereoTalkCommand>& cmds);

    QVector<StereoTalkReplaceRule> autoReplaces() const { return m_autoReplaces; }
    void setAutoReplaces(const QVector<StereoTalkReplaceRule>& rules);

    QVector<StereoTalkReplaceRule> dictionary() const { return m_dictionary; }
    void setDictionary(const QVector<StereoTalkReplaceRule>& dict);

    // Импорт / экспорт настроек в JSON
    bool exportSettingsToFile(const QString& path, QString* errOut = nullptr) const;
    bool importSettingsFromFile(const QString& path, QString* errOut = nullptr);

    // Загрузка движка sherpa-onnx и моделей
    void downloadSherpaRuntimeAsync();
    void downloadModelAsync(const QString& modelId);
    void cancelDownload();
    bool isDownloading() const { return m_downloading.load(); }

    // Расшифровка аудио / видео файла
    void transcribeFileAsync(const QString& filePath, bool translateToEn);

    // Прямой тест обработки и вставки
    void testTranslateEnAsync(const QString& text);
    void insertTextIntoActiveWindow(const QString& text) const;
    QString lastDictatedRu() const { return m_lastDictatedRu; }
    QString lastDictatedEn() const { return m_lastDictatedEn; }
    bool hadRecentEnDictation(int maxSec = 180) const;

    // Внутренний цикл чтения аудиопотока (CALLBACK_EVENT)
    void runWaveReaderLoop();

signals:
    void stateChanged(StereoTalkEngine::State newState, const QString& statusText);
    void settingsChanged(const StereoTalkSettings& s);
    void micLevelChanged(float level); // 0.0 .. 1.0
    void recordingElapsedChanged(qint64 elapsedMs);
    void dictationCompleted(const QString& finalText, const QString& rawText, const QString& translatedEn, bool wasTestTarget);
    void commandExecuted(const QString& phrase, const QString& desc);
    void errorOccurred(const QString& message);
    void historyChanged();
    void modelsChanged();
    void downloadProgress(const QString& label, int percent, qint64 receivedBytes, qint64 totalBytes);
    void downloadFinished(bool ok, const QString& message);
    void fileTranscribeProgress(const QString& status, int percent);
    void fileTranscribeFinished(bool ok, const QString& text, const QString& translatedEn, const QString& errorMsg);
    void translationPopupRequested(const QString& text);
    void testTranslationReady(const QString& translatedEn, const QString& provider);

private:
    void pollHotkeys();
    bool isHotkeyPressed() const;
    bool isEscPressed() const;
    void setState(State st, const QString& msg = QString());

    void loadDataFiles();
    void saveHistoryFile();
    void saveCommandsFile();
    void saveAutoReplacesFile();
    void saveDictionaryFile();
    void pruneHistory();
    void addHistoryEntry(const QString& raw, const QString& finalText, const QString& enText, const QString& source, int durationMs);

    bool tryExecuteVoiceCommand(const QString& normalizedText, QString* descOut);
    QString runSherpaOnWav(const QString& wavPath, const StereoTalkModelInfo& model, QString* errOut) const;
    bool convertToWav16k(const QString& inputPath, const QString& outWavPath, QString* errOut) const;
    bool writeWavFile(const QString& path, const QByteArray& pcmData) const;
    bool openWaveInput(int deviceIndex, QString* errOut);
    void closeWaveInput();

    StereoTalkSettings m_settings;
    State m_state = State::Idle;
    bool m_testTarget = false;
    bool m_micTesting = false;
    bool m_prevHotkeyDown = false;
    bool m_prevEscDown = false;
    bool m_hotkeyToggleLatch = false;
    qint64 m_lastDoubleTapMs = 0;
    QTimer* m_pollTimer = nullptr;
    QElapsedTimer m_recordClock;
    void* m_prevForegroundHwnd = nullptr;
    QString m_lastDictatedRu;
    QString m_lastDictatedEn;
    QElapsedTimer m_lastDictationClock;

    void* m_waveInHandle = nullptr;
    void* m_waveEventHandle = nullptr;
    QThread* m_waveThread = nullptr;
    int m_captureSampleRate = 16000;
    int m_captureChannels = 1;
    QVector<void*> m_waveHeaders;
    QVector<QByteArray> m_waveBuffers;
    QMutex m_pcmMutex;
    QByteArray m_recordedPcm;
    std::atomic_bool m_recordingActive{false};
    std::atomic_bool m_stoppingWave{false};

    std::atomic_bool m_downloading{false};
    std::atomic_bool m_cancelDownload{false};

    QVector<StereoTalkHistoryItem> m_history;
    QVector<StereoTalkCommand> m_commands;
    QVector<StereoTalkReplaceRule> m_autoReplaces;
    QVector<StereoTalkReplaceRule> m_dictionary;
};
