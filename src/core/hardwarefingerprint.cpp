/*
 * DataClonePro - Hardware Fingerprint Generator Implementation
 * Copyright (C) 2026
 */

#include "hardwarefingerprint.h"

#include <QUuid>
#include <QDateTime>
#include <QSysInfo>
#include <QNetworkInterface>
#include <QStorageInfo>
#include <QCryptographicHash>
#include <QRegularExpression>
#include <QDebug>
#include "databasemanager.h"

#ifdef Q_OS_WIN
#include <Windows.h>
#include <intrin.h>
#endif

#ifdef Q_OS_MAC
#include <sys/sysctl.h>
#include <IOKit/IOKitLib.h>
#include <CoreFoundation/CoreFoundation.h>
#endif

HardwareFingerprint::HardwareFingerprint()
    : m_initialized(false)
{
}

HardwareFingerprint& HardwareFingerprint::instance()
{
    static HardwareFingerprint instance;
    return instance;
}

void HardwareFingerprint::initialize()
{
    QMutexLocker locker(&m_initMutex);
    if (m_initialized) {
        return;
    }

    
    DatabaseManager& db = DatabaseManager::instance();
    if (db.isConnected()) {
        QString stored = db.loadSetting("machine_fingerprint");
        
        
        static const QRegularExpression hexHash(QStringLiteral("^[0-9a-f]{32,}$"));
        if (hexHash.match(stored).hasMatch()) {
            m_fingerprint = stored.left(8);
            m_fullFingerprint = stored.left(32);
            m_initialized = true;
            qDebug() << "HardwareFingerprint: Loaded from database";
            return;
        }
    }

    
    try {
        QString hardwareInfo = collectHardwareInfo();
        if (hardwareInfo.isEmpty()) {
            hardwareInfo = QSysInfo::machineHostName() + QSysInfo::machineUniqueId();
        }

        QByteArray hash = QCryptographicHash::hash(
            hardwareInfo.toUtf8(), QCryptographicHash::Sha256);
        QString fullHash = hash.toHex();

        m_fingerprint = fullHash.left(8);
        m_fullFingerprint = fullHash.left(32);
    } catch (...) {
        
        QString seed = QUuid::createUuid().toString(QUuid::WithoutBraces)
                     + QString::number(QDateTime::currentMSecsSinceEpoch())
                     + QSysInfo::machineHostName()
                     + QSysInfo::machineUniqueId()
                     + QSysInfo::currentCpuArchitecture();
        QByteArray hash = QCryptographicHash::hash(seed.toUtf8(), QCryptographicHash::Sha256);
        QString fullHash = hash.toHex();
        m_fingerprint = fullHash.left(8);
        m_fullFingerprint = fullHash.left(32);
        qWarning() << "HardwareFingerprint: Collection failed, using composite fallback";
    }

    
    
    if (db.isConnected()) {
        if (!db.saveSetting("machine_fingerprint", m_fullFingerprint)) {
            qWarning() << "HardwareFingerprint: Failed to persist fingerprint to database";
            return;
        }
        qDebug() << "HardwareFingerprint: Generated and persisted to database";
    } else {
        qWarning() << "HardwareFingerprint: DB unavailable, fingerprint not persisted";
    }

    m_initialized = true;
}

QString HardwareFingerprint::getFingerprint() const
{
    if (!m_initialized) {
        qWarning() << "HardwareFingerprint: Not initialized, returning empty fingerprint";
        return QString();
    }
    return m_fingerprint;
}

QString HardwareFingerprint::getFullFingerprint() const
{
    if (!m_initialized) {
        qWarning() << "HardwareFingerprint: Not initialized, returning empty fingerprint";
        return QString();
    }
    return m_fullFingerprint;
}

QString HardwareFingerprint::generateTaskId() const
{
    QString uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
    
    if (!m_initialized || m_fingerprint.isEmpty()) {
        qWarning() << "HardwareFingerprint: generateTaskId() called before initialization, using plain UUID";
        return uuid;
    }
    
    
    
    
    
    
    int firstDash = uuid.indexOf('-');
    if (firstDash > 0) {
        
        return m_fingerprint + uuid.mid(firstDash);
    }
    
    
    return uuid;
}

