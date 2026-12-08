/*
 * DataClonePro - Schema Version Manager
 * Centralized database schema definition, PRAGMA configuration, and version migration management
 * Copyright (C) 2026
 */

#ifndef SCHEMAVERSIONMANAGER_H
#define SCHEMAVERSIONMANAGER_H

#include <QObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QSqlDatabase>
#include <QMutex>
#include <QMap>
#include <QVariant>

#include <functional>
#include <atomic>

#include "../models/datamodels.h"

  
class SchemaVersionManager : public QObject
{
    Q_OBJECT

public:
      
    static SchemaVersionManager& instance();

    
    SchemaVersionManager(const SchemaVersionManager&) = delete;
    SchemaVersionManager& operator=(const SchemaVersionManager&) = delete;

      
    enum class DatabaseType {
        Base,       
        WorkShard   
    };

      
    struct MigrationScript {
        int targetVersion;          
        QString description;        
        QStringList sqlStatements;  
        
        
        QMap<QString, QString> columnRenames;
    };

    

      
    QStringList getCreateTableStatements(DatabaseType type) const;

      
    QStringList getCreateIndexStatements(DatabaseType type) const;

    

      
    QStringList getBasePragmaStatements(bool isNewDatabase) const;

      
    QStringList getShardPragmaStatements(bool isActive, bool isNewShard, bool isThreadLocal = false) const;

    

      
    int getCurrentVersion(QSqlDatabase& db) const;

      
    int getLatestVersion(DatabaseType type) const;

      
    bool ensureVersionTable(QSqlDatabase& db, DatabaseType type);

      
    bool checkAndUpgrade(QSqlDatabase& db, DatabaseType type);

      
    using UpgradeProgressCallback = std::function<void(const QString& message)>;

      
    void setUpgradeProgressCallback(UpgradeProgressCallback callback);

      
    void setDiskSpaceFactor(double factor);

      
    bool checkAndUpgradeBatch(const QList<QSqlDatabase>& databases, DatabaseType type);

      
    void registerMigration(DatabaseType type, const MigrationScript& script);

    

      
    QList<ChecksumAlgorithm> getVisibleAlgorithms() const;

      
    bool setVisibleAlgorithms(const QList<ChecksumAlgorithm>& algorithms);

      
    ChecksumAlgorithm getDefaultAlgorithm() const;

      
    bool setDefaultAlgorithm(ChecksumAlgorithm algorithm);

signals:
      
    void upgradeCompleted(DatabaseType type, int fromVersion, int toVersion);

      
    void upgradeError(DatabaseType type, int failedVersion, const QString& error);

      
    void upgradeProgress(const QString& message);

private:
    

     
    struct ColumnDef {
        QString name;
        QString type;
        bool notNull = false;
        QVariant defaultVal;
        int pk = 0;
    };

     
    struct IndexDef {
        QString name;
        QStringList columns;
        bool unique = false;
        QString createSql;  
    };

     
    struct TableSchema {
        QString name;
        QString createSql;  
        QList<ColumnDef> columns;
        QList<IndexDef> indexes;
        QStringList constraintSignatures;    
        QStringList foreignKeySignatures;    
    };

     
    struct TableDiff {
        QString name;
        bool createTable = false;   
        bool rebuild = false;       
        QStringList addColumns;      
        QStringList createIndexes;  
        QStringList recreateIndexes;  
    };

     
    struct SchemaDiff {
        QList<TableDiff> tables;  
    };

      
    static TableSchema readTableSchema(QSqlDatabase& db, const QString& table, const QString& schema);

      
    bool readTargetSchema(QSqlDatabase& db, DatabaseType type, QList<TableSchema>& target) const;

      
    bool isSchemaUpToDate(QSqlDatabase& db, const QList<TableSchema>& target, SchemaDiff& diff) const;

      
    bool upgradeSchema(QSqlDatabase& db, const QList<TableSchema>& target, const SchemaDiff& diff,
                       const QList<MigrationScript>& pendingScripts, int currentVersion, int latestVersion,
                       QString& error);

      
    void reportProgress(const QString& message);

      
    bool rebuildTable(QSqlDatabase& db, const TableSchema& target,
                      const QMap<QString, QString>& columnRenames, QString& error);

      
    static bool backupDatabaseFiles(QSqlDatabase& db, QString& error);

      
    bool checkDiskSpace(QSqlDatabase& db, QString& error) const;

      
    bool initializeFreshDatabase(QSqlDatabase& db, DatabaseType type);

      
    static qint64 countForeignKeyViolations(QSqlDatabase& db);
      
    explicit SchemaVersionManager(QObject* parent = nullptr);

      
    ~SchemaVersionManager();

      
    bool executeMigration(QSqlDatabase& db, const MigrationScript& script, DatabaseType type);

      
    bool insertVersionRecord(QSqlDatabase& db, int version, const QString& description);

      
    void registerBuiltinMigrations();

    QList<MigrationScript> m_baseMigrations;    
    QList<MigrationScript> m_shardMigrations;   
    mutable QMutex m_migrationMutex;
    std::atomic<double> m_diskSpaceFactor { 2.2 };  
};

#endif 
