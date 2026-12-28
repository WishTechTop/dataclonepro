/*
 * DataClonePro - Shard Manager Implementation
 * Manages multiple SQLite database shards for automatic database splitting
 * Copyright (C) 2026
 */

#include "shardmanager.h"
#include "databasemanager.h"

#include <QSqlQuery>
#include <QSqlError>
#include <QSqlDriver>
#include <QCoreApplication>
#include <QStandardPaths>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDebug>
#include <QRegularExpression>
#include <QSet>
#include <QStorageInfo>
#include <QThread>
#include <QThreadPool>
#include <QtConcurrent>
#include <QTextStream>
#include <QTimer>
#include <QPointer>
#include <QFutureWatcher>
#include <QEventLoop>
#include <QElapsedTimer>
#include <atomic>
#include <algorithm>
#include <functional>

#ifdef Q_OS_WIN
#include <windows.h>
#endif


const QString ShardManager::SHARD_FILENAME_PREFIX = QStringLiteral("dataclonepro_work");
const QString ShardManager::SHARD_FILENAME_SUFFIX = QStringLiteral(".db");
std::atomic<int> ShardManager::s_tempConnCounter{0};

namespace {

QRegularExpressionMatch matchShardFileName(const QString& fileName)
{
    static const QRegularExpression re(
        QStringLiteral("^dataclonepro_work_(\\d{14})(?:_(\\d+))?\\.db$"));
    return re.match(fileName);
}

int shardSequenceFromFileName(const QString& fileName)
{
    return matchShardFileName(fileName).captured(2).toInt();
}

} 

  
QString ShardManager::normalizePath(const QString& path)
{
    QFileInfo fi(path);
    QString result = fi.canonicalFilePath();
    if (result.isEmpty()) {
        
        result = QDir::cleanPath(fi.absoluteFilePath());
    }
    return result;
}

ShardManager& ShardManager::instance()
{
    static ShardManager instance;
    return instance;
}

ShardManager::ShardManager(QObject* parent)
    : QObject(parent)
{
}

ShardManager::~ShardManager()
{
    
    
    
    
    
    if (!m_shuttingDown.load() && m_initialized.load()) {
        qWarning() << "ShardManager: Destructor called without prior shutdown() - forcing cleanup";
        shutdown();
    }
}



bool ShardManager::initialize()
{
    
    QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return initialize(dataDir);
}

bool ShardManager::initialize(const QString& dbDir)
{
    {
        QReadLocker locker(&m_rwlock);
        if (m_initialized) {
            qDebug() << "ShardManager: Already initialized";
            return true;
        }
    }

    QWriteLocker locker(&m_rwlock);
    if (m_initialized) {
        qDebug() << "ShardManager: Already initialized (second check)";
        return true;
    }

    m_dbDir = QDir::cleanPath(dbDir);

    
    QDir dir(m_dbDir);
    if (!dir.exists()) {
        if (!dir.mkpath(".")) {
            QString err = QString("ShardManager: Failed to create database directory: %1").arg(m_dbDir);
            qWarning() << err;
            locker.unlock();
            emit error(err);
            return false;
        }
    }

    
    QString canonicalDir = dir.canonicalPath();
    if (!canonicalDir.isEmpty()) {
        m_dbDir = canonicalDir;
    }

    
    if (!scanShardFiles(m_dbDir)) {
        qWarning() << "ShardManager: Failed to scan shard files";
        locker.unlock();
        emit error("Failed to scan shard files");
        return false;
    }

    
    checkAndRecoverRotation();

    
    if (m_shards.isEmpty()) {
        QString fileName = generateShardFileName();
        QString defaultPath = m_dbDir + "/" + fileName;
        ShardInfo info;
        info.filePath = defaultPath;
        info.createdAt = QDateTime::currentDateTime();
        info.isActive = true;
        info.isLoaded = false;
        info.fileSize = 0;

        if (!openShard(info)) {
            qWarning() << "ShardManager: Failed to open default shard";
            locker.unlock();
            emit error("Failed to create default database");
            return false;
        }

        bool tablesCreated = false;
        {
            QSqlDatabase defaultDb = QSqlDatabase::database(info.connectionName);
            tablesCreated = createShardTables(defaultDb);
            if (!tablesCreated) {
                qWarning() << "ShardManager: Failed to create tables in default shard";
                locker.unlock();
                emit error("Failed to create tables in default database");
                defaultDb.close();
            }
        }
        
        if (!tablesCreated) {
            unregisterConnAndRemoveDatabase(info.connectionName);
            QFile::remove(info.filePath);
            return false;
        }

        m_shards.append(info);
        m_activeShardIndex = 0;
        m_dbListCacheDirty = true;
    }

    
    {
        auto& dbMgr = DatabaseManager::instance();
        QSqlDatabase baseDb = dbMgr.getDatabase();
        if (baseDb.isOpen()) {
            if (!createRegistryTable(baseDb)) {
                qWarning() << "ShardManager: Failed to create registry table in base.db";
            }
        } else if (m_activeShardIndex >= 0 && m_activeShardIndex < m_shards.size()) {
            
            QSqlDatabase activeDb = QSqlDatabase::database(m_shards[m_activeShardIndex].connectionName);
            if (!createRegistryTable(activeDb)) {
                qWarning() << "ShardManager: Failed to create registry table";
            }
        }
    }

    
    loadShardRegistry();

    
    scheduleSaveShardRegistry();

    m_initialized = true;
    qDebug() << "ShardManager: Initialization completed with" << m_shards.size() << "shard(s)";

    
    if (!m_staleConnCleanupTimer) {
        m_staleConnCleanupTimer = new QTimer(this);
        connect(m_staleConnCleanupTimer, &QTimer::timeout, this, &ShardManager::cleanupStaleThreadConnections);
        m_staleConnCleanupTimer->start(STALE_CONN_CLEANUP_INTERVAL_MS);
    }

    
    if (!m_walCheckpointTimer) {
        m_walCheckpointTimer = new QTimer(this);
        connect(m_walCheckpointTimer, &QTimer::timeout, this, &ShardManager::schedulePassiveCheckpoint);
        m_walCheckpointTimer->start(WAL_CHECKPOINT_INTERVAL_MS);
    }

    
    
    
    qint64 totalSize = 0;
    for (const auto& shard : m_shards) {
        totalSize += shard.fileSize;
    }
    if (totalSize > TOTAL_SIZE_WARNING) {
        qWarning() << "ShardManager: Total shard size" << totalSize << "exceeds 20GB warning threshold";
        locker.unlock();
        emit totalSizeWarning(totalSize);
    }

    return true;
}

void ShardManager::setWalCheckpointTimerRunning(bool start)
{
    
    
    
    if (QThread::currentThread() != thread()) {
        QPointer<ShardManager> safeThis = this;
        QMetaObject::invokeMethod(safeThis, [safeThis, start]() {
            if (!safeThis) return;
            safeThis->setWalCheckpointTimerRunning(start);
        }, Qt::QueuedConnection);
        return;
    }
    if (!m_walCheckpointTimer) return;
    if (start) {
        m_walCheckpointTimer->start(WAL_CHECKPOINT_INTERVAL_MS);
    } else {
        m_walCheckpointTimer->stop();
    }
}

void ShardManager::preShutdown()
{
    qDebug() << "ShardManager: Sending shutdown warning signal...";

    
    if (m_walCheckpointTimer) {
        m_walCheckpointTimer->stop();
    }
    if (m_staleConnCleanupTimer) {
        m_staleConnCleanupTimer->stop();
    }
    if (m_registrySaveTimer) {
        m_registrySaveTimer->stop();
    }

    emit shutdownWarning();
    
    QCoreApplication::sendPostedEvents();
}

void ShardManager::shutdown()
{
    {
        QWriteLocker locker(&m_rwlock);
        if (!m_initialized) {
            return;
        }
    }

    m_shuttingDown.store(true);

    qDebug() << "ShardManager: Shutting down...";

    

    
    
    
    

    {
        QMutexLocker connLocker(&m_connTrackerMutex);
        if (!m_threadConnOwners.isEmpty()) {
            qWarning() << "ShardManager: Forcing shutdown with" << m_threadConnOwners.size()
                       << "thread connections still active.";
            for (auto it = m_threadConnOwners.constBegin(); it != m_threadConnOwners.constEnd(); ++it) {
                qWarning() << "  Pending connection:" << it.key()
                           << "last access:" << m_threadConnLastAccess.value(it.key()).toString(Qt::ISODate);
            }
        }
    }

    
    
    
    {
        bool dirty = false;
        {
            QMutexLocker locker(&m_registryMutex);
            dirty = m_registryDirty;
        }
        if (dirty) {
            saveShardRegistry();
        }
    }

    QWriteLocker locker(&m_rwlock);

    
    if (m_staleConnCleanupTimer) {
        m_staleConnCleanupTimer->stop();
        delete m_staleConnCleanupTimer;
        m_staleConnCleanupTimer = nullptr;
    }

    
    if (m_walCheckpointTimer) {
        m_walCheckpointTimer->stop();
        delete m_walCheckpointTimer;
        m_walCheckpointTimer = nullptr;
    }

    
    if (m_registrySaveTimer) {
        m_registrySaveTimer->stop();
        delete m_registrySaveTimer;
        m_registrySaveTimer = nullptr;
    }

    
    
    {
        QMutexLocker poolLocker(&m_poolMutex);
        QStringList poolConnNames;
        for (auto it = m_tempConnPool.begin(); it != m_tempConnPool.end(); ++it) {
            for (auto& pc : it.value()) {
                if (pc.db.isOpen()) {
                    pc.db.close();
                }
                poolConnNames.append(pc.db.connectionName());
            }
        }
        m_tempConnPool.clear();  
        poolLocker.unlock();
        
        for (const QString& connName : poolConnNames) {
            unregisterConnAndRemoveDatabase(connName);
        }
    }

    
    
    
    {
        Qt::HANDLE currentThread = QThread::currentThreadId();
        
        
        
        
        
        QStringList tempConnNamesCopy;
        {
            QMutexLocker tempLocker(&m_tempConnMutex);
            tempConnNamesCopy = QStringList(m_tempConnNames.begin(), m_tempConnNames.end());
        }
        QStringList currentThreadConns;
        QStringList otherThreadConns;
        for (const QString& connName : tempConnNamesCopy) {
            if (QSqlDatabase::contains(connName)) {
                
                
                QMutexLocker connLocker(&m_connTrackerMutex);
                Qt::HANDLE owner = m_threadConnOwners.value(connName);
                connLocker.unlock();
                
                if (owner == nullptr) {
                    
                    
                    QString threadIdStr = QString::number(reinterpret_cast<quintptr>(currentThread));
                    if (connName.contains(threadIdStr)) {
                        owner = currentThread;
                    }
                }
                if (owner == currentThread) {
                    currentThreadConns.append(connName);
                } else {
                    otherThreadConns.append(connName);
                }
            }
        }
        
        for (const QString& connName : currentThreadConns) {
            {
                QSqlDatabase db = QSqlDatabase::database(connName);
                if (db.isValid() && db.isOpen()) {
                    QSqlQuery query(db);
                    if (!query.exec("PRAGMA wal_checkpoint(TRUNCATE)")) {
                        qWarning() << "ShardManager: WAL checkpoint failed during shutdown:" << query.lastError().text();
                    }
                    db.close();
                }
            }
            QSqlDatabase::removeDatabase(connName);
            {
                QMutexLocker connLocker(&m_connTrackerMutex);
                m_connToPath.remove(connName);
                m_threadConnOwners.remove(connName);
                m_threadConnLastAccess.remove(connName);
            }
        }
        
        for (const QString& connName : otherThreadConns) {
            qWarning() << "ShardManager: Skipping cross-thread temp connection during shutdown:" << connName;
            {
                QMutexLocker connLocker(&m_connTrackerMutex);
                m_connToPath.remove(connName);
                m_threadConnOwners.remove(connName);
                m_threadConnLastAccess.remove(connName);
            }
        }
        {
            QMutexLocker tempLocker(&m_tempConnMutex);
            m_tempConnNames.clear();
        }
    }

    
    
    
    
    {
        Qt::HANDLE currentThread = QThread::currentThreadId();
        QMutexLocker connLocker(&m_connTrackerMutex);
        QStringList connsToRemove;
        for (auto it = m_threadConnOwners.begin(); it != m_threadConnOwners.end(); ++it) {
            const QString& connName = it.key();
            Qt::HANDLE ownerThread = it.value();

            if (ownerThread == currentThread) {
                
                {
                    QSqlDatabase db = QSqlDatabase::database(connName);
                    if (db.isOpen()) {
                        QSqlQuery query(db);
                        if (!query.exec("PRAGMA wal_checkpoint(TRUNCATE)")) {
                            qWarning() << "ShardManager: WAL checkpoint failed during shutdown:" << query.lastError().text();
                        }
                        db.close();
                    }
                }
                connsToRemove.append(connName);
            } else {
                
                
                qWarning() << "ShardManager: Skipping cross-thread connection during shutdown:" << connName
                           << "(owner thread:" << ownerThread << ", current:" << currentThread << ")";
                connsToRemove.append(connName);
            }
        }
        
        connLocker.unlock();

        for (const QString& connName : connsToRemove) {
            Qt::HANDLE ownerThread;
            {
                QMutexLocker innerLocker(&m_connTrackerMutex);
                ownerThread = m_threadConnOwners.value(connName);
                m_connToPath.remove(connName);
                m_threadConnOwners.remove(connName);
                m_threadConnLastAccess.remove(connName);
            }
            
            if (ownerThread == currentThread) {
                QSqlDatabase::removeDatabase(connName);
            }
        }
    }

    
    
    
    
    
    
    m_cachedDbList.clear();
    m_dbListCacheDirty = true;

    
    for (auto& shard : m_shards) {
        if (shard.isLoaded) {
            QString connName = shard.connectionName;
            
            if (QSqlDatabase::contains(connName)) {
                {
                    QSqlDatabase db = QSqlDatabase::database(connName);
                    if (db.isValid() && db.isOpen()) {
                        QSqlQuery query(db);
                        if (!query.exec("PRAGMA wal_checkpoint(TRUNCATE)")) {
                            qWarning() << "ShardManager: WAL checkpoint failed during shutdown:" << query.lastError().text();
                        }
                        db.close();
                    }
                }
                QSqlDatabase::removeDatabase(connName);
            }
            shard.isLoaded = false;
        }
    }

    m_shards.clear();
    m_activeShardIndex = -1;
    m_archiveShardsLoaded = false;
    m_initialized = false;
    m_dbListCacheDirty = true;

    
    
    
    m_cachedDbList.clear();

    qDebug() << "ShardManager: Shutdown completed";
}

