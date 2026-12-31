#pragma once
#include <QObject>
#include <QString>

class QApplication;
class QWidget;
class QMenu;

// Полная система локализации (RU / EN) для StereoTweaker Win2027 и установщика StereoTweakerSetup.
// Поддерживает мгновенное переключение языка без перезапуска, автоматический перевод
// всех виджетов, меню, таблиц, диалогов и шаблонных строк (%1, %2).
class AppI18n : public QObject {
    Q_OBJECT
public:
    static AppI18n& instance();

    // "ru" или "en"
    static QString language();
    static bool isEnglish();
    static void setLanguage(const QString& langCode);

    // Инициализация словаря и глобального автопереводчика на QApplication
    static void installOnApplication(QApplication* app);

    // Перевести произвольную русскую строку на текущий язык (если "ru" — возвращает как есть)
    static QString trText(const QString& ruText);

    // Перевести дерево виджетов / меню / все открытые окна приложения
    static void translateWidgetTree(QWidget* root);
    static void translateMenu(QMenu* menu);
    static void retranslateAllTopLevelWidgets();

    static int loadedEntryCount();

signals:
    void languageChanged(const QString& newLang);

private:
    explicit AppI18n(QObject* parent = nullptr);
    void ensureLoaded();
    QString translateToEn(const QString& ruText);

    bool m_loaded = false;
    QString m_lang = "ru";
};
