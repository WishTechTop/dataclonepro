/*
 * DataClonePro - Task
 * Represents a single copy task
 * Copyright (C) 2026
 */

#ifndef TASK_H
#define TASK_H

#include <QObject>
#include <QPointer>
#include <QString>
#include <QUuid>
#include <QMap>
#include <QFuture>
#include <QAtomicInt>
#include <atomic>
#include <memory>
#include "models/datamodels.h"

class FileCopier;
class CopySpeedCalculator;
struct SubTaskTimeRecord;

class Task : public QObject
{
    Q_OBJECT

public:
    enum class Phase { Copy };
    enum class Status { Pending, Scanning, Running, Paused, Completed, Failed, Waiting };
    
    enum class ErrorKind : int { Other = 0, Scan = 1, Report = 2 };
    ErrorKind lastErrorKind() const { return static_cast<ErrorKind>(m_lastErrorKind.load(std::memory_order_relaxed)); }

    static Phase safePhase(int value) {
        Q_UNUSED(value);
        return Phase::Copy;
    }

    static Status safeStatus(int value) {
        switch (value) {
        case 0: return Status::Pending;
        case 1: return Status::Scanning;
        case 2: return Status::Running;
        case 3: return Status::Paused;
        case 4: return Status::Completed;
        case 5: return Status::Failed;
        case 6: return Status::Waiting;
        default:
            qWarning("Invalid Task::Status value %d, defaulting to Pending", value);
            return Status::Pending;
        }
    }
    
    static bool isActiveStatus(Status status) {
        return status == Status::Pending || status == Status::Scanning ||
               status == Status::Running || status == Status::Paused ||
               status == Status::Waiting;
    }

    explicit Task(const TaskConfig& config, QObject *parent = nullptr);
    
      
    explicit Task(const TaskConfig& config, const QString& taskId, QObject *parent = nullptr);
    
    ~Task();
    
    
    void start();
    void pause();
    void resume();
    void stop();
    
    void finishStopAfterWorker(bool hadRunningWorkers);
    void markStopRequested();
    void clearStopRequested();
    
    
    bool requestStopFromWorker(int copierTimeoutMs = 3000, int scanTimeoutMs = 5000);
    
    bool stopAndWait(int timeoutMs = 3000);
    bool hasRunningWorkers() const;
    void cancelCopier();
    
    
    void startScanning();
    void cancelScanning();
    void prepareShutdown();
    bool hasScannedFiles() const;
    QList<FileInfo> getScannedFiles() const;
    qint64 getScannedTotalBytes() const;
    
    
    QString getId() const;
    QString getName() const;
    Status getStatus() const;
    bool isArchived() const;
    void setArchived(bool archived);
    Phase getCurrentPhase() const;
    double getProgress() const;
    QList<FileProgress> getFileList() const;
    QList<SubTaskProgress> getSubTasks() const;
    
    
    TaskConfig getConfig() const;
    TaskResult getResult() const;
    
      
    QDateTime getCreateTime() const;
    
      
    void setCreateTime(const QDateTime& createTime);
    
      
    void setName(const QString& name);
    
      
    void setConfig(const TaskConfig& config);
    
    
      
    TaskTimeInfo getTimeInfo() const;
    
      
    QList<SubTaskTimeInfo> getSubTaskTimeInfo() const;
    
    
      
    QString getHistoryStatusString() const;
    
      
    bool isIncomplete() const;
    
    
      
    bool canRestart() const;
    
      
    bool validatePathsForRestart() const;
    
      
    QString getRestartValidationError() const;
    
      
    void setStatus(Status status);
    
      
    Status getPreviousStatus() const;

    
    quint64 getExecutionGeneration() const { return m_copyGeneration; }
    
      
    void setTimeInfo(const QDateTime& startTime, const QDateTime& endTime, qint64 copyDurationMs = 0, double avgSpeedMBps = 0.0);
    
      
    void setHistoryFileRecords(const QList<FileProgress>& fileRecords);
    
      
    bool hasHistoryFileRecords() const;
    
      
    void setHistoryStats(int totalFiles, int successFiles, int failedFiles,
                         int skippedFiles, qint64 totalBytes, qint64 copiedBytes,
                         const QDateTime& startedAt = QDateTime(),
                         const QDateTime& completedAt = QDateTime(),
                         double avgSpeedMBps = 0.0);

    
    void setHistoryProgress(double progress);
    
      
    void setHistorySubTaskTimeInfo(const QMap<QString, SubTaskTimeRecord>& subTaskTimeRecords, qint64 copyDurationMs = 0, double avgSpeedMBps = 0.0);

    void setHasFileDetails(bool v) { m_hasFileDetails = v; }
    bool hasFileDetails() const { return m_hasFileDetails; }
    
    
    static QString statusToString(Status status);
    
signals:
    void statusChanged(Task::Status status);
    void progressUpdated(double progress);
    void fileProgressUpdated(const QString& filePath, const FileProgress& progress);
    void completed(bool success);
    void errorOccurred(const QString& error);
    void scanProgress(int filesFound, qint64 totalBytesFound);
    void scanCompleted(int totalFiles, qint64 totalBytes);
    void mhlSkippedDueToIncompatibleAlgorithm(const QString& algorithmName);

private slots:
    void onCopyProgressUpdated(qint64 bytesCopied, qint64 totalBytes);
    void onCopyCompleted(bool success);
    void onSubTaskProgressUpdated(int destIndex, qint64 bytesCopied, qint64 totalBytes, double smoothedSpeedMBps);

public:
      
    void updateSubTaskTimeInfo(const QString& subTaskId, const SubTaskTimeInfo& timeInfo);

      
    void resetTimeInfoForRestart();

      
    void aggregateSubTaskTiming();

private:
    void startCopyPhase();
    void stopInternal(bool waitForWorkers, bool hadRunningWorkers);
    void generateReports();
    
    
    void aggregateResultFromCopier();
    
    
    void releaseCopierSafely(int timeoutMs);

    QString m_id;
    TaskConfig m_config;
    std::atomic<Status> m_status{Status::Pending};  
    Phase m_currentPhase;
    std::atomic<double> m_progress{0.0};  
    QDateTime m_createTime;  
    
    TaskResult m_result;
    
    std::unique_ptr<FileCopier> m_copier;
    
    QPointer<FileCopier> m_retiredCopier;
    
    
    TaskTimeInfo m_timeInfo;                                              
    QMap<QString, SubTaskTimeInfo> m_subTaskTimeInfo;                     
    QMap<QString, std::unique_ptr<CopySpeedCalculator>> m_speedCalculators; 
    
    
    QList<FileProgress> m_historyFileRecords;                             

    bool m_hasFileDetails = true;
    
    
    Status m_previousStatus = Status::Pending;                          
    
    bool m_isArchived = false;                                            
    
    
    QList<FileInfo> m_scannedFiles;                                      
    qint64 m_scannedTotalBytes = 0;                                       
    QAtomicInt m_scanCancelled{0};                                        
    QAtomicInt m_scanSkipCompletion{0};                                   
    QFuture<void> m_scanFuture;                                           
    std::atomic<bool> m_scanCompleted{false};                             
    std::atomic<bool> m_stopRequested{false};                             
    std::atomic<bool> m_shuttingDown{false};                              
    quint64 m_copyGeneration = 0;                                         
    bool m_completionEmitted = false;                                      
    std::atomic<int> m_lastErrorKind{0};                                   

    friend class TestTaskManager;
    friend class TestTaskStateMatrix;
    friend class TestMainWindowDeviceEvents;
    friend class TestE2EUsageFlow;
};

#endif 

