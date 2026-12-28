/*
 * DataClonePro - Task Repository Implementation
 * Handles CRUD operations for task and file data persistence
 * Copyright (C) 2026
 */

#include "taskrepository.h"
#include "databasemanager.h"
#include "shardmanager.h"
#include "../utils/transactionguard.h"

#include <QSqlQuery>
#include <QSqlError>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QDebug>
#include <QElapsedTimer>
#include <QFileInfo>
#include <algorithm>
#include <limits>
#include <QtConcurrent>


namespace TaskColumns {
    constexpr const char* SELECT_ALL =
        "id, name, source_path, destination_paths, "
        "enable_copy_phase, checksum_algorithm, "
        "skip_identical_files, keep_source_dir_name, "
        "parallel_copy, enable_notification, "
        "status, current_phase, progress, "
        "total_files, success_files, failed_files, skipped_files, "
        "total_bytes, copied_bytes, copy_duration_ms, avg_speed_mbps, "
        "created_at, started_at, completed_at, "
        "is_deleted, deleted_at, "
        "is_archived, archived_at, "
        "has_file_details, priority";
}



static QString escapeLikeWildcards(const QString& input)
{
    QString escaped = input;
    
    escaped.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    
    escaped.replace(QLatin1Char('%'), QStringLiteral("\\%"));
    escaped.replace(QLatin1Char('_'), QStringLiteral("\\_"));
    return escaped;
}


static int clampedPageEnd(int offset, int limit, int totalCount)
{
    return static_cast<int>(qMin<qint64>(qint64(offset) + qint64(limit), qint64(totalCount)));
}

static constexpr int DB_RETRY_BUDGET_MS = 5000;
static constexpr int DB_RETRY_DELAY_MS = 200;

  
class DbRetryBudget
{
public:
    DbRetryBudget() { m_elapsed.start(); }
    ~DbRetryBudget()
    {
        
        for (const QSqlDatabase& db : m_shrunkDbs) {
            if (!db.isValid() || !db.isOpen()) continue;
            QSqlQuery q(db);
            q.exec(QStringLiteral("PRAGMA busy_timeout = %1").arg(m_originalTimeoutMs));
        }
    }
    DbRetryBudget(const DbRetryBudget&) = delete;
    DbRetryBudget& operator=(const DbRetryBudget&) = delete;

    
    bool canRetry() const
    {
        return m_elapsed.elapsed() + DB_RETRY_DELAY_MS < DB_RETRY_BUDGET_MS;
    }

    
    bool waitForRetry(const QSqlDatabase& db, bool sleepBeforeRetry)
    {
        if (sleepBeforeRetry) {
            if (!canRetry()) return false;
            QThread::msleep(DB_RETRY_DELAY_MS);
        } else if (m_elapsed.elapsed() >= DB_RETRY_BUDGET_MS) {
            return false;
        }
        const qint64 left = DB_RETRY_BUDGET_MS - m_elapsed.elapsed();
        if (left <= 0 || !db.isValid() || !db.isOpen()) return false;
        if (m_shrunkDbs.isEmpty()) {
            
            QSqlQuery q(db);
            if (q.exec(QStringLiteral("PRAGMA busy_timeout")) && q.next()) {
                m_originalTimeoutMs = q.value(0).toInt();
            }
        }
        const bool alreadyShrunk = std::any_of(m_shrunkDbs.cbegin(), m_shrunkDbs.cend(),
            [&db](const QSqlDatabase& d) { return d.connectionName() == db.connectionName(); });
        if (!alreadyShrunk) m_shrunkDbs.append(db);
        QSqlQuery q(db);
        q.exec(QStringLiteral("PRAGMA busy_timeout = %1").arg(static_cast<int>(left)));
        return true;
    }

private:
    QElapsedTimer m_elapsed;
    QList<QSqlDatabase> m_shrunkDbs;
    int m_originalTimeoutMs = 5000;
};


static constexpr int MAX_SEARCH_RESULTS = 2000;
static constexpr int MAX_FILE_SEARCH_RESULTS = 30000;

TaskRepository::TaskRepository(QObject* parent)
    : QObject(parent)
{
    
    
    
    connect(&ShardManager::instance(), &ShardManager::shardAboutToBeDeleted,
            this, [this](const QString& filePath) {
        QString normalizedFilePath = ShardManager::normalizePath(filePath);
        QMutexLocker locker(&m_cacheMutex);
        for (auto it = m_taskShardCache.begin(); it != m_taskShardCache.end(); ) {
            auto pathIt = m_taskShardPathCache.find(it.key());
            if (pathIt != m_taskShardPathCache.end() &&
                ShardManager::normalizePath(pathIt.value()) == normalizedFilePath) {
                it = m_taskShardCache.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = m_taskShardPathCache.begin(); it != m_taskShardPathCache.end(); ) {
            if (ShardManager::normalizePath(it.value()) == normalizedFilePath) {
                it = m_taskShardPathCache.erase(it);
            } else {
                ++it;
            }
        }
        qDebug() << "TaskRepository: Pre-cleared cache entries for shard about to be deleted:" << filePath;
    });

    
    connect(&ShardManager::instance(), &ShardManager::shardDeleted,
            this, [this](const QString& filePath) {
        QString normalizedFilePath = ShardManager::normalizePath(filePath);
        QMutexLocker locker(&m_cacheMutex);
        for (auto it = m_taskShardCache.begin(); it != m_taskShardCache.end(); ) {
            auto pathIt = m_taskShardPathCache.find(it.key());
            if (pathIt != m_taskShardPathCache.end() &&
                ShardManager::normalizePath(pathIt.value()) == normalizedFilePath) {
                it = m_taskShardCache.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = m_taskShardPathCache.begin(); it != m_taskShardPathCache.end(); ) {
            if (ShardManager::normalizePath(it.value()) == normalizedFilePath) {
                it = m_taskShardPathCache.erase(it);
            } else {
                ++it;
            }
        }
        qDebug() << "TaskRepository: Cleared cache entries for deleted shard:" << filePath;
    });
}

TaskRepository::~TaskRepository()
{
}

QList<QSqlDatabase> TaskRepository::getDatabasesForCurrentThread() const
{
    auto& sm = ShardManager::instance();
    if (QThread::currentThread() != QCoreApplication::instance()->thread()) {
        return sm.getThreadLocalDatabases();
    }
    return sm.getLoadedDatabases();
}

QSqlDatabase TaskRepository::getActiveDatabaseForCurrentThread() const
{
    auto& sm = ShardManager::instance();
    if (QThread::currentThread() == QCoreApplication::instance()->thread()) {
        return sm.getActiveDatabase();
    }
    
    return sm.getActiveDatabaseForThread();
}

QString TaskRepository::lastSaveError() const
{
    QMutexLocker locker(&m_lastSaveErrorMutex);
    return m_lastSaveError;
}

void TaskRepository::setLastSaveError(const QString& error)
{
    QMutexLocker locker(&m_lastSaveErrorMutex);
    m_lastSaveError = error;
}

bool TaskRepository::saveTask(const TaskRecord& record)
{
    
    
    
    setLastSaveError(QString());
    
    if (!record.isValid()) {
        QString error = tr("Invalid task record: missing required fields");
        qWarning() << "TaskRepository:" << error;
        emit errorOccurred(error);
        return false;
    }

    
    
    
    {
        const QSqlDatabase existing = findDatabaseForTask(record.id);
        if (existing.isValid() && existing.isOpen()) {
            const QString error = tr("Task already exists: %1").arg(record.id);
            qWarning() << "TaskRepository:" << error;
            emit errorOccurred(error);
            return false;
        }
    }

    
    auto& sm = ShardManager::instance();

    
    if (!sm.isActiveShardWritable()) {
        if (!sm.checkAndRotate()) {
            qWarning() << "TaskRepository: No writable shard available";
            emit errorOccurred(tr("No writable shard available, disk may be full"));
            return false;
        }
    } else {
        
        sm.checkAndRotate();
    }

    QSqlDatabase database = getActiveDatabaseForCurrentThread();

    if (!database.isValid() || !database.isOpen()) {
        
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            QString error = tr("Database not connected");
            qWarning() << "TaskRepository:" << error;
            emit errorOccurred(error);
            return false;
        }
        database = db.getDatabase();
    }

    
    
    
    bool rotationRequested = false;
    struct DeferredRotation {
        bool* flag;
        ~DeferredRotation() {
            if (!*flag) return;
            
            
            if (QThread::currentThread() == QCoreApplication::instance()->thread()) {
                ShardManager::instance().terminateActiveShardAndRotate();
            } else {
                QMetaObject::invokeMethod(&ShardManager::instance(), []() {
                    ShardManager::instance().terminateActiveShardAndRotate();
                }, Qt::QueuedConnection);
            }
        }
    } deferredRotation{&rotationRequested};

    
    TransactionGuard guard(database);
    if (!guard.isActive()) {
        setLastSaveError(database.lastError().text());
        QString error = tr("Failed to begin transaction");
        qWarning() << "TaskRepository:" << error;
        emit errorOccurred(error);
        return false;
    }

    QSqlQuery query(database);
    
    
    query.prepare(R"(
        INSERT INTO tasks (
            id, name, source_path, destination_paths,
            enable_copy_phase, checksum_algorithm,
            skip_identical_files, keep_source_dir_name,
            parallel_copy, enable_notification,
            status, current_phase, progress,
            total_files, success_files, failed_files, skipped_files,
            total_bytes, copied_bytes, copy_duration_ms, avg_speed_mbps,
            created_at, started_at, completed_at,
            is_deleted, deleted_at,
            is_archived, archived_at,
            has_file_details, priority
        ) VALUES (
            :id, :name, :source_path, :destination_paths,
            :enable_copy_phase, :checksum_algorithm,
            :skip_identical_files, :keep_source_dir_name,
            :parallel_copy, :enable_notification,
            :status, :current_phase, :progress,
            :total_files, :success_files, :failed_files, :skipped_files,
            :total_bytes, :copied_bytes, :copy_duration_ms, :avg_speed_mbps,
            :created_at, :started_at, :completed_at,
            :is_deleted, :deleted_at,
            :is_archived, :archived_at,
            :has_file_details, :priority
        )
    )");

    
    query.bindValue(":id", record.id);
    query.bindValue(":name", record.name);
    query.bindValue(":source_path", record.sourcePath);
    query.bindValue(":destination_paths", serializeStringList(record.destinationPaths));
    
    query.bindValue(":enable_copy_phase", record.enableCopyPhase ? 1 : 0);
    query.bindValue(":checksum_algorithm", static_cast<int>(record.checksumAlgorithm));
    query.bindValue(":skip_identical_files", record.skipIdenticalFiles ? 1 : 0);
    query.bindValue(":keep_source_dir_name", record.keepSourceDirName ? 1 : 0);
    query.bindValue(":parallel_copy", record.parallelCopy ? 1 : 0);
    query.bindValue(":enable_notification", record.enableNotification ? 1 : 0);
    
    query.bindValue(":status", static_cast<int>(record.status));
    query.bindValue(":current_phase", static_cast<int>(record.currentPhase));
    query.bindValue(":progress", record.progress);
    
    query.bindValue(":total_files", record.totalFiles);
    query.bindValue(":success_files", record.successFiles);
    query.bindValue(":failed_files", record.failedFiles);
    query.bindValue(":skipped_files", record.skippedFiles);
    query.bindValue(":total_bytes", record.totalBytes);
    query.bindValue(":copied_bytes", record.copiedBytes);
    query.bindValue(":copy_duration_ms", record.copyDurationMs);
    query.bindValue(":avg_speed_mbps", record.avgSpeedMBps);

    query.bindValue(":created_at", record.createdAt.toString(Qt::ISODateWithMs));
    query.bindValue(":started_at", record.startedAt.isValid() ? record.startedAt.toString(Qt::ISODateWithMs) : QVariant());
    query.bindValue(":completed_at", record.completedAt.isValid() ? record.completedAt.toString(Qt::ISODateWithMs) : QVariant());
    
    query.bindValue(":is_deleted", record.isDeleted ? 1 : 0);
    query.bindValue(":deleted_at", record.deletedAt.isValid() ? record.deletedAt.toString(Qt::ISODateWithMs) : QVariant());
    
    query.bindValue(":is_archived", record.isArchived ? 1 : 0);
    query.bindValue(":archived_at", record.archivedAt.isValid() ? record.archivedAt.toString(Qt::ISODateWithMs) : QVariant());
    query.bindValue(":has_file_details", record.hasFileDetails ? 1 : 0);
    query.bindValue(":priority", record.priority);

    
    if (!query.exec()) {
        QString errorStr = query.lastError().text();
        setLastSaveError(errorStr);  
        QString error = tr("Failed to save task: %1").arg(errorStr);
        qWarning() << "TaskRepository:" << error;
        
        if (errorStr.contains("disk full", Qt::CaseInsensitive) ||
            errorStr.contains("SQLITE_FULL", Qt::CaseInsensitive) ||
            errorStr.contains("filesystem full", Qt::CaseInsensitive) ||
            errorStr.contains("database or disk is full", Qt::CaseInsensitive)) {
            qCritical() << "TaskRepository: Write failure detected, terminating shard writes";
            rotationRequested = true;  
        }
        
        emit errorOccurred(error);
        return false;
    }

    
    if (!guard.commit()) {
        
        
        
        QString errorStr = guard.commitErrorText();
        if (errorStr.isEmpty()) errorStr = database.lastError().text();
        setLastSaveError(errorStr);
        QString error = tr("Failed to commit transaction: %1").arg(errorStr);
        qWarning() << "TaskRepository:" << error;
        
        
        
        if (errorStr.contains("disk full", Qt::CaseInsensitive) ||
            errorStr.contains("SQLITE_FULL", Qt::CaseInsensitive) ||
            errorStr.contains("filesystem full", Qt::CaseInsensitive) ||
            errorStr.contains("database or disk is full", Qt::CaseInsensitive)) {
            qCritical() << "TaskRepository: Disk full detected on commit, terminating shard writes";
            rotationRequested = true;  
        }
        emit errorOccurred(error);
        return false;
    }

    qDebug() << "TaskRepository: Task saved successfully:" << record.id;
    setLastSaveError(QString());  
    
    {
        QMutexLocker locker(&m_cacheMutex);
        
        
        if (QThread::currentThread() == QCoreApplication::instance()->thread()) {
            m_taskShardCache.insert(record.id, database.connectionName());
        }
        m_taskShardPathCache.insert(record.id, database.databaseName());
    }
    
    
    ShardManager::instance().invalidateRotationSizeCache();
    emit taskSaved(record.id);
    return true;
}

TaskRecord TaskRepository::getTaskById(const QString& taskId, bool* ok)
{
    TaskRecord record;
    if (ok) *ok = false;
    
    
    QSqlDatabase targetDb = findDatabaseForTask(taskId);
    
    if (targetDb.isValid() && targetDb.isOpen()) {
        QSqlQuery query(targetDb);
        query.prepare(R"(
            SELECT id, name, source_path, destination_paths,
                   enable_copy_phase, checksum_algorithm,
                   skip_identical_files, keep_source_dir_name,
                   parallel_copy, enable_notification,
                   status, current_phase, progress,
                   total_files, success_files, failed_files, skipped_files,
                   total_bytes, copied_bytes, copy_duration_ms, avg_speed_mbps,
                   created_at, started_at, completed_at,
                   is_deleted, deleted_at,
                   is_archived, archived_at,
                   has_file_details, priority
            FROM tasks
            WHERE id = :id
        )");
        query.bindValue(":id", taskId);

        if (query.exec()) {
            if (query.next()) {
                if (ok) *ok = true;
                return recordFromQuery(query);
            }
        } else {
            qWarning() << "TaskRepository: Failed to query cached task shard" << targetDb.connectionName()
                       << ":" << query.lastError().text();
        }
    }

    
    
    
    
    
    QList<QSqlDatabase> databases;
    if (QThread::currentThread() == QCoreApplication::instance()->thread()) {
        databases = ShardManager::instance().getAllDatabases();
    }
    if (databases.isEmpty()) {
        databases = getDatabasesForCurrentThread();
    }
    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            qWarning() << "TaskRepository: Database not connected";
            emit errorOccurred(tr("Database not connected"));
            return record;
        }
        databases.append(db.getDatabase());
    }

    bool fallbackQueryOk = true;
    for (QSqlDatabase database : databases) {
        if (!database.isValid() || !database.isOpen()) {
            fallbackQueryOk = false;
            continue;
        }

        QSqlQuery query(database);
        query.prepare(R"(
            SELECT id, name, source_path, destination_paths,
                   enable_copy_phase, checksum_algorithm,
                   skip_identical_files, keep_source_dir_name,
                   parallel_copy, enable_notification,
                   status, current_phase, progress,
                   total_files, success_files, failed_files, skipped_files,
                   total_bytes, copied_bytes, copy_duration_ms, avg_speed_mbps,
                   created_at, started_at, completed_at,
                   is_deleted, deleted_at,
                   is_archived, archived_at,
                   has_file_details, priority
            FROM tasks
            WHERE id = :id
        )");
        query.bindValue(":id", taskId);

        if (!query.exec()) {
            fallbackQueryOk = false;
            qWarning() << "TaskRepository: Failed to query shard" << database.connectionName()
                       << ":" << query.lastError().text();
            continue;
        }

        if (query.next()) {
            if (ok) *ok = true;
            record = recordFromQuery(query);
            
            
            if (QThread::currentThread() == QCoreApplication::instance()->thread()) {
                QMutexLocker locker(&m_cacheMutex);
                m_taskShardCache.insert(taskId, database.connectionName());
                m_taskShardPathCache.insert(taskId, database.databaseName());
            }
            return record;
        }
    }

    if (ok) *ok = fallbackQueryOk && !databases.isEmpty();
    return record;
}

QList<TaskRecord> TaskRepository::getTasksByIds(const QStringList& taskIds, bool* ok)
{
    QList<TaskRecord> results;
    if (ok) *ok = true;
    if (taskIds.isEmpty()) return results;

    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();
    
    if (databases.isEmpty() && QThread::currentThread() == QCoreApplication::instance()->thread()) {
        databases = ShardManager::instance().getAllDatabases();
    }
    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            if (ok) *ok = false;
            return results;
        }
        databases.append(db.getDatabase());
    }

    QSet<QString> found;

    
    constexpr int BATCH_SIZE = 500;
    for (int offset = 0; offset < taskIds.size(); offset += BATCH_SIZE) {
        QStringList batch = taskIds.mid(offset, BATCH_SIZE);
        
        QStringList placeholders;
        placeholders.reserve(batch.size());
        for (int i = 0; i < batch.size(); ++i)
            placeholders << "?";
        const QString inClause = placeholders.join(",");

        for (QSqlDatabase database : databases) {
            if (!database.isValid() || !database.isOpen()) {
                if (ok) *ok = false;
                continue;
            }

            QSqlQuery query(database);
            if (!query.prepare(QString(R"(
                SELECT id, name, source_path, destination_paths,
                       enable_copy_phase, checksum_algorithm,
                       skip_identical_files, keep_source_dir_name,
                       parallel_copy, enable_notification,
                       status, current_phase, progress,
                       total_files, success_files, failed_files, skipped_files,
                       total_bytes, copied_bytes, copy_duration_ms, avg_speed_mbps,
                       created_at, started_at, completed_at,
                       is_deleted, deleted_at,
                       is_archived, archived_at,
                       has_file_details, priority
                FROM tasks
                WHERE id IN (%1)
            )").arg(inClause))) {
                qWarning() << "TaskRepository: Failed to prepare task query:" << query.lastError().text();
                if (ok) *ok = false;
                continue;
            }
            for (const QString& id : batch)
                query.addBindValue(id);

            if (!query.exec()) {
                qWarning() << "TaskRepository: Failed to query tasks by IDs:" << query.lastError().text();
                if (ok) *ok = false;
                continue;
            }

            while (query.next()) {
                TaskRecord record = recordFromQuery(query);
                if (!found.contains(record.id)) {
                    found.insert(record.id);
                    results.append(record);
                }
            }

            if (found.size() >= taskIds.size()) break;
        }
        
        if (found.size() >= taskIds.size()) break;
    }

    return results;
}

int TaskRepository::countCompletedTasks(const QStringList& taskIds, bool archived)
{
    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();
    
    if (databases.isEmpty() && QThread::currentThread() == QCoreApplication::instance()->thread()) {
        databases = ShardManager::instance().getAllDatabases();
    }
    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) return 0;
        databases.append(db.getDatabase());
    }

    QSet<QString> uniqueIds;

    
    
    
    
    
    if (taskIds.isEmpty()) {
        QString sql = archived
            ? "SELECT id FROM tasks WHERE is_deleted = 0 AND is_archived = 1"
            : "SELECT id FROM tasks WHERE is_deleted = 0 AND is_archived = 0 AND status = ?";
        for (const QSqlDatabase& database : databases) {
            if (!database.isValid() || !database.isOpen()) continue;
            QSqlQuery query(database);
            query.prepare(sql);
            if (!archived) {
                query.addBindValue(static_cast<int>(Task::Status::Completed));
            }
            if (query.exec()) {
                while (query.next()) {
                    uniqueIds.insert(query.value(0).toString());
                }
            } else {
                qWarning() << "TaskRepository: Failed to execute count query on shard"
                           << database.connectionName() << ":" << query.lastError().text();
            }
        }
    } else {
        constexpr int BATCH_SIZE = 500;
        for (int batchStart = 0; batchStart < taskIds.size(); batchStart += BATCH_SIZE) {
            QStringList batch = taskIds.mid(batchStart, BATCH_SIZE);
            QStringList placeholders;
            for (int i = 0; i < batch.size(); ++i) {
                placeholders << "?";
            }
            QString sql = archived
                ? QString("SELECT id FROM tasks WHERE id IN (%1) AND is_deleted = 0 AND is_archived = 1").arg(placeholders.join(","))
                : QString("SELECT id FROM tasks WHERE id IN (%1) AND is_deleted = 0 AND is_archived = 0 AND status = ?").arg(placeholders.join(","));
            for (const QSqlDatabase& database : databases) {
                if (!database.isValid() || !database.isOpen()) continue;
                QSqlQuery query(database);
                query.prepare(sql);
                for (const QString& id : batch) {
                    query.addBindValue(id);
                }
                if (!archived) {
                    query.addBindValue(static_cast<int>(Task::Status::Completed));
                }
                if (query.exec()) {
                    while (query.next()) {
                        uniqueIds.insert(query.value(0).toString());
                    }
                } else {
                    qWarning() << "TaskRepository: Failed to execute count query on shard"
                               << database.connectionName() << ":" << query.lastError().text();
                }
            }
        }
    }

    return uniqueIds.size();
}



static QDateTime parseIsoDateTimeCached(const QString& str)
{
    if (str.isEmpty()) return QDateTime();
    
    static thread_local QHash<QString, QDateTime> s_cache;
    static thread_local QStringList s_keys; 

    auto it = s_cache.constFind(str);
    if (it != s_cache.constEnd()) return it.value();

    QDateTime dt = QDateTime::fromString(str, Qt::ISODateWithMs);
    
    while (s_keys.size() >= 16) {
        s_cache.remove(s_keys.takeFirst());
    }
    s_cache.insert(str, dt);
    s_keys.append(str);
    return dt;
}

TaskRecord TaskRepository::recordFromQuery(const QSqlQuery& query)
{
    TaskRecord record;
    
    
    
    
    
    
    
    
    
    
    
    
    record.id = query.value(0).toString();
    record.name = query.value(1).toString();
    record.sourcePath = query.value(2).toString();
    record.destinationPaths = deserializeStringList(query.value(3).toString());
    
    record.enableCopyPhase = query.value(4).toInt() != 0;
    record.checksumAlgorithm = safeChecksumAlgorithm(query.value(5).toInt());
    record.skipIdenticalFiles = query.value(6).toInt() != 0;
    record.keepSourceDirName = query.value(7).toInt() != 0;
    record.parallelCopy = query.value(8).toInt() != 0;
    record.enableNotification = query.value(9).toInt() != 0;
    
    
    
    
    
    
    
    
    
    
    
    
    int rawStatus = query.value(10).toInt();
    switch (rawStatus) {
    case 0: 
        record.status = Task::Status::Pending;
        break;
    case 1: 
        record.status = Task::Status::Pending;
        break;
    case 2: 
        record.status = Task::Status::Running;
        break;
    case 3: 
        record.status = Task::Status::Paused;
        break;
    case 4: 
        record.status = Task::Status::Completed;
        break;
    case 5: 
        record.status = Task::Status::Failed;
        break;
    case 6: 
        record.status = Task::Status::Pending;
        break;
    default: 
        record.status = Task::Status::Pending;
        break;
    }
    record.currentPhase = Task::safePhase(query.value(11).toInt());
    record.progress = query.value(12).toDouble();
    
    record.totalFiles = query.value(13).toInt();
    record.successFiles = query.value(14).toInt();
    record.failedFiles = query.value(15).toInt();
    record.skippedFiles = query.value(16).toInt();
    record.totalBytes = query.value(17).toLongLong();
    record.copiedBytes = query.value(18).toLongLong();
    record.copyDurationMs = query.value(19).toLongLong();
    record.avgSpeedMBps = query.value(20).toDouble();
    
    QString createdAtStr = query.value(21).toString();
    if (!createdAtStr.isEmpty()) {
        record.createdAt = parseIsoDateTimeCached(createdAtStr);
    }
    
    QString startedAtStr = query.value(22).toString();
    if (!startedAtStr.isEmpty()) {
        record.startedAt = parseIsoDateTimeCached(startedAtStr);
    }
    
    QString completedAtStr = query.value(23).toString();
    if (!completedAtStr.isEmpty()) {
        record.completedAt = parseIsoDateTimeCached(completedAtStr);
    }
    
    record.isDeleted = query.value(24).toInt() != 0;
    
    QString deletedAtStr = query.value(25).toString();
    if (!deletedAtStr.isEmpty()) {
        record.deletedAt = parseIsoDateTimeCached(deletedAtStr);
    }
    
    record.isArchived = query.value(26).toInt() != 0;
    
    QString archivedAtStr = query.value(27).toString();
    if (!archivedAtStr.isEmpty()) {
        record.archivedAt = parseIsoDateTimeCached(archivedAtStr);
    }
    
    record.hasFileDetails = query.value(28).toInt() != 0;

    record.priority = query.value(29).toInt();
    
    return record;
}

QString TaskRepository::serializeStringList(const QStringList& list) const
{
    QJsonArray jsonArray;
    for (const QString& str : list) {
        jsonArray.append(str);
    }
    QJsonDocument doc(jsonArray);
    return QString::fromUtf8(doc.toJson(QJsonDocument::Compact));
}

QStringList TaskRepository::deserializeStringList(const QString& json) const
{
    QStringList result;
    
    if (json.isEmpty()) {
        return result;
    }
    
    QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
    if (doc.isArray()) {
        QJsonArray jsonArray = doc.array();
        for (const QJsonValue& value : jsonArray) {
            if (value.isString()) {
                result.append(value.toString());
            }
        }
    }
    
    
    if (result.isEmpty() && !json.isEmpty()) {
        result = json.split('|', Qt::SkipEmptyParts);
    }
    
    return result;
}



