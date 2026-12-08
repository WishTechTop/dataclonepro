/*
 * DataClonePro - File Copier Implementation
 * Copyright (C) 2026
 * 
 * 优化说明：
 * 1. 动态缓冲区：根据文件大小自动选择最优缓冲区（16KB-8MB）
 * 2. 边拷贝边计算：拷贝时同时计算源文件校验码，减少一次读取
 * 3. 写后验证：拷贝完成后读取目标文件验证，确保数据落盘正确
 * 4. 内存映射：中等大小文件（1MB-2GB）使用mmap加速校验
 * 
 * 性能提升：源文件读取从2次减少到1次，整体提升约50-70%
 */

#include "filecopier.h"
#include "checksumcalculator.h"
#include "checksumvalidator.h"
#include "copyspeedcalculator.h"
#include "utils/diskutils.h"
#include "utils/bufferutils.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDirIterator>
#include <QThread>
#include <QThreadPool>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMutexLocker>
#include <QStorageInfo>
#include <QtConcurrent>
#include <vector>
#include <limits>

#ifdef Q_OS_WIN
#include <windows.h>
#include <io.h>
#elif defined(Q_OS_MAC)
#include <unistd.h>
#include <fcntl.h>  
#include <sys/stat.h>
#else
#include <unistd.h>
#include <sys/stat.h>
#endif
#include <openssl/evp.h>

#if defined(LIBRESSL_VERSION_NUMBER) || OPENSSL_VERSION_NUMBER < 0x10100000L
#define EVP_MD_CTX_new()   EVP_MD_CTX_create()
#define EVP_MD_CTX_free(c) EVP_MD_CTX_destroy(c)
#endif
#include "xxhash.h"
#include "blake3.h"




constexpr qint64 MMAP_MIN_SIZE = 1 * 1024 * 1024;           
constexpr qint64 MMAP_MAX_SIZE = 2LL * 1024 * 1024 * 1024;  

namespace {



QString normalizePathForOverlap(const QString& path)
{
    const QFileInfo info(path);
    if (info.exists()) {
        const QString canonical = info.canonicalFilePath();
        if (!canonical.isEmpty())
            return QDir::cleanPath(QDir::fromNativeSeparators(canonical));
    }
    return QDir::cleanPath(QDir::fromNativeSeparators(path));
}



bool isSameOrInside(const QString& childIn, const QString& parentIn)
{
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    const Qt::CaseSensitivity cs = Qt::CaseInsensitive;
#else
    const Qt::CaseSensitivity cs = Qt::CaseSensitive;
#endif
    
    
    QString child = childIn.normalized(QString::NormalizationForm_C);
    QString parent = parentIn.normalized(QString::NormalizationForm_C);
    if (parent.endsWith('/'))
        return child.startsWith(parent, cs);
    return child.compare(parent, cs) == 0 || child.startsWith(parent + '/', cs);
}





QString resolvePathWithLinks(const QString& path)
{
    const QString p = QDir::cleanPath(QDir::fromNativeSeparators(path));
    const QString absolute = QDir::fromNativeSeparators(QFileInfo(p).absoluteFilePath());

    
    QString current;
    QStringList parts;
    if (absolute.size() >= 2 && absolute.at(1) == QLatin1Char(':')) {
        current = absolute.left(2) + QLatin1Char('/');           
        parts = absolute.mid(current.size()).split('/', Qt::SkipEmptyParts);
    } else {
        current = QStringLiteral("/");
        parts = absolute.mid(1).split('/', Qt::SkipEmptyParts);
    }

    for (const QString& part : parts) {
        QString next = current + part;
        const QFileInfo info(next);
        QString target;
        if (info.isSymLink())
            target = info.symLinkTarget();
        else if (info.isJunction())
            target = info.junctionTarget();
        if (!target.isEmpty()) {
            target = QDir::cleanPath(QDir::fromNativeSeparators(target));
            
            next = QDir::isAbsolutePath(target) ? target : QDir::cleanPath(current + QLatin1Char('/') + target);
        }
        current = next.endsWith(QLatin1Char('/')) ? next : next + QLatin1Char('/');
    }
    
    if (!parts.isEmpty())
        current.chop(1);

    
    const QFileInfo finalInfo(current);
    if (finalInfo.exists()) {
        const QString canonical = finalInfo.canonicalFilePath();
        if (!canonical.isEmpty())
            current = QDir::cleanPath(QDir::fromNativeSeparators(canonical));
    }
    return current;
}



bool isSameFileEntry(const QString& pathA, const QString& pathB)
{
#ifdef Q_OS_WIN
    const auto openForInfo = [](const QString& path) -> HANDLE {
        return CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), 0,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    };
    const HANDLE ha = openForInfo(pathA);
    if (ha == INVALID_HANDLE_VALUE) return false;
    const HANDLE hb = openForInfo(pathB);
    if (hb == INVALID_HANDLE_VALUE) { CloseHandle(ha); return false; }

    BY_HANDLE_FILE_INFORMATION ia{};
    BY_HANDLE_FILE_INFORMATION ib{};
    bool same = false;
    if (GetFileInformationByHandle(ha, &ia) && GetFileInformationByHandle(hb, &ib)) {
        same = ia.dwVolumeSerialNumber == ib.dwVolumeSerialNumber
            && ia.nFileIndexHigh == ib.nFileIndexHigh
            && ia.nFileIndexLow == ib.nFileIndexLow;
    }
    CloseHandle(ha);
    CloseHandle(hb);
    return same;
#else
    struct stat sa{};
    struct stat sb{};
    const QByteArray a = QFile::encodeName(pathA);
    const QByteArray b = QFile::encodeName(pathB);
    if (::stat(a.constData(), &sa) != 0 || ::stat(b.constData(), &sb) != 0) return false;
    return sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino;
#endif
}


constexpr const char* DEST_TEMP_SUFFIX = ".dataclone_tmp";

  
class DestWriteTarget
{
public:
    DestWriteTarget(const QString& dest, qint64 fileSize)
        : m_dest(dest), m_writePath(dest)
    {
        const QFileInfo info(dest);
        if (!info.exists() || info.isDir() || info.isSymLink()) return;

        const QStorageInfo storage(info.absolutePath());
        if (storage.isValid() && storage.bytesAvailable() < fileSize + 16LL * 1024 * 1024) {
            return;
        }
        m_writePath = dest + DEST_TEMP_SUFFIX;
        m_useTemp = true;
    }

    const QString& writePath() const { return m_writePath; }
    bool useTemp() const { return m_useTemp; }

    
    void inheritPermissions() const
    {
        if (m_useTemp) QFile::setPermissions(m_writePath, QFile::permissions(m_dest) | QFile::WriteOwner);
    }

    
    bool commit()
    {
        if (!m_useTemp) return true;
        m_useTemp = false;

        
        if (!QFileInfo(m_dest).isWritable()) {
            QFile::setPermissions(m_dest, QFile::permissions(m_dest) | QFile::WriteOwner);
        }
        if (QFile::rename(m_writePath, m_dest)) {
            return true;
        }
        
        const bool replaced = QFile::remove(m_dest) && QFile::rename(m_writePath, m_dest);
        if (!replaced) QFile::remove(m_writePath);
        return replaced;
    }

private:
    QString m_dest;
    QString m_writePath;
    bool m_useTemp = false;
};
} 

FileCopier::FileCopier(const CopyConfig& config, QObject *parent)
    : QObject(parent)
    , m_config(config)
    , m_paused(0)
    , m_cancelled(0)
    , m_currentDestIndex(0)
    , m_totalBytes(0)
    , m_validator(new ChecksumValidator(config.checksumAlgorithm, this))
{
    m_validator->setCancelCheck([this]() { return isCancelled(); });
    
    
    
    m_verifyWorkEnabled = (config.checksumAlgorithm != ChecksumAlgorithm::FileSize);

    
    for (int i = 0; i < config.destinationPaths.size(); ++i) {
        m_destCopiedBytes[i] = 0;
        m_destVerifiedBytes[i] = 0;
        m_speedCalculators[i] = std::make_shared<CopySpeedCalculator>(nullptr);
    }

    
    
    connect(m_validator, &ChecksumValidator::progressUpdated,
            this, &FileCopier::onValidatorProgress, Qt::DirectConnection);
}

FileCopier::~FileCopier()
{
    m_cancelled.storeRelease(1);
    m_paused.storeRelease(0);
    {
        QMutexLocker locker(&m_pauseMutex);
        m_pauseCondition.wakeAll();
    }
    if (m_copyFuture.isRunning()) {
        
        
        QElapsedTimer timer;
        timer.start();
        while (m_copyFuture.isRunning() && timer.elapsed() < 5000) {
            QThread::msleep(50);
        }
        if (m_copyFuture.isRunning()) {
            qWarning() << "FileCopier: copy thread still running after 5s timeout, destruction may cause UAF";
        }
    }
}

bool FileCopier::isRunning() const
{
    return m_copyFuture.isRunning();
}

void FileCopier::waitForFinished(int timeoutMs)
{
    if (m_copyFuture.isRunning()) {
        m_cancelled.storeRelease(1);
        m_paused.storeRelease(0);
        {
            QMutexLocker locker(&m_pauseMutex);
            m_pauseCondition.wakeAll();
        }
        
        QElapsedTimer timer;
        timer.start();
        while (m_copyFuture.isRunning() && timer.elapsed() < timeoutMs) {
            QThread::msleep(100);
        }
        if (m_copyFuture.isRunning()) {
            qWarning() << "FileCopier: copy thread did not finish within"
                       << timeoutMs << "ms timeout";
        }
    }
}

