/*
 * DataClonePro - Task Implementation
 * Copyright (C) 2026
 */

#include "task.h"
#include "filecopier.h"
#include "reportgenerator.h"
#include "copyspeedcalculator.h"
#include <QStorageInfo>
#include "hardwarefingerprint.h"
#include "models/dbmodels.h"
#include <QElapsedTimer>
#include <QThread>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QtConcurrent>
#include <QHash>
#include <QSet>
#include <QPointer>
#include <QMessageBox>
#include <QCoreApplication>
#include <QTimer>
#include <cmath>
#include <limits>
#include <QTimeZone>
#include "utils/diskutils.h"

Task::Task(const TaskConfig& config, QObject *parent)
    : QObject(parent)
    , m_id(HardwareFingerprint::instance().generateTaskId())
    , m_config(config)
    , m_currentPhase(Phase::Copy)
    , m_progress(0.0)
    , m_createTime(QDateTime::currentDateTime())
{
    m_result.taskId = m_id;
    m_result.taskName = config.taskName;
    m_result.sourcePath = config.sourcePath;
    m_result.destinationPaths = config.destinationPaths;
    m_result.checksumAlgorithm = config.checksumAlgorithm;
}

Task::Task(const TaskConfig& config, const QString& taskId, QObject *parent)
    : QObject(parent)
    , m_id(taskId)
    , m_config(config)
    , m_currentPhase(Phase::Copy)
    , m_progress(0.0)
    , m_createTime(QDateTime::currentDateTime())
{
    m_result.taskId = m_id;
    m_result.taskName = config.taskName;
    m_result.sourcePath = config.sourcePath;
    m_result.destinationPaths = config.destinationPaths;
    m_result.checksumAlgorithm = config.checksumAlgorithm;
}

Task::~Task()
{
    m_shuttingDown.store(true);
    m_scanCancelled.storeRelease(1);

    if (m_scanFuture.isRunning()) {
        QElapsedTimer timer;
        timer.start();
        while (m_scanFuture.isRunning() && timer.elapsed() < 1000) {
            QThread::msleep(50);
        }
        if (m_scanFuture.isRunning()) {
            qWarning() << "Task::~Task: Scan future did not finish within 1s";
        }
    }

    releaseCopierSafely(6000);
}

void Task::releaseCopierSafely(int timeoutMs)
{
    if (!m_copier) {
        return;
    }

    
    
    disconnect(m_copier.get(), nullptr, this, nullptr);
    m_copier->cancel();
    m_copier->waitForFinished(timeoutMs);

    if (!m_copier->isRunning()) {
        m_copier.reset();
        return;
    }

    
    
    
    qWarning() << "Task: copy thread still running after" << timeoutMs
               << "ms, keeping FileCopier alive to avoid use-after-free";
    FileCopier *orphan = m_copier.release();
    
    orphan->markAbandoned();
    orphan->setParent(nullptr);
    m_retiredCopier = orphan;
    auto* cleanupTimer = new QTimer(orphan);
    QObject::connect(cleanupTimer, &QTimer::timeout, orphan, [orphan, cleanupTimer]() {
        if (orphan->isRunning()) return;
        cleanupTimer->stop();
        orphan->deleteLater();
    });
    cleanupTimer->start(250);
}

void Task::start()
{
    Status curStatus = m_status.load(std::memory_order_relaxed);
    
    if (curStatus != Status::Pending &&
        curStatus != Status::Failed &&
        curStatus != Status::Waiting &&
        curStatus != Status::Scanning) {
        return;
    }

    if (m_retiredCopier) {
        if (m_retiredCopier->isRunning()) {
            m_result.errorMessage = tr("The previous copy is still stopping. Please retry after it finishes.");
            setStatus(Status::Failed);
            qWarning() << "Task: Refusing to overlap a retired copy worker:" << m_id;
            return;
        }
        m_retiredCopier.clear();
    }

    
    
    const bool hasPreviousRun = m_copier != nullptr ||
        m_result.startTime.isValid() || m_result.endTime.isValid() ||
        m_result.totalFiles != 0 || m_result.successFiles != 0 ||
        m_result.failedFiles != 0 || m_result.skippedFiles != 0 ||
        m_result.totalBytes != 0 || m_result.copiedBytes != 0 ||
        m_result.avgSpeedMBps != 0.0 || !m_result.fileResults.isEmpty() ||
        !m_result.errorMessage.isEmpty() || m_timeInfo.hasStarted() ||
        m_timeInfo.hasEnded() || m_timeInfo.estimatedEndTime.isValid() ||
        !m_subTaskTimeInfo.isEmpty() || !m_historyFileRecords.isEmpty() ||
        m_progress.load(std::memory_order_relaxed) != 0.0;
    const bool needsRestartCleanup = hasPreviousRun ||
        curStatus == Status::Failed || curStatus == Status::Waiting;

    
    ++m_copyGeneration;
    m_stopRequested.store(false, std::memory_order_release);
    m_completionEmitted = false;

    
    if (curStatus == Status::Scanning) {
        cancelScanning();
    } else if (curStatus == Status::Pending && m_scanFuture.isRunning()) {
        
        
        
        
        
        m_scanCancelled.storeRelease(1);
        m_scanSkipCompletion.storeRelease(1);
        QElapsedTimer timer;
        timer.start();
        while (m_scanFuture.isRunning() && timer.elapsed() < 5000) {
            QThread::msleep(50);
        }
        if (m_scanFuture.isRunning()) {
            qWarning() << "Task: scan thread still running when starting from Pending (queued-while-scanning)";
        }
        m_scannedFiles.clear();
        m_scannedTotalBytes = 0;
        m_scanCompleted.store(false, std::memory_order_release);
    }

    if (needsRestartCleanup) {
        m_progress.store(0.0, std::memory_order_relaxed);
        releaseCopierSafely(8000);
        
        if (m_retiredCopier) {
            if (m_retiredCopier->isRunning()) {
                m_result.errorMessage = tr("The previous copy is still stopping. Please retry after it finishes.");
                setStatus(Status::Failed);
                qWarning() << "Task: Refusing to overlap a copier retired during restart cleanup:" << m_id;
                return;
            }
            m_retiredCopier.clear();
        }

        if (m_scanFuture.isRunning()) {
            m_scanCancelled.storeRelease(1);
            m_scanSkipCompletion.storeRelease(1);
            QElapsedTimer timer;
            timer.start();
            while (m_scanFuture.isRunning() && timer.elapsed() < 5000) {
                QThread::msleep(50);
            }
            if (m_scanFuture.isRunning()) {
                qWarning() << "Task: scan thread still running when restarting from"
                           << static_cast<int>(curStatus) << "state";
            }
        }

        m_scannedFiles.clear();
        m_scannedTotalBytes = 0;
        m_scanCompleted.store(false, std::memory_order_release);
        m_historyFileRecords.clear();

        m_result.errorMessage.clear();
        m_result.totalFiles = 0;
        m_result.successFiles = 0;
        m_result.failedFiles = 0;
        m_result.skippedFiles = 0;
        m_result.copiedBytes = 0;
        m_result.totalBytes = 0;
        m_result.fileResults.clear();

        resetTimeInfoForRestart();
    }
    
    
    
    
    m_result.startTime = QDateTime::currentDateTime();
    setStatus(Status::Running);

    if (m_config.enableCopyPhase) {
        startCopyPhase();
    } else {
        
        m_progress.store(100.0, std::memory_order_relaxed);
        emit progressUpdated(m_progress.load(std::memory_order_relaxed));
        if (!m_timeInfo.hasStarted()) {
            m_timeInfo.startTime = m_result.startTime;
        }
        m_result.endTime = QDateTime::currentDateTime();
        m_timeInfo.endTime = m_result.endTime;
        if (m_timeInfo.hasStarted()) {
            m_timeInfo.actualDurationMs = m_timeInfo.startTime.msecsTo(m_timeInfo.endTime);
        }
        setStatus(Status::Completed);
        emit completed(true);
    }
}