bool TaskRepository::updateTaskStatus(const QString& taskId, Task::Status status,
                                      const QDateTime& startedAt, bool allowFailedRestart)
{
    
    
    
    if (status == Task::Status::Waiting || status == Task::Status::Scanning) {
        return true;
    }

    
    if (taskId.isEmpty()) {
        QString error = tr("Invalid task ID: empty string");
        qWarning() << "TaskRepository:" << error;
        emit errorOccurred(error);
        return false;
    }

    
    auto& sm = ShardManager::instance();
    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();
    QString tempConnName;
    
    
    struct TempConnCleanup {
        QList<QSqlDatabase>& dbs;
        QString& connName;
        ~TempConnCleanup() {
            dbs.clear();  
            if (!connName.isEmpty()) {
                ShardManager::instance().releaseTemporaryConnection(connName);
            }
        }
    } tempConnCleanup{databases, tempConnName};

    if (databases.isEmpty()) {
        if (QThread::currentThread() != QCoreApplication::instance()->thread()) {
            QString activeDbPath = sm.getActiveDatabasePath();
            if (activeDbPath.isEmpty()) {
                qWarning() << "TaskRepository: No active database path available for status update";
                return false;
            }
            {
                QSqlDatabase tempDb = sm.createTemporaryConnection(activeDbPath, "status_update");
                if (!tempDb.isValid() || !tempDb.isOpen()) {
                    qWarning() << "TaskRepository: Failed to create temp connection for status update";
                    return false;
                }
                tempConnName = tempDb.connectionName();
                databases.append(tempDb);
            } 
        } else {
            auto& db = DatabaseManager::instance();
            if (!db.isConnected()) {
                QString error = tr("Database not connected");
                qWarning() << "TaskRepository:" << error;
                emit errorOccurred(error);
                return false;
            }
            databases.append(db.getDatabase());
        }
    }

    QDateTime now = QDateTime::currentDateTime();
    QString nowStr = now.toString(Qt::ISODateWithMs);
    
    
    
    
    const QString startedAtStr =
        startedAt.isValid() ? startedAt.toString(Qt::ISODateWithMs) : nowStr;

    
    
    

    
    QSqlDatabase targetDb = findDatabaseForTask(taskId);
    
    if (!targetDb.isValid() || !targetDb.isOpen()) {
        
        QList<QSqlDatabase> containingDbs;
        for (const QSqlDatabase& database : databases) {
            if (!database.isValid() || !database.isOpen()) continue;
            QSqlQuery probe(database);
            probe.prepare("SELECT 1 FROM tasks WHERE id = :id LIMIT 1");
            probe.bindValue(":id", taskId);
            if (probe.exec() && probe.next()) {
                containingDbs.append(database);
            }
        }

        if (containingDbs.isEmpty()) {
            QString error = tr("Task not found in any shard: %1").arg(taskId);
            qWarning() << "TaskRepository:" << error;
            emit errorOccurred(error);
            return false;
        }

        if (containingDbs.size() > 1) {
            
            qWarning() << "TaskRepository: Data integrity error - task" << taskId
                       << "found in" << containingDbs.size() << "shards, refusing partial update";
            emit errorOccurred(tr("Data integrity error: task %1 exists in multiple shards").arg(taskId));
            return false;
        }

        
        QSqlDatabase database = containingDbs.first();
        TransactionGuard guard(database);
        if (!guard.isActive()) {
            QString error = tr("Failed to begin transaction");
            qWarning() << "TaskRepository:" << error;
            emit errorOccurred(error);
            return false;
        }

        QSqlQuery query(database);
        QString sql;

        if (status == Task::Status::Running) {
            
            
            
            
            
            
            sql = R"(
                UPDATE tasks
                SET status = :status,
                    started_at = CASE WHEN status = :pausedStatus THEN started_at
                                      ELSE :started_at END
                WHERE id = :id
                  AND (status NOT IN (:completedStatus, :failedStatus)
                       OR (:allowFailedRestart = 1 AND status = :failedStatus))
            )";
            query.prepare(sql);
            query.bindValue(":status", static_cast<int>(status));
            query.bindValue(":pausedStatus", static_cast<int>(Task::Status::Paused));
            query.bindValue(":completedStatus", static_cast<int>(Task::Status::Completed));
            query.bindValue(":failedStatus", static_cast<int>(Task::Status::Failed));
            query.bindValue(":allowFailedRestart", allowFailedRestart ? 1 : 0);
            query.bindValue(":started_at", startedAtStr);
            query.bindValue(":id", taskId);
        } else if (status == Task::Status::Completed ||
                   status == Task::Status::Failed) {
            
            
            
            
            sql = R"(
                UPDATE tasks
                SET status = :status
                WHERE id = :id
            )";
            query.prepare(sql);
            query.bindValue(":status", static_cast<int>(status));
            query.bindValue(":id", taskId);
        } else {
            sql = R"(
                UPDATE tasks 
                SET status = :status
                WHERE id = :id
                  AND (status NOT IN (:completedStatus, :failedStatus)
                       OR (:allowFailedRestart = 1 AND status = :failedStatus))
            )";
            query.prepare(sql);
            query.bindValue(":status", static_cast<int>(status));
            query.bindValue(":completedStatus", static_cast<int>(Task::Status::Completed));
            query.bindValue(":failedStatus", static_cast<int>(Task::Status::Failed));
            query.bindValue(":allowFailedRestart", allowFailedRestart ? 1 : 0);
            query.bindValue(":id", taskId);
        }

        if (!query.exec() || query.numRowsAffected() == 0) {
            
            QString error = tr("Failed to update task status: %1").arg(query.lastError().text());
            qWarning() << "TaskRepository:" << error;
            emit errorOccurred(error);
            return false;
        }

        if (!guard.commit()) {
            QString error = tr("Failed to commit transaction");
            qWarning() << "TaskRepository:" << error;
            emit errorOccurred(error);
            return false;
        }
        qDebug() << "TaskRepository: Task status updated:" << taskId << "-> status:" << static_cast<int>(status);
        return true;
    }

    
    TransactionGuard guard(targetDb);
    if (!guard.isActive()) {
        QString error = tr("Failed to begin transaction");
        qWarning() << "TaskRepository:" << error;
        emit errorOccurred(error);
        return false;
    }

    QSqlQuery query(targetDb);
    QString sql;

    if (status == Task::Status::Running) {
        
        
        sql = R"(
            UPDATE tasks
            SET status = :status,
                started_at = CASE WHEN status = :pausedStatus THEN started_at
                                  ELSE :started_at END
            WHERE id = :id
              AND (status NOT IN (:completedStatus, :failedStatus)
                   OR (:allowFailedRestart = 1 AND status = :failedStatus))
        )";
        query.prepare(sql);
        query.bindValue(":status", static_cast<int>(status));
        query.bindValue(":pausedStatus", static_cast<int>(Task::Status::Paused));
        query.bindValue(":completedStatus", static_cast<int>(Task::Status::Completed));
        query.bindValue(":failedStatus", static_cast<int>(Task::Status::Failed));
        query.bindValue(":allowFailedRestart", allowFailedRestart ? 1 : 0);
        query.bindValue(":started_at", startedAtStr);
        query.bindValue(":id", taskId);
    } else if (status == Task::Status::Completed ||
               status == Task::Status::Failed) {
        
        sql = R"(
            UPDATE tasks
            SET status = :status
            WHERE id = :id
        )";
        query.prepare(sql);
        query.bindValue(":status", static_cast<int>(status));
        query.bindValue(":id", taskId);
    } else {
        sql = R"(
            UPDATE tasks 
            SET status = :status
            WHERE id = :id
              AND (status NOT IN (:completedStatus, :failedStatus)
                   OR (:allowFailedRestart = 1 AND status = :failedStatus))
        )";
        query.prepare(sql);
        query.bindValue(":status", static_cast<int>(status));
        query.bindValue(":completedStatus", static_cast<int>(Task::Status::Completed));
        query.bindValue(":failedStatus", static_cast<int>(Task::Status::Failed));
        query.bindValue(":allowFailedRestart", allowFailedRestart ? 1 : 0);
        query.bindValue(":id", taskId);
    }

    if (!query.exec() || query.numRowsAffected() == 0) {
        
        QString error = tr("Failed to update task status: %1").arg(query.lastError().text());
        qWarning() << "TaskRepository:" << error;
        emit errorOccurred(error);
        return false;
    }

    if (!guard.commit()) {
        QString error = tr("Failed to commit transaction");
        qWarning() << "TaskRepository:" << error;
        emit errorOccurred(error);
        return false;
    }
    qDebug() << "TaskRepository: Task status updated:" << taskId << "-> status:" << static_cast<int>(status);
    return true;
}

bool TaskRepository::updateTaskNotification(const QString& taskId, bool enableNotification)
{
    if (taskId.isEmpty()) {
        qWarning() << "TaskRepository: Invalid task ID for notification update";
        return false;
    }

    QSqlDatabase targetDb = findDatabaseForTask(taskId);

    if (!targetDb.isValid() || !targetDb.isOpen()) {
        QList<QSqlDatabase> databases = getDatabasesForCurrentThread();
        if (databases.isEmpty()) {
            auto& db = DatabaseManager::instance();
            if (!db.isConnected()) {
                qWarning() << "TaskRepository: Database not connected for notification update";
                return false;
            }
            databases.append(db.getDatabase());
        }

        for (const QSqlDatabase& database : databases) {
            if (!database.isValid() || !database.isOpen()) continue;
            QSqlQuery probe(database);
            probe.prepare("SELECT 1 FROM tasks WHERE id = :id LIMIT 1");
            probe.bindValue(":id", taskId);
            if (probe.exec() && probe.next()) {
                targetDb = database;
                break;
            }
        }
    }

    if (!targetDb.isValid() || !targetDb.isOpen()) {
        qWarning() << "TaskRepository: Task not found for notification update:" << taskId;
        return false;
    }

    QSqlQuery query(targetDb);
    query.prepare("UPDATE tasks SET enable_notification = :val WHERE id = :id");
    query.bindValue(":val", enableNotification ? 1 : 0);
    query.bindValue(":id", taskId);

    if (!query.exec()) {
        qWarning() << "TaskRepository: Failed to update notification for task" << taskId << ":" << query.lastError().text();
        return false;
    }

    qDebug() << "TaskRepository: Updated notification for task" << taskId << "to" << enableNotification;
    return true;
}

bool TaskRepository::updateTaskName(const QString& taskId, const QString& name)
{
    if (taskId.isEmpty() || name.isEmpty()) {
        qWarning() << "TaskRepository: Invalid parameters for task name update";
        return false;
    }

    QSqlDatabase targetDb = findDatabaseForTask(taskId);

    if (!targetDb.isValid() || !targetDb.isOpen()) {
        QList<QSqlDatabase> databases = getDatabasesForCurrentThread();
        if (databases.isEmpty()) {
            auto& db = DatabaseManager::instance();
            if (!db.isConnected()) {
                qWarning() << "TaskRepository: Database not connected for task name update";
                return false;
            }
            databases.append(db.getDatabase());
        }

        for (const QSqlDatabase& database : databases) {
            if (!database.isValid() || !database.isOpen()) continue;
            QSqlQuery probe(database);
            probe.prepare("SELECT 1 FROM tasks WHERE id = :id LIMIT 1");
            probe.bindValue(":id", taskId);
            if (probe.exec() && probe.next()) {
                targetDb = database;
                break;
            }
        }
    }

    if (!targetDb.isValid() || !targetDb.isOpen()) {
        qWarning() << "TaskRepository: Task not found for name update:" << taskId;
        return false;
    }

    QSqlQuery query(targetDb);
    query.prepare("UPDATE tasks SET name = :name WHERE id = :id");
    query.bindValue(":name", name);
    query.bindValue(":id", taskId);

    if (!query.exec()) {
        qWarning() << "TaskRepository: Failed to update task name for" << taskId << ":" << query.lastError().text();
        return false;
    }

    qDebug() << "TaskRepository: Updated name for task" << taskId << "to" << name;
    return true;
}

bool TaskRepository::updateTaskPriority(const QString& taskId, int priority)
{
    if (taskId.isEmpty()) {
        qWarning() << "TaskRepository: Invalid task ID for priority update";
        return false;
    }

    QSqlDatabase targetDb = findDatabaseForTask(taskId);

    if (!targetDb.isValid() || !targetDb.isOpen()) {
        QList<QSqlDatabase> databases = getDatabasesForCurrentThread();
        if (databases.isEmpty()) {
            auto& db = DatabaseManager::instance();
            if (!db.isConnected()) {
                qWarning() << "TaskRepository: Database not connected for task priority update";
                return false;
            }
            databases.append(db.getDatabase());
        }

        for (const QSqlDatabase& database : databases) {
            if (!database.isValid() || !database.isOpen()) continue;
            QSqlQuery probe(database);
            probe.prepare("SELECT 1 FROM tasks WHERE id = :id LIMIT 1");
            probe.bindValue(":id", taskId);
            if (probe.exec() && probe.next()) {
                targetDb = database;
                break;
            }
        }
    }

    if (!targetDb.isValid() || !targetDb.isOpen()) {
        qWarning() << "TaskRepository: Task not found for priority update:" << taskId;
        return false;
    }

    QSqlQuery query(targetDb);
    query.prepare("UPDATE tasks SET priority = :priority WHERE id = :id");
    query.bindValue(":priority", priority);
    query.bindValue(":id", taskId);

    if (!query.exec()) {
        qWarning() << "TaskRepository: Failed to update task priority for" << taskId << ":" << query.lastError().text();
        return false;
    }

    qDebug() << "TaskRepository: Updated priority for task" << taskId << "to" << priority;
    return true;
}

bool TaskRepository::saveTaskResult(const QString& taskId, const TaskResult& result, bool hasFileDetails, qint64 copyDurationMs)
{
    
    if (taskId.isEmpty()) {
        QString error = tr("Invalid task ID: empty string");
        qWarning() << "TaskRepository:" << error;
        emit errorOccurred(error);
        return false;
    }

    
    QSqlDatabase targetDb = findDatabaseForTask(taskId);
    
    if (targetDb.isValid() && targetDb.isOpen()) {
        TransactionGuard guard(targetDb);
        if (!guard.isActive()) {
            QString error = tr("Failed to begin transaction");
            qWarning() << "TaskRepository:" << error;
            emit errorOccurred(error);
            return false;
        }

        QSqlQuery query(targetDb);
        query.prepare(R"(
            UPDATE tasks 
            SET total_files = :total_files,
                success_files = :success_files,
                failed_files = :failed_files,
                skipped_files = :skipped_files,
                total_bytes = :total_bytes,
                copied_bytes = :copied_bytes,
                copy_duration_ms = :copy_duration_ms,
                avg_speed_mbps = :avg_speed_mbps,
                started_at = :started_at,
                completed_at = :completed_at,
                has_file_details = :has_file_details
            WHERE id = :id
        )");

        query.bindValue(":total_files", result.totalFiles);
        query.bindValue(":success_files", result.successFiles);
        query.bindValue(":failed_files", result.failedFiles);
        query.bindValue(":skipped_files", result.skippedFiles);
        query.bindValue(":total_bytes", result.totalBytes);
        query.bindValue(":copied_bytes", result.copiedBytes);
        query.bindValue(":copy_duration_ms", copyDurationMs);
        query.bindValue(":avg_speed_mbps", result.avgSpeedMBps);
        query.bindValue(":started_at", result.startTime.isValid() ? result.startTime.toString(Qt::ISODateWithMs) : QVariant());
        query.bindValue(":completed_at", result.endTime.isValid() ? result.endTime.toString(Qt::ISODateWithMs) : QVariant());
        query.bindValue(":has_file_details", hasFileDetails ? 1 : 0);
        query.bindValue(":id", taskId);

        if (query.exec() && query.numRowsAffected() > 0) {
            if (!guard.commit()) {
                QString error = tr("Failed to commit transaction");
                qWarning() << "TaskRepository:" << error;
                emit errorOccurred(error);
                return false;
            }
            qDebug() << "TaskRepository: Task result saved:" << taskId 
                     << "totalFiles:" << result.totalFiles 
                     << "successFiles:" << result.successFiles;
            return true;
        }
        
    }

    
    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();
    
    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            QString error = tr("Database not connected");
            qWarning() << "TaskRepository:" << error;
            emit errorOccurred(error);
            return false;
        }
        databases.append(db.getDatabase());
    }

    for (QSqlDatabase database : databases) {
        if (!database.isValid() || !database.isOpen()) continue;

        TransactionGuard guard(database);
        if (!guard.isActive()) continue;

        QSqlQuery query(database);
        
        query.prepare(R"(
            UPDATE tasks 
            SET total_files = :total_files,
                success_files = :success_files,
                failed_files = :failed_files,
                skipped_files = :skipped_files,
                total_bytes = :total_bytes,
                copied_bytes = :copied_bytes,
                copy_duration_ms = :copy_duration_ms,
                avg_speed_mbps = :avg_speed_mbps,
                started_at = :started_at,
                completed_at = :completed_at,
                has_file_details = :has_file_details
            WHERE id = :id
        )");

        query.bindValue(":total_files", result.totalFiles);
        query.bindValue(":success_files", result.successFiles);
        query.bindValue(":failed_files", result.failedFiles);
        query.bindValue(":skipped_files", result.skippedFiles);
        query.bindValue(":total_bytes", result.totalBytes);
        query.bindValue(":copied_bytes", result.copiedBytes);
        query.bindValue(":copy_duration_ms", copyDurationMs);
        query.bindValue(":avg_speed_mbps", result.avgSpeedMBps);
        query.bindValue(":started_at", result.startTime.isValid() ? result.startTime.toString(Qt::ISODateWithMs) : QVariant());
        query.bindValue(":completed_at", result.endTime.isValid() ? result.endTime.toString(Qt::ISODateWithMs) : QVariant());
        query.bindValue(":has_file_details", hasFileDetails ? 1 : 0);
        query.bindValue(":id", taskId);

        if (!query.exec()) {
            
            continue;
        }

        if (query.numRowsAffected() > 0) {
            if (!guard.commit()) {
                QString error = tr("Failed to commit transaction");
                qWarning() << "TaskRepository:" << error;
                emit errorOccurred(error);
                return false;
            }
            
            if (QThread::currentThread() == QCoreApplication::instance()->thread()) {
                QMutexLocker locker(&m_cacheMutex);
                m_taskShardCache.insert(taskId, database.connectionName());
                m_taskShardPathCache.insert(taskId, database.databaseName());
            }
            qDebug() << "TaskRepository: Task result saved:" << taskId 
                     << "totalFiles:" << result.totalFiles 
                     << "successFiles:" << result.successFiles;
            return true;
        }
        
    }

    QString error = tr("Task not found in any shard: %1").arg(taskId);
    qWarning() << "TaskRepository:" << error;
    emit errorOccurred(error);
    return false;
}

bool TaskRepository::softDeleteTask(const QString& taskId)
{
    
    if (taskId.isEmpty()) {
        QString error = tr("Invalid task ID: empty string");
        qWarning() << "TaskRepository:" << error;
        emit errorOccurred(error);
        return false;
    }

    QDateTime now = QDateTime::currentDateTime();
    QString nowStr = now.toString(Qt::ISODateWithMs);

    
    
    bool updatedAnywhere = false;

    
    const auto softDeleteOn = [&](QSqlDatabase& database) -> bool {
        if (!database.isValid() || !database.isOpen()) return false;

        TransactionGuard guard(database);
        if (!guard.isActive()) return false;

        QSqlQuery query(database);
        query.prepare(R"(
            UPDATE tasks
            SET is_deleted = 1, deleted_at = :deleted_at
            WHERE id = :id
        )");
        query.bindValue(":deleted_at", nowStr);
        query.bindValue(":id", taskId);

        if (!query.exec() || query.numRowsAffected() == 0) {
            return false;
        }

        if (!guard.commit()) {
            QString error = tr("Failed to commit transaction");
            qWarning() << "TaskRepository:" << error;
            emit errorOccurred(error);
            return false;
        }

        if (QThread::currentThread() == QCoreApplication::instance()->thread()) {
            QMutexLocker locker(&m_cacheMutex);
            m_taskShardCache.insert(taskId, database.connectionName());
            m_taskShardPathCache.insert(taskId, database.databaseName());
        }
        return true;
    };

    
    QSqlDatabase targetDb = findDatabaseForTask(taskId);
    updatedAnywhere = softDeleteOn(targetDb) || updatedAnywhere;

    
    
    
    auto& sm = ShardManager::instance();
    QList<QSqlDatabase> databases;
    if (QThread::currentThread() == QCoreApplication::instance()->thread()) {
        databases = sm.getAllDatabases();
    }

    if (databases.isEmpty()) {
        QList<QSqlDatabase> threadDbs = getDatabasesForCurrentThread();
        if (threadDbs.isEmpty()) {
            auto& db = DatabaseManager::instance();
            if (!db.isConnected()) {
                QString error = tr("Database not connected");
                qWarning() << "TaskRepository:" << error;
                emit errorOccurred(error);
                return false;
            }
            databases.append(db.getDatabase());
        } else {
            databases = threadDbs;
        }
    }

    for (QSqlDatabase database : databases) {
        updatedAnywhere = softDeleteOn(database) || updatedAnywhere;
    }

    if (updatedAnywhere) {
        qDebug() << "TaskRepository: Task soft deleted:" << taskId << "at" << nowStr;
        emit taskDeleted(taskId);
        return true;
    }

    QString error = tr("Task not found in any shard: %1").arg(taskId);
    qWarning() << "TaskRepository:" << error;
    emit errorOccurred(error);
    return false;
}

bool TaskRepository::hardDeleteTask(const QString& taskId)
{
    
    if (taskId.isEmpty()) {
        QString error = tr("Invalid task ID: empty string");
        qWarning() << "TaskRepository:" << error;
        emit errorOccurred(error);
        return false;
    }

    
    auto deleteFromDatabase = [&](QSqlDatabase& db) -> bool {
        if (!db.isValid() || !db.isOpen()) return false;

        QSqlQuery probe(db);
        probe.prepare("SELECT 1 FROM tasks WHERE id = :id LIMIT 1");
        probe.bindValue(":id", taskId);
        if (!probe.exec() || !probe.next()) return false;

        TransactionGuard guard(db, 3, 200);
        if (!guard.isActive()) {
            qWarning() << "TaskRepository: Failed to begin transaction for hardDeleteTask:" << taskId;
            return false;
        }

        {
            QSqlQuery delFiles(db);
            delFiles.prepare("DELETE FROM file_records WHERE task_id = :id");
            delFiles.bindValue(":id", taskId);
            if (!delFiles.exec()) {
                qWarning() << "TaskRepository: Failed to delete file_records for task:" << taskId
                           << delFiles.lastError().text();
                return false;
            }
        }

        {
            QSqlQuery delSub(db);
            delSub.prepare("DELETE FROM subtask_time_records WHERE task_id = :id");
            delSub.bindValue(":id", taskId);
            if (!delSub.exec()) {
                qWarning() << "TaskRepository: Failed to delete subtask_time_records for task:" << taskId
                           << delSub.lastError().text();
                return false;
            }
        }

        QSqlQuery delTask(db);
        delTask.prepare("DELETE FROM tasks WHERE id = :id");
        delTask.bindValue(":id", taskId);
        if (!delTask.exec() || delTask.numRowsAffected() == 0) {
            return false;
        }

        if (!guard.commit()) {
            qWarning() << "TaskRepository: Failed to commit hardDeleteTask:" << taskId
                       << db.lastError().text();
            return false;
        }

        {
            QMutexLocker locker(&m_cacheMutex);
            
            
            
            m_taskShardCache.remove(taskId);
            m_taskShardPathCache.remove(taskId);
        }
        qDebug() << "TaskRepository: Task permanently deleted:" << taskId;
        emit taskDeleted(taskId);
        return true;
    };

    
    
    bool deletedAnywhere = false;

    
    QSqlDatabase targetDb = findDatabaseForTask(taskId);
    deletedAnywhere = deleteFromDatabase(targetDb) || deletedAnywhere;

    
    
    auto& sm = ShardManager::instance();
    QList<QSqlDatabase> databases;
    if (QThread::currentThread() == QCoreApplication::instance()->thread()) {
        databases = sm.getAllDatabases();
    }

    if (databases.isEmpty()) {
        QList<QSqlDatabase> threadDbs = getDatabasesForCurrentThread();
        if (threadDbs.isEmpty()) {
            auto& db = DatabaseManager::instance();
            if (!db.isConnected()) {
                QString error = tr("Database not connected");
                qWarning() << "TaskRepository:" << error;
                emit errorOccurred(error);
                return false;
            }
            QSqlDatabase baseDb = db.getDatabase();
            deletedAnywhere = deleteFromDatabase(baseDb) || deletedAnywhere;
        } else {
            for (QSqlDatabase database : threadDbs) {
                deletedAnywhere = deleteFromDatabase(database) || deletedAnywhere;
            }
        }
    } else {
        for (QSqlDatabase database : databases) {
            deletedAnywhere = deleteFromDatabase(database) || deletedAnywhere;
        }
    }

    if (deletedAnywhere) {
        return true;
    }

    QString error = tr("Task not found in any shard: %1").arg(taskId);
    qWarning() << "TaskRepository:" << error;
    emit errorOccurred(error);
    return false;
}

bool TaskRepository::hardDeleteTaskOnConnection(QSqlDatabase& db, const QString& taskId)
{
    if (!db.isValid() || !db.isOpen()) {
        return false;
    }

    
    {
        QSqlQuery probe(db);
        probe.prepare("SELECT 1 FROM tasks WHERE id = ? LIMIT 1");
        probe.addBindValue(taskId);
        if (!probe.exec() || !probe.next()) {
            return false;
        }
    }

    
    TransactionGuard guard(db);
    if (!guard.isActive()) {
        qWarning() << "TaskRepository: hardDeleteTaskOnConnection - failed to begin transaction for" << taskId;
        return false;
    }

    QSqlQuery q(db);

    q.prepare("DELETE FROM file_records WHERE task_id = ?");
    q.addBindValue(taskId);
    if (!q.exec()) {
        qWarning() << "TaskRepository: hardDeleteTaskOnConnection - failed to delete file_records:" << q.lastError().text();
        return false;
    }

    q.prepare("DELETE FROM subtask_time_records WHERE task_id = ?");
    q.addBindValue(taskId);
    if (!q.exec()) {
        qWarning() << "TaskRepository: hardDeleteTaskOnConnection - failed to delete subtask_time_records:" << q.lastError().text();
        return false;
    }

    q.prepare("DELETE FROM tasks WHERE id = ?");
    q.addBindValue(taskId);
    if (!q.exec() || q.numRowsAffected() == 0) {
        qWarning() << "TaskRepository: hardDeleteTaskOnConnection - failed to delete task:" << q.lastError().text();
        return false;
    }

    return guard.commit();
}

