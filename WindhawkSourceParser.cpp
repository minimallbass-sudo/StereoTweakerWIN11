#include "WindhawkSourceParser.h"
#include <windows.h>
#include <winhttp.h>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QDateTime>
#include <QHash>
#include <QSet>
#include <vector>

namespace {
    QString unquoteYaml(QString s) {
        s = s.trimmed();
        if (s.size() >= 2 && ((s.startsWith('"') && s.endsWith('"')) || (s.startsWith('\'') && s.endsWith('\'')))) {
            QChar q = s[0];
            s = s.mid(1, s.size() - 2);
            if (q == '"') {
                s.replace("\\\"", "\"");
                s.replace("\\\\", "\\");
            } else {
                s.replace("''", "'");
            }
        }
        return s;
    }

    int countLeadingSpaces(const QString& line) {
        int n = 0;
        while (n < line.size() && line[n] == ' ') ++n;
        return n;
    }

    bool splitYamlKeyVal(const QString& trimmed, QString& outKey, QString& outVal) {
        // Ищем первое ':' вне кавычек
        bool inSingle = false, inDouble = false;
        for (int i = 0; i < trimmed.size(); ++i) {
            QChar c = trimmed[i];
            if (c == '\\' && inDouble) { ++i; continue; }
            if (c == '\'' && !inDouble) inSingle = !inSingle;
            else if (c == '"' && !inSingle) inDouble = !inDouble;
            else if (c == ':' && !inSingle && !inDouble) {
                if (i + 1 == trimmed.size() || trimmed[i + 1] == ' ' || trimmed[i + 1] == '\t') {
                    outKey = unquoteYaml(trimmed.left(i));
                    outVal = trimmed.mid(i + 1).trimmed();
                    return !outKey.isEmpty();
                }
            }
        }
        return false;
    }

    QString readFoldedBlock(const QStringList& lines, int& i, int baseIndent) {
        QStringList parts;
        while (i + 1 < lines.size()) {
            const QString& next = lines[i + 1];
            if (next.trimmed().isEmpty()) {
                parts.append(QString());
                ++i;
                continue;
            }
            int nextInd = countLeadingSpaces(next);
            if (nextInd <= baseIndent) break;
            parts.append(next.trimmed());
            ++i;
        }
        return parts.join(' ').simplified();
    }

    bool isStrictInt(const QString& s, int& outVal) {
        if (s.isEmpty()) return false;
        bool ok = false;
        int v = s.toInt(&ok);
        if (ok) { outVal = v; return true; }
        return false;
    }

    struct YamlFrame {
        int indent = -1;
        QString pathSegment;
        bool isArray = false;
        int settingIdx = -1;
    };

    void finalizeSetting(WhParsedSetting& s) {
        if (s.displayName.isEmpty()) s.displayName = s.key;
        s.displayNameRu = WindhawkSourceParser::quickTranslateLabelToRu(s.displayName);
        if (!s.options.isEmpty()) {
            s.type = "choice";
        }
        if (s.type == "int") {
            int def = s.defaultValue.toInt();
            if (def < 0) s.minInt = qMin(-100, def * 4);
            else s.minInt = 0;
            s.maxInt = qMax(1000, qAbs(def) * 4);
            QString kLow = s.key.toLower();
            if (kLow.contains("opacity") || kLow.contains("percent")) {
                s.minInt = 0; s.maxInt = 100;
            } else if (kLow.contains("hue")) {
                s.minInt = 0; s.maxInt = 360;
            } else if (kLow.contains("scale")) {
                s.minInt = 10; s.maxInt = 300;
            }
        }
        s.currentValue = s.defaultValue;
    }

