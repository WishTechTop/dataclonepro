/**
 * DataClonePro - Secure Storage Implementation
 * Cross-platform secure password storage
 * Copyright (C) 2026
 */

#include "securestorage.h"
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QCryptographicHash>
#include <QRandomGenerator>
#include <QDataStream>
#include <QVector>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <memory>

#if defined(LIBRESSL_VERSION_NUMBER) || OPENSSL_VERSION_NUMBER < 0x10100000L
#define EVP_MD_CTX_new()   EVP_MD_CTX_create()
#define EVP_MD_CTX_free(c) EVP_MD_CTX_destroy(c)
#endif

#ifdef Q_OS_WIN
#include <windows.h>
#include <wincred.h>
#if defined(_MSC_VER)
#pragma comment(lib, "Advapi32.lib")
#endif
#endif

#ifdef Q_OS_MAC
#include <Security/Security.h>
#endif

#ifdef Q_OS_LINUX
#include <QProcess>
#endif

SecureStorage& SecureStorage::instance()
{
    static SecureStorage instance;
    return instance;
}

SecureStorage::SecureStorage(QObject* parent)
    : QObject(parent)
    , m_available(false)
{
    
#ifdef Q_OS_WIN
    m_available = true;
#elif defined(Q_OS_MAC)
    m_available = true;
#elif defined(Q_OS_LINUX)
    
    
    QProcess process;
    process.start("which", QStringList() << "secret-tool");
    if (!process.waitForFinished(2000)) {
        qWarning() << "SecureStorage: 'which secret-tool' timed out after 2000ms on main thread";
        
        process.kill();
        process.waitForFinished(500);
    }
    m_available = (process.exitCode() == 0);
#else
    m_available = false;
#endif
    
    if (!m_available) {
        qWarning() << "SecureStorage: Platform secure storage not available, using fallback";
    }
}

SecureStorage::~SecureStorage()
{
}

bool SecureStorage::isAvailable() const
{
    return m_available;
}

bool SecureStorage::storePassword(const QString& service, const QString& account, const QString& password)
{
    if (service.isEmpty() || account.isEmpty()) {
        m_lastError = "Service and account cannot be empty";
        emit errorOccurred(m_lastError);
        return false;
    }

    if (password.isEmpty()) {
        
        return deletePassword(service, account);
    }

#ifdef Q_OS_WIN
    if (m_available) {
        return storePasswordWindows(service, account, password);
    }
#elif defined(Q_OS_MAC)
    if (m_available) {
        return storePasswordMac(service, account, password);
    }
#elif defined(Q_OS_LINUX)
    if (m_available) {
        return storePasswordLinux(service, account, password);
    }
#endif

    return storePasswordFallback(service, account, password);
}

QString SecureStorage::retrievePassword(const QString& service, const QString& account)
{
    m_lastRetrieveFailed = false;
    if (service.isEmpty() || account.isEmpty()) {
        m_lastError = "Service and account cannot be empty";
        m_lastRetrieveFailed = true;
        emit errorOccurred(m_lastError);
        return QString();
    }

    
    m_lastError.clear();

#ifdef Q_OS_WIN
    QString result = m_available ? retrievePasswordWindows(service, account)
                                 : retrievePasswordFallback(service, account);
#elif defined(Q_OS_MAC)
    QString result = m_available ? retrievePasswordMac(service, account)
                                 : retrievePasswordFallback(service, account);
#elif defined(Q_OS_LINUX)
    QString result = m_available ? retrievePasswordLinux(service, account)
                                 : retrievePasswordFallback(service, account);
    if (m_available) {
        
        if (result.isEmpty() && m_lastError.isEmpty()) {
            result = retrievePasswordFallback(service, account);
            if (!result.isEmpty()) {
                
                if (storePasswordLinux(service, account, result)) {
                    deletePasswordFallback(service, account);
                } else {
                    qWarning() << "SecureStorage: Failed to migrate fallback password to Linux Secret Service; fallback preserved";
                }
            }
        }
    }
#else
    QString result = retrievePasswordFallback(service, account);
#endif

    
    if (result.isEmpty() && !m_lastError.isEmpty()) {
        m_lastRetrieveFailed = true;
    }
    return result;
}

