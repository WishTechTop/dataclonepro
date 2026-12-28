/*
 * DataClonePro - Data Models
 * Core data structures for the application
 * Copyright (C) 2026
 */

#ifndef DATAMODELS_H
#define DATAMODELS_H

#include <QString>
#include <QStringList>
#include <QDateTime>
#include <QList>
#include <QDebug>

 
enum class ChecksumAlgorithm {
	MD5,
	XXH64,     
	XXH3,      
	XXH128,    
	BLAKE3,
	FileSize,
	SHA256     
};


inline ChecksumAlgorithm safeChecksumAlgorithm(int value) {
	switch (value) {
	case 0: return ChecksumAlgorithm::MD5;
	case 1: return ChecksumAlgorithm::XXH64;
	case 2: return ChecksumAlgorithm::XXH3;
	case 3: return ChecksumAlgorithm::XXH128;
	case 4: return ChecksumAlgorithm::BLAKE3;
	case 5: return ChecksumAlgorithm::FileSize;
	case 6: return ChecksumAlgorithm::SHA256;
	default:
		qWarning("Invalid ChecksumAlgorithm value %d, defaulting to XXH64", value);
		return ChecksumAlgorithm::XXH64;
	}
}

  
struct TaskConfig {
	QString taskName;
	QString sourcePath;
	QStringList destinationPaths;  

	
	bool enableCopyPhase = true;

	
	ChecksumAlgorithm checksumAlgorithm = ChecksumAlgorithm::XXH64;
	bool skipIdenticalFiles = false;
	bool keepSourceDirName = true;  

	
	bool enableNotification = false;

	
	bool parallelCopy = false;

	
	bool recordFileDetails = true;

	bool isValid() const {
		return !taskName.isEmpty() &&
			!sourcePath.isEmpty() &&
			!destinationPaths.isEmpty() &&
			destinationPaths.size() <= 3;
	}
};

  
struct CopyConfig {
	QString sourcePath;
	QStringList destinationPaths;
	ChecksumAlgorithm checksumAlgorithm = ChecksumAlgorithm::XXH64;
	bool skipIdenticalFiles = false;
	bool parallelCopy = false;  
};

  
struct FileInfo {
	QString filePath;
	QString fileName;
	QString extension;
	qint64 size = 0;
	QDateTime modifiedDate;
	QString checksum;

	bool isValid() const {
		return !filePath.isEmpty();
	}
};

  
enum class FileStatus {
	Pending,
	Copying,
	Verifying,
	Completed,
	Failed,
	Skipped
};


inline FileStatus safeFileStatus(int value) {
	switch (value) {
	case 0: return FileStatus::Pending;
	case 1: return FileStatus::Copying;
	case 2: return FileStatus::Verifying;
	case 3: return FileStatus::Completed;
	case 4: return FileStatus::Failed;
	case 5: return FileStatus::Skipped;
	default:
		qWarning("Invalid FileStatus value %d, defaulting to Pending", value);
		return FileStatus::Pending;
	}
}

  
struct FileProgress {
	QString filePath;
	QString fileName;
	QString format;
	qint64 size = 0;
	qint64 bytesCopied = 0;
	qint64 verifiedBytes = 0;      
	double progress = 0.0;         
	FileStatus status = FileStatus::Pending;
	QString errorMessage;
	QString checksum;              
	QDateTime createdDate;         
	QDateTime checksumDate;        
	ChecksumAlgorithm checksumType = ChecksumAlgorithm::XXH64;  
	int destIndex = 0;             
	QString destinationPath;       

	double getProgressPercent() const {
		if (size <= 0) return 0.0;
		return static_cast<double>(bytesCopied) / size * 100.0;
	}

	
	
	
	double getWorkProgressPercent(bool verifyIncluded) const {
		if (size <= 0) return 0.0;
		const double done = static_cast<double>(bytesCopied)
			+ (verifyIncluded ? static_cast<double>(verifiedBytes) : 0.0);
		const double total = verifyIncluded ? static_cast<double>(size) * 2.0
			: static_cast<double>(size);
		return done / total * 100.0;
	}
};

  
struct FileResult {
	QString fileName;
	QString sourcePath;
	QString destinationPath;
	qint64 size = 0;
	QString checksum;
	ChecksumAlgorithm checksumType = ChecksumAlgorithm::XXH64;
	bool verified = false;
	bool skipped = false;   
	QString errorMessage;
};

  
struct TaskResult {
	QString taskId;
	QString taskName;
	QString sourcePath;
	QStringList destinationPaths;
	ChecksumAlgorithm checksumAlgorithm = ChecksumAlgorithm::XXH64;

