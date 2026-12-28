/*
 * DataClonePro - Copy Speed Calculator
 * Calculates smoothed copy speed using Exponential Moving Average (EMA)
 * Copyright (C) 2026
 */

#ifndef COPYSPEEDCALCULATOR_H
#define COPYSPEEDCALCULATOR_H

#include <QObject>
#include <QDateTime>
#include <QMutex>

  
class CopySpeedCalculator : public QObject
{
    Q_OBJECT

public:
    explicit CopySpeedCalculator(QObject* parent = nullptr);
    ~CopySpeedCalculator();

    
      
    void setAlpha(double alpha);
    
      
    double getAlpha() const;

    
      
    void reset();
    
      
    void addDataPoint(qint64 bytesCopied, qint64 timestamp);
    
      
    double getCurrentSpeedMBps() const;
    
      
    double getAverageSpeedMBps() const;

    
      
    qint64 estimateRemainingMs(qint64 remainingBytes) const;
    
      
    QDateTime estimateEndTime(qint64 remainingBytes) const;
    
      
    bool hasValidSpeed() const;

signals:
      
    void speedUpdated(double speedMBps);

private:
      
    double calculateEMASpeed(double instantSpeed);

    mutable QMutex m_mutex;
    double m_alpha;              
    double m_currentSpeedMBps;   
    double m_totalBytes;         
    qint64 m_startBytesCopied;   
    qint64 m_startTimestamp;     
    qint64 m_lastTimestamp;      
    qint64 m_lastBytesCopied;    
    bool m_hasData;              
    int m_dataPointCount;        
    double m_initialSpeedSum;    

    static constexpr double DEFAULT_ALPHA = 0.2;
    static constexpr double MIN_ALPHA = 0.1;
    static constexpr double MAX_ALPHA = 0.3;
    static constexpr int MIN_INTERVAL_MS = 100;  
};

#endif 

