/*
 * DataClonePro - Disk Speed Tester
 * Tests disk read/write speeds
 * Copyright (C) 2026
 */

#ifndef DISKSPEEDTESTER_H
#define DISKSPEEDTESTER_H

#include <QObject>
#include <QThread>
#include <QAtomicInt>
#include <QMutex>
#include <QWaitCondition>
#include <QVector>
#include "models/datamodels.h"

class DiskSpeedWorker;

class DiskSpeedTester : public QObject
{
    Q_OBJECT

public:
    explicit DiskSpeedTester(QObject *parent = nullptr);
    ~DiskSpeedTester();
    
    void startTest(const QString& directoryPath, qint64 testSizeMB = 100);
    void cancel();
    void pause();
    void resume();
    bool isRunning() const;
    bool isPaused() const;
    
signals:
    void testStarted();
    void writeProgressUpdated(int percentage);
    void readProgressUpdated(int percentage);
    void writeSpeedUpdated(double speedMBps);
    void readSpeedUpdated(double speedMBps);
    void averageSpeedUpdated(double writeAvgMBps, double readAvgMBps, int testCount);
    void testCompleted(const SpeedTestResult& result);
    void errorOccurred(const QString& error);
    void paused();
    void resumed();
    void testStopped();
    
    
    void startWorker(const QString& directoryPath, qint64 testSizeMB);

private slots:
    void onWorkerFinished(quint64 runId);

private:
    QThread* m_workerThread;
    DiskSpeedWorker* m_worker;
    QAtomicInt m_running;
    quint64 m_runId;
};


class DiskSpeedWorker : public QObject
{
    Q_OBJECT

public:
    explicit DiskSpeedWorker(QObject *parent = nullptr);
    ~DiskSpeedWorker();
    
    void cancel();
    void pause();
    void resume();
    bool isPaused() const;
    
    
    void resetCancelAndPauseFlags();

public slots:
    void doTest(const QString& directoryPath, qint64 testSizeMB);

signals:
    void testStarted();
    void writeProgressUpdated(int percentage);
    void readProgressUpdated(int percentage);
    void writeSpeedUpdated(double speedMBps);
    void readSpeedUpdated(double speedMBps);
    void averageSpeedUpdated(double writeAvgMBps, double readAvgMBps, int testCount);
    void testCompleted(const SpeedTestResult& result);
    void errorOccurred(const QString& error);
    void paused();
    void resumed();
    void finished();

private:
    double measureWriteSpeed(const QString& testFile, qint64 size);
    double measureReadSpeed(const QString& testFile, qint64 size);
    static qint64 calculateBoundedTestSize(qint64 requestedBytes, qint64 availableBytes);
    void checkPause();
    double calculateAverage(const QVector<double>& values, int testCount);
    
    QAtomicInt m_cancelled;
    QAtomicInt m_paused;
    QMutex m_pauseMutex;
    QWaitCondition m_pauseCondition;
    
    QVector<double> m_writeSpeedHistory;
    QVector<double> m_readSpeedHistory;

    friend class TestDiskSpeedTester;
};

#endif 

