/*
 * DataClonePro - Statistics Query Dialog Implementation
 * Copyright (C) 2026
 */

#include "statisticsquerydialog.h"
#include "daterangewidget.h"
#include "darkwindow.h"
#include "paginationutils.h"
#include "core/taskrepository.h"
#include "core/statisticsservice.h"
#include "core/shardmanager.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QGridLayout>
#include <QTabWidget>
#include <QLineEdit>
#include <QDateEdit>
#include <QLocale>
#include <QCalendarWidget>
#include <QComboBox>
#include <QSpinBox>
#include <QTableWidget>
#include <QListWidget>
#include <QCheckBox>
#include <QTextBrowser>
#include <QPushButton>
#include <QLabel>
#include <QProgressBar>
#include <QGroupBox>
#include <QHeaderView>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QMessageBox>
#include <QMenu>
#include <QApplication>
#include <QGuiApplication>
#include <QScreen>
#include <QClipboard>
#include <QDate>
#include <QShowEvent>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QCloseEvent>
#include <QKeyEvent>
#include <QResizeEvent>
#include <QListView>
#include <QXmlStreamWriter>
#include <QTimer>
#include <QScrollBar>
#include <QtConcurrent>
#include <QThreadPool>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include <QThread>
#include <QPointer>
#include <QPropertyAnimation>
#include "core/shardmanager.h"
#include "core/databasemanager.h"

namespace {

	
	static QString fmtNum(qint64 n) { return QLocale().toString(n); }
	static QString fmtNum(int n) { return QLocale().toString(n); }

	
	const int RowSelectedRole = Qt::UserRole + 200;
	const int RowSelectedColorRole = Qt::UserRole + 201;

	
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

	const int FileDetailInfoRole = Qt::UserRole + 202;

	class FileInfoDelegate : public QStyledItemDelegate
	{
	public:
		using QStyledItemDelegate::QStyledItemDelegate;
		void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
		{
			QStyleOptionViewItem opt = option;
			opt.state &= ~QStyle::State_HasFocus;
			opt.state &= ~QStyle::State_MouseOver;

			QVariant selVar = index.data(RowSelectedRole);
			bool isSelected = selVar.isValid() && selVar.toBool();
			if (isSelected) {
				QVariant colorVar = index.data(RowSelectedColorRole);
				QColor selColor = colorVar.isValid() ? colorVar.value<QColor>() : QColor("#6e4c9e");
				painter->fillRect(opt.rect, selColor);
			}

			painter->save();
			painter->setRenderHint(QPainter::Antialiasing);

			QVariant detailVar = index.data(FileDetailInfoRole);
			bool hasDetail = detailVar.isValid() && detailVar.toInt() > 0;

			QString text = hasDetail ? QObject::tr("Yes") : QObject::tr("No");
			QColor textColor = isSelected ? QColor("#ffffff") : QColor("#e0e0e0");
			QFont font = opt.font;
			painter->setFont(font);
			painter->setPen(textColor);

			QRect rect = opt.rect;
			QFontMetrics fm(font);
			int textWidth = fm.horizontalAdvance(text);
			int circleDiameter = fm.ascent() * 0.6;
			int gap = fm.horizontalAdvance(" ");
			int totalWidth = textWidth + gap + circleDiameter;
			int startX = rect.x() + (rect.width() - totalWidth) / 2;
			int textY = rect.y() + (rect.height() - fm.height()) / 2 + fm.ascent();

			painter->drawText(startX, textY, text);

			int circleX = startX + textWidth + gap;
			int circleY = rect.y() + (rect.height() - circleDiameter) / 2;

			if (hasDetail) {
				painter->setBrush(QColor("#e8a855"));
				painter->setPen(Qt::NoPen);
				painter->drawEllipse(circleX, circleY, circleDiameter, circleDiameter);
			} else {
				painter->setBrush(Qt::NoBrush);
				painter->setPen(QPen(QColor("#e0e0e0"), 1));
				painter->drawEllipse(circleX, circleY, circleDiameter, circleDiameter);
			}

			painter->restore();
		}
	};

	class FileInfoCircleDelegate : public QStyledItemDelegate
	{
	public:
		using QStyledItemDelegate::QStyledItemDelegate;
		void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
		{
			QStyleOptionViewItem opt = option;
			opt.state &= ~QStyle::State_HasFocus;
			opt.state &= ~QStyle::State_MouseOver;

			QVariant selVar = index.data(RowSelectedRole);
			bool isSelected = selVar.isValid() && selVar.toBool();
			if (isSelected) {
				QVariant colorVar = index.data(RowSelectedColorRole);
				QColor selColor = colorVar.isValid() ? colorVar.value<QColor>() : QColor("#6e4c9e");
				painter->fillRect(opt.rect, selColor);
			}

			painter->save();
			painter->setRenderHint(QPainter::Antialiasing);

			QVariant detailVar = index.data(FileDetailInfoRole);
			bool hasDetail = detailVar.isValid() && detailVar.toInt() > 0;

			QFont font = opt.font;
			QFontMetrics fm(font);
			int circleDiameter = fm.ascent() * 0.6;
			QRect rect = opt.rect;
			int circleX = rect.x() + (rect.width() - circleDiameter) / 2;
			int circleY = rect.y() + (rect.height() - circleDiameter) / 2;

			if (hasDetail) {
				painter->setBrush(QColor("#e8a855"));
				painter->setPen(Qt::NoPen);
				painter->drawEllipse(circleX, circleY, circleDiameter, circleDiameter);
			} else {
				painter->setBrush(Qt::NoBrush);
				painter->setPen(QPen(QColor("#e0e0e0"), 1));
				painter->drawEllipse(circleX, circleY, circleDiameter, circleDiameter);
			}

			painter->restore();
		}
	};

	  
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
		if (isSurrogatePair) ++i;
		}

		return name;
	}

} 

StatisticsQueryDialog::StatisticsQueryDialog(TaskRepository* repository,
	StatisticsService* statsService,
	int taskPageSize,
	int filePageSize,
	const QString& language,
	int taskQueryDaysRange,
	int fileQueryDaysRange,
	QWidget* parent)
	: QDialog(parent)
	, m_repository(repository)
	, m_statsService(statsService)
	, m_taskPageSize(taskPageSize)
	, m_filePageSize(filePageSize)
	, m_language(language)
	, m_taskQueryDaysRange(taskQueryDaysRange)
	, m_fileQueryDaysRange(fileQueryDaysRange)
	, m_taskCurrentPage(0)
	, m_taskTotalPages(0)
	, m_taskTotalCount(0)
	, m_fileCurrentPage(0)
	, m_fileTotalPages(0)
	, m_fileTotalCount(0)
	, m_previewFilePage(0)
	, m_previewFileTotalPages(0)
	, m_previewFilePageSize(1000)
	, m_previewTotalFiles(0)
	, m_fileFilterHasOther(false)
	, m_taskSearching(false)
	, m_fileSearching(false)
{
	
	m_cancelOperation = std::make_shared<std::atomic<bool>>(false);
	m_fileSearchCancelled = std::make_shared<std::atomic<bool>>(false);
	m_asyncState = std::make_shared<AsyncState>();

	setAutoFillBackground(true);
	QPalette pal = palette();
	pal.setColor(QPalette::Window, QColor(30, 30, 30));
	setPalette(pal);

	setWindowTitle(tr("Statistics & Query"));
	QRect screenGeom = QGuiApplication::primaryScreen()->availableGeometry();
	setMinimumSize(screenGeom.width() * 0.6, screenGeom.height() * 0.6);
	resize(qMin(screenGeom.width() * 0.8, 1638.0), qMin(screenGeom.height() * 0.8, 921.0));
	setWindowModality(Qt::ApplicationModal);
	setAttribute(Qt::WA_DeleteOnClose, false);

	setupUI();

	loadTasksToSelectionList();

#ifdef Q_OS_MAC
	m_macFocusSink = new QWidget(this);
	m_macFocusSink->setFixedSize(0, 0);
	m_macFocusSink->setFocusPolicy(Qt::ClickFocus);

	connect(qApp, &QApplication::focusChanged, this, [this](QWidget* old, QWidget* now) {
		Q_UNUSED(old);
		if (!isAncestorOf(now) && now != this) return;

		if (now == m_taskStatusCombo || (m_taskStatusCombo && now == m_taskStatusCombo->view())) {
			QTimer::singleShot(0, this, [this]() {
				m_macFocusSink->setFocus();
			});
		}
		if (now == m_fileFormatBtn
			|| (m_fileFormatPopup && m_fileFormatPopup->isVisible() && m_fileFormatPopup->isAncestorOf(now))
			|| (m_fileFormatPopup && now == m_fileFormatPopup)) {
			QTimer::singleShot(0, this, [this]() {
				m_macFocusSink->setFocus();
			});
		}
	});

	connect(m_taskStatusCombo, QOverload<int>::of(&QComboBox::activated), this, [this]() {
		QTimer::singleShot(0, this, [this]() {
			m_macFocusSink->setFocus();
		});
	});
#endif

	installDarkBackground(this);
}

StatisticsQueryDialog::~StatisticsQueryDialog()
{
	m_asyncState->shuttingDown.store(true, std::memory_order_release);
	m_cancelOperation->store(true, std::memory_order_release);
	m_fileSearchCancelled->store(true, std::memory_order_release);

	
	
	m_operationPool.waitForDone();
	m_taskFuture.waitForFinished();
	m_fileFuture.waitForFinished();
	m_reportFuture.waitForFinished();

	closeFilePagingConnections();
}

void StatisticsQueryDialog::closeFilePagingConnections()
{
	for (const QString& cn : m_filePagingConnNames) {
		QSqlDatabase db = QSqlDatabase::database(cn, false);
		if (db.isOpen()) db.close();
	}
	for (const QString& cn : m_filePagingConnNames) {
		QSqlDatabase::removeDatabase(cn);
	}
	m_filePagingConnNames.clear();
	m_filePagingShardPaths.clear();
}

void StatisticsQueryDialog::selectRow(QTableWidget* table, int row)
{
	clearRowSelection();

	if (!table || row < 0 || row >= table->rowCount()) return;

	m_selectedTable = table;
	m_selectedRow = row;

	QColor selColor("#6e4c9e");
	for (int col = 0; col < table->columnCount(); ++col) {
		QTableWidgetItem* cell = table->item(row, col);
		if (cell) {
			cell->setData(RowSelectedRole, true);
			cell->setData(RowSelectedColorRole, selColor);
		}
	}
	table->viewport()->update();
}

