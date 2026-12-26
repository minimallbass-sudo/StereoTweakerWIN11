#include "StereoTreeWidget.h"
#include "AppLogger.h"

#include <windows.h>
#include <shellapi.h>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QSplitter>
#include <QTreeWidget>
#include <QTableWidget>
#include <QHeaderView>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QProgressBar>
#include <QTabWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QDir>
#include <QMenu>
#include <QMessageBox>
#include <QDesktopServices>
#include <QClipboard>
#include <QApplication>
#include <QGuiApplication>
#include <QPainter>
#include <QMouseEvent>
#include <QToolTip>
#include <QStyledItemDelegate>
#include <QDateTime>
#include <QTextStream>
#include <QFile>
#include <QProcess>
#include <QPointer>
#include <QFrame>
#include <QPlainTextEdit>
#include <QLineEdit>
#include <QMovie>
#include <QFileIconProvider>
#include <QConicalGradient>
#include <QRadialGradient>
#include <cmath>
#include <algorithm>
#include <thread>
#include <mutex>

namespace {

QString formatBytesRu(quint64 bytes) {
    constexpr double KB = 1024.0;
    constexpr double MB = KB * 1024.0;
    constexpr double GB = MB * 1024.0;
    constexpr double TB = GB * 1024.0;
    if (bytes >= static_cast<quint64>(TB)) return QString("%1 ТБ").arg(bytes / TB, 0, 'f', 2);
    if (bytes >= static_cast<quint64>(GB)) return QString("%1 ГБ").arg(bytes / GB, 0, 'f', 2);
    if (bytes >= static_cast<quint64>(MB)) return QString("%1 МБ").arg(bytes / MB, 0, 'f', 1);
    if (bytes >= static_cast<quint64>(KB)) return QString("%1 КБ").arg(bytes / KB, 0, 'f', 0);
    return QString("%1 Б").arg(bytes);
}

int classifyExtension(const QString& extLower) {
    // 0=Видео, 1=Архивы/ISO, 2=Программы/Игры, 3=Фото/Графика, 4=Аудио, 5=Документы, 6=Прочее
    if (extLower == "mp4" || extLower == "mkv" || extLower == "avi" || extLower == "mov" ||
        extLower == "webm" || extLower == "wmv" || extLower == "flv" || extLower == "m4v" || extLower == "ts") return 0;
    if (extLower == "zip" || extLower == "rar" || extLower == "7z" || extLower == "iso" ||
        extLower == "img" || extLower == "tar" || extLower == "gz" || extLower == "cab" || extLower == "wim" || extLower == "esd") return 1;
    if (extLower == "exe" || extLower == "msi" || extLower == "dll" || extLower == "pak" ||
        extLower == "vpk" || extLower == "bin" || extLower == "dat" || extLower == "appx" || extLower == "msix") return 2;
    if (extLower == "jpg" || extLower == "jpeg" || extLower == "png" || extLower == "webp" ||
        extLower == "gif" || extLower == "bmp" || extLower == "psd" || extLower == "svg" || extLower == "raw" || extLower == "heic") return 3;
    if (extLower == "mp3" || extLower == "wav" || extLower == "flac" || extLower == "ogg" ||
        extLower == "m4a" || extLower == "aac" || extLower == "wma") return 4;
    if (extLower == "pdf" || extLower == "doc" || extLower == "docx" || extLower == "xls" ||
        extLower == "xlsx" || extLower == "ppt" || extLower == "pptx" || extLower == "txt" || extLower == "md" || extLower == "csv") return 5;
    return 6;
}

class TreeSizeBarDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& idx) const override {
        QStyledItemDelegate::paint(p, opt, idx);
        if (idx.column() != 1) return;
        const double pct = idx.data(Qt::UserRole + 2).toDouble();
        if (pct <= 0.0) return;
        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);
        const QRectF r = QRectF(opt.rect).adjusted(4, opt.rect.height() - 6, -4, -2);
        p->setPen(Qt::NoPen);
        p->setBrush(QColor(255, 255, 255, 22));
        p->drawRoundedRect(r, 2, 2);
        QColor barCol = (pct >= 50.0) ? QColor("#FF6B81") : (pct >= 20.0 ? QColor("#F59E0B") : QColor("#38BDF8"));
        QRectF fill(r.left(), r.top(), r.width() * qBound(0.02, pct / 100.0, 1.0), r.height());
        p->setBrush(barCol);
        p->drawRoundedRect(fill, 2, 2);
        p->restore();
    }
};

class TreeSizeNumericItem : public QTreeWidgetItem {
public:
    using QTreeWidgetItem::QTreeWidgetItem;
    bool operator<(const QTreeWidgetItem& other) const override {
        const int col = treeWidget() ? treeWidget()->sortColumn() : 1;
        if (col == 1 || col == 2 || col == 3 || col == 4) {
            return data(col, Qt::UserRole + 1).toULongLong() < other.data(col, Qt::UserRole + 1).toULongLong();
        }
        return QTreeWidgetItem::operator<(other);
    }
};

bool isProtectedDeleteRoot(const QString& path) {
    QString norm = QDir::cleanPath(path).toLower();
    if (norm.size() <= 3) return true; // C:/
    static const QStringList blocked = {
        "c:/windows", "c:/windows/system32", "c:/program files", "c:/program files (x86)",
        "c:/programdata", "c:/users"
    };
    return blocked.contains(norm);
}

bool sendPathToRecycleBin(const QString& path) {
    std::wstring w = QDir::toNativeSeparators(path).toStdWString();
    w.push_back(L'\0');
    w.push_back(L'\0');
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = w.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    return SHFileOperationW(&op) == 0;
}

struct ScanAccum {
    std::atomic_uint64_t filesScanned{0};
    std::atomic_uint64_t bytesScanned{0};
    quint64 catBytes[7]{};
    quint64 catCounts[7]{};
    QVector<StereoTreeBigFile> topFiles;

    void considerBigFile(const QString& path, const QString& name, quint64 sz, const QString& ext) {
        if (sz < 20ULL * 1024ULL * 1024ULL) return; // Топ-100 считаем от 20 МБ
        if (topFiles.size() < 120 || sz > topFiles.last().sizeBytes) {
            topFiles.append({path, name, sz, ext});
            if (topFiles.size() > 160) {
                std::sort(topFiles.begin(), topFiles.end(), [](const StereoTreeBigFile& a, const StereoTreeBigFile& b) {
                    return a.sizeBytes > b.sizeBytes;
                });
                topFiles.resize(100);
            }
        }
    }
};