    void parseSettingsYaml(const QString& yamlText, QVector<WhParsedSetting>& outSettings) {
        QStringList lines = yamlText.split('\n');
        for (QString& l : lines) {
            if (l.endsWith('\r')) l.chop(1);
        }

        QVector<YamlFrame> stack;
        bool inOptions = false;
        int optionsIndent = -1;
        int currentSettingIdx = -1;

        for (int i = 0; i < lines.size(); ++i) {
            const QString& rawLine = lines[i];
            QString trimmed = rawLine.trimmed();
            if (trimmed.isEmpty() || trimmed.startsWith('#')) continue;

            int indent = countLeadingSpaces(rawLine);

            // Обработка элементов массива $options
            if (inOptions) {
                if (indent > optionsIndent || (indent == optionsIndent && trimmed.startsWith("- "))) {
                    if (trimmed.startsWith("- ") && currentSettingIdx >= 0 && currentSettingIdx < outSettings.size()) {
                        QString item = trimmed.mid(2).trimmed();
                        QString optKey, optVal;
                        if (splitYamlKeyVal(item, optKey, optVal)) {
                            if (optVal == ">" || optVal == ">-" || optVal == "|" || optVal == "|-") {
                                optVal = readFoldedBlock(lines, i, indent);
                            } else {
                                optVal = unquoteYaml(optVal);
                            }
                            if (optVal.isEmpty()) optVal = optKey.isEmpty() ? "(По умолчанию / Нет)" : optKey;
                            outSettings[currentSettingIdx].options.append({optKey, optVal});
                        } else {
                            QString v = unquoteYaml(item);
                            outSettings[currentSettingIdx].options.append({v, v.isEmpty() ? "(По умолчанию / Нет)" : v});
                        }
                    }
                    continue;
                } else {
                    inOptions = false;
                    optionsIndent = -1;
                }
            }

            // Сворачиваем стек до родительского отступа
            while (!stack.isEmpty() && stack.last().indent >= indent) {
                stack.removeLast();
            }

            bool isListItem = false;
            QString content = trimmed;
            if (trimmed.startsWith("- ")) {
                isListItem = true;
                content = trimmed.mid(2).trimmed();
            } else if (trimmed == "-") {
                isListItem = true;
                content.clear();
            }

            // Служебные ключи Windhawk ($name, $description, $options)
            if (content.startsWith('$')) {
                QString metaKey, metaVal;
                if (splitYamlKeyVal(content, metaKey, metaVal)) {
                    int targetIdx = currentSettingIdx;
                    if (!stack.isEmpty() && stack.last().settingIdx >= 0) targetIdx = stack.last().settingIdx;
                    if (targetIdx >= 0 && targetIdx < outSettings.size()) {
                        if (metaKey == "$name") {
                            if (metaVal == ">" || metaVal == ">-" || metaVal == "|" || metaVal == "|-") {
                                metaVal = readFoldedBlock(lines, i, indent);
                            }
                            outSettings[targetIdx].displayName = unquoteYaml(metaVal);
                        } else if (metaKey == "$description") {
                            if (metaVal == ">" || metaVal == ">-" || metaVal == "|" || metaVal == "|-") {
                                metaVal = readFoldedBlock(lines, i, indent);
                            }
                            outSettings[targetIdx].description = unquoteYaml(metaVal);
                        } else if (metaKey == "$options") {
                            inOptions = true;
                            optionsIndent = indent;
                            currentSettingIdx = targetIdx;
                        }
                    }
                }
                continue;
            }

            if (content.isEmpty()) continue;

            // Проверяем пару key: val
            QString key, val;
            if (!splitYamlKeyVal(content, key, val)) {
                // Скалярный элемент массива (например: TimeZones: - Eastern Standard Time)
                if (isListItem && !stack.isEmpty()) {
                    // Собираем ключ [0]
                    QStringList segs;
                    for (const auto& fr : stack) {
                        if (!fr.pathSegment.isEmpty()) segs.append(fr.pathSegment);
                    }
                    if (!segs.isEmpty()) {
                        QString fullKey = segs.join('.') + "[0]";
                        bool exists = false;
                        for (const auto& ex : outSettings) {
                            if (ex.key == fullKey) { exists = true; break; }
                        }
                        if (!exists) {
                            WhParsedSetting s;
                            s.key = fullKey;
                            s.type = "string";
                            s.defaultValue = unquoteYaml(content);
                            outSettings.append(s);
                            currentSettingIdx = outSettings.size() - 1;
                        }
                    }
                }
                continue;
            }

            // Смотрим вперёд: есть ли вложенные поля под этим ключом?
            bool hasNestedChildren = false;
            bool nextIsList = false;
            if (val.isEmpty() && i + 1 < lines.size()) {
                for (int j = i + 1; j < lines.size(); ++j) {
                    QString nt = lines[j].trimmed();
                    if (nt.isEmpty() || nt.startsWith('#')) continue;
                    int nInd = countLeadingSpaces(lines[j]);
                    if (nInd > indent && !nt.startsWith('$')) {
                        hasNestedChildren = true;
                        nextIsList = nt.startsWith("- ");
                    } else if (nInd > indent && nt.startsWith('$')) {
                        continue; // метаданные принадлежат этому ключу, ищем дальше
                    }
                    break;
                }
            }

            // Строим полный ключ с учётом родительских групп
            QStringList segs;
            for (const auto& fr : stack) {
                if (!fr.pathSegment.isEmpty()) segs.append(fr.pathSegment);
            }
            if (!segs.isEmpty() && stack.last().isArray && isListItem) {
                segs.last() += "[0]";
            }
            segs.append(key);
            QString fullKey = segs.join('.');

            if (hasNestedChildren) {
                // Это вложенная группа (например DataCollection, TimeStyle, controlStyles)
                stack.append({indent, key, nextIsList, -1});
                // Если это не список, сбрасываем currentSettingIdx, чтобы $name группы не перетёр поле
                currentSettingIdx = -1;
                continue;
            }

            // Листовой параметр настройки!
            QString rawVal = val;
            if (rawVal == ">" || rawVal == ">-" || rawVal == "|" || rawVal == "|-") {
                rawVal = readFoldedBlock(lines, i, indent);
            }

            QString cleaned = unquoteYaml(rawVal);
            QString type = "string";
            int intCheck = 0;
            if (rawVal.compare("true", Qt::CaseInsensitive) == 0 ||
                rawVal.compare("false", Qt::CaseInsensitive) == 0) {
                type = "bool";
                cleaned = (rawVal.compare("true", Qt::CaseInsensitive) == 0) ? "1" : "0";
            } else if (!rawVal.startsWith('"') && !rawVal.startsWith('\'') && isStrictInt(rawVal, intCheck)) {
                type = "int";
                cleaned = QString::number(intCheck);
            }

            // Пропускаем дубликаты одного и того же [0]-индекса
            int existingIdx = -1;
            for (int k = 0; k < outSettings.size(); ++k) {
                if (outSettings[k].key == fullKey) { existingIdx = k; break; }
            }
            if (existingIdx >= 0) {
                currentSettingIdx = existingIdx;
                stack.append({indent, key, false, existingIdx});
                continue;
            }

            WhParsedSetting s;
            s.key = fullKey;
            s.type = type;
            s.defaultValue = cleaned;
            s.currentValue = cleaned;
            outSettings.append(s);
            currentSettingIdx = outSettings.size() - 1;
            stack.append({indent, key, false, currentSettingIdx});
        }

        for (auto& s : outSettings) {
            finalizeSetting(s);
        }
    }

    QString extractBlock(const QString& content, const QString& startMarker, const QString& endMarker) {
        int sPos = content.indexOf(startMarker);
        if (sPos < 0) return QString();
        sPos += startMarker.size();
        int ePos = content.indexOf(endMarker, sPos);
        if (ePos < 0) return QString();
        QString block = content.mid(sPos, ePos - sPos).trimmed();
        if (block.startsWith("/*")) block = block.mid(2);
        if (block.endsWith("*/")) block.chop(2);
        return block.trimmed();
    }

    QString escapeHtml(QString s) {
        s.replace('&', "&amp;");
        s.replace('<', "&lt;");
        s.replace('>', "&gt;");
        return s;
    }

    QString escapeAttr(QString s) {
        s = escapeHtml(std::move(s));
        s.replace('"', "&quot;");
        s.replace('\'', "&#39;");
        return s;
    }

