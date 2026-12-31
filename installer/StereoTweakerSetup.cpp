#include <windows.h>
#include <dwmapi.h>
#include <mmsystem.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <objbase.h>

#include <QApplication>
#include <QCheckBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>
#include <QtMath>
#include <cmath>
#include <vector>

#include "PillExpandButton.h"
#include "ResourceWaveGraphWidget.h"
#include "StereoTalkEngine.h"
#include "AppI18n.h"

namespace {
    // Настоящее идеально гладкое полупрозрачное матовое стекло Windows 11 (Native DWM Acrylic)
    void enableCleanFrostedGlass(HWND hwnd) {
        if (!hwnd) return;
        MARGINS margins = {-1, -1, -1, -1};
        DwmExtendFrameIntoClientArea(hwnd, &margins);

        DWORD cornerPref = 2; // DWMWCP_ROUND
        DwmSetWindowAttribute(hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &cornerPref, sizeof(cornerPref));

        BOOL dark = TRUE;
        DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));

        DWORD backdrop = 3; // DWMSBT_TRANSIENTWINDOW (Настоящий гладкий Acrylic Windows 11)
        DwmSetWindowAttribute(hwnd, 38 /*DWMWA_SYSTEMBACKDROP_TYPE*/, &backdrop, sizeof(backdrop));
    }

    const QPixmap& frostedNoiseTile() {
        static QPixmap tile;
        if (tile.isNull()) {
            QImage img(96, 96, QImage::Format_ARGB32);
            quint32 seed = 0x51A7F3C9u;
            for (int y = 0; y < 96; ++y) {
                auto* row = reinterpret_cast<QRgb*>(img.scanLine(y));
                for (int x = 0; x < 96; ++x) {
                    seed = seed * 1664525u + 1013904223u;
                    int v = (seed >> 24) & 0xFF;
                    int a = (v > 180) ? 10 : ((v < 70) ? 7 : 0);
                    int lum = (v > 180) ? 255 : 0;
                    row[x] = qRgba(lum, lum, lum, a);
                }
            }
            tile = QPixmap::fromImage(img);
        }
        return tile;
    }

    QByteArray makeWavHeaderAndPcm(const std::vector<qint16>& samples, int sampleRate = 44100) {
        QByteArray out;
        const quint32 dataSize = static_cast<quint32>(samples.size() * sizeof(qint16));
        const quint32 riffSize = 36 + dataSize;
        const quint32 fmtSize = 16;
        const quint16 fmt = 1;
        const quint16 ch = 1;
        const quint32 sr = static_cast<quint32>(sampleRate);
        const quint16 bits = 16;
        const quint16 align = 2;
        const quint32 br = sr * align;
        out.append("RIFF", 4);
        out.append(reinterpret_cast<const char*>(&riffSize), 4);
        out.append("WAVE", 4);
        out.append("fmt ", 4);
        out.append(reinterpret_cast<const char*>(&fmtSize), 4);
        out.append(reinterpret_cast<const char*>(&fmt), 2);
        out.append(reinterpret_cast<const char*>(&ch), 2);
        out.append(reinterpret_cast<const char*>(&sr), 4);
        out.append(reinterpret_cast<const char*>(&br), 4);
        out.append(reinterpret_cast<const char*>(&align), 2);
        out.append(reinterpret_cast<const char*>(&bits), 2);
        out.append("data", 4);
        out.append(reinterpret_cast<const char*>(&dataSize), 4);
        out.append(reinterpret_cast<const char*>(samples.data()), static_cast<int>(dataSize));
        return out;
    }

    void playFuturisticStartupSound() {
        static QByteArray wav;
        if (wav.isEmpty()) {
            const int sr = 44100;
            const int n = static_cast<int>(sr * 0.72);
            std::vector<qint16> pcm(n);
            for (int i = 0; i < n; ++i) {
                const double t = static_cast<double>(i) / sr;
                const double env = std::min(1.0, t / 0.06) * std::exp(-t * 3.8);
                const double f1 = 330.0 + 220.0 * (1.0 - std::exp(-t * 6.0));
                const double s = 0.38 * std::sin(2.0 * M_PI * f1 * t)
                               + 0.28 * std::sin(2.0 * M_PI * 659.25 * t)
                               + 0.22 * std::sin(2.0 * M_PI * 987.77 * t)
                               + 0.12 * std::sin(2.0 * M_PI * 1318.5 * t);
                pcm[i] = static_cast<qint16>(qBound(-32000.0, s * env * 18000.0, 32000.0));
            }
            wav = makeWavHeaderAndPcm(pcm, sr);
        }
        PlaySoundW(reinterpret_cast<LPCWSTR>(wav.constData()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
    }

    void playCrtPowerOffSound() {
        static QByteArray wav;
        if (wav.isEmpty()) {
            const int sr = 44100;
            const int n = static_cast<int>(sr * 0.44);
            std::vector<qint16> pcm(n);
            double phase = 0.0;
            for (int i = 0; i < n; ++i) {
                const double t = static_cast<double>(i) / sr;
                const double freq = 1450.0 * std::exp(-t * 9.5) + 55.0;
                phase += 2.0 * M_PI * freq / sr;
                double env = std::exp(-t * 6.5);
                double click = (t > 0.30 && t < 0.315) ? (0.85 * std::sin(2.0 * M_PI * 2200.0 * t)) : 0.0;
                double s = 0.55 * std::sin(phase) * env + click;
                pcm[i] = static_cast<qint16>(qBound(-32000.0, s * 22000.0, 32000.0));
            }
            wav = makeWavHeaderAndPcm(pcm, sr);
        }
        PlaySoundW(reinterpret_cast<LPCWSTR>(wav.constData()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
    }

    QIcon makeGlyphIcon(const QString& glyph, const QColor& color) {
        QPixmap pm(48, 48);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);
        p.setPen(color);
        QFont f("Segoe Fluent Icons", 20);
        if (!QFontInfo(f).exactMatch()) f = QFont("Segoe MDL2 Assets", 20);
        p.setFont(f);
        p.drawText(pm.rect(), Qt::AlignCenter, glyph);
        return QIcon(pm);
    }

    bool createShortcutLnk(const QString& exePath, const QString& lnkPath, const QString& desc, const QString& workDir) {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        IShellLinkW* psl = nullptr;
        bool ok = false;
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, reinterpret_cast<void**>(&psl))) && psl) {
            psl->SetPath(QDir::toNativeSeparators(exePath).toStdWString().c_str());
            psl->SetWorkingDirectory(QDir::toNativeSeparators(workDir).toStdWString().c_str());
            psl->SetDescription(desc.toStdWString().c_str());
            IPersistFile* ppf = nullptr;
            if (SUCCEEDED(psl->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&ppf))) && ppf) {
                QDir().mkpath(QFileInfo(lnkPath).absolutePath());
                ok = SUCCEEDED(ppf->Save(QDir::toNativeSeparators(lnkPath).toStdWString().c_str(), TRUE));
                ppf->Release();
            }
            psl->Release();
        }
        return ok;
    }

    void copyDirRecursive(const QString& src, const QString& dst) {
        QDir().mkpath(dst);
        QDirIterator it(src, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString srcPath = it.next();
            const QString rel = QDir(src).relativeFilePath(srcPath);
            if (rel.startsWith("CMakeFiles", Qt::CaseInsensitive) ||
                rel.startsWith("Win11Tweaker_autogen", Qt::CaseInsensitive) ||
                rel.startsWith("StereoTweakerSetup", Qt::CaseInsensitive) ||
                rel.startsWith("StereoSetup", Qt::CaseInsensitive) ||
                rel.startsWith("ModTaskbarScrollVolume_autogen", Qt::CaseInsensitive) ||
                rel.endsWith(".obj", Qt::CaseInsensitive) ||
                rel.endsWith(".cmake", Qt::CaseInsensitive) ||
                rel.endsWith(".txt", Qt::CaseInsensitive) ||
                rel.endsWith(".zip", Qt::CaseInsensitive) ||
                rel.contains("Makefile", Qt::CaseInsensitive)) {
                continue;
            }
            const QString dstPath = dst + "/" + rel;
            if (QFileInfo(srcPath).isDir()) {
                QDir().mkpath(dstPath);
            } else {
                QDir().mkpath(QFileInfo(dstPath).absolutePath());
                if (QFile::exists(dstPath)) {
                    if (!QFile::remove(dstPath)) {
                        // Если файл удерживается на долю секунды — переименовываем его в .old, чтобы записать новый
                        const QString oldPath = dstPath + ".old";
                        QFile::remove(oldPath);
                        MoveFileExW(QDir::toNativeSeparators(dstPath).toStdWString().c_str(),
                                    QDir::toNativeSeparators(oldPath).toStdWString().c_str(),
                                    MOVEFILE_REPLACE_EXISTING);
                    }
                }
                QFile::copy(srcPath, dstPath);
            }
        }
    }
}

