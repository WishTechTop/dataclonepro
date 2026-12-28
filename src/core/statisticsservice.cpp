/*
 * DataClonePro - Statistics Service Implementation
 * Handles multi-task statistics aggregation and report generation
 * Copyright (C) 2026
 */

#include "statisticsservice.h"
#include "taskrepository.h"

#include <QDebug>
#include <QCoreApplication>
#include <QDir>
#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QSqlQuery>
#include <QLocale>
#include <cmath>
#include <limits>



namespace {
    
    static QString fmtNum(qint64 n) { return QLocale().toString(n); }
    static QString fmtNum(int n) { return QLocale().toString(n); }

    
    constexpr int PREVIEW_PHASE_QUERY    = 200;  
    constexpr int PREVIEW_PHASE_STATS    = 350;  
    constexpr int PREVIEW_PHASE_PREHTML  = 400;  
    constexpr int PREVIEW_PHASE_HTML     = 50;   

    
    constexpr int HTML_EXPORT_PHASE_QUERY  = 200;
    constexpr int HTML_EXPORT_PHASE_STATS  = 100;
    constexpr int HTML_EXPORT_PHASE_HTML   = 100;
    constexpr int HTML_EXPORT_PHASE_WRITE  = 600;

    
    constexpr int MHL_EXPORT_PHASE_QUERY   = 300;
    constexpr int MHL_EXPORT_PHASE_COLLECT = 500;
    constexpr int MHL_EXPORT_PHASE_XML     = 200;

    
    inline bool reportProgress(const ProgressCallback& cb,
                               const std::atomic<bool>* cancelFlag,
                               int permille, const QString& text)
    {
        if (cancelFlag && cancelFlag->load(std::memory_order_relaxed)) {
            return true; 
        }
        if (cb) {
            cb(qBound(0, permille, 1000), text);
        }
        return false;
    }

    double calcDurationFromSubTaskRecords(const QMap<QString, SubTaskTimeRecord>& subRecords)
    {
        QDateTime earliestStart, latestEnd;
        qint64 totalSerialMs = 0;
        for (const SubTaskTimeRecord& rec : subRecords) {
            if (rec.startTime.isValid()) {
                if (!earliestStart.isValid() || rec.startTime < earliestStart)
                    earliestStart = rec.startTime;
            }
            if (rec.endTime.isValid()) {
                if (!latestEnd.isValid() || rec.endTime > latestEnd)
                    latestEnd = rec.endTime;
            }
            totalSerialMs += rec.durationMs;
        }
        if (earliestStart.isValid() && latestEnd.isValid()) {
            qint64 ms = earliestStart.msecsTo(latestEnd);
            if (ms > 0) return ms / 1000.0;
        }
        if (totalSerialMs > 0) return totalSerialMs / 1000.0;
        return 0.0;
    }

    
    
    
    void applyTaskRowDurationFallback(TaskStatistics& stats, const QMap<QString, SubTaskTimeRecord>& subRecords)
    {
        if (stats.durationMs > 0 || subRecords.isEmpty()) return;
        const double seconds = calcDurationFromSubTaskRecords(subRecords);
        if (seconds <= 0.0) return;
        stats.durationSeconds = seconds;
        stats.durationMs = qRound64(seconds * 1000.0);
    }
} 

 

namespace {

	  
	QString truncateTaskName(const QString& name)
	{
		int charCount = 0;  
		int pos = 0;

		for (int i = 0; i < name.length(); ++i) {
			const QChar ch = name.at(i);
		const bool isSurrogatePair = ch.isHighSurrogate() && (i + 1 < name.length()) && name.at(i + 1).isLowSurrogate();
			
			if (isSurrogatePair || (ch.unicode() >= 0x4E00 && ch.unicode() <= 0x9FFF)) {
				charCount += 2;  
			}
			else {
				charCount += 1;  
			}

			if (charCount > 40) {
				return name.left(pos) + "...";
			}
			pos = i + (isSurrogatePair ? 2 : 1);
		}

		return name;
	}

	  
	QString formatBytes(qint64 bytes)
	{
		const qint64 KB = 1024;
		const qint64 MB = KB * 1024;
		const qint64 GB = MB * 1024;
		const qint64 TB = GB * 1024;

		if (bytes >= TB) {
			return QString::number(static_cast<double>(bytes) / TB, 'f', 2) + " TB";
		}
		else if (bytes >= GB) {
			return QString::number(static_cast<double>(bytes) / GB, 'f', 2) + " GB";
		}
		else if (bytes >= MB) {
			return QString::number(static_cast<double>(bytes) / MB, 'f', 2) + " MB";
		}
		else if (bytes >= KB) {
			return QString::number(static_cast<double>(bytes) / KB, 'f', 2) + " KB";
		}
		else {
			return QString::number(bytes) + " B";
		}
	}

	  
	QString formatDuration(double seconds)
	{
		if (seconds < 0) {
			return "-";
		}

		int totalSeconds = static_cast<int>(seconds);
		int hours = totalSeconds / 3600;
		int minutes = (totalSeconds % 3600) / 60;
		int secs = totalSeconds % 60;

		if (hours > 0) {
			return QString("%1h %2m %3s").arg(hours).arg(minutes).arg(secs);
		}
		else if (minutes > 0) {
			return QString("%1m %2s").arg(minutes).arg(secs);
		}
		else {
			return QString("%1s").arg(secs);
		}
	}

	  
	QString getStatusClass(Task::Status status)
	{
		switch (status) {
		case Task::Status::Completed: return "status-completed";
		case Task::Status::Failed:    return "status-failed";
		case Task::Status::Running:   return "status-running";
		case Task::Status::Pending:   return "status-pending";
		case Task::Status::Scanning:  return "status-scanning";
		case Task::Status::Paused:    return "status-paused";
		case Task::Status::Waiting:   return "status-waiting";
		default:                      return "status-pending";
		}
	}

	  
	QString getStatusText(Task::Status status)
	{
		switch (status) {
		case Task::Status::Pending:
			return QCoreApplication::translate("StatisticsService", "Pending");
		case Task::Status::Running:
			return QCoreApplication::translate("StatisticsService", "Running");
		case Task::Status::Paused:
			return QCoreApplication::translate("StatisticsService", "Paused");
		case Task::Status::Completed:
			return QCoreApplication::translate("StatisticsService", "Completed");
		case Task::Status::Failed:
			return QCoreApplication::translate("StatisticsService", "Failed");
		case Task::Status::Waiting:
			return QCoreApplication::translate("StatisticsService", "Waiting");
		default:
			return QCoreApplication::translate("StatisticsService", "Unknown");
		}
	}

} 



namespace {

	  
	QString checksumAlgorithmDisplayName(ChecksumAlgorithm type)
	{
		switch (type) {
		case ChecksumAlgorithm::MD5:      return QStringLiteral("MD5");
		case ChecksumAlgorithm::XXH64:   return QStringLiteral("XXH64");
		case ChecksumAlgorithm::XXH3:     return QStringLiteral("XXH3");
		case ChecksumAlgorithm::XXH128:   return QStringLiteral("XXH128");
		case ChecksumAlgorithm::BLAKE3:   return QStringLiteral("BLAKE3");
		case ChecksumAlgorithm::SHA256:   return QStringLiteral("SHA256");
		case ChecksumAlgorithm::FileSize: return QStringLiteral("FileSize");
		}
		return QCoreApplication::translate("StatisticsService", "Unknown");
	}

} 



namespace {

	QString formatFileExtensionHtml(const QString& extension)
	{
		return extension.isEmpty() ? QStringLiteral("-") : extension.toUpper().toHtmlEscaped();
	}

	  
	QString generateFormatDistributionTables(const QMap<QString, int>& formatDist,
	                                          const QString& style,
	                                          const QString& specialFormatsLabel)
	{
		if (formatDist.isEmpty()) return QString();

		constexpr int COLS_PER_ROW = 10;

		
		QList<QPair<QString, int>> entries;
		bool hasEmpty = false;
		int emptyCount = 0;
		for (auto it = formatDist.constBegin(); it != formatDist.constEnd(); ++it) {
			if (it.key().isEmpty()) {
				hasEmpty = true;
				emptyCount = it.value();
			} else {
				entries.append({it.key(), it.value()});
			}
		}
		if (hasEmpty) {
			entries.append({QString(), emptyCount});
		}

		bool isPreview = (style == "preview");
		QString html;
		QTextStream out(&html);

		int totalEntries = entries.size();
		for (int chunk = 0; chunk < totalEntries; chunk += COLS_PER_ROW) {
			int end = qMin(chunk + COLS_PER_ROW, totalEntries);
			int colCount = end - chunk;

			if (isPreview) {
				
				out << "<table width=\"100%\" border=\"1\" cellspacing=\"0\" cellpadding=\"8\" bgcolor=\"#1e1e1e\" bordercolor=\"#3c3c3c\">\n";
				out << "<tr bgcolor=\"#1e1e1e\">";
				for (int i = chunk; i < end; ++i) {
					const QString label = (entries[i].first.isEmpty() ? specialFormatsLabel : entries[i].first.toUpper()).toHtmlEscaped();
					out << "<th width=\"" << (100 / COLS_PER_ROW) << "%\"><font color=\"#7c4dff\">" << label << "</font></th>";
				}
				
				for (int i = colCount; i < COLS_PER_ROW; ++i) {
					out << "<th width=\"" << (100 / COLS_PER_ROW) << "%\"></th>";
				}
				out << "</tr>\n<tr>";
				for (int i = chunk; i < end; ++i) {
					out << "<td align=\"center\"><font color=\"#ffffff\"><b>" << entries[i].second << "</b></font></td>";
				}
				for (int i = colCount; i < COLS_PER_ROW; ++i) {
					out << "<td></td>";
				}
				out << "</tr>\n</table>\n";
			} else {
				
				out << "        <table width=\"100%\">\n";
				out << "            <tr>";
				for (int i = chunk; i < end; ++i) {
					const QString label = (entries[i].first.isEmpty() ? specialFormatsLabel : entries[i].first.toUpper()).toHtmlEscaped();
					out << "<th width=\"" << (100 / COLS_PER_ROW) << "%\">" << label << "</th>";
				}
				for (int i = colCount; i < COLS_PER_ROW; ++i) {
					out << "<th width=\"" << (100 / COLS_PER_ROW) << "%\"></th>";
				}
				out << "</tr>\n            <tr>";
				for (int i = chunk; i < end; ++i) {
					out << "<td><span class=\"stat-value\">" << entries[i].second << "</span></td>";
				}
				for (int i = colCount; i < COLS_PER_ROW; ++i) {
					out << "<td></td>";
				}
				out << "</tr>\n";
				out << "        </table>\n";
			}

			
			if (end < totalEntries) {
				out << "<br/>\n";
			}
		}

		return html;
	}

} 



namespace {

	  
	QString generateExportCSS()
	{
		return QStringLiteral(
			"        * { box-sizing: border-box; }\n"
			"        body { font-family: -apple-system, 'Segoe UI', 'Microsoft YaHei', Arial, sans-serif; margin: 0; padding: 20px; background-color: #1e1e1e; color: #cccccc; }\n"
			"        .container { width: 1200px; margin: 0 auto; }\n"
			"        .report-header { text-align: center; margin-bottom: 30px; padding: 20px 0; border-bottom: 2px solid #3c3c3c; }\n"
			"        .report-title { display: inline-flex; align-items: center; gap: 15px; }\n"
			"        .report-icon { width: 52px; height: 52px; background: linear-gradient(135deg, #7c4dff 0%, #6e4c9e 50%, #ff9800 100%); border-radius: 14px; display: flex; align-items: center; justify-content: center; font-size: 26px; box-shadow: 0 6px 20px rgba(124, 77, 255, 0.4), 0 2px 8px rgba(255, 152, 0, 0.3); }\n"
			"        h1 { color: #ffffff; margin: 0; font-size: 1.8em; font-weight: 600; }\n"
			"        h2 { color: #e8a855; margin: 25px 0 15px 0; font-size: 1em; font-weight: 600; padding-left: 10px; border-left: 3px solid #e8a855; }\n"
			"        table { width: 100%; table-layout: fixed; border-collapse: collapse; margin: 15px 0; background-color: #1e1e1e; border: 1px solid #3c3c3c; }\n"
			"        th { padding: 8px 10px; text-align: center; background-color: #1e1e1e; color: #7c4dff; border: 1px solid #3c3c3c; font-weight: 600; font-size: 0.8em; overflow: hidden; text-overflow: ellipsis; }\n"
			"        td { padding: 6px 10px; border: 1px solid #3c3c3c; text-align: center; font-size: 0.8em; overflow: hidden; text-overflow: ellipsis; }\n"
			"        .stat-value { font-size: 1.3em; font-weight: bold; color: #ffffff; }\n"
			"        .timestamp { color: #909090; font-size: 0.85em; margin-top: 30px; text-align: center; border-top: 1px solid #3c3c3c; padding-top: 15px; }\n"
			"        .status-completed { color: #73c991; font-weight: 600; }\n"
			"        .status-failed { color: #f14c4c; font-weight: 600; }\n"
			"        .status-running { color: #569cd6; font-weight: 600; }\n"
			"        .status-pending { color: #909090; }\n"
"        .status-scanning { color: #569cd6; font-style: italic; }\n"
"        .status-paused { color: #e8a855; }\n"
"        .status-waiting { color: #c586c0; }\n"
"        .status-archived { color: #608b4e; }\n"
			"        .task-section { background-color: #1e1e1e; border: 1px solid #3c3c3c; margin: 20px 0; }\n"
			"        .task-header { background-color: #1e1e1e; padding: 10px 15px; border-bottom: 1px solid #3c3c3c; }\n"
			"        .task-title { color: #e8a855; font-size: 0.9em; font-weight: 600; margin: 0; }\n"
			"        .checksum { font-family: 'Consolas', monospace; color: #909090; word-break: break-all; }\n"
			"        .task-table td:nth-child(2) { text-align: left; }\n"
			"        .task-table td:nth-child(3) { text-align: right; }\n"
			"        .task-table td:nth-child(4) { text-align: right; }\n"
			"        .task-table td:nth-child(8) { text-align: right; }\n"
			"        .task-table th { white-space: nowrap; }\n"
			"        .task-table td { white-space: nowrap; }\n"
			"        .task-section td:nth-child(2) { text-align: left; word-break: break-all; }\n"
			"        .task-section td:nth-child(4) { text-align: right; }\n"
			"        .task-section td:nth-child(5) { text-align: center; word-break: break-all; }\n"
			"        .part-info { color: #909090; text-align: center; margin: 10px 0; font-size: 0.9em; }\n"
		);
	}

} 



