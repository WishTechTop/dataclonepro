/*
 * DataClonePro - Checksum Validator Implementation
 * Copyright (C) 2026
 */

#include "checksumvalidator.h"
#include <QFile>
#include <QFileInfo>
#include <QCryptographicHash>
#include <openssl/evp.h>

#if defined(LIBRESSL_VERSION_NUMBER) || OPENSSL_VERSION_NUMBER < 0x10100000L
#define EVP_MD_CTX_new()   EVP_MD_CTX_create()
#define EVP_MD_CTX_free(c) EVP_MD_CTX_destroy(c)
#endif
#include "xxhash.h"
#include "blake3.h"
#include "utils/bufferutils.h"


using BufferUtils::getOptimalBufferSize;

ChecksumValidator::ChecksumValidator(ChecksumAlgorithm algorithm, QObject *parent)
    : QObject(parent)
    , m_algorithm(algorithm)
{
}

ChecksumValidator::~ChecksumValidator() = default;

void ChecksumValidator::setAlgorithm(ChecksumAlgorithm algorithm)
{
    m_algorithm = algorithm;
}

ChecksumAlgorithm ChecksumValidator::algorithm() const
{
    return m_algorithm;
}

QString ChecksumValidator::calculateChecksum(const QString& filePath)
{
    switch (m_algorithm) {
        case ChecksumAlgorithm::MD5:
            return calculateMD5(filePath);
        case ChecksumAlgorithm::XXH64:
            return calculateXXH64(filePath);
        case ChecksumAlgorithm::XXH3:
            return calculateXXH3(filePath);
        case ChecksumAlgorithm::XXH128:
            return calculateXXH128(filePath);
        case ChecksumAlgorithm::BLAKE3:
            return calculateBLAKE3(filePath);
        case ChecksumAlgorithm::SHA256:
            return calculateSHA256(filePath);
        case ChecksumAlgorithm::FileSize: {
            
            
            const qint64 size = getFileSize(filePath);
            if (size < 0) {
                return QString();
            }
            return QString::number(size);
        }
        default:
            qWarning() << "ChecksumValidator: Unsupported algorithm:" << static_cast<int>(m_algorithm);
            return QString();
    }
}

bool ChecksumValidator::verifyFile(const QString& srcPath, const QString& destPath)
{
    QString srcChecksum = calculateChecksum(srcPath);
    QString destChecksum = calculateChecksum(destPath);
    return srcChecksum == destChecksum && !srcChecksum.isEmpty();
}

bool ChecksumValidator::areFilesIdentical(const QString& file1, const QString& file2)
{
    
    qint64 size1 = getFileSize(file1);
    qint64 size2 = getFileSize(file2);
    
    if (size1 != size2 || size1 < 0) {
        return false;
    }
    
    
    QFile f1(file1);
    QFile f2(file2);
    
    if (!f1.open(QIODevice::ReadOnly) || !f2.open(QIODevice::ReadOnly)) {
        return false;
    }
    
    qint64 bufferSize = getOptimalBufferSize(size1);
    QByteArray buf1(bufferSize, 0);
    QByteArray buf2(bufferSize, 0);
    
    while (!f1.atEnd()) {
        qint64 read1 = f1.read(buf1.data(), bufferSize);
        qint64 read2 = f2.read(buf2.data(), bufferSize);
        
        
        if (read1 < 0 || read2 < 0) {
            return false;
        }
        
        if (read1 != read2) {
            return false;
        }
        
        if (memcmp(buf1.constData(), buf2.constData(), static_cast<size_t>(read1)) != 0) {
            return false;
        }
    }
    
    return true;
}

qint64 ChecksumValidator::getFileSize(const QString& filePath)
{
    QFileInfo fileInfo(filePath);
    if (!fileInfo.exists()) {
        return -1;
    }
    return fileInfo.size();
}

QDateTime ChecksumValidator::getFileDate(const QString& filePath)
{
    QFileInfo fileInfo(filePath);
    if (!fileInfo.exists()) {
        return QDateTime();
    }
    return fileInfo.lastModified();
}

bool ChecksumValidator::compareBySizeOnly(const QString& file1, const QString& file2)
{
    qint64 size1 = getFileSize(file1);
    qint64 size2 = getFileSize(file2);
    if (size1 < 0 || size2 < 0) return false;
    return size1 == size2;
}

