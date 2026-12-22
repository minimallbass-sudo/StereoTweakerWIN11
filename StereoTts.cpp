#include "StereoTts.h"
#include "AppLogger.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>

StereoTts& StereoTts::instance() {
    static StereoTts s;
    return s;
}

QString StereoTts::storageDir() {
    const QString d = qEnvironmentVariable("LOCALAPPDATA") + "/StereoTweaker/TTS";
    QDir().mkpath(d);
    return d;
}

QString StereoTts::piperDir() {
    const QString d = storageDir() + "/piper";
    QDir().mkpath(d);
    return d;
}

QString StereoTts::cloneRefWavPath() {
    return QSettings().value("StereoTts/CloneRefWav", storageDir() + "/my_voice_ref.wav").toString();
}

int StereoTts::activeEngine() {
    QSettings st;
    if (!st.contains("StereoTts/Engine")) {
        return isMimvoxInstalled() ? int(EngineVoiceClone) : int(EngineEdgeNeural);
    }
    return qBound(0, st.value("StereoTts/Engine", int(EngineEdgeNeural)).toInt(), 3);
}

void StereoTts::setActiveEngine(int engine) {
    QSettings().setValue("StereoTts/Engine", qBound(0, engine, 3));
}

int StereoTts::sapiPreset() {
    return qBound(0, QSettings().value("StereoTts/SapiPreset", 0).toInt(), 3);
}

void StereoTts::setSapiPreset(int preset) {
    QSettings().setValue("StereoTts/SapiPreset", qBound(0, preset, 3));
}

QString StereoTts::edgeVoice() {
    return QSettings().value("StereoTts/EdgeVoice", "ru-RU-SvetlanaNeural").toString();
}

void StereoTts::setEdgeVoice(const QString& voice) {
    QSettings().setValue("StereoTts/EdgeVoice", voice.trimmed().isEmpty() ? "ru-RU-SvetlanaNeural" : voice.trimmed());
}

QString StereoTts::cloneServerUrl() {
    return QSettings().value("StereoTts/CloneUrl", "http://127.0.0.1:8765/v1/audio/speech").toString();
}

void StereoTts::setCloneServerUrl(const QString& url) {
    QSettings().setValue("StereoTts/CloneUrl", url.trimmed());
}

QString StereoTts::cloneVoiceName() {
    return QSettings().value("StereoTts/CloneVoice", "My voice").toString();
}

void StereoTts::setCloneVoiceName(const QString& name) {
    QSettings().setValue("StereoTts/CloneVoice", name.trimmed().isEmpty() ? "My voice" : name.trimmed());
}

QString StereoTts::mimvoxModel() {
    return QSettings().value("StereoTts/MimvoxModel", "omnivoice").toString();
}

void StereoTts::setMimvoxModel(const QString& model) {
    QSettings().setValue("StereoTts/MimvoxModel", model.trimmed().isEmpty() ? "omnivoice" : model.trimmed());
}

double StereoTts::mimvoxSpeed() {
    return qBound(0.8, QSettings().value("StereoTts/MimvoxSpeed", 1.0).toDouble(), 1.3);
}

void StereoTts::setMimvoxSpeed(double speed) {
    QSettings().setValue("StereoTts/MimvoxSpeed", qBound(0.8, speed, 1.3));
}

double StereoTts::mimvoxExpressiveness() {
    return qBound(0.0, QSettings().value("StereoTts/MimvoxExpr", 0.5).toDouble(), 1.0);
}

void StereoTts::setMimvoxExpressiveness(double expr) {
    QSettings().setValue("StereoTts/MimvoxExpr", qBound(0.0, expr, 1.0));
}

static QStringList runPs(const QString& script, int ms = 8000) {
    QProcess p;
    p.start("powershell.exe", {"-NoProfile", "-NonInteractive", "-Command", script});
    if (!p.waitForFinished(ms)) { p.kill(); return {}; }
    return QString::fromLocal8Bit(p.readAllStandardOutput()).split('\n', Qt::SkipEmptyParts);
}

QStringList StereoTts::voices() {
    QStringList out;
    for (QString l : runPs("Add-Type -AssemblyName System.Speech;"
                           "(New-Object System.Speech.Synthesis.SpeechSynthesizer).GetInstalledVoices()"
                           "|%{$_.VoiceInfo.Name+'|'+$_.VoiceInfo.Culture.Name}"))
        out << l.trimmed();
    return out;
}

