/*
 * DataClonePro - Checksum Validator
 * Supports MD5 and xxHash algorithms
 * Copyright (C) 2026
 */

#ifndef CHECKSUMVALIDATOR_H
#define CHECKSUMVALIDATOR_H

#include <QObject>
#include <QString>
#include <QDateTime>
#include <functional>
#include "models/datamodels.h"

class ChecksumValidator : public QObject
{
    Q_OBJECT

public:
    explicit ChecksumValidator(ChecksumAlgorithm algorithm = ChecksumAlgorithm::XXH64,
                               QObject *parent = nullptr);
    ~ChecksumValidator();

    
    void setAlgorithm(ChecksumAlgorithm algorithm);
    ChecksumAlgorithm algorithm() const;

    
    QString calculateChecksum(const QString& filePath);
    
    
    bool verifyFile(const QString& srcPath, const QString& destPath);
    
    
    bool areFilesIdentical(const QString& file1, const QString& file2);
    
    
    static qint64 getFileSize(const QString& filePath);
    static QDateTime getFileDate(const QString& filePath);
    
    
    static bool compareBySizeOnly(const QString& file1, const QString& file2);
    static bool compareByDateOnly(const QString& file1, const QString& file2);

    
    void setCancelCheck(std::function<bool()> check) { m_cancelCheck = std::move(check); }

signals:
    void progressUpdated(qint64 bytesProcessed, qint64 totalBytes);

private:
    QString calculateMD5(const QString& filePath);
    QString calculateXXH64(const QString& filePath);
    QString calculateXXH3(const QString& filePath);
    QString calculateXXH128(const QString& filePath);
    QString calculateBLAKE3(const QString& filePath);
    QString calculateSHA256(const QString& filePath);

    bool cancelRequested() const { return m_cancelCheck && m_cancelCheck(); }
    
    ChecksumAlgorithm m_algorithm;
    std::function<bool()> m_cancelCheck;
};

#endif 

