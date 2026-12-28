/*
 * DataClonePro - Task Configuration Panel Implementation
 * Copyright (C) 2026
 */

#include "taskconfigpanel.h"
#include "iconbutton.h"
#include "utils/diskutils.h"
#include "core/taskmanager.h"
#include "core/task.h"
#include "core/filecopier.h"
#include "core/shardmanager.h"
#include "core/schemaversionmanager.h"
#include <QPointer>
#include <QtConcurrent>

#ifdef Q_OS_MAC
#include "platform/macos/macosdevicemonitor.h"
#endif

#ifdef Q_OS_WIN
#include "platform/windows/windowsdeviceinfo.h"
#endif

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QLineEdit>
#include <QComboBox>
#include <QListView>
#include <QCheckBox>
#include <QGroupBox>
#include <QSpinBox>
#include <QPushButton>
#include <QLabel>
#include <QDir>
#include <QStyle>
#include <QIcon>
#include <QPixmap>
#include <QPainter>
#include <QPainterPath>
#include <QMessageBox>
#include <QTreeView>
#include <QFileSystemModel>
#include <QSplitter>
#include <QHeaderView>
#include <QMenu>
#include <QStorageInfo>
#include <QInputDialog>
#include <QTimer>
#include <QProcess>
#include <QPointer>
#include <QCoreApplication>
#include <QApplication>
#include <QFileSystemWatcher>
#include <QSortFilterProxyModel>
#include <QSet>

namespace {




inline bool isActiveTaskStatus(Task::Status status)
{
    return Task::isActiveStatus(status);
}











inline bool isTaskPathOnDrive(const QString& taskPath, const QString& drivePath)
{
    if (taskPath.isEmpty() || drivePath.isEmpty()) {
        return false;
    }
    return DiskUtils::areSameDisk(taskPath, drivePath);
}

} 
#include <QSet>
#include <QSharedPointer>
#include <QThread>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QDebug>
#include <functional>
#include <cmath>
#include <stdexcept>
#include <QEvent>


class HoverIconFilter : public QObject
{
public:
	HoverIconFilter(QPushButton* btn, const QIcon& normal, const QIcon& hover, QObject* parent)
		: QObject(parent), m_btn(btn), m_normal(normal), m_hover(hover) {}
protected:
	bool eventFilter(QObject* obj, QEvent* event) override {
		
		if (m_btn && obj == m_btn.data()) {
			if (event->type() == QEvent::Enter) m_btn->setIcon(m_hover);
			else if (event->type() == QEvent::Leave) m_btn->setIcon(m_normal);
		}
		return QObject::eventFilter(obj, event);
	}
private:
	QPointer<QPushButton> m_btn;  
	QIcon m_normal;
	QIcon m_hover;
};

#ifdef Q_OS_WIN
#include <windows.h>
#include <dbt.h>
#include <cfgmgr32.h>
#include <setupapi.h>
#include <winioctl.h>
#pragma comment(lib, "setupapi.lib")
#pragma comment(lib, "cfgmgr32.lib")
#endif

#ifdef Q_OS_MAC
 
class VolumesFilterProxyModel : public QSortFilterProxyModel
{
public:
	explicit VolumesFilterProxyModel(const QSet<QString>* removedDrives, QObject* parent = nullptr)
		: QSortFilterProxyModel(parent), m_removedDrives(removedDrives) {}
protected:
	bool filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const override
	{
		QFileSystemModel* fsModel = qobject_cast<QFileSystemModel*>(sourceModel());
		if (!fsModel) return true;

		QModelIndex idx = fsModel->index(sourceRow, 0, sourceParent);
		QString name = fsModel->fileName(idx);

		if (name.startsWith("com.apple."))
			return false;

		if (m_removedDrives && !m_removedDrives->isEmpty()) {
			QString filePath = fsModel->filePath(idx);
			for (const QString& removed : *m_removedDrives) {
				if (filePath == removed || filePath.startsWith(removed + "/")) {
					return false;
				}
			}
		}

		return true;
	}
private:
	const QSet<QString>* m_removedDrives;
};
#endif


#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static const struct {
    ChecksumAlgorithm type;
    const char* displayName;
} kChecksumAlgorithmEntries[] = {
    { ChecksumAlgorithm::MD5,      "MD5" },
    { ChecksumAlgorithm::XXH64,    "XXH64" },
    { ChecksumAlgorithm::XXH3,     "XXH3" },
    { ChecksumAlgorithm::XXH128,   "XXH128" },
    { ChecksumAlgorithm::BLAKE3,   "BLAKE3" },
    { ChecksumAlgorithm::SHA256,   "SHA-256" },
    { ChecksumAlgorithm::FileSize, "FileSize" },
};

static const char* algorithmDisplayName(ChecksumAlgorithm algo)
{
    for (const auto& e : kChecksumAlgorithmEntries) {
        if (e.type == algo) return e.displayName;
    }
    return "XXH64";
}

static ChecksumAlgorithm algorithmFromDisplayName(const QString& name)
{
    for (const auto& e : kChecksumAlgorithmEntries) {
        if (name == QLatin1String(e.displayName)) return e.type;
    }
    return ChecksumAlgorithm::XXH64;
}

TaskConfigPanel::TaskConfigPanel(QWidget* parent)
	: QWidget(parent)
#ifdef Q_OS_MAC
	, m_deviceMonitor(nullptr)
	, m_refreshDebounceTimer(nullptr)
#endif
{
	setupUI();
	
	refreshChecksumAlgorithms();
	updateDestinationVisibility();
	
	
	m_defaultChecksumValue = (m_checksumCombo && m_checksumCombo->count() > 0) ? m_checksumCombo->currentData().toInt() : -1;

	setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
	installEventFilter(this);

#ifdef Q_OS_MAC
	m_refreshDebounceTimer = new QTimer(this);
	m_refreshDebounceTimer->setSingleShot(true);
	m_refreshDebounceTimer->setInterval(1500);
	connect(m_refreshDebounceTimer, &QTimer::timeout, this, [this]() {
		refreshDirTree();
		});

	m_macFocusSink = new QWidget(this);
	m_macFocusSink->setFixedSize(0, 0);
	m_macFocusSink->setFocusPolicy(Qt::ClickFocus);

	connect(qApp, &QApplication::focusChanged, this, [this](QWidget* old, QWidget* now) {
		Q_UNUSED(old);
		QWidget* topWindow = nullptr;
		if (now) topWindow = now->window();
		if (topWindow != window()) return;

		if (now == m_checksumCombo || (m_checksumCombo && now == m_checksumCombo->view())) {
			QTimer::singleShot(0, this, [this]() {
				m_macFocusSink->setFocus();
			});
		}
	});

	connect(m_checksumCombo, QOverload<int>::of(&QComboBox::activated), this, [this]() {
		QTimer::singleShot(0, this, [this]() {
			m_macFocusSink->setFocus();
		});
	});
#endif
}

TaskConfigPanel::~TaskConfigPanel()
{
	
	
	
	if (m_ejectCancelled) {
		m_ejectCancelled->store(true, std::memory_order_release);
	}
	if (m_ejectFuture.isRunning()) {
		m_ejectFuture.waitForFinished();
	}
#ifdef Q_OS_MAC
	if (m_refreshDebounceTimer) {
		m_refreshDebounceTimer->stop();
		m_refreshDebounceTimer->deleteLater();
		m_refreshDebounceTimer = nullptr;
	}
#endif
}

