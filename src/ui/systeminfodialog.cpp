/*
 * DataClonePro - System Info Dialog Implementation
 * Copyright (C) 2026
 */

#include "systeminfodialog.h"
#include "darkwindow.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QLabel>
#include <QGroupBox>
#include <QPainter>
#include <QStorageInfo>
#include <QNetworkInterface>
#include <QSysInfo>
#include <QMetaObject>
#include <QScrollArea>
#include <QScrollBar>
#include <QCloseEvent>
#include <QShowEvent>
#include <QProcess>
#include <QDateTime>
#include <QElapsedTimer>
#include <QRegularExpression>
#include <QFile>
#include <QDir>

#ifdef Q_OS_WIN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00  
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <netioapi.h>
#if defined(_MSC_VER)
#pragma comment(lib, "Iphlpapi.lib")
#pragma comment(lib, "ws2_32.lib")
#endif
#endif

#ifdef Q_OS_MAC
#include <mach/mach.h>
#include <mach/processor_info.h>
#include <mach/mach_host.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <net/if_dl.h>
#endif

#ifdef Q_OS_LINUX
#include <fstream>
#include <string>
#endif



UsageBar::UsageBar(const QString& label, QWidget* parent)
    : QWidget(parent)
    , m_label(label)
    , m_value(0)
    , m_secondaryValue(0)
    , m_color(100, 200, 255)
    , m_secondaryColor(60, 140, 180)
{
    setMinimumHeight(35);
    setMaximumHeight(35);
}

void UsageBar::setValue(double percent)
{
    m_value = qBound(0.0, percent, 100.0);
    update();
}

void UsageBar::setSecondaryValue(double percent)
{
    m_secondaryValue = qBound(0.0, percent, 100.0);
    update();
}

void UsageBar::setColor(const QColor& color)
{
    m_color = color;
    update();
}

void UsageBar::setSecondaryColor(const QColor& color)
{
    m_secondaryColor = color;
    update();
}

void UsageBar::setValueText(const QString& text)
{
    m_valueText = text;
    update();
}

void UsageBar::setLabel(const QString& label)
{
    m_label = label;
    update();
}

void UsageBar::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    
    int labelWidth = 80;
    int barX = labelWidth + 10;
    int barWidth = width() - barX - 10;  
    int barHeight = 16;
    int barY = 2;  
    
    
    painter.setPen(QColor(200, 200, 200));
#ifdef Q_OS_MAC
    QFont labelFont("Helvetica Neue", 9);
#else
    QFont labelFont("Segoe UI", 9);
#endif
    painter.setFont(labelFont);
    QFontMetrics labelFm(labelFont);
    QString elidedLabel = labelFm.elidedText(m_label, Qt::ElideRight, labelWidth);
    painter.drawText(QRect(8, 0, labelWidth, barHeight + barY), Qt::AlignVCenter | Qt::AlignLeft, elidedLabel);
    
    
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(40, 40, 45));
    painter.drawRoundedRect(barX, barY, barWidth, barHeight, 3, 3);
    
    
    if (m_secondaryValue > 0) {
        int secondaryWidth = static_cast<int>(barWidth * m_secondaryValue / 100.0);
        painter.setBrush(m_secondaryColor);
        painter.drawRoundedRect(barX, barY, secondaryWidth, barHeight, 3, 3);
    }
    
    
    if (m_value > 0) {
        int valueWidth = static_cast<int>(barWidth * m_value / 100.0);
        painter.setBrush(m_color);
        painter.drawRoundedRect(barX, barY, valueWidth, barHeight, 3, 3);
    }
    
    
    if (!m_valueText.isEmpty()) {
        painter.setPen(QColor(150, 150, 150));
#ifdef Q_OS_MAC
        QFont valueFont("Helvetica Neue", 8);
#else
        QFont valueFont("Segoe UI", 8);
#endif
        painter.setFont(valueFont);
        painter.drawText(QRect(barX, barY + barHeight + 2, barWidth, height() - barY - barHeight - 2), 
                         Qt::AlignTop | Qt::AlignRight, m_valueText);
    }
}




SystemInfoWorker::SystemInfoWorker(QObject* parent)
    : QObject(parent)
    , m_lastCpuIdle(0)
    , m_lastCpuTotal(0)
    , m_lastBytesSent(0)
    , m_lastBytesReceived(0)
    , m_lastNetworkTime(0)
{
}

SystemInfoWorker::~SystemInfoWorker() = default;