void ShardManager::closeAllShardConnections()
{
    QWriteLocker locker(&m_rwlock);

    qDebug() << "ShardManager: Closing all shard connections (for VACUUM)...";

    
    
    m_cachedDbList.clear();
    m_dbListCacheDirty = true;

    
    {
        QMutexLocker poolLocker(&m_poolMutex);
        QStringList poolConnNames;
        for (auto it = m_tempConnPool.begin(); it != m_tempConnPool.end(); ++it) {
            for (auto& pc : it.value()) {
                if (pc.db.isOpen()) {
                    pc.db.close();
                }
                poolConnNames.append(pc.db.connectionName());
            }
        }
        m_tempConnPool.clear();
        poolLocker.unlock();
        for (const QString& connName : poolConnNames) {
            unregisterConnAndRemoveDatabase(connName);
        }
    }

    
    
    
    
    
    {
        Qt::HANDLE currentThread = QThread::currentThreadId();
        QSet<QString> tempConnSnapshot;
        {
            QMutexLocker tempLocker(&m_tempConnMutex);
            tempConnSnapshot = m_tempConnNames;
        }

        QHash<QString, Qt::HANDLE> owners;
        {
            QMutexLocker connLocker(&m_connTrackerMutex);
            for (const QString& connName : tempConnSnapshot) {
                owners.insert(connName, m_threadConnOwners.value(connName));
            }
        }

        QStringList currentThreadConns;
        for (const QString& connName : tempConnSnapshot) {
            if (!QSqlDatabase::contains(connName)) continue;
            Qt::HANDLE owner = owners.value(connName);
            if (owner == nullptr) {
                const QString threadIdStr = QString::number(reinterpret_cast<quintptr>(currentThread));
                if (connName.contains(threadIdStr)) {
                    owner = currentThread;
                }
            }
            if (owner == currentThread) {
                currentThreadConns.append(connName);
            }
        }
        for (const QString& connName : currentThreadConns) {
            {
                QSqlDatabase db = QSqlDatabase::database(connName);
                if (db.isValid() && db.isOpen()) {
                    db.close();
                }
            }
            QSqlDatabase::removeDatabase(connName);
            {
                QMutexLocker connLocker(&m_connTrackerMutex);
                m_connToPath.remove(connName);
                m_threadConnOwners.remove(connName);
                m_threadConnLastAccess.remove(connName);
            }
        }
        {
            QMutexLocker tempLocker(&m_tempConnMutex);
            m_tempConnNames.clear();
        }
    }

    
    for (auto& shard : m_shards) {
        if (shard.isLoaded) {
            QString connName = shard.connectionName;
            if (QSqlDatabase::contains(connName)) {
                {
                    QSqlDatabase db = QSqlDatabase::database(connName);
                    if (db.isValid() && db.isOpen()) {
                        db.close();
                    }
                }
                QSqlDatabase::removeDatabase(connName);
            }
            shard.isLoaded = false;
            shard.connectionName.clear();
        }
    }

    qDebug() << "ShardManager: All shard connections closed";
}

void ShardManager::reopenAllShardConnections()
{
    QWriteLocker locker(&m_rwlock);

    qDebug() << "ShardManager: Reopening all shard connections...";

    for (auto& shard : m_shards) {
        if (!shard.isLoaded && QFile::exists(shard.filePath)) {
            openShard(shard);
        }
    }

    qDebug() << "ShardManager: All shard connections reopened";
}



QList<QSqlDatabase> ShardManager::getThreadLocalDatabases()
{
    if (m_shuttingDown.load()) {
        return QList<QSqlDatabase>();
    }

    
    
    if (isCurrentThreadOutsideDbScope()) {
        closeRequestedConnectionsForCurrentThread(false);
    }

    Qt::HANDLE threadId = QThread::currentThreadId();
    QString threadIdStr = QString("T%1_").arg(reinterpret_cast<quintptr>(threadId));

    struct PendingConn {
        QString localConnName;
        QString filePath;
    };
    QList<PendingConn> pendingConns;
    QList<QSqlDatabase> databases;

    {
        QReadLocker locker(&m_rwlock);

        if (m_shuttingDown.load()) {
            return QList<QSqlDatabase>();
        }

        databases.reserve(m_shards.size());

        for (const auto& shard : m_shards) {
            if (!shard.isLoaded) continue;
            
            if (m_isDeletingShard.load()) {
                QString delPath = deletingShardPathLocked();
                if (!delPath.isEmpty() && normalizePath(shard.filePath) == delPath) {
                    continue;
                }
            }

            QString localConnName = threadIdStr + shard.connectionName;

            if (QSqlDatabase::contains(localConnName)) {
                {
                    QSqlDatabase db = QSqlDatabase::database(localConnName);
                    if (db.isValid() && db.isOpen()) {
                        databases.append(db);
                        {
                            QMutexLocker connLocker(&m_connTrackerMutex);
                            m_threadConnLastAccess[localConnName] = QDateTime::currentDateTime();
                        }
                        continue;
                    }
                }
                unregisterConnAndRemoveDatabase(localConnName);
                {
                    QMutexLocker connLocker(&m_connTrackerMutex);
                    m_threadConnOwners.remove(localConnName);
                    m_threadConnLastAccess.remove(localConnName);
                }
            }

            PendingConn pc;
            pc.localConnName = localConnName;
            pc.filePath = shard.filePath;
            pendingConns.append(pc);
        }
    }

    for (const auto& pc : pendingConns) {
        if (m_shuttingDown.load()) {
            break;
        }
        
        
        if (m_isDeletingShard.load()) {
            QString delPath = deletingShardPathLocked();
            if (!delPath.isEmpty() && normalizePath(pc.filePath) == delPath) {
                continue;
            }
        }
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", pc.localConnName);
        db.setDatabaseName(pc.filePath);
        db.setConnectOptions("QSQLITE_BUSY_TIMEOUT=5000");
        if (db.open()) {
            
            auto& svm = SchemaVersionManager::instance();
            bool isActive = false;
            {
                QReadLocker locker(&m_rwlock);
                if (m_activeShardIndex >= 0 && m_activeShardIndex < m_shards.size()) {
                    isActive = (normalizePath(pc.filePath) == normalizePath(m_shards[m_activeShardIndex].filePath));
                }
            }
            QSqlQuery query(db);
            for (const auto& pragma : svm.getShardPragmaStatements(isActive, false, true)) {
                if (!query.exec(pragma)) {
                    qWarning() << "ShardManager: Failed to execute pragma on thread-local connection:"
                               << pragma << "error:" << query.lastError().text();
                }
            }
            databases.append(db);

            {
                QMutexLocker connLocker(&m_connTrackerMutex);
                m_threadConnOwners[pc.localConnName] = threadId;
                m_threadConnLastAccess[pc.localConnName] = QDateTime::currentDateTime();
                m_connToPath[pc.localConnName] = normalizePath(pc.filePath);
            }
        } else {
            qWarning() << "ShardManager: Failed to create thread-local connection:"
                       << pc.localConnName << db.lastError().text();
            unregisterConnAndRemoveDatabase(pc.localConnName);
        }
    }

    return databases;
}

QSqlDatabase ShardManager::getActiveDatabaseForThread()
{
    if (m_shuttingDown.load()) {
        return QSqlDatabase();
    }

    if (isCurrentThreadOutsideDbScope()) {
        closeRequestedConnectionsForCurrentThread(false);
    }

    
    if (QThread::currentThread() == QCoreApplication::instance()->thread()) {
        return getActiveDatabase();
    }

    Qt::HANDLE threadId = QThread::currentThreadId();
    QString threadIdStr = QString("T%1_").arg(reinterpret_cast<quintptr>(threadId));

    
    QString activeConnName;
    QString activePath;
    {
        QReadLocker locker(&m_rwlock);
        if (m_shuttingDown.load()) return QSqlDatabase();
        if (m_activeShardIndex < 0 || m_activeShardIndex >= m_shards.size()) return QSqlDatabase();
        const auto& shard = m_shards[m_activeShardIndex];
        if (!shard.isLoaded) return QSqlDatabase();
        activeConnName = shard.connectionName;
        activePath = shard.filePath;
    }

    QString localConnName = threadIdStr + activeConnName;

    
    if (QSqlDatabase::contains(localConnName)) {
        {
            QSqlDatabase db = QSqlDatabase::database(localConnName);
            if (db.isValid() && db.isOpen()) {
                QMutexLocker connLocker(&m_connTrackerMutex);
                m_threadConnLastAccess[localConnName] = QDateTime::currentDateTime();
                return db;
            }
        }
        unregisterConnAndRemoveDatabase(localConnName);
        {
            QMutexLocker connLocker(&m_connTrackerMutex);
            m_threadConnOwners.remove(localConnName);
            m_threadConnLastAccess.remove(localConnName);
        }
    }

    if (m_shuttingDown.load()) return QSqlDatabase();

    
    
    if (m_isDeletingShard.load()) {
        QString delPath = deletingShardPathLocked();
        if (!delPath.isEmpty() && normalizePath(activePath) == delPath) {
            return QSqlDatabase();
        }
    }

    
    QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", localConnName);
    db.setDatabaseName(activePath);
    db.setConnectOptions("QSQLITE_BUSY_TIMEOUT=5000");
    if (!db.open()) {
        qWarning() << "ShardManager: Failed to create thread-local active connection:"
                   << localConnName << db.lastError().text();
        unregisterConnAndRemoveDatabase(localConnName);
        return QSqlDatabase();
    }

    
    auto& svm = SchemaVersionManager::instance();
    QSqlQuery query(db);
    for (const auto& pragma : svm.getShardPragmaStatements(true, false, true)) {
        if (!query.exec(pragma)) {
            qWarning() << "ShardManager: Failed to execute pragma on thread-local active connection:"
                       << pragma << "error:" << query.lastError().text();
        }
    }

    {
        QMutexLocker connLocker(&m_connTrackerMutex);
        m_threadConnOwners[localConnName] = threadId;
        m_threadConnLastAccess[localConnName] = QDateTime::currentDateTime();
        m_connToPath[localConnName] = normalizePath(activePath);
    }

    return db;
}



QSqlDatabase ShardManager::getActiveDatabase() const
{
    if (QThread::currentThread() != QCoreApplication::instance()->thread()) {
        qWarning() << "ShardManager: getActiveDatabase() called from non-main thread. "
                      "Use getThreadLocalDatabases() or getActiveDatabaseForCurrentThread() instead.";
        return QSqlDatabase();
    }

    QReadLocker locker(&m_rwlock);
    if (m_activeShardIndex >= 0 && m_activeShardIndex < m_shards.size()) {
        const auto& shard = m_shards[m_activeShardIndex];
        if (shard.isLoaded) {
            return QSqlDatabase::database(shard.connectionName);
        }
    }
    return QSqlDatabase();
}

QList<QSqlDatabase> ShardManager::getLoadedDatabases() const
{
    
    
    
    QThread* mainThread = QCoreApplication::instance()
                              ? QCoreApplication::instance()->thread() : nullptr;
    if (mainThread && QThread::currentThread() != mainThread) {
        qWarning() << "ShardManager::getLoadedDatabases: called from non-main thread;"
                      " use getThreadLocalDatabases() instead";
        return QList<QSqlDatabase>();
    }

    
    if (m_isDeletingShard.load()) {
        return QList<QSqlDatabase>();
    }

    
    
    {
        QReadLocker readLock(&m_rwlock);
        if (!m_dbListCacheDirty) {
            
            bool cacheValid = true;
            for (const auto& db : m_cachedDbList) {
                if (!db.isValid() || !db.isOpen()) {
                    cacheValid = false;
                    break;
                }
            }
            if (cacheValid) {
                return m_cachedDbList;
            }
            
        }
    }
    
    if (m_isDeletingShard.load()) {
        return QList<QSqlDatabase>();
    }
    
    QWriteLocker writeLock(&m_rwlock);
    
    if (!m_dbListCacheDirty) {
        
        bool cacheValid = true;
        for (const auto& db : m_cachedDbList) {
            if (!db.isValid() || !db.isOpen()) {
                cacheValid = false;
                break;
            }
        }
        if (cacheValid) {
            return m_cachedDbList;
        }
    }
    
    m_cachedDbList.clear();
    for (const auto& shard : m_shards) {
        if (shard.isLoaded) {
            QSqlDatabase db = QSqlDatabase::database(shard.connectionName);
            if (db.isValid() && db.isOpen()) {
                m_cachedDbList.append(db);
            }
        }
    }
    m_dbListCacheDirty = false;
    return m_cachedDbList;
}

QList<QSqlDatabase> ShardManager::getAllDatabases()
{
    
    QThread* mainThread = QCoreApplication::instance()
                              ? QCoreApplication::instance()->thread() : nullptr;
    if (mainThread && QThread::currentThread() != mainThread) {
        qWarning() << "ShardManager::getAllDatabases: called from non-main thread;"
                      " use getThreadLocalDatabases() instead";
        return QList<QSqlDatabase>();
    }

    
    if (m_isDeletingShard.load()) {
        return QList<QSqlDatabase>();
    }

    
    
    {
        QReadLocker readCheck(&m_rwlock);
        if (m_archiveShardsLoaded) {
            
            QList<QSqlDatabase> databases;
            databases.reserve(m_shards.size());
            for (const auto& shard : m_shards) {
                if (shard.isLoaded) {
                    databases.append(QSqlDatabase::database(shard.connectionName));
                }
            }
            return databases;
        }
    }

    
    QWriteLocker writeLock(&m_rwlock);
    if (!m_archiveShardsLoaded) {
        loadArchiveShardsInternal();
    }

    QList<QSqlDatabase> databases;
    databases.reserve(m_shards.size());
    for (const auto& shard : m_shards) {
        if (shard.isLoaded) {
            databases.append(QSqlDatabase::database(shard.connectionName));
        }
    }
    return databases;
}



