#pragma once
#include <QString>

// Простой файловый логгер: %LOCALAPPDATA%\StereoTweaker\logs\stereotweaker.log (ротация 1 МБ)
namespace AppLogger {
void init();
void log(const QString& msg);
QString logFilePath();
QString tailText(int maxBytes = 60000);   // хвост лога + версия/Windows
QString sendUrl();                         // ссылка, куда отправлять (меняется в админке)
void setSendUrl(const QString& url);
// Копирует логи в буфер обмена и открывает ссылку. Возвращает сообщение для пользователя.
QString sendLogs();
}