bool SecureStorage::deletePassword(const QString& service, const QString& account)
{
    if (service.isEmpty() || account.isEmpty()) {
        m_lastError = "Service and account cannot be empty";
        emit errorOccurred(m_lastError);
        return false;
    }

#ifdef Q_OS_WIN
    if (m_available) {
        return deletePasswordWindows(service, account);
    }
#elif defined(Q_OS_MAC)
    if (m_available) {
        return deletePasswordMac(service, account);
    }
#elif defined(Q_OS_LINUX)
    if (m_available) {
        return deletePasswordLinux(service, account);
    }
#endif

    return deletePasswordFallback(service, account);
}




#ifdef Q_OS_WIN

static QString windowsCredentialComponentHash(const QString& value)
{
    return QString::fromLatin1(QCryptographicHash::hash(value.toUtf8(), QCryptographicHash::Sha256).toHex());
}

static QString windowsCredentialTargetName(const QString& service, const QString& account)
{
    
    return QStringLiteral("DataClonePro:v2:%1:%2")
        .arg(windowsCredentialComponentHash(service), windowsCredentialComponentHash(account));
}

static QString windowsLegacyCredentialTargetName(const QString& service, const QString& account)
{
    return QString("%1:%2").arg(service, account);
}

bool SecureStorage::storePasswordWindows(const QString& service, const QString& account, const QString& password)
{
    const QString targetName = windowsCredentialTargetName(service, account);

    
    std::wstring targetNameW = targetName.toStdWString();
    std::wstring accountW = account.toStdWString();
    std::wstring passwordW = password.toStdWString();
    
    if (passwordW.size() > 1280) {
        m_lastError = tr("Password exceeds the Windows Credential Manager limit of 1280 characters.");
        emit errorOccurred(m_lastError);
        return false;
    }

    CREDENTIALW cred = {0};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = const_cast<LPWSTR>(targetNameW.c_str());
    cred.UserName = const_cast<LPWSTR>(accountW.c_str());
    cred.CredentialBlobSize = static_cast<DWORD>(passwordW.size() * sizeof(wchar_t));
    cred.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<wchar_t*>(passwordW.c_str()));
    
    
    cred.Persist = CRED_PERSIST_ENTERPRISE;
    cred.Comment = const_cast<LPWSTR>(L"DataClonePro Secure Storage");

    if (CredWriteW(&cred, 0)) {
        qDebug() << "SecureStorage: Password stored successfully in Windows Credential Manager";
        return true;
    } else {
        DWORD error = GetLastError();
        m_lastError = QString("Failed to store password: %1").arg(error);
        emit errorOccurred(m_lastError);
        return false;
    }
}

QString SecureStorage::retrievePasswordWindows(const QString& service, const QString& account)
{
    auto readCredential = [](const QString& targetName, DWORD& error) -> QString {
        const std::wstring targetNameW = targetName.toStdWString();
        PCREDENTIALW cred = nullptr;
        if (CredReadW(targetNameW.c_str(), CRED_TYPE_GENERIC, 0, &cred)) {
            const QString password = QString::fromWCharArray(
                reinterpret_cast<const wchar_t*>(cred->CredentialBlob),
                cred->CredentialBlobSize / sizeof(wchar_t));
            CredFree(cred);
            error = ERROR_SUCCESS;
            return password;
        }
        error = GetLastError();
        return QString();
    };

    DWORD error = ERROR_SUCCESS;
    QString password = readCredential(windowsCredentialTargetName(service, account), error);
    if (error == ERROR_SUCCESS) return password;
    if (error != ERROR_NOT_FOUND) {
        m_lastError = QString("Failed to retrieve password: %1").arg(error);
        emit errorOccurred(m_lastError);
        return QString();
    }

    
    password = readCredential(windowsLegacyCredentialTargetName(service, account), error);
    if (error == ERROR_SUCCESS || error == ERROR_NOT_FOUND) return password;

    m_lastError = QString("Failed to retrieve password: %1").arg(error);
    emit errorOccurred(m_lastError);
    return QString();
}

bool SecureStorage::deletePasswordWindows(const QString& service, const QString& account)
{
    const QStringList targetNames = {
        windowsCredentialTargetName(service, account),
        windowsLegacyCredentialTargetName(service, account)
    };
    bool success = true;
    bool deleted = false;
    DWORD lastError = ERROR_SUCCESS;

    for (const QString& targetName : targetNames) {
        const std::wstring targetNameW = targetName.toStdWString();
        if (CredDeleteW(targetNameW.c_str(), CRED_TYPE_GENERIC, 0)) {
            deleted = true;
            continue;
        }

        const DWORD error = GetLastError();
        if (error != ERROR_NOT_FOUND) {
            success = false;
            lastError = error;
        }
    }

    if (deleted) {
        qDebug() << "SecureStorage: Password deleted from Windows Credential Manager";
    }
    if (!success) {
        m_lastError = QString("Failed to delete password: %1").arg(lastError);
        emit errorOccurred(m_lastError);
    }
    return success;
}

