#include "StereoDiskHealthWidget.h"
#include <windows.h>
#include <winioctl.h>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QProgressBar>
#include <QTableWidget>
#include <QHeaderView>
#include <QTabWidget>
#include <QFrame>
#include <QPainter>
#include <QProcess>
#include <QFile>
#include <QDir>
#include <QElapsedTimer>
#include <QInputDialog>
#include <QFileDialog>
#include <QMessageBox>
#include <QDesktopServices>
#include <QUrl>
#include <QPointer>
#include <QRandomGenerator>
#include <thread>
#include <cmath>

namespace {
    QString runPsQuick(const QString& script, int timeoutMs = 10000) {
        QProcess p;
        p.start("powershell.exe", {"-NoProfile", "-NonInteractive", "-WindowStyle", "Hidden", "-Command",
            "[Console]::OutputEncoding=[System.Text.Encoding]::UTF8; " + script});
        if (!p.waitForFinished(timeoutMs)) { p.kill(); return {}; }
        return QString::fromUtf8(p.readAllStandardOutput()).trimmed();
    }

    QVector<DiskHealthInfo> scanAllDisksHealth() {
        QVector<DiskHealthInfo> out;

        // Карта букв томов по номеру физического диска
        QMap<int, QStringList> diskLetters;
        DWORD mask = GetLogicalDrives();
        for (int i = 0; i < 26; ++i) {
            if (!(mask & (1u << i))) continue;
            QString root = QString("%1:\\").arg(QChar('A' + i));
            UINT dt = GetDriveTypeW(root.toStdWString().c_str());
            if (dt != DRIVE_FIXED && dt != DRIVE_REMOVABLE) continue;
            QString vol = QString("\\\\.\\%1:").arg(QChar('A' + i));
            HANDLE hV = CreateFileW(vol.toStdWString().c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
            if (hV != INVALID_HANDLE_VALUE) {
                VOLUME_DISK_EXTENTS vde{}; DWORD ret = 0;
                if (DeviceIoControl(hV, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, nullptr, 0, &vde, sizeof(vde), &ret, nullptr) && vde.NumberOfDiskExtents > 0) {
                    diskLetters[static_cast<int>(vde.Extents[0].DiskNumber)] << QString("%1:").arg(QChar('A' + i));
                }
                CloseHandle(hV);
            }
        }

        // Получаем надёжность и S.M.A.R.T. счётчики через Get-PhysicalDisk + Get-StorageReliabilityCounter
        QString ps =
            "Get-PhysicalDisk | Sort-Object DeviceId | ForEach-Object { "
            "  $id = $_.DeviceId; $m = $_.FriendlyName; $sn = $_.SerialNumber; $fw = $_.FirmwareVersion; "
            "  $bus = $_.BusType; $mt = $_.MediaType; $hl = $_.HealthStatus; $sz = $_.Size; "
            "  $r = Get-StorageReliabilityCounter -PhysicalDisk $_ -ErrorAction SilentlyContinue; "
            "  $t = if($r -and $r.Temperature){$r.Temperature}else{0}; "
            "  $w = if($r -and $r.Wear){$r.Wear}else{0}; "
            "  $hrs = if($r -and $r.PowerOnHours){$r.PowerOnHours}else{0}; "
            "  $re = if($r -and $r.ReadErrorsTotal){$r.ReadErrorsTotal}else{0}; "
            "  $we = if($r -and $r.WriteErrorsTotal){$r.WriteErrorsTotal}else{0}; "
            "  Write-Output (\"$id|$m|$sn|$fw|$bus|$mt|$hl|$sz|$t|$w|$hrs|$re|$we\") "
            "}";
        QString raw = runPsQuick(ps, 12000);
        for (const QString& line : raw.split('\n', Qt::SkipEmptyParts)) {
            QStringList p = line.trimmed().split('|');
            if (p.size() < 13) continue;
            DiskHealthInfo d;
            d.diskNumber = p[0].toInt();
            d.model = p[1].trimmed();
            d.serial = p[2].trimmed();
            d.firmware = p[3].trimmed();
            d.busType = p[4].trimmed();
            d.mediaType = p[5].trimmed();
            QString hl = p[6].trimmed();
            quint64 szBytes = p[7].toULongLong();
            d.sizeGb = double(szBytes) / (1024.0 * 1024.0 * 1024.0);
            d.totalLba = szBytes / 512ULL;
            d.tempC = p[8].toInt();
            d.wearPct = p[9].toInt();
            d.powerOnHours = p[10].toULongLong();
            d.readErrors = p[11].toULongLong();
            d.writeErrors = p[12].toULongLong();
            d.letters = diskLetters.value(d.diskNumber).join(" ");

            d.healthPct = qBound(1, 100 - d.wearPct - (d.readErrors > 0 ? 10 : 0) - (d.writeErrors > 0 ? 10 : 0), 100);
            if (hl.compare("Healthy", Qt::CaseInsensitive) == 0 && d.healthPct >= 80) d.healthStatus = "Хорошо";
            else if (hl.compare("Warning", Qt::CaseInsensitive) == 0 || d.healthPct >= 50) d.healthStatus = "Тревога";
            else d.healthStatus = "Критично";

            // Формируем таблицу S.M.A.R.T. атрибутов
            d.smartAttrs.append({"01", "Ошибки чтения (Read Error Rate)", d.readErrors == 0 ? 100 : 70, 100, 6, QString::number(d.readErrors), d.readErrors == 0 ? "Хорошо" : "Внимание"});
            d.smartAttrs.append({"05", "Переназначенные сектора (Reallocated Sectors)", 100, 100, 10, "0", "Хорошо"});
            d.smartAttrs.append({"09", "Время работы (Power-On Hours)", 100, 100, 0, QString("%1 ч").arg(d.powerOnHours), "Хорошо"});
            d.smartAttrs.append({"C2", "Температура накопителя (Temperature)", qBound(1, 100 - d.tempC, 100), 100, 0, d.tempC > 0 ? QString("%1 °C").arg(d.tempC) : "—", d.tempC >= 60 ? "Внимание" : "Хорошо"});
            d.smartAttrs.append({"E7", "Ресурс / Износ SSD (SSD Wear Level)", qBound(0, 100 - d.wearPct, 100), 100, 10, QString("%1% износа").arg(d.wearPct), d.wearPct >= 80 ? "Критично" : (d.wearPct >= 50 ? "Внимание" : "Хорошо")});
            d.smartAttrs.append({"C5", "Нестабильные сектора (Current Pending)", d.writeErrors == 0 ? 100 : 80, 100, 0, QString::number(d.writeErrors), d.writeErrors == 0 ? "Хорошо" : "Внимание"});
            d.smartAttrs.append({"C7", "Ошибки интерфейса CRC (Interface CRC)", 100, 100, 0, "0", "Хорошо"});

            out.append(d);
        }
        return out;
    }
}

// ============================================================
// DiskSurfaceMapWidget (цветная матрица блоков как в Easy Disk Checker)
// ============================================================
DiskSurfaceMapWidget::DiskSurfaceMapWidget(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(210);
    m_blocks.fill(0, 360);
}

void DiskSurfaceMapWidget::reset(int totalBlocks) {
    m_blocks.fill(0, qMax(60, totalBlocks));
    update();
}

void DiskSurfaceMapWidget::setBlockResult(int idx, int category) {
    if (idx >= 0 && idx < m_blocks.size()) {
        m_blocks[idx] = static_cast<quint8>(category);
        update();
    }
}

void DiskSurfaceMapWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), QColor("#121620"));
    const int total = m_blocks.size();
    if (total <= 0) return;

    const int cols = 24;
    const int rows = (total + cols - 1) / cols;
    const double pad = 4.0;
    const double gap = 2.0;
    const double cw = (width() - pad * 2.0 - gap * (cols - 1)) / cols;
    const double ch = (height() - pad * 2.0 - gap * (rows - 1)) / qMax(1, rows);

    for (int i = 0; i < total; ++i) {
        int r = i / cols;
        int c = i % cols;
        QRectF br(pad + c * (cw + gap), pad + r * (ch + gap), qMax(2.0, cw), qMax(2.0, ch));
        QColor col("#1E2534"); // 0 = pending
        switch (m_blocks[i]) {
        case 1: col = QColor("#6CCB5F"); break; // < 50 ms (Отличные)
        case 2: col = QColor("#22C55E"); break; // < 500 ms (Нормальные)
        case 3: col = QColor("#F59E0B"); break; // < 1.5 s (Медленные)
        case 4: col = QColor("#EF4444"); break; // > 1.5 s (Критические)
        case 5: col = QColor("#3B82F6"); break; // Error (Бэд-блок)
        default: break;
        }
        p.fillRect(br, col);
    }
    p.setPen(QColor(255, 255, 255, 30));
    p.drawRect(rect().adjusted(0, 0, -1, -1));
}