bool StereoTts::hasRussianVoice() const {
    for (const QString& v : voices()) if (v.endsWith("|ru-RU")) return true;
    return false;
}

bool StereoTts::isEdgeTtsAvailable() {
    return !QStandardPaths::findExecutable("edge-tts").isEmpty();
}

bool StereoTts::isPiperAvailable() {
    const QString exe = piperDir() + "/piper.exe";
    if (!QFileInfo::exists(exe)) return false;
    QDir d(piperDir());
    return !d.entryList({"*.onnx"}, QDir::Files).isEmpty();
}

StereoTts::MimvoxInfo StereoTts::detectMimvox() {
    MimvoxInfo info;
    QStringList candidateDataDirs;

    // 1. Официальный указатель Mimvox: %LOCALAPPDATA%\mimvox\location.toml
    const QString locPath = qEnvironmentVariable("LOCALAPPDATA") + "/mimvox/location.toml";
    QFile lf(locPath);
    if (lf.open(QIODevice::ReadOnly)) {
        const QString content = QString::fromUtf8(lf.readAll());
        QRegularExpression re("data_dir\\s*=\\s*\"([^\"]+)\"");
        auto m = re.match(content);
        if (m.hasMatch()) {
            QString d = m.captured(1);
            d.replace("\\\\", "\\");
            candidateDataDirs << QDir::cleanPath(d);
        }
    }

    // 2. Резервные стандартные пути
    candidateDataDirs << "D:/Ai/Mimvox/1"
                      << "C:/Ai/Mimvox/1"
                      << qEnvironmentVariable("LOCALAPPDATA") + "/mimvox"
                      << qEnvironmentVariable("LOCALAPPDATA") + "/Programs/mimvox";

    for (const QString& cd : candidateDataDirs) {
        if (cd.isEmpty() || !QDir(cd).exists()) continue;
        const QString parentDir = QFileInfo(cd).absolutePath();
        const QString exe1 = cd + "/mimvox.exe";
        const QString exe2 = parentDir + "/mimvox.exe";
        const QString srv1 = cd + "/mimvox-server.exe";
        const QString srv2 = parentDir + "/mimvox-server.exe";
        if (QFileInfo::exists(exe1) || QFileInfo::exists(srv1)) {
            info.installed = true;
            info.dataDir = cd;
            info.installDir = cd;
            if (QFileInfo::exists(exe1)) info.exePath = exe1;
            if (QFileInfo::exists(srv1)) info.serverExePath = srv1;
            break;
        }
        if (QFileInfo::exists(exe2) || QFileInfo::exists(srv2)) {
            info.installed = true;
            info.dataDir = cd;
            info.installDir = parentDir;
            if (QFileInfo::exists(exe2)) info.exePath = exe2;
            if (QFileInfo::exists(srv2)) info.serverExePath = srv2;
            break;
        }
    }

    if (info.installed) {
        const QString tok = info.dataDir + "/api/token";
        if (QFileInfo::exists(tok)) info.tokenPath = tok;

        const QDir vDir(info.dataDir + "/voices");
        if (vDir.exists()) {
            for (const QString& name : vDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
                info.voices << name;
            }
        }
        QFile sf(info.dataDir + "/settings.json");
        if (sf.open(QIODevice::ReadOnly)) {
            const auto doc = QJsonDocument::fromJson(sf.readAll());
            if (doc.isObject()) {
                info.activeVoice = doc.object().value("active_voice").toString();
            }
        }
        if (info.activeVoice.isEmpty() && !info.voices.isEmpty()) {
            info.activeVoice = info.voices.first();
        }
    }
    return info;
}

bool StereoTts::isMimvoxInstalled() {
    return detectMimvox().installed;
}

bool StereoTts::isMimvoxGuiRunning() {
    QProcess p;
    p.start("tasklist.exe", {"/FI", "IMAGENAME eq mimvox.exe", "/NH"});
    if (!p.waitForFinished(2000)) { p.kill(); return false; }
    return QString::fromLocal8Bit(p.readAllStandardOutput()).contains("mimvox.exe", Qt::CaseInsensitive);
}