QSqlDatabase ShardManager::createTemporaryConnection(const QString& dbPath, const QString& purpose)
{
    if (m_shuttingDown.load()) {
        qWarning() << "ShardManager: Cannot create temporary connection while shutting down";
        return QSqlDatabase();
    }

    if (dbPath.isEmpty()) {
        qWarning() << "ShardManager: Cannot create temporary connection with empty dbPath";
        return QSqlDatabase();
    }

    if (isCurrentThreadOutsideDbScope()) {
        closeRequestedConnectionsForCurrentThread(false);
    }

    Qt::HANDLE threadId = QThread::currentThreadId();
    QString normalizedPath = normalizePath(dbPath);

    
    if (m_isDeletingShard.load()) {
        QString delPath = deletingShardPathLocked();
        if (!delPath.isEmpty() && normalizedPath == delPath) {
            qWarning() << "ShardManager: Cannot create temporary connection for shard being deleted:" << dbPath;
            return QSqlDatabase();
        }
    }

    bool isActive = false;
    {
        QReadLocker locker(&m_rwlock);
        if (m_activeShardIndex >= 0 && m_activeShardIndex < m_shards.size()) {
            isActive = (normalizedPath == normalizePath(m_shards[m_activeShardIndex].filePath));
        }
    }

    {
        QMutexLocker poolLocker(&m_poolMutex);
        auto poolIt = m_tempConnPool.find(threadId);
        if (poolIt != m_tempConnPool.end()) {
            for (int i = 0; i < poolIt->size(); ++i) {
                const auto& pooled = poolIt->at(i);
                if (normalizePath(pooled.dbPath) == normalizedPath
                    && pooled.db.isValid() && pooled.db.isOpen()) {
                    QSqlDatabase reusedDb = pooled.db;
                    QString reusedConnName = reusedDb.connectionName();
                    poolIt->removeAt(i);
                    poolLocker.unlock();

                    {
                        QMutexLocker tempLocker(&m_tempConnMutex);
                        m_tempConnNames.insert(reusedConnName);
                    }
                    
                    {
                        QMutexLocker connLocker(&m_connTrackerMutex);
                        m_threadConnOwners[reusedConnName] = threadId;
                    }

                    auto& svm = SchemaVersionManager::instance();
                    QSqlQuery pragmaQuery(reusedDb);
                    for (const auto& pragma : svm.getShardPragmaStatements(isActive, false, true)) {
                        pragmaQuery.exec(pragma);
                    }

                    qDebug() << "ShardManager: Reused pooled connection:" << reusedConnName
                             << "for" << dbPath << "purpose:" << purpose;
                    return reusedDb;
                }
            }
        }
    }

    QString connName = QString("Temp_%1_%2_%3")
                           .arg(purpose)
                           .arg(reinterpret_cast<quintptr>(threadId))
                           .arg(s_tempConnCounter.fetch_add(1));

    if (QSqlDatabase::contains(connName)) {
        unregisterConnAndRemoveDatabase(connName);
    }

    QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", connName);
    db.setDatabaseName(dbPath);
    db.setConnectOptions("QSQLITE_BUSY_TIMEOUT=5000");

    if (!db.open()) {
        qWarning() << "ShardManager: Failed to open temporary connection:" << connName
                   << "for" << dbPath << "error:" << db.lastError().text();
        unregisterConnAndRemoveDatabase(connName);
        return QSqlDatabase();
    }

    auto& svm = SchemaVersionManager::instance();
    QSqlQuery query(db);

    for (const auto& pragma : svm.getShardPragmaStatements(isActive, false, true)) {
        if (!query.exec(pragma)) {
            qWarning() << "ShardManager: Failed to execute pragma on temporary connection:"
                       << pragma << "error:" << query.lastError().text();
        }
    }

    
    {
        QMutexLocker tempLocker(&m_tempConnMutex);
        m_tempConnNames.insert(connName);
    }
    
    
    
    {
        QMutexLocker connLocker(&m_connTrackerMutex);
        m_threadConnOwners[connName] = threadId;
    }
    
    registerConnToPath(connName, dbPath);

    qDebug() << "ShardManager: Created temporary connection:" << connName
             << "for" << dbPath << "purpose:" << purpose;
    return db;
}

void ShardManager::releaseTemporaryConnection(const QString& connectionName)
{
    if (connectionName.isEmpty()) {
        return;
    }

    
    QString dbPath;
    {
        QMutexLocker tempLocker(&m_tempConnMutex);
        if (!m_tempConnNames.contains(connectionName)) {
            
            return;
        }
        m_tempConnNames.remove(connectionName);
    }

    if (!QSqlDatabase::contains(connectionName)) {
        return;
    }

    {
        QSqlDatabase db = QSqlDatabase::database(connectionName);
        if (!db.isValid()) {
            
        } else {
            dbPath = db.databaseName();

            if (db.isOpen()) {
                
                {
                    QSqlQuery query(db);
                    
                    
                    
                    query.exec("PRAGMA wal_checkpoint(PASSIVE)");
                } 

                Qt::HANDLE threadId = QThread::currentThreadId();
                {
                    QMutexLocker poolLocker(&m_poolMutex);
                    
                    
                    
                    bool shardBeingDeleted = false;
                    if (m_isDeletingShard.load()) {
                        QString delPath = deletingShardPathLocked();
                        if (!delPath.isEmpty() && normalizePath(dbPath) == delPath) {
                            shardBeingDeleted = true;
                        }
                    }
                    if (shardBeingDeleted) {
                        
                        poolLocker.unlock();
                        if (db.isOpen()) db.close();
                    }
                    else {
                        auto& pool = m_tempConnPool[threadId];
                        if (pool.size() < MAX_POOL_SIZE_PER_THREAD && db.isOpen()) {
                            PooledConnection pc;
                            pc.db = db;
                            pc.dbPath = dbPath;
                            pc.returnedAt = QDateTime::currentDateTime();
                            pc.creatingThread = QThread::currentThread();
                            pool.append(pc);
                            poolLocker.unlock();
                            qDebug() << "ShardManager: Returned connection to pool:" << connectionName
                                     << "(pool size:" << pool.size() << ")";
                            return;
                        }
                        poolLocker.unlock();
                        db.close();
                    }
                }
            }
        }
    }
    unregisterConnAndRemoveDatabase(connectionName);

    qDebug() << "ShardManager: Released temporary connection:" << connectionName;
}

void ShardManager::touchThreadConnection(const QString& connectionName)
{
    if (connectionName.isEmpty()) return;
    QMutexLocker locker(&m_connTrackerMutex);
    if (m_threadConnLastAccess.contains(connectionName)) {
        m_threadConnLastAccess[connectionName] = QDateTime::currentDateTime();
    }
}

bool ShardManager::isConnectionOwnedByOtherThread(const QString& connectionName)
{
    QMutexLocker locker(&m_connTrackerMutex);
    auto it = m_threadConnOwners.constFind(connectionName);
    return it != m_threadConnOwners.constEnd() && it.value() != QThread::currentThreadId();
}

void ShardManager::enterThreadDbScope()
{
    QMutexLocker locker(&m_connTrackerMutex);
    ++m_threadDbScopeDepth[QThread::currentThreadId()];
}

void ShardManager::leaveThreadDbScope(bool releaseAllOwned)
{
    {
        QMutexLocker locker(&m_connTrackerMutex);
        const Qt::HANDLE tid = QThread::currentThreadId();
        auto it = m_threadDbScopeDepth.find(tid);
        if (it != m_threadDbScopeDepth.end()) {
            if (--it.value() <= 0) m_threadDbScopeDepth.erase(it);
        }
    }
    closeRequestedConnectionsForCurrentThread(releaseAllOwned);
}

bool ShardManager::isCurrentThreadOutsideDbScope()
{
    QMutexLocker locker(&m_connTrackerMutex);
    return m_threadDbScopeDepth.value(QThread::currentThreadId(), 0) == 0;
}

void ShardManager::closeRequestedConnectionsForCurrentThread(bool includeAllOwned)
{
    QStringList candidates;
    {
        QMutexLocker locker(&m_connTrackerMutex);
        const Qt::HANDLE tid = QThread::currentThreadId();
        for (auto it = m_threadConnOwners.constBegin(); it != m_threadConnOwners.constEnd(); ++it) {
            if (it.value() == tid && (includeAllOwned || m_closeRequestedConns.contains(it.key()))) {
                candidates.append(it.key());
            }
        }
    }

    
    
    if (!candidates.isEmpty()) {
        QMutexLocker poolLocker(&m_poolMutex);
        auto poolIt = m_tempConnPool.find(QThread::currentThreadId());
        if (poolIt != m_tempConnPool.end()) {
            for (const auto& pooled : *poolIt) {
                candidates.removeAll(pooled.db.connectionName());
            }
        }
    }

    QStringList toClose;
    {
        QMutexLocker locker(&m_connTrackerMutex);
        for (const QString& connName : candidates) {
            
            if (!m_threadConnOwners.contains(connName)) continue;
            toClose.append(connName);
            m_connToPath.remove(connName);
            m_threadConnLastAccess.remove(connName);
            m_closeRequestedConns.remove(connName);
            m_threadConnOwners.erase(m_threadConnOwners.find(connName));
        }
    }
    
    for (const QString& connName : toClose) {
        {
            QSqlDatabase db = QSqlDatabase::database(connName);
            if (db.isValid() && db.isOpen()) {
                db.close();
            }
        }
        unregisterConnAndRemoveDatabase(connName);
    }
}



void ShardManager::flushAllCheckpoints()
{
    int success = 0;
    int failed = 0;

    
    QList<QString> connNames;
    {
        QReadLocker locker(&m_rwlock);
        for (const auto& shard : m_shards) {
            if (shard.isLoaded && !shard.connectionName.isEmpty()) {
                connNames.append(shard.connectionName);
            }
        }
    }
    for (const QString& connName : connNames) {
        
        if (m_isDeletingShard.load()) {
            {
                QSqlDatabase db = QSqlDatabase::database(connName);
                QString delPath = deletingShardPathLocked();
                if (db.isValid() && !delPath.isEmpty() &&
                    normalizePath(db.databaseName()) == delPath) {
                    continue;
                }
            }
        }
        QSqlDatabase db = QSqlDatabase::database(connName);
        if (db.isOpen()) {
            QSqlQuery query(db);
            if (query.exec("PRAGMA wal_checkpoint(TRUNCATE)")) {
                success++;
            } else {
                failed++;
                qWarning() << "ShardManager::flushAllCheckpoints: Failed for" << db.databaseName();
            }
        }
    }

    auto& dbm = DatabaseManager::instance();
    if (dbm.isConnected()) {
        QSqlDatabase baseDb = dbm.getDatabase();
        if (baseDb.isOpen()) {
            QSqlQuery query(baseDb);
            if (query.exec("PRAGMA wal_checkpoint(TRUNCATE)")) {
                success++;
            } else {
                failed++;
                qWarning() << "ShardManager::flushAllCheckpoints: Failed for base.db";
            }
        }
    }

    qDebug() << "ShardManager::flushAllCheckpoints: Success:" << success << "Failed:" << failed;
}

bool ShardManager::isActiveShardWritable() const
{
    QReadLocker locker(&m_rwlock);
    if (m_activeShardIndex < 0 || m_activeShardIndex >= m_shards.size()) {
        return false;
    }
    return !m_shards[m_activeShardIndex].isWriteTerminated;
}

bool ShardManager::terminateActiveShardAndRotate()
{
    QWriteLocker locker(&m_rwlock);
    if (m_activeShardIndex < 0 || m_activeShardIndex >= m_shards.size()) {
        return false;
    }

    
    if (m_shards[m_activeShardIndex].isWriteTerminated) {
        locker.unlock();
        return createNewShard();
    }

    
    QString oldShardPath = m_shards[m_activeShardIndex].filePath;

    
    m_shards[m_activeShardIndex].isWriteTerminated = true;
    m_shards[m_activeShardIndex].isActive = false;
    qWarning() << "ShardManager: Terminating writes to shard:"
               << m_shards[m_activeShardIndex].filePath
               << "size:" << m_shards[m_activeShardIndex].fileSize;

    
    QSqlDatabase oldDb = QSqlDatabase::database(m_shards[m_activeShardIndex].connectionName);
    if (oldDb.isOpen()) {
        auto& svm = SchemaVersionManager::instance();
        QSqlQuery q(oldDb);
        for (const auto& pragma : svm.getShardPragmaStatements(false, false)) {
            q.exec(pragma);
        }
    }

    locker.unlock();

    
    scheduleVacuumForShard(normalizePath(oldShardPath));

    
    bool created = createNewShard();
    if (!created) {
        qCritical() << "ShardManager: Failed to create new shard after terminating old one";
        
        
    }

    
    scheduleSaveShardRegistry();

    return created;
}

bool ShardManager::checkAndRotate()
{
    
    
    
    
    if (QThread::currentThread() != QCoreApplication::instance()->thread()) {
        qCritical() << "ShardManager::checkAndRotate: Must be called from main thread";
        return false;
    }

    QWriteLocker locker(&m_rwlock);
    if (m_activeShardIndex < 0 || m_activeShardIndex >= m_shards.size()) {
        
        locker.unlock();
        return createNewShard();
    }

    
    if (m_shards[m_activeShardIndex].isWriteTerminated) {
        locker.unlock();
        return createNewShard();
    }

    
    
    QDateTime now = QDateTime::currentDateTime();
    bool needRefresh = true;
    qint64 lastCheckMs = m_lastRotateCheckTimeMs.load(std::memory_order_acquire);
    if (lastCheckMs > 0) {
        qint64 elapsedSecs = (now.toMSecsSinceEpoch() - lastCheckMs) / 1000;
        qint64 cachedSize = m_cachedActiveShardSize.load(std::memory_order_acquire);
        
        if (elapsedSecs < ROTATE_CHECK_INTERVAL_SEC &&
            cachedSize > 0 &&
            cachedSize < SIZE_THRESHOLD - ROTATE_CHECK_DELTA) {
            needRefresh = false;
        }
    }

    if (needRefresh) {
        updateShardFileSize(m_shards[m_activeShardIndex]);
        m_cachedActiveShardSize.store(m_shards[m_activeShardIndex].fileSize, std::memory_order_release);
        m_lastRotateCheckTimeMs.store(now.toMSecsSinceEpoch(), std::memory_order_release);
    }

    
    qint64 effectiveSize = needRefresh ? m_shards[m_activeShardIndex].fileSize : m_cachedActiveShardSize.load(std::memory_order_acquire);
    if (effectiveSize >= SIZE_THRESHOLD) {
        
        if (!needRefresh) {
            updateShardFileSize(m_shards[m_activeShardIndex]);
            m_cachedActiveShardSize.store(m_shards[m_activeShardIndex].fileSize, std::memory_order_release);
            m_lastRotateCheckTimeMs.store(now.toMSecsSinceEpoch(), std::memory_order_release);
            if (m_shards[m_activeShardIndex].fileSize < SIZE_THRESHOLD) {
                return true;
            }
        }
        qDebug() << "ShardManager: Active shard size"
                 << m_shards[m_activeShardIndex].fileSize
                 << "exceeds threshold, rotating...";
        locker.unlock();
        return terminateActiveShardAndRotate();
    }

    return true;
}

