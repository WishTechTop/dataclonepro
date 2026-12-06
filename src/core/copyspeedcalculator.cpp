/*
 * DataClonePro - Copy Speed Calculator Implementation
 * Copyright (C) 2026
 */

#include "copyspeedcalculator.h"
#include <QtGlobal>
#include <QDebug>
#include <QMutexLocker>

CopySpeedCalculator::CopySpeedCalculator(QObject* parent)
    : QObject(parent)
    , m_alpha(DEFAULT_ALPHA)
    , m_currentSpeedMBps(0.0)
    , m_totalBytes(0.0)
    , m_startTimestamp(0)
    , m_lastTimestamp(0)
    , m_lastBytesCopied(0)
    , m_hasData(false)
    , m_dataPointCount(0)
    , m_initialSpeedSum(0.0)
{
}

CopySpeedCalculator::~CopySpeedCalculator() = default;

void CopySpeedCalculator::setAlpha(double alpha)
{
    QMutexLocker locker(&m_mutex);
    m_alpha = qBound(MIN_ALPHA, alpha, MAX_ALPHA);
}

double CopySpeedCalculator::getAlpha() const
{
    QMutexLocker locker(&m_mutex);
    return m_alpha;
}

void CopySpeedCalculator::reset()
{
    QMutexLocker locker(&m_mutex);
    m_currentSpeedMBps = 0.0;
    m_totalBytes = 0.0;
    m_startTimestamp = 0;
    m_lastTimestamp = 0;
    m_lastBytesCopied = 0;
    m_hasData = false;
    m_dataPointCount = 0;
    m_initialSpeedSum = 0.0;
}

void CopySpeedCalculator::addDataPoint(qint64 bytesCopied, qint64 timestamp)
{
    QMutexLocker locker(&m_mutex);

    if (timestamp <= m_lastTimestamp && m_hasData) {
        qWarning() << "CopySpeedCalculator: Invalid timestamp - must be greater than previous";
        return;
    }

    if (bytesCopied < m_lastBytesCopied && m_hasData) {
        qWarning() << "CopySpeedCalculator: Invalid bytes - cannot decrease";
        return;
    }

    if (!m_hasData) {
        m_startTimestamp = timestamp;
        m_lastTimestamp = timestamp;
        m_lastBytesCopied = bytesCopied;
        m_hasData = true;
        return;
    }

    qint64 intervalMs = timestamp - m_lastTimestamp;

    if (intervalMs < MIN_INTERVAL_MS) {
        return;
    }

    qint64 bytesInInterval = bytesCopied - m_lastBytesCopied;

    double instantSpeedMBps = (bytesInInterval / (1024.0 * 1024.0)) / (intervalMs / 1000.0);

    calculateEMASpeed(instantSpeedMBps);

    m_lastTimestamp = timestamp;
    m_lastBytesCopied = bytesCopied;
    m_totalBytes = static_cast<double>(bytesCopied);

    
    
    const double speedSnapshot = m_currentSpeedMBps;
    locker.unlock();
    emit speedUpdated(speedSnapshot);
}

double CopySpeedCalculator::calculateEMASpeed(double instantSpeed)
{
    
    m_dataPointCount++;
    m_initialSpeedSum += instantSpeed;

    if (m_dataPointCount <= 3) {
        
        m_currentSpeedMBps = m_initialSpeedSum / m_dataPointCount;
    } else {
        
        
        m_currentSpeedMBps = m_alpha * instantSpeed + (1.0 - m_alpha) * m_currentSpeedMBps;
    }
    return m_currentSpeedMBps;
}

double CopySpeedCalculator::getCurrentSpeedMBps() const
{
    QMutexLocker locker(&m_mutex);
    return m_currentSpeedMBps;
}

double CopySpeedCalculator::getAverageSpeedMBps() const
{
    QMutexLocker locker(&m_mutex);
    if (!m_hasData || m_startTimestamp == m_lastTimestamp) {
        return 0.0;
    }

    qint64 totalTimeMs = m_lastTimestamp - m_startTimestamp;
    if (totalTimeMs <= 0) {
        return 0.0;
    }

    return (m_totalBytes / (1024.0 * 1024.0)) / (totalTimeMs / 1000.0);
}

qint64 CopySpeedCalculator::estimateRemainingMs(qint64 remainingBytes) const
{
    QMutexLocker locker(&m_mutex);
    if (m_currentSpeedMBps <= 0.0 || remainingBytes <= 0) {
        return -1;
    }

    double remainingMB = remainingBytes / (1024.0 * 1024.0);
    double timeSeconds = remainingMB / m_currentSpeedMBps;

    return static_cast<qint64>(timeSeconds * 1000.0);
}

QDateTime CopySpeedCalculator::estimateEndTime(qint64 remainingBytes) const
{
    QMutexLocker locker(&m_mutex);
    if (m_currentSpeedMBps <= 0.0 || remainingBytes <= 0) {
        return QDateTime();
    }

    double remainingMB = remainingBytes / (1024.0 * 1024.0);
    double timeSeconds = remainingMB / m_currentSpeedMBps;
    qint64 remainingMs = static_cast<qint64>(timeSeconds * 1000.0);

    return QDateTime::currentDateTime().addMSecs(remainingMs);
}

bool CopySpeedCalculator::hasValidSpeed() const
{
    QMutexLocker locker(&m_mutex);
    return m_hasData && m_currentSpeedMBps > 0.0;
}