void SystemInfoWorker::collectInfo()
{
    
    struct FinishNotifier {
        SystemInfoWorker* worker;
        ~FinishNotifier() { emit worker->collectionFinished(); }
    } finishNotifier{this};

    if (m_cancelled.load()) return;
    SystemInfoData data;
    
    
    data.cpuUsage = getCpuUsage();
    data.cpuInfo = QString("%1 - %2 cores")
        .arg(QSysInfo::currentCpuArchitecture())
        .arg(QThread::idealThreadCount());
    
    if (m_cancelled.load()) return;

    
    data.memoryUsage = getMemoryUsage(data.memTotal, data.memUsed, data.memAvailable);
    
    if (m_cancelled.load()) return;

    
    data.networkInfo = getNetworkInfo();
    data.networkUploadBytesPerSec = 0.0;
    data.networkDownloadBytesPerSec = 0.0;
    getNetworkSpeed(data.networkUploadBytesPerSec, data.networkDownloadBytesPerSec);
    
    if (m_cancelled.load()) return;

    
    data.disks = getDiskInfo();
    
    if (m_cancelled.load()) return;

    emit infoCollected(data);
}

double SystemInfoWorker::getCpuUsage()
{
#ifdef Q_OS_WIN
    FILETIME idleTime, kernelTime, userTime;
    if (GetSystemTimes(&idleTime, &kernelTime, &userTime)) {
        qint64 idle = (static_cast<qint64>(idleTime.dwHighDateTime) << 32) | idleTime.dwLowDateTime;
        qint64 kernel = (static_cast<qint64>(kernelTime.dwHighDateTime) << 32) | kernelTime.dwLowDateTime;
        qint64 user = (static_cast<qint64>(userTime.dwHighDateTime) << 32) | userTime.dwLowDateTime;
        qint64 total = kernel + user;
        
        if (m_lastCpuTotal > 0) {
            qint64 totalDiff = total - m_lastCpuTotal;
            qint64 idleDiff = idle - m_lastCpuIdle;
            
            if (totalDiff > 0) {
                double usage = 100.0 * (1.0 - static_cast<double>(idleDiff) / totalDiff);
                m_lastCpuIdle = idle;
                m_lastCpuTotal = total;
                return usage;
            }
        }
        
        m_lastCpuIdle = idle;
        m_lastCpuTotal = total;
    }
#elif defined(Q_OS_MAC)
    
    host_cpu_load_info_data_t cpuInfo;
    mach_msg_type_number_t count = HOST_CPU_LOAD_INFO_COUNT;
    
    
    static const mach_port_t s_hostPort = mach_host_self();
    if (host_statistics(s_hostPort, HOST_CPU_LOAD_INFO,
                        (host_info_t)&cpuInfo, &count) == KERN_SUCCESS) {
        qint64 user = cpuInfo.cpu_ticks[CPU_STATE_USER];
        qint64 system = cpuInfo.cpu_ticks[CPU_STATE_SYSTEM];
        qint64 idle = cpuInfo.cpu_ticks[CPU_STATE_IDLE];
        qint64 nice = cpuInfo.cpu_ticks[CPU_STATE_NICE];
        qint64 total = user + system + idle + nice;
        
        if (m_lastCpuTotal > 0) {
            qint64 totalDiff = total - m_lastCpuTotal;
            qint64 idleDiff = idle - m_lastCpuIdle;
            
            if (totalDiff > 0) {
                double usage = 100.0 * (1.0 - static_cast<double>(idleDiff) / totalDiff);
                m_lastCpuIdle = idle;
                m_lastCpuTotal = total;
                return usage;
            }
        }
        
        m_lastCpuIdle = idle;
        m_lastCpuTotal = total;
    }
#endif
    return 0.0;
}