std::shared_ptr<StereoTreeNode> scanDirectoryWin32(const QString& dirPath,
                                                   StereoTreeNode* parent,
                                                   std::atomic_bool& cancelFlag,
                                                   ScanAccum& accum,
                                                   int depth) {
    auto node = std::make_shared<StereoTreeNode>();
    node->fullPath = QDir::toNativeSeparators(dirPath);
    QFileInfo fi(dirPath);
    node->name = fi.fileName().isEmpty() ? node->fullPath : fi.fileName();
    node->isDir = true;
    node->parent = parent;

    QString searchStr = node->fullPath;
    if (!searchStr.endsWith('\\')) searchStr += '\\';
    std::wstring pattern = L"\\\\?\\" + searchStr.toStdWString() + L"*";

    WIN32_FIND_DATAW fd{};
    HANDLE hFind = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd,
                                    FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (hFind == INVALID_HANDLE_VALUE) {
        return node;
    }

    do {
        if (cancelFlag.load()) break;
        const wchar_t* fn = fd.cFileName;
        if (fn[0] == L'.' && (fn[1] == L'\0' || (fn[1] == L'.' && fn[2] == L'\0'))) continue;

        const QString name = QString::fromWCharArray(fn);
        const QString childPath = searchStr + name;
        const bool isReparse = (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
        const bool isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;

        ULARGE_INTEGER ft{};
        ft.LowPart = fd.ftLastWriteTime.dwLowDateTime;
        ft.HighPart = fd.ftLastWriteTime.dwHighDateTime;
        const qint64 modMs = (ft.QuadPart > 116444736000000000ULL)
            ? static_cast<qint64>((ft.QuadPart - 116444736000000000ULL) / 10000ULL)
            : 0;

        if (isDir) {
            if (isReparse) continue; // Не уходим в Junction / Symlink
            auto sub = scanDirectoryWin32(childPath, node.get(), cancelFlag, accum, depth + 1);
            sub->lastModifiedMs = modMs;
            node->sizeBytes += sub->sizeBytes;
            node->fileCount += sub->fileCount;
            node->dirCount += 1 + sub->dirCount;
            if (depth < 6 || sub->sizeBytes >= 1024ULL * 1024ULL) {
                node->children.append(sub);
            }
        } else {
            ULARGE_INTEGER sz{};
            sz.LowPart = fd.nFileSizeLow;
            sz.HighPart = fd.nFileSizeHigh;
            const quint64 bytes = sz.QuadPart;
            node->sizeBytes += bytes;
            node->fileCount += 1;
            accum.filesScanned.fetch_add(1, std::memory_order_relaxed);
            accum.bytesScanned.fetch_add(bytes, std::memory_order_relaxed);

            const int dot = name.lastIndexOf('.');
            const QString ext = (dot >= 0) ? name.mid(dot + 1).toLower() : QString();
            const int cat = classifyExtension(ext);
            accum.catBytes[cat] += bytes;
            accum.catCounts[cat] += 1;
            accum.considerBigFile(childPath, name, bytes, ext);

            // Крупные файлы или файлы в верхних уровнях сохраняем как дочерние узлы для дерева и Treemap
            if (depth <= 4 || bytes >= 10ULL * 1024ULL * 1024ULL) {
                auto fnNode = std::make_shared<StereoTreeNode>();
                fnNode->name = name;
                fnNode->fullPath = childPath;
                fnNode->sizeBytes = bytes;
                fnNode->fileCount = 1;
                fnNode->isDir = false;
                fnNode->lastModifiedMs = modMs;
                fnNode->parent = node.get();
                node->children.append(fnNode);
            }
        }
    } while (FindNextFileW(hFind, &fd));

    FindClose(hFind);

    std::sort(node->children.begin(), node->children.end(),
              [](const std::shared_ptr<StereoTreeNode>& a, const std::shared_ptr<StereoTreeNode>& b) {
                  return a->sizeBytes > b->sizeBytes;
              });
    return node;
}

} // namespace

// ============================================================
// StereoTreemapWidget — интерактивная карта блоков
// ============================================================
StereoTreemapWidget::StereoTreemapWidget(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setMinimumHeight(210);
}

void StereoTreemapWidget::setNode(StereoTreeNode* node) {
    m_root = node;
    m_hoverIdx = -1;
    rebuildTiles();
    update();
}

void StereoTreemapWidget::rebuildTiles() {
    m_tiles.clear();
    if (!m_root || m_root->children.isEmpty() || m_root->sizeBytes == 0) return;

    QVector<StereoTreeNode*> items;
    const int limit = qMin(40, m_root->children.size());
    quint64 sum = 0;
    for (int i = 0; i < limit; ++i) {
        if (m_root->children[i]->sizeBytes == 0) break;
        items.append(m_root->children[i].get());
        sum += m_root->children[i]->sizeBytes;
    }
    if (items.isEmpty() || sum == 0) return;
    layoutSlice(items, 0, items.size(), QRectF(4, 4, qMax(20, width() - 8), qMax(20, height() - 8)), sum, 0);
}

void StereoTreemapWidget::layoutSlice(const QVector<StereoTreeNode*>& items, int start, int end,
                                      const QRectF& bounds, quint64 totalBytes, int depth) {
    if (start >= end || totalBytes == 0 || bounds.width() < 4 || bounds.height() < 4) return;
    static const QColor palette[] = {
        QColor("#1D4ED8"), QColor("#0E7490"), QColor("#6D28D9"), QColor("#047857"),
        QColor("#B45309"), QColor("#BE185D"), QColor("#4338CA"), QColor("#0F766E")
    };
    if (end - start == 1) {
        StereoTreeNode* n = items[start];
        const double pct = m_root && m_root->sizeBytes > 0 ? (100.0 * n->sizeBytes / m_root->sizeBytes) : 0.0;
        QColor col = n->isDir ? palette[start % 8] : QColor("#334155");
        m_tiles.append({bounds.adjusted(1, 1, -1, -1), n, col, pct});
        return;
    }

    // Делим список пополам по весу (бинарный treemap — ровные пропорции)
    quint64 half = 0;
    int mid = start + 1;
    for (int i = start; i < end - 1; ++i) {
        half += items[i]->sizeBytes;
        mid = i + 1;
        if (half >= totalBytes / 2) break;
    }
    const double ratio = qBound(0.05, double(half) / double(totalBytes), 0.95);
    QRectF r1, r2;
    if (bounds.width() >= bounds.height()) {
        const qreal w1 = bounds.width() * ratio;
        r1 = QRectF(bounds.left(), bounds.top(), w1, bounds.height());
        r2 = QRectF(bounds.left() + w1, bounds.top(), bounds.width() - w1, bounds.height());
    } else {
        const qreal h1 = bounds.height() * ratio;
        r1 = QRectF(bounds.left(), bounds.top(), bounds.width(), h1);
        r2 = QRectF(bounds.left(), bounds.top() + h1, bounds.width(), bounds.height() - h1);
    }
    layoutSlice(items, start, mid, r1, half, depth + 1);
    layoutSlice(items, mid, end, r2, totalBytes - half, depth + 1);
}

