#pragma once
#include <QString>

struct AntigravityStatus {
    bool installed = false;
    QString executablePath;
    QString summaryRu;
};

// Интеграция с Google Antigravity CLI (agy.exe) для Stereo Agent
class AntigravityBridge {
public:
    // Активный движок чата Stereo Agent:
    // 0 = Обычный ИИ (API / Локальная модель)
    // 1 = Автономный агент Hermes
    // 2 = Умный агент Antigravity (agy CLI)
    enum ChatEngine {
        EngineStandardAi = 0,
        EngineHermes = 1,
        EngineAntigravity = 2
    };

    static int activeChatEngine();
    static void setActiveChatEngine(int engine);

    static AntigravityStatus detect();
    static QString selectedModel();
    static void setSelectedModel(const QString& model);
    static QString effortLevel(); // "low", "medium", "high"
    static void setEffortLevel(const QString& effort);
    static bool sandboxMode();
    static void setSandboxMode(bool on);

    static bool testConnection(QString* detailsOut = nullptr);

    // Синхронный запрос для вызова из фонового потока
    static QString ask(const QString& userPrompt,
                       const QString& windowContext = QString(),
                       const QString& chatSessionId = QString(),
                       bool* okOut = nullptr);
};