void TaskConfigPanel::setupUI()
{
	
	const int CONFIG_AREA_HEIGHT = 270;

	QVBoxLayout* mainLayout = new QVBoxLayout(this);
	mainLayout->setContentsMargins(10, 10, 10, 10);  
	mainLayout->setSpacing(10);

	
	QHBoxLayout* topLayout = new QHBoxLayout();
	topLayout->setSpacing(20);

	
	QGroupBox* basicGroup = new QGroupBox(tr("Task Configuration"), this);
	basicGroup->setFixedHeight(CONFIG_AREA_HEIGHT);
	
	QHBoxLayout* basicGroupLayout = new QHBoxLayout(basicGroup);
	basicGroupLayout->setContentsMargins(6, 0, 6, 6);
	basicGroupLayout->setSpacing(8);

	
	m_fileSystemModel = new QFileSystemModel(this);
#ifdef Q_OS_MAC
	
	m_fileSystemModel->setRootPath("/Volumes");
#else
	m_fileSystemModel->setRootPath("");
#endif
	m_fileSystemModel->setFilter(QDir::AllDirs | QDir::Drives | QDir::NoDotAndDotDot);

	m_dirTreeView = new ArrowTreeView(this);
#ifdef Q_OS_MAC
	m_volumesProxyModel = new VolumesFilterProxyModel(&m_manuallyRemovedDrives, this);
	m_volumesProxyModel->setSourceModel(m_fileSystemModel);
	m_dirTreeView->setModel(m_volumesProxyModel);
	m_dirTreeView->setRootIndex(m_volumesProxyModel->mapFromSource(m_fileSystemModel->index("/Volumes")));
	m_volumesWatcher = new QFileSystemWatcher(this);
	m_volumesWatcher->addPath(QStringLiteral("/Volumes"));
	connect(m_volumesWatcher, &QFileSystemWatcher::directoryChanged,
	        this, &TaskConfigPanel::onVolumesDirectoryChanged);
#else
	m_dirTreeView->setModel(m_fileSystemModel);
	m_dirTreeView->setRootIndex(m_fileSystemModel->index(""));
#endif
	
	m_dirTreeView->setHeaderHidden(true);
	for (int col = 1; col < m_fileSystemModel->columnCount(); ++col) {
		m_dirTreeView->hideColumn(col);
	}
	m_dirTreeView->setDragEnabled(true);
	m_dirTreeView->setDragDropMode(QAbstractItemView::DragOnly);
	m_dirTreeView->setSelectionMode(QAbstractItemView::SingleSelection);
	m_dirTreeView->setAnimated(true);
	m_dirTreeView->setIndentation(16);
	m_dirTreeView->setStyleSheet(
		"QTreeView { background-color: #1e1e1e; border: 1px solid #3c3c3c; color: #cccccc; font-size: 9pt; padding-top: 14px; padding-left: 14px; outline: none; }"
		"QTreeView::item { padding-top: 2px; padding-bottom: 2px; outline: none; border: none; }"
		"QTreeView::item:hover { background-color: #2a2d2e; outline: none; border: none; }"
		"QTreeView::item:selected { background-color: #6e4c9e; color: #ffffff; outline: none; border: none; }"
		"QTreeView::item:focus { outline: none; border: none; }"
		
		"QScrollBar:vertical { background: #1e1e1e; width: 8px; }"
		"QScrollBar::handle:vertical { background: #5a5a5a; min-height: 20px; border-radius: 4px; }"
		"QScrollBar::handle:vertical:hover { background: #787878; }"
		"QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; }"
		"QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: #1e1e1e; }"
		"QScrollBar:horizontal { background: #1e1e1e; height: 8px; }"
		"QScrollBar::handle:horizontal { background: #5a5a5a; min-width: 20px; border-radius: 4px; }"
		"QScrollBar::handle:horizontal:hover { background: #787878; }"
		"QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0px; }"
		"QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: #1e1e1e; }"
	);

	basicGroupLayout->addWidget(m_dirTreeView, 2);

	
	m_dirTreeView->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(m_dirTreeView, &QTreeView::customContextMenuRequested,
		this, &TaskConfigPanel::showDirTreeContextMenu);

	
	QWidget* formWidget = new QWidget(this);

	
	QGridLayout* leftGrid = new QGridLayout(formWidget);
	m_formGrid = leftGrid;
	leftGrid->setContentsMargins(10, 2, 8, 0);
	leftGrid->setHorizontalSpacing(8);
	leftGrid->setVerticalSpacing(6);

	QIcon plusIcon = IconButton::createPlusIcon(14, QColor(180, 180, 180));
	QIcon minusIcon = IconButton::createMinusIcon(14, QColor(180, 180, 180));

	int row = 0;

	
	leftGrid->addWidget(new QLabel(tr("Task Name:")), row, 0);
	m_taskNameEdit = new QLineEdit(this);
	m_taskNameEdit->setPlaceholderText(tr("Enter task name"));
	leftGrid->addWidget(m_taskNameEdit, row, 1);
	
	QWidget* taskNameBtnArea = new QWidget(this);
	taskNameBtnArea->setFixedWidth(210);
	QHBoxLayout* taskNameBtnLayout = new QHBoxLayout(taskNameBtnArea);
	taskNameBtnLayout->setContentsMargins(0, 0, 4, 0);
	taskNameBtnLayout->setAlignment(Qt::AlignTop | Qt::AlignRight);
	QIcon clearIcon = IconButton::createRefreshIcon(16, QColor(140, 140, 140));
	QIcon clearIconHover = IconButton::createRefreshIcon(16, QColor("#7c4dff"));
	m_clearBtn = new QPushButton(this);
	m_clearBtn->setFixedSize(28, 28);
	m_clearBtn->setIcon(clearIcon);
	m_clearBtn->setIconSize(QSize(16, 16));
	m_clearBtn->setToolTip(tr("Clear all fields"));
	m_clearBtn->setCursor(Qt::PointingHandCursor);
	m_clearBtn->setStyleSheet(
		"QPushButton { background: transparent; border: none; padding: 0px; }"
	);
	
	m_clearBtn->installEventFilter(new HoverIconFilter(m_clearBtn, clearIcon, clearIconHover, m_clearBtn));
	connect(m_clearBtn, &QPushButton::clicked, this, [this]() {
		m_taskNameEdit->clear();
		m_sourcePathEdit->clear();
		m_dest1PathEdit->clear();
		m_dest2PathEdit->clear();
		m_dest3PathEdit->clear();
		});
	taskNameBtnLayout->addWidget(m_clearBtn);
	leftGrid->addWidget(taskNameBtnArea, row, 2);
	leftGrid->setRowStretch(row, 1);
	row++;

	
	connect(m_taskNameEdit, &QLineEdit::textChanged, this, [this](const QString& text) {
		setFieldError(m_taskNameEdit, false);
		int width = calcDisplayWidth(text.trimmed());
		if (width > MAX_TASK_NAME_WIDTH) {
			setInfoMessage(TaskConfigPanel::tr("Task name too long (max 40 characters)"), true);
		}
		else if (!m_warningLabel->isHidden()
			&& m_warningLabel->text() == TaskConfigPanel::tr("Task name too long (max 40 characters)")) {
			
			clearInfoMessage();
		}
		});

	
	leftGrid->addWidget(new QLabel(tr("Source Directory:")), row, 0);
	m_sourcePathEdit = new DropLineEdit(this);
	m_sourcePathEdit->m_acceptDirsOnly = true;
	m_sourcePathEdit->setPlaceholderText(tr("Drag folder from tree"));
	leftGrid->addWidget(m_sourcePathEdit, row, 1);
	QWidget* sourceSpacer = new QWidget(this);
	sourceSpacer->setFixedWidth(210);
	leftGrid->addWidget(sourceSpacer, row, 2);  
	leftGrid->setRowStretch(row, 1);
	row++;

	
	connect(m_sourcePathEdit, &QLineEdit::textChanged, this, [this](const QString& text) {
		setFieldError(m_sourcePathEdit, false);
		if (m_taskNameEdit->text().isEmpty() && !text.isEmpty()) {
			QDir dir(text);
			QString dirName = dir.dirName();
			if (!dirName.isEmpty() && !dirName.endsWith(':') && text.length() > 3) {
				m_taskNameEdit->setText(dirName);
			}
		}
		
		autoAppendSourceDirToDestinations();
		});

	
	connect(m_sourcePathEdit, &DropLineEdit::pathDropped, this, [this]() {
		QString sourcePath = m_sourcePathEdit->text();
		if (!sourcePath.isEmpty()) {
			QDir dir(sourcePath);
			QString dirName = dir.dirName();
			if (!dirName.isEmpty() && !dirName.endsWith(':') && sourcePath.length() > 3) {
				m_taskNameEdit->setText(dirName);
			}
		}
		m_dest1PathEdit->clear();
		m_dest2PathEdit->clear();
		m_dest3PathEdit->clear();
		checkSameDiskWarningOnDrop();
		});

	
	m_dest1Label = new QLabel(tr("Destination:"), this);
	leftGrid->addWidget(m_dest1Label, row, 0);
	m_dest1PathEdit = new DropLineEdit(this);
	m_dest1PathEdit->m_acceptDirsOnly = true;
	m_dest1PathEdit->setPlaceholderText(tr("Drag folder from tree"));
	leftGrid->addWidget(m_dest1PathEdit, row, 1);
	connect(m_dest1PathEdit, &QLineEdit::textChanged, this, [this]() {
		setFieldError(m_dest1PathEdit, false);
		autoAppendSourceDirToSingleDest(m_dest1PathEdit);
		});
	
	connect(m_dest1PathEdit, &DropLineEdit::pathDropped, this, [this]() {
		checkSameDiskWarningOnDrop();
		});

	
	QWidget* dest1BtnContainer = new QWidget(this);
	dest1BtnContainer->setFixedWidth(210);
	QHBoxLayout* dest1BtnLayout = new QHBoxLayout(dest1BtnContainer);
	dest1BtnLayout->setContentsMargins(0, 0, 0, 0);
	dest1BtnLayout->setSpacing(5);
	m_addDest2Btn = IconButton::createWithText(this, plusIcon, tr("Add"), tr("Add second destination"));
	m_addDest2Btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	dest1BtnLayout->addWidget(m_addDest2Btn);
	connect(m_addDest2Btn, &QPushButton::clicked, this, &TaskConfigPanel::onAddDest2);
	leftGrid->addWidget(dest1BtnContainer, row, 2);
	leftGrid->setRowStretch(row, 1);
	row++;

	
	m_dest2Label = new QLabel(tr("Destination 2:"), this);
	leftGrid->addWidget(m_dest2Label, row, 0);
	m_dest2PathEdit = new DropLineEdit(this);
	m_dest2PathEdit->m_acceptDirsOnly = true;
	m_dest2PathEdit->setPlaceholderText(tr("Drag folder from tree"));
	leftGrid->addWidget(m_dest2PathEdit, row, 1);
	connect(m_dest2PathEdit, &QLineEdit::textChanged, this, [this]() {
		setFieldError(m_dest2PathEdit, false);
		autoAppendSourceDirToSingleDest(m_dest2PathEdit);
		});
	
	connect(m_dest2PathEdit, &DropLineEdit::pathDropped, this, [this]() {
		checkSameDiskWarningOnDrop();
		});

	
	m_dest2BtnContainer = new QWidget(this);
	m_dest2BtnContainer->setFixedWidth(210);
	QHBoxLayout* dest2BtnLayout = new QHBoxLayout(m_dest2BtnContainer);
	dest2BtnLayout->setContentsMargins(0, 0, 0, 0);
	dest2BtnLayout->setSpacing(5);
	m_addDest3Btn = IconButton::createWithText(this, plusIcon, tr("Add"), tr("Add third destination"));
	m_addDest3Btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	dest2BtnLayout->addWidget(m_addDest3Btn);
	connect(m_addDest3Btn, &QPushButton::clicked, this, &TaskConfigPanel::onAddDest3);
	m_removeDest2Btn = IconButton::createWithText(this, minusIcon, tr("Remove"), tr("Remove this destination"));
	m_removeDest2Btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	dest2BtnLayout->addWidget(m_removeDest2Btn);
	connect(m_removeDest2Btn, &QPushButton::clicked, this, &TaskConfigPanel::onRemoveDest2);
	leftGrid->addWidget(m_dest2BtnContainer, row, 2);
	
	showDest2Row(false);
	leftGrid->setRowStretch(row, 1);
	row++;

	
	m_dest3Label = new QLabel(tr("Destination 3:"), this);
	leftGrid->addWidget(m_dest3Label, row, 0);
	m_dest3PathEdit = new DropLineEdit(this);
	m_dest3PathEdit->m_acceptDirsOnly = true;
	m_dest3PathEdit->setPlaceholderText(tr("Drag folder from tree"));
	leftGrid->addWidget(m_dest3PathEdit, row, 1);
	connect(m_dest3PathEdit, &QLineEdit::textChanged, this, [this]() {
		setFieldError(m_dest3PathEdit, false);
		autoAppendSourceDirToSingleDest(m_dest3PathEdit);
		});
	
	connect(m_dest3PathEdit, &DropLineEdit::pathDropped, this, [this]() {
		checkSameDiskWarningOnDrop();
		});

	
	m_dest3BtnContainer = new QWidget(this);
	m_dest3BtnContainer->setFixedWidth(210);
	QHBoxLayout* dest3BtnLayout = new QHBoxLayout(m_dest3BtnContainer);
	dest3BtnLayout->setContentsMargins(0, 0, 0, 0);
	dest3BtnLayout->setSpacing(5);
	m_removeDest3Btn = IconButton::createWithText(this, minusIcon, tr("Remove"), tr("Remove this destination"));
	m_removeDest3Btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	dest3BtnLayout->addWidget(m_removeDest3Btn);
	connect(m_removeDest3Btn, &QPushButton::clicked, this, &TaskConfigPanel::onRemoveDest3);
	leftGrid->addWidget(m_dest3BtnContainer, row, 2);
	
	showDest3Row(false);
	leftGrid->setRowStretch(row, 1);

	
	leftGrid->setColumnStretch(1, 1);
	
	leftGrid->setColumnStretch(2, 0);

	basicGroupLayout->addWidget(formWidget, 3);

	topLayout->addWidget(basicGroup, 1);

	
	topLayout->addSpacing(15);

	
	QGroupBox* rightGroup = new QGroupBox(tr("Settings"), this);
	rightGroup->setFixedHeight(CONFIG_AREA_HEIGHT);

	
	QHBoxLayout* settingsMainLayout = new QHBoxLayout(rightGroup);
	settingsMainLayout->setContentsMargins(10, 12, 10, 10);
	settingsMainLayout->setSpacing(15);

	
	QVBoxLayout* settingsLeftLayout = new QVBoxLayout();
	settingsLeftLayout->setSpacing(12);

	QLabel* verifyTitle = new QLabel(tr("Verification:"), this);
	verifyTitle->setStyleSheet("font-weight: bold; color: #cccccc;");
	settingsLeftLayout->addWidget(verifyTitle);

	QHBoxLayout* checksumLayout = new QHBoxLayout();
	checksumLayout->addWidget(new QLabel(tr("Algorithm:")));
	m_checksumCombo = new QComboBox(this);
	m_checksumCombo->setStyleSheet(
		"QComboBox { background-color: #3c3c3c; }"
		"QComboBox:hover { border-color: #3c3c3c; }"
		"QComboBox:focus { border-color: #3c3c3c; }"
		"QComboBox QAbstractItemView { background-color: #252526; border: 1px solid #3c3c3c; selection-background-color: #6e4c9e; selection-color: #ffffff; }"
		"QComboBox QAbstractItemView::item { height: 24px; padding-left: 4px; }"
		"QComboBox QAbstractItemView::item:selected { background-color: #6e4c9e; color: #ffffff; }"
		"QComboBox QAbstractItemView::item:hover { background-color: #6e4c9e; color: #ffffff; }"
	);
#ifdef Q_OS_MAC
	m_checksumCombo->setView(new QListView());
	m_checksumCombo->setAttribute(Qt::WA_MacShowFocusRect, false);
#endif
	checksumLayout->addWidget(m_checksumCombo, 1);
	settingsLeftLayout->addLayout(checksumLayout);

	settingsLeftLayout->addStretch(1);
	settingsMainLayout->addLayout(settingsLeftLayout, 3);

	
	settingsMainLayout->addStretch(1);

	
	QVBoxLayout* settingsRightLayout = new QVBoxLayout();
	settingsRightLayout->setSpacing(6);

	QLabel* dirLabel = new QLabel(tr("Directory:"), this);
	dirLabel->setStyleSheet("font-weight: bold; color: #cccccc;");
	settingsRightLayout->addWidget(dirLabel);

	m_keepSourceDirNameCheck = new QCheckBox(tr("Keep source last directory name"), this);
	m_keepSourceDirNameCheck->setChecked(true);
	m_keepSourceDirNameCheck->setToolTip(tr("Automatically append source directory name to destination path"));
	m_keepSourceDirNameCheck->setStyleSheet("QCheckBox { background: transparent; }");
	settingsRightLayout->addWidget(m_keepSourceDirNameCheck);

	settingsRightLayout->addSpacing(10);

	QLabel* processLabel = new QLabel(tr("Process:"), this);
	processLabel->setStyleSheet("font-weight: bold; color: #cccccc;");
	settingsRightLayout->addWidget(processLabel);

	m_skipIdenticalCheck = new QCheckBox(tr("Skip identical files"), this);
	m_skipIdenticalCheck->setToolTip(tr("Skip files that already exist at destination and are identical (verified by selected algorithm)"));
	m_skipIdenticalCheck->setStyleSheet("QCheckBox { background: transparent; }");
	settingsRightLayout->addWidget(m_skipIdenticalCheck);

	settingsRightLayout->addSpacing(6);

	m_parallelCopyCheck = new QCheckBox(tr("Destination 1 copy simultaneously"), this);
	m_parallelCopyCheck->setChecked(false);
	m_parallelCopyCheck->setToolTip(tr("When enabled, sub-tasks copy simultaneously: source read once, write to all destinations at the same time"));
	m_parallelCopyCheck->setStyleSheet("QCheckBox { background: transparent; }");
	settingsRightLayout->addWidget(m_parallelCopyCheck);

	settingsRightLayout->addSpacing(10);

	QLabel* notifyLabel = new QLabel(tr("Notification:"), this);
	notifyLabel->setStyleSheet("font-weight: bold; color: #cccccc;");
	settingsRightLayout->addWidget(notifyLabel);

	m_notificationCheck = new QCheckBox(tr("Notify on completion"), this);
	m_notificationCheck->setToolTip(tr("Send email notification when task completes (requires configuring sender email in Settings)"));
	m_notificationCheck->setStyleSheet("QCheckBox { background: transparent; }");
	connect(m_notificationCheck, &QCheckBox::toggled, this, &TaskConfigPanel::onNotificationCheckChanged);
	settingsRightLayout->addWidget(m_notificationCheck);

	settingsRightLayout->addStretch(1);
	settingsMainLayout->addLayout(settingsRightLayout, 3);

	topLayout->addWidget(rightGroup, 1);

	mainLayout->addLayout(topLayout);

	
	
	QHBoxLayout* buttonLayout = new QHBoxLayout();
	buttonLayout->setSpacing(20);  
	buttonLayout->setContentsMargins(0, 10, 0, 5);

	
	QWidget* leftButtonArea = new QWidget(this);
	QHBoxLayout* leftButtonLayout = new QHBoxLayout(leftButtonArea);
	leftButtonLayout->setContentsMargins(0, 0, 0, 0);
	m_infoIcon = new QLabel(this);
	m_infoIcon->setFixedSize(18, 18);
	m_infoIcon->setPixmap(createBulbIcon(18, QColor("#555555")));  
	leftButtonLayout->addWidget(m_infoIcon);
	leftButtonLayout->addSpacing(2);
	m_infoPrefix = new QLabel(tr("New message: "), this);
	m_infoPrefix->setStyleSheet("QLabel { color: #808080; font-size: 9pt; }");
	m_infoPrefix->setVisible(false);
	leftButtonLayout->addWidget(m_infoPrefix);
	m_warningLabel = new QLabel(this);
	m_warningLabel->setStyleSheet("QLabel { color: #e8a855; font-size: 9pt; }");
	m_warningLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
	m_warningLabel->setWordWrap(true);
	m_warningLabel->setVisible(false);
	leftButtonLayout->addWidget(m_warningLabel);
	leftButtonLayout->addStretch();
	buttonLayout->addWidget(leftButtonArea, 1);  

	
	QWidget* rightButtonArea = new QWidget(this);
	QHBoxLayout* rightButtonLayout = new QHBoxLayout(rightButtonArea);
	rightButtonLayout->setContentsMargins(0, 0, 0, 0);

	
	QIcon taskIcon = IconButton::createTaskIcon(16, QColor(255, 255, 255));  
	m_createButton = new QPushButton(tr("  Create Task"), this);  
	m_createButton->setIcon(taskIcon);
	m_createButton->setIconSize(QSize(16, 16));
	m_createButton->setToolTip(tr("Create a new backup task"));
	m_createButton->setObjectName("createTaskBtn");
	connect(m_createButton, &QPushButton::clicked, this, &TaskConfigPanel::onCreateButtonClicked);
	rightButtonLayout->addStretch();  
	rightButtonLayout->addWidget(m_createButton);
	buttonLayout->addWidget(rightButtonArea, 1);  

	mainLayout->addLayout(buttonLayout);
}

