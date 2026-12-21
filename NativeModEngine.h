#pragma once
#include <QString>
#include <QVector>

struct BuiltinHookMod {
    QString id;
    QString title;
    QString description;
    QString targetProcess;
    QString dllFileName;
    bool dllExists = false;
    bool isLoaded = false;
};

class NativeModEngine {
public:
    static QString modsDirectory();
    static QVector<BuiltinHookMod> scanBuiltinMods();
    static bool setModActive(BuiltinHookMod& mod, bool active, QString* errorOut = nullptr);
    static void applySavedModsOnStartup();
};