void Task::pause()
{
    if (m_status.load(std::memory_order_relaxed) != Status::Running) {
        return;
    }
    
    setStatus(Status::Paused);
    
    if (m_copier) {
        m_copier->pause();
    }
}

void Task::resume()
{
    if (m_status.load(std::memory_order_relaxed) != Status::Paused) {
        return;
    }

    
    
    
    if (!m_copier) {
        qWarning() << "Task::resume: Paused task has no copier, resetting to Pending for restart";
        setStatus(Status::Pending);
        return;
    }

    setStatus(Status::Running);

    m_copier->resume();
}

void Task::stop()
{
    stopInternal(true, hasRunningWorkers());
}

void Task::finishStopAfterWorker(bool hadRunningWorkers)
{
    stopInternal(false, hadRunningWorkers);
}

void Task::stopInternal(bool waitForWorkers, bool hadRunningWorkers)
{
    m_stopRequested.store(true, std::memory_order_release);
    Status curStatus = m_status.load(std::memory_order_relaxed);
    
    
    
    if (curStatus != Status::Running &&
        curStatus != Status::Paused &&
        curStatus != Status::Scanning &&
        curStatus != Status::Waiting &&
        curStatus != Status::Pending) {
        return;
    }

    
    
    const bool queuedWithExecution = (curStatus == Status::Pending || curStatus == Status::Waiting) &&
        (hadRunningWorkers || hasRunningWorkers() ||
         (curStatus == Status::Waiting &&
          (m_previousStatus == Status::Running || m_previousStatus == Status::Paused ||
           m_previousStatus == Status::Scanning)));
    if ((curStatus == Status::Pending || curStatus == Status::Waiting) && !queuedWithExecution) {
        setStatus(Status::Failed);
        return;
    }

    if (waitForWorkers) {
        
        requestStopFromWorker();
    }
    if (m_copier && !m_completionEmitted && (curStatus == Status::Running || curStatus == Status::Paused || queuedWithExecution)) {
        
        
        aggregateResultFromCopier();
    }

    
    
    
    {
        QDateTime stopEndTime = QDateTime::currentDateTime();
        for (int i = 0; i < m_config.destinationPaths.size(); ++i) {
            QString subTaskId = QString::number(i);
            auto it = m_subTaskTimeInfo.find(subTaskId);
            if (it != m_subTaskTimeInfo.end() && it->timeInfo.hasStarted() && !it->timeInfo.hasEnded()) {
                it->timeInfo.endTime = stopEndTime;
                it->timeInfo.actualDurationMs = it->timeInfo.startTime.msecsTo(stopEndTime);
            }
        }
    }

    
    m_result.endTime = QDateTime::currentDateTime();
    m_timeInfo.endTime = m_result.endTime;
    if (m_timeInfo.hasStarted()) {
        m_timeInfo.actualDurationMs = m_timeInfo.startTime.msecsTo(m_timeInfo.endTime);
    }
    
    setStatus(Status::Failed);
    
    
    if (m_completionEmitted) {
        return;
    }
    m_completionEmitted = true;
    emit completed(false);
}

void Task::markStopRequested()
{
    m_stopRequested.store(true, std::memory_order_release);
    m_scanCancelled.storeRelease(1);
    m_scanSkipCompletion.storeRelease(1);

    
    
    if (m_copier) {
        m_copier->cancel();
    }
}

void Task::clearStopRequested()
{
    m_stopRequested.store(false, std::memory_order_release);
}

bool Task::requestStopFromWorker(int copierTimeoutMs, int scanTimeoutMs)
{
    const Status curStatus = m_status.load(std::memory_order_relaxed);
    const bool stopRequested = m_stopRequested.load(std::memory_order_acquire);

    
    
    if (m_copier && (stopRequested || curStatus == Status::Running || curStatus == Status::Paused)) {
        m_copier->cancel();
        m_copier->waitForFinished(copierTimeoutMs);
    }

    if (curStatus == Status::Scanning || (stopRequested && m_scanFuture.isRunning())) {
        m_scanCancelled.storeRelease(1);
        m_scanSkipCompletion.storeRelease(1);
        if (m_scanFuture.isRunning()) {
            QElapsedTimer timer;
            timer.start();
            while (m_scanFuture.isRunning() && timer.elapsed() < scanTimeoutMs) {
                QThread::msleep(10);
            }
            if (m_scanFuture.isRunning()) {
                qWarning() << "Task: scan thread did not finish within" << scanTimeoutMs << "ms timeout";
            }
        }
    }

    return !hasRunningWorkers();
}

bool Task::stopAndWait(int timeoutMs)
{
    const bool hadRunningWorkers = hasRunningWorkers();
    markStopRequested();
    const bool workersStopped = requestStopFromWorker(timeoutMs, timeoutMs);
    finishStopAfterWorker(hadRunningWorkers);
    return workersStopped && !hasRunningWorkers();
}

bool Task::hasRunningWorkers() const
{
    return (m_copier && m_copier->isRunning()) || m_scanFuture.isRunning();
}

void Task::cancelCopier()
{
    if (m_copier) {
        m_copier->cancel();
        
        
        
        aggregateResultFromCopier();
    }
    
    
    const bool previewScanOnly = m_status.load(std::memory_order_relaxed) == Status::Scanning &&
        !m_copier && m_scanFuture.isRunning() && !m_result.startTime.isValid();
    
    
    
    const bool waitingPreviewOnly = m_status.load(std::memory_order_relaxed) == Status::Waiting &&
        m_previousStatus == Status::Scanning && !m_copier && !m_result.startTime.isValid();
    if (m_status.load(std::memory_order_relaxed) == Status::Scanning) {
        cancelScanning();
    } else if (waitingPreviewOnly && m_scanFuture.isRunning()) {
        
        m_scanCancelled.storeRelease(1);
        m_scanSkipCompletion.storeRelease(1);
    }
    m_shuttingDown.store(true);

    Status cur = m_status.load(std::memory_order_relaxed);
    if (previewScanOnly || waitingPreviewOnly) {
        setStatus(Status::Pending);
        return;
    }
    
    
    
    const bool waitingWithExecution = cur == Status::Waiting &&
        (m_copier != nullptr || m_previousStatus == Status::Running ||
         m_previousStatus == Status::Paused || m_previousStatus == Status::Scanning);
    if (cur == Status::Running || cur == Status::Paused || cur == Status::Scanning || waitingWithExecution) {
        if (m_copier) aggregateResultFromCopier();
        m_result.endTime = QDateTime::currentDateTime();
        m_timeInfo.endTime = m_result.endTime;
        if (m_timeInfo.hasStarted()) {
            m_timeInfo.actualDurationMs = m_timeInfo.startTime.msecsTo(m_timeInfo.endTime);
        }
        setStatus(Status::Failed);
        emit completed(false);
    }
}