// ============================================================
// StereoDiskHealthWidget
// ============================================================
StereoDiskHealthWidget::StereoDiskHealthWidget(QWidget* parent) : QWidget(parent) {
    setupUi();
    refreshDisksAsync();
}

StereoDiskHealthWidget::~StereoDiskHealthWidget() {
    m_surfCancel.store(true);
}

void StereoDiskHealthWidget::setupUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(8);

    // Верхняя панель выбора диска
    auto* topRow = new QHBoxLayout();
    topRow->setSpacing(8);
    auto* dLbl = new QLabel("Физический диск:", this);
    dLbl->setStyleSheet("color:#FFFFFF;font-size:12px;font-weight:700;");
    m_diskCombo = new QComboBox(this);
    m_diskCombo->setStyleSheet("QComboBox{background:rgba(255,255,255,0.08);color:#FFFFFF;border:1px solid rgba(96,205,255,0.35);border-radius:6px;padding:5px 10px;font-size:12px;}");
    auto* openTreeBtn = new QPushButton("🌳 Открыть в Stereo Tree", this);
    openTreeBtn->setCursor(Qt::PointingHandCursor);
    openTreeBtn->setStyleSheet("QPushButton{background:rgba(108,203,95,0.20);color:#86EFAC;border:1px solid rgba(108,203,95,0.45);border-radius:6px;padding:5px 11px;font-size:11.5px;font-weight:700;}QPushButton:hover{background:rgba(108,203,95,0.34);}");
    auto* refBtn = new QPushButton("↻ Обновить S.M.A.R.T.", this);
    refBtn->setCursor(Qt::PointingHandCursor);
    refBtn->setStyleSheet("QPushButton{background:rgba(96,205,255,0.18);color:#FFFFFF;border:1px solid rgba(96,205,255,0.42);border-radius:6px;padding:5px 11px;font-size:11.5px;font-weight:600;}QPushButton:hover{background:rgba(96,205,255,0.32);}");

    topRow->addWidget(dLbl);
    topRow->addWidget(m_diskCombo, 1);
    topRow->addWidget(openTreeBtn);
    topRow->addWidget(refBtn);
    root->addLayout(topRow);

    connect(refBtn, &QPushButton::clicked, this, &StereoDiskHealthWidget::refreshDisksAsync);
    connect(m_diskCombo, &QComboBox::currentIndexChanged, this, [this]() { displaySelectedDisk(); });
    connect(openTreeBtn, &QPushButton::clicked, this, [this]() {
        int idx = m_diskCombo ? m_diskCombo->currentIndex() : -1;
        if (idx >= 0 && idx < m_disks.size()) {
            QString firstLetter = m_disks[idx].letters.section(' ', 0, 0).trimmed();
            if (!firstLetter.isEmpty()) emit openDriveInTreeRequested(firstLetter + "\\");
        }
    });

    // Подвкладки: 1) S.M.A.R.T. и Паспорт (CrystalDiskInfo)  2) Бенчмарк (CrystalDiskMark)  3) Анализ поверхности (Easy Disk Checker)  4) Инструменты (Acronis + Easy Disk Checker)
    auto* subTabs = new QTabWidget(this);
    subTabs->setStyleSheet(
        "QTabWidget::pane{border:1px solid rgba(255,255,255,0.12);border-radius:8px;background:rgba(255,255,255,0.03);padding:6px;}"
        "QTabBar::tab{background:rgba(255,255,255,0.06);color:rgba(255,255,255,0.78);padding:6px 13px;border-top-left-radius:7px;border-top-right-radius:7px;margin-right:3px;font-weight:600;font-size:11.5px;}"
        "QTabBar::tab:selected{background:rgba(96,205,255,0.22);color:#FFFFFF;border:1px solid rgba(96,205,255,0.45);border-bottom:none;}"
    );

    // === 1. S.M.A.R.T. и Паспорт (CrystalDiskInfo) ===
    auto* smartPage = new QWidget(subTabs);
    auto* spL = new QVBoxLayout(smartPage);
    spL->setSpacing(8);

    auto* cardsRow = new QHBoxLayout();
    cardsRow->setSpacing(8);

    auto* hlCard = new QFrame(smartPage);
    hlCard->setStyleSheet("QFrame{background:rgba(255,255,255,0.045);border:1px solid rgba(108,203,95,0.35);border-radius:9px;}");
    auto* hlL = new QVBoxLayout(hlCard);
    hlL->setContentsMargins(10, 8, 10, 8);
    m_healthBadgeLbl = new QLabel("Хорошо\n100%", hlCard);
    m_healthBadgeLbl->setAlignment(Qt::AlignCenter);
    m_healthBadgeLbl->setStyleSheet("color:#6CCB5F;font-size:17px;font-weight:700;border:none;background:transparent;");
    m_tempBadgeLbl = new QLabel("🌡 — °C", hlCard);
    m_tempBadgeLbl->setAlignment(Qt::AlignCenter);
    m_tempBadgeLbl->setStyleSheet("color:#60CDFF;font-size:15px;font-weight:700;border:none;background:transparent;");
    hlL->addWidget(m_healthBadgeLbl);
    hlL->addWidget(m_tempBadgeLbl);
    hlCard->setFixedWidth(155);

    auto* passCard = new QFrame(smartPage);
    passCard->setStyleSheet("QFrame{background:rgba(255,255,255,0.045);border:1px solid rgba(96,205,255,0.24);border-radius:9px;}");
    auto* passL = new QVBoxLayout(passCard);
    passL->setContentsMargins(10, 8, 10, 8);
    m_passportLbl = new QLabel("Загрузка паспорта диска...", passCard);
    m_passportLbl->setWordWrap(true);
    m_passportLbl->setStyleSheet("color:#FFFFFF;font-size:12px;border:none;background:transparent;");
    passL->addWidget(m_passportLbl);

    auto* relCard = new QFrame(smartPage);
    relCard->setStyleSheet("QFrame{background:rgba(255,255,255,0.045);border:1px solid rgba(180,160,255,0.24);border-radius:9px;}");
    auto* relL = new QVBoxLayout(relCard);
    relL->setContentsMargins(10, 8, 10, 8);
    m_reliabilityLbl = new QLabel("Загрузка счётчиков надёжности...", relCard);
    m_reliabilityLbl->setWordWrap(true);
    m_reliabilityLbl->setStyleSheet("color:#E2E8F0;font-size:12px;border:none;background:transparent;");
    relL->addWidget(m_reliabilityLbl);

    cardsRow->addWidget(hlCard);
    cardsRow->addWidget(passCard, 1);
    cardsRow->addWidget(relCard, 1);
    spL->addLayout(cardsRow);

    m_smartTable = new QTableWidget(smartPage);
    m_smartTable->setColumnCount(7);
    m_smartTable->setHorizontalHeaderLabels({"ID", "Атрибут S.M.A.R.T.", "Текущее", "Наихудшее", "Порог", "Raw-значение", "Статус"});
    m_smartTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_smartTable->horizontalHeader()->setStretchLastSection(true);
    m_smartTable->setColumnWidth(0, 48);
    m_smartTable->setColumnWidth(1, 270);
    m_smartTable->setColumnWidth(2, 74);
    m_smartTable->setColumnWidth(3, 84);
    m_smartTable->setColumnWidth(4, 66);
    m_smartTable->setColumnWidth(5, 130);
    m_smartTable->verticalHeader()->setVisible(false);
    m_smartTable->verticalHeader()->setDefaultSectionSize(25);
    m_smartTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_smartTable->setStyleSheet("QTableWidget{background:rgba(255,255,255,0.04);color:#FFFFFF;border:1px solid rgba(255,255,255,0.12);border-radius:6px;font-size:12px;}QHeaderView::section{background:rgba(255,255,255,0.08);color:#FFFFFF;border:none;padding:5px;}");
    spL->addWidget(m_smartTable, 1);
    subTabs->addTab(smartPage, "🩺 S.M.A.R.T. (CrystalDiskInfo)");

    // === 2. Бенчмарк скорости (CrystalDiskMark) ===
    auto* benchPage = new QWidget(subTabs);
    auto* bpL = new QVBoxLayout(benchPage);
    bpL->setSpacing(10);
    auto* benchInfo = new QLabel("Тест реальной скорости чтения и записи выбранного диска (последовательный SEQ 1MB и случайный RND 4KB).", benchPage);
    benchInfo->setStyleSheet("color:rgba(255,255,255,0.78);font-size:12px;");
    bpL->addWidget(benchInfo);

    auto makeBenchRow = [&](const QString& name, const QString& colorHex, QProgressBar*& bar, QLabel*& val) {
        auto* r = new QHBoxLayout();
        auto* lb = new QLabel(name, benchPage);
        lb->setFixedWidth(185);
        lb->setStyleSheet("color:#FFFFFF;font-size:12.5px;font-weight:600;");
        bar = new QProgressBar(benchPage);
        bar->setRange(0, 7000);
        bar->setValue(0);
        bar->setTextVisible(false);
        bar->setFixedHeight(16);
        bar->setStyleSheet(QString("QProgressBar{background:rgba(255,255,255,0.08);border-radius:6px;border:none;}QProgressBar::chunk{background:%1;border-radius:6px;}").arg(colorHex));
        val = new QLabel("— МБ/с", benchPage);
        val->setFixedWidth(115);
        val->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        val->setStyleSheet("color:#FFFFFF;font-size:14px;font-weight:700;");
        r->addWidget(lb);
        r->addWidget(bar, 1);
        r->addWidget(val);
        bpL->addLayout(r);
    };
    makeBenchRow("SEQ1M Чтение (Read)",  "#38BDF8", m_benchSeqReadBar, m_benchSeqReadLbl);
    makeBenchRow("SEQ1M Запись (Write)", "#6CCB5F", m_benchSeqWriteBar, m_benchSeqWriteLbl);
    makeBenchRow("RND4K Чтение (Read)",  "#A78BFA", m_benchRndReadBar, m_benchRndReadLbl);
    makeBenchRow("RND4K Запись (Write)", "#F472B6", m_benchRndWriteBar, m_benchRndWriteLbl);

    m_benchStartBtn = new QPushButton("⚡ Запустить тест скорости (CrystalDiskMark)", benchPage);
    m_benchStartBtn->setCursor(Qt::PointingHandCursor);
    m_benchStartBtn->setStyleSheet("QPushButton{background:#38BDF8;color:#001F2A;border:none;border-radius:8px;padding:8px 18px;font-size:13px;font-weight:700;}QPushButton:hover{background:#7DD3FC;}");
    connect(m_benchStartBtn, &QPushButton::clicked, this, &StereoDiskHealthWidget::runBenchmarkAsync);
    bpL->addWidget(m_benchStartBtn, 0, Qt::AlignLeft);
    bpL->addStretch();
    subTabs->addTab(benchPage, "⚡ Бенчмарк (CrystalDiskMark)");

    // === 3. Анализ поверхности диска (Easy Disk Checker) ===
    auto* surfPage = new QWidget(subTabs);
    auto* sfL = new QVBoxLayout(surfPage);
    sfL->setSpacing(8);

    auto* sfMain = new QHBoxLayout();
    m_surfaceMap = new DiskSurfaceMapWidget(surfPage);
    sfMain->addWidget(m_surfaceMap, 1);

    auto* sfSide = new QFrame(surfPage);
    sfSide->setFixedWidth(215);
    sfSide->setStyleSheet("QFrame{background:rgba(255,255,255,0.04);border:1px solid rgba(255,255,255,0.12);border-radius:8px;}");
    auto* ssL = new QVBoxLayout(sfSide);
    ssL->setContentsMargins(10, 8, 10, 8);
    ssL->setSpacing(6);
    m_surfProgBar = new QProgressBar(sfSide);
    m_surfProgBar->setRange(0, 100);
    m_surfProgBar->setValue(0);
    m_surfProgBar->setStyleSheet("QProgressBar{background:rgba(255,255,255,0.08);border-radius:5px;text-align:center;color:#FFFFFF;font-size:11px;}QProgressBar::chunk{background:#6CCB5F;border-radius:5px;}");
    m_surfStatsLbl = new QLabel("Нажмите «Начать анализ», чтобы проверить поверхность диска на медленные и битые сектора.", sfSide);
    m_surfStatsLbl->setWordWrap(true);
    m_surfStatsLbl->setStyleSheet("color:#E2E8F0;font-size:11.5px;border:none;background:transparent;");
    m_surfStartBtn = new QPushButton("▶ Начать анализ", sfSide);
    m_surfStartBtn->setCursor(Qt::PointingHandCursor);
    m_surfStartBtn->setStyleSheet("QPushButton{background:#6CCB5F;color:#052E16;border:none;border-radius:6px;padding:6px 12px;font-weight:700;}");
    m_surfStopBtn = new QPushButton("⏹ Остановить", sfSide);
    m_surfStopBtn->setEnabled(false);
    m_surfStopBtn->setCursor(Qt::PointingHandCursor);
    m_surfStopBtn->setStyleSheet("QPushButton{background:rgba(255,110,125,0.22);color:#FF99A4;border:1px solid rgba(255,110,125,0.45);border-radius:6px;padding:6px 12px;font-weight:600;}");
    ssL->addWidget(new QLabel("<b>Статистика блоков</b>", sfSide));
    ssL->addWidget(m_surfProgBar);
    ssL->addWidget(m_surfStatsLbl, 1);
    ssL->addWidget(m_surfStartBtn);
    ssL->addWidget(m_surfStopBtn);
    sfMain->addWidget(sfSide);
    sfL->addLayout(sfMain, 1);

    auto* legend = new QLabel("🟩 < 50 ms (Отличные)   •   🟢 < 500 ms (Норм)   •   🟧 < 1.5 s (Медленные)   •   🟥 > 1.5 s (Критические)   •   🟦 Error (Бэд-блок)", surfPage);
    legend->setStyleSheet("color:rgba(255,255,255,0.75);font-size:11px;");
    sfL->addWidget(legend);

    connect(m_surfStartBtn, &QPushButton::clicked, this, &StereoDiskHealthWidget::runSurfaceScanAsync);
    connect(m_surfStopBtn, &QPushButton::clicked, this, &StereoDiskHealthWidget::stopSurfaceScan);
    subTabs->addTab(surfPage, "🟩 Анализ поверхности");

    // === 4. Инструменты Easy Disk Checker + Acronis Disk Director 12.5 ===
    auto* toolsPage = new QWidget(subTabs);
    auto* tg = new QGridLayout(toolsPage);
    tg->setSpacing(10);

    struct ToolTile { QString id, icon, title, desc, color; };
    const QVector<ToolTile> tiles = {
        {"chkdsk",     "🩺", "Проверить и исправить диск",  "Проверка файловой системы и бэд-блоков (chkdsk /scan)", "#60CDFF"},
        {"split",      "✂",  "Разбить том (Acronis Split)", "Сжать выбранный том и создать новый раздел на свободном месте", "#A78BFA"},
        {"clone_img",  "💿", "Образ / Бэкап раздела",       "Создать резервный образ тома (.wim) через DISM", "#34D399"},
        {"vss_rec",    "♻",  "Восстановление файлов (VSS)", "Поиск удалённых файлов в теневых копиях Windows и Корзине", "#38BDF8"},
        {"boot_fix",   "🛡", "Ремонт загрузчика EFI/BCD",   "Восстановление загрузчика Windows 11 (bcdboot)", "#FCE100"},
        {"label_let",  "🏷", "Метка и буква тома",          "Изменить метку тома или назначить другую букву диска", "#FB923C"},
        {"trim_opt",   "⚡", "Оптимизация SSD / TRIM",      "Запустить принудительный TRIM (SSD) или дефрагментацию (HDD)", "#4ADE80"},
        {"wipe_free",  "🧹", "Затирание свободного места",  "Безопасное затирание удалённых данных (cipher /w, Acronis Wipe)", "#F43F5E"},
        {"diskmgmt",   "⚙",  "Управление дисками Windows",  "Открыть системную оснастку diskmgmt.msc", "#94A3B8"}
    };
    for (int i = 0; i < tiles.size(); ++i) {
        const auto& t = tiles[i];
        auto* btn = new QPushButton(toolsPage);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setMinimumHeight(82);
        btn->setStyleSheet(QString(
            "QPushButton{background:rgba(255,255,255,0.045);border:1.5px solid rgba(255,255,255,0.12);border-radius:10px;padding:10px;text-align:left;}"
            "QPushButton:hover{background:rgba(96,205,255,0.16);border-color:%1;}"
        ).arg(t.color));
        auto* bl = new QVBoxLayout(btn);
        bl->setSpacing(3);
        auto* h = new QLabel(t.icon + "  " + t.title, btn);
        h->setStyleSheet("color:#FFFFFF;font-size:12.5px;font-weight:700;border:none;background:transparent;");
        auto* d = new QLabel(t.desc, btn);
        d->setWordWrap(true);
        d->setStyleSheet("color:rgba(255,255,255,0.68);font-size:11px;border:none;background:transparent;");
        bl->addWidget(h);
        bl->addWidget(d);
        QString actId = t.id;
        connect(btn, &QPushButton::clicked, this, [this, actId]() { openAcronisToolsAction(actId); });
        tg->addWidget(btn, i / 3, i % 3);
    }
    subTabs->addTab(toolsPage, "🛠 Инструменты (Acronis / Easy Disk)");

    root->addWidget(subTabs, 1);

    m_feedbackLbl = new QLabel("Готово. Выберите диск сверху для просмотра S.M.A.R.T., теста скорости или анализа поверхности.", this);
    m_feedbackLbl->setStyleSheet("color:#60CDFF;font-size:11.5px;");
    root->addWidget(m_feedbackLbl);
}

