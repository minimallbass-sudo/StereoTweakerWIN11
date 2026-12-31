#include "AppUpdater.h"
#include "AppLogger.h"
#include "Win11UiKit.h"

#include <windows.h>
#include <winhttp.h>
#include <shellapi.h>

#include <QApplication>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>
#include <atomic>
#include <functional>
#include <thread>

namespace {

QString normalizeVer(const QString& raw) {
    QString s = raw.trimmed();
    if (s.startsWith('v', Qt::CaseInsensitive)) s = s.mid(1);
    return s;
}

bool winHttpGetToMemory(const QString& urlStr, QByteArray& outData, QString* errOut) {
    outData.clear();
    QUrl u(urlStr);
    if (!u.isValid() || u.host().isEmpty()) {
        if (errOut) *errOut = "Некорректный URL.";
        return false;
    }

    HINTERNET hSession = WinHttpOpen(L"StereoTweakerWin2027-Updater/1.0",
                                     WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        if (errOut) *errOut = "Ошибка инициализации WinHTTP.";
        return false;
    }
    WinHttpSetTimeouts(hSession, 5000, 6000, 8000, 12000);

    const std::wstring host = u.host().toStdWString();
    QString pathQ = u.path();
    if (pathQ.isEmpty()) pathQ = "/";
    if (u.hasQuery()) pathQ += "?" + u.query();
    const std::wstring path = pathQ.toStdWString();
    const INTERNET_PORT port = static_cast<INTERNET_PORT>(u.port(u.scheme() == "https" ? 443 : 80));

    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), port, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        if (errOut) *errOut = "Не удалось подключиться к GitHub.";
        return false;
    }

    const DWORD flags = (u.scheme() == "https") ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hReq = WinHttpOpenRequest(hConnect, L"GET", path.c_str(), nullptr,
                                        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hReq) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD redirPolicy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hReq, WINHTTP_OPTION_REDIRECT_POLICY, &redirPolicy, sizeof(redirPolicy));

    const wchar_t* headers = L"Accept: application/vnd.github+json\r\n";
    bool ok = false;
    if (WinHttpSendRequest(hReq, headers, static_cast<DWORD>(wcslen(headers)), nullptr, 0, 0, 0) &&
        WinHttpReceiveResponse(hReq, nullptr)) {
        DWORD status = 0, sz = sizeof(status);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
        if (status >= 200 && status < 300) {
            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
                QByteArray chunk(static_cast<int>(avail), '\0');
                DWORD rd = 0;
                if (WinHttpReadData(hReq, chunk.data(), avail, &rd) && rd > 0) {
                    outData.append(chunk.constData(), static_cast<int>(rd));
                } else {
                    break;
                }
            }
            ok = !outData.isEmpty();
        } else if (errOut) {
            *errOut = QString("GitHub ответил кодом HTTP %1.").arg(status);
        }
    } else if (errOut) {
        *errOut = "Нет подключения к GitHub (проверьте интернет).";
    }

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
}

