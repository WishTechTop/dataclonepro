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
    };

    

      
    QStringList getCreateTableStatements(DatabaseType type) const;

      
    QStringList getCreateIndexStatements(DatabaseType type) const;

    

      
    QStringList getBasePragmaStatements(bool isNewDatabase) const;

      
    QStringList getShardPragmaStatements(bool isActive, bool isNewShard, bool isThreadLocal = false) const;

    

      
    int getCurrentVersion(QSqlDatabase& db) const;

      
    int getLatestVersion(DatabaseType type) const;

      
    bool ensureVersionTable(QSqlDatabase& db, DatabaseType type);

      
    bool checkAndUpgrade(QSqlDatabase& db, DatabaseType type);

      
    bool checkAndUpgradeBatch(const QList<QSqlDatabase>& databases, DatabaseType type);

      
    void registerMigration(DatabaseType type, const MigrationScript& script);

    

      
    QList<ChecksumAlgorithm> getVisibleAlgorithms() const;

      
    bool setVisibleAlgorithms(const QList<ChecksumAlgorithm>& algorithms);

      
    ChecksumAlgorithm getDefaultAlgorithm() const;

      
    bool setDefaultAlgorithm(ChecksumAlgorithm algorithm);

signals:
      
    void upgradeCompleted(DatabaseType type, int fromVersion, int toVersion);

      
    void upgradeError(DatabaseType type, int failedVersion, const QString& error);

private:
      
    explicit SchemaVersionManager(QObject* parent = nullptr);

      
    ~SchemaVersionManager();

      
    bool executeMigration(QSqlDatabase& db, const MigrationScript& script, DatabaseType type);

      
    bool insertVersionRecord(QSqlDatabase& db, int version, const QString& description);

      
    void registerBuiltinMigrations();

    QList<MigrationScript> m_baseMigrations;    
    QList<MigrationScript> m_shardMigrations;   
    mutable QMutex m_migrationMutex;
};

#endif 
