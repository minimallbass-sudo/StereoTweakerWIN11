#include "AppI18n.h"
#include <windows.h>

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QGroupBox>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QRegularExpression>
#include <QSettings>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextBrowser>
#include <QTimer>
#include <QTreeWidget>
#include <QVector>
#include <QWidget>

namespace {

constexpr int kRuItemRole = Qt::UserRole + 911;

struct TemplateRule {
    QString prefix;          // быстрый фильтр по префиксу до первого %1
    QRegularExpression rx;
    QString enTemplate;
    QVector<int> argOrder;   // номера %N в порядке появления в RU-шаблоне
};

QHash<QString, QString>& exactMap() {
    static QHash<QString, QString> m;
    return m;
}

QVector<TemplateRule>& templateRules() {
    static QVector<TemplateRule> r;
    return r;
}

QHash<QString, QString>& runtimeCache() {
    static QHash<QString, QString> c;
    return c;
}

bool containsCyrillic(const QString& s) {
    for (QChar ch : s) {
        const ushort u = ch.unicode();
        if ((u >= 0x0400 && u <= 0x04FF) || u == 0x0401 || u == 0x0451) return true;
    }
    return false;
}

void buildTemplateRule(const QString& ru, const QString& en) {
    if (!ru.contains('%') || ru.size() > 360) return;
    static const QRegularExpression argRx("%([1-9])");
    QRegularExpressionMatchIterator it = argRx.globalMatch(ru);
    if (!it.hasNext()) return;

    QString pattern = "^";
    QVector<int> order;
    int lastPos = 0;
    QString firstPrefix;
    bool first = true;
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        const QString lit = ru.mid(lastPos, m.capturedStart() - lastPos);
        if (first) {
            firstPrefix = lit;
            first = false;
        }
        pattern += QRegularExpression::escape(lit);
        pattern += "(.+?)";
        order.append(m.captured(1).toInt());
        lastPos = m.capturedEnd();
    }
    pattern += QRegularExpression::escape(ru.mid(lastPos));
    pattern += "$";

    if (order.isEmpty()) return;
    // Не добавляем слишком общие шаблоны вроде "^(.+?)$"
    if (firstPrefix.isEmpty() && lastPos == ru.size() && order.size() == 1) return;

    TemplateRule tr;
    tr.prefix = firstPrefix;
    tr.rx = QRegularExpression(pattern, QRegularExpression::DotMatchesEverythingOption);
    tr.enTemplate = en;
    tr.argOrder = order;
    templateRules().append(std::move(tr));
}

QString applyFallbackUnitsAndPhrases(QString s) {
    // Часто встречающиеся динамические фрагменты, склеиваемые через '+'
    static const QVector<QPair<QString, QString>> pairs = {
        {"Текущая версия:", "Current version:"},
        {"Новая версия:", "New version:"},
        {"Версия:", "Version:"},
        {"Размер:", "Size:"},
        {"Путь:", "Path:"},
        {"Тип:", "Type:"},
        {"Статус:", "Status:"},
        {"Ошибка:", "Error:"},
        {"Всего:", "Total:"},
        {"Папок:", "Folders:"},
        {"Файлов:", "Files:"},
        {"Строк:", "Lines:"},
        {"Символов:", "Characters:"},
        {"Загрузка:", "Downloading:"},
        {"Загружено:", "Downloaded:"},
        {"Найдено обновлений:", "Updates found:"},
        {"Найдено:", "Found:"},
        {"Установлено:", "Installed:"},
        {"Выбрано:", "Selected:"},
        {"Вижу окно:", "Active window:"},
        {"Задержка скрытия:", "Auto-hide delay:"},
        {"расчёт веса…", "calculating size…"},
        {"расчёт…", "calculating…"},
        {" папок, ", " folders, "},
        {" файлов", " files"},
        {" файла", " files"},
        {" файл", " file"},
        {" шт.", " pcs"},
        {" сек", " sec"},
        {" мин", " min"},
        {" мс", " ms"},
        {" ГБ", " GB"},
        {" МБ", " MB"},
        {" КБ", " KB"},
        {" Б", " B"},
        {"Вкл.", "On"},
        {"Выкл.", "Off"},
    };
    for (const auto& pr : pairs) {
        if (s.contains(pr.first)) s.replace(pr.first, pr.second);
    }
    return s;
}

