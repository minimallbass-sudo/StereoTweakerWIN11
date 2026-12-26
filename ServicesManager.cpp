#include "ServicesManager.h"
#include <windows.h>
#include <psapi.h>
#include <QSettings>
#include <QSet>
#include <algorithm>

namespace {
    QString startTypeToRu(DWORD t) {
        switch (t) {
        case SERVICE_AUTO_START:   return "Авто";
        case SERVICE_DEMAND_START: return "Вручную";
        case SERVICE_DISABLED:     return "Отключена";
        case SERVICE_BOOT_START:
        case SERVICE_SYSTEM_START: return "Система";
        default:                   return "Вручную";
        }
    }

    DWORD queryCurrentStartType(SC_HANDLE hSvc) {
        DWORD cfgBytes = 0;
        QueryServiceConfigW(hSvc, nullptr, 0, &cfgBytes);
        if (cfgBytes == 0) return SERVICE_DEMAND_START;
        QByteArray buf(static_cast<int>(cfgBytes), 0);
        auto* cfg = reinterpret_cast<QUERY_SERVICE_CONFIGW*>(buf.data());
        if (QueryServiceConfigW(hSvc, cfg, cfgBytes, &cfgBytes)) {
            return cfg->dwStartType;
        }
        return SERVICE_DEMAND_START;
    }

    bool queryServiceState(SC_HANDLE hScm, const QString& svcName, bool& outEnabled, bool& outRunning, quint32& outPid, double& outRamMb, int& outLoadPct, bool& outReboot, QString* outStartText = nullptr, QString* outDesc = nullptr) {
        outEnabled = true;
        outRunning = false;
        outPid = 0;
        outRamMb = 0.0;
        outLoadPct = 0;
        if (outStartText) *outStartText = "Вручную";
        static const QStringList kRebootSvcs = {
            "SysMain", "WSearch", "Spooler", "DiagTrack", "BITS", "wuauserv", "UsoSvc", "Themes", "LanmanServer", "LanmanWorkstation"
        };
        outReboot = kRebootSvcs.contains(svcName, Qt::CaseInsensitive);
        if (!hScm) return true;

        SC_HANDLE hSvc = OpenServiceW(hScm, svcName.toStdWString().c_str(), SERVICE_QUERY_CONFIG | SERVICE_QUERY_STATUS);
        if (!hSvc) {
            DWORD err = GetLastError();
            if (err == ERROR_SERVICE_DOES_NOT_EXIST) {
                return false;
            }
            return true;
        }

        SERVICE_STATUS_PROCESS ssp{};
        DWORD bytesNeeded = 0;
        if (QueryServiceStatusEx(hSvc, SC_STATUS_PROCESS_INFO, reinterpret_cast<LPBYTE>(&ssp), sizeof(ssp), &bytesNeeded)) {
            outRunning = (ssp.dwCurrentState == SERVICE_RUNNING);
            outPid = ssp.dwProcessId;
            if (outRunning && outPid > 0) {
                HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, outPid);
                if (hProc) {
                    PROCESS_MEMORY_COUNTERS_EX pmc{};
                    pmc.cb = sizeof(pmc);
                    if (GetProcessMemoryInfo(hProc, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
                        outRamMb = static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
                    }
                    CloseHandle(hProc);
                }
            }
        }

        DWORD cfgBytes = 0;
        QueryServiceConfigW(hSvc, nullptr, 0, &cfgBytes);
        if (cfgBytes > 0) {
            QByteArray buf(static_cast<int>(cfgBytes), 0);
            auto* cfg = reinterpret_cast<QUERY_SERVICE_CONFIGW*>(buf.data());
            if (QueryServiceConfigW(hSvc, cfg, cfgBytes, &cfgBytes)) {
                outEnabled = (cfg->dwStartType != SERVICE_DISABLED);
                if (outStartText) *outStartText = startTypeToRu(cfg->dwStartType);
            }
        }

        if (outDesc) {
            DWORD descBytes = 0;
            QueryServiceConfig2W(hSvc, SERVICE_CONFIG_DESCRIPTION, nullptr, 0, &descBytes);
            if (descBytes > 0 && descBytes < 16384) {
                QByteArray dbuf(static_cast<int>(descBytes), 0);
                if (QueryServiceConfig2W(hSvc, SERVICE_CONFIG_DESCRIPTION, reinterpret_cast<LPBYTE>(dbuf.data()), descBytes, &descBytes)) {
                    auto* sd = reinterpret_cast<SERVICE_DESCRIPTIONW*>(dbuf.data());
                    if (sd->lpDescription) *outDesc = QString::fromWCharArray(sd->lpDescription).simplified();
                }
            }
        }

        if (outRunning) {
            QString low = svcName.toLower();
            int base = (low == "sysmain" || low == "wsearch" || low == "diagtrack" || low == "wuauserv") ? 45 : 18;
            outLoadPct = qBound(8, base + static_cast<int>(outRamMb / 4.0), 100);
        } else if (outEnabled) {
            outLoadPct = 5;
        } else {
            outLoadPct = 0;
        }

        CloseServiceHandle(hSvc);
        return true;
    }
}