bool ShardManager::createNewShard()
{
    QWriteLocker locker(&m_rwlock);

    
    if (!hasSufficientDiskSpace()) {
        qint64 available = getAvailableDiskSpace();
        qWarning() << "ShardManager: Insufficient disk space for new shard. Available:" << available;
        locker.unlock();
        emit diskSpaceWarning(available);
        return false;
    }

    
    const QString baseFileName = generateShardFileName();
    const QString baseName = QFileInfo(baseFileName).completeBaseName();
    QString fileName = baseFileName;
    QString filePath = QDir(m_dbDir).filePath(fileName);
    auto candidateConflicts = [this](const QString& candidatePath) {
        const QString normalizedCandidate = normalizePath(candidatePath);
        if (QFileInfo::exists(normalizedCandidate)) return true;
        return std::any_of(m_shards.cbegin(), m_shards.cend(),
                           [&normalizedCandidate](const ShardInfo& shard) {
                               return normalizePath(shard.filePath) == normalizedCandidate;
                           });
    };
    for (int sequence = 1; candidateConflicts(filePath); ++sequence) {
        fileName = QStringLiteral("%1_%2%3").arg(baseName).arg(sequence).arg(SHARD_FILENAME_SUFFIX);
        filePath = QDir(m_dbDir).filePath(fileName);
    }
    const bool fileExistedBeforeOpen = QFileInfo::exists(filePath);

    ShardInfo info;
    info.filePath = filePath;
    info.createdAt = QDateTime::currentDateTime();
    info.sequence = shardSequenceFromFileName(fileName);
    info.isActive = true;
    info.isLoaded = false;
    info.fileSize = 0;

    if (!openShard(info)) {
        qWarning() << "ShardManager: Failed to open new shard:" << filePath;
        locker.unlock();
        
        if (!fileExistedBeforeOpen && QFile::exists(filePath)) {
            QFile::remove(filePath);
        }
        emit error(QString("Failed to create new shard: %1").arg(filePath));
        return false;
    }

    
    bool tablesCreated = false;
    {
        QSqlDatabase db = QSqlDatabase::database(info.connectionName);
        tablesCreated = createShardTables(db);
        if (!tablesCreated) {
            qWarning() << "ShardManager: Failed to create tables in new shard";
            locker.unlock();
            emit error("Failed to create tables in new shard");
            db.close();
        }
    }
    
    if (!tablesCreated) {
        unregisterConnAndRemoveDatabase(info.connectionName);
        QFile::remove(filePath);
        return false;
    }

    
    writeRotationLog(filePath, m_activeShardIndex >= 0 && m_activeShardIndex < m_shards.size()
                     ? m_shards[m_activeShardIndex].filePath : QString());

    
    if (m_activeShardIndex >= 0 && m_activeShardIndex < m_shards.size()) {
        
        updateShardFileSize(m_shards[m_activeShardIndex]);
        m_shards[m_activeShardIndex].isActive = false;

        
        
        
        
        
        QSqlDatabase oldDb = QSqlDatabase::database(m_shards[m_activeShardIndex].connectionName);
        if (oldDb.isOpen()) {
            auto& svm = SchemaVersionManager::instance();
            QSqlQuery q(oldDb);
            for (const auto& pragma : svm.getShardPragmaStatements(false, false)) {
                if (!q.exec(pragma)) {
                    qWarning() << "ShardManager: PRAGMA failed on old shard:" << q.lastError().text();
                }
            }
        }
    }

    
    m_shards.prepend(info);
    m_activeShardIndex = 0;
    m_dbListCacheDirty = true;

    
    {
        auto& dbMgr = DatabaseManager::instance();
        QSqlDatabase baseDb = dbMgr.getDatabase();
        if (baseDb.isOpen()) {
            createRegistryTable(baseDb);
        }
    }
    
    
    
    m_rotationLogNeedsClear.store(true, std::memory_order_release);
    scheduleSaveShardRegistry();

    locker.unlock();
    emit shardCreated(filePath);
    
    m_cachedActiveShardSize.store(0, std::memory_order_release);
    m_lastRotateCheckTimeMs.store(0, std::memory_order_release);
    qDebug() << "ShardManager: New shard created:" << filePath;
    qInfo() << "ShardManager: Shard rotation completed, new active shard:" << fileName;

    return true;
}

void ShardManager::deleteShardAsync(const QString& filePath)
{
    
    if (m_isDeletingShard.load()) {
        qWarning() << "ShardManager: Another shard deletion is in progress, rejecting request for:" << filePath;
        emit shardDeleteFinished(false, filePath, tr("Another shard deletion is in progress"));
        return;
    }

    QString normalizedPath = normalizePath(filePath);

    
    
    
    QString earlyFailure;
    {
        QReadLocker locker(&m_rwlock);
        
        
        
        bool isActive = false;
        bool found = false;
        for (int i = 0; i < m_shards.size(); ++i) {
            if (normalizePath(m_shards[i].filePath) == normalizedPath) {
                found = true;
                if (m_shards[i].isActive) isActive = true;
                break;
            }
        }
        if (isActive) {
            qWarning() << "ShardManager: Cannot delete active shard";
            earlyFailure = tr("Cannot delete the active shard");
        } else if (!found) {
            qWarning() << "ShardManager: Shard not found:" << filePath;
            earlyFailure = tr("Shard file not found: %1").arg(filePath);
        }
    }
    if (!earlyFailure.isEmpty()) {
        emit shardDeleteFinished(false, filePath, earlyFailure);
        return;
    }

    QPointer<ShardManager> safeThis = this;
    
    trackFuture(QtConcurrent::run([safeThis, filePath]() {
        if (!safeThis) return;
        QString errorMsg;
        bool success = safeThis->deleteShardSync(filePath, &errorMsg);
        QMetaObject::invokeMethod(safeThis, [safeThis, success, filePath, errorMsg]() {
            if (!safeThis) return;
            emit safeThis->shardDeleteFinished(success, filePath, errorMsg);
        }, Qt::QueuedConnection);
    }));
}

void ShardManager::registerConnToPath(const QString& connName, const QString& filePath)
{
    QMutexLocker locker(&m_connTrackerMutex);
    m_connToPath[connName] = normalizePath(filePath);
}

void ShardManager::unregisterConnAndRemoveDatabase(const QString& connName)
{
    {
        QMutexLocker locker(&m_connTrackerMutex);
        m_connToPath.remove(connName);
        m_threadConnOwners.remove(connName);
        m_threadConnLastAccess.remove(connName);
    }

    
    
    
    
    
    if (m_rwlock.tryLockForWrite(0)) {
        for (int i = m_cachedDbList.size() - 1; i >= 0; --i) {
            if (m_cachedDbList[i].connectionName() == connName) {
                m_cachedDbList.removeAt(i);
                m_dbListCacheDirty = true;
            }
        }
        m_rwlock.unlock();
    }

    QSqlDatabase::removeDatabase(connName);
}

int ShardManager::forceCloseAllForFile(const QString& normalizedPath, int* deferredCount)
{
    int closedCount = 0;
    int deferred = 0;

    
    
    {
        QWriteLocker locker(&m_rwlock);
        for (int i = m_cachedDbList.size() - 1; i >= 0; --i) {
            if (m_cachedDbList[i].isValid() &&
                normalizePath(m_cachedDbList[i].databaseName()) == normalizedPath) {
                m_cachedDbList.removeAt(i);
            }
        }
        m_dbListCacheDirty = true;
    }

    
    
    
    QStringList connsToClose;
    QHash<QString, Qt::HANDLE> connThreadOwners; 
    {
        QMutexLocker connLocker(&m_connTrackerMutex);
        for (auto it = m_connToPath.constBegin(); it != m_connToPath.constEnd(); ++it) {
            if (it.value() != normalizedPath) continue;
            const QString connName = it.key();
            const Qt::HANDLE ownerThread = m_threadConnOwners.value(connName, nullptr);
            
            
            
            if (ownerThread != nullptr && ownerThread != QThread::currentThreadId() &&
                m_threadDbScopeDepth.value(ownerThread, 0) > 0) {
                m_closeRequestedConns.insert(connName);
                ++deferred;
                continue;
            }
            connsToClose.append(connName);
            connThreadOwners[connName] = ownerThread;
        }
        
        for (const QString& name : connsToClose) {
            m_connToPath.remove(name);
            m_threadConnOwners.remove(name);
            m_threadConnLastAccess.remove(name);
        }
    }
    if (deferredCount) *deferredCount = deferred;

    
    QSet<QString> deferredConns;
    {
        QMutexLocker connLocker(&m_connTrackerMutex);
        deferredConns = m_closeRequestedConns;
    }

    
    
    
    QStringList pooledConnsToRemove;
    {
        QMutexLocker poolLocker(&m_poolMutex);
        for (auto poolIt = m_tempConnPool.begin(); poolIt != m_tempConnPool.end(); ++poolIt) {
            for (int i = poolIt->size() - 1; i >= 0; --i) {
                auto& pooled = (*poolIt)[i];
                if (normalizePath(pooled.dbPath) == normalizedPath) {
                    QString connName = pooled.db.connectionName();
                    if (pooled.db.isValid() && pooled.db.isOpen()) {
                        pooled.db.close();
                    }
                    poolIt->removeAt(i); 
                    pooledConnsToRemove.append(connName);
                    closedCount++;
                    qDebug() << "ShardManager::forceCloseAllForFile: Closed pooled connection:" << connName;
                }
            }
        }
    }
    
    for (const QString& connName : pooledConnsToRemove) {
        unregisterConnAndRemoveDatabase(connName);
    }

    
    
    {
        QMutexLocker tempLocker(&m_tempConnMutex);
        for (const QString& name : connsToClose) {
            m_tempConnNames.remove(name);
        }
    }

    
    
    {
        QStringList allConns = QSqlDatabase::connectionNames();
        QSet<QString> alreadyFound;
        for (const QString& connName : connsToClose) alreadyFound.insert(connName);
        for (const QString& connName : pooledConnsToRemove) alreadyFound.insert(connName);

        for (const QString& connName : allConns) {
            if (connName == "DataCloneProDB") continue;
            if (alreadyFound.contains(connName)) continue;
            
            if (deferredConns.contains(connName)) continue;

            
            QString connPath;
            {
                QMutexLocker connLocker(&m_connTrackerMutex);
                connPath = m_connToPath.value(connName, QString());
            }
            if (connPath == normalizedPath) {
                connsToClose.append(connName);
                
                QMutexLocker connLocker(&m_connTrackerMutex);
                m_connToPath.remove(connName);
                m_threadConnOwners.remove(connName);
                m_threadConnLastAccess.remove(connName);
            }
        }
    }

    
    
    
    Qt::HANDLE currentThreadId = QThread::currentThreadId();
    QStringList sameThreadConns;
    QStringList otherThreadConns;

    {
        QMutexLocker connLocker(&m_connTrackerMutex);
        for (const QString& connName : connsToClose) {
            
            Qt::HANDLE ownerThread = connThreadOwners.value(connName, nullptr);
            
            if (ownerThread == nullptr && m_threadConnOwners.contains(connName)) {
                ownerThread = m_threadConnOwners.value(connName);
            }
            if (ownerThread == currentThreadId || ownerThread == nullptr) {
                sameThreadConns.append(connName);
            } else {
                otherThreadConns.append(connName);
            }
        }
    }

    
    for (const QString& connName : sameThreadConns) {
        {
            QSqlDatabase db = QSqlDatabase::database(connName);
            if (db.isValid() && db.isOpen()) {
                {
                    QSqlQuery query(db);
                    query.exec("PRAGMA wal_checkpoint(TRUNCATE)");
                } 
                db.close();
            }
        } 
        unregisterConnAndRemoveDatabase(connName);
        closedCount++;
        qDebug() << "ShardManager::forceCloseAllForFile: Closed same-thread connection:" << connName;
    }

    
    
    
    
    if (!otherThreadConns.isEmpty()) {
        QPointer<ShardManager> safeThis = this;
        QStringList connsCopy = otherThreadConns; 
        
        auto otherThreadClosed = std::make_shared<std::atomic<int>>(0);
        int totalToClose = connsCopy.size();

        if (thread() == QThread::currentThread()) {
            
            for (const QString& connName : connsCopy) {
                {
                    QSqlDatabase db = QSqlDatabase::database(connName);
                    if (db.isValid() && db.isOpen()) {
                        {
                            QSqlQuery query(db);
                            query.exec("PRAGMA wal_checkpoint(TRUNCATE)");
                        } 
                        db.close();
                    }
                } 
                unregisterConnAndRemoveDatabase(connName);
                otherThreadClosed->fetch_add(1);
                qDebug() << "ShardManager::forceCloseAllForFile: Closed other-thread connection:" << connName;
            }
        } else {
            
            QMetaObject::invokeMethod(this, [safeThis, connsCopy, otherThreadClosed]() {
                if (!safeThis) return;
                for (const QString& connName : connsCopy) {
                    {
                        QSqlDatabase db = QSqlDatabase::database(connName);
                        if (db.isValid() && db.isOpen()) {
                            {
                                QSqlQuery query(db);
                                query.exec("PRAGMA wal_checkpoint(TRUNCATE)");
                            } 
                            db.close();
                        }
                    } 
                    safeThis->unregisterConnAndRemoveDatabase(connName);
                    otherThreadClosed->fetch_add(1);
                    qDebug() << "ShardManager::forceCloseAllForFile: Closed other-thread connection (via main thread):" << connName;
                }
            }, Qt::QueuedConnection);  

            
            
            
            
            
            
            
            
            QElapsedTimer timer;
            timer.start();
            while (otherThreadClosed->load() < totalToClose && timer.elapsed() < 10000) {
                QThread::msleep(10);
            }
            if (otherThreadClosed->load() < totalToClose) {
                qWarning() << "ShardManager::forceCloseAllForFile: Timeout waiting for main thread to close"
                           << (totalToClose - otherThreadClosed->load()) << "connection(s) for"
                           << normalizedPath << "(queued close will still complete asynchronously)";
            }
        }

        closedCount += otherThreadClosed->load();
    }

    return closedCount;
}

int ShardManager::closeShardConnections(const QString& normalizedPath)
{
    return forceCloseAllForFile(normalizedPath);
}

