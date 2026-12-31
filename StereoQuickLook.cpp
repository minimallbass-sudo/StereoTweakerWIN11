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
#include <oleacc.h>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QMessageBox>
#include <QMenu>
#include <QSlider>
#include <QPlainTextEdit>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QHeaderView>
#include <QStackedWidget>
#include <chrono>
#include <algorithm>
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
#include <QVariantAnimation>
#include <QEnterEvent>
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

    bool isFileListWindowClass(HWND hwnd) {
        if (!hwnd) return false;
        wchar_t cls[128]{};
        GetClassNameW(hwnd, cls, 128);
        QString c = QString::fromWCharArray(cls);
        return c == "DirectUIHWND" || c == "SysListView32" || c == "UIItemsView" ||
               c == "SHELLDLL_DefView" || c == "ShellTabWindowClass" ||
               c.contains("DesktopChildSiteBridge", Qt::CaseInsensitive);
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

    DWORD g_qlLastTapPreset = 0;
    qint64 g_qlLastTapMs = 0;
    bool g_qlModDownNow = false;
    bool g_qlOtherKeyBetween = false;

    bool isQlDoubleModMatch(DWORD vk, int preset) {
        if (preset == 5) return vk == VK_LMENU || vk == VK_RMENU || vk == VK_MENU;
        if (preset == 6) return vk == VK_LCONTROL || vk == VK_RCONTROL || vk == VK_CONTROL;
        if (preset == 7) return vk == VK_LSHIFT || vk == VK_RSHIFT || vk == VK_SHIFT;
        return false;
    }

    LRESULT CALLBACK quickLookKeyHookProc(int nCode, WPARAM wParam, LPARAM lParam) {
        if (nCode == HC_ACTION && g_qlEnginePtr && g_qlEnabled.load()) {
            const bool isDown = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
            const bool isUp   = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);
            auto* kb = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);
            if (kb && !(kb->flags & LLKHF_INJECTED)) {
                const int preset = g_qlHotkeyPreset.load();
                if (isDown && kb->vkCode == VK_ESCAPE && (g_qlEnginePtr->isPopupVisible() || g_qlEnginePtr->isAudioOverlayActive())) {
                    QMetaObject::invokeMethod(g_qlEnginePtr, []() {
                        StereoQuickLookEngine::instance().closePopup();
                        StereoQuickLookEngine::instance().stopAudioOverlay();
                    }, Qt::QueuedConnection);
                    return 1;
                }
                if (preset != 4) {
                    bool match = false;
                    if (preset == 5 || preset == 6 || preset == 7) {
                        if (isQlDoubleModMatch(kb->vkCode, preset)) {
                            if (isDown && !g_qlModDownNow) {
                                g_qlModDownNow = true;
                                g_qlOtherKeyBetween = false;
                            } else if (isUp && g_qlModDownNow) {
                                g_qlModDownNow = false;
                                if (!g_qlOtherKeyBetween) {
                                    qint64 now = QDateTime::currentMSecsSinceEpoch();
                                    if (g_qlLastTapPreset == static_cast<DWORD>(preset) && (now - g_qlLastTapMs) <= 380) {
                                        g_qlLastTapPreset = 0;
                                        g_qlLastTapMs = 0;
                                        match = true;
                                    } else {
                                        g_qlLastTapPreset = static_cast<DWORD>(preset);
                                        g_qlLastTapMs = now;
                                    }
                                }
                            }
                        } else if (isDown) {
                            g_qlOtherKeyBetween = true;
                            g_qlLastTapPreset = 0;
                        }
                    } else if (isDown) {
                        bool altDown   = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
                        bool ctrlDown  = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
                        bool shiftDown = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
                        if (preset == 0 && kb->vkCode == VK_SPACE && !altDown && !ctrlDown && !shiftDown) match = true;
                        else if (preset == 1 && kb->vkCode == VK_SPACE && altDown && !ctrlDown) match = true;
                        else if (preset == 2 && kb->vkCode == VK_F3 && !altDown && !ctrlDown) match = true;
                        else if (preset == 3 && kb->vkCode == 'Q' && ctrlDown && !altDown) match = true;
                        else if (preset == 8 && kb->vkCode == VK_F4 && !altDown && !ctrlDown) match = true;
                        else if (preset == 9 && kb->vkCode == VK_TAB && !altDown && !ctrlDown) match = true;
                    }

                    if (match) {
                        if (g_qlEnginePtr->isPopupVisible()) {
                            QMetaObject::invokeMethod(g_qlEnginePtr, []() {
                                StereoQuickLookEngine::instance().closePopup();
                            }, Qt::QueuedConnection);
                            return (preset >= 5 && preset <= 7) ? CallNextHookEx(g_qlKeyHook, nCode, wParam, lParam) : 1;
                        }
                        if (g_qlEnginePtr->isAudioOverlayActive()) {
                            QMetaObject::invokeMethod(g_qlEnginePtr, []() {
                                StereoQuickLookEngine::instance().stopAudioOverlay();
                            }, Qt::QueuedConnection);
                            return (preset >= 5 && preset <= 7) ? CallNextHookEx(g_qlKeyHook, nCode, wParam, lParam) : 1;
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
                            return (preset >= 5 && preset <= 7) ? CallNextHookEx(g_qlKeyHook, nCode, wParam, lParam) : 1;
                        }
                    }
                }
            }
        }
        return CallNextHookEx(g_qlKeyHook, nCode, wParam, lParam);
    }

    // Физическая проверка координат (100% точно при любом DPI: 100%, 125%, 150%, 200%)
    LRESULT CALLBACK quickLookMouseHookProc(int nCode, WPARAM wParam, LPARAM lParam) {
        if (nCode == HC_ACTION && g_qlEnginePtr && g_qlCloseOutside.load() &&
            (wParam == WM_LBUTTONDOWN || wParam == WM_RBUTTONDOWN || wParam == WM_MBUTTONDOWN)) {
            if (g_qlEnginePtr->isPopupVisible()) {
                qint64 now = QDateTime::currentMSecsSinceEpoch();
                if (now - g_qlEnginePtr->popupOpenedAtMs() > 260) {
                    auto* ms = reinterpret_cast<MSLLHOOKSTRUCT*>(lParam);
                    if (ms && !g_qlEnginePtr->isPhysicalPointInPopup(ms->pt)) {
                        QMetaObject::invokeMethod(g_qlEnginePtr, []() {
                            StereoQuickLookEngine::instance().closePopup();
                        }, Qt::QueuedConnection);
                    }
                }
            }
        }
        return CallNextHookEx(g_qlMouseHook, nCode, wParam, lParam);
    }

    void playQuickLookFluentSound(const QString& fileName) {
        if (!QSettings().value("StereoAgent/SoundCue", true).toBool()) return;
        QString p = QCoreApplication::applicationDirPath() + "/assets/sounds/" + fileName;
        if (!QFileInfo::exists(p)) p = QDir::currentPath() + "/assets/sounds/" + fileName;
        if (QFileInfo::exists(p)) {
            const QString native = QDir::toNativeSeparators(p);
            PlaySoundW(reinterpret_cast<const wchar_t*>(native.utf16()), nullptr,
                       SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
        }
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

    QImage extractVideoFrameFfmpeg(const QString& filePath, qint64 posMs, int maxWidth = 860) {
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

    QString httpWinHttpRequest(const QString& method, const QString& urlStr, const QByteArray& body, const QString& bearerKey, int timeoutMs) {
        QUrl u(urlStr);
        if (!u.isValid() || u.host().isEmpty()) return {};
        HINTERNET hSess = WinHttpOpen(L"StereoQuickLook/2.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!hSess) return {};
        WinHttpSetTimeouts(hSess, 6000, 6000, timeoutMs, timeoutMs);
        INTERNET_PORT port = static_cast<INTERNET_PORT>(u.port(u.scheme() == "https" ? 443 : 80));
        HINTERNET hConn = WinHttpConnect(hSess, u.host().toStdWString().c_str(), port, 0);
        if (!hConn) { WinHttpCloseHandle(hSess); return {}; }
        QString path = u.path();
        if (path.isEmpty()) path = "/";
        if (u.hasQuery()) path += "?" + u.query();
        DWORD flags = (u.scheme() == "https") ? WINHTTP_FLAG_SECURE : 0;
        HINTERNET hReq = WinHttpOpenRequest(hConn, method.toStdWString().c_str(), path.toStdWString().c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
        if (!hReq) { WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess); return {}; }
        std::wstring hdrs = L"Content-Type: application/json\r\n";
        if (!bearerKey.isEmpty()) hdrs += L"Authorization: Bearer " + bearerKey.toStdWString() + L"\r\n";
        QByteArray resp;
        LPVOID optData = body.isEmpty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data());
        DWORD optLen = static_cast<DWORD>(body.size());
        if (WinHttpSendRequest(hReq, hdrs.c_str(), -1L, optData, optLen, optLen, 0) &&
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
    }

    QString tryOpenAiCompatVision(const QString& url, const QString& key, const QString& model, const QString& b64, int timeoutMs = 28000) {
        if (url.isEmpty()) return {};
        // Поддержка нативного Google Gemini API
        if (url.contains("generativelanguage.googleapis.com", Qt::CaseInsensitive)) {
            QString finalUrl = url;
            if (!finalUrl.contains("key=") && !key.isEmpty()) {
                finalUrl += (finalUrl.contains('?') ? "&key=" : "?key=") + key;
            }
            QJsonObject inlineData{{"mime_type", "image/jpeg"}, {"data", b64}};
            QJsonArray parts{
                QJsonObject{{"text", "Подробно опиши это изображение на русском языке: что на нём изображено, детали, цвета и текст (если есть)."}},
                QJsonObject{{"inline_data", inlineData}}
            };
            QJsonObject req{{"contents", QJsonArray{QJsonObject{{"parts", parts}}}}};
            QString raw = httpWinHttpRequest("POST", finalUrl, QJsonDocument(req).toJson(QJsonDocument::Compact), {}, timeoutMs);
            QJsonDocument doc = QJsonDocument::fromJson(raw.toUtf8());
            return doc.object()["candidates"].toArray().first().toObject()["content"].toObject()["parts"].toArray().first().toObject()["text"].toString().trimmed();
        }
        QJsonObject textPart{{"type", "text"}, {"text", "Подробно опиши это изображение на русском языке: объекты, сцену, детали и текст (если он есть)."}};
        QJsonObject imgPart{{"type", "image_url"}, {"image_url", QJsonObject{{"url", "data:image/jpeg;base64," + b64}}}};
        QJsonObject msg{{"role", "user"}, {"content", QJsonArray{textPart, imgPart}}};
        QJsonObject req{{"model", model.isEmpty() ? "openai" : model}, {"messages", QJsonArray{msg}}, {"max_tokens", 480}};
        QString raw = httpWinHttpRequest("POST", url, QJsonDocument(req).toJson(QJsonDocument::Compact), key, timeoutMs);
        QJsonDocument doc = QJsonDocument::fromJson(raw.toUtf8());
        QString txt = doc.object()["choices"].toArray().first().toObject()["message"].toObject()["content"].toString().trimmed();
        return txt;
    }

    QString tryOllamaVision(const QString& preferredModel, const QString& b64) {
        QString modelToUse = preferredModel.trimmed();
        if (modelToUse.isEmpty()) {
            // Автопоиск установленной vision-модели в локальной Ollama
            QString tagsRaw = httpWinHttpRequest("GET", "http://127.0.0.1:11434/api/tags", {}, {}, 3500);
            QJsonArray models = QJsonDocument::fromJson(tagsRaw.toUtf8()).object()["models"].toArray();
            const QStringList visionHints = {"vision", "llava", "vl", "minicpm", "moondream", "bakllava", "gemma3", "pixtral"};
            for (const auto& mv : models) {
                QString nm = mv.toObject()["name"].toString();
                for (const QString& h : visionHints) {
                    if (nm.contains(h, Qt::CaseInsensitive)) { modelToUse = nm; break; }
                }
                if (!modelToUse.isEmpty()) break;
            }
            if (modelToUse.isEmpty()) modelToUse = "llava";
        }
        QJsonObject req{
            {"model", modelToUse},
            {"prompt", "Подробно опиши на русском языке, что изображено на этой картинке, включая любой видимый текст."},
            {"images", QJsonArray{b64}},
            {"stream", false}
        };
        QString raw = httpWinHttpRequest("POST", "http://127.0.0.1:11434/api/generate", QJsonDocument(req).toJson(QJsonDocument::Compact), {}, 26000);
        return QJsonDocument::fromJson(raw.toUtf8()).object()["response"].toString().trimmed();
    }

    // Умный многоуровневый Vision AI: Пользовательский API -> Локальная Ollama -> Бесплатный Pollinations.ai -> Локальный анализ
    QString callVisionAi(const QImage& img, const QString& filePath) {
        QImage scaled = img.scaled(720, 720, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        QByteArray jpegBytes;
        QBuffer buf(&jpegBytes);
        buf.open(QIODevice::WriteOnly);
        scaled.save(&buf, "JPEG", 80);
        QString b64 = QString::fromLatin1(jpegBytes.toBase64());

        StereoQuickLookSettings qlSt = StereoQuickLookEngine::loadSettings();
        QSettings st("StereoTipLab", "StereoTweaker");
        QString apiUrl   = qlSt.visionApiUrl.isEmpty()   ? st.value("AiCloud/Url").toString().trimmed()   : qlSt.visionApiUrl.trimmed();
        QString apiKey   = qlSt.visionApiKey.isEmpty()   ? st.value("AiCloud/Key").toString().trimmed()   : qlSt.visionApiKey.trimmed();
        QString apiModel = qlSt.visionModel.isEmpty()    ? st.value("AiCloud/Model").toString().trimmed() : qlSt.visionModel.trimmed();

        // Режим 2: Пользовательский API (Groq / Gemini / OpenRouter / OpenAI)
        if ((qlSt.visionProvider == 0 || qlSt.visionProvider == 2) && !apiUrl.isEmpty() && !apiKey.isEmpty()) {
            QString ans = tryOpenAiCompatVision(apiUrl, apiKey, apiModel, b64);
            if (!ans.isEmpty()) return "🤖 ИИ (API):\n" + ans;
        }

        // Режим 3: Локальная Ollama Vision
        if (qlSt.visionProvider == 0 || qlSt.visionProvider == 3) {
            QString ans = tryOllamaVision(qlSt.visionProvider == 3 ? qlSt.visionModel : QString(), b64);
            if (!ans.isEmpty()) return "🤖 Локальный ИИ (Ollama):\n" + ans;
        }

        // Режим 1 / Авто: Бесплатный облачный ИИ без ключа (Pollinations.ai OpenAI Vision)
        if (qlSt.visionProvider == 0 || qlSt.visionProvider == 1) {
            QString ans = tryOpenAiCompatVision("https://text.pollinations.ai/openai", QString(), "openai", b64, 30000);
            if (!ans.isEmpty()) return "🤖 Бесплатный облачный ИИ:\n" + ans;
        }

        // Фолбэк: локальный анализ свойств изображения + подсказка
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
        QString orient = (img.width() > img.height()) ? "альбомная" : (img.height() > img.width() ? "портретная" : "квадратная");
        QFileInfo fi(filePath);
        return QString(
            "📷 Локальный анализ «%1» (%2×%3 px, %4, %5, RGB %6/%7/%8, %9).\n\n"
            "⚠ Облачный/локальный Vision ИИ сейчас недоступен. Настройте бесплатный API (Groq / Google Gemini / OpenRouter) или Ollama (llava / llama3.2-vision) во вкладке «Помощник → Stereo Quick Look»."
        ).arg(fi.fileName()).arg(img.width()).arg(img.height()).arg(orient, tone).arg(avgR).arg(avgG).arg(avgB).arg(formatSizeRu(fi.size()));
    }

    // Получить имя элемента Проводника / Рабочего стола строго под курсором через MSAA (oleacc.dll)
    // С подъёмом по дереву родителей до ROLE_SYSTEM_LISTITEM (надёжно работает в плиточном/крупном виде Win 11)
    QString accessibleItemNameAtPoint(POINT pt, bool* isListItemOut = nullptr) {
        if (isListItemOut) *isListItemOut = false;
        static HMODULE hOleAcc = LoadLibraryW(L"oleacc.dll");
        if (!hOleAcc) return {};
        using FnAccFromPt = HRESULT(WINAPI*)(POINT, IAccessible**, VARIANT*);
        static auto fnAccFromPt = reinterpret_cast<FnAccFromPt>(GetProcAddress(hOleAcc, "AccessibleObjectFromPoint"));
        if (!fnAccFromPt) return {};

        IAccessible* pAcc = nullptr;
        VARIANT varChild; VariantInit(&varChild);
        QString name;
        if (SUCCEEDED(fnAccFromPt(pt, &pAcc, &varChild)) && pAcc) {
            auto readAccName = [](IAccessible* a, const VARIANT& child) -> QString {
                BSTR bName = nullptr;
                QString res;
                if (SUCCEEDED(a->get_accName(child, &bName)) && bName) {
                    res = QString::fromWCharArray(bName).trimmed();
                    SysFreeString(bName);
                }
                return res;
            };
            auto readAccRole = [](IAccessible* a, const VARIANT& child) -> LONG {
                VARIANT vr; VariantInit(&vr);
                LONG r = 0;
                if (SUCCEEDED(a->get_accRole(child, &vr)) && vr.vt == VT_I4) r = vr.lVal;
                VariantClear(&vr);
                return r;
            };

            IAccessible* cur = pAcc;
            cur->AddRef();
            VARIANT curChild = varChild;
            for (int depth = 0; depth < 5 && cur; ++depth) {
                LONG role = readAccRole(cur, curChild);
                if (role == ROLE_SYSTEM_LISTITEM || role == ROLE_SYSTEM_OUTLINEITEM) {
                    QString nm = readAccName(cur, curChild);
                    if (nm.isEmpty() && curChild.vt == VT_I4 && curChild.lVal != CHILDID_SELF) {
                        VARIANT vSelf; VariantInit(&vSelf); vSelf.vt = VT_I4; vSelf.lVal = CHILDID_SELF;
                        nm = readAccName(cur, vSelf);
                    }
                    if (!nm.isEmpty()) {
                        name = nm;
                        if (isListItemOut) *isListItemOut = true;
                        break;
                    }
                } else if (depth == 0 && (role == ROLE_SYSTEM_GRAPHIC || role == ROLE_SYSTEM_TEXT)) {
                    QString nm = readAccName(cur, curChild);
                    if (!nm.isEmpty() && nm != "Имя" && nm != "Name") {
                        name = nm;
                        if (isListItemOut) *isListItemOut = true;
                    }
                }
                // Поднимаемся к родителю, чтобы найти сам ListItem (если курсор попал на превью или столбец)
                IDispatch* pParentDisp = nullptr;
                IAccessible* pParentAcc = nullptr;
                if (SUCCEEDED(cur->get_accParent(&pParentDisp)) && pParentDisp) {
                    pParentDisp->QueryInterface(IID_PPV_ARGS(&pParentAcc));
                    pParentDisp->Release();
                }
                cur->Release();
                cur = pParentAcc;
                VariantInit(&curChild);
                curChild.vt = VT_I4;
                curChild.lVal = CHILDID_SELF;
            }
            if (cur) cur->Release();
            pAcc->Release();
        }
        VariantClear(&varChild);
        return name;
    }
}

// ============================================================
// QuickLookImageCanvas
// ============================================================
QuickLookImageCanvas::QuickLookImageCanvas(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setMinimumSize(220, 180);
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

QSize QuickLookImageCanvas::naturalImageSize() const {
    if (m_movie && m_movie->isValid()) return m_movie->currentImage().size();
    return m_origImg.size();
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

void QuickLookImageCanvas::resetZoom() { m_zoom = 1.0; update(); }
void QuickLookImageCanvas::adjustZoom(double factor) { m_zoom = qBound(0.35, m_zoom * factor, 4.5); update(); }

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

void QuickLookImageCanvas::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        emit openRequested();
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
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

    QSizeF fitSz = QSizeF(img.size()).scaled(rect().size() - QSize(4, 4), Qt::KeepAspectRatio);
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
// Векторные иконки Windows 11 Fluent 2 + анимированная кнопка-пилюля
// ============================================================
namespace {
void drawQuickLookVectorIcon(QPainter& p, const QRectF& box, QuickLookIcon icon, const QColor& col) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const QPointF c = box.center();
    const qreal s = qMin(box.width(), box.height()) * 0.5;
    QPen pen(col, 1.75, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    switch (icon) {
    case QuickLookIcon::Prev: {
        QPainterPath path;
        path.moveTo(c.x() + s * 0.24, c.y() - s * 0.44);
        path.lineTo(c.x() - s * 0.24, c.y());
        path.lineTo(c.x() + s * 0.24, c.y() + s * 0.44);
        p.drawPath(path);
        break;
    }
    case QuickLookIcon::Next: {
        QPainterPath path;
        path.moveTo(c.x() - s * 0.24, c.y() - s * 0.44);
        path.lineTo(c.x() + s * 0.24, c.y());
        path.lineTo(c.x() - s * 0.24, c.y() + s * 0.44);
        p.drawPath(path);
        break;
    }
    case QuickLookIcon::RotateLeft: {
        QRectF arcR(c.x() - s * 0.46, c.y() - s * 0.46, s * 0.92, s * 0.92);
        p.drawArc(arcR, 125 * 16, -280 * 16);
        QPainterPath arr;
        arr.moveTo(c.x() - s * 0.44, c.y() - s * 0.14);
        arr.lineTo(c.x() - s * 0.26, c.y() - s * 0.44);
        arr.lineTo(c.x() - s * 0.04, c.y() - s * 0.22);
        p.drawPath(arr);
        break;
    }
    case QuickLookIcon::RotateRight: {
        QRectF arcR(c.x() - s * 0.46, c.y() - s * 0.46, s * 0.92, s * 0.92);
        p.drawArc(arcR, 55 * 16, 280 * 16);
        QPainterPath arr;
        arr.moveTo(c.x() + s * 0.44, c.y() - s * 0.14);
        arr.lineTo(c.x() + s * 0.26, c.y() - s * 0.44);
        arr.lineTo(c.x() + s * 0.04, c.y() - s * 0.22);
        p.drawPath(arr);
        break;
    }
    case QuickLookIcon::Loupe: {
        QPointF lc(c.x() - s * 0.12, c.y() - s * 0.12);
        qreal r = s * 0.36;
        p.drawEllipse(lc, r, r);
        p.drawLine(QPointF(lc.x() + r * 0.72, lc.y() + r * 0.72), QPointF(c.x() + s * 0.48, c.y() + s * 0.48));
        // Лёгкий плюсик внутри линзы
        QPen thin(col, 1.35, Qt::SolidLine, Qt::RoundCap);
        p.setPen(thin);
        p.drawLine(QPointF(lc.x() - r * 0.42, lc.y()), QPointF(lc.x() + r * 0.42, lc.y()));
        p.drawLine(QPointF(lc.x(), lc.y() - r * 0.42), QPointF(lc.x(), lc.y() + r * 0.42));
        break;
    }
    case QuickLookIcon::Copy: {
        QRectF backR(c.x() - s * 0.42, c.y() - s * 0.46, s * 0.56, s * 0.66);
        QRectF frontR(c.x() - s * 0.14, c.y() - s * 0.20, s * 0.56, s * 0.66);
        p.drawRoundedRect(frontR, 2.5, 2.5);
        QPainterPath backP;
        backP.moveTo(backR.left(), backR.bottom() - 2);
        backP.lineTo(backR.left(), backR.top() + 2.5);
        backP.quadTo(backR.left(), backR.top(), backR.left() + 2.5, backR.top());
        backP.lineTo(backR.right() - 2, backR.top());
        p.drawPath(backP);
        break;
    }
    case QuickLookIcon::Edit: {
        QPainterPath penP;
        penP.moveTo(c.x() - s * 0.44, c.y() + s * 0.44);
        penP.lineTo(c.x() - s * 0.34, c.y() + s * 0.10);
        penP.lineTo(c.x() + s * 0.20, c.y() - s * 0.44);
        penP.lineTo(c.x() + s * 0.44, c.y() - s * 0.20);
        penP.lineTo(c.x() - s * 0.10, c.y() + s * 0.34);
        penP.closeSubpath();
        p.drawPath(penP);
        p.drawLine(QPointF(c.x() + s * 0.08, c.y() - s * 0.32), QPointF(c.x() + s * 0.32, c.y() - s * 0.08));
        break;
    }
    case QuickLookIcon::AiSparkle: {
        // Главная 4-лучевая звезда ИИ
        QPainterPath star;
        qreal cx = c.x() - s * 0.10, cy = c.y() + s * 0.06, r = s * 0.46;
        star.moveTo(cx, cy - r);
        star.quadTo(cx, cy, cx + r, cy);
        star.quadTo(cx, cy, cx, cy + r);
        star.quadTo(cx, cy, cx - r, cy);
        star.quadTo(cx, cy, cx, cy - r);
        p.setBrush(col);
        p.setPen(Qt::NoPen);
        p.drawPath(star);
        // Маленькая звезда-спутник справа сверху
        QPainterPath mini;
        qreal mx = c.x() + s * 0.34, my = c.y() - s * 0.34, mr = s * 0.22;
        mini.moveTo(mx, my - mr);
        mini.quadTo(mx, my, mx + mr, my);
        mini.quadTo(mx, my, mx, my + mr);
        mini.quadTo(mx, my, mx - mr, my);
        mini.quadTo(mx, my, mx, my - mr);
        p.drawPath(mini);
        break;
    }
    case QuickLookIcon::SeekBack10:
    case QuickLookIcon::SeekFwd10: {
        bool isBack = (icon == QuickLookIcon::SeekBack10);
        QRectF arcR(c.x() - s * 0.48, c.y() - s * 0.48, s * 0.96, s * 0.96);
        p.drawArc(arcR, isBack ? (130 * 16) : (50 * 16), isBack ? (-275 * 16) : (275 * 16));
        QFont f("Segoe UI Variable", 7, QFont::Bold);
        f.setPixelSize(9);
        p.setFont(f);
        p.drawText(box.adjusted(0, 1, 0, 0), Qt::AlignCenter, "10");
        break;
    }
    case QuickLookIcon::Camera: {
        QRectF body(c.x() - s * 0.48, c.y() - s * 0.28, s * 0.96, s * 0.68);
        p.drawRoundedRect(body, 2.8, 2.8);
        QPainterPath topBump;
        topBump.moveTo(c.x() - s * 0.22, body.top());
        topBump.lineTo(c.x() - s * 0.14, c.y() - s * 0.44);
        topBump.lineTo(c.x() + s * 0.14, c.y() - s * 0.44);
        topBump.lineTo(c.x() + s * 0.22, body.top());
        p.drawPath(topBump);
        p.drawEllipse(QPointF(c.x(), c.y() + s * 0.06), s * 0.19, s * 0.19);
        break;
    }
    case QuickLookIcon::AudioNote: {
        p.drawLine(QPointF(c.x() - s * 0.14, c.y() + s * 0.30), QPointF(c.x() - s * 0.14, c.y() - s * 0.36));
        p.drawLine(QPointF(c.x() + s * 0.36, c.y() + s * 0.20), QPointF(c.x() + s * 0.36, c.y() - s * 0.44));
        p.drawLine(QPointF(c.x() - s * 0.14, c.y() - s * 0.36), QPointF(c.x() + s * 0.36, c.y() - s * 0.44));
        p.setBrush(col);
        p.drawEllipse(QPointF(c.x() - s * 0.26, c.y() + s * 0.30), s * 0.14, s * 0.11);
        p.drawEllipse(QPointF(c.x() + s * 0.24, c.y() + s * 0.20), s * 0.14, s * 0.11);
        break;
    }
    case QuickLookIcon::GifFilm: {
        QRectF fr(c.x() - s * 0.50, c.y() - s * 0.36, s * 1.00, s * 0.72);
        p.drawRoundedRect(fr, 2.8, 2.8);
        QFont f("Segoe UI Variable", 7, QFont::Bold);
        f.setPixelSize(8);
        p.setFont(f);
        p.drawText(fr, Qt::AlignCenter, "GIF");
        break;
    }
    case QuickLookIcon::Play: {
        QPainterPath tri;
        tri.moveTo(c.x() - s * 0.26, c.y() - s * 0.38);
        tri.lineTo(c.x() + s * 0.40, c.y());
        tri.lineTo(c.x() - s * 0.26, c.y() + s * 0.38);
        tri.closeSubpath();
        p.setBrush(col);
        p.drawPath(tri);
        break;
    }
    case QuickLookIcon::LinkPath: {
        p.save();
        p.translate(c);
        p.rotate(-45.0);
        p.drawRoundedRect(QRectF(-s * 0.48, -s * 0.18, s * 0.46, s * 0.36), s * 0.18, s * 0.18);
        p.drawRoundedRect(QRectF(s * 0.02, -s * 0.18, s * 0.46, s * 0.36), s * 0.18, s * 0.18);
        p.drawLine(QPointF(-s * 0.16, 0), QPointF(s * 0.16, 0));
        p.restore();
        break;
    }
    case QuickLookIcon::OpenExternal: {
        QPainterPath sq;
        qreal l = c.x() - s * 0.42, t = c.y() - s * 0.42, r = c.x() + s * 0.42, b = c.y() + s * 0.42;
        sq.moveTo(c.x() - s * 0.04, t);
        sq.lineTo(l + 2.5, t);
        sq.quadTo(l, t, l, t + 2.5);
        sq.lineTo(l, b - 2.5);
        sq.quadTo(l, b, l + 2.5, b);
        sq.lineTo(r - 2.5, b);
        sq.quadTo(r, b, r, b - 2.5);
        sq.lineTo(r, c.y() + s * 0.04);
        p.drawPath(sq);
        p.drawLine(QPointF(c.x() - s * 0.06, c.y() + s * 0.06), QPointF(r, t));
        QPainterPath arr;
        arr.moveTo(c.x() + s * 0.10, t);
        arr.lineTo(r, t);
        arr.lineTo(r, c.y() - s * 0.10);
        p.drawPath(arr);
        break;
    }
    case QuickLookIcon::Folder: {
        QPainterPath fld;
        qreal l = c.x() - s * 0.48, t = c.y() - s * 0.36, r = c.x() + s * 0.48, b = c.y() + s * 0.38;
        fld.moveTo(l, t + 2.2);
        fld.quadTo(l, t, l + 2.2, t);
        fld.lineTo(c.x() - s * 0.10, t);
        fld.lineTo(c.x() + s * 0.04, t + s * 0.16);
        fld.lineTo(r - 2.2, t + s * 0.16);
        fld.quadTo(r, t + s * 0.16, r, t + s * 0.16 + 2.2);
        fld.lineTo(r, b - 2.2);
        fld.quadTo(r, b, r - 2.2, b);
        fld.lineTo(l + 2.2, b);
        fld.quadTo(l, b, l, b - 2.2);
        fld.closeSubpath();
        p.drawPath(fld);
        break;
    }
    case QuickLookIcon::Trash: {
        // Крышка корзины
        p.drawLine(QPointF(c.x() - s * 0.44, c.y() - s * 0.28), QPointF(c.x() + s * 0.44, c.y() - s * 0.28));
        p.drawRoundedRect(QRectF(c.x() - s * 0.16, c.y() - s * 0.46, s * 0.32, s * 0.18), 1.5, 1.5);
        // Корпус корзины
        QPainterPath bin;
        bin.moveTo(c.x() - s * 0.34, c.y() - s * 0.26);
        bin.lineTo(c.x() - s * 0.26, c.y() + s * 0.44);
        bin.lineTo(c.x() + s * 0.26, c.y() + s * 0.44);
        bin.lineTo(c.x() + s * 0.34, c.y() - s * 0.26);
        p.drawPath(bin);
        // Две вертикальные прорези
        p.drawLine(QPointF(c.x() - s * 0.10, c.y() - s * 0.10), QPointF(c.x() - s * 0.08, c.y() + s * 0.28));
        p.drawLine(QPointF(c.x() + s * 0.10, c.y() - s * 0.10), QPointF(c.x() + s * 0.08, c.y() + s * 0.28));
        break;
    }
    }
    p.restore();
}

class QuickLookPillButton : public QPushButton {
public:
    QuickLookPillButton(QuickLookIcon icon, const QString& pillLabel, const QString& tooltip,
                        bool accent, bool checkable, QuickLookBottomDock* dock)
        : QPushButton(dock), m_icon(icon), m_label(pillLabel), m_accent(accent), m_dock(dock) {
        setToolTip(tooltip);
        setCheckable(checkable);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::NoFocus);
        setAttribute(Qt::WA_Hover, true);

        QFont f("Segoe UI Variable", 9, QFont::DemiBold);
        f.setPixelSize(12);
        QFontMetrics fm(f);
        m_collapsedW = 36;
        m_expandedW = m_collapsedW + fm.horizontalAdvance(m_label) + 14;
        setFixedSize(m_collapsedW, 36);

        m_anim = new QVariantAnimation(this);
        m_anim->setEasingCurve(QEasingCurve::OutCubic);
        connect(m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
            m_expandT = v.toReal();
            int w = m_collapsedW + qRound((m_expandedW - m_collapsedW) * m_expandT);
            if (width() != w) {
                setFixedWidth(w);
                if (m_dock) m_dock->recenterForDynamicWidth();
            }
            update();
        });
    }

protected:
    void enterEvent(QEnterEvent* ev) override {
        QPushButton::enterEvent(ev);
        if (!isEnabled()) return;
        m_anim->stop();
        m_anim->setDuration(190);
        m_anim->setStartValue(m_expandT);
        m_anim->setEndValue(1.0);
        m_anim->start();
    }

    void leaveEvent(QEvent* ev) override {
        QPushButton::leaveEvent(ev);
        m_anim->stop();
        m_anim->setDuration(160);
        m_anim->setStartValue(m_expandT);
        m_anim->setEndValue(0.0);
        m_anim->start();
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        const qreal rad = r.height() * 0.5;
        const bool active = isChecked();
        const qreal t = m_expandT;

        QColor bg, border, fg;
        if (!isEnabled()) {
            bg = QColor(255, 255, 255, 10);
            border = QColor(255, 255, 255, 18);
            fg = QColor(255, 255, 255, 70);
        } else if (m_accent) {
            bg = QColor(int(96 + 28 * t), int(205 + 18 * t), 255, 248);
            border = QColor(180, 238, 255, int(110 + 90 * t));
            fg = QColor(10, 14, 20);
        } else if (active) {
            bg = QColor(96, 205, 255, int(92 + 38 * t));
            border = QColor(96, 205, 255, 215);
            fg = QColor(255, 255, 255);
        } else {
            bg = QColor(int(255 - 159 * t), int(255 - 50 * t), 255, int(20 + 46 * t));
            border = QColor(int(255 - 159 * t), int(255 - 50 * t), 255, int(34 + 135 * t));
            fg = QColor(244, 246, 250);
        }

        p.setBrush(bg);
        p.setPen(QPen(border, 1.0));
        p.drawRoundedRect(r, rad, rad);

        // Векторная иконка слева в зоне 36x36
        drawQuickLookVectorIcon(p, QRectF(4, 4, 28, 28), m_icon, fg);

        // Плавное появление подписи внутри раздвинутой пилюли
        if (t > 0.12 && width() > m_collapsedW + 4) {
            const qreal textAlpha = qBound(0.0, (t - 0.15) / 0.85, 1.0);
            QColor tc = fg;
            tc.setAlpha(int(tc.alpha() * textAlpha));
            p.setPen(tc);
            QFont f("Segoe UI Variable", 9, QFont::DemiBold);
            f.setPixelSize(12);
            p.setFont(f);
            QRectF textR(34, 0, width() - 42, height());
            p.save();
            p.setClipRect(r.adjusted(2, 0, -4, 0));
            p.drawText(textR, Qt::AlignVCenter | Qt::AlignLeft, m_label);
            p.restore();
        }
    }

private:
    QuickLookIcon m_icon;
    QString m_label;
    bool m_accent = false;
    QuickLookBottomDock* m_dock = nullptr;
    QVariantAnimation* m_anim = nullptr;
    qreal m_expandT = 0.0;
    int m_collapsedW = 36;
    int m_expandedW = 100;
};
} // namespace

// ============================================================
// QuickLookBottomDock (плавно вылетает снизу предпросмотра, кнопки-пилюли)
// ============================================================
QuickLookBottomDock::QuickLookBottomDock(QWidget* parent)
    : QWidget(parent, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool | Qt::WindowDoesNotAcceptFocus) {
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    m_row = new QHBoxLayout(this);
    m_row->setContentsMargins(10, 6, 10, 6);
    m_row->setSpacing(6);
    m_geoAnim = new QPropertyAnimation(this, "geometry", this);
    m_geoAnim->setEasingCurve(QEasingCurve::OutCubic);
    m_opAnim = new QPropertyAnimation(this, "windowOpacity", this);
    connect(m_geoAnim, &QPropertyAnimation::finished, this, [this]() { m_isFlying = false; });
    connect(m_opAnim, &QPropertyAnimation::finished, this, [this]() {
        if (windowOpacity() <= 0.05) {
            m_isFlying = false;
            hide();
        }
    });
}

void QuickLookBottomDock::clearButtons() {
    while (QLayoutItem* it = m_row->takeAt(0)) {
        if (QWidget* w = it->widget()) { w->hide(); w->deleteLater(); }
        delete it;
    }
}

QPushButton* QuickLookBottomDock::addToolButton(QuickLookIcon icon, const QString& pillLabel, const QString& tooltip, bool accent, bool checkable) {
    auto* btn = new QuickLookPillButton(icon, pillLabel, tooltip, accent, checkable, this);
    m_row->addWidget(btn);
    return btn;
}

void QuickLookBottomDock::recenterForDynamicWidth() {
    if (!isVisible() || m_isFlying) return;
    m_row->activate();
    QSize sz = sizeHint();
    int w = qMax(sz.width(), 120);
    int h = qMax(sz.height(), 48);
    QScreen* scr = QGuiApplication::screenAt(QPoint(m_anchorCenterX, m_anchorY));
    if (!scr) scr = QGuiApplication::primaryScreen();
    QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);
    int x = qBound(avail.left() + 8, m_anchorCenterX - w / 2, avail.right() - w - 8);
    setGeometry(x, m_anchorY, w, h);
    update();
}

void QuickLookBottomDock::flyOutUnder(const QRect& popupRect) {
    m_row->activate();
    adjustSize();
    QSize sz = sizeHint();
    int w = qMax(sz.width(), 180);
    int h = qMax(sz.height(), 48);
    m_anchorCenterX = popupRect.center().x();
    QScreen* scr = QGuiApplication::screenAt(popupRect.center());
    if (!scr) scr = QGuiApplication::primaryScreen();
    QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);
    int cx = qBound(avail.left() + 8, m_anchorCenterX - w / 2, avail.right() - w - 8);
    int endY = qMin(popupRect.bottom() + 8, avail.bottom() - h - 8);
    int startY = popupRect.bottom() - h + 4;
    m_anchorY = endY;

    m_isFlying = true;
    m_geoAnim->stop();
    m_opAnim->stop();
    setGeometry(cx, startY, w, h);
    setWindowOpacity(0.0);
    show();
    raise();

    m_geoAnim->setDuration(230);
    m_geoAnim->setStartValue(QRect(cx, startY, w, h));
    m_geoAnim->setEndValue(QRect(cx, endY, w, h));
    m_geoAnim->start();

    m_opAnim->setDuration(200);
    m_opAnim->setStartValue(0.0);
    m_opAnim->setEndValue(1.0);
    m_opAnim->start();
}

void QuickLookBottomDock::flyInAndHide(const QRect& popupRect) {
    if (!isVisible()) return;
    m_isFlying = true;
    m_geoAnim->stop();
    m_opAnim->stop();
    QRect cur = geometry();
    QRect target(cur.x(), popupRect.bottom() - cur.height() + 4, cur.width(), cur.height());
    m_geoAnim->setDuration(150);
    m_geoAnim->setStartValue(cur);
    m_geoAnim->setEndValue(target);
    m_opAnim->setDuration(140);
    m_opAnim->setStartValue(windowOpacity());
    m_opAnim->setEndValue(0.0);
    m_geoAnim->start();
    m_opAnim->start();
}

void QuickLookBottomDock::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setBrush(QColor(28, 28, 30, 240));
    p.setPen(QPen(QColor(255, 255, 255, 38), 1.0));
    p.drawRoundedRect(rect().adjusted(1, 1, -1, -1), 24, 24);
}

// ============================================================
// StereoQuickLookPopup (Windows 11 Fluent 2 + 4 3D-квадратика по углам + адаптация под фото)
// ============================================================
StereoQuickLookPopup::StereoQuickLookPopup(QWidget* parent)
    : QWidget(parent, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool) {
    setAttribute(Qt::WA_TranslucentBackground);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    resize(740, 540);
    setupUi();
    m_dock = new QuickLookBottomDock(nullptr);
    Win11Backdrop::applyToWidget(this, Win11Backdrop::Material::Acrylic, true);

    m_cornerTimer = new QTimer(this);
    m_cornerTimer->setInterval(33);
    connect(m_cornerTimer, &QTimer::timeout, this, [this]() {
        if (!isVisible()) return;
        m_cornerPhase += 0.055;
        update();
    });
}

StereoQuickLookPopup::~StereoQuickLookPopup() {
    stopMedia();
    if (m_dock) { m_dock->hide(); delete m_dock; m_dock = nullptr; }
}

HWND StereoQuickLookPopup::dockHwnd() const {
    return (m_dock && m_dock->isVisible()) ? reinterpret_cast<HWND>(m_dock->winId()) : nullptr;
}

bool StereoQuickLookPopup::isPointInsidePopupOrDockPhysical(POINT pt) const {
    if (isVisible()) {
        RECT rc{};
        if (GetWindowRect(reinterpret_cast<HWND>(winId()), &rc) && PtInRect(&rc, pt)) return true;
    }
    if (m_dock && m_dock->isVisible()) {
        RECT rcd{};
        if (GetWindowRect(reinterpret_cast<HWND>(m_dock->winId()), &rcd) && PtInRect(&rcd, pt)) return true;
    }
    return false;
}

void StereoQuickLookPopup::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const qreal splitT = qBound(0.0, qreal(width() - 56) / qMax<qreal>(1.0, m_targetPopupW - 56), 1.0);
    QRectF cardR = QRectF(rect()).adjusted(6, 6, -6, -6);
    p.setBrush(QColor(32, 32, 32, int(244 * splitT)));
    p.setPen(QPen(QColor(255, 255, 255, int(30 * splitT)), 1.0));
    p.drawRoundedRect(cardR, 12, 12);
    // Плавный морфинг 4 3D-квадратиков Windows 11 от центра к 4 углам окна без прыжков!
    StereoAiOrb::drawAnimatedTiles(p, cardR, m_cornerPhase, splitT, 0.0, m_topRightTileHover);
}

