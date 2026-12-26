#include "StereoQuickLook.h"
#include "StereoAiWidget.h"
#include "AiAssistant.h"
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
#include <thread>
#include <cmath>

namespace {
    HHOOK g_qlKeyHook = nullptr;
    StereoQuickLookEngine* g_qlEnginePtr = nullptr;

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
                auto st = StereoQuickLookEngine::loadSettings();
                if (st.enabled && st.hotkeyPreset != 4) {
                    bool altDown  = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
                    bool ctrlDown = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
                    bool shiftDown = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
                    bool match = false;
                    if (st.hotkeyPreset == 0 && kb->vkCode == VK_SPACE && !altDown && !ctrlDown && !shiftDown) match = true;
                    else if (st.hotkeyPreset == 1 && kb->vkCode == VK_SPACE && altDown && !ctrlDown) match = true;
                    else if (st.hotkeyPreset == 2 && kb->vkCode == VK_F3 && !altDown && !ctrlDown) match = true;
                    else if (st.hotkeyPreset == 3 && kb->vkCode == 'Q' && ctrlDown && !altDown) match = true;

                    if (match) {
                        if (g_qlEnginePtr->isPopupVisible()) {
                            QMetaObject::invokeMethod(g_qlEnginePtr, []() {
                                StereoQuickLookEngine::instance().closePopup();
                            }, Qt::QueuedConnection);
                            return 1; // проглатываем Space при закрытии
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
        return CallNextHookEx(g_qlKeyHook, nCode, wParam, lParam);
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
        return QString("%1:%2").arg(sec / 60, 2, 10, QChar('0')).arg(sec % 60, 2, 10, QChar('0'));
    }

    bool isImageExt(const QString& ext) {
        static const QStringList exts = {"png", "jpg", "jpeg", "bmp", "webp", "gif", "ico", "tif", "tiff"};
        return exts.contains(ext.toLower());
    }
    bool isAudioExt(const QString& ext) {
        static const QStringList exts = {"mp3", "wav", "wma", "m4a", "flac", "ogg", "aac"};
        return exts.contains(ext.toLower());
    }
    bool isVideoExt(const QString& ext) {
        static const QStringList exts = {"mp4", "avi", "wmv", "mov", "mkv", "webm", "m4v"};
        return exts.contains(ext.toLower());
    }
    bool isTextExt(const QString& ext) {
        static const QStringList exts = {
            "txt", "md", "json", "xml", "ini", "log", "csv", "cpp", "h", "hpp", "c", "py",
            "js", "ts", "html", "css", "bat", "ps1", "cfg", "yml", "yaml", "reg", "sql"
        };
        return exts.contains(ext.toLower());
    }

    // Отправка картинки base64 в настроенный OpenAI-совместимый Vision API или локальный Ollama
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

        // 1. Пробуем облачный OpenAI-совместимый Vision API, если указан ключ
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

        // 2. Пробуем локальный Ollama Vision (llava / llama3.2-vision / minicpm-v)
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

        // 3. Локальный умный анализ характеристик изображения + подсказка для Vision API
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
            "💡 Для полного ИИ-описания объектов и текста на фото подключите Vision-модель (например, OpenAI/OpenRouter/Groq в «Stereo Agent → Модели» или локальную Ollama `llava`)."
        ).arg(fi.fileName()).arg(img.width()).arg(img.height()).arg(orient, tone).arg(avgR).arg(avgG).arg(avgB).arg(formatSizeRu(fi.size()));
    }
}

// ============================================================
// QuickLookImageCanvas (фото + поворот + зум + интерактивная лупа)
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
    m_origImg.load(path);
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
    p.fillRect(rect(), QColor("#0E131D"));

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

    // Интерактивная круглая лупа 2.6x вокруг курсора
    if (m_loupeOn && m_mouseInside && targetRect.contains(m_mousePos)) {
        const double r = 68.0;
        const double mag = 2.6;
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
        p.fillRect(loupeRect, QColor("#0B0F18"));
        p.drawImage(loupeRect, img, srcRect);
        p.restore();

        p.setPen(QPen(QColor("#60CDFF"), 2.5));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(loupeRect);
    }
}