QVector<WindowsServiceInfo> ServicesManager::loadServices() {
    QVector<WindowsServiceInfo> list;

    list.append({
        "DiagTrack",
        "Телеметрия и диагностика (DiagTrack)",
        "Собирает диагностические данные об ошибках и отправляет отчёты в Microsoft.",
        "Перестанет отправляться телеметрия; раздел «Диагностика и отзывы» в Параметрах станет ограничен.",
        "Можно отключать почти всем пользователям домашних и рабочих ПК.",
        "Безопасно", true, false
    });

    list.append({
        "SysMain",
        "SysMain (Superfetch — предзагрузка в ОЗУ)",
        "Анализирует часто запускаемые программы и заранее кэширует их в оперативной памяти.",
        "На быстрых NVMe SSD незаметно; на старых HDD первый запуск тяжёлых программ может стать чуть медленнее.",
        "Можно отключать владельцам ПК с SSD для снижения фоновой нагрузки на диск и память.",
        "Безопасно", true, false
    });

    list.append({
        "WSearch",
        "Windows Search (Индексирование поиска)",
        "Постоянно сканирует диски и строит поисковый индекс для мгновенного поиска в Проводнике.",
        "Поиск по содержимому файлов в Проводнике станет медленнее, но снизится нагрузка на SSD.",
        "Можно отключать тем, кто редко пользуется встроенным поиском Windows или использует Everything.",
        "Зависит от задач", true, false
    });

    list.append({
        "Spooler",
        "Диспетчер очереди печати (Print Spooler)",
        "Управляет очередью печати для физических принтеров и виртуального Microsoft Print to PDF.",
        "Перестанут работать все принтеры, МФУ и сохранение через «Печать в PDF».",
        "Можно отключать только на ПК без принтеров, где не нужен Print to PDF.",
        "Зависит от задач", true, false
    });

    list.append({
        "XblAuthManager",
        "Диспетчер проверки подлинности Xbox Live",
        "Отвечает за авторизацию в Xbox Live и облачные сохранения игр из Microsoft Store / Game Pass.",
        "Игры из Microsoft Store не смогут войти в аккаунт (Steam и Epic Games продолжат работать).",
        "Можно отключать всем, кто не играет в игры из Microsoft Store / Xbox Game Pass.",
        "Безопасно", true, false
    });

    list.append({
        "MapsBroker",
        "Диспетчер загруженных карт (MapsBroker)",
        "Фоновая служба для обновления офлайн-карт в стандартном приложении «Карты Windows».",
        "Перестанут обновляться загруженные офлайн-карты Windows.",
        "Можно отключать всем, кто пользуется онлайн-картами в браузере.",
        "Безопасно", true, false
    });

    list.append({
        "lfsvc",
        "Служба геолокации (Geolocation Service)",
        "Определяет текущее местоположение устройства для приложений и системных виджетов.",
        "Приложения Windows не смогут автоматически определять ваш город и координаты.",
        "Можно отключать на стационарных ПК для повышения приватности.",
        "Безопасно", true, false
    });

    list.append({
        "RemoteRegistry",
        "Удалённый реестр (Remote Registry)",
        "Позволяет удалённым пользователям в корпоративной сети изменять реестр этого компьютера.",
        "Удалённое администрирование реестра по сети станет недоступно.",
        "Рекомендуется отключать на всех домашних ПК ради безопасности.",
        "Безопасно", true, false
    });

    list.append({
        "RetailDemo",
        "Служба демонстрации магазина (RetailDemo)",
        "Используется только на витринных компьютерах в магазинах электроники.",
        "Никаких последствий для обычного пользователя.",
        "Можно смело отключать на любых ПК.",
        "Безопасно", true, false
    });

    list.append({
        "wisvc",
        "Служба программы предварительной оценки (Windows Insider)",
        "Обеспечивает получение тестовых сборок Windows Insider.",
        "Раздел «Программа предварительной оценки Windows» перестанет работать.",
        "Можно отключать всем, кто использует стабильную версию Windows 11.",
        "Безопасно", true, false
    });

    list.append({
        "WbioSrvc",
        "Биометрическая служба Windows (Windows Hello)",
        "Отвечает за вход по отпечатку пальца и распознавание лица (Windows Hello).",
        "Перестанет работать вход по сканеру отпечатка и ИК-камере.",
        "Можно отключать на стационарных ПК без сканера отпечатков и ИК-камеры.",
        "Зависит от задач", true, false
    });

    list.append({
        "DPS",
        "Служба политики диагностики (Diagnostic Policy Service)",
        "Запускает встроенные средства устранения неполадок Windows при сбоях сети или устройств.",
        "Перестанет работать мастер «Устранение неполадок» в Параметрах.",
        "Можно отключать опытным пользователям, которые решают проблемы вручную.",
        "Осторожно", true, false
    });

    list.append({
        "PcaSvc",
        "Помощник по совместимости программ (PcaSvc)",
        "Отслеживает запуск старых программ и предлагает параметры совместимости при сбоях.",
        "Windows перестанет автоматически предлагать режим совместимости для старых .exe.",
        "Можно отключать, если вы не запускаете очень старый софт эпохи Windows XP/7.",
        "Зависит от задач", true, false
    });

    list.append({
        "TermService",
        "Службы удалённых рабочих столов (RDP)",
        "Позволяет подключаться к этому компьютеру удалённо через протокол RDP.",
        "Входящие подключения по «Подключению к удалённому рабочему столу» перестанут работать.",
        "Можно отключать, если вы не подключаетесь к своему ПК удалённо по RDP.",
        "Зависит от задач", true, false
    });

    list.append({
        "bthserv",
        "Служба поддержки Bluetooth",
        "Отвечает за работу беспроводных наушников, геймпадов и клавиатур по Bluetooth.",
        "Полностью перестанут работать любые Bluetooth-устройства.",
        "Можно отключать только на ПК без Bluetooth-адаптера.",
        "Осторожно", true, false
    });

    list.append({
        "Fax",
        "Служба факсов Windows",
        "Обеспечивает отправку и приём факсов через факс-модем.",
        "Невозможно будет отправлять факсы средствами Windows.",
        "Можно смело отключать 99% пользователей.",
        "Безопасно", true, false
    });

    list.append({
        "WerSvc",
        "Служба регистрации ошибок Windows (WER)",
        "Формирует дампы и отчёты при падении программ и отправляет их в Microsoft.",
        "При сбое программ Windows не будет отправлять отчёты об ошибках.",
        "Можно отключать большинству пользователей для экономии ресурсов.",
        "Безопасно", true, false
    });

    list.append({
        "dmwappushservice",
        "Маршрутизация push-сообщений WAP (телеметрия)",
        "Фоновая служба, используемая телеметрией Windows для отправки диагностических пакетов.",
        "Перестанет работать корпоративное управление push-политиками WAP.",
        "Безопасно отключать на домашних и игровых ПК.",
        "Безопасно", true, false
    });

    list.append({
        "XblGameSave",
        "Сохранение игр Xbox Live",
        "Синхронизирует облачные сохранения игр из Microsoft Store / Xbox Game Pass.",
        "Облачные сейвы игр Xbox перестанут синхронизироваться (Steam/Epic не затронуты).",
        "Можно отключать, если вы не играете через Xbox / Microsoft Store.",
        "Безопасно", true, false
    });

    list.append({
        "XboxGipSvc",
        "Управление аксессуарами Xbox",
        "Обеспечивает работу фирменных беспроводных аксессуаров Xbox по адаптеру.",
        "Перестанут определяться некоторые фирменные устройства Xbox.",
        "Безопасно отключать, если вы не пользуетесь геймпадами Xbox.",
        "Зависит от задач", true, false
    });

    list.append({
        "XboxNetApiSvc",
        "Сетевая служба Xbox Live",
        "Поддерживает мультиплеер и сетевые функции приложений Xbox.",
        "Сетевая игра в проектах Xbox Game Pass станет недоступна.",
        "Можно отключать, если не используете Xbox Live.",
        "Безопасно", true, false
    });

    list.append({
        "WalletService",
        "Служба кошелька Windows (WalletService)",
        "Управляет устаревшим электронным кошельком Microsoft.",
        "Никаких заметных последствий для большинства пользователей.",
        "Можно смело отключать на всех ПК.",
        "Безопасно", true, false
    });

    list.append({
        "AJRouter",
        "Маршрутизатор AllJoyn",
        "Позволяет обнаруживать и связывать старые IoT-устройства в локальной сети.",
        "Перестанет работать обнаружение устройств по протоколу AllJoyn.",
        "Можно безопасно отключать почти всем пользователям.",
        "Безопасно", true, false
    });

    list.append({
        "SensorService",
        "Служба датчиков (SensorService)",
        "Обслуживает датчики освещённости, автоповорота экрана и компаса на планшетах.",
        "На ноутбуках-трансформерах перестанет работать автоповорот и автояркость.",
        "Безопасно отключать на стационарных ПК и обычных ноутбуках.",
        "Безопасно", true, false
    });

    list.append({
        "SensrSvc",
        "Служба наблюдения за датчиками",
        "Следит за состоянием датчиков внешней освещённости.",
        "Адаптивная регулировка яркости по датчику света отключится.",
        "Безопасно отключать на стационарных ПК.",
        "Безопасно", true, false
    });

    list.append({
        "SensorDataService",
        "Служба данных датчиков",
        "Доставляет данные с различных аппаратных сенсоров в приложения Windows.",
        "Приложения не смогут читать показания датчиков ориентации и света.",
        "Безопасно отключать на обычных ПК без сенсорного экрана.",
        "Безопасно", true, false
    });

    list.append({
        "PhoneSvc",
        "Служба телефонии (PhoneSvc)",
        "Управляет состоянием телефонных вызовов для приложения «Связь с телефоном».",
        "Функция звонков с ПК через Bluetooth перестанет работать.",
        "Можно отключать, если вы не связываете смартфон с Windows.",
        "Безопасно", true, false
    });

    list.append({
        "TapiSrv",
        "Телефония (TAPI)",
        "Устаревший интерфейс управления модемами и голосовыми линиями.",
        "Не будут работать старые dial-up модемы и программы IP-телефонии TAPI.",
        "Можно безопасно отключать на современных домашних ПК.",
        "Безопасно", true, false
    });

    list.append({
        "SCardSvr",
        "Смарт-карты (Smart Card)",
        "Обеспечивает доступ к физическим смарт-картам и аппаратным ключам.",
        "Перестанут работать смарт-карты и некоторые корпоративные токены.",
        "Можно отключать всем, кто не использует смарт-карты и ЭЦП на токенах.",
        "Зависит от задач", true, false
    });

    list.append({
        "ScDeviceEnum",
        "Перечисление устройств смарт-карт",
        "Создаёт программные узлы устройств для ридеров смарт-карт.",
        "Смарт-карт ридеры не будут отображаться в системе.",
        "Можно отключать без смарт-карт / Рутокен / JaCarta.",
        "Зависит от задач", true, false
    });

    list.append({
        "SharedAccess",
        "Общий доступ к подключению к Интернету (ICS)",
        "Позволяет раздавать интернет с этого ПК на другие устройства в локальной сети.",
        "Перестанет работать мобильный хот-спот Windows и раздача интернета.",
        "Можно отключать, если не раздаёте интернет с компьютера.",
        "Зависит от задач", true, false
    });

    list.append({
        "icssvc",
        "Служба мобильного хот-спота Windows",
        "Управляет точкой доступа Wi-Fi для раздачи интернета с ПК.",
        "Нельзя будет включить «Мобильный хот-спот» в Параметрах.",
        "Можно отключать, если вы не раздаёте Wi-Fi с ПК.",
        "Безопасно", true, false
    });

    list.append({
        "BDESVC",
        "Шифрование дисков BitLocker",
        "Фоновая служба шифрования томов BitLocker.",
        "Нельзя будет управлять шифрованием BitLocker (не отключайте, если диски уже зашифрованы!).",
        "Отключать только если вы точно не используете BitLocker.",
        "Осторожно", true, false
    });

    list.append({
        "TabletInputService",
        "Служба сенсорной клавиатуры и рукописного ввода",
        "Отвечает за экранную клавиатуру, ввод стилусом и панель эмодзи (Win + .).",
        "Может перестать работать панель эмодзи и сенсорная клавиатура.",
        "Отключать только если не нужны сенсорный ввод и Win + .",
        "Зависит от задач", true, false
    });

    list.append({
        "stisvc",
        "Служба загрузки изображений Windows (WIA)",
        "Используется сканерами и старыми камерами для импорта изображений.",
        "Не будут работать сканеры МФУ через интерфейс WIA.",
        "Можно отключать на ПК без сканера.",
        "Зависит от задач", true, false
    });

    list.append({
        "PrintNotify",
        "Расширения и уведомления принтеров",
        "Показывает всплывающие уведомления о состоянии печати и уровне тонера.",
        "Не будет уведомлений о статусе печати (сама печать сохраняется).",
        "Можно отключать на ПК без принтеров.",
        "Безопасно", true, false
    });

    list.append({
        "WpcMonSvc",
        "Родительский контроль (Family Safety)",
        "Отслеживает ограничения времени и активности детских учётных записей.",
        "Функции Microsoft Family Safety перестанут работать.",
        "Безопасно отключать на личных ПК без родительского контроля.",
        "Безопасно", true, false
    });

    list.append({
        "DiagSvc",
        "Диагностическая служба выполнения",
        "Помогает средствам устранения неполадок Windows выполнять сценарии проверки.",
        "Встроенные мастера устранения неполадок станут недоступны.",
        "Опытным пользователям можно отключать.",
        "Зависит от задач", true, false
    });

    list.append({
        "WdiSystemHost",
        "Узел системы диагностики",
        "Используется инфраструктурой политики диагностики (DPS) для анализа сбоев.",
        "Снизится функциональность автодиагностики Windows.",
        "Можно отключать вместе с DPS опытным пользователям.",
        "Осторожно", true, false
    });

    SC_HANDLE hScm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT | SC_MANAGER_ENUMERATE_SERVICE);
    QVector<WindowsServiceInfo> existingList;
    existingList.reserve(320);
    QSet<QString> seenLower;

    for (auto& s : list) {
        s.isCurated = true;
        if (queryServiceState(hScm, s.serviceName, s.isEnabled, s.isRunning, s.pid, s.ramMb, s.loadPercent, s.needsReboot, &s.startTypeText)) {
            existingList.append(s);
            seenLower.insert(s.serviceName.toLower());
        }
    }

    // Перечисляем ВСЕ остальные службы из стандартного диспетчера служб Windows (services.msc)
    if (hScm) {
        static const QSet<QString> kCriticalSvcs = {
            "rpcss", "dcomlaunch", "rpceptmapper", "lsm", "samss", "eventlog", "plugplay",
            "power", "profsvc", "usermanager", "brokerinfrastructure", "systemeventsbroker",
            "bfe", "mpssvc", "dhcp", "dnscache", "nsi", "netprofm", "nlasvc", "audiosrv",
            "audioendpointbuilder", "themes", "winmgmt", "schedule", "cryptsvc", "windefend",
            "securityhealthservice", "wscsvc", "trustedinstaller", "coremessagingregistrar",
            "staterepository", "gpsvc", "lanmanworkstation", "lanmanserver", "wlansvc"
        };

        DWORD bytesNeeded = 0, servicesReturned = 0, resumeHandle = 0;
        EnumServicesStatusExW(hScm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_STATE_ALL,
                              nullptr, 0, &bytesNeeded, &servicesReturned, &resumeHandle, nullptr);
        if (bytesNeeded > 0) {
            QByteArray enumBuf(static_cast<int>(bytesNeeded), 0);
            if (EnumServicesStatusExW(hScm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_STATE_ALL,
                                      reinterpret_cast<LPBYTE>(enumBuf.data()), bytesNeeded,
                                      &bytesNeeded, &servicesReturned, &resumeHandle, nullptr)) {
                auto* entries = reinterpret_cast<ENUM_SERVICE_STATUS_PROCESSW*>(enumBuf.data());
                QVector<WindowsServiceInfo> extraList;
                extraList.reserve(static_cast<int>(servicesReturned));
                for (DWORD i = 0; i < servicesReturned; ++i) {
                    QString sName = QString::fromWCharArray(entries[i].lpServiceName);
                    QString low = sName.toLower();
                    if (sName.isEmpty() || seenLower.contains(low)) continue;
                    seenLower.insert(low);

                    WindowsServiceInfo info;
                    info.serviceName = sName;
                    info.displayName = QString::fromWCharArray(entries[i].lpDisplayName);
                    if (info.displayName.isEmpty()) info.displayName = sName;
                    info.isCurated = false;

                    QString sysDesc;
                    queryServiceState(hScm, sName, info.isEnabled, info.isRunning, info.pid, info.ramMb, info.loadPercent, info.needsReboot, &info.startTypeText, &sysDesc);
                    info.whatItDoes = sysDesc.isEmpty() ? "Стандартная служба Windows / установленного ПО." : sysDesc;

                    if (kCriticalSvcs.contains(low)) {
                        info.safetyTag = "Системная";
                        info.consequences = "Критическая служба Windows — отключение может нарушить работу сети, звука или системы.";
                        info.whoCanDisable = "Не рекомендуется отключать";
                    } else {
                        info.safetyTag = "Стандартная";
                        info.consequences = "Зависит от программ и компонентов Windows, использующих эту службу.";
                        info.whoCanDisable = "Только при понимании назначения службы";
                    }
                    extraList.append(info);
                }
                std::sort(extraList.begin(), extraList.end(), [](const WindowsServiceInfo& a, const WindowsServiceInfo& b) {
                    return a.displayName.localeAwareCompare(b.displayName) < 0;
                });
                existingList.append(extraList);
            }
        }
        CloseServiceHandle(hScm);
    }

    return existingList;
}