void StereoTts::stopMimvoxServer() {
    QProcess p;
    p.start("taskkill.exe", {"/IM", "mimvox-server.exe", "/F"});
    p.waitForFinished(2500);
}

bool StereoTts::startMimvoxServerIfNeeded() {
    const MimvoxInfo info = detectMimvox();
    if (!info.installed || info.serverExePath.isEmpty()) return false;
    // Никогда не запускаем headless mimvox-server, пока открыт GUI mimvox.exe (общий engine.lock!)
    if (isMimvoxGuiRunning()) return true;
    QProcess chk;
    chk.start("curl.exe", {"-s", "--max-time", "1", "http://127.0.0.1:8765/v1/audio/voices"});
    if (chk.waitForFinished(1800) && chk.exitCode() == 0) return true;
    return QProcess::startDetached(info.serverExePath, {}, info.installDir);
}

void StereoTts::prewarmMimvox() {
    if (activeEngine() != EngineVoiceClone) return;
    if (!QSettings().value("StereoTts/Enabled", true).toBool()) return;
    const MimvoxInfo info = detectMimvox();
    if (!info.installed || isMimvoxGuiRunning()) return;
    startMimvoxServerIfNeeded();
}

void StereoTts::stop() {
    if (m_proc) { m_proc->disconnect(); m_proc->kill(); m_proc->deleteLater(); m_proc = nullptr; }
}

void StereoTts::speak(const QString& text) {
    stop();
    const QString clean = text.trimmed();
    if (clean.isEmpty()) return;

    const int eng = activeEngine();
    if (eng == EngineEdgeNeural && isEdgeTtsAvailable()) {
        speakEdgeNeural(clean);
        return;
    }
    if (eng == EnginePiper && isPiperAvailable()) {
        speakPiper(clean);
        return;
    }
    if (eng == EngineVoiceClone && !cloneServerUrl().isEmpty()) {
        speakVoiceClone(clean);
        return;
    }
    speakSapi(clean);
}

void StereoTts::speakSapi(const QString& text) {
    QString t = text;
    t.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;").replace("'", "''");
    const int rate = QSettings().value("StereoTts/Rate", 0).toInt();
    const int preset = sapiPreset();

    QString voicePick =
        "$ru=$s.GetInstalledVoices()|?{$_.VoiceInfo.Culture.Name -eq 'ru-RU'};"
        "if($ru){$s.SelectVoice(($ru|select -First 1).VoiceInfo.Name)};";
    if (preset == 1) {
        // Стандартный мужской (Pavel / Male)
        voicePick =
            "$ru=$s.GetInstalledVoices()|?{$_.VoiceInfo.Culture.Name -eq 'ru-RU'};"
            "$m=$ru|?{$_.VoiceInfo.Gender -eq 'Male' -or $_.VoiceInfo.Name -match 'Pavel'}|select -First 1;"
            "if($m){$s.SelectVoice($m.VoiceInfo.Name)}elseif($ru){$s.SelectVoice(($ru|select -First 1).VoiceInfo.Name)};";
    }

    QString speakCmd;
    if (preset == 2) {
        // Робот-Дроид: низкий металлический тембр через SSML
        const QString ssml = QString("<speak version='1.0' xml:lang='ru-RU'><prosody pitch='-22%' rate='-10%'>%1</prosody></speak>").arg(t);
        speakCmd = QString("$s.SpeakSsml('%1')").arg(ssml);
    } else if (preset == 3) {
        // Кибер-Ассистент: высокий быстрый синтетический тон через SSML
        const QString ssml = QString("<speak version='1.0' xml:lang='ru-RU'><prosody pitch='+18%' rate='+15%'>%1</prosody></speak>").arg(t);
        speakCmd = QString("$s.SpeakSsml('%1')").arg(ssml);
    } else {
        speakCmd = QString("$s.Speak('%1')").arg(t);
    }

    const QString script = QString(
        "Add-Type -AssemblyName System.Speech;"
        "$s=New-Object System.Speech.Synthesis.SpeechSynthesizer;"
        "%1"
        "$s.Rate=%2;%3").arg(voicePick).arg(rate).arg(speakCmd);
    m_proc = new QProcess(this);
    connect(m_proc, &QProcess::finished, m_proc, &QObject::deleteLater);
    connect(m_proc, &QProcess::finished, this, [this]{ m_proc = nullptr; });
    m_proc->setProgram("powershell.exe");
    m_proc->setArguments({"-NoProfile", "-NonInteractive", "-WindowStyle", "Hidden", "-Command", script});
    m_proc->start();
}

