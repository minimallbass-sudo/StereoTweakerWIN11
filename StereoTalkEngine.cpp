#include "StereoTalkEngine.h"
#include "AiAssistant.h"

#include <windows.h>
#include <mmsystem.h>
#include <winhttp.h>
#include <shellapi.h>

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>
#include <QUuid>
#include <QThread>
#include <QMetaObject>
#include <QtMath>
#include <cmath>
#include <cstring>

namespace {
    constexpr int kSampleRate = 16000;
    constexpr int kChannels = 1;
    constexpr int kBitsPerSample = 16;
    constexpr int kNumBuffers = 6;

    // Простое качественное линейное преобразование в 16 kHz моно PCM16
    void appendResampledTo16kMono(const qint16* src, int totalSamples, int srcRate, int srcCh, QByteArray& dst, float* rmsOut) {
        if (totalSamples <= 0 || srcCh <= 0) {
            if (rmsOut) *rmsOut = 0.0f;
            return;
        }
        const int frames = totalSamples / srcCh;
        double sumSq = 0.0;
        for (int f = 0; f < frames; ++f) {
            double v = 0.0;
            for (int c = 0; c < srcCh; ++c) v += src[f * srcCh + c] / 32768.0;
            v /= srcCh;
            sumSq += v * v;
        }
        if (rmsOut) {
            // Усиление чувствительности для живой шкалы (хорошо видно даже тихую речь)
            *rmsOut = (frames > 0) ? static_cast<float>(qBound(0.0, std::sqrt(sumSq / frames) * 6.0, 1.0)) : 0.0f;
        }

        if (srcRate == kSampleRate && srcCh == 1) {
            dst.append(reinterpret_cast<const char*>(src), frames * 2);
            return;
        }
        const double step = static_cast<double>(srcRate) / static_cast<double>(kSampleRate);
        const int outFrames = static_cast<int>(frames / step);
        if (outFrames <= 0) return;
        const int oldSize = dst.size();
        dst.resize(oldSize + outFrames * 2);
        auto* outPtr = reinterpret_cast<qint16*>(dst.data() + oldSize);
        for (int i = 0; i < outFrames; ++i) {
            const double pos = i * step;
            const int idx0 = qMin(frames - 1, static_cast<int>(pos));
            const int idx1 = qMin(frames - 1, idx0 + 1);
            const double frac = pos - idx0;
            double s0 = 0.0, s1 = 0.0;
            for (int c = 0; c < srcCh; ++c) {
                s0 += src[idx0 * srcCh + c];
                s1 += src[idx1 * srcCh + c];
            }
            s0 /= srcCh;
            s1 /= srcCh;
            const double val = s0 + (s1 - s0) * frac;
            outPtr[i] = static_cast<qint16>(qBound(-32768.0, val, 32767.0));
        }
    }

    QString wordBoundaryRegex(const QString& phrase) {
        return QStringLiteral("(?<![\\p{L}\\p{N}_])") + QRegularExpression::escape(phrase) + QStringLiteral("(?![\\p{L}\\p{N}_])");
    }

    QString cleanupPunctuationAndSpaces(const QString& s) {
        QString out = s;
        // Убираем двойные запятые, пробелы перед знаками препинания и лишние пробелы
        out.replace(QRegularExpression(R"re(\s+([,.;:!?]))re"), "\\1");
        out.replace(QRegularExpression(R"re((,\s*){2,})re"), ", ");
        out.replace(QRegularExpression(R"re(^\s*[,;:\-–—]+\s*)re"), "");
        out.replace(QRegularExpression(R"re(\s{2,})re"), " ");
        out = out.trimmed();
        if (!out.isEmpty()) {
            // Заглавная буква в начале предложения
            out[0] = out[0].toUpper();
        }
        return out;
    }

    QString removeSpeechHesitations(const QString& input) {
        QString out = input;
        const QStringList fillers = {
            "ээээ+", "эээ", "ээ", "э",
            "мммм+", "ммм", "мм", "м",
            "эм+", "ээм+", "аам+", "ам+",
            "ах", "эх", "ох", "ыы+", "ааа+",
            "гм+", "хм+", "кхм", "угу", "ага",
            "uh+", "um+", "erm+", "hmm+"
        };
        for (const QString& f : fillers) {
            QRegularExpression re(wordBoundaryRegex(f) + R"re([,]*\s*)re",
                                  QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
            out.replace(re, " ");
        }
        return cleanupPunctuationAndSpaces(out);
    }

    QString removeFillerWords(const QString& input) {
        QString out = input;
        // Сначала длинные устойчивые связки
        const QStringList phrases = {
            "как бы", "так сказать", "в общем-то", "в общем", "на самом деле",
            "это самое", "в принципе", "как сказать", "типа того", "ну типа",
            "короче говоря", "честно говоря", "по сути", "собственно говоря",
            "you know", "i mean", "kind of", "sort of"
        };
        for (const QString& p : phrases) {
            QRegularExpression re(R"re(\s*,?\s*)re" + wordBoundaryRegex(p) + R"re(\s*,?\s*)re",
                                  QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
            out.replace(re, " ");
        }
        // Одиночные слова-паразиты
        const QStringList singles = {
            "ну", "типа", "короче", "кароче", "собственно", "блин"
        };
        for (const QString& w : singles) {
            QRegularExpression re(R"re(\s*,?\s*)re" + wordBoundaryRegex(w) + R"re(\s*,?\s*)re",
                                  QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
            out.replace(re, " ");
        }
        return cleanupPunctuationAndSpaces(out);
    }

    // Потоковая загрузка через WinHTTP с поддержкой редиректов (GitHub / Hugging Face CDN)
    bool winHttpDownloadFile(const QString& startUrl,
                             const QString& destPath,
                             std::atomic_bool* cancelFlag,
                             const std::function<void(qint64, qint64)>& progressCb,
                             QString* errOut) {
        QString currentUrl = startUrl;
        for (int hop = 0; hop < 8; ++hop) {
            if (cancelFlag && cancelFlag->load()) {
                if (errOut) *errOut = "Загрузка отменена пользователем.";
                return false;
            }
            URL_COMPONENTS uc{};
            uc.dwStructSize = sizeof(uc);
            wchar_t hostBuf[512]{};
            wchar_t pathBuf[2048]{};
            wchar_t extraBuf[4096]{};
            uc.lpszHostName = hostBuf;
            uc.dwHostNameLength = 512;
            uc.lpszUrlPath = pathBuf;
            uc.dwUrlPathLength = 2048;
            uc.lpszExtraInfo = extraBuf;
            uc.dwExtraInfoLength = 4096;

            std::wstring wUrl = currentUrl.toStdWString();
            if (!WinHttpCrackUrl(wUrl.c_str(), static_cast<DWORD>(wUrl.size()), 0, &uc)) {
                if (errOut) *errOut = "Некорректная ссылка: " + currentUrl;
                return false;
            }

            HINTERNET hSession = WinHttpOpen(
                L"StereoTalkDownloader/1.0 (Windows NT 10.0; Win64; x64)",
                WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                WINHTTP_NO_PROXY_NAME,
                WINHTTP_NO_PROXY_BYPASS,
                0);
            if (!hSession) {
                if (errOut) *errOut = "Не удалось инициализировать WinHTTP.";
                return false;
            }
            WinHttpSetTimeouts(hSession, 10000, 15000, 30000, 120000);
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2
            DWORD tls = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
            tls |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#endif
            WinHttpSetOption(hSession, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof(tls));
#endif

            HINTERNET hConnect = WinHttpConnect(hSession, hostBuf, uc.nPort, 0);
            if (!hConnect) {
                WinHttpCloseHandle(hSession);
                if (errOut) *errOut = "Ошибка подключения к серверу.";
                return false;
            }

            std::wstring fullPath = pathBuf;
            if (uc.dwExtraInfoLength > 0) fullPath += extraBuf;
            if (fullPath.empty()) fullPath = L"/";

            DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
            HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", fullPath.c_str(), nullptr,
                                                    WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
            if (!hRequest) {
                WinHttpCloseHandle(hConnect);
                WinHttpCloseHandle(hSession);
                if (errOut) *errOut = "Ошибка создания HTTP-запроса.";
                return false;
            }

            DWORD redirPolicy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
            WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redirPolicy, sizeof(redirPolicy));

            bool sent = WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                           WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
                        && WinHttpReceiveResponse(hRequest, nullptr);
            if (!sent) {
                DWORD gle = GetLastError();
                WinHttpCloseHandle(hRequest);
                WinHttpCloseHandle(hConnect);
                WinHttpCloseHandle(hSession);
                if (errOut) *errOut = QString("Сбой сети при загрузке (код %1).").arg(gle);
                return false;
            }

            DWORD statusCode = 0, sz = sizeof(statusCode);
            WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &sz, WINHTTP_NO_HEADER_INDEX);

            if (statusCode == 301 || statusCode == 302 || statusCode == 303 || statusCode == 307 || statusCode == 308) {
                DWORD locLen = 0;
                WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &locLen, WINHTTP_NO_HEADER_INDEX);
                QString nextUrl;
                if (locLen > 0) {
                    std::wstring locBuf(locLen / sizeof(wchar_t) + 2, L'\0');
                    if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX,
                                            locBuf.data(), &locLen, WINHTTP_NO_HEADER_INDEX)) {
                        nextUrl = QString::fromWCharArray(locBuf.c_str()).trimmed();
                    }
                }
                WinHttpCloseHandle(hRequest);
                WinHttpCloseHandle(hConnect);
                WinHttpCloseHandle(hSession);
                if (nextUrl.isEmpty()) {
                    if (errOut) *errOut = "Сервер вернул пустой редирект.";
                    return false;
                }
                if (nextUrl.startsWith('/')) {
                    currentUrl = QString("%1://%2%3")
                                     .arg(uc.nScheme == INTERNET_SCHEME_HTTPS ? "https" : "http",
                                          QString::fromWCharArray(hostBuf),
                                          nextUrl);
                } else {
                    currentUrl = nextUrl;
                }
                continue;
            }

            if (statusCode < 200 || statusCode >= 300) {
                WinHttpCloseHandle(hRequest);
                WinHttpCloseHandle(hConnect);
                WinHttpCloseHandle(hSession);
                if (errOut) *errOut = QString("Сервер вернул HTTP %1.").arg(statusCode);
                return false;
            }

