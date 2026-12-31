#include "StereoSwitcherWidget.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QFormLayout>
#include <QFrame>
#include <QTabWidget>
#include <QScrollArea>
#include <QHeaderView>
#include <QMessageBox>
#include <QFileDialog>
#include <QDialog>
#include <QFileInfo>
#include <QTimer>

namespace {
QString circleToggleStyle(bool on, const QString& accentHex, const QString& glowRgba) {
    if (on) {
        return QString(
            "QPushButton { background: %2; color: #FFFFFF; border: 2px solid %1; "
            "border-radius: 36px; font-size: 22px; font-weight: 700; }"
            "QPushButton:hover { background: %1; color: #07131E; }"
        ).arg(accentHex, glowRgba);
    }
    return QString(
        "QPushButton { background: rgba(255,255,255,0.04); color: rgba(255,255,255,0.55); "
        "border: 2px solid rgba(255,255,255,0.18); border-radius: 36px; font-size: 22px; font-weight: 700; }"
        "QPushButton:hover { background: rgba(255,255,255,0.10); color: #FFFFFF; border-color: %1; }"
    ).arg(accentHex);
}
}

StereoSwitcherWidget::StereoSwitcherWidget(StereoSwitcherEngine* engine, QWidget* parent)
    : QWidget(parent), m_engine(engine) {
    setupUi();
    refreshFromEngine();

    if (m_engine) {
        connect(m_engine, &StereoSwitcherEngine::settingsChanged, this, [this]() {
            if (!m_syncing) refreshFromEngine();
        });
        connect(m_engine, &StereoSwitcherEngine::layoutChanged, this, [this](const QString& code) {
            if (!m_liveLayoutBadge) return;
            m_liveLayoutBadge->setText("Раскладка: " + code);
            const bool isRu = (code == "RU");
            m_liveLayoutBadge->setStyleSheet(isRu
                ? "color: #7DD3FC; background: rgba(56,189,248,0.16); border: 1px solid rgba(56,189,248,0.45); border-radius: 10px; padding: 4px 12px; font-size: 12px; font-weight: 700;"
                : "color: #FCD34D; background: rgba(245,158,11,0.16); border: 1px solid rgba(245,158,11,0.45); border-radius: 10px; padding: 4px 12px; font-size: 12px; font-weight: 700;");
        });
        connect(m_engine, &StereoSwitcherEngine::actionLogged, this, [this](const QString& summary) {
            if (m_lastActionLbl) m_lastActionLbl->setText("Последнее действие: " + summary);
            if (m_statsLbl && m_engine) {
                m_statsLbl->setText(QString("Переключений: %1  •  ИИ-правок: %2")
                    .arg(m_engine->switchesCount()).arg(m_engine->aiFixesCount()));
            }
        });
        connect(m_engine, &StereoSwitcherEngine::aiFixCompleted, this,
                [this](const QString& /*orig*/, const QString& fixed, const QString& provider, bool replaced) {
            if (m_sandboxStatusLbl && !replaced && !fixed.isEmpty()) {
                m_sandboxEdit->setPlainText(fixed);
                m_sandboxStatusLbl->setText("✨ Исправлено (" + provider + ")");
            }
        });
    }
}

