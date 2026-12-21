#include "AppLogger.h"
#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QMutex>
#include <QSettings>
#include <QStandardPaths>
#include <QSysInfo>
#include <QUrl>

static QMutex g_mx;
static QtMessageHandler g_prev = nullptr;

namespace AppLogger {

QString logFilePath() {
    QString dir = qEnvironmentVariable("LOCALAPPDATA") + "/StereoTweaker/logs";
    QDir().mkpath(dir);
    return dir + "/stereotweaker.log";
}

void log(const QString& msg) {
    QMutexLocker lk(&g_mx);
    QFile f(logFilePath());
    if (f.size() > 1024 * 1024) { QFile::remove(f.fileName() + ".old"); f.rename(f.fileName() + ".old"); }
    if (f.open(QIODevice::Append | QIODevice::Text)) {
        f.write((QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss.zzz") + "  " + msg + "\n").toUtf8());
    }
}

static void handler(QtMsgType t, const QMessageLogContext& c, const QString& m) {
    const char* lv = t == QtDebugMsg ? "DBG" : t == QtInfoMsg ? "INF" : t == QtWarningMsg ? "WRN" : "ERR";
    log(QString("[%1] %2").arg(lv, m));
    if (g_prev) g_prev(t, c, m);
}

void init() {
    g_prev = qInstallMessageHandler(handler);
    log(QString("=== Запуск StereoTweaker, %1 ===").arg(QSysInfo::prettyProductName()));
}

QString tailText(int maxBytes) {
    QFile f(logFilePath());
    QByteArray data;
    if (f.open(QIODevice::ReadOnly)) {
        if (f.size() > maxBytes) f.seek(f.size() - maxBytes);
        data = f.readAll();
    }
    return QString("StereoTweaker %1 | %2 | %3\n\n").arg(QCoreApplication::applicationVersion(),
               QSysInfo::prettyProductName(), QSysInfo::currentCpuArchitecture()) + QString::fromUtf8(data);
}

QString sendUrl() {
    return QSettings().value("LogSend/Url", "https://t.me/").toString();
}
void setSendUrl(const QString& url) { QSettings().setValue("LogSend/Url", url.trimmed()); }

QString sendLogs() {
    QApplication::clipboard()->setText(tailText());
    const QString url = sendUrl();
    if (url.isEmpty()) return "Логи скопированы в буфер обмена. Ссылка для отправки не задана администратором.";
    QDesktopServices::openUrl(QUrl(url));
    return "Логи скопированы в буфер обмена. Вставьте их (Ctrl+V) в открывшемся окне и отправьте.";
}

} // namespace AppLogger