            qint64 totalBytes = 0;
            wchar_t clBuf[64]{};
            DWORD clLen = sizeof(clBuf);
            if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX,
                                    clBuf, &clLen, WINHTTP_NO_HEADER_INDEX)) {
                totalBytes = QString::fromWCharArray(clBuf).toLongLong();
            }

            const QString partPath = destPath + ".part";
            QDir().mkpath(QFileInfo(destPath).absolutePath());
            QFile out(partPath);
            if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                WinHttpCloseHandle(hRequest);
                WinHttpCloseHandle(hConnect);
                WinHttpCloseHandle(hSession);
                if (errOut) *errOut = "Не удалось создать файл на диске: " + partPath;
                return false;
            }

            qint64 received = 0;
            DWORD avail = 0;
            QByteArray buf;
            bool ok = true;
            while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
                if (cancelFlag && cancelFlag->load()) {
                    ok = false;
                    if (errOut) *errOut = "Загрузка отменена пользователем.";
                    break;
                }
                DWORD chunk = qMin<DWORD>(avail, 128 * 1024);
                if (buf.size() < static_cast<int>(chunk)) buf.resize(static_cast<int>(chunk));
                DWORD readBytes = 0;
                if (!WinHttpReadData(hRequest, buf.data(), chunk, &readBytes) || readBytes == 0) {
                    ok = false;
                    if (errOut) *errOut = "Обрыв соединения во время загрузки.";
                    break;
                }
                out.write(buf.constData(), static_cast<qint64>(readBytes));
                received += static_cast<qint64>(readBytes);
                if (progressCb) progressCb(received, totalBytes);
            }

            out.close();
            WinHttpCloseHandle(hRequest);
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);

            if (!ok) {
                QFile::remove(partPath);
                return false;
            }
            if (QFile::exists(destPath)) QFile::remove(destPath);
            if (!QFile::rename(partPath, destPath)) {
                QFile::remove(partPath);
                if (errOut) *errOut = "Не удалось сохранить загруженный файл.";
                return false;
            }
            return true;
        }
        if (errOut) *errOut = "Слишком много перенаправлений при загрузке.";
        return false;
    }

    QByteArray winHttpGetBytesSimple(const QString& url, int timeoutMs = 12000) {
        URL_COMPONENTS uc{};
        uc.dwStructSize = sizeof(uc);
        wchar_t hostBuf[256]{};
        wchar_t pathBuf[1024]{};
        uc.lpszHostName = hostBuf;
        uc.dwHostNameLength = 256;
        uc.lpszUrlPath = pathBuf;
        uc.dwUrlPathLength = 1024;
        std::wstring wUrl = url.toStdWString();
        if (!WinHttpCrackUrl(wUrl.c_str(), static_cast<DWORD>(wUrl.size()), 0, &uc)) return {};

        HINTERNET hSession = WinHttpOpen(L"StereoTalkDownloader/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                         WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!hSession) return {};
        WinHttpSetTimeouts(hSession, 5000, 5000, timeoutMs, timeoutMs);
        HINTERNET hConnect = WinHttpConnect(hSession, hostBuf, uc.nPort, 0);
        if (!hConnect) { WinHttpCloseHandle(hSession); return {}; }
        DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
        HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", pathBuf, nullptr,
                                                WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
        if (!hRequest) { WinHttpCloseHandle(hConnect); WinHttpCloseHandle(hSession); return {}; }
        DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
        WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

        QByteArray data;
        if (WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
            && WinHttpReceiveResponse(hRequest, nullptr)) {
            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
                if (data.size() > 2 * 1024 * 1024) break;
                QByteArray chunk(static_cast<int>(avail), '\0');
                DWORD readBytes = 0;
                if (WinHttpReadData(hRequest, chunk.data(), avail, &readBytes) && readBytes > 0) {
                    data.append(chunk.constData(), static_cast<int>(readBytes));
                } else break;
            }
        }
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return data;
    }

    QString findFileRecursive(const QString& rootDir, const QString& fileName) {
        QDir dir(rootDir);
        if (!dir.exists()) return {};
        if (QFileInfo::exists(dir.filePath(fileName))) return dir.filePath(fileName);
        const QStringList subDirs = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString& sub : subDirs) {
            QString found = findFileRecursive(dir.filePath(sub), fileName);
            if (!found.isEmpty()) return found;
        }
        return {};
    }

    bool extractArchiveTar(const QString& archivePath, const QString& destDir, QString* errOut) {
        QDir().mkpath(destDir);
        QString tarExe = "C:\\Windows\\System32\\tar.exe";
        if (!QFileInfo::exists(tarExe)) tarExe = "tar";
        QProcess p;
        p.start(tarExe, {"-xf", QDir::toNativeSeparators(archivePath), "-C", QDir::toNativeSeparators(destDir)});
        if (!p.waitForFinished(180000)) {
            p.kill();
            if (errOut) *errOut = "Превышено время распаковки архива (tar).";
            return false;
        }
        if (p.exitCode() != 0) {
            if (errOut) *errOut = "Ошибка распаковки архива: " + QString::fromLocal8Bit(p.readAllStandardError()).trimmed();
            return false;
        }
        return true;
    }

    QString findFfmpegExe() {
        QString inPath = QStandardPaths::findExecutable("ffmpeg");
        if (!inPath.isEmpty()) return inPath;
        const QStringList candidates = {
            QCoreApplication::applicationDirPath() + "/ffmpeg.exe",
            StereoTalkEngine::voiceEngineDirectory() + "/ffmpeg.exe",
            "C:\\ffmpeg\\bin\\ffmpeg.exe"
        };
        for (const QString& c : candidates) {
            if (QFileInfo::exists(c)) return c;
        }
        return {};
    }

    // Парсер вывода sherpa-onnx-offline.exe
    QString parseSherpaOutput(const QString& stdoutText) {
        const QStringList lines = stdoutText.split('\n');
        QString bestText;
        for (const QString& rawLine : lines) {
            QString line = rawLine.trimmed();
            if (line.startsWith('{') && line.endsWith('}')) {
                QJsonParseError err{};
                QJsonDocument doc = QJsonDocument::fromJson(line.toUtf8(), &err);
                if (err.error == QJsonParseError::NoError && doc.isObject()) {
                    QString t = doc.object().value("text").toString().trimmed();
                    if (!t.isEmpty()) bestText = t;
                }
            }
        }
        if (!bestText.isEmpty()) return bestText;

        // Фолбэк: строка после "----"
        bool afterDash = false;
        for (const QString& rawLine : lines) {
            QString line = rawLine.trimmed();
            if (line.startsWith("----")) {
                afterDash = true;
                continue;
            }
            if (afterDash && !line.isEmpty() && !line.startsWith("Elapsed") && !line.startsWith("num threads")) {
                return line;
            }
        }
        return {};
    }

    // Крупный суперсэмплированный логотип для трея (256x256 → набор 16..256 px)
    QIcon buildMultiSizeIcon(const std::function<void(QPainter&, const QRectF&)>& drawFn) {
        QIcon icon;
        const QList<int> sizes = {256, 128, 64, 48, 32, 24, 16};
        for (int sz : sizes) {
            QPixmap pm(sz, sz);
            pm.fill(Qt::transparent);
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
            p.setRenderHint(QPainter::TextAntialiasing, true);
            p.scale(sz / 256.0, sz / 256.0);
            drawFn(p, QRectF(0, 0, 256, 256));
            icon.addPixmap(pm);
        }
        return icon;
    }

    void sendVkCombo(WORD modVk, WORD keyVk) {
        INPUT inputs[4]{};
        inputs[0].type = INPUT_KEYBOARD; inputs[0].ki.wVk = modVk;
        inputs[1].type = INPUT_KEYBOARD; inputs[1].ki.wVk = keyVk;
        inputs[2].type = INPUT_KEYBOARD; inputs[2].ki.wVk = keyVk; inputs[2].ki.dwFlags = KEYEVENTF_KEYUP;
        inputs[3].type = INPUT_KEYBOARD; inputs[3].ki.wVk = modVk; inputs[3].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(4, inputs, sizeof(INPUT));
    }

    void sendUnicodeString(const QString& text) {
        const std::wstring w = text.toStdWString();
        QVector<INPUT> inputs;
        inputs.reserve(static_cast<int>(w.size() * 2));
        for (wchar_t ch : w) {
            INPUT down{}; down.type = INPUT_KEYBOARD; down.ki.wScan = ch; down.ki.dwFlags = KEYEVENTF_UNICODE;
            INPUT up{}; up.type = INPUT_KEYBOARD; up.ki.wScan = ch; up.ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
            inputs.append(down);
            inputs.append(up);
        }
        if (!inputs.isEmpty()) {
            SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT));
        }
    }
}

QString StereoTalkEngine::dataDirectory() {
    QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (base.isEmpty()) base = qEnvironmentVariable("LOCALAPPDATA");
    QString dir = base + "/StereoTweaker/StereoTalk";
    QDir().mkpath(dir);
    return dir;
}

QString StereoTalkEngine::voiceEngineDirectory() {
    QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (base.isEmpty()) base = qEnvironmentVariable("LOCALAPPDATA");
    QString dir = base + "/StereoTweaker/VoiceEngine";
    QDir().mkpath(dir);
    return dir;
}

QString StereoTalkEngine::sherpaExePath() {
    return findFileRecursive(voiceEngineDirectory() + "/sherpa", "sherpa-onnx-offline.exe");
}

bool StereoTalkEngine::isSherpaInstalled() {
    return !sherpaExePath().isEmpty();
}

