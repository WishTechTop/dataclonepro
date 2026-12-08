/*
 * DataClonePro - Database Manager Implementation
 * Manages SQLite database connection, initialization and operations
 * Copyright (C) 2026
 */

#include "databasemanager.h"
#include "schemaversionmanager.h"
#include "shardmanager.h"

#include <QSqlQuery>
#include <QSqlError>
#include <QStandardPaths>
#include <QDir>
#include <QFile>
#include <QDebug>
#include <QDateTime>
#include <QThread>
#include <QCoreApplication>
#include <QRegularExpression>
#include <QSqlDriver>
#include <QLocale>
#include <sqlite3.h>

#ifdef Q_OS_MAC
#include <CoreFoundation/CoreFoundation.h>
#endif


const QString DatabaseManager::CONNECTION_NAME = QStringLiteral("DataCloneProDB");
const QString DatabaseManager::DATABASE_FILENAME = QStringLiteral("dataclonepro_base.db");

DatabaseManager& DatabaseManager::instance()
{
    static DatabaseManager instance;
    return instance;
}

DatabaseManager::DatabaseManager(QObject* parent)
    : QObject(parent)
    , m_connected(0)
{
}

DatabaseManager::~DatabaseManager()
{
    
    
    if (m_connected.loadAcquire()) {
        qWarning() << "DatabaseManager: Destructor called without prior shutdown() - forcing cleanup";
        shutdown();
    }
}

bool DatabaseManager::initialize()
{
    return initialize(getDatabasePath());
}

bool DatabaseManager::initialize(const QString& dbPath)
{
    
    QMutexLocker locker(&m_initMutex);
    
    if (m_connected.loadAcquire()) {
        qDebug() << "DatabaseManager: Already connected";
        return true;
    }

    
    QFileInfo fileInfo(dbPath);
    QDir dir = fileInfo.absoluteDir();
    if (!dir.exists()) {
        if (!dir.mkpath(".")) {
            QString error = QString("Failed to create database directory: %1").arg(dir.absolutePath());
            qWarning() << "DatabaseManager:" << error;
            emit connectionError(error);
            return false;
        }
    }

    
    
    
    
    
    m_database = QSqlDatabase::addDatabase("QSQLITE", CONNECTION_NAME);
    if (!m_database.isValid()) {
        qWarning() << "DatabaseManager: Failed to add database - driver not available";
        emit connectionError("Failed to add database - driver not available");
        return false;
    }
    m_database.setDatabaseName(dbPath);
    
    m_database.setConnectOptions("QSQLITE_BUSY_TIMEOUT=5000");

    
    if (!m_database.open()) {
        QString error = QString("Failed to open database: %1").arg(m_database.lastError().text());
        qWarning() << "DatabaseManager:" << error;
        emit connectionError(error);
        return false;
    }

    
    qDebug() << "DatabaseManager: Database opened successfully";

    
    QSqlQuery query(m_database);
    bool isNewDatabase = true;
    if (query.exec("SELECT count(*) FROM sqlite_master WHERE type='table' AND name NOT LIKE 'sqlite_%'")) {
        if (query.next() && query.value(0).toInt() > 0) {
            isNewDatabase = false;
        }
    } else {
        
        isNewDatabase = false;
    }

    
    auto& svm = SchemaVersionManager::instance();
    for (const auto& pragma : svm.getBasePragmaStatements(isNewDatabase)) {
        if (!query.exec(pragma)) {
            qWarning() << "DatabaseManager: Failed to execute PRAGMA:" << pragma << query.lastError().text();
        } else if (pragma.contains("journal_mode", Qt::CaseInsensitive)) {
            qDebug() << "DatabaseManager: WAL mode enabled";
        }
    }

    
    if (!svm.ensureVersionTable(m_database, SchemaVersionManager::DatabaseType::Base) ||
        !svm.checkAndUpgrade(m_database, SchemaVersionManager::DatabaseType::Base)) {

        
        QString corruptPath = m_database.databaseName();
        m_database.close();
        m_database = QSqlDatabase();
        QSqlDatabase::removeDatabase(CONNECTION_NAME);

        QFileInfo corruptInfo(corruptPath);
        if (corruptInfo.exists() && corruptInfo.size() == 0) {
            qWarning() << "DatabaseManager: Removing corrupt 0-byte database and retrying:" << corruptPath;
            QFile::remove(corruptPath);

            m_database = QSqlDatabase::addDatabase("QSQLITE", CONNECTION_NAME);
            if (!m_database.isValid()) {
                qWarning() << "DatabaseManager: Failed to add database on retry - driver not available";
                emit connectionError("Failed to add database - driver not available");
                return false;
            }
            m_database.setDatabaseName(corruptPath);
            m_database.setConnectOptions("QSQLITE_BUSY_TIMEOUT=5000");

            if (m_database.open()) {
                QSqlQuery retryQuery(m_database);
                for (const auto& pragma : svm.getBasePragmaStatements(true)) {
                    retryQuery.exec(pragma);
                }
                if (svm.ensureVersionTable(m_database, SchemaVersionManager::DatabaseType::Base) &&
                    svm.checkAndUpgrade(m_database, SchemaVersionManager::DatabaseType::Base)) {
                    qDebug() << "DatabaseManager: Database recreated successfully after removing corrupt file";
                    isNewDatabase = true;
                } else {
                    qWarning() << "DatabaseManager: Failed to recreate database after removing corrupt file";
                    m_database.close();
                    emit connectionError("Failed to initialize database");
                    return false;
                }
            } else {
                qWarning() << "DatabaseManager: Failed to reopen database after removing corrupt file";
                emit connectionError("Failed to initialize database");
                return false;
            }
        } else {
            qWarning() << "DatabaseManager: Database initialization failed and file is not 0-byte, cannot auto-recover";
            emit connectionError("Failed to initialize database");
            return false;
        }
    }

    
    m_connected.storeRelease(1);
    
    m_notConnectedWarned.storeRelease(0);

    
    
    cleanupExpiredRecords();

    if (isNewDatabase) {
        QString langKey = "app/defaultLanguage";
        QString existingLang = loadSetting(langKey, "");
        if (existingLang.isEmpty()) {
            QString localeName = QLocale::system().name();
            QString defaultLang;
#ifdef Q_OS_MAC
            CFArrayRef langs = CFLocaleCopyPreferredLanguages();
            if (langs) {
                if (CFArrayGetCount(langs) > 0) {
                    CFStringRef firstLang = static_cast<CFStringRef>(CFArrayGetValueAtIndex(langs, 0));
                    char buffer[64] = {0};
                    if (CFStringGetCString(firstLang, buffer, sizeof(buffer), kCFStringEncodingUTF8)) {
                        QString langStr = QString::fromUtf8(buffer);
                        if (langStr.startsWith("zh-Hans") || langStr.startsWith("zh_CN"))
                            defaultLang = "zh";
                    }
                }
                CFRelease(langs);
            }
#endif
            if (defaultLang.isEmpty()) {
                defaultLang = (localeName.startsWith("zh_CN") || localeName.startsWith("zh_Hans")) ? "zh" : "en";
            }
            saveSetting(langKey, defaultLang);
            qDebug() << "DatabaseManager: Set default language to" << defaultLang
                     << "based on system locale:" << localeName
                     << "bcp47:" << QLocale::system().bcp47Name();
        }
    }

    qDebug() << "DatabaseManager: Initialization completed successfully";
    return true;
}

