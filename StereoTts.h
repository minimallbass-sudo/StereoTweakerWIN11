#pragma once
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>
#include <atomic>

class QProcess;
class QTimer;

// Быстрый многодвижковый синтез речи для Stereo Agent:
//  0 = Windows SAPI5 (нативный COM ISpVoice — мгновенный отклик <30 мс, без PowerShell!)
//  1 = Edge Neural TTS (прямой запуск edge-tts + WinMM MCI, без PowerShell)
//  2 = Piper TTS (офлайн нейросеть .onnx + PlaySoundW)
//  3 = Клон голоса / Mimvox (прямой WinHTTP + PlaySoundW, без PowerShell)
class StereoTts : public QObject {
    Q_OBJECT
public:
    enum Engine {
        EngineSapi = 0,
        EngineEdgeNeural = 1,
        EnginePiper = 2,
        EngineVoiceClone = 3
    };

    struct UnifiedVoice {
        QString id;     // "sapi:<name>", "sapi_preset:2", "edge:ru-RU-SvetlanaNeural", "piper:<file>", "mimvox:<name>"
        QString label;  // Понятное название для единого списка
        int engine = EngineSapi;
        QString value;
    };

    static StereoTts& instance();
    static bool isEnabled();
    static void setEnabled(bool enabled);
    void speak(const QString& text);
    void speakCurrentTime();
    void stop();
    bool isSpeaking() const { return m_speaking.load(); }

signals:
    void speakingChanged(bool speaking);

public:

    static QString storageDir();
    static QString piperDir();
    static QString cloneRefWavPath();
    static QStringList voices();
    bool hasRussianVoice() const;

    // Единый выбор голоса (все встроенные + облачные + добавленные Mimvox/Piper в одном списке)
    static QVector<UnifiedVoice> allUnifiedVoices();
    static QString activeUnifiedVoiceId();
    static void setActiveUnifiedVoice(const QString& unifiedId);

    static int activeEngine();
    static void setActiveEngine(int engine);
    static int sapiPreset(); // 0=Женский (Irina), 1=Мужской (Pavel), 2=Робот-Дроид, 3=Кибер-Ассистент
    static void setSapiPreset(int preset);
    static QString sapiVoiceName();
    static void setSapiVoiceName(const QString& voiceName);
    static QString edgeVoice();
    static void setEdgeVoice(const QString& voice);
    static QString cloneServerUrl();
    static void setCloneServerUrl(const QString& url);
    static QString cloneVoiceName();
    static void setCloneVoiceName(const QString& name);
    static QString mimvoxModel();
    static void setMimvoxModel(const QString& model);
    static double mimvoxSpeed();
    static void setMimvoxSpeed(double speed);
    static double mimvoxExpressiveness();
    static void setMimvoxExpressiveness(double expr);
    static bool isEdgeTtsAvailable();
    static bool isPiperAvailable();

    struct MimvoxInfo {
        bool installed = false;
        QString dataDir;
        QString installDir;
        QString exePath;
        QString serverExePath;
        QString tokenPath;
        QString activeVoice;
        QStringList voices;
    };
    static MimvoxInfo detectMimvox();
    static bool isMimvoxInstalled();
    static bool isMimvoxGuiRunning();
    static bool startMimvoxServerIfNeeded();
    static void stopMimvoxServer();
    static void prewarmMimvox();

private:
    enum PlaybackMode {
        PlaybackNone = 0,
        PlaybackSapi = 1,
        PlaybackMciMp3 = 2,
        PlaybackMciWav = 3
    };
    explicit StereoTts(QObject* parent = nullptr);
    void setSpeakingState(bool speaking);
    void pollPlaybackStatus();
    void playWavTracked(const QString& wavPath);
    void speakSapi(const QString& text);
    void speakEdgeNeural(const QString& text);
    void speakPiper(const QString& text);
    void speakVoiceClone(const QString& text);

    QProcess* m_proc = nullptr;
    QTimer* m_pollTimer = nullptr;
    PlaybackMode m_playbackMode = PlaybackNone;
    std::atomic_bool m_speaking{false};
    std::atomic_uint64_t m_speakGen{0};
};