#endif 




#ifdef Q_OS_MAC

static CFDictionaryRef createSecItemQuery(const QByteArray& serviceUtf8, const QByteArray& accountUtf8, bool returnData = false)
{
    CFStringRef cfService = CFStringCreateWithCString(kCFAllocatorDefault, serviceUtf8.constData(), kCFStringEncodingUTF8);
    CFStringRef cfAccount = CFStringCreateWithCString(kCFAllocatorDefault, accountUtf8.constData(), kCFStringEncodingUTF8);

    int count = 3 + (returnData ? 2 : 0);
    QVector<CFStringRef> keys(count);
    QVector<CFTypeRef> values(count);
    int i = 0;

    keys[i] = kSecClass;           values[i] = kSecClassGenericPassword; i++;
    keys[i] = kSecAttrService;     values[i] = cfService; i++;
    keys[i] = kSecAttrAccount;     values[i] = cfAccount; i++;

    if (returnData) {
        keys[i] = kSecReturnData;  values[i] = kCFBooleanTrue; i++;
        keys[i] = kSecMatchLimit;  values[i] = kSecMatchLimitOne; i++;
    }

    CFDictionaryRef dict = CFDictionaryCreate(kCFAllocatorDefault,
        (const void**)keys.constData(), (const void**)values.constData(), count,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);

    CFRelease(cfService);
    CFRelease(cfAccount);

    return dict;
}

bool SecureStorage::storePasswordMac(const QString& service, const QString& account, const QString& password)
{
    QByteArray serviceUtf8 = service.toUtf8();
    QByteArray accountUtf8 = account.toUtf8();
    QByteArray passwordUtf8 = password.toUtf8();

    CFStringRef cfService = CFStringCreateWithCString(kCFAllocatorDefault, serviceUtf8.constData(), kCFStringEncodingUTF8);
    CFStringRef cfAccount = CFStringCreateWithCString(kCFAllocatorDefault, accountUtf8.constData(), kCFStringEncodingUTF8);
    CFDataRef cfPassword = CFDataCreate(kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(passwordUtf8.constData()), passwordUtf8.size());

    CFStringRef addKeys[] = { kSecClass, kSecAttrService, kSecAttrAccount, kSecValueData };
    CFTypeRef addValues[] = { kSecClassGenericPassword, cfService, cfAccount, cfPassword };
    CFDictionaryRef addDict = CFDictionaryCreate(kCFAllocatorDefault,
        (const void**)addKeys, (const void**)addValues, 4,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);

    CFStringRef updateKeys[] = { kSecValueData };
    CFTypeRef updateValues[] = { cfPassword };
    CFDictionaryRef updateDict = CFDictionaryCreate(kCFAllocatorDefault,
        (const void**)updateKeys, (const void**)updateValues, 1,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);

    CFRelease(cfService);
    CFRelease(cfAccount);
    CFRelease(cfPassword);

    
    CFDictionaryRef query = createSecItemQuery(serviceUtf8, accountUtf8);
    OSStatus status = SecItemUpdate(query, updateDict);
    CFRelease(query);
    CFRelease(updateDict);

    if (status == errSecItemNotFound) {
        status = SecItemAdd(addDict, nullptr);
    }
    CFRelease(addDict);

    if (status == errSecSuccess) {
        qDebug() << "SecureStorage: Password stored successfully in macOS Keychain (SecItem)";
        return true;
    } else {
        m_lastError = QString("Failed to store password: %1").arg(status);
        emit errorOccurred(m_lastError);
        return false;
    }
}

QString SecureStorage::retrievePasswordMac(const QString& service, const QString& account)
{
    QByteArray serviceUtf8 = service.toUtf8();
    QByteArray accountUtf8 = account.toUtf8();

    CFDictionaryRef query = createSecItemQuery(serviceUtf8, accountUtf8, true);

    CFDataRef resultData = nullptr;
    OSStatus status = SecItemCopyMatching(query, (CFTypeRef*)&resultData);
    CFRelease(query);

    if (status == errSecSuccess && resultData) {
        QString password = QString::fromUtf8(
            reinterpret_cast<const char*>(CFDataGetBytePtr(resultData)),
            CFDataGetLength(resultData));
        CFRelease(resultData);
        return password;
    } else if (status != errSecItemNotFound) {
        m_lastError = QString("Failed to retrieve password: %1").arg(status);
        emit errorOccurred(m_lastError);
    }

    return QString();
}

