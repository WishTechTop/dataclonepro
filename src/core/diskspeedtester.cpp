/*
 * DataClonePro - Disk Speed Tester Implementation
 * Copyright (C) 2026
 */

#include "diskspeedtester.h"
#include <QFile>
#include <QDir>
#include <QElapsedTimer>
#include <QRandomGenerator>
#include <QDateTime>
#include <QUuid>
#include <QCoreApplication>
#include <algorithm>

#ifdef Q_OS_WIN
#include <windows.h>
#include <io.h>
#include <malloc.h>
#else
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/mount.h>
#ifdef Q_OS_LINUX
#include <linux/fs.h>
#endif
#endif

constexpr qint64 BLOCK_SIZE = 1024 * 1024; 
constexpr qint64 SPEED_TEST_RESERVE_BYTES = 1024LL * BLOCK_SIZE; 
constexpr int REST_INTERVAL_MS = 500;      
constexpr int MAX_HISTORY_SIZE = 20;       



DiskSpeedTester::DiskSpeedTester(QObject *parent)
    : QObject(parent)
    , m_workerThread(nullptr)
    , m_worker(nullptr)
    , m_running(0)
    , m_runId(0)
{
}

DiskSpeedTester::~DiskSpeedTester()
{
    if (m_worker) {
        m_worker->cancel();
    }
    if (m_workerThread) {
        m_workerThread->quit();
        if (!m_workerThread->wait(5000)) {
            qCritical() << "DiskSpeedTester: Worker thread did not finish in 5s; detaching until natural completion";
            QObject::disconnect(m_worker, nullptr, this, nullptr);
            QObject::connect(m_workerThread, &QThread::finished, m_worker, &QObject::deleteLater);
            QObject::connect(m_workerThread, &QThread::finished, m_workerThread, &QObject::deleteLater);
            m_worker = nullptr;
            m_workerThread = nullptr;
            return;
        }
        delete m_worker;
        m_worker = nullptr;
        delete m_workerThread;
        m_workerThread = nullptr;
    }
}

bool DiskSpeedTester::isRunning() const
{
    return m_running.loadAcquire() != 0;
}

bool DiskSpeedTester::isPaused() const
{
    return m_worker ? m_worker->isPaused() : false;
}

void DiskSpeedTester::pause()
{
    if (m_worker && m_running.loadAcquire()) {
        m_worker->pause();
    }
}

void DiskSpeedTester::resume()
{
    if (m_worker) {
        m_worker->resume();
    }
}

void DiskSpeedTester::cancel()
{
    if (m_worker) {
        m_worker->cancel();
    }
}

