/*
 * DataClonePro - Task List Panel Implementation
 * Copyright (C) 2026
 */

#include "tasklistpanel.h"
#include "progressview.h"
#include "logviewdialog.h"
#include "paginationutils.h"
#include "visibletabwidget.h"
#include "core/taskmanager.h"
#include "core/taskrepository.h"
#include "iconbutton.h"
#include "indicatordot.h"
#include "utils/diskutils.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QTreeWidget>
#include <QHeaderView>
#include <QPushButton>
#include <QSplitter>
#include <QProgressBar>
#include <QLabel>
#include <QEvent>
#include <atomic>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QShowEvent>
#include <QResizeEvent>
#include <QMessageBox>
#include <QTimer>
#include <QScrollBar>
#include <QPainter>
#include <QApplication>
#include <QProgressDialog>
#include <QFutureWatcher>
#include <QTabWidget>
#include <QMenu>
#include <QInputDialog>
#include <QHeaderView>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QThread>
#include <QtConcurrent>
#include <QLocale>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include <QShortcut>
#include <QPropertyAnimation>
#include <QToolTip>
#include <QDesktopServices>
#include <QUrl>
#include <QSet>
#include <QJsonObject>
#include <QJsonDocument>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QPointer>

#include "core/shardmanager.h"

   
class HardDeleteWorker : public QObject
{
	Q_OBJECT
public:
	HardDeleteWorker(const QStringList& taskIds, const QStringList& dbPaths, QObject* parent = nullptr)
		: QObject(parent), m_taskIds(taskIds), m_dbPaths(dbPaths) {
		m_dbPaths.removeDuplicates();
	}

	
	static constexpr int FILE_DELETE_BATCHES = 50;
	
	static constexpr int IN_BATCH_SIZE = 500;

	 
	void cancel() { m_cancelled.storeRelease(1); }
	bool isCancelled() const { return m_cancelled.loadAcquire() != 0; }

	int deletedCount() const { return m_deletedCount.loadAcquire(); }
	int preservedCount() const { return m_preservedCount.loadAcquire(); }

signals:
	void scanProgress(int currentStep, int totalScanSteps);
	void scanFinished(int scanSteps, int deleteSteps);
	void progress(int taskNo, int totalTasks, int deletedFiles, int totalFiles,
		int deleteStep, int totalDeleteSteps);
	void deletionCompleted();
	void finished(int deletedCount);
	void vacuumProgress(int done, int total);
	void vacuumFinished();
	void cancelled();
	void pendingDbSaveRetryRequested();

public slots:
	void doWork();

private:
	QStringList m_taskIds;
	QStringList m_dbPaths;
	QAtomicInt m_cancelled{ 0 };
	QAtomicInt m_deletedCount{ 0 };
	QAtomicInt m_preservedCount{ 0 };
	QStringList m_failedShardNames;
	mutable QMutex m_failedShardNamesMutex;

public:
	QStringList failedShardNames() const {
		QMutexLocker locker(&m_failedShardNamesMutex);
		return m_failedShardNames;
	}
};




static void computeSizeInfo(qint64 totalSize, QString& sizeValue, QString& sizeUnit)
{
	if (totalSize < 1024LL * 1024) {
		sizeValue = QString::number(totalSize / 1024.0, 'f', 1);
		sizeUnit = "KB";
	}
	else if (totalSize < 1024LL * 1024 * 1024) {
		sizeValue = QString::number(totalSize / (1024.0 * 1024.0), 'f', 1);
		sizeUnit = "MB";
	}
	else if (totalSize < 1024LL * 1024 * 1024 * 1024) {
		sizeValue = QString::number(totalSize / (1024.0 * 1024.0 * 1024.0), 'f', 2);
		sizeUnit = "GB";
	}
	else if (totalSize < 1024LL * 1024 * 1024 * 1024 * 1024) {
		sizeValue = QString::number(totalSize / (1024.0 * 1024.0 * 1024.0 * 1024.0), 'f', 2);
		sizeUnit = "TB";
	}
	else {
		sizeValue = QString::number(totalSize / (1024.0 * 1024.0 * 1024.0 * 1024.0 * 1024.0), 'f', 2);
		sizeUnit = "PB";
	}
}


static void setItemColumnAlignments(QTreeWidgetItem* item)
{
	item->setTextAlignment(1, Qt::AlignCenter);  
	item->setTextAlignment(3, Qt::AlignCenter);  
	item->setTextAlignment(5, Qt::AlignCenter);  
	item->setTextAlignment(6, Qt::AlignCenter);  
	item->setTextAlignment(7, Qt::AlignRight | Qt::AlignVCenter);  
}


static void setFileInfoData(QTreeWidgetItem* item, int column, int fileCount, qint64 totalSize, bool hasFileDetails = true)
{
	if (fileCount == 0) {
		item->setText(column, "-");
		item->setData(column, FileCountRole, QVariant());
		item->setData(column, FileDetailAvailableRole, QVariant());
		return;
	}
	QString sizeValue, sizeUnit;
	computeSizeInfo(totalSize, sizeValue, sizeUnit);
	item->setData(column, FileCountRole, QString::number(fileCount));
	item->setData(column, FileSizeValueRole, sizeValue);
	item->setData(column, FileSizeUnitRole, sizeUnit);
	item->setData(column, FileDetailAvailableRole, hasFileDetails ? QStringLiteral("1") : QStringLiteral("0"));
	QString indicator = hasFileDetails ? QString::fromUtf8("\xe2\x97\x8f") : QString::fromUtf8("\xe2\x97\x8b");
	item->setText(column, QString("%1 %2,  %3 %4 %5").arg(QLocale().toString(fileCount)).arg(QObject::tr("files")).arg(sizeValue).arg(sizeUnit).arg(indicator));
}


static QString getPathWithoutDrive(const QString& path)
{
	if (path.isEmpty()) return QString();

	QString normalizedPath = QDir::toNativeSeparators(path);

#ifdef Q_OS_WIN
	
	if (normalizedPath.length() >= 2 && normalizedPath[1] == ':') {
		return normalizedPath.mid(2);  
	}
#else
	
	return normalizedPath;
#endif

	return normalizedPath;
}





static Task::Status queuedTaskRestoreStatus(const Task* task)
{
	const Task::Status previous = task->getPreviousStatus();
	if (previous == Task::Status::Scanning && !task->hasRunningWorkers()) {
		return Task::Status::Pending;
	}
	return previous;
}


void TaskItemDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
	
	QVariant colorVar = index.data(SelectionColorRole);
	if (colorVar.isValid()) {
		QColor bgColor = colorVar.value<QColor>();
		
		QRect bgRect = option.rect.adjusted(0, 0, 0, -1);
		painter->fillRect(bgRect, bgColor);
	}

	
	QVariant fileCountVar = index.data(FileCountRole);
	if (index.column() == 4 && fileCountVar.isValid()) {
		painter->save();
		painter->setRenderHint(QPainter::Antialiasing);
		
		QRect clipRect = option.rect.adjusted(0, 0, 0, -1);
		painter->setClipRect(clipRect);

		
		QFont baseFont("Segoe UI", 10);
		baseFont.setStyleHint(QFont::SansSerif);
		QVariant fontVar = index.data(Qt::FontRole);
		if (fontVar.isValid()) {
			QFont itemFont = fontVar.value<QFont>();
			if (itemFont.bold()) {
				baseFont.setBold(true);
			}
		}

		QString fileCount = fileCountVar.toString();
		QString sizeValue = index.data(FileSizeValueRole).toString();
		QString sizeUnit = index.data(FileSizeUnitRole).toString();

		QColor textColor("#e0e0e0");
		QVariant fgVar = index.data(Qt::ForegroundRole);
		if (fgVar.isValid()) {
			textColor = fgVar.value<QColor>();
		}
		painter->setPen(textColor);

		QRect rect = option.rect;
		int x = rect.left() + 20;
		int y = rect.top();
		int h = rect.height();

		QFontMetrics fm(baseFont);
		
		int digitWidth = fm.horizontalAdvance('0');
		int countFieldWidth = digitWidth * 10;  
		int sizeFieldWidth = digitWidth * 7;    

		painter->setFont(baseFont);

		
		QRect countRect(x, y, countFieldWidth, h);
		int actualCountWidth = fm.horizontalAdvance(fileCount);
		if (actualCountWidth > countFieldWidth) {
			
			painter->drawText(countRect, Qt::AlignLeft | Qt::AlignVCenter, fileCount);
			x += actualCountWidth;
		}
		else {
			painter->drawText(countRect, Qt::AlignRight | Qt::AlignVCenter, fileCount);
			x += countFieldWidth;
		}

		
		QString filesLabel = QObject::tr("files");
		QString sep = " " + filesLabel + ",  ";
		painter->drawText(QRect(x, y, fm.horizontalAdvance(sep), h), Qt::AlignLeft | Qt::AlignVCenter, sep);
		x += fm.horizontalAdvance(sep);

		
		QRect sizeRect(x, y, sizeFieldWidth, h);
		painter->drawText(sizeRect, Qt::AlignRight | Qt::AlignVCenter, sizeValue);
		x += sizeFieldWidth;

		
		QString unitStr = " " + sizeUnit;
		painter->drawText(QRect(x, y, fm.horizontalAdvance(unitStr), h), Qt::AlignLeft | Qt::AlignVCenter, unitStr);
		x += fm.horizontalAdvance(unitStr);

		
		QVariant hasDetailVar = index.data(FileDetailAvailableRole);
		if (hasDetailVar.isValid() && !index.parent().isValid()) {
			x += digitWidth;
			int circleDiameter = digitWidth;
			int circleY = y + (h - circleDiameter) / 2;
			bool isWorkspace = false;
			if (option.widget) {
				isWorkspace = (option.widget->objectName() == QLatin1String("taskListTree"));
			}
			if (hasDetailVar.toString() == QStringLiteral("1")) {
				QColor fillColor = isWorkspace ? QColor("#e8a855") : textColor;
				painter->setBrush(fillColor);
				painter->setPen(Qt::NoPen);
				painter->drawEllipse(x, circleY, circleDiameter, circleDiameter);
			}
			else {
				painter->setBrush(Qt::NoBrush);
				painter->setPen(QPen(textColor, 1));
				painter->drawEllipse(x, circleY, circleDiameter, circleDiameter);
			}
		}

		
		painter->setClipping(false);
		painter->setPen(QColor("#2d2d2d"));
		int bottom = option.rect.bottom();
		painter->drawLine(option.rect.left(), bottom, option.rect.right(), bottom);

		painter->restore();
		return;
	}

	
	QStyleOptionViewItem opt = option;
	opt.state &= ~QStyle::State_Selected;  
	opt.state &= ~QStyle::State_MouseOver; 
	
	if (index.column() == 7) {
		opt.rect.adjust(0, 0, -8, 0);
	}
	QStyledItemDelegate::paint(painter, opt, index);
}



void TaskListPanel::dbgLog(const QString& hypothesisId, const QString& location, const QString& msg, const QJsonObject& data) const
{
	Q_UNUSED(hypothesisId)
		Q_UNUSED(location)
		Q_UNUSED(msg)
		Q_UNUSED(data)
		
}

bool TaskListPanel::dbgItemInTree(QTreeWidgetItem* item) const
{
	if (!item || !m_taskTree) return false;
	for (int i = 0; i < m_taskTree->topLevelItemCount(); ++i) {
		QTreeWidgetItem* top = m_taskTree->topLevelItem(i);
		if (top == item) return true;
		for (int j = 0; j < top->childCount(); ++j) {
			if (top->child(j) == item) return true;
		}
	}
	return false;
}


TaskListPanel::TaskListPanel(TaskManager* taskManager, QWidget* parent)
	: QWidget(parent)
	, m_taskManager(taskManager)
	, m_taskRepository(nullptr)
	, m_itemDelegate(nullptr)
{
	setupUI();

	m_lastDetailUpdateTimer.start();
	m_lastTimeColumnUpdateTimer.start();

	connect(m_taskManager, &TaskManager::taskAdded, this, &TaskListPanel::onTaskAdded);
	connect(m_taskManager, &TaskManager::taskRemoved, this, &TaskListPanel::onTaskRemoved);
	connect(m_taskManager, &TaskManager::taskStarted, this, &TaskListPanel::onTaskStarted);
	connect(m_taskManager, &TaskManager::taskCompleted, this, &TaskListPanel::onTaskCompleted);
	connect(m_taskManager, &TaskManager::taskProgressUpdated, this, &TaskListPanel::onTaskProgressUpdated);
	connect(m_taskManager, &TaskManager::taskStatusChanged, this, &TaskListPanel::onTaskStatusChanged);
	connect(m_taskManager, &TaskManager::taskAlreadyRunning, this, [this](const QString& taskId) {
		Q_UNUSED(taskId);
		addLogEntry(tr("Another task is already running. Please wait for it to finish."), LogType::Warning);
		QMessageBox::information(this, tr("Task Running"),
			tr("Another task is already running. Please wait for it to finish."));
		});

	m_dbRetryTimer = new QTimer(this);
	m_dbRetryTimer->setInterval(2000);
	m_dbRetryTimer->setSingleShot(false);
	connect(m_dbRetryTimer, &QTimer::timeout, this, &TaskListPanel::retryPendingDbOperations);
}

TaskListPanel::~TaskListPanel()
{
	if (!m_shuttingDown.load()) {
		prepareShutdown();
	}

	QThreadPool::globalInstance()->waitForDone(1000);

	if (m_dbRetryTimer) {
		m_dbRetryTimer->stop();
		delete m_dbRetryTimer;
		m_dbRetryTimer = nullptr;
	}
	if (m_scrollBarHideTimer) {
		m_scrollBarHideTimer->stop();
		delete m_scrollBarHideTimer;
		m_scrollBarHideTimer = nullptr;
	}
	if (m_archiveScrollBarHideTimer) {
		m_archiveScrollBarHideTimer->stop();
		delete m_archiveScrollBarHideTimer;
		m_archiveScrollBarHideTimer = nullptr;
	}

	if (m_taskTree) {
		m_taskTree->disconnect(this);
		if (m_taskTree->verticalScrollBar())
			m_taskTree->verticalScrollBar()->disconnect(this);
	}
	if (m_archiveTree) {
		m_archiveTree->disconnect(this);
		if (m_archiveTree->verticalScrollBar())
			m_archiveTree->verticalScrollBar()->disconnect(this);
	}

	m_taskItemCache.clear();
}

void TaskListPanel::requestCancelBackgroundDelete()
{
	m_cancelBgDeleteRequested.store(true);
	m_hardDeleteCancelling = true;  

	
	if (m_hardDeleteAnim && m_hardDeleteAnim->state() == QAbstractAnimation::Running) {
		m_hardDeleteAnim->stop();
	}
	m_hardDeleteAnim = nullptr;

	
	if (m_hardDeleteWorker) {
		static_cast<HardDeleteWorker*>(m_hardDeleteWorker)->cancel();
	}

	
	
	
	
	if (m_exitAfterRollback) {
		QTimer::singleShot(1000, this, [this]() {
			if (!m_exitAfterRollback) return; 
			
			if (m_hardDeleteCleanup) {
				m_hardDeleteCleanup();
			}
			m_exitAfterRollback = false;
			emit rollbackCompletedForExit();
			});
	}
}

void TaskListPanel::deferClearHardDeleteCleanup()
{
	QTimer::singleShot(0, this, [this]() { m_hardDeleteCleanup = nullptr; });
}

void TaskListPanel::hideHardDeleteDialog()
{
	if (m_hardDeleteDlg) {
		m_hardDeleteDlg->close();
		m_hardDeleteDlg = nullptr;
	}
}

void TaskListPanel::prepareShutdown()
{
	m_shuttingDown = true;
	
	
	m_shutdownFlag->store(true, std::memory_order_release);

	
	for (const auto& dialog : m_dbOpDialogs) {
		if (dialog) dialog->close();
	}
	m_dbOpDialogs.clear();

	if (m_dbRetryTimer) {
		m_dbRetryTimer->stop();
	}

	if (m_timeColumnRefreshTimer) {
		m_timeColumnRefreshTimer->stop();
	}

	if (m_progressRefreshTimer) {
		m_progressRefreshTimer->stop();
		m_pendingProgressTaskIds.clear();
	}

	
	if (m_cancelBgDeleteRequested.load()) {
		m_pendingArchiveTaskIds.clear();
		m_pendingSoftDeleteTaskIds.clear();
		m_pendingRetryCount.clear();
		
		
		m_retryInProgress.store(false);         
	}
	else {
		
		if (m_retryInProgress.load()) {
			QElapsedTimer waitTimer;
			waitTimer.start();
			while (m_retryInProgress.load() && waitTimer.elapsed() < 3000) {
				QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
				QThread::msleep(50);
			}
		}
		
		bool noBgOp = m_bgDeleteCount.load() == 0 && !m_retryInProgress.load();
		
		
		
		if (!m_pendingArchiveTaskIds.isEmpty() && m_taskRepository) {
			QString error;
			int count = m_taskRepository->moveTasksToArchive(m_pendingArchiveTaskIds, &error);
			if (count < m_pendingArchiveTaskIds.size()) {
				qWarning() << "TaskListPanel::prepareShutdown:" << (m_pendingArchiveTaskIds.size() - count)
					<< "pending archive task(s) not completed -" << error;
			}
			m_pendingArchiveTaskIds.clear();
		}

		
		if (!m_pendingSoftDeleteTaskIds.isEmpty() && m_taskRepository) {
			QString error;
			int count = m_taskRepository->softDeleteTasks(m_pendingSoftDeleteTaskIds, &error);
			if (count < m_pendingSoftDeleteTaskIds.size()) {
				qWarning() << "TaskListPanel::prepareShutdown:" << (m_pendingSoftDeleteTaskIds.size() - count)
					<< "pending soft delete task(s) not completed -" << error;
			}
			m_pendingSoftDeleteTaskIds.clear();
		}

		
		if (m_taskManager) {
			m_taskManager->retryPendingDbSaves();
		}
	}

	
	
	
	
	if (m_hardDeleteCleanup && m_exitAfterRollback) {
		QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents | QEventLoop::ExcludeSocketNotifiers);
	}
	if (m_hardDeleteCleanup) {
		if (m_hardDeleteWorker) {
			static_cast<HardDeleteWorker*>(m_hardDeleteWorker)->cancel();
		}
		if (m_hardDeleteThread) {
			m_hardDeleteThread->quit();
			if (!m_hardDeleteThread->wait(2000)) {
				qCritical() << "TaskListPanel::prepareShutdown: HardDelete thread did not finish in 2s, leaking to avoid crash";
				m_hardDeleteThread = nullptr;
				m_hardDeleteWorker = nullptr;
				m_hardDeleteCleanup = nullptr;
				m_exitAfterRollback = false;
				return;
			}
		}
		m_hardDeleteCleanup();
	}
	m_exitAfterRollback = false;

	updateBackgroundIndicator();
}

void TaskListPanel::setTaskRepository(TaskRepository* repository)
{
	m_taskRepository = repository;
}

void TaskListPanel::ensureFileRecordsLoaded(const std::shared_ptr<Task>& task)
{
	if (!task || !m_taskRepository) return;

	bool needsSubTaskTime = task->getSubTaskTimeInfo().isEmpty() &&
		(task->getStatus() == Task::Status::Completed || task->getStatus() == Task::Status::Failed);
	bool needsFileRecords = !task->hasHistoryFileRecords();

	if (!needsSubTaskTime && !needsFileRecords) return;

	QString taskId = task->getId();
	QPointer<TaskListPanel> self = this;
	TaskRepository* repo = m_taskRepository;

	(void)QtConcurrent::run([self, repo, taskId, task, needsSubTaskTime, needsFileRecords]() {
		ShardManager::ThreadDbScope dbScope;
		if (!self || self->m_shuttingDown.load()) return;
		QMap<QString, SubTaskTimeRecord> subTaskTimeRecords;
		qint64 copyDurationMs = 0;
		double avgSpeedMBps = 0.0;
		QList<FileRecord> fileRecords;

		if (needsSubTaskTime) {
			subTaskTimeRecords = repo->getSubTaskTimeRecords(taskId);
			if (!subTaskTimeRecords.isEmpty()) {
				TaskRecord rec = repo->getTaskById(taskId);
				if (rec.isValid()) {
					copyDurationMs = rec.copyDurationMs;
					avgSpeedMBps = rec.avgSpeedMBps;
				}
			}
		}

		if (needsFileRecords) {
			fileRecords = repo->getFileRecords(taskId);
		}

		QMetaObject::invokeMethod(self, [self, task, subTaskTimeRecords, copyDurationMs, avgSpeedMBps, fileRecords]() {
			if (!self) return;

			if (!subTaskTimeRecords.isEmpty()) {
				task->setHistorySubTaskTimeInfo(subTaskTimeRecords, copyDurationMs, avgSpeedMBps);
			}

			if (!fileRecords.isEmpty()) {
				QList<FileProgress> fileProgressList;
				fileProgressList.reserve(fileRecords.size());
				for (const FileRecord& fr : fileRecords) {
					fileProgressList.append(fr.toFileProgress());
				}
				task->setHistoryFileRecords(fileProgressList);
			}

			if (self->m_progressView) {
				self->m_progressView->refreshCurrentTab();
			}
			}, Qt::QueuedConnection);
		});
}

