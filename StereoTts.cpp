#include "StereoTts.h"
#include "AppLogger.h"
#include <windows.h>
#include <mmsystem.h>
#include <winhttp.h>
#include <objbase.h>
#include <sapi.h>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QTimer>
#include <QTime>
#include <QStandardPaths>
#include <QUrl>
#include <QPointer>
#include <QCoreApplication>
#include <thread>
#include <mutex>
#include <condition_variable>

namespace {

// GUID для COM SAPI5 определяем явно — гарантирует линковку в MinGW64 без зависимости от libuuid
static constexpr CLSID kClsidSpVoice = {
    0x96749377, 0x3391, 0x11D2, {0x9E, 0xE3, 0x00, 0xC0, 0x4F, 0x79, 0x73, 0x96}
};
static constexpr IID kIidISpVoice = {
    0x6C44DF74, 0x72B9, 0x4992, {0xA1, 0xEC, 0xEF, 0x99, 0x6E, 0x04, 0x22, 0xD4}
};
static constexpr CLSID kClsidSpObjectTokenCategory = {
    0xA910187F, 0x0C7A, 0x45AC, {0x92, 0xCC, 0x59, 0xED, 0xAF, 0xB7, 0x7B, 0x53}
};
static constexpr IID kIidISpObjectTokenCategory = {
    0x2D3D3845, 0x39AF, 0x4850, {0xBB, 0xF9, 0x40, 0xB4, 0x97, 0x80, 0x01, 0x1D}
};

// Постоянный фоновый COM-поток SAPI5: инициализируется 1 раз -> отклик < 20 мс, мгновенный stop()
class NativeSapiWorker {
public:
    static NativeSapiWorker& instance() {
        static NativeSapiWorker w;
        return w;
    }

    void speak(const QString& text, const QString& preferredVoice, int preset, int rate) {
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_reqText = text;
            m_reqVoice = preferredVoice;
            m_reqPreset = preset;
            m_reqRate = rate;
            m_hasSpeak = true;
            m_wantStop = false;
            m_speaking.store(true);
        }
        ensureStarted();
        m_cv.notify_one();
    }

    void stop() {
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_hasSpeak = false;
            m_wantStop = true;
            m_speaking.store(false);
        }
        if (m_started) m_cv.notify_one();
    }

    bool isSpeaking() const {
        return m_speaking.load();
    }