void FileCopier::start()
{
    if (m_copyFuture.isRunning()) {
        qWarning() << "FileCopier::start: copy is already running, ignoring";
        return;
    }
    m_cancelled.storeRelease(0);
    m_paused.storeRelease(0);
    m_safeThis = this;
    QPointer<FileCopier> safeThis = m_safeThis;
    
    
    if (m_sourceFiles.isEmpty()) {
        QMetaObject::invokeMethod(this, [safeThis]() {
            if (!safeThis) return;
            emit safeThis->stateChanged("scanning");
        }, Qt::QueuedConnection);
    } else {
        if (m_destFileProgressList.isEmpty()) {
            initializeDestProgressLists();
        }
    }
    
    m_copyFuture = QtConcurrent::run([safeThis]() {
        if (!safeThis) return;

        
        
        if (!safeThis->validateDestinationPaths()) {
            QMetaObject::invokeMethod(safeThis.data(), [safeThis]() {
                if (!safeThis) return;
                emit safeThis->completed(false);
            }, Qt::QueuedConnection);
            return;
        }
        
        
        if (safeThis->m_sourceFiles.isEmpty()) {
            safeThis->scanSourceFiles();
            if (safeThis->m_cancelled.loadAcquire()) return;
            QMetaObject::invokeMethod(safeThis.data(), [safeThis]() {
                if (!safeThis) return;
                emit safeThis->stateChanged("copying");
            }, Qt::QueuedConnection);
        }
        
        if (!safeThis) return;

        
        
        
        bool hasScanError;
        {
            QMutexLocker locker(&safeThis->m_progressMutex);
            hasScanError = !safeThis->m_scanError.isEmpty();
        }
        if (hasScanError) {
            QMetaObject::invokeMethod(safeThis.data(), [safeThis]() {
                if (!safeThis) return;
                emit safeThis->completed(false);
            }, Qt::QueuedConnection);
            return;
        }

        if (safeThis->m_sourceFiles.isEmpty()) {
            QMetaObject::invokeMethod(safeThis.data(), [safeThis]() {
                if (!safeThis) return;
                if (!safeThis->m_scanError.isEmpty()) {
                    emit safeThis->completed(false);
                } else {
                    emit safeThis->completed(true);
                }
            }, Qt::QueuedConnection);
            return;
        }
        
        bool success = true;
        bool wasCancelled = false;

        if (safeThis->m_config.parallelCopy &&
            safeThis->m_config.destinationPaths.size() > 1) {
            safeThis->copyToAllDestinationsParallel();
            
            if (!safeThis) return;
            
            bool hasFileFailure = false;
            {
                QMutexLocker locker(&safeThis->m_progressMutex);
                for (int i = 0; i < safeThis->m_config.destinationPaths.size(); ++i) {
                    if (safeThis->m_destFileProgressList.contains(i)) {
                        for (const FileProgress& fp : safeThis->m_destFileProgressList[i]) {
                            
                            
                            
                            if (fp.status == FileStatus::Failed) {
                                hasFileFailure = true;
                                break;
                            }
                        }
                    }
                    if (hasFileFailure) break;
                }
            }
            
            if (hasFileFailure) {
                success = false;
            } else if (safeThis->m_cancelled.loadAcquire()) {
                success = false;
                wasCancelled = true;
            }
            
            if (!safeThis) return;
            for (int i = 0; i < safeThis->m_config.destinationPaths.size(); ++i) {
                
                
                
                if (safeThis->m_cancelled.loadAcquire()) break;
                safeThis->emitSubTaskCompleted(i);
            }
        } else {
            for (int i = 0; i < safeThis->m_config.destinationPaths.size(); ++i) {
                if (!safeThis || safeThis->m_cancelled.loadAcquire()) {
                    success = false;
                    wasCancelled = true;
                    break;
                }
                safeThis->m_currentDestIndex.storeRelease(i);
                safeThis->copyToDestination(i, safeThis->m_config.destinationPaths[i]);
                
                if (!safeThis) return;
                safeThis->emitSubTaskCompleted(i);
                
                bool hasSkipped = false;
                bool hasFailed = false;
                {
                    QMutexLocker locker(&safeThis->m_progressMutex);
                    if (safeThis->m_destFileProgressList.contains(i)) {
                        for (const FileProgress& fp : safeThis->m_destFileProgressList[i]) {
                            if (fp.status == FileStatus::Skipped) {
                                hasSkipped = true;
                            } else if (fp.status == FileStatus::Failed) {
                                hasFailed = true;
                            }
                        }
                    }
                }
                
                
                
                Q_UNUSED(hasSkipped);
                if (hasFailed) {
                    success = false;
                    if (!QDir().exists(safeThis->m_config.sourcePath)) {
                        break;
                    }
                }
            }
        }
        
        if (!safeThis) return;
        
        if (success && !safeThis->m_cancelled.loadAcquire() && safeThis->m_continueScanning) {
            
            
            if (!safeThis->continueScanningAndCopy()) {
                success = false;
            }
            if (!safeThis) return;
            
            
            
            
            for (int i = 0; i < safeThis->m_config.destinationPaths.size(); ++i) {
                if (safeThis->m_cancelled.loadAcquire()) break;
                safeThis->emitSubTaskCompleted(i);
            }
        }
        
        if (!safeThis) return;
        
        
        
        {
            QMutexLocker locker(&safeThis->m_progressMutex);
            safeThis->m_perDestBuffers.clear();
            safeThis->m_speedCalculators.clear();
        }

        if (!safeThis->m_cancelled.loadAcquire()) {
            QMetaObject::invokeMethod(safeThis.data(), [safeThis, success]() {
                if (!safeThis || safeThis->m_cancelled.loadAcquire()) return;
                emit safeThis->stateChanged("completed");
                emit safeThis->completed(success && !safeThis->m_cancelled.loadAcquire());
            }, Qt::QueuedConnection);
        }
    });
}

void FileCopier::pause()
{
    QPointer<FileCopier> safeThis = m_safeThis;
    m_paused.storeRelease(1);
    QMetaObject::invokeMethod(this, [safeThis]() {
        if (!safeThis) return;
        emit safeThis->stateChanged("paused");
    }, Qt::QueuedConnection);
}

void FileCopier::resume()
{
    QPointer<FileCopier> safeThis = m_safeThis;
    m_paused.storeRelease(0);
    
    
    {
        QMutexLocker locker(&m_pauseMutex);
        m_pauseCondition.wakeAll();
    }
    QMetaObject::invokeMethod(this, [safeThis]() {
        if (!safeThis) return;
        emit safeThis->stateChanged("copying");
    }, Qt::QueuedConnection);
}

void FileCopier::cancel()
{
    QPointer<FileCopier> safeThis = m_safeThis;
    m_cancelled.storeRelease(1);
    {
        QMutexLocker locker(&m_pauseMutex);
        m_pauseCondition.wakeAll();
    }
    QMetaObject::invokeMethod(this, [safeThis]() {
        if (!safeThis) return;
        emit safeThis->stateChanged("cancelled");
    }, Qt::QueuedConnection);
}

bool FileCopier::isPaused() const
{
    return m_paused.loadAcquire() != 0;
}

bool FileCopier::isCancelled() const
{
    return m_cancelled.loadAcquire() != 0;
}

int FileCopier::getDestinationCount() const
{
    return m_config.destinationPaths.size();
}

int FileCopier::getCurrentDestIndex() const
{
    return m_currentDestIndex.loadAcquire();
}

 
 
const QList<FileInfo>& FileCopier::getSourceFiles() const
{
    Q_ASSERT(!m_copyFuture.isRunning() && "getSourceFiles() must not be called while copy is running");
    return m_sourceFiles;
}

QList<FileInfo> FileCopier::getSourceFilesCopy() const
{
    QMutexLocker locker(&m_progressMutex);
    return m_sourceFiles;
}

QList<FileProgress> FileCopier::getFileProgressList() const
{
    QMutexLocker locker(&m_progressMutex);
    
    if (m_destFileProgressList.contains(0)) {
        return m_destFileProgressList[0];
    }
    return QList<FileProgress>();
}

QList<FileProgress> FileCopier::getFileProgressListForDest(int destIndex) const
{
    QMutexLocker locker(&m_progressMutex);
    if (m_destFileProgressList.contains(destIndex)) {
        return m_destFileProgressList[destIndex];
    }
    return QList<FileProgress>();
}

bool FileCopier::pathOverlapsSource(const QString& sourcePath, const QString& path)
{
    if (sourcePath.isEmpty() || path.isEmpty()) return false;
    const QString source = resolvePathWithLinks(sourcePath);
    const QString target = resolvePathWithLinks(path);
    return isSameOrInside(target, source) || isSameOrInside(source, target);
}


bool FileCopier::destResolvesIntoSource(const QString& destFile, QString& resolvedPath)
{
    resolvedPath.clear();
    if (m_sourcePathForCompare.isEmpty()) return false;

    const QFileInfo destInfo(destFile);
    QString resolved;
    if (destInfo.isSymLink()) {
        
        resolved = resolvePathWithLinks(destFile);
    } else {
        
        const QString parentKey = destInfo.absolutePath();
        auto it = m_destDirCanonicalCache.constFind(parentKey);
        if (it == m_destDirCanonicalCache.constEnd()) {
            it = m_destDirCanonicalCache.insert(parentKey, resolvePathWithLinks(parentKey));
        }
        resolved = it.value() + '/' + destInfo.fileName();
    }
    resolvedPath = resolved;
    return isSameOrInside(resolved, m_sourcePathForCompare);
}



bool FileCopier::rejectDestInsideSource(int destIndex, int rowIndex, const QString& srcFilePath,
                                        const QString& destFile)
{
    QString resolvedPath;
    if (!destResolvesIntoSource(destFile, resolvedPath)) return false;

    {
        QMutexLocker locker(&m_progressMutex);
        if (m_destFileProgressList.contains(destIndex) && rowIndex >= 0
            && rowIndex < m_destFileProgressList[destIndex].size()) {
            m_destFileProgressList[destIndex][rowIndex].status = FileStatus::Failed;
            m_destFileProgressList[destIndex][rowIndex].errorMessage =
                tr("Destination resolves inside the source directory: %1").arg(resolvedPath);
        }
    }
    QMetaObject::invokeMethod(this, [safeThis = m_safeThis, filePath = srcFilePath, resolvedPath]() {
        if (!safeThis) return;
        emit safeThis->fileFailed(filePath, ErrorInfo(ErrorInfo::PathError,
            tr("Destination path is inside the source directory"),
            tr("Destination resolves inside the source directory: %1").arg(resolvedPath), filePath));
    }, Qt::QueuedConnection);
    return true;
}

bool FileCopier::validateDestinationPaths()
{
    const QFileInfo sourceInfo(m_config.sourcePath);
    
    const QString source = resolvePathWithLinks(m_config.sourcePath);
    m_sourcePathForCompare = source;
    m_destDirCanonicalCache.clear();

    for (const QString& destPath : m_config.destinationPaths) {
        const QString dest = resolvePathWithLinks(destPath);
        bool overlaps = isSameOrInside(dest, source)      
                     || isSameOrInside(source, dest);     
        
        if (!overlaps && sourceInfo.isFile()) {
            const QString outputFile = QDir(dest).filePath(sourceInfo.fileName());
            
            overlaps = isSameOrInside(normalizePathForOverlap(outputFile), source);
        }
        if (overlaps) {
            QMutexLocker locker(&m_progressMutex);
            m_scanError = tr("Destination path overlaps with the source path: %1").arg(destPath);
            qWarning() << "FileCopier:" << m_scanError;
            return false;
        }
    }
    return true;
}