QString Task::getId() const
{
    return m_id;
}

QString Task::getName() const
{
    return m_config.taskName;
}

Task::Status Task::getStatus() const
{
    return m_status.load(std::memory_order_relaxed);
}

Task::Phase Task::getCurrentPhase() const
{
    return m_currentPhase;
}

double Task::getProgress() const
{
    return m_progress.load(std::memory_order_relaxed);
}

QList<FileProgress> Task::getFileList() const
{
    if (m_copier) {
        return m_copier->getFileProgressList();
    }
    return QList<FileProgress>();
}

QList<SubTaskProgress> Task::getSubTasks() const
{
    Q_ASSERT(QThread::currentThread() == QCoreApplication::instance()->thread());
    QList<SubTaskProgress> subTasks;
    
    
    if (m_config.enableCopyPhase) {
        int numDests = m_config.destinationPaths.size();
        
        for (int i = 0; i < numDests; ++i) {
            SubTaskProgress st;
            st.type = SubTaskType::Copy;
            st.name = tr("Clone %1").arg(i + 1);
            st.destinationPath = m_config.destinationPaths[i];
            st.checksumType = m_config.checksumAlgorithm;
            
            
            if (m_copier) {
                
                st.copyFiles = m_copier->getFileProgressListForDest(i);
            } else if (!m_historyFileRecords.isEmpty()) {
                
                
                
                
                const auto ownerOf = [this, numDests](const FileProgress& fp) -> int {
                    if (!fp.destinationPath.isEmpty()) {
                        const QString path = QDir::cleanPath(fp.destinationPath);
                        for (int d = 0; d < numDests; ++d) {
                            const QString base = QDir::cleanPath(m_config.destinationPaths[d]);
                            if (path.compare(base, Qt::CaseInsensitive) == 0 ||
                                path.startsWith(base + QLatin1Char('/'), Qt::CaseInsensitive)) {
                                return d;
                            }
                        }
                    }
                    return (fp.destIndex >= 0 && fp.destIndex < numDests) ? fp.destIndex : -1;
                };
                for (const FileProgress& fp : m_historyFileRecords) {
                    if (ownerOf(fp) == i) {
                        st.copyFiles.append(fp);
                    }
                }
                
                if (st.copyFiles.isEmpty() && numDests == 1) {
                    st.copyFiles = m_historyFileRecords;
                }
            }
            
            
            
            
            st.completedFileCount = 0;
            st.completedTotalSize = 0;
            
            if (!st.copyFiles.isEmpty()) {
                
                for (const FileProgress& fp : st.copyFiles) {
                    if (fp.status == FileStatus::Completed || fp.status == FileStatus::Skipped) {
                        st.completedFileCount++;
                        st.completedTotalSize += fp.size;
                    }
                }
            } else if (!m_copier && m_result.totalFiles > 0) {
                
                
                st.completedFileCount = (m_result.successFiles + m_result.skippedFiles) / numDests;
                st.completedTotalSize = m_result.copiedBytes / numDests;
            }
            
            
            QString subTaskId = QString::number(i);
            if (m_subTaskTimeInfo.contains(subTaskId)) {
                st.timeInfo = m_subTaskTimeInfo[subTaskId].timeInfo;
            }
            
            
            subTasks.append(st);
        }
    }
    
    return subTasks;
}

TaskConfig Task::getConfig() const
{
    return m_config;
}

QDateTime Task::getCreateTime() const
{
    return m_createTime;
}

void Task::setCreateTime(const QDateTime& createTime)
{
    m_createTime = createTime;
}

void Task::setName(const QString& name)
{
    m_config.taskName = name;
    
    m_result.taskName = name;
}

void Task::setConfig(const TaskConfig& config)
{
    m_config = config;
    
    
    m_result.taskName = config.taskName;
    m_result.sourcePath = config.sourcePath;
    m_result.destinationPaths = config.destinationPaths;
    m_result.checksumAlgorithm = config.checksumAlgorithm;
}

TaskResult Task::getResult() const
{
    return m_result;
}

TaskTimeInfo Task::getTimeInfo() const
{
    return m_timeInfo;
}

QList<SubTaskTimeInfo> Task::getSubTaskTimeInfo() const
{
    Q_ASSERT(QThread::currentThread() == QCoreApplication::instance()->thread());
    return m_subTaskTimeInfo.values();
}

QString Task::getHistoryStatusString() const
{
    switch (m_status.load(std::memory_order_relaxed)) {
        case Status::Completed:
            return tr("Completed");
        case Status::Failed:
            return tr("Incomplete");
        default:
            
            
            return tr("Incomplete");
    }
}

bool Task::isIncomplete() const
{
    return m_status.load(std::memory_order_relaxed) == Status::Failed;
}

bool Task::canRestart() const
{
    
    return isIncomplete();
}

bool Task::validatePathsForRestart() const
{
    if (!QFileInfo::exists(m_config.sourcePath)) {
        return false;
    }
    
    for (const QString& destPath : m_config.destinationPaths) {
        QStorageInfo storage(destPath);
        storage.refresh();
        if (!storage.isValid() || !storage.isReady()) {
            return false;
        }
    }
    
    return true;
}

QString Task::getRestartValidationError() const
{
    QStringList missingPaths;
    
    if (!QFileInfo::exists(m_config.sourcePath)) {
        missingPaths.append(tr("Source: %1").arg(m_config.sourcePath));
    }
    
    for (const QString& destPath : m_config.destinationPaths) {
        QStorageInfo storage(destPath);
        storage.refresh();
        if (!storage.isValid() || !storage.isReady()) {
            QString displayName = storage.isValid() ? storage.rootPath() : destPath;
            missingPaths.append(tr("Destination drive: %1").arg(displayName));
        }
    }
    
    if (missingPaths.isEmpty()) {
        return QString();
    }
    
    return tr("The following paths do not exist:\n\n%1\n\n"
              "Please verify the paths and try again.")
              .arg(missingPaths.join("\n"));
}

QString Task::statusToString(Status status)
{
    switch (status) {
        case Status::Pending: return tr("Pending");
        case Status::Scanning: return tr("Scanning");
        case Status::Running: return tr("Running");
        case Status::Paused: return tr("Paused");
        case Status::Completed: return tr("Completed");
        case Status::Failed: return tr("Failed");
        case Status::Waiting: return tr("Waiting");
        default: return tr("Unknown");
    }
}

void Task::onCopyProgressUpdated(qint64 bytesCopied, qint64 totalBytes)
{
    if (totalBytes > 0) {
        
        double copyProgress = static_cast<double>(bytesCopied) / totalBytes * 100.0;
        m_progress.store(copyProgress, std::memory_order_relaxed);
        emit progressUpdated(m_progress.load(std::memory_order_relaxed));
    }
}

