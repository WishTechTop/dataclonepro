/*
 * DataClonePro - Progress View Implementation
 * Copyright (C) 2026
 */

#include "progressview.h"
#include "paginationutils.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include "visibletabwidget.h"
#include <QTableWidget>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QEvent>
#include <QTimer>
#include <QScrollBar>
#include <QResizeEvent>
#include <QPointer>
#include <QDateTime>
#include <QElapsedTimer>
#include <QThread>
#include <QtConcurrent>
#include <algorithm>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QMenu>
#include <QApplication>
#include <QClipboard>
#include <QLocale>

namespace {
	
	static QString fmtNum(qint64 n) { return QLocale().toString(n); }
	static QString fmtNum(int n) { return QLocale().toString(n); }

	const int RowSelectedRole = Qt::UserRole + 200;
	const int RowSelectedColorRole = Qt::UserRole + 201;

	const char* checksumAlgoName(ChecksumAlgorithm algo)
	{
		switch (algo) {
		case ChecksumAlgorithm::MD5:      return "MD5";
		case ChecksumAlgorithm::XXH64:    return "XXH64";
		case ChecksumAlgorithm::XXH3:     return "XXH3";
		case ChecksumAlgorithm::XXH128:   return "XXH128";
		case ChecksumAlgorithm::BLAKE3:   return "BLAKE3";
		case ChecksumAlgorithm::SHA256:   return "SHA-256";
		case ChecksumAlgorithm::FileSize: return "FileSize";
		}
		return "XXH64";
	}

	class CleanRowDelegate : public QStyledItemDelegate
	{
	public:
		using QStyledItemDelegate::QStyledItemDelegate;
		void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
		{
			QStyleOptionViewItem opt = option;
			opt.state &= ~QStyle::State_HasFocus;
			opt.state &= ~QStyle::State_MouseOver;

			
			QVariant selVar = index.data(RowSelectedRole);
			if (selVar.isValid() && selVar.toBool()) {
				QVariant colorVar = index.data(RowSelectedColorRole);
				QColor selColor = colorVar.isValid() ? colorVar.value<QColor>() : QColor("#6e4c9e");
				painter->fillRect(opt.rect, selColor);
			}

			QStyledItemDelegate::paint(painter, opt, index);
		}
	};
} 

ProgressView::ProgressView(QWidget* parent)
	: QWidget(parent)
	, m_tabWidget(nullptr)
{
	setupUI();
}

ProgressView::~ProgressView()
{
	m_pendingLazyFetches.erase(
		std::remove_if(m_pendingLazyFetches.begin(), m_pendingLazyFetches.end(),
			[](const QFuture<void>& f) { return f.isFinished(); }),
		m_pendingLazyFetches.end());

	for (auto& future : m_pendingLazyFetches) {
		if (!future.isFinished()) {
			QElapsedTimer timer;
			timer.start();
			while (!future.isFinished() && timer.elapsed() < 2000) {
				QThread::msleep(20);
			}
			if (!future.isFinished()) {
				qWarning() << "ProgressView: Background task did not finish in 2s during destruction";
			}
		}
	}
	m_pendingLazyFetches.clear();

	for (auto it = m_tableScrollBarTimers.begin(); it != m_tableScrollBarTimers.end(); ++it) {
		if (it.value()) {
			it.value()->stop();
			it.value()->deleteLater();
		}
	}
	m_tableScrollBarTimers.clear();

	stopRowRevealAnimation();

	
	
	
	
	for (QTableWidget* table : m_tables) {
		if (table) {
			table->disconnect(this);
			if (table->verticalScrollBar()) {
				table->verticalScrollBar()->disconnect(this);
			}
		}
	}
	m_tableScrollBarVisible.clear();
	m_tables.clear();
}