bool ChecksumValidator::compareByDateOnly(const QString& file1, const QString& file2)
{
    
    const QDateTime d1 = getFileDate(file1);
    const QDateTime d2 = getFileDate(file2);
    if (!d1.isValid() || !d2.isValid()) {
        return false;
    }
    return d1 == d2;
}

QString ChecksumValidator::calculateMD5(const QString& filePath)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return QString();
    }
    
    qint64 totalSize = file.size();
    qint64 bytesRead = 0;
    
    
    qint64 bufferSize = getOptimalBufferSize(totalSize);
    
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx) {
        return QString();
    }
    if (!EVP_DigestInit_ex(ctx, EVP_md5(), nullptr)) {
        EVP_MD_CTX_free(ctx);
        return QString();
    }

    QByteArray buffer;
    buffer.resize(bufferSize);

    bool readError = false;
    while (!file.atEnd()) {
        qint64 readSize = file.read(buffer.data(), bufferSize);
        if (readSize < 0) {
            readError = true;
            break;
        }
        if (readSize == 0) {
            break;
        }
        if (readSize > 0) {
            if (EVP_DigestUpdate(ctx, buffer.constData(), readSize) != 1) {
                readError = true;  
                break;
            }
            bytesRead += readSize;
            emit progressUpdated(bytesRead, totalSize);
            
            if (cancelRequested()) {
                readError = true;
                break;
            }
        }
    }

    if (readError) {
        EVP_MD_CTX_free(ctx);
        return QString();
    }

    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int digestLen = 0;
    if (EVP_DigestFinal_ex(ctx, digest, &digestLen) != 1) {
        EVP_MD_CTX_free(ctx);
        return QString();
    }
    EVP_MD_CTX_free(ctx);

    QString result;
    result.reserve(digestLen * 2);
    for (unsigned int i = 0; i < digestLen; ++i) {
        result.append(QString("%1").arg(digest[i], 2, 16, QChar('0')));
    }

    return result;
}

QString ChecksumValidator::calculateXXH64(const QString& filePath)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return QString();
    }
    
    qint64 totalSize = file.size();
    qint64 bytesRead = 0;
    
    
    qint64 bufferSize = getOptimalBufferSize(totalSize);
    
    XXH64_state_t* state = XXH64_createState();
    if (!state) {
        return QString();
    }
    if (XXH64_reset(state, 0) != XXH_OK) {
        XXH64_freeState(state);
        return QString();
    }
    
    QByteArray buffer;
    buffer.resize(bufferSize);
    
    bool readError = false;
    while (!file.atEnd()) {
        qint64 readSize = file.read(buffer.data(), bufferSize);
        if (readSize < 0) {
            readError = true;
            break;
        }
        if (readSize == 0) {
            break;
        }
        if (readSize > 0) {
            if (XXH64_update(state, buffer.constData(), readSize) == XXH_ERROR) {
                readError = true;  
                break;
            }
            bytesRead += readSize;
            emit progressUpdated(bytesRead, totalSize);
            
            if (cancelRequested()) {
                readError = true;
                break;
            }
        }
    }
    
    if (readError) {
        XXH64_freeState(state);
        return QString();
    }
    
    XXH64_hash_t hash = XXH64_digest(state);
    XXH64_freeState(state);
    
    return QString("%1").arg(hash, 16, 16, QChar('0'));
}

QString ChecksumValidator::calculateXXH3(const QString& filePath)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return QString();
    }

    qint64 totalSize = file.size();
    qint64 bytesRead = 0;

    
    qint64 bufferSize = getOptimalBufferSize(totalSize);

    XXH3_state_t* state = XXH3_createState();
    if (!state) {
        return QString();
    }
    if (XXH3_64bits_reset(state) != XXH_OK) {
        XXH3_freeState(state);
        return QString();
    }

    QByteArray buffer;
    buffer.resize(bufferSize);

    bool readError = false;
    while (!file.atEnd()) {
        qint64 readSize = file.read(buffer.data(), bufferSize);
        if (readSize < 0) {
            readError = true;
            break;
        }
        if (readSize == 0) {
            break;
        }
        if (readSize > 0) {
            if (XXH3_64bits_update(state, buffer.constData(), readSize) == XXH_ERROR) {
                readError = true;  
                break;
            }
            bytesRead += readSize;
            emit progressUpdated(bytesRead, totalSize);
            
            if (cancelRequested()) {
                readError = true;
                break;
            }
        }
    }

    if (readError) {
        XXH3_freeState(state);
        return QString();
    }

    XXH64_hash_t hash = XXH3_64bits_digest(state);
    XXH3_freeState(state);

    return QString("%1").arg(hash, 16, 16, QChar('0'));
}