void StereoSwitcherWidget::setupUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(10);

    // ===== 1. Верхняя Hero-карточка в стиле Caramba Switcher + Windows 11 Fluent =====
    auto* hero = new QFrame(this);
    hero->setStyleSheet(
        "QFrame { background: qlineargradient(x1:0, y1:0, x2:1, y2:1, "
        "stop:0 rgba(28,38,58,0.92), stop:0.55 rgba(20,28,44,0.92), stop:1 rgba(18,36,46,0.92)); "
        "border: 1px solid rgba(96,205,255,0.28); border-radius: 14px; }"
    );
    auto* heroLayout = new QHBoxLayout(hero);
    heroLayout->setContentsMargins(18, 14, 18, 14);
    heroLayout->setSpacing(18);

    // 3 круглые кнопки-переключатели
    auto makeCircleCol = [&](QPushButton*& btn, const QString& glyph, const QString& caption, const QString& tip) {
        auto* col = new QVBoxLayout();
        col->setAlignment(Qt::AlignCenter);
        col->setSpacing(6);
        btn = new QPushButton(glyph, hero);
        btn->setFixedSize(72, 72);
        btn->setCheckable(true);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setToolTip(tip);
        auto* lbl = new QLabel(caption, hero);
        lbl->setAlignment(Qt::AlignCenter);
        lbl->setStyleSheet("color: #E2EEFF; font-size: 11.5px; font-weight: 600; background: transparent; border: none;");
        col->addWidget(btn, 0, Qt::AlignCenter);
        col->addWidget(lbl, 0, Qt::AlignCenter);
        return col;
    };

    heroLayout->addLayout(makeCircleCol(m_heroAutoBtn, "Ā", "Автопереключение",
        "Включить или выключить автоматическое переключение раскладки RU ↔ EN"));
    heroLayout->addLayout(makeCircleCol(m_heroSingleShiftBtn, "⇧", "Single Shift",
        "Одиночное нажатие Shift меняет раскладку клавиатуры"));
    heroLayout->addLayout(makeCircleCol(m_heroAiBtn, "✨", "StereoTalk ИИ",
        "Исправление орфографии, раскладки и пунктуации через ИИ (Alt+Shift+F и панель выделения)"));

    // Правая информационная колонка (горячие клавиши и живой статус)
    auto* infoCol = new QVBoxLayout();
    infoCol->setSpacing(5);

    auto* topStatusRow = new QHBoxLayout();
    auto* titleLbl = new QLabel("Stereo Switcher", hero);
    titleLbl->setStyleSheet("color: #FFFFFF; font-size: 17px; font-weight: 700; background: transparent; border: none;");
    m_liveLayoutBadge = new QLabel("Раскладка: " + StereoSwitcherEngine::currentForegroundLayoutCode(), hero);
    m_liveLayoutBadge->setStyleSheet(
        "color: #7DD3FC; background: rgba(56,189,248,0.16); border: 1px solid rgba(56,189,248,0.45); "
        "border-radius: 10px; padding: 4px 12px; font-size: 12px; font-weight: 700;"
    );
    topStatusRow->addWidget(titleLbl);
    topStatusRow->addSpacing(8);
    topStatusRow->addWidget(m_liveLayoutBadge);
    topStatusRow->addStretch();
    infoCol->addLayout(topStatusRow);

    auto* hotkeysLbl = new QLabel(
        "<b>Double Shift</b> — переключить последнее слово или выделение  •  "
        "<b>Single Shift</b> — сменить раскладку<br>"
        "<b>Shift + Shift</b> (левый + правый) — вкл./выкл. автопереключение  •  "
        "<b>Alt + Shift + F</b> — исправить выделение через ИИ", hero);
    hotkeysLbl->setWordWrap(true);
    hotkeysLbl->setStyleSheet("color: #B8CEE8; font-size: 11.5px; background: transparent; border: none;");
    infoCol->addWidget(hotkeysLbl);

    auto* metaRow = new QHBoxLayout();
    m_statsLbl = new QLabel("Переключений: 0  •  ИИ-правок: 0", hero);
    m_statsLbl->setStyleSheet("color: #6CCB5F; font-size: 11px; font-weight: 600; background: transparent; border: none;");
    m_lastActionLbl = new QLabel("Готов к работе в фоне", hero);
    m_lastActionLbl->setStyleSheet("color: rgba(255,255,255,0.62); font-size: 11px; background: transparent; border: none;");
    metaRow->addWidget(m_statsLbl);
    metaRow->addSpacing(12);
    metaRow->addWidget(m_lastActionLbl, 1);
    infoCol->addLayout(metaRow);

    heroLayout->addLayout(infoCol, 1);
    root->addWidget(hero);

    // ===== 2. Подвкладки расширенных настроек =====
    auto* tabs = new QTabWidget(this);
    tabs->setStyleSheet(
        "QTabWidget::pane { border: 1px solid rgba(255,255,255,0.10); border-radius: 10px; background: rgba(255,255,255,0.025); }"
        "QTabBar::tab { background: rgba(255,255,255,0.05); color: rgba(255,255,255,0.78); "
        "border: 1px solid rgba(255,255,255,0.09); border-bottom: none; border-top-left-radius: 8px; "
        "border-top-right-radius: 8px; padding: 7px 14px; margin-right: 4px; font-size: 12px; font-weight: 600; }"
        "QTabBar::tab:selected { background: rgba(96,205,255,0.16); color: #FFFFFF; border-color: rgba(96,205,255,0.45); }"
        "QTabBar::tab:hover { background: rgba(255,255,255,0.10); color: #FFFFFF; }"
    );

    const QString chkStyle = "QCheckBox { color: #EAF2FC; font-size: 12px; spacing: 7px; }";
    const QString cardStyle =
        "QFrame { background: rgba(255,255,255,0.03); border: 1px solid rgba(255,255,255,0.08); border-radius: 10px; }";
    const QString btnAccent =
        "QPushButton { background: rgba(96,205,255,0.16); color: #8BE7FF; border: 1px solid rgba(96,205,255,0.38); "
        "border-radius: 7px; padding: 6px 12px; font-size: 12px; font-weight: 600; }"
        "QPushButton:hover { background: rgba(96,205,255,0.28); color: #FFFFFF; }";
    const QString btnGreen =
        "QPushButton { background: rgba(36,211,127,0.16); color: #6BF2AE; border: 1px solid rgba(36,211,127,0.42); "
        "border-radius: 7px; padding: 6px 12px; font-size: 12px; font-weight: 600; }"
        "QPushButton:hover { background: rgba(36,211,127,0.28); color: #FFFFFF; }";

    // --- Подвкладка 1: Основные, ИИ и песочница ---
    auto* tabMain = new QWidget(tabs);
    auto* mainScroll = new QScrollArea(tabMain);
    mainScroll->setWidgetResizable(true);
    mainScroll->setFrameShape(QFrame::NoFrame);
    mainScroll->setStyleSheet("background: transparent;");
    auto* mainWrap = new QWidget(mainScroll);
    auto* mainGrid = new QGridLayout(mainWrap);
    mainGrid->setContentsMargins(14, 14, 14, 14);
    mainGrid->setSpacing(12);

    // Карточка: Переключение и орфография
    auto* cardSwitch = new QFrame(mainWrap);
    cardSwitch->setObjectName("Win11SectionCard");
    cardSwitch->setStyleSheet(Win11Ui::sectionCardStyle());
    auto* csLay = new QVBoxLayout(cardSwitch);
    csLay->setContentsMargins(14, 12, 14, 12);
    csLay->setSpacing(6);
    auto* csTitle = new QLabel("⌨ Переключение раскладки и орфография", cardSwitch);
    csTitle->setStyleSheet("color: #60CDFF; font-size: 13.5px; font-weight: 600; border: none; background: transparent;");
    csLay->addWidget(csTitle);

    csLay->addWidget(Win11Ui::makeCompactToggleRow(cardSwitch, "Автопереключение на лету (по пробелу, Enter, знакам)", true, &m_chkAutoSpace));
    csLay->addWidget(Win11Ui::makeCompactToggleRow(cardSwitch, "Double Shift — переключить последнее слово или выделение", true, &m_chkDoubleShift));
    csLay->addWidget(Win11Ui::makeCompactToggleRow(cardSwitch, "Single Shift — одиночный Shift меняет раскладку", false, &m_chkSingleShift));
    csLay->addWidget(Win11Ui::makeCompactToggleRow(cardSwitch, "Shift + Shift (левый + правый) — вкл./выкл. автопереключение", true, &m_chkBothShifts));
    csLay->addWidget(Win11Ui::makeCompactToggleRow(cardSwitch, "Double Ctrl — перевести выделенный текст / диктовку на русский", true, &m_chkDoubleCtrlRu));
    csLay->addWidget(Win11Ui::makeCompactToggleRow(cardSwitch, "Исправлять двойные заглавные буквы (ПРивет → Привет)", true, &m_chkDoubleCaps));
    csLay->addWidget(Win11Ui::makeCompactToggleRow(cardSwitch, "Автозамена пользовательских сниппетов", true, &m_chkAutoTypos));
    csLay->addWidget(Win11Ui::makeCompactToggleRow(cardSwitch, "Автоисправление опечаток по словарю Windows 11 (ISpellChecker)", true, &m_chkAutoSpellWin));
    csLay->addWidget(Win11Ui::makeCompactToggleRow(cardSwitch, "Отмена исправления орфографии по Backspace (в течение 5 сек)", true, &m_chkUndoSpellBksp));
    csLay->addWidget(Win11Ui::makeCompactToggleRow(cardSwitch, "Обучение: отмена Backspace запоминает слово в исключения", true, &m_chkLearnBksp));
    csLay->addWidget(Win11Ui::makeCompactToggleRow(cardSwitch, "Звуковой сигнал при замене, отмене и переключении", true, &m_chkPlaySound));

    auto* sndRow = new QHBoxLayout();
    auto* sndLbl = new QLabel("Сигнал:", cardSwitch);
    sndLbl->setStyleSheet("color: #CFE9FF; font-size: 11.5px; font-weight: 600; border: none; background: transparent;");
    m_soundPresetCombo = new QComboBox(cardSwitch);
    m_soundPresetCombo->addItems({"Мягкий тон", "Чёткий клик", "Хрустальный аккорд", "Системный звук"});
    m_soundPresetCombo->setStyleSheet("QComboBox{background:rgba(255,255,255,0.08);color:#fff;border:1px solid rgba(255,255,255,0.16);border-radius:6px;padding:3px 8px;font-size:11.5px;}");
    auto* sndTestBtn = new QPushButton("▶", cardSwitch);
    sndTestBtn->setFixedWidth(30);
    sndTestBtn->setToolTip("Проверить звук");
    sndTestBtn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.18);color:#60CDFF;border:1px solid rgba(96,205,255,0.38);border-radius:6px;padding:3px;font-weight:700;}");
    auto* sndCustomBtn = new QPushButton("🔊 Свои WAV…", cardSwitch);
    sndCustomBtn->setStyleSheet("QPushButton{background:rgba(255,255,255,0.07);color:#E2E8F0;border:1px solid rgba(255,255,255,0.16);border-radius:6px;padding:3px 9px;font-size:11px;font-weight:600;}QPushButton:hover{background:rgba(96,205,255,0.22);color:#fff;}");
    sndRow->addWidget(sndLbl);
    sndRow->addWidget(m_soundPresetCombo, 1);
    sndRow->addWidget(sndTestBtn);
    sndRow->addWidget(sndCustomBtn);
    csLay->addLayout(sndRow);

    connect(sndTestBtn, &QPushButton::clicked, this, [this]() {
        if (!m_syncing) saveUiToEngine();
        if (m_engine) m_engine->playSoundEvent(SwitcherSoundEvent::SpellFix);
    });
    connect(sndCustomBtn, &QPushButton::clicked, this, [this]() {
        if (!m_engine) return;
        QDialog dlg(this);
        dlg.setWindowTitle("Звуки событий Stereo Switcher");
        dlg.setMinimumWidth(520);
        dlg.setStyleSheet("QDialog{background:#121826;color:#F0F6FC;}QLabel{color:#E2E8F0;font-size:12px;}QPushButton{background:rgba(255,255,255,0.08);color:#fff;border:1px solid rgba(255,255,255,0.16);border-radius:6px;padding:5px 10px;font-size:11.5px;}QPushButton:hover{background:rgba(96,205,255,0.22);}");
        auto* vl = new QVBoxLayout(&dlg);
        vl->setContentsMargins(16, 14, 16, 14);
        vl->setSpacing(10);
        auto* hdr = new QLabel("Выберите свои .WAV файлы для событий (если пусто — используется выбранный пресет):", &dlg);
        hdr->setWordWrap(true);
        vl->addWidget(hdr);

        StereoSwitcherSettings cur = m_engine->settings();
        auto addSndRow = [&](const QString& title, SwitcherSoundEvent ev, QString& fieldRef) {
            auto* r = new QHBoxLayout();
            auto* l = new QLabel(title, &dlg);
            l->setFixedWidth(185);
            auto* pathL = new QLabel(fieldRef.isEmpty() ? "(пресет)" : QFileInfo(fieldRef).fileName(), &dlg);
            pathL->setStyleSheet("color:#60CDFF;font-size:11.5px;");
            auto* pickB = new QPushButton("Файл…", &dlg);
            auto* testB = new QPushButton("▶", &dlg);
            testB->setFixedWidth(30);
            auto* clrB = new QPushButton("✕", &dlg);
            clrB->setFixedWidth(30);
            connect(pickB, &QPushButton::clicked, &dlg, [&, pathL]() {
                const QString f = QFileDialog::getOpenFileName(&dlg, "Выберите WAV-файл", QString(), "WAV audio (*.wav)");
                if (!f.isEmpty()) {
                    fieldRef = f;
                    pathL->setText(QFileInfo(f).fileName());
                    m_engine->updateSettings(cur);
                }
            });
            connect(clrB, &QPushButton::clicked, &dlg, [&, pathL]() {
                fieldRef.clear();
                pathL->setText("(пресет)");
                m_engine->updateSettings(cur);
            });
            connect(testB, &QPushButton::clicked, &dlg, [this, ev]() {
                m_engine->playSoundEvent(ev);
            });
            r->addWidget(l);
            r->addWidget(pathL, 1);
            r->addWidget(pickB);
            r->addWidget(testB);
            r->addWidget(clrB);
            vl->addLayout(r);
        };
        addSndRow("Автопереключение:", SwitcherSoundEvent::AutoSwitch, cur.soundAutoSwitchWav);
        addSndRow("Орфография / автозамена:", SwitcherSoundEvent::SpellFix, cur.soundSpellFixWav);
        addSndRow("Отмена исправления:", SwitcherSoundEvent::Undo, cur.soundUndoWav);
        addSndRow("Double Shift:", SwitcherSoundEvent::DoubleShift, cur.soundDoubleShiftWav);
        addSndRow("ИИ / Перевод (Ctrl×2):", SwitcherSoundEvent::AiFix, cur.soundAiFixWav);

        auto* okBtn = new QPushButton("Готово", &dlg);
        okBtn->setStyleSheet("QPushButton{background:#60CDFF;color:#001F2A;border:none;border-radius:7px;padding:6px 18px;font-weight:700;}");
        connect(okBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
        auto* bot = new QHBoxLayout();
        bot->addStretch();
        bot->addWidget(okBtn);
        vl->addLayout(bot);
        dlg.exec();
    });
    csLay->addStretch();
    mainGrid->addWidget(cardSwitch, 0, 0);

    // Карточка: Связь со StereoTalk ИИ и Переводчиком
    auto* cardBridge = new QFrame(mainWrap);
    cardBridge->setObjectName("Win11SectionCard");
    cardBridge->setStyleSheet(Win11Ui::sectionCardStyle());
    auto* cbLay = new QVBoxLayout(cardBridge);
    cbLay->setContentsMargins(14, 12, 14, 12);
    cbLay->setSpacing(6);
    auto* cbTitle = new QLabel("✨ Связь со StereoTalk ИИ и Переводчиком", cardBridge);
    cbTitle->setStyleSheet("color: #24D37F; font-size: 13.5px; font-weight: 600; border: none; background: transparent;");
    cbLay->addWidget(cbTitle);

    cbLay->addWidget(Win11Ui::makeCompactToggleRow(cardBridge, "Подключать StereoTalk ИИ для пунктуации и длинных фраз", true, &m_chkAiAssist));
    cbLay->addWidget(Win11Ui::makeCompactToggleRow(cardBridge, "Включить глобальную горячую клавишу проверки орфографии", true, &m_chkAiHotkey));
    cbLay->addWidget(Win11Ui::makeCompactToggleRow(cardBridge, "Синхронизировать словарь автозамен со StereoTalk", true, &m_chkSyncTalk));
    cbLay->addWidget(Win11Ui::makeCompactToggleRow(cardBridge, "Показывать кнопки «⇄ Раскладка» и «✨ ИИ» в мини-панели переводчика", true, &m_chkTranslatorBridge));

    // Настройка горячей клавиши проверки орфографии
    auto* hkRow = new QHBoxLayout();
    auto* hkLbl = new QLabel("Клавиша орфографии:", cardBridge);
    hkLbl->setStyleSheet("color: #CFE9FF; font-size: 12px; font-weight: 600; border: none; background: transparent;");
    m_spellHotkeyEdit = new QKeySequenceEdit(cardBridge);
    m_spellHotkeyEdit->setMaximumSequenceLength(1);
    m_spellHotkeyEdit->setFixedWidth(135);
    m_spellHotkeyEdit->setStyleSheet(
        "QKeySequenceEdit { background: rgba(10,16,28,0.85); color: #60CDFF; "
        "border: 1px solid rgba(96,205,255,0.40); border-radius: 6px; padding: 4px 8px; font-size: 12px; font-weight: 700; }"
    );
    auto makePresetHk = [&](const QString& seq) {
        auto* b = new QPushButton(seq, cardBridge);
        b->setCursor(Qt::PointingHandCursor);
        b->setStyleSheet("QPushButton{background:rgba(255,255,255,0.06);color:#CFE9FF;border:1px solid rgba(255,255,255,0.14);border-radius:5px;padding:3px 7px;font-size:10.5px;}QPushButton:hover{background:rgba(96,205,255,0.22);color:#fff;}");
        connect(b, &QPushButton::clicked, this, [this, seq]() {
            m_spellHotkeyEdit->setKeySequence(QKeySequence(seq));
            if (!m_syncing) saveUiToEngine();
        });
        return b;
    };
    hkRow->addWidget(hkLbl);
    hkRow->addWidget(m_spellHotkeyEdit);
    hkRow->addWidget(makePresetHk("Alt+Shift+F"));
    hkRow->addWidget(makePresetHk("F7"));
    hkRow->addWidget(makePresetHk("Ctrl+Shift+S"));
    hkRow->addStretch();
    cbLay->addLayout(hkRow);

    m_spellDictStatusLbl = new QLabel("📚 " + StereoSwitcherEngine::spellCheckerStatusText(), cardBridge);
    m_spellDictStatusLbl->setWordWrap(true);
    m_spellDictStatusLbl->setStyleSheet("color: #6CCB5F; font-size: 11px; font-weight: 600; border: none; background: transparent;");
    cbLay->addWidget(m_spellDictStatusLbl);

    auto* trNote = new QLabel(
        "Мини-панель (Перевести • Копировать • Вырезать • ⇄ • ✨) появляется только при выделении текста "
        "или нажатии ПКМ непосредственно по тексту (не мешает на рабочем столе и папках).", cardBridge);
    trNote->setWordWrap(true);
    trNote->setStyleSheet("color: rgba(255,255,255,0.62); font-size: 11px; border: none; background: transparent; padding-top: 4px;");
    cbLay->addWidget(trNote);
    cbLay->addStretch();
    mainGrid->addWidget(cardBridge, 0, 1);

    // Карточка: Песочница проверки
    auto* cardSand = new QFrame(mainWrap);
    cardSand->setStyleSheet(cardStyle);
    auto* sdLay = new QVBoxLayout(cardSand);
    sdLay->setContentsMargins(14, 12, 14, 12);
    sdLay->setSpacing(8);
    auto* sdTitle = new QLabel("🧪 Песочница проверки (попробуйте напечатать «ghbdtn vbh» + Пробел)", cardSand);
    sdTitle->setStyleSheet("color: #B4A0FF; font-size: 12.5px; font-weight: 700; border: none; background: transparent;");
    sdLay->addWidget(sdTitle);

    m_sandboxEdit = new QPlainTextEdit(cardSand);
    m_sandboxEdit->setPlaceholderText("Напечатайте здесь текст в неверной раскладке (например: ghbdtn rfr ltkf) или вставьте текст с ошибками и нажмите «✨ Исправить ИИ»…");
    m_sandboxEdit->setMaximumHeight(82);
    m_sandboxEdit->setStyleSheet(
        "QPlainTextEdit { background: rgba(10,16,28,0.85); color: #F1F5F9; border: 1px solid rgba(180,160,255,0.30); "
        "border-radius: 8px; padding: 8px; font-size: 13px; }"
    );
    sdLay->addWidget(m_sandboxEdit);

    auto* sdBtns = new QHBoxLayout();
    auto* btnConvSand = new QPushButton("⇄ Переключить раскладку текста", cardSand);
    btnConvSand->setStyleSheet(btnAccent);
    auto* btnAiSand = new QPushButton("✨ Исправить через StereoTalk ИИ", cardSand);
    btnAiSand->setStyleSheet(btnGreen);
    m_sandboxStatusLbl = new QLabel(cardSand);
    m_sandboxStatusLbl->setStyleSheet("color: #94A3B8; font-size: 11.5px; border: none; background: transparent;");
    sdBtns->addWidget(btnConvSand);
    sdBtns->addWidget(btnAiSand);
    sdBtns->addWidget(m_sandboxStatusLbl, 1);
    sdLay->addLayout(sdBtns);
    mainGrid->addWidget(cardSand, 1, 0, 1, 2);

    connect(btnConvSand, &QPushButton::clicked, this, [this]() {
        const QString src = m_sandboxEdit->toPlainText();
        if (src.trimmed().isEmpty()) return;
        const QString conv = StereoSwitcherEngine::convertLayoutSmart(src);
        m_sandboxEdit->setPlainText(conv);
        m_sandboxStatusLbl->setText("⇄ Раскладка переключена");
    });
    connect(btnAiSand, &QPushButton::clicked, this, [this]() {
        const QString src = m_sandboxEdit->toPlainText().trimmed();
        if (src.isEmpty() || !m_engine) return;
        m_sandboxStatusLbl->setText("⏳ StereoTalk ИИ проверяет орфографию и раскладку…");
        m_engine->aiFixSelectedTextAsync(src);
    });

    mainScroll->setWidget(mainWrap);
    auto* tabMainLay = new QVBoxLayout(tabMain);
    tabMainLay->setContentsMargins(0, 0, 0, 0);
    tabMainLay->addWidget(mainScroll);
    tabs->addTab(tabMain, "⚙ Основные и ИИ");

    // --- Подвкладка 2: Круглый анимированный бейдж раскладки ---
    auto* tabBadge = new QWidget(tabs);
    auto* bLay = new QVBoxLayout(tabBadge);
    bLay->setContentsMargins(16, 16, 16, 16);
    bLay->setSpacing(12);

    bLay->addWidget(Win11Ui::makeToggleRow(tabBadge, "Включить круглый анимированный бейдж раскладки (RU / EN)",
        "Показывает текущую раскладку рядом с курсором или текстовой кареткой", true, &m_chkShowBadge));

    auto* bForm = new QFormLayout();
    bForm->setSpacing(10);
    const QString comboStyle =
        "QComboBox { background: rgba(255,255,255,0.08); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.16); "
        "border-radius: 6px; padding: 5px 10px; font-size: 12px; min-width: 280px; }";

    m_badgePosCombo = new QComboBox(tabBadge);
    m_badgePosCombo->addItem("Рядом с курсором мыши", 0);
    m_badgePosCombo->addItem("Рядом с линией ввода (кареткой)", 1);
    m_badgePosCombo->addItem("Умный режим (у каретки при печати, у курсора при движении)", 2);
    m_badgePosCombo->setStyleSheet(comboStyle);
    bForm->addRow("Позиция бейджа:", m_badgePosCombo);

    m_badgeVisCombo = new QComboBox(tabBadge);
    m_badgeVisCombo->addItem("Показывать всегда", 0);
    m_badgeVisCombo->addItem("При смене раскладки и печати (с автоскрытием)", 1);
    m_badgeVisCombo->addItem("Только в текстовых полях (каретка / I-beam)", 2);
    m_badgeVisCombo->setStyleSheet(comboStyle);
    bForm->addRow("Режим показа:", m_badgeVisCombo);

    auto makeSliderRow = [&](QSlider*& sl, QLabel*& valLbl, int mn, int mx, const QString& suffix) {
        auto* row = new QHBoxLayout();
        sl = new QSlider(Qt::Horizontal, tabBadge);
        sl->setRange(mn, mx);
        valLbl = new QLabel(tabBadge);
        valLbl->setFixedWidth(64);
        valLbl->setStyleSheet("color: #60CDFF; font-weight: 700;");
        connect(sl, &QSlider::valueChanged, valLbl, [valLbl, suffix](int v) {
            valLbl->setText(QString::number(v) + suffix);
        });
        row->addWidget(sl, 1);
        row->addWidget(valLbl);
        return row;
    };

    bForm->addRow("Размер круга:", makeSliderRow(m_badgeSizeSlider, m_badgeSizeVal, 24, 48, " px"));
    bForm->addRow("Непрозрачность:", makeSliderRow(m_badgeOpSlider, m_badgeOpVal, 45, 100, "%"));
    bForm->addRow("Автоскрытие:", makeSliderRow(m_badgeDelaySlider, m_badgeDelayVal, 600, 6000, " мс"));
    bLay->addLayout(bForm);

    bLay->addWidget(Win11Ui::makeToggleRow(tabBadge, "Орбитальный блик, пульсация и волна-вспышка",
        "Плавная анимация при смене раскладки или исправлении текста через ИИ", true, &m_chkBadgePulse));

    auto* previewBtnRow = new QHBoxLayout();
    auto* previewBadgeBtn = new QPushButton("👁 Предпросмотр анимации бейджа у курсора", tabBadge);
    previewBadgeBtn->setStyleSheet(btnAccent);
    connect(previewBadgeBtn, &QPushButton::clicked, this, [this]() {
        saveUiToEngine();
        if (m_engine) m_engine->previewBadgeAnimation();
    });
    previewBtnRow->addWidget(previewBadgeBtn);
    previewBtnRow->addStretch();
    bLay->addLayout(previewBtnRow);
    bLay->addStretch();
    tabs->addTab(tabBadge, "🔵 Бейдж раскладки");

    // --- Подвкладка 3: Автозамены, слова-исключения и приложения ---
    auto* tabRules = new QWidget(tabs);
    auto* rGrid = new QGridLayout(tabRules);
    rGrid->setContentsMargins(14, 14, 14, 14);
    rGrid->setSpacing(12);

    const QString inputStyle =
        "QLineEdit { background: rgba(255,255,255,0.07); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.16); "
        "border-radius: 6px; padding: 5px 8px; font-size: 12px; }";
    const QString listStyle =
        "QListWidget, QTableWidget { background: rgba(10,16,28,0.75); color: #E8F1FC; "
        "border: 1px solid rgba(255,255,255,0.10); border-radius: 8px; font-size: 12px; }";

    // Колонка 1: Автозамены (общие со StereoTalk)
    auto* repBox = new QVBoxLayout();
    auto* repHdr = new QHBoxLayout();
    auto* repLbl = new QLabel("📝 Автозамены (общие со StereoTalk)", tabRules);
    repLbl->setStyleSheet("color: #60CDFF; font-weight: 700; font-size: 12.5px;");
    auto* syncTalkBtn = new QPushButton("🔄 Синхр. StereoTalk", tabRules);
    syncTalkBtn->setStyleSheet(btnGreen);
    repHdr->addWidget(repLbl);
    repHdr->addStretch();
    repHdr->addWidget(syncTalkBtn);
    repBox->addLayout(repHdr);

    m_replaceTable = new QTableWidget(0, 2, tabRules);
    m_replaceTable->setHorizontalHeaderLabels({"Ввод", "Замена"});
    m_replaceTable->horizontalHeader()->setStretchLastSection(true);
    m_replaceTable->verticalHeader()->setVisible(false);
    m_replaceTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_replaceTable->setStyleSheet(listStyle);
    repBox->addWidget(m_replaceTable, 1);

    auto* repAddRow = new QHBoxLayout();
    m_repFromEdit = new QLineEdit(tabRules);
    m_repFromEdit->setPlaceholderText("Что (напр. спс)");
    m_repFromEdit->setStyleSheet(inputStyle);
    m_repToEdit = new QLineEdit(tabRules);
    m_repToEdit->setPlaceholderText("На что (спасибо)");
    m_repToEdit->setStyleSheet(inputStyle);
    auto* repAddBtn = new QPushButton("+", tabRules);
    repAddBtn->setFixedWidth(32);
    repAddBtn->setStyleSheet(btnAccent);
    auto* repDelBtn = new QPushButton("✕", tabRules);
    repDelBtn->setFixedWidth(32);
    repDelBtn->setStyleSheet("QPushButton{background:rgba(255,95,115,0.18);color:#FF9AA8;border:1px solid rgba(255,95,115,0.35);border-radius:6px;padding:5px;}");
    repAddRow->addWidget(m_repFromEdit);
    repAddRow->addWidget(m_repToEdit);
    repAddRow->addWidget(repAddBtn);
    repAddRow->addWidget(repDelBtn);
    repBox->addLayout(repAddRow);
    rGrid->addLayout(repBox, 0, 0);

    // Колонка 2: Слова-исключения
    auto* wBox = new QVBoxLayout();
    auto* wLbl = new QLabel("🚫 Слова-исключения", tabRules);
    wLbl->setStyleSheet("color: #FCE100; font-weight: 700; font-size: 12.5px;");
    wBox->addWidget(wLbl);
    m_excWordsList = new QListWidget(tabRules);
    m_excWordsList->setStyleSheet(listStyle);
    wBox->addWidget(m_excWordsList, 1);
    auto* wAddRow = new QHBoxLayout();
    m_excWordEdit = new QLineEdit(tabRules);
    m_excWordEdit->setPlaceholderText("Слово (не переключать)");
    m_excWordEdit->setStyleSheet(inputStyle);
    auto* wAddBtn = new QPushButton("+", tabRules);
    wAddBtn->setFixedWidth(32);
    wAddBtn->setStyleSheet(btnAccent);
    auto* wDelBtn = new QPushButton("✕", tabRules);
    wDelBtn->setFixedWidth(32);
    wDelBtn->setStyleSheet(repDelBtn->styleSheet());
    wAddRow->addWidget(m_excWordEdit);
    wAddRow->addWidget(wAddBtn);
    wAddRow->addWidget(wDelBtn);
    wBox->addLayout(wAddRow);
    rGrid->addLayout(wBox, 0, 1);

    // Колонка 3: Приложения-исключения
    auto* aBox = new QVBoxLayout();
    auto* aLbl = new QLabel("🎮 Программы-исключения (.exe)", tabRules);
    aLbl->setStyleSheet("color: #B4A0FF; font-weight: 700; font-size: 12.5px;");
    aBox->addWidget(aLbl);
    m_excAppsList = new QListWidget(tabRules);
    m_excAppsList->setStyleSheet(listStyle);
    aBox->addWidget(m_excAppsList, 1);
    auto* aAddRow = new QHBoxLayout();
    m_excAppEdit = new QLineEdit(tabRules);
    m_excAppEdit->setPlaceholderText("Например: game.exe");
    m_excAppEdit->setStyleSheet(inputStyle);
    auto* aAddBtn = new QPushButton("+", tabRules);
    aAddBtn->setFixedWidth(32);
    aAddBtn->setStyleSheet(btnAccent);
    auto* aDelBtn = new QPushButton("✕", tabRules);
    aDelBtn->setFixedWidth(32);
    aDelBtn->setStyleSheet(repDelBtn->styleSheet());
    aAddRow->addWidget(m_excAppEdit);
    aAddRow->addWidget(aAddBtn);
    aAddRow->addWidget(aDelBtn);
    aBox->addLayout(aAddRow);
    rGrid->addLayout(aBox, 0, 2);

    tabs->addTab(tabRules, "📖 Автозамена и исключения");
    root->addWidget(tabs, 1);

    // ===== Подключения сигналов =====
    connect(m_heroAutoBtn, &QPushButton::clicked, this, [this]() {
        if (!m_engine) return;
        StereoSwitcherSettings s = m_engine->settings();
        s.enabled = m_heroAutoBtn->isChecked();
        m_engine->updateSettings(s);
        updateHeroButtons();
    });
    connect(m_heroSingleShiftBtn, &QPushButton::clicked, this, [this]() {
        if (!m_engine) return;
        StereoSwitcherSettings s = m_engine->settings();
        s.singleShiftSwitch = m_heroSingleShiftBtn->isChecked();
        m_engine->updateSettings(s);
        refreshFromEngine();
    });
    connect(m_heroAiBtn, &QPushButton::clicked, this, [this]() {
        if (!m_engine) return;
        StereoSwitcherSettings s = m_engine->settings();
        s.aiAssistEnabled = m_heroAiBtn->isChecked();
        m_engine->updateSettings(s);
        refreshFromEngine();
    });

    auto bindAutoSave = [this](Win11ToggleSwitch* c) {
        connect(c, &Win11ToggleSwitch::toggled, this, [this]() { if (!m_syncing) saveUiToEngine(); });
    };
    for (auto* c : {m_chkAutoSpace, m_chkDoubleShift, m_chkSingleShift, m_chkBothShifts, m_chkDoubleCtrlRu,
                    m_chkDoubleCaps, m_chkAutoTypos, m_chkAutoSpellWin, m_chkUndoSpellBksp, m_chkLearnBksp, m_chkPlaySound,
                    m_chkAiAssist, m_chkAiHotkey, m_chkSyncTalk, m_chkTranslatorBridge,
                    m_chkShowBadge, m_chkBadgePulse}) {
        bindAutoSave(c);
    }
    connect(m_soundPresetCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this]() { if (!m_syncing) saveUiToEngine(); });
    connect(m_spellHotkeyEdit, &QKeySequenceEdit::editingFinished, this, [this]() {
        if (!m_syncing) saveUiToEngine();
    });
    connect(m_badgePosCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this]() { if (!m_syncing) saveUiToEngine(); });
    connect(m_badgeVisCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this]() { if (!m_syncing) saveUiToEngine(); });
    connect(m_badgeSizeSlider, &QSlider::sliderReleased, this, [this]() { if (!m_syncing) saveUiToEngine(); });
    connect(m_badgeOpSlider, &QSlider::sliderReleased, this, [this]() { if (!m_syncing) saveUiToEngine(); });
    connect(m_badgeDelaySlider, &QSlider::sliderReleased, this, [this]() { if (!m_syncing) saveUiToEngine(); });

    connect(syncTalkBtn, &QPushButton::clicked, this, [this]() {
        if (!m_engine) return;
        m_engine->syncReplacementsFromStereoTalk();
        m_engine->pushReplacementsToStereoTalk();
        reloadRulesTables();
        QMessageBox::information(this, "StereoTalk", "Словарь автозамен синхронизирован со StereoTalk.");
    });

    connect(repAddBtn, &QPushButton::clicked, this, [this]() {
        if (!m_engine) return;
        const QString f = m_repFromEdit->text().trimmed();
        const QString t = m_repToEdit->text().trimmed();
        if (f.isEmpty() || t.isEmpty()) return;
        StereoSwitcherSettings s = m_engine->settings();
        s.customReplacements.append({f, t});
        m_engine->updateSettings(s);
        if (s.syncStereoTalkReplaces) m_engine->pushReplacementsToStereoTalk();
        m_repFromEdit->clear();
        m_repToEdit->clear();
        reloadRulesTables();
    });
    connect(repDelBtn, &QPushButton::clicked, this, [this]() {
        if (!m_engine) return;
        int row = m_replaceTable->currentRow();
        StereoSwitcherSettings s = m_engine->settings();
        if (row >= 0 && row < s.customReplacements.size()) {
            s.customReplacements.removeAt(row);
            m_engine->updateSettings(s);
            reloadRulesTables();
        }
    });

    connect(wAddBtn, &QPushButton::clicked, this, [this]() {
        if (!m_engine) return;
        const QString w = m_excWordEdit->text().trimmed().toLower();
        if (w.isEmpty()) return;
        StereoSwitcherSettings s = m_engine->settings();
        if (!s.userExceptions.contains(w, Qt::CaseInsensitive)) {
            s.userExceptions.append(w);
            m_engine->updateSettings(s);
            reloadRulesTables();
        }
        m_excWordEdit->clear();
    });
    connect(wDelBtn, &QPushButton::clicked, this, [this]() {
        if (!m_engine) return;
        int row = m_excWordsList->currentRow();
        StereoSwitcherSettings s = m_engine->settings();
        if (row >= 0 && row < s.userExceptions.size()) {
            s.userExceptions.removeAt(row);
            m_engine->updateSettings(s);
            reloadRulesTables();
        }
    });

    connect(aAddBtn, &QPushButton::clicked, this, [this]() {
        if (!m_engine) return;
        QString a = m_excAppEdit->text().trimmed().toLower();
        if (a.isEmpty()) return;
        if (!a.endsWith(".exe")) a += ".exe";
        StereoSwitcherSettings s = m_engine->settings();
        if (!s.excludedApps.contains(a, Qt::CaseInsensitive)) {
            s.excludedApps.append(a);
            m_engine->updateSettings(s);
            reloadRulesTables();
        }
        m_excAppEdit->clear();
    });
    connect(aDelBtn, &QPushButton::clicked, this, [this]() {
        if (!m_engine) return;
        int row = m_excAppsList->currentRow();
        StereoSwitcherSettings s = m_engine->settings();
        if (row >= 0 && row < s.excludedApps.size()) {
            s.excludedApps.removeAt(row);
            m_engine->updateSettings(s);
            reloadRulesTables();
        }
    });
}

