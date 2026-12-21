#pragma once
#include <QString>
#include <QStringList>
#include <QVector>

enum class ContextTarget {
    FileExtension,     // Конкретный формат / выбранный файл (.mp4, .png и др.)
    AllFiles,          // Все файлы (*)
    Folders,           // Папки (Directory)
    FolderBackground,  // Фон папки (Directory\Background)
    DesktopBackground  // Пустое место Рабочего стола (DesktopBackground + Directory\Background)
};

enum class MenuViewLayer {
    ModernWin11,       // 1-я страница нового меню Windows 11 (только реальные modern-пункты)
    ClassicFull,       // Классическое меню / «Показать дополнительные параметры» (Shift+F10)
    AllEntries         // Все пункты вместе со скрытыми и Shift-only
};

enum class MenuEntryCategory {
    SystemBuiltin,     // Встроенные пункты Windows 11
    ModernPackage,     // Современные пакеты / расширения Windows 11 (PackagedCom)
    CustomOrShell      // Пользовательские и классические shell / shellex пункты
};

struct MenuSubItem {
    QString title;            // Название подпункта
    QString command;          // Команда подпункта (если есть)
    QString regValueOrKey;    // Имя параметра / ключа
    QString iconPath;         // Иконка подпункта (если есть)
    bool checked = true;      // Галочка: включён / добавлен
    bool readOnly = false;    // Системный справочный подпункт (нельзя менять через реестр)
};

struct ScannedMenuEntry {
    QString title;               // Отображаемое название пункта (после SHLoadIndirectString)
    QString rawTitle;            // Исходное значение из реестра (MUIVerb / Default)
    QString verbKeyName;         // Точное имя ключа реестра (для реальной сортировки Explorer)
    QString shortcutHint;        // Горячая клавиша справа (Enter, F5, Ctrl+Shift+C, Alt+Enter, Shift+F10)
    QString appName;             // Программа / источник
    QString command;             // Команда запуска
    QString iconPath;            // Путь к иконке ("path,idx" или "exe")
    QString position;            // "Top", "Bottom" или ""
    QString appliesTo;           // Фильтр AppliesTo (AQS-выражение Windows Explorer)
    QString clsid;               // CLSID / Package ID
    QString hiveName;            // "HKCU", "HKLM" или "SYS"
    QString regKeyPath;          // Путь ключа в реестре
    QString scopeLabel;          // Контекст / источник
    QString menuLayerNote;       // Пояснение: где реально работает этот пункт в Windows 11
    MenuEntryCategory category = MenuEntryCategory::CustomOrShell;
    int sortGroup = 1;           // 0=Top, 1=Primary, 2=Extensions/Custom, 3=Bottom, 4=ShowMoreOptions
    bool separatorBefore = false;// CommandFlags & 0x20 (ECF_SEPARATORBEFORE)
    bool separatorAfter = false; // CommandFlags & 0x40 (ECF_SEPARATORAFTER)
    bool isExtended = false;     // Ключ Extended (показ только с Shift+ПКМ в классическом меню)
    bool hasUacShield = false;   // HasLUAShield
    bool noWorkingDirectory = false; // NoWorkingDirectory
    bool isShowMoreOptions = false;  // Строка «Показать дополнительные параметры» в Win11
    bool isHiddenByVelocity = false; // Скрыто флагом HideBasedOnVelocityId
    bool hasSubmenu = false;     // Наличие подменю (›)
    bool isHandler = false;      // shellex / COM обработчик
    bool worksInModernMenu = false; // Реально отображается/управляется в новом меню Win 11
    bool isClassicOnly = false;     // Только в классическом меню / за «Показать доп. параметры»
    bool isModernVisible = true;
    bool isClassicVisible = true;
    bool canToggle = true;
    bool canEdit = false;        // Можно ли редактировать свойства (название, команда, иконка и т.д.)
    bool canReorder = false;     // Можно ли менять Position (Top/Default/Bottom)
    bool canRenameKey = false;   // Можно ли реально переставлять порядок переименованием ключа HKCU
    bool canDeletePermanently = false;
    QVector<MenuSubItem> subItems;
};

