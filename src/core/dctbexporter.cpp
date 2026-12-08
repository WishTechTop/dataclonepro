/*
 * DataClonePro - DCTB Export Splitter
 * Copyright (C) 2026
 */

#include "dctbexporter.h"
#include "taskrepository.h"
#include "utils/diskutils.h"

#include <QApplication>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDir>
#include <QProgressDialog>
#include <QProgressBar>
#include <QPointer>
#include <QtConcurrent>
#include <QCryptographicHash>
#include <QStorageInfo>
#include <functional>
#include <limits>

namespace DctbExporter {





  
using ProgressCallback = std::function<void(int processedRecords)>;

static qint64 estimateTaskJsonSize(const QJsonObject& taskObj)
{
    qint64 size = 2048;
    QJsonArray fileRecords = taskObj.value("fileRecords").toArray();
    size += fileRecords.size() * 300;
    QJsonArray subTaskTimes = taskObj.value("subTaskTimeRecords").toArray();
    size += subTaskTimes.size() * 200;
    return size;
}

  

static QJsonObject serializeTask(const TaskRecord& task, TaskRepository* repo,
                                  const ProgressCallback& onProgress = nullptr,
                                  std::atomic<bool>* cancelFlag = nullptr,
                                  QString* outError = nullptr)
{
    QJsonObject taskObj;

    
    taskObj["id"]         = task.id;
    taskObj["name"]       = task.name;
    taskObj["sourcePath"] = task.sourcePath;

    QJsonArray destPathsArray;
    for (const QString& path : task.destinationPaths) {
        destPathsArray.append(path);
    }
    taskObj["destinationPaths"] = destPathsArray;

    
    taskObj["enableCopyPhase"]    = task.enableCopyPhase;
    taskObj["checksumAlgorithm"]  = static_cast<int>(task.checksumAlgorithm);
    taskObj["skipIdenticalFiles"] = task.skipIdenticalFiles;
    taskObj["keepSourceDirName"]  = task.keepSourceDirName;
    taskObj["parallelCopy"]       = task.parallelCopy;
    taskObj["enableNotification"] = task.enableNotification;

    
    taskObj["status"]       = static_cast<int>(task.status);
    taskObj["currentPhase"] = static_cast<int>(task.currentPhase);
    taskObj["progress"]     = task.progress;

    
    taskObj["totalFiles"]   = task.totalFiles;
    taskObj["successFiles"] = task.successFiles;
    taskObj["failedFiles"]  = task.failedFiles;
    taskObj["skippedFiles"] = task.skippedFiles;
    taskObj["totalBytes"]  = QString::number(task.totalBytes);
    taskObj["copiedBytes"] = QString::number(task.copiedBytes);

    
    
    taskObj["createdAt"]   = task.createdAt.isValid()   ? task.createdAt.toString(Qt::ISODateWithMs)   : QString();
    taskObj["startedAt"]   = task.startedAt.isValid()   ? task.startedAt.toString(Qt::ISODateWithMs)   : QString();
    taskObj["completedAt"] = task.completedAt.isValid() ? task.completedAt.toString(Qt::ISODateWithMs) : QString();

    
    taskObj["copyDurationMs"] = QString::number(task.copyDurationMs);
    taskObj["avgSpeedMBps"]   = task.avgSpeedMBps;

    
    taskObj["isDeleted"] = task.isDeleted;
    taskObj["deletedAt"] = task.deletedAt.isValid() ? task.deletedAt.toString(Qt::ISODate) : QString();

    
    taskObj["isArchived"]     = task.isArchived;
    taskObj["archivedAt"]     = task.archivedAt.isValid() ? task.archivedAt.toString(Qt::ISODate) : QString();

    bool exportFileDetails = task.hasFileDetails && (task.status == Task::Status::Completed || task.isArchived);
    taskObj["hasFileDetails"] = exportFileDetails;

    
    
    taskObj["priority"] = task.priority;

    if (repo) {
        QJsonArray fileRecordsArray;
        if (exportFileDetails) {
            static constexpr int PAGE_SIZE = 5000;
            int offset = 0;
            int totalExported = 0;
            forever {
                if (cancelFlag && cancelFlag->load()) break;
                
                bool pageOk = true;
                QList<FileRecord> page = repo->getPrimaryFileRecordsPaginated(task.id, offset, PAGE_SIZE, 0, &pageOk);
                if (!pageOk) {
                    if (outError) {
                        *outError = QCoreApplication::translate("DctbExporter",
                            "Failed to read the file records of task \"%1\". Export aborted.")
                                        .arg(task.name);
                    }
                    break;
                }
                if (page.isEmpty()) break;
                for (const FileRecord& fr : page) {
                    QJsonObject frObj;
                    frObj["filePath"]        = fr.filePath;
                    frObj["fileName"]        = fr.fileName;
                    frObj["fileExtension"]   = fr.fileExtension;
                    frObj["fileSize"]        = QString::number(fr.fileSize);
                    frObj["bytesCopied"]     = QString::number(fr.bytesCopied);
                    frObj["progress"]        = fr.progress;
                    frObj["status"]          = static_cast<int>(fr.status);
                    frObj["errorMessage"]    = fr.errorMessage;
                    frObj["checksum"]        = fr.checksum;
                    frObj["checksumType"]    = static_cast<int>(fr.checksumType);
                    frObj["checksumDate"]    = fr.checksumDate.isValid()  ? fr.checksumDate.toString(Qt::ISODate)  : QString();
                    frObj["destinationPath"] = fr.destinationPath;
                    frObj["createdDate"]     = fr.createdDate.isValid()   ? fr.createdDate.toString(Qt::ISODate)   : QString();
                    frObj["subtaskId"]       = fr.subtaskId;
                    fileRecordsArray.append(frObj);
                }
                totalExported += page.size();
                offset += PAGE_SIZE;
                if (onProgress) {
                    onProgress(page.size());
                }
                if (page.size() < PAGE_SIZE) break;
            }
        }
        taskObj["fileRecords"] = fileRecordsArray;

        
        QMap<QString, SubTaskTimeRecord> subTaskTimes = repo->getSubTaskTimeRecords(task.id);
        QJsonArray subTaskTimesArray;
        for (auto it = subTaskTimes.constBegin(); it != subTaskTimes.constEnd(); ++it) {
            QJsonObject stObj;
            stObj["subTaskId"]    = it.value().subTaskId;
            stObj["startTime"]    = it.value().startTime.isValid() ? it.value().startTime.toString(Qt::ISODate) : QString();
            stObj["endTime"]      = it.value().endTime.isValid()   ? it.value().endTime.toString(Qt::ISODate)   : QString();
            stObj["durationMs"]   = QString::number(it.value().durationMs);
            stObj["avgSpeedMBps"] = it.value().avgSpeedMBps;
            subTaskTimesArray.append(stObj);
        }
        taskObj["subTaskTimeRecords"] = subTaskTimesArray;
    }

    return taskObj;
}

  
struct DctbRootResult {
    QByteArray jsonBytes;
    QString contentHash;
};

static DctbRootResult buildDctbRoot(const QJsonArray& tasksArray)
{
    QJsonObject root;
    root["version"]    = QStringLiteral("1.0");
    root["appVersion"] = QStringLiteral(APP_VERSION_STRING);
    root["exportDate"] = QDateTime::currentDateTime().toString(Qt::ISODate);
    root["taskCount"]  = tasksArray.size();

    QCryptographicHash hash(QCryptographicHash::Sha256);
    {
        QJsonDocument tasksDoc(tasksArray);
        QByteArray tasksJson = tasksDoc.toJson(QJsonDocument::Compact);
        hash.addData(tasksJson);
    }
    root["contentHash"] = QString::fromLatin1(hash.result().toHex());

    root["tasks"] = tasksArray;

    QJsonDocument doc(root);
    DctbRootResult result;
    result.jsonBytes = doc.toJson(QJsonDocument::Compact);
    result.contentHash = root["contentHash"].toString();
    return result;
}

static bool writeJsonToFile(const QString& filePath, const QByteArray& jsonBytes, QString* outError = nullptr)
{
    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (outError) *outError = QCoreApplication::translate("DctbExporter", "Cannot open file for writing: %1").arg(file.errorString());
        return false;
    }

