#include "StereoSwitcher.h"
#include "StereoTalkEngine.h"
#include "SelectionTranslator.h"
#include "AiAssistant.h"
#include "AppLogger.h"

#include <windows.h>
#include <mmsystem.h>
#include <QApplication>
#include <QCursor>
#include <QGuiApplication>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QIcon>
#include <QScreen>
#include <QSettings>
#include <QSet>
#include <QHash>
#include <QFileInfo>
#include <QDateTime>
#include <cmath>
#include <thread>

StereoSwitcherEngine* StereoSwitcherEngine::s_instance = nullptr;

namespace {

// Таблица прямого соответствия QWERTY (EN) <-> ЙЦУКЕН (RU)
const QString kEnLayout = QStringLiteral("`qwertyuiop[]asdfghjkl;'zxcvbnm,./~QWERTYUIOP{}ASDFGHJKL:\"ZXCVBNM<>?@#$^&");
const QString kRuLayout = QStringLiteral("ёйцукенгшщзхъфывапролджэячсмитьбю.ЁЙЦУКЕНГШЩЗХЪФЫВАПРОЛДЖЭЯЧСМИТЬБЮ,\"№;:?");

// Только буквенно-знаковые пары для конвертации слов (без искажения @#$^& в обычных словах)
const QString kEnWordMap = QStringLiteral("`qwertyuiop[]asdfghjkl;'zxcvbnm,.~QWERTYUIOP{}ASDFGHJKL:\"ZXCVBNM<>");
const QString kRuWordMap = QStringLiteral("ёйцукенгшщзхъфывапролджэячсмитьбюЁЙЦУКЕНГШЩЗХЪФЫВАПРОЛДЖЭЯЧСМИТЬБЮ");

QHash<QChar, QChar> buildMap(const QString& src, const QString& dst) {
    QHash<QChar, QChar> m;
    const int n = qMin(src.size(), dst.size());
    for (int i = 0; i < n; ++i) m.insert(src[i], dst[i]);
    return m;
}

const QHash<QChar, QChar>& enToRuMap() {
    static const QHash<QChar, QChar> m = buildMap(kEnWordMap, kRuWordMap);
    return m;
}

const QHash<QChar, QChar>& ruToEnMap() {
    static const QHash<QChar, QChar> m = buildMap(kRuWordMap, kEnWordMap);
    return m;
}

bool isRussianLetter(QChar ch) {
    ushort u = ch.unicode();
    return (u >= 0x0410 && u <= 0x044F) || u == 0x0401 || u == 0x0451;
}

bool isLatinLetter(QChar ch) {
    ushort u = ch.unicode();
    return (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z');
}

bool isEnglishVowel(QChar ch) {
    QChar l = ch.toLower();
    return l == 'a' || l == 'e' || l == 'i' || l == 'o' || l == 'u' || l == 'y';
}

bool isRussianVowel(QChar ch) {
    static const QString vowels = QStringLiteral("аеёиоуыэюяАЕЁИОУЫЭЮЯ");
    return vowels.contains(ch);
}

bool isRuPunctInEn(QChar ch) {
    return ch == '[' || ch == ']' || ch == '{' || ch == '}' ||
           ch == ';' || ch == ':' || ch == '\'' || ch == '"' ||
           ch == ',' || ch == '.' || ch == '<' || ch == '>' ||
           ch == '`' || ch == '~';
}

const QSet<QString>& protectedEnglishWords() {
    static const QSet<QString> s = {
        "the","and","for","are","but","not","you","all","can","her","was","one","our","out","day","get","has","him",
        "his","how","man","new","now","old","see","two","way","who","boy","did","its","let","put","say","she","too",
        "use","with","this","that","from","they","have","what","when","your","will","more","some","time","very","just",
        "know","take","into","year","good","come","make","like","look","only","over","such","also","back","well","even",
        "want","give","most","work","call","find","long","down","side","been","made","part","need","help","open","save",
        "file","edit","view","copy","paste","send","test","code","data","user","pass","root","admin","http","https",
        "www","com","org","net","exe","dll","ini","cfg","txt","log","pdf","png","jpg","gif","svg","mp3","mp4","wav",
        "zip","rar","7z","git","npm","pip","sql","ssh","tcp","udp","usb","cpu","gpu","ram","ssd","hdd","api","url",
        "xml","css","html","json","yaml","cpp","hpp","cmake","mingw","win","win11","app","pro","max","min","set",
        "run","add","del","fix","bug","dev","ops","mod","yes","no","ok","hi","hey","bye","lol","wtf","idk","btw",
        "fyi","imo","asap","todo","chat","talk","voice","hello","world","start","stop","play","pause","next","prev",
        "true","false","null","void","auto","const","class","struct","return","public","private","static","string",
        "vector","print","import","export","install","update","delete","search","filter","system","window","screen",
        "cursor","mouse","shift","ctrl","enter","space","escape","google","youtube","github","chrome","firefox",
        "telegram","discord","steam","windows","linux","python","stereo","tweaker","switcher","windhawk"
    };
    return s;
}

const QSet<QString>& commonWrongEnToRuWords() {
    static const QSet<QString> s = {
        "ghbdtn","gjrf","cgfcb,j","gjbcr","rfr","ltkf","xnj","rnj","ulf","rjulf","njkmrj","dctulf","ctqxfc",
        "pyf.","lj,hjt","enhj","dtxth","yfxbyfnm","ghjuhfvvf","yfcnjqrb","yfcnhtqrb","yfcnjqrf","yfcnjtr",
        "cgtibnm","gjvjom","gjvjib","ghjcnj","[jhjij","gkj[j","jnm","jnm","njxyj","rjytxyj","vj;yj","ytkmpz",
        "yflj","ye;yj","[jxe","[jntk","lfdfq","lfdfqnt","cvjnhb","ckei","ckeiq","gjyzk","gjyznyj","ujnjdj",
        "hf,jnftn","hf,jnf","ctujlyz","pfdnhf","dxthf","pltcm","nfv","nen","ljvf","ltym","yjxm","ujl","vtczw",
        "ytltkz","xfit","vtymit","ujhfplj","jnm","bkb","yt","yf","lf","nj","jy","gj","pf","bp","lj","jn","cj",
        "djn","dct","dcz","dcr","tcnm","tct","tott","e;t","vyt","nt,t","ct,t","vtyz","nt,z","yfc","dfc","b[",
        "nfr","nfr;t","nj;t","bkb","tkb","tckb","gjnjve","gjxtev","pfrhjq","jnrjq","jnrhm","crfxftn","crfxbnm",
        "exbnm","exbncz","gbcfnm","gbitn","xbnfnm","cvjnhtnm","lth;fnm","ltkfnm","cltkfq","cltkfnm","ghjdthbnm",
        "bcghfdbnm","bcghfdm","lj,fdbnm","lj,fdm","elfkbnm","elfkb","crjgbhjdfnm","dcnfdbnm","gthtdtcnb","gthtdjl"
    };
    return s;
}

const QSet<QString>& commonWrongRuToEnWords() {
    static const QSet<QString> s = {
        "руддщ","цщкдв","пщщпду","нщгегиу","сркщьу","цштвщцы","знерщт","пшеоги","пшенги","пшен","еудмпкфь",
        "вшысщкв","ыеуфь","ашкуащч","увпу","сщву","ашду","увше","мшуц","сщзн","зфыеу","ыфму","щзут","сдщуу",
        "ыефке","ыещз","здфн","зфгыу","туче","зкум","еуые","фвьшт","кщще","гыук","зфыы","оеез","оеезн","ццц",
        "сщь","щкп","туе","учу","вдд","ече","звф","зтп","озп","пша","ьз3","ьз4","цфм","яшз","кфк","пше",
        "тзь","зшз","ыйд","ыыр","есз","гвз","гыи","сзг","пзг","кфь","ыыв","рвв","фзш","гкд","оыщт","реьд",
        "сзы","сзз","ыекгсе","сдфыы","мщшв","егку","афдыу","тгдд","фгещ","сщтые","куегкт","згидшс","зкшмфеу",
        "нуы","тщ","щл","рш","инн","дщд","цеа","швл","иец","енш","шьщ","фыфз","ещвщ","срфе","ефдл","мщшсу",
        "ыеукущ","ецуфлук","ыцшесрук","цштврфцл","утпдшыр","кгыышфт","екфтыдфеу","ыуфкср","гзвфеу","штыефдд"
    };
    return s;
}

void sendCtrlKey(WORD vk) {
    INPUT inputs[4]{};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = VK_CONTROL;
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = vk;
    inputs[2].type = INPUT_KEYBOARD;
    inputs[2].ki.wVk = vk;
    inputs[2].ki.dwFlags = KEYEVENTF_KEYUP;
    inputs[3].type = INPUT_KEYBOARD;
    inputs[3].ki.wVk = VK_CONTROL;
    inputs[3].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(4, inputs, sizeof(INPUT));
}

void sendBackspaces(int count) {
    if (count <= 0) return;
    QVector<INPUT> in;
    in.reserve(count * 2);
    for (int i = 0; i < count; ++i) {
        INPUT down{}, up{};
        down.type = INPUT_KEYBOARD;
        down.ki.wVk = VK_BACK;
        up.type = INPUT_KEYBOARD;
        up.ki.wVk = VK_BACK;
        up.ki.dwFlags = KEYEVENTF_KEYUP;
        in.push_back(down);
        in.push_back(up);
    }
    SendInput(static_cast<UINT>(in.size()), in.data(), sizeof(INPUT));
}

void sendUnicodeText(const QString& text) {
    if (text.isEmpty()) return;
    std::wstring w = text.toStdWString();
    QVector<INPUT> in;
    in.reserve(static_cast<int>(w.size()) * 2);
    for (wchar_t ch : w) {
        if (ch == L'\r') continue;
        if (ch == L'\n') {
            INPUT d{}, u{};
            d.type = INPUT_KEYBOARD; d.ki.wVk = VK_RETURN;
            u.type = INPUT_KEYBOARD; u.ki.wVk = VK_RETURN; u.ki.dwFlags = KEYEVENTF_KEYUP;
            in.push_back(d); in.push_back(u);
            continue;
        }
        INPUT down{}, up{};
        down.type = INPUT_KEYBOARD;
        down.ki.wScan = static_cast<WORD>(ch);
        down.ki.dwFlags = KEYEVENTF_UNICODE;
        up.type = INPUT_KEYBOARD;
        up.ki.wScan = static_cast<WORD>(ch);
        up.ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
        in.push_back(down);
        in.push_back(up);
    }
    if (!in.isEmpty()) {
        SendInput(static_cast<UINT>(in.size()), in.data(), sizeof(INPUT));
    }
}

bool readClipUnicode(QString& out) {
    out.clear();
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return false;
    for (int i = 0; i < 4; ++i) {
        if (OpenClipboard(nullptr)) {
            HANDLE h = GetClipboardData(CF_UNICODETEXT);
            bool ok = false;
            if (h) {
                if (const wchar_t* s = static_cast<const wchar_t*>(GlobalLock(h))) {
                    out = QString::fromWCharArray(s);
                    GlobalUnlock(h);
                    ok = true;
                }
            }
            CloseClipboard();
            return ok;
        }
        Sleep(10);
    }
    return false;
}

void writeClipUnicode(const QString& text) {
    for (int i = 0; i < 4; ++i) {
        if (OpenClipboard(nullptr)) {
            EmptyClipboard();
            std::wstring w = text.toStdWString();
            size_t bytes = (w.size() + 1) * sizeof(wchar_t);
            if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
                if (void* dst = GlobalLock(h)) {
                    memcpy(dst, w.c_str(), bytes);
                    GlobalUnlock(h);
                    SetClipboardData(CF_UNICODETEXT, h);
                } else {
                    GlobalFree(h);
                }
            }
            CloseClipboard();
            return;
        }
        Sleep(10);
    }
}

QString hklToIsoCode(HKL hkl) {
    if (!hkl) return QStringLiteral("EN");
    LANGID langId = LOWORD(reinterpret_cast<uintptr_t>(hkl));
    wchar_t buf[16]{};
    if (GetLocaleInfoW(MAKELCID(langId, SORT_DEFAULT), LOCALE_SISO639LANGNAME, buf, 15) > 0) {
        return QString::fromWCharArray(buf).toUpper();
    }
    if ((langId & 0x3FF) == LANG_RUSSIAN) return QStringLiteral("RU");
    return QStringLiteral("EN");
}

HKL findInstalledHklByLang(const QString& codeUpper) {
    HKL list[16]{};
    int count = GetKeyboardLayoutList(16, list);
    for (int i = 0; i < count; ++i) {
        if (hklToIsoCode(list[i]) == codeUpper) return list[i];
    }
    return nullptr;
}

HKL getFocusedKeyboardLayout(HWND* focusOut = nullptr) {
    HWND fg = GetForegroundWindow();
    if (focusOut) *focusOut = fg;
    if (!fg) return GetKeyboardLayout(0);
    DWORD fgTid = GetWindowThreadProcessId(fg, nullptr);
    GUITHREADINFO gti{};
    gti.cbSize = sizeof(gti);
    HWND target = fg;
    if (fgTid && GetGUIThreadInfo(fgTid, &gti) && gti.hwndFocus) {
        target = gti.hwndFocus;
    }
    if (focusOut) *focusOut = target;
    DWORD focusTid = target ? GetWindowThreadProcessId(target, nullptr) : fgTid;
    HKL hkl = GetKeyboardLayout(focusTid);
    if (!hkl) hkl = GetKeyboardLayout(fgTid);
    return hkl;
}

void requestLayoutSwitch(HWND fg, const QString& targetLangCode = QString()) {
    if (!fg) fg = GetForegroundWindow();
    if (!fg) return;
    HWND focusWnd = fg;
    HKL cur = getFocusedKeyboardLayout(&focusWnd);

    auto postToTargets = [&](WPARAM wp, LPARAM lp) {
        if (focusWnd && focusWnd != fg) {
            PostMessageW(focusWnd, WM_INPUTLANGCHANGEREQUEST, wp, lp);
        }
        PostMessageW(fg, WM_INPUTLANGCHANGEREQUEST, wp, lp);
    };

    if (!targetLangCode.isEmpty()) {
        HKL hkl = findInstalledHklByLang(targetLangCode.toUpper());
        if (hkl) {
            postToTargets(0, reinterpret_cast<LPARAM>(hkl));
            return;
        }
    }
    HKL list[16]{};
    int count = GetKeyboardLayoutList(16, list);
    if (count >= 2) {
        int curIdx = -1;
        for (int i = 0; i < count; ++i) {
            if (list[i] == cur) { curIdx = i; break; }
        }
        HKL nextHkl = list[(curIdx + 1) % count];
        postToTargets(0, reinterpret_cast<LPARAM>(nextHkl));
    } else {
        postToTargets(INPUTLANGCHANGE_FORWARD, 0);
    }
}

bool isCursorIBeamNow() {
    CURSORINFO ci{};
    ci.cbSize = sizeof(ci);
    if (!GetCursorInfo(&ci) || !(ci.flags & CURSOR_SHOWING)) return false;
    static const HCURSOR kIBeam = LoadCursorW(nullptr, IDC_IBEAM);
    return ci.hCursor == kIBeam;
}

} // namespace

