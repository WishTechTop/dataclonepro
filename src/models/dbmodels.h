/*
 * DataClonePro - Database Models
 * Data structures for database persistence
 * Copyright (C) 2026
 */

#ifndef DBMODELS_H
#define DBMODELS_H

#include <QString>
#include <QStringList>
#include <QDateTime>
#include <QMap>
#include <QDebug>
#include "datamodels.h"
#include "core/task.h"

  
struct SubTaskTimeRecord {
    QString subTaskId;
    QDateTime startTime;
    QDateTime endTime;
    qint64 durationMs = 0;
    double avgSpeedMBps = 0.0;
    
    bool isValid() const {
        return !subTaskId.isEmpty() && durationMs >= 0;
    }
};

  
struct TaskRecord {
    QString id;
    QString name;
    QString sourcePath;
    QStringList destinationPaths;
    
    
    bool enableCopyPhase = true;
    ChecksumAlgorithm checksumAlgorithm = ChecksumAlgorithm::XXH64;
    bool skipIdenticalFiles = false;
    bool keepSourceDirName = true;   
    bool parallelCopy = false;       
    bool enableNotification = false; 
    
    
    Task::Status status = Task::Status::Pending;
    Task::Phase currentPhase = Task::Phase::Copy;
    double progress = 0.0;
    
    
    int totalFiles = 0;
    int successFiles = 0;
    int failedFiles = 0;
    int skippedFiles = 0;
    qint64 totalBytes = 0;
    qint64 copiedBytes = 0;
    
    qint64 copyDurationMs = 0;
    double avgSpeedMBps = 0.0;
    
    
    QDateTime createdAt;
    QDateTime startedAt;
    QDateTime completedAt;
    
    
    bool isDeleted = false;
    QDateTime deletedAt;
    
    
    bool isArchived = false;
    QDateTime archivedAt;

    bool hasFileDetails = true;

