#include "StereoQuickLook.h"
#include "StereoAiWidget.h"
#include "AiAssistant.h"
#include "Win11Backdrop.h"
#include <windows.h>
#include <mmsystem.h>
#include <shellapi.h>
#include <shlobj.h>
#include <exdisp.h>
#include <shlwapi.h>
#include <winhttp.h>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QPlainTextEdit>
#include <QTextBrowser>
#include <QStackedWidget>
#include <QMovie>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QGuiApplication>
#include <QScreen>
#include <QClipboard>
#include <QDesktopServices>
#include <QUrl>
#include <QFileInfo>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileIconProvider>
#include <QDateTime>
#include <QSettings>
#include <QProcess>
#include <QPropertyAnimation>
#include <QBuffer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QPointer>
#include <QApplication>
#include <QStandardPaths>
#include <QCoreApplication>
#include <thread>
#include <cmath>

namespace {
    HHOOK g_qlKeyHook = nullptr;
    HHOOK g_qlMouseHook = nullptr;
    StereoQuickLookEngine* g_qlEnginePtr = nullptr;
    std::atomic<bool> g_qlEnabled{true};
    std::atomic<int>  g_qlHotkeyPreset{0};
    std::atomic<bool> g_qlCloseOutside{true};
    QString g_cachedFfmpeg;
    QString g_cachedFfprobe;
    QString g_cachedFfplay;

    bool isExplorerOrDesktopHwnd(HWND hwnd) {
        if (!hwnd) return false;
        HWND root = GetAncestor(hwnd, GA_ROOT);
        wchar_t cls[128]{};
        GetClassNameW(root ? root : hwnd, cls, 128);
        QString c = QString::fromWCharArray(cls);
        return c == "CabinetWClass" || c == "ExploreWClass" || c == "Progman" || c == "WorkerW";
    }

    bool isEditingTextInForeground() {
        GUITHREADINFO gti{};
        gti.cbSize = sizeof(gti);
        HWND fg = GetForegroundWindow();
        if (!fg) return false;
        DWORD tid = GetWindowThreadProcessId(fg, nullptr);
        if (!GetGUIThreadInfo(tid, &gti) || !gti.hwndFocus) return false;
        wchar_t cls[128]{};
        GetClassNameW(gti.hwndFocus, cls, 128);
        QString c = QString::fromWCharArray(cls).toLower();
        return c.contains("edit") || c.contains("richedit") || c.contains("searchbox");
    }