void StereoTreemapWidget::paintEvent(QPaintEvent*) {
    if (m_root && m_tiles.isEmpty() && width() > 20 && height() > 20) rebuildTiles();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(rect(), QColor(12, 18, 30, 220));

    if (m_tiles.isEmpty()) {
        p.setPen(QColor(148, 163, 184));
        p.drawText(rect(), Qt::AlignCenter, "Выберите диск и нажмите «Сканировать» — здесь появится карта блоков Stereo Tree");
        return;
    }

    for (int i = 0; i < m_tiles.size(); ++i) {
        const auto& t = m_tiles[i];
        const bool hov = (i == m_hoverIdx);
        QColor fill = hov ? t.color.lighter(128) : t.color;
        p.setBrush(fill);
        p.setPen(QPen(hov ? QColor("#FFFFFF") : QColor(10, 16, 28, 210), hov ? 1.8 : 1.0));
        p.drawRoundedRect(t.rect, 4, 4);

        if (t.rect.width() > 52 && t.rect.height() > 26) {
            p.setPen(QColor("#F8FAFC"));
            QFont f("Segoe UI", 8, QFont::Bold);
            f.setPixelSize(11);
            p.setFont(f);
            QFontMetrics fm(f);
            const QString nm = fm.elidedText(t.node->name, Qt::ElideRight, int(t.rect.width() - 8));
            if (t.rect.height() > 42) {
                p.drawText(t.rect.adjusted(5, 4, -5, -18), Qt::AlignLeft | Qt::AlignTop, nm);
                QFont f2("Segoe UI", 8);
                f2.setPixelSize(10);
                p.setFont(f2);
                p.setPen(QColor(226, 238, 255, 220));
                p.drawText(t.rect.adjusted(5, 20, -5, -4), Qt::AlignLeft | Qt::AlignTop,
                           QString("%1 (%2%)").arg(formatBytesRu(t.node->sizeBytes)).arg(t.pct, 0, 'f', 1));
            } else {
                p.drawText(t.rect.adjusted(4, 2, -4, -2), Qt::AlignCenter, nm);
            }
        }
    }
}

void StereoTreemapWidget::mouseMoveEvent(QMouseEvent* event) {
    int found = -1;
    for (int i = 0; i < m_tiles.size(); ++i) {
        if (m_tiles[i].rect.contains(event->position())) { found = i; break; }
    }
    if (found != m_hoverIdx) {
        m_hoverIdx = found;
        update();
    }
    if (found >= 0) {
        const auto& t = m_tiles[found];
        QToolTip::showText(event->globalPosition().toPoint(),
                           QString("%1\nРазмер: %2 (%3%)\nФайлов: %4")
                               .arg(t.node->fullPath, formatBytesRu(t.node->sizeBytes))
                               .arg(t.pct, 0, 'f', 1)
                               .arg(t.node->fileCount),
                           this);
    }
}

void StereoTreemapWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && m_hoverIdx >= 0 && m_hoverIdx < m_tiles.size()) {
        emit nodeClicked(m_tiles[m_hoverIdx].node);
    }
}

void StereoTreemapWidget::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && m_hoverIdx >= 0 && m_hoverIdx < m_tiles.size()) {
        StereoTreeNode* n = m_tiles[m_hoverIdx].node;
        if (n && n->isDir) {
            setNode(n);
            emit nodeDoubleClicked(n);
        }
    }
}

void StereoTreemapWidget::leaveEvent(QEvent*) {
    m_hoverIdx = -1;
    update();
}

// ============================================================
// StereoTreeScanOrb — красивая круглая анимированная кнопка «Сканировать»
// ============================================================
StereoTreeScanOrb::StereoTreeScanOrb(QWidget* parent) : QAbstractButton(parent) {
    setFixedSize(56, 56);
    setCursor(Qt::PointingHandCursor);
    setToolTip("Нажмите, чтобы запустить или остановить сканирование диска");

    m_animTimer = new QTimer(this);
    m_animTimer->setInterval(24);
    connect(m_animTimer, &QTimer::timeout, this, [this]() {
        m_angle = std::fmod(m_angle + (m_scanning ? 6.5 : (m_hovered ? 2.6 : 1.0)), 360.0);
        m_pulse = std::fmod(m_pulse + (m_scanning ? 0.14 : 0.07), 6.28318);
        update();
    });
    m_animTimer->start();
}

void StereoTreeScanOrb::setScanning(bool scanning) {
    m_scanning = scanning;
    setToolTip(scanning ? "Нажмите, чтобы остановить сканирование" : "Нажмите, чтобы запустить сканирование диска");
    update();
}

void StereoTreeScanOrb::enterEvent(QEnterEvent* event) {
    m_hovered = true;
    QAbstractButton::enterEvent(event);
    update();
}

void StereoTreeScanOrb::leaveEvent(QEvent* event) {
    m_hovered = false;
    QAbstractButton::leaveEvent(event);
    update();
}

void StereoTreeScanOrb::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPointF c = rect().center();
    qreal r = 23.0;

    qreal glowAlpha = (m_scanning ? 125 : (m_hovered ? 95 : 52)) + std::sin(m_pulse) * 20.0;
    QRadialGradient glow(c, r + 5.0);
    glow.setColorAt(0.5, m_scanning ? QColor(108, 203, 95, static_cast<int>(glowAlpha))
                                    : QColor(96, 205, 255, static_cast<int>(glowAlpha)));
    glow.setColorAt(1.0, QColor(96, 205, 255, 0));
    p.setBrush(glow);
    p.setPen(Qt::NoPen);
    p.drawEllipse(c, r + 5.0, r + 5.0);

    QConicalGradient ring(c, m_angle);
    if (m_scanning) {
        ring.setColorAt(0.0, QColor("#6CCB5F"));
        ring.setColorAt(0.45, QColor("#38BDF8"));
        ring.setColorAt(0.85, QColor("#FF6E7D"));
        ring.setColorAt(1.0, QColor("#6CCB5F"));
    } else {
        ring.setColorAt(0.0, QColor("#38BDF8"));
        ring.setColorAt(0.5, QColor("#A78BFA"));
        ring.setColorAt(1.0, QColor("#38BDF8"));
    }
    p.setPen(QPen(QBrush(ring), m_scanning ? 3.2 : 2.4));
    p.setBrush(m_scanning ? QColor("#122620") : QColor("#111B2B"));
    p.drawEllipse(c, r - 2.0, r - 2.0);

    QFont f("Segoe UI", 14, QFont::Bold);
    p.setFont(f);
    p.setPen(m_scanning ? QColor("#FF99A4") : QColor("#60CDFF"));
    p.drawText(QRectF(c.x() - 18, c.y() - 15, 36, 22), Qt::AlignCenter, m_scanning ? "⏹" : "▶");
    QFont f2("Segoe UI", 7, QFont::Bold);
    p.setFont(f2);
    p.setPen(QColor("#E2E8F0"));
    p.drawText(QRectF(c.x() - 20, c.y() + 6, 40, 12), Qt::AlignCenter, m_scanning ? "СТОП" : "СКАН");
}

// ============================================================
// StereoTreeWidget — главный интерфейс Stereo Tree
// ============================================================
StereoTreeWidget::StereoTreeWidget(QWidget* parent) : QWidget(parent) {
    setupUi();
    refreshDrivesCombo();
}

StereoTreeWidget::~StereoTreeWidget() {
    stopScan();
    if (m_prevMovie) { m_prevMovie->stop(); delete m_prevMovie; m_prevMovie = nullptr; }
}