bool ShardManager::reopenShardConnection(const QString& normalizedPath)
{
    QWriteLocker locker(&m_rwlock);
    for (int i = 0; i < m_shards.size(); ++i) {
        if (normalizePath(m_shards[i].filePath) == normalizedPath) {
            m_shards[i].isLoaded = false;
            bool result = openShard(m_shards[i]);
            if (result) {
                updateShardFileSize(m_shards[i]);
            }
            return result;
        }
    }
    return false;
}

void ShardManager::scheduleVacuumForShard(const QString& normalizedPath)
{
    QMutexLocker locker(&m_vacuumMutex);
    if (!m_pendingVacuumShardPaths.contains(normalizedPath)) {
        m_pendingVacuumShardPaths.append(normalizedPath);
        qDebug() << "ShardManager: Scheduled VACUUM for shard:" << normalizedPath;
    }
}

void ShardManager::vacuumPendingShards()
{
    if (m_vacuumingShard.load()) return;
    if (m_isDeletingShard.load()) return;

    QStringList pathsToVacuum;
    {
        QMutexLocker locker(&m_vacuumMutex);
        if (m_pendingVacuumShardPaths.isEmpty()) return;
        pathsToVacuum = std::move(m_pendingVacuumShardPaths);
        m_pendingVacuumShardPaths.clear();
    }

    m_vacuumingShard.store(true);

    
    
    
    QPointer<ShardManager> safeThis = this;
    trackFuture(QtConcurrent::run([safeThis, pathsToVacuum]() {
        if (!safeThis) return;
        for (int i = 0; i < pathsToVacuum.size(); ++i) {
            if (!safeThis) break;
            const QString& path = pathsToVacuum[i];
            
            
            if (!QFile::exists(path)) {
                qWarning() << "ShardManager: Auto VACUUM skipped, shard file no longer exists:" << path;
                continue;
            }
            if (safeThis->m_shuttingDown.load() || safeThis->m_isDeletingShard.load()) {
                
                QMutexLocker locker(&safeThis->m_vacuumMutex);
                for (int j = i; j < pathsToVacuum.size(); ++j) {
                    if (!safeThis->m_pendingVacuumShardPaths.contains(pathsToVacuum[j])) {
                        safeThis->m_pendingVacuumShardPaths.append(pathsToVacuum[j]);
                    }
                }
                break;
            }

            
            int deferredCount = 0;
            int closedCount = safeThis->forceCloseAllForFile(path, &deferredCount);
            qDebug() << "ShardManager: Closed" << closedCount << "connections for auto VACUUM:" << path
                     << "deferred:" << deferredCount;

            
            QThread::msleep(100);

            
            QString connName = QString("VACUUM_AUTO_%1").arg(reinterpret_cast<quintptr>(QThread::currentThreadId()));
            {
                QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", connName);
                db.setDatabaseName(path);
                
                
                db.setConnectOptions("QSQLITE_BUSY_TIMEOUT=5000");

                if (db.open()) {
                    qint64 beforeSize = QFileInfo(path).size();

                    QSqlQuery q(db);
                    q.exec("PRAGMA wal_checkpoint(TRUNCATE)");

                    if (q.exec("VACUUM")) {
                        
                        q.exec("PRAGMA wal_checkpoint(TRUNCATE)");
                        qint64 afterSize = QFileInfo(path).size();
                        qDebug() << "ShardManager: Auto VACUUM succeeded for" << path
                                 << "before:" << (beforeSize / 1024.0 / 1024.0) << "MB"
                                 << "after:" << (afterSize / 1024.0 / 1024.0) << "MB";
                    } else {
                        qWarning() << "ShardManager: Auto VACUUM failed for" << path
                                   << ":" << q.lastError().text();
                        
                        if (deferredCount > 0) {
                            safeThis->scheduleVacuumForShard(path);
                        }
                    }
                    db.close();
                } else {
                    qWarning() << "ShardManager: Failed to open database for auto VACUUM:" << path
                               << db.lastError().text();
                }
            }
            QSqlDatabase::removeDatabase(connName);

            
            QMetaObject::invokeMethod(safeThis, [safeThis, path]() {
                if (!safeThis) return;
                safeThis->reopenShardConnection(path);
            }, Qt::QueuedConnection);
        }

        if (safeThis) safeThis->m_vacuumingShard.store(false);
    }));
}