// ============================================================
// LayoutCursorBadgeWidget — круглый анимированный бейдж раскладки
// ============================================================
LayoutCursorBadgeWidget::LayoutCursorBadgeWidget(QWidget* parent)
    : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
                      Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus) {
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_TransparentForMouseEvents);

    const int canvas = 64;
    setFixedSize(canvas, canvas);

    m_opacityAnim = new QPropertyAnimation(this, "visualOpacity", this);
    m_opacityAnim->setDuration(180);
    m_opacityAnim->setEasingCurve(QEasingCurve::OutCubic);

    m_flashAnim = new QPropertyAnimation(this, "flashProgress", this);
    m_flashAnim->setDuration(420);
    m_flashAnim->setEasingCurve(QEasingCurve::OutCubic);

    m_autoHideTimer = new QTimer(this);
    m_autoHideTimer->setSingleShot(true);
    connect(m_autoHideTimer, &QTimer::timeout, this, &LayoutCursorBadgeWidget::fadeOutAndHide);

    m_animTimer = new QTimer(this);
    m_animTimer->setInterval(16); // ~60 FPS
    connect(m_animTimer, &QTimer::timeout, this, [this]() {
        if (!isVisible()) { m_animTimer->stop(); return; }
        if (m_settings.badgePulseAnimation) {
            m_orbitPhase += 0.085;
            if (m_orbitPhase > 6283.0) m_orbitPhase = 0.0;
        }
        if (m_hasPos) {
            QPointF diff = m_targetPos - m_curPos;
            if (std::abs(diff.x()) > 0.6 || std::abs(diff.y()) > 0.6) {
                m_curPos += diff * 0.28;
                move(qRound(m_curPos.x()), qRound(m_curPos.y()));
            }
        }
        update();
    });
}

void LayoutCursorBadgeWidget::applySettings(const StereoSwitcherSettings& s) {
    m_settings = s;
    const int canvas = qBound(48, s.badgeSizePx + 26, 76);
    setFixedSize(canvas, canvas);
    m_autoHideTimer->setInterval(qBound(600, s.badgeHideDelayMs, 6000));
    if (!s.showLayoutBadge && isVisible()) {
        hide();
        m_animTimer->stop();
    }
    update();
}

void LayoutCursorBadgeWidget::setVisualOpacity(qreal v) {
    m_visualOpacity = qBound(0.0, v, 1.0);
    update();
}

void LayoutCursorBadgeWidget::setFlashProgress(qreal v) {
    m_flashProgress = qBound(0.0, v, 1.0);
    update();
}

QPoint LayoutCursorBadgeWidget::computeClampedPos(const QPoint& anchor) const {
    QScreen* scr = QGuiApplication::screenAt(anchor);
    if (!scr) scr = QGuiApplication::primaryScreen();
    QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);

    // Смещаем аккуратно правее и чуть ниже каретки / курсора, чтобы не перекрывать текст
    QPoint p(anchor.x() + 14 - width() / 2 + m_settings.badgeSizePx / 2,
             anchor.y() + 10 - height() / 2 + m_settings.badgeSizePx / 2);
    if (p.x() + width() > avail.right() - 4) p.setX(anchor.x() - width() - 6);
    if (p.y() + height() > avail.bottom() - 4) p.setY(anchor.y() - height() - 6);
    if (p.x() < avail.left() + 4) p.setX(avail.left() + 4);
    if (p.y() < avail.top() + 4) p.setY(avail.top() + 4);
    return p;
}