StatisticsService::StatisticsService(TaskRepository* repository, QObject* parent)
	: QObject(parent)
	, m_repository(repository)
{
}

StatisticsService::~StatisticsService()
{
}



SummaryStatistics StatisticsService::calculateSummary(const QStringList& taskIds)
{
	SummaryStatistics summary;

	
	if (taskIds.isEmpty()) {
		qDebug() << "StatisticsService: No task IDs provided for summary calculation";
		emit calculationCompleted();
		return summary;
	}

	if (!m_repository) {
		QString error = "Repository not available";
		qWarning() << "StatisticsService:" << error;
		emit errorOccurred(error);
		return summary;
	}

	
	
	bool queryOk = false;
	QList<TaskRecord> records = m_repository->getTasksByIds(taskIds, &queryOk);
	if (!queryOk) {
		QString error = tr("Failed to query selected tasks");
		qWarning() << "StatisticsService:" << error;
		emit errorOccurred(error);
		return summary;
	}
	const int requestedTaskCount = QSet<QString>(taskIds.begin(), taskIds.end()).size();
	if (records.size() < requestedTaskCount) {
		qWarning() << "StatisticsService:" << (requestedTaskCount - records.size())
		           << "selected task(s) unavailable and excluded from summary";
	}

	bool distOk = false;
	QMap<QString, QMap<QString, int>> allFormatDistributions = m_repository->getFileFormatDistributionBatch(taskIds, &distOk);
	if (!distOk) {
		emit errorOccurred(tr("Failed to query file format distribution"));
		return summary;
	}

	QStringList recordIds;
	for (const TaskRecord& r : records) recordIds.append(r.id);
	QMap<QString, QMap<QString, SubTaskTimeRecord>> allSubTaskTimes = m_repository->getSubTaskTimeRecordsBatch(recordIds);

	for (const TaskRecord& record : records) {
		summary.taskCount++;
		summary.totalFiles += record.totalFiles;
		summary.successFiles += record.successFiles;
		summary.failedFiles += record.failedFiles;
		summary.skippedFiles += record.skippedFiles;
		summary.totalBytes += record.totalBytes;
		summary.copiedBytes += record.copiedBytes;
		summary.totalAvgSpeedMBps += record.avgSpeedMBps;

		if (record.copyDurationMs > 0) {
			summary.totalDurationSeconds += record.copyDurationMs / 1000.0;
		} else {
			
			
			const double subSeconds = calcDurationFromSubTaskRecords(allSubTaskTimes.value(record.id));
			if (subSeconds > 0.0) {
				summary.totalDurationSeconds += subSeconds;
			} else if (record.startedAt.isValid() && record.completedAt.isValid()) {
				summary.totalDurationSeconds += record.startedAt.msecsTo(record.completedAt) / 1000.0;
			}
		}

		QMap<QString, int> taskFormats = allFormatDistributions.value(record.id);
		mergeFormatDistribution(summary.formatDistribution, taskFormats);
	}

	
	summary.calculateSuccessRate();
	summary.calculateAverageSpeed();

	qDebug() << "StatisticsService: Summary calculated for" << fmtNum(summary.taskCount) << "tasks"
		<< "totalFiles:" << fmtNum(summary.totalFiles)
		<< "successRate:" << summary.successRate << "%";

	emit calculationCompleted();
	return summary;
}

QList<TaskStatistics> StatisticsService::getTaskStatistics(const QStringList& taskIds, bool* queryOk)
{
	QList<TaskStatistics> result;
	if (queryOk) *queryOk = true;

	
	if (taskIds.isEmpty()) {
		qDebug() << "StatisticsService: No task IDs provided for task statistics";
		return result;
	}

	if (!m_repository) {
		if (queryOk) *queryOk = false;
		QString error = "Repository not available";
		qWarning() << "StatisticsService:" << error;
		emit errorOccurred(error);
		return result;
	}

	
	
	bool recordsOk = false;
	QList<TaskRecord> records = m_repository->getTasksByIds(taskIds, &recordsOk);
	if (!recordsOk) {
		if (queryOk) *queryOk = false;
		QString error = tr("Failed to query selected tasks");
		qWarning() << "StatisticsService:" << error;
		emit errorOccurred(error);
		return result;
	}

	
	
	
	bool formatQueryOk = true;
	QMap<QString, QMap<QString, int>> batchFormatDist =
		m_repository->getFileFormatDistributionBatch(taskIds, &formatQueryOk);
	if (!formatQueryOk) {
		if (queryOk) *queryOk = false;
		QString error = tr("Failed to query file format distribution");
		qWarning() << "StatisticsService:" << error;
		emit errorOccurred(error);
		return QList<TaskStatistics>();
	}
	QMap<QString, QMap<QString, SubTaskTimeRecord>> allSubTaskTimes = m_repository->getSubTaskTimeRecordsBatch(taskIds);

	for (const TaskRecord& record : records) {
		
		TaskStatistics stats = TaskStatistics::fromTaskRecord(record);
		applyTaskRowDurationFallback(stats, allSubTaskTimes.value(record.id));

		
		stats.formatDistribution = batchFormatDist.value(record.id);

		result.append(stats);
	}

	
	std::sort(result.begin(), result.end(), [](const TaskStatistics& a, const TaskStatistics& b) {
		
		if (!a.startedAt.isValid() && !b.startedAt.isValid()) return false;
		if (!a.startedAt.isValid()) return false;
		if (!b.startedAt.isValid()) return true;
		return a.startedAt < b.startedAt;
		});

	qDebug() << "StatisticsService: Retrieved statistics for" << result.size() << "tasks";
	return result;
}

QMap<QString, int> StatisticsService::getFileFormatDistribution(const QStringList& taskIds)
{
	QMap<QString, int> distribution;

	
	if (taskIds.isEmpty()) {
		qDebug() << "StatisticsService: No task IDs provided for format distribution";
		return distribution;
	}

	if (!m_repository) {
		QString error = "Repository not available";
		qWarning() << "StatisticsService:" << error;
		emit errorOccurred(error);
		return distribution;
	}

	
	
	bool distOk = false;
	QMap<QString, QMap<QString, int>> allFormatDistributions = m_repository->getFileFormatDistributionBatch(taskIds, &distOk);
	if (!distOk) {
		emit errorOccurred(tr("Failed to query file format distribution"));
		return distribution;
	}
	for (auto it = allFormatDistributions.constBegin(); it != allFormatDistributions.constEnd(); ++it) {
		mergeFormatDistribution(distribution, it.value());
	}

	qDebug() << "StatisticsService: Format distribution calculated with"
		<< distribution.size() << "unique formats";
	return distribution;
}