void TaskListPanel::showFileDetailsLazy(const QString& taskId, const QStringList& destPaths,
	ChecksumAlgorithm checksumAlgorithm, qint64 totalBytes,
	const QList<SubTaskTimeRecord>& externalSubTaskTimes)
{
	if (!m_progressView || !m_taskRepository) return;

	int numDests = destPaths.size();
	if (numDests == 0) {
		m_progressView->clear();
		return;
	}

	QMap<QString, SubTaskTimeRecord> subTaskTimeRecordMap;
	if (externalSubTaskTimes.isEmpty()) {
		QMap<QString, SubTaskTimeRecord> dbRecords = m_taskRepository->getSubTaskTimeRecords(taskId);
		subTaskTimeRecordMap = dbRecords;
	}

	QList<ProgressView::LazyTabInfo> placeholderInfos;
	for (int i = 0; i < numDests; ++i) {
		ProgressView::LazyTabInfo info;
		info.name = tr("Clone %1").arg(i + 1);
		info.checksumType = checksumAlgorithm;
		info.totalFileCount = 0;
		info.totalFileSize = 0;
		QString subTaskId = QString::number(i);
		if (!externalSubTaskTimes.isEmpty() && i < externalSubTaskTimes.size()) {
			info.startTime = externalSubTaskTimes[i].startTime;
			info.endTime = externalSubTaskTimes[i].endTime;
			info.actualDurationMs = externalSubTaskTimes[i].durationMs;
			info.avgSpeedMBps = externalSubTaskTimes[i].avgSpeedMBps;
		}
		else if (subTaskTimeRecordMap.contains(subTaskId)) {
			const SubTaskTimeRecord& rec = subTaskTimeRecordMap[subTaskId];
			info.startTime = rec.startTime;
			info.endTime = rec.endTime;
			info.actualDurationMs = rec.durationMs;
			info.avgSpeedMBps = rec.avgSpeedMBps;
		}
		placeholderInfos.append(info);
	}

	
	
	QPointer<TaskListPanel> self = this;
	QPointer<TaskRepository> safeRepo = m_taskRepository;
	QStringList capturedDests = destPaths;
	auto pageFetcher = [self, safeRepo, taskId, numDests, capturedDests](int tabIndex, int offset, int limit) -> QList<FileProgress> {
		QList<FileProgress> result;
		if (!self || !safeRepo) return result;
		if (tabIndex < 0 || tabIndex >= numDests) return result;

		
		bool singleFallback = (numDests == 1 && capturedDests.size() == 1 && capturedDests.first().isEmpty());
		if (singleFallback) {
			
			QList<FileRecord> records = safeRepo->getPrimaryFileRecordsPaginated(taskId, offset, limit);
			result.reserve(records.size());
			for (const FileRecord& fr : records) {
				result.append(fr.toFileProgress());
			}
		}
		else {
			QString subtaskId = QString::number(tabIndex);
			QList<FileRecord> records = safeRepo->getFileRecordsPaginatedBySubtask(taskId, subtaskId, offset, limit);
			result.reserve(records.size());
			for (const FileRecord& fr : records) {
				result.append(fr.toFileProgress());
			}
		}
		return result;
		};

	
	m_progressView->setSubTasksLazyDeferred(placeholderInfos, pageFetcher);
	const int lazyGeneration = m_progressView->getLazyGeneration();

	
	int pageSize = m_progressView->getFileListPageSize();

	
	
	QString dbFilePath = m_taskRepository ? m_taskRepository->getDatabasePathForTask(taskId) : QString();

	QList<SubTaskTimeRecord> subTaskTimes;
	if (!externalSubTaskTimes.isEmpty()) {
		subTaskTimes = externalSubTaskTimes;
	}
	else {
		subTaskTimes = subTaskTimeRecordMap.values();
		while (subTaskTimes.size() < numDests) {
			SubTaskTimeRecord emptyRec;
			emptyRec.subTaskId = QString::number(subTaskTimes.size());
			subTaskTimes.append(emptyRec);
		}
	}

	QString capturedTaskId = taskId;
	QStringList capturedDestPaths = destPaths;
	
	
	auto shutdownFlag = m_shutdownFlag;  
	(void)QtConcurrent::run([self, shutdownFlag, dbFilePath, capturedTaskId, capturedDestPaths, checksumAlgorithm, totalBytes, numDests, pageSize, subTaskTimes, lazyGeneration]() {
		ShardManager::ThreadDbScope dbScope;
		if (!self || shutdownFlag->load(std::memory_order_acquire)) return;
		QList<int> fileCounts;
		QList<int> successFileCounts;
		QList<int> failedFileCounts;
		QList<qint64> fileSizes;
		QList<qint64> failedFileSizes;
		QList<qint64> copiedFileSizes;
		QList<FileProgress> firstPageData;

		if (dbFilePath.isEmpty()) {
			fileCounts.fill(0, numDests);
			fileSizes.fill(0, numDests);
			failedFileSizes.fill(0, numDests);
			copiedFileSizes.fill(0, numDests);
		}
		else {
			QString lazyConnName;
			{
				QSqlDatabase threadDb = ShardManager::instance().createTemporaryConnection(dbFilePath, "lazyload");
				if (threadDb.isValid() && threadDb.isOpen()) {
					lazyConnName = threadDb.connectionName();
					QMap<QString, int> subtaskCounts;
					QMap<QString, int> subtaskSuccessCounts;
					QMap<QString, int> subtaskFailedCounts;
					QMap<QString, qint64> subtaskSizes;
					QMap<QString, qint64> subtaskFailedSizes;
					QMap<QString, qint64> subtaskCopiedSizes;
					int totalFileCount = 0;
					int totalSuccessCount = 0;
					int totalFailedCount = 0;
					qint64 totalFileSize = 0;
					qint64 totalFailedFileSize = 0;
					qint64 totalCopiedFileSize = 0;
					QSqlQuery countQuery(threadDb);
					countQuery.prepare("SELECT subtask_id, COUNT(*), SUM(file_size), "
				   "SUM(CASE WHEN status = 3 THEN 1 ELSE 0 END), "
				   "SUM(CASE WHEN status = 4 THEN 1 ELSE 0 END), "
					   
					   "SUM(CASE WHEN status = 4 THEN file_size ELSE 0 END), "
					   
					   "SUM(COALESCE(bytes_copied, 0)) "
				   "FROM file_records WHERE task_id = :task_id GROUP BY subtask_id");
					countQuery.bindValue(":task_id", capturedTaskId);
					if (countQuery.exec()) {
						while (countQuery.next()) {
							QString sid = countQuery.value(0).toString();
							int cnt = countQuery.value(1).toInt();
							qint64 sz = countQuery.value(2).toLongLong();
							subtaskCounts[sid] = cnt;
							subtaskSuccessCounts[sid] = countQuery.value(3).toInt();
							subtaskFailedCounts[sid] = countQuery.value(4).toInt();
							subtaskSizes[sid] = sz;
							subtaskFailedSizes[sid] = countQuery.value(5).toLongLong();
							subtaskCopiedSizes[sid] = countQuery.value(6).toLongLong();
							totalFileCount += cnt;
							totalSuccessCount += countQuery.value(3).toInt();
							totalFailedCount += countQuery.value(4).toInt();
							totalFileSize += sz;
							totalFailedFileSize += countQuery.value(5).toLongLong();
						totalCopiedFileSize += countQuery.value(6).toLongLong();
						}
					}

					if (numDests == 1 && capturedDestPaths.size() == 1 && capturedDestPaths.first().isEmpty()) {
						fileCounts.append(totalFileCount);
						successFileCounts.append(totalSuccessCount);
						failedFileCounts.append(totalFailedCount);
						fileSizes.append(totalFileSize);
						failedFileSizes.append(totalFailedFileSize);
						copiedFileSizes.append(totalCopiedFileSize);
					}
					else {
						for (int i = 0; i < numDests; ++i) {
							QString subtaskId = QString::number(i);
							fileCounts.append(subtaskCounts.value(subtaskId, 0));
							successFileCounts.append(subtaskSuccessCounts.value(subtaskId, 0));
							failedFileCounts.append(subtaskFailedCounts.value(subtaskId, 0));
							fileSizes.append(subtaskSizes.value(subtaskId, 0));
							failedFileSizes.append(subtaskFailedSizes.value(subtaskId, 0));
							copiedFileSizes.append(subtaskCopiedSizes.value(subtaskId, 0));
						}
					}

					
					if (numDests > 0) {
						QString subtaskCondition;
						if (numDests == 1 && capturedDestPaths.size() == 1 && capturedDestPaths.first().isEmpty()) {
							
							subtaskCondition = "(subtask_id IS NULL OR subtask_id = '' OR subtask_id = '0')";
						}
						else {
							subtaskCondition = "subtask_id = '0'";
						}
						QSqlQuery dataQuery(threadDb);
						dataQuery.prepare(QString(R"(
						SELECT id, task_id, subtask_id, file_path, file_name, file_extension, file_size,
						       bytes_copied, progress, status, error_message,
						       checksum, checksum_type, checksum_date,
						       destination_path, created_date
						FROM file_records
						WHERE task_id = :task_id AND %1
						ORDER BY file_name ASC
						LIMIT :limit
					)").arg(subtaskCondition));
						dataQuery.bindValue(":task_id", capturedTaskId);
						dataQuery.bindValue(":limit", pageSize);
						if (dataQuery.exec()) {
							while (dataQuery.next()) {
								FileRecord fr;
								fr.id = dataQuery.value(0).toLongLong();
								fr.taskId = dataQuery.value(1).toString();
								fr.subtaskId = dataQuery.value(2).toString();
								fr.filePath = dataQuery.value(3).toString();
								fr.fileName = dataQuery.value(4).toString();
								fr.fileExtension = dataQuery.value(5).toString();
								fr.fileSize = dataQuery.value(6).toLongLong();
								fr.bytesCopied = dataQuery.value(7).toLongLong();
								fr.progress = dataQuery.value(8).toDouble();
								fr.status = safeFileStatus(dataQuery.value(9).toInt());
								fr.errorMessage = dataQuery.value(10).toString();
								fr.checksum = dataQuery.value(11).toString();
								fr.checksumType = safeChecksumAlgorithm(dataQuery.value(12).toInt());
								QString checksumDateStr = dataQuery.value(13).toString();
								if (!checksumDateStr.isEmpty())
									fr.checksumDate = QDateTime::fromString(checksumDateStr, Qt::ISODate);
								fr.destinationPath = dataQuery.value(14).toString();
								QString createdDateStr = dataQuery.value(15).toString();
								if (!createdDateStr.isEmpty())
									fr.createdDate = QDateTime::fromString(createdDateStr, Qt::ISODate);
								firstPageData.append(fr.toFileProgress());
							}
						}
					}
				}
			} 
			if (!lazyConnName.isEmpty()) {
				ShardManager::instance().releaseTemporaryConnection(lazyConnName);
			}
		}

		QMetaObject::invokeMethod(self, [self, capturedTaskId, fileCounts, successFileCounts, failedFileCounts, fileSizes, failedFileSizes, copiedFileSizes, checksumAlgorithm, numDests, firstPageData, subTaskTimes, lazyGeneration]() {
			if (!self) return;
			if (self->m_shuttingDown) return;
			if (self->m_selectedTaskIds.isEmpty() || self->m_selectedTaskIds.last() != capturedTaskId) return;
			if (!self->m_progressView) return;

			QList<ProgressView::LazyTabInfo> realInfos;
			for (int i = 0; i < numDests; ++i) {
				ProgressView::LazyTabInfo info;
				info.name = TaskListPanel::tr("Clone %1").arg(i + 1);
				info.checksumType = checksumAlgorithm;
				info.totalFileCount = (i < fileCounts.size()) ? fileCounts[i] : 0;
				info.successFileCount = (i < successFileCounts.size()) ? successFileCounts[i] : 0;
				info.failedFileCount = (i < failedFileCounts.size()) ? failedFileCounts[i] : 0;
				info.totalFileSize = (i < fileSizes.size()) ? fileSizes[i] : 0;
				info.failedFileSize = (i < failedFileSizes.size()) ? failedFileSizes[i] : 0;
				info.copiedFileSize = (i < copiedFileSizes.size()) ? copiedFileSizes[i] : 0;
				if (i < subTaskTimes.size()) {
					info.startTime = subTaskTimes[i].startTime;
					info.endTime = subTaskTimes[i].endTime;
					info.actualDurationMs = subTaskTimes[i].durationMs;
					info.avgSpeedMBps = subTaskTimes[i].avgSpeedMBps;
				}
				realInfos.append(info);
			}
			self->m_progressView->updateLazyTabCountsWithData(realInfos, firstPageData, checksumAlgorithm, lazyGeneration);
			}, Qt::QueuedConnection);
		});
}

void TaskListPanel::showPendingTaskFiles(const std::shared_ptr<Task>& task)
{
	if (!task || !m_progressView) return;

	
	m_progressView->setInteractive(false);

	QString taskId = task->getId();
	TaskConfig config = task->getConfig();

	int numDests = config.destinationPaths.size();
	if (numDests == 0) {
		m_progressView->clear();
		return;
	}

	
	if (task->getStatus() == Task::Status::Scanning) {
		QList<ProgressView::LazyTabInfo> placeholderInfos;
		for (int i = 0; i < numDests; ++i) {
			ProgressView::LazyTabInfo info;
			info.name = tr("Clone %1").arg(i + 1);
			info.checksumType = config.checksumAlgorithm;
			info.totalFileCount = 0;
			info.totalFileSize = 0;
			placeholderInfos.append(info);
		}
		auto emptyFetcher = [](int, int, int) -> QList<FileProgress> { return {}; };
		m_progressView->setSubTasksLazyDeferred(placeholderInfos, emptyFetcher);
		return;
	}

	
	if (task->hasScannedFiles()) {
		QList<FileInfo> sourceFiles = task->getScannedFiles();
		qint64 totalBytes = task->getScannedTotalBytes();
		ChecksumAlgorithm checksumAlgo = config.checksumAlgorithm;

		QList<SubTaskProgress> subTasks;
		for (int destIdx = 0; destIdx < config.destinationPaths.size(); ++destIdx) {
			SubTaskProgress sub;
			sub.type = SubTaskType::Copy;
			sub.name = tr("Clone %1").arg(destIdx + 1);
			sub.destinationPath = config.destinationPaths[destIdx];
			sub.checksumType = checksumAlgo;
			sub.completedFileCount = sourceFiles.size();
			sub.completedTotalSize = totalBytes;

			QList<FileProgress> fileList;
			fileList.reserve(sourceFiles.size());
			for (const FileInfo& fi : sourceFiles) {
				FileProgress fp;
				fp.filePath = fi.filePath;
				fp.fileName = fi.fileName;
				fp.format = fi.extension;
				fp.size = fi.size;
				fp.status = FileStatus::Pending;
				fp.checksumType = checksumAlgo;
				fp.destIndex = destIdx;
				fp.destinationPath = config.destinationPaths[destIdx];
				fileList.append(fp);
			}
			sub.copyFiles = fileList;
			subTasks.append(sub);
		}
		m_progressView->setSubTasks(subTasks, config.parallelCopy);
		return;
	}

	
	if (!m_scanTriggered.contains(taskId)) {
		m_scanTriggered.insert(taskId);

		QList<ProgressView::LazyTabInfo> placeholderInfos;
		for (int i = 0; i < numDests; ++i) {
			ProgressView::LazyTabInfo info;
			info.name = tr("Clone %1").arg(i + 1);
			info.checksumType = config.checksumAlgorithm;
			info.totalFileCount = 0;
			info.totalFileSize = 0;
			placeholderInfos.append(info);
		}
		auto emptyFetcher = [](int, int, int) -> QList<FileProgress> { return {}; };
		m_progressView->setSubTasksLazyDeferred(placeholderInfos, emptyFetcher);

		connect(task.get(), &Task::scanProgress, this, [this, taskId](int filesFound, qint64 totalBytesFound) {
			onScanProgress(taskId, filesFound, totalBytesFound);
			}, Qt::QueuedConnection);
		connect(task.get(), &Task::scanCompleted, this, [this, taskId](int totalFiles, qint64 totalBytes) {
			onScanCompleted(taskId, totalFiles, totalBytes);
			}, Qt::QueuedConnection);

		task->startScanning();
	}
}

void TaskListPanel::setLogViewDialog(LogViewDialog* dialog)
{
	m_logViewDialog = dialog;
}

void TaskListPanel::setupUI()
{
	QVBoxLayout* mainLayout = new QVBoxLayout(this);
#ifdef Q_OS_MAC
	mainLayout->setContentsMargins(10, 20, 10, 5);
#else
	mainLayout->setContentsMargins(5, 20, 5, 5);
#endif
	mainLayout->setSpacing(20);

	QHBoxLayout* topBarLayout = new QHBoxLayout();
	topBarLayout->setSpacing(15);  
	topBarLayout->setContentsMargins(0, 0, 0, 0);

	m_startBtn = IconButton::createWithText(this, IconButton::createPlayIcon(18, QColor(0xff, 0xff, 0xff)), QString(QChar(0x2009)) + tr("Start"), tr("Start task"), 18);
	m_startBtn->setObjectName("startTaskBtn");
	m_startBtn->setStyleSheet("");  
	m_startBtn->setEnabled(false);
	connect(m_startBtn, &QPushButton::clicked, this, &TaskListPanel::onStartClicked);
	topBarLayout->addWidget(m_startBtn);

	topBarLayout->addSpacing(10);  

	m_removeBtn = IconButton::createWithText(this, IconButton::createRemoveIcon(18, QColor(220, 220, 220)), QString(QChar(0x2009)) + tr("Remove"), tr("Remove task"), 18);
	m_removeBtn->setObjectName("removeTaskBtn");
	m_removeBtn->setStyleSheet("");  
	m_removeBtn->setEnabled(false);
	connect(m_removeBtn, &QPushButton::clicked, this, &TaskListPanel::onRemoveClicked);
	topBarLayout->addWidget(m_removeBtn);

	topBarLayout->addStretch();

	m_summaryLabel = new QLabel(tr("No task selected"), this);
	m_summaryLabel->setStyleSheet("color: #e0e0e0; font-size: 9pt; font-weight: bold;");
	m_summaryLabel->setMaximumWidth(500);
	topBarLayout->addWidget(m_summaryLabel);

	
	topBarLayout->addSpacing(8);

	mainLayout->addLayout(topBarLayout);

	m_splitter = new QSplitter(Qt::Horizontal, this);
	m_splitter->setContentsMargins(0, 0, 0, 0);
	m_splitter->setHandleWidth(1);
	m_splitter->setChildrenCollapsible(false);

	m_splitter->setStyleSheet(
		"QSplitter::handle { background-color: #3c3c3c; }"
		"QSplitter::handle:hover { background-color: #3c3c3c; cursor: default; }"
	);

	QWidget* leftContainer = new QWidget(this);
	leftContainer->setStyleSheet("QWidget { background-color: #1e1e1e; }");
	QVBoxLayout* leftLayout = new QVBoxLayout(leftContainer);
	leftLayout->setContentsMargins(0, 0, 0, 0);
	leftLayout->setSpacing(0);

	m_tabWidget = new VisibleTabWidget(leftContainer);
	m_tabWidget->setDocumentMode(true);
	m_tabWidget->setStyleSheet(R"(
		QTabWidget { background-color: #1e1e1e; border: none; }
		QTabWidget::pane { 
			background-color: #1e1e1e; 
			border: none;
			margin: 0px;
			padding: 0px;
		}
		QTabWidget > QTabBar {
			background-color: #1e1e1e;
		}
		QTabBar {
			background-color: #1e1e1e;
			border: none;
			qproperty-drawBase: 0;
			qproperty-expanding: 0;
		}
		QTabBar::tab {
			background-color: #2d2d2d;
			color: #808080;
			padding: 8px 16px;
			border: none;
			border-top: 2px solid transparent;
			min-width: 80px;
		}
		QTabBar::tab:selected {
			background-color: #1e1e1e;
			color: #cccccc;
			border-top-color: #7c4dff;
		}
		QTabBar::tab:hover:!selected {
			background-color: #383838;
		}
	)");
	connect(m_tabWidget, &QTabWidget::currentChanged, this, &TaskListPanel::onTabChanged);

	m_taskListContainer = new QWidget();
	QVBoxLayout* taskListLayout = new QVBoxLayout(m_taskListContainer);
	taskListLayout->setContentsMargins(0, 0, 0, 0);
	taskListLayout->setSpacing(0);

	m_taskTree = new SelectableTreeWidget(m_taskListContainer);
	m_taskTree->setObjectName("taskListTree");
	m_taskTree->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

	m_taskTree->setSelectionMode(QAbstractItemView::SingleSelection);
	
	
	
	m_taskTree->setHeaderLabels({
		tr("No."),
		tr("Create Time"),
		tr("Task Name"),
		tr("Status"),
		tr("Progress"),  
		tr("Start Time"),
		tr("End Time"),
		tr("Duration")
		});
	for (int i = 0; i < m_taskTree->columnCount(); ++i)
		m_taskTree->headerItem()->setTextAlignment(i, Qt::AlignCenter);
	m_taskTree->setRootIsDecorated(true);
	m_taskTree->setAlternatingRowColors(false);
	m_taskTree->setTextElideMode(Qt::ElideRight);
	m_taskTree->setContentsMargins(0, 0, 0, 0);
	m_taskTree->setStyleSheet(R"(
		QTreeWidget {
			border: none;
			border-radius: 0;
			background-color: #1e1e1e;
		}
		/* 注: branch 区域由 SelectableTreeWidget::drawBranches 纯代码绘制，
		   QSS branch 规则不会被应用，无需配置 */
		QTreeWidget::item {
			padding: 12px 0px;
		}
		QTreeWidget::item:hover {
			background-color: transparent;
		}
		QTreeWidget::item:selected {
			background-color: transparent;
		}
		QTreeWidget::item:focus {
			background-color: transparent;
		}
		QAbstractScrollArea::corner { background-color: #1e1e1e; border: none; }
		QScrollBar:vertical {
			background-color: transparent;
			width: 6px;
			margin: 0px;
			border: none;
		}
		QScrollBar::handle:vertical {
			background-color: rgba(90, 90, 90, 180);
			min-height: 20px;
			border-radius: 3px;
			margin: 0px;
		}
		QScrollBar::handle:vertical:hover {
			background-color: #7c4dff;
		}
		QScrollBar::handle:vertical:pressed {
			background-color: #9e7bff;
		}
		QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
			height: 0px;
			background: none;
		}
		QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {
			background: none;
		}
		QScrollBar:horizontal {
			background-color: transparent;
			height: 6px;
			margin: 0px;
			border: none;
		}
		QScrollBar::handle:horizontal {
			background-color: rgba(90, 90, 90, 180);
			min-width: 20px;
			border-radius: 3px;
			margin: 0px;
		}
		QScrollBar::handle:horizontal:hover {
			background-color: #7c4dff;
		}
		QScrollBar::handle:horizontal:pressed {
			background-color: #9e7bff;
		}
		QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {
			width: 0px;
			background: none;
		}
		QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal {
			background: none;
		}
	)");

	
	m_taskTree->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
	m_taskTree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	m_scrollBarVisible = false;

	auto updateScrollBarStyle = [this](bool visible) {
		m_scrollBarVisible = visible;
		QString handleColor = visible ? "rgba(90, 90, 90, 180)" : "rgba(90, 90, 90, 0)";
		m_taskTree->verticalScrollBar()->setStyleSheet(
			QString("QScrollBar:vertical {"
				"background-color: transparent; width: 6px; margin: 0px; border: none; }"
				"QScrollBar::handle:vertical {"
				"background-color: %1; min-height: 20px; border-radius: 3px; margin: 0px; }"
				"QScrollBar::handle:vertical:hover { background-color: #7c4dff; }"
				"QScrollBar::handle:vertical:pressed { background-color: #9e7bff; }"
				"QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; background: none; }"
				"QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: none; }"
			).arg(handleColor));
		};

	updateScrollBarStyle(false);

	m_scrollBarHideTimer = new QTimer(this);
	m_scrollBarHideTimer->setSingleShot(true);
	m_scrollBarHideTimer->setInterval(1500);
	connect(m_scrollBarHideTimer, &QTimer::timeout, this, [updateScrollBarStyle]() {
		updateScrollBarStyle(false);
		});

	
	
	m_timeColumnRefreshTimer = new QTimer(this);
	m_timeColumnRefreshTimer->setInterval(TIME_COLUMN_REFRESH_INTERVAL_MS);
	connect(m_timeColumnRefreshTimer, &QTimer::timeout, this, &TaskListPanel::onTimeColumnRefreshTimer);

	
	m_progressRefreshTimer = new QTimer(this);
	m_progressRefreshTimer->setSingleShot(true);
	connect(m_progressRefreshTimer, &QTimer::timeout, this, &TaskListPanel::onProgressRefreshTimer);

	connect(m_taskTree->verticalScrollBar(), &QScrollBar::valueChanged, this, [this, updateScrollBarStyle]() {
		if (!m_scrollBarVisible) {
			updateScrollBarStyle(true);
		}
		m_scrollBarHideTimer->start();
		});

	m_itemDelegate = new TaskItemDelegate(this);
	m_taskTree->setItemDelegate(m_itemDelegate);

	m_taskTree->header()->setSectionResizeMode(QHeaderView::Interactive);
	m_taskTree->header()->setStretchLastSection(true);
	m_taskTree->header()->setMinimumSectionSize(30);
	m_taskTree->installEventFilter(this);
	m_taskTree->viewport()->installEventFilter(this);
	m_taskTree->viewport()->setMouseTracking(true);
	m_taskTree->setIndentation(14);

	
	m_taskTree->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(m_taskTree, &QTreeWidget::customContextMenuRequested, this, &TaskListPanel::showContextMenu);

	connect(m_taskTree, &QTreeWidget::itemPressed, this, &TaskListPanel::onItemClicked);
	connect(m_taskTree, &QTreeWidget::currentItemChanged, this, &TaskListPanel::onCurrentItemChanged);
	taskListLayout->addWidget(m_taskTree, 1);

	
	QWidget* treeBottomCover = new QWidget(m_taskListContainer);
	treeBottomCover->setFixedHeight(2);
	treeBottomCover->setStyleSheet("background-color: #1e1e1e; border: none;");
	taskListLayout->addWidget(treeBottomCover);

	m_paginationBar = new PaginationBar(m_taskListContainer);
	m_paginationBar->setObjectName("taskPagination");
	m_paginationBar->setStyleSheet("#taskPagination { background-color: #252526; border-top: 1px solid #3c3c3c; }");
	m_paginationBar->setGoToPageCallback([this](int page) { goToPage(page); });
	m_paginationBar->resetDisabled();
	taskListLayout->addWidget(m_paginationBar);

	m_tabWidget->addTab(m_taskListContainer, tr("Workspace"));

	m_workspaceDot = new IndicatorDot(this);
	m_archiveDot = new IndicatorDot(this);
	m_tabWidget->tabBar()->setTabButton(0, QTabBar::LeftSide, m_workspaceDot);

	m_archiveContainer = new QWidget();
	QVBoxLayout* archiveLayout = new QVBoxLayout(m_archiveContainer);
	archiveLayout->setContentsMargins(0, 0, 0, 0);
	archiveLayout->setSpacing(0);

	m_archiveTree = new QTreeWidget(m_archiveContainer);
	m_archiveTree->setObjectName("archiveTree");
	m_archiveTree->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	m_archiveTree->setSelectionMode(QAbstractItemView::ExtendedSelection);
	m_archiveTree->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(m_archiveTree, &QTreeWidget::customContextMenuRequested, this, &TaskListPanel::showArchiveContextMenu);
	m_archiveTree->setHeaderLabels({
		tr("No."),
		tr("Create Time"),
		tr("Task Name"),
		tr("Status"),
		tr("File Info"),
		tr("Start Time"),
		tr("End Time"),
		tr("Duration")
		});
	for (int i = 0; i < m_archiveTree->columnCount(); ++i)
		m_archiveTree->headerItem()->setTextAlignment(i, Qt::AlignCenter);
	m_archiveTree->setRootIsDecorated(true);
	m_archiveTree->setAlternatingRowColors(false);
	m_archiveTree->setTextElideMode(Qt::ElideRight);
	m_archiveTree->setContentsMargins(0, 0, 0, 0);
	m_archiveTree->setStyleSheet(R"(
		QTreeWidget { 
			border: none; 
			border-radius: 0; 
			background-color: #1e1e1e;
		}
		QTreeWidget::branch {
			background-color: #1e1e1e;
		}
		/* 注: 存档任务行不创建子项，branch 箭头永不显示，无需箭头样式 */
		QTreeWidget::item {
			padding: 12px 0px;
		}
		QTreeWidget::item:hover {
			background-color: transparent;
		}
		QTreeWidget::item:selected {
			background-color: transparent;
		}
		QTreeWidget::item:focus {
			background-color: transparent;
		}
		QAbstractScrollArea::corner { background-color: #1e1e1e; border: none; }
		QScrollBar:vertical {
			background-color: transparent;
			width: 6px;
			margin: 0px;
			border: none;
		}
		QScrollBar::handle:vertical {
			background-color: rgba(90, 90, 90, 0);
			min-height: 20px;
			border-radius: 3px;
			margin: 0px;
		}
		QScrollBar::handle:vertical:hover {
			background-color: #7c4dff;
		}
		QScrollBar::handle:vertical:pressed {
			background-color: #9e7bff;
		}
		QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
			height: 0px;
			background: none;
		}
		QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {
			background: none;
		}
		QScrollBar:horizontal {
			background-color: transparent;
			height: 6px;
			margin: 0px;
			border: none;
		}
		QScrollBar::handle:horizontal {
			background-color: rgba(90, 90, 90, 0);
			min-width: 20px;
			border-radius: 3px;
			margin: 0px;
		}
		QScrollBar::handle:horizontal:hover {
			background-color: #7c4dff;
		}
		QScrollBar::handle:horizontal:pressed {
			background-color: #9e7bff;
		}
		QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {
			width: 0px;
			background: none;
		}
		QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal {
			background: none;
		}
	)");
	m_archiveTree->setItemDelegate(m_itemDelegate);
	m_archiveTree->header()->setSectionResizeMode(QHeaderView::Interactive);
	m_archiveTree->header()->setStretchLastSection(true);
	m_archiveTree->header()->setMinimumSectionSize(30);
	m_archiveTree->setIndentation(14);
	m_archiveTree->viewport()->installEventFilter(this);
	m_archiveTree->viewport()->setMouseTracking(true);

	
	m_archiveTree->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
	m_archiveTree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	m_archiveScrollBarVisible = false;

	auto updateArchiveScrollBarStyle = [this](bool visible) {
		m_archiveScrollBarVisible = visible;
		QString handleColor = visible ? "rgba(90, 90, 90, 180)" : "rgba(90, 90, 90, 0)";
		m_archiveTree->verticalScrollBar()->setStyleSheet(
			QString("QScrollBar:vertical {"
				"background-color: transparent; width: 6px; margin: 0px; border: none; }"
				"QScrollBar::handle:vertical {"
				"background-color: %1; min-height: 20px; border-radius: 3px; margin: 0px; }"
				"QScrollBar::handle:vertical:hover { background-color: #7c4dff; }"
				"QScrollBar::handle:vertical:pressed { background-color: #9e7bff; }"
				"QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; background: none; }"
				"QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: none; }"
			).arg(handleColor));
		};

	updateArchiveScrollBarStyle(false);

	m_archiveScrollBarHideTimer = new QTimer(this);
	m_archiveScrollBarHideTimer->setSingleShot(true);
	m_archiveScrollBarHideTimer->setInterval(1500);
	connect(m_archiveScrollBarHideTimer, &QTimer::timeout, this, [updateArchiveScrollBarStyle]() {
		updateArchiveScrollBarStyle(false);
		});

	connect(m_archiveTree->verticalScrollBar(), &QScrollBar::valueChanged, this, [this, updateArchiveScrollBarStyle]() {
		if (!m_archiveScrollBarVisible) {
			updateArchiveScrollBarStyle(true);
		}
		m_archiveScrollBarHideTimer->start();
		});
	connect(m_archiveTree, &QTreeWidget::itemSelectionChanged, this, &TaskListPanel::onArchiveSelectionChanged);
	archiveLayout->addWidget(m_archiveTree, 1);

	m_archivePaginationBar = new PaginationBar(m_archiveContainer);
	m_archivePaginationBar->setObjectName("archivePagination");
	m_archivePaginationBar->setStyleSheet("#archivePagination { background-color: #252526; border-top: 1px solid #3c3c3c; }");
	m_archivePaginationBar->setGoToPageCallback([this](int page) { goToArchivePage(page); });
	m_archivePaginationBar->resetDisabled();
	m_archivePageInfoLabel = m_archivePaginationBar->infoLabel();
	archiveLayout->addWidget(m_archivePaginationBar);

	m_tabWidget->addTab(m_archiveContainer, tr("Archive"));
	m_tabWidget->tabBar()->setTabButton(1, QTabBar::LeftSide, m_archiveDot);

	leftLayout->addWidget(m_tabWidget, 4);  

	m_splitter->addWidget(leftContainer);

	m_progressView = new ProgressView(this);
	m_splitter->addWidget(m_progressView);

	connect(m_progressView, &ProgressView::summaryChanged, this, [this](const QString& text) {
		QString elided = m_summaryLabel->fontMetrics().elidedText(text, Qt::ElideRight, m_summaryLabel->maximumWidth() - 4);
		m_summaryLabel->setText(elided);
		m_summaryLabel->setToolTip(text);
		});

	m_splitter->setStretchFactor(0, 1);
	m_splitter->setStretchFactor(1, 1);

	m_splitter->installEventFilter(this);

	mainLayout->addWidget(m_splitter, 1);

	QTimer::singleShot(200, this, [this]() {
		updateTreeColumnWidths();
		});

	
	auto* taskDeleteShortcut = new QShortcut(QKeySequence(Qt::Key_Delete), m_taskTree);
	taskDeleteShortcut->setContext(Qt::WidgetShortcut);
	connect(taskDeleteShortcut, &QShortcut::activated, this, [this]() {
		if (!isArchiveTabSelected()) {
			onRemoveClicked();
		}
		});

	auto* archiveDeleteShortcut = new QShortcut(QKeySequence(Qt::Key_Delete), m_archiveTree);
	archiveDeleteShortcut->setContext(Qt::WidgetShortcut);
	connect(archiveDeleteShortcut, &QShortcut::activated, this, [this]() {
		if (isArchiveTabSelected()) {
			onArchivePermanentDelete();
		}
		});
}

void TaskListPanel::onTaskAdded(const QString& taskId)
{
	if (m_shuttingDown) return;
	auto task = m_taskManager->getTask(taskId);
	if (!task) return;

	if (m_batchLoading) {
		
		m_allTaskIds.append(taskId);
		return;
	}

	
	m_allTaskIds.prepend(taskId);

	if (isArchiveTabSelected()) {
		m_tabWidget->setCurrentIndex(0);
	}

	
	m_currentPage = 0;
	rebuildCurrentPage();

	
	m_selectedTaskIds.clear();
	m_selectedTaskIds.append(taskId);
	QTreeWidgetItem* parentItem = findTaskItem(taskId);
	if (parentItem) {
		clearItemSelectionBackground();
		setItemSelectionBackground(parentItem, true);
		m_taskTree->blockSignals(true);
		m_taskTree->setCurrentItem(parentItem);
		m_taskTree->blockSignals(false);
		m_taskTree->viewport()->update();
	}

	
	emit taskSelected(taskId);

	
	m_lastDisplayedTaskId = taskId;
	QTimer::singleShot(16, this, [this, taskId]() {
		auto newTask = m_taskManager->getTask(taskId);
		if (!newTask || !m_progressView) return;
		if (m_selectedTaskIds.isEmpty() || m_selectedTaskIds.last() != taskId) return;
		showPendingTaskFiles(newTask);
		});

	
	if (!m_scanTriggered.contains(taskId)) {
		m_scanTriggered.insert(taskId);
		connect(task.get(), &Task::scanProgress, this, [this, taskId](int filesFound, qint64 totalBytesFound) {
			onScanProgress(taskId, filesFound, totalBytesFound);
			}, Qt::QueuedConnection);
		connect(task.get(), &Task::scanCompleted, this, [this, taskId](int totalFiles, qint64 totalBytes) {
			onScanCompleted(taskId, totalFiles, totalBytes);
			}, Qt::QueuedConnection);
		task->startScanning();
	}

	updateButtonStates();
}

QTreeWidgetItem* TaskListPanel::createTaskTreeItem(const std::shared_ptr<Task>& task, int globalIndex)
{
	if (!task) return nullptr;

	QString taskId = task->getId();

	if (task->getSubTaskTimeInfo().isEmpty() && m_taskRepository &&
		(task->getStatus() == Task::Status::Completed || task->getStatus() == Task::Status::Failed)) {
		QMap<QString, SubTaskTimeRecord> subTaskTimeRecords = m_taskRepository->getSubTaskTimeRecords(taskId);
		if (!subTaskTimeRecords.isEmpty()) {
			qint64 copyDurationMs = 0;
			double avgSpeedMBps = 0.0;
			TaskRecord rec = m_taskRepository->getTaskById(taskId);
			if (rec.isValid()) {
				copyDurationMs = rec.copyDurationMs;
				avgSpeedMBps = rec.avgSpeedMBps;
			}
			task->setHistorySubTaskTimeInfo(subTaskTimeRecords, copyDurationMs, avgSpeedMBps);
		}
	}

	int taskNo = globalIndex + 1;

	QTreeWidgetItem* parentItem = new QTreeWidgetItem();
	parentItem->setData(0, Qt::UserRole, taskId);
	parentItem->setData(0, Qt::UserRole + 1, "parent");
	setItemColumnAlignments(parentItem);
	parentItem->setText(ColNo, QString::number(taskNo));

	QDateTime createTime = task->getCreateTime();
	if (createTime.isValid()) {
		parentItem->setText(ColCreateTime, createTime.toString("yyyy-MM-dd HH:mm:ss"));
	}
	else {
		parentItem->setText(ColCreateTime, "-");
	}

	QFont parentFont;
	parentFont.setPointSize(10);
	parentFont.setBold(true);
	for (int col = 0; col < COLUMN_COUNT; ++col) {
		parentItem->setFont(col, parentFont);
	}

	parentItem->setText(ColTaskName, task->getName());
	parentItem->setToolTip(ColTaskName, task->getName());
	parentItem->setText(ColStatus, Task::statusToString(task->getStatus()));
	parentItem->setText(ColStartTime, "-");
	parentItem->setText(ColEndTimeOrEstEnd, "-");
	parentItem->setText(ColDuration, "-");

	bool showFileInfo = (task->getStatus() == Task::Status::Completed);

	
	m_taskTree->addTopLevelItem(parentItem);
	m_taskItemCache.insert(taskId, parentItem);

	if (showFileInfo) {
		int totalFileCount = 0;
		qint64 totalSize = 0;
		QList<SubTaskProgress> subTasks = task->getSubTasks();
		for (const SubTaskProgress& st : subTasks) {
			totalFileCount += st.completedFileCount;
			totalSize += st.completedTotalSize;
		}
		setFileInfoData(parentItem, ColProgressOrFileInfo, totalFileCount, totalSize, task->hasFileDetails());
	}
	else {
		QProgressBar* parentProgressBar = new QProgressBar();
		parentProgressBar->setRange(0, 1000);
		parentProgressBar->setTextVisible(true);

		
		
		
		parentProgressBar->setValue(qBound(0, static_cast<int>(task->getProgress() * 10), 1000));
		if (task->getStatus() == Task::Status::Failed) {
			parentProgressBar->setStyleSheet("QProgressBar::chunk { background-color: #f14c4c; border-radius: 2px; }");
		}
		else {
			parentProgressBar->setStyleSheet("QProgressBar::chunk { background-color: #e8a855; border-radius: 2px; }");
		}
		m_taskTree->setItemWidget(parentItem, ColProgressOrFileInfo, parentProgressBar);
	}

	updateTaskItemStyle(parentItem, task);
	updateTaskTimeColumns(parentItem, task);

	const TaskConfig& config = task->getConfig();
	int subTaskNo = 1;

	if (config.enableCopyPhase) {
		QList<SubTaskProgress> subTasks = task->getSubTasks();

		QFont subTaskFont;
		subTaskFont.setPointSize(9);
		subTaskFont.setBold(false);

		for (int i = 0; i < config.destinationPaths.size(); ++i) {
			QTreeWidgetItem* copyItem = new QTreeWidgetItem(parentItem);
			copyItem->setData(0, Qt::UserRole, taskId);
			copyItem->setData(0, Qt::UserRole + 1, QString::number(i));
			setItemColumnAlignments(copyItem);

			for (int col = 0; col < COLUMN_COUNT; ++col) {
				copyItem->setFont(col, subTaskFont);
				
				copyItem->setForeground(col, QBrush(QColor("#e0e0e0")));
			}

			QString destPath = config.destinationPaths[i];
			QString diskDisplayName = DiskUtils::getDiskDisplayName(destPath);
			QString pathWithoutDrive = getPathWithoutDrive(destPath);

			copyItem->setText(ColNo, QString("%1.%2").arg(taskNo).arg(subTaskNo++));
			copyItem->setText(ColCreateTime, diskDisplayName);
			copyItem->setText(ColTaskName, pathWithoutDrive);
			copyItem->setToolTip(ColTaskName, QDir::toNativeSeparators(destPath));
			copyItem->setText(ColStartTime, "-");
			copyItem->setText(ColEndTimeOrEstEnd, "-");
			copyItem->setText(ColDuration, "-");

			{
				QString subStatus = tr("Pending");
				int subProgress = 0;
				QString progressStyle;
				int subFileCount = 0;
				qint64 subTotalSize = 0;

				if (i < subTasks.size() && subTasks[i].type == SubTaskType::Copy) {
					const SubTaskProgress& st = subTasks[i];
					bool allCompleted = true;
					bool anyFailed = false;
					bool anyStarted = false;
					qint64 totalBytes = 0;
					qint64 copiedBytes = 0;
					qint64 verifiedBytes = 0;

					subFileCount = st.completedFileCount;
					subTotalSize = st.completedTotalSize;

					for (const FileProgress& fp : st.copyFiles) {
						totalBytes += fp.size;
						copiedBytes += fp.bytesCopied;
						verifiedBytes += fp.verifiedBytes;
						if (fp.status != FileStatus::Completed && fp.status != FileStatus::Skipped) {
							allCompleted = false;
						}
						if (fp.status == FileStatus::Failed) {
							anyFailed = true;
						}
						if (fp.status != FileStatus::Pending) {
							anyStarted = true;
						}
					}

					
					const bool verifyIncluded = config.checksumAlgorithm != ChecksumAlgorithm::FileSize;
					const qint64 workDone = copiedBytes + (verifyIncluded ? verifiedBytes : 0);
					const qint64 workTotal = totalBytes * (verifyIncluded ? 2 : 1);
					const int byteProgress = workTotal > 0 ? static_cast<int>(workDone * 1000.0 / workTotal) : 0;

					
					
					
					const Task::Status parentStatus = task->getStatus();
					
					
					const bool subStarted = anyStarted || st.timeInfo.hasStarted();

					if (parentStatus == Task::Status::Failed) {
						
						
						
						
						if (anyFailed) {
							subStatus = tr("Failed");
						}
						else if (anyStarted || (st.copyFiles.isEmpty() && st.timeInfo.hasEnded())) {
							subStatus = tr("Completed");
						}
					}
					else if (parentStatus == Task::Status::Completed) {
						
						subStatus = tr("Completed");
					}
					else if (anyFailed) {
						subStatus = tr("Failed");
						subProgress = byteProgress;
						progressStyle = "QProgressBar::chunk { background-color: #f14c4c; border-radius: 2px; }";
					}
					else if (allCompleted && !st.copyFiles.isEmpty()) {
						subStatus = tr("Completed");
						subProgress = 1000;
						progressStyle = "QProgressBar::chunk { background-color: #7c4dff; border-radius: 2px; }";
					}
					else if (subStarted) {
						
						
						subProgress = byteProgress;
						if (parentStatus == Task::Status::Paused) {
							subStatus = tr("Paused");
							progressStyle = "QProgressBar::chunk { background-color: #e8a855; border-radius: 2px; }";
						}
						else if (parentStatus == Task::Status::Running || parentStatus == Task::Status::Scanning) {
							subStatus = tr("Copying");
							progressStyle = "QProgressBar::chunk { background-color: #7c4dff; border-radius: 2px; }";
						}
					}
					else if (parentStatus == Task::Status::Running || parentStatus == Task::Status::Scanning) {
						
						
						subStatus = tr("Waiting");
					}

					updateSubTaskTimeColumns(copyItem, st);
				}

				copyItem->setText(ColStatus, subStatus);

				
				
				if (showFileInfo || task->getStatus() == Task::Status::Failed) {
					setFileInfoData(copyItem, ColProgressOrFileInfo, subFileCount, subTotalSize, task->hasFileDetails());
				}
				else {
					QProgressBar* copyProgressBar = new QProgressBar();
					copyProgressBar->setRange(0, 1000);
					copyProgressBar->setValue(subProgress);
					copyProgressBar->setTextVisible(true);
					if (!progressStyle.isEmpty()) {
						copyProgressBar->setStyleSheet(progressStyle);
					}
					m_taskTree->setItemWidget(copyItem, ColProgressOrFileInfo, copyProgressBar);
				}
			}
		}
	}

	parentItem->setExpanded(false);
	return parentItem;
}

void TaskListPanel::rebuildCurrentPage()
{
	
	int savedScrollPos = m_taskTree->verticalScrollBar()->value();

	m_taskTree->setUpdatesEnabled(false);

	
	QSet<QString> expandedTaskIds;
	for (int i = 0; i < m_taskTree->topLevelItemCount(); ++i) {
		QTreeWidgetItem* it = m_taskTree->topLevelItem(i);
		if (it && it->isExpanded()) {
			expandedTaskIds.insert(it->data(0, Qt::UserRole).toString());
		}
	}

	
	m_taskTree->blockSignals(true);
	m_taskTree->setCurrentItem(nullptr);
	m_taskTree->clear();
	m_taskTree->blockSignals(false);
	m_taskItemCache.clear();
	m_previousSelectedItem = nullptr;

	m_lastDisplayedTaskId.clear();

	int totalTasks = m_allTaskIds.size();
	m_totalTaskCount = totalTasks;
	if (m_tasksPerPage <= 0) m_tasksPerPage = 1;
	m_totalPages = (totalTasks + m_tasksPerPage - 1) / m_tasksPerPage;
	if (m_totalPages < 1) m_totalPages = 1;

	if (m_currentPage >= m_totalPages) {
		m_currentPage = m_totalPages - 1;
	}
	if (m_currentPage < 0) {
		m_currentPage = 0;
	}

	int startIndex = m_currentPage * m_tasksPerPage;
	int endIndex = qMin(startIndex + m_tasksPerPage, totalTasks);

	
	
	int pageTaskCount = endIndex - startIndex;
	if (pageTaskCount > 20) {
		qWarning() << "TaskListPanel: Page render with" << pageTaskCount
			<< "tasks, each performing 2 sync DB queries - potential UI freeze";
	}

	
	for (int i = startIndex; i < endIndex; ++i) {
		const QString& taskId = m_allTaskIds[i];
		auto task = m_taskManager->getTask(taskId);
		if (task) {
			createTaskTreeItem(task, i);
		}
	}

	
	if (!expandedTaskIds.isEmpty()) {
		for (int i = 0; i < m_taskTree->topLevelItemCount(); ++i) {
			QTreeWidgetItem* it = m_taskTree->topLevelItem(i);
			if (it && expandedTaskIds.contains(it->data(0, Qt::UserRole).toString())) {
				it->setExpanded(true);
			}
		}
	}

	
	
	
	bool isWorkspaceTab = !isArchiveTabSelected();
	if (isWorkspaceTab) {
		
		m_savedTaskQueueTaskIds = m_selectedTaskIds;
	}

	if (!m_savedTaskQueueTaskIds.isEmpty()) {
		m_taskTree->blockSignals(true);
		bool restored = false;
		for (const QString& taskId : m_savedTaskQueueTaskIds) {
			QTreeWidgetItem* item = findTaskItem(taskId);
			if (item) {
				setItemSelectionBackground(item, true);
				if (!restored) {
					m_taskTree->setCurrentItem(item);
					restored = true;
				}
			}
		}
		m_taskTree->blockSignals(false);
		m_taskTree->viewport()->update();

		
		if (restored) {
			QTreeWidgetItem* firstSelected = findTaskItem(m_savedTaskQueueTaskIds.first());
			if (firstSelected) {
				m_taskTree->scrollToItem(firstSelected, QTreeWidget::EnsureVisible);
			}
		}

		
		if (isWorkspaceTab) {
			m_selectedTaskIds = m_savedTaskQueueTaskIds;
		}
	}
	else {
		
		m_taskTree->verticalScrollBar()->setValue(savedScrollPos);
	}

	m_taskTree->setUpdatesEnabled(true);

	
	updatePaginationWidget();
}

void TaskListPanel::sortTaskIdsByCreateTime()
{
	
	QHash<QString, QDateTime> createTimeMap;
	createTimeMap.reserve(m_allTaskIds.size());
	for (const QString& id : m_allTaskIds) {
		auto task = m_taskManager->getTask(id);
		if (task) {
			createTimeMap.insert(id, task->getCreateTime());
		}
	}

	std::sort(m_allTaskIds.begin(), m_allTaskIds.end(),
		[&createTimeMap](const QString& a, const QString& b) {
			QDateTime timeA = createTimeMap.value(a);
			QDateTime timeB = createTimeMap.value(b);
			
			
			if (timeA.isValid() && timeB.isValid() && timeA != timeB) return timeA > timeB;
			if (timeA.isValid() != timeB.isValid()) return timeA.isValid();
			return a < b;
		});
}

void TaskListPanel::onTaskRemoved(const QString& taskId)
{
	m_selectedTaskIds.removeAll(taskId);
	m_savedTaskQueueTaskIds.removeAll(taskId);
	m_savedArchiveTaskIds.removeAll(taskId);
	m_scanTriggered.remove(taskId);

	
	
	
	m_executionQueue.removeAll(taskId);
	if (m_executionQueue.isEmpty()) {
		m_batchExecutionActive = false;
	}

	QTreeWidgetItem* item = findTaskItem(taskId);
	if (item) {
		if (m_previousSelectedItem == item) {
			m_previousSelectedItem = nullptr;
		}
		else if (m_previousSelectedItem && m_previousSelectedItem->parent() == item) {
			m_previousSelectedItem = nullptr;
		}
		
		
		QTreeWidgetItem* currentItem = m_taskTree->currentItem();
		
		if (currentItem && dbgItemInTree(currentItem)) {
			if (currentItem == item || (currentItem->parent() == item)) {
				m_taskTree->setCurrentItem(nullptr);
			}
		}
		m_taskItemCache.remove(taskId);
		delete item;
	}

	m_allTaskIds.removeAll(taskId);

	if (!m_batchLoading) {
		rebuildCurrentPage();
		updateButtonStates();
	}

	if (m_allTaskIds.isEmpty()) {
		emit taskSelected(QString());
	}
}

void TaskListPanel::onTaskStarted(const QString& taskId)
{
	updateTaskItem(taskId);

	
	m_scanTriggered.remove(taskId);

	
	
	QTreeWidgetItem* parentItem = findTaskItem(taskId);
	if (parentItem) {
		auto task = m_taskManager->getTask(taskId);
		if (task) {
			Task::Status status = task->getStatus();
			
			if (status == Task::Status::Running || status == Task::Status::Failed ||
				status == Task::Status::Pending) {
				
				bool needRebuild = false;
				for (int i = 0; i < parentItem->childCount(); ++i) {
					QTreeWidgetItem* childItem = parentItem->child(i);
					QProgressBar* pb = qobject_cast<QProgressBar*>(m_taskTree->itemWidget(childItem, ColProgressOrFileInfo));
					if (!pb) {
						needRebuild = true;
						break;
					}
				}

				
				if (!needRebuild && status == Task::Status::Failed) {
					needRebuild = true;
				}

				if (needRebuild) {
					
					m_previousSelectedItem = nullptr;
					
					while (parentItem->childCount() > 0) {
						delete parentItem->takeChild(0);
					}

					
					const TaskConfig& config = task->getConfig();
					QFont subTaskFont;
					subTaskFont.setPointSize(9);
					subTaskFont.setBold(false);
					int taskNo = parentItem->text(ColNo).toInt();

					for (int i = 0; i < config.destinationPaths.size(); ++i) {
						QTreeWidgetItem* copyItem = new QTreeWidgetItem(parentItem);
						setItemColumnAlignments(copyItem);

						QString destPath = config.destinationPaths[i];
						QString diskDisplayName = DiskUtils::getDiskDisplayName(destPath);
						QString pathWithoutDrive = getPathWithoutDrive(destPath);

						for (int col = 0; col < COLUMN_COUNT; ++col) {
							copyItem->setFont(col, subTaskFont);
						}

						copyItem->setText(ColNo, QString("%1.%2").arg(taskNo).arg(i + 1));
						copyItem->setText(ColCreateTime, diskDisplayName);
						copyItem->setText(ColTaskName, pathWithoutDrive);
						copyItem->setToolTip(ColTaskName, QDir::toNativeSeparators(destPath));
						copyItem->setData(0, Qt::UserRole, taskId);
						copyItem->setData(0, Qt::UserRole + 1, QString::number(i));

						
						if (i == 0) {
							copyItem->setText(ColStatus, tr("Copying"));
						}
						else {
							copyItem->setText(ColStatus, tr("Waiting"));
						}

						copyItem->setText(ColStartTime, "-");
						copyItem->setText(ColEndTimeOrEstEnd, "-");
						copyItem->setText(ColDuration, "-");

						QProgressBar* copyProgressBar = new QProgressBar();
						copyProgressBar->setRange(0, 1000);
						copyProgressBar->setValue(0);
						copyProgressBar->setTextVisible(true);
						m_taskTree->setItemWidget(copyItem, ColProgressOrFileInfo, copyProgressBar);

						
						for (int col = 0; col < COLUMN_COUNT; ++col) {
							copyItem->setForeground(col, QBrush(QColor("#e0e0e0")));
						}
					}
				}

				
				QProgressBar* parentProgressBar = qobject_cast<QProgressBar*>(m_taskTree->itemWidget(parentItem, ColProgressOrFileInfo));
				if (!parentProgressBar) {
					
					parentItem->setText(ColProgressOrFileInfo, "");
					parentItem->setData(ColProgressOrFileInfo, FileCountRole, QVariant());
					parentItem->setData(ColProgressOrFileInfo, FileSizeValueRole, QVariant());
					parentItem->setData(ColProgressOrFileInfo, FileSizeUnitRole, QVariant());
					parentProgressBar = new QProgressBar();
					parentProgressBar->setRange(0, 1000);
					parentProgressBar->setTextVisible(true);
					m_taskTree->setItemWidget(parentItem, ColProgressOrFileInfo, parentProgressBar);
				}
				parentProgressBar->setValue(0);
				parentProgressBar->setStyleSheet("QProgressBar::chunk { background-color: #e8a855; border-radius: 2px; }");
				updateTaskTimeColumns(parentItem, task);
			}
		}
	}
}

void TaskListPanel::onTaskCompleted(const QString& taskId, bool success)
{
	if (m_shuttingDown) return;
	auto task = m_taskManager->getTask(taskId);

	if (!success && task) {
		QString taskName = task->getConfig().taskName;
		QString errorMsg = task->getResult().errorMessage;
		if (!errorMsg.isEmpty()) {
			addLogEntry(tr("Task '%1' failed: %2").arg(taskName).arg(errorMsg), LogType::Error);
		}
		else {
			addLogEntry(tr("Task '%1' failed.").arg(taskName), LogType::Error);
		}
	}

	updateTaskItem(taskId);

	QTreeWidgetItem* parentItem = findTaskItem(taskId);
	if (parentItem && task) {
		updateTaskTimeColumns(parentItem, task);

		QList<SubTaskProgress> subTasks = task->getSubTasks();
		for (int i = 0; i < parentItem->childCount(); ++i) {
			QTreeWidgetItem* childItem = parentItem->child(i);
			QString subTaskType = childItem->data(0, Qt::UserRole + 1).toString();

			if (subTaskType != "parent") {
				int destIndex = subTaskType.toInt();
				if (destIndex < subTasks.size() && subTasks[destIndex].type == SubTaskType::Copy) {
					const SubTaskProgress& st = subTasks[destIndex];
					updateSubTaskTimeColumns(childItem, st);

					m_taskTree->removeItemWidget(childItem, ColProgressOrFileInfo);
					setFileInfoData(childItem, ColProgressOrFileInfo, st.completedFileCount, st.completedTotalSize, task->hasFileDetails());

					if (!success) {
						bool hasFailed = false;
						bool hasStarted = false;
						for (const FileProgress& fp : st.copyFiles) {
							if (fp.status == FileStatus::Failed) {
								hasFailed = true;
							}
							if (fp.status != FileStatus::Pending) {
								hasStarted = true;
							}
						}
						if (hasFailed) {
							childItem->setText(ColStatus, tr("Failed"));
						}
						else if (!hasStarted) {
							childItem->setText(ColStatus, tr("Pending"));
						}
						else {
							childItem->setText(ColStatus, tr("Completed"));
						}
					}
					else {
						childItem->setText(ColStatus, tr("Completed"));
					}
				}
			}
		}
	}


	
	
	
	
	if (!success && m_executionQueue.removeAll(taskId) > 0) {
		auto curTask = m_taskManager->getCurrentTask();
		const bool currentRunning = curTask &&
			(curTask->getStatus() == Task::Status::Running ||
			 curTask->getStatus() == Task::Status::Scanning);
		if (!currentRunning && m_batchExecutionActive) {
			QTimer::singleShot(100, this, &TaskListPanel::processNextQueuedTask);
		}
	}

	if (m_batchExecutionActive && taskId == m_batchCurrentTaskId) {
		if (success) {
			m_batchCompletedCount++;
			QTimer::singleShot(100, this, &TaskListPanel::processNextQueuedTask);
		}
		else {
			
			
			
			m_executionQueue.clear();
			m_batchExecutionActive = false;
			m_batchCurrentTaskId.clear();
			m_taskSnapshots.clear();
			m_batchCompletedCount = 0;
			restoreQueuedTasksStatus();
			updateButtonStates();
		}
	}

	
	if (m_progressView) {
		QTreeWidgetItem* currentItem = m_taskTree->currentItem();
		if (currentItem) {
			QString currentTaskId = currentItem->data(0, Qt::UserRole).toString();
			if (currentTaskId == taskId && m_selectedTaskIds.contains(taskId)) {
				auto task = m_taskManager->getTask(taskId);
				if (task) {
					m_progressView->setSubTasks(task->getSubTasks(), task->getConfig().parallelCopy);
					TaskResult result = task->getResult();
					qint64 totalBytes = result.totalBytes > 0 ? result.totalBytes : result.copiedBytes;
					qint64 workDurationMs = task->getTimeInfo().actualDurationMs;
					m_progressView->setCompletionSummary(
						result.totalFiles, result.successFiles, result.failedFiles,
						result.copiedBytes, totalBytes,
						result.startTime, result.endTime, -1, workDurationMs, result.avgSpeedMBps);
				}
			}
		}
	}
}

void TaskListPanel::onTaskProgressUpdated(const QString& taskId, double progress)
{
	QTreeWidgetItem* parentItem = findTaskItem(taskId);
	if (!parentItem) return;

	QProgressBar* parentProgressBar = qobject_cast<QProgressBar*>(m_taskTree->itemWidget(parentItem, ColProgressOrFileInfo));
	if (parentProgressBar) {
		parentProgressBar->setValue(qBound(0, static_cast<int>(progress * 10), 1000));
	}

	
	
	if (!m_progressRefreshTimer) return;
	m_pendingProgressTaskIds.insert(taskId);
	if (m_progressRefreshTimer->isActive()) return;

	int delay = 0;
	if (m_childRefreshTimer.isValid()) {
		delay = qMax(0, static_cast<int>(CHILD_REFRESH_INTERVAL_MS - m_childRefreshTimer.elapsed()));
	}
	m_progressRefreshTimer->start(delay);
}

void TaskListPanel::onProgressRefreshTimer()
{
	if (m_shuttingDown || m_pendingProgressTaskIds.isEmpty()) return;

	
	m_childRefreshTimer.start();
	const QStringList taskIds(m_pendingProgressTaskIds.cbegin(), m_pendingProgressTaskIds.cend());
	m_pendingProgressTaskIds.clear();
	for (const QString& taskId : taskIds) {
		updateTaskProgressDetails(taskId);
	}
}

void TaskListPanel::updateTaskProgressDetails(const QString& taskId)
{
	QTreeWidgetItem* parentItem = findTaskItem(taskId);
	if (!parentItem) return;

	bool shouldUpdateDetails = (m_lastDetailUpdateTimer.elapsed() >= DETAIL_UPDATE_INTERVAL_MS);
	bool shouldUpdateTimeColumns = (m_lastTimeColumnUpdateTimer.elapsed() >= TIME_COLUMN_UPDATE_INTERVAL_MS);

	auto task = m_taskManager->getTask(taskId);
	if (!task) return;

	
	
	const Task::Status status = task->getStatus();
	const bool isActive = (status == Task::Status::Running || status == Task::Status::Paused);

	QList<SubTaskProgress> subTasks;
	if (isActive) {
		subTasks = task->getSubTasks();

			for (int i = 0; i < parentItem->childCount(); ++i) {
				QTreeWidgetItem* childItem = parentItem->child(i);
				QString subTaskType = childItem->data(0, Qt::UserRole + 1).toString();
	
				QProgressBar* childProgressBar = qobject_cast<QProgressBar*>(m_taskTree->itemWidget(childItem, ColProgressOrFileInfo));
				if (!childProgressBar) continue;
	
				if (subTaskType != "parent") {
					int destIndex = subTaskType.toInt();
					if (destIndex < subTasks.size() && subTasks[destIndex].type == SubTaskType::Copy) {
						const SubTaskProgress& st = subTasks[destIndex];
	
						
						
						const bool verifyIncluded = task->getConfig().checksumAlgorithm != ChecksumAlgorithm::FileSize;
						qint64 totalBytes = 0;
						qint64 copiedBytes = 0;
						qint64 verifiedBytes = 0;
						bool allCompleted = true;
						bool anyFailed = false;
						for (const FileProgress& fp : st.copyFiles) {
							totalBytes += fp.size;
							copiedBytes += fp.bytesCopied;
							verifiedBytes += fp.verifiedBytes;
							if (fp.status != FileStatus::Completed && fp.status != FileStatus::Skipped) {
								allCompleted = false;
							}
							if (fp.status == FileStatus::Failed) {
								anyFailed = true;
							}
						}
	
						const qint64 workDone = copiedBytes + (verifyIncluded ? verifiedBytes : 0);
						const qint64 workTotal = totalBytes * (verifyIncluded ? 2 : 1);
						int copyProgress = workTotal > 0 ? static_cast<int>(workDone * 1000.0 / workTotal) : 0;
						childProgressBar->setValue(copyProgress);
	
						
						bool isParentPaused = task && task->getStatus() == Task::Status::Paused;
	
						if (isParentPaused) {
							childItem->setText(ColStatus, tr("Paused"));
							childProgressBar->setStyleSheet("QProgressBar::chunk { background-color: #e8a855; border-radius: 2px; }");
						}
						else if (anyFailed) {
							childItem->setText(ColStatus, tr("Failed"));
							childProgressBar->setStyleSheet("QProgressBar::chunk { background-color: #f14c4c; border-radius: 2px; }");
						}
						else if (allCompleted) {
							childItem->setText(ColStatus, tr("Completed"));
							childProgressBar->setStyleSheet("QProgressBar::chunk { background-color: #7c4dff; border-radius: 2px; }");
						}
						else if (copiedBytes > 0) {
							childItem->setText(ColStatus, tr("Copying"));
							childProgressBar->setStyleSheet("QProgressBar::chunk { background-color: #7c4dff; border-radius: 2px; }");
						}
	
						
						if (shouldUpdateTimeColumns) {
							updateSubTaskTimeColumns(childItem, st);
						}
					}
				}
			}
	}

	
	if (shouldUpdateTimeColumns) {
		updateTaskTimeColumns(parentItem, task);
		m_lastTimeColumnUpdateTimer.restart();
	}

	if (isActive && shouldUpdateDetails) {
		QTreeWidgetItem* currentItem = m_taskTree->currentItem();
		if (currentItem) {
			QString currentTaskId = currentItem->data(0, Qt::UserRole).toString();
			if (currentTaskId == taskId && m_progressView && m_selectedTaskIds.contains(taskId)) {
				m_progressView->setSubTasks(subTasks, task->getConfig().parallelCopy);
				m_lastDetailUpdateTimer.restart();

				int activeSubTaskIndex = -1;
				for (int i = 0; i < subTasks.size(); ++i) {
					const SubTaskProgress& st = subTasks[i];
					if (st.type == SubTaskType::Copy) {

						bool hasActiveFile = false;
						bool allCompleted = true;
						for (const FileProgress& fp : st.copyFiles) {
							if (fp.status == FileStatus::Copying || fp.status == FileStatus::Verifying) {
								hasActiveFile = true;
								break;
							}
							if (fp.status != FileStatus::Completed && fp.status != FileStatus::Skipped) {
								allCompleted = false;
							}
						}
						if (hasActiveFile) {
							activeSubTaskIndex = i;
							break;
						}

						if (!allCompleted && !st.copyFiles.isEmpty()) {
							activeSubTaskIndex = i;
							break;
						}
					}
				}

				if (activeSubTaskIndex >= 0) {
					m_progressView->setCurrentTab(activeSubTaskIndex);
				}
			}
		}
	}
}

void TaskListPanel::onTaskStatusChanged(const QString& taskId, Task::Status status)
{
	if (m_shuttingDown) return;

	
	if (status == Task::Status::Running || status == Task::Status::Scanning ||
		status == Task::Status::Paused) {
		if (!m_timeColumnRefreshTimer->isActive()) {
			m_timeColumnRefreshTimer->start();
		}
	}

	updateTaskItem(taskId);

	QTreeWidgetItem* parentItem = findTaskItem(taskId);
	if (parentItem) {
		for (int i = 0; i < parentItem->childCount(); ++i) {
			QTreeWidgetItem* childItem = parentItem->child(i);
			QProgressBar* childProgressBar = qobject_cast<QProgressBar*>(m_taskTree->itemWidget(childItem, ColProgressOrFileInfo));

			if (status == Task::Status::Paused) {

				QString currentStatus = childItem->text(ColStatus);
				if (currentStatus == tr("Copying") || currentStatus == tr("Verifying")) {
					childItem->setText(ColStatus, tr("Paused"));
					if (childProgressBar) {
						childProgressBar->setStyleSheet("QProgressBar::chunk { background-color: #e8a855; border-radius: 2px; }");
					}
				}
				else if (currentStatus == tr("Waiting")) {
					childItem->setText(ColStatus, tr("Pending"));
				}
			}
			else if (status == Task::Status::Running) {

				QString currentStatus = childItem->text(ColStatus);
				if (currentStatus == tr("Paused")) {
					QString subTaskType = childItem->data(0, Qt::UserRole + 1).toString();
					if (subTaskType != "parent") {
						childItem->setText(ColStatus, tr("Copying"));
					}
					if (childProgressBar) {
						childProgressBar->setStyleSheet("QProgressBar::chunk { background-color: #7c4dff; border-radius: 2px; }");
					}
				}
				else if (currentStatus == tr("Pending")) {
					childItem->setText(ColStatus, tr("Waiting"));
				}
			}
		}
	}

	onItemSelectionChanged();

	
	updateButtonStates();


	if (m_batchExecutionActive && (status == Task::Status::Paused)) {

		m_executionQueue.removeAll(taskId);

		QTimer::singleShot(100, this, &TaskListPanel::processNextQueuedTask);
	}

	
	if (status == Task::Status::Scanning) {
		QTreeWidgetItem* item = findTaskItem(taskId);
		if (item) {
			QProgressBar* progressBar = qobject_cast<QProgressBar*>(m_taskTree->itemWidget(item, ColProgressOrFileInfo));
			if (progressBar) {
				progressBar->setRange(0, 0);  
				progressBar->setValue(0);
				progressBar->setFormat(tr("Scanning..."));
				progressBar->setTextVisible(true);
			}
			item->setText(ColStatus, tr("Scanning"));
		}
	}

	
	if (status == Task::Status::Pending) {
		QTreeWidgetItem* item = findTaskItem(taskId);
		if (item) {
			QProgressBar* progressBar = qobject_cast<QProgressBar*>(m_taskTree->itemWidget(item, ColProgressOrFileInfo));
			if (progressBar) {
				progressBar->setRange(0, 1000);
				progressBar->setValue(0);
				progressBar->setFormat("%p%");
			}
		}
	}
}

void TaskListPanel::onScanProgress(const QString& taskId, int filesFound, qint64 totalBytesFound)
{
	if (m_shuttingDown) return;

	
	auto scanTask = m_taskManager->getTask(taskId);
	if (scanTask && scanTask->getStatus() != Task::Status::Scanning) {
		return;
	}

	QTreeWidgetItem* item = findTaskItem(taskId);
	if (!item) return;

	QProgressBar* progressBar = qobject_cast<QProgressBar*>(m_taskTree->itemWidget(item, ColProgressOrFileInfo));
	if (progressBar) {
		
		QString sizeStr;
		if (totalBytesFound < 1024) {
			sizeStr = QString("%1 B").arg(totalBytesFound);
		}
		else if (totalBytesFound < 1024 * 1024) {
			sizeStr = QString("%1 KB").arg(totalBytesFound / 1024.0, 0, 'f', 1);
		}
		else if (totalBytesFound < 1024LL * 1024 * 1024) {
			sizeStr = QString("%1 MB").arg(totalBytesFound / (1024.0 * 1024.0), 0, 'f', 1);
		}
		else {
			sizeStr = QString("%1 GB").arg(totalBytesFound / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
		}
		progressBar->setFormat(tr("Scanning %1 files, %2").arg(QLocale().toString(filesFound)).arg(sizeStr));
	}

	
	item->setText(ColStatus, tr("Scanning (%1 files)").arg(QLocale().toString(filesFound)));
}

void TaskListPanel::onScanCompleted(const QString& taskId, int totalFiles, qint64 totalBytes)
{
	if (m_shuttingDown) return;

	
	
	
	auto task = m_taskManager->getTask(taskId);
	if (task) {
		Task::Status status = task->getStatus();
		if (status != Task::Status::Pending && status != Task::Status::Scanning) {
			return;
		}
	}

	QTreeWidgetItem* item = findTaskItem(taskId);
	if (!item) return;

	
	QProgressBar* progressBar = qobject_cast<QProgressBar*>(m_taskTree->itemWidget(item, ColProgressOrFileInfo));
	if (progressBar) {
		progressBar->setRange(0, 1000);
		progressBar->setValue(0);
		progressBar->setFormat("%p%");
		progressBar->setTextVisible(true);
	}

	
	QString sizeStr;
	if (totalBytes < 1024) {
		sizeStr = QString("%1 B").arg(totalBytes);
	}
	else if (totalBytes < 1024 * 1024) {
		sizeStr = QString("%1 KB").arg(totalBytes / 1024.0, 0, 'f', 1);
	}
	else if (totalBytes < 1024LL * 1024 * 1024) {
		sizeStr = QString("%1 MB").arg(totalBytes / (1024.0 * 1024.0), 0, 'f', 1);
	}
	else {
		sizeStr = QString("%1 GB").arg(totalBytes / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
	}

	
	
	item->setData(ColProgressOrFileInfo, FileCountRole, totalFiles);
	item->setData(ColProgressOrFileInfo, FileSizeValueRole, totalBytes);

	
	if (!m_selectedTaskIds.isEmpty() && m_selectedTaskIds.last() == taskId) {
		auto task = m_taskManager->getTask(taskId);
		if (task && m_progressView) {
			showPendingTaskFiles(task);
		}
	}

	updateButtonStates();
}

void TaskListPanel::onItemClicked(QTreeWidgetItem* item, int column)
{
	Q_UNUSED(column)
		if (!item) return;

	QString taskId = item->data(0, Qt::UserRole).toString();
	QString nodeType = item->data(0, Qt::UserRole + 1).toString();
	bool isParent = (nodeType == "parent");

	bool ctrlPressed = QApplication::keyboardModifiers() & Qt::ControlModifier;

	
	bool rightClick = (QApplication::mouseButtons() & Qt::RightButton);
	if (rightClick && m_selectedTaskIds.size() > 1) {
		QString clickedParentId = taskId;
		if (!isParent) {
			QTreeWidgetItem* parentItem = item->parent();
			if (parentItem) clickedParentId = parentItem->data(0, Qt::UserRole).toString();
		}
		if (m_selectedTaskIds.contains(clickedParentId)) {
			return;  
		}
	}

	QString taskIdToDisplay;
	if (ctrlPressed && isParent) {

		int index = m_selectedTaskIds.indexOf(taskId);
		if (index >= 0) {
			
			m_selectedTaskIds.removeAt(index);
			QTreeWidgetItem* deselectedItem = findTaskItem(taskId);
			if (deselectedItem) {
				for (int col = 0; col < COLUMN_COUNT; ++col) {
					deselectedItem->setData(col, SelectionColorRole, QVariant());
					deselectedItem->setData(col, SubTaskSelectedRole, QVariant());
				}
				for (int j = 0; j < deselectedItem->childCount(); ++j) {
					QTreeWidgetItem* childItem = deselectedItem->child(j);
					if (childItem) {
						for (int col = 0; col < COLUMN_COUNT; ++col) {
							childItem->setData(col, SelectionColorRole, QVariant());
							childItem->setData(col, SubTaskSelectedRole, QVariant());
						}
					}
				}
			}

			if (!m_selectedTaskIds.isEmpty()) {
				taskIdToDisplay = m_selectedTaskIds.last();
			}
		}
		else {
			
			m_selectedTaskIds.append(taskId);
			QTreeWidgetItem* newItem = findTaskItem(taskId);
			if (newItem) {
				setItemSelectionBackground(newItem, true);
			}
			taskIdToDisplay = taskId;
		}
		m_taskTree->viewport()->update();
	}
	else {
		
		QString clickedParentId;
		if (isParent) {
			clickedParentId = taskId;
		}
		else {
			QTreeWidgetItem* parentItem = item->parent();
			if (parentItem) {
				clickedParentId = parentItem->data(0, Qt::UserRole).toString();
			}
		}

		
		
		if (!rightClick && isParent && m_selectedTaskIds.size() == 1 && m_selectedTaskIds.first() == clickedParentId) {
			
			QTreeWidgetItem* oldItem = findTaskItem(clickedParentId);
			if (oldItem) {
				for (int col = 0; col < COLUMN_COUNT; ++col) {
					oldItem->setData(col, SelectionColorRole, QVariant());
					oldItem->setData(col, SubTaskSelectedRole, QVariant());
				}
				for (int j = 0; j < oldItem->childCount(); ++j) {
					QTreeWidgetItem* childItem = oldItem->child(j);
					if (childItem) {
						for (int col = 0; col < COLUMN_COUNT; ++col) {
							childItem->setData(col, SelectionColorRole, QVariant());
							childItem->setData(col, SubTaskSelectedRole, QVariant());
						}
					}
				}
			}
			m_selectedTaskIds.clear();
			m_lastDisplayedTaskId.clear();
			m_taskTree->viewport()->update();

			
			emit taskSelected(QString());
			if (m_progressView) {
				m_progressView->clear();
			}
			updateButtonStates();
			return;
		}

		
		QStringList previousIds = m_selectedTaskIds;
		m_selectedTaskIds.clear();
		if (isParent) {
			m_selectedTaskIds.append(taskId);
			taskIdToDisplay = taskId;
		}
		else {
			QTreeWidgetItem* parentItem = item->parent();
			if (parentItem) {
				QString parentTaskId = parentItem->data(0, Qt::UserRole).toString();
				m_selectedTaskIds.append(parentTaskId);
				taskIdToDisplay = parentTaskId;
			}
		}

		
		for (const QString& oldId : previousIds) {
			if (m_selectedTaskIds.contains(oldId)) continue;
			QTreeWidgetItem* oldItem = findTaskItem(oldId);
			if (!oldItem) continue;
			for (int col = 0; col < COLUMN_COUNT; ++col) {
				oldItem->setData(col, SelectionColorRole, QVariant());
				oldItem->setData(col, SubTaskSelectedRole, QVariant());
			}
			for (int j = 0; j < oldItem->childCount(); ++j) {
				QTreeWidgetItem* childItem = oldItem->child(j);
				if (childItem) {
					for (int col = 0; col < COLUMN_COUNT; ++col) {
						childItem->setData(col, SelectionColorRole, QVariant());
						childItem->setData(col, SubTaskSelectedRole, QVariant());
					}
				}
			}
		}

		
		for (const QString& selectedId : m_selectedTaskIds) {
			QTreeWidgetItem* selectedItem = findTaskItem(selectedId);
			if (selectedItem) {
				setItemSelectionBackground(selectedItem, true);
			}
		}
		m_taskTree->viewport()->update();
	}

	
	if (!isParent && item) {
		
		bool wasSelected = item->data(0, SubTaskSelectedRole).toBool();

		
		if (wasSelected) {
			
		}
		else {
			
			QTreeWidgetItem* parentItem = item->parent();
			if (parentItem) {
				for (int j = 0; j < parentItem->childCount(); ++j) {
					QTreeWidgetItem* sibling = parentItem->child(j);
					if (sibling) {
						for (int col = 0; col < COLUMN_COUNT; ++col) {
							sibling->setData(col, SubTaskSelectedRole, QVariant());
						}
					}
				}
			}

			setItemSelectionBackground(item, false);
			m_taskTree->viewport()->update();
		}
	}

	if (!taskIdToDisplay.isEmpty()) {
		if (m_selectedTaskIds.size() <= 1) {
			emit taskSelected(taskIdToDisplay);

			if (taskIdToDisplay == m_lastDisplayedTaskId) {
			}
			else {
				m_lastDisplayedTaskId = taskIdToDisplay;

				QString deferredTaskId = taskIdToDisplay;
				QString deferredNodeType = nodeType;
				bool deferredIsParent = isParent;
				QTimer::singleShot(16, this, [this, deferredTaskId, deferredNodeType, deferredIsParent]() {
					auto task = m_taskManager->getTask(deferredTaskId);
					if (!task || !m_progressView) return;
					if (m_selectedTaskIds.isEmpty() || m_selectedTaskIds.last() != deferredTaskId) return;

					Task::Status status = task->getStatus();
					bool isRunningTask = (status == Task::Status::Running || status == Task::Status::Paused);

					m_progressView->setArchiveMode(false);
					m_progressView->clearFileSelection();

					if (status == Task::Status::Pending) {
						if (task->getResult().totalFiles > 0 && m_taskRepository) {
							TaskConfig config = task->getConfig();
							qint64 totalBytes = task->getResult().totalBytes;
							showFileDetailsLazy(task->getId(), config.destinationPaths, config.checksumAlgorithm, totalBytes);
						}
						else {
							showPendingTaskFiles(task);
						}
					}
					else if (!isRunningTask && m_taskRepository) {
						TaskConfig config = task->getConfig();
						qint64 totalBytes = task->getResult().copiedBytes;
						if (totalBytes <= 0) totalBytes = task->getResult().totalBytes;
						showFileDetailsLazy(task->getId(), config.destinationPaths, config.checksumAlgorithm, totalBytes);
						TaskResult result = task->getResult();
						int subTaskIdx = -1;
						if (!deferredIsParent && deferredNodeType != "parent") {
							subTaskIdx = deferredNodeType.toInt();
						}
						if (subTaskIdx >= 0) {
							QList<SubTaskProgress> subTasks = task->getSubTasks();
							
							
							m_progressView->setCurrentTab(subTaskIdx);
							if (subTaskIdx < subTasks.size()) {
								const SubTaskProgress& st = subTasks[subTaskIdx];
								
								
								
								
								int stTotal = 0, stSuccess = 0, stFailed = 0;
								qint64 stCopied = 0, stBytes = 0;
								for (const auto& fp : st.copyFiles) {
									++stTotal;
									if (fp.status == FileStatus::Completed) ++stSuccess;
									else if (fp.status == FileStatus::Failed) ++stFailed;
									stCopied += fp.bytesCopied;
									stBytes += fp.size;
								}
								if (stTotal == 0) {
									
									
									const TaskResult persisted = task->getResult();
									stTotal = persisted.totalFiles;
									stSuccess = persisted.successFiles;
									stFailed = persisted.failedFiles;
									stCopied = persisted.copiedBytes;
									stBytes = persisted.totalBytes;
								}
								m_progressView->setCompletionSummary(
									stTotal, stSuccess, stFailed,
									stCopied, stBytes,
									st.timeInfo.startTime, st.timeInfo.endTime,
									subTaskIdx, 0, st.timeInfo.avgSpeedMBps);
							}
							else {
								qint64 workDurationMs = task->getTimeInfo().actualDurationMs;
								m_progressView->setCompletionSummary(
									result.totalFiles, result.successFiles, result.failedFiles,
									result.copiedBytes, result.totalBytes > 0 ? result.totalBytes : totalBytes,
									result.startTime, result.endTime,
									subTaskIdx, workDurationMs, result.avgSpeedMBps);
							}
						}
						else {
							qint64 workDurationMs = task->getTimeInfo().actualDurationMs;
							m_progressView->setCompletionSummary(
								result.totalFiles, result.successFiles, result.failedFiles,
								result.copiedBytes, result.totalBytes > 0 ? result.totalBytes : totalBytes,
								result.startTime, result.endTime, -1, workDurationMs, result.avgSpeedMBps);
						}
					}
					else {
						m_progressView->setSubTasks(task->getSubTasks(), task->getConfig().parallelCopy);
					}
					});
			}
		}
		else {
			if (m_progressView) {
				m_progressView->clear();
			}
			m_lastDisplayedTaskId.clear();
		}
	}
	else if (m_progressView) {
		m_progressView->clear();
		m_lastDisplayedTaskId.clear();
	}

	
	
	{
		const QString clickedTaskId = isParent ? taskId
			: (item->parent() ? item->parent()->data(0, Qt::UserRole).toString() : QString());
		if (m_selectedTaskIds.contains(clickedTaskId)) {
			m_taskTree->setCurrentItem(item);
		} else if (!taskIdToDisplay.isEmpty()) {
			if (QTreeWidgetItem* displayedItem = findTaskItem(taskIdToDisplay)) {
				m_taskTree->setCurrentItem(displayedItem);
			}
		}
	}

	if (!isParent && m_progressView) {
		if (nodeType != "parent") {
			int destIndex = nodeType.toInt();
			QTimer::singleShot(0, this, [this, destIndex]() {
				if (m_progressView) m_progressView->setCurrentTab(destIndex);
				});
			if (!taskIdToDisplay.isEmpty()) {
				auto task = m_taskManager->getTask(taskIdToDisplay);
				if (task) {
					Task::Status status = task->getStatus();
					if (status != Task::Status::Running && status != Task::Status::Paused) {
						QList<SubTaskProgress> subTasks = task->getSubTasks();
						if (destIndex >= 0 && destIndex < subTasks.size()) {
							const SubTaskProgress& st = subTasks[destIndex];
							
							int stTotal = 0, stSuccess = 0, stFailed = 0;
							qint64 stCopied = 0, stBytes = 0;
							for (const auto& fp : st.copyFiles) {
								++stTotal;
								if (fp.status == FileStatus::Completed) ++stSuccess;
								else if (fp.status == FileStatus::Failed) ++stFailed;
								stCopied += fp.bytesCopied;
								stBytes += fp.size;
							}
							if (stTotal == 0) {
								
								const TaskResult persisted = task->getResult();
								stTotal = persisted.totalFiles;
								stSuccess = persisted.successFiles;
								stFailed = persisted.failedFiles;
								stCopied = persisted.copiedBytes;
								stBytes = persisted.totalBytes;
							}
							m_progressView->setCompletionSummary(
								stTotal, stSuccess, stFailed,
								stCopied, stBytes,
								st.timeInfo.startTime, st.timeInfo.endTime,
								destIndex, 0, st.timeInfo.avgSpeedMBps);
						}
						else {
							TaskResult result = task->getResult();
							qint64 totalBytes = result.totalBytes > 0 ? result.totalBytes : result.copiedBytes;
							qint64 workDurationMs = task->getTimeInfo().actualDurationMs;
							m_progressView->setCompletionSummary(
								result.totalFiles, result.successFiles, result.failedFiles,
								result.copiedBytes, totalBytes,
								result.startTime, result.endTime,
								destIndex, workDurationMs, result.avgSpeedMBps);
						}
					}
				}
			}
		}
	}
	else if (isParent && m_progressView && !taskIdToDisplay.isEmpty()) {
		auto task = m_taskManager->getTask(taskIdToDisplay);
		if (task) {
			Task::Status status = task->getStatus();
			if (status != Task::Status::Running && status != Task::Status::Paused) {
				TaskResult result = task->getResult();
				qint64 totalBytes = result.totalBytes > 0 ? result.totalBytes : result.copiedBytes;
				qint64 workDurationMs = task->getTimeInfo().actualDurationMs;
				m_progressView->setCompletionSummary(
					result.totalFiles, result.successFiles, result.failedFiles,
					result.copiedBytes, totalBytes,
					result.startTime, result.endTime, -1, workDurationMs, result.avgSpeedMBps);
			}
		}
	}

	updateButtonStates();
}

void TaskListPanel::updateButtonStates()
{
	
	if (isArchiveTabSelected()) {
		m_startBtn->setEnabled(false);
		bool hasSelection = !m_selectedTaskIds.isEmpty();
		bool workspaceBusy = !m_pendingArchiveTaskIds.isEmpty()
			|| !m_pendingSoftDeleteTaskIds.isEmpty()
			|| m_workspaceDBActive;
		m_removeBtn->setEnabled(hasSelection && !workspaceBusy);
		return;
	}

	if (m_selectedTaskIds.isEmpty()) {
		m_startBtn->setEnabled(false);
		m_removeBtn->setEnabled(false);
		if (m_progressView) {
			m_progressView->clear();
		}
		m_lastDisplayedTaskId.clear();
		return;
	}

	if (m_selectedTaskIds.size() > 1) {
		updateBatchButtonStates();
		return;
	}

	QTreeWidgetItem* item = m_taskTree->currentItem();
	if (!item) {
		m_startBtn->setEnabled(false);
		m_removeBtn->setEnabled(false);
		if (m_progressView) {
			m_progressView->clear();
		}
		m_lastDisplayedTaskId.clear();
		return;
	}

	
	bool itemStillInTree = (item->treeWidget() == m_taskTree);
	if (!itemStillInTree) {
		m_taskTree->setCurrentItem(nullptr);
		m_startBtn->setEnabled(false);
		m_removeBtn->setEnabled(false);
		if (m_progressView) {
			m_progressView->clear();
		}
		m_lastDisplayedTaskId.clear();
		return;
	}

	QString taskId = item->data(0, Qt::UserRole).toString();
	auto task = m_taskManager->getTask(taskId);
	if (!task) return;

	Task::Status status = task->getStatus();

	QString nodeType = item->data(0, Qt::UserRole + 1).toString();
	bool isParentNode = (nodeType == "parent");
	if (!isParentNode && item->parent()) {
		isParentNode = item->parent()->data(0, Qt::UserRole + 1).toString() == "parent";
	}

	
	
	
	
	
	
	
	
	bool canStartOrPause = (status != Task::Status::Completed);
	bool canRemove = (status != Task::Status::Running && status != Task::Status::Scanning);

	m_startBtn->setEnabled(isParentNode && canStartOrPause);
	m_removeBtn->setEnabled(isParentNode && canRemove);

	
	if (status == Task::Status::Running || status == Task::Status::Waiting) {
		m_startBtn->setIcon(IconButton::createPauseIcon(18, QColor(0xff, 0xff, 0xff)));
		m_startBtn->setText(QString(QChar(0x2009)) + tr("Pause"));
		m_startBtn->setToolTip(tr("Pause task"));
	}
	else if (status == Task::Status::Paused) {
		m_startBtn->setIcon(IconButton::createPlayIcon(18, QColor(0xff, 0xff, 0xff)));
		m_startBtn->setText(QString(QChar(0x2009)) + tr("Start"));
		m_startBtn->setToolTip(tr("Resume task"));
	}
	else if (status == Task::Status::Scanning) {
		m_startBtn->setIcon(IconButton::createPlayIcon(18, QColor(0xff, 0xff, 0xff)));
		m_startBtn->setText(QString(QChar(0x2009)) + tr("Start"));
		m_startBtn->setToolTip(tr("Skip scanning and start copy"));
	}
	else {
		m_startBtn->setIcon(IconButton::createPlayIcon(18, QColor(0xff, 0xff, 0xff)));
		m_startBtn->setText(QString(QChar(0x2009)) + tr("Start"));
		m_startBtn->setToolTip(tr("Start task"));
	}

	if (m_progressView) {
		
	}
}

void TaskListPanel::onItemSelectionChanged()
{

}

void TaskListPanel::onCurrentItemChanged(QTreeWidgetItem* current, QTreeWidgetItem* previous)
{
	Q_UNUSED(previous)
		if (!current) return;

	if (QApplication::mouseButtons() != Qt::NoButton) return;

	QString nodeType = current->data(0, Qt::UserRole + 1).toString();
	bool isParent = (nodeType == "parent");
	if (isParent) {
		QString taskId = current->data(0, Qt::UserRole).toString();
		if (m_selectedTaskIds.size() == 1 && m_selectedTaskIds.first() == taskId) {
			return;
		}
	}

	onItemClicked(current, 0);
}

void TaskListPanel::onStartClicked()
{
	if (isMultiSelectionMode()) {
		onBatchStart();
		return;
	}

	QTreeWidgetItem* item = m_taskTree->currentItem();
	if (!item) return;

	QString taskId = item->data(0, Qt::UserRole).toString();
	auto task = m_taskManager->getTask(taskId);
	if (!task) return;

	Task::Status status = task->getStatus();

	if (status == Task::Status::Running) {
		
		m_taskManager->pauseTask(taskId);
	}
	else if (status == Task::Status::Paused) {
		auto currentTask = m_taskManager->getCurrentTask();
		bool hasRunning = currentTask &&
			(currentTask->getStatus() == Task::Status::Running ||
			 currentTask->getStatus() == Task::Status::Scanning);

		if (hasRunning || !m_executionQueue.isEmpty()) {
			if (!m_executionQueue.contains(taskId)) {
				m_executionQueue.append(taskId);
			}
			m_batchExecutionActive = true;
			task->setStatus(Task::Status::Waiting);
			updateTaskItem(taskId);
			updateButtonStates();
		}
		else {
			m_taskManager->resumeTask(taskId);
		}
	}
	else if (status == Task::Status::Waiting) {
		m_executionQueue.removeAll(taskId);
		
		
		task->setStatus(queuedTaskRestoreStatus(task.get()));
		updateTaskItem(taskId);
		if (m_executionQueue.isEmpty()) {
			m_batchExecutionActive = false;
		}
		updateButtonStates();
	}
	else if (status == Task::Status::Scanning) {
		
		emit taskStarting(taskId);
		m_taskManager->startTask(taskId);
	}
	else if (status == Task::Status::Pending ||
		status == Task::Status::Failed) {

		if (status == Task::Status::Failed) {
			if (!task->validatePathsForRestart()) {
				QString errorMsg = task->getRestartValidationError();
				QMessageBox::warning(this, tr("Cannot Restart Task"), errorMsg);
				return;
			}
		}

		auto currentTask = m_taskManager->getCurrentTask();
		bool hasRunning = currentTask &&
			(currentTask->getStatus() == Task::Status::Running ||
			 currentTask->getStatus() == Task::Status::Scanning);

		if (hasRunning || !m_executionQueue.isEmpty()) {
			
			if (!m_executionQueue.contains(taskId)) {
				m_executionQueue.append(taskId);
			}
			m_batchExecutionActive = true;
			
			
			
			if (status == Task::Status::Failed) {
				task->resetTimeInfoForRestart();
			}
			task->setStatus(Task::Status::Waiting);
			updateTaskItem(taskId);
			updateButtonStates();
		}
		else {
			
			m_batchCurrentTaskId = taskId;
			emit taskStarting(taskId);
			m_taskManager->startTask(taskId);
		}
	}
}

bool TaskListPanel::isDbLockedError(const QString& error) const
{
	return error.contains("Database is busy", Qt::CaseInsensitive) ||
		error.contains("数据库正在执行读写操作") ||
		error.contains("locked", Qt::CaseInsensitive) ||
		error.contains("busy", Qt::CaseInsensitive);
}

void TaskListPanel::setImportExportActive(bool active, bool workspace)
{
	if (!active) {
		bool changed = false;
		if (workspace) {
			changed = m_workspaceDBActive;
			m_workspaceDBActive = false;
		}
		else {
			changed = m_archiveDBActive;
			m_archiveDBActive = false;
		}
		if (changed) updateBackgroundIndicator();
		return;
	}
	if (workspace) {
		if (m_workspaceDBActive == active)
			return;
		m_workspaceDBActive = active;
	}
	else {
		if (m_archiveDBActive == active)
			return;
		m_archiveDBActive = active;
	}
	updateBackgroundIndicator();
}

void TaskListPanel::updateBackgroundIndicator()
{
	bool workspaceActive = !m_pendingArchiveTaskIds.isEmpty()
		|| !m_pendingSoftDeleteTaskIds.isEmpty()
		|| m_workspaceDBActive;
	bool archiveActive = m_bgDeleteCount.load() > 0
		|| m_archiveDBActive;

	
	if (m_workspaceDot && !m_workspaceDot->isBlinking())
		m_workspaceDot->setActive(workspaceActive);
	
	if (m_tabWidget && m_archiveDot)
		m_archiveDot->setActive(archiveActive);

	
	if (!workspaceActive && isArchiveTabSelected() && m_archiveTree) {
		bool hasSelection = m_archiveTree->selectedItems().count() > 0;
		m_removeBtn->setEnabled(hasSelection);
	}

	
	emit backgroundOperationStateChanged();
}

void TaskListPanel::startDbRetryTimer()
{
	if (m_dbRetryTimer && !m_dbRetryTimer->isActive()) {
		m_dbRetryTimer->start();
		emit infoMessageRequested(tr("Database background processing in progress"), true);
	}

	
	if (m_workspaceDot && (!m_pendingArchiveTaskIds.isEmpty() || !m_pendingSoftDeleteTaskIds.isEmpty())) {
		if (!m_workspaceDot->isBlinking())
			m_workspaceDot->startBlinking(250);
	}

	updateBackgroundIndicator();

	
	if (!m_retryInProgress.load() && (!m_pendingArchiveTaskIds.isEmpty() || !m_pendingSoftDeleteTaskIds.isEmpty())) {
		QTimer::singleShot(0, this, [this]() { retryPendingDbOperations(); });
	}
}

void TaskListPanel::retryPendingDbOperations()
{
	if (!m_taskRepository) {
		m_pendingArchiveTaskIds.clear();
		m_pendingSoftDeleteTaskIds.clear();
		m_pendingRemoveRetryIds.clear();
		m_dbRetryTimer->stop();
		return;
	}

	
	if (!m_pendingRemoveRetryIds.isEmpty()) {
		QStringList stillPending;
		for (const QString& taskId : m_pendingRemoveRetryIds) {
			if (m_taskManager && m_taskManager->getTask(taskId)) {
				if (!m_taskManager->removeTask(taskId)) {
					
					
					int cnt = m_removeRetryCount.value(taskId, 0) + 1;
					if (cnt >= MAX_REMOVE_RETRY_COUNT) {
						qWarning() << "TaskListPanel: removeTask compensation retry reached limit, dropping:" << taskId;
						m_removeRetryCount.remove(taskId);
						continue;
					}
					m_removeRetryCount.insert(taskId, cnt);
					stillPending.append(taskId);
				}
				else {
					m_removeRetryCount.remove(taskId);
				}
			}
			else {
				
				m_removeRetryCount.remove(taskId);
			}
		}
		m_pendingRemoveRetryIds = stillPending;
	}

	if (m_pendingArchiveTaskIds.isEmpty() && m_pendingSoftDeleteTaskIds.isEmpty() && m_pendingRemoveRetryIds.isEmpty()) {
		m_dbRetryTimer->stop();
		return;
	}

	if (m_retryInProgress.load()) return;
	m_retryInProgress.store(true);
	m_dbRetryTimer->stop();

	
	if (m_workspaceDot)
		m_workspaceDot->startBlinking(250);

	updateBackgroundIndicator();

	QStringList archiveIds = m_pendingArchiveTaskIds;
	QStringList softDeleteIds = m_pendingSoftDeleteTaskIds;

	QHash<QString, QString> archivePathMap;
	for (const QString& taskId : archiveIds) {
		QString dbPath = m_taskRepository->getDatabasePathForTask(taskId);
		if (!dbPath.isEmpty()) {
			archivePathMap[taskId] = dbPath;
		}
	}

	QHash<QString, QString> softDeletePathMap;
	for (const QString& taskId : softDeleteIds) {
		QString dbPath = m_taskRepository->getDatabasePathForTask(taskId);
		if (!dbPath.isEmpty()) {
			softDeletePathMap[taskId] = dbPath;
		}
	}

	if (!archiveIds.isEmpty()) {
		QPointer<TaskListPanel> self = this;
		(void)QtConcurrent::run([self, archiveIds, archivePathMap]() {
			ShardManager::ThreadDbScope dbScope;
			
			QStringList archivedOk;
			QStringList archiveStillPending;
			try {
				if (!self || self->m_shuttingDown.load()) {
					QMetaObject::invokeMethod(self.data(), [self]() {
						if (!self) return;
						self->m_retryInProgress.store(false);
						if (self->m_workspaceDot) self->m_workspaceDot->stopBlinking();
						self->updateBackgroundIndicator();
						}, Qt::QueuedConnection);
					return;
				}

				auto getAllShardPaths = []() -> QStringList {
					QStringList paths;
					for (const auto& info : ShardManager::instance().getAllShardInfo()) {
						if (info.isLoaded) paths.append(info.filePath);
					}
					return paths;
					};

				auto execInShard = [](const QString& dbPath, const QString& connPrefix,
					const QStringList& taskIds,
					std::function<bool(QSqlDatabase&, const QString&)> op) -> QStringList {
						QStringList okIds;
						QString connName;
						{
							QSqlDatabase db = ShardManager::instance().createTemporaryConnection(dbPath, connPrefix);
							if (db.isValid() && db.isOpen()) {
								connName = db.connectionName();
								for (const QString& taskId : taskIds) {
									if (op(db, taskId)) okIds.append(taskId);
								}
							}
							else {
								qWarning() << "TaskListPanel: Failed to create temporary connection for shard:"
									<< dbPath << "taskIds count:" << taskIds.size();
							}
						} 
						if (!connName.isEmpty()) {
							ShardManager::instance().releaseTemporaryConnection(connName);
						}
						return okIds;
					};

				QHash<QString, QStringList> shardMap;
				QStringList unlocated;
				QStringList allPaths = getAllShardPaths();

				for (const QString& taskId : archiveIds) {
					QString dbPath = archivePathMap.value(taskId);
					if (!dbPath.isEmpty()) {
						shardMap[dbPath].append(taskId);
					}
					else {
						unlocated.append(taskId);
					}
				}

				QString archiveNow = QDateTime::currentDateTime().toString(Qt::ISODate);
				bool archiveCancelled = false;
				auto archiveOp = [archiveNow, self](QSqlDatabase& db, const QString& taskId) -> bool {
					constexpr int MAX_RETRIES = 5;
					constexpr int RETRY_DELAY_MS = 500;

					for (int retry = 0; retry < MAX_RETRIES; ++retry) {
						if (self && self->m_cancelBgDeleteRequested.load()) return false;
						if (retry > 0) QThread::msleep(RETRY_DELAY_MS);

						QSqlQuery q(db);
						q.prepare("UPDATE tasks SET is_archived = 1, archived_at = ? WHERE id = ? AND is_archived = 0");
						q.addBindValue(archiveNow);
						q.addBindValue(taskId);
						if (!q.exec()) continue;
						if (q.numRowsAffected() > 0) return true;

						
						
						
						QSqlQuery checkQ(db);
						checkQ.prepare("SELECT 1 FROM tasks WHERE id = ? AND is_archived = 1 LIMIT 1");
						checkQ.addBindValue(taskId);
						if (checkQ.exec() && checkQ.next()) {
							return true;  
						}
						
						break;
					}
					return false;
					};

				for (auto it = shardMap.constBegin(); it != shardMap.constEnd(); ++it) {
					if (self && self->m_cancelBgDeleteRequested.load()) { archiveCancelled = true; break; }
					archivedOk += execInShard(it.key(), "bgarchive", it.value(), archiveOp);
				}
				
				
				for (const QString& taskId : archiveIds) {
					if (!archivedOk.contains(taskId) && !unlocated.contains(taskId)) {
						unlocated.append(taskId);
					}
				}
				if (!archiveCancelled && !unlocated.isEmpty()) {
					for (const QString& dbPath : allPaths) {
						if (self && self->m_cancelBgDeleteRequested.load()) { archiveCancelled = true; break; }
						QStringList found = execInShard(dbPath, "bgarchive", unlocated, archiveOp);
						archivedOk += found;
						for (const QString& id : found) unlocated.removeAll(id);
						if (unlocated.isEmpty()) break;
					}
				}

				for (const QString& taskId : archiveIds) {
					if (!archivedOk.contains(taskId)) {
						archiveStillPending.append(taskId);
					}
				}

				if (!self || self->m_shuttingDown) return;

				QMetaObject::invokeMethod(self, [self, archivedOk, archiveStillPending, archiveCancelled]() {
					if (!self) return;
					if (self->m_shuttingDown.load()) {
						self->m_retryInProgress.store(false);
						return;
					}

					if (archiveCancelled) {
						
						self->m_pendingArchiveTaskIds.clear();
						self->m_pendingRetryCount.clear();
						self->m_cancelBgDeleteRequested.store(false);
						self->addLogEntry(TaskListPanel::tr("Background archiving cancelled: %1 task(s) archived, %2 task(s) preserved.")
							.arg(archivedOk.size()).arg(archiveStillPending.size()), LogType::Warning);
						
						if (!archivedOk.isEmpty()) {
							if (self->m_archiveLoaded) {
								self->reloadArchiveAfterChange();
							}
							else if (self->m_taskRepository) {
								int archivedCount = self->m_taskRepository->getArchivedTaskCount();
								self->setArchivedTaskCount(archivedCount);
							}
							emit self->databaseChanged();
						}
						
						if (!archiveStillPending.isEmpty() && !self->m_exitAfterRollback
							&& self->m_taskRepository && self->m_taskManager) {
							self->setBatchLoading(true);
							for (const QString& taskId : archiveStillPending) {
								if (!self->m_taskManager->getTask(taskId)) {
									TaskRecord record = self->m_taskRepository->getTaskById(taskId);
									if (!record.isValid()) {
										
										ShardManager::instance().loadArchiveShards();
										record = self->m_taskRepository->getTaskById(taskId);
									}
									if (record.isValid()) {
										TaskConfig config = record.toTaskConfig();
										auto task = std::make_shared<Task>(config, record.id);
										task->setStatus(record.status);
										task->setTimeInfo(record.startedAt, record.completedAt,
											record.copyDurationMs, record.avgSpeedMBps);
										task->setCreateTime(record.createdAt);
										task->setHistoryStats(record.totalFiles, record.successFiles,
											record.failedFiles, record.skippedFiles,
											record.totalBytes, record.copiedBytes,
											record.startedAt, record.completedAt, record.avgSpeedMBps);
										task->setHasFileDetails(record.hasFileDetails);
										task->setArchived(false);
										self->m_taskManager->addTask(task, true);
									}
								}
							}
							self->setBatchLoading(false);
							self->sortTaskIdsByCreateTime();
							self->rebuildCurrentPage();
						}
						
						if (self->m_exitAfterRollback) {
							self->m_exitAfterRollback = false;
							emit self->rollbackCompletedForExit();
						}
					}
					else {
						self->setBatchLoading(true);
						for (const QString& taskId : archivedOk) {
							self->m_pendingArchiveTaskIds.removeAll(taskId);
							self->m_savedTaskQueueTaskIds.removeAll(taskId);
							self->m_savedArchiveTaskIds.removeAll(taskId);
							self->m_pendingRetryCount.remove(taskId);

							
							self->m_allTaskIds.removeAll(taskId);
							self->m_selectedTaskIds.removeAll(taskId);
							self->m_executionQueue.removeAll(taskId);

							QTreeWidgetItem* item = self->m_taskItemCache.value(taskId, nullptr);
							if (item) {
								QTreeWidgetItem* parent = item->parent();
								if (parent) {
									parent->removeChild(item);
								}
								else {
									int idx = self->m_taskTree->indexOfTopLevelItem(item);
									if (idx >= 0) {
										self->m_taskTree->takeTopLevelItem(idx);
									}
								}
								self->m_taskItemCache.remove(taskId);
								delete item;
							}
							
							if (self->m_taskManager && self->m_taskManager->getTask(taskId)) {
								if (!self->m_taskManager->removeTask(taskId)) {
									qWarning() << "TaskListPanel: Failed to remove task from TaskManager after archive retry:" << taskId;
								}
							}
						}
						
						
						for (const QString& taskId : archiveStillPending) {
							int count = self->m_pendingRetryCount.value(taskId, 0) + 1;
							if (count >= self->MAX_DB_RETRY_COUNT) {
								qWarning() << "TaskListPanel: Archive retry limit reached for task" << taskId << ", removing from pending list";
								
								
								
								bool restored = false;
								
								
								if (self->m_taskRepository && self->m_taskManager) {
									TaskRecord record = self->m_taskRepository->getTaskById(taskId);
									if (!record.isValid()) {
										
										ShardManager::instance().loadArchiveShards();
										record = self->m_taskRepository->getTaskById(taskId);
									}
									restored = record.isValid();
									if (record.isValid() && !self->m_taskManager->getTask(taskId)) {
										TaskConfig config = record.toTaskConfig();
										auto task = std::make_shared<Task>(config, record.id);
										task->setStatus(record.status);
										task->setTimeInfo(record.startedAt, record.completedAt,
											record.copyDurationMs, record.avgSpeedMBps);
										task->setCreateTime(record.createdAt);
										task->setHistoryStats(record.totalFiles, record.successFiles,
											record.failedFiles, record.skippedFiles,
											record.totalBytes, record.copiedBytes,
											record.startedAt, record.completedAt, record.avgSpeedMBps);
										task->setHasFileDetails(record.hasFileDetails);
										task->setArchived(false);
										self->m_taskManager->addTask(task, true);
									}
								}
								if (restored) {
									self->m_pendingArchiveTaskIds.removeAll(taskId);
									self->m_pendingRetryCount.remove(taskId);
									self->m_restoreRetryCount.remove(taskId);
									
									qDebug() << "TaskListPanel: Task restored to workspace after archive retry limit:" << taskId;
								}
								else {
									
									int rc = self->m_restoreRetryCount.value(taskId, 0) + 1;
									self->m_restoreRetryCount[taskId] = rc;
									if (rc >= self->MAX_RESTORE_RETRY_COUNT) {
										self->m_pendingArchiveTaskIds.removeAll(taskId);
										self->m_pendingRetryCount.remove(taskId);
										self->m_restoreRetryCount.remove(taskId);
										qWarning() << "TaskListPanel: Restore retry limit reached for task" << taskId
											<< ", giving up (task remains in DB, will reappear after restart)";
									}
									else {
										qWarning() << "TaskListPanel: Restore failed for task" << taskId
											<< ", will retry next round (" << rc << "/" << self->MAX_RESTORE_RETRY_COUNT << ")";
									}
								}
							}
							else {
								self->m_pendingRetryCount[taskId] = count;
							}
						}
						self->setBatchLoading(false);
						self->sortTaskIdsByCreateTime();
						self->rebuildCurrentPage();
						if (!archivedOk.isEmpty()) {
							if (self->m_archiveLoaded) {
								self->reloadArchiveAfterChange();
							}
							else {
								int archivedCount = self->m_taskRepository ? self->m_taskRepository->getArchivedTaskCount() : 0;
								self->setArchivedTaskCount(archivedCount);
							}
							self->addLogEntry(TaskListPanel::tr("Moved %1 task(s) to archive").arg(archivedOk.size()), LogType::Info);
							
							ShardManager::instance().requestTruncateCheckpoint();
							emit self->databaseChanged();
						}
						else if (self->m_taskRepository) {
							
							int archivedCount = self->m_taskRepository->getArchivedTaskCount();
							self->setArchivedTaskCount(archivedCount);
						}
					}

					self->m_retryInProgress.store(false);
					if (self->m_workspaceDot) self->m_workspaceDot->stopBlinking();
					self->updateBackgroundIndicator();

					if (self->m_shuttingDown.load()) return;

					
					
					if (!self->m_pendingArchiveTaskIds.isEmpty() || !self->m_pendingSoftDeleteTaskIds.isEmpty() || !self->m_pendingRemoveRetryIds.isEmpty()) {
						self->m_dbRetryTimer->start();
						QTimer::singleShot(100, self, [self]() { if (!self) return; self->retryPendingDbOperations(); });
					}
					else {
						
						if (self->m_taskManager) {
							self->m_taskManager->retryPendingDbSaves();
						}
						
						if (!archivedOk.isEmpty()) {
							emit self->infoMessageRequested(TaskListPanel::tr("Background database processing completed!"), false);
						}
					}
					}, Qt::QueuedConnection);
			}
			catch (...) {
				QMetaObject::invokeMethod(self, [self, archivedOk, archiveStillPending]() {
					if (!self) return;
					if (self->m_shuttingDown.load()) return;  
					
					
					if (!archivedOk.isEmpty()) {
						self->setBatchLoading(true);
						for (const QString& taskId : archivedOk) {
							self->m_pendingArchiveTaskIds.removeAll(taskId);
							self->m_savedTaskQueueTaskIds.removeAll(taskId);
							self->m_savedArchiveTaskIds.removeAll(taskId);
							self->m_pendingRetryCount.remove(taskId);

							self->m_allTaskIds.removeAll(taskId);
							self->m_selectedTaskIds.removeAll(taskId);
							self->m_executionQueue.removeAll(taskId);

							QTreeWidgetItem* item = self->m_taskItemCache.value(taskId, nullptr);
							if (item) {
								QTreeWidgetItem* parent = item->parent();
								if (parent) {
									parent->removeChild(item);
								}
								else {
									int idx = self->m_taskTree->indexOfTopLevelItem(item);
									if (idx >= 0) {
										self->m_taskTree->takeTopLevelItem(idx);
									}
								}
								self->m_taskItemCache.remove(taskId);
								delete item;
							}
							
							if (self->m_taskManager && self->m_taskManager->getTask(taskId)) {
								if (!self->m_taskManager->removeTask(taskId)) {
									qWarning() << "TaskListPanel: Failed to remove task from TaskManager after archive retry (catch):" << taskId;
								}
							}
						}
						self->setBatchLoading(false);
					}
					
					self->setBatchLoading(true);
					for (const QString& taskId : archiveStillPending) {
						int count = self->m_pendingRetryCount.value(taskId, 0) + 1;
						if (count >= self->MAX_DB_RETRY_COUNT) {
							qWarning() << "TaskListPanel: Archive retry limit reached for task" << taskId << "(in catch block), removing from pending list";
							self->m_pendingArchiveTaskIds.removeAll(taskId);
							self->m_pendingRetryCount.remove(taskId);
							
							if (self->m_taskRepository && self->m_taskManager) {
								TaskRecord record = self->m_taskRepository->getTaskById(taskId);
								if (!record.isValid()) {
									
									ShardManager::instance().loadArchiveShards();
									record = self->m_taskRepository->getTaskById(taskId);
								}
								if (record.isValid() && !self->m_taskManager->getTask(taskId)) {
									TaskConfig config = record.toTaskConfig();
									auto task = std::make_shared<Task>(config, record.id);
									task->setStatus(record.status);
									task->setTimeInfo(record.startedAt, record.completedAt,
										record.copyDurationMs, record.avgSpeedMBps);
									task->setCreateTime(record.createdAt);
									task->setHistoryStats(record.totalFiles, record.successFiles,
										record.failedFiles, record.skippedFiles,
										record.totalBytes, record.copiedBytes,
										record.startedAt, record.completedAt, record.avgSpeedMBps);
									task->setHasFileDetails(record.hasFileDetails);
									task->setArchived(false);
									self->m_taskManager->addTask(task, true);
								}
							}
							emit self->infoMessageRequested(
								TaskListPanel::tr("Failed to archive task, it remains in the workspace."), true);
						}
						else {
							self->m_pendingRetryCount[taskId] = count;
						}
					}
					self->setBatchLoading(false);
					self->sortTaskIdsByCreateTime();
					self->rebuildCurrentPage();
					self->m_retryInProgress.store(false);
					if (self->m_workspaceDot) self->m_workspaceDot->stopBlinking();
					self->updateBackgroundIndicator();

					if (self->m_shuttingDown.load()) return;

					
					if (!archivedOk.isEmpty()) {
						if (self->m_archiveLoaded) {
							self->reloadArchiveAfterChange();
						}
						else if (self->m_taskRepository) {
							int archivedCount = self->m_taskRepository->getArchivedTaskCount();
							self->setArchivedTaskCount(archivedCount);
						}
						emit self->databaseChanged();
					}

					
					
					if (!self->m_pendingArchiveTaskIds.isEmpty() || !self->m_pendingSoftDeleteTaskIds.isEmpty() || !self->m_pendingRemoveRetryIds.isEmpty()) {
						self->m_dbRetryTimer->start();
						QTimer::singleShot(100, self, [self]() { if (!self) return; self->retryPendingDbOperations(); });
					}
					else {
						if (self->m_taskManager) {
							self->m_taskManager->retryPendingDbSaves();
						}
						
						if (!archivedOk.isEmpty()) {
							emit self->infoMessageRequested(TaskListPanel::tr("Background database processing completed!"), false);
						}
					}
					}, Qt::QueuedConnection);
			}
			});
	}
	else if (!softDeleteIds.isEmpty()) {
		QPointer<TaskListPanel> self = this;
		TaskRepository* repo = m_taskRepository;
		(void)QtConcurrent::run([self, repo, softDeleteIds, softDeletePathMap]() {
			ShardManager::ThreadDbScope dbScope;
			
			QStringList deleteOk;
			QStringList deleteStillPending;
			try {
				if (!self || self->m_shuttingDown.load()) {
					QMetaObject::invokeMethod(self.data(), [self]() {
						if (!self) return;
						self->m_retryInProgress.store(false);
						if (self->m_workspaceDot) self->m_workspaceDot->stopBlinking();
						self->updateBackgroundIndicator();
						}, Qt::QueuedConnection);
					return;
				}

				bool cancelled = false;

				auto getAllShardPaths = []() -> QStringList {
					QStringList paths;
					for (const auto& info : ShardManager::instance().getAllShardInfo()) {
						if (info.isLoaded) paths.append(info.filePath);
					}
					return paths;
					};

				
				auto deleteTaskOp = [self](QSqlDatabase& db, const QString& taskId) -> bool {
					constexpr int MAX_RETRIES = 5;
					constexpr int RETRY_DELAY_MS = 500;

					for (int retry = 0; retry < MAX_RETRIES; ++retry) {
						
						if (self && self->m_cancelBgDeleteRequested.load()) return false;

						if (retry > 0) QThread::msleep(RETRY_DELAY_MS);

						if (!db.transaction()) continue;

						bool success = true;
						{
							
							QSqlQuery q(db);
							q.prepare("UPDATE tasks SET is_deleted = 1, deleted_at = ? WHERE id = ? AND is_deleted = 0");
							q.addBindValue(QDateTime::currentDateTime().toString(Qt::ISODate));
							q.addBindValue(taskId);
							if (!q.exec()) { success = false; }
							else if (q.numRowsAffected() == 0) {
								
								QSqlQuery check(db);
								check.prepare("SELECT 1 FROM tasks WHERE id = ? AND is_deleted = 1 LIMIT 1");
								check.addBindValue(taskId);
								if (check.exec() && check.next()) {
									
								}
								else {
									success = false;
								}
							}

							
							
							if (success) {
								QSqlQuery delQ(db);
								delQ.prepare("DELETE FROM file_records WHERE task_id = ?");
								delQ.addBindValue(taskId);
								if (!delQ.exec()) { success = false; }
							}
							if (success) {
								QSqlQuery delQ(db);
								delQ.prepare("DELETE FROM subtask_time_records WHERE task_id = ?");
								delQ.addBindValue(taskId);
								if (!delQ.exec()) { success = false; }
							}
							if (success) {
								QSqlQuery delQ(db);
								delQ.prepare("DELETE FROM tasks WHERE id = ?");
								delQ.addBindValue(taskId);
								if (!delQ.exec()) { success = false; }
							}
						}

						if (success) {
							if (!db.commit()) {
								db.rollback();
								continue;
							}
							return true;
						}
						else {
							db.rollback();
							continue;
						}
					}
					return false;
					};

				
				QHash<QString, QStringList> shardMap;
				QStringList unlocated;
				QStringList allPaths = getAllShardPaths();

				for (const QString& taskId : softDeleteIds) {
					QString dbPath = softDeletePathMap.value(taskId);
					if (!dbPath.isEmpty()) {
						shardMap[dbPath].append(taskId);
					}
					else {
						unlocated.append(taskId);
					}
				}

				
				for (auto it = shardMap.constBegin(); it != shardMap.constEnd(); ++it) {
					if (cancelled) break;
					const QStringList& taskIds = it.value();
					QString connName;
					{
						QSqlDatabase db = ShardManager::instance().createTemporaryConnection(it.key(), "bgdel");
						if (!db.isValid() || !db.isOpen()) continue;
						connName = db.connectionName();
						for (const QString& taskId : taskIds) {
							if (self && self->m_cancelBgDeleteRequested.load()) {
								cancelled = true;
								break;
							}
							if (deleteTaskOp(db, taskId)) {
								deleteOk.append(taskId);
							}
						}
					} 
					ShardManager::instance().releaseTemporaryConnection(connName);
				}

				
				if (!cancelled && !unlocated.isEmpty()) {
					for (const QString& dbPath : allPaths) {
						if (cancelled) break;
						QString connName;
						QStringList found;
						{
							QSqlDatabase db = ShardManager::instance().createTemporaryConnection(dbPath, "bgdel");
							if (!db.isValid() || !db.isOpen()) continue;
							connName = db.connectionName();
							for (const QString& taskId : unlocated) {
								if (self && self->m_cancelBgDeleteRequested.load()) {
									cancelled = true;
									break;
								}
								if (deleteTaskOp(db, taskId)) {
									deleteOk.append(taskId);
									found.append(taskId);
								}
							}
						} 
						ShardManager::instance().releaseTemporaryConnection(connName);
						for (const QString& id : found) unlocated.removeAll(id);
						if (unlocated.isEmpty()) break;
					}
				}

				for (const QString& taskId : softDeleteIds) {
					if (!deleteOk.contains(taskId)) {
						deleteStillPending.append(taskId);
					}
				}

				if (!self || self->m_shuttingDown) return;

				QMetaObject::invokeMethod(self, [self, deleteOk, deleteStillPending, cancelled]() {
					if (!self) return;
					if (self->m_shuttingDown.load()) {
						self->m_retryInProgress.store(false);
						return;
					}

					if (cancelled) {
						
						self->m_pendingSoftDeleteTaskIds.clear();
						self->m_pendingArchiveTaskIds.clear();
						self->m_pendingRetryCount.clear();
						self->m_cancelBgDeleteRequested.store(false);
						self->addLogEntry(TaskListPanel::tr("Background deletion cancelled: %1 task(s) deleted, %2 task(s) preserved.")
							.arg(deleteOk.size()).arg(deleteStillPending.size()), LogType::Warning);
						
						if (!deleteOk.isEmpty()) {
							ShardManager::instance().requestTruncateCheckpoint();
							emit self->databaseChanged();
						}
						
						if (!deleteStillPending.isEmpty() && !self->m_exitAfterRollback
							&& self->m_taskRepository && self->m_taskManager) {
							self->setBatchLoading(true);
							for (const QString& taskId : deleteStillPending) {
								if (!self->m_taskManager->getTask(taskId)) {
									TaskRecord record = self->m_taskRepository->getTaskById(taskId);
									if (!record.isValid()) {
										
										ShardManager::instance().loadArchiveShards();
										record = self->m_taskRepository->getTaskById(taskId);
									}
									if (record.isValid()) {
										TaskConfig config = record.toTaskConfig();
										auto task = std::make_shared<Task>(config, record.id);
										task->setStatus(record.status);
										task->setTimeInfo(record.startedAt, record.completedAt,
											record.copyDurationMs, record.avgSpeedMBps);
										task->setCreateTime(record.createdAt);
										task->setHistoryStats(record.totalFiles, record.successFiles,
											record.failedFiles, record.skippedFiles,
											record.totalBytes, record.copiedBytes,
											record.startedAt, record.completedAt, record.avgSpeedMBps);
										task->setHasFileDetails(record.hasFileDetails);
										task->setArchived(false);
										self->m_taskManager->addTask(task, true);
									}
								}
							}
							self->setBatchLoading(false);
							self->sortTaskIdsByCreateTime();
							self->rebuildCurrentPage();
						}
						
						if (self->m_exitAfterRollback) {
							self->m_exitAfterRollback = false;
							emit self->rollbackCompletedForExit();
						}
					}
					else {
						
						
						self->setBatchLoading(true);
						for (const QString& taskId : deleteOk) {
							self->m_pendingSoftDeleteTaskIds.removeAll(taskId);
							self->m_savedTaskQueueTaskIds.removeAll(taskId);
							self->m_savedArchiveTaskIds.removeAll(taskId);
							self->m_pendingRetryCount.remove(taskId);
							self->m_executionQueue.removeAll(taskId);
							
							if (self->m_taskManager && self->m_taskManager->getTask(taskId)) {
								if (!self->m_taskManager->removeTask(taskId)) {
									qWarning() << "TaskListPanel: Failed to remove task from TaskManager after soft delete retry:" << taskId;
								}
							}
						}

						
						
						for (const QString& taskId : deleteStillPending) {
							int count = self->m_pendingRetryCount.value(taskId, 0) + 1;
							if (count >= self->MAX_DB_RETRY_COUNT) {
								qWarning() << "TaskListPanel: Delete retry limit reached for task" << taskId << ", removing from pending list";
								
								
								
								bool restored = false;
								
								if (self->m_taskRepository && self->m_taskManager) {
									TaskRecord record = self->m_taskRepository->getTaskById(taskId);
									if (!record.isValid()) {
										
										ShardManager::instance().loadArchiveShards();
										record = self->m_taskRepository->getTaskById(taskId);
									}
									restored = record.isValid();
									if (record.isValid() && !self->m_taskManager->getTask(taskId)) {
										TaskConfig config = record.toTaskConfig();
										auto task = std::make_shared<Task>(config, record.id);
										task->setStatus(record.status);
										task->setTimeInfo(record.startedAt, record.completedAt,
											record.copyDurationMs, record.avgSpeedMBps);
										task->setCreateTime(record.createdAt);
										task->setHistoryStats(record.totalFiles, record.successFiles,
											record.failedFiles, record.skippedFiles,
											record.totalBytes, record.copiedBytes,
											record.startedAt, record.completedAt, record.avgSpeedMBps);
										task->setHasFileDetails(record.hasFileDetails);
										task->setArchived(false);
										self->m_taskManager->addTask(task, true);
									}
								}
								if (restored) {
									self->m_pendingSoftDeleteTaskIds.removeAll(taskId);
									self->m_pendingRetryCount.remove(taskId);
									self->m_restoreRetryCount.remove(taskId);
									
									qDebug() << "TaskListPanel: Task restored to workspace after delete retry limit:" << taskId;
								}
								else {
									
									int rc = self->m_restoreRetryCount.value(taskId, 0) + 1;
									self->m_restoreRetryCount[taskId] = rc;
									if (rc >= self->MAX_RESTORE_RETRY_COUNT) {
										self->m_pendingSoftDeleteTaskIds.removeAll(taskId);
										self->m_pendingRetryCount.remove(taskId);
										self->m_restoreRetryCount.remove(taskId);
										qWarning() << "TaskListPanel: Restore retry limit reached for task" << taskId
											<< ", giving up (task remains in DB, will reappear after restart)";
									}
									else {
										qWarning() << "TaskListPanel: Restore failed for task" << taskId
											<< ", will retry next round (" << rc << "/" << self->MAX_RESTORE_RETRY_COUNT << ")";
									}
								}
							}
							else {
								self->m_pendingRetryCount[taskId] = count;
							}
						}
						self->setBatchLoading(false);
						self->sortTaskIdsByCreateTime();
						self->rebuildCurrentPage();
					}

					if (!deleteOk.isEmpty()) {
						self->addLogEntry(TaskListPanel::tr("Deleted %1 task(s)").arg(deleteOk.size()), LogType::Info);
						
						
						
						ShardManager::instance().requestTruncateCheckpoint();
						emit self->databaseChanged();
					}

					self->m_retryInProgress.store(false);

					
					if (self->m_workspaceDot)
						self->m_workspaceDot->stopBlinking();

					self->updateBackgroundIndicator();

					if (self->m_shuttingDown.load()) return;

					if (cancelled) {
						emit self->infoMessageRequested(TaskListPanel::tr("Background deletion cancelled."), false);
					}
					else if (self->m_pendingArchiveTaskIds.isEmpty() && self->m_pendingSoftDeleteTaskIds.isEmpty() && self->m_pendingRemoveRetryIds.isEmpty()) {
						
						if (self->m_taskManager) {
							self->m_taskManager->retryPendingDbSaves();
						}
						if (!deleteOk.isEmpty()) {
							emit self->infoMessageRequested(TaskListPanel::tr("Background database processing completed!"), false);
						}
					}
					else {
						
						self->m_dbRetryTimer->start();
						QTimer::singleShot(100, self, [self]() { if (!self) return; self->retryPendingDbOperations(); });
					}
					}, Qt::QueuedConnection);
			}
			catch (...) {
				QMetaObject::invokeMethod(self, [self, deleteOk, deleteStillPending]() {
					if (!self) return;
					if (self->m_shuttingDown.load()) return;  
					
					
					if (!deleteOk.isEmpty()) {
						self->setBatchLoading(true);
						for (const QString& taskId : deleteOk) {
							self->m_pendingSoftDeleteTaskIds.removeAll(taskId);
							self->m_savedTaskQueueTaskIds.removeAll(taskId);
							self->m_savedArchiveTaskIds.removeAll(taskId);
							self->m_pendingRetryCount.remove(taskId);
							self->m_allTaskIds.removeAll(taskId);
							self->m_selectedTaskIds.removeAll(taskId);
							self->m_executionQueue.removeAll(taskId);
							QTreeWidgetItem* item = self->m_taskItemCache.value(taskId, nullptr);
							if (item) {
								QTreeWidgetItem* parent = item->parent();
								if (parent) {
									parent->removeChild(item);
								}
								else {
									int idx = self->m_taskTree->indexOfTopLevelItem(item);
									if (idx >= 0) {
										self->m_taskTree->takeTopLevelItem(idx);
									}
								}
								self->m_taskItemCache.remove(taskId);
								delete item;
							}
							
							if (self->m_taskManager && self->m_taskManager->getTask(taskId)) {
								if (!self->m_taskManager->removeTask(taskId)) {
									qWarning() << "TaskListPanel: Failed to remove task from TaskManager after soft delete retry (catch):" << taskId;
								}
							}
						}
						self->setBatchLoading(false);
					}
					
					self->setBatchLoading(true);
					for (const QString& taskId : deleteStillPending) {
						int count = self->m_pendingRetryCount.value(taskId, 0) + 1;
						if (count >= self->MAX_DB_RETRY_COUNT) {
							qWarning() << "TaskListPanel: Delete retry limit reached for task" << taskId << "(in catch block), removing from pending list";
							self->m_pendingSoftDeleteTaskIds.removeAll(taskId);
							self->m_pendingRetryCount.remove(taskId);
							
							if (self->m_taskRepository && self->m_taskManager) {
								TaskRecord record = self->m_taskRepository->getTaskById(taskId);
								if (!record.isValid()) {
									
									ShardManager::instance().loadArchiveShards();
									record = self->m_taskRepository->getTaskById(taskId);
								}
								if (record.isValid() && !self->m_taskManager->getTask(taskId)) {
									TaskConfig config = record.toTaskConfig();
									auto task = std::make_shared<Task>(config, record.id);
									task->setStatus(record.status);
									task->setTimeInfo(record.startedAt, record.completedAt,
										record.copyDurationMs, record.avgSpeedMBps);
									task->setCreateTime(record.createdAt);
									task->setHistoryStats(record.totalFiles, record.successFiles,
										record.failedFiles, record.skippedFiles,
										record.totalBytes, record.copiedBytes,
										record.startedAt, record.completedAt, record.avgSpeedMBps);
									task->setHasFileDetails(record.hasFileDetails);
									task->setArchived(false);
									self->m_taskManager->addTask(task, true);
								}
							}
							emit self->infoMessageRequested(
								TaskListPanel::tr("Failed to delete task from database, it has been restored."), true);
						}
						else {
							self->m_pendingRetryCount[taskId] = count;
						}
					}
					self->setBatchLoading(false);
					self->sortTaskIdsByCreateTime();
					self->rebuildCurrentPage();
					self->m_retryInProgress.store(false);
					if (self->m_workspaceDot) self->m_workspaceDot->stopBlinking();
					self->updateBackgroundIndicator();

					if (self->m_shuttingDown.load()) return;

					
					if (!deleteOk.isEmpty()) {
						ShardManager::instance().requestTruncateCheckpoint();
						emit self->databaseChanged();
					}

					
					
					if (!self->m_pendingArchiveTaskIds.isEmpty() || !self->m_pendingSoftDeleteTaskIds.isEmpty() || !self->m_pendingRemoveRetryIds.isEmpty()) {
						self->m_dbRetryTimer->start();
						QTimer::singleShot(100, self, [self]() { if (!self) return; self->retryPendingDbOperations(); });
					}
					else {
						if (self->m_taskManager) {
							self->m_taskManager->retryPendingDbSaves();
						}
						
						if (!deleteOk.isEmpty()) {
							emit self->infoMessageRequested(TaskListPanel::tr("Background database processing completed!"), false);
						}
					}
					}, Qt::QueuedConnection);
			}
			});
	}
	else {
		m_retryInProgress.store(false);
		if (m_workspaceDot) m_workspaceDot->stopBlinking();
		updateBackgroundIndicator();
	}
}

void TaskListPanel::onRemoveClicked()
{
	
	if (isArchiveTabSelected()) {
		onArchivePermanentDelete();
		return;
	}

	if (isMultiSelectionMode()) {
		onBatchRemove();
		return;
	}

	QTreeWidgetItem* item = m_taskTree->currentItem();
	if (!item) return;

	QString nodeType = item->data(0, Qt::UserRole + 1).toString();
	if (nodeType != "parent") {
		item = item->parent();
		if (!item) return;
	}

	QString taskId = item->data(0, Qt::UserRole).toString();
	auto task = m_taskManager->getTask(taskId);
	if (!task) return;

	
	if (task->getStatus() == Task::Status::Running ||
		task->getStatus() == Task::Status::Scanning) return;

	QMessageBox::StandardButton reply = QMessageBox::question(
		this,
		tr("Remove Task"),
		tr("Are you sure you want to remove the task \"%1\"?").arg(task->getName()),
		QMessageBox::Yes | QMessageBox::No,
		QMessageBox::No
	);

	if (reply == QMessageBox::Yes) {
		
		if (m_taskManager && m_taskManager->isPendingDbSave(taskId)) {
			addLogEntry(tr("Task %1 has not been saved to database yet, cannot remove. Please wait for background save to complete.").arg(taskId), LogType::Warning);
			QMessageBox::information(this, tr("Remove Task"),
				tr("Task \"%1\" has not been saved to the database yet. Please wait for the background save to complete before removing.").arg(task->getName()));
			return;
		}
		m_executionQueue.removeAll(taskId);
		if (m_executionQueue.isEmpty()) {
			m_batchExecutionActive = false;
		}

		QString taskName = task->getName();

		
		m_taskTree->blockSignals(true);
		m_taskTree->setCurrentItem(nullptr);

		bool removed = false;
		if (task->getStatus() == Task::Status::Completed) {
			if (m_taskRepository && !m_pendingArchiveTaskIds.contains(taskId)) {
				m_pendingArchiveTaskIds.append(taskId);
			}
			removed = m_taskManager->removeTask(taskId);
			if (removed) {
				startDbRetryTimer();
			}
			else {
				
				m_pendingArchiveTaskIds.removeAll(taskId);
				addLogEntry(tr("Task \"%1\" is currently running and cannot be removed. Please try again later.").arg(task->getName()), LogType::Warning);
			}
		}
		else if (task->isArchived()) {
			
			removed = m_taskManager->removeTask(taskId);
			if (!removed) {
				addLogEntry(tr("Task \"%1\" is currently running and cannot be removed. Please try again later.").arg(task->getName()), LogType::Warning);
			}
		}
		else {
			if (m_taskRepository && !m_pendingSoftDeleteTaskIds.contains(taskId)) {
				m_pendingSoftDeleteTaskIds.append(taskId);
			}
			removed = m_taskManager->removeTask(taskId);
			if (removed) {
				startDbRetryTimer();
			}
			else {
				
				m_pendingSoftDeleteTaskIds.removeAll(taskId);
				addLogEntry(tr("Task \"%1\" is currently running and cannot be removed. Please try again later.").arg(task->getName()), LogType::Warning);
			}
		}

		
		m_taskTree->blockSignals(false);

		if (!removed) {
			
			
			m_taskTree->setCurrentItem(item);
			updateButtonStates();
			return;
		}

		m_selectedTaskIds.clear();

		if (m_progressView) {
			m_progressView->clear();
		}
		m_lastDisplayedTaskId.clear();
		
		emit taskSelected(QString());

		emit taskRemovedByUser(taskName);
	}
}

void TaskListPanel::updateTaskItem(const QString& taskId)
{
	QTreeWidgetItem* item = findTaskItem(taskId);
	if (!item) return;

	auto task = m_taskManager->getTask(taskId);
	if (!task) return;

	
	item->setText(ColStatus, Task::statusToString(task->getStatus()));

	
	updateTaskItemStyle(item, task);

	Task::Status status = task->getStatus();

	if (status == Task::Status::Completed) {
		
		m_taskTree->removeItemWidget(item, ColProgressOrFileInfo);

		int totalFileCount = 0;
		qint64 totalSize = 0;
		QList<SubTaskProgress> subTasks = task->getSubTasks();
		for (const SubTaskProgress& st : subTasks) {
			totalFileCount += st.completedFileCount;
			totalSize += st.completedTotalSize;
		}

		setFileInfoData(item, ColProgressOrFileInfo, totalFileCount, totalSize, task->hasFileDetails());
	}
	else {
		QProgressBar* progressBar = qobject_cast<QProgressBar*>(m_taskTree->itemWidget(item, ColProgressOrFileInfo));
		if (!progressBar) {
			
			item->setText(ColProgressOrFileInfo, "");
			item->setData(ColProgressOrFileInfo, FileCountRole, QVariant());
			item->setData(ColProgressOrFileInfo, FileSizeValueRole, QVariant());
			item->setData(ColProgressOrFileInfo, FileSizeUnitRole, QVariant());
			progressBar = new QProgressBar();
			progressBar->setRange(0, 1000);
			progressBar->setValue(qBound(0, static_cast<int>(task->getProgress() * 10), 1000));
			progressBar->setTextVisible(true);
			m_taskTree->setItemWidget(item, ColProgressOrFileInfo, progressBar);
		}
		if (status == Task::Status::Failed) {
			progressBar->setStyleSheet("QProgressBar::chunk { background-color: #f14c4c; border-radius: 2px; }");
		}
		else if (status == Task::Status::Paused) {
			progressBar->setStyleSheet("QProgressBar::chunk { background-color: #e8a855; border-radius: 2px; }");
		}
		else {
			progressBar->setStyleSheet("QProgressBar::chunk { background-color: #e8a855; border-radius: 2px; }");
		}
	}
}

QTreeWidgetItem* TaskListPanel::findTaskItem(const QString& taskId)
{
	
	auto it = m_taskItemCache.find(taskId);
	if (it != m_taskItemCache.end()) {
		return it.value();
	}
	
	for (int i = 0; i < m_taskTree->topLevelItemCount(); ++i) {
		QTreeWidgetItem* item = m_taskTree->topLevelItem(i);
		if (item->data(0, Qt::UserRole).toString() == taskId) {
			m_taskItemCache.insert(taskId, item);
			return item;
		}
	}
	return nullptr;
}

bool TaskListPanel::eventFilter(QObject* watched, QEvent* event)
{
	
	if (watched == m_hardDeleteDlg && watched != nullptr && event->type() == QEvent::KeyPress) {
		auto* keyEvent = static_cast<QKeyEvent*>(event);
		if (keyEvent->key() == Qt::Key_Escape) {
			return true;
		}
	}

	if (watched == m_taskTree && event->type() == QEvent::Resize) {
		updateTreeColumnWidths();
	}

	if (watched == m_splitter && event->type() == QEvent::Resize) {
		QTimer::singleShot(0, this, [this]() {
			if (!m_splitter) return;
			int totalWidth = m_splitter->width();
			if (totalWidth <= 0) return;
			int leftWidth = totalWidth * 100 / 196;
			int rightWidth = totalWidth - leftWidth;
			m_splitter->setSizes({ leftWidth, rightWidth });
			});
	}

	
	
	if (m_archiveTree && watched == m_archiveTree->viewport()) {
		if (event->type() == QEvent::MouseButtonPress) {
			QMouseEvent* me = static_cast<QMouseEvent*>(event);
			m_archivePendingDeselectItem = nullptr;
			if (me->button() == Qt::LeftButton && !(me->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier))) {
				QTreeWidgetItem* item = m_archiveTree->itemAt(me->pos());
				if (item) {
					QList<QTreeWidgetItem*> selected = m_archiveTree->selectedItems();
					if (selected.size() == 1 && selected.first() == item) {
						
						m_archivePendingDeselectItem = item;
					}
				}
			}
		}
		else if (event->type() == QEvent::MouseButtonRelease) {
			QMouseEvent* me = static_cast<QMouseEvent*>(event);
			if (me->button() == Qt::LeftButton && m_archivePendingDeselectItem) {
				QTreeWidgetItem* releasedItem = m_archiveTree->itemAt(me->pos());
				
				if (releasedItem == m_archivePendingDeselectItem) {
					m_archiveTree->clearSelection();
					m_lastDisplayedTaskId.clear();
					if (m_progressView) {
						m_progressView->clear();
					}
					m_selectedTaskIds.clear();
					updateButtonStates();
					m_archivePendingDeselectItem = nullptr;
					return true;
				}
				m_archivePendingDeselectItem = nullptr;
			}
		}
		else if (event->type() == QEvent::MouseMove) {
			
			if (m_archivePendingDeselectItem) {
				m_archivePendingDeselectItem = nullptr;
			}
		}
	}

	
	if (event->type() == QEvent::ToolTip) {
		QTreeWidget* tree = nullptr;
		if (watched == m_taskTree->viewport()) {
			tree = m_taskTree;
		}
		else if (m_archiveTree && watched == m_archiveTree->viewport()) {
			tree = m_archiveTree;
		}
		if (tree) {
			QHelpEvent* helpEvent = static_cast<QHelpEvent*>(event);
			QTreeWidgetItem* item = tree->itemAt(helpEvent->pos());
			int column = tree->columnAt(helpEvent->pos().x());
			if (item) {
				QString text = item->text(column);
				QString toolTip = item->toolTip(column);
				QString displayText = toolTip.isEmpty() ? text : toolTip;
				if (!displayText.isEmpty() && displayText != "-") {
					QFontMetrics fm(item->font(column));
					int colWidth = tree->columnWidth(column);
					int indent = 0;
					if (item->parent()) {
						indent = tree->indentation() * 2;
					}
					else if (tree->rootIsDecorated()) {
						indent = tree->indentation();
					}
					int availableWidth = colWidth - indent - 8;
					if (fm.horizontalAdvance(text) > availableWidth) {
						QToolTip::showText(helpEvent->globalPos(), displayText, tree);
					}
					else {
						QToolTip::hideText();
					}
				}
				else {
					QToolTip::hideText();
				}
				return true;
			}
			else {
				QToolTip::hideText();
				return true;
			}
		}
	}

	return QWidget::eventFilter(watched, event);
}

void TaskListPanel::showEvent(QShowEvent* event)
{
	QWidget::showEvent(event);

	QTimer::singleShot(100, this, [this]() {
		if (m_splitter) {
			int totalWidth = m_splitter->width();
			if (totalWidth > 0) {
				int leftWidth = totalWidth * 100 / 196;
				int rightWidth = totalWidth - leftWidth;
				m_splitter->setSizes({ leftWidth, rightWidth });
			}
		}
		updateTreeColumnWidths();
		});
}

void TaskListPanel::resizeEvent(QResizeEvent* event)
{
	QWidget::resizeEvent(event);

	if (m_splitter) {
		int totalWidth = m_splitter->width();
		if (totalWidth > 0) {
			int leftWidth = totalWidth * 100 / 196;
			int rightWidth = totalWidth - leftWidth;
			m_splitter->setSizes({ leftWidth, rightWidth });
		}
	}

	updateTreeColumnWidths();

	if (m_progressView) {
		m_progressView->refreshColumnWidths();
	}
}

void TaskListPanel::updateTreeColumnWidths()
{

	int totalWidth = m_taskTree->viewport()->width();
	if (totalWidth <= 0) {
		totalWidth = m_taskTree->width() - 2;
	}
	if (totalWidth <= 0) {
		totalWidth = this->width() / 2 - 10;
	}
	if (totalWidth <= 0) return;

	
	int col0Width = static_cast<int>(totalWidth * 0.08);  
	int col1Width = static_cast<int>(totalWidth * 0.14);  
	int col2Width = static_cast<int>(totalWidth * 0.14);  
	int col3Width = static_cast<int>(totalWidth * 0.08);  
	int col4Width = static_cast<int>(totalWidth * 0.20);  
	int col5Width = static_cast<int>(totalWidth * 0.14);  
	int col6Width = static_cast<int>(totalWidth * 0.14);  

	m_taskTree->header()->resizeSection(ColNo, col0Width);
	m_taskTree->header()->resizeSection(ColCreateTime, col1Width);
	m_taskTree->header()->resizeSection(ColTaskName, col2Width);
	m_taskTree->header()->resizeSection(ColStatus, col3Width);
	m_taskTree->header()->resizeSection(ColProgressOrFileInfo, col4Width);
	m_taskTree->header()->resizeSection(ColStartTime, col5Width);
	m_taskTree->header()->resizeSection(ColEndTimeOrEstEnd, col6Width);
	

	
	if (m_archiveTree) {
		int archiveWidth = m_archiveTree->viewport()->width();
		if (archiveWidth <= 0) archiveWidth = m_archiveTree->width() - 2;
		if (archiveWidth <= 0) archiveWidth = totalWidth; 
		if (archiveWidth > 0) {
			m_archiveTree->header()->resizeSection(ColNo, static_cast<int>(archiveWidth * 0.08));
			m_archiveTree->header()->resizeSection(ColCreateTime, static_cast<int>(archiveWidth * 0.14));
			m_archiveTree->header()->resizeSection(ColTaskName, static_cast<int>(archiveWidth * 0.14));
			m_archiveTree->header()->resizeSection(ColStatus, static_cast<int>(archiveWidth * 0.08));
			m_archiveTree->header()->resizeSection(ColProgressOrFileInfo, static_cast<int>(archiveWidth * 0.20));
			m_archiveTree->header()->resizeSection(ColStartTime, static_cast<int>(archiveWidth * 0.14));
			m_archiveTree->header()->resizeSection(ColEndTimeOrEstEnd, static_cast<int>(archiveWidth * 0.14));
		}
	}
}

void TaskListPanel::refreshColumnWidths()
{
	updateTreeColumnWidths();

	if (m_progressView) {
		m_progressView->refreshColumnWidths();
	}
}

void TaskListPanel::updateTaskItemStyle(QTreeWidgetItem* item, const std::shared_ptr<Task>& task)
{
	if (!item || !task) return;

	
	QColor baseColor("#cccccc");
	item->setForeground(ColNo, QBrush(baseColor));
	item->setForeground(ColCreateTime, QBrush(baseColor));
	item->setForeground(ColTaskName, QBrush(baseColor));
	
	item->setForeground(ColStartTime, QBrush(baseColor));
	item->setForeground(ColEndTimeOrEstEnd, QBrush(baseColor));
	item->setForeground(ColDuration, QBrush(baseColor));

	
	
	QColor statusColor;
	switch (task->getStatus()) {
	case Task::Status::Pending:
		statusColor = QColor("#569cd6");  
		break;
	case Task::Status::Scanning:
		statusColor = QColor("#4ec9b0");  
		break;
	case Task::Status::Running:
		statusColor = QColor("#e8a855");  
		break;
	case Task::Status::Paused:
		statusColor = QColor("#dcdcaa");  
		break;
	case Task::Status::Completed:
		statusColor = QColor("#73c991");  
		break;
	case Task::Status::Failed:
		statusColor = QColor("#f14c4c");  
		break;
	case Task::Status::Waiting:
		statusColor = QColor("#ce9178");  
		break;
	default:
		statusColor = baseColor;
		break;
	}
	item->setForeground(ColStatus, QBrush(statusColor));
}

void TaskListPanel::onTimeColumnRefreshTimer()
{
	if (m_shuttingDown || !m_taskManager) {
		m_timeColumnRefreshTimer->stop();
		return;
	}

	bool anyActive = false;
	const int count = m_taskTree->topLevelItemCount();
	for (int i = 0; i < count; ++i) {
		QTreeWidgetItem* parentItem = m_taskTree->topLevelItem(i);
		if (!parentItem) continue;

		QString taskId = parentItem->data(0, Qt::UserRole).toString();
		auto task = m_taskManager->getTask(taskId);
		if (!task) continue;

		Task::Status st = task->getStatus();
		if (st != Task::Status::Running && st != Task::Status::Scanning &&
			st != Task::Status::Paused) {
			continue;
		}
		anyActive = true;

		
		
		
		
		task->aggregateSubTaskTiming();

		updateTaskTimeColumns(parentItem, task);

		
		QList<SubTaskProgress> subTasks = task->getSubTasks();
		for (int c = 0; c < parentItem->childCount(); ++c) {
			QTreeWidgetItem* childItem = parentItem->child(c);
			QString subTaskType = childItem->data(0, Qt::UserRole + 1).toString();
			if (subTaskType == "parent" || subTaskType.isEmpty()) continue;
			int destIndex = subTaskType.toInt();
			if (destIndex >= 0 && destIndex < subTasks.size()) {
				updateSubTaskTimeColumns(childItem, subTasks[destIndex]);
			}
		}
	}

	
	if (!anyActive) {
		m_timeColumnRefreshTimer->stop();
	}
}

void TaskListPanel::updateTaskTimeColumns(QTreeWidgetItem* item, const std::shared_ptr<Task>& task)
{
	if (!item || !task) return;

	TaskTimeInfo timeInfo = task->getTimeInfo();
	Task::Status status = task->getStatus();

	
	const QString timeFormat = "yyyy-MM-dd HH:mm:ss";

	if (status == Task::Status::Pending || status == Task::Status::Waiting) {
		item->setText(ColStartTime, "-");
		item->setText(ColEndTimeOrEstEnd, "-");
		item->setText(ColDuration, "-");
		return;
	}

	
	if (timeInfo.hasStarted()) {
		item->setText(ColStartTime, timeInfo.startTime.toString(timeFormat));
	}
	else {
		item->setText(ColStartTime, "-");
	}

	
	bool hasEnded = (status == Task::Status::Completed ||
		status == Task::Status::Failed);

	if (hasEnded) {
		
		if (timeInfo.hasEnded()) {
			item->setText(ColEndTimeOrEstEnd, timeInfo.endTime.toString(timeFormat));
		}
		else {
			item->setText(ColEndTimeOrEstEnd, "-");
		}
		item->setText(ColDuration, timeInfo.getActualDurationString());
	}
	else {
		
		const QDateTime now = QDateTime::currentDateTime();

		
		
		if (timeInfo.currentSpeedMBps > 0 && timeInfo.estimatedEndTime.isValid()
			&& timeInfo.estimatedEndTime >= now) {
			item->setText(ColEndTimeOrEstEnd, timeInfo.estimatedEndTime.toString(timeFormat));
		}
		else {
			item->setText(ColEndTimeOrEstEnd, "-");
		}

		
		
		
		if (timeInfo.hasStarted()) {
			const qint64 elapsedMs = timeInfo.startTime.msecsTo(now);
			qint64 displayMs = elapsedMs;
			if (timeInfo.estimatedEndTime.isValid()) {
				displayMs = qMax(timeInfo.startTime.msecsTo(timeInfo.estimatedEndTime), elapsedMs);
			}
			item->setText(ColDuration, displayMs > 0
				? QString("~%1").arg(timeInfo.formatDuration(displayMs)) : "-");
		}
		else {
			item->setText(ColDuration, "-");
		}
	}
}

void TaskListPanel::updateSubTaskTimeColumns(QTreeWidgetItem* item, const SubTaskProgress& subTask)
{
	if (!item) return;

	const TaskTimeInfo& timeInfo = subTask.timeInfo;

	
	const QString timeFormat = "yyyy-MM-dd HH:mm:ss";

	if (timeInfo.hasStarted()) {
		item->setText(ColStartTime, timeInfo.startTime.toString(timeFormat));
	}
	else {
		item->setText(ColStartTime, "-");
	}

	
	if (timeInfo.hasEnded()) {

		item->setText(ColEndTimeOrEstEnd, timeInfo.endTime.toString(timeFormat));
		item->setText(ColDuration, timeInfo.getActualDurationString());
	}
	else if (timeInfo.hasStarted()) {
		const QDateTime now = QDateTime::currentDateTime();

		
		if (timeInfo.currentSpeedMBps > 0 && timeInfo.estimatedEndTime.isValid()
			&& timeInfo.estimatedEndTime >= now) {
			item->setText(ColEndTimeOrEstEnd, timeInfo.estimatedEndTime.toString(timeFormat));
		}
		else {
			item->setText(ColEndTimeOrEstEnd, "-");
		}

		
		
		const qint64 elapsedMs = timeInfo.startTime.msecsTo(now);
		qint64 displayMs = elapsedMs;
		if (timeInfo.estimatedEndTime.isValid()) {
			displayMs = qMax(timeInfo.startTime.msecsTo(timeInfo.estimatedEndTime), elapsedMs);
		}
		item->setText(ColDuration, displayMs > 0
			? QString("~%1").arg(timeInfo.formatDuration(displayMs)) : "-");
	}
	else {
		
		item->setText(ColStartTime, "-");
		item->setText(ColEndTimeOrEstEnd, "-");
		item->setText(ColDuration, "-");
	}
}

void TaskListPanel::updateAllTaskNumbers()
{
	
	int pageOffset = m_currentPage * m_tasksPerPage;
	int totalTasks = m_taskTree->topLevelItemCount();

	for (int i = 0; i < totalTasks; ++i) {
		QTreeWidgetItem* parentItem = m_taskTree->topLevelItem(i);
		if (!parentItem) continue;

		int taskNo = pageOffset + i + 1;
		parentItem->setText(ColNo, QString::number(taskNo));

		for (int j = 0; j < parentItem->childCount(); ++j) {
			QTreeWidgetItem* childItem = parentItem->child(j);
			if (childItem) {
				childItem->setText(ColNo, QString("%1.%2").arg(taskNo).arg(j + 1));
			}
		}
	}
}

void TaskListPanel::clearItemSelectionBackground()
{
	
	for (const QString& id : m_selectedTaskIds) {
		QTreeWidgetItem* parentItem = findTaskItem(id);
		if (!parentItem) continue;

		for (int col = 0; col < COLUMN_COUNT; ++col) {
			parentItem->setData(col, SelectionColorRole, QVariant());
			parentItem->setData(col, SubTaskSelectedRole, QVariant());
		}

		for (int j = 0; j < parentItem->childCount(); ++j) {
			QTreeWidgetItem* childItem = parentItem->child(j);
			if (childItem) {
				for (int col = 0; col < COLUMN_COUNT; ++col) {
					childItem->setData(col, SelectionColorRole, QVariant());
					childItem->setData(col, SubTaskSelectedRole, QVariant());
				}
			}
		}
	}

	
	if (m_previousSelectedItem) {
		for (int col = 0; col < COLUMN_COUNT; ++col) {
			m_previousSelectedItem->setData(col, SelectionColorRole, QVariant());
			m_previousSelectedItem->setData(col, SubTaskSelectedRole, QVariant());
		}
	}

	m_previousSelectedItem = nullptr;
	
}

void TaskListPanel::setItemSelectionBackground(QTreeWidgetItem* item, bool isParent)
{
	if (!item) return;

	if (isParent) {
		QColor selectionColor("#4a2d72");
		for (int col = 0; col < COLUMN_COUNT; ++col) {
			item->setData(col, SelectionColorRole, selectionColor);
		}
	}
	else {
		
		for (int col = 0; col < COLUMN_COUNT; ++col) {
			item->setData(col, SubTaskSelectedRole, true);
		}
	}

	m_previousSelectedItem = item;
	
}

QList<QTreeWidgetItem*> TaskListPanel::getSelectedParentItems() const
{
	QList<QTreeWidgetItem*> parentItems;

	for (const QString& taskId : m_selectedTaskIds) {
		QTreeWidgetItem* item = const_cast<TaskListPanel*>(this)->findTaskItem(taskId);
		if (item) {
			parentItems.append(item);
		}
	}

	return parentItems;
}

bool TaskListPanel::isMultiSelectionMode() const
{
	return m_selectedTaskIds.size() > 1;
}

QString TaskListPanel::getTopSelectedTaskId() const
{
	if (m_selectedTaskIds.isEmpty()) {
		return QString();
	}

	QString topTaskId;
	int topIndex = INT_MAX;

	for (const QString& taskId : m_selectedTaskIds) {
		int idx = m_allTaskIds.indexOf(taskId);
		if (idx >= 0 && idx < topIndex) {
			topIndex = idx;
			topTaskId = taskId;
		}
	}

	return topTaskId;
}

void TaskListPanel::scrollToTaskItem(QTreeWidgetItem* item)
{
	if (!item || !m_taskTree) return;


	m_taskTree->scrollToItem(item, QAbstractItemView::PositionAtCenter);
}

void TaskListPanel::updateBatchButtonStates()
{
	QList<QTreeWidgetItem*> selectedParents = getSelectedParentItems();
	int selectedCount = selectedParents.size();

	if (selectedCount <= 1) {
		onItemSelectionChanged();
		return;
	}

	
	bool hasRunning = false;
	bool hasWaiting = false;
	bool hasPending = false;
	bool hasPaused = false;
	bool hasFailed = false;
	bool hasCompleted = false;
	bool hasScanning = false;
	int validCount = 0;

	for (QTreeWidgetItem* item : selectedParents) {
		QString taskId = item->data(0, Qt::UserRole).toString();
		auto task = m_taskManager->getTask(taskId);
		if (!task) continue;
		validCount++;
		switch (task->getStatus()) {
		case Task::Status::Running:   hasRunning = true; break;
		case Task::Status::Waiting:   hasWaiting = true; break;
		case Task::Status::Pending:   hasPending = true; break;
		case Task::Status::Paused:    hasPaused = true; break;
		case Task::Status::Failed:    hasFailed = true; break;
		case Task::Status::Completed: hasCompleted = true; break;
		case Task::Status::Scanning:  hasScanning = true; break;
		default: break;
		}
	}

	if (validCount == 0) {
		m_startBtn->setEnabled(false);
		m_removeBtn->setEnabled(false);
		return;
	}

	
	
	
	
	bool hasActiveTask = hasRunning || hasWaiting;
	bool hasStartableTask = hasPending || hasPaused || hasFailed || hasScanning;
	bool canStartOrPause = hasActiveTask || hasStartableTask;

	
	bool canRemove = hasPending || hasPaused || hasCompleted || hasFailed || hasWaiting;

	m_startBtn->setEnabled(canStartOrPause);
	m_removeBtn->setEnabled(canRemove);

	
	if (hasActiveTask) {
		m_startBtn->setIcon(IconButton::createPauseIcon(18, QColor(0xff, 0xff, 0xff)));
		m_startBtn->setText(QString(QChar(0x2009)) + tr("Pause"));
		m_startBtn->setToolTip(tr("Pause selected tasks"));
	}
	else {
		m_startBtn->setIcon(IconButton::createPlayIcon(18, QColor(0xff, 0xff, 0xff)));
		m_startBtn->setText(QString(QChar(0x2009)) + tr("Start"));
		m_startBtn->setToolTip(tr("Start selected tasks"));
	}
}

void TaskListPanel::onBatchStart()
{
	QList<QTreeWidgetItem*> selectedParents = getSelectedParentItems();
	if (selectedParents.isEmpty()) return;

	
	bool hasRunning = false;
	bool hasWaiting = false;
	for (QTreeWidgetItem* item : selectedParents) {
		QString taskId = item->data(0, Qt::UserRole).toString();
		auto task = m_taskManager->getTask(taskId);
		if (!task) continue;
		Task::Status status = task->getStatus();
		if (status == Task::Status::Running) hasRunning = true;
		if (status == Task::Status::Waiting) hasWaiting = true;
	}

	if (hasRunning || hasWaiting) {
		
		onBatchPause();
		return;
	}

	
	
	QList<QPair<int, QString>> startableTasks;
	for (QTreeWidgetItem* item : selectedParents) {
		QString taskId = item->data(0, Qt::UserRole).toString();
		auto task = m_taskManager->getTask(taskId);
		if (!task) continue;

		Task::Status status = task->getStatus();
		
		if (status == Task::Status::Running ||
			status == Task::Status::Waiting ||
			status == Task::Status::Completed) {
			continue;
		}
		
		if (status == Task::Status::Failed) {
			if (!task->validatePathsForRestart()) {
				addLogEntry(tr("Cannot restart task '%1': %2")
					.arg(task->getConfig().taskName)
					.arg(task->getRestartValidationError()), LogType::Warning);
				continue;
			}
		}
		
		int taskNo = item->text(ColNo).toInt();
		startableTasks.append(qMakePair(taskNo, taskId));
	}

	if (startableTasks.isEmpty()) return;

	
	std::sort(startableTasks.begin(), startableTasks.end(),
		[](const QPair<int, QString>& a, const QPair<int, QString>& b) {
			return a.first < b.first;
		});

	
	m_taskSnapshots.clear();
	m_batchCompletedCount = 0;
	for (const auto& pair : startableTasks) {
		auto task = m_taskManager->getTask(pair.second);
		if (task) {
			TaskSnapshot snapshot;
			snapshot.taskId = pair.second;
			snapshot.originalStatus = task->getStatus();
			m_taskSnapshots.append(snapshot);
		}
	}

	
	auto currentTask = m_taskManager->getCurrentTask();
	bool hasCurrentRunning = currentTask &&
		(currentTask->getStatus() == Task::Status::Running ||
		 currentTask->getStatus() == Task::Status::Scanning);

	if (hasCurrentRunning || !m_executionQueue.isEmpty()) {
		
		if (hasCurrentRunning) m_batchCurrentTaskId = currentTask->getId();
		for (const auto& pair : startableTasks) {
			if (!m_executionQueue.contains(pair.second)) {
				m_executionQueue.append(pair.second);
			}
		}
		m_batchExecutionActive = true;
		markQueuedTasksStatus();
	}
	else {
		
		m_executionQueue.clear();
		for (const auto& pair : startableTasks) {
			m_executionQueue.append(pair.second);
		}
		m_batchExecutionActive = true;
		processNextQueuedTask();
		markQueuedTasksStatus();
	}
}

void TaskListPanel::onBatchPause()
{
	
	QList<QTreeWidgetItem*> selectedParents = getSelectedParentItems();

	for (QTreeWidgetItem* item : selectedParents) {
		QString taskId = item->data(0, Qt::UserRole).toString();
		auto task = m_taskManager->getTask(taskId);
		if (!task) continue;

		Task::Status status = task->getStatus();
		if (status == Task::Status::Running) {
			m_taskManager->pauseTask(taskId);
		}
		else if (status == Task::Status::Scanning) {
			
			
			
			
			
			
			task->cancelScanning();
			task->setStatus(Task::Status::Pending);
			updateTaskItem(taskId);
		}
		else if (status == Task::Status::Waiting) {
			m_executionQueue.removeAll(taskId);
			task->setStatus(queuedTaskRestoreStatus(task.get()));
			updateTaskItem(taskId);
		}
	}

	if (m_executionQueue.isEmpty()) {
		m_batchExecutionActive = false;
	}
	updateButtonStates();
}

void TaskListPanel::onBatchStop()
{
	QList<QTreeWidgetItem*> selectedParents = getSelectedParentItems();

	QStringList runningOrPausedIds;
	QStringList waitingIds;
	for (QTreeWidgetItem* item : selectedParents) {
		QString taskId = item->data(0, Qt::UserRole).toString();
		auto task = m_taskManager->getTask(taskId);
		if (!task) continue;

		Task::Status status = task->getStatus();
		if (status == Task::Status::Running || status == Task::Status::Paused) {
			runningOrPausedIds.append(taskId);
		}
		else if (status == Task::Status::Waiting) {
			waitingIds.append(taskId);
		}
	}

	int totalCount = runningOrPausedIds.size() + waitingIds.size();
	if (totalCount == 0) {
		QMessageBox::information(this, tr("Batch Stop"),
			tr("No running, paused or waiting tasks selected."));
		return;
	}

	QMessageBox::StandardButton reply = QMessageBox::question(
		this,
		tr("Batch Stop"),
		tr("Are you sure you want to stop %1 task(s)?").arg(totalCount),
		QMessageBox::Yes | QMessageBox::No,
		QMessageBox::No
	);

	if (reply != QMessageBox::Yes) return;

	
	for (const QString& taskId : runningOrPausedIds) {
		m_taskManager->stopTask(taskId);
		m_executionQueue.removeAll(taskId);
	}

	
	for (const QString& taskId : waitingIds) {
		m_executionQueue.removeAll(taskId);
		auto task = m_taskManager->getTask(taskId);
		if (task) {
			task->setStatus(queuedTaskRestoreStatus(task.get()));
		}
		updateTaskItem(taskId);
	}

	if (m_executionQueue.isEmpty()) {
		m_batchExecutionActive = false;
	}
	updateButtonStates();
}

void TaskListPanel::onBatchRemove()
{
	QList<QTreeWidgetItem*> selectedParents = getSelectedParentItems();

	QStringList targetTaskIds;
	for (QTreeWidgetItem* item : selectedParents) {
		QString taskId = item->data(0, Qt::UserRole).toString();
		auto task = m_taskManager->getTask(taskId);
		if (!task) continue;

		
		Task::Status status = task->getStatus();
		if (status != Task::Status::Running && status != Task::Status::Scanning) {
			targetTaskIds.append(taskId);
		}
	}

	if (targetTaskIds.isEmpty()) {
		QMessageBox::information(this, tr("Batch Remove"),
			tr("No removable tasks selected."));
		return;
	}

	QMessageBox::StandardButton reply = QMessageBox::question(
		this,
		tr("Batch Remove"),
		tr("Are you sure you want to remove %1 task(s)?").arg(targetTaskIds.size()),
		QMessageBox::Yes | QMessageBox::No,
		QMessageBox::No
	);

	if (reply != QMessageBox::Yes) return;

	
	QStringList archiveTaskIds;
	QStringList deleteTaskIds;
	QStringList archivedOnlyIds;
	QStringList skippedPendingSaveIds;
	QStringList skippedRunningIds;
	for (const QString& taskId : targetTaskIds) {
		
		if (m_taskManager && m_taskManager->isPendingDbSave(taskId)) {
			skippedPendingSaveIds.append(taskId);
			continue;
		}
		auto task = m_taskManager->getTask(taskId);
		
		
		
		if (task && (task->getStatus() == Task::Status::Running ||
			task->getStatus() == Task::Status::Scanning)) {
			skippedRunningIds.append(taskId);
			continue;
		}
		if (task && task->getStatus() == Task::Status::Completed) {
			archiveTaskIds.append(taskId);
		}
		else if (task && task->isArchived()) {
			
			archivedOnlyIds.append(taskId);
		}
		else {
			deleteTaskIds.append(taskId);
		}
	}
	
	if (!skippedPendingSaveIds.isEmpty()) {
		addLogEntry(tr("Skipped %1 task(s) that have not been saved to database yet.").arg(skippedPendingSaveIds.size()), LogType::Warning);
		QMessageBox::information(this, tr("Batch Remove"),
			tr("%1 task(s) were skipped because they have not been saved to the database yet. Please wait for the background save to complete before removing.").arg(skippedPendingSaveIds.size()));
	}
	
	if (!skippedRunningIds.isEmpty()) {
		addLogEntry(tr("Skipped %1 task(s) that are currently running or scanning.").arg(skippedRunningIds.size()), LogType::Warning);
		QMessageBox::information(this, tr("Batch Remove"),
			tr("%1 task(s) were skipped because they are currently running or scanning. Please wait for them to finish before removing.").arg(skippedRunningIds.size()));
	}

	if (m_taskRepository && !archiveTaskIds.isEmpty()) {
		for (const QString& taskId : archiveTaskIds) {
			if (!m_pendingArchiveTaskIds.contains(taskId)) {
				m_pendingArchiveTaskIds.append(taskId);
			}
		}
	}

	if (m_taskRepository && !deleteTaskIds.isEmpty()) {
		for (const QString& taskId : deleteTaskIds) {
			if (!m_pendingSoftDeleteTaskIds.contains(taskId)) {
				m_pendingSoftDeleteTaskIds.append(taskId);
			}
		}
	}

	QStringList taskIdsToRemove = archiveTaskIds + deleteTaskIds + archivedOnlyIds;

	bool needResort = false;  
	m_batchLoading = true;
	m_previousSelectedItem = nullptr;

	
	m_taskTree->blockSignals(true);
	m_taskTree->setCurrentItem(nullptr);
	for (const QString& taskId : taskIdsToRemove) {
		m_allTaskIds.removeAll(taskId);
		m_selectedTaskIds.removeAll(taskId);
		m_savedTaskQueueTaskIds.removeAll(taskId);
		m_savedArchiveTaskIds.removeAll(taskId);
		m_executionQueue.removeAll(taskId);

		QTreeWidgetItem* item = m_taskItemCache.value(taskId, nullptr);
		if (item) {
			QTreeWidgetItem* parent = item->parent();
			if (parent) {
				parent->removeChild(item);
			}
			else {
				int index = m_taskTree->indexOfTopLevelItem(item);
				if (index >= 0) {
					m_taskTree->takeTopLevelItem(index);
				}
			}
			delete item;
			m_taskItemCache.remove(taskId);
		}

		if (!m_taskManager->removeTask(taskId)) {
			qWarning() << "TaskListPanel::onBatchRemove: Failed to remove task:" << taskId;
			auto task = m_taskManager->getTask(taskId);
			if (task) {
				if (task->getStatus() == Task::Status::Completed) {
					m_pendingArchiveTaskIds.removeAll(taskId);
				}
				else {
					m_pendingSoftDeleteTaskIds.removeAll(taskId);
				}
				
				
				m_allTaskIds.append(taskId);
				needResort = true;
				addLogEntry(tr("Task \"%1\" is currently running and cannot be removed. Please try again later.").arg(task->getName()), LogType::Warning);
			}
		}
	}
	m_taskTree->blockSignals(false);
	m_batchLoading = false;

	
	if (needResort) {
		sortTaskIdsByCreateTime();
	}
	rebuildCurrentPage();
	
	
	updateButtonStates();

	if (m_progressView) {
		m_progressView->clear();
	}
	m_lastDisplayedTaskId.clear();
	
	if (m_selectedTaskIds.isEmpty()) {
		emit taskSelected(QString());
	}

	
	if (!archiveTaskIds.isEmpty() || !deleteTaskIds.isEmpty()) {
		startDbRetryTimer();
	}

	int totalRemoved = archiveTaskIds.size() + deleteTaskIds.size() + archivedOnlyIds.size();
	if (totalRemoved > 0) {
		emit taskRemovedByUser(tr("%1 task(s)").arg(totalRemoved));
	}

	if (m_executionQueue.isEmpty()) {
		m_batchExecutionActive = false;
	}
}

void TaskListPanel::markQueuedTasksStatus()
{
	
	for (const QString& taskId : m_executionQueue) {
		auto task = m_taskManager->getTask(taskId);
		if (task && task->getStatus() != Task::Status::Waiting &&
			task->getStatus() != Task::Status::Paused) {
			task->setStatus(Task::Status::Waiting);
		}
	}
}

void TaskListPanel::restoreQueuedTasksStatus()
{
	
	
	
	for (const QString& taskId : m_allTaskIds) {
		auto task = m_taskManager->getTask(taskId);
		if (!task || task->getStatus() != Task::Status::Waiting) continue;

		task->setStatus(queuedTaskRestoreStatus(task.get()));
	}
}

void TaskListPanel::processNextQueuedTask()
{
	
	if (m_shuttingDown) return;

	if (!m_batchExecutionActive || m_executionQueue.isEmpty()) {
		m_batchExecutionActive = false;
		restoreQueuedTasksStatus();
		return;
	}

	auto currentTask = m_taskManager->getCurrentTask();
	if (currentTask && (currentTask->getStatus() == Task::Status::Running ||
		currentTask->getStatus() == Task::Status::Scanning)) {
		return;
	}

	while (!m_executionQueue.isEmpty()) {

		QString nextTaskId = m_executionQueue.takeFirst();

		auto task = m_taskManager->getTask(nextTaskId);
		if (!task) {
			continue;
		}

		Task::Status status = task->getStatus();
		Task::Status prevStatus = (status == Task::Status::Waiting)
			? task->getPreviousStatus() : status;

		
		
		
		bool canStart = (status == Task::Status::Waiting ||
			status == Task::Status::Pending ||
			status == Task::Status::Failed ||
			status == Task::Status::Scanning);
		bool canResume = (status == Task::Status::Paused ||
			(status == Task::Status::Waiting && prevStatus == Task::Status::Paused));

		if (!canStart && !canResume) {

			continue;
		}

		QTreeWidgetItem* taskItem = findTaskItem(nextTaskId);
		
		
		
		
		
		if (taskItem && !isArchiveTabSelected()) {
			m_taskTree->setCurrentItem(taskItem);
			scrollToTaskItem(taskItem);

			if (m_progressView) {
				ensureFileRecordsLoaded(task);
				m_progressView->setSubTasks(task->getSubTasks(), task->getConfig().parallelCopy);
			}
		}

		if (canResume) {
			if (status == Task::Status::Waiting && prevStatus == Task::Status::Paused) {
				task->setStatus(Task::Status::Paused);
			}
			m_taskManager->resumeTask(nextTaskId);
		}
		else {
			if (status == Task::Status::Waiting) {
				if (prevStatus == Task::Status::Failed) {
					task->setStatus(Task::Status::Failed);
				}
				else {
					task->setStatus(Task::Status::Pending);
				}
			}
			emit taskStarting(nextTaskId);
			m_taskManager->startTask(nextTaskId);
		}

		
		
		
		
		
		auto currentTask = m_taskManager->getCurrentTask();
		if (!currentTask || currentTask->getId() != nextTaskId ||
			(currentTask->getStatus() != Task::Status::Running &&
				currentTask->getStatus() != Task::Status::Scanning)) {
			qWarning() << "processNextQueuedTask: Failed to start task" << nextTaskId << ", continuing to next";
			continue;  
		}
		m_batchCurrentTaskId = nextTaskId;
		return;
	}

	m_batchCurrentTaskId.clear();
	m_batchExecutionActive = false;
	m_batchCompletedCount = 0;  
}

void TaskListPanel::setBatchLoading(bool loading)
{
	m_batchLoading = loading;

	
	if (!loading) {
		rebuildCurrentPage();
	}
}

void TaskListPanel::setTasksPerPage(int pageSize)
{
	if (pageSize > 0 && pageSize != m_tasksPerPage) {
		m_tasksPerPage = pageSize;
		
		
		const bool hadSelection = !m_selectedTaskIds.isEmpty();
		m_selectedTaskIds.clear();
		m_savedTaskQueueTaskIds.clear();
		m_savedArchiveTaskIds.clear();
		m_lastDisplayedTaskId.clear();
		if (m_progressView) m_progressView->clear();
		if (hadSelection) emit taskSelected(QString());

		rebuildCurrentPage();

		if (m_archiveLoaded) {
			m_archiveCurrentPage = 0;
			rebuildArchiveCurrentPage();
		}
		updateButtonStates();
	}
}

void TaskListPanel::setFileListPageSize(int pageSize)
{
	if (m_progressView && pageSize > 0) {
		m_progressView->setFileListPageSize(pageSize);
	}
}

void TaskListPanel::selectFirstTask()
{

	m_selectedTaskIds.clear();
	clearItemSelectionBackground();

	if (m_taskTree->topLevelItemCount() > 0) {
		QTreeWidgetItem* firstItem = m_taskTree->topLevelItem(0);
		if (firstItem) {
			QString taskId = firstItem->data(0, Qt::UserRole).toString();
			m_selectedTaskIds.append(taskId);
			m_taskTree->setCurrentItem(firstItem);
			setItemSelectionBackground(firstItem, true);
			m_taskTree->viewport()->update();

			auto task = m_taskManager->getTask(taskId);
			if (task && m_progressView) {
				Task::Status taskStatus = task->getStatus();
				bool isHistoryTask = (taskStatus == Task::Status::Completed || taskStatus == Task::Status::Failed);

				if (isHistoryTask && m_taskRepository) {
					TaskConfig config = task->getConfig();
					showFileDetailsLazy(task->getId(), config.destinationPaths, config.checksumAlgorithm, task->getResult().copiedBytes);
				}
				else {
					ensureFileRecordsLoaded(task);
					m_progressView->setSubTasks(task->getSubTasks(), task->getConfig().parallelCopy);
				}
			}

			updateButtonStates();
		}
	}
}

void TaskListPanel::setArchiveTabVisible(bool visible)
{
	if (!m_tabWidget || m_tabWidget->count() < 2) return;

	
	m_tabWidget->setTabVisible(1, visible);

	
	if (visible) {
		m_tabWidget->tabBar()->setTabButton(1, QTabBar::LeftSide, m_archiveDot);
	}
	else {
		m_tabWidget->tabBar()->setTabButton(1, QTabBar::LeftSide, nullptr);
	}

	
	if (!visible && m_tabWidget->currentIndex() == 1) {
		m_tabWidget->setCurrentIndex(0);
	}
}

void TaskListPanel::setArchivedTaskCount(int count)
{
	m_archivedTaskCount = count;

	
	bool shouldShow = m_archivedTabVisible && count > 0;
	setArchiveTabVisible(shouldShow);

	
	updateBackgroundIndicator();
}

void TaskListPanel::setArchivedTabVisible(bool visible)
{
	m_archivedTabVisible = visible;
	setArchivedTaskCount(m_archivedTaskCount);
}

void TaskListPanel::refreshArchiveList()
{
	
	QStringList savedArchiveSelectedIds;
	QList<QTreeWidgetItem*> selectedItems = m_archiveTree->selectedItems();
	for (QTreeWidgetItem* item : selectedItems) {
		QString taskId = item->data(0, Qt::UserRole).toString();
		if (!taskId.isEmpty()) {
			savedArchiveSelectedIds.append(taskId);
		}
	}
	int savedArchiveScrollPos = m_archiveTree->verticalScrollBar()->value();

	
	if (isArchiveTabSelected()) {
		m_savedArchiveTaskIds = m_selectedTaskIds;
	}

	
	int archivedCount = m_taskRepository ? m_taskRepository->getArchivedTaskCount() : 0;
	setArchivedTaskCount(archivedCount);

	if (archivedCount > 0 && m_archivedTabVisible) {
		m_archiveLoaded = true;
		m_archivePendingDeselectItem = nullptr;
		m_archiveTree->blockSignals(true);
		m_archiveTree->clear();
		m_archiveTree->blockSignals(false);

		if (m_tasksPerPage <= 0) m_tasksPerPage = 1;
		m_archiveTotalPages = (archivedCount + m_tasksPerPage - 1) / m_tasksPerPage;
		if (m_archiveCurrentPage >= m_archiveTotalPages) {
			m_archiveCurrentPage = m_archiveTotalPages - 1;
		}
		if (m_archiveCurrentPage < 0) {
			m_archiveCurrentPage = 0;
		}

		QList<TaskRecord> pageRecords = m_taskRepository->getArchivedTasksPaged(
			m_archiveCurrentPage + 1, m_tasksPerPage);

		int globalOffset = m_archiveCurrentPage * m_tasksPerPage;
		for (int i = 0; i < pageRecords.size(); ++i) {
			const TaskRecord& record = pageRecords[i];
			QTreeWidgetItem* item = new QTreeWidgetItem();
			item->setData(0, Qt::UserRole, record.id);
			item->setData(0, Qt::UserRole + 1, "parent");
			setItemColumnAlignments(item);
			item->setText(ColNo, QString::number(globalOffset + i + 1));
			item->setText(ColCreateTime, record.createdAt.isValid() ? record.createdAt.toString("yyyy-MM-dd HH:mm:ss") : "-");
			item->setText(ColTaskName, record.name);
			item->setToolTip(ColTaskName, record.name);
			item->setText(ColStatus, Task::statusToString(record.status));
			setFileInfoData(item, ColProgressOrFileInfo, record.totalFiles, record.totalBytes, record.hasFileDetails);
			const QString timeFormat = "yyyy-MM-dd HH:mm:ss";
			item->setText(ColStartTime, record.startedAt.isValid() ? record.startedAt.toString(timeFormat) : "-");
			item->setText(ColEndTimeOrEstEnd, record.completedAt.isValid() ? record.completedAt.toString(timeFormat) : "-");
			if (record.startedAt.isValid() && record.completedAt.isValid()) {
				qint64 durationMs = record.startedAt.msecsTo(record.completedAt);
				int hours = durationMs / 3600000;
				int minutes = (durationMs % 3600000) / 60000;
				int seconds = (durationMs % 60000) / 1000;
				item->setText(ColDuration, hours > 0
					? QString("%1:%2:%3").arg(hours, 2, 10, QChar('0')).arg(minutes, 2, 10, QChar('0')).arg(seconds, 2, 10, QChar('0'))
					: QString("%1:%2").arg(minutes, 2, 10, QChar('0')).arg(seconds, 2, 10, QChar('0')));
			}
			else {
				item->setText(ColDuration, "-");
			}
			QColor historyColor("#808080");
			QFont parentFont;
			parentFont.setPointSize(10);
			parentFont.setBold(true);
			for (int col = 0; col < COLUMN_COUNT; ++col) {
				item->setForeground(col, QBrush(historyColor));
				item->setFont(col, parentFont);
			}
			m_archiveTree->addTopLevelItem(item);
		}

		
		
		if (!m_savedArchiveTaskIds.isEmpty()) {
			QColor archiveSelColor("#3a3a3a");
			m_archiveTree->blockSignals(true);
			QTreeWidgetItem* firstSelectedItem = nullptr;
			
			
			
			QStringList restoredIds;
			for (int i = 0; i < m_archiveTree->topLevelItemCount(); ++i) {
				QTreeWidgetItem* item = m_archiveTree->topLevelItem(i);
				if (m_savedArchiveTaskIds.contains(item->data(0, Qt::UserRole).toString())) {
					item->setSelected(true);
					restoredIds.append(item->data(0, Qt::UserRole).toString());
					int colCount = m_archiveTree->columnCount();
					for (int col = 0; col < colCount; ++col) {
						item->setData(col, SelectionColorRole, archiveSelColor);
					}
					if (!firstSelectedItem) firstSelectedItem = item;
				}
			}
			m_archiveTree->blockSignals(false);
			m_archiveTree->viewport()->update();

			
			if (isArchiveTabSelected()) {
				m_selectedTaskIds = restoredIds;
				if (restoredIds.size() != 1 && m_progressView) {
					m_progressView->clear();
				}
				updateButtonStates();
			}

			
			if (firstSelectedItem) {
				m_archiveTree->scrollToItem(firstSelectedItem, QTreeWidget::EnsureVisible);
			}
		}
		else {
			
			m_archiveTree->verticalScrollBar()->setValue(savedArchiveScrollPos);
		}

		updateArchivePaginationWidget();
	}
	else if (archivedCount > 0) {
		
		m_archiveLoaded = false;
	}
	else {
		m_archivePendingDeselectItem = nullptr;
		m_archiveTree->blockSignals(true);
		m_archiveTree->clear();
		m_archiveTree->blockSignals(false);
		m_archiveLoaded = false;
	}
}

bool TaskListPanel::isArchiveTabSelected() const
{
	return m_tabWidget && m_tabWidget->currentIndex() == 1;
}

bool TaskListPanel::hasVisibleTasks(bool archiveTab) const
{
	if (archiveTab) {
		
		
		
		return (m_archiveTree && m_archiveTree->topLevelItemCount() > 0) || m_archivedTaskCount > 0;
	}
	return m_taskTree && m_taskTree->topLevelItemCount() > 0;
}

void TaskListPanel::onTabChanged(int index)
{
	if (index < 0 || !m_tabWidget || index >= m_tabWidget->count()) return;
	
	if (index == 1 && !m_archivedTabVisible) return;

	if (index == 1 && !m_archiveLoaded && m_archivedTaskCount > 0) {
		loadArchiveTasks();
		emit archiveTabClicked();
	}

	if (index == 1 && m_archiveTree) {
		QTimer::singleShot(0, this, [this]() { updateTreeColumnWidths(); });
	}

	
	const bool leavingWorkspaceSelection = (m_previousTabIndex == 0 && !m_selectedTaskIds.isEmpty());

	
	if (m_previousTabIndex == 0) {
		m_savedTaskQueueTaskIds = m_selectedTaskIds;
	}
	else {
		m_savedArchiveTaskIds = m_selectedTaskIds;
	}

	
	
	
	
	
	
	clearItemSelectionBackground();
	m_selectedTaskIds.clear();
	m_taskTree->blockSignals(true);
	m_taskTree->clearSelection();
	m_taskTree->setCurrentItem(nullptr);
	m_taskTree->blockSignals(false);
	if (m_archiveTree) {
		m_archiveTree->blockSignals(true);
		m_archiveTree->clearSelection();
		m_archiveTree->setCurrentItem(nullptr);
		m_archiveTree->blockSignals(false);
	}
	m_taskTree->viewport()->update();
	m_lastDisplayedTaskId.clear();

	
	if (m_progressView) {
		m_progressView->clearFileSelection();
	}

	m_previousTabIndex = index;

	
	QStringList& savedIds = (index == 0) ? m_savedTaskQueueTaskIds : m_savedArchiveTaskIds;

	if (!savedIds.isEmpty()) {
		if (index == 0) {
			
			
			
			QStringList restoredIds;
			QTreeWidgetItem* lastRestoredItem = nullptr;
			m_taskTree->blockSignals(true);
			for (const QString& taskId : savedIds) {
				QTreeWidgetItem* item = findTaskItem(taskId);
				if (item) {
					item->setSelected(true);
					setItemSelectionBackground(item, true);
					restoredIds.append(taskId);
					lastRestoredItem = item;
				}
			}
			
			
			
			if (lastRestoredItem) {
				m_taskTree->setCurrentItem(lastRestoredItem);
			}
			m_taskTree->blockSignals(false);
			m_taskTree->viewport()->update();
			m_selectedTaskIds = restoredIds;

			
			
			if (restoredIds.size() == 1) {
				QString lastId = restoredIds.last();
				m_progressView->setArchiveMode(false);
				auto task = m_taskManager ? m_taskManager->getTask(lastId) : nullptr;
				if (task && m_progressView) {
					Task::Status status = task->getStatus();
					bool isRunningTask = (status == Task::Status::Running || status == Task::Status::Paused);
					if (!isRunningTask && m_taskRepository) {
						TaskConfig config = task->getConfig();
						qint64 totalBytes = task->getResult().copiedBytes;
						if (totalBytes <= 0) totalBytes = task->getResult().totalBytes;
						showFileDetailsLazy(task->getId(), config.destinationPaths, config.checksumAlgorithm, totalBytes);
						if (status == Task::Status::Completed || status == Task::Status::Failed) {
							TaskResult result = task->getResult();
							qint64 workDurationMs = task->getTimeInfo().actualDurationMs;
							m_progressView->setCompletionSummary(
								result.totalFiles, result.successFiles, result.failedFiles,
								result.copiedBytes, result.totalBytes > 0 ? result.totalBytes : totalBytes,
								result.startTime, result.endTime, -1, workDurationMs, result.avgSpeedMBps);
						}
					}
					else if (isRunningTask) {
						m_progressView->setSubTasks(task->getSubTasks(), task->getConfig().parallelCopy);
					}
					m_lastDisplayedTaskId = lastId;
				}
				else if (m_progressView) {
					
					m_progressView->clear();
				}
			}
			else {
				if (m_progressView) m_progressView->clear();
			}
		}
		else {
			
			
			
			QStringList restoredIds;
			m_archiveTree->blockSignals(true);
			for (const QString& taskId : savedIds) {
				for (int i = 0; i < m_archiveTree->topLevelItemCount(); ++i) {
					QTreeWidgetItem* item = m_archiveTree->topLevelItem(i);
					if (item && item->data(0, Qt::UserRole).toString() == taskId) {
						item->setSelected(true);
						restoredIds.append(taskId);
						break;
					}
				}
			}
			m_archiveTree->blockSignals(false);
			m_archiveTree->viewport()->update();

			m_selectedTaskIds = restoredIds;

			
			
			if (restoredIds.size() == 1) {
				QString lastId = restoredIds.last();
				if (m_progressView && m_taskRepository) {
					TaskRecord record = m_taskRepository->getTaskById(lastId);
					if (!record.id.isEmpty()) {
						QStringList destPaths = record.destinationPaths;
						if (destPaths.isEmpty()) {
							int fileCount = m_taskRepository->getPrimaryFileRecordCount(lastId);
							if (fileCount > 0) destPaths = QStringList{ QString() };
						}
						if (!destPaths.isEmpty()) {
							m_progressView->setArchiveMode(true);
							QMap<QString, SubTaskTimeRecord> archiveSubTaskTimeRecords = m_taskRepository->getSubTaskTimeRecords(lastId);
							QList<SubTaskTimeRecord> archiveSubTaskTimes;
							for (int i = 0; i < destPaths.size(); ++i) {
								QString subId = QString::number(i);
								if (archiveSubTaskTimeRecords.contains(subId)) {
									archiveSubTaskTimes.append(archiveSubTaskTimeRecords[subId]);
								}
								else {
									SubTaskTimeRecord rec;
									rec.subTaskId = subId;
									archiveSubTaskTimes.append(rec);
								}
							}
							showFileDetailsLazy(lastId, destPaths, record.checksumAlgorithm, record.totalBytes, archiveSubTaskTimes);
							if (record.status == Task::Status::Completed || record.status == Task::Status::Failed || record.isArchived) {
								qint64 totalDurationMs = 0;
								if (record.copyDurationMs > 0) {
									totalDurationMs = record.copyDurationMs;
								}
								else {
									QDateTime earliestStart, latestEnd;
									for (const auto& rec : archiveSubTaskTimes) {
										if (rec.startTime.isValid() && (!earliestStart.isValid() || rec.startTime < earliestStart))
											earliestStart = rec.startTime;
										if (rec.endTime.isValid() && (!latestEnd.isValid() || rec.endTime > latestEnd))
											latestEnd = rec.endTime;
									}
									if (earliestStart.isValid() && latestEnd.isValid()) {
										totalDurationMs = earliestStart.msecsTo(latestEnd);
									}
									else {
										for (const auto& rec : archiveSubTaskTimes) totalDurationMs += rec.durationMs;
									}
								}
								m_progressView->setCompletionSummary(
									record.totalFiles, record.successFiles, record.failedFiles,
									record.copiedBytes, record.totalBytes,
									record.startedAt, record.completedAt, -1, totalDurationMs, record.avgSpeedMBps);
							}
							m_lastDisplayedTaskId = lastId;
						}
						else {
							
							m_progressView->clear();
						}
					}
					else {
						
						m_progressView->clear();
					}
				}
			}
			else {
				if (m_progressView) m_progressView->clear();
			}
		}
	}
	else {
		if (m_progressView) m_progressView->clear();
	}

	updateButtonStates();

	
	
	
	
	if (index == 0 && m_selectedTaskIds.size() == 1) {
		emit taskSelected(m_selectedTaskIds.first());
	}
	else if (leavingWorkspaceSelection) {
		emit taskSelected(QString());
	}
}

void TaskListPanel::loadArchiveTasks()
{
	if (!m_taskRepository || m_archiveLoaded) return;

	int archivedCount = m_taskRepository->getArchivedTaskCount();
	
	setArchivedTaskCount(archivedCount);

	if (archivedCount <= 0) {
		m_archiveLoaded = false;  
		m_archivePageInfoLabel->setText(tr("No archived tasks"));
		return;
	}

	m_archiveLoaded = true;  

	if (m_tasksPerPage <= 0) m_tasksPerPage = 1;
	m_archiveTotalPages = (archivedCount + m_tasksPerPage - 1) / m_tasksPerPage;
	m_archiveCurrentPage = 0;

	
	QList<TaskRecord> pageRecords = m_taskRepository->getArchivedTasksPaged(1, m_tasksPerPage);

	for (int i = 0; i < pageRecords.size(); ++i) {
		const TaskRecord& record = pageRecords[i];

		QTreeWidgetItem* item = new QTreeWidgetItem();
		item->setData(0, Qt::UserRole, record.id);
		item->setData(0, Qt::UserRole + 1, "parent");
		setItemColumnAlignments(item);
		item->setText(ColNo, QString::number(i + 1));

		if (record.createdAt.isValid()) {
			item->setText(ColCreateTime, record.createdAt.toString("yyyy-MM-dd HH:mm:ss"));
		}
		else {
			item->setText(ColCreateTime, "-");
		}

		item->setText(ColTaskName, record.name);
		item->setToolTip(ColTaskName, record.name);
		item->setText(ColStatus, Task::statusToString(record.status));
		setFileInfoData(item, ColProgressOrFileInfo, record.totalFiles, record.totalBytes, record.hasFileDetails);

		const QString timeFormat = "yyyy-MM-dd HH:mm:ss";
		item->setText(ColStartTime, record.startedAt.isValid() ? record.startedAt.toString(timeFormat) : "-");
		item->setText(ColEndTimeOrEstEnd, record.completedAt.isValid() ? record.completedAt.toString(timeFormat) : "-");

		if (record.startedAt.isValid() && record.completedAt.isValid()) {
			qint64 durationMs = record.startedAt.msecsTo(record.completedAt);
			int hours = durationMs / 3600000;
			int minutes = (durationMs % 3600000) / 60000;
			int seconds = (durationMs % 60000) / 1000;
			if (hours > 0) {
				item->setText(ColDuration, QString("%1:%2:%3")
					.arg(hours, 2, 10, QChar('0'))
					.arg(minutes, 2, 10, QChar('0'))
					.arg(seconds, 2, 10, QChar('0')));
			}
			else {
				item->setText(ColDuration, QString("%1:%2")
					.arg(minutes, 2, 10, QChar('0'))
					.arg(seconds, 2, 10, QChar('0')));
			}
		}
		else {
			item->setText(ColDuration, "-");
		}

		QColor historyColor("#808080");
		QFont parentFont;
		parentFont.setPointSize(10);
		parentFont.setBold(true);
		for (int col = 0; col < COLUMN_COUNT; ++col) {
			item->setForeground(col, QBrush(historyColor));
			item->setFont(col, parentFont);
		}

		m_archiveTree->addTopLevelItem(item);
	}

	updateArchivePaginationWidget();

	
	QTimer::singleShot(50, this, [this]() { updateTreeColumnWidths(); });
}

void TaskListPanel::updatePaginationWidget()
{
	
	int totalTasks = m_allTaskIds.size();
	m_totalTaskCount = totalTasks;
	if (m_tasksPerPage <= 0) m_tasksPerPage = 1;
	m_totalPages = (totalTasks + m_tasksPerPage - 1) / m_tasksPerPage;
	if (m_totalPages < 1) m_totalPages = 1;

	if (m_currentPage >= m_totalPages) {
		m_currentPage = m_totalPages - 1;
	}
	if (m_currentPage < 0) {
		m_currentPage = 0;
	}

	bool showPagination = (totalTasks > m_tasksPerPage);

	int startItem = m_currentPage * m_tasksPerPage + 1;
	int endItem = qMin((m_currentPage + 1) * m_tasksPerPage, totalTasks);
	
	
	if (totalTasks <= 0) {
		m_paginationBar->setInfoText(tr("No tasks"));
	}
	else {
		m_paginationBar->setInfoText(tr("%1-%2 / %3 tasks").arg(startItem).arg(endItem).arg(totalTasks));
	}

	if (!showPagination) {
		m_paginationBar->updateState(0, 1);
		return;
	}

	m_paginationBar->updateState(m_currentPage, m_totalPages);
}

void TaskListPanel::goToPage(int page)
{
	if (page < 0 || page >= m_totalPages || page == m_currentPage) return;
	
	const bool hadSelection = !m_selectedTaskIds.isEmpty();
	m_selectedTaskIds.clear();
	m_savedTaskQueueTaskIds.clear();
	m_lastDisplayedTaskId.clear();
	if (m_progressView) m_progressView->clear();
	if (hadSelection) emit taskSelected(QString());
	m_currentPage = page;
	rebuildCurrentPage();
	updateButtonStates();
}

int TaskListPanel::getPageForTaskIndex(int index) const
{
	return index / m_tasksPerPage;
}

void TaskListPanel::updateArchivePaginationWidget()
{
	int totalTasks = m_archivedTaskCount;
	if (m_tasksPerPage <= 0) m_tasksPerPage = 1;
	m_archiveTotalPages = (totalTasks + m_tasksPerPage - 1) / m_tasksPerPage;
	if (m_archiveTotalPages < 1) m_archiveTotalPages = 1;

	if (totalTasks <= 0) {
		m_archivePaginationBar->setInfoText(tr("No archived tasks"));
		m_archivePaginationBar->resetDisabled();
		return;
	}

	int startItem = m_archiveCurrentPage * m_tasksPerPage + 1;
	int endItem = qMin((m_archiveCurrentPage + 1) * m_tasksPerPage, totalTasks);
	m_archivePaginationBar->setInfoText(
		tr("%1-%2 / %3 tasks")
		.arg(startItem)
		.arg(endItem)
		.arg(totalTasks));

	bool showPagination = (totalTasks > m_tasksPerPage);
	if (!showPagination) {
		m_archivePaginationBar->updateState(0, 1);
		return;
	}

	m_archivePaginationBar->updateState(m_archiveCurrentPage, m_archiveTotalPages);
}

void TaskListPanel::reloadArchiveAfterChange()
{
	int archivedCount = m_taskRepository ? m_taskRepository->getArchivedTaskCount() : 0;

	m_archivePendingDeselectItem = nullptr;
	m_archiveTree->blockSignals(true);
	m_archiveTree->clear();
	m_archiveTree->blockSignals(false);
	
	
	
	if (isArchiveTabSelected()) {
		m_selectedTaskIds.clear();
	}
	m_savedArchiveTaskIds.clear();

	setArchivedTaskCount(archivedCount);

	if (archivedCount <= 0) {
		m_archiveLoaded = false;
		return;
	}

	
	if (m_tasksPerPage <= 0) m_tasksPerPage = 1;
	m_archiveTotalPages = (archivedCount + m_tasksPerPage - 1) / m_tasksPerPage;

	
	if (m_archiveCurrentPage >= m_archiveTotalPages) {
		m_archiveCurrentPage = m_archiveTotalPages - 1;
	}
	if (m_archiveCurrentPage < 0) {
		m_archiveCurrentPage = 0;
	}

	
	QList<TaskRecord> pageRecords = m_taskRepository->getArchivedTasksPaged(
		m_archiveCurrentPage + 1, m_tasksPerPage);

	int globalOffset = m_archiveCurrentPage * m_tasksPerPage;
	for (int i = 0; i < pageRecords.size(); ++i) {
		const TaskRecord& record = pageRecords[i];

		QTreeWidgetItem* item = new QTreeWidgetItem();
		item->setData(0, Qt::UserRole, record.id);
		item->setData(0, Qt::UserRole + 1, "parent");
		setItemColumnAlignments(item);
		item->setText(ColNo, QString::number(globalOffset + i + 1));

		if (record.createdAt.isValid()) {
			item->setText(ColCreateTime, record.createdAt.toString("yyyy-MM-dd HH:mm:ss"));
		}
		else {
			item->setText(ColCreateTime, "-");
		}

		item->setText(ColTaskName, record.name);
		item->setToolTip(ColTaskName, record.name);
		item->setText(ColStatus, Task::statusToString(record.status));
		setFileInfoData(item, ColProgressOrFileInfo, record.totalFiles, record.totalBytes, record.hasFileDetails);

		const QString timeFormat = "yyyy-MM-dd HH:mm:ss";
		item->setText(ColStartTime, record.startedAt.isValid() ? record.startedAt.toString(timeFormat) : "-");
		item->setText(ColEndTimeOrEstEnd, record.completedAt.isValid() ? record.completedAt.toString(timeFormat) : "-");

		if (record.startedAt.isValid() && record.completedAt.isValid()) {
			qint64 durationMs = record.startedAt.msecsTo(record.completedAt);
			int hours = durationMs / 3600000;
			int minutes = (durationMs % 3600000) / 60000;
			int seconds = (durationMs % 60000) / 1000;
			if (hours > 0) {
				item->setText(ColDuration, QString("%1:%2:%3").arg(hours, 2, 10, QChar('0')).arg(minutes, 2, 10, QChar('0')).arg(seconds, 2, 10, QChar('0')));
			}
			else {
				item->setText(ColDuration, QString("%1:%2").arg(minutes, 2, 10, QChar('0')).arg(seconds, 2, 10, QChar('0')));
			}
		}
		else {
			item->setText(ColDuration, "-");
		}

		QColor historyColor("#808080");
		QFont parentFont;
		parentFont.setPointSize(10);
		parentFont.setBold(true);
		for (int col = 0; col < COLUMN_COUNT; ++col) {
			item->setForeground(col, QBrush(historyColor));
			item->setFont(col, parentFont);
		}

		m_archiveTree->addTopLevelItem(item);
	}

	m_archiveLoaded = true;
	updateArchivePaginationWidget();
	updateTreeColumnWidths();
}

void TaskListPanel::goToArchivePage(int page)
{
	if (page < 0 || page >= m_archiveTotalPages || page == m_archiveCurrentPage) return;

	const bool hadSelection = !m_selectedTaskIds.isEmpty();
	m_selectedTaskIds.clear();
	m_savedArchiveTaskIds.clear();
	m_lastDisplayedTaskId.clear();
	if (m_progressView) m_progressView->clear();
	if (hadSelection) emit taskSelected(QString());
	m_archiveCurrentPage = page;
	rebuildArchiveCurrentPage();
	updateButtonStates();
}

void TaskListPanel::rebuildArchiveCurrentPage()
{
	m_archivePendingDeselectItem = nullptr;
	m_archiveTree->blockSignals(true);
	m_archiveTree->clear();
	m_archiveTree->blockSignals(false);

	if (!m_taskRepository) return;

	if (m_tasksPerPage <= 0) m_tasksPerPage = 1;
	m_archiveTotalPages = (m_archivedTaskCount + m_tasksPerPage - 1) / m_tasksPerPage;
	if (m_archiveTotalPages < 1) m_archiveTotalPages = 1;
	if (m_archiveCurrentPage >= m_archiveTotalPages) m_archiveCurrentPage = m_archiveTotalPages - 1;
	if (m_archiveCurrentPage < 0) m_archiveCurrentPage = 0;

	if (m_archivedTaskCount <= 0) {
		updateArchivePaginationWidget();
		return;
	}

	QList<TaskRecord> pageRecords = m_taskRepository->getArchivedTasksPaged(
		m_archiveCurrentPage + 1, m_tasksPerPage);

	int globalOffset = m_archiveCurrentPage * m_tasksPerPage;
	for (int i = 0; i < pageRecords.size(); ++i) {
		const TaskRecord& record = pageRecords[i];

		QTreeWidgetItem* item = new QTreeWidgetItem();
		item->setData(0, Qt::UserRole, record.id);
		item->setData(0, Qt::UserRole + 1, "parent");
		setItemColumnAlignments(item);
		item->setText(ColNo, QString::number(globalOffset + i + 1));

		if (record.createdAt.isValid()) {
			item->setText(ColCreateTime, record.createdAt.toString("yyyy-MM-dd HH:mm:ss"));
		}
		else {
			item->setText(ColCreateTime, "-");
		}

		item->setText(ColTaskName, record.name);
		item->setToolTip(ColTaskName, record.name);
		item->setText(ColStatus, Task::statusToString(record.status));
		setFileInfoData(item, ColProgressOrFileInfo, record.totalFiles, record.totalBytes, record.hasFileDetails);

		const QString timeFormat = "yyyy-MM-dd HH:mm:ss";
		item->setText(ColStartTime, record.startedAt.isValid() ? record.startedAt.toString(timeFormat) : "-");
		item->setText(ColEndTimeOrEstEnd, record.completedAt.isValid() ? record.completedAt.toString(timeFormat) : "-");

		if (record.startedAt.isValid() && record.completedAt.isValid()) {
			qint64 durationMs = record.startedAt.msecsTo(record.completedAt);
			int hours = durationMs / 3600000;
			int minutes = (durationMs % 3600000) / 60000;
			int seconds = (durationMs % 60000) / 1000;
			if (hours > 0) {
				item->setText(ColDuration, QString("%1:%2:%3").arg(hours, 2, 10, QChar('0')).arg(minutes, 2, 10, QChar('0')).arg(seconds, 2, 10, QChar('0')));
			}
			else {
				item->setText(ColDuration, QString("%1:%2").arg(minutes, 2, 10, QChar('0')).arg(seconds, 2, 10, QChar('0')));
			}
		}
		else {
			item->setText(ColDuration, "-");
		}

		QColor historyColor("#808080");
		QFont parentFont;
		parentFont.setPointSize(10);
		parentFont.setBold(true);
		for (int col = 0; col < COLUMN_COUNT; ++col) {
			item->setForeground(col, QBrush(historyColor));
			item->setFont(col, parentFont);
		}

		m_archiveTree->addTopLevelItem(item);
	}

	updateArchivePaginationWidget();
	updateTreeColumnWidths();
}

void TaskListPanel::onArchiveSelectionChanged()
{
	int colCount = m_archiveTree->columnCount();

	
	for (int i = 0; i < m_archiveTree->topLevelItemCount(); ++i) {
		QTreeWidgetItem* topItem = m_archiveTree->topLevelItem(i);
		if (!topItem) continue;
		for (int col = 0; col < colCount; ++col) {
			topItem->setData(col, SelectionColorRole, QVariant());
		}
		for (int j = 0; j < topItem->childCount(); ++j) {
			QTreeWidgetItem* childItem = topItem->child(j);
			if (childItem) {
				for (int col = 0; col < colCount; ++col) {
					childItem->setData(col, SelectionColorRole, QVariant());
				}
			}
		}
	}

	
	QColor archiveSelColor("#3a3a3a");
	QList<QTreeWidgetItem*> selectedItems = m_archiveTree->selectedItems();
	for (QTreeWidgetItem* sel : selectedItems) {
		for (int col = 0; col < colCount; ++col) {
			sel->setData(col, SelectionColorRole, archiveSelColor);
		}
	}

	
	bool hasSelection = !selectedItems.isEmpty();
	bool workspaceBusy = !m_pendingArchiveTaskIds.isEmpty()
		|| !m_pendingSoftDeleteTaskIds.isEmpty()
		|| m_workspaceDBActive;
	m_removeBtn->setEnabled(hasSelection && !workspaceBusy);
	m_startBtn->setEnabled(false);

	m_archiveTree->viewport()->update();

	
	QStringList selectedParentIds;
	for (QTreeWidgetItem* sel : selectedItems) {
		QString nodeType = sel->data(0, Qt::UserRole + 1).toString();
		if (nodeType == "parent") {
			QString id = sel->data(0, Qt::UserRole).toString();
			if (!id.isEmpty() && !selectedParentIds.contains(id)) {
				selectedParentIds.append(id);
			}
		}
	}

	
	m_selectedTaskIds = selectedParentIds;

	
	if (m_progressView && m_taskRepository && selectedParentIds.size() == 1) {
		QString taskId = selectedParentIds.first();
		
		if (taskId == m_lastDisplayedTaskId) {
			
		}
		else {
			TaskRecord record = m_taskRepository->getTaskById(taskId);
			if (!record.id.isEmpty()) {
				m_lastDisplayedTaskId = taskId;
				QStringList destPaths = record.destinationPaths;

				
				
				if (destPaths.isEmpty()) {
					int fileCount = m_taskRepository->getPrimaryFileRecordCount(taskId);
					if (fileCount > 0) {
						destPaths = QStringList{ QString() };  
					}
				}

				if (!destPaths.isEmpty()) {
					m_progressView->setArchiveMode(true);
					QMap<QString, SubTaskTimeRecord> archiveSubTaskTimeRecords = m_taskRepository->getSubTaskTimeRecords(taskId);
					QList<SubTaskTimeRecord> archiveSubTaskTimes;
					for (int i = 0; i < destPaths.size(); ++i) {
						QString subId = QString::number(i);
						if (archiveSubTaskTimeRecords.contains(subId)) {
							archiveSubTaskTimes.append(archiveSubTaskTimeRecords[subId]);
						}
						else {
							SubTaskTimeRecord rec;
							rec.subTaskId = subId;
							archiveSubTaskTimes.append(rec);
						}
					}
					showFileDetailsLazy(taskId, destPaths, record.checksumAlgorithm, record.totalBytes, archiveSubTaskTimes);
					if (record.status == Task::Status::Completed || record.status == Task::Status::Failed || record.isArchived) {
						qint64 totalDurationMs = 0;
						if (record.copyDurationMs > 0) {
							totalDurationMs = record.copyDurationMs;
						}
						else {
							QDateTime earliestStart, latestEnd;
							for (const auto& rec : archiveSubTaskTimes) {
								if (rec.startTime.isValid() && (!earliestStart.isValid() || rec.startTime < earliestStart))
									earliestStart = rec.startTime;
								if (rec.endTime.isValid() && (!latestEnd.isValid() || rec.endTime > latestEnd))
									latestEnd = rec.endTime;
							}
							if (earliestStart.isValid() && latestEnd.isValid()) {
								totalDurationMs = earliestStart.msecsTo(latestEnd);
							}
							else {
								for (const auto& rec : archiveSubTaskTimes) totalDurationMs += rec.durationMs;
							}
						}
						m_progressView->setCompletionSummary(
							record.totalFiles, record.successFiles, record.failedFiles,
							record.copiedBytes, record.totalBytes,
							record.startedAt, record.completedAt, -1, totalDurationMs, record.avgSpeedMBps);
					}
				}
				else {
					m_progressView->clear();
					m_lastDisplayedTaskId.clear();
				}
			}
			else {
				m_progressView->clear();
				m_lastDisplayedTaskId.clear();
			}
		}
	}
	else if (m_progressView && selectedParentIds.size() > 1) {
		
		m_progressView->clear();
		m_lastDisplayedTaskId.clear();
	}
	else if (m_progressView) {
		
		m_progressView->clear();
		m_lastDisplayedTaskId.clear();
	}
}

void TaskListPanel::onArchivePermanentDelete()
{
	if (!m_taskRepository) return;

	if (isBackgroundDeleting()) {
		QMessageBox::information(this, tr("Permanent Delete"),
			tr("Database operations are in progress in the background. To ensure data integrity, please try again later."));
		return;
	}

	QList<QTreeWidgetItem*> selectedItems = m_archiveTree->selectedItems();
	if (selectedItems.isEmpty()) return;

	
	QStringList taskIds;
	for (QTreeWidgetItem* item : selectedItems) {
		QString nodeType = item->data(0, Qt::UserRole + 1).toString();
		if (nodeType == "parent") {
			QString id = item->data(0, Qt::UserRole).toString();
			if (!id.isEmpty() && !taskIds.contains(id)) {
				taskIds.append(id);
			}
		}
	}
	if (taskIds.isEmpty()) return;

	QString message = taskIds.size() == 1
		? tr("Permanently delete 1 task?")
		: tr("Permanently delete %1 tasks?").arg(taskIds.size());

	QMessageBox::StandardButton reply = QMessageBox::warning(
		this, tr("Permanent Delete"), message,
		QMessageBox::Yes | QMessageBox::No, QMessageBox::No);

	if (reply != QMessageBox::Yes) return;

	
	QStringList dbPaths;
	{
		auto& sm = ShardManager::instance();
		QList<ShardManager::ShardInfo> shards = sm.getAllShardInfo();
		for (const auto& shard : shards) {
			if (shard.isLoaded) {
				dbPaths.append(shard.filePath);
			}
		}
	}

	if (dbPaths.isEmpty()) return;

	
	m_removeBtn->setEnabled(false);

	
	auto* dlg = new QDialog(this);
	dlg->setWindowTitle(tr("Delete Tasks"));
	dlg->setWindowFlags(dlg->windowFlags() & ~Qt::WindowCloseButtonHint & ~Qt::WindowContextHelpButtonHint);
	dlg->setWindowModality(Qt::WindowModal);
	dlg->setFixedSize(420, 110);

	auto* dlgLayout = new QVBoxLayout(dlg);
	dlgLayout->setContentsMargins(20, 12, 20, 12);
	dlgLayout->setSpacing(8);

	auto* dlgLabel = new QLabel(tr("Scanning database..."), dlg);
	dlgLabel->setStyleSheet("font-size: 13px;");
	dlgLayout->addWidget(dlgLabel);

	auto* stackWidget = new QWidget(dlg);
	stackWidget->setFixedHeight(20);
	auto* stackLayout = new QHBoxLayout(stackWidget);
	stackLayout->setContentsMargins(0, 0, 0, 0);

	auto* dlgBar = new QProgressBar(stackWidget);
	dlgBar->setRange(0, 1000);
	dlgBar->setValue(0);
	dlgBar->setFixedHeight(18);
	dlgBar->setTextVisible(true);
	dlgBar->setFormat("%p%");
	dlgBar->setStyleSheet(R"(
		QProgressBar { border: 1px solid #3c3c3c; border-radius: 4px; background-color: #2d2d2d; }
		QProgressBar::chunk { background-color: #7c4dff; border-radius: 3px; }
	)");
	stackLayout->addWidget(dlgBar);

	auto* dlgLabel2 = new QLabel(stackWidget);
	dlgLabel2->setStyleSheet("color: #888888; font-size: 11px;");
	dlgLabel2->setVisible(false);
	stackLayout->addWidget(dlgLabel2);

	dlgLayout->addWidget(stackWidget);

	auto* dlgBtnLayout = new QHBoxLayout();
	dlgBtnLayout->addStretch();
	auto* dlgCancelBtn = new QPushButton(tr("Cancel"), dlg);
	dlgCancelBtn->setFixedWidth(100);
	dlgBtnLayout->addWidget(dlgCancelBtn);
	auto* dlgBtn = new QPushButton(tr("OK"), dlg);
	dlgBtn->setFixedWidth(100);
	dlgBtn->setVisible(false);
	dlgBtnLayout->addWidget(dlgBtn);
	dlgLayout->addLayout(dlgBtnLayout);

	dlg->show();
	m_hardDeleteDlg = dlg;
	
	dlg->installEventFilter(this);

	
	auto* anim = new QPropertyAnimation(dlgBar, "value", dlg);
	anim->setDuration(300);
	anim->setEasingCurve(QEasingCurve::OutCubic);
	m_hardDeleteAnim = anim;

	auto peakValue = std::make_shared<int>(0);
	auto smoothSetValue = [dlgBar, anim, peakValue](int target) {
		target = qBound(0, target, 999);
		if (target <= *peakValue) return;
		*peakValue = target;
		if (anim->state() == QAbstractAnimation::Running) anim->stop();
		anim->setStartValue(dlgBar->value());
		anim->setEndValue(target);
		anim->start();
		};

	
	auto* thread = new QThread();
	auto* worker = new HardDeleteWorker(taskIds, dbPaths);
	worker->moveToThread(thread);

	
	m_hardDeleteThread = thread;
	m_hardDeleteWorker = worker;

	
	++m_bgDeleteCount;
	updateBackgroundIndicator();
	emit infoMessageRequested(tr("Database background processing in progress"), true);

	connect(thread, &QThread::started, worker, &HardDeleteWorker::doWork);
	QPointer<TaskManager> taskManager = m_taskManager;
	connect(worker, &HardDeleteWorker::pendingDbSaveRetryRequested, this,
		[taskManager]() {
			if (taskManager && taskManager->hasPendingDbSaves()) {
				taskManager->retryPendingDbSaves();
			}
		}, Qt::QueuedConnection);

	connect(dlgCancelBtn, &QPushButton::clicked, this,
		[this, dlgCancelBtn, worker]() {
			dlgCancelBtn->setEnabled(false);
			m_hardDeleteCancelling = true;
			worker->cancel();
		});

	auto scanWeight = std::make_shared<int>(100);
	auto deleteStepsTotal = std::make_shared<int>(1);
	auto startTime = std::make_shared<QElapsedTimer>();
	auto cleanupCalled = std::make_shared<std::atomic<bool>>(false);

	auto cleanupHardDelete = [this, peakValue, scanWeight, deleteStepsTotal, startTime, thread, worker, dlg, cleanupCalled]() {
		if (cleanupCalled->exchange(true)) return;

		thread->quit();
		if (!thread->wait(1000)) {
			qCritical() << "HardDelete: Thread did not finish in 1s; deferring cleanup until it exits";
			
			
			m_hardDeleteCancelling = true;
			m_hardDeleteAnim = nullptr;
			m_hardDeleteDlg = nullptr;
			QObject::disconnect(worker, nullptr, this, nullptr);
			dlg->close();
			connect(thread, &QThread::finished, this,
				[this, thread, worker, dlg]() {
					delete worker;
					delete thread;
					dlg->deleteLater();
					m_hardDeleteThread = nullptr;
					m_hardDeleteWorker = nullptr;
					m_hardDeleteCancelling = false;
					m_hardDeleteAnim = nullptr;
					m_hardDeleteDlg = nullptr;
					--m_bgDeleteCount;
					updateBackgroundIndicator();
					deferClearHardDeleteCleanup();
				}, Qt::QueuedConnection);
			return;
		}

		m_hardDeleteThread = nullptr;
		m_hardDeleteWorker = nullptr;
		m_hardDeleteCancelling = false;
		m_hardDeleteAnim = nullptr;
		m_hardDeleteDlg = nullptr;
		delete worker;
		delete thread;
		dlg->close();
		dlg->deleteLater();

		--m_bgDeleteCount;
		updateBackgroundIndicator();
		deferClearHardDeleteCleanup();
		};

	m_hardDeleteCleanup = cleanupHardDelete;

	
	
	connect(thread, &QThread::finished, this, [this, cleanupHardDelete]() {
		if (m_hardDeleteCleanup) {
			cleanupHardDelete();
		}
		});

	
	connect(worker, &HardDeleteWorker::scanProgress, this,
		[dlgLabel, smoothSetValue, scanWeight, this, cleanupCalled](int currentStep, int totalScanSteps) {
			if (cleanupCalled->load() || m_hardDeleteCancelling) return;
			int sw = *scanWeight;
			int value = (totalScanSteps > 0) ? (int)((double)currentStep * sw / totalScanSteps) : 0;
			smoothSetValue(qBound(0, value, sw));
			dlgLabel->setText(QCoreApplication::translate("TaskListPanel", "Scanning database..."));
		});

	
	connect(worker, &HardDeleteWorker::scanFinished, this,
		[smoothSetValue, scanWeight, deleteStepsTotal, this, cleanupCalled](int scanSteps, int deleteSteps) {
			if (cleanupCalled->load() || m_hardDeleteCancelling) return;
			
			int proportional = (scanSteps + qMax(deleteSteps, 1) > 0)
				? (int)((double)scanSteps * 100 / (scanSteps + qMax(deleteSteps, 1))) : 0;
			*scanWeight = qMin(proportional, 100);
			*deleteStepsTotal = qMax(deleteSteps, 1);
			smoothSetValue(qMin(*scanWeight, 99));
		});

	
	connect(worker, &HardDeleteWorker::progress, this,
		[this, dlgLabel, dlgBar, dlgCancelBtn, smoothSetValue, scanWeight, startTime, cleanupCalled](
			int taskNo, int totalTasks, int deletedFiles, int totalFiles,
			int deleteStep, int totalDeleteSteps) {
				if (cleanupCalled->load() || m_hardDeleteCancelling) return; 
				if (!startTime->isValid()) startTime->start();

				int sw = *scanWeight;
				int deleteRange = 950 - sw;
				int value = sw + (totalDeleteSteps > 0 ? (int)((double)deleteStep * deleteRange / totalDeleteSteps) : 0);
				smoothSetValue(qBound(sw, value, 950));

				
				
				
				
				if (totalDeleteSteps > 0 && deleteStep >= totalDeleteSteps) {
					dlgCancelBtn->setEnabled(false);
					dlgCancelBtn->repaint();
				}

				dlgLabel->setText(QCoreApplication::translate("TaskListPanel", "Deleting task %1/%2, deleted %3/%4 files")
					.arg(taskNo).arg(totalTasks).arg(deletedFiles).arg(totalFiles));
		});

	connect(worker, &HardDeleteWorker::deletionCompleted, this,
		[this, dlgCancelBtn, cleanupCalled]() {
			if (cleanupCalled->load() || m_hardDeleteCancelling) return;
			dlgCancelBtn->setEnabled(false);
			
			
			
			dlgCancelBtn->repaint();
		});

	
	connect(worker, &HardDeleteWorker::finished, this,
		[this, dlgLabel, dlgBar, smoothSetValue, cleanupCalled](int deletedCount) {
			if (cleanupCalled->load() || m_hardDeleteCancelling) return;
			smoothSetValue(950);
			dlgLabel->setText(QCoreApplication::translate("TaskListPanel", "Optimizing database..."));
			dlgBar->setFormat("%p%");
			addLogEntry(tr("Permanently deleted %1 task(s)").arg(deletedCount), LogType::Info);
		});

	
	connect(worker, &HardDeleteWorker::vacuumProgress, this,
		[smoothSetValue, this, cleanupCalled](int done, int total) {
			if (cleanupCalled->load() || m_hardDeleteCancelling) return;
			if (total > 0) smoothSetValue(950 + (int)((double)done * 49 / total));
		});

	
	connect(worker, &HardDeleteWorker::vacuumFinished, this,
		[this, dlg, dlgLabel, dlgBar, dlgLabel2, dlgCancelBtn, dlgBtn, anim, cleanupHardDelete, worker, taskIds, cleanupCalled]() {
			if (cleanupCalled->load()) return;
			ShardManager::instance().refreshAllShardFileSizes();

			
			
			
			
			if (m_taskRepository) {
				m_taskRepository->clearShardCacheForTasks(taskIds);
			}

			
			if (m_taskManager && m_taskManager->hasPendingDbSaves()) {
				m_taskManager->retryPendingDbSaves();
			}

			
			
			if (!dlg->isVisible()) {
				m_removeBtn->setEnabled(false);
				emit infoMessageRequested(tr("Background database processing completed!"), false);
				cleanupHardDelete();
				return;
			}

			if (anim->state() == QAbstractAnimation::Running) anim->stop();
			dlgBar->setValue(1000);

			dlgBar->setVisible(false);
			dlgLabel2->setVisible(true);
			dlgCancelBtn->setVisible(false);

			QStringList failedShards = worker->failedShardNames();
			if (failedShards.isEmpty()) {
				dlgLabel->setText(tr("Delete completed."));
			}
			else {
				dlgLabel->setText(tr("Delete partially completed."));
				addLogEntry(tr("Warning: Failed to commit deletion for shard(s): %1")
					.arg(failedShards.join(", ")), LogType::Warning);
			}
			dlgLabel2->setText("");
			dlgBtn->setVisible(true);
			dlgBtn->setDefault(true);
			dlgBtn->setFocus();
			dlg->raise();
			dlg->activateWindow();

			addLogEntry(tr("Database VACUUM completed"), LogType::Info);

			
			
			reloadArchiveAfterChange();
			emit databaseChanged();

			connect(dlgBtn, &QPushButton::clicked, this,
				[this, cleanupHardDelete]() {
					
					m_removeBtn->setEnabled(false);
					emit infoMessageRequested(tr("Background database processing completed!"), false);
					cleanupHardDelete();
				});
		});

	
	connect(worker, &HardDeleteWorker::cancelled, this,
		[this, worker, dlg, dlgLabel, dlgBar, dlgLabel2, dlgCancelBtn, dlgBtn, anim, cleanupHardDelete, taskIds, cleanupCalled]() {
			if (cleanupCalled->load()) return;
			int delCnt = worker->deletedCount();
			int presCnt = worker->preservedCount();

			
			if (m_taskRepository) {
				m_taskRepository->clearShardCacheForTasks(taskIds);
			}

			
			if (m_exitAfterRollback) {
				addLogEntry(tr("Hard delete cancelled for exit: %1 task(s) deleted, %2 task(s) preserved")
					.arg(delCnt).arg(presCnt), LogType::Warning);
				m_exitAfterRollback = false;
				
				if (m_taskManager && m_taskManager->hasPendingDbSaves()) {
					m_taskManager->retryPendingDbSaves();
				}
				
				reloadArchiveAfterChange();
				emit databaseChanged();
				cleanupHardDelete();
				emit rollbackCompletedForExit();
				return;
			}

			if (presCnt > 0 || delCnt > 0) {
				
				if (!dlg->isVisible()) {
					m_removeBtn->setEnabled(false);
					emit infoMessageRequested(tr("Background database processing completed!"), false);
					cleanupHardDelete();
					return;
				}
				if (anim->state() == QAbstractAnimation::Running) anim->stop();

				dlgBar->setVisible(false);
				dlgLabel2->setVisible(true);
				dlgCancelBtn->setVisible(false);

				
				if (presCnt > 0 && delCnt == 0) {
					dlgLabel->setText(tr("Delete cancelled. No tasks deleted yet."));
				}
				else if (delCnt > 0) {
					dlgLabel->setText(tr("Delete cancelled. %1 task(s) already deleted, %2 task(s) preserved.")
						.arg(delCnt).arg(presCnt));
				}
				else {
					dlgLabel->setText(tr("Delete cancelled."));
				}
				dlgLabel2->setText("");
				dlgBtn->setVisible(true);

				addLogEntry(tr("Hard delete cancelled: %1 task(s) deleted, %2 task(s) preserved")
					.arg(delCnt).arg(presCnt), LogType::Warning);

				
				if (m_taskManager && m_taskManager->hasPendingDbSaves()) {
					m_taskManager->retryPendingDbSaves();
				}
				
				reloadArchiveAfterChange();
				emit databaseChanged();

				connect(dlgBtn, &QPushButton::clicked, this,
					[this, cleanupHardDelete]() {
						
						m_removeBtn->setEnabled(false);
						emit infoMessageRequested(tr("Background database processing completed!"), false);
						cleanupHardDelete();
					});
			}
			else {
				addLogEntry(tr("Hard delete cancelled due to application shutdown"), LogType::Warning);
				cleanupHardDelete();
			}
		});

	thread->start();
}

void TaskListPanel::showArchiveContextMenu(const QPoint& pos)
{
	QTreeWidgetItem* item = m_archiveTree->itemAt(pos);
	if (!item) return;

	bool workspaceBusy = !m_pendingArchiveTaskIds.isEmpty()
		|| !m_pendingSoftDeleteTaskIds.isEmpty()
		|| m_workspaceDBActive;
	if (workspaceBusy) return;

	QStringList selectedIds;
	QList<QTreeWidgetItem*> selectedItems = m_archiveTree->selectedItems();
	if (selectedItems.isEmpty()) return;

	for (QTreeWidgetItem* sel : selectedItems) {
		QString nodeType = sel->data(0, Qt::UserRole + 1).toString();
		if (nodeType == "parent") {
			selectedIds.append(sel->data(0, Qt::UserRole).toString());
		}
	}

	if (selectedIds.isEmpty()) return;

	QMenu contextMenu(this);

	QString restoreText = selectedIds.size() == 1
		? tr("Restore Task")
		: tr("Restore %1 Tasks").arg(selectedIds.size());
	QAction* restoreAction = contextMenu.addAction(restoreText);
	connect(restoreAction, &QAction::triggered, this, [this, selectedIds]() {
		onRestoreTasks(selectedIds);
		});

	contextMenu.exec(m_archiveTree->viewport()->mapToGlobal(pos));
}

void TaskListPanel::onRestoreTasks(const QStringList& taskIds)
{
	if (taskIds.isEmpty() || !m_taskRepository) return;
	if (m_shuttingDown.load()) return;

	if (isBackgroundDeleting()) {
		QMessageBox::information(this, tr("Restore Tasks"),
			tr("Database operations are in progress in the background. To ensure data integrity, please try again later."));
		return;
	}

	QString message = taskIds.size() == 1
		? tr("Are you sure you want to restore this task to the task queue?")
		: tr("Are you sure you want to restore %1 tasks to the task queue?").arg(taskIds.size());

	QMessageBox::StandardButton reply = QMessageBox::question(
		this, tr("Restore Tasks"), message,
		QMessageBox::Yes | QMessageBox::No, QMessageBox::No);

	if (reply != QMessageBox::Yes) return;

	
	TaskRepository* repo = m_taskRepository;
	auto restoredIds = std::make_shared<QStringList>();
	auto restoredRecords = std::make_shared<QList<TaskRecord>>();
	runDbOperationInBackground(tr("Restoring tasks..."),
		[repo, taskIds, restoredIds, restoredRecords]() {
			if (repo->restoreTasksFromArchive(taskIds, restoredIds.get()) > 0 && !restoredIds->isEmpty()) {
				
				*restoredRecords = repo->getTasksByIds(*restoredIds);
			}
		},
		[this, restoredIds, restoredRecords]() {
			const QStringList& restoredIdList = *restoredIds;
			if (restoredIdList.isEmpty()) {
				return;
			}

			addLogEntry(tr("Restored %1 task(s) from archive").arg(restoredIdList.size()), LogType::Info);

			QList<TaskRecord> records = *restoredRecords;

			
			auto finishRestore = [this]() {
				
				sortTaskIdsByCreateTime();

				setBatchLoading(false);  

				reloadArchiveAfterChange();
				emit databaseChanged();
				};

			
			QStringList failedRestoreIds;
			QSet<QString> returnedIds;
			for (const auto& r : records) returnedIds.insert(r.id);
			for (const QString& id : restoredIdList) {
				if (!returnedIds.contains(id)) {
					failedRestoreIds.append(id);
				}
			}

			
			setBatchLoading(true);

			
			for (const TaskRecord& record : records) {
				if (record.id.isEmpty()) continue;
				if (m_taskManager->getTask(record.id)) continue;

				TaskConfig config = record.toTaskConfig();
				auto task = std::make_shared<Task>(config, record.id);
				task->setStatus(record.status);
				task->setTimeInfo(record.startedAt, record.completedAt, record.copyDurationMs, record.avgSpeedMBps);
				task->setCreateTime(record.createdAt);
				task->setHistoryStats(record.totalFiles, record.successFiles, record.failedFiles,
					record.skippedFiles, record.totalBytes, record.copiedBytes,
					record.startedAt, record.completedAt, record.avgSpeedMBps);
				task->setHasFileDetails(record.hasFileDetails);
				task->setArchived(false);  
				m_taskManager->addTask(task, true);
				
				if (!m_taskManager->getTask(record.id)) {
					failedRestoreIds.append(record.id);
				}
			}

			if (failedRestoreIds.isEmpty() || !m_taskRepository) {
				finishRestore();
				return;
			}

			
			TaskRepository* repo = m_taskRepository;
			auto reArchivedIds = std::make_shared<QStringList>();
			runDbOperationInBackground(tr("Archiving tasks..."),
				[repo, failedRestoreIds, reArchivedIds]() { *reArchivedIds = repo->archiveTasks(failedRestoreIds); },
				[this, failedRestoreIds, reArchivedIds, finishRestore]() {
					int reArchivedCount = reArchivedIds->size();
					if (reArchivedCount < failedRestoreIds.size()) {
						
						
						addLogEntry(tr("Failed to restore %1 task(s). %2 re-archived, %3 remain in database (will appear in workspace on next launch).")
							.arg(failedRestoreIds.size())
							.arg(reArchivedCount)
							.arg(failedRestoreIds.size() - reArchivedCount), LogType::Warning);
					}
					else {
						addLogEntry(tr("Failed to restore %1 task(s), they remain in archive.")
							.arg(failedRestoreIds.size()), LogType::Warning);
					}
					finishRestore();
				});
		});
}

void TaskListPanel::updateTaskListForCurrentPage()
{
	rebuildCurrentPage();
}


void TaskListPanel::showContextMenu(const QPoint& pos)
{
	QTreeWidgetItem* item = m_taskTree->itemAt(pos);
	if (!item) return;

	QString nodeType = item->data(0, Qt::UserRole + 1).toString();
	if (nodeType != "parent") {
		item = item->parent();
		if (!item) return;
	}

	QString taskId = item->data(0, Qt::UserRole).toString();
	auto task = m_taskManager->getTask(taskId);
	if (!task) return;

	QMenu contextMenu(this);

	QStringList archivableTaskIds;
	if (m_selectedTaskIds.size() > 1) {
		for (const QString& id : m_selectedTaskIds) {
			auto t = m_taskManager->getTask(id);
			if (t && t->getStatus() == Task::Status::Completed) {
				archivableTaskIds.append(id);
			}
		}
	}
	else {
		if (task->getStatus() == Task::Status::Completed) {
			archivableTaskIds.append(taskId);
		}
	}

	if (!archivableTaskIds.isEmpty()) {
		QString archiveText = archivableTaskIds.size() == 1
			? tr("Archive Task")
			: tr("Archive %1 Tasks").arg(archivableTaskIds.size());
		QAction* archiveAction = contextMenu.addAction(archiveText);
		connect(archiveAction, &QAction::triggered, this, [this, archivableTaskIds]() {
			onArchiveTasks(archivableTaskIds);
			});
		contextMenu.addSeparator();
	}

	if (m_selectedTaskIds.size() <= 1) {
		QAction* renameAction = contextMenu.addAction(tr("Rename Task"));
		renameAction->setData(taskId);
		connect(renameAction, &QAction::triggered, this, &TaskListPanel::onRenameTask);

		if (m_emailEnabled && task->getStatus() != Task::Status::Completed) {
			QAction* notifyAction = contextMenu.addAction(
				task->getConfig().enableNotification ? tr("Disable Notification") : tr("Enable Notification")
			);
			notifyAction->setData(taskId);
			connect(notifyAction, &QAction::triggered, this, &TaskListPanel::onToggleNotification);
		}

		contextMenu.addSeparator();

		QString openDirText;
		QString dirPath;

		if (nodeType == "parent") {
			openDirText = tr("Open Source Directory");
			dirPath = task->getConfig().sourcePath;
		}
		else {
			int destIndex = nodeType.toInt();
			const QStringList& destPaths = task->getConfig().destinationPaths;
			if (destIndex >= 0 && destIndex < destPaths.size()) {
				openDirText = tr("Open Destination Directory");
				dirPath = destPaths[destIndex];
			}
		}

		if (!openDirText.isEmpty()) {
			QAction* openDirAction = contextMenu.addAction(openDirText);
			connect(openDirAction, &QAction::triggered, this, [this, dirPath]() {
				openDirectory(dirPath);
				});
		}
	}

	contextMenu.exec(m_taskTree->viewport()->mapToGlobal(pos));
}

void TaskListPanel::onRenameTask()
{
	QAction* action = qobject_cast<QAction*>(sender());
	if (!action) return;

	QString taskId = action->data().toString();
	auto task = m_taskManager->getTask(taskId);
	if (!task) return;

	bool ok;
	QString newName = QInputDialog::getText(
		this,
		tr("Rename Task"),
		tr("Enter new task name:"),
		QLineEdit::Normal,
		task->getName(),
		&ok
	);

	if (ok && !newName.isEmpty() && newName != task->getName()) {
		
		
		if (m_taskRepository && !m_taskRepository->updateTaskName(taskId, newName)) {
			const TaskRecord persisted = m_taskRepository->getTaskById(taskId);
			if (persisted.id == taskId) {
				addLogEntry(tr("Failed to rename task \"%1\": the database could not be updated. The name was not changed.")
								.arg(task->getName()),
					LogType::Error);
				return;
			}
		}
		task->setName(newName);

		
		if (m_selectedTaskIds.contains(taskId)) {
			emit taskSelected(taskId);
		}
		emit databaseChanged();

		
		QTreeWidgetItem* item = findTaskItem(taskId);
		if (item) {
			item->setText(ColTaskName, newName);
		}
	}
}

void TaskListPanel::onToggleNotification()
{
	QAction* action = qobject_cast<QAction*>(sender());
	if (!action) return;

	QString taskId = action->data().toString();
	auto task = m_taskManager->getTask(taskId);
	if (!task) return;

	TaskConfig config = task->getConfig();
	const bool previousNotification = config.enableNotification;
	config.enableNotification = !previousNotification;
	task->setConfig(config);

	if (m_taskRepository &&
		!m_taskRepository->updateTaskNotification(taskId, config.enableNotification)) {
		config.enableNotification = previousNotification;
		task->setConfig(config);
		action->setChecked(previousNotification);
		addLogEntry(tr("Failed to update notification setting for task \"%1\"").arg(task->getName()),
			LogType::Error);
	}
}

void TaskListPanel::openDirectory(const QString& path)
{
	if (path.isEmpty()) {
		QMessageBox::warning(this, tr("Open Directory"), tr("Cannot access the current directory"));
		return;
	}

	QDir dir(path);
	if (!dir.exists()) {
		QMessageBox::warning(this, tr("Open Directory"), tr("Cannot access the current directory"));
		return;
	}

	QUrl url = QUrl::fromLocalFile(dir.absolutePath());
	if (!QDesktopServices::openUrl(url)) {
		QMessageBox::warning(this, tr("Open Directory"), tr("Cannot access the current directory"));
	}
}

void TaskListPanel::runDbOperationInBackground(const QString& message,
	std::function<void()> dbOperation,
	std::function<void()> uiUpdate)
{
	
	++m_bgDeleteCount;
	updateBackgroundIndicator();

	
	QPointer<QProgressDialog> dialog = new QProgressDialog(message, QString(), 0, 0, this);
	dialog->setWindowTitle(tr("Please Wait"));
	dialog->setWindowModality(Qt::WindowModal);
	dialog->setMinimumDuration(0);
	dialog->setAutoClose(false);
	dialog->setAutoReset(false);
	dialog->show();
	m_dbOpDialogs.append(dialog);

	auto* watcher = new QFutureWatcher<void>(this);
	connect(watcher, &QFutureWatcherBase::finished, this,
		[this, watcher, dialog, uiUpdate]() {
			watcher->deleteLater();
			if (dialog) {
				dialog->close();
				dialog->deleteLater();
			}
			m_dbOpDialogs.removeAll(dialog);
			--m_bgDeleteCount;
			updateBackgroundIndicator();
			uiUpdate();
		});
	watcher->setFuture(QtConcurrent::run([dbOperation = std::move(dbOperation)]() {
		
		ShardManager::ThreadDbScope dbScope;
		dbOperation();
		}));
}

void TaskListPanel::onArchiveTasks(const QStringList& taskIds)
{
	if (taskIds.isEmpty() || !m_taskRepository) return;

	if (isBackgroundDeleting()) {
		QMessageBox::information(this, tr("Archive Tasks"),
			tr("Database operations are in progress in the background. Please wait until they complete."));
		return;
	}

	
	QString message = taskIds.size() == 1
		? tr("Are you sure you want to archive this task?")
		: tr("Are you sure you want to archive %1 tasks?").arg(taskIds.size());

	QMessageBox::StandardButton reply = QMessageBox::question(
		this, tr("Archive Tasks"), message,
		QMessageBox::Yes | QMessageBox::No, QMessageBox::No);

	if (reply != QMessageBox::Yes) return;

	
	
	
	QStringList archiveableIds;
	for (const QString& taskId : taskIds) {
		if (m_taskManager && m_taskManager->isPendingDbSave(taskId)) {
			addLogEntry(tr("Task %1 has not been saved to database yet, cannot archive.").arg(taskId), LogType::Warning);
		}
		else {
			archiveableIds.append(taskId);
		}
	}
	if (archiveableIds.isEmpty()) return;

	
	TaskRepository* repo = m_taskRepository;
	auto archivedIds = std::make_shared<QStringList>();
	runDbOperationInBackground(tr("Archiving tasks..."),
		[repo, archiveableIds, archivedIds]() { *archivedIds = repo->archiveTasks(archiveableIds); },
		[this, archivedIds, archiveableIds]() {
			const QStringList& archived = *archivedIds;
			if (archived.isEmpty()) {
				addLogEntry(tr("Failed to archive tasks: database operation returned no results."), LogType::Error);
				QMessageBox::warning(this, tr("Archive Tasks"),
					tr("Failed to archive the selected task(s). The database operation did not complete successfully. Please check the database connection and try again."));
				return;
			}

			addLogEntry(tr("Archived %1 task(s)").arg(archived.size()), LogType::Info);

			if (archived.size() < archiveableIds.size()) {
				int failedCount = archiveableIds.size() - archived.size();
				addLogEntry(tr("Warning: %1 of %2 tasks failed to archive")
					.arg(failedCount).arg(archiveableIds.size()), LogType::Warning);
				
				QSet<QString> archivedSet(archived.begin(), archived.end());
				for (const QString& taskId : archiveableIds) {
					if (!archivedSet.contains(taskId) && !m_pendingArchiveTaskIds.contains(taskId)) {
						m_pendingArchiveTaskIds.append(taskId);
						
						m_pendingRetryCount[taskId] = 1;
					}
				}
				startDbRetryTimer();
			}

			m_previousSelectedItem = nullptr;
			m_taskTree->blockSignals(true);
			m_taskTree->setCurrentItem(nullptr);
			setBatchLoading(true);
			for (const QString& taskId : archived) {
				m_allTaskIds.removeAll(taskId);
				m_selectedTaskIds.removeAll(taskId);
				m_savedTaskQueueTaskIds.removeAll(taskId);
				m_savedArchiveTaskIds.removeAll(taskId);
				m_executionQueue.removeAll(taskId);

				QTreeWidgetItem* item = m_taskItemCache.value(taskId, nullptr);
				m_taskItemCache.remove(taskId);
				if (item) {
					
					QTreeWidgetItem* parent = item->parent();
					if (parent) {
						parent->removeChild(item);
					}
					else {
						int index = m_taskTree->indexOfTopLevelItem(item);
						if (index >= 0) {
							m_taskTree->takeTopLevelItem(index);
						}
					}
					delete item;
				}
				
				if (m_taskManager && m_taskManager->getTask(taskId)) {
					if (!m_taskManager->removeTask(taskId)) {
						qWarning() << "TaskListPanel: Failed to remove task from TaskManager after archive:" << taskId;
						
						if (!m_pendingRemoveRetryIds.contains(taskId)) {
							m_pendingRemoveRetryIds.append(taskId);
						}
					}
				}
			}
			m_taskTree->blockSignals(false);
			setBatchLoading(false);
			
			
			m_selectedTaskIds.clear();

			
			if (m_archiveLoaded) {
				reloadArchiveAfterChange();
			}
			else {
				int archivedCount = m_taskRepository->getArchivedTaskCount();
				setArchivedTaskCount(archivedCount);
			}

			
			clearItemSelectionBackground();
			m_taskTree->viewport()->update();
			if (m_progressView) {
				m_progressView->clear();
			}
			m_lastDisplayedTaskId.clear();
			emit taskSelected(QString());
			updateButtonStates();
			emit databaseChanged();
		});
}

void TaskListPanel::addLogEntry(const QString& message, LogType type)
{
	if (!m_logViewDialog) return;

	LogViewDialog::LogType dlgType;
	switch (type) {
	case LogType::Warning:
		dlgType = LogViewDialog::LogType::Warning;
		break;
	case LogType::Error:
		dlgType = LogViewDialog::LogType::Error;
		break;
	case LogType::Fatal:
		dlgType = LogViewDialog::LogType::Fatal;
		break;
	default:
		dlgType = LogViewDialog::LogType::Info;
		break;
	}
	m_logViewDialog->addLogEntry(message, dlgType);
}

void HardDeleteWorker::doWork()
{
	
	
	ShardManager::ThreadDbScope dbScope( true);

	int totalDeleted = 0;
	int totalTasks = m_taskIds.size();

	auto& sm = ShardManager::instance();
	QList<QSqlDatabase> threadDbs = sm.getThreadLocalDatabases();

	struct DbConn {
		QString connName;
		QString dbPath;
	};
	QList<DbConn> conns;
	QSet<QString> seenPaths;
	QStringList tempConnNames;
	
	QStringList allConnNames;
	for (const QSqlDatabase& db : threadDbs) {
		if (!db.isValid() || !db.isOpen()) continue;
		QString path = db.databaseName();
		if (seenPaths.contains(path)) continue;
		if (!m_dbPaths.contains(path)) continue;
		seenPaths.insert(path);
		DbConn c;
		c.dbPath = path;
		c.connName = db.connectionName();
		conns.append(c);
		allConnNames.append(c.connName);
	}
	
	
	threadDbs.clear();

	for (const QString& dbPath : m_dbPaths) {
		if (seenPaths.contains(dbPath)) continue;
		QSqlDatabase tempDb = sm.createTemporaryConnection(dbPath, "harddelete");
		if (tempDb.isValid() && tempDb.isOpen()) {
			DbConn c;
			c.dbPath = dbPath;
			c.connName = tempDb.connectionName();
			conns.append(c);
			seenPaths.insert(dbPath);
			tempConnNames.append(tempDb.connectionName());
			allConnNames.append(tempDb.connectionName());
		}
	}

	int totalDbPaths = conns.size();
	int scanSteps = totalDbPaths + conns.size();
	int scanCurrent = 0;

	auto buildInClause = [](int count) -> QString {
		QStringList ph;
		ph.reserve(count);
		for (int i = 0; i < count; ++i) ph << "?";
		return ph.join(",");
		};

	QHash<QString, int> taskToConn;
	QHash<QString, int> taskFileCount;
	int grandTotalFiles = 0;
	QStringList failedShardNames;  

	for (int ci = 0; ci < conns.size(); ++ci) {
		if (isCancelled()) break;
		
		if (sm.isShardBeingDeleted()) break;
		emit scanProgress(scanCurrent, scanSteps);
		QSqlDatabase db = QSqlDatabase::database(conns[ci].connName);
		if (!db.isOpen()) { ++scanCurrent; continue; }

		for (int batch = 0; batch < m_taskIds.size(); batch += IN_BATCH_SIZE) {
			int batchCount = qMin(IN_BATCH_SIZE, m_taskIds.size() - batch);
			QString inClause = buildInClause(batchCount);

			QSqlQuery findTasks(db);
			findTasks.prepare(QString("SELECT id FROM tasks WHERE id IN (%1)").arg(inClause));
			for (int i = batch; i < batch + batchCount; ++i)
				findTasks.addBindValue(m_taskIds[i]);
			if (findTasks.exec()) {
				while (findTasks.next()) {
					taskToConn.insert(findTasks.value(0).toString(), ci);
				}
			}
			else {
				qWarning() << "HardDeleteWorker: Scan query (findTasks) failed for shard:"
					<< db.databaseName() << findTasks.lastError().text();
				failedShardNames.append(QFileInfo(db.databaseName()).fileName());
			}
		}

		for (int batch = 0; batch < m_taskIds.size(); batch += IN_BATCH_SIZE) {
			int batchCount = qMin(IN_BATCH_SIZE, m_taskIds.size() - batch);
			QString inClause = buildInClause(batchCount);

			QSqlQuery countQ(db);
			countQ.prepare(QString(
				"SELECT task_id, COUNT(*) FROM file_records WHERE task_id IN (%1) GROUP BY task_id").arg(inClause));
			for (int i = batch; i < batch + batchCount; ++i)
				countQ.addBindValue(m_taskIds[i]);
			if (countQ.exec()) {
				while (countQ.next()) {
					int cnt = countQ.value(1).toInt();
					taskFileCount.insert(countQ.value(0).toString(), cnt);
					grandTotalFiles += cnt;
				}
			}
			else {
				qWarning() << "HardDeleteWorker: Scan query (countFiles) failed for shard:"
					<< db.databaseName() << countQ.lastError().text();
				
			}
		}
		++scanCurrent;
	}

	int totalDeleteSteps = 0;
	for (const QString& taskId : m_taskIds) {
		int fc = taskFileCount.value(taskId, 0);
		int batches = (fc > 0) ? qMin(fc, FILE_DELETE_BATCHES) : 0;
		totalDeleteSteps += batches + 1;
	}
	if (totalDeleteSteps == 0) totalDeleteSteps = totalTasks;

	emit scanFinished(scanSteps, totalDeleteSteps);
	emit progress(0, totalTasks, 0, grandTotalFiles, 0, totalDeleteSteps);

	int cumulativeDeletedFiles = 0;
	int cumulativeDeleteSteps = 0;

	QHash<int, QStringList> connToTasks;
	for (auto it = taskToConn.constBegin(); it != taskToConn.constEnd(); ++it) {
		connToTasks[it.value()].append(it.key());
	}

	int processedTasks = 0;

	
	
	QList<int> modifiedConns;

	for (auto it = connToTasks.constBegin(); it != connToTasks.constEnd(); ++it) {
		if (isCancelled()) break;
		int ci = it.key();
		const QStringList& shardTaskIds = it.value();
		QSqlDatabase db = QSqlDatabase::database(conns[ci].connName);
		if (!db.isOpen()) continue;

		for (const QString& taskId : shardTaskIds) {
			if (isCancelled()) break;

			sm.touchThreadConnection(conns[ci].connName);

			processedTasks++;

			
			if (!db.transaction()) {
				qWarning() << "HardDeleteWorker: Failed to begin transaction for task:" << taskId;
				continue;
			}

			bool taskDeleteOk = true;
			int fileCount = taskFileCount.value(taskId, 0);

			if (fileCount > 0) {
				int batches = qMin(fileCount, FILE_DELETE_BATCHES);
				int batchSize = (fileCount + batches - 1) / batches;
				batchSize = qBound(1, batchSize, 10000);

				for (int b = 0; b < batches; ++b) {
					if (isCancelled()) break;

					QSqlQuery delFiles(db);
					delFiles.prepare(QString(
						"DELETE FROM file_records WHERE rowid IN "
						"(SELECT rowid FROM file_records WHERE task_id = ? LIMIT %1)").arg(batchSize));
					delFiles.addBindValue(taskId);
					if (delFiles.exec()) {
						int affected = delFiles.numRowsAffected();
						cumulativeDeletedFiles += affected;
						if (affected == 0) break;
					}
					++cumulativeDeleteSteps;

					emit progress(processedTasks, totalTasks,
						cumulativeDeletedFiles, grandTotalFiles,
						cumulativeDeleteSteps, totalDeleteSteps);
				}
			}

			if (isCancelled()) {
				db.rollback();
				break;
			}

			{
				QSqlQuery delSub(db);
				delSub.prepare("DELETE FROM subtask_time_records WHERE task_id = ?");
				delSub.addBindValue(taskId);
				if (!delSub.exec()) {
					qWarning() << "Hard delete: Failed to delete subtask_time_records for task:" << taskId << delSub.lastError().text();
					taskDeleteOk = false;
				}
			}

			{
				QSqlQuery delTask(db);
				delTask.prepare("DELETE FROM tasks WHERE id = ?");
				delTask.addBindValue(taskId);
				if (delTask.exec() && delTask.numRowsAffected() > 0) {
					
				}
				else {
					taskDeleteOk = false;
				}
			}

			++cumulativeDeleteSteps;
			emit progress(processedTasks, totalTasks,
				cumulativeDeletedFiles, grandTotalFiles,
				cumulativeDeleteSteps, totalDeleteSteps);

			
			if (taskDeleteOk) {
				if (db.commit()) {
					totalDeleted++;
					if (!modifiedConns.contains(ci)) {
						modifiedConns.append(ci);
					}
				}
				else {
					qWarning() << "HardDeleteWorker: Failed to commit for task:" << taskId
						<< db.lastError().text();
					db.rollback();
					failedShardNames.append(QFileInfo(db.databaseName()).fileName());
				}
			}
			else {
				
				db.rollback();
				failedShardNames.append(QFileInfo(db.databaseName()).fileName());
			}

			
			
			
			emit pendingDbSaveRetryRequested();
		}

		if (isCancelled()) break;
	}

	if (isCancelled()) {
		
		for (const QString& connName : allConnNames) {
			if (tempConnNames.contains(connName)) {
				sm.releaseTemporaryConnection(connName);
			}
			else {
				{
					QSqlDatabase db = QSqlDatabase::database(connName);
					if (db.isValid() && db.isOpen()) {
						{
							QSqlQuery query(db);
							query.exec("PRAGMA wal_checkpoint(PASSIVE)");
						}
						db.close();
					}
				}
				QSqlDatabase::removeDatabase(connName);
				sm.unregisterThreadConnection(connName);
			}
		}

		m_deletedCount.storeRelease(totalDeleted);
		m_preservedCount.storeRelease(totalTasks - totalDeleted);
		emit cancelled();
		return;
	}

	emit deletionCompleted();

	m_deletedCount.storeRelease(totalDeleted);
	m_preservedCount.storeRelease(totalTasks - totalDeleted);
	{
		QMutexLocker locker(&m_failedShardNamesMutex);
		m_failedShardNames = failedShardNames;
	}

	if (cumulativeDeleteSteps < totalDeleteSteps) {
		emit progress(totalTasks, totalTasks, cumulativeDeletedFiles, grandTotalFiles,
			totalDeleteSteps, totalDeleteSteps);
	}

	emit finished(totalDeleted);

	
	
	
	
	if (totalDeleted > 0) {
		for (int ci : modifiedConns) {
			if (isCancelled()) break;
			if (sm.isShardBeingDeleted()) break;
			QSqlDatabase db = QSqlDatabase::database(conns[ci].connName);
			if (!db.isOpen()) continue;

			
			qint64 freelistCount = 0;
			{
				QSqlQuery q(db);
				if (q.exec("PRAGMA freelist_count") && q.next()) {
					freelistCount = q.value(0).toLongLong();
				}
			}
			if (freelistCount > 0) {
				QSqlQuery vacuumQ(db);
				QString sql = QString("PRAGMA incremental_vacuum(%1)").arg(freelistCount);
				vacuumQ.exec(sql);
			}
		}
	}

	
	
	
	emit pendingDbSaveRetryRequested();

	if (isCancelled()) {
		
		
		emit cancelled();
	}
	else {
		emit vacuumFinished();
	}

	
	for (const QString& connName : allConnNames) {
		if (tempConnNames.contains(connName)) {
			sm.releaseTemporaryConnection(connName);
		}
		else {
			
			
			{
				QSqlDatabase db = QSqlDatabase::database(connName);
				if (db.isValid() && db.isOpen()) {
					db.close();
				}
			} 
			QSqlDatabase::removeDatabase(connName);
			
			sm.unregisterThreadConnection(connName);
		}
	}
}

#include "tasklistpanel.moc"
