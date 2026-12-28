/*
 * DataClonePro - Task Repository
 * Handles CRUD operations for task and file data persistence
 * Copyright (C) 2026
 */

#ifndef TASKREPOSITORY_H
#define TASKREPOSITORY_H

#include <QObject>
#include <QList>
#include <QMap>
#include <QHash>
#include <QSet>
#include <QString>
#include <QVariant>
#include <QMutex>
#include <QThread>
#include <QCoreApplication>
#include <functional>
#include <atomic>
#include <QSqlDatabase>
#include <QSqlQuery>
#include "models/dbmodels.h"

  
class TaskRepository : public QObject
{
    Q_OBJECT

public:
      
    explicit TaskRepository(QObject* parent = nullptr);

      
    ~TaskRepository();

    

      
    bool saveTask(const TaskRecord& record);

      
    bool updateTaskStatus(const QString& taskId, Task::Status status,
                          const QDateTime& startedAt = QDateTime(),
                          bool allowFailedRestart = false);

    bool updateTaskNotification(const QString& taskId, bool enableNotification);

    bool updateTaskName(const QString& taskId, const QString& name);

    bool updateTaskPriority(const QString& taskId, int priority);

      
    bool saveTaskResult(const QString& taskId, const TaskResult& result, bool hasFileDetails = true, qint64 copyDurationMs = 0);

      
    bool softDeleteTask(const QString& taskId);

      
    bool hardDeleteTask(const QString& taskId);

      
    int hardDeleteTasks(const QStringList& taskIds);

      
    void clearShardCacheForTasks(const QStringList& taskIds);

      
    QStringList archiveTasks(const QStringList& taskIds);

      
    int moveTasksToArchive(const QStringList& taskIds, QString* outError = nullptr);

      
    int softDeleteTasks(const QStringList& taskIds, QString* outError = nullptr);

      
    int restoreTasksFromArchive(const QStringList& taskIds, QStringList* outRestoredIds = nullptr);

    

      
    bool saveFileRecords(const QString& taskId, const QList<FileRecord>& records);

      
    bool updateFileRecord(const QString& taskId, const FileRecord& record);

      
    QList<FileRecord> getFileRecords(const QString& taskId);

      
    QList<FileRecord> getFileRecords(const QString& taskId, const QList<QSqlDatabase>& databases);

      
    int getFileRecordCount(const QString& taskId, bool* ok = nullptr);

      
    QList<FileRecord> getFileRecordsPaginated(const QString& taskId, int offset, int limit,
                                               bool* ok = nullptr);

      
    QList<FileRecord> getFileRecordsPaginatedByDest(const QString& taskId, const QString& destPathPrefix, int offset, int limit);

      
    int getFileRecordCountByDest(const QString& taskId, const QString& destPathPrefix);

      
    QList<int> getFileRecordCountsByDest(const QString& taskId, const QStringList& destPaths);

      
    QList<FileRecord> getFileRecordsPaginatedBySubtask(const QString& taskId, const QString& subtaskId,
                                                        int offset, int limit, int totalCount = 0,
                                                        bool* ok = nullptr);

      
    int getPrimaryFileRecordCount(const QString& taskId);

      
    QList<FileRecord> getPrimaryFileRecordsPaginated(const QString& taskId, int offset, int limit,
                                                     int totalCount = 0, bool* ok = nullptr);

      
    QList<FileRecord> getPrimaryFileRecords(const QString& taskId);

    

      
    bool saveSubTaskTime(const QString& taskId, const QString& subTaskId,
                         const QDateTime& startTime, const QDateTime& endTime, qint64 durationMs,
                         double avgSpeedMbps = 0.0);

      
    QMap<QString, SubTaskTimeRecord> getSubTaskTimeRecords(const QString& taskId, bool* ok = nullptr);

      
    int saveSubTaskTimeBatch(const QString& taskId, const QMap<QString, SubTaskTimeRecord>& records);

      
    QMap<QString, QMap<QString, SubTaskTimeRecord>> getSubTaskTimeRecordsBatch(const QStringList& taskIds);

      
    QMap<QString, int> getFileFormatDistributionSQL(const QString& taskId);

      
    QMap<QString, QMap<QString, int>> getFileFormatDistributionBatch(const QStringList& taskIds,
                                                                       bool* ok = nullptr);

    

      
    QList<TaskRecord> getAllVisibleTasks(bool* ok = nullptr);

      
    QList<TaskRecord> getAllVisibleTasksPaged(int page, int pageSize, int& totalCount,
                                               bool* queryOk = nullptr);

      
    QList<TaskRecord> getRecentVisibleTasks();

      
    QList<TaskRecord> getRecentVisibleTasksWithArchivedCount(int* archivedCount);

      
    QList<TaskRecord> getArchivedTasks(bool* ok = nullptr);

      
    int getArchivedTaskCount();

      
    QList<TaskRecord> getArchivedTasksPaged(int page, int pageSize);

      
    QList<TaskRecord> getTasksByDateRange(const QDateTime& start, const QDateTime& end);

      
    QList<TaskRecord> getTasksByStatus(Task::Status status, bool includeArchived = false);

      
    QList<TaskRecord> searchTasksByName(const QString& keyword);

      
    TaskRecord getTaskById(const QString& taskId, bool* ok = nullptr);

      
    QList<TaskRecord> getTasksByIds(const QStringList& taskIds, bool* ok = nullptr);

      
    int countCompletedTasks(const QStringList& taskIds, bool archived);

    

      
    bool beginTransaction();

      
    bool commitTransaction();

      
    bool rollbackTransaction();

    

      
    QList<TaskRecord> getAllTasks();

      
    QSet<QString> getAllTaskIds(bool* ok = nullptr);