    LRESULT CALLBACK quickLookKeyHookProc(int nCode, WPARAM wParam, LPARAM lParam) {
        if (nCode == HC_ACTION && g_qlEnginePtr && (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN)) {
            auto* kb = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);
            if (kb && !(kb->flags & LLKHF_INJECTED)) {
                if (g_qlEnabled.load()) {
                    const int preset = g_qlHotkeyPreset.load();
                    if (kb->vkCode == VK_ESCAPE && (g_qlEnginePtr->isPopupVisible() || g_qlEnginePtr->isAudioOverlayActive())) {
                        QMetaObject::invokeMethod(g_qlEnginePtr, []() {
                            StereoQuickLookEngine::instance().closePopup();
                            StereoQuickLookEngine::instance().stopAudioOverlay();
                        }, Qt::QueuedConnection);
                        return 1;
                    }
                    if (preset != 4) {
                        bool altDown   = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
                        bool ctrlDown  = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
                        bool shiftDown = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
                        bool match = false;
                        if (preset == 0 && kb->vkCode == VK_SPACE && !altDown && !ctrlDown && !shiftDown) match = true;
                        else if (preset == 1 && kb->vkCode == VK_SPACE && altDown && !ctrlDown) match = true;
                        else if (preset == 2 && kb->vkCode == VK_F3 && !altDown && !ctrlDown) match = true;
                        else if (preset == 3 && kb->vkCode == 'Q' && ctrlDown && !altDown) match = true;

                        if (match) {
                            if (g_qlEnginePtr->isPopupVisible()) {
                                QMetaObject::invokeMethod(g_qlEnginePtr, []() {
                                    StereoQuickLookEngine::instance().closePopup();
                                }, Qt::QueuedConnection);
                                return 1;
                            }
                            if (g_qlEnginePtr->isAudioOverlayActive()) {
                                QMetaObject::invokeMethod(g_qlEnginePtr, []() {
                                    StereoQuickLookEngine::instance().stopAudioOverlay();
                                }, Qt::QueuedConnection);
                                return 1;
                            }
                            HWND fg = GetForegroundWindow();
                            if (isExplorerOrDesktopHwnd(fg) && !isEditingTextInForeground()) {
                                QMetaObject::invokeMethod(g_qlEnginePtr, []() {
                                    QPoint cur = QCursor::pos();
                                    QString path = StereoQuickLookEngine::queryExplorerSelectedFile(true, cur);
                                    if (!path.isEmpty()) {
                                        StereoQuickLookEngine::instance().previewFileAtCursor(path, cur);
                                    }
                                }, Qt::QueuedConnection);
                                return 1;
                            }
                        }
                    }
                }
            }
        }
        return CallNextHookEx(g_qlKeyHook, nCode, wParam, lParam);
    }

    LRESULT CALLBACK quickLookMouseHookProc(int nCode, WPARAM wParam, LPARAM lParam) {
        if (nCode == HC_ACTION && g_qlEnginePtr && g_qlCloseOutside.load() &&
            (wParam == WM_LBUTTONDOWN || wParam == WM_RBUTTONDOWN || wParam == WM_MBUTTONDOWN)) {
            if (g_qlEnginePtr->isPopupVisible()) {
                qint64 now = QDateTime::currentMSecsSinceEpoch();
                if (now - g_qlEnginePtr->popupOpenedAtMs() > 260) {
                    auto* ms = reinterpret_cast<MSLLHOOKSTRUCT*>(lParam);
                    if (ms) {
                        QPoint pt(ms->pt.x, ms->pt.y);
                        QRect gr = g_qlEnginePtr->popupFrameGeometry();
                        if (!gr.contains(pt)) {
                            QMetaObject::invokeMethod(g_qlEnginePtr, []() {
                                StereoQuickLookEngine::instance().closePopup();
                            }, Qt::QueuedConnection);
                        }
                    }
                }
            }
        }
        return CallNextHookEx(g_qlMouseHook, nCode, wParam, lParam);
    }

    QString formatSizeRu(qint64 bytes) {
        if (bytes >= 1024LL * 1024 * 1024) return QString("%1 ГБ").arg(bytes / (1024.0 * 1024 * 1024), 0, 'f', 2);
        if (bytes >= 1024LL * 1024) return QString("%1 МБ").arg(bytes / (1024.0 * 1024), 0, 'f', 1);
        if (bytes >= 1024LL) return QString("%1 КБ").arg(bytes / 1024.0, 0, 'f', 0);
        return QString("%1 Б").arg(bytes);
    }

    QString formatTimeMs(qint64 ms) {
        if (ms < 0) ms = 0;
        qint64 sec = ms / 1000;
        if (sec >= 3600) {
            return QString("%1:%2:%3").arg(sec / 3600).arg((sec % 3600) / 60, 2, 10, QChar('0')).arg(sec % 60, 2, 10, QChar('0'));
        }
        return QString("%1:%2").arg(sec / 60, 2, 10, QChar('0')).arg(sec % 60, 2, 10, QChar('0'));
    }

    bool isImageExt(const QString& ext) {
        static const QStringList exts = {
            "png", "jpg", "jpeg", "bmp", "webp", "gif", "ico", "tif", "tiff",
            "heic", "heif", "avif", "tga", "psd", "dds", "svg"
        };
        return exts.contains(ext.toLower());
    }
    bool isAudioExt(const QString& ext) {
        static const QStringList exts = {"mp3", "wav", "wma", "m4a", "flac", "ogg", "opus", "aac", "aiff", "alac"};
        return exts.contains(ext.toLower());
    }
    bool isVideoExt(const QString& ext) {
        static const QStringList exts = {"mp4", "avi", "wmv", "mov", "mkv", "webm", "m4v", "flv", "ts", "3gp", "mpeg", "mpg"};
        return exts.contains(ext.toLower());
    }
    bool isArchiveExt(const QString& ext) {
        static const QStringList exts = {"zip", "7z", "tar", "gz", "tgz", "rar"};
        return exts.contains(ext.toLower());
    }
    bool isTextExt(const QString& ext) {
        static const QStringList exts = {
            "txt", "md", "json", "xml", "ini", "log", "csv", "cpp", "h", "hpp", "c", "py",
            "js", "ts", "html", "css", "bat", "ps1", "cfg", "yml", "yaml", "reg", "sql", "cmake", "sh"
        };
        return exts.contains(ext.toLower());
    }

    QString findToolExe(const QString& exeName, const QString& customFfmpegPath) {
        if (!customFfmpegPath.isEmpty()) {
            QFileInfo cfi(customFfmpegPath);
            if (exeName.compare("ffmpeg.exe", Qt::CaseInsensitive) == 0 && cfi.exists()) return cfi.absoluteFilePath();
            QString sibling = cfi.absolutePath() + "/" + exeName;
            if (QFileInfo::exists(sibling)) return QDir::toNativeSeparators(sibling);
        }
        QString inPath = QStandardPaths::findExecutable(exeName);
        if (!inPath.isEmpty() && QFileInfo::exists(inPath)) return QDir::toNativeSeparators(inPath);

        const QString appDir = QCoreApplication::applicationDirPath();
        const QString local = qEnvironmentVariable("LOCALAPPDATA");
        const QStringList directCandidates = {
            appDir + "/bin/" + exeName,
            appDir + "/" + exeName,
            "C:/ffmpeg/bin/" + exeName,
            "C:/Program Files/ffmpeg/bin/" + exeName,
            "C:/Program Files/digiKam/" + exeName,
            "C:/Program Files/Softdeluxe/Free Download Manager/" + exeName
        };
        for (const QString& c : directCandidates) {
            if (QFileInfo::exists(c)) return QDir::toNativeSeparators(c);
        }

        // Поиск в WinGet, Hermes и пользовательских папках на дисках
        auto scanSub = [&](const QString& rootDir, int maxDepth) -> QString {
            QDir root(rootDir);
            if (!root.exists()) return {};
            QList<QPair<QString, int>> queue = {{rootDir, 0}};
            while (!queue.isEmpty()) {
                auto [cur, depth] = queue.takeFirst();
                QString direct = cur + "/" + exeName;
                if (QFileInfo::exists(direct)) return QDir::toNativeSeparators(direct);
                if (depth >= maxDepth) continue;
                QDir d(cur);
                const auto subs = d.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
                for (const auto& s : subs) {
                    QString nm = s.fileName().toLower();
                    if (depth == 0 && rootDir.contains("WinGet", Qt::CaseInsensitive) && !nm.contains("ffmpeg")) continue;
                    queue.append({s.absoluteFilePath(), depth + 1});
                }
            }
            return {};
        };

        const QStringList rootsToScan = {
            local + "/Microsoft/WinGet/Packages",
            local + "/hermes/tools",
            "E:/Мои приложения",
            "D:/ffmpeg",
            "E:/ffmpeg"
        };
        for (const QString& r : rootsToScan) {
            QString found = scanSub(r, 3);
            if (!found.isEmpty()) return found;
        }
        return {};
    }

    QByteArray runProcessCapture(const QString& exe, const QStringList& args, int timeoutMs = 15000) {
        if (exe.isEmpty()) return {};
        QProcess proc;
        proc.start(exe, args);
        if (!proc.waitForStarted(4000)) return {};
        if (!proc.waitForFinished(timeoutMs)) {
            proc.kill();
            proc.waitForFinished(1500);
            return {};
        }
        return proc.readAllStandardOutput();
    }

    QImage decodeImageViaFfmpeg(const QString& filePath) {
        QString ff = StereoQuickLookEngine::findFfmpegPath();
        if (ff.isEmpty()) return {};
        QByteArray png = runProcessCapture(ff, {
            "-hide_banner", "-loglevel", "error",
            "-i", filePath, "-frames:v", "1",
            "-f", "image2pipe", "-vcodec", "png", "-"
        }, 12000);
        if (png.isEmpty()) return {};
        QImage img;
        img.loadFromData(png, "PNG");
        return img;
    }

    struct MediaProbeInfo {
        qint64 durationMs = 0;
        int width = 0;
        int height = 0;
        QString videoCodec;
        QString audioCodec;
        QString fpsText;
        QString bitrateText;
        QString artist;
        QString title;
        QString album;
    };

    MediaProbeInfo probeMediaViaFfprobe(const QString& filePath) {
        MediaProbeInfo info;
        QString fp = StereoQuickLookEngine::findFfprobePath();
        if (fp.isEmpty()) return info;
        QByteArray raw = runProcessCapture(fp, {
            "-v", "quiet", "-print_format", "json", "-show_format", "-show_streams", filePath
        }, 8000);
        if (raw.isEmpty()) return info;
        QJsonDocument doc = QJsonDocument::fromJson(raw);
        QJsonObject root = doc.object();
        QJsonObject fmt = root["format"].toObject();
        double durSec = fmt["duration"].toString().toDouble();
        if (durSec > 0.0) info.durationMs = static_cast<qint64>(durSec * 1000.0);
        qint64 br = fmt["bit_rate"].toString().toLongLong();
        if (br > 0) info.bitrateText = QString("%1 кбит/с").arg(br / 1000);
        QJsonObject tags = fmt["tags"].toObject();
        info.artist = tags["artist"].toString(tags["ARTIST"].toString());
        info.title  = tags["title"].toString(tags["TITLE"].toString());
        info.album  = tags["album"].toString(tags["ALBUM"].toString());

        const QJsonArray streams = root["streams"].toArray();
        for (const auto& sv : streams) {
            QJsonObject s = sv.toObject();
            QString ct = s["codec_type"].toString();
            if (ct == "video" && info.videoCodec.isEmpty()) {
                info.videoCodec = s["codec_name"].toString().toUpper();
                info.width = s["width"].toInt();
                info.height = s["height"].toInt();
                QString fr = s["avg_frame_rate"].toString();
                if (fr.contains('/')) {
                    auto parts = fr.split('/');
                    double den = parts.value(1).toDouble();
                    if (den > 0) info.fpsText = QString::number(parts.value(0).toDouble() / den, 'f', 1) + " FPS";
                }
            } else if (ct == "audio" && info.audioCodec.isEmpty()) {
                info.audioCodec = s["codec_name"].toString().toUpper();
            }
        }
        return info;
    }

    QImage extractVideoFrameFfmpeg(const QString& filePath, qint64 posMs, int maxWidth = 840) {
        QString ff = StereoQuickLookEngine::findFfmpegPath();
        if (ff.isEmpty()) return {};
        QString ss = QString::number(qMax<qint64>(0, posMs) / 1000.0, 'f', 2);
        QByteArray png = runProcessCapture(ff, {
            "-hide_banner", "-loglevel", "error",
            "-ss", ss, "-i", filePath,
            "-frames:v", "1",
            "-vf", QString("scale='min(%1,iw)':-2").arg(maxWidth),
            "-f", "image2pipe", "-vcodec", "png", "-"
        }, 9000);
        if (png.isEmpty()) return {};
        QImage img;
        img.loadFromData(png, "PNG");
        return img;
    }

    QImage extractAudioVisualFfmpeg(const QString& filePath, bool wantWaveform) {
        QString ff = StereoQuickLookEngine::findFfmpegPath();
        if (ff.isEmpty()) return {};
        // 1. Пробуем вытащить встроенную обложку альбома
        QByteArray cover = runProcessCapture(ff, {
            "-hide_banner", "-loglevel", "error",
            "-i", filePath, "-an", "-vcodec", "png", "-frames:v", "1",
            "-f", "image2pipe", "-"
        }, 5000);
        if (!cover.isEmpty()) {
            QImage img;
            if (img.loadFromData(cover, "PNG") && !img.isNull()) return img;
        }
        if (!wantWaveform) return {};
        // 2. Генерируем стильную волну Windows 11 Fluent (#60CDFF)
        QByteArray wave = runProcessCapture(ff, {
            "-hide_banner", "-loglevel", "error",
            "-i", filePath, "-t", "120",
            "-filter_complex", "aformat=channel_layouts=mono,showwavespic=s=660x180:colors=#60CDFF",
            "-frames:v", "1", "-f", "image2pipe", "-vcodec", "png", "-"
        }, 10000);
        if (!wave.isEmpty()) {
            QImage img;
            if (img.loadFromData(wave, "PNG") && !img.isNull()) return img;
        }
        return {};
    }

    QString decodeAudioToTempWav(const QString& filePath) {
        QString ff = StereoQuickLookEngine::findFfmpegPath();
        if (ff.isEmpty()) return {};
        QString tmpDir = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + "/StereoQuickLook";
        QDir().mkpath(tmpDir);
        QString outWav = QDir::toNativeSeparators(tmpDir + QString("/ql_%1.wav").arg(QDateTime::currentMSecsSinceEpoch() % 1000000));
        QProcess proc;
        proc.start(ff, {
            "-hide_banner", "-loglevel", "error", "-y",
            "-i", filePath, "-vn", "-ac", "2", "-ar", "44100", "-acodec", "pcm_s16le", outWav
        });
        if (!proc.waitForStarted(4000)) return {};
        if (!proc.waitForFinished(20000)) { proc.kill(); proc.waitForFinished(1500); return {}; }
        return (QFileInfo::exists(outWav) && QFileInfo(outWav).size() > 128) ? outWav : QString();
    }

    QString callVisionAi(const QImage& img, const QString& filePath) {
        QImage scaled = img.scaled(768, 768, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        QByteArray jpegBytes;
        QBuffer buf(&jpegBytes);
        buf.open(QIODevice::WriteOnly);
        scaled.save(&buf, "JPEG", 82);
        QString b64 = QString::fromLatin1(jpegBytes.toBase64());

        QSettings st("StereoTipLab", "StereoTweaker");
        QString apiUrl = st.value("AiCloud/Url").toString().trimmed();
        QString apiKey = st.value("AiCloud/Key").toString().trimmed();
        QString apiModel = st.value("AiCloud/Model").toString().trimmed();

        auto postJsonWinHttp = [](const QString& urlStr, const QByteArray& body, const QString& bearerKey, int timeoutMs) -> QString {
            QUrl u(urlStr);
            if (!u.isValid() || u.host().isEmpty()) return {};
            HINTERNET hSess = WinHttpOpen(L"StereoQuickLook/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
            if (!hSess) return {};
            WinHttpSetTimeouts(hSess, 6000, 6000, timeoutMs, timeoutMs);
            INTERNET_PORT port = static_cast<INTERNET_PORT>(u.port(u.scheme() == "https" ? 443 : 80));
            HINTERNET hConn = WinHttpConnect(hSess, u.host().toStdWString().c_str(), port, 0);
            if (!hConn) { WinHttpCloseHandle(hSess); return {}; }
            QString path = u.path();
            if (path.isEmpty()) path = "/";
            if (u.hasQuery()) path += "?" + u.query();
            DWORD flags = (u.scheme() == "https") ? WINHTTP_FLAG_SECURE : 0;
            HINTERNET hReq = WinHttpOpenRequest(hConn, L"POST", path.toStdWString().c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
            if (!hReq) { WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess); return {}; }
            std::wstring hdrs = L"Content-Type: application/json\r\n";
            if (!bearerKey.isEmpty()) hdrs += L"Authorization: Bearer " + bearerKey.toStdWString() + L"\r\n";
            QByteArray resp;
            if (WinHttpSendRequest(hReq, hdrs.c_str(), -1L, const_cast<char*>(body.data()), static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0) &&
                WinHttpReceiveResponse(hReq, nullptr)) {
                DWORD avail = 0;
                while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
                    QByteArray chunk(static_cast<int>(avail), 0);
                    DWORD rd = 0;
                    if (WinHttpReadData(hReq, chunk.data(), avail, &rd) && rd > 0) resp.append(chunk.constData(), static_cast<int>(rd));
                }
            }
            WinHttpCloseHandle(hReq);
            WinHttpCloseHandle(hConn);
            WinHttpCloseHandle(hSess);
            return QString::fromUtf8(resp);
        };

        if (!apiUrl.isEmpty() && !apiKey.isEmpty()) {
            QJsonObject textPart{{"type", "text"}, {"text", "Подробно опиши это изображение на русском языке: что на нём изображено, детали, цвета, текст (если есть)."}};
            QJsonObject imgPart{{"type", "image_url"}, {"image_url", QJsonObject{{"url", "data:image/jpeg;base64," + b64}}}};
            QJsonObject msg{{"role", "user"}, {"content", QJsonArray{textPart, imgPart}}};
            QJsonObject req{{"model", apiModel.isEmpty() ? "gpt-4o-mini" : apiModel}, {"messages", QJsonArray{msg}}, {"max_tokens", 420}};
            QString raw = postJsonWinHttp(apiUrl, QJsonDocument(req).toJson(QJsonDocument::Compact), apiKey, 25000);
            QJsonDocument doc = QJsonDocument::fromJson(raw.toUtf8());
            QString txt = doc.object()["choices"].toArray().first().toObject()["message"].toObject()["content"].toString().trimmed();
            if (!txt.isEmpty()) return txt;
        }
        {
            QJsonObject req{
                {"model", "llava"},
                {"prompt", "Опиши подробно на русском языке, что изображено на этой картинке."},
                {"images", QJsonArray{b64}},
                {"stream", false}
            };
            QString raw = postJsonWinHttp("http://127.0.0.1:11434/api/generate", QJsonDocument(req).toJson(QJsonDocument::Compact), {}, 20000);
            QJsonDocument doc = QJsonDocument::fromJson(raw.toUtf8());
            QString txt = doc.object()["response"].toString().trimmed();
            if (!txt.isEmpty()) return txt;
        }

        qint64 sumR = 0, sumG = 0, sumB = 0, cnt = 0;
        QImage small = img.scaled(48, 48, Qt::IgnoreAspectRatio, Qt::FastTransformation).convertToFormat(QImage::Format_RGB32);
        for (int y = 0; y < small.height(); ++y) {
            for (int x = 0; x < small.width(); ++x) {
                QColor c = small.pixelColor(x, y);
                sumR += c.red(); sumG += c.green(); sumB += c.blue(); ++cnt;
            }
        }
        int avgR = cnt ? int(sumR / cnt) : 0;
        int avgG = cnt ? int(sumG / cnt) : 0;
        int avgB = cnt ? int(sumB / cnt) : 0;
        int lum = (avgR * 299 + avgG * 587 + avgB * 114) / 1000;
        QString tone = (lum < 75) ? "тёмная" : (lum > 180 ? "светлая" : "сбалансированная");
        QString orient = (img.width() > img.height()) ? "альбомная (горизонтальная)" : (img.height() > img.width() ? "портретная (вертикальная)" : "квадратная");
        QFileInfo fi(filePath);
        return QString(
            "📷 Локальный анализ изображения «%1»:\n"
            "• Разрешение: %2 × %3 px (%4)\n"
            "• Освещённость: %5 (средний цвет RGB %6, %7, %8)\n"
            "• Размер файла: %9\n\n"
            "💡 Для полного ИИ-описания объектов и текста подключите Vision-модель в «Stereo Agent → Модели» или локальную Ollama (llava)."
        ).arg(fi.fileName()).arg(img.width()).arg(img.height()).arg(orient, tone).arg(avgR).arg(avgG).arg(avgB).arg(formatSizeRu(fi.size()));
    }
}

