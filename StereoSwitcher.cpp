#include "StereoSwitcher.h"
#include "StereoTalkEngine.h"
#include "SelectionTranslator.h"
#include "AiAssistant.h"
#include "AppLogger.h"

#include <windows.h>
#include <mmsystem.h>
#include <objbase.h>
#include <spellcheck.h>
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
#include <QDir>
#include <QDateTime>
#include <QMutex>
#include <QRegularExpression>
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

// ============================================================
// Нативный движок словарей Windows 11 (ISpellChecker: ru-RU / en-US)
// Потоко-локальный COM (thread_local), безопасен из главного потока Qt и любых std::thread!
// ============================================================
class WinSpellBridge {
public:
    static WinSpellBridge& instance() {
        thread_local WinSpellBridge inst;
        return inst;
    }

    bool isSupported(const QString& langTag) {
        ensureInit();
        return (langTag.startsWith("ru", Qt::CaseInsensitive) ? (m_ru != nullptr) : (m_en != nullptr));
    }

    bool checkWordValid(const QString& word, const QString& langTag) {
        if (word.trimmed().isEmpty()) return true;
        ensureInit();
        ISpellChecker* chk = langTag.startsWith("ru", Qt::CaseInsensitive) ? m_ru : m_en;
        if (!chk) return false;

        const std::wstring w = word.toStdWString();
        IEnumSpellingError* errs = nullptr;
        HRESULT hr = chk->Check(w.c_str(), &errs);
        if (FAILED(hr) || !errs) return false;
        ISpellingError* err = nullptr;
        bool hasError = (errs->Next(&err) == S_OK && err != nullptr);
        if (err) err->Release();
        errs->Release();
        return !hasError;
    }

    QString suggestBest(const QString& word, const QString& langTag, bool* hadErrorOut = nullptr) {
        if (hadErrorOut) *hadErrorOut = false;
        if (word.trimmed().isEmpty()) return word;
        ensureInit();
        ISpellChecker* chk = langTag.startsWith("ru", Qt::CaseInsensitive) ? m_ru : m_en;
        if (!chk) return word;

        const std::wstring w = word.toStdWString();
        IEnumSpellingError* errs = nullptr;
        if (SUCCEEDED(chk->Check(w.c_str(), &errs)) && errs) {
            ISpellingError* err = nullptr;
            if (errs->Next(&err) == S_OK && err) {
                if (hadErrorOut) *hadErrorOut = true;
                CORRECTIVE_ACTION act = CORRECTIVE_ACTION_NONE;
                err->get_CorrectiveAction(&act);
                if (act == CORRECTIVE_ACTION_REPLACE) {
                    LPWSTR repl = nullptr;
                    if (SUCCEEDED(err->get_Replacement(&repl)) && repl) {
                        QString out = QString::fromWCharArray(repl);
                        CoTaskMemFree(repl);
                        err->Release();
                        errs->Release();
                        return preserveWordCase(word, out);
                    }
                }
                err->Release();
            } else {
                errs->Release();
                return word; // Слово корректно
            }
            errs->Release();
        }

        IEnumString* sug = nullptr;
        QString best = word;
        if (SUCCEEDED(chk->Suggest(w.c_str(), &sug)) && sug) {
            LPWSTR item = nullptr;
            ULONG fetched = 0;
            if (sug->Next(1, &item, &fetched) == S_OK && fetched > 0 && item) {
                best = preserveWordCase(word, QString::fromWCharArray(item));
                CoTaskMemFree(item);
            }
            sug->Release();
        }
        return best;
    }

    QString statusSummary() {
        ensureInit();
        QStringList langs;
        if (m_ru) langs << "ru-RU";
        if (m_en) langs << "en-US";
        if (langs.isEmpty()) return "Словари Windows недоступны (используются встроенные правила)";
        return "Словари Windows 11 активны: " + langs.join(", ");
    }

private:
    WinSpellBridge() = default;
    ~WinSpellBridge() {
        if (m_ru) { m_ru->Release(); m_ru = nullptr; }
        if (m_en) { m_en->Release(); m_en = nullptr; }
        if (m_factory) { m_factory->Release(); m_factory = nullptr; }
        if (m_comInitedByUs) { CoUninitialize(); }
    }

    static QString preserveWordCase(const QString& orig, const QString& repl) {
        if (orig.isEmpty() || repl.isEmpty()) return repl;
        bool allUpper = true;
        int letters = 0;
        for (QChar c : orig) {
            if (c.isLetter()) {
                ++letters;
                if (!c.isUpper()) { allUpper = false; break; }
            }
        }
        if (letters >= 2 && allUpper) return repl.toUpper();
        if (orig[0].isUpper()) {
            QString r = repl;
            r[0] = r[0].toUpper();
            return r;
        }
        return repl;
    }

    void ensureInit() {
        if (m_inited) return;
        m_inited = true;
        HRESULT hrCom = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (SUCCEEDED(hrCom)) m_comInitedByUs = true;
        static constexpr CLSID kClsidSpellCheckerFactory =
            { 0x7ab36653, 0x1796, 0x484b, { 0xbd, 0xfa, 0xe7, 0x4f, 0x1d, 0xb7, 0xc1, 0xdc } };
        static constexpr IID kIidISpellCheckerFactory =
            { 0x8e018a9d, 0x2415, 0x4677, { 0xbf, 0x08, 0x79, 0x4e, 0xa6, 0x1f, 0x94, 0xbb } };
        HRESULT hr = CoCreateInstance(kClsidSpellCheckerFactory, nullptr, CLSCTX_INPROC_SERVER,
                                      kIidISpellCheckerFactory, reinterpret_cast<void**>(&m_factory));
        if (FAILED(hr) || !m_factory) return;

        auto createLang = [&](const wchar_t* tag, ISpellChecker** out) {
            BOOL sup = FALSE;
            if (SUCCEEDED(m_factory->IsSupported(tag, &sup)) && sup) {
                m_factory->CreateSpellChecker(tag, out);
            }
        };
        createLang(L"ru-RU", &m_ru);
        createLang(L"en-US", &m_en);
    }

    bool m_inited = false;
    bool m_comInitedByUs = false;
    ISpellCheckerFactory* m_factory = nullptr;
    ISpellChecker* m_ru = nullptr;
    ISpellChecker* m_en = nullptr;
};

