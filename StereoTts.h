#pragma once
#include <QObject>
#include <QString>
#include <QStringList>

class QProcess;

// Многодвижковый бесплатный синтез речи для Stereo Agent:
//  0 = Windows SAPI (встроен, офлайн)
//  1 = Edge Neural TTS (живой голос ru-RU-SvetlanaNeural / DmitryNeural, нужен интернет + edge-tts)
//  2 = Piper TTS (полностью офлайн нейросеть, нужен piper.exe + .onnx в папке TTS)
//  3 = Клон голоса / MimicVox-сервер (свой эталонный образец WAV + локальный XTTS/OpenVoice/F5-TTS URL)
class StereoTts : public QObject {
    Q_OBJECT
public:
    enum Engine {
        EngineSapi = 0,
        EngineEdgeNeural = 1,
        EnginePiper = 2,
        EngineVoiceClone = 3
    };

    static StereoTts& instance();
    void speak(const QString& text);
    void stop();

    static QString storageDir();
    static QString piperDir();
    static QString cloneRefWavPath();
    static QStringList voices();
    bool hasRussianVoice() const;

    static int activeEngine();
    static void setActiveEngine(int engine);
    static int sapiPreset(); // 0=Женский (Irina), 1=Мужской (Pavel), 2=Робот-Дроид, 3=Кибер-Ассистент
    static void setSapiPreset(int preset);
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
    explicit StereoTts(QObject* parent = nullptr) : QObject(parent) {}
    void speakSapi(const QString& text);
    void speakEdgeNeural(const QString& text);
    void speakPiper(const QString& text);
    void speakVoiceClone(const QString& text);

    QProcess* m_proc = nullptr;
};