void TaskConfigPanel::showDest2Row(bool show)
{
	m_dest2Label->setVisible(show);
	m_dest2PathEdit->setVisible(show);
	m_dest2BtnContainer->setVisible(show);
	m_formGrid->setRowStretch(3, show ? 1 : 0);
}

void TaskConfigPanel::showDest3Row(bool show)
{
	m_dest3Label->setVisible(show);
	m_dest3PathEdit->setVisible(show);
	m_dest3BtnContainer->setVisible(show);
	m_formGrid->setRowStretch(4, show ? 1 : 0);
}

void TaskConfigPanel::updateDestinationVisibility()
{
	bool dest2Visible = m_dest2Label->isVisible();
	bool dest3Visible = m_dest3Label->isVisible();

	
	if (dest2Visible || dest3Visible) {
		m_dest1Label->setText(tr("Destination 1:"));
	}
	else {
		m_dest1Label->setText(tr("Destination:"));
	}

	
	m_addDest2Btn->setVisible(!dest2Visible);

	
	m_addDest3Btn->setVisible(dest2Visible && !dest3Visible);

	
	updateParallelCopyLabel();
}

void TaskConfigPanel::updateParallelCopyLabel()
{
	int destCount = 1;
	if (m_dest2Label->isVisible()) destCount++;
	if (m_dest3Label->isVisible()) destCount++;

	if (destCount <= 1) {
		m_parallelCopyCheck->setVisible(false);
	}
	else {
		m_parallelCopyCheck->setVisible(true);
		m_parallelCopyCheck->setText(
			tr("Destination 1-%1 copy simultaneously").arg(destCount));
	}
}


static bool isSameDirName(const QString& a, const QString& b)
{
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
	return a.compare(b, Qt::CaseInsensitive) == 0;
#else
	return a == b;
#endif
}

void TaskConfigPanel::autoAppendSourceDirToSingleDest(DropLineEdit* destEdit)
{
	if (!m_keepSourceDirNameCheck->isChecked()) return;
	QString destPath = destEdit->text().trimmed();
	if (destPath.isEmpty()) return;

	QString sourceDirName = getSourceDirName();
	if (sourceDirName.isEmpty()) return;

	QDir dir(destPath);
	if (isSameDirName(dir.dirName(), sourceDirName)) return;

	destEdit->blockSignals(true);
	destEdit->setText(QDir::toNativeSeparators(dir.filePath(sourceDirName)));
	destEdit->blockSignals(false);
}

void TaskConfigPanel::autoAppendSourceDirToDestinations()
{
	if (!m_keepSourceDirNameCheck->isChecked()) return;
	if (getSourceDirName().isEmpty()) return;

	autoAppendSourceDirToSingleDest(m_dest1PathEdit);
	if (m_dest2Label->isVisible()) {
		autoAppendSourceDirToSingleDest(m_dest2PathEdit);
	}
	if (m_dest3Label->isVisible()) {
		autoAppendSourceDirToSingleDest(m_dest3PathEdit);
	}
}

QString TaskConfigPanel::getSourceDirName() const
{
	QString sourcePath = m_sourcePathEdit->text();
	if (sourcePath.isEmpty()) {
		return QString();
	}

	QDir sourceDir(sourcePath);
	QString dirName = sourceDir.dirName();

	
	
	if (dirName.isEmpty() || dirName.endsWith(':') || sourcePath.length() <= 3) {
		return QString();
	}

	return dirName;
}

QString TaskConfigPanel::appendSourceDirName(const QString& destPath) const
{
	if (!m_keepSourceDirNameCheck->isChecked()) {
		return destPath;
	}

	QString sourceDirName = getSourceDirName();
	if (sourceDirName.isEmpty()) {
		return destPath;
	}

	
	return QDir::toNativeSeparators(QDir(destPath).filePath(sourceDirName));
}

QString TaskConfigPanel::ensureSourceDirAppended(const QString& destPath) const
{
	if (!m_keepSourceDirNameCheck->isChecked()) {
		return destPath;
	}

	QString sourceDirName = getSourceDirName();
	if (sourceDirName.isEmpty()) {
		return destPath;
	}

	
	QDir dir(destPath);
	if (isSameDirName(dir.dirName(), sourceDirName)) {
		return destPath;
	}

	return QDir::toNativeSeparators(dir.filePath(sourceDirName));
}

void TaskConfigPanel::onAddDest2()
{
	showDest2Row(true);
	updateDestinationVisibility();
}

void TaskConfigPanel::onAddDest3()
{
	showDest3Row(true);
	updateDestinationVisibility();
}

void TaskConfigPanel::onRemoveDest2()
{
	
	QMessageBox::StandardButton reply = QMessageBox::question(
		this,
		tr("Remove Destination"),
		tr("Are you sure you want to remove Destination 2?"),
		QMessageBox::Yes | QMessageBox::No,
		QMessageBox::No
	);

	if (reply != QMessageBox::Yes) {
		return;
	}

	if (m_dest3Label->isVisible() && !m_dest3PathEdit->text().trimmed().isEmpty()) {
		
		m_dest2PathEdit->setText(m_dest3PathEdit->text());
		m_dest3PathEdit->clear();
		showDest3Row(false);
		showDest2Row(true);
	} else {
		m_dest2PathEdit->clear();
		m_dest3PathEdit->clear();
		showDest3Row(false);
		showDest2Row(false);
	}
	updateDestinationVisibility();
}

void TaskConfigPanel::onRemoveDest3()
{
	
	QMessageBox::StandardButton reply = QMessageBox::question(
		this,
		tr("Remove Destination"),
		tr("Are you sure you want to remove Destination 3?"),
		QMessageBox::Yes | QMessageBox::No,
		QMessageBox::No
	);

	if (reply != QMessageBox::Yes) {
		return;
	}

	m_dest3PathEdit->clear();
	showDest3Row(false);
	updateDestinationVisibility();
}