// ============================================================
// QuickLookImageCanvas
// ============================================================
QuickLookImageCanvas::QuickLookImageCanvas(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setMinimumHeight(260);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void QuickLookImageCanvas::setImagePath(const QString& path) {
    if (m_movie) { m_movie->stop(); delete m_movie; m_movie = nullptr; }
    m_rotDeg = 0;
    m_zoom = 1.0;
    m_origImg = QImage();

    if (path.endsWith(".gif", Qt::CaseInsensitive)) {
        m_movie = new QMovie(path, QByteArray(), this);
        if (m_movie->isValid()) {
            connect(m_movie, &QMovie::frameChanged, this, [this]() { update(); });
            m_movie->start();
            update();
            return;
        }
        delete m_movie; m_movie = nullptr;
    }
    if (!m_origImg.load(path)) {
        // Фолбэк через FFmpeg (HEIC, AVIF, PSD, TGA, WebP и т.д.)
        auto st = StereoQuickLookEngine::loadSettings();
        if (st.useFfmpegForImages) {
            m_origImg = decodeImageViaFfmpeg(path);
        }
    }
    update();
}

void QuickLookImageCanvas::setDirectImage(const QImage& img) {
    if (m_movie) { m_movie->stop(); delete m_movie; m_movie = nullptr; }
    m_rotDeg = 0;
    m_zoom = 1.0;
    m_origImg = img;
    update();
}

void QuickLookImageCanvas::rotateBy(int deltaDeg) {
    m_rotDeg = (m_rotDeg + deltaDeg) % 360;
    if (m_rotDeg < 0) m_rotDeg += 360;
    update();
}

void QuickLookImageCanvas::setLoupeEnabled(bool on) {
    m_loupeOn = on;
    setCursor(on ? Qt::CrossCursor : Qt::ArrowCursor);
    update();
}

void QuickLookImageCanvas::resetZoom() {
    m_zoom = 1.0;
    update();
}

void QuickLookImageCanvas::adjustZoom(double factor) {
    m_zoom = qBound(0.35, m_zoom * factor, 4.5);
    update();
}

QImage QuickLookImageCanvas::currentRenderedImage() const {
    QImage base = m_movie ? m_movie->currentImage() : m_origImg;
    if (base.isNull() || m_rotDeg == 0) return base;
    QTransform tr;
    tr.rotate(m_rotDeg);
    return base.transformed(tr, Qt::SmoothTransformation);
}

void QuickLookImageCanvas::mouseMoveEvent(QMouseEvent* event) {
    m_mouseInside = true;
    m_mousePos = event->pos();
    if (m_loupeOn) update();
    QWidget::mouseMoveEvent(event);
}

void QuickLookImageCanvas::leaveEvent(QEvent* event) {
    m_mouseInside = false;
    if (m_loupeOn) update();
    QWidget::leaveEvent(event);
}

void QuickLookImageCanvas::wheelEvent(QWheelEvent* event) {
    if (event->angleDelta().y() > 0) adjustZoom(1.15);
    else if (event->angleDelta().y() < 0) adjustZoom(1.0 / 1.15);
    event->accept();
}

void QuickLookImageCanvas::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.fillRect(rect(), QColor("#181818"));

    QImage img = currentRenderedImage();
    if (img.isNull()) {
        p.setPen(QColor(255, 255, 255, 140));
        p.drawText(rect(), Qt::AlignCenter, "Не удалось загрузить изображение");
        return;
    }

    QSizeF fitSz = QSizeF(img.size()).scaled(rect().size() - QSize(12, 12), Qt::KeepAspectRatio);
    QSizeF drawSz = fitSz * m_zoom;
    QRectF targetRect((width() - drawSz.width()) / 2.0, (height() - drawSz.height()) / 2.0, drawSz.width(), drawSz.height());
    p.drawImage(targetRect, img);

    if (m_loupeOn && m_mouseInside && targetRect.contains(m_mousePos)) {
        const double r = 72.0;
        const double mag = 2.8;
        double u = (m_mousePos.x() - targetRect.left()) / targetRect.width();
        double v = (m_mousePos.y() - targetRect.top()) / targetRect.height();
        double srcW = (r * 2.0 / mag) * (img.width() / targetRect.width());
        double srcH = (r * 2.0 / mag) * (img.height() / targetRect.height());
        QRectF srcRect(u * img.width() - srcW / 2.0, v * img.height() - srcH / 2.0, srcW, srcH);
        QRectF loupeRect(m_mousePos.x() - r, m_mousePos.y() - r, r * 2.0, r * 2.0);

        p.save();
        QPainterPath clip;
        clip.addEllipse(loupeRect);
        p.setClipPath(clip);
        p.fillRect(loupeRect, QColor("#141414"));
        p.drawImage(loupeRect, img, srcRect);
        p.restore();

        p.setPen(QPen(QColor("#60CDFF"), 2.0));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(loupeRect);
    }
}

// ============================================================
// StereoQuickLookPopup (Windows 11 Fluent 2 + FFmpeg)
// ============================================================
StereoQuickLookPopup::StereoQuickLookPopup(QWidget* parent)
    : QWidget(parent, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool) {
    setAttribute(Qt::WA_TranslucentBackground);
    setFocusPolicy(Qt::StrongFocus);
    resize(720, 540);
    setupUi();
    Win11Backdrop::applyToWidget(this, Win11Backdrop::Material::Acrylic, true);
}

StereoQuickLookPopup::~StereoQuickLookPopup() {
    stopMedia();
}