void Task::aggregateResultFromCopier()
{
	
	
	
	if (!m_copier) return;

	int numDests = m_config.destinationPaths.size();
	m_result.totalFiles = 0;
	m_result.successFiles = 0;
	m_result.failedFiles = 0;
	m_result.skippedFiles = 0;
	m_result.copiedBytes = 0;
	m_result.totalBytes = 0;
	m_result.fileResults.clear();

	for (int d = 0; d < numDests; ++d) {
		auto fileList = m_copier->getFileProgressListForDest(d);
		m_result.totalFiles += fileList.size();

		for (const auto& fp : fileList) {
			if (fp.status == FileStatus::Completed) {
				m_result.successFiles++;
			} else if (fp.status == FileStatus::Failed) {
				m_result.failedFiles++;
			} else if (fp.status == FileStatus::Skipped) {
				m_result.skippedFiles++;
			}
			m_result.copiedBytes += fp.bytesCopied;
			m_result.totalBytes += fp.size;
		}
	}

	auto fileList0 = m_copier->getFileProgressListForDest(0);
	for (const auto& fp : fileList0) {
		FileResult fr;
		QString relPath = fp.filePath;
		QString srcBase = QDir::cleanPath(m_result.sourcePath);
		QString cleanFilePath = QDir::cleanPath(fp.filePath);
		if (cleanFilePath.startsWith(srcBase)) {
			relPath = cleanFilePath.mid(srcBase.length());
			if (relPath.startsWith('/') || relPath.startsWith('\\'))
				relPath = relPath.mid(1);
		}
		fr.fileName = relPath;
		fr.sourcePath = fp.filePath;
		fr.destinationPath = "";
		fr.size = fp.size;
		fr.checksum = fp.checksum;
		fr.verified = (fp.status == FileStatus::Completed);
		fr.skipped = (fp.status == FileStatus::Skipped);
		
		
		if (fp.status == FileStatus::Failed) {
			fr.errorMessage = fp.errorMessage.isEmpty() ? tr("Copy failed") : fp.errorMessage;
		} else if (fp.status == FileStatus::Skipped) {
			fr.errorMessage = fp.errorMessage.isEmpty() ? tr("Skipped") : fp.errorMessage;
		}
		m_result.fileResults.append(fr);
	}
}

void Task::onCopyCompleted(bool success)
{
    
    
    
    
    
    Status curStatus = m_status.load(std::memory_order_relaxed);
    if (curStatus == Status::Failed || m_stopRequested.load(std::memory_order_acquire)) {
        qDebug() << "Task: Ignoring onCopyCompleted callback - task was already stopped";
        return;
    }
    
    QDateTime endTime = QDateTime::currentDateTime();
    
    
    
    for (int i = 0; i < m_config.destinationPaths.size(); ++i) {
        QString subTaskId = QString::number(i);
        auto it = m_subTaskTimeInfo.find(subTaskId);
        if (it != m_subTaskTimeInfo.end() && it->timeInfo.hasStarted() && !it->timeInfo.hasEnded()) {
            it->timeInfo.endTime = endTime;
            it->timeInfo.actualDurationMs = it->timeInfo.startTime.msecsTo(endTime);
        }
    }
    
    if (!success) {
        
        
        
        
        aggregateResultFromCopier();
        setStatus(Status::Failed);
        m_result.endTime = endTime;
        m_timeInfo.endTime = endTime;
        if (m_timeInfo.hasStarted()) {
            m_timeInfo.actualDurationMs = m_timeInfo.startTime.msecsTo(m_timeInfo.endTime);
        }
        if (m_copier && !m_copier->scanError().isEmpty()) {
            m_result.errorMessage = m_copier->scanError();
        } else if (m_result.errorMessage.isEmpty()) {
            if (m_copier) {
                int numDests = m_config.destinationPaths.size();
                int totalFailed = 0;
                int totalSkipped = 0;
                for (int d = 0; d < numDests; ++d) {
                    auto fileList = m_copier->getFileProgressListForDest(d);
                    for (const auto& fp : fileList) {
                        if (fp.status == FileStatus::Failed) totalFailed++;
                        else if (fp.status == FileStatus::Skipped) totalSkipped++;
                    }
                }
                QStringList errorParts;
                if (totalFailed > 0) {
                    errorParts.append(tr("%1 file(s) failed to copy").arg(totalFailed));
                }
                if (totalSkipped > 0) {
                    errorParts.append(tr("%1 file(s) skipped").arg(totalSkipped));
                }
                if (!errorParts.isEmpty()) {
                    m_result.errorMessage = errorParts.join(", ");
                }
            }
            if (m_result.errorMessage.isEmpty()) {
                m_result.errorMessage = tr("Task failed");
            }
        }
        generateReports();
        emit completed(false);
        return;
    }
    
    
    
    aggregateResultFromCopier();

    
    
    
    
    
    m_progress.store(100.0, std::memory_order_relaxed);
    emit progressUpdated(m_progress.load(std::memory_order_relaxed));
    setStatus(Status::Completed);
    m_result.endTime = endTime;
    m_timeInfo.endTime = endTime;
    if (m_timeInfo.hasStarted()) {
        m_timeInfo.actualDurationMs = m_timeInfo.startTime.msecsTo(m_timeInfo.endTime);
    }
    
    if (m_timeInfo.actualDurationMs > 0 && m_result.copiedBytes > 0) {
        m_result.avgSpeedMBps = static_cast<double>(m_result.copiedBytes) * 1000.0
            / static_cast<double>(m_timeInfo.actualDurationMs) / (1024.0 * 1024.0);
        m_timeInfo.avgSpeedMBps = m_result.avgSpeedMBps;
    }
    
    for (auto it = m_subTaskTimeInfo.begin(); it != m_subTaskTimeInfo.end(); ++it) {
        SubTaskTimeInfo& info = it.value();
        if (info.timeInfo.actualDurationMs > 0 && info.copiedBytes > 0) {
            info.timeInfo.avgSpeedMBps = static_cast<double>(info.copiedBytes) * 1000.0
                / static_cast<double>(info.timeInfo.actualDurationMs) / (1024.0 * 1024.0);
        }
    }
    
    generateReports();
    emit completed(true);
}