class StereoTweakerInstaller : public QWidget {
    Q_OBJECT
    Q_PROPERTY(qreal openProgress READ openProgress WRITE setOpenProgress)
    Q_PROPERTY(qreal crtProgress READ crtProgress WRITE setCrtProgress)
    Q_PROPERTY(qreal sweepPos READ sweepPos WRITE setSweepPos)

public:
    explicit StereoTweakerInstaller(QWidget* parent = nullptr)
        : QWidget(parent, Qt::Window | Qt::FramelessWindowHint) {
        setAttribute(Qt::WA_NoSystemBackground, true);
        setAttribute(Qt::WA_TranslucentBackground, false);
        setFixedSize(880, 580);
        setWindowTitle("StereoTweaker Win2027 — Установка (StereoTipLab)");

        m_engine = new StereoTalkEngine(this);

        auto* root = new QVBoxLayout(this);
        root->setContentsMargins(28, 22, 28, 22);
        root->setSpacing(14);

        // Верхняя минималистичная панель
        auto* topBar = new QHBoxLayout();
        auto* brandPill = new QLabel("STEREOTIPLAB  •  WIN2027  •  v1.6.50", this);
        brandPill->setStyleSheet(
            "color: rgba(255,255,255,0.92); background: rgba(255,255,255,0.06); border: 1px solid rgba(255,255,255,0.16); "
            "border-radius: 13px; padding: 5px 14px; font-family: 'Segoe UI Variable Display'; font-size: 11px; font-weight: 700; letter-spacing: 2.0px;"
        );
        auto* langBtn = new QPushButton(AppI18n::isEnglish() ? "🌐 EN → RU" : "🌐 RU → EN", this);
        langBtn->setCursor(Qt::PointingHandCursor);
        langBtn->setToolTip("Переключить язык установщика и программы / Switch language");
        langBtn->setStyleSheet(
            "QPushButton{background:rgba(255,255,255,0.07);color:#FFFFFF;border:1px solid rgba(255,255,255,0.18);border-radius:12px;padding:5px 11px;font-size:11px;font-weight:700;}"
            "QPushButton:hover{background:rgba(96,205,255,0.24);border-color:#60CDFF;}");
        connect(langBtn, &QPushButton::clicked, this, [langBtn]() {
            const bool toEn = !AppI18n::isEnglish();
            AppI18n::setLanguage(toEn ? "en" : "ru");
            langBtn->setText(toEn ? "🌐 EN → RU" : "🌐 RU → EN");
        });
        auto* updBtn = new QPushButton("Проверить обновления", this);
        updBtn->setCursor(Qt::PointingHandCursor);
        updBtn->setStyleSheet(
            "QPushButton{background:rgba(96,205,255,0.12);color:#9FD8FF;border:1px solid rgba(96,205,255,0.32);border-radius:12px;padding:5px 12px;font-size:11px;font-weight:600;}"
            "QPushButton:hover{background:rgba(96,205,255,0.25);color:#FFFFFF;}");
        connect(updBtn, &QPushButton::clicked, this, [this]() {
            const QString repo = QSettings().value("Updates/GithubRepo", "minimallbass-sudo/StereoTweakerWIN11").toString().trimmed();
            if (repo.isEmpty()) {
                QMessageBox::information(this, "Обновления StereoTweaker Win2027",
                    "Версия установщика: v1.6.50\n\nРепозиторий GitHub ещё не подключён. После публикации на GitHub кнопка будет автоматически проверять и открывать свежий релиз.");
                return;
            }
            const QString apiUrl = "https://api.github.com/repos/" + repo + "/releases/latest";
            QProcess proc;
            proc.start("curl.exe", {"-sL", "--max-time", "6", "-H", "User-Agent: StereoTweakerSetup", apiUrl});
            if (!proc.waitForFinished(7000) || proc.exitCode() != 0) {
                QMessageBox::warning(this, "Обновления", "Не удалось связаться с GitHub Releases.");
                return;
            }
            const QJsonDocument doc = QJsonDocument::fromJson(proc.readAllStandardOutput());
            const QString tag = doc.object().value("tag_name").toString();
            const QString htmlUrl = doc.object().value("html_url").toString("https://github.com/" + repo + "/releases/latest");
            if (tag.isEmpty()) {
                QMessageBox::information(this, "Обновления", "На GitHub пока нет опубликованных релизов.");
                return;
            }
            const QString normTag = tag.startsWith('v', Qt::CaseInsensitive) ? tag.mid(1) : tag;
            if (normTag != "1.6.50") {
                if (QMessageBox::question(this, "Доступно обновление",
                    QString("Доступна новая версия %1 (текущая v1.6.50).\nОткрыть GitHub Releases?").arg(tag)) == QMessageBox::Yes) {
                    QDesktopServices::openUrl(QUrl(htmlUrl));
                }
            } else {
                QMessageBox::information(this, "Обновления", "У вас самая актуальная версия установщика (v1.6.50).");
            }
        });
        m_stepLbl = new QLabel(this);
        m_stepLbl->setStyleSheet("color: #60CDFF; font-size: 12px; letter-spacing: 3px; font-weight: 700;");
        auto* closeBtn = new PillExpandButton(makeGlyphIcon("\uE711", QColor("#FF8C85")), "Закрыть", QColor("#FF5F56"), this);
        closeBtn->setCompactHeight(32);
        connect(closeBtn, &QAbstractButton::clicked, this, [this]() { triggerCrtShutdown(false); });

        topBar->addWidget(brandPill);
        topBar->addSpacing(8);
        topBar->addWidget(langBtn);
        topBar->addSpacing(6);
        topBar->addWidget(updBtn);
        topBar->addStretch();
        topBar->addWidget(m_stepLbl);
        topBar->addSpacing(8);
        topBar->addWidget(closeBtn);
        root->addLayout(topBar);

        // Стек из 10 понятных шагов (Приветствие + 5 модулей + Лицензия + Путь + Модели/Софт + Установка)
        m_stack = new QStackedWidget(this);
        m_stack->setStyleSheet("background: transparent;");
        m_stack->addWidget(buildWelcomePage());
        m_stack->addWidget(buildFeatureShowcasePage(
            "\uE8FD", "#60CDFF",
            "Stereo Context",
            "Контекстное меню и полная настройка правой кнопки мыши",
            {
                "Добавляйте в меню правой кнопки мыши любые нужные программы, команды и быстрые папки",
                "Удаляйте лишние пункты, которые замедляют и засоряют меню Windows 11",
                "Переключайте классическое и новое меню Windows 11 в один клик — без правок реестра вручную",
                "Меняйте порядок пунктов, названия и иконки с наглядным предпросмотром"
            }, 0));
        m_stack->addWidget(buildFeatureShowcasePage(
            "\uE950", "#B4A0FF",
            "Stereo Mod",
            "Моды Windhawk: стильное оформление и новые функции Windows 11",
            {
                "Меню «Пуск» и панель задач в стиле Liquid Glass (матовое стекло) и плавный Dock",
                "Управление громкостью колёсиком мыши на панели задач, настройка часов и дат с секундами",
                "Стилизация Проводника, прозрачные окна, скрытие лишних кнопок и плавные анимации",
                "Полные настройки каждого мода, перевод описаний на русский и сохранение своих профилей"
            }, 1));
        m_stack->addWidget(buildFeatureShowcasePage(
            "\uE74D", "#24D37F",
            "Stereo Clean",
            "Умное удаление программ и глубокая очистка системы",
            {
                "Каталог программ в стиле Apple (плитки, сетка, список) с группировкой дубликатов SDK и C++",
                "Автоанализ безопасности: сразу видно, что можно удалить, а что системное и трогать нельзя",
                "Описание любой программы из интернета (Wikipedia API) прямо при наведении курсора",
                "Турбо-кнопка глубокой очистки ОЗУ, Standby List и системного мусора с живыми шкалами"
            }, 2));
        m_stack->addWidget(buildFeatureShowcasePage(
            "\uE9D9", "#FF9F43",
            "Stereo Диспетчер",
            "Умный диспетчер задач, автозапуск и контроль служб",
            {
                "Живые волновые графики нагрузки процессора (CPU), памяти (RAM) и видеопамяти (VRAM)",
                "Умный анализ запущенных процессов с проверкой подозрительных путей и сбросом ОЗУ",
                "Профили автозапуска для игр, монтажа, дизайна или ИИ с таймером возврата на 3 часа",
                "Службы Windows с наглядной нагрузкой и быстрый доступ к процессам прямо из трея"
            }, 3));
        m_stack->addWidget(buildFeatureShowcasePage(
            "\uE720", "#2EE68F",
            "StereoTalk и Stereo AI",
            "Офлайн-диктовка голосом, переводчик A⇄Я и ИИ-помощник",
            {
                "StereoTalk: говорите в микрофон — текст сам печатается с пунктуацией без интернета (GigaAM v3)",
                "Удаление заминок речи («э», «мм») и слов-паразитов («ну», «типа», «короче»), расшифровка аудио/видео",
                "Плавающий переводчик A⇄Я поверх всех окон по выделению, копированию или правой кнопке мыши",
                "Stereo AI: голосовой и текстовый помощник, запуск программ, локальный ИИ (LM Studio / Ollama)"
            }, 4));
        m_stack->addWidget(buildLicensePage());
        m_stack->addWidget(buildPathPage());
        m_stack->addWidget(buildModelsPage());
        m_stack->addWidget(buildInstallPage());
        root->addWidget(m_stack, 1);

        // Нижняя панель навигации + заметная кнопка «☕ Купить нам кофе»
        auto* navBar = new QHBoxLayout();
        m_backBtn = new PillExpandButton(makeGlyphIcon("\uE72B", QColor("#E2E8F0")), "Назад", QColor("#94A3B8"), this);
        m_backBtn->setCompactHeight(38);
        m_backBtn->setVisible(false);

        auto* coffeeBtn = new QPushButton("☕  Купить нам кофе", this);
        coffeeBtn->setCursor(Qt::PointingHandCursor);
        coffeeBtn->setToolTip("Поддержать разработку StereoTipLab");
        coffeeBtn->setStyleSheet(
            "QPushButton { background-color: rgba(252, 225, 0, 0.16); color: #FFE866; "
            "border: 1.5px solid rgba(252, 225, 0, 0.52); border-radius: 19px; "
            "padding: 7px 18px; font-family: 'Segoe UI Variable Text'; font-size: 13px; font-weight: 700; }"
            "QPushButton:hover { background-color: rgba(252, 225, 0, 0.28); color: #FFFFFF; border-color: #FCE100; }"
        );
        connect(coffeeBtn, &QPushButton::clicked, this, []() {
            QSettings st("StereoTipLab", "StereoTweaker");
            QString url = st.value("StereoTipLabDonateUrl").toString().trimmed();
            if (url.isEmpty()) url = "https://pay.cloudtips.ru/p/4d5ce92c";
            QDesktopServices::openUrl(QUrl(url));
        });

        m_skipTourBtn = new PillExpandButton(makeGlyphIcon("\uE893", QColor("#60CDFF")), "Пропустить обзор", QColor("#60CDFF"), this);
        m_skipTourBtn->setCompactHeight(38);

        m_skipModelsBtn = new PillExpandButton(makeGlyphIcon("\uE893", QColor("#FCE100")), "Пропустить модели", QColor("#FCE100"), this);
        m_skipModelsBtn->setCompactHeight(38);
        m_skipModelsBtn->setVisible(false);

        m_nextBtn = new PillExpandButton(makeGlyphIcon("\uE72A", QColor("#24D37F")), "Начать обзор", QColor("#24D37F"), this);
        m_nextBtn->setCompactHeight(38);

        navBar->addWidget(m_backBtn);
        navBar->addWidget(coffeeBtn);
        navBar->addStretch();
        navBar->addWidget(m_skipTourBtn);
        navBar->addWidget(m_skipModelsBtn);
        navBar->addWidget(m_nextBtn);
        root->addLayout(navBar);

        connect(m_backBtn, &QAbstractButton::clicked, this, [this]() {
            if (m_stack->currentIndex() > 0 && !m_installing) goToPage(m_stack->currentIndex() - 1, -1);
        });
        connect(m_skipTourBtn, &QAbstractButton::clicked, this, [this]() {
            if (!m_installing) goToPage(6, 1); // сразу к лицензионному соглашению
        });
        connect(m_skipModelsBtn, &QAbstractButton::clicked, this, [this]() {
            m_skipModels = true;
            goToPage(9, 1);
            startInstallation();
        });
        connect(m_nextBtn, &QAbstractButton::clicked, this, [this]() {
            int cur = m_stack->currentIndex();
            if (cur == 8) {
                m_skipModels = false;
                goToPage(9, 1);
                startInstallation();
            } else if (cur == 9) {
                if (!m_installing) triggerCrtShutdown(m_launchAfterChk && m_launchAfterChk->isChecked());
            } else {
                goToPage(cur + 1, 1);
            }
        });

        updateStepDots(0);

        m_bgTimer = new QTimer(this);
        m_bgTimer->setInterval(30);
        connect(m_bgTimer, &QTimer::timeout, this, [this]() {
            m_bgPhase += 0.011;
            update();
        });
        m_bgTimer->start();

        m_openProgress = 0.0;
        auto* openAnim = new QPropertyAnimation(this, "openProgress", this);
        openAnim->setDuration(760);
        openAnim->setStartValue(0.0);
        openAnim->setEndValue(1.0);
        openAnim->setEasingCurve(QEasingCurve::InOutCubic);
        openAnim->start(QAbstractAnimation::DeleteWhenStopped);

        QTimer::singleShot(10, this, [this]() {
            enableCleanFrostedGlass(reinterpret_cast<HWND>(winId()));
        });
        QTimer::singleShot(60, this, []() { playFuturisticStartupSound(); });
    }