void LayoutCursorBadgeWidget::enforceOverlayFlags() {
    HWND hwnd = reinterpret_cast<HWND>(winId());
    if (!hwnd) return;
    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    ex |= WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_TOOLWINDOW;
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void LayoutCursorBadgeWidget::showLayout(const QString& langCode, const QPoint& anchorGlobalPos,
                                         bool triggerFlash, const QString& overrideTag, const QColor& overrideColor) {
    if (!m_settings.showLayoutBadge) return;
    m_langCode = langCode.isEmpty() ? QStringLiteral("EN") : langCode.toUpper().left(2);
    m_overrideTag = overrideTag;
    m_overrideColor = overrideColor;

    const QPoint target = computeClampedPos(anchorGlobalPos);
    m_targetPos = target;
    if (!isVisible() || !m_hasPos) {
        m_curPos = target;
        m_hasPos = true;
        move(target);
    }

    disconnect(m_opacityAnim, &QPropertyAnimation::finished, this, nullptr);
    m_opacityAnim->stop();
    if (!isVisible()) {
        m_visualOpacity = 0.05;
        show();
        enforceOverlayFlags();
        m_opacityAnim->setDuration(170);
        m_opacityAnim->setStartValue(0.05);
        m_opacityAnim->setEndValue(1.0);
        m_opacityAnim->start();
    } else {
        m_visualOpacity = 1.0;
        enforceOverlayFlags();
    }

    if (triggerFlash && m_settings.badgePulseAnimation) {
        m_flashAnim->stop();
        m_flashAnim->setStartValue(1.0);
        m_flashAnim->setEndValue(0.0);
        m_flashAnim->start();
    }

    if (!m_animTimer->isActive()) m_animTimer->start();

    if (m_settings.badgeVisibilityMode == 1) {
        m_autoHideTimer->start(qBound(600, m_settings.badgeHideDelayMs, 6000));
    } else {
        m_autoHideTimer->stop();
    }
    update();
}

void LayoutCursorBadgeWidget::moveTargetTo(const QPoint& anchorGlobalPos) {
    if (!isVisible()) return;
    m_targetPos = computeClampedPos(anchorGlobalPos);
    if (!m_hasPos) {
        m_curPos = m_targetPos;
        m_hasPos = true;
        move(m_targetPos.toPoint());
    }
}

void LayoutCursorBadgeWidget::fadeOutAndHide() {
    m_autoHideTimer->stop();
    if (!isVisible()) return;
    disconnect(m_opacityAnim, &QPropertyAnimation::finished, this, nullptr);
    m_opacityAnim->stop();
    connect(m_opacityAnim, &QPropertyAnimation::finished, this, [this]() {
        if (m_visualOpacity <= 0.05) {
            hide();
            m_animTimer->stop();
            m_overrideTag.clear();
            m_overrideColor = QColor();
        }
    });
    m_opacityAnim->setDuration(180);
    m_opacityAnim->setStartValue(m_visualOpacity);
    m_opacityAnim->setEndValue(0.0);
    m_opacityAnim->start();
}

void LayoutCursorBadgeWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);

    const qreal cfgAlpha = qBound(0.45, m_settings.badgeOpacityPercent / 100.0, 1.0);
    p.setOpacity(m_visualOpacity * cfgAlpha);

    const QPointF c(width() * 0.5, height() * 0.5);
    const qreal breath = m_settings.badgePulseAnimation ? (0.5 + 0.5 * std::sin(m_orbitPhase)) : 0.5;
    const qreal baseR = qBound(12.0, m_settings.badgeSizePx * 0.5, 24.0);
    const qreal popScale = (0.76 + 0.24 * m_visualOpacity) * (1.0 + 0.08 * m_flashProgress + 0.025 * breath);
    const qreal R = baseR * popScale;

    QColor accent = (m_langCode == "RU") ? QColor("#38BDF8") : QColor("#F59E0B");
    QColor coreDark = (m_langCode == "RU") ? QColor(14, 34, 62, 244) : QColor(54, 28, 12, 244);
    QColor coreMid = (m_langCode == "RU") ? QColor(24, 66, 118, 244) : QColor(102, 52, 18, 244);
    if (m_overrideColor.isValid()) {
        accent = m_overrideColor;
        coreDark = m_overrideColor.darker(320);
        coreDark.setAlpha(244);
        coreMid = m_overrideColor.darker(190);
        coreMid.setAlpha(244);
    }

    // Волна-кольцо (ripple) при смене раскладки или автоисправлении
    if (m_flashProgress > 0.02 && m_settings.badgePulseAnimation) {
        const qreal rippleR = R + (1.0 - m_flashProgress) * 12.0;
        QColor rc = accent;
        rc.setAlpha(static_cast<int>(180 * m_flashProgress));
        p.setPen(QPen(rc, 2.2));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(c, rippleR, rippleR);
    }

    // Мягкий неоновый ореол
    QRadialGradient halo(c, R + 7.0);
    QColor hc = accent;
    hc.setAlpha(static_cast<int>(40 + 50 * breath + 70 * m_flashProgress));
    halo.setColorAt(0.55, hc);
    halo.setColorAt(1.0, QColor(accent.red(), accent.green(), accent.blue(), 0));
    p.setPen(Qt::NoPen);
    p.setBrush(halo);
    p.drawEllipse(c, R + 7.0, R + 7.0);

    // Стеклянный круг
    QRadialGradient bg(c + QPointF(-R * 0.25, -R * 0.28), R * 1.45);
    bg.setColorAt(0.0, coreMid);
    bg.setColorAt(0.7, coreDark);
    bg.setColorAt(1.0, QColor(10, 14, 24, 248));
    p.setBrush(bg);
    QColor ring = accent;
    ring.setAlpha(static_cast<int>(185 + 65 * breath));
    p.setPen(QPen(ring, 1.6));
    const QRectF circle(c.x() - R, c.y() - R, R * 2.0, R * 2.0);
    p.drawEllipse(circle);

    // Бегущая световая дуга по периметру
    if (m_settings.badgePulseAnimation) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(accent.lighter(135), 2.0, Qt::SolidLine, Qt::RoundCap));
        const int arcStart = -static_cast<int>(m_orbitPhase * 55.0) * 16;
        p.drawArc(circle.adjusted(-1.0, -1.0, 1.0, 1.0), arcStart, 85 * 16);
    }

    // Текст раскладки / иконка действия
    const QString label = m_overrideTag.isEmpty() ? m_langCode : m_overrideTag;
    p.setPen(QColor("#F8FAFC"));
    QFont f("Segoe UI", 10, QFont::Bold);
    f.setPixelSize(qBound(10, static_cast<int>(R * 0.80), 17));
    p.setFont(f);
    p.drawText(circle.adjusted(0, -0.5, 0, 0), Qt::AlignCenter, label);
}

// ============================================================
// StereoSwitcherEngine — настройки и алгоритмы
// ============================================================
QStringList StereoSwitcherEngine::defaultExcludedApps() {
    return {
        "keepass.exe", "keepassxc.exe", "1password.exe", "bitwarden.exe",
        "cmd.exe", "powershell.exe", "pwsh.exe", "windowsterminal.exe",
        "code.exe", "devenv.exe", "clion64.exe", "idea64.exe", "pycharm64.exe",
        "cs2.exe", "dota2.exe", "valorant.exe", "gta5.exe", "cyberpunk2077.exe"
    };
}

QVector<QPair<QString, QString>> StereoSwitcherEngine::defaultReplacements() {
    return {
        {"прив", "привет"},
        {"спс", "спасибо"},
        {"пож", "пожалуйста"},
        {"тчк", "."},
        {"зпт", ","}
    };
}

StereoSwitcherSettings StereoSwitcherEngine::loadSettings() {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.beginGroup("StereoSwitcher");
    StereoSwitcherSettings s;
    s.enabled = st.value("Enabled", true).toBool();
    s.singleShiftSwitch = st.value("SingleShiftSwitch", false).toBool();
    s.doubleShiftConvert = st.value("DoubleShiftConvert", true).toBool();
    s.bothShiftsToggle = st.value("BothShiftsToggle", true).toBool();
    s.autoSwitchOnSpace = st.value("AutoSwitchOnSpace", true).toBool();
    s.fixDoubleCaps = st.value("FixDoubleCaps", true).toBool();
    s.autoCorrectTypos = st.value("AutoCorrectTypos", true).toBool();
    s.learnExceptionsOnBackspace = st.value("LearnExceptionsOnBackspace", true).toBool();
    s.playSound = st.value("PlaySound", true).toBool();

    s.aiAssistEnabled = st.value("AiAssistEnabled", true).toBool();
    s.aiHotkeyEnabled = st.value("AiHotkeyEnabled", true).toBool();
    s.syncStereoTalkReplaces = st.value("SyncStereoTalkReplaces", true).toBool();
    s.translatorBridgeEnabled = st.value("TranslatorBridgeEnabled", true).toBool();

    s.showLayoutBadge = st.value("ShowLayoutBadge", true).toBool();
    s.badgePositionMode = qBound(0, st.value("BadgePositionMode", 2).toInt(), 2);
    s.badgeVisibilityMode = qBound(0, st.value("BadgeVisibilityMode", 1).toInt(), 2);
    s.badgeSizePx = qBound(24, st.value("BadgeSizePx", 32).toInt(), 48);
    s.badgeOpacityPercent = qBound(45, st.value("BadgeOpacityPercent", 90).toInt(), 100);
    s.badgeHideDelayMs = qBound(600, st.value("BadgeHideDelayMs", 1900).toInt(), 6000);
    s.badgePulseAnimation = st.value("BadgePulseAnimation", true).toBool();

    if (st.contains("ExcludedApps")) {
        s.excludedApps = st.value("ExcludedApps").toStringList();
    } else {
        s.excludedApps = defaultExcludedApps();
    }
    s.userExceptions = st.value("UserExceptions").toStringList();

    if (st.contains("CustomReplacementsFrom")) {
        const QStringList fromL = st.value("CustomReplacementsFrom").toStringList();
        const QStringList toL = st.value("CustomReplacementsTo").toStringList();
        const int n = qMin(fromL.size(), toL.size());
        for (int i = 0; i < n; ++i) {
            if (!fromL[i].trimmed().isEmpty()) {
                s.customReplacements.append({fromL[i], toL[i]});
            }
        }
    } else {
        s.customReplacements = defaultReplacements();
    }
    st.endGroup();
    return s;
}