TaskConfig TaskConfigPanel::getTaskConfig() const
{
	TaskConfig config;
	
	
	config.taskName = m_taskNameEdit->text().trimmed();
	const QString sourceText = m_sourcePathEdit->text().trimmed();
	config.sourcePath = sourceText;

	
	config.destinationPaths.clear();
	if (!m_dest1PathEdit->text().trimmed().isEmpty()) {
		config.destinationPaths.append(ensureSourceDirAppended(m_dest1PathEdit->text().trimmed()));
	}
	if (m_dest2Label->isVisible() && !m_dest2PathEdit->text().trimmed().isEmpty()) {
		config.destinationPaths.append(ensureSourceDirAppended(m_dest2PathEdit->text().trimmed()));
	}
	if (m_dest3Label->isVisible() && !m_dest3PathEdit->text().trimmed().isEmpty()) {
		config.destinationPaths.append(ensureSourceDirAppended(m_dest3PathEdit->text().trimmed()));
	}

	config.enableCopyPhase = true;  

	
	int checksumIndex = m_checksumCombo->currentIndex();
	if (checksumIndex >= 0) {
		config.checksumAlgorithm = static_cast<ChecksumAlgorithm>(
			m_checksumCombo->itemData(checksumIndex).toInt());
	} else {
		config.checksumAlgorithm = ChecksumAlgorithm::XXH64;
	}

	config.skipIdenticalFiles = m_skipIdenticalCheck->isChecked();
	config.keepSourceDirName = m_keepSourceDirNameCheck->isChecked();
	
	config.parallelCopy = (config.destinationPaths.size() > 1) && m_parallelCopyCheck->isChecked();
	config.enableNotification = m_notificationCheck->isChecked();

	return config;
}

void TaskConfigPanel::setTaskConfig(const TaskConfig& config)
{
	
	m_sourcePathEdit->blockSignals(true);
	m_dest1PathEdit->blockSignals(true);
	m_dest2PathEdit->blockSignals(true);
	m_dest3PathEdit->blockSignals(true);
	m_notificationCheck->blockSignals(true);

	m_taskNameEdit->setText(config.taskName);
	m_sourcePathEdit->setText(QDir::toNativeSeparators(config.sourcePath));

	
	m_dest1PathEdit->clear();
	m_dest2PathEdit->clear();
	m_dest3PathEdit->clear();
	showDest2Row(false);
	showDest3Row(false);

	if (config.destinationPaths.size() > 0) {
		m_dest1PathEdit->setText(QDir::toNativeSeparators(config.destinationPaths[0]));
	}
	if (config.destinationPaths.size() > 1) {
		m_dest2PathEdit->setText(QDir::toNativeSeparators(config.destinationPaths[1]));
		showDest2Row(true);
	}
	if (config.destinationPaths.size() > 2) {
		m_dest3PathEdit->setText(QDir::toNativeSeparators(config.destinationPaths[2]));
		showDest3Row(true);
	}
	updateDestinationVisibility();

	
	
	
	{
		removeTemporarilyShownChecksums();
		int matched = -1;
		for (int i = 0; i < m_checksumCombo->count(); ++i) {
			if (static_cast<ChecksumAlgorithm>(m_checksumCombo->itemData(i).toInt()) == config.checksumAlgorithm) {
				matched = i;
				break;
			}
		}
		if (matched < 0) {
			m_checksumCombo->addItem(QLatin1String(algorithmDisplayName(config.checksumAlgorithm)),
			                         static_cast<int>(config.checksumAlgorithm));
			matched = m_checksumCombo->count() - 1;
		}
		m_checksumCombo->setCurrentIndex(matched);
	}

	m_skipIdenticalCheck->setChecked(config.skipIdenticalFiles);
	m_keepSourceDirNameCheck->setChecked(config.keepSourceDirName);
	m_parallelCopyCheck->setChecked(config.parallelCopy);
	m_notificationCheck->setChecked(config.enableNotification && m_emailEnabled);
	updateParallelCopyLabel();

	
	m_sourcePathEdit->blockSignals(false);
	m_dest1PathEdit->blockSignals(false);
	m_dest2PathEdit->blockSignals(false);
	m_dest3PathEdit->blockSignals(false);
	m_notificationCheck->blockSignals(false);
}

void TaskConfigPanel::clearForm()
{
	m_taskNameEdit->clear();
	m_sourcePathEdit->clear();
	m_dest1PathEdit->clear();
	m_dest2PathEdit->clear();
	m_dest3PathEdit->clear();

	
	showDest2Row(false);
	showDest3Row(false);
	updateDestinationVisibility();

	
	removeTemporarilyShownChecksums();
	const ChecksumAlgorithm defaultAlgo = SchemaVersionManager::instance().getDefaultAlgorithm();
	int defaultIndex = -1;
	for (int i = 0; i < m_checksumCombo->count(); ++i) {
		if (static_cast<ChecksumAlgorithm>(m_checksumCombo->itemData(i).toInt()) == defaultAlgo) {
			defaultIndex = i;
			break;
		}
	}
	m_checksumCombo->setCurrentIndex(defaultIndex >= 0 ? defaultIndex : 0);
	m_skipIdenticalCheck->setChecked(false);
	m_keepSourceDirNameCheck->setChecked(true);  
	m_parallelCopyCheck->setChecked(false);
	m_notificationCheck->setChecked(false);
	updateParallelCopyLabel();
	clearAllFieldErrors();

	
	
	m_defaultDest2Visible = false;
	m_defaultDest3Visible = false;
	m_defaultChecksumValue = m_checksumCombo->count() > 0 ? m_checksumCombo->currentData().toInt() : -1;
}


void TaskConfigPanel::checkSameDiskWarningOnDrop()
{
	
	QString sourcePath = m_sourcePathEdit->text();
	QString dest1 = m_dest1PathEdit->text();
	QString dest2 = m_dest2Label->isVisible() ? m_dest2PathEdit->text() : QString();
	QString dest3 = m_dest3Label->isVisible() ? m_dest3PathEdit->text() : QString();

	bool hasMultipleDests = (!dest2.isEmpty()) || (!dest3.isEmpty());

	
	if (!sourcePath.isEmpty()) {
		QStringList sourceWarnings;

		if (!dest1.isEmpty() && DiskUtils::areSameDisk(sourcePath, dest1)) {
			sourceWarnings.append(hasMultipleDests ? tr("Destination 1") : tr("Destination"));
		}
		if (!dest2.isEmpty() && DiskUtils::areSameDisk(sourcePath, dest2)) {
			sourceWarnings.append(tr("Destination 2"));
		}
		if (!dest3.isEmpty() && DiskUtils::areSameDisk(sourcePath, dest3)) {
			sourceWarnings.append(tr("Destination 3"));
		}

		if (!sourceWarnings.isEmpty()) {
			QString warningText = tr("Warning: %1 and source are on the same disk!")
				.arg(sourceWarnings.join(", "));
			setInfoMessage(warningText, true);
			return;  
		}
	}

	
	QStringList destConflicts;

	if (!dest1.isEmpty() && !dest2.isEmpty() && DiskUtils::areSameDisk(dest1, dest2)) {
		destConflicts.append(tr("Destination 1 and 2"));
	}
	if (!dest1.isEmpty() && !dest3.isEmpty() && DiskUtils::areSameDisk(dest1, dest3)) {
		destConflicts.append(tr("Destination 1 and 3"));
	}
	if (!dest2.isEmpty() && !dest3.isEmpty() && DiskUtils::areSameDisk(dest2, dest3)) {
		destConflicts.append(tr("Destination 2 and 3"));
	}

	if (!destConflicts.isEmpty()) {
		QString warningText = tr("Warning: %1 are on the same disk!")
			.arg(destConflicts.join(", "));
		setInfoMessage(warningText, true);
		return;  
	}
}

void TaskConfigPanel::updateWarningLabel()
{
	
}

void TaskConfigPanel::removeTemporarilyShownChecksums()
{
	const QList<ChecksumAlgorithm> visible = SchemaVersionManager::instance().getVisibleAlgorithms();
	for (int i = m_checksumCombo->count() - 1; i >= 0; --i) {
		if (!visible.contains(static_cast<ChecksumAlgorithm>(m_checksumCombo->itemData(i).toInt()))) {
			m_checksumCombo->removeItem(i);
		}
	}
}

void TaskConfigPanel::refreshChecksumAlgorithms()
{
	ChecksumAlgorithm currentAlgo = ChecksumAlgorithm::XXH64;
	int curIdx = m_checksumCombo->currentIndex();
	if (curIdx >= 0) {
		currentAlgo = static_cast<ChecksumAlgorithm>(m_checksumCombo->itemData(curIdx).toInt());
	}

	auto& svm = SchemaVersionManager::instance();
	QList<ChecksumAlgorithm> visible = svm.getVisibleAlgorithms();
	ChecksumAlgorithm defaultAlgo = svm.getDefaultAlgorithm();

	m_checksumCombo->blockSignals(true);
	m_checksumCombo->clear();

	for (const auto& entry : kChecksumAlgorithmEntries) {
		if (visible.contains(entry.type)) {
			m_checksumCombo->addItem(QLatin1String(entry.displayName), static_cast<int>(entry.type));
		}
	}

	if (m_checksumCombo->count() == 0) {
		m_checksumCombo->addItem(QLatin1String(algorithmDisplayName(defaultAlgo)), static_cast<int>(defaultAlgo));
	}

	bool found = false;
	for (int i = 0; i < m_checksumCombo->count(); ++i) {
		if (static_cast<ChecksumAlgorithm>(m_checksumCombo->itemData(i).toInt()) == currentAlgo) {
			m_checksumCombo->setCurrentIndex(i);
			found = true;
			break;
		}
	}
	if (!found) {
		for (int i = 0; i < m_checksumCombo->count(); ++i) {
			if (static_cast<ChecksumAlgorithm>(m_checksumCombo->itemData(i).toInt()) == defaultAlgo) {
				m_checksumCombo->setCurrentIndex(i);
				break;
			}
		}
	}

	m_checksumCombo->blockSignals(false);
}

void TaskConfigPanel::setEmailEnabled(bool enabled)
{
	m_emailEnabled = enabled;
	m_notificationCheck->setEnabled(enabled);
	if (!enabled) {
		m_notificationCheck->setChecked(false);
	}
	updateWarningLabel();
}

void TaskConfigPanel::onNotificationCheckChanged(bool checked)
{
	Q_UNUSED(checked);
	updateWarningLabel();
}

void TaskConfigPanel::onCreateButtonClicked()
{
	clearAllFieldErrors();

	if (!validateCreateInputs()) {
		QString sourcePath = QDir::cleanPath(m_sourcePathEdit->text().trimmed());
		auto isPathConflict = [&](DropLineEdit* edit) -> bool {
			QString destPath = QDir::cleanPath(edit->text().trimmed());
			if (destPath.isEmpty()) return false;
			return (sourcePath == destPath ||
				destPath.startsWith(sourcePath + "/") ||
				destPath.startsWith(sourcePath + "\\") ||
				sourcePath.startsWith(destPath + "/") ||
				sourcePath.startsWith(destPath + "\\"));
		};
		if (isPathConflict(m_dest1PathEdit) ||
			(m_dest2Label->isVisible() && isPathConflict(m_dest2PathEdit)) ||
			(m_dest3Label->isVisible() && isPathConflict(m_dest3PathEdit))) {
			setInfoMessage(tr("Source and destination paths must not be the same or contain each other"), true);
		} else {
			setInfoMessage(tr("Please fill in all required fields"), true);
		}
		return;
	}

	if (m_taskNameEdit->text().trimmed().isEmpty()) {
		QString sourcePath = m_sourcePathEdit->text().trimmed();
		if (!sourcePath.isEmpty()) {
			QDir dir(sourcePath);
			QString dirName = dir.dirName();
			if (dirName.isEmpty() || dirName.endsWith(':') || sourcePath.length() <= 3) {
				setInfoMessage(tr("Source is a drive root, please enter a task name"), true);
				m_taskNameEdit->setFocus();
				return;
			}
			m_taskNameEdit->setText(dirName);
		}
	}
	emit createTaskRequested();
}