    int priority = 0;
    
      
    bool isValid() const {
        return !id.isEmpty() && 
               !name.isEmpty() && 
               !sourcePath.isEmpty() && 
               !destinationPaths.isEmpty() &&
               destinationPaths.size() <= 3 &&
               createdAt.isValid();
    }
    
      
    static TaskRecord fromTaskConfig(const TaskConfig& config, const QString& taskId) {
        TaskRecord record;
        record.id = taskId;
        record.name = config.taskName;
        record.sourcePath = config.sourcePath;
        record.destinationPaths = config.destinationPaths;
        record.enableCopyPhase = config.enableCopyPhase;
        record.checksumAlgorithm = config.checksumAlgorithm;
        record.skipIdenticalFiles = config.skipIdenticalFiles;
        record.keepSourceDirName = config.keepSourceDirName;
        record.parallelCopy = config.parallelCopy;
        record.enableNotification = config.enableNotification;
        record.hasFileDetails = config.recordFileDetails;
        record.status = Task::Status::Pending;
        record.currentPhase = Task::Phase::Copy;
        record.progress = 0.0;
        record.createdAt = QDateTime::currentDateTime();
        return record;
    }
    
      
    TaskConfig toTaskConfig() const {
        TaskConfig config;
        config.taskName = name;
        config.sourcePath = sourcePath;
        config.destinationPaths = destinationPaths;
        config.enableCopyPhase = enableCopyPhase;
        config.checksumAlgorithm = checksumAlgorithm;
        config.skipIdenticalFiles = skipIdenticalFiles;
        config.keepSourceDirName = keepSourceDirName;
        config.parallelCopy = parallelCopy;
        config.enableNotification = enableNotification;
        config.recordFileDetails = hasFileDetails;
        return config;
    }
    
      
    void updateFromTaskResult(const TaskResult& result) {
        totalFiles = result.totalFiles;
        successFiles = result.successFiles;
        failedFiles = result.failedFiles;
        skippedFiles = result.skippedFiles;
        totalBytes = result.totalBytes;
        copiedBytes = result.copiedBytes;
        startedAt = result.startTime;
        completedAt = result.endTime;
        avgSpeedMBps = result.avgSpeedMBps;  
    }
};

  
struct FileRecord {
    qint64 id = 0;
    QString taskId;
    
    
    QString filePath;
    QString fileName;
    QString fileExtension;
    qint64 fileSize = 0;
    
    
    qint64 bytesCopied = 0;
    double progress = 0.0;
    FileStatus status = FileStatus::Pending;
    QString errorMessage;
    
    
    QString checksum;
    ChecksumAlgorithm checksumType = ChecksumAlgorithm::XXH64;
    QDateTime checksumDate;
    
    
    QString destinationPath;
    
    
    QString subtaskId;
    
    
    QDateTime createdDate;
    
      
    bool isValid() const {
        return !taskId.isEmpty() && 
               !filePath.isEmpty() && 
               !fileName.isEmpty();
    }
    
      
    static FileRecord fromFileProgress(const FileProgress& progress, const QString& taskId) {
        FileRecord record;
        record.taskId = taskId;
        record.filePath = progress.filePath;
        record.fileName = progress.fileName;
        record.fileExtension = extractExtension(progress.fileName);
        record.fileSize = progress.size;
        record.bytesCopied = progress.bytesCopied;
        record.progress = progress.progress;
        record.status = progress.status;
        record.errorMessage = progress.errorMessage;
        record.checksum = progress.checksum;
        record.checksumType = progress.checksumType;
        record.checksumDate = progress.checksumDate;
        record.createdDate = progress.createdDate;
        record.destinationPath = progress.destinationPath;
        record.subtaskId = QString::number(progress.destIndex);
        return record;
    }
    
      
    static FileRecord fromFileResult(const FileResult& result, const QString& taskId, ChecksumAlgorithm algo = ChecksumAlgorithm::XXH64) {
        FileRecord record;
        record.taskId = taskId;
        record.filePath = result.sourcePath;
        record.fileName = result.fileName;
        record.fileExtension = extractExtension(result.fileName);
        record.fileSize = result.size;
        record.status = result.verified ? FileStatus::Completed : (result.errorMessage.isEmpty() ? FileStatus::Skipped : FileStatus::Failed);
        
        
        
        record.bytesCopied = result.verified ? result.size : 0;
        record.progress = result.verified ? 100.0 : 0.0;
        record.errorMessage = result.errorMessage;
        record.checksum = result.checksum;
        record.checksumType = algo;
        record.checksumDate = QDateTime::currentDateTime();
        record.createdDate = QDateTime::currentDateTime();
        record.destinationPath = result.destinationPath;
        return record;
    }
    
      
    FileProgress toFileProgress() const {
        FileProgress progress;
        progress.filePath = filePath;
        progress.fileName = fileName;
        progress.format = fileExtension;
        progress.size = fileSize;
        progress.bytesCopied = bytesCopied;
        progress.progress = this->progress;
        
        
        
        progress.verifiedBytes = (status == FileStatus::Completed || status == FileStatus::Skipped)
            ? fileSize : 0;
        progress.status = status;
        progress.errorMessage = errorMessage;
        progress.checksum = checksum;
        progress.checksumType = checksumType;
        progress.checksumDate = checksumDate;
        progress.createdDate = createdDate;
        progress.destinationPath = destinationPath;
        
        {
            bool ok = false;
            int idx = subtaskId.toInt(&ok);
            progress.destIndex = ok ? idx : 0;
            if (!ok && !subtaskId.isEmpty()) {
                qWarning() << "FileRecord::toFileProgress: non-numeric subtaskId:" << subtaskId;
            }
        }
        return progress;
    }
    
private:
      
    static QString extractExtension(const QString& fileName) {
        int dotIndex = fileName.lastIndexOf('.');
        if (dotIndex > 0 && dotIndex < fileName.length() - 1) {
            return fileName.mid(dotIndex + 1).toLower();
        }
        return QString();
    }
};

  
struct FileQueryParams {
    QString fileNamePattern;      
    QStringList fileExtensions;   
    QDateTime dateStart;          
    QDateTime dateEnd;            
    qint64 sizeMin = -1;          
    qint64 sizeMax = -1;          
    int page = 1;                 
    int pageSize = 100;           
    int cachedTotalCount = -1;    
    QList<int> shardCounts;       
    bool fileExtensionHasOther = false;   
    QStringList fileExtensionExcludeList; 
    
      
    bool hasFilters() const {
        return !fileNamePattern.isEmpty() ||
               !fileExtensions.isEmpty() ||
               fileExtensionHasOther ||
               dateStart.isValid() ||
               dateEnd.isValid() ||
               sizeMin >= 0 ||
               sizeMax >= 0;
    }
};

  
struct FileQueryResult {
    FileRecord fileRecord;
    QString taskName;             
    QDateTime taskCreatedAt;      
};

  
struct TaskQueryParams {
    QString namePattern;
    QDateTime dateStart;
    QDateTime dateEnd;
    Task::Status status = Task::Status::Pending;
    bool filterByStatus = false;
    bool includeDeleted = false;
    bool includeArchived = false;
    int cachedTotalCount = -1;
    
      
    bool hasFilters() const {
        return !namePattern.isEmpty() ||
               dateStart.isValid() ||
               dateEnd.isValid() ||
               filterByStatus;
    }
};

  
struct SummaryStatistics {
    int taskCount = 0;            
    int totalFiles = 0;           
    int successFiles = 0;         
    int failedFiles = 0;          
    int skippedFiles = 0;         
    