void StereoSwitcherWidget::updateHeroButtons() {
    if (!m_engine) return;
    const auto s = m_engine->settings();
    m_heroAutoBtn->setChecked(s.enabled);
    m_heroAutoBtn->setStyleSheet(circleToggleStyle(s.enabled, "#24D37F", "rgba(36,211,127,0.18)"));

    m_heroSingleShiftBtn->setChecked(s.singleShiftSwitch);
    m_heroSingleShiftBtn->setStyleSheet(circleToggleStyle(s.singleShiftSwitch, "#38BDF8", "rgba(56,189,248,0.18)"));

    m_heroAiBtn->setChecked(s.aiAssistEnabled);
    m_heroAiBtn->setStyleSheet(circleToggleStyle(s.aiAssistEnabled, "#B4A0FF", "rgba(180,160,255,0.20)"));
}

void StereoSwitcherWidget::reloadRulesTables() {
    if (!m_engine) return;
    const auto s = m_engine->settings();
    m_replaceTable->setRowCount(s.customReplacements.size());
    for (int i = 0; i < s.customReplacements.size(); ++i) {
        m_replaceTable->setItem(i, 0, new QTableWidgetItem(s.customReplacements[i].first));
        m_replaceTable->setItem(i, 1, new QTableWidgetItem(s.customReplacements[i].second));
    }
    m_excWordsList->clear();
    m_excWordsList->addItems(s.userExceptions);
    m_excAppsList->clear();
    m_excAppsList->addItems(s.excludedApps);
}