QVector<StereoTalkMicInfo> StereoTalkEngine::availableMicrophones() {
    QVector<StereoTalkMicInfo> list;
    list.append({-1, "По умолчанию (системный микрофон Windows)"});
    UINT count = waveInGetNumDevs();
    for (UINT i = 0; i < count; ++i) {
        WAVEINCAPSW caps{};
        if (waveInGetDevCapsW(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
            QString name = QString::fromWCharArray(caps.szPname).trimmed();
            if (!name.isEmpty()) list.append({static_cast<int>(i), name});
        }
    }
    return list;
}

QVector<StereoTalkModelInfo> StereoTalkEngine::availableModels() {
    const QString modelsRoot = voiceEngineDirectory() + "/models";
    QVector<StereoTalkModelInfo> list;

    // 1. GigaAM v3 — Русский с пунктуацией (e2e_ctc_int8)
    {
        StereoTalkModelInfo m;
        m.id = "gigaam_v3_e2e_ctc";
        m.title = "GigaAM v3 — Русский с пунктуацией";
        m.shortName = "GigaAM v3";
        m.description = "Лучшее качество для русского языка: автоматически расставляет точки, запятые и заглавные буквы (Сбер, MIT).";
        m.langBadge = "RU + пунктуация";
        m.sizeHint = "~320 МБ (INT8)";
        m.isTransducer = false;
        m.dirName = "gigaam-v3-e2e-ctc";
        m.primaryFile = modelsRoot + "/" + m.dirName + "/gigaam_v3_e2e_ctc_int8.onnx";
        m.tokensFile = modelsRoot + "/" + m.dirName + "/gigaam_v3_e2e_ctc_tokens.txt";
        m.installed = QFileInfo::exists(m.primaryFile) && QFileInfo::exists(m.tokensFile);
        list.append(m);
    }

    // 2. GigaAM v3 CTC — Русский быстрее (ctc_int8)
    {
        StereoTalkModelInfo m;
        m.id = "gigaam_v3_ctc";
        m.title = "GigaAM v3 CTC — Русский (быстрее)";
        m.shortName = "GigaAM v3 CTC";
        m.description = "Ускоренный вариант GigaAM v3 для более слабого CPU и мгновенной вставки коротких фраз.";
        m.langBadge = "RU • Быстрый";
        m.sizeHint = "~319 МБ (INT8)";
        m.isTransducer = false;
        m.dirName = "gigaam-v3-ctc";
        m.primaryFile = modelsRoot + "/" + m.dirName + "/gigaam_v3_ctc_int8.onnx";
        m.tokensFile = modelsRoot + "/" + m.dirName + "/gigaam_v3_ctc_tokens.txt";
        m.installed = QFileInfo::exists(m.primaryFile) && QFileInfo::exists(m.tokensFile);
        list.append(m);
    }

    // 3. Parakeet TDT v3 — 25 европейских языков
    {
        StereoTalkModelInfo m;
        m.id = "parakeet_v3";
        m.title = "Parakeet v3 — 25 европейских языков";
        m.shortName = "Parakeet v3";
        m.description = "Мультиязычная модель NVIDIA NeMo Parakeet TDT 0.6B v3: русский, английский, немецкий, французский, испанский и ещё 20 языков.";
        m.langBadge = "25 языков (EU + RU)";
        m.sizeHint = "~640 МБ (INT8)";
        m.isTransducer = true;
        m.dirName = "parakeet-tdt-0.6b-v3-int8";
        const QString d = modelsRoot + "/" + m.dirName;
        m.primaryFile = findFileRecursive(d, "encoder.int8.onnx");
        m.decoderFile = findFileRecursive(d, "decoder.int8.onnx");
        m.joinerFile = findFileRecursive(d, "joiner.int8.onnx");
        m.tokensFile = findFileRecursive(d, "tokens.txt");
        m.installed = !m.primaryFile.isEmpty() && !m.decoderFile.isEmpty() && !m.joinerFile.isEmpty() && !m.tokensFile.isEmpty();
        list.append(m);
    }

    return list;
}

QIcon StereoTalkEngine::createCrispMicrophoneIcon(bool recording) {
    return buildMultiSizeIcon([recording](QPainter& p, const QRectF&) {
        QRadialGradient bg(128, 128, 120);
        if (recording) {
            bg.setColorAt(0.0, QColor(42, 16, 22, 255));
            bg.setColorAt(1.0, QColor(20, 10, 14, 255));
        } else {
            bg.setColorAt(0.0, QColor(20, 46, 36, 255));
            bg.setColorAt(1.0, QColor(12, 22, 28, 255));
        }
        p.setBrush(bg);
        p.setPen(QPen(recording ? QColor("#FF5F56") : QColor("#24D37F"), 14.0));
        p.drawRoundedRect(QRectF(4, 4, 248, 248), 58, 58);

        // Крупный силуэт микрофона
        QColor fg = recording ? QColor("#FF7A73") : QColor("#2EE68F");
        p.setBrush(fg);
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(QRectF(90, 38, 76, 108), 38, 38);

        // Дужка микрофона
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(fg, 18.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawArc(QRectF(62, 76, 132, 104), 180 * 16, 180 * 16);
        p.drawLine(QPointF(128, 182), QPointF(128, 218));
        p.drawLine(QPointF(84, 218), QPointF(172, 218));

        // Горизонтальная «S»-бесконечность внутри капсулы
        QPainterPath inf;
        inf.moveTo(106, 100);
        inf.cubicTo(116, 82, 128, 100, 128, 100);
        inf.cubicTo(128, 100, 140, 118, 150, 100);
        p.setPen(QPen(QColor(10, 20, 22, 235), 9.0, Qt::SolidLine, Qt::RoundCap));
        p.drawPath(inf);
    });
}

QIcon StereoTalkEngine::createCrispTranslatorIcon() {
    return buildMultiSizeIcon([](QPainter& p, const QRectF&) {
        QRadialGradient bg(128, 128, 120);
        bg.setColorAt(0.0, QColor(24, 42, 72, 255));
        bg.setColorAt(1.0, QColor(14, 24, 42, 255));
        p.setBrush(bg);
        p.setPen(QPen(QColor("#60CDFF"), 14.0));
        p.drawEllipse(QRectF(14, 14, 228, 228));

        p.setPen(QColor("#FFFFFF"));
        QFont f("Segoe UI", 86, QFont::Bold);
        p.setFont(f);
        p.drawText(QRectF(16, 20, 224, 210), Qt::AlignCenter, "AЯ");
    });
}

QIcon StereoTalkEngine::createCrispStartupIcon() {
    return buildMultiSizeIcon([](QPainter& p, const QRectF&) {
        QRadialGradient bg(128, 128, 120);
        bg.setColorAt(0.0, QColor(42, 34, 14, 255));
        bg.setColorAt(1.0, QColor(22, 18, 10, 255));
        p.setBrush(bg);
        p.setPen(QPen(QColor("#FCE100"), 14.0));
        p.drawEllipse(QRectF(14, 14, 228, 228));

        QPainterPath bolt;
        bolt.moveTo(146, 46);
        bolt.lineTo(74, 140);
        bolt.lineTo(124, 140);
        bolt.lineTo(110, 210);
        bolt.lineTo(182, 114);
        bolt.lineTo(132, 114);
        bolt.closeSubpath();
        p.setBrush(QColor("#FCE100"));
        p.setPen(Qt::NoPen);
        p.drawPath(bolt);
    });
}

StereoTalkSettings StereoTalkEngine::loadSettings() {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.beginGroup("StereoTalk");
    StereoTalkSettings s;
    s.hotkey = st.value("Hotkey", s.hotkey).toString();
    s.holdMode = st.value("HoldMode", s.holdMode).toBool();
    s.escCancels = st.value("EscCancels", s.escCancels).toBool();
    s.enableTranslateEn = st.value("EnableTranslateEn", s.enableTranslateEn).toBool();
    s.alwaysTranslateEn = st.value("AlwaysTranslateEn", s.alwaysTranslateEn).toBool();
    s.showInTranslatorPopup = st.value("ShowInTranslatorPopup", s.showInTranslatorPopup).toBool();
    s.micDeviceIndex = st.value("MicDeviceIndex", s.micDeviceIndex).toInt();
    s.activeModelId = st.value("ActiveModelId", s.activeModelId).toString();
    s.removeHesitations = st.value("RemoveHesitations", s.removeHesitations).toBool();
    s.removeParasites = st.value("RemoveParasites", s.removeParasites).toBool();
    s.insertMode = st.value("InsertMode", s.insertMode).toString();
    s.saveHistory = st.value("SaveHistory", s.saveHistory).toBool();
    s.historyRetentionDays = st.value("HistoryRetentionDays", s.historyRetentionDays).toInt();
    s.launchWithWindows = st.value("LaunchWithWindows", s.launchWithWindows).toBool();
    s.startMinimized = st.value("StartMinimized", s.startMinimized).toBool();
    s.minimizeToTrayOnClose = st.value("MinimizeToTrayOnClose", s.minimizeToTrayOnClose).toBool();
    s.playSoundCue = st.value("PlaySoundCue", s.playSoundCue).toBool();
    st.endGroup();
    return s;
}

void StereoTalkEngine::saveSettings(const StereoTalkSettings& s) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.beginGroup("StereoTalk");
    st.setValue("Hotkey", s.hotkey);
    st.setValue("HoldMode", s.holdMode);
    st.setValue("EscCancels", s.escCancels);
    st.setValue("EnableTranslateEn", s.enableTranslateEn);
    st.setValue("AlwaysTranslateEn", s.alwaysTranslateEn);
    st.setValue("ShowInTranslatorPopup", s.showInTranslatorPopup);
    st.setValue("MicDeviceIndex", s.micDeviceIndex);
    st.setValue("ActiveModelId", s.activeModelId);
    st.setValue("RemoveHesitations", s.removeHesitations);
    st.setValue("RemoveParasites", s.removeParasites);
    st.setValue("InsertMode", s.insertMode);
    st.setValue("SaveHistory", s.saveHistory);
    st.setValue("HistoryRetentionDays", s.historyRetentionDays);
    st.setValue("LaunchWithWindows", s.launchWithWindows);
    st.setValue("StartMinimized", s.startMinimized);
    st.setValue("MinimizeToTrayOnClose", s.minimizeToTrayOnClose);
    st.setValue("PlaySoundCue", s.playSoundCue);
    st.endGroup();
    st.sync();
}

void StereoTalkEngine::applyWindowsAutostart(bool enable) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE, &hKey) != ERROR_SUCCESS) {
        return;
    }
    if (enable) {
        QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
        QString val = QString("\"%1\" --minimized").arg(exe);
        std::wstring wVal = val.toStdWString();
        RegSetValueExW(hKey, L"StereoTweaker", 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(wVal.c_str()),
                       static_cast<DWORD>((wVal.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(hKey, L"StereoTweaker");
    }
    RegCloseKey(hKey);
}

StereoTalkEngine::StereoTalkEngine(QObject* parent) : QObject(parent) {
    m_settings = loadSettings();
    loadDataFiles();
    pruneHistory();

    m_pollTimer = new QTimer(this);
    m_pollTimer->setInterval(25);
    connect(m_pollTimer, &QTimer::timeout, this, &StereoTalkEngine::pollHotkeys);
    m_pollTimer->start();
}

StereoTalkEngine::~StereoTalkEngine() {
    m_cancelDownload.store(true);
    closeWaveInput();
}

void StereoTalkEngine::updateSettings(const StereoTalkSettings& s) {
    bool autostartChanged = (s.launchWithWindows != m_settings.launchWithWindows);
    m_settings = s;
    saveSettings(s);
    if (autostartChanged) {
        applyWindowsAutostart(s.launchWithWindows);
    }
    pruneHistory();
    emit settingsChanged(m_settings);
}

QString StereoTalkEngine::activeModelShortName() const {
    const auto models = availableModels();
    for (const auto& m : models) {
        if (m.id == m_settings.activeModelId) return m.shortName;
    }
    return "GigaAM v3";
}

QString StereoTalkEngine::hotkeyDisplayName() const {
    if (m_settings.hotkey == "f9") return "F9";
    if (m_settings.hotkey == "f8") return "F8";
    if (m_settings.hotkey == "rctrl") return "Правый Ctrl";
    if (m_settings.hotkey == "ralt") return "Правый Alt";
    if (m_settings.hotkey == "alt_space") return "Alt + Space";
    if (m_settings.hotkey == "ctrl_shift_d") return "Ctrl + Shift + D";
    if (m_settings.hotkey == "double_alt") return "Двойной Alt";
    if (m_settings.hotkey == "double_ctrl") return "Двойной Ctrl";
    if (m_settings.hotkey == "double_shift") return "Двойной Shift";
    if (m_settings.hotkey == "capslock") return "Caps Lock";
    return "Ctrl + Space";
}

void StereoTalkEngine::setState(State st, const QString& msg) {
    m_state = st;
    emit stateChanged(st, msg);
}

bool StereoTalkEngine::isHotkeyPressed() const {
    const QString k = m_settings.hotkey;
    if (k == "f9") return (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
    if (k == "f8") return (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
    if (k == "rctrl") return (GetAsyncKeyState(VK_RCONTROL) & 0x8000) != 0;
    if (k == "ralt") return (GetAsyncKeyState(VK_RMENU) & 0x8000) != 0;
    if (k == "capslock") return (GetAsyncKeyState(VK_CAPITAL) & 0x8000) != 0;
    if (k == "double_alt") return (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
    if (k == "double_ctrl") return (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    if (k == "double_shift") return (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    if (k == "alt_space") {
        return ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0) && ((GetAsyncKeyState(VK_SPACE) & 0x8000) != 0);
    }
    if (k == "ctrl_shift_d") {
        return ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0)
               && ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0)
               && ((GetAsyncKeyState('D') & 0x8000) != 0);
    }
    return ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0) && ((GetAsyncKeyState(VK_SPACE) & 0x8000) != 0);
}

bool StereoTalkEngine::isEscPressed() const {
    return (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
}

void StereoTalkEngine::pollHotkeys() {
    if (m_state == State::Recording && m_recordClock.isValid()) {
        emit recordingElapsedChanged(m_recordClock.elapsed());
    }

    const bool escDown = isEscPressed();
    if (m_settings.escCancels && m_state == State::Recording && escDown && !m_prevEscDown) {
        m_prevEscDown = escDown;
        cancelRecording();
        return;
    }
    m_prevEscDown = escDown;

    if (m_micTesting) return;

    const bool down = isHotkeyPressed();
    const bool isDoubleTapMode = (m_settings.hotkey == "double_alt" ||
                                  m_settings.hotkey == "double_ctrl" ||
                                  m_settings.hotkey == "double_shift");
    if (isDoubleTapMode) {
        if (!down && m_prevHotkeyDown) {
            const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
            if (m_lastDoubleTapMs > 0 && (nowMs - m_lastDoubleTapMs) <= 380) {
                m_lastDoubleTapMs = 0;
                if (m_state == State::Idle) startRecording(false);
                else if (m_state == State::Recording) stopRecordingAndRecognize();
            } else {
                m_lastDoubleTapMs = nowMs;
            }
        }
        m_prevHotkeyDown = down;
        return;
    }

    if (m_settings.holdMode) {
        if (down && !m_prevHotkeyDown && m_state == State::Idle) {
            startRecording(false);
        } else if (!down && m_prevHotkeyDown && m_state == State::Recording) {
            stopRecordingAndRecognize();
        }
    } else {
        if (down && !m_prevHotkeyDown) {
            if (m_state == State::Idle) startRecording(false);
            else if (m_state == State::Recording) stopRecordingAndRecognize();
        }
    }
    m_prevHotkeyDown = down;
}

bool StereoTalkEngine::openWaveInput(int deviceIndex, QString* errOut) {
    closeWaveInput();

    HANDLE hEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!hEvent) {
        if (errOut) *errOut = "Не удалось создать событие аудиопотока.";
        return false;
    }

    // Пробуем стандартный 16 kHz моно, затем фолбэки 48 kHz / 44.1 kHz / 22.05 kHz (для любых USB/BT микрофонов Win11)
    struct FmtTry { int rate; int ch; };
    const FmtTry tries[] = { {16000, 1}, {48000, 1}, {44100, 1}, {48000, 2}, {44100, 2}, {22050, 1}, {8000, 1} };

    QVector<UINT> devCandidates;
    if (deviceIndex >= 0) devCandidates.append(static_cast<UINT>(deviceIndex));
    devCandidates.append(WAVE_MAPPER);

    HWAVEIN hwi = nullptr;
    MMRESULT lastRes = MMSYSERR_ERROR;
    int chosenRate = 16000;
    int chosenCh = 1;

    for (UINT devId : devCandidates) {
        for (const auto& t : tries) {
            WAVEFORMATEX wf{};
            wf.wFormatTag = WAVE_FORMAT_PCM;
            wf.nChannels = static_cast<WORD>(t.ch);
            wf.nSamplesPerSec = static_cast<DWORD>(t.rate);
            wf.wBitsPerSample = kBitsPerSample;
            wf.nBlockAlign = static_cast<WORD>(wf.nChannels * wf.wBitsPerSample / 8);
            wf.nAvgBytesPerSec = wf.nSamplesPerSec * wf.nBlockAlign;

            lastRes = waveInOpen(&hwi, devId, &wf,
                                 reinterpret_cast<DWORD_PTR>(hEvent),
                                 0, CALLBACK_EVENT);
            if (lastRes == MMSYSERR_NOERROR && hwi) {
                chosenRate = t.rate;
                chosenCh = t.ch;
                break;
            }
            hwi = nullptr;
        }
        if (hwi) break;
    }

    if (!hwi) {
        CloseHandle(hEvent);
        if (errOut) *errOut = QString("Не удалось открыть микрофон (код MM %1). Проверьте доступ к микрофону в Параметрах Windows → Конфиденциальность → Микрофон.").arg(lastRes);
        return false;
    }

    m_waveInHandle = hwi;
    m_waveEventHandle = hEvent;
    m_captureSampleRate = chosenRate;
    m_captureChannels = chosenCh;

    const int blockBytes = (chosenRate * chosenCh * (kBitsPerSample / 8)) / 20; // 50 мс для быстрого отклика
    m_waveBuffers.clear();
    m_waveHeaders.clear();
    m_waveBuffers.resize(kNumBuffers);
    m_waveHeaders.resize(kNumBuffers);

    for (int i = 0; i < kNumBuffers; ++i) {
        m_waveBuffers[i] = QByteArray(blockBytes, '\0');
        auto* hdr = new WAVEHDR();
        std::memset(hdr, 0, sizeof(WAVEHDR));
        hdr->lpData = m_waveBuffers[i].data();
        hdr->dwBufferLength = static_cast<DWORD>(m_waveBuffers[i].size());
        waveInPrepareHeader(hwi, hdr, sizeof(WAVEHDR));
        waveInAddBuffer(hwi, hdr, sizeof(WAVEHDR));
        m_waveHeaders[i] = hdr;
    }

    m_stoppingWave.store(false);
    m_recordingActive.store(true);
    lastRes = waveInStart(hwi);
    if (lastRes != MMSYSERR_NOERROR) {
        closeWaveInput();
        if (errOut) *errOut = QString("Не удалось начать запись (код MM %1).").arg(lastRes);
        return false;
    }

    m_waveThread = QThread::create([this]() { runWaveReaderLoop(); });
    m_waveThread->start();
    return true;
}

void StereoTalkEngine::runWaveReaderLoop() {
    while (m_recordingActive.load() && !m_stoppingWave.load()) {
        if (m_waveEventHandle) {
            WaitForSingleObject(reinterpret_cast<HANDLE>(m_waveEventHandle), 80);
        } else {
            Sleep(30);
        }
        if (!m_recordingActive.load() || m_stoppingWave.load() || !m_waveInHandle) break;

        HWAVEIN hwi = reinterpret_cast<HWAVEIN>(m_waveInHandle);
        for (void* ptr : m_waveHeaders) {
            if (!m_recordingActive.load() || m_stoppingWave.load()) break;
            auto* hdr = reinterpret_cast<WAVEHDR*>(ptr);
            if (!hdr || !(hdr->dwFlags & WHDR_DONE)) continue;

            if (hdr->dwBytesRecorded > 0) {
                const int nSamples = static_cast<int>(hdr->dwBytesRecorded) / 2;
                const auto* samples = reinterpret_cast<const qint16*>(hdr->lpData);
                float rms = 0.0f;
                if (!m_micTesting) {
                    QMutexLocker lock(&m_pcmMutex);
                    appendResampledTo16kMono(samples, nSamples, m_captureSampleRate, m_captureChannels, m_recordedPcm, &rms);
                } else {
                    QByteArray dummy;
                    appendResampledTo16kMono(samples, nSamples, m_captureSampleRate, m_captureChannels, dummy, &rms);
                }
                QMetaObject::invokeMethod(this, [this, rms]() {
                    emit micLevelChanged(rms);
                }, Qt::QueuedConnection);
            }

            if (!m_stoppingWave.load()) {
                hdr->dwBytesRecorded = 0;
                hdr->dwFlags &= ~WHDR_DONE;
                waveInAddBuffer(hwi, hdr, sizeof(WAVEHDR));
            }
        }
    }
}

void StereoTalkEngine::closeWaveInput() {
    m_stoppingWave.store(true);
    m_recordingActive.store(false);
    if (m_waveEventHandle) {
        SetEvent(reinterpret_cast<HANDLE>(m_waveEventHandle));
    }
    if (m_waveThread) {
        m_waveThread->wait(1500);
        delete m_waveThread;
        m_waveThread = nullptr;
    }
    if (m_waveInHandle) {
        HWAVEIN hwi = reinterpret_cast<HWAVEIN>(m_waveInHandle);
        m_waveInHandle = nullptr;
        waveInStop(hwi);
        waveInReset(hwi);
        for (void* p : m_waveHeaders) {
            auto* hdr = reinterpret_cast<WAVEHDR*>(p);
            if (hdr) {
                waveInUnprepareHeader(hwi, hdr, sizeof(WAVEHDR));
                delete hdr;
            }
        }
        m_waveHeaders.clear();
        m_waveBuffers.clear();
        waveInClose(hwi);
    }
    if (m_waveEventHandle) {
        CloseHandle(reinterpret_cast<HANDLE>(m_waveEventHandle));
        m_waveEventHandle = nullptr;
    }
}

void StereoTalkEngine::startMicTest(int deviceIndex) {
    if (m_state != State::Idle) return;
    QString err;
    m_micTesting = true;
    if (!openWaveInput(deviceIndex, &err)) {
        m_micTesting = false;
        emit errorOccurred(err);
    }
}

void StereoTalkEngine::stopMicTest() {
    if (!m_micTesting) return;
    m_micTesting = false;
    closeWaveInput();
    emit micLevelChanged(0.0f);
}

void StereoTalkEngine::startRecording(bool isTestTarget) {
    if (m_micTesting) stopMicTest();
    if (m_state != State::Idle) return;

    m_testTarget = isTestTarget;
    m_prevForegroundHwnd = reinterpret_cast<void*>(GetForegroundWindow());
    {
        QMutexLocker lock(&m_pcmMutex);
        m_recordedPcm.clear();
    }

    QString err;
    if (!openWaveInput(m_settings.micDeviceIndex, &err)) {
        emit errorOccurred(err);
        return;
    }
    m_recordClock.restart();
    if (m_settings.playSoundCue) MessageBeep(MB_OK);
    setState(State::Recording, "Запись…");
}

void StereoTalkEngine::cancelRecording() {
    if (m_state != State::Recording) return;
    closeWaveInput();
    {
        QMutexLocker lock(&m_pcmMutex);
        m_recordedPcm.clear();
    }
    emit micLevelChanged(0.0f);
    setState(State::Idle, "Отменено (Escape)");
}

void StereoTalkEngine::toggleRecording(bool isTestTarget) {
    if (m_state == State::Idle) startRecording(isTestTarget);
    else if (m_state == State::Recording) stopRecordingAndRecognize();
}

bool StereoTalkEngine::writeWavFile(const QString& path, const QByteArray& pcmData) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;

    const quint32 dataSize = static_cast<quint32>(pcmData.size());
    const quint32 riffSize = 36 + dataSize;
    const quint32 fmtSize = 16;
    const quint16 audioFmt = 1; // PCM
    const quint16 numCh = kChannels;
    const quint32 sampleRate = kSampleRate;
    const quint16 bits = kBitsPerSample;
    const quint16 blockAlign = numCh * bits / 8;
    const quint32 byteRate = sampleRate * blockAlign;

    f.write("RIFF", 4);
    f.write(reinterpret_cast<const char*>(&riffSize), 4);
    f.write("WAVE", 4);
    f.write("fmt ", 4);
    f.write(reinterpret_cast<const char*>(&fmtSize), 4);
    f.write(reinterpret_cast<const char*>(&audioFmt), 2);
    f.write(reinterpret_cast<const char*>(&numCh), 2);
    f.write(reinterpret_cast<const char*>(&sampleRate), 4);
    f.write(reinterpret_cast<const char*>(&byteRate), 4);
    f.write(reinterpret_cast<const char*>(&blockAlign), 2);
    f.write(reinterpret_cast<const char*>(&bits), 2);
    f.write("data", 4);
    f.write(reinterpret_cast<const char*>(&dataSize), 4);
    f.write(pcmData);
    f.close();
    return true;
}

void StereoTalkEngine::stopRecordingAndRecognize() {
    if (m_state != State::Recording) return;
    const int durationMs = static_cast<int>(m_recordClock.elapsed());
    closeWaveInput();
    emit micLevelChanged(0.0f);

    QByteArray pcm;
    {
        QMutexLocker lock(&m_pcmMutex);
        pcm = m_recordedPcm;
        m_recordedPcm.clear();
    }

    if (pcm.size() < kSampleRate / 4) { // меньше ~0.12 сек
        setState(State::Idle, "Слишком короткая запись");
        return;
    }

    // Проверка наличия движка и модели
    if (!isSherpaInstalled()) {
        setState(State::Idle, "Движок не установлен");
        emit errorOccurred("Движок распознавания sherpa-onnx ещё не установлен. Откройте «StereoTalk → Настройки» и нажмите «Установить движок».");
        return;
    }

    StereoTalkModelInfo activeModel;
    bool foundModel = false;
    for (const auto& m : availableModels()) {
        if (m.id == m_settings.activeModelId) {
            activeModel = m;
            foundModel = true;
            break;
        }
    }
    if (!foundModel || !activeModel.installed) {
        setState(State::Idle, "Модель не установлена");
        emit errorOccurred(QString("Модель «%1» не загружена. Откройте «StereoTalk → Настройки» и нажмите «Скачать».").arg(foundModel ? activeModel.title : m_settings.activeModelId));
        return;
    }

    const QString wavPath = dataDirectory() + "/last_rec.wav";
    if (!writeWavFile(wavPath, pcm)) {
        setState(State::Idle, "Ошибка записи WAV");
        emit errorOccurred("Не удалось сохранить временный аудиофайл.");
        return;
    }

    const bool isTest = m_testTarget;
    const bool translateEn = m_settings.alwaysTranslateEn;
    const bool showPopup = m_settings.showInTranslatorPopup;
    const bool enableTr = m_settings.enableTranslateEn;

    setState(State::Recognizing, "Распознавание…");

    QThread* th = QThread::create([this, wavPath, activeModel, durationMs, isTest, translateEn, showPopup, enableTr]() {
        QString err;
        QString raw = runSherpaOnWav(wavPath, activeModel, &err);
        if (!err.isEmpty() || raw.trimmed().isEmpty()) {
            QMetaObject::invokeMethod(this, [this, err]() {
                setState(State::Idle, err.isEmpty() ? "Речь не обнаружена" : "Ошибка");
                if (!err.isEmpty()) emit errorOccurred(err);
            }, Qt::QueuedConnection);
            return;
        }

        // Проверяем голосовые команды и обработку текста
        QString cleaned = applyCleanupAndRules(raw);
        QString cmdDesc;
        bool executedCmd = false;
        QMetaObject::invokeMethod(this, [this, cleaned, &cmdDesc, &executedCmd]() {
            executedCmd = tryExecuteVoiceCommand(cleaned, &cmdDesc);
        }, Qt::BlockingQueuedConnection);

        if (executedCmd) {
            QMetaObject::invokeMethod(this, [this, raw, cleaned, durationMs, cmdDesc]() {
                addHistoryEntry(raw, cleaned, QString(), "cmd", durationMs);
                emit commandExecuted(cleaned, cmdDesc);
                setState(State::Idle, "Команда: " + cmdDesc);
            }, Qt::QueuedConnection);
            return;
        }

        // Голосовое включение/выключение переводчика
        {
            const QString lowCmd = cleaned.trimmed().toLower();
            if (lowCmd.contains("включи переводчик") || lowCmd.contains("включить переводчик")) {
                QMetaObject::invokeMethod(this, [this]() {
                    auto st = m_settings;
                    st.enableTranslateEn = true;
                    updateSettings(st);
                    setState(State::Idle, "Переводчик включён");
                }, Qt::QueuedConnection);
                return;
            }
            if (lowCmd.contains("выключи переводчик") || lowCmd.contains("отключи переводчик") || lowCmd.contains("выключить переводчик")) {
                QMetaObject::invokeMethod(this, [this]() {
                    auto st = m_settings;
                    st.enableTranslateEn = false;
                    st.alwaysTranslateEn = false;
                    updateSettings(st);
                    setState(State::Idle, "Переводчик выключен");
                }, Qt::QueuedConnection);
                return;
            }
        }

        // Триггер перевода голосом («переведи текст ...», «переведи на английский ...») или тумблер «Всегда переводить»
        bool wantTranslate = translateEn;
        QString textToTranslate = cleaned;
        if (enableTr && !wantTranslate) {
            QRegularExpression voiceTrRe(R"re(^(?:переведи|перевести)(?:\s+(?:текст|на\s+английский))?[:,\s]+(.+)$)re",
                                         QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
            auto m = voiceTrRe.match(cleaned);
            if (m.hasMatch()) {
                wantTranslate = true;
                textToTranslate = m.captured(1).trimmed();
            }
        }

        QString translatedEn;
        if (wantTranslate && !textToTranslate.isEmpty()) {
            QMetaObject::invokeMethod(this, [this]() {
                setState(State::Translating, "Перевод на EN…");
            }, Qt::QueuedConnection);
            bool trOk = false;
            QString prov;
            translatedEn = AiAssistant::translateTextToEn(textToTranslate, &trOk, &prov);
        }

        const QString finalOutput = (wantTranslate && !translatedEn.isEmpty()) ? translatedEn : cleaned;

        QMetaObject::invokeMethod(this, [this, raw, cleaned, translatedEn, finalOutput, durationMs, isTest, showPopup, wantTranslate]() {
            m_lastDictatedRu = cleaned;
            m_lastDictatedEn = translatedEn;
            m_lastDictationClock.restart();
            addHistoryEntry(raw, cleaned, translatedEn, "mic", durationMs);
            if (!isTest) {
                insertTextIntoActiveWindow(finalOutput);
            }
            if (showPopup && wantTranslate && !translatedEn.isEmpty()) {
                emit translationPopupRequested(cleaned);
            }
            emit dictationCompleted(finalOutput, raw, translatedEn, isTest);
            setState(State::Idle, "Готово");
        }, Qt::QueuedConnection);
    });
    connect(th, &QThread::finished, th, &QObject::deleteLater);
    th->start();
}

bool StereoTalkEngine::hadRecentEnDictation(int maxSec) const {
    return !m_lastDictatedEn.trimmed().isEmpty() &&
           m_lastDictationClock.isValid() &&
           m_lastDictationClock.elapsed() < static_cast<qint64>(maxSec) * 1000LL;
}

QString StereoTalkEngine::applyCleanupAndRules(const QString& rawText) const {
    QString out = rawText.trimmed();
    if (out.isEmpty()) return out;

    if (m_settings.removeHesitations) {
        out = removeSpeechHesitations(out);
    }
    if (m_settings.removeParasites) {
        out = removeFillerWords(out);
    }

    // Словарь (термины, имена, аббревиатуры)
    for (const auto& rule : m_dictionary) {
        if (!rule.enabled || rule.from.trimmed().isEmpty()) continue;
        QRegularExpression re(wordBoundaryRegex(rule.from.trimmed()),
                              QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
        out.replace(re, rule.to);
    }

    // Автозамена
    for (const auto& rule : m_autoReplaces) {
        if (!rule.enabled || rule.from.trimmed().isEmpty()) continue;
        QRegularExpression re(wordBoundaryRegex(rule.from.trimmed()),
                              QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
        out.replace(re, rule.to);
    }

    return cleanupPunctuationAndSpaces(out);
}

QString StereoTalkEngine::processText(const QString& rawText, bool* hadTranslationOut) const {
    if (hadTranslationOut) *hadTranslationOut = false;
    QString cleaned = applyCleanupAndRules(rawText);
    if (m_settings.enableTranslateEn && m_settings.alwaysTranslateEn && !cleaned.isEmpty()) {
        bool ok = false;
        QString en = AiAssistant::translateTextToEn(cleaned, &ok, nullptr);
        if (ok && !en.isEmpty()) {
            if (hadTranslationOut) *hadTranslationOut = true;
            return en;
        }
    }
    return cleaned;
}

bool StereoTalkEngine::tryExecuteVoiceCommand(const QString& normalizedText, QString* descOut) {
    QString norm = normalizedText.trimmed().toLower();
    norm.remove(QRegularExpression(R"re([.,!?;:]+$)re"));
    norm = norm.trimmed();
    if (norm.isEmpty()) return false;

    for (const auto& c : m_commands) {
        if (!c.enabled || c.phrase.trimmed().isEmpty()) continue;
        QString cp = c.phrase.trimmed().toLower();
        if (norm != cp) continue;

        if (c.actionType == "text") {
            insertTextIntoActiveWindow(c.actionValue);
            if (descOut) *descOut = "Вставка шаблона «" + c.phrase + "»";
            return true;
        }
        if (c.actionType == "url") {
            ShellExecuteW(nullptr, L"open", c.actionValue.toStdWString().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            if (descOut) *descOut = "Открыт сайт: " + c.actionValue;
            return true;
        }
        if (c.actionType == "program") {
            ShellExecuteW(nullptr, L"open", c.actionValue.toStdWString().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            if (descOut) *descOut = "Запущено: " + c.actionValue;
            return true;
        }
        if (c.actionType == "hotkey") {
            const QString hk = c.actionValue.toLower();
            if (hk.contains("ctrl+c")) sendVkCombo(VK_CONTROL, 'C');
            else if (hk.contains("ctrl+v")) sendVkCombo(VK_CONTROL, 'V');
            else if (hk.contains("ctrl+z")) sendVkCombo(VK_CONTROL, 'Z');
            else if (hk.contains("ctrl+a")) sendVkCombo(VK_CONTROL, 'A');
            else if (hk.contains("enter")) {
                INPUT in[2]{};
                in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = VK_RETURN;
                in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = VK_RETURN; in[1].ki.dwFlags = KEYEVENTF_KEYUP;
                SendInput(2, in, sizeof(INPUT));
            }
            if (descOut) *descOut = "Клавиши: " + c.actionValue;
            return true;
        }
        if (c.actionType == "translate_en") {
            QString clip = QApplication::clipboard()->text().trimmed();
            if (!clip.isEmpty()) emit translationPopupRequested(clip);
            if (descOut) *descOut = "Перевод буфера на EN";
            return true;
        }
    }
    return false;
}

void StereoTalkEngine::insertTextIntoActiveWindow(const QString& text) const {
    if (text.isEmpty()) return;

    if (m_settings.insertMode == "type_unicode") {
        if (m_prevForegroundHwnd) {
            SetForegroundWindow(reinterpret_cast<HWND>(m_prevForegroundHwnd));
            Sleep(35);
        }
        sendUnicodeString(text);
        return;
    }

    QApplication::clipboard()->setText(text);
    if (m_settings.insertMode == "clipboard_only") return;

    if (m_prevForegroundHwnd) {
        SetForegroundWindow(reinterpret_cast<HWND>(m_prevForegroundHwnd));
        Sleep(45);
    }
    sendVkCombo(VK_CONTROL, 'V');
}

QString StereoTalkEngine::runSherpaOnWav(const QString& wavPath, const StereoTalkModelInfo& model, QString* errOut) const {
    const QString exe = sherpaExePath();
    if (exe.isEmpty()) {
        if (errOut) *errOut = "Не найден sherpa-onnx-offline.exe.";
        return {};
    }

    QStringList args;
    if (model.isTransducer) {
        args << "--model-type=nemo_transducer"
             << QString("--encoder=%1").arg(QDir::toNativeSeparators(model.primaryFile))
             << QString("--decoder=%1").arg(QDir::toNativeSeparators(model.decoderFile))
             << QString("--joiner=%1").arg(QDir::toNativeSeparators(model.joinerFile))
             << QString("--tokens=%1").arg(QDir::toNativeSeparators(model.tokensFile));
    } else {
        args << QString("--nemo-ctc-model=%1").arg(QDir::toNativeSeparators(model.primaryFile))
             << QString("--tokens=%1").arg(QDir::toNativeSeparators(model.tokensFile));
    }
    args << "--num-threads=4"
         << QDir::toNativeSeparators(wavPath);

    QProcess p;
    p.setWorkingDirectory(QFileInfo(exe).absolutePath());
    p.start(exe, args);
    if (!p.waitForFinished(180000)) {
        p.kill();
        if (errOut) *errOut = "Превышено время распознавания (180 сек).";
        return {};
    }
    const QString stdOut = QString::fromUtf8(p.readAllStandardOutput());
    const QString stdErr = QString::fromUtf8(p.readAllStandardError());
    QString text = parseSherpaOutput(stdOut);
    if (text.isEmpty()) text = parseSherpaOutput(stdErr);
    if (p.exitCode() != 0 && text.isEmpty()) {
        if (errOut) *errOut = QString("sherpa-onnx завершился с кодом %1: %2").arg(p.exitCode()).arg(stdErr.left(260).trimmed());
        return {};
    }
    return text.trimmed();
}

bool StereoTalkEngine::convertToWav16k(const QString& inputPath, const QString& outWavPath, QString* errOut) const {
    if (inputPath.endsWith(".wav", Qt::CaseInsensitive) && findFfmpegExe().isEmpty()) {
        if (QFile::exists(outWavPath)) QFile::remove(outWavPath);
        if (QFile::copy(inputPath, outWavPath)) return true;
        if (errOut) *errOut = "Не удалось скопировать WAV-файл.";
        return false;
    }

    const QString ff = findFfmpegExe();
    if (ff.isEmpty()) {
        if (errOut) *errOut = "Для конвертации MP3/MP4/MKV/M4A нужен FFmpeg. Установите его во вкладке «Рекомендуемый софт» (или откройте готовый WAV 16 kHz моно).";
        return false;
    }
    QProcess p;
    p.start(ff, {"-y", "-i", QDir::toNativeSeparators(inputPath),
                 "-ac", "1", "-ar", "16000", "-sample_fmt", "s16",
                 QDir::toNativeSeparators(outWavPath)});
    if (!p.waitForFinished(180000) || p.exitCode() != 0) {
        if (errOut) *errOut = "FFmpeg не смог конвертировать файл: " + QString::fromLocal8Bit(p.readAllStandardError()).right(240).trimmed();
        return false;
    }
    return true;
}

void StereoTalkEngine::transcribeFileAsync(const QString& filePath, bool translateToEn) {
    if (!isSherpaInstalled()) {
        emit fileTranscribeFinished(false, {}, {}, "Движок sherpa-onnx не установлен. Перейдите в «Настройки» и нажмите «Установить движок».");
        return;
    }
    StereoTalkModelInfo activeModel;
    bool ok = false;
    for (const auto& m : availableModels()) {
        if (m.id == m_settings.activeModelId) { activeModel = m; ok = true; break; }
    }
    if (!ok || !activeModel.installed) {
        emit fileTranscribeFinished(false, {}, {}, "Выбранная модель ещё не скачана. Загрузите её в «Настройках».");
        return;
    }

    emit fileTranscribeProgress("Подготовка аудио…", 15);
    QThread* th = QThread::create([this, filePath, activeModel, translateToEn]() {
        const QString tmpWav = dataDirectory() + "/transcribe_tmp.wav";
        QString err;
        if (!convertToWav16k(filePath, tmpWav, &err)) {
            QMetaObject::invokeMethod(this, [this, err]() {
                emit fileTranscribeFinished(false, {}, {}, err);
            }, Qt::QueuedConnection);
            return;
        }
        QMetaObject::invokeMethod(this, [this]() {
            emit fileTranscribeProgress("Распознавание речи (" + activeModelShortName() + ")…", 45);
        }, Qt::QueuedConnection);

        QString raw = runSherpaOnWav(tmpWav, activeModel, &err);
        QFile::remove(tmpWav);
        if (!err.isEmpty()) {
            QMetaObject::invokeMethod(this, [this, err]() {
                emit fileTranscribeFinished(false, {}, {}, err);
            }, Qt::QueuedConnection);
            return;
        }

        QString cleaned = applyCleanupAndRules(raw);
        QString enText;
        if (translateToEn && !cleaned.isEmpty()) {
            QMetaObject::invokeMethod(this, [this]() {
                emit fileTranscribeProgress("Перевод на английский…", 80);
            }, Qt::QueuedConnection);
            bool trOk = false;
            enText = AiAssistant::translateTextToEn(cleaned, &trOk, nullptr);
        }

        QMetaObject::invokeMethod(this, [this, raw, cleaned, enText, filePath]() {
            addHistoryEntry(raw, cleaned, enText, QFileInfo(filePath).fileName(), 0);
            emit fileTranscribeProgress("Готово", 100);
            emit fileTranscribeFinished(true, cleaned, enText, {});
        }, Qt::QueuedConnection);
    });
    connect(th, &QThread::finished, th, &QObject::deleteLater);
    th->start();
}

void StereoTalkEngine::testTranslateEnAsync(const QString& text) {
    QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) return;
    QString cleaned = applyCleanupAndRules(trimmed);
    QThread* th = QThread::create([this, cleaned]() {
        bool ok = false;
        QString prov;
        QString en = AiAssistant::translateTextToEn(cleaned, &ok, &prov);
        QMetaObject::invokeMethod(this, [this, en, prov]() {
            emit testTranslationReady(en, prov);
        }, Qt::QueuedConnection);
    });
    connect(th, &QThread::finished, th, &QObject::deleteLater);
    th->start();
}

void StereoTalkEngine::cancelDownload() {
    m_cancelDownload.store(true);
}

void StereoTalkEngine::downloadSherpaRuntimeAsync() {
    if (m_downloading.load()) return;
    m_downloading.store(true);
    m_cancelDownload.store(false);

    QThread* th = QThread::create([this]() {
        QMetaObject::invokeMethod(this, [this]() {
            emit downloadProgress("Поиск последнего релиза sherpa-onnx для Windows…", 2, 0, 0);
        }, Qt::QueuedConnection);

        QString assetUrl;
        const QByteArray apiJson = winHttpGetBytesSimple("https://api.github.com/repos/k2-fsa/sherpa-onnx/releases/latest");
        if (!apiJson.isEmpty()) {
            QJsonDocument doc = QJsonDocument::fromJson(apiJson);
            if (doc.isObject()) {
                const QJsonArray assets = doc.object().value("assets").toArray();
                // Строго ищем Release-сборку с исполняемым sherpa-onnx-offline.exe (без Debug, без -lib, без cuda/directml)
                auto isBadAsset = [](const QString& n) {
                    return n.contains("debug", Qt::CaseInsensitive)
                        || n.contains("-lib", Qt::CaseInsensitive)
                        || n.contains("static", Qt::CaseInsensitive)
                        || n.contains("cuda", Qt::CaseInsensitive)
                        || n.contains("directml", Qt::CaseInsensitive)
                        || n.contains("arm64", Qt::CaseInsensitive)
                        || n.contains("win32", Qt::CaseInsensitive);
                };
                for (const QJsonValue& v : assets) {
                    const QJsonObject o = v.toObject();
                    const QString name = o.value("name").toString();
                    if (!isBadAsset(name)
                        && name.contains("win-x64-shared", Qt::CaseInsensitive)
                        && name.endsWith(".tar.bz2", Qt::CaseInsensitive)
                        && !name.contains("no-tts", Qt::CaseInsensitive)) {
                        assetUrl = o.value("browser_download_url").toString();
                        break;
                    }
                }
                if (assetUrl.isEmpty()) {
                    for (const QJsonValue& v : assets) {
                        const QJsonObject o = v.toObject();
                        const QString name = o.value("name").toString();
                        if (!isBadAsset(name)
                            && name.contains("win-x64-shared", Qt::CaseInsensitive)
                            && name.endsWith(".tar.bz2", Qt::CaseInsensitive)) {
                            assetUrl = o.value("browser_download_url").toString();
                            break;
                        }
                    }
                }
            }
        }
        const QString fallbackUrl = "https://github.com/k2-fsa/sherpa-onnx/releases/download/v1.12.23/sherpa-onnx-v1.12.23-win-x64-shared.tar.bz2";
        if (assetUrl.isEmpty()) {
            assetUrl = fallbackUrl;
        }

        const QString archivePath = voiceEngineDirectory() + "/sherpa-runtime.tar.bz2";
        const QString extractDir = voiceEngineDirectory() + "/sherpa";
        // Очищаем старую/битую папку (например, если ранее скачалась Debug-lib)
        QDir(extractDir).removeRecursively();

        QString err;
        auto tryDownloadAndExtract = [&](const QString& url) -> bool {
            err.clear();
            bool dlOk = winHttpDownloadFile(
                url, archivePath, &m_cancelDownload,
                [this](qint64 rec, qint64 tot) {
                    int pct = (tot > 0) ? static_cast<int>(qMin<qint64>(90, rec * 90 / tot)) : 20;
                    QMetaObject::invokeMethod(this, [this, pct, rec, tot]() {
                        emit downloadProgress("Загрузка движка sherpa-onnx…", pct, rec, tot);
                    }, Qt::QueuedConnection);
                },
                &err);
            if (!dlOk) return false;
            QMetaObject::invokeMethod(this, [this]() {
                emit downloadProgress("Распаковка движка sherpa-onnx…", 94, 0, 0);
            }, Qt::QueuedConnection);
            bool exOk = extractArchiveTar(archivePath, extractDir, &err);
            QFile::remove(archivePath);
            if (!exOk) return false;
            if (!isSherpaInstalled()) {
                err = "В архиве не найден sherpa-onnx-offline.exe.";
                QDir(extractDir).removeRecursively();
                return false;
            }
            return true;
        };

        bool ok = tryDownloadAndExtract(assetUrl);
        if (!ok && !m_cancelDownload.load() && assetUrl != fallbackUrl) {
            QMetaObject::invokeMethod(this, [this]() {
                emit downloadProgress("Переход на стабильный релиз sherpa-onnx v1.12.23…", 5, 0, 0);
            }, Qt::QueuedConnection);
            ok = tryDownloadAndExtract(fallbackUrl);
        }

        m_downloading.store(false);
        QMetaObject::invokeMethod(this, [this, ok, err]() {
            emit modelsChanged();
            emit downloadFinished(ok, ok ? "Движок sherpa-onnx успешно установлен!" : err);
        }, Qt::QueuedConnection);
    });
    connect(th, &QThread::finished, th, &QObject::deleteLater);
    th->start();
}

void StereoTalkEngine::downloadModelAsync(const QString& modelId) {
    if (m_downloading.load()) return;
    m_downloading.store(true);
    m_cancelDownload.store(false);

    QThread* th = QThread::create([this, modelId]() {
        const QString modelsRoot = voiceEngineDirectory() + "/models";
        bool ok = false;
        QString err;

        if (modelId == "gigaam_v3_e2e_ctc" || modelId == "gigaam_v3_ctc") {
            const bool isE2e = (modelId == "gigaam_v3_e2e_ctc");
            const QString subDir = modelsRoot + "/" + (isE2e ? "gigaam-v3-e2e-ctc" : "gigaam-v3-ctc");
            const QString onnxName = isE2e ? "gigaam_v3_e2e_ctc_int8.onnx" : "gigaam_v3_ctc_int8.onnx";
            const QString tokName = isE2e ? "gigaam_v3_e2e_ctc_tokens.txt" : "gigaam_v3_ctc_tokens.txt";
            const QString base = "https://huggingface.co/Smirnov75/GigaAM-v3-sherpa-onnx/resolve/main/";

            ok = winHttpDownloadFile(
                base + tokName, subDir + "/" + tokName, &m_cancelDownload,
                [this](qint64 r, qint64 t) {
                    QMetaObject::invokeMethod(this, [this, r, t]() {
                        emit downloadProgress("Загрузка словаря токенов…", 3, r, t);
                    }, Qt::QueuedConnection);
                }, &err);

            if (ok) {
                ok = winHttpDownloadFile(
                    base + onnxName, subDir + "/" + onnxName, &m_cancelDownload,
                    [this, isE2e](qint64 r, qint64 t) {
                        int pct = (t > 0) ? static_cast<int>(5 + qMin<qint64>(95, r * 95 / t)) : 30;
                        QString lbl = isE2e ? "Загрузка GigaAM v3 (с пунктуацией)…" : "Загрузка GigaAM v3 CTC (быстрее)…";
                        QMetaObject::invokeMethod(this, [this, lbl, pct, r, t]() {
                            emit downloadProgress(lbl, pct, r, t);
                        }, Qt::QueuedConnection);
                    }, &err);
            }
        } else if (modelId == "parakeet_v3") {
            const QString archivePath = modelsRoot + "/parakeet-v3.tar.bz2";
            const QString destDir = modelsRoot + "/parakeet-tdt-0.6b-v3-int8";
            const QString url = "https://github.com/k2-fsa/sherpa-onnx/releases/download/asr-models/sherpa-onnx-nemo-parakeet-tdt-0.6b-v3-int8.tar.bz2";

            ok = winHttpDownloadFile(
                url, archivePath, &m_cancelDownload,
                [this](qint64 r, qint64 t) {
                    int pct = (t > 0) ? static_cast<int>(qMin<qint64>(90, r * 90 / t)) : 25;
                    QMetaObject::invokeMethod(this, [this, pct, r, t]() {
                        emit downloadProgress("Загрузка Parakeet v3 (25 языков)…", pct, r, t);
                    }, Qt::QueuedConnection);
                }, &err);
            if (ok) {
                QMetaObject::invokeMethod(this, [this]() {
                    emit downloadProgress("Распаковка Parakeet v3…", 94, 0, 0);
                }, Qt::QueuedConnection);
                ok = extractArchiveTar(archivePath, destDir, &err);
                QFile::remove(archivePath);
            }
        } else {
            err = "Неизвестная модель: " + modelId;
        }

        m_downloading.store(false);
        QMetaObject::invokeMethod(this, [this, ok, err, modelId]() {
            emit modelsChanged();
            emit downloadFinished(ok, ok ? QString("Модель «%1» готова к работе!").arg(modelId) : err);
        }, Qt::QueuedConnection);
    });
    connect(th, &QThread::finished, th, &QObject::deleteLater);
    th->start();
}

void StereoTalkEngine::loadDataFiles() {
    const QString dir = dataDirectory();

    // История
    m_history.clear();
    {
        QFile f(dir + "/history.json");
        if (f.open(QIODevice::ReadOnly)) {
            const QJsonArray arr = QJsonDocument::fromJson(f.readAll()).array();
            for (const QJsonValue& v : arr) {
                QJsonObject o = v.toObject();
                StereoTalkHistoryItem h;
                h.id = o["id"].toString();
                h.timestamp = QDateTime::fromString(o["timestamp"].toString(), Qt::ISODate);
                h.rawText = o["rawText"].toString();
                h.text = o["text"].toString();
                h.translatedEn = o["translatedEn"].toString();
                h.modelName = o["modelName"].toString();
                h.source = o["source"].toString("mic");
                h.durationMs = o["durationMs"].toInt();
                if (!h.text.isEmpty()) m_history.append(h);
            }
        }
    }

    // Команды
    m_commands.clear();
    {
        QFile f(dir + "/commands.json");
        if (f.open(QIODevice::ReadOnly)) {
            const QJsonArray arr = QJsonDocument::fromJson(f.readAll()).array();
            for (const QJsonValue& v : arr) {
                QJsonObject o = v.toObject();
                m_commands.append({o["id"].toString(), o["phrase"].toString(), o["actionType"].toString("text"),
                                   o["actionValue"].toString(), o["enabled"].toBool(true)});
            }
        } else {
            m_commands = {
                {"c1", "открой гугл", "url", "https://www.google.com/", true},
                {"c2", "открой блокнот", "program", "notepad.exe", true},
                {"c3", "новая строка", "hotkey", "enter", true},
                {"c4", "переведи буфер", "translate_en", "", true}
            };
            saveCommandsFile();
        }
    }

    // Автозамена
    m_autoReplaces.clear();
    {
        QFile f(dir + "/autoreplace.json");
        if (f.open(QIODevice::ReadOnly)) {
            const QJsonArray arr = QJsonDocument::fromJson(f.readAll()).array();
            for (const QJsonValue& v : arr) {
                QJsonObject o = v.toObject();
                m_autoReplaces.append({o["id"].toString(), o["from"].toString(), o["to"].toString(), o["enabled"].toBool(true)});
            }
        } else {
            m_autoReplaces = {
                {"a1", "телеграм", "Telegram", true},
                {"a2", "ютуб", "YouTube", true},
                {"a3", "стерео твикер", "StereoTweaker", true},
                {"a4", "стерео ток", "StereoTalk", true}
            };
            saveAutoReplacesFile();
        }
    }

    // Словарь
    m_dictionary.clear();
    {
        QFile f(dir + "/dictionary.json");
        if (f.open(QIODevice::ReadOnly)) {
            const QJsonArray arr = QJsonDocument::fromJson(f.readAll()).array();
            for (const QJsonValue& v : arr) {
                QJsonObject o = v.toObject();
                m_dictionary.append({o["id"].toString(), o["from"].toString(), o["to"].toString(), o["enabled"].toBool(true)});
            }
        } else {
            m_dictionary = {
                {"d1", "гигаам", "GigaAM", true},
                {"d2", "виндхавк", "Windhawk", true},
                {"d3", "виндоус", "Windows", true},
                {"d4", "паракит", "Parakeet", true}
            };
            saveDictionaryFile();
        }
    }
}

void StereoTalkEngine::saveHistoryFile() {
    QJsonArray arr;
    for (const auto& h : m_history) {
        QJsonObject o;
        o["id"] = h.id;
        o["timestamp"] = h.timestamp.toString(Qt::ISODate);
        o["rawText"] = h.rawText;
        o["text"] = h.text;
        o["translatedEn"] = h.translatedEn;
        o["modelName"] = h.modelName;
        o["source"] = h.source;
        o["durationMs"] = h.durationMs;
        arr.append(o);
    }
    QFile f(dataDirectory() + "/history.json");
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(QJsonDocument(arr).toJson(QJsonDocument::Indented));
    }
}

void StereoTalkEngine::saveCommandsFile() {
    QJsonArray arr;
    for (const auto& c : m_commands) {
        arr.append(QJsonObject{{"id", c.id}, {"phrase", c.phrase}, {"actionType", c.actionType},
                               {"actionValue", c.actionValue}, {"enabled", c.enabled}});
    }
    QFile f(dataDirectory() + "/commands.json");
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(QJsonDocument(arr).toJson(QJsonDocument::Indented));
    }
}

void StereoTalkEngine::saveAutoReplacesFile() {
    QJsonArray arr;
    for (const auto& r : m_autoReplaces) {
        arr.append(QJsonObject{{"id", r.id}, {"from", r.from}, {"to", r.to}, {"enabled", r.enabled}});
    }
    QFile f(dataDirectory() + "/autoreplace.json");
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(QJsonDocument(arr).toJson(QJsonDocument::Indented));
    }
}

void StereoTalkEngine::saveDictionaryFile() {
    QJsonArray arr;
    for (const auto& r : m_dictionary) {
        arr.append(QJsonObject{{"id", r.id}, {"from", r.from}, {"to", r.to}, {"enabled", r.enabled}});
    }
    QFile f(dataDirectory() + "/dictionary.json");
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(QJsonDocument(arr).toJson(QJsonDocument::Indented));
    }
}

void StereoTalkEngine::pruneHistory() {
    if (m_settings.historyRetentionDays <= 0) return;
    const QDateTime cutoff = QDateTime::currentDateTime().addDays(-m_settings.historyRetentionDays);
    bool changed = false;
    for (int i = m_history.size() - 1; i >= 0; --i) {
        if (m_history[i].timestamp.isValid() && m_history[i].timestamp < cutoff) {
            m_history.removeAt(i);
            changed = true;
        }
    }
    if (changed) {
        saveHistoryFile();
        emit historyChanged();
    }
}

void StereoTalkEngine::addHistoryEntry(const QString& raw, const QString& finalText, const QString& enText, const QString& source, int durationMs) {
    if (!m_settings.saveHistory) return;
    StereoTalkHistoryItem h;
    h.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    h.timestamp = QDateTime::currentDateTime();
    h.rawText = raw;
    h.text = finalText;
    h.translatedEn = enText;
    h.modelName = activeModelShortName();
    h.source = source;
    h.durationMs = durationMs;
    m_history.prepend(h);
    if (m_history.size() > 1500) m_history.resize(1500);
    saveHistoryFile();
    emit historyChanged();
}

void StereoTalkEngine::deleteHistoryItem(const QString& id) {
    for (int i = 0; i < m_history.size(); ++i) {
        if (m_history[i].id == id) {
            m_history.removeAt(i);
            saveHistoryFile();
            emit historyChanged();
            return;
        }
    }
}

void StereoTalkEngine::clearHistory() {
    m_history.clear();
    saveHistoryFile();
    emit historyChanged();
}

StereoTalkStats StereoTalkEngine::computeStats() const {
    StereoTalkStats st;
    const QDate today = QDate::currentDate();
    QHash<QDate, int> perDay;
    for (const auto& h : m_history) {
        ++st.totalCount;
        st.totalChars += h.text.size();
        st.totalWords += h.text.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts).size();
        st.totalDurationMs += h.durationMs;
        QDate d = h.timestamp.date();
        if (d == today) ++st.todayCount;
        perDay[d]++;
    }
    for (int i = 13; i >= 0; --i) {
        QDate d = today.addDays(-i);
        st.last14Days.append({d.toString("dd.MM"), perDay.value(d, 0)});
    }
    return st;
}

void StereoTalkEngine::setCommands(const QVector<StereoTalkCommand>& cmds) {
    m_commands = cmds;
    saveCommandsFile();
}

void StereoTalkEngine::setAutoReplaces(const QVector<StereoTalkReplaceRule>& rules) {
    m_autoReplaces = rules;
    saveAutoReplacesFile();
}

void StereoTalkEngine::setDictionary(const QVector<StereoTalkReplaceRule>& dict) {
    m_dictionary = dict;
    saveDictionaryFile();
}

bool StereoTalkEngine::exportSettingsToFile(const QString& path, QString* errOut) const {
    QJsonObject root;
    root["version"] = "1.0";
    root["settings"] = QJsonObject{
        {"hotkey", m_settings.hotkey},
        {"holdMode", m_settings.holdMode},
        {"escCancels", m_settings.escCancels},
        {"enableTranslateEn", m_settings.enableTranslateEn},
        {"alwaysTranslateEn", m_settings.alwaysTranslateEn},
        {"showInTranslatorPopup", m_settings.showInTranslatorPopup},
        {"activeModelId", m_settings.activeModelId},
        {"removeHesitations", m_settings.removeHesitations},
        {"removeParasites", m_settings.removeParasites},
        {"insertMode", m_settings.insertMode},
        {"saveHistory", m_settings.saveHistory},
        {"historyRetentionDays", m_settings.historyRetentionDays},
        {"launchWithWindows", m_settings.launchWithWindows},
        {"startMinimized", m_settings.startMinimized},
        {"minimizeToTrayOnClose", m_settings.minimizeToTrayOnClose}
    };
    QJsonArray cmds, reps, dict;
    for (const auto& c : m_commands)
        cmds.append(QJsonObject{{"id", c.id}, {"phrase", c.phrase}, {"actionType", c.actionType}, {"actionValue", c.actionValue}, {"enabled", c.enabled}});
    for (const auto& r : m_autoReplaces)
        reps.append(QJsonObject{{"id", r.id}, {"from", r.from}, {"to", r.to}, {"enabled", r.enabled}});
    for (const auto& d : m_dictionary)
        dict.append(QJsonObject{{"id", d.id}, {"from", d.from}, {"to", d.to}, {"enabled", d.enabled}});
    root["commands"] = cmds;
    root["autoReplaces"] = reps;
    root["dictionary"] = dict;

    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (errOut) *errOut = "Не удалось открыть файл для записи.";
        return false;
    }
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    return true;
}