bool ShardManager::deleteShardSync(const QString& filePath, QString* errorMsg)
{
    auto setError = [&](const QString& msg) {
        if (errorMsg) *errorMsg = msg;
    };

    
    QPointer<ShardManager> safeThis = this;

    QString normalizedPath = normalizePath(filePath);

    
    m_isDeletingShard.store(true);
    {
        QMutexLocker locker(&m_deletingShardMutex);
        m_deletingShardPath = normalizedPath;
    }

    
    
    
    
    if (thread() != QThread::currentThread()) {
        QMetaObject::invokeMethod(safeThis, [safeThis, filePath]() {
            if (!safeThis) return;
            emit safeThis->shardAboutToBeDeleted(filePath);
        }, Qt::QueuedConnection);
        
        QThread::msleep(100);
    } else {
        emit shardAboutToBeDeleted(filePath);
    }

    int index = -1;
    QString shardFilePath;

    
    
    {
        QWriteLocker locker(&m_rwlock);

        
        
        
        for (int i = 0; i < m_shards.size(); ++i) {
            if (normalizePath(m_shards[i].filePath) == normalizedPath) {
                if (m_shards[i].isActive) {
                    qWarning() << "ShardManager: Cannot delete active shard";
                    locker.unlock();
                    m_isDeletingShard.store(false);
                    { QMutexLocker locker(&m_deletingShardMutex); m_deletingShardPath.clear(); }
                    setError(tr("Cannot delete the active shard"));
                    QMetaObject::invokeMethod(safeThis, [safeThis]() { if (!safeThis) return; emit safeThis->error("Cannot delete the active shard"); }, Qt::QueuedConnection);
                    return false;
                }
                break;
            }
        }
        for (int i = 0; i < m_shards.size(); ++i) {
            if (normalizePath(m_shards[i].filePath) == normalizedPath) {
                index = i;
                shardFilePath = m_shards[i].filePath;
                break;
            }
        }

        if (index < 0) {
            qWarning() << "ShardManager: Shard not found:" << filePath;
            m_isDeletingShard.store(false);
            { QMutexLocker locker(&m_deletingShardMutex); m_deletingShardPath.clear(); }
            setError(tr("Shard file not found: %1").arg(filePath));
            return false;
        }

        
        m_cachedDbList.clear();
        m_dbListCacheDirty = true;

        
        
        m_shards[index].isLoaded = false;
        m_shards[index].connectionName.clear();
    }

    
    
    
    
    bool deleteCommitted = false;
    struct DeleteStateGuard {
        std::function<void()> restore;
        const bool* committed;
        ~DeleteStateGuard() { if (!*committed && restore) restore(); }
    };
    const QString savedShardPath = shardFilePath;
    
    
    DeleteStateGuard stateGuard{
        [safeThis, normalizedPath, savedShardPath]() {
            if (!safeThis) return;
            
            safeThis->m_isDeletingShard.store(false);
            { QMutexLocker locker(&safeThis->m_deletingShardMutex); safeThis->m_deletingShardPath.clear(); }
            bool needReopen = false;
            {
                QWriteLocker locker(&safeThis->m_rwlock);
                for (auto& shard : safeThis->m_shards) {
                    if (normalizePath(shard.filePath) != normalizedPath) continue;
                    if (QFile::exists(savedShardPath)) {
                        
                        needReopen = true;
                    }
                    shard.isLoaded = false;
                    safeThis->m_dbListCacheDirty = true;
                    break;
                }
            }
            
            
            if (needReopen) {
                QMetaObject::invokeMethod(safeThis, [safeThis, normalizedPath, savedShardPath]() {
                    if (!safeThis) return;
                    QWriteLocker locker(&safeThis->m_rwlock);
                    for (auto& shard : safeThis->m_shards) {
                        if (normalizePath(shard.filePath) != normalizedPath) continue;
                        if (QFile::exists(savedShardPath)) {
                            safeThis->openShard(shard);
                        }
                        break;
                    }
                }, Qt::QueuedConnection);
            }
            safeThis->setWalCheckpointTimerRunning(true);
        },
        &deleteCommitted
    };

    
    
    setWalCheckpointTimerRunning(false);

    
    
    
    
    
    if (m_shuttingDown.load()) {
        m_isDeletingShard.store(false);
        { QMutexLocker locker(&m_deletingShardMutex); m_deletingShardPath.clear(); }
        return false;
    }
    QThread::msleep(1500);

    
    
    int closedCount = forceCloseAllForFile(normalizedPath);
    qInfo() << "ShardManager: First forceCloseAllForFile closed" << closedCount << "connection(s) for" << filePath;

    
    if (m_shuttingDown.load()) {
        m_isDeletingShard.store(false);
        { QMutexLocker locker(&m_deletingShardMutex); m_deletingShardPath.clear(); }
        return false;
    }
    QThread::msleep(1500);

    
    int forceClosed = forceCloseAllForFile(normalizedPath);
    if (forceClosed > 0) {
        qInfo() << "ShardManager: Second forceCloseAllForFile closed" << forceClosed << "more connection(s)";
        QThread::msleep(300);
        int forceClosed2 = forceCloseAllForFile(normalizedPath);
        if (forceClosed2 > 0) {
            qInfo() << "ShardManager: Third forceCloseAllForFile closed" << forceClosed2 << "more connection(s)";
            QThread::msleep(200);
        }
    }

    
    
    {
        QWriteLocker locker(&m_rwlock);
        index = -1;
        for (int i = 0; i < m_shards.size(); ++i) {
            if (normalizePath(m_shards[i].filePath) == normalizedPath) {
                index = i;
                break;
            }
        }
        if (index < 0) {
            qWarning() << "ShardManager::deleteShard: target shard disappeared from list, aborting" << filePath;
            setError(tr("Shard file not found: %1").arg(filePath));
            m_isDeletingShard.store(false);
            { QMutexLocker locker(&m_deletingShardMutex); m_deletingShardPath.clear(); }
            return false;
        }
    }

    static constexpr int PRE_DELETE_WAIT_MS = 100;
    static constexpr int PRE_DELETE_MAX_RETRIES = 10;
    for (int i = 0; i < PRE_DELETE_MAX_RETRIES; ++i) {
        if (!QFile::exists(shardFilePath)) break;
        QFile testFile(shardFilePath);
        if (testFile.open(QIODevice::ReadWrite)) {
            testFile.close();
            break;
        }
        
        if (i == 2 || i == 5) {
            int extraClosed = forceCloseAllForFile(normalizedPath);
            if (extraClosed > 0) {
                qInfo() << "ShardManager: Retry force-closed" << extraClosed << "connection(s) at attempt" << (i + 1);
            }
        }
        qWarning() << "ShardManager: File still locked, waiting... attempt" << (i + 1);
        QThread::msleep(PRE_DELETE_WAIT_MS);
    }

    QString actualPath = shardFilePath;

    
    
    bool fileRemoved = true;
    if (QFile::exists(actualPath)) {
        fileRemoved = false;
        static constexpr int MAX_DELETE_ATTEMPTS = 25;
        static constexpr int DELETE_RETRY_BASE_MS = 400;
        for (int attempt = 0; attempt < MAX_DELETE_ATTEMPTS; ++attempt) {
            if (m_shuttingDown.load()) {
                m_isDeletingShard.store(false);
                { QMutexLocker locker(&m_deletingShardMutex); m_deletingShardPath.clear(); }
                return false;
            }
            if (QFile::remove(actualPath)) {
                fileRemoved = true;
                break;
            }
#ifdef Q_OS_WIN
            DWORD err = GetLastError();
            qWarning() << "ShardManager: QFile::remove failed (attempt" << (attempt + 1)
                       << "/" << MAX_DELETE_ATTEMPTS << ") error:" << err << "file:" << actualPath;
            if (attempt == 2) {
                QString deletedPath = QFileInfo(actualPath).absolutePath() + "/.deleted_" + QFileInfo(actualPath).fileName();
                if (QFile::rename(actualPath, deletedPath)) {
                    if (MoveFileExW(reinterpret_cast<LPCWSTR>(deletedPath.utf16()), nullptr,
                                    MOVEFILE_DELAY_UNTIL_REBOOT | MOVEFILE_REPLACE_EXISTING)) {
                        qInfo() << "ShardManager: File renamed and scheduled for deletion on reboot:" << deletedPath;
                        fileRemoved = true;
                        break;
                    }
                    qWarning() << "ShardManager: MoveFileExW(DELAY_UNTIL_REBOOT) failed for renamed file, but scan won't match it";
                    fileRemoved = true;
                    break;
                }
                if (MoveFileExW(reinterpret_cast<LPCWSTR>(actualPath.utf16()), nullptr,
                                MOVEFILE_DELAY_UNTIL_REBOOT | MOVEFILE_REPLACE_EXISTING)) {
                    qInfo() << "ShardManager: File scheduled for deletion on reboot:" << actualPath;
                    fileRemoved = true;
                    break;
                }
                err = GetLastError();
                qWarning() << "ShardManager: MoveFileExW(DELAY_UNTIL_REBOOT) also failed, error:" << err;
            }
            
            if (attempt == 4 || attempt == 9 || attempt == 14 || attempt == 19) {
                int delRetryClosed = forceCloseAllForFile(normalizedPath);
                if (delRetryClosed > 0) {
                    qInfo() << "ShardManager: Delete retry force-closed" << delRetryClosed << "connection(s) at attempt" << (attempt + 1);
                    QThread::msleep(200);
                }
            }
            if (attempt == 9) {
                if (MoveFileExW(reinterpret_cast<LPCWSTR>(actualPath.utf16()), nullptr,
                                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                    fileRemoved = true;
                    qInfo() << "ShardManager: MoveFileExW(WRITE_THROUGH) succeeded for:" << actualPath;
                    break;
                }
                err = GetLastError();
                qWarning() << "ShardManager: MoveFileExW(WRITE_THROUGH) also failed, error:" << err;
            }
#endif
            QThread::msleep(DELETE_RETRY_BASE_MS);
        }
        
        
        if (fileRemoved) {
            for (const QString& suffix : {QStringLiteral("-shm"), QStringLiteral("-wal")}) {
                QString sidecarPath = actualPath + suffix;
                if (QFile::exists(sidecarPath)) {
                    for (int attempt = 0; attempt < 5; ++attempt) {
                        if (QFile::remove(sidecarPath)) break;
#ifdef Q_OS_WIN
                        MoveFileExW(reinterpret_cast<LPCWSTR>(sidecarPath.utf16()), nullptr,
                                    MOVEFILE_DELAY_UNTIL_REBOOT | MOVEFILE_REPLACE_EXISTING);
#endif
                        QThread::msleep(200);
                    }
                }
            }
        }
        if (!fileRemoved) {
            qWarning() << "ShardManager: Failed to delete shard file after all retries:" << actualPath;
            qCritical() << "ShardManager: Target normalizedPath:" << normalizedPath;
            
            {
                QStringList allConns = QSqlDatabase::connectionNames();
                QStringList stillOpenConns;
                QHash<QString, QString> connPathSnapshot;
                {
                    QMutexLocker connLocker(&m_connTrackerMutex);
                    connPathSnapshot = m_connToPath;
                }
                for (const QString& cn : allConns) {
                    QString connPath = connPathSnapshot.value(cn, QString());
                    if (connPath.isEmpty()) {
                        
                        continue;
                    }
                    qDebug() << "ShardManager: Conn:" << cn
                             << "normalized:" << connPath
                             << "target:" << normalizedPath
                             << "match:" << (connPath == normalizedPath);
                    if (connPath == normalizedPath) {
                        stillOpenConns << cn;
                    }
                }
                if (!stillOpenConns.isEmpty()) {
                    qCritical() << "ShardManager: Connections still referencing file:" << stillOpenConns;
                } else {
                    qCritical() << "ShardManager: No Qt connections matched normalizedPath, listing m_connToPath:";
                    for (auto it = connPathSnapshot.constBegin(); it != connPathSnapshot.constEnd(); ++it) {
                        qCritical() << "  " << it.key() << "->" << it.value();
                    }
                }
                
                for (const QString& suffix : {QStringLiteral("-shm"), QStringLiteral("-wal")}) {
                    QString sidecarPath = actualPath + suffix;
                    if (QFile::exists(sidecarPath)) {
                        qCritical() << "ShardManager: Sidecar file still exists:" << sidecarPath;
                    }
                }
            }
            setError(tr("Failed to delete shard file after multiple attempts: %1").arg(actualPath));
            QMetaObject::invokeMethod(safeThis, [safeThis, actualPath]() { if (!safeThis) return; emit safeThis->error(QString("Failed to delete shard file: %1").arg(actualPath)); }, Qt::QueuedConnection);
            
            
            return false;
        }
    }

    {
        QWriteLocker locker(&m_rwlock);
        if (index >= 0 && index < m_shards.size() &&
            normalizePath(m_shards[index].filePath) == normalizedPath) {
            m_shards.removeAt(index);
            m_dbListCacheDirty = true;
            
            {
                QMutexLocker locker(&m_vacuumMutex);
                m_pendingVacuumShardPaths.removeAll(normalizedPath);
            }
            if (index == m_activeShardIndex) {
                
                
                m_activeShardIndex = -1;
                
                for (int i = 0; i < m_shards.size(); ++i) {
                    if (m_shards[i].isActive) {
                        m_activeShardIndex = i;
                        break;
                    }
                }
            } else if (index < m_activeShardIndex) {
                m_activeShardIndex--;
            }
        } else {
            qWarning() << "ShardManager: deleteShard index invalidated before removal, skipping m_shards removal";
        }
    }

    
    
    QMetaObject::invokeMethod(safeThis, [safeThis, actualPath, normalizedPath]() {
        if (!safeThis) return;
        {
            auto& dbMgr = DatabaseManager::instance();
            QSqlDatabase db = dbMgr.getDatabase();
            if (db.isOpen()) {
                QSqlQuery query(db);
                query.prepare("DELETE FROM shard_registry WHERE file_path = :path");
                query.bindValue(":path", normalizedPath);
                if (!query.exec()) {
                    qWarning() << "ShardManager: Failed to remove registry entry:" << query.lastError().text();
                }
            }
        }
        safeThis->scheduleSaveShardRegistry();
        emit safeThis->shardDeleted(actualPath);
    }, Qt::QueuedConnection);
    qDebug() << "ShardManager: Shard deleted:" << actualPath;

    setWalCheckpointTimerRunning(true);

    m_isDeletingShard.store(false);
    { QMutexLocker locker(&m_deletingShardMutex); m_deletingShardPath.clear(); }
    
    deleteCommitted = true;
    return true;
}



QList<ShardManager::ShardInfo> ShardManager::getAllShardInfo() const
{
    QReadLocker locker(&m_rwlock);
    return m_shards;
}

QString ShardManager::getActiveDatabasePath() const
{
    QReadLocker locker(&m_rwlock);
    if (m_activeShardIndex >= 0 && m_activeShardIndex < m_shards.size()) {
        return m_shards[m_activeShardIndex].filePath;
    }
    return QString();
}

qint64 ShardManager::getTotalSize() const
{
    QReadLocker locker(&m_rwlock);
    qint64 total = 0;
    for (const auto& shard : m_shards) {
        total += shard.fileSize;
    }
    return total;
}



bool ShardManager::loadArchiveShards()
{
    QWriteLocker locker(&m_rwlock);
    return loadArchiveShardsInternal();
}

bool ShardManager::loadArchiveShardsInternal()
{
    if (m_archiveShardsLoaded) {
        return true;
    }

    qDebug() << "ShardManager: Loading remaining unloaded shards...";

    int loadedCount = 0;
    int failedCount = 0;

    for (auto& shard : m_shards) {
        if (!shard.isLoaded) {
            if (!openShard(shard)) {
                qWarning() << "ShardManager: Failed to load archive shard:" << shard.filePath;
                failedCount++;
                continue;
            }

            QSqlDatabase db = QSqlDatabase::database(shard.connectionName);
            createShardTables(db);

            loadedCount++;
        }
    }

    
    
    m_archiveShardsLoaded = (failedCount == 0);
    m_dbListCacheDirty = true;

    qDebug() << "ShardManager: Unloaded shards loading completed."
             << "Loaded:" << loadedCount << "Failed:" << failedCount;

    return (failedCount == 0);
}

bool ShardManager::areArchiveShardsLoaded() const
{
    QReadLocker locker(&m_rwlock);
    return m_archiveShardsLoaded;
}



qint64 ShardManager::getAvailableDiskSpace() const
{
    QStorageInfo storage(m_dbDir);
    return storage.bytesAvailable();
}

bool ShardManager::hasSufficientDiskSpace() const
{
    return getAvailableDiskSpace() >= MIN_DISK_SPACE;
}



bool ShardManager::scanShardFiles(const QString& dbDir)
{
    QDir dir(dbDir);
    if (!dir.exists()) {
        qWarning() << "ShardManager: Directory does not exist:" << dbDir;
        return false;
    }

    
    QStringList filters;
    filters << SHARD_FILENAME_PREFIX + "*" + SHARD_FILENAME_SUFFIX;
    QFileInfoList fileList = dir.entryInfoList(filters, QDir::Files, QDir::Name);

    
    QFileInfoList filteredList;
    for (const QFileInfo& fileInfo : fileList) {
        if (fileInfo.fileName().compare("dataclonepro_base.db", Qt::CaseInsensitive) == 0) continue;
        if (fileInfo.fileName().startsWith(".deleted_")) continue;
        filteredList.append(fileInfo);
    }

    qDebug() << "ShardManager: Found" << filteredList.size() << "shard file(s) in" << dbDir;

    m_shards.clear();
    m_activeShardIndex = -1;
    m_dbListCacheDirty = true;

    for (const QFileInfo& fileInfo : filteredList) {
        ShardInfo info;
        info.filePath = normalizePath(fileInfo.absoluteFilePath());
        info.fileSize = fileInfo.size();
        info.isActive = false;
        info.isLoaded = false;

        
        info.createdAt = parseTimestampFromFileName(fileInfo.fileName());
        info.sequence = shardSequenceFromFileName(fileInfo.fileName());

        
        if (!info.createdAt.isValid()) {
            info.createdAt = fileInfo.birthTime();
            if (!info.createdAt.isValid()) {
                info.createdAt = fileInfo.lastModified();
            }
        }

        m_shards.append(info);
    }

    
    std::sort(m_shards.begin(), m_shards.end(),
              [](const ShardInfo& a, const ShardInfo& b) {
                  if (a.createdAt != b.createdAt) return a.createdAt > b.createdAt;
                  return a.sequence > b.sequence;
              });

    
    for (int i = 0; i < m_shards.size(); ++i) {
        if (!openShard(m_shards[i])) {
            qWarning() << "ShardManager: Failed to open shard:" << m_shards[i].filePath;
            
            continue;
        }
    }

    
    m_archiveShardsLoaded = std::all_of(m_shards.cbegin(), m_shards.cend(),
                                        [](const ShardInfo& shard) { return shard.isLoaded; });

    
    
    
    QTimer::singleShot(0, this, [this]() {
        
        if (m_isDeletingShard.load()) return;
        QList<QSqlDatabase> allDbs;
        {
            QReadLocker locker(&m_rwlock);
            for (const auto& shard : m_shards) {
                if (shard.isLoaded && !shard.isActive) {
                    allDbs.append(QSqlDatabase::database(shard.connectionName));
                }
            }
        }
        if (!allDbs.isEmpty()) {
            auto& svm = SchemaVersionManager::instance();
            svm.checkAndUpgradeBatch(allDbs, SchemaVersionManager::DatabaseType::WorkShard);
        }
    });

    
    if (!m_shards.isEmpty()) {
        
        for (int i = 0; i < m_shards.size(); ++i) {
            if (m_shards[i].isLoaded) {
                m_shards[i].isActive = true;
                m_activeShardIndex = i;

                
                
                QSqlDatabase db = QSqlDatabase::database(m_shards[i].connectionName);
                if (db.isOpen()) {
                    auto& svm = SchemaVersionManager::instance();
                    QSqlQuery q(db);
                    for (const auto& pragma : svm.getShardPragmaStatements(true, false)) {
                        if (!q.exec(pragma)) {
                            qWarning() << "ShardManager: PRAGMA failed on active shard:" << q.lastError().text();
                        }
                    }
                }

                break;
            }
        }
    }

    return true;
}

bool ShardManager::openShard(ShardInfo& info)
{
    if (info.isLoaded) {
        return true;
    }

    
    if (m_isDeletingShard.load()) {
        QString delPath = deletingShardPathLocked();
        if (!delPath.isEmpty() && normalizePath(info.filePath) == delPath) {
            qWarning() << "ShardManager: Cannot open shard being deleted:" << info.filePath;
            return false;
        }
    }

    
    static std::atomic<int> connectionCounter{0};
    info.connectionName = QString("ShardDB_%1_%2")
                              .arg(connectionCounter.fetch_add(1))
                              .arg(QFileInfo(info.filePath).baseName());

    
    QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", info.connectionName);
    db.setDatabaseName(info.filePath);
    
    db.setConnectOptions("QSQLITE_BUSY_TIMEOUT=5000");

    if (!db.open()) {
        QString err = QString("ShardManager: Failed to open shard: %1 - %2")
                          .arg(info.filePath, db.lastError().text());
        qWarning() << err;
        
        
        db = QSqlDatabase();
        unregisterConnAndRemoveDatabase(info.connectionName);
        info.connectionName.clear();
        return false;
    }

    
    
    QSqlQuery query(db);
    bool isNewShard = true;
    if (query.exec("SELECT count(*) FROM sqlite_master WHERE type='table' AND name NOT LIKE 'sqlite_%'")) {
        if (query.next() && query.value(0).toInt() > 0) {
            isNewShard = false;
        }
    }

    
    
    auto& svm = SchemaVersionManager::instance();
    for (const auto& pragma : svm.getShardPragmaStatements(info.isActive, isNewShard)) {
        if (!query.exec(pragma)) {
            qWarning() << "ShardManager: PRAGMA failed on shard:" << info.filePath << query.lastError().text();
        }
    }

    
    
    
    
    if (!svm.checkAndUpgrade(db, SchemaVersionManager::DatabaseType::WorkShard)) {
        qWarning() << "ShardManager: Schema upgrade failed for shard, refusing to load:" << info.filePath;
        
        
        query.finish();
        db.close();
        db = QSqlDatabase();
        unregisterConnAndRemoveDatabase(info.connectionName);
        info.connectionName.clear();
        return false;
    }

    info.isLoaded = true;

    
    registerConnToPath(info.connectionName, info.filePath);
    
    {
        QMutexLocker connLocker(&m_connTrackerMutex);
        m_threadConnOwners[info.connectionName] = QThread::currentThreadId();
        m_threadConnLastAccess[info.connectionName] = QDateTime::currentDateTime();
    }

    
    updateShardFileSize(info);

    qDebug() << "ShardManager: Opened shard:" << info.filePath
             << "connection:" << info.connectionName;

    return true;
}

bool ShardManager::createShardTables(QSqlDatabase& db)
{
    if (!db.isOpen()) {
        qWarning() << "ShardManager: Cannot create tables - database not open";
        return false;
    }

    
    auto& svm = SchemaVersionManager::instance();

    if (!svm.ensureVersionTable(db, SchemaVersionManager::DatabaseType::WorkShard)) {
        qWarning() << "ShardManager: Failed to ensure version table for shard";
        return false;
    }

    if (!svm.checkAndUpgrade(db, SchemaVersionManager::DatabaseType::WorkShard)) {
        qWarning() << "ShardManager: Failed to check and upgrade shard schema";
        return false;
    }

    qDebug() << "ShardManager: Tables created successfully in" << db.connectionName();
    return true;
}



bool ShardManager::createRegistryTable(QSqlDatabase& db)
{
    if (!db.isOpen()) {
        return false;
    }

    QSqlQuery query(db);

    QString createTable = R"(
        CREATE TABLE IF NOT EXISTS shard_registry (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            file_path TEXT NOT NULL UNIQUE,
            file_name TEXT NOT NULL,
            created_at TEXT NOT NULL,
            file_size INTEGER DEFAULT 0,
            is_active INTEGER DEFAULT 0,
            is_missing INTEGER DEFAULT 0,
            is_write_terminated INTEGER DEFAULT 0,
            last_checked_at TEXT
        )
    )";

    if (!query.exec(createTable)) {
        qWarning() << "ShardManager: Failed to create shard_registry table:" << query.lastError().text();
        return false;
    }

    QString createIndex = R"(
        CREATE INDEX IF NOT EXISTS idx_shard_registry_created_at
            ON shard_registry(created_at)
    )";

    if (!query.exec(createIndex)) {
        qWarning() << "ShardManager: Failed to create shard_registry index:" << query.lastError().text();
    }

    

    return true;
}