bool TaskConfigPanel::isFormBlank() const
{
	if (m_defaultChecksumValue >= 0 && m_checksumCombo->currentData().toInt() != m_defaultChecksumValue) return false;
	
	if ((!m_dest2Label->isHidden()) != m_defaultDest2Visible || (!m_dest3Label->isHidden()) != m_defaultDest3Visible) return false;
	return m_taskNameEdit->text().trimmed().isEmpty()
		&& m_sourcePathEdit->text().trimmed().isEmpty()
		&& m_dest1PathEdit->text().trimmed().isEmpty()
		&& m_dest2PathEdit->text().trimmed().isEmpty()
		&& m_dest3PathEdit->text().trimmed().isEmpty();
}

void TaskConfigPanel::applyDefaultSettings(const AppSettings& settings)
{
	
	
	
	if (!isFormBlank()) {
		return;
	}

	
	showDest2Row(false);
	showDest3Row(false);

	if (settings.defaultDestinationCount >= 2) {
		showDest2Row(true);
	}
	if (settings.defaultDestinationCount >= 3) {
		showDest3Row(true);
	}
	m_defaultDest2Visible = (settings.defaultDestinationCount >= 2);
	m_defaultDest3Visible = (settings.defaultDestinationCount >= 3);
	m_defaultChecksumValue = static_cast<int>(settings.defaultChecksumAlgorithm); 

	
	if (settings.defaultDestinationCount >= 2) {
		m_dest1Label->setText(tr("Destination 1:"));
	}
	else {
		m_dest1Label->setText(tr("Destination:"));
	}

	
	m_addDest2Btn->setVisible(settings.defaultDestinationCount < 2);
	m_addDest3Btn->setVisible(settings.defaultDestinationCount == 2);

	
	if (settings.defaultDestinationCount >= 2) {
		m_parallelCopyCheck->setVisible(true);
		m_parallelCopyCheck->setText(
			tr("Destination 1-%1 copy simultaneously").arg(settings.defaultDestinationCount));
	}
	else {
		m_parallelCopyCheck->setVisible(false);
	}

	
	for (int i = 0; i < m_checksumCombo->count(); ++i) {
		if (static_cast<ChecksumAlgorithm>(m_checksumCombo->itemData(i).toInt()) == settings.defaultChecksumAlgorithm) {
			m_checksumCombo->setCurrentIndex(i);
			break;
		}
	}
	
	if (m_checksumCombo->count() > 0) {
		m_defaultChecksumValue = m_checksumCombo->currentData().toInt();
	}
}

void TaskConfigPanel::setInfoMessage(const QString& message, bool isWarning)
{
	if (message.isEmpty()) {
		m_infoIcon->setPixmap(createBulbIcon(18, QColor("#555555")));
		m_infoPrefix->setVisible(false);
		m_warningLabel->setVisible(false);
		return;
	}

	QColor iconColor;
	if (isWarning) {
		iconColor = QColor("#e8a855");
		m_warningLabel->setStyleSheet("QLabel { color: #e8a855; font-size: 9pt; }");
	}
	else {
		iconColor = QColor("#969696");
		m_warningLabel->setStyleSheet("QLabel { color: #969696; font-size: 9pt; }");
	}

	m_infoIcon->setPixmap(createBulbIcon(18, iconColor));
	m_warningLabel->setText(message);
	m_warningLabel->setToolTip(message);
	m_infoPrefix->setVisible(true);
	m_warningLabel->setVisible(true);

	
	emit warningMessageChanged(message);
}

void TaskConfigPanel::setInfoMessageWithColor(const QString& message, const QString& color)
{
	if (message.isEmpty()) {
		m_infoIcon->setPixmap(createBulbIcon(18, QColor("#555555")));
		m_infoPrefix->setVisible(false);
		m_warningLabel->setVisible(false);
		return;
	}

	m_infoIcon->setPixmap(createBulbIcon(18, QColor(color)));
	m_warningLabel->setStyleSheet(QString("QLabel { color: %1; font-size: 9pt; }").arg(color));
	m_warningLabel->setText(message);
	m_warningLabel->setToolTip(message);
	m_infoPrefix->setVisible(true);
	m_warningLabel->setVisible(true);
}

void TaskConfigPanel::clearInfoMessage()
{
	m_infoIcon->setPixmap(createBulbIcon(18, QColor("#555555")));
	m_infoPrefix->setVisible(false);
	m_warningLabel->setVisible(false);
}

int TaskConfigPanel::calcDisplayWidth(const QString& text)
{
	int width = 0;
	for (const QChar& ch : text) {
		
		if (ch.unicode() > 0x7F) {
			width += 2;
		}
		else {
			width += 1;
		}
	}
	return width;
}

QPixmap TaskConfigPanel::createBulbIcon(int size, const QColor& color)
{
	QPixmap pixmap(size, size);
	pixmap.fill(Qt::transparent);
	QPainter p(&pixmap);
	p.setRenderHint(QPainter::Antialiasing);

	qreal s = size;
	
	p.setPen(Qt::NoPen);
	p.setBrush(color);
	p.drawEllipse(QRectF(s * 0.15, s * 0.02, s * 0.7, s * 0.65));

	
	p.drawRoundedRect(QRectF(s * 0.3, s * 0.58, s * 0.4, s * 0.25), 1, 1);

	
	QPen linePen(pixmap.toImage().pixelColor(0, 0).alpha() == 0
		? color.darker(140) : color.darker(140));
	linePen.setWidthF(1.0);
	p.setPen(linePen);
	p.drawLine(QPointF(s * 0.32, s * 0.68), QPointF(s * 0.68, s * 0.68));
	p.drawLine(QPointF(s * 0.32, s * 0.76), QPointF(s * 0.68, s * 0.76));

	
	p.setPen(Qt::NoPen);
	p.setBrush(color);
	QPointF tip[3] = {
		QPointF(s * 0.35, s * 0.83),
		QPointF(s * 0.65, s * 0.83),
		QPointF(s * 0.50, s * 0.96)
	};
	p.drawPolygon(tip, 3);

	p.end();
	return pixmap;
}

bool TaskConfigPanel::isTaskNameLengthValid() const
{
	return calcDisplayWidth(m_taskNameEdit->text().trimmed()) <= MAX_TASK_NAME_WIDTH;
}

void TaskConfigPanel::truncateTaskName()
{
	const QString text = m_taskNameEdit->text().trimmed();
	int width = 0;
	int truncatePos = text.length();
	for (int i = 0; i < text.length(); ++i) {
		const bool surrogatePair = text[i].isHighSurrogate() && i + 1 < text.length()
			&& text[i + 1].isLowSurrogate();
		const int charWidth = surrogatePair ? 4 : ((text[i].unicode() > 0x7F) ? 2 : 1);
		if (width + charWidth > MAX_TASK_NAME_WIDTH) {
			truncatePos = i;
			break;
		}
		width += charWidth;
		if (surrogatePair) ++i;
	}
	if (truncatePos < text.length()) {
		m_taskNameEdit->setText(text.left(truncatePos));
	}
}


void TaskConfigPanel::onDriveChanged()
{
	refreshDirTree();
}

void TaskConfigPanel::showDirTreeContextMenu(const QPoint& pos)
{
	QModelIndex index = m_dirTreeView->indexAt(pos);
	QString path;
	if (index.isValid()) {
#ifdef Q_OS_MAC
		QModelIndex srcIndex = m_volumesProxyModel->mapToSource(index);
		path = m_fileSystemModel->filePath(srcIndex);
#else
		path = m_fileSystemModel->filePath(index);
#endif
	}

	QMenu menu(this);
	menu.setStyleSheet(
		"QMenu { background-color: #252526; border: 1px solid #3c3c3c; padding: 4px 0px; }"
		"QMenu::item { padding: 6px 30px 6px 20px; color: #cccccc; }"
		"QMenu::item:selected { background-color: #6e4c9e; color: #ffffff; }"
		"QMenu::separator { height: 1px; background-color: #3c3c3c; margin: 4px 10px; }"
	);

	
	QAction* refreshAction = menu.addAction(tr("Refresh"));
	connect(refreshAction, &QAction::triggered, this, [this, path]() {
		refreshDirTree(path);
		});

	
	if (!path.isEmpty()) {
		QAction* newFolderAction = menu.addAction(tr("New Folder"));
		connect(newFolderAction, &QAction::triggered, this, [this, path, index]() {
			bool ok = false;
			QString folderName = QInputDialog::getText(this, tr("New Folder"),
				tr("Folder name:"), QLineEdit::Normal, tr("New Folder"), &ok);
			if (!ok || folderName.trimmed().isEmpty()) return;
			folderName = folderName.trimmed();

			QDir parentDir(path);
			
			QString finalName = folderName;
			int suffix = 2;
			while (parentDir.exists(finalName)) {
				finalName = QString("%1 (%2)").arg(folderName).arg(suffix++);
			}
			if (!parentDir.mkdir(finalName)) {
				QMessageBox::warning(this, tr("New Folder"),
					tr("Failed to create folder \"%1\" in %2.").arg(finalName, path));
			}
			else {
				
				m_dirTreeView->expand(index);
			}
			});
	}

	
	if (!path.isEmpty()) {
		QString driveRoot = getDriveRoot(path);
		if (!driveRoot.isEmpty() && isRemovableDrive(driveRoot)) {
			menu.addSeparator();
			QAction* ejectAction = menu.addAction(tr("Safely Remove Drive"));
			connect(ejectAction, &QAction::triggered, this, [this, driveRoot]() {
				safelyRemoveDrive(driveRoot);
				});
		}
	}

	menu.exec(m_dirTreeView->viewport()->mapToGlobal(pos));
}

