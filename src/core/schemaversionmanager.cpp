/*
 * DataClonePro - Schema Version Manager Implementation
 * Centralized database schema definition, PRAGMA configuration, and version migration management
 * Copyright (C) 2026
 */

#include "schemaversionmanager.h"
#include "databasemanager.h"

#include <QSqlQuery>
#include <QSqlError>
#include <QDebug>
#include <QDateTime>

#include <algorithm>



SchemaVersionManager& SchemaVersionManager::instance()
{
    static SchemaVersionManager instance;
    return instance;
}

SchemaVersionManager::SchemaVersionManager(QObject* parent)
    : QObject(parent)
{
    registerBuiltinMigrations();
}

SchemaVersionManager::~SchemaVersionManager()
{
}



void SchemaVersionManager::registerBuiltinMigrations()
{
}



QStringList SchemaVersionManager::getCreateTableStatements(DatabaseType type) const
{
    QStringList statements;

    switch (type) {
    case DatabaseType::Base:
        
        statements << R"(
        CREATE TABLE IF NOT EXISTS app_settings (
            key TEXT PRIMARY KEY,
            value TEXT,
            value_blob BLOB
        )
    )";

        statements << R"(
        CREATE TABLE IF NOT EXISTS log_entries (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            log_date TEXT NOT NULL,
            log_time TEXT NOT NULL,
            content TEXT NOT NULL,
            log_type INTEGER NOT NULL DEFAULT 0,
            created_at TEXT DEFAULT (datetime('now', 'localtime'))
        )
    )";

        statements << R"(
        CREATE TABLE IF NOT EXISTS usage_log_cache (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            cache_type TEXT NOT NULL,
            client_instance_id TEXT NOT NULL,
            session_id TEXT,
            timestamp TEXT NOT NULL,
            created_at TEXT DEFAULT (datetime('now'))
        )
    )";
        break;

    case DatabaseType::WorkShard:
        
        statements << R"(
        CREATE TABLE IF NOT EXISTS tasks (
            id TEXT PRIMARY KEY,
            name TEXT NOT NULL,
            source_path TEXT NOT NULL,
            destination_paths TEXT NOT NULL,

            enable_copy_phase INTEGER DEFAULT 1,
            checksum_algorithm INTEGER DEFAULT 1,
            skip_identical_files INTEGER DEFAULT 0,
            keep_source_dir_name INTEGER DEFAULT 1,
            parallel_copy INTEGER DEFAULT 0,
            enable_notification INTEGER DEFAULT 0,

            status INTEGER DEFAULT 0,
            current_phase INTEGER DEFAULT 0,
            progress REAL DEFAULT 0.0,

            total_files INTEGER DEFAULT 0,
            success_files INTEGER DEFAULT 0,
            failed_files INTEGER DEFAULT 0,
            skipped_files INTEGER DEFAULT 0,
            total_bytes INTEGER DEFAULT 0,
            copied_bytes INTEGER DEFAULT 0,
            copy_duration_ms INTEGER DEFAULT 0,
            avg_speed_mbps REAL DEFAULT 0.0,

            created_at TEXT NOT NULL,
            started_at TEXT,
            completed_at TEXT,

            is_deleted INTEGER DEFAULT 0,
            deleted_at TEXT,
            is_archived INTEGER DEFAULT 0,
            archived_at TEXT,
            has_file_details INTEGER DEFAULT 1,
            priority INTEGER DEFAULT 0
        )
    )";

        statements << R"(
        CREATE TABLE IF NOT EXISTS file_records (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            task_id TEXT NOT NULL,
            subtask_id TEXT,

            file_path TEXT NOT NULL,
            file_name TEXT NOT NULL,
            file_extension TEXT,
            file_size INTEGER DEFAULT 0,

            bytes_copied INTEGER DEFAULT 0,
            progress REAL DEFAULT 0.0,
            status INTEGER DEFAULT 0,
            error_message TEXT,

            checksum TEXT,
            checksum_type INTEGER,
            checksum_date TEXT,

            destination_path TEXT,

            created_date TEXT,

            FOREIGN KEY (task_id) REFERENCES tasks(id) ON DELETE CASCADE
        )
    )";

        statements << R"(
        CREATE TABLE IF NOT EXISTS subtask_time_records (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            task_id TEXT NOT NULL,
            subtask_id TEXT NOT NULL,

            started_at TEXT,
            completed_at TEXT,
            duration_ms INTEGER DEFAULT 0,
            avg_speed_mbps REAL DEFAULT 0.0,

            FOREIGN KEY (task_id) REFERENCES tasks(id) ON DELETE CASCADE,
            UNIQUE(task_id, subtask_id)
        )
    )";

        
        statements << R"(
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
        break;
    }

    return statements;
}