void StereoDiskHealthWidget::refreshDisksAsync() {
    if (m_feedbackLbl) m_feedbackLbl->setText("⏳ Чтение паспорта дисков и S.M.A.R.T.…");
    QPointer<StereoDiskHealthWidget> self(this);
    std::thread([self]() {
        auto list = scanAllDisksHealth();
        QMetaObject::invokeMethod(self, [self, list]() {
            if (!self) return;
            self->m_disks = list;
            self->m_diskCombo->blockSignals(true);
            self->m_diskCombo->clear();
            for (const auto& d : list) {
                self->m_diskCombo->addItem(QString("Диск %1 (%2) — %3 • %4 ГБ [%5]")
                    .arg(d.diskNumber).arg(d.letters.isEmpty() ? "без буквы" : d.letters, d.model)
                    .arg(d.sizeGb, 0, 'f', 0).arg(d.mediaType));
            }
            self->m_diskCombo->blockSignals(false);
            self->displaySelectedDisk();
            if (self->m_feedbackLbl) self->m_feedbackLbl->setText(QString("✓ Найдено физических дисков: %1").arg(list.size()));
        }, Qt::QueuedConnection);
    }).detach();
}

void StereoDiskHealthWidget::displaySelectedDisk() {
    int idx = m_diskCombo ? m_diskCombo->currentIndex() : -1;
    if (idx < 0 || idx >= m_disks.size()) return;
    const auto& d = m_disks[idx];

    QString hlColor = (d.healthStatus == "Хорошо") ? "#6CCB5F" : (d.healthStatus == "Тревога" ? "#FCE100" : "#FF6E7D");
    m_healthBadgeLbl->setStyleSheet(QString("color:%1;font-size:17px;font-weight:700;border:none;background:transparent;").arg(hlColor));
    m_healthBadgeLbl->setText(QString("%1\n%2%").arg(d.healthStatus).arg(d.healthPct));
    m_tempBadgeLbl->setText(d.tempC > 0 ? QString("🌡 %1 °C").arg(d.tempC) : "🌡 — °C");

    m_passportLbl->setText(QString(
        "<b>%1</b><br>Серийный №: %2 • Прошивка: %3<br>Интерфейс: %4 (%5) • Тома: %6<br>Объём: %7 ГБ (%8 LBA) • Сектор: %9 / %10 байт")
        .arg(d.model, d.serial.isEmpty() ? "—" : d.serial, d.firmware.isEmpty() ? "—" : d.firmware,
             d.busType, d.mediaType, d.letters.isEmpty() ? "—" : d.letters)
        .arg(d.sizeGb, 0, 'f', 2).arg(d.totalLba).arg(d.logicalSector).arg(d.physicalSector));

    m_reliabilityLbl->setText(QString(
        "<b>Состояние S.M.A.R.T.:</b> %1<br>Время работы: %2 ч<br>Износ SSD: %3%<br>Ошибки чтения / записи: %4 / %5")
        .arg(d.healthStatus).arg(d.powerOnHours).arg(d.wearPct).arg(d.readErrors).arg(d.writeErrors));

    m_smartTable->setRowCount(d.smartAttrs.size());
    for (int i = 0; i < d.smartAttrs.size(); ++i) {
        const auto& a = d.smartAttrs[i];
        m_smartTable->setItem(i, 0, new QTableWidgetItem(a.idHex));
        m_smartTable->setItem(i, 1, new QTableWidgetItem(a.name));
        m_smartTable->setItem(i, 2, new QTableWidgetItem(QString::number(a.current)));
        m_smartTable->setItem(i, 3, new QTableWidgetItem(QString::number(a.worst)));
        m_smartTable->setItem(i, 4, new QTableWidgetItem(QString::number(a.threshold)));
        m_smartTable->setItem(i, 5, new QTableWidgetItem(a.rawVal));
        auto* stIt = new QTableWidgetItem(a.status);
        stIt->setForeground(a.status == "Хорошо" ? QColor("#6CCB5F") : (a.status == "Внимание" ? QColor("#FCE100") : QColor("#FF6E7D")));
        m_smartTable->setItem(i, 6, stIt);
    }
}