bool SecureStorage::deletePasswordMac(const QString& service, const QString& account)
{
    QByteArray serviceUtf8 = service.toUtf8();
    QByteArray accountUtf8 = account.toUtf8();

    CFDictionaryRef query = createSecItemQuery(serviceUtf8, accountUtf8);
    OSStatus status = SecItemDelete(query);
    CFRelease(query);

    if (status == errSecSuccess) {
        qDebug() << "SecureStorage: Password deleted from macOS Keychain (SecItem)";
        return true;
    } else if (status == errSecItemNotFound) {
        return true;
    }

    m_lastError = QString("Failed to delete password: %1").arg(status);
    emit errorOccurred(m_lastError);
    return false;
}

#endif 




#ifdef Q_OS_LINUX

bool SecureStorage::storePasswordLinux(const QString& service, const QString& account, const QString& password)
{
    QProcess process;
    process.start("secret-tool", QStringList() 
        << "store" 
        << "--label" << QString("DataClonePro: %1").arg(service)
        << "service" << service
        << "account" << account);
    
    process.write(password.toUtf8());
    process.closeWriteChannel();
    
    if (!process.waitForFinished(2000)) {
        qWarning() << "SecureStorage: storePassword timed out after 2000ms on main thread";
        
        process.kill();
        process.waitForFinished(500);
    }
    
    if (process.exitCode() == 0) {
        qDebug() << "SecureStorage: Password stored successfully in Linux Secret Service";
        return true;
    } else {
        m_lastError = QString("Failed to store password: %1").arg(QString(process.readAllStandardError()));
        emit errorOccurred(m_lastError);
        return false;
    }
}

QString SecureStorage::retrievePasswordLinux(const QString& service, const QString& account)
{
    QProcess process;
    process.start("secret-tool", QStringList()
        << "lookup"
        << "service" << service
        << "account" << account);

    
    if (!process.waitForFinished(2000)) {
        qWarning() << "SecureStorage: retrievePassword timed out after 2000ms on main thread";
        
        process.kill();
        process.waitForFinished(500);
    }
    
    if (process.exitCode() == 0) {
        QByteArray output = process.readAllStandardOutput();
        
        if (output.endsWith('\n')) {
            output.chop(1);
        }
        return QString::fromUtf8(output);
    } else {
        QString error = QString(process.readAllStandardError());
        if (!error.contains("not found")) {
            m_lastError = QString("Failed to retrieve password: %1").arg(error);
            emit errorOccurred(m_lastError);
        }
        return QString();
    }
}

bool SecureStorage::deletePasswordLinux(const QString& service, const QString& account)
{
    QProcess process;
    process.start("secret-tool", QStringList()
        << "clear"
        << "service" << service
        << "account" << account);

    
    if (!process.waitForFinished(2000)) {
        qWarning() << "SecureStorage: deletePassword timed out after 2000ms on main thread";
        
        process.kill();
        process.waitForFinished(500);
    }
    
    if (process.exitCode() == 0) {
        qDebug() << "SecureStorage: Password deleted from Linux Secret Service";
        return true;
    } else {
        QString error = QString(process.readAllStandardError());
        if (error.contains("not found")) {
            return true; 
        }
        m_lastError = QString("Failed to delete password: %1").arg(error);
        emit errorOccurred(m_lastError);
        return false;
    }
}

#endif 







static QString fallbackStorageDir()
{
    QString appDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(appDir);

    
    QString machineId = QSysInfo::machineUniqueId();
    if (machineId.isEmpty()) {
        machineId = QSysInfo::machineHostName();
    }
    QString seed = machineId + QStringLiteral(":dmt_secure_fb_v2");
    QString dirHash = QString(
        QCryptographicHash::hash(seed.toUtf8(), QCryptographicHash::Sha256).toHex()).left(24);

    QString dirPath = appDir + QStringLiteral("/.secd_") + dirHash;
    QDir().mkpath(dirPath);
    return dirPath;
}