QStringList SchemaVersionManager::getCreateIndexStatements(DatabaseType type) const
{
    QStringList statements;

    switch (type) {
    case DatabaseType::Base:
        
        statements << "CREATE INDEX IF NOT EXISTS idx_log_entries_created_at ON log_entries(created_at)";
        break;

    case DatabaseType::WorkShard:
        
        
        statements << "CREATE INDEX IF NOT EXISTS idx_tasks_deleted_archived_created ON tasks(is_deleted, is_archived, created_at DESC)";
        statements << "CREATE INDEX IF NOT EXISTS idx_tasks_status ON tasks(status)";
        
        statements << "CREATE INDEX IF NOT EXISTS idx_tasks_deleted_archived_id ON tasks(is_deleted, is_archived, id)";
        
        statements << "CREATE INDEX IF NOT EXISTS idx_tasks_created_deleted_archived ON tasks(created_at, is_deleted, is_archived, id)";
        
        statements << "CREATE INDEX IF NOT EXISTS idx_files_task_id ON file_records(task_id)";
        statements << "CREATE INDEX IF NOT EXISTS idx_files_task_filename ON file_records(task_id, file_name)";
        statements << "CREATE INDEX IF NOT EXISTS idx_files_task_filepath ON file_records(task_id, file_path)";
        statements << "CREATE INDEX IF NOT EXISTS idx_files_file_name ON file_records(file_name)";
        statements << "CREATE INDEX IF NOT EXISTS idx_files_file_extension ON file_records(file_extension)";
        statements << "CREATE INDEX IF NOT EXISTS idx_files_file_size ON file_records(file_size)";
        statements << "CREATE INDEX IF NOT EXISTS idx_files_created_date ON file_records(created_date)";
        statements << "CREATE INDEX IF NOT EXISTS idx_files_dest_path ON file_records(task_id, destination_path)";
        statements << "CREATE INDEX IF NOT EXISTS idx_files_task_subtask ON file_records(task_id, subtask_id)";
        
        statements << "CREATE INDEX IF NOT EXISTS idx_files_name_task ON file_records(file_name, task_id)";
        
        statements << "CREATE INDEX IF NOT EXISTS idx_files_ext_name ON file_records(file_extension, file_name)";
        
        statements << "CREATE INDEX IF NOT EXISTS idx_files_task_ext ON file_records(task_id, file_extension)";
        
        statements << "CREATE INDEX IF NOT EXISTS idx_subtask_time_task_id ON subtask_time_records(task_id)";
        break;
    }

    return statements;
}



QStringList SchemaVersionManager::getBasePragmaStatements(bool isNewDatabase) const
{
    
    QStringList statements;

    
    statements << "PRAGMA foreign_keys = ON";

    
    statements << "PRAGMA journal_mode = WAL";

    
    statements << "PRAGMA synchronous = NORMAL";

    
    statements << "PRAGMA cache_size = -50000";

    
    statements << "PRAGMA temp_store = MEMORY";

    
    if (isNewDatabase) {
        statements << "PRAGMA page_size = 8192";
        
        statements << "PRAGMA auto_vacuum = INCREMENTAL";
    }

    
    statements << "PRAGMA mmap_size = 268435456";

    return statements;
}