void StereoTts::speakEdgeNeural(const QString& text) {
    const QString mp3 = storageDir() + "/edge_last.mp3";
    QString t = text;
    t.replace("\"", "'");
    const QString voice = edgeVoice();
    const int rate = qBound(-5, QSettings().value("StereoTts/Rate", 0).toInt(), 5);
    const QString rateArg = QString("%1%2%").arg(rate >= 0 ? "+" : "").arg(rate * 8);

    // Генерируем MP3 через бесплатный edge-tts и проигрываем скрытно через WPF MediaPlayer
    const QString ps = QString(
        "& edge-tts --voice '%1' --rate='%2' --text \"%3\" --write-media '%4' 2>$null;"
        "if(Test-Path '%4'){"
        "Add-Type -AssemblyName presentationCore;"
        "$p=New-Object System.Windows.Media.MediaPlayer;"
        "$p.Open([uri]'%4');$p.Play();"
        "Start-Sleep -Milliseconds 350;"
        "while($p.NaturalDuration.HasTimeSpan -and $p.Position -lt $p.NaturalDuration.TimeSpan){Start-Sleep -Milliseconds 120};"
        "$p.Close()}")
        .arg(voice, rateArg, t, QDir::toNativeSeparators(mp3));

    m_proc = new QProcess(this);
    connect(m_proc, &QProcess::finished, this, [this, text](int code) {
        if (m_proc) { m_proc->deleteLater(); m_proc = nullptr; }
        if (code != 0) {
            AppLogger::log("StereoTts EdgeNeural ошибка, откат на SAPI");
            speakSapi(text);
        }
    });
    m_proc->setProgram("powershell.exe");
    m_proc->setArguments({"-NoProfile", "-NonInteractive", "-WindowStyle", "Hidden", "-Command", ps});
    m_proc->start();
}

void StereoTts::speakPiper(const QString& text) {
    QDir d(piperDir());
    const QStringList models = d.entryList({"*.onnx"}, QDir::Files);
    if (models.isEmpty()) { speakSapi(text); return; }
    const QString exe = QDir::toNativeSeparators(piperDir() + "/piper.exe");
    const QString model = QDir::toNativeSeparators(piperDir() + "/" + models.first());
    const QString wav = QDir::toNativeSeparators(storageDir() + "/piper_last.wav");
    QString t = text;
    t.replace("'", "''");
    const QString ps = QString(
        "'%1' | & '%2' --model '%3' --output_file '%4';"
        "if(Test-Path '%4'){(New-Object Media.SoundPlayer '%4').PlaySync()}")
        .arg(t, exe, model, wav);
    m_proc = new QProcess(this);
    connect(m_proc, &QProcess::finished, m_proc, &QObject::deleteLater);
    connect(m_proc, &QProcess::finished, this, [this]{ m_proc = nullptr; });
    m_proc->setProgram("powershell.exe");
    m_proc->setArguments({"-NoProfile", "-NonInteractive", "-WindowStyle", "Hidden", "-Command", ps});
    m_proc->start();
}