    QString extractHtmlAttr(const QString& tag, const QString& attrName) {
        const QString pattern = QString(R"re(\b%1\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s>"']+)))re").arg(attrName);
        QRegularExpression re(pattern, QRegularExpression::CaseInsensitiveOption);
        auto m = re.match(tag);
        if (!m.hasMatch()) return QString();
        if (!m.captured(1).isNull()) return m.captured(1).trimmed();
        if (!m.captured(2).isNull()) return m.captured(2).trimmed();
        return m.captured(3).trimmed();
    }

    bool isSupportedImageUrl(const QString& url) {
        QUrl u(url);
        if (!u.isValid()) return false;
        const QString scheme = u.scheme().toLower();
        if (scheme != "https" && scheme != "http") return false;
        const QString host = u.host().toLower();
        if (host == "i.imgur.com" || host == "imgur.com" || host == "www.imgur.com") return true;
        return true;
    }

    struct InlineImgToken {
        QString origUrl;
        QString normUrl;
        QString linkUrl;
        QString alt;
        int requestedWidth = 0;
    };

    QString renderImageTokenHtml(const InlineImgToken& tok,
                                 const QHash<QString, QString>& loadedImageSrcMap,
                                 const QSet<QString>& failedImageUrls) {
        const QString href = escapeAttr(tok.linkUrl.isEmpty() ? tok.normUrl : tok.linkUrl);
        const QString altLabel = tok.alt.trimmed().isEmpty() ? "Скриншот" : tok.alt.trimmed();
        const QString altEsc = escapeHtml(altLabel);

        if (loadedImageSrcMap.contains(tok.normUrl)) {
            const QString resSrc = escapeAttr(loadedImageSrcMap.value(tok.normUrl));
            QString widthAttr;
            if (tok.requestedWidth > 0 && tok.requestedWidth < 560) {
                widthAttr = QString(" width='%1'").arg(tok.requestedWidth);
            }
            QString html = QString("<div style='margin:6px 0 8px 0;'><a href='%1' title='Открыть оригинал: %1'><img src='%2'%3 alt='%4'/></a>")
                               .arg(href, resSrc, widthAttr, escapeAttr(altLabel));
            if (!tok.alt.trimmed().isEmpty() && tok.alt.trimmed().toLower() != "image" && tok.alt.trimmed().toLower() != "screenshot") {
                html += QString("<div style='color:rgba(255,255,255,0.52); font-size:10.5px; margin-top:2px;'>%1</div>").arg(altEsc);
            }
            html += "</div>";
            return html;
        }

        if (failedImageUrls.contains(tok.normUrl)) {
            return QString("<div style='margin:4px 0;'><a style='color:#FFAB70;' href='%1'>[🖼 %2 — не удалось загрузить, открыть в браузере]</a></div>")
                .arg(href, altEsc);
        }

        return QString("<div style='margin:4px 0;'><a style='color:#60CDFF;' href='%1'>[🖼 %2 — загрузка скриншота…]</a></div>")
            .arg(href, altEsc);
    }

    QString formatInlineMarkdown(QString line,
                                 const QHash<QString, QString>& loadedImageSrcMap,
                                 const QSet<QString>& failedImageUrls,
                                 QStringList* collectedImageUrls = nullptr) {
        QStringList codeTokens;
        QStringList linkTokens;
        QVector<InlineImgToken> imgTokens;

        auto pushImg = [&](const QString& rawUrl, const QString& alt, const QString& rawLink = QString(), int reqWidth = 0) -> QString {
            QString norm = WindhawkSourceParser::normalizeImageUrl(rawUrl);
            if (norm.isEmpty() || !isSupportedImageUrl(norm)) {
                return QString("[🖼 %1]").arg(alt.isEmpty() ? rawUrl : alt);
            }
            if (collectedImageUrls && !collectedImageUrls->contains(norm)) {
                collectedImageUrls->append(norm);
            }
            QString linkUrl = rawLink.trimmed();
            if (!linkUrl.isEmpty()) {
                linkUrl.replace("&amp;", "&");
            }
            int idx = imgTokens.size();
            imgTokens.append({rawUrl.trimmed(), norm, linkUrl, alt.trimmed(), reqWidth});
            return QString("\x01WHIMG%1\x01").arg(idx);
        };

        auto pushLink = [&](const QString& text, const QString& rawHref) -> QString {
            QString href = rawHref.trimmed();
            href.replace("&amp;", "&");
            int idx = linkTokens.size();
            linkTokens.append(QString("<a style='color:#60CDFF;' href='%1'>%2</a>")
                                  .arg(escapeAttr(href), escapeHtml(text)));
            return QString("\x01WHLNK%1\x01").arg(idx);
        };

        // 1. Защищаем inline-код `...`
        static const QRegularExpression codeRe(R"(`([^`]+)`)");
        {
            QString out;
            int last = 0;
            auto it = codeRe.globalMatch(line);
            while (it.hasNext()) {
                auto m = it.next();
                out += line.mid(last, m.capturedStart() - last);
                int idx = codeTokens.size();
                codeTokens.append("<code style='background:rgba(255,255,255,0.10); color:#A5E8FF; padding:1px 4px;'>" + escapeHtml(m.captured(1)) + "</code>");
                out += QString("\x01WHCOD%1\x01").arg(idx);
                last = m.capturedEnd();
            }
            out += line.mid(last);
            line = out;
        }

        // 2. HTML <a href="..."><img ...></a>
        static const QRegularExpression htmlLinkedImgRe(R"re(<a\s+[^>]*href\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s>"']+))[^>]*>\s*(<img\s+[^>]+>)\s*</a>)re",
                                                        QRegularExpression::CaseInsensitiveOption);
        {
            QString out;
            int last = 0;
            auto it = htmlLinkedImgRe.globalMatch(line);
            while (it.hasNext()) {
                auto m = it.next();
                out += line.mid(last, m.capturedStart() - last);
                QString href = !m.captured(1).isNull() ? m.captured(1) : (!m.captured(2).isNull() ? m.captured(2) : m.captured(3));
                QString imgTag = m.captured(4);
                QString src = extractHtmlAttr(imgTag, "src");
                QString alt = extractHtmlAttr(imgTag, "alt");
                int w = extractHtmlAttr(imgTag, "width").toInt();
                out += pushImg(src, alt, href, w);
                last = m.capturedEnd();
            }
            out += line.mid(last);
            line = out;
        }

        // 3. HTML <img ...>
        static const QRegularExpression htmlImgRe(R"(<img\s+[^>]+>)", QRegularExpression::CaseInsensitiveOption);
        {
            QString out;
            int last = 0;
            auto it = htmlImgRe.globalMatch(line);
            while (it.hasNext()) {
                auto m = it.next();
                out += line.mid(last, m.capturedStart() - last);
                QString imgTag = m.captured(0);
                QString src = extractHtmlAttr(imgTag, "src");
                QString alt = extractHtmlAttr(imgTag, "alt");
                int w = extractHtmlAttr(imgTag, "width").toInt();
                out += pushImg(src, alt, QString(), w);
                last = m.capturedEnd();
            }
            out += line.mid(last);
            line = out;
        }

        // 4. Markdown linked image [![alt](imgUrl)](linkUrl)
        static const QRegularExpression mdLinkedImgRe(R"(\[!\[([^\]]*)\]\(([^)\s]+)(?:\s+"[^"]*")?\)\]\(([^)\s]+)\))");
        {
            QString out;
            int last = 0;
            auto it = mdLinkedImgRe.globalMatch(line);
            while (it.hasNext()) {
                auto m = it.next();
                out += line.mid(last, m.capturedStart() - last);
                out += pushImg(m.captured(2), m.captured(1), m.captured(3));
                last = m.capturedEnd();
            }
            out += line.mid(last);
            line = out;
        }

        // 5. Markdown image ![alt](imgUrl)
        static const QRegularExpression imgRe(R"(!\[([^\]]*)\]\(([^)\s]+)(?:\s+"[^"]*")?\))");
        {
            QString out;
            int last = 0;
            auto it = imgRe.globalMatch(line);
            while (it.hasNext()) {
                auto m = it.next();
                out += line.mid(last, m.capturedStart() - last);
                out += pushImg(m.captured(2), m.captured(1));
                last = m.capturedEnd();
            }
            out += line.mid(last);
            line = out;
        }

        // 6. Markdown links [text](url)
        static const QRegularExpression linkRe(R"(\[([^\]]+)\]\(([^)\s]+)\))");
        {
            QString out;
            int last = 0;
            auto it = linkRe.globalMatch(line);
            while (it.hasNext()) {
                auto m = it.next();
                out += line.mid(last, m.capturedStart() - last);
                out += pushLink(m.captured(1), m.captured(2));
                last = m.capturedEnd();
            }
            out += line.mid(last);
            line = out;
        }

        // 7. Голые ссылки на скриншоты i.imgur.com (вне кода/тегов/markdown-ссылок)
        static const QRegularExpression bareImgurRe(R"re((https?://i\.imgur\.com/[A-Za-z0-9_.\-/]+(?:\?[^\s<>"'\)\]]*)?))re",
                                                    QRegularExpression::CaseInsensitiveOption);
        {
            QString out;
            int last = 0;
            auto it = bareImgurRe.globalMatch(line);
            while (it.hasNext()) {
                auto m = it.next();
                out += line.mid(last, m.capturedStart() - last);
                QString url = m.captured(1);
                while (url.endsWith('.') || url.endsWith(',') || url.endsWith(';')) url.chop(1);
                out += pushImg(url, "Скриншот Imgur");
                last = m.capturedEnd();
            }
            out += line.mid(last);
            line = out;
        }

        // 8. Экранируем оставшийся текст и применяем простое форматирование
        line = escapeHtml(line);
        static const QRegularExpression boldRe(R"(\*\*([^*]+)\*\*)");
        line.replace(boldRe, "<b>\\1</b>");
        static const QRegularExpression italRe(R"(\*([^*]+)\*)");
        line.replace(italRe, "<i>\\1</i>");

        // 9. Возвращаем токены кода, ссылок и изображений
        for (int i = 0; i < codeTokens.size(); ++i) {
            line.replace(QString("\x01WHCOD%1\x01").arg(i), codeTokens[i]);
        }
        for (int i = 0; i < linkTokens.size(); ++i) {
            line.replace(QString("\x01WHLNK%1\x01").arg(i), linkTokens[i]);
        }
        for (int i = 0; i < imgTokens.size(); ++i) {
            line.replace(QString("\x01WHIMG%1\x01").arg(i),
                         renderImageTokenHtml(imgTokens[i], loadedImageSrcMap, failedImageUrls));
        }

        return line;
    }

    QByteArray winHttpFetchImage(const QString& url, int* httpStatusOut, QString* errorOut) {
        if (httpStatusOut) *httpStatusOut = 0;
        if (errorOut) errorOut->clear();

        QString trimmed = url.trimmed();
        if (trimmed.isEmpty()) {
            if (errorOut) *errorOut = "Пустой URL изображения.";
            return {};
        }

        URL_COMPONENTS uc{};
        uc.dwStructSize = sizeof(uc);
        wchar_t hostBuf[256]{};
        wchar_t pathBuf[2048]{};
        wchar_t extraBuf[1024]{};
        uc.lpszHostName = hostBuf;
        uc.dwHostNameLength = 256;
        uc.lpszUrlPath = pathBuf;
        uc.dwUrlPathLength = 2048;
        uc.lpszExtraInfo = extraBuf;
        uc.dwExtraInfoLength = 1024;

        std::wstring wUrl = trimmed.toStdWString();
        if (!WinHttpCrackUrl(wUrl.c_str(), static_cast<DWORD>(wUrl.size()), 0, &uc)) {
            if (errorOut) *errorOut = "Некорректный URL изображения.";
            return {};
        }

        HINTERNET hSession = WinHttpOpen(
            L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126.0.0.0 Safari/537.36",
            WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0);
        if (!hSession) {
            if (errorOut) *errorOut = QString("Не удалось инициализировать WinHTTP (код %1).").arg(GetLastError());
            return {};
        }

        WinHttpSetTimeouts(hSession, 5000, 6000, 12000, 15000);
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2
        DWORD tlsFlags = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
        tlsFlags |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#endif
        WinHttpSetOption(hSession, WINHTTP_OPTION_SECURE_PROTOCOLS, &tlsFlags, sizeof(tlsFlags));
#endif

        HINTERNET hConnect = WinHttpConnect(hSession, hostBuf, uc.nPort, 0);
        if (!hConnect) {
            if (errorOut) *errorOut = QString("Не удалось подключиться к серверу (код %1).").arg(GetLastError());
            WinHttpCloseHandle(hSession);
            return {};
        }

        std::wstring fullPath = pathBuf;
        if (uc.dwExtraInfoLength > 0) {
            fullPath += extraBuf;
        }
        if (fullPath.empty()) fullPath = L"/";

        const wchar_t* acceptTypes[] = {
            L"image/png",
            L"image/jpeg",
            L"image/gif",
            L"image/bmp",
            L"image/svg+xml",
            L"*/*",
            nullptr
        };

        DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
        HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", fullPath.c_str(), nullptr,
                                                WINHTTP_NO_REFERER, acceptTypes, flags);
        if (!hRequest) {
            if (errorOut) *errorOut = QString("Не удалось создать HTTP-запрос (код %1).").arg(GetLastError());
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            return {};
        }

        DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
        WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));

        QByteArray data;
        constexpr int kMaxImageBytes = 15 * 1024 * 1024;
        if (WinHttpSendRequest(hRequest,
                               L"Accept: image/png,image/jpeg,image/gif,image/bmp,image/svg+xml,*/*;q=0.5\r\n",
                               static_cast<DWORD>(-1),
                               WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(hRequest, nullptr)) {
            DWORD statusCode = 0, sz = sizeof(statusCode);
            WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &sz, WINHTTP_NO_HEADER_INDEX);
            if (httpStatusOut) *httpStatusOut = static_cast<int>(statusCode);

            if (statusCode >= 200 && statusCode < 300) {
                DWORD avail = 0;
                while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
                    if (data.size() + static_cast<int>(avail) > kMaxImageBytes) {
                        if (errorOut) *errorOut = "Изображение превышает лимит 15 МБ.";
                        data.clear();
                        break;
                    }
                    QByteArray chunk(static_cast<int>(avail), '\0');
                    DWORD readBytes = 0;
                    if (WinHttpReadData(hRequest, chunk.data(), avail, &readBytes) && readBytes > 0) {
                        data.append(chunk.constData(), static_cast<int>(readBytes));
                    } else {
                        break;
                    }
                }
            } else if (errorOut) {
                *errorOut = QString("HTTP %1").arg(statusCode);
            }
        } else {
            if (errorOut) *errorOut = QString("Ошибка сети (код %1).").arg(GetLastError());
        }

        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return data;
    }

    QString readRegAnyString(HKEY hKey, const wchar_t* valName, DWORD type, DWORD dataBytes) {
        if (dataBytes == 0 || dataBytes > 65536 || (type != REG_SZ && type != REG_EXPAND_SZ)) return QString();
        std::vector<wchar_t> buf((dataBytes / sizeof(wchar_t)) + 2, L'\0');
        DWORD readSz = dataBytes;
        DWORD realType = type;
        if (RegQueryValueExW(hKey, valName, nullptr, &realType, reinterpret_cast<LPBYTE>(buf.data()), &readSz) != ERROR_SUCCESS) {
            return QString();
        }
        size_t len = wcsnlen(buf.data(), readSz / sizeof(wchar_t));
        return QString::fromWCharArray(buf.data(), static_cast<int>(len));
    }
}