QStringList SchemaVersionManager::getShardPragmaStatements(bool isActive, bool isNewShard, bool isThreadLocal) const
{
    
    QStringList statements;

    if (isNewShard) {
        statements << "PRAGMA page_size = 8192";
        
        
        statements << "PRAGMA auto_vacuum = INCREMENTAL";
    }

    statements << "PRAGMA journal_mode = WAL";
    statements << "PRAGMA temp_store = MEMORY";

    
    
    if (isActive || isThreadLocal) {
        statements << "PRAGMA foreign_keys = ON";
        statements << "PRAGMA synchronous = NORMAL";
        if (isThreadLocal) {
            
            statements << "PRAGMA cache_size = -50000";       
            statements << "PRAGMA mmap_size = 268435456";     
        } else {
            
            statements << "PRAGMA cache_size = -200000";      
            statements << "PRAGMA mmap_size = 1073741824";    
        }
        statements << "PRAGMA wal_autocheckpoint = 2000";  
    } else {
        
        statements << "PRAGMA foreign_keys = OFF";
        statements << "PRAGMA synchronous = NORMAL";
        statements << "PRAGMA cache_size = -20000";        
        statements << "PRAGMA mmap_size = 134217728";      
    }

    return statements;
}



int SchemaVersionManager::getCurrentVersion(QSqlDatabase& db) const
{
    QSqlQuery query(db);
    if (!query.exec("SELECT MAX(version) FROM schema_version")) {
        qWarning() << "SchemaVersionManager: Failed to query current version from"
                   << db.connectionName() << ":" << query.lastError().text();
        return 0;
    }
    if (query.next()) {
        bool ok = false;
        int version = query.value(0).toInt(&ok);
        return ok ? version : 0;
    }
    return 0;
}

int SchemaVersionManager::getLatestVersion(DatabaseType type) const
{
    QMutexLocker locker(&m_migrationMutex);
    const QList<MigrationScript>& migrations =
        (type == DatabaseType::Base) ? m_baseMigrations : m_shardMigrations;

    int maxVersion = 1; 
    for (const auto& script : migrations) {
        if (script.targetVersion > maxVersion) {
            maxVersion = script.targetVersion;
        }
    }
    return maxVersion;
}

bool SchemaVersionManager::ensureVersionTable(QSqlDatabase& db, DatabaseType type)
{
    
    QSqlQuery query(db);
    if (!query.exec(
            "CREATE TABLE IF NOT EXISTS schema_version ("
            "version INTEGER NOT NULL, "
            "applied_at TEXT NOT NULL, "
            "description TEXT NOT NULL, "
            "PRIMARY KEY (version)"
            ")")) {
        qWarning() << "SchemaVersionManager: Failed to create schema_version table in"
                   << db.connectionName() << ":" << query.lastError().text();
        return false;
    }

    
    if (!query.exec("SELECT COUNT(*) FROM schema_version")) {
        qWarning() << "SchemaVersionManager: Failed to query schema_version count in"
                   << db.connectionName() << ":" << query.lastError().text();
        return false;
    }

    query.next();
    int count = query.value(0).toInt();
    
    if (!query.isValid()) {
        qWarning() << "SchemaVersionManager: query.next() failed in"
                   << db.connectionName() << ":" << query.lastError().text();
        return false;
    }

    if (count == 0) {
        if (!db.transaction()) {
            qWarning() << "SchemaVersionManager: Failed to begin transaction for v1 initialization in"
                       << db.connectionName() << ":" << db.lastError().text();
            return false;
        }

        const QStringList createTableStmts = getCreateTableStatements(type);
        for (const QString& stmt : createTableStmts) {
            if (!query.exec(stmt)) {
                qWarning() << "SchemaVersionManager: Failed to execute v1.0 create table statement in"
                           << db.connectionName() << ":" << query.lastError().text()
                           << "SQL:" << stmt.simplified();
                db.rollback();
                return false;
            }
        }

        const QStringList createIndexStmts = getCreateIndexStatements(type);
        for (const QString& stmt : createIndexStmts) {
            if (!query.exec(stmt)) {
                qWarning() << "SchemaVersionManager: Failed to execute v1.0 create index statement in"
                           << db.connectionName() << ":" << query.lastError().text()
                           << "SQL:" << stmt.simplified();
                db.rollback();
                return false;
            }
        }

        if (!query.exec(
                "INSERT INTO schema_version (version, applied_at, description) "
                "VALUES (1, datetime('now', 'localtime'), 'v1 baseline')")) {
            qWarning() << "SchemaVersionManager: Failed to insert v1 baseline record in"
                       << db.connectionName() << ":" << query.lastError().text();
            db.rollback();
            return false;
        }

        if (!db.commit()) {
            qWarning() << "SchemaVersionManager: Failed to commit v1 initialization in"
                       << db.connectionName() << ":" << db.lastError().text();
            db.rollback();
            return false;
        }

        qDebug() << "SchemaVersionManager: Initialized v1 baseline for"
                 << db.connectionName();
    }

    return true;
}