void DatabaseManager::shutdown()
{
    if (!m_connected.loadAcquire()) {
        return;
    }

    qDebug() << "DatabaseManager: Shutting down...";

    if (m_database.isOpen()) {
        
        QSqlQuery query(m_database);
        query.exec("PRAGMA wal_checkpoint(TRUNCATE)");
        m_database.close();
    }

    
    QString connName = m_database.connectionName();
    m_database = QSqlDatabase();

    
    QSqlDatabase::removeDatabase(connName);

    m_connected.storeRelease(0);
    qDebug() << "DatabaseManager: Shutdown completed";
}

bool DatabaseManager::isConnected() const
{
    return m_connected.loadAcquire() && m_database.isOpen();
}

QSqlDatabase DatabaseManager::getDatabase() const
{
    if (QThread::currentThread() != QCoreApplication::instance()->thread()) {
        qWarning() << "DatabaseManager: getDatabase() called from background thread - use ShardManager::getThreadLocalDatabases() instead";
        return QSqlDatabase();
    }
    return m_database;
}

bool DatabaseManager::executeQuery(const QString& sql)
{
    if (!isConnected()) {
        qWarning() << "DatabaseManager: Cannot execute query - not connected";
        return false;
    }

    
    
    
    QString trimmed = sql.trimmed().toUpper();
    if (trimmed.startsWith("INSERT") || trimmed.startsWith("UPDATE") ||
        trimmed.startsWith("DELETE") || trimmed.startsWith("SELECT")) {
        qWarning() << "DatabaseManager: executeQuery() must not be used for data operations."
                    << "Use parameterized queries (QSqlQuery::prepare + bindValue) instead."
                    << "Rejected SQL:" << sql.left(80);
        return false;  
    }

    QSqlQuery query(m_database);
    if (!query.exec(sql)) {
        qWarning() << "DatabaseManager: Query failed:" << query.lastError().text();
        return false;
    }

    return true;
}