bool ShardManager::loadShardRegistry()
{
    
    
    
    
    if (QThread::currentThread() != QCoreApplication::instance()->thread()) {
        qCritical() << "ShardManager::loadShardRegistry: Must be called from main thread "
                       "while holding the m_rwlock write lock";
        return false;
    }

    
    auto& dbMgr = DatabaseManager::instance();
    QSqlDatabase db = dbMgr.getDatabase();
    if (!db.isOpen()) {
        
        if (m_activeShardIndex < 0 || m_activeShardIndex >= m_shards.size()) {
            qDebug() << "ShardManager: No database available for registry load";
            return false;
        }
        db = QSqlDatabase::database(m_shards[m_activeShardIndex].connectionName);
    }
    if (!db.isOpen()) {
        qDebug() << "ShardManager: No open database for registry load";
        return false;
    }

    QSqlQuery query(db);
    if (!query.exec("SELECT file_path, file_name, created_at, file_size, is_active, is_missing, is_write_terminated, last_checked_at FROM shard_registry")) {
        qWarning() << "ShardManager: Failed to load shard registry:" << query.lastError().text();
        
        qInfo() << "ShardManager: Attempting to add missing is_write_terminated column...";
        query.exec("ALTER TABLE shard_registry ADD COLUMN is_write_terminated INTEGER DEFAULT 0");
        if (!query.exec("SELECT file_path, file_name, created_at, file_size, is_active, is_missing, is_write_terminated, last_checked_at FROM shard_registry")) {
            qWarning() << "ShardManager: Still failed to load shard registry after migration:" << query.lastError().text();
            return false;
        }
    }

    
    QHash<QString, int> knownPathToIndex;
    for (int i = 0; i < m_shards.size(); ++i) {
        knownPathToIndex.insert(normalizePath(m_shards[i].filePath), i);
    }

    QStringList missingPaths;

    while (query.next()) {
        QString filePath = query.value(0).toString();
        QString normalizedPath = normalizePath(filePath);
        bool isWriteTerminated = query.value(6).toInt() == 1;

        auto it = knownPathToIndex.find(normalizedPath);
        if (it != knownPathToIndex.end()) {
            
            int idx = it.value();
            if (isWriteTerminated && !m_shards[idx].isWriteTerminated) {
                m_shards[idx].isWriteTerminated = true;
                
                m_shards[idx].isActive = false;
                qDebug() << "ShardManager: Synced isWriteTerminated from registry for shard:" << normalizedPath;
            }
        } else {
            
            if (QFile::exists(normalizedPath)) {
                
                
                QString normalizedDir = normalizePath(m_dbDir);
                if (!normalizedPath.startsWith(normalizedDir + "/") &&
                    !normalizedPath.startsWith(normalizedDir + "\\")) {
                    qWarning() << "ShardManager: Skipping shard from registry outside dbDir:"
                               << normalizedPath << "(dbDir:" << m_dbDir << ")";
                    continue;
                }
                ShardInfo info;
                info.filePath = normalizedPath;
                info.createdAt = QDateTime::fromString(query.value(2).toString(), Qt::ISODate);
                info.fileSize = query.value(3).toLongLong();
                info.isActive = false;
                info.isLoaded = false;
                info.isWriteTerminated = query.value(6).toInt() == 1;
                
                if (info.isWriteTerminated) {
                    info.isActive = false;
                }
                if (openShard(info)) {
                    QSqlDatabase shardDb = QSqlDatabase::database(info.connectionName);
                    createShardTables(shardDb);
                    qDebug() << "ShardManager: Loaded shard from registry:" << normalizedPath;
                } else {
                    qWarning() << "ShardManager: Failed to open shard from registry:" << normalizedPath;
                }
                m_shards.append(info);
                knownPathToIndex.insert(normalizedPath, m_shards.size() - 1);
            } else {
                missingPaths.append(normalizedPath);
                qWarning() << "ShardManager: Shard file missing, removing from registry:" << filePath;
            }
        }
    }

    
    if (!missingPaths.isEmpty()) {
        for (const QString& missingPath : missingPaths) {
            QSqlQuery delQuery(db);
            delQuery.prepare("DELETE FROM shard_registry WHERE file_path = :path");
            delQuery.bindValue(":path", missingPath);
            if (!delQuery.exec()) {
                qWarning() << "ShardManager: Failed to remove missing registry entry:" << missingPath << delQuery.lastError().text();
            }
        }
        qDebug() << "ShardManager: Cleaned" << missingPaths.size() << "missing entries from registry";
    }

    qDebug() << "ShardManager: Registry loaded, total shards:" << m_shards.size();

    
    if (m_activeShardIndex >= 0 && m_activeShardIndex < m_shards.size()
        && m_shards[m_activeShardIndex].isWriteTerminated) {
        qWarning() << "ShardManager: Active shard was terminated, finding new active shard";
        m_shards[m_activeShardIndex].isActive = false;
        m_activeShardIndex = -1;
        
        for (int i = 0; i < m_shards.size(); ++i) {
            if (m_shards[i].isLoaded && !m_shards[i].isWriteTerminated) {
                m_shards[i].isActive = true;
                m_activeShardIndex = i;
                
                QSqlDatabase db = QSqlDatabase::database(m_shards[i].connectionName);
                if (db.isOpen()) {
                    auto& svm = SchemaVersionManager::instance();
                    QSqlQuery q(db);
                    for (const auto& pragma : svm.getShardPragmaStatements(true, false)) {
                        q.exec(pragma);
                    }
                }
                qDebug() << "ShardManager: New active shard:" << m_shards[i].filePath;
                break;
            }
        }
        
        if (m_activeShardIndex < 0) {
            qWarning() << "ShardManager: No writable shard available after registry load";
        }
    }

    return true;
}

bool ShardManager::saveShardRegistry()
{
    if (QThread::currentThread() != QCoreApplication::instance()->thread()) {
        qCritical() << "ShardManager::saveShardRegistry: Must be called from main thread";
        return false;
    }
    
    auto& dbMgr = DatabaseManager::instance();
    QSqlDatabase db = dbMgr.getDatabase();
    if (!db.isOpen()) {
        
        if (m_activeShardIndex < 0 || m_activeShardIndex >= m_shards.size()) {
            return false;
        }
        db = QSqlDatabase::database(m_shards[m_activeShardIndex].connectionName);
    }
    if (!db.isOpen()) {
        return false;
    }

    
    createRegistryTable(db);

    QString now = QDateTime::currentDateTime().toString(Qt::ISODate);

    
    
    
    
    QList<ShardInfo> shardsCopy;
    {
        QReadLocker readLocker(&m_rwlock);
        shardsCopy = m_shards;
    }

    
    if (!db.transaction()) {
        qWarning() << "ShardManager: Failed to begin transaction for registry save";
        return false;
    }

    bool success = true;
    for (const auto& shard : shardsCopy) {
        QSqlQuery query(db);
        query.prepare(R"(
            INSERT INTO shard_registry
                (file_path, file_name, created_at, file_size, is_active, is_missing, is_write_terminated, last_checked_at)
            VALUES
                (:file_path, :file_name, :created_at, :file_size, :is_active, :is_missing, :is_write_terminated, :last_checked_at)
            ON CONFLICT(file_path) DO UPDATE SET
                file_name = excluded.file_name,
                created_at = excluded.created_at,
                file_size = excluded.file_size,
                is_active = excluded.is_active,
                is_missing = excluded.is_missing,
                is_write_terminated = excluded.is_write_terminated,
                last_checked_at = excluded.last_checked_at
        )");

        QFileInfo fi(shard.filePath);
        
        QString normalizedFilePath = normalizePath(shard.filePath);
        query.bindValue(":file_path", normalizedFilePath);
        query.bindValue(":file_name", fi.fileName());
        query.bindValue(":created_at", shard.createdAt.toString(Qt::ISODate));
        query.bindValue(":file_size", shard.fileSize);
        query.bindValue(":is_active", shard.isActive ? 1 : 0);
        query.bindValue(":is_missing", QFile::exists(shard.filePath) ? 0 : 1);
        query.bindValue(":is_write_terminated", shard.isWriteTerminated ? 1 : 0);
        query.bindValue(":last_checked_at", now);

        if (!query.exec()) {
            qWarning() << "ShardManager: Failed to save shard to registry:" << shard.filePath
                       << query.lastError().text();
            success = false;
            break;
        }
    }

    if (success) {
        if (!db.commit()) {
            qWarning() << "ShardManager: Failed to commit registry transaction";
            db.rollback();
            return false;
        }
    } else {
        db.rollback();
        return false;
    }

    qDebug() << "ShardManager: Registry saved with" << shardsCopy.size() << "entries";
    {
        QMutexLocker locker(&m_registryMutex);
        m_registryDirty = false;
        m_registrySavePending = false;
        m_registrySaveRetryCount = 0;
    }

    
    
    
    if (m_rotationLogNeedsClear.exchange(false)) {
        clearRotationLog();
        qDebug() << "ShardManager: Rotation log cleared after registry persisted";
    }
    return true;
}

void ShardManager::scheduleSaveShardRegistry()
{
    

    
    
    
    
    QThread* mainThread = QCoreApplication::instance()
                              ? QCoreApplication::instance()->thread()
                              : nullptr;
    if (mainThread && QThread::currentThread() != mainThread) {
        QMetaObject::invokeMethod(this, [this]() {
            scheduleSaveShardRegistry();
        }, Qt::QueuedConnection);
        return;
    }

    {
        QMutexLocker locker(&m_registryMutex);
        m_registryDirty = true;
        if (m_registrySavePending) {
            return; 
        }
        m_registrySavePending = true;
    }

    if (!m_registrySaveTimer) {
        m_registrySaveTimer = new QTimer(this);
        m_registrySaveTimer->setSingleShot(true);
        connect(m_registrySaveTimer, &QTimer::timeout, this, [this]() {
            bool shouldSave = false;
            {
                QMutexLocker locker(&m_registryMutex);
                shouldSave = m_registryDirty;
            }
            if (!shouldSave) {
                QMutexLocker locker(&m_registryMutex);
                m_registrySavePending = false;
                m_registrySaveRetryCount = 0;
                return;
            }

            const bool saved = saveShardRegistry();
            if (saved) {
                
                return;
            }

            
            
            int retry = 0;
            {
                QMutexLocker locker(&m_registryMutex);
                m_registrySavePending = false;
                m_registrySaveRetryCount++;
                retry = m_registrySaveRetryCount;
            }
            if (retry <= REGISTRY_SAVE_MAX_RETRIES) {
                const int backoffMs = REGISTRY_SAVE_DELAY_MS * (1 << qMin(retry, 4));
                qWarning() << "ShardManager: Registry save failed, retry" << retry
                           << "in" << backoffMs << "ms";
                QTimer::singleShot(backoffMs, this, [this]() {
                    scheduleSaveShardRegistry();
                });
            } else {
                qCritical() << "ShardManager: Registry save failed after"
                            << REGISTRY_SAVE_MAX_RETRIES << "retries, giving up";
                QMutexLocker locker(&m_registryMutex);
                m_registrySaveRetryCount = 0;  
            }
        });
    }
    m_registrySaveTimer->start(REGISTRY_SAVE_DELAY_MS);
}



void ShardManager::writeRotationLog(const QString& newShardPath, const QString& oldShardPath)
{
    
    const QString logPath = m_dbDir + "/.shard_rotation.log";
    const QString tmpPath = logPath + ".tmp";
    {
        QFile tmp(tmpPath);
        if (!tmp.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
            qWarning() << "ShardManager: Failed to write rotation log:" << tmpPath;
            return;
        }
        QTextStream stream(&tmp);
        stream << "status=rotating\n";
        stream << "new_shard=" << newShardPath << "\n";
        stream << "old_shard=" << oldShardPath << "\n";
        stream << "timestamp=" << QDateTime::currentDateTime().toString(Qt::ISODate) << "\n";
        stream.flush();
        tmp.flush();
        tmp.close();
    }
    QFile::remove(logPath);  
    if (!QFile::rename(tmpPath, logPath)) {
        qWarning() << "ShardManager: Failed to commit rotation log:" << logPath;
        QFile::remove(tmpPath);
        return;
    }
    qDebug() << "ShardManager: Rotation log written:" << logPath;
}

void ShardManager::clearRotationLog()
{
    QString logPath = m_dbDir + "/.shard_rotation.log";
    QFile::remove(logPath);
    qDebug() << "ShardManager: Rotation log cleared";
}

bool ShardManager::checkAndRecoverRotation()
{
    QString logPath = m_dbDir + "/.shard_rotation.log";
    if (!QFile::exists(logPath)) {
        return true;  
    }

    qWarning() << "ShardManager: Found incomplete rotation log, attempting recovery...";

    QFile logFile(logPath);
    if (!logFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        qWarning() << "ShardManager: Cannot read rotation log";
        return false;
    }

    QString newShardPath;
    QString status;
    QTextStream stream(&logFile);
    while (!stream.atEnd()) {
        QString line = stream.readLine().trimmed();
        if (line.startsWith("status=")) status = line.mid(7);
        else if (line.startsWith("new_shard=")) newShardPath = line.mid(10);
    }
    logFile.close();

    if (status == QLatin1String("rotating")) {
        
        
        
        if (newShardPath.isEmpty()) {
            
            qWarning() << "ShardManager: Incomplete rotation log has no new_shard entry, "
                          "keeping log for diagnosis:" << logPath;
            return false;
        }
        if (QFile::exists(newShardPath)) {
            qInfo() << "ShardManager: Recovering incomplete rotation for" << newShardPath;
        }
        
        m_rotationLogNeedsClear.store(true, std::memory_order_release);
        {
            QMutexLocker locker(&m_registryMutex);
            m_registryDirty = true;
        }
        qInfo() << "ShardManager: Rotation recovery scheduled (registry re-save pending)";
    } else {
        qWarning() << "ShardManager: Unknown rotation log status:" << status
                   << ", keeping log:" << logPath;
        return false;
    }

    return true;
}

