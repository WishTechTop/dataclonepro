/**
 * DataClonePro - Secure Storage
 * Cross-platform secure password storage using OS keychain/keyring
 * Copyright (C) 2026
 */

#ifndef SECURESTORAGE_H
#define SECURESTORAGE_H

#include <QString>
#include <QByteArray>
#include <QObject>

  
class SecureStorage : public QObject
{
    Q_OBJECT

public:
      
    static SecureStorage& instance();

      
    bool storePassword(const QString& service, const QString& account, const QString& password);

      
    QString retrievePassword(const QString& service, const QString& account);

      
    bool deletePassword(const QString& service, const QString& account);

      
    bool isAvailable() const;

      
    QString lastError() const { return m_lastError; }

      
    bool lastRetrieveFailed() const { return m_lastRetrieveFailed; }

signals:
    void errorOccurred(const QString& error);

private:
    SecureStorage(QObject* parent = nullptr);
    ~SecureStorage();
    SecureStorage(const SecureStorage&) = delete;
    SecureStorage& operator=(const SecureStorage&) = delete;

#ifdef Q_OS_WIN
    bool storePasswordWindows(const QString& service, const QString& account, const QString& password);
    QString retrievePasswordWindows(const QString& service, const QString& account);
    bool deletePasswordWindows(const QString& service, const QString& account);
#endif

#ifdef Q_OS_MAC
    bool storePasswordMac(const QString& service, const QString& account, const QString& password);
    QString retrievePasswordMac(const QString& service, const QString& account);
    bool deletePasswordMac(const QString& service, const QString& account);
#endif

#ifdef Q_OS_LINUX
    bool storePasswordLinux(const QString& service, const QString& account, const QString& password);
    QString retrievePasswordLinux(const QString& service, const QString& account);
    bool deletePasswordLinux(const QString& service, const QString& account);
#endif

    
    bool storePasswordFallback(const QString& service, const QString& account, const QString& password);
    QString retrievePasswordFallback(const QString& service, const QString& account);
    bool deletePasswordFallback(const QString& service, const QString& account);

    
    QByteArray encrypt(const QByteArray& data, const QByteArray& key);
    QByteArray decrypt(const QByteArray& data, const QByteArray& key);
    QByteArray decryptLegacy(const QByteArray& data, const QByteArray& key);
    QByteArray deriveKey(const QString& service, const QString& account);

    QString m_lastError;
    bool m_available;
    bool m_lastRetrieveFailed = false;

    
    friend class TestSecureStorageProperty;
    
    friend class TestSecureStorageFallback;
};

#endif 