bool SchemaVersionManager::checkAndUpgrade(QSqlDatabase& db, DatabaseType type)
{
    int currentVersion = getCurrentVersion(db);

    
    
    
    int latestVersion = getLatestVersion(type);
    if (currentVersion > latestVersion) {
        qWarning() << "SchemaVersionManager: Database version" << currentVersion
                   << "is newer than supported version" << latestVersion
                   << "for" << db.connectionName()
                   << "- application downgrade detected, refusing to proceed";
        emit upgradeError(type, latestVersion,
                          tr("Database schema (v%1) is newer than this application supports (v%2). "
                             "Please update the application.")
                              .arg(currentVersion).arg(latestVersion));
        return false;
    }

    QList<MigrationScript> sortedMigrations;
    {
        QMutexLocker locker(&m_migrationMutex);
        const QList<MigrationScript>& migrations =
            (type == DatabaseType::Base) ? m_baseMigrations : m_shardMigrations;
        sortedMigrations = migrations;
    }

    std::sort(sortedMigrations.begin(), sortedMigrations.end(),
              [](const MigrationScript& a, const MigrationScript& b) {
                  return a.targetVersion < b.targetVersion;
              });

    int fromVersion = currentVersion;
    bool anyApplied = false;

    for (const auto& script : sortedMigrations) {
        if (script.targetVersion > currentVersion) {
            qDebug() << "SchemaVersionManager: Upgrading" << db.connectionName()
                     << "from version" << currentVersion << "to version" << script.targetVersion;

            if (!executeMigration(db, script, type)) {
                
                return false;
            }

            currentVersion = script.targetVersion;
            anyApplied = true;

            qDebug() << "SchemaVersionManager: Successfully applied migration to version"
                     << script.targetVersion << "for" << db.connectionName();
        }
    }

    if (anyApplied) {
        emit upgradeCompleted(type, fromVersion, currentVersion);
    }

    return true;
}

bool SchemaVersionManager::checkAndUpgradeBatch(const QList<QSqlDatabase>& databases, DatabaseType type)
{
    if (databases.isEmpty()) return true;

    
    QList<int> versions;
    for (int i = 0; i < databases.size(); ++i) {
        QSqlDatabase db = databases[i];
        if (!db.isOpen()) {
            qWarning() << "SchemaVersionManager: Database not open:" << db.connectionName();
            return false;
        }
        int v = getCurrentVersion(db);
        if (v < 0) {
            qWarning() << "SchemaVersionManager: Failed to get version for" << db.connectionName();
            return false;
        }
        versions.append(v);
    }

    
    if (versions.empty()) {
        qWarning() << "SchemaVersionManager: No versions found in any database";
        return false;
    }

    int minVersion = *std::min_element(versions.begin(), versions.end());
    int maxVersion = *std::max_element(versions.begin(), versions.end());
    if (minVersion != maxVersion) {
        qWarning() << "SchemaVersionManager: Shard versions are inconsistent:"
                   << "min=" << minVersion << "max=" << maxVersion;
        
    }

    
    bool allSuccess = true;
    for (int i = 0; i < databases.size(); ++i) {
        QSqlDatabase db = databases[i];
        if (!checkAndUpgrade(db, type)) {
            qWarning() << "SchemaVersionManager: Migration failed for shard" << db.connectionName();
            allSuccess = false;
            
        }
    }

    return allSuccess;
}