void StereoTreeWidget::setupUi() {
    setStyleSheet("background: transparent;");
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 4, 0, 0);
    root->setSpacing(8);

    // Верхняя панель управления с круглой анимированной кнопкой Сканировать и переключателем Второго окна
    auto* topCard = new QFrame(this);
    topCard->setStyleSheet("QFrame{background:rgba(255,255,255,0.045);border:1px solid rgba(56,189,248,0.22);border-radius:10px;}QLabel{border:none;background:transparent;}");
    auto* tl = new QHBoxLayout(topCard);
    tl->setContentsMargins(12, 6, 12, 6);
    tl->setSpacing(10);

    m_scanOrb = new StereoTreeScanOrb(topCard);

    auto* titleLbl = new QLabel("🌳 Stereo Tree", topCard);
    titleLbl->setStyleSheet("color:#60CDFF;font-size:14px;font-weight:700;");
    m_driveCombo = new QComboBox(topCard);
    m_driveCombo->setMinimumWidth(220);
    m_driveCombo->setStyleSheet("QComboBox{background:rgba(12,18,30,0.85);color:#fff;border:1px solid rgba(96,205,255,0.35);border-radius:7px;padding:5px 10px;font-size:12px;}");

    const QString btnSub = "QPushButton{background:rgba(255,255,255,0.08);color:#E2E8F0;border:1px solid rgba(255,255,255,0.16);border-radius:7px;padding:6px 11px;font-size:12px;font-weight:600;}QPushButton:hover{background:rgba(96,205,255,0.22);color:#fff;}";
    m_browseBtn = new QPushButton("📂 Папка…", topCard);
    m_browseBtn->setCursor(Qt::PointingHandCursor);
    m_browseBtn->setStyleSheet(btnSub);

    m_dualPaneBtn = new QPushButton("🪟 Второе окно", topCard);
    m_dualPaneBtn->setCheckable(true);
    m_dualPaneBtn->setCursor(Qt::PointingHandCursor);
    m_dualPaneBtn->setToolTip("Открыть вторую панель файлов (как двухпанельный файловый менеджер) для копирования и перемещения");
    m_dualPaneBtn->setStyleSheet(
        "QPushButton{background:rgba(180,160,255,0.16);color:#E9D5FF;border:1px solid rgba(180,160,255,0.40);border-radius:7px;padding:6px 11px;font-size:12px;font-weight:600;}"
        "QPushButton:checked{background:rgba(180,160,255,0.35);color:#FFFFFF;border-color:#C084FC;}"
        "QPushButton:hover{background:rgba(180,160,255,0.28);}"
    );

    m_exportBtn = new QPushButton("📄 CSV", topCard);
    m_exportBtn->setCursor(Qt::PointingHandCursor);
    m_exportBtn->setStyleSheet(btnSub);

    tl->addWidget(m_scanOrb);
    tl->addWidget(titleLbl);
    tl->addWidget(m_driveCombo, 1);
    tl->addWidget(m_browseBtn);
    tl->addWidget(m_dualPaneBtn);
    tl->addWidget(m_exportBtn);
    root->addWidget(topCard);

    // Прогресс и сводка
    auto* progRow = new QHBoxLayout();
    m_progressBar = new QProgressBar(this);
    m_progressBar->setRange(0, 0);
    m_progressBar->setMaximumHeight(5);
    m_progressBar->setVisible(false);
    m_progressBar->setStyleSheet("QProgressBar{background:rgba(255,255,255,0.08);border:none;border-radius:2px;}QProgressBar::chunk{background:#60CDFF;border-radius:2px;}");
    m_statusLbl = new QLabel("Выберите диск и нажмите круглую кнопку «СКАН» — быстрый анализ как в TreeSize.", this);
    m_statusLbl->setStyleSheet("color:rgba(255,255,255,0.75);font-size:11.5px;");
    m_summaryLbl = new QLabel(this);
    m_summaryLbl->setStyleSheet("color:#6CCB5F;font-size:11.5px;font-weight:700;");
    progRow->addWidget(m_statusLbl, 1);
    progRow->addWidget(m_summaryLbl);
    root->addLayout(progRow);
    root->addWidget(m_progressBar);

    // Главный сплиттер: [1) Дерево Stereo Tree] | [2) Второе окно (файловый менеджер, скрыто по умолчанию)] | [3) Предпросмотр и Карта справа]
    auto* split = new QSplitter(Qt::Horizontal, this);
    split->setHandleWidth(6);

    m_tree = new QTreeWidget(split);
    m_tree->setColumnCount(6);
    m_tree->setHeaderLabels({"Папка / Файл", "Размер", "%", "Файлов", "Папок", "Изменён"});
    m_tree->header()->setSectionResizeMode(QHeaderView::Interactive);
    m_tree->setColumnWidth(0, 260);
    m_tree->setColumnWidth(1, 118);
    m_tree->setColumnWidth(2, 54);
    m_tree->setColumnWidth(3, 66);
    m_tree->setColumnWidth(4, 58);
    m_tree->setColumnWidth(5, 102);
    m_tree->setSortingEnabled(true);
    m_tree->sortByColumn(1, Qt::DescendingOrder);
    m_tree->setItemDelegate(new TreeSizeBarDelegate(m_tree));
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tree->setStyleSheet(
        "QTreeWidget{background:rgba(12,18,30,0.78);color:#F1F5F9;border:1px solid rgba(255,255,255,0.12);border-radius:8px;font-size:12px;}"
        "QTreeWidget::item{height:24px;}"
        "QTreeWidget::item:selected{background:rgba(96,205,255,0.22);color:#FFFFFF;}"
        "QHeaderView::section{background:#161E2E;color:#94A3B8;border:none;border-bottom:1px solid rgba(255,255,255,0.1);padding:5px;font-weight:600;}"
    );
    split->addWidget(m_tree);

    // 2) Второе окно (двухпанельный файловый менеджер)
    m_secondPane = new QWidget(split);
    m_secondPane->setVisible(false);
    auto* spL = new QVBoxLayout(m_secondPane);
    spL->setContentsMargins(0, 0, 0, 0);
    spL->setSpacing(5);

    auto* spBar = new QHBoxLayout();
    spBar->setSpacing(4);
    auto* spUpBtn = new QPushButton("⬆", m_secondPane);
    spUpBtn->setFixedWidth(30);
    spUpBtn->setCursor(Qt::PointingHandCursor);
    spUpBtn->setStyleSheet(btnSub);
    m_secondPathEdit = new QLineEdit("C:\\", m_secondPane);
    m_secondPathEdit->setStyleSheet("QLineEdit{background:rgba(12,18,30,0.85);color:#FFFFFF;border:1px solid rgba(180,160,255,0.35);border-radius:6px;padding:4px 8px;font-size:11.5px;}");
    auto* spBrowseBtn = new QPushButton("📂", m_secondPane);
    spBrowseBtn->setFixedWidth(32);
    spBrowseBtn->setCursor(Qt::PointingHandCursor);
    spBrowseBtn->setStyleSheet(btnSub);
    spBar->addWidget(spUpBtn);
    spBar->addWidget(m_secondPathEdit, 1);
    spBar->addWidget(spBrowseBtn);
    spL->addLayout(spBar);

    auto* spTransferRow = new QHBoxLayout();
    spTransferRow->setSpacing(4);
    auto* copyTo2Btn = new QPushButton("📋 Копировать → сюда", m_secondPane);
    auto* moveTo2Btn = new QPushButton("✂ Переместить → сюда", m_secondPane);
    copyTo2Btn->setCursor(Qt::PointingHandCursor);
    moveTo2Btn->setCursor(Qt::PointingHandCursor);
    copyTo2Btn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.18);color:#FFFFFF;border:1px solid rgba(96,205,255,0.40);border-radius:5px;padding:4px 8px;font-size:11px;font-weight:600;}");
    moveTo2Btn->setStyleSheet("QPushButton{background:rgba(252,225,0,0.16);color:#FCE100;border:1px solid rgba(252,225,0,0.40);border-radius:5px;padding:4px 8px;font-size:11px;font-weight:600;}");
    spTransferRow->addWidget(copyTo2Btn, 1);
    spTransferRow->addWidget(moveTo2Btn, 1);
    spL->addLayout(spTransferRow);

    m_secondTree = new QTreeWidget(m_secondPane);
    m_secondTree->setColumnCount(3);
    m_secondTree->setHeaderLabels({"Имя", "Размер", "Изменён"});
    m_secondTree->header()->setSectionResizeMode(QHeaderView::Interactive);
    m_secondTree->setColumnWidth(0, 180);
    m_secondTree->setColumnWidth(1, 80);
    m_secondTree->setStyleSheet(m_tree->styleSheet());
    spL->addWidget(m_secondTree, 1);
    split->addWidget(m_secondPane);

    connect(m_dualPaneBtn, &QPushButton::toggled, this, [this](bool on) {
        m_secondPane->setVisible(on);
        if (on && m_secondCurrentDir.isEmpty()) loadSecondPaneDir("C:\\");
    });
    connect(spUpBtn, &QPushButton::clicked, this, [this]() {
        QDir d(m_secondCurrentDir);
        if (d.cdUp()) loadSecondPaneDir(QDir::toNativeSeparators(d.absolutePath()));
    });
    connect(m_secondPathEdit, &QLineEdit::returnPressed, this, [this]() {
        loadSecondPaneDir(m_secondPathEdit->text().trimmed());
    });
    connect(spBrowseBtn, &QPushButton::clicked, this, [this]() {
        QString dir = QFileDialog::getExistingDirectory(this, "Папка второго окна", m_secondCurrentDir);
        if (!dir.isEmpty()) loadSecondPaneDir(QDir::toNativeSeparators(dir));
    });
    connect(m_secondTree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it, int) {
        if (!it) return;
        QString p = it->data(0, Qt::UserRole).toString();
        if (QFileInfo(p).isDir()) loadSecondPaneDir(p);
        else QDesktopServices::openUrl(QUrl::fromLocalFile(p));
    });
    connect(m_secondTree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* cur, QTreeWidgetItem*) {
        if (cur) updateFilePreview(cur->data(0, Qt::UserRole).toString());
    });
    connect(copyTo2Btn, &QPushButton::clicked, this, [this]() { transferBetweenPanes(false); });
    connect(moveTo2Btn, &QPushButton::clicked, this, [this]() { transferBetweenPanes(true); });

    // 3) Правая панель: Предпросмотр + Treemap + Топ файлов + Типы файлов
    m_rightTabs = new QTabWidget(split);
    m_rightTabs->setStyleSheet(
        "QTabWidget::pane{border:1px solid rgba(255,255,255,0.12);border-radius:8px;background:rgba(12,18,30,0.75);}"
        "QTabBar::tab{background:rgba(255,255,255,0.05);color:#CBD5E1;padding:6px 10px;border-top-left-radius:6px;border-top-right-radius:6px;margin-right:3px;font-size:11.5px;}"
        "QTabBar::tab:selected{background:rgba(96,205,255,0.22);color:#FFFFFF;font-weight:700;}"
    );

    // Вкладка Предпросмотр справа
    auto* prevPage = new QWidget(m_rightTabs);
    auto* pvl = new QVBoxLayout(prevPage);
    pvl->setContentsMargins(8, 8, 8, 8);
    pvl->setSpacing(6);
    m_prevImageLbl = new QLabel("Выберите файл слева для предпросмотра", prevPage);
    m_prevImageLbl->setAlignment(Qt::AlignCenter);
    m_prevImageLbl->setMinimumHeight(180);
    m_prevImageLbl->setStyleSheet("background:rgba(0,0,0,0.32);border:1px solid rgba(255,255,255,0.10);border-radius:8px;color:rgba(255,255,255,0.62);font-size:12px;");
    m_prevTextEdit = new QPlainTextEdit(prevPage);
    m_prevTextEdit->setReadOnly(true);
    m_prevTextEdit->setVisible(false);
    m_prevTextEdit->setStyleSheet("QPlainTextEdit{background:rgba(0,0,0,0.38);color:#E2E8F0;border:1px solid rgba(255,255,255,0.12);border-radius:8px;font-family:'Consolas',monospace;font-size:11px;}");
    m_prevMetaLbl = new QLabel("Информация о выбранном файле появится здесь.", prevPage);
    m_prevMetaLbl->setWordWrap(true);
    m_prevMetaLbl->setStyleSheet("color:#CFE9FF;font-size:11.5px;background:rgba(255,255,255,0.04);border:1px solid rgba(96,205,255,0.18);border-radius:7px;padding:6px 8px;");
    auto* prevBtnRow = new QHBoxLayout();
    auto* prevOpenBtn = new QPushButton("▶ Открыть файл", prevPage);
    prevOpenBtn->setCursor(Qt::PointingHandCursor);
    prevOpenBtn->setStyleSheet("QPushButton{background:#38BDF8;color:#001F2A;border:none;border-radius:6px;padding:5px 10px;font-size:11.5px;font-weight:700;}");
    connect(prevOpenBtn, &QPushButton::clicked, this, [this]() {
        if (!m_prevCurrentPath.isEmpty()) QDesktopServices::openUrl(QUrl::fromLocalFile(m_prevCurrentPath));
    });
    prevBtnRow->addWidget(prevOpenBtn);
    prevBtnRow->addStretch();

    pvl->addWidget(m_prevImageLbl, 1);
    pvl->addWidget(m_prevTextEdit, 1);
    pvl->addWidget(m_prevMetaLbl);
    pvl->addLayout(prevBtnRow);
    m_rightTabs->addTab(prevPage, "👁 Предпросмотр");

    m_treemap = new StereoTreemapWidget(m_rightTabs);
    m_rightTabs->addTab(m_treemap, "🗺 Карта блоков");

    m_topFilesTable = new QTableWidget(m_rightTabs);
    m_topFilesTable->setColumnCount(3);
    m_topFilesTable->setHorizontalHeaderLabels({"Файл", "Размер", "Путь"});
    m_topFilesTable->horizontalHeader()->setStretchLastSection(true);
    m_topFilesTable->setColumnWidth(0, 165);
    m_topFilesTable->setColumnWidth(1, 84);
    m_topFilesTable->verticalHeader()->setVisible(false);
    m_topFilesTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_topFilesTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_topFilesTable->setStyleSheet("QTableWidget{background:transparent;color:#F1F5F9;border:none;font-size:11.5px;}");
    m_rightTabs->addTab(m_topFilesTable, "🔥 Топ-100");

    m_catTable = new QTableWidget(m_rightTabs);
    m_catTable->setColumnCount(4);
    m_catTable->setHorizontalHeaderLabels({"Категория", "Размер", "Доля", "Файлов"});
    m_catTable->horizontalHeader()->setStretchLastSection(true);
    m_catTable->setColumnWidth(0, 140);
    m_catTable->setColumnWidth(1, 90);
    m_catTable->setColumnWidth(2, 60);
    m_catTable->verticalHeader()->setVisible(false);
    m_catTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_catTable->setStyleSheet("QTableWidget{background:transparent;color:#F1F5F9;border:none;font-size:11.5px;}");
    m_rightTabs->addTab(m_catTable, "📊 Типы");

    split->addWidget(m_rightTabs);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 2);
    split->setStretchFactor(2, 2);
    root->addWidget(split, 1);

    // Нижние быстрые действия
    auto* actRow = new QHBoxLayout();
    auto* openBtn = new QPushButton("📂 Открыть в Проводнике", this);
    openBtn->setStyleSheet(btnSub);
    auto* delBtn = new QPushButton("🗑 Удалить выбранное в Корзину", this);
    delBtn->setStyleSheet("QPushButton{background:rgba(255,110,125,0.18);color:#FF99A4;border:1px solid rgba(255,110,125,0.40);border-radius:7px;padding:6px 12px;font-size:12px;font-weight:600;}");
    actRow->addWidget(openBtn);
    actRow->addWidget(delBtn);
    actRow->addStretch();
    root->addLayout(actRow);

    connect(m_browseBtn, &QPushButton::clicked, this, [this]() {
        const QString d = QFileDialog::getExistingDirectory(this, "Выберите папку для анализа Stereo Tree");
        if (!d.isEmpty()) {
            const QString nat = QDir::toNativeSeparators(d);
            if (m_driveCombo->findData(nat) < 0) m_driveCombo->addItem("📁 " + nat, nat);
            m_driveCombo->setCurrentIndex(m_driveCombo->findData(nat));
            startScan(nat);
        }
    });
    connect(m_scanOrb, &QAbstractButton::clicked, this, [this]() {
        if (m_scanning.load()) {
            stopScan();
        } else {
            const QString path = m_driveCombo->currentData().toString();
            if (!path.isEmpty()) startScan(path);
        }
    });
    connect(m_exportBtn, &QPushButton::clicked, this, [this]() { exportCsvReport(); });
    connect(openBtn, &QPushButton::clicked, this, [this]() { openSelectedInExplorer(); });
    connect(delBtn, &QPushButton::clicked, this, [this]() { deleteSelectedToRecycleBin(); });

    connect(m_tree, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem* item) {
        StereoTreeNode* node = m_itemMap.value(item, nullptr);
        if (node && item->childCount() == 1 && item->child(0)->text(0) == "…") {
            delete item->takeChild(0);
            populateChildren(item, node);
        }
    });
    connect(m_tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* cur, QTreeWidgetItem*) {
        StereoTreeNode* node = m_itemMap.value(cur, nullptr);
        if (node) {
            if (node->isDir && m_treemap) m_treemap->setNode(node);
            updateFilePreview(node->fullPath);
        }
    });
    connect(m_tree, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        if (!currentSelectedNode()) return;
        QMenu m(this);
        m.setStyleSheet("QMenu{background:#161D2A;color:#fff;border:1px solid rgba(96,205,255,0.4);border-radius:8px;padding:4px;}QMenu::item{padding:6px 14px;}QMenu::item:selected{background:rgba(96,205,255,0.22);}");
        m.addAction("📂 Открыть в Проводнике", this, [this]() { openSelectedInExplorer(); });
        m.addAction("📋 Копировать путь", this, [this]() {
            if (auto* n = currentSelectedNode()) QGuiApplication::clipboard()->setText(n->fullPath);
        });
        m.addSeparator();
        m.addAction("🗑 Удалить в Корзину", this, [this]() { deleteSelectedToRecycleBin(); });
        m.exec(m_tree->viewport()->mapToGlobal(pos));
    });
    connect(m_topFilesTable, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        if (row >= 0 && row < m_topFiles.size()) {
            QProcess::startDetached("explorer.exe", {"/select,", QDir::toNativeSeparators(m_topFiles[row].path)});
        }
    });
}