double SystemInfoWorker::getMemoryUsage(qint64& total, qint64& used, qint64& available)
{
    total = 0;
    used = 0;
    available = 0;
    
#ifdef Q_OS_WIN
    MEMORYSTATUSEX memInfo;
    memInfo.dwLength = sizeof(MEMORYSTATUSEX);
    if (GlobalMemoryStatusEx(&memInfo)) {
        total = memInfo.ullTotalPhys;
        available = memInfo.ullAvailPhys;
        used = total - available;
        return static_cast<double>(used) * 100.0 / total;
    }
#elif defined(Q_OS_MAC)
    
    int mib[2] = {CTL_HW, HW_MEMSIZE};
    int64_t physicalMemory;
    size_t length = sizeof(physicalMemory);
    if (sysctl(mib, 2, &physicalMemory, &length, NULL, 0) == 0) {
        total = physicalMemory;
        
        
        vm_size_t pageSize;
        vm_statistics64_data_t vmStats;
        mach_msg_type_number_t count = sizeof(vmStats) / sizeof(natural_t);
        
        
        static const mach_port_t s_hostPort = mach_host_self();
        host_page_size(s_hostPort, &pageSize);
        if (host_statistics64(s_hostPort, HOST_VM_INFO64,
                              (host_info64_t)&vmStats, &count) == KERN_SUCCESS) {
            
            
            available = (static_cast<qint64>(vmStats.free_count) + vmStats.inactive_count)
                * static_cast<qint64>(pageSize);
            used = total - available;
            return static_cast<double>(used) * 100.0 / total;
        }
    }
#endif
    return 0.0;
}

QString SystemInfoWorker::getNetworkInfo()
{
    for (const QNetworkInterface& iface : QNetworkInterface::allInterfaces()) {
        if (iface.flags().testFlag(QNetworkInterface::IsUp) &&
            iface.flags().testFlag(QNetworkInterface::IsRunning) &&
            !iface.flags().testFlag(QNetworkInterface::IsLoopBack)) {
            for (const QNetworkAddressEntry& entry : iface.addressEntries()) {
                if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol) {
                    return QString("%1: %2").arg(iface.humanReadableName()).arg(entry.ip().toString());
                }
            }
        }
    }
    return QString();
}

void SystemInfoWorker::getNetworkSpeed(double& uploadBytesPerSec, double& downloadBytesPerSec)
{
    uploadBytesPerSec = 0.0;
    downloadBytesPerSec = 0.0;
    
    qint64 totalBytesSent = 0;
    qint64 totalBytesReceived = 0;
    
#ifdef Q_OS_WIN
    
    
    PMIB_IF_TABLE2 pIfTable = NULL;
    
    if (GetIfTable2(&pIfTable) == NO_ERROR) {
        for (ULONG i = 0; i < pIfTable->NumEntries; i++) {
            MIB_IF_ROW2* pIfRow = &pIfTable->Table[i];
            
            
            if (pIfRow->Type == IF_TYPE_SOFTWARE_LOOPBACK || 
                pIfRow->Type == IF_TYPE_TUNNEL) {
                continue;
            }
            
            
            if (!pIfRow->InterfaceAndOperStatusFlags.HardwareInterface) {
                continue;
            }
            
            
            if (pIfRow->MediaConnectState != MediaConnectStateConnected) {
                continue;
            }
            
            totalBytesSent += pIfRow->OutOctets;
            totalBytesReceived += pIfRow->InOctets;
        }
        FreeMibTable(pIfTable);
    }
    
#elif defined(Q_OS_MAC)
    
    struct ifaddrs* ifap = NULL;
    if (getifaddrs(&ifap) == 0) {
        for (struct ifaddrs* ifa = ifap; ifa != NULL; ifa = ifa->ifa_next) {
            if (ifa->ifa_addr && ifa->ifa_addr->sa_family == AF_LINK) {
                struct if_data* if_data = (struct if_data*)ifa->ifa_data;
                if (if_data && (ifa->ifa_flags & IFF_UP) && !(ifa->ifa_flags & IFF_LOOPBACK)) {
                    totalBytesSent += if_data->ifi_obytes;
                    totalBytesReceived += if_data->ifi_ibytes;
                }
            }
        }
        freeifaddrs(ifap);
    }
    
#elif defined(Q_OS_LINUX)
    
    QDir netDir("/sys/class/net");
    if (netDir.exists()) {
        QStringList interfaces = netDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString& ifaceName : interfaces) {
            if (ifaceName == "lo") continue;
            
            QFile rxFile(QString("/sys/class/net/%1/statistics/rx_bytes").arg(ifaceName));
            QFile txFile(QString("/sys/class/net/%1/statistics/tx_bytes").arg(ifaceName));
            
            if (rxFile.open(QIODevice::ReadOnly)) {
                totalBytesReceived += rxFile.readAll().trimmed().toLongLong();
                rxFile.close();
            }
            if (txFile.open(QIODevice::ReadOnly)) {
                totalBytesSent += txFile.readAll().trimmed().toLongLong();
                txFile.close();
            }
        }
    }
