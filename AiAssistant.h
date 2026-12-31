#pragma once
#include <QString>
#include <QVector>
#include "ProcessManager.h"
#include "SystemCleaner.h"
#include "StereoChatStore.h"

struct AiBackendStatus {
    bool available = false;
    QString kind;        // "lmstudio", "ollama", "llama-server", "custom", "cloud", "online", "offline"
    QString labelRu;     // Понятное описание
    QString endpointUrl; // http://127.0.0.1:1234/v1/chat/completions
    QString modelName;   // автоопределённая или настроенная модель
};

struct AiHardwareInfo {
    double ramGb = 0.0;
    double vramGb = 0.0;
    bool meetsLocalMin = false; // ramGb >= 7.5 || vramGb >= 3.5
    QString summaryRu;
};

struct WebSearchResult {
    QString title;
    QString url;
    QString snippet;
};

class AiAssistant {
public:
    static QString aiStorageDirectory();
    static QString portableServerExePath();
    static QString findLocalGgufModel();
    static QString findOllamaExe();
    static bool isPortablePackReady();
    static AiHardwareInfo checkHardwareRequirements();
    static bool ensureLocalLlmReady(QString* statusOut = nullptr);
    static bool startPortableServer(QString* messageOut = nullptr);
    static bool stopPortableServer(QString* messageOut = nullptr);

    static QString customEndpointUrl();
    static void setCustomEndpointUrl(const QString& url);
    static QString customModelName();
    static void setCustomModelName(const QString& model);

    // Режим работы ИИ:
    //  0 = Облачные / Бесплатные API (из коробки, локальная LLM отключена)
    //  1 = Только локальная LLM (Ollama / LM Studio / llama-server)
    //  2 = Гибридный (локальная LLM, при недоступности — облачный / бесплатный API)
    enum AiMode {
        ModeCloudFree = 0,
        ModeLocalOnly = 1,
        ModeHybrid = 2
    };
    static int aiMode();
    static void setAiMode(int mode);

    // Облачный / партнёрский / онлайн резерв (AI/ML API, VseGPT, GPTunneL, Novita AI, OpenRouter :free, Groq, Gemini)
    static QString cloudEndpointUrl();
    static void setCloudEndpointUrl(const QString& url);
    static QString cloudApiKey();
    static void setCloudApiKey(const QString& key);
    static QString cloudModelName();
    static void setCloudModelName(const QString& model);
    static bool cloudFallbackEnabled();
    static void setCloudFallbackEnabled(bool on);
    static QString partnerApiRefUrl();
    static void setPartnerApiRefUrl(const QString& url);
    static QString testCloudApiConnection(const QString& endpointUrl, const QString& apiKey,
                                          const QString& modelName, bool* okOut = nullptr);

    static AiBackendStatus detectActiveBackend();
    static QString ask(const QString& systemPrompt, const QString& userPrompt, bool* usedLlmOut = nullptr, QString* providerOut = nullptr);
    static QString askChat(const QString& systemPrompt, const QVector<ChatMessage>& history, const QString& userPrompt, bool* usedLlmOut = nullptr, QString* providerOut = nullptr);
    static QVector<WebSearchResult> searchWebInline(const QString& query, int maxResults = 5);
    static QString answerViaOnlineFallback(const QString& userPrompt, QString* providerOut = nullptr, const QString& systemPrompt = QString());

    // Встроенные умные сценарии (работают даже без запущенного ИИ-сервера!)
    static QString analyzeSystemOffline(const QVector<RunningProcessInfo>& procs,
                                        const QVector<CleanupCategory>& cleanupCats);
    static QString explainProcessOffline(const QString& processName);
    static QString analyzeSystemSmart(const QVector<RunningProcessInfo>& procs,
                                      const QVector<CleanupCategory>& cleanupCats,
                                      bool* usedLlmOut = nullptr);
    static QString explainProcessSmart(const QString& processName, bool* usedLlmOut = nullptr);
    static QString translateTextToRu(const QString& sourceText, bool* usedLlmOut = nullptr, QString* providerOut = nullptr);
    static QString translateTextToEn(const QString& sourceText, bool* usedLlmOut = nullptr, QString* providerOut = nullptr);
};