QString StatisticsService::generatePreviewHTML(const QStringList& taskIds, int filePage, int filePageSize,
                                               bool* queryOk)
{
	if (taskIds.isEmpty()) {
		if (queryOk) *queryOk = false;
		emit errorOccurred(tr("Invalid report preview parameters"));
		return QString();
	}
	if (!m_repository) {
		if (queryOk) *queryOk = false;
		return QString();
	}
	if (filePageSize <= 0) filePageSize = 100;

	QString html;
	QTextStream stream(&html);

	
	bool statsOk = false;
	QList<TaskStatistics> taskStats = getTaskStatistics(taskIds, &statsOk);
	if (queryOk) *queryOk = statsOk;
	if (!statsOk) return QString();

	QStringList statIds;
	for (const TaskStatistics& s : taskStats) statIds.append(s.taskId);
	const int missingTaskCount = QSet<QString>(taskIds.begin(), taskIds.end()).size()
		- QSet<QString>(statIds.begin(), statIds.end()).size();
	QMap<QString, QMap<QString, SubTaskTimeRecord>> allSubTaskTimes = m_repository->getSubTaskTimeRecordsBatch(statIds);

	SummaryStatistics summary;
	summary.taskCount = taskStats.size();
	for (const TaskStatistics& stats : taskStats) {
		summary.totalFiles += stats.totalFiles;
		summary.successFiles += stats.successFiles;
		summary.failedFiles += stats.failedFiles;
		summary.totalBytes += stats.totalBytes;
		summary.copiedBytes += stats.copiedBytes;
		summary.totalAvgSpeedMBps += stats.avgSpeedMBps;
		if (stats.durationMs > 0) {
			summary.totalDurationSeconds += stats.durationMs / 1000.0;
		} else {
			
			const double subSeconds = calcDurationFromSubTaskRecords(allSubTaskTimes.value(stats.taskId));
			if (subSeconds > 0.0) {
				summary.totalDurationSeconds += subSeconds;
			} else if (stats.startedAt.isValid() && stats.completedAt.isValid()) {
				summary.totalDurationSeconds += stats.startedAt.msecsTo(stats.completedAt) / 1000.0;
			}
		}
		mergeFormatDistribution(summary.formatDistribution, stats.formatDistribution);
	}
	summary.calculateSuccessRate();
	summary.calculateAverageSpeed();

	
	qint64 totalFiles = 0;  
	struct TaskFileInfo { QString taskId; QString taskName; int fileCount; ChecksumAlgorithm algo; };
	QList<TaskFileInfo> taskFileInfos;

	for (const TaskStatistics& stats : taskStats) {
		
		bool countOk = true;
		int count = m_repository->getFileRecordCount(stats.taskId, &countOk);
		if (!countOk) {
			if (queryOk) *queryOk = false;
			QString error = tr("Failed to query file records");
			qWarning() << "StatisticsService:" << error;
			emit errorOccurred(error);
			return QString();
		}
		if (count > 0) {
			
			taskFileInfos.append({ stats.taskId, stats.taskName, count, stats.checksumAlgorithm });
			totalFiles += count;
		}
	}

	
	const qint64 totalPages64 = (totalFiles + filePageSize - 1) / filePageSize;
	int totalPages = static_cast<int>(qMin<qint64>(qMax<qint64>(totalPages64, 1),
	                                              (std::numeric_limits<int>::max)()));
	const bool showFileDetails = (filePage >= 0);
		if (filePage < 0) filePage = 0;
	if (filePage >= totalPages) filePage = totalPages - 1;

	
	stream << "<html><head><meta charset=\"UTF-8\"></head><body bgcolor=\"#1e1e1e\">\n";

	
	if (filePage == 0) {
		
		stream << "<p align=\"center\"><font size=\"5\" color=\"#ffffff\"><b>" << tr("Task Summary Report (Preview)") << "</b></font></p>\n";
		stream << "<hr color=\"#3c3c3c\">\n";
		if (missingTaskCount > 0) {
			stream << "<p><font color=\"#e8a855\"><b>"
			       << tr("Warning: %1 selected task(s) were unavailable and excluded from this report.").arg(missingTaskCount)
			       << "</b></font></p>\n";
		}

		
		stream << "<p><font size=\"3\" color=\"#e8a855\"><b>" << tr("Overall Statistics") << "</b></font></p>\n";
		stream << "<table width=\"100%\" border=\"1\" cellspacing=\"0\" cellpadding=\"8\" bgcolor=\"#1e1e1e\" bordercolor=\"#3c3c3c\">\n";
		stream << "<tr bgcolor=\"#1e1e1e\">";
		stream << "<th width=\"20%\"><font color=\"#7c4dff\">" << tr("Tasks") << "</font></th>";
		stream << "<th width=\"20%\"><font color=\"#7c4dff\">" << tr("Total Files") << "</font></th>";
		stream << "<th width=\"20%\"><font color=\"#7c4dff\">" << tr("Total Size") << "</font></th>";
		stream << "<th width=\"20%\"><font color=\"#7c4dff\">" << tr("Total Duration") << "</font></th>";
		stream << "<th width=\"20%\"><font color=\"#7c4dff\">" << tr("Avg Speed") << "</font></th>";
		stream << "</tr>\n";
		stream << "<tr>";
		stream << "<td align=\"center\"><font size=\"4\" color=\"#ffffff\"><b>" << fmtNum(summary.taskCount) << "</b></font></td>";
		stream << "<td align=\"center\"><font size=\"4\" color=\"#ffffff\"><b>" << fmtNum(summary.totalFiles) << "</b></font></td>";
		stream << "<td align=\"center\"><font size=\"4\" color=\"#ffffff\"><b>" << formatBytes(summary.totalBytes) << "</b></font></td>";
		stream << "<td align=\"center\"><font size=\"4\" color=\"#ffffff\"><b>" << formatDuration(summary.totalDurationSeconds) << "</b></font></td>";
		stream << "<td align=\"center\"><font size=\"4\" color=\"#ffffff\"><b>" << QString::number(summary.averageSpeedMBps, 'f', 2) << " MB/s</b></font></td>";
		stream << "</tr>\n";
		stream << "</table>\n";

		
		if (!summary.formatDistribution.isEmpty()) {
			stream << "<p><font size=\"3\" color=\"#e8a855\"><b>" << tr("File Format Distribution") << "</b></font></p>\n";
			stream << generateFormatDistributionTables(summary.formatDistribution, "preview", tr("Special Formats"));
		}

		
		if (!taskStats.isEmpty()) {
			stream << "<p><font size=\"3\" color=\"#e8a855\"><b>" << tr("Task Statistics") << "</b></font></p>\n";
			stream << "<table width=\"100%\" border=\"1\" cellspacing=\"0\" cellpadding=\"6\" bgcolor=\"#1e1e1e\" bordercolor=\"#3c3c3c\">\n";
			stream << "<tr bgcolor=\"#1e1e1e\">";
			stream << "<th width=\"7%\"><font color=\"#7c4dff\">" << tr("No.") << "</font></th>";
			stream << "<th width=\"16%\"><font color=\"#7c4dff\">" << tr("Task Name") << "</font></th>";
			stream << "<th width=\"7%\"><font color=\"#7c4dff\">" << tr("Files") << "</font></th>";
			stream << "<th width=\"9%\"><font color=\"#7c4dff\">" << tr("Data Size") << "</font></th>";
			stream << "<th width=\"14%\"><font color=\"#7c4dff\">" << tr("Created Time") << "</font></th>";
			stream << "<th width=\"14%\"><font color=\"#7c4dff\">" << tr("Start Time") << "</font></th>";
			stream << "<th width=\"14%\"><font color=\"#7c4dff\">" << tr("End Time") << "</font></th>";
			stream << "<th width=\"10%\"><font color=\"#7c4dff\">" << tr("Duration") << "</font></th>";
			stream << "<th width=\"9%\"><font color=\"#7c4dff\">" << tr("Backups") << "</font></th>";
			stream << "</tr>\n";

			int taskIndex = 1;
			for (const TaskStatistics& stats : taskStats) {
				
				int completedBackups = allSubTaskTimes.value(stats.taskId).size();

				stream << "<tr>";
				stream << "<td align=\"center\"><font color=\"#cccccc\">" << taskIndex++ << "</font></td>";
				stream << "<td><font color=\"#cccccc\">" << truncateTaskName(stats.taskName).toHtmlEscaped() << "</font></td>";
				stream << "<td align=\"right\"><font color=\"#cccccc\">" << fmtNum(stats.totalFiles) << "</font></td>";
				stream << "<td align=\"right\"><font color=\"#cccccc\">" << formatBytes(stats.totalBytes) << "</font></td>";
				stream << "<td align=\"center\"><font color=\"#cccccc\">" << (stats.createdAt.isValid() ? stats.createdAt.toString("yyyy-MM-dd HH:mm:ss") : "-") << "</font></td>";
				stream << "<td align=\"center\"><font color=\"#cccccc\">" << (stats.startedAt.isValid() ? stats.startedAt.toString("yyyy-MM-dd HH:mm:ss") : "-") << "</font></td>";
				stream << "<td align=\"center\"><font color=\"#cccccc\">" << (stats.completedAt.isValid() ? stats.completedAt.toString("yyyy-MM-dd HH:mm:ss") : "-") << "</font></td>";
				stream << "<td align=\"right\"><font color=\"#cccccc\">" << formatDuration(stats.durationSeconds) << "</font></td>";
				stream << "<td align=\"center\"><font color=\"#cccccc\">" << completedBackups << "</font></td>";
				stream << "</tr>\n";
			}
			stream << "</table>\n";
		}
	}

	
	if (showFileDetails && totalFiles > 0) {
		stream << "<p><font size=\"3\" color=\"#e8a855\"><b>" << tr("File Details") << "</b></font>";
		stream << " <font color=\"#909090\" size=\"2\">(" << tr("%1 files total").arg(fmtNum(totalFiles));
		if (totalPages > 1) {
			stream << ", " << tr("page %1/%2").arg(filePage + 1).arg(totalPages);
		}
		stream << ")</font>";
		stream << "</p>\n";
	}

	if (showFileDetails && totalFiles > 0) {
		
		int globalOffset = filePage * filePageSize;
		int remaining = filePageSize;
		int globalIndex = 0;  

		for (const TaskFileInfo& tfi : taskFileInfos) {
			if (remaining <= 0) break;

			if (globalIndex + tfi.fileCount <= globalOffset) {
				
				globalIndex += tfi.fileCount;
				continue;
			}

			
			int taskOffset = 0;
			if (globalIndex < globalOffset) {
				taskOffset = globalOffset - globalIndex;
			}
			int taskLimit = qMin(remaining, tfi.fileCount - taskOffset);

			
			stream << "<p><font color=\"#e8a855\">" << tr("Task: ") << truncateTaskName(tfi.taskName).toHtmlEscaped()
				<< " (" << tr("%1 files").arg(fmtNum(tfi.fileCount)) << ")</font></p>\n";
			stream << "<table width=\"100%\" border=\"1\" cellspacing=\"0\" cellpadding=\"5\" bgcolor=\"#1e1e1e\" bordercolor=\"#3c3c3c\">\n";
			stream << "<tr bgcolor=\"#1e1e1e\">";
			stream << "<th width=\"12%\"><font color=\"#7c4dff\">" << tr("No.") << "</font></th>";
			stream << "<th width=\"28%\"><font color=\"#7c4dff\">" << tr("File Name") << "</font></th>";
			stream << "<th width=\"8%\"><font color=\"#7c4dff\">" << tr("Format") << "</font></th>";
			stream << "<th width=\"12%\"><font color=\"#7c4dff\">" << tr("Size") << "</font></th>";
			stream << "<th width=\"20%\"><font color=\"#7c4dff\">" << tr("Checksum") << " (" << checksumAlgorithmDisplayName(tfi.algo) << ")</font></th>";
			stream << "<th width=\"20%\"><font color=\"#7c4dff\">" << tr("Completed Time") << "</font></th>";
			stream << "</tr>\n";

			int noFontSize = 3;  
			if (totalFiles >= 1000000) noFontSize = 2;

			
			
			bool pageQueryOk = true;
			QList<FileRecord> pageFiles = m_repository->getFileRecordsPaginated(tfi.taskId, taskOffset, taskLimit, &pageQueryOk);
			if (!pageQueryOk) {
				if (queryOk) *queryOk = false;
				QString error = tr("Failed to query file records");
				qWarning() << "StatisticsService:" << error;
				emit errorOccurred(error);
				return QString();
			}
			int displayIndex = taskOffset + 1;  
			for (const FileRecord& file : pageFiles) {
				QString displayName = file.fileName;
				if (displayName.length() > 35) {
					displayName = displayName.left(32); if (!displayName.isEmpty() && displayName.at(displayName.size() - 1).isHighSurrogate()) displayName.chop(1); displayName += QStringLiteral("...");
				}

				stream << "<tr>";
				stream << "<td align=\"center\"><font size=\"" << noFontSize << "\" color=\"#cccccc\">" << displayIndex++ << "</font></td>";
				stream << "<td><font color=\"#cccccc\">" << displayName.toHtmlEscaped() << "</font></td>";
				stream << "<td align=\"center\"><font color=\"#cccccc\">" << formatFileExtensionHtml(file.fileExtension) << "</font></td>";
				stream << "<td align=\"right\"><font color=\"#cccccc\">" << formatBytes(file.fileSize) << "</font></td>";
				stream << "<td align=\"center\"><font size=\"2\" color=\"#cccccc\">" << (file.checksum.isEmpty() ? "-" : formatChecksumDisplay(file.checksum, file.checksumType).toHtmlEscaped()) << "</font></td>";
				stream << "<td align=\"center\"><font color=\"#cccccc\">" << (file.checksumDate.isValid() ? file.checksumDate.toString("yyyy-MM-dd HH:mm:ss") : "-") << "</font></td>";
				stream << "</tr>\n";
			}
			stream << "</table><br>\n";

			remaining -= taskLimit;
			globalIndex += tfi.fileCount;
		}
	}

	
	stream << "<p align=\"center\"><font color=\"#909090\" size=\"2\">" << tr("Report generated: ")
		<< QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss") << "</font></p>\n";
	stream << "</body></html>\n";

	return html;
}

int StatisticsService::getTotalFileCount(const QStringList& taskIds)
{
	
	qint64 total = 0;
	if (!m_repository) return 0;
	QSet<QString> uniqueIds(taskIds.begin(), taskIds.end());
	for (const QString& taskId : uniqueIds) {
		
		
		total += m_repository->getFileRecordCount(taskId);
	}
	return static_cast<int>(qMin<qint64>(total, (std::numeric_limits<int>::max)()));
}

static bool areThreadDbsUsable(const QList<QSqlDatabase>& threadDbs)
{
	if (threadDbs.isEmpty()) return false;
	for (const QSqlDatabase& db : threadDbs) {
		if (!db.isValid() || !db.isOpen()) return false;
	}
	return true;
}

int StatisticsService::getTotalFileCount(const QStringList& taskIds, const QList<QSqlDatabase>& threadDbs)
{
	
	qint64 total = 0;
	constexpr int BATCH_SIZE = 500;
	if (taskIds.isEmpty()) return 0;
	if (!areThreadDbsUsable(threadDbs)) return -1;

	for (int batchStart = 0; batchStart < taskIds.size(); batchStart += BATCH_SIZE) {
		QStringList batch = taskIds.mid(batchStart, BATCH_SIZE);
		QStringList placeholders;
		for (int i = 0; i < batch.size(); ++i) placeholders << "?";
		QString inClause = placeholders.join(",");

		for (const QSqlDatabase& db : threadDbs) {
			QSqlQuery query(db);
			query.prepare(QString("SELECT COUNT(*) FROM file_records WHERE task_id IN (%1)")
				.arg(inClause));
			for (const QString& id : batch) query.addBindValue(id);
			if (!query.exec() || !query.next()) return -1;
			total += query.value(0).toLongLong();
		}
	}
	return static_cast<int>(qMin<qint64>(total, (std::numeric_limits<int>::max)()));
}




static QList<TaskRecord> queryTasksByIds(const QStringList& taskIds, const QList<QSqlDatabase>& threadDbs,
	bool* queryOk)
{
	QList<TaskRecord> results;
	if (queryOk) *queryOk = false;
	if (taskIds.isEmpty()) {
		if (queryOk) *queryOk = true;
		return results;
	}
	if (!areThreadDbsUsable(threadDbs)) return results;

	QSet<QString> found;
	constexpr int BATCH_SIZE = 500;

	for (int batchStart = 0; batchStart < taskIds.size(); batchStart += BATCH_SIZE) {
		QStringList batch = taskIds.mid(batchStart, BATCH_SIZE);
		QStringList placeholders;
		for (int i = 0; i < batch.size(); ++i) placeholders << "?";
		QString inClause = placeholders.join(",");

		for (const QSqlDatabase& db : threadDbs) {
			QSqlQuery query(db);
			query.prepare(QString("SELECT id, name, total_files, success_files, failed_files, skipped_files, "
				"total_bytes, copied_bytes, copy_duration_ms, avg_speed_mbps, "
				"created_at, started_at, completed_at, checksum_algorithm, status "
				"FROM tasks WHERE id IN (%1)").arg(inClause));
			for (const QString& id : batch) query.addBindValue(id);
			if (!query.exec()) return QList<TaskRecord>();
			while (query.next()) {
				QString id = query.value(0).toString();
				if (found.contains(id)) continue;
				found.insert(id);
				TaskRecord r;
				r.id = id;
				r.name = query.value(1).toString();
				r.totalFiles = query.value(2).toInt();
				r.successFiles = query.value(3).toInt();
				r.failedFiles = query.value(4).toInt();
				r.skippedFiles = query.value(5).toInt();
				r.totalBytes = query.value(6).toLongLong();
				r.copiedBytes = query.value(7).toLongLong();
				r.copyDurationMs = query.value(8).toLongLong();
				r.avgSpeedMBps = query.value(9).toDouble();
				QString s;
				s = query.value(10).toString(); if (!s.isEmpty()) r.createdAt = QDateTime::fromString(s, Qt::ISODate);
				s = query.value(11).toString(); if (!s.isEmpty()) r.startedAt = QDateTime::fromString(s, Qt::ISODateWithMs);
				s = query.value(12).toString(); if (!s.isEmpty()) r.completedAt = QDateTime::fromString(s, Qt::ISODateWithMs);
				r.checksumAlgorithm = safeChecksumAlgorithm(query.value(13).toInt());
				
				
				
				
				
				
				switch (query.value(14).toInt()) {
				case 1: r.status = Task::Status::Pending; break;   
				case 2: r.status = Task::Status::Running; break;   
				case 3: r.status = Task::Status::Paused; break;    
				case 4: r.status = Task::Status::Completed; break;
				case 5: r.status = Task::Status::Failed; break;    
				case 6: r.status = Task::Status::Pending; break;   
				default: r.status = Task::Status::Pending; break;  
				}
				results.append(r);
			}
			if (found.size() >= taskIds.size()) break;
		}
	}
	if (queryOk) *queryOk = true;
	return results;
}


static QMap<QString, int> queryFormatDistribution(const QString& taskId, const QList<QSqlDatabase>& threadDbs,
	bool* queryOk)
{
	QMap<QString, int> dist;
	if (queryOk) *queryOk = false;
	if (!areThreadDbsUsable(threadDbs)) return dist;
	for (const QSqlDatabase& db : threadDbs) {
		QSqlQuery query(db);
		query.prepare("SELECT file_extension, COUNT(*) FROM file_records WHERE task_id = ? GROUP BY file_extension");
		query.addBindValue(taskId);
		if (!query.exec()) return QMap<QString, int>();
		while (query.next()) {
			dist[query.value(0).toString().toLower()] += query.value(1).toInt();
		}
	}
	if (queryOk) *queryOk = true;
	return dist;
}