private:
    NativeSapiWorker() = default;

    void ensureStarted() {
        std::lock_guard<std::mutex> lk(m_startMtx);
        if (m_started) return;
        m_started = true;
        std::thread([this]() { runLoop(); }).detach();
    }

    static void selectBestSapiToken(ISpVoice* voice, const QString& preferredVoice, int preset) {
        if (!voice) return;
        ISpObjectTokenCategory* cat = nullptr;
        HRESULT hr = CoCreateInstance(kClsidSpObjectTokenCategory, nullptr, CLSCTX_ALL,
                                      kIidISpObjectTokenCategory, reinterpret_cast<void**>(&cat));
        if (FAILED(hr) || !cat) return;
        hr = cat->SetId(L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech\\Voices", FALSE);
        IEnumSpObjectTokens* enumToks = nullptr;
        if (SUCCEEDED(hr) && SUCCEEDED(cat->EnumTokens(nullptr, nullptr, &enumToks)) && enumToks) {
            ISpObjectToken* bestTok = nullptr;
            ISpObjectToken* ruFallback = nullptr;
            ISpObjectToken* tok = nullptr;
            ULONG fetched = 0;
            const QString prefLow = preferredVoice.trimmed().toLower();

            while (enumToks->Next(1, &tok, &fetched) == S_OK && tok) {
                WCHAR* desc = nullptr;
                QString name;
                if (SUCCEEDED(tok->GetStringValue(nullptr, &desc)) && desc) {
                    name = QString::fromWCharArray(desc);
                    CoTaskMemFree(desc);
                }
                const QString low = name.toLower();
                const bool isRu = low.contains("irina") || low.contains("pavel") || low.contains("russian") || low.contains("ru-ru");
                if (isRu && !ruFallback) {
                    ruFallback = tok;
                    ruFallback->AddRef();
                }

                bool matched = false;
                if (!prefLow.isEmpty() && low.contains(prefLow)) {
                    matched = true;
                } else if (prefLow.isEmpty()) {
                    if (preset == 1 && low.contains("pavel")) matched = true;
                    else if (preset != 1 && low.contains("irina")) matched = true;
                }

                if (matched) {
                    if (bestTok) bestTok->Release();
                    bestTok = tok;
                    bestTok->AddRef();
                    tok->Release();
                    break;
                }
                tok->Release();
            }
            if (bestTok) {
                voice->SetVoice(bestTok);
                bestTok->Release();
            } else if (ruFallback) {
                voice->SetVoice(ruFallback);
            }
            if (ruFallback) ruFallback->Release();
            enumToks->Release();
        }
        cat->Release();
    }

    void runLoop() {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        ISpVoice* voice = nullptr;
        HRESULT hr = CoCreateInstance(kClsidSpVoice, nullptr, CLSCTX_ALL,
                                      kIidISpVoice, reinterpret_cast<void**>(&voice));
        if (FAILED(hr) || !voice) {
            CoUninitialize();
            return;
        }

        while (true) {
            QString text, prefVoice;
            int preset = 0, rate = 0;
            bool doSpeak = false, doStop = false;
            {
                std::unique_lock<std::mutex> lk(m_mtx);
                m_cv.wait(lk, [this]() { return m_hasSpeak || m_wantStop; });
                doStop = m_wantStop;
                doSpeak = m_hasSpeak;
                if (doSpeak) {
                    text = m_reqText;
                    prefVoice = m_reqVoice;
                    preset = m_reqPreset;
                    rate = m_reqRate;
                    m_hasSpeak = false;
                }
                m_wantStop = false;
            }
            if (doStop) {
                voice->Speak(nullptr, SPF_PURGEBEFORESPEAK, nullptr);
            }
            if (doSpeak && !text.isEmpty()) {
                selectBestSapiToken(voice, prefVoice, preset);
                voice->SetRate(qBound(-10, rate, 10));
                voice->SetVolume(100);

                QString esc = text;
                esc.replace('&', "&amp;").replace('<', "&lt;").replace('>', "&gt;");
                std::wstring payload;
                DWORD flags = SPF_ASYNC | SPF_PURGEBEFORESPEAK;
                if (preset == 2) {
                    // Робот-Дроид: низкий металлический тон
                    payload = QString("<pitch absmiddle='-7'><rate absspeed='-1'>%1</rate></pitch>").arg(esc).toStdWString();
                    flags |= SPF_IS_XML;
                } else if (preset == 3) {
                    // Кибер-Ассистент: высокий быстрый синтетический тон
                    payload = QString("<pitch absmiddle='+6'><rate absspeed='+2'>%1</rate></pitch>").arg(esc).toStdWString();
                    flags |= SPF_IS_XML;
                } else {
                    payload = text.toStdWString();
                }
                voice->Speak(payload.c_str(), flags, nullptr);
                // Отслеживаем завершение речи, не блокируя stop()/новый speak()
                while (true) {
                    if (voice->WaitUntilDone(90) == S_OK) {
                        std::lock_guard<std::mutex> lk(m_mtx);
                        if (!m_hasSpeak) m_speaking.store(false);
                        break;
                    }
                    bool interrupt = false;
                    {
                        std::lock_guard<std::mutex> lk(m_mtx);
                        interrupt = m_wantStop || m_hasSpeak;
                    }
                    if (interrupt) {
                        voice->Speak(nullptr, SPF_PURGEBEFORESPEAK, nullptr);
                        std::lock_guard<std::mutex> lk(m_mtx);
                        if (!m_hasSpeak) m_speaking.store(false);
                        break;
                    }
                }
            }
        }
    }

    std::mutex m_startMtx;
    std::mutex m_mtx;
    std::condition_variable m_cv;
    bool m_started = false;
    bool m_hasSpeak = false;
    bool m_wantStop = false;
    std::atomic_bool m_speaking{false};
    QString m_reqText;
    QString m_reqVoice;
    int m_reqPreset = 0;
    int m_reqRate = 0;
};