QString WindhawkSourceParser::modsSourceDirectory() {
    QString base = qEnvironmentVariable("ProgramData");
    if (base.isEmpty()) base = "C:\\ProgramData";
    return QDir::toNativeSeparators(base + "\\Windhawk\\ModsSource");
}

QString WindhawkSourceParser::findSourceFile(const QString& modId, bool* isLocalOut) {
    if (isLocalOut) *isLocalOut = false;
    QString id = modId.trimmed();
    if (id.isEmpty()) return QString();

    // Совместимость со старыми алиасами
    if (id == "windows-11-start-menu-styler-18" || id == "windows-11-start-menu-styler-17") {
        id = "windows-11-start-menu-styler";
    }

    QDir dir(modsSourceDirectory());
    if (!dir.exists()) return QString();

    QString direct = dir.filePath(id + ".wh.cpp");
    if (QFileInfo::exists(direct)) {
        if (isLocalOut) *isLocalOut = id.startsWith("local@");
        return QDir::toNativeSeparators(direct);
    }

    QString localVariant = dir.filePath("local@" + id + ".wh.cpp");
    if (QFileInfo::exists(localVariant)) {
        if (isLocalOut) *isLocalOut = true;
        return QDir::toNativeSeparators(localVariant);
    }

    // Поиск без учёта регистра
    const QString targetName = (id + ".wh.cpp").toLower();
    const QString targetLocal = ("local@" + id + ".wh.cpp").toLower();
    for (const QFileInfo& fi : dir.entryInfoList({"*.wh.cpp"}, QDir::Files)) {
        QString fn = fi.fileName().toLower();
        if (fn == targetName || fn == targetLocal) {
            if (isLocalOut) *isLocalOut = fn.startsWith("local@");
            return QDir::toNativeSeparators(fi.absoluteFilePath());
        }
    }
    return QString();
}