void StereoSwitcherEngine::saveSettings(const StereoSwitcherSettings& s) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.beginGroup("StereoSwitcher");
    st.setValue("Enabled", s.enabled);
    st.setValue("SingleShiftSwitch", s.singleShiftSwitch);
    st.setValue("DoubleShiftConvert", s.doubleShiftConvert);
    st.setValue("BothShiftsToggle", s.bothShiftsToggle);
    st.setValue("AutoSwitchOnSpace", s.autoSwitchOnSpace);
    st.setValue("FixDoubleCaps", s.fixDoubleCaps);
    st.setValue("AutoCorrectTypos", s.autoCorrectTypos);
    st.setValue("LearnExceptionsOnBackspace", s.learnExceptionsOnBackspace);
    st.setValue("PlaySound", s.playSound);

    st.setValue("AiAssistEnabled", s.aiAssistEnabled);
    st.setValue("AiHotkeyEnabled", s.aiHotkeyEnabled);
    st.setValue("SyncStereoTalkReplaces", s.syncStereoTalkReplaces);
    st.setValue("TranslatorBridgeEnabled", s.translatorBridgeEnabled);

    st.setValue("ShowLayoutBadge", s.showLayoutBadge);
    st.setValue("BadgePositionMode", s.badgePositionMode);
    st.setValue("BadgeVisibilityMode", s.badgeVisibilityMode);
    st.setValue("BadgeSizePx", s.badgeSizePx);
    st.setValue("BadgeOpacityPercent", s.badgeOpacityPercent);
    st.setValue("BadgeHideDelayMs", s.badgeHideDelayMs);
    st.setValue("BadgePulseAnimation", s.badgePulseAnimation);

    st.setValue("ExcludedApps", s.excludedApps);
    st.setValue("UserExceptions", s.userExceptions);

    QStringList fromL, toL;
    for (const auto& pair : s.customReplacements) {
        fromL << pair.first;
        toL << pair.second;
    }
    st.setValue("CustomReplacementsFrom", fromL);
    st.setValue("CustomReplacementsTo", toL);
    st.endGroup();
}

QString StereoSwitcherEngine::convertEnToRu(const QString& text) {
    const auto& m = enToRuMap();
    QString out;
    out.reserve(text.size());
    for (QChar ch : text) {
        auto it = m.constFind(ch);
        out.append(it != m.constEnd() ? it.value() : ch);
    }
    return out;
}

QString StereoSwitcherEngine::convertRuToEn(const QString& text) {
    const auto& m = ruToEnMap();
    QString out;
    out.reserve(text.size());
    for (QChar ch : text) {
        auto it = m.constFind(ch);
        out.append(it != m.constEnd() ? it.value() : ch);
    }
    return out;
}

QString StereoSwitcherEngine::convertLayoutSmart(const QString& text) {
    int ru = 0, en = 0;
    for (QChar ch : text) {
        if (isRussianLetter(ch)) ++ru;
        else if (isLatinLetter(ch)) ++en;
    }
    if (ru > en) return convertRuToEn(text);
    if (en > 0) return convertEnToRu(text);
    // Если только знаки вроде [];',. — переводим в RU
    return convertEnToRu(text);
}

bool StereoSwitcherEngine::looksLikeWrongEnToRu(const QString& word, bool livePrefix) {
    const QString w = word.trimmed();
    const int minLen = livePrefix ? 3 : 2;
    if (w.size() < minLen || w.size() > 36) return false;
    const QString lower = w.toLower();
    if (protectedEnglishWords().contains(lower)) return false;
    if (!livePrefix && commonWrongEnToRuWords().contains(lower)) return true;
    if (livePrefix && w.size() >= 4 && commonWrongEnToRuWords().contains(lower)) return true;

    // Не трогаем URL, email, пути, числа и смешанные слова с цифрами
    if (w.contains("://") || w.contains('@') || w.contains('/') || w.contains('\\')) return false;
    int digits = 0, latin = 0, ru = 0, ruPunctInside = 0;
    for (int i = 0; i < w.size(); ++i) {
        QChar ch = w[i];
        if (ch.isDigit()) ++digits;
        else if (isLatinLetter(ch)) ++latin;
        else if (isRussianLetter(ch)) ++ru;
        else if (isRuPunctInEn(ch)) {
            if (i < w.size() - 1 || ch == '[' || ch == ']' || ch == ';' || ch == '\'') {
                ++ruPunctInside;
            }
        }
    }
    if (digits > 0 || ru > 0) return false;
    if (latin == 0 && ruPunctInside == 0) return false;

    const QString candRu = convertEnToRu(w);
    int ruVowels = 0, enVowels = 0;
    for (QChar ch : candRu) if (isRussianVowel(ch)) ++ruVowels;
    for (QChar ch : w) if (isEnglishVowel(ch)) ++enVowels;

    // Знаки [] ; ' внутри слова + наличие русских гласных в кандидате — почти 100% RU в EN раскладке
    if (ruPunctInside > 0 && (latin + ruPunctInside) >= 3 && ruVowels > 0) {
        return true;
    }

    if (w.size() < 3) return false;

    // Нет английских гласных (a,e,i,o,u,y), но после конвертации в RU гласные есть
    // В livePrefix требуем >= 4 букв (чтобы не ломать короткие EN-префиксы типа "str", "chr", "sch"),
    // либо точное совпадение с невозможной триграммой ниже
    if (enVowels == 0 && ruVowels > 0 && latin >= (livePrefix ? 4 : 3)) {
        return true;
    }

    // Невозможные в английском 3-буквенные сочетания, но частые в русском на QWERTY
    static const QStringList impossibleEnTrigrams = {
        "ghb","ghj","ghf","ght","rfr","ltk","gjb","cgf","xnj","rnj","ulf","rju","njk","ctq",
        "dtx","enh","yfx","gjv","[jh","gkj","rjz","vj;","ytk","yfl","ye;","[jx","lfd","cvj",
        "cke","gjy","ujn","hf,","ctu","pfd","dxt","plt","crf","gbc","xbn","lth","clt","bcg",
        "lj,","elf","gtht","nfr","nj;","djn","dct","dcz","tcn","pyf","crj","ckj","cnj","cnh",
        "zcy","k.,","vyt","nt,","ct,","yfc","dfc","pfr","jnr","gjx","gjnj","vbh","pfv","gjr"
    };
    for (const QString& tri : impossibleEnTrigrams) {
        if (lower.contains(tri) && ruVowels > 0) return true;
    }

    return false;
}

bool StereoSwitcherEngine::looksLikeWrongRuToEn(const QString& word, bool livePrefix) {
    const QString w = word.trimmed();
    if (w.size() < 3 || w.size() > 36) return false;
    const QString lower = w.toLower();
    if (!livePrefix && commonWrongRuToEnWords().contains(lower)) return true;
    if (livePrefix && w.size() >= 4 && commonWrongRuToEnWords().contains(lower)) return true;

    int ru = 0, other = 0;
    for (QChar ch : w) {
        if (isRussianLetter(ch)) ++ru;
        else ++other;
    }
    if (other > 0 || ru < 3) return false;

    const QString candEn = convertRuToEn(w);
    int ruVowels = 0, enVowels = 0;
    for (QChar ch : w) if (isRussianVowel(ch)) ++ruVowels;
    for (QChar ch : candEn) if (isEnglishVowel(ch)) ++enVowels;

    if (!livePrefix && protectedEnglishWords().contains(candEn.toLower())) return true;
    if (livePrefix && w.size() >= 4 && protectedEnglishWords().contains(candEn.toLower())) return true;

    // Если в "русском" слове нет русских гласных, но в EN-кандидате есть гласные
    if (ruVowels == 0 && enVowels > 0 && ru >= (livePrefix ? 4 : 3)) return true;

    // Невозможные в русском сочетания (на лету с 3–4 символов)
    static const QStringList impossibleRuTrigrams = {
        "рудд","цщк","пщщ","нщг","срк","цшт","знер","пше","вшы","ыеу","ашк","увп","сщв",
        "ашд","увш","мшу","сщз","зфы","ыфм","щзу","ыеф","ыещ","здф","еуы","фвь","гыу","оее"
    };
    for (const QString& tri : impossibleRuTrigrams) {
        if (lower.contains(tri) && enVowels > 0) return true;
    }

    // Невозможные начала русских слов
    if (lower.startsWith(QStringLiteral("ъ")) || lower.startsWith(QStringLiteral("ь")) ||
        lower.startsWith(QStringLiteral("ы")) || lower.contains(QStringLiteral("щщ")) ||
        lower.contains(QStringLiteral("цщ")) || lower.contains(QStringLiteral("знер"))) {
        if (enVowels > 0) return true;
    }

    return false;
}

QString StereoSwitcherEngine::fixDoubleCapitalWord(const QString& word) {
    if (word.size() < 3) return word;
    if (word[0].isUpper() && word[1].isUpper() && word[2].isLower()) {
        // Проверяем, что дальше все строчные (например "ПРивет" -> "Привет", но не "WinRT")
        bool restLower = true;
        for (int i = 2; i < word.size(); ++i) {
            if (word[i].isLetter() && !word[i].isLower()) { restLower = false; break; }
        }
        if (restLower) {
            QString fixed = word;
            fixed[1] = fixed[1].toLower();
            return fixed;
        }
    }
    return word;
}

QString StereoSwitcherEngine::currentForegroundLayoutCode() {
    return hklToIsoCode(getFocusedKeyboardLayout());
}