static int queryFileRecordCount(const QString& taskId, const QList<QSqlDatabase>& threadDbs, bool* queryOk)
{
	int total = 0;
	if (queryOk) *queryOk = false;
	if (!areThreadDbsUsable(threadDbs)) return total;
	for (const QSqlDatabase& db : threadDbs) {
		QSqlQuery query(db);
		query.prepare("SELECT COUNT(*) FROM file_records WHERE task_id = ?");
		query.addBindValue(taskId);
		if (!query.exec() || !query.next()) return 0;
		total += query.value(0).toInt();
	}
	if (queryOk) *queryOk = true;
	return total;
}


static QMap<QString, QMap<QString, SubTaskTimeRecord>> querySubTaskTimeRecordsBatch(
	const QStringList& taskIds, const QList<QSqlDatabase>& threadDbs, bool* queryOk)
{
	QMap<QString, QMap<QString, SubTaskTimeRecord>> result;
	if (queryOk) *queryOk = false;
	if (taskIds.isEmpty()) {
		if (queryOk) *queryOk = true;
		return result;
	}
	if (!areThreadDbsUsable(threadDbs)) return result;

	constexpr int BATCH_SIZE = 500;

	for (int batchStart = 0; batchStart < taskIds.size(); batchStart += BATCH_SIZE) {
		QStringList batch = taskIds.mid(batchStart, BATCH_SIZE);
		QStringList placeholders;
		for (int i = 0; i < batch.size(); ++i) placeholders << "?";
		QString inClause = placeholders.join(",");

		for (const QSqlDatabase& db : threadDbs) {
			QSqlQuery query(db);
			query.prepare(QString("SELECT task_id, subtask_id, started_at, completed_at, duration_ms, avg_speed_mbps "
				"FROM subtask_time_records WHERE task_id IN (%1)").arg(inClause));
			for (const QString& id : batch) query.addBindValue(id);
			if (!query.exec()) return QMap<QString, QMap<QString, SubTaskTimeRecord>>();
			while (query.next()) {
				SubTaskTimeRecord rec;
				QString tid = query.value(0).toString();
				QString sid = query.value(1).toString();
				QString st = query.value(2).toString();
				if (!st.isEmpty()) rec.startTime = QDateTime::fromString(st, Qt::ISODateWithMs);
				QString et = query.value(3).toString();
				if (!et.isEmpty()) rec.endTime = QDateTime::fromString(et, Qt::ISODateWithMs);
				rec.durationMs = query.value(4).toLongLong();
				rec.avgSpeedMBps = query.value(5).toDouble();
				result[tid][sid] = rec;
			}
		}
	}
	if (queryOk) *queryOk = true;
	return result;
}


static QList<FileRecord> queryFileRecordsPaginated(const QString& taskId, int offset, int limit,
	const QList<QSqlDatabase>& threadDbs, bool* queryOk)
{
	QList<FileRecord> results;
	if (queryOk) *queryOk = false;
	if (!areThreadDbsUsable(threadDbs)) return results;
	if (limit <= 0) {
		if (queryOk) *queryOk = true;
		return results;
	}
	
	
	
	int shardStart = 0;
	int remaining = limit;
	for (const QSqlDatabase& db : threadDbs) {
		if (remaining <= 0) break;

		QSqlQuery countQuery(db);
		countQuery.prepare("SELECT COUNT(*) FROM file_records WHERE task_id = ?");
		countQuery.addBindValue(taskId);
		if (!countQuery.exec() || !countQuery.next()) return QList<FileRecord>();
		const int shardCount = countQuery.value(0).toInt();
		const int shardStartBefore = shardStart;
		shardStart += shardCount;
		
		if (shardStartBefore + shardCount <= offset) continue;
		const int localOffset = qMax(0, offset - shardStartBefore);
		const int localLimit = qMin(remaining, shardCount - localOffset);

		QSqlQuery query(db);
		query.prepare("SELECT id, task_id, subtask_id, file_path, file_name, file_extension, file_size, "
			"bytes_copied, progress, status, error_message, "
			"checksum, checksum_type, checksum_date, destination_path, created_date "
			"FROM file_records WHERE task_id = ? ORDER BY id LIMIT ? OFFSET ?");
		query.addBindValue(taskId);
		query.addBindValue(localLimit);
		query.addBindValue(localOffset);
		if (!query.exec()) return QList<FileRecord>();
		while (query.next()) {
			FileRecord fr;
			fr.id = query.value(0).toLongLong();
			fr.taskId = query.value(1).toString();
			fr.subtaskId = query.value(2).toString();
			fr.filePath = query.value(3).toString();
			fr.fileName = query.value(4).toString();
			fr.fileExtension = query.value(5).toString();
			fr.fileSize = query.value(6).toLongLong();
			fr.bytesCopied = query.value(7).toLongLong();
			fr.progress = query.value(8).toDouble();
			fr.status = safeFileStatus(query.value(9).toInt());
			fr.errorMessage = query.value(10).toString();
			fr.checksum = query.value(11).toString();
			fr.checksumType = safeChecksumAlgorithm(query.value(12).toInt());
			QString cd = query.value(13).toString();
			if (!cd.isEmpty()) fr.checksumDate = QDateTime::fromString(cd, Qt::ISODate);
			fr.destinationPath = query.value(14).toString();
			QString crd = query.value(15).toString();
			if (!crd.isEmpty()) fr.createdDate = QDateTime::fromString(crd, Qt::ISODate);
			results.append(fr);
		}
		remaining -= results.size();
	}

	if (queryOk) *queryOk = true;
	return results;
}