QString ChecksumValidator::calculateXXH128(const QString& filePath)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return QString();
    }

    qint64 totalSize = file.size();
    qint64 bytesRead = 0;

    
    qint64 bufferSize = getOptimalBufferSize(totalSize);

    XXH3_state_t* state = XXH3_createState();
    if (!state) {
        return QString();
    }
    if (XXH3_128bits_reset(state) != XXH_OK) {
        XXH3_freeState(state);
        return QString();
    }

    QByteArray buffer;
    buffer.resize(bufferSize);

    bool readError = false;
    while (!file.atEnd()) {
        qint64 readSize = file.read(buffer.data(), bufferSize);
        if (readSize < 0) {
            readError = true;
            break;
        }
        if (readSize == 0) {
            break;
        }
        if (readSize > 0) {
            if (XXH3_128bits_update(state, buffer.constData(), readSize) == XXH_ERROR) {
                readError = true;  
                break;
            }
            bytesRead += readSize;
            emit progressUpdated(bytesRead, totalSize);
            
            if (cancelRequested()) {
                readError = true;
                break;
            }
        }
    }

    if (readError) {
        XXH3_freeState(state);
        return QString();
    }

    XXH128_hash_t hash = XXH3_128bits_digest(state);
    XXH3_freeState(state);

    return QString("%1%2")
        .arg(hash.high64, 16, 16, QChar('0'))
        .arg(hash.low64, 16, 16, QChar('0'));
}


QString ChecksumValidator::calculateBLAKE3(const QString& filePath)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return QString();
    }

    qint64 totalSize = file.size();
    qint64 bytesRead = 0;
    qint64 bufferSize = getOptimalBufferSize(totalSize);

    blake3_hasher hasher;
    blake3_hasher_init(&hasher);

    QByteArray buffer;
    buffer.resize(bufferSize);

    bool readError = false;
    while (!file.atEnd()) {
        qint64 readSize = file.read(buffer.data(), bufferSize);
        if (readSize < 0) {
            readError = true;
            break;
        }
        if (readSize == 0) {
            break;
        }
        if (readSize > 0) {
            blake3_hasher_update(&hasher, buffer.constData(), readSize);
            bytesRead += readSize;
            emit progressUpdated(bytesRead, totalSize);
            
            if (cancelRequested()) {
                readError = true;
                break;
            }
        }
    }

    if (readError) {
        return QString();
    }

    uint8_t output[BLAKE3_OUT_LEN];
    blake3_hasher_finalize(&hasher, output, BLAKE3_OUT_LEN);

    QString result;
    result.reserve(BLAKE3_OUT_LEN * 2);
    for (size_t i = 0; i < BLAKE3_OUT_LEN; ++i) {
        result.append(QString("%1").arg(output[i], 2, 16, QChar('0')));
    }
    return result;
}

QString ChecksumValidator::calculateSHA256(const QString& filePath)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return QString();
    }

    qint64 totalSize = file.size();
    qint64 bytesRead = 0;

    
    qint64 bufferSize = getOptimalBufferSize(totalSize);

    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx) {
        return QString();
    }
    if (!EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr)) {
        EVP_MD_CTX_free(ctx);
        return QString();
    }

    QByteArray buffer;
    buffer.resize(bufferSize);

    bool readError = false;
    while (!file.atEnd()) {
        qint64 readSize = file.read(buffer.data(), bufferSize);
        if (readSize < 0) {
            readError = true;
            break;
        }
        if (readSize == 0) {
            break;
        }
        if (readSize > 0) {
            if (EVP_DigestUpdate(ctx, buffer.constData(), readSize) != 1) {
                readError = true;  
                break;
            }
            bytesRead += readSize;
            emit progressUpdated(bytesRead, totalSize);
            
            if (cancelRequested()) {
                readError = true;
                break;
            }
        }
    }

    if (readError) {
        EVP_MD_CTX_free(ctx);
        return QString();
    }

    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int digestLen = 0;
    if (EVP_DigestFinal_ex(ctx, digest, &digestLen) != 1) {
        EVP_MD_CTX_free(ctx);
        return QString();
    }
    EVP_MD_CTX_free(ctx);

    return QByteArray(reinterpret_cast<const char*>(digest), digestLen).toHex();
}