void StereoTreeWidget::refreshDrivesCombo() {
    m_driveCombo->clear();
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(mask & (1u << i))) continue;
        QString root = QString("%1:\\").arg(QChar('A' + i));
        UINT type = GetDriveTypeW(root.toStdWString().c_str());
        if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE) continue;
        ULARGE_INTEGER freeB{}, totB{};
        GetDiskFreeSpaceExW(root.toStdWString().c_str(), nullptr, &totB, &freeB);
        wchar_t vol[128]{};
        GetVolumeInformationW(root.toStdWString().c_str(), vol, 127, nullptr, nullptr, nullptr, nullptr, 0);
        const QString lbl = QString::fromWCharArray(vol).trimmed();
        const double totGb = totB.QuadPart / (1024.0 * 1024.0 * 1024.0);
        const double usedGb = (totB.QuadPart - freeB.QuadPart) / (1024.0 * 1024.0 * 1024.0);
        m_driveCombo->addItem(QString("💽 %1 %2 (занято %3 / %4 ГБ)")
            .arg(root, lbl.isEmpty() ? "Диск" : lbl)
            .arg(usedGb, 0, 'f', 1).arg(totGb, 0, 'f', 1), root);
    }
}

void StereoTreeWidget::startScan(const QString& rootPath) {
    if (m_scanning.load()) { stopScan(); }
    if (m_driveCombo && !rootPath.isEmpty()) {
        QString nat = QDir::toNativeSeparators(rootPath);
        int idx = m_driveCombo->findData(nat);
        if (idx < 0 && nat.size() == 2 && nat[1] == ':') idx = m_driveCombo->findData(nat + "\\");
        if (idx >= 0) m_driveCombo->setCurrentIndex(idx);
        else {
            m_driveCombo->addItem("📁 " + nat, nat);
            m_driveCombo->setCurrentIndex(m_driveCombo->count() - 1);
        }
    }
    m_scanning.store(true);
    m_cancel.store(false);
    if (m_scanOrb) m_scanOrb->setScanning(true);
    m_progressBar->setVisible(true);
    m_statusLbl->setText("⏳ Сканирование " + rootPath + " …");
    m_summaryLbl->clear();

    QPointer<StereoTreeWidget> selfPtr = this;
    std::thread([selfPtr, rootPath]() {
        auto accum = std::make_shared<ScanAccum>();
        std::atomic_bool done{false};

        // Поток обновления прогресса каждые 250 мс
        std::thread([selfPtr, accum, &done, rootPath]() {
            while (!done.load()) {
                Sleep(250);
                if (done.load() || !selfPtr) break;
                const quint64 f = accum->filesScanned.load(std::memory_order_relaxed);
                const quint64 b = accum->bytesScanned.load(std::memory_order_relaxed);
                QMetaObject::invokeMethod(qApp, [selfPtr, f, b, rootPath]() {
                    if (selfPtr && selfPtr->m_scanning.load()) {
                        selfPtr->m_statusLbl->setText(
                            QString("⏳ Сканирование %1 — файлов: %2 • найдено: %3")
                                .arg(rootPath).arg(f).arg(formatBytesRu(b)));
                    }
                }, Qt::QueuedConnection);
            }
        }).detach();

        auto rootNode = scanDirectoryWin32(rootPath, nullptr, selfPtr ? selfPtr->m_cancel : done, *accum, 0);
        done.store(true);

        std::sort(accum->topFiles.begin(), accum->topFiles.end(),
                  [](const StereoTreeBigFile& a, const StereoTreeBigFile& b) { return a.sizeBytes > b.sizeBytes; });
        if (accum->topFiles.size() > 100) accum->topFiles.resize(100);

        static const char* kCatNames[7] = {
            "🎬 Видео", "📦 Архивы и ISO", "🎮 Программы и игры", "🖼 Фото и графика",
            "🎵 Музыка и аудио", "📄 Документы", "📁 Прочие файлы"
        };
        static const char* kCatCols[7] = {
            "#60CDFF", "#F59E0B", "#B4A0FF", "#24D37F", "#EC4899", "#38BDF8", "#94A3B8"
        };
        QVector<StereoTreeCategoryStat> cats;
        for (int i = 0; i < 7; ++i) {
            cats.append({QString::fromUtf8(kCatNames[i]), QString::fromLatin1(kCatCols[i]), accum->catBytes[i], accum->catCounts[i]});
        }
        std::sort(cats.begin(), cats.end(), [](const StereoTreeCategoryStat& a, const StereoTreeCategoryStat& b) {
            return a.sizeBytes > b.sizeBytes;
        });

        const bool wasCanceled = selfPtr ? selfPtr->m_cancel.load() : true;
        QMetaObject::invokeMethod(qApp, [selfPtr, rootNode, top = accum->topFiles, cats, wasCanceled]() {
            if (!selfPtr) return;
            selfPtr->m_scanning.store(false);
            if (selfPtr->m_scanOrb) selfPtr->m_scanOrb->setScanning(false);
            selfPtr->m_progressBar->setVisible(false);
            selfPtr->m_rootNode = rootNode;
            selfPtr->m_topFiles = top;
            selfPtr->m_catStats = cats;
            selfPtr->populateTreeRoot();
            selfPtr->updateCategoriesAndTopFiles();
            selfPtr->m_statusLbl->setText(wasCanceled ? "⏹ Сканирование остановлено (показаны собранные данные)." : "✓ Сканирование завершено.");
            selfPtr->m_summaryLbl->setText(QString("Всего: %1 • Файлов: %2 • Папок: %3")
                .arg(formatBytesRu(rootNode->sizeBytes)).arg(rootNode->fileCount).arg(rootNode->dirCount));
        }, Qt::QueuedConnection);
    }).detach();
}