    qreal openProgress() const { return m_openProgress; }
    void setOpenProgress(qreal v) { m_openProgress = qBound(0.0, v, 1.0); update(); }

    qreal crtProgress() const { return m_crtProgress; }
    void setCrtProgress(qreal v) { m_crtProgress = qBound(0.0, v, 1.0); update(); }

    qreal sweepPos() const { return m_sweepPos; }
    void setSweepPos(qreal v) { m_sweepPos = v; update(); }

protected:
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton && e->position().y() < 64) {
            m_dragging = true;
            m_dragOff = e->globalPosition().toPoint() - frameGeometry().topLeft();
        }
        QWidget::mousePressEvent(e);
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (m_dragging) move(e->globalPosition().toPoint() - m_dragOff);
        QWidget::mouseMoveEvent(e);
    }
    void mouseReleaseEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton) m_dragging = false;
        QWidget::mouseReleaseEvent(e);
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        // Сначала очищаем альфа-буфер в 100% прозрачный, чтобы DWM прорисовал настоящее гладкое матовое стекло Acrylic!
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.fillRect(rect(), Qt::transparent);
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);

        const QRectF full = QRectF(rect());

        if (m_crtClosing) {
            p.fillRect(full, QColor(8, 12, 20, qRound(180 * (1.0 - m_crtProgress * 0.7))));
            if (m_crtProgress < 0.55) {
                const qreal t = m_crtProgress / 0.55;
                const qreal h = qMax(3.0, full.height() * (1.0 - t));
                const QRectF box(full.left(), full.center().y() - h * 0.5, full.width(), h);
                p.setBrush(QColor(18, 28, 42, qRound(220 * (1.0 - t * 0.4))));
                p.setPen(QPen(QColor(160, 235, 255, 240), 2.0));
                p.drawRect(box);
                p.setBrush(QColor(235, 252, 255, qRound(235 * t)));
                p.setPen(Qt::NoPen);
                p.drawRect(QRectF(full.left(), full.center().y() - 2.0, full.width(), 4.0));
            } else {
                const qreal t = (m_crtProgress - 0.55) / 0.45;
                const qreal w = qMax(4.0, full.width() * (1.0 - t));
                p.setOpacity(qBound(0.0, 1.0 - t * 0.9, 1.0));
                p.setPen(Qt::NoPen);
                p.setBrush(QColor(225, 252, 255, 250));
                p.drawRoundedRect(QRectF(full.center().x() - w * 0.5, full.center().y() - 2.0, w, 4.0), 2.0, 2.0);
                p.setBrush(QColor(96, 205, 255, 175));
                p.drawEllipse(full.center(), 11.0 * (1.0 - t) + 2.0, 11.0 * (1.0 - t) + 2.0);
            }
            return;
        }

        p.setOpacity(m_openProgress);

        // Идеально гладкая полупрозрачная стеклянная вуаль поверх нативного Acrylic Windows 11 (без зернистости!)
        QLinearGradient base(full.topLeft(), full.bottomRight());
        base.setColorAt(0.0, QColor(14, 22, 36, 36));
        base.setColorAt(0.5, QColor(18, 28, 44, 28));
        base.setColorAt(1.0, QColor(10, 16, 28, 44));
        p.fillRect(full, base);

        // Мягкие анимированные световые сферы
        auto drawOrb = [&p](QPointF center, qreal r, QColor col) {
            QRadialGradient g(center, r);
            g.setColorAt(0.0, col);
            col.setAlpha(0);
            g.setColorAt(1.0, col);
            p.setPen(Qt::NoPen);
            p.setBrush(g);
            p.drawEllipse(center, r, r);
        };
        drawOrb(QPointF(full.left() + 190 + std::sin(m_bgPhase) * 80, full.top() + 140 + std::cos(m_bgPhase * 0.7) * 50),
                260, QColor(36, 211, 127, 42));
        drawOrb(QPointF(full.right() - 190 + std::cos(m_bgPhase * 0.8) * 80, full.bottom() - 130 + std::sin(m_bgPhase * 0.6) * 50),
                280, QColor(96, 205, 255, 44));
        drawOrb(QPointF(full.center().x() + std::sin(m_bgPhase * 0.5) * 120, full.center().y() + std::cos(m_bgPhase * 0.9) * 45),
                210, QColor(180, 140, 255, 28));

        // Футуристичный световой импульс при переключении страниц!
        if (m_sweepPos > -0.25 && m_sweepPos < 1.25) {
            const qreal sx = full.left() + m_sweepPos * full.width();
            QLinearGradient sw(sx - 120, full.top(), sx + 120, full.bottom());
            sw.setColorAt(0.0, QColor(96, 205, 255, 0));
            sw.setColorAt(0.5, QColor(140, 235, 255, 42));
            sw.setColorAt(1.0, QColor(96, 205, 255, 0));
            p.fillRect(full, sw);
        }

        // Тонкий блик сверху и мягкая внутренняя рамка
        QLinearGradient sheen(full.topLeft(), QPointF(full.left(), full.top() + 86));
        sheen.setColorAt(0.0, QColor(255, 255, 255, 28));
        sheen.setColorAt(1.0, QColor(255, 255, 255, 0));
        p.fillRect(QRectF(full.left(), full.top(), full.width(), 88), sheen);

        p.setPen(QPen(QColor(255, 255, 255, 44), 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawRect(full.adjusted(0.5, 0.5, -0.5, -0.5));
    }

private:
    QWidget* buildWelcomePage() {
        auto* w = new QWidget(this);
        auto* vl = new QVBoxLayout(w);
        vl->setContentsMargins(28, 16, 28, 10);
        vl->setSpacing(14);
        vl->addStretch();

        auto* logo = new QLabel(w);
        logo->setAlignment(Qt::AlignCenter);
        QString pngPath = QCoreApplication::applicationDirPath() + "/assets/app.png";
        if (QFileInfo::exists(pngPath)) {
            logo->setPixmap(QPixmap(pngPath).scaled(92, 92, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        } else {
            logo->setPixmap(StereoTalkEngine::createCrispMicrophoneIcon(false).pixmap(88, 88));
        }
        vl->addWidget(logo);

        auto* h1 = new QLabel("StereoTweaker Win2027", w);
        h1->setAlignment(Qt::AlignCenter);
        h1->setStyleSheet("color: #FFFFFF; font-family: 'Segoe UI Variable Display'; font-size: 38px; font-weight: 300; letter-spacing: 1.2px;");
        vl->addWidget(h1);

        auto* brand = new QLabel("РАЗРАБОТКА STEREOTIPLAB", w);
        brand->setAlignment(Qt::AlignCenter);
        brand->setStyleSheet("color: #24D37F; font-family: 'Segoe UI Variable Display'; font-size: 13.5px; font-weight: 700; letter-spacing: 3.0px;");
        vl->addWidget(brand);

        auto* lead = new QLabel(
            "Единый комбайн для Windows 11 (21H2–26H2+): ускорение системы, оформление Stereo Mod,\n"
            "настройка меню Stereo Context, умная очистка Stereo Clean, Stereo Диспетчер,\n"
            "офлайн-диктовка StereoTalk, плавающий переводчик и Stereo AI.",
            w);
        lead->setAlignment(Qt::AlignCenter);
        lead->setWordWrap(true);
        lead->setStyleSheet("color: rgba(236,245,255,0.88); font-family: 'Segoe UI Variable Text'; font-size: 15px; line-height: 1.6;");
        vl->addWidget(lead);
        vl->addStretch();
        return w;
    }

    // Анимированный живой скриншот-превью интерфейса StereoTweaker Win2027 для слайдов презентации
    class AnimatedAppSlidePreview : public QWidget {
    public:
        AnimatedAppSlidePreview(int mode, const QColor& accent, QWidget* parent = nullptr)
            : QWidget(parent), m_mode(mode), m_accent(accent) {
            setMinimumSize(280, 220);
            setMaximumWidth(320);
            auto* t = new QTimer(this);
            t->setInterval(33);
            connect(t, &QTimer::timeout, this, [this]() {
                m_phase += 0.045;
                update();
            });
            t->start();
        }
    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setRenderHint(QPainter::TextAntialiasing, true);
            const QRectF r = rect().adjusted(2, 2, -2, -2);

            // Каркас мини-окна StereoTweaker Win2027
            QPainterPath winPath;
            winPath.addRoundedRect(r, 14, 14);
            QLinearGradient bg(r.topLeft(), r.bottomRight());
            bg.setColorAt(0.0, QColor(18, 25, 38, 225));
            bg.setColorAt(1.0, QColor(10, 15, 24, 235));
            p.fillPath(winPath, bg);
            p.setPen(QPen(QColor(m_accent.red(), m_accent.green(), m_accent.blue(), 135), 1.3));
            p.drawPath(winPath);

            // Верхний заголовок мини-окна
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(255, 255, 255, 14));
            p.drawRoundedRect(QRectF(r.left() + 8, r.top() + 8, r.width() - 16, 22), 6, 6);
            // Три точки окна
            const QColor dots[3] = {QColor("#FF5F56"), QColor("#FFBD2E"), QColor("#27C93F")};
            for (int i = 0; i < 3; ++i) {
                p.setBrush(dots[i]);
                p.drawEllipse(QPointF(r.left() + 18 + i * 11, r.top() + 19), 3.3, 3.3);
            }
            p.setPen(QColor(225, 238, 255, 210));
            p.setFont(QFont("Segoe UI", 7.5, QFont::DemiBold));
            p.drawText(QRectF(r.left() + 52, r.top() + 8, r.width() - 64, 22), Qt::AlignVCenter | Qt::AlignLeft, "StereoTweaker Win 11");

            // Левый мини-сайдбар
            const QRectF side(r.left() + 8, r.top() + 36, 56, r.height() - 44);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(255, 255, 255, 10));
            p.drawRoundedRect(side, 8, 8);
            for (int i = 0; i < 5; ++i) {
                bool sel = (i == (m_mode % 5));
                p.setBrush(sel ? QColor(m_accent.red(), m_accent.green(), m_accent.blue(), 135) : QColor(255, 255, 255, 28));
                p.drawRoundedRect(QRectF(side.left() + 6, side.top() + 8 + i * 18, side.width() - 12, 11), 4, 4);
            }

            // Рабочая область превью
            const QRectF work(side.right() + 8, r.top() + 36, r.right() - side.right() - 16, r.height() - 44);
            p.setBrush(QColor(255, 255, 255, 8));
            p.drawRoundedRect(work, 8, 8);

            if (m_mode == 0) {
                // Stereo Context: анимированное контекстное меню + галочки
                const QRectF menuR(work.left() + 18, work.top() + 14, work.width() - 36, work.height() - 28);
                p.setBrush(QColor(26, 36, 52, 235));
                p.setPen(QPen(QColor(96, 205, 255, 150), 1.0));
                p.drawRoundedRect(menuR, 10, 10);
                const char* items[5] = {"Открыть в терминале", "Копировать путь", "Взять права (Admin)", "Скрыть лишнее", "Классическое меню"};
                int hiIdx = static_cast<int>(m_phase * 0.8) % 5;
                for (int i = 0; i < 5; ++i) {
                    QRectF rowR(menuR.left() + 6, menuR.top() + 8 + i * 24, menuR.width() - 12, 20);
                    if (i == hiIdx) {
                        p.setPen(Qt::NoPen);
                        p.setBrush(QColor(96, 205, 255, 65));
                        p.drawRoundedRect(rowR, 5, 5);
                    }
                    p.setPen(QColor(240, 248, 255, 230));
                    p.setFont(QFont("Segoe UI", 7.5));
                    p.drawText(rowR.adjusted(8, 0, -4, 0), Qt::AlignVCenter | Qt::AlignLeft, items[i]);
                }
            } else if (m_mode == 1) {
                // Stereo Mod: анимированное стекло Liquid Glass + панель задач + меню Пуск
                const qreal pulse = 0.5 + 0.5 * std::sin(m_phase);
                QRectF startR(work.left() + 26, work.top() + 16, work.width() - 52, work.height() - 56);
                p.setBrush(QColor(180, 160, 255, qRound(38 + 26 * pulse)));
                p.setPen(QPen(QColor(180, 160, 255, 175), 1.1));
                p.drawRoundedRect(startR, 12, 12);
                // Иконки внутри Пуск
                for (int i = 0; i < 6; ++i) {
                    p.setPen(Qt::NoPen);
                    p.setBrush(QColor(255, 255, 255, 65 + (i % 2) * 35));
                    p.drawRoundedRect(QRectF(startR.left() + 14 + (i % 3) * 38, startR.top() + 14 + (i / 3) * 32, 24, 22), 6, 6);
                }
                // Плавающая панель задач внизу
                QRectF tb(work.left() + 14, work.bottom() - 28, work.width() - 28, 20);
                p.setBrush(QColor(255, 255, 255, 36));
                p.setPen(QPen(QColor(180, 160, 255, 160), 1.0));
                p.drawRoundedRect(tb, 10, 10);
                for (int i = 0; i < 5; ++i) {
                    p.setPen(Qt::NoPen);
                    p.setBrush(i == 2 ? QColor("#60CDFF") : QColor(255, 255, 255, 150));
                    p.drawEllipse(QPointF(tb.center().x() - 32 + i * 16, tb.center().y()), 4.0, 4.0);
                }
            } else if (m_mode == 2) {
                // Stereo Clean: вращающаяся турбина + Apple-плитки + шкала ОЗУ
                const QPointF c(work.center().x(), work.top() + 62);
                p.setPen(QPen(QColor(36, 211, 127, 85), 4.0));
                p.setBrush(QColor(36, 211, 127, 32));
                p.drawEllipse(c, 34, 34);
                p.save();
                p.translate(c);
                p.rotate(m_phase * 55.0);
                p.setPen(QPen(QColor("#24D37F"), 3.2, Qt::SolidLine, Qt::RoundCap));
                p.drawArc(QRectF(-26, -26, 52, 52), 0, 110 * 16);
                p.drawArc(QRectF(-26, -26, 52, 52), 180 * 16, 110 * 16);
                p.restore();
                p.setPen(QColor("#FFFFFF"));
                p.setFont(QFont("Segoe UI", 8, QFont::Bold));
                p.drawText(QRectF(c.x() - 32, c.y() - 10, 64, 20), Qt::AlignCenter, "TURBO");
                // Анимированная шкала ОЗУ внизу
                QRectF bar(work.left() + 16, work.bottom() - 36, work.width() - 32, 16);
                p.setPen(Qt::NoPen);
                p.setBrush(QColor(255, 255, 255, 22));
                p.drawRoundedRect(bar, 8, 8);
                qreal frac = 0.35 + 0.35 * (0.5 + 0.5 * std::sin(m_phase * 0.9));
                p.setBrush(QColor("#24D37F"));
                p.drawRoundedRect(QRectF(bar.left(), bar.top(), bar.width() * frac, bar.height()), 8, 8);
            } else if (m_mode == 3) {
                // Stereo Диспетчер: живые волновые графики CPU / RAM / VRAM
                const QColor cols[3] = {QColor("#60CDFF"), QColor("#24D37F"), QColor("#FF9F43")};
                const char* lbls[3] = {"CPU", "RAM", "VRAM"};
                for (int g = 0; g < 3; ++g) {
                    QRectF gr(work.left() + 10, work.top() + 10 + g * 46, work.width() - 20, 38);
                    p.setPen(Qt::NoPen);
                    p.setBrush(QColor(255, 255, 255, 14));
                    p.drawRoundedRect(gr, 7, 7);
                    QPainterPath wave;
                    const int steps = 22;
                    for (int s = 0; s <= steps; ++s) {
                        qreal x = gr.left() + 36 + (gr.width() - 42) * s / steps;
                        qreal y = gr.center().y() + std::sin(m_phase * 1.4 + s * 0.55 + g * 1.7) * 10.0;
                        if (s == 0) wave.moveTo(x, y);
                        else wave.lineTo(x, y);
                    }
                    p.setPen(QPen(cols[g], 2.0));
                    p.setBrush(Qt::NoBrush);
                    p.drawPath(wave);
                    p.setPen(cols[g]);
                    p.setFont(QFont("Segoe UI", 7.5, QFont::Bold));
                    p.drawText(QRectF(gr.left() + 6, gr.top(), 30, gr.height()), Qt::AlignVCenter | Qt::AlignLeft, lbls[g]);
                }
            } else {
                // StereoTalk & Stereo AI: пульсирующий микрофон + живая аудиоволна + ИИ-ответ
                const QPointF c(work.center().x(), work.top() + 56);
                const qreal ring = 26.0 + 7.0 * std::sin(m_phase * 1.6);
                p.setPen(Qt::NoPen);
                p.setBrush(QColor(46, 230, 143, 42));
                p.drawEllipse(c, ring + 8, ring + 8);
                p.setBrush(QColor(46, 230, 143, 210));
                p.drawEllipse(c, 22, 22);
                p.setPen(QColor("#0A161A"));
                p.setFont(QFont("Segoe Fluent Icons", 14));
                p.drawText(QRectF(c.x() - 16, c.y() - 16, 32, 32), Qt::AlignCenter, "\uE720");
                // Живые полосы эквалайзера
                for (int b = 0; b < 11; ++b) {
                    qreal h = 8.0 + 22.0 * std::abs(std::sin(m_phase * 2.2 + b * 0.55));
                    qreal x = work.center().x() - 55 + b * 10;
                    p.setPen(Qt::NoPen);
                    p.setBrush(b % 2 == 0 ? QColor("#2EE68F") : QColor("#60CDFF"));
                    p.drawRoundedRect(QRectF(x, work.bottom() - 44 - h * 0.5, 5, h), 2.5, 2.5);
                }
            }
        }
    private:
        int m_mode = 0;
        QColor m_accent;
        qreal m_phase = 0.0;
    };

    QWidget* buildFeatureShowcasePage(const QString& glyph,
                                      const QString& accentHex,
                                      const QString& titleText,
                                      const QString& subtitleText,
                                      const QStringList& bullets,
                                      int previewMode = 0) {
        auto* w = new QWidget(this);
        auto* vl = new QVBoxLayout(w);
        vl->setContentsMargins(22, 12, 22, 10);
        vl->setSpacing(12);

        auto* headRow = new QHBoxLayout();
        headRow->setSpacing(14);

        auto* iconBadge = new QLabel(w);
        iconBadge->setFixedSize(56, 56);
        iconBadge->setAlignment(Qt::AlignCenter);
        iconBadge->setPixmap(makeGlyphIcon(glyph, QColor(accentHex)).pixmap(30, 30));
        iconBadge->setStyleSheet(QString(
            "background: rgba(255,255,255,0.06); border: 1.5px solid %1; border-radius: 28px;"
        ).arg(accentHex));

        auto* titleCol = new QVBoxLayout();
        titleCol->setSpacing(3);
        auto* ttl = new QLabel(titleText, w);
        ttl->setStyleSheet("color: #FFFFFF; font-family: 'Segoe UI Variable Display'; font-size: 25px; font-weight: 400;");
        auto* sub = new QLabel(subtitleText, w);
        sub->setWordWrap(true);
        sub->setStyleSheet(QString("color: %1; font-family: 'Segoe UI Variable Text'; font-size: 13.5px; font-weight: 600;").arg(accentHex));
        titleCol->addWidget(ttl);
        titleCol->addWidget(sub);

        headRow->addWidget(iconBadge);
        headRow->addLayout(titleCol, 1);
        vl->addLayout(headRow);

        auto* splitRow = new QHBoxLayout();
        splitRow->setSpacing(14);

        auto* bulletsCol = new QVBoxLayout();
        bulletsCol->setSpacing(8);
        for (const QString& b : bullets) {
            auto* card = new QFrame(w);
            card->setStyleSheet(QString(
                "QFrame { background: rgba(255,255,255,0.055); border: 1px solid rgba(255,255,255,0.11); "
                "border-left: 3px solid %1; border-radius: 11px; }"
            ).arg(accentHex));
            auto* cl = new QHBoxLayout(card);
            cl->setContentsMargins(14, 10, 14, 10);
            auto* lbl = new QLabel(b, card);
            lbl->setWordWrap(true);
            lbl->setStyleSheet("color: #F2F7FF; font-family: 'Segoe UI Variable Text'; font-size: 13px; border: none; background: transparent;");
            cl->addWidget(lbl);
            bulletsCol->addWidget(card);
        }
        bulletsCol->addStretch();

        auto* preview = new AnimatedAppSlidePreview(previewMode, QColor(accentHex), w);
        splitRow->addLayout(bulletsCol, 1);
        splitRow->addWidget(preview);
        vl->addLayout(splitRow, 1);
        return w;
    }

    QWidget* buildLicensePage() {
        auto* w = new QWidget(this);
        auto* vl = new QVBoxLayout(w);
        vl->setContentsMargins(24, 12, 24, 10);
        vl->setSpacing(12);

        auto* title = new QLabel("Лицензионное соглашение StereoTipLab", w);
        title->setStyleSheet("color: #FFFFFF; font-family: 'Segoe UI Variable Display'; font-size: 25px; font-weight: 400;");
        vl->addWidget(title);

        auto* box = new QFrame(w);
        box->setStyleSheet("QFrame { background: rgba(255,255,255,0.045); border: 1px solid rgba(255,255,255,0.12); border-radius: 12px; }");
        auto* bl = new QVBoxLayout(box);
        bl->setContentsMargins(16, 14, 16, 14);
        auto* txt = new QLabel(
            "1. Программа «StereoTweaker Win2027» разработана командой StereoTipLab и предоставляется для личного использования.\n\n"
            "2. Все локальные настройки, история диктовок StereoTalk, словари и профили хранятся исключительно на вашем компьютере и не передаются третьим лицам.\n\n"
            "3. Модели распознавания речи GigaAM v3 (SberDevices) и Parakeet v3 (NVIDIA NeMo), а также движок sherpa-onnx распространяются по открытым лицензиям (MIT / Apache 2.0) и загружаются по желанию пользователя.\n\n"
            "4. Системные твики и отключение служб применяются с возможностью отката. Пользователь самостоятельно принимает решение о применении изменений в ОС Windows 11.",
            box);
        txt->setWordWrap(true);
        txt->setStyleSheet("color: rgba(235,244,255,0.88); font-size: 13px; line-height: 1.45; border: none; background: transparent;");
        bl->addWidget(txt);
        vl->addWidget(box, 1);

        m_acceptLicenseChk = new QCheckBox("Я принимаю условия лицензионного соглашения StereoTipLab", w);
        m_acceptLicenseChk->setChecked(true);
        m_acceptLicenseChk->setStyleSheet("QCheckBox { color: #24D37F; font-size: 14px; font-weight: 600; spacing: 10px; }");
        connect(m_acceptLicenseChk, &QCheckBox::toggled, this, [this](bool on) {
            if (m_stack && m_stack->currentIndex() == 6 && m_nextBtn) m_nextBtn->setEnabled(on);
        });
        vl->addWidget(m_acceptLicenseChk);
        return w;
    }

    QWidget* buildPathPage() {
        auto* w = new QWidget(this);
        auto* vl = new QVBoxLayout(w);
        vl->setContentsMargins(24, 16, 24, 12);
        vl->setSpacing(16);

        auto* title = new QLabel("Куда установить StereoTweaker Win2027?", w);
        title->setStyleSheet("color: #FFFFFF; font-family: 'Segoe UI Variable Display'; font-size: 26px; font-weight: 400;");
        vl->addWidget(title);

        auto* row = new QHBoxLayout();
        m_dirEdit = new QLineEdit(QDir::toNativeSeparators(qEnvironmentVariable("LOCALAPPDATA") + "\\StereoTweaker"), w);
        m_dirEdit->setStyleSheet("QLineEdit { background: rgba(255,255,255,0.08); color: #FFFFFF; border: 1px solid rgba(96,205,255,0.42); border-radius: 10px; padding: 10px 14px; font-size: 14px; }");
        auto* browseBtn = new PillExpandButton(makeGlyphIcon("\uE8B7", QColor("#60CDFF")), "Выбрать папку", QColor("#60CDFF"), w);
        browseBtn->setCompactHeight(40);
        connect(browseBtn, &QAbstractButton::clicked, this, [this]() {
            QString d = QFileDialog::getExistingDirectory(this, "Выберите папку установки", m_dirEdit->text());
            if (!d.isEmpty()) m_dirEdit->setText(QDir::toNativeSeparators(d));
        });
        row->addWidget(m_dirEdit, 1);
        row->addWidget(browseBtn);
        vl->addLayout(row);

        const QString chkStyle = "QCheckBox { color: #FFFFFF; font-size: 14px; spacing: 10px; }";
        m_desktopShortcutChk = new QCheckBox("Создать ярлык «StereoTweaker Win2027» на Рабочем столе", w);
        m_desktopShortcutChk->setChecked(true);
        m_desktopShortcutChk->setStyleSheet(chkStyle);

        m_startMenuChk = new QCheckBox("Добавить ярлык в меню «Пуск»", w);
        m_startMenuChk->setChecked(true);
        m_startMenuChk->setStyleSheet(chkStyle);

        m_autostartChk = new QCheckBox("Запускать вместе с Windows (свёрнуто в трей для StereoTalk и переводчика)", w);
        m_autostartChk->setChecked(true);
        m_autostartChk->setStyleSheet(chkStyle);

        vl->addWidget(m_desktopShortcutChk);
        vl->addWidget(m_startMenuChk);
        vl->addWidget(m_autostartChk);
        vl->addStretch();
        return w;
    }

    QWidget* buildModelsPage() {
        auto* w = new QWidget(this);
        auto* vl = new QVBoxLayout(w);
        vl->setContentsMargins(24, 14, 24, 10);
        vl->setSpacing(12);

        auto* title = new QLabel("Модели ИИ для голосового ввода StereoTalk", w);
        title->setStyleSheet("color: #FFFFFF; font-family: 'Segoe UI Variable Display'; font-size: 25px; font-weight: 400;");
        vl->addWidget(title);

        auto* sub = new QLabel("Выберите модели, чтобы диктовка работала без интернета сразу после установки — или нажмите «Пропустить модели» и скачайте их позже.", w);
        sub->setWordWrap(true);
        sub->setStyleSheet("color: rgba(232,242,255,0.82); font-size: 13.5px;");
        vl->addWidget(sub);

        const QString chkStyle = "QCheckBox { color: #FFFFFF; font-size: 14px; font-weight: 600; spacing: 10px; }";
        m_dlSherpaChk = new QCheckBox("Движок распознавания sherpa-onnx (нужен для офлайн-диктовки)", w);
        m_dlSherpaChk->setChecked(true);
        m_dlSherpaChk->setStyleSheet(chkStyle);

        m_dlGigaE2eChk = new QCheckBox("GigaAM v3 — Русский с пунктуацией (~320 МБ, рекомендуется)", w);
        m_dlGigaE2eChk->setChecked(true);
        m_dlGigaE2eChk->setStyleSheet(chkStyle);

        m_dlGigaCtcChk = new QCheckBox("GigaAM v3 CTC — Русский, быстрее (~319 МБ)", w);
        m_dlGigaCtcChk->setChecked(false);
        m_dlGigaCtcChk->setStyleSheet(chkStyle);

        m_dlParakeetChk = new QCheckBox("Parakeet v3 — 25 европейских языков (~640 МБ)", w);
        m_dlParakeetChk->setChecked(false);
        m_dlParakeetChk->setStyleSheet(chkStyle);

        vl->addWidget(m_dlSherpaChk);
        vl->addWidget(m_dlGigaE2eChk);
        vl->addWidget(m_dlGigaCtcChk);
        vl->addWidget(m_dlParakeetChk);
        vl->addStretch();
        return w;
    }

    QWidget* buildInstallPage() {
        auto* w = new QWidget(this);
        auto* vl = new QVBoxLayout(w);
        vl->setContentsMargins(24, 24, 24, 14);
        vl->setSpacing(16);

        m_instTitleLbl = new QLabel("Установка StereoTweaker Win2027…", w);
        m_instTitleLbl->setStyleSheet("color: #FFFFFF; font-family: 'Segoe UI Variable Display'; font-size: 27px; font-weight: 400;");
        vl->addWidget(m_instTitleLbl);

        m_instBar = new FluentAnimatedProgressBar(QColor("#24D37F"), w);
        m_instBar->setMinimumHeight(30);
        m_instBar->setLabel("Подготовка…");
        vl->addWidget(m_instBar);

        m_instLogLbl = new QLabel("Копирование файлов программы и создание ярлыков…", w);
        m_instLogLbl->setWordWrap(true);
        m_instLogLbl->setStyleSheet("color: rgba(235,244,255,0.86); font-size: 14px;");
        vl->addWidget(m_instLogLbl);

        m_launchAfterChk = new QCheckBox("Запустить StereoTweaker Win2027 сразу после закрытия установщика", w);
        m_launchAfterChk->setChecked(true);
        m_launchAfterChk->setVisible(false);
        m_launchAfterChk->setStyleSheet("QCheckBox { color: #24D37F; font-size: 14.5px; font-weight: 600; spacing: 10px; }");
        vl->addWidget(m_launchAfterChk);
        vl->addStretch();
        return w;
    }

    void updateStepDots(int idx) {
        QStringList dots;
        const int total = m_stack ? m_stack->count() : 8;
        for (int i = 0; i < total; ++i) dots << (i == idx ? "●" : "○");
        m_stepLbl->setText(dots.join(" "));
    }

    void goToPage(int idx, int dir) {
        if (!m_stack || idx < 0 || idx >= m_stack->count()) return;
        m_stack->setCurrentIndex(idx);
        updateStepDots(idx);
        m_backBtn->setVisible(idx > 0 && idx < 9);
        m_skipTourBtn->setVisible(idx < 6);
        m_skipModelsBtn->setVisible(idx == 8);
        m_nextBtn->setEnabled(idx != 6 || !m_acceptLicenseChk || m_acceptLicenseChk->isChecked());
        if (idx == 0) m_nextBtn->setText("Начать обзор");
        else if (idx == 8) m_nextBtn->setText("Установить");
        else if (idx == 9) m_nextBtn->setText("Готово");
        else m_nextBtn->setText("Далее");

        // Футуристичный мягкий переход: плавная световая волна + деликатное появление контента
        auto* swAnim = new QPropertyAnimation(this, "sweepPos", this);
        swAnim->setDuration(620);
        swAnim->setStartValue(dir >= 0 ? -0.2 : 1.2);
        swAnim->setEndValue(dir >= 0 ? 1.25 : -0.25);
        swAnim->setEasingCurve(QEasingCurve::InOutCubic);
        swAnim->start(QAbstractAnimation::DeleteWhenStopped);

        if (QWidget* curW = m_stack->currentWidget()) {
            auto* eff = qobject_cast<QGraphicsOpacityEffect*>(curW->graphicsEffect());
            if (!eff) {
                eff = new QGraphicsOpacityEffect(curW);
                curW->setGraphicsEffect(eff);
            }
            auto* fade = new QPropertyAnimation(eff, "opacity", curW);
            fade->setDuration(520);
            fade->setStartValue(0.05);
            fade->setEndValue(1.0);
            fade->setEasingCurve(QEasingCurve::InOutCubic);
            fade->start(QAbstractAnimation::DeleteWhenStopped);
        }
    }

    void startInstallation() {
        m_installing = true;
        m_nextBtn->setEnabled(false);
        m_backBtn->setVisible(false);
        m_skipModelsBtn->setVisible(false);

        const QString targetDir = m_dirEdit->text().trimmed();
        const QString sourceDir = QCoreApplication::applicationDirPath();
        m_installedExePath = targetDir + "\\StereoTweakerWin2027.exe";

        m_instBar->setValue(12);
        m_instBar->setLabel("Копирование файлов StereoTweaker Win2027");
        m_instLogLbl->setText("Копирую программу, модули и библиотеки в:\n" + targetDir);

        QTimer::singleShot(220, this, [this, sourceDir, targetDir]() {
            if (QDir::cleanPath(sourceDir).compare(QDir::cleanPath(targetDir), Qt::CaseInsensitive) != 0) {
                copyDirRecursive(sourceDir, targetDir);
            }
            m_instBar->setValue(45);
            m_instBar->setLabel("Создание ярлыков и регистрация");

            if (m_desktopShortcutChk->isChecked()) {
                QString desk = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
                createShortcutLnk(m_installedExePath, desk + "/StereoTweaker Win2027.lnk", "StereoTweaker Win2027 — StereoTipLab", targetDir);
            }
            if (m_startMenuChk->isChecked()) {
                QString sm = QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation);
                createShortcutLnk(m_installedExePath, sm + "/StereoTipLab/StereoTweaker Win2027.lnk", "StereoTweaker Win2027 — StereoTipLab", targetDir);
            }
            if (m_autostartChk->isChecked()) {
                StereoTalkSettings st = StereoTalkEngine::loadSettings();
                st.launchWithWindows = true;
                StereoTalkEngine::saveSettings(st);
                HKEY hKey = nullptr;
                if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE, &hKey) == ERROR_SUCCESS) {
                    std::wstring val = QString("\"%1\" --minimized").arg(QDir::toNativeSeparators(m_installedExePath)).toStdWString();
                    RegSetValueExW(hKey, L"StereoTweaker", 0, REG_SZ, reinterpret_cast<const BYTE*>(val.c_str()),
                                   static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
                    RegCloseKey(hKey);
                }
            }

            m_dlQueue.clear();
            if (!m_skipModels) {
                if (m_dlSherpaChk->isChecked() && !StereoTalkEngine::isSherpaInstalled()) m_dlQueue.append("__sherpa__");
                if (m_dlGigaE2eChk->isChecked()) m_dlQueue.append("gigaam_v3_e2e_ctc");
                if (m_dlGigaCtcChk->isChecked()) m_dlQueue.append("gigaam_v3_ctc");
                if (m_dlParakeetChk->isChecked()) m_dlQueue.append("parakeet_v3");
            }
            runNextModelDownload();
        });
    }

    void runNextModelDownload() {
        if (m_dlQueue.isEmpty()) {
            m_installing = false;
            m_instBar->setValue(100);
            m_instBar->setLabel("Установка успешно завершена!");
            m_instTitleLbl->setText("StereoTweaker Win2027 установлен!");
            m_instLogLbl->setText(m_skipModels
                ? "Программа готова к запуску. Модели ИИ для StereoTalk можно в любой момент скачать в разделе «StereoTalk → Настройки»."
                : "Программа и выбранные локальные модели ИИ полностью готовы к работе.");
            m_launchAfterChk->setVisible(true);
            m_nextBtn->setEnabled(true);
            m_nextBtn->setText("Готово");
            return;
        }

        const QString nextId = m_dlQueue.takeFirst();
        disconnect(m_engine, &StereoTalkEngine::downloadProgress, this, nullptr);
        disconnect(m_engine, &StereoTalkEngine::downloadFinished, this, nullptr);
        connect(m_engine, &StereoTalkEngine::downloadProgress, this, [this](const QString& lbl, int pct, qint64, qint64) {
            m_instBar->setValue(45 + (pct * 50) / 100);
            m_instBar->setLabel(lbl);
            m_instLogLbl->setText(lbl);
        });
        connect(m_engine, &StereoTalkEngine::downloadFinished, this, [this](bool, const QString& msg) {
            m_instLogLbl->setText(msg);
            runNextModelDownload();
        });

        if (nextId == "__sherpa__") m_engine->downloadSherpaRuntimeAsync();
        else m_engine->downloadModelAsync(nextId);
    }

    void triggerCrtShutdown(bool launchApp) {
        if (m_crtClosing) return;
        m_crtClosing = true;
        for (QObject* ch : children()) {
            if (auto* w = qobject_cast<QWidget*>(ch)) w->hide();
        }
        playCrtPowerOffSound();
        auto* anim = new QPropertyAnimation(this, "crtProgress", this);
        anim->setDuration(560);
        anim->setStartValue(0.0);
        anim->setEndValue(1.0);
        anim->setEasingCurve(QEasingCurve::InOutCubic);
        connect(anim, &QPropertyAnimation::finished, this, [this, launchApp]() {
            if (launchApp && QFileInfo::exists(m_installedExePath)) {
                QProcess::startDetached(m_installedExePath, {}, QFileInfo(m_installedExePath).absolutePath());
            }
            qApp->quit();
        });
        anim->start(QAbstractAnimation::DeleteWhenStopped);
    }

    StereoTalkEngine* m_engine = nullptr;
    QStackedWidget* m_stack = nullptr;
    QLabel* m_stepLbl = nullptr;
    PillExpandButton* m_backBtn = nullptr;
    PillExpandButton* m_skipTourBtn = nullptr;
    PillExpandButton* m_skipModelsBtn = nullptr;
    PillExpandButton* m_nextBtn = nullptr;
    QCheckBox* m_acceptLicenseChk = nullptr;

    QLineEdit* m_dirEdit = nullptr;
    QCheckBox* m_desktopShortcutChk = nullptr;
    QCheckBox* m_startMenuChk = nullptr;
    QCheckBox* m_autostartChk = nullptr;

    QCheckBox* m_dlSherpaChk = nullptr;
    QCheckBox* m_dlGigaE2eChk = nullptr;
    QCheckBox* m_dlGigaCtcChk = nullptr;
    QCheckBox* m_dlParakeetChk = nullptr;

    QLabel* m_instTitleLbl = nullptr;
    FluentAnimatedProgressBar* m_instBar = nullptr;
    QLabel* m_instLogLbl = nullptr;
    QCheckBox* m_launchAfterChk = nullptr;

    QString m_installedExePath;
    QStringList m_dlQueue;
    bool m_skipModels = false;
    bool m_installing = false;
    bool m_dragging = false;
    QPoint m_dragOff;
    QTimer* m_bgTimer = nullptr;
    qreal m_bgPhase = 0.0;
    qreal m_openProgress = 0.0;
    qreal m_sweepPos = -1.0;
    bool m_crtClosing = false;
    qreal m_crtProgress = 0.0;
};

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName("StereoTweakerSetup");
    app.setOrganizationName("StereoTipLab");
    app.setFont(QFont("Segoe UI Variable", 10));
    AppI18n::installOnApplication(&app);

    // Тихое автообновление без показа окна установщика:
    // StereoTweakerSetup.exe --silent-update "<targetDir>" --wait-pid <pid>
    const QStringList args = app.arguments();
    const int suIdx = args.indexOf("--silent-update");
    if (suIdx >= 0 && suIdx + 1 < args.size()) {
        const QString targetDir = QDir::cleanPath(args[suIdx + 1]);
        const int wpIdx = args.indexOf("--wait-pid");
        if (wpIdx >= 0 && wpIdx + 1 < args.size()) {
            const DWORD pid = args[wpIdx + 1].toULong();
            if (pid != 0) {
                HANDLE hProc = OpenProcess(SYNCHRONIZE, FALSE, pid);
                if (hProc) {
                    WaitForSingleObject(hProc, 15000);
                    CloseHandle(hProc);
                }
            }
        }
        Sleep(350);

        const QString sourceDir = QCoreApplication::applicationDirPath();
        const QString srcExe = sourceDir + "/StereoTweakerWin2027.exe";
        const QString dstExe = targetDir + "/StereoTweakerWin2027.exe";
        const qint64 expectedSize = QFileInfo(srcExe).size();

        if (!targetDir.isEmpty() && QDir::cleanPath(sourceDir).compare(targetDir, Qt::CaseInsensitive) != 0) {
            // До 12 попыток копирования с проверкой реального размера обновлённого .exe!
            for (int attempt = 0; attempt < 12; ++attempt) {
                copyDirRecursive(sourceDir, targetDir);
                if (QFileInfo::exists(dstExe) && (expectedSize <= 0 || QFileInfo(dstExe).size() == expectedSize)) {
                    break;
                }
                Sleep(350);
            }
            // Подчищаем временные .old файлы, если оставались
            QFile::remove(dstExe + ".old");
        }

        const QString updatedExe = QDir::toNativeSeparators(dstExe);
        if (QFileInfo::exists(updatedExe)) {
            QProcess::startDetached(updatedExe, {}, targetDir);
        }
        return 0;
    }

    StereoTweakerInstaller w;
    w.show();
    return app.exec();
}

#include "StereoTweakerSetup.moc"