int TaskRepository::hardDeleteTasks(const QStringList& taskIds)
{
    if (taskIds.isEmpty()) return 0;

    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();
    
    if (databases.isEmpty() && QThread::currentThread() == QCoreApplication::instance()->thread()) {
        databases = ShardManager::instance().getAllDatabases();
    }
    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            qWarning() << "TaskRepository: hardDeleteTasks - no database connections available";
            return 0;
        }
        databases.append(db.getDatabase());
    }

    
    
    
    
    
    
    QSet<QString> shardsWithTargets;
    {
        const QStringList idList(taskIds.begin(), taskIds.end());
        for (const QSqlDatabase& database : databases) {
            if (!database.isValid() || !database.isOpen()) continue;
            bool foundAny = false;
            for (int s = 0; s < idList.size() && !foundAny; s += 500) {
                const QStringList batch = idList.mid(s, 500);
                QStringList ph;
                for (int i = 0; i < batch.size(); ++i) ph << QStringLiteral("?");
                QSqlQuery q(database);
                q.prepare(QStringLiteral("SELECT 1 FROM tasks WHERE id IN (%1) LIMIT 1").arg(ph.join(QStringLiteral(","))));
                for (const QString& id : batch) q.addBindValue(id);
                if (q.exec() && q.next()) foundAny = true;
            }
            if (foundAny) shardsWithTargets.insert(database.databaseName());
        }
    }

    for (QSqlDatabase& database : databases) {
        if (!shardsWithTargets.contains(database.databaseName())) continue;
        if (!database.isValid() || !database.isOpen()) {
            qWarning() << "TaskRepository: hardDeleteTasks aborted - shard connection invalid:"
                       << database.databaseName();
            return 0;
        }
        
        
        
        {
            QSqlQuery writeProbe(database);
            if (!writeProbe.exec("BEGIN IMMEDIATE")) {
                qWarning() << "TaskRepository: hardDeleteTasks aborted - shard not writable:"
                           << database.databaseName() << writeProbe.lastError().text();
                return 0;
            }
            if (!writeProbe.exec("ROLLBACK")) {
                qWarning() << "TaskRepository: hardDeleteTasks failed to end write probe:"
                           << database.databaseName() << writeProbe.lastError().text();
                database.rollback();
            }
        }
    }

    
    constexpr int BATCH_SIZE = 500;
    int totalDeleted = 0;
    QSet<QString> remainingIds(taskIds.begin(), taskIds.end());
    QSet<QString> encounteredIds;
    
    
    
    
    bool allShardsProbed = true;
    {
        QSet<QString> probedPaths;
        for (const QSqlDatabase& database : databases) {
            if (database.isValid() && database.isOpen()) {
                probedPaths.insert(ShardManager::normalizePath(database.databaseName()));
            }
        }
        for (const ShardManager::ShardInfo& shard : ShardManager::instance().getAllShardInfo()) {
            if (!probedPaths.contains(ShardManager::normalizePath(shard.filePath))) {
                allShardsProbed = false;
                break;
            }
        }
    }

    for (QSqlDatabase database : databases) {
        if (!database.isValid() || !database.isOpen()) {
            allShardsProbed = false;
            continue;
        }
        if (!shardsWithTargets.contains(database.databaseName())) continue;
        if (remainingIds.isEmpty()) break;

        QStringList remainingList(remainingIds.begin(), remainingIds.end());

        for (int batchStart = 0; batchStart < remainingList.size(); batchStart += BATCH_SIZE) {
            if (remainingIds.isEmpty()) break;
            int batchEnd = qMin(batchStart + BATCH_SIZE, remainingList.size());
            QStringList batchIds = remainingList.mid(batchStart, batchEnd - batchStart);

            
            batchIds.erase(
                std::remove_if(batchIds.begin(), batchIds.end(),
                    [&remainingIds](const QString& id) { return !remainingIds.contains(id); }),
                batchIds.end());
            if (batchIds.isEmpty()) continue;

            
            QStringList placeholders;
            placeholders.reserve(batchIds.size());
            for (int i = 0; i < batchIds.size(); ++i)
                placeholders << "?";
            const QString inClause = placeholders.join(",");

            
            QSqlQuery probe(database);
            probe.prepare(QString("SELECT id FROM tasks WHERE id IN (%1)").arg(inClause));
            for (const QString& id : batchIds)
                probe.addBindValue(id);
            if (!probe.exec()) {
                qWarning() << "TaskRepository: hardDeleteTasks probe failed on shard"
                           << database.databaseName() << ":" << probe.lastError().text();
                allShardsProbed = false;
                continue;
            }
            QSet<QString> presentIds;
            while (probe.next()) {
                const QString id = probe.value(0).toString();
                presentIds.insert(id);
                encounteredIds.insert(id);
            }
            if (presentIds.isEmpty())
                continue;

            bool txStarted = false;
            constexpr int MAX_TX_RETRIES = 3;
            constexpr int TX_RETRY_DELAY_MS = 500;
            for (int txRetry = 0; txRetry < MAX_TX_RETRIES; ++txRetry) {
                if (database.transaction()) {
                    txStarted = true;
                    break;
                }
                if (txRetry < MAX_TX_RETRIES - 1) {
                    qWarning() << "TaskRepository: hardDeleteTasks transaction retry" << (txRetry + 1)
                               << "on shard:" << database.databaseName();
                    QThread::msleep(TX_RETRY_DELAY_MS);
                }
            }
            if (!txStarted) {
                qWarning() << "TaskRepository: hardDeleteTasks failed to begin transaction after"
                           << MAX_TX_RETRIES << "retries on shard:" << database.databaseName()
                           << database.lastError().text();
                allShardsProbed = false;
                continue;
            }

            bool deleteOk = true;
            {
                QSqlQuery delFiles(database);
                delFiles.prepare(QString("DELETE FROM file_records WHERE task_id IN (%1)").arg(inClause));
                for (const QString& id : batchIds)
                    delFiles.addBindValue(id);
                if (!delFiles.exec()) {
                    qWarning() << "TaskRepository: hardDeleteTasks failed to delete file_records:"
                               << delFiles.lastError().text();
                    deleteOk = false;
                }
            }

            if (deleteOk) {
                QSqlQuery delSub(database);
                delSub.prepare(QString("DELETE FROM subtask_time_records WHERE task_id IN (%1)").arg(inClause));
                for (const QString& id : batchIds)
                    delSub.addBindValue(id);
                if (!delSub.exec()) {
                    qWarning() << "TaskRepository: hardDeleteTasks failed to delete subtask_time_records:"
                               << delSub.lastError().text();
                    deleteOk = false;
                }
            }

            if (deleteOk) {
                QSqlQuery delTask(database);
                delTask.prepare(QString("DELETE FROM tasks WHERE id IN (%1)").arg(inClause));
                for (const QString& id : batchIds)
                    delTask.addBindValue(id);
                if (!delTask.exec()) {
                    qWarning() << "TaskRepository: hardDeleteTasks failed to delete tasks:"
                               << delTask.lastError().text();
                    deleteOk = false;
                }
            }

            if (!deleteOk) {
                database.rollback();
                continue;
            }

            if (database.commit()) {
                
                
            } else {
                qWarning() << "TaskRepository: Failed to commit hardDeleteTasks batch:"
                           << database.lastError().text();
                database.rollback();
            }
        }
    }

    
    remainingIds.clear();
    const QStringList verifyIds = QSet<QString>(taskIds.begin(), taskIds.end()).values();
    for (QSqlDatabase database : databases) {
        if (!database.isValid() || !database.isOpen()) continue;
        for (int batchStart = 0; batchStart < verifyIds.size(); batchStart += BATCH_SIZE) {
            const QStringList batchIds = verifyIds.mid(batchStart, BATCH_SIZE);
            QStringList placeholders;
            placeholders.reserve(batchIds.size());
            for (int i = 0; i < batchIds.size(); ++i) placeholders << QStringLiteral("?");
            QSqlQuery verify(database);
            verify.prepare(QStringLiteral("SELECT id FROM tasks WHERE id IN (%1)").arg(placeholders.join(QStringLiteral(","))));
            for (const QString& id : batchIds) verify.addBindValue(id);
            if (!verify.exec()) {
                qWarning() << "TaskRepository: failed to verify hardDeleteTasks on"
                           << database.databaseName() << ":" << verify.lastError().text();
                for (const QString& id : batchIds) remainingIds.insert(id);
                continue;
            }
            while (verify.next()) remainingIds.insert(verify.value(0).toString());
        }
    }

    
    
    
    
    const QSet<QString> requestedIds(taskIds.begin(), taskIds.end());
    for (const QString& id : requestedIds) {
        if (!encounteredIds.contains(id)) {
            if (!allShardsProbed) remainingIds.insert(id);
            continue;
        }
        if (!remainingIds.contains(id)) ++totalDeleted;
    }

    if (!remainingIds.isEmpty()) {
        
        
        qWarning() << "TaskRepository: hardDeleteTasks - PARTIAL completion: failed to delete"
                   << remainingIds.size() << "of" << requestedIds.size() << "tasks across all shards";
        emit errorOccurred(tr("Only %1 of %2 tasks were permanently removed; "
                             "please retry to remove the remaining tasks")
                               .arg(totalDeleted).arg(requestedIds.size()));
    }

    
    {
        QMutexLocker locker(&m_cacheMutex);
        for (const QString& id : taskIds) {
            
            m_taskShardCache.remove(id);
            m_taskShardPathCache.remove(id);
        }
    }

    qDebug() << "TaskRepository: Permanently deleted" << totalDeleted << "tasks";
    return totalDeleted;
}

void TaskRepository::clearShardCacheForTasks(const QStringList& taskIds)
{
    
    
    QMutexLocker locker(&m_cacheMutex);
    for (const QString& id : taskIds) {
        m_taskShardCache.remove(id);
        m_taskShardPathCache.remove(id);
    }
}

QStringList TaskRepository::archiveTasks(const QStringList& taskIds)
{
    if (taskIds.isEmpty()) return QStringList();

    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();
    
    if (databases.isEmpty() && QThread::currentThread() == QCoreApplication::instance()->thread()) {
        databases = ShardManager::instance().getAllDatabases();
    }
    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) return QStringList();
        databases.append(db.getDatabase());
    }

    QString now = QDateTime::currentDateTime().toString(Qt::ISODateWithMs);
    int archivedCount = 0;
    
    
    const QSet<QString> requestedIdSet(taskIds.begin(), taskIds.end());
    const QStringList requestedIds(requestedIdSet.begin(), requestedIdSet.end());
    QSet<QString> archivedIdSet;

    constexpr int MAX_RETRIES = 10;
    DbRetryBudget budget;

    constexpr int BATCH_SIZE = 500;

    for (QSqlDatabase database : databases) {
        for (int batchStart = 0; batchStart < requestedIds.size(); batchStart += BATCH_SIZE) {
            int batchEnd = qMin(batchStart + BATCH_SIZE, requestedIds.size());
            QStringList batchIds = requestedIds.mid(batchStart, batchEnd - batchStart);

            QStringList placeholders;
            placeholders.reserve(batchIds.size());
            for (int i = 0; i < batchIds.size(); ++i) {
                placeholders << "?";
            }
            const QString inClause = placeholders.join(",");

            
            bool batchOk = false;
            for (int retry = 0; retry < MAX_RETRIES && !batchOk; ++retry) {
                if (!budget.waitForRetry(database, retry > 0)) break;

                if (!database.transaction()) {
                    QString errText = database.lastError().text();
                    bool isLocked = errText.contains("locked", Qt::CaseInsensitive) ||
                                    errText.contains("busy", Qt::CaseInsensitive);
                    if (isLocked && retry < MAX_RETRIES - 1 && budget.canRetry()) continue;
                    break;
                }

                QSqlQuery query(database);
                query.prepare(QString(R"(
                    UPDATE tasks SET is_archived = 1, archived_at = ?
                    WHERE id IN (%1) AND is_deleted = 0 AND is_archived = 0
                )").arg(inClause));
                query.addBindValue(now);
                for (const QString& id : batchIds) {
                    query.addBindValue(id);
                }

                if (query.exec()) {
                    int affected = query.numRowsAffected();
                    if (database.commit()) {
                        archivedCount += affected;
                        
                        if (affected == batchIds.size()) {
                            for (const QString& id : batchIds) {
                                archivedIdSet.insert(id);
                            }
                        } else {
                            
                            QSqlQuery verifyQuery(database);
                            verifyQuery.prepare(QString("SELECT id FROM tasks WHERE id IN (%1) AND is_archived = 1").arg(inClause));
                            for (const QString& id : batchIds) {
                                verifyQuery.addBindValue(id);
                            }
                            if (verifyQuery.exec()) {
                                while (verifyQuery.next()) {
                                    archivedIdSet.insert(verifyQuery.value(0).toString());
                                }
                            } else {
                                qWarning() << "TaskRepository: Failed to verify archived tasks in shard"
                                           << database.connectionName() << ":" << verifyQuery.lastError().text();
                            }
                        }
                        batchOk = true;
                    } else {
                        QString errText = database.lastError().text();
                        bool isLocked = errText.contains("locked", Qt::CaseInsensitive) ||
                                        errText.contains("busy", Qt::CaseInsensitive);
                        database.rollback();
                        if (isLocked && retry < MAX_RETRIES - 1 && budget.canRetry()) continue;
                        break;
                    }
                } else {
                    QString errText = query.lastError().text();
                    database.rollback();
                    bool isLocked = errText.contains("locked", Qt::CaseInsensitive) ||
                                    errText.contains("busy", Qt::CaseInsensitive);
                    if (isLocked && retry < MAX_RETRIES - 1 && budget.canRetry()) continue;
                    break;
                }
            }
        }
    }

    qDebug() << "TaskRepository: Archived" << archivedCount << "of" << taskIds.size() << "tasks";

    QStringList archivedIds(archivedIdSet.begin(), archivedIdSet.end());
    return archivedIds;
}

int TaskRepository::moveTasksToArchive(const QStringList& taskIds, QString* outError)
{
    if (taskIds.isEmpty()) return 0;

    auto& sm = ShardManager::instance();
    
    QList<QSqlDatabase> databases;
    if (QThread::currentThread() == QCoreApplication::instance()->thread()) {
        databases = sm.getAllDatabases();
    } else {
        databases = getDatabasesForCurrentThread();
    }

    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            if (outError) *outError = tr("No database connection available");
            return 0;
        }
        databases.append(db.getDatabase());
    }

    QString now = QDateTime::currentDateTime().toString(Qt::ISODateWithMs);
    
    
    
    const QSet<QString> requestedIdSet(taskIds.begin(), taskIds.end());
    const QStringList requestedIds(requestedIdSet.begin(), requestedIdSet.end());
    const int totalToFind = requestedIds.size();
    
    QSet<QString> remainingIds = requestedIdSet;
    QSet<QString> movedIdSet;
    QStringList errorDetails;

    constexpr int MAX_RETRIES = 3;
    DbRetryBudget budget;

    
    constexpr int BATCH_SIZE = 500;

    for (QSqlDatabase database : databases) {
        if (!database.isValid() || !database.isOpen()) continue;

        for (int batchStart = 0; batchStart < requestedIds.size(); batchStart += BATCH_SIZE) {
            int batchEnd = qMin(batchStart + BATCH_SIZE, requestedIds.size());
            QStringList batchIds = requestedIds.mid(batchStart, batchEnd - batchStart);

            QStringList placeholders;
            placeholders.reserve(batchIds.size());
            for (int i = 0; i < batchIds.size(); ++i) {
                placeholders << "?";
            }
            const QString inClause = placeholders.join(",");

            
            QSqlQuery probe(database);
            probe.prepare(QString(
                "SELECT COUNT(*) FROM tasks WHERE id IN (%1) AND is_deleted = 0 AND is_archived = 0").arg(inClause));
            for (const QString& id : batchIds) {
                probe.addBindValue(id);
            }
            bool probeOk = false;
            for (int probeRetry = 0; probeRetry < MAX_RETRIES && !probeOk; ++probeRetry) {
                if (!budget.waitForRetry(database, probeRetry > 0)) break;
                if (probe.exec()) {
                    probeOk = true;
                } else {
                    QString probeErr = probe.lastError().text();
                    bool probeLocked = probeErr.contains("locked", Qt::CaseInsensitive) ||
                                       probeErr.contains("busy", Qt::CaseInsensitive);
                    if (probeLocked && probeRetry < MAX_RETRIES - 1 && budget.canRetry()) {
                        qWarning() << "TaskRepository: moveTasksToArchive probe DB locked, retry"
                                   << (probeRetry + 1) << "/" << MAX_RETRIES;
                        continue;
                    }
                    qWarning() << "TaskRepository: moveTasksToArchive probe failed on shard"
                               << database.databaseName() << ":" << probeErr;
                    if (probeLocked) {
                        errorDetails << tr("Database is busy, please retry later");
                    }
                }
            }
            if (!probeOk) continue;
            if (!probe.next() || probe.value(0).toInt() == 0) {
                continue;
            }

            
            bool batchOk = false;
            for (int retry = 0; retry < MAX_RETRIES && !batchOk; ++retry) {
                if (!budget.waitForRetry(database, retry > 0)) break;

                if (!database.transaction()) {
                    QString errText = database.lastError().text();
                    bool isLocked = errText.contains("locked", Qt::CaseInsensitive) ||
                                    errText.contains("busy", Qt::CaseInsensitive);
                    if (isLocked && retry < MAX_RETRIES - 1 && budget.canRetry()) {
                        qWarning() << "TaskRepository: moveTasksToArchive DB locked, retry"
                                   << (retry + 1) << "/" << MAX_RETRIES;
                        continue;
                    }
                    qWarning() << "TaskRepository: moveTasksToArchive failed to begin transaction:"
                               << errText;
                    if (isLocked) {
                        errorDetails << tr("Database is busy, please retry later");
                    } else {
                        errorDetails << tr("Failed to start database transaction: %1").arg(errText);
                    }
                    break;
                }

                QSqlQuery query(database);
                query.prepare(QString(R"(
                    UPDATE tasks
                    SET is_archived = 1, archived_at = ?
                    WHERE id IN (%1) AND is_deleted = 0 AND is_archived = 0
                )").arg(inClause));
                query.addBindValue(now);
                for (const QString& id : batchIds) {
                    query.addBindValue(id);
                }

                if (query.exec()) {
                    int affected = query.numRowsAffected();
                    if (database.commit()) {
                        if (affected == batchIds.size()) {
                            for (const QString& id : batchIds) {
                                remainingIds.remove(id);
                                movedIdSet.insert(id);
                            }
                        } else {
                            QSqlQuery verifyQuery(database);
                            verifyQuery.prepare(QString("SELECT id FROM tasks WHERE id IN (%1) AND is_archived = 1").arg(inClause));
                            for (const QString& id : batchIds) {
                                verifyQuery.addBindValue(id);
                            }
                            if (verifyQuery.exec()) {
                                while (verifyQuery.next()) {
                                    const QString id = verifyQuery.value(0).toString();
                                    remainingIds.remove(id);
                                    movedIdSet.insert(id);
                                }
                            } else {
                                qWarning() << "TaskRepository: Failed to verify moved tasks in shard"
                                           << database.connectionName() << ":" << verifyQuery.lastError().text();
                            }
                        }
                        batchOk = true;
                    } else {
                        QString errText = database.lastError().text();
                        bool isLocked = errText.contains("locked", Qt::CaseInsensitive) ||
                                        errText.contains("busy", Qt::CaseInsensitive);
                        database.rollback();
                        if (isLocked && retry < MAX_RETRIES - 1 && budget.canRetry()) {
                            qWarning() << "TaskRepository: moveTasksToArchive commit DB locked, retry"
                                       << (retry + 1) << "/" << MAX_RETRIES;
                            continue;
                        }
                        qWarning() << "TaskRepository: Failed to commit moveTasksToArchive batch:"
                                   << errText;
                        if (isLocked) {
                            errorDetails << tr("Database is busy, please retry later");
                        } else {
                            errorDetails << tr("Failed to commit database transaction: %1").arg(errText);
                        }
                        break;
                    }
                } else {
                    QString errText = query.lastError().text();
                    database.rollback();
                    bool isLocked = errText.contains("locked", Qt::CaseInsensitive) ||
                                    errText.contains("busy", Qt::CaseInsensitive);
                    if (isLocked && retry < MAX_RETRIES - 1 && budget.canRetry()) {
                        qWarning() << "TaskRepository: moveTasksToArchive query DB locked, retry"
                                   << (retry + 1) << "/" << MAX_RETRIES;
                        continue;
                    }
                    qWarning() << "TaskRepository: Failed to execute moveTasksToArchive query:"
                               << errText;
                    if (isLocked) {
                        errorDetails << tr("Database is busy, please retry later");
                    } else {
                        errorDetails << tr("Database execution failed: %1").arg(errText);
                    }
                    break;
                }
            }
        }
    }

    
    if (!remainingIds.isEmpty()) {
        QString msg;
        if (errorDetails.isEmpty()) {
            msg = tr("%1 task(s) not found in any database shard").arg(remainingIds.size());
        } else {
            QSet<QString> uniqueErrors(errorDetails.begin(), errorDetails.end());
            msg = tr("Failed to archive %1 task(s). Reason: %2")
                      .arg(remainingIds.size())
                      .arg(QStringList(uniqueErrors.begin(), uniqueErrors.end()).join("; "));
        }
        qWarning() << "TaskRepository: moveTasksToArchive -" << msg;
        if (outError) *outError = msg;
    } else if (!errorDetails.isEmpty() && outError) {
        QSet<QString> uniqueErrors(errorDetails.begin(), errorDetails.end());
        *outError = tr("Operation completed with warnings: %1").arg(QStringList(uniqueErrors.begin(), uniqueErrors.end()).join("; "));
    }

    qDebug() << "TaskRepository: Moved" << movedIdSet.size() << "of" << totalToFind << "tasks to archive";
    return static_cast<int>(movedIdSet.size());
}

int TaskRepository::restoreTasksFromArchive(const QStringList& taskIds, QStringList* outRestoredIds)
{
    if (taskIds.isEmpty()) return 0;

    auto& sm = ShardManager::instance();
    
    QList<QSqlDatabase> databases;
    if (QThread::currentThread() == QCoreApplication::instance()->thread()) {
        databases = sm.getAllDatabases();
    } else {
        databases = getDatabasesForCurrentThread();
    }

    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) return 0;
        databases.append(db.getDatabase());
    }

    
    
    
    const QSet<QString> requestedIdSet(taskIds.begin(), taskIds.end());
    const QStringList requestedIds(requestedIdSet.begin(), requestedIdSet.end());
    const int totalToFind = requestedIds.size();
    QSet<QString> restoredIdSet;

    constexpr int MAX_RETRIES = 3;
    DbRetryBudget budget;
    constexpr int BATCH_SIZE = 500;

    for (QSqlDatabase database : databases) {
        if (!database.isValid() || !database.isOpen()) continue;

        for (int batchStart = 0; batchStart < requestedIds.size(); batchStart += BATCH_SIZE) {
            int batchEnd = qMin(batchStart + BATCH_SIZE, requestedIds.size());
            QStringList batchIds = requestedIds.mid(batchStart, batchEnd - batchStart);

            QStringList placeholders;
            placeholders.reserve(batchIds.size());
            for (int i = 0; i < batchIds.size(); ++i) {
                placeholders << "?";
            }
            const QString inClause = placeholders.join(",");

            
            QSqlQuery probe(database);
            probe.prepare(QString(
                "SELECT id FROM tasks WHERE id IN (%1) AND is_deleted = 0 AND is_archived = 1").arg(inClause));
            for (const QString& id : batchIds) {
                probe.addBindValue(id);
            }
            QStringList existingIds;
            if (probe.exec()) {
                while (probe.next()) {
                    existingIds.append(probe.value(0).toString());
                }
            }
            if (existingIds.isEmpty()) {
                continue;
            }

            
            QStringList existingPlaceholders;
            existingPlaceholders.reserve(existingIds.size());
            for (int i = 0; i < existingIds.size(); ++i) {
                existingPlaceholders << "?";
            }
            const QString existingInClause = existingPlaceholders.join(",");

            
            bool batchOk = false;
            for (int retry = 0; retry < MAX_RETRIES && !batchOk; ++retry) {
                if (!budget.waitForRetry(database, retry > 0)) break;

                if (!database.transaction()) {
                    QString errText = database.lastError().text();
                    bool isLocked = errText.contains("locked", Qt::CaseInsensitive) ||
                                    errText.contains("busy", Qt::CaseInsensitive);
                    if (isLocked && retry < MAX_RETRIES - 1 && budget.canRetry()) continue;
                    break;
                }

                QSqlQuery query(database);
                query.prepare(QString(R"(
                    UPDATE tasks
                    SET is_archived = 0, archived_at = NULL
                    WHERE id IN (%1) AND is_archived = 1
                )").arg(existingInClause));
                for (const QString& id : existingIds) {
                    query.addBindValue(id);
                }

                if (query.exec()) {
                    int affected = query.numRowsAffected();
                    if (database.commit()) {
                        
                        
                        
                        
                        
                        QSet<QString> verifiedIds;
                        if (affected == existingIds.size()) {
                            
                            verifiedIds = QSet<QString>(existingIds.begin(), existingIds.end());
                        } else {
                            QSqlQuery verifyQuery(database);
                            verifyQuery.prepare(QString(
                                "SELECT id FROM tasks WHERE id IN (%1) AND is_archived = 0").arg(existingInClause));
                            for (const QString& id : existingIds) {
                                verifyQuery.addBindValue(id);
                            }
                            if (verifyQuery.exec()) {
                                while (verifyQuery.next()) {
                                    verifiedIds.insert(verifyQuery.value(0).toString());
                                }
                            } else {
                                
                                
                                qWarning() << "TaskRepository: Restore verify query failed:"
                                           << verifyQuery.lastError().text();
                                for (int i = 0; i < affected && i < existingIds.size(); ++i) {
                                    verifiedIds.insert(existingIds[i]);
                                }
                            }
                        }
                        for (const QString& id : existingIds) {
                            if (!verifiedIds.contains(id)) continue;
                            restoredIdSet.insert(id);
                            if (outRestoredIds && !outRestoredIds->contains(id)) {
                                outRestoredIds->append(id);
                            }
                        }
                        batchOk = true;
                    } else {
                        QString errText = database.lastError().text();
                        bool isLocked = errText.contains("locked", Qt::CaseInsensitive) ||
                                        errText.contains("busy", Qt::CaseInsensitive);
                        database.rollback();
                        if (isLocked && retry < MAX_RETRIES - 1 && budget.canRetry()) continue;
                        break;
                    }
                } else {
                    QString errText = query.lastError().text();
                    database.rollback();
                    bool isLocked = errText.contains("locked", Qt::CaseInsensitive) ||
                                    errText.contains("busy", Qt::CaseInsensitive);
                    if (isLocked && retry < MAX_RETRIES - 1 && budget.canRetry()) continue;
                    break;
                }
            }
        }
    }

    const int restoredCount = static_cast<int>(restoredIdSet.size());
    qDebug() << "TaskRepository: Restored" << restoredCount << "of" << totalToFind << "tasks from archive";
    return restoredCount;
}