bool DatabaseManager::beginTransaction()
{
    if (!isConnected()) {
        qWarning() << "DatabaseManager: Cannot begin transaction - not connected";
        return false;
    }

    
    if (QThread::currentThread() != this->thread()) {
        qWarning() << "DatabaseManager: beginTransaction() called from non-main thread!"
                   << "Thread:" << QThread::currentThreadId();
        return false;
    }

    if (!m_database.transaction()) {
        qWarning() << "DatabaseManager: Failed to begin transaction:" << m_database.lastError().text();
        return false;
    }

    return true;
}

bool DatabaseManager::commitTransaction()
{
    if (!isConnected()) {
        qWarning() << "DatabaseManager: Cannot commit transaction - not connected";
        return false;
    }

    
    if (QThread::currentThread() != this->thread()) {
        qWarning() << "DatabaseManager: commitTransaction() called from non-main thread!"
                   << "Thread:" << QThread::currentThreadId();
        return false;
    }

    if (!m_database.commit()) {
        qWarning() << "DatabaseManager: Failed to commit transaction:" << m_database.lastError().text();
        return false;
    }

    return true;
}

bool DatabaseManager::rollbackTransaction()
{
    if (!isConnected()) {
        qWarning() << "DatabaseManager: Cannot rollback transaction - not connected";
        return false;
    }

    
    if (QThread::currentThread() != this->thread()) {
        qWarning() << "DatabaseManager: rollbackTransaction() called from non-main thread!"
                   << "Thread:" << QThread::currentThreadId();
        return false;
    }

    if (!m_database.rollback()) {
        qWarning() << "DatabaseManager: Failed to rollback transaction:" << m_database.lastError().text();
        return false;
    }

    return true;
}

void DatabaseManager::cleanupExpiredRecords()
{
    
    
    
    
    if (!isConnected()) {
        return;
    }

    QSqlQuery query(m_database);
    
    query.prepare("DELETE FROM log_entries WHERE created_at < datetime('now', 'localtime', '-30 days')");
    if (!query.exec()) {
        qWarning() << "DatabaseManager: Failed to cleanup expired log entries:" << query.lastError().text();
    } else {
        int deleted = query.numRowsAffected();
        if (deleted > 0) {
            qDebug() << "DatabaseManager: Cleaned up" << deleted << "expired log entries";
        }
    }
}

bool DatabaseManager::backup(const QString& backupPath)
{
    
    
    if (!isConnected()) {
        qWarning() << "DatabaseManager: Cannot backup - not connected";
        return false;
    }

    if (ShardManager::instance().isShuttingDown()) {
        qWarning() << "DatabaseManager: Cannot backup - ShardManager is shutting down";
        return false;
    }

    QFileInfo backupInfo(backupPath);
    QDir backupDir = backupInfo.absoluteDir();
    if (!backupDir.exists()) {
        if (!backupDir.mkpath(".")) {
            qWarning() << "DatabaseManager: Failed to create backup directory";
            return false;
        }
    }

    if (QFile::exists(backupPath)) {
        if (!QFile::remove(backupPath)) {
            qWarning() << "DatabaseManager: Failed to remove existing backup file";
            return false;
        }
    }

    QVariant sourceHandle = m_database.driver()->handle();
    if (!sourceHandle.isValid() || qstrcmp(sourceHandle.typeName(), "sqlite3*") != 0) {
        qWarning() << "DatabaseManager: Cannot obtain native SQLite handle for backup";
        return false;
    }
    void* handleData = sourceHandle.data();
    if (!handleData) {
        qWarning() << "DatabaseManager: SQLite handle data is null";
        return false;
    }
    sqlite3* sourceDb = *static_cast<sqlite3**>(handleData);

    sqlite3* destDb = nullptr;
    int rc = sqlite3_open(backupPath.toUtf8().constData(), &destDb);
    if (rc != SQLITE_OK) {
        qWarning() << "DatabaseManager: Failed to open backup database:" << (destDb ? sqlite3_errmsg(destDb) : "unknown error");
        sqlite3_close(destDb);
        return false;
    }

    sqlite3_backup* backup = sqlite3_backup_init(destDb, "main", sourceDb, "main");
    if (!backup) {
        qWarning() << "DatabaseManager: Failed to initialize SQLite backup:" << sqlite3_errmsg(destDb);
        sqlite3_close(destDb);
        return false;
    }

    
    
    rc = sqlite3_backup_step(backup, -1);
    if (rc != SQLITE_DONE) {
        qWarning() << "DatabaseManager: SQLite backup failed, code:" << rc
                   << "msg:" << sqlite3_errmsg(destDb);
        sqlite3_backup_finish(backup);
        sqlite3_close(destDb);
        QFile::remove(backupPath);
        return false;
    }

    sqlite3_backup_finish(backup);
    sqlite3_close(destDb);

    qDebug() << "DatabaseManager: Database backed up to" << backupPath;
    return true;
}