void Task::onSubTaskProgressUpdated(int destIndex, qint64 bytesCopied, qint64 totalBytes, double smoothedSpeedMBps)
{
    QString subTaskId = QString::number(destIndex);
    
    
    SubTaskTimeInfo& subTaskInfo = m_subTaskTimeInfo[subTaskId];
    subTaskInfo.subTaskId = subTaskId;
    subTaskInfo.totalBytes = totalBytes;
    subTaskInfo.copiedBytes = bytesCopied;
    
    
    if (!subTaskInfo.timeInfo.hasStarted()) {
        subTaskInfo.timeInfo.startTime = QDateTime::currentDateTime();
    }
    
    
    subTaskInfo.timeInfo.currentSpeedMBps = smoothedSpeedMBps;
    
    
    if (bytesCopied >= totalBytes && totalBytes > 0) {
        
        if (!subTaskInfo.timeInfo.hasEnded()) {
            subTaskInfo.timeInfo.endTime = QDateTime::currentDateTime();
            
            if (subTaskInfo.timeInfo.hasStarted()) {
                subTaskInfo.timeInfo.actualDurationMs =
                    subTaskInfo.timeInfo.startTime.msecsTo(subTaskInfo.timeInfo.endTime);
            }
            
            
            
            if (subTaskInfo.timeInfo.actualDurationMs > 0 && bytesCopied > 0) {
                subTaskInfo.timeInfo.avgSpeedMBps = static_cast<double>(bytesCopied) * 1000.0
                    / static_cast<double>(subTaskInfo.timeInfo.actualDurationMs) / (1024.0 * 1024.0);
            }
        }
    } else {
        
        
        
        if (subTaskInfo.timeInfo.hasEnded()) {
            subTaskInfo.timeInfo.endTime = QDateTime();
            subTaskInfo.timeInfo.actualDurationMs = 0;
        }
        
        qint64 remainingBytes = totalBytes - bytesCopied;
        
        if (smoothedSpeedMBps > 0 && remainingBytes > 0) {
            
            
            double bytesPerMs = smoothedSpeedMBps * 1024.0 * 1024.0 / 1000.0;
            const double remainingMsD = (bytesPerMs > 0.0 && std::isfinite(bytesPerMs))
                ? (static_cast<double>(remainingBytes) / bytesPerMs) : 0.0;
            qint64 remainingMs = 0;
            if (std::isfinite(remainingMsD) && remainingMsD > 0.0) {
                const double maxMsD = static_cast<double>((std::numeric_limits<qint64>::max)());
                remainingMs = remainingMsD >= maxMsD ? (std::numeric_limits<qint64>::max)()
                                                     : static_cast<qint64>(remainingMsD);
            }
            
            
            const QDateTime nowEta = QDateTime::currentDateTime();
            const QDateTime maxIsoEta(QDate(9999, 12, 31), QTime(23, 59, 59), nowEta.timeZone());
            qint64 maxDeltaEtaMs = nowEta.msecsTo(maxIsoEta);
            if (maxDeltaEtaMs < 0) maxDeltaEtaMs = 0;
            subTaskInfo.timeInfo.estimatedEndTime = nowEta.addMSecs(qMin(remainingMs, maxDeltaEtaMs));
            
            
            if (subTaskInfo.timeInfo.hasStarted()) {
                subTaskInfo.timeInfo.estimatedDurationMs = 
                    subTaskInfo.timeInfo.startTime.msecsTo(subTaskInfo.timeInfo.estimatedEndTime);
            }
        }
    }
    
    
    aggregateSubTaskTiming();
}

void Task::resetTimeInfoForRestart()
{
    
    
    
    
    
    
    m_timeInfo = TaskTimeInfo();
    m_subTaskTimeInfo.clear();
    m_result.startTime = QDateTime();
    m_result.endTime = QDateTime();
    m_result.avgSpeedMBps = 0.0;
}

void Task::startCopyPhase()
{
    m_currentPhase = Phase::Copy;
    
    
    m_timeInfo.startTime = QDateTime::currentDateTime();
    
    CopyConfig copyConfig;
    copyConfig.sourcePath = m_config.sourcePath;
    copyConfig.destinationPaths = m_config.destinationPaths;
    copyConfig.checksumAlgorithm = m_config.checksumAlgorithm;
    copyConfig.skipIdenticalFiles = m_config.skipIdenticalFiles;
    copyConfig.parallelCopy = m_config.parallelCopy;
    
    m_copier = std::make_unique<FileCopier>(copyConfig, this);
    const quint64 generation = m_copyGeneration;
    
    
    if (hasScannedFiles()) {
        m_copier->setPreScannedFiles(m_scannedFiles, m_scannedTotalBytes);
        
        
        
        
        
        if (!m_scanCompleted.load(std::memory_order_acquire)) {
            qDebug() << "Task::startCopyPhase: Scanning was not completed. Enabling continue-scanning mode."
                     << m_scannedFiles.size() << "pre-scanned files will be copied first,"
                     << "then remaining files will be scanned and copied.";
        } else {
            qDebug() << "Task::startCopyPhase: Using completed pre-scan snapshot with"
                     << m_scannedFiles.size() << "files; continue-scanning appends files added since the scan.";
        }
        m_copier->setContinueScanning(true);
    }
    
    
    
    connect(m_copier.get(), &FileCopier::progressUpdated, this,
            [this, generation](qint64 bytesCopied, qint64 totalBytes) {
        if (generation != m_copyGeneration) return;
        onCopyProgressUpdated(bytesCopied, totalBytes);
    }, Qt::QueuedConnection);
    connect(m_copier.get(), &FileCopier::completed, this,
            [this, generation](bool success) {
        if (generation != m_copyGeneration) return;
        onCopyCompleted(success);
    }, Qt::QueuedConnection);
    
    
    connect(m_copier.get(), &FileCopier::subTaskProgressUpdated, this,
            [this, generation](int destIndex, qint64 bytesCopied, qint64 totalBytes,
                               double smoothedSpeedMBps) {
        if (generation != m_copyGeneration) return;
        onSubTaskProgressUpdated(destIndex, bytesCopied, totalBytes, smoothedSpeedMBps);
    }, Qt::QueuedConnection);
    
    m_copier->start();
}