void StatisticsQueryDialog::clearRowSelection()
{
	if (!m_selectedTable || m_selectedRow < 0) return;

	QTableWidget* table = m_selectedTable;
	int row = m_selectedRow;
	if (row < table->rowCount()) {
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

void StatisticsQueryDialog::showRowContextMenu(QTableWidget* table, const QPoint& pos)
{
	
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

void StatisticsQueryDialog::setElidedLabelText(QLabel* label, const QString& text)
{
	if (!label) return;
	
	int maxWidth = label->width() > 0 ? label->width() - 4 : 400;
	QString elided = label->fontMetrics().elidedText(text, Qt::ElideRight, maxWidth);
	label->setText(elided);
	label->setToolTip(text);
}

void StatisticsQueryDialog::setupUI()
{
	QVBoxLayout* mainLayout = new QVBoxLayout(this);

	m_tabWidget = new QTabWidget(this);
	m_tabWidget->setDocumentMode(true);
	m_tabWidget->setStyleSheet(R"(
		QTabWidget { background-color: #1e1e1e; }
		QTabWidget::pane { background-color: #1e1e1e; border: none; }
		QTabWidget > QTabBar { background-color: #1e1e1e; }
		QTabBar { background-color: #1e1e1e; border: none; qproperty-drawBase: 0; }
		QTabBar::tab {
			background-color: #2d2d2d; color: #808080;
			padding: 8px 16px; border: none;
			border-top: 2px solid transparent; min-width: 80px;
		}
		QTabBar::tab:selected {
			background-color: #1e1e1e; color: #cccccc;
			border-top-color: #7c4dff;
		}
		QTabBar::tab:hover:!selected { background-color: #383838; }
	)");

	setupTaskQueryTab();
	setupFileQueryTab();
	setupStatisticsTab();

	connect(m_tabWidget, &QTabWidget::currentChanged, this, [this](int index) {
		clearRowSelection();
		if (index == 0) {
			setDefaultTaskTableColumnWidths();
		}
		else if (index == 1) {
			setDefaultFileTableColumnWidths();
		}
		else if (index == 2) {
			setDefaultSelectionTableColumnWidths();
		}
		
		if (index == 2) {
			
			if (m_reportInProgress) {
				m_globalProgressBar->setVisible(true);
			}
		} else {
			m_globalProgressBar->setVisible(false);
		}
		});

	mainLayout->addWidget(m_tabWidget);

	
	QHBoxLayout* bottomLayout = new QHBoxLayout();
	bottomLayout->setContentsMargins(0, 4, 0, 0);
	bottomLayout->setSpacing(0);

	
	QWidget* progressContainer = new QWidget(this);
	progressContainer->setFixedHeight(22);
	QHBoxLayout* progressLayout = new QHBoxLayout(progressContainer);
	progressLayout->setContentsMargins(0, 0, 0, 0);
	progressLayout->setSpacing(0);

	m_globalProgressBar = new QProgressBar(progressContainer);
	m_globalProgressBar->setMinimum(0);
	m_globalProgressBar->setMaximum(1000);  
	m_globalProgressBar->setValue(0);
	m_globalProgressBar->setTextVisible(true);
	m_globalProgressBar->setFixedHeight(18);
	m_globalProgressBar->setMinimumWidth(400);
	m_globalProgressBar->setMaximumWidth(600);
	m_globalProgressBar->setVisible(false);
	m_globalProgressBar->setStyleSheet(R"(
		QProgressBar {
			border: 1px solid #3c3c3c;
			border-radius: 4px;
			background-color: #2d2d2d;
			text-align: center;
			color: #cccccc;
			font-size: 11px;
		}
		QProgressBar::chunk {
			background-color: #7c4dff;
			border-radius: 3px;
		}
	)");
	progressLayout->addStretch(1);
	progressLayout->addWidget(m_globalProgressBar);
	progressLayout->addStretch(1);

	bottomLayout->addWidget(progressContainer, 1);

	QPushButton* closeBtn = new QPushButton(tr("Close"), this);
	closeBtn->setDefault(false);
	closeBtn->setAutoDefault(false);
	connect(closeBtn, &QPushButton::clicked, this, [this]() { close(); });
	bottomLayout->addWidget(closeBtn);

	mainLayout->addLayout(bottomLayout);

	
	
}

void StatisticsQueryDialog::setupTaskQueryTab()
{
	QWidget* taskTab = new QWidget();
	QVBoxLayout* layout = new QVBoxLayout(taskTab);

	QGroupBox* filterGroup = new QGroupBox(tr("Search Filters"), taskTab);
	QVBoxLayout* filterVLayout = new QVBoxLayout(filterGroup);
	filterVLayout->setSpacing(12);

	QHBoxLayout* row1Layout = new QHBoxLayout();
	row1Layout->setSpacing(6);
	QLabel* nameLabel = new QLabel(tr("Task Name:"), filterGroup);
	nameLabel->setFixedWidth(65);
	m_taskNameEdit = new QLineEdit(filterGroup);
	m_taskNameEdit->setPlaceholderText(tr("Enter task name..."));
	row1Layout->addWidget(nameLabel);
	row1Layout->addWidget(m_taskNameEdit, 7);
	row1Layout->addSpacing(12);
	QLabel* statusLabel = new QLabel(tr("Status:"), filterGroup);
	statusLabel->setFixedWidth(52);
	m_taskStatusCombo = new QComboBox(filterGroup);
	m_taskStatusCombo->addItem(tr("All"), -1);
	m_taskStatusCombo->addItem(tr("Pending"), static_cast<int>(Task::Status::Pending));
	m_taskStatusCombo->addItem(tr("Paused"), static_cast<int>(Task::Status::Paused));
	m_taskStatusCombo->addItem(tr("Completed"), static_cast<int>(Task::Status::Completed));
	m_taskStatusCombo->addItem(tr("Failed"), static_cast<int>(Task::Status::Failed));
#ifdef Q_OS_MAC
	m_taskStatusCombo->setView(new QListView());
	m_taskStatusCombo->setAttribute(Qt::WA_MacShowFocusRect, false);
#endif
	row1Layout->addWidget(statusLabel);
	row1Layout->addWidget(m_taskStatusCombo, 3);
	filterVLayout->addLayout(row1Layout);

	QHBoxLayout* row2Layout = new QHBoxLayout();
	row2Layout->setSpacing(6);
	QLabel* dateRangeLabel = new QLabel(tr("Date Range:"), filterGroup);
	dateRangeLabel->setFixedWidth(65);
	m_taskDateRange = new DateRangeWidget(filterGroup);
	m_taskDateRange->setLocale(QLocale(m_language == "zh" ? QLocale::Chinese : QLocale::English));
	m_taskDateRange->setDisplayFormat("yyyy-MM-dd");
	m_taskDateRange->setEndDate(QDate::currentDate());
	row2Layout->addWidget(dateRangeLabel);
	row2Layout->addWidget(m_taskDateRange, 1);
	filterVLayout->addLayout(row2Layout);

	
	
	if (m_taskQueryDaysRange > 0) {
		m_taskDateRange->setStartDate(QDate::currentDate().addDays(-m_taskQueryDaysRange));
		m_taskDateRange->setMinimumStartDate(QDate::currentDate().addDays(-m_taskQueryDaysRange));
		m_taskDateRange->setMaximumEndDate(QDate::currentDate());
		m_taskDateRange->setMaxDaysRange(m_taskQueryDaysRange);
	} else {
		
		m_taskDateRange->setStartDate(QDate::currentDate().addYears(-1));
	}

	QHBoxLayout* buttonLayout = new QHBoxLayout();
	m_taskSearchBtn = new QPushButton(tr("Search"), filterGroup);
	m_taskSearchBtn->setObjectName(QStringLiteral("taskSearchBtn"));
	m_taskSearchBtn->setAutoDefault(false);
	connect(m_taskSearchBtn, &QPushButton::clicked, this, &StatisticsQueryDialog::onSearchTasks);

	
	connect(m_taskNameEdit, &QLineEdit::returnPressed, this, &StatisticsQueryDialog::onSearchTasks);

	m_taskClearBtn = new QPushButton(tr("Clear"), filterGroup);
	connect(m_taskClearBtn, &QPushButton::clicked, this, &StatisticsQueryDialog::onClearTaskFilters);

	buttonLayout->addStretch();
	buttonLayout->addWidget(m_taskSearchBtn);
	buttonLayout->addWidget(m_taskClearBtn);
	filterVLayout->addLayout(buttonLayout);

	layout->addWidget(filterGroup);

	
	QWidget* taskInfoRow = new QWidget(taskTab);
	taskInfoRow->setFixedHeight(24);
	QHBoxLayout* taskInfoLayout = new QHBoxLayout(taskInfoRow);
	taskInfoLayout->setContentsMargins(0, 0, 0, 0);
	taskInfoLayout->setSpacing(0);

	m_taskResultLabel = new QLabel(tr("Search results will appear below"), taskInfoRow);
	m_taskResultLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
	taskInfoLayout->addWidget(m_taskResultLabel);

	layout->addWidget(taskInfoRow);


	m_taskResultTable = new QTableWidget(taskTab);
	m_taskResultTable->setColumnCount(10);
	m_taskResultTable->setHorizontalHeaderLabels({
		tr("No."),
		tr("Start Date"),
		tr("Start Time"),
		tr("Task Name"),
		tr("Status"),
		tr("Files"),
		tr("Size"),
		tr("End Time"),
		tr("Duration"),
		tr("File Info")
		});
	m_taskResultTable->horizontalHeader()->setMinimumSectionSize(30);
	m_taskResultTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Fixed);
	m_taskResultTable->horizontalHeader()->setStretchLastSection(true);
	m_taskResultTable->horizontalHeader()->setDefaultAlignment(Qt::AlignCenter);
	m_taskResultTable->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_taskResultTable->setSelectionMode(QAbstractItemView::NoSelection);
	m_taskResultTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_taskResultTable->setAlternatingRowColors(true);
	m_taskResultTable->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	m_taskResultTable->verticalHeader()->setVisible(false);
	m_taskResultTable->setFocusPolicy(Qt::NoFocus);
	m_taskResultTable->setTextElideMode(Qt::ElideRight);
	m_taskResultTable->setItemDelegate(new CleanRowDelegate(m_taskResultTable));
	m_taskResultTable->setItemDelegateForColumn(9, new FileInfoCircleDelegate(m_taskResultTable));
	m_taskResultTable->setStyleSheet(R"(
        QTableWidget { background-color: #1e1e1e; border: 1px solid #3c3c3c; }
        QTableWidget::item:hover { background-color: transparent; }
        QTableWidget::item:focus { background-color: transparent; border: none; outline: none; }
        QTableCornerButton::section { background-color: #1e1e1e; border: none; }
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
        QScrollBar::handle:vertical:hover { background-color: #7c4dff; }
        QScrollBar::handle:vertical:pressed { background-color: #9e7bff; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; background: none; }
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: none; }
    )");

	m_taskResultTable->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
	m_taskResultScrollBarVisible = false;

	auto updateTaskResultScrollBarStyle = [this](bool visible) {
		m_taskResultScrollBarVisible = visible;
		QString handleColor = visible ? "rgba(90, 90, 90, 180)" : "rgba(90, 90, 90, 0)";
		m_taskResultTable->verticalScrollBar()->setStyleSheet(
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

	updateTaskResultScrollBarStyle(false);

	m_taskResultScrollBarHideTimer = new QTimer(this);
	m_taskResultScrollBarHideTimer->setSingleShot(true);
	m_taskResultScrollBarHideTimer->setInterval(1500);
	connect(m_taskResultScrollBarHideTimer, &QTimer::timeout, this, [updateTaskResultScrollBarStyle]() {
		updateTaskResultScrollBarStyle(false);
	});

	connect(m_taskResultTable->verticalScrollBar(), &QScrollBar::valueChanged, this, [this, updateTaskResultScrollBarStyle]() {
		if (!m_taskResultScrollBarVisible) {
			updateTaskResultScrollBarStyle(true);
		}
		m_taskResultScrollBarHideTimer->start();
	});

	layout->addWidget(m_taskResultTable, 1);

	
	connect(m_taskResultTable, &QTableWidget::cellClicked, this, [this](int row, int) {
		QTableWidgetItem* nameItem = m_taskResultTable->item(row, 3); 
		if (!nameItem || nameItem->text().isEmpty()) return;
		selectRow(m_taskResultTable, row);
	});

	
	m_taskResultTable->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(m_taskResultTable, &QTableWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
		showRowContextMenu(m_taskResultTable, pos);
	});

	
	connect(m_taskResultTable, &QTableWidget::cellDoubleClicked, this, &StatisticsQueryDialog::onTaskDoubleClicked);

	m_taskPaginationWidget = new QWidget(taskTab);
	m_taskPaginationWidget->setFixedHeight(34);  

	QHBoxLayout* taskPagWrapLayout = new QHBoxLayout(m_taskPaginationWidget);
	taskPagWrapLayout->setContentsMargins(0, 0, 0, 0);
	taskPagWrapLayout->setSpacing(0);

	m_taskPaginationBar = new PaginationBar(m_taskPaginationWidget);
	m_taskPaginationBar->setGoToPageCallback([this](int page) { loadTaskPageAsync(page); });
	m_taskPaginationBar->resetDisabled();
	taskPagWrapLayout->addWidget(m_taskPaginationBar);

	m_taskPaginationWidget->setVisible(true);  
	layout->addWidget(m_taskPaginationWidget);

	QWidget* taskBottomSpacer = new QWidget(taskTab);
	taskBottomSpacer->setFixedHeight(20);
	layout->addWidget(taskBottomSpacer);

	m_tabWidget->addTab(taskTab, tr("Task Query"));
}

void StatisticsQueryDialog::setupFileQueryTab()
{
	QWidget* fileTab = new QWidget();
	QVBoxLayout* layout = new QVBoxLayout(fileTab);

	QGroupBox* filterGroup = new QGroupBox(tr("Search Filters"), fileTab);
	QVBoxLayout* filterVLayout = new QVBoxLayout(filterGroup);
	filterVLayout->setSpacing(12);

	QHBoxLayout* row1Layout = new QHBoxLayout();
	row1Layout->setSpacing(6);
	QLabel* nameLabel = new QLabel(tr("File Name:"), filterGroup);
	nameLabel->setFixedWidth(65);
	m_fileNameEdit = new QLineEdit(filterGroup);
	m_fileNameEdit->setPlaceholderText(tr("Enter file name..."));
	row1Layout->addWidget(nameLabel);
	row1Layout->addWidget(m_fileNameEdit, 7);
	row1Layout->addSpacing(12);
	QLabel* formatLabel = new QLabel(tr("Format:"), filterGroup);
	formatLabel->setFixedWidth(52);
	m_fileFormatBtn = new QPushButton(tr("All Formats"), filterGroup);
	m_fileFormatBtn->setStyleSheet(R"(
        QPushButton { 
            background-color: #3c3c3c; 
            color: #cccccc; 
            border: 1px solid #3c3c3c; 
            border-radius: 2px; 
            padding: 5px 8px; 
            text-align: left;
        }
        QPushButton:hover { border-color: #3c3c3c; }
        QPushButton:focus { border-color: #3c3c3c; }
    )");
#ifdef Q_OS_MAC
	m_fileFormatBtn->setAttribute(Qt::WA_MacShowFocusRect, false);
#endif
	connect(m_fileFormatBtn, &QPushButton::clicked, this, &StatisticsQueryDialog::toggleFileFormatPopup);
#ifdef Q_OS_MAC
	connect(m_fileFormatBtn, &QPushButton::clicked, this, [this]() {
		if (m_fileNameEdit) m_fileNameEdit->clearFocus();
	});
#endif
	row1Layout->addWidget(formatLabel);
	row1Layout->addWidget(m_fileFormatBtn, 3);
	filterVLayout->addLayout(row1Layout);

	m_fileFormatPopup = new QWidget(this, Qt::Popup);
	m_fileFormatPopup->installEventFilter(this);
	m_fileFormatPopup->setStyleSheet(R"(
		QWidget { background-color: #252526; border: 1px solid #3c3c3c; }
		QCheckBox { color: #cccccc; spacing: 6px; padding: 4px 2px; }
		QCheckBox:hover { background-color: #3c3c3c; }
		QCheckBox::indicator { width: 14px; height: 14px; }
		QCheckBox::indicator:unchecked { border: 1px solid #5a5a5a; background-color: #2d2d2d; border-radius: 2px; }
		QCheckBox::indicator:checked { border: 1px solid #7c4dff; background-color: #7c4dff; border-radius: 2px; }
	)");
	QVBoxLayout* popupLayout = new QVBoxLayout(m_fileFormatPopup);
	popupLayout->setContentsMargins(8, 8, 8, 8);
	popupLayout->setSpacing(0);

	QGridLayout* formatGrid = new QGridLayout();
	formatGrid->setSpacing(4);

	QStringList formats = { "MXF", "MOV", "MP4", "R3D", "WAV", "DPX", "EXR", "TIFF", "ARI", "ARX", "DNG", tr("Other") };
	QStringList formatValues = { "mxf", "mov", "mp4", "r3d", "wav", "dpx", "exr", "tiff", "ari", "arx", "dng", "other" };

	const int columns = 3;
	for (int i = 0; i < formats.size(); ++i) {
		QCheckBox* cb = new QCheckBox(formats[i], m_fileFormatPopup);
		cb->setProperty("formatValue", formatValues[i]);
		connect(cb, &QCheckBox::checkStateChanged, this, [this]() {
			updateFileFormatButtonText();
			});
		m_fileFormatChecks.append(cb);
		formatGrid->addWidget(cb, i / columns, i % columns);
	}

	popupLayout->addLayout(formatGrid);


	QHBoxLayout* row2Layout = new QHBoxLayout();
	row2Layout->setSpacing(6);
	QLabel* dateRangeLabel = new QLabel(tr("Date Range:"), filterGroup);
	dateRangeLabel->setFixedWidth(65);
	m_fileDateRange = new DateRangeWidget(filterGroup);
	m_fileDateRange->setLocale(QLocale(m_language == "zh" ? QLocale::Chinese : QLocale::English));
	m_fileDateRange->setDisplayFormat("yyyy-MM-dd");
	m_fileDateRange->setStartDate(QDate::currentDate().addDays(-m_fileQueryDaysRange));
	m_fileDateRange->setMinimumStartDate(QDate::currentDate().addDays(-m_fileQueryDaysRange));
	m_fileDateRange->setEndDate(QDate::currentDate());
	m_fileDateRange->setMaximumEndDate(QDate::currentDate());
	m_fileDateRange->setMaxDaysRange(m_fileQueryDaysRange);
	row2Layout->addWidget(dateRangeLabel);
	row2Layout->addWidget(m_fileDateRange, 1);
	filterVLayout->addLayout(row2Layout);

	QHBoxLayout* buttonLayout = new QHBoxLayout();
	m_fileSearchBtn = new QPushButton(tr("Search"), filterGroup);
	m_fileSearchBtn->setObjectName(QStringLiteral("fileSearchBtn"));
	m_fileSearchBtn->setAutoDefault(false);
	connect(m_fileSearchBtn, &QPushButton::clicked, this, [this]() {
		if (m_fileSearching) {
			
			m_fileSearchCancelled->store(true);
		} else {
			onSearchFiles();
		}
	});

	
	connect(m_fileNameEdit, &QLineEdit::returnPressed, this, [this]() {
		if (!m_fileSearching) {
			onSearchFiles();
		}
	});

	m_fileClearBtn = new QPushButton(tr("Clear"), filterGroup);
	connect(m_fileClearBtn, &QPushButton::clicked, this, &StatisticsQueryDialog::onClearFileFilters);

	buttonLayout->addStretch();
	buttonLayout->addWidget(m_fileSearchBtn);
	buttonLayout->addWidget(m_fileClearBtn);
	filterVLayout->addLayout(buttonLayout);

	layout->addWidget(filterGroup);

	
	QWidget* fileInfoRow = new QWidget(fileTab);
	fileInfoRow->setFixedHeight(24);
	QHBoxLayout* fileInfoLayout = new QHBoxLayout(fileInfoRow);
	fileInfoLayout->setContentsMargins(0, 0, 0, 0);
	fileInfoLayout->setSpacing(8);

	m_fileResultLabel = new QLabel(tr("Search results will appear below"), fileInfoRow);
	m_fileResultLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
	fileInfoLayout->addWidget(m_fileResultLabel);

	layout->addWidget(fileInfoRow);


	m_fileResultTable = new QTableWidget(fileTab);
	m_fileResultTable->setColumnCount(8);
	m_fileResultTable->setHorizontalHeaderLabels({
		tr("No."),
		tr("File Name"),
		tr("Format"),
		tr("Size"),
		tr("Checksum"),
		tr("Task Name"),
		tr("Task Date"),
		tr("Task Time")
		});
	m_fileResultTable->horizontalHeader()->setMinimumSectionSize(30);
	m_fileResultTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Fixed);
	m_fileResultTable->horizontalHeader()->setStretchLastSection(true);
	m_fileResultTable->horizontalHeader()->setDefaultAlignment(Qt::AlignCenter);
	m_fileResultTable->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_fileResultTable->setSelectionMode(QAbstractItemView::NoSelection);
	m_fileResultTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_fileResultTable->setAlternatingRowColors(true);
	m_fileResultTable->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	m_fileResultTable->verticalHeader()->setVisible(false);
	m_fileResultTable->setFocusPolicy(Qt::NoFocus);
	m_fileResultTable->setTextElideMode(Qt::ElideRight);
	m_fileResultTable->setItemDelegate(new CleanRowDelegate(m_fileResultTable));
	m_fileResultTable->setStyleSheet(R"(
        QTableWidget { background-color: #1e1e1e; border: 1px solid #3c3c3c; }
        QTableWidget::item:hover { background-color: transparent; }
        QTableWidget::item:focus { background-color: transparent; border: none; outline: none; }
        QTableCornerButton::section { background-color: #1e1e1e; border: none; }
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
        QScrollBar::handle:vertical:hover { background-color: #7c4dff; }
        QScrollBar::handle:vertical:pressed { background-color: #9e7bff; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; background: none; }
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: none; }
    )");

	m_fileResultTable->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
	m_fileResultScrollBarVisible = false;

	auto updateFileResultScrollBarStyle = [this](bool visible) {
		m_fileResultScrollBarVisible = visible;
		QString handleColor = visible ? "rgba(90, 90, 90, 180)" : "rgba(90, 90, 90, 0)";
		m_fileResultTable->verticalScrollBar()->setStyleSheet(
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

	updateFileResultScrollBarStyle(false);

	m_fileResultScrollBarHideTimer = new QTimer(this);
	m_fileResultScrollBarHideTimer->setSingleShot(true);
	m_fileResultScrollBarHideTimer->setInterval(1500);
	connect(m_fileResultScrollBarHideTimer, &QTimer::timeout, this, [updateFileResultScrollBarStyle]() {
		updateFileResultScrollBarStyle(false);
	});

	connect(m_fileResultTable->verticalScrollBar(), &QScrollBar::valueChanged, this, [this, updateFileResultScrollBarStyle]() {
		if (!m_fileResultScrollBarVisible) {
			updateFileResultScrollBarStyle(true);
		}
		m_fileResultScrollBarHideTimer->start();
	});

	layout->addWidget(m_fileResultTable, 1);

	
	connect(m_fileResultTable, &QTableWidget::cellClicked, this, [this](int row, int) {
		QTableWidgetItem* nameItem = m_fileResultTable->item(row, 1); 
		if (!nameItem || nameItem->text().isEmpty()) return;
		selectRow(m_fileResultTable, row);
	});

	
	m_fileResultTable->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(m_fileResultTable, &QTableWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
		showRowContextMenu(m_fileResultTable, pos);
	});

	m_filePaginationWidget = new QWidget(fileTab);
	m_filePaginationWidget->setFixedHeight(34);
	QHBoxLayout* filePagWrapLayout = new QHBoxLayout(m_filePaginationWidget);
	filePagWrapLayout->setContentsMargins(0, 0, 0, 0);
	filePagWrapLayout->setSpacing(0);

	m_filePaginationBar = new PaginationBar(m_filePaginationWidget);
	m_filePaginationBar->setGoToPageCallback([this](int page) { loadFilePageAsync(page); });
	m_filePaginationBar->resetDisabled();
	filePagWrapLayout->addWidget(m_filePaginationBar);

	m_filePaginationWidget->setVisible(true);
	layout->addWidget(m_filePaginationWidget);

	
	QWidget* fileProgressContainer = new QWidget(fileTab);
	fileProgressContainer->setFixedHeight(20);
	QHBoxLayout* fileProgressLayout = new QHBoxLayout(fileProgressContainer);
	fileProgressLayout->setContentsMargins(0, 2, 0, 0);
	fileProgressLayout->setSpacing(0);
	fileProgressLayout->addStretch(1);

	m_fileSearchProgressBar = new QProgressBar(fileProgressContainer);
	m_fileSearchProgressBar->setMinimum(0);
	m_fileSearchProgressBar->setMaximum(1000);
	m_fileSearchProgressBar->setValue(0);
	m_fileSearchProgressBar->setTextVisible(true);
	m_fileSearchProgressBar->setFixedHeight(16);
	m_fileSearchProgressBar->setMinimumWidth(300);
	m_fileSearchProgressBar->setMaximumWidth(500);
	m_fileSearchProgressBar->setVisible(false);
	m_fileSearchProgressBar->setStyleSheet(R"(
		QProgressBar {
			border: 1px solid #3c3c3c;
			border-radius: 4px;
			background-color: #2d2d2d;
			text-align: center;
			color: #cccccc;
			font-size: 11px;
		}
		QProgressBar::chunk {
			background-color: #7c4dff;
			border-radius: 3px;
		}
	)");
	fileProgressLayout->addWidget(m_fileSearchProgressBar);
	fileProgressLayout->addStretch(1);
	layout->addWidget(fileProgressContainer);

	m_tabWidget->addTab(fileTab, tr("File Query"));
}

void StatisticsQueryDialog::setupStatisticsTab()
{
	QWidget* statsTab = new QWidget();
	QVBoxLayout* mainLayout = new QVBoxLayout(statsTab);
	mainLayout->setSpacing(0);

	
	QGridLayout* contentLayout = new QGridLayout();
	contentLayout->setSpacing(9);
	contentLayout->setContentsMargins(0, 0, 0, 0);

	
	QGroupBox* selectionGroup = new QGroupBox(tr("Select Tasks"), statsTab);
	QVBoxLayout* selectionLayout = new QVBoxLayout(selectionGroup);
	selectionLayout->setSpacing(0);

	m_selectionLabel = new QLabel(tr("Select completed tasks to include in statistics:"), selectionGroup);
	selectionLayout->addWidget(m_selectionLabel);

	m_taskSelectionTable = new QTableWidget(selectionGroup);
	m_taskSelectionTable->setColumnCount(4);
	m_taskSelectionTable->setHorizontalHeaderLabels({
		tr("No."),
		tr("Start Date"),
		tr("Task Name"),
		tr("File")
		});
	m_taskSelectionTable->horizontalHeader()->setMinimumSectionSize(30);
	m_taskSelectionTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
	m_taskSelectionTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
	m_taskSelectionTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
	m_taskSelectionTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Fixed);
	m_taskSelectionTable->setColumnWidth(0, 50);
	m_taskSelectionTable->setColumnWidth(1, 80);
	m_taskSelectionTable->setColumnWidth(3, 30);
	m_taskSelectionTable->horizontalHeader()->setDefaultAlignment(Qt::AlignCenter);
	m_taskSelectionTable->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_taskSelectionTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_taskSelectionTable->setAlternatingRowColors(true);
	m_taskSelectionTable->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	m_taskSelectionTable->verticalHeader()->setVisible(false);
	m_taskSelectionTable->setItemDelegate(new CleanRowDelegate(m_taskSelectionTable));
	m_taskSelectionTable->setItemDelegateForColumn(3, new FileInfoCircleDelegate(m_taskSelectionTable));
	m_taskSelectionTable->setStyleSheet(R"(
        QTableWidget { background-color: #1e1e1e; border: 1px solid #3c3c3c; }
        QTableWidget::item { background-color: transparent; }
        QTableWidget::item:selected { background-color: #6e4c9e; }
        QTableWidget::item:hover:!selected { background-color: transparent; }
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
        QScrollBar::handle:vertical:hover { background-color: #7c4dff; }
        QScrollBar::handle:vertical:pressed { background-color: #9e7bff; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; background: none; }
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: none; }
    )");

	
	m_taskSelectionTable->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
	m_selectionScrollBarVisible = false;

	auto updateSelectionScrollBarStyle = [this](bool visible) {
		m_selectionScrollBarVisible = visible;
		QString handleColor = visible ? "rgba(90, 90, 90, 180)" : "rgba(90, 90, 90, 0)";
		m_taskSelectionTable->verticalScrollBar()->setStyleSheet(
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

	updateSelectionScrollBarStyle(false);

	m_selectionScrollBarHideTimer = new QTimer(this);
	m_selectionScrollBarHideTimer->setSingleShot(true);
	m_selectionScrollBarHideTimer->setInterval(1500);
	connect(m_selectionScrollBarHideTimer, &QTimer::timeout, this, [updateSelectionScrollBarStyle]() {
		updateSelectionScrollBarStyle(false);
	});

	connect(m_taskSelectionTable->verticalScrollBar(), &QScrollBar::valueChanged, this, [this, updateSelectionScrollBarStyle]() {
		if (!m_selectionScrollBarVisible) {
			updateSelectionScrollBarStyle(true);
		}
		m_selectionScrollBarHideTimer->start();
	});

	connect(m_taskSelectionTable, &QTableWidget::itemSelectionChanged,
		this, &StatisticsQueryDialog::onTaskSelectionChanged);
	selectionLayout->addWidget(m_taskSelectionTable);

	selectionGroup->setMinimumWidth(200);
	contentLayout->addWidget(selectionGroup, 0, 0);

	
	QGroupBox* resultGroup = new QGroupBox(tr("Statistics Results"), statsTab);
	QVBoxLayout* resultLayout = new QVBoxLayout(resultGroup);
	resultLayout->setSpacing(0);

	m_statisticsView = new QTextBrowser(resultGroup);
	m_statisticsView->setOpenExternalLinks(false);
	m_statisticsView->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
	m_statisticsView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	m_statisticsView->setPlaceholderText(tr("Select tasks to view details, or click 'Generate Report Preview' for full statistics"));
	m_statisticsView->setStyleSheet(R"(
        QTextBrowser { background-color: #1e1e1e; border: 1px solid #3c3c3c; border-bottom: none; color: #cccccc; }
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
        QScrollBar::handle:vertical:hover { background-color: #7c4dff; }
        QScrollBar::handle:vertical:pressed { background-color: #9e7bff; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; background: none; }
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: none; }
    )");
	resultLayout->addWidget(m_statisticsView);

	
	m_statsViewScrollBarVisible = false;

	auto updateStatsViewScrollBarStyle = [this](bool visible) {
		m_statsViewScrollBarVisible = visible;
		QString handleColor = visible ? "rgba(90, 90, 90, 180)" : "rgba(90, 90, 90, 0)";
		m_statisticsView->verticalScrollBar()->setStyleSheet(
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

	updateStatsViewScrollBarStyle(false);

	m_statsViewScrollBarHideTimer = new QTimer(this);
	m_statsViewScrollBarHideTimer->setSingleShot(true);
	m_statsViewScrollBarHideTimer->setInterval(1500);
	connect(m_statsViewScrollBarHideTimer, &QTimer::timeout, this, [updateStatsViewScrollBarStyle]() {
		updateStatsViewScrollBarStyle(false);
	});

	connect(m_statisticsView->verticalScrollBar(), &QScrollBar::valueChanged, this, [this, updateStatsViewScrollBarStyle]() {
		if (!m_statsViewScrollBarVisible) {
			updateStatsViewScrollBarStyle(true);
		}
		m_statsViewScrollBarHideTimer->start();
	});

	m_previewPaginationWidget = new QWidget(resultGroup);
	m_previewPaginationWidget->setFixedHeight(34);
	m_previewPaginationWidget->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
	QHBoxLayout* previewPagWrapLayout = new QHBoxLayout(m_previewPaginationWidget);
	previewPagWrapLayout->setContentsMargins(0, 0, 0, 0);
	previewPagWrapLayout->setSpacing(0);

	m_previewPaginationBar = new PaginationBar(m_previewPaginationWidget);
	m_previewPaginationBar->setGoToPageCallback([this](int page) {
		if (refreshPreview(page)) {
			updatePreviewPaginationWidget();
		}
	});
	m_previewPaginationBar->resetDisabled();
	previewPagWrapLayout->addWidget(m_previewPaginationBar);

	m_previewPaginationWidget->setVisible(true);
	m_previewPaginationWidget->setStyleSheet("background-color: #1e1e1e;");
	resultLayout->addWidget(m_previewPaginationWidget);

	contentLayout->addWidget(resultGroup, 0, 1);

	
	QWidget* leftBtnContainer = new QWidget(statsTab);
	QHBoxLayout* leftBtnLayout = new QHBoxLayout(leftBtnContainer);
	leftBtnLayout->setContentsMargins(0, 6, 0, 0);
	leftBtnLayout->setSpacing(0);

	m_generateReportBtn = new QPushButton(tr("Generate Report Preview"), statsTab);
	m_generateReportBtn->setObjectName(QStringLiteral("generateReportBtn"));
	m_generateReportBtn->setMinimumHeight(28);
	m_generateReportBtn->setFixedHeight(28);
	m_generateReportBtn->setEnabled(false);
	connect(m_generateReportBtn, &QPushButton::clicked, this, &StatisticsQueryDialog::onGenerateReport);
	leftBtnLayout->addWidget(m_generateReportBtn, 1);

	QWidget* rightBtnContainer = new QWidget(statsTab);
	QHBoxLayout* rightBtnLayout = new QHBoxLayout(rightBtnContainer);
	rightBtnLayout->setContentsMargins(0, 6, 0, 0);
	rightBtnLayout->setSpacing(6);

	m_exportButton = new QPushButton(tr("Export Report..."), statsTab);
	m_exportButton->setObjectName(QStringLiteral("exportStatsBtn"));
	m_exportButton->setEnabled(false);
	m_exportButton->setMinimumHeight(28);
	m_exportButton->setFixedHeight(28);
	connect(m_exportButton, &QPushButton::clicked, this, &StatisticsQueryDialog::onExportReport);
	rightBtnLayout->addWidget(m_exportButton, 10);

	rightBtnLayout->addSpacing(12);

	m_exportHtmlCheck = new QCheckBox("HTML", statsTab);
	m_exportHtmlCheck->setChecked(true);
	m_exportHtmlCheck->setEnabled(false);

	m_exportMhlCheck = new QCheckBox("MHL", statsTab);
	m_exportMhlCheck->setChecked(false);
	m_exportMhlCheck->setEnabled(false);

	rightBtnLayout->addWidget(m_exportHtmlCheck, 1);
	rightBtnLayout->addWidget(m_exportMhlCheck, 1);

	connect(m_exportHtmlCheck, &QCheckBox::checkStateChanged, this, &StatisticsQueryDialog::updateExportButtonState);
	connect(m_exportMhlCheck, &QCheckBox::checkStateChanged, this, &StatisticsQueryDialog::updateExportButtonState);

	contentLayout->addWidget(leftBtnContainer, 1, 0);
	contentLayout->addWidget(rightBtnContainer, 1, 1);

	contentLayout->setColumnStretch(0, 3);
	contentLayout->setColumnStretch(1, 7);
	contentLayout->setRowStretch(0, 1);
	mainLayout->addLayout(contentLayout, 1);

	m_tabWidget->addTab(statsTab, tr("Statistics"));
}

void StatisticsQueryDialog::onSearchTasks()
{
	if (!m_repository || m_taskSearching) return;
	clearRowSelection();

	m_taskSearching = true;
	m_taskSearchBtn->setEnabled(false);
	setElidedLabelText(m_taskResultLabel, tr("Searching..."));

	const TaskQueryParams params = buildTaskQueryParams();
	const int pageSize = m_taskPageSize;
	const quint64 sessionId = m_sessionId;
	const quint64 operationId = ++m_taskOperationId;
	auto state = m_asyncState;
	QPointer<StatisticsQueryDialog> self = this;
	m_taskFuture = QtConcurrent::run(&m_operationPool, [self, state, sessionId, operationId, params, pageSize]() {
		ShardManager::ThreadDbScope dbScope;
		if (state->shuttingDown.load(std::memory_order_acquire)
			|| state->sessionId.load(std::memory_order_acquire) != sessionId) return;

		int totalCount = 0;
		bool queryOk = false;
		QList<TaskRecord> results;
		if (!ShardManager::instance().isShardBeingDeleted()) {
			TaskRepository threadRepo;
			results = threadRepo.getTasksPagedEfficient(1, pageSize, params, totalCount, &queryOk);
		}

		QMetaObject::invokeMethod(self, [self, sessionId, operationId, results, totalCount, queryOk]() {
			if (!self || !self->isOperationCurrent(OperationKind::Task, sessionId, operationId)) return;
			self->resetOperationBusyState(OperationKind::Task);

			
			if (!queryOk) {
				self->setElidedLabelText(self->m_taskResultLabel,
					StatisticsQueryDialog::tr("Search incomplete; previous results kept. Please retry."));
				return;
			}

			self->m_taskResults = results;
			self->m_taskTotalCount = totalCount;
			self->m_taskCountDirty = false;
			self->setElidedLabelText(self->m_taskResultLabel,
				StatisticsQueryDialog::tr("Found %1 task(s)").arg(fmtNum(self->m_taskTotalCount)));

			self->m_taskTotalPages = (self->m_taskTotalCount + self->m_taskPageSize - 1) / self->m_taskPageSize;
			if (self->m_taskTotalPages < 1) self->m_taskTotalPages = 1;
			self->m_taskCurrentPage = 0;
			self->showTaskPage(0);
			self->updateTaskPaginationWidget();
		}, Qt::QueuedConnection);
	});
}

TaskQueryParams StatisticsQueryDialog::buildTaskQueryParams() const
{
	TaskQueryParams params;
	params.namePattern = m_taskNameEdit->text().trimmed();
	params.dateStart = QDateTime(m_taskDateRange->startDate(), QTime(0, 0, 0));
	
	
	params.dateEnd = QDateTime(m_taskDateRange->endDate(), QTime(23, 59, 59, 999));

	int statusIndex = m_taskStatusCombo->currentData().toInt();
	if (statusIndex >= 0) {
		params.filterByStatus = true;
		params.status = Task::safeStatus(statusIndex);
	}
	return params;
}

void StatisticsQueryDialog::onSearchFiles()
{
	if (!m_repository || m_fileSearching) return;
	clearRowSelection();

	m_fileSearching = true;
	m_fileSearchCancelled = std::make_shared<std::atomic<bool>>(false);
	m_fileSearchBtn->setText(tr("Stop"));
	m_fileSearchBtn->setEnabled(true);
	m_fileClearBtn->setEnabled(false);
	setElidedLabelText(m_fileResultLabel, tr("Searching..."));
	m_fileSearchProgressBar->setValue(0);
	m_fileSearchProgressBar->setVisible(true);
	closeFilePagingConnections();

	m_fileFilterSelectedFormats = getSelectedFileFormats();
	m_fileFilterHasOther = m_fileFilterSelectedFormats.contains("other");
	m_fileFilterSelectedFormats.removeAll("other");

	FileQueryParams params = buildFileQueryParams();
	params.page = 1;
	params.pageSize = MAX_FILE_SEARCH_RESULTS;

	const quint64 sessionId = m_sessionId;
	const quint64 operationId = ++m_fileOperationId;
	auto state = m_asyncState;
	auto cancelFlag = m_fileSearchCancelled;
	QPointer<StatisticsQueryDialog> self = this;
	m_fileFuture = QtConcurrent::run(&m_operationPool,
		[self, state, sessionId, operationId, params, cancelFlag]() {
		ShardManager::ThreadDbScope dbScope;
		if (state->shuttingDown.load(std::memory_order_acquire)
			|| state->sessionId.load(std::memory_order_acquire) != sessionId) return;

		QList<QSqlDatabase> threadDbs;
		bool queryOk = !ShardManager::instance().isShardBeingDeleted();
		if (queryOk) threadDbs = ShardManager::instance().getThreadLocalDatabases();
		queryOk = queryOk && !threadDbs.isEmpty();
		for (const QSqlDatabase& db : threadDbs) {
			if (!db.isValid() || !db.isOpen()) queryOk = false;
		}

		int totalCount = 0;
		QList<int> shardCounts;
		QList<FileQueryResult> results;
		auto progressCb = [self, state, sessionId, operationId](int step, int total) {
			if (state->shuttingDown.load(std::memory_order_acquire)
				|| state->sessionId.load(std::memory_order_acquire) != sessionId) return;
			const int permille = (total > 0) ? static_cast<int>(static_cast<double>(step) * 1000 / total) : 0;
			QMetaObject::invokeMethod(self, [self, sessionId, operationId, permille]() {
				if (!self || !self->isOperationCurrent(OperationKind::File, sessionId, operationId)) return;
				if (!self->m_fileSearchProgressBar) return;
				const int cur = self->m_fileSearchProgressBar->value();
				if (permille <= cur) return;
				if (self->m_fileSearchAnim) {
					self->m_fileSearchAnim->stop();
					self->m_fileSearchAnim = nullptr;
				}
				auto* anim = new QPropertyAnimation(self->m_fileSearchProgressBar, "value");
				anim->setDuration(300);
				anim->setStartValue(cur);
				anim->setEndValue(permille);
				anim->setEasingCurve(QEasingCurve::OutCubic);
				self->m_fileSearchAnim = anim;
				QObject::connect(anim, &QObject::destroyed, self, [self, anim](QObject*) {
					if (self && self->m_fileSearchAnim == anim) self->m_fileSearchAnim = nullptr;
				});
				anim->start(QAbstractAnimation::DeleteWhenStopped);
			}, Qt::QueuedConnection);
		};

		if (queryOk) {
			TaskRepository threadRepo;
			
			results = threadRepo.searchFilesPaged(
				params, totalCount, threadDbs, &shardCounts, progressCb, cancelFlag.get());
			queryOk = queryOk && totalCount >= 0;
		}
		threadDbs.clear();
		const bool wasCancelled = cancelFlag->load(std::memory_order_acquire);

		QMetaObject::invokeMethod(self,
			[self, sessionId, operationId, results, totalCount, shardCounts, wasCancelled, queryOk]() {
			if (!self || !self->isOperationCurrent(OperationKind::File, sessionId, operationId)) return;
			self->resetOperationBusyState(OperationKind::File);
			if (wasCancelled) {
				self->setElidedLabelText(self->m_fileResultLabel, StatisticsQueryDialog::tr("Search cancelled"));
				return;
			}
			if (!queryOk) {
				self->setElidedLabelText(self->m_fileResultLabel,
					StatisticsQueryDialog::tr("Search failed; previous results kept. Please retry."));
				return;
			}

			self->m_taskFilesTaskId.clear();
			self->m_taskFilesAllRecords.clear();
			self->m_fileAllResults = results;
			self->m_fileTotalCount = qMin(totalCount, MAX_FILE_SEARCH_RESULTS);
			self->m_fileShardCounts = shardCounts;

			if (totalCount > MAX_FILE_SEARCH_RESULTS) {
				QString foundText = StatisticsQueryDialog::tr("Found %1 file(s);").arg(fmtNum(totalCount));
				QString limitText = StatisticsQueryDialog::tr(" *showing first 30,000 results.");
				self->m_fileResultLabel->setText(QString("%1<span style=\"color: #e8a855;\">%2</span>")
					.arg(foundText.toHtmlEscaped(), limitText.toHtmlEscaped()));
				self->m_fileResultLabel->setToolTip(foundText + limitText);
			} else {
				self->setElidedLabelText(self->m_fileResultLabel,
					StatisticsQueryDialog::tr("Found %1 file(s)").arg(fmtNum(self->m_fileTotalCount)));
			}

			self->m_fileTotalPages = (self->m_fileTotalCount + self->m_filePageSize - 1) / self->m_filePageSize;
			if (self->m_fileTotalPages < 1) self->m_fileTotalPages = 1;
			self->m_fileCurrentPage = 0;
			self->m_fileResults = self->m_fileAllResults.mid(0, qMin(self->m_filePageSize, self->m_fileAllResults.size()));
			self->showFilePage(0);
			self->updateFilePaginationWidget();
		}, Qt::QueuedConnection);
	});
}

FileQueryParams StatisticsQueryDialog::buildFileQueryParams() const
{
	FileQueryParams params;
	params.fileNamePattern = m_fileNameEdit->text().trimmed();
	params.dateStart = QDateTime(m_fileDateRange->startDate(), QTime(0, 0, 0));
	
	params.dateEnd = QDateTime(m_fileDateRange->endDate(), QTime(23, 59, 59, 999));

	
	if (!m_fileFilterSelectedFormats.isEmpty()) {
		params.fileExtensions = m_fileFilterSelectedFormats;
	}
	if (m_fileFilterHasOther) {
		params.fileExtensionHasOther = true;
		params.fileExtensionExcludeList = QStringList{
			"mxf", "mov", "mp4", "r3d", "wav", "dpx", "exr", "tiff", "ari", "arx", "dng"
		};
	}

	return params;
}

void StatisticsQueryDialog::onGenerateReport()
{
	updateStatistics();
}

void StatisticsQueryDialog::updateExportButtonState()
{
	bool anyFormatSelected = m_exportHtmlCheck->isChecked() || m_exportMhlCheck->isChecked();
	bool hasTaskSelection = m_taskSelectionTable->selectedItems().size() > 0;
	m_exportButton->setEnabled(anyFormatSelected && hasTaskSelection && !m_reportExporting && !m_reportGenerating);
}

void StatisticsQueryDialog::onExportReport()
{
	if (!m_statsService || m_reportExporting || m_reportGenerating) {
		return;
	}

	QStringList selectedTaskIds;
	QSet<int> selectedRows;
	for (QTableWidgetItem* item : m_taskSelectionTable->selectedItems()) {
		selectedRows.insert(item->row());
	}
	for (int row : selectedRows) {
		QTableWidgetItem* item = m_taskSelectionTable->item(row, 0);
		if (item) {
			selectedTaskIds.append(item->data(Qt::UserRole).toString());
		}
	}

	if (selectedTaskIds.isEmpty()) {
		QMessageBox::warning(this, tr("Export Report"),
			tr("Please select at least one task to export."));
		return;
	}

	bool exportHtml = m_exportHtmlCheck->isChecked();
	bool exportMhl = m_exportMhlCheck->isChecked();

	if (!exportHtml && !exportMhl) {
		QMessageBox::warning(this, tr("Export Report"),
			tr("Please select at least one export format."));
		return;
	}

	QString dirPath = QFileDialog::getExistingDirectory(
		this,
		tr("Select Export Directory"),
		QString(),
		QFileDialog::ShowDirsOnly
	);

	if (dirPath.isEmpty()) {
		return;
	}

	
	QString timestamp = QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss");
	QString subDirName = QString("statistics_report_%1").arg(timestamp);
	QString exportDir = dirPath + "/" + subDirName;

	QDir dir(exportDir);
	if (!dir.mkpath(".")) {
		QMessageBox::critical(this, tr("Export Report"),
			tr("Failed to create directory:\n%1").arg(exportDir));
		return;
	}

	
	m_reportExporting = true;
	m_generateReportBtn->setEnabled(false);
	m_exportButton->setEnabled(false);

	
	m_globalProgressBar->setMaximum(1000);
	m_globalProgressBar->setValue(0);
	m_globalProgressBar->setFormat("0%");
	m_reportInProgress = true;
	m_globalProgressBar->setVisible(true);
	m_progressStartTime.start();
	m_cancelOperation = std::make_shared<std::atomic<bool>>(false);
	const quint64 sessionId = m_sessionId;
	const quint64 operationId = ++m_reportOperationId;

	QStringList mhlTaskIds = selectedTaskIds;
	if (exportMhl) {
		int unsupportedCount = 0;
		QStringList supportedTaskIds;
		for (int row : selectedRows) {
			QTableWidgetItem* item = m_taskSelectionTable->item(row, 0);
			if (!item) continue;
			auto algo = static_cast<ChecksumAlgorithm>(item->data(Qt::UserRole + 2).toInt());

			if (algo == ChecksumAlgorithm::MD5 || algo == ChecksumAlgorithm::XXH64 ||
				algo == ChecksumAlgorithm::XXH3 || algo == ChecksumAlgorithm::XXH128) {
				supportedTaskIds.append(item->data(Qt::UserRole).toString());
			} else {
				unsupportedCount++;
			}
		}

		if (unsupportedCount > 0) {
			QMessageBox::information(this, tr("ASC MHL Compatibility Notice"),
				tr("In the report, %1 task(s) use checksum algorithms not supported by ASC MHL. "
		   "These tasks will be skipped in the MHL file records, and other tasks will be exported normally.")
		.arg(unsupportedCount));

			if (supportedTaskIds.isEmpty()) {
				if (!exportHtml) {
					m_reportExporting = false;
					m_generateReportBtn->setEnabled(true);
					updateExportButtonState();
					m_reportInProgress = false;
					m_globalProgressBar->setVisible(false);
					QDir(exportDir).removeRecursively();
					return;
				}
				exportMhl = false;
			} else {
				mhlTaskIds = supportedTaskIds;
			}
		}
	}

	auto progressCb = createProgressCallback(sessionId, operationId);

	
	
	bool exportBoth = exportHtml && exportMhl;
	auto htmlProgressCb = [progressCb, exportBoth](int permille, const QString& phaseText) {
		if (exportBoth) {
			progressCb((int)(permille / 2.0), phaseText);
		} else {
			progressCb(permille, phaseText);
		}
	};
	auto mhlProgressCb = [progressCb, exportBoth](int permille, const QString& phaseText) {
		if (exportBoth) {
			progressCb(500 + (int)(permille / 2.0), phaseText);
		} else {
			progressCb(permille, phaseText);
		}
	};

	QPointer<StatisticsQueryDialog> self = this;
	auto cancelFlag = m_cancelOperation;
	auto state = m_asyncState;
	m_reportFuture = QtConcurrent::run(&m_operationPool,
		[self, state, sessionId, operationId, selectedTaskIds, mhlTaskIds, exportHtml, exportMhl,
		 exportDir, timestamp, htmlProgressCb, mhlProgressCb, cancelFlag]() {
		ShardManager::ThreadDbScope dbScope;
		if (state->shuttingDown.load(std::memory_order_acquire)
			|| state->sessionId.load(std::memory_order_acquire) != sessionId) return;
		if (ShardManager::instance().isShardBeingDeleted()) {
			QMetaObject::invokeMethod(self, [self, sessionId, operationId]() {
				if (self && self->isOperationCurrent(OperationKind::Report, sessionId, operationId)) {
					self->resetOperationBusyState(OperationKind::Report);
				}
			}, Qt::QueuedConnection);
			return;
		}
	  try {
		QList<QSqlDatabase> threadDbs = ShardManager::instance().getThreadLocalDatabases();
		TaskRepository threadRepo;
		StatisticsService threadStats(&threadRepo);

		bool htmlSuccess = false;
		int htmlTotalFiles = 0;
		QStringList htmlSplitFiles;
		bool mhlSuccess = false;
		int mhlFileCount = 0;
		int mhlSkippedCount = 0;
		bool mhlNoWritableRecords = false;
		bool cancelled = false;

		if (exportHtml) {
			QString htmlPath = exportDir + "/" + QString("statistics_report_%1.html").arg(timestamp);
			htmlTotalFiles = threadStats.getTotalFileCount(selectedTaskIds, threadDbs);

			if (cancelFlag->load(std::memory_order_relaxed) || state->shuttingDown.load(std::memory_order_acquire)) {
				cancelled = true;
			}

			if (!cancelled && htmlTotalFiles >= 0) {
				if (htmlTotalFiles > 10000) {
					htmlSplitFiles = threadStats.exportSummaryReportSplit(htmlPath, selectedTaskIds, threadDbs, 10000,
					                                                      htmlProgressCb, cancelFlag.get());
					htmlSuccess = !htmlSplitFiles.isEmpty();
				} else {
					htmlSuccess = threadStats.exportSummaryReport(htmlPath, selectedTaskIds, threadDbs,
					                                              htmlProgressCb, cancelFlag.get());
				}
			}

			if (cancelFlag->load(std::memory_order_relaxed) || state->shuttingDown.load(std::memory_order_acquire)) {
				cancelled = true;
			}
		}

		threadDbs.clear(); 

		if (exportMhl && !cancelled) {
			QString mhlPath = exportDir + "/" + QString("statistics_report_%1.mhl").arg(timestamp);
			constexpr int MHL_PHASE_QUERY   = 300;
			constexpr int MHL_PHASE_COLLECT = 500;
			constexpr int MHL_PHASE_XML     = 200;

			if (cancelFlag->load(std::memory_order_relaxed) || state->shuttingDown.load(std::memory_order_acquire)) {
				cancelled = true;
			}

			if (!cancelled) {
				mhlProgressCb(MHL_PHASE_QUERY, QString());

				QList<FileRecord> allFiles;
				int totalTasks = mhlTaskIds.size();
				bool mhlReadFailed = false;

				for (int t = 0; t < totalTasks; ++t) {
					if (cancelFlag->load(std::memory_order_relaxed) || state->shuttingDown.load(std::memory_order_acquire)) {
						cancelled = true;
						break;
					}

					constexpr int PAGE_SIZE = 5000;
					int offset = 0;
					while (true) {
						if (cancelFlag->load(std::memory_order_relaxed) || state->shuttingDown.load(std::memory_order_acquire)) {
							cancelled = true;
							break;
						}

						bool pageOk = false;
						QList<FileRecord> files = threadRepo.getPrimaryFileRecordsPaginated(
							mhlTaskIds[t], offset, PAGE_SIZE, 0, &pageOk);
						if (!pageOk) {
							mhlReadFailed = true;
							break;
						}
						if (files.isEmpty()) break;

						allFiles.append(files);
						offset += files.size();
						if (files.size() < PAGE_SIZE) break;
					}
					if (cancelled || mhlReadFailed) break;

					int subProgress = MHL_PHASE_QUERY + ((t + 1) * MHL_PHASE_COLLECT) / totalTasks;
					mhlProgressCb(subProgress, QString());
				}

				if (!cancelled && !mhlReadFailed) {
					mhlProgressCb(MHL_PHASE_QUERY + MHL_PHASE_COLLECT, QString());

					if (allFiles.isEmpty()) {
						
						mhlNoWritableRecords = true;
					} else {
						QFile file(mhlPath);
						if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
							QXmlStreamWriter xml(&file);
							xml.setAutoFormatting(true);
							xml.setAutoFormattingIndent(2);
							xml.writeStartDocument();

							xml.writeStartElement("hashlist");
							xml.writeDefaultNamespace("urn:ASC:MHL:v2.0");
							xml.writeAttribute("version", "2.0");

							xml.writeStartElement("creatorinfo");
							xml.writeTextElement("creationdate",
								QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
							xml.writeTextElement("hostname", QSysInfo::machineHostName());
							xml.writeStartElement("tool");
							xml.writeAttribute("version", "1.0.0");
							xml.writeCharacters("DataClonePro");
							xml.writeEndElement();
							xml.writeEndElement();

							xml.writeStartElement("processinfo");
							xml.writeTextElement("process", "in-place");
							xml.writeEndElement();

							xml.writeStartElement("hashes");
							int totalFiles = allFiles.size();
							int filesWritten = 0;
							int hashesWritten = 0;
							int lastReportedProgress = MHL_PHASE_QUERY + MHL_PHASE_COLLECT;

							for (const FileRecord& fr : allFiles) {
								if (cancelFlag->load(std::memory_order_relaxed) || state->shuttingDown.load(std::memory_order_acquire)) {
									cancelled = true;
									break;
								}

								if (fr.checksum.isEmpty()) {
									++mhlSkippedCount;
									++filesWritten;
									continue;
								}

								QString hashType;
								switch (fr.checksumType) {
									case ChecksumAlgorithm::MD5:    hashType = "md5"; break;
									case ChecksumAlgorithm::XXH64: hashType = "xxh64"; break;
									case ChecksumAlgorithm::XXH3:   hashType = "xxh3"; break;
									case ChecksumAlgorithm::XXH128: hashType = "xxh128"; break;
									default: break;
								}

								
								if (hashType.isEmpty()) {
									++mhlSkippedCount;
									++filesWritten;
									continue;
								}

								xml.writeStartElement("hash");

								xml.writeStartElement("path");
								xml.writeAttribute("size", QString::number(fr.fileSize));
								if (fr.createdDate.isValid()) {
									xml.writeAttribute("lastmodificationdate",
										fr.createdDate.toUTC().toString(Qt::ISODate));
								}
								xml.writeCharacters(QString(fr.filePath).replace('\\', '/'));
								xml.writeEndElement();

								xml.writeStartElement(hashType);
								xml.writeAttribute("action", "verified");
								if (fr.checksumDate.isValid()) {
									xml.writeAttribute("hashdate",
										fr.checksumDate.toUTC().toString(Qt::ISODate));
								}
								xml.writeCharacters(fr.checksum);
								xml.writeEndElement();

								xml.writeEndElement();

								++hashesWritten;
								++filesWritten;

								int reportInterval = qMax(1, qMin(100, totalFiles / 100));
								if (filesWritten % reportInterval == 0 || filesWritten == totalFiles) {
									int xmlProgress = (MHL_PHASE_QUERY + MHL_PHASE_COLLECT)
										+ (filesWritten * MHL_PHASE_XML) / totalFiles;
									if (xmlProgress > lastReportedProgress) {
										lastReportedProgress = xmlProgress;
										mhlProgressCb(xmlProgress, QString());
									}
								}
							}

							if (!cancelled) {
								xml.writeEndElement();
								xml.writeEndElement();
								xml.writeEndDocument();
							}
							file.close();

							
							
							
							if (cancelled || xml.hasError() || file.error() != QFile::NoError) {
								if (!cancelled) {
									qWarning() << "StatisticsQueryDialog: MHL write failed:" << mhlPath
											   << (xml.hasError() ? "XML error" : file.errorString());
								}
								QFile::remove(mhlPath);
							} else {
								if (hashesWritten == 0) {
									
									mhlNoWritableRecords = true;
									QFile::remove(mhlPath);
								} else {
									mhlSuccess = true;
								}
								mhlFileCount = hashesWritten;
							}
						}
					}
				}
			}

			if (!cancelled) mhlProgressCb(1000, QString());
		}

		QMetaObject::invokeMethod(self,
			[self, sessionId, operationId, htmlSuccess, mhlSuccess, exportHtml, exportMhl,
			 htmlTotalFiles, htmlSplitFiles, mhlFileCount, mhlSkippedCount, mhlNoWritableRecords, cancelled]() {
			if (!self || !self->isOperationCurrent(OperationKind::Report, sessionId, operationId)) return;
			self->resetOperationBusyState(OperationKind::Report);

			if (self->m_cancelOperation->load(std::memory_order_relaxed) || cancelled) {
				return;
			}

			QString msg;
			if (exportHtml && exportMhl) {
				if (htmlSuccess && mhlSuccess) {
					msg = StatisticsQueryDialog::tr("HTML report and MHL file exported successfully.");
				} else if (htmlSuccess && !mhlSuccess) {
					msg = StatisticsQueryDialog::tr("HTML report exported successfully, but MHL export failed.");
					if (mhlNoWritableRecords) msg += "\n" + StatisticsQueryDialog::tr("No file records with a checksum supported by ASC MHL were found "
						"for the selected task(s); the MHL file was not created.");
				} else if (!htmlSuccess && mhlSuccess) {
					msg = StatisticsQueryDialog::tr("MHL file exported successfully (%1 files), but HTML report export failed.").arg(mhlFileCount);
				} else {
					msg = StatisticsQueryDialog::tr("Failed to export report.");
				}
			} else if (exportHtml) {
				if (htmlSuccess) {
					if (htmlTotalFiles > 10000) {
						msg = StatisticsQueryDialog::tr("HTML report exported successfully, split into %1 file(s).").arg(htmlSplitFiles.size());
					} else {
						msg = StatisticsQueryDialog::tr("HTML report exported successfully.");
					}
				} else {
					msg = StatisticsQueryDialog::tr("Failed to export report.");
				}
			} else if (exportMhl) {
				if (mhlSuccess) {
					msg = StatisticsQueryDialog::tr("MHL file exported successfully (%1 files).").arg(mhlFileCount);
				} else if (mhlNoWritableRecords) {
					msg = StatisticsQueryDialog::tr("No file records with a checksum supported by ASC MHL were found "
						"for the selected task(s); the MHL file was not created.");
				} else {
					msg = StatisticsQueryDialog::tr("Failed to export MHL file.");
				}
			}

			if (mhlSuccess && mhlSkippedCount > 0) {
				
				msg += "\n" + StatisticsQueryDialog::tr(
					"%1 record(s) were skipped: no checksum, or a checksum algorithm not supported by ASC MHL.")
					.arg(mhlSkippedCount);
			}

			if (!msg.isEmpty()) {
				if (htmlSuccess || mhlSuccess) {
					QMessageBox::information(self, StatisticsQueryDialog::tr("Export Report"), msg);
				} else {
					QMessageBox::critical(self, StatisticsQueryDialog::tr("Export Report"), msg);
				}
			}
		});

	  } catch (...) {
		QMetaObject::invokeMethod(self, [self, sessionId, operationId]() {
			if (!self || !self->isOperationCurrent(OperationKind::Report, sessionId, operationId)) return;
			self->resetOperationBusyState(OperationKind::Report);
			QMessageBox::critical(self, StatisticsQueryDialog::tr("Export Report"),
				StatisticsQueryDialog::tr("Failed to export report."));
		});
	  }
	});
}

void StatisticsQueryDialog::onTaskSelectionChanged()
{
	QList<int> selectedRows;
	for (QTableWidgetItem* item : m_taskSelectionTable->selectedItems()) {
		int row = item->row();
		if (!selectedRows.contains(row)) {
			selectedRows.append(row);
		}
	}
	std::sort(selectedRows.begin(), selectedRows.end());

	int selectedCount = selectedRows.size();

	
	static const int MAX_TASK_SELECTION = 20;
	static const qint64 MAX_FILE_SELECTION = 1000000;

	bool limitHit = false;
	QString limitReason;
	int keepCount = selectedCount;

	if (selectedCount > MAX_TASK_SELECTION) {
		
		keepCount = MAX_TASK_SELECTION;
		limitHit = true;
		QString limitText = tr("Selected %1 task(s) (*max 20 tasks)").arg(keepCount);
		limitReason = limitText;
	} else {
		
		qint64 totalFileCount = 0;
		keepCount = 0;
		for (int i = 0; i < selectedRows.size(); ++i) {
			int row = selectedRows[i];
			QTableWidgetItem* item = m_taskSelectionTable->item(row, 0);
			qint64 taskFiles = item ? item->data(Qt::UserRole + 1).toLongLong() : 0;
			if (totalFileCount + taskFiles > MAX_FILE_SELECTION && keepCount > 0) {
				limitHit = true;
				limitReason = tr("Selected %1 task(s) (*max 1M files)")
					.arg(keepCount);
				break;
			}
			totalFileCount += taskFiles;
			keepCount++;
		}
		if (!limitHit) {
			keepCount = selectedCount;
		}
	}

	if (limitHit) {
		
		m_taskSelectionTable->blockSignals(true);
		for (int i = keepCount; i < selectedRows.size(); ++i) {
			int row = selectedRows[i];
			for (int col = 0; col < m_taskSelectionTable->columnCount(); ++col) {
				QTableWidgetItem* item = m_taskSelectionTable->item(row, col);
				if (item) item->setSelected(false);
			}
		}
		m_taskSelectionTable->blockSignals(false);
		selectedRows = selectedRows.mid(0, keepCount);
		selectedCount = keepCount;
		
		QString plainText = limitReason;
		int parenStart = plainText.indexOf('(');
		if (parenStart >= 0) {
			QString beforeParen = plainText.left(parenStart);
			QString parenContent = plainText.mid(parenStart);
			m_selectionLabel->setText(QString("%1<span style=\"color: #e8a855;\">%2</span>")
				.arg(beforeParen.toHtmlEscaped(), parenContent.toHtmlEscaped()));
		} else {
			m_selectionLabel->setText(plainText);
		}
	} else {
		
		qint64 totalFileCount = 0;
		for (int row : selectedRows) {
			QTableWidgetItem* item = m_taskSelectionTable->item(row, 0);
			totalFileCount += item ? item->data(Qt::UserRole + 1).toLongLong() : 0;
		}
		m_selectionLabel->setText(tr("Selected %1 task(s), %2 files").arg(selectedCount).arg(fmtNum(totalFileCount)));
	}

	
	
	
	{
		QSet<QString> currentIds;
		for (int row : selectedRows) {
			QTableWidgetItem* item = m_taskSelectionTable->item(row, 0);
			if (item) currentIds.insert(item->data(Qt::UserRole).toString());
		}
		const QSet<QString> previewIds(m_previewSelectedTaskIds.begin(), m_previewSelectedTaskIds.end());
		if (!previewIds.isEmpty() && currentIds != previewIds) {
			++m_reportOperationId;
			if (m_reportGenerating && !m_reportExporting) {
				m_cancelOperation->store(true, std::memory_order_release);
				rollbackPreviewPage();
				resetOperationBusyState(OperationKind::Report);
			}
			m_previewSelectedTaskIds.clear();
		}
	}

	
	m_generateReportBtn->setEnabled(selectedCount > 0 && !m_reportGenerating && !m_reportExporting);

	
	
	
	bool hasMhlCompatibleTask = false;
	for (int row : selectedRows) {
		QTableWidgetItem* item = m_taskSelectionTable->item(row, 0);
		if (!item) continue;
		auto algo = static_cast<ChecksumAlgorithm>(item->data(Qt::UserRole + 2).toInt());

			if (algo == ChecksumAlgorithm::MD5 || algo == ChecksumAlgorithm::XXH64 ||
			algo == ChecksumAlgorithm::XXH3 || algo == ChecksumAlgorithm::XXH128) {
			hasMhlCompatibleTask = true;
			break;
		}
	}

	m_exportHtmlCheck->setEnabled(selectedCount > 0);
	if (selectedCount == 0) {
		m_exportMhlCheck->setEnabled(false);
		m_exportMhlCheck->setChecked(false);
	} else {
		m_exportMhlCheck->setEnabled(hasMhlCompatibleTask);
		if (!hasMhlCompatibleTask) {
			m_exportMhlCheck->setChecked(false);
		}
	}
	updateExportButtonState();

	if (selectedCount == 0) {
		m_statisticsView->clear();
		
		m_previewPaginationBar->resetDisabled();
		m_previewPaginationBar->setInfoText(QString());
		m_previewPaginationBar->clearRightLabelText();
		return;
	}

	QStringList selectedTaskIds;
	for (int row : selectedRows) {
		QTableWidgetItem* item = m_taskSelectionTable->item(row, 0);
		if (item) {
			selectedTaskIds.append(item->data(Qt::UserRole).toString());
		}
	}

	
	m_previewPaginationBar->resetDisabled();
	m_previewPaginationBar->setInfoText(QString());
	m_previewPaginationBar->clearRightLabelText();


	QString html;
	html += "<html><head><meta charset=\"UTF-8\"></head><body bgcolor=\"#1e1e1e\">\n";


	html += "<table width=\"100%\" border=\"1\" cellspacing=\"0\" cellpadding=\"8\" bgcolor=\"#252526\" bordercolor=\"#3c3c3c\">\n";
	html += "<tr bgcolor=\"#2d2d2d\">";
	html += "<th width=\"20%\"><font color=\"#7c4dff\">" + tr("Task Name") + "</font></th>";
	html += "<th width=\"14%\"><font color=\"#7c4dff\">" + tr("Created Time") + "</font></th>";
	html += "<th width=\"14%\"><font color=\"#7c4dff\">" + tr("Start Time") + "</font></th>";
	html += "<th width=\"14%\"><font color=\"#7c4dff\">" + tr("End Time") + "</font></th>";
	html += "<th width=\"10%\"><font color=\"#7c4dff\">" + tr("Duration") + "</font></th>";
	html += "<th width=\"11%\"><font color=\"#7c4dff\">" + tr("File Count") + "</font></th>";
	html += "<th width=\"11%\"><font color=\"#7c4dff\">" + tr("Data Size") + "</font></th>";
	html += "<th width=\"6%\"><font color=\"#7c4dff\">" + tr("Backup") + "</font></th>";
	html += "</tr>\n";

	for (const QString& taskId : selectedTaskIds) {
		TaskRecord task = m_repository->getTaskById(taskId);
		if (task.id.isEmpty()) continue;

		QMap<QString, SubTaskTimeRecord> subTaskTimes = m_repository->getSubTaskTimeRecords(taskId);

		
		
		
		QString durationStr = "-";
		if (task.copyDurationMs > 0) {
			durationStr = formatDuration(task.copyDurationMs / 1000.0);
		} else {
			QDateTime earliestStart, latestEnd;
			qint64 totalSerialMs = 0;
			for (const SubTaskTimeRecord& rec : subTaskTimes) {
				if (rec.startTime.isValid() && (!earliestStart.isValid() || rec.startTime < earliestStart))
					earliestStart = rec.startTime;
				if (rec.endTime.isValid() && (!latestEnd.isValid() || rec.endTime > latestEnd))
					latestEnd = rec.endTime;
				totalSerialMs += rec.durationMs;
			}
			if (earliestStart.isValid() && latestEnd.isValid() && earliestStart.msecsTo(latestEnd) > 0) {
				durationStr = formatDuration(earliestStart.msecsTo(latestEnd) / 1000.0);
			} else if (totalSerialMs > 0) {
				durationStr = formatDuration(totalSerialMs / 1000.0);
			} else if (task.startedAt.isValid() && task.completedAt.isValid()) {
				durationStr = formatDuration(task.startedAt.msecsTo(task.completedAt) / 1000.0);
			}
		}

		int completedBackups = subTaskTimes.size();

		html += "<tr>";
		html += QString("<td><font color=\"#cccccc\">%1</font></td>").arg(truncateTaskName(task.name).toHtmlEscaped());
		html += QString("<td align=\"center\"><font color=\"#cccccc\">%1</font></td>").arg(task.createdAt.isValid() ? task.createdAt.toString("yyyy-MM-dd HH:mm:ss") : "-");
		html += QString("<td align=\"center\"><font color=\"#cccccc\">%1</font></td>").arg(task.startedAt.isValid() ? task.startedAt.toString("yyyy-MM-dd HH:mm:ss") : "-");
		html += QString("<td align=\"center\"><font color=\"#cccccc\">%1</font></td>").arg(task.completedAt.isValid() ? task.completedAt.toString("yyyy-MM-dd HH:mm:ss") : "-");
		html += QString("<td align=\"center\"><font color=\"#cccccc\">%1</font></td>").arg(durationStr);
		html += QString("<td align=\"center\"><font color=\"#cccccc\">%1</font></td>").arg(task.totalFiles);
		html += QString("<td align=\"center\"><font color=\"#cccccc\">%1</font></td>").arg(formatFileSize(task.totalBytes));
		html += QString("<td align=\"center\"><font color=\"#cccccc\">%1</font></td>").arg(completedBackups);
		html += "</tr>\n";
	}

	html += "</table>\n";
	html += "</body></html>\n";

	m_statisticsView->setHtml(html);
}

void StatisticsQueryDialog::onClearTaskFilters()
{
	
	++m_taskOperationId;
	resetOperationBusyState(OperationKind::Task);
	clearRowSelection();
	m_taskNameEdit->clear();
	m_taskStatusCombo->setCurrentIndex(0);
	if (m_taskQueryDaysRange > 0) {
		m_taskDateRange->setStartDate(QDate::currentDate().addDays(-m_taskQueryDaysRange));
	} else {
		
		m_taskDateRange->setStartDate(QDate::currentDate().addYears(-1));
	}
	m_taskDateRange->setEndDate(QDate::currentDate());
	m_taskResultTable->setRowCount(0);
	setElidedLabelText(m_taskResultLabel, tr("Search results will appear below"));
	m_taskResults.clear();
	m_taskCurrentPage = 0;
	m_taskTotalPages = 1;
	m_taskTotalCount = 0;
	m_taskCountDirty = false;
	m_taskPaginationBar->resetDisabled();

	
	setDefaultTaskTableColumnWidths();
}

void StatisticsQueryDialog::onClearFileFilters()
{
	clearRowSelection();
	m_fileNameEdit->clear();

	for (QCheckBox* cb : m_fileFormatChecks) {
		cb->setChecked(false);
	}
	m_fileFormatBtn->setText(tr("All Formats"));

	m_fileDateRange->setStartDate(QDate::currentDate().addDays(-m_fileQueryDaysRange));
	m_fileDateRange->setEndDate(QDate::currentDate());
	m_fileResultTable->setRowCount(0);
	setElidedLabelText(m_fileResultLabel, tr("Search results will appear below"));
	m_fileAllResults.clear();

	
	m_filePaginationBar->resetDisabled();

	
	m_taskFilesTaskId.clear();
	m_taskFilesAllRecords.clear();

	
	
	++m_fileOperationId;
	m_fileSearching = false;

	
	m_fileShardCounts.clear();

	
	closeFilePagingConnections();

	
	setDefaultFileTableColumnWidths();
}

void StatisticsQueryDialog::onTaskDoubleClicked(int row, int column)
{
	Q_UNUSED(column);

	if (m_fileSearching) return;

	QTableWidgetItem* item = m_taskResultTable->item(row, 0);
	if (!item) return;

	QString taskId = item->data(Qt::UserRole).toString();
	if (taskId.isEmpty() || !m_repository) return;

	if (row < 0 || row >= m_taskResults.size()) return;

	const TaskRecord& taskRecord = m_taskResults[row];

	
	if (taskRecord.status != Task::Status::Completed) return;

	QString taskName = taskRecord.name;
	QDateTime taskCreatedAt = taskRecord.createdAt;

	m_fileSearching = true;
	const quint64 sessionId = m_sessionId;
	const quint64 operationId = ++m_fileOperationId;

	
	m_fileNameEdit->clear();
	for (QCheckBox* cb : m_fileFormatChecks) {
		cb->setChecked(false);
	}
	m_fileFormatBtn->setText(tr("All Formats"));
	m_fileDateRange->setStartDate(QDate::currentDate().addDays(-m_fileQueryDaysRange));
	m_fileDateRange->setEndDate(QDate::currentDate());

	
	m_fileFilterSelectedFormats.clear();
	m_fileFilterHasOther = false;

	
	m_tabWidget->setCurrentIndex(1);
	setElidedLabelText(m_fileResultLabel, tr("Loading files for task: %1...").arg(taskName));

	
	QString dbFilePath = m_repository->getDatabasePathForTask(taskId);
	int pageSize = m_filePageSize;

	auto state = m_asyncState;
	QPointer<StatisticsQueryDialog> self = this;
	m_fileFuture = QtConcurrent::run(&m_operationPool,
		[self, state, sessionId, operationId, taskId, taskName, taskCreatedAt, dbFilePath, pageSize]() {
		ShardManager::ThreadDbScope dbScope;
		if (state->shuttingDown.load(std::memory_order_acquire)
			|| state->sessionId.load(std::memory_order_acquire) != sessionId) return;
		int totalCount = 0;
		bool queryOk = false;
		bool countOk = false;
		bool selectOk = false;
		QList<FileRecord> fileRecords;

		if (!dbFilePath.isEmpty() && !ShardManager::instance().isShardBeingDeleted()) {
			QString connName;
			{
				QSqlDatabase threadDb = ShardManager::instance().createTemporaryConnection(dbFilePath, "stats_dblclick");
				if (threadDb.isValid() && threadDb.isOpen()) {
					connName = threadDb.connectionName();
					QSqlQuery cntQ(threadDb);
				cntQ.prepare("SELECT COUNT(*) FROM file_records WHERE task_id = :task_id AND (subtask_id IS NULL OR subtask_id = '' OR subtask_id = '0')");
				cntQ.bindValue(":task_id", taskId);
				if (cntQ.exec() && cntQ.next()) {
					totalCount = cntQ.value(0).toInt();
					countOk = true;
				} else if (cntQ.lastError().isValid() && cntQ.lastError().type() != QSqlError::NoError) {
					
					qWarning() << "StatisticsQueryDialog: Failed to count file records for task"
					           << taskId << ":" << cntQ.lastError().text();
				}

					QSqlQuery query(threadDb);
					query.prepare(R"(
					SELECT id, task_id, subtask_id, file_path, file_name, file_extension, file_size,
					       bytes_copied, progress, status, error_message,
					       checksum, checksum_type, checksum_date,
					       destination_path, created_date
					FROM file_records
					WHERE task_id = :task_id AND (subtask_id IS NULL OR subtask_id = '' OR subtask_id = '0')
					ORDER BY file_name ASC
					LIMIT :limit
				)");
					query.bindValue(":task_id", taskId);
					query.bindValue(":limit", pageSize);
					if (query.exec()) {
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
							QString checksumDateStr = query.value(13).toString();
							if (!checksumDateStr.isEmpty())
								fr.checksumDate = QDateTime::fromString(checksumDateStr, Qt::ISODate);
							fr.destinationPath = query.value(14).toString();
							QString createdDateStr = query.value(15).toString();
							if (!createdDateStr.isEmpty())
								fr.createdDate = QDateTime::fromString(createdDateStr, Qt::ISODate);
							fileRecords.append(fr);
						}
						selectOk = query.lastError().type() == QSqlError::NoError;
					} else {
						
						qWarning() << "StatisticsQueryDialog: Failed to query file records for task"
						           << taskId << ":" << query.lastError().text();
					}
				}
			} 
			if (!connName.isEmpty()) {
				ShardManager::instance().releaseTemporaryConnection(connName);
			}
		}

		queryOk = countOk && selectOk;
		QMetaObject::invokeMethod(self,
			[self, sessionId, operationId, taskId, taskName, taskCreatedAt, fileRecords, totalCount, queryOk]() {
			if (!self || !self->isOperationCurrent(OperationKind::File, sessionId, operationId)) return;
			self->resetOperationBusyState(OperationKind::File);
			if (!queryOk) {
				self->setElidedLabelText(self->m_fileResultLabel,
					StatisticsQueryDialog::tr("File query failed; previous results kept. Please retry."));
				return;
			}
			self->m_fileResults.clear();
			for (const FileRecord& fr : fileRecords) {
				FileQueryResult fqr;
				fqr.fileRecord = fr;
				fqr.taskName = taskName;
				fqr.taskCreatedAt = taskCreatedAt;
				self->m_fileResults.append(fqr);
			}

			self->m_fileTotalCount = totalCount;
			self->m_fileTotalPages = totalCount > 0 ? (totalCount + self->m_filePageSize - 1) / self->m_filePageSize : 0;
			self->m_fileCurrentPage = 0;

			self->m_taskFilesTaskId = taskId;
			self->m_taskFilesTaskName = taskName;
			self->m_taskFilesTaskCreatedAt = taskCreatedAt;
			self->m_taskFilesAllRecords.clear();

			QString fileResultText = StatisticsQueryDialog::tr("Found %1 files for task: %2").arg(fmtNum(self->m_fileTotalCount)).arg(taskName);
			self->setElidedLabelText(self->m_fileResultLabel, fileResultText);

			if (self->m_fileTotalCount > 0) {
				self->showFilePage(0);
			}
			else {
				self->m_fileResultTable->setRowCount(0);
			}

			self->updateFilePaginationWidget();
			});
		});
}

QSet<QString> StatisticsQueryDialog::currentSelectionIdSet() const
{
	QSet<QString> ids;
	for (QTableWidgetItem* item : m_taskSelectionTable->selectedItems()) {
		QTableWidgetItem* idItem = m_taskSelectionTable->item(item->row(), 0);
		if (idItem) ids.insert(idItem->data(Qt::UserRole).toString());
	}
	return ids;
}

void StatisticsQueryDialog::updateStatistics()
{
	if (!m_statsService || !m_repository || m_reportGenerating || m_reportExporting) {
		return;
	}

	QStringList selectedTaskIds;
	QSet<int> selectedRows;
	for (QTableWidgetItem* item : m_taskSelectionTable->selectedItems()) {
		selectedRows.insert(item->row());
	}
	for (int row : selectedRows) {
		QTableWidgetItem* item = m_taskSelectionTable->item(row, 0);
		if (item) {
			selectedTaskIds.append(item->data(Qt::UserRole).toString());
		}
	}

	if (selectedTaskIds.isEmpty()) {
		m_statisticsView->setHtml(tr("<p>Please select at least one task to generate statistics.</p>"));
		m_exportButton->setEnabled(false);
		m_previewPaginationBar->resetDisabled();
		return;
	}

	m_previewSelectedTaskIds = selectedTaskIds;

	
	m_reportGenerating = true;
	m_generateReportBtn->setEnabled(false);
	m_exportButton->setEnabled(false);
	m_statisticsView->setHtml(tr("<p style='color:#cccccc;'>Generating report preview...</p>"));

	
	m_globalProgressBar->setMaximum(1000);
	m_globalProgressBar->setValue(0);
	m_globalProgressBar->setFormat("0%");
	m_progressStartTime.start();
	m_cancelOperation = std::make_shared<std::atomic<bool>>(false);
	const quint64 sessionId = m_sessionId;
	const quint64 operationId = ++m_reportOperationId;
	m_reportInProgress = true;
	m_globalProgressBar->setVisible(true);


	int pageSize = m_previewFilePageSize;

	auto progressCb = createProgressCallback(sessionId, operationId);

	QPointer<StatisticsQueryDialog> self = this;
	auto cancelFlag = m_cancelOperation;
	auto state = m_asyncState;
	m_reportFuture = QtConcurrent::run(&m_operationPool,
		[self, state, sessionId, operationId, selectedTaskIds, pageSize, progressCb, cancelFlag]() {
		ShardManager::ThreadDbScope dbScope;
		if (state->shuttingDown.load(std::memory_order_acquire)
			|| state->sessionId.load(std::memory_order_acquire) != sessionId) return;
		if (ShardManager::instance().isShardBeingDeleted()) {
			QMetaObject::invokeMethod(self, [self, sessionId, operationId]() {
				if (self && self->isOperationCurrent(OperationKind::Report, sessionId, operationId)) {
					self->resetOperationBusyState(OperationKind::Report);
				}
			}, Qt::QueuedConnection);
			return;
		}
		QList<QSqlDatabase> threadDbs = ShardManager::instance().getThreadLocalDatabases();

		TaskRepository threadRepo;
		StatisticsService threadStats(&threadRepo);

		int totalFiles = threadStats.getTotalFileCount(selectedTaskIds, threadDbs);
		QString html;
		if (totalFiles >= 0) {
			html = threadStats.generatePreviewHTML(selectedTaskIds, 0, pageSize, threadDbs,
			                                       progressCb, cancelFlag.get());
		}
		threadDbs.clear(); 
		const bool wasCancelled = cancelFlag->load(std::memory_order_acquire);


		QMetaObject::invokeMethod(self, [self, sessionId, operationId, html, totalFiles, pageSize, wasCancelled, selectedTaskIds]() {
			if (!self || !self->isOperationCurrent(OperationKind::Report, sessionId, operationId)) return;
			self->resetOperationBusyState(OperationKind::Report);

			
			
			if (self->currentSelectionIdSet() != QSet<QString>(selectedTaskIds.begin(), selectedTaskIds.end())) {
				const bool selectionEmpty = self->currentSelectionIdSet().isEmpty();
				self->m_previewSelectedTaskIds.clear();
				self->m_previewPaginationBar->resetDisabled();
				self->m_previewPaginationBar->setInfoText(QString());
				self->m_previewPaginationBar->clearRightLabelText();
				self->m_statisticsView->setHtml(selectionEmpty
					? StatisticsQueryDialog::tr("<p>Please select at least one task to generate statistics.</p>")
					: StatisticsQueryDialog::tr("<p style='color:#e8a855;'>Task selection changed. Click Generate Preview to refresh.</p>"));
				return;
			}

			if (wasCancelled || totalFiles < 0 || html.isEmpty()) {
				if (wasCancelled) {
					self->m_statisticsView->setHtml(StatisticsQueryDialog::tr(
						"<p style='color:#cccccc;'>Report preview cancelled.</p>"));
				} else {
					self->m_statisticsView->setHtml(StatisticsQueryDialog::tr(
						"<p style='color:#ff6b6b;'>Failed to generate report preview: database query failed. Please retry.</p>"));
				}
				self->m_previewPaginationBar->resetDisabled();
				self->m_previewPaginationBar->setInfoText(QString());
				self->m_previewPaginationBar->clearRightLabelText();
				return;
			}

			self->m_previewTotalFiles = totalFiles;
			self->m_previewFileTotalPages = (self->m_previewTotalFiles + pageSize - 1) / pageSize;
			if (self->m_previewFileTotalPages < 1) self->m_previewFileTotalPages = 1;
			constexpr int MAX_PREVIEW_PAGES = 100;
			if (self->m_previewFileTotalPages > MAX_PREVIEW_PAGES) {
				self->m_previewFileTotalPages = MAX_PREVIEW_PAGES;
			}
			self->m_previewFilePage = 0;

			self->m_statisticsView->setHtml(html);
			self->updatePreviewPaginationWidget();
		});
	});
}

void StatisticsQueryDialog::loadTasksToSelectionList()
{
	if (!m_repository) {
		return;
	}

	m_taskSelectionTable->setRowCount(0);

	QList<TaskRecord> allTasks = m_repository->getAllVisibleTasks();
	QList<TaskRecord> completedTasks;
	for (const TaskRecord& task : allTasks) {
		if (task.status == Task::Status::Completed && !task.isArchived) {
			completedTasks.append(task);
		}
	}

	std::sort(completedTasks.begin(), completedTasks.end(), [](const TaskRecord& a, const TaskRecord& b) {
		if (!a.createdAt.isValid() && !b.createdAt.isValid()) return false;
		if (!a.createdAt.isValid()) return false;
		if (!b.createdAt.isValid()) return true;
		return a.createdAt > b.createdAt;
		});


	m_taskSelectionTable->setRowCount(completedTasks.size());
	for (int i = 0; i < completedTasks.size(); ++i) {
		const TaskRecord& task = completedTasks[i];

		QTableWidgetItem* noItem = new QTableWidgetItem(QString::number(i + 1));
		noItem->setData(Qt::UserRole, task.id);
		noItem->setData(Qt::UserRole + 1, task.totalFiles);
		noItem->setData(Qt::UserRole + 2, static_cast<int>(task.checksumAlgorithm));

		noItem->setTextAlignment(Qt::AlignCenter);
		m_taskSelectionTable->setItem(i, 0, noItem);

		QTableWidgetItem* dateItem = new QTableWidgetItem(
			task.startedAt.isValid() ? task.startedAt.toString("yyyy-MM-dd") : "-");
		dateItem->setTextAlignment(Qt::AlignCenter);
		m_taskSelectionTable->setItem(i, 1, dateItem);

		QTableWidgetItem* nameItem = new QTableWidgetItem(task.name);
		nameItem->setToolTip(tr("Files: %1, Size: %2")
			.arg(task.totalFiles)
			.arg(formatFileSize(task.totalBytes)));
		m_taskSelectionTable->setItem(i, 2, nameItem);

		QTableWidgetItem* fileItem = new QTableWidgetItem();
		fileItem->setTextAlignment(Qt::AlignCenter);
		fileItem->setData(FileDetailInfoRole, task.hasFileDetails ? 1 : 0);
		m_taskSelectionTable->setItem(i, 3, fileItem);
	}

	setDefaultSelectionTableColumnWidths();

	m_selectionLabel->setText(tr("Select completed tasks to include in statistics (%1 available)")
		.arg(completedTasks.size()));
}

QString StatisticsQueryDialog::getStatusText(Task::Status status) const
{
	switch (status) {
	case Task::Status::Pending: return tr("Pending");
	case Task::Status::Running: return tr("Running");
	case Task::Status::Paused: return tr("Paused");
	case Task::Status::Completed: return tr("Completed");
	case Task::Status::Failed: return tr("Failed");
	case Task::Status::Waiting: return tr("Waiting");
	default: return tr("Unknown");
	}
}

QString StatisticsQueryDialog::formatFileSize(qint64 bytes) const
{
	if (bytes < 1024LL) {
		return QString("%1 B").arg(bytes);
	}
	else if (bytes < 1024LL * 1024) {
		return QString("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
	}
	else if (bytes < 1024LL * 1024 * 1024) {
		return QString("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
	}
	else if (bytes < 1024LL * 1024 * 1024 * 1024) {
		return QString("%1 GB").arg(bytes / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
	}
	else if (bytes < 1024LL * 1024 * 1024 * 1024 * 1024) {
		return QString("%1 TB").arg(bytes / (1024.0 * 1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
	}
	else {
		return QString("%1 PB").arg(bytes / (1024.0 * 1024.0 * 1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
	}
}

QString StatisticsQueryDialog::formatDuration(double seconds) const
{
	if (seconds < 60) {
		return tr("%1 sec").arg(seconds, 0, 'f', 1);
	}
	else if (seconds < 3600) {
		int mins = static_cast<int>(seconds / 60);
		int secs = static_cast<int>(seconds) % 60;
		return tr("%1 min %2 sec").arg(mins).arg(secs);
	}
	else {
		int hours = static_cast<int>(seconds / 3600);
		int mins = (static_cast<int>(seconds) % 3600) / 60;
		return tr("%1 hr %2 min").arg(hours).arg(mins);
	}
}

void StatisticsQueryDialog::setDefaultTaskTableColumnWidths()
{
	int totalWidth = m_taskResultTable->width() - 2;
	if (totalWidth <= 0) totalWidth = 1100;
	m_taskResultTable->setColumnWidth(0, totalWidth * 0.04);
	m_taskResultTable->setColumnWidth(1, totalWidth * 0.09);
	m_taskResultTable->setColumnWidth(2, totalWidth * 0.08);
	m_taskResultTable->setColumnWidth(3, totalWidth * 0.29);
	m_taskResultTable->setColumnWidth(4, totalWidth * 0.09);
	m_taskResultTable->setColumnWidth(5, totalWidth * 0.07);
	m_taskResultTable->setColumnWidth(6, totalWidth * 0.09);
	m_taskResultTable->setColumnWidth(7, totalWidth * 0.09);
	m_taskResultTable->setColumnWidth(8, totalWidth * 0.12);
	m_taskResultTable->setColumnWidth(9, totalWidth * 0.04);
}

void StatisticsQueryDialog::setDefaultFileTableColumnWidths()
{
	int totalWidth = m_fileResultTable->width() - 2;
	if (totalWidth <= 0) totalWidth = 1100;
	m_fileResultTable->setColumnWidth(0, totalWidth * 0.05);
	m_fileResultTable->setColumnWidth(1, totalWidth * 0.25);
	m_fileResultTable->setColumnWidth(2, totalWidth * 0.08);
	m_fileResultTable->setColumnWidth(3, totalWidth * 0.10);
	m_fileResultTable->setColumnWidth(4, totalWidth * 0.16);
	m_fileResultTable->setColumnWidth(5, totalWidth * 0.16);
	m_fileResultTable->setColumnWidth(6, totalWidth * 0.10);
	m_fileResultTable->setColumnWidth(7, totalWidth * 0.10);
}

void StatisticsQueryDialog::setDefaultSelectionTableColumnWidths()
{
	int totalWidth = m_taskSelectionTable->viewport()->width();
	if (totalWidth <= 0) return;
	m_taskSelectionTable->setColumnWidth(0, totalWidth * 0.15);
	m_taskSelectionTable->setColumnWidth(1, totalWidth * 0.21);
	m_taskSelectionTable->setColumnWidth(3, totalWidth * 0.10);
}



void StatisticsQueryDialog::reloadSelectionListKeepingSelection()
{
	QStringList previouslySelectedTaskIds;
	for (int i = 0; i < m_taskSelectionTable->rowCount(); ++i) {
		if (m_taskSelectionTable->item(i, 0) && m_taskSelectionTable->item(i, 0)->isSelected()) {
			previouslySelectedTaskIds.append(m_taskSelectionTable->item(i, 0)->data(Qt::UserRole).toString());
		}
	}

	m_taskSelectionTable->blockSignals(true);
	loadTasksToSelectionList();

	if (!previouslySelectedTaskIds.isEmpty()) {
		for (int i = 0; i < m_taskSelectionTable->rowCount(); ++i) {
			QTableWidgetItem* item = m_taskSelectionTable->item(i, 0);
			if (item && previouslySelectedTaskIds.contains(item->data(Qt::UserRole).toString())) {
				for (int col = 0; col < m_taskSelectionTable->columnCount(); ++col) {
					QTableWidgetItem* cell = m_taskSelectionTable->item(i, col);
					if (cell) cell->setSelected(true);
				}
			}
		}

		QList<int> selectedRows;
		for (QTableWidgetItem* item : m_taskSelectionTable->selectedItems()) {
			int row = item->row();
			if (!selectedRows.contains(row)) selectedRows.append(row);
		}
		std::sort(selectedRows.begin(), selectedRows.end());
		qint64 totalFileCount = 0;
		for (int row : selectedRows) {
			QTableWidgetItem* item = m_taskSelectionTable->item(row, 0);
			totalFileCount += item ? item->data(Qt::UserRole + 1).toLongLong() : 0;
		}
		m_selectionLabel->setText(tr("Selected %1 task(s), %2 files").arg(selectedRows.size()).arg(fmtNum(totalFileCount)));
	}
	m_taskSelectionTable->blockSignals(false);
	updateExportButtonState();

	
	
	
	QStringList restoredSelectedIds;
	for (int i = 0; i < m_taskSelectionTable->rowCount(); ++i) {
		QTableWidgetItem* item = m_taskSelectionTable->item(i, 0);
		if (item && item->isSelected()) restoredSelectedIds.append(item->data(Qt::UserRole).toString());
	}
	const QSet<QString> restoredSelection(restoredSelectedIds.begin(), restoredSelectedIds.end());
	const QSet<QString> previousSelection(previouslySelectedTaskIds.begin(), previouslySelectedTaskIds.end());
	if (!previouslySelectedTaskIds.isEmpty() && restoredSelection != previousSelection) {
		m_statisticsView->setHtml(restoredSelection.isEmpty()
			? tr("<p>Please select at least one task to generate statistics.</p>")
			: tr("<p style='color:#e8a855;'>Task selection changed. Click Generate Preview to refresh.</p>"));
		m_previewSelectedTaskIds.clear();
		if (m_previewPaginationBar) {
			m_previewPaginationBar->resetDisabled();
			m_previewPaginationBar->setInfoText(QString());
			m_previewPaginationBar->clearRightLabelText();
		}
		onTaskSelectionChanged();
	}
}

void StatisticsQueryDialog::showEvent(QShowEvent* event)
{
	++m_sessionId;
	m_asyncState->sessionId.store(m_sessionId, std::memory_order_release);
	m_asyncState->shuttingDown.store(false, std::memory_order_release);
	resetBusyState();

	setDarkWindowBackground(this);
	QDialog::showEvent(event);

	if (m_taskNameEdit) m_taskNameEdit->clearFocus();
	if (m_fileNameEdit) m_fileNameEdit->clearFocus();

	reloadSelectionListKeepingSelection();

	setDefaultTaskTableColumnWidths();
	setDefaultFileTableColumnWidths();
	setDefaultSelectionTableColumnWidths();
	
	
	if (m_taskCountDirty && !m_taskSearching) {
		onSearchTasks();
	}
	QTimer::singleShot(30, this, [this]() {
		showDarkWindow(this);
		});
}

void StatisticsQueryDialog::resizeEvent(QResizeEvent* event)
{
	QDialog::resizeEvent(event);

	setDefaultTaskTableColumnWidths();
	setDefaultFileTableColumnWidths();
	setDefaultSelectionTableColumnWidths();
}

void StatisticsQueryDialog::closeEvent(QCloseEvent* event)
{
	m_asyncState->shuttingDown.store(true, std::memory_order_release);
	m_cancelOperation->store(true, std::memory_order_release);
	m_fileSearchCancelled->store(true, std::memory_order_release);
	resetBusyState();
	event->ignore();
	hide();
}

void StatisticsQueryDialog::shutdown()
{
	m_asyncState->shuttingDown.store(true, std::memory_order_release);
	m_cancelOperation->store(true, std::memory_order_release);
	m_fileSearchCancelled->store(true, std::memory_order_release);
	resetBusyState();
}

bool StatisticsQueryDialog::isOperationCurrent(OperationKind kind, quint64 sessionId, quint64 operationId) const
{
	if (m_asyncState->shuttingDown.load(std::memory_order_acquire)
		|| m_asyncState->sessionId.load(std::memory_order_acquire) != sessionId
		|| m_sessionId != sessionId) return false;
	switch (kind) {
	case OperationKind::Task: return m_taskOperationId == operationId;
	case OperationKind::File: return m_fileOperationId == operationId;
	case OperationKind::Report: return m_reportOperationId == operationId;
	}
	return false;
}

void StatisticsQueryDialog::resetOperationBusyState(OperationKind kind)
{
	switch (kind) {
	case OperationKind::Task:
		m_taskSearching = false;
		if (m_taskSearchBtn) m_taskSearchBtn->setEnabled(true);
		break;
	case OperationKind::File:
		m_fileSearching = false;
		if (m_fileSearchBtn) {
			m_fileSearchBtn->setText(tr("Search"));
			m_fileSearchBtn->setEnabled(true);
		}
		if (m_fileClearBtn) m_fileClearBtn->setEnabled(true);
		if (m_fileSearchProgressBar) m_fileSearchProgressBar->setVisible(false);
		break;
	case OperationKind::Report:
		m_reportGenerating = false;
		m_reportExporting = false;
		m_reportInProgress = false;
		if (m_generateReportBtn) {
			const bool hasSelection = m_taskSelectionTable && !m_taskSelectionTable->selectedItems().isEmpty();
			m_generateReportBtn->setEnabled(hasSelection);
		}
		if (m_globalProgressBar) {
			m_globalProgressBar->setVisible(false);
			m_globalProgressBar->setMaximum(1000);
		}
		updateExportButtonState();
		break;
	}
}

void StatisticsQueryDialog::resetBusyState()
{
	resetOperationBusyState(OperationKind::Task);
	resetOperationBusyState(OperationKind::File);
	resetOperationBusyState(OperationKind::Report);
}

void StatisticsQueryDialog::invalidateCacheAndRefresh()
{
	
	
	
	
	m_taskCountDirty = true;

	
	
	
	
	
	
	
	if (!m_taskSearching) {
		reloadSelectionListKeepingSelection();
	}
	if (isVisible()) {
		onSearchTasks();
	}
}

void StatisticsQueryDialog::keyPressEvent(QKeyEvent* event)
{
	
	if (event->key() == Qt::Key_Escape) {
		event->ignore();
		return;
	}
	
	
	if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
		event->ignore();
		return;
	}
	QDialog::keyPressEvent(event);
}

void StatisticsQueryDialog::reject()
{
	close();
}

bool StatisticsQueryDialog::eventFilter(QObject* obj, QEvent* event)
{
	if (obj == m_fileFormatPopup && event->type() == QEvent::Hide) {
		m_fileFormatPopupCloseTime = QDateTime::currentMSecsSinceEpoch();
	}
	return QDialog::eventFilter(obj, event);
}

void StatisticsQueryDialog::showTaskPage(int page)
{
	if (page < 0 || page >= m_taskTotalPages) return;
	clearRowSelection();

	
	int pageCount = m_taskResults.size();
	int globalOffset = m_taskCurrentPage * m_taskPageSize;

	m_taskResultTable->setRowCount(pageCount);
	for (int i = 0; i < pageCount; ++i) {
		const TaskRecord& record = m_taskResults[i];

		m_taskResultTable->setItem(i, 0, new QTableWidgetItem(QString::number(globalOffset + i + 1)));
		m_taskResultTable->item(i, 0)->setData(Qt::UserRole, record.id);

		m_taskResultTable->setItem(i, 1, new QTableWidgetItem(
			record.startedAt.isValid() ? record.startedAt.toString("yyyy-MM-dd") : "-"));

		m_taskResultTable->setItem(i, 2, new QTableWidgetItem(
			record.startedAt.isValid() ? record.startedAt.toString("HH:mm:ss") : "-"));

		m_taskResultTable->setItem(i, 3, new QTableWidgetItem(record.name));
		m_taskResultTable->item(i, 3)->setToolTip(record.name);

		m_taskResultTable->setItem(i, 4, new QTableWidgetItem(getStatusText(record.status)));
		m_taskResultTable->item(i, 4)->setTextAlignment(Qt::AlignCenter);

		m_taskResultTable->setItem(i, 5, new QTableWidgetItem(QString::number(record.totalFiles)));
		m_taskResultTable->item(i, 5)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);

		m_taskResultTable->setItem(i, 6, new QTableWidgetItem(formatFileSize(record.totalBytes)));
		m_taskResultTable->item(i, 6)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);

		m_taskResultTable->setItem(i, 7, new QTableWidgetItem(
			record.completedAt.isValid() ? record.completedAt.toString("HH:mm:ss") : "-"));
		m_taskResultTable->item(i, 7)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);

		
		
		QString durationStr = "-";
		if (record.copyDurationMs > 0) {
			durationStr = formatDuration(record.copyDurationMs / 1000.0);
		} else if (record.startedAt.isValid() && record.completedAt.isValid()) {
			durationStr = formatDuration(record.startedAt.msecsTo(record.completedAt) / 1000.0);
		}
		m_taskResultTable->setItem(i, 8, new QTableWidgetItem(durationStr));
		m_taskResultTable->item(i, 8)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);

		QTableWidgetItem* fileInfoItem = new QTableWidgetItem();
		fileInfoItem->setTextAlignment(Qt::AlignCenter);
		fileInfoItem->setData(FileDetailInfoRole, record.hasFileDetails ? 1 : 0);
		m_taskResultTable->setItem(i, 9, fileInfoItem);
	}

	setDefaultTaskTableColumnWidths();
}

void StatisticsQueryDialog::showFilePage(int page)
{
	if (m_fileResults.isEmpty() && m_fileTotalCount > 0) return;
	clearRowSelection();

	
	int pageCount = m_fileResults.size();
	int globalOffset = m_fileCurrentPage * m_filePageSize;

	
	m_fileResultTable->setSortingEnabled(false);
	m_fileResultTable->setUpdatesEnabled(false);
	m_fileResultTable->setRowCount(pageCount);

	for (int i = 0; i < pageCount; ++i) {
		const FileQueryResult& result = m_fileResults[i];
		const FileRecord& file = result.fileRecord;

		m_fileResultTable->setItem(i, 0, new QTableWidgetItem(QString::number(globalOffset + i + 1)));

		m_fileResultTable->setItem(i, 1, new QTableWidgetItem(file.fileName));
		m_fileResultTable->item(i, 1)->setToolTip(file.fileName);

		m_fileResultTable->setItem(i, 2, new QTableWidgetItem(file.fileExtension.toUpper()));
		m_fileResultTable->item(i, 2)->setTextAlignment(Qt::AlignCenter);

		m_fileResultTable->setItem(i, 3, new QTableWidgetItem(formatFileSize(file.fileSize)));
		m_fileResultTable->item(i, 3)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);

		
		m_fileResultTable->setItem(i, 4, new QTableWidgetItem(
			file.checksum.isEmpty() ? "-" : file.checksum));
		m_fileResultTable->item(i, 4)->setTextAlignment(Qt::AlignCenter);
		if (!file.checksum.isEmpty()) {
			m_fileResultTable->item(i, 4)->setToolTip(file.checksum);
		}

		m_fileResultTable->setItem(i, 5, new QTableWidgetItem(result.taskName));
		m_fileResultTable->item(i, 5)->setToolTip(result.taskName);

		m_fileResultTable->setItem(i, 6, new QTableWidgetItem(
			result.taskCreatedAt.isValid() ? result.taskCreatedAt.toString("yyyy-MM-dd") : "-"));

		m_fileResultTable->setItem(i, 7, new QTableWidgetItem(
			result.taskCreatedAt.isValid() ? result.taskCreatedAt.toString("HH:mm:ss") : "-"));
	}

	m_fileResultTable->setUpdatesEnabled(true);
	setDefaultFileTableColumnWidths();
}

void StatisticsQueryDialog::updateTaskPaginationWidget()
{
	m_taskPaginationWidget->setVisible(true);

	if (m_taskTotalCount <= m_taskPageSize) {
		m_taskPaginationBar->resetDisabled();
		return;
	}

	int startItem = m_taskCurrentPage * m_taskPageSize + 1;
	int endItem = qMin((m_taskCurrentPage + 1) * m_taskPageSize, m_taskTotalCount);
	m_taskPaginationBar->setInfoText(tr("%1-%2 / %3 tasks").arg(startItem).arg(endItem).arg(m_taskTotalCount));
	m_taskPaginationBar->updateState(m_taskCurrentPage, m_taskTotalPages);
}

void StatisticsQueryDialog::updateFilePaginationWidget()
{
	m_filePaginationWidget->setVisible(true);

	if (m_fileTotalCount <= m_filePageSize) {
		m_filePaginationBar->resetDisabled();
		return;
	}

	int startItem = m_fileCurrentPage * m_filePageSize + 1;
	int endItem = qMin((m_fileCurrentPage + 1) * m_filePageSize, m_fileTotalCount);
	m_filePaginationBar->setInfoText(tr("%1-%2 / %3 files").arg(startItem).arg(endItem).arg(m_fileTotalCount));
	m_filePaginationBar->updateState(m_fileCurrentPage, m_fileTotalPages);
}

bool StatisticsQueryDialog::refreshPreview(int page)
{
	if (m_previewSelectedTaskIds.isEmpty() || !m_statsService) return false;
	if (m_reportGenerating || m_reportExporting) return false;
	if (page < 0 || page >= m_previewFileTotalPages) return false;

	m_reportGenerating = true;
	m_previewFilePage = page; 
	const quint64 sessionId = m_sessionId;
	const quint64 operationId = ++m_reportOperationId;
	const QStringList taskIds = m_previewSelectedTaskIds;
	const int pageSize = m_previewFilePageSize;
	auto state = m_asyncState;
	QPointer<StatisticsQueryDialog> self = this;
	m_reportFuture = QtConcurrent::run(&m_operationPool,
		[self, state, sessionId, operationId, taskIds, page, pageSize]() {
		ShardManager::ThreadDbScope dbScope;
		if (state->shuttingDown.load(std::memory_order_acquire)
			|| state->sessionId.load(std::memory_order_acquire) != sessionId) return;
		if (ShardManager::instance().isShardBeingDeleted()) {
			QMetaObject::invokeMethod(self, [self, sessionId, operationId]() {
				if (self && self->isOperationCurrent(OperationKind::Report, sessionId, operationId)) {
					self->resetOperationBusyState(OperationKind::Report);
					self->rollbackPreviewPage();
				}
			}, Qt::QueuedConnection);
			return;
		}
		QList<QSqlDatabase> threadDbs = ShardManager::instance().getThreadLocalDatabases();
		TaskRepository threadRepo;
		StatisticsService threadStats(&threadRepo);
		const QString html = threadStats.generatePreviewHTML(taskIds, page, pageSize, threadDbs);
		threadDbs.clear();

		QMetaObject::invokeMethod(self, [self, sessionId, operationId, html, page]() {
			if (!self || !self->isOperationCurrent(OperationKind::Report, sessionId, operationId)) return;
			self->resetOperationBusyState(OperationKind::Report);
			if (html.isEmpty()) {
				self->rollbackPreviewPage();
				self->m_statisticsView->setHtml(StatisticsQueryDialog::tr(
					"<p style='color:#ff6b6b;'>Failed to generate report preview: database query failed. Please retry.</p>"));
				return;
			}
			self->m_previewDisplayedPage = page;
			self->m_statisticsView->setHtml(html);
		}, Qt::QueuedConnection);
	});
	return true;
}



void StatisticsQueryDialog::rollbackPreviewPage()
{
	m_previewFilePage = m_previewDisplayedPage;
	m_previewPaginationBar->updateState(m_previewDisplayedPage, m_previewFileTotalPages);
	updatePreviewPaginationWidget();
}

void StatisticsQueryDialog::updatePreviewPaginationWidget()
{
	m_previewPaginationWidget->setVisible(true);

	if (m_previewTotalFiles <= m_previewFilePageSize) {
		m_previewPaginationBar->resetDisabled();
		m_previewPaginationBar->clearRightLabelText();
		return;
	}

	int startItem = m_previewFilePage * m_previewFilePageSize + 1;
	int endItem = qMin((m_previewFilePage + 1) * m_previewFilePageSize, m_previewTotalFiles);
	m_previewPaginationBar->setInfoText(tr("Files %1-%2 of %3").arg(startItem).arg(endItem).arg(m_previewTotalFiles));
	m_previewPaginationBar->updateState(m_previewFilePage, m_previewFileTotalPages);

	int actualTotalPages = (m_previewTotalFiles + m_previewFilePageSize - 1) / m_previewFilePageSize;
	if (actualTotalPages > 100) {
		m_previewPaginationBar->setRightLabelText(QString("* %1").arg(tr("preview 100 pages limited")));
	} else {
		m_previewPaginationBar->clearRightLabelText();
	}
}

void StatisticsQueryDialog::updateFileFormatButtonText()
{
	QStringList selectedFormats;
	for (QCheckBox* cb : m_fileFormatChecks) {
		if (cb->isChecked()) {
			selectedFormats.append(cb->text());
		}
	}

	if (selectedFormats.isEmpty()) {
		m_fileFormatBtn->setText(tr("All Formats"));
	}
	else if (selectedFormats.size() <= 3) {
		m_fileFormatBtn->setText(selectedFormats.join(", "));
	}
	else {
		m_fileFormatBtn->setText(tr("%1 formats selected").arg(selectedFormats.size()));
	}
}

QStringList StatisticsQueryDialog::getSelectedFileFormats() const
{
	QStringList formats;
	for (QCheckBox* cb : m_fileFormatChecks) {
		if (cb->isChecked()) {
			formats.append(cb->property("formatValue").toString().toLower());
		}
	}
	return formats;
}

void StatisticsQueryDialog::loadTaskPageAsync(int page)
{
	if (!m_repository || m_taskSearching) return;
	if (page < 0 || page >= m_taskTotalPages) return;
	clearRowSelection();

	m_taskSearching = true;
	m_taskSearchBtn->setEnabled(false);
	const int dbPage = page + 1;
	const int pageSize = m_taskPageSize;
	TaskQueryParams params = buildTaskQueryParams();
	params.cachedTotalCount = m_taskCountDirty ? -1 : m_taskTotalCount;

	const quint64 sessionId = m_sessionId;
	const quint64 operationId = ++m_taskOperationId;
	auto state = m_asyncState;
	QPointer<StatisticsQueryDialog> self = this;
	m_taskFuture = QtConcurrent::run(&m_operationPool,
		[self, state, sessionId, operationId, page, dbPage, pageSize, params]() {
		ShardManager::ThreadDbScope dbScope;
		if (state->shuttingDown.load(std::memory_order_acquire)
			|| state->sessionId.load(std::memory_order_acquire) != sessionId) return;

		int totalCount = 0;
		bool queryOk = false;
		QList<TaskRecord> results;
		if (!ShardManager::instance().isShardBeingDeleted()) {
			TaskRepository threadRepo;
			results = threadRepo.getTasksPagedEfficient(dbPage, pageSize, params, totalCount, &queryOk);
		}

		QMetaObject::invokeMethod(self,
			[self, sessionId, operationId, page, results, totalCount, queryOk]() {
			if (!self || !self->isOperationCurrent(OperationKind::Task, sessionId, operationId)) return;
			self->resetOperationBusyState(OperationKind::Task);
			if (!queryOk) {
				
				self->setElidedLabelText(self->m_taskResultLabel,
					StatisticsQueryDialog::tr("Search incomplete; previous results kept. Please retry."));
				return;
			}

			self->m_taskResults = results;
			self->m_taskTotalCount = totalCount;
			self->m_taskTotalPages = (self->m_taskTotalCount + self->m_taskPageSize - 1) / self->m_taskPageSize;
			if (self->m_taskTotalPages < 1) self->m_taskTotalPages = 1;
			self->m_taskCurrentPage = page;
			self->m_taskCountDirty = false;
			self->setElidedLabelText(self->m_taskResultLabel,
				StatisticsQueryDialog::tr("Found %1 task(s)").arg(fmtNum(self->m_taskTotalCount)));
			self->showTaskPage(0);
			self->updateTaskPaginationWidget();
		}, Qt::QueuedConnection);
	});
}

void StatisticsQueryDialog::loadFilePageAsync(int page)
{
	if (!m_repository || m_fileSearching) return;
	if (page < 0 || page >= m_fileTotalPages) return;
	clearRowSelection();

	
	if (!m_taskFilesTaskId.isEmpty()) {
		m_fileSearching = true;
		const quint64 sessionId = m_sessionId;
		const quint64 operationId = ++m_fileOperationId;
		int offset = page * m_filePageSize;
		int pageSize = m_filePageSize;
		int totalCount = m_fileTotalCount;
		QString taskId = m_taskFilesTaskId;
		QString taskName = m_taskFilesTaskName;
		QDateTime taskCreatedAt = m_taskFilesTaskCreatedAt;

		
		QString dbFilePath = m_repository->getDatabasePathForTask(taskId);

		auto state = m_asyncState;
		QPointer<StatisticsQueryDialog> self = this;
		m_fileFuture = QtConcurrent::run(&m_operationPool,
			[self, state, sessionId, operationId, page, offset, pageSize, totalCount,
			 taskId, taskName, taskCreatedAt, dbFilePath]() {
				ShardManager::ThreadDbScope dbScope;
				if (state->shuttingDown.load(std::memory_order_acquire)
					|| state->sessionId.load(std::memory_order_acquire) != sessionId) return;
				QList<FileRecord> fileRecords;
				bool queryOk = false;

				if (!dbFilePath.isEmpty() && !ShardManager::instance().isShardBeingDeleted()) {
					QString connName;
					{
						QSqlDatabase threadDb = ShardManager::instance().createTemporaryConnection(dbFilePath, "stats_filepage");
						if (threadDb.isValid() && threadDb.isOpen()) {
							connName = threadDb.connectionName();
							bool useReverse = (offset > totalCount / 2) && (totalCount > pageSize * 2);
							int queryOffset = offset;
							int queryLimit = pageSize;
							if (useReverse) {
								int endPos = offset + pageSize;
								if (endPos > totalCount) endPos = totalCount;
								queryOffset = totalCount - endPos;
								queryLimit = endPos - offset;
								if (queryOffset < 0) queryOffset = 0;
							}
							QString orderDir = useReverse ? "DESC" : "ASC";

							QSqlQuery query(threadDb);
							if (useReverse) {
								query.prepare(R"(
						SELECT id, task_id, subtask_id, file_path, file_name, file_extension, file_size,
						       bytes_copied, progress, status, error_message,
						       checksum, checksum_type, checksum_date,
						       destination_path, created_date
						FROM file_records
						WHERE task_id = :task_id AND (subtask_id IS NULL OR subtask_id = '' OR subtask_id = '0')
						ORDER BY file_name DESC
						LIMIT :limit OFFSET :offset
					)");
							} else {
								query.prepare(R"(
						SELECT id, task_id, subtask_id, file_path, file_name, file_extension, file_size,
						       bytes_copied, progress, status, error_message,
						       checksum, checksum_type, checksum_date,
						       destination_path, created_date
						FROM file_records
						WHERE task_id = :task_id AND (subtask_id IS NULL OR subtask_id = '' OR subtask_id = '0')
						ORDER BY file_name ASC
						LIMIT :limit OFFSET :offset
					)");
							}
							query.bindValue(":task_id", taskId);
							query.bindValue(":limit", queryLimit);
							query.bindValue(":offset", queryOffset);

							if (query.exec()) {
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
									QString checksumDateStr = query.value(13).toString();
									if (!checksumDateStr.isEmpty())
										fr.checksumDate = QDateTime::fromString(checksumDateStr, Qt::ISODate);
									fr.destinationPath = query.value(14).toString();
									QString createdDateStr = query.value(15).toString();
									if (!createdDateStr.isEmpty())
										fr.createdDate = QDateTime::fromString(createdDateStr, Qt::ISODate);
									fileRecords.append(fr);
								}
								queryOk = query.lastError().type() == QSqlError::NoError;
							} else {
								
								qWarning() << "StatisticsQueryDialog: Failed to query paginated file records for task"
								           << taskId << ":" << query.lastError().text();
							}
							if (useReverse && fileRecords.size() > 1) {
								std::reverse(fileRecords.begin(), fileRecords.end());
							}
						}
					} 
					if (!connName.isEmpty()) {
						ShardManager::instance().releaseTemporaryConnection(connName);
					}
				}

				QMetaObject::invokeMethod(self,
					[self, sessionId, operationId, page, fileRecords, taskName, taskCreatedAt, queryOk]() {
					if (!self || !self->isOperationCurrent(OperationKind::File, sessionId, operationId)) return;
					self->resetOperationBusyState(OperationKind::File);
					if (!queryOk) {
						self->setElidedLabelText(self->m_fileResultLabel,
							StatisticsQueryDialog::tr("File query failed; previous results kept. Please retry."));
						return;
					}
					self->m_fileCurrentPage = page;

					self->m_fileResults.clear();
					for (const FileRecord& fr : fileRecords) {
						FileQueryResult fqr;
						fqr.fileRecord = fr;
						fqr.taskName = taskName;
						fqr.taskCreatedAt = taskCreatedAt;
						self->m_fileResults.append(fqr);
					}

					self->showFilePage(0);
					self->updateFilePaginationWidget();
					});
			});
		return;
	}

	
	m_fileCurrentPage = page;
	int start = page * m_filePageSize;
	int end = qMin(start + m_filePageSize, m_fileAllResults.size());
	m_fileResults = m_fileAllResults.mid(start, end - start);

	showFilePage(0);
	updateFilePaginationWidget();
}

void StatisticsQueryDialog::toggleFileFormatPopup()
{
	if (m_fileFormatPopup->isVisible()) {
		m_fileFormatPopup->hide();
		return;
	}

	
	qint64 now = QDateTime::currentMSecsSinceEpoch();
	if (now - m_fileFormatPopupCloseTime < 200) {
		return;
	}

	QPoint pos = m_fileFormatBtn->mapToGlobal(QPoint(0, m_fileFormatBtn->height()));
	int popupWidth = qMax(m_fileFormatBtn->width(), 200);
	m_fileFormatPopup->setFixedWidth(popupWidth);
	m_fileFormatPopup->adjustSize();
	m_fileFormatPopup->setFixedWidth(popupWidth);
	m_fileFormatPopup->move(pos);
	m_fileFormatPopup->show();
}

ProgressCallback StatisticsQueryDialog::createProgressCallback(quint64 sessionId, quint64 operationId)
{
	QPointer<StatisticsQueryDialog> self = this;
	auto state = m_asyncState;
	return [self, state, sessionId, operationId](int permille, const QString& phaseText) {
		if (state->shuttingDown.load(std::memory_order_acquire)
			|| state->sessionId.load(std::memory_order_acquire) != sessionId) return;
		QMetaObject::invokeMethod(self, [self, sessionId, operationId, permille, phaseText]() {
			if (!self || !self->isOperationCurrent(OperationKind::Report, sessionId, operationId)) return;
			self->updateProgressDisplay(permille, phaseText);
		}, Qt::QueuedConnection);
	};
}

void StatisticsQueryDialog::updateProgressDisplay(int permille, const QString& phaseText)
{
	int cur = m_globalProgressBar->value();
	if (permille > cur) {
		if (m_globalProgressAnim) {
			m_globalProgressAnim->stop();
			m_globalProgressAnim = nullptr;
		}
		auto* anim = new QPropertyAnimation(m_globalProgressBar, "value");
		anim->setDuration(300);
		anim->setStartValue(cur);
		anim->setEndValue(permille);
		anim->setEasingCurve(QEasingCurve::OutCubic);
		m_globalProgressAnim = anim;
		connect(anim, &QObject::destroyed, this, [this, anim](QObject*) {
			if (m_globalProgressAnim == anim) m_globalProgressAnim = nullptr;
		});
		
		connect(anim, &QPropertyAnimation::valueChanged, this, [this](const QVariant& val) {
			int v = val.toInt();
			m_globalProgressBar->setFormat(QString("%1%").arg(v / 10));
		});
		anim->start(QAbstractAnimation::DeleteWhenStopped);
	} else {
		
		m_globalProgressBar->setFormat(QString("%1%").arg(permille / 10));
	}

	Q_UNUSED(phaseText);
}