int TaskRepository::softDeleteTasks(const QStringList& taskIds, QString* outError)
{
    if (taskIds.isEmpty()) return 0;

    QString now = QDateTime::currentDateTime().toString(Qt::ISODateWithMs);
    
    
    
    const QSet<QString> requestedIdSet(taskIds.begin(), taskIds.end());
    const QStringList requestedIds(requestedIdSet.begin(), requestedIdSet.end());
    const int totalToFind = requestedIds.size();
    QSet<QString> deletedIdSet;
    
    QSet<QString> remainingIds = requestedIdSet;
    
    
    QSet<QString> incompleteIds;
    QStringList errorDetails;  

    constexpr int MAX_RETRIES = 10;
    DbRetryBudget budget;

    
    QHash<QString, QStringList> shardToTaskIds;  
    auto& sm = ShardManager::instance();

    {
        QMutexLocker locker(&m_cacheMutex);
        for (const QString& id : remainingIds) {
            auto pathIt = m_taskShardPathCache.constFind(id);
            if (pathIt != m_taskShardPathCache.constEnd()) {
                shardToTaskIds[pathIt.value()].append(id);
            }
        }
    }

    
    for (auto it = shardToTaskIds.begin(); it != shardToTaskIds.end(); ++it) {
        const QString& dbPath = it.key();
        const QStringList& cachedIds = it.value();

        
        QSqlDatabase targetDb;
        QList<QSqlDatabase> threadDbs = getDatabasesForCurrentThread();
        for (const QSqlDatabase& db : threadDbs) {
            if (db.isValid() && db.isOpen() && db.databaseName() == dbPath) {
                targetDb = db;
                break;
            }
        }

        if (!targetDb.isValid() || !targetDb.isOpen()) continue;

        
        constexpr int BATCH_SIZE = 500;
        for (int batchStart = 0; batchStart < cachedIds.size(); batchStart += BATCH_SIZE) {
            int batchEnd = qMin(batchStart + BATCH_SIZE, cachedIds.size());
            QStringList batchIds = cachedIds.mid(batchStart, batchEnd - batchStart);

            QStringList placeholders;
            placeholders.reserve(batchIds.size());
            for (int i = 0; i < batchIds.size(); ++i) {
                placeholders << "?";
            }
            const QString inClause = placeholders.join(",");

            
            bool batchOk = false;
            for (int retry = 0; retry < MAX_RETRIES && !batchOk; ++retry) {
                if (!budget.waitForRetry(targetDb, retry > 0)) break;

                if (!targetDb.transaction()) {
                    QString errText = targetDb.lastError().text();
                    bool isLocked = errText.contains("locked", Qt::CaseInsensitive) ||
                                    errText.contains("busy", Qt::CaseInsensitive);
                    if (isLocked && retry < MAX_RETRIES - 1 && budget.canRetry()) {
                        qWarning() << "TaskRepository: softDeleteTasks DB locked on cached shard, retry"
                                   << (retry + 1) << "/" << MAX_RETRIES;
                        continue;
                    }
                    qWarning() << "TaskRepository: softDeleteTasks failed to begin transaction on cached shard:"
                               << errText;
                    if (isLocked) {
                        errorDetails << tr("Database is busy, please retry later");
                    } else {
                        errorDetails << tr("Failed to start database transaction: %1").arg(errText);
                    }
                    break;
                }

                QSqlQuery query(targetDb);
                query.prepare(QString(R"(
                    UPDATE tasks
                    SET is_deleted = 1, deleted_at = ?
                    WHERE id IN (%1) AND is_deleted = 0
                )").arg(inClause));
                query.addBindValue(now);
                for (const QString& id : batchIds) {
                    query.addBindValue(id);
                }

                if (query.exec()) {
                    int affected = query.numRowsAffected();
                    if (targetDb.commit()) {
                        
                        if (affected == batchIds.size()) {
                            for (const QString& id : batchIds) {
                                remainingIds.remove(id);
                                deletedIdSet.insert(id);
                            }
                        } else {
                            QSqlQuery verifyQuery(targetDb);
                            verifyQuery.prepare(QString("SELECT id FROM tasks WHERE id IN (%1) AND is_deleted = 1").arg(inClause));
                            for (const QString& id : batchIds) {
                                verifyQuery.addBindValue(id);
                            }
                            if (verifyQuery.exec()) {
                                while (verifyQuery.next()) {
                                    const QString id = verifyQuery.value(0).toString();
                                    remainingIds.remove(id);
                                    deletedIdSet.insert(id);
                                }
                            } else {
                                qWarning() << "TaskRepository: Failed to verify soft-deleted tasks (stage 1) in shard"
                                           << targetDb.connectionName() << ":" << verifyQuery.lastError().text();
                                
                            }
                        }
                        batchOk = true;
                    } else {
                        QString errText = targetDb.lastError().text();
                        bool isLocked = errText.contains("locked", Qt::CaseInsensitive) ||
                                        errText.contains("busy", Qt::CaseInsensitive);
                        targetDb.rollback();
                        if (isLocked && retry < MAX_RETRIES - 1 && budget.canRetry()) {
                            qWarning() << "TaskRepository: softDeleteTasks commit DB locked, retry"
                                       << (retry + 1) << "/" << MAX_RETRIES;
                            continue;
                        }
                        qWarning() << "TaskRepository: Failed to commit softDeleteTasks batch on cached shard:"
                                   << errText;
                        if (isLocked) {
                            errorDetails << tr("Database is busy, please retry later");
                        } else {
                            errorDetails << tr("Failed to commit database transaction: %1").arg(errText);
                        }
                        break;
                    }
                } else {
                    QString errText = query.lastError().text();
                    targetDb.rollback();
                    bool isLocked = errText.contains("locked", Qt::CaseInsensitive) ||
                                    errText.contains("busy", Qt::CaseInsensitive);
                    if (isLocked && retry < MAX_RETRIES - 1 && budget.canRetry()) {
                        qWarning() << "TaskRepository: softDeleteTasks query DB locked on cached shard, retry"
                                   << (retry + 1) << "/" << MAX_RETRIES;
                        continue;
                    }
                    qWarning() << "TaskRepository: Failed to execute softDeleteTasks on cached shard:"
                               << errText;
                    if (isLocked) {
                        errorDetails << tr("Database is busy, please retry later");
                    } else {
                        errorDetails << tr("Database execution failed: %1").arg(errText);
                    }
                    break;
                }
            }
        }
    }

    
    
    
    
    if (!requestedIds.isEmpty()) {
        
        
        QList<QSqlDatabase> allDatabases;
        if (QThread::currentThread() == QCoreApplication::instance()->thread()) {
            allDatabases = sm.getAllDatabases();
        } else {
            allDatabases = getDatabasesForCurrentThread();
        }

        if (allDatabases.isEmpty()) {
            auto& db = DatabaseManager::instance();
            if (!db.isConnected()) {
                qWarning() << "TaskRepository: softDeleteTasks - no database connections available for"
                           << remainingIds.size() << "remaining tasks";
                errorDetails << tr("No database connection available");
            } else {
                allDatabases.append(db.getDatabase());
            }
        }

        const QStringList& remainingList = requestedIds;
        constexpr int BATCH_SIZE = 500;

        for (QSqlDatabase database : allDatabases) {
            if (!database.isValid() || !database.isOpen()) continue;

            for (int batchStart = 0; batchStart < remainingList.size(); batchStart += BATCH_SIZE) {
                int batchEnd = qMin(batchStart + BATCH_SIZE, remainingList.size());
                QStringList batchIds = remainingList.mid(batchStart, batchEnd - batchStart);

                QStringList placeholders;
                placeholders.reserve(batchIds.size());
                for (int i = 0; i < batchIds.size(); ++i) {
                    placeholders << "?";
                }
                const QString inClause = placeholders.join(",");

                QSqlQuery probe(database);
                probe.prepare(QString(
                    "SELECT id FROM tasks WHERE id IN (%1) AND is_deleted = 0").arg(inClause));
                for (const QString& id : batchIds) {
                    probe.addBindValue(id);
                }
                bool probeOk = false;
                QString probeErr;
                for (int probeRetry = 0; probeRetry < MAX_RETRIES && !probeOk; ++probeRetry) {
                    if (!budget.waitForRetry(database, probeRetry > 0)) break;
                    if (probe.exec()) {
                        probeOk = true;
                    } else {
                        probeErr = probe.lastError().text();
                        bool probeLocked = probeErr.contains("locked", Qt::CaseInsensitive) ||
                                           probeErr.contains("busy", Qt::CaseInsensitive);
                        if (probeLocked && probeRetry < MAX_RETRIES - 1 && budget.canRetry()) {
                            qWarning() << "TaskRepository: softDeleteTasks probe DB locked, retry"
                                       << (probeRetry + 1) << "/" << MAX_RETRIES;
                            continue;
                        }
                        qWarning() << "TaskRepository: softDeleteTasks probe failed on shard"
                                   << database.databaseName() << ":" << probeErr;
                        if (probeLocked) {
                            errorDetails << tr("Database is busy, please retry later");
                        } else {
                            errorDetails << tr("Database execution failed: %1").arg(probeErr);
                        }
                    }
                }
                if (!probeOk) {
                    for (const QString& id : batchIds) incompleteIds.insert(id);
                    continue;
                }
                QStringList pendingIds;
                while (probe.next()) {
                    pendingIds.append(probe.value(0).toString());
                }
                if (pendingIds.isEmpty()) {
                    continue;
                }

                QStringList pendingPlaceholders;
                pendingPlaceholders.reserve(pendingIds.size());
                for (int i = 0; i < pendingIds.size(); ++i) pendingPlaceholders << "?";
                const QString pendingInClause = pendingPlaceholders.join(",");

                
                bool batchOk = false;
                for (int retry = 0; retry < MAX_RETRIES && !batchOk; ++retry) {
                    if (!budget.waitForRetry(database, retry > 0)) break;

                    if (!database.transaction()) {
                        QString errText = database.lastError().text();
                        bool isLocked = errText.contains("locked", Qt::CaseInsensitive) ||
                                        errText.contains("busy", Qt::CaseInsensitive);
                        if (isLocked && retry < MAX_RETRIES - 1 && budget.canRetry()) {
                            qWarning() << "TaskRepository: softDeleteTasks DB locked on shard, retry"
                                       << (retry + 1) << "/" << MAX_RETRIES;
                            continue;
                        }
                        qWarning() << "TaskRepository: softDeleteTasks failed to begin transaction on shard:"
                                   << database.databaseName() << errText;
                        if (isLocked) {
                            errorDetails << tr("Database is busy, please retry later");
                        } else {
                            errorDetails << tr("Failed to start database transaction (%1): %2").arg(database.databaseName(), errText);
                        }
                        break;
                    }

                    QSqlQuery query(database);
                    query.prepare(QString(R"(
                        UPDATE tasks
                        SET is_deleted = 1, deleted_at = ?
                        WHERE id IN (%1) AND is_deleted = 0
                    )").arg(pendingInClause));
                    query.addBindValue(now);
                    for (const QString& id : pendingIds) {
                        query.addBindValue(id);
                    }

                    if (query.exec()) {
                        int affected = query.numRowsAffected();
                        if (database.commit()) {
                            
                            if (affected == pendingIds.size()) {
                                for (const QString& id : pendingIds) {
                                    deletedIdSet.insert(id);
                                }
                            } else {
                                QSqlQuery verifyQuery(database);
                                verifyQuery.prepare(QString("SELECT id FROM tasks WHERE id IN (%1) AND is_deleted = 1").arg(pendingInClause));
                                for (const QString& id : pendingIds) {
                                    verifyQuery.addBindValue(id);
                                }
                                if (verifyQuery.exec()) {
                                    QSet<QString> verifiedIds;
                                    while (verifyQuery.next()) {
                                        verifiedIds.insert(verifyQuery.value(0).toString());
                                    }
                                    for (const QString& id : pendingIds) {
                                        if (verifiedIds.contains(id)) deletedIdSet.insert(id);
                                        else incompleteIds.insert(id);
                                    }
                                } else {
                                    qWarning() << "TaskRepository: Failed to verify soft-deleted tasks (stage 2) in shard"
                                               << database.connectionName() << ":" << verifyQuery.lastError().text();
                                    
                                    for (const QString& id : pendingIds) incompleteIds.insert(id);
                                    errorDetails << tr("Failed to verify soft-deleted tasks: %1").arg(verifyQuery.lastError().text());
                                }
                            }
                            batchOk = true;
                        } else {
                            QString errText = database.lastError().text();
                            bool isLocked = errText.contains("locked", Qt::CaseInsensitive) ||
                                            errText.contains("busy", Qt::CaseInsensitive);
                            database.rollback();
                            if (isLocked && retry < MAX_RETRIES - 1 && budget.canRetry()) {
                                qWarning() << "TaskRepository: softDeleteTasks commit DB locked, retry"
                                           << (retry + 1) << "/" << MAX_RETRIES;
                                continue;
                            }
                            qWarning() << "TaskRepository: Failed to commit softDeleteTasks batch:"
                                       << errText;
                            if (isLocked) {
                                errorDetails << tr("Database is busy, please retry later");
                            } else {
                                errorDetails << tr("Failed to commit database transaction: %1").arg(errText);
                            }
                            break;
                        }
                    } else {
                        QString errText = query.lastError().text();
                        database.rollback();
                        bool isLocked = errText.contains("locked", Qt::CaseInsensitive) ||
                                        errText.contains("busy", Qt::CaseInsensitive);
                        if (isLocked && retry < MAX_RETRIES - 1 && budget.canRetry()) {
                            qWarning() << "TaskRepository: softDeleteTasks query DB locked, retry"
                                       << (retry + 1) << "/" << MAX_RETRIES;
                            continue;
                        }
                        qWarning() << "TaskRepository: Failed to execute softDeleteTasks query:"
                                   << errText;
                        if (isLocked) {
                            errorDetails << tr("Database is busy, please retry later");
                        } else {
                            errorDetails << tr("Database execution failed: %1").arg(errText);
                        }
                        break;
                    }
                }
                if (!batchOk) {
                    
                    for (const QString& id : pendingIds) incompleteIds.insert(id);
                }
            }
        }
    }

    
    for (const QString& id : incompleteIds) {
        deletedIdSet.remove(id);
        remainingIds.insert(id);
    }
    
    
    for (const QString& id : deletedIdSet) {
        remainingIds.remove(id);
    }
    if (!incompleteIds.isEmpty() && errorDetails.isEmpty()) {
        errorDetails << tr("Some task copies could not be soft-deleted in all database shards");
    }

    
    if (!remainingIds.isEmpty()) {
        int unfound = remainingIds.size();
        QString msg;
        if (errorDetails.isEmpty()) {
            msg = tr("%1 task(s) not found in any database shard (may exist only in memory, not yet written to database)").arg(unfound);
        } else {
            
            QSet<QString> uniqueErrors(errorDetails.begin(), errorDetails.end());
            msg = tr("Failed to delete %1 task(s). Reason: %2").arg(unfound).arg(QStringList(uniqueErrors.begin(), uniqueErrors.end()).join("; "));
        }
        qWarning() << "TaskRepository: softDeleteTasks -" << msg
                   << "Unfound task IDs:" << QStringList(remainingIds.begin(), remainingIds.end()).mid(0, 10);

        if (outError) {
            *outError = msg;
        }
    } else if (!errorDetails.isEmpty() && outError) {
        
        QSet<QString> uniqueErrors(errorDetails.begin(), errorDetails.end());
        *outError = tr("Operation completed with warnings: %1").arg(QStringList(uniqueErrors.begin(), uniqueErrors.end()).join("; "));
    }

    const int deletedCount = static_cast<int>(deletedIdSet.size());
    qDebug() << "TaskRepository: Soft deleted" << deletedCount << "of" << totalToFind << "tasks";
    return deletedCount;
}

bool TaskRepository::saveFileRecords(const QString& taskId, const QList<FileRecord>& records)
{
    
    if (taskId.isEmpty()) {
        QString error = tr("Invalid task ID: empty string");
        qWarning() << "TaskRepository:" << error;
        emit errorOccurred(error);
        return false;
    }

    
    if (records.isEmpty()) {
        qDebug() << "TaskRepository: No file records to save for task:" << taskId;
        return true;
    }

    
    auto& sm = ShardManager::instance();
    QSqlDatabase database = findDatabaseForTask(taskId);
    
    if (!database.isValid() || !database.isOpen()) {
        
        database = getActiveDatabaseForCurrentThread();
    }

    if (!database.isValid() || !database.isOpen()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            QString error = tr("Database not connected");
            qWarning() << "TaskRepository:" << error;
            emit errorOccurred(error);
            return false;
        }
        database = db.getDatabase();
    }
    
    
    for (const FileRecord& record : records) {
        if (!record.isValid()) {
            const QString error = tr("Invalid file record: missing required fields");
            qWarning() << "TaskRepository:" << error << "task:" << taskId;
            emit errorOccurred(error);
            return false;
        }
    }

    const int BATCH_SIZE = 60;
    const int COMMIT_BATCH_SIZE = 5000;
    int totalRecords = records.size();

    
    
    bool rotationRequested = false;
    struct DeferredRotation {
        bool* flag;
        ~DeferredRotation() {
            if (*flag) ShardManager::instance().terminateActiveShardAndRotate();
        }
    } deferredRotation{&rotationRequested};

    for (int commitStart = 0; commitStart < totalRecords; commitStart += COMMIT_BATCH_SIZE) {
        int commitEnd = qMin(commitStart + COMMIT_BATCH_SIZE, totalRecords);

        TransactionGuard guard(database, 3, 200);
        if (!guard.isActive()) {
            QString error = tr("Failed to begin transaction for batch starting at %1").arg(commitStart);
            qWarning() << "TaskRepository:" << error;
            emit errorOccurred(error);
            return false;
        }

        QSqlQuery query(database);

        for (int batchStart = commitStart; batchStart < commitEnd; batchStart += BATCH_SIZE) {
            int batchEnd = qMin(batchStart + BATCH_SIZE, commitEnd);
            int batchCount = batchEnd - batchStart;
        
        
        QStringList valueSets;
        valueSets.reserve(batchCount);
        for (int i = 0; i < batchCount; ++i) {
            valueSets << "(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)";
        }
        
        QString sql = QString("INSERT INTO file_records ("
            "task_id, subtask_id, file_path, file_name, file_extension, file_size, "
            "bytes_copied, progress, status, error_message, "
            "checksum, checksum_type, checksum_date, "
            "destination_path, created_date"
            ") VALUES %1").arg(valueSets.join(","));
        
        query.prepare(sql);
        
        
        for (int i = batchStart; i < batchEnd; ++i) {
            const FileRecord& record = records[i];
            
            
            if (!record.isValid()) {
                QString error = tr("Invalid file record: missing required fields (filePath=%1, fileName=%2)")
                    .arg(record.filePath, record.fileName);
                qWarning() << "TaskRepository:" << error;
                emit errorOccurred(error);
                return false;
            }
            
            query.addBindValue(taskId);
            query.addBindValue(record.subtaskId.isEmpty() ? QVariant() : record.subtaskId);
            query.addBindValue(record.filePath);
            query.addBindValue(record.fileName);
            query.addBindValue(record.fileExtension);
            query.addBindValue(record.fileSize);
            query.addBindValue(record.bytesCopied);
            query.addBindValue(record.progress);
            query.addBindValue(static_cast<int>(record.status));
            query.addBindValue(record.errorMessage.isEmpty() ? QVariant() : record.errorMessage);
            query.addBindValue(record.checksum.isEmpty() ? QVariant() : record.checksum);
            query.addBindValue(static_cast<int>(record.checksumType));
            query.addBindValue(record.checksumDate.isValid() ? record.checksumDate.toString(Qt::ISODate) : QVariant());
            query.addBindValue(record.destinationPath.isEmpty() ? QVariant() : record.destinationPath);
            query.addBindValue(record.createdDate.isValid() ? record.createdDate.toString(Qt::ISODate) : QVariant());
        }
        
        if (!query.exec()) {
            QString errorStr = query.lastError().text();
            QString error = tr("Failed to insert file records batch: %1").arg(errorStr);
            qWarning() << "TaskRepository:" << error;
            
            if (errorStr.contains("disk full", Qt::CaseInsensitive) ||
                errorStr.contains("SQLITE_FULL", Qt::CaseInsensitive) ||
                errorStr.contains("filesystem full", Qt::CaseInsensitive) ||
                errorStr.contains("database or disk is full", Qt::CaseInsensitive)) {
                qCritical() << "TaskRepository: Write failure detected in saveFileRecords, terminating shard writes";
                rotationRequested = true;  
            }
            emit errorOccurred(error);
            return false;
        }
        }

        if (!guard.commit()) {
            
            
            
            
            QString errorStr = guard.commitErrorText();
            if (errorStr.isEmpty()) errorStr = database.lastError().text();
            QString error = tr("Failed to commit transaction for batch starting at %1: %2").arg(commitStart).arg(errorStr);
            qWarning() << "TaskRepository:" << error;
            if (errorStr.contains("disk full", Qt::CaseInsensitive) ||
                errorStr.contains("SQLITE_FULL", Qt::CaseInsensitive) ||
                errorStr.contains("filesystem full", Qt::CaseInsensitive) ||
                errorStr.contains("database or disk is full", Qt::CaseInsensitive)) {
                qCritical() << "TaskRepository: Disk full detected on commit, terminating shard writes";
                rotationRequested = true;  
            }
            emit errorOccurred(error);
            return false;
        }
    }

    
    ShardManager::instance().invalidateRotationSizeCache();
    qDebug() << "TaskRepository: Saved" << records.size() << "file records for task:" << taskId;
    return true;
}

bool TaskRepository::updateFileRecord(const QString& taskId, const FileRecord& record)
{
    
    if (taskId.isEmpty()) {
        QString error = tr("Invalid task ID: empty string");
        qWarning() << "TaskRepository:" << error;
        emit errorOccurred(error);
        return false;
    }

    if (!record.isValid()) {
        QString error = tr("Invalid file record: missing required fields");
        qWarning() << "TaskRepository:" << error;
        emit errorOccurred(error);
        return false;
    }

    
    
    
    const QString subtaskId = record.subtaskId.trimmed();
    const bool isPrimary = subtaskId.isEmpty() || subtaskId == QLatin1String("0");
    const QString subtaskCondition = isPrimary
        ? QStringLiteral("(subtask_id IS NULL OR subtask_id = '' OR subtask_id = '0')")
        : QStringLiteral("subtask_id = :subtask_id");
    const QString updateSql = QString(R"(
            UPDATE file_records
            SET bytes_copied = :bytes_copied,
                progress = :progress,
                status = :status,
                error_message = :error_message,
                checksum = :checksum,
                checksum_type = :checksum_type,
                checksum_date = :checksum_date
            WHERE task_id = :task_id AND file_path = :file_path AND )") + subtaskCondition;

    
    QSqlDatabase targetDb = findDatabaseForTask(taskId);
    
    if (targetDb.isValid() && targetDb.isOpen()) {
        TransactionGuard guard(targetDb);
        if (!guard.isActive()) {
            QString error = tr("Failed to begin transaction");
            qWarning() << "TaskRepository:" << error;
            emit errorOccurred(error);
            return false;
        }

        QSqlQuery query(targetDb);
        query.prepare(updateSql);

        query.bindValue(":bytes_copied", record.bytesCopied);
        query.bindValue(":progress", record.progress);
        query.bindValue(":status", static_cast<int>(record.status));
        query.bindValue(":error_message", record.errorMessage.isEmpty() ? QVariant() : record.errorMessage);
        query.bindValue(":checksum", record.checksum.isEmpty() ? QVariant() : record.checksum);
        query.bindValue(":checksum_type", static_cast<int>(record.checksumType));
        query.bindValue(":checksum_date", record.checksumDate.isValid() ? record.checksumDate.toString(Qt::ISODate) : QVariant());
        if (!isPrimary) {
            query.bindValue(":subtask_id", subtaskId);
        }
        query.bindValue(":task_id", taskId);
        query.bindValue(":file_path", record.filePath);

        if (query.exec() && query.numRowsAffected() > 0) {
            if (!guard.commit()) {
                QString error = tr("Failed to commit transaction");
                qWarning() << "TaskRepository:" << error;
                emit errorOccurred(error);
                return false;
            }
            qDebug() << "TaskRepository: File record updated:" << record.filePath << "status:" << static_cast<int>(record.status);
            return true;
        }
        
    }

    
    auto& sm = ShardManager::instance();
    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();
    
    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            QString error = tr("Database not connected");
            qWarning() << "TaskRepository:" << error;
            emit errorOccurred(error);
            return false;
        }
        databases.append(db.getDatabase());
    }

    for (QSqlDatabase database : databases) {
        if (!database.isValid() || !database.isOpen()) continue;

        TransactionGuard guard(database);
        if (!guard.isActive()) continue;

        QSqlQuery query(database);
        query.prepare(updateSql);

        query.bindValue(":bytes_copied", record.bytesCopied);
        query.bindValue(":progress", record.progress);
        query.bindValue(":status", static_cast<int>(record.status));
        query.bindValue(":error_message", record.errorMessage.isEmpty() ? QVariant() : record.errorMessage);
        query.bindValue(":checksum", record.checksum.isEmpty() ? QVariant() : record.checksum);
        query.bindValue(":checksum_type", static_cast<int>(record.checksumType));
        query.bindValue(":checksum_date", record.checksumDate.isValid() ? record.checksumDate.toString(Qt::ISODate) : QVariant());
        if (!isPrimary) {
            query.bindValue(":subtask_id", subtaskId);
        }
        query.bindValue(":task_id", taskId);
        query.bindValue(":file_path", record.filePath);

        if (!query.exec()) {
            continue;  
        }

        if (query.numRowsAffected() > 0) {
            if (!guard.commit()) {
                QString error = tr("Failed to commit transaction");
                qWarning() << "TaskRepository:" << error;
                emit errorOccurred(error);
                return false;
            }
            {
                QMutexLocker locker(&m_cacheMutex);
                
                if (QThread::currentThread() == QCoreApplication::instance()->thread()) {
                    m_taskShardCache.insert(taskId, database.connectionName());
                }
                m_taskShardPathCache.insert(taskId, database.databaseName());
            }
            qDebug() << "TaskRepository: File record updated:" << record.filePath << "status:" << static_cast<int>(record.status);
            return true;
        }
        
    }

    QString error = tr("File record not found in any shard: task=%1, file=%2").arg(taskId, record.filePath);
    qWarning() << "TaskRepository:" << error;
    emit errorOccurred(error);
    return false;
}

QList<FileRecord> TaskRepository::getFileRecords(const QString& taskId)
{
    QList<FileRecord> result;

    
    if (taskId.isEmpty()) {
        QString error = tr("Invalid task ID: empty string");
        qWarning() << "TaskRepository:" << error;
        emit errorOccurred(error);
        return result;
    }

    
    
    static constexpr int MAX_FILE_RECORDS = 50000;

    
    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();

    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            QString error = tr("Database not connected");
            qWarning() << "TaskRepository:" << error;
            emit errorOccurred(error);
            return result;
        }
        databases.append(db.getDatabase());
    }

    QString sql = R"(
        SELECT id, task_id, subtask_id, file_path, file_name, file_extension, file_size,
               bytes_copied, progress, status, error_message,
               checksum, checksum_type, checksum_date,
               destination_path, created_date
        FROM file_records
        WHERE task_id = :task_id
        ORDER BY file_name ASC, rowid
        LIMIT :max_records
    )";

    bool truncated = false;

    for (const QSqlDatabase& database : databases) {
        if (!database.isValid() || !database.isOpen()) continue;

        QSqlQuery query(database);
        query.prepare(sql);
        query.bindValue(":task_id", taskId);
        query.bindValue(":max_records", MAX_FILE_RECORDS - result.size());

        if (!query.exec()) {
            qWarning() << "TaskRepository: Failed to query file records in shard"
                       << database.connectionName() << ":" << query.lastError().text();
            continue;
        }

        while (query.next()) {
            result.append(fileRecordFromQuery(query));
        }

        if (result.size() >= MAX_FILE_RECORDS) {
            truncated = true;
            break;
        }
    }

    
    if (databases.size() > 1 && result.size() > 1) {
        std::sort(result.begin(), result.end(), [](const FileRecord& a, const FileRecord& b) {
            
            return a.fileName != b.fileName ? (a.fileName < b.fileName) : (a.filePath < b.filePath);
        });
    }

    if (truncated) {
        qWarning() << "TaskRepository: File records truncated at" << MAX_FILE_RECORDS
                   << "for task:" << taskId << "- use getFileRecordsPaginated() for full data";
    }

    qDebug() << "TaskRepository: Loaded" << result.size() << "file records for task:" << taskId
             << "(across" << databases.size() << "shards)";
    return result;
}