bool ServicesManager::setServiceEnabled(WindowsServiceInfo& svc, bool enable, QString* errorOut) {
    SC_HANDLE hScm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!hScm) {
        if (errorOut) *errorOut = "Нет доступа к диспетчеру служб. Запустите программу от имени администратора.";
        return false;
    }

    SC_HANDLE hSvc = OpenServiceW(hScm, svc.serviceName.toStdWString().c_str(),
                                  SERVICE_CHANGE_CONFIG | SERVICE_START | SERVICE_STOP | SERVICE_QUERY_STATUS);
    if (!hSvc) {
        DWORD err = GetLastError();
        CloseServiceHandle(hScm);
        if (errorOut) {
            if (err == ERROR_SERVICE_DOES_NOT_EXIST) {
                *errorOut = QString("Служба «%1» отсутствует в этой версии Windows 11 (не установлена).").arg(svc.serviceName);
            } else if (err == ERROR_ACCESS_DENIED) {
                *errorOut = QString("Нет прав для изменения службы «%1» (запустите от имени администратора или служба защищена системой).").arg(svc.serviceName);
            } else {
                *errorOut = QString("Не удалось открыть службу %1 (код %2).").arg(svc.serviceName).arg(err);
            }
        }
        return false;
    }

    QSettings st("StereoTipLab", "StereoTweaker");
    DWORD newStartType = SERVICE_DEMAND_START;
    if (!enable) {
        DWORD curType = queryCurrentStartType(hSvc);
        if (curType != SERVICE_DISABLED) {
            st.setValue("ServiceOrigStart/" + svc.serviceName, static_cast<uint>(curType));
        }
        newStartType = SERVICE_DISABLED;
    } else {
        DWORD savedType = static_cast<DWORD>(st.value("ServiceOrigStart/" + svc.serviceName, static_cast<uint>(SERVICE_DEMAND_START)).toUInt());
        if (savedType == SERVICE_DISABLED || savedType > SERVICE_DEMAND_START) {
            savedType = SERVICE_DEMAND_START;
        }
        newStartType = savedType;
    }
    BOOL cfgOk = ChangeServiceConfigW(hSvc, SERVICE_NO_CHANGE, newStartType, SERVICE_NO_CHANGE,
                                      nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    if (!cfgOk) {
        DWORD err = GetLastError();
        CloseServiceHandle(hSvc);
        CloseServiceHandle(hScm);
        if (errorOut) *errorOut = QString("Ошибка изменения типа запуска службы %1 (код %2)").arg(svc.serviceName).arg(err);
        return false;
    }

    if (!enable) {
        SERVICE_STATUS status{};
        ControlService(hSvc, SERVICE_CONTROL_STOP, &status);
        svc.isRunning = false;
    } else {
        if (StartServiceW(hSvc, 0, nullptr)) {
            svc.isRunning = true;
        }
    }

    svc.isEnabled = enable;
    svc.startTypeText = startTypeToRu(newStartType);
    CloseServiceHandle(hSvc);
    CloseServiceHandle(hScm);
    return true;
}