class GlobalI18nFilter : public QObject {
public:
    explicit GlobalI18nFilter(QObject* parent = nullptr) : QObject(parent) {}

protected:
    bool eventFilter(QObject* obj, QEvent* ev) override {
        const QEvent::Type t = ev->type();
        if (t == QEvent::Show || t == QEvent::Polish) {
            if (auto* m = qobject_cast<QMenu*>(obj)) {
                AppI18n::translateMenu(m);
            } else if (auto* w = qobject_cast<QWidget*>(obj)) {
                if (w->isWindow() || qobject_cast<QMessageBox*>(w)) {
                    AppI18n::translateWidgetTree(w);
                    // Повторный лёгкий проход для асинхронно догруженных таблиц/списков
                    QPointer<QWidget> wp(w);
                    QTimer::singleShot(140, [wp]() {
                        if (wp) AppI18n::translateWidgetTree(wp);
                    });
                } else if (AppI18n::isEnglish()) {
                    // Для динамически добавленных вкладок/карточек
                    if (qobject_cast<QLabel*>(w) || qobject_cast<QAbstractButton*>(w) ||
                        qobject_cast<QComboBox*>(w) || qobject_cast<QTreeWidget*>(w) ||
                        qobject_cast<QTableWidget*>(w) || qobject_cast<QListWidget*>(w)) {
                        AppI18n::translateWidgetTree(w);
                    }
                }
            }
        } else if (t == QEvent::ToolTip) {
            if (auto* w = qobject_cast<QWidget*>(obj)) {
                const QString curTip = w->toolTip();
                if (!curTip.isEmpty()) {
                    if (containsCyrillic(curTip)) {
                        w->setProperty("_i18n_ru_tip", curTip);
                    }
                    const QString orig = w->property("_i18n_ru_tip").toString();
                    if (!orig.isEmpty()) {
                        const QString target = AppI18n::isEnglish() ? AppI18n::trText(orig) : orig;
                        if (curTip != target) w->setToolTip(target);
                    }
                }
            }
        }
        return false;
    }
};

template <typename Getter, typename Setter>
void syncPropText(QObject* obj, const char* propName, Getter getFn, Setter setFn) {
    const QString cur = getFn();
    if (cur.isEmpty()) return;
    if (containsCyrillic(cur)) {
        obj->setProperty(propName, cur);
    }
    const QString orig = obj->property(propName).toString();
    if (orig.isEmpty()) return;
    const QString target = AppI18n::isEnglish() ? AppI18n::trText(orig) : orig;
    if (cur != target) {
        setFn(target);
    }
}

void translateTreeItemRecursive(QTreeWidgetItem* item, int cols) {
    if (!item) return;
    for (int c = 0; c < cols; ++c) {
        const QString cur = item->text(c);
        if (!cur.isEmpty()) {
            if (containsCyrillic(cur)) item->setData(c, kRuItemRole, cur);
            const QString orig = item->data(c, kRuItemRole).toString();
            if (!orig.isEmpty()) {
                const QString target = AppI18n::isEnglish() ? AppI18n::trText(orig) : orig;
                if (cur != target) item->setText(c, target);
            }
        }
    }
    for (int i = 0; i < item->childCount(); ++i) {
        translateTreeItemRecursive(item->child(i), cols);
    }
}

} // namespace

AppI18n::AppI18n(QObject* parent) : QObject(parent) {
    QSettings st("StereoTipLab", "StereoTweaker");
    if (st.contains("App/Language")) {
        const QString v = st.value("App/Language", "ru").toString().trimmed().toLower();
        m_lang = (v == "en") ? "en" : "ru";
    } else {
        m_lang = (QLocale::system().language() == QLocale::Russian) ? "ru" : "en";
    }
}

AppI18n& AppI18n::instance() {
    static AppI18n s;
    return s;
}

QString AppI18n::language() {
    return instance().m_lang;
}

bool AppI18n::isEnglish() {
    return instance().m_lang == "en";
}