int simpleEditDistance(const QString& a, const QString& b) {
    const int n = a.size(), m = b.size();
    if (std::abs(n - m) > 3) return 4;
    QVector<int> prev(m + 1), cur(m + 1);
    for (int j = 0; j <= m; ++j) prev[j] = j;
    for (int i = 1; i <= n; ++i) {
        cur[0] = i;
        for (int j = 1; j <= m; ++j) {
            int cost = (a[i - 1].toLower() == b[j - 1].toLower()) ? 0 : 1;
            cur[j] = qMin(qMin(prev[j] + 1, cur[j - 1] + 1), prev[j - 1] + cost);
        }
        prev.swap(cur);
    }
    return prev[m];
}

void releaseModifiersIfPressed() {
    QVector<INPUT> rel;
    auto addUp = [&](WORD vk) {
        if (GetAsyncKeyState(vk) & 0x8000) {
            INPUT in{};
            in.type = INPUT_KEYBOARD;
            in.ki.wVk = vk;
            in.ki.dwFlags = KEYEVENTF_KEYUP;
            rel.push_back(in);
        }
    };
    addUp(VK_LSHIFT);
    addUp(VK_RSHIFT);
    addUp(VK_SHIFT);
    addUp(VK_LMENU);
    addUp(VK_RMENU);
    addUp(VK_MENU);
    if (!rel.isEmpty()) {
        SendInput(static_cast<UINT>(rel.size()), rel.data(), sizeof(INPUT));
        Sleep(10);
    }
}

void sendCtrlKey(WORD vk) {
    releaseModifiersIfPressed();
    const WORD ctrlScan = static_cast<WORD>(MapVirtualKeyW(VK_LCONTROL, MAPVK_VK_TO_VSC));
    const WORD keyScan  = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));

    INPUT dCtrl{}; dCtrl.type = INPUT_KEYBOARD; dCtrl.ki.wVk = VK_LCONTROL; dCtrl.ki.wScan = ctrlScan;
    INPUT dKey{};  dKey.type  = INPUT_KEYBOARD; dKey.ki.wVk  = vk;          dKey.ki.wScan  = keyScan;
    INPUT uKey{};  uKey.type  = INPUT_KEYBOARD; uKey.ki.wVk  = vk;          uKey.ki.wScan  = keyScan;  uKey.ki.dwFlags  = KEYEVENTF_KEYUP;
    INPUT uCtrl{}; uCtrl.type = INPUT_KEYBOARD; uCtrl.ki.wVk = VK_LCONTROL; uCtrl.ki.wScan = ctrlScan; uCtrl.ki.dwFlags = KEYEVENTF_KEYUP;

    SendInput(1, &dCtrl, sizeof(INPUT));
    Sleep(12);
    SendInput(1, &dKey, sizeof(INPUT));
    Sleep(12);
    SendInput(1, &uKey, sizeof(INPUT));
    Sleep(10);
    SendInput(1, &uCtrl, sizeof(INPUT));
}

void sendBackspaces(int count) {
    if (count <= 0) return;
    const WORD bkScan = static_cast<WORD>(MapVirtualKeyW(VK_BACK, MAPVK_VK_TO_VSC));
    for (int i = 0; i < count; ++i) {
        INPUT pair[2]{};
        pair[0].type = INPUT_KEYBOARD;
        pair[0].ki.wVk = VK_BACK;
        pair[0].ki.wScan = bkScan;
        pair[1].type = INPUT_KEYBOARD;
        pair[1].ki.wVk = VK_BACK;
        pair[1].ki.wScan = bkScan;
        pair[1].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(2, pair, sizeof(INPUT));
        if (i + 1 < count) Sleep(3);
    }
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
    s.doubleCtrlTranslateRu = st.value("DoubleCtrlTranslateRu", true).toBool();
    s.autoSwitchOnSpace = st.value("AutoSwitchOnSpace", true).toBool();
    s.fixDoubleCaps = st.value("FixDoubleCaps", true).toBool();
    s.autoCorrectTypos = st.value("AutoCorrectTypos", true).toBool();
    s.autoFixSpellingOnSpace = st.value("AutoFixSpellingOnSpace", true).toBool();
    s.undoSpellingOnBackspace = st.value("UndoSpellingOnBackspace", true).toBool();
    s.learnExceptionsOnBackspace = st.value("LearnExceptionsOnBackspace", false).toBool();
    s.playSound = st.value("PlaySound", true).toBool();
    s.soundPreset = qBound(0, st.value("SoundPreset", 0).toInt(), 3);
    s.soundAutoSwitchWav = st.value("SoundAutoSwitchWav").toString();
    s.soundSpellFixWav = st.value("SoundSpellFixWav").toString();
    s.soundUndoWav = st.value("SoundUndoWav").toString();
    s.soundDoubleShiftWav = st.value("SoundDoubleShiftWav").toString();
    s.soundAiFixWav = st.value("SoundAiFixWav").toString();

    s.aiAssistEnabled = st.value("AiAssistEnabled", true).toBool();
    s.aiHotkeyEnabled = st.value("AiHotkeyEnabled", true).toBool();
    s.spellHotkey = st.value("SpellHotkey", "Alt+Shift+F").toString();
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
    st.setValue("DoubleCtrlTranslateRu", s.doubleCtrlTranslateRu);
    st.setValue("AutoSwitchOnSpace", s.autoSwitchOnSpace);
    st.setValue("FixDoubleCaps", s.fixDoubleCaps);
    st.setValue("AutoCorrectTypos", s.autoCorrectTypos);
    st.setValue("AutoFixSpellingOnSpace", s.autoFixSpellingOnSpace);
    st.setValue("UndoSpellingOnBackspace", s.undoSpellingOnBackspace);
    st.setValue("LearnExceptionsOnBackspace", s.learnExceptionsOnBackspace);
    st.setValue("PlaySound", s.playSound);
    st.setValue("SoundPreset", qBound(0, s.soundPreset, 3));
    st.setValue("SoundAutoSwitchWav", s.soundAutoSwitchWav);
    st.setValue("SoundSpellFixWav", s.soundSpellFixWav);
    st.setValue("SoundUndoWav", s.soundUndoWav);
    st.setValue("SoundDoubleShiftWav", s.soundDoubleShiftWav);
    st.setValue("SoundAiFixWav", s.soundAiFixWav);

    st.setValue("AiAssistEnabled", s.aiAssistEnabled);
    st.setValue("AiHotkeyEnabled", s.aiHotkeyEnabled);
    st.setValue("SpellHotkey", s.spellHotkey);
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

bool StereoSwitcherEngine::isDictionaryWord(const QString& word, const QString& langTag) {
    return WinSpellBridge::instance().checkWordValid(word, langTag);
}

QString StereoSwitcherEngine::suggestSpellingWord(const QString& word, const QString& langTag) {
    QString lang = langTag;
    if (lang.isEmpty()) {
        int ru = 0, en = 0;
        for (QChar c : word) {
            if (isRussianLetter(c)) ++ru;
            else if (isLatinLetter(c)) ++en;
        }
        lang = (ru >= en) ? QStringLiteral("ru-RU") : QStringLiteral("en-US");
    }
    return WinSpellBridge::instance().suggestBest(word, lang);
}

QString StereoSwitcherEngine::correctTextWithWindowsSpellChecker(const QString& text, int* fixedCountOut) {
    if (fixedCountOut) *fixedCountOut = 0;
    if (text.isEmpty()) return text;

    // Токенизируем текст с полным сохранением пробелов, переносов и знаков препинания
    QRegularExpression rx(QStringLiteral("[A-Za-zА-Яа-яЁё\\[\\];',.]+"));
    QString out;
    out.reserve(text.size() + 16);
    int lastPos = 0;
    int fixedCount = 0;

    auto it = rx.globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        out.append(text.mid(lastPos, m.capturedStart() - lastPos));
        lastPos = m.capturedEnd();

        QString tok = m.captured(0);
        // Отделяем конечные знаки препинания (. , ; ' ]) если они не часть русского слова в EN раскладке
        QString trailing;
        while (!tok.isEmpty() && (tok.endsWith('.') || tok.endsWith(',') || tok.endsWith(';')) &&
               !looksLikeWrongEnToRu(tok, false)) {
            trailing.prepend(tok.back());
            tok.chop(1);
        }

        if (tok.size() >= 2) {
            QString fixed = tok;
            if (looksLikeWrongEnToRu(tok, false)) {
                fixed = convertEnToRu(tok);
            } else if (looksLikeWrongRuToEn(tok, false)) {
                fixed = convertRuToEn(tok);
            }
            fixed = fixDoubleCapitalWord(fixed);

            // Проверяем орфографию слова в словаре Windows 11
            int ru = 0, en = 0;
            for (QChar c : fixed) {
                if (isRussianLetter(c)) ++ru;
                else if (isLatinLetter(c)) ++en;
            }
            if ((ru >= 3 && en == 0) || (en >= 3 && ru == 0)) {
                const QString lang = (ru > 0) ? QStringLiteral("ru-RU") : QStringLiteral("en-US");
                bool hadErr = false;
                const QString sug = WinSpellBridge::instance().suggestBest(fixed, lang, &hadErr);
                if (hadErr && !sug.isEmpty() && sug != fixed) {
                    fixed = sug;
                }
            }
            if (fixed != tok) ++fixedCount;
            out.append(fixed);
        } else {
            out.append(tok);
        }
        out.append(trailing);
    }
    out.append(text.mid(lastPos));
    if (fixedCountOut) *fixedCountOut = fixedCount;
    return out;
}