    qint64 bytesWritten = file.write(jsonBytes);
    bool flushOk = file.flush();
    QFile::FileError flushError = file.error();
    QString closeError = file.errorString();
    file.close();

    if (bytesWritten != jsonBytes.size()) {
        if (outError) *outError = QCoreApplication::translate("DctbExporter", "Disk full or write error: wrote %1 of %2 bytes").arg(bytesWritten).arg(jsonBytes.size());
        return false;
    }
    if (!flushOk || flushError != QFile::NoError) {
        if (outError) *outError = QCoreApplication::translate("DctbExporter", "Flush failed: %1").arg(closeError);
        return false;
    }
    return true;
}





ExportResult exportTasksSmart(
    const QList<TaskRecord>& tasks,
    TaskRepository* repo,
    const QString& basePath,
    const ExportOptions& options,
    QWidget* parent,
    const ExportProgressCallback& progressCb,
    std::atomic<bool>* cancelFlag)
{
    ExportResult result;

    if (tasks.isEmpty()) {
        return result;
    }

    QList<TaskRecord> completedTasks;
    for (const auto& t : tasks) {
        if (t.status == Task::Status::Completed || t.isArchived) {
            completedTasks.append(t);
        }
    }
    result.skippedCount = static_cast<int>(tasks.size()) - static_cast<int>(completedTasks.size());

    if (completedTasks.isEmpty()) {
        return result;
    }

    
    QFileInfo baseInfo(basePath);
    QString parentDir = baseInfo.absolutePath();
    QString stem = baseInfo.completeBaseName();
    if (stem.endsWith(".dctb", Qt::CaseInsensitive)) {
        stem.chop(5);
    }

    
    
    
    QString outputDir = parentDir + "/" + stem;
    const bool outputDirExistedBefore = QDir(outputDir).exists();
    if (!QDir().mkpath(outputDir)) {
        result.errorMessage = QCoreApplication::translate("DctbExporter",
            "Failed to create output directory: %1").arg(outputDir);
        return result;
    }
    const bool outputDirCreatedByUs = !outputDirExistedBefore;

    result.outputDir = outputDir;

    
    qint64 estimatedSize = 0;
    {
        for (const auto& task : completedTasks) {
            
            estimatedSize += 2048;
            
            int fileCount = task.totalFiles;
            estimatedSize += static_cast<qint64>(fileCount) * 200;
            
            estimatedSize += 100;
        }
        
        estimatedSize = estimatedSize * 12 / 10;

        qint64 availableSpace = DiskUtils::getAvailableSpace(outputDir);
        if (availableSpace >= 0 && estimatedSize > availableSpace) {
            
            if (outputDirCreatedByUs) {
                QDir dir(outputDir);
                if (dir.isEmpty()) {
                    dir.rmdir(outputDir);
                }
            }
            result.fileCount = -1;  
            return result;
        }
    }

    
    QProgressDialog* progress = nullptr;
    
    QPointer<QProgressDialog> safeProgress;
    const int totalTasks = static_cast<int>(completedTasks.size());
    
    
    qint64 totalFileRecords64 = 0;
    for (const auto& task : completedTasks) {
        totalFileRecords64 += task.totalFiles;
    }
    const qint64 progressMax64 = totalFileRecords64 + totalTasks;
    const int progressMax = static_cast<int>(qMin<qint64>(progressMax64,
                                                          std::numeric_limits<int>::max()));
    if (parent) {
        progress = new QProgressDialog(
            QCoreApplication::translate("DctbExporter", "Exporting tasks..."),
            QCoreApplication::translate("DctbExporter", "Cancel"),
            0,
            qMax(progressMax, 1),
            parent
        );
        progress->setWindowModality(Qt::WindowModal);
        progress->setMinimumDuration(0);
        progress->setValue(0);
        progress->setFixedWidth(350);
        progress->setAttribute(Qt::WA_DeleteOnClose);
        safeProgress = progress;
        
        QProgressBar* bar = progress->findChild<QProgressBar*>();
        if (bar) {
            bar->setFormat(QStringLiteral("%p%"));
        }
    }

    
    QJsonArray currentTasks;
    qint64 currentChunkSize = 0;
    int currentChunkTaskCount = 0;
    int chunkIndex = 0;
    const qint64 sizeBuffer = qMax(1024LL, options.maxFileSize / 10);

    
    
    
    auto cleanupFiles = [&]() {
        for (const QString& path : result.filePaths) {
            QFile::remove(path);
        }
        result.filePaths.clear();
        result.taskCounts.clear();
        result.fileCount = 0;
        if (outputDirCreatedByUs) {
            QDir dir(outputDir);
            if (dir.exists() && dir.isEmpty()) {
                dir.rmdir(outputDir);
            }
        }
    };

    
    auto flushCurrentChunk = [&](bool isLast) {
        if (currentTasks.isEmpty()) {
            return true;
        }

        QString filePath;
        if (chunkIndex == 0 && isLast) {
            filePath = outputDir + "/" + stem + ".dctb";
        } else {
            filePath = QStringLiteral("%1/%2_%3.dctb")
                .arg(outputDir, stem)
                .arg(chunkIndex + 1, 4, 10, QChar('0'));
        }

        
        if (progressCb) {
            progressCb(-2, totalTasks, 0);
        }

        
        if (safeProgress) {
            safeProgress->setLabelText(QCoreApplication::translate("DctbExporter", "Writing file %1...").arg(chunkIndex + 1));
            QApplication::processEvents();
            
            if (!safeProgress) return false;
        }

        DctbRootResult rootResult = buildDctbRoot(currentTasks);

        
        
        const qint64 actualJsonSize = rootResult.jsonBytes.size();
        if (actualJsonSize > 2LL * 1024 * 1024 * 1024) {
            result.errorMessage = QCoreApplication::translate("DctbExporter",
                "Exported data exceeds the 2GB import limit and cannot be imported back.");
            return false;
        }
        if (options.maxFileSize > 0 && actualJsonSize > options.maxFileSize &&
            currentChunkTaskCount > 1) {
            
            qWarning() << "DCTB export: chunk" << chunkIndex << "actual size" << actualJsonSize
                       << "exceeds maxFileSize" << options.maxFileSize
                       << "(estimate was" << currentChunkSize << ")";
        }

        
        result.filePaths.append(filePath);

        if (!writeJsonToFile(filePath, rootResult.jsonBytes, &result.errorMessage)) {
            return false;
        }

        
        {
            QStorageInfo storage(outputDir);
            if (storage.isValid() && storage.bytesAvailable() < 100LL * 1024 * 1024) {
                result.errorMessage = QCoreApplication::translate("DctbExporter",
                    "Disk space is low (less than 100MB available). Export aborted.");
                return false;
            }
        }

        result.taskCounts.append(currentChunkTaskCount);
        result.fileCount++;

        
        if (progressCb) {
            progressCb(-1, totalTasks, 0);
        }

        
        currentTasks = QJsonArray();
        currentChunkSize = 0;
        currentChunkTaskCount = 0;
        chunkIndex++;

        return true;
    };

    int cumulativeProgress = 0;
    int completedTaskCount = 0;

    for (int i = 0; i < completedTasks.size(); ++i) {
        
        if (cancelFlag && cancelFlag->load()) {
            cleanupFiles();
            if (safeProgress) safeProgress->close();
            result.cancelled = true;
            return result;
        }
        if (safeProgress) {
            if (safeProgress->wasCanceled()) {
                cleanupFiles();
                safeProgress->close();
                result.cancelled = true;
                return result;
            }
            safeProgress->setLabelText(QCoreApplication::translate("DctbExporter", "Exporting task %1/%2...").arg(i + 1).arg(totalTasks));
            QApplication::processEvents();
            
            if (!safeProgress) {
                cleanupFiles();
                result.cancelled = true;
                return result;
            }
        }

        ProgressCallback onProgress = nullptr;
        if (safeProgress) {
            
            onProgress = [safeProgress, &cumulativeProgress](int batchCount) mutable {
                if (!safeProgress) return;
                cumulativeProgress += batchCount;
                safeProgress->setValue(qMin(cumulativeProgress, safeProgress->maximum()));
                QApplication::processEvents();
            };
        } else if (progressCb) {
            int taskIndex = i;
            onProgress = [&progressCb, taskIndex, totalTasks](int batchCount) {
                progressCb(taskIndex, totalTasks, batchCount);
            };
        }

        QString serializeError;
        QJsonObject taskObj = serializeTask(completedTasks[i], repo, onProgress, cancelFlag, &serializeError);

        
        if (cancelFlag && cancelFlag->load()) {
            cleanupFiles();
            if (safeProgress) safeProgress->close();
            result.cancelled = true;
            return result;
        }

        
        if (!serializeError.isEmpty()) {
            result.errorMessage = serializeError;
            cleanupFiles();
            if (safeProgress) safeProgress->close();
            return result;
        }

        qint64 taskSize = estimateTaskJsonSize(taskObj);

        
        completedTaskCount++;
        cumulativeProgress++;
        if (safeProgress) {
            safeProgress->setValue(cumulativeProgress);
            QApplication::processEvents();
            
            if (!safeProgress) {
                cleanupFiles();
                result.cancelled = true;
                return result;
            }
        } else if (progressCb) {
            progressCb(i, totalTasks, 0);  
        }

        
        if (!currentTasks.isEmpty() && currentChunkSize + taskSize + sizeBuffer > options.maxFileSize) {
            
            if (!flushCurrentChunk(false)) {
                cleanupFiles();
                if (safeProgress) {
                    safeProgress->close();
                }
                return result;
            }
        }

        
        
        
        if (taskSize > 2LL * 1024 * 1024 * 1024) {
            qWarning() << "DCTB export: single task" << completedTasks[i].name
                       << "estimated size" << taskSize << "bytes exceeds 2GB import limit,"
                       << "the exported file cannot be imported back";
        }

        currentTasks.append(taskObj);
        currentChunkTaskCount++;
        currentChunkSize += taskSize;
    }

    
    if (cancelFlag && cancelFlag->load()) {
        cleanupFiles();
        if (safeProgress) safeProgress->close();
        result.cancelled = true;
        return result;
    }

    
    if (!flushCurrentChunk(true)) {
        cleanupFiles();
        if (safeProgress) {
            safeProgress->close();
        }
        return result;
    }

    if (safeProgress) {
        safeProgress->setValue(qMax(progressMax, 1));
        safeProgress->close();
    }

    return result;
}

