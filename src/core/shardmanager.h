/*
 * DataClonePro - Shard Manager
 * Manages multiple SQLite database shards for automatic database splitting
 * Copyright (C) 2026
 */

#ifndef SHARDMANAGER_H
#define SHARDMANAGER_H

#include <QObject>
#include <QSqlDatabase>
#include <QString>
#include <QDateTime>
#include <QList>
#include <QReadWriteLock>
#include <QMutex>
#include <QPointer>
#include <QThread>
#include <QTimer>
#include <QFuture>
#include <atomic>

#include "schemaversionmanager.h"

  
class ShardManager : public QObject
{
    Q_OBJECT

public:
      
    static ShardManager& instance();

    
    static QString normalizePath(const QString& path);

    
    ShardManager(const ShardManager&) = delete;
    ShardManager& operator=(const ShardManager&) = delete;

      
    struct ShardInfo {
        QString filePath;        
        QString connectionName;  
        QDateTime createdAt;     
        int sequence = 0;        
        qint64 fileSize = 0;    
        bool isActive = false;   
        bool isLoaded = false;   
        bool isWriteTerminated = false; 
    };

    

      
    bool initialize();

      
    bool initialize(const QString& dbDir);

      
    void shutdown();

      
    void closeAllShardConnections();

      
    void reopenAllShardConnections();

      
    void preShutdown();

      
    bool isShuttingDown() const { return m_shuttingDown.load(); }

    

      
    QList<QSqlDatabase> getThreadLocalDatabases();

      
    QSqlDatabase getActiveDatabaseForThread();

    

      
    QSqlDatabase getActiveDatabase() const;

      
    QList<QSqlDatabase> getLoadedDatabases() const;

      
    QList<QSqlDatabase> getAllDatabases();

    

      
    QSqlDatabase createTemporaryConnection(const QString& dbPath, const QString& purpose);

      
    void releaseTemporaryConnection(const QString& connectionName);

    void touchThreadConnection(const QString& connectionName);

      
    bool isConnectionOwnedByOtherThread(const QString& connectionName);

      
    class ThreadDbScope {
    public:
        explicit ThreadDbScope(bool keepConnections = false)
            : m_keepConnections(keepConnections)
        {
            ShardManager::instance().enterThreadDbScope();
        }
        ~ThreadDbScope()
        {
            ShardManager::instance().leaveThreadDbScope(!m_keepConnections);
        }
        ThreadDbScope(const ThreadDbScope&) = delete;
        ThreadDbScope& operator=(const ThreadDbScope&) = delete;

    private:
        bool m_keepConnections;
    };

    

      
    bool checkAndRotate();

      
    bool terminateActiveShardAndRotate();

      
    bool isActiveShardWritable() const;

      
    void flushAllCheckpoints();

      
    bool createNewShard();

      
    void deleteShardAsync(const QString& filePath);

      
    bool deleteShardSync(const QString& filePath, QString* errorMsg = nullptr);

      
    int forceCloseAllForFile(const QString& normalizedPath, int* deferredCount = nullptr);

      
    int closeShardConnections(const QString& normalizedPath);

      
    bool reopenShardConnection(const QString& normalizedPath);

      
    void scheduleVacuumForShard(const QString& normalizedPath);

      
    void vacuumPendingShards();

    

      
    QList<ShardInfo> getAllShardInfo() const;

      
    QString getActiveDatabasePath() const;

      
    qint64 getTotalSize() const;

    

      
    bool loadArchiveShards();

      
    bool areArchiveShardsLoaded() const;

    

      
    qint64 getAvailableDiskSpace() const;

      
    bool hasSufficientDiskSpace() const;

      
    void refreshAllShardFileSizes();

      
    void invalidateRotationSizeCache();

      
    bool saveShardRegistryNow();

      
    void waitForPendingTasks(int timeoutMs = 10000);

     
    void trackFuture(const QFuture<void>& future);

      
    void requestTruncateCheckpoint();

      
    bool isShardBeingDeleted() const { return m_isDeletingShard.load(); }

      
    QString getDeletingShardPath() const {
        QMutexLocker locker(const_cast<QMutex*>(&m_deletingShardMutex));
        return m_deletingShardPath;
    }

    
    QString deletingShardPathLocked() const {
        QMutexLocker locker(const_cast<QMutex*>(&m_deletingShardMutex));
        return m_deletingShardPath;
    }

    
    
    void unregisterThreadConnection(const QString& connName);

signals:
    void shardCreated(const QString& filePath);
    void shardDeleted(const QString& filePath);
    void shardAboutToBeDeleted(const QString& filePath);  
    void shardDeleteFinished(bool success, const QString& filePath, const QString& errorMsg);
    void totalSizeWarning(qint64 totalSize);
    void diskSpaceWarning(qint64 availableSpace);
    void error(const QString& message);
    void shutdownWarning();

private:
    friend class TestShardManager;

