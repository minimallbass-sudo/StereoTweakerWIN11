#pragma once
#include <QString>
#include <QVector>

struct WindowsServiceInfo {
    QString serviceName;       // Системное имя службы (например DiagTrack)
    QString displayName;       // Понятное название
    QString whatItDoes;        // Подробное объяснение, за что отвечает
    QString consequences;      // Последствия отключения
    QString whoCanDisable;     // Кому можно убирать (и кому нельзя)
    QString safetyTag;         // "Безопасно", "Осторожно", "Зависит от задач", "Системная", "Стандартная"
    bool isEnabled = true;     // true = не Disabled (Авто/Вручную), false = Отключена (SERVICE_DISABLED)
    bool isRunning = false;    // Запущена ли служба прямо сейчас
    quint32 pid = 0;           // PID процесса службы (если запущена)
    double ramMb = 0.0;        // Реально занятая память ОЗУ (МБ)
    int loadPercent = 0;       // Оценка нагрузки на систему (0–100)
    bool needsReboot = false;  // Требуется ли перезагрузка после переключения
    QString startTypeText;     // "Авто", "Вручную", "Отключена"
    bool isCurated = false;    // Входит в базовый список с подробными рекомендациями
};

class ServicesManager {
public:
    static QVector<WindowsServiceInfo> loadServices();
    static bool setServiceEnabled(WindowsServiceInfo& svc, bool enable, QString* errorOut = nullptr);
    static bool startServiceNow(WindowsServiceInfo& svc, QString* errorOut = nullptr);
    static bool stopServiceNow(WindowsServiceInfo& svc, QString* errorOut = nullptr);
    static bool setServiceStartType(WindowsServiceInfo& svc, int mode, QString* errorOut = nullptr); // 0=Auto, 1=Manual, 2=Disabled
};