struct MenuEntryEditData {
    QString title;
    QString command;
    QString iconPath;
    QString position;            // "", "Top", "Bottom"
    QString appliesTo;
    bool separatorBefore = false;
    bool separatorAfter = false;
    bool isExtended = false;
    bool hasUacShield = false;
    bool noWorkingDirectory = false;
};

struct InstalledAppCandidate {
    QString id;
    QString displayTitle;
    QString appName;
    QString executablePath;
    QString fileCommand;
    QString folderCommand;
    QString backgroundCommand;
    QString iconPath;
    QStringList defaultSubItems; // Формат "Название|Команда"
    bool isInstalled = false;
};

class ContextMenuEditor {
public:
    static QString normalizeExt(const QString& extOrFilePath);
    static QString targetDisplayName(ContextTarget target, const QString& extOrFile = QString());
    static QString readDefaultAppForExt(const QString& extOrFile);

    // Полное сканирование в реальном порядке Windows 11 для выбранного слоя меню
    static QVector<ScannedMenuEntry> scanEntriesForTarget(ContextTarget target,
                                                          const QString& extOrFile,
                                                          MenuViewLayer layer = MenuViewLayer::ClassicFull);

    // Совместимая перегрузка (true -> ModernWin11, false -> ClassicFull)
    static QVector<ScannedMenuEntry> scanEntriesForTarget(ContextTarget target,
                                                          const QString& extOrFile,
                                                          bool forModernStyle) {
        return scanEntriesForTarget(target, extOrFile,
                                    forModernStyle ? MenuViewLayer::ModernWin11 : MenuViewLayer::ClassicFull);
    }

    static QVector<InstalledAppCandidate> scanInstalledCandidates();

    // Включение / скрытие пункта и подпунктов
    static bool setEntryModernVisible(const ScannedMenuEntry& entry, bool visible, QString* errorOut = nullptr);
    static bool setEntryClassicVisible(const ScannedMenuEntry& entry, bool visible, QString* errorOut = nullptr);
    static bool setSubItemChecked(ScannedMenuEntry& entry, int subIndex, bool checked, QString* errorOut = nullptr);

    // Редактирование существующего shell-пункта
    static bool updateEntry(const ScannedMenuEntry& entry, const MenuEntryEditData& data, QString* errorOut = nullptr);

    // Реальное перемещение пункта вверх / вниз (Position + переименование префикса ключа для HKCU!)
    static bool moveEntryRelative(const QVector<ScannedMenuEntry>& currentList,
                                  int index,
                                  int delta, // -1 вверх, +1 вниз
                                  QString* messageOut = nullptr,
                                  QString* errorOut = nullptr);

    // Удобные утилиты
    static bool duplicateEntryToHkcu(const ScannedMenuEntry& entry, QString* newTitleOut = nullptr, QString* errorOut = nullptr);
    static bool openEntryInRegedit(const ScannedMenuEntry& entry, QString* errorOut = nullptr);

    // Безвозвратное удаление пункта из реестра
    static bool deleteEntryPermanently(const ScannedMenuEntry& entry, QString* errorOut = nullptr);

    // Добавление нового пункта (включая подпункты) в выбранный контекст
    static bool addCustomEntry(ContextTarget target, const QString& extOrFile,
                               const QString& title, const QString& command,
                               const QString& iconPath, bool addSeparator,
                               const QStringList& subItemsRaw = QStringList(),
                               QString* errorOut = nullptr);

    static bool isClassicMenuForced();
    static bool setClassicMenuForced(bool forceClassic, QString* errorOut = nullptr);
    static void restartExplorer();

    // Вспомогательный разбор строк реестра (в т.ч. @dll,-id)
    static QString resolveIndirectString(const QString& input);
};
