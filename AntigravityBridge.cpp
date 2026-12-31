#include "AntigravityBridge.h"
#include "HermesAgentBridge.h"
#include "AppLogger.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>

int AntigravityBridge::activeChatEngine() {
    QSettings st("StereoTipLab", "StereoTweaker");
    if (st.contains("StereoAgent/ActiveChatEngine")) {
        return qBound(0, st.value("StereoAgent/ActiveChatEngine", 0).toInt(), 2);
    }
    return HermesAgentBridge::isChatHermesModeEnabled() ? EngineHermes : EngineStandardAi;
}

void AntigravityBridge::setActiveChatEngine(int engine) {
    const int e = qBound(0, engine, 2);
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("StereoAgent/ActiveChatEngine", e);
    st.setValue("Hermes/ChatModeEnabled", e == EngineHermes);
    st.sync();
}

AntigravityStatus AntigravityBridge::detect() {
    AntigravityStatus st;
    static QString s_cachedAgy;
    if (!s_cachedAgy.isEmpty() && QFileInfo::exists(s_cachedAgy)) {
        st.installed = true;
        st.executablePath = s_cachedAgy;
        st.summaryRu = "● Antigravity CLI найден (agy.exe)";
        return st;
    }

    const QString localApp = qEnvironmentVariable("LOCALAPPDATA");
    const QString profile = qEnvironmentVariable("USERPROFILE");
    const QStringList candidates = {
        localApp + "\\agy\\bin\\agy.exe",
        localApp + "\\Programs\\agy\\agy.exe",
        profile + "\\.local\\bin\\agy.exe"
    };
    for (const QString& c : candidates) {
        if (!c.isEmpty() && QFileInfo::exists(c)) {
            st.installed = true;
            st.executablePath = QDir::toNativeSeparators(c);
            s_cachedAgy = st.executablePath;
            st.summaryRu = "● Antigravity CLI найден (" + QFileInfo(c).fileName() + ")";
            return st;
        }
    }

    const QString inPath = QStandardPaths::findExecutable("agy");
    if (!inPath.isEmpty()) {
        st.installed = true;
        st.executablePath = QDir::toNativeSeparators(inPath);
        s_cachedAgy = st.executablePath;
        st.summaryRu = "● Antigravity CLI найден (PATH)";
        return st;
    }

    st.summaryRu = "○ Antigravity CLI (agy.exe) не найден — при выборе сработает автооткат на API";
    return st;
}

QString AntigravityBridge::selectedModel() {
    QSettings st("StereoTipLab", "StereoTweaker");
    return st.value("Antigravity/Model", "").toString().trimmed();
}

void AntigravityBridge::setSelectedModel(const QString& model) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("Antigravity/Model", model.trimmed());
    st.sync();
}

QString AntigravityBridge::effortLevel() {
    QSettings st("StereoTipLab", "StereoTweaker");
    const QString v = st.value("Antigravity/Effort", "medium").toString().trimmed().toLower();
    if (v == "low" || v == "medium" || v == "high") return v;
    return "medium";
}

void AntigravityBridge::setEffortLevel(const QString& effort) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("Antigravity/Effort", effort.trimmed().toLower());
    st.sync();
}

bool AntigravityBridge::sandboxMode() {
    QSettings st("StereoTipLab", "StereoTweaker");
    return st.value("Antigravity/Sandbox", false).toBool();
}

void AntigravityBridge::setSandboxMode(bool on) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("Antigravity/Sandbox", on);
    st.sync();
}

bool AntigravityBridge::testConnection(QString* detailsOut) {
    const AntigravityStatus st = detect();
    if (!st.installed) {
        if (detailsOut) *detailsOut = "Antigravity CLI (agy.exe) не найден на этом ПК. Установите Antigravity или используйте Обычный ИИ (API).";
        return false;
    }
    QProcess p;
    p.start(st.executablePath, {"--help"});
    if (!p.waitForStarted(4000) || !p.waitForFinished(5000)) {
        if (detailsOut) *detailsOut = "Не удалось запустить " + st.executablePath;
        return false;
    }
    if (detailsOut) {
        *detailsOut = QString("✔ Antigravity готов к работе (%1 • усилие: %2%3)")
            .arg(st.executablePath, effortLevel(),
                 selectedModel().isEmpty() ? "" : (" • модель: " + selectedModel()));
    }
    return true;
}

QString AntigravityBridge::ask(const QString& userPrompt,
                               const QString& windowContext,
                               const QString& chatSessionId,
                               bool* okOut) {
    if (okOut) *okOut = false;
    const AntigravityStatus st = detect();
    if (!st.installed) {
        return QString();
    }

    QString fullPrompt = "Отвечай кратко, по делу и на русском языке.\n";
    if (!windowContext.trimmed().isEmpty()) {
        fullPrompt += "Контекст активного окна Windows: " + windowContext.trimmed() + "\n";
    }
    fullPrompt += "\nЗапрос пользователя: " + userPrompt.trimmed();

    QStringList args;
    args << "--output-format" << "text" << "--effort" << effortLevel();
    const QString mdl = selectedModel();
    if (!mdl.isEmpty()) {
        args << "--model" << mdl;
    }
    if (sandboxMode()) {
        args << "--sandbox";
    }
    Q_UNUSED(chatSessionId);
    // Важно: --print принимает промпт через '=' (--print=...), иначе agy считает следующий флаг промптом
    args << ("--print=" + fullPrompt);

    QProcess p;
    p.setWorkingDirectory(QDir::homePath());
    p.start(st.executablePath, args);
    if (!p.waitForStarted(5000)) {
        AppLogger::log("AntigravityBridge: не удалось запустить agy.exe");
        return QString();
    }
    if (!p.waitForFinished(90000)) {
        p.kill();
        AppLogger::log("AntigravityBridge: превышен таймаут ожидания ответа (90s)");
        return "Antigravity: превышено время ожидания ответа. Попробуйте упростить запрос или снизить уровень размышления.";
    }

    QString out = QString::fromUtf8(p.readAllStandardOutput()).trimmed();
    QString errOut = QString::fromUtf8(p.readAllStandardError()).trimmed();
    out.remove(QRegularExpression("\x1B\\[[0-9;]*[A-Za-z]"));
    errOut.remove(QRegularExpression("\x1B\\[[0-9;]*[A-Za-z]"));
    out = out.trimmed();
    errOut = errOut.trimmed();

    if (p.exitCode() == 0 && !out.isEmpty() && !out.startsWith("Error:", Qt::CaseInsensitive)) {
        if (okOut) *okOut = true;
        return out;
    }
    AppLogger::log("AntigravityBridge [ERR]: code=" + QString::number(p.exitCode()) + " " + (errOut.isEmpty() ? out : errOut).left(240));
    return QString();
}