void StereoTts::speakVoiceClone(const QString& text) {
    // Официальный локальный OpenAI-совместимый API Mimvox (http://127.0.0.1:8765/v1/audio/speech)
    // - Автоматически поднимает mimvox-server.exe (если не открыто окно mimvox.exe)
    // - Ждёт готовности моделей с повтором на HTTP 503 (загрузка OmniVoice ~10–15 сек на GPU)
    // - Передаёт JSON в UTF-8 через Base64 (без потерь кириллицы, кавычек и переносов строк)
    // - Явно запрашивает response_format='wav' (чтобы Media.SoundPlayer гарантированно воспроизвёл файл)
    const MimvoxInfo mv = detectMimvox();
    const bool guiRunning = isMimvoxGuiRunning();
    const QString wav = QDir::toNativeSeparators(storageDir() + "/mimvox_last.wav");
    const QString url = cloneServerUrl();
    QString voice = cloneVoiceName();
    if ((voice.isEmpty() || voice == "My voice") && !mv.activeVoice.isEmpty()) {
        voice = mv.activeVoice;
    }
    const QString model = mimvoxModel();
    const double speed = mimvoxSpeed();
    const double expr = mimvoxExpressiveness();

    QJsonObject payload;
    payload["model"] = model;
    payload["voice"] = voice;
    payload["input"] = text;
    payload["language"] = "ru";
    payload["response_format"] = "wav";
    payload["speed"] = speed;
    payload["exaggeration"] = expr;
    const QString bodyB64 = QString::fromLatin1(QJsonDocument(payload).toJson(QJsonDocument::Compact).toBase64());

    QString tokPath = QDir::toNativeSeparators(mv.tokenPath);
    tokPath.replace("'", "''");
    QString srvExe = QDir::toNativeSeparators(mv.serverExePath);
    srvExe.replace("'", "''");
    QString mvDir = QDir::toNativeSeparators(mv.installDir);
    mvDir.replace("'", "''");
    QString wavEsc = wav;
    wavEsc.replace("'", "''");
    QString urlEsc = url;
    urlEsc.replace("'", "''");

    const QString ps = QString(
        "$ErrorActionPreference='Stop';"
        "$bodyBytes=[Convert]::FromBase64String('%1');"
        "$hdr=@{};"
        "if('%2' -ne '' -and (Test-Path '%2')){"
        "  $tk=(Get-Content -Raw -Path '%2').Trim();"
        "  if($tk){$hdr['Authorization']='Bearer '+$tk}"
        "}"
        "$started=$false;"
        "$ok=$false;"
        "$lastErr='';"
        "for($i=0;$i -lt 32;$i++){"
        "  try {"
        "    Invoke-RestMethod -Uri '%3' -Method Post -Headers $hdr -ContentType 'application/json; charset=utf-8' -Body $bodyBytes -OutFile '%4' -TimeoutSec 40;"
        "    if((Test-Path '%4') -and (Get-Item '%4').Length -gt 200){ $ok=$true; break }"
        "    $lastErr='empty wav';"
        "  } catch {"
        "    $lastErr=$_.Exception.Message;"
        "    $code=0; if($_.Exception.Response){ try{$code=[int]$_.Exception.Response.StatusCode}catch{} }"
        "    if(($code -eq 0) -and (-not $started) -and %5 -and '%6' -ne '' -and (Test-Path '%6')){"
        "      $started=$true;"
        "      Start-Process -FilePath '%6' -WorkingDirectory '%7' -WindowStyle Hidden;"
        "    }"
        "    if($code -ne 503 -and $code -ne 0){ break }"
        "  }"
        "  Start-Sleep -Milliseconds 1500;"
        "}"
        "if($ok){"
        "  (New-Object Media.SoundPlayer '%4').PlaySync();"
        "  exit 0"
        "} else {"
        "  [Console]::Error.WriteLine($lastErr);"
        "  exit 1"
        "}")
        .arg(bodyB64, tokPath, urlEsc, wavEsc,
             (!guiRunning ? "$true" : "$false"), srvExe, mvDir);

    AppLogger::log(QString("StereoTts Mimvox запрос: voice='%1', model='%2', speed=%3, guiRunning=%4")
                       .arg(voice, model).arg(speed, 0, 'f', 2).arg(guiRunning ? "true" : "false"));

    m_proc = new QProcess(this);
    connect(m_proc, &QProcess::finished, this, [this, text, voice, guiRunning](int code) {
        QString err;
        if (m_proc) {
            err = QString::fromLocal8Bit(m_proc->readAllStandardError()).trimmed();
            m_proc->deleteLater();
            m_proc = nullptr;
        }
        if (code != 0) {
            const QString lockHint = guiRunning
                ? " [подсказка: открыто окно mimvox.exe — закройте его или включите API-сервер в настройках Mimvox]"
                : "";
            AppLogger::log("StereoTts Mimvox ошибка (voice=" + voice + ", code " + QString::number(code) + "): " + err + lockHint + " — откат на SAPI");
            speakSapi(text);
        } else {
            AppLogger::log("StereoTts Mimvox: озвучка успешно выполнена (voice=" + voice + ")");
        }
    });
    m_proc->setProgram("powershell.exe");
    m_proc->setArguments({"-NoProfile", "-NonInteractive", "-WindowStyle", "Hidden", "-Command", ps});
    m_proc->start();
}