void SchemaVersionManager::registerMigration(DatabaseType type, const MigrationScript& script)
{
    QMutexLocker locker(&m_migrationMutex);
    if (type == DatabaseType::Base) {
        m_baseMigrations.append(script);
    } else {
        m_shardMigrations.append(script);
    }
}

bool SchemaVersionManager::executeMigration(QSqlDatabase& db, const MigrationScript& script, DatabaseType type)
{
    if (!db.transaction()) {
        QString error = QString("Failed to begin transaction for migration to version %1: %2")
                            .arg(script.targetVersion)
                            .arg(db.lastError().text());
        qWarning() << "SchemaVersionManager:" << error;
        emit upgradeError(type, script.targetVersion, error);
        return false;
    }

    QSqlQuery query(db);
    for (const QString& sql : script.sqlStatements) {
        if (!query.exec(sql)) {
            QString error = QString("Migration to version %1 failed on SQL: %2 — Error: %3")
                                .arg(script.targetVersion)
                                .arg(sql.simplified())
                                .arg(query.lastError().text());
            qWarning() << "SchemaVersionManager:" << error;

            db.rollback();
            emit upgradeError(type, script.targetVersion, error);
            return false;
        }
    }

    if (!insertVersionRecord(db, script.targetVersion, script.description)) {
        QString error = QString("Failed to insert version record for version %1")
                            .arg(script.targetVersion);
        qWarning() << "SchemaVersionManager:" << error;

        db.rollback();
        emit upgradeError(type, script.targetVersion, error);
        return false;
    }

    if (!db.commit()) {
        QString error = QString("Failed to commit migration to version %1: %2")
                            .arg(script.targetVersion)
                            .arg(db.lastError().text());
        qWarning() << "SchemaVersionManager:" << error;

        db.rollback();
        emit upgradeError(type, script.targetVersion, error);
        return false;
    }

    return true;
}

bool SchemaVersionManager::insertVersionRecord(QSqlDatabase& db, int version, const QString& description)
{
    QSqlQuery query(db);
    query.prepare(
        "INSERT INTO schema_version (version, applied_at, description) "
        "VALUES (?, datetime('now', 'localtime'), ?)");
    query.addBindValue(version);
    query.addBindValue(description);

    if (!query.exec()) {
        qWarning() << "SchemaVersionManager: Failed to insert version record (version ="
                   << version << ") in" << db.connectionName()
                   << ":" << query.lastError().text();
        return false;
    }
    return true;
}