static bool httpPostBinaryWinHttp(const QString& urlStr, const QByteArray& body, const QString& bearerToken,
                                  QByteArray& outData, int& httpStatusOut, int timeoutMs = 12000) {
    outData.clear();
    httpStatusOut = 0;
    const QUrl u(urlStr);
    if (!u.isValid() || u.host().isEmpty()) return false;

    const std::wstring host = u.host().toStdWString();
    QString pathQ = u.path();
    if (pathQ.isEmpty()) pathQ = "/";
    if (u.hasQuery()) pathQ += "?" + u.query();
    const std::wstring path = pathQ.toStdWString();
    const INTERNET_PORT port = static_cast<INTERNET_PORT>(u.port(u.scheme() == "https" ? 443 : 80));

    HINTERNET hSession = WinHttpOpen(L"StereoTweakerTTS/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;
    WinHttpSetTimeouts(hSession, 1500, 1500, 4000, timeoutMs);

    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), port, 0);
    if (!hConnect) { WinHttpCloseHandle(hSession); return false; }

    DWORD reqFlags = (u.scheme() == "https") ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"POST", path.c_str(), nullptr,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, reqFlags);
    if (!hRequest) { WinHttpCloseHandle(hConnect); WinHttpCloseHandle(hSession); return false; }

    std::wstring headers = L"Content-Type: application/json; charset=utf-8\r\n";
    if (!bearerToken.trimmed().isEmpty()) {
        headers += L"Authorization: Bearer " + bearerToken.trimmed().toStdWString() + L"\r\n";
    }

    BOOL sent = WinHttpSendRequest(hRequest, headers.c_str(), static_cast<DWORD>(headers.size()),
                                   const_cast<char*>(body.constData()), static_cast<DWORD>(body.size()),
                                   static_cast<DWORD>(body.size()), 0);
    bool ok = false;
    if (sent && WinHttpReceiveResponse(hRequest, nullptr)) {
        DWORD statusCode = 0, statusSize = sizeof(statusCode);
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
        httpStatusOut = static_cast<int>(statusCode);
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
            QByteArray chunk(static_cast<int>(avail), '\0');
            DWORD readBytes = 0;
            if (WinHttpReadData(hRequest, chunk.data(), avail, &readBytes) && readBytes > 0) {
                outData.append(chunk.constData(), static_cast<int>(readBytes));
            } else {
                break;
            }
        }
        ok = (statusCode >= 200 && statusCode < 300 && outData.size() > 200);
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
}

static bool quickCheckMimvoxAlive() {
    HINTERNET hSession = WinHttpOpen(L"StereoTweakerTTS/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;
    WinHttpSetTimeouts(hSession, 500, 500, 500, 700);
    HINTERNET hConnect = WinHttpConnect(hSession, L"127.0.0.1", 8765, 0);
    bool alive = false;
    if (hConnect) {
        HINTERNET hReq = WinHttpOpenRequest(hConnect, L"GET", L"/v1/audio/voices", nullptr,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
        if (hReq) {
            if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) &&
                WinHttpReceiveResponse(hReq, nullptr)) {
                alive = true;
            }
            WinHttpCloseHandle(hReq);
        }
        WinHttpCloseHandle(hConnect);
    }
    WinHttpCloseHandle(hSession);
    return alive;
}

} // namespace

StereoTts::StereoTts(QObject* parent) : QObject(parent) {
    m_pollTimer = new QTimer(this);
    m_pollTimer->setInterval(140);
    connect(m_pollTimer, &QTimer::timeout, this, &StereoTts::pollPlaybackStatus);
}