QString StereoSwitcherEngine::spellCheckerStatusText() {
    return WinSpellBridge::instance().statusSummary();
}

bool StereoSwitcherEngine::looksLikeWrongEnToRu(const QString& word, bool livePrefix) {
    const QString w = word.trimmed();
    const int minLen = livePrefix ? 3 : 2;
    if (w.size() < minLen || w.size() > 36) return false;
    const QString lower = w.toLower();
    if (protectedEnglishWords().contains(lower)) return false;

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

    // 1. Словарь Windows 11 (самый точный критерий при завершённом слове!)
    if (!livePrefix && ruPunctInside == 0 && WinSpellBridge::instance().isSupported("en-US")) {
        if (WinSpellBridge::instance().checkWordValid(w, "en-US")) {
            return false; // Настоящее английское слово — НЕ трогаем!
        }
    }
    if (!livePrefix && WinSpellBridge::instance().isSupported("ru-RU")) {
        if (WinSpellBridge::instance().checkWordValid(candRu, "ru-RU")) {
            return true; // Не английское, но 100% настоящее русское слово!
        }
    }

    if (!livePrefix && commonWrongEnToRuWords().contains(lower)) return true;
    if (livePrefix && w.size() >= 4 && commonWrongEnToRuWords().contains(lower)) return true;

    int ruVowels = 0, enVowels = 0;
    for (QChar ch : candRu) if (isRussianVowel(ch)) ++ruVowels;
    for (QChar ch : w) if (isEnglishVowel(ch)) ++enVowels;

    // Знаки [] ; ' внутри слова + наличие русских гласных в кандидате — почти 100% RU в EN раскладке
    if (ruPunctInside > 0 && (latin + ruPunctInside) >= 3 && ruVowels > 0) {
        return true;
    }

    if (w.size() < 3) return false;

    if (enVowels == 0 && ruVowels > 0 && latin >= (livePrefix ? 4 : 3)) {
        return true;
    }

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

    int ru = 0, other = 0;
    for (QChar ch : w) {
        if (isRussianLetter(ch)) ++ru;
        else ++other;
    }
    if (other > 0 || ru < 3) return false;

    const QString candEn = convertRuToEn(w);

    // 1. Словарь Windows 11 (самый точный критерий!)
    if (!livePrefix && WinSpellBridge::instance().isSupported("ru-RU")) {
        if (WinSpellBridge::instance().checkWordValid(w, "ru-RU")) {
            return false; // Настоящее русское слово — НЕ трогаем!
        }
    }
    if (!livePrefix && WinSpellBridge::instance().isSupported("en-US")) {
        if (WinSpellBridge::instance().checkWordValid(candEn, "en-US")) {
            return true; // Не русское, но 100% настоящее английское слово!
        }
    }

    if (!livePrefix && commonWrongRuToEnWords().contains(lower)) return true;
    if (livePrefix && w.size() >= 4 && commonWrongRuToEnWords().contains(lower)) return true;

    int ruVowels = 0, enVowels = 0;
    for (QChar ch : w) if (isRussianVowel(ch)) ++ruVowels;
    for (QChar ch : candEn) if (isEnglishVowel(ch)) ++enVowels;

    if (!livePrefix && protectedEnglishWords().contains(candEn.toLower())) return true;
    if (livePrefix && w.size() >= 4 && protectedEnglishWords().contains(candEn.toLower())) return true;

    if (ruVowels == 0 && enVowels > 0 && ru >= (livePrefix ? 4 : 3)) return true;

    static const QStringList impossibleRuTrigrams = {
        "рудд","цщк","пщщ","нщг","срк","цшт","знер","пше","вшы","ыеу","ашк","увп","сщв",
        "ашд","увш","мшу","сщз","зфы","ыфм","щзу","ыеф","ыещ","здф","еуы","фвь","гыу","оее"
    };
    for (const QString& tri : impossibleRuTrigrams) {
        if (lower.contains(tri) && enVowels > 0) return true;
    }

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

    // Полноразмерный крупный бейдж без лишних отступов — максимально чёткий в трее Win11
    const QRectF r(3, 3, 250, 250);
    QColor accent = !enabled ? QColor("#64748B") : (isRu ? QColor("#38BDF8") : QColor("#F59E0B"));
    QColor bgTop  = !enabled ? QColor("#1E293B") : (isRu ? QColor("#0B5EA8") : QColor("#B44D0E"));
    QColor bgBot  = !enabled ? QColor("#0F172A") : (isRu ? QColor("#072447") : QColor("#3B1806"));

    QLinearGradient bg(r.topLeft(), r.bottomRight());
    bg.setColorAt(0.0, bgTop);
    bg.setColorAt(1.0, bgBot);
    p.setBrush(bg);
    p.setPen(QPen(accent, 14.0));
    p.drawRoundedRect(r, 56.0, 56.0);

    // Акцентная зелёная полоска внизу, если автопереключение включено
    if (enabled) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#24D37F"));
        p.drawRoundedRect(QRectF(76, 224, 104, 18), 9.0, 9.0);
    }

    p.setPen(enabled ? QColor("#FFFFFF") : QColor("#94A3B8"));
    QFont f("Segoe UI", 120, QFont::Black);
    f.setPixelSize(142);
    p.setFont(f);
    p.drawText(r.adjusted(0, -14, 0, -14), Qt::AlignCenter, code);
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
    m_lastTypedClock.start();
    updateParsedSpellHotkey();

    m_singleShiftTimer = new QTimer(this);
    m_singleShiftTimer->setSingleShot(true);
    m_singleShiftTimer->setInterval(280);
    connect(m_singleShiftTimer, &QTimer::timeout, this, [this]() {
        if (m_settings.singleShiftSwitch) switchForegroundLayout();
    });

    m_pollTimer = new QTimer(this);
    m_pollTimer->setInterval(85);
    connect(m_pollTimer, &QTimer::timeout, this, &StereoSwitcherEngine::pollLayoutAndBadge);
    m_pollTimer->start();

    installOrRemoveHook();
}