void StereoQuickLookPopup::mouseMoveEvent(QMouseEvent* event) {
    bool over = QRectF(width() - 34, 0, 34, 34).contains(event->position());
    if (over != m_topRightTileHover) {
        m_topRightTileHover = over;
        if (over) setCursor(Qt::PointingHandCursor);
        else unsetCursor();
        update();
    }
    QWidget::mouseMoveEvent(event);
}

void StereoQuickLookPopup::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && QRectF(width() - 34, 0, 34, 34).contains(event->position())) {
        m_topRightTileHover = false;
        unsetCursor();
        closeWithAnimation();
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void StereoQuickLookPopup::leaveEvent(QEvent* event) {
    if (m_topRightTileHover) {
        m_topRightTileHover = false;
        unsetCursor();
        update();
    }
    QWidget::leaveEvent(event);
}

void StereoQuickLookPopup::setupUi() {
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(16, 14, 16, 12);
    outer->setSpacing(8);

    // Компактная шапка Windows 11
    auto* head = new QHBoxLayout();
    head->setSpacing(8);
    m_headerTitle = new QLabel("Файл", this);
    m_headerTitle->setStyleSheet("color:#FFFFFF;font-family:'Segoe UI Variable','Segoe UI',sans-serif;font-size:13px;font-weight:600;background:transparent;");
    m_headerMeta = new QLabel("", this);
    m_headerMeta->setStyleSheet("color:rgba(255,255,255,0.60);font-size:11px;background:transparent;");
    auto* closeBtn = new QPushButton("✕", this);
    closeBtn->setFixedSize(28, 24);
    closeBtn->setCursor(Qt::PointingHandCursor);
    closeBtn->setStyleSheet("QPushButton{background:transparent;color:rgba(255,255,255,0.78);border:none;border-radius:6px;font-size:12px;}QPushButton:hover{background:#C42B1C;color:#FFFFFF;}");
    connect(closeBtn, &QPushButton::clicked, this, &StereoQuickLookPopup::closeWithAnimation);

    head->addWidget(m_headerTitle, 1);
    head->addWidget(m_headerMeta);
    head->addWidget(closeBtn);
    outer->addLayout(head);

    m_stack = new QStackedWidget(this);

    // === Страница 0: Фото (чистое полотно, все кнопки в вылетающем нижнем доке!) ===
    auto* imgPage = new QWidget(m_stack);
    auto* il = new QVBoxLayout(imgPage);
    il->setContentsMargins(0, 0, 0, 0);
    il->setSpacing(6);
    m_imgCanvas = new QuickLookImageCanvas(imgPage);
    connect(m_imgCanvas, &QuickLookImageCanvas::openRequested, this, [this]() {
        if (!m_filePath.isEmpty()) QDesktopServices::openUrl(QUrl::fromLocalFile(m_filePath));
    });
    il->addWidget(m_imgCanvas, 1);

    m_aiResultBox = new QTextBrowser(imgPage);
    m_aiResultBox->setMaximumHeight(115);
    m_aiResultBox->setVisible(false);
    m_aiResultBox->setStyleSheet("QTextBrowser{background:#272727;color:#F3F3F3;border:1px solid rgba(255,255,255,0.10);border-radius:8px;padding:8px;font-size:11.5px;}");
    il->addWidget(m_aiResultBox);
    m_stack->addWidget(imgPage);

    // === Страница 1: Видео / Аудио ===
    auto* mediaPage = new QWidget(m_stack);
    auto* ml = new QVBoxLayout(mediaPage);
    ml->setContentsMargins(0, 0, 0, 0);
    ml->setSpacing(7);

    m_mediaPreviewLbl = new QLabel("🎬 Загрузка медиа через FFmpeg…", mediaPage);
    m_mediaPreviewLbl->setMinimumHeight(240);
    m_mediaPreviewLbl->setAlignment(Qt::AlignCenter);
    m_mediaPreviewLbl->setStyleSheet("QLabel{background:#181818;color:rgba(255,255,255,0.75);border:1px solid rgba(255,255,255,0.08);border-radius:8px;font-size:13px;}");
    ml->addWidget(m_mediaPreviewLbl, 1);

    m_mediaInfoLbl = new QLabel("", mediaPage);
    m_mediaInfoLbl->setStyleSheet("color:rgba(255,255,255,0.68);font-size:11px;background:transparent;");
    ml->addWidget(m_mediaInfoLbl);

    auto* seekRow = new QHBoxLayout();
    seekRow->setSpacing(6);
    m_playPauseBtn = new QPushButton("▶", mediaPage);
    m_playPauseBtn->setFixedWidth(34);
    m_playPauseBtn->setStyleSheet("QPushButton{background:#60CDFF;color:#000000;border:none;border-radius:6px;padding:4px;font-weight:700;}QPushButton:hover{background:#7CD6FF;}");
    m_seekSlider = new QSlider(Qt::Horizontal, mediaPage);
    m_seekSlider->setRange(0, 1000);
    m_seekSlider->setStyleSheet("QSlider::groove:horizontal{height:4px;background:rgba(255,255,255,0.18);border-radius:2px;}QSlider::sub-page:horizontal{background:#60CDFF;border-radius:2px;}QSlider::handle:horizontal{background:#FFFFFF;border:2px solid #60CDFF;width:14px;height:14px;margin:-6px 0;border-radius:8px;}");
    m_timeLbl = new QLabel("00:00 / 00:00", mediaPage);
    m_timeLbl->setStyleSheet("color:#F3F3F3;font-size:11px;font-family:'Consolas',monospace;");
    m_volSlider = new QSlider(Qt::Horizontal, mediaPage);
    m_volSlider->setRange(0, 1000);
    m_volSlider->setValue(StereoQuickLookEngine::loadSettings().defaultVolume * 10);
    m_volSlider->setFixedWidth(68);

    connect(m_playPauseBtn, &QPushButton::clicked, this, &StereoQuickLookPopup::togglePlayPause);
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
    seekRow->addWidget(m_seekSlider, 1);
    seekRow->addWidget(m_timeLbl);
    seekRow->addWidget(new QLabel("🔊", mediaPage));
    seekRow->addWidget(m_volSlider);
    ml->addLayout(seekRow);
    m_stack->addWidget(mediaPage);

    // === Страница 2: Текст / Код / Архивы ===
    auto* txtPage = new QWidget(m_stack);
    auto* tl = new QVBoxLayout(txtPage);
    tl->setContentsMargins(0, 0, 0, 0);
    m_textEdit = new QPlainTextEdit(txtPage);
    m_textEdit->setReadOnly(true);
    m_textEdit->setStyleSheet("QPlainTextEdit{background:#1B1B1B;color:#F3F3F3;border:1px solid rgba(255,255,255,0.09);border-radius:8px;padding:8px;font-family:'Cascadia Mono','Consolas',monospace;font-size:12px;}");
    tl->addWidget(m_textEdit, 1);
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

    // === Страница 4: Папки (список с иконками и размером справа) ===
    auto* folderPage = new QWidget(m_stack);
    auto* fl = new QVBoxLayout(folderPage);
    fl->setContentsMargins(0, 0, 0, 0);
    m_folderTree = new QTreeWidget(folderPage);
    m_folderTree->setColumnCount(2);
    m_folderTree->setHeaderLabels({"Имя", "Размер"});
    m_folderTree->setRootIsDecorated(false);
    m_folderTree->setUniformRowHeights(true);
    m_folderTree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_folderTree->setAlternatingRowColors(false);
    m_folderTree->setIconSize(QSize(18, 18));
    m_folderTree->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_folderTree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_folderTree->header()->setStretchLastSection(false);
    m_folderTree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_folderTree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_folderTree->setStyleSheet(
        "QTreeWidget { background: #1B1B1B; color: #F3F3F3; border: 1px solid rgba(255,255,255,0.09); border-radius: 8px; padding: 4px; font-family: 'Segoe UI Variable','Segoe UI',sans-serif; font-size: 12px; outline: none; }"
        "QTreeWidget::item { padding: 4px 6px; border-radius: 5px; }"
        "QTreeWidget::item:hover { background: rgba(255,255,255,0.07); }"
        "QTreeWidget::item:selected { background: rgba(96,205,255,0.22); color: #FFFFFF; }"
        "QHeaderView::section { background: #222224; color: rgba(255,255,255,0.68); border: none; border-bottom: 1px solid rgba(255,255,255,0.08); padding: 5px 8px; font-weight: 600; font-size: 11px; }"
    );
    connect(m_folderTree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item, int) {
        if (!item) return;
        const QString p = item->data(0, Qt::UserRole).toString();
        if (!p.isEmpty()) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(p));
        }
    });
    connect(m_folderTree, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QTreeWidgetItem* item = m_folderTree->itemAt(pos);
        if (!item) return;
        if (!item->isSelected()) {
            m_folderTree->clearSelection();
            item->setSelected(true);
        }
        const QString p = item->data(0, Qt::UserRole).toString();
        const int selCount = m_folderTree->selectedItems().size();
        QMenu m(this);
        m.setStyleSheet(
            "QMenu { background: #242427; color: #F3F3F3; border: 1px solid rgba(255,255,255,0.14); border-radius: 8px; padding: 5px; }"
            "QMenu::item { padding: 6px 14px; border-radius: 5px; }"
            "QMenu::item:selected { background: rgba(96,205,255,0.24); color: #FFFFFF; }"
        );
        m.addAction(selCount > 1 ? QString("📂 Открыть выбранные (%1)").arg(selCount) : "📂 Открыть", this, [this]() {
            for (QTreeWidgetItem* it : m_folderTree->selectedItems()) {
                const QString path = it->data(0, Qt::UserRole).toString();
                if (!path.isEmpty()) QDesktopServices::openUrl(QUrl::fromLocalFile(path));
            }
        });
        if (selCount == 1 && !p.isEmpty()) {
            m.addAction("👁 Открыть в предпросмотре", this, [this, p]() {
                openForFile(p, m_lastAnchorPos);
            });
            m.addAction("📁 Показать в Проводнике", this, [p]() {
                QProcess::startDetached("explorer.exe", {"/select,", QDir::toNativeSeparators(p)});
            });
        }
        m.addSeparator();
        m.addAction(selCount > 1 ? QString("🗑 Удалить выбранные (%1) в Корзину").arg(selCount) : "🗑 Удалить в Корзину (Del)",
                    this, &StereoQuickLookPopup::deleteSelectedFolderItems);
        m.exec(m_folderTree->viewport()->mapToGlobal(pos));
    });
    fl->addWidget(m_folderTree, 1);
    m_stack->addWidget(folderPage);

    outer->addWidget(m_stack, 1);

    m_statusLbl = new QLabel("Esc / Пробел / клик вне окна — закрыть", this);
    m_statusLbl->setStyleSheet("color:rgba(255,255,255,0.52);font-size:10.5px;");
    outer->addWidget(m_statusLbl);

    m_mediaTimer = new QTimer(this);
    m_mediaTimer->setInterval(250);
    connect(m_mediaTimer, &QTimer::timeout, this, &StereoQuickLookPopup::updateMediaTick);
}