QString HardwareFingerprint::collectHardwareInfo() const
{
    QStringList info;
    
    try {
        
        QString cpuInfo = getCpuInfo();
        if (!cpuInfo.isEmpty()) {
            info << cpuInfo;
        }
    } catch (...) {
        qWarning() << "HardwareFingerprint: Failed to get CPU info";
    }
    
    try {
        
        QString systemInfo = getSystemInfo();
        if (!systemInfo.isEmpty()) {
            info << systemInfo;
        }
    } catch (...) {
        qWarning() << "HardwareFingerprint: Failed to get system info";
    }
    
    try {
        
        QString macAddress = getMacAddress();
        if (!macAddress.isEmpty()) {
            info << macAddress;
        }
    } catch (...) {
        qWarning() << "HardwareFingerprint: Failed to get MAC address";
    }
    
    try {
        
        QString diskSerial = getDiskSerial();
        if (!diskSerial.isEmpty()) {
            info << diskSerial;
        }
    } catch (...) {
        qWarning() << "HardwareFingerprint: Failed to get disk serial";
    }
    
    try {
        
        QString hostName = getHostName();
        if (!hostName.isEmpty()) {
            info << hostName;
        }
    } catch (...) {
        qWarning() << "HardwareFingerprint: Failed to get host name";
    }
    
    
    
    
    
    info << QSysInfo::machineUniqueId();
    info << QSysInfo::machineHostName();
    info << QSysInfo::productType();
    info << QSysInfo::productVersion();
    info << QSysInfo::currentCpuArchitecture();
    
    QString result = info.join("|");
    qDebug() << "HardwareFingerprint: Collected hardware info length:" << result.length();
    
    return result;
}

QString HardwareFingerprint::getCpuInfo() const
{
    QString cpuInfo;
    
#ifdef Q_OS_WIN
    
    int cpuInfoArray[4] = {0};
    char cpuBrand[49] = {0};
    
    
    __cpuid(cpuInfoArray, 0x80000002);
    memcpy(cpuBrand, cpuInfoArray, sizeof(cpuInfoArray));
    __cpuid(cpuInfoArray, 0x80000003);
    memcpy(cpuBrand + 16, cpuInfoArray, sizeof(cpuInfoArray));
    __cpuid(cpuInfoArray, 0x80000004);
    memcpy(cpuBrand + 32, cpuInfoArray, sizeof(cpuInfoArray));
    
    cpuInfo = QString::fromLatin1(cpuBrand).trimmed();
    
    
    __cpuid(cpuInfoArray, 1);
    cpuInfo += QString("_%1_%2").arg(cpuInfoArray[0]).arg(cpuInfoArray[3]);
#endif

#ifdef Q_OS_MAC
    
    char buffer[256] = {0};
    size_t size = sizeof(buffer);
    
    if (sysctlbyname("machdep.cpu.brand_string", buffer, &size, nullptr, 0) == 0) {
        cpuInfo = QString::fromUtf8(buffer);
    }
    
    
    int cores = 0;
    size = sizeof(cores);
    if (sysctlbyname("hw.ncpu", &cores, &size, nullptr, 0) == 0) {
        cpuInfo += QString("_cores%1").arg(cores);
    }
#endif

    return cpuInfo;
}