QIcon StereoSwitcherEngine::createCrispTrayIcon(const QString& langCode, bool enabled) {
    const QString code = langCode.isEmpty() ? QStringLiteral("EN") : langCode.toUpper().left(2);
    const bool isRu = (code == "RU");
    QPixmap pm(256, 256);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);

    const QRectF r(14, 14, 228, 228);
    QColor accent = !enabled ? QColor("#64748B") : (isRu ? QColor("#38BDF8") : QColor("#F59E0B"));
    QColor bgTop  = !enabled ? QColor("#1E293B") : (isRu ? QColor("#0E4A7B") : QColor("#8A3D0E"));
    QColor bgBot  = !enabled ? QColor("#0F172A") : (isRu ? QColor("#0A1D36") : QColor("#2D1408"));

    QLinearGradient bg(r.topLeft(), r.bottomRight());
    bg.setColorAt(0.0, bgTop);
    bg.setColorAt(1.0, bgBot);
    p.setBrush(bg);
    p.setPen(QPen(accent, 16.0));
    p.drawEllipse(r);

    // Акцентная зелёная точка внизу, если автопереключение включено
    if (enabled) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#24D37F"));
        p.drawEllipse(QPointF(128, 212), 14, 14);
    }

    p.setPen(enabled ? QColor("#FFFFFF") : QColor("#94A3B8"));
    QFont f("Segoe UI", 96, QFont::Black);
    f.setPixelSize(112);
    p.setFont(f);
    p.drawText(r.adjusted(0, -10, 0, -10), Qt::AlignCenter, code);
    p.end();
    return QIcon(pm);
}

bool StereoSwitcherEngine::queryCaretOrCursorAnchor(int positionMode, QPoint& outPos, bool* usedCaretOut) {
    if (usedCaretOut) *usedCaretOut = false;

    auto tryCaret = [&](QPoint& ptOut) -> bool {
        HWND fg = GetForegroundWindow();
        if (!fg) return false;
        DWORD tid = GetWindowThreadProcessId(fg, nullptr);
        GUITHREADINFO gti{};
        gti.cbSize = sizeof(gti);
        if (!GetGUIThreadInfo(tid, &gti) || !gti.hwndCaret) return false;
        if (gti.rcCaret.left == 0 && gti.rcCaret.top == 0 &&
            gti.rcCaret.right == 0 && gti.rcCaret.bottom == 0) {
            return false;
        }
        POINT pt{gti.rcCaret.right, gti.rcCaret.bottom};
        if (!ClientToScreen(gti.hwndCaret, &pt)) return false;
        // Переводим физические координаты Win32 в логические Qt (для DPI 125%/150%)
        qreal dpr = 1.0;
        if (QScreen* scr = QGuiApplication::screenAt(QPoint(pt.x, pt.y))) {
            dpr = scr->devicePixelRatio();
        } else if (QScreen* scr = QGuiApplication::primaryScreen()) {
            dpr = scr->devicePixelRatio();
        }
        if (dpr <= 0.1) dpr = 1.0;
        ptOut = QPoint(qRound(pt.x / dpr), qRound(pt.y / dpr));
        return true;
    };

    if (positionMode == 0) {
        outPos = QCursor::pos();
        return true;
    }
    if (positionMode == 1) {
        if (tryCaret(outPos)) {
            if (usedCaretOut) *usedCaretOut = true;
            return true;
        }
        outPos = QCursor::pos();
        return false;
    }
    // positionMode == 2 (Умный режим: каретка если есть, иначе курсор)
    if (tryCaret(outPos)) {
        if (usedCaretOut) *usedCaretOut = true;
        return true;
    }
    outPos = QCursor::pos();
    return true;
}

// ============================================================
// StereoSwitcherEngine — жизненный цикл и хук клавиатуры
// ============================================================
StereoSwitcherEngine::StereoSwitcherEngine(QObject* parent) : QObject(parent) {
    s_instance = this;
    m_settings = loadSettings();
    m_badge = new LayoutCursorBadgeWidget();
    m_badge->applySettings(m_settings);

    m_lastLayoutCode = currentForegroundLayoutCode();
    m_lastMousePos = QCursor::pos();
    m_lastConvertClock.start();
    m_lastTypingClock.start();

    m_pollTimer = new QTimer(this);
    m_pollTimer->setInterval(85);
    connect(m_pollTimer, &QTimer::timeout, this, &StereoSwitcherEngine::pollLayoutAndBadge);
    m_pollTimer->start();

    installOrRemoveHook();
}

StereoSwitcherEngine::~StereoSwitcherEngine() {
    if (m_pollTimer) m_pollTimer->stop();
    if (m_kbHook) {
        UnhookWindowsHookEx(static_cast<HHOOK>(m_kbHook));
        m_kbHook = nullptr;
    }
    if (m_badge) m_badge->deleteLater();
    if (s_instance == this) s_instance = nullptr;
}

void StereoSwitcherEngine::attachStereoTalk(StereoTalkEngine* talkEngine) {
    m_talkEngine = talkEngine;
    if (m_talkEngine && m_settings.syncStereoTalkReplaces) {
        syncReplacementsFromStereoTalk();
    }
}

void StereoSwitcherEngine::syncReplacementsFromStereoTalk() {
    if (!m_talkEngine) return;
    const auto talkRules = m_talkEngine->autoReplaces();
    QSet<QString> existing;
    for (const auto& p : m_settings.customReplacements) existing.insert(p.first.toLower());
    bool changed = false;
    for (const auto& r : talkRules) {
        if (!r.enabled || r.from.trimmed().isEmpty()) continue;
        if (!existing.contains(r.from.trimmed().toLower())) {
            m_settings.customReplacements.append({r.from.trimmed(), r.to.trimmed()});
            existing.insert(r.from.trimmed().toLower());
            changed = true;
        }
    }
    if (changed) {
        saveSettings(m_settings);
        emit settingsChanged(m_settings);
    }
}

void StereoSwitcherEngine::pushReplacementsToStereoTalk() {
    if (!m_talkEngine) return;
    auto talkRules = m_talkEngine->autoReplaces();
    QSet<QString> existing;
    for (const auto& r : talkRules) existing.insert(r.from.trimmed().toLower());
    bool changed = false;
    for (const auto& p : m_settings.customReplacements) {
        if (p.first.trimmed().isEmpty()) continue;
        if (!existing.contains(p.first.trimmed().toLower())) {
            StereoTalkReplaceRule nr;
            nr.id = QString("sw_%1").arg(QDateTime::currentMSecsSinceEpoch());
            nr.from = p.first.trimmed();
            nr.to = p.second.trimmed();
            nr.enabled = true;
            talkRules.append(nr);
            existing.insert(nr.from.toLower());
            changed = true;
        }
    }
    if (changed) {
        m_talkEngine->setAutoReplaces(talkRules);
    }
}

void StereoSwitcherEngine::updateSettings(const StereoSwitcherSettings& s) {
    const bool enChanged = (m_settings.enabled != s.enabled);
    m_settings = s;
    saveSettings(m_settings);
    if (m_badge) m_badge->applySettings(m_settings);
    m_cachedExcludeHwnd = nullptr;
    installOrRemoveHook();
    if (enChanged) emit enabledChanged(m_settings.enabled);
    emit settingsChanged(m_settings);
}

void StereoSwitcherEngine::setEnabled(bool enabled) {
    if (m_settings.enabled == enabled) return;
    StereoSwitcherSettings ns = m_settings;
    ns.enabled = enabled;
    updateSettings(ns);
}

void StereoSwitcherEngine::installOrRemoveHook() {
    const bool needHook = m_settings.enabled || m_settings.singleShiftSwitch ||
                          m_settings.doubleShiftConvert || m_settings.bothShiftsToggle ||
                          m_settings.fixDoubleCaps || m_settings.autoCorrectTypos ||
                          (m_settings.aiAssistEnabled && m_settings.aiHotkeyEnabled);
    if (needHook && !m_kbHook) {
        m_kbHook = SetWindowsHookExW(WH_KEYBOARD_LL, lowLevelKeyboardProc, GetModuleHandleW(nullptr), 0);
    } else if (!needHook && m_kbHook) {
        UnhookWindowsHookEx(static_cast<HHOOK>(m_kbHook));
        m_kbHook = nullptr;
        m_currentWord.clear();
    }
}

void StereoSwitcherEngine::pollLayoutAndBadge() {
    const QString curLang = currentForegroundLayoutCode();
    const bool langChanged = (curLang != m_lastLayoutCode);
    if (langChanged) {
        m_lastLayoutCode = curLang;
        emit layoutChanged(curLang);
    }

    if (!m_settings.showLayoutBadge || !m_badge) return;

    const QPoint mousePos = QCursor::pos();
    const bool mouseMoved = (mousePos - m_lastMousePos).manhattanLength() >= 4;
    m_lastMousePos = mousePos;

    QPoint anchor;
    bool usedCaret = false;
    queryCaretOrCursorAnchor(m_settings.badgePositionMode, anchor, &usedCaret);

    // В умном режиме: если печатали меньше 1.6 сек назад и есть каретка — держимся у каретки, иначе у курсора
    if (m_settings.badgePositionMode == 2 && !usedCaret) {
        anchor = mousePos;
    }

    if (langChanged) {
        m_badge->showLayout(curLang, anchor, true);
        return;
    }

    if (m_settings.badgeVisibilityMode == 0) {
        // Всегда показывать
        if (!m_badge->isVisible()) {
            m_badge->showLayout(curLang, anchor, false);
        } else {
            m_badge->moveTargetTo(anchor);
        }
    } else if (m_settings.badgeVisibilityMode == 2) {
        // Только в текстовых полях (каретка активна или курсор I-beam)
        const bool inText = usedCaret || isCursorIBeamNow() || m_lastTypingClock.elapsed() < 1500;
        if (inText) {
            if (!m_badge->isVisible()) m_badge->showLayout(curLang, anchor, false);
            else m_badge->moveTargetTo(anchor);
        } else if (m_badge->isVisible()) {
            m_badge->fadeOutAndHide();
        }
    } else {
        // Режим 1: автоскрытие, обновляем позицию пока виден
        if (m_badge->isVisible() && (usedCaret || mouseMoved)) {
            m_badge->moveTargetTo(anchor);
        }
    }
}