void StereoQuickLookPopup::setupUi() {
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(6, 6, 6, 6);

    auto* card = new QFrame(this);
    card->setObjectName("QuickLookCard");
    card->setStyleSheet(
        "QFrame#QuickLookCard{background:rgba(32,32,32,0.95);border:1px solid rgba(255,255,255,0.11);border-radius:12px;}"
        "QPushButton{background:rgba(255,255,255,0.06);color:#F3F3F3;border:1px solid rgba(255,255,255,0.09);border-radius:6px;padding:5px 10px;font-family:'Segoe UI Variable','Segoe UI',sans-serif;font-size:11.5px;font-weight:500;}"
        "QPushButton:hover{background:rgba(255,255,255,0.11);border-color:rgba(255,255,255,0.18);}"
        "QPushButton:pressed{background:rgba(255,255,255,0.04);}"
        "QPushButton:checked{background:rgba(96,205,255,0.22);color:#FFFFFF;border-color:#60CDFF;}"
    );
    auto* vl = new QVBoxLayout(card);
    vl->setContentsMargins(14, 12, 14, 10);
    vl->setSpacing(9);

    // Шапка Windows 11
    auto* head = new QHBoxLayout();
    head->setSpacing(8);
    auto* badge = new QLabel("Stereo Quick Look", card);
    badge->setStyleSheet("color:#60CDFF;font-size:11px;font-weight:600;background:rgba(96,205,255,0.14);border:1px solid rgba(96,205,255,0.28);border-radius:5px;padding:2px 8px;");
    m_headerTitle = new QLabel("Файл", card);
    m_headerTitle->setStyleSheet("color:#FFFFFF;font-size:13.5px;font-weight:600;background:transparent;");
    m_headerMeta = new QLabel("", card);
    m_headerMeta->setStyleSheet("color:rgba(255,255,255,0.62);font-size:11px;background:transparent;");
    auto* openBtn = new QPushButton("Открыть", card);
    openBtn->setStyleSheet("QPushButton{background:#60CDFF;color:#000000;border:none;border-radius:6px;padding:5px 12px;font-weight:600;}QPushButton:hover{background:#7CD6FF;}");
    auto* dirBtn = new QPushButton("Папка", card);
    auto* closeBtn = new QPushButton("✕", card);
    closeBtn->setFixedSize(30, 26);
    closeBtn->setStyleSheet("QPushButton{background:transparent;color:rgba(255,255,255,0.78);border:none;border-radius:6px;font-size:12px;}QPushButton:hover{background:#C42B1C;color:#FFFFFF;}");

    connect(openBtn, &QPushButton::clicked, this, [this]() {
        if (!m_filePath.isEmpty()) QDesktopServices::openUrl(QUrl::fromLocalFile(m_filePath));
    });
    connect(dirBtn, &QPushButton::clicked, this, [this]() {
        if (!m_filePath.isEmpty()) QProcess::startDetached("explorer.exe", {"/select,", QDir::toNativeSeparators(m_filePath)});
    });
    connect(closeBtn, &QPushButton::clicked, this, &StereoQuickLookPopup::closeWithAnimation);

    head->addWidget(badge);
    head->addWidget(m_headerTitle, 1);
    head->addWidget(m_headerMeta);
    head->addWidget(openBtn);
    head->addWidget(dirBtn);
    head->addWidget(closeBtn);
    vl->addLayout(head);

    m_stack = new QStackedWidget(card);

    // === Страница 0: Фото + инструменты ===
    auto* imgPage = new QWidget(m_stack);
    auto* il = new QVBoxLayout(imgPage);
    il->setContentsMargins(0, 0, 0, 0);
    il->setSpacing(7);

    m_imgCanvas = new QuickLookImageCanvas(imgPage);
    il->addWidget(m_imgCanvas, 1);

    m_aiResultBox = new QTextBrowser(imgPage);
    m_aiResultBox->setMaximumHeight(112);
    m_aiResultBox->setVisible(false);
    m_aiResultBox->setStyleSheet("QTextBrowser{background:#272727;color:#F3F3F3;border:1px solid rgba(255,255,255,0.10);border-radius:8px;padding:8px;font-size:11.5px;}");
    il->addWidget(m_aiResultBox);

    auto* imgTools = new QHBoxLayout();
    imgTools->setSpacing(6);
    m_prevImgBtn = new QPushButton("‹ Пред.", imgPage);
    m_nextImgBtn = new QPushButton("След. ›", imgPage);
    auto* rotLBtn = new QPushButton("↺ -90°", imgPage);
    auto* rotRBtn = new QPushButton("↻ +90°", imgPage);
    m_loupeBtn = new QPushButton("🔍 Лупа", imgPage);
    m_loupeBtn->setCheckable(true);
    auto* copyImgBtn = new QPushButton("📋 Копировать", imgPage);
    auto* editPhotosBtn = new QPushButton("✏ Изменить (Фото)", imgPage);
    editPhotosBtn->setToolTip("Открыть в приложении «Фотографии Windows 11»");
    m_aiVisionBtn = new QPushButton("🤖 Распознать ИИ", imgPage);
    m_aiVisionBtn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.16);color:#60CDFF;border:1px solid rgba(96,205,255,0.40);border-radius:6px;padding:5px 10px;font-weight:600;}QPushButton:hover{background:rgba(96,205,255,0.28);color:#FFFFFF;}");

    connect(m_prevImgBtn, &QPushButton::clicked, this, [this]() { stepSiblingImage(-1); });
    connect(m_nextImgBtn, &QPushButton::clicked, this, [this]() { stepSiblingImage(+1); });
    connect(rotLBtn, &QPushButton::clicked, this, [this]() { m_imgCanvas->rotateBy(-90); });
    connect(rotRBtn, &QPushButton::clicked, this, [this]() { m_imgCanvas->rotateBy(+90); });
    connect(m_loupeBtn, &QPushButton::clicked, this, [this](bool on) { m_imgCanvas->setLoupeEnabled(on); });
    connect(copyImgBtn, &QPushButton::clicked, this, [this]() {
        QImage im = m_imgCanvas->currentRenderedImage();
        if (!im.isNull()) {
            QApplication::clipboard()->setImage(im);
            m_statusLbl->setText("✓ Изображение скопировано в буфер обмена.");
        }
    });
    connect(editPhotosBtn, &QPushButton::clicked, this, &StereoQuickLookPopup::openInWin11PhotosEdit);
    connect(m_aiVisionBtn, &QPushButton::clicked, this, &StereoQuickLookPopup::recognizeImageWithAi);

    imgTools->addWidget(m_prevImgBtn);
    imgTools->addWidget(m_nextImgBtn);
    imgTools->addWidget(rotLBtn);
    imgTools->addWidget(rotRBtn);
    imgTools->addWidget(m_loupeBtn);
    imgTools->addWidget(copyImgBtn);
    imgTools->addStretch();
    imgTools->addWidget(editPhotosBtn);
    imgTools->addWidget(m_aiVisionBtn);
    il->addLayout(imgTools);
    m_stack->addWidget(imgPage);

    // === Страница 1: Аудио и Видео (FFmpeg + FFprobe + перемотка) ===
    auto* mediaPage = new QWidget(m_stack);
    auto* ml = new QVBoxLayout(mediaPage);
    ml->setContentsMargins(0, 0, 0, 0);
    ml->setSpacing(8);

    m_mediaPreviewLbl = new QLabel("🎬 Загрузка медиа через FFmpeg…", mediaPage);
    m_mediaPreviewLbl->setMinimumHeight(280);
    m_mediaPreviewLbl->setAlignment(Qt::AlignCenter);
    m_mediaPreviewLbl->setStyleSheet("QLabel{background:#181818;color:rgba(255,255,255,0.75);border:1px solid rgba(255,255,255,0.08);border-radius:8px;font-size:13px;}");
    ml->addWidget(m_mediaPreviewLbl, 1);

    m_mediaInfoLbl = new QLabel("", mediaPage);
    m_mediaInfoLbl->setStyleSheet("color:rgba(255,255,255,0.68);font-size:11px;background:transparent;");
    ml->addWidget(m_mediaInfoLbl);

    auto* seekRow = new QHBoxLayout();
    seekRow->setSpacing(6);
    m_playPauseBtn = new QPushButton("▶", mediaPage);
    m_playPauseBtn->setFixedWidth(36);
    auto* back10Btn = new QPushButton("-10с", mediaPage);
    auto* fwd10Btn  = new QPushButton("+10с", mediaPage);
    m_seekSlider = new QSlider(Qt::Horizontal, mediaPage);
    m_seekSlider->setRange(0, 1000);
    m_seekSlider->setStyleSheet("QSlider::groove:horizontal{height:4px;background:rgba(255,255,255,0.18);border-radius:2px;}QSlider::sub-page:horizontal{background:#60CDFF;border-radius:2px;}QSlider::handle:horizontal{background:#FFFFFF;border:2px solid #60CDFF;width:14px;height:14px;margin:-6px 0;border-radius:8px;}");
    m_timeLbl = new QLabel("00:00 / 00:00", mediaPage);
    m_timeLbl->setStyleSheet("color:#F3F3F3;font-size:11.5px;font-family:'Consolas',monospace;");
    m_volSlider = new QSlider(Qt::Horizontal, mediaPage);
    m_volSlider->setRange(0, 1000);
    m_volSlider->setValue(StereoQuickLookEngine::loadSettings().defaultVolume * 10);
    m_volSlider->setFixedWidth(74);

    connect(m_playPauseBtn, &QPushButton::clicked, this, &StereoQuickLookPopup::togglePlayPause);
    connect(back10Btn, &QPushButton::clicked, this, [this]() {
        seekMediaMs(qMax<qint64>(0, m_currentPosMs - 10000));
    });
    connect(fwd10Btn, &QPushButton::clicked, this, [this]() {
        seekMediaMs(qMin(m_mediaDurationMs > 0 ? m_mediaDurationMs : m_currentPosMs + 10000, m_currentPosMs + 10000));
    });
    connect(m_seekSlider, &QSlider::sliderPressed, this, [this]() { m_seekingByUser = true; });
    connect(m_seekSlider, &QSlider::sliderReleased, this, [this]() {
        m_seekingByUser = false;
        if (m_mediaDurationMs > 0) seekMediaMs((m_mediaDurationMs * m_seekSlider->value()) / 1000);
    });
    connect(m_volSlider, &QSlider::valueChanged, this, [this](int v) {
        if (!m_mciAlias.isEmpty()) {
            QString cmd = QString("setaudio %1 volume to %2").arg(m_mciAlias).arg(v);
            mciSendStringW(cmd.toStdWString().c_str(), nullptr, 0, nullptr);
        }
    });

    seekRow->addWidget(m_playPauseBtn);
    seekRow->addWidget(back10Btn);
    seekRow->addWidget(fwd10Btn);
    seekRow->addWidget(m_seekSlider, 1);
    seekRow->addWidget(m_timeLbl);
    seekRow->addWidget(new QLabel("🔊", mediaPage));
    seekRow->addWidget(m_volSlider);
    ml->addLayout(seekRow);

    auto* mediaActions = new QHBoxLayout();
    mediaActions->setSpacing(6);
    m_snapFrameBtn = new QPushButton("📸 Снять кадр PNG", mediaPage);
    m_convMp3Btn   = new QPushButton("🎵 Извлечь MP3", mediaPage);
    m_convGifBtn   = new QPushButton("🎞 Сделать GIF (5с)", mediaPage);
    m_ffplayBtn    = new QPushButton("▶ Полный плеер (FFplay)", mediaPage);
    connect(m_snapFrameBtn, &QPushButton::clicked, this, &StereoQuickLookPopup::saveCurrentVideoFrame);
    connect(m_convMp3Btn, &QPushButton::clicked, this, [this]() { quickConvertMedia("mp3"); });
    connect(m_convGifBtn, &QPushButton::clicked, this, [this]() { quickConvertMedia("gif"); });
    connect(m_ffplayBtn, &QPushButton::clicked, this, [this]() {
        QString fp = StereoQuickLookEngine::findFfplayPath();
        if (!fp.isEmpty() && !m_filePath.isEmpty()) {
            stopMedia();
            QProcess::startDetached(fp, {"-autoexit", "-window_title", "Stereo Quick Look — " + QFileInfo(m_filePath).fileName(), m_filePath});
        }
    });
    mediaActions->addWidget(m_snapFrameBtn);
    mediaActions->addWidget(m_convMp3Btn);
    mediaActions->addWidget(m_convGifBtn);
    mediaActions->addStretch();
    mediaActions->addWidget(m_ffplayBtn);
    ml->addLayout(mediaActions);
    m_stack->addWidget(mediaPage);

    // === Страница 2: Текст / Код / Архивы ===
    auto* txtPage = new QWidget(m_stack);
    auto* tl = new QVBoxLayout(txtPage);
    tl->setContentsMargins(0, 0, 0, 0);
    tl->setSpacing(6);
    m_textEdit = new QPlainTextEdit(txtPage);
    m_textEdit->setReadOnly(true);
    m_textEdit->setStyleSheet("QPlainTextEdit{background:#1B1B1B;color:#F3F3F3;border:1px solid rgba(255,255,255,0.09);border-radius:8px;padding:8px;font-family:'Cascadia Mono','Consolas',monospace;font-size:12px;}");
    auto* txtBtns = new QHBoxLayout();
    auto* copyTxtBtn = new QPushButton("📋 Копировать текст", txtPage);
    auto* copyPathBtn = new QPushButton("🔗 Копировать путь", txtPage);
    connect(copyTxtBtn, &QPushButton::clicked, this, [this]() {
        QApplication::clipboard()->setText(m_textEdit->toPlainText());
        m_statusLbl->setText("✓ Текст скопирован в буфер обмена.");
    });
    connect(copyPathBtn, &QPushButton::clicked, this, [this]() {
        QApplication::clipboard()->setText(m_filePath);
        m_statusLbl->setText("✓ Путь к файлу скопирован.");
    });
    txtBtns->addWidget(copyTxtBtn);
    txtBtns->addWidget(copyPathBtn);
    txtBtns->addStretch();
    tl->addWidget(m_textEdit, 1);
    tl->addLayout(txtBtns);
    m_stack->addWidget(txtPage);

    // === Страница 3: Прочие файлы и папки ===
    auto* otherPage = new QWidget(m_stack);
    auto* ol = new QVBoxLayout(otherPage);
    m_otherIconLbl = new QLabel(otherPage);
    m_otherIconLbl->setAlignment(Qt::AlignCenter);
    m_otherInfoLbl = new QLabel(otherPage);
    m_otherInfoLbl->setWordWrap(true);
    m_otherInfoLbl->setAlignment(Qt::AlignCenter);
    m_otherInfoLbl->setStyleSheet("color:#F3F3F3;font-size:12.5px;");
    ol->addStretch();
    ol->addWidget(m_otherIconLbl);
    ol->addWidget(m_otherInfoLbl);
    ol->addStretch();
    m_stack->addWidget(otherPage);

    vl->addWidget(m_stack, 1);

    m_statusLbl = new QLabel("Esc / Пробел — закрыть предпросмотр", card);
    m_statusLbl->setStyleSheet("color:rgba(255,255,255,0.52);font-size:10.5px;");
    vl->addWidget(m_statusLbl);

    outer->addWidget(card);

    m_mediaTimer = new QTimer(this);
    m_mediaTimer->setInterval(250);
    connect(m_mediaTimer, &QTimer::timeout, this, &StereoQuickLookPopup::updateMediaTick);
}

