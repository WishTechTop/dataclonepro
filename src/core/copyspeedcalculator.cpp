/*
 * DataClonePro - Copy Speed Calculator Implementation
 * Copyright (C) 2026
 */

#include "copyspeedcalculator.h"
#include <QTimeZone>
#include <QtGlobal>
#include <QDebug>
#include <QMutexLocker>
#include <cmath>
#include <limits>

namespace {
qint64 calculateRemainingMsSaturated(qint64 remainingBytes, double speedMBps)
{
    const double remainingMB = remainingBytes / (1024.0 * 1024.0);
    const double remainingMs = (remainingMB / speedMBps) * 1000.0;
    const qint64 maxMs = (std::numeric_limits<qint64>::max)();
    if (!std::isfinite(remainingMs) || remainingMs >= static_cast<double>(maxMs)) {
        return maxMs;
    }
    return static_cast<qint64>(remainingMs);
}
}

CopySpeedCalculator::CopySpeedCalculator(QObject* parent)
    : QObject(parent)
    , m_alpha(DEFAULT_ALPHA)
    , m_currentSpeedMBps(0.0)
    , m_totalBytes(0.0)
    , m_startBytesCopied(0)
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
    m_startBytesCopied = 0;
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
        m_startBytesCopied = bytesCopied;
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

    const double bytesSinceStart = m_totalBytes - static_cast<double>(m_startBytesCopied);
    return (bytesSinceStart / (1024.0 * 1024.0)) / (totalTimeMs / 1000.0);
}

qint64 CopySpeedCalculator::estimateRemainingMs(qint64 remainingBytes) const
{
    QMutexLocker locker(&m_mutex);
    if (m_currentSpeedMBps <= 0.0 || remainingBytes <= 0) {
        return -1;
    }

    return calculateRemainingMsSaturated(remainingBytes, m_currentSpeedMBps);
}

QDateTime CopySpeedCalculator::estimateEndTime(qint64 remainingBytes) const
{
    QMutexLocker locker(&m_mutex);
    if (m_currentSpeedMBps <= 0.0 || remainingBytes <= 0) {
        return QDateTime();
    }

    const qint64 remainingMs = calculateRemainingMsSaturated(remainingBytes, m_currentSpeedMBps);

    
    
    const QDateTime now = QDateTime::currentDateTime();
    const QDateTime maxIsoTime(QDate(9999, 12, 31), QTime(23, 59, 59), now.timeZone());
    qint64 maxDeltaMs = now.msecsTo(maxIsoTime);
    if (maxDeltaMs < 0) maxDeltaMs = 0;
    const qint64 safeDeltaMs = qMin(remainingMs, maxDeltaMs);
    return now.addMSecs(safeDeltaMs);
}

bool CopySpeedCalculator::hasValidSpeed() const
{
    QMutexLocker locker(&m_mutex);
    return m_hasData && m_currentSpeedMBps > 0.0;
}