QStringList WindhawkSourceParser::listAllDownloadedModIds() {
    QStringList out;
    QDir dir(modsSourceDirectory());
    if (!dir.exists()) return out;
    for (const QFileInfo& fi : dir.entryInfoList({"*.wh.cpp"}, QDir::Files, QDir::Name)) {
        QString name = fi.fileName();
        if (name.endsWith(".wh.cpp", Qt::CaseInsensitive)) {
            name.chop(7);
        }
        if (!name.isEmpty()) out.append(name);
    }
    return out;
}

WhParsedModInfo WindhawkSourceParser::parseMod(const QString& modId) {
    bool isLocal = false;
    QString path = findSourceFile(modId, &isLocal);
    if (path.isEmpty()) {
        WhParsedModInfo empty;
        empty.modId = modId;
        return empty;
    }
    WhParsedModInfo info = parseSourceFile(path);
    info.isLocalSource = isLocal;
    if (info.modId.isEmpty()) info.modId = modId;
    return info;
}

WhParsedModInfo WindhawkSourceParser::parseSourceFile(const QString& filePath) {
    WhParsedModInfo info;
    info.sourceFilePath = QDir::toNativeSeparators(filePath);

    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return info;
    }
    // Читаем до 1 МБ (заголовки, Readme и Settings всегда в начале файла)
    QString text = QString::fromUtf8(f.read(1024 * 1024));
    f.close();
    info.foundSource = true;
    info.isLocalSource = QFileInfo(filePath).fileName().startsWith("local@", Qt::CaseInsensitive);

    QString metaBlock = extractBlock(text, "// ==WindhawkMod==", "// ==/WindhawkMod==");
    if (!metaBlock.isEmpty()) {
        auto grab = [&](const QString& tag) -> QString {
            QRegularExpression re(QString(R"(^//\s*@%1\s+([^\r\n]+))").arg(tag), QRegularExpression::MultilineOption);
            auto m = re.match(metaBlock);
            return m.hasMatch() ? m.captured(1).trimmed() : QString();
        };
        info.modId = grab("id");
        info.name = grab("name");
        info.description = grab("description");
        info.version = grab("version");
        info.author = grab("author");
        info.homepage = grab("homepage");
        info.github = grab("github");

        QRegularExpression incRe(R"(^//\s*@include\s+([^\r\n]+))", QRegularExpression::MultilineOption);
        auto it = incRe.globalMatch(metaBlock);
        while (it.hasNext()) {
            info.includes.append(it.next().captured(1).trimmed());
        }
    }

    info.readmeMarkdown = extractBlock(text, "// ==WindhawkModReadme==", "// ==/WindhawkModReadme==");

    QString settingsYaml = extractBlock(text, "// ==WindhawkModSettings==", "// ==/WindhawkModSettings==");
    if (!settingsYaml.isEmpty()) {
        parseSettingsYaml(settingsYaml, info.settings);
    }

    return info;
}