QString StatisticsService::generatePreviewHTML(const QStringList& taskIds, int filePage, int filePageSize,
	const QList<QSqlDatabase>& threadDbs,
	const ProgressCallback& progress,
	const std::atomic<bool>* cancelFlag)
{
	if (filePageSize <= 0) filePageSize = 100;

	QString html;
	QTextStream stream(&html);

	
	if (cancelFlag && cancelFlag->load(std::memory_order_relaxed)) {
		return QString();
	}

	
	bool queryOk = false;
	QList<TaskRecord> records = queryTasksByIds(taskIds, threadDbs, &queryOk);
	if (!queryOk) { emit errorOccurred(tr("Failed to query report data")); return QString(); }

	
	if (reportProgress(progress, cancelFlag, PREVIEW_PHASE_QUERY, tr("Querying data..."))) {
		return QString();
	}

	
	SummaryStatistics summary;
	QList<TaskStatistics> taskStats;

	QStringList recordIds;
	for (const TaskRecord& r : records) recordIds.append(r.id);
	const int missingTaskCount = QSet<QString>(taskIds.begin(), taskIds.end()).size()
		- QSet<QString>(recordIds.begin(), recordIds.end()).size();
	if (missingTaskCount > 0) {
		qWarning() << "StatisticsService:" << missingTaskCount
		           << "selected task(s) unavailable and excluded from preview";
	}
	
	
	
	QMap<QString, QMap<QString, SubTaskTimeRecord>> allSubTaskTimes = querySubTaskTimeRecordsBatch(recordIds, threadDbs, &queryOk);
	if (!queryOk) { emit errorOccurred(tr("Failed to query report data")); return QString(); }

	int lastReportedPermille = PREVIEW_PHASE_QUERY;
	int totalRecords = records.size();

	for (int idx = 0; idx < records.size(); ++idx) {
		const TaskRecord& record = records[idx];
		summary.taskCount++;
		summary.totalFiles += record.totalFiles;
		summary.successFiles += record.successFiles;
		summary.failedFiles += record.failedFiles;
		summary.skippedFiles += record.skippedFiles;
		summary.totalBytes += record.totalBytes;
		summary.copiedBytes += record.copiedBytes;
		summary.totalAvgSpeedMBps += record.avgSpeedMBps;
		if (record.copyDurationMs > 0) {
			summary.totalDurationSeconds += record.copyDurationMs / 1000.0;
		} else {
			
			
			const double subSeconds = calcDurationFromSubTaskRecords(allSubTaskTimes.value(record.id));
			if (subSeconds > 0.0) {
				summary.totalDurationSeconds += subSeconds;
			} else if (record.startedAt.isValid() && record.completedAt.isValid()) {
				summary.totalDurationSeconds += record.startedAt.msecsTo(record.completedAt) / 1000.0;
			}
		}
		QMap<QString, int> taskFormats = queryFormatDistribution(record.id, threadDbs, &queryOk);
		if (!queryOk) { emit errorOccurred(tr("Failed to query report data")); return QString(); }
		mergeFormatDistribution(summary.formatDistribution, taskFormats);

		TaskStatistics stats = TaskStatistics::fromTaskRecord(record);
		applyTaskRowDurationFallback(stats, allSubTaskTimes.value(record.id));
		stats.formatDistribution = taskFormats;
		taskStats.append(stats);

		
		if (totalRecords > 0) {
			int statsPermille = PREVIEW_PHASE_QUERY + (int)((double)PREVIEW_PHASE_STATS * (idx + 1) / totalRecords);
			if (statsPermille > lastReportedPermille) {
				lastReportedPermille = statsPermille;
				if (reportProgress(progress, cancelFlag, statsPermille, tr("Calculating statistics..."))) {
					return QString();
				}
			}
		}
	}
	summary.calculateSuccessRate();
	summary.calculateAverageSpeed();

	
	std::sort(taskStats.begin(), taskStats.end(), [](const TaskStatistics& a, const TaskStatistics& b) {
		if (!a.startedAt.isValid() && !b.startedAt.isValid()) return false;
		if (!a.startedAt.isValid()) return false;
		if (!b.startedAt.isValid()) return true;
		return a.startedAt < b.startedAt;
	});

	QStringList sortedTaskIds;
	for (const TaskStatistics& stats : taskStats) {
		sortedTaskIds.append(stats.taskId);
	}

	
	QHash<QString, QString> taskNameMap;
	for (const TaskStatistics& stats : taskStats) {
		taskNameMap[stats.taskId] = stats.taskName;
	}

	
	qint64 totalFiles = 0;  
	struct TaskFileInfo { QString taskId; QString taskName; int fileCount; ChecksumAlgorithm algo; };
	QList<TaskFileInfo> taskFileInfos;
	QHash<QString, ChecksumAlgorithm> taskAlgoMap;
	for (const TaskRecord& record : records) taskAlgoMap[record.id] = record.checksumAlgorithm;
	int preHtmlBase = PREVIEW_PHASE_QUERY + PREVIEW_PHASE_STATS;
	for (int ti = 0; ti < sortedTaskIds.size(); ++ti) {
		const QString& taskId = sortedTaskIds[ti];
		int count = queryFileRecordCount(taskId, threadDbs, &queryOk);
		if (!queryOk) { emit errorOccurred(tr("Failed to query report data")); return QString(); }
		if (count > 0) {
			taskFileInfos.append({ taskId, taskNameMap.value(taskId), count, taskAlgoMap.value(taskId, ChecksumAlgorithm::XXH64) });
			totalFiles += count;
		}
		
		if (sortedTaskIds.size() > 0) {
			int preHtmlPermille = preHtmlBase + (int)((double)PREVIEW_PHASE_PREHTML * (ti + 1) / sortedTaskIds.size());
			if (preHtmlPermille > lastReportedPermille) {
				lastReportedPermille = preHtmlPermille;
				if (reportProgress(progress, cancelFlag, preHtmlPermille, tr("Preparing file data..."))) {
					return QString();
				}
			}
		}
	}

	
	const qint64 totalPages64 = (totalFiles + filePageSize - 1) / filePageSize;
	int totalPages = static_cast<int>(qMin<qint64>(qMax<qint64>(totalPages64, 1),
	                                              (std::numeric_limits<int>::max)()));
	const bool showFileDetails = (filePage >= 0);
		if (filePage < 0) filePage = 0;
	if (filePage >= totalPages) filePage = totalPages - 1;

	
	stream << "<html><head><meta charset=\"UTF-8\"></head><body bgcolor=\"#1e1e1e\">\n";

	if (filePage == 0) {
		stream << "<p align=\"center\"><font size=\"5\" color=\"#ffffff\"><b>" << tr("Task Summary Report (Preview)") << "</b></font></p>\n";
		stream << "<hr color=\"#3c3c3c\">\n";
		if (missingTaskCount > 0) {
			stream << "<p><font color=\"#e8a855\"><b>"
			       << tr("Warning: %1 selected task(s) were unavailable and excluded from this report.").arg(missingTaskCount)
			       << "</b></font></p>\n";
		}

		stream << "<p><font size=\"3\" color=\"#e8a855\"><b>" << tr("Overall Statistics") << "</b></font></p>\n";
		stream << "<table width=\"100%\" border=\"1\" cellspacing=\"0\" cellpadding=\"8\" bgcolor=\"#1e1e1e\" bordercolor=\"#3c3c3c\">\n";
		stream << "<tr bgcolor=\"#1e1e1e\">";
		stream << "<th width=\"20%\"><font color=\"#7c4dff\">" << tr("Tasks") << "</font></th>";
		stream << "<th width=\"20%\"><font color=\"#7c4dff\">" << tr("Total Files") << "</font></th>";
		stream << "<th width=\"20%\"><font color=\"#7c4dff\">" << tr("Total Size") << "</font></th>";
		stream << "<th width=\"20%\"><font color=\"#7c4dff\">" << tr("Total Duration") << "</font></th>";
		stream << "<th width=\"20%\"><font color=\"#7c4dff\">" << tr("Avg Speed") << "</font></th>";
		stream << "</tr>\n";
		stream << "<tr>";
		stream << "<td align=\"center\"><font size=\"4\" color=\"#ffffff\"><b>" << fmtNum(summary.taskCount) << "</b></font></td>";
		stream << "<td align=\"center\"><font size=\"4\" color=\"#ffffff\"><b>" << fmtNum(summary.totalFiles) << "</b></font></td>";
		stream << "<td align=\"center\"><font size=\"4\" color=\"#ffffff\"><b>" << formatBytes(summary.totalBytes) << "</b></font></td>";
		stream << "<td align=\"center\"><font size=\"4\" color=\"#ffffff\"><b>" << formatDuration(summary.totalDurationSeconds) << "</b></font></td>";
		stream << "<td align=\"center\"><font size=\"4\" color=\"#ffffff\"><b>" << QString::number(summary.averageSpeedMBps, 'f', 2) << " MB/s</b></font></td>";
		stream << "</tr>\n";
		stream << "</table>\n";

		if (!summary.formatDistribution.isEmpty()) {
			stream << "<p><font size=\"3\" color=\"#e8a855\"><b>" << tr("File Format Distribution") << "</b></font></p>\n";
			stream << generateFormatDistributionTables(summary.formatDistribution, "preview", tr("Special Formats"));
		}

		if (!taskStats.isEmpty()) {
			
			

			stream << "<p><font size=\"3\" color=\"#e8a855\"><b>" << tr("Task Statistics") << "</b></font></p>\n";
			stream << "<table width=\"100%\" border=\"1\" cellspacing=\"0\" cellpadding=\"6\" bgcolor=\"#1e1e1e\" bordercolor=\"#3c3c3c\">\n";
			stream << "<tr bgcolor=\"#1e1e1e\">";
			stream << "<th width=\"7%\"><font color=\"#7c4dff\">" << tr("No.") << "</font></th>";
			stream << "<th width=\"16%\"><font color=\"#7c4dff\">" << tr("Task Name") << "</font></th>";
			stream << "<th width=\"7%\"><font color=\"#7c4dff\">" << tr("Files") << "</font></th>";
			stream << "<th width=\"9%\"><font color=\"#7c4dff\">" << tr("Data Size") << "</font></th>";
			stream << "<th width=\"14%\"><font color=\"#7c4dff\">" << tr("Created Time") << "</font></th>";
			stream << "<th width=\"14%\"><font color=\"#7c4dff\">" << tr("Start Time") << "</font></th>";
			stream << "<th width=\"14%\"><font color=\"#7c4dff\">" << tr("End Time") << "</font></th>";
			stream << "<th width=\"10%\"><font color=\"#7c4dff\">" << tr("Duration") << "</font></th>";
			stream << "<th width=\"9%\"><font color=\"#7c4dff\">" << tr("Backups") << "</font></th>";
			stream << "</tr>\n";

			int taskIndex = 1;
			for (const TaskStatistics& stats : taskStats) {
				int completedBackups = allSubTaskTimes.value(stats.taskId).size();
				stream << "<tr>";
				stream << "<td align=\"center\"><font color=\"#cccccc\">" << taskIndex++ << "</font></td>";
				stream << "<td><font color=\"#cccccc\">" << truncateTaskName(stats.taskName).toHtmlEscaped() << "</font></td>";
				stream << "<td align=\"right\"><font color=\"#cccccc\">" << fmtNum(stats.totalFiles) << "</font></td>";
				stream << "<td align=\"right\"><font color=\"#cccccc\">" << formatBytes(stats.totalBytes) << "</font></td>";
				stream << "<td align=\"center\"><font color=\"#cccccc\">" << (stats.createdAt.isValid() ? stats.createdAt.toString("yyyy-MM-dd HH:mm:ss") : "-") << "</font></td>";
				stream << "<td align=\"center\"><font color=\"#cccccc\">" << (stats.startedAt.isValid() ? stats.startedAt.toString("yyyy-MM-dd HH:mm:ss") : "-") << "</font></td>";
				stream << "<td align=\"center\"><font color=\"#cccccc\">" << (stats.completedAt.isValid() ? stats.completedAt.toString("yyyy-MM-dd HH:mm:ss") : "-") << "</font></td>";
				stream << "<td align=\"right\"><font color=\"#cccccc\">" << formatDuration(stats.durationSeconds) << "</font></td>";
				stream << "<td align=\"center\"><font color=\"#cccccc\">" << completedBackups << "</font></td>";
				stream << "</tr>\n";
			}
			stream << "</table>\n";
		}
	}

	
	if (showFileDetails && totalFiles > 0) {
		stream << "<p><font size=\"3\" color=\"#e8a855\"><b>" << tr("File Details") << "</b></font>";
		stream << " <font color=\"#909090\" size=\"2\">(" << tr("%1 files total").arg(fmtNum(totalFiles));
		if (totalPages > 1) {
			stream << ", " << tr("page %1/%2").arg(filePage + 1).arg(totalPages);
		}
		stream << ")</font>";
		stream << "</p>\n";
	}

	if (showFileDetails && totalFiles > 0) {
		int globalOffset = filePage * filePageSize;
		int remaining = filePageSize;
		int globalIndex = 0;
		int filesProcessed = 0;  
		int lastReportedPermille = PREVIEW_PHASE_QUERY + PREVIEW_PHASE_STATS + PREVIEW_PHASE_PREHTML;
		double progressPerFile = (totalFiles > 0) ? (double)PREVIEW_PHASE_HTML / totalFiles : 0;

		for (const TaskFileInfo& tfi : taskFileInfos) {
			if (remaining <= 0) break;
			if (globalIndex + tfi.fileCount <= globalOffset) {
				globalIndex += tfi.fileCount;
				continue;
			}

			
			if (cancelFlag && cancelFlag->load(std::memory_order_relaxed)) {
				return QString();
			}

			int taskOffset = 0;
			if (globalIndex < globalOffset) {
				taskOffset = globalOffset - globalIndex;
			}
			int taskLimit = qMin(remaining, tfi.fileCount - taskOffset);

			stream << "<p><font color=\"#e8a855\">" << tr("Task: ") << truncateTaskName(tfi.taskName).toHtmlEscaped()
				<< " (" << tr("%1 files").arg(fmtNum(tfi.fileCount)) << ")</font></p>\n";
			stream << "<table width=\"100%\" border=\"1\" cellspacing=\"0\" cellpadding=\"5\" bgcolor=\"#1e1e1e\" bordercolor=\"#3c3c3c\">\n";
			stream << "<tr bgcolor=\"#1e1e1e\">";
			stream << "<th width=\"12%\"><font color=\"#7c4dff\">" << tr("No.") << "</font></th>";
			stream << "<th width=\"28%\"><font color=\"#7c4dff\">" << tr("File Name") << "</font></th>";
			stream << "<th width=\"8%\"><font color=\"#7c4dff\">" << tr("Format") << "</font></th>";
			stream << "<th width=\"12%\"><font color=\"#7c4dff\">" << tr("Size") << "</font></th>";
			stream << "<th width=\"20%\"><font color=\"#7c4dff\">" << tr("Checksum") << " (" << checksumAlgorithmDisplayName(tfi.algo) << ")</font></th>";
			stream << "<th width=\"20%\"><font color=\"#7c4dff\">" << tr("Completed Time") << "</font></th>";
			stream << "</tr>\n";

			int noFontSize = 3;
			if (totalFiles >= 1000000) noFontSize = 2;

			QList<FileRecord> pageFiles = queryFileRecordsPaginated(tfi.taskId, taskOffset, taskLimit, threadDbs, &queryOk);
			if (!queryOk) { emit errorOccurred(tr("Failed to query report data")); return QString(); }
			int displayIndex = taskOffset + 1;
			for (const FileRecord& file : pageFiles) {
				
				
				int currentPermille = (PREVIEW_PHASE_QUERY + PREVIEW_PHASE_STATS + PREVIEW_PHASE_PREHTML) +
					(int)(filesProcessed * progressPerFile);
				if (currentPermille > lastReportedPermille) {
					lastReportedPermille = currentPermille;
					if (reportProgress(progress, cancelFlag, currentPermille, tr("Generating HTML..."))) {
						return QString();
					}
				}
				filesProcessed++;

				QString displayName = file.fileName;
				if (displayName.length() > 35) {
					displayName = displayName.left(32); if (!displayName.isEmpty() && displayName.at(displayName.size() - 1).isHighSurrogate()) displayName.chop(1); displayName += QStringLiteral("...");
				}
				stream << "<tr>";
				stream << "<td align=\"center\"><font size=\"" << noFontSize << "\" color=\"#cccccc\">" << displayIndex++ << "</font></td>";
				stream << "<td><font color=\"#cccccc\">" << displayName.toHtmlEscaped() << "</font></td>";
				stream << "<td align=\"center\"><font color=\"#cccccc\">" << formatFileExtensionHtml(file.fileExtension) << "</font></td>";
				stream << "<td align=\"right\"><font color=\"#cccccc\">" << formatBytes(file.fileSize) << "</font></td>";
				stream << "<td align=\"center\"><font size=\"2\" color=\"#cccccc\">" << (file.checksum.isEmpty() ? "-" : formatChecksumDisplay(file.checksum, file.checksumType).toHtmlEscaped()) << "</font></td>";
				stream << "<td align=\"center\"><font color=\"#cccccc\">" << (file.checksumDate.isValid() ? file.checksumDate.toString("yyyy-MM-dd HH:mm:ss") : "-") << "</font></td>";
				stream << "</tr>\n";
			}
			stream << "</table><br>\n";

			remaining -= taskLimit;
			globalIndex += tfi.fileCount;
		}
	} else {
		
		reportProgress(progress, cancelFlag, 950, tr("Generating HTML..."));
	}

	stream << "<p align=\"center\"><font color=\"#909090\" size=\"2\">" << tr("Report generated: ")
		<< QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss") << "</font></p>\n";
	stream << "</body></html>\n";

	
	reportProgress(progress, cancelFlag, 1000, tr("Generating HTML..."));

	return html;
}