bool StereoTalkEngine::importSettingsFromFile(const QString& path, QString* errOut) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (errOut) *errOut = "Не удалось открыть файл настроек.";
        return false;
    }
    QJsonParseError perr{};
    QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &perr);
    if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
        if (errOut) *errOut = "Некорректный JSON-файл настроек StereoTalk.";
        return false;
    }
    const QJsonObject root = doc.object();
    if (root.contains("settings") && root["settings"].isObject()) {
        const QJsonObject o = root["settings"].toObject();
        StereoTalkSettings s = m_settings;
        s.hotkey = o.value("hotkey").toString(s.hotkey);
        s.holdMode = o.value("holdMode").toBool(s.holdMode);
        s.escCancels = o.value("escCancels").toBool(s.escCancels);
        s.enableTranslateEn = o.value("enableTranslateEn").toBool(s.enableTranslateEn);
        s.alwaysTranslateEn = o.value("alwaysTranslateEn").toBool(s.alwaysTranslateEn);
        s.showInTranslatorPopup = o.value("showInTranslatorPopup").toBool(s.showInTranslatorPopup);
        s.activeModelId = o.value("activeModelId").toString(s.activeModelId);
        s.removeHesitations = o.value("removeHesitations").toBool(s.removeHesitations);
        s.removeParasites = o.value("removeParasites").toBool(s.removeParasites);
        s.insertMode = o.value("insertMode").toString(s.insertMode);
        s.saveHistory = o.value("saveHistory").toBool(s.saveHistory);
        s.historyRetentionDays = o.value("historyRetentionDays").toInt(s.historyRetentionDays);
        s.launchWithWindows = o.value("launchWithWindows").toBool(s.launchWithWindows);
        s.startMinimized = o.value("startMinimized").toBool(s.startMinimized);
        s.minimizeToTrayOnClose = o.value("minimizeToTrayOnClose").toBool(s.minimizeToTrayOnClose);
        updateSettings(s);
    }
    if (root.contains("commands") && root["commands"].isArray()) {
        QVector<StereoTalkCommand> cmds;
        for (const QJsonValue& v : root["commands"].toArray()) {
            const QJsonObject o = v.toObject();
            cmds.append({o["id"].toString(), o["phrase"].toString(), o["actionType"].toString("text"),
                         o["actionValue"].toString(), o["enabled"].toBool(true)});
        }
        setCommands(cmds);
    }
    if (root.contains("autoReplaces") && root["autoReplaces"].isArray()) {
        QVector<StereoTalkReplaceRule> reps;
        for (const QJsonValue& v : root["autoReplaces"].toArray()) {
            const QJsonObject o = v.toObject();
            reps.append({o["id"].toString(), o["from"].toString(), o["to"].toString(), o["enabled"].toBool(true)});
        }
        setAutoReplaces(reps);
    }
    if (root.contains("dictionary") && root["dictionary"].isArray()) {
        QVector<StereoTalkReplaceRule> dict;
        for (const QJsonValue& v : root["dictionary"].toArray()) {
            const QJsonObject o = v.toObject();
            dict.append({o["id"].toString(), o["from"].toString(), o["to"].toString(), o["enabled"].toBool(true)});
        }
        setDictionary(dict);
    }
    return true;
}