void StereoSwitcherWidget::refreshFromEngine() {
    if (!m_engine) return;
    m_syncing = true;
    const auto s = m_engine->settings();

    updateHeroButtons();
    m_chkAutoSpace->setChecked(s.autoSwitchOnSpace);
    m_chkDoubleShift->setChecked(s.doubleShiftConvert);
    m_chkSingleShift->setChecked(s.singleShiftSwitch);
    m_chkBothShifts->setChecked(s.bothShiftsToggle);
    m_chkDoubleCtrlRu->setChecked(s.doubleCtrlTranslateRu);
    m_chkDoubleCaps->setChecked(s.fixDoubleCaps);
    m_chkAutoTypos->setChecked(s.autoCorrectTypos);
    m_chkAutoSpellWin->setChecked(s.autoFixSpellingOnSpace);
    m_chkUndoSpellBksp->setChecked(s.undoSpellingOnBackspace);
    m_chkLearnBksp->setChecked(s.learnExceptionsOnBackspace);
    m_chkPlaySound->setChecked(s.playSound);
    m_soundPresetCombo->setCurrentIndex(qBound(0, s.soundPreset, 3));

    m_chkAiAssist->setChecked(s.aiAssistEnabled);
    m_chkAiHotkey->setChecked(s.aiHotkeyEnabled);
    m_spellHotkeyEdit->setKeySequence(QKeySequence(s.spellHotkey.isEmpty() ? "Alt+Shift+F" : s.spellHotkey));
    m_chkSyncTalk->setChecked(s.syncStereoTalkReplaces);
    m_chkTranslatorBridge->setChecked(s.translatorBridgeEnabled);

    m_chkShowBadge->setChecked(s.showLayoutBadge);
    m_badgePosCombo->setCurrentIndex(qBound(0, s.badgePositionMode, 2));
    m_badgeVisCombo->setCurrentIndex(qBound(0, s.badgeVisibilityMode, 2));
    m_badgeSizeSlider->setValue(s.badgeSizePx);
    m_badgeSizeVal->setText(QString::number(s.badgeSizePx) + " px");
    m_badgeOpSlider->setValue(s.badgeOpacityPercent);
    m_badgeOpVal->setText(QString::number(s.badgeOpacityPercent) + "%");
    m_badgeDelaySlider->setValue(s.badgeHideDelayMs);
    m_badgeDelayVal->setText(QString::number(s.badgeHideDelayMs) + " мс");
    m_chkBadgePulse->setChecked(s.badgePulseAnimation);

    reloadRulesTables();
    m_syncing = false;
}