bool winHttpDownloadFile(const QString& urlStr,
                         const QString& destPath,
                         std::atomic_bool& cancelled,
                         std::function<void(qint64 downloaded, qint64 total)> onProgress,
                         QString* errOut) {
    QUrl u(urlStr);
    if (!u.isValid() || u.host().isEmpty()) {
        if (errOut) *errOut = "Некорректная ссылка загрузки.";
        return false;
    }

    HINTERNET hSession = WinHttpOpen(L"StereoTweakerWin2027-Updater/1.0",
                                     WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;
    WinHttpSetTimeouts(hSession, 8000, 10000, 15000, 30000);

    const std::wstring host = u.host().toStdWString();
    QString pathQ = u.path();
    if (pathQ.isEmpty()) pathQ = "/";
    if (u.hasQuery()) pathQ += "?" + u.query();
    const std::wstring path = pathQ.toStdWString();
    const INTERNET_PORT port = static_cast<INTERNET_PORT>(u.port(u.scheme() == "https" ? 443 : 80));

    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), port, 0);
    if (!hConnect) { WinHttpCloseHandle(hSession); return false; }

    const DWORD flags = (u.scheme() == "https") ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hReq = WinHttpOpenRequest(hConnect, L"GET", path.c_str(), nullptr,
                                        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hReq) { WinHttpCloseHandle(hConnect); WinHttpCloseHandle(hSession); return false; }

    DWORD redirPolicy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hReq, WINHTTP_OPTION_REDIRECT_POLICY, &redirPolicy, sizeof(redirPolicy));

    bool ok = false;
    if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) &&
        WinHttpReceiveResponse(hReq, nullptr)) {
        DWORD status = 0, sz = sizeof(status);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
        qint64 contentLen = 0;
        wchar_t lenBuf[64] = {};
        DWORD lenSz = sizeof(lenBuf);
        if (WinHttpQueryHeaders(hReq, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX,
                                lenBuf, &lenSz, WINHTTP_NO_HEADER_INDEX)) {
            contentLen = QString::fromWCharArray(lenBuf).toLongLong();
        }

        if (status >= 200 && status < 300) {
            QDir().mkpath(QFileInfo(destPath).absolutePath());
            QFile outF(destPath);
            if (outF.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                QByteArray buf(65536, '\0');
                qint64 downloaded = 0;
                bool writeOk = true;
                while (!cancelled.load()) {
                    DWORD avail = 0;
                    if (!WinHttpQueryDataAvailable(hReq, &avail)) { writeOk = false; break; }
                    if (avail == 0) break;
                    DWORD toRead = qMin<DWORD>(avail, static_cast<DWORD>(buf.size()));
                    DWORD rd = 0;
                    if (!WinHttpReadData(hReq, buf.data(), toRead, &rd) || rd == 0) break;
                    if (outF.write(buf.constData(), static_cast<qint64>(rd)) != static_cast<qint64>(rd)) {
                        writeOk = false;
                        break;
                    }
                    downloaded += rd;
                    if (onProgress) onProgress(downloaded, contentLen);
                }
                outF.close();
                ok = writeOk && !cancelled.load() && downloaded > 100 * 1024;
                if (!ok) {
                    QFile::remove(destPath);
                    if (errOut) *errOut = cancelled.load() ? "Загрузка отменена." : "Файл обновления скачался не полностью.";
                }
            } else if (errOut) {
                *errOut = "Не удалось создать временный файл обновления.";
            }
        } else if (errOut) {
            *errOut = QString("Ошибка загрузки (HTTP %1).").arg(status);
        }
    } else if (errOut) {
        *errOut = "Не удалось скачать файл обновления с GitHub.";
    }

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
}

AppUpdateInfo fetchLatestReleaseSync() {
    AppUpdateInfo info;
    info.currentVersion = normalizeVer(QCoreApplication::applicationVersion());
    const QString repo = QSettings().value("Updates/GithubRepo", "minimallbass-sudo/StereoTweakerWIN11").toString().trimmed();
    if (repo.isEmpty()) {
        info.errorText = "Репозиторий GitHub не настроен.";
        return info;
    }

    QByteArray raw;
    QString err;
    if (!winHttpGetToMemory("https://api.github.com/repos/" + repo + "/releases/latest", raw, &err)) {
        info.errorText = err.isEmpty() ? "Не удалось связаться с GitHub Releases." : err;
        return info;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(raw);
    if (!doc.isObject()) {
        info.errorText = "Некорректный ответ GitHub API.";
        return info;
    }

    const QJsonObject obj = doc.object();
    info.tagName = obj.value("tag_name").toString().trimmed();
    info.remoteVersion = normalizeVer(info.tagName);
    info.title = obj.value("name").toString().trimmed();
    info.releaseNotes = obj.value("body").toString().trimmed();
    info.htmlUrl = obj.value("html_url").toString("https://github.com/" + repo + "/releases/latest");

    for (const QJsonValue& av : obj.value("assets").toArray()) {
        const QJsonObject ao = av.toObject();
        const QString name = ao.value("name").toString();
        const QString dl = ao.value("browser_download_url").toString();
        const qint64 sz = static_cast<qint64>(ao.value("size").toDouble(0));
        if (name.endsWith(".exe", Qt::CaseInsensitive)) {
            if (name.contains("Portable", Qt::CaseInsensitive)) {
                info.portableUrl = dl;
                info.portableSize = sz;
            } else if (name.contains("Installer", Qt::CaseInsensitive) || name.contains("Setup", Qt::CaseInsensitive)) {
                info.installerUrl = dl;
                info.installerSize = sz;
            }
        }
    }

    info.valid = !info.remoteVersion.isEmpty();
    info.hasUpdate = info.valid && (AppUpdater::compareVersions(info.remoteVersion, info.currentVersion) > 0);
    return info;
}

} // namespace