static QString fallbackFilePath(const QString& service, const QString& account)
{
    QString serviceHash = QString(
        QCryptographicHash::hash(service.toUtf8(), QCryptographicHash::Sha256).toHex()).left(16);
    QString accountHash = QString(
        QCryptographicHash::hash(account.toUtf8(), QCryptographicHash::Sha256).toHex()).left(16);
    return fallbackStorageDir() + QStringLiteral("/s_") + serviceHash
           + QStringLiteral("_a_") + accountHash + QStringLiteral(".dat");
}


static QString fallbackFilePathLegacy(const QString& service, const QString& account)
{
    QString storageDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QString("%1/.secure_%2_%3.dat")
        .arg(storageDir)
        .arg(QString(QCryptographicHash::hash(service.toUtf8(), QCryptographicHash::Sha256).toHex()).left(16))
        .arg(QString(QCryptographicHash::hash(account.toUtf8(), QCryptographicHash::Sha256).toHex()).left(16));
}


static bool writePasswordFileAtomically(const QString& filePath, const QByteArray& encrypted)
{
    QSaveFile file(filePath);
    if (!file.open(QIODevice::WriteOnly)) {
        qWarning() << "SecureStorage: Failed to open password file for atomic write:"
                   << file.errorString();
        return false;
    }

    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    QDataStream stream(&file);
    stream << encrypted;
    if (stream.status() != QDataStream::Ok || file.error() != QFile::NoError) {
        qWarning() << "SecureStorage: Failed to write password data:"
                   << "stream status=" << stream.status()
                   << "file error=" << file.errorString();
        file.cancelWriting();
        return false;
    }

    if (!file.commit()) {
        qWarning() << "SecureStorage: Failed to commit password data:" << file.errorString();
        return false;
    }
    return true;
}

bool SecureStorage::storePasswordFallback(const QString& service, const QString& account, const QString& password)
{
    
    QByteArray key = deriveKey(service, account);
    if (key.isEmpty()) {
        m_lastError = "Failed to derive encryption key";
        emit errorOccurred(m_lastError);
        return false;
    }
    QByteArray encrypted = encrypt(password.toUtf8(), key);
    if (encrypted.isEmpty()) {
        m_lastError = "Failed to encrypt password data";
        emit errorOccurred(m_lastError);
        return false;
    }

    QString filePath = fallbackFilePath(service, account);
    if (!writePasswordFileAtomically(filePath, encrypted)) {
        m_lastError = "Failed to write password file";
        emit errorOccurred(m_lastError);
        return false;
    }

    
    QString legacyPath = fallbackFilePathLegacy(service, account);
    if (QFile::exists(legacyPath) && !QFile::remove(legacyPath)) {
        qWarning() << "SecureStorage: Failed to remove legacy password file after commit:" << legacyPath;
    }

    qDebug() << "SecureStorage: Password stored in fallback encrypted file";
    return true;
}

QString SecureStorage::retrievePasswordFallback(const QString& service, const QString& account)
{
    
    QString filePath = fallbackFilePath(service, account);
    bool isLegacy = false;

    if (!QFileInfo(filePath).isFile()) {
        filePath = fallbackFilePathLegacy(service, account);
        isLegacy = true;
        if (!QFileInfo(filePath).isFile()) {
            return QString();
        }
    }

    QFile file(filePath);
    if (file.open(QIODevice::ReadOnly)) {
        QDataStream stream(&file);
        QByteArray encrypted;
        stream >> encrypted;
        if (stream.status() != QDataStream::Ok) {
            qWarning() << "SecureStorage: Failed to read password data: stream status=" << stream.status();
            m_lastError = "Failed to read password data";
            file.close();
            return QString();
        }
        file.close();

        QByteArray key = deriveKey(service, account);
        
        
        if (key.isEmpty()) {
            qWarning() << "SecureStorage: Key derivation failed, cannot decrypt";
            if (m_lastError.isEmpty()) {
                m_lastError = "Key derivation failed";
            }
            return QString();
        }
        QByteArray decrypted = decrypt(encrypted, key);

        
        if (isLegacy && !decrypted.isEmpty()) {
            QByteArray reEncrypted = encrypt(decrypted, key);
            if (!reEncrypted.isEmpty()
                    && writePasswordFileAtomically(fallbackFilePath(service, account), reEncrypted)) {
                
                if (!QFile::remove(filePath)) {
                    qWarning() << "SecureStorage: Failed to remove legacy password file after migration:" << filePath;
                } else {
                    qDebug() << "SecureStorage: Migrated fallback data to machine-specific directory";
                }
            } else {
                qWarning() << "SecureStorage: Failed to migrate password data atomically; legacy file preserved";
            }
        }

        return QString::fromUtf8(decrypted);
    }

    m_lastError = "Failed to read password file";
    emit errorOccurred(m_lastError);
    return QString();
}