QList<FileRecord> TaskRepository::getFileRecords(const QString& taskId, const QList<QSqlDatabase>& databases)
{
    QList<FileRecord> result;
    if (taskId.isEmpty() || databases.isEmpty()) return result;

    QString sql = R"(
        SELECT id, task_id, subtask_id, file_path, file_name, file_extension, file_size,
               bytes_copied, progress, status, error_message,
               checksum, checksum_type, checksum_date,
               destination_path, created_date
        FROM file_records
        WHERE task_id = :task_id
        ORDER BY file_name ASC, rowid
    )";

    for (const QSqlDatabase& database : databases) {
        if (!database.isValid() || !database.isOpen()) continue;
        QSqlQuery query(database);
        query.prepare(sql);
        query.bindValue(":task_id", taskId);
        if (!query.exec()) continue;
        while (query.next()) {
            result.append(fileRecordFromQuery(query));
        }
    }

    if (databases.size() > 1) {
        std::sort(result.begin(), result.end(), [](const FileRecord& a, const FileRecord& b) {
            
            return a.fileName != b.fileName ? (a.fileName < b.fileName) : (a.filePath < b.filePath);
        });
    }
    return result;
}

int TaskRepository::getFileRecordCount(const QString& taskId, bool* ok)
{
    if (ok) *ok = true;
    if (taskId.isEmpty()) return 0;

    QSqlDatabase targetDb = findDatabaseForTask(taskId);

    if (!targetDb.isValid() || !targetDb.isOpen()) {
        auto& sm = ShardManager::instance();
        QList<QSqlDatabase> databases = getDatabasesForCurrentThread();
        
        if (databases.isEmpty() && QThread::currentThread() == QCoreApplication::instance()->thread()) {
            databases = sm.getAllDatabases();
        }
        for (const QSqlDatabase& database : databases) {
            if (!database.isValid() || !database.isOpen()) continue;
            QSqlQuery countQuery(database);
            countQuery.prepare("SELECT COUNT(*) FROM file_records WHERE task_id = :task_id");
            countQuery.bindValue(":task_id", taskId);
            if (countQuery.exec() && countQuery.next() && countQuery.value(0).toInt() > 0) {
                targetDb = database;
                break;
            }
        }
    }

    
    if (!targetDb.isValid() || !targetDb.isOpen()) {
        if (ok) *ok = false;
        return 0;
    }

    QSqlQuery query(targetDb);
    query.prepare("SELECT COUNT(*) FROM file_records WHERE task_id = :task_id");
    query.bindValue(":task_id", taskId);

    if (query.exec() && query.next()) {
        return query.value(0).toInt();
    }
    qWarning() << "TaskRepository: Failed to count file records for task" << taskId
               << ":" << query.lastError().text();
    if (ok) *ok = false;
    return 0;
}

QList<FileRecord> TaskRepository::getFileRecordsPaginated(const QString& taskId, int offset, int limit, bool* ok)
{
    QList<FileRecord> result;
    if (ok) *ok = true;
    if (taskId.isEmpty() || limit <= 0) return result;
    if (offset < 0) offset = 0;

    auto& sm = ShardManager::instance();
    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();

    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            if (ok) *ok = false;
            return result;
        }
        databases.append(db.getDatabase());
    }

    QSqlDatabase targetDb = findDatabaseForTask(taskId);
    
    if (!targetDb.isValid() || !targetDb.isOpen()) {
        for (const QSqlDatabase& database : databases) {
            if (!database.isValid() || !database.isOpen()) continue;
            QSqlQuery countQuery(database);
            countQuery.prepare("SELECT COUNT(*) FROM file_records WHERE task_id = :task_id");
            countQuery.bindValue(":task_id", taskId);
            if (countQuery.exec() && countQuery.next() && countQuery.value(0).toInt() > 0) {
                targetDb = database;
                break;
            }
        }
    }
    
    if (!targetDb.isValid() || !targetDb.isOpen()) {
        if (ok) *ok = false;
        return result;
    }

    
    QSqlQuery cntQ(targetDb);
    cntQ.prepare("SELECT COUNT(*) FROM file_records WHERE task_id = :task_id");
    cntQ.bindValue(":task_id", taskId);
    int totalCount = 0;
    if (cntQ.exec() && cntQ.next()) {
        totalCount = cntQ.value(0).toInt();
    } else {
        
        qWarning() << "TaskRepository: Failed to count file records:" << cntQ.lastError().text();
        if (ok) *ok = false;
        return result;
    }
    if (totalCount > 0 && offset >= totalCount) return result;

    bool useReverse = (offset > totalCount / 2) && (qint64(totalCount) > qint64(limit) * 2);
    int queryOffset = offset;
    int queryLimit = limit;
    if (useReverse) {
        int endPos = clampedPageEnd(offset, limit, totalCount);
        if (endPos > totalCount) endPos = totalCount;
        queryOffset = totalCount - endPos;
        queryLimit = qMax(0, endPos - offset);
        if (queryOffset < 0) queryOffset = 0;
        if (queryLimit <= 0) return result;
    }

    QString orderDir = useReverse ? "DESC" : "ASC";
    if (orderDir != "ASC" && orderDir != "DESC") orderDir = "ASC";
    QString sql = QString(R"(
        SELECT id, task_id, subtask_id, file_path, file_name, file_extension, file_size,
               bytes_copied, progress, status, error_message,
               checksum, checksum_type, checksum_date,
               destination_path, created_date
        FROM file_records
        WHERE rowid IN (
            SELECT rowid FROM file_records
            WHERE task_id = :task_id
            ORDER BY file_name %1, rowid %1
            LIMIT :limit OFFSET :offset
        )
        ORDER BY file_name %1, rowid %1
    )").arg(orderDir);

    QSqlQuery query(targetDb);
    query.prepare(sql);
    query.bindValue(":task_id", taskId);
    query.bindValue(":limit", queryLimit);
    query.bindValue(":offset", queryOffset);

    if (!query.exec()) {
        qWarning() << "TaskRepository: Failed to query file records:"
                   << query.lastError().text();
        if (ok) *ok = false;
        return result;
    }

    while (query.next()) {
        result.append(fileRecordFromQuery(query));
    }

    if (useReverse && result.size() > 1) {
        std::reverse(result.begin(), result.end());
    }

    return result;
}

QList<FileRecord> TaskRepository::getFileRecordsPaginatedByDest(const QString& taskId, const QString& destPathPrefix, int offset, int limit)
{
    QList<FileRecord> result;
    if (taskId.isEmpty() || limit <= 0) return result;
    if (offset < 0) offset = 0;

    
    QString escapedPrefix = destPathPrefix;
    escapedPrefix.replace("\\", "\\\\").replace("%", "\\%").replace("_", "\\_");

    QSqlDatabase targetDb = findDatabaseForTask(taskId);

    if (!targetDb.isValid() || !targetDb.isOpen()) {
        auto& sm = ShardManager::instance();
        QList<QSqlDatabase> databases = getDatabasesForCurrentThread();
        if (databases.isEmpty()) {
            auto& db = DatabaseManager::instance();
            if (!db.isConnected()) return result;
            databases.append(db.getDatabase());
        }
        for (const QSqlDatabase& database : databases) {
            if (!database.isValid() || !database.isOpen()) continue;
            QSqlQuery countQuery(database);
            countQuery.prepare("SELECT COUNT(*) FROM file_records WHERE task_id = :task_id");
            countQuery.bindValue(":task_id", taskId);
            if (countQuery.exec() && countQuery.next() && countQuery.value(0).toInt() > 0) {
                targetDb = database;
                break;
            }
        }
    }

    if (!targetDb.isValid() || !targetDb.isOpen()) return result;

    
    QString countSql;
    if (destPathPrefix.isEmpty()) {
        countSql = "SELECT COUNT(*) FROM file_records WHERE task_id = :task_id";
    } else {
        countSql = "SELECT COUNT(*) FROM file_records WHERE task_id = :task_id AND destination_path LIKE :dest_prefix ESCAPE '\\'";
    }
    QSqlQuery countQuery(targetDb);
    countQuery.prepare(countSql);
    countQuery.bindValue(":task_id", taskId);
    if (!destPathPrefix.isEmpty()) {
        countQuery.bindValue(":dest_prefix", escapedPrefix + "%");
    }
    int totalCount = 0;
    if (countQuery.exec() && countQuery.next()) {
        totalCount = countQuery.value(0).toInt();
    }
    if (totalCount > 0 && offset >= totalCount) return result;

    
    
    
    bool useReverse = (offset > totalCount / 2) && (qint64(totalCount) > qint64(limit) * 2);
    int reverseOffset = 0;
    int reverseLimit = limit;
    if (useReverse) {
        
        
        
        int endPos = clampedPageEnd(offset, limit, totalCount);
        if (endPos > totalCount) endPos = totalCount;
        reverseOffset = totalCount - endPos;
        reverseLimit = qMax(0, endPos - offset);
        if (reverseOffset < 0) reverseOffset = 0;
        if (reverseLimit <= 0) return result;
    }

    QString destFilter = destPathPrefix.isEmpty() ? "" : " AND destination_path LIKE :dest_prefix ESCAPE '\\'";
    QString orderDir = useReverse ? "DESC" : "ASC";
    if (orderDir != "ASC" && orderDir != "DESC") orderDir = "ASC";
    int queryOffset = useReverse ? reverseOffset : offset;
    int queryLimit = useReverse ? reverseLimit : limit;

    
    QString sql = QString(R"(
        SELECT id, task_id, subtask_id, file_path, file_name, file_extension, file_size,
               bytes_copied, progress, status, error_message,
               checksum, checksum_type, checksum_date,
               destination_path, created_date
        FROM file_records
        WHERE rowid IN (
            SELECT rowid FROM file_records
            WHERE task_id = :task_id%1
            ORDER BY file_name %2, rowid %2
            LIMIT :limit OFFSET :offset
        )
        ORDER BY file_name %2, rowid %2
    )").arg(destFilter, orderDir);

    QSqlQuery query(targetDb);
    query.prepare(sql);
    query.bindValue(":task_id", taskId);
    if (!destPathPrefix.isEmpty()) {
        query.bindValue(":dest_prefix", escapedPrefix + "%");
    }
    query.bindValue(":limit", queryLimit);
    query.bindValue(":offset", queryOffset);

    if (!query.exec()) {
        qWarning() << "TaskRepository: Failed to query file records by dest:"
                   << query.lastError().text();
        return result;
    }

    while (query.next()) {
        result.append(fileRecordFromQuery(query));
    }

    
    if (useReverse && result.size() > 1) {
        std::reverse(result.begin(), result.end());
    }

    return result;
}

int TaskRepository::getFileRecordCountByDest(const QString& taskId, const QString& destPathPrefix)
{
    if (taskId.isEmpty()) return 0;

    
    QSqlDatabase targetDb = findDatabaseForTask(taskId);

    if (!targetDb.isValid() || !targetDb.isOpen()) {
        return 0;
    }

    
    QString escapedPrefix = destPathPrefix;
    escapedPrefix.replace("\\", "\\\\").replace("%", "\\%").replace("_", "\\_");

    QString sql;
    if (destPathPrefix.isEmpty()) {
        sql = "SELECT COUNT(*) FROM file_records WHERE task_id = :task_id";
    } else {
        sql = "SELECT COUNT(*) FROM file_records WHERE task_id = :task_id AND destination_path LIKE :dest_prefix ESCAPE '\\'";
    }

    QSqlQuery query(targetDb);
    query.prepare(sql);
    query.bindValue(":task_id", taskId);
    if (!destPathPrefix.isEmpty()) {
        query.bindValue(":dest_prefix", escapedPrefix + "%");
    }

    if (query.exec() && query.next()) {
        return query.value(0).toInt();
    }
    return 0;
}

QList<int> TaskRepository::getFileRecordCountsByDest(const QString& taskId, const QStringList& destPaths)
{
    QList<int> counts;
    if (taskId.isEmpty() || destPaths.isEmpty()) {
        counts.fill(0, destPaths.size());
        return counts;
    }

    QSqlDatabase targetDb = findDatabaseForTask(taskId);
    if (!targetDb.isValid() || !targetDb.isOpen()) {
        counts.fill(0, destPaths.size());
        return counts;
    }

    
    
    
    
    QSqlQuery query(targetDb);
    query.prepare("SELECT subtask_id, COUNT(*) FROM file_records WHERE task_id = :task_id GROUP BY subtask_id");
    query.bindValue(":task_id", taskId);

    QMap<QString, int> subtaskCounts;
    if (query.exec()) {
        while (query.next()) {
            
            const QString key = query.value(0).toString().trimmed();
            subtaskCounts[key.isEmpty() ? QStringLiteral("0") : key] += query.value(1).toInt();
        }
    }

    for (int i = 0; i < destPaths.size(); ++i) {
        counts.append(subtaskCounts.value(QString::number(i), 0));
    }

    return counts;
}

QList<FileRecord> TaskRepository::getFileRecordsPaginatedBySubtask(const QString& taskId, const QString& subtaskId,
                                                                    int offset, int limit, int totalCount,
                                                                    bool* ok)
{
    QList<FileRecord> result;
    if (ok) *ok = true;
    if (taskId.isEmpty() || limit <= 0) return result;
    if (offset < 0) offset = 0;

    QSqlDatabase targetDb = findDatabaseForTask(taskId);
    if (!targetDb.isValid() || !targetDb.isOpen()) {
        
        if (ok) *ok = false;
        return result;
    }

    
    if (totalCount <= 0) {
        QSqlQuery cntQ(targetDb);
        cntQ.prepare("SELECT COUNT(*) FROM file_records WHERE task_id = :task_id AND subtask_id = :subtask_id");
        cntQ.bindValue(":task_id", taskId);
        cntQ.bindValue(":subtask_id", subtaskId);
        if (cntQ.exec() && cntQ.next()) {
            totalCount = cntQ.value(0).toInt();
        }
    } else if (offset > totalCount / 2) {
        
        
        QSqlQuery cntQ(targetDb);
        cntQ.prepare("SELECT COUNT(*) FROM file_records WHERE task_id = :task_id AND subtask_id = :subtask_id");
        cntQ.bindValue(":task_id", taskId);
        cntQ.bindValue(":subtask_id", subtaskId);
        if (cntQ.exec() && cntQ.next()) {
            totalCount = cntQ.value(0).toInt();
        }
    }

    if (totalCount > 0 && offset >= totalCount) return result;

    
    bool useReverse = (offset > totalCount / 2) && (qint64(totalCount) > qint64(limit) * 2);
    int queryOffset = offset;
    int queryLimit = limit;
    if (useReverse) {
        int endPos = clampedPageEnd(offset, limit, totalCount);
        if (endPos > totalCount) endPos = totalCount;
        queryOffset = totalCount - endPos;
        queryLimit = qMax(0, endPos - offset);
        if (queryOffset < 0) queryOffset = 0;
        if (queryLimit <= 0) return result;
    }

    QString orderDir = useReverse ? "DESC" : "ASC";
    if (orderDir != "ASC" && orderDir != "DESC") orderDir = "ASC";
    QString sql = QString(R"(
        SELECT id, task_id, subtask_id, file_path, file_name, file_extension, file_size,
               bytes_copied, progress, status, error_message,
               checksum, checksum_type, checksum_date,
               destination_path, created_date
        FROM file_records
        WHERE rowid IN (
            SELECT rowid FROM file_records
            WHERE task_id = :task_id AND subtask_id = :subtask_id
            ORDER BY file_name %1, rowid %1
            LIMIT :limit OFFSET :offset
        )
        ORDER BY file_name %1, rowid %1
    )").arg(orderDir);

    QSqlQuery query(targetDb);
    query.prepare(sql);
    query.bindValue(":task_id", taskId);
    query.bindValue(":subtask_id", subtaskId);
    query.bindValue(":limit", queryLimit);
    query.bindValue(":offset", queryOffset);

    if (!query.exec()) {
        qWarning() << "TaskRepository: Failed to query file records by subtask:"
                   << query.lastError().text();
        if (ok) *ok = false;
        return result;
    }

    while (query.next()) {
        result.append(fileRecordFromQuery(query));
    }

    if (useReverse && result.size() > 1) {
        std::reverse(result.begin(), result.end());
    }

    return result;
}

int TaskRepository::getPrimaryFileRecordCount(const QString& taskId)
{
    if (taskId.isEmpty()) return 0;

    QSqlDatabase targetDb = findDatabaseForTask(taskId);

    if (!targetDb.isValid() || !targetDb.isOpen()) {
        auto& sm = ShardManager::instance();
        QList<QSqlDatabase> databases = getDatabasesForCurrentThread();
        if (databases.isEmpty()) {
            auto& db = DatabaseManager::instance();
            if (!db.isConnected()) return 0;
            databases.append(db.getDatabase());
        }
        for (const QSqlDatabase& database : databases) {
            if (!database.isValid() || !database.isOpen()) continue;
            QSqlQuery countQuery(database);
            countQuery.prepare("SELECT COUNT(*) FROM file_records WHERE task_id = :task_id AND (subtask_id IS NULL OR subtask_id = '' OR subtask_id = '0')");
            countQuery.bindValue(":task_id", taskId);
            if (countQuery.exec() && countQuery.next() && countQuery.value(0).toInt() > 0) {
                targetDb = database;
                break;
            }
        }
    }

    if (!targetDb.isValid() || !targetDb.isOpen()) return 0;

    QSqlQuery query(targetDb);
    query.prepare("SELECT COUNT(*) FROM file_records WHERE task_id = :task_id AND (subtask_id IS NULL OR subtask_id = '' OR subtask_id = '0')");
    query.bindValue(":task_id", taskId);

    if (query.exec() && query.next()) {
        return query.value(0).toInt();
    }
    return 0;
}

QList<FileRecord> TaskRepository::getPrimaryFileRecordsPaginated(const QString& taskId, int offset, int limit, int totalCount,
                                                                   bool* ok)
{
    QList<FileRecord> result;
    if (taskId.isEmpty()) {
        if (ok) *ok = true;
        return result;
    }
    if (limit <= 0) {
        if (ok) *ok = true;
        return result;
    }
    if (offset < 0) offset = 0;
    
    if (ok) *ok = false;

    QSqlDatabase targetDb = findDatabaseForTask(taskId);

    if (!targetDb.isValid() || !targetDb.isOpen()) {
        auto& sm = ShardManager::instance();
        QList<QSqlDatabase> databases = getDatabasesForCurrentThread();
        if (databases.isEmpty()) {
            auto& db = DatabaseManager::instance();
            if (!db.isConnected()) return result;
            databases.append(db.getDatabase());
        }
        for (const QSqlDatabase& database : databases) {
            if (!database.isValid() || !database.isOpen()) continue;
            QSqlQuery countQuery(database);
            countQuery.prepare("SELECT COUNT(*) FROM file_records WHERE task_id = :task_id AND (subtask_id IS NULL OR subtask_id = '' OR subtask_id = '0')");
            countQuery.bindValue(":task_id", taskId);
            if (countQuery.exec() && countQuery.next() && countQuery.value(0).toInt() > 0) {
                targetDb = database;
                break;
            }
        }
    }

    if (!targetDb.isValid() || !targetDb.isOpen()) return result;

    if (totalCount <= 0) {
        QSqlQuery cntQ(targetDb);
        cntQ.prepare("SELECT COUNT(*) FROM file_records WHERE task_id = :task_id AND (subtask_id IS NULL OR subtask_id = '' OR subtask_id = '0')");
        cntQ.bindValue(":task_id", taskId);
        if (cntQ.exec() && cntQ.next()) {
            totalCount = cntQ.value(0).toInt();
        }
    } else if (offset > totalCount / 2) {
        
        
        QSqlQuery cntQ(targetDb);
        cntQ.prepare("SELECT COUNT(*) FROM file_records WHERE task_id = :task_id AND (subtask_id IS NULL OR subtask_id = '' OR subtask_id = '0')");
        cntQ.bindValue(":task_id", taskId);
        if (cntQ.exec() && cntQ.next()) {
            totalCount = cntQ.value(0).toInt();
        }
    }
    if (totalCount > 0 && offset >= totalCount) {
        if (ok) *ok = true;
        return result;
    }

    bool useReverse = (offset > totalCount / 2) && (qint64(totalCount) > qint64(limit) * 2);
    int queryOffset = offset;
    int queryLimit = limit;
    if (useReverse) {
        int endPos = clampedPageEnd(offset, limit, totalCount);
        if (endPos > totalCount) endPos = totalCount;
        queryOffset = totalCount - endPos;
        queryLimit = qMax(0, endPos - offset);
        if (queryOffset < 0) queryOffset = 0;
        if (queryLimit <= 0) {
            if (ok) *ok = true;
            return result;
        }
    }

    QString orderDir = useReverse ? "DESC" : "ASC";
    if (orderDir != "ASC" && orderDir != "DESC") orderDir = "ASC";
    QString sql = QString(R"(
        SELECT id, task_id, subtask_id, file_path, file_name, file_extension, file_size,
               bytes_copied, progress, status, error_message,
               checksum, checksum_type, checksum_date,
               destination_path, created_date
        FROM file_records
        WHERE rowid IN (
            SELECT rowid FROM file_records
            WHERE task_id = :task_id AND (subtask_id IS NULL OR subtask_id = '' OR subtask_id = '0')
            ORDER BY file_name %1, rowid %1
            LIMIT :limit OFFSET :offset
        )
        ORDER BY file_name %1, rowid %1
    )").arg(orderDir);

    QSqlQuery query(targetDb);
    query.prepare(sql);
    query.bindValue(":task_id", taskId);
    query.bindValue(":limit", queryLimit);
    query.bindValue(":offset", queryOffset);

    if (!query.exec()) {
        qWarning() << "TaskRepository: Failed to query primary file records:"
                   << query.lastError().text();
        return result;
    }

    if (ok) *ok = true;

    while (query.next()) {
        result.append(fileRecordFromQuery(query));
    }

    if (useReverse && result.size() > 1) {
        std::reverse(result.begin(), result.end());
    }

    return result;
}

QList<TaskRecord> TaskRepository::getAllVisibleTasks(bool* ok)
{
    QList<TaskRecord> result;

    
    auto& sm = ShardManager::instance();
    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();

    
    
    if (databases.isEmpty() && QThread::currentThread() == QCoreApplication::instance()->thread()) {
        databases = sm.getAllDatabases();
    }
    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            QString error = tr("Database not connected");
            qWarning() << "TaskRepository:" << error;
            emit errorOccurred(error);
            if (ok) *ok = false;
            return result;
        }
        databases.append(db.getDatabase());
    }

    QString sql = R"(
        SELECT id, name, source_path, destination_paths,
               enable_copy_phase, checksum_algorithm,
               skip_identical_files, keep_source_dir_name,
               parallel_copy, enable_notification,
               status, current_phase, progress,
               total_files, success_files, failed_files, skipped_files,
               total_bytes, copied_bytes, copy_duration_ms, avg_speed_mbps,
               created_at, started_at, completed_at,
               is_deleted, deleted_at,
               is_archived, archived_at,
               has_file_details, priority
        FROM tasks
        WHERE is_deleted = 0
          AND is_archived = 0
        ORDER BY julianday(created_at, 'utc') DESC
    )";

    QMap<QString, QVariant> bindings;
    result = queryAcrossShards(sql, bindings, databases, ok);

    
    std::sort(result.begin(), result.end(), [](const TaskRecord& a, const TaskRecord& b) {
        return a.createdAt > b.createdAt;
    });

    qDebug() << "TaskRepository: Loaded" << result.size() << "visible tasks (across" << databases.size() << "shards)";
    return result;
}