QString WindhawkSourceParser::markdownToDarkHtml(const QString& md,
                                                 const QHash<QString, QString>& loadedImageSrcMap,
                                                 const QSet<QString>& failedImageUrls) {
    if (md.trimmed().isEmpty()) {
        return "<div style='color:rgba(255,255,255,0.55); font-style:italic;'>Описание Readme отсутствует в исходнике этого мода.</div>";
    }

    QStringList lines = md.split('\n');
    QString html = "<div style='font-family:Segoe UI,sans-serif; font-size:12px; color:#E8EEF7; line-height:1.45;'>";
    bool inCode = false;
    bool inList = false;

    auto closeList = [&]() {
        if (inList) { html += "</ul>"; inList = false; }
    };

    for (QString raw : lines) {
        if (raw.endsWith('\r')) raw.chop(1);
        QString t = raw.trimmed();

        if (t.startsWith("```")) {
            closeList();
            if (!inCode) {
                html += "<pre style='background:rgba(0,0,0,0.35); border:1px solid rgba(255,255,255,0.12); padding:8px; color:#A5E8FF; font-size:11px;'>";
                inCode = true;
            } else {
                html += "</pre>";
                inCode = false;
            }
            continue;
        }
        if (inCode) {
            html += escapeHtml(raw) + "\n";
            continue;
        }

        if (t.isEmpty()) {
            closeList();
            continue;
        }
        if (t.startsWith("<details", Qt::CaseInsensitive) || t.startsWith("</details", Qt::CaseInsensitive)) continue;
        if (t.startsWith("<summary", Qt::CaseInsensitive) && t.contains("</summary>", Qt::CaseInsensitive)) {
            QString sum = t;
            sum.remove(QRegularExpression("<[^>]+>"));
            html += "<div style='color:#60CDFF; font-weight:600; margin-top:8px;'>▸ " + escapeHtml(sum.trimmed()) + "</div>";
            continue;
        }
        // Мягкая обработка частых HTML-обёрток (<p align="center">...</p>, <br/>)
        if (t.compare("<br>", Qt::CaseInsensitive) == 0 || t.compare("<br/>", Qt::CaseInsensitive) == 0 || t.compare("<br />", Qt::CaseInsensitive) == 0) {
            html += "<br/>";
            continue;
        }
        if (t.startsWith("<p", Qt::CaseInsensitive) && t.contains('>')) {
            int gt = t.indexOf('>');
            QString inner = t.mid(gt + 1);
            if (inner.endsWith("</p>", Qt::CaseInsensitive)) inner.chop(4);
            t = inner.trimmed();
            if (t.isEmpty()) continue;
        } else if (t.compare("</p>", Qt::CaseInsensitive) == 0) {
            continue;
        }

        if (t.startsWith("### ")) {
            closeList();
            html += "<h4 style='color:#7AD6FF; margin:10px 0 3px 0;'>" + formatInlineMarkdown(t.mid(4), loadedImageSrcMap, failedImageUrls) + "</h4>";
        } else if (t.startsWith("## ")) {
            closeList();
            html += "<h3 style='color:#60CDFF; margin:12px 0 4px 0; border-bottom:1px solid rgba(96,205,255,0.22);'>" + formatInlineMarkdown(t.mid(3), loadedImageSrcMap, failedImageUrls) + "</h3>";
        } else if (t.startsWith("# ")) {
            closeList();
            html += "<h2 style='color:#FFFFFF; margin:12px 0 5px 0;'>" + formatInlineMarkdown(t.mid(2), loadedImageSrcMap, failedImageUrls) + "</h2>";
        } else if (t.startsWith("- ") || t.startsWith("* ")) {
            if (!inList) { html += "<ul style='margin:3px 0 6px 18px; padding:0;'>"; inList = true; }
            html += "<li style='margin:2px 0;'>" + formatInlineMarkdown(t.mid(2), loadedImageSrcMap, failedImageUrls) + "</li>";
        } else if (t.startsWith("---")) {
            closeList();
            html += "<hr style='border:none; border-top:1px solid rgba(255,255,255,0.12); margin:8px 0;'/>";
        } else {
            closeList();
            html += "<p style='margin:4px 0;'>" + formatInlineMarkdown(t, loadedImageSrcMap, failedImageUrls) + "</p>";
        }
    }
    closeList();
    if (inCode) html += "</pre>";
    html += "</div>";
    return html;
}

QString WindhawkSourceParser::normalizeImageUrl(const QString& rawUrl) {
    QString url = rawUrl.trimmed();
    if (url.isEmpty()) return QString();
    url.replace("&amp;", "&");
    if (url.startsWith("//")) url = "https:" + url;
    if (url.startsWith("i.imgur.com/", Qt::CaseInsensitive) || url.startsWith("imgur.com/", Qt::CaseInsensitive)) {
        url = "https://" + url;
    }

    QUrl parsed(url);
    if (!parsed.isValid()) return QString();
    QString scheme = parsed.scheme().toLower();
    if (scheme != "http" && scheme != "https") return QString();

    QString host = parsed.host().toLower();
    if (host == "i.imgur.com" || host == "imgur.com" || host == "www.imgur.com") {
        parsed.setScheme("https");
        if (host == "imgur.com" || host == "www.imgur.com") {
            // Если это прямая ссылка вида imgur.com/abc123 (не альбом /a/ и не галерея /gallery/)
            QString path = parsed.path();
            static const QRegularExpression singleIdRe(R"(^/([A-Za-z0-9]{5,12})(?:\.(png|jpe?g|gif|webp|bmp))?$)",
                                                       QRegularExpression::CaseInsensitiveOption);
            auto m = singleIdRe.match(path);
            if (m.hasMatch()) {
                QString ext = m.captured(2).isEmpty() ? "png" : m.captured(2).toLower();
                parsed.setHost("i.imgur.com");
                parsed.setPath("/" + m.captured(1) + "." + ext);
            }
        }
    }
    return parsed.toString();
}

QStringList WindhawkSourceParser::extractImageUrls(const QString& md) {
    QStringList urls;
    if (md.trimmed().isEmpty()) return urls;

    QStringList lines = md.split('\n');
    bool inCode = false;
    QHash<QString, QString> emptyMap;
    QSet<QString> emptySet;
    for (QString raw : lines) {
        if (raw.endsWith('\r')) raw.chop(1);
        QString t = raw.trimmed();
        if (t.startsWith("```")) {
            inCode = !inCode;
            continue;
        }
        if (inCode || t.isEmpty()) continue;
        formatInlineMarkdown(t, emptyMap, emptySet, &urls);
    }
    return urls;
}