bool SecureStorage::deletePasswordFallback(const QString& service, const QString& account)
{
    
    QString newPath = fallbackFilePath(service, account);
    QString legacyPath = fallbackFilePathLegacy(service, account);

    m_lastError.clear();
    bool success = true;
    const QStringList paths = { newPath, legacyPath };
    for (const QString& path : paths) {
        if (QFile::exists(path) && !QFile::remove(path)) {
            success = false;
            m_lastError = QString("Failed to delete password file: %1").arg(path);
            qWarning() << "SecureStorage:" << m_lastError;
        }
    }

    
    if (!success) {
        emit errorOccurred(m_lastError);
    }
    return success;
}





QByteArray SecureStorage::deriveKey(const QString& service, const QString& account)
{
    
    
    QString saltStorageDir = fallbackStorageDir();
    QString serviceHash = QString(
        QCryptographicHash::hash(service.toUtf8(), QCryptographicHash::Sha256).toHex()).left(16);
    QString accountHash = QString(
        QCryptographicHash::hash(account.toUtf8(), QCryptographicHash::Sha256).toHex()).left(16);
    QString saltFilePath = saltStorageDir + QStringLiteral("/salt_")
                           + serviceHash + QStringLiteral("_") + accountHash + QStringLiteral(".bin");

    
    QString legacySaltPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/.secure_salt_") + serviceHash + QStringLiteral("_") + accountHash + QStringLiteral(".bin");
    if (!QFile::exists(saltFilePath) && QFile::exists(legacySaltPath)) {
        
        if (!QFile::copy(legacySaltPath, saltFilePath)) {
            qWarning() << "SecureStorage: Failed to migrate salt file from" << legacySaltPath << "to" << saltFilePath;
        }
    }
    
    
    QByteArray salt;
    const QFileInfo saltFileInfo(saltFilePath);
    const qint64 saltFileSize = saltFileInfo.exists() ? saltFileInfo.size() : 0;
    QFile saltFile(saltFilePath);
    if (saltFileSize > 0 && saltFile.open(QIODevice::ReadOnly)) {
        salt = saltFile.readAll();
        saltFile.close();
    }
    
    if (salt.size() != 32) {
        
        
        
        
        if (saltFileSize > 0) {
            m_lastError = "Failed to read salt file: " + saltFile.errorString();
            qWarning() << "SecureStorage:" << m_lastError << saltFilePath;
            return QByteArray();
        }

        
        salt.resize(32);
        if (RAND_bytes(reinterpret_cast<unsigned char*>(salt.data()), 32) != 1) {
            m_lastError = "Failed to generate random salt";
            qWarning() << "SecureStorage:" << m_lastError;
            return QByteArray();
        }
        
        
        if (!saltFile.open(QIODevice::WriteOnly)) {
            m_lastError = "Failed to create salt file: " + saltFile.errorString();
            qWarning() << "SecureStorage:" << m_lastError << saltFilePath;
            return QByteArray();
        }
        {
            qint64 written = saltFile.write(salt);
            if (written != salt.size()) {
                m_lastError = "Failed to write salt file completely";
                qWarning() << "SecureStorage:" << m_lastError
                           << "expected" << salt.size() << "bytes, wrote" << written
                           << saltFile.errorString();
                saltFile.close();
                saltFile.remove();
                return QByteArray();
            }
            saltFile.close();
            saltFile.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
        }
    }
    
    
    QString machineId = QSysInfo::machineUniqueId();
    if (machineId.isEmpty()) {
        machineId = QSysInfo::machineHostName();
    }
    QString password = QString("%1:%2:%3").arg(service, account, machineId);
    
    
    QByteArray passwordUtf8 = password.toUtf8();
    QByteArray derivedKey(32, 0);
    int ret = PKCS5_PBKDF2_HMAC(
        passwordUtf8.constData(), passwordUtf8.size(),
        reinterpret_cast<const unsigned char*>(salt.constData()), salt.size(),
        600000,
        EVP_sha256(),
        32,
        reinterpret_cast<unsigned char*>(derivedKey.data())
    );
    
    if (ret != 1) {
        m_lastError = "PBKDF2 key derivation failed";
        qWarning() << "SecureStorage:" << m_lastError;
        return QByteArray();
    }
    
    return derivedKey;
}

