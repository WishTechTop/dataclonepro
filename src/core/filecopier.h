/*
 * DataClonePro - File Copier
 * Handles file copying with verification and resume support
 * Copyright (C) 2026
 */

#ifndef FILECOPIER_H
#define FILECOPIER_H

#include <QObject>
#include <QAtomicInt>
#include <QList>
#include <QMap>
#include <QHash>
#include <QSet>
#include <QDateTime>
#include <QMutex>
#include <QWaitCondition>
#include <QFuture>
#include <QPointer>
#include <memory>
#include <atomic>
#include <QFile>
#include "models/datamodels.h"

class ChecksumValidator;
class CopySpeedCalculator;





class FileGuard {
public:
    explicit FileGuard(QFile* file = nullptr) : m_file(file) {}
    ~FileGuard() {
        if (m_file && m_file->isOpen()) {
            m_file->close();
        }
    }
    
    
    FileGuard(const FileGuard&) = delete;
    FileGuard& operator=(const FileGuard&) = delete;
    
    
    FileGuard(FileGuard&& other) noexcept : m_file(other.m_file) {
        other.m_file = nullptr;
    }
    FileGuard& operator=(FileGuard&& other) noexcept {
        if (this != &other) {
            if (m_file && m_file->isOpen()) {
                m_file->close();
            }
            m_file = other.m_file;
            other.m_file = nullptr;
        }
        return *this;
    }
    
    void setFile(QFile* file) {
        if (m_file && m_file->isOpen()) {
            m_file->close();
        }
        m_file = file;
    }
    
    QFile* get() const { return m_file; }
    QFile* operator->() const { return m_file; }
    explicit operator bool() const { return m_file != nullptr; }
    
private:
    QFile* m_file;
};


struct ErrorInfo {
    enum Code {
        NoError = 0,
        FileOpenFailed = 1,
        FileWriteFailed = 2,
        ChecksumFailed = 3,
        PathError = 4,
        MemoryError = 5,
        UnknownError = 99
    };
    
    Code code = NoError;
    QString message;
    QString details;
    QString filePath;
    
    ErrorInfo(Code c = NoError, const QString& msg = "", 
              const QString& det = "", const QString& path = "")
        : code(c), message(msg), details(det), filePath(path) {}
    
    bool isError() const { return code != NoError; }
    QString toString() const {
        return QString("[%1] %2 - %3").arg(code).arg(message).arg(details);
    }
};

class FileCopier : public QObject
{
    Q_OBJECT
    friend class TestFileCopier;

public:
    explicit FileCopier(const CopyConfig& config, QObject *parent = nullptr);
    ~FileCopier();

    
    void start();
    void pause();
    void resume();
    void cancel();
    
    void markAbandoned() { m_abandoned.store(true, std::memory_order_release); }
    
    
    bool isPaused() const;
    bool isCancelled() const;
    bool isRunning() const;
    void waitForFinished(int timeoutMs = 3000);
    int getDestinationCount() const;
    int getCurrentDestIndex() const;
    QString scanError() const { QMutexLocker locker(&m_progressMutex); return m_scanError; }
    
    
    
    const QList<FileInfo>& getSourceFiles() const;
    
    
    QList<FileInfo> getSourceFilesCopy() const;
    QList<FileProgress> getFileProgressList() const;
    QList<FileProgress> getFileProgressListForDest(int destIndex) const;
    
    
    void setPreScannedFiles(const QList<FileInfo>& files, qint64 totalBytes);
    
    
    void setContinueScanning(bool enabled);
    
signals:
    
    void progressUpdated(qint64 bytesCopied, qint64 totalBytes);
    
    void subTaskProgressUpdated(int destIndex, qint64 bytesCopied, qint64 totalBytes, double smoothedSpeedMBps);
    void fileStarted(const QString& filePath);
    void fileCompleted(const QString& filePath, bool verified);
    void fileFailed(const QString& filePath, const ErrorInfo& error);
    void fileSkipped(const QString& filePath);
    void completed(bool success);
    void stateChanged(const QString& state);

private:
    void scanSourceFiles();
    