#endif
    
    
    qint64 currentTime = QDateTime::currentMSecsSinceEpoch();
    
    if (m_lastNetworkTime > 0) {
        double timeDiffSec = (currentTime - m_lastNetworkTime) / 1000.0;
        if (timeDiffSec > 0.0) {
            qint64 sentDiff = totalBytesSent - m_lastBytesSent;
            qint64 recvDiff = totalBytesReceived - m_lastBytesReceived;
            
            
            if (sentDiff >= 0 && recvDiff >= 0) {
                uploadBytesPerSec = sentDiff / timeDiffSec;
                downloadBytesPerSec = recvDiff / timeDiffSec;
            }
        }
    }
    
    m_lastBytesSent = totalBytesSent;
    m_lastBytesReceived = totalBytesReceived;
    m_lastNetworkTime = currentTime;
}

QVector<DiskInfo> SystemInfoWorker::getDiskInfo()
{
    QVector<DiskInfo> disks;
    
    for (const QStorageInfo& storage : QStorageInfo::mountedVolumes()) {
        if (storage.isValid() && storage.isReady()) {
            DiskInfo info;
            info.name = storage.name().isEmpty() ? storage.rootPath() : storage.name();
            info.mountPoint = storage.rootPath();
            info.totalBytes = storage.bytesTotal();
            info.freeBytes = storage.bytesFree();
            info.usedBytes = info.totalBytes - info.freeBytes;
            info.usagePercent = info.totalBytes > 0 ? 
                static_cast<double>(info.usedBytes) * 100.0 / info.totalBytes : 0.0;
            
            if (info.totalBytes > 0) {
                disks.append(info);
            }
        }
    }
    
    return disks;
}




SystemInfoDialog::SystemInfoDialog(QWidget *parent)
    : QDialog(parent)
    , m_updateTimer(new QTimer(this))
    , m_workerThread(new QThread())
    , m_worker(new SystemInfoWorker())
{
	setAutoFillBackground(true);
	QPalette pal = palette();
	pal.setColor(QPalette::Window, QColor(30, 30, 30));
	setPalette(pal);
	
    setWindowTitle(tr("System Information"));
    setMinimumSize(700, 750);
    setModal(false);
    setAttribute(Qt::WA_DeleteOnClose, false);
    
    setStyleSheet(R"(
        QDialog {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
                stop:0 #2d2d32, stop:1 #1e1e22);
        }
        QLabel {
            color: #cccccc;
        }
        QGroupBox {
            color: #aaaaaa;
            border: 1px solid #3c3c3c;
            border-radius: 4px;
            margin-top: 8px;
            padding-top: 8px;
        }
        QGroupBox::title {
            subcontrol-origin: margin;
            left: 10px;
            padding: 0 5px;
        }
    )");
    
    setupUI();
    
    
    m_worker->moveToThread(m_workerThread);
    connect(m_workerThread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &SystemInfoWorker::infoCollected, this, &SystemInfoDialog::onInfoCollected,
            Qt::UniqueConnection);
    connect(m_worker, &SystemInfoWorker::collectionFinished, this, &SystemInfoDialog::onCollectionFinished,
            Qt::UniqueConnection);
    
    m_workerThread->start();
    
    
    connect(m_updateTimer, &QTimer::timeout, this, &SystemInfoDialog::requestUpdate);
    m_updateTimer->start(1000);  
    
    
    requestUpdate();
    
    installDarkBackground(this);
}

SystemInfoDialog::~SystemInfoDialog()
{
    m_updateTimer->stop();

    if (m_workerThread) {
        if (m_worker) m_worker->cancel();
        disconnect(m_workerThread, &QThread::finished, m_worker, &QObject::deleteLater);
        disconnect(m_worker, nullptr, this, nullptr);
        m_workerThread->quit();
        
        
        QElapsedTimer waitTimer;
        waitTimer.start();
        while (!m_workerThread->wait(50) && waitTimer.elapsed() < 5000) {
            QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 50);
        }
        if (!m_workerThread->isFinished()) {
            
            
            
            qCritical() << "SystemInfoDialog: Worker thread did not finish in 5s, leaking to avoid crash";
            m_worker = nullptr;
            
            
            
            
            m_workerThread = nullptr;
            return;
        }
        delete m_worker;
        m_worker = nullptr;
        delete m_workerThread;
        m_workerThread = nullptr;
    }
}