	QDateTime startTime;
	QDateTime endTime;

	int totalFiles = 0;
	int successFiles = 0;
	int failedFiles = 0;
	int skippedFiles = 0;

	qint64 totalBytes = 0;
	qint64 copiedBytes = 0;
	double avgSpeedMBps = 0.0;

	QList<FileResult> fileResults;

	QString errorMessage;

	double getDurationSeconds() const {
		if (!startTime.isValid() || !endTime.isValid()) return 0.0;
		if (endTime < startTime) return 0.0;
		return startTime.msecsTo(endTime) / 1000.0;
	}

	double getSuccessRate() const {
		if (totalFiles <= 0) return 0.0;
		return static_cast<double>(successFiles) / totalFiles * 100.0;
	}
};

  
namespace SslVerifyMode {
	enum Type {
		Strict,         
		AllowSelfSigned, 
		IgnoreErrors    
	};
}

  
struct NotificationConfig {
	
	bool emailEnabled = false;
	QString smtpServer;
	int smtpPort = 587;
	QString emailUsername;
	QString emailPassword;
	QString recipientEmail;
	int smtpTimeoutMs = 60000;
	
	
	SslVerifyMode::Type sslVerifyMode = SslVerifyMode::Strict;
	QStringList allowedSslErrors;  

	bool hasEmailConfig() const {
		return emailEnabled && !smtpServer.isEmpty() && !emailUsername.isEmpty()
			&& !emailPassword.isEmpty() && !recipientEmail.isEmpty()
			&& smtpPort > 0 && smtpPort <= 65535;
	}
	
	bool shouldVerifySsl() const {
		return sslVerifyMode != SslVerifyMode::IgnoreErrors;
	}
	
	bool allowSelfSigned() const {
		return sslVerifyMode == SslVerifyMode::AllowSelfSigned;
	}
};

  
struct AppSettings {
	int defaultDestinationCount = 2;           
	ChecksumAlgorithm defaultChecksumAlgorithm = ChecksumAlgorithm::XXH64;  
	int taskListPageSize = 20;                 
	int fileListPageSize = 100;                
	QString defaultLanguage = "zh";            
	bool showArchivedTab = true;               
	int taskQueryDaysRange = 30;               
	int fileQueryDaysRange = 30;               
	bool recordFileDetails = true;             
};

  
struct ReportConfig {
	QString outputDirectory;
	bool generateHTML = true;
	bool generateMHL = true;
};

  
struct SpeedTestResult {
	double readSpeedMBps = 0.0;
	double writeSpeedMBps = 0.0;
	QString diskPath;
	QDateTime testTime;

	bool isValid() const {
		return readSpeedMBps >= 0 && writeSpeedMBps >= 0;
	}
};

  
struct TaskTimeInfo {
	QDateTime startTime;
	QDateTime endTime;
	QDateTime estimatedEndTime;
	qint64 actualDurationMs = 0;
	qint64 estimatedDurationMs = 0;
	double currentSpeedMBps = 0.0;
	double avgSpeedMBps = 0.0;