    QHash<QString, bool> getAllTaskIdsWithArchiveStatus(bool* ok = nullptr);

    

      
    QList<FileQueryResult> searchFilesPaged(const FileQueryParams& params, int& totalCount);

      
    QList<FileQueryResult> searchFilesPaged(const FileQueryParams& params, int& totalCount,
                                            const QList<QSqlDatabase>& databases,
                                            QList<int>* outShardCounts = nullptr,
                                            std::function<void(int, int)> progressCallback = nullptr,
                                            std::atomic<bool>* cancelFlag = nullptr);

      
    QList<TaskRecord> getTasksPagedEfficient(int page, int pageSize, const TaskQueryParams& params, int& totalCount,
                                             bool* queryOk = nullptr);

      
    QList<TaskRecord> getTasksPagedEfficient(int page, int pageSize, const TaskQueryParams& params,
                                             int& totalCount, const QList<QSqlDatabase>& databases,
                                             bool* queryOk = nullptr);

      
    QString getDatabasePathForTask(const QString& taskId);

      
    QString lastSaveError() const;

     
    void setLastSaveError(const QString& error);

      
    bool hardDeleteTaskOnConnection(QSqlDatabase& db, const QString& taskId);

signals:
      
    void taskSaved(const QString& taskId);

      
    void taskDeleted(const QString& taskId);

      
    void errorOccurred(const QString& error);

private:
      
    TaskRecord recordFromQuery(const QSqlQuery& query);

      
    QList<TaskRecord> queryAcrossShards(
        const QString& sql,
        const QMap<QString, QVariant>& bindings,
        const QList<QSqlDatabase>& databases,
        bool* ok = nullptr
    );

      
    int countAcrossShards(
        const QString& sql,
        const QMap<QString, QVariant>& bindings,
        const QList<QSqlDatabase>& databases,
        bool* ok = nullptr
    );

      
    FileRecord fileRecordFromQuery(const QSqlQuery& query);

      
    QSqlDatabase findDatabaseForTask(const QString& taskId);

      
    QList<QSqlDatabase> getDatabasesForCurrentThread() const;

      
    QSqlDatabase getActiveDatabaseForCurrentThread() const;

      
    void clearTaskShardCache();

      
    QString serializeStringList(const QStringList& list) const;

      
    QStringList deserializeStringList(const QString& json) const;

      
    QHash<QString, QString> m_taskShardCache;

      
    QHash<QString, QString> m_taskShardPathCache;

      
    mutable QMutex m_cacheMutex;

    
    
    
    mutable QMutex m_lastSaveErrorMutex;
    QString m_lastSaveError;

    
    static constexpr int MAX_SHARD_FETCH = 5000;
    
};

#endif 