bool AppUpdater::isAutoCheckEnabled() {
    QSettings st("StereoTipLab", "StereoTweaker");
    return st.value("App/AutoCheckUpdates", true).toBool();
}

void AppUpdater::setAutoCheckEnabled(bool enabled) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("App/AutoCheckUpdates", enabled);
    st.sync();
}

int AppUpdater::compareVersions(const QString& remoteVer, const QString& currentVer) {
    const QStringList rParts = normalizeVer(remoteVer).split('.');
    const QStringList cParts = normalizeVer(currentVer).split('.');
    const int n = qMax(rParts.size(), cParts.size());
    for (int i = 0; i < n; ++i) {
        const int rv = (i < rParts.size()) ? rParts[i].toInt() : 0;
        const int cv = (i < cParts.size()) ? cParts[i].toInt() : 0;
        if (rv != cv) return (rv > cv) ? 1 : -1;
    }
    return 0;
}

void AppUpdater::checkForUpdatesAsync(QWidget* parent, bool silentIfUpToDate) {
    QPointer<QWidget> pGuard(parent);
    std::thread([pGuard, silentIfUpToDate]() {
        const AppUpdateInfo info = fetchLatestReleaseSync();
        QMetaObject::invokeMethod(qApp, [pGuard, silentIfUpToDate, info]() {
            if (!info.valid) {
                if (!silentIfUpToDate) {
                    QMessageBox::warning(pGuard, "Обновления StereoTweaker Win2027",
                        info.errorText.isEmpty() ? "Не удалось проверить обновления на GitHub." : info.errorText);
                }
                return;
            }
            if (!info.hasUpdate) {
                if (!silentIfUpToDate) {
                    QMessageBox::information(pGuard, "Обновления StereoTweaker Win2027",
                        QString("У вас установлена самая актуальная версия (v%1).").arg(info.currentVersion));
                }
                return;
            }
            if (silentIfUpToDate) {
                QSettings st("StereoTipLab", "StereoTweaker");
                const QString skipped = st.value("Updates/SkippedVersion").toString().trimmed();
                if (!skipped.isEmpty() && skipped == info.remoteVersion) {
                    return;
                }
            }
            showUpdateDialog(pGuard, info);
        }, Qt::QueuedConnection);
    }).detach();
}