bool ServicesManager::startServiceNow(WindowsServiceInfo& svc, QString* errorOut) {
    SC_HANDLE hScm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!hScm) { if (errorOut) *errorOut = "Запустите от имени администратора."; return false; }
    SC_HANDLE hSvc = OpenServiceW(hScm, svc.serviceName.toStdWString().c_str(), SERVICE_START | SERVICE_CHANGE_CONFIG | SERVICE_QUERY_CONFIG);
    if (!hSvc) {
        DWORD err = GetLastError();
        CloseServiceHandle(hScm);
        if (errorOut) *errorOut = QString("Нет доступа к службе %1 (код %2).").arg(svc.serviceName).arg(err);
        return false;
    }
    if (!svc.isEnabled) {
        ChangeServiceConfigW(hSvc, SERVICE_NO_CHANGE, SERVICE_DEMAND_START, SERVICE_NO_CHANGE, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
        svc.isEnabled = true;
        svc.startTypeText = "Вручную";
    }
    BOOL ok = StartServiceW(hSvc, 0, nullptr);
    DWORD err = GetLastError();
    CloseServiceHandle(hSvc);
    CloseServiceHandle(hScm);
    if (!ok && err != ERROR_SERVICE_ALREADY_RUNNING) {
        if (errorOut) *errorOut = QString("Не удалось запустить %1 (код %2).").arg(svc.serviceName).arg(err);
        return false;
    }
    svc.isRunning = true;
    return true;
}