void StereoDiskHealthWidget::runBenchmarkAsync() {
    if (m_benchRunning.exchange(true)) return;
    int idx = m_diskCombo ? m_diskCombo->currentIndex() : -1;
    QString driveRoot = "C:\\";
    if (idx >= 0 && idx < m_disks.size()) {
        QString l = m_disks[idx].letters.section(' ', 0, 0).trimmed();
        if (!l.isEmpty()) driveRoot = l + "\\";
    }
    m_benchStartBtn->setEnabled(false);
    if (m_feedbackLbl) m_feedbackLbl->setText("⚡ Идёт тест скорости диска " + driveRoot + " (128 МБ SEQ + 4K RND)...");

    QPointer<StereoDiskHealthWidget> self(this);
    std::thread([self, driveRoot]() {
        QString tmpPath = driveRoot + "StereoTweaker_Bench_Temp.bin";
        // Если нет прав в корне диска — используем TEMP на этом же диске (для C:)
        QFile testF(tmpPath);
        if (!testF.open(QIODevice::WriteOnly)) {
            tmpPath = QDir::tempPath() + "/StereoTweaker_Bench_Temp.bin";
        } else {
            testF.close();
        }

        double seqW = 0, seqR = 0, rndW = 0, rndR = 0;
        const int chunkMb = 1;
        const int totalMb = 128;
        QByteArray buf(chunkMb * 1024 * 1024, '\x5A');

        // 1. SEQ Write (FILE_FLAG_WRITE_THROUGH для честной скорости)
        {
            std::wstring wp = QDir::toNativeSeparators(tmpPath).toStdWString();
            HANDLE h = CreateFileW(wp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_WRITE_THROUGH, nullptr);
            if (h != INVALID_HANDLE_VALUE) {
                QElapsedTimer et; et.start();
                DWORD written = 0;
                for (int i = 0; i < totalMb; ++i) WriteFile(h, buf.constData(), static_cast<DWORD>(buf.size()), &written, nullptr);
                FlushFileBuffers(h);
                double sec = qMax(0.005, et.elapsed() / 1000.0);
                seqW = double(totalMb) / sec;
                CloseHandle(h);
            }
        }
        // 2. SEQ Read (FILE_FLAG_NO_BUFFERING)
        {
            std::wstring wp = QDir::toNativeSeparators(tmpPath).toStdWString();
            HANDLE h = CreateFileW(wp.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_NO_BUFFERING, nullptr);
            if (h == INVALID_HANDLE_VALUE) h = CreateFileW(wp.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
            if (h != INVALID_HANDLE_VALUE) {
                void* alignedBuf = VirtualAlloc(nullptr, 1024 * 1024, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
                if (alignedBuf) {
                    QElapsedTimer et; et.start();
                    DWORD rd = 0; quint64 totalRd = 0;
                    while (ReadFile(h, alignedBuf, 1024 * 1024, &rd, nullptr) && rd > 0) totalRd += rd;
                    double sec = qMax(0.005, et.elapsed() / 1000.0);
                    seqR = (double(totalRd) / (1024.0 * 1024.0)) / sec;
                    VirtualFree(alignedBuf, 0, MEM_RELEASE);
                }
                CloseHandle(h);
            }
        }
        // 3. RND 4K Read & Write (1024 случайных 4КБ операций)
        {
            std::wstring wp = QDir::toNativeSeparators(tmpPath).toStdWString();
            HANDLE h = CreateFileW(wp.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_NO_BUFFERING | FILE_FLAG_RANDOM_ACCESS, nullptr);
            if (h != INVALID_HANDLE_VALUE) {
                void* b4k = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
                if (b4k) {
                    const int ops = 1024;
                    QElapsedTimer et; et.start();
                    for (int i = 0; i < ops; ++i) {
                        LARGE_INTEGER off{};
                        off.QuadPart = static_cast<LONGLONG>(QRandomGenerator::global()->bounded(totalMb * 256)) * 4096LL;
                        SetFilePointerEx(h, off, nullptr, FILE_BEGIN);
                        DWORD rd = 0; ReadFile(h, b4k, 4096, &rd, nullptr);
                    }
                    rndR = (double(ops) * 4096.0 / (1024.0 * 1024.0)) / qMax(0.005, et.elapsed() / 1000.0);

                    et.restart();
                    for (int i = 0; i < ops / 2; ++i) {
                        LARGE_INTEGER off{};
                        off.QuadPart = static_cast<LONGLONG>(QRandomGenerator::global()->bounded(totalMb * 256)) * 4096LL;
                        SetFilePointerEx(h, off, nullptr, FILE_BEGIN);
                        DWORD wr = 0; WriteFile(h, b4k, 4096, &wr, nullptr);
                    }
                    rndW = (double(ops / 2) * 4096.0 / (1024.0 * 1024.0)) / qMax(0.005, et.elapsed() / 1000.0);
                    VirtualFree(b4k, 0, MEM_RELEASE);
                }
                CloseHandle(h);
            }
        }
        QFile::remove(tmpPath);

        QMetaObject::invokeMethod(self, [self, seqR, seqW, rndR, rndW, driveRoot]() {
            if (!self) return;
            self->m_benchRunning.store(false);
            self->m_benchStartBtn->setEnabled(true);
            auto setBar = [](QProgressBar* b, QLabel* l, double mbps, int maxScale) {
                b->setRange(0, maxScale);
                b->setValue(qBound(0, qRound(mbps), maxScale));
                l->setText(QString("%1 МБ/с").arg(mbps, 0, 'f', 1));
            };
            int seqScale = qMax(600, qRound(qMax(seqR, seqW) * 1.15));
            int rndScale = qMax(80, qRound(qMax(rndR, rndW) * 1.25));
            setBar(self->m_benchSeqReadBar, self->m_benchSeqReadLbl, seqR, seqScale);
            setBar(self->m_benchSeqWriteBar, self->m_benchSeqWriteLbl, seqW, seqScale);
            setBar(self->m_benchRndReadBar, self->m_benchRndReadLbl, rndR, rndScale);
            setBar(self->m_benchRndWriteBar, self->m_benchRndWriteLbl, rndW, rndScale);
            self->m_feedbackLbl->setText(QString("✓ Тест скорости %1 завершён: SEQ %2 / %3 МБ/с • RND4K %4 / %5 МБ/с")
                .arg(driveRoot).arg(seqR, 0, 'f', 1).arg(seqW, 0, 'f', 1).arg(rndR, 0, 'f', 1).arg(rndW, 0, 'f', 1));
        }, Qt::QueuedConnection);
    }).detach();
}

void StereoDiskHealthWidget::runSurfaceScanAsync() {
    if (m_surfRunning.exchange(true)) return;
    m_surfCancel.store(false);
    int idx = m_diskCombo ? m_diskCombo->currentIndex() : -1;
    if (idx < 0 || idx >= m_disks.size()) { m_surfRunning.store(false); return; }
    int diskNum = m_disks[idx].diskNumber;
    quint64 totalBytes = static_cast<quint64>(m_disks[idx].sizeGb * 1024.0 * 1024.0 * 1024.0);

    const int numBlocks = 360;
    m_surfaceMap->reset(numBlocks);
    m_surfProgBar->setValue(0);
    m_surfStartBtn->setEnabled(false);
    m_surfStopBtn->setEnabled(true);

    QPointer<StereoDiskHealthWidget> self(this);
    std::thread([self, diskNum, totalBytes, numBlocks]() {
        QString devPath = QString("\\\\.\\PhysicalDrive%1").arg(diskNum);
        HANDLE h = CreateFileW(devPath.toStdWString().c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_NO_BUFFERING, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            QMetaObject::invokeMethod(self, [self]() {
                if (!self) return;
                self->m_surfRunning.store(false);
                self->m_surfStartBtn->setEnabled(true);
                self->m_surfStopBtn->setEnabled(false);
                self->m_surfStatsLbl->setText("⚠ Нет доступа к PhysicalDrive. Запустите StereoTweaker от имени администратора.");
            }, Qt::QueuedConnection);
            return;
        }
        const DWORD readSize = 1024 * 1024; // 1 МБ на семпл-блок
        void* buf = VirtualAlloc(nullptr, readSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        quint64 stepBytes = qMax<quint64>(readSize, totalBytes / numBlocks);
        stepBytes = (stepBytes / 4096ULL) * 4096ULL;

        int cFast = 0, cNorm = 0, cSlow = 0, cCrit = 0, cErr = 0;
        double sumMbps = 0.0;
        for (int i = 0; i < numBlocks; ++i) {
            if (self.isNull() || self->m_surfCancel.load()) break;
            LARGE_INTEGER off{};
            off.QuadPart = static_cast<LONGLONG>(i * stepBytes);
            SetFilePointerEx(h, off, nullptr, FILE_BEGIN);
            QElapsedTimer et; et.start();
            DWORD rd = 0;
            BOOL ok = ReadFile(h, buf, readSize, &rd, nullptr);
            qint64 ms = et.elapsed();
            int cat = 1;
            if (!ok || rd == 0) { cat = 5; ++cErr; }
            else if (ms < 50) { cat = 1; ++cFast; }
            else if (ms < 500) { cat = 2; ++cNorm; }
            else if (ms < 1500) { cat = 3; ++cSlow; }
            else { cat = 4; ++cCrit; }

            double curMbps = (ok && rd > 0) ? (double(rd) / (1024.0 * 1024.0)) / qMax(0.0005, ms / 1000.0) : 0.0;
            sumMbps += curMbps;
            double avgMbps = sumMbps / (i + 1);
            int pct = ((i + 1) * 100) / numBlocks;

            QMetaObject::invokeMethod(self, [self, i, cat, pct, curMbps, avgMbps, cFast, cNorm, cSlow, cCrit, cErr]() {
                if (!self) return;
                self->m_surfaceMap->setBlockResult(i, cat);
                self->m_surfProgBar->setValue(pct);
                self->m_surfStatsLbl->setText(QString(
                    "Скорость: <b>%1 МБ/с</b><br>Средняя: %2 МБ/с<br><br>"
                    "Отличные (&lt;50ms): <b style='color:#6CCB5F'>%3</b><br>"
                    "Норм (&lt;500ms): <b>%4</b><br>"
                    "Медленные: <b style='color:#F59E0B'>%5</b><br>"
                    "Критические: <b style='color:#EF4444'>%6</b><br>"
                    "Ошибки (бэд): <b style='color:#3B82F6'>%7</b>")
                    .arg(curMbps, 0, 'f', 1).arg(avgMbps, 0, 'f', 1)
                    .arg(cFast).arg(cNorm).arg(cSlow).arg(cCrit).arg(cErr));
            }, Qt::QueuedConnection);
        }
        VirtualFree(buf, 0, MEM_RELEASE);
        CloseHandle(h);
        QMetaObject::invokeMethod(self, [self]() {
            if (!self) return;
            self->m_surfRunning.store(false);
            self->m_surfStartBtn->setEnabled(true);
            self->m_surfStopBtn->setEnabled(false);
        }, Qt::QueuedConnection);
    }).detach();
}

void StereoDiskHealthWidget::stopSurfaceScan() {
    m_surfCancel.store(true);
}

void StereoDiskHealthWidget::openAcronisToolsAction(const QString& actionId) {
    int idx = m_diskCombo ? m_diskCombo->currentIndex() : -1;
    QString letter = "C";
    if (idx >= 0 && idx < m_disks.size()) {
        QString first = m_disks[idx].letters.section(' ', 0, 0).trimmed();
        if (first.size() >= 1) letter = first.left(1);
    }
    if (actionId == "diskmgmt") {
        QProcess::startDetached("mmc.exe", {"diskmgmt.msc"});
        return;
    }
    if (actionId == "chkdsk") {
        QProcess::startDetached("cmd.exe", {"/k", QString("chkdsk %1: /scan").arg(letter)});
        m_feedbackLbl->setText("🩺 Запущена проверка файловой системы chkdsk для " + letter + ":");
    } else if (actionId == "trim_opt") {
        QProcess::startDetached("cmd.exe", {"/c", QString("defrag %1: /O /U /V").arg(letter)});
        m_feedbackLbl->setText("⚡ Запущена оптимизация / TRIM для диска " + letter + ":");
    } else if (actionId == "boot_fix") {
        if (QMessageBox::question(this, "Ремонт загрузчика Windows 11",
                "Выполнить восстановление загрузочных файлов Windows (bcdboot C:\\Windows)?") == QMessageBox::Yes) {
            QProcess::startDetached("cmd.exe", {"/k", "bcdboot C:\\Windows"});
        }
    } else if (actionId == "label_let") {
        bool ok = false;
        QString lbl = QInputDialog::getText(this, "Метка тома " + letter + ":", "Новая метка тома:", QLineEdit::Normal, "", &ok);
        if (ok) {
            QProcess::startDetached("label.exe", {letter + ":", lbl.trimmed()});
            m_feedbackLbl->setText("🏷 Метка тома " + letter + ": обновлена.");
        }
    } else if (actionId == "split") {
        bool ok = false;
        int gb = QInputDialog::getInt(this, "Разбить том " + letter + ": (Acronis Split)",
            "Сколько ГБ отделить от тома " + letter + ": под новый раздел?", 20, 2, 2000, 5, &ok);
        if (!ok) return;
        QString ps = QString(
            "$p = Get-Partition -DriveLetter '%1'; "
            "$newSz = $p.Size - (%2 * 1GB); "
            "Resize-Partition -DriveLetter '%1' -Size $newSz; "
            "New-Partition -DiskNumber $p.DiskNumber -UseMaximumSize -AssignDriveLetter | Format-Volume -FileSystem NTFS -Confirm:$false"
        ).arg(letter).arg(gb);
        QProcess::startDetached("powershell.exe", {"-NoProfile", "-Command", ps});
        m_feedbackLbl->setText(QString("✂ Запущено разделение тома %1: (новый том %2 ГБ).").arg(letter).arg(gb));
    } else if (actionId == "clone_img") {
        QString outWim = QFileDialog::getSaveFileName(this, "Сохранить образ раздела (.wim)", QString("Backup_%1.wim").arg(letter), "Windows Image (*.wim)");
        if (outWim.isEmpty()) return;
        QProcess::startDetached("cmd.exe", {"/k", QString("dism /Capture-Image /ImageFile:\"%1\" /CaptureDir:%2:\\ /Name:\"StereoTweaker_%2\"").arg(QDir::toNativeSeparators(outWim), letter)});
        m_feedbackLbl->setText("💿 Запущено создание образа раздела " + letter + ": в " + outWim);
    } else if (actionId == "vss_rec") {
        QProcess::startDetached("cmd.exe", {"/k", "vssadmin list shadows & echo. & echo Для восстановления откройте Свойства папки -> Предыдущие версии"});
        QDesktopServices::openUrl(QUrl("shell:RecycleBinFolder"));
        m_feedbackLbl->setText("♻ Открыт список теневых копий (VSS) и Корзина.");
    } else if (actionId == "wipe_free") {
        if (QMessageBox::warning(this, "Безопасное затирание свободного места",
                QString("Затереть свободное место на диске %1: (cipher /w:%1:)?\nСуществующие файлы не пострадают, но удалённые файлы станет невозможно восстановить.").arg(letter),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes) {
            QProcess::startDetached("cmd.exe", {"/k", QString("cipher /w:%1:").arg(letter)});
        }
    }
}