void DiskSpeedTester::startTest(const QString& directoryPath, qint64 testSizeMB)
{
    const quint64 runId = ++m_runId;
    if (m_worker) {
        
        QObject::disconnect(m_worker, nullptr, this, nullptr);
        m_worker->cancel();
        if (m_worker->isPaused()) {
            m_worker->resume();
        }
    }
    
    if (m_workerThread && m_workerThread->isRunning()) {
        m_workerThread->quit();
        if (!m_workerThread->wait(5000)) {
            qWarning() << "DiskSpeedTester: Old thread did not finish in 5s; refusing to overlap speed tests";
            QObject::disconnect(m_worker, nullptr, this, nullptr);
            QObject::connect(m_workerThread, &QThread::finished, m_worker, &QObject::deleteLater);
            QObject::connect(m_workerThread, &QThread::finished, m_workerThread, &QObject::deleteLater);
            m_worker = nullptr;
            m_workerThread = nullptr;
            m_running.storeRelease(0);
            emit errorOccurred(tr("The previous disk speed test did not stop in time. Please retry after it finishes."));
            return;
        }
        delete m_worker;
        m_worker = nullptr;
        delete m_workerThread;
        m_workerThread = nullptr;
    }
    
    if (!m_workerThread) {
        m_workerThread = new QThread();
        m_worker = new DiskSpeedWorker();
        m_worker->moveToThread(m_workerThread);
        
        connect(m_worker, &DiskSpeedWorker::finished, this, [this, runId]() {
            onWorkerFinished(runId);
        });
        connect(m_worker, &DiskSpeedWorker::testStarted, this, &DiskSpeedTester::testStarted);
        connect(m_worker, &DiskSpeedWorker::writeProgressUpdated, this, &DiskSpeedTester::writeProgressUpdated);
        connect(m_worker, &DiskSpeedWorker::readProgressUpdated, this, &DiskSpeedTester::readProgressUpdated);
        connect(m_worker, &DiskSpeedWorker::writeSpeedUpdated, this, &DiskSpeedTester::writeSpeedUpdated);
        connect(m_worker, &DiskSpeedWorker::readSpeedUpdated, this, &DiskSpeedTester::readSpeedUpdated);
        connect(m_worker, &DiskSpeedWorker::averageSpeedUpdated, this, &DiskSpeedTester::averageSpeedUpdated);
        connect(m_worker, &DiskSpeedWorker::testCompleted, this, &DiskSpeedTester::testCompleted);
        connect(m_worker, &DiskSpeedWorker::errorOccurred, this, &DiskSpeedTester::errorOccurred);
        connect(m_worker, &DiskSpeedWorker::paused, this, &DiskSpeedTester::paused);
        connect(m_worker, &DiskSpeedWorker::resumed, this, &DiskSpeedTester::resumed);
        connect(this, &DiskSpeedTester::startWorker, m_worker, &DiskSpeedWorker::doTest);
    }
    
    if (!m_workerThread->isRunning()) {
        m_workerThread->start();
    }

    
    
    m_worker->resetCancelAndPauseFlags();
    m_running.storeRelease(1);
    emit startWorker(directoryPath, testSizeMB);
}

void DiskSpeedTester::onWorkerFinished(quint64 runId)
{
    if (runId != m_runId) return;
    m_running.storeRelease(0);
    emit testStopped();
}




DiskSpeedWorker::DiskSpeedWorker(QObject *parent)
    : QObject(parent)
    , m_cancelled(0)
    , m_paused(0)
{
}

DiskSpeedWorker::~DiskSpeedWorker() = default;

bool DiskSpeedWorker::isPaused() const
{
    return m_paused.loadAcquire() != 0;
}

void DiskSpeedWorker::pause()
{
    if (!m_paused.loadAcquire()) {
        m_paused.storeRelease(1);
        emit paused();
    }
}

void DiskSpeedWorker::resume()
{
    if (m_paused.loadAcquire()) {
        m_paused.storeRelease(0);
        {
            QMutexLocker locker(&m_pauseMutex);
            m_pauseCondition.wakeAll();
        }
        emit resumed();
    }
}

void DiskSpeedWorker::cancel()
{
    m_cancelled.storeRelease(1);
    
    if (m_paused.loadAcquire()) {
        m_paused.storeRelease(0);
        {
            QMutexLocker locker(&m_pauseMutex);
            m_pauseCondition.wakeAll();
        }
    }
}

void DiskSpeedWorker::checkPause()
{
    if (m_paused.loadAcquire()) {
        QMutexLocker locker(&m_pauseMutex);
        while (m_paused.loadAcquire() && !m_cancelled.loadAcquire()) {
            m_pauseCondition.wait(&m_pauseMutex, 100);
        }
    }
}

double DiskSpeedWorker::calculateAverage(const QVector<double>& values, int testCount)
{
    if (values.isEmpty()) return 0.0;
    
    
    if (testCount == 1) {
        return values.last();
    }
    
    
    if (testCount == 2) {
        double sum = 0.0;
        for (const double& v : values) {
            sum += v;
        }
        return sum / values.size();
    }
    
    
    QVector<double> sorted = values;
    std::sort(sorted.begin(), sorted.end());
    
    int n = sorted.size();
    int trimCount = qMax(1, n / 10);  
    
    double sum = 0.0;
    int count = 0;
    for (int i = trimCount; i < n - trimCount; ++i) {
        sum += sorted[i];
        count++;
    }
    
    return count > 0 ? sum / count : values.last();
}