void AppUpdater::showUpdateDialog(QWidget* parent, const AppUpdateInfo& info) {
    auto* dlg = new QDialog(parent);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->setWindowTitle("Доступно обновление StereoTweaker Win2027");
    dlg->setMinimumSize(540, 420);
    dlg->setStyleSheet(
        "QDialog { background: #1B1C20; color: #F3F3F3; }"
        "QLabel { color: #F3F3F3; background: transparent; border: none; }"
    );

    auto* vl = new QVBoxLayout(dlg);
    vl->setContentsMargins(20, 18, 20, 18);
    vl->setSpacing(12);

    auto* titleLbl = new QLabel(QString("✨ Доступна новая версия %1").arg(info.tagName), dlg);
    titleLbl->setStyleSheet("color: #FFFFFF; font-size: 17px; font-weight: 700;");
    vl->addWidget(titleLbl);

    const QString curExePath = QCoreApplication::applicationFilePath();
    const bool isPortable = QFileInfo(curExePath).fileName().contains("Portable", Qt::CaseInsensitive);
    const QString dlUrl = isPortable
        ? (!info.portableUrl.isEmpty() ? info.portableUrl : info.installerUrl)
        : (!info.installerUrl.isEmpty() ? info.installerUrl : info.portableUrl);
    const qint64 dlSize = isPortable ? info.portableSize : info.installerSize;

    auto* subLbl = new QLabel(
        QString("Текущая версия: <b>v%1</b> → Новая версия: <b style='color:#60CDFF'>%2</b>%3")
            .arg(info.currentVersion, info.tagName,
                 dlSize > 0 ? QString("  •  Размер: %1 МБ").arg(dlSize / (1024.0 * 1024.0), 0, 'f', 1) : ""),
        dlg);
    subLbl->setStyleSheet("color: rgba(255,255,255,0.78); font-size: 12.5px;");
    vl->addWidget(subLbl);

    auto* notesBox = new QTextBrowser(dlg);
    notesBox->setOpenExternalLinks(true);
    notesBox->setStyleSheet(
        "QTextBrowser { background: #23242A; color: #E8EEF5; border: 1px solid rgba(255,255,255,0.10); "
        "border-radius: 8px; padding: 10px; font-size: 12px; }"
    );
    notesBox->setMarkdown(info.releaseNotes.isEmpty() ? "Доступна свежая версия программы на GitHub Releases." : info.releaseNotes);
    vl->addWidget(notesBox, 1);

    auto* statusLbl = new QLabel("Нажмите «Обновить сейчас» — программа сама скачает обновление, установит его и перезапустится.", dlg);
    statusLbl->setWordWrap(true);
    statusLbl->setStyleSheet("color: rgba(255,255,255,0.70); font-size: 12px;");
    vl->addWidget(statusLbl);

    auto* progBar = new QProgressBar(dlg);
    progBar->setRange(0, 100);
    progBar->setValue(0);
    progBar->setVisible(false);
    progBar->setStyleSheet(
        "QProgressBar { background: rgba(255,255,255,0.08); border: 1px solid rgba(255,255,255,0.10); "
        "border-radius: 6px; text-align: center; color: #FFFFFF; height: 20px; font-weight: 600; }"
        "QProgressBar::chunk { background: #60CDFF; border-radius: 5px; }"
    );
    vl->addWidget(progBar);

    auto* btnRow = new QHBoxLayout();
    auto* skipBtn = new QPushButton("Пропустить версию", dlg);
    skipBtn->setCursor(Qt::PointingHandCursor);
    skipBtn->setStyleSheet(Win11Ui::buttonStyle(false));

    auto* laterBtn = new QPushButton("Напомнить позже", dlg);
    laterBtn->setCursor(Qt::PointingHandCursor);
    laterBtn->setStyleSheet(Win11Ui::buttonStyle(false));

    auto* updateBtn = new QPushButton("⬇ Обновить сейчас", dlg);
    updateBtn->setCursor(Qt::PointingHandCursor);
    updateBtn->setStyleSheet(Win11Ui::buttonStyle(true));

    btnRow->addWidget(skipBtn);
    btnRow->addStretch();
    btnRow->addWidget(laterBtn);
    btnRow->addWidget(updateBtn);
    vl->addLayout(btnRow);

    auto cancelled = std::make_shared<std::atomic_bool>(false);
    QObject::connect(dlg, &QDialog::destroyed, [cancelled]() { cancelled->store(true); });

    QObject::connect(skipBtn, &QPushButton::clicked, dlg, [dlg, ver = info.remoteVersion]() {
        QSettings st("StereoTipLab", "StereoTweaker");
        st.setValue("Updates/SkippedVersion", ver);
        st.sync();
        dlg->close();
    });
    QObject::connect(laterBtn, &QPushButton::clicked, dlg, [dlg, cancelled]() {
        cancelled->store(true);
        dlg->close();
    });

    QObject::connect(updateBtn, &QPushButton::clicked, dlg, [dlg, info, dlUrl, isPortable, curExePath, updateBtn, skipBtn, laterBtn, statusLbl, progBar, cancelled]() {
        if (dlUrl.isEmpty()) {
            QDesktopServices::openUrl(QUrl(info.htmlUrl));
            dlg->close();
            return;
        }

        updateBtn->setEnabled(false);
        skipBtn->setEnabled(false);
        laterBtn->setText("Отмена");
        progBar->setVisible(true);
        progBar->setValue(0);
        statusLbl->setText("Скачивание обновления с GitHub…");

        const QString tmpDir = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + "/StereoTweakerUpdate";
        const QString fileName = isPortable ? "StereoTweakerWin2027-Portable.exe" : "StereoTweakerWin2027Installer.exe";
        const QString destPath = QDir::toNativeSeparators(tmpDir + "/" + fileName);

        QPointer<QDialog> dlgPtr(dlg);
        QPointer<QProgressBar> barPtr(progBar);
        QPointer<QLabel> stPtr(statusLbl);
        QPointer<QPushButton> updPtr(updateBtn);
        QPointer<QPushButton> skipPtr(skipBtn);

        std::thread([dlgPtr, barPtr, stPtr, updPtr, skipPtr, dlUrl, destPath, isPortable, curExePath, cancelled]() {
            QString err;
            const bool ok = winHttpDownloadFile(dlUrl, destPath, *cancelled, [barPtr, stPtr](qint64 got, qint64 tot) {
                QMetaObject::invokeMethod(qApp, [barPtr, stPtr, got, tot]() {
                    if (barPtr) {
                        if (tot > 0) {
                            barPtr->setRange(0, 100);
                            barPtr->setValue(qBound(0, int((got * 100) / tot), 100));
                        } else {
                            barPtr->setRange(0, 0);
                        }
                    }
                    if (stPtr) {
                        if (tot > 0) {
                            stPtr->setText(QString("Загрузка: %1 / %2 МБ (%3%)")
                                .arg(got / (1024.0 * 1024.0), 0, 'f', 1)
                                .arg(tot / (1024.0 * 1024.0), 0, 'f', 1)
                                .arg(qBound(0, int((got * 100) / tot), 100)));
                        } else {
                            stPtr->setText(QString("Загружено: %1 МБ…").arg(got / (1024.0 * 1024.0), 0, 'f', 1));
                        }
                    }
                }, Qt::QueuedConnection);
            }, &err);

            QMetaObject::invokeMethod(qApp, [dlgPtr, barPtr, stPtr, updPtr, skipPtr, ok, err, destPath, isPortable, curExePath]() {
                if (!ok) {
                    if (stPtr) stPtr->setText("⚠ " + (err.isEmpty() ? "Ошибка загрузки." : err));
                    if (updPtr) updPtr->setEnabled(true);
                    if (skipPtr) skipPtr->setEnabled(true);
                    if (barPtr) barPtr->setVisible(false);
                    return;
                }

                if (barPtr) { barPtr->setRange(0, 100); barPtr->setValue(100); }
                if (stPtr) stPtr->setText("✓ Загружено! Устанавливаю обновление и перезапускаю программу…");

                const DWORD pid = GetCurrentProcessId();
                if (isPortable) {
                    // Для портативной версии: надёжный PowerShell-скрипт (UTF-8 BOM, корректно работает с кириллицей и без timeout-бага cmd)
                    const QString psPath = QDir::toNativeSeparators(QFileInfo(destPath).absolutePath() + "/apply_portable_update.ps1");
                    const QString curNative = QDir::toNativeSeparators(curExePath);
                    auto escPs = [](QString s) { return s.replace("'", "''"); };

                    QString script;
                    script += "$ErrorActionPreference = 'SilentlyContinue'\r\n";
                    script += QString("$targetPid = %1\r\n").arg(pid);
                    script += QString("$src = '%1'\r\n").arg(escPs(destPath));
                    script += QString("$dst = '%1'\r\n").arg(escPs(curNative));
                    script += "try { Wait-Process -Id $targetPid -Timeout 12 -ErrorAction SilentlyContinue } catch {}\r\n";
                    script += "Start-Sleep -Milliseconds 350\r\n";
                    script += "$copied = $false\r\n";
                    script += "for ($i = 0; $i -lt 25; $i++) {\r\n";
                    script += "  try {\r\n";
                    script += "    if (Test-Path ($dst + '.old')) { Remove-Item -Force ($dst + '.old') -ErrorAction SilentlyContinue }\r\n";
                    script += "    if (Test-Path $dst) { Move-Item -Force $dst ($dst + '.old') -ErrorAction SilentlyContinue }\r\n";
                    script += "    Copy-Item -Force $src $dst -ErrorAction Stop\r\n";
                    script += "    if ((Get-Item $dst).Length -eq (Get-Item $src).Length) { $copied = $true; break }\r\n";
                    script += "  } catch {}\r\n";
                    script += "  Start-Sleep -Milliseconds 300\r\n";
                    script += "}\r\n";
                    script += "if ($copied) {\r\n";
                    script += "  Remove-Item -Force ($dst + '.old') -ErrorAction SilentlyContinue\r\n";
                    script += "  Remove-Item -Force $src -ErrorAction SilentlyContinue\r\n";
                    script += "}\r\n";
                    script += "Start-Process -FilePath $dst -WorkingDirectory (Split-Path -Parent $dst)\r\n";
                    script += "Remove-Item -Force $MyInvocation.MyCommand.Path -ErrorAction SilentlyContinue\r\n";

                    QFile pf(psPath);
                    if (pf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                        // UTF-8 BOM, чтобы Windows PowerShell 5.1 корректно читал кириллические пути!
                        const QByteArray bom("\xEF\xBB\xBF", 3);
                        pf.write(bom);
                        pf.write(script.toUtf8());
                        pf.close();
                    }
                    STARTUPINFOW si{};
                    si.cb = sizeof(si);
                    si.dwFlags = STARTF_USESHOWWINDOW;
                    si.wShowWindow = SW_HIDE;
                    PROCESS_INFORMATION pi{};
                    std::wstring cmdLine = L"powershell.exe -NoProfile -NonInteractive -WindowStyle Hidden -File \"" + psPath.toStdWString() + L"\"";
                    if (CreateProcessW(nullptr, cmdLine.data(), nullptr, nullptr, FALSE,
                                       CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
                        CloseHandle(pi.hThread);
                        CloseHandle(pi.hProcess);
                    }
                } else {
                    // Для установленной версии: запускаем установщик в тихом режиме --silent-update
                    const QString appDir = QDir::toNativeSeparators(QCoreApplication::applicationDirPath());
                    const QString params = QString("--silent-update \"%1\" --wait-pid %2").arg(appDir).arg(pid);
                    ShellExecuteW(nullptr, L"open", destPath.toStdWString().c_str(),
                                  params.toStdWString().c_str(),
                                  QDir::toNativeSeparators(QFileInfo(destPath).absolutePath()).toStdWString().c_str(),
                                  SW_HIDE);
                }

                AppLogger::log("AppUpdater: запуск установки обновления и немедленное завершение старой версии.");
                if (dlgPtr) dlgPtr->close();
                // Немедленно освобождаем .exe и DLL, не зависая на фоновых окнах/трее
                ExitProcess(0);
            }, Qt::QueuedConnection);
        }).detach();
    });

    dlg->show();
}
