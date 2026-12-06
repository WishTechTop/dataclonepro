/*
 * DataClonePro - DCTB Export Splitter
 * Handles exporting tasks to .dctb files with automatic splitting
 * by file size.
 * Copyright (C) 2026
 */

#ifndef DCTBEXPORTER_H
#define DCTBEXPORTER_H

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>
#include <functional>
#include <atomic>
#include "models/dbmodels.h"

class TaskRepository;

namespace DctbExporter {

      
    #define APP_VERSION_STRING "1.0.0"

      
    struct ExportOptions {
        qint64 maxFileSize = 512LL * 1024 * 1024;             
    };

      
    struct ExportResult {
        int fileCount = 0;          
        QStringList filePaths;      
        QList<int> taskCounts;      
        QString outputDir;          
        bool cancelled = false;     
        int skippedCount = 0;       
        QString errorMessage;       
    };

      
    using ExportProgressCallback = std::function<void(int taskIndex, int totalTasks, int processedRecords)>;

      
    ExportResult exportTasksSmart(
        const QList<TaskRecord>& tasks,
        TaskRepository* repo,
        const QString& basePath,
        const ExportOptions& options = ExportOptions(),
        QWidget* parent = nullptr,
        const ExportProgressCallback& progressCb = nullptr,
        std::atomic<bool>* cancelFlag = nullptr
    );

      
    bool validateDctbFormat(const QJsonObject& root);

      
    int compareVersions(const QString& v1, const QString& v2);

      
    QString extractAppVersion(const QJsonObject& root);

} 

#endif 