void AppI18n::setLanguage(const QString& langCode) {
    const QString norm = (langCode.trimmed().toLower() == "en") ? "en" : "ru";
    auto& inst = instance();
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("App/Language", norm);
    st.sync();
    if (inst.m_lang != norm) {
        inst.m_lang = norm;
        if (norm == "en") inst.ensureLoaded();
        retranslateAllTopLevelWidgets();
        emit inst.languageChanged(norm);
    }
}

void AppI18n::ensureLoaded() {
    if (m_loaded) return;
    m_loaded = true;

    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        appDir + "/assets/i18n/en.json",
        appDir + "/../assets/i18n/en.json",
        QDir::currentPath() + "/assets/i18n/en.json",
        "E:/Мои приложения/StereoTweakerWIN11/assets/i18n/en.json"
    };

    QString foundPath;
    for (const QString& c : candidates) {
        if (QFileInfo::exists(c)) {
            foundPath = c;
            break;
        }
    }
    QByteArray jsonBytes;
    if (!foundPath.isEmpty()) {
        QFile f(foundPath);
        if (f.open(QIODevice::ReadOnly)) {
            jsonBytes = f.readAll();
            f.close();
        }
    }
    if (jsonBytes.isEmpty()) {
        // Резервная загрузка встроенного ресурса RCDATA #202 (работает даже в одиночном Portable .exe!)
        HRSRC hRes = FindResourceW(nullptr, MAKEINTRESOURCEW(202), RT_RCDATA);
        if (hRes) {
            HGLOBAL hMem = LoadResource(nullptr, hRes);
            DWORD sz = SizeofResource(nullptr, hRes);
            const void* data = LockResource(hMem);
            if (data && sz > 0) {
                jsonBytes = QByteArray(static_cast<const char*>(data), static_cast<int>(sz));
            }
        }
    }
    if (jsonBytes.isEmpty()) return;

    const QJsonDocument doc = QJsonDocument::fromJson(jsonBytes);
    if (!doc.isObject()) return;

    const QJsonObject obj = doc.object();
    auto& em = exactMap();
    em.reserve(obj.size() + 64);
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        const QString k = it.key();
        const QString v = it.value().toString();
        if (k.isEmpty() || v.isEmpty()) continue;
        em.insert(k, v);
        if (k.contains('%')) {
            buildTemplateRule(k, v);
        }
    }
}

int AppI18n::loadedEntryCount() {
    instance().ensureLoaded();
    return exactMap().size();
}

QString AppI18n::translateToEn(const QString& ruText) {
    if (ruText.isEmpty() || !containsCyrillic(ruText)) return ruText;
    ensureLoaded();

    auto& cache = runtimeCache();
    if (auto cit = cache.constFind(ruText); cit != cache.constEnd()) {
        return cit.value();
    }

    auto& em = exactMap();
    // 1. Точное совпадение
    if (auto it = em.constFind(ruText); it != em.constEnd()) {
        cache.insert(ruText, it.value());
        return it.value();
    }

    // 2. Совпадение после trim (с сохранением внешних пробелов)
    const QString trimmed = ruText.trimmed();
    if (trimmed != ruText) {
        if (auto it = em.constFind(trimmed); it != em.constEnd()) {
            const int lead = ruText.indexOf(trimmed);
            const QString out = ruText.left(lead) + it.value() + ruText.mid(lead + trimmed.size());
            cache.insert(ruText, out);
            return out;
        }
    }

    // 3. Построчный перевод для многострочных текстов
    if (ruText.contains('\n')) {
        const QStringList lines = ruText.split('\n');
        QStringList outLines;
        outLines.reserve(lines.size());
        bool anyChanged = false;
        for (const QString& ln : lines) {
            const QString t = translateToEn(ln);
            if (t != ln) anyChanged = true;
            outLines.append(t);
        }
        if (anyChanged) {
            const QString joined = outLines.join('\n');
            cache.insert(ruText, joined);
            return joined;
        }
    }

    // 4. Совпадение по шаблонным правилам (%1, %2...)
    for (const auto& rule : templateRules()) {
        if (!rule.prefix.isEmpty() && !trimmed.startsWith(rule.prefix)) continue;
        const QRegularExpressionMatch m = rule.rx.match(trimmed);
        if (m.hasMatch()) {
            QString out = rule.enTemplate;
            for (int i = 0; i < rule.argOrder.size(); ++i) {
                QString cap = m.captured(i + 1);
                if (containsCyrillic(cap)) {
                    cap = applyFallbackUnitsAndPhrases(cap);
                }
                out.replace(QString("%%1").arg(rule.argOrder[i]), cap);
            }
            cache.insert(ruText, out);
            return out;
        }
    }

    // 5. Перевод составных строк через ' • ' / ' — ' / ' | '
    for (const QString& sep : {QStringLiteral(" • "), QStringLiteral(" — "), QStringLiteral(" | ")}) {
        if (ruText.contains(sep)) {
            const QStringList parts = ruText.split(sep);
            QStringList outParts;
            bool changed = false;
            for (const QString& p : parts) {
                const QString tp = translateToEn(p);
                if (tp != p) changed = true;
                outParts.append(tp);
            }
            if (changed) {
                const QString res = outParts.join(sep);
                cache.insert(ruText, res);
                return res;
            }
        }
    }

    // 6. Резервная подстановка типовых префиксов и единиц измерения
    const QString fb = applyFallbackUnitsAndPhrases(ruText);
    cache.insert(ruText, fb);
    return fb;
}

