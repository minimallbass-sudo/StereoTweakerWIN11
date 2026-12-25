#pragma once
#include <QString>
#include <QStringList>
#include <QVector>
#include "ContextMenuEditor.h"

struct ContextPresetItem {
    QString id;
    QString title;
    QString description;
    QVector<ContextTarget> targets;
    QString command;
    QString icon;
    bool runAsAdmin = false;
    bool isEnabled = false;
};

class ContextMenuPresets {
public:
    static QVector<ContextPresetItem> loadPresets();
    static bool setPresetEnabled(ContextPresetItem& preset, bool enable, QString* errorOut = nullptr);

    static bool addQuickCommand(ContextTarget target,
                                const QString& title,
                                const QString& rawCommand,
                                bool runAsAdmin,
                                QString* errorOut = nullptr);

    // Управление сепаратором и позицией (Top / Bottom / Default) для существующего ключа shell
    static bool setEntrySeparator(const ScannedMenuEntry& entry, bool sepBefore, bool sepAfter, QString* errorOut = nullptr);
    static bool setEntryPosition(const ScannedMenuEntry& entry, const QString& position, QString* errorOut = nullptr);

    // Быстрые пути для каскадных меню «Переместить в...» и «Копировать в...»
    static QStringList loadQuickFolders();
    static bool addQuickFolder(const QString& folderPath, QString* errorOut = nullptr);
    static bool removeQuickFolder(const QString& folderPath, QString* errorOut = nullptr);
    static bool syncMoveCopyMenus(QString* errorOut = nullptr);

    // Подписи к верхним кнопкам
    static bool isTopBarLabelsEnabled();
    static bool setTopBarLabelsEnabled(bool enabled, QString* infoOut = nullptr);

    // Автоматическая миграция установленных пунктов копирования (имя/путь/код) с PowerShell на мгновенный бесшумный режим
    static void migrateSilentCopyPresets();
};