QString HardwareFingerprint::getSystemInfo() const
{
    QString systemInfo;
    
#ifdef Q_OS_WIN
    
    DWORD size = MAX_COMPUTERNAME_LENGTH + 1;
    wchar_t computerName[MAX_COMPUTERNAME_LENGTH + 1];
    if (GetComputerNameW(computerName, &size)) {
        systemInfo = QString::fromWCharArray(computerName);
    }
    
    
    HKEY hKey;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, 
                      L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",
                      0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        
        wchar_t productId[256] = {};
        DWORD dataSize = sizeof(productId);
        if (RegQueryValueExW(hKey, L"ProductId", nullptr, nullptr, 
                            (LPBYTE)productId, &dataSize) == ERROR_SUCCESS) {
            
            int len = static_cast<int>(dataSize / sizeof(WCHAR));
            if (len > 0 && productId[len - 1] == L'\0') --len;
            systemInfo += "_" + QString::fromWCharArray(productId, len);
        }
        RegCloseKey(hKey);
    }
#endif

#ifdef Q_OS_MAC
    
    
#if defined(MAC_OS_X_VERSION_12_0) && (MAC_OS_X_VERSION_MIN_REQUIRED >= MAC_OS_X_VERSION_12_0)
    const mach_port_t mainPort = kIOMainPortDefault;
#else
    const mach_port_t mainPort = kIOMasterPortDefault;
#endif
    io_registry_entry_t ioRegistryRoot = IORegistryEntryFromPath(mainPort, "IOService:/");
    if (ioRegistryRoot) {
        CFStringRef uuidCf = (CFStringRef)IORegistryEntryCreateCFProperty(
            ioRegistryRoot, CFSTR(kIOPlatformUUIDKey), kCFAllocatorDefault, 0);
        if (uuidCf) {
            char buffer[128];
            if (CFStringGetCString(uuidCf, buffer, sizeof(buffer), kCFStringEncodingUTF8)) {
                systemInfo = QString::fromUtf8(buffer);
            }
            CFRelease(uuidCf);
        }
        IOObjectRelease(ioRegistryRoot);
    }
    
    
    char model[256] = {0};
    size_t size = sizeof(model);
    if (sysctlbyname("hw.model", model, &size, nullptr, 0) == 0) {
        systemInfo += "_" + QString::fromUtf8(model);
    }
#endif

    return systemInfo;
}

QString HardwareFingerprint::getMacAddress() const
{
    
    QList<QNetworkInterface> interfaces = QNetworkInterface::allInterfaces();
    
    for (const QNetworkInterface& iface : interfaces) {
        
        if (iface.flags().testFlag(QNetworkInterface::IsLoopBack)) {
            continue;
        }
        
        
        QString hwAddr = iface.hardwareAddress();
        if (!hwAddr.isEmpty() && hwAddr != "00:00:00:00:00:00") {
            return hwAddr;
        }
    }
    
    return QString();
}

QString HardwareFingerprint::getDiskSerial() const
{
    QString diskSerial;
    
#ifdef Q_OS_WIN
    
    wchar_t volumeName[MAX_PATH + 1] = {0};
    wchar_t fileSystemName[MAX_PATH + 1] = {0};
    DWORD serialNumber = 0;
    DWORD maxComponentLen = 0;
    DWORD fileSystemFlags = 0;
    
    if (GetVolumeInformationW(L"C:\\", volumeName, MAX_PATH + 1,
                              &serialNumber, &maxComponentLen,
                              &fileSystemFlags, fileSystemName, MAX_PATH + 1)) {
        diskSerial = QString::number(serialNumber, 16).toUpper();
    }
#endif

#ifdef Q_OS_MAC
    
    QStorageInfo storage = QStorageInfo::root();
    if (storage.isValid()) {
        
        diskSerial = QString::fromUtf8(storage.device());
    }
#endif

    return diskSerial;
}

QString HardwareFingerprint::getHostName() const
{
    return QSysInfo::machineHostName();
}

QString HardwareFingerprint::getUserName() const
{
    
#ifdef Q_OS_WIN
    wchar_t userName[256];
    DWORD size = sizeof(userName) / sizeof(wchar_t);
    if (GetUserNameW(userName, &size)) {
        return QString::fromWCharArray(userName);
    }
#endif

#ifdef Q_OS_MAC
    const char* user = getenv("USER");
    if (user) {
        return QString::fromUtf8(user);
    }
    return QString();
#endif

    return QString();
}

