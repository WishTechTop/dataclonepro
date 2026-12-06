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
#endif

namespace DiskUtils {

QString getDiskIdentifier(const QString& path)
{
    if (path.isEmpty()) {
        return QString();
    }
    
    QFileInfo fileInfo(path);
    
    
    
    
    
    QString absolutePath = QDir::fromNativeSeparators(fileInfo.absoluteFilePath());
    
#ifdef Q_OS_WIN
    
    
    if (absolutePath.length() >= 2 && absolutePath.at(1) == QLatin1Char(':')) {
        return absolutePath.left(2).toUpper();
    }
    
    
    if (absolutePath.startsWith(QLatin1String("//"))) {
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
    
    return disk1.compare(disk2, Qt::CaseInsensitive) == 0;
}

qint64 getAvailableSpace(const QString& path)
{
    QStorageInfo storage(path);
    if (!storage.isValid()) {
        return -1;
    }
    return storage.bytesAvailable();
}

qint64 getTotalSpace(const QString& path)
{
    QStorageInfo storage(path);
    if (!storage.isValid()) {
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
    
    
    QDir dir(path);
    while (!dir.exists() && dir.cdUp()) {
        
    }
    
    if (dir.exists()) {
        
        QTemporaryFile testFile(dir.filePath(QStringLiteral("datacloneproXXXXXX")));
        if (testFile.open()) {
            testFile.close();
            
            return true;
        }
        return false;
    }
    
    return false;
}

qint64 calculateDirectorySize(const QString& path)
{
    QDir dir(path);
    if (!dir.exists()) {
        return -1;
    }
    
    qint64 totalSize = 0;
    
    
    
    QDirIterator it(path, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QFileInfo& fileInfo = it.fileInfo();
        
        if (fileInfo.isSymLink()) {
            continue;
        }
        totalSize += fileInfo.size();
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







QString resolveWithExistingAncestor(const QString& path)
{
    const QString absolute = QFileInfo(path).absoluteFilePath();
    if (QFileInfo(absolute).exists()) {
        return QFileInfo(absolute).canonicalFilePath();
    }

    constexpr int MAX_ITERATIONS = 256;  
    QString current = absolute;
    for (int i = 0; i < MAX_ITERATIONS; ++i) {
        QFileInfo fi(current);
        if (fi.exists()) {
            const QString resolved = fi.canonicalFilePath();
            const QString remaining = absolute.mid(current.length());
            return resolved + remaining;
        }

        
        const QString cleaned = QDir::cleanPath(QDir::fromNativeSeparators(current));
        if (cleaned == QLatin1String("/") || QDir(cleaned).isRoot()) {
            break;
        }

        const QString parent = fi.absolutePath();
        if (parent.isEmpty() || parent == current) {
            
            break;
        }
        current = parent;
    }
    return absolute;
}

} 

bool isPathSafe(const QString& path, const QString& basePath)
{
    if (path.isEmpty()) {
        return false;
    }

    QFileInfo pathInfo(path);
    QString canonicalPath;
    if (pathInfo.exists()) {
        canonicalPath = pathInfo.canonicalFilePath();
    } else {
        canonicalPath = resolveWithExistingAncestor(path);
    }

    canonicalPath = QDir::fromNativeSeparators(canonicalPath);
    canonicalPath = QDir::cleanPath(canonicalPath);

    

    const int MAX_SYMLINK_DEPTH = 40;

    if (pathInfo.exists() && pathInfo.isSymLink()) {
        SymlinkDepthGuard depthGuard;

        if (depthGuard.exceeded(MAX_SYMLINK_DEPTH)) {
            qWarning() << "DiskUtils::isPathSafe: Symlink depth exceeded:" << path;
            return false;
        }

        QString target = pathInfo.symLinkTarget();
        bool targetSafe = isPathSafe(target, basePath);

        if (!targetSafe) {
            qWarning() << "DiskUtils::isPathSafe: Symlink target is unsafe:" << target;
            return false;
        }
    }

    if (!basePath.isEmpty()) {
        QFileInfo baseInfo(basePath);
        QString canonicalBase;
        if (baseInfo.exists()) {
            canonicalBase = baseInfo.canonicalFilePath();
        } else {
            canonicalBase = resolveWithExistingAncestor(basePath);
        }
        canonicalBase = QDir::fromNativeSeparators(canonicalBase);
        canonicalBase = QDir::cleanPath(canonicalBase);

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

} 