void StereoQuickLookPopup::openForFile(const QString& filePath, const QPoint& anchorPos) {
    m_filePath = QDir::toNativeSeparators(filePath);
    loadCurrentFile();

    QScreen* scr = QGuiApplication::screenAt(anchorPos);
    if (!scr) scr = QGuiApplication::primaryScreen();
    QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);

    auto st = StereoQuickLookEngine::loadSettings();
    QSize targetSz = (st.windowSizePreset == 0) ? QSize(580, 440)
                   : (st.windowSizePreset == 2) ? QSize(900, 660)
                                                : QSize(720, 540);
    int tx = qBound(avail.left() + 14, anchorPos.x() + 18, avail.right() - targetSz.width() - 14);
    int ty = qBound(avail.top() + 14, anchorPos.y() - targetSz.height() / 2, avail.bottom() - targetSz.height() - 14);
    QRect endRect(tx, ty, targetSz.width(), targetSz.height());
    QRect startRect(anchorPos.x() - 24, anchorPos.y() - 24, 48, 48);

    m_openedAtMs = QDateTime::currentMSecsSinceEpoch();
    setGeometry(startRect);
    setWindowOpacity(0.0);
    show();
    raise();
    activateWindow();

    auto* geoAnim = new QPropertyAnimation(this, "geometry", this);
    geoAnim->setDuration(220);
    geoAnim->setStartValue(startRect);
    geoAnim->setEndValue(endRect);
    geoAnim->setEasingCurve(QEasingCurve::OutCubic);
    geoAnim->start(QAbstractAnimation::DeleteWhenStopped);

    auto* opAnim = new QPropertyAnimation(this, "windowOpacity", this);
    opAnim->setDuration(180);
    opAnim->setStartValue(0.0);
    opAnim->setEndValue(1.0);
    opAnim->start(QAbstractAnimation::DeleteWhenStopped);
}

void StereoQuickLookPopup::closeWithAnimation() {
    stopMedia();
    hide();
    emit popupClosed();
}

void StereoQuickLookPopup::closeEvent(QCloseEvent* event) {
    stopMedia();
    emit popupClosed();
    QWidget::closeEvent(event);
}

void StereoQuickLookPopup::changeEvent(QEvent* event) {
    if (event && event->type() == QEvent::ActivationChange && isVisible() && !isActiveWindow()) {
        if (g_qlCloseOutside.load() && (QDateTime::currentMSecsSinceEpoch() - m_openedAtMs > 320)) {
            closeWithAnimation();
        }
    }
    QWidget::changeEvent(event);
}

void StereoQuickLookPopup::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape || event->key() == Qt::Key_Space) {
        closeWithAnimation();
        event->accept();
        return;
    }
    if (m_stack->currentIndex() == 0) {
        if (event->key() == Qt::Key_Left) { stepSiblingImage(-1); event->accept(); return; }
        if (event->key() == Qt::Key_Right) { stepSiblingImage(+1); event->accept(); return; }
    } else if (m_stack->currentIndex() == 1) {
        if (event->key() == Qt::Key_Left) { seekMediaMs(qMax<qint64>(0, m_currentPosMs - 5000)); event->accept(); return; }
        if (event->key() == Qt::Key_Right) { seekMediaMs(qMin(m_mediaDurationMs, m_currentPosMs + 5000)); event->accept(); return; }
    }
    QWidget::keyPressEvent(event);
}

void StereoQuickLookPopup::loadCurrentFile() {
    stopMedia();
    int token = ++m_loadToken;
    m_aiResultBox->setVisible(false);
    m_aiResultBox->clear();

    QFileInfo fi(m_filePath);
    m_headerTitle->setText(fi.fileName().isEmpty() ? m_filePath : fi.fileName());
    m_headerMeta->setText(fi.isDir() ? "Папка" : QString("%1 • %2").arg(formatSizeRu(fi.size()), fi.lastModified().toString("dd.MM.yyyy HH:mm")));

    const QString ext = fi.suffix().toLower();
    if (!fi.isDir() && isImageExt(ext)) {
        m_stack->setCurrentIndex(0);
        m_loupeBtn->setChecked(false);
        m_imgCanvas->setLoupeEnabled(false);
        m_imgCanvas->setImagePath(m_filePath);

        m_siblingImages.clear();
        QDir dir = fi.absoluteDir();
        const auto files = dir.entryInfoList(QDir::Files, QDir::Name);
        for (const auto& f : files) {
            if (isImageExt(f.suffix())) m_siblingImages << QDir::toNativeSeparators(f.absoluteFilePath());
        }
        m_siblingIdx = m_siblingImages.indexOf(m_filePath);
        bool multi = m_siblingImages.size() > 1;
        m_prevImgBtn->setEnabled(multi);
        m_nextImgBtn->setEnabled(multi);
        m_statusLbl->setText(QString("Фото %1 из %2  •  Колёсико — масштаб, ←/→ — листать, Esc/Пробел — закрыть")
            .arg(qMax(1, m_siblingIdx + 1)).arg(qMax(1, m_siblingImages.size())));
        return;
    }

    if (!fi.isDir() && (isAudioExt(ext) || isVideoExt(ext))) {
        m_stack->setCurrentIndex(1);
        m_mediaIsVideo = isVideoExt(ext);
        m_currentPosMs = 0;
        m_mediaDurationMs = 0;
        m_lastVideoFrame = QImage();
        m_lastFrameFetchMs = -10000;
        m_seekSlider->setValue(0);
        m_timeLbl->setText("00:00 / 00:00");
        m_snapFrameBtn->setVisible(m_mediaIsVideo);
        m_convMp3Btn->setVisible(m_mediaIsVideo);
        m_convGifBtn->setVisible(m_mediaIsVideo);
        m_ffplayBtn->setVisible(!StereoQuickLookEngine::findFfplayPath().isEmpty());
        m_mediaPreviewLbl->setPixmap(QPixmap());
        m_mediaPreviewLbl->setText(m_mediaIsVideo ? "🎬 Декодирование видео через FFmpeg…" : "🎵 Анализ аудио через FFmpeg…");
        m_mediaInfoLbl->setText("Чтение метаданных FFprobe…");

        auto st = StereoQuickLookEngine::loadSettings();
        QString fp = m_filePath;
        bool isVid = m_mediaIsVideo;
        QPointer<StereoQuickLookPopup> self(this);

        std::thread([self, token, fp, isVid, st, ext]() {
            MediaProbeInfo probe = probeMediaViaFfprobe(fp);
            QImage visual;
            if (isVid && st.useFfmpegForVideo) {
                visual = extractVideoFrameFfmpeg(fp, probe.durationMs > 3000 ? 1500 : 0, 840);
            } else if (!isVid && st.useFfmpegForAudio) {
                visual = extractAudioVisualFfmpeg(fp, st.showWaveform);
            }

            // Подготовка звука для воспроизведения через MCI (если формат не MP3/WAV или видео)
            QString playPath = fp;
            QString tempWav;
            bool needDecode = isVid || (ext != "mp3" && ext != "wav" && ext != "wma");
            if (needDecode && ((isVid && st.useFfmpegForVideo) || (!isVid && st.useFfmpegForAudio))) {
                tempWav = decodeAudioToTempWav(fp);
                if (!tempWav.isEmpty()) playPath = tempWav;
            }

            QMetaObject::invokeMethod(qApp, [self, token, probe, visual, playPath, tempWav, isVid, st]() {
                if (!self || self->m_loadToken.load() != token) {
                    if (!tempWav.isEmpty()) QFile::remove(tempWav);
                    return;
                }
                self->m_tempAudioWav = tempWav;
                self->m_mediaDurationMs = probe.durationMs;

                QStringList metaParts;
                if (probe.width > 0 && probe.height > 0) metaParts << QString("%1×%2").arg(probe.width).arg(probe.height);
                if (!probe.videoCodec.isEmpty()) metaParts << probe.videoCodec;
                if (!probe.fpsText.isEmpty()) metaParts << probe.fpsText;
                if (!probe.audioCodec.isEmpty()) metaParts << ("Аудио: " + probe.audioCodec);
                if (!probe.bitrateText.isEmpty()) metaParts << probe.bitrateText;
                if (!probe.artist.isEmpty() || !probe.title.isEmpty()) {
                    metaParts << QString("%1 — %2").arg(probe.artist, probe.title);
                }
                self->m_mediaInfoLbl->setText(metaParts.isEmpty() ? "FFmpeg готов к воспроизведению" : metaParts.join("  •  "));

                if (!visual.isNull()) {
                    self->m_lastVideoFrame = visual;
                    QPixmap pm = QPixmap::fromImage(visual).scaled(self->m_mediaPreviewLbl->size() - QSize(8, 8), Qt::KeepAspectRatio, Qt::SmoothTransformation);
                    self->m_mediaPreviewLbl->setPixmap(pm);
                } else {
                    self->m_mediaPreviewLbl->setText(isVid ? "🎬 Видео готово к воспроизведению" : "🎵 " + QFileInfo(self->m_filePath).fileName());
                }

                // Открываем аудиодорожку в MCI для плавного звука и перемотки
                self->m_mciAlias = QString("ql_m_%1").arg(QDateTime::currentMSecsSinceEpoch() % 100000);
                QString openCmd = QString("open \"%1\" type mpegvideo alias %2").arg(playPath, self->m_mciAlias);
                if (mciSendStringW(openCmd.toStdWString().c_str(), nullptr, 0, nullptr) == 0) {
                    mciSendStringW(QString("set %1 time format milliseconds").arg(self->m_mciAlias).toStdWString().c_str(), nullptr, 0, nullptr);
                    mciSendStringW(QString("setaudio %1 volume to %2").arg(self->m_mciAlias).arg(self->m_volSlider->value()).toStdWString().c_str(), nullptr, 0, nullptr);
                    if (self->m_mediaDurationMs <= 0) {
                        wchar_t lenBuf[64]{};
                        mciSendStringW(QString("status %1 length").arg(self->m_mciAlias).toStdWString().c_str(), lenBuf, 64, nullptr);
                        self->m_mediaDurationMs = QString::fromWCharArray(lenBuf).toLongLong();
                    }
                    self->m_timeLbl->setText("00:00 / " + formatTimeMs(self->m_mediaDurationMs));
                    if (st.autoPlayMedia) {
                        mciSendStringW(QString("play %1").arg(self->m_mciAlias).toStdWString().c_str(), nullptr, 0, nullptr);
                        self->m_mediaPlaying = true;
                        self->m_playPauseBtn->setText("⏸");
                        self->m_mediaTimer->start();
                    } else {
                        self->m_mediaPlaying = false;
                        self->m_playPauseBtn->setText("▶");
                    }
                    self->m_statusLbl->setText("FFmpeg активен • Перематывайте ползунком или ←/→ (±5с) • Esc/Пробел — закрыть");
                } else {
                    self->m_mciAlias.clear();
                    self->m_statusLbl->setText("Кадр загружен через FFmpeg. Для полного плеера нажмите «FFplay» или «Открыть».");
                }
            }, Qt::QueuedConnection);
        }).detach();
        return;
    }

    if (!fi.isDir() && isArchiveExt(ext)) {
        m_stack->setCurrentIndex(2);
        m_textEdit->setPlainText("Чтение содержимого архива…");
        QString fp = m_filePath;
        QPointer<StereoQuickLookPopup> self(this);
        std::thread([self, token, fp]() {
            QByteArray out = runProcessCapture("tar.exe", {"-tf", fp}, 8000);
            QString txt = QString::fromUtf8(out).trimmed();
            if (txt.isEmpty()) txt = "Архив пуст или формат требует внешнего архиватора (нажмите «Открыть»).";
            QMetaObject::invokeMethod(qApp, [self, token, txt]() {
                if (!self || self->m_loadToken.load() != token) return;
                self->m_textEdit->setPlainText(txt);
                self->m_statusLbl->setText(QString("Файлов в архиве: %1").arg(txt.count('\n') + 1));
            }, Qt::QueuedConnection);
        }).detach();
        return;
    }

    if (!fi.isDir() && isTextExt(ext)) {
        m_stack->setCurrentIndex(2);
        QFile f(m_filePath);
        if (f.open(QIODevice::ReadOnly)) {
            QByteArray raw = f.read(262144);
            QString txt = QString::fromUtf8(raw);
            m_textEdit->setPlainText(txt);
            m_statusLbl->setText(QString("Строк: %1 • Символов: %2").arg(txt.count('\n') + 1).arg(txt.size()));
        } else {
            m_textEdit->setPlainText("Не удалось открыть файл для чтения.");
        }
        return;
    }

    m_stack->setCurrentIndex(3);
    static QFileIconProvider iconProv;
    m_otherIconLbl->setPixmap(iconProv.icon(fi).pixmap(72, 72));
    if (fi.isDir()) {
        QDir d(m_filePath);
        auto entries = d.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot, QDir::DirsFirst | QDir::Name);
        QStringList previewNames;
        for (int i = 0; i < qMin(14, entries.size()); ++i) previewNames << (entries[i].isDir() ? "📁 " : "📄 ") + entries[i].fileName();
        m_otherInfoLbl->setText(QString("<b>Папка (%1 элементов)</b><br><br>%2")
            .arg(entries.size()).arg(previewNames.join("<br>")));
    } else {
        m_otherInfoLbl->setText(QString("<b>%1</b><br>Тип: %2 • Размер: %3<br>Путь: %4")
            .arg(fi.fileName(), ext.isEmpty() ? "Файл" : ext.toUpper(), formatSizeRu(fi.size()), m_filePath));
    }
}

