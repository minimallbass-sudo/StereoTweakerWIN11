#pragma once
#include <QWidget>
#include <QPushButton>
#include <QCheckBox>
#include <QComboBox>
#include <QSlider>
#include <QLabel>
#include <QLineEdit>
#include <QTableWidget>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QKeySequenceEdit>
#include "StereoSwitcher.h"

class StereoSwitcherWidget : public QWidget {
    Q_OBJECT
public:
    explicit StereoSwitcherWidget(StereoSwitcherEngine* engine, QWidget* parent = nullptr);
    void refreshFromEngine();

private:
    void setupUi();
    void updateHeroButtons();
    void reloadRulesTables();
    void saveUiToEngine();

    StereoSwitcherEngine* m_engine = nullptr;
    bool m_syncing = false;

    // Hero-панель (в стиле Caramba Switcher + Windows 11 Fluent)
    QPushButton* m_heroAutoBtn = nullptr;
    QPushButton* m_heroSingleShiftBtn = nullptr;
    QPushButton* m_heroAiBtn = nullptr;
    QLabel* m_liveLayoutBadge = nullptr;
    QLabel* m_statsLbl = nullptr;
    QLabel* m_lastActionLbl = nullptr;

    // Вкладка 1: Основные и горячие клавиши
    QCheckBox* m_chkAutoSpace = nullptr;
    QCheckBox* m_chkDoubleShift = nullptr;
    QCheckBox* m_chkSingleShift = nullptr;
    QCheckBox* m_chkBothShifts = nullptr;
    QCheckBox* m_chkDoubleCtrlRu = nullptr;
    QCheckBox* m_chkDoubleCaps = nullptr;
    QCheckBox* m_chkAutoTypos = nullptr;
    QCheckBox* m_chkAutoSpellWin = nullptr;
    QCheckBox* m_chkUndoSpellBksp = nullptr;
    QCheckBox* m_chkLearnBksp = nullptr;
    QCheckBox* m_chkPlaySound = nullptr;
    QComboBox* m_soundPresetCombo = nullptr;
    QCheckBox* m_chkAiAssist = nullptr;
    QCheckBox* m_chkAiHotkey = nullptr;
    QKeySequenceEdit* m_spellHotkeyEdit = nullptr;
    QLabel* m_spellDictStatusLbl = nullptr;
    QCheckBox* m_chkSyncTalk = nullptr;
    QCheckBox* m_chkTranslatorBridge = nullptr;
    QPlainTextEdit* m_sandboxEdit = nullptr;
    QLabel* m_sandboxStatusLbl = nullptr;

    // Вкладка 2: Круглый анимированный бейдж раскладки
    QCheckBox* m_chkShowBadge = nullptr;
    QComboBox* m_badgePosCombo = nullptr;
    QComboBox* m_badgeVisCombo = nullptr;
    QSlider* m_badgeSizeSlider = nullptr;
    QLabel* m_badgeSizeVal = nullptr;
    QSlider* m_badgeOpSlider = nullptr;
    QLabel* m_badgeOpVal = nullptr;
    QSlider* m_badgeDelaySlider = nullptr;
    QLabel* m_badgeDelayVal = nullptr;
    QCheckBox* m_chkBadgePulse = nullptr;

    // Вкладка 3: Автозамены и исключения
    QTableWidget* m_replaceTable = nullptr;
    QLineEdit* m_repFromEdit = nullptr;
    QLineEdit* m_repToEdit = nullptr;
    QListWidget* m_excWordsList = nullptr;
    QLineEdit* m_excWordEdit = nullptr;
    QListWidget* m_excAppsList = nullptr;
    QLineEdit* m_excAppEdit = nullptr;
};