QString AppI18n::trText(const QString& ruText) {
    if (!isEnglish()) return ruText;
    return instance().translateToEn(ruText);
}

void AppI18n::installOnApplication(QApplication* app) {
    if (!app) return;
    if (isEnglish()) instance().ensureLoaded();
    static GlobalI18nFilter* s_filter = nullptr;
    if (!s_filter) {
        s_filter = new GlobalI18nFilter(app);
        app->installEventFilter(s_filter);
    }
}

void AppI18n::translateMenu(QMenu* menu) {
    if (!menu) return;
    syncPropText(menu, "_i18n_ru_title",
                 [menu]() { return menu->title(); },
                 [menu](const QString& s) { menu->setTitle(s); });
    for (QAction* act : menu->actions()) {
        if (!act || act->isSeparator()) continue;
        syncPropText(act, "_i18n_ru_text",
                     [act]() { return act->text(); },
                     [act](const QString& s) { act->setText(s); });
        if (act->menu()) translateMenu(act->menu());
    }
}

void AppI18n::translateWidgetTree(QWidget* root) {
    if (!root) return;
    if (isEnglish()) instance().ensureLoaded();

    auto handleOne = [](QWidget* w) {
        if (!w) return;
        if (w->isWindow()) {
            syncPropText(w, "_i18n_ru_wtitle",
                         [w]() { return w->windowTitle(); },
                         [w](const QString& s) { w->setWindowTitle(s); });
        }
        syncPropText(w, "_i18n_ru_tip",
                     [w]() { return w->toolTip(); },
                     [w](const QString& s) { w->setToolTip(s); });

        if (auto* lbl = qobject_cast<QLabel*>(w)) {
            syncPropText(lbl, "_i18n_ru_text",
                         [lbl]() { return lbl->text(); },
                         [lbl](const QString& s) { lbl->setText(s); });
        } else if (auto* btn = qobject_cast<QAbstractButton*>(w)) {
            syncPropText(btn, "_i18n_ru_text",
                         [btn]() { return btn->text(); },
                         [btn](const QString& s) { btn->setText(s); });
        } else if (auto* le = qobject_cast<QLineEdit*>(w)) {
            syncPropText(le, "_i18n_ru_ph",
                         [le]() { return le->placeholderText(); },
                         [le](const QString& s) { le->setPlaceholderText(s); });
        } else if (auto* gb = qobject_cast<QGroupBox*>(w)) {
            syncPropText(gb, "_i18n_ru_title",
                         [gb]() { return gb->title(); },
                         [gb](const QString& s) { gb->setTitle(s); });
        } else if (auto* cb = qobject_cast<QComboBox*>(w)) {
            QStringList origItems = cb->property("_i18n_ru_items").toStringList();
            if (origItems.size() != cb->count()) {
                origItems.clear();
                for (int i = 0; i < cb->count(); ++i) origItems.append(cb->itemText(i));
                cb->setProperty("_i18n_ru_items", origItems);
            } else {
                for (int i = 0; i < cb->count(); ++i) {
                    const QString cur = cb->itemText(i);
                    if (containsCyrillic(cur)) origItems[i] = cur;
                }
                cb->setProperty("_i18n_ru_items", origItems);
            }
            for (int i = 0; i < cb->count() && i < origItems.size(); ++i) {
                const QString target = isEnglish() ? trText(origItems[i]) : origItems[i];
                if (cb->itemText(i) != target) cb->setItemText(i, target);
            }
        } else if (auto* tw = qobject_cast<QTabWidget*>(w)) {
            QStringList origTabs = tw->property("_i18n_ru_tabs").toStringList();
            if (origTabs.size() != tw->count()) {
                origTabs.clear();
                for (int i = 0; i < tw->count(); ++i) origTabs.append(tw->tabText(i));
                tw->setProperty("_i18n_ru_tabs", origTabs);
            }
            for (int i = 0; i < tw->count() && i < origTabs.size(); ++i) {
                const QString target = isEnglish() ? trText(origTabs[i]) : origTabs[i];
                if (tw->tabText(i) != target) tw->setTabText(i, target);
            }
        } else if (auto* mb = qobject_cast<QMessageBox*>(w)) {
            syncPropText(mb, "_i18n_ru_text",
                         [mb]() { return mb->text(); },
                         [mb](const QString& s) { mb->setText(s); });
            syncPropText(mb, "_i18n_ru_info",
                         [mb]() { return mb->informativeText(); },
                         [mb](const QString& s) { mb->setInformativeText(s); });
        } else if (auto* tree = qobject_cast<QTreeWidget*>(w)) {
            const int cols = tree->columnCount();
            if (auto* hdr = tree->headerItem()) {
                translateTreeItemRecursive(hdr, cols);
            }
            for (int i = 0; i < tree->topLevelItemCount(); ++i) {
                translateTreeItemRecursive(tree->topLevelItem(i), cols);
            }
        } else if (auto* tbl = qobject_cast<QTableWidget*>(w)) {
            const int cols = tbl->columnCount();
            const int rows = tbl->rowCount();
            for (int c = 0; c < cols; ++c) {
                if (auto* hi = tbl->horizontalHeaderItem(c)) {
                    const QString cur = hi->text();
                    if (containsCyrillic(cur)) hi->setData(kRuItemRole, cur);
                    const QString orig = hi->data(kRuItemRole).toString();
                    if (!orig.isEmpty()) {
                        const QString target = isEnglish() ? trText(orig) : orig;
                        if (cur != target) hi->setText(target);
                    }
                }
            }
            for (int r = 0; r < rows; ++r) {
                for (int c = 0; c < cols; ++c) {
                    if (auto* it = tbl->item(r, c)) {
                        const QString cur = it->text();
                        if (containsCyrillic(cur)) it->setData(kRuItemRole, cur);
                        const QString orig = it->data(kRuItemRole).toString();
                        if (!orig.isEmpty()) {
                            const QString target = isEnglish() ? trText(orig) : orig;
                            if (cur != target) it->setText(target);
                        }
                    }
                }
            }
        } else if (auto* lw = qobject_cast<QListWidget*>(w)) {
            for (int i = 0; i < lw->count(); ++i) {
                if (auto* it = lw->item(i)) {
                    const QString cur = it->text();
                    if (containsCyrillic(cur)) it->setData(kRuItemRole, cur);
                    const QString orig = it->data(kRuItemRole).toString();
                    if (!orig.isEmpty()) {
                        const QString target = isEnglish() ? trText(orig) : orig;
                        if (cur != target) it->setText(target);
                    }
                }
            }
        } else if (auto* menu = qobject_cast<QMenu*>(w)) {
            translateMenu(menu);
        }
    };

    handleOne(root);
    const QList<QWidget*> children = root->findChildren<QWidget*>();
    for (QWidget* ch : children) {
        handleOne(ch);
    }
}

void AppI18n::retranslateAllTopLevelWidgets() {
    for (QWidget* w : QApplication::topLevelWidgets()) {
        translateWidgetTree(w);
    }
}