bool StereoSwitcherEngine::isCurrentWindowExcluded() {
    HWND fg = GetForegroundWindow();
    if (!fg) return true;
    if (fg == m_cachedExcludeHwnd) return m_cachedExcludeResult;

    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    bool excl = false;
    if (pid) {
        HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (hProc) {
            wchar_t path[MAX_PATH]{};
            DWORD sz = MAX_PATH;
            if (QueryFullProcessImageNameW(hProc, 0, path, &sz)) {
                const QString exe = QFileInfo(QString::fromWCharArray(path)).fileName().toLower();
                for (const QString& item : m_settings.excludedApps) {
                    if (item.trimmed().toLower() == exe) {
                        excl = true;
                        break;
                    }
                }
            }
            CloseHandle(hProc);
        }
    }
    m_cachedExcludeHwnd = fg;
    m_cachedExcludeResult = excl;
    return excl;
}

bool StereoSwitcherEngine::isCurrentFocusPasswordField() const {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD tid = GetWindowThreadProcessId(fg, nullptr);
    GUITHREADINFO gti{};
    gti.cbSize = sizeof(gti);
    if (GetGUIThreadInfo(tid, &gti) && gti.hwndFocus) {
        LONG_PTR style = GetWindowLongPtrW(gti.hwndFocus, GWL_STYLE);
        if (style & ES_PASSWORD) return true;
    }
    return false;
}

QString StereoSwitcherEngine::lookupCustomReplacement(const QString& word) const {
    const QString low = word.toLower();
    for (const auto& pair : m_settings.customReplacements) {
        if (pair.first.trimmed().toLower() == low) {
            QString res = pair.second;
            if (!word.isEmpty() && word[0].isUpper() && !res.isEmpty()) {
                res[0] = res[0].toUpper();
            }
            return res;
        }
    }
    return {};
}

void StereoSwitcherEngine::playSwitchCue(bool isAi) {
    if (!m_settings.playSound) return;
    std::thread([isAi]() {
        Beep(isAi ? 1046 : 784, isAi ? 45 : 30);
    }).detach();
}

void StereoSwitcherEngine::replaceTypedWordInPlace(int eraseCharsCount, const QString& replacement, const QString& switchToLang) {
    if (eraseCharsCount <= 0 && replacement.isEmpty()) return;
    m_injecting.store(true);
    HWND targetFg = GetForegroundWindow();
    QPointer<StereoSwitcherEngine> selfPtr = this;

    // Подавляем реакцию переводчика на внутренний обмен буфером
    SelectionTranslator::suppressClipboardNotificationsForMs(420);

    std::thread([selfPtr, targetFg, eraseCharsCount, replacement, switchToLang]() {
        // Даём целевому окну завершить обработку последней нажатой клавиши
        Sleep(20);

        QString oldClip;
        const bool hadOld = readClipUnicode(oldClip);

        // 1. Стираем ошибочно набранные символы
        if (eraseCharsCount > 0) {
            sendBackspaces(eraseCharsCount);
            Sleep(20);
        }

        // 2. Вставляем правильный текст через буфер обмена (100% надёжно для кириллицы во всех приложениях Win11)
        if (!replacement.isEmpty()) {
            SelectionTranslator::suppressClipboardNotificationsForMs(420);
            writeClipUnicode(replacement);
            Sleep(14);
            sendCtrlKey('V');
            Sleep(35);
        }

        // 3. Переключаем раскладку целевого окна на правильную
        if (!switchToLang.isEmpty()) {
            requestLayoutSwitch(targetFg, switchToLang);
        }

        // 4. Восстанавливаем исходный буфер обмена пользователя
        Sleep(55);
        if (hadOld) {
            SelectionTranslator::suppressClipboardNotificationsForMs(300);
            writeClipUnicode(oldClip);
        }

        QMetaObject::invokeMethod(qApp, [selfPtr]() {
            if (selfPtr) selfPtr->m_injecting.store(false);
        }, Qt::QueuedConnection);
    }).detach();
}

void StereoSwitcherEngine::onHookCharacter(wchar_t ch, quint32 /*vk*/) {
    m_lastTypingClock.restart();
    if (isCurrentFocusPasswordField()) {
        m_currentWord.clear();
        return;
    }
    if (m_currentWord.size() >= 48) {
        m_currentWord.clear();
    }
    m_currentWord.append(QChar(ch));

    // Мгновенное автопереключение НА ЛЕТУ прямо во время печати (с 4 символов или при [] ; ' внутри слова)
    const bool hasRuPunctTrigger = isRuPunctInEn(QChar(ch)) && m_currentWord.size() >= 3;
    if (m_settings.enabled && (m_currentWord.size() >= 4 || hasRuPunctTrigger) && !isCurrentWindowExcluded()) {
        const QString word = m_currentWord;
        const QString lowWord = word.toLower();
        bool isExcludedWord = false;
        for (const QString& ex : m_settings.userExceptions) {
            if (ex.trimmed().toLower() == lowWord) { isExcludedWord = true; break; }
        }
        if (!isExcludedWord) {
            if (looksLikeWrongEnToRu(word, true)) {
                QString ru = convertEnToRu(word);
                if (m_settings.fixDoubleCaps) ru = fixDoubleCapitalWord(ru);
                m_currentWord = ru;
                replaceTypedWordInPlace(word.size(), ru, QStringLiteral("RU"));
                ++m_switchesCount;
                m_lastConvertedOriginal = word;
                m_lastConvertedResult = ru;
                m_lastConvertedDelim.clear();
                m_lastConvertClock.restart();
                m_lastActionSummary = QString("На лету EN→RU: %1 → %2").arg(word, ru);
                emit actionLogged(m_lastActionSummary);
                playSwitchCue(false);
                if (m_settings.showLayoutBadge && m_badge) {
                    QPoint anchor;
                    queryCaretOrCursorAnchor(m_settings.badgePositionMode, anchor);
                    m_badge->showLayout("RU", anchor, true, "RU", QColor("#24D37F"));
                }
                return;
            }
            if (looksLikeWrongRuToEn(word, true)) {
                QString en = convertRuToEn(word);
                if (m_settings.fixDoubleCaps) en = fixDoubleCapitalWord(en);
                m_currentWord = en;
                replaceTypedWordInPlace(word.size(), en, QStringLiteral("EN"));
                ++m_switchesCount;
                m_lastConvertedOriginal = word;
                m_lastConvertedResult = en;
                m_lastConvertedDelim.clear();
                m_lastConvertClock.restart();
                m_lastActionSummary = QString("На лету RU→EN: %1 → %2").arg(word, en);
                emit actionLogged(m_lastActionSummary);
                playSwitchCue(false);
                if (m_settings.showLayoutBadge && m_badge) {
                    QPoint anchor;
                    queryCaretOrCursorAnchor(m_settings.badgePositionMode, anchor);
                    m_badge->showLayout("EN", anchor, true, "EN", QColor("#24D37F"));
                }
                return;
            }
        }
    }

    if (m_settings.showLayoutBadge && m_badge && m_settings.badgeVisibilityMode != 0) {
        QPoint anchor;
        queryCaretOrCursorAnchor(m_settings.badgePositionMode, anchor);
        m_badge->showLayout(currentForegroundLayoutCode(), anchor, false);
    }
}

void StereoSwitcherEngine::onHookBackspace() {
    m_lastTypingClock.restart();
    // Если пользователь нажал Backspace сразу после автопереключения (< 3.5 сек) — запоминаем слово как исключение
    if (m_settings.learnExceptionsOnBackspace && !m_lastConvertedOriginal.isEmpty() &&
        m_lastConvertClock.elapsed() < 3500) {
        const QString origLow = m_lastConvertedOriginal.toLower();
        if (!m_settings.userExceptions.contains(origLow, Qt::CaseInsensitive)) {
            m_settings.userExceptions.append(origLow);
            saveSettings(m_settings);
            emit settingsChanged(m_settings);
            m_lastActionSummary = QString("Добавлено в исключения: «%1»").arg(origLow);
            emit actionLogged(m_lastActionSummary);
        }
        m_lastConvertedOriginal.clear();
    }
    if (!m_currentWord.isEmpty()) {
        m_currentWord.chop(1);
    }
}

void StereoSwitcherEngine::onHookResetWord() {
    m_currentWord.clear();
}