void SystemInfoDialog::closeEvent(QCloseEvent* event)
{
    m_updateTimer->stop();
    if (m_worker) {
        m_worker->cancel();
        
        disconnect(m_worker, &SystemInfoWorker::infoCollected,
                   this, &SystemInfoDialog::onInfoCollected);
    }
    event->accept();
}

void SystemInfoDialog::showEvent(QShowEvent* event)
{
    setDarkWindowBackground(this);
    QDialog::showEvent(event);
    if (m_worker) {
        m_worker->cancel(false);
        connect(m_worker, &SystemInfoWorker::infoCollected,
                this, &SystemInfoDialog::onInfoCollected, Qt::UniqueConnection);
    }
    if (m_updateTimer && !m_updateTimer->isActive()) {
        m_updateTimer->start(1000);
        requestUpdate();
    }
    QTimer::singleShot(30, this, [this]() {
        showDarkWindow(this);
    });
}

void SystemInfoDialog::requestUpdate()
{
    if (!m_worker || m_updateInFlight) return;
    m_worker->cancel(false);
    m_updateInFlight = true;
    if (!QMetaObject::invokeMethod(m_worker, "collectInfo", Qt::QueuedConnection)) {
        m_updateInFlight = false;
    }
}

void SystemInfoDialog::onCollectionFinished()
{
    m_updateInFlight = false;
}