// ============================================================
// StereoQuickLookPopup
// ============================================================
StereoQuickLookPopup::StereoQuickLookPopup(QWidget* parent)
    : QWidget(parent, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool) {
    setAttribute(Qt::WA_TranslucentBackground);
    setFocusPolicy(Qt::StrongFocus);
    resize(640, 490);
    setupUi();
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
        "QFrame#QuickLookCard{background:rgba(16,22,34,0.96);border:1.5px solid rgba(96,205,255,0.52);border-radius:14px;}"
        "QPushButton{background:rgba(255,255,255,0.08);color:#FFFFFF;border:1px solid rgba(255,255,255,0.16);border-radius:6px;padding:4px 9px;font-size:11.5px;font-weight:600;}"
        "QPushButton:hover{background:rgba(96,205,255,0.24);border-color:#60CDFF;}"
        "QPushButton:checked{background:rgba(96,205,255,0.34);border-color:#60CDFF;}"
    );
    auto* vl = new QVBoxLayout(card);
    vl->setContentsMargins(12, 10, 12, 10);
    vl->setSpacing(8);

    // Шапка
    auto* head = new QHBoxLayout();
    auto* badge = new QLabel("👁 Stereo Quick Look", card);
    badge->setStyleSheet("color:#60CDFF;font-size:11px;font-weight:700;background:rgba(96,205,255,0.15);border-radius:5px;padding:2px 7px;");
    m_headerTitle = new QLabel("Файл", card);
    m_headerTitle->setStyleSheet("color:#FFFFFF;font-size:13.5px;font-weight:700;background:transparent;");
    m_headerMeta = new QLabel("", card);
    m_headerMeta->setStyleSheet("color:rgba(255,255,255,0.62);font-size:11px;background:transparent;");
    auto* openBtn = new QPushButton("▶ Открыть", card);
    openBtn->setStyleSheet("QPushButton{background:#38BDF8;color:#001F2A;border:none;border-radius:6px;padding:4px 11px;font-weight:700;}QPushButton:hover{background:#7DD3FC;}");
    auto* dirBtn = new QPushButton("📂 Папка", card);
    auto* closeBtn = new QPushButton("✕", card);
    closeBtn->setFixedWidth(28);
    closeBtn->setStyleSheet("QPushButton{background:rgba(255,110,125,0.20);color:#FF99A4;border:1px solid rgba(255,110,125,0.45);border-radius:6px;}");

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
    il->setSpacing(6);

    m_imgCanvas = new QuickLookImageCanvas(imgPage);
    il->addWidget(m_imgCanvas, 1);

    m_aiResultBox = new QTextBrowser(imgPage);
    m_aiResultBox->setMaximumHeight(110);
    m_aiResultBox->setVisible(false);
    m_aiResultBox->setStyleSheet("QTextBrowser{background:rgba(96,205,255,0.08);color:#E2E8F0;border:1px solid rgba(96,205,255,0.32);border-radius:7px;padding:6px;font-size:11.5px;}");
    il->addWidget(m_aiResultBox);

    auto* imgTools = new QHBoxLayout();
    imgTools->setSpacing(5);
    m_prevImgBtn = new QPushButton("‹ Пред.", imgPage);
    m_nextImgBtn = new QPushButton("След. ›", imgPage);
    auto* rotLBtn = new QPushButton("↺ -90°", imgPage);
    auto* rotRBtn = new QPushButton("↻ +90°", imgPage);
    m_loupeBtn = new QPushButton("🔍 Лупа", imgPage);
    m_loupeBtn->setCheckable(true);
    auto* editPhotosBtn = new QPushButton("✏ Изменить (Фото Win 11)", imgPage);
    editPhotosBtn->setToolTip("Открыть в приложении «Фотографии Windows 11» для редактирования");
    m_aiVisionBtn = new QPushButton("🤖 Распознать ИИ", imgPage);
    m_aiVisionBtn->setStyleSheet("QPushButton{background:rgba(180,160,255,0.22);color:#E9D5FF;border:1px solid rgba(180,160,255,0.50);border-radius:6px;padding:4px 9px;font-weight:700;}QPushButton:hover{background:rgba(180,160,255,0.36);}");

    connect(m_prevImgBtn, &QPushButton::clicked, this, [this]() { stepSiblingImage(-1); });
    connect(m_nextImgBtn, &QPushButton::clicked, this, [this]() { stepSiblingImage(+1); });
    connect(rotLBtn, &QPushButton::clicked, this, [this]() { m_imgCanvas->rotateBy(-90); });
    connect(rotRBtn, &QPushButton::clicked, this, [this]() { m_imgCanvas->rotateBy(+90); });
    connect(m_loupeBtn, &QPushButton::toggled, this, [this](bool on) { m_imgCanvas->setLoupeEnabled(on); });
    connect(editPhotosBtn, &QPushButton::clicked, this, &StereoQuickLookPopup::openInWin11PhotosEdit);
    connect(m_aiVisionBtn, &QPushButton::clicked, this, &StereoQuickLookPopup::recognizeImageWithAi);

    imgTools->addWidget(m_prevImgBtn);
    imgTools->addWidget(m_nextImgBtn);
    imgTools->addWidget(rotLBtn);
    imgTools->addWidget(rotRBtn);
    imgTools->addWidget(m_loupeBtn);
    imgTools->addStretch();
    imgTools->addWidget(editPhotosBtn);
    imgTools->addWidget(m_aiVisionBtn);
    il->addLayout(imgTools);
    m_stack->addWidget(imgPage);

    // === Страница 1: Аудио и Видео с полосой перемотки ===
    auto* mediaPage = new QWidget(m_stack);
    auto* ml = new QVBoxLayout(mediaPage);
    ml->setContentsMargins(0, 0, 0, 0);
    ml->setSpacing(8);

    m_videoHost = new QWidget(mediaPage);
    m_videoHost->setMinimumHeight(250);
    m_videoHost->setAttribute(Qt::WA_NativeWindow);
    m_videoHost->setStyleSheet("background:#080B12;border:1px solid rgba(255,255,255,0.10);border-radius:8px;");
    auto* vhl = new QVBoxLayout(m_videoHost);
    m_mediaArtLbl = new QLabel("🎵 Аудио / Видео", m_videoHost);
    m_mediaArtLbl->setAlignment(Qt::AlignCenter);
    m_mediaArtLbl->setStyleSheet("color:#60CDFF;font-size:20px;font-weight:700;background:transparent;");
    vhl->addWidget(m_mediaArtLbl);
    ml->addWidget(m_videoHost, 1);

    auto* seekRow = new QHBoxLayout();
    m_playPauseBtn = new QPushButton("▶", mediaPage);
    m_playPauseBtn->setFixedWidth(36);
    auto* back10Btn = new QPushButton("⏪ -10с", mediaPage);
    auto* fwd10Btn  = new QPushButton("⏩ +10с", mediaPage);
    m_seekSlider = new QSlider(Qt::Horizontal, mediaPage);
    m_seekSlider->setRange(0, 1000);
    m_seekSlider->setStyleSheet("QSlider::groove:horizontal{height:6px;background:rgba(255,255,255,0.16);border-radius:3px;}QSlider::sub-page:horizontal{background:#38BDF8;border-radius:3px;}QSlider::handle:horizontal{background:#60CDFF;width:14px;height:14px;margin:-4px 0;border-radius:7px;}");
    m_timeLbl = new QLabel("00:00 / 00:00", mediaPage);
    m_timeLbl->setStyleSheet("color:#E2E8F0;font-size:11.5px;font-family:'Consolas',monospace;");
    m_volSlider = new QSlider(Qt::Horizontal, mediaPage);
    m_volSlider->setRange(0, 1000);
    m_volSlider->setValue(850);
    m_volSlider->setFixedWidth(74);

    connect(m_playPauseBtn, &QPushButton::clicked, this, &StereoQuickLookPopup::togglePlayPause);
    connect(back10Btn, &QPushButton::clicked, this, [this]() {
        qint64 cur = (m_mediaDurationMs * m_seekSlider->value()) / 1000;
        seekMediaMs(qMax<qint64>(0, cur - 10000));
    });
    connect(fwd10Btn, &QPushButton::clicked, this, [this]() {
        qint64 cur = (m_mediaDurationMs * m_seekSlider->value()) / 1000;
        seekMediaMs(qMin(m_mediaDurationMs, cur + 10000));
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
    m_stack->addWidget(mediaPage);

    // === Страница 2: Текст / Код ===
    auto* txtPage = new QWidget(m_stack);
    auto* tl = new QVBoxLayout(txtPage);
    tl->setContentsMargins(0, 0, 0, 0);
    tl->setSpacing(6);
    m_textEdit = new QPlainTextEdit(txtPage);
    m_textEdit->setReadOnly(true);
    m_textEdit->setStyleSheet("QPlainTextEdit{background:#0E131D;color:#E2E8F0;border:1px solid rgba(255,255,255,0.12);border-radius:8px;font-family:'Consolas',monospace;font-size:12px;}");
    auto* txtBtns = new QHBoxLayout();
    auto* copyTxtBtn = new QPushButton("📋 Копировать текст", txtPage);
    connect(copyTxtBtn, &QPushButton::clicked, this, [this]() {
        QApplication::clipboard()->setText(m_textEdit->toPlainText());
        m_statusLbl->setText("✓ Текст скопирован в буфер обмена.");
    });
    txtBtns->addWidget(copyTxtBtn);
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
    m_otherInfoLbl->setStyleSheet("color:#E2E8F0;font-size:12.5px;");
    ol->addStretch();
    ol->addWidget(m_otherIconLbl);
    ol->addWidget(m_otherInfoLbl);
    ol->addStretch();
    m_stack->addWidget(otherPage);

    vl->addWidget(m_stack, 1);

    m_statusLbl = new QLabel("Esc / Пробел — закрыть предпросмотр", card);
    m_statusLbl->setStyleSheet("color:rgba(255,255,255,0.55);font-size:10.5px;");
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

    QSize targetSz(650, 500);
    int tx = qBound(avail.left() + 14, anchorPos.x() + 18, avail.right() - targetSz.width() - 14);
    int ty = qBound(avail.top() + 14, anchorPos.y() - targetSz.height() / 2, avail.bottom() - targetSz.height() - 14);
    QRect endRect(tx, ty, targetSz.width(), targetSz.height());
    QRect startRect(anchorPos.x() - 24, anchorPos.y() - 24, 48, 48);

    setGeometry(startRect);
    setWindowOpacity(0.0);
    show();
    raise();
    activateWindow();

    auto* geoAnim = new QPropertyAnimation(this, "geometry", this);
    geoAnim->setDuration(230);
    geoAnim->setStartValue(startRect);
    geoAnim->setEndValue(endRect);
    geoAnim->setEasingCurve(QEasingCurve::OutBack);
    geoAnim->start(QAbstractAnimation::DeleteWhenStopped);

    auto* opAnim = new QPropertyAnimation(this, "windowOpacity", this);
    opAnim->setDuration(190);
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

void StereoQuickLookPopup::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape || event->key() == Qt::Key_Space) {
        closeWithAnimation();
        event->accept();
        return;
    }
    if (m_stack->currentIndex() == 0) {
        if (event->key() == Qt::Key_Left) { stepSiblingImage(-1); event->accept(); return; }
        if (event->key() == Qt::Key_Right) { stepSiblingImage(+1); event->accept(); return; }
    }
    QWidget::keyPressEvent(event);
}