void Task::generateReports()
{
    
    
    bool isMhlCompatible = (m_config.checksumAlgorithm == ChecksumAlgorithm::MD5 ||
                            m_config.checksumAlgorithm == ChecksumAlgorithm::XXH64 ||
                            m_config.checksumAlgorithm == ChecksumAlgorithm::XXH3 ||
                            m_config.checksumAlgorithm == ChecksumAlgorithm::XXH128);

    QString incompatibleAlgoName;
    if (!isMhlCompatible) {
        switch (m_config.checksumAlgorithm) {
            case ChecksumAlgorithm::BLAKE3:  incompatibleAlgoName = "BLAKE3"; break;
            case ChecksumAlgorithm::SHA256:  incompatibleAlgoName = "SHA-256"; break;
            case ChecksumAlgorithm::FileSize: incompatibleAlgoName = "FileSize"; break;
            default: incompatibleAlgoName = "Unknown"; break;
        }
    }

    
    struct ReportJob {
        TaskResult result;
        QString destPath;
        QString htmlPath;
        QString mhlPath;
        QString txtPath;
    };
    QList<ReportJob> jobs;

    for (int i = 0; i < m_config.destinationPaths.size(); ++i) {
        const QString& destPath = m_config.destinationPaths[i];
        if (destPath.isEmpty()) continue;

        
        
        
        const QString reportSourcePath =
            !m_config.sourcePath.isEmpty() ? m_config.sourcePath : m_result.sourcePath;
        if (FileCopier::pathOverlapsSource(reportSourcePath, destPath)) {
            qWarning() << "Task: Skip report for destination (overlaps source):" << destPath;
            m_lastErrorKind.store(static_cast<int>(ErrorKind::Report), std::memory_order_relaxed);
            emit errorOccurred(tr("Report skipped, destination overlaps the source directory: %1").arg(destPath));
            continue;
        }

        ReportJob job;
        job.destPath = destPath;

        
        
        
        
        
        TaskResult perDestResult = m_result;
        if (m_copier && i > 0) {
            QList<FileResult> destResults;
            auto fileListI = m_copier->getFileProgressListForDest(i);
            destResults.reserve(fileListI.size());
            QString srcBase = QDir::cleanPath(m_result.sourcePath);
            for (const auto& fp : fileListI) {
                FileResult fr;
                QString relPath = fp.filePath;
                QString cleanFilePath = QDir::cleanPath(fp.filePath);
                if (cleanFilePath.startsWith(srcBase)) {
                    relPath = cleanFilePath.mid(srcBase.length());
                    if (relPath.startsWith('/') || relPath.startsWith('\\'))
                        relPath = relPath.mid(1);
                }
                fr.fileName = relPath;
                fr.sourcePath = fp.filePath;
                fr.destinationPath = "";
                fr.size = fp.size;
                fr.checksum = fp.checksum;
                fr.verified = (fp.status == FileStatus::Completed);
                fr.skipped = (fp.status == FileStatus::Skipped);
                if (fp.status == FileStatus::Failed) {
                    fr.errorMessage = fp.errorMessage.isEmpty() ? tr("Copy failed") : fp.errorMessage;
                } else if (fp.status == FileStatus::Skipped) {
                    fr.errorMessage = fp.errorMessage.isEmpty() ? tr("Skipped") : fp.errorMessage;
                }
                destResults.append(fr);
            }
            perDestResult.fileResults = std::move(destResults);
        }
        job.result = perDestResult;

        QString subTaskId = QString::number(i);
        QDateTime endTime;
        if (m_subTaskTimeInfo.contains(subTaskId) && m_subTaskTimeInfo[subTaskId].timeInfo.hasEnded()) {
            endTime = m_subTaskTimeInfo[subTaskId].timeInfo.endTime;
        } else {
            endTime = m_timeInfo.hasEnded() ? m_timeInfo.endTime : QDateTime::currentDateTime();
        }

        QString timeStr = endTime.toString("yyyy-MM-dd_hhmmss");
        QString fileName = QString("%1_%2").arg(i + 1).arg(timeStr);
        QString basePath = QDir::cleanPath(QDir(destPath).filePath(fileName));

        
        
        
        
        auto tryReserveBase = [&](const QString& candidateBase) {
            const QStringList targets = isMhlCompatible
                ? QStringList{ candidateBase + QStringLiteral(".html"), candidateBase + QStringLiteral(".mhl") }
                : QStringList{ candidateBase + QStringLiteral(".html"),
                               candidateBase + QStringLiteral("_") + incompatibleAlgoName + QStringLiteral(".txt") };
            QStringList created;
            for (const QString& target : targets) {
                QFile placeholder(target);
                if (!placeholder.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
                    for (const QString& done : created) QFile::remove(done);
                    return false;
                }
                placeholder.close();
                created.append(target);
            }
            return true;
        };

        QString chosenBase;
        for (int suffix = 1; suffix <= 100 && chosenBase.isEmpty(); ++suffix) {
            const QString candidate = (suffix == 1)
                ? basePath : QString("%1_%2").arg(basePath).arg(suffix);
            if (tryReserveBase(candidate)) {
                chosenBase = candidate;
            }
        }
        if (chosenBase.isEmpty()) {
            
            static std::atomic<int> extraSuffixCounter{1000};
            for (int attempt = 0; attempt < 1000 && chosenBase.isEmpty(); ++attempt) {
                const QString candidate = QString("%1_%2").arg(basePath).arg(extraSuffixCounter.fetch_add(1));
                if (tryReserveBase(candidate)) {
                    chosenBase = candidate;
                }
            }
        }
        if (chosenBase.isEmpty()) {
            qWarning() << "Task: Cannot reserve a unique report base name in" << destPath;
            m_lastErrorKind.store(static_cast<int>(ErrorKind::Report), std::memory_order_relaxed);
            emit errorOccurred(tr("Report generation failed: cannot reserve a unique report file name in %1").arg(destPath));
            continue;
        }

        job.htmlPath = chosenBase + ".html";
        job.mhlPath = chosenBase + ".mhl";
        if (!isMhlCompatible) {
            job.txtPath = chosenBase + "_" + incompatibleAlgoName + ".txt";
        }
        jobs.append(std::move(job));
    }

    
    if (!jobs.isEmpty() && !isMhlCompatible) {
        emit mhlSkippedDueToIncompatibleAlgorithm(incompatibleAlgoName);
    }

    if (jobs.isEmpty()) {
        return;
    }

    
    
    QPointer<Task> safeThis = this;
    (void)QtConcurrent::run([jobs, safeThis, isMhlCompatible]() {
        for (const ReportJob& job : jobs) {
            ReportConfig reportConfig;
            reportConfig.outputDirectory = job.destPath;
            
            auto generator = std::make_unique<ReportGenerator>(reportConfig);
            generator->setTaskResult(job.result);
            bool htmlCommitted = false;
            bool sidecarCommitted = false;
            QObject::connect(generator.get(), &ReportGenerator::reportGenerated, generator.get(),
                [&htmlCommitted, &sidecarCommitted](const QString& format, const QString&) {
                    if (format == QLatin1String("HTML")) htmlCommitted = true;
                    else sidecarCommitted = true;
                });
            QObject::connect(generator.get(), &ReportGenerator::errorOccurred, generator.get(),
                [safeThis](const QString& error) {
                    QMetaObject::invokeMethod(safeThis, [safeThis, error]() {
                        if (!safeThis) return;
                        qWarning() << "Task: Report generation failed:" << error;
                        
                        
                        safeThis->m_lastErrorKind.store(static_cast<int>(ErrorKind::Report), std::memory_order_relaxed);
                        emit safeThis->errorOccurred(Task::tr("Report generation failed: %1").arg(error));
                    }, Qt::QueuedConnection);
                });

            generator->generateHTML(job.htmlPath);

            if (isMhlCompatible) {
                generator->generateMHL(job.mhlPath);
            } else {
                generator->generateChecksumTXT(job.txtPath);
            }

            
            if (!htmlCommitted) {
                const QFileInfo fi(job.htmlPath);
                if (fi.exists() && fi.size() == 0) QFile::remove(job.htmlPath);
            }
            const QString sidecarPath = isMhlCompatible ? job.mhlPath : job.txtPath;
            if (!sidecarCommitted) {
                const QFileInfo fi(sidecarPath);
                if (fi.exists() && fi.size() == 0) QFile::remove(sidecarPath);
            }
        }
    });
}

void Task::setStatus(Status status)
{
    Status oldStatus = m_status.load(std::memory_order_relaxed);
    if (oldStatus != status) {
        
        
        
        
        
        
        
        
        
        
        static const QHash<Status, QSet<Status>> kValidTransitions = {
            { Status::Pending,   { Status::Scanning, Status::Running, Status::Failed, Status::Waiting, Status::Completed } },
            { Status::Scanning,  { Status::Running, Status::Paused, Status::Failed, Status::Completed, Status::Pending } },
            { Status::Running,   { Status::Paused, Status::Failed, Status::Completed, Status::Pending, Status::Scanning, Status::Waiting } },
            
            
            { Status::Paused,    { Status::Running, Status::Failed, Status::Completed, Status::Pending, Status::Waiting } },
            { Status::Waiting,   { Status::Running, Status::Failed, Status::Pending, Status::Paused } },
            { Status::Completed, { Status::Pending, Status::Running, Status::Scanning } },
            { Status::Failed,    { Status::Pending, Status::Running, Status::Scanning, Status::Waiting } }
        };
        if (!kValidTransitions.value(oldStatus).contains(status)) {
            qWarning() << "Task: unusual state transition from" << static_cast<int>(oldStatus)
                       << "to" << static_cast<int>(status) << "for task" << m_id
                       << "- verify this is intentional (e.g. DB restore)";
        }
        
        m_previousStatus = oldStatus;
        m_status.store(status, std::memory_order_release);
        emit statusChanged(status);
    }
}

