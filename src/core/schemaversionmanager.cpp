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
#include <QFileInfo>
#include <QRegularExpression>
#include <QStorageInfo>
#include <QThread>
#include <QCoreApplication>
#include <QEventLoop>

#include <limits>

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



namespace {



QString shardRegistryDdl()
{
    return R"(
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
}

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

        
        statements << shardRegistryDdl();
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

        statements << shardRegistryDdl();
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
        statements << "CREATE INDEX IF NOT EXISTS idx_shard_registry_created_at ON shard_registry(created_at)";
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

    
    
    
    if (isNewDatabase) {
        statements << "PRAGMA page_size = 8192";
        
        statements << "PRAGMA auto_vacuum = INCREMENTAL";
    }

    
    statements << "PRAGMA foreign_keys = ON";

    
    statements << "PRAGMA journal_mode = WAL";

    
    statements << "PRAGMA synchronous = NORMAL";

    
    statements << "PRAGMA cache_size = -50000";

    
    statements << "PRAGMA temp_store = MEMORY";

    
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
    
    
    {
        QSqlQuery metaQuery(db);
        metaQuery.prepare(QStringLiteral("SELECT type FROM sqlite_master WHERE name = 'schema_version'"));
        if (metaQuery.exec() && metaQuery.next()) {
            const QString objType = metaQuery.value(0).toString();
            if (objType.compare(QStringLiteral("table"), Qt::CaseInsensitive) != 0) {
                qWarning() << "SchemaVersionManager: schema_version exists but is not a table:" << objType;
                return -1;
            }
            QSqlQuery colQuery(db);
            if (!colQuery.exec(QStringLiteral("PRAGMA table_info(schema_version)"))) return -1;
            bool hasVersionCol = false;
            while (colQuery.next()) {
                if (colQuery.value(1).toString().compare(QStringLiteral("version"), Qt::CaseInsensitive) == 0) {
                    hasVersionCol = true;
                    break;
                }
            }
            if (!hasVersionCol) {
                qWarning() << "SchemaVersionManager: schema_version table has no version column";
                return -1;
            }
        }
    }
    QSqlQuery query(db);
    if (!query.exec("SELECT MAX(version) FROM schema_version")) {
        qWarning() << "SchemaVersionManager: Failed to query current version from"
                   << db.connectionName() << ":" << query.lastError().text();
        return 0;
    }
    if (query.next()) {
        bool ok = false;
        
        
        const qlonglong version = query.value(0).toLongLong(&ok);
        if (!ok) return 0;
        if (version < 0 || version > std::numeric_limits<int>::max()) {
            return std::numeric_limits<int>::max();
        }
        return static_cast<int>(version);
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
    Q_UNUSED(type);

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

    return true;
}

bool SchemaVersionManager::initializeFreshDatabase(QSqlDatabase& db, DatabaseType type)
{
    if (!ensureVersionTable(db, type)) return false;

    QSqlQuery query(db);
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

    if (!insertVersionRecord(db, 1, QStringLiteral("v1 baseline"))) {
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
    return true;
}



namespace {


constexpr int kCopyBatchRows = 20000;

constexpr char kNewTableSuffix[] = "__dc_new";

constexpr char kBaselineDescription[] = "v1 baseline";


const QRegularExpression kCreateTableRe(
    QStringLiteral("\\bCREATE\\s+TABLE\\s+IF\\s+NOT\\s+EXISTS\\s+(\\w+)"),
    QRegularExpression::CaseInsensitiveOption);

const QRegularExpression kCreateIndexRe(
    QStringLiteral("^\\s*CREATE\\s+(UNIQUE\\s+)?INDEX\\s+(?:IF\\s+NOT\\s+EXISTS\\s+)?(\\w+)\\s+ON\\s+(\\w+)\\s*\\((.*)\\)\\s*$"),
    QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);

QString quotedIdentifier(const QString& identifier)
{
    return QLatin1Char('"') + identifier + QLatin1Char('"');
}

QStringList sortedStrings(QStringList list)
{
    list.sort();
    return list;
}


QStringList parseIndexColumns(const QString& columnList)
{
    QStringList columns;
    const QStringList parts = columnList.split(QLatin1Char(','));
    for (const QString& part : parts) {
        const QString token = part.trimmed().section(QLatin1Char(' '), 0, 0);
        if (!token.isEmpty()) columns.append(token);
    }
    return columns;
}


bool execStatement(QSqlDatabase& db, const QString& sql, QString* error = nullptr)
{
    QSqlQuery query(db);
    if (!query.exec(sql)) {
        if (error) *error = query.lastError().text();
        qWarning() << "SchemaVersionManager: Statement failed:" << query.lastError().text()
                   << "SQL:" << sql.simplified();
        return false;
    }
    return true;
}

} 



SchemaVersionManager::TableSchema SchemaVersionManager::readTableSchema(
    QSqlDatabase& db, const QString& table, const QString& schema)
{
    TableSchema result;
    result.name = table;

    
    const QString qualified = quotedIdentifier(table);
    
    const QString schemaPrefix = schema.isEmpty() ? QString() : schema + QLatin1Char('.');

    QSqlQuery query(db);
    auto runPragma = [&](const QString& name, const QString& target) {
        query.finish();
        return query.exec(QStringLiteral("PRAGMA %1%2(%3)").arg(schemaPrefix, name, target));
    };

    if (!runPragma(QStringLiteral("table_info"), qualified)) return result;
    while (query.next()) {
        ColumnDef column;
        column.name = query.value(1).toString();
        column.type = query.value(2).toString();
        column.notNull = query.value(3).toInt() != 0;
        column.defaultVal = query.value(4);
        column.pk = query.value(5).toInt();
        result.columns.append(column);
    }

    
    
    QList<IndexDef> explicitIndexes;
    QStringList constraintIndexes;
    if (!runPragma(QStringLiteral("index_list"), qualified)) return result;
    while (query.next()) {
        IndexDef index;
        index.name = query.value(1).toString();
        index.unique = query.value(2).toInt() != 0;
        if (query.value(3).toString() == QLatin1String("c")) {
            explicitIndexes.append(index);
        } else {
            constraintIndexes.append(index.name);
        }
    }

    
    auto readIndexColumns = [&](const QString& indexName, QStringList& columns) {
        if (!runPragma(QStringLiteral("index_info"), quotedIdentifier(indexName))) return false;
        columns.clear();
        while (query.next()) {
            if (!query.value(2).isNull()) columns.append(query.value(2).toString());
        }
        return true;
    };

    for (IndexDef& index : explicitIndexes) {
        QStringList columns;
        if (!readIndexColumns(index.name, columns)) return result;
        index.columns = columns;
        result.indexes.append(index);
    }

    
    
    QStringList constraintSignatures;
    for (const QString& indexName : constraintIndexes) {
        QStringList columns;
        if (!readIndexColumns(indexName, columns)) return result;
        constraintSignatures.append(sortedStrings(columns).join(QLatin1Char(',')));
    }
    result.constraintSignatures = sortedStrings(constraintSignatures);

    
    if (!runPragma(QStringLiteral("foreign_key_list"), qualified)) return result;
    QStringList foreignKeySignatures;
    while (query.next()) {
        foreignKeySignatures.append(QStringLiteral("%1|%2|%3|%4|%5")
            .arg(query.value(2).toString(), query.value(3).toString(), query.value(4).toString(),
                 query.value(5).toString(), query.value(6).toString()));
    }
    result.foreignKeySignatures = sortedStrings(foreignKeySignatures);

    query.finish();
    return result;
}

bool SchemaVersionManager::readTargetSchema(QSqlDatabase& db, DatabaseType type, QList<TableSchema>& target) const
{
    target.clear();

    
    
    QStringList tempTables;
    auto dropTempTables = [&]() {
        QSqlQuery query(db);
        for (const QString& table : tempTables) {
            query.exec(QStringLiteral("DROP TABLE IF EXISTS temp.") + quotedIdentifier(table));
        }
    };

    bool ok = true;
    for (const QString& stmt : getCreateTableStatements(type)) {
        const QRegularExpressionMatch match = kCreateTableRe.match(stmt);
        if (!match.hasMatch()) {
            ok = false;
            break;
        }

        const QString table = match.captured(1);
        const QString dropExisting = QStringLiteral("DROP TABLE IF EXISTS temp.") + quotedIdentifier(table);
        
        const QString createTemp = stmt.left(match.capturedStart(1)) + QStringLiteral("temp.")
            + quotedIdentifier(table) + stmt.mid(match.capturedEnd(1));

        if (!execStatement(db, dropExisting) || !execStatement(db, createTemp)) {
            ok = false;
            break;
        }
        tempTables.append(table);

        TableSchema schema = readTableSchema(db, table, QStringLiteral("temp"));
        if (schema.columns.isEmpty()) {
            ok = false;
            break;
        }
        schema.name = table;
        schema.createSql = stmt;
        target.append(schema);
    }

    
    if (ok) {
        for (const QString& stmt : getCreateIndexStatements(type)) {
            const QRegularExpressionMatch match = kCreateIndexRe.match(stmt);
            bool attached = false;
            if (match.hasMatch()) {
                IndexDef index;
                index.name = match.captured(2);
                index.columns = parseIndexColumns(match.captured(4));
                index.unique = !match.captured(1).isEmpty();
                index.createSql = stmt;
                for (TableSchema& schema : target) {
                    if (schema.name == match.captured(3)) {
                        schema.indexes.append(index);
                        attached = true;
                        break;
                    }
                }
            }
            if (!attached) {
                ok = false;
                break;
            }
        }
    }

    dropTempTables();
    return ok;
}

bool SchemaVersionManager::isSchemaUpToDate(QSqlDatabase& db, const QList<TableSchema>& target,
                                            SchemaDiff& diff) const
{
    diff.tables.clear();

    
    
    auto canAddColumn = [](const ColumnDef& column) {
        if (column.pk) return false;
        if (!column.defaultVal.isNull()) {
            const QString def = column.defaultVal.toString().trimmed();
            if (def.startsWith(QLatin1Char('('))
                || def.startsWith(QStringLiteral("current_"), Qt::CaseInsensitive)) {
                return false;
            }
        }
        return !column.notNull || !column.defaultVal.isNull();
    };

    for (const TableSchema& targetTable : target) {
        const TableSchema actual = readTableSchema(db, targetTable.name, QString());
        TableDiff tableDiff;
        tableDiff.name = targetTable.name;

        if (actual.columns.isEmpty()) {
            tableDiff.createTable = true;
        } else {
            
            if (actual.columns.size() > targetTable.columns.size()
                || actual.constraintSignatures != targetTable.constraintSignatures
                || actual.foreignKeySignatures != targetTable.foreignKeySignatures) {
                tableDiff.rebuild = true;
            }

            const int common = qMin(actual.columns.size(), targetTable.columns.size());
            for (int i = 0; i < common && !tableDiff.rebuild; ++i) {
                const ColumnDef& a = actual.columns[i];
                const ColumnDef& b = targetTable.columns[i];
                const bool sameDefault = (a.defaultVal.isNull() == b.defaultVal.isNull())
                    && (a.defaultVal.toString() == b.defaultVal.toString());
                if (a.name != b.name
                    || a.type.compare(b.type, Qt::CaseInsensitive) != 0
                    || a.notNull != b.notNull
                    || a.pk != b.pk
                    || !sameDefault) {
                    tableDiff.rebuild = true;
                }
            }

            for (int i = actual.columns.size(); i < targetTable.columns.size() && !tableDiff.rebuild; ++i) {
                if (canAddColumn(targetTable.columns[i])) {
                    tableDiff.addColumns.append(targetTable.columns[i].name);
                } else {
                    tableDiff.rebuild = true;
                }
            }

            
            
            if (!tableDiff.rebuild) {
                for (const IndexDef& index : targetTable.indexes) {
                    const auto found = std::find_if(actual.indexes.cbegin(), actual.indexes.cend(),
                        [&index](const IndexDef& a) { return a.name == index.name; });
                    if (found == actual.indexes.cend()) {
                        tableDiff.createIndexes.append(index.name);
                    } else if (found->columns != index.columns || found->unique != index.unique) {
                        tableDiff.recreateIndexes.append(index.name);
                    }
                }
            }
        }

        if (tableDiff.createTable || tableDiff.rebuild || !tableDiff.addColumns.isEmpty()
            || !tableDiff.createIndexes.isEmpty() || !tableDiff.recreateIndexes.isEmpty()) {
            diff.tables.append(tableDiff);
        }
    }

    return diff.tables.isEmpty();
}



bool SchemaVersionManager::checkDiskSpace(QSqlDatabase& db, QString& error) const
{
    const QString filePath = db.databaseName();
    if (filePath.isEmpty()) return true;

    const QFileInfo info(filePath);
    qint64 required = info.size();
    for (const QString& suffix : { QStringLiteral("-wal"), QStringLiteral("-shm") }) {
        const QFileInfo sidecar(filePath + suffix);
        if (sidecar.exists()) required += sidecar.size();
    }
    required = static_cast<qint64>(static_cast<double>(required) * m_diskSpaceFactor.load());

    const QStorageInfo storage(info.absolutePath());
    
    if (!storage.isValid() || storage.bytesAvailable() < 0) return true;

    if (storage.bytesAvailable() < required) {
        error = tr("Insufficient disk space: %1 MB required, %2 MB available.")
                    .arg(required / (1024 * 1024)).arg(storage.bytesAvailable() / (1024 * 1024));
        return false;
    }
    return true;
}

bool SchemaVersionManager::backupDatabaseFiles(QSqlDatabase& db, QString& error)
{
    const QString filePath = db.databaseName();
    if (filePath.isEmpty()) return true;

    
    
    
    
    {
        QSqlQuery checkpoint(db);
        if (checkpoint.exec(QStringLiteral("PRAGMA wal_checkpoint(TRUNCATE)")) && checkpoint.next()
            && checkpoint.value(0).toInt() != 0) {
            error = tr("Database is busy, please try again later.");
            return false;
        }
    }

    for (const QString& suffix : { QString(), QStringLiteral("-wal"), QStringLiteral("-shm") }) {
        const QString source = filePath + suffix;
        const QString backup = source + QStringLiteral(".bak");
        
        if (QFileInfo::exists(backup) && !QFile::remove(backup)) {
            error = tr("Failed to back up database file: %1").arg(QFileInfo(backup).fileName());
            return false;
        }
        if (!QFileInfo::exists(source)) continue;
        if (!QFile::copy(source, backup)) {
            error = tr("Failed to back up database file: %1").arg(QFileInfo(backup).fileName());
            return false;
        }
    }
    return true;
}

qint64 SchemaVersionManager::countForeignKeyViolations(QSqlDatabase& db)
{
    QSqlQuery query(db);
    if (!query.exec(QStringLiteral("PRAGMA foreign_key_check"))) return -1;
    qint64 count = 0;
    while (query.next()) ++count;
    return count;
}

void SchemaVersionManager::reportProgress(const QString& message)
{
    
    
    emit upgradeProgress(message);
}

void SchemaVersionManager::setUpgradeProgressCallback(UpgradeProgressCallback callback)
{
    disconnect(this, &SchemaVersionManager::upgradeProgress, this, nullptr);
    if (callback) {
        
        connect(this, &SchemaVersionManager::upgradeProgress, this,
                [callback](const QString& message) { callback(message); });
    }
}

void SchemaVersionManager::setDiskSpaceFactor(double factor)
{
    m_diskSpaceFactor.store(factor);
}

bool SchemaVersionManager::rebuildTable(QSqlDatabase& db, const TableSchema& target,
                                         const QMap<QString, QString>& columnRenames, QString& error)
{
    const QString oldName = quotedIdentifier(target.name);
    const QString newName = quotedIdentifier(target.name + QLatin1String(kNewTableSuffix));

    
    const QRegularExpressionMatch match = kCreateTableRe.match(target.createSql);
    if (!match.hasMatch()) {
        error = tr("Invalid CREATE TABLE statement for table %1.").arg(target.name);
        return false;
    }
    const QString createNew = target.createSql.left(match.capturedStart(1)) + newName
        + target.createSql.mid(match.capturedEnd(1));

    
    const TableSchema oldTable = readTableSchema(db, target.name, QString());

    
    
    QStringList targetColumns;
    QStringList sourceColumns;
    for (const ColumnDef& column : target.columns) {
        QString source;
        for (const ColumnDef& oldColumn : oldTable.columns) {
            if (oldColumn.name == column.name
                || columnRenames.value(target.name + QLatin1Char('.') + oldColumn.name) == column.name) {
                source = oldColumn.name;
                break;
            }
        }
        if (source.isEmpty()) {
            
            
            if (column.notNull && column.defaultVal.isNull()) {
                error = tr("Column %1.%2 does not allow NULL and has no default value, "
                           "so existing rows cannot be migrated.")
                            .arg(target.name, column.name);
                return false;
            }
            continue;
        }
        targetColumns.append(quotedIdentifier(column.name));
        sourceColumns.append(quotedIdentifier(source));
    }

    const QString dropNew = QStringLiteral("DROP TABLE IF EXISTS ") + newName;
    if (!execStatement(db, dropNew, &error) || !execStatement(db, createNew, &error)) return false;

    if (!targetColumns.isEmpty()) {
        qint64 totalRows = 0;
        {
            QSqlQuery query(db);
            if (!query.exec(QStringLiteral("SELECT COUNT(*) FROM ") + oldName)) {
                error = query.lastError().text();
                return false;
            }
            if (query.next()) totalRows = query.value(0).toLongLong();
        }

        
        const QString insertSql = QStringLiteral("INSERT INTO %1 (%2) SELECT %3 FROM %4 WHERE rowid > ? AND rowid <= ?")
            .arg(newName, targetColumns.join(QStringLiteral(", ")),
                 sourceColumns.join(QStringLiteral(", ")), oldName);
        const QString boundSql = QStringLiteral("SELECT max(rowid) FROM (SELECT rowid FROM %1 WHERE rowid > ? ORDER BY rowid LIMIT %2)")
            .arg(oldName).arg(kCopyBatchRows);

        qint64 lastRowId = std::numeric_limits<qint64>::min();
        qint64 copiedRows = 0;
        while (true) {
            qint64 upperRowId = 0;
            {
                QSqlQuery query(db);
                query.prepare(boundSql);
                query.addBindValue(lastRowId);
                if (!query.exec()) {
                    error = query.lastError().text();
                    return false;
                }
                if (!query.next() || query.value(0).isNull()) break;
                upperRowId = query.value(0).toLongLong();
            }

            qint64 inserted = 0;
            {
                QSqlQuery query(db);
                query.prepare(insertSql);
                query.addBindValue(lastRowId);
                query.addBindValue(upperRowId);
                if (!query.exec()) {
                    error = query.lastError().text();
                    return false;
                }
                inserted = query.numRowsAffected();
            }

            copiedRows += inserted;
            lastRowId = upperRowId;
            
            reportProgress(tr("Upgrading %1: %2 / %3").arg(target.name).arg(copiedRows).arg(totalRows));
            if (inserted < kCopyBatchRows) break;
        }
    }

    
    
    
    
    qint64 oldSequence = -1;
    {
        
        QSqlQuery query(db);
        query.prepare(QStringLiteral(
            "SELECT seq FROM main.sqlite_sequence WHERE name = ?"));
        query.addBindValue(target.name);
        if (query.exec() && query.next()) {
            oldSequence = query.value(0).toLongLong();
        }
    }

    
    if (!execStatement(db, QStringLiteral("DROP TABLE ") + oldName, &error)) return false;
    if (!execStatement(db, QStringLiteral("ALTER TABLE ") + newName + QStringLiteral(" RENAME TO ") + oldName, &error)) return false;
    for (const IndexDef& index : target.indexes) {
        if (!execStatement(db, index.createSql, &error)) return false;
    }

    if (oldSequence >= 0) {
        
        QSqlQuery query(db);
        query.prepare(QStringLiteral("UPDATE main.sqlite_sequence SET seq = ? WHERE name = ? AND seq < ?"));
        query.addBindValue(oldSequence);
        query.addBindValue(target.name);
        query.addBindValue(oldSequence);
        if (!query.exec()) {
            error = query.lastError().text();
            return false;
        }
        if (query.numRowsAffected() == 0) {
            QSqlQuery insertQuery(db);
            insertQuery.prepare(QStringLiteral("INSERT INTO main.sqlite_sequence (name, seq) VALUES (?, ?)"));
            insertQuery.addBindValue(target.name);
            insertQuery.addBindValue(oldSequence);
            if (!insertQuery.exec()) {
                error = insertQuery.lastError().text();
                return false;
            }
        }
    }
    return true;
}

bool SchemaVersionManager::upgradeSchema(QSqlDatabase& db, const QList<TableSchema>& target,
                                         const SchemaDiff& diff, const QList<MigrationScript>& pendingScripts,
                                         int currentVersion, int latestVersion, QString& error)
{
    const QString fileName = QFileInfo(db.databaseName()).fileName();

    if (!checkDiskSpace(db, error)) return false;
    if (!backupDatabaseFiles(db, error)) return false;

    reportProgress(tr("Database upgrade in progress: %1").arg(fileName));

    QMap<QString, QString> columnRenames;
    for (const MigrationScript& script : pendingScripts) {
        for (auto it = script.columnRenames.constBegin(); it != script.columnRenames.constEnd(); ++it) {
            columnRenames.insert(it.key(), it.value());
        }
    }

    
    
    int savedForeignKeys = 0;
    {
        QSqlQuery pragma(db);
        if (pragma.exec(QStringLiteral("PRAGMA foreign_keys")) && pragma.next()) {
            savedForeignKeys = pragma.value(0).toInt();
        }
        pragma.exec(QStringLiteral("PRAGMA foreign_keys = OFF"));
    }

    QString failure;
    bool anyRebuild = false;

    if (!db.transaction()) {
        failure = db.lastError().text();
    } else {
        
        const qint64 violationsBefore = countForeignKeyViolations(db);
        if (violationsBefore < 0) {
            failure = tr("Failed to check foreign key constraints.");
        }

        for (const TableDiff& tableDiff : diff.tables) {
            if (!failure.isEmpty()) break;

            const auto found = std::find_if(target.cbegin(), target.cend(),
                [&tableDiff](const TableSchema& t) { return t.name == tableDiff.name; });
            if (found == target.cend()) {
                failure = tr("No schema definition for table %1.").arg(tableDiff.name);
                break;
            }
            const TableSchema& table = *found;

            if (tableDiff.createTable) {
                if (!execStatement(db, table.createSql, &failure)) break;
            } else if (tableDiff.rebuild) {
                if (!rebuildTable(db, table, columnRenames, failure)) break;
                anyRebuild = true;
            } else {
                for (const QString& columnName : tableDiff.addColumns) {
                    const auto column = std::find_if(table.columns.cbegin(), table.columns.cend(),
                        [&columnName](const ColumnDef& c) { return c.name == columnName; });
                    QString definition = quotedIdentifier(column->name) + QLatin1Char(' ') + column->type;
                    if (column->notNull) definition += QStringLiteral(" NOT NULL");
                    if (!column->defaultVal.isNull()) {
                        definition += QStringLiteral(" DEFAULT ") + column->defaultVal.toString();
                    }
                    if (!execStatement(db, QStringLiteral("ALTER TABLE ") + quotedIdentifier(table.name)
                            + QStringLiteral(" ADD COLUMN ") + definition, &failure)) break;
                }
                if (!failure.isEmpty()) break;
            }

            
            for (const IndexDef& index : table.indexes) {
                const bool recreate = tableDiff.recreateIndexes.contains(index.name);
                const bool create = tableDiff.createTable || tableDiff.rebuild
                    || tableDiff.createIndexes.contains(index.name) || recreate;
                if (recreate
                    && !execStatement(db, QStringLiteral("DROP INDEX IF EXISTS ") + quotedIdentifier(index.name), &failure)) {
                    break;
                }
                if (create && !execStatement(db, index.createSql, &failure)) break;
            }
            if (!failure.isEmpty()) break;
        }

        
        if (failure.isEmpty()) {
            for (const MigrationScript& script : pendingScripts) {
                for (const QString& sql : script.sqlStatements) {
                    QSqlQuery query(db);
                    if (!query.exec(sql)) {
                        failure = tr("Migration to version %1 failed: %2")
                                      .arg(script.targetVersion).arg(query.lastError().text());
                        break;
                    }
                }
                if (!failure.isEmpty()) break;
            }
        }

        
        if (failure.isEmpty()) {
            SchemaDiff remaining;
            if (!isSchemaUpToDate(db, target, remaining) && !remaining.tables.isEmpty()) {
                QStringList names;
                for (const TableDiff& tableDiff : remaining.tables) names << tableDiff.name;
                failure = tr("The schema still differs from the application after upgrade: %1")
                             .arg(names.join(QStringLiteral(", ")));
            }
        }

        if (failure.isEmpty()) {
            const qint64 violationsAfter = countForeignKeyViolations(db);
            if (violationsAfter < 0) {
                failure = tr("Failed to check foreign key constraints.");
            } else if (violationsAfter > violationsBefore) {
                failure = tr("The upgrade would create %1 record(s) that violate foreign key constraints.")
                              .arg(violationsAfter - violationsBefore);
            }
        }

        
        if (failure.isEmpty()) {
            for (int version = qMax(currentVersion + 1, 1); version <= latestVersion; ++version) {
                QString description;
                for (const MigrationScript& script : pendingScripts) {
                    if (script.targetVersion == version) {
                        description = script.description;
                        break;
                    }
                }
                if (description.isEmpty() && version == 1) {
                    description = QString::fromLatin1(kBaselineDescription);
                }
                if (description.isEmpty()) description = tr("Schema upgraded to match the application");
                if (!insertVersionRecord(db, version, description)) {
                    failure = tr("Failed to record schema version %1.").arg(version);
                    break;
                }
            }
        }

        if (failure.isEmpty() && !db.commit()) {
            failure = tr("Failed to commit the upgrade: %1").arg(db.lastError().text());
        }
        if (!failure.isEmpty()) db.rollback();
    }

    
    {
        QSqlQuery pragma(db);
        pragma.exec(QStringLiteral("PRAGMA foreign_keys = %1")
                         .arg(savedForeignKeys ? QStringLiteral("ON") : QStringLiteral("OFF")));
    }

    if (!failure.isEmpty()) {
        error = failure;
        return false;
    }

    
    if (anyRebuild) {
        QSqlQuery query(db);
        query.exec(QStringLiteral("PRAGMA incremental_vacuum"));
    }

    return true;
}

bool SchemaVersionManager::checkAndUpgrade(QSqlDatabase& db, DatabaseType type)
{
    int currentVersion = getCurrentVersion(db);
    if (currentVersion < 0) {
        qWarning() << "SchemaVersionManager: schema_version structure is invalid in" << db.connectionName();
        emit upgradeError(type, 0, tr("Database version table (schema_version) is corrupted or not a table."));
        return false;
    }

    
    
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

    
    QList<MigrationScript> pendingScripts;
    {
        QMutexLocker locker(&m_migrationMutex);
        pendingScripts = (type == DatabaseType::Base) ? m_baseMigrations : m_shardMigrations;
    }
    std::sort(pendingScripts.begin(), pendingScripts.end(),
              [](const MigrationScript& a, const MigrationScript& b) {
                  return a.targetVersion < b.targetVersion;
              });
    pendingScripts.erase(std::remove_if(pendingScripts.begin(), pendingScripts.end(),
        [currentVersion](const MigrationScript& script) { return script.targetVersion <= currentVersion; }),
        pendingScripts.end());

    QList<TableSchema> target;
    SchemaDiff diff;
    QString error;
    bool ok = false;

    if (!readTargetSchema(db, type, target)) {
        error = tr("Failed to read the schema definitions of the application.");
    } else {
        const bool upToDate = isSchemaUpToDate(db, target, diff);
        
        const bool fresh = currentVersion == 0
            && std::all_of(diff.tables.cbegin(), diff.tables.cend(),
                           [](const TableDiff& tableDiff) { return tableDiff.createTable; });
        if (fresh) {
            ok = initializeFreshDatabase(db, type);
            
            
            
            if (ok && !pendingScripts.isEmpty()) {
                ok = db.transaction();
                if (!ok) error = db.lastError().text();
                for (const MigrationScript& script : pendingScripts) {
                    for (const QString& sql : script.sqlStatements) {
                        if (sql.trimmed().isEmpty()) continue;
                        QSqlQuery query(db);
                        if (!query.exec(sql)) {
                            error = query.lastError().text();
                            ok = false;
                            break;
                        }
                    }
                    if (!ok) break;
                }
                if (ok) {
                    QSqlQuery clearQuery(db);
                    if (!clearQuery.exec(QStringLiteral("DELETE FROM schema_version"))) {
                        error = clearQuery.lastError().text();
                        ok = false;
                    }
                }
                if (ok) {
                    ok = insertVersionRecord(db, latestVersion, pendingScripts.last().description);
                    if (!ok) error = db.lastError().text();
                }
                if (ok) {
                    ok = db.commit();
                    if (!ok) error = db.lastError().text();
                }
                if (!ok) {
                    db.rollback();
                }
            }
            if (!ok && error.isEmpty()) error = tr("Failed to initialize the database.");
        } else if (upToDate && currentVersion == latestVersion) {
            
            return true;
        
        } else {
            bool versionTableExisted = false;
            {
                QSqlQuery existsQuery(db);
                if (existsQuery.exec(QStringLiteral(
                        "SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = 'schema_version'"))) {
                    versionTableExisted = existsQuery.next();
                }
            }
            if (!ensureVersionTable(db, type)) {
                error = tr("Database version table (schema_version) has an invalid structure (missing columns).");
            } else if (upgradeSchema(db, target, diff, pendingScripts, currentVersion, latestVersion, error)) {
                ok = true;
                if (currentVersion != latestVersion) {
                    emit upgradeCompleted(type, currentVersion, latestVersion);
                }
            } else if (!versionTableExisted) {
                
                
                QSqlQuery dropQuery(db);
                if (!dropQuery.exec(QStringLiteral("DROP TABLE schema_version"))) {
                    qWarning() << "SchemaVersionManager: Failed to remove the version table after a failed upgrade:"
                               << dropQuery.lastError().text();
                }
            }
        }
    }

    if (!ok) {
        qWarning() << "SchemaVersionManager: Upgrade failed for" << db.connectionName() << ":" << error;
        
        emit upgradeError(type, latestVersion, error);
        return false;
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

    
    
    const int latestVersion = getLatestVersion(type);
    QList<TableSchema> target;
    QSqlDatabase schemaDb = databases.first();
    if (!readTargetSchema(schemaDb, type, target)) return false;
    QStringList backups(databases.size());
    auto cleanupBackup = [](const QString& mainBackup) {
        QString base = mainBackup;
        base.chop(QStringLiteral(".batchbak").size());
        for (const QString& suffix : {QString(), QStringLiteral("-wal"), QStringLiteral("-shm")}) {
            QFile::remove(base + suffix + QStringLiteral(".batchbak"));
        }
    };
    for (int i = 0; i < databases.size(); ++i) {
        QSqlDatabase db = databases[i];
        SchemaDiff diff;
        const bool needsUpgrade = versions[i] != latestVersion || !isSchemaUpToDate(db, target, diff);
        if (!needsUpgrade) continue;
        QString error;
        if (!backupDatabaseFiles(db, error)) {
            for (const QString& backup : backups) {
                if (!backup.isEmpty()) cleanupBackup(backup);
            }
            return false;
        }
        bool batchBackupReady = true;
        for (const QString& suffix : {QString(), QStringLiteral("-wal"), QStringLiteral("-shm")}) {
            const QString source = db.databaseName() + suffix + QStringLiteral(".bak");
            if (!QFileInfo::exists(source)) continue;
            const QString batchBackup = db.databaseName() + suffix + QStringLiteral(".batchbak");
            if (QFileInfo::exists(batchBackup) && !QFile::remove(batchBackup)) {
                batchBackupReady = false;
                break;
            }
            if (!QFile::rename(source, batchBackup)) {
                batchBackupReady = false;
                break;
            }
        }
        if (!batchBackupReady) {
            for (const QString& backup : backups) {
                if (!backup.isEmpty()) cleanupBackup(backup);
            }
            return false;
        }
        backups[i] = db.databaseName() + QStringLiteral(".batchbak");
    }

    auto restoreBackup = [](QSqlDatabase& db, const QString& mainBackup) {
        if (!QFileInfo::exists(mainBackup)) return false;
        const QString filePath = db.databaseName();
        db.close();
        for (const QString& suffix : {QString(), QStringLiteral("-wal"), QStringLiteral("-shm")}) {
            const QString backup = filePath + suffix + QStringLiteral(".batchbak");
            const QString target = filePath + suffix;
            if (QFileInfo::exists(backup)) {
                
                if (QFileInfo::exists(target) && !QFile::remove(target)) return false;
                if (!QFile::copy(backup, target)) return false;
            } else if (!suffix.isEmpty()) {
                QFile::remove(target); 
            }
        }
        return db.open();
    };

    
    for (int i = 0; i < databases.size(); ++i) {
        QSqlDatabase db = databases[i];
        if (checkAndUpgrade(db, type)) continue;

        qWarning() << "SchemaVersionManager: Migration failed for shard" << db.connectionName()
                   << "; rolling back the batch";
        for (int j = 0; j < backups.size(); ++j) {
            if (backups[j].isEmpty()) continue;
            QSqlDatabase restoreDb = databases[j];
            if (restoreBackup(restoreDb, backups[j])) {
                cleanupBackup(backups[j]);
            } else {
                qCritical() << "SchemaVersionManager: Failed to restore batch backup (preserved):"
                            << backups[j];
            }
        }
        return false;
    }

    for (const QString& backup : backups) {
        if (!backup.isEmpty()) cleanupBackup(backup);
    }
    return true;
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