QByteArray SecureStorage::encrypt(const QByteArray& data, const QByteArray& key)
{
    
    
    
    const int IV_SIZE = 12;   
    const int TAG_SIZE = 16;  
    
    
    QByteArray iv(IV_SIZE, 0);
    if (RAND_bytes(reinterpret_cast<unsigned char*>(iv.data()), IV_SIZE) != 1) {
        m_lastError = "Failed to generate random IV";
        qWarning() << "SecureStorage:" << m_lastError;
        return QByteArray();
    }
    
    
    auto ctxDeleter = [](EVP_CIPHER_CTX* c) { EVP_CIPHER_CTX_free(c); };
    std::unique_ptr<EVP_CIPHER_CTX, decltype(ctxDeleter)> ctx(EVP_CIPHER_CTX_new(), ctxDeleter);
    if (!ctx) {
        m_lastError = "Failed to create cipher context";
        qWarning() << "SecureStorage:" << m_lastError;
        return QByteArray();
    }
    
    if (EVP_EncryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1) {
        m_lastError = "EVP_EncryptInit_ex failed (cipher setup)";
        qWarning() << "SecureStorage:" << m_lastError;
        return QByteArray();
    }
    
    
    if (EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_IVLEN, IV_SIZE, nullptr) != 1) {
        m_lastError = "EVP_CIPHER_CTX_ctrl failed (set IV length)";
        qWarning() << "SecureStorage:" << m_lastError;
        return QByteArray();
    }
    
    
    if (EVP_EncryptInit_ex(ctx.get(), nullptr, nullptr,
                           reinterpret_cast<const unsigned char*>(key.constData()),
                           reinterpret_cast<const unsigned char*>(iv.constData())) != 1) {
        m_lastError = "EVP_EncryptInit_ex failed (key/IV setup)";
        qWarning() << "SecureStorage:" << m_lastError;
        return QByteArray();
    }
    
    
    QByteArray ciphertext(data.size() + 16, 0); 
    int outLen = 0;
    int totalLen = 0;
    
    if (EVP_EncryptUpdate(ctx.get(),
                          reinterpret_cast<unsigned char*>(ciphertext.data()), &outLen,
                          reinterpret_cast<const unsigned char*>(data.constData()), data.size()) != 1) {
        m_lastError = "EVP_EncryptUpdate failed";
        qWarning() << "SecureStorage:" << m_lastError;
        return QByteArray();
    }
    totalLen = outLen;
    
    if (EVP_EncryptFinal_ex(ctx.get(),
                            reinterpret_cast<unsigned char*>(ciphertext.data()) + totalLen, &outLen) != 1) {
        m_lastError = "EVP_EncryptFinal_ex failed";
        qWarning() << "SecureStorage:" << m_lastError;
        return QByteArray();
    }
    totalLen += outLen;
    ciphertext.truncate(totalLen);
    
    
    QByteArray tag(TAG_SIZE, 0);
    if (EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_GET_TAG, TAG_SIZE,
                            reinterpret_cast<void*>(tag.data())) != 1) {
        m_lastError = "EVP_CIPHER_CTX_ctrl failed (get GCM tag)";
        qWarning() << "SecureStorage:" << m_lastError;
        return QByteArray();
    }
    
    
    QByteArray result;
    result.reserve(IV_SIZE + TAG_SIZE + ciphertext.size());
    result.append(iv);
    result.append(tag);
    result.append(ciphertext);
    
    return result;
}