void StereoQuickLookPopup::rebuildBottomDock() {
    if (!m_dock) return;
    m_dock->clearButtons();
    m_loupeBtn = nullptr;
    m_aiVisionBtn = nullptr;

    int page = m_stack->currentIndex();
    if (page == 0) {
        auto* prevB = m_dock->addToolButton(QuickLookIcon::Prev, "Назад", "Предыдущее фото (←)");
        auto* nextB = m_dock->addToolButton(QuickLookIcon::Next, "Далее", "Следующее фото (→)");
        prevB->setEnabled(m_siblingImages.size() > 1);
        nextB->setEnabled(m_siblingImages.size() > 1);
        connect(prevB, &QPushButton::clicked, this, [this]() { stepSiblingImage(-1); });
        connect(nextB, &QPushButton::clicked, this, [this]() { stepSiblingImage(+1); });

        auto* rotL = m_dock->addToolButton(QuickLookIcon::RotateLeft, "−90°", "Повернуть на −90°");
        auto* rotR = m_dock->addToolButton(QuickLookIcon::RotateRight, "+90°", "Повернуть на +90°");
        connect(rotL, &QPushButton::clicked, this, [this]() { m_imgCanvas->rotateBy(-90); });
        connect(rotR, &QPushButton::clicked, this, [this]() { m_imgCanvas->rotateBy(+90); });

        m_loupeBtn = m_dock->addToolButton(QuickLookIcon::Loupe, "Лупа", "Экранная лупа 2.8x", false, true);
        connect(m_loupeBtn, &QPushButton::clicked, this, [this](bool on) { m_imgCanvas->setLoupeEnabled(on); });

        auto* copyB = m_dock->addToolButton(QuickLookIcon::Copy, "Копировать", "Копировать изображение");
        connect(copyB, &QPushButton::clicked, this, [this]() {
            QImage im = m_imgCanvas->currentRenderedImage();
            if (!im.isNull()) { QApplication::clipboard()->setImage(im); m_statusLbl->setText("✓ Изображение скопировано."); }
        });

        auto* editB = m_dock->addToolButton(QuickLookIcon::Edit, "Изменить", "Изменить в «Фотографии Windows 11»");
        connect(editB, &QPushButton::clicked, this, &StereoQuickLookPopup::openInWin11PhotosEdit);

        m_aiVisionBtn = m_dock->addToolButton(QuickLookIcon::AiSparkle, "ИИ-описание", "Распознать и описать фото через ИИ");
        connect(m_aiVisionBtn, &QPushButton::clicked, this, &StereoQuickLookPopup::recognizeImageWithAi);
    } else if (page == 1) {
        auto* b10 = m_dock->addToolButton(QuickLookIcon::SeekBack10, "−10 сек", "Назад на 10 секунд");
        auto* f10 = m_dock->addToolButton(QuickLookIcon::SeekFwd10, "+10 сек", "Вперёд на 10 секунд");
        connect(b10, &QPushButton::clicked, this, [this]() { seekMediaMs(qMax<qint64>(0, m_currentPosMs - 10000)); });
        connect(f10, &QPushButton::clicked, this, [this]() { seekMediaMs(qMin(m_mediaDurationMs > 0 ? m_mediaDurationMs : m_currentPosMs + 10000, m_currentPosMs + 10000)); });
        if (m_mediaIsVideo) {
            auto* snapB = m_dock->addToolButton(QuickLookIcon::Camera, "Снимок", "Сохранить текущий кадр PNG");
            auto* mp3B  = m_dock->addToolButton(QuickLookIcon::AudioNote, "В MP3", "Извлечь аудиодорожку в MP3");
            auto* gifB  = m_dock->addToolButton(QuickLookIcon::GifFilm, "В GIF", "Создать 5-сек GIF с текущей секунды");
            connect(snapB, &QPushButton::clicked, this, &StereoQuickLookPopup::saveCurrentVideoFrame);
            connect(mp3B,  &QPushButton::clicked, this, [this]() { quickConvertMedia("mp3"); });
            connect(gifB,  &QPushButton::clicked, this, [this]() { quickConvertMedia("gif"); });
        }
        if (!StereoQuickLookEngine::findFfplayPath().isEmpty()) {
            auto* ffB = m_dock->addToolButton(QuickLookIcon::Play, "FFplay", "Открыть в полном плеере FFplay");
            connect(ffB, &QPushButton::clicked, this, [this]() {
                QString fp = StereoQuickLookEngine::findFfplayPath();
                if (!fp.isEmpty() && !m_filePath.isEmpty()) {
                    stopMedia();
                    QProcess::startDetached(fp, {"-autoexit", "-window_title", QFileInfo(m_filePath).fileName(), m_filePath});
                }
            });
        }
    } else if (page == 2) {
        auto* cpT = m_dock->addToolButton(QuickLookIcon::Copy, "Текст", "Скопировать текст");
        auto* cpP = m_dock->addToolButton(QuickLookIcon::LinkPath, "Путь", "Скопировать путь к файлу");
        connect(cpT, &QPushButton::clicked, this, [this]() { QApplication::clipboard()->setText(m_textEdit->toPlainText()); m_statusLbl->setText("✓ Текст скопирован."); });
        connect(cpP, &QPushButton::clicked, this, [this]() { QApplication::clipboard()->setText(m_filePath); m_statusLbl->setText("✓ Путь скопирован."); });
    }

    auto* openB = m_dock->addToolButton(QuickLookIcon::OpenExternal, "Открыть", "Открыть файл стандартным приложением", true);
    auto* dirB  = m_dock->addToolButton(QuickLookIcon::Folder, "В папке", "Показать в Проводнике");
    auto* delB  = m_dock->addToolButton(QuickLookIcon::Trash, "Удалить", "Переместить файл в Корзину Windows");
    delB->setStyleSheet("QPushButton{color:#FF7B89;}");
    connect(openB, &QPushButton::clicked, this, [this]() {
        if (m_stack && m_stack->currentIndex() == 4 && m_folderTree && !m_folderTree->selectedItems().isEmpty()) {
            for (QTreeWidgetItem* it : m_folderTree->selectedItems()) {
                const QString p = it->data(0, Qt::UserRole).toString();
                if (!p.isEmpty()) QDesktopServices::openUrl(QUrl::fromLocalFile(p));
            }
            return;
        }
        if (!m_filePath.isEmpty()) QDesktopServices::openUrl(QUrl::fromLocalFile(m_filePath));
    });
    connect(dirB, &QPushButton::clicked, this, [this]() {
        if (m_stack && m_stack->currentIndex() == 4 && m_folderTree && !m_folderTree->selectedItems().isEmpty()) {
            const QString p = m_folderTree->selectedItems().first()->data(0, Qt::UserRole).toString();
            if (!p.isEmpty()) {
                QProcess::startDetached("explorer.exe", {"/select,", QDir::toNativeSeparators(p)});
                return;
            }
        }
        if (!m_filePath.isEmpty()) QProcess::startDetached("explorer.exe", {"/select,", QDir::toNativeSeparators(m_filePath)});
    });
    connect(delB, &QPushButton::clicked, this, [this]() {
        if (m_stack && m_stack->currentIndex() == 4 && m_folderTree && !m_folderTree->selectedItems().isEmpty()) {
            deleteSelectedFolderItems();
            return;
        }
        if (m_filePath.isEmpty()) return;
        const QString targetPath = m_filePath;
        const QString fileName = QFileInfo(targetPath).fileName();
        QMessageBox msg(this);
        msg.setWindowFlags(msg.windowFlags() | Qt::WindowStaysOnTopHint);
        msg.setWindowTitle("Удалить файл в Корзину");
        msg.setText(QString("Переместить «%1» в Корзину Windows?").arg(fileName));
        msg.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
        msg.setDefaultButton(QMessageBox::No);
        msg.button(QMessageBox::Yes)->setText("В Корзину");
        msg.button(QMessageBox::No)->setText("Отмена");
        if (msg.exec() != QMessageBox::Yes) return;

        // Освобождаем медиа и QMovie перед удалением, чтобы Windows не блокировала файл
        stopMedia();
        if (m_imgCanvas) m_imgCanvas->setDirectImage(QImage());

        std::wstring wFrom = QDir::toNativeSeparators(targetPath).toStdWString();
        wFrom.push_back(L'\0');
        SHFILEOPSTRUCTW op{};
        op.wFunc = FO_DELETE;
        op.pFrom = wFrom.c_str();
        op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
        const int res = SHFileOperationW(&op);
        if (res == 0 && !op.fAnyOperationsAborted) {
            int curIdx = m_siblingImages.indexOf(targetPath);
            if (curIdx >= 0) m_siblingImages.removeAt(curIdx);
            if (!m_siblingImages.isEmpty()) {
                int nextIdx = qBound(0, curIdx >= 0 ? curIdx : 0, m_siblingImages.size() - 1);
                m_siblingIdx = nextIdx;
                openForFile(m_siblingImages[nextIdx], m_lastAnchorPos);
                if (m_statusLbl) m_statusLbl->setText(QString("✓ «%1» перемещён в Корзину.").arg(fileName));
            } else {
                closeWithAnimation();
            }
        } else {
            if (m_statusLbl) m_statusLbl->setText("⚠ Не удалось удалить файл (возможно, он занят другой программой).");
        }
    });
}