    explicit ShardManager(QObject* parent = nullptr);
    ~ShardManager();

    

      
    void registerConnToPath(const QString& connName, const QString& filePath);

      
    void unregisterConnAndRemoveDatabase(const QString& connName);

      
    void setWalCheckpointTimerRunning(bool start);

    

      
    bool scanShardFiles(const QString& dbDir);

      
    bool openShard(ShardInfo& info);

      
    bool createShardTables(QSqlDatabase& db);

      
    bool loadShardRegistry();

    bool loadArchiveShardsInternal();

      
    bool saveShardRegistry();

      
    void scheduleSaveShardRegistry();

      
    void updateShardFileSize(ShardInfo& info);

      
    QString generateShardFileName() const;

      
    QDateTime parseTimestampFromFileName(const QString& fileName) const;

      
    bool createRegistryTable(QSqlDatabase& db);

      
    void writeRotationLog(const QString& newShardPath, const QString& oldShardPath);

      
    void clearRotationLog();

      
    bool checkAndRecoverRotation();

      
    void cleanupStaleThreadConnections();

    void cleanupCurrentThreadConnections();

    
    void enterThreadDbScope();
    
    void leaveThreadDbScope(bool releaseAllOwned);
    
    bool isCurrentThreadOutsideDbScope();
    
    
    void closeRequestedConnectionsForCurrentThread(bool includeAllOwned);

    

    QString m_dbDir;                     
    QList<ShardInfo> m_shards;           
    int m_activeShardIndex = -1;         
    bool m_archiveShardsLoaded = false;  
    std::atomic<bool> m_initialized{false}; 
    std::atomic<bool> m_shuttingDown{false}; 

    
    QSet<QString> m_tempConnNames;       
    mutable QMutex m_tempConnMutex;      
    static std::atomic<int> s_tempConnCounter; 

    
    struct PooledConnection {
        QSqlDatabase db;                  
        QString dbPath;                   
        QDateTime returnedAt;             
        QPointer<QThread> creatingThread; 
    };
    QHash<Qt::HANDLE, QList<PooledConnection>> m_tempConnPool; 
    QMutex m_poolMutex;           
    static constexpr int MAX_POOL_SIZE_PER_THREAD = 2;         
    static constexpr int POOL_CONN_TIMEOUT_MIN = 30;           
    void cleanupPooledConnections(); 

    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    

    mutable QReadWriteLock m_rwlock;     

    
    QHash<QString, Qt::HANDLE> m_threadConnOwners;    
    QHash<QString, QDateTime> m_threadConnLastAccess; 
    QHash<QString, QString> m_connToPath;             
    mutable QMutex m_connTrackerMutex;               

    static constexpr int STALE_CONN_TIMEOUT_MIN = 10; 

    
    QHash<Qt::HANDLE, int> m_threadDbScopeDepth;   
    QSet<QString> m_closeRequestedConns;           

    
    mutable QList<QSqlDatabase> m_cachedDbList;       
    mutable bool m_dbListCacheDirty = true;            

    
    QTimer* m_staleConnCleanupTimer = nullptr;         
    static constexpr int STALE_CONN_CLEANUP_INTERVAL_MS = 10 * 60 * 1000; 

    
    QTimer* m_walCheckpointTimer = nullptr;             
    static constexpr int WAL_CHECKPOINT_INTERVAL_MS = 30 * 1000; 
    static constexpr qint64 WAL_SIZE_WARNING_THRESHOLD = 100LL * 1024 * 1024; 
    std::atomic<int> m_consecutiveSkippedCheckpoints{0};            
    void schedulePassiveCheckpoint();                   
    void scheduleTruncateCheckpoint();                  

    
    std::atomic<bool> m_isDeletingShard{false};         
    QMutex m_deletingShardMutex;                        
    QString m_deletingShardPath;                        

    
    QStringList m_pendingVacuumShardPaths;              
    QMutex m_vacuumMutex;                               
    std::atomic<bool> m_vacuumingShard{false};          

    
    bool m_registryDirty = false;                      
    bool m_registrySavePending = false;                
    int  m_registrySaveRetryCount = 0;                 
    QMutex m_registryMutex;                            
    QTimer* m_registrySaveTimer = nullptr;             
    static constexpr int REGISTRY_SAVE_DELAY_MS = 500; 
    static constexpr int REGISTRY_SAVE_MAX_RETRIES = 5;

    
    std::atomic<bool> m_rotationLogNeedsClear{false};  

    
    QMutex m_futuresMutex;
    QList<QFuture<void>> m_pendingFutures;

    
    std::atomic<qint64> m_lastRotateCheckTimeMs{0};          
    std::atomic<qint64> m_cachedActiveShardSize{0};          
    static constexpr int ROTATE_CHECK_INTERVAL_SEC = 5; 
    static constexpr qint64 ROTATE_CHECK_DELTA = 100LL * 1024 * 1024; 

    static constexpr qint64 SIZE_THRESHOLD = 2LL * 1024 * 1024 * 1024;       
    static constexpr qint64 TOTAL_SIZE_WARNING = 20LL * 1024 * 1024 * 1024;  
    static constexpr qint64 MIN_DISK_SPACE = 2LL * 1024 * 1024 * 1024;       
    static const QString SHARD_FILENAME_PREFIX;  
    static const QString SHARD_FILENAME_SUFFIX;  
};

#endif 