void FileCopier::scanSourceFiles()
{
    {
        QMutexLocker locker(&m_progressMutex);
        m_sourceFiles.clear();
        m_destFileProgressList.clear();
        m_filePathToIndex.clear();
        m_totalBytes = 0;
        m_scanError.clear();
    }
    
    QFileInfo sourceInfo(m_config.sourcePath);
    
    if (!sourceInfo.exists()) {
        QMutexLocker locker(&m_progressMutex);
        m_scanError = tr("Source path does not exist: %1").arg(m_config.sourcePath);
        qWarning() << "FileCopier:" << m_scanError;
        return;
    }

    for (const QString& destPath : m_config.destinationPaths) {
        QStorageInfo storage(destPath);
        storage.refresh();
        if (!storage.isValid() || !storage.isReady()) {
            QString displayName = storage.isValid() ? storage.rootPath() : destPath;
            QMutexLocker locker(&m_progressMutex);
            m_scanError = tr("Destination drive does not exist: %1").arg(displayName);
            qWarning() << "FileCopier:" << m_scanError;
            return;
        }
        if (!QDir(destPath).exists()) {
            if (!QDir().mkpath(destPath)) {
                QMutexLocker locker(&m_progressMutex);
                m_scanError = tr("Cannot create destination directory: %1").arg(destPath);
                qWarning() << "FileCopier:" << m_scanError;
                return;
            }
        }
    }
    
    QList<FileInfo> scannedFiles;
    qint64 scannedBytes = 0;
    
    if (sourceInfo.isFile()) {
        FileInfo info;
        info.filePath = m_config.sourcePath;
        info.fileName = sourceInfo.fileName();
        info.extension = sourceInfo.suffix();
        info.size = sourceInfo.size();
        info.modifiedDate = sourceInfo.lastModified();
        scannedFiles.append(info);
        scannedBytes += info.size;
    } else if (sourceInfo.isDir()) {
        QDirIterator it(m_config.sourcePath, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            if (m_cancelled.loadAcquire()) {
                return;
            }
            it.next();
            const QFileInfo& fileInfo = it.fileInfo();
            
            FileInfo info;
            info.filePath = fileInfo.absoluteFilePath();
            info.fileName = fileInfo.fileName();
            info.extension = fileInfo.suffix();
            info.size = fileInfo.size();
            info.modifiedDate = fileInfo.lastModified();
            scannedFiles.append(info);
            scannedBytes += info.size;
        }
    } else {
        qWarning() << "FileCopier: Source path is neither file nor directory:" << m_config.sourcePath;
        
        
        QMutexLocker locker(&m_progressMutex);
        m_scanError = tr("Source path is neither file nor directory: %1").arg(m_config.sourcePath);
        return;
    }

    
    
    
    {
        QFileInfo recheck(m_config.sourcePath);
        recheck.refresh();
        if (!recheck.exists()) {
            QMutexLocker locker(&m_progressMutex);
            m_scanError = tr("Source path disappeared during scan: %1").arg(m_config.sourcePath);
            qWarning() << "FileCopier:" << m_scanError;
            return;
        }
    }

    
    
    
    for (const QString& destPath : m_config.destinationPaths) {
        qint64 availableBytes = DiskUtils::getAvailableSpace(destPath);
        if (availableBytes >= 0 && scannedBytes > availableBytes) {
            QString errMsg = tr("Insufficient disk space on %1: required %2 MB, available %3 MB")
                .arg(destPath)
                .arg(scannedBytes / (1024 * 1024))
                .arg(availableBytes / (1024 * 1024));
            qWarning() << "FileCopier:" << errMsg;
            {
                QMutexLocker locker(&m_progressMutex);
                m_scanError = errMsg;
            }
            return;
        }
    }

    {
        QMutexLocker locker(&m_progressMutex);
        m_sourceFiles = scannedFiles;
        m_totalBytes = scannedBytes;
    }

    initializeDestProgressLists();
}

void FileCopier::initializeDestProgressLists()
{
    
    
    
    QMutexLocker locker(&m_progressMutex);

    m_filePathToIndex.reserve(m_sourceFiles.size());
    for (int destIdx = 0; destIdx < m_config.destinationPaths.size(); ++destIdx) {
        QList<FileProgress> progressList;
        progressList.reserve(m_sourceFiles.size());
        for (int i = 0; i < m_sourceFiles.size(); ++i) {
            const FileInfo& info = m_sourceFiles[i];
            FileProgress progress;
            progress.filePath = info.filePath;
            progress.fileName = info.fileName;
            progress.format = info.extension;
            progress.size = info.size;
            progress.status = FileStatus::Pending;
            progress.checksumType = m_config.checksumAlgorithm;
            progress.destIndex = destIdx;
            progress.destinationPath = m_config.destinationPaths[destIdx];
            
            progress.createdDate = info.modifiedDate;
            progressList.append(progress);
            
            
            if (destIdx == 0) {
                m_filePathToIndex[info.filePath] = i;
            }
        }
        m_destFileProgressList[destIdx] = progressList;
        m_destCopiedBytes[destIdx] = 0;
        m_destVerifiedBytes[destIdx] = 0;
    }
}

void FileCopier::setPreScannedFiles(const QList<FileInfo>& files, qint64 totalBytes)
{
    m_sourceFiles = files;
    m_totalBytes = totalBytes;

    
    
    for (const QString& destPath : m_config.destinationPaths) {
        qint64 availableBytes = DiskUtils::getAvailableSpace(destPath);
        if (availableBytes >= 0 && m_totalBytes > availableBytes) {
            QString errMsg = tr("Insufficient disk space on %1: required %2 MB, available %3 MB")
                .arg(destPath)
                .arg(m_totalBytes / (1024 * 1024))
                .arg(availableBytes / (1024 * 1024));
            qWarning() << "FileCopier:" << errMsg;
            QMutexLocker locker(&m_progressMutex);
            m_scanError = errMsg;
            return;
        }
    }
}

void FileCopier::setContinueScanning(bool enabled)
{
    m_continueScanning.storeRelease(enabled ? 1 : 0);
}

bool FileCopier::continueScanningAndCopy()
{
    
    
    
    
    

    if (!m_continueScanning.loadAcquire()) {
        return true;
    }
    
    
    
    
    QSet<QString> scannedPaths;
    {
        QMutexLocker locker(&m_progressMutex);
        if (m_sourceFiles.isEmpty()) {
            return true;
        }
        for (const FileInfo& info : m_sourceFiles) {
            scannedPaths.insert(QDir::cleanPath(info.filePath));
        }
    }
    
    
    QList<FileInfo> additionalFiles;
    qint64 additionalBytes = 0;
    
    QFileInfo sourceInfo(m_config.sourcePath);
    if (sourceInfo.isFile()) {
        
        return true;
    }
    
    QDirIterator it(m_config.sourcePath, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        if (m_cancelled.loadAcquire()) {
            return true;  
        }
        
        it.next();
        const QFileInfo& fileInfo = it.fileInfo();
        QString cleanPath = QDir::cleanPath(fileInfo.absoluteFilePath());
        
        
        if (scannedPaths.contains(cleanPath)) {
            continue;
        }
        
        FileInfo info;
        info.filePath = fileInfo.absoluteFilePath();
        info.fileName = fileInfo.fileName();
        info.extension = fileInfo.suffix();
        info.size = fileInfo.size();
        info.modifiedDate = fileInfo.lastModified();
        additionalFiles.append(info);
        additionalBytes += info.size;
    }
    
    if (additionalFiles.isEmpty() || m_cancelled.loadAcquire()) {
        return true;
    }
    
    qDebug() << "FileCopier: Continue scanning found" << additionalFiles.size() 
             << "additional files," << additionalBytes << "bytes";
    
    
    
    
    int startIndex;
    {
        QMutexLocker locker(&m_progressMutex);
        
        
        startIndex = m_sourceFiles.size();
        m_sourceFiles.append(additionalFiles);
        m_totalBytes += additionalBytes;
        
        
        for (int destIdx = 0; destIdx < m_config.destinationPaths.size(); ++destIdx) {
            if (!m_destFileProgressList.contains(destIdx)) continue;
            
            for (int i = 0; i < additionalFiles.size(); ++i) {
                const FileInfo& info = additionalFiles[i];
                FileProgress progress;
                progress.filePath = info.filePath;
                progress.fileName = info.fileName;
                progress.size = info.size;
                progress.status = FileStatus::Pending;
                progress.checksumType = m_config.checksumAlgorithm;
                progress.destIndex = destIdx;
                progress.destinationPath = m_config.destinationPaths[destIdx];
                
                progress.createdDate = info.modifiedDate;
                m_destFileProgressList[destIdx].append(progress);
            }
        }
        
        
        for (int i = 0; i < additionalFiles.size(); ++i) {
            m_filePathToIndex[additionalFiles[i].filePath] = startIndex + i;
        }
    }
    
    
    bool appendOk = true;  
    for (int destIdx = 0; destIdx < m_config.destinationPaths.size(); ++destIdx) {
        if (m_cancelled.loadAcquire()) {
            return true;
        }
        m_currentDestIndex.storeRelease(destIdx);
        const QString& destPath = m_config.destinationPaths[destIdx];
        
        for (int i = 0; i < additionalFiles.size(); ++i) {
            if (m_cancelled.loadAcquire()) {
                return true;
            }

            if (m_paused.loadAcquire()) {
                QMutexLocker pauseLocker(&m_pauseMutex);
                while (m_paused.loadAcquire() && !m_cancelled.loadAcquire()) {
                    m_pauseCondition.wait(&m_pauseMutex, 100);
                }
                if (m_cancelled.loadAcquire()) {
                    return true;
                }
            }
            
            const FileInfo& fileInfo = additionalFiles[i];
            int globalIndex = startIndex + i;
            QString relativePath = calculateRelativePath(fileInfo.filePath);
            
            QPointer<FileCopier> safeThis = m_safeThis;
            QString filePath = fileInfo.filePath;
            QMetaObject::invokeMethod(this, [safeThis, filePath]() {
                if (!safeThis) return;
                emit safeThis->fileStarted(filePath);
            }, Qt::QueuedConnection);
            
            
            if (!DiskUtils::isPathSafe(relativePath)) {
                qWarning() << "FileCopier: Unsafe relative path detected, skipping:" << relativePath;
                {
                    QMutexLocker locker(&m_progressMutex);
                    if (m_destFileProgressList.contains(destIdx) && globalIndex < m_destFileProgressList[destIdx].size()) {
                        m_destFileProgressList[destIdx][globalIndex].status = FileStatus::Failed;
                    }
                }
                appendOk = false;  
                continue;
            }
            
            QString destFilePath = QDir::cleanPath(QDir(destPath).filePath(relativePath));
            
            if (!DiskUtils::isPathSafe(destFilePath, destPath)) {
                qWarning() << "FileCopier: Destination path escapes target directory:" << destFilePath << "base:" << destPath;
                {
                    QMutexLocker locker(&m_progressMutex);
                    if (m_destFileProgressList.contains(destIdx) && globalIndex < m_destFileProgressList[destIdx].size()) {
                        m_destFileProgressList[destIdx][globalIndex].status = FileStatus::Failed;
                    }
                }
                appendOk = false;  
                continue;
            }
            
            
            
            
            QString skipChecksum;
            if (shouldSkipFile(fileInfo.filePath, destFilePath, &skipChecksum)) {
                {
                    QMutexLocker locker(&m_progressMutex);
                    if (m_destFileProgressList.contains(destIdx) && globalIndex < m_destFileProgressList[destIdx].size()) {
                        m_destFileProgressList[destIdx][globalIndex].status = FileStatus::Skipped;
                        m_destFileProgressList[destIdx][globalIndex].progress = 1.0;
                        
                        const qint64 skipSize = m_destFileProgressList[destIdx][globalIndex].size;
                        m_destCopiedBytes[destIdx] += skipSize
                            - m_destFileProgressList[destIdx][globalIndex].bytesCopied;
                        m_destFileProgressList[destIdx][globalIndex].bytesCopied = skipSize;
                        m_destVerifiedBytes[destIdx] += skipSize
                            - m_destFileProgressList[destIdx][globalIndex].verifiedBytes;
                        m_destFileProgressList[destIdx][globalIndex].verifiedBytes = skipSize;
                        if (!skipChecksum.isEmpty()) {
                            m_destFileProgressList[destIdx][globalIndex].checksum = skipChecksum;
                            m_destFileProgressList[destIdx][globalIndex].checksumDate = QDateTime::currentDateTime();
                        }
                    }
                }
                QMetaObject::invokeMethod(this, [safeThis, filePath]() {
                    if (!safeThis) return;
                    emit safeThis->fileSkipped(filePath);
                }, Qt::QueuedConnection);
                
                
                
                continue;
            }

            
            
            if (isCancelled()) {
                return true;  
            }

            
            if (rejectDestInsideSource(destIdx, globalIndex, fileInfo.filePath, destFilePath)) {
                appendOk = false;
                continue;
            }

            
            
            
            {
                QFileInfo destFileInfo(destFilePath);
                if (!QDir().mkpath(destFileInfo.absolutePath())) {
                    qWarning() << "FileCopier: Failed to create destination directory:" << destFileInfo.absolutePath();
                    {
                        QMutexLocker locker(&m_progressMutex);
                        if (m_destFileProgressList.contains(destIdx) && globalIndex < m_destFileProgressList[destIdx].size()) {
                            m_destFileProgressList[destIdx][globalIndex].status = FileStatus::Failed;
                            m_destFileProgressList[destIdx][globalIndex].errorMessage = tr("Failed to create destination directory");
                        }
                    }
                    appendOk = false;
                    continue;
                }
            }

            
            {
                QMutexLocker locker(&m_progressMutex);
                if (m_destFileProgressList.contains(destIdx) && globalIndex < m_destFileProgressList[destIdx].size()) {
                    m_destFileProgressList[destIdx][globalIndex].status = FileStatus::Copying;
                }
            }
            
            
            QString srcChecksum;
            bool copyOk = copyFileOptimized(destIdx, fileInfo.filePath, destFilePath, srcChecksum);
            
            if (copyOk) {
                bool verified = verifyFileOptimized(destIdx, globalIndex, destFilePath, srcChecksum);

                
                if (isCancelled()) {
                    return true;  
                }

                if (verified) {
                    {
                        QMutexLocker locker(&m_progressMutex);
                        if (m_destFileProgressList.contains(destIdx) && globalIndex < m_destFileProgressList[destIdx].size()) {
                            m_destFileProgressList[destIdx][globalIndex].status = FileStatus::Completed;
                            m_destFileProgressList[destIdx][globalIndex].checksum = srcChecksum;
                        }
                    }
                    
                    
                    
                    updateFileProgress(destIdx, fileInfo.filePath, fileInfo.size, fileInfo.size);
                } else {
                    {
                        QMutexLocker locker(&m_progressMutex);
                        if (m_destFileProgressList.contains(destIdx) && globalIndex < m_destFileProgressList[destIdx].size()) {
                            m_destFileProgressList[destIdx][globalIndex].status = FileStatus::Failed;
                            
                            m_destFileProgressList[destIdx][globalIndex].errorMessage = tr("Checksum verification failed");
                        }
                    }
                    appendOk = false;  
                }
            } else {
                
                if (isCancelled()) {
                    return true;  
                }

                {
                    QMutexLocker locker(&m_progressMutex);
                    if (m_destFileProgressList.contains(destIdx) && globalIndex < m_destFileProgressList[destIdx].size()) {
                        m_destFileProgressList[destIdx][globalIndex].status = FileStatus::Failed;
                        
                        m_destFileProgressList[destIdx][globalIndex].errorMessage = tr("Copy failed: write error");
                    }
                }
                appendOk = false;  
            }
        }
    }
    
    return appendOk;
}

