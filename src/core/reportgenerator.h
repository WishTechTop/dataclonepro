/*
 * DataClonePro - Report Generator
 * Generates HTML and MHL reports
 * Copyright (C) 2026
 */

#ifndef REPORTGENERATOR_H
#define REPORTGENERATOR_H

#include <QObject>
#include "models/datamodels.h"

class ReportGenerator : public QObject
{
    Q_OBJECT

public:
    explicit ReportGenerator(const ReportConfig& config, QObject *parent = nullptr);
    ~ReportGenerator();
    
    
    void generateHTML(const QString& outputPath);
    void generateMHL(const QString& outputPath);
    void generateChecksumTXT(const QString& outputPath);
    
    
    void setTaskResult(const TaskResult& result);
    
    
    static TaskResult parseMHL(const QString& filePath);
    
signals:
    void reportGenerated(const QString& format, const QString& path);
    void errorOccurred(const QString& error);

private:
    QString generateHTMLContent();
    QString generateMHLContent();
    QString generateChecksumTXTContent();
    QString formatFileSize(qint64 bytes);
    QString formatDuration(double seconds);
    QString formatSpeed(double bytesPerSecond);
    
    ReportConfig m_config;
    TaskResult m_result;
};

#endif 