void StereoQuickLookPopup::adaptWindowRectForContent(const QSize& contentSz, const QPoint& anchorPos, bool animateOpen) {
    QScreen* scr = QGuiApplication::screenAt(anchorPos);
    if (!scr) scr = QGuiApplication::primaryScreen();
    QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);

    auto st = StereoQuickLookEngine::loadSettings();
    QSize maxSz = (st.windowSizePreset == 0) ? QSize(580, 440)
                : (st.windowSizePreset == 2) ? QSize(940, 680)
                : (st.windowSizePreset == 3) ? QSize(qBound(360, st.customWidth, 1600), qBound(280, st.customHeight, 1100))
                                             : QSize(740, 560);
    maxSz.setWidth(qMin(maxSz.width(), avail.width() - 48));
    maxSz.setHeight(qMin(maxSz.height(), avail.height() - 104));

    QSize targetSz = maxSz;
    if (contentSz.isValid() && contentSz.width() > 0 && contentSz.height() > 0) {
        const int chromeW = 36;
        const int chromeH = 74;
        QSize availImg(qMax(240, maxSz.width() - chromeW), qMax(200, maxSz.height() - chromeH));
        QSize fitted = contentSz.scaled(availImg, Qt::KeepAspectRatio);
        targetSz = QSize(qBound(360, fitted.width() + chromeW, maxSz.width()),
                         qBound(280, fitted.height() + chromeH, maxSz.height()));
    }

    int tx = qBound(avail.left() + 14, anchorPos.x() + 16, avail.right() - targetSz.width() - 14);
    int ty = qBound(avail.top() + 14, anchorPos.y() - targetSz.height() / 2, avail.bottom() - targetSz.height() - 62);
    QRect endRect(tx, ty, targetSz.width(), targetSz.height());
    m_targetPopupW = targetSz.width();

    if (animateOpen) {
        QRect startRect(anchorPos.x() - 28, anchorPos.y() - 28, 56, 56);
        m_openedAtMs = QDateTime::currentMSecsSinceEpoch();
        setGeometry(startRect);
        setWindowOpacity(0.0);
        show();
        raise();
        activateWindow();
        if (m_cornerTimer && !m_cornerTimer->isActive()) m_cornerTimer->start();

        auto* geoAnim = new QPropertyAnimation(this, "geometry", this);
        geoAnim->setDuration(230);
        geoAnim->setStartValue(startRect);
        geoAnim->setEndValue(endRect);
        geoAnim->setEasingCurve(QEasingCurve::OutCubic);
        connect(geoAnim, &QPropertyAnimation::finished, this, [this, endRect]() {
            if (isVisible() && m_dock) m_dock->flyOutUnder(endRect);
        });
        geoAnim->start(QAbstractAnimation::DeleteWhenStopped);

        auto* opAnim = new QPropertyAnimation(this, "windowOpacity", this);
        opAnim->setDuration(190);
        opAnim->setStartValue(0.0);
        opAnim->setEndValue(1.0);
        opAnim->start(QAbstractAnimation::DeleteWhenStopped);
    } else {
        setGeometry(endRect);
        if (m_dock && isVisible()) m_dock->flyOutUnder(endRect);
    }
}