void TaskConfigPanel::refreshDirTree(const QString& path)
{
	if (!m_fileSystemModel || !m_dirTreeView) {
		qWarning() << "refreshDirTree: Model or view is null";
		return;
	}

	if (m_isRefreshing) {
		qDebug() << "refreshDirTree: Already refreshing, marking pending...";
		m_pendingRefresh = true;
		return;
	}

	m_isRefreshing = true;
	Q_UNUSED(path);

	try {
#ifdef Q_OS_MAC
		if (m_volumesProxyModel) {
			m_volumesProxyModel->invalidate();
		}

		QModelIndex srcRoot = m_fileSystemModel->index("/Volumes");
		if (srcRoot.isValid() && m_volumesProxyModel) {
			m_dirTreeView->setRootIndex(m_volumesProxyModel->mapFromSource(srcRoot));
			for (int col = 1; col < m_fileSystemModel->columnCount(); ++col) {
				m_dirTreeView->hideColumn(col);
			}

			m_isRefreshing = false;
			validatePathInputs();
			if (m_pendingRefresh) {
				m_pendingRefresh = false;
				refreshDirTree();
			}
		}
		else {
			qWarning() << "QFileSystemModel state invalid on macOS, rebuilding...";
			throw std::runtime_error("Model state invalid");
		}
#else
		m_dirTreeView->setUpdatesEnabled(false);

		QModelIndex rootIndex = m_fileSystemModel->index("");
		if (m_fileSystemModel->canFetchMore(rootIndex)) {
			m_fileSystemModel->fetchMore(rootIndex);
		}

		for (int row = 0; row < m_fileSystemModel->rowCount(rootIndex); ++row) {
			QModelIndex childIndex = m_fileSystemModel->index(row, 0, rootIndex);
			QString drivePath = m_fileSystemModel->filePath(childIndex);
			if (isDriveManuallyRemoved(drivePath)) {
				m_dirTreeView->setRowHidden(row, rootIndex, true);
			} else {
				m_dirTreeView->setRowHidden(row, rootIndex, false);
				if (m_dirTreeView->isExpanded(childIndex)) {
					if (m_fileSystemModel->canFetchMore(childIndex)) {
						m_fileSystemModel->fetchMore(childIndex);
					}
				}
			}
		}

		m_dirTreeView->setUpdatesEnabled(true);

		validatePathInputs();
		m_isRefreshing = false;
		if (m_pendingRefresh) {
			m_pendingRefresh = false;
			refreshDirTree();
		}
#endif
	}
	catch (const std::exception& e) {
		qWarning() << "Exception in refreshDirTree, rebuilding model:" << e.what();

#ifndef Q_OS_MAC
		m_dirTreeView->setUpdatesEnabled(true);
#endif
		
		m_dirTreeView->setEnabled(false);

		QFileSystemModel* oldModel = m_fileSystemModel;

		m_fileSystemModel = new QFileSystemModel(this);
#ifdef Q_OS_MAC
		m_fileSystemModel->setRootPath("/Volumes");
		m_fileSystemModel->setFilter(QDir::AllDirs | QDir::NoDotAndDotDot);

		if (m_volumesProxyModel) {
			m_volumesProxyModel->deleteLater();
		}
		m_volumesProxyModel = new VolumesFilterProxyModel(&m_manuallyRemovedDrives, this);
		m_volumesProxyModel->setSourceModel(m_fileSystemModel);

		m_dirTreeView->setModel(m_volumesProxyModel);
		QModelIndex srcRoot = m_fileSystemModel->index("/Volumes");
		m_dirTreeView->setRootIndex(m_volumesProxyModel->mapFromSource(srcRoot));
#else
		m_fileSystemModel->setRootPath("");
		m_fileSystemModel->setFilter(QDir::AllDirs | QDir::Drives | QDir::NoDotAndDotDot);

		m_dirTreeView->setModel(m_fileSystemModel);
		m_dirTreeView->setRootIndex(m_fileSystemModel->index(""));
#endif

		for (int col = 1; col < m_fileSystemModel->columnCount(); ++col) {
			m_dirTreeView->hideColumn(col);
		}

		QTimer::singleShot(300, this, [this]() {
			if (!m_fileSystemModel || !m_dirTreeView) {
				m_isRefreshing = false;
				m_dirTreeView->setEnabled(true);
				return;
			}
			restoreDirTreeState();

#ifndef Q_OS_MAC
			if (!m_manuallyRemovedDrives.isEmpty()) {
				QModelIndex rootIndex = m_fileSystemModel->index("");
				for (int row = 0; row < m_fileSystemModel->rowCount(rootIndex); ++row) {
					QModelIndex childIndex = m_fileSystemModel->index(row, 0, rootIndex);
					QString drivePath = m_fileSystemModel->filePath(childIndex);
					if (isDriveManuallyRemoved(drivePath)) {
						m_dirTreeView->setRowHidden(row, rootIndex, true);
					}
				}
			}
#endif

			validatePathInputs();
			m_isRefreshing = false;
			
			m_dirTreeView->setEnabled(true);
			if (m_pendingRefresh) {
				m_pendingRefresh = false;
				refreshDirTree();
			}
		});

		if (oldModel) {
			oldModel->deleteLater();
		}

		qDebug() << "QFileSystemModel rebuilt successfully";
	}
}

QString TaskConfigPanel::getDriveRoot(const QString& path)
{
#ifdef Q_OS_WIN
	if (path.length() >= 2 && path[1] == ':') {
		
		
		return path.left(2).toUpper() + "\\";
	}
	return QString();
#else
	return DiskUtils::getDiskIdentifier(path);
#endif
}

bool TaskConfigPanel::isTaskOnDrive(const TaskConfig& config, const QString& drivePath)
{
	if (drivePath.isEmpty()) return false;
	if (isTaskPathOnDrive(config.sourcePath, drivePath)) return true;
	for (const QString& destPath : config.destinationPaths) {
		if (isTaskPathOnDrive(destPath, drivePath)) return true;
	}
	return false;
}

bool TaskConfigPanel::isRemovableDrive(const QString& drivePath)
{
#ifdef Q_OS_WIN
	WindowsDeviceInfo info = WindowsDeviceInfoUtil::getDeviceInfo(drivePath.left(2));
	return WindowsDeviceInfoUtil::isExternalDevice(info);
#else
	
	QStorageInfo si(drivePath);
	if (!si.isValid()) {
		return false;
	}
	QString rootPath = si.rootPath();

#ifdef Q_OS_MAC
	
	
	if (m_deviceMonitor) {
		DeviceInfo deviceInfo = m_deviceMonitor->getDeviceInfo(rootPath);
		if (deviceInfo.isRemovable || deviceInfo.isEjectable) {
			return true;
		}
		
		if (deviceInfo.name.isEmpty() && deviceInfo.bsdName.isEmpty()) {
			if (isNetworkDrive(rootPath)) return false;
			
			return rootPath.startsWith("/Volumes/") && rootPath != "/";
		}
		return false;
	}
#endif
	
	return rootPath.startsWith("/Volumes/") || rootPath.startsWith("/media/");
#endif
}