qint64 DiskSpeedWorker::calculateBoundedTestSize(qint64 requestedBytes, qint64 availableBytes)
{
    if (requestedBytes <= 0 || availableBytes < SPEED_TEST_RESERVE_BYTES + BLOCK_SIZE) {
        return 0;
    }
    const qint64 usableBytes = availableBytes - SPEED_TEST_RESERVE_BYTES;
    const qint64 maxTestSize = (usableBytes / BLOCK_SIZE) * BLOCK_SIZE;
    return qMin(requestedBytes, maxTestSize);
}

void DiskSpeedWorker::resetCancelAndPauseFlags()
{
    m_cancelled.storeRelease(0);
    m_paused.storeRelease(0);
}

void DiskSpeedWorker::doTest(const QString& directoryPath, qint64 testSizeMB)
{
    
    m_writeSpeedHistory.clear();
    m_readSpeedHistory.clear();
    
    QDir dir(directoryPath);
    if (!dir.exists()) {
        emit errorOccurred(tr("Directory does not exist: %1").arg(directoryPath));
        emit finished();
        return;
    }
    
    
    
    QString testDir = directoryPath;
    QString createdFallbackDir;
    {
        
        const QString probeFile = directoryPath + "/.speedtest_probe_"
            + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".tmp";
        QFile probe(probeFile);
        if (!probe.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            
            const QString fallbackDir = QDir(directoryPath).filePath(
                ".speedtest_temp_" + QUuid::createUuid().toString(QUuid::WithoutBraces));
            if (!QDir().mkdir(fallbackDir)) {
                emit errorOccurred(tr("Cannot write to directory: %1\nTry selecting a subfolder or a different drive.").arg(directoryPath));
                emit finished();
                return;
            }
            createdFallbackDir = fallbackDir;

            const QString probeFile2 = fallbackDir + "/.speedtest_probe_"
                + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".tmp";
            QFile probe2(probeFile2);
            if (!probe2.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
                QDir().rmdir(createdFallbackDir);
                emit errorOccurred(tr("Cannot write to directory: %1\nTry selecting a subfolder or a different drive.").arg(directoryPath));
                emit finished();
                return;
            }
            probe2.close();
            QFile::remove(probeFile2);
            testDir = fallbackDir;
        } else {
            probe.close();
            QFile::remove(probeFile);
        }
    }
    
    emit testStarted();
    
    int testCount = 0;
    
    while (!m_cancelled.loadAcquire()) {
        checkPause();
        if (m_cancelled.loadAcquire()) break;
        
        qint64 testSize = testSizeMB * 1024 * 1024;
        
        
        qint64 availableBytes = -1;
#ifdef Q_OS_WIN
        {
            QString spaceQueryPath = QDir::toNativeSeparators(QDir::cleanPath(testDir));
            if (!spaceQueryPath.endsWith(QLatin1Char('\\'))) {
                spaceQueryPath.append(QLatin1Char('\\'));
            }
            ULARGE_INTEGER freeBytesAvailable;
            if (GetDiskFreeSpaceExW(reinterpret_cast<LPCWSTR>(spaceQueryPath.utf16()),
                &freeBytesAvailable, NULL, NULL)) {
                availableBytes = static_cast<qint64>(freeBytesAvailable.QuadPart);
            }
        }
#else
        {
            struct statfs statBuf;
            if (statfs(testDir.toUtf8().constData(), &statBuf) == 0) {
#ifdef Q_OS_MACOS
                availableBytes = static_cast<qint64>(statBuf.f_bavail) * statBuf.f_bsize;
#else
                availableBytes = static_cast<qint64>(statBuf.f_bavail) * statBuf.f_frsize;
#endif
            }
        }
#endif
        if (availableBytes < 0) {
            emit errorOccurred(tr("Cannot determine available disk space: %1").arg(testDir));
            break;
        }

        testSize = calculateBoundedTestSize(testSize, availableBytes);
        if (testSize <= 0) {
            const qint64 availableMB = availableBytes / BLOCK_SIZE;
            const qint64 reserveMB = SPEED_TEST_RESERVE_BYTES / BLOCK_SIZE;
            emit errorOccurred(tr("Insufficient disk space: %1 MB available, at least %2 MB must remain free")
                .arg(availableMB).arg(reserveMB));
            break;
        }
        testSizeMB = testSize / BLOCK_SIZE;
        
        testCount++;
        
        const QString testFile = testDir + "/.speedtest_"
            + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".tmp";
        
        SpeedTestResult result;
        result.diskPath = directoryPath;
        result.testTime = QDateTime::currentDateTime();

        try {

        
        emit writeProgressUpdated(0);
        result.writeSpeedMBps = measureWriteSpeed(testFile, testSize);
        
        if (m_cancelled.loadAcquire()) {
            QFile::remove(testFile);
            break;
        }
        
        
        if (result.writeSpeedMBps <= 0.0) {
            QFile::remove(testFile);
            break;
        }
        
        
        m_writeSpeedHistory.append(result.writeSpeedMBps);
        if (m_writeSpeedHistory.size() > MAX_HISTORY_SIZE) {
            m_writeSpeedHistory.removeFirst();
        }
        
        emit writeProgressUpdated(100);
        
        
        QThread::msleep(REST_INTERVAL_MS / 2);
        checkPause();
        if (m_cancelled.loadAcquire()) {
            QFile::remove(testFile);
            break;
        }
        
        
        emit readProgressUpdated(0);
        result.readSpeedMBps = measureReadSpeed(testFile, testSize);
        
        
        QFile::remove(testFile);
        
        if (m_cancelled.loadAcquire()) break;
        
        
        if (result.readSpeedMBps <= 0.0) {
            emit errorOccurred(tr("Failed to read the test file. The speed test was stopped."));
            break;
        }
        
        
        m_readSpeedHistory.append(result.readSpeedMBps);
        if (m_readSpeedHistory.size() > MAX_HISTORY_SIZE) {
            m_readSpeedHistory.removeFirst();
        }
        
        
        double writeAvg = calculateAverage(m_writeSpeedHistory, testCount);
        double readAvg = calculateAverage(m_readSpeedHistory, testCount);
        
        emit readProgressUpdated(100);
        emit averageSpeedUpdated(writeAvg, readAvg, testCount);
        emit testCompleted(result);
        
        
        
        int restTime = qMin(REST_INTERVAL_MS + testCount * 100, 2000);
        
        for (int i = 0; i < restTime / 100 && !m_cancelled.loadAcquire(); ++i) {
            checkPause();
            QThread::msleep(100);
        }

        } catch (const std::exception& e) {
            QFile::remove(testFile);
            emit errorOccurred(tr("Test error: %1").arg(QString::fromLocal8Bit(e.what())));
            break;
        } catch (...) {
            QFile::remove(testFile);
            emit errorOccurred(tr("Unexpected error during speed test"));
            break;
        }
    }
    
    
    
    if (!createdFallbackDir.isEmpty()) {
        QDir().rmdir(createdFallbackDir);
    }
    
    emit finished();
}