void StereoSwitcherEngine::updateParsedSpellHotkey() {
    QString seq = m_settings.spellHotkey.trimmed();
    if (seq.isEmpty()) seq = "Alt+Shift+F";
    const QStringList parts = seq.split('+', Qt::SkipEmptyParts);
    bool ctrl = false, alt = false, shift = false;
    quint32 vk = 0;
    for (const QString& raw : parts) {
        const QString p = raw.trimmed().toUpper();
        if (p == "CTRL" || p == "CONTROL") ctrl = true;
        else if (p == "ALT") alt = true;
        else if (p == "SHIFT") shift = true;
        else if (p.startsWith('F') && p.size() >= 2 && p.mid(1).toInt() >= 1 && p.mid(1).toInt() <= 12) {
            vk = VK_F1 + static_cast<quint32>(p.mid(1).toInt() - 1);
        } else if (p == "PAUSE" || p == "BREAK") {
            vk = VK_PAUSE;
        } else if (p == "SPACE") {
            vk = VK_SPACE;
        } else if (p == "INSERT" || p == "INS") {
            vk = VK_INSERT;
        } else if (p.size() == 1) {
            QChar c = p[0];
            if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
                vk = static_cast<quint32>(c.unicode());
            }
        }
    }
    if (vk == 0) {
        vk = 'F'; alt = true; shift = true; ctrl = false;
    }
    m_spellHotkeyCtrl.store(ctrl);
    m_spellHotkeyAlt.store(alt);
    m_spellHotkeyShift.store(shift);
    m_spellHotkeyVk.store(vk);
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
    updateParsedSpellHotkey();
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
    // Сбрасываем буфер слова при клике мышью или смене активного окна
    const bool leftDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    if (leftDown && !m_prevMouseLeftDown) {
        m_currentWord.clear();
    }
    m_prevMouseLeftDown = leftDown;

    HWND curFg = GetForegroundWindow();
    if (curFg != m_wordWindowHwnd) {
        m_wordWindowHwnd = curFg;
        m_currentWord.clear();
        m_lastTypedWord.clear();
        m_lastTypedDelim.clear();
    }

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