void TaskConfigPanel::safelyRemoveDrive(const QString& drivePath)
{
	if (isNetworkDrive(drivePath)) {
		QMessageBox::information(this, tr("Safely Remove"),
			tr("This is a network drive. Network drives do not need to be safely removed.\n"
			   "Simply disconnect from the network or unmount the share."));
		return;
	}

	if (hasActiveTasksOnDrive(drivePath)) {
		auto result = QMessageBox::question(this, tr("Safely Remove"),
			tr("There are active tasks using this drive. Do you want to stop them and remove the drive?"),
			QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
		if (result == QMessageBox::Yes) {
			
			
			
			
			stopTasksOnDrive(drivePath);
			
			
			
			
			
			
			
			
			QEventLoop waitLoop;
			QTimer pollTimer;
			pollTimer.setInterval(50);
			QTimer deadlineTimer;
			deadlineTimer.setSingleShot(true);
			deadlineTimer.setInterval(3000);
			connect(&pollTimer, &QTimer::timeout, this, [&waitLoop, this, &drivePath]() {
				if (!hasActiveTasksOnDrive(drivePath)) waitLoop.quit();
			});
			connect(&deadlineTimer, &QTimer::timeout, this, [&waitLoop]() {
				waitLoop.quit();
			});
			pollTimer.start();
			deadlineTimer.start();
			waitLoop.exec(QEventLoop::ExcludeUserInputEvents);
			pollTimer.stop();
			deadlineTimer.stop();
			
			if (hasActiveTasksOnDrive(drivePath)) {
				QMessageBox::warning(this, tr("Safely Remove"),
					tr("Some tasks on this drive are still running and could not be stopped.\n"
					   "Please wait for them to finish or stop them manually, then try again."));
				return;
			}
		} else {
			return;
		}
	}

	safelyRemoveDriveInternal(drivePath);
}

void TaskConfigPanel::safelyRemoveDriveInternal(const QString& drivePath)
{
	releaseDriveHandle(drivePath);

	
	
	waitForDriveHandlesReleased(drivePath, 1000);

	QString driveName = getDriveRoot(drivePath);
	if (driveName.isEmpty()) driveName = drivePath;

	markDriveAsRemoved(driveName);

#ifdef Q_OS_WIN
	
	
	
	if (!isRemovableDrive(driveName)) {
		setInfoMessage(removalResultMessage(RemovalResult::OtherProgramUsingIt, driveName), false);
		refreshDirTree();
		return;
	}

	QString deviceInstanceId = WindowsDeviceInfoUtil::getDeviceInstanceId(driveName.left(2));
	if (!deviceInstanceId.isEmpty()) {
		setInfoMessage(tr("Safely removing drive %1...").arg(driveName), false);
		QPointer<TaskConfigPanel> self = this;
		
		
		auto cancelled = m_ejectCancelled;
		QFuture<void> future = QtConcurrent::run([self, cancelled, deviceInstanceId, driveName]() {
			auto isCancelled = [&cancelled]() {
				return cancelled && cancelled->load(std::memory_order_acquire);
			};
			if (isCancelled()) return;

			DEVINST devInst = 0;
			
			
			WCHAR instanceIdBuf[MAX_DEVICE_ID_LEN];
			const WCHAR* srcPtr = reinterpret_cast<LPCWSTR>(deviceInstanceId.utf16());
			wcsncpy_s(instanceIdBuf, MAX_DEVICE_ID_LEN, srcPtr, _TRUNCATE);
			CONFIGRET cr = CM_Locate_DevNodeW(&devInst, instanceIdBuf, CM_LOCATE_DEVNODE_NORMAL);

			auto doEject = [](DEVINST devInst) -> std::pair<bool, PNP_VETO_TYPE> {
				PNP_VETO_TYPE vetoType = PNP_VetoTypeUnknown;
				WCHAR vetoName[MAX_PATH] = { 0 };
				CONFIGRET cr = CM_Request_Device_EjectW(devInst, &vetoType, vetoName, MAX_PATH, 0);
				return { cr == CR_SUCCESS, vetoType };
			};

			bool success = false;
			if (cr == CR_SUCCESS && !isCancelled()) {
				auto result = doEject(devInst);
				success = result.first;
				if (!success && !isCancelled()) {
					
					for (int i = 0; i < 10 && !isCancelled(); ++i) {
						QThread::msleep(50);
					}
					if (!isCancelled()) {
						auto retry = doEject(devInst);
						success = retry.first;
					}
				}
			}
			if (isCancelled() || !self) return;
			QMetaObject::invokeMethod(self, [self, cancelled, success, driveName]() {
				if (!self) return;
				if (cancelled && cancelled->load(std::memory_order_acquire)) return;
				
				bool stillAccessible = self->isDriveStillAccessible(driveName);
				RemovalResult result = determineRemovalResult(success, stillAccessible);
				self->setInfoMessage(removalResultMessage(result, driveName), false);
				self->refreshDirTree();
			}, Qt::QueuedConnection);
		});
		m_ejectFuture = future;   
		return;
	}
	
	setInfoMessage(removalResultMessage(RemovalResult::OtherProgramUsingIt, driveName), false);
#elif defined(Q_OS_MAC)
	QString mountPoint = getDriveRoot(drivePath);
	if (mountPoint.isEmpty()) mountPoint = drivePath;

	setInfoMessage(tr("Safely removing drive %1...").arg(driveName), false);

	
	QPointer<TaskConfigPanel> self = this;
	auto* unmountProcess = new QProcess(this);
	connect(unmountProcess, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
		this, [self, mountPoint, driveName, unmountProcess](int exitCode, QProcess::ExitStatus) {
			unmountProcess->deleteLater();
			if (!self) return;
			if (exitCode == 0) {
			self->setInfoMessage(removalResultMessage(RemovalResult::Success, driveName), false);
			self->refreshDirTree();
			return;
		}
			
			auto* ejectProcess = new QProcess(self);
			connect(ejectProcess, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
				self, [self, driveName, ejectProcess](int ejExit, QProcess::ExitStatus) {
					ejectProcess->deleteLater();
					if (!self) return;
					
					bool stillAccessible = self->isDriveStillAccessible(driveName);
					RemovalResult result = determineRemovalResult(ejExit == 0, stillAccessible);
					self->setInfoMessage(removalResultMessage(result, driveName), false);
					self->refreshDirTree();
				});
			connect(ejectProcess, &QProcess::errorOccurred,
				self, [self, driveName, ejectProcess](QProcess::ProcessError) {
					ejectProcess->deleteLater();
					if (!self) return;
					self->setInfoMessage(TaskConfigPanel::tr("Failed to eject drive %1. Please use Finder to eject.").arg(driveName), false);
					self->refreshDirTree();
				});
			ejectProcess->start("diskutil", QStringList() << "eject" << mountPoint);
		});
	connect(unmountProcess, &QProcess::errorOccurred,
		this, [self, driveName, unmountProcess](QProcess::ProcessError) {
			unmountProcess->deleteLater();
			if (!self) return;
			self->setInfoMessage(TaskConfigPanel::tr("Failed to unmount drive %1. Please use Finder to eject.").arg(driveName), false);
			self->refreshDirTree();
		});
	unmountProcess->start("diskutil", QStringList() << "unmount" << mountPoint);
	return;
#else
	setInfoMessage(removalResultMessage(RemovalResult::SystemRemoved, driveName), false);
#endif
	refreshDirTree();
}

void TaskConfigPanel::stopTasksOnDrive(const QString& driveRoot)
{
	if (!m_taskManager || driveRoot.isEmpty()) return;

	QList<std::shared_ptr<Task>> tasks = m_taskManager->getTasks();
	for (const auto& task : tasks) {
		Task::Status status = task->getStatus();
		if (!isActiveTaskStatus(status)) {
			continue;
		}

		if (isTaskOnDrive(task->getConfig(), driveRoot)) {
			m_taskManager->stopTask(task->getId());
			qDebug() << "Stopped task" << task->getId() << "on drive" << driveRoot;
		}
	}
}

TaskConfigPanel::RemovalResult TaskConfigPanel::determineRemovalResult(
	bool ejectSuccess, bool driveStillAccessible)
{
	if (ejectSuccess) return RemovalResult::Success;
	if (driveStillAccessible) return RemovalResult::OtherProgramUsingIt;
	return RemovalResult::SystemRemoved;
}

QString TaskConfigPanel::removalResultMessage(RemovalResult result, const QString& driveName)
{
	switch (result) {
		case RemovalResult::Success:
			return tr("Drive %1 safely removed.").arg(driveName);
		case RemovalResult::OtherProgramUsingIt:
#ifdef Q_OS_WIN
			return tr("Drive %1 has been released from this application.\n"
				"However, other programs are still using it.\n"
				"Please close them and use the system tray to safely remove the drive.").arg(driveName);
#else
			return tr("Drive %1 has been released from this application.\n"
				"However, other programs are still using it.\n"
				"Please close them and use Finder to eject the drive.").arg(driveName);
#endif
		case RemovalResult::SystemRemoved:
			return tr("Drive %1 has been removed from the system.").arg(driveName);
	}
	return QString();
}


#ifdef Q_OS_MAC
void TaskConfigPanel::onDeviceMountedMac(const QString& devicePath, const DeviceInfo& deviceInfo)
{
	qDebug() << "Device mounted:" << devicePath
	         << "| Name:" << deviceInfo.name
	         << "| Protocol:" << deviceInfo.protocol
	         << "| Type:" << deviceInfo.deviceType
	         << "| Removable:" << deviceInfo.isRemovable
	         << "| Ejectable:" << deviceInfo.isEjectable;

	
	QString message;
	if (deviceInfo.deviceType == "External") {
		if (deviceInfo.protocol.contains("USB", Qt::CaseInsensitive)) {
			message = tr("USB device mounted: %1").arg(deviceInfo.name.isEmpty() ? devicePath : deviceInfo.name);
		} else if (deviceInfo.protocol.contains("Thunderbolt", Qt::CaseInsensitive)) {
			message = tr("Thunderbolt device mounted: %1").arg(deviceInfo.name.isEmpty() ? devicePath : deviceInfo.name);
		} else {
			message = tr("External device mounted: %1").arg(deviceInfo.name.isEmpty() ? devicePath : deviceInfo.name);
		}
		setInfoMessage(message, false);
	}

	m_processedMacUnmounts.remove(devicePath);
	
	unmarkDriveAsRemoved(devicePath);
	if (m_volumesProxyModel) {
		m_volumesProxyModel->invalidate();
	}
	m_refreshDebounceTimer->start();
}

void TaskConfigPanel::onDeviceUnmountedMac(const QString& devicePath)
{
	
	if (m_processedMacUnmounts.contains(devicePath)) return;
	m_processedMacUnmounts.insert(devicePath);
	qDebug() << "Device unmounted:" << devicePath;

	if (!isDriveManuallyRemoved(devicePath)) {
		unmarkDriveAsRemoved(devicePath);
	}

	if (m_fileSystemModel) {
		QString savedRoot = m_fileSystemModel->rootPath();
		m_fileSystemModel->setRootPath("/");
		if (savedRoot.startsWith(devicePath) || !QDir(savedRoot).exists()) {
			savedRoot = "/Volumes";
		}
		m_fileSystemModel->setRootPath(savedRoot);
	}

	if (isDriveManuallyRemoved(devicePath)) {
		QTimer::singleShot(5000, this, [this, devicePath]() {
			if (!isDriveManuallyRemoved(devicePath)) return;
			QStorageInfo si(devicePath);
			if (!si.isValid() || !si.isReady()) {
				unmarkDriveAsRemoved(devicePath);
				qDebug() << "Drive physically removed, cleared removal mark:" << devicePath;
			} else {
				qDebug() << "Drive still present after safe removal, keeping hidden:" << devicePath;
			}
		});
	}

	m_refreshDebounceTimer->start();
}

void TaskConfigPanel::onVolumesDirectoryChanged(const QString& path)
{
	Q_UNUSED(path);
	qDebug() << "/Volumes directory changed (QFileSystemWatcher)";
	m_refreshDebounceTimer->start();
}
#endif

void TaskConfigPanel::setTaskManager(TaskManager* taskManager)
{
	m_taskManager = taskManager;
}

void TaskConfigPanel::releaseDriveHandle(const QString& drive)
{
	if (!m_fileSystemModel || drive.isEmpty()) {
		return;
	}

	QString currentRoot = m_fileSystemModel->rootPath();

#ifdef Q_OS_WIN
	QString driveRoot = drive;
	if (!driveRoot.endsWith('/') && !driveRoot.endsWith('\\')) {
		driveRoot += '/';
	}

	if (currentRoot.isEmpty() || currentRoot.startsWith(driveRoot, Qt::CaseInsensitive)) {
		QString sysRootPath = QDir::toNativeSeparators(QDir::rootPath());
		m_fileSystemModel->setRootPath(sysRootPath);
		
		
		QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
		qDebug() << "TaskConfigPanel: Released file system model handle for drive" << drive;
	}
#elif defined(Q_OS_MAC)
	QString driveRoot = drive;
	if (!driveRoot.endsWith('/')) {
		driveRoot += '/';
	}

	if (currentRoot.startsWith(driveRoot)) {
		m_fileSystemModel->setRootPath("/Volumes");
		
		QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
		qDebug() << "TaskConfigPanel: Released file system model handle for volume" << drive;
	}
#else
	Q_UNUSED(currentRoot)
#endif
}

bool TaskConfigPanel::waitForDriveHandlesReleased(const QString& drive, int timeoutMs)
{
	if (drive.isEmpty()) {
		return true;
	}

	
	if (timeoutMs <= 0) {
		return false;
	}

	
	auto isStillBusy = [this, &drive]() {
		if (!m_taskManager) return false;
		const QList<std::shared_ptr<Task>> tasks = m_taskManager->getTasks();
		for (const auto& task : tasks) {
			if (!isActiveTaskStatus(task->getStatus())) continue;
			if (isTaskOnDrive(task->getConfig(), drive)) return true;
		}
		return false;
	};

	
	
	QCoreApplication::sendPostedEvents();
	if (!isStillBusy()) return true;

	
	
	QEventLoop waitLoop;
	QTimer pollTimer;
	pollTimer.setInterval(20);
	QTimer deadlineTimer;
	deadlineTimer.setSingleShot(true);
	deadlineTimer.setInterval(timeoutMs);
	connect(&pollTimer, &QTimer::timeout, this, [&waitLoop, &isStillBusy]() {
		if (!isStillBusy()) waitLoop.quit();
	});
	connect(&deadlineTimer, &QTimer::timeout, this, [&waitLoop]() {
		waitLoop.quit();
	});
	pollTimer.start();
	deadlineTimer.start();
	waitLoop.exec(QEventLoop::ExcludeUserInputEvents);
	pollTimer.stop();
	deadlineTimer.stop();

	
	return !isStillBusy();
}

bool TaskConfigPanel::isDriveStillAccessible(const QString& drive)
{
	if (drive.isEmpty()) {
		return false;
	}
	QString driveRoot = getDriveRoot(drive);
	if (driveRoot.isEmpty()) {
		driveRoot = drive;
	}
	QStorageInfo storage(driveRoot);
	storage.refresh();
	return storage.isValid() && storage.isReady();
}

void TaskConfigPanel::releaseAllDriveHandles()
{
	if (!m_fileSystemModel) return;

#ifdef Q_OS_WIN
	m_fileSystemModel->setRootPath(QDir::toNativeSeparators(QDir::rootPath()));
#elif defined(Q_OS_MAC)
	m_fileSystemModel->setRootPath("/Volumes");
#endif
}

bool TaskConfigPanel::hasActiveTasksOnDrive(const QString& drivePath)
{
	if (!m_taskManager || drivePath.isEmpty()) {
		return false;
	}

	
	
	const QList<std::shared_ptr<Task>> tasks = m_taskManager->getTasks();
	for (const auto& task : tasks) {
		if (!isActiveTaskStatus(task->getStatus())) continue;
		if (isTaskOnDrive(task->getConfig(), drivePath)) return true;
	}

	return false;
}

bool TaskConfigPanel::isNetworkDrive(const QString& drivePath)
{
#ifdef Q_OS_WIN
	QString driveStr = drivePath;
	
	
	
	
	
	
	const bool isUnc = driveStr.startsWith(QLatin1String("\\\\")) ||
	                   driveStr.startsWith(QLatin1String("//"));
	if (!isUnc && !driveStr.endsWith('\\')) driveStr += '\\';
	UINT driveType = GetDriveTypeW(reinterpret_cast<LPCWSTR>(driveStr.utf16()));
	return driveType == DRIVE_REMOTE;
#elif defined(Q_OS_MAC)
	
	QStorageInfo si(drivePath);
	if (!si.isValid()) {
		return false;
	}
	QString fsType = QString::fromUtf8(si.fileSystemType());
	
	return fsType.contains("nfs", Qt::CaseInsensitive) ||
	       fsType.contains("smb", Qt::CaseInsensitive) ||
	       fsType.contains("cifs", Qt::CaseInsensitive) ||
	       fsType.contains("afp", Qt::CaseInsensitive);
#else
	Q_UNUSED(drivePath);
	return false;
#endif
}

void TaskConfigPanel::markDriveAsRemoved(const QString& driveRoot)
{
	QString normalizedRoot = getDriveRoot(driveRoot);
	if (normalizedRoot.isEmpty()) {
		normalizedRoot = driveRoot;
	}
#ifdef Q_OS_WIN
	if (normalizedRoot.length() >= 2 && normalizedRoot[1] == ':') {
		normalizedRoot = normalizedRoot.left(2).toUpper() + "\\";
	}
#endif
	if (!m_manuallyRemovedDrives.contains(normalizedRoot)) {
		m_manuallyRemovedDrives.insert(normalizedRoot);
		qDebug() << "TaskConfigPanel: Drive marked as manually removed:" << normalizedRoot;
	}
}

void TaskConfigPanel::unmarkDriveAsRemoved(const QString& driveRoot)
{
	QString normalizedRoot = getDriveRoot(driveRoot);
	if (normalizedRoot.isEmpty()) {
		normalizedRoot = driveRoot;
	}
#ifdef Q_OS_WIN
	if (normalizedRoot.length() >= 2 && normalizedRoot[1] == ':') {
		normalizedRoot = normalizedRoot.left(2).toUpper() + "\\";
	}
#endif
	if (m_manuallyRemovedDrives.remove(normalizedRoot)) {
		qDebug() << "TaskConfigPanel: Drive unmarked as manually removed:" << normalizedRoot;
	}
}

bool TaskConfigPanel::isDriveManuallyRemoved(const QString& driveRoot) const
{
	QString normalizedRoot = getDriveRoot(driveRoot);
	if (normalizedRoot.isEmpty()) {
		normalizedRoot = driveRoot;
	}
#ifdef Q_OS_WIN
	if (normalizedRoot.length() >= 2 && normalizedRoot[1] == ':') {
		normalizedRoot = normalizedRoot.left(2).toUpper() + "\\";
	}
#endif
	return m_manuallyRemovedDrives.contains(normalizedRoot);
}

void TaskConfigPanel::saveDirTreeState()
{
	if (!m_dirTreeView || !m_fileSystemModel) {
		return;
	}

	
	m_savedSelectedPath.clear();
	QModelIndex currentIdx = m_dirTreeView->currentIndex();
	if (currentIdx.isValid()) {
#ifdef Q_OS_MAC
		if (m_volumesProxyModel) {
			QModelIndex srcIdx = m_volumesProxyModel->mapToSource(currentIdx);
			m_savedSelectedPath = m_fileSystemModel->filePath(srcIdx);
		}
#else
		m_savedSelectedPath = m_fileSystemModel->filePath(currentIdx);
#endif
	}

	
	m_savedExpandedPaths.clear();
	std::function<void(const QModelIndex&)> saveExpanded = [&](const QModelIndex& parent) {
		int rowCount = m_dirTreeView->model()->rowCount(parent);
		for (int i = 0; i < rowCount; ++i) {
			QModelIndex idx = m_dirTreeView->model()->index(i, 0, parent);
			if (m_dirTreeView->isExpanded(idx)) {
#ifdef Q_OS_MAC
				if (m_volumesProxyModel) {
					QModelIndex srcIdx = m_volumesProxyModel->mapToSource(idx);
					QString path = m_fileSystemModel->filePath(srcIdx);
					if (!path.isEmpty()) {
						m_savedExpandedPaths.insert(path);
					}
				}
#else
				QString path = m_fileSystemModel->filePath(idx);
				if (!path.isEmpty()) {
					m_savedExpandedPaths.insert(path);
				}
#endif
				saveExpanded(idx);
			}
		}
	};
	saveExpanded(m_dirTreeView->rootIndex());

	qDebug() << "Saved dir tree state: selected=" << m_savedSelectedPath
	         << "expanded count=" << m_savedExpandedPaths.size();
}

void TaskConfigPanel::restoreDirTreeState()
{
	if (!m_dirTreeView || !m_fileSystemModel) {
		return;
	}

	QStringList validExpandedPaths;
	for (const QString& path : m_savedExpandedPaths) {
		QString driveRoot = getDriveRoot(path);
		if (!driveRoot.isEmpty() && !QDir(driveRoot).exists()) {
			continue;
		}
		QModelIndex idx = m_fileSystemModel->index(path);
		if (idx.isValid()) {
#ifdef Q_OS_MAC
			if (m_volumesProxyModel) {
				QModelIndex proxyIdx = m_volumesProxyModel->mapFromSource(idx);
				if (proxyIdx.isValid()) {
					m_dirTreeView->expand(proxyIdx);
				}
			}
#else
			m_dirTreeView->expand(idx);
#endif
			validExpandedPaths.append(path);
		}
	}
	m_savedExpandedPaths = QSet<QString>(validExpandedPaths.begin(), validExpandedPaths.end());

	if (!m_savedSelectedPath.isEmpty()) {
		QString driveRoot = getDriveRoot(m_savedSelectedPath);
		if (!driveRoot.isEmpty() && !QDir(driveRoot).exists()) {
			m_savedSelectedPath.clear();
		} else {
			QModelIndex idx = m_fileSystemModel->index(m_savedSelectedPath);
			if (idx.isValid()) {
#ifdef Q_OS_MAC
				if (m_volumesProxyModel) {
					QModelIndex proxyIdx = m_volumesProxyModel->mapFromSource(idx);
					if (proxyIdx.isValid()) {
						m_dirTreeView->setCurrentIndex(proxyIdx);
						m_dirTreeView->scrollTo(proxyIdx);
					}
				}
#else
				m_dirTreeView->setCurrentIndex(idx);
				m_dirTreeView->scrollTo(idx);
#endif
				qDebug() << "Restored selection to:" << m_savedSelectedPath;
			} else {
				qDebug() << "Could not restore selection, path no longer exists:" << m_savedSelectedPath;
				m_savedSelectedPath.clear();
			}
		}
	}
}

void TaskConfigPanel::validatePathInputs()
{
	
	QString sourcePath = m_sourcePathEdit->text().trimmed();
	if (!sourcePath.isEmpty()) {
		QFileInfo sourceInfo(sourcePath);
		if (!sourceInfo.exists()) {
			m_sourcePathEdit->setStyleSheet("QLineEdit { border: 2px solid #f14c4c; background-color: #333333; color: #aaaaaa; }");
			setInfoMessageWithColor(tr("Warning: Source path no longer exists"), "#f14c4c");
			qWarning() << "Source path no longer exists:" << sourcePath;
		} else {
			m_sourcePathEdit->setStyleSheet("QLineEdit { background-color: #333333; color: #aaaaaa; border: 1px solid #444444; }");
		}
	}

	auto validateDestPath = [this](DropLineEdit* edit) {
		QString path = edit->text().trimmed();
		if (!path.isEmpty()) {
			QString driveRoot = getDriveRoot(path);
			if (!driveRoot.isEmpty()) {
				QFileInfo driveInfo(driveRoot);
				if (!driveInfo.exists()) {
					edit->setStyleSheet("QLineEdit { border: 2px solid #f14c4c; background-color: #333333; color: #aaaaaa; }");
					qWarning() << "Destination drive no longer exists:" << driveRoot;
					return false;
				}
			}
			edit->setStyleSheet("QLineEdit { background-color: #333333; color: #aaaaaa; border: 1px solid #444444; }");
		}
		return true;
	};

	bool dest1Valid = validateDestPath(m_dest1PathEdit);
	bool dest2Valid = m_dest2PathEdit->isVisible() ? validateDestPath(m_dest2PathEdit) : true;
	bool dest3Valid = m_dest3PathEdit->isVisible() ? validateDestPath(m_dest3PathEdit) : true;

	if (!dest1Valid || !dest2Valid || !dest3Valid) {
		setInfoMessageWithColor(tr("Warning: One or more destination drives no longer exist"), "#f14c4c");
	}
}

bool TaskConfigPanel::eventFilter(QObject* watched, QEvent* event)
{
	if (event->type() == QEvent::MouseButtonPress) {
		QWidget* target = qobject_cast<QWidget*>(watched);
		if (target != m_taskNameEdit && target != m_sourcePathEdit &&
			target != m_dest1PathEdit && target != m_dest2PathEdit && target != m_dest3PathEdit) {
			clearAllFieldErrors();
		}
	}
	return QWidget::eventFilter(watched, event);
}

void TaskConfigPanel::setFieldError(QWidget* widget, bool error)
{
	DropLineEdit* dropEdit = qobject_cast<DropLineEdit*>(widget);
	if (error) {
		if (dropEdit) {
			dropEdit->setStyleSheet("QLineEdit { border: 1px solid #E8A838; background-color: #333333; color: #aaaaaa; }");
		} else {
			widget->setStyleSheet("QLineEdit { border: 1px solid #E8A838; }");
		}
	} else {
		if (dropEdit) {
			dropEdit->setStyleSheet("QLineEdit { background-color: #333333; color: #aaaaaa; border: 1px solid #444444; }");
		} else {
			widget->setStyleSheet("");
		}
	}
}

void TaskConfigPanel::clearAllFieldErrors()
{
	setFieldError(m_taskNameEdit, false);
	setFieldError(m_sourcePathEdit, false);
	setFieldError(m_dest1PathEdit, false);
	setFieldError(m_dest2PathEdit, false);
	setFieldError(m_dest3PathEdit, false);
}

bool TaskConfigPanel::validateCreateInputs()
{
	bool allValid = true;

	QString taskName = m_taskNameEdit->text().trimmed();
	if (taskName.isEmpty()) {
		setFieldError(m_taskNameEdit, true);
		allValid = false;
	} else {
		
		
		
		
		for (const QChar ch : taskName) {
			const ushort code = ch.unicode();
			if (code == 0 || (code < 0x20 && code != 0x09)) {
				setFieldError(m_taskNameEdit, true);
				allValid = false;
				break;
			}
		}
	}

	QString sourcePath = m_sourcePathEdit->text().trimmed();
	if (sourcePath.isEmpty()) {
		setFieldError(m_sourcePathEdit, true);
		allValid = false;
	} else {
		QDir dir(sourcePath);
		if (!dir.isAbsolute()) {
			setFieldError(m_sourcePathEdit, true);
			allValid = false;
		} else if (!QFileInfo::exists(sourcePath)) {
			setFieldError(m_sourcePathEdit, true);
			allValid = false;
		} else if (!QFileInfo(sourcePath).isDir()) {
			setFieldError(m_sourcePathEdit, true);
			allValid = false;
		}
	}

	auto validateDest = [this, &allValid](DropLineEdit* edit) {
		QString path = edit->text().trimmed();
		if (path.isEmpty()) {
			setFieldError(edit, true);
			allValid = false;
		} else {
			QString driveRoot = getDriveRoot(path);
			if (!driveRoot.isEmpty()) {
				QFileInfo driveInfo(driveRoot);
				if (!driveInfo.exists()) {
					setFieldError(edit, true);
					allValid = false;
					return;
				}
			}
			QDir dir(path);
			if (!dir.isAbsolute()) {
				setFieldError(edit, true);
				allValid = false;
			}
		}
	};

	validateDest(m_dest1PathEdit);
	if (m_dest2Label->isVisible()) {
		validateDest(m_dest2PathEdit);
	}
	if (m_dest3Label->isVisible()) {
		validateDest(m_dest3PathEdit);
	}

	
	
	
	auto checkPathConflict = [&](DropLineEdit* edit) {
		QString destPath = edit->text().trimmed();
		if (destPath.isEmpty()) return;
		if (FileCopier::pathOverlapsSource(sourcePath, ensureSourceDirAppended(destPath))) {
			setFieldError(edit, true);
			allValid = false;
		}
	};
	checkPathConflict(m_dest1PathEdit);
	if (m_dest2Label->isVisible()) {
		checkPathConflict(m_dest2PathEdit);
	}
	if (m_dest3Label->isVisible()) {
		checkPathConflict(m_dest3PathEdit);
	}

	
	
	
	QList<DropLineEdit*> destEdits;
	destEdits << m_dest1PathEdit;
	if (m_dest2Label->isVisible()) destEdits << m_dest2PathEdit;
	if (m_dest3Label->isVisible()) destEdits << m_dest3PathEdit;

	QStringList seenDests;
	bool hasDuplicateDest = false;
	bool hasNestedDest = false;
	for (DropLineEdit* edit : destEdits) {
		const QString raw = edit->text().trimmed();
		if (raw.isEmpty()) continue;
		const QString finalPath = ensureSourceDirAppended(raw);
		bool duplicate = false;
		bool nested = false;
		for (const QString& previous : seenDests) {
			if (FileCopier::pathsResolveToSameLocation(previous, finalPath)) {
				duplicate = true;
				break;
			}
			if (FileCopier::pathsAreNested(previous, finalPath)) {
				nested = true;
				break;
			}
		}
		if (duplicate || nested) {
			setFieldError(edit, true);
			allValid = false;
			hasDuplicateDest = hasDuplicateDest || duplicate;
			hasNestedDest = hasNestedDest || nested;
		} else {
			seenDests.append(finalPath);
		}
	}
	if (hasDuplicateDest) {
		setInfoMessage(tr("Destination paths must not be duplicated"), true);
	} else if (hasNestedDest) {
		
		setInfoMessage(tr("Destination paths must not be nested"), true);
	}

	return allValid;
}