	bool hasStarted() const { return startTime.isValid(); }
	bool hasEnded() const { return endTime.isValid(); }

	  
	QString formatDuration(qint64 ms) const {
		if (ms < 0) return "-";
		qint64 secs = ms / 1000;
		qint64 mins = secs / 60;
		secs = secs % 60;
		qint64 hours = mins / 60;
		mins = mins % 60;
		if (hours > 0) {
			return QString("%1:%2:%3")
				.arg(hours)
				.arg(mins, 2, 10, QChar('0'))
				.arg(secs, 2, 10, QChar('0'));
		}
		return QString("%1:%2").arg(mins).arg(secs, 2, 10, QChar('0'));
	}

	  
	QString getActualDurationString() const {
		return formatDuration(actualDurationMs);
	}

	  
	QString getEstimatedDurationString() const {
		return formatDuration(estimatedDurationMs);
	}

	  
	qint64 getRemainingTimeMs() const {
		if (!hasStarted()) return -1;
		if (hasEnded()) return 0;

		
		if (estimatedEndTime.isValid() && currentSpeedMBps > 0) {
			qint64 remaining = startTime.msecsTo(estimatedEndTime) - startTime.msecsTo(QDateTime::currentDateTime());
			return remaining > 0 ? remaining : 0;
		}

		
		if (estimatedDurationMs > 0) {
			qint64 elapsed = startTime.msecsTo(QDateTime::currentDateTime());
			qint64 remaining = estimatedDurationMs - elapsed;
			return remaining > 0 ? remaining : 0;
		}

		return -1;
	}

	  
	QString getRemainingTimeString() const {
		qint64 remaining = getRemainingTimeMs();
		if (remaining < 0) return "-";
		return formatDuration(remaining);
	}
};

  
struct SubTaskTimeInfo {
	QString subTaskId;           
	TaskTimeInfo timeInfo;
	qint64 totalBytes = 0;
	qint64 copiedBytes = 0;
};

  
namespace SubTaskType {
	enum Type {
		Copy       
	};
}

  
struct SubTaskProgress {
	SubTaskType::Type type = SubTaskType::Copy;
	QString name;                           
	QString destinationPath;                
	QList<FileProgress> copyFiles;          
	ChecksumAlgorithm checksumType = ChecksumAlgorithm::XXH64;

	
	TaskTimeInfo timeInfo;

	
	int completedFileCount = 0;
	qint64 completedTotalSize = 0;

	  
	QString getFileInfoString() const {
		if (completedFileCount == 0) return "-";
		QString sizeStr;
		if (completedTotalSize < 1024 * 1024) {
			sizeStr = QString("%1 KB").arg(completedTotalSize / 1024.0, 0, 'f', 1);
		}
		else if (completedTotalSize < 1024LL * 1024 * 1024) {
			sizeStr = QString("%1 MB").arg(completedTotalSize / (1024.0 * 1024.0), 0, 'f', 1);
		}
		else {
			sizeStr = QString("%1 GB").arg(completedTotalSize / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
		}
		return QString("%1 files, %2").arg(completedFileCount).arg(sizeStr);
	}
};


Q_DECLARE_METATYPE(SpeedTestResult)
Q_DECLARE_METATYPE(TaskResult)
Q_DECLARE_METATYPE(FileResult)
Q_DECLARE_METATYPE(FileProgress)

  
inline void registerDataModelMetaTypes()
{
	qRegisterMetaType<TaskConfig>("TaskConfig");
	qRegisterMetaType<FileInfo>("FileInfo");
	qRegisterMetaType<SubTaskProgress>("SubTaskProgress");
	qRegisterMetaType<TaskTimeInfo>("TaskTimeInfo");
	qRegisterMetaType<SubTaskTimeInfo>("SubTaskTimeInfo");
	qRegisterMetaType<SpeedTestResult>("SpeedTestResult");
	qRegisterMetaType<TaskResult>("TaskResult");
	qRegisterMetaType<FileResult>("FileResult");
	qRegisterMetaType<FileProgress>("FileProgress");
}

  
inline QString formatChecksumDisplay(const QString& checksum, ChecksumAlgorithm type)
{
    if (checksum.isEmpty()) return QString();
    if (type != ChecksumAlgorithm::FileSize) return checksum;
    
    
    bool ok;
    qint64 value = checksum.toLongLong(&ok);
    if (!ok) return checksum;
    
    QString numStr = QString::number(value);
    int len = numStr.length();
    QString formatted;
    for (int i = 0; i < len; ++i) {
        if (i > 0 && (len - i) % 3 == 0) {
            formatted += ',';
        }
        formatted += numStr[i];
    }
    return formatted + " bytes";
}

#endif 