void StereoQuickLookPopup::openForFile(const QString& filePath, const QPoint& anchorPos) {
    m_closing = false;
    for (auto* w : findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly)) w->show();
    m_filePath = QDir::toNativeSeparators(filePath);
    m_lastAnchorPos = anchorPos;
    loadCurrentFile();
    rebuildBottomDock();
    QSize prefSz = (m_stack->currentIndex() == 0) ? m_imgCanvas->naturalImageSize() : QSize();
    adaptWindowRectForContent(prefSz, anchorPos, true);
    playQuickLookFluentSound("quicklook_open.wav");
}

void StereoQuickLookPopup::closeWithAnimation() {
    if (m_closing || !isVisible()) return;
    m_closing = true;
    playQuickLookFluentSound("quicklook_close.wav");
    stopMedia();
    if (m_dock) m_dock->flyInAndHide(geometry());
    // Скрываем внутренний контент — остаются 4 3D-квадратика, которые плавно слетаются обратно в центр!
    for (auto* w : findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly)) w->hide();

    QPoint centerPos = geometry().center();
    QRect collapseR(centerPos.x() - 28, centerPos.y() - 28, 56, 56);
    auto* geoAnim = new QPropertyAnimation(this, "geometry", this);
    geoAnim->setDuration(180);
    geoAnim->setStartValue(geometry());
    geoAnim->setEndValue(collapseR);
    geoAnim->setEasingCurve(QEasingCurve::InCubic);
    connect(geoAnim, &QPropertyAnimation::finished, this, [this, centerPos]() {
        if (m_cornerTimer) m_cornerTimer->stop();
        hide();
        m_closing = false;
        emit popupClosed(centerPos);
    });
    geoAnim->start(QAbstractAnimation::DeleteWhenStopped);
}