void StereoTreeWidget::stopScan() {
    m_cancel.store(true);
}

void StereoTreeWidget::populateTreeRoot() {
    m_tree->setSortingEnabled(false);
    m_tree->clear();
    m_itemMap.clear();
    if (!m_rootNode) return;

    auto* rootItem = new TreeSizeNumericItem(m_tree);
    rootItem->setText(0, "📁 " + m_rootNode->fullPath);
    rootItem->setText(1, formatBytesRu(m_rootNode->sizeBytes));
    rootItem->setData(1, Qt::UserRole + 1, m_rootNode->sizeBytes);
    rootItem->setData(1, Qt::UserRole + 2, 100.0);
    rootItem->setText(2, "100%");
    rootItem->setData(2, Qt::UserRole + 1, 10000ULL);
    rootItem->setText(3, QString::number(m_rootNode->fileCount));
    rootItem->setData(3, Qt::UserRole + 1, m_rootNode->fileCount);
    rootItem->setText(4, QString::number(m_rootNode->dirCount));
    rootItem->setData(4, Qt::UserRole + 1, m_rootNode->dirCount);
    m_itemMap.insert(rootItem, m_rootNode.get());

    populateChildren(rootItem, m_rootNode.get());
    rootItem->setExpanded(true);
    m_tree->setSortingEnabled(true);
    m_tree->sortByColumn(1, Qt::DescendingOrder);
    if (m_treemap) m_treemap->setNode(m_rootNode.get());
}