bool validateDctbFormat(const QJsonObject& root)
{
    
    if (!root.contains(QStringLiteral("version")) ||
        !root.value(QStringLiteral("version")).isString() ||
        root.value(QStringLiteral("version")).toString().isEmpty()) {
        return false;
    }

    
    
    QString formatVersion = root.value(QStringLiteral("version")).toString();
    
    if (!formatVersion.startsWith(QStringLiteral("1."))) {
        qWarning() << "DCTB format version not supported:" << formatVersion
                   << "(expected major version 1)";
        return false;
    }

    
    if (!root.contains(QStringLiteral("tasks")) ||
        !root.value(QStringLiteral("tasks")).isArray()) {
        return false;
    }

    
    QJsonArray tasksArray = root.value(QStringLiteral("tasks")).toArray();
    for (int i = 0; i < tasksArray.size(); ++i) {
        if (!tasksArray[i].isObject()) {
            qWarning() << "DCTB tasks[" << i << "] is not an object";
            return false;
        }
    }

    
    
    if (!root.contains(QStringLiteral("contentHash")) ||
        !root.value(QStringLiteral("contentHash")).isString()) {
        qWarning() << "DCTB contentHash missing: file may be tampered or not exported by this app";
        return false;
    }
    {
        QString expectedHash = root.value(QStringLiteral("contentHash")).toString();
        QJsonDocument tasksDoc(tasksArray);
        QByteArray tasksJson = tasksDoc.toJson(QJsonDocument::Compact);
        QByteArray actualHash = QCryptographicHash::hash(tasksJson, QCryptographicHash::Sha256).toHex();
        if (QString::fromLatin1(actualHash) != expectedHash) {
            qWarning() << "DCTB contentHash mismatch: data may be corrupted or tampered";
            return false;
        }
    }

    
    
    if (root.contains(QStringLiteral("taskCount")) &&
        root.value(QStringLiteral("taskCount")).isDouble()) {
        const int declaredCount = root.value(QStringLiteral("taskCount")).toInt();
        if (declaredCount != tasksArray.size()) {
            qWarning() << "DCTB taskCount mismatch: declared" << declaredCount
                       << "but found" << tasksArray.size() << "tasks";
            return false;
        }
    }

    
    if (root.contains(QStringLiteral("appVersion"))) {
        qDebug() << "DCTB appVersion:" << root.value(QStringLiteral("appVersion")).toString();
    }

    return true;
}

int compareVersions(const QString& v1, const QString& v2)
{
    QStringList parts1 = v1.split(QLatin1Char('.'));
    QStringList parts2 = v2.split(QLatin1Char('.'));
    int maxLen = qMax(parts1.size(), parts2.size());

    for (int i = 0; i < maxLen; ++i) {
        int n1 = (i < parts1.size()) ? parts1[i].toInt() : 0;
        int n2 = (i < parts2.size()) ? parts2[i].toInt() : 0;
        if (n1 < n2) return -1;
        if (n1 > n2) return 1;
    }
    return 0;
}

QString extractAppVersion(const QJsonObject& root)
{
    return root.value(QStringLiteral("appVersion")).toString(QStringLiteral("1.0.0"));
}

} 