void StereoQuickLookPopup::stopMedia() {
    ++m_loadToken;
    if (m_mediaTimer) m_mediaTimer->stop();
    if (!m_mciAlias.isEmpty()) {
        mciSendStringW(QString("stop %1").arg(m_mciAlias).toStdWString().c_str(), nullptr, 0, nullptr);
        mciSendStringW(QString("close %1").arg(m_mciAlias).toStdWString().c_str(), nullptr, 0, nullptr);
        m_mciAlias.clear();
    }
    if (!m_tempAudioWav.isEmpty()) {
        QFile::remove(m_tempAudioWav);
        m_tempAudioWav.clear();
    }
    m_mediaPlaying = false;
    m_mediaDurationMs = 0;
    m_currentPosMs = 0;
}

void StereoQuickLookPopup::togglePlayPause() {
    if (m_mciAlias.isEmpty()) return;
    if (m_mediaPlaying) {
        mciSendStringW(QString("pause %1").arg(m_mciAlias).toStdWString().c_str(), nullptr, 0, nullptr);
        m_mediaPlaying = false;
        m_playPauseBtn->setText("▶");
    } else {
        mciSendStringW(QString("resume %1").arg(m_mciAlias).toStdWString().c_str(), nullptr, 0, nullptr);
        m_mediaPlaying = true;
        m_playPauseBtn->setText("⏸");
        if (m_mediaTimer && !m_mediaTimer->isActive()) m_mediaTimer->start();
    }
}

void StereoQuickLookPopup::seekMediaMs(qint64 ms) {
    m_currentPosMs = qBound<qint64>(0, ms, m_mediaDurationMs > 0 ? m_mediaDurationMs : ms);
    if (!m_mciAlias.isEmpty()) {
        QString cmd = QString("play %1 from %2").arg(m_mciAlias).arg(m_currentPosMs);
        mciSendStringW(cmd.toStdWString().c_str(), nullptr, 0, nullptr);
        m_mediaPlaying = true;
        m_playPauseBtn->setText("⏸");
        if (m_mediaTimer && !m_mediaTimer->isActive()) m_mediaTimer->start();
    }
    if (m_mediaDurationMs > 0) {
        m_seekSlider->setValue(qBound(0, static_cast<int>((m_currentPosMs * 1000) / m_mediaDurationMs), 1000));
        m_timeLbl->setText(formatTimeMs(m_currentPosMs) + " / " + formatTimeMs(m_mediaDurationMs));
    }
    if (m_mediaIsVideo) requestVideoFrameAtMs(m_currentPosMs);
}

void StereoQuickLookPopup::requestVideoFrameAtMs(qint64 ms) {
    if (!m_mediaIsVideo || m_frameFetchBusy || m_filePath.isEmpty()) return;
    m_frameFetchBusy = true;
    m_lastFrameFetchMs = ms;
    int token = m_loadToken.load();
    QString fp = m_filePath;
    QPointer<StereoQuickLookPopup> self(this);
    std::thread([self, token, fp, ms]() {
        QImage frame = extractVideoFrameFfmpeg(fp, ms, 840);
        QMetaObject::invokeMethod(qApp, [self, token, frame]() {
            if (!self) return;
            self->m_frameFetchBusy = false;
            if (self->m_loadToken.load() != token || frame.isNull()) return;
            self->m_lastVideoFrame = frame;
            QPixmap pm = QPixmap::fromImage(frame).scaled(self->m_mediaPreviewLbl->size() - QSize(8, 8), Qt::KeepAspectRatio, Qt::SmoothTransformation);
            self->m_mediaPreviewLbl->setPixmap(pm);
        }, Qt::QueuedConnection);
    }).detach();
}

void StereoQuickLookPopup::updateMediaTick() {
    if (m_mciAlias.isEmpty() || m_seekingByUser) return;
    wchar_t posBuf[64]{};
    if (mciSendStringW(QString("status %1 position").arg(m_mciAlias).toStdWString().c_str(), posBuf, 64, nullptr) == 0) {
        qint64 posMs = QString::fromWCharArray(posBuf).toLongLong();
        m_currentPosMs = posMs;
        if (m_mediaDurationMs > 0) {
            m_seekSlider->setValue(qBound(0, static_cast<int>((posMs * 1000) / m_mediaDurationMs), 1000));
        }
        m_timeLbl->setText(formatTimeMs(posMs) + " / " + formatTimeMs(m_mediaDurationMs));
        // Синхронное обновление видеокадра через FFmpeg каждые ~1.2 сек во время воспроизведения
        if (m_mediaIsVideo && m_mediaPlaying && qAbs(posMs - m_lastFrameFetchMs) >= 1200) {
            requestVideoFrameAtMs(posMs);
        }
    }
}

void StereoQuickLookPopup::saveCurrentVideoFrame() {
    if (m_lastVideoFrame.isNull()) return;
    QFileInfo fi(m_filePath);
    QString outPath = fi.absolutePath() + "/" + fi.completeBaseName() + QString("_frame_%1s.png").arg(m_currentPosMs / 1000);
    if (m_lastVideoFrame.save(outPath, "PNG")) {
        m_statusLbl->setText("✓ Кадр сохранён: " + QDir::toNativeSeparators(outPath));
    }
}

void StereoQuickLookPopup::quickConvertMedia(const QString& targetExt) {
    QString ff = StereoQuickLookEngine::findFfmpegPath();
    if (ff.isEmpty() || m_filePath.isEmpty()) return;
    QFileInfo fi(m_filePath);
    QString outPath = QDir::toNativeSeparators(fi.absolutePath() + "/" + fi.completeBaseName() + "_stereo." + targetExt);
    m_statusLbl->setText("⏳ FFmpeg конвертирует в " + targetExt.toUpper() + "…");
    QString fp = m_filePath;
    qint64 startMs = m_currentPosMs;
    QPointer<StereoQuickLookPopup> self(this);
    std::thread([self, ff, fp, outPath, targetExt, startMs]() {
        QStringList args = {"-hide_banner", "-loglevel", "error", "-y"};
        if (targetExt == "gif") {
            args << "-ss" << QString::number(startMs / 1000.0, 'f', 2)
                 << "-t" << "5" << "-i" << fp
                 << "-vf" << "fps=12,scale=480:-1:flags=lanczos" << outPath;
        } else {
            args << "-i" << fp << "-vn" << "-ab" << "192k" << outPath;
        }
        QProcess proc;
        proc.start(ff, args);
        bool ok = proc.waitForStarted(4000) && proc.waitForFinished(60000) && proc.exitCode() == 0;
        QMetaObject::invokeMethod(qApp, [self, ok, outPath]() {
            if (!self) return;
            self->m_statusLbl->setText(ok ? ("✓ Готово: " + outPath) : "⚠ Ошибка конвертации FFmpeg.");
        }, Qt::QueuedConnection);
    }).detach();
}

void StereoQuickLookPopup::stepSiblingImage(int delta) {
    if (m_siblingImages.size() < 2 || m_siblingIdx < 0) return;
    m_siblingIdx = (m_siblingIdx + delta + m_siblingImages.size()) % m_siblingImages.size();
    m_filePath = m_siblingImages[m_siblingIdx];
    loadCurrentFile();
}

void StereoQuickLookPopup::openInWin11PhotosEdit() {
    if (m_filePath.isEmpty()) return;
    ShellExecuteW(nullptr, L"open", L"ms-photos:viewer", nullptr, nullptr, SW_SHOWNORMAL);
    QProcess::startDetached("explorer.exe", {m_filePath});
    m_statusLbl->setText("✏ Открыто в «Фотографии Windows 11».");
}

void StereoQuickLookPopup::recognizeImageWithAi() {
    QImage img = m_imgCanvas ? m_imgCanvas->currentRenderedImage() : QImage();
    if (img.isNull()) return;
    m_aiVisionBtn->setEnabled(false);
    m_aiResultBox->setVisible(true);
    m_aiResultBox->setPlainText("🤖 ИИ анализирует изображение…");

    QPointer<StereoQuickLookPopup> self(this);
    QString fp = m_filePath;
    std::thread([self, img, fp]() {
        QString ans = callVisionAi(img, fp);
        QMetaObject::invokeMethod(qApp, [self, ans]() {
            if (!self) return;
            self->m_aiVisionBtn->setEnabled(true);
            self->m_aiResultBox->setVisible(true);
            self->m_aiResultBox->setPlainText(ans);
        }, Qt::QueuedConnection);
    }).detach();
}

// ============================================================
// StereoQuickLookEngine
// ============================================================
StereoQuickLookEngine& StereoQuickLookEngine::instance() {
    static StereoQuickLookEngine eng;
    return eng;
}

StereoQuickLookEngine::StereoQuickLookEngine() {
    g_qlEnginePtr = this;
    m_settings = loadSettings();
    g_qlEnabled.store(m_settings.enabled);
    g_qlHotkeyPreset.store(m_settings.hotkeyPreset);
    g_qlCloseOutside.store(m_settings.closeOnOutsideClick);
    m_hoverTimer = new QTimer(this);
    m_hoverTimer->setInterval(120);
    connect(m_hoverTimer, &QTimer::timeout, this, &StereoQuickLookEngine::pollHoverTrigger);
}

StereoQuickLookEngine::~StereoQuickLookEngine() {
    stop();
    if (m_popup) { m_popup->close(); delete m_popup; m_popup = nullptr; }
    g_qlEnginePtr = nullptr;
}