double DiskSpeedWorker::measureWriteSpeed(const QString& testFile, qint64 size)
{
    
    constexpr qint64 RANDOM_DATA_SIZE = 16 * 1024 * 1024;  
    QByteArray randomData(RANDOM_DATA_SIZE, 0);
    {
        quint32* data32 = reinterpret_cast<quint32*>(randomData.data());
        int count32 = RANDOM_DATA_SIZE / sizeof(quint32);
        QRandomGenerator* rng = QRandomGenerator::global();
        for (int i = 0; i < count32; ++i) {
            data32[i] = rng->generate();
        }
    }

#ifdef Q_OS_WIN
    
    
    
    const qint64 alignedBlockSize = (BLOCK_SIZE / 4096) * 4096;
    char* alignedBuffer = static_cast<char*>(_aligned_malloc(alignedBlockSize, 4096));
    if (!alignedBuffer) {
        emit errorOccurred(tr("Memory allocation failed"));
        return 0.0;
    }

    HANDLE hFile = CreateFileW(
        reinterpret_cast<LPCWSTR>(testFile.utf16()),
        GENERIC_WRITE,
        0,
        NULL,
        CREATE_NEW,
        FILE_FLAG_NO_BUFFERING | FILE_FLAG_SEQUENTIAL_SCAN,
        NULL
    );

    if (hFile == INVALID_HANDLE_VALUE) {
        _aligned_free(alignedBuffer);
        emit errorOccurred(tr("Cannot create test file"));
        return 0.0;
    }

    QElapsedTimer timer;
    QElapsedTimer updateTimer;
    timer.start();
    updateTimer.start();

    qint64 written = 0;
    qint64 lastUpdateWritten = 0;

    
    
    qint64 alignedSize = ((size + 4095) / 4096) * 4096;

    while (written < alignedSize) {
        checkPause();

        if (m_cancelled.loadAcquire()) {
            CloseHandle(hFile);
            _aligned_free(alignedBuffer);
            QFile::remove(testFile);
            return 0.0;
        }

        
        qint64 randomOffset = (written % RANDOM_DATA_SIZE);
        qint64 copySize = qMin(alignedBlockSize, RANDOM_DATA_SIZE - randomOffset);
        copySize = qMin(copySize, alignedBlockSize);
        memcpy(alignedBuffer, randomData.constData() + randomOffset, copySize);
        
        if (copySize < alignedBlockSize) {
            memcpy(alignedBuffer + copySize, randomData.constData(), alignedBlockSize - copySize);
        }

        DWORD toWrite = static_cast<DWORD>(qMin(alignedBlockSize, alignedSize - written));
        DWORD bytesWritten = 0;
        if (!WriteFile(hFile, alignedBuffer, toWrite, &bytesWritten, NULL) || bytesWritten == 0) {
            emit errorOccurred(tr("Write error"));
            CloseHandle(hFile);
            _aligned_free(alignedBuffer);
            return 0.0;
        }
        written += bytesWritten;

        
        qint64 effectiveWritten = qMin(written, size);
        if (updateTimer.elapsed() >= 500) {
            qint64 deltaBytes = effectiveWritten - lastUpdateWritten;
            double deltaTime = updateTimer.elapsed() / 1000.0;
            double currentSpeed = (deltaBytes / (1024.0 * 1024.0)) / deltaTime;
            emit writeSpeedUpdated(currentSpeed);

            lastUpdateWritten = effectiveWritten;
            updateTimer.restart();
        }

        int progress = static_cast<int>((effectiveWritten * 100) / size);
        emit writeProgressUpdated(progress);
    }

    
    
    if (!FlushFileBuffers(hFile)) {
        qWarning() << "DiskSpeedTester: FlushFileBuffers failed on final sync";
    }

    CloseHandle(hFile);
    _aligned_free(alignedBuffer);

    qint64 elapsed = timer.elapsed();
    if (elapsed <= 0) elapsed = 1;

    double finalSpeed = (static_cast<double>(size) / (1024 * 1024)) / (elapsed / 1000.0);
    emit writeSpeedUpdated(finalSpeed);

    return finalSpeed;
#else
    
    
    
    QFile file(testFile);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        emit errorOccurred(tr("Cannot create test file"));
        return 0.0;
    }

    
    