void StereoTreeWidget::populateChildren(QTreeWidgetItem* parentItem, StereoTreeNode* node) {
    if (!node) return;
    const quint64 parentSz = qMax<quint64>(1, node->sizeBytes);
    const int limit = qMin(250, node->children.size());
    for (int i = 0; i < limit; ++i) {
        StereoTreeNode* ch = node->children[i].get();
        const double pct = 100.0 * double(ch->sizeBytes) / double(parentSz);
        auto* it = new TreeSizeNumericItem(parentItem);
        it->setText(0, (ch->isDir ? "📁 " : "📄 ") + ch->name);
        it->setText(1, formatBytesRu(ch->sizeBytes));
        it->setData(1, Qt::UserRole + 1, ch->sizeBytes);
        it->setData(1, Qt::UserRole + 2, pct);
        it->setText(2, QString("%1%").arg(pct, 0, 'f', 1));
        it->setData(2, Qt::UserRole + 1, static_cast<quint64>(pct * 100.0));
        it->setText(3, QString::number(ch->fileCount));
        it->setData(3, Qt::UserRole + 1, ch->fileCount);
        it->setText(4, QString::number(ch->dirCount));
        it->setData(4, Qt::UserRole + 1, ch->dirCount);
        if (ch->lastModifiedMs > 0) {
            it->setText(5, QDateTime::fromMSecsSinceEpoch(ch->lastModifiedMs).toString("dd.MM.yyyy"));
        }
        m_itemMap.insert(it, ch);
        if (ch->isDir && !ch->children.isEmpty()) {
            new QTreeWidgetItem(it, {"…"});
        }
    }
}

void StereoTreeWidget::updateCategoriesAndTopFiles() {
    m_topFilesTable->setRowCount(m_topFiles.size());
    for (int i = 0; i < m_topFiles.size(); ++i) {
        m_topFilesTable->setItem(i, 0, new QTableWidgetItem(m_topFiles[i].name));
        auto* szIt = new QTableWidgetItem(formatBytesRu(m_topFiles[i].sizeBytes));
        szIt->setForeground(QColor("#60CDFF"));
        m_topFilesTable->setItem(i, 1, szIt);
        m_topFilesTable->setItem(i, 2, new QTableWidgetItem(m_topFiles[i].path));
    }

    const quint64 tot = (m_rootNode && m_rootNode->sizeBytes > 0) ? m_rootNode->sizeBytes : 1;
    m_catTable->setRowCount(m_catStats.size());
    for (int i = 0; i < m_catStats.size(); ++i) {
        const auto& c = m_catStats[i];
        auto* nIt = new QTableWidgetItem(c.name);
        nIt->setForeground(QColor(c.colorHex));
        m_catTable->setItem(i, 0, nIt);
        m_catTable->setItem(i, 1, new QTableWidgetItem(formatBytesRu(c.sizeBytes)));
        m_catTable->setItem(i, 2, new QTableWidgetItem(QString("%1%").arg(100.0 * c.sizeBytes / tot, 0, 'f', 1)));
        m_catTable->setItem(i, 3, new QTableWidgetItem(QString::number(c.count)));
    }
}

StereoTreeNode* StereoTreeWidget::currentSelectedNode() const {
    return m_itemMap.value(m_tree->currentItem(), nullptr);
}