    bool validateDestinationPaths();
    
    
    
    bool detectDestinationPathConflicts();
    
    
    
    QString diskSpaceError(const QList<FileInfo>& files) const;
public:
    
    
    static bool pathOverlapsSource(const QString& sourcePath, const QString& path);
    
    static bool pathsResolveToSameLocation(const QString& pathA, const QString& pathB);
    
    static bool pathsAreNested(const QString& pathA, const QString& pathB);
private:
    
    bool destResolvesIntoSource(const QString& destFile, QString& resolvedPath);
    
    bool rejectDestInsideSource(int destIndex, int rowIndex, const QString& srcFilePath,
                                const QString& destFile);
    QHash<QString, QString> m_destDirCanonicalCache;  
    QString m_sourcePathForCompare;                   
private:
    void initializeDestProgressLists();
    
    bool continueScanningAndCopy();
    void copyToDestination(int destIndex, const QString& destPath);
    void copyToAllDestinationsParallel();
    bool shouldSkipFile(const QString& src, const QString& dest, QString* outChecksum = nullptr);
    void emitTotalProgress();
    void emitSubTaskCompleted(int destIndex);
    
    bool waitIfPaused();
    
    
    static qint64 getOptimalBufferSize(qint64 fileSize);
    static bool shouldUseMmap(qint64 fileSize);
    
    bool copyFileOptimized(int destIndex, const QString& src, const QString& dest,
                           QString& srcChecksum, QString& writtenPath,
                           ErrorInfo::Code* errorCode = nullptr, QString* errorDetail = nullptr);
    bool verifyFileOptimized(int destIndex, int fileIndex, const QString& dest, const QString& srcChecksum);
    QString calculateChecksumMmap(const QString& filePath);
    void updateFileProgress(int destIndex, const QString& srcPath,
                           qint64 bytesCopied, qint64 fileSize);
    
    
    void updateVerifyProgress(int destIndex, int fileIndex, qint64 verifiedBytes);
    void onValidatorProgress(qint64 bytesRead, qint64 totalBytes);
    
    
    QString calculateRelativePath(const QString& sourceFilePath) const;
    
    CopyConfig m_config;
    QList<FileInfo> m_sourceFiles;
    
    
    QMap<int, QList<FileProgress>> m_destFileProgressList;
    
    QHash<QString, int> m_filePathToIndex;
    
    QSet<QString> m_plannedDestPaths;
    
    QMap<int, qint64> m_destCopiedBytes;
    
    QMap<int, qint64> m_destVerifiedBytes;
    
    bool m_verifyWorkEnabled = false;
    
    int m_activeVerifyDest = -1;
    int m_activeVerifyFile = -1;
    qint64 m_lastVerifyEmitMs = 0;  
    
    QAtomicInt m_paused;
    QAtomicInt m_cancelled;
    std::atomic<bool> m_abandoned{false};
    
    
    QMutex m_pauseMutex;
    QWaitCondition m_pauseCondition;
    
    QAtomicInt m_currentDestIndex;
    
    qint64 m_totalBytes;  
    
    QString m_scanError;
    
    QAtomicInt m_continueScanning{0};  
    
    
    
    
    
    QMap<int, qint64> m_lastProgressUpdatePerDest;
    
    
    
    ChecksumValidator* m_validator;
    
    
    
    
    
    mutable QMutex m_progressMutex;
    
    
    
    
    QMap<int, QByteArray> m_perDestBuffers;
    
    
    QMap<int, std::shared_ptr<CopySpeedCalculator>> m_speedCalculators;
    
    
    QFuture<void> m_copyFuture;
    
    
    std::atomic<bool> m_starting{false};

    QPointer<FileCopier> m_safeThis;
    
public:
    
    CopySpeedCalculator* getSpeedCalculator(int destIndex) const;
};


#endif 