QString StatisticsService::generateSummaryReportHTML(const QStringList& taskIds, bool* queryOk)
{
	if (taskIds.isEmpty()) {
		if (queryOk) *queryOk = false;
		emit errorOccurred(tr("Invalid report preview parameters"));
		return QString();
	}
	if (!m_repository) {
		if (queryOk) *queryOk = false;
		return QString();
	}
	QString html;
	QTextStream stream(&html);

	
	bool statsOk = false;
	QList<TaskStatistics> taskStats = getTaskStatistics(taskIds, &statsOk);
	if (queryOk) *queryOk = statsOk;
	if (!statsOk) return QString();

	QStringList sortedTaskIds;
	for (const TaskStatistics& stats : taskStats) {
		sortedTaskIds.append(stats.taskId);
	}
	const int missingTaskCount = QSet<QString>(taskIds.begin(), taskIds.end()).size()
		- QSet<QString>(sortedTaskIds.begin(), sortedTaskIds.end()).size();

	QMap<QString, QMap<QString, SubTaskTimeRecord>> allSubTaskTimes = m_repository->getSubTaskTimeRecordsBatch(sortedTaskIds);

	SummaryStatistics summary;
	summary.taskCount = taskStats.size();
	for (const TaskStatistics& stats : taskStats) {
		summary.totalFiles += stats.totalFiles;
		summary.successFiles += stats.successFiles;
		summary.failedFiles += stats.failedFiles;
		summary.totalBytes += stats.totalBytes;
		summary.copiedBytes += stats.copiedBytes;
		summary.totalAvgSpeedMBps += stats.avgSpeedMBps;
		if (stats.durationMs > 0) {
			summary.totalDurationSeconds += stats.durationMs / 1000.0;
		} else {
			
			const double subSeconds = calcDurationFromSubTaskRecords(allSubTaskTimes.value(stats.taskId));
			if (subSeconds > 0.0) {
				summary.totalDurationSeconds += subSeconds;
			} else if (stats.startedAt.isValid() && stats.completedAt.isValid()) {
				summary.totalDurationSeconds += stats.startedAt.msecsTo(stats.completedAt) / 1000.0;
			}
		}
		mergeFormatDistribution(summary.formatDistribution, stats.formatDistribution);
	}
	summary.calculateSuccessRate();
	summary.calculateAverageSpeed();

	
	stream << "<!DOCTYPE html>\n";
	stream << "<html lang=\"zh-CN\">\n";
	stream << "<head>\n";
	stream << "    <meta charset=\"UTF-8\">\n";
	stream << "    <meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\">\n";
	stream << "    <title>" << tr("Task Summary Report") << "</title>\n";
	stream << "    <style>\n";
	stream << generateExportCSS();
	stream << "    </style>\n";
	stream << "</head>\n";
	stream << "<body>\n";
	stream << "    <div class=\"container\">\n";

	
	stream << "        <div class=\"report-header\">\n";
	stream << "            <div class=\"report-title\">\n";
	stream << "                <h1>" << tr("Task Summary Report") << "</h1>\n";
	stream << "            </div>\n";
	stream << "        </div>\n";

	
	if (missingTaskCount > 0) {
				stream << "        <p style=\"color:#b26a00;\"><b>"
				       << tr("Warning: %1 selected task(s) were unavailable and excluded from this report.").arg(missingTaskCount)
				       << "</b></p>\n";
			}
			stream << "        <h2>" << tr("Overall Statistics") << "</h2>\n";
	stream << "        <table width=\"100%\">\n";
	stream << "            <tr><th>" << tr("Tasks") << "</th><th>" << tr("Total Files") << "</th><th>" << tr("Total Size") << "</th><th>" << tr("Total Duration") << "</th><th>" << tr("Avg Speed") << "</th></tr>\n";
	stream << "            <tr>";
	stream << "<td><span class=\"stat-value\">" << fmtNum(summary.taskCount) << "</span></td>";
	stream << "<td><span class=\"stat-value\">" << fmtNum(summary.totalFiles) << "</span></td>";
	stream << "<td><span class=\"stat-value\">" << formatBytes(summary.totalBytes) << "</span></td>";
	stream << "<td><span class=\"stat-value\">" << formatDuration(summary.totalDurationSeconds) << "</span></td>";
	stream << "<td><span class=\"stat-value\">" << QString::number(summary.averageSpeedMBps, 'f', 2) << " MB/s</span></td>";
	stream << "</tr>\n";
	stream << "        </table>\n";

	
	if (!summary.formatDistribution.isEmpty()) {
		stream << "        <h2>" << tr("File Format Distribution") << "</h2>\n";
		stream << generateFormatDistributionTables(summary.formatDistribution, "export", tr("Special Formats"));
	}

	
	if (!taskStats.isEmpty()) {
		stream << "        <h2>" << tr("Task Statistics") << "</h2>\n";
		stream << "        <table width=\"100%\" class=\"task-table\">\n";
		stream << "            <tr><th width=\"5%\">" << tr("No.") << "</th><th width=\"19%\">" << tr("Task Name") << "</th><th width=\"6%\">" << tr("Files") << "</th><th width=\"8%\">" << tr("Data Size") << "</th><th width=\"16%\">" << tr("Created Time") << "</th><th width=\"16%\">" << tr("Start Time") << "</th><th width=\"16%\">" << tr("End Time") << "</th><th width=\"8%\">" << tr("Duration") << "</th><th width=\"6%\">" << tr("Backups") << "</th></tr>\n";

		int taskIndex = 1;
		for (const TaskStatistics& stats : taskStats) {
			int completedBackups = allSubTaskTimes.value(stats.taskId).size();

			stream << "            <tr>";
			stream << "<td>" << taskIndex++ << "</td>";
			stream << "<td>" << truncateTaskName(stats.taskName).toHtmlEscaped() << "</td>";
			stream << "<td>" << fmtNum(stats.totalFiles) << "</td>";
			stream << "<td>" << formatBytes(stats.totalBytes) << "</td>";
			stream << "<td>" << (stats.createdAt.isValid() ? stats.createdAt.toString("yyyy-MM-dd HH:mm:ss") : "-") << "</td>";
			stream << "<td>" << (stats.startedAt.isValid() ? stats.startedAt.toString("yyyy-MM-dd HH:mm:ss") : "-") << "</td>";
			stream << "<td>" << (stats.completedAt.isValid() ? stats.completedAt.toString("yyyy-MM-dd HH:mm:ss") : "-") << "</td>";
			stream << "<td>" << formatDuration(stats.durationSeconds) << "</td>";
			stream << "<td>" << completedBackups << "</td>";
			stream << "</tr>\n";
		}
		stream << "        </table>\n";
	}

	
	
	QHash<QString, QString> taskNameMap;
	QHash<QString, ChecksumAlgorithm> taskAlgoMap;
	for (const TaskStatistics& stats : taskStats) {
		taskNameMap[stats.taskId] = stats.taskName;
		taskAlgoMap[stats.taskId] = stats.checksumAlgorithm;
	}

	stream << "        <h2>" << tr("File Details") << "</h2>\n";
	for (const QString& taskId : sortedTaskIds) {
		QString taskName = taskNameMap.value(taskId);
		if (taskName.isEmpty()) continue;

		
		bool countOk = true;
		int fileCount = m_repository->getFileRecordCount(taskId, &countOk);
		if (!countOk) {
			if (queryOk) *queryOk = false;
			emit errorOccurred(tr("Failed to query file records"));
			return QString();
		}
		if (fileCount == 0) continue;

		stream << "        <div class=\"task-section\">\n";
		stream << "            <div class=\"task-header\"><div class=\"task-title\">" << truncateTaskName(taskName).toHtmlEscaped() << "</div></div>\n";
		stream << "            <table width=\"100%\">\n";
		stream << "                <tr><th width=\"5%\">" << tr("No.") << "</th><th width=\"30%\">" << tr("File Name") << "</th><th width=\"7%\">" << tr("Format") << "</th><th width=\"8%\">" << tr("Size") << "</th><th width=\"35%\">" << tr("Checksum") << " (" << checksumAlgorithmDisplayName(taskAlgoMap.value(taskId, ChecksumAlgorithm::XXH64)) << ")</th><th width=\"15%\">" << tr("Completed Time") << "</th></tr>\n";

		
		const int batchSize = 1000;
		int fileIndex = 1;
		for (int offset = 0; offset < fileCount; offset += batchSize) {
			
			bool batchOk = true;
			QList<FileRecord> batch = m_repository->getFileRecordsPaginated(taskId, offset, batchSize, &batchOk);
			if (!batchOk) {
				if (queryOk) *queryOk = false;
				emit errorOccurred(tr("Failed to query file records"));
				return QString();
			}
			for (const FileRecord& file : batch) {
				stream << "                <tr>";
				stream << "<td>" << fileIndex++ << "</td>";
				stream << "<td style=\"text-align:left\">" << file.fileName.toHtmlEscaped() << "</td>";
				stream << "<td>" << formatFileExtensionHtml(file.fileExtension) << "</td>";
				stream << "<td>" << formatBytes(file.fileSize) << "</td>";
				stream << "<td class=\"checksum\">" << (file.checksum.isEmpty() ? "-" : formatChecksumDisplay(file.checksum, file.checksumType).toHtmlEscaped()) << "</td>";
				stream << "<td>" << (file.checksumDate.isValid() ? file.checksumDate.toString("yyyy-MM-dd HH:mm:ss") : "-") << "</td>";
				stream << "</tr>\n";
			}
		}
		stream << "            </table>\n";
		stream << "        </div>\n";
	}

	
	stream << "        <div class=\"timestamp\">" << tr("Report generated: ")
		<< QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss") << "</div>\n";
	stream << "    </div>\n";
	stream << "</body>\n";
	stream << "</html>\n";

	return html;
}

bool StatisticsService::exportSummaryReport(const QString& outputPath, const QStringList& taskIds)
{
	
	if (outputPath.isEmpty()) {
		QString error = "Output path is empty";
		qWarning() << "StatisticsService:" << error;
		emit errorOccurred(error);
		return false;
	}
	if (taskIds.isEmpty()) {
		emit errorOccurred(tr("Invalid report export parameters"));
		return false;
	}
	if (!m_repository) {
		emit errorOccurred(tr("Repository not available"));
		return false;
	}

	bool tasksOk = false;
	const QList<TaskRecord> selectedTasks = m_repository
		? m_repository->getTasksByIds(taskIds, &tasksOk) : QList<TaskRecord>();
	if (!tasksOk || selectedTasks.isEmpty()) {
		const QString error = tasksOk ? tr("None of the selected tasks are available")
			: tr("Failed to query selected tasks");
		qWarning() << "StatisticsService:" << error;
		emit errorOccurred(error);
		return false;
	}

	
	int totalFiles = getTotalFileCount(taskIds);
	if (totalFiles > 10000) {
		
		
		
		QStringList files = exportSummaryReportSplit(outputPath, taskIds, 10000);
		return !files.isEmpty();
	}

	
	bool queryOk = false;
	QString html = generateSummaryReportHTML(taskIds, &queryOk);

	
	QString normalizedPath = outputPath;
	QString basePath = normalizedPath;
	if (basePath.endsWith(".html", Qt::CaseInsensitive)) basePath.chop(5);
	else if (basePath.endsWith(".htm", Qt::CaseInsensitive)) basePath.chop(4);
	normalizedPath = basePath + QStringLiteral(".html");

	if (!queryOk || html.isEmpty()) {
		
		if (queryOk) emit errorOccurred(tr("Failed to generate report content"));
		return false;
	}

	QFile file(normalizedPath);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
		QString error = QString("Failed to open file for writing: %1").arg(file.errorString());
		qWarning() << "StatisticsService:" << error;
		emit errorOccurred(error);
		return false;
	}

	QTextStream out(&file);
	out.setEncoding(QStringConverter::Utf8);
	out << html;
	out.flush();
	if (out.status() != QTextStream::Ok || file.error() != QFile::NoError) {
		QString error = tr("Failed to write report file: %1").arg(file.errorString());
		file.close();
		qWarning() << "StatisticsService:" << error;
		emit errorOccurred(error);
		return false;
	}
	file.close();

	qDebug() << "StatisticsService: Report exported to" << normalizedPath;
	emit reportGenerated(normalizedPath);
	return true;
}