#ifdef Q_OS_MACOS
    {
        int fd = file.handle();
        if (fd != -1) {
            if (fcntl(fd, F_NOCACHE, 1) == -1) {
                qWarning() << "DiskSpeedTester: F_NOCACHE failed for write test, continuing anyway";
            }
        }
    }
#endif

    QElapsedTimer timer;
    QElapsedTimer updateTimer;
    timer.start();
    updateTimer.start();
    
    qint64 written = 0;
    qint64 lastUpdateWritten = 0;
    
    while (written < size) {
        checkPause();
        
        if (m_cancelled.loadAcquire()) {
            file.close();
            return 0.0;
        }
        
        qint64 toWrite = qMin(BLOCK_SIZE, size - written);
        
        qint64 randomOffset = (written % RANDOM_DATA_SIZE);
        qint64 availableFromOffset = qMin(toWrite, RANDOM_DATA_SIZE - randomOffset);
        qint64 result = file.write(randomData.constData() + randomOffset, availableFromOffset);
        if (result < 0) {
            emit errorOccurred(tr("Write error"));
            file.close();
            return 0.0;
        }
        written += result;
        
        
        if (availableFromOffset < toWrite) {
            qint64 remaining = toWrite - availableFromOffset;
            result = file.write(randomData.constData(), remaining);
            if (result < 0) {
                emit errorOccurred(tr("Write error"));
                file.close();
                return 0.0;
            }
            written += result;
        }
        
        
        file.flush();
        
        
        if (updateTimer.elapsed() >= 500) {
            qint64 deltaBytes = written - lastUpdateWritten;
            double deltaTime = updateTimer.elapsed() / 1000.0;
            double currentSpeed = (deltaBytes / (1024.0 * 1024.0)) / deltaTime;
            emit writeSpeedUpdated(currentSpeed);
            
            lastUpdateWritten = written;
            updateTimer.restart();
        }
        
        int progress = static_cast<int>((written * 100) / size);
        emit writeProgressUpdated(progress);
    }
    
    
    
    
    file.flush();