StereoQuickLookSettings StereoQuickLookEngine::loadSettings() {
    QSettings st("StereoTipLab", "StereoTweaker");
    StereoQuickLookSettings s;
    s.enabled                = st.value("QuickLook/Enabled", true).toBool();
    s.hotkeyPreset           = st.value("QuickLook/HotkeyPreset", 0).toInt();
    s.hoverTriggerEnabled    = st.value("QuickLook/HoverEnabled", true).toBool();
    s.hoverDelayMs           = qBound(250, st.value("QuickLook/HoverDelayMs", 700).toInt(), 3000);
    s.ffmpegPath             = st.value("QuickLook/FfmpegPath", "").toString();
    s.useFfmpegForVideo      = st.value("QuickLook/UseFfmpegVideo", true).toBool();
    s.useFfmpegForAudio      = st.value("QuickLook/UseFfmpegAudio", true).toBool();
    s.useFfmpegForImages     = st.value("QuickLook/UseFfmpegImages", true).toBool();
    s.autoPlayMedia          = st.value("QuickLook/AutoPlayMedia", true).toBool();
    s.showWaveform           = st.value("QuickLook/ShowWaveform", true).toBool();
    s.defaultVolume          = qBound(0, st.value("QuickLook/DefaultVolume", 85).toInt(), 100);
    s.windowSizePreset       = qBound(0, st.value("QuickLook/WindowSizePreset", 1).toInt(), 2);
    s.closeOnOutsideClick    = st.value("QuickLook/CloseOnOutsideClick", true).toBool();
    s.audioCompactPlayerOnly = st.value("QuickLook/AudioCompactPlayerOnly", true).toBool();
    return s;
}

void StereoQuickLookEngine::saveSettings(const StereoQuickLookSettings& s) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("QuickLook/Enabled", s.enabled);
    st.setValue("QuickLook/HotkeyPreset", s.hotkeyPreset);
    st.setValue("QuickLook/HoverEnabled", s.hoverTriggerEnabled);
    st.setValue("QuickLook/HoverDelayMs", qBound(250, s.hoverDelayMs, 3000));
    st.setValue("QuickLook/FfmpegPath", s.ffmpegPath.trimmed());
    st.setValue("QuickLook/UseFfmpegVideo", s.useFfmpegForVideo);
    st.setValue("QuickLook/UseFfmpegAudio", s.useFfmpegForAudio);
    st.setValue("QuickLook/UseFfmpegImages", s.useFfmpegForImages);
    st.setValue("QuickLook/AutoPlayMedia", s.autoPlayMedia);
    st.setValue("QuickLook/ShowWaveform", s.showWaveform);
    st.setValue("QuickLook/DefaultVolume", qBound(0, s.defaultVolume, 100));
    st.setValue("QuickLook/WindowSizePreset", qBound(0, s.windowSizePreset, 2));
    st.setValue("QuickLook/CloseOnOutsideClick", s.closeOnOutsideClick);
    st.setValue("QuickLook/AudioCompactPlayerOnly", s.audioCompactPlayerOnly);
    st.sync();
    g_qlEnabled.store(s.enabled);
    g_qlHotkeyPreset.store(s.hotkeyPreset);
    g_qlCloseOutside.store(s.closeOnOutsideClick);
    g_cachedFfmpeg.clear();
    g_cachedFfprobe.clear();
    g_cachedFfplay.clear();
}

QString StereoQuickLookEngine::findFfmpegPath(bool forceRescan) {
    if (!forceRescan && !g_cachedFfmpeg.isEmpty() && QFileInfo::exists(g_cachedFfmpeg)) return g_cachedFfmpeg;
    auto s = loadSettings();
    g_cachedFfmpeg = findToolExe("ffmpeg.exe", s.ffmpegPath);
    return g_cachedFfmpeg;
}

QString StereoQuickLookEngine::findFfprobePath(bool forceRescan) {
    if (!forceRescan && !g_cachedFfprobe.isEmpty() && QFileInfo::exists(g_cachedFfprobe)) return g_cachedFfprobe;
    auto s = loadSettings();
    g_cachedFfprobe = findToolExe("ffprobe.exe", s.ffmpegPath.isEmpty() ? findFfmpegPath(forceRescan) : s.ffmpegPath);
    return g_cachedFfprobe;
}

QString StereoQuickLookEngine::findFfplayPath(bool forceRescan) {
    if (!forceRescan && !g_cachedFfplay.isEmpty() && QFileInfo::exists(g_cachedFfplay)) return g_cachedFfplay;
    auto s = loadSettings();
    g_cachedFfplay = findToolExe("ffplay.exe", s.ffmpegPath.isEmpty() ? findFfmpegPath(forceRescan) : s.ffmpegPath);
    return g_cachedFfplay;
}

QString StereoQuickLookEngine::ffmpegVersionSummary() {
    QString ff = findFfmpegPath(true);
    if (ff.isEmpty()) return "FFmpeg не найден на дисках (нажмите «Установить FFmpeg»)";
    QByteArray out = runProcessCapture(ff, {"-version"}, 4000);
    QString firstLine = QString::fromUtf8(out).section('\n', 0, 0).trimmed();
    QString fp = findFfprobePath();
    QString pl = findFfplayPath();
    return QString("✓ %1\nПуть: %2\nМодули: ffmpeg %3 • ffprobe %4 • ffplay %5")
        .arg(firstLine.isEmpty() ? "FFmpeg обнаружен" : firstLine, ff,
             "✓", fp.isEmpty() ? "—" : "✓", pl.isEmpty() ? "—" : "✓");
}

void StereoQuickLookEngine::applySettings(const StereoQuickLookSettings& s) {
    m_settings = s;
    saveSettings(s);
    if (s.enabled) start();
    else stop();
}

void StereoQuickLookEngine::start() {
    if (!m_settings.enabled) return;
    installKeyboardHook();
    if (m_settings.hoverTriggerEnabled && m_hoverTimer && !m_hoverTimer->isActive()) {
        m_hoverTimer->start();
    } else if (!m_settings.hoverTriggerEnabled && m_hoverTimer) {
        m_hoverTimer->stop();
    }
}

void StereoQuickLookEngine::stop() {
    uninstallKeyboardHook();
    uninstallMouseHook();
    if (m_hoverTimer) m_hoverTimer->stop();
    closePopup();
    stopAudioOverlay();
}

void StereoQuickLookEngine::installKeyboardHook() {
    if (!g_qlKeyHook) {
        g_qlKeyHook = SetWindowsHookExW(WH_KEYBOARD_LL, quickLookKeyHookProc, GetModuleHandleW(nullptr), 0);
    }
}

void StereoQuickLookEngine::uninstallKeyboardHook() {
    if (g_qlKeyHook) {
        UnhookWindowsHookEx(g_qlKeyHook);
        g_qlKeyHook = nullptr;
    }
}

void StereoQuickLookEngine::installMouseHook() {
    if (!g_qlMouseHook && m_settings.closeOnOutsideClick) {
        g_qlMouseHook = SetWindowsHookExW(WH_MOUSE_LL, quickLookMouseHookProc, GetModuleHandleW(nullptr), 0);
    }
}

void StereoQuickLookEngine::uninstallMouseHook() {
    if (g_qlMouseHook) {
        UnhookWindowsHookEx(g_qlMouseHook);
        g_qlMouseHook = nullptr;
    }
}

bool StereoQuickLookEngine::isPopupVisible() const {
    return m_popup && m_popup->isVisible();
}

QRect StereoQuickLookEngine::popupFrameGeometry() const {
    return (m_popup && m_popup->isVisible()) ? m_popup->frameGeometry() : QRect();
}

void StereoQuickLookEngine::closePopup() {
    uninstallMouseHook();
    m_lastHoveredFile.clear();
    if (m_popup && m_popup->isVisible()) {
        m_popup->closeWithAnimation();
    }
}

void StereoQuickLookEngine::stopAudioOverlay() {
    ++m_audioToken;
    if (!m_audioMciAlias.isEmpty()) {
        mciSendStringW(QString("stop %1").arg(m_audioMciAlias).toStdWString().c_str(), nullptr, 0, nullptr);
        mciSendStringW(QString("close %1").arg(m_audioMciAlias).toStdWString().c_str(), nullptr, 0, nullptr);
        m_audioMciAlias.clear();
    }
    if (!m_audioTempWav.isEmpty()) {
        QFile::remove(m_audioTempWav);
        m_audioTempWav.clear();
    }
    if (m_audioOverlayActive) {
        m_audioOverlayActive = false;
        m_audioOverlayPlaying = false;
        m_lastHoveredFile.clear();
        StereoAiWidget::instance().stopQuickLookAudioOverlay();
    }
}

void StereoQuickLookEngine::startAudioOverlayFile(const QString& filePath, const QPoint& cursorPos) {
    closePopup();
    stopAudioOverlay();

    QFileInfo fi(filePath);
    QString nativePath = QDir::toNativeSeparators(fi.absoluteFilePath());
    m_audioSiblings.clear();
    const auto files = fi.absoluteDir().entryInfoList(QDir::Files, QDir::Name);
    for (const auto& f : files) {
        if (isAudioExt(f.suffix())) m_audioSiblings << QDir::toNativeSeparators(f.absoluteFilePath());
    }
    m_audioIdx = m_audioSiblings.indexOf(nativePath);
    if (m_audioIdx < 0) {
        m_audioSiblings << nativePath;
        m_audioIdx = m_audioSiblings.size() - 1;
    }

    m_audioOverlayActive = true;
    m_audioOverlayPlaying = true;
    StereoAiWidget::instance().startQuickLookAudioOverlay(
        cursorPos, fi.completeBaseName(),
        [this]() { toggleAudioOverlayPlayPause(); },
        [this]() { stepAudioOverlay(-1); },
        [this]() { stepAudioOverlay(+1); },
        [this]() { stopAudioOverlay(); }
    );
    playAudioOverlayCurrent();
}

