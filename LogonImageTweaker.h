// LogonImageTweaker.h
#pragma once
#include <QString>

class LogonImageTweaker {
public:
    static QString currentLockScreenImage();
    static bool setLockScreenImage(const QString& imagePath, QString* errorOut = nullptr);
    static bool resetLockScreenImage(QString* errorOut = nullptr);
};