void SystemInfoDialog::onInfoCollected(const SystemInfoData& data)
{
    
    
    
    m_cpuBar->setValue(static_cast<int>(qBound(0.0, static_cast<double>(data.cpuUsage), 100.0)));
    m_cpuBar->setValueText("");
    m_cpuDetailLabel->setText(data.cpuInfo);
    m_cpuDetailLabel->setToolTip(data.cpuInfo);
    
    m_cpuPercentLabel->setText(QString("%1%").arg(qBound(0.0, static_cast<double>(data.cpuUsage), 100.0), 0, 'f', 1));
    
    
    m_memoryBar->setValue(data.memoryUsage);
    m_memoryBar->setValueText("");
    m_memoryDetailLabel->setText(tr("%1 used / %2 total (%3 available)")
        .arg(formatBytes(data.memUsed))
        .arg(formatBytes(data.memTotal))
        .arg(formatBytes(data.memAvailable)));
    m_memoryPercentLabel->setText(QString("%1%").arg(data.memoryUsage, 0, 'f', 1));
    
    
    
    double uploadBps = data.networkUploadBytesPerSec * 8.0;    
    double downloadBps = data.networkDownloadBytesPerSec * 8.0; 
    double totalBps = uploadBps + downloadBps;
    
    
    double maxBps = 10.0 * 1000 * 1000;  
    if (totalBps > 100.0 * 1000 * 1000) {
        maxBps = 1000.0 * 1000 * 1000;   
    } else if (totalBps > 10.0 * 1000 * 1000) {
        maxBps = 100.0 * 1000 * 1000;    
    }
    
    double networkUsage = (maxBps > 0) ? (totalBps / maxBps * 100.0) : 0.0;
    networkUsage = qMin(networkUsage, 100.0);
    
    m_networkBar->setValue(networkUsage);
    m_networkBar->setValueText(QString("%1/s / %2/s")
        .arg(formatBitsPerSec(data.networkUploadBytesPerSec + data.networkDownloadBytesPerSec))
        .arg(formatBitsPerSec(maxBps / 8.0)));
    
    QString networkText;
    if (data.networkInfo.isEmpty()) {
        m_networkBar->setLabel(tr("Usage"));
        m_networkDetailLabel->setText(tr("No active network"));
        m_networkDetailLabel->setToolTip(QString());
        m_networkSpeedLabel->setText("");
    } else {
        m_networkBar->setLabel(tr("Usage"));
        m_networkDetailLabel->setText(data.networkInfo);
        m_networkDetailLabel->setToolTip(data.networkInfo);
        m_networkSpeedLabel->setText(QString("↑ %1/s  ↓ %2/s")
            .arg(formatBitsPerSec(data.networkUploadBytesPerSec))
            .arg(formatBitsPerSec(data.networkDownloadBytesPerSec)));
    }
    
    
    const QVector<DiskInfo>& disks = data.disks;
    
    
    while (m_diskBars.size() < disks.size()) {
        
        int insertPos = m_diskLayout->count() - 1;
        
        
        UsageBar* bar = new UsageBar("", m_diskContainer);
        bar->setColor(QColor(255, 150, 100));
        m_diskLayout->insertWidget(insertPos, bar);
        m_diskBars.append(bar);
        
        
        QWidget* infoRow = new QWidget(m_diskContainer);
        infoRow->setStyleSheet("background: transparent;");
        QHBoxLayout* infoLayout = new QHBoxLayout(infoRow);
        infoLayout->setContentsMargins(8, 0, 10, 0);
        infoLayout->setSpacing(0);
        
        QLabel* detailLabel = new QLabel(infoRow);
        detailLabel->setStyleSheet("font-size: 11px; color: #888888;");
        detailLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        infoLayout->addWidget(detailLabel, 1);
        
        QLabel* percentLabel = new QLabel(infoRow);
        percentLabel->setStyleSheet("font-size: 11px; color: #969696;");
        percentLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        infoLayout->addWidget(percentLabel, 0);
        
        m_diskLayout->insertWidget(insertPos + 1, infoRow);
        m_diskLabels.append(detailLabel);
        m_diskPercentLabels.append(percentLabel);
        
        QSpacerItem* spacer = new QSpacerItem(0, 14, QSizePolicy::Minimum, QSizePolicy::Fixed);
        m_diskLayout->insertSpacerItem(insertPos + 2, spacer);
        m_diskSpacers.append(spacer);
    }
    
    while (m_diskBars.size() > disks.size()) {
        int last = m_diskBars.size() - 1;
        QWidget* infoRow = m_diskLabels[last]->parentWidget();
        delete m_diskBars[last];
        m_diskBars.removeLast();
        delete infoRow;
        m_diskLabels.removeLast();
        m_diskPercentLabels.removeLast();
        if (last < m_diskSpacers.size()) {
            m_diskLayout->removeItem(m_diskSpacers[last]);
            delete m_diskSpacers[last];
            m_diskSpacers.removeLast();
        }
    }
    
    
    for (int i = 0; i < disks.size(); ++i) {
        const DiskInfo& disk = disks[i];
        m_diskBars[i]->show();
        m_diskLabels[i]->parentWidget()->show();
        
        
        QString driveLabel = disk.mountPoint;
        if (driveLabel.endsWith('/') || driveLabel.endsWith('\\')) {
            driveLabel.chop(1);
        }
#ifdef Q_OS_MAC
        
        if (driveLabel.startsWith("/Volumes/")) {
            driveLabel = driveLabel.mid(9);
        }
#endif
        m_diskBars[i]->setLabel(driveLabel);
        m_diskBars[i]->setToolTip(disk.mountPoint);
        m_diskBars[i]->setValue(disk.usagePercent);
        m_diskBars[i]->setValueText("");  
        
        
        QString volumeName = disk.name.isEmpty() ? tr("Local Disk") : disk.name;
        QString diskDetailText = tr("%1 - %2 used / %3 total (%4 free)")
            .arg(volumeName)
            .arg(formatBytes(disk.usedBytes))
            .arg(formatBytes(disk.totalBytes))
            .arg(formatBytes(disk.freeBytes));
        m_diskLabels[i]->setText(diskDetailText);
        m_diskLabels[i]->setToolTip(diskDetailText);
        
        
        m_diskPercentLabels[i]->setText(QString("%1%").arg(disk.usagePercent, 0, 'f', 1));
    }
    
    
    
    const int maxDisksWithoutScroll = 6;  
    const int diskItemHeight = 60;
    
    if (disks.size() <= maxDisksWithoutScroll) {
        
        m_diskScrollArea->setMaximumHeight(16777215);  
        m_diskScrollArea->setMinimumHeight(disks.size() * diskItemHeight);
    } else {
        
        m_diskScrollArea->setMinimumHeight(maxDisksWithoutScroll * diskItemHeight);
        m_diskScrollArea->setMaximumHeight(maxDisksWithoutScroll * diskItemHeight);
    }
}

void SystemInfoDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(15, 15, 15, 15);
    mainLayout->setSpacing(10);
    
    
    QGroupBox* cpuGroup = new QGroupBox(tr("CPU"), this);
    cpuGroup->setMaximumHeight(90);
    QVBoxLayout* cpuLayout = new QVBoxLayout(cpuGroup);
    cpuLayout->setSpacing(2);
    m_cpuBar = new UsageBar(tr("Usage"), this);
    m_cpuBar->setColor(QColor(100, 200, 255));
    cpuLayout->addWidget(m_cpuBar);
    QWidget* cpuInfoRow = new QWidget(this);
    cpuInfoRow->setStyleSheet("background: transparent;");
    QHBoxLayout* cpuInfoLayout = new QHBoxLayout(cpuInfoRow);
    cpuInfoLayout->setContentsMargins(8, 0, 10, 0);
    cpuInfoLayout->setSpacing(0);
    m_cpuDetailLabel = new QLabel(this);
    m_cpuDetailLabel->setStyleSheet("font-size: 11px; color: #888888;");
    m_cpuDetailLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_cpuDetailLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    cpuInfoLayout->addWidget(m_cpuDetailLabel, 1);
    m_cpuPercentLabel = new QLabel(this);
    m_cpuPercentLabel->setStyleSheet("font-size: 11px; color: #969696;");
    m_cpuPercentLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    cpuInfoLayout->addWidget(m_cpuPercentLabel, 0);
    cpuLayout->addWidget(cpuInfoRow);
    mainLayout->addWidget(cpuGroup);
    
    
    QGroupBox* memGroup = new QGroupBox(tr("Memory"), this);
    memGroup->setMaximumHeight(90);
    QVBoxLayout* memLayout = new QVBoxLayout(memGroup);
    memLayout->setSpacing(2);
    m_memoryBar = new UsageBar(tr("Usage"), this);
    m_memoryBar->setColor(QColor(180, 100, 255));
    memLayout->addWidget(m_memoryBar);
    QWidget* memInfoRow = new QWidget(this);
    memInfoRow->setStyleSheet("background: transparent;");
    QHBoxLayout* memInfoLayout = new QHBoxLayout(memInfoRow);
    memInfoLayout->setContentsMargins(8, 0, 10, 0);
    memInfoLayout->setSpacing(0);
    m_memoryDetailLabel = new QLabel(this);
    m_memoryDetailLabel->setStyleSheet("font-size: 11px; color: #888888;");
    m_memoryDetailLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    memInfoLayout->addWidget(m_memoryDetailLabel, 1);
    m_memoryPercentLabel = new QLabel(this);
    m_memoryPercentLabel->setStyleSheet("font-size: 11px; color: #969696;");
    m_memoryPercentLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    memInfoLayout->addWidget(m_memoryPercentLabel, 0);
    memLayout->addWidget(memInfoRow);
    mainLayout->addWidget(memGroup);
    
    
    QGroupBox* netGroup = new QGroupBox(tr("Network"), this);
    netGroup->setMaximumHeight(90);
    QVBoxLayout* netLayout = new QVBoxLayout(netGroup);
    netLayout->setSpacing(2);
    m_networkBar = new UsageBar(tr("Usage"), this);
    m_networkBar->setColor(QColor(255, 180, 100));
    netLayout->addWidget(m_networkBar);
    QWidget* netInfoRow = new QWidget(this);
    netInfoRow->setStyleSheet("background: transparent;");
    QHBoxLayout* netInfoLayout = new QHBoxLayout(netInfoRow);
    netInfoLayout->setContentsMargins(8, 0, 10, 0);
    netInfoLayout->setSpacing(0);
    m_networkDetailLabel = new QLabel(this);
    m_networkDetailLabel->setStyleSheet("font-size: 11px; color: #888888;");
    m_networkDetailLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_networkDetailLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    netInfoLayout->addWidget(m_networkDetailLabel, 1);
    m_networkSpeedLabel = new QLabel(this);
    m_networkSpeedLabel->setStyleSheet("font-size: 11px; color: #969696;");
    m_networkSpeedLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    netInfoLayout->addWidget(m_networkSpeedLabel, 0);
    netLayout->addWidget(netInfoRow);
    mainLayout->addWidget(netGroup);
    
    
    QGroupBox* diskGroup = new QGroupBox(tr("Storage"), this);
    QVBoxLayout* diskGroupLayout = new QVBoxLayout(diskGroup);
    diskGroupLayout->setContentsMargins(5, 10, 5, 5);
    diskGroupLayout->setSpacing(0);
    
    
    m_diskScrollArea = new QScrollArea(this);
    m_diskScrollArea->setWidgetResizable(true);
    m_diskScrollArea->setFrameShape(QFrame::NoFrame);
    m_diskScrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_diskScrollArea->viewport()->setAutoFillBackground(false);
    m_diskScrollArea->setStyleSheet(R"(
        QScrollArea {
            background-color: transparent;
            border: none;
        }
        QWidget {
            background-color: transparent;
        }
        QAbstractScrollArea::corner { background-color: transparent; border: none; }
        QScrollBar:vertical {
            background-color: transparent;
            width: 6px;
            margin: 0px;
            border: none;
        }
        QScrollBar::handle:vertical {
            background-color: rgba(90, 90, 90, 180);
            min-height: 20px;
            border-radius: 3px;
            margin: 0px;
        }
        QScrollBar::handle:vertical:hover {
            background-color: #7c4dff;
        }
        QScrollBar::handle:vertical:pressed {
            background-color: #9e7bff;
        }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
            height: 0px;
            background: none;
        }
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {
            background: none;
        }
    )");

    
    m_diskScrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    m_diskScrollBarVisible = false;

    auto updateDiskScrollBarStyle = [this](bool visible) {
        m_diskScrollBarVisible = visible;
        QString handleColor = visible ? "rgba(90, 90, 90, 180)" : "rgba(90, 90, 90, 0)";
        m_diskScrollArea->verticalScrollBar()->setStyleSheet(
            QString("QScrollBar:vertical {"
                "background-color: transparent; width: 6px; margin: 0px; border: none; }"
                "QScrollBar::handle:vertical {"
                "background-color: %1; min-height: 20px; border-radius: 3px; margin: 0px; }"
                "QScrollBar::handle:vertical:hover { background-color: #7c4dff; }"
                "QScrollBar::handle:vertical:pressed { background-color: #9e7bff; }"
                "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; background: none; }"
                "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: none; }"
            ).arg(handleColor));
    };

    updateDiskScrollBarStyle(false);

    m_diskScrollBarHideTimer = new QTimer(this);
    m_diskScrollBarHideTimer->setSingleShot(true);
    m_diskScrollBarHideTimer->setInterval(1500);
    connect(m_diskScrollBarHideTimer, &QTimer::timeout, this, [updateDiskScrollBarStyle]() {
        updateDiskScrollBarStyle(false);
    });

    connect(m_diskScrollArea->verticalScrollBar(), &QScrollBar::valueChanged, this, [this, updateDiskScrollBarStyle]() {
        if (!m_diskScrollBarVisible) {
            updateDiskScrollBarStyle(true);
        }
        m_diskScrollBarHideTimer->start();
    });
    
    
    m_diskContainer = new QWidget();
    m_diskContainer->setStyleSheet("background: transparent;");
    m_diskLayout = new QVBoxLayout(m_diskContainer);
    m_diskLayout->setContentsMargins(0, 0, 0, 0);
    m_diskLayout->setSpacing(2);
    m_diskLayout->addStretch();
    
    m_diskScrollArea->setWidget(m_diskContainer);
    diskGroupLayout->addWidget(m_diskScrollArea);
    
    
    mainLayout->addWidget(diskGroup, 1);
}

