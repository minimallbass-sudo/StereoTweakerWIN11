#pragma once
#include <QString>
#include <QVector>
#include "ProcessManager.h"
#include "SystemCleaner.h"

struct AiBackendStatus {
    bool available = false;
    QString kind;        // "lmstudio", "ollama", "llama-server", "custom", "offline"
    QString labelRu;     // Понятное описание
    QString endpointUrl; // http://127.0.0.1:1234/v1/chat/completions
    QString modelName;   // автоопределённая или настроенная модель
};

class AiAssistant {
public:
    static QString aiStorageDirectory();
    static QString portableServerExePath();
    static QString findLocalGgufModel();
    static bool isPortablePackReady();
    static bool startPortableServer(QString* messageOut = nullptr);
    static bool stopPortableServer(QString* messageOut = nullptr);

    static QString customEndpointUrl();
    static void setCustomEndpointUrl(const QString& url);
    static QString customModelName();
    static void setCustomModelName(const QString& model);

    static AiBackendStatus detectActiveBackend();
    static QString ask(const QString& systemPrompt, const QString& userPrompt, bool* usedLlmOut = nullptr);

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