void StereoQuickLookPopup::loadCurrentFile() {
    stopMedia();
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

        // Собираем соседние картинки в папке для перелистывания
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
        m_mciAlias = QString("ql_media_%1").arg(QDateTime::currentMSecsSinceEpoch() % 100000);
        QString nat = m_filePath;
        QString openCmd;
        if (m_mediaIsVideo) {
            m_mediaArtLbl->setVisible(false);
            openCmd = QString("open \"%1\" type mpegvideo alias %2 parent %3 style child")
                .arg(nat, m_mciAlias).arg(reinterpret_cast<quintptr>(m_videoHost->winId()));
        } else {
            m_mediaArtLbl->setVisible(true);
            m_mediaArtLbl->setText("🎵 " + fi.fileName());
            openCmd = QString("open \"%1\" type mpegvideo alias %2").arg(nat, m_mciAlias);
        }
        if (mciSendStringW(openCmd.toStdWString().c_str(), nullptr, 0, nullptr) == 0) {
            mciSendStringW(QString("set %1 time format milliseconds").arg(m_mciAlias).toStdWString().c_str(), nullptr, 0, nullptr);
            if (m_mediaIsVideo) {
                QString putCmd = QString("put %1 window at 0 0 %2 %3").arg(m_mciAlias).arg(m_videoHost->width()).arg(m_videoHost->height());
                mciSendStringW(putCmd.toStdWString().c_str(), nullptr, 0, nullptr);
            }
            wchar_t lenBuf[64]{};
            mciSendStringW(QString("status %1 length").arg(m_mciAlias).toStdWString().c_str(), lenBuf, 64, nullptr);
            m_mediaDurationMs = QString::fromWCharArray(lenBuf).toLongLong();
            mciSendStringW(QString("play %1").arg(m_mciAlias).toStdWString().c_str(), nullptr, 0, nullptr);
            m_mediaPlaying = true;
            m_playPauseBtn->setText("⏸");
            m_mediaTimer->start();
            m_statusLbl->setText("Перематывайте ползунком или кнопками ±10с  •  Esc/Пробел — закрыть");
        } else {
            m_mciAlias.clear();
            m_mediaArtLbl->setVisible(true);
            m_mediaArtLbl->setText("🎬 " + fi.fileName() + "\n(Нажмите «▶ Открыть» для внешнего плеера)");
            m_statusLbl->setText("Кодек контейнера требует внешнего плеера.");
        }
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

    // Прочие файлы и папки
    m_stack->setCurrentIndex(3);
    static QFileIconProvider iconProv;
    m_otherIconLbl->setPixmap(iconProv.icon(fi).pixmap(72, 72));
    if (fi.isDir()) {
        QDir d(m_filePath);
        auto entries = d.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot, QDir::DirsFirst | QDir::Name);
        QStringList previewNames;
        for (int i = 0; i < qMin(12, entries.size()); ++i) previewNames << (entries[i].isDir() ? "📁 " : "📄 ") + entries[i].fileName();
        m_otherInfoLbl->setText(QString("<b>Папка (%1 элементов)</b><br><br>%2")
            .arg(entries.size()).arg(previewNames.join("<br>")));
    } else {
        m_otherInfoLbl->setText(QString("<b>%1</b><br>Тип: %2 • Размер: %3<br>Путь: %4")
            .arg(fi.fileName(), ext.isEmpty() ? "Файл" : ext.toUpper(), formatSizeRu(fi.size()), m_filePath));
    }
}