QStringList StatisticsService::exportSummaryReportSplit(const QString& outputPath, const QStringList& taskIds, int maxFilesPerReport)
{
	if (!m_repository) return QStringList();
	if (maxFilesPerReport <= 0) maxFilesPerReport = 10000;

	QStringList generatedFiles;
	const bool showFileDetails = true; 

	if (outputPath.isEmpty() || taskIds.isEmpty()) {
		
		emit errorOccurred(tr("Invalid report export parameters"));
		return generatedFiles;
	}

	
	bool queryOk = false;
	QList<TaskStatistics> taskStats = getTaskStatistics(taskIds, &queryOk);
	if (!queryOk) {
		emit errorOccurred(tr("Failed to query selected tasks"));
		return generatedFiles;
	}
	if (taskStats.isEmpty()) {
		emit errorOccurred(tr("None of the selected tasks are available"));
		return generatedFiles;
	}
	QStringList sortedTaskIds;
	for (const TaskStatistics& stats : taskStats) {
		sortedTaskIds.append(stats.taskId);
	}
	const int missingTaskCount = QSet<QString>(taskIds.begin(), taskIds.end()).size()
		- QSet<QString>(sortedTaskIds.begin(), sortedTaskIds.end()).size();

	QMap<QString, QMap<QString, SubTaskTimeRecord>> allSubTaskTimes = m_repository->getSubTaskTimeRecordsBatch(sortedTaskIds);

	SummaryStatistics summary;
	summary.taskCount = taskStats.size();
	for (const TaskStatistics& stats : taskStats) {
		summary.totalFiles += stats.totalFiles;
		summary.successFiles += stats.successFiles;
		summary.failedFiles += stats.failedFiles;
		summary.totalBytes += stats.totalBytes;
		summary.copiedBytes += stats.copiedBytes;
		summary.totalAvgSpeedMBps += stats.avgSpeedMBps;
		if (stats.durationMs > 0) {
			summary.totalDurationSeconds += stats.durationMs / 1000.0;
		} else {
			
			const double subSeconds = calcDurationFromSubTaskRecords(allSubTaskTimes.value(stats.taskId));
			if (subSeconds > 0.0) {
				summary.totalDurationSeconds += subSeconds;
			} else if (stats.startedAt.isValid() && stats.completedAt.isValid()) {
				summary.totalDurationSeconds += stats.startedAt.msecsTo(stats.completedAt) / 1000.0;
			}
		}
		mergeFormatDistribution(summary.formatDistribution, stats.formatDistribution);
	}
	summary.calculateSuccessRate();
	summary.calculateAverageSpeed();

	struct TaskFileInfo { QString taskId; QString taskName; int fileCount; ChecksumAlgorithm algo; };
	QList<TaskFileInfo> taskFileInfos;
	qint64 totalFiles = 0;  
	QHash<QString, QString> taskNameMap;
	QHash<QString, ChecksumAlgorithm> taskAlgoMap;
	for (const TaskStatistics& stats : taskStats) {
		taskNameMap[stats.taskId] = stats.taskName;
		taskAlgoMap[stats.taskId] = stats.checksumAlgorithm;
	}
	for (const QString& taskId : sortedTaskIds) {
		
		
		bool countOk = true;
		int count = m_repository->getFileRecordCount(taskId, &countOk);
		if (!countOk) {
			emit errorOccurred(tr("Failed to query file records"));
			return generatedFiles;
		}
		taskFileInfos.append({ taskId, taskNameMap.value(taskId), count, taskAlgoMap.value(taskId, ChecksumAlgorithm::XXH64) });
		totalFiles += count;
	}

	
	const qint64 totalParts64 = (totalFiles + maxFilesPerReport - 1) / maxFilesPerReport;
	int totalParts = static_cast<int>(qMin<qint64>(qMax<qint64>(totalParts64, 1),
	                                              (std::numeric_limits<int>::max)()));

	
	auto generateSummarySection = [&](QTextStream& stream, int partIndex, int partTotal) {
		stream << "<!DOCTYPE html>\n<html lang=\"zh-CN\">\n<head>\n";
		stream << "    <meta charset=\"UTF-8\">\n";
		stream << "    <meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\">\n";
		stream << "    <title>" << tr("Task Summary Report");
		if (partTotal > 1) stream << " (" << (partIndex + 1) << "/" << partTotal << ")";
		stream << "</title>\n";
		stream << "    <style>\n";
		stream << generateExportCSS();
		stream << "    </style>\n</head>\n<body>\n    <div class=\"container\">\n";

		
		stream << "        <div class=\"report-header\">\n";
		stream << "            <div class=\"report-title\">\n";
		stream << "                <h1>" << tr("Task Summary Report") << "</h1>\n";
		stream << "            </div>\n";
		if (partTotal > 1) {
			stream << "            <p class=\"part-info\">" << tr("Part %1 of %2").arg(partIndex + 1).arg(partTotal)
				<< " | " << tr("Total files: %1").arg(fmtNum(totalFiles)) << "</p>\n";
		}
		stream << "        </div>\n";

		
		if (partIndex == 0) {
			
			if (missingTaskCount > 0) {
				stream << "        <p style=\"color:#b26a00;\"><b>"
				       << tr("Warning: %1 selected task(s) were unavailable and excluded from this report.").arg(missingTaskCount)
				       << "</b></p>\n";
			}
			stream << "        <h2>" << tr("Overall Statistics") << "</h2>\n";
			stream << "        <table width=\"100%\">\n";
			stream << "            <tr><th>" << tr("Tasks") << "</th><th>" << tr("Total Files") << "</th><th>" << tr("Total Size") << "</th><th>" << tr("Total Duration") << "</th><th>" << tr("Avg Speed") << "</th></tr>\n";
			stream << "            <tr>";
			stream << "<td><span class=\"stat-value\">" << fmtNum(summary.taskCount) << "</span></td>";
			stream << "<td><span class=\"stat-value\">" << fmtNum(summary.totalFiles) << "</span></td>";
			stream << "<td><span class=\"stat-value\">" << formatBytes(summary.totalBytes) << "</span></td>";
			stream << "<td><span class=\"stat-value\">" << formatDuration(summary.totalDurationSeconds) << "</span></td>";
			stream << "<td><span class=\"stat-value\">" << QString::number(summary.averageSpeedMBps, 'f', 2) << " MB/s</span></td>";
			stream << "</tr>\n        </table>\n";

			
			if (!summary.formatDistribution.isEmpty()) {
				stream << "        <h2>" << tr("File Format Distribution") << "</h2>\n";
				stream << generateFormatDistributionTables(summary.formatDistribution, "export", tr("Special Formats"));
			}

			
			if (!taskStats.isEmpty()) {
				stream << "        <h2>" << tr("Task Statistics") << "</h2>\n";
				stream << "        <table width=\"100%\" class=\"task-table\">\n";
				stream << "            <tr><th width=\"5%\">" << tr("No.") << "</th><th width=\"19%\">" << tr("Task Name") << "</th><th width=\"6%\">" << tr("Files") << "</th><th width=\"8%\">" << tr("Data Size") << "</th><th width=\"16%\">" << tr("Created Time") << "</th><th width=\"16%\">" << tr("Start Time") << "</th><th width=\"16%\">" << tr("End Time") << "</th><th width=\"8%\">" << tr("Duration") << "</th><th width=\"6%\">" << tr("Backups") << "</th></tr>\n";
				int taskIndex = 1;
				for (const TaskStatistics& stats : taskStats) {
					int completedBackups = allSubTaskTimes.value(stats.taskId).size();

					stream << "            <tr>";
					stream << "<td>" << taskIndex++ << "</td>";
					stream << "<td>" << truncateTaskName(stats.taskName).toHtmlEscaped() << "</td>";
					stream << "<td>" << fmtNum(stats.totalFiles) << "</td>";
					stream << "<td>" << formatBytes(stats.totalBytes) << "</td>";
					stream << "<td>" << (stats.createdAt.isValid() ? stats.createdAt.toString("yyyy-MM-dd HH:mm:ss") : "-") << "</td>";
					stream << "<td>" << (stats.startedAt.isValid() ? stats.startedAt.toString("yyyy-MM-dd HH:mm:ss") : "-") << "</td>";
					stream << "<td>" << (stats.completedAt.isValid() ? stats.completedAt.toString("yyyy-MM-dd HH:mm:ss") : "-") << "</td>";
					stream << "<td>" << formatDuration(stats.durationSeconds) << "</td>";
					stream << "<td>" << completedBackups << "</td>";
					stream << "</tr>\n";
				}
				stream << "        </table>\n";
			}
		}
		};

	
	QString basePath = outputPath;
	QString ext = ".html";
	if (basePath.endsWith(".html", Qt::CaseInsensitive)) {
		basePath = basePath.left(basePath.length() - 5);
	}
	else if (basePath.endsWith(".htm", Qt::CaseInsensitive)) {
		basePath = basePath.left(basePath.length() - 4);
	}

	
	int digits = (totalParts < 2) ? 1 : static_cast<int>(std::floor(std::log10(totalParts))) + 1;
	for (int part = 0; part < totalParts; ++part) {
		QString filePath;
		if (totalParts == 1) {
			filePath = basePath + ext;
		} else {
			filePath = QString("%1_%2%3").arg(basePath).arg(part + 1, digits, 10, QChar('0')).arg(ext);
		}
		QFile file(filePath);
		if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
			qWarning() << "StatisticsService: Failed to open split report:" << filePath << file.errorString();
			for (const QString& generatedFile : generatedFiles) {
				QFile::remove(generatedFile);
			}
			emit errorOccurred(tr("Failed to create file: %1").arg(filePath));
			return QStringList();
		}

		QTextStream stream(&file);
		stream.setEncoding(QStringConverter::Utf8);

		
		generateSummarySection(stream, part, totalParts);

		
	int partStartFile = part * maxFilesPerReport;
	int partEndFile = qMin(partStartFile + maxFilesPerReport, totalFiles);
	
	if (showFileDetails && totalFiles > 0) {
		stream << "        <h2>" << tr("File Details") << " (" << (partStartFile + 1) << " - " << partEndFile << " / " << fmtNum(totalFiles) << ")</h2>\n";
	} else {
		stream << "        <h2>" << tr("File Details") << " (0)</h2>\n";
	}

		int remaining = maxFilesPerReport;
		int globalIndex = 0;

		for (const TaskFileInfo& tfi : taskFileInfos) {
			if (remaining <= 0) break;

			if (tfi.fileCount <= 0 || globalIndex + tfi.fileCount <= partStartFile) {
				globalIndex += tfi.fileCount;
				continue;
			}

			int taskOffset = 0;
			if (globalIndex < partStartFile) {
				taskOffset = partStartFile - globalIndex;
			}
			int taskLimit = qMin(remaining, tfi.fileCount - taskOffset);

			stream << "        <div class=\"task-section\">\n";
			stream << "            <div class=\"task-header\"><div class=\"task-title\">" << truncateTaskName(tfi.taskName).toHtmlEscaped() << "</div></div>\n";
			stream << "            <table width=\"100%\">\n";
			stream << "                <tr><th width=\"5%\">" << tr("No.") << "</th><th width=\"30%\">" << tr("File Name") << "</th><th width=\"7%\">" << tr("Format") << "</th><th width=\"8%\">" << tr("Size") << "</th><th width=\"35%\">" << tr("Checksum") << " (" << checksumAlgorithmDisplayName(tfi.algo) << ")</th><th width=\"15%\">" << tr("Completed Time") << "</th></tr>\n";

			
			bool pageOk = true;
			QList<FileRecord> pageFiles = m_repository->getFileRecordsPaginated(tfi.taskId, taskOffset, taskLimit, &pageOk);
			if (!pageOk) {
				
				
				file.close();
				QFile::remove(filePath);
				for (const QString& f : generatedFiles) {
					QFile::remove(f);
				}
				emit errorOccurred(tr("Failed to query file records"));
				return QStringList();
			}
			int displayIndex = taskOffset + 1;
			for (const FileRecord& fr : pageFiles) {
				stream << "                <tr>";
				stream << "<td>" << displayIndex++ << "</td>";
				stream << "<td style=\"text-align:left\">" << fr.fileName.toHtmlEscaped() << "</td>";
				stream << "<td>" << formatFileExtensionHtml(fr.fileExtension) << "</td>";
				stream << "<td>" << formatBytes(fr.fileSize) << "</td>";
				stream << "<td class=\"checksum\">" << (fr.checksum.isEmpty() ? "-" : formatChecksumDisplay(fr.checksum, fr.checksumType).toHtmlEscaped()) << "</td>";
				stream << "<td>" << (fr.checksumDate.isValid() ? fr.checksumDate.toString("yyyy-MM-dd HH:mm:ss") : "-") << "</td>";
				stream << "</tr>\n";
			}
			stream << "            </table>\n";
			stream << "        </div>\n";

			remaining -= taskLimit;
			globalIndex += tfi.fileCount;
		}

		
		stream << "        <div class=\"timestamp\">" << tr("Report generated: ")
			<< QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss") << "</div>\n";
		stream << "    </div>\n</body>\n</html>\n";

		stream.flush();
		if (stream.status() != QTextStream::Ok || file.error() != QFile::NoError) {
			qWarning() << "StatisticsService: Failed to write split report:" << file.errorString();
			file.close();
			QFile::remove(filePath);
			for (const QString& f : generatedFiles) {
				QFile::remove(f);
			}
			emit errorOccurred(tr("Failed to write report file: %1").arg(file.errorString()));
			return QStringList();
		}

		file.close();
		generatedFiles.append(filePath);
	}

	if (!generatedFiles.isEmpty()) {
		emit reportGenerated(generatedFiles.first());
	}

	qDebug() << "StatisticsService: Split export generated" << generatedFiles.size() << "files";
	return generatedFiles;
}

bool StatisticsService::exportSummaryReport(const QString& outputPath, const QStringList& taskIds,
	const QList<QSqlDatabase>& threadDbs,
	const ProgressCallback& progress,
	const std::atomic<bool>* cancelFlag)
{
	if (outputPath.isEmpty()) {
		emit errorOccurred(tr("Output path is empty"));
		return false;
	}

	int totalFiles = getTotalFileCount(taskIds, threadDbs);
	if (totalFiles < 0) {
		emit errorOccurred(tr("Failed to query file records"));
		return false;
	}
	QStringList files = exportSummaryReportSplit(outputPath, taskIds, threadDbs,
		totalFiles > 10000 ? 10000 : totalFiles + 1, progress, cancelFlag);
	return !files.isEmpty();
}

