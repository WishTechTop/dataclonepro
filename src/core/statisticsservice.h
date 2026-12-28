/*
 * DataClonePro - Statistics Service
 * Handles multi-task statistics aggregation and report generation
 * Copyright (C) 2026
 */

#ifndef STATISTICSSERVICE_H
#define STATISTICSSERVICE_H

#include <QObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QMap>
#include <QSqlDatabase>
#include <functional>
#include <atomic>
#include "models/dbmodels.h"

class TaskRepository;


using ProgressCallback = std::function<void(int permille, const QString& phaseText)>;

  
class StatisticsService : public QObject
{
    Q_OBJECT

public:
      
    explicit StatisticsService(TaskRepository* repository, QObject* parent = nullptr);

      
    ~StatisticsService();

    

      
    SummaryStatistics calculateSummary(const QStringList& taskIds);

      
    QList<TaskStatistics> getTaskStatistics(const QStringList& taskIds, bool* queryOk = nullptr);

      
    QMap<QString, int> getFileFormatDistribution(const QStringList& taskIds);

    

      
    QString generateSummaryReportHTML(const QStringList& taskIds, bool* queryOk = nullptr);

      
    QString generatePreviewHTML(const QStringList& taskIds, int filePage = 0, int filePageSize = 100,
                                bool* queryOk = nullptr);

      
    QString generatePreviewHTML(const QStringList& taskIds, int filePage, int filePageSize,
                                const QList<QSqlDatabase>& threadDbs,
                                const ProgressCallback& progress = nullptr,
                                const std::atomic<bool>* cancelFlag = nullptr);

      
    int getTotalFileCount(const QStringList& taskIds);

      
    int getTotalFileCount(const QStringList& taskIds, const QList<QSqlDatabase>& threadDbs);

      
    QStringList exportSummaryReportSplit(const QString& outputPath, const QStringList& taskIds, int maxFilesPerReport = 10000);

      
    QStringList exportSummaryReportSplit(const QString& outputPath, const QStringList& taskIds,
                                         const QList<QSqlDatabase>& threadDbs, int maxFilesPerReport = 10000,
                                         const ProgressCallback& progress = nullptr,
                                         const std::atomic<bool>* cancelFlag = nullptr);

      
    bool exportSummaryReport(const QString& outputPath, const QStringList& taskIds);

      
    bool exportSummaryReport(const QString& outputPath, const QStringList& taskIds,
                             const QList<QSqlDatabase>& threadDbs,
                             const ProgressCallback& progress = nullptr,
                             const std::atomic<bool>* cancelFlag = nullptr);

signals:
      
    void calculationCompleted();

      
    void reportGenerated(const QString& path);

      
    void errorOccurred(const QString& error);

private:
      
    QMap<QString, int> calculateTaskFormatDistribution(const QString& taskId);

      
    void mergeFormatDistribution(QMap<QString, int>& target, const QMap<QString, int>& source);

    TaskRepository* m_repository;  
};

#endif 