    qint64 totalBytes = 0;        
    qint64 copiedBytes = 0;       
    
    double totalDurationSeconds = 0.0;  
    double averageSpeedMBps = 0.0;      
    double totalAvgSpeedMBps = 0.0;     
    double successRate = 0.0;           
    
    QMap<QString, int> formatDistribution;
    
    void calculateSuccessRate() {
        if (totalFiles > 0) {
            successRate = static_cast<double>(successFiles) / totalFiles * 100.0;
        } else {
            successRate = 0.0;
        }
    }
    
    void calculateAverageSpeed() {
        if (totalAvgSpeedMBps > 0 && taskCount > 0) {
            averageSpeedMBps = totalAvgSpeedMBps / taskCount;
        } else if (taskCount > 0) {
            
            averageSpeedMBps = 0.0;
        } else if (copiedBytes > 0) {
            double duration = totalDurationSeconds > 0 ? totalDurationSeconds : 0.001;
            averageSpeedMBps = (static_cast<double>(copiedBytes) / (1024.0 * 1024.0)) / duration;
        } else {
            averageSpeedMBps = 0.0;
        }
    }
};

  
struct TaskStatistics {
    QString taskId;
    QString taskName;
    Task::Status status = Task::Status::Pending;
    
    int totalFiles = 0;
    int successFiles = 0;
    int failedFiles = 0;
    qint64 totalBytes = 0;
    qint64 copiedBytes = 0;
    
    double durationSeconds = 0.0;
    qint64 durationMs = 0;
    double successRate = 0.0;
    double avgSpeedMBps = 0.0;
    
    QDateTime createdAt;
    QDateTime startedAt;
    QDateTime completedAt;
    
    QMap<QString, int> formatDistribution;
    ChecksumAlgorithm checksumAlgorithm = ChecksumAlgorithm::XXH64;

    void calculateSuccessRate() {
        if (totalFiles > 0) {
            successRate = static_cast<double>(successFiles) / totalFiles * 100.0;
        } else {
            successRate = 0.0;
        }
    }

    static TaskStatistics fromTaskRecord(const TaskRecord& record) {
        TaskStatistics stats;
        stats.taskId = record.id;
        stats.taskName = record.name;
        stats.status = record.status;
        stats.totalFiles = record.totalFiles;
        stats.successFiles = record.successFiles;
        stats.failedFiles = record.failedFiles;
        stats.totalBytes = record.totalBytes;
        stats.copiedBytes = record.copiedBytes;
        stats.createdAt = record.createdAt;
        stats.startedAt = record.startedAt;
        stats.completedAt = record.completedAt;
        
        if (record.copyDurationMs > 0) {
            stats.durationMs = record.copyDurationMs;
            stats.durationSeconds = record.copyDurationMs / 1000.0;
        } else if (record.startedAt.isValid() && record.completedAt.isValid()) {
            stats.durationSeconds = record.startedAt.msecsTo(record.completedAt) / 1000.0;
        }
        
        stats.avgSpeedMBps = record.avgSpeedMBps;
        stats.checksumAlgorithm = record.checksumAlgorithm;
        stats.calculateSuccessRate();
        return stats;
    }
};


Q_DECLARE_METATYPE(TaskRecord)
Q_DECLARE_METATYPE(FileRecord)
Q_DECLARE_METATYPE(FileQueryParams)
Q_DECLARE_METATYPE(FileQueryResult)
Q_DECLARE_METATYPE(TaskQueryParams)
Q_DECLARE_METATYPE(SummaryStatistics)
Q_DECLARE_METATYPE(TaskStatistics)

#endif 