QString DatabaseManager::getDatabasePath()
{
    
    
    
    
    QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    
    
    QDir dir(dataDir);
    if (!dir.exists()) {
        dir.mkpath(".");
    }
    
    return dataDir + "/" + DATABASE_FILENAME;
}

bool DatabaseManager::saveSetting(const QString& key, const QString& value)
{
    if (!isConnected()) {
        warnNotConnected("Cannot save setting");
        return false;
    }

    QSqlQuery query(m_database);
    query.prepare(R"(
        INSERT INTO app_settings (key, value)
        VALUES (:key, :value)
        ON CONFLICT(key) DO UPDATE SET value = excluded.value
    )");
    query.bindValue(":key", key);
    query.bindValue(":value", value);

    if (!query.exec()) {
        qWarning() << "DatabaseManager: Failed to save setting:" << query.lastError().text();
        return false;
    }

    return true;
}

QString DatabaseManager::loadSetting(const QString& key, const QString& defaultValue)
{
    if (!isConnected()) {
        warnNotConnected("Cannot load setting");
        return defaultValue;
    }

    QSqlQuery query(m_database);
    query.prepare("SELECT value FROM app_settings WHERE key = :key");
    query.bindValue(":key", key);

    if (!query.exec()) {
        qWarning() << "DatabaseManager: Failed to load setting:" << query.lastError().text();
        return defaultValue;
    }

    if (query.next()) {
        return query.value(0).toString();
    }

    return defaultValue;
}

bool DatabaseManager::saveSettingInt(const QString& key, int value)
{
    return saveSetting(key, QString::number(value));
}

int DatabaseManager::loadSettingInt(const QString& key, int defaultValue)
{
    QString value = loadSetting(key, QString());
    if (value.isEmpty()) {
        return defaultValue;
    }
    
    bool ok;
    int result = value.toInt(&ok);
    return ok ? result : defaultValue;
}

bool DatabaseManager::saveSettingBlob(const QString& key, const QByteArray& value)
{
    if (!isConnected()) {
        warnNotConnected("Cannot save setting blob");
        return false;
    }

    QSqlQuery query(m_database);
    query.prepare(R"(
        INSERT INTO app_settings (key, value_blob)
        VALUES (:key, :value_blob)
        ON CONFLICT(key) DO UPDATE SET value_blob = excluded.value_blob
    )");
    query.bindValue(":key", key);
    query.bindValue(":value_blob", value);

    if (!query.exec()) {
        qWarning() << "DatabaseManager: Failed to save setting blob:" << query.lastError().text();
        return false;
    }

    return true;
}

bool DatabaseManager::saveSettingWithValueAndBlob(const QString& key, const QString& textValue, const QByteArray& blobValue)
{
    if (!isConnected()) {
        warnNotConnected("Cannot save setting with blob");
        return false;
    }

    QSqlQuery query(m_database);
    query.prepare(R"(
        INSERT INTO app_settings (key, value, value_blob)
        VALUES (:key, :value, :value_blob)
        ON CONFLICT(key) DO UPDATE SET value = excluded.value, value_blob = excluded.value_blob
    )");
    query.bindValue(":key", key);
    query.bindValue(":value", textValue);
    query.bindValue(":value_blob", blobValue);

    if (!query.exec()) {
        qWarning() << "DatabaseManager: Failed to save setting with blob:" << query.lastError().text();
        return false;
    }

    return true;
}

QByteArray DatabaseManager::loadSettingBlob(const QString& key)
{
    if (!isConnected()) {
        warnNotConnected("Cannot load setting blob");
        return QByteArray();
    }

    QSqlQuery query(m_database);
    query.prepare("SELECT value_blob FROM app_settings WHERE key = :key");
    query.bindValue(":key", key);

    if (!query.exec()) {
        qWarning() << "DatabaseManager: Failed to load setting blob:" << query.lastError().text();
        return QByteArray();
    }

    if (query.next()) {
        return query.value(0).toByteArray();
    }

    return QByteArray();
}