Task::Status Task::getPreviousStatus() const
{
    return m_previousStatus;
}

bool Task::isArchived() const
{
    return m_isArchived;
}

void Task::setArchived(bool archived)
{
    m_isArchived = archived;
}

void Task::setTimeInfo(const QDateTime& startTime, const QDateTime& endTime, qint64 copyDurationMs, double avgSpeedMBps)
{
    m_timeInfo.startTime = startTime;
    m_timeInfo.endTime = endTime;
    
    if (copyDurationMs > 0) {
        m_timeInfo.actualDurationMs = copyDurationMs;
    } else if (startTime.isValid() && endTime.isValid()) {
        m_timeInfo.actualDurationMs = startTime.msecsTo(endTime);
    }

    if (avgSpeedMBps > 0) {
        m_timeInfo.avgSpeedMBps = avgSpeedMBps;
        m_result.avgSpeedMBps = avgSpeedMBps;
    }
}

void Task::setHistoryFileRecords(const QList<FileProgress>& fileRecords)
{
    m_historyFileRecords = fileRecords;
}

bool Task::hasHistoryFileRecords() const
{
    return !m_historyFileRecords.isEmpty();
}

void Task::setHistoryStats(int totalFiles, int successFiles, int failedFiles,
                           int skippedFiles, qint64 totalBytes, qint64 copiedBytes,
                           const QDateTime& startedAt, const QDateTime& completedAt,
                           double avgSpeedMBps)
{
    m_result.totalFiles = totalFiles;
    m_result.successFiles = successFiles;
    m_result.failedFiles = failedFiles;
    m_result.skippedFiles = skippedFiles;
    m_result.totalBytes = totalBytes;
    m_result.copiedBytes = copiedBytes;
    m_result.startTime = startedAt;
    m_result.endTime = completedAt;
    if (avgSpeedMBps > 0) {
        m_result.avgSpeedMBps = avgSpeedMBps;
        m_timeInfo.avgSpeedMBps = avgSpeedMBps;
    }
}

void Task::setHistoryProgress(double progress)
{
    if (progress <= 0.0 || !qIsFinite(progress)) return;
    m_progress.store(qMin(progress, 100.0), std::memory_order_relaxed);
}

void Task::setHistorySubTaskTimeInfo(const QMap<QString, SubTaskTimeRecord>& subTaskTimeRecords, qint64 copyDurationMs, double avgSpeedMBps)
{
    for (auto it = subTaskTimeRecords.constBegin(); it != subTaskTimeRecords.constEnd(); ++it) {
        const SubTaskTimeRecord& record = it.value();
        SubTaskTimeInfo info;
        info.subTaskId = record.subTaskId;
        info.timeInfo.startTime = record.startTime;
        info.timeInfo.endTime = record.endTime;
        info.timeInfo.actualDurationMs = record.durationMs;
        info.timeInfo.avgSpeedMBps = record.avgSpeedMBps;
        m_subTaskTimeInfo[record.subTaskId] = info;
    }
    
    aggregateSubTaskTiming();

    
    
    if (m_result.startTime.isValid()) {
        m_timeInfo.startTime = m_result.startTime;
    }
    if (m_result.endTime.isValid()) {
        m_timeInfo.endTime = m_result.endTime;
    }
    if (copyDurationMs > 0) {
        m_timeInfo.actualDurationMs = copyDurationMs;
    } else if (m_timeInfo.startTime.isValid() && m_timeInfo.endTime.isValid()) {
        m_timeInfo.actualDurationMs = m_timeInfo.startTime.msecsTo(m_timeInfo.endTime);
    }
    if (avgSpeedMBps > 0) {
        m_timeInfo.avgSpeedMBps = avgSpeedMBps;
        m_result.avgSpeedMBps = avgSpeedMBps;
    }
}

void Task::updateSubTaskTimeInfo(const QString& subTaskId, const SubTaskTimeInfo& timeInfo)
{
    m_subTaskTimeInfo[subTaskId] = timeInfo;
    aggregateSubTaskTiming();
}

void Task::aggregateSubTaskTiming()
{
    if (m_subTaskTimeInfo.isEmpty()) {
        return;
    }

    
    
    
    

    const QDateTime now = QDateTime::currentDateTime();

    QDateTime earliestStart;
    QDateTime latestEnd;
    QDateTime latestEstimatedEnd;   
    double totalSpeedMBps = 0.0;
    int activeSubTaskCount = 0;
    int startedSubTaskCount = 0;
    int endedSubTaskCount = 0;
    double completedAvgSpeedSum = 0.0;
    int completedSpeedCount = 0;
    qint64 knownTotalBytes = 0;     

    for (auto it = m_subTaskTimeInfo.constBegin(); it != m_subTaskTimeInfo.constEnd(); ++it) {
        const SubTaskTimeInfo& info = it.value();
        const TaskTimeInfo& ti = info.timeInfo;

        if (ti.hasStarted()) {
            if (!earliestStart.isValid() || ti.startTime < earliestStart) {
                earliestStart = ti.startTime;
            }
            ++startedSubTaskCount;
            if (info.totalBytes > knownTotalBytes) {
                knownTotalBytes = info.totalBytes;
            }
        }

        if (ti.hasEnded()) {
            ++endedSubTaskCount;
            if (!latestEnd.isValid() || ti.endTime > latestEnd) {
                latestEnd = ti.endTime;
            }
            
            if (ti.avgSpeedMBps > 0) {
                completedAvgSpeedSum += ti.avgSpeedMBps;
                ++completedSpeedCount;
            }
            continue;   
        }

        
        
        if (ti.estimatedEndTime.isValid()) {
            QDateTime est = ti.estimatedEndTime;
            if (est < now) est = now;
            if (!latestEstimatedEnd.isValid() || est > latestEstimatedEnd) {
                latestEstimatedEnd = est;
            }
        }

        if (ti.currentSpeedMBps > 0) {
            totalSpeedMBps += ti.currentSpeedMBps;
            activeSubTaskCount++;
        }
    }

    if (earliestStart.isValid()) {
        m_timeInfo.startTime = earliestStart;
    }

    
    
    
    if (latestEnd.isValid() && endedSubTaskCount == m_config.destinationPaths.size()) {
        m_timeInfo.endTime = latestEnd;
    }

    
    
    
    
    if (!m_config.parallelCopy) {
        const int destCount = m_config.destinationPaths.size();
        const int pendingSubTasks = destCount - startedSubTaskCount;
        if (pendingSubTasks > 0 && knownTotalBytes > 0) {
            
            
            double refSpeedMBps = (activeSubTaskCount > 0)
                ? (totalSpeedMBps / activeSubTaskCount) : 0.0;
            if (refSpeedMBps <= 0 && completedSpeedCount > 0) {
                refSpeedMBps = completedAvgSpeedSum / completedSpeedCount;
            }
            if (refSpeedMBps > 0) {
                const double pendingMB = static_cast<double>(knownTotalBytes) * pendingSubTasks
                    / (1024.0 * 1024.0);
                const qint64 pendingMs = static_cast<qint64>(pendingMB / refSpeedMBps * 1000.0);
                if (pendingMs > 0) {
                    
                    
                    const QDateTime base = latestEstimatedEnd.isValid() ? latestEstimatedEnd : now;
                    const QDateTime estWithPending = base.addMSecs(pendingMs);
                    if (!latestEstimatedEnd.isValid() || estWithPending > latestEstimatedEnd) {
                        latestEstimatedEnd = estWithPending;
                    }
                }
            }
        }
    }

    if (latestEstimatedEnd.isValid()) {
        m_timeInfo.estimatedEndTime = latestEstimatedEnd;
    }

    if (activeSubTaskCount > 0) {
        m_timeInfo.currentSpeedMBps = totalSpeedMBps;
    }

    if (m_timeInfo.hasStarted() && m_timeInfo.hasEnded()) {
        m_timeInfo.actualDurationMs = m_timeInfo.startTime.msecsTo(m_timeInfo.endTime);
    }

    
    if (m_timeInfo.hasStarted() && m_timeInfo.estimatedEndTime.isValid()) {
        m_timeInfo.estimatedDurationMs = m_timeInfo.startTime.msecsTo(m_timeInfo.estimatedEndTime);
    }
}