QList<TaskRecord> TaskRepository::getAllVisibleTasksPaged(int page, int pageSize, int& totalCount,
                                                           bool* queryOk)
{
    QList<TaskRecord> result;
    totalCount = 0;
    if (queryOk) *queryOk = true;

    if (page < 1 || pageSize < 1) return result;

    auto& sm = ShardManager::instance();
    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();

    
    if (databases.isEmpty() && QThread::currentThread() == QCoreApplication::instance()->thread()) {
        databases = sm.getAllDatabases();
    }
    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            if (queryOk) *queryOk = false;
            return result;
        }
        databases.append(db.getDatabase());
    }

    QString whereClause = "WHERE is_deleted = 0 AND is_archived = 0";

    
    QString countSql = QString("SELECT id FROM tasks %1").arg(whereClause);
    QSet<QString> uniqueIds;
    for (const QSqlDatabase& database : databases) {
        if (!database.isValid() || !database.isOpen()) {
            if (queryOk) *queryOk = false;
            qWarning() << "TaskRepository: Skipping invalid/closed shard in visible-task COUNT:"
                       << database.connectionName();
            continue;
        }
        QSqlQuery countQuery(database);
        if (countQuery.exec(countSql)) {
            while (countQuery.next()) {
                uniqueIds.insert(countQuery.value(0).toString());
            }
        } else {
            if (queryOk) *queryOk = false;
            qWarning() << "TaskRepository: Visible-task COUNT failed for shard"
                       << database.connectionName() << ":" << countQuery.lastError().text();
        }
    }
    totalCount = uniqueIds.size();

    if (totalCount == 0) return result;

    const qint64 requestedOffset = (qint64(page) - 1) * qint64(pageSize);
    if (requestedOffset >= totalCount) return result;
    const int offset = static_cast<int>(requestedOffset);

    
    if (databases.size() == 1) {
        const QSqlDatabase& database = databases.first();
        if (!database.isValid() || !database.isOpen()) {
            if (queryOk) *queryOk = false;
            qWarning() << "TaskRepository: getAllVisibleTasksPaged skipped invalid/closed database";
            return result;
        }

        
        
        
        if (offset >= totalCount) return result;

        bool useReverse = (offset > totalCount / 2) && (qint64(totalCount) > qint64(pageSize) * 2);
        int queryOffset = offset;
        int queryLimit = pageSize;
        
        
        
        QString orderDir = useReverse ? "ASC" : "DESC";

        if (useReverse) {
            int endPos = clampedPageEnd(offset, pageSize, totalCount);
            if (endPos > totalCount) endPos = totalCount;
            queryOffset = totalCount - endPos;
            queryLimit = endPos - offset;
            if (queryOffset < 0) queryOffset = 0;
        }

        QString dataSql = QString(
            "SELECT id, name, source_path, destination_paths, "
            "enable_copy_phase, checksum_algorithm, "
            "skip_identical_files, keep_source_dir_name, "
            "parallel_copy, enable_notification, "
            "status, current_phase, progress, "
            "total_files, success_files, failed_files, skipped_files, "
            "total_bytes, copied_bytes, copy_duration_ms, avg_speed_mbps, "
            "created_at, started_at, completed_at, "
            "is_deleted, deleted_at, "
            "is_archived, archived_at, "
            "has_file_details, priority "
            "FROM tasks %1 ORDER BY julianday(created_at, 'utc') %2, id %2 LIMIT :limit OFFSET :offset"
        ).arg(whereClause, orderDir);

        QSqlQuery query(database);
        if (!query.prepare(dataSql)) {
            if (queryOk) *queryOk = false;
            qWarning() << "TaskRepository: getAllVisibleTasksPaged data query prepare failed:"
                       << query.lastError().text();
            return result;
        }
        query.bindValue(":limit", queryLimit);
        query.bindValue(":offset", queryOffset);

        if (!query.exec()) {
            if (queryOk) *queryOk = false;
            qWarning() << "TaskRepository: getAllVisibleTasksPaged data query exec failed:"
                       << query.lastError().text();
            return result;
        }
        while (query.next()) {
            result.append(recordFromQuery(query));
        }

        if (useReverse && result.size() > 1) {
            std::reverse(result.begin(), result.end());
        }
        return result;
    }

    
    
    int fetchLimit = clampedPageEnd(offset, pageSize, totalCount);

    
    if (offset >= totalCount) {
        qDebug() << "TaskRepository: getAllVisibleTasksPaged offset" << offset
                 << "exceeds total count" << totalCount << ", returning empty for page" << page;
        return result;
    }

    QList<TaskRecord> allResults;

    
    QString dataSql = QString(
        "SELECT %1 FROM tasks %2 ORDER BY julianday(created_at, 'utc') DESC, id DESC LIMIT :limit"
    ).arg(TaskColumns::SELECT_ALL, whereClause);

    for (const QSqlDatabase& database : databases) {
        if (!database.isValid() || !database.isOpen()) {
            if (queryOk) *queryOk = false;
            qWarning() << "TaskRepository: Skipping invalid/closed shard in visible-task page query:"
                       << database.connectionName();
            continue;
        }

        QSqlQuery query(database);
        if (!query.prepare(dataSql)) {
            if (queryOk) *queryOk = false;
            qWarning() << "TaskRepository: Failed to prepare visible-task page query for shard"
                       << database.connectionName() << ":" << query.lastError().text();
            continue;
        }
        query.bindValue(":limit", fetchLimit);

        if (!query.exec()) {
            if (queryOk) *queryOk = false;
            qWarning() << "TaskRepository: Visible-task page query failed for shard"
                       << database.connectionName() << ":" << query.lastError().text();
            continue;
        }
        while (query.next()) {
            allResults.append(recordFromQuery(query));
        }
    }

    
    
    {
        QSet<QString> seenIds;
        auto it = std::remove_if(allResults.begin(), allResults.end(),
            [&seenIds](const TaskRecord& r) {
                if (seenIds.contains(r.id)) return true;
                seenIds.insert(r.id);
                return false;
            });
        allResults.erase(it, allResults.end());
    }

    
    int sortLimit = qMin(static_cast<int>(allResults.size()), offset + pageSize);
    if (sortLimit > 0) {
        std::partial_sort(allResults.begin(), allResults.begin() + sortLimit,
                          allResults.end(), [](const TaskRecord& a, const TaskRecord& b) {
            
            if (a.createdAt != b.createdAt) return a.createdAt > b.createdAt;
            return a.id > b.id;
        });
    }

    for (int i = offset; i < allResults.size() && i < offset + pageSize; ++i) {
        result.append(allResults[i]);
    }

    qDebug() << "TaskRepository: getAllVisibleTasksPaged total=" << totalCount << "page=" << page
             << "returned=" << result.size() << "(across" << databases.size() << "shards)";
    return result;
}

QList<TaskRecord> TaskRepository::getRecentVisibleTasks()
{
    
    QString sql = R"(
        SELECT id, name, source_path, destination_paths,
               enable_copy_phase, checksum_algorithm,
               skip_identical_files, keep_source_dir_name,
               parallel_copy, enable_notification,
               status, current_phase, progress,
               total_files, success_files, failed_files, skipped_files,
               total_bytes, copied_bytes, copy_duration_ms, avg_speed_mbps,
               created_at, started_at, completed_at,
               is_deleted, deleted_at,
               is_archived, archived_at,
               has_file_details, priority
        FROM tasks
        WHERE is_deleted = 0
          AND is_archived = 0
        ORDER BY julianday(created_at, 'utc') DESC
    )";

    QMap<QString, QVariant> bindings;

    
    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();
    
    
    
    if (databases.isEmpty() && QThread::currentThread() == QCoreApplication::instance()->thread()) {
        auto& sm = ShardManager::instance();
        databases = sm.getAllDatabases();
    }
    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            QString error = tr("Database not connected");
            qWarning() << "TaskRepository:" << error;
            emit errorOccurred(error);
            return QList<TaskRecord>();
        }
        databases.append(db.getDatabase());
    }
    
    QList<TaskRecord> result = queryAcrossShards(sql, bindings, databases);
    
    
    std::sort(result.begin(), result.end(), [](const TaskRecord& a, const TaskRecord& b) {
        return a.createdAt > b.createdAt;
    });
    
    qDebug() << "TaskRepository: Loaded" << result.size() << "visible tasks (not archived) across" << databases.size() << "shards";
    return result;
}

QList<TaskRecord> TaskRepository::getRecentVisibleTasksWithArchivedCount(int* archivedCount)
{
    
    QList<TaskRecord> result = getRecentVisibleTasks();
    
    
    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();
    
    if (databases.isEmpty() && QThread::currentThread() == QCoreApplication::instance()->thread()) {
        auto& sm = ShardManager::instance();
        databases = sm.getAllDatabases();
    }
    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (db.isConnected()) {
            databases.append(db.getDatabase());
        } else {
            qWarning() << "TaskRepository: Database not connected in getRecentVisibleTasksWithArchivedCount";
            emit errorOccurred(tr("Database not connected"));
        }
    }

    
    QSet<QString> archivedIds;
    for (QSqlDatabase database : databases) {
        if (!database.isValid() || !database.isOpen()) continue;
        QSqlQuery countQuery(database);
        countQuery.prepare("SELECT id FROM tasks WHERE is_deleted = 0 AND is_archived = 1");
        if (countQuery.exec()) {
            while (countQuery.next()) {
                archivedIds.insert(countQuery.value(0).toString());
            }
        } else {
            qWarning() << "TaskRepository: Failed to execute count query on shard"
                       << database.connectionName() << ":" << countQuery.lastError().text();
        }
    }
    int totalArchived = archivedIds.size();
    
    if (archivedCount) {
        *archivedCount = totalArchived;
    }
    
    qDebug() << "TaskRepository: Loaded" << result.size() << "visible tasks +"
             << totalArchived << "archived across" << databases.size() << "shards";
    return result;
}

QList<TaskRecord> TaskRepository::getArchivedTasks(bool* ok)
{
    
    QString sql = R"(
        SELECT id, name, source_path, destination_paths,
               enable_copy_phase, checksum_algorithm,
               skip_identical_files, keep_source_dir_name,
               parallel_copy, enable_notification,
               status, current_phase, progress,
               total_files, success_files, failed_files, skipped_files,
               total_bytes, copied_bytes, copy_duration_ms, avg_speed_mbps,
               created_at, started_at, completed_at,
               is_deleted, deleted_at,
               is_archived, archived_at,
               has_file_details, priority
        FROM tasks
        WHERE is_deleted = 0
          AND is_archived = 1
        ORDER BY julianday(created_at, 'utc') DESC
    )";
    
    QMap<QString, QVariant> bindings;
    
    
    auto& sm = ShardManager::instance();
    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();

    
    
    if (databases.isEmpty() && QThread::currentThread() == QCoreApplication::instance()->thread()) {
        databases = sm.getAllDatabases();
    }
    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            QString error = tr("Database not connected");
            qWarning() << "TaskRepository:" << error;
            emit errorOccurred(error);
            if (ok) *ok = false;
            return QList<TaskRecord>();
        }
        databases.append(db.getDatabase());
    }
    
    QList<TaskRecord> result = queryAcrossShards(sql, bindings, databases, ok);
    
    
    std::sort(result.begin(), result.end(), [](const TaskRecord& a, const TaskRecord& b) {
        return a.createdAt > b.createdAt;
    });
    
    qDebug() << "TaskRepository: Loaded" << result.size() << "archived tasks across" << databases.size() << "shards";
    return result;
}

int TaskRepository::getArchivedTaskCount()
{
    
    QString sql = R"(
        SELECT COUNT(*) FROM tasks
        WHERE is_deleted = 0
          AND is_archived = 1
    )";
    
    QMap<QString, QVariant> bindings;
    
    
    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();

    
    if (databases.isEmpty() && QThread::currentThread() == QCoreApplication::instance()->thread()) {
        auto& sm = ShardManager::instance();
        databases = sm.getAllDatabases();
    }

    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            QString error = tr("Database not connected");
            qWarning() << "TaskRepository:" << error;
            emit errorOccurred(error);
            return 0;
        }
        databases.append(db.getDatabase());
    }
    
    int count = countAcrossShards(sql, bindings, databases);
    qDebug() << "TaskRepository: Found" << count << "archived tasks across" << databases.size() << "shards";
    return count;
}

QList<TaskRecord> TaskRepository::getTasksByDateRange(const QDateTime& start, const QDateTime& end)
{
    QList<TaskRecord> result;
    
    
    if (!start.isValid() || !end.isValid()) {
        QString error = tr("Invalid date range: start or end date is invalid");
        qWarning() << "TaskRepository:" << error;
        emit errorOccurred(error);
        return result;
    }

    if (start > end) {
        QString error = tr("Invalid date range: start date is after end date");
        qWarning() << "TaskRepository:" << error;
        emit errorOccurred(error);
        return result;
    }

    auto& sm = ShardManager::instance();
    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();

    if (databases.isEmpty()) {
        databases = sm.getAllDatabases();
    }
    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            QString error = tr("Database not connected");
            qWarning() << "TaskRepository:" << error;
            emit errorOccurred(error);
            return result;
        }
        databases.append(db.getDatabase());
    }

    
    
    QString sql = R"(
        SELECT id, name, source_path, destination_paths,
               enable_copy_phase, checksum_algorithm,
               skip_identical_files, keep_source_dir_name,
               parallel_copy, enable_notification,
               status, current_phase, progress,
               total_files, success_files, failed_files, skipped_files,
               total_bytes, copied_bytes, copy_duration_ms, avg_speed_mbps,
               created_at, started_at, completed_at,
               is_deleted, deleted_at,
               is_archived, archived_at,
               has_file_details, priority
        FROM tasks
        WHERE is_deleted = 0
          AND is_archived = 0
          AND julianday(created_at, 'utc') >= julianday(:start_date, 'utc')
          AND julianday(created_at, 'utc') <= julianday(:end_date, 'utc')
        ORDER BY julianday(created_at, 'utc') DESC
    )";

    QMap<QString, QVariant> bindings;
    
    
    bindings[":start_date"] = start.toString(Qt::ISODateWithMs);
    bindings[":end_date"] = end.toString(Qt::ISODateWithMs);

    result = queryAcrossShards(sql, bindings, databases);

    
    std::sort(result.begin(), result.end(), [](const TaskRecord& a, const TaskRecord& b) {
        return a.createdAt > b.createdAt;
    });

    qDebug() << "TaskRepository: Found" << result.size() << "tasks in date range" 
             << start.toString(Qt::ISODate) << "to" << end.toString(Qt::ISODate)
             << "(across" << databases.size() << "shards)";
    return result;
}

QList<TaskRecord> TaskRepository::getTasksByStatus(Task::Status status, bool includeArchived)
{
    QList<TaskRecord> result;
    
    auto& sm = ShardManager::instance();
    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();

    if (databases.isEmpty()) {
        databases = sm.getAllDatabases();
    }
    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            QString error = tr("Database not connected");
            qWarning() << "TaskRepository:" << error;
            emit errorOccurred(error);
            return result;
        }
        databases.append(db.getDatabase());
    }

    
    
    
    QString sql = R"(
        SELECT id, name, source_path, destination_paths,
               enable_copy_phase, checksum_algorithm,
               skip_identical_files, keep_source_dir_name,
               parallel_copy, enable_notification,
               status, current_phase, progress,
               total_files, success_files, failed_files, skipped_files,
               total_bytes, copied_bytes, copy_duration_ms, avg_speed_mbps,
               created_at, started_at, completed_at,
               is_deleted, deleted_at,
               is_archived, archived_at,
               has_file_details, priority
        FROM tasks
        WHERE is_deleted = 0
          AND (:include_archived = 1 OR is_archived = 0)
          AND status = :status
        ORDER BY julianday(created_at, 'utc') DESC
    )";

    QMap<QString, QVariant> bindings;
    bindings[":status"] = static_cast<int>(status);
    bindings[":include_archived"] = includeArchived ? 1 : 0;

    result = queryAcrossShards(sql, bindings, databases);

    
    std::sort(result.begin(), result.end(), [](const TaskRecord& a, const TaskRecord& b) {
        return a.createdAt > b.createdAt;
    });

    qDebug() << "TaskRepository: Found" << result.size() << "tasks with status" << static_cast<int>(status)
             << "(across" << databases.size() << "shards)";
    return result;
}

QList<TaskRecord> TaskRepository::searchTasksByName(const QString& keyword)
{
    QList<TaskRecord> result;
    
    
    if (keyword.isEmpty()) {
        qDebug() << "TaskRepository: Empty search keyword, returning empty result";
        return result;
    }

    auto& sm = ShardManager::instance();
    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();

    if (databases.isEmpty()) {
        databases = sm.getAllDatabases();
    }
    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            QString error = tr("Database not connected");
            qWarning() << "TaskRepository:" << error;
            emit errorOccurred(error);
            return result;
        }
        databases.append(db.getDatabase());
    }

    
    
    
    
    QString sql = R"(
        SELECT id, name, source_path, destination_paths,
               enable_copy_phase, checksum_algorithm,
               skip_identical_files, keep_source_dir_name,
               parallel_copy, enable_notification,
               status, current_phase, progress,
               total_files, success_files, failed_files, skipped_files,
               total_bytes, copied_bytes, copy_duration_ms, avg_speed_mbps,
               created_at, started_at, completed_at,
               is_deleted, deleted_at,
               is_archived, archived_at,
               has_file_details, priority
        FROM tasks
        WHERE is_deleted = 0
          AND is_archived = 0
          AND name LIKE :keyword ESCAPE '\'
        ORDER BY julianday(created_at, 'utc') DESC
        LIMIT :max_results
    )";

    QMap<QString, QVariant> bindings;
    bindings[":keyword"] = QString("%%1%").arg(escapeLikeWildcards(keyword));
    bindings[":max_results"] = MAX_SEARCH_RESULTS;

    result = queryAcrossShards(sql, bindings, databases);

    
    std::sort(result.begin(), result.end(), [](const TaskRecord& a, const TaskRecord& b) {
        return a.createdAt > b.createdAt;
    });

    qDebug() << "TaskRepository: Found" << result.size() << "tasks matching keyword:" << keyword
             << "(across" << databases.size() << "shards)";
    return result;
}

QList<FileQueryResult> TaskRepository::searchFilesPaged(const FileQueryParams& params, int& totalCount)
{
    totalCount = 0;

    auto& sm = ShardManager::instance();
    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();

    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            qWarning() << "TaskRepository: Database not connected";
            totalCount = -1;
            return {};
        }
        databases.append(db.getDatabase());
    }

    return searchFilesPaged(params, totalCount, databases);
}