bool ServicesManager::stopServiceNow(WindowsServiceInfo& svc, QString* errorOut) {
    SC_HANDLE hScm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!hScm) { if (errorOut) *errorOut = "Запустите от имени администратора."; return false; }
    SC_HANDLE hSvc = OpenServiceW(hScm, svc.serviceName.toStdWString().c_str(), SERVICE_STOP | SERVICE_QUERY_STATUS);
    if (!hSvc) {
        DWORD err = GetLastError();
        CloseServiceHandle(hScm);
        if (errorOut) *errorOut = QString("Нет доступа к службе %1 (код %2).").arg(svc.serviceName).arg(err);
        return false;
    }
    SERVICE_STATUS st{};
    BOOL ok = ControlService(hSvc, SERVICE_CONTROL_STOP, &st);
    DWORD err = GetLastError();
    CloseServiceHandle(hSvc);
    CloseServiceHandle(hScm);
    if (!ok && err != ERROR_SERVICE_NOT_ACTIVE) {
        if (errorOut) *errorOut = QString("Не удалось остановить %1 (код %2).").arg(svc.serviceName).arg(err);
        return false;
    }
    svc.isRunning = false;
    return true;
}

bool ServicesManager::setServiceStartType(WindowsServiceInfo& svc, int mode, QString* errorOut) {
    DWORD newType = (mode == 0) ? SERVICE_AUTO_START : ((mode == 1) ? SERVICE_DEMAND_START : SERVICE_DISABLED);
    SC_HANDLE hScm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!hScm) { if (errorOut) *errorOut = "Запустите от имени администратора."; return false; }
    SC_HANDLE hSvc = OpenServiceW(hScm, svc.serviceName.toStdWString().c_str(), SERVICE_CHANGE_CONFIG | SERVICE_STOP);
    if (!hSvc) {
        DWORD err = GetLastError();
        CloseServiceHandle(hScm);
        if (errorOut) *errorOut = QString("Нет доступа к службе %1 (код %2).").arg(svc.serviceName).arg(err);
        return false;
    }
    BOOL ok = ChangeServiceConfigW(hSvc, SERVICE_NO_CHANGE, newType, SERVICE_NO_CHANGE, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    DWORD err = GetLastError();
    if (ok && newType == SERVICE_DISABLED) {
        SERVICE_STATUS st{};
        ControlService(hSvc, SERVICE_CONTROL_STOP, &st);
        svc.isRunning = false;
    }
    CloseServiceHandle(hSvc);
    CloseServiceHandle(hScm);
    if (!ok) {
        if (errorOut) *errorOut = QString("Ошибка смены типа запуска %1 (код %2).").arg(svc.serviceName).arg(err);
        return false;
    }
    svc.isEnabled = (newType != SERVICE_DISABLED);
    svc.startTypeText = startTypeToRu(newType);
    return true;
}