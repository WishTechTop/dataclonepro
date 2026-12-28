/*
 * DataClonePro - Disk Utilities Implementation
 * Copyright (C) 2026
 */

#include "diskutils.h"
#include <QFileInfo>
#include <QStorageInfo>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QTemporaryFile>
#include <QHash>
#include <QElapsedTimer>
#include <QReadWriteLock>
#include <mutex>

#ifdef Q_OS_WIN
#include <windows.h>
#if defined(_MSC_VER)
#pragma comment(lib, "mpr.lib")
#endif
#else
#include <dirent.h>
#endif

namespace DiskUtils {

bool isDirectoryTreeReadable(const QString& path, QString* unreadableDir)
{
    
    const auto canEnumerate = [](const QString& dirPath) {
#ifdef Q_OS_WIN
        
        
        HANDLE handle = CreateFileW(reinterpret_cast<LPCWSTR>(toWin32ExtendedPath(dirPath).utf16()),
                                    FILE_LIST_DIRECTORY,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (handle == INVALID_HANDLE_VALUE) return false;
        CloseHandle(handle);
        return true;
#else
        DIR* dir = ::opendir(QFile::encodeName(dirPath).constData());
        if (!dir) return false;
        ::closedir(dir);
        return true;
#endif
    };

    const QFileInfo rootInfo(path);
    if (rootInfo.isSymLink() || rootInfo.isJunction()) {
        if (unreadableDir) *unreadableDir = path;
        return false;
    }

    if (!canEnumerate(path)) {
        if (unreadableDir) *unreadableDir = path;
        return false;
    }

    QDirIterator it(path, QDir::Dirs | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString dirPath = it.next();
        
        
        const QFileInfo dirInfo = it.fileInfo();
        if (dirInfo.isSymLink() || dirInfo.isJunction()) {
            if (unreadableDir) *unreadableDir = dirPath;
            return false;
        }
        if (!canEnumerate(dirPath)) {
            if (unreadableDir) *unreadableDir = dirPath;
            return false;
        }
    }
    return true;
}

QString getDiskIdentifier(const QString& path)
{
    if (path.isEmpty()) {
        return QString();
    }
    
    QFileInfo fileInfo(path);
    
    
    
    
    
    QString absolutePath = QDir::fromNativeSeparators(fileInfo.absoluteFilePath());
    
#ifdef Q_OS_WIN
    
    
    if (absolutePath.length() >= 2 && absolutePath.at(1) == QLatin1Char(':')) {
        const QChar driveChar = absolutePath.at(0).toUpper();
        
        wchar_t dosTarget[1024] = {};
        const QString devName = QString(driveChar) + QStringLiteral(":");
        if (QueryDosDeviceW(reinterpret_cast<LPCWSTR>(devName.utf16()), dosTarget, 1024) > 0) {
            const QString target = QString::fromWCharArray(dosTarget);
            if (target.contains(QStringLiteral("LanmanRedirector"), Qt::CaseInsensitive)
                || target.contains(QStringLiteral("LanmanServer"), Qt::CaseInsensitive)
                || target.contains(QStringLiteral("Mup"), Qt::CaseInsensitive)) {
                wchar_t uncBuf[1024] = {};
                DWORD uncLen = 1024;
                if (WNetGetConnectionW(reinterpret_cast<LPCWSTR>(devName.utf16()), uncBuf, &uncLen) == NO_ERROR) {
                    const QString unc = QDir::fromNativeSeparators(QString::fromWCharArray(uncBuf));
                    if (unc.startsWith(QStringLiteral("//"))) {
                        return getDiskIdentifier(unc);
                    }
                }
            } else if (target.startsWith(QStringLiteral("\\??\\")) && target.length() >= 6
                       && target.at(4).isLetter() && target.at(5) == QLatin1Char(':')) {
                
                return target.mid(4, 2).toUpper();
            } else if (target.startsWith(QStringLiteral("\\Device\\"))) {
                
                const int secondSlash = target.indexOf(QLatin1Char('\\'), 1);
                const int thirdSlash = secondSlash > 0 ? target.indexOf(QLatin1Char('\\'), secondSlash + 1) : -1;
                if (thirdSlash > 0) {
                    const QString deviceRoot = target.left(thirdSlash);
                    for (char c = 'A'; c <= 'Z'; ++c) {
                        const QString candDev = QString(QChar(QLatin1Char(c))) + QStringLiteral(":");
                        wchar_t candTarget[1024] = {};
                        if (QueryDosDeviceW(reinterpret_cast<LPCWSTR>(candDev.utf16()), candTarget, 1024) > 0
                            && QString::fromWCharArray(candTarget).compare(deviceRoot, Qt::CaseInsensitive) == 0) {
                            return QString(QChar(QLatin1Char(c))) + QStringLiteral(":");
                        }
                    }
                }
            }
        }
        return QString(driveChar) + QStringLiteral(":");
    }
    
    
    if (absolutePath.startsWith(QLatin1String("//"))) {
#ifdef Q_OS_WIN
        
        const QString lowerUnc = absolutePath.toLower();
        const QStringList loopbackPrefixes{ QStringLiteral("//localhost/"), QStringLiteral("//127.0.0.1/") };
        for (const QString& lbPrefix : loopbackPrefixes) {
            if (lowerUnc.startsWith(lbPrefix)) {
                const QString rest = absolutePath.mid(lbPrefix.size());
                if (rest.length() >= 2 && rest.at(0).isLetter() && rest.at(1) == QLatin1Char('$')
                    && (rest.length() == 2 || rest.at(2) == QLatin1Char('/'))) {
                    return QString(rest.at(0).toUpper()) + QStringLiteral(":");
                }
            }
        }
#endif
        const int serverEnd = absolutePath.indexOf(QLatin1Char('/'), 2);
        if (serverEnd > 0) {
            const int shareEnd = absolutePath.indexOf(QLatin1Char('/'), serverEnd + 1);
            if (shareEnd > 0) {
                
                return absolutePath.left(shareEnd);
            }
            
            return absolutePath;
        }
        
        
        return absolutePath;
    }
#else
    
    
    
    QString normalizedPath = QDir::cleanPath(absolutePath);
    const QString volumesRoot = QStringLiteral("/Volumes/");
    if (normalizedPath.startsWith(volumesRoot)) {
        const int nextSlash = normalizedPath.indexOf(QLatin1Char('/'), volumesRoot.size());
        return nextSlash > 0 ? normalizedPath.left(nextSlash) : normalizedPath;
    }

    QStorageInfo storage(absolutePath);
    if (storage.isValid()) {
        return storage.rootPath();
    }
#endif
    
    return QString();
}

bool areSameDisk(const QString& path1, const QString& path2)
{
    QString disk1 = getDiskIdentifier(path1);
    QString disk2 = getDiskIdentifier(path2);
    
    if (disk1.isEmpty() || disk2.isEmpty()) {
        return false;
    }
    
    
    
#ifdef Q_OS_WIN
    const auto volGuidOfRoot = [](const QString& p) -> QString {
        const QString clean = QDir::fromNativeSeparators(p);
        if (clean.size() < 2 || clean.at(1) != QLatin1Char(':') || clean.startsWith(QLatin1String("//"))) return QString();
        const std::wstring root = (clean.left(2) + QStringLiteral("\\")).toStdWString();
        wchar_t volName[128] = {};
        if (GetVolumeNameForVolumeMountPointW(root.c_str(), volName, 128)) {
            return QString::fromWCharArray(volName).toUpper();
        }
        return QString();
    };
    const QString vg1 = volGuidOfRoot(path1);
    const QString vg2 = volGuidOfRoot(path2);
    if (!vg1.isEmpty() && !vg2.isEmpty()) return vg1 == vg2;
#endif
    return disk1.compare(disk2, Qt::CaseInsensitive) == 0;
}



static QStorageInfo storageInfoWithExistingAncestor(const QString& rawPath)
{
    if (rawPath.trimmed().isEmpty()) return QStorageInfo();
    const QString native = QDir::fromNativeSeparators(rawPath);
    const bool isUnc = native.startsWith(QStringLiteral("//"));
    QString p = QDir::cleanPath(isUnc ? native : QDir::fromNativeSeparators(QFileInfo(rawPath).absoluteFilePath()));

    QString rootLimit;
    if (isUnc) {
        const int slashAfterServer = p.indexOf(QLatin1Char('/'), 2);
        if (slashAfterServer < 0) return QStorageInfo(p);
        const int slashAfterShare = p.indexOf(QLatin1Char('/'), slashAfterServer + 1);
        rootLimit = (slashAfterShare < 0) ? p : p.left(slashAfterShare);
    } else if (p.length() >= 2 && p.at(1) == QLatin1Char(':')) {
        rootLimit = p.left(2) + QLatin1Char('/');
    } else {
        rootLimit = QStringLiteral("/");
    }
    if (p.length() < rootLimit.length()) p = rootLimit;

    while (true) {
        QStorageInfo info(p);
        if (info.isValid()) return info;
        if (p.compare(rootLimit, Qt::CaseInsensitive) == 0) break;
        const int slash = p.lastIndexOf(QLatin1Char('/'));
        if (slash < rootLimit.length()) {
            p = rootLimit;
        } else {
            p = p.left(slash);
        }
        if (p.length() < rootLimit.length()) p = rootLimit;
    }
    return QStorageInfo();
}

qint64 getAvailableSpace(const QString& path)
{
    const QStorageInfo storage = storageInfoWithExistingAncestor(path);
    if (!storage.isValid()) {
#ifdef Q_OS_WIN
        
        const QString clean = QDir::fromNativeSeparators(QFileInfo(path).absoluteFilePath());
        if (clean.length() >= 2 && clean.at(1) == QLatin1Char(':')) {
            const std::wstring rootW = (clean.left(2) + QStringLiteral("\\")).toStdWString();
            ULARGE_INTEGER freeAvail{}, totalBytes{};
            if (GetDiskFreeSpaceExW(rootW.c_str(), &freeAvail, &totalBytes, nullptr)) {
                return static_cast<qint64>(freeAvail.QuadPart);
            }
        }
#endif
        return -1;
    }
    return storage.bytesAvailable();
}

qint64 getTotalSpace(const QString& path)
{
    const QStorageInfo storage = storageInfoWithExistingAncestor(path);
    if (!storage.isValid()) {
#ifdef Q_OS_WIN
        const QString clean = QDir::fromNativeSeparators(QFileInfo(path).absoluteFilePath());
        if (clean.length() >= 2 && clean.at(1) == QLatin1Char(':')) {
            const std::wstring rootW = (clean.left(2) + QStringLiteral("\\")).toStdWString();
            ULARGE_INTEGER freeAvail{}, totalBytes{};
            if (GetDiskFreeSpaceExW(rootW.c_str(), &freeAvail, &totalBytes, nullptr)) {
                return static_cast<qint64>(totalBytes.QuadPart);
            }
        }
#endif
        return -1;
    }
    return storage.bytesTotal();
}

bool isWritable(const QString& path)
{
    QFileInfo fileInfo(path);
    
    if (fileInfo.exists()) {
        if (fileInfo.isDir()) {
            
            
            QTemporaryFile testFile(QDir(path).filePath(QStringLiteral("datacloneproXXXXXX")));
            if (testFile.open()) {
                testFile.close();
                
                return true;
            }
            return false;
        }
        return fileInfo.isWritable();
    }
    
    
    QString existingDir = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    while (!QFileInfo::exists(existingDir)) {
        const QString parent = QFileInfo(existingDir).absolutePath();
        if (parent == existingDir) {
            return false;
        }
        existingDir = parent;
    }

    const QFileInfo existingInfo(existingDir);
    if (!existingInfo.isDir()) {
        return false;
    }

    QTemporaryFile testFile(QDir(existingDir).filePath(QStringLiteral("datacloneproXXXXXX")));
    if (testFile.open()) {
        testFile.close();
        return true;
    }
    return false;
}

qint64 calculateDirectorySize(const QString& path)
{
    const QFileInfo rootInfo(path);
    if (!rootInfo.exists() || !rootInfo.isDir()) {
        return -1;
    }
    
    qint64 totalSize = 0;
    
    
    
    
    
    QStringList pending{ rootInfo.absoluteFilePath() };
    
    
    
    const QDir::Filters allFilter = QDir::Files | QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot;
    while (!pending.isEmpty()) {
        const QString dirPath = pending.takeLast();
        
        
        QDirIterator it(dirPath, allFilter, QDirIterator::NoIteratorFlags);
        while (it.hasNext()) {
            it.next();
            const QFileInfo entry = it.fileInfo();
            if (entry.isDir()) {
                
                if (entry.isSymLink() || entry.isJunction()) continue;
                pending.append(dirPath + QLatin1Char('/') + it.fileName());
            } else if (entry.isFile() && !entry.isSymLink()) {
                totalSize += entry.size();
            }
        }
    }
    
    return totalSize;
}

QString getDiskName(const QString& path)
{
    if (path.isEmpty()) {
        return QString();
    }
    
    QStorageInfo storage(path);
    if (!storage.isValid()) {
        return QString();
    }
    
    return storage.name();
}

QString getDiskDisplayName(const QString& path)
{
    if (path.isEmpty()) {
        return QString();
    }
    
    QString diskId = getDiskIdentifier(path);
    if (diskId.isEmpty()) {
        return QString();
    }

    
    
    struct CacheEntry { QString displayName; qint64 timestamp; };
    static QHash<QString, CacheEntry> cache;
    static const qint64 CACHE_TTL_MS = 5 * 60 * 1000;  
    static qint64 lastCleanup = 0;

    
    static QReadWriteLock cacheLock;

    
    
    
    static QElapsedTimer timer;
    static std::once_flag timerInitFlag;
    std::call_once(timerInitFlag, []() { timer.start(); });
    const qint64 now = timer.elapsed();

    
    {
        QReadLocker readLock(&cacheLock);
        auto it = cache.constFind(diskId);
        if (it != cache.constEnd() && (now - it.value().timestamp < CACHE_TTL_MS)) {
            return it.value().displayName;
        }
    }

    
    QString diskName = getDiskName(path);
    
    QString result;
    if (diskName.isEmpty()) {
        result = QString("(%1)").arg(diskId);
    } else {
        result = QString("%1(%2)").arg(diskName).arg(diskId);
    }

    
    {
        QWriteLocker writeLock(&cacheLock);

        
        
        const qint64 writtenAt = timer.elapsed();

        
        if (writtenAt - lastCleanup > 30 * 60 * 1000) {
            for (auto it = cache.begin(); it != cache.end(); ) {
                if (writtenAt - it.value().timestamp > CACHE_TTL_MS) {
                    it = cache.erase(it);
                } else {
                    ++it;
                }
            }
            lastCleanup = writtenAt;
        }

        
        static const int MAX_CACHE_ENTRIES = 256;
        if (cache.size() >= MAX_CACHE_ENTRIES) {
            for (auto it = cache.begin(); it != cache.end(); ) {
                if (writtenAt - it.value().timestamp > CACHE_TTL_MS) {
                    it = cache.erase(it);
                } else {
                    ++it;
                }
            }
            if (cache.size() >= MAX_CACHE_ENTRIES) {
                cache.clear();  
            }
        }

        cache.insert(diskId, { result, writtenAt });
    }

    return result;
}

namespace {



QString resolveWithExistingAncestor(const QString& path, int depth = 0)
{
    constexpr int MAX_SYMLINK_DEPTH = 40;
    if (depth >= MAX_SYMLINK_DEPTH) return QString();

    const QString absolute = QDir::cleanPath(
        QDir::fromNativeSeparators(QFileInfo(path).absoluteFilePath()));
    QString current;
    QStringList parts;
#ifdef Q_OS_WIN
    if (absolute.startsWith(QLatin1String("//"))) {
        const QStringList uncParts = absolute.mid(2).split(QLatin1Char('/'), Qt::SkipEmptyParts);
        if (uncParts.size() < 2) return absolute;
        current = QStringLiteral("//") + uncParts[0] + QLatin1Char('/') + uncParts[1] + QLatin1Char('/');
        parts = uncParts.mid(2);
    } else if (absolute.size() >= 2 && absolute.at(1) == QLatin1Char(':')) {
        current = absolute.left(2) + QLatin1Char('/');
        parts = absolute.mid(current.size()).split(QLatin1Char('/'), Qt::SkipEmptyParts);
    } else {
        current = QStringLiteral("/");
        parts = absolute.mid(1).split(QLatin1Char('/'), Qt::SkipEmptyParts);
    }
#else
    current = QStringLiteral("/");
    parts = absolute.mid(1).split(QLatin1Char('/'), Qt::SkipEmptyParts);
#endif

    for (int i = 0; i < parts.size(); ++i) {
        QString next = current + parts[i];
        const QFileInfo info(next);
        QString target;
        if (info.isSymLink()) {
            target = info.symLinkTarget();
        } else if (info.isJunction()) {
            target = info.junctionTarget();
        }
        if (!target.isEmpty()) {
            target = QDir::fromNativeSeparators(target);
            if (!QDir::isAbsolutePath(target)) {
                target = QDir::cleanPath(current + target);
            }
            const QString remaining = parts.mid(i + 1).join(QLatin1Char('/'));
            if (!remaining.isEmpty()) target += QLatin1Char('/') + remaining;
            return resolveWithExistingAncestor(target, depth + 1);
        }
        current = next + QLatin1Char('/');
    }

    if (!parts.isEmpty()) current.chop(1);
    return QDir::cleanPath(current);
}

} 

bool isPathSafe(const QString& path, const QString& basePath)
{
    if (path.isEmpty()) {
        return false;
    }

    
    
    QString canonicalPath = resolveWithExistingAncestor(path);

    canonicalPath = QDir::fromNativeSeparators(canonicalPath);
    canonicalPath = QDir::cleanPath(canonicalPath);
    if (canonicalPath.isEmpty() || canonicalPath == QLatin1String(".")) {
        qWarning() << "DiskUtils::isPathSafe: Unable to resolve path safely:" << path;
        return false;
    }

    if (!basePath.isEmpty()) {
        QString canonicalBase = resolveWithExistingAncestor(basePath);
        canonicalBase = QDir::fromNativeSeparators(canonicalBase);
        canonicalBase = QDir::cleanPath(canonicalBase);
        if (canonicalBase.isEmpty() || canonicalBase == QLatin1String(".")) {
            qWarning() << "DiskUtils::isPathSafe: Unable to resolve base path safely:" << basePath;
            return false;
        }

        if (!canonicalBase.endsWith(QLatin1Char('/'))) {
            canonicalBase += QLatin1Char('/');
        }
        if (!canonicalPath.endsWith(QLatin1Char('/'))) {
            canonicalPath += QLatin1Char('/');
        }

#ifdef Q_OS_WIN
        if (!canonicalPath.startsWith(canonicalBase, Qt::CaseInsensitive)) {
#elif defined(Q_OS_MAC)
        if (!canonicalPath.startsWith(canonicalBase, Qt::CaseInsensitive)) {
#else
        if (!canonicalPath.startsWith(canonicalBase)) {
#endif
            qWarning() << "DiskUtils::isPathSafe: Path escapes base directory:"
                      << "path=" << canonicalPath << "base=" << canonicalBase;
            return false;
        }
    }

    return true;
}

QString toWin32ExtendedPath(const QString& path)
{
#ifdef Q_OS_WIN
    
    const QString native = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
    if (native.startsWith(QLatin1String("\\\\?\\"))) {
        return native;
    }
    if (native.startsWith(QLatin1String("\\\\"))) {
        return QStringLiteral("\\\\?\\UNC\\") + native.mid(2);
    }
    return QStringLiteral("\\\\?\\") + native;
#else
    return path;
#endif
}

} 