void StereoQuickLookEngine::playAudioOverlayCurrent() {
    if (!m_audioOverlayActive || m_audioIdx < 0 || m_audioIdx >= m_audioSiblings.size()) return;
    int token = ++m_audioToken;
    if (!m_audioMciAlias.isEmpty()) {
        mciSendStringW(QString("stop %1").arg(m_audioMciAlias).toStdWString().c_str(), nullptr, 0, nullptr);
        mciSendStringW(QString("close %1").arg(m_audioMciAlias).toStdWString().c_str(), nullptr, 0, nullptr);
        m_audioMciAlias.clear();
    }
    if (!m_audioTempWav.isEmpty()) {
        QFile::remove(m_audioTempWav);
        m_audioTempWav.clear();
    }

    QString fp = m_audioSiblings[m_audioIdx];
    QFileInfo fi(fp);
    QString ext = fi.suffix().toLower();
    QString displayTitle = fi.completeBaseName();
    StereoAiWidget::instance().updateQuickLookAudioOverlay(displayTitle, true);

    bool needFfmpeg = (ext != "mp3" && ext != "wav" && ext != "wma") && m_settings.useFfmpegForAudio;
    int vol = m_settings.defaultVolume * 10;

    std::thread([this, token, fp, displayTitle, needFfmpeg, vol]() {
        MediaProbeInfo probe = probeMediaViaFfprobe(fp);
        QString niceTitle = displayTitle;
        if (!probe.artist.isEmpty() && !probe.title.isEmpty()) niceTitle = probe.artist + " — " + probe.title;
        else if (!probe.title.isEmpty()) niceTitle = probe.title;

        QString playPath = fp;
        QString tmpWav;
        if (needFfmpeg) {
            tmpWav = decodeAudioToTempWav(fp);
            if (!tmpWav.isEmpty()) playPath = tmpWav;
        }

        QMetaObject::invokeMethod(this, [this, token, playPath, tmpWav, niceTitle, vol]() {
            if (!m_audioOverlayActive || m_audioToken.load() != token) {
                if (!tmpWav.isEmpty()) QFile::remove(tmpWav);
                return;
            }
            m_audioTempWav = tmpWav;
            m_audioMciAlias = QString("ql_aud_%1").arg(QDateTime::currentMSecsSinceEpoch() % 100000);
            QString openCmd = QString("open \"%1\" type mpegvideo alias %2").arg(playPath, m_audioMciAlias);
            if (mciSendStringW(openCmd.toStdWString().c_str(), nullptr, 0, nullptr) == 0) {
                mciSendStringW(QString("setaudio %1 volume to %2").arg(m_audioMciAlias).arg(vol).toStdWString().c_str(), nullptr, 0, nullptr);
                mciSendStringW(QString("play %1").arg(m_audioMciAlias).toStdWString().c_str(), nullptr, 0, nullptr);
                m_audioOverlayPlaying = true;
                StereoAiWidget::instance().updateQuickLookAudioOverlay(niceTitle, true);
            } else {
                m_audioMciAlias.clear();
                m_audioOverlayPlaying = false;
                StereoAiWidget::instance().updateQuickLookAudioOverlay(niceTitle + " (ошибка)", false);
            }
        }, Qt::QueuedConnection);
    }).detach();
}

void StereoQuickLookEngine::stepAudioOverlay(int delta) {
    if (!m_audioOverlayActive || m_audioSiblings.isEmpty()) return;
    m_audioIdx = (m_audioIdx + delta + m_audioSiblings.size()) % m_audioSiblings.size();
    playAudioOverlayCurrent();
}

void StereoQuickLookEngine::toggleAudioOverlayPlayPause() {
    if (!m_audioOverlayActive || m_audioMciAlias.isEmpty()) return;
    if (m_audioOverlayPlaying) {
        mciSendStringW(QString("pause %1").arg(m_audioMciAlias).toStdWString().c_str(), nullptr, 0, nullptr);
        m_audioOverlayPlaying = false;
    } else {
        mciSendStringW(QString("resume %1").arg(m_audioMciAlias).toStdWString().c_str(), nullptr, 0, nullptr);
        m_audioOverlayPlaying = true;
    }
    StereoAiWidget::instance().updateQuickLookAudioOverlay(QString(), m_audioOverlayPlaying);
}

void StereoQuickLookEngine::previewFileAtCursor(const QString& filePath, const QPoint& cursorPos) {
    if (filePath.isEmpty() || !QFileInfo::exists(filePath)) return;
    QFileInfo fi(filePath);

    // Аудиофайлы: сразу компактные летающие кнопки Play / Prev / Next + анимированное название + «✕» БЕЗ окна!
    if (!fi.isDir() && isAudioExt(fi.suffix()) && m_settings.audioCompactPlayerOnly) {
        startAudioOverlayFile(filePath, cursorPos);
        return;
    }

    stopAudioOverlay();
    if (!m_popup) {
        m_popup = new StereoQuickLookPopup(nullptr);
        connect(m_popup, &StereoQuickLookPopup::popupClosed, this, [this]() {
            uninstallMouseHook();
            m_lastHoveredFile.clear();
            StereoAiWidget::instance().returnFromQuickLook();
        });
    }
    m_popupOpenedAtMs = QDateTime::currentMSecsSinceEpoch();
    StereoAiWidget::instance().flyToCursorForQuickLook(cursorPos, [this, filePath, cursorPos]() {
        if (m_popup) {
            m_popupOpenedAtMs = QDateTime::currentMSecsSinceEpoch();
            m_popup->openForFile(filePath, cursorPos);
            installMouseHook();
        }
    });
}

void StereoQuickLookEngine::pollHoverTrigger() {
    if (!m_settings.enabled || !m_settings.hoverTriggerEnabled || isPopupVisible() || isAudioOverlayActive()) return;
    QPoint cur = QCursor::pos();
    qint64 now = QDateTime::currentMSecsSinceEpoch();
    if ((cur - m_lastCursorPos).manhattanLength() > 5) {
        m_lastCursorPos = cur;
        m_hoverStillSinceMs = now;
        m_hoverTriggeredForCurrentStop = false;
        return;
    }
    if (m_hoverTriggeredForCurrentStop || m_hoverStillSinceMs == 0) return;
    if (now - m_hoverStillSinceMs < m_settings.hoverDelayMs) return;

    POINT pt{cur.x(), cur.y()};
    HWND under = WindowFromPoint(pt);
    if (!isExplorerOrDesktopHwnd(under)) return;

    QString path = queryExplorerSelectedFile(false, cur);
    if (!path.isEmpty() && path != m_lastHoveredFile) {
        m_hoverTriggeredForCurrentStop = true;
        m_lastHoveredFile = path;
        previewFileAtCursor(path, cur);
    }
}

QString StereoQuickLookEngine::queryExplorerSelectedFile(bool onlyIfForegroundOrUnderCursor, const QPoint& cursorPos) {
    HWND targetRoot = onlyIfForegroundOrUnderCursor
        ? GetForegroundWindow()
        : GetAncestor(WindowFromPoint(POINT{cursorPos.x(), cursorPos.y()}), GA_ROOT);
    if (!isExplorerOrDesktopHwnd(targetRoot)) return {};

    // В Windows 11 Проводнике активная вкладка имеет класс ShellTabWindowClass
    HWND activeTabHwnd = FindWindowExW(targetRoot, nullptr, L"ShellTabWindowClass", nullptr);

    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    QString foundPath;
    QString fallbackPath;

    IShellWindows* psw = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&psw))) && psw) {
        auto extractFromWebBrowser = [&](IWebBrowserApp* pwa, HWND* outTabHwnd = nullptr) -> QString {
            IServiceProvider* psp = nullptr;
            QString res;
            if (SUCCEEDED(pwa->QueryInterface(IID_PPV_ARGS(&psp))) && psp) {
                IShellBrowser* psb = nullptr;
                if (SUCCEEDED(psp->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&psb))) && psb) {
                    if (outTabHwnd) psb->GetWindow(outTabHwnd);
                    IShellView* psv = nullptr;
                    if (SUCCEEDED(psb->QueryActiveShellView(&psv)) && psv) {
                        IFolderView* pfv = nullptr;
                        if (SUCCEEDED(psv->QueryInterface(IID_PPV_ARGS(&pfv))) && pfv) {
                            // 1. Сначала пробуем SVGIO_SELECTION через IShellItemArray (надёжнее в Windows 11!)
                            IShellItemArray* psia = nullptr;
                            if (SUCCEEDED(pfv->Items(SVGIO_SELECTION, IID_PPV_ARGS(&psia))) && psia) {
                                DWORD itemCount = 0;
                                if (SUCCEEDED(psia->GetCount(&itemCount)) && itemCount > 0) {
                                    IShellItem* psi = nullptr;
                                    if (SUCCEEDED(psia->GetItemAt(0, &psi)) && psi) {
                                        PWSTR pszPath = nullptr;
                                        if (SUCCEEDED(psi->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) && pszPath) {
                                            res = QString::fromWCharArray(pszPath);
                                            CoTaskMemFree(pszPath);
                                        }
                                        psi->Release();
                                    }
                                }
                                psia->Release();
                            }
                            // 2. Резерв: GetFocusedItem
                            if (res.isEmpty()) {
                                int focusIdx = -1;
                                if (SUCCEEDED(pfv->GetFocusedItem(&focusIdx)) && focusIdx >= 0) {
                                    LPITEMIDLIST pidlItem = nullptr;
                                    if (SUCCEEDED(pfv->Item(focusIdx, &pidlItem)) && pidlItem) {
                                        IPersistFolder2* ppf2 = nullptr;
                                        if (SUCCEEDED(pfv->GetFolder(IID_PPV_ARGS(&ppf2))) && ppf2) {
                                            LPITEMIDLIST pidlFolder = nullptr;
                                            if (SUCCEEDED(ppf2->GetCurFolder(&pidlFolder)) && pidlFolder) {
                                                LPITEMIDLIST fullPidl = ILCombine(pidlFolder, pidlItem);
                                                if (fullPidl) {
                                                    wchar_t buf[MAX_PATH * 2]{};
                                                    if (SHGetPathFromIDListW(fullPidl, buf)) {
                                                        res = QString::fromWCharArray(buf);
                                                    }
                                                    CoTaskMemFree(fullPidl);
                                                }
                                                CoTaskMemFree(pidlFolder);
                                            }
                                            ppf2->Release();
                                        }
                                        CoTaskMemFree(pidlItem);
                                    }
                                }
                            }
                            pfv->Release();
                        }
                        psv->Release();
                    }
                    psb->Release();
                }
                psp->Release();
            }
            return res;
        };

        long count = 0;
        if (SUCCEEDED(psw->get_Count(&count))) {
            for (long i = 0; i < count && foundPath.isEmpty(); ++i) {
                VARIANT v; VariantInit(&v); v.vt = VT_I4; v.lVal = i;
                IDispatch* pdisp = nullptr;
                if (SUCCEEDED(psw->Item(v, &pdisp)) && pdisp) {
                    IWebBrowserApp* pwa = nullptr;
                    if (SUCCEEDED(pdisp->QueryInterface(IID_PPV_ARGS(&pwa))) && pwa) {
                        SHANDLE_PTR hWndShell = 0;
                        if (SUCCEEDED(pwa->get_HWND(&hWndShell)) && reinterpret_cast<HWND>(hWndShell) == targetRoot) {
                            HWND tabHwnd = nullptr;
                            QString cand = extractFromWebBrowser(pwa, &tabHwnd);
                            if (!cand.isEmpty()) {
                                if (!activeTabHwnd || tabHwnd == activeTabHwnd) foundPath = cand;
                                else if (fallbackPath.isEmpty()) fallbackPath = cand;
                            }
                        }
                        pwa->Release();
                    }
                    pdisp->Release();
                }
            }
        }
        if (foundPath.isEmpty()) foundPath = fallbackPath;

        if (foundPath.isEmpty()) {
            VARIANT vEmpty; VariantInit(&vEmpty);
            long lHwnd = 0;
            IDispatch* pdisp = nullptr;
            if (SUCCEEDED(psw->FindWindowSW(&vEmpty, &vEmpty, SWC_DESKTOP, &lHwnd, SWFO_NEEDDISPATCH, &pdisp)) && pdisp) {
                IWebBrowserApp* pwa = nullptr;
                if (SUCCEEDED(pdisp->QueryInterface(IID_PPV_ARGS(&pwa))) && pwa) {
                    foundPath = extractFromWebBrowser(pwa);
                    pwa->Release();
                }
                pdisp->Release();
            }
        }
        psw->Release();
    }

    if (SUCCEEDED(hrInit)) CoUninitialize();
    return foundPath;
}