void StereoSwitcherEngine::onHookDelimiter(wchar_t delimCh, quint32 /*vk*/) {
    const QString word = m_currentWord;
    m_currentWord.clear();
    if (word.isEmpty() || isCurrentFocusPasswordField() || isCurrentWindowExcluded()) return;

    const QString delim = (delimCh != 0) ? QString(QChar(delimCh)) : QString();
    const QString lowWord = word.toLower();

    // Проверка пользовательских исключений
    for (const QString& ex : m_settings.userExceptions) {
        if (ex.trimmed().toLower() == lowWord) return;
    }

    // 1. Пользовательская автозамена (синхронизирована со StereoTalk)
    if (m_settings.autoCorrectTypos) {
        const QString customTo = lookupCustomReplacement(word);
        if (!customTo.isEmpty() && customTo != word) {
            const int eraseN = word.size() + (delim.isEmpty() ? 0 : 1);
            replaceTypedWordInPlace(eraseN, customTo + delim);
            ++m_switchesCount;
            m_lastConvertedOriginal = word;
            m_lastConvertedResult = customTo;
            m_lastConvertedDelim = delim;
            m_lastConvertClock.restart();
            m_lastActionSummary = QString("Автозамена: %1 → %2").arg(word, customTo);
            emit actionLogged(m_lastActionSummary);
            playSwitchCue(false);
            if (m_settings.showLayoutBadge && m_badge) {
                QPoint anchor;
                queryCaretOrCursorAnchor(m_settings.badgePositionMode, anchor);
                m_badge->showLayout(currentForegroundLayoutCode(), anchor, true, "✓", QColor("#24D37F"));
            }
            return;
        }
    }

    // 2. Автопереключение раскладки RU <-> EN
    if (m_settings.enabled && m_settings.autoSwitchOnSpace) {
        if (looksLikeWrongEnToRu(word)) {
            QString ru = convertEnToRu(word);
            if (m_settings.fixDoubleCaps) ru = fixDoubleCapitalWord(ru);
            const int eraseN = word.size() + (delim.isEmpty() ? 0 : 1);
            replaceTypedWordInPlace(eraseN, ru + delim, QStringLiteral("RU"));
            ++m_switchesCount;
            m_lastConvertedOriginal = word;
            m_lastConvertedResult = ru;
            m_lastConvertedDelim = delim;
            m_lastConvertClock.restart();
            m_lastActionSummary = QString("Автопереключение EN→RU: %1 → %2").arg(word, ru);
            emit actionLogged(m_lastActionSummary);
            playSwitchCue(false);
            if (m_settings.showLayoutBadge && m_badge) {
                QPoint anchor;
                queryCaretOrCursorAnchor(m_settings.badgePositionMode, anchor);
                m_badge->showLayout("RU", anchor, true, "RU", QColor("#24D37F"));
            }
            return;
        }
        if (looksLikeWrongRuToEn(word)) {
            QString en = convertRuToEn(word);
            if (m_settings.fixDoubleCaps) en = fixDoubleCapitalWord(en);
            const int eraseN = word.size() + (delim.isEmpty() ? 0 : 1);
            replaceTypedWordInPlace(eraseN, en + delim, QStringLiteral("EN"));
            ++m_switchesCount;
            m_lastConvertedOriginal = word;
            m_lastConvertedResult = en;
            m_lastConvertedDelim = delim;
            m_lastConvertClock.restart();
            m_lastActionSummary = QString("Автопереключение RU→EN: %1 → %2").arg(word, en);
            emit actionLogged(m_lastActionSummary);
            playSwitchCue(false);
            if (m_settings.showLayoutBadge && m_badge) {
                QPoint anchor;
                queryCaretOrCursorAnchor(m_settings.badgePositionMode, anchor);
                m_badge->showLayout("EN", anchor, true, "EN", QColor("#24D37F"));
            }
            return;
        }
    }

    // 3. Исправление двойных заглавных (ПРивет -> Привет)
    if (m_settings.fixDoubleCaps) {
        const QString fixed = fixDoubleCapitalWord(word);
        if (fixed != word) {
            const int eraseN = word.size() + (delim.isEmpty() ? 0 : 1);
            replaceTypedWordInPlace(eraseN, fixed + delim);
            ++m_switchesCount;
            m_lastActionSummary = QString("Регистр: %1 → %2").arg(word, fixed);
            emit actionLogged(m_lastActionSummary);
        }
    }
}

void StereoSwitcherEngine::onHookSingleShift() {
    if (!m_settings.singleShiftSwitch) return;
    switchForegroundLayout();
}

void StereoSwitcherEngine::onHookDoubleShift() {
    if (!m_settings.doubleShiftConvert) return;
    convertLastWordOrSelection();
}

void StereoSwitcherEngine::onHookBothShifts() {
    if (!m_settings.bothShiftsToggle) return;
    setEnabled(!m_settings.enabled);
    m_lastActionSummary = m_settings.enabled ? "Автопереключение ВКЛЮЧЕНО (Shift+Shift)"
                                             : "Автопереключение ВЫКЛЮЧЕНО (Shift+Shift)";
    emit actionLogged(m_lastActionSummary);
    playSwitchCue(false);
    if (m_settings.showLayoutBadge && m_badge) {
        QPoint anchor;
        queryCaretOrCursorAnchor(m_settings.badgePositionMode, anchor);
        m_badge->showLayout(currentForegroundLayoutCode(), anchor, true,
                            m_settings.enabled ? "ON" : "OFF",
                            m_settings.enabled ? QColor("#24D37F") : QColor("#94A3B8"));
    }
}

void StereoSwitcherEngine::onHookAiFixHotkey() {
    if (!m_settings.aiAssistEnabled || !m_settings.aiHotkeyEnabled) return;
    aiFixSelectedTextAsync();
}

void StereoSwitcherEngine::switchForegroundLayout() {
    requestLayoutSwitch(GetForegroundWindow());
    QTimer::singleShot(45, this, [this]() {
        const QString code = currentForegroundLayoutCode();
        m_lastLayoutCode = code;
        emit layoutChanged(code);
        if (m_settings.showLayoutBadge && m_badge) {
            QPoint anchor;
            queryCaretOrCursorAnchor(m_settings.badgePositionMode, anchor);
            m_badge->showLayout(code, anchor, true);
        }
    });
}

void StereoSwitcherEngine::convertLastWordOrSelection() {
    if (!m_currentWord.isEmpty()) {
        const QString orig = m_currentWord;
        const QString conv = convertLayoutSmart(orig);
        const QString targetLang = (convertEnToRu(orig) == conv) ? QStringLiteral("RU") : QStringLiteral("EN");
        m_currentWord = conv;
        replaceTypedWordInPlace(orig.size(), conv, targetLang);
        ++m_switchesCount;
        m_lastActionSummary = QString("Double Shift: %1 → %2").arg(orig, conv);
        emit actionLogged(m_lastActionSummary);
        playSwitchCue(false);
        if (m_settings.showLayoutBadge && m_badge) {
            QPoint anchor;
            queryCaretOrCursorAnchor(m_settings.badgePositionMode, anchor);
            m_badge->showLayout(targetLang, anchor, true, "⇄", QColor("#38BDF8"));
        }
        return;
    }
    convertSelectedTextInPlace();
}

void StereoSwitcherEngine::convertSelectedTextInPlace() {
    QPointer<StereoSwitcherEngine> selfPtr = this;
    m_injecting.store(true);

    std::thread([selfPtr]() {
        QString oldClip;
        const bool hadOld = readClipUnicode(oldClip);
        const DWORD seqBefore = GetClipboardSequenceNumber();
        sendCtrlKey('C');
        QString selected;
        bool changed = false;
        for (int i = 0; i < 14; ++i) {
            Sleep(15);
            if (GetClipboardSequenceNumber() != seqBefore) { changed = true; break; }
        }
        if (changed) {
            readClipUnicode(selected);
        }
        if (!selected.isEmpty()) {
            const QString conv = StereoSwitcherEngine::convertLayoutSmart(selected);
            SelectionTranslator::suppressClipboardNotificationsForMs(420);
            writeClipUnicode(conv);
            Sleep(25);
            sendCtrlKey('V');
            Sleep(70);
            if (hadOld) {
                SelectionTranslator::suppressClipboardNotificationsForMs(300);
                writeClipUnicode(oldClip);
            }

            const QString targetLang = (StereoSwitcherEngine::convertEnToRu(selected) == conv)
                ? QStringLiteral("RU") : QStringLiteral("EN");
            QMetaObject::invokeMethod(qApp, [selfPtr, selected, conv, targetLang]() {
                if (!selfPtr) return;
                selfPtr->m_injecting.store(false);
                requestLayoutSwitch(GetForegroundWindow(), targetLang);
                ++selfPtr->m_switchesCount;
                selfPtr->m_lastActionSummary = QString("Выделение ⇄ %1: %2 симв.").arg(targetLang).arg(conv.size());
                emit selfPtr->actionLogged(selfPtr->m_lastActionSummary);
                selfPtr->playSwitchCue(false);
                if (selfPtr->m_settings.showLayoutBadge && selfPtr->m_badge) {
                    QPoint anchor;
                    queryCaretOrCursorAnchor(selfPtr->m_settings.badgePositionMode, anchor);
                    selfPtr->m_badge->showLayout(targetLang, anchor, true, "⇄", QColor("#38BDF8"));
                }
            }, Qt::QueuedConnection);
        } else {
            if (hadOld) writeClipUnicode(oldClip);
            QMetaObject::invokeMethod(qApp, [selfPtr]() {
                if (selfPtr) selfPtr->m_injecting.store(false);
            }, Qt::QueuedConnection);
        }
    }).detach();
}