QString FileCopier::calculateRelativePath(const QString& sourceFilePath) const
{
    QFileInfo sourceInfo(m_config.sourcePath);
    QString sourceBasePath = QDir::cleanPath(sourceInfo.isDir() ? m_config.sourcePath : sourceInfo.absolutePath());
    
    QString relativePath = QDir::cleanPath(sourceFilePath);
    
    
    const QString qtRelative = QDir(sourceBasePath).relativeFilePath(relativePath);
    const bool escapesBase = qtRelative == QLatin1String("..") ||
                             qtRelative.startsWith(QLatin1String("../")) ||
                             qtRelative.startsWith(QLatin1String("..\\"));
    if (!escapesBase && !QDir(qtRelative).isAbsolute()) {
        relativePath = qtRelative;
    } else {
        relativePath = QFileInfo(sourceFilePath).fileName();
    }
    return relativePath;
}

void FileCopier::copyToDestination(int destIndex, const QString& destPath)
{
    QPointer<FileCopier> safeThis = m_safeThis;
    
    
    QList<FileInfo> sourceFilesSnapshot;
    {
        QMutexLocker locker(&m_progressMutex);
        sourceFilesSnapshot = m_sourceFiles;
    }

    for (int i = 0; i < sourceFilesSnapshot.size(); ++i) {
        if (m_cancelled.loadAcquire()) {
            return;
        }
        
        const FileInfo& fileInfo = sourceFilesSnapshot[i];
        QString relativePath = calculateRelativePath(fileInfo.filePath);

        
        if (!DiskUtils::isPathSafe(relativePath)) {
            qWarning() << "FileCopier: Unsafe relative path detected, skipping:" << relativePath;
            {
                QMutexLocker locker(&m_progressMutex);
                if (m_destFileProgressList.contains(destIndex) && i < m_destFileProgressList[destIndex].size()) {
                    m_destFileProgressList[destIndex][i].status = FileStatus::Failed;
                }
            }
            QMetaObject::invokeMethod(this, [safeThis, filePath = fileInfo.filePath]() {
                    if (!safeThis) return;
                    emit safeThis->fileFailed(filePath, ErrorInfo(ErrorInfo::PathError, tr("Unsafe path detected"), 
                                                      tr("Relative path contains path traversal characters"), filePath));
                }, Qt::QueuedConnection);
            continue;
        }

        QString destFilePath = QDir::cleanPath(QDir(destPath).filePath(relativePath));

        
        if (!DiskUtils::isPathSafe(destFilePath, destPath)) {
            qWarning() << "FileCopier: Destination path escapes target directory:" << destFilePath << "base:" << destPath;
            {
                QMutexLocker locker(&m_progressMutex);
                if (m_destFileProgressList.contains(destIndex) && i < m_destFileProgressList[destIndex].size()) {
                    m_destFileProgressList[destIndex][i].status = FileStatus::Failed;
                }
            }
            QMetaObject::invokeMethod(this, [safeThis, filePath = fileInfo.filePath, destFilePath]() {
                if (!safeThis) return;
                emit safeThis->fileFailed(filePath, ErrorInfo(ErrorInfo::PathError, tr("Path escapes target directory"), 
                                                  tr("Destination path is outside the target directory: %1").arg(destFilePath), filePath));
            }, Qt::QueuedConnection);
            continue;
        }
        
        
        {
            QMutexLocker locker(&m_progressMutex);
            if (m_destFileProgressList.contains(destIndex) && i < m_destFileProgressList[destIndex].size()) {
                m_destFileProgressList[destIndex][i].status = FileStatus::Copying;
            }
        }
        
        QMetaObject::invokeMethod(this, [safeThis, filePath = fileInfo.filePath]() {
            if (!safeThis) return;
            emit safeThis->fileStarted(filePath);
        }, Qt::QueuedConnection);
        
        
        QString skipChecksum;
        if (shouldSkipFile(fileInfo.filePath, destFilePath, &skipChecksum)) {
            {
                QMutexLocker locker(&m_progressMutex);
                if (m_destFileProgressList.contains(destIndex) && i < m_destFileProgressList[destIndex].size()) {
                    m_destFileProgressList[destIndex][i].status = FileStatus::Skipped;
                    m_destFileProgressList[destIndex][i].progress = 1.0;
                    
                    
                    const qint64 skipSize = m_destFileProgressList[destIndex][i].size;
                    m_destCopiedBytes[destIndex] += skipSize
                        - m_destFileProgressList[destIndex][i].bytesCopied;
                    m_destFileProgressList[destIndex][i].bytesCopied = skipSize;
                    m_destVerifiedBytes[destIndex] += skipSize
                        - m_destFileProgressList[destIndex][i].verifiedBytes;
                    m_destFileProgressList[destIndex][i].verifiedBytes = skipSize;
                    if (!skipChecksum.isEmpty()) {
                        m_destFileProgressList[destIndex][i].checksum = skipChecksum;
                        m_destFileProgressList[destIndex][i].checksumDate = QDateTime::currentDateTime();
                    }
                }
            }
            QMetaObject::invokeMethod(this, [safeThis, filePath = fileInfo.filePath]() {
                if (!safeThis) return;
                emit safeThis->fileSkipped(filePath);
            }, Qt::QueuedConnection);
            continue;
        }

        
        
        if (isCancelled()) {
            return;
        }

        
        if (rejectDestInsideSource(destIndex, i, fileInfo.filePath, destFilePath)) {
            continue;
        }

        
        QFileInfo destFileInfo(destFilePath);
        if (!QDir().mkpath(destFileInfo.absolutePath())) {
            qWarning() << "FileCopier: Failed to create destination directory:" << destFileInfo.absolutePath();
            {
                QMutexLocker locker(&m_progressMutex);
                if (m_destFileProgressList.contains(destIndex) && i < m_destFileProgressList[destIndex].size()) {
                    m_destFileProgressList[destIndex][i].status = FileStatus::Failed;
                }
            }
            QMetaObject::invokeMethod(this, [safeThis, filePath = fileInfo.filePath, destPath = destFileInfo.absolutePath()]() {
                if (!safeThis) return;
                emit safeThis->fileFailed(filePath, ErrorInfo(ErrorInfo::PathError, tr("Failed to create destination directory"),
                                                  tr("Cannot create directory: %1").arg(destPath), filePath));
            }, Qt::QueuedConnection);
            continue;
        }
        
        
        QString srcChecksum;
        bool success = false;
        
        
        success = copyFileOptimized(destIndex, fileInfo.filePath, destFilePath, srcChecksum);
        
        if (success) {
            bool verified = verifyFileOptimized(destIndex, i, destFilePath, srcChecksum);

            
            if (isCancelled()) {
                return;
            }

            {
                QMutexLocker locker(&m_progressMutex);
                if (m_destFileProgressList.contains(destIndex) && i < m_destFileProgressList[destIndex].size()) {
                    m_destFileProgressList[destIndex][i].status = verified ? FileStatus::Completed : FileStatus::Failed;
                    
                    
                    
                    if (verified) {
                        m_destFileProgressList[destIndex][i].bytesCopied = fileInfo.size;
                    }
                    
                    if (!verified) {
                        m_destFileProgressList[destIndex][i].errorMessage = tr("Checksum verification failed");
                    }

                    if (verified) {
                        
                        if (!srcChecksum.isEmpty()) {
                            m_destFileProgressList[destIndex][i].checksum = srcChecksum;
                        } else if (m_validator) {
                            m_destFileProgressList[destIndex][i].checksum = m_validator->calculateChecksum(destFilePath);
                        }
                        m_destFileProgressList[destIndex][i].checksumDate = QDateTime::currentDateTime();
                    }
                }
            }
            
            QMetaObject::invokeMethod(this, [safeThis, filePath = fileInfo.filePath, verified]() {
                if (!safeThis) return;
                emit safeThis->fileCompleted(filePath, verified);
            }, Qt::QueuedConnection);
            
            
            if (!verified) {
                QFile::remove(destFilePath);
                QMetaObject::invokeMethod(this, [safeThis, filePath = fileInfo.filePath]() {
                if (!safeThis) return;
                emit safeThis->fileFailed(filePath, ErrorInfo(ErrorInfo::ChecksumFailed, tr("Checksum verification failed"), 
                                                  tr("Destination file checksum does not match source file"), filePath));
            }, Qt::QueuedConnection);
            continue;
            }
        } else {
            
            if (isCancelled()) {
                return;
            }

            {
                QMutexLocker locker(&m_progressMutex);
                if (m_destFileProgressList.contains(destIndex) && i < m_destFileProgressList[destIndex].size()) {
                    m_destFileProgressList[destIndex][i].status = FileStatus::Failed;
                    
                    m_destFileProgressList[destIndex][i].errorMessage = tr("Copy failed: write error");
                }
            }

            QMetaObject::invokeMethod(this, [safeThis, filePath = fileInfo.filePath]() {
                if (!safeThis) return;
                emit safeThis->fileFailed(filePath, ErrorInfo(ErrorInfo::FileWriteFailed, tr("Copy failed"),
                                                  tr("Failed to write to destination file"), filePath));
            }, Qt::QueuedConnection);

            continue;  
        }
    }
}