QStringList StatisticsService::exportSummaryReportSplit(const QString& outputPath, const QStringList& taskIds,
	const QList<QSqlDatabase>& threadDbs, int maxFilesPerReport,
	const ProgressCallback& progress,
	const std::atomic<bool>* cancelFlag)
{
	if (maxFilesPerReport <= 0) maxFilesPerReport = 10000;

	QStringList generatedFiles;
	const bool showFileDetails = true; 
	if (outputPath.isEmpty() || taskIds.isEmpty()) {
		emit errorOccurred(tr("Invalid report export parameters"));
		return generatedFiles;
	}

	
	if (cancelFlag && cancelFlag->load(std::memory_order_relaxed)) {
		return generatedFiles;
	}

	
	bool queryOk = false;
	QList<TaskRecord> records = queryTasksByIds(taskIds, threadDbs, &queryOk);
	if (!queryOk) {
		emit errorOccurred(tr("Failed to query report data"));
		return generatedFiles;
	}
	if (records.isEmpty()) {
		emit errorOccurred(tr("None of the selected tasks are available"));
		return generatedFiles;
	}

	SummaryStatistics summary;
	QList<TaskStatistics> taskStats;

	QStringList recordIds;
	for (const TaskRecord& r : records) recordIds.append(r.id);
	QMap<QString, QMap<QString, SubTaskTimeRecord>> allSubTaskTimes = querySubTaskTimeRecordsBatch(recordIds, threadDbs, &queryOk);
	if (!queryOk) {
		emit errorOccurred(tr("Failed to query report data"));
		return generatedFiles;
	}

	int lastReportedPermille = 0;
	int totalRecords = records.size();

	for (int idx = 0; idx < records.size(); ++idx) {
		const TaskRecord& record = records[idx];
		summary.taskCount++;
		summary.totalFiles += record.totalFiles;
		summary.successFiles += record.successFiles;
		summary.failedFiles += record.failedFiles;
		summary.skippedFiles += record.skippedFiles;
		summary.totalBytes += record.totalBytes;
		summary.copiedBytes += record.copiedBytes;
		summary.totalAvgSpeedMBps += record.avgSpeedMBps;
		if (record.copyDurationMs > 0) {
			summary.totalDurationSeconds += record.copyDurationMs / 1000.0;
		} else {
			
			
			
			
			const double subSeconds = calcDurationFromSubTaskRecords(allSubTaskTimes.value(record.id));
			if (subSeconds > 0.0) {
				summary.totalDurationSeconds += subSeconds;
			} else if (record.startedAt.isValid() && record.completedAt.isValid()) {
				summary.totalDurationSeconds += record.startedAt.msecsTo(record.completedAt) / 1000.0;
			}
		}
		QMap<QString, int> taskFormats = queryFormatDistribution(record.id, threadDbs, &queryOk);
		if (!queryOk) {
		emit errorOccurred(tr("Failed to query report data"));
		return generatedFiles;
	}
		mergeFormatDistribution(summary.formatDistribution, taskFormats);
		TaskStatistics stats = TaskStatistics::fromTaskRecord(record);
		applyTaskRowDurationFallback(stats, allSubTaskTimes.value(record.id));
		stats.formatDistribution = taskFormats;
		taskStats.append(stats);

		
		if (totalRecords > 0) {
			int currentPermille = (int)((double)(HTML_EXPORT_PHASE_QUERY + HTML_EXPORT_PHASE_STATS) * (idx + 1) / totalRecords);
			if (currentPermille > lastReportedPermille) {
				lastReportedPermille = currentPermille;
				if (reportProgress(progress, cancelFlag, currentPermille, tr("Querying data..."))) {
					return generatedFiles;
				}
			}
		}
	}
	summary.calculateSuccessRate();
	summary.calculateAverageSpeed();

	std::sort(taskStats.begin(), taskStats.end(), [](const TaskStatistics& a, const TaskStatistics& b) {
		if (!a.startedAt.isValid() && !b.startedAt.isValid()) return false;
		if (!a.startedAt.isValid()) return false;
		if (!b.startedAt.isValid()) return true;
		return a.startedAt < b.startedAt;
	});

	QStringList sortedTaskIds;
	for (const TaskStatistics& stats : taskStats) sortedTaskIds.append(stats.taskId);
	const int missingTaskCount = QSet<QString>(taskIds.begin(), taskIds.end()).size()
		- QSet<QString>(sortedTaskIds.begin(), sortedTaskIds.end()).size();

	struct TaskFileInfo { QString taskId; QString taskName; int fileCount; ChecksumAlgorithm algo; };
	QList<TaskFileInfo> taskFileInfos;
	qint64 totalFiles = 0;  
	QHash<QString, QString> taskNameMap;
	for (const TaskStatistics& stats : taskStats) taskNameMap[stats.taskId] = stats.taskName;
	QHash<QString, ChecksumAlgorithm> taskAlgoMap;
	for (const TaskRecord& record : records) taskAlgoMap[record.id] = record.checksumAlgorithm;
	for (const QString& taskId : sortedTaskIds) {
		int count = queryFileRecordCount(taskId, threadDbs, &queryOk);
		if (!queryOk) {
		emit errorOccurred(tr("Failed to query report data"));
		return generatedFiles;
	}
		taskFileInfos.append({ taskId, taskNameMap.value(taskId), count, taskAlgoMap.value(taskId, ChecksumAlgorithm::XXH64) });
		totalFiles += count;
	}

	
	const qint64 totalParts64 = (totalFiles + maxFilesPerReport - 1) / maxFilesPerReport;
	int totalParts = static_cast<int>(qMin<qint64>(qMax<qint64>(totalParts64, 1),
	                                              (std::numeric_limits<int>::max)()));

	auto generateSummarySection = [&](QTextStream& stream, int partIndex, int partTotal) {
		stream << "<!DOCTYPE html>\n<html lang=\"zh-CN\">\n<head>\n";
		stream << "    <meta charset=\"UTF-8\">\n";
		stream << "    <meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\">\n";
		stream << "    <title>" << tr("Task Summary Report");
		if (partTotal > 1) stream << " (" << (partIndex + 1) << "/" << partTotal << ")";
		stream << "</title>\n";
		stream << "    <style>\n" << generateExportCSS() << "    </style>\n</head>\n<body>\n    <div class=\"container\">\n";

		stream << "        <div class=\"report-header\">\n";
		stream << "            <div class=\"report-title\">\n";
		stream << "                <h1>" << tr("Task Summary Report") << "</h1>\n";
		stream << "            </div>\n";
		if (partTotal > 1) {
			stream << "            <p class=\"part-info\">" << tr("Part %1 of %2").arg(partIndex + 1).arg(partTotal)
				<< " | " << tr("Total files: %1").arg(fmtNum(totalFiles)) << "</p>\n";
		}
		stream << "        </div>\n";

		if (partIndex == 0) {
			if (missingTaskCount > 0) {
				stream << "        <p style=\"color:#b26a00;\"><b>"
				       << tr("Warning: %1 selected task(s) were unavailable and excluded from this report.").arg(missingTaskCount)
				       << "</b></p>\n";
			}
			stream << "        <h2>" << tr("Overall Statistics") << "</h2>\n";
			stream << "        <table width=\"100%\">\n";
			stream << "            <tr><th>" << tr("Tasks") << "</th><th>" << tr("Total Files") << "</th><th>" << tr("Total Size") << "</th><th>" << tr("Total Duration") << "</th><th>" << tr("Avg Speed") << "</th></tr>\n";
			stream << "            <tr>";
			stream << "<td><span class=\"stat-value\">" << fmtNum(summary.taskCount) << "</span></td>";
			stream << "<td><span class=\"stat-value\">" << fmtNum(summary.totalFiles) << "</span></td>";
			stream << "<td><span class=\"stat-value\">" << formatBytes(summary.totalBytes) << "</span></td>";
			stream << "<td><span class=\"stat-value\">" << formatDuration(summary.totalDurationSeconds) << "</span></td>";
			stream << "<td><span class=\"stat-value\">" << QString::number(summary.averageSpeedMBps, 'f', 2) << " MB/s</span></td>";
			stream << "</tr>\n        </table>\n";

			if (!summary.formatDistribution.isEmpty()) {
				stream << "        <h2>" << tr("File Format Distribution") << "</h2>\n";
				stream << generateFormatDistributionTables(summary.formatDistribution, "export", tr("Special Formats"));
			}

			if (!taskStats.isEmpty()) {
				stream << "        <h2>" << tr("Task Statistics") << "</h2>\n";
				stream << "        <table width=\"100%\" class=\"task-table\">\n";
				stream << "            <tr><th width=\"5%\">" << tr("No.") << "</th><th width=\"19%\">" << tr("Task Name") << "</th><th width=\"6%\">" << tr("Files") << "</th><th width=\"8%\">" << tr("Data Size") << "</th><th width=\"16%\">" << tr("Created Time") << "</th><th width=\"16%\">" << tr("Start Time") << "</th><th width=\"16%\">" << tr("End Time") << "</th><th width=\"8%\">" << tr("Duration") << "</th><th width=\"6%\">" << tr("Backups") << "</th></tr>\n";
				int taskIndex = 1;
				for (const TaskStatistics& stats : taskStats) {
					int completedBackups = allSubTaskTimes.value(stats.taskId).size();
					stream << "            <tr>";
					stream << "<td>" << taskIndex++ << "</td>";
					stream << "<td>" << truncateTaskName(stats.taskName).toHtmlEscaped() << "</td>";
					stream << "<td>" << fmtNum(stats.totalFiles) << "</td>";
					stream << "<td>" << formatBytes(stats.totalBytes) << "</td>";
					stream << "<td>" << (stats.createdAt.isValid() ? stats.createdAt.toString("yyyy-MM-dd HH:mm:ss") : "-") << "</td>";
					stream << "<td>" << (stats.startedAt.isValid() ? stats.startedAt.toString("yyyy-MM-dd HH:mm:ss") : "-") << "</td>";
					stream << "<td>" << (stats.completedAt.isValid() ? stats.completedAt.toString("yyyy-MM-dd HH:mm:ss") : "-") << "</td>";
					stream << "<td>" << formatDuration(stats.durationSeconds) << "</td>";
					stream << "<td>" << completedBackups << "</td>";
					stream << "</tr>\n";
				}
				stream << "        </table>\n";
			}
		}
	};

	QString basePath = outputPath;
	QString ext = ".html";
	if (basePath.endsWith(".html", Qt::CaseInsensitive)) {
		basePath = basePath.left(basePath.length() - 5);
	} else if (basePath.endsWith(".htm", Qt::CaseInsensitive)) {
		basePath = basePath.left(basePath.length() - 4);
	}

	
	const int htmlPhaseStart = HTML_EXPORT_PHASE_QUERY + HTML_EXPORT_PHASE_STATS; 
	const int writePhaseStart = htmlPhaseStart + HTML_EXPORT_PHASE_HTML; 

	int digits = (totalParts < 2) ? 1 : static_cast<int>(std::floor(std::log10(totalParts))) + 1;
	for (int part = 0; part < totalParts; ++part) {
		
		if (cancelFlag && cancelFlag->load(std::memory_order_relaxed)) {
			
			for (const QString& f : generatedFiles) {
				QFile::remove(f);
			}
			return QStringList();
		}

		
		double partRange = (double)HTML_EXPORT_PHASE_HTML / totalParts;
		int partBase = htmlPhaseStart + (int)(part * partRange);
		int partRangeInt = (part == totalParts - 1) ? (writePhaseStart - partBase) : ((int)((part + 1) * partRange) - (int)(part * partRange));

		
		double writePartRange = (double)HTML_EXPORT_PHASE_WRITE / totalParts;
		int writePartBase = writePhaseStart + (int)(part * writePartRange);

		QString filePath;
		if (totalParts == 1) {
			filePath = basePath + ext;
		} else {
			filePath = QString("%1_%2%3").arg(basePath).arg(part + 1, digits, 10, QChar('0')).arg(ext);
		}
		QFile file(filePath);
		if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
			qWarning() << "StatisticsService: Failed to open split report:" << filePath << file.errorString();
			for (const QString& f : generatedFiles) {
				QFile::remove(f);
			}
			emit errorOccurred(tr("Failed to create file: %1").arg(filePath));
			return QStringList();
		}

		QTextStream stream(&file);
		stream.setEncoding(QStringConverter::Utf8);
		generateSummarySection(stream, part, totalParts);

		
		if (partBase > lastReportedPermille) {
			lastReportedPermille = partBase;
			if (reportProgress(progress, cancelFlag, partBase, tr("Generating HTML..."))) {
				file.close();
				QFile::remove(filePath);
				for (const QString& f : generatedFiles) {
					QFile::remove(f);
				}
				return QStringList();
			}
		}

		int partStartFile = part * maxFilesPerReport;
		int partEndFile = qMin(partStartFile + maxFilesPerReport, totalFiles);
		int partFileCount = partEndFile - partStartFile;
		
		if (showFileDetails && totalFiles > 0) {
			stream << "        <h2>" << tr("File Details") << " (" << (partStartFile + 1) << " - " << partEndFile << " / " << fmtNum(totalFiles) << ")</h2>\n";
		} else {
			stream << "        <h2>" << tr("File Details") << " (0)</h2>\n";
		}

		int remaining = maxFilesPerReport;
		int globalIndex = 0;
		int filesProcessedInPart = 0;
		double progressPerFileInPart = (partFileCount > 0) ? (double)partRangeInt / partFileCount : 0;
		double writeProgressPerFile = (partFileCount > 0) ? writePartRange / partFileCount : 0;

		for (const TaskFileInfo& tfi : taskFileInfos) {
			if (remaining <= 0) break;
			if (tfi.fileCount <= 0 || globalIndex + tfi.fileCount <= partStartFile) {
				globalIndex += tfi.fileCount;
				continue;
			}

			
			if (cancelFlag && cancelFlag->load(std::memory_order_relaxed)) {
				file.close();
				QFile::remove(filePath);
				for (const QString& f : generatedFiles) {
					QFile::remove(f);
				}
				return QStringList();
			}

			int taskOffset = 0;
			if (globalIndex < partStartFile) taskOffset = partStartFile - globalIndex;
			int taskLimit = qMin(remaining, tfi.fileCount - taskOffset);

			stream << "        <div class=\"task-section\">\n";
			stream << "            <div class=\"task-header\"><div class=\"task-title\">" << truncateTaskName(tfi.taskName).toHtmlEscaped() << "</div></div>\n";
			stream << "            <table width=\"100%\">\n";
			stream << "                <tr><th width=\"5%\">" << tr("No.") << "</th><th width=\"30%\">" << tr("File Name") << "</th><th width=\"7%\">" << tr("Format") << "</th><th width=\"8%\">" << tr("Size") << "</th><th width=\"35%\">" << tr("Checksum") << " (" << checksumAlgorithmDisplayName(tfi.algo) << ")</th><th width=\"15%\">" << tr("Completed Time") << "</th></tr>\n";

			QList<FileRecord> pageFiles = queryFileRecordsPaginated(tfi.taskId, taskOffset, taskLimit, threadDbs, &queryOk);
			if (!queryOk) {
				file.close();
				QFile::remove(filePath);
				for (const QString& f : generatedFiles) {
					QFile::remove(f);
				}
				emit errorOccurred(tr("Failed to query file records"));
				return QStringList();
			}
			int displayIndex = taskOffset + 1;
			for (const FileRecord& fr : pageFiles) {
				
				
				int globalProgress = writePartBase + (int)(filesProcessedInPart * writeProgressPerFile);
				if (globalProgress > lastReportedPermille) {
					lastReportedPermille = globalProgress;
					if (reportProgress(progress, cancelFlag, globalProgress, tr("Writing file..."))) {
						file.close();
						QFile::remove(filePath);
						for (const QString& f : generatedFiles) {
							QFile::remove(f);
						}
						return QStringList();
					}
				}
				filesProcessedInPart++;

				stream << "                <tr>";
				stream << "<td>" << displayIndex++ << "</td>";
				stream << "<td style=\"text-align:left\">" << fr.fileName.toHtmlEscaped() << "</td>";
				stream << "<td>" << formatFileExtensionHtml(fr.fileExtension) << "</td>";
				stream << "<td>" << formatBytes(fr.fileSize) << "</td>";
				stream << "<td class=\"checksum\">" << (fr.checksum.isEmpty() ? "-" : formatChecksumDisplay(fr.checksum, fr.checksumType).toHtmlEscaped()) << "</td>";
				stream << "<td>" << (fr.checksumDate.isValid() ? fr.checksumDate.toString("yyyy-MM-dd HH:mm:ss") : "-") << "</td>";
				stream << "</tr>\n";
			}
			stream << "            </table>\n";
			stream << "        </div>\n";

			remaining -= taskLimit;
			globalIndex += tfi.fileCount;
		}

		stream << "        <div class=\"timestamp\">" << tr("Report generated: ")
			<< QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss") << "</div>\n";
		stream << "    </div>\n</body>\n</html>\n";

		stream.flush();
		if (stream.status() != QTextStream::Ok || file.error() != QFile::NoError) {
			qWarning() << "StatisticsService: Failed to write split report:" << file.errorString();
			file.close();
			QFile::remove(filePath);
			for (const QString& f : generatedFiles) {
				QFile::remove(f);
			}
			emit errorOccurred(tr("Failed to write report file: %1").arg(file.errorString()));
			return QStringList();
		}

		file.close();
		generatedFiles.append(filePath);

		
		int writeEnd = (part == totalParts - 1) ? 1000 : (writePartBase + (int)writePartRange);
		if (writeEnd > lastReportedPermille) {
			lastReportedPermille = writeEnd;
			if (reportProgress(progress, cancelFlag, writeEnd, tr("Writing file..."))) {
				
				for (const QString& f : generatedFiles) {
					QFile::remove(f);
				}
				return QStringList();
			}
		}
	}

	if (!generatedFiles.isEmpty()) emit reportGenerated(generatedFiles.first());
	return generatedFiles;
}




QMap<QString, int> StatisticsService::calculateTaskFormatDistribution(const QString& taskId)
{
	if (!m_repository) {
		return QMap<QString, int>();
	}

	
	return m_repository->getFileFormatDistributionSQL(taskId);
}

void StatisticsService::mergeFormatDistribution(QMap<QString, int>& target, const QMap<QString, int>& source)
{
	for (auto it = source.constBegin(); it != source.constEnd(); ++it) {
		target[it.key()] += it.value();
	}
}