void Task::startScanning()
{
    
    
    
    const Status cur = m_status.load(std::memory_order_relaxed);
    if (cur != Status::Pending && !(cur == Status::Scanning && !hasRunningWorkers())) {
        return;
    }
    
    
    if (m_scanCompleted.load(std::memory_order_acquire)) {
        return;
    }
    
    m_scanCancelled.storeRelease(0);
    m_scanSkipCompletion.storeRelease(0);
    m_scannedFiles.clear();
    m_scannedTotalBytes = 0;
    
    setStatus(Status::Scanning);
    
    QString sourcePath = m_config.sourcePath;
    
    
    QPointer<Task> safeThis = this;
    m_scanFuture = QtConcurrent::run([safeThis, sourcePath]() {
        if (!safeThis) return;
        QList<FileInfo> foundFiles;
        qint64 totalBytes = 0;
        int filesFound = 0;
        qint64 lastProgressEmitMs = 0;  
        QString scanError;

        QFileInfo sourceInfo(sourcePath);

        if (sourceInfo.isFile()) {
            FileInfo info;
            info.filePath = sourcePath;
            info.fileName = sourceInfo.fileName();
            info.extension = sourceInfo.suffix();
            info.size = sourceInfo.size();
            info.modifiedDate = sourceInfo.lastModified();
            foundFiles.append(info);
            totalBytes += info.size;
            filesFound = 1;
        } else if (sourceInfo.isDir()) {
            QString unreadableDir;
            if (!DiskUtils::isDirectoryTreeReadable(sourcePath, &unreadableDir)) {
                scanError = tr("Cannot enumerate source directory: %1").arg(unreadableDir);
            }
            QDirIterator it(sourcePath, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot,
                           QDirIterator::Subdirectories);
            while (scanError.isEmpty() && it.hasNext()) {
                if (!safeThis || safeThis->m_scanCancelled.loadAcquire() || safeThis->m_shuttingDown.load()) {
                    break;
                }

                it.next();
                const QFileInfo& fileInfo = it.fileInfo();

                FileInfo info;
                info.filePath = fileInfo.absoluteFilePath();
                info.fileName = fileInfo.fileName();
                info.extension = fileInfo.suffix();
                info.size = fileInfo.size();
                info.modifiedDate = fileInfo.lastModified();
                foundFiles.append(info);
                totalBytes += info.size;
                filesFound++;

                
                
                if (filesFound % 100 == 0) {
                    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
                    if (nowMs - lastProgressEmitMs >= 200) {
                        lastProgressEmitMs = nowMs;
                        if (!safeThis || safeThis->m_shuttingDown.load()) return;
                        QMetaObject::invokeMethod(safeThis.data(), [safeThis, filesFound, totalBytes]() {
                            if (!safeThis || safeThis->m_shuttingDown.load()) return;
                            emit safeThis->scanProgress(filesFound, totalBytes);
                        }, Qt::QueuedConnection);
                    }
                }
            }
        } else {
            
            
            
            scanError = tr("Source path does not exist: %1").arg(sourcePath);
        }

        
        if (!safeThis || safeThis->m_shuttingDown.load()) return;
        QMetaObject::invokeMethod(safeThis.data(), [safeThis, foundFiles, totalBytes, filesFound, scanError]() {
            if (!safeThis || safeThis->m_shuttingDown.load()) return;
            if (safeThis->m_scanCancelled.loadAcquire() || safeThis->m_scanSkipCompletion.loadAcquire()) {
                
                return;
            }
            if (!scanError.isEmpty()) {
                safeThis->m_scannedFiles.clear();
                safeThis->m_scannedTotalBytes = 0;
                safeThis->m_result.errorMessage = scanError;
                safeThis->m_lastErrorKind.store(static_cast<int>(ErrorKind::Scan), std::memory_order_relaxed);
                safeThis->setStatus(Status::Failed);
                
                
                emit safeThis->errorOccurred(scanError);
                safeThis->m_completionEmitted = true;
                emit safeThis->completed(false);
                return;
            }

            safeThis->m_scannedFiles = foundFiles;
            safeThis->m_scannedTotalBytes = totalBytes;
            safeThis->m_scanCompleted.store(true, std::memory_order_release);

            
            if (safeThis->m_status.load(std::memory_order_relaxed) == Status::Scanning) {
                safeThis->setStatus(Status::Pending);
            }

            emit safeThis->scanCompleted(filesFound, totalBytes);
        }, Qt::QueuedConnection);
    });
}

void Task::cancelScanning()
{
    if (m_status.load(std::memory_order_relaxed) != Status::Scanning) {
        return;
    }
    
    m_scanCancelled.storeRelease(1);
    m_scanSkipCompletion.storeRelease(1);  
    
    
    if (m_scanFuture.isRunning()) {
        QElapsedTimer timer;
        timer.start();
        while (m_scanFuture.isRunning() && timer.elapsed() < 5000) {
            QThread::msleep(50);
        }
        if (m_scanFuture.isRunning()) {
            qWarning() << "Task: scan thread did not finish within 5s timeout";
        }
    }
}

void Task::prepareShutdown()
{
    
    m_shuttingDown.store(true);
    cancelScanning();
}

bool Task::hasScannedFiles() const
{
    return !m_scannedFiles.isEmpty();
}

QList<FileInfo> Task::getScannedFiles() const
{
    return m_scannedFiles;
}

qint64 Task::getScannedTotalBytes() const
{
    return m_scannedTotalBytes;
}