QByteArray SecureStorage::decrypt(const QByteArray& data, const QByteArray& key)
{
    
    
    
    const int IV_SIZE = 12;
    const int TAG_SIZE = 16;
    const int HEADER_SIZE = IV_SIZE + TAG_SIZE;
    
    if (data.size() < HEADER_SIZE) {
        
        const QByteArray legacy = decryptLegacy(data, key);
        
        
        if (legacy.isEmpty() && !data.isEmpty()) {
            m_lastError = "Stored secret is corrupted and cannot be decrypted";
            qWarning() << "SecureStorage:" << m_lastError;
        }
        return legacy;
    }
    
    QByteArray iv = data.mid(0, IV_SIZE);
    QByteArray tag = data.mid(IV_SIZE, TAG_SIZE);
    QByteArray ciphertext = data.mid(HEADER_SIZE);
    
    
    auto ctxDeleter = [](EVP_CIPHER_CTX* c) { EVP_CIPHER_CTX_free(c); };
    std::unique_ptr<EVP_CIPHER_CTX, decltype(ctxDeleter)> ctx(EVP_CIPHER_CTX_new(), ctxDeleter);
    if (!ctx) {
        m_lastError = "Failed to create cipher context for decryption";
        qWarning() << "SecureStorage:" << m_lastError;
        return QByteArray();
    }
    
    if (EVP_DecryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1) {
        m_lastError = "EVP_DecryptInit_ex failed (cipher setup)";
        qWarning() << "SecureStorage:" << m_lastError;
        return decryptLegacy(data, key);
    }
    
    
    if (EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_IVLEN, IV_SIZE, nullptr) != 1) {
        m_lastError = "EVP_CIPHER_CTX_ctrl failed (set IV length for decryption)";
        qWarning() << "SecureStorage:" << m_lastError;
        return QByteArray();
    }
    
    
    if (EVP_DecryptInit_ex(ctx.get(), nullptr, nullptr,
                           reinterpret_cast<const unsigned char*>(key.constData()),
                           reinterpret_cast<const unsigned char*>(iv.constData())) != 1) {
        m_lastError = "EVP_DecryptInit_ex failed (key/IV setup)";
        qWarning() << "SecureStorage:" << m_lastError;
        return QByteArray();
    }
    
    
    QByteArray plaintext(ciphertext.size(), 0);
    int outLen = 0;
    int totalLen = 0;
    
    if (EVP_DecryptUpdate(ctx.get(),
                          reinterpret_cast<unsigned char*>(plaintext.data()), &outLen,
                          reinterpret_cast<const unsigned char*>(ciphertext.constData()), ciphertext.size()) != 1) {
        m_lastError = "EVP_DecryptUpdate failed";
        qWarning() << "SecureStorage:" << m_lastError;
        return QByteArray();
    }
    totalLen = outLen;
    
    
    if (EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_TAG, TAG_SIZE,
                            const_cast<char*>(tag.constData())) != 1) {
        m_lastError = "EVP_CIPHER_CTX_ctrl failed (set GCM tag for verification)";
        qWarning() << "SecureStorage:" << m_lastError;
        return QByteArray();
    }
    
    
    int ret = EVP_DecryptFinal_ex(ctx.get(),
                                   reinterpret_cast<unsigned char*>(plaintext.data()) + totalLen, &outLen);
    totalLen += outLen;
    
    if (ret <= 0) {
        
        m_lastError = "EVP_DecryptFinal_ex failed (GCM authentication failed)";
        qWarning() << "SecureStorage: AES-GCM authentication failed, trying legacy format";
        QByteArray legacyResult = decryptLegacy(data, key);
        
        
        if (!legacyResult.isEmpty()) {
            qDebug() << "SecureStorage: Legacy data decrypted, will be re-encrypted on next store";
        }
        return legacyResult;
    }
    
    plaintext.truncate(totalLen);
    return plaintext;
}


QByteArray SecureStorage::decryptLegacy(const QByteArray& data, const QByteArray& key)
{
    
    const int headerSize = 4 + 16 + 4;
    
    if (data.size() < headerSize || key.isEmpty()) {
        return QByteArray();
    }

    QDataStream in(data);
    in.setByteOrder(QDataStream::BigEndian);
    qint32 originalSize = 0;
    in >> originalSize;

    if (originalSize < 0 || originalSize > data.size() - headerSize) {
        return QByteArray();
    }

    QByteArray iv = data.mid(4, 16);
    QByteArray checksum = data.mid(20, 4);
    QByteArray encrypted = data.mid(headerSize);

    
    QByteArray decrypted;
    decrypted.resize(encrypted.size());
    QByteArray prevBlock = iv;
    for (int i = 0; i < encrypted.size(); ++i) {
        decrypted[i] = encrypted[i] ^ prevBlock[i % prevBlock.size()] ^ key[i % key.size()];
        prevBlock[i % prevBlock.size()] = encrypted[i];
    }

    decrypted.truncate(originalSize);

    QByteArray computedChecksum = QCryptographicHash::hash(decrypted, QCryptographicHash::Sha256).left(4);
    if (computedChecksum != checksum) {
        qWarning() << "SecureStorage: Legacy checksum mismatch, password may be corrupted";
        return QByteArray();
    }

    return decrypted;
}