QString SystemInfoDialog::formatBytes(qint64 bytes)
{
    const qint64 KB = 1024;
    const qint64 MB = KB * 1024;
    const qint64 GB = MB * 1024;
    const qint64 TB = GB * 1024;
    
    if (bytes >= TB) {
        return QString("%1 TB").arg(static_cast<double>(bytes) / TB, 0, 'f', 2);
    } else if (bytes >= GB) {
        return QString("%1 GB").arg(static_cast<double>(bytes) / GB, 0, 'f', 2);
    } else if (bytes >= MB) {
        return QString("%1 MB").arg(static_cast<double>(bytes) / MB, 0, 'f', 1);
    } else if (bytes >= KB) {
        return QString("%1 KB").arg(static_cast<double>(bytes) / KB, 0, 'f', 0);
    }
    return QString("%1 B").arg(bytes);
}

QString SystemInfoDialog::formatBitsPerSec(double bytesPerSec)
{
    
    
    double bps = bytesPerSec * 8.0;  
    
    const double Kb = 1000.0;
    const double Mb = 1000.0 * 1000.0;
    const double Gb = 1000.0 * 1000.0 * 1000.0;
    
    if (bps >= Gb) {
        return QString("%1 Gb").arg(bps / Gb, 0, 'f', 2);
    } else if (bps >= Mb) {
        return QString("%1 Mb").arg(bps / Mb, 0, 'f', 1);
    } else if (bps >= Kb) {
        return QString("%1 Kb").arg(bps / Kb, 0, 'f', 0);
    } else {
        return QString("%1 b").arg(bps, 0, 'f', 0);
    }
}