void StereoQuickLookPopup::closeEvent(QCloseEvent* event) {
    QPoint centerPos = geometry().center();
    stopMedia();
    if (m_cornerTimer) m_cornerTimer->stop();
    if (m_dock) m_dock->hide();
    m_closing = false;
    emit popupClosed(centerPos);
    QWidget::closeEvent(event);
}

void StereoQuickLookPopup::changeEvent(QEvent* event) {
    if (event && event->type() == QEvent::ActivationChange && isVisible() && !isActiveWindow()) {
        if (m_dock && m_dock->isActiveWindow()) { QWidget::changeEvent(event); return; }
        // Дополнительно проверяем физическую позицию курсора (чтобы клик по кнопке дока не закрыл окно)
        POINT curPt{};
        GetCursorPos(&curPt);
        if (isPointInsidePopupOrDockPhysical(curPt)) { QWidget::changeEvent(event); return; }
        if (g_qlCloseOutside.load() && (QDateTime::currentMSecsSinceEpoch() - m_openedAtMs > 340)) {
            closeWithAnimation();
        }
    }
    QWidget::changeEvent(event);
}

void StereoQuickLookPopup::deleteSelectedFolderItems() {
    if (!m_folderTree) return;
    const QList<QTreeWidgetItem*> sel = m_folderTree->selectedItems();
    if (sel.isEmpty()) return;

    QStringList paths;
    for (QTreeWidgetItem* it : sel) {
        const QString p = it->data(0, Qt::UserRole).toString();
        if (!p.isEmpty()) paths << p;
    }
    if (paths.isEmpty()) return;

    QMessageBox msg(this);
    msg.setWindowFlags(msg.windowFlags() | Qt::WindowStaysOnTopHint);
    msg.setWindowTitle("Удалить в Корзину");
    msg.setText(paths.size() == 1
        ? QString("Переместить «%1» в Корзину Windows?").arg(QFileInfo(paths.first()).fileName())
        : QString("Переместить выбранные элементы (%1 шт.) в Корзину Windows?").arg(paths.size()));
    msg.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    msg.setDefaultButton(QMessageBox::No);
    msg.button(QMessageBox::Yes)->setText("В Корзину");
    msg.button(QMessageBox::No)->setText("Отмена");
    if (msg.exec() != QMessageBox::Yes) return;

    std::wstring wFrom;
    for (const QString& p : paths) {
        wFrom += QDir::toNativeSeparators(p).toStdWString();
        wFrom.push_back(L'\0');
    }
    wFrom.push_back(L'\0');

    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = wFrom.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    const int res = SHFileOperationW(&op);
    if (res == 0 && !op.fAnyOperationsAborted) {
        if (m_statusLbl) {
            m_statusLbl->setText(QString("✓ Перемещено в Корзину: %1").arg(paths.size()));
        }
        // Перезагружаем список папки и пересчитываем общий вес
        loadCurrentFile();
    } else if (m_statusLbl) {
        m_statusLbl->setText("⚠ Не удалось удалить часть выбранных элементов.");
    }
}

