/*
 * DataClonePro - Database Manager
 * Manages SQLite database connection, initialization and operations
 * Copyright (C) 2026
 */

#ifndef DATABASEMANAGER_H
#define DATABASEMANAGER_H

#include <QObject>
#include <QList>
#include <QSqlDatabase>
#include <QString>
#include <QAtomicInt>
#include <QMutex>

#include "schemaversionmanager.h"

  
class DatabaseManager : public QObject
{
    Q_OBJECT

public:
      
    static DatabaseManager& instance();

    
    DatabaseManager(const DatabaseManager&) = delete;
    DatabaseManager& operator=(const DatabaseManager&) = delete;

    
      
    bool initialize();

      
    bool initialize(const QString& dbPath);

      
    void shutdown();

      
    bool isConnected() const;

    
      
    QSqlDatabase getDatabase() const;

      
    bool beginTransaction();

      
    bool commitTransaction();

      
    bool rollbackTransaction();

    
      
    void cleanupExpiredRecords();

      
    bool backup(const QString& backupPath);

    
      
    bool saveSetting(const QString& key, const QString& value);

      
    QString loadSetting(const QString& key, const QString& defaultValue = QString());

      
    bool saveSettingInt(const QString& key, int value);

      
    int loadSettingInt(const QString& key, int defaultValue = 0);

      
    bool saveSettingBlob(const QString& key, const QByteArray& value);

    bool saveSettingWithValueAndBlob(const QString& key, const QString& textValue, const QByteArray& blobValue);

      
    QByteArray loadSettingBlob(const QString& key);

    
      
    static QString getDatabasePath();

signals:
      
    void connectionError(const QString& error);

private:
      
    explicit DatabaseManager(QObject* parent = nullptr);

      
    ~DatabaseManager();

      
    bool executeQuery(const QString& sql);

    
    void warnNotConnected(const char* what) {
        if (m_notConnectedWarned.fetchAndAddRelaxed(0) == 0) {
            qWarning() << "DatabaseManager:" << what << "- not connected"
                       << "(subsequent not-connected warnings suppressed until reconnect)";
            m_notConnectedWarned.storeRelease(1);
        }
    }

    QSqlDatabase m_database;    
    QAtomicInt m_connected;     
    
    
    
    QAtomicInt m_notConnectedWarned;
    QMutex m_initMutex;         

    static const QString CONNECTION_NAME;      
    static const QString DATABASE_FILENAME;    
};

#endif 