void ShardManager::cleanupPooledConnections()
{
    
    
    
    QStringList connsToRemove;
    {
        QMutexLocker poolLocker(&m_poolMutex);
        if (m_tempConnPool.isEmpty()) return;

        QDateTime now = QDateTime::currentDateTime();
        QDateTime timeoutThreshold = now.addSecs(-POOL_CONN_TIMEOUT_MIN * 60);
        QThread* currentThread = QThread::currentThread();

        for (auto it = m_tempConnPool.begin(); it != m_tempConnPool.end(); ) {
            auto& pool = it.value();
            for (int i = pool.size() - 1; i >= 0; --i) {
                
                
                QThread* creatingThread = pool[i].creatingThread.data();
                if (creatingThread && creatingThread != currentThread && creatingThread->isRunning()) {
                    continue;
                }

                bool shouldRemove = false;
                
                if (pool[i].returnedAt < timeoutThreshold) {
                    shouldRemove = true;
                }
                
                if (!pool[i].db.isValid() || !pool[i].db.isOpen()) {
                    shouldRemove = true;
                }
                if (shouldRemove) {
                    if (pool[i].db.isOpen()) {
                        pool[i].db.close();
                    }
                    
                    QString connName = pool[i].db.connectionName();
                    pool.removeAt(i);
                    connsToRemove.append(connName);
                }
            }
            if (pool.isEmpty()) {
                it = m_tempConnPool.erase(it);
            } else {
                ++it;
            }
        }
    }  

    for (const QString& connName : connsToRemove) {
        unregisterConnAndRemoveDatabase(connName);
    }
    if (!connsToRemove.isEmpty()) {
        qDebug() << "ShardManager: Cleaned up" << connsToRemove.size()
                 << "pooled connections (timeout/invalid)";
    }
}

void ShardManager::cleanupStaleThreadConnections()
{
    if (m_shuttingDown.load()) return;

    
    cleanupPooledConnections();

    QStringList toRemove;

    {
        QMutexLocker connLocker(&m_connTrackerMutex);

        Qt::HANDLE currentThreadId = QThread::currentThreadId();
        QDateTime now = QDateTime::currentDateTime();
        QDateTime staleThreshold = now.addSecs(-STALE_CONN_TIMEOUT_MIN * 60);

        QStringList allConnections = QSqlDatabase::connectionNames();

        for (auto it = m_threadConnOwners.begin(); it != m_threadConnOwners.end(); ) {
            const QString& connName = it.key();
            Qt::HANDLE ownerThread = it.value();

            
            if (ownerThread == currentThreadId) {
                ++it;
                continue;
            }

            
            if (!allConnections.contains(connName)) {
                it = m_threadConnOwners.erase(it);
                m_connToPath.remove(connName);
                m_threadConnLastAccess.remove(connName);
                continue;
            }

            
            if (m_threadDbScopeDepth.value(ownerThread, 0) > 0) {
                ++it;
                continue;
            }

            
            QDateTime lastAccess = m_threadConnLastAccess.value(connName);
            if (lastAccess.isValid() && lastAccess < staleThreshold) {
                toRemove.append(connName);
                
                
                m_connToPath.remove(connName);
                it = m_threadConnOwners.erase(it);
                m_threadConnLastAccess.remove(connName);
                continue;
            }

            ++it;
        }
    } 

    
    for (const QString& connName : toRemove) {
        {
            QSqlDatabase db = QSqlDatabase::database(connName);
            if (db.isOpen()) {
                db.close();
            }
        }
        QSqlDatabase::removeDatabase(connName);
    }

    if (!toRemove.isEmpty()) {
        qDebug() << "ShardManager: Cleaned up" << toRemove.size()
                 << "stale thread connections (idle >" << STALE_CONN_TIMEOUT_MIN << "min)";
    }
}

void ShardManager::cleanupCurrentThreadConnections()
{
    Qt::HANDLE threadId = QThread::currentThreadId();
    QStringList toRemove;

    {
        QMutexLocker connLocker(&m_connTrackerMutex);
        for (auto it = m_threadConnOwners.constBegin(); it != m_threadConnOwners.constEnd(); ++it) {
            if (it.value() == threadId) {
                toRemove.append(it.key());
            }
        }
        for (const QString& connName : toRemove) {
            m_threadConnOwners.remove(connName);
            m_threadConnLastAccess.remove(connName);
        }
    }

    for (const QString& connName : toRemove) {
        {
            QSqlDatabase db = QSqlDatabase::database(connName);
            if (db.isOpen()) {
                db.close();
            }
        }
        unregisterConnAndRemoveDatabase(connName);
    }

    if (!toRemove.isEmpty()) {
        qDebug() << "ShardManager: Cleaned up" << toRemove.size()
                 << "connections for exiting thread";
    }
}

void ShardManager::unregisterThreadConnection(const QString& connName)
{
    QMutexLocker connLocker(&m_connTrackerMutex);
    m_threadConnOwners.remove(connName);
    m_threadConnLastAccess.remove(connName);
}

void ShardManager::schedulePassiveCheckpoint()
{
    QList<QString> filePaths;
    {
        QReadLocker locker(&m_rwlock);
        for (const auto& shard : m_shards) {
            if (!shard.isLoaded) continue;
            filePaths.append(shard.filePath);
        }
    }

    if (filePaths.isEmpty()) return;

    QPointer<ShardManager> safeThis = this;
    
    trackFuture(QtConcurrent::run([safeThis, filePaths]() {
        if (!safeThis) return;
        if (safeThis->m_shuttingDown.load()) return;
        int totalBusy = 0;
        int totalChecked = 0;

        for (int i = 0; i < filePaths.size(); ++i) {
            if (safeThis->m_shuttingDown.load()) break;
            
            if (safeThis->m_isDeletingShard.load()) {
                QString delPath = safeThis->deletingShardPathLocked();
                if (!delPath.isEmpty() && normalizePath(filePaths[i]) == delPath) {
                    continue;
                }
            }
            QString chkptConnName;
            {
                QSqlDatabase db = safeThis->createTemporaryConnection(filePaths[i], "chkpt_passive");
                if (!db.isValid() || !db.isOpen()) {
                    qWarning() << "ShardManager: Failed to open checkpoint connection for" << filePaths[i];
                } else {
                    chkptConnName = db.connectionName();
                    totalChecked++;

                    QString walPath = filePaths[i] + "-wal";
                    QFileInfo walInfo(walPath);
                    bool walLarge = walInfo.exists() && walInfo.size() > WAL_SIZE_WARNING_THRESHOLD;

                    QSqlQuery query(db);
                    if (walLarge) {
                        if (query.exec("PRAGMA wal_checkpoint(RESTART)")) {
                            
                            if (query.next()) {
                                int busy = query.value(0).toInt();
                                if (busy == 1) {
                                    totalBusy++;
                                }
                            } else {
                                qWarning() << "ShardManager: query.next() failed for wal_checkpoint(RESTART)";
                            }
                        }
                    } else {
                        if (query.exec("PRAGMA wal_checkpoint(PASSIVE)")) {
                            if (query.next()) {
                                int busy = query.value(0).toInt();
                                if (busy == 1) {
                                    totalBusy++;
                                }
                            } else {
                                qWarning() << "ShardManager: query.next() failed for wal_checkpoint(PASSIVE)";
                            }
                        }
                    }
                }
            } 
            if (!chkptConnName.isEmpty()) {
                safeThis->releaseTemporaryConnection(chkptConnName);
            }
        }

        QMetaObject::invokeMethod(safeThis, [safeThis, totalBusy, filePaths]() {
            if (!safeThis) return;
            if (safeThis->m_shuttingDown.load()) return;
            if (totalBusy > 0) {
                safeThis->m_consecutiveSkippedCheckpoints++;
                if (safeThis->m_consecutiveSkippedCheckpoints >= 10) {
                    qWarning() << "ShardManager: WAL checkpoint skipped" << safeThis->m_consecutiveSkippedCheckpoints
                               << "consecutive times (" << (safeThis->m_consecutiveSkippedCheckpoints * WAL_CHECKPOINT_INTERVAL_MS / 1000)
                               << "seconds). WAL files may be growing. Active readers:" << totalBusy;
                }
                if (safeThis->m_consecutiveSkippedCheckpoints >= 20) {
                    qCritical() << "ShardManager: WAL checkpoint continuously blocked for"
                                << (safeThis->m_consecutiveSkippedCheckpoints * WAL_CHECKPOINT_INTERVAL_MS / 1000)
                                << "seconds. Forcing RESTART checkpoint on all shards...";
                    for (const QString& dbPath : filePaths) {
                        
                        if (safeThis->m_isDeletingShard.load()) {
                            QString delPath = safeThis->deletingShardPathLocked();
                            if (!delPath.isEmpty() && normalizePath(dbPath) == delPath) {
                                continue;
                            }
                        }
                        QString walPath = dbPath + "-wal";
                        QFileInfo walInfo(walPath);
                        if (walInfo.exists() && walInfo.size() > WAL_SIZE_WARNING_THRESHOLD) {
                            QString forceConnName;
                            {
                                QSqlDatabase db = safeThis->createTemporaryConnection(dbPath, "force_chkpt");
                                if (db.isValid() && db.isOpen()) {
                                    forceConnName = db.connectionName();
                                    QSqlQuery query(db);
                                    if (query.exec("PRAGMA wal_checkpoint(RESTART)")) {
                                        
                                        if (query.next()) {
                                            int busy = query.value(0).toInt();
                                            if (busy == 0) {
                                                qInfo() << "ShardManager: Forced RESTART checkpoint succeeded for" << dbPath;
                                                safeThis->m_consecutiveSkippedCheckpoints = 0;
                                            }
                                        } else {
                                            qWarning() << "ShardManager: query.next() failed for forced wal_checkpoint(RESTART)";
                                        }
                                    }
                                }
                            } 
                            if (!forceConnName.isEmpty()) {
                                safeThis->releaseTemporaryConnection(forceConnName);
                            }
                        }
                    }
                }
            } else {
                safeThis->m_consecutiveSkippedCheckpoints = 0;
            }
        }, Qt::QueuedConnection);
    }));
}

void ShardManager::requestTruncateCheckpoint()
{
    scheduleTruncateCheckpoint();
}

void ShardManager::scheduleTruncateCheckpoint()
{
    if (m_shuttingDown.load()) return;

    QPointer<ShardManager> safeThis = this;
    
    trackFuture(QtConcurrent::run([safeThis]() {
        if (!safeThis) return;
        QList<QString> filePaths;
        {
            QReadLocker locker(&safeThis->m_rwlock);
            for (const auto& shard : safeThis->m_shards) {
                if (!shard.isLoaded) continue;
                filePaths.append(shard.filePath);
            }
        }

        for (const QString& filePath : filePaths) {
            if (safeThis->m_shuttingDown.load()) break;
            
            if (safeThis->m_isDeletingShard.load()) {
                QString delPath = safeThis->deletingShardPathLocked();
                if (!delPath.isEmpty() && normalizePath(filePath) == delPath) {
                    continue;
                }
            }
            QString truncateConnName;
            {
                QSqlDatabase db = safeThis->createTemporaryConnection(filePath, "truncate_cp");
                if (db.isValid() && db.isOpen()) {
                    truncateConnName = db.connectionName();
                    QSqlQuery query(db);
                    if (!query.exec("PRAGMA wal_checkpoint(TRUNCATE)")) {
                        qWarning() << "ShardManager: TRUNCATE checkpoint failed for" << filePath
                                   << query.lastError().text();
                    }
                }
            } 
            if (!truncateConnName.isEmpty()) {
                safeThis->releaseTemporaryConnection(truncateConnName);
            }
        }
    }));
}

void ShardManager::updateShardFileSize(ShardInfo& info)
{
    QFileInfo fi(info.filePath);
    fi.refresh();  
    if (fi.exists()) {
        info.fileSize = fi.size();
    } else {
        info.fileSize = 0;
    }
}

void ShardManager::refreshAllShardFileSizes()
{
    QWriteLocker locker(&m_rwlock);
    for (auto& shard : m_shards) {
        updateShardFileSize(shard);
    }
}

void ShardManager::invalidateRotationSizeCache()
{
    
    
    m_cachedActiveShardSize.store(0, std::memory_order_release);
    m_lastRotateCheckTimeMs.store(0, std::memory_order_release);
}

void ShardManager::trackFuture(const QFuture<void>& future)
{
    
    QMutexLocker locker(&m_futuresMutex);
    for (int i = m_pendingFutures.size() - 1; i >= 0; --i) {
        if (m_pendingFutures[i].isFinished()) {
            m_pendingFutures.removeAt(i);
        }
    }
    m_pendingFutures.append(future);
}

void ShardManager::waitForPendingTasks(int timeoutMs)
{
    QList<QFuture<void>> snapshot;
    {
        QMutexLocker locker(&m_futuresMutex);
        snapshot = m_pendingFutures;
        m_pendingFutures.clear();
    }
    if (snapshot.isEmpty()) return;

    
    
    QElapsedTimer timer;
    timer.start();
    if (!QThreadPool::globalInstance()->waitForDone(timeoutMs)) {
        qWarning() << "ShardManager: Timeout waiting for background tasks at shutdown";
    }
    
    for (auto& f : snapshot) {
        if (!f.isFinished()) {
            qWarning() << "ShardManager: background task still running after wait";
        }
    }
    qDebug() << "ShardManager: waited for" << snapshot.size()
             << "background task(s) in" << timer.elapsed() << "ms";
}

bool ShardManager::saveShardRegistryNow()
{
    
    QThread* mainThread = QCoreApplication::instance()
                              ? QCoreApplication::instance()->thread() : nullptr;
    if (mainThread && QThread::currentThread() != mainThread) {
        qWarning() << "ShardManager::saveShardRegistryNow: must be called from main thread";
        return false;
    }
    
    if (m_registrySaveTimer && m_registrySaveTimer->isActive()) {
        m_registrySaveTimer->stop();
    }
    const bool ok = saveShardRegistry();
    {
        QMutexLocker locker(&m_registryMutex);
        m_registrySavePending = false;
        if (ok) m_registrySaveRetryCount = 0;
    }
    return ok;
}

QString ShardManager::generateShardFileName() const
{
    
    QString timestamp = QDateTime::currentDateTime().toString("yyyyMMddHHmmss");
    return SHARD_FILENAME_PREFIX + "_" + timestamp + SHARD_FILENAME_SUFFIX;
}

QDateTime ShardManager::parseTimestampFromFileName(const QString& fileName) const
{
    const QRegularExpressionMatch match = matchShardFileName(fileName);
    if (match.hasMatch()) {
        QDateTime dt = QDateTime::fromString(match.captured(1), "yyyyMMddHHmmss");
        if (dt.isValid()) {
            return dt;
        }
    }

    return QDateTime();
}