void StereoSwitcherEngine::aiFixSelectedTextAsync(const QString& preCapturedText) {
    if (m_aiBusy.exchange(true)) return;
    QPointer<StereoSwitcherEngine> selfPtr = this;

    if (m_settings.showLayoutBadge && m_badge) {
        QPoint anchor;
        queryCaretOrCursorAnchor(m_settings.badgePositionMode, anchor);
        m_badge->showLayout(currentForegroundLayoutCode(), anchor, true, "✨", QColor("#A855F7"));
    }

    std::thread([selfPtr, preCapturedText]() {
        QString oldClip;
        const bool hadOld = readClipUnicode(oldClip);
        QString srcText = preCapturedText.trimmed();

        if (srcText.isEmpty()) {
            if (selfPtr) selfPtr->m_injecting.store(true);
            const DWORD seqBefore = GetClipboardSequenceNumber();
            sendCtrlKey('C');
            bool changed = false;
            for (int i = 0; i < 14; ++i) {
                Sleep(15);
                if (GetClipboardSequenceNumber() != seqBefore) { changed = true; break; }
            }
            if (changed) readClipUnicode(srcText);
            srcText = srcText.trimmed();
            if (selfPtr) selfPtr->m_injecting.store(false);
        }

        if (srcText.isEmpty()) {
            if (hadOld) writeClipUnicode(oldClip);
            QMetaObject::invokeMethod(qApp, [selfPtr]() {
                if (selfPtr) selfPtr->m_aiBusy.store(false);
            }, Qt::QueuedConnection);
            return;
        }

        // Сначала проверяем, не набран ли весь текст в неверной раскладке
        QString prepped = srcText;
        if (StereoSwitcherEngine::looksLikeWrongEnToRu(srcText)) {
            prepped = StereoSwitcherEngine::convertEnToRu(srcText);
        } else if (StereoSwitcherEngine::looksLikeWrongRuToEn(srcText)) {
            prepped = StereoSwitcherEngine::convertRuToEn(srcText);
        }

        const QString sysPrompt =
            "Ты умный корректор текста Stereo Switcher (StereoTalk). "
            "Исправь ошибочную раскладку (если текст набран в неверной раскладке RU/EN), "
            "орфографию, опечатки и пунктуацию, сохранив смысл и язык автора. "
            "Верни ТОЛЬКО исправленный текст без пояснений, без кавычек и без вводных фраз.";

        bool usedLlm = false;
        QString provider;
        QString fixed = AiAssistant::ask(sysPrompt, prepped, &usedLlm, &provider).trimmed();

        // Если ИИ недоступен — применяем локальную очистку StereoTalk + конвертацию раскладки
        if (fixed.isEmpty() || !usedLlm) {
            fixed = prepped;
            if (selfPtr && selfPtr->m_talkEngine) {
                fixed = selfPtr->m_talkEngine->applyCleanupAndRules(fixed);
            }
            if (provider.isEmpty()) provider = "Локальный корректор";
        }

        bool replaced = false;
        if (!fixed.isEmpty() && preCapturedText.isEmpty()) {
            if (selfPtr) selfPtr->m_injecting.store(true);
            writeClipUnicode(fixed);
            Sleep(25);
            sendCtrlKey('V');
            Sleep(70);
            if (hadOld) writeClipUnicode(oldClip);
            if (selfPtr) selfPtr->m_injecting.store(false);
            replaced = true;
        } else if (hadOld && preCapturedText.isEmpty()) {
            writeClipUnicode(oldClip);
        }

        QMetaObject::invokeMethod(qApp, [selfPtr, srcText, fixed, provider, replaced]() {
            if (!selfPtr) return;
            selfPtr->m_aiBusy.store(false);
            ++selfPtr->m_aiFixesCount;
            selfPtr->m_lastActionSummary = QString("ИИ-корректор (%1): исправлено %2 симв.").arg(provider).arg(fixed.size());
            emit selfPtr->actionLogged(selfPtr->m_lastActionSummary);
            emit selfPtr->aiFixCompleted(srcText, fixed, provider, replaced);
            selfPtr->playSwitchCue(true);
            if (selfPtr->m_settings.showLayoutBadge && selfPtr->m_badge) {
                QPoint anchor;
                queryCaretOrCursorAnchor(selfPtr->m_settings.badgePositionMode, anchor);
                selfPtr->m_badge->showLayout(currentForegroundLayoutCode(), anchor, true, "✨", QColor("#24D37F"));
            }
        }, Qt::QueuedConnection);
    }).detach();
}

void StereoSwitcherEngine::previewBadgeAnimation() {
    if (!m_badge) return;
    StereoSwitcherSettings tmp = m_settings;
    tmp.showLayoutBadge = true;
    m_badge->applySettings(tmp);
    const QPoint pos = QCursor::pos();
    m_badge->showLayout("RU", pos, true);
    QTimer::singleShot(650, this, [this]() {
        if (m_badge) m_badge->showLayout("EN", QCursor::pos(), true);
    });
    QTimer::singleShot(1300, this, [this]() {
        if (m_badge) m_badge->showLayout("RU", QCursor::pos(), true, "✨", QColor("#24D37F"));
    });
}

// ============================================================
// Низкоуровневый перехватчик WH_KEYBOARD_LL (только в RAM!)
// ============================================================
intptr_t __stdcall StereoSwitcherEngine::lowLevelKeyboardProc(int nCode, uintptr_t wParam, intptr_t lParam) {
    if (nCode == HC_ACTION && s_instance && !s_instance->m_injecting.load()) {
        const auto* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
        if (kb && !(kb->flags & LLKHF_INJECTED)) {
            const DWORD vk = kb->vkCode;
            const bool isKeyDown = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
            const bool isKeyUp   = (wParam == WM_KEYUP   || wParam == WM_SYSKEYUP);

            static bool s_lShiftDown = false;
            static bool s_rShiftDown = false;
            static bool s_otherKeySinceShift = false;
            static bool s_bothShiftsFired = false;
            static ULONGLONG s_lastShiftTapMs = 0;

            if (vk == VK_LSHIFT || vk == VK_RSHIFT) {
                if (isKeyDown) {
                    const bool wasDown = (vk == VK_LSHIFT) ? s_lShiftDown : s_rShiftDown;
                    if (!wasDown) {
                        if (vk == VK_LSHIFT) s_lShiftDown = true;
                        else s_rShiftDown = true;
                        s_otherKeySinceShift = false;
                        if (s_lShiftDown && s_rShiftDown && !s_bothShiftsFired) {
                            s_bothShiftsFired = true;
                            QMetaObject::invokeMethod(s_instance, &StereoSwitcherEngine::onHookBothShifts, Qt::QueuedConnection);
                        }
                    }
                } else if (isKeyUp) {
                    const bool bothWereDown = s_bothShiftsFired;
                    if (vk == VK_LSHIFT) s_lShiftDown = false;
                    else s_rShiftDown = false;
                    if (!s_lShiftDown && !s_rShiftDown) {
                        s_bothShiftsFired = false;
                    }
                    if (!bothWereDown && !s_otherKeySinceShift) {
                        const ULONGLONG now = GetTickCount64();
                        if (now - s_lastShiftTapMs <= 360) {
                            s_lastShiftTapMs = 0;
                            QMetaObject::invokeMethod(s_instance, &StereoSwitcherEngine::onHookDoubleShift, Qt::QueuedConnection);
                        } else {
                            s_lastShiftTapMs = now;
                            if (s_instance->m_settings.singleShiftSwitch) {
                                QMetaObject::invokeMethod(s_instance, &StereoSwitcherEngine::onHookSingleShift, Qt::QueuedConnection);
                            }
                        }
                    }
                }
            } else if (isKeyDown) {
                if (s_lShiftDown || s_rShiftDown) s_otherKeySinceShift = true;

                const bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
                const bool alt  = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
                const bool win  = ((GetAsyncKeyState(VK_LWIN) & 0x8000) != 0) || ((GetAsyncKeyState(VK_RWIN) & 0x8000) != 0);

                // Alt+Shift+F -> ИИ-корректор StereoTalk
                if (alt && (s_lShiftDown || s_rShiftDown) && !ctrl && vk == 'F') {
                    QMetaObject::invokeMethod(s_instance, &StereoSwitcherEngine::onHookAiFixHotkey, Qt::QueuedConnection);
                    return CallNextHookEx(nullptr, nCode, wParam, lParam);
                }

                if (ctrl || alt || win) {
                    QMetaObject::invokeMethod(s_instance, &StereoSwitcherEngine::onHookResetWord, Qt::QueuedConnection);
                } else if (vk == VK_BACK) {
                    QMetaObject::invokeMethod(s_instance, &StereoSwitcherEngine::onHookBackspace, Qt::QueuedConnection);
                } else if (vk == VK_SPACE || vk == VK_RETURN || vk == VK_TAB) {
                    wchar_t delim = (vk == VK_SPACE) ? L' ' : (vk == VK_RETURN ? L'\n' : L'\t');
                    QMetaObject::invokeMethod(s_instance, [delim, vk]() {
                        if (s_instance) s_instance->onHookDelimiter(delim, vk);
                    }, Qt::QueuedConnection);
                } else if (vk == VK_ESCAPE || vk == VK_LEFT || vk == VK_RIGHT || vk == VK_UP || vk == VK_DOWN ||
                           vk == VK_HOME || vk == VK_END || vk == VK_PRIOR || vk == VK_NEXT || vk == VK_DELETE) {
                    QMetaObject::invokeMethod(s_instance, &StereoSwitcherEngine::onHookResetWord, Qt::QueuedConnection);
                } else {
                    BYTE keyState[256]{};
                    if (s_lShiftDown || s_rShiftDown || (GetAsyncKeyState(VK_SHIFT) & 0x8000)) {
                        keyState[VK_SHIFT] = 0x80;
                    }
                    if (GetKeyState(VK_CAPITAL) & 0x0001) {
                        keyState[VK_CAPITAL] = 0x01;
                    }
                    HKL hkl = getFocusedKeyboardLayout();
                    wchar_t outBuf[8]{};
                    // Флаг 0x04 предотвращает сброс состояния dead-keys в Windows 10/11
                    int res = ToUnicodeEx(vk, kb->scanCode, keyState, outBuf, 8, 0x04, hkl);
                    if (res == 1 && outBuf[0] >= 32) {
                        const wchar_t ch = outBuf[0];
                        // Разделители предложения (но не [] ; ' , . которые являются русскими буквами в EN-раскладке!)
                        if (ch == L'!' || ch == L'?' || ch == L'(' || ch == L')') {
                            QMetaObject::invokeMethod(s_instance, [ch, vk]() {
                                if (s_instance) s_instance->onHookDelimiter(ch, vk);
                            }, Qt::QueuedConnection);
                        } else {
                            QMetaObject::invokeMethod(s_instance, [ch, vk]() {
                                if (s_instance) s_instance->onHookCharacter(ch, vk);
                            }, Qt::QueuedConnection);
                        }
                    }
                }
            }
        }
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}