void StereoQuickLookPopup::stopMedia() {
    if (m_mediaTimer) m_mediaTimer->stop();
    if (!m_mciAlias.isEmpty()) {
        mciSendStringW(QString("stop %1").arg(m_mciAlias).toStdWString().c_str(), nullptr, 0, nullptr);
        mciSendStringW(QString("close %1").arg(m_mciAlias).toStdWString().c_str(), nullptr, 0, nullptr);
        m_mciAlias.clear();
    }
    m_mediaPlaying = false;
    m_mediaDurationMs = 0;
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
    }
}

void StereoQuickLookPopup::seekMediaMs(qint64 ms) {
    if (m_mciAlias.isEmpty()) return;
    QString cmd = QString("play %1 from %2").arg(m_mciAlias).arg(qBound<qint64>(0, ms, m_mediaDurationMs));
    mciSendStringW(cmd.toStdWString().c_str(), nullptr, 0, nullptr);
    m_mediaPlaying = true;
    m_playPauseBtn->setText("⏸");
}

void StereoQuickLookPopup::updateMediaTick() {
    if (m_mciAlias.isEmpty() || m_seekingByUser) return;
    wchar_t posBuf[64]{};
    if (mciSendStringW(QString("status %1 position").arg(m_mciAlias).toStdWString().c_str(), posBuf, 64, nullptr) == 0) {
        qint64 posMs = QString::fromWCharArray(posBuf).toLongLong();
        if (m_mediaDurationMs > 0) {
            m_seekSlider->setValue(qBound(0, static_cast<int>((posMs * 1000) / m_mediaDurationMs), 1000));
        }
        m_timeLbl->setText(formatTimeMs(posMs) + " / " + formatTimeMs(m_mediaDurationMs));
    }
}