void StereoSwitcherWidget::saveUiToEngine() {
    if (!m_engine) return;
    m_syncing = true;
    StereoSwitcherSettings s = m_engine->settings();
    s.autoSwitchOnSpace = m_chkAutoSpace->isChecked();
    s.doubleShiftConvert = m_chkDoubleShift->isChecked();
    s.singleShiftSwitch = m_chkSingleShift->isChecked();
    s.bothShiftsToggle = m_chkBothShifts->isChecked();
    s.doubleCtrlTranslateRu = m_chkDoubleCtrlRu->isChecked();
    s.fixDoubleCaps = m_chkDoubleCaps->isChecked();
    s.autoCorrectTypos = m_chkAutoTypos->isChecked();
    s.autoFixSpellingOnSpace = m_chkAutoSpellWin->isChecked();
    s.undoSpellingOnBackspace = m_chkUndoSpellBksp->isChecked();
    s.learnExceptionsOnBackspace = m_chkLearnBksp->isChecked();
    s.playSound = m_chkPlaySound->isChecked();
    s.soundPreset = qBound(0, m_soundPresetCombo->currentIndex(), 3);

    s.aiAssistEnabled = m_chkAiAssist->isChecked();
    s.aiHotkeyEnabled = m_chkAiHotkey->isChecked();
    const QString seqStr = m_spellHotkeyEdit->keySequence().toString(QKeySequence::PortableText).trimmed();
    s.spellHotkey = seqStr.isEmpty() ? QStringLiteral("Alt+Shift+F") : seqStr;
    s.syncStereoTalkReplaces = m_chkSyncTalk->isChecked();
    s.translatorBridgeEnabled = m_chkTranslatorBridge->isChecked();

    s.showLayoutBadge = m_chkShowBadge->isChecked();
    s.badgePositionMode = m_badgePosCombo->currentData().toInt();
    s.badgeVisibilityMode = m_badgeVisCombo->currentData().toInt();
    s.badgeSizePx = m_badgeSizeSlider->value();
    s.badgeOpacityPercent = m_badgeOpSlider->value();
    s.badgeHideDelayMs = m_badgeDelaySlider->value();
    s.badgePulseAnimation = m_chkBadgePulse->isChecked();

    m_engine->updateSettings(s);
    updateHeroButtons();
    m_syncing = false;
}