void StereoTts::setSpeakingState(bool speaking) {
    const bool prev = m_speaking.exchange(speaking);
    if (prev != speaking) {
        QMetaObject::invokeMethod(this, [this, speaking]() {
            emit speakingChanged(speaking);
        }, Qt::QueuedConnection);
    }
    if (speaking) {
        QMetaObject::invokeMethod(this, [this]() {
            if (m_pollTimer && !m_pollTimer->isActive()) m_pollTimer->start();
        }, Qt::QueuedConnection);
    } else {
        QMetaObject::invokeMethod(this, [this]() {
            if (m_pollTimer && m_pollTimer->isActive()) m_pollTimer->stop();
        }, Qt::QueuedConnection);
    }
}

void StereoTts::pollPlaybackStatus() {
    if (!m_speaking.load()) {
        if (m_pollTimer) m_pollTimer->stop();
        return;
    }
    if (m_playbackMode == PlaybackSapi) {
        if (!NativeSapiWorker::instance().isSpeaking()) {
            m_playbackMode = PlaybackNone;
            setSpeakingState(false);
        }
    } else if (m_playbackMode == PlaybackMciMp3) {
        wchar_t modeBuf[64] = {};
        if (mciSendStringW(L"status stereotts_mp3 mode", modeBuf, 64, nullptr) != 0 ||
            _wcsicmp(modeBuf, L"playing") != 0) {
            mciSendStringW(L"close stereotts_mp3", nullptr, 0, nullptr);
            m_playbackMode = PlaybackNone;
            setSpeakingState(false);
        }
    } else if (m_playbackMode == PlaybackMciWav) {
        wchar_t modeBuf[64] = {};
        if (mciSendStringW(L"status stereotts_wav mode", modeBuf, 64, nullptr) != 0 ||
            _wcsicmp(modeBuf, L"playing") != 0) {
            mciSendStringW(L"close stereotts_wav", nullptr, 0, nullptr);
            m_playbackMode = PlaybackNone;
            setSpeakingState(false);
        }
    }
}

void StereoTts::playWavTracked(const QString& wavPath) {
    mciSendStringW(L"close stereotts_wav", nullptr, 0, nullptr);
    const std::wstring openCmd = L"open \"" + wavPath.toStdWString() + L"\" type waveaudio alias stereotts_wav";
    if (mciSendStringW(openCmd.c_str(), nullptr, 0, nullptr) == 0 &&
        mciSendStringW(L"play stereotts_wav", nullptr, 0, nullptr) == 0) {
        m_playbackMode = PlaybackMciWav;
        setSpeakingState(true);
    } else {
        const std::wstring w = wavPath.toStdWString();
        PlaySoundW(w.c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
        m_playbackMode = PlaybackNone;
        setSpeakingState(false);
    }
}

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
        // По умолчанию используем мгновенный нативный SAPI5 (отклик <30 мс), если Mimvox не выбран явно
        return int(EngineSapi);
    }
    return qBound(0, st.value("StereoTts/Engine", int(EngineSapi)).toInt(), 3);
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

QString StereoTts::sapiVoiceName() {
    return QSettings().value("StereoTts/SapiVoiceName", "").toString();
}