void FileCopier::copyToAllDestinationsParallel()
{
    QPointer<FileCopier> safeThis = m_safeThis;
    int destCount = m_config.destinationPaths.size();

    
    QList<FileInfo> sourceFilesSnapshot;
    {
        QMutexLocker locker(&m_progressMutex);
        sourceFilesSnapshot = m_sourceFiles;
    }

    
    
    
    
    
    
    bool fatalError = false;

    for (int i = 0; i < sourceFilesSnapshot.size(); ++i) {
        if (m_cancelled.loadAcquire()) return;
        if (fatalError) break;

        const FileInfo& fileInfo = sourceFilesSnapshot[i];
        QString relativePath = calculateRelativePath(fileInfo.filePath);

        
        if (!DiskUtils::isPathSafe(relativePath)) {
            qWarning() << "FileCopier: Unsafe relative path detected, skipping:" << relativePath;
            QMutexLocker locker(&m_progressMutex);
            for (int d = 0; d < destCount; ++d) {
                if (m_destFileProgressList.contains(d) && i < m_destFileProgressList[d].size()) {
                    m_destFileProgressList[d][i].status = FileStatus::Failed;
                }
            }
            QMetaObject::invokeMethod(this, [safeThis, filePath = fileInfo.filePath]() {
                    if (!safeThis) return;
                    emit safeThis->fileFailed(filePath, ErrorInfo(ErrorInfo::PathError, tr("Unsafe path detected"), 
                                                      tr("Relative path contains path traversal characters"), filePath));
                }, Qt::QueuedConnection);
            fatalError = true;
            break;
        }

        QVector<bool> skipDest(destCount, false);
        QVector<QString> skipChecksums(destCount);

        QVector<QString> destFilePaths(destCount);
        for (int d = 0; d < destCount; ++d) {
            QString destPath = QDir::cleanPath(QDir(m_config.destinationPaths[d]).filePath(relativePath));
            if (!DiskUtils::isPathSafe(destPath, m_config.destinationPaths[d])) {
                qWarning() << "FileCopier: Destination path escapes target directory:" << destPath << "base:" << m_config.destinationPaths[d];
                skipDest[d] = true;
                destFilePaths[d] = destPath;
                QMutexLocker locker(&m_progressMutex);
                if (m_destFileProgressList.contains(d) && i < m_destFileProgressList[d].size()) {
                    m_destFileProgressList[d][i].status = FileStatus::Failed;
                }
            } else {
                destFilePaths[d] = destPath;
            }
        }

        {
            QMutexLocker locker(&m_progressMutex);
            for (int d = 0; d < destCount; ++d) {
                if (skipDest[d]) continue;
                if (m_destFileProgressList.contains(d) && i < m_destFileProgressList[d].size()) {
                    m_destFileProgressList[d][i].status = FileStatus::Copying;
                }
            }
        }

        QMetaObject::invokeMethod(this, [safeThis, filePath = fileInfo.filePath]() {
            if (!safeThis) return;
            emit safeThis->fileStarted(filePath);
        }, Qt::QueuedConnection);

        int skipCount = 0;          
        int identicalSkipCount = 0; 
        for (int d = 0; d < destCount; ++d) {
            
            
            if (skipDest[d]) {
                skipCount++;
                continue;
            }
            QString checksum;
            if (shouldSkipFile(fileInfo.filePath, destFilePaths[d], &checksum)) {
                skipDest[d] = true;
                skipChecksums[d] = checksum;
                skipCount++;
                identicalSkipCount++;
                QMutexLocker locker(&m_progressMutex);
                if (m_destFileProgressList.contains(d) && i < m_destFileProgressList[d].size()) {
                    m_destFileProgressList[d][i].status = FileStatus::Skipped;
                    m_destFileProgressList[d][i].progress = 1.0;
                    
                    const qint64 skipSize = m_destFileProgressList[d][i].size;
                    m_destCopiedBytes[d] += skipSize
                        - m_destFileProgressList[d][i].bytesCopied;
                    m_destFileProgressList[d][i].bytesCopied = skipSize;
                    m_destVerifiedBytes[d] += skipSize
                        - m_destFileProgressList[d][i].verifiedBytes;
                    m_destFileProgressList[d][i].verifiedBytes = skipSize;
                    if (!checksum.isEmpty()) {
                        m_destFileProgressList[d][i].checksum = checksum;
                        m_destFileProgressList[d][i].checksumDate = QDateTime::currentDateTime();
                    }
                }
            }
        }

        
        
        if (m_cancelled.loadAcquire()) {
            return;
        }

        if (skipCount == destCount) {
            
            
            
            if (identicalSkipCount == destCount) {
                QMetaObject::invokeMethod(this, [safeThis, filePath = fileInfo.filePath]() {
                    if (!safeThis) return;
                    emit safeThis->fileSkipped(filePath);
                }, Qt::QueuedConnection);
            } else {
                QMetaObject::invokeMethod(this, [safeThis, filePath = fileInfo.filePath]() {
                    if (!safeThis) return;
                    emit safeThis->fileFailed(filePath,
                        ErrorInfo(ErrorInfo::PathError, tr("Unsafe path detected"),
                                  tr("One or more destination paths failed the safety check"), filePath));
                }, Qt::QueuedConnection);
                fatalError = true;
                break;
            }
            continue;
        }

        
        for (int d = 0; d < destCount; ++d) {
            if (skipDest[d]) continue;
            
            if (rejectDestInsideSource(d, i, fileInfo.filePath, destFilePaths[d])) {
                skipDest[d] = true;
                continue;
            }
            QFileInfo dfi(destFilePaths[d]);
            if (!QDir().mkpath(dfi.absolutePath())) {
                qWarning() << "FileCopier: Failed to create destination directory:" << dfi.absolutePath() << "for destination" << d;
                skipDest[d] = true;
                {
                    QMutexLocker locker(&m_progressMutex);
                    if (m_destFileProgressList.contains(d) && i < m_destFileProgressList[d].size()) {
                        m_destFileProgressList[d][i].status = FileStatus::Failed;
                        m_destFileProgressList[d][i].errorMessage = tr("Cannot create directory: %1").arg(dfi.absolutePath());
                    }
                }
                QMetaObject::invokeMethod(this, [safeThis, filePath = fileInfo.filePath, destPath = dfi.absolutePath()]() {
                    if (!safeThis) return;
                    emit safeThis->fileFailed(filePath, ErrorInfo(ErrorInfo::PathError, tr("Failed to create destination directory"),
                                                      tr("Cannot create directory: %1").arg(destPath), filePath));
                }, Qt::QueuedConnection);
            }
        }

        
        QFile srcFile(fileInfo.filePath);
        FileGuard srcGuard(&srcFile);
        if (!srcFile.open(QIODevice::ReadOnly)) {
            for (int d = 0; d < destCount; ++d) {
                if (!skipDest[d]) {
                    QMutexLocker locker(&m_progressMutex);
                    if (m_destFileProgressList.contains(d) && i < m_destFileProgressList[d].size())
                        m_destFileProgressList[d][i].status = FileStatus::Failed;
                }
            }
            QMetaObject::invokeMethod(this, [safeThis, filePath = fileInfo.filePath]() {
                if (!safeThis) return;
                emit safeThis->fileFailed(filePath, ErrorInfo(ErrorInfo::FileOpenFailed, tr("Cannot open source file"), 
                                                  tr("Failed to open source file for reading"), filePath));
            }, Qt::QueuedConnection);
            continue;
        }

        qint64 fileSize = srcFile.size();
        qint64 bufferSize = getOptimalBufferSize(fileSize);
        QByteArray buffer;
        try {
            buffer.resize(bufferSize);
        } catch (const std::exception& e) {
            qWarning() << "FileCopier: Exception during buffer allocation:" << e.what();
            for (int d = 0; d < destCount; ++d) {
                if (!skipDest[d]) {
                    QMutexLocker locker(&m_progressMutex);
                    if (m_destFileProgressList.contains(d) && i < m_destFileProgressList[d].size())
                        m_destFileProgressList[d][i].status = FileStatus::Failed;
                }
            }
            QMetaObject::invokeMethod(this, [safeThis, filePath = fileInfo.filePath, bufferSize]() {
                if (!safeThis) return;
                emit safeThis->fileFailed(filePath, ErrorInfo(ErrorInfo::MemoryError, tr("Memory allocation failed"), 
                                                  tr("Failed to allocate buffer of size %1 bytes").arg(bufferSize), filePath));
            }, Qt::QueuedConnection);
            continue;
        }

        
        if (buffer.size() != bufferSize) {
            qWarning() << "FileCopier: Failed to allocate buffer of size" << bufferSize;
            for (int d = 0; d < destCount; ++d) {
                if (!skipDest[d]) {
                    QMutexLocker locker(&m_progressMutex);
                    if (m_destFileProgressList.contains(d) && i < m_destFileProgressList[d].size())
                        m_destFileProgressList[d][i].status = FileStatus::Failed;
                }
            }
            QMetaObject::invokeMethod(this, [safeThis, filePath = fileInfo.filePath, bufferSize]() {
                if (!safeThis) return;
                emit safeThis->fileFailed(filePath, ErrorInfo(ErrorInfo::MemoryError, tr("Memory allocation failed"), 
                                                  tr("Failed to allocate buffer of size %1 bytes").arg(bufferSize), filePath));
            }, Qt::QueuedConnection);
            fatalError = true;
            break;
        }

        
        std::vector<std::unique_ptr<QFile>> destFiles(destCount);
        
        std::vector<std::unique_ptr<DestWriteTarget>> writeTargets(destCount);
        
        QVector<bool> opened(destCount, false);
        bool openFailed = false;
        for (int d = 0; d < destCount; ++d) {
            if (skipDest[d]) continue;
            writeTargets[d] = std::make_unique<DestWriteTarget>(destFilePaths[d], srcFile.size());
            destFiles[d] = std::make_unique<QFile>(writeTargets[d]->writePath());
            if (destFiles[d]->open(QIODevice::WriteOnly)) {
                opened[d] = true;
                writeTargets[d]->inheritPermissions();
            } else {
                openFailed = true;
                QMutexLocker locker(&m_progressMutex);
                if (m_destFileProgressList.contains(d) && i < m_destFileProgressList[d].size())
                    m_destFileProgressList[d][i].status = FileStatus::Failed;
            }
        }
        if (openFailed) {
            
            
            
            {
                QMutexLocker locker(&m_progressMutex);
                for (int d = 0; d < destCount; ++d) {
                    if (skipDest[d]) continue;
                    if (m_destFileProgressList.contains(d) && i < m_destFileProgressList[d].size()) {
                        if (m_destFileProgressList[d][i].status == FileStatus::Copying) {
                            m_destFileProgressList[d][i].status = FileStatus::Failed;
                        }
                    }
                }
            }
            
            for (int d = 0; d < destCount; ++d) {
                if (opened[d] && destFiles[d]) {
                    destFiles[d]->close();
                    destFiles[d]->remove();
                }
            }
            QMetaObject::invokeMethod(this, [safeThis, filePath = fileInfo.filePath]() {
                if (!safeThis) return;
                emit safeThis->fileFailed(filePath, ErrorInfo(ErrorInfo::FileOpenFailed, tr("Cannot open destination file"), 
                                                  tr("Failed to open destination file for writing"), filePath));
            }, Qt::QueuedConnection);
            fatalError = true;
            break;
        }

        
        ChecksumCalculator checksumCalc(m_config.checksumAlgorithm);
        checksumCalc.init();

        
        qint64 fileBytesCopied = 0;
        bool copySuccess = true;

        while (!srcFile.atEnd()) {
            if (m_cancelled.loadAcquire()) {
                copySuccess = false;
                break;
            }
            
            if (m_paused.loadAcquire()) {
                QMutexLocker pauseLocker(&m_pauseMutex);
                while (m_paused.loadAcquire() && !m_cancelled.loadAcquire()) {
                    m_pauseCondition.wait(&m_pauseMutex, 100);
                }
                if (m_cancelled.loadAcquire()) { copySuccess = false; break; }
            }
            if (!copySuccess) break;

            qint64 readSize = srcFile.read(buffer.data(), bufferSize);
            if (readSize < 0) {
                qWarning() << "FileCopier: Read failed on source:" << fileInfo.filePath
                           << "error:" << srcFile.errorString();
                copySuccess = false;
                break;
            }
            if (readSize == 0) {
                break;
            }
            if (readSize > 0) {
                
                checksumCalc.update(buffer.constData(), readSize);

                
                
                
                
                
                
                
                
                
                
                
                
                
                
                
                
                {
                    
                    QVector<int> activeDests;
                    for (int d = 0; d < destCount; ++d) {
                        if (skipDest[d] || !destFiles[d]) continue;
                        activeDests.append(d);
                    }
                    
                    if (activeDests.size() > 1) {
                        
                        
                        
                        for (int idx = 0; idx < activeDests.size(); ++idx) {
                            int d = activeDests[idx];
                            qint64 written = destFiles[d]->write(buffer.constData(), readSize);
                            if (written != readSize) {
                                qWarning() << "FileCopier: Write failed on destination:" << destFilePaths[d]
                                           << "expected:" << readSize << "actual:" << written
                                           << "error:" << destFiles[d]->errorString();
                                QMutexLocker locker(&m_progressMutex);
                                if (m_destFileProgressList.contains(d) && i < m_destFileProgressList[d].size())
                                    m_destFileProgressList[d][i].status = FileStatus::Failed;
                                copySuccess = false;
                                break;
                            }
                        }
                    } else if (activeDests.size() == 1) {
                        
                        int d = activeDests[0];
                        qint64 writeSize = destFiles[d]->write(buffer.constData(), readSize);
                        if (writeSize != readSize) {
                            qWarning() << "FileCopier: Write failed on destination:" << destFilePaths[d]
                                       << "expected:" << readSize << "actual:" << writeSize
                                       << "error:" << destFiles[d]->errorString();
                            QMutexLocker locker(&m_progressMutex);
                            if (m_destFileProgressList.contains(d) && i < m_destFileProgressList[d].size())
                                m_destFileProgressList[d][i].status = FileStatus::Failed;
                            copySuccess = false;
                        }
                    }
                }
                if (!copySuccess) break;

                fileBytesCopied += readSize;

                
                {
                    QMutexLocker locker(&m_progressMutex);
                    for (int d = 0; d < destCount; ++d) {
                        if (skipDest[d]) continue;
                        m_destCopiedBytes[d] += readSize;
                        if (m_destFileProgressList.contains(d) && i < m_destFileProgressList[d].size()) {
                            m_destFileProgressList[d][i].bytesCopied = fileBytesCopied;
                            m_destFileProgressList[d][i].progress =
                                fileSize > 0 ? static_cast<double>(fileBytesCopied) / fileSize * 100.0 : 0;
                        }
                    }
                }

                
                
                
                qint64 now = QDateTime::currentMSecsSinceEpoch();
                int destToEmit = -1;
                {
                    QMutexLocker locker(&m_progressMutex);
                    for (int d = 0; d < destCount; ++d) {
                        if (skipDest[d]) continue;
                        qint64 lastUpdate = m_lastProgressUpdatePerDest.value(d, 0);
                        if (now - lastUpdate >= 100) {
                            m_lastProgressUpdatePerDest[d] = now;
                            destToEmit = d;
                            break;  
                        }
                    }
                }
                if (destToEmit >= 0) {
                    m_currentDestIndex.storeRelease(destToEmit);
                    emitTotalProgress();
                }
            }
        }

        
        QString srcChecksum = checksumCalc.finalize();

        
        
        for (int d = 0; d < destCount; ++d) {
            if (destFiles[d]) {
                destFiles[d]->flush();
#ifdef Q_OS_WIN
                
                int fd = destFiles[d]->handle();
                if (fd != -1) {
                    HANDLE h = (HANDLE)_get_osfhandle(fd);
                    if (h != INVALID_HANDLE_VALUE) {
                        if (!FlushFileBuffers(h)) {
                            qWarning() << "FileCopier: FlushFileBuffers failed, error:" << GetLastError();
                        }
                    }
                }
#elif defined(Q_OS_MAC)
                
                int fd = destFiles[d]->handle();
                if (fd != -1) {
                    if (fcntl(fd, F_FULLFSYNC) == -1) {
                        qWarning() << "FileCopier: F_FULLFSYNC failed";
                    }
                }
#else
                
                int fd = destFiles[d]->handle();
                if (fd != -1) {
                    if (fsync(fd) != 0) {
                        qWarning() << "FileCopier: fsync failed";
                    }
                }
#endif
                
            }
        }

        
        
        if (copySuccess) {
            for (int d = 0; d < destCount; ++d) {
                if (skipDest[d] || !writeTargets[d]) continue;
                destFiles[d]->close();
                if (!writeTargets[d]->commit()) {
                    qWarning() << "FileCopier: Failed to replace existing dest file:" << destFilePaths[d];
                    copySuccess = false;
                    break;
                }
            }
        }
        

        if (!copySuccess) {
            
            if (!isCancelled()) {
                QMutexLocker locker(&m_progressMutex);
                for (int d = 0; d < destCount; ++d) {
                    if (skipDest[d]) continue;
                    if (m_destFileProgressList.contains(d) && i < m_destFileProgressList[d].size()) {
                        if (m_destFileProgressList[d][i].status == FileStatus::Copying) {
                            m_destFileProgressList[d][i].status = FileStatus::Failed;
                            
                            m_destFileProgressList[d][i].errorMessage = tr("Copy failed: write error");
                        }
                    }
                }
            }
            for (int d = 0; d < destCount; ++d) {
                if (destFiles[d]) {
                    destFiles[d]->close();
                    if (destFiles[d]->exists()) destFiles[d]->remove();
                }
            }
            if (!isCancelled()) {
                QMetaObject::invokeMethod(this, [safeThis, filePath = fileInfo.filePath]() {
                    if (!safeThis) return;
                    emit safeThis->fileFailed(filePath, ErrorInfo(ErrorInfo::FileWriteFailed, tr("Copy failed"), 
                                                      tr("Failed to copy file to destination"), filePath));
                }, Qt::QueuedConnection);
            }
            fatalError = true;
            break;  
        }

        
        for (int d = 0; d < destCount; ++d) {
            if (skipDest[d]) continue;

            bool verified = verifyFileOptimized(d, i, destFilePaths[d], srcChecksum);
            if (isCancelled()) {
                
                for (int k = d; k < destCount; ++k) {
                    if (destFiles[k]) destFiles[k]->close();
                }
                fatalError = true;
                break;
            }
            {
                QMutexLocker locker(&m_progressMutex);
                if (m_destFileProgressList.contains(d) && i < m_destFileProgressList[d].size()) {
                    m_destFileProgressList[d][i].status = verified ? FileStatus::Completed : FileStatus::Failed;
                    
                    if (verified) {
                        m_destFileProgressList[d][i].bytesCopied = fileInfo.size;
                    }
                    
                    if (!verified) {
                        m_destFileProgressList[d][i].errorMessage = tr("Checksum verification failed");
                    }
                    if (verified && !srcChecksum.isEmpty()) {
                        m_destFileProgressList[d][i].checksum = srcChecksum;
                        m_destFileProgressList[d][i].checksumDate = QDateTime::currentDateTime();
                    }
                }
            }

            if (verified) {
                QMetaObject::invokeMethod(this, [safeThis, filePath = fileInfo.filePath]() {
                    if (!safeThis) return;
                    emit safeThis->fileCompleted(filePath, true);
                }, Qt::QueuedConnection);
            } else {
                
                if (destFiles[d]) {
                    destFiles[d]->close();
                    QFile::remove(destFilePaths[d]);
                }
                
                
                {
                    QMutexLocker locker(&m_progressMutex);
                    for (int rest = d + 1; rest < destCount; ++rest) {
                        if (skipDest[rest]) continue;
                        if (m_destFileProgressList.contains(rest) &&
                            i < m_destFileProgressList[rest].size()) {
                            m_destFileProgressList[rest][i].status = FileStatus::Failed;
                            m_destFileProgressList[rest][i].errorMessage =
                                tr("Verification aborted due to failure on another destination");
                        }
                    }
                }
                QMetaObject::invokeMethod(this, [safeThis, filePath = fileInfo.filePath]() {
                    if (!safeThis) return;
                    emit safeThis->fileFailed(filePath, ErrorInfo(ErrorInfo::ChecksumFailed, tr("Checksum verification failed"), 
                                                      tr("Destination file checksum does not match source file"), filePath));
                }, Qt::QueuedConnection);
                fatalError = true;
                break;  
            }
        }
    }
}