void StereoTreeWidget::openSelectedInExplorer() {
    StereoTreeNode* n = currentSelectedNode();
    if (!n) return;
    if (n->isDir) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(n->fullPath));
    } else {
        QProcess::startDetached("explorer.exe", {"/select,", n->fullPath});
    }
}

void StereoTreeWidget::deleteSelectedToRecycleBin() {
    StereoTreeNode* n = currentSelectedNode();
    if (!n) return;
    if (isProtectedDeleteRoot(n->fullPath)) {
        QMessageBox::warning(this, "Защита Windows", "Системную папку или корень диска удалять нельзя.");
        return;
    }
    if (QMessageBox::question(this, "Удаление в Корзину",
            QString("Переместить в Корзину:\n%1\n(%2)?").arg(n->fullPath, formatBytesRu(n->sizeBytes))) != QMessageBox::Yes) {
        return;
    }
    if (sendPathToRecycleBin(n->fullPath)) {
        m_statusLbl->setText("🗑 Перемещено в Корзину: " + n->fullPath);
        delete m_tree->currentItem();
    } else {
        QMessageBox::warning(this, "Ошибка", "Не удалось удалить объект (возможно, файл занят системой или нужны права администратора).");
    }
}

void StereoTreeWidget::exportCsvReport() {
    if (!m_rootNode) return;
    const QString path = QFileDialog::getSaveFileName(this, "Сохранить отчёт Stereo Tree", "StereoTree_Report.csv", "CSV (*.csv)");
    if (path.isEmpty()) return;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) return;
    QTextStream ts(&f);
    ts << "Path;SizeBytes;SizeHuman;Files;Dirs\n";
    for (const auto& ch : m_rootNode->children) {
        ts << "\"" << ch->fullPath << "\";" << ch->sizeBytes << ";\"" << formatBytesRu(ch->sizeBytes)
           << "\";" << ch->fileCount << ";" << ch->dirCount << "\n";
    }
    m_statusLbl->setText("✓ Отчёт сохранён: " + path);
}

void StereoTreeWidget::updateFilePreview(const QString& path) {
    m_prevCurrentPath = path;
    if (!m_prevImageLbl || !m_prevTextEdit || !m_prevMetaLbl) return;
    if (m_prevMovie) { m_prevMovie->stop(); delete m_prevMovie; m_prevMovie = nullptr; }

    QFileInfo fi(path);
    if (!fi.exists()) {
        m_prevImageLbl->setVisible(true);
        m_prevTextEdit->setVisible(false);
        m_prevImageLbl->setPixmap(QPixmap());
        m_prevImageLbl->setText("Файл недоступен");
        m_prevMetaLbl->setText(path);
        return;
    }

    QString meta = QString("<b>%1</b><br>Путь: %2<br>Размер: %3  •  Изменён: %4")
        .arg(fi.fileName().isEmpty() ? path : fi.fileName(),
             QDir::toNativeSeparators(path),
             fi.isDir() ? "Папка" : formatBytesRu(static_cast<quint64>(fi.size())),
             fi.lastModified().toString("dd.MM.yyyy HH:mm"));
    m_prevMetaLbl->setText(meta);

    const QString ext = fi.suffix().toLower();
    static const QStringList kImgExts = {"png", "jpg", "jpeg", "bmp", "webp", "ico", "gif"};
    static const QStringList kTxtExts = {"txt", "md", "json", "xml", "ini", "log", "csv", "cpp", "h", "hpp", "c", "py", "js", "ts", "html", "css", "bat", "ps1", "cfg", "yml", "yaml"};

    if (!fi.isDir() && kImgExts.contains(ext)) {
        m_prevTextEdit->setVisible(false);
        m_prevImageLbl->setVisible(true);
        if (ext == "gif") {
            m_prevMovie = new QMovie(path);
            if (m_prevMovie->isValid()) {
                m_prevImageLbl->setMovie(m_prevMovie);
                m_prevMovie->start();
                return;
            }
            delete m_prevMovie; m_prevMovie = nullptr;
        }
        QPixmap pm(path);
        if (!pm.isNull()) {
            m_prevImageLbl->setPixmap(pm.scaled(m_prevImageLbl->size().boundedTo(QSize(360, 260)), Qt::KeepAspectRatio, Qt::SmoothTransformation));
            m_prevMetaLbl->setText(meta + QString("<br>Разрешение: %1 × %2 px").arg(pm.width()).arg(pm.height()));
            return;
        }
    } else if (!fi.isDir() && kTxtExts.contains(ext)) {
        QFile f(path);
        if (f.open(QIODevice::ReadOnly)) {
            QByteArray raw = f.read(16384);
            m_prevImageLbl->setVisible(false);
            m_prevTextEdit->setVisible(true);
            m_prevTextEdit->setPlainText(QString::fromUtf8(raw));
            return;
        }
    }

    // Иконка файла/папки
    m_prevTextEdit->setVisible(false);
    m_prevImageLbl->setVisible(true);
    static QFileIconProvider iconProv;
    QIcon ic = iconProv.icon(fi);
    m_prevImageLbl->setPixmap(ic.pixmap(72, 72));
}

void StereoTreeWidget::loadSecondPaneDir(const QString& dirPath) {
    if (!m_secondTree) return;
    QDir d(dirPath);
    if (!d.exists()) return;
    m_secondCurrentDir = QDir::toNativeSeparators(d.absolutePath());
    if (m_secondPathEdit) m_secondPathEdit->setText(m_secondCurrentDir);
    m_secondTree->clear();
    static QFileIconProvider iconProv;
    const auto entries = d.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot, QDir::DirsFirst | QDir::Name);
    for (const QFileInfo& fi : entries) {
        auto* it = new QTreeWidgetItem(m_secondTree);
        it->setIcon(0, iconProv.icon(fi));
        it->setText(0, fi.fileName());
        it->setText(1, fi.isDir() ? "<Папка>" : formatBytesRu(static_cast<quint64>(fi.size())));
        it->setText(2, fi.lastModified().toString("dd.MM.yyyy"));
        it->setData(0, Qt::UserRole, QDir::toNativeSeparators(fi.absoluteFilePath()));
    }
}

void StereoTreeWidget::transferBetweenPanes(bool moveFiles) {
    StereoTreeNode* src = currentSelectedNode();
    if (!src || m_secondCurrentDir.isEmpty()) {
        m_statusLbl->setText("Выберите файл/папку в левом окне Stereo Tree и откройте папку назначения во втором окне.");
        return;
    }
    QString srcPath = QDir::toNativeSeparators(src->fullPath);
    QString dstDir = QDir::toNativeSeparators(m_secondCurrentDir);
    std::wstring wSrc = srcPath.toStdWString(); wSrc.push_back(L'\0'); wSrc.push_back(L'\0');
    std::wstring wDst = dstDir.toStdWString();  wDst.push_back(L'\0'); wDst.push_back(L'\0');

    SHFILEOPSTRUCTW op{};
    op.wFunc = moveFiles ? FO_MOVE : FO_COPY;
    op.pFrom = wSrc.c_str();
    op.pTo = wDst.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMMKDIR;
    if (SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted) {
        m_statusLbl->setText(QString("✓ %1 завершено → %2").arg(moveFiles ? "Перемещение" : "Копирование", dstDir));
        loadSecondPaneDir(m_secondCurrentDir);
    }
}