void ProgressView::setupUI()
{

	setStyleSheet(R"(
        ProgressView { background-color: #1e1e1e; }
        QTabWidget { background-color: #1e1e1e; }
        QTabWidget::pane { background-color: #1e1e1e; border: 1px solid #3c3c3c; }
        QTableWidget { background-color: #1e1e1e; }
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

	QVBoxLayout* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);

	m_tabWidget = new VisibleTabWidget(this);
	m_tabWidget->setDocumentMode(true);
	m_tabWidget->setStyleSheet(R"(
		QTabWidget { background-color: #1e1e1e; }
		QTabWidget::pane { background-color: #1e1e1e; border: none; }
		QTabWidget > QTabBar {
			background-color: #1e1e1e;
		}
		QTabBar {
			background-color: #1e1e1e;
			border: none;
			qproperty-drawBase: 0;
		}
		QTabBar::tab {
			background-color: #2d2d2d;
			color: #808080;
			padding: 8px 16px;
			border: none;
			min-width: 60px;
		}
		QTabBar::tab:selected {
			background-color: #1e1e1e;
			color: #cccccc;
			border-top: 2px solid #7c4dff;
		}
		QTabBar::tab:hover:!selected {
			background-color: #383838;
		}
	)");
	layout->addWidget(m_tabWidget);

	connect(m_tabWidget, &QTabWidget::currentChanged, this, &ProgressView::onTabChanged);

	m_tabWidget->blockSignals(true);

	for (int i = 0; i < MAX_SUBTASK_TABS; ++i) {
		QTableWidget* table = createCopyTable();
		QWidget* container = createTableContainer(table, i);
		m_tables.append(table);
		QString tabName = (i == 0) ? tr("Files") : tr("Clone %1").arg(i + 1);
		m_tabWidget->addTab(container, tabName);
		m_currentPages[i] = 0;
		updatePaginationWidget(i, 0);
		m_tabWidget->setTabVisible(i, i == 0);
	}

	m_tabWidget->blockSignals(false);

	QTimer::singleShot(100, this, [this]() {
		initializeAllTableColumnWidths();
		});

	m_summaryText = tr("No task selected");
}

QTableWidget* ProgressView::createCopyTable()
{
	QTableWidget* table = new QTableWidget(this);
	table->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	table->setColumnCount(7);
	table->setHorizontalHeaderLabels({
		tr("No."),
		tr("File Name"),
		tr("Format"),
		tr("Size"),
		tr("Checksum"),
		tr("Progress"),
		tr("Status")
		});

	table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
	table->horizontalHeader()->setStretchLastSection(true);
	table->horizontalHeader()->setMinimumSectionSize(30);
	table->horizontalHeader()->setDefaultAlignment(Qt::AlignCenter);
	table->verticalHeader()->setVisible(false);
	table->setAlternatingRowColors(true);
	table->setSelectionBehavior(QAbstractItemView::SelectRows);
	table->setSelectionMode(QAbstractItemView::NoSelection);
	table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	table->setCornerButtonEnabled(false);
	table->setFocusPolicy(Qt::NoFocus);
	table->setTextElideMode(Qt::ElideRight);
	table->setItemDelegate(new CleanRowDelegate(table));
	table->setStyleSheet("QTableWidget { background-color: #1e1e1e; } QTableCornerButton::section { background-color: #1e1e1e; border: none; } QTableWidget::item:hover { background-color: transparent; } QTableWidget::item:focus { background-color: transparent; border: none; outline: none; }");
	table->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
	table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

	
	connect(table, &QTableWidget::cellClicked, this, [this, table](int row, int) {
		if (!m_interactive) return;
		
		QTableWidgetItem* nameItem = table->item(row, 1);
		if (!nameItem || nameItem->text().isEmpty()) return;
		selectRow(table, row);
	});

	
	table->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(table, &QTableWidget::customContextMenuRequested, this, [this, table](const QPoint& pos) {
		showFileRowContextMenu(table, pos);
	});

	setupTableScrollBarFade(table);
	return table;
}

void ProgressView::prepareEmptyRows(QTableWidget* table, int rowCount)
{
	
	
	table->setUpdatesEnabled(false);
	int oldRowCount = table->rowCount();
	if (oldRowCount != rowCount) {
		table->setRowCount(rowCount);
	}
	
	for (int i = 0; i < rowCount; ++i) {
		for (int col = 0; col < table->columnCount(); ++col) {
			QTableWidgetItem* item = table->item(i, col);
			if (!item) {
				item = new QTableWidgetItem();
				table->setItem(i, col, item);
			} else {
				item->setText(QString());
				item->setForeground(QColor("#e0e0e0"));
			}
			
			if (col == 2 || col == 4 || col == 5 || col == 6) {
				item->setTextAlignment(Qt::AlignCenter);
			} else if (col == 3) {
				item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
			}
		}
	}
	table->setUpdatesEnabled(true);
}

void ProgressView::setSubTasks(const QList<SubTaskProgress>& subTasks, bool parallelCopy)
{
	stopRowRevealAnimation();

	m_interactive = false;

	m_lazyMode = false;
	m_pageFetcher = nullptr;
	m_lazyTabInfos.clear();
	m_tabChecksumTypes.clear();
	m_pendingFetchPages.clear();

	resetSpeedCalculation();

	m_completionSummary.clear();
	m_parallelCopy = parallelCopy;
	m_currentSubTaskIndex = -1;

	if (!m_parallelCopy) {
		for (int i = 0; i < subTasks.size(); ++i) {
			const SubTaskProgress& st = subTasks[i];
			bool hasActiveFile = false;
			bool allCompleted = true;
			for (const FileProgress& fp : st.copyFiles) {
				if (fp.status == FileStatus::Copying || fp.status == FileStatus::Verifying) {
					hasActiveFile = true;
					break;
				}
				if (fp.status != FileStatus::Completed && fp.status != FileStatus::Skipped && fp.status != FileStatus::Failed) {
					allCompleted = false;
				}
			}
			if (hasActiveFile) {
				m_currentSubTaskIndex = i;
				break;
			}
			if (!allCompleted && !st.copyFiles.isEmpty()) {
				m_currentSubTaskIndex = i;
				break;
			}
		}
	}

	int newCount = qMin(subTasks.size(), MAX_SUBTASK_TABS);

	m_tabWidget->blockSignals(true);

	for (int i = 0; i < MAX_SUBTASK_TABS; ++i) {
		bool visible = (i < newCount);
		m_tabWidget->setTabVisible(i, visible);
		if (visible) {
			const SubTaskProgress& st = subTasks[i];
			m_tabWidget->setTabText(i, st.name);
			m_tabChecksumTypes[i] = st.checksumType;
			m_totalPages.remove(i);
			updateChecksumHeader(i, st.checksumType);
			if (st.type == SubTaskType::Copy) {
				updateCopyTableInPlace(m_tables[i], st.copyFiles, st.checksumType, i);
			}
		}
		else {
			m_currentPages.remove(i);
			m_totalPages.remove(i);
		}
	}

	if (newCount == 0) {
		m_tabWidget->setTabVisible(0, true);
		m_tabWidget->setTabText(0, tr("Files"));
		m_currentPages[0] = 0;
		m_totalPages.clear();
		updatePaginationWidget(0, 0);
		m_tables[0]->setRowCount(0);
	}

	m_tabWidget->blockSignals(false);

	if (m_tabWidget->currentIndex() != 0) {
		m_tabWidget->setCurrentIndex(0);
	}

	m_subTasks = subTasks;

	m_taskEndTime = QDateTime();
	QDateTime earliestStart;
	QDateTime latestEnd;
	for (const SubTaskProgress& st : subTasks) {
		if (st.timeInfo.startTime.isValid()) {
			if (!earliestStart.isValid() || st.timeInfo.startTime < earliestStart) {
				earliestStart = st.timeInfo.startTime;
			}
		}
		if (st.timeInfo.endTime.isValid()) {
			if (!latestEnd.isValid() || st.timeInfo.endTime > latestEnd) {
				latestEnd = st.timeInfo.endTime;
			}
		}
	}
	m_taskStartTime = earliestStart;
	if (latestEnd.isValid()) {
		m_taskEndTime = latestEnd;
	}

	QTimer::singleShot(0, this, [this]() {
		initializeAllTableColumnWidths();
	});

	updateSummary();
}

void ProgressView::updateCopyProgress(int subTaskIndex, const QList<FileProgress>& files)
{
	if (subTaskIndex < 0 || subTaskIndex >= m_subTasks.size()) return;
	if (subTaskIndex >= m_tables.size()) return;

	m_subTasks[subTaskIndex].copyFiles = files;
	populateCopyTable(m_tables[subTaskIndex], files, m_subTasks[subTaskIndex].checksumType, subTaskIndex);
	updateSummary();
}

void ProgressView::setFileList(const QList<FileProgress>& files)
{

	SubTaskProgress st;
	st.type = SubTaskType::Copy;
	st.name = tr("Clone 1");
	st.copyFiles = files;
	if (!files.isEmpty()) {
		st.checksumType = files[0].checksumType;
	}
	setSubTasks({ st });
}

void ProgressView::setSubTasksLazy(const QList<LazyTabInfo>& tabInfos, const PageFetcher& pageFetcher)
{
	stopRowRevealAnimation();

	m_interactive = true;

	m_lazyMode = true;
	m_pageFetcher = pageFetcher;
	m_lazyTabInfos = tabInfos;
	m_tabChecksumTypes.clear();
	m_loadedTabs.clear();
	m_subTasks.clear();

	resetSpeedCalculation();

	int newTabCount = qMin(tabInfos.size(), MAX_SUBTASK_TABS);

	m_tabWidget->blockSignals(true);

	for (int i = 0; i < MAX_SUBTASK_TABS; ++i) {
		bool visible = (i < newTabCount);
		m_tabWidget->setTabVisible(i, visible);
		if (visible) {
			m_tabWidget->setTabText(i, tabInfos[i].name);
			m_tabChecksumTypes[i] = tabInfos[i].checksumType;
			m_currentPages[i] = 0;
			int totalPages = (tabInfos[i].totalFileCount + m_pageSize - 1) / m_pageSize;
			if (totalPages < 1) totalPages = 1;
			m_totalPages[i] = totalPages;
			m_tables[i]->setRowCount(0);
			updateChecksumHeader(i, tabInfos[i].checksumType);
		}
	}

	if (newTabCount == 0) {
		m_tabWidget->setTabVisible(0, true);
		m_tabWidget->setTabText(0, tr("Files"));
		m_currentPages[0] = 0;
		m_totalPages.clear();
		updatePaginationWidget(0, 0);
		m_tables[0]->setRowCount(0);
	}

	populateLazyPage(0);
	m_loadedTabs.insert(0);

	m_tabWidget->blockSignals(false);

	if (m_tabWidget->currentIndex() != 0) {
		m_tabWidget->setCurrentIndex(0);
	}

	QTimer::singleShot(0, this, [this]() {
		initializeAllTableColumnWidths();
	});

	int totalFiles = 0;
	qint64 totalSize = 0;
	for (const LazyTabInfo& info : tabInfos) {
		totalFiles += info.totalFileCount;
		totalSize += info.totalFileSize;
	}
	m_summaryText = tr("Files: %1 | Size: %2")
		.arg(fmtNum(totalFiles))
		.arg(formatSize(totalSize));
	emit summaryChanged(m_summaryText);
}

void ProgressView::setSubTasksLazyDeferred(const QList<LazyTabInfo>& tabInfos, const PageFetcher& pageFetcher)
{
	stopRowRevealAnimation();

	m_interactive = true;

	m_lazyMode = true;
	m_pageFetcher = pageFetcher;
	m_lazyTabInfos = tabInfos;
	m_loadedTabs.clear();
	m_subTasks.clear();
	m_tabChecksumTypes.clear();

	resetSpeedCalculation();

	int newTabCount = qMin(tabInfos.size(), MAX_SUBTASK_TABS);

	m_tabWidget->blockSignals(true);

	for (int i = 0; i < MAX_SUBTASK_TABS; ++i) {
		bool visible = (i < newTabCount);
		m_tabWidget->setTabVisible(i, visible);
		if (visible) {
			m_tabWidget->setTabText(i, tabInfos[i].name);
			m_tabChecksumTypes[i] = tabInfos[i].checksumType;
			m_currentPages[i] = 0;
			m_totalPages[i] = 1;
			updatePaginationWidget(i, 0);
			m_tables[i]->setRowCount(0);
			updateChecksumHeader(i, tabInfos[i].checksumType);
		}
	}

	if (newTabCount == 0) {
		m_tabWidget->setTabVisible(0, true);
		m_tabWidget->setTabText(0, tr("Files"));
		m_currentPages[0] = 0;
		m_totalPages.clear();
		updatePaginationWidget(0, 0);
		m_tables[0]->setRowCount(0);
	}

	m_tabWidget->blockSignals(false);

	if (m_tabWidget->currentIndex() != 0 && newTabCount > 0) {
		m_tabWidget->setCurrentIndex(0);
	}

	if (!m_completionSummary.isEmpty()) {
		m_summaryText = m_completionSummary;
	} else {
		m_summaryText = tr("No task selected");
	}
	emit summaryChanged(m_summaryText);

	QTimer::singleShot(0, this, [this]() {
		initializeAllTableColumnWidths();
	});
}

void ProgressView::updateLazyTabCounts(const QList<LazyTabInfo>& tabInfos)
{
	if (!m_lazyMode) return;

	m_lazyTabInfos = tabInfos;

	
	for (int i = 0; i < tabInfos.size() && i < m_tables.size(); ++i) {
		int totalPages = (tabInfos[i].totalFileCount + m_pageSize - 1) / m_pageSize;
		if (totalPages < 1) totalPages = 1;
		m_totalPages[i] = totalPages;
	}

	
	int currentTab = m_tabWidget->currentIndex();
	if (currentTab >= 0 && currentTab < m_tables.size()) {
		populateLazyPage(currentTab);
		m_loadedTabs.insert(currentTab);
	}

	if (!m_completionSummary.isEmpty()) {
		m_summaryText = m_completionSummary;
		emit summaryChanged(m_summaryText);
	}
	else if (m_currentSubTaskIndex >= 0 && m_currentSubTaskIndex < m_lazyTabInfos.size()) {
		const LazyTabInfo& info = m_lazyTabInfos[m_currentSubTaskIndex];
		if (info.totalFileCount > 0) {
			m_summaryText = tr("Files: %1 | Size: %2")
				.arg(fmtNum(info.totalFileCount))
				.arg(formatSize(info.totalFileSize));
			emit summaryChanged(m_summaryText);
		}
	}
	else {
		int totalFiles = 0;
		qint64 totalSize = 0;
		for (const LazyTabInfo& info : tabInfos) {
			totalFiles += info.totalFileCount;
			totalSize += info.totalFileSize;
		}
		if (totalFiles > 0) {
			m_summaryText = tr("Files: %1 | Size: %2")
				.arg(fmtNum(totalFiles))
				.arg(formatSize(totalSize));
			emit summaryChanged(m_summaryText);
		}
	}
}

void ProgressView::updateLazyTabCountsWithData(const QList<LazyTabInfo>& tabInfos,
                                                 const QList<FileProgress>& firstPageData,
                                                 ChecksumAlgorithm checksumType)
{
	if (!m_lazyMode) return;

	m_lazyTabInfos = tabInfos;

	
	for (int i = 0; i < tabInfos.size() && i < m_tables.size(); ++i) {
		int totalPages = (tabInfos[i].totalFileCount + m_pageSize - 1) / m_pageSize;
		if (totalPages < 1) totalPages = 1;
		m_totalPages[i] = totalPages;
	}

	
	int currentTab = m_tabWidget->currentIndex();
	if (currentTab < 0) currentTab = 0;
	if (currentTab < m_tables.size()) {
		if (currentTab == 0 && !firstPageData.isEmpty()) {
			
			int totalItems = (currentTab < tabInfos.size()) ? tabInfos[currentTab].totalFileCount : 0;
			QTableWidget* table = m_tables[currentTab];
			int dataRows = firstPageData.size();

			table->setUpdatesEnabled(false);

			
			if (table->rowCount() != dataRows) {
				table->setRowCount(dataRows);
			}

			for (int i = 0; i < dataRows; ++i) {
				const FileProgress& fp = firstPageData[i];

				
				auto ensureItem = [&](int row, int col) -> QTableWidgetItem* {
					QTableWidgetItem* item = table->item(row, col);
					if (!item) {
						item = new QTableWidgetItem();
						table->setItem(row, col, item);
					}
					return item;
				};

				ensureItem(i, 0)->setText(QString::number(i + 1));
				ensureItem(i, 1)->setText(fp.fileName);
				ensureItem(i, 1)->setToolTip(fp.fileName);

				QTableWidgetItem* fmtItem = ensureItem(i, 2);
				fmtItem->setText(fp.format);
				fmtItem->setTextAlignment(Qt::AlignCenter);

				QTableWidgetItem* sizeItem = ensureItem(i, 3);
				sizeItem->setText(formatSize(fp.size));
				sizeItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);

				QString checksumStr;
				if (checksumType == ChecksumAlgorithm::FileSize) {
					if (fp.status == FileStatus::Completed) {
						checksumStr = formatChecksumDisplay(QString::number(fp.size), checksumType);
					}
				} else {
					if ((fp.status == FileStatus::Completed || fp.status == FileStatus::Skipped) && !fp.checksum.isEmpty()) {
						checksumStr = fp.checksum;
					}
				}
				QTableWidgetItem* csItem = ensureItem(i, 4);
				csItem->setText(checksumStr);
				csItem->setTextAlignment(Qt::AlignCenter);
				applyChecksumFont(csItem, checksumStr);

				QTableWidgetItem* progItem = ensureItem(i, 5);
				progItem->setText(QString("%1%").arg(fp.getWorkProgressPercent(checksumType != ChecksumAlgorithm::FileSize), 0, 'f', 1));
				progItem->setTextAlignment(Qt::AlignCenter);

				QTableWidgetItem* statusItem = ensureItem(i, 6);
				statusItem->setText(statusToString(fp.status));
				statusItem->setTextAlignment(Qt::AlignCenter);

				QColor statusColor;
				switch (fp.status) {
				case FileStatus::Completed: statusColor = QColor("#e8a855"); break;
				case FileStatus::Failed: statusColor = QColor("#f14c4c"); break;
				case FileStatus::Copying:
				case FileStatus::Verifying: statusColor = QColor("#7c4dff"); break;
				case FileStatus::Skipped: statusColor = QColor("#969696"); break;
				default: statusColor = QColor("#808080"); break;
				}
				statusItem->setForeground(statusColor);
			}

			
			for (int i = 0; i < dataRows; ++i) {
				table->hideRow(i);
			}

			table->setUpdatesEnabled(true);
			updatePaginationWidget(currentTab, totalItems);
			m_loadedTabs.insert(currentTab);
			
			animateRowsReveal(table, dataRows);
		} else {
			
			populateLazyPage(currentTab);
			m_loadedTabs.insert(currentTab);
		}
	}

	
	
	
	for (int i = 0; i < tabInfos.size() && i < m_tables.size(); ++i) {
		if (i == currentTab) continue;  
		if (m_loadedTabs.contains(i) && tabInfos[i].totalFileCount > 0) {
			
			populateLazyPage(i);
		}
	}
	if (!m_completionSummary.isEmpty()) {
		m_summaryText = m_completionSummary;
		emit summaryChanged(m_summaryText);
	}
	else if (m_currentSubTaskIndex >= 0 && m_currentSubTaskIndex < m_lazyTabInfos.size()) {
		const LazyTabInfo& info = m_lazyTabInfos[m_currentSubTaskIndex];
		if (info.totalFileCount > 0) {
			int displayTotalFiles = info.totalFileCount;
			int displaySuccessFiles = info.totalFileCount;
			qint64 displayCopiedBytes = info.totalFileSize;
			qint64 displayTotalBytes = info.totalFileSize;
			QDateTime displayStartTime = info.startTime;
			QDateTime displayEndTime = info.endTime;
			double speed = 0.0;
			QString speedStr;
			if (info.avgSpeedMBps > 0) {
				speedStr = formatSpeedMBps(info.avgSpeedMBps);
			} else if (displayStartTime.isValid() && displayEndTime.isValid()) {
				qint64 durationMs = displayStartTime.msecsTo(displayEndTime);
				if (durationMs <= 0) durationMs = 1;
				if (displayCopiedBytes > 0) {
					speed = static_cast<double>(displayCopiedBytes) * 1000.0 / static_cast<double>(durationMs);
					speedStr = formatSpeed(speed);
				} else {
					speedStr = "-";
				}
			} else {
				speedStr = "-";
			}
			m_completionSummary = tr("Files: %1 | Completed: %2 | Failed: %3 | Progress: %4 / %5 | Speed: %6")
				.arg(fmtNum(displayTotalFiles))
				.arg(fmtNum(displaySuccessFiles))
				.arg(0)
				.arg(formatSize(displayCopiedBytes))
				.arg(formatSize(displayTotalBytes))
				.arg(speedStr);
			m_summaryText = m_completionSummary;
			emit summaryChanged(m_summaryText);
		}
	}
	else {
		int totalFiles = 0;
		qint64 totalSize = 0;
		double totalAvgSpeedMBps = 0.0;
		bool hasAvgSpeed = false;
		for (const LazyTabInfo& info : m_lazyTabInfos) {
			totalFiles += info.totalFileCount;
			totalSize += info.totalFileSize;
			if (info.avgSpeedMBps > 0) {
				totalAvgSpeedMBps += info.avgSpeedMBps;
				hasAvgSpeed = true;
			}
		}
		if (totalFiles > 0) {
			double speed = 0.0;
			QString speedStr;
			if (hasAvgSpeed) {
				speedStr = formatSpeedMBps(totalAvgSpeedMBps);
			} else {
				QDateTime earliestStart, latestEnd;
				for (const LazyTabInfo& info : m_lazyTabInfos) {
					if (info.startTime.isValid()) {
						if (!earliestStart.isValid() || info.startTime < earliestStart)
							earliestStart = info.startTime;
					}
					if (info.endTime.isValid()) {
						if (!latestEnd.isValid() || info.endTime > latestEnd)
							latestEnd = info.endTime;
					}
				}
				if (earliestStart.isValid() && latestEnd.isValid()) {
					qint64 durationMs = earliestStart.msecsTo(latestEnd);
					if (durationMs <= 0) durationMs = 1;
					if (totalSize > 0) {
						speed = static_cast<double>(totalSize) * 1000.0 / static_cast<double>(durationMs);
						speedStr = formatSpeed(speed);
					} else {
						speedStr = "-";
					}
				} else {
					speedStr = "-";
				}
			}
			m_completionSummary = tr("Files: %1 | Completed: %2 | Failed: %3 | Progress: %4 / %5 | Speed: %6")
				.arg(fmtNum(totalFiles))
				.arg(fmtNum(totalFiles))
				.arg(0)
				.arg(formatSize(totalSize))
				.arg(formatSize(totalSize))
				.arg(speedStr);
			m_summaryText = m_completionSummary;
			emit summaryChanged(m_summaryText);
		} else if (!m_completionSummary.isEmpty()) {
			m_summaryText = m_completionSummary;
			emit summaryChanged(m_summaryText);
		}
	}
}

void ProgressView::stopRowRevealAnimation()
{
	if (m_revealTimer) {
		m_revealTimer->stop();
		
		if (m_revealTable) {
			for (int i = m_revealNextRow; i < m_revealTotalRows; ++i) {
				m_revealTable->showRow(i);
			}
			m_revealTable = nullptr;
		}
	}
}

void ProgressView::animateRowsReveal(QTableWidget* table, int totalRows)
{
	stopRowRevealAnimation();

	if (!table || totalRows <= 0) return;

	
	

	m_revealTable = table;
	m_revealNextRow = 0;
	m_revealTotalRows = totalRows;

	if (!m_revealTimer) {
		m_revealTimer = new QTimer(this);
		connect(m_revealTimer, &QTimer::timeout, this, [this]() {
			if (!m_revealTable || m_revealNextRow >= m_revealTotalRows) {
				m_revealTimer->stop();
				m_revealTable = nullptr;
				return;
			}
			
			int batchSize = qMax(1, m_revealTotalRows / 20);  
			int end = qMin(m_revealNextRow + batchSize, m_revealTotalRows);
			for (int i = m_revealNextRow; i < end; ++i) {
				m_revealTable->showRow(i);
			}
			m_revealNextRow = end;

			if (m_revealNextRow >= m_revealTotalRows) {
				m_revealTimer->stop();
				m_revealTable = nullptr;
			}
		});
	}

	m_revealTimer->start(25);  
}

void ProgressView::populateLazyPage(int tabIndex)
{
	if (tabIndex < 0 || tabIndex >= m_tables.size()) return;
	if (!m_pageFetcher) return;

	
	const int currentPage = m_currentPages.value(tabIndex, 0);
	const int startRow = getRowStartForPage(currentPage);
	const int limit = m_pageSize;
	const int totalItems = m_lazyTabInfos.value(tabIndex).totalFileCount;
	PageFetcher fetcher = m_pageFetcher;

	
	if (m_pendingFetchPages.value(tabIndex, -1) == currentPage) return;
	m_pendingFetchPages[tabIndex] = currentPage;

	
	QPointer<ProgressView> self(this);
	QFuture<void> future = QtConcurrent::run([self, tabIndex, startRow, limit, currentPage, totalItems, fetcher]() {
		QList<FileProgress> pageFiles = fetcher(tabIndex, startRow, limit);

		
		QMetaObject::invokeMethod(self.data(), [self, tabIndex, startRow, currentPage, totalItems, pageFiles]() {
			if (!self) return;
			
			if (self->m_pendingFetchPages.value(tabIndex, -1) == currentPage) {
				self->m_pendingFetchPages.remove(tabIndex);
			}

			
			if (tabIndex < 0 || tabIndex >= self->m_tables.size()) return;
			if (self->m_currentPages.value(tabIndex, 0) != currentPage) return;

			ChecksumAlgorithm checksumType = self->m_tabChecksumTypes.value(tabIndex, ChecksumAlgorithm::XXH64);
			QTableWidget* table = self->m_tables[tabIndex];
			int dataRows = pageFiles.size();

			table->setUpdatesEnabled(false);

			if (table->rowCount() != dataRows) {
				table->setRowCount(dataRows);
			}

			auto ensureItem = [&](int row, int col) -> QTableWidgetItem* {
				QTableWidgetItem* item = table->item(row, col);
				if (!item) {
					item = new QTableWidgetItem();
					table->setItem(row, col, item);
				}
				return item;
			};

			for (int i = 0; i < dataRows; ++i) {
				int fileIndex = startRow + i;
				const FileProgress& fp = pageFiles[i];

				ensureItem(i, 0)->setText(QString::number(fileIndex + 1));
				ensureItem(i, 1)->setText(fp.fileName);
				ensureItem(i, 1)->setToolTip(fp.fileName);

				QTableWidgetItem* fmtItem = ensureItem(i, 2);
				fmtItem->setText(fp.format);
				fmtItem->setTextAlignment(Qt::AlignCenter);

				QTableWidgetItem* sizeItem = ensureItem(i, 3);
				sizeItem->setText(self->formatSize(fp.size));
				sizeItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);

				QString checksumStr;
				if (checksumType == ChecksumAlgorithm::FileSize) {
					if (fp.status == FileStatus::Completed) {
						checksumStr = formatChecksumDisplay(QString::number(fp.size), checksumType);
					}
				} else {
					if ((fp.status == FileStatus::Completed || fp.status == FileStatus::Skipped) && !fp.checksum.isEmpty()) {
						checksumStr = fp.checksum;
					}
				}
				QTableWidgetItem* csItem = ensureItem(i, 4);
				csItem->setText(checksumStr);
				csItem->setTextAlignment(Qt::AlignCenter);
				self->applyChecksumFont(csItem, checksumStr);

				QTableWidgetItem* progItem = ensureItem(i, 5);
				progItem->setText(QString("%1%").arg(fp.getWorkProgressPercent(checksumType != ChecksumAlgorithm::FileSize), 0, 'f', 1));
				progItem->setTextAlignment(Qt::AlignCenter);

				QTableWidgetItem* statusItem = ensureItem(i, 6);
				statusItem->setText(self->statusToString(fp.status));
				statusItem->setTextAlignment(Qt::AlignCenter);

				QColor statusColor;
				switch (fp.status) {
				case FileStatus::Completed: statusColor = QColor("#e8a855"); break;
				case FileStatus::Failed: statusColor = QColor("#f14c4c"); break;
				case FileStatus::Copying:
				case FileStatus::Verifying: statusColor = QColor("#7c4dff"); break;
				case FileStatus::Skipped: statusColor = QColor("#969696"); break;
				default: statusColor = QColor("#808080"); break;
				}
				statusItem->setForeground(statusColor);
			}

			for (int i = 0; i < dataRows; ++i) {
				table->hideRow(i);
			}

			table->setUpdatesEnabled(true);
			self->updatePaginationWidget(tabIndex, totalItems);
			self->animateRowsReveal(table, dataRows);
		}, Qt::QueuedConnection);
	});
	m_pendingLazyFetches.erase(
		std::remove_if(m_pendingLazyFetches.begin(), m_pendingLazyFetches.end(),
			[](const QFuture<void>& f) { return f.isFinished(); }),
		m_pendingLazyFetches.end());
	m_pendingLazyFetches.append(future);
}

QWidget* ProgressView::createTableContainer(QTableWidget* table, int tabIndex)
{
	QWidget* container = new QWidget(this);
	QVBoxLayout* layout = new QVBoxLayout(container);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);

	layout->addWidget(table, 1);

	PaginationBar* bar = new PaginationBar(container);
	bar->setStyleSheet("background-color: #252526;");
	bar->setGoToPageCallback([this, tabIndex](int page) {
		goToPage(tabIndex, page);
	});
	bar->resetDisabled();
	layout->addWidget(bar);

	m_paginationBars[tabIndex] = bar;

	return container;
}

void ProgressView::populateCopyTable(QTableWidget* table, const QList<FileProgress>& files, ChecksumAlgorithm checksumType, int tabIndex)
{

	int totalItems = files.size();
	int totalPages = (totalItems + m_pageSize - 1) / m_pageSize;
	if (totalPages < 1) totalPages = 1;
	m_totalPages[tabIndex] = totalPages;


	int currentPage = m_currentPages.value(tabIndex, 0);
	if (currentPage >= totalPages) {
		currentPage = totalPages - 1;
		m_currentPages[tabIndex] = currentPage;
	}


	int startRow = getRowStartForPage(currentPage);
	int endRow = getRowEndForPage(currentPage, totalItems);
	int pageItemCount = endRow - startRow;

	table->setUpdatesEnabled(false);

	
	if (table->rowCount() != pageItemCount) {
		table->setRowCount(pageItemCount);
	}

	auto ensureItem = [&](int row, int col) -> QTableWidgetItem* {
		QTableWidgetItem* item = table->item(row, col);
		if (!item) {
			item = new QTableWidgetItem();
			table->setItem(row, col, item);
		}
		return item;
	};

	for (int i = 0; i < pageItemCount; ++i) {
		int fileIndex = startRow + i;
		const FileProgress& fp = files[fileIndex];

		ensureItem(i, 0)->setText(QString::number(fileIndex + 1));
		ensureItem(i, 1)->setText(fp.fileName);
		ensureItem(i, 1)->setToolTip(fp.fileName);

		QTableWidgetItem* fmtItem = ensureItem(i, 2);
		fmtItem->setText(fp.format);
		fmtItem->setTextAlignment(Qt::AlignCenter);

		QTableWidgetItem* sizeItem = ensureItem(i, 3);
		sizeItem->setText(formatSize(fp.size));
		sizeItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);

		QString checksumStr;
		if (checksumType == ChecksumAlgorithm::FileSize) {
			if (fp.status == FileStatus::Completed) {
				checksumStr = formatChecksumDisplay(QString::number(fp.size), checksumType);
			}
		}
		else {
			if ((fp.status == FileStatus::Completed || fp.status == FileStatus::Skipped) && !fp.checksum.isEmpty()) {
				checksumStr = fp.checksum;
			}
		}
		QTableWidgetItem* csItem = ensureItem(i, 4);
		csItem->setText(checksumStr);
		csItem->setTextAlignment(Qt::AlignCenter);
		applyChecksumFont(csItem, checksumStr);

		QTableWidgetItem* progItem = ensureItem(i, 5);
		progItem->setText(QString("%1%").arg(fp.getWorkProgressPercent(checksumType != ChecksumAlgorithm::FileSize), 0, 'f', 1));
		progItem->setTextAlignment(Qt::AlignCenter);

		QTableWidgetItem* statusItem = ensureItem(i, 6);
		statusItem->setText(statusToString(fp.status));
		statusItem->setTextAlignment(Qt::AlignCenter);

		QColor statusColor;
		switch (fp.status) {
		case FileStatus::Completed: statusColor = QColor("#e8a855"); break;
		case FileStatus::Failed: statusColor = QColor("#f14c4c"); break;
		case FileStatus::Copying:
		case FileStatus::Verifying: statusColor = QColor("#7c4dff"); break;
		case FileStatus::Skipped: statusColor = QColor("#969696"); break;
		default: statusColor = QColor("#808080"); break;
		}
		statusItem->setForeground(statusColor);
	}

	table->setUpdatesEnabled(true);


	updatePaginationWidget(tabIndex, totalItems);
}

void ProgressView::updateCopyTableInPlace(QTableWidget* table, const QList<FileProgress>& files, ChecksumAlgorithm checksumType, int tabIndex)
{
	int totalItems = files.size();
	int totalPages = (totalItems + m_pageSize - 1) / m_pageSize;
	if (totalPages < 1) totalPages = 1;


	bool pagesChanged = (m_totalPages.value(tabIndex, 0) != totalPages);
	m_totalPages[tabIndex] = totalPages;

	int currentPage = m_currentPages.value(tabIndex, 0);
	if (currentPage >= totalPages) {
		currentPage = totalPages - 1;
		m_currentPages[tabIndex] = currentPage;
	}


	int activeGlobalIndex = -1;
	for (int i = 0; i < files.size(); ++i) {
		if (files[i].status == FileStatus::Copying || files[i].status == FileStatus::Verifying) {
			activeGlobalIndex = i;
			break;
		}
	}


	if (activeGlobalIndex >= 0) {
		autoSwitchPageIfNeeded(tabIndex, activeGlobalIndex, totalItems);
		currentPage = m_currentPages.value(tabIndex, 0);
	}


	int startRow = getRowStartForPage(currentPage);
	int endRow = getRowEndForPage(currentPage, totalItems);
	int pageItemCount = endRow - startRow;


	if (table->rowCount() != pageItemCount || pagesChanged) {
		populateCopyTable(table, files, checksumType, tabIndex);
		if (activeGlobalIndex >= 0) {
			int activeRow = activeGlobalIndex - startRow;
			if (activeRow >= 0 && activeRow < pageItemCount) {
				QTimer::singleShot(0, this, [this, table, activeRow]() {
					scrollToRowCentered(table, activeRow);
				});
			}
		}
		return;
	}

	int activeRowInPage = -1;

	for (int i = 0; i < pageItemCount; ++i) {
		int fileIndex = startRow + i;
		const FileProgress& fp = files[fileIndex];

		QTableWidgetItem* noItem = table->item(i, 0);
		if (noItem) {
			QString newNo = QString::number(fileIndex + 1);
			if (noItem->text() != newNo) {
				noItem->setText(newNo);
			}
		}

		QTableWidgetItem* progressItem = table->item(i, 5);
		if (progressItem) {
			QString newProgress = QString("%1%").arg(fp.getWorkProgressPercent(checksumType != ChecksumAlgorithm::FileSize), 0, 'f', 1);
			if (progressItem->text() != newProgress) {
				progressItem->setText(newProgress);
			}
		}

		QTableWidgetItem* statusItem = table->item(i, 6);
		if (statusItem) {
			QString newStatus = statusToString(fp.status);
			if (statusItem->text() != newStatus) {
				statusItem->setText(newStatus);

				QColor statusColor;
				switch (fp.status) {
				case FileStatus::Completed: statusColor = QColor("#e8a855"); break;
				case FileStatus::Failed: statusColor = QColor("#f14c4c"); break;
				case FileStatus::Copying:
				case FileStatus::Verifying: statusColor = QColor("#7c4dff"); break;
				case FileStatus::Skipped: statusColor = QColor("#969696"); break;
				default: statusColor = QColor("#808080"); break;
				}
				statusItem->setForeground(statusColor);
			}
		}

		QTableWidgetItem* checksumItem = table->item(i, 4);
		if (checksumItem) {
			QString newChecksumOrDate;
			if (checksumType == ChecksumAlgorithm::FileSize) {
				
				if (fp.status == FileStatus::Completed) {
					newChecksumOrDate = formatChecksumDisplay(QString::number(fp.size), checksumType);
				}
				else {
					newChecksumOrDate = QString();
				}
			}
			else {
				
				if ((fp.status == FileStatus::Completed || fp.status == FileStatus::Skipped) && !fp.checksum.isEmpty()) {
					newChecksumOrDate = fp.checksum;
				}
				else {
					newChecksumOrDate = QString();  
				}
			}

			if (checksumItem->text() != newChecksumOrDate) {
				checksumItem->setText(newChecksumOrDate);
				applyChecksumFont(checksumItem, newChecksumOrDate);
			}
		}

		if (activeRowInPage < 0 && (fp.status == FileStatus::Copying || fp.status == FileStatus::Verifying)) {
			activeRowInPage = i;
		}
	}

	if (activeRowInPage >= 0) {
		scrollToRowCentered(table, activeRowInPage);
	}


	updatePaginationWidget(tabIndex, totalItems);
}



void ProgressView::refreshCurrentTab()
{
	if (!m_tabWidget) return;
	int currentTab = m_tabWidget->currentIndex();
	if (currentTab < 0) return;

	if (m_lazyMode && m_loadedTabs.contains(currentTab)) {
		m_loadedTabs.remove(currentTab);
		populateLazyPage(currentTab);
		m_loadedTabs.insert(currentTab);
	}
}

void ProgressView::clear()
{
	stopRowRevealAnimation();
	m_interactive = false;
	clearRowSelection();

	if (!m_tabWidget) {
		return;
	}

	m_lazyMode = false;
	m_pageFetcher = nullptr;
	m_lazyTabInfos.clear();
	m_tabChecksumTypes.clear();
	m_loadedTabs.clear();
	m_pendingFetchPages.clear();
	m_subTasks.clear();

	resetSpeedCalculation();

	m_tabWidget->blockSignals(true);

	for (int i = 0; i < MAX_SUBTASK_TABS; ++i) {
		m_tabWidget->setTabVisible(i, i == 0);
		m_tables[i]->setRowCount(0);
		QTableWidgetItem* headerItem = m_tables[i]->horizontalHeaderItem(4);
		if (headerItem) {
			headerItem->setText(tr("Checksum"));
		}
	}

	m_tabWidget->setTabText(0, tr("Files"));
	m_currentPages[0] = 0;
	m_totalPages.clear();
	updatePaginationWidget(0, 0);

	m_tabWidget->blockSignals(false);

	if (m_tabWidget->currentIndex() != 0) {
		m_tabWidget->setCurrentIndex(0);
	}

	m_completionSummary.clear();
	m_summaryText = tr("No task selected");
	emit summaryChanged(m_summaryText);
}

void ProgressView::setCompletionSummary(int totalFiles, int successFiles, int failedFiles,
                                         qint64 copiedBytes, qint64 totalBytes,
                                         const QDateTime& startedAt, const QDateTime& completedAt,
                                         int subTaskIndex,
                                         qint64 actualDurationMs,
                                         double avgSpeedMBps)
{
	m_currentSubTaskIndex = subTaskIndex;

	int numSubTasks = qMax(m_subTasks.size(), m_lazyTabInfos.size());
	if (numSubTasks <= 0) numSubTasks = 1;

	int displayTotalFiles = totalFiles;
	int displaySuccessFiles = successFiles;
	int displayFailedFiles = failedFiles;
	qint64 displayCopiedBytes = copiedBytes;
	qint64 displayTotalBytes = totalBytes;
	QDateTime displayStartTime = startedAt;
	QDateTime displayEndTime = completedAt;
	qint64 displayDurationMs = actualDurationMs;

	if (subTaskIndex >= 0 && subTaskIndex < m_subTasks.size()) {
		const SubTaskProgress& st = m_subTasks[subTaskIndex];
		if (!st.copyFiles.isEmpty()) {
			displayTotalFiles = 0;
			displaySuccessFiles = 0;
			displayFailedFiles = 0;
			displayCopiedBytes = 0;
			displayTotalBytes = 0;
			for (const FileProgress& fp : st.copyFiles) {
				displayTotalFiles++;
				displayTotalBytes += fp.size;
				displayCopiedBytes += fp.bytesCopied;
				if (fp.status == FileStatus::Completed || fp.status == FileStatus::Skipped) {
					displaySuccessFiles++;
				} else if (fp.status == FileStatus::Failed) {
					displayFailedFiles++;
				}
			}
		} else if (st.completedFileCount > 0) {
			displayTotalFiles = st.completedFileCount;
			displaySuccessFiles = st.completedFileCount;
			displayCopiedBytes = st.completedTotalSize;
			displayTotalBytes = st.completedTotalSize;
		}
		if (st.timeInfo.startTime.isValid() && st.timeInfo.endTime.isValid()) {
			displayStartTime = st.timeInfo.startTime;
			displayEndTime = st.timeInfo.endTime;
			displayDurationMs = st.timeInfo.actualDurationMs;
		}
	}
	else if (subTaskIndex >= 0 && subTaskIndex < m_lazyTabInfos.size() && m_lazyMode) {
		const LazyTabInfo& info = m_lazyTabInfos[subTaskIndex];
		if (info.totalFileCount > 0) {
			displayTotalFiles = info.totalFileCount;
			displaySuccessFiles = info.totalFileCount;
			displayFailedFiles = 0;
			displayCopiedBytes = info.totalFileSize;
			displayTotalBytes = info.totalFileSize;
			if (info.startTime.isValid() && info.endTime.isValid()) {
				displayStartTime = info.startTime;
				displayEndTime = info.endTime;
				displayDurationMs = info.actualDurationMs;
			}
		}
	}
	else if (subTaskIndex < 0 && m_lazyMode && !m_lazyTabInfos.isEmpty()) {
		if (copiedBytes <= 0 && totalFiles <= 0) {
			int lazyTotalFiles = 0;
			qint64 lazyTotalSize = 0;
			QDateTime earliestStart, latestEnd;
			qint64 totalSerialDurationMs = 0;
			for (const LazyTabInfo& info : m_lazyTabInfos) {
				lazyTotalFiles += info.totalFileCount;
				lazyTotalSize += info.totalFileSize;
				if (info.startTime.isValid()) {
					if (!earliestStart.isValid() || info.startTime < earliestStart)
						earliestStart = info.startTime;
				}
				if (info.endTime.isValid()) {
					if (!latestEnd.isValid() || info.endTime > latestEnd)
						latestEnd = info.endTime;
				}
				totalSerialDurationMs += info.actualDurationMs;
			}
			if (lazyTotalFiles > 0) {
				displayTotalFiles = lazyTotalFiles;
				displaySuccessFiles = lazyTotalFiles;
				displayFailedFiles = 0;
				displayCopiedBytes = lazyTotalSize;
				displayTotalBytes = lazyTotalSize;
				if (earliestStart.isValid() && latestEnd.isValid()) {
					displayStartTime = earliestStart;
					displayEndTime = latestEnd;
				}
				displayDurationMs = totalSerialDurationMs;
			}
		}
	}

	double speed = 0.0;
	QString speedStr;
	if (avgSpeedMBps > 0) {
		speedStr = formatSpeedMBps(avgSpeedMBps);
	} else if (displayCopiedBytes > 0) {
		qint64 durationMs = 0;
		if (displayDurationMs > 0) {
			durationMs = displayDurationMs;
		} else if (displayStartTime.isValid() && displayEndTime.isValid()) {
			durationMs = displayStartTime.msecsTo(displayEndTime);
		}
		if (durationMs <= 0) durationMs = 1;
		speed = static_cast<double>(displayCopiedBytes) * 1000.0 / static_cast<double>(durationMs);
		speedStr = formatSpeed(speed);
	} else {
		speedStr = formatSpeed(0);
	}

	m_taskStartTime = displayStartTime;
	m_taskEndTime = displayEndTime;

	m_completionSummary = tr("Files: %1 | Completed: %2 | Failed: %3 | Progress: %4 / %5 | Speed: %6")
		.arg(fmtNum(displayTotalFiles))
		.arg(fmtNum(displaySuccessFiles))
		.arg(fmtNum(displayFailedFiles))
		.arg(formatSize(displayCopiedBytes))
		.arg(formatSize(displayTotalBytes))
		.arg(speedStr);

	m_summaryText = m_completionSummary;
	emit summaryChanged(m_summaryText);
}

void ProgressView::setArchiveMode(bool archive)
{
	m_archiveMode = archive;
	QString style = QString(
		"QTableWidget { background-color: #1e1e1e; }"
		"QTableCornerButton::section { background-color: #1e1e1e; border: none; }"
		"QTableWidget::item:hover { background-color: transparent; }"
		"QTableWidget::item:focus { background-color: transparent; border: none; outline: none; }"
	);

	for (QTableWidget* table : m_tables) {
		table->setStyleSheet(style);
	}
	clearRowSelection();
}

void ProgressView::clearFileSelection()
{
	clearRowSelection();
}

void ProgressView::setInteractive(bool interactive)
{
	m_interactive = interactive;
}

void ProgressView::showFileRowContextMenu(QTableWidget* table, const QPoint& pos)
{
	if (!m_interactive) return;

	
	if (m_selectedTable != table || m_selectedRow < 0) return;

	
	QTableWidgetItem* itemAtPos = table->itemAt(pos);
	if (!itemAtPos || itemAtPos->row() != m_selectedRow) return;

	int selectedRow = m_selectedRow;

	QMenu menu(table);
	menu.setStyleSheet(
		"QMenu { background-color: #252526; border: 1px solid #3c3c3c; padding: 4px 0px; }"
		"QMenu::item { padding: 6px 30px 6px 20px; color: #cccccc; }"
		"QMenu::item:selected { background-color: #6e4c9e; color: #ffffff; }"
	);

	QAction* copyAction = menu.addAction(tr("Copy Row Info"));
	connect(copyAction, &QAction::triggered, this, [table, selectedRow]() {
		QStringList parts;
		for (int col = 0; col < table->columnCount(); ++col) {
			QTableWidgetItem* cell = table->item(selectedRow, col);
			parts.append(cell ? cell->text().trimmed() : QString());
		}
		QString joined = parts.join(QStringLiteral("; "));
		QApplication::clipboard()->setText(joined);
	});

	menu.exec(table->viewport()->mapToGlobal(pos));
}

void ProgressView::selectRow(QTableWidget* table, int row)
{
	
	clearRowSelection();

	if (!table || row < 0 || row >= table->rowCount()) return;

	m_selectedTable = table;
	m_selectedRow = row;

	
	QColor selColor = m_archiveMode ? QColor("#3a3a3a") : QColor("#6e4c9e");
	for (int col = 0; col < table->columnCount(); ++col) {
		QTableWidgetItem* cell = table->item(row, col);
		if (cell) {
			cell->setData(RowSelectedRole, true);
			cell->setData(RowSelectedColorRole, selColor);
		}
	}
	table->viewport()->update();
}

void ProgressView::clearRowSelection()
{
	if (!m_selectedTable || m_selectedRow < 0) return;

	QTableWidget* table = m_selectedTable;
	int row = m_selectedRow;

	if (m_tables.contains(table) && row < table->rowCount()) {
		for (int col = 0; col < table->columnCount(); ++col) {
			QTableWidgetItem* cell = table->item(row, col);
			if (cell) {
				cell->setData(RowSelectedRole, QVariant());
				cell->setData(RowSelectedColorRole, QVariant());
			}
		}
		table->viewport()->update();
	}

	m_selectedTable = nullptr;
	m_selectedRow = -1;
}

QString ProgressView::getSummaryText() const
{
	return m_summaryText;
}

void ProgressView::updateSummary()
{
	if (!m_completionSummary.isEmpty()) {
		m_summaryText = m_completionSummary;
		emit summaryChanged(m_summaryText);
		return;
	}

	if (!m_parallelCopy && m_currentSubTaskIndex >= 0 && m_currentSubTaskIndex < m_subTasks.size()) {
		computeSummaryForSubTask(m_currentSubTaskIndex);
	} else {
		computeSummaryForAllSubTasks();
	}
}

void ProgressView::computeSummaryForSubTask(int index)
{
	if (index < 0 || index >= m_subTasks.size()) return;

	const SubTaskProgress& st = m_subTasks[index];

	int totalFiles = 0;
	int completedFiles = 0;
	int failedFiles = 0;
	qint64 totalSize = 0;
	qint64 processedSize = 0;
	bool allCompleted = true;

	if (st.type == SubTaskType::Copy) {
		for (const FileProgress& fp : st.copyFiles) {
			totalFiles++;
			totalSize += fp.size;
			processedSize += fp.bytesCopied;
			if (fp.status == FileStatus::Completed || fp.status == FileStatus::Skipped) {
				completedFiles++;
			} else if (fp.status == FileStatus::Failed) {
				failedFiles++;
			} else {
				allCompleted = false;
			}
		}
	}

	double speed = 0.0;
	QString speedStr;
	if (totalFiles > 0 && allCompleted) {
		if (st.timeInfo.avgSpeedMBps > 0) {
			speedStr = formatSpeedMBps(st.timeInfo.avgSpeedMBps);
		} else if (st.timeInfo.startTime.isValid() && st.timeInfo.endTime.isValid()) {
			qint64 durationMs = st.timeInfo.startTime.msecsTo(st.timeInfo.endTime);
			if (durationMs <= 0) durationMs = 1;
			speed = static_cast<double>(processedSize) * 1000.0 / static_cast<double>(durationMs);
			speedStr = formatSpeed(speed);
		} else if (st.timeInfo.actualDurationMs > 0) {
			speed = static_cast<double>(processedSize) * 1000.0 / static_cast<double>(st.timeInfo.actualDurationMs);
			speedStr = formatSpeed(speed);
		} else {
			speedStr = formatSpeed(0);
		}
	} else if (processedSize > 0) {
		speed = calculateSlidingWindowSpeed(processedSize);
		speedStr = formatSpeed(speed);
	} else {
		resetSpeedCalculation();
		speedStr = formatSpeed(0);
	}

	m_summaryText = tr("Files: %1 | Completed: %2 | Failed: %3 | Progress: %4 / %5 | Speed: %6")
		.arg(fmtNum(totalFiles))
		.arg(fmtNum(completedFiles))
		.arg(fmtNum(failedFiles))
		.arg(formatSize(processedSize))
		.arg(formatSize(totalSize))
		.arg(speedStr);

	emit summaryChanged(m_summaryText);
}

void ProgressView::computeSummaryForAllSubTasks()
{
	int totalFiles = 0;
	int completedFiles = 0;
	int failedFiles = 0;
	qint64 totalSize = 0;
	qint64 processedSize = 0;
	bool allCompleted = true;
	qint64 serialDurationMs = 0;

	for (const SubTaskProgress& st : m_subTasks) {
		if (st.type == SubTaskType::Copy) {
			for (const FileProgress& fp : st.copyFiles) {
				totalFiles++;
				totalSize += fp.size;
				processedSize += fp.bytesCopied;
				if (fp.status == FileStatus::Completed || fp.status == FileStatus::Skipped) {
					completedFiles++;
				}
				else if (fp.status == FileStatus::Failed) {
					failedFiles++;
				}
				else {
					allCompleted = false;
				}
			}
		}

		if (st.timeInfo.actualDurationMs > 0) {
			serialDurationMs += st.timeInfo.actualDurationMs;
		}
	}

	double speed = 0.0;
	QString speedStr;
	if (totalFiles > 0 && allCompleted) {
		double totalAvgSpeedMBps = 0.0;
		for (const SubTaskProgress& st : m_subTasks) {
			if (st.timeInfo.avgSpeedMBps > 0) {
				totalAvgSpeedMBps += st.timeInfo.avgSpeedMBps;
			}
		}
		if (totalAvgSpeedMBps > 0) {
			speedStr = formatSpeedMBps(totalAvgSpeedMBps);
		} else if (m_taskStartTime.isValid() && m_taskEndTime.isValid()) {
			qint64 totalMs = m_taskStartTime.msecsTo(m_taskEndTime);
			if (totalMs <= 0) totalMs = 1;
			speed = static_cast<double>(processedSize) * 1000.0 / static_cast<double>(totalMs);
			speedStr = formatSpeed(speed);
		} else if (serialDurationMs > 0) {
			double durationMs = static_cast<double>(serialDurationMs);
			if (m_parallelCopy) {
				int subCount = 0;
				for (const SubTaskProgress& st : m_subTasks) {
					if (st.timeInfo.actualDurationMs > 0) subCount++;
				}
				if (subCount > 0) durationMs /= subCount;
			}
			if (durationMs > 0.0) {
				speed = static_cast<double>(processedSize) * 1000.0 / durationMs;
				speedStr = formatSpeed(speed);
			} else {
				speedStr = formatSpeed(0);
			}
		} else {
			speedStr = formatSpeed(0);
		}
	}
	else if (processedSize > 0) {
		speed = calculateSlidingWindowSpeed(processedSize);
		speedStr = formatSpeed(speed);
	}
	else {
		resetSpeedCalculation();
		speedStr = formatSpeed(0);
	}

	m_summaryText = tr("Files: %1 | Completed: %2 | Failed: %3 | Progress: %4 / %5 | Speed: %6")
		.arg(fmtNum(totalFiles))
		.arg(fmtNum(completedFiles))
		.arg(fmtNum(failedFiles))
		.arg(formatSize(processedSize))
		.arg(formatSize(totalSize))
		.arg(speedStr);

	emit summaryChanged(m_summaryText);
}

QString ProgressView::formatSize(qint64 bytes)
{
	const char* units[] = { "B", "KB", "MB", "GB", "TB" };
	int unitIndex = 0;
	double size = bytes;

	while (size >= 1024 && unitIndex < 4) {
		size /= 1024;
		unitIndex++;
	}

	return QString("%1 %2").arg(size, 0, 'f', 2).arg(units[unitIndex]);
}

QString ProgressView::formatTime(const QDateTime& dt)
{
	if (!dt.isValid()) return tr("-");
	return dt.toString("hh:mm:ss");
}

QString ProgressView::formatSpeed(double bytesPerSecond)
{
	if (bytesPerSecond <= 0) {
		return tr("0.00 MB/s");
	}

	const char* units[] = { "B/s", "KB/s", "MB/s", "GB/s" };
	int unitIndex = 0;
	double speed = bytesPerSecond;

	while (speed >= 1024 && unitIndex < 3) {
		speed /= 1024;
		unitIndex++;
	}

	return QString("%1 %2").arg(speed, 0, 'f', 2).arg(units[unitIndex]);
}

QString ProgressView::formatSpeedMBps(double mbps)
{
	if (mbps <= 0) {
		return tr("0.00 MB/s");
	}

	if (mbps >= 1024.0) {
		return QString("%1 GB/s").arg(mbps / 1024.0, 0, 'f', 2);
	}

	return QString("%1 MB/s").arg(mbps, 0, 'f', 2);
}

void ProgressView::resetSpeedCalculation()
{
	m_speedSamples.clear();
	m_bytesHistory.clear();
	m_timeHistory.clear();
	m_lastProcessedBytes = 0;
	m_lastSpeedUpdateTime = 0;
	m_currentSpeed = 0.0;
	m_taskStartTime = QDateTime();
	m_taskEndTime = QDateTime();
}

double ProgressView::calculateSlidingWindowSpeed(qint64 currentProcessedBytes)
{
	qint64 currentTime = QDateTime::currentMSecsSinceEpoch();

	
	if (m_lastSpeedUpdateTime == 0) {
		m_lastSpeedUpdateTime = currentTime;
		m_lastProcessedBytes = currentProcessedBytes;
		if (m_taskStartTime.isValid() && currentProcessedBytes > 0) {
			qint64 elapsedMs = m_taskStartTime.msecsTo(QDateTime::currentDateTime());
			if (elapsedMs > 0) {
				double initialSpeed = static_cast<double>(currentProcessedBytes) * 1000.0 / static_cast<double>(elapsedMs);
				m_currentSpeed = initialSpeed;
				return m_currentSpeed;
			}
		}
		return 0.0;
	}

	
	qint64 timeDiff = currentTime - m_lastSpeedUpdateTime;

	
	if (timeDiff < 200) {
		return m_currentSpeed;
	}

	
	qint64 bytesDiff = currentProcessedBytes - m_lastProcessedBytes;

	
	double instantSpeed = 0.0;
	if (timeDiff > 0 && bytesDiff >= 0) {
		instantSpeed = static_cast<double>(bytesDiff) * 1000.0 / static_cast<double>(timeDiff);
	}

	
	m_speedSamples.append(static_cast<qint64>(instantSpeed));

	
	while (m_speedSamples.size() > SPEED_WINDOW_SIZE) {
		m_speedSamples.removeFirst();
	}

	
	if (m_speedSamples.size() < SPEED_WINDOW_SIZE && m_taskStartTime.isValid() && currentProcessedBytes > 0) {
		qint64 elapsedMs = m_taskStartTime.msecsTo(QDateTime::currentDateTime());
		if (elapsedMs > 0) {
			m_currentSpeed = static_cast<double>(currentProcessedBytes) * 1000.0 / static_cast<double>(elapsedMs);
		}
	}
	else if (!m_speedSamples.isEmpty()) {
		qint64 sum = 0;
		for (qint64 sample : m_speedSamples) {
			sum += sample;
		}
		m_currentSpeed = static_cast<double>(sum) / m_speedSamples.size();
	}

	
	m_lastSpeedUpdateTime = currentTime;
	m_lastProcessedBytes = currentProcessedBytes;

	return m_currentSpeed;
}

QString ProgressView::statusToString(FileStatus status)
{
	switch (status) {
	case FileStatus::Pending: return tr("Pending");
	case FileStatus::Copying: return tr("Copying");
	case FileStatus::Verifying: return tr("Verifying");
	case FileStatus::Completed: return tr("Completed");
	case FileStatus::Failed: return tr("Failed");
	case FileStatus::Skipped: return tr("Skipped");
	default: return tr("Unknown");
	}
}



bool ProgressView::eventFilter(QObject* watched, QEvent* event)
{
	if (event->type() == QEvent::Resize) {
		QTableWidget* table = qobject_cast<QTableWidget*>(watched);
		if (table && table->columnCount() == 7) {

			updateCopyTableColumnWidths(table);
		}
	}
	return QWidget::eventFilter(watched, event);
}

void ProgressView::updateCopyTableColumnWidths(QTableWidget* table)
{

	int totalWidth = table->horizontalHeader()->width();
	if (totalWidth <= 0) {
		totalWidth = table->width() - 2;
	}
	if (totalWidth <= 0) {
		totalWidth = m_tabWidget->width() - 20;
	}
	if (totalWidth <= 0) {
		totalWidth = this->width() - 10;
	}
	if (totalWidth <= 0) return;

	int col0Width = static_cast<int>(totalWidth * 0.10);  
	int col1Width = static_cast<int>(totalWidth * 0.25);  
	int col2Width = static_cast<int>(totalWidth * 0.08);  
	int col3Width = static_cast<int>(totalWidth * 0.12);  
	int col4Width = static_cast<int>(totalWidth * 0.25);  
	int col5Width = static_cast<int>(totalWidth * 0.10);  

	table->horizontalHeader()->resizeSection(0, col0Width);
	table->horizontalHeader()->resizeSection(1, col1Width);
	table->horizontalHeader()->resizeSection(2, col2Width);
	table->horizontalHeader()->resizeSection(3, col3Width);
	table->horizontalHeader()->resizeSection(4, col4Width);
	table->horizontalHeader()->resizeSection(5, col5Width);

}

void ProgressView::initializeAllTableColumnWidths()
{
	for (QTableWidget* table : m_tables) {
		if (table->columnCount() == 7) {
			updateCopyTableColumnWidths(table);
		}
	}
}

void ProgressView::updateChecksumHeader(int tabIndex, ChecksumAlgorithm checksumType)
{
	if (tabIndex < 0 || tabIndex >= m_tables.size()) return;
	QTableWidget* table = m_tables[tabIndex];
	if (table->columnCount() != 7) return;
	QString headerText = tr("Checksum (%1)").arg(checksumAlgoName(checksumType));
	QTableWidgetItem* headerItem = table->horizontalHeaderItem(4);
	if (headerItem) {
		headerItem->setText(headerText);
	}
}

void ProgressView::refreshColumnWidths()
{
	initializeAllTableColumnWidths();
}

void ProgressView::setCurrentTab(int index)
{
	if (m_tabWidget && index >= 0 && index < m_tabWidget->count() && m_tabWidget->isTabVisible(index)) {
		m_tabWidget->setCurrentIndex(index);
	}
}

void ProgressView::setFileListPageSize(int pageSize)
{
	if (pageSize > 0 && pageSize != m_pageSize) {
		m_pageSize = pageSize;

		int currentTab = m_tabWidget ? m_tabWidget->currentIndex() : 0;
		for (auto it = m_totalPages.constBegin(); it != m_totalPages.constEnd(); ++it) {
			int tabIdx = it.key();
			
			
			
			int totalItems = m_totalItems.value(tabIdx, 0);
			if (m_lazyMode) {
				totalItems = m_lazyTabInfos.value(tabIdx).totalFileCount;
				m_totalItems[tabIdx] = totalItems;
			}
			m_totalPages[tabIdx] = (totalItems + m_pageSize - 1) / m_pageSize;
			if (m_totalPages[tabIdx] < 1) m_totalPages[tabIdx] = 1;
			m_currentPages[tabIdx] = 0;
			updatePaginationWidget(tabIdx, totalItems);
		}

		if (m_lazyMode && m_tabWidget) {
			m_loadedTabs.clear();
			populateLazyPage(currentTab);
			m_loadedTabs.insert(currentTab);
		}
	}
}

void ProgressView::onTabChanged(int index)
{
	clearRowSelection();

	if (index < 0 || index >= m_tables.size() || !m_tabWidget->isTabVisible(index)) {
		return;
	}

	if (m_lazyMode && !m_loadedTabs.contains(index)) {
		populateLazyPage(index);
		m_loadedTabs.insert(index);
	}

	QTableWidget* currentTable = m_tables[index];
	if (currentTable && currentTable->columnCount() == 7) {
		QTimer::singleShot(0, this, [this, currentTable]() {
			updateCopyTableColumnWidths(currentTable);
			});
	}

	if (!m_parallelCopy && !m_lazyMode && !m_subTasks.isEmpty()) {
		m_currentSubTaskIndex = index;
		updateSummary();
	}
}

void ProgressView::resizeEvent(QResizeEvent* event)
{
	QWidget::resizeEvent(event);

	initializeAllTableColumnWidths();
}

void ProgressView::scrollToRowCentered(QTableWidget* table, int row)
{
	if (!table || row < 0 || row >= table->rowCount()) return;

	QTableWidgetItem* item = table->item(row, 0);
	if (!item) return;

	
	m_autoScrolling = true;
	showScrollBarForTable(table);
	table->scrollToItem(item, QAbstractItemView::PositionAtCenter);
	m_autoScrolling = false;
}

void ProgressView::setupTableScrollBarFade(QTableWidget* table)
{
	if (!table) return;

	QPointer<QTableWidget> tablePtr(table);

	m_tableScrollBarVisible[table] = false;

	auto updateStyle = [this, tablePtr](bool visible) {
		if (!tablePtr) return;
		m_tableScrollBarVisible[tablePtr] = visible;
		QString handleColor = visible ? "rgba(90, 90, 90, 180)" : "rgba(90, 90, 90, 0)";
		tablePtr->verticalScrollBar()->setStyleSheet(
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

	updateStyle(false);

	QTimer* hideTimer = new QTimer(this);
	hideTimer->setSingleShot(true);
	hideTimer->setInterval(1500);
	m_tableScrollBarTimers[table] = hideTimer;

	connect(hideTimer, &QTimer::timeout, this, [updateStyle]() {
		updateStyle(false);
	});

	connect(table->verticalScrollBar(), &QScrollBar::valueChanged, this, [this, tablePtr, updateStyle]() {
		if (!tablePtr) return;
		if (!m_tableScrollBarVisible.value(tablePtr, false)) {
			updateStyle(true);
		}
		
		if (!m_autoScrolling) {
			m_tableScrollBarTimers[tablePtr]->start();
		}
	});

	connect(table, &QObject::destroyed, this, [this, table]() {
		m_tableScrollBarTimers.remove(table);
		m_tableScrollBarVisible.remove(table);
	});
}

void ProgressView::showScrollBarForTable(QTableWidget* table)
{
	if (!table) return;
	if (!m_tableScrollBarVisible.value(table, false)) {
		m_tableScrollBarVisible[table] = true;
		QString handleColor = "rgba(90, 90, 90, 180)";
		table->verticalScrollBar()->setStyleSheet(
			QString("QScrollBar:vertical {"
				"background-color: transparent; width: 6px; margin: 0px; border: none; }"
				"QScrollBar::handle:vertical {"
				"background-color: %1; min-height: 20px; border-radius: 3px; margin: 0px; }"
				"QScrollBar::handle:vertical:hover { background-color: #7c4dff; }"
				"QScrollBar::handle:vertical:pressed { background-color: #9e7bff; }"
				"QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; background: none; }"
				"QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: none; }"
			).arg(handleColor));
	}
}

void ProgressView::applyChecksumFont(QTableWidgetItem* item, const QString& checksumStr)
{
	if (!item) return;
	
	if (!checksumStr.isEmpty()) {
		item->setToolTip(checksumStr);
	} else {
		item->setToolTip(QString());
	}
}

void ProgressView::updatePaginationWidget(int tabIndex, int totalItems)
{
	PaginationBar* bar = m_paginationBars.value(tabIndex, nullptr);
	if (!bar) return;

	m_totalItems[tabIndex] = totalItems;

	int totalPages = (totalItems + m_pageSize - 1) / m_pageSize;
	if (totalPages < 1) totalPages = 1;
	int currentPage = m_currentPages.value(tabIndex, 0);

	bool showControls = (totalPages > 1);

	if (!showControls) {
		bar->resetDisabled();
		return;
	}

	int startItem = currentPage * m_pageSize + 1;
	int endItem = qMin((currentPage + 1) * m_pageSize, totalItems);
	bar->setInfoText(tr("%1-%2 / %3 files").arg(startItem).arg(endItem).arg(fmtNum(totalItems)));
	bar->updateState(currentPage, totalPages);
}

void ProgressView::goToPage(int tabIndex, int page)
{
	int totalPages = m_totalPages.value(tabIndex, 1);
	if (page < 0 || page >= totalPages) return;
	if (m_currentPages.value(tabIndex, 0) == page) return;

	
	clearRowSelection();

	m_currentPages[tabIndex] = page;

	if (m_lazyMode) {
		populateLazyPage(tabIndex);
	} else if (tabIndex < m_subTasks.size()) {
		const SubTaskProgress& st = m_subTasks[tabIndex];
		if (st.type == SubTaskType::Copy) {
			populateCopyTable(m_tables[tabIndex], st.copyFiles, st.checksumType, tabIndex);
		}
	}
}

int ProgressView::getPageForRow(int row) const
{
	return row / m_pageSize;
}

int ProgressView::getRowStartForPage(int page) const
{
	return page * m_pageSize;
}

int ProgressView::getRowEndForPage(int page, int totalItems) const
{
	return qMin((page + 1) * m_pageSize, totalItems);
}

void ProgressView::autoSwitchPageIfNeeded(int tabIndex, int activeRow, int totalItems)
{
	int currentPage = m_currentPages.value(tabIndex, 0);
	int activeRowPage = getPageForRow(activeRow);


	if (activeRowPage != currentPage) {
		m_currentPages[tabIndex] = activeRowPage;
	}
}