qint64 FileCopier::getOptimalBufferSize(qint64 fileSize)
{
    return BufferUtils::getOptimalBufferSize(fileSize);
}

bool FileCopier::shouldUseMmap(qint64 fileSize)
{
    
    return (fileSize >= MMAP_MIN_SIZE) && (fileSize <= MMAP_MAX_SIZE);
}

QString FileCopier::calculateChecksumMmap(const QString& filePath)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return QString();
    }
    
    qint64 fileSize = file.size();
    if (fileSize == 0) {
        file.close();
        if (m_config.checksumAlgorithm == ChecksumAlgorithm::XXH3) {
            XXH64_hash_t hash = XXH3_64bits(nullptr, 0);
            return QString("%1").arg(hash, 16, 16, QChar('0'));
        } else if (m_config.checksumAlgorithm == ChecksumAlgorithm::XXH128) {
            XXH128_hash_t hash = XXH3_128bits(nullptr, 0);
            return QString("%1%2")
                .arg(hash.high64, 16, 16, QChar('0'))
                .arg(hash.low64, 16, 16, QChar('0'));
        } else if (m_config.checksumAlgorithm == ChecksumAlgorithm::BLAKE3) {
            blake3_hasher hasher;
            blake3_hasher_init(&hasher);
            uint8_t output[BLAKE3_OUT_LEN];
            blake3_hasher_finalize(&hasher, output, BLAKE3_OUT_LEN);
            return QByteArray(reinterpret_cast<const char*>(output), BLAKE3_OUT_LEN).toHex();
        } else if (m_config.checksumAlgorithm == ChecksumAlgorithm::XXH64) {
            XXH64_hash_t hash = XXH64(nullptr, 0, 0);
            return QString("%1").arg(hash, 16, 16, QChar('0'));
        } else {
            return m_validator->calculateChecksum(filePath);
        }
    }

    
    
    if (fileSize < 0 ||
        static_cast<quint64>(fileSize) > static_cast<quint64>((std::numeric_limits<size_t>::max)())) {
        file.close();
        return m_validator->calculateChecksum(filePath);
    }
    size_t dataSize = static_cast<size_t>(fileSize);

    uchar* data = file.map(0, fileSize);
    if (!data) {
        file.close();
        return m_validator->calculateChecksum(filePath);
    }

    QString result;

    
    
    
    const size_t chunkSize = static_cast<size_t>(getOptimalBufferSize(fileSize));

    if (m_config.checksumAlgorithm == ChecksumAlgorithm::XXH3) {
        XXH3_state_t* state = XXH3_createState();
        if (!state || XXH3_64bits_reset(state) != XXH_OK) {
            if (state) XXH3_freeState(state);
            file.unmap(data);
            file.close();
            return m_validator->calculateChecksum(filePath);
        }
        for (size_t off = 0; off < dataSize; off += chunkSize) {
            
            if (isCancelled()) {
                XXH3_freeState(state);
                file.unmap(data);
                file.close();
                return QString();
            }
            const size_t len = qMin(chunkSize, dataSize - off);
            XXH3_64bits_update(state, reinterpret_cast<const char*>(data) + off, len);
            updateVerifyProgress(m_activeVerifyDest, m_activeVerifyFile, static_cast<qint64>(off + len));
        }
        XXH64_hash_t hash = XXH3_64bits_digest(state);
        XXH3_freeState(state);
        result = QString("%1").arg(hash, 16, 16, QChar('0'));
    } else if (m_config.checksumAlgorithm == ChecksumAlgorithm::XXH128) {
        XXH3_state_t* state = XXH3_createState();
        if (!state || XXH3_128bits_reset(state) != XXH_OK) {
            if (state) XXH3_freeState(state);
            file.unmap(data);
            file.close();
            return m_validator->calculateChecksum(filePath);
        }
        for (size_t off = 0; off < dataSize; off += chunkSize) {
            
            if (isCancelled()) {
                XXH3_freeState(state);
                file.unmap(data);
                file.close();
                return QString();
            }
            const size_t len = qMin(chunkSize, dataSize - off);
            XXH3_128bits_update(state, reinterpret_cast<const char*>(data) + off, len);
            updateVerifyProgress(m_activeVerifyDest, m_activeVerifyFile, static_cast<qint64>(off + len));
        }
        XXH128_hash_t hash = XXH3_128bits_digest(state);
        XXH3_freeState(state);
        result = QString("%1%2")
            .arg(hash.high64, 16, 16, QChar('0'))
            .arg(hash.low64, 16, 16, QChar('0'));
    } else if (m_config.checksumAlgorithm == ChecksumAlgorithm::BLAKE3) {
        blake3_hasher hasher;
        blake3_hasher_init(&hasher);
        for (size_t off = 0; off < dataSize; off += chunkSize) {
            
            if (isCancelled()) {
                file.unmap(data);
                file.close();
                return QString();
            }
            const size_t len = qMin(chunkSize, dataSize - off);
            blake3_hasher_update(&hasher, reinterpret_cast<const char*>(data) + off, len);
            updateVerifyProgress(m_activeVerifyDest, m_activeVerifyFile, static_cast<qint64>(off + len));
        }
        uint8_t output[BLAKE3_OUT_LEN];
        blake3_hasher_finalize(&hasher, output, BLAKE3_OUT_LEN);
        result = QByteArray(reinterpret_cast<const char*>(output), BLAKE3_OUT_LEN).toHex();
    } else if (m_config.checksumAlgorithm == ChecksumAlgorithm::XXH64) {
        XXH64_state_t* state = XXH64_createState();
        if (!state || XXH64_reset(state, 0) != XXH_OK) {
            if (state) XXH64_freeState(state);
            file.unmap(data);
            file.close();
            return m_validator->calculateChecksum(filePath);
        }
        for (size_t off = 0; off < dataSize; off += chunkSize) {
            
            if (isCancelled()) {
                XXH64_freeState(state);
                file.unmap(data);
                file.close();
                return QString();
            }
            const size_t len = qMin(chunkSize, dataSize - off);
            XXH64_update(state, reinterpret_cast<const char*>(data) + off, len);
            updateVerifyProgress(m_activeVerifyDest, m_activeVerifyFile, static_cast<qint64>(off + len));
        }
        XXH64_hash_t hash = XXH64_digest(state);
        XXH64_freeState(state);
        result = QString("%1").arg(hash, 16, 16, QChar('0'));
    } else {
        file.unmap(data);
        file.close();
        return m_validator->calculateChecksum(filePath);
    }
    
    file.unmap(data);
    file.close();
    
    return result;
}

