#pragma once
#include <QString>
#include <functional>

enum class HermesSafetyMode {
    Safe = 0,       // Чат, поиск, анализ окна, безопасные скиллы (без произвольных системных команд)
    Autonomous = 1  // Автономный агент (терминал, файлы, браузер, с подтверждением опасных действий)
};

struct HermesStatus {
    bool installed = false;
    QString installDir;
    QString executablePath;
    QString configPath;
    QString version;
    QString summaryRu;
};

// Мост интеграции с Hermes Agent (Nous Research, MIT)
// Важно: Hermes всегда запускается БЕЗ прав администратора (через токен explorer.exe при UAC-элевации).
class HermesAgentBridge {
public:
    static HermesStatus detect();
    static QString installDirectory();
    static QString configFilePath();
    static QString envFilePath();
    static QString skillsDirectory();

    static HermesSafetyMode safetyMode();
    static void setSafetyMode(HermesSafetyMode mode);

    static bool isChatHermesModeEnabled();
    static void setChatHermesModeEnabled(bool enabled);

    static bool runAsAdmin();
    static void setRunAsAdmin(bool enabled);

    static bool isCurrentProcessElevated();

    // Автоматическая синхронизация %LOCALAPPDATA%\hermes\.env и config.yaml из настроек Stereo Agent
    static bool syncConfigFromStereoAgent(QString* detailsOut = nullptr);

    // Быстрая диагностика подключения Hermes (бинарник + .env + провайдер + права)
    static bool testConnection(QString* detailsOut = nullptr);

    // Установка фирменных скиллов StereoTweaker формата agentskills.io
    static bool installStereoTweakerSkills(QString* detailsOut = nullptr);

    // Асинхронная установка Hermes Agent в 1 клик (без прав администратора)
    static void installAsync(std::function<void(const QString& statusLine)> onProgress,
                             std::function<void(bool ok, const QString& summary)> onFinished);

    // Запуск задачи в Hermes Agent (синхронный вызов для фонового потока, без прав администратора)
    static QString runTask(const QString& userPrompt,
                           const QString& windowContext = QString(),
                           bool* okOut = nullptr);

    // Низкоуровневый запуск процесса без прав администратора с захватом вывода
    static bool runProcessNonElevated(const QString& commandLine,
                                      const QString& workingDir,
                                      QString* outputOut = nullptr,
                                      int timeoutMs = 60000,
                                      QString* errorOut = nullptr);
};