QList<FileQueryResult> TaskRepository::searchFilesPaged(const FileQueryParams& params, int& totalCount,
                                                        const QList<QSqlDatabase>& databases,
                                                        QList<int>* outShardCounts,
                                                        std::function<void(int, int)> progressCallback,
                                                        std::atomic<bool>* cancelFlag)
{
    QList<FileQueryResult> result;
    totalCount = 0;

    if (databases.isEmpty()) {
        totalCount = -1;
        return result;
    }

    bool queryComplete = true;
    struct QueryFailureGuard {
        int& totalCount;
        bool& queryComplete;
        ~QueryFailureGuard() {
            if (!queryComplete) totalCount = -1;
        }
    } queryFailureGuard{totalCount, queryComplete};

    auto buildExtCondition = [&](const QString& tableAlias = "f") -> QString {
        if (params.fileExtensions.isEmpty() && !params.fileExtensionHasOther) return QString();
        static constexpr int MAX_EXT_PLACEHOLDERS = 400;
        QStringList extParts;
        if (!params.fileExtensions.isEmpty()) {
            int extCount = qMin(params.fileExtensions.size(), MAX_EXT_PLACEHOLDERS);
            QStringList placeholders;
            for (int i = 0; i < extCount; ++i) {
                placeholders.append(QString(":ext_%1").arg(i));
            }
            extParts.append(QString("LOWER(%1.file_extension) IN (%2)").arg(tableAlias, placeholders.join(", ")));
        }
        if (params.fileExtensionHasOther) {
            int remainingSlots = MAX_EXT_PLACEHOLDERS - qMin(params.fileExtensions.size(), MAX_EXT_PLACEHOLDERS);
            int excCount = qMin(params.fileExtensionExcludeList.size(), remainingSlots);
            QStringList excPlaceholders;
            for (int i = 0; i < excCount; ++i) {
                excPlaceholders.append(QString(":exc_%1").arg(i));
            }
            
            
            extParts.append(QString("LOWER(%1.file_extension) NOT IN (%2) OR %1.file_extension IS NULL")
                                .arg(tableAlias, excPlaceholders.join(", ")));
        }
        if (extParts.isEmpty()) return QString();
        if (extParts.size() == 1) return extParts[0];
        return "(" + extParts.join(" OR ") + ")";
    };

    auto bindExtParams = [&](QSqlQuery& query) {
        static constexpr int MAX_EXT_BIND = 400;
        int extCount = qMin(params.fileExtensions.size(), MAX_EXT_BIND);
        for (int i = 0; i < extCount; ++i) {
            query.bindValue(QString(":ext_%1").arg(i), params.fileExtensions[i].toLower());
        }
        int remainingSlots = MAX_EXT_BIND - extCount;
        int excCount = qMin(params.fileExtensionExcludeList.size(), remainingSlots);
        for (int i = 0; i < excCount; ++i) {
            query.bindValue(QString(":exc_%1").arg(i), params.fileExtensionExcludeList[i].toLower());
        }
    };

    
    QStringList conditions;
    if (!params.fileNamePattern.isEmpty()) {
        conditions.append("f.file_name LIKE :file_name_pattern ESCAPE '\\'");
    }
    {
        QString extCond = buildExtCondition();
        if (!extCond.isEmpty()) conditions.append(extCond);
    }
    if (params.dateStart.isValid()) {
        conditions.append("julianday(t.created_at, 'utc') >= julianday(:date_start, 'utc')");
    }
    if (params.dateEnd.isValid()) {
        conditions.append("julianday(t.created_at, 'utc') <= julianday(:date_end, 'utc')");
    }
    if (params.sizeMin >= 0) {
        conditions.append("f.file_size >= :size_min");
    }
    if (params.sizeMax >= 0) {
        conditions.append("f.file_size <= :size_max");
    }

    
    const QString primarySubtaskFilter = "(f.subtask_id IS NULL OR f.subtask_id = '' OR f.subtask_id = '0')";

    QString whereClause = "WHERE t.is_deleted = 0 AND t.is_archived = 0 AND " + primarySubtaskFilter;
    if (!conditions.isEmpty()) {
        whereClause += " AND " + conditions.join(" AND ");
    }

    
    auto bindParams = [&](QSqlQuery& query) {
        if (!params.fileNamePattern.isEmpty()) {
            query.bindValue(":file_name_pattern", QString("%%1%").arg(escapeLikeWildcards(params.fileNamePattern)));
        }
        bindExtParams(query);
        if (params.dateStart.isValid()) {
            query.bindValue(":date_start", params.dateStart.toString(Qt::ISODateWithMs));
        }
        if (params.dateEnd.isValid()) {
            query.bindValue(":date_end", params.dateEnd.toString(Qt::ISODateWithMs));
        }
        if (params.sizeMin >= 0) {
            query.bindValue(":size_min", params.sizeMin);
        }
        if (params.sizeMax >= 0) {
            query.bindValue(":size_max", params.sizeMax);
        }
    };

    
    int totalShards = databases.size();
    int lastReportedPermille = 0;
    auto reportProgressPermille = [&](int permille) {
        if (permille > lastReportedPermille) {
            lastReportedPermille = permille;
            if (progressCallback) progressCallback(permille, 1000);
        }
    };

    
    
    QList<bool> shardHasData(databases.size(), true);  
    QList<QList<QString>> shardTaskIds(databases.size());  
    bool useInClause = false;  

    if (params.dateStart.isValid() || params.dateEnd.isValid()) {
        useInClause = true;
        QString preFetchSql = "SELECT id FROM tasks WHERE is_deleted = 0 AND is_archived = 0";
        if (params.dateStart.isValid()) preFetchSql += " AND julianday(created_at, 'utc') >= julianday(:date_start, 'utc')";
        if (params.dateEnd.isValid()) preFetchSql += " AND julianday(created_at, 'utc') <= julianday(:date_end, 'utc')";

        for (int si = 0; si < databases.size(); ++si) {
            const QSqlDatabase& db = databases[si];
            if (!db.isValid() || !db.isOpen()) {
                queryComplete = false;
                shardHasData[si] = false;
                continue;
            }
            QSqlQuery preFetch(db);
            preFetch.prepare(preFetchSql);
            if (params.dateStart.isValid())
                preFetch.bindValue(":date_start", params.dateStart.toString(Qt::ISODateWithMs));
            if (params.dateEnd.isValid())
                preFetch.bindValue(":date_end", params.dateEnd.toString(Qt::ISODateWithMs));
            if (preFetch.exec()) {
                while (preFetch.next()) {
                    shardTaskIds[si].append(preFetch.value(0).toString());
                }
                shardHasData[si] = !shardTaskIds[si].isEmpty();
            } else {
                queryComplete = false;
            }
            if (cancelFlag && cancelFlag->load()) return result;
        }
    }

    
    QList<int> shardCounts;
    
    
    const qint64 requestedFileOffset = (qint64(params.page) - 1) * qint64(params.pageSize);
    if (params.cachedTotalCount >= 0 && params.shardCounts.size() == databases.size()
        && requestedFileOffset < params.cachedTotalCount) {
        
        totalCount = params.cachedTotalCount;
        shardCounts = params.shardCounts;
        reportProgressPermille(500);  
    } else {
        
        QStringList fileConditions;
        fileConditions.append(primarySubtaskFilter);
        if (!params.fileNamePattern.isEmpty()) {
            fileConditions.append("f.file_name LIKE :file_name_pattern ESCAPE '\\'");
        }
        {
            QString extCond = buildExtCondition();
            if (!extCond.isEmpty()) fileConditions.append(extCond);
        }
        if (params.sizeMin >= 0) {
            fileConditions.append("f.file_size >= :size_min");
        }
        if (params.sizeMax >= 0) {
            fileConditions.append("f.file_size <= :size_max");
        }

        for (int si = 0; si < databases.size(); ++si) {
            const QSqlDatabase& database = databases[si];
            if (!database.isValid() || !database.isOpen()) {
                queryComplete = false;
                shardCounts.append(0);
                reportProgressPermille((int)(500.0 * (si + 1) / totalShards));
                continue;
            }
            if (!shardHasData[si]) {
                shardCounts.append(0);
                reportProgressPermille((int)(500.0 * (si + 1) / totalShards));
                continue;
            }

            int cnt = 0;

            
            if (useInClause && !shardTaskIds[si].isEmpty()) {
                
                QStringList tidPlaceholders;
                for (int ti = 0; ti < shardTaskIds[si].size(); ++ti) {
                    tidPlaceholders.append(QString(":tid_%1").arg(ti));
                }
                QString inClause = tidPlaceholders.join(", ");

                
                const int batchSize = 500;
                if (shardTaskIds[si].size() <= batchSize) {
                    QString countSql = QString(
                        "SELECT COUNT(*) FROM file_records f "
                        "WHERE f.task_id IN (%1)%2"
                    ).arg(inClause, fileConditions.isEmpty() ? "" : (" AND " + fileConditions.join(" AND ")));

                    QSqlQuery countQuery(database);
                    countQuery.prepare(countSql);
                    
                    if (!params.fileNamePattern.isEmpty()) {
                        countQuery.bindValue(":file_name_pattern", QString("%%1%").arg(escapeLikeWildcards(params.fileNamePattern)));
                    }
                    bindExtParams(countQuery);
                    if (params.sizeMin >= 0) countQuery.bindValue(":size_min", params.sizeMin);
                    if (params.sizeMax >= 0) countQuery.bindValue(":size_max", params.sizeMax);
                    
                    for (int ti = 0; ti < shardTaskIds[si].size(); ++ti) {
                        countQuery.bindValue(QString(":tid_%1").arg(ti), shardTaskIds[si][ti]);
                    }
                    if (countQuery.exec() && countQuery.next()) {
                        cnt = countQuery.value(0).toInt();
                    } else {
                        queryComplete = false;
                    }
                } else {
                    
                    for (int batchStart = 0; batchStart < shardTaskIds[si].size(); batchStart += batchSize) {
                        int batchEnd = qMin(batchStart + batchSize, shardTaskIds[si].size());
                        QStringList batchPlaceholders;
                        for (int ti = batchStart; ti < batchEnd; ++ti) {
                            batchPlaceholders.append(QString(":tid_%1").arg(ti - batchStart));
                        }
                        QString batchInClause = batchPlaceholders.join(", ");
                        QString countSql = QString(
                            "SELECT COUNT(*) FROM file_records f "
                            "WHERE f.task_id IN (%1)%2"
                        ).arg(batchInClause, fileConditions.isEmpty() ? "" : (" AND " + fileConditions.join(" AND ")));

                        QSqlQuery countQuery(database);
                        countQuery.prepare(countSql);
                        if (!params.fileNamePattern.isEmpty()) {
                            countQuery.bindValue(":file_name_pattern", QString("%%1%").arg(escapeLikeWildcards(params.fileNamePattern)));
                        }
                        bindExtParams(countQuery);
                        if (params.sizeMin >= 0) countQuery.bindValue(":size_min", params.sizeMin);
                        if (params.sizeMax >= 0) countQuery.bindValue(":size_max", params.sizeMax);
                        for (int ti = batchStart; ti < batchEnd; ++ti) {
                            countQuery.bindValue(QString(":tid_%1").arg(ti - batchStart), shardTaskIds[si][ti]);
                        }
                        if (countQuery.exec() && countQuery.next()) {
                            cnt += countQuery.value(0).toInt();
                        } else {
                            queryComplete = false;
                        }
                    }
                }
            } else {
                
                QStringList taskConditions;
                taskConditions.append("t.is_deleted = 0");
                taskConditions.append("t.is_archived = 0");
                if (params.dateStart.isValid()) {
                    taskConditions.append("julianday(t.created_at, 'utc') >= julianday(:date_start, 'utc')");
                }
                if (params.dateEnd.isValid()) {
                    taskConditions.append("julianday(t.created_at, 'utc') <= julianday(:date_end, 'utc')");
                }
                QString taskWhereClause = taskConditions.join(" AND ");
                QString fileWhereClause = fileConditions.isEmpty() ? "" : (" AND " + fileConditions.join(" AND "));

                QString countSql = QString(
                    "SELECT COUNT(*) FROM file_records f "
                    "WHERE EXISTS (SELECT 1 FROM tasks t WHERE t.id = f.task_id AND %1)%2"
                ).arg(taskWhereClause, fileWhereClause);

                QSqlQuery countQuery(database);
                countQuery.prepare(countSql);
                bindParams(countQuery);
                if (countQuery.exec() && countQuery.next()) {
                    cnt = countQuery.value(0).toInt();
                } else {
                    queryComplete = false;
                }
            }

            shardCounts.append(cnt);
            totalCount += cnt;
            reportProgressPermille((int)(500.0 * (si + 1) / totalShards));
            if (cancelFlag && cancelFlag->load()) {
                if (outShardCounts) *outShardCounts = shardCounts;
                return result;
            }
        }
    }

    
    if (outShardCounts) {
        *outShardCounts = shardCounts;
    }

    if (cancelFlag && cancelFlag->load()) return result;

    
    const qint64 requestedOffset = (params.page >= 1 && params.pageSize > 0)
        ? (qint64(params.page) - 1) * qint64(params.pageSize) : 0;
    if (requestedOffset >= totalCount) return result;
    const int offset = static_cast<int>(requestedOffset);
    int limit = qMin((params.pageSize > 0) ? params.pageSize : totalCount,
                     MAX_FILE_SEARCH_RESULTS);

    
    
    if (offset >= totalCount) return result;

    
    if (databases.size() == 1) {
        const QSqlDatabase& database = databases.first();
        if (!database.isValid() || !database.isOpen()) {
            queryComplete = false;
            return result;
        }

        bool useReverse = (offset > totalCount / 2) && (qint64(totalCount) > qint64(limit) * 2);
        int queryOffset = offset;
        int queryLimit = limit;
        if (useReverse) {
            int endPos = clampedPageEnd(offset, limit, totalCount);
            if (endPos > totalCount) endPos = totalCount;
            queryOffset = totalCount - endPos;
            queryLimit = endPos - offset;
            if (queryOffset < 0) queryOffset = 0;
        }
        QString orderDir = useReverse ? "DESC" : "ASC";
        if (orderDir != "ASC" && orderDir != "DESC") orderDir = "ASC";

        QString dataSql = QString(
            "SELECT f.id, f.task_id, f.subtask_id, f.file_path, f.file_name, f.file_extension, f.file_size, "
            "f.bytes_copied, f.progress, f.status, f.error_message, "
            "f.checksum, f.checksum_type, f.checksum_date, "
            "f.destination_path, f.created_date, "
            "t.name AS task_name, t.created_at AS task_created_at "
            "FROM file_records f INNER JOIN tasks t ON f.task_id = t.id %1 "
            "ORDER BY f.file_name %2, f.task_id %2, f.id %2 LIMIT :limit OFFSET :offset").arg(whereClause, orderDir);

        QSqlQuery query(database);
        query.prepare(dataSql);
        bindParams(query);
        query.bindValue(":limit", queryLimit);
        query.bindValue(":offset", queryOffset);

        if (query.exec()) {
            while (query.next()) {
                if (cancelFlag && cancelFlag->load()) break;
                FileQueryResult queryResult;
                queryResult.fileRecord = fileRecordFromQuery(query);
                queryResult.taskName = query.value("task_name").toString();
                QString taskCreatedAtStr = query.value("task_created_at").toString();
                if (!taskCreatedAtStr.isEmpty()) {
                    queryResult.taskCreatedAt = QDateTime::fromString(taskCreatedAtStr, Qt::ISODate);
                }
                result.append(queryResult);
            }
        } else {
            queryComplete = false;
        }
        if (useReverse && result.size() > 1) {
            std::reverse(result.begin(), result.end());
        }
        reportProgressPermille(1000);
        return result;
    }

    
    
    if (offset >= MAX_FILE_SEARCH_RESULTS) {
        qWarning() << "TaskRepository: searchFilesPaged offset" << offset
                   << "exceeds merge cap" << MAX_FILE_SEARCH_RESULTS;
        queryComplete = false;
        reportProgressPermille(1000);
        return result;
    }

    
    int fetchLimit = qMin(offset + limit, MAX_FILE_SEARCH_RESULTS);

    if (offset >= totalCount) {
        qDebug() << "TaskRepository: searchFilesPaged offset" << offset
                 << "exceeds total count" << totalCount << ", returning empty for page" << params.page;
        reportProgressPermille(1000);
        return result;
    }

    QList<FileQueryResult> allResults;

    
    
    

    
    int nonEmptyShards = 0;
    for (int si = 0; si < databases.size(); ++si) {
        int sc = (si < shardCounts.size()) ? shardCounts[si] : 0;
        if (sc > 0) nonEmptyShards++;
    }

    
    if (nonEmptyShards == 1) {
        for (int si = 0; si < databases.size(); ++si) {
            int shardCount = (si < shardCounts.size()) ? shardCounts[si] : 0;
            if (shardCount == 0) continue;
            if (offset >= shardCount) continue;  

            const QSqlDatabase& database = databases[si];
            if (!database.isValid() || !database.isOpen()) {
                queryComplete = false;
                continue;
            }

            bool useReverse = (offset > shardCount / 2) && (qint64(shardCount) > qint64(limit) * 2);
            int queryOffset = offset;
            int queryLimit = limit;
            if (useReverse) {
                int endPos = clampedPageEnd(offset, limit, shardCount);
                if (endPos > shardCount) endPos = shardCount;
                queryOffset = shardCount - endPos;
                queryLimit = endPos - offset;
                if (queryOffset < 0) queryOffset = 0;
            }
            QString orderDir = useReverse ? "DESC" : "ASC";
            if (orderDir != "ASC" && orderDir != "DESC") orderDir = "ASC";

            QString dataSql = QString(
                "SELECT f.id, f.task_id, f.subtask_id, f.file_path, f.file_name, f.file_extension, f.file_size, "
                "f.bytes_copied, f.progress, f.status, f.error_message, "
                "f.checksum, f.checksum_type, f.checksum_date, "
                "f.destination_path, f.created_date, "
                "t.name AS task_name, t.created_at AS task_created_at "
                "FROM file_records f INNER JOIN tasks t ON f.task_id = t.id %1 "
                "ORDER BY f.file_name %2, f.task_id %2, f.id %2 LIMIT :limit OFFSET :offset").arg(whereClause, orderDir);

            QSqlQuery query(database);
            query.prepare(dataSql);
            bindParams(query);
            query.bindValue(":limit", queryLimit);
            query.bindValue(":offset", queryOffset);

            if (query.exec()) {
                while (query.next()) {
                    if (cancelFlag && cancelFlag->load()) break;
                    FileQueryResult queryResult;
                    queryResult.fileRecord = fileRecordFromQuery(query);
                    queryResult.taskName = query.value("task_name").toString();
                    QString taskCreatedAtStr = query.value("task_created_at").toString();
                    if (!taskCreatedAtStr.isEmpty()) {
                        queryResult.taskCreatedAt = QDateTime::fromString(taskCreatedAtStr, Qt::ISODate);
                    }
                    result.append(queryResult);
                }
            } else {
                queryComplete = false;
            }
            if (useReverse && result.size() > 1) {
                std::reverse(result.begin(), result.end());
            }
            break;
        }

        qDebug() << "TaskRepository: searchFilesPaged total=" << totalCount << "page=" << params.page
                 << "returned=" << result.size() << "(single non-empty shard optimization)";
        reportProgressPermille(1000);
        return result;
    }

    
    
    
    
    
    auto comparator = [](const FileQueryResult& a, const FileQueryResult& b) {
        if (a.fileRecord.fileName != b.fileRecord.fileName)
            return a.fileRecord.fileName < b.fileRecord.fileName;
        if (a.fileRecord.taskId != b.fileRecord.taskId)
            return a.fileRecord.taskId < b.fileRecord.taskId;
        return a.fileRecord.id < b.fileRecord.id;
    };

    
    
    

    for (int si = 0; si < databases.size(); ++si) {
        const QSqlDatabase& database = databases[si];
        if (!database.isValid() || !database.isOpen()) {
            queryComplete = false;
            continue;
        }

        int shardCount = (si < shardCounts.size()) ? shardCounts[si] : 0;
        if (shardCount == 0) {
            continue;
        }

        
        int shardFetchLimit = qMin(fetchLimit, shardCount);

        
        QList<FileQueryResult> shardResults;

        QString dataSql;
        QSqlQuery query(database);

        
        if (useInClause && !shardTaskIds[si].isEmpty()) {
            const int batchSize = 500;
            
            if (shardTaskIds[si].size() <= batchSize) {
                QStringList tidPlaceholders;
                for (int ti = 0; ti < shardTaskIds[si].size(); ++ti) {
                    tidPlaceholders.append(QString(":tid_%1").arg(ti));
                }
                QString inClause = tidPlaceholders.join(", ");

                
                QStringList fileConds;
                fileConds.append(primarySubtaskFilter);
                if (!params.fileNamePattern.isEmpty()) {
                    fileConds.append("f.file_name LIKE :file_name_pattern ESCAPE '\\'");
                }
                {
                    QString extCond = buildExtCondition();
                    if (!extCond.isEmpty()) fileConds.append(extCond);
                }
                if (params.sizeMin >= 0) {
                    fileConds.append("f.file_size >= :size_min");
                }
                if (params.sizeMax >= 0) {
                    fileConds.append("f.file_size <= :size_max");
                }
                QString fileWhere = fileConds.isEmpty() ? "" : (" AND " + fileConds.join(" AND "));

                
                dataSql = QString(
                    "SELECT f.id, f.task_id, f.subtask_id, f.file_path, f.file_name, f.file_extension, f.file_size, "
                    "f.bytes_copied, f.progress, f.status, f.error_message, "
                    "f.checksum, f.checksum_type, f.checksum_date, "
                    "f.destination_path, f.created_date, "
                    "(SELECT t2.name FROM tasks t2 WHERE t2.id = f.task_id) AS task_name, "
                    "(SELECT t2.created_at FROM tasks t2 WHERE t2.id = f.task_id) AS task_created_at "
                    "FROM file_records f "
                    "WHERE f.task_id IN (%1)%2 "
                    "ORDER BY f.file_name ASC, f.task_id ASC, f.id ASC LIMIT :limit").arg(inClause, fileWhere);

                query.prepare(dataSql);
                
                if (!params.fileNamePattern.isEmpty()) {
                    query.bindValue(":file_name_pattern", QString("%%1%").arg(escapeLikeWildcards(params.fileNamePattern)));
                }
                bindExtParams(query);
                if (params.sizeMin >= 0) query.bindValue(":size_min", params.sizeMin);
                if (params.sizeMax >= 0) query.bindValue(":size_max", params.sizeMax);
                
                for (int ti = 0; ti < shardTaskIds[si].size(); ++ti) {
                    query.bindValue(QString(":tid_%1").arg(ti), shardTaskIds[si][ti]);
                }
                query.bindValue(":limit", shardFetchLimit);

                if (query.exec()) {
                    while (query.next()) {
                        FileQueryResult queryResult;
                        queryResult.fileRecord = fileRecordFromQuery(query);
                        queryResult.taskName = query.value("task_name").toString();
                        QString taskCreatedAtStr = query.value("task_created_at").toString();
                        if (!taskCreatedAtStr.isEmpty()) {
                            queryResult.taskCreatedAt = QDateTime::fromString(taskCreatedAtStr, Qt::ISODate);
                        }
                        shardResults.append(queryResult);
                    }
                } else {
                    queryComplete = false;
                }
            } else {
                
                for (int batchStart = 0; batchStart < shardTaskIds[si].size(); batchStart += batchSize) {
                    int batchEnd = qMin(batchStart + batchSize, shardTaskIds[si].size());
                    QStringList batchPlaceholders;
                    for (int ti = batchStart; ti < batchEnd; ++ti) {
                        batchPlaceholders.append(QString(":tid_%1").arg(ti - batchStart));
                    }
                    QString batchInClause = batchPlaceholders.join(", ");

                    QStringList fileConds;
                    fileConds.append(primarySubtaskFilter);
                    if (!params.fileNamePattern.isEmpty()) {
                        fileConds.append("f.file_name LIKE :file_name_pattern ESCAPE '\\'");
                    }
                    {
                        QString extCond = buildExtCondition();
                        if (!extCond.isEmpty()) fileConds.append(extCond);
                    }
                    if (params.sizeMin >= 0) {
                        fileConds.append("f.file_size >= :size_min");
                    }
                    if (params.sizeMax >= 0) {
                        fileConds.append("f.file_size <= :size_max");
                    }
                    QString fileWhere = fileConds.isEmpty() ? "" : (" AND " + fileConds.join(" AND "));

                    dataSql = QString(
                        "SELECT f.id, f.task_id, f.subtask_id, f.file_path, f.file_name, f.file_extension, f.file_size, "
                        "f.bytes_copied, f.progress, f.status, f.error_message, "
                        "f.checksum, f.checksum_type, f.checksum_date, "
                        "f.destination_path, f.created_date, "
                        "(SELECT t2.name FROM tasks t2 WHERE t2.id = f.task_id) AS task_name, "
                        "(SELECT t2.created_at FROM tasks t2 WHERE t2.id = f.task_id) AS task_created_at "
                        "FROM file_records f "
                        "WHERE f.task_id IN (%1)%2 "
                        "ORDER BY f.file_name ASC, f.task_id ASC, f.id ASC LIMIT :limit").arg(batchInClause, fileWhere);

                    QSqlQuery batchQuery(database);
                    batchQuery.prepare(dataSql);
                    if (!params.fileNamePattern.isEmpty()) {
                        batchQuery.bindValue(":file_name_pattern", QString("%%1%").arg(escapeLikeWildcards(params.fileNamePattern)));
                    }
                    bindExtParams(batchQuery);
                    if (params.sizeMin >= 0) batchQuery.bindValue(":size_min", params.sizeMin);
                    if (params.sizeMax >= 0) batchQuery.bindValue(":size_max", params.sizeMax);
                    for (int ti = batchStart; ti < batchEnd; ++ti) {
                        batchQuery.bindValue(QString(":tid_%1").arg(ti - batchStart), shardTaskIds[si][ti]);
                    }
                    batchQuery.bindValue(":limit", shardFetchLimit);

                    if (batchQuery.exec()) {
                        while (batchQuery.next()) {
                            FileQueryResult queryResult;
                            queryResult.fileRecord = fileRecordFromQuery(batchQuery);
                            queryResult.taskName = batchQuery.value("task_name").toString();
                            QString taskCreatedAtStr = batchQuery.value("task_created_at").toString();
                            if (!taskCreatedAtStr.isEmpty()) {
                                queryResult.taskCreatedAt = QDateTime::fromString(taskCreatedAtStr, Qt::ISODate);
                            }
                            shardResults.append(queryResult);
                        }
                    } else {
                        queryComplete = false;
                    }
                    if (cancelFlag && cancelFlag->load()) return result;
                }
                
                
                
                std::sort(shardResults.begin(), shardResults.end(), comparator);
                if (shardResults.size() > shardFetchLimit) {
                    shardResults = shardResults.mid(0, shardFetchLimit);
                }
            }
        } else {
            
            dataSql = QString(
                "SELECT f.id, f.task_id, f.subtask_id, f.file_path, f.file_name, f.file_extension, f.file_size, "
                "f.bytes_copied, f.progress, f.status, f.error_message, "
                "f.checksum, f.checksum_type, f.checksum_date, "
                "f.destination_path, f.created_date, "
                "t.name AS task_name, t.created_at AS task_created_at "
                "FROM file_records f INNER JOIN tasks t ON f.task_id = t.id %1 "
                "ORDER BY f.file_name ASC, f.task_id ASC, f.id ASC LIMIT :limit").arg(whereClause);

            query.prepare(dataSql);
            bindParams(query);
            query.bindValue(":limit", shardFetchLimit);

            if (query.exec()) {
                while (query.next()) {
                    FileQueryResult queryResult;
                    queryResult.fileRecord = fileRecordFromQuery(query);
                    queryResult.taskName = query.value("task_name").toString();
                    QString taskCreatedAtStr = query.value("task_created_at").toString();
                    if (!taskCreatedAtStr.isEmpty()) {
                        queryResult.taskCreatedAt = QDateTime::fromString(taskCreatedAtStr, Qt::ISODate);
                    }
                    shardResults.append(queryResult);
                }
            } else {
                queryComplete = false;
            }
        }

        
        
        if (!shardResults.isEmpty()) {
            if (allResults.isEmpty()) {
                allResults = std::move(shardResults);
            } else {
                QList<FileQueryResult> merged;
                merged.reserve(allResults.size() + shardResults.size());
                std::merge(allResults.begin(), allResults.end(),
                          shardResults.begin(), shardResults.end(),
                          std::back_inserter(merged), comparator);
                allResults = merged.mid(0, MAX_FILE_SEARCH_RESULTS);
            }
        }

        reportProgressPermille(500 + (int)(500.0 * (si + 1) / totalShards));
        if (cancelFlag && cancelFlag->load()) return result;
    }

    

    
    
    int neededEnd = qMin(offset + limit, allResults.size());
    if (offset < allResults.size()) {
        result.reserve(neededEnd - offset);
        for (int i = offset; i < neededEnd; ++i) {
            result.append(std::move(allResults[i]));
        }
    }
    
    allResults.clear();
    allResults.squeeze();

    qDebug() << "TaskRepository: searchFilesPaged total=" << totalCount << "page=" << params.page
             << "returned=" << result.size() << "(across" << databases.size() << "shards)";
    reportProgressPermille(1000);
    return result;
}

QList<TaskRecord> TaskRepository::getTasksPagedEfficient(int page, int pageSize, const TaskQueryParams& params, int& totalCount,
                                                         bool* queryOk)
{
    totalCount = 0;
    if (queryOk) *queryOk = true;

    if (page < 1 || pageSize < 1) return {};

    auto& sm = ShardManager::instance();
    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();

    
    if (databases.isEmpty() && QThread::currentThread() == QCoreApplication::instance()->thread()) {
        databases = sm.getAllDatabases();
    }
    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            if (queryOk) *queryOk = false;
            return {};
        }
        databases.append(db.getDatabase());
    }

    return getTasksPagedEfficient(page, pageSize, params, totalCount, databases, queryOk);
}

QList<TaskRecord> TaskRepository::getTasksPagedEfficient(int page, int pageSize, const TaskQueryParams& params,
                                                         int& totalCount, const QList<QSqlDatabase>& databases,
                                                         bool* queryOk)
{
    QList<TaskRecord> result;
    totalCount = 0;
    if (queryOk) *queryOk = true;

    if (page < 1 || pageSize < 1) return result;
    if (databases.isEmpty()) {
        if (queryOk) *queryOk = false;
        return result;
    }

    
    QStringList conditions;
    QMap<QString, QVariant> bindings;

    if (!params.includeDeleted) {
        conditions.append("is_deleted = 0");
    }

    if (!params.includeArchived) {
        conditions.append("is_archived = 0");
    }
    if (!params.namePattern.isEmpty()) {
        conditions.append("name LIKE :name_pattern ESCAPE '\\'");
        bindings[":name_pattern"] = QString("%%1%").arg(escapeLikeWildcards(params.namePattern));
    }
    if (params.dateStart.isValid()) {
        conditions.append("julianday(created_at, 'utc') >= julianday(:date_start, 'utc')");
        bindings[":date_start"] = params.dateStart.toString(Qt::ISODateWithMs);
    }
    if (params.dateEnd.isValid()) {
        conditions.append("julianday(created_at, 'utc') <= julianday(:date_end, 'utc')");
        bindings[":date_end"] = params.dateEnd.toString(Qt::ISODateWithMs);
    }
    if (params.filterByStatus) {
        
        
        
        
        
        
        switch (params.status) {
        case Task::Status::Pending:
            conditions.append("status IN (0, 1, 6)");  
            break;
        default:
            conditions.append("status = :status");
            bindings[":status"] = static_cast<int>(params.status);
            break;
        }
    }

    QString whereClause = "WHERE 1=1";
    if (!conditions.isEmpty()) {
        whereClause += " AND " + conditions.join(" AND ");
    }

    
    const qint64 requestedOffset = (qint64(page) - 1) * qint64(pageSize);
    
    
    if (params.cachedTotalCount >= 0 && requestedOffset < params.cachedTotalCount) {
        totalCount = params.cachedTotalCount;
    } else {
        QString countSql = QString("SELECT COUNT(*) FROM tasks %1").arg(whereClause);
        totalCount = countAcrossShards(countSql, bindings, databases, queryOk);
    }

    
    if (requestedOffset >= totalCount) return result;
    const int offset = static_cast<int>(requestedOffset);

    
    if (databases.size() == 1) {
        const QSqlDatabase& database = databases.first();
        if (!database.isValid() || !database.isOpen()) {
            if (queryOk) *queryOk = false;
            qWarning() << "TaskRepository: Invalid/closed database in single-shard task page query";
            return result;
        }

        QString dataSql = QString(
            "SELECT id, name, source_path, destination_paths, "
            "enable_copy_phase, checksum_algorithm, "
            "skip_identical_files, keep_source_dir_name, "
            "parallel_copy, enable_notification, "
            "status, current_phase, progress, "
            "total_files, success_files, failed_files, skipped_files, "
            "total_bytes, copied_bytes, copy_duration_ms, avg_speed_mbps, "
            "created_at, started_at, completed_at, "
            "is_deleted, deleted_at, "
            "is_archived, archived_at, "
            "has_file_details, priority "
            "FROM tasks %1 ORDER BY julianday(created_at, 'utc') DESC, id DESC LIMIT :limit OFFSET :offset").arg(whereClause);

        QSqlQuery query(database);
        if (!query.prepare(dataSql)) {
            if (queryOk) *queryOk = false;
            qWarning() << "TaskRepository: Failed to prepare single-shard task page query:"
                       << query.lastError().text();
            return result;
        }
        for (auto it = bindings.constBegin(); it != bindings.constEnd(); ++it) {
            query.bindValue(it.key(), it.value());
        }
        query.bindValue(":limit", pageSize);
        query.bindValue(":offset", offset);

        if (query.exec()) {
            while (query.next()) {
                result.append(recordFromQuery(query));
            }
        } else {
            if (queryOk) *queryOk = false;
            qWarning() << "TaskRepository: Single-shard task page query failed:"
                       << query.lastError().text();
        }
        return result;
    }

    
    
    
    int fetchLimit = (params.cachedTotalCount >= 0)
        ? static_cast<int>(qMin<qint64>(qint64(offset) + qint64(pageSize), qint64(std::numeric_limits<int>::max())))
        : clampedPageEnd(offset, pageSize, totalCount);

    if (offset >= totalCount) {
        qDebug() << "TaskRepository: getTasksPagedEfficient offset" << offset
                 << "exceeds total count" << totalCount << ", returning empty for page" << page;
        return result;
    }

    QList<TaskRecord> allResults;

    
    
    QString dataSql = QString(
        "SELECT %1 FROM tasks %2 ORDER BY julianday(created_at, 'utc') DESC, id DESC LIMIT :limit"
    ).arg(TaskColumns::SELECT_ALL, whereClause);

    for (const QSqlDatabase& database : databases) {
        if (!database.isValid() || !database.isOpen()) {
            if (queryOk) *queryOk = false;
            qWarning() << "TaskRepository: Skipping invalid/closed shard in task page query:"
                       << database.connectionName();
            continue;
        }

        QSqlQuery query(database);
        if (!query.prepare(dataSql)) {
            if (queryOk) *queryOk = false;
            qWarning() << "TaskRepository: Failed to prepare task page query for shard"
                       << database.connectionName() << ":" << query.lastError().text();
            continue;
        }
        for (auto it = bindings.constBegin(); it != bindings.constEnd(); ++it) {
            query.bindValue(it.key(), it.value());
        }
        query.bindValue(":limit", fetchLimit);

        if (!query.exec()) {
            if (queryOk) *queryOk = false;
            qWarning() << "TaskRepository: Task page query failed for shard"
                       << database.connectionName() << ":" << query.lastError().text();
            continue;
        }
        while (query.next()) {
            allResults.append(recordFromQuery(query));
        }
    }

    
    
    {
        QSet<QString> seenIds;
        auto it = std::remove_if(allResults.begin(), allResults.end(),
            [&seenIds](const TaskRecord& r) {
                if (seenIds.contains(r.id)) return true;
                seenIds.insert(r.id);
                return false;
            });
        allResults.erase(it, allResults.end());
    }

    
    int sortLimit = qMin(static_cast<int>(allResults.size()), offset + pageSize);
    if (sortLimit > 0) {
        std::partial_sort(allResults.begin(), allResults.begin() + sortLimit,
                          allResults.end(), [](const TaskRecord& a, const TaskRecord& b) {
            
            if (a.createdAt != b.createdAt) return a.createdAt > b.createdAt;
            return a.id > b.id;
        });
    }

    int neededEnd = qMin(offset + pageSize, static_cast<int>(allResults.size()));
    if (offset < allResults.size()) {
        result.reserve(neededEnd - offset);
        for (int i = offset; i < neededEnd; ++i) {
            result.append(std::move(allResults[i]));
        }
    }
    allResults.clear();
    allResults.squeeze();

    qDebug() << "TaskRepository: getTasksPagedEfficient total=" << totalCount << "page=" << page
             << "returned=" << result.size() << "(across" << databases.size() << "shards)";
    return result;
}

QString TaskRepository::getDatabasePathForTask(const QString& taskId)
{
    QSqlDatabase db = findDatabaseForTask(taskId);
    if (db.isValid() && db.isOpen()) {
        return db.databaseName();
    }
    return QString();
}

FileRecord TaskRepository::fileRecordFromQuery(const QSqlQuery& query)
{
    FileRecord record;
    
    
    record.id = query.value(0).toLongLong();
    record.taskId = query.value(1).toString();
    record.subtaskId = query.value(2).toString();
    record.filePath = query.value(3).toString();
    record.fileName = query.value(4).toString();
    record.fileExtension = query.value(5).toString();
    record.fileSize = query.value(6).toLongLong();
    
    record.bytesCopied = query.value(7).toLongLong();
    record.progress = query.value(8).toDouble();
    record.status = safeFileStatus(query.value(9).toInt());
    record.errorMessage = query.value(10).toString();
    
    record.checksum = query.value(11).toString();
    record.checksumType = safeChecksumAlgorithm(query.value(12).toInt());
    
    QString checksumDateStr = query.value(13).toString();
    if (!checksumDateStr.isEmpty()) {
        record.checksumDate = parseIsoDateTimeCached(checksumDateStr);
    }

    record.destinationPath = query.value(14).toString();

    QString createdDateStr = query.value(15).toString();
    if (!createdDateStr.isEmpty()) {
        record.createdDate = parseIsoDateTimeCached(createdDateStr);
    }
    
    return record;
}



bool TaskRepository::beginTransaction()
{
    auto& db = DatabaseManager::instance();
    if (!db.isConnected()) {
        qWarning() << "TaskRepository::beginTransaction: Database not connected";
        return false;
    }
    return db.beginTransaction();
}

bool TaskRepository::commitTransaction()
{
    auto& db = DatabaseManager::instance();
    if (!db.isConnected()) {
        qWarning() << "TaskRepository::commitTransaction: Database not connected";
        return false;
    }
    return db.commitTransaction();
}