void FileCopier::updateFileProgress(int destIndex, const QString& srcPath, 
                                    qint64 bytesCopied, qint64 fileSize)
{
    QMutexLocker locker(&m_progressMutex);
    if (m_destFileProgressList.contains(destIndex)) {
        
        auto it = m_filePathToIndex.constFind(srcPath);
        if (it != m_filePathToIndex.constEnd()) {
            int i = it.value();
            if (i < m_destFileProgressList[destIndex].size()) {
                m_destFileProgressList[destIndex][i].bytesCopied = bytesCopied;
                m_destFileProgressList[destIndex][i].progress = 
                    fileSize > 0 ? static_cast<double>(bytesCopied) / fileSize * 100.0 : 0;
            }
        }
    }
}

bool FileCopier::copyFileOptimized(int destIndex, const QString& src,
                                   const QString& dest, QString& srcChecksum)
{
    QPointer<FileCopier> safeThis = m_safeThis;
    QFile srcFile(src);
    if (!srcFile.open(QIODevice::ReadOnly)) {
        qWarning() << "FileCopier: Failed to open source file:" << src
                   << "error:" << srcFile.errorString();
        return false;
    }

    DestWriteTarget writeTarget(dest, srcFile.size());
    QFile destFile(writeTarget.writePath());
    if (!destFile.open(QIODevice::WriteOnly)) {
        QFileInfo destInfo(dest);
        if (destInfo.exists() && !destInfo.isWritable()) {
            QFile::setPermissions(dest, QFile::permissions(dest) | QFile::WriteOwner);
            if (!destFile.open(QIODevice::WriteOnly)) {
                qWarning() << "FileCopier: Failed to open dest file even after removing read-only:" << dest
                           << "error:" << destFile.errorString();
                srcFile.close();
                return false;
            }
        } else {
            qWarning() << "FileCopier: Failed to open dest file:" << dest
                       << "error:" << destFile.errorString();
            srcFile.close();
            return false;
        }
    }
    writeTarget.inheritPermissions();
    
    qint64 fileSize = srcFile.size();
    
    
    qint64 bufferSize = getOptimalBufferSize(fileSize);
    QByteArray& buffer = m_perDestBuffers[destIndex];
    try {
        if (buffer.size() != bufferSize) {
            buffer.resize(bufferSize);
        }
    } catch (const std::exception& e) {
        qWarning() << "FileCopier: Exception during buffer allocation:" << e.what();
        destFile.close();
        destFile.remove();
        return false;
    }
    
    
    ChecksumCalculator checksumCalc(m_config.checksumAlgorithm);
    checksumCalc.init();
    
    qint64 fileBytesCopied = 0;
    
    while (!srcFile.atEnd()) {
        if (m_cancelled.loadAcquire()) {
            destFile.close();
            srcFile.close();
            destFile.remove();
            return false;
        }

        if (m_paused.loadAcquire()) {
            QMutexLocker pauseLocker(&m_pauseMutex);
            while (m_paused.loadAcquire() && !m_cancelled.loadAcquire()) {
                m_pauseCondition.wait(&m_pauseMutex, 100);
            }
            if (m_cancelled.loadAcquire()) {
                destFile.close();
                srcFile.close();
                destFile.remove();
                return false;
            }
        }
        
        qint64 readSize = srcFile.read(buffer.data(), bufferSize);
        if (readSize < 0) {
            qWarning() << "FileCopier: Read failed on source:" << src
                       << "error:" << srcFile.errorString();
            destFile.close();
            srcFile.close();
            destFile.remove();
            return false;
        }
        if (readSize == 0) {
            break;
        }
        if (readSize > 0) {
            checksumCalc.update(buffer.constData(), readSize);

            
            qint64 writeSize = destFile.write(buffer.constData(), readSize);
            if (writeSize != readSize) {
                qWarning() << "FileCopier: Write failed on destination:" << dest
                           << "expected:" << readSize << "actual:" << writeSize
                           << "error:" << destFile.errorString();
                destFile.close();
                srcFile.close();
                destFile.remove();
                return false;
            }
            
            fileBytesCopied += readSize;
            
            {
                QMutexLocker locker(&m_progressMutex);
                m_destCopiedBytes[destIndex] += readSize;
            }
            
            
            qint64 now = QDateTime::currentMSecsSinceEpoch();

            
            
            
            bool shouldUpdate = false;
            {
                QMutexLocker locker(&m_progressMutex);
                qint64 lastDestUpdate = m_lastProgressUpdatePerDest.value(destIndex, 0);
                if (now - lastDestUpdate >= 100) {
                    m_lastProgressUpdatePerDest[destIndex] = now;
                    shouldUpdate = true;

                    
                    auto it = m_filePathToIndex.constFind(src);
                    if (it != m_filePathToIndex.constEnd()) {
                        int idx = it.value();
                        if (m_destFileProgressList.contains(destIndex) && idx < m_destFileProgressList[destIndex].size()) {
                            m_destFileProgressList[destIndex][idx].bytesCopied = fileBytesCopied;
                            m_destFileProgressList[destIndex][idx].progress =
                                fileSize > 0 ? static_cast<double>(fileBytesCopied) / fileSize * 100.0 : 0;
                        }
                    }
                }
            }

            if (shouldUpdate) {
                emitTotalProgress();
            }
        }
    }
    
    
    srcChecksum = checksumCalc.finalize();
    
    
    destFile.flush();
#ifdef Q_OS_WIN
    
    int fd = destFile.handle();
    if (fd != -1) {
        HANDLE h = (HANDLE)_get_osfhandle(fd);
        if (h != INVALID_HANDLE_VALUE) {
            if (!FlushFileBuffers(h)) {
                qWarning() << "FileCopier: FlushFileBuffers failed for" << dest
                           << "error:" << GetLastError();
            }
        }
    }
#elif defined(Q_OS_MAC)
    
    int fd = destFile.handle();
    if (fd != -1) {
        if (fcntl(fd, F_FULLFSYNC) == -1) {
            qWarning() << "FileCopier: F_FULLFSYNC failed for" << dest;
        }
    }
#else
    int fd = destFile.handle();
    if (fd != -1) {
        if (fsync(fd) != 0) {
            qWarning() << "FileCopier: fsync failed for" << dest;
        }
    }
#endif
    destFile.close();
    srcFile.close();
    
    if (!writeTarget.commit()) {
        qWarning() << "FileCopier: Failed to replace existing dest file:" << dest;
        return false;
    }
    
    return true;
}