void StereoQuickLookPopup::stepSiblingImage(int delta) {
    if (m_siblingImages.size() < 2 || m_siblingIdx < 0) return;
    m_siblingIdx = (m_siblingIdx + delta + m_siblingImages.size()) % m_siblingImages.size();
    m_filePath = m_siblingImages[m_siblingIdx];
    loadCurrentFile();
}

void StereoQuickLookPopup::openInWin11PhotosEdit() {
    if (m_filePath.isEmpty()) return;
    // Открываем изображение в приложении «Фотографии Windows 11» (редактирование/просмотр)
    std::wstring wp = m_filePath.toStdWString();
    HINSTANCE res = ShellExecuteW(nullptr, L"open", L"ms-photos:viewer", nullptr, nullptr, SW_SHOWNORMAL);
    Q_UNUSED(res);
    // Также напрямую открываем файл через ShellExecuteW("edit") или стандартный просмотрщик Фото Win 11
    QProcess::startDetached("explorer.exe", {m_filePath});
    m_statusLbl->setText("✏ Открыто для редактирования в «Фотографии Windows 11».");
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
        QMetaObject::invokeMethod(self, [self, ans]() {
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
    s.enabled = st.value("QuickLook/Enabled", true).toBool();
    s.hotkeyPreset = st.value("QuickLook/HotkeyPreset", 0).toInt();
    s.hoverTriggerEnabled = st.value("QuickLook/HoverEnabled", true).toBool();
    s.hoverDelayMs = qBound(250, st.value("QuickLook/HoverDelayMs", 700).toInt(), 3000);
    return s;
}

void StereoQuickLookEngine::saveSettings(const StereoQuickLookSettings& s) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("QuickLook/Enabled", s.enabled);
    st.setValue("QuickLook/HotkeyPreset", s.hotkeyPreset);
    st.setValue("QuickLook/HoverEnabled", s.hoverTriggerEnabled);
    st.setValue("QuickLook/HoverDelayMs", qBound(250, s.hoverDelayMs, 3000));
    st.sync();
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
    if (m_hoverTimer) m_hoverTimer->stop();
    closePopup();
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

bool StereoQuickLookEngine::isPopupVisible() const {
    return m_popup && m_popup->isVisible();
}

void StereoQuickLookEngine::closePopup() {
    if (m_popup && m_popup->isVisible()) {
        m_popup->closeWithAnimation();
    }
}

void StereoQuickLookEngine::previewFileAtCursor(const QString& filePath, const QPoint& cursorPos) {
    if (filePath.isEmpty() || !QFileInfo::exists(filePath)) return;
    if (!m_popup) {
        m_popup = new StereoQuickLookPopup(nullptr);
        connect(m_popup, &StereoQuickLookPopup::popupClosed, this, []() {
            StereoAiWidget::instance().returnFromQuickLook();
        });
    }
    // Летающий помощник плавно подлетает к курсору и раскрывается в Stereo Quick Look!
    StereoAiWidget::instance().flyToCursorForQuickLook(cursorPos, [this, filePath, cursorPos]() {
        if (m_popup) m_popup->openForFile(filePath, cursorPos);
    });
}

void StereoQuickLookEngine::pollHoverTrigger() {
    if (!m_settings.enabled || !m_settings.hoverTriggerEnabled || isPopupVisible()) return;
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

    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    QString foundPath;

    IShellWindows* psw = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&psw))) && psw) {
        auto extractFromWebBrowser = [&](IWebBrowserApp* pwa) -> QString {
            IServiceProvider* psp = nullptr;
            QString res;
            if (SUCCEEDED(pwa->QueryInterface(IID_PPV_ARGS(&psp))) && psp) {
                IShellBrowser* psb = nullptr;
                if (SUCCEEDED(psp->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&psb))) && psb) {
                    IShellView* psv = nullptr;
                    if (SUCCEEDED(psb->QueryActiveShellView(&psv)) && psv) {
                        IFolderView* pfv = nullptr;
                        if (SUCCEEDED(psv->QueryInterface(IID_PPV_ARGS(&pfv))) && pfv) {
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

        // 1. Ищем окно Проводника по HWND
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
                            foundPath = extractFromWebBrowser(pwa);
                        }
                        pwa->Release();
                    }
                    pdisp->Release();
                }
            }
        }

        // 2. Если это Рабочий стол (Progman / WorkerW) — SWC_DESKTOP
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