QString WindhawkSourceParser::imageCacheDirectory() {
    QString base = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (base.isEmpty()) {
        base = qEnvironmentVariable("LOCALAPPDATA");
        if (base.isEmpty()) base = QDir::tempPath();
        base += "/StereoTweaker";
    }
    QString dirPath = QDir::toNativeSeparators(base + "/WindhawkImageCache");
    QDir().mkpath(dirPath);
    return dirPath;
}

QString WindhawkSourceParser::imageCachePathForUrl(const QString& normalizedUrl) {
    QByteArray hash = QCryptographicHash::hash(normalizedUrl.toUtf8(), QCryptographicHash::Sha256).toHex();
    QString path = QUrl(normalizedUrl).path().toLower();
    QString ext = ".img";
    if (path.endsWith(".png")) ext = ".png";
    else if (path.endsWith(".jpg") || path.endsWith(".jpeg")) ext = ".jpg";
    else if (path.endsWith(".gif")) ext = ".gif";
    else if (path.endsWith(".bmp")) ext = ".bmp";
    else if (path.endsWith(".svg")) ext = ".svg";
    return QDir(imageCacheDirectory()).filePath(QString::fromLatin1(hash) + ext);
}

QByteArray WindhawkSourceParser::loadCachedImage(const QString& url) {
    QString norm = normalizeImageUrl(url);
    if (norm.isEmpty()) return {};
    QString cachePath = imageCachePathForUrl(norm);
    QFile f(cachePath);
    if (!f.exists() || f.size() <= 0) return {};
    if (!f.open(QIODevice::ReadOnly)) return {};
    return f.readAll();
}

QByteArray WindhawkSourceParser::downloadImageBytes(const QString& url, int* httpStatusOut, QString* errorOut) {
    QString norm = normalizeImageUrl(url);
    if (norm.isEmpty()) {
        if (errorOut) *errorOut = "Неподдерживаемый URL изображения.";
        return {};
    }

    QByteArray bytes = winHttpFetchImage(norm, httpStatusOut, errorOut);
    if (!bytes.isEmpty()) {
        QImage testImg = QImage::fromData(bytes);
        if (!testImg.isNull()) {
            return bytes;
        }
    }

    // Фолбэк для i.imgur.com/*.webp -> пробуем .png (т.к. в сборке Qt нет qwebp.dll)
    QUrl u(norm);
    if (u.host().compare("i.imgur.com", Qt::CaseInsensitive) == 0) {
        QString p = u.path();
        if (p.endsWith(".webp", Qt::CaseInsensitive)) {
            u.setPath(p.left(p.size() - 5) + ".png");
            int fbStatus = 0;
            QString fbErr;
            QByteArray fbBytes = winHttpFetchImage(u.toString(), &fbStatus, &fbErr);
            if (!fbBytes.isEmpty() && !QImage::fromData(fbBytes).isNull()) {
                if (httpStatusOut) *httpStatusOut = fbStatus;
                if (errorOut) errorOut->clear();
                return fbBytes;
            }
        }
    }

    if (!bytes.isEmpty()) {
        if (errorOut && errorOut->isEmpty()) {
            *errorOut = "Ответ сервера не является поддерживаемым изображением (PNG/JPG/GIF/BMP/SVG).";
        }
        return {};
    }
    return {};
}

QByteArray WindhawkSourceParser::loadOrDownloadImage(const QString& url,
                                                     bool forceRefresh,
                                                     int* httpStatusOut,
                                                     QString* errorOut) {
    QString norm = normalizeImageUrl(url);
    if (norm.isEmpty()) {
        if (errorOut) *errorOut = "Некорректный URL изображения.";
        return {};
    }

    if (!forceRefresh) {
        QByteArray cached = loadCachedImage(norm);
        if (!cached.isEmpty() && !QImage::fromData(cached).isNull()) {
            if (httpStatusOut) *httpStatusOut = 200;
            if (errorOut) errorOut->clear();
            return cached;
        }
    }

    QByteArray downloaded = downloadImageBytes(norm, httpStatusOut, errorOut);
    if (!downloaded.isEmpty()) {
        QString cachePath = imageCachePathForUrl(norm);
        QSaveFile sf(cachePath);
        if (sf.open(QIODevice::WriteOnly)) {
            sf.write(downloaded);
            sf.commit();
        }
    }
    return downloaded;
}

QString WindhawkSourceParser::quickTranslateLabelToRu(const QString& englishLabel) {
    QString s = englishLabel.trimmed();
    if (s.isEmpty()) return s;
    for (const QChar& ch : s) {
        if (ch.unicode() >= 0x0400 && ch.unicode() <= 0x04FF) {
            return s; // уже на русском
        }
    }

    static const QHash<QString, QString> exact = {
        {"theme", "Тема оформления"},
        {"color", "Цвет"},
        {"opacity", "Непрозрачность"},
        {"width", "Ширина"},
        {"height", "Высота"},
        {"max width", "Макс. ширина"},
        {"font size", "Размер шрифта"},
        {"font family", "Шрифт"},
        {"font weight", "Жирность шрифта"},
        {"font style", "Стиль шрифта"},
        {"text color", "Цвет текста"},
        {"text alignment", "Выравнивание текста"},
        {"text spacing", "Интервал между строками"},
        {"hidden", "Скрыть"},
        {"show seconds", "Показывать секунды"},
        {"time format", "Формат времени"},
        {"date format", "Формат даты"},
        {"weekday format", "Формат дня недели"},
        {"top line", "Верхняя строка"},
        {"middle line", "Средняя строка"},
        {"bottom line", "Нижняя строка"},
        {"tooltip line", "Строка подсказки"},
        {"update interval", "Интервал обновления"},
        {"click through taskbar", "Клик сквозь пустую панель задач"},
        {"disable new start menu layout", "Отключить новый макет меню «Пуск»"},
        {"web content custom js", "Свой JS для панели поиска"},
        {"old taskbar on win11", "Старая панель задач Windows 11"},
        {"style constants", "Константы стилей"},
        {"control styles", "Стили элементов XAML"},
        {"theme resource variables", "Переменные темы"}
    };

    QString low = s.toLower();
    if (exact.contains(low)) return exact.value(low);

    QString out = s;
    const QVector<QPair<QString, QString>> terms = {
        {"Taskbar", "Панель задач"},
        {"Start menu", "Меню «Пуск»"},
        {"Notification Center", "Центр уведомлений"},
        {"File Explorer", "Проводник"},
        {"Settings", "Настройки"},
        {"Theme", "Тема"},
        {"Style", "Стиль"},
        {"Animation", "Анимация"},
        {"Duration", "Длительность"},
        {"Delay", "Задержка"},
        {"Transparency", "Прозрачность"},
        {"Opacity", "Непрозрачность"},
        {"Background", "Фон"},
        {"Border", "Рамка"},
        {"Radius", "Скругление"},
        {"Scale", "Масштаб"},
        {"Size", "Размер"},
        {"Position", "Позиция"},
        {"Alignment", "Выравнивание"},
        {"Hidden", "Скрыт"},
        {"Enabled", "Включено"},
        {"Disabled", "Выключено"}
    };
    for (const auto& pair : terms) {
        if (out.compare(pair.first, Qt::CaseInsensitive) == 0) return pair.second;
    }
    return s;
}