bool FileCopier::verifyFileOptimized(int destIndex, int fileIndex, const QString& dest, const QString& srcChecksum)
{
    if (m_config.checksumAlgorithm == ChecksumAlgorithm::FileSize) {
        QFileInfo destInfo(dest);
        QString destSizeStr = QString::number(destInfo.size());
        bool match = srcChecksum == destSizeStr;
        qWarning() << "FileCopier: verifyFileOptimized [FileSize] srcChecksum:" << srcChecksum
                   << "destSize:" << destSizeStr << "match:" << match;
        return match;
    }

    QString destChecksum;
    QFileInfo destInfo(dest);
    qint64 fileSize = destInfo.size();

    
    
    
    m_activeVerifyDest = destIndex;
    m_activeVerifyFile = fileIndex;
    m_lastVerifyEmitMs = 0;
    {
        QMutexLocker locker(&m_progressMutex);
        if (m_destFileProgressList.contains(destIndex)
            && fileIndex >= 0 && fileIndex < m_destFileProgressList[destIndex].size()) {
            m_destFileProgressList[destIndex][fileIndex].status = FileStatus::Verifying;
        }
    }

    bool canUseMmap = (m_config.checksumAlgorithm == ChecksumAlgorithm::XXH64
                    || m_config.checksumAlgorithm == ChecksumAlgorithm::XXH3
                    || m_config.checksumAlgorithm == ChecksumAlgorithm::XXH128
                    || m_config.checksumAlgorithm == ChecksumAlgorithm::BLAKE3);

    if (canUseMmap && shouldUseMmap(fileSize)) {
        destChecksum = calculateChecksumMmap(dest);
    } else {
        destChecksum = m_validator->calculateChecksum(dest);
    }

    m_activeVerifyDest = -1;
    m_activeVerifyFile = -1;

    
    
    updateVerifyProgress(destIndex, fileIndex, fileSize);

    bool match = srcChecksum == destChecksum && !srcChecksum.isEmpty();
    if (!match) {
        qWarning() << "FileCopier: Checksum verification FAILED for" << dest
                   << "srcChecksum:" << srcChecksum << "destChecksum:" << destChecksum
                   << "algorithm:" << static_cast<int>(m_config.checksumAlgorithm);
    }
    return match;
}

void FileCopier::updateVerifyProgress(int destIndex, int fileIndex, qint64 verifiedBytes)
{
    if (!m_verifyWorkEnabled || destIndex < 0 || fileIndex < 0) return;

    bool progressed = false;
    {
        QMutexLocker locker(&m_progressMutex);
        if (!m_destFileProgressList.contains(destIndex)
            || fileIndex >= m_destFileProgressList[destIndex].size()) {
            return;
        }
        FileProgress& fp = m_destFileProgressList[destIndex][fileIndex];
        if (verifiedBytes > fp.verifiedBytes) {
            m_destVerifiedBytes[destIndex] += (verifiedBytes - fp.verifiedBytes);
            fp.verifiedBytes = verifiedBytes;
            progressed = true;
        }
    }

    
    if (progressed) {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - m_lastVerifyEmitMs >= 100) {
            m_lastVerifyEmitMs = now;
            emitTotalProgress();
        }
    }
}

void FileCopier::onValidatorProgress(qint64 bytesRead, qint64 totalBytes)
{
    Q_UNUSED(totalBytes);
    
    if (m_activeVerifyDest < 0 || m_activeVerifyFile < 0) return;
    updateVerifyProgress(m_activeVerifyDest, m_activeVerifyFile, bytesRead);
}

bool FileCopier::shouldSkipFile(const QString& src, const QString& dest, QString* outChecksum)
{
    QPointer<FileCopier> safeThis = m_safeThis;

    
    
    if (QFileInfo::exists(dest) && isSameFileEntry(src, dest)) {
        qWarning() << "FileCopier: Destination is the same physical file as the source (hard link), skipping:"
                   << src << "->" << dest;
        if (outChecksum) {
            if (m_config.checksumAlgorithm == ChecksumAlgorithm::FileSize)
                *outChecksum = QString::number(QFileInfo(src).size());
            else if (m_validator)
                *outChecksum = m_validator->calculateChecksum(dest);
        }
        return true;
    }

    if (!m_config.skipIdenticalFiles) {
        return false;
    }
    
    QFileInfo destInfo(dest);
    if (!destInfo.exists()) {
        return false;
    }
    
    QFileInfo srcInfo(src);
    
    
    const qint64 initialSrcSize = srcInfo.size();
    
    
    if (initialSrcSize != destInfo.size()) {
        return false;
    }
    
    
    
    
    if (m_config.checksumAlgorithm == ChecksumAlgorithm::FileSize) {
        qint64 srcMsecs = srcInfo.lastModified().toMSecsSinceEpoch();
        qint64 destMsecs = destInfo.lastModified().toMSecsSinceEpoch();
        if (qAbs(srcMsecs - destMsecs) > 2000) {
            return false;
        }
        bool identical = initialSrcSize == destInfo.size();
        if (identical && outChecksum) {
            *outChecksum = QString::number(initialSrcSize);
        }
        
        if (identical) {
            srcInfo.refresh();
            if (srcInfo.size() != initialSrcSize) {
                qWarning() << "FileCopier: TOCTOU detected - source file size changed during comparison:"
                           << src << "initial:" << initialSrcSize << "current:" << srcInfo.size();
                return false;  
            }
        }
        return identical;
    }
    
    
    
    
    
    if (m_validator) {
        bool identical = false;
        
        
        QFile srcFile(src);
        QFile destFile(dest);
        if (srcFile.open(QIODevice::ReadOnly) && destFile.open(QIODevice::ReadOnly)) {
            qint64 bufferSize = getOptimalBufferSize(initialSrcSize);
            QByteArray srcBuf(bufferSize, 0);
            QByteArray destBuf(bufferSize, 0);
            identical = true;
            
            while (!srcFile.atEnd()) {
                
                if (isCancelled()) {
                    identical = false;
                    break;
                }
                qint64 read1 = srcFile.read(srcBuf.data(), bufferSize);
                qint64 read2 = destFile.read(destBuf.data(), bufferSize);
                if (read1 < 0 || read2 < 0 || read1 != read2 ||
                    memcmp(srcBuf.constData(), destBuf.constData(), static_cast<size_t>(read1)) != 0) {
                    identical = false;
                    break;
                }
            }
        }
        
        
        
        if (identical) {
            srcInfo.refresh();
            const qint64 postCompareSize = srcInfo.size();
            if (postCompareSize != initialSrcSize) {
                qWarning() << "FileCopier: TOCTOU detected - source file size changed during comparison:"
                           << src << "initial:" << initialSrcSize << "current:" << postCompareSize;
                return false;  
            }
        }
        
        if (identical && outChecksum) {
            
            *outChecksum = m_validator->calculateChecksum(dest);
        }
        return identical;
    }
    
    return false;
}

void FileCopier::emitTotalProgress()
{
    QPointer<FileCopier> safeThis = m_safeThis;
    
    qint64 currentTimestamp = QDateTime::currentMSecsSinceEpoch();
    
    
    
    qint64 currentDestCopied;
    qint64 totalBytes;
    int destCount = m_config.destinationPaths.size();
    int currentDestIndex;
    qint64 totalCopied = 0;
    std::shared_ptr<CopySpeedCalculator> speedCalc;  

    
    
    
    struct SpeedSample { std::shared_ptr<CopySpeedCalculator> calc; qint64 copied; };
    QVector<SpeedSample> speedSamples;

    {
        QMutexLocker locker(&m_progressMutex);
        currentDestIndex = m_currentDestIndex.loadAcquire();
        currentDestCopied = m_destCopiedBytes.value(currentDestIndex, 0);
        totalBytes = m_totalBytes;

        
        for (auto it = m_destCopiedBytes.constBegin(); it != m_destCopiedBytes.constEnd(); ++it) {
            totalCopied += it.value();
        }

        
        
        if (m_verifyWorkEnabled) {
            for (auto it = m_destVerifiedBytes.constBegin(); it != m_destVerifiedBytes.constEnd(); ++it) {
                totalCopied += it.value();
            }
        }

        
        if (m_speedCalculators.contains(currentDestIndex)) {
            speedCalc = m_speedCalculators[currentDestIndex];
        }
        for (int d = 0; d < destCount; ++d) {
            if (m_speedCalculators.contains(d)) {
                speedSamples.append({ m_speedCalculators[d],
                                      m_destCopiedBytes.value(d, 0) });
            }
        }
    }
    

    
    for (const SpeedSample& sample : speedSamples) {
        if (sample.calc) {
            sample.calc->addDataPoint(sample.copied, currentTimestamp);
        }
    }

    
    double smoothedSpeedMBps = 0.0;
    if (speedCalc) {
        smoothedSpeedMBps = speedCalc->getCurrentSpeedMBps();
    }

    
    QMetaObject::invokeMethod(this, [safeThis, destIndex = currentDestIndex,
                                      copied = currentDestCopied,
                                      total = totalBytes,
                                      speed = smoothedSpeedMBps]() {
        if (!safeThis) return;
        emit safeThis->subTaskProgressUpdated(destIndex, copied, total, speed);
    }, Qt::QueuedConnection);

    
    
    
    
    
    const qint64 multiplier = static_cast<qint64>(qMax(destCount, 1)) *
                              (m_verifyWorkEnabled ? 2 : 1);
    qint64 total;
    const qint64 kMaxInt64 = (std::numeric_limits<qint64>::max)();
    if (totalBytes <= 0 || multiplier <= 0 ||
        totalBytes > kMaxInt64 / multiplier) {
        total = kMaxInt64;
    } else {
        total = totalBytes * multiplier;
    }
    total = qMax(total, qint64(1));

    
    QMetaObject::invokeMethod(this, [safeThis, totalCopied, total]() {
        if (!safeThis) return;
        emit safeThis->progressUpdated(totalCopied, total);
    }, Qt::QueuedConnection);
}

void FileCopier::emitSubTaskCompleted(int destIndex)
{
    QPointer<FileCopier> safeThis = m_safeThis;
    
    
    
    
    std::shared_ptr<CopySpeedCalculator> speedCalc;
    qint64 totalBytes;
    {
        QMutexLocker locker(&m_progressMutex);
        if (m_speedCalculators.contains(destIndex)) {
            speedCalc = m_speedCalculators[destIndex];
        }
        totalBytes = m_totalBytes;
    }
    
    
    double smoothedSpeedMBps = 0.0;
    if (speedCalc) {
        smoothedSpeedMBps = speedCalc->getCurrentSpeedMBps();
    }
    
    
    
    QMetaObject::invokeMethod(this, [safeThis, destIndex, totalBytes, smoothedSpeedMBps]() {
        if (!safeThis) return;
        emit safeThis->subTaskProgressUpdated(destIndex, totalBytes, totalBytes, smoothedSpeedMBps);
    }, Qt::QueuedConnection);
    
    
    emitTotalProgress();
}

CopySpeedCalculator* FileCopier::getSpeedCalculator(int destIndex) const
{
    QMutexLocker locker(&m_progressMutex);
    if (m_speedCalculators.contains(destIndex)) {
        return m_speedCalculators[destIndex].get();
    }
    return nullptr;
}