void StereoQuickLookPopup::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape || event->key() == Qt::Key_Space) {
        closeWithAnimation();
        event->accept();
        return;
    }
    if (m_stack->currentIndex() == 4 && event->key() == Qt::Key_Delete) {
        deleteSelectedFolderItems();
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
        m_imgCanvas->setLoupeEnabled(false);
        m_imgCanvas->setImagePath(m_filePath);

        m_siblingImages.clear();
        QDir dir = fi.absoluteDir();
        const auto files = dir.entryInfoList(QDir::Files, QDir::Name);
        for (const auto& f : files) {
            if (isImageExt(f.suffix())) m_siblingImages << QDir::toNativeSeparators(f.absoluteFilePath());
        }
        m_siblingIdx = m_siblingImages.indexOf(m_filePath);
        QSize natSz = m_imgCanvas->naturalImageSize();
        m_statusLbl->setText(QString("Фото %1 из %2%3  •  Колёсико — масштаб, ←/→ — листать")
            .arg(qMax(1, m_siblingIdx + 1)).arg(qMax(1, m_siblingImages.size()))
            .arg(natSz.isValid() ? QString("  •  %1×%2").arg(natSz.width()).arg(natSz.height()) : QString()));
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
                visual = extractVideoFrameFfmpeg(fp, probe.durationMs > 3000 ? 1500 : 0, 860);
            } else if (!isVid && st.useFfmpegForAudio) {
                visual = extractAudioVisualFfmpeg(fp, st.showWaveform);
            }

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
                self->m_mediaInfoLbl->setText(metaParts.isEmpty() ? "FFmpeg готов к воспроизведению" : metaParts.join("  •  "));

                if (!visual.isNull()) {
                    self->m_lastVideoFrame = visual;
                    QPixmap pm = QPixmap::fromImage(visual).scaled(self->m_mediaPreviewLbl->size() - QSize(8, 8), Qt::KeepAspectRatio, Qt::SmoothTransformation);
                    self->m_mediaPreviewLbl->setPixmap(pm);
                } else {
                    self->m_mediaPreviewLbl->setText(isVid ? "🎬 Видео готово" : "🎵 " + QFileInfo(self->m_filePath).fileName());
                }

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
                    self->m_statusLbl->setText("FFmpeg активен • Перематывайте ползунком или ←/→ (±5с)");
                } else {
                    self->m_mciAlias.clear();
                    self->m_statusLbl->setText("Кадр загружен через FFmpeg.");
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
            if (txt.isEmpty()) txt = "Архив пуст или формат требует внешнего архиватора.";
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

    if (fi.isDir()) {
        m_stack->setCurrentIndex(4);
        static QFileIconProvider iconProv;
        QDir d(m_filePath);
        auto entries = d.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden, QDir::DirsFirst | QDir::Name);

        struct DirRowInfo {
            QString name;
            QString absPath;
            bool isDir = false;
            qint64 sizeBytes = 0;
        };
        QVector<DirRowInfo> dirs;
        QVector<DirRowInfo> files;
        qint64 filesTotalBytes = 0;
        for (const QFileInfo& e : entries) {
            DirRowInfo info;
            info.name = e.fileName();
            info.absPath = e.absoluteFilePath();
            info.isDir = e.isDir();
            info.sizeBytes = e.isDir() ? -1 : e.size();
            if (info.isDir) {
                dirs.push_back(info);
            } else {
                filesTotalBytes += info.sizeBytes;
                files.push_back(info);
            }
        }
        std::sort(files.begin(), files.end(), [](const DirRowInfo& a, const DirRowInfo& b) {
            return a.sizeBytes > b.sizeBytes;
        });

        m_folderTree->clear();
        for (const auto& dr : dirs) {
            auto* item = new QTreeWidgetItem(m_folderTree);
            item->setIcon(0, iconProv.icon(QFileInfo(dr.absPath)));
            item->setText(0, dr.name);
            item->setText(1, "⏳ расчёт…");
            item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
            item->setForeground(1, QColor(160, 210, 255, 190));
            item->setData(0, Qt::UserRole, dr.absPath);
            item->setData(0, Qt::UserRole + 1, true);
        }
        for (const auto& fr : files) {
            auto* item = new QTreeWidgetItem(m_folderTree);
            item->setIcon(0, iconProv.icon(QFileInfo(fr.absPath)));
            item->setText(0, fr.name);
            item->setText(1, formatSizeRu(fr.sizeBytes));
            item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
            item->setForeground(1, QColor(220, 225, 232, 220));
            item->setData(0, Qt::UserRole, fr.absPath);
            item->setData(0, Qt::UserRole + 1, false);
        }

        const int dirCount = dirs.size();
        const int fileCount = files.size();
        if (dirCount == 0) {
            m_headerMeta->setText(QString("Папка • %1 файлов • %2").arg(fileCount).arg(formatSizeRu(filesTotalBytes)));
            m_statusLbl->setText(QString("Файлов: %1 • Общий размер: %2").arg(fileCount).arg(formatSizeRu(filesTotalBytes)));
        } else {
            m_headerMeta->setText(QString("Папка • %1 папок, %2 файлов • расчёт веса…").arg(dirCount).arg(fileCount));
            m_statusLbl->setText("Подсчёт размера вложенных папок…");

            const int token = ++m_loadToken;
            QVector<QString> dirPaths;
            dirPaths.reserve(dirCount);
            for (const auto& dr : dirs) dirPaths.push_back(dr.absPath);

            QPointer<StereoQuickLookPopup> self(this);
            std::thread([self, token, dirPaths, filesTotalBytes, dirCount, fileCount]() {
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(4500);
                bool timedOut = false;

                auto calcDirFast = [&](const std::wstring& rootDir) -> qint64 {
                    qint64 total = 0;
                    struct StackEntry { std::wstring path; int depth; };
                    std::vector<StackEntry> stack;
                    stack.push_back({rootDir, 0});
                    while (!stack.empty()) {
                        if (!self || self->m_loadToken.load() != token) return -1;
                        if (std::chrono::steady_clock::now() > deadline) { timedOut = true; break; }
                        StackEntry cur = std::move(stack.back());
                        stack.pop_back();
                        if (cur.depth > 12) continue;

                        std::wstring mask = cur.path;
                        if (!mask.empty() && mask.back() != L'\\' && mask.back() != L'/') mask += L'\\';
                        mask += L'*';

                        WIN32_FIND_DATAW fd{};
                        HANDLE hFind = FindFirstFileExW(mask.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
                        if (hFind == INVALID_HANDLE_VALUE) continue;
                        do {
                            if (fd.cFileName[0] == L'.' && (fd.cFileName[1] == L'\0' || (fd.cFileName[1] == L'.' && fd.cFileName[2] == L'\0')))
                                continue;
                            if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
                            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                                std::wstring sub = cur.path;
                                if (!sub.empty() && sub.back() != L'\\' && sub.back() != L'/') sub += L'\\';
                                sub += fd.cFileName;
                                stack.push_back({std::move(sub), cur.depth + 1});
                            } else {
                                ULARGE_INTEGER li;
                                li.HighPart = fd.nFileSizeHigh;
                                li.LowPart = fd.nFileSizeLow;
                                total += static_cast<qint64>(li.QuadPart);
                            }
                        } while (FindNextFileW(hFind, &fd));
                        FindClose(hFind);
                    }
                    return total;
                };

                QVector<QPair<QString, qint64>> computed;
                computed.reserve(dirPaths.size());
                qint64 grandTotal = filesTotalBytes;
                for (int i = 0; i < dirPaths.size(); ++i) {
                    if (!self || self->m_loadToken.load() != token) return;
                    qint64 sz = calcDirFast(QDir::toNativeSeparators(dirPaths[i]).toStdWString());
                    if (sz < 0) return;
                    grandTotal += sz;
                    computed.push_back({dirPaths[i], sz});
                }

                QMetaObject::invokeMethod(qApp, [self, token, computed, grandTotal, dirCount, fileCount, timedOut]() {
                    if (!self || self->m_loadToken.load() != token || !self->m_folderTree) return;

                    // Карта path -> size для всех подпапок
                    QHash<QString, qint64> szMap;
                    for (const auto& pr : computed) szMap.insert(pr.first, pr.second);

                    // Извлекаем строки папок, обновляем их текст размера и сортируем по убыванию веса
                    QList<QPair<qint64, QTreeWidgetItem*>> dirItems;
                    while (self->m_folderTree->topLevelItemCount() > 0 &&
                           self->m_folderTree->topLevelItem(0)->data(0, Qt::UserRole + 1).toBool()) {
                        QTreeWidgetItem* it = self->m_folderTree->takeTopLevelItem(0);
                        const QString p = it->data(0, Qt::UserRole).toString();
                        const qint64 sz = szMap.value(p, 0);
                        it->setText(1, formatSizeRu(sz));
                        it->setForeground(1, QColor(96, 205, 255, 235));
                        dirItems.append({sz, it});
                    }
                    std::sort(dirItems.begin(), dirItems.end(), [](const auto& a, const auto& b) {
                        return a.first > b.first;
                    });
                    for (int i = 0; i < dirItems.size(); ++i) {
                        self->m_folderTree->insertTopLevelItem(i, dirItems[i].second);
                    }

                    const QString approx = timedOut ? "~" : "";
                    self->m_headerMeta->setText(QString("Папка • %1 папок, %2 файлов • %3%4")
                        .arg(dirCount).arg(fileCount).arg(approx, formatSizeRu(grandTotal)));
                    self->m_statusLbl->setText(QString("Всего: %1%2 • Папок: %3 • Файлов: %4")
                        .arg(approx, formatSizeRu(grandTotal)).arg(dirCount).arg(fileCount));
                }, Qt::QueuedConnection);
            }).detach();
        }
        return;
    }

    m_stack->setCurrentIndex(3);
    static QFileIconProvider iconProv;
    m_otherIconLbl->setPixmap(iconProv.icon(fi).pixmap(72, 72));
    m_otherInfoLbl->setText(QString("<b>%1</b><br>Тип: %2 • Размер: %3<br>Путь: %4")
        .arg(fi.fileName(), ext.isEmpty() ? "Файл" : ext.toUpper(), formatSizeRu(fi.size()), m_filePath));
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
        QImage frame = extractVideoFrameFfmpeg(fp, ms, 860);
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
    rebuildBottomDock();
    adaptWindowRectForContent(m_imgCanvas->naturalImageSize(), m_lastAnchorPos, false);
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
    if (m_aiVisionBtn) m_aiVisionBtn->setEnabled(false);
    m_aiResultBox->setVisible(true);
    m_aiResultBox->setPlainText("🤖 ИИ анализирует изображение…");

    QPointer<StereoQuickLookPopup> self(this);
    QString fp = m_filePath;
    std::thread([self, img, fp]() {
        QString ans = callVisionAi(img, fp);
        QMetaObject::invokeMethod(qApp, [self, ans]() {
            if (!self) return;
            if (self->m_aiVisionBtn) self->m_aiVisionBtn->setEnabled(true);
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
    s.windowSizePreset       = qBound(0, st.value("QuickLook/WindowSizePreset", 1).toInt(), 3);
    s.customWidth            = qBound(360, st.value("QuickLook/CustomWidth", 760).toInt(), 1600);
    s.customHeight           = qBound(280, st.value("QuickLook/CustomHeight", 560).toInt(), 1100);
    s.closeOnOutsideClick    = st.value("QuickLook/CloseOnOutsideClick", true).toBool();
    s.audioCompactPlayerOnly = st.value("QuickLook/AudioCompactPlayerOnly", true).toBool();
    s.visionProvider         = qBound(0, st.value("QuickLook/VisionProvider", 0).toInt(), 3);
    s.visionApiUrl           = st.value("QuickLook/VisionApiUrl", "").toString();
    s.visionApiKey           = st.value("QuickLook/VisionApiKey", "").toString();
    s.visionModel            = st.value("QuickLook/VisionModel", "").toString();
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
    st.setValue("QuickLook/WindowSizePreset", qBound(0, s.windowSizePreset, 3));
    st.setValue("QuickLook/CustomWidth", qBound(360, s.customWidth, 1600));
    st.setValue("QuickLook/CustomHeight", qBound(280, s.customHeight, 1100));
    st.setValue("QuickLook/CloseOnOutsideClick", s.closeOnOutsideClick);
    st.setValue("QuickLook/AudioCompactPlayerOnly", s.audioCompactPlayerOnly);
    st.setValue("QuickLook/VisionProvider", qBound(0, s.visionProvider, 3));
    st.setValue("QuickLook/VisionApiUrl", s.visionApiUrl.trimmed());
    st.setValue("QuickLook/VisionApiKey", s.visionApiKey.trimmed());
    st.setValue("QuickLook/VisionModel", s.visionModel.trimmed());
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
    if (!g_qlKeyHook) g_qlKeyHook = SetWindowsHookExW(WH_KEYBOARD_LL, quickLookKeyHookProc, GetModuleHandleW(nullptr), 0);
}

void StereoQuickLookEngine::uninstallKeyboardHook() {
    if (g_qlKeyHook) { UnhookWindowsHookEx(g_qlKeyHook); g_qlKeyHook = nullptr; }
}

void StereoQuickLookEngine::installMouseHook() {
    if (!g_qlMouseHook && m_settings.closeOnOutsideClick) {
        g_qlMouseHook = SetWindowsHookExW(WH_MOUSE_LL, quickLookMouseHookProc, GetModuleHandleW(nullptr), 0);
    }
}

void StereoQuickLookEngine::uninstallMouseHook() {
    if (g_qlMouseHook) { UnhookWindowsHookEx(g_qlMouseHook); g_qlMouseHook = nullptr; }
}

bool StereoQuickLookEngine::isPopupVisible() const { return m_popup && m_popup->isVisible(); }

bool StereoQuickLookEngine::isPhysicalPointInPopup(POINT pt) const {
    return m_popup && m_popup->isPointInsidePopupOrDockPhysical(pt);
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
    if (m_audioIdx < 0) { m_audioSiblings << nativePath; m_audioIdx = m_audioSiblings.size() - 1; }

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
    if (!m_audioTempWav.isEmpty()) { QFile::remove(m_audioTempWav); m_audioTempWav.clear(); }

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

    if (!fi.isDir() && isAudioExt(fi.suffix()) && m_settings.audioCompactPlayerOnly) {
        startAudioOverlayFile(filePath, cursorPos);
        return;
    }

    stopAudioOverlay();
    if (!m_popup) {
        m_popup = new StereoQuickLookPopup(nullptr);
        connect(m_popup, &StereoQuickLookPopup::popupClosed, this, [this](const QPoint& centerPos) {
            uninstallMouseHook();
            m_lastHoveredFile.clear();
            StereoAiWidget::instance().returnFromQuickLook(centerPos);
        });
    }
    m_popupOpenedAtMs = QDateTime::currentMSecsSinceEpoch();
    StereoAiWidget::instance().flyToCursorForQuickLook(cursorPos, [this, filePath, cursorPos]() {
        // Прячем цельный логотип агента — теперь его 4 3D-квадратика разъезжаются по 4 углам окна предпросмотра!
        StereoAiWidget::instance().hide();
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
    int movedDist = (cur - m_lastCursorPos).manhattanLength();
    if (movedDist > 5) {
        m_lastCursorPos = cur;
        m_hoverStillSinceMs = now;
        m_hoverTriggeredForCurrentStop = false;
        if (movedDist > 14) m_lastHoveredFile.clear();
        return;
    }
    if (m_hoverTriggeredForCurrentStop || m_hoverStillSinceMs == 0) return;
    if (now - m_hoverStillSinceMs < m_settings.hoverDelayMs) return;

    // СТРОГО проверяем, что курсор именно над файлом, а не на пустом месте Проводника!
    QString path = queryFileDirectlyUnderCursor(cur);
    if (!path.isEmpty() && path != m_lastHoveredFile) {
        m_hoverTriggeredForCurrentStop = true;
        m_lastHoveredFile = path;
        previewFileAtCursor(path, cur);
    }
}

QString StereoQuickLookEngine::queryFileDirectlyUnderCursor(const QPoint& cursorPos) {
    POINT physPt{};
    GetCursorPos(&physPt);
    HWND under = WindowFromPoint(physPt);
    if (!under || !isExplorerOrDesktopHwnd(under) || !isFileListWindowClass(under)) return {};

    bool isItem = false;
    QString hoveredName = accessibleItemNameAtPoint(physPt, &isItem);
    if (!isItem || hoveredName.isEmpty()) return {};

    // Определяем папку окна Проводника / Рабочего стола под курсором и ищем там файл hoveredName
    HWND targetRoot = GetAncestor(under, GA_ROOT);
    HWND activeTabHwnd = FindWindowExW(targetRoot, nullptr, L"ShellTabWindowClass", nullptr);

    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    QString folderPath;
    IShellWindows* psw = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&psw))) && psw) {
        auto getFolderOf = [&](IWebBrowserApp* pwa, HWND* outTab = nullptr) -> QString {
            QString fPath;
            IServiceProvider* psp = nullptr;
            if (SUCCEEDED(pwa->QueryInterface(IID_PPV_ARGS(&psp))) && psp) {
                IShellBrowser* psb = nullptr;
                if (SUCCEEDED(psp->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&psb))) && psb) {
                    if (outTab) psb->GetWindow(outTab);
                    IShellView* psv = nullptr;
                    if (SUCCEEDED(psb->QueryActiveShellView(&psv)) && psv) {
                        IFolderView* pfv = nullptr;
                        if (SUCCEEDED(psv->QueryInterface(IID_PPV_ARGS(&pfv))) && pfv) {
                            IPersistFolder2* ppf2 = nullptr;
                            if (SUCCEEDED(pfv->GetFolder(IID_PPV_ARGS(&ppf2))) && ppf2) {
                                LPITEMIDLIST pidlFolder = nullptr;
                                if (SUCCEEDED(ppf2->GetCurFolder(&pidlFolder)) && pidlFolder) {
                                    wchar_t buf[MAX_PATH * 2]{};
                                    if (SHGetPathFromIDListW(pidlFolder, buf)) fPath = QString::fromWCharArray(buf);
                                    CoTaskMemFree(pidlFolder);
                                }
                                ppf2->Release();
                            }
                            pfv->Release();
                        }
                        psv->Release();
                    }
                    psb->Release();
                }
                psp->Release();
            }
            return fPath;
        };

        long count = 0;
        QString fallbackDir;
        if (SUCCEEDED(psw->get_Count(&count))) {
            for (long i = 0; i < count && folderPath.isEmpty(); ++i) {
                VARIANT v; VariantInit(&v); v.vt = VT_I4; v.lVal = i;
                IDispatch* pdisp = nullptr;
                if (SUCCEEDED(psw->Item(v, &pdisp)) && pdisp) {
                    IWebBrowserApp* pwa = nullptr;
                    if (SUCCEEDED(pdisp->QueryInterface(IID_PPV_ARGS(&pwa))) && pwa) {
                        SHANDLE_PTR hWndShell = 0;
                        if (SUCCEEDED(pwa->get_HWND(&hWndShell)) && reinterpret_cast<HWND>(hWndShell) == targetRoot) {
                            HWND tabH = nullptr;
                            QString dir = getFolderOf(pwa, &tabH);
                            if (!dir.isEmpty()) {
                                if (!activeTabHwnd || tabH == activeTabHwnd) folderPath = dir;
                                else if (fallbackDir.isEmpty()) fallbackDir = dir;
                            }
                        }
                        pwa->Release();
                    }
                    pdisp->Release();
                }
            }
        }
        if (folderPath.isEmpty()) folderPath = fallbackDir;
        if (folderPath.isEmpty()) {
            // Рабочий стол
            folderPath = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
        }
        psw->Release();
    }
    if (SUCCEEDED(hrInit)) CoUninitialize();

    if (folderPath.isEmpty()) return {};
    auto tryResolveInDir = [&](const QString& dirStr) -> QString {
        if (dirStr.isEmpty()) return {};
        QString exact = QDir(dirStr).filePath(hoveredName);
        if (QFileInfo::exists(exact)) return QDir::toNativeSeparators(exact);
        QDir d(dirStr);
        const auto entries = d.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot);
        for (const auto& e : entries) {
            if (e.fileName().compare(hoveredName, Qt::CaseInsensitive) == 0 ||
                e.completeBaseName().compare(hoveredName, Qt::CaseInsensitive) == 0) {
                return QDir::toNativeSeparators(e.absoluteFilePath());
            }
        }
        return {};
    };

    QString resolved = tryResolveInDir(folderPath);
    if (!resolved.isEmpty()) return resolved;

    // Для Рабочего стола также проверяем общий Рабочий стол (C:\Users\Public\Desktop)
    if (folderPath.compare(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation), Qt::CaseInsensitive) == 0) {
        resolved = tryResolveInDir("C:/Users/Public/Desktop");
        if (!resolved.isEmpty()) return resolved;
    }
    Q_UNUSED(cursorPos);
    return {};
}

QString StereoQuickLookEngine::queryExplorerSelectedFile(bool onlyIfForegroundOrUnderCursor, const QPoint& cursorPos) {
    HWND targetRoot = onlyIfForegroundOrUnderCursor
        ? GetForegroundWindow()
        : GetAncestor(WindowFromPoint(POINT{cursorPos.x(), cursorPos.y()}), GA_ROOT);
    if (!isExplorerOrDesktopHwnd(targetRoot)) return {};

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
                                                    if (SHGetPathFromIDListW(fullPidl, buf)) res = QString::fromWCharArray(buf);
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