#ifdef Q_OS_MACOS
    {
        int fd = file.handle();
        if (fd != -1) {
            if (fcntl(fd, F_FULLFSYNC) == -1) {
                qWarning() << "DiskSpeedTester: F_FULLFSYNC failed on final sync";
                
            }
        }
    }
#else
    {
        int fd = file.handle();
        if (fd != -1) {
            if (fsync(fd) != 0) {
                qWarning() << "DiskSpeedTester: fsync failed on final sync";
            }
        }
    }
#endif
    
    file.close();
    
    qint64 elapsed = timer.elapsed();
    if (elapsed <= 0) elapsed = 1;
    
    double finalSpeed = (static_cast<double>(size) / (1024 * 1024)) / (elapsed / 1000.0);
    emit writeSpeedUpdated(finalSpeed);
    
    return finalSpeed;
#endif
}

double DiskSpeedWorker::measureReadSpeed(const QString& testFile, qint64 size)
{
#ifdef Q_OS_WIN
    
    HANDLE hFile = CreateFileW(
        reinterpret_cast<LPCWSTR>(testFile.utf16()),
        GENERIC_READ,
        FILE_SHARE_READ,
        NULL,
        OPEN_EXISTING,
        FILE_FLAG_NO_BUFFERING | FILE_FLAG_SEQUENTIAL_SCAN,
        NULL
    );
    
    if (hFile == INVALID_HANDLE_VALUE) {
        emit errorOccurred(tr("Cannot open test file for reading"));
        return 0.0;
    }
    
    
    const qint64 alignedBlockSize = (BLOCK_SIZE / 4096) * 4096;  
    char* alignedBuffer = static_cast<char*>(_aligned_malloc(alignedBlockSize, 4096));
    if (!alignedBuffer) {
        CloseHandle(hFile);
        emit errorOccurred(tr("Memory allocation failed"));
        return 0.0;
    }
    
    QElapsedTimer timer;
    QElapsedTimer updateTimer;
    timer.start();
    updateTimer.start();
    
    qint64 totalRead = 0;
    qint64 lastUpdateRead = 0;
    
    while (totalRead < size) {
        checkPause();
        
        if (m_cancelled.loadAcquire()) {
            _aligned_free(alignedBuffer);
            CloseHandle(hFile);
            return 0.0;
        }
        
        DWORD bytesRead = 0;
        DWORD toRead = static_cast<DWORD>(qMin(alignedBlockSize, size - totalRead));
        
        DWORD alignedToRead = ((toRead + 4095) / 4096) * 4096;
        
        if (!ReadFile(hFile, alignedBuffer, alignedToRead, &bytesRead, NULL)) {
            const DWORD readError = GetLastError();
            emit errorOccurred(tr("Read error: %1").arg(readError));
            _aligned_free(alignedBuffer);
            CloseHandle(hFile);
            return 0.0;
        }
        if (bytesRead == 0) {
            emit errorOccurred(tr("Unexpected end of test file: read %1 of %2 bytes")
                .arg(totalRead).arg(size));
            _aligned_free(alignedBuffer);
            CloseHandle(hFile);
            return 0.0;
        }
        
        totalRead += qMin(static_cast<qint64>(bytesRead), size - totalRead);
        
        
        if (updateTimer.elapsed() >= 500) {
            qint64 deltaBytes = totalRead - lastUpdateRead;
            double deltaTime = updateTimer.elapsed() / 1000.0;
            double currentSpeed = (deltaBytes / (1024.0 * 1024.0)) / deltaTime;
            emit readSpeedUpdated(currentSpeed);
            
            lastUpdateRead = totalRead;
            updateTimer.restart();
        }
        
        int progress = static_cast<int>((totalRead * 100) / size);
        emit readProgressUpdated(progress);
    }
    
    _aligned_free(alignedBuffer);
    CloseHandle(hFile);
    
    qint64 elapsed = timer.elapsed();
    if (elapsed <= 0) elapsed = 1;
    
    double finalSpeed = (static_cast<double>(totalRead) / (1024 * 1024)) / (elapsed / 1000.0);
    emit readSpeedUpdated(finalSpeed);
    
    return finalSpeed;
#else
    
    QFile file(testFile);
    if (!file.open(QIODevice::ReadOnly)) {
        emit errorOccurred(tr("Cannot open test file for reading"));
        return 0.0;
    }
    
    
    
#ifdef Q_OS_MACOS
    {
        int fd = file.handle();
        if (fd != -1) {
            if (fcntl(fd, F_NOCACHE, 1) == -1) {
                qWarning() << "DiskSpeedTester: F_NOCACHE failed for read test, continuing anyway";
            }
        }
    }
#elif defined(Q_OS_LINUX)
    
    posix_fadvise(file.handle(), 0, 0, POSIX_FADV_DONTNEED);
#endif
    
    QByteArray buffer(BLOCK_SIZE, 0);
    
    QElapsedTimer timer;
    QElapsedTimer updateTimer;
    timer.start();
    updateTimer.start();
    
    qint64 read = 0;
    qint64 lastUpdateRead = 0;
    
    while (read < size) {
        checkPause();
        
        if (m_cancelled.loadAcquire()) {
            file.close();
            return 0.0;
        }
        
        const qint64 toRead = qMin(BLOCK_SIZE, size - read);
        qint64 result = file.read(buffer.data(), toRead);
        if (result < 0) {
            emit errorOccurred(tr("Read error: %1").arg(file.errorString()));
            file.close();
            return 0.0;
        }
        if (result == 0) {
            emit errorOccurred(tr("Unexpected end of test file: read %1 of %2 bytes")
                .arg(read).arg(size));
            file.close();
            return 0.0;
        }
        read += result;
        
        if (updateTimer.elapsed() >= 500) {
            qint64 deltaBytes = read - lastUpdateRead;
            double deltaTime = updateTimer.elapsed() / 1000.0;
            double currentSpeed = (deltaBytes / (1024.0 * 1024.0)) / deltaTime;
            emit readSpeedUpdated(currentSpeed);
            
            lastUpdateRead = read;
            updateTimer.restart();
        }
        
        int progress = static_cast<int>((read * 100) / size);
        emit readProgressUpdated(progress);
    }
    
    file.close();
    
    qint64 elapsed = timer.elapsed();
    if (elapsed <= 0) elapsed = 1;
    
    double finalSpeed = (static_cast<double>(read) / (1024 * 1024)) / (elapsed / 1000.0);
    emit readSpeedUpdated(finalSpeed);
    
    return finalSpeed;
#endif
}