void StereoTts::setSapiVoiceName(const QString& voiceName) {
    QSettings().setValue("StereoTts/SapiVoiceName", voiceName.trimmed());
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

// Мгновенное чтение системных голосов SAPI5 напрямую из реестра Windows (без PowerShell!)
QStringList StereoTts::voices() {
    QStringList out;
    HKEY hRoot = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Speech\\Voices\\Tokens", 0, KEY_READ, &hRoot) == ERROR_SUCCESS) {
        wchar_t subName[256]{};
        DWORD idx = 0;
        while (true) {
            DWORD len = 255;
            if (RegEnumKeyExW(hRoot, idx++, subName, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            HKEY hSub = nullptr;
            if (RegOpenKeyExW(hRoot, subName, 0, KEY_READ, &hSub) == ERROR_SUCCESS) {
                wchar_t val[256]{};
                DWORD valSz = sizeof(val);
                if (RegQueryValueExW(hSub, nullptr, nullptr, nullptr, reinterpret_cast<LPBYTE>(val), &valSz) == ERROR_SUCCESS) {
                    const QString name = QString::fromWCharArray(val).trimmed();
                    if (!name.isEmpty()) {
                        const bool isRu = name.contains("Irina", Qt::CaseInsensitive) ||
                                          name.contains("Pavel", Qt::CaseInsensitive) ||
                                          name.contains("Russian", Qt::CaseInsensitive);
                        out << (name + (isRu ? "|ru-RU" : "|en-US"));
                    }
                }
                RegCloseKey(hSub);
            }
        }
        RegCloseKey(hRoot);
    }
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

QVector<StereoTts::UnifiedVoice> StereoTts::allUnifiedVoices() {
    QVector<UnifiedVoice> list;

    // 1. Встроенные системные голоса Windows (SAPI5 — мгновенный отклик <30 мс)
    const QStringList sysVoices = voices();
    bool addedAnySys = false;
    for (const QString& raw : sysVoices) {
        const QString name = raw.section('|', 0, 0).trimmed();
        const QString lang = raw.section('|', 1, 1).trimmed();
        if (name.isEmpty()) continue;
        QString nice = name;
        nice.replace("Microsoft ", "");
        nice.replace(" Desktop", "");
        list.append({"sapi:" + name,
                     QString("⚡ %1 — встроенный Windows (%2, мгновенный)").arg(nice, lang.isEmpty() ? "SAPI" : lang),
                     EngineSapi, name});
        addedAnySys = true;
    }
    if (!addedAnySys) {
        list.append({"sapi_preset:0", "⚡ Ирина — встроенный женский (Windows, мгновенный)", EngineSapi, "0"});
        list.append({"sapi_preset:1", "⚡ Павел — встроенный мужской (Windows, мгновенный)", EngineSapi, "1"});
    }
    list.append({"sapi_preset:2", "🤖 Робот-Дроид — встроенный пресет (мгновенный)", EngineSapi, "2"});
    list.append({"sapi_preset:3", "💠 Кибер-Ассистент — встроенный пресет (мгновенный)", EngineSapi, "3"});

    // 2. Облачные нейросетевые Edge Neural голоса
    const QString edgeNote = isEdgeTtsAvailable() ? "Edge Neural" : "Edge Neural — нужен edge-tts";
    list.append({"edge:ru-RU-SvetlanaNeural", "☁ Светлана — живой женский (" + edgeNote + ")", EngineEdgeNeural, "ru-RU-SvetlanaNeural"});
    list.append({"edge:ru-RU-DmitryNeural",   "☁ Дмитрий — живой мужской (" + edgeNote + ")", EngineEdgeNeural, "ru-RU-DmitryNeural"});

    // 3. Добавленные / записанные голоса Mimvox (клон голоса)
    const MimvoxInfo mv = detectMimvox();
    QStringList mvVoices = mv.voices;
    const QString savedMv = cloneVoiceName().trimmed();
    if (!savedMv.isEmpty() && !mvVoices.contains(savedMv, Qt::CaseInsensitive) && mv.installed) {
        mvVoices.prepend(savedMv);
    }
    for (const QString& v : mvVoices) {
        list.append({"mimvox:" + v, QString("🎙 %1 — свой голос (Mimvox)").arg(v), EngineVoiceClone, v});
    }

    // 4. Установленные офлайн-модели Piper (.onnx)
    QDir pd(piperDir());
    for (const QString& onnx : pd.entryList({"*.onnx"}, QDir::Files, QDir::Name)) {
        const QString base = QFileInfo(onnx).completeBaseName();
        list.append({"piper:" + onnx, QString("🧠 %1 — офлайн нейросеть (Piper)").arg(base), EnginePiper, onnx});
    }

    return list;
}

QString StereoTts::activeUnifiedVoiceId() {
    const int eng = activeEngine();
    if (eng == EngineEdgeNeural) {
        return "edge:" + edgeVoice();
    }
    if (eng == EngineVoiceClone) {
        return "mimvox:" + cloneVoiceName();
    }
    if (eng == EnginePiper) {
        const QString saved = QSettings().value("StereoTts/PiperModel", "").toString();
        if (!saved.isEmpty()) return "piper:" + saved;
        QDir pd(piperDir());
        const QStringList m = pd.entryList({"*.onnx"}, QDir::Files);
        if (!m.isEmpty()) return "piper:" + m.first();
    }
    const int preset = sapiPreset();
    if (preset == 2 || preset == 3) {
        return QString("sapi_preset:%1").arg(preset);
    }
    const QString vn = sapiVoiceName();
    if (!vn.isEmpty()) return "sapi:" + vn;
    const QStringList sysV = voices();
    for (const QString& raw : sysV) {
        if (raw.endsWith("|ru-RU")) return "sapi:" + raw.section('|', 0, 0);
    }
    if (!sysV.isEmpty()) return "sapi:" + sysV.first().section('|', 0, 0);
    return QString("sapi_preset:%1").arg(preset);
}

void StereoTts::setActiveUnifiedVoice(const QString& unifiedId) {
    if (unifiedId.startsWith("sapi:")) {
        setSapiVoiceName(unifiedId.mid(5));
        setSapiPreset(0);
        setActiveEngine(EngineSapi);
    } else if (unifiedId.startsWith("sapi_preset:")) {
        setSapiVoiceName("");
        setSapiPreset(unifiedId.mid(12).toInt());
        setActiveEngine(EngineSapi);
    } else if (unifiedId.startsWith("edge:")) {
        setEdgeVoice(unifiedId.mid(5));
        setActiveEngine(EngineEdgeNeural);
    } else if (unifiedId.startsWith("mimvox:")) {
        setCloneVoiceName(unifiedId.mid(7));
        setActiveEngine(EngineVoiceClone);
    } else if (unifiedId.startsWith("piper:")) {
        QSettings().setValue("StereoTts/PiperModel", unifiedId.mid(6));
        setActiveEngine(EnginePiper);
    }
}

StereoTts::MimvoxInfo StereoTts::detectMimvox() {
    MimvoxInfo info;
    QStringList candidateDataDirs;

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
    if (!p.waitForFinished(1500)) { p.kill(); return false; }
    return QString::fromLocal8Bit(p.readAllStandardOutput()).contains("mimvox.exe", Qt::CaseInsensitive);
}

void StereoTts::stopMimvoxServer() {
    QProcess p;
    p.start("taskkill.exe", {"/IM", "mimvox-server.exe", "/F"});
    p.waitForFinished(2000);
}

bool StereoTts::startMimvoxServerIfNeeded() {
    const MimvoxInfo info = detectMimvox();
    if (!info.installed || info.serverExePath.isEmpty()) return false;
    if (isMimvoxGuiRunning()) return true;
    if (quickCheckMimvoxAlive()) return true;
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
    ++m_speakGen;
    m_playbackMode = PlaybackNone;
    NativeSapiWorker::instance().stop();
    PlaySoundW(nullptr, nullptr, 0);
    mciSendStringW(L"close stereotts_mp3", nullptr, 0, nullptr);
    mciSendStringW(L"close stereotts_wav", nullptr, 0, nullptr);
    if (m_proc) {
        m_proc->disconnect();
        m_proc->kill();
        m_proc->deleteLater();
        m_proc = nullptr;
    }
    setSpeakingState(false);
}

bool StereoTts::isEnabled() {
    QSettings st("StereoTipLab", "StereoTweaker");
    return st.value("StereoAgent/TtsEnabled", QSettings().value("StereoTts/Enabled", true)).toBool();
}

void StereoTts::setEnabled(bool enabled) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("StereoAgent/TtsEnabled", enabled);
    st.sync();
    QSettings().setValue("StereoTts/Enabled", enabled);
    if (!enabled) {
        instance().stop();
    }
}

void StereoTts::speakCurrentTime() {
    const QTime now = QTime::currentTime();
    const int h = now.hour();
    const int m = now.minute();

    auto hourWord = [](int v) -> QString {
        int r100 = v % 100, r10 = v % 10;
        if (r100 >= 11 && r100 <= 14) return "часов";
        if (r10 == 1) return "час";
        if (r10 >= 2 && r10 <= 4) return "часа";
        return "часов";
    };
    auto minWord = [](int v) -> QString {
        int r100 = v % 100, r10 = v % 10;
        if (r100 >= 11 && r100 <= 14) return "минут";
        if (r10 == 1) return "минута";
        if (r10 >= 2 && r10 <= 4) return "минуты";
        return "минут";
    };

    QString phrase;
    if (m == 0) {
        phrase = QString("Сейчас ровно %1 %2.").arg(h).arg(hourWord(h));
    } else {
        phrase = QString("Сейчас %1 %2 %3 %4.").arg(h).arg(hourWord(h)).arg(m).arg(minWord(m));
    }

    stop();
    const int eng = activeEngine();
    if (eng == EngineEdgeNeural && isEdgeTtsAvailable()) {
        speakEdgeNeural(phrase);
    } else if (eng == EnginePiper && isPiperAvailable()) {
        speakPiper(phrase);
    } else if (eng == EngineVoiceClone && !cloneServerUrl().isEmpty()) {
        speakVoiceClone(phrase);
    } else {
        speakSapi(phrase);
    }
}

void StereoTts::speak(const QString& text) {
    stop();
    if (!isEnabled()) return;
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
    const int rate = QSettings().value("StereoTts/Rate", 0).toInt();
    const int preset = sapiPreset();
    const QString voiceName = sapiVoiceName();
    m_playbackMode = PlaybackSapi;
    NativeSapiWorker::instance().speak(text, voiceName, preset, rate);
    setSpeakingState(true);
}

void StereoTts::speakEdgeNeural(const QString& text) {
    const QString mp3 = QDir::toNativeSeparators(storageDir() + "/edge_last.mp3");
    const QString voice = edgeVoice();
    const int rate = qBound(-5, QSettings().value("StereoTts/Rate", 0).toInt(), 5);
    const QString rateArg = QString("%1%2%").arg(rate >= 0 ? "+" : "").arg(rate * 8);
    const uint64_t gen = m_speakGen.load();

    // Прямой запуск edge-tts.exe без PowerShell + быстрый таймаут 3.5 сек на случай медленной сети
    m_proc = new QProcess(this);
    connect(m_proc, &QProcess::finished, this, [this, text, mp3, gen](int code) {
        if (m_proc) { m_proc->deleteLater(); m_proc = nullptr; }
        if (m_speakGen.load() != gen) return;
        if (code == 0 && QFileInfo::exists(mp3) && QFileInfo(mp3).size() > 200) {
            mciSendStringW(L"close stereotts_mp3", nullptr, 0, nullptr);
            const std::wstring openCmd = L"open \"" + mp3.toStdWString() + L"\" type mpegvideo alias stereotts_mp3";
            if (mciSendStringW(openCmd.c_str(), nullptr, 0, nullptr) == 0) {
                mciSendStringW(L"play stereotts_mp3", nullptr, 0, nullptr);
                m_playbackMode = PlaybackMciMp3;
                setSpeakingState(true);
                return;
            }
        }
        AppLogger::log("StereoTts EdgeNeural ошибка, мгновенный откат на SAPI5");
        speakSapi(text);
    });
    m_proc->setProgram(QStandardPaths::findExecutable("edge-tts"));
    m_proc->setArguments({"--voice", voice, "--rate=" + rateArg, "--text", text, "--write-media", mp3});
    m_proc->start();
    QTimer::singleShot(3500, this, [this, text, gen]() {
        if (m_speakGen.load() != gen || !m_proc) return;
        if (m_proc->state() != QProcess::NotRunning) {
            m_proc->disconnect();
            m_proc->kill();
            m_proc->deleteLater();
            m_proc = nullptr;
            AppLogger::log("StereoTts EdgeNeural >3.5s, мгновенный откат на SAPI5");
            speakSapi(text);
        }
    });
}

void StereoTts::speakPiper(const QString& text) {
    QDir d(piperDir());
    const QStringList models = d.entryList({"*.onnx"}, QDir::Files);
    if (models.isEmpty()) { speakSapi(text); return; }
    QString picked = QSettings().value("StereoTts/PiperModel", "").toString();
    if (picked.isEmpty() || !models.contains(picked)) picked = models.first();

    const QString exe = QDir::toNativeSeparators(piperDir() + "/piper.exe");
    const QString model = QDir::toNativeSeparators(piperDir() + "/" + picked);
    const QString wav = QDir::toNativeSeparators(storageDir() + "/piper_last.wav");
    const uint64_t gen = m_speakGen.load();

    m_proc = new QProcess(this);
    connect(m_proc, &QProcess::finished, this, [this, text, wav, gen](int code) {
        if (m_proc) { m_proc->deleteLater(); m_proc = nullptr; }
        if (m_speakGen.load() != gen) return;
        if (code == 0 && QFileInfo::exists(wav) && QFileInfo(wav).size() > 200) {
            playWavTracked(wav);
        } else {
            speakSapi(text);
        }
    });
    m_proc->setProgram(exe);
    m_proc->setArguments({"--model", model, "--output_file", wav});
    m_proc->start();
    m_proc->write(text.toUtf8());
    m_proc->closeWriteChannel();
}

void StereoTts::speakVoiceClone(const QString& text) {
    // Полностью асинхронный быстрый запрос в Mimvox (без блокировок UI-потока и долгих циклов ожидания)
    const QString wav = QDir::toNativeSeparators(storageDir() + "/mimvox_last.wav");
    const QString url = cloneServerUrl();
    const QString savedVoice = cloneVoiceName();
    const QString model = mimvoxModel();
    const double speed = mimvoxSpeed();
    const double expr = mimvoxExpressiveness();
    const uint64_t gen = m_speakGen.load();

    QPointer<StereoTts> selfPtr = this;
    std::thread([selfPtr, text, url, savedVoice, model, speed, expr, wav, gen]() {
        const MimvoxInfo mv = detectMimvox();
        QString voice = savedVoice;
        if ((voice.isEmpty() || voice == "My voice") && !mv.activeVoice.isEmpty()) {
            voice = mv.activeVoice;
        }

        QString bearer;
        if (!mv.tokenPath.isEmpty() && QFileInfo::exists(mv.tokenPath)) {
            QFile tf(mv.tokenPath);
            if (tf.open(QIODevice::ReadOnly)) bearer = QString::fromUtf8(tf.readAll()).trimmed();
        }

        QJsonObject payload;
        payload["model"] = model;
        payload["voice"] = voice;
        payload["input"] = text;
        payload["language"] = "ru";
        payload["response_format"] = "wav";
        payload["speed"] = speed;
        payload["exaggeration"] = expr;
        const QByteArray body = QJsonDocument(payload).toJson(QJsonDocument::Compact);

        QByteArray audioData;
        int status = 0;
        bool ok = httpPostBinaryWinHttp(url, body, bearer, audioData, status, 4500);

        // Если сервер ещё спит — запускаем его в фоне для следующего раза, а текущую фразу сразу озвучиваем через SAPI5 без задержки
        if (!ok && status == 0 && !mv.serverExePath.isEmpty() && QFileInfo::exists(mv.serverExePath) && !isMimvoxGuiRunning()) {
            QProcess::startDetached(mv.serverExePath, {}, mv.installDir);
        }

        if (!selfPtr || selfPtr->m_speakGen.load() != gen) return;
        if (ok && audioData.size() > 200) {
            QFile outF(wav);
            if (outF.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                outF.write(audioData);
                outF.close();
                QMetaObject::invokeMethod(qApp, [selfPtr, wav, gen]() {
                    if (!selfPtr || selfPtr->m_speakGen.load() != gen) return;
                    selfPtr->playWavTracked(wav);
                }, Qt::QueuedConnection);
                return;
            }
        }

        // Мгновенный откат на нативный SAPI5 (<30 мс)
        QMetaObject::invokeMethod(qApp, [selfPtr, text, status, gen]() {
            if (!selfPtr || selfPtr->m_speakGen.load() != gen) return;
            AppLogger::log(QString("StereoTts Mimvox недоступен (HTTP %1) — мгновенный откат на SAPI5").arg(status));
            selfPtr->speakSapi(text);
        }, Qt::QueuedConnection);
    }).detach();
}