bool TaskRepository::rollbackTransaction()
{
    auto& db = DatabaseManager::instance();
    if (!db.isConnected()) {
        qWarning() << "TaskRepository::rollbackTransaction: Database not connected";
        return false;
    }
    return db.rollbackTransaction();
}



QList<TaskRecord> TaskRepository::getAllTasks()
{
    QList<TaskRecord> results;
    ShardManager& sm = ShardManager::instance();
    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();

    if (databases.isEmpty()) {
        databases = sm.getAllDatabases();
    }
    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) return results;
        databases.append(db.getDatabase());
    }

    const QString sql = QStringLiteral(
        "SELECT id, name, source_path, destination_paths, "
        "enable_copy_phase, checksum_algorithm, skip_identical_files, keep_source_dir_name, "
        "parallel_copy, enable_notification, "
        "status, current_phase, progress, "
        "total_files, success_files, failed_files, skipped_files, "
        "total_bytes, copied_bytes, copy_duration_ms, avg_speed_mbps, "
        "created_at, started_at, completed_at, "
        "is_deleted, deleted_at, "
        "is_archived, archived_at, "
        "has_file_details, priority "
        "FROM tasks ORDER BY julianday(created_at, 'utc') DESC"
    );

    for (const QSqlDatabase& database : databases) {
        QSqlQuery query(database);
        if (query.exec(sql)) {
            while (query.next()) {
                results.append(recordFromQuery(query));
            }
        }
    }

    return results;
}

QSet<QString> TaskRepository::getAllTaskIds(bool* ok)
{
    QSet<QString> ids;
    if (ok) *ok = true;
    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();

    
    if (databases.isEmpty() && QThread::currentThread() == QCoreApplication::instance()->thread()) {
        databases = ShardManager::instance().getAllDatabases();
    }
    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            if (ok) *ok = false;
            return ids;
        }
        databases.append(db.getDatabase());
    }

    
    
    
    
    const QString sql = QStringLiteral("SELECT id FROM tasks");

    for (const QSqlDatabase& database : databases) {
        if (!database.isValid() || !database.isOpen()) {
            if (ok) *ok = false;
            continue;
        }
        QSqlQuery query(database);
        if (query.exec(sql)) {
            while (query.next()) {
                ids.insert(query.value(0).toString());
            }
        } else {
            if (ok) *ok = false;
        }
    }

    return ids;
}

QHash<QString, bool> TaskRepository::getAllTaskIdsWithArchiveStatus(bool* ok)
{
    QHash<QString, bool> result;
    if (ok) *ok = true;
    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();

    
    if (databases.isEmpty() && QThread::currentThread() == QCoreApplication::instance()->thread()) {
        databases = ShardManager::instance().getAllDatabases();
    }
    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            if (ok) *ok = false;
            return result;
        }
        databases.append(db.getDatabase());
    }

    
    
    const QString sql = QStringLiteral("SELECT id, is_archived FROM tasks");

    for (const QSqlDatabase& database : databases) {
        if (!database.isValid() || !database.isOpen()) {
            if (ok) *ok = false;
            continue;
        }
        QSqlQuery query(database);
        if (query.exec(sql)) {
            while (query.next()) {
                result.insert(query.value(0).toString(), query.value(1).toBool());
            }
        } else {
            if (ok) *ok = false;
        }
    }

    return result;
}



QSqlDatabase TaskRepository::findDatabaseForTask(const QString& taskId)
{
    const bool isMainThread = (QThread::currentThread() == QCoreApplication::instance()->thread());

    
    
    auto& sm = ShardManager::instance();
    if (sm.isShardBeingDeleted()) {
        return QSqlDatabase();
    }

    
    if (isMainThread) {
        QMutexLocker locker(&m_cacheMutex);
        auto cacheIt = m_taskShardCache.constFind(taskId);
        if (cacheIt != m_taskShardCache.constEnd()) {
            QString connName = cacheIt.value();
            locker.unlock();
            
            if (sm.isConnectionOwnedByOtherThread(connName)) {
                locker.relock();
                m_taskShardCache.remove(taskId);
                locker.unlock();
            } else {
                QSqlDatabase db = QSqlDatabase::database(connName);
                if (db.isValid() && db.isOpen()) {
                    
                    if (sm.isShardBeingDeleted() &&
                        !sm.getDeletingShardPath().isEmpty() &&
                        db.databaseName() == sm.getDeletingShardPath()) {
                        return QSqlDatabase();
                    }
                    return db;
                }
                
                locker.relock();
                m_taskShardCache.remove(taskId);
            }
        }
    }

    
    {
        QMutexLocker locker(&m_cacheMutex);
        auto pathIt = m_taskShardPathCache.constFind(taskId);
        if (pathIt != m_taskShardPathCache.constEnd()) {
            QString dbPath = pathIt.value();
            locker.unlock();
            
            QList<QSqlDatabase> databases = getDatabasesForCurrentThread();
            for (const QSqlDatabase& db : databases) {
                if (db.isValid() && db.isOpen() && db.databaseName() == dbPath) {
                    
                    if (isMainThread) {
                        QMutexLocker locker2(&m_cacheMutex);
                        m_taskShardCache.insert(taskId, db.connectionName());
                        m_taskShardPathCache.insert(taskId, db.databaseName());
                    }
                    return db;
                }
            }
            
            locker.relock();
            m_taskShardPathCache.remove(taskId);
        }
    }

    QList<QSqlDatabase> databases;

    if (!isMainThread) {
        databases = getDatabasesForCurrentThread();
        
        
        
    } else {
        databases = sm.getAllDatabases();
        if (databases.isEmpty()) {
            databases = getDatabasesForCurrentThread();
        }
    }

    if (databases.isEmpty()) {
        return QSqlDatabase();
    }

    for (const QSqlDatabase& database : databases) {
        if (!database.isValid() || !database.isOpen()) continue;
        
        if (sm.isShardBeingDeleted() &&
            !sm.getDeletingShardPath().isEmpty() &&
            database.databaseName() == sm.getDeletingShardPath()) {
            continue;
        }

        QSqlQuery query(database);
        query.prepare("SELECT 1 FROM tasks WHERE id = :id LIMIT 1");
        query.bindValue(":id", taskId);

        if (query.exec() && query.next()) {
            
            {
                QMutexLocker locker(&m_cacheMutex);
                m_taskShardPathCache.insert(taskId, database.databaseName());
            }
            
            if (isMainThread) {
                QMutexLocker locker(&m_cacheMutex);
                m_taskShardCache.insert(taskId, database.connectionName());
                m_taskShardPathCache.insert(taskId, database.databaseName());
            }
            return database;
        }
    }

    
    return QSqlDatabase();
}

void TaskRepository::clearTaskShardCache()
{
    QMutexLocker locker(&m_cacheMutex);
    m_taskShardCache.clear();
    m_taskShardPathCache.clear();
    qDebug() << "TaskRepository: Task shard cache cleared";
}

QList<TaskRecord> TaskRepository::queryAcrossShards(
    const QString& sql,
    const QMap<QString, QVariant>& bindings,
    const QList<QSqlDatabase>& databases,
    bool* ok)
{
    QList<TaskRecord> result;
    QSet<QString> seenIds;
    if (ok) *ok = !databases.isEmpty();

    for (QSqlDatabase database : databases) {
        if (!database.isValid() || !database.isOpen()) {
            qWarning() << "TaskRepository: Skipping invalid/closed shard connection:" << database.connectionName();
            if (ok) *ok = false;
            continue;
        }

        QSqlQuery query(database);
        if (!query.prepare(sql)) {
            qWarning() << "TaskRepository: Failed to prepare query for shard" << database.connectionName()
                       << ":" << query.lastError().text();
            if (ok) *ok = false;
            continue;
        }

        
        for (auto it = bindings.constBegin(); it != bindings.constEnd(); ++it) {
            query.bindValue(it.key(), it.value());
        }

        if (!query.exec()) {
            qWarning() << "TaskRepository: Failed to query shard" << database.connectionName()
                       << ":" << query.lastError().text();
            if (ok) *ok = false;
            
            continue;
        }

        while (query.next()) {
            TaskRecord record = recordFromQuery(query);
            
            if (!seenIds.contains(record.id)) {
                seenIds.insert(record.id);
                result.append(record);
            }
        }
    }

    return result;
}

int TaskRepository::countAcrossShards(
    const QString& sql,
    const QMap<QString, QVariant>& bindings,
    const QList<QSqlDatabase>& databases,
    bool* ok)
{
    if (ok) *ok = true;
    QString trimmedSql = sql.trimmed();

    
    static QRegularExpression countRe(
        R"(SELECT\s+COUNT\s*\(\s*(?:\*|1)\s*\))",
        QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatch match = countRe.match(trimmedSql);

    if (match.hasMatch()) {
        
        QString idSql = trimmedSql;
        idSql.replace(match.capturedStart(), match.capturedLength(), "SELECT id");

        QSet<QString> uniqueIds;
        for (const QSqlDatabase& database : databases) {
            if (!database.isValid() || !database.isOpen()) {
                if (ok) *ok = false;
                qWarning() << "countAcrossShards: Skipping invalid/closed shard for COUNT:"
                           << database.connectionName();
                continue;
            }
            QSqlQuery query(database);
            query.prepare(idSql);
            for (auto it = bindings.constBegin(); it != bindings.constEnd(); ++it) {
                query.bindValue(it.key(), it.value());
            }
            if (query.exec()) {
                while (query.next()) {
                    uniqueIds.insert(query.value(0).toString());
                }
            } else {
                if (ok) *ok = false;
                qWarning() << "countAcrossShards: Failed to query shard for COUNT:"
                           << QFileInfo(database.databaseName()).fileName()
                           << query.lastError().text();
            }
        }
        return uniqueIds.size();
    }

    
    int totalCount = 0;
    for (const QSqlDatabase& database : databases) {
        if (!database.isValid() || !database.isOpen()) {
            if (ok) *ok = false;
            qWarning() << "countAcrossShards: Skipping invalid/closed shard for non-COUNT query:"
                       << database.connectionName();
            continue;
        }
        QSqlQuery query(database);
        query.prepare(sql);
        for (auto it = bindings.constBegin(); it != bindings.constEnd(); ++it) {
            query.bindValue(it.key(), it.value());
        }
        if (query.exec() && query.next()) {
            totalCount += query.value(0).toInt();
        } else {
            if (ok) *ok = false;
            qWarning() << "countAcrossShards: Failed to query shard for non-COUNT query:"
                       << QFileInfo(database.databaseName()).fileName()
                       << query.lastError().text();
        }
    }
    return totalCount;
}

QList<TaskRecord> TaskRepository::getArchivedTasksPaged(int page, int pageSize)
{
    if (page < 1 || pageSize < 1) {
        return QList<TaskRecord>();
    }

    const qint64 requestedOffset = (qint64(page) - 1) * qint64(pageSize);
    const int archivedTotal = getArchivedTaskCount();
    if (requestedOffset >= archivedTotal) return QList<TaskRecord>();
    const int offset = static_cast<int>(requestedOffset);

    
    
    
    
    const int fetchLimit = clampedPageEnd(offset, pageSize, archivedTotal);

    QString sql = QString(
        
        
        "SELECT %1 FROM tasks WHERE is_deleted = 0 AND is_archived = 1 "
        "ORDER BY julianday(created_at, 'utc') DESC, id DESC LIMIT :limit"
    ).arg(TaskColumns::SELECT_ALL);

    QMap<QString, QVariant> bindings;
    bindings[":limit"] = fetchLimit;

    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();
    
    if (databases.isEmpty() && QThread::currentThread() == QCoreApplication::instance()->thread()) {
        databases = ShardManager::instance().getAllDatabases();
    }
    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) return QList<TaskRecord>();
        databases.append(db.getDatabase());
    }

    QList<TaskRecord> merged = queryAcrossShards(sql, bindings, databases);

    
    int sortLimit = qMin(merged.size(), fetchLimit);
    if (sortLimit > 0) {
        std::partial_sort(merged.begin(), merged.begin() + sortLimit,
                          merged.end(), [](const TaskRecord& a, const TaskRecord& b) {
            
            
            if (a.createdAt != b.createdAt) return a.createdAt > b.createdAt;
            return a.id > b.id;
        });
    }

    
    QList<TaskRecord> result;
    int endIndex = qMin(fetchLimit, merged.size());
    for (int i = offset; i < endIndex; ++i) {
        result.append(merged[i]);
    }

    return result;
}



bool TaskRepository::saveSubTaskTime(const QString& taskId, const QString& subTaskId,
                                     const QDateTime& startTime, const QDateTime& endTime, qint64 durationMs,
                                     double avgSpeedMbps)
{
    
    if (taskId.isEmpty() || subTaskId.isEmpty()) {
        QString error = tr("Invalid parameters: taskId or subTaskId is empty");
        qWarning() << "TaskRepository:" << error;
        emit errorOccurred(error);
        return false;
    }

    
    QSqlDatabase database = findDatabaseForTask(taskId);
    
    if (!database.isValid() || !database.isOpen()) {
        
        database = getActiveDatabaseForCurrentThread();
    }

    if (!database.isValid() || !database.isOpen()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            QString error = tr("Database not connected");
            qWarning() << "TaskRepository:" << error;
            emit errorOccurred(error);
            return false;
        }
        database = db.getDatabase();
    }

    QSqlQuery query(database);
    
    query.prepare(R"(
        INSERT INTO subtask_time_records (
            task_id, subtask_id, started_at, completed_at, duration_ms, avg_speed_mbps
        ) VALUES (
            :task_id, :subtask_id, :started_at, :completed_at, :duration_ms, :avg_speed_mbps
        )
        ON CONFLICT(task_id, subtask_id) DO UPDATE SET
            started_at = excluded.started_at,
            completed_at = excluded.completed_at,
            duration_ms = excluded.duration_ms,
            avg_speed_mbps = excluded.avg_speed_mbps
    )");

    query.bindValue(":task_id", taskId);
    query.bindValue(":subtask_id", subTaskId);
    query.bindValue(":started_at", startTime.isValid() ? startTime.toString(Qt::ISODateWithMs) : QVariant());
    query.bindValue(":completed_at", endTime.isValid() ? endTime.toString(Qt::ISODateWithMs) : QVariant());
    query.bindValue(":duration_ms", durationMs);
    query.bindValue(":avg_speed_mbps", avgSpeedMbps);

    if (!query.exec()) {
        QString error = tr("Failed to save subtask time: %1").arg(query.lastError().text());
        qWarning() << "TaskRepository:" << error;
        emit errorOccurred(error);
        return false;
    }

    qDebug() << "TaskRepository: SubTask time saved:" << taskId << subTaskId;
    return true;
}

QList<FileRecord> TaskRepository::getPrimaryFileRecords(const QString& taskId)
{
    QList<FileRecord> result;
    if (taskId.isEmpty()) return result;

    
    static constexpr int MAX_FILE_RECORDS = 50000;

    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();
    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) return result;
        databases.append(db.getDatabase());
    }

    QString sql = R"(
        SELECT id, task_id, subtask_id, file_path, file_name, file_extension, file_size,
               bytes_copied, progress, status, error_message,
               checksum, checksum_type, checksum_date,
               destination_path, created_date
        FROM file_records
        WHERE task_id = :task_id AND (subtask_id IS NULL OR subtask_id = '' OR subtask_id = '0')
        ORDER BY file_name ASC, rowid
        LIMIT :max_records
    )";

    bool truncated = false;

    for (const QSqlDatabase& database : databases) {
        if (!database.isValid() || !database.isOpen()) continue;
        QSqlQuery query(database);
        query.prepare(sql);
        query.bindValue(":task_id", taskId);
        query.bindValue(":max_records", MAX_FILE_RECORDS - result.size());
        if (!query.exec()) continue;
        while (query.next()) {
            result.append(fileRecordFromQuery(query));
            if (result.size() >= MAX_FILE_RECORDS) {
                truncated = true;
                break;
            }
        }
        if (truncated) break;
    }

    if (databases.size() > 1) {
        std::sort(result.begin(), result.end(), [](const FileRecord& a, const FileRecord& b) {
            
            return a.fileName != b.fileName ? (a.fileName < b.fileName) : (a.filePath < b.filePath);
        });
    }

    if (truncated) {
        qWarning() << "TaskRepository::getPrimaryFileRecords: truncated to" << MAX_FILE_RECORDS
                   << "records for task" << taskId;
    }

    return result;
}

QMap<QString, SubTaskTimeRecord> TaskRepository::getSubTaskTimeRecords(const QString& taskId, bool* ok)
{
    QMap<QString, SubTaskTimeRecord> result;
    if (ok) *ok = false;
    
    
    if (taskId.isEmpty()) {
        QString error = tr("Invalid task ID: empty string");
        qWarning() << "TaskRepository:" << error;
        emit errorOccurred(error);
        return result;
    }

    
    auto& sm = ShardManager::instance();
    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();

    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            QString error = tr("Database not connected");
            qWarning() << "TaskRepository:" << error;
            emit errorOccurred(error);
            return result;
        }
        databases.append(db.getDatabase());
    }

    QString sql = R"(
        SELECT subtask_id, started_at, completed_at, duration_ms, avg_speed_mbps
        FROM subtask_time_records
        WHERE task_id = :task_id
    )";

    if (ok) *ok = true;
    for (const QSqlDatabase& database : databases) {
        if (!database.isValid() || !database.isOpen()) {
            if (ok) *ok = false;
            continue;
        }

        QSqlQuery query(database);
        if (!query.prepare(sql)) {
            qWarning() << "TaskRepository: Failed to prepare subtask time query in shard"
                       << database.connectionName() << ":" << query.lastError().text();
            if (ok) *ok = false;
            continue;
        }
        query.bindValue(":task_id", taskId);

        if (!query.exec()) {
            qWarning() << "TaskRepository: Failed to query subtask time records in shard"
                       << database.connectionName() << ":" << query.lastError().text();
            if (ok) *ok = false;
            continue;
        }

        while (query.next()) {
            SubTaskTimeRecord record;
            record.subTaskId = query.value("subtask_id").toString();
            
            QString startedAtStr = query.value("started_at").toString();
            if (!startedAtStr.isEmpty()) {
                record.startTime = QDateTime::fromString(startedAtStr, Qt::ISODateWithMs);
            }
            
            QString completedAtStr = query.value("completed_at").toString();
            if (!completedAtStr.isEmpty()) {
                record.endTime = QDateTime::fromString(completedAtStr, Qt::ISODateWithMs);
            }
            
            record.durationMs = query.value("duration_ms").toLongLong();
            record.avgSpeedMBps = query.value("avg_speed_mbps").toDouble();
            
            result[record.subTaskId] = record;
        }
    }

    qDebug() << "TaskRepository: Loaded" << result.size() << "subtask time records for task:" << taskId
             << "(across" << databases.size() << "shards)";
    return result;
}


int TaskRepository::saveSubTaskTimeBatch(const QString& taskId, const QMap<QString, SubTaskTimeRecord>& records)
{
    if (taskId.isEmpty() || records.isEmpty()) return 0;

    
    QSqlDatabase database = findDatabaseForTask(taskId);
    if (!database.isValid() || !database.isOpen()) {
        database = getActiveDatabaseForCurrentThread();
    }
    if (!database.isValid() || !database.isOpen()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) return 0;
        database = db.getDatabase();
    }

    
    
    for (auto it = records.constBegin(); it != records.constEnd(); ++it) {
        if (it.key().trimmed().isEmpty()) {
            qWarning() << "TaskRepository: saveSubTaskTimeBatch rejected an empty subtask ID for task:" << taskId;
            return 0;
        }
    }

    int saved = 0;
    TransactionGuard guard(database, 3, 200);
    if (!guard.isActive()) {
        qWarning() << "TaskRepository: Failed to begin transaction for saveSubTaskTimeBatch";
        return 0;
    }

    QSqlQuery query(database);
    query.prepare(R"(
        INSERT INTO subtask_time_records (
            task_id, subtask_id, started_at, completed_at, duration_ms, avg_speed_mbps
        ) VALUES (
            :task_id, :subtask_id, :started_at, :completed_at, :duration_ms, :avg_speed_mbps
        )
        ON CONFLICT(task_id, subtask_id) DO UPDATE SET
            started_at = excluded.started_at,
            completed_at = excluded.completed_at,
            duration_ms = excluded.duration_ms,
            avg_speed_mbps = excluded.avg_speed_mbps
    )");

    for (auto it = records.constBegin(); it != records.constEnd(); ++it) {
        query.bindValue(":task_id", taskId);
        query.bindValue(":subtask_id", it.key().trimmed());
        query.bindValue(":started_at", it.value().startTime.isValid() ? it.value().startTime.toString(Qt::ISODateWithMs) : QVariant());
        query.bindValue(":completed_at", it.value().endTime.isValid() ? it.value().endTime.toString(Qt::ISODateWithMs) : QVariant());
        query.bindValue(":duration_ms", it.value().durationMs);
        query.bindValue(":avg_speed_mbps", it.value().avgSpeedMBps);

        if (query.exec()) {
            saved++;
        } else {
            qWarning() << "TaskRepository: Failed to save subtask time batch item:" << query.lastError().text();
        }
    }

    if (!guard.commit()) {
        qWarning() << "TaskRepository: Failed to commit transaction for saveSubTaskTimeBatch";
        
        
        return 0;
    }
    qDebug() << "TaskRepository: Batch saved" << saved << "subtask time records for task:" << taskId;
    return saved;
}

QMap<QString, QMap<QString, SubTaskTimeRecord>> TaskRepository::getSubTaskTimeRecordsBatch(const QStringList& taskIds)
{
    QMap<QString, QMap<QString, SubTaskTimeRecord>> result;
    if (taskIds.isEmpty()) return result;

    auto& sm = ShardManager::instance();
    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();
    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) return result;
        databases.append(db.getDatabase());
    }

    
    constexpr int BATCH_SIZE = 500;
    for (int batchStart = 0; batchStart < taskIds.size(); batchStart += BATCH_SIZE) {
        QStringList batch = taskIds.mid(batchStart, BATCH_SIZE);

        
        QStringList placeholders;
        for (int i = 0; i < batch.size(); ++i) {
            placeholders.append(QString(":tid%1").arg(i));
        }

        QString sql = QString(R"(
            SELECT task_id, subtask_id, started_at, completed_at, duration_ms, avg_speed_mbps
            FROM subtask_time_records
            WHERE task_id IN (%1)
        )").arg(placeholders.join(", "));

        for (const QSqlDatabase& database : databases) {
            if (!database.isValid() || !database.isOpen()) continue;

            QSqlQuery query(database);
            query.prepare(sql);
            for (int i = 0; i < batch.size(); ++i) {
                query.bindValue(QString(":tid%1").arg(i), batch[i]);
            }

            if (!query.exec()) {
                qWarning() << "TaskRepository: Failed to batch query subtask times:" << query.lastError().text();
                continue;
            }

            while (query.next()) {
                SubTaskTimeRecord record;
                QString tid = query.value(0).toString();
                record.subTaskId = query.value(1).toString();
                QString startedAtStr = query.value(2).toString();
                if (!startedAtStr.isEmpty()) {
                    record.startTime = QDateTime::fromString(startedAtStr, Qt::ISODateWithMs);
                }
                QString completedAtStr = query.value(3).toString();
                if (!completedAtStr.isEmpty()) {
                    record.endTime = QDateTime::fromString(completedAtStr, Qt::ISODateWithMs);
                }
                record.durationMs = query.value(4).toLongLong();
                record.avgSpeedMBps = query.value(5).toDouble();
                result[tid][record.subTaskId] = record;
            }
        }
    }

    return result;
}

QMap<QString, int> TaskRepository::getFileFormatDistributionSQL(const QString& taskId)
{
    QMap<QString, int> distribution;
    if (taskId.isEmpty()) return distribution;

    
    QSqlDatabase database = findDatabaseForTask(taskId);
    if (!database.isValid() || !database.isOpen()) {
        
        auto& sm = ShardManager::instance();
        QList<QSqlDatabase> databases = getDatabasesForCurrentThread();
        if (databases.isEmpty()) {
            auto& db = DatabaseManager::instance();
            if (!db.isConnected()) return distribution;
            databases.append(db.getDatabase());
        }

        for (const QSqlDatabase& db : databases) {
            if (!db.isValid() || !db.isOpen()) continue;
            QSqlQuery query(db);
            query.prepare(R"(
                SELECT LOWER(file_extension) AS ext, COUNT(*) AS cnt
                FROM file_records
                WHERE task_id = :task_id
                GROUP BY LOWER(file_extension)
            )");
            query.bindValue(":task_id", taskId);
            if (query.exec()) {
                while (query.next()) {
                    distribution[query.value(0).toString()] += query.value(1).toInt();
                }
            }
        }
        return distribution;
    }

    
    QSqlQuery query(database);
    query.prepare(R"(
        SELECT LOWER(file_extension) AS ext, COUNT(*) AS cnt
        FROM file_records
        WHERE task_id = :task_id
        GROUP BY LOWER(file_extension)
    )");
    query.bindValue(":task_id", taskId);
    if (query.exec()) {
        while (query.next()) {
            
            
            distribution[query.value(0).toString()] += query.value(1).toInt();
        }
    }

    return distribution;
}

QMap<QString, QMap<QString, int>> TaskRepository::getFileFormatDistributionBatch(const QStringList& taskIds, bool* ok)
{
    QMap<QString, QMap<QString, int>> result;
    if (ok) *ok = true;
    if (taskIds.isEmpty()) return result;

    auto& sm = ShardManager::instance();
    QList<QSqlDatabase> databases = getDatabasesForCurrentThread();
    
    
    
    if (databases.isEmpty() && QThread::currentThread() == QCoreApplication::instance()->thread()) {
        databases = sm.getAllDatabases();
    }
    if (databases.isEmpty()) {
        auto& db = DatabaseManager::instance();
        if (!db.isConnected()) {
            if (ok) *ok = false;
            return result;
        }
        databases.append(db.getDatabase());
    }

    
    constexpr int BATCH_SIZE = 500;
    for (int batchStart = 0; batchStart < taskIds.size(); batchStart += BATCH_SIZE) {
        QStringList batch = taskIds.mid(batchStart, BATCH_SIZE);

        QStringList placeholders;
        for (int i = 0; i < batch.size(); ++i) {
            placeholders.append(QString(":tid%1").arg(i));
        }

        QString sql = QString(R"(
            SELECT task_id, LOWER(file_extension) AS ext, COUNT(*) AS cnt
            FROM file_records
            WHERE task_id IN (%1)
            GROUP BY task_id, LOWER(file_extension)
        )").arg(placeholders.join(", "));

        for (const QSqlDatabase& database : databases) {
            if (!database.isValid() || !database.isOpen()) continue;

            QSqlQuery query(database);
            query.prepare(sql);
            for (int i = 0; i < batch.size(); ++i) {
                query.bindValue(QString(":tid%1").arg(i), batch[i]);
            }

            if (query.exec()) {
                while (query.next()) {
                    QString tid = query.value(0).toString();
                    QString ext = query.value(1).toString();
                    int cnt = query.value(2).toInt();
                    result[tid][ext] += cnt;
                }
            } else {
                qWarning() << "TaskRepository: Failed to batch query format distribution:"
                           << query.lastError().text();
                
                if (ok) *ok = false;
            }
        }
    }

    return result;
}