void WindhawkSourceParser::applyLiveRegistryValues(const QString& modId, QVector<WhParsedSetting>& settings) {
    QString realId = modId.trimmed();
    if (realId == "windows-11-start-menu-styler-18" || realId == "windows-11-start-menu-styler-17") {
        realId = "windows-11-start-menu-styler";
    }
    QString path = "SOFTWARE\\Windhawk\\Engine\\Mods\\" + realId + "\\Settings";
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, path.toStdWString().c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS) {
        return;
    }

    QHash<QString, QString> liveMap;
    QHash<QString, QString> liveTypes;
    DWORD idx = 0;
    wchar_t nameBuf[512];
    while (true) {
        DWORD nLen = 512, type = 0, dataSz = 0;
        LONG probe = RegEnumValueW(hKey, idx, nameBuf, &nLen, nullptr, &type, nullptr, &dataSz);
        if (probe != ERROR_SUCCESS) break;
        ++idx;
        QString vName = QString::fromWCharArray(nameBuf, static_cast<int>(nLen));
        if (type == REG_DWORD) {
            DWORD val = 0, sz = sizeof(val);
            if (RegQueryValueExW(hKey, nameBuf, nullptr, &type, reinterpret_cast<LPBYTE>(&val), &sz) == ERROR_SUCCESS) {
                liveMap.insert(vName, QString::number(static_cast<int>(val)));
                liveTypes.insert(vName, "int");
            }
        } else if (type == REG_SZ || type == REG_EXPAND_SZ) {
            QString val = readRegAnyString(hKey, nameBuf, type, dataSz);
            liveMap.insert(vName, val);
            liveTypes.insert(vName, "string");
        }
    }
    RegCloseKey(hKey);

    QSet<QString> seen;
    for (auto& s : settings) {
        seen.insert(s.key);
        if (liveMap.contains(s.key)) {
            QString lv = liveMap.value(s.key);
            if (s.type == "bool") {
                s.currentValue = (lv == "1" || lv.compare("true", Qt::CaseInsensitive) == 0) ? "1" : "0";
            } else {
                s.currentValue = lv;
            }
        }
    }

    // Добавляем любые дополнительные параметры, которые есть в реестре, но отсутствовали в YAML
    for (auto it = liveMap.cbegin(); it != liveMap.cend(); ++it) {
        if (seen.contains(it.key())) continue;
        if (it.key().endsWith("Count")) continue;
        WhParsedSetting extra;
        extra.key = it.key();
        extra.displayName = it.key();
        extra.displayNameRu = quickTranslateLabelToRu(it.key());
        extra.type = liveTypes.value(it.key(), "string");
        extra.defaultValue = it.value();
        extra.currentValue = it.value();
        if (extra.type == "int") {
            int v = extra.currentValue.toInt();
            extra.minInt = qMin(0, v * 2);
            extra.maxInt = qMax(100, qAbs(v) * 4);
        }
        settings.append(extra);
    }
}

bool WindhawkSourceParser::writeLiveRegistrySetting(const QString& modId,
                                                    const QString& key,
                                                    const QString& type,
                                                    const QString& rawValue,
                                                    QString* errorOut) {
    QString realId = modId.trimmed();
    if (realId == "windows-11-start-menu-styler-18" || realId == "windows-11-start-menu-styler-17") {
        realId = "windows-11-start-menu-styler";
    }
    if (realId.isEmpty() || key.isEmpty()) {
        if (errorOut) *errorOut = "Не указан ID мода или ключ параметра.";
        return false;
    }

    QString settingsPath = "SOFTWARE\\Windhawk\\Engine\\Mods\\" + realId + "\\Settings";
    HKEY hKey = nullptr;
    LONG openRes = RegCreateKeyExW(HKEY_LOCAL_MACHINE, settingsPath.toStdWString().c_str(), 0, nullptr,
                                   REG_OPTION_NON_VOLATILE, KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &hKey, nullptr);
    if (openRes != ERROR_SUCCESS) {
        if (errorOut) *errorOut = QString("Нет доступа к реестру Windhawk (код %1). Запустите программу от имени Администратора.").arg(openRes);
        return false;
    }

    std::wstring wKey = key.toStdWString();
    LONG res = ERROR_SUCCESS;
    if (type == "bool") {
        DWORD v = (rawValue == "1" || rawValue.compare("true", Qt::CaseInsensitive) == 0) ? 1u : 0u;
        res = RegSetValueExW(hKey, wKey.c_str(), 0, REG_DWORD, reinterpret_cast<const BYTE*>(&v), sizeof(v));
    } else if (type == "int") {
        DWORD v = static_cast<DWORD>(rawValue.toInt());
        res = RegSetValueExW(hKey, wKey.c_str(), 0, REG_DWORD, reinterpret_cast<const BYTE*>(&v), sizeof(v));
    } else {
        std::wstring wVal = rawValue.toStdWString();
        res = RegSetValueExW(hKey, wKey.c_str(), 0, REG_SZ,
                             reinterpret_cast<const BYTE*>(wVal.c_str()),
                             static_cast<DWORD>((wVal.size() + 1) * sizeof(wchar_t)));
    }
    RegCloseKey(hKey);

    if (res != ERROR_SUCCESS) {
        if (errorOut) *errorOut = QString("Ошибка записи «%1» (код %2).").arg(key).arg(res);
        return false;
    }

    // Обновляем SettingsChangeTime, чтобы движок Windhawk подхватил изменения на лету!
    QString modRootPath = "SOFTWARE\\Windhawk\\Engine\\Mods\\" + realId;
    HKEY hRoot = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, modRootPath.toStdWString().c_str(), 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &hRoot) == ERROR_SUCCESS) {
        DWORD ts = static_cast<DWORD>(QDateTime::currentSecsSinceEpoch());
        RegSetValueExW(hRoot, L"SettingsChangeTime", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&ts), sizeof(ts));
        RegCloseKey(hRoot);
    }

    return true;
}