namespace {


static const QList<ChecksumAlgorithm> kAlgorithmPriorityOrder = {
    ChecksumAlgorithm::MD5,
    ChecksumAlgorithm::XXH64,   
    ChecksumAlgorithm::XXH3,
    ChecksumAlgorithm::XXH128,
    ChecksumAlgorithm::BLAKE3,
    ChecksumAlgorithm::SHA256,
    ChecksumAlgorithm::FileSize
};


static QString algorithmToString(ChecksumAlgorithm type)
{
    switch (type) {
    case ChecksumAlgorithm::MD5:      return QStringLiteral("md5");
    case ChecksumAlgorithm::XXH64:   return QStringLiteral("xxh64");
    case ChecksumAlgorithm::XXH3:     return QStringLiteral("xxh3");
    case ChecksumAlgorithm::XXH128:   return QStringLiteral("xxh128");
    case ChecksumAlgorithm::BLAKE3:   return QStringLiteral("blake3");
    case ChecksumAlgorithm::SHA256:   return QStringLiteral("sha256");
    case ChecksumAlgorithm::FileSize: return QStringLiteral("filesize");
    }
    return QString();
}


static bool stringToAlgorithm(const QString& str, ChecksumAlgorithm& outType)
{
    if (str == QLatin1String("md5"))           { outType = ChecksumAlgorithm::MD5;      return true; }
    if (str == QLatin1String("xxh64"))         { outType = ChecksumAlgorithm::XXH64;   return true; }
    if (str == QLatin1String("xxh3"))          { outType = ChecksumAlgorithm::XXH3;     return true; }
    if (str == QLatin1String("xxh128"))        { outType = ChecksumAlgorithm::XXH128;   return true; }
    if (str == QLatin1String("blake3"))        { outType = ChecksumAlgorithm::BLAKE3;   return true; }
    if (str == QLatin1String("sha256"))        { outType = ChecksumAlgorithm::SHA256;   return true; }
    if (str == QLatin1String("filesize"))      { outType = ChecksumAlgorithm::FileSize; return true; }
    return false;
}


static QList<ChecksumAlgorithm> allAlgorithms()
{
    return kAlgorithmPriorityOrder;
}


static QList<ChecksumAlgorithm> defaultVisibleAlgorithms()
{
    return {
        ChecksumAlgorithm::MD5,
        ChecksumAlgorithm::XXH64,   
        ChecksumAlgorithm::XXH3,
        ChecksumAlgorithm::XXH128
    };
}

} 



QList<ChecksumAlgorithm> SchemaVersionManager::getVisibleAlgorithms() const
{
    QString value = DatabaseManager::instance().loadSetting(
        QStringLiteral("checksum_visible_algorithms"));

    if (value.isEmpty()) {
        return defaultVisibleAlgorithms();
    }

    QList<ChecksumAlgorithm> result;
    const QStringList parts = value.split(QLatin1Char(','));
    for (const QString& part : parts) {
        ChecksumAlgorithm type;
        if (stringToAlgorithm(part.trimmed(), type)) {
            result.append(type);
        }
    }

    if (result.isEmpty()) {
        return defaultVisibleAlgorithms();
    }

    return result;
}

bool SchemaVersionManager::setVisibleAlgorithms(const QList<ChecksumAlgorithm>& algorithms)
{
    if (algorithms.isEmpty()) {
        return false;
    }

    
    QStringList parts;
    parts.reserve(algorithms.size());
    for (auto algo : algorithms) {
        parts.append(algorithmToString(algo));
    }
    const QString joined = parts.join(QLatin1Char(','));

    if (!DatabaseManager::instance().saveSetting(
            QStringLiteral("checksum_visible_algorithms"), joined)) {
        return false;
    }

    
    ChecksumAlgorithm currentDefault = getDefaultAlgorithm();
    if (!algorithms.contains(currentDefault)) {
        
        for (auto candidate : kAlgorithmPriorityOrder) {
            if (algorithms.contains(candidate)) {
                setDefaultAlgorithm(candidate);
                break;
            }
        }
    }

    return true;
}

ChecksumAlgorithm SchemaVersionManager::getDefaultAlgorithm() const
{
    QString value = DatabaseManager::instance().loadSetting(
        QStringLiteral("checksum_default_algorithm"));

    if (value.isEmpty()) {
        return ChecksumAlgorithm::XXH64; 
    }

    ChecksumAlgorithm type;
    if (stringToAlgorithm(value, type)) {
        return type;
    }

    
    return ChecksumAlgorithm::XXH64;
}

bool SchemaVersionManager::setDefaultAlgorithm(ChecksumAlgorithm algorithm)
{
    const QString str = algorithmToString(algorithm);
    return DatabaseManager::instance().saveSetting(
        QStringLiteral("checksum_default_algorithm"), str);
}