static void playSoftToneWavAsync(double freq1, double freq2, int durationMs, double gain = 0.24) {
    static QByteArray s_wavBuf;
    const int sampleRate = 22050;
    const int totalSamples = qMax(200, (sampleRate * durationMs) / 1000);
    const int dataBytes = totalSamples * 2;
    QByteArray wav;
    wav.resize(44 + dataBytes);
    char* d = wav.data();
    memcpy(d, "RIFF", 4);
    quint32 chunkSize = 36 + dataBytes;
    memcpy(d + 4, &chunkSize, 4);
    memcpy(d + 8, "WAVEfmt ", 8);
    quint32 sub1 = 16; quint16 fmt = 1, ch = 1;
    quint32 sr = sampleRate, br = sampleRate * 2;
    quint16 align = 2, bps = 16;
    memcpy(d + 16, &sub1, 4); memcpy(d + 20, &fmt, 2); memcpy(d + 22, &ch, 2);
    memcpy(d + 24, &sr, 4);   memcpy(d + 28, &br, 4); memcpy(d + 32, &align, 2); memcpy(d + 34, &bps, 2);
    memcpy(d + 36, "data", 4);
    quint32 sub2 = dataBytes;
    memcpy(d + 40, &sub2, 4);
    qint16* pcm = reinterpret_cast<qint16*>(d + 44);
    const int half = totalSamples / 2;
    for (int i = 0; i < totalSamples; ++i) {
        const double t = double(i) / sampleRate;
        const double env = std::sin(3.1415926535 * double(i) / double(totalSamples));
        const double f = (freq2 > 0.0 && i >= half) ? freq2 : freq1;
        const double s = std::sin(2.0 * 3.1415926535 * f * t) * env * gain;
        pcm[i] = static_cast<qint16>(qBound(-32000.0, s * 32767.0, 32000.0));
    }
    s_wavBuf = wav;
    PlaySoundW(reinterpret_cast<LPCWSTR>(s_wavBuf.constData()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

void StereoSwitcherEngine::playSoundEvent(SwitcherSoundEvent ev) {
    if (!m_settings.playSound) return;

    QString customPath;
    switch (ev) {
        case SwitcherSoundEvent::AutoSwitch:          customPath = m_settings.soundAutoSwitchWav; break;
        case SwitcherSoundEvent::SpellFix:            customPath = m_settings.soundSpellFixWav; break;
        case SwitcherSoundEvent::Undo:                customPath = m_settings.soundUndoWav; break;
        case SwitcherSoundEvent::DoubleShift:         customPath = m_settings.soundDoubleShiftWav; break;
        case SwitcherSoundEvent::AiFix:
        case SwitcherSoundEvent::DoubleCtrlTranslate: customPath = m_settings.soundAiFixWav; break;
    }
    if (!customPath.trimmed().isEmpty() && QFileInfo::exists(customPath.trimmed())) {
        const std::wstring wpath = customPath.trimmed().toStdWString();
        PlaySoundW(wpath.c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
        return;
    }

    if (m_settings.soundPreset == 0) {
        QString wavName = "switcher_swap.wav";
        if (ev == SwitcherSoundEvent::SpellFix || ev == SwitcherSoundEvent::AiFix || ev == SwitcherSoundEvent::DoubleCtrlTranslate) wavName = "agent_select.wav";
        else if (ev == SwitcherSoundEvent::Undo) wavName = "agent_minimize.wav";
        QString p = QCoreApplication::applicationDirPath() + "/assets/sounds/" + wavName;
        if (!QFileInfo::exists(p)) p = QDir::currentPath() + "/assets/sounds/" + wavName;
        if (QFileInfo::exists(p)) {
            const std::wstring wpath = QDir::toNativeSeparators(p).toStdWString();
            PlaySoundW(wpath.c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
            return;
        }
    }

    if (m_settings.soundPreset == 3) {
        MessageBeep(ev == SwitcherSoundEvent::Undo ? MB_ICONEXCLAMATION : MB_OK);
        return;
    }

    double f1 = 740.0, f2 = 0.0;
    int dur = 55;
    if (m_settings.soundPreset == 1) { // Чёткий клик
        dur = 34;
        switch (ev) {
            case SwitcherSoundEvent::AutoSwitch:          f1 = 920;  break;
            case SwitcherSoundEvent::SpellFix:            f1 = 1120; break;
            case SwitcherSoundEvent::Undo:                f1 = 520;  break;
            case SwitcherSoundEvent::DoubleShift:         f1 = 840;  f2 = 1080; dur = 55; break;
            case SwitcherSoundEvent::AiFix:
            case SwitcherSoundEvent::DoubleCtrlTranslate: f1 = 1046; f2 = 1318; dur = 70; break;
        }
    } else if (m_settings.soundPreset == 2) { // Хрустальный аккорд
        dur = 95;
        switch (ev) {
            case SwitcherSoundEvent::AutoSwitch:          f1 = 880;  f2 = 1174; break;
            case SwitcherSoundEvent::SpellFix:            f1 = 987;  f2 = 1318; break;
            case SwitcherSoundEvent::Undo:                f1 = 784;  f2 = 587;  break;
            case SwitcherSoundEvent::DoubleShift:         f1 = 740;  f2 = 1108; break;
            case SwitcherSoundEvent::AiFix:
            case SwitcherSoundEvent::DoubleCtrlTranslate: f1 = 1046; f2 = 1568; break;
        }
    } else { // 0 = Мягкий тон
        dur = 65;
        switch (ev) {
            case SwitcherSoundEvent::AutoSwitch:          f1 = 680;  f2 = 820;  break;
            case SwitcherSoundEvent::SpellFix:            f1 = 784;  f2 = 988;  break;
            case SwitcherSoundEvent::Undo:                f1 = 620;  f2 = 460;  break;
            case SwitcherSoundEvent::DoubleShift:         f1 = 740;  f2 = 920;  break;
            case SwitcherSoundEvent::AiFix:
            case SwitcherSoundEvent::DoubleCtrlTranslate: f1 = 880;  f2 = 1175; dur = 85; break;
        }
    }
    playSoftToneWavAsync(f1, f2, dur);
}

void StereoSwitcherEngine::playSwitchCue(bool isAi) {
    playSoundEvent(isAi ? SwitcherSoundEvent::AiFix : SwitcherSoundEvent::AutoSwitch);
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
    HWND fgNow = GetForegroundWindow();
    if (fgNow != m_wordWindowHwnd) {
        m_wordWindowHwnd = fgNow;
        m_currentWord.clear();
    }
    if (isCurrentFocusPasswordField()) {
        m_currentWord.clear();
        return;
    }
    if (m_currentWord.size() >= 48) {
        m_currentWord.clear();
    }
    m_currentWord.append(QChar(ch));
    m_lastTypedWord.clear();
    m_lastTypedDelim.clear();

    if (m_settings.showLayoutBadge && m_badge && m_settings.badgeVisibilityMode != 0) {
        QPoint anchor;
        queryCaretOrCursorAnchor(m_settings.badgePositionMode, anchor);
        m_badge->showLayout(currentForegroundLayoutCode(), anchor, false);
    }
}

void StereoSwitcherEngine::onHookBackspace() {
    m_lastTypingClock.restart();

    // 1. Отмена последнего исправления орфографии / автозамены по Backspace (в течение 5.5 сек)
    if (m_settings.undoSpellingOnBackspace &&
        (m_lastCorrectionKind == 2 || m_lastCorrectionKind == 3) &&
        !m_lastUndoOriginal.isEmpty() && !m_lastUndoReplaced.isEmpty() &&
        m_lastUndoClock.isValid() && m_lastUndoClock.elapsed() < 5500 &&
        m_currentWord.isEmpty()) {
        const QString orig = m_lastUndoOriginal;
        const QString repl = m_lastUndoReplaced;
        const QString delim = m_lastUndoDelim;
        m_lastUndoOriginal.clear();
        m_lastUndoReplaced.clear();
        m_lastUndoDelim.clear();
        m_lastCorrectionKind = 0;

        // Backspace уже стёр 1 символ (пробел или последнюю букву), стираем остаток исправленного слова
        const int eraseRemain = qMax(0, repl.size() + (delim.isEmpty() ? 0 : 1) - 1);
        replaceTypedWordInPlace(eraseRemain, orig + delim);
        m_lastTypedWord = orig;
        m_lastTypedDelim = delim;
        m_lastActionSummary = QString("↺ Отмена орфографии: %1 → %2").arg(repl, orig);
        emit actionLogged(m_lastActionSummary);
        playSoundEvent(SwitcherSoundEvent::Undo);
        if (m_settings.showLayoutBadge && m_badge) {
            QPoint anchor;
            queryCaretOrCursorAnchor(m_settings.badgePositionMode, anchor);
            m_badge->showLayout(currentForegroundLayoutCode(), anchor, true, "↺", QColor("#F59E0B"));
        }
        return;
    }

    // 2. Если пользователь нажал Backspace сразу после автопереключения (< 3.5 сек) — запоминаем слово как исключение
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

void StereoSwitcherEngine::undoLastCorrection() {
    if (m_lastUndoOriginal.isEmpty() || m_lastUndoReplaced.isEmpty()) return;
    const QString orig = m_lastUndoOriginal;
    const QString repl = m_lastUndoReplaced;
    const QString delim = m_lastUndoDelim;
    m_lastUndoOriginal.clear();
    m_lastUndoReplaced.clear();
    m_lastUndoDelim.clear();
    m_lastCorrectionKind = 0;

    const int eraseN = repl.size() + (delim.isEmpty() ? 0 : 1);
    replaceTypedWordInPlace(eraseN, orig + delim);
    m_lastTypedWord = orig;
    m_lastActionSummary = QString("↺ Отмена исправления: %1 → %2").arg(repl, orig);
    emit actionLogged(m_lastActionSummary);
    playSoundEvent(SwitcherSoundEvent::Undo);
    if (m_settings.showLayoutBadge && m_badge) {
        QPoint anchor;
        queryCaretOrCursorAnchor(m_settings.badgePositionMode, anchor);
        m_badge->showLayout(currentForegroundLayoutCode(), anchor, true, "↺", QColor("#F59E0B"));
    }
}

void StereoSwitcherEngine::onHookResetWord() {
    m_currentWord.clear();
    m_lastTypedWord.clear();
    m_lastTypedDelim.clear();
}

void StereoSwitcherEngine::onHookDelimiter(wchar_t delimCh, quint32 /*vk*/) {
    const QString word = m_currentWord;
    m_currentWord.clear();
    if (word.isEmpty() || isCurrentFocusPasswordField() || isCurrentWindowExcluded()) return;

    const QString delim = (delimCh != 0) ? QString(QChar(delimCh)) : QString();
    m_lastTypedWord = word;
    m_lastTypedDelim = delim;
    m_lastTypedClock.restart();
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
            m_lastCorrectionKind = 3;
            m_lastUndoOriginal = word;
            m_lastUndoReplaced = customTo;
            m_lastUndoDelim = delim;
            m_lastUndoClock.restart();
            m_lastActionSummary = QString("Автозамена: %1 → %2").arg(word, customTo);
            emit actionLogged(m_lastActionSummary);
            playSoundEvent(SwitcherSoundEvent::SpellFix);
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
            m_lastTypedWord = fixed;
            replaceTypedWordInPlace(eraseN, fixed + delim);
            ++m_switchesCount;
            m_lastActionSummary = QString("Регистр: %1 → %2").arg(word, fixed);
            emit actionLogged(m_lastActionSummary);
            return;
        }
    }

    // 4. Автоисправление опечаток по системному словарю Windows 11 (ISpellChecker)
    if (m_settings.autoFixSpellingOnSpace && word.size() >= 4) {
        int ru = 0, en = 0, other = 0;
        for (QChar c : word) {
            if (isRussianLetter(c)) ++ru;
            else if (isLatinLetter(c)) ++en;
            else ++other;
        }
        // Не трогаем слова с цифрами/символами и имена собственные с заглавной (чтобы не портить фамилии/бренды)
        if (other == 0 && !word[0].isUpper() && ((ru >= 4 && en == 0) || (en >= 4 && ru == 0))) {
            const QString lang = (ru > 0) ? QStringLiteral("ru-RU") : QStringLiteral("en-US");
            bool hadErr = false;
            const QString sug = WinSpellBridge::instance().suggestBest(word, lang, &hadErr);
            if (hadErr && !sug.isEmpty() && sug != word && !sug.contains(' ') &&
                simpleEditDistance(word, sug) <= 2) {
                const int eraseN = word.size() + (delim.isEmpty() ? 0 : 1);
                m_lastTypedWord = sug;
                m_lastConvertedOriginal = word;
                m_lastConvertedResult = sug;
                m_lastConvertedDelim = delim;
                m_lastConvertClock.restart();
                m_lastCorrectionKind = 2;
                m_lastUndoOriginal = word;
                m_lastUndoReplaced = sug;
                m_lastUndoDelim = delim;
                m_lastUndoClock.restart();
                replaceTypedWordInPlace(eraseN, sug + delim);
                ++m_switchesCount;
                m_lastActionSummary = QString("Орфография (Win11): %1 → %2 (Backspace — отмена)").arg(word, sug);
                emit actionLogged(m_lastActionSummary);
                playSoundEvent(SwitcherSoundEvent::SpellFix);
                if (m_settings.showLayoutBadge && m_badge) {
                    QPoint anchor;
                    queryCaretOrCursorAnchor(m_settings.badgePositionMode, anchor);
                    m_badge->showLayout(currentForegroundLayoutCode(), anchor, true, "✓", QColor("#24D37F"));
                }
            }
        }
    }
}

void StereoSwitcherEngine::onHookSingleShift() {
    if (!m_settings.singleShiftSwitch) return;
    if (m_settings.doubleShiftConvert && m_singleShiftTimer) {
        // Ждём 280 мс на случай если это Double Shift — чтобы не сбивать Double Shift!
        m_singleShiftTimer->start();
    } else {
        switchForegroundLayout();
    }
}

void StereoSwitcherEngine::onHookDoubleShift() {
    if (m_singleShiftTimer && m_singleShiftTimer->isActive()) {
        m_singleShiftTimer->stop();
    }
    if (!m_settings.doubleShiftConvert) return;
    playSoundEvent(SwitcherSoundEvent::DoubleShift);
    convertLastWordOrSelection();
}

void StereoSwitcherEngine::onHookDoubleCtrl() {
    if (!m_settings.doubleCtrlTranslateRu) return;
    translateSelectionOrDictationToRuAsync();
}

void StereoSwitcherEngine::translateSelectionOrDictationToRuAsync() {
    if (m_injecting.load()) return;
    m_injecting.store(true);
    const QPoint cursorPos = QCursor::pos();
    QPointer<StereoSwitcherEngine> selfPtr = this;

    const bool hasRecentEnDict = m_talkEngine && m_talkEngine->hadRecentEnDictation(180);
    const QString recentDictRu = hasRecentEnDict ? m_talkEngine->lastDictatedRu() : QString();
    const QString recentDictEn = hasRecentEnDict ? m_talkEngine->lastDictatedEn() : QString();

    SelectionTranslator::suppressClipboardNotificationsForMs(550);
    playSoundEvent(SwitcherSoundEvent::DoubleCtrlTranslate);

    std::thread([selfPtr, cursorPos, hasRecentEnDict, recentDictRu, recentDictEn]() {
        releaseModifiersIfPressed();
        Sleep(25);
        QString oldClip;
        const bool hadOld = readClipUnicode(oldClip);
        const DWORD seqBefore = GetClipboardSequenceNumber();

        SelectionTranslator::suppressClipboardNotificationsForMs(550);
        sendCtrlKey('C');

        QString captured;
        for (int i = 0; i < 16; ++i) {
            Sleep(14);
            if (GetClipboardSequenceNumber() != seqBefore) {
                readClipUnicode(captured);
                break;
            }
        }

        // Если ничего не выделено, но в диктовке StereoTalk был включён перевод на английский —
        // переводим последнюю английскую диктовку обратно на русский!
        QString textToTranslate = captured.trimmed();
        bool replaceDictationInPlace = false;
        if (textToTranslate.isEmpty() && hasRecentEnDict && !recentDictEn.isEmpty()) {
            textToTranslate = recentDictEn;
            replaceDictationInPlace = true;
        } else if (textToTranslate.isEmpty() && hadOld && !oldClip.trimmed().isEmpty()) {
            textToTranslate = oldClip.trimmed();
        }

        if (hadOld) {
            Sleep(25);
            SelectionTranslator::suppressClipboardNotificationsForMs(350);
            writeClipUnicode(oldClip);
        }

        if (replaceDictationInPlace && !recentDictRu.isEmpty()) {
            // Мгновенно подставляем русскую версию последней диктовки и показываем в переводчике
            QMetaObject::invokeMethod(qApp, [selfPtr, recentDictEn, recentDictRu, cursorPos]() {
                if (!selfPtr) return;
                selfPtr->m_injecting.store(false);
                selfPtr->m_lastActionSummary = QString("Ctrl×2 Диктовка → RU: %1").arg(recentDictRu.left(42));
                emit selfPtr->actionLogged(selfPtr->m_lastActionSummary);
                if (selfPtr->m_settings.showLayoutBadge && selfPtr->m_badge) {
                    selfPtr->m_badge->showLayout("RU", cursorPos, true, "RU", QColor("#38BDF8"));
                }
                emit selfPtr->doubleCtrlTranslateToRu(recentDictEn, cursorPos);
            }, Qt::QueuedConnection);
            return;
        }

        QMetaObject::invokeMethod(qApp, [selfPtr, textToTranslate, cursorPos]() {
            if (!selfPtr) return;
            selfPtr->m_injecting.store(false);
            if (textToTranslate.isEmpty()) return;
            selfPtr->m_lastActionSummary = QString("Ctrl×2 Перевод на RU (%1 симв.)").arg(textToTranslate.size());
            emit selfPtr->actionLogged(selfPtr->m_lastActionSummary);
            if (selfPtr->m_settings.showLayoutBadge && selfPtr->m_badge) {
                selfPtr->m_badge->showLayout("RU", cursorPos, true, "RU", QColor("#38BDF8"));
            }
            emit selfPtr->doubleCtrlTranslateToRu(textToTranslate, cursorPos);
        }, Qt::QueuedConnection);
    }).detach();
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
    if (!m_settings.aiHotkeyEnabled) return;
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
        m_lastTypedWord = conv;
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

    // Если m_currentWord пуст: сначала проверяем выделение; если выделения нет — конвертируем последнее слово до пробела!
    const QString fallbackWord = m_lastTypedWord;
    const QString fallbackDelim = m_lastTypedDelim;
    const bool hasFreshLast = !fallbackWord.isEmpty() && m_lastTypedClock.elapsed() < 15000;

    QPointer<StereoSwitcherEngine> selfPtr = this;
    m_injecting.store(true);
    SelectionTranslator::suppressClipboardNotificationsForMs(450);

    std::thread([selfPtr, fallbackWord, fallbackDelim, hasFreshLast]() {
        QString oldClip;
        const bool hadOld = readClipUnicode(oldClip);
        const DWORD seqBefore = GetClipboardSequenceNumber();
        sendCtrlKey('C');
        QString selected;
        bool changed = false;
        for (int i = 0; i < 10; ++i) {
            Sleep(14);
            if (GetClipboardSequenceNumber() != seqBefore) { changed = true; break; }
        }
        if (changed) readClipUnicode(selected);

        if (!selected.isEmpty()) {
            const QString conv = StereoSwitcherEngine::convertLayoutSmart(selected);
            SelectionTranslator::suppressClipboardNotificationsForMs(450);
            writeClipUnicode(conv);
            Sleep(20);
            sendCtrlKey('V');
            Sleep(65);
            if (hadOld) {
                SelectionTranslator::suppressClipboardNotificationsForMs(300);
                writeClipUnicode(oldClip);
            }
            const QString targetLang = (StereoSwitcherEngine::convertEnToRu(selected) == conv)
                ? QStringLiteral("RU") : QStringLiteral("EN");
            QMetaObject::invokeMethod(qApp, [selfPtr, conv, targetLang]() {
                if (!selfPtr) return;
                selfPtr->m_injecting.store(false);
                requestLayoutSwitch(GetForegroundWindow(), targetLang);
                ++selfPtr->m_switchesCount;
                selfPtr->m_lastActionSummary = QString("Double Shift (выделение) ⇄ %1").arg(targetLang);
                emit selfPtr->actionLogged(selfPtr->m_lastActionSummary);
                selfPtr->playSwitchCue(false);
                if (selfPtr->m_settings.showLayoutBadge && selfPtr->m_badge) {
                    QPoint anchor;
                    queryCaretOrCursorAnchor(selfPtr->m_settings.badgePositionMode, anchor);
                    selfPtr->m_badge->showLayout(targetLang, anchor, true, "⇄", QColor("#38BDF8"));
                }
            }, Qt::QueuedConnection);
            return;
        }

        if (hadOld) {
            SelectionTranslator::suppressClipboardNotificationsForMs(250);
            writeClipUnicode(oldClip);
        }

        // Выделения нет -> конвертируем последнее набранное слово (до пробела)
        QMetaObject::invokeMethod(qApp, [selfPtr, fallbackWord, fallbackDelim, hasFreshLast]() {
            if (!selfPtr) return;
            selfPtr->m_injecting.store(false);
            if (!hasFreshLast) return;
            const QString conv = StereoSwitcherEngine::convertLayoutSmart(fallbackWord);
            const QString targetLang = (StereoSwitcherEngine::convertEnToRu(fallbackWord) == conv)
                ? QStringLiteral("RU") : QStringLiteral("EN");
            selfPtr->m_lastTypedWord = conv;
            selfPtr->m_lastTypedClock.restart();
            selfPtr->replaceTypedWordInPlace(fallbackWord.size() + fallbackDelim.size(), conv + fallbackDelim, targetLang);
            ++selfPtr->m_switchesCount;
            selfPtr->m_lastActionSummary = QString("Double Shift: %1 → %2").arg(fallbackWord, conv);
            emit selfPtr->actionLogged(selfPtr->m_lastActionSummary);
            selfPtr->playSwitchCue(false);
            if (selfPtr->m_settings.showLayoutBadge && selfPtr->m_badge) {
                QPoint anchor;
                queryCaretOrCursorAnchor(selfPtr->m_settings.badgePositionMode, anchor);
                selfPtr->m_badge->showLayout(targetLang, anchor, true, "⇄", QColor("#38BDF8"));
            }
        }, Qt::QueuedConnection);
    }).detach();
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

        // 1. Сначала мгновенная проверка официальным словарём Windows 11 (ISpellChecker: ru-RU / en-US)
        int winFixedCount = 0;
        QString winFixed = StereoSwitcherEngine::correctTextWithWindowsSpellChecker(srcText, &winFixedCount);
        QString fixed = winFixed;
        QString provider = "Словарь Windows 11";

        // 2. Если включён ИИ-корректор StereoTalk и текст длиннее 1 слова — улучшаем пунктуацию/стиль через ИИ
        const bool wantAi = (selfPtr && selfPtr->m_settings.aiAssistEnabled && srcText.contains(' '));
        if (wantAi) {
            const QString sysPrompt =
                "Ты корректор орфографии и пунктуации Stereo Switcher (StereoTalk). "
                "Исправь орфографические, грамматические ошибки, опечатки и пунктуацию, сохранив точный смысл и язык автора. "
                "Верни ТОЛЬКО исправленный текст без пояснений, без кавычек и без комментариев.";
            bool usedLlm = false;
            QString aiProv;
            QString aiRes = AiAssistant::ask(sysPrompt, winFixed, &usedLlm, &aiProv).trimmed();
            // Защита от галлюцинаций/отказов: принимаем ответ ИИ только если он адекватной длины
            if (usedLlm && !aiRes.isEmpty() && aiRes.size() <= winFixed.size() * 2 + 40 &&
                !aiRes.startsWith("Извините") && !aiRes.startsWith("Sorry")) {
                fixed = aiRes;
                provider = aiProv.isEmpty() ? "StereoTalk ИИ" : ("Win11 + " + aiProv);
            }
        }

        if (fixed.isEmpty()) fixed = srcText;

        bool replaced = false;
        if (!fixed.isEmpty() && preCapturedText.isEmpty()) {
            if (selfPtr) selfPtr->m_injecting.store(true);
            SelectionTranslator::suppressClipboardNotificationsForMs(450);
            writeClipUnicode(fixed);
            Sleep(25);
            sendCtrlKey('V');
            Sleep(70);
            if (hadOld) {
                SelectionTranslator::suppressClipboardNotificationsForMs(300);
                writeClipUnicode(oldClip);
            }
            if (selfPtr) selfPtr->m_injecting.store(false);
            replaced = true;
        } else if (hadOld && preCapturedText.isEmpty()) {
            SelectionTranslator::suppressClipboardNotificationsForMs(250);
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

            static bool s_ctrlDown = false;
            static bool s_otherKeySinceCtrl = false;
            static ULONGLONG s_lastCtrlTapMs = 0;

            if (vk == VK_LCONTROL || vk == VK_RCONTROL) {
                if (isKeyDown) {
                    if (!s_ctrlDown) {
                        s_ctrlDown = true;
                        s_otherKeySinceCtrl = false;
                    }
                } else if (isKeyUp) {
                    s_ctrlDown = false;
                    if (!s_otherKeySinceCtrl) {
                        const ULONGLONG now = GetTickCount64();
                        if (now - s_lastCtrlTapMs <= 380) {
                            s_lastCtrlTapMs = 0;
                            if (s_instance->m_settings.doubleCtrlTranslateRu) {
                                QMetaObject::invokeMethod(s_instance, &StereoSwitcherEngine::onHookDoubleCtrl, Qt::QueuedConnection);
                            }
                        } else {
                            s_lastCtrlTapMs = now;
                        }
                    }
                }
            } else if (vk == VK_LSHIFT || vk == VK_RSHIFT) {
                if (s_ctrlDown) s_otherKeySinceCtrl = true;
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
                if (s_ctrlDown) s_otherKeySinceCtrl = true;

                const bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
                const bool alt  = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
                const bool win  = ((GetAsyncKeyState(VK_LWIN) & 0x8000) != 0) || ((GetAsyncKeyState(VK_RWIN) & 0x8000) != 0);

                // Настраиваемая горячая клавиша проверки орфографии (по умолчанию Alt+Shift+F)
                const bool shiftNow = s_lShiftDown || s_rShiftDown || ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0);
                if (vk == s_instance->m_spellHotkeyVk.load() &&
                    ctrl == s_instance->m_spellHotkeyCtrl.load() &&
                    alt == s_instance->m_spellHotkeyAlt.load() &&
                    shiftNow == s_instance->m_spellHotkeyShift.load()) {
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
