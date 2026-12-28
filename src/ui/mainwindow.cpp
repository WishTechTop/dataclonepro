/*
 * DataClonePro - Main Window Implementation
 * Copyright (C) 2026
 */

#include "mainwindow.h"
#include "darkwindow.h"
#include "animatedseparator.h"
#include "taskconfigpanel.h"
#include "tasklistpanel.h"
#include "logviewdialog.h"
#include "settingsdialog.h"
#include "diskspeedtestdialog.h"
#include "splashscreen.h"
#include "systeminfodialog.h"
#include "statisticsquerydialog.h"
#include "dbmanagementdialog.h"
#include "iconbutton.h"
#include <QGroupBox>
#include "core/taskmanager.h"
#include "core/notificationservice.h"
#include "core/diskspeedtester.h"
#include "core/databasemanager.h"
#include "core/taskrepository.h"
#include "core/statisticsservice.h"
#include "core/dctbexporter.h"
#include "core/shardmanager.h"
#include "core/schemaversionmanager.h"
#include "models/dbmodels.h"
#include "utils/transactionguard.h"

#include <QSqlQuery>
#include <QSqlError>
#include <QLocale>
#include <QPropertyAnimation>

#ifdef Q_OS_MAC
#include <CoreFoundation/CoreFoundation.h>
#endif

#include <memory>
#include <thread>
#include <cstdlib>
#include <cmath>

#ifdef Q_OS_WIN
#include "platform/windows/windowsdeviceinfo.h"
#endif
#ifdef Q_OS_MAC
#include "platform/macos/macosterminatehandler.h"
#include <unistd.h>
#endif
#include "utils/diskutils.h"

#include <QSvgRenderer>
#include <QPainter>
#include "xxhash.h"
#include "blake3.h"
#include <sqlite3.h>
#include <openssl/crypto.h>

#include <QMenuBar>
#include <QMenu>
#include <QAction>
#include <QSplitter>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QProgressBar>
#include <QMessageBox>
#include <QGridLayout>
#include <QFormLayout>
#include <QDir>
#include <QStorageInfo>
#include <QCloseEvent>
#include <QShowEvent>
#include <QStatusBar>
#include <QIcon>
#include <QApplication>
#include <QClipboard>
#include <QTextDocument>
#include <QGuiApplication>
#include <QScreen>
#include <QFrame>
#include <QTimer>
#include <QSplashScreen>
#include <QFileDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QFile>
#include <QFileInfo>
#include <QProgressDialog>
#include <QtConcurrent>
#include <QThreadPool>
#include <QPointer>
#include <QDebug>
#include <QRegularExpression>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QDialog>
#include <QSet>
#include <QCryptographicHash>
#include "core/hardwarefingerprint.h"
#ifdef Q_OS_MAC
#include "platform/macos/macosdevicemonitor.h"
#include <QDir>
#endif
#include "core/securestorage.h"


template<typename EnumType>
static EnumType clampEnum(int value, EnumType minVal, EnumType maxVal)
{
	int minInt = static_cast<int>(minVal);
	int maxInt = static_cast<int>(maxVal);
	if (value < minInt || value > maxInt) {
		qWarning() << "Enum value out of range:" << value
				   << ", clamped to min:" << minInt;
		return minVal;
	}
	return static_cast<EnumType>(value);
}

  
static QString elidePathMiddleWithBackslashDotDot(const QString& path, const QFontMetrics& fm, int maxWidth)
{
	QString native = QDir::toNativeSeparators(path);
	if (fm.horizontalAdvance(native) <= maxWidth) {
		return native;
	}

	const QChar sep = QDir::separator();
	const QString dotdot = QStringLiteral("..");

	
	
	
	QStringList parts = native.split(sep, Qt::KeepEmptyParts);

	
	int rootEnd = 0;
#ifdef Q_OS_WIN
	if (parts.size() >= 2 && parts[0].size() == 2 && parts[0].at(1) == ':') {
		
		rootEnd = 1;
	} else if (parts.size() >= 4 && parts[0].isEmpty() && parts[1].isEmpty()) {
		
		rootEnd = 4;
	}
#else
	if (!parts.isEmpty() && parts[0].isEmpty()) {
		
		rootEnd = qMin(2, parts.size());
	}
#endif

	
	if (parts.size() < rootEnd + 3) {
		return fm.elidedText(native, Qt::ElideMiddle, maxWidth);
	}

	int middleCount = parts.size() - rootEnd - 1;  
	if (middleCount < 2) {
		return fm.elidedText(native, Qt::ElideMiddle, maxWidth);
	}

	
	
	
	
	
	
	
	
	int bestKeepFirst = -1;
	int bestKeepLast = -1;
	int bestTotal = -1;
	for (int keepLast = 1; keepLast <= middleCount; ++keepLast) {
		for (int keepFirst = 0; keepFirst <= middleCount - keepLast; ++keepFirst) {
			QStringList kept;
			for (int i = 0; i < rootEnd; ++i) kept << parts[i];
			for (int i = 0; i < keepFirst; ++i) kept << parts[rootEnd + i];
			kept << dotdot;
			for (int i = 0; i < keepLast; ++i) kept << parts[parts.size() - keepLast + i];

			QString candidate = kept.join(sep);
			if (fm.horizontalAdvance(candidate) <= maxWidth) {
				int total = keepFirst + keepLast;
				if (total > bestTotal || (total == bestTotal && keepFirst > bestKeepFirst)) {
					bestTotal = total;
					bestKeepFirst = keepFirst;
					bestKeepLast = keepLast;
				}
			}
		}
	}

	if (bestKeepFirst >= 0 && bestKeepLast >= 0) {
		QStringList kept;
		for (int i = 0; i < rootEnd; ++i) kept << parts[i];
		for (int i = 0; i < bestKeepFirst; ++i) kept << parts[rootEnd + i];
		kept << dotdot;
		for (int i = 0; i < bestKeepLast; ++i) kept << parts[parts.size() - bestKeepLast + i];
		return kept.join(sep);
	}

	
	return fm.elidedText(native, Qt::ElideMiddle, maxWidth);
}

#ifdef Q_OS_WIN
#include <windows.h>
#include <dbt.h>
#endif

 
static const char* PROFESSIONAL_STYLESHEET = R"(
/* ========== 全局样式 ========== */
QMainWindow, QWidget {
    background-color: #1e1e1e;
    color: #cccccc;
    font-family: -apple-system, "Segoe UI", "Microsoft YaHei", sans-serif;
    font-size: 9pt;
}

/* ========== 菜单栏 ========== */
QMenuBar {
    background-color: #2d2d2d;
    color: #cccccc;
    padding: 2px 0px;
    border-bottom: 1px solid #3c3c3c;
}

QMenuBar::item {
    padding: 6px 12px;
    background: transparent;
}

QMenuBar::item:selected {
    background-color: #3c3c3c;
}

QMenuBar::item:pressed {
    background-color: #6e4c9e;
}

QMenu {
    background-color: #252526;
    border: 1px solid #3c3c3c;
    padding: 4px 0px 4px 8px;
}

QMenu::icon {
    padding-left: 4px;
}

QMenu::item {
    padding: 6px 30px 6px 12px;
    color: #cccccc;
}

QMenu::item:selected {
    background-color: #6e4c9e;
    color: #ffffff;
}

QMenu::separator {
    height: 1px;
    background-color: #3c3c3c;
    margin: 4px 10px;
}

/* ========== 状态栏 ========== */
QStatusBar {
    background-color: #2d2d2d;
    color: #cccccc;
    border-top: 1px solid #3c3c3c;
}

/* 状态栏大小调整手柄 */
QSizeGrip {
    background-color: transparent;
    width: 0px;
    height: 0px;
}

/* ========== 按钮 ========== */
QPushButton {
    background-color: #6e4c9e;
    color: #ffffff;
    border: none;
    border-radius: 2px;
    padding: 6px 16px;
    font-weight: 500;
    min-width: 70px;
}

QPushButton:hover {
    background-color: #8b6bb7;
}

QPushButton:pressed {
    background-color: #5a3d7f;
}

QPushButton:disabled {
    background-color: #3c3c3c;
    color: #808080;
}

QPushButton#createTaskBtn {
    background-color: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #7c4dff, stop:1 #9c6cff);
    color: #ffffff;
    font-weight: bold;
    font-size: 9pt;
    padding: 7px 14px;
    border: none;
    border-radius: 4px;
}

QPushButton#createTaskBtn:hover {
    background-color: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #9575ff, stop:1 #b08cff);
}

QPushButton#createTaskBtn:pressed {
    background-color: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #6a3de8, stop:1 #8a5df8);
}

QPushButton#createTaskBtn:disabled {
    background-color: #3c3c3c;
    color: #808080;
    opacity: 0.5;
}

/* 开始任务按钮 - 紫色渐变 */
QPushButton#startTaskBtn {
    background-color: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #7c4dff, stop:1 #9c6cff);
    color: #ffffff;
    font-weight: bold;
    font-size: 9pt;
    padding: 7px 14px 7px 10px;
    border: none;
    border-radius: 4px;
}

QPushButton#startTaskBtn:hover {
    background-color: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #9575ff, stop:1 #b08cff);
}

QPushButton#startTaskBtn:pressed {
    background-color: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #6a3de8, stop:1 #8a5df8);
}

QPushButton#startTaskBtn:disabled {
    background-color: #3c3c3c;
    color: #808080;
    opacity: 0.5;
}

/* 移除任务按钮 - 黄橙色渐变（更暗色调） */
QPushButton#removeTaskBtn {
    background-color: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #c07000, stop:1 #d68000);
    color: #ffffff;
    font-weight: bold;
    font-size: 9pt;
    padding: 7px 14px 7px 10px;
    border: none;
    border-radius: 4px;
}

QPushButton#removeTaskBtn:hover {
    background-color: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #d68000, stop:1 #e89500);
}

QPushButton#removeTaskBtn:pressed {
    background-color: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #a86000, stop:1 #c07000);
}

QPushButton#removeTaskBtn:disabled {
    background-color: #3c3c3c;
    color: #808080;
    opacity: 0.5;
}

/* ========== 输入框 ========== */
QLineEdit {
    background-color: #3c3c3c;
    border: 1px solid #3c3c3c;
    border-radius: 2px;
    padding: 5px 8px;
    color: #cccccc;
    selection-background-color: #6e4c9e;
}

QLineEdit:focus {
    border-color: #7c4dff;
    background-color: #3c3c3c;
}

QLineEdit:disabled {
    background-color: #2d2d2d;
    color: #808080;
}

/* ========== 下拉框 ========== */
QComboBox {
    background-color: #3c3c3c;
    border: 1px solid #3c3c3c;
    border-radius: 2px;
    padding: 5px 8px;
    color: #cccccc;
    min-width: 100px;
}

QComboBox:hover {
    border-color: #3c3c3c;
}

QComboBox:focus {
    border-color: #3c3c3c;
}

QComboBox::drop-down {
    border: none;
    width: 20px;
    background-color: #3c3c3c;
}

QComboBox::down-arrow {
    image: none;
    border-left: 4px solid transparent;
    border-right: 4px solid transparent;
    border-top: 5px solid #cccccc;
    margin-right: 6px;
}

QComboBox QAbstractItemView {
    background-color: #252526;
    border: 1px solid #3c3c3c;
    selection-background-color: #6e4c9e;
    selection-color: #ffffff;
    outline: none;
}

QComboBox QAbstractItemView::item {
    height: 24px;
    padding-left: 4px;
}

QComboBox QAbstractItemView::item:selected {
    background-color: #6e4c9e;
    color: #ffffff;
}

QComboBox QAbstractItemView::item:hover {
    background-color: #6e4c9e;
    color: #ffffff;
}

/* ========== 复选框 ========== */
QCheckBox {
    color: #cccccc;
    spacing: 6px;
}

QCheckBox::indicator {
    width: 16px;
    height: 16px;
    border: 1px solid #808080;
    border-radius: 2px;
    background-color: #3c3c3c;
}

QCheckBox::indicator:hover {
    border-color: #7c4dff;
    background-color: #3c3c3c;
}

QCheckBox::indicator:checked {
    background-color: #7c4dff;
    border-color: #7c4dff;
    image: url(data:image/svg+xml;base64,PHN2ZyB3aWR0aD0iMTYiIGhlaWdodD0iMTYiIHZpZXdCb3g9IjAgMCAxNiAxNiIgZmlsbD0ibm9uZSIgeG1sbnM9Imh0dHA6Ly93d3cudzMub3JnLzIwMDAvc3ZnIj4KPHBhdGggZD0iTTEzIDRMNiAxMUwzIDgiIHN0cm9rZT0id2hpdGUiIHN0cm9rZS13aWR0aD0iMiIgc3Ryb2tlLWxpbmVjYXA9InJvdW5kIiBzdHJva2UtbGluZWpvaW49InJvdW5kIi8+Cjwvc3ZnPgo=);
}

QCheckBox::indicator:disabled {
    background-color: #2d2d2d;
    border-color: #3c3c3c;
}

/* ========== SpinBox ========== */
QSpinBox {
    background-color: #3c3c3c;
    border: 1px solid #3c3c3c;
    border-radius: 2px;
    padding: 4px 8px;
    color: #cccccc;
}

QSpinBox:focus {
    border-color: #7c4dff;
    background-color: #3c3c3c;
}

QSpinBox::up-button, QSpinBox::down-button {
    background-color: #505050;
    border: none;
    width: 16px;
}

QSpinBox::up-button:hover, QSpinBox::down-button:hover {
    background-color: #6e4c9e;
}

/* ========== 分组框 ========== */
QGroupBox {
    font-weight: 600;
    color: #cccccc;
    border: 1px solid #3c3c3c;
    border-radius: 4px;
    margin-top: 12px;
    padding-top: 8px;
    background-color: #252526;
}

QGroupBox::title {
    subcontrol-origin: margin;
    subcontrol-position: top left;
    left: 12px;
    padding: 0 6px;
    background-color: #252526;
    color: #cccccc;
}

/* ========== 标签页 ========== */
QTabWidget {
    background-color: #1e1e1e;
}

QTabWidget::pane {
    border: 1px solid #3c3c3c;
    background-color: #1e1e1e;
    border-radius: 0;
    top: -1px;
}

QTabBar {
    background-color: #1e1e1e;
}

QTabBar::tab {
    background-color: #2d2d2d;
    color: #969696;
    border: none;
    padding: 8px 16px;
    margin-right: 1px;
    font-weight: normal;
}

QTabBar::tab:selected {
    background-color: #1e1e1e;
    color: #ffffff;
    border-top: 2px solid #7c4dff;
    font-weight: bold;
}

QTabBar::tab:hover:!selected {
    background-color: #383838;
    color: #cccccc;
}

/* ========== 表格/树形控件 ========== */
QTreeWidget, QTableWidget {
    background-color: #1e1e1e;
    border: 1px solid #3c3c3c;
    border-radius: 0;
    gridline-color: #2d2d2d;
    selection-background-color: #3a3a3a;
    selection-color: #ffffff;
    alternate-background-color: #252526;
    outline: none;
}

QTreeWidget::item, QTableWidget::item {
    padding: 4px 8px;
    border-bottom: 1px solid #2d2d2d;
}

QTreeWidget::item:selected, QTableWidget::item:selected {
    background-color: #3a3a3a;
    color: #ffffff;
}

QTreeWidget::item:hover, QTableWidget::item:hover {
    background-color: #2a2d2e;
}

QTreeWidget#taskListTree::item:hover {
    background: transparent;
}

QTreeWidget#taskListTree::item:selected {
    background: transparent;
}

QTreeWidget#archiveTree::item:selected {
    background-color: #3a3a3a;
    color: #ffffff;
}

QHeaderView::section {
    background-color: #252526;
    color: #cccccc;
    padding: 8px 6px;
    border: none;
    border-right: 1px solid #3c3c3c;
    border-bottom: 1px solid #3c3c3c;
    font-weight: 500;
    text-align: center;
}

/* 移除表格圆角 */
QTreeWidget {
    border-radius: 0;
}

QTableWidget {
    border-radius: 0;
}

/* ========== 进度条 ========== */
QProgressBar {
    background-color: #3c3c3c;
    border: none;
    border-radius: 2px;
    text-align: center;
    color: #cccccc;
    height: 18px;
}

QProgressBar::chunk {
    background-color: #7c4dff;
    border-radius: 2px;
}

/* ========== 滚动条 ========== */
QScrollBar:vertical {
    background-color: #1e1e1e;
    width: 12px;
    border: none;
}

QScrollBar::handle:vertical {
    background-color: #5a5a5a;
    border-radius: 0;
    min-height: 30px;
    margin: 0 2px;
}

QScrollBar::handle:vertical:hover {
    background-color: #7a7a7a;
}

QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
    height: 0px;
}

QScrollBar:horizontal {
    background-color: #1e1e1e;
    height: 12px;
    border: none;
}

QScrollBar::handle:horizontal {
    background-color: #5a5a5a;
    border-radius: 0;
    min-width: 30px;
    margin: 2px 0;
}

QScrollBar::handle:horizontal:hover {
    background-color: #7a7a7a;
}

QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {
    width: 0px;
}

/* 滚动条角落 */
QAbstractScrollArea::corner {
    background-color: #1e1e1e;
    border: none;
}

/* 表格角落按钮 */
QTableCornerButton::section {
    background-color: #252526;
    border: none;
    border-right: 1px solid #3c3c3c;
    border-bottom: 1px solid #3c3c3c;
}

/* 树形控件角落 */
QTreeWidget::corner {
    background-color: #1e1e1e;
    border: none;
}

/* ========== 分割器 ========== */
QSplitter::handle {
    background-color: #3c3c3c;
}

QSplitter::handle:hover {
    background-color: #7c4dff;
}

QSplitter::handle:vertical {
    height: 2px;
}

QSplitter::handle:horizontal {
    width: 2px;
}

/* ========== 工具提示 ========== */
QToolTip {
    background-color: #252526;
    color: #cccccc;
    border: 1px solid #3c3c3c;
    padding: 6px 10px;
}

/* ========== 标签 ========== */
QLabel {
    color: #cccccc;
    background-color: transparent;
}

/* ========== 对话框 ========== */
QDialog {
    background-color: #1e1e1e;
}

QMessageBox {
    background-color: #252526;
}

QMessageBox QLabel {
    color: #cccccc;
}

QMessageBox QPushButton {
    min-width: 80px;
}
)";

MainWindow::MainWindow(QWidget* parent)
	: QMainWindow(parent)
	, m_taskManager(new TaskManager(this))
	, m_configPanel(nullptr)
	, m_listPanel(nullptr)
	, m_separator(nullptr)
	, m_notificationService(nullptr)
	, m_statisticsQueryDialog(nullptr)
	, m_dbManagementDialog(nullptr)
	, m_settingsDialog(nullptr)
	, m_aboutDialog(nullptr)
	, m_logViewDialog(nullptr)
	, m_taskRepository(nullptr)
	, m_statisticsService(nullptr)
{
	
	setAutoFillBackground(true);
	QPalette pal = palette();
	pal.setColor(QPalette::Window, QColor("#1e1e1e"));
	setPalette(pal);

	
	qApp->setStyleSheet(PROFESSIONAL_STYLESHEET);

	
	QRect screenGeom = QGuiApplication::primaryScreen()->availableGeometry();
	setMinimumSize(screenGeom.width() * 0.6, screenGeom.height() * 0.6);

#ifdef Q_OS_WIN
	
	m_driveChangeDebounceTimer = new QTimer(this);
	m_driveChangeDebounceTimer->setSingleShot(true);
	m_driveChangeDebounceTimer->setInterval(500);  
	connect(m_driveChangeDebounceTimer, &QTimer::timeout, this, [this]() {
		if (m_configPanel) {
			
			if (m_listPanel) {
				m_listPanel->addLogEntry(tr("Refreshing drive list..."), TaskListPanel::LogType::Info);
			}
			m_configPanel->onDriveChanged();
			
			QTimer::singleShot(500, this, [this]() {
				if (m_listPanel) {
					m_listPanel->addLogEntry(tr("Drive list refreshed"), TaskListPanel::LogType::Info);
				}
			});
		}
	});
#endif
}

void MainWindow::initializeAll(std::function<void(const QString&)> progressCallback)
{
	
	initializeDatabase(progressCallback);

	
	if (!m_startupFatalError.isEmpty()) {
		SchemaVersionManager::instance().setUpgradeProgressCallback(nullptr);
		return;
	}

	
	if (progressCallback) progressCallback(tr("Initializing hardware fingerprint..."));
	HardwareFingerprint::instance().initialize();

	if (progressCallback) progressCallback(tr("Setting up user interface..."));
	setupUI();
	setupMenuBar();

	setupConnections();

	if (progressCallback) progressCallback(tr("Loading settings..."));
	loadSettings();

	
	m_logViewDialog = new LogViewDialog(this);
	m_listPanel->setLogViewDialog(m_logViewDialog);

	
	connect(m_logViewDialog, &LogViewDialog::latestLogChanged,
		this, [this](const QString& message, LogViewDialog::LogType type) {
		
		QString color;
		switch (type) {
		case LogViewDialog::LogType::Info:    color = "#969696"; break;
		case LogViewDialog::LogType::Warning: color = "#e8a855"; break;
		case LogViewDialog::LogType::Error:   color = "#f14c4c"; break;
		case LogViewDialog::LogType::Fatal:   color = "#ff0000"; break;
		default:                              color = "#969696"; break;
		}
		m_configPanel->setInfoMessageWithColor(message, color);
	});

	
	loadHistoryTasks(progressCallback);

	
	{
		auto& sm = ShardManager::instance();
		int shardCount = sm.getAllShardInfo().size();
		qint64 totalSize = sm.getTotalSize();
		
		const char* units[] = { "B", "KB", "MB", "GB", "TB", "PB" };
		int unitIndex = 0;
		double size = totalSize;
		while (size >= 1024.0 && unitIndex < 5) {
			size /= 1024.0;
			unitIndex++;
		}
		QString sizeStr = QString("%1 %2").arg(size, 0, 'f', 1).arg(units[unitIndex]);
		if (m_listPanel) m_listPanel->addLogEntry(
			tr("Application started, loaded %1 database shard(s) (%2)")
			.arg(shardCount).arg(sizeStr),
			TaskListPanel::LogType::Info);
	}

	
	SchemaVersionManager::instance().setUpgradeProgressCallback(nullptr);

	
	setWindowTitle(tr("DataClonePro"));
}

void MainWindow::showStartupFatalError(CustomSplashScreen& splash, const QString& message,
									  int holdMilliseconds)
{
	splash.showMessage(message, Qt::AlignBottom | Qt::AlignHCenter, QColor("#f14c4c"));

	
	QElapsedTimer fatalTimer;
	fatalTimer.start();
	while (fatalTimer.elapsed() < holdMilliseconds) {
		QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
		QThread::msleep(50);
	}
	splash.close();
}

MainWindow::~MainWindow()
{
	
	
	
	
	
	
	
	if (!m_shutdownStarted) {
		if (m_listPanel) {
			m_listPanel->prepareShutdown();
		}
		if (m_taskManager) {
			m_taskManager->prepareShutdown();
		}
	}
#ifdef Q_OS_MAC
	if (m_macDeviceMonitor) m_macDeviceMonitor->stopMonitoring();
	if (m_volumePollTimer) m_volumePollTimer->stop();
	MacOSTerminateHandler::removeTerminateCallback();
#endif
}

void MainWindow::showEvent(QShowEvent* event)
{
	QMainWindow::showEvent(event);
	QTimer::singleShot(0, this, [this]() {
		if (m_listPanel) {
			m_listPanel->refreshColumnWidths();
		}
		if (m_configPanel) {
			QLineEdit* nameEdit = m_configPanel->findChild<QLineEdit*>();
			if (nameEdit) nameEdit->clearFocus();
		}
		});
}

bool MainWindow::nativeEvent(const QByteArray& eventType, void* message, qintptr* result)
{
#ifdef Q_OS_WIN
	if (eventType == "windows_generic_MSG") {
		MSG* msg = static_cast<MSG*>(message);

		
		
		
		if (msg->message == WM_ENDSESSION) {
			if (result) *result = 0;
			if (msg->wParam) {
				qInfo() << "[MainWindow] WM_ENDSESSION confirmed, initiating shutdown cleanup";
				m_sessionEnding.store(true);
				QMetaObject::invokeMethod(this, [this]() {
					close();   
				}, Qt::QueuedConnection);
			}
			return true;
		}

		if (msg->message == WM_DEVICECHANGE) {
			if (msg->wParam == DBT_DEVICEARRIVAL || msg->wParam == DBT_DEVICEREMOVECOMPLETE) {
				
				
				if (msg->lParam) {
					DEV_BROADCAST_HDR* pHdr = reinterpret_cast<DEV_BROADCAST_HDR*>(msg->lParam);
					
					
					if (pHdr->dbch_size >= sizeof(DEV_BROADCAST_VOLUME) &&
						pHdr->dbch_devicetype == DBT_DEVTYP_VOLUME) {
						DEV_BROADCAST_VOLUME* pVolume = reinterpret_cast<DEV_BROADCAST_VOLUME*>(pHdr);

						
						if (msg->wParam == DBT_DEVICEARRIVAL) {
							DWORD unitmask = pVolume->dbcv_unitmask;
							for (int i = 0; i < 26; i++) {
								if (unitmask & (1 << i)) {
									QChar driveLetter = QChar('A' + i);
									QString drive = QString("%1:").arg(driveLetter);

									if (m_configPanel) {
										
										
										m_configPanel->unmarkDriveAsRemoved(drive);
										tryLoadDeviceInfo(drive, 0);
									} else {
										tryLoadDeviceInfo(drive, 0);
									}
								}
							}
						} else {
							DWORD unitmask = pVolume->dbcv_unitmask;
							for (int i = 0; i < 26; i++) {
								if (unitmask & (1 << i)) {
									QChar driveLetter = QChar('A' + i);
									QString drive = QString("%1:").arg(driveLetter);

									qDebug() << "Storage device removed:" << drive;

									if (m_configPanel) {
										m_configPanel->setInfoMessage(
											tr("Drive %1 has been removed").arg(drive), true);
										if (!m_configPanel->isDriveManuallyRemoved(drive)) {
											m_configPanel->unmarkDriveAsRemoved(drive);
										}
									}

									handleDriveRemoved(drive);

									if (m_configPanel && m_configPanel->isDriveManuallyRemoved(drive)) {
										checkAndCleanupRemovedDrive(drive);
									}
								}
							}
						}

						
						
						if (m_driveChangeDebounceTimer) {
							qDebug() << "Storage device change detected, scheduling refresh...";
							m_driveChangeDebounceTimer->start();
						}
					}
				}
			}
			else if (msg->wParam == DBT_DEVICEQUERYREMOVE) {
				if (msg->lParam) {
					DEV_BROADCAST_HDR* pHdr = reinterpret_cast<DEV_BROADCAST_HDR*>(msg->lParam);
					
					
					if (pHdr->dbch_size >= sizeof(DEV_BROADCAST_VOLUME) &&
						pHdr->dbch_devicetype == DBT_DEVTYP_VOLUME) {
						DEV_BROADCAST_VOLUME* pVolume = reinterpret_cast<DEV_BROADCAST_VOLUME*>(pHdr);
						DWORD unitmask = pVolume->dbcv_unitmask;

						bool queryRemoveAllowed = true;

						for (int i = 0; i < 26; i++) {
							if (unitmask & (1 << i)) {
								QChar driveLetter = QChar('A' + i);
								QString drive = QString("%1:").arg(driveLetter);

								
								
								
								QList<StoppedTaskInfo> stoppedThisRound;

								qDebug() << "Device query remove:" << drive;

								if (m_configPanel) {
									m_configPanel->releaseDriveHandle(drive);
								}

								if (m_taskManager) {
									QString driveRoot = drive;
									if (driveRoot.length() >= 2 && driveRoot[1] == ':') {
										driveRoot = driveRoot.left(2) + "\\";
									}
									QList<std::shared_ptr<Task>> tasks = m_taskManager->getTasks();
									for (const auto& task : tasks) {
										const Task::Status status = task->getStatus();
										const bool wasActive = Task::isActiveStatus(status);
										if (!wasActive && !task->hasRunningWorkers()) continue;
										if (!TaskConfigPanel::isTaskOnDrive(task->getConfig(), driveRoot)) continue;

										
										
										const bool stopped = m_taskManager->stopTaskAndWait(task->getId());
										if (wasActive && stopped) {
											stoppedThisRound.append({task->getId(), status, drive});
										}
										if (!stopped) {
											queryRemoveAllowed = false;
											qWarning() << "Deny device removal because task is still stopping:"
													   << task->getId();
										}
									}
								}

								QStringList restoppedIds;
								for (const StoppedTaskInfo& info : stoppedThisRound) restoppedIds << info.taskId;
								m_stoppedTasksForQueryRemove.erase(
									std::remove_if(m_stoppedTasksForQueryRemove.begin(), m_stoppedTasksForQueryRemove.end(),
										[&drive, &restoppedIds](const StoppedTaskInfo& info) {
											return info.drive == drive && restoppedIds.contains(info.taskId);
										}),
									m_stoppedTasksForQueryRemove.end());
								m_stoppedTasksForQueryRemove.append(stoppedThisRound);
							}
						}

						if (result) *result = queryRemoveAllowed ? TRUE : BROADCAST_QUERY_DENY;
						return true;
					}
				}
			}
			else if (msg->wParam == DBT_DEVICEQUERYREMOVEFAILED) {
				qDebug() << "Device query remove failed, restoring stopped tasks";
				if (m_taskManager && !m_stoppedTasksForQueryRemove.isEmpty()) {
					
					
					QStringList failedDrives;
					if (msg->lParam) {
						DEV_BROADCAST_HDR* pHdr = reinterpret_cast<DEV_BROADCAST_HDR*>(msg->lParam);
						if (pHdr->dbch_size >= sizeof(DEV_BROADCAST_VOLUME) &&
							pHdr->dbch_devicetype == DBT_DEVTYP_VOLUME) {
							DEV_BROADCAST_VOLUME* pVolume = reinterpret_cast<DEV_BROADCAST_VOLUME*>(pHdr);
							for (int i = 0; i < 26; i++) {
								if (pVolume->dbcv_unitmask & (1 << i)) {
									failedDrives << QString("%1:").arg(QChar('A' + i));
								}
							}
						}
					}
					QList<StoppedTaskInfo> tasksToRestore;
					QList<StoppedTaskInfo> tasksToKeep;
					for (const auto& info : m_stoppedTasksForQueryRemove) {
						if (failedDrives.isEmpty() || failedDrives.contains(info.drive)) {
							tasksToRestore.append(info);
						} else {
							tasksToKeep.append(info);
						}
					}
					m_stoppedTasksForQueryRemove = tasksToKeep;

					QList<std::shared_ptr<Task>> tasks = m_taskManager->getTasks();
					int restoredCount = 0;
					for (const auto& info : tasksToRestore) {
						for (const auto& task : tasks) {
							if (task->getId() == info.taskId) {
								
								
								
								
								
								task->setStatus(Task::Status::Pending);
								++restoredCount;
								break;
							}
						}
					}
					if (restoredCount > 0) {
						qWarning() << "Device eject vetoed:" << restoredCount
								   << "stopped task(s) reset to Pending, manual restart required";
					}
				}
			}
		}
	}
#else
	Q_UNUSED(eventType);
	Q_UNUSED(message);
#endif
	return QMainWindow::nativeEvent(eventType, message, result);
}

void MainWindow::tryLoadDeviceInfo(const QString& drive, int attempt)
{
#ifdef Q_OS_WIN
	const int maxAttempts = 3;
	const int delays[] = {500, 1000, 1500};

	if (attempt >= maxAttempts) {
		qWarning() << "Failed to load device info for" << drive << "after" << maxAttempts << "attempts";
		QStorageInfo currentDrive(drive.left(2) + "/");
		if (!currentDrive.isValid() || !currentDrive.isReady()) return;
		
		if (m_configPanel) {
			m_configPanel->setInfoMessage(tr("Drive connected: %1").arg(drive), false);
		}
		return;
	}

	int delay = (attempt < 3) ? delays[attempt] : 1500;

	QPointer<MainWindow> self = this;
	QTimer::singleShot(delay, this, [self, drive, attempt]() {
		if (!self) return;
		QFuture<void> future = QtConcurrent::run([self, drive, attempt]() {
			WindowsDeviceInfo info = WindowsDeviceInfoUtil::getDeviceInfo(drive);

			bool deviceReady = !info.volumeName.isEmpty() || !info.protocol.isEmpty() ||
				info.isRemovable || info.isHotplug;

			if (self.isNull() || self->m_shuttingDown.load()) return;
			QMetaObject::invokeMethod(self.data(), [self, drive, attempt, info, deviceReady]() {
				if (self.isNull()) return;
				if (self->m_shuttingDown.load()) return;
				if (!deviceReady && attempt < 2) {
					qDebug() << "Device not ready, retrying..." << drive << "attempt" << attempt + 1;
					self->tryLoadDeviceInfo(drive, attempt + 1);
					return;
				}

				
				
				QStorageInfo currentDrive(drive.left(2) + "/");
				if (!currentDrive.isValid() || !currentDrive.isReady()) {
					qDebug() << "Drive disappeared before connection notification:" << drive;
					return;
				}

				
				QString message;
				if (info.protocol.contains("USB", Qt::CaseInsensitive)) {
					message = tr("USB device connected: %1 (%2)")
						.arg(drive)
						.arg(info.volumeName.isEmpty() ? tr("Unnamed") : info.volumeName);
				} else if (info.protocol.contains("Thunderbolt", Qt::CaseInsensitive)) {
					message = tr("Thunderbolt device connected: %1 (%2)")
						.arg(drive)
						.arg(info.volumeName.isEmpty() ? tr("Unnamed") : info.volumeName);
				} else if (info.protocol.contains("FireWire", Qt::CaseInsensitive)) {
					message = tr("FireWire device connected: %1 (%2)")
						.arg(drive)
						.arg(info.volumeName.isEmpty() ? tr("Unnamed") : info.volumeName);
				} else if (WindowsDeviceInfoUtil::isExternalDevice(info)) {
					message = tr("External device connected: %1 (%2)")
						.arg(drive)
						.arg(info.volumeName.isEmpty() ? tr("Unnamed") : info.volumeName);
				} else {
					message = tr("Drive connected: %1 (%2)")
						.arg(drive)
						.arg(info.volumeName.isEmpty() ? tr("Unnamed") : info.volumeName);
				}

				qDebug() << message;
				if (self->m_configPanel) {
					self->m_configPanel->setInfoMessage(message, false);
				}
			}, Qt::QueuedConnection);
		});
	});
#else
	Q_UNUSED(drive);
	Q_UNUSED(attempt);
#endif
}

void MainWindow::handleDriveRemoved(const QString& drive)
{
	if (!m_taskManager) {
		return;
	}

	QString driveRoot = drive;
#ifdef Q_OS_WIN
	
	if (driveRoot.length() >= 2 && driveRoot[1] == ':') {
		driveRoot = driveRoot.left(2) + "\\";
	}
#endif

	bool hasAffectedTasks = false;

	
	QList<std::shared_ptr<Task>> tasks = m_taskManager->getTasks();

	for (const auto& task : tasks) {
		Task::Status status = task->getStatus();
		if (!Task::isActiveStatus(status)) continue;

		if (!TaskConfigPanel::isTaskOnDrive(task->getConfig(), driveRoot)) continue;

		hasAffectedTasks = true;
		QString taskName = task->getName();
		qDebug() << "Stopping task" << taskName << "because drive" << drive << "was removed";
		m_taskManager->stopTaskAsync(task->getId());

		
		if (m_listPanel) {
			m_listPanel->addLogEntry(
				tr("Task \"%1\" is stopping: drive %2 removed").arg(taskName).arg(drive),
				TaskListPanel::LogType::Warning);
		}
	}

	if (hasAffectedTasks && m_configPanel) {
		m_configPanel->setInfoMessage(
			tr("Drive %1 removed — affected tasks are stopping").arg(drive), true);
	}
}

void MainWindow::checkAndCleanupRemovedDrive(const QString& drive)
{
	QString drivePath = drive;
#ifdef Q_OS_WIN
	if (drivePath.length() >= 2 && drivePath[1] == ':') {
		drivePath = drivePath.left(2) + "\\";
	}
#endif

	QTimer::singleShot(5000, this, [this, drivePath]() {
		if (!m_configPanel) return;
		if (!m_configPanel->isDriveManuallyRemoved(drivePath)) return;

		bool driveExists = false;
#ifdef Q_OS_WIN
		QString driveCheck = drivePath.left(2) + "\\";
		UINT driveType = GetDriveTypeW(reinterpret_cast<LPCWSTR>(driveCheck.utf16()));
		driveExists = (driveType == DRIVE_REMOVABLE || driveType == DRIVE_FIXED ||
		               driveType == DRIVE_REMOTE || driveType == DRIVE_CDROM);
#else
		QStorageInfo si(drivePath);
		driveExists = si.isValid() && si.isReady();
#endif

		if (!driveExists) {
			m_configPanel->unmarkDriveAsRemoved(drivePath);
			qDebug() << "Drive physically removed, cleared removal mark:" << drivePath;
		} else {
			qDebug() << "Drive still present after safe removal, keeping hidden:" << drivePath;
		}
	});
}

#ifdef Q_OS_MAC
void MainWindow::pollMacVolumes()
{
	QDir volumesDir("/Volumes");
	QStringList currentVolumes = volumesDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);

	
	
	if (!m_volumeSnapshotInitialized) {
		m_lastVolumeSnapshot = currentVolumes;
		m_volumeSnapshotInitialized = true;
		return;
	}

	QSet<QString> currentSet(currentVolumes.begin(), currentVolumes.end());
	QSet<QString> lastSet(m_lastVolumeSnapshot.begin(), m_lastVolumeSnapshot.end());

	QSet<QString> mounted = currentSet - lastSet;
	QSet<QString> unmounted = lastSet - currentSet;

	for (const QString& vol : mounted) {
		QString path = "/Volumes/" + vol;
		qDebug() << "pollMacVolumes: Detected mounted volume:" << path;
		if (m_configPanel) {
			m_configPanel->onDeviceMountedMac(path, DeviceInfo());
		}
	}

	for (const QString& vol : unmounted) {
		QString path = "/Volumes/" + vol;
		qDebug() << "pollMacVolumes: Detected unmounted volume:" << path;
		if (m_configPanel) {
			m_configPanel->onDeviceUnmountedMac(path);
		}
		handleDriveRemoved(path);
	}

	m_lastVolumeSnapshot = currentVolumes;
}
#endif

void MainWindow::closeEvent(QCloseEvent* event)
{
	
	if (m_shutdownStarted) {
		event->accept();
		return;
	}

	
	if (m_closeEventWaiting) {
		event->ignore();
		return;
	}

	
	
	if (m_sessionEnding.load()) {
		proceedWithShutdown();
		event->accept();
		return;
	}

	
	

	
	
	
	
	bool hasBgDeleting = (m_listPanel && m_listPanel->isBackgroundDeleting());
	bool hasBgDbOp = hasBgDeleting || m_isImporting.load() || m_isExporting.load();

	
	bool hasBgCompacting = (m_dbManagementDialog && m_dbManagementDialog->isCompacting());

	if (hasBgDeleting) {
		
		event->ignore();
		m_closeEventWaiting = true;

		auto* confirmDlg = new QDialog(this);
		confirmDlg->setWindowTitle(tr("Confirm Exit"));
		confirmDlg->setWindowFlags(confirmDlg->windowFlags() & ~Qt::WindowCloseButtonHint & ~Qt::WindowContextHelpButtonHint);
		confirmDlg->setWindowModality(Qt::ApplicationModal);
		confirmDlg->setFixedSize(420, 150);

		auto* layout = new QVBoxLayout(confirmDlg);
		layout->setContentsMargins(20, 15, 20, 15);
		layout->setSpacing(10);

		auto* line1 = new QLabel(tr("Background tasks are being processed."), confirmDlg);
		auto* line2 = new QLabel(tr("Confirm: tasks will be rolled back and the application will exit. Cancel: wait for background tasks to complete."), confirmDlg);
		line1->setStyleSheet("font-size: 13px;");
		line2->setStyleSheet("font-size: 13px;");
		line1->setWordWrap(true);
		line2->setWordWrap(true);
		layout->addWidget(line1);
		layout->addWidget(line2);

		auto* btnLayout = new QHBoxLayout();
		btnLayout->setSpacing(0);
		btnLayout->setContentsMargins(0, 0, 0, 0);
		auto* confirmBtn = new QPushButton(tr("Confirm Exit"), confirmDlg);
		auto* waitBtn = new QPushButton(tr("Continue Waiting"), confirmDlg);
		confirmBtn->setMinimumWidth(120);
		waitBtn->setMinimumWidth(120);
		btnLayout->addWidget(confirmBtn);
		btnLayout->addStretch();
		btnLayout->addWidget(waitBtn);
		layout->addLayout(btnLayout);

		
		auto* buttonClicked = new bool(false);

		
		connect(confirmDlg, &QDialog::finished, this, [this, confirmDlg, buttonClicked]() {
			confirmDlg->deleteLater();
			if (!*buttonClicked) {
				
				m_closeEventWaiting = false;
			}
			delete buttonClicked;
		});

		
		connect(confirmBtn, &QPushButton::clicked, this, [this, confirmDlg, buttonClicked]() {
			*buttonClicked = true;
			confirmDlg->accept();

			
			m_listPanel->hideHardDeleteDialog();

			
			m_listPanel->setExitAfterRollback(true);

			
			m_listPanel->requestCancelBackgroundDelete();

			
			disconnect(m_listPanel, &TaskListPanel::rollbackCompletedForExit, this, nullptr);

			
			proceedWithShutdown(true);
		});

		
		connect(waitBtn, &QPushButton::clicked, this, [this, confirmDlg, buttonClicked]() {
			*buttonClicked = true;
			confirmDlg->reject();
			
			m_closeEventWaiting = false;
		});

		confirmDlg->show();
		return;
	}

	if (hasBgCompacting) {
		
		event->ignore();
		m_closeEventWaiting = true;

		auto* confirmDlg = new QDialog(this);
		confirmDlg->setWindowTitle(tr("Confirm Exit"));
		confirmDlg->setWindowFlags(confirmDlg->windowFlags() & ~Qt::WindowCloseButtonHint & ~Qt::WindowContextHelpButtonHint);
		confirmDlg->setWindowModality(Qt::ApplicationModal);
		confirmDlg->setFixedSize(420, 150);

		auto* layout = new QVBoxLayout(confirmDlg);
		layout->setContentsMargins(20, 15, 20, 15);
		layout->setSpacing(10);

		auto* line1 = new QLabel(tr("Database compaction is in progress."), confirmDlg);
		auto* line2 = new QLabel(tr("Confirm: compaction will be interrupted immediately and the application will exit. Cancel: wait for compaction to complete."), confirmDlg);
		line1->setStyleSheet("font-size: 13px;");
		line2->setStyleSheet("font-size: 13px;");
		line1->setWordWrap(true);
		line2->setWordWrap(true);
		layout->addWidget(line1);
		layout->addWidget(line2);

		auto* btnLayout = new QHBoxLayout();
		btnLayout->setSpacing(0);
		btnLayout->setContentsMargins(0, 0, 0, 0);
		auto* confirmBtn = new QPushButton(tr("Confirm Exit"), confirmDlg);
		auto* waitBtn = new QPushButton(tr("Continue Waiting"), confirmDlg);
		confirmBtn->setMinimumWidth(120);
		waitBtn->setMinimumWidth(120);
		btnLayout->addWidget(confirmBtn);
		btnLayout->addStretch();
		btnLayout->addWidget(waitBtn);
		layout->addLayout(btnLayout);

		
		waitBtn->setDefault(true);
		waitBtn->setFocus();

		
		auto* buttonClicked = new bool(false);

		
		connect(confirmDlg, &QDialog::finished, this, [this, confirmDlg, buttonClicked]() {
			confirmDlg->deleteLater();
			if (!*buttonClicked) {
				
				m_closeEventWaiting = false;
			}
			delete buttonClicked;
		});

		
		connect(confirmBtn, &QPushButton::clicked, this, [this, confirmDlg, buttonClicked]() {
			*buttonClicked = true;
			confirmDlg->accept();

			
			if (m_dbManagementDialog) {
				m_dbManagementDialog->interruptCompaction();
				m_dbManagementDialog->shutdown();
			}

			
			proceedWithShutdown(true);
		});

		
		connect(waitBtn, &QPushButton::clicked, this, [this, confirmDlg, buttonClicked]() {
			*buttonClicked = true;
			confirmDlg->reject();
			m_closeEventWaiting = false;
		});

		confirmDlg->show();
		return;
	}

	if (hasBgDbOp) {
		
		event->ignore();
		m_closeEventWaiting = true;

		
		
		auto* waitDlg = new QDialog(this);
		waitDlg->setWindowTitle(tr("Safety Notice"));
		waitDlg->setWindowFlags(waitDlg->windowFlags() & ~Qt::WindowCloseButtonHint & ~Qt::WindowContextHelpButtonHint);
		waitDlg->setWindowModality(Qt::ApplicationModal);
		waitDlg->setFixedSize(360, 100);

		auto* layout = new QVBoxLayout(waitDlg);
		layout->setContentsMargins(20, 15, 20, 15);
		QString tipText;
		if ((m_isImporting.load() ? 1 : 0) + (m_isExporting.load() ? 1 : 0) > 1) {
			tipText = tr("Background operations in progress, please wait...");
		} else if (m_isImporting.load()) {
			tipText = tr("Import operation in progress, please wait...");
		} else {
			tipText = tr("Export operation in progress, please wait...");
		}
		auto* label = new QLabel(tipText, waitDlg);
		label->setStyleSheet("font-size: 13px;");
		label->setWordWrap(true);
		layout->addWidget(label);

		auto* pollTimer = new QTimer(waitDlg);
		pollTimer->setInterval(300);
		connect(pollTimer, &QTimer::timeout, this, [this, waitDlg, pollTimer]() {
			if (!waitDlg->isVisible()) {
				pollTimer->stop();
				return;
			}
			bool stillRunning = m_isImporting.load() || m_isExporting.load();
			if (!stillRunning) {
				pollTimer->stop();
				waitDlg->accept();
			}
		});
		pollTimer->start();

		
		
		connect(waitDlg, &QDialog::rejected, this, [this]() {
			m_closeEventWaiting = false;
		});
		connect(waitDlg, &QDialog::finished, this, [this, waitDlg]() {
			if (!m_closeEventWaiting) {
				waitDlg->deleteLater();
				return;
			}
			waitDlg->deleteLater();
			QString message;
			if (m_taskManager && m_taskManager->getCurrentTask()) {
				message = tr("There are tasks in progress. Are you sure you want to exit?");
			}
			else if (m_listPanel && m_listPanel->hasWaitingTasks()) {
				message = tr("There are tasks waiting in the queue. Are you sure you want to exit?");
			}
			else {
				message = tr("Are you sure you want to exit?");
			}

			QMessageBox::StandardButton reply = QMessageBox::question(
				this,
				tr("Confirm Exit"),
				message,
				QMessageBox::Yes | QMessageBox::No
			);

			if (reply == QMessageBox::Yes) {
				proceedWithShutdown();
			}
			m_closeEventWaiting = false;
		});

		waitDlg->show();
		return;
	}

	QString message;
	if (m_taskManager && m_taskManager->getCurrentTask()) {
		message = tr("There are tasks in progress. Are you sure you want to exit?");
	}
	else if (m_listPanel && m_listPanel->hasWaitingTasks()) {
		message = tr("There are tasks waiting in the queue. Are you sure you want to exit?");
	}
	else {
		message = tr("Are you sure you want to exit?");
	}

	QMessageBox::StandardButton reply = QMessageBox::question(
		this,
		tr("Confirm Exit"),
		message,
		QMessageBox::Yes | QMessageBox::No
	);

	
	
	if (reply != QMessageBox::Yes) {
		event->ignore();
		return;
	}

	proceedWithShutdown();
	event->accept();
}

void MainWindow::proceedWithShutdown(bool showProgressDialog)
{
	
	if (m_shutdownStarted) {
		return;
	}
	m_shutdownStarted = true;
	
	m_shuttingDown.store(true);

	
	

	qInfo() << "Shutdown: Starting...";

	
	
	if (!showProgressDialog) {
		hide();
	}

	QDialog* shutdownDlg = nullptr;
	QLabel* shutdownLabel = nullptr;
	QProgressBar* shutdownBar = nullptr;

	
	if (showProgressDialog) {
		
		
		shutdownDlg = new QDialog(nullptr);
		shutdownDlg->setWindowTitle(tr("Shutting Down"));
		shutdownDlg->setWindowFlags(Qt::Window | Qt::CustomizeWindowHint | Qt::WindowTitleHint);
		shutdownDlg->setFixedSize(420, 100);

		auto* shutdownLayout = new QVBoxLayout(shutdownDlg);
		shutdownLayout->setContentsMargins(20, 15, 20, 15);
		shutdownLayout->setSpacing(8);

		shutdownLabel = new QLabel(tr("Preparing to shut down..."), shutdownDlg);
		shutdownLabel->setStyleSheet("font-size: 13px;");
		shutdownLabel->setWordWrap(true);
		shutdownLayout->addWidget(shutdownLabel);

		shutdownBar = new QProgressBar(shutdownDlg);
		shutdownBar->setRange(0, 100);
		shutdownBar->setValue(0);
		shutdownBar->setFixedHeight(18);
		shutdownBar->setTextVisible(true);
		shutdownBar->setFormat("%p%");
		shutdownBar->setStyleSheet(R"(
			QProgressBar { border: 1px solid #3c3c3c; border-radius: 4px; background-color: #2d2d2d; }
			QProgressBar::chunk { background-color: #7c4dff; border-radius: 3px; }
		)");
		shutdownLayout->addWidget(shutdownBar);

		shutdownDlg->show();
		QCoreApplication::processEvents();
	}

	
	if (m_importCancelFlag) m_importCancelFlag->store(true);
	if (m_exportCancelFlag) m_exportCancelFlag->store(true);

	
	
	auto smoothTargetValue = std::make_shared<int>(0);
	auto* smoothTimer = new QTimer(this);
	smoothTimer->setInterval(40);
	connect(smoothTimer, &QTimer::timeout, this,
		[shutdownBar, smoothTargetValue, smoothTimer]() {
			if (!shutdownBar) return;
			int cur = shutdownBar->value();
			int target = *smoothTargetValue;
			if (cur < target) {
				shutdownBar->setValue(qMin(cur + 1, target));
			} else if (cur >= 100) {
				smoothTimer->stop();
				smoothTimer->deleteLater();
			}
		});
	if (showProgressDialog) smoothTimer->start();

	auto updateProgress = [shutdownLabel, shutdownBar, smoothTargetValue](const QString& text, int value) {
		if (shutdownLabel) shutdownLabel->setText(text);
		*smoothTargetValue = value;
		if (shutdownLabel) QCoreApplication::processEvents();
	};

	
	auto waitForProgress = [shutdownBar, smoothTargetValue]() {
		if (!shutdownBar) return;
		while (shutdownBar->value() < *smoothTargetValue) {
			QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
			QThread::msleep(10);
		}
	};

	
	
	if (showProgressDialog) {
		qInfo() << "Shutdown: Step 0 - Waiting for rollback to complete...";
		updateProgress(tr("Rolling back changes..."), 5);
		
		
		QElapsedTimer rollbackTimer;
		rollbackTimer.start();
		while (m_listPanel->isBackgroundDeleting() && rollbackTimer.elapsed() < 10000) {
			QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
			QThread::msleep(50);
			
			int elapsed = rollbackTimer.elapsed();
			int target = qMin(28, elapsed / 350);  
			*smoothTargetValue = qMax(*smoothTargetValue, target);
		}
		qInfo() << "Shutdown: Rollback wait done (" << rollbackTimer.elapsed() << "ms)";
		updateProgress(tr("Rolling back changes..."), 30);
		waitForProgress();
	}

	
	qInfo() << "Shutdown: Step 2 - Saving settings...";
	updateProgress(tr("Saving settings..."), 33);
	saveSettings();

	
	qInfo() << "Shutdown: Step 3 - Preparing list panel shutdown...";
	updateProgress(tr("Stopping background tasks..."), 37);
	m_listPanel->prepareShutdown();

	
	if (m_configPanel) {
		m_configPanel->releaseAllDriveHandles();
	}

	
	auto tasks = m_taskManager->getTasks();
	for (const auto& task : tasks) {
		task->cancelCopier();
	}

	
	qInfo() << "Shutdown: Step 5 - Closing dialogs...";
	updateProgress(tr("Closing dialogs..."), 42);
	if (m_statisticsQueryDialog) {
		m_statisticsQueryDialog->shutdown();
		m_statisticsQueryDialog->hide();
		delete m_statisticsQueryDialog;
		m_statisticsQueryDialog = nullptr;
	}
	if (m_dbManagementDialog) {
		
		
		m_dbManagementDialog->interruptCompaction();
		m_dbManagementDialog->shutdown();
		m_dbManagementDialog->close();
		m_dbManagementDialog->disconnect();
		delete m_dbManagementDialog;
		m_dbManagementDialog = nullptr;
	}
	
	
	
	if (m_settingsDialog) {
		m_settingsDialog->m_shuttingDown.store(true);
		m_settingsDialog->close();
		m_settingsDialog = nullptr;
	}
	if (m_logViewDialog) {
		m_logViewDialog->m_shuttingDown.store(true);
		m_logViewDialog->disconnect();
		m_logViewDialog->close();
		m_listPanel->setLogViewDialog(nullptr);
		m_logViewDialog = nullptr;
	}
	if (m_aboutDialog) {
		m_aboutDialog->close();
		m_aboutDialog = nullptr;
	}

	
	
	qInfo() << "Shutdown: Step 7 - Pre-shutdown ShardManager (stop timers)...";
	updateProgress(tr("Closing database connections..."), 48);
	ShardManager::instance().preShutdown();

	
	if (m_taskManager) {
        m_taskManager->prepareShutdown();
        m_taskManager->disconnect();
    }

	
	
	
	if (m_configPanel) m_configPanel->disconnect();
	if (m_listPanel) m_listPanel->disconnect();
	if (m_separator) m_separator->disconnect();
	if (m_notificationService) m_notificationService->disconnect();
	if (m_driveChangeDebounceTimer) {
        m_driveChangeDebounceTimer->stop();
        m_driveChangeDebounceTimer->disconnect();
    }

	
	
	qInfo() << "Shutdown: Waiting for thread pool (active threads:"
			<< QThreadPool::globalInstance()->activeThreadCount() << ")...";
	updateProgress(tr("Waiting for threads to finish..."), 53);
	{
		while (QThreadPool::globalInstance()->activeThreadCount() > 0) {
			QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
			QThread::msleep(50);
		}
	}
	qInfo() << "Shutdown: Thread pool wait done (active threads:"
			<< QThreadPool::globalInstance()->activeThreadCount() << ")";
	updateProgress(tr("Waiting for threads to finish..."), 60);
	waitForProgress();

	
	
	
	
	qInfo() << "Shutdown: Flushing all checkpoints...";
	updateProgress(tr("Flushing database..."), 65);
	ShardManager::instance().flushAllCheckpoints();
	updateProgress(tr("Flushing database..."), 75);
	waitForProgress();

	qInfo() << "Shutdown: Shutting down ShardManager...";
	updateProgress(tr("Shutting down database..."), 90);
	ShardManager::instance().shutdown();
	DatabaseManager::instance().shutdown();
	updateProgress(tr("Shutting down database..."), 98);
	waitForProgress();

	

#ifdef Q_OS_MAC
	if (m_macDeviceMonitor) {
		m_macDeviceMonitor->stopMonitoring();
		m_macDeviceMonitor->disconnect();
	}
	if (m_volumePollTimer) {
		m_volumePollTimer->stop();
		m_volumePollTimer->disconnect();
	}
	MacOSTerminateHandler::removeTerminateCallback();
#endif

	
	disconnect();

	
	updateProgress(tr("Exiting..."), 100);
	
	if (shutdownBar) {
		while (shutdownBar->value() < 100) {
			QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
			QThread::msleep(10);
		}
	}
	if (smoothTimer->isActive()) smoothTimer->stop();
	smoothTimer->deleteLater();
	if (shutdownDlg) {
		shutdownDlg->close();
		shutdownDlg->deleteLater();
	}
	hide();

	
	qInfo() << "Shutdown: Exiting event loop...";
	QCoreApplication::exit(0);
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event)
{
	return QMainWindow::eventFilter(watched, event);
}

void MainWindow::onSaveTasks()
{
	if (!m_taskRepository) {
		QMessageBox::warning(this, tr("Save Failed"),
			tr("Database is not available. Cannot save tasks."));
		return;
	}

	
	int totalCount = m_taskManager->getTaskCount();

	if (totalCount == 0) {
		QMessageBox::information(this, tr("Save Tasks"), tr("No tasks to save."));
		return;
	}

	
	int totalCompleted = 0;
	int alreadySaved = 0;
	int savedCount = m_taskManager->saveAllTasks(&totalCompleted, &alreadySaved);

	
	QString message;
	if (totalCompleted == 0) {
		message = tr("No completed tasks to save.\nTotal tasks: %1").arg(totalCount);
	}
	else if (savedCount > 0) {
		message = tr("Saved %1 new task(s) to database.\nCompleted tasks: %2, Already in database: %3")
			.arg(savedCount).arg(totalCompleted).arg(alreadySaved);
		if (m_listPanel) m_listPanel->addLogEntry(tr("Saved %1 task(s) to database").arg(savedCount), TaskListPanel::LogType::Info);
	}
	else if (alreadySaved > 0) {
		message = tr("All %1 completed task(s) are already saved in database.").arg(alreadySaved);
	}
	else {
		message = tr("No tasks saved.\nCompleted tasks: %1").arg(totalCompleted);
	}

	QMessageBox::information(this, tr("Save Tasks"), message);
}

void MainWindow::onExportTasks()
{
	if (!m_taskRepository) {
		QMessageBox::warning(this, tr("Export Failed"),
			tr("Database is not available. Cannot export tasks."));
		return;
	}

	
	if (!canOpenDatabaseOperation(tr("Export Tasks"))) {
		return;
	}

	
	QStringList selectedIds = m_listPanel->getSelectedTaskIds();
	bool isArchiveTab = m_listPanel->isArchiveTabSelected();
	bool exportAll = selectedIds.isEmpty();

	if (exportAll && !m_listPanel->hasVisibleTasks(isArchiveTab)) {
		QMessageBox::information(this, tr("Export Tasks"),
			isArchiveTab ? tr("No archived tasks to export.") : tr("No workspace tasks to export."));
		return;
	}

	int completedCount = m_taskRepository->countCompletedTasks(selectedIds, isArchiveTab);
	if (completedCount == 0) {
		QMessageBox::information(this, tr("Export Tasks"),
			tr("No completed tasks to export."));
		return;
	}

	QString promptMsg;
	if (exportAll) {
		promptMsg = isArchiveTab
			? tr("No tasks selected. All archived tasks will be exported.\n\n"
				 "Tip: You can multi-select specific tasks for export.\n\n"
				 "Continue?")
			: tr("No tasks selected. All workspace tasks will be exported.\n\n"
				 "Tip: You can multi-select specific tasks for export.\n\n"
				 "Continue?");
	} else {
		promptMsg = isArchiveTab
			? tr("Export %1 selected archived task(s)?\n\n"
				 "Tip: To export all archived tasks, deselect all first.")
			: tr("Export %1 selected workspace task(s)?\n\n"
				 "Tip: To export all workspace tasks, deselect all first.");
		promptMsg = promptMsg.arg(selectedIds.size());
	}
	QMessageBox::StandardButton reply = QMessageBox::question(
		this, tr("Export Tasks"), promptMsg,
		QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
	if (reply != QMessageBox::Yes) {
		return;
	}

	
	QString defaultFileName = QString("task_backup_%1.dctb")
		.arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss"));
	QString filePath = QFileDialog::getSaveFileName(
		this,
		tr("Export Tasks"),
		defaultFileName,
		tr("DataClonePro Backup (*.dctb);;All Files (*)")
	);

	if (filePath.isEmpty()) {
		return;
	}

	DctbExporter::ExportOptions options;

	
	auto* exportDlg = new QDialog(this);
	exportDlg->setWindowTitle(tr("Export Tasks"));
	exportDlg->setWindowModality(Qt::WindowModal);
	exportDlg->setFixedWidth(420);
	exportDlg->setMinimumHeight(120);

	auto* dlgLayout = new QVBoxLayout(exportDlg);
	dlgLayout->setContentsMargins(20, 15, 20, 15);
	dlgLayout->setSpacing(10);

	auto* textLayout = new QVBoxLayout();
	textLayout->setSpacing(2);

	auto* labelLine1 = new QLabel(tr("Preparing export..."), exportDlg);
	labelLine1->setStyleSheet("font-size: 13px;");
	labelLine1->setWordWrap(true);
	textLayout->addWidget(labelLine1);

	auto* labelLine1b = new QLabel(exportDlg);
	labelLine1b->setStyleSheet("font-size: 13px;");
	labelLine1b->setWordWrap(true);
	labelLine1b->setVisible(false);
	textLayout->addWidget(labelLine1b);

	auto* labelLine2 = new QLabel(exportDlg);
	labelLine2->setStyleSheet("color: #888888; font-size: 11px;");
	labelLine2->setWordWrap(true);
	labelLine2->setVisible(false);
	textLayout->addWidget(labelLine2);

	dlgLayout->addLayout(textLayout);

	auto* progressBar = new QProgressBar(exportDlg);
	progressBar->setMinimum(0);
	progressBar->setFixedHeight(18);
	progressBar->setStyleSheet(R"(
		QProgressBar { border: 1px solid #3c3c3c; border-radius: 4px; background-color: #2d2d2d; }
		QProgressBar::chunk { background-color: #7c4dff; border-radius: 3px; }
	)");
	progressBar->setRange(0, 0);
	progressBar->setTextVisible(true);
	progressBar->setFormat(tr("Preparing..."));
	dlgLayout->addWidget(progressBar);

	auto* btnLayout = new QHBoxLayout();
	btnLayout->addStretch();
	auto* actionBtn = new QPushButton(tr("Cancel"), exportDlg);
	actionBtn->setFixedWidth(100);
	btnLayout->addWidget(actionBtn);
	dlgLayout->addLayout(btnLayout);

	m_exportCancelFlag = std::make_shared<std::atomic<bool>>(false);
	auto cancelFlag = m_exportCancelFlag;
	auto exportDone = std::make_shared<std::atomic<bool>>(false);
	
	connect(actionBtn, &QPushButton::clicked, exportDlg,
		[this, exportDone, exportDlg, labelLine1, labelLine1b, labelLine2, progressBar, actionBtn]() {
			if (exportDone->load()) {
				
				if (exportDlg) { exportDlg->close(); exportDlg->deleteLater(); }
				return;
			}

			
			if (exportDlg) exportDlg->hide();

			QMessageBox::StandardButton reply = QMessageBox::question(
				this, tr("Cancel Export"),
				tr("Are you sure you want to cancel the current export?"),
				QMessageBox::Yes | QMessageBox::No, QMessageBox::No);

			if (reply == QMessageBox::Yes) {
				
				if (m_exportCancelFlag) m_exportCancelFlag->store(true);
				if (exportDlg) exportDlg->show();
				if (labelLine1) labelLine1->setText(tr("Cancelling export, please wait..."));
				if (labelLine1b) labelLine1b->setVisible(false);
				if (progressBar) progressBar->setVisible(false);
				if (labelLine2) labelLine2->setVisible(false);
				if (actionBtn) actionBtn->setEnabled(false);
			} else {
				
				if (exportDlg) exportDlg->show();
			}
		});

	
	
	
	
	connect(exportDlg, &QDialog::rejected, exportDlg, [actionBtn]() {
		if (actionBtn) actionBtn->click();
	});

	exportDlg->show();

	m_isExporting.store(true);
	if (m_listPanel) m_listPanel->setImportExportActive(true, !isArchiveTab);

	QString exportPath = filePath;
	TaskRepository* repo = m_taskRepository;

	QPointer<MainWindow> self = this;
	QPointer<QLabel> safeLabelLine1(labelLine1);
	QPointer<QLabel> safeLabelLine1b(labelLine1b);
	QPointer<QLabel> safeLabelLine2(labelLine2);
	QPointer<QProgressBar> safeProgressBar(progressBar);
	QPointer<QPushButton> safeActionBtn(actionBtn);
	QPointer<QDialog> safeExportDlg(exportDlg);

	
	{
		auto& sm = ShardManager::instance();
		if (!sm.areArchiveShardsLoaded()) {
			sm.loadArchiveShards();
		}
	}

	(void)QtConcurrent::run([self, selectedIds, exportAll, isArchiveTab, repo, exportPath, options,
		safeLabelLine1, safeLabelLine1b, safeLabelLine2, safeProgressBar, safeActionBtn, safeExportDlg, cancelFlag, exportDone]() {
		try {
		ShardManager::ThreadDbScope dbScope;

		if (!self || self->m_shuttingDown.load()) {
			QMetaObject::invokeMethod(self, [self, safeExportDlg, exportDone, isArchiveTab]() {
				if (!self) return;
				exportDone->store(true);
				self->m_isExporting.store(false); if (self->m_listPanel) self->m_listPanel->setImportExportActive(false, !isArchiveTab);
				self->m_exportCancelFlag.reset();
				if (safeExportDlg) safeExportDlg->reject();
			}, Qt::QueuedConnection);
			return;
		}

		
		
		if (cancelFlag->load()) {
			QMetaObject::invokeMethod(self, [self, safeExportDlg, exportDone, isArchiveTab]() {
				if (!self) return;
				exportDone->store(true);
				self->m_isExporting.store(false); if (self->m_listPanel) self->m_listPanel->setImportExportActive(false, !isArchiveTab);
				self->m_exportCancelFlag.reset();
				QList<QDialog*> children = self->findChildren<QDialog*>(QString(), Qt::FindDirectChildrenOnly);
				for (auto* dlg : children) {
					if (dlg->windowTitle() == MainWindow::tr("Export Tasks")) {
						dlg->close();
						dlg->deleteLater();
						break;
					}
				}
			}, Qt::QueuedConnection);
			return;
		}

		
		auto& sm = ShardManager::instance();
		if (!sm.areArchiveShardsLoaded()) {
			QMetaObject::invokeMethod(safeLabelLine1, [safeLabelLine1]() {
				if (!safeLabelLine1) return;
				safeLabelLine1->setText(QCoreApplication::translate("MainWindow", "Loading archive data..."));
			}, Qt::QueuedConnection);
			
			
			auto loadDone = std::make_shared<std::atomic<bool>>(false);
			QMetaObject::invokeMethod(&sm, [&sm, loadDone]() {
				sm.loadArchiveShards();
				loadDone->store(true, std::memory_order_release);
			}, Qt::QueuedConnection);
			QElapsedTimer loadTimer;
			loadTimer.start();
			while (!loadDone->load(std::memory_order_acquire) && loadTimer.elapsed() < 5000) {
				QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
				QThread::msleep(10);
			}
			if (!loadDone->load(std::memory_order_acquire)) {
				qWarning() << "Export: Timeout waiting for loadArchiveShards on main thread";
			}
		}

		if (cancelFlag->load()) {
			QMetaObject::invokeMethod(self, [self, safeExportDlg, exportDone, isArchiveTab]() {
				if (!self) return;
				exportDone->store(true);
				self->m_isExporting.store(false); if (self->m_listPanel) self->m_listPanel->setImportExportActive(false, !isArchiveTab);
				self->m_exportCancelFlag.reset();
				QList<QDialog*> children = self->findChildren<QDialog*>(QString(), Qt::FindDirectChildrenOnly);
				for (auto* dlg : children) {
					if (dlg->windowTitle() == MainWindow::tr("Export Tasks")) {
						dlg->close();
						dlg->deleteLater();
						break;
					}
				}
			}, Qt::QueuedConnection);
			return;
		}

		
		QMetaObject::invokeMethod(safeLabelLine1, [safeLabelLine1]() {
			if (!safeLabelLine1) return;
			safeLabelLine1->setText(QCoreApplication::translate("MainWindow", "Loading task data..."));
		}, Qt::QueuedConnection);

		QList<TaskRecord> tasks;
		bool tasksQueryOk = true;
		if (!exportAll) {
			tasks = repo->getTasksByIds(selectedIds, &tasksQueryOk);
		} else if (isArchiveTab) {
			tasks = repo->getArchivedTasks(&tasksQueryOk);
		} else {
			tasks = repo->getAllVisibleTasks(&tasksQueryOk);
		}

		if (!tasksQueryOk || tasks.isEmpty()) {
			QMetaObject::invokeMethod(self, [self, safeExportDlg, exportDone, isArchiveTab, tasksQueryOk]() {
				if (!self) return;
				exportDone->store(true);
				self->m_isExporting.store(false); if (self->m_listPanel) self->m_listPanel->setImportExportActive(false, !isArchiveTab);
				self->m_exportCancelFlag.reset();
				QList<QDialog*> children = self->findChildren<QDialog*>(QString(), Qt::FindDirectChildrenOnly);
				for (auto* dlg : children) {
					if (dlg->windowTitle() == MainWindow::tr("Export Tasks")) {
						dlg->close();
						dlg->deleteLater();
						break;
					}
				}
				if (!tasksQueryOk) {
					QMessageBox::warning(self, MainWindow::tr("Export Failed"),
						MainWindow::tr("Failed to read task data from the database. Export aborted."));
				} else {
					QMessageBox::information(self, MainWindow::tr("Export Tasks"), MainWindow::tr("No tasks to export."));
				}
			}, Qt::QueuedConnection);
			return;
		}

		if (cancelFlag->load()) {
			QMetaObject::invokeMethod(self, [self, safeExportDlg, exportDone, isArchiveTab]() {
				if (!self) return;
				exportDone->store(true);
				self->m_isExporting.store(false); if (self->m_listPanel) self->m_listPanel->setImportExportActive(false, !isArchiveTab);
				self->m_exportCancelFlag.reset();
				QList<QDialog*> children = self->findChildren<QDialog*>(QString(), Qt::FindDirectChildrenOnly);
				for (auto* dlg : children) {
					if (dlg->windowTitle() == MainWindow::tr("Export Tasks")) {
						dlg->close();
						dlg->deleteLater();
						break;
					}
				}
			}, Qt::QueuedConnection);
			return;
		}

		
		int totalTasks = static_cast<int>(tasks.size());
		int estimatedFileRecords = 0;
		for (const auto& task : tasks) {
			estimatedFileRecords += task.totalFiles;
		}
		int progressMax = estimatedFileRecords + totalTasks;

		QMetaObject::invokeMethod(safeProgressBar, [safeProgressBar, progressMax]() {
			if (!safeProgressBar) return;
			safeProgressBar->setRange(0, qMax(progressMax, 1));
			safeProgressBar->setValue(0);
			safeProgressBar->setFormat(QStringLiteral("%p%"));
		}, Qt::QueuedConnection);

		QString taskTypePrefix = isArchiveTab
			? QCoreApplication::translate("MainWindow", "Archive task %1/%2")
			: QCoreApplication::translate("MainWindow", "Workspace task %1/%2");

		QMetaObject::invokeMethod(safeLabelLine1, [safeLabelLine1, totalTasks, isArchiveTab]() {
			if (!safeLabelLine1) return;
			QString prefix = isArchiveTab
				? QCoreApplication::translate("MainWindow", "Archive task 0/%1")
				: QCoreApplication::translate("MainWindow", "Workspace task 0/%1");
			safeLabelLine1->setText(prefix.arg(totalTasks));
		}, Qt::QueuedConnection);

		
		std::atomic<int> cumulativeProgress{0};
		std::atomic<int> completedTasks{0};
		std::atomic<int> writePhase{0}; 

		DctbExporter::ExportProgressCallback progressCb =
			[&cumulativeProgress, &completedTasks, &writePhase, safeProgressBar, safeLabelLine1, safeActionBtn, totalTasks, taskTypePrefix](int taskIndex, int  , int processedRecords) {
				if (taskIndex == -2) {
					writePhase.store(1);
					QMetaObject::invokeMethod(safeLabelLine1, [safeLabelLine1]() {
						if (!safeLabelLine1) return;
						safeLabelLine1->setText(
							QCoreApplication::translate("DctbExporter", "Writing export file(s)..."));
					}, Qt::QueuedConnection);
					
					QMetaObject::invokeMethod(safeProgressBar, [safeProgressBar]() {
						if (!safeProgressBar) return;
						int cur = safeProgressBar->value();
						int max = safeProgressBar->maximum();
						int target = qMax(cur, (int)(max * 0.98));
						auto* anim = new QPropertyAnimation(safeProgressBar, "value");
						anim->setDuration(3000);
						anim->setStartValue(cur);
						anim->setEndValue(target);
						anim->setEasingCurve(QEasingCurve::OutCubic);
						anim->start(QAbstractAnimation::DeleteWhenStopped);
					}, Qt::QueuedConnection);
				} else if (taskIndex == -1) {
					writePhase.store(0);
					
					QMetaObject::invokeMethod(safeProgressBar, [safeProgressBar]() {
						if (!safeProgressBar) return;
						QPropertyAnimation* runningAnim = safeProgressBar->findChild<QPropertyAnimation*>();
						if (runningAnim) runningAnim->stop();
						safeProgressBar->setValue(safeProgressBar->maximum());
					}, Qt::QueuedConnection);
				} else {
					if (processedRecords > 0) {
						int newProgress = cumulativeProgress.fetch_add(processedRecords) + processedRecords;
						QMetaObject::invokeMethod(safeProgressBar, [safeProgressBar, newProgress]() {
							if (!safeProgressBar) return;
							QPropertyAnimation* runningAnim = safeProgressBar->findChild<QPropertyAnimation*>();
							if (runningAnim) runningAnim->stop();
							safeProgressBar->setValue(qMin(newProgress, safeProgressBar->maximum()));
						}, Qt::QueuedConnection);
					}
					if (processedRecords == 0) {
						int completed = completedTasks.fetch_add(1) + 1;
						if (completed > totalTasks) completed = totalTasks;
						
						if (completed >= totalTasks - 1) {
							QMetaObject::invokeMethod(safeActionBtn, [safeActionBtn]() {
								if (!safeActionBtn) return;
								safeActionBtn->setEnabled(false);
							}, Qt::QueuedConnection);
						}
						int newProgress = cumulativeProgress.fetch_add(1) + 1;
						int idx = taskIndex + 1;
						int total = totalTasks;
						QMetaObject::invokeMethod(safeLabelLine1, [safeLabelLine1, idx, total, taskTypePrefix]() {
							if (!safeLabelLine1) return;
							safeLabelLine1->setText(taskTypePrefix.arg(idx).arg(total));
						}, Qt::QueuedConnection);
						QMetaObject::invokeMethod(safeProgressBar, [safeProgressBar, newProgress]() {
							if (!safeProgressBar) return;
							safeProgressBar->setValue(qMin(newProgress, safeProgressBar->maximum()));
						}, Qt::QueuedConnection);
					}
				}
			};

		DctbExporter::ExportResult result = DctbExporter::exportTasksSmart(
			tasks, repo, exportPath, options, nullptr, progressCb, cancelFlag.get());

		
		QMetaObject::invokeMethod(safeProgressBar, [safeProgressBar, progressMax]() {
			if (!safeProgressBar) return;
			safeProgressBar->setValue(qMax(progressMax, 1));
		}, Qt::QueuedConnection);

		if (!self || self->m_shuttingDown.load()) {
			QMetaObject::invokeMethod(self, [self, isArchiveTab]() {
				if (!self) return;
				self->m_isExporting.store(false); if (self->m_listPanel) self->m_listPanel->setImportExportActive(false, !isArchiveTab);
				self->m_exportCancelFlag.reset();
			}, Qt::QueuedConnection);
			return;
		}
		QMetaObject::invokeMethod(self, [self, result, tasks, isArchiveTab,
			safeExportDlg, safeLabelLine1, safeLabelLine1b, safeLabelLine2, safeProgressBar, safeActionBtn, exportDone]() {
				if (!self) return;

				if (safeProgressBar) safeProgressBar->setVisible(false);
				if (safeLabelLine2) safeLabelLine2->setVisible(true);
				if (safeActionBtn) {
					safeActionBtn->setEnabled(true);
					safeActionBtn->setText(MainWindow::tr("OK"));
				}

				exportDone->store(true);
				self->m_isExporting.store(false); if (self->m_listPanel) self->m_listPanel->setImportExportActive(false, !isArchiveTab);

				
				bool userCancelled = result.cancelled;
				if (!userCancelled && self->m_exportCancelFlag) {
					userCancelled = self->m_exportCancelFlag->load();
				}
				self->m_exportCancelFlag.reset();

				if (userCancelled) {
					if (result.fileCount > 0) {
						
						int exportedTaskCount = 0;
						for (int c : result.taskCounts) { exportedTaskCount += c; }
						if (self->m_listPanel) self->m_listPanel->addLogEntry(
						MainWindow::tr("Export completed during cancellation confirmation. %1 task(s) exported to %2 file(s).")
							.arg(exportedTaskCount).arg(result.fileCount),
						TaskListPanel::LogType::Warning);
						if (safeLabelLine1) safeLabelLine1->setText(
							MainWindow::tr("Export completed during cancellation confirmation."));
						if (safeLabelLine2) safeLabelLine2->setText(
							MainWindow::tr("%1 task(s) already exported to %2 file(s).")
								.arg(exportedTaskCount).arg(result.fileCount));
					} else {
						if (self->m_listPanel) self->m_listPanel->addLogEntry(MainWindow::tr("Task export cancelled by user"), TaskListPanel::LogType::Warning);
						if (safeLabelLine1) safeLabelLine1->setText(MainWindow::tr("Export cancelled."));
						if (safeLabelLine2) safeLabelLine2->setText("");
					}
					return;
				}

				if (!result.errorMessage.isEmpty() || result.fileCount <= 0) {
					QString errorDetail;
					if (result.fileCount == -1) {
						errorDetail = MainWindow::tr("Insufficient disk space.");
					} else if (!result.errorMessage.isEmpty()) {
						errorDetail = result.errorMessage;
					} else {
						errorDetail = MainWindow::tr("Please check disk space and permissions.");
					}
					if (self->m_listPanel) self->m_listPanel->addLogEntry(MainWindow::tr("Export failed: unable to write file(s)"), TaskListPanel::LogType::Error);
					if (safeLabelLine1) safeLabelLine1->setText(MainWindow::tr("Export failed."));
					if (safeLabelLine2) safeLabelLine2->setText(errorDetail);
					return;
				}

				int exportedTaskCount = 0;
				for (int c : result.taskCounts) { exportedTaskCount += c; }

				QString logMsg = MainWindow::tr("Exported %1 completed task(s) to %2 file(s)").arg(exportedTaskCount).arg(result.fileCount);
				if (result.skippedCount > 0) {
					logMsg += MainWindow::tr(", %1 incomplete task(s) skipped").arg(result.skippedCount);
				}
				if (self->m_listPanel) self->m_listPanel->addLogEntry(logMsg, TaskListPanel::LogType::Info);
				if (safeLabelLine1) {
					safeLabelLine1->setText(MainWindow::tr("Exported %1 completed task(s) to %2 file(s).")
						.arg(exportedTaskCount).arg(result.fileCount));
				}
				if (safeLabelLine1b) {
					if (result.skippedCount > 0) {
						safeLabelLine1b->setText(MainWindow::tr("%1 incomplete task(s) skipped.").arg(result.skippedCount));
						safeLabelLine1b->setVisible(true);
					} else {
						safeLabelLine1b->setVisible(false);
					}
				}
				if (safeLabelLine2) safeLabelLine2->setText(QDir::toNativeSeparators(result.outputDir));
				if (safeExportDlg) safeExportDlg->adjustSize();
			}, Qt::QueuedConnection);
		} catch (...) {
			qCritical() << "Export: Unhandled worker exception";
			if (self) {
				QMetaObject::invokeMethod(self, [self, safeExportDlg, exportDone, isArchiveTab]() {
					if (!self) return;
					exportDone->store(true);
					if (self->m_listPanel) {
						self->m_listPanel->addLogEntry(MainWindow::tr("Export failed: unexpected worker error."),
							TaskListPanel::LogType::Error);
						self->m_listPanel->setImportExportActive(false, !isArchiveTab);
					}
					if (safeExportDlg) safeExportDlg->deleteLater();
					self->m_isExporting.store(false);
					self->m_exportCancelFlag.reset();
				}, Qt::QueuedConnection);
			}
		}
	});
}

void MainWindow::onImportTasks()
{
	if (!m_taskRepository) {
		QMessageBox::warning(this, tr("Import Failed"),
			tr("Database is not available. Cannot import tasks."));
		return;
	}

	
	if (!canOpenDatabaseOperation(tr("Import Tasks"))) {
		return;
	}

	QStringList filePaths = QFileDialog::getOpenFileNames(
		this,
		tr("Import Tasks"),
		QString(),
		tr("DataClonePro Backup (*.dctb);;All Files (*)")
	);

	if (filePaths.isEmpty()) {
		return;
	}

	m_isImporting.store(true);
	bool isArchiveTab = m_listPanel && m_listPanel->isArchiveTabSelected();
	if (m_listPanel) m_listPanel->setImportExportActive(true, !isArchiveTab);

	
	auto* importDlg = new QDialog(this);
	importDlg->setWindowTitle(tr("Import Tasks"));
	importDlg->setWindowModality(Qt::WindowModal);
	importDlg->setMinimumWidth(350);
	importDlg->setMinimumHeight(120);

	auto* dlgLayout = new QVBoxLayout(importDlg);
	dlgLayout->setContentsMargins(20, 15, 20, 15);
	dlgLayout->setSpacing(10);

	auto* importLabel = new QLabel(tr("Preparing import..."), importDlg);
	importLabel->setStyleSheet("font-size: 13px;");
	dlgLayout->addWidget(importLabel);

	auto* importProgressBar = new QProgressBar(importDlg);
	importProgressBar->setMinimum(0);
	importProgressBar->setMaximum(10000);
	importProgressBar->setValue(0);
	importProgressBar->setFixedHeight(18);
	importProgressBar->setTextVisible(true);
	importProgressBar->setFormat("%p%");
	importProgressBar->setStyleSheet(R"(
		QProgressBar { border: 1px solid #3c3c3c; border-radius: 4px; background-color: #2d2d2d; }
		QProgressBar::chunk { background-color: #7c4dff; border-radius: 3px; }
	)");
	dlgLayout->addWidget(importProgressBar);

	auto* importLabelLine2 = new QLabel(importDlg);
	importLabelLine2->setStyleSheet("color: #888888; font-size: 13px;");
	importLabelLine2->setWordWrap(true);
	importLabelLine2->setVisible(false);
	dlgLayout->addWidget(importLabelLine2);

	auto* importLabelLine3 = new QLabel(importDlg);
	importLabelLine3->setStyleSheet("color: #888888; font-size: 13px;");
	importLabelLine3->setWordWrap(true);
	importLabelLine3->setVisible(false);
	dlgLayout->addWidget(importLabelLine3);

	auto* importBtnLayout = new QHBoxLayout();
	importBtnLayout->addStretch();
	auto* importActionBtn = new QPushButton(tr("Cancel"), importDlg);
	importActionBtn->setFixedWidth(100);
	importBtnLayout->addWidget(importActionBtn);
	dlgLayout->addLayout(importBtnLayout);

	m_importCancelFlag = std::make_shared<std::atomic<bool>>(false);
	auto importCancelFlag = m_importCancelFlag;
	auto importDoneFlag = std::make_shared<std::atomic<bool>>(false);
	connect(importActionBtn, &QPushButton::clicked, importDlg,
		[importCancelFlag, importDoneFlag, importDlg, importLabel, importActionBtn]() {
		if (importDoneFlag->load()) {
			importDlg->close();
			importDlg->deleteLater();
		} else {
			importCancelFlag->store(true);
			importActionBtn->setEnabled(false);
			importLabel->setText(tr("Cancelling import, please wait..."));
		}
	});
	
	
	
	connect(importDlg, &QDialog::rejected, importDlg,
		[importCancelFlag, importDoneFlag, importActionBtn, importDlg]() {
		if (!importDoneFlag->load()) {
			importCancelFlag->store(true);
			importActionBtn->setEnabled(false);
		} else {
			importDlg->deleteLater();
		}
	});

	importDlg->show();

	
	
	
	TaskRepository* repository = m_taskRepository;
	QPointer<MainWindow> self = this;
	QPointer<QDialog> safeImportDlg(importDlg);
	QPointer<QLabel> safeImportLabel(importLabel);
	QPointer<QLabel> safeImportLabelLine2(importLabelLine2);
	QPointer<QLabel> safeImportLabelLine3(importLabelLine3);
	QPointer<QProgressBar> safeImportProgressBar(importProgressBar);
	QPointer<QPushButton> safeImportActionBtn(importActionBtn);

	(void)QtConcurrent::run([self, filePaths, repository, isArchiveTab,
		safeImportDlg, safeImportLabel, safeImportLabelLine2,
		safeImportLabelLine3, safeImportProgressBar, safeImportActionBtn, importCancelFlag, importDoneFlag]() mutable {
		try {
		ShardManager::ThreadDbScope dbScope;

		
		
		
		
		{
			auto& sm = ShardManager::instance();
			if (!sm.areArchiveShardsLoaded()) {
				
				
				auto loadDone = std::make_shared<std::atomic<bool>>(false);
				QMetaObject::invokeMethod(&sm, [&sm, loadDone]() {
					sm.loadArchiveShards();
					loadDone->store(true, std::memory_order_release);
				}, Qt::QueuedConnection);
				QElapsedTimer loadTimer;
				loadTimer.start();
				while (!loadDone->load(std::memory_order_acquire) && loadTimer.elapsed() < 5000) {
					QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
					QThread::msleep(10);
				}
				if (!loadDone->load(std::memory_order_acquire)) {
					qWarning() << "Import: Timeout waiting for loadArchiveShards on main thread";
				}
				QMetaObject::invokeMethod(safeImportProgressBar, [safeImportProgressBar]() {
					if (!safeImportProgressBar) return;
					safeImportProgressBar->setValue(100);
				}, Qt::QueuedConnection);
			}
		}
		bool existingIdsOk = false;
		QSet<QString> existingIds = repository->getAllTaskIds(&existingIdsOk);
		QMetaObject::invokeMethod(safeImportProgressBar, [safeImportProgressBar]() {
			if (!safeImportProgressBar) return;
			safeImportProgressBar->setValue(180);
		}, Qt::QueuedConnection);
		bool archiveStatusOk = false;
		QHash<QString, bool> existingArchiveStatus = repository->getAllTaskIdsWithArchiveStatus(&archiveStatusOk);
		QMetaObject::invokeMethod(safeImportProgressBar, [safeImportProgressBar]() {
			if (!safeImportProgressBar) return;
			safeImportProgressBar->setValue(250);
		}, Qt::QueuedConnection);
		if (!existingIdsOk || !archiveStatusOk) {
			qWarning() << "Import: Existing task ID snapshot is incomplete; refusing to import";
			if (self) {
				QMetaObject::invokeMethod(self, [self, safeImportDlg, isArchiveTab]() {
					if (!self) return;
					if (self->m_listPanel) {
						self->m_listPanel->addLogEntry(
							MainWindow::tr("Import failed: existing task IDs could not be read safely."),
							TaskListPanel::LogType::Error);
						self->m_listPanel->setImportExportActive(false, !isArchiveTab);
					}
					if (safeImportDlg) safeImportDlg->deleteLater();
					self->m_isImporting.store(false);
					self->m_importCancelFlag.reset();
				}, Qt::QueuedConnection);
			}
			return;
		}
		qDebug() << "Import: Phase 0 complete, existingIds count:" << existingIds.size()
		         << "archive status count:" << existingArchiveStatus.size()
		         << "thread:" << QThread::currentThreadId();

		
		struct ParsedFile {
			QJsonArray tasks;
			QString appVersion;
			int taskCount = 0;
			int fileRecordCount = 0;
		};
		QList<ParsedFile> parsedFiles;
		int scanProgressMax = filePaths.size();
		int totalTaskCount = 0;
		int scanFileRecordTotal = 0;
		int totalFileCount = filePaths.size();
		std::atomic<int> progressValue{0};

		
		int scanWeight = 5000;
		
		
		const int phase0Span = 250;
		const int scanSpan = scanWeight - phase0Span;

		
		QVector<int> fileScanStarts(filePaths.size());
		QVector<int> fileScanEnds(filePaths.size());
		{
			qint64 totalScanSize = 0;
			for (const QString& fp : filePaths) {
				totalScanSize += QFileInfo(fp).size();
			}
			if (totalScanSize > 0) {
				qint64 accumulated = 0;
				for (int i = 0; i < filePaths.size(); ++i) {
					fileScanStarts[i] = phase0Span + (int)(accumulated * scanSpan / totalScanSize);
					accumulated += QFileInfo(filePaths[i]).size();
					fileScanEnds[i] = phase0Span + (int)(accumulated * scanSpan / totalScanSize);
				}
				fileScanEnds[filePaths.size() - 1] = scanWeight;
			} else {
				for (int i = 0; i < filePaths.size(); ++i) {
					fileScanStarts[i] = phase0Span + (int)((qint64)i * scanSpan / filePaths.size());
					fileScanEnds[i] = phase0Span + (int)((qint64)(i + 1) * scanSpan / filePaths.size());
				}
				fileScanEnds[filePaths.size() - 1] = scanWeight;
			}
		}

		QMetaObject::invokeMethod(safeImportLabel, [safeImportLabel, totalFileCount]() {
			if (!safeImportLabel) return;
			safeImportLabel->setText(QCoreApplication::translate("MainWindow", "Scanning file %1 / %2...").arg(1).arg(totalFileCount));
		}, Qt::QueuedConnection);

		for (int fi = 0; fi < filePaths.size(); ++fi) {
			if (importCancelFlag->load()) break;

			
			{
				int current = fi + 1;
				QMetaObject::invokeMethod(safeImportLabel, [safeImportLabel, current, totalFileCount]() {
					if (!safeImportLabel) return;
					safeImportLabel->setText(QCoreApplication::translate("MainWindow", "Scanning file %1 / %2...").arg(current).arg(totalFileCount));
				}, Qt::QueuedConnection);
			}

			const QString& filePath = filePaths[fi];
			QString fileName = QFileInfo(filePath).fileName();

			QFile file(filePath);
			if (!file.open(QIODevice::ReadOnly)) {
				if (self->m_shuttingDown.load()) {
					QMetaObject::invokeMethod(self, [self, isArchiveTab]() {
						if (!self) return;
						self->m_isImporting.store(false); if (self->m_listPanel) self->m_listPanel->setImportExportActive(false, !isArchiveTab);
						self->m_importCancelFlag.reset();
					}, Qt::QueuedConnection);
					return;
				}
				QMetaObject::invokeMethod(self, [self, fileName]() {
					if (!self) return;
					if (self->m_listPanel) self->m_listPanel->addLogEntry(MainWindow::tr("Import failed: cannot open file %1").arg(fileName), TaskListPanel::LogType::Error);
				}, Qt::QueuedConnection);
				parsedFiles.append(ParsedFile{});
				int scanEnd = fileScanEnds[fi];
				QMetaObject::invokeMethod(safeImportProgressBar, [safeImportProgressBar, scanEnd]() {
					if (!safeImportProgressBar) return;
					safeImportProgressBar->setValue(scanEnd);
				}, Qt::QueuedConnection);
				continue;
			}

			static constexpr qint64 MAX_IMPORT_FILE_SIZE = 2LL * 1024 * 1024 * 1024;
			qint64 fileSize = file.size();
			if (fileSize > MAX_IMPORT_FILE_SIZE) {
				file.close();
				QMetaObject::invokeMethod(self, [self, fileName, fileSize]() {
					if (!self) return;
					if (self->m_listPanel) self->m_listPanel->addLogEntry(
					MainWindow::tr("Import skipped: file %1 is too large (%2 MB, max %3 MB)")
					.arg(fileName)
					.arg(fileSize / (1024 * 1024))
					.arg(MAX_IMPORT_FILE_SIZE / (1024 * 1024)),
					TaskListPanel::LogType::Error);
				}, Qt::QueuedConnection);
				parsedFiles.append(ParsedFile{});
				int scanEnd = fileScanEnds[fi];
				QMetaObject::invokeMethod(safeImportProgressBar, [safeImportProgressBar, scanEnd]() {
					if (!safeImportProgressBar) return;
					safeImportProgressBar->setValue(scanEnd);
				}, Qt::QueuedConnection);
				continue;
			}

			QByteArray buffer;
			const qint64 SCAN_CHUNK_SIZE = 256 * 1024; 
			qint64 bytesRead = 0;
			int lastScanPermille = fileScanStarts[fi];
			int fileScanEnd = fileScanEnds[fi];
			int lastReportedPermille = lastScanPermille;

			
			int readTarget = lastScanPermille + (int)(0.6 * (fileScanEnd - lastScanPermille));

			while (!file.atEnd()) {
				QByteArray chunk = file.read(SCAN_CHUNK_SIZE);
				if (chunk.isEmpty()) break;
				buffer.append(chunk);
				bytesRead += chunk.size();
				
				if (fileSize > 0) {
					double ratio = (double)bytesRead / fileSize;
					int readPermille = lastScanPermille + (int)(ratio * (readTarget - lastScanPermille));
					if (readPermille > lastReportedPermille) {
						lastReportedPermille = readPermille;
						QMetaObject::invokeMethod(safeImportProgressBar, [safeImportProgressBar, readPermille]() {
							if (!safeImportProgressBar) return;
							safeImportProgressBar->setValue(readPermille);
						}, Qt::QueuedConnection);
					}
				}
			}
			file.close();

			
			
			int nudgeStart = qMax(lastReportedPermille, readTarget);
			int nudgeTarget = fileScanEnd - 1;
			QMetaObject::invokeMethod(safeImportProgressBar, [safeImportProgressBar, nudgeStart, nudgeTarget]() {
				if (!safeImportProgressBar) return;
				auto* timer = new QTimer(safeImportProgressBar);
				timer->setObjectName("parseNudgeTimer");
				int nudgeRange = qMax(1, nudgeTarget - nudgeStart);
				int increment = qMax(1, nudgeRange / 200); 
				timer->setInterval(100);
				auto currentVal = std::make_shared<int>(nudgeStart);
				QObject::connect(timer, &QTimer::timeout, [safeImportProgressBar, currentVal, nudgeTarget, increment, timer]() {
					if (!safeImportProgressBar) return;
					if (*currentVal >= nudgeTarget) {
						timer->stop();
						timer->deleteLater();
						return;
					}
					*currentVal += increment;
					if (*currentVal > nudgeTarget) *currentVal = nudgeTarget;
					safeImportProgressBar->setValue(*currentVal);
				});
				timer->start();
			}, Qt::QueuedConnection);

			QJsonParseError parseError;
			QJsonDocument doc = QJsonDocument::fromJson(buffer, &parseError);
			buffer.clear();

			
			auto stopNudgeTimer = [safeImportProgressBar, fileScanEnd]() {
				QMetaObject::invokeMethod(safeImportProgressBar, [safeImportProgressBar, fileScanEnd]() {
					if (!safeImportProgressBar) return;
					auto* timer = safeImportProgressBar->findChild<QTimer*>("parseNudgeTimer");
					if (timer) {
						timer->stop();
						timer->deleteLater();
					}
					safeImportProgressBar->setValue(fileScanEnd);
				}, Qt::QueuedConnection);
			};

			if (parseError.error != QJsonParseError::NoError || !doc.isObject() ||
				!DctbExporter::validateDctbFormat(doc.object())) {
				stopNudgeTimer();
				if (self->m_shuttingDown.load()) {
					QMetaObject::invokeMethod(self, [self, isArchiveTab]() {
						if (!self) return;
						self->m_isImporting.store(false); if (self->m_listPanel) self->m_listPanel->setImportExportActive(false, !isArchiveTab);
						self->m_importCancelFlag.reset();
					}, Qt::QueuedConnection);
					return;
				}
				QMetaObject::invokeMethod(self, [self, fileName]() {
					if (!self) return;
					if (self->m_listPanel) self->m_listPanel->addLogEntry(MainWindow::tr("Import failed: invalid DCTB format in %1").arg(fileName), TaskListPanel::LogType::Error);
				}, Qt::QueuedConnection);
				parsedFiles.append(ParsedFile{});
				continue;
			}

			stopNudgeTimer();

			ParsedFile pf;
			QJsonObject root = doc.object();
			pf.tasks = root["tasks"].toArray();
			pf.appVersion = DctbExporter::extractAppVersion(root);
			pf.taskCount = pf.tasks.size();
			for (int i = 0; i < pf.tasks.size(); ++i) {
				pf.fileRecordCount += pf.tasks[i].toObject()["fileRecords"].toArray().size();
			}
			totalTaskCount += pf.taskCount;
			scanFileRecordTotal += pf.fileRecordCount;
			parsedFiles.append(pf);

			int scanEnd = fileScanEnds[fi];
			QMetaObject::invokeMethod(safeImportProgressBar, [safeImportProgressBar, scanEnd]() {
				if (!safeImportProgressBar) return;
				safeImportProgressBar->setValue(scanEnd);
			}, Qt::QueuedConnection);
		}

		if (importCancelFlag->load()) {
			if (self->m_shuttingDown.load()) {
				
				QMetaObject::invokeMethod(self, [self, isArchiveTab]() {
					if (!self) return;
					self->m_isImporting.store(false); if (self->m_listPanel) self->m_listPanel->setImportExportActive(false, !isArchiveTab);
					self->m_importCancelFlag.reset();
				}, Qt::QueuedConnection);
				return;
			}
			QMetaObject::invokeMethod(self, [self, importDoneFlag, isArchiveTab]() {
				if (!self) return;
				importDoneFlag->store(true);
				self->m_isImporting.store(false); if (self->m_listPanel) self->m_listPanel->setImportExportActive(false, !isArchiveTab);
				self->m_importCancelFlag.reset();
				if (self->m_listPanel) self->m_listPanel->addLogEntry(MainWindow::tr("Import cancelled by user"), TaskListPanel::LogType::Warning);
				
				QList<QDialog*> children = self->findChildren<QDialog*>(QString(), Qt::FindDirectChildrenOnly);
				for (auto* dlg : children) {
					if (dlg->windowTitle() == MainWindow::tr("Import Tasks")) {
						dlg->close();
						dlg->deleteLater();
						break;
					}
				}
			}, Qt::QueuedConnection);
			return;
		}

		progressValue.store(scanWeight);
		QMetaObject::invokeMethod(safeImportProgressBar, [safeImportProgressBar, scanWeight]() {
			if (!safeImportProgressBar) return;
			safeImportProgressBar->setValue(scanWeight);
		}, Qt::QueuedConnection);

		QMetaObject::invokeMethod(safeImportLabel, [safeImportLabel]() {
			if (!safeImportLabel) return;
			safeImportLabel->setText(QCoreApplication::translate("MainWindow", "Preparing import..."));
		}, Qt::QueuedConnection);

		
		
		
		QString currentShardPath;
		{
			auto& sm = ShardManager::instance();
			QList<ShardManager::ShardInfo> shards = sm.getAllShardInfo();
			for (const auto& shard : shards) {
				if (shard.isActive && shard.isLoaded) {
					currentShardPath = shard.filePath;
					break;
				}
			}
		}
		if (currentShardPath.isEmpty()) {
			qWarning() << "Import: No active shard found, cannot import";
			QMetaObject::invokeMethod(self, [self, isArchiveTab]() {
				if (!self) return;
				self->m_isImporting.store(false); if (self->m_listPanel) self->m_listPanel->setImportExportActive(false, !isArchiveTab);
				self->m_importCancelFlag.reset();
				if (self->m_listPanel) self->m_listPanel->addLogEntry(MainWindow::tr("Import failed: no active database"), TaskListPanel::LogType::Error);
				QList<QDialog*> children = self->findChildren<QDialog*>(QString(), Qt::FindDirectChildrenOnly);
				for (auto* dlg : children) {
					if (dlg->windowTitle() == MainWindow::tr("Import Tasks")) {
						dlg->close();
						dlg->deleteLater();
						break;
					}
				}
			}, Qt::QueuedConnection);
			return;
		}

		QSqlDatabase importDb = ShardManager::instance().createTemporaryConnection(currentShardPath, "import");
		QString importConnName;
		if (importDb.isValid() && importDb.isOpen()) {
			importConnName = importDb.connectionName();
		} else {
			if (self->m_shuttingDown.load()) {
				QMetaObject::invokeMethod(self, [self, isArchiveTab]() {
					if (!self) return;
					self->m_isImporting.store(false); if (self->m_listPanel) self->m_listPanel->setImportExportActive(false, !isArchiveTab);
					self->m_importCancelFlag.reset();
				}, Qt::QueuedConnection);
				return;
			}
			qWarning() << "Import: Failed to open database:" << currentShardPath << "error:" << importDb.lastError().text();
			QMetaObject::invokeMethod(self, [self]() {
				if (!self) return;
				if (self->m_listPanel) self->m_listPanel->addLogEntry(MainWindow::tr("Import failed: cannot open database"), TaskListPanel::LogType::Error);
			}, Qt::QueuedConnection);
			QMetaObject::invokeMethod(self, [self, isArchiveTab]() {
				if (!self) return;
				self->m_isImporting.store(false); if (self->m_listPanel) self->m_listPanel->setImportExportActive(false, !isArchiveTab);
				self->m_importCancelFlag.reset();
				QList<QDialog*> children = self->findChildren<QDialog*>(QString(), Qt::FindDirectChildrenOnly);
				for (auto* dlg : children) {
					if (dlg->windowTitle() == MainWindow::tr("Import Tasks")) {
						dlg->close();
						dlg->deleteLater();
						break;
					}
				}
			}, Qt::QueuedConnection);
			return;
		}

		QMetaObject::invokeMethod(safeImportLabel, [safeImportLabel]() {
			if (!safeImportLabel) return;
			safeImportLabel->setText(QCoreApplication::translate("MainWindow", "Preparing database..."));
		}, Qt::QueuedConnection);

		{
			auto& svm = SchemaVersionManager::instance();
			if (!svm.ensureVersionTable(importDb, SchemaVersionManager::DatabaseType::WorkShard) ||
				!svm.checkAndUpgrade(importDb, SchemaVersionManager::DatabaseType::WorkShard)) {
				qWarning() << "Import: Schema version check/upgrade failed; aborting before any task write";
				importDb = QSqlDatabase();
				ShardManager::instance().releaseTemporaryConnection(importConnName);
				QMetaObject::invokeMethod(self, [self, isArchiveTab, importDoneFlag, safeImportDlg, safeImportLabel]() {
					if (!self) return;
					self->m_isImporting.store(false);
					if (self->m_listPanel) {
						self->m_listPanel->setImportExportActive(false, !isArchiveTab);
						self->m_listPanel->addLogEntry(
							MainWindow::tr("Import failed: database schema check/upgrade failed"),
							TaskListPanel::LogType::Error);
					}
					self->m_importCancelFlag.reset();
					importDoneFlag->store(true);
					if (safeImportLabel) safeImportLabel->setText(
						MainWindow::tr("Import failed: database schema check/upgrade failed"));
					if (safeImportDlg) {
						safeImportDlg->close();
						safeImportDlg->deleteLater();
					}
				}, Qt::QueuedConnection);
				return;
			}
		}

		qDebug() << "Import: Database connection established, starting transaction on" << importDb.databaseName();

		
		
		
		bool canceled = false;
		bool abortImport = false;
		
		
		
		
		
		auto getActiveShardPath = []() -> QString {
			auto& sm = ShardManager::instance();
			QList<ShardManager::ShardInfo> shards = sm.getAllShardInfo();
			for (const auto& shard : shards) {
				if (shard.isActive && shard.isLoaded) {
					return shard.filePath;
				}
			}
			return QString();
		};
		{
			
			
			const QString activePathBefore = getActiveShardPath();
			auto rotateDone = std::make_shared<std::atomic<bool>>(false);
			auto rotateOk = std::make_shared<bool>(false);
			QMetaObject::invokeMethod(self, [rotateOk, rotateDone]() {
				*rotateOk = ShardManager::instance().checkAndRotate();
				rotateDone->store(true, std::memory_order_release);
			}, Qt::QueuedConnection);
			QElapsedTimer rotateTimer;
			rotateTimer.start();
			while (!rotateDone->load(std::memory_order_acquire) && rotateTimer.elapsed() < 5000) {
				QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
				QThread::msleep(10);
			}
			if (!rotateDone->load(std::memory_order_acquire)) {
				qWarning() << "Import: Timeout waiting for checkAndRotate on main thread";
			}
			const QString activePathAfter = getActiveShardPath();
			const bool actuallyRotated = !activePathAfter.isEmpty() && activePathAfter != activePathBefore;
			if (actuallyRotated) {
				
				
				
				importDb = QSqlDatabase();
				ShardManager::instance().releaseTemporaryConnection(importConnName);
				importDb = ShardManager::instance().createTemporaryConnection(activePathAfter, "import");
				if (importDb.isValid() && importDb.isOpen()) {
					importConnName = importDb.connectionName();
				} else {
					
					
					qWarning() << "Import: Failed to open new shard after initial rotation, aborting import:" << activePathAfter;
					canceled = true;
					abortImport = true;
				}
			} else if (activePathAfter.isEmpty() && !activePathBefore.isEmpty()) {
				
				qWarning() << "Import: No new active shard after initial rotation, aborting import";
				canceled = true;
				abortImport = true;
			} else if (!*rotateOk && !ShardManager::instance().isActiveShardWritable()) {
				
				
				qWarning() << "Import: Shard rotation required but failed and active shard is not writable, aborting import";
				canceled = true;
				abortImport = true;
			}
		}

		int totalImportedCount = 0;
		int totalSkippedCount = 0;
		int totalSkippedExistCount = 0;
		int totalFileRecordCount = 0;
		int totalSubTaskTimeCount = 0;
		int totalFailedFileRecordCount = 0;
		int totalFailedSubTaskTimeCount = 0;
		int importedWorkCount = 0;
		int importedArchiveCount = 0;
		int skippedWorkCount = 0;
		int skippedArchiveCount = 0;
		int filesProcessed = 0;
		int globalTaskIndex = 0;

		int importRange = 9500 - scanWeight;
		QVector<double> taskWeights(totalTaskCount);
		{
			int idx = 0;
			for (const auto& pf : parsedFiles) {
				for (int i = 0; i < pf.tasks.size(); ++i) {
					int fc = pf.tasks[i].toObject()["fileRecords"].toArray().size();
					taskWeights[idx++] = (scanFileRecordTotal > 0)
						? (double)fc / scanFileRecordTotal * importRange
						: (double)importRange / qMax(totalTaskCount, 1);
				}
			}
		}

		double currentProgress = (double)scanWeight;

		for (int fi = 0; fi < parsedFiles.size(); ++fi) {
			
			if (abortImport) break;
			if (importCancelFlag->load() || self->m_shuttingDown.load()) { canceled = true; break; }

			const ParsedFile& pf = parsedFiles[fi];
			if (pf.tasks.isEmpty()) {
				filesProcessed++;
				continue;
			}

			int importedCount = 0, skippedCount = 0, skippedExistCount = 0, fileRecordCount = 0, subTaskTimeCount = 0;
			int failedFileRecordCount = 0, failedSubTaskTimeCount = 0;
			int localImportedWork = 0, localImportedArchive = 0;
			int localSkippedWork = 0, localSkippedArchive = 0;

			for (int i = 0; i < pf.tasks.size(); ++i) {
				if (importCancelFlag->load() || self->m_shuttingDown.load()) { canceled = true; break; }

				{
					int currentTask = globalTaskIndex + 1;
					QMetaObject::invokeMethod(safeImportLabel, [safeImportLabel, currentTask, totalTaskCount, importCancelFlag]() {
						if (!safeImportLabel) return;
						if (!importCancelFlag->load()) {
							safeImportLabel->setText(QCoreApplication::translate("MainWindow", "Importing task %1 / %2...").arg(currentTask).arg(totalTaskCount));
						}
					}, Qt::QueuedConnection);
				}

				QJsonObject taskObj = pf.tasks[i].toObject();
				QString taskId = taskObj["id"].toString();
				bool dctbIsArchived = taskObj["isArchived"].toBool(false);

				int prevImported = importedCount;
				int prevSkipped = skippedCount;
				int prevSkippedExist = skippedExistCount;  

				double taskStart = currentProgress;
				double taskWeight = taskWeights[globalTaskIndex];
				int fileRecsInTask = taskObj["fileRecords"].toArray().size();
				int lastReported = 0;
				auto fileProgressCb = [&progressValue, &lastReported, safeImportProgressBar,
									   taskStart, taskWeight, fileRecsInTask, scanWeight,
									   importCancelFlag](int processed) {
					if (importCancelFlag->load()) return;
					int delta = processed - lastReported;
					if (delta <= 0) return;
					lastReported = processed;

					double ratio = (fileRecsInTask > 0) ? (double)processed / fileRecsInTask : 1.0;
					int newVal = qBound(scanWeight, (int)(taskStart + ratio * taskWeight), 9500);
					progressValue.store(newVal);
					QMetaObject::invokeMethod(safeImportProgressBar, [safeImportProgressBar, newVal]() {
						if (!safeImportProgressBar) return;
						safeImportProgressBar->setValue(newVal);
					}, Qt::QueuedConnection);
				};

				if (!self) { canceled = true; break; }

				self->importSingleTaskDirect(taskObj, existingIds, importDb,
					importedCount, skippedCount, skippedExistCount, fileRecordCount, subTaskTimeCount,
					failedFileRecordCount, failedSubTaskTimeCount,
					pf.appVersion, fileProgressCb, importCancelFlag);

				if (!self || importCancelFlag->load() || self->m_shuttingDown.load()) { canceled = true; break; }

				
				
				
				
				if (importedCount > prevImported) {
					
					
					const QString activePathBefore = getActiveShardPath();
					auto rotateDone = std::make_shared<std::atomic<bool>>(false);
					auto rotateOk = std::make_shared<bool>(false);
					QMetaObject::invokeMethod(self, [rotateOk, rotateDone]() {
						*rotateOk = ShardManager::instance().checkAndRotate();
						rotateDone->store(true, std::memory_order_release);
					}, Qt::QueuedConnection);
					QElapsedTimer rotateTimer;
					rotateTimer.start();
					while (!rotateDone->load(std::memory_order_acquire) && rotateTimer.elapsed() < 5000) {
						QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
						QThread::msleep(10);
					}
					if (!rotateDone->load(std::memory_order_acquire)) {
						qWarning() << "Import: Timeout waiting for checkAndRotate during import";
					}
					const QString activePathAfter = getActiveShardPath();
					const bool actuallyRotated = !activePathAfter.isEmpty() && activePathAfter != activePathBefore;
					if (actuallyRotated) {
						
						
						
						importDb = QSqlDatabase();
						ShardManager::instance().releaseTemporaryConnection(importConnName);
						importDb = ShardManager::instance().createTemporaryConnection(activePathAfter, "import");
						if (importDb.isValid() && importDb.isOpen()) {
							importConnName = importDb.connectionName();
						} else {
							qWarning() << "Import: Failed to open new shard after rotation:" << activePathAfter;
							canceled = true;
							abortImport = true;
							break;
						}
					} else if (activePathAfter.isEmpty() && !activePathBefore.isEmpty()) {
						
						
						qWarning() << "Import: No new active shard after rotation, aborting import";
						canceled = true;
						abortImport = true;
						break;
					} else if (!*rotateOk && !ShardManager::instance().isActiveShardWritable()) {
						
						qWarning() << "Import: Shard rotation required but failed and active shard is not writable, aborting import";
						canceled = true;
						abortImport = true;
						break;
					}
				}

				if (importedCount > prevImported) {
					if (dctbIsArchived) localImportedArchive++;
					else localImportedWork++;
				} else if (skippedCount > prevSkipped) {
					
					
					
					auto it = existingArchiveStatus.constFind(taskId);
					const bool isArchiveTask = (it != existingArchiveStatus.constEnd())
						? it.value() : dctbIsArchived;
					if (isArchiveTask)
						localSkippedArchive++;
					else
						localSkippedWork++;
				}

				
				
				
				if (!taskId.isEmpty() &&
					(importedCount > prevImported || skippedExistCount > prevSkippedExist)) {
					existingIds.insert(taskId);
				}

				currentProgress = qMin(taskStart + taskWeight, 9500.0);
				int taskEnd = (int)currentProgress;
				progressValue.store(taskEnd);
				QMetaObject::invokeMethod(safeImportProgressBar, [safeImportProgressBar, taskEnd]() {
					if (!safeImportProgressBar) return;
					safeImportProgressBar->setValue(taskEnd);
				}, Qt::QueuedConnection);

				globalTaskIndex++;
			}

			
			totalImportedCount += importedCount;
			totalSkippedCount += skippedCount;
			totalSkippedExistCount += skippedExistCount;
			totalFileRecordCount += fileRecordCount;
			totalSubTaskTimeCount += subTaskTimeCount;
			totalFailedFileRecordCount += failedFileRecordCount;
			totalFailedSubTaskTimeCount += failedSubTaskTimeCount;
			importedWorkCount += localImportedWork;
			importedArchiveCount += localImportedArchive;
			skippedWorkCount += localSkippedWork;
			skippedArchiveCount += localSkippedArchive;
			filesProcessed++;

			if (canceled) break;
		}

		if (canceled) {
			int currentVal = progressValue.load();
			int steps = 20;
			for (int s = steps; s >= 0; --s) {
				int val = currentVal * s / steps;
				QMetaObject::invokeMethod(safeImportProgressBar, [safeImportProgressBar, val]() {
					if (!safeImportProgressBar) return;
					safeImportProgressBar->setValue(val);
				}, Qt::QueuedConnection);
				QThread::msleep(30);
			}
			QMetaObject::invokeMethod(safeImportProgressBar, [safeImportProgressBar]() {
				if (!safeImportProgressBar) return;
				safeImportProgressBar->setValue(0);
			}, Qt::QueuedConnection);
		} else {
			
			{
				int currentVal = progressValue.load();
				int steps = 10;
				for (int s = 1; s <= steps; ++s) {
					int val = currentVal + (10000 - currentVal) * s / steps;
					QMetaObject::invokeMethod(safeImportProgressBar, [safeImportProgressBar, val]() {
						if (!safeImportProgressBar) return;
						safeImportProgressBar->setValue(val);
					}, Qt::QueuedConnection);
					QThread::msleep(20);
				}
			}
		}

		
		
		importDb = QSqlDatabase();

		ShardManager::instance().releaseTemporaryConnection(importConnName);

		int finalFilesProcessed = filesProcessed;
		if (self->m_shuttingDown.load()) {
			
			QMetaObject::invokeMethod(self, [self, isArchiveTab]() {
				if (!self) return;
				self->m_isImporting.store(false); if (self->m_listPanel) self->m_listPanel->setImportExportActive(false, !isArchiveTab);
				self->m_importCancelFlag.reset();
			}, Qt::QueuedConnection);
			return;
		}
		QMetaObject::invokeMethod(self, [self, safeImportDlg, safeImportLabel, safeImportLabelLine2,
			safeImportLabelLine3, safeImportProgressBar, safeImportActionBtn, importDoneFlag,
			totalImportedCount, totalSkippedCount, totalSkippedExistCount, totalFileRecordCount,
			totalSubTaskTimeCount, totalFailedFileRecordCount, totalFailedSubTaskTimeCount,
			finalFilesProcessed, canceled, abortImport, isArchiveTab,
			importedWorkCount, importedArchiveCount, skippedWorkCount, skippedArchiveCount]() {
				if (!self) return;

				if (safeImportProgressBar) safeImportProgressBar->setValue(safeImportProgressBar->maximum());

				if (totalImportedCount > 0) {
					self->loadHistoryTasks();
					self->m_listPanel->refreshArchiveList();
					
					if (self->m_dbManagementDialog && self->m_dbManagementDialog->isVisible()) {
						self->m_dbManagementDialog->refreshShardList();
					}
					
					
					
					if (self->m_statisticsQueryDialog) {
						self->m_statisticsQueryDialog->invalidateCacheAndRefresh();
					}
					QString logMsg;
					if (totalSkippedCount > 0) {
						logMsg = MainWindow::tr("Imported %1 task(s) from %2 file(s), skipped %3, file records: %4")
							.arg(totalImportedCount).arg(finalFilesProcessed)
							.arg(totalSkippedCount).arg(QLocale().toString(totalFileRecordCount));
					} else {
						logMsg = MainWindow::tr("Imported %1 task(s) from %2 file(s), file records: %3")
							.arg(totalImportedCount).arg(finalFilesProcessed)
							.arg(QLocale().toString(totalFileRecordCount));
					}
					if (totalFailedFileRecordCount > 0 || totalFailedSubTaskTimeCount > 0) {
						logMsg += MainWindow::tr(", failed records: %1 file(s), %2 subtask(s)")
							.arg(totalFailedFileRecordCount).arg(totalFailedSubTaskTimeCount);
					}
					if (self->m_listPanel) self->m_listPanel->addLogEntry(logMsg, TaskListPanel::LogType::Info);
				} else if (!canceled) {
					if (self->m_listPanel) self->m_listPanel->addLogEntry(
					MainWindow::tr("Import completed: no new tasks imported (skipped: %1)")
					.arg(totalSkippedCount),
					TaskListPanel::LogType::Warning);
				}

				if (safeImportProgressBar) safeImportProgressBar->setVisible(false);
				if (safeImportActionBtn) {
					safeImportActionBtn->setEnabled(true);
					safeImportActionBtn->setText(MainWindow::tr("OK"));
				}

				importDoneFlag->store(true);

				if (canceled) {
					
					
					
					if (abortImport) {
						if (self->m_listPanel) self->m_listPanel->addLogEntry(
							MainWindow::tr("Import failed: no writable database shard (disk full or shard error). %1 task(s) already imported.")
							.arg(totalImportedCount), TaskListPanel::LogType::Error);
						if (safeImportLabel) safeImportLabel->setText(
							MainWindow::tr("Import failed: no writable database shard. %1 task(s) already imported.")
							.arg(totalImportedCount));
					} else if (totalImportedCount > 0) {
						if (self->m_listPanel) self->m_listPanel->addLogEntry(
						MainWindow::tr("Import cancelled. %1 task(s) already imported cannot be rolled back.")
						.arg(totalImportedCount), TaskListPanel::LogType::Warning);
						if (safeImportLabel) safeImportLabel->setText(
							MainWindow::tr("Import cancelled. %1 task(s) already imported.")
							.arg(totalImportedCount));
					} else {
						if (self->m_listPanel) self->m_listPanel->addLogEntry(MainWindow::tr("Import cancelled, no tasks were imported."), TaskListPanel::LogType::Warning);
						if (safeImportLabel) safeImportLabel->setText(MainWindow::tr("Import cancelled, no tasks were imported."));
					}
					if (safeImportLabelLine2) { safeImportLabelLine2->setText(""); safeImportLabelLine2->setVisible(false); }
					if (safeImportLabelLine3) { safeImportLabelLine3->setText(""); safeImportLabelLine3->setVisible(false); }
				} else {
					QStringList importedParts;
					if (importedWorkCount > 0)
						importedParts.append(MainWindow::tr("%1 workspace task(s)").arg(importedWorkCount));
					if (importedArchiveCount > 0)
						importedParts.append(MainWindow::tr("%1 archived task(s)").arg(importedArchiveCount));
					QString importedDetail = importedParts.isEmpty()
						? QStringLiteral("0") : importedParts.join(MainWindow::tr(", "));

					QStringList skippedParts;
					if (skippedWorkCount > 0)
						skippedParts.append(MainWindow::tr("%1 workspace task(s)").arg(skippedWorkCount));
					if (skippedArchiveCount > 0)
						skippedParts.append(MainWindow::tr("%1 archived task(s)").arg(skippedArchiveCount));

					if (skippedParts.isEmpty()) {
						if (safeImportLabel) {
							safeImportLabel->setText(
								MainWindow::tr("Imported %1.")
								.arg(importedDetail));
						}
						if (safeImportLabelLine2) { safeImportLabelLine2->setText(""); safeImportLabelLine2->setVisible(false); }
					} else {
						QString skippedDetail = skippedParts.join(MainWindow::tr(", "));
						if (safeImportLabel) {
							safeImportLabel->setText(
								MainWindow::tr("Imported %1, skipped %2.")
								.arg(importedDetail).arg(skippedDetail));
						}
						if (safeImportLabelLine2) {
							QStringList existParts;
							int skippedErrorCount = totalSkippedCount - totalSkippedExistCount;
							if (totalSkippedExistCount > 0)
								existParts.append(MainWindow::tr("%1 task(s) already exist").arg(totalSkippedExistCount));
							if (skippedErrorCount > 0)
								existParts.append(MainWindow::tr("%1 database error(s)").arg(skippedErrorCount));
							safeImportLabelLine2->setText(existParts.join(MainWindow::tr(", ")));
							safeImportLabelLine2->setVisible(true);
						}
					}

					if (safeImportLabelLine3) {
						if (totalFailedFileRecordCount > 0 || totalFailedSubTaskTimeCount > 0) {
							safeImportLabelLine3->setText(
								MainWindow::tr("File records: %1 file(s) (failed: %2)")
								.arg(QLocale().toString(totalFileRecordCount)).arg(totalFailedFileRecordCount));
						} else {
							safeImportLabelLine3->setText(
								MainWindow::tr("File records: %1 file(s)").arg(QLocale().toString(totalFileRecordCount)));
						}
						safeImportLabelLine3->setVisible(true);
					}
				}

				if (safeImportDlg) safeImportDlg->adjustSize();

				
				
				if (safeImportDlg && !safeImportDlg->isVisible()) {
					safeImportDlg->deleteLater();
				}

				self->m_isImporting.store(false); if (self->m_listPanel) self->m_listPanel->setImportExportActive(false, !isArchiveTab);
				self->m_importCancelFlag.reset();
			}, Qt::QueuedConnection);
		} catch (...) {
			qCritical() << "Import: Unhandled worker exception";
			if (self) {
				QMetaObject::invokeMethod(self, [self, safeImportDlg, importDoneFlag, isArchiveTab]() {
					if (!self) return;
					importDoneFlag->store(true);
					if (self->m_listPanel) {
						self->m_listPanel->addLogEntry(MainWindow::tr("Import failed: unexpected worker error."),
							TaskListPanel::LogType::Error);
						self->m_listPanel->setImportExportActive(false, !isArchiveTab);
					}
					if (safeImportDlg) safeImportDlg->deleteLater();
					self->m_isImporting.store(false);
					self->m_importCancelFlag.reset();
				}, Qt::QueuedConnection);
			}
		}
	});
}

TaskRecord MainWindow::deserializeTask(const QJsonObject& taskObj, const QString& appVersion)
{
	TaskRecord task;
	Q_UNUSED(appVersion);
	
	
	
	
	
	
	
	

	
	task.id = taskObj["id"].toString();
	if (task.id.length() > 256) task.id = task.id.left(256);

	task.name = taskObj["name"].toString();
	if (task.name.length() > 512) task.name = task.name.left(512);

	task.sourcePath = taskObj["sourcePath"].toString();
	if (task.sourcePath.length() > 4096) task.sourcePath = task.sourcePath.left(4096);

	
	QJsonArray destPathsArray = taskObj["destinationPaths"].toArray();
	const int maxDestPaths = 3;
	for (int i = 0; i < qMin(destPathsArray.size(), maxDestPaths); ++i) {
		QString path = destPathsArray[i].toString();
		if (path.length() > 4096) path = path.left(4096);
		task.destinationPaths.append(path);
	}

	
	task.enableCopyPhase = taskObj["enableCopyPhase"].toBool(true);
	task.checksumAlgorithm = clampEnum<ChecksumAlgorithm>(
		taskObj["checksumAlgorithm"].toInt(), ChecksumAlgorithm::MD5, ChecksumAlgorithm::SHA256);
	task.skipIdenticalFiles = taskObj["skipIdenticalFiles"].toBool(false);
	task.keepSourceDirName = taskObj["keepSourceDirName"].toBool(true);
	task.parallelCopy = taskObj["parallelCopy"].toBool(false);
	task.enableNotification = taskObj["enableNotification"].toBool(false);

	
	task.status = clampEnum<Task::Status>(
		taskObj["status"].toInt(), Task::Status::Pending, Task::Status::Waiting);
	task.currentPhase = clampEnum<Task::Phase>(
		taskObj["currentPhase"].toInt(), Task::Phase::Copy, Task::Phase::Copy);
	task.progress = qBound(0.0, taskObj["progress"].toDouble(), 100.0);

	
	task.totalFiles = qMax(0, taskObj["totalFiles"].toInt());
	task.successFiles = qMax(0, taskObj["successFiles"].toInt());
	task.failedFiles = qMax(0, taskObj["failedFiles"].toInt());
	task.skippedFiles = qMax(0, taskObj["skippedFiles"].toInt());
	task.totalBytes = qMax(0LL, taskObj["totalBytes"].toString().toLongLong());
	task.copiedBytes = qMax(0LL, taskObj["copiedBytes"].toString().toLongLong());

	
	QString createdAtStr = taskObj["createdAt"].toString();
	if (!createdAtStr.isEmpty()) {
		task.createdAt = QDateTime::fromString(createdAtStr, Qt::ISODate);
	}
	QString startedAtStr = taskObj["startedAt"].toString();
	if (!startedAtStr.isEmpty()) {
		task.startedAt = QDateTime::fromString(startedAtStr, Qt::ISODateWithMs);
	}
	QString completedAtStr = taskObj["completedAt"].toString();
	if (!completedAtStr.isEmpty()) {
		task.completedAt = QDateTime::fromString(completedAtStr, Qt::ISODateWithMs);
	}

	
	task.isDeleted = taskObj["isDeleted"].toBool(false);
	QString deletedAtStr = taskObj["deletedAt"].toString();
	if (!deletedAtStr.isEmpty()) {
		task.deletedAt = QDateTime::fromString(deletedAtStr, Qt::ISODateWithMs);
	}

	
	task.isArchived = taskObj["isArchived"].toBool(false);
	QString archivedAtStr = taskObj["archivedAt"].toString();
	if (!archivedAtStr.isEmpty()) {
		task.archivedAt = QDateTime::fromString(archivedAtStr, Qt::ISODateWithMs);
	}
	task.hasFileDetails = taskObj["hasFileDetails"].toBool(true);

	task.copyDurationMs = qMax(0LL, taskObj["copyDurationMs"].isDouble()
		? static_cast<qint64>(taskObj["copyDurationMs"].toDouble()) : taskObj["copyDurationMs"].toString().toLongLong());
	task.avgSpeedMBps = qMax(0.0, taskObj["avgSpeedMBps"].toDouble());

	
	task.priority = qMax(0, taskObj["priority"].toInt());

	return task;
}

bool MainWindow::importSingleTaskDirect(
	const QJsonObject& taskObj,
	const QSet<QString>& existingIds,
	QSqlDatabase& db,
	int& importedCount,
	int& skippedCount,
	int& skippedExistCount,
	int& fileRecordCount,
	int& subTaskTimeCount,
	int& failedFileRecordCount,
	int& failedSubTaskTimeCount,
	const QString& appVersion,
	const std::function<void(int)>& onFileRecordProgress,
	std::shared_ptr<std::atomic<bool>> cancelFlag)
{
	TaskRecord task = deserializeTask(taskObj, appVersion);

	if (!task.isValid()) {
		qWarning() << "Import: Skipping invalid task:" << task.id;
		skippedCount++;
		return false;
	}

	if (existingIds.contains(task.id)) {
		
		
		
		qDebug() << "Import: Skipping task with existing ID:" << task.id << task.name;
		skippedCount++;
		skippedExistCount++;
		return false;
	}

	
	
	
	QJsonArray fileRecordsArray = taskObj["fileRecords"].toArray();
	const int maxFileRecordsPerTask = 500000;
	const int requestedFileRecordCount = fileRecordsArray.size();
	const int actualFileRecordCount = qMin(requestedFileRecordCount, maxFileRecordsPerTask);
	
	
	if (task.hasFileDetails && actualFileRecordCount == 0 && task.totalFiles > 0) {
		qWarning() << "Import: hasFileDetails=true but fileRecords is empty/missing for task" << task.id
		           << "with totalFiles=" << task.totalFiles << "- setting hasFileDetails=false";
		task.hasFileDetails = false;
	}
	
	
	QSet<QString> exportedSubtaskIds;
	bool hasPerDestinationRecords = false;
	
	
	const QString fileRecordFormat = taskObj["fileRecordFormat"].toString();
	const bool hasExplicitFormat = !fileRecordFormat.isEmpty();
	hasPerDestinationRecords = hasExplicitFormat && fileRecordFormat == QLatin1String("perDestination");
	
	
	
	
	auto normalizeSubtaskId = [](const QJsonValue& v, bool* ok) -> QString {
		if (v.isString()) {
			const QString s = v.toString();
			if (s.isEmpty()) { *ok = true; return s; }
			bool digitsOnly = true;
			for (const QChar c : s) {
				if (c < QLatin1Char('0') || c > QLatin1Char('9')) { digitsOnly = false; break; }
			}
			bool numOk = false;
			const qlonglong n = s.toLongLong(&numOk);
			if (digitsOnly && numOk && n >= 0) { *ok = true; return QString::number(n); }
		} else if (v.isDouble()) {
			const double d = v.toDouble();
			if (d >= 0.0 && d <= 1000000.0 && std::floor(d) == d) {
				*ok = true;
				return QString::number(static_cast<qlonglong>(d));
			}
		}
		*ok = false;
		return QString();
	};
	auto isValidFileSubtaskId = [&task](const QString& id) -> bool {
		if (id.isEmpty()) return true;
		const int idx = id.toInt();
		return idx >= 0 && idx < task.destinationPaths.size();
	};
	const int formatScanCount = hasExplicitFormat ? actualFileRecordCount : requestedFileRecordCount;
	for (int i = 0; i < formatScanCount; ++i) {
		bool sidOk = false;
		const QString exportedSubtaskId = fileRecordsArray[i].isObject()
			? normalizeSubtaskId(fileRecordsArray[i].toObject()["subtaskId"], &sidOk) : QString();
		if (!sidOk || !isValidFileSubtaskId(exportedSubtaskId)) continue;
		if (i < actualFileRecordCount) exportedSubtaskIds.insert(exportedSubtaskId);
		if (!hasExplicitFormat && !exportedSubtaskId.isEmpty() && exportedSubtaskId != QLatin1String("0")) {
			hasPerDestinationRecords = true;
		}
	}
	if (requestedFileRecordCount > maxFileRecordsPerTask) {
		const int droppedCount = requestedFileRecordCount - maxFileRecordsPerTask;
		qWarning() << "Import: file records for task" << task.id << "truncated:"
		           << maxFileRecordsPerTask << "of" << requestedFileRecordCount
		           << "(" << droppedCount << "dropped)";
		
		
		
		const int destinationCount = hasPerDestinationRecords ? 1 : task.destinationPaths.size();
		task.totalFiles = actualFileRecordCount * destinationCount;
		int retainedSuccess = 0;
		int retainedFailed = 0;
		int retainedSkipped = 0;
		for (int i = 0; i < actualFileRecordCount; ++i) {
			switch (safeFileStatus(fileRecordsArray[i].toObject()["status"].toInt())) {
			case FileStatus::Completed: ++retainedSuccess; break;
			case FileStatus::Failed: ++retainedFailed; break;
			case FileStatus::Skipped: ++retainedSkipped; break;
			default: break;
			}
		}
		task.successFiles = retainedSuccess * destinationCount;
		task.failedFiles = retainedFailed * destinationCount;
		task.skippedFiles = retainedSkipped * destinationCount;
		
		
		failedFileRecordCount += droppedCount * destinationCount;
	}

	if (!db.transaction()) {
		qWarning() << "Import: Failed to begin transaction for task:" << task.id
		           << db.lastError().text();
		skippedCount++;
		return false;
	}

	{
		
		
		QSqlQuery cleanQ(db);
		cleanQ.prepare("DELETE FROM subtask_time_records WHERE task_id = ?");
		cleanQ.addBindValue(task.id);
		if (!cleanQ.exec()) {
			qWarning() << "Import: DELETE subtask_time_records failed for task:" << task.id << cleanQ.lastError().text();
			db.rollback();
			skippedCount++;
			return false;
		}
		cleanQ.prepare("DELETE FROM file_records WHERE task_id = ?");
		cleanQ.addBindValue(task.id);
		if (!cleanQ.exec()) {
			qWarning() << "Import: DELETE file_records failed for task:" << task.id << cleanQ.lastError().text();
			db.rollback();
			skippedCount++;
			return false;
		}
		cleanQ.prepare("DELETE FROM tasks WHERE id = ?");
		cleanQ.addBindValue(task.id);
		if (!cleanQ.exec()) {
			qWarning() << "Import: DELETE tasks failed for task:" << task.id << cleanQ.lastError().text();
			db.rollback();
			skippedCount++;
			return false;
		}
	}

	{
		QSqlQuery q(db);
		q.prepare(R"(
			INSERT INTO tasks (
				id, name, source_path, destination_paths,
				enable_copy_phase, checksum_algorithm, skip_identical_files, keep_source_dir_name,
				parallel_copy, enable_notification, priority,
				status, current_phase, progress,
				total_files, success_files, failed_files, skipped_files,
				total_bytes, copied_bytes,
				created_at, started_at, completed_at,
				is_deleted, deleted_at, is_archived, archived_at,
				has_file_details, copy_duration_ms, avg_speed_mbps
			) VALUES (
				:id, :name, :source_path, :destination_paths,
				:enable_copy_phase, :checksum_algorithm, :skip_identical_files, :keep_source_dir_name,
				:parallel_copy, :enable_notification, :priority,
				:status, :current_phase, :progress,
				:total_files, :success_files, :failed_files, :skipped_files,
				:total_bytes, :copied_bytes,
				:created_at, :started_at, :completed_at,
				:is_deleted, :deleted_at, :is_archived, :archived_at,
				:has_file_details, :copy_duration_ms, :avg_speed_mbps
			)
		)");
		q.bindValue(":id", task.id);
		q.bindValue(":name", task.name);
		q.bindValue(":source_path", task.sourcePath);
		QJsonArray destArray;
		for (const QString& p : task.destinationPaths) destArray.append(p);
		q.bindValue(":destination_paths", QJsonDocument(destArray).toJson(QJsonDocument::Compact));
		q.bindValue(":enable_copy_phase", task.enableCopyPhase ? 1 : 0);
		q.bindValue(":checksum_algorithm", static_cast<int>(task.checksumAlgorithm));
		q.bindValue(":skip_identical_files", task.skipIdenticalFiles ? 1 : 0);
		q.bindValue(":keep_source_dir_name", task.keepSourceDirName ? 1 : 0);
		q.bindValue(":parallel_copy", task.parallelCopy ? 1 : 0);
		q.bindValue(":enable_notification", task.enableNotification ? 1 : 0);
		q.bindValue(":priority", task.priority);
		q.bindValue(":status", static_cast<int>(task.status));
		q.bindValue(":current_phase", static_cast<int>(task.currentPhase));
		q.bindValue(":progress", task.progress);
		q.bindValue(":total_files", task.totalFiles);
		q.bindValue(":success_files", task.successFiles);
		q.bindValue(":failed_files", task.failedFiles);
		q.bindValue(":skipped_files", task.skippedFiles);
		q.bindValue(":total_bytes", task.totalBytes);
		q.bindValue(":copied_bytes", task.copiedBytes);
		q.bindValue(":created_at", task.createdAt.toString(Qt::ISODateWithMs));
		q.bindValue(":started_at", task.startedAt.isValid() ? task.startedAt.toString(Qt::ISODateWithMs) : QVariant());
		q.bindValue(":completed_at", task.completedAt.isValid() ? task.completedAt.toString(Qt::ISODateWithMs) : QVariant());
		q.bindValue(":is_deleted", task.isDeleted ? 1 : 0);
		q.bindValue(":deleted_at", task.deletedAt.isValid() ? task.deletedAt.toString(Qt::ISODateWithMs) : QVariant());
		q.bindValue(":is_archived", task.isArchived ? 1 : 0);
		q.bindValue(":archived_at", task.archivedAt.isValid() ? task.archivedAt.toString(Qt::ISODateWithMs) : QVariant());
		q.bindValue(":has_file_details", task.hasFileDetails ? 1 : 0);
		q.bindValue(":copy_duration_ms", task.copyDurationMs);
		q.bindValue(":avg_speed_mbps", task.avgSpeedMBps);

		if (!q.exec()) {
			qWarning() << "Import: INSERT task failed:" << task.id << q.lastError().text();
			db.rollback();
			skippedCount++;
			return false;
		}
	}

	QSqlQuery fileQuery(db);
	fileQuery.prepare(R"(
		INSERT INTO file_records (
			task_id, subtask_id, file_path, file_name, file_extension, file_size,
			bytes_copied, progress, status, error_message,
			checksum, checksum_type, checksum_date, destination_path, created_date
		) VALUES (
			:task_id, :subtask_id, :file_path, :file_name, :file_extension, :file_size,
			:bytes_copied, :progress, :status, :error_message,
			:checksum, :checksum_type, :checksum_date, :destination_path, :created_date
		)
	)");

	int callbackInterval = qMax(1, actualFileRecordCount / 100);
	
	int taskFileRecordsOk = 0;
	int taskFileRecordsFailed = 0;
		for (int fi = 0; fi < actualFileRecordCount; ++fi) {
			if (cancelFlag && cancelFlag->load()) {
				db.rollback();
				return false;
			}
		if (!fileRecordsArray[fi].isObject()) {
			failedFileRecordCount++;
			taskFileRecordsFailed++;
			continue;
		}
		QJsonObject frObj = fileRecordsArray[fi].toObject();
		bool sidOk = false;
		const QString subtaskIdStr = normalizeSubtaskId(frObj["subtaskId"], &sidOk);
		if (!sidOk || !isValidFileSubtaskId(subtaskIdStr)) {
			failedFileRecordCount++;
			taskFileRecordsFailed++;
			qWarning() << "Import: skipping file record with invalid/out-of-range subtaskId"
			           << frObj["subtaskId"].toVariant() << "for task" << task.id;
			continue;
		}
		fileQuery.bindValue(":task_id", task.id);
		fileQuery.bindValue(":subtask_id", subtaskIdStr.isEmpty() ? QVariant() : subtaskIdStr);
		fileQuery.bindValue(":file_path", frObj["filePath"].toString());
		fileQuery.bindValue(":file_name", frObj["fileName"].toString());
		fileQuery.bindValue(":file_extension", frObj["fileExtension"].toString());
		
		const QJsonValue fv = frObj["fileSize"];
		const QJsonValue bv = frObj["bytesCopied"];
		fileQuery.bindValue(":file_size", fv.isDouble() ? static_cast<qint64>(fv.toDouble()) : fv.toString().toLongLong());
		fileQuery.bindValue(":bytes_copied", bv.isDouble() ? static_cast<qint64>(bv.toDouble()) : bv.toString().toLongLong());
		fileQuery.bindValue(":progress", frObj["progress"].toDouble());
		fileQuery.bindValue(":status", frObj["status"].toInt());
		fileQuery.bindValue(":error_message", frObj["errorMessage"].toString());
		fileQuery.bindValue(":checksum", frObj["checksum"].toString());
		fileQuery.bindValue(":checksum_type", frObj["checksumType"].toInt());
		QString checksumDateStr = frObj["checksumDate"].toString();
		fileQuery.bindValue(":checksum_date", checksumDateStr.isEmpty() ? QVariant() : checksumDateStr);
		fileQuery.bindValue(":destination_path", frObj["destinationPath"].toString());
		QString createdDateStr = frObj["createdDate"].toString();
		fileQuery.bindValue(":created_date", createdDateStr.isEmpty() ? QVariant() : createdDateStr);

		if (fileQuery.exec()) {
			fileRecordCount++;
			taskFileRecordsOk++;
		} else {
			failedFileRecordCount++;
			taskFileRecordsFailed++;
			if (failedFileRecordCount <= 10) {
				qWarning() << "Import: INSERT file_record failed for task" << task.id
					<< "file:" << frObj["filePath"].toString()
					<< "error:" << fileQuery.lastError().text();
			}
		}

		if (onFileRecordProgress && ((fi + 1) % callbackInterval == 0 || fi == actualFileRecordCount - 1)) {
			onFileRecordProgress(fi + 1);
		}
	}

	
	
	
	
	
	QSet<QString> subtaskCopiesNeeded;
	
	
	if (!hasPerDestinationRecords) {
		for (int di = 1; di < task.destinationPaths.size(); ++di) {
			if (!exportedSubtaskIds.contains(QString::number(di))) {
				subtaskCopiesNeeded.insert(QString::number(di));
			}
		}
	}
	int successfulSubtaskCopies = 0;
	if (task.destinationPaths.size() > 1 && taskFileRecordsOk > 0 && !subtaskCopiesNeeded.isEmpty()) {
		QSqlQuery copyQuery(db);
		
		
		
		
		
		copyQuery.prepare(R"(
			INSERT INTO file_records (
				task_id, subtask_id, file_path, file_name, file_extension, file_size,
				bytes_copied, progress, status, error_message,
				checksum, checksum_type, checksum_date, destination_path, created_date
			)
			SELECT task_id, :new_subtask_id, file_path, file_name, file_extension, file_size,
			       bytes_copied, progress, status, error_message,
			       checksum, checksum_type, checksum_date,
			       CASE
			           WHEN destination_path IS NULL OR destination_path = '' THEN :new_destination_path
			           WHEN substr(destination_path, 1, length(:primary_root) + 1) = :primary_root || '/'
			               THEN :new_destination_path || substr(destination_path, length(:primary_root) + 1)
			           WHEN substr(destination_path, 1, length(:primary_root) + 1) = :primary_root || '\'
			               THEN :new_destination_path || substr(destination_path, length(:primary_root) + 1)
			           WHEN destination_path = :primary_root THEN :new_destination_path
			           ELSE :new_destination_path
			       END,
			       created_date
			FROM file_records
			WHERE task_id = :task_id AND (subtask_id IS NULL OR subtask_id = '' OR subtask_id = '0')
		)");

		QString primaryRoot = task.destinationPaths.value(0);
		while (primaryRoot.size() > 1 && (primaryRoot.endsWith(QLatin1Char('/')) || primaryRoot.endsWith(QLatin1Char('\\')))) {
			primaryRoot.chop(1);
		}
		for (int di = 1; di < task.destinationPaths.size(); ++di) {
			if (!subtaskCopiesNeeded.contains(QString::number(di))) continue;
			
			
			if (cancelFlag && cancelFlag->load()) {
				db.rollback();
				return false;
			}
			copyQuery.bindValue(":new_subtask_id", QString::number(di));
			copyQuery.bindValue(":new_destination_path", task.destinationPaths.value(di));
			copyQuery.bindValue(":primary_root", primaryRoot);
			copyQuery.bindValue(":task_id", task.id);
			if (!copyQuery.exec()) {
				
				
				
				
				failedFileRecordCount += taskFileRecordsOk;
				qWarning() << "Import: COPY file_records to subtask" << di << "failed for task:" << task.id
				           << copyQuery.lastError().text();
			} else {
				
				if (copyQuery.numRowsAffected() > 0) {
					successfulSubtaskCopies++;
				} else {
					qWarning() << "Import: COPY file_records to subtask" << di << "inserted 0 rows for task" << task.id;
				}
			}
		}
	}

	QJsonArray subTaskTimesArray = taskObj["subTaskTimeRecords"].toArray();

	QSet<QString> insertedSubtaskTimeIds;
	QSqlQuery subtaskQuery(db);
	subtaskQuery.prepare(R"(
		INSERT INTO subtask_time_records (
			task_id, subtask_id, started_at, completed_at, duration_ms, avg_speed_mbps
		) VALUES (:task_id, :subtask_id, :started_at, :completed_at, :duration_ms, :avg_speed_mbps)
		ON CONFLICT(task_id, subtask_id) DO UPDATE SET
			started_at = excluded.started_at,
			completed_at = excluded.completed_at,
			duration_ms = excluded.duration_ms,
			avg_speed_mbps = excluded.avg_speed_mbps
	)");

	for (const QJsonValue& stVal : subTaskTimesArray) {
		
		
		if (cancelFlag && cancelFlag->load()) {
			db.rollback();
			return false;
		}
		
		
		if (!stVal.isObject()) {
			failedSubTaskTimeCount++;
			continue;
		}
		QJsonObject stObj = stVal.toObject();
		QString stSubId = stObj["subTaskId"].toString();
		bool stSubOk = false;
		if (stObj["subTaskId"].isString()) {
			bool numOk = false;
			const int n = stSubId.toInt(&numOk);
			if (!stSubId.isEmpty() && numOk && n >= 0 && n < task.destinationPaths.size()) {
				stSubId = QString::number(n);
				stSubOk = true;
			}
		}
		QString startStr = stObj["startTime"].toString();
		QString endStr = stObj["endTime"].toString();
		const bool startOk = startStr.isEmpty() || QDateTime::fromString(startStr, Qt::ISODateWithMs).isValid();
		const bool endOk = endStr.isEmpty() || QDateTime::fromString(endStr, Qt::ISODateWithMs).isValid();
		qint64 durationMs = 0;
		bool durationOk = false;
		if (stObj["durationMs"].isString()) durationMs = stObj["durationMs"].toString().toLongLong(&durationOk);
		else if (stObj["durationMs"].isDouble()) { durationMs = static_cast<qint64>(stObj["durationMs"].toDouble()); durationOk = true; }
		if (!stSubOk || !startOk || !endOk || !durationOk || durationMs < 0) {
			failedSubTaskTimeCount++;
			qWarning() << "Import: skipping invalid subtask_time_record for task" << task.id;
			continue;
		}
		subtaskQuery.bindValue(":task_id", task.id);
		subtaskQuery.bindValue(":subtask_id", stSubId);
		subtaskQuery.bindValue(":started_at", startStr.isEmpty() ? QVariant() : startStr);
		subtaskQuery.bindValue(":completed_at", endStr.isEmpty() ? QVariant() : endStr);
		subtaskQuery.bindValue(":duration_ms", durationMs);
		subtaskQuery.bindValue(":avg_speed_mbps", stObj["avgSpeedMBps"].toDouble());

		if (subtaskQuery.exec()) {
			
			if (!insertedSubtaskTimeIds.contains(stSubId)) {
				insertedSubtaskTimeIds.insert(stSubId);
				subTaskTimeCount++;
			}
		} else {
			failedSubTaskTimeCount++;
			if (failedSubTaskTimeCount <= 10) {
				qWarning() << "Import: INSERT subtask_time_record failed for task" << task.id
					<< "subtask:" << stObj["subTaskId"].toString()
					<< "error:" << subtaskQuery.lastError().text();
			}
		}
	}

	
	
	
	if (actualFileRecordCount > 0 && taskFileRecordsOk == 0 && taskFileRecordsFailed > 0) {
		qWarning() << "Import: All file records failed for task" << task.id
			<< "- rolling back task INSERT (task will be skipped)";
		db.rollback();
		skippedCount++;
		return false;
	}

	
	
	
	
	
	
	const int destCount = task.destinationPaths.size();
	
	
	
	int actualTotalFiles = taskFileRecordsOk;
	
	const int subtaskCopiesRequired = (destCount > 1 && taskFileRecordsOk > 0)
		? subtaskCopiesNeeded.size() : 0;
	const bool copyIncomplete = (subtaskCopiesRequired > 0
		&& successfulSubtaskCopies != subtaskCopiesRequired);
	
	if (taskFileRecordsFailed > 0 || copyIncomplete || actualFileRecordCount > 0) {
		
		QSqlQuery recountQ(db);
		recountQ.prepare("SELECT COUNT(*), "
			"SUM(CASE WHEN status = 3 THEN 1 ELSE 0 END), "
			"SUM(CASE WHEN status = 4 THEN 1 ELSE 0 END), "
			"SUM(CASE WHEN status = 5 THEN 1 ELSE 0 END) "
			"FROM file_records WHERE task_id = ?");
		recountQ.addBindValue(task.id);
		int actualCompleted = 0;
		int actualFailed = 0;
		int actualSkipped = 0;
		if (recountQ.exec() && recountQ.next()) {
			actualTotalFiles = recountQ.value(0).toInt();
			actualCompleted = recountQ.value(1).toInt();
			actualFailed = recountQ.value(2).toInt();
			actualSkipped = recountQ.value(3).toInt();
		} else {
			
			qWarning() << "Import: Failed to recount file records for partially imported task, rolling back:" << task.id
			           << recountQ.lastError().text();
			db.rollback();
			skippedCount++;
			return false;
		}
		QSqlQuery fixQ(db);
		fixQ.prepare("UPDATE tasks SET total_files = ?, success_files = ?, failed_files = ?, "
			"skipped_files = ? WHERE id = ?");
		fixQ.addBindValue(actualTotalFiles);
		fixQ.addBindValue(actualCompleted);
		fixQ.addBindValue(actualFailed);
		fixQ.addBindValue(actualSkipped);
		fixQ.addBindValue(task.id);
		if (!fixQ.exec()) {
			
			
			qWarning() << "Import: Failed to fix counts for partially imported task, rolling back:" << task.id
			           << fixQ.lastError().text();
			db.rollback();
			skippedCount++;
			return false;
			}
			qWarning() << "Import: counts fixed to" << actualTotalFiles
			           << "for partially imported task:" << task.id
			           << "(" << taskFileRecordsFailed << "records failed,"
			           << successfulSubtaskCopies << "of" << subtaskCopiesRequired << "subtask copies ok)";
	}

	if (!db.commit()) {
		qWarning() << "Import: Failed to commit transaction for task:" << task.id
		           << db.lastError().text();
		db.rollback();
		skippedCount++;
		return false;
	}

	importedCount++;
	return true;
}

void MainWindow::onSettings()
{
	
	if (!m_settingsDialog) {
		m_settingsDialog = new SettingsDialog(this);
	}

	
	if (m_notificationService) {
		m_settingsDialog->setNotificationConfig(m_notificationService->config());
	}
	m_settingsDialog->setAppSettings(m_appSettings);

	setDarkWindowBackground(m_settingsDialog);
	QTimer::singleShot(30, m_settingsDialog, [this]() {
		showDarkWindow(m_settingsDialog);
	});
	if (m_settingsDialog->exec() == QDialog::Accepted) {
		
		if (m_notificationService) {
			m_notificationService->setConfig(m_settingsDialog->notificationConfig());

			
			if (m_configPanel) {
				m_configPanel->setEmailEnabled(m_settingsDialog->notificationConfig().hasEmailConfig());
			}
			if (m_listPanel) {
				m_listPanel->setEmailEnabled(m_settingsDialog->notificationConfig().hasEmailConfig());
			}
		}

		
		AppSettings newSettings = m_settingsDialog->appSettings();

		
		bool destCountChanged = (newSettings.defaultDestinationCount != m_appSettings.defaultDestinationCount);
		bool checksumChanged = (newSettings.defaultChecksumAlgorithm != m_appSettings.defaultChecksumAlgorithm);
		bool pageSizeChanged = (newSettings.taskListPageSize != m_appSettings.taskListPageSize ||
			newSettings.fileListPageSize != m_appSettings.fileListPageSize);
		bool archivedTabChanged = (newSettings.showArchivedTab != m_appSettings.showArchivedTab);
		bool queryDaysRangeChanged = (newSettings.taskQueryDaysRange != m_appSettings.taskQueryDaysRange ||
			newSettings.fileQueryDaysRange != m_appSettings.fileQueryDaysRange);

		
		m_appSettings = newSettings;

		
		saveSettings();

		
		if (destCountChanged || checksumChanged || pageSizeChanged || archivedTabChanged) {
			applyAppSettings();
		}

		
		if (m_configPanel) {
			m_configPanel->refreshChecksumAlgorithms();
		}

		
		
		
		if ((queryDaysRangeChanged || pageSizeChanged) && m_statisticsQueryDialog) {
			m_statisticsQueryDialog->shutdown();
			delete m_statisticsQueryDialog;
			m_statisticsQueryDialog = nullptr;
		}
	}
}

void MainWindow::onDiskSpeedTest()
{
	DiskSpeedTestDialog dlg(this);
	setDarkWindowBackground(&dlg);
	QTimer::singleShot(30, &dlg, [this, &dlg]() {
		showDarkWindow(&dlg);
	});
	dlg.exec();
}

void MainWindow::onSystemInfo()
{
	SystemInfoDialog dlg(this);
	setDarkWindowBackground(&dlg);
	QTimer::singleShot(30, &dlg, [this, &dlg]() {
		showDarkWindow(&dlg);
	});
	dlg.exec();
}

void MainWindow::onStatisticsQuery()
{
	
	if (!m_taskRepository || !m_statisticsService) {
		QMessageBox::warning(this, tr("Statistics Unavailable"),
			tr("Statistics and query features are not available because the database is not initialized."));
		return;
	}

	
	if (!m_statisticsQueryDialog) {
		m_statisticsQueryDialog = new StatisticsQueryDialog(
			m_taskRepository,
			m_statisticsService,
			m_appSettings.taskListPageSize,
			m_appSettings.fileListPageSize,
			m_appSettings.defaultLanguage,
			m_appSettings.taskQueryDaysRange,
			m_appSettings.fileQueryDaysRange,
			this);
	}

	setDarkWindowBackground(m_statisticsQueryDialog);
	m_statisticsQueryDialog->show();
	m_statisticsQueryDialog->raise();
	m_statisticsQueryDialog->activateWindow();
	QTimer::singleShot(30, m_statisticsQueryDialog, [this]() {
		showDarkWindow(m_statisticsQueryDialog);
	});
}

bool MainWindow::isDatabaseOperationBlocked() const
{
	
	if (m_taskManager && (m_taskManager->isProcessing() || m_taskManager->getCurrentTask())) {
		return true;
	}
	
	if (m_listPanel && m_listPanel->isAnyBackgroundOperation()) {
		return true;
	}
	
	if (m_isImporting.load() || m_isExporting.load()) {
		return true;
	}
	return false;
}

void MainWindow::updateDatabaseMenuActions()
{
	const bool blocked = isDatabaseOperationBlocked();
	if (m_importTasksAction) m_importTasksAction->setEnabled(!blocked);
	if (m_exportTasksAction) m_exportTasksAction->setEnabled(!blocked);
	if (m_dbManagementAction) m_dbManagementAction->setEnabled(!blocked);
}

bool MainWindow::canOpenDatabaseOperation(const QString& title)
{
	if (isDatabaseOperationBlocked()) {
		
		
		bool hasRunningOrScanning = false;
		bool hasPaused = false;
		if (m_taskManager) {
			const auto tasks = m_taskManager->getTasks();
			for (const auto& t : tasks) {
				if (!t) continue;
				const Task::Status st = t->getStatus();
				if (st == Task::Status::Running || st == Task::Status::Scanning) hasRunningOrScanning = true;
				else if (st == Task::Status::Paused) hasPaused = true;
			}
		}
		QString msg = tr("A task is running. Please open this after the task completes.");
		if (!hasRunningOrScanning && hasPaused) {
			msg = tr("A task is paused and still holds open files. Please resume it to completion or stop/remove it before opening this.");
		} else if (!hasRunningOrScanning && !hasPaused) {
			msg = tr("A background operation or data import/export is in progress. Please open this after it completes.");
		}
		QMessageBox::information(this, title, msg);
		return false;
	}
	return true;
}

void MainWindow::onDbManagement()
{
	
	if (!canOpenDatabaseOperation(tr("Database Management"))) {
		return;
	}

	
	if (DbManagementDialog::isLockedOut()) {
		QMessageBox::critical(this, tr("Access Denied"),
			tr("Too many failed password attempts today. Database management is locked until tomorrow."));
		return;
	}

	if (!m_dbManagementDialog) {
		m_dbManagementDialog = new DbManagementDialog(this);
		
		m_dbManagementDialog->setBackgroundDeleteChecker(
			[this]() { return m_listPanel && m_listPanel->isBackgroundDeleting(); });
		
		
		connect(m_listPanel, &TaskListPanel::databaseChanged, this, [this]() {
			if (m_dbManagementDialog && m_dbManagementDialog->isVisible()) {
				m_dbManagementDialog->refreshShardList();
			}
		});
		
		connect(m_dbManagementDialog, &DbManagementDialog::shardDeleted, this, &MainWindow::onShardDeleted);
	}

	
	m_dbManagementDialog->refreshShardList();

	setDarkWindowBackground(m_dbManagementDialog);
	m_dbManagementDialog->setModal(true);
	m_dbManagementDialog->show();
	m_dbManagementDialog->raise();
	m_dbManagementDialog->activateWindow();
	QTimer::singleShot(30, m_dbManagementDialog, [this]() {
		showDarkWindow(m_dbManagementDialog);
	});
}

void MainWindow::onShardDeleted()
{
	if (!m_taskRepository || !m_taskManager) return;

	
	
	QPointer<MainWindow> safeThis(this);
	QPointer<TaskRepository> repoPtr(m_taskRepository);

	(void)QtConcurrent::run([safeThis, repoPtr]() {
		ShardManager::ThreadDbScope dbScope;
		if (!safeThis || !repoPtr || safeThis->m_shuttingDown.load()) return;

		bool queryOk = false;
		QList<TaskRecord> dbTasks = repoPtr->getAllVisibleTasks(&queryOk);
		if (!queryOk) {
			qWarning() << "MainWindow: Skipping shard-deletion reconciliation because task query was incomplete";
			return;
		}

		
		
		
		QSet<QString> dbTaskIds;
		for (const auto& record : dbTasks) {
			dbTaskIds.insert(record.id);
		}

		QStringList staleTaskIds;
		QStringList stoppedTaskIds;
		if (safeThis->m_taskManager) {
			for (const auto& task : safeThis->m_taskManager->getTasks()) {
				if (!dbTaskIds.contains(task->getId())) {
					Task::Status status = task->getStatus();
					if (status == Task::Status::Running || status == Task::Status::Paused) {
						
						
						
						
						task->requestStopFromWorker();  
						stoppedTaskIds.append(task->getId());
					}
					staleTaskIds.append(task->getId());
				}
			}
		}

		QMetaObject::invokeMethod(safeThis.data(), [safeThis, staleTaskIds, stoppedTaskIds]() {
			if (!safeThis || safeThis->m_shuttingDown.load()) return;
			if (!safeThis->m_taskManager || !safeThis->m_listPanel) return;

			
			
			for (const QString& taskId : stoppedTaskIds) {
				auto task = safeThis->m_taskManager->getTask(taskId);
				if (task) {
					task->stop();
				}
			}

			
			if (safeThis->m_listPanel) safeThis->m_listPanel->setBatchLoading(true);
			for (const QString& taskId : staleTaskIds) {
				safeThis->m_taskManager->removeTask(taskId);
			}
			if (safeThis->m_listPanel) safeThis->m_listPanel->setBatchLoading(false);

			
			
			if (safeThis->m_listPanel) safeThis->m_listPanel->refreshArchiveList();
		}, Qt::QueuedConnection);
	});
}

void MainWindow::onTaskStarting()
{
}

void MainWindow::onAbout()
{
	
	if (!m_aboutDialog) {
		m_aboutDialog = new QDialog(this);
		m_aboutDialog->setWindowTitle(tr("About DataClonePro"));
		m_aboutDialog->setWindowFlags(Qt::Popup | Qt::FramelessWindowHint);
		m_aboutDialog->setMinimumSize(460, 400);

		
		m_aboutDialog->setAutoFillBackground(true);
		QPalette pal = m_aboutDialog->palette();
		pal.setColor(QPalette::Window, QColor(30, 30, 30));
		m_aboutDialog->setPalette(pal);

		QVBoxLayout* layout = new QVBoxLayout(m_aboutDialog);
		layout->setSpacing(15);
		layout->setContentsMargins(30, 30, 30, 30);

		
		QHBoxLayout* titleRow = new QHBoxLayout();
		titleRow->setSpacing(10);
		titleRow->addStretch();

		
		QLabel* logoLabel = new QLabel(m_aboutDialog);
		{
			QSvgRenderer svgRenderer(QString(":/icons/app_icon.svg"));
			if (svgRenderer.isValid()) {
				int logoW = 42;
				int logoH = 30;  
				QPixmap logoPm(logoW, logoH);
				logoPm.fill(Qt::transparent);
				QPainter p(&logoPm);
				p.setRenderHint(QPainter::Antialiasing);
				svgRenderer.render(&p);
				p.end();
				logoLabel->setPixmap(logoPm);
			}
		}
		logoLabel->setFixedSize(42, 30);
		titleRow->addWidget(logoLabel);

		
		QLabel* titleLabel = new QLabel("<h2>DataClonePro</h2>", m_aboutDialog);
		titleLabel->setStyleSheet("color: #cccccc;");
		titleRow->addWidget(titleLabel);

		titleRow->addStretch();
		layout->addLayout(titleRow);

		
		QLabel* versionLabel = new QLabel(tr("Version 1.0.0"), m_aboutDialog);
		versionLabel->setAlignment(Qt::AlignCenter);
		versionLabel->setStyleSheet("color: #969696; font-size: 10pt;");
		layout->addWidget(versionLabel);

		
		QLabel* descLabel = new QLabel(tr("A cross-platform data backup and verification tool."), m_aboutDialog);
		descLabel->setAlignment(Qt::AlignCenter);
		descLabel->setWordWrap(true);
		descLabel->setStyleSheet("color: #cccccc; font-size: 9pt;");
		layout->addWidget(descLabel);

		
		QLabel* copyrightLabel = new QLabel(tr("Copyright © 2026"), m_aboutDialog);
		copyrightLabel->setAlignment(Qt::AlignCenter);
		copyrightLabel->setStyleSheet("color: #969696; font-size: 9pt;");
		layout->addWidget(copyrightLabel);

		
		QWidget* ossContainer = new QWidget(m_aboutDialog);
		QVBoxLayout* ossLayout = new QVBoxLayout(ossContainer);
		ossLayout->setContentsMargins(10, 4, 10, 4);
		ossLayout->setSpacing(2);

		QLabel* ossTitle = new QLabel(tr("Open Source Software Acknowledgments"), m_aboutDialog);
		ossTitle->setAlignment(Qt::AlignCenter);
		ossTitle->setStyleSheet("color: #888888; font-size: 9pt; font-weight: bold;");
		ossLayout->addWidget(ossTitle);

		QStringList ossEntries = {
			tr("<b>Qt %1</b> — Cross-platform UI framework<br><font color='#707070'>License: LGPL v3</font>").arg(qVersion()),
			tr("<b>OpenSSL %1</b> — Cryptography & SSL/TLS toolkit<br><font color='#707070'>License: Apache 2.0</font>").arg(QString::fromLatin1(OpenSSL_version(OPENSSL_VERSION)).section(' ', 1, 1)),
			tr("<b>xxHash %1</b> — Extremely fast hash algorithm<br><font color='#707070'>License: BSD 2-Clause</font>").arg(QString("%1.%2.%3").arg(XXH_VERSION_MAJOR).arg(XXH_VERSION_MINOR).arg(XXH_VERSION_RELEASE)),
			tr("<b>BLAKE3 %1</b> — High-performance cryptographic hash<br><font color='#707070'>License: Apache 2.0 or CC0 1.0</font>").arg(BLAKE3_VERSION_STRING),
			tr("<b>SQLite3 %1</b> — Embedded SQL database engine<br><font color='#707070'>License: Public Domain (Zlib)</font>").arg(SQLITE_VERSION)
		};

		for (const QString& entry : ossEntries) {
			QLabel* entryLabel = new QLabel(entry, m_aboutDialog);
			entryLabel->setTextFormat(Qt::RichText);
			entryLabel->setAlignment(Qt::AlignCenter);
			entryLabel->setStyleSheet("color: #aaaaaa; font-size: 8pt;");
			ossLayout->addWidget(entryLabel);
		}

		layout->addWidget(ossContainer);

		layout->addStretch();

		
		QPushButton* closeButton = new QPushButton(tr("Close"), m_aboutDialog);
		closeButton->setFixedWidth(100);
		connect(closeButton, &QPushButton::clicked, m_aboutDialog, &QDialog::accept);

		QHBoxLayout* buttonLayout = new QHBoxLayout();
		buttonLayout->addStretch();
		buttonLayout->addWidget(closeButton);
		buttonLayout->addStretch();
		layout->addLayout(buttonLayout);

		installDarkBackground(m_aboutDialog);
	}

	setDarkWindowBackground(m_aboutDialog);
	m_aboutDialog->show();
	m_aboutDialog->raise();
	m_aboutDialog->activateWindow();
	QTimer::singleShot(30, m_aboutDialog, [this]() {
		showDarkWindow(m_aboutDialog);
		});
}

void MainWindow::onTaskCreated()
{
	TaskConfig config = m_configPanel->getTaskConfig();
	if (!config.isValid()) {
		m_configPanel->clearAllFieldErrors();
		m_configPanel->validateCreateInputs();
		m_listPanel->addLogEntry(tr("Please fill in all required fields."), TaskListPanel::LogType::Warning);
		return;
	}

	
	if (!m_configPanel->isTaskNameLengthValid()) {
		m_configPanel->truncateTaskName();
		QString msg = tr("Task name too long, auto truncated to 40 characters");
		m_configPanel->setInfoMessage(msg, true);
		m_listPanel->addLogEntry(msg, TaskListPanel::LogType::Warning);
		
		config = m_configPanel->getTaskConfig();
	}

	
	QDialog confirmDlg(this);
	QString dlgTitle = tr("Confirm Create Task");
	if (m_listPanel && m_listPanel->isBackgroundDeleting()) {
		dlgTitle += tr(" (Background deletion in progress, new task will be saved after it completes)");
	}
	confirmDlg.setWindowTitle(dlgTitle);
	confirmDlg.setModal(true);

	
	
	int dlgWidth = 600;  
	if (m_configPanel) {
		
		QWidget* srcEdit = m_configPanel->findChild<QLineEdit*>();
		if (srcEdit) {
			
			dlgWidth = 120 + srcEdit->width();
			if (dlgWidth < 500) dlgWidth = 500;
		}
	}

	QVBoxLayout* dlgLayout = new QVBoxLayout(&confirmDlg);
	dlgLayout->setContentsMargins(20, 20, 20, 16);
	dlgLayout->setSpacing(0);

	
	confirmDlg.setStyleSheet(
		"QDialog { background-color: #2d2d2d; }"
		"QLabel { color: #cccccc; font-size: 10pt; font-weight: bold; }"
		"QLineEdit { background-color: #3c3c3c; color: #ffffff; border: 1px solid #555555; "
		"  border-radius: 3px; padding: 4px 6px; font-size: 10pt; }"
		"QLineEdit:read-only { background-color: #333333; color: #aaaaaa; border: 1px solid #444444; }"
		"QLineEdit#taskNameEdit { color: #e8b86d; font-weight: bold; }"
	);

	
	QFormLayout* formLayout = new QFormLayout();
	formLayout->setHorizontalSpacing(12);
	formLayout->setVerticalSpacing(16);
	formLayout->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
	formLayout->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
	formLayout->setRowWrapPolicy(QFormLayout::DontWrapRows);

	
	QLineEdit* taskNameEdit = new QLineEdit(config.taskName, &confirmDlg);
	taskNameEdit->setObjectName("taskNameEdit");
	
	connect(taskNameEdit, &QLineEdit::textChanged, [taskNameEdit]() {
		const int MAX_WIDTH = 40;
		const QString text = taskNameEdit->text().trimmed();
		int width = 0;
		int truncatePos = -1;
		for (int i = 0; i < text.length(); ++i) {
			width += (text[i].isHighSurrogate() && i + 1 < text.length() && text[i + 1].isLowSurrogate()) ? 4
					: (text[i].isLowSurrogate() && i > 0 && text[i - 1].isHighSurrogate()) ? 0
					: ((text[i].unicode() > 0x7F) ? 2 : 1);
			if (width > MAX_WIDTH) {
				truncatePos = i;
				break;
			}
		}
		if (truncatePos >= 0) {
			taskNameEdit->blockSignals(true);
			taskNameEdit->setText(text.left(truncatePos));
			taskNameEdit->blockSignals(false);
		}
	});
	
	taskNameEdit->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(taskNameEdit, &QWidget::customContextMenuRequested, [taskNameEdit](const QPoint& pos) {
		QMenu* menu = new QMenu(taskNameEdit);
		menu->setAttribute(Qt::WA_DeleteOnClose);
		QAction* undoAct = menu->addAction(tr("Undo"));
		undoAct->setEnabled(taskNameEdit->isUndoAvailable());
		QObject::connect(undoAct, &QAction::triggered, taskNameEdit, &QLineEdit::undo);
		QAction* redoAct = menu->addAction(tr("Redo"));
		redoAct->setEnabled(taskNameEdit->isRedoAvailable());
		QObject::connect(redoAct, &QAction::triggered, taskNameEdit, &QLineEdit::redo);
		menu->addSeparator();
		QAction* copyAct = menu->addAction(tr("Copy"));
		copyAct->setEnabled(taskNameEdit->hasSelectedText());
		QObject::connect(copyAct, &QAction::triggered, taskNameEdit, &QLineEdit::copy);
		QAction* pasteAct = menu->addAction(tr("Paste"));
		pasteAct->setEnabled(!QApplication::clipboard()->text().isEmpty());
		QObject::connect(pasteAct, &QAction::triggered, taskNameEdit, &QLineEdit::paste);
		menu->popup(taskNameEdit->mapToGlobal(pos));
	});
	formLayout->addRow(tr("Task Name:"), taskNameEdit);

	
	auto setupLabelContextMenu = [](QLabel* label) {
		label->setContextMenuPolicy(Qt::CustomContextMenu);
		QObject::connect(label, &QWidget::customContextMenuRequested, [label](const QPoint& pos) {
			QMenu* menu = new QMenu(label);
			menu->setAttribute(Qt::WA_DeleteOnClose);
			QAction* copyAct = menu->addAction(tr("Copy"));
			copyAct->setEnabled(label->hasSelectedText());
			QObject::connect(copyAct, &QAction::triggered, [label]() {
				if (label->hasSelectedText()) {
					QApplication::clipboard()->setText(label->selectedText());
				}
			});
			QAction* copyAllAct = menu->addAction(tr("Copy All"));
			QObject::connect(copyAllAct, &QAction::triggered, [label]() {
				QTextDocument doc;
				doc.setHtml(label->text());
				QApplication::clipboard()->setText(doc.toPlainText());
			});
			menu->popup(label->mapToGlobal(pos));
		});
	};

	
	auto pathLabelStyle = QStringLiteral(
		"QLabel { background-color: #333333; border: 1px solid #444444; "
		"border-radius: 3px; padding: 4px 6px; font-size: 10pt; font-weight: normal; }");

	
	
	static const QStringList driveAccentColors = {
		"#f5a623", "#e06c75", "#61afef", "#c678dd", "#56b6c2", "#98c379", "#d19a66"
	};
	QMap<QString, QString> driveColorMap;
	int nextColorIdx = 0;
	auto assignDriveColor = [&](const QString& path) -> QString {
		QString key;
#ifdef Q_OS_WIN
		QString native = QDir::toNativeSeparators(path);
		if (native.length() >= 2 && native[1] == ':') {
			key = native.left(2).toUpper();
		} else {
			
			QStringList parts = native.split('\\', Qt::SkipEmptyParts);
			if (!parts.isEmpty()) key = parts[0];
		}
#else
		if (path.startsWith("/Volumes/") || path.startsWith("/Volumes\\")) {
			QStringList parts = path.split('/', Qt::SkipEmptyParts);
			if (parts.size() >= 2) key = "/" + parts[0] + "/" + parts[1];
			else key = "/" + parts[0];
		} else {
			QStringList parts = path.split('/', Qt::SkipEmptyParts);
			if (!parts.isEmpty()) key = "/" + parts[0];
		}
#endif
		if (key.isEmpty()) return QString();
		if (!driveColorMap.contains(key)) {
			driveColorMap[key] = driveAccentColors[nextColorIdx % driveAccentColors.size()];
			nextColorIdx++;
		}
		return driveColorMap[key];
	};

	
	assignDriveColor(config.sourcePath);
	for (const auto& dp : config.destinationPaths) {
		assignDriveColor(dp);
	}

	
	auto colorizedPathHtml = [&](const QString& path, const QString& baseColor) -> QString {
		QString native = QDir::toNativeSeparators(path);
		QString driveColor = assignDriveColor(path);
		if (driveColor.isEmpty()) {
			return QString("<span style='color:%1;'>%2</span>")
				.arg(baseColor, native.toHtmlEscaped());
		}
#ifdef Q_OS_WIN
		if (native.length() >= 2 && native[1] == ':') {
			
			QString drivePart = native.left(2);
			QString restPart = native.mid(2);
			return QString("<span style='color:%1; font-weight:bold;'>%2</span>"
						   "<span style='color:%1;'>%3</span>")
				.arg(baseColor, drivePart.toHtmlEscaped(), restPart.toHtmlEscaped());
		} else {
			
			int sep = native.indexOf('\\', native.startsWith("\\\\") ? 2 : 0);
			QString topDir = (sep > 0) ? native.left(sep) : native;
			QString restPart = (sep > 0) ? native.mid(sep) : QString();
			return QString("<span style='color:%1; font-weight:bold;'>%2</span>"
						   "<span style='color:%1;'>%3</span>")
				.arg(baseColor, topDir.toHtmlEscaped(), restPart.toHtmlEscaped());
		}
#else
		QString key;
		if (path.startsWith("/Volumes/")) {
			QStringList parts = path.split('/', Qt::SkipEmptyParts);
			if (parts.size() >= 2) key = "/" + parts[0] + "/" + parts[1];
			else key = "/" + parts[0];
		} else {
			QStringList parts = path.split('/', Qt::SkipEmptyParts);
			if (!parts.isEmpty()) key = "/" + parts[0];
		}
		if (!key.isEmpty() && native.startsWith(key)) {
			QString restPart = native.mid(key.length());
			return QString("<span style='color:%1; font-weight:bold;'>%2</span>"
						   "<span style='color:%1;'>%3</span>")
				.arg(baseColor, key.toHtmlEscaped(), restPart.toHtmlEscaped());
		}
		return QString("<span style='color:%1;'>%2</span>")
			.arg(baseColor, native.toHtmlEscaped());
#endif
	};

	
	const QString sourceBaseColor = "#d4956a";

	
	int pathAvailWidth = dlgWidth - 220;
	if (pathAvailWidth < 200) pathAvailWidth = 200;

	
	
	
	QFont pathFont = confirmDlg.font();
	pathFont.setPointSize(10);
	QFontMetrics pathFm(pathFont);

	
	QLineEdit* sourceEdit = new QLineEdit(&confirmDlg);
	sourceEdit->setReadOnly(true);
	sourceEdit->setStyleSheet(
		QStringLiteral("QLineEdit { background-color: #333333; color: %1; border: 1px solid #444444; "
					   "border-radius: 3px; padding: 4px 6px; font-size: 10pt; }"
					   "QLineEdit:read-only { selection-background-color: #7c4dff; }")
			.arg(sourceBaseColor));
	sourceEdit->setText(elidePathMiddleWithBackslashDotDot(config.sourcePath, pathFm, pathAvailWidth));
	sourceEdit->setCursorPosition(0);
	sourceEdit->setToolTip(QDir::toNativeSeparators(config.sourcePath));
	formLayout->addRow(tr("Source Path:"), sourceEdit);

	
	static const QStringList destColors = { "#7eb8da", "#82c4b5", "#8fafd4" };
	for (int i = 0; i < config.destinationPaths.size(); ++i) {
		QString thisDestColor = destColors[i % destColors.size()];
		QLineEdit* destEdit = new QLineEdit(&confirmDlg);
		destEdit->setReadOnly(true);
		destEdit->setStyleSheet(
			QStringLiteral("QLineEdit { background-color: #333333; color: %1; border: 1px solid #444444; "
						   "border-radius: 3px; padding: 4px 6px; font-size: 10pt; }"
						   "QLineEdit:read-only { selection-background-color: #7c4dff; }")
					.arg(thisDestColor));
		destEdit->setText(elidePathMiddleWithBackslashDotDot(config.destinationPaths[i], pathFm, pathAvailWidth));
		destEdit->setCursorPosition(0);
		destEdit->setToolTip(QDir::toNativeSeparators(config.destinationPaths[i]));
		QString label = (config.destinationPaths.size() > 1)
			? tr("Destination Path %1:").arg(i + 1)
			: tr("Destination Path:");
		formLayout->addRow(label, destEdit);
	}

	dlgLayout->addLayout(formLayout);
	dlgLayout->addSpacing(4);

	
	auto getAlgoDisplayName = [](ChecksumAlgorithm algo) -> QString {
		switch (algo) {
		case ChecksumAlgorithm::MD5:      return QStringLiteral("MD5");
		case ChecksumAlgorithm::XXH64:   return QStringLiteral("XXH64");
		case ChecksumAlgorithm::XXH3:     return QStringLiteral("XXH3");
		case ChecksumAlgorithm::XXH128:   return QStringLiteral("XXH128");
		case ChecksumAlgorithm::BLAKE3:   return QStringLiteral("BLAKE3");
		case ChecksumAlgorithm::SHA256:   return QStringLiteral("SHA256");
		case ChecksumAlgorithm::FileSize: return QStringLiteral("FileSize");
		}
		return tr("Unknown");
	};
	QString algoName = getAlgoDisplayName(config.checksumAlgorithm);

	QHBoxLayout* infoRowLayout = new QHBoxLayout();
	infoRowLayout->setContentsMargins(0, 0, 0, 0);
	infoRowLayout->setSpacing(0);

	QString infoStyle = "QLabel { color: #909090; font-size: 9pt; font-weight: bold; border: none; background: transparent; }";

	QLabel* algoInfoLabel = new QLabel(algoName, &confirmDlg);
	algoInfoLabel->setStyleSheet(infoStyle);
	infoRowLayout->addWidget(algoInfoLabel);

	infoRowLayout->addStretch();

	QString skipText = config.skipIdenticalFiles ? tr("Skip Same") : tr("Overwrite Same");
	QLabel* skipLabel = new QLabel(skipText, &confirmDlg);
	skipLabel->setStyleSheet(infoStyle);
	infoRowLayout->addWidget(skipLabel);

	if (config.destinationPaths.size() > 1) {
		infoRowLayout->addStretch();
		QString parallelText = config.parallelCopy ? tr("Simultaneous") : tr("Sequential");
		QLabel* parallelLabel = new QLabel(parallelText, &confirmDlg);
		parallelLabel->setStyleSheet(infoStyle);
		infoRowLayout->addWidget(parallelLabel);
	}

	infoRowLayout->addStretch();
	bool recordDetails = m_appSettings.recordFileDetails;
	class CircleDot : public QWidget {
	public:
		CircleDot(bool filled, QWidget* parent = nullptr) : QWidget(parent), m_filled(filled) {
			setFixedSize(10, 10);
			setAttribute(Qt::WA_TranslucentBackground);
		}
	protected:
		void paintEvent(QPaintEvent*) override {
			QPainter p(this);
			p.setRenderHint(QPainter::Antialiasing);
			if (m_filled) {
				p.setBrush(QColor("#e8a855"));
				p.setPen(Qt::NoPen);
			} else {
				p.setBrush(Qt::NoBrush);
				p.setPen(QPen(QColor("#e0e0e0"), 1));
			}
			p.drawEllipse(1, 1, 8, 8);
		}
	private:
		bool m_filled;
	};
	CircleDot* dot = new CircleDot(recordDetails, &confirmDlg);
	infoRowLayout->addWidget(dot);
	infoRowLayout->addSpacing(dot->fontMetrics().horizontalAdvance(QLatin1Char('M')));
	QString detailText = recordDetails ? tr("Record") : tr("No Record");
	QLabel* detailLabel = new QLabel(detailText, &confirmDlg);
	detailLabel->setStyleSheet(infoStyle);
	infoRowLayout->addWidget(detailLabel);

	formLayout->addRow(QString(), infoRowLayout);

	
	QHBoxLayout* btnLayout = new QHBoxLayout();
	QPushButton* okBtn = new QPushButton(tr("OK"), &confirmDlg);
	okBtn->setDefault(true);
	okBtn->setStyleSheet(
		"QPushButton { background-color: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #7c4dff, stop:1 #9c6cff); "
		"  color: #ffffff; font-weight: bold; border: none; "
		"  border-radius: 4px; padding: 7px 14px; font-size: 9pt; }"
		"QPushButton:hover { background-color: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #9575ff, stop:1 #b08cff); }"
		"QPushButton:pressed { background-color: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #6a3de8, stop:1 #8a5df8); }"
	);
	QPushButton* cancelBtn = new QPushButton(tr("Cancel"), &confirmDlg);
	cancelBtn->setStyleSheet(
		"QPushButton { background-color: #3c3c3c; color: #cccccc; border: 1px solid #555555; "
		"  border-radius: 4px; padding: 6px 24px; font-size: 10pt; }"
		"QPushButton:hover { background-color: #4a4a4a; }"
	);
	int btnWidth = qMax(okBtn->sizeHint().width(), cancelBtn->sizeHint().width());
	okBtn->setFixedWidth(btnWidth);
	cancelBtn->setFixedWidth(btnWidth);
	connect(okBtn, &QPushButton::clicked, [&confirmDlg, taskNameEdit]() {
		QString name = taskNameEdit->text().trimmed();
		bool valid = true;
		if (name.isEmpty()) {
			valid = false;
		} else {
			const int MAX_WIDTH = 40;
			int width = 0;
			for (int i = 0; i < name.length(); ++i) {
				width += (name[i].unicode() > 0x7F) ? 2 : 1;
			}
			if (width > MAX_WIDTH) {
				valid = false;
			}
			for (const QChar ch : name) {
				const ushort code = ch.unicode();
				if (code == 0 || (code < 0x20 && code != 0x09)) {
					valid = false;
					break;
				}
			}
		}
		if (valid) {
			confirmDlg.accept();
		} else {
			taskNameEdit->setStyleSheet(
				"QLineEdit { background-color: #3c3c3c; color: #ffffff; border: 1px solid #f14c4c; "
				"  border-radius: 3px; padding: 4px 6px; font-size: 10pt; }");
		}
	});
	connect(taskNameEdit, &QLineEdit::textChanged, [taskNameEdit]() {
		taskNameEdit->setStyleSheet(
			"QLineEdit { background-color: #3c3c3c; color: #ffffff; border: 1px solid #555555; "
			"  border-radius: 3px; padding: 4px 6px; font-size: 10pt; }"
			"QLineEdit#taskNameEdit { color: #e8b86d; font-weight: bold; }");
	});
	connect(cancelBtn, &QPushButton::clicked, &confirmDlg, &QDialog::reject);
	btnLayout->addWidget(okBtn);
	btnLayout->addStretch();
	btnLayout->addWidget(cancelBtn);
	dlgLayout->addLayout(btnLayout);

	
	confirmDlg.setMinimumWidth(dlgWidth);
	confirmDlg.adjustSize();
	
	int minHeight = confirmDlg.height();
	if (minHeight < 280) minHeight = 280;
	confirmDlg.setFixedSize(dlgWidth, minHeight);

	if (confirmDlg.exec() != QDialog::Accepted) {
		return;
	}

	
	QString newTaskName = taskNameEdit->text().trimmed();
	if (!newTaskName.isEmpty()) {
		config.taskName = newTaskName;
		m_configPanel->setTaskConfig(config);
	}

	auto task = std::make_shared<Task>(config);
	task->setHasFileDetails(m_appSettings.recordFileDetails);
	m_taskManager->addTask(task);

	m_listPanel->addLogEntry(tr("Task '%1' added to queue.").arg(config.taskName), TaskListPanel::LogType::Info);

	
	QStringList destPaths = config.destinationPaths;
	QString sourcePath = config.sourcePath;
	QString destLabelSingle = tr("Destination");
	QString destLabelMulti = tr("Destination %1");
	QPointer<MainWindow> self = this;
	(void)QtConcurrent::run([self, sourcePath, destPaths, destLabelSingle, destLabelMulti]() {
		if (!self || self->m_shuttingDown.load()) return;
		qint64 sourceSize = DiskUtils::calculateDirectorySize(sourcePath);
		if (sourceSize <= 0) return;

		const qint64 MIN_FREE_SPACE = 1024LL * 1024 * 1024; 
		QStringList insufficientDests;

		for (int i = 0; i < destPaths.size(); ++i) {
			qint64 availableSpace = DiskUtils::getAvailableSpace(destPaths[i]);
			if (availableSpace >= 0 && (availableSpace - sourceSize) < MIN_FREE_SPACE) {
				if (destPaths.size() > 1) {
					insufficientDests.append(destLabelMulti.arg(i + 1));
				}
				else {
					insufficientDests.append(destLabelSingle);
				}
			}
		}

		if (!insufficientDests.isEmpty()) {
			QString sizeStr = QString::number(sourceSize / (1024.0 * 1024 * 1024), 'f', 2) + " GB";
			if (!self || self->m_shuttingDown.load()) return;
			QMetaObject::invokeMethod(self, [self, insufficientDests, sizeStr]() {
				if (!self) return;
				if (self->m_listPanel) self->m_listPanel->addLogEntry(
				MainWindow::tr("Warning: Insufficient disk space: %1 (Source: %2, need at least 1GB free after copy)")
				.arg(insufficientDests.join(", "))
				.arg(sizeStr),
				TaskListPanel::LogType::Warning);
				}, Qt::QueuedConnection);
		}
		});
}

void MainWindow::setupUI()
{
	

	
	{
		QIcon appIcon;
		QSvgRenderer svgRenderer(QString(":/icons/app_icon.svg"));
		if (svgRenderer.isValid()) {
			for (int size : {16, 20, 24, 32, 48, 64, 128, 256}) {
				QPixmap pm(size, size);
				pm.fill(Qt::transparent);
				QPainter p(&pm);
				p.setRenderHint(QPainter::Antialiasing);
				
				qreal svgRatio = 376.0 / 264.0;  
				int renderW = size;
				int renderH = qRound(size / svgRatio);
				int offsetY = (size - renderH) / 2;
				svgRenderer.render(&p, QRectF(0, offsetY, renderW, renderH));
				p.end();
				appIcon.addPixmap(pm);
			}
		}
		setWindowIcon(appIcon);
	}

	QWidget* centralWidget = new QWidget(this);
	setCentralWidget(centralWidget);

	QVBoxLayout* mainLayout = new QVBoxLayout(centralWidget);
	mainLayout->setContentsMargins(0, 0, 0, 0);
	mainLayout->setSpacing(0);

	
	
	m_configPanel = new TaskConfigPanel(this);
	m_configPanel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
	m_configPanel->setTaskManager(m_taskManager);  
	mainLayout->addWidget(m_configPanel);

	
	m_separator = new AnimatedSeparator(this);
	mainLayout->addWidget(m_separator);

	
	
	m_listPanel = new TaskListPanel(m_taskManager, this);
	m_listPanel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	mainLayout->addWidget(m_listPanel, 1);  

	
	statusBar()->showMessage(tr("Ready"));

	
	
#ifdef Q_OS_MAC
	m_macDeviceMonitor = new MacOSDeviceMonitor(this);
	connect(m_macDeviceMonitor, &MacOSDeviceMonitor::deviceMounted,
		this, [this](const QString& path, const DeviceInfo& info) {
			if (m_configPanel) m_configPanel->onDeviceMountedMac(path, info);
		});
	connect(m_macDeviceMonitor, &MacOSDeviceMonitor::deviceUnmounted,
		this, [this](const QString& path) {
			if (m_configPanel) m_configPanel->onDeviceUnmountedMac(path);
			handleDriveRemoved(path);
		});
	m_macDeviceMonitor->startMonitoring();
	
	if (m_configPanel) m_configPanel->setDeviceMonitor(m_macDeviceMonitor);


	
	m_volumePollTimer = new QTimer(this);
	m_volumePollTimer->setInterval(5000);
	connect(m_volumePollTimer, &QTimer::timeout, this, &MainWindow::pollMacVolumes);
	m_volumePollTimer->start();
#endif

	
	NotificationConfig notifyConfig;
	m_notificationService = new NotificationService(notifyConfig, this);
}

void MainWindow::setupMenuBar()
{
	
	QMenu* fileMenu = menuBar()->addMenu(tr("&File"));

	QAction* saveTaskAction = fileMenu->addAction(tr("&Save Tasks"));
	connect(saveTaskAction, &QAction::triggered, this, &MainWindow::onSaveTasks);

	fileMenu->addSeparator();

	m_importTasksAction = fileMenu->addAction(tr("&Import Tasks..."));
	connect(m_importTasksAction, &QAction::triggered, this, &MainWindow::onImportTasks);

	m_exportTasksAction = fileMenu->addAction(tr("&Export Tasks..."));
	connect(m_exportTasksAction, &QAction::triggered, this, &MainWindow::onExportTasks);

	fileMenu->addSeparator();

	m_dbManagementAction = fileMenu->addAction(tr("&Database Management..."));
	connect(m_dbManagementAction, &QAction::triggered, this, &MainWindow::onDbManagement);

	
	updateDatabaseMenuActions();
	connect(fileMenu, &QMenu::aboutToShow, this, &MainWindow::updateDatabaseMenuActions);

	fileMenu->addSeparator();

	QAction* exitAction = fileMenu->addAction(tr("E&xit"));
	connect(exitAction, &QAction::triggered, this, &QMainWindow::close);

	
	QMenu* toolsMenu = menuBar()->addMenu(tr("&Tools"));

	QAction* systemInfoAction = toolsMenu->addAction(tr("System &Information"));
	connect(systemInfoAction, &QAction::triggered, this, &MainWindow::onSystemInfo);

	QAction* speedTestAction = toolsMenu->addAction(tr("&Disk Speed Test"));
	connect(speedTestAction, &QAction::triggered, this, &MainWindow::onDiskSpeedTest);

	toolsMenu->addSeparator();

	QAction* statisticsAction = toolsMenu->addAction(tr("Statistics && &Query"));
	connect(statisticsAction, &QAction::triggered, this, &MainWindow::onStatisticsQuery);

	toolsMenu->addSeparator();

	QAction* settingsAction = toolsMenu->addAction(tr("&Settings"));
	connect(settingsAction, &QAction::triggered, this, &MainWindow::onSettings);

	
	QMenu* helpMenu = menuBar()->addMenu(tr("&Help"));

	QAction* logViewAction = helpMenu->addAction(tr("&Information Log"));
	connect(logViewAction, &QAction::triggered, this, [this]() {
		m_logViewDialog->show();
		m_logViewDialog->raise();
		m_logViewDialog->activateWindow();
	});

	QAction* aboutAction = helpMenu->addAction(tr("&About"));
	connect(aboutAction, &QAction::triggered, this, &MainWindow::onAbout);
}

void MainWindow::setupConnections()
{
	connect(m_notificationService, &NotificationService::notificationFailed,
		this, [this](const QString& type, const QString& error) {
			if (type == QStringLiteral("email") && m_listPanel) {
				m_listPanel->addLogEntry(
					tr("Email notification failed: %1").arg(error),
					TaskListPanel::LogType::Error);
			}
		});

	
	connect(m_configPanel, &TaskConfigPanel::createTaskRequested,
		this, &MainWindow::onTaskCreated);

	
	
	connect(m_configPanel, &TaskConfigPanel::warningMessageChanged,
		this, [this](const QString& message) {
			if (!message.isEmpty() && m_listPanel) {
				m_listPanel->addLogEntry(message, TaskListPanel::LogType::Warning);
			}
		});

	
	connect(m_taskManager, &TaskManager::taskDatabaseError,
		this, [this](const QString& taskId, const QString& errorMsg) {
			Q_UNUSED(taskId)
			if (m_listPanel) {
				m_listPanel->addLogEntry(
					tr("Database save error: %1").arg(errorMsg),
					TaskListPanel::LogType::Error);
			}
		});

	connect(m_taskManager, &TaskManager::mhlSkippedDueToIncompatibleAlgorithm,
		this, [this](const QString& algorithmName) {
			if (m_listPanel) {
				m_listPanel->addLogEntry(
					tr("MHL report skipped: %1 algorithm is not supported by ASC MHL v2.0 standard. "
					   "Use XXH128, XXH3, XXH64, or MD5 for MHL compatibility.")
					.arg(algorithmName),
					TaskListPanel::LogType::Warning);
			}
		});

	
	
	connect(m_taskManager, &TaskManager::taskErrorOccurred,
		this, [this](const QString& taskId, const QString& errorMsg) {
			
			
			if (m_taskManager) {
				const auto task = m_taskManager->getTask(taskId);
				if (task && task->lastErrorKind() == Task::ErrorKind::Scan) {
					return;
				}
			}
			if (m_listPanel) {
				m_listPanel->addLogEntry(
					tr("Report generation failed for task %1: %2").arg(taskId, errorMsg),
					TaskListPanel::LogType::Error);
			}
			if (m_configPanel) {
				m_configPanel->setInfoMessage(tr("Report generation failed: %1").arg(errorMsg), true);
			}
		});

	
	
	connect(m_taskManager, &TaskManager::taskStopTimedOut,
		this, [this](const QString& taskId) {
			const QString message = tr("Task %1 did not stop in time: a copy or scan worker is still running. The drive may still be in use.").arg(taskId);
			if (m_listPanel) {
				m_listPanel->addLogEntry(message, TaskListPanel::LogType::Error);
			}
			if (m_configPanel) {
				m_configPanel->setInfoMessage(message, true);
			}
		});

	connect(m_taskManager, &TaskManager::taskCompleted,
		this, [this](const QString& taskId, bool success) {
			auto task = m_taskManager->getTask(taskId);
			if (task) {
				if (m_notificationService && task->getConfig().enableNotification) {
					m_notificationService->notifyTaskCompleted(task->getName(), success);
				}

				
				if (success) {
				if (m_listPanel) {
					m_listPanel->addLogEntry(tr("Task '%1' completed successfully.").arg(task->getName()), TaskListPanel::LogType::Info);
				}

				
				if (m_taskRepository) {
					TaskRecord dbRecord = m_taskRepository->getTaskById(taskId);
					if (dbRecord.isValid()) {
						if (m_listPanel) {
							m_listPanel->addLogEntry(
								tr("Task '%1' saved to database (files: %2, size: %3 bytes)")
								.arg(task->getName())
								.arg(dbRecord.totalFiles)
								.arg(dbRecord.copiedBytes),
								TaskListPanel::LogType::Info);
						}
					} else {
						if (m_listPanel) {
							m_listPanel->addLogEntry(
								tr("WARNING: Task '%1' NOT found in database after completion")
								.arg(task->getName()),
								TaskListPanel::LogType::Error);
						}
					}
				}
				}
				else {
				if (m_listPanel) {
					m_listPanel->addLogEntry(tr("Task '%1' failed or was interrupted.").arg(task->getName()), TaskListPanel::LogType::Error);
				}
			}
			}
		});

	
	connect(m_listPanel, &TaskListPanel::taskStarting,
		this, &MainWindow::onTaskStarting);

	
	connect(m_listPanel, &TaskListPanel::taskSelected,
		this, [this](const QString& taskId) {
			auto task = m_taskManager->getTask(taskId);
			if (task && m_configPanel) {
				m_configPanel->setTaskConfig(task->getConfig());
			} else if (m_configPanel) {
				
				m_configPanel->clearForm();
				m_configPanel->applyDefaultSettings(m_appSettings);
			}
		});

	
	connect(m_listPanel, &TaskListPanel::taskRemovedByUser,
		this, [this](const QString& taskName) {
			m_listPanel->addLogEntry(tr("Task '%1' has been removed.").arg(taskName), TaskListPanel::LogType::Info);
		});

	
	connect(m_listPanel, &TaskListPanel::exportRequested,
		this, &MainWindow::onExportTasks);

	
	connect(m_listPanel, &TaskListPanel::rollbackCompletedForExit,
		this, [this]() { proceedWithShutdown(true); });

	
	connect(m_listPanel, &TaskListPanel::infoMessageRequested,
		this, [this](const QString& message, bool isWarning) {
			if (m_configPanel) {
				m_configPanel->setInfoMessage(message, isWarning);
			}
		});

	
	
	
	connect(m_listPanel, &TaskListPanel::databaseChanged, this, [this]() {
		if (m_statisticsQueryDialog) {
			m_statisticsQueryDialog->invalidateCacheAndRefresh();
		}
	});

	
	
	connect(m_taskManager, &TaskManager::taskAdded, this, [this](const QString&) {
		if (m_statisticsQueryDialog) {
			m_statisticsQueryDialog->invalidateCacheAndRefresh();
		}
	});

	
	
	
	connect(m_taskManager, &TaskManager::taskResultSaved, this, [this](const QString&) {
		if (m_statisticsQueryDialog && m_statisticsQueryDialog->isVisible()) {
			m_statisticsQueryDialog->reloadSelectionListKeepingSelection();
		}
	});

	
	connect(m_taskManager, &TaskManager::taskStarted,
		this, [this](const QString&) { m_separator->setAnimating(true); });
	connect(m_taskManager, &TaskManager::taskCompleted,
		this, [this](const QString&, bool) {
			
			if (!m_taskManager->getCurrentTask())
				m_separator->setAnimating(false);
		});
	connect(m_taskManager, &TaskManager::taskStatusChanged,
		this, [this](const QString&, Task::Status status) {
			if (status == Task::Status::Paused || status == Task::Status::Failed ||
				status == Task::Status::Completed) {
				if (!m_taskManager->getCurrentTask())
					m_separator->setAnimating(false);
			}
		});

	
	connect(m_taskManager, &TaskManager::taskStarted, this, &MainWindow::updateDatabaseMenuActions);
	connect(m_taskManager, &TaskManager::taskCompleted, this, &MainWindow::updateDatabaseMenuActions);
	connect(m_taskManager, &TaskManager::taskStatusChanged, this,
		[this](const QString&, Task::Status) { updateDatabaseMenuActions(); });
	connect(m_listPanel, &TaskListPanel::backgroundOperationStateChanged,
		this, &MainWindow::updateDatabaseMenuActions);

	
	connect(m_taskManager, &TaskManager::allTasksCompleted, this, [this]() {
		
		
		if (m_shuttingDown.load()) return;
		ShardManager::instance().vacuumPendingShards();
	});
}

void MainWindow::loadSettings()
{
	
	DatabaseManager& db = DatabaseManager::instance();

	m_appSettings.defaultDestinationCount = db.loadSettingInt("app/defaultDestinationCount", 2);
	m_appSettings.defaultChecksumAlgorithm = safeChecksumAlgorithm(
		db.loadSettingInt("app/defaultChecksumAlgorithm", static_cast<int>(ChecksumAlgorithm::XXH64)));
	m_appSettings.taskListPageSize = db.loadSettingInt("app/taskListPageSize", 20);
	m_appSettings.fileListPageSize = db.loadSettingInt("app/fileListPageSize", 100);
	m_appSettings.defaultLanguage = db.loadSetting("app/defaultLanguage", "");
	if (m_appSettings.defaultLanguage.isEmpty()) {
		QString localeName = QLocale::system().name();
		m_appSettings.defaultLanguage = (localeName.startsWith("zh_CN") || localeName.startsWith("zh_Hans")) ? "zh" : "en";
#ifdef Q_OS_MAC
		CFArrayRef langs = CFLocaleCopyPreferredLanguages();
		if (langs) {
			if (CFArrayGetCount(langs) > 0) {
				CFStringRef firstLang = static_cast<CFStringRef>(CFArrayGetValueAtIndex(langs, 0));
				char buffer[64] = {0};
				if (CFStringGetCString(firstLang, buffer, sizeof(buffer), kCFStringEncodingUTF8)) {
					QString langStr = QString::fromUtf8(buffer);
					if (langStr.startsWith("zh-Hans") || langStr.startsWith("zh_CN"))
						m_appSettings.defaultLanguage = "zh";
				}
			}
			CFRelease(langs);
		}
#endif
		db.saveSetting("app/defaultLanguage", m_appSettings.defaultLanguage);
	}
	m_appSettings.showArchivedTab = db.loadSettingInt("app/showArchivedTab", 1) != 0;
	m_appSettings.taskQueryDaysRange = db.loadSettingInt("app/taskQueryDaysRange", 30);
	m_appSettings.fileQueryDaysRange = db.loadSettingInt("app/fileQueryDaysRange", 30);
	m_appSettings.recordFileDetails = db.loadSettingInt("app/recordFileDetails", 1) != 0;

	
	NotificationConfig notifyConfig;
	notifyConfig.emailEnabled = db.loadSettingInt("notification/emailEnabled", 0) != 0;
	notifyConfig.smtpServer = db.loadSetting("notification/smtpServer", "");
	notifyConfig.smtpPort = db.loadSettingInt("notification/smtpPort", 587);
	notifyConfig.emailUsername = db.loadSetting("notification/emailUsername", "");
	notifyConfig.emailPassword = SecureStorage::instance().retrievePassword("DataClonePro_SMTP", notifyConfig.emailUsername);
	m_smtpPasswordReadFailed = SecureStorage::instance().lastRetrieveFailed();
	notifyConfig.recipientEmail = db.loadSetting("notification/recipientEmail", "");

	
	if (!m_notificationService) {
		m_notificationService = new NotificationService(notifyConfig, this);
	}
	else {
		m_notificationService->setConfig(notifyConfig);
	}

	
	applyAppSettings();
}

void MainWindow::applyAppSettings()
{
	
	if (m_configPanel) {
		m_configPanel->refreshChecksumAlgorithms();
		m_configPanel->applyDefaultSettings(m_appSettings);

		
		if (m_notificationService) {
			m_configPanel->setEmailEnabled(m_notificationService->config().hasEmailConfig());
		}
	}

	
	if (m_listPanel) {
		m_listPanel->setTasksPerPage(m_appSettings.taskListPageSize);
		m_listPanel->setFileListPageSize(m_appSettings.fileListPageSize);
		m_listPanel->setArchivedTabVisible(m_appSettings.showArchivedTab);
		if (m_notificationService) {
			m_listPanel->setEmailEnabled(m_notificationService->config().hasEmailConfig());
		}
	}

}

void MainWindow::saveSettings()
{
	
	DatabaseManager& db = DatabaseManager::instance();
	db.saveSettingBlob("mainwindow/geometry", saveGeometry());
	db.saveSettingBlob("mainwindow/state", saveState());

	
	db.saveSettingInt("app/defaultDestinationCount", m_appSettings.defaultDestinationCount);
	db.saveSettingInt("app/defaultChecksumAlgorithm", static_cast<int>(m_appSettings.defaultChecksumAlgorithm));
	db.saveSettingInt("app/taskListPageSize", m_appSettings.taskListPageSize);
	db.saveSettingInt("app/fileListPageSize", m_appSettings.fileListPageSize);
	db.saveSetting("app/defaultLanguage", m_appSettings.defaultLanguage);
	db.saveSettingInt("app/showArchivedTab", m_appSettings.showArchivedTab ? 1 : 0);
	db.saveSettingInt("app/taskQueryDaysRange", m_appSettings.taskQueryDaysRange);
	db.saveSettingInt("app/fileQueryDaysRange", m_appSettings.fileQueryDaysRange);
	db.saveSettingInt("app/recordFileDetails", m_appSettings.recordFileDetails ? 1 : 0);

	
	if (m_notificationService) {
		NotificationConfig notifyConfig = m_notificationService->config();
		db.saveSettingInt("notification/emailEnabled", notifyConfig.emailEnabled ? 1 : 0);
		db.saveSetting("notification/smtpServer", notifyConfig.smtpServer);
		db.saveSettingInt("notification/smtpPort", notifyConfig.smtpPort);

		QString oldUsername = db.loadSetting("notification/emailUsername", "");
		const bool usernameChanged = !oldUsername.isEmpty() && oldUsername != notifyConfig.emailUsername;
		
		
		const bool usernameCleared = usernameChanged && notifyConfig.emailUsername.isEmpty();
		bool passwordStored = false;
		if (usernameCleared) {
			if (SecureStorage::instance().deletePassword("DataClonePro_SMTP", oldUsername)) {
				passwordStored = true;
				m_smtpPasswordReadFailed = false;
			} else {
				qWarning() << "MainWindow: Failed to delete cleared SMTP credential:"
				           << SecureStorage::instance().lastError();
			}
		} else if (notifyConfig.emailPassword.isEmpty() && m_smtpPasswordReadFailed) {
			
			
			if (usernameChanged) {
				QString oldPassword = SecureStorage::instance().retrievePassword("DataClonePro_SMTP", oldUsername);
				if (!oldPassword.isEmpty()) {
					passwordStored = SecureStorage::instance().storePassword(
						"DataClonePro_SMTP", notifyConfig.emailUsername, oldPassword);
				}
			}
			qWarning() << "MainWindow: Skip saving SMTP password because reading it failed:"
			           << SecureStorage::instance().lastError();
		} else {
			passwordStored = SecureStorage::instance().storePassword(
				"DataClonePro_SMTP", notifyConfig.emailUsername, notifyConfig.emailPassword);
			m_smtpPasswordReadFailed = false;
		}
		bool usernameSaved = true;
		if (usernameChanged && !passwordStored) {
			
			qWarning() << "MainWindow: SMTP credential migration failed; keeping old username:"
			           << SecureStorage::instance().lastError();
			db.saveSetting("notification/emailUsername", oldUsername);
		} else {
			usernameSaved = db.saveSetting("notification/emailUsername", notifyConfig.emailUsername);
		}
		
		
		if (passwordStored && usernameChanged && usernameSaved && !usernameCleared) {
			if (!SecureStorage::instance().deletePassword("DataClonePro_SMTP", oldUsername)) {
				qWarning() << "MainWindow: Failed to delete old SMTP credential after migration:"
				           << SecureStorage::instance().lastError();
			}
		}
		db.saveSetting("notification/recipientEmail", notifyConfig.recipientEmail);
	}
}

void MainWindow::initializeWindowGeometry()
{
	
	
	DatabaseManager& db = DatabaseManager::instance();
	QByteArray savedGeometry = db.loadSettingBlob("mainwindow/geometry");

	if (savedGeometry.isEmpty() || !validateSavedGeometry(savedGeometry)) {
		
		showMaximized();
	}
	else {
		
		restoreGeometry(savedGeometry);
		restoreState(db.loadSettingBlob("mainwindow/state"));

		
		ensureWindowVisible();
	}
}

bool MainWindow::validateSavedGeometry(const QByteArray& geometry)
{
	
	
	
	if (geometry.isEmpty()) {
		return false;
	}

	
	QRect savedRect = this->geometry();
	restoreGeometry(geometry);
	QRect restoredRect = this->geometry();

	
	bool valid = (restoredRect.width() >= 1920 && restoredRect.height() >= 1080);

	
	setGeometry(savedRect);

	return valid;
}

void MainWindow::ensureWindowVisible()
{
	
	
	QScreen* screen = QGuiApplication::primaryScreen();
	if (!screen) return;

	QRect screenGeometry = screen->availableGeometry();
	QRect windowGeometry = geometry();

	
	if (!screenGeometry.contains(windowGeometry.topLeft())) {
		
		int newX = qBound(screenGeometry.left(),
			windowGeometry.x(),
			screenGeometry.right() - windowGeometry.width());
		int newY = qBound(screenGeometry.top(),
			windowGeometry.y(),
			screenGeometry.bottom() - windowGeometry.height());
		move(newX, newY);
	}

	
	QRect availGeom = QGuiApplication::primaryScreen()->availableGeometry();
	int maxWidth = static_cast<int>(availGeom.width() * 0.9);
	int maxHeight = static_cast<int>(availGeom.height() * 0.9);
	if (windowGeometry.width() > maxWidth || windowGeometry.height() > maxHeight) {
		resize(qMin(windowGeometry.width(), maxWidth),
			qMin(windowGeometry.height(), maxHeight));
	}
}

void MainWindow::initializeDatabase(std::function<void(const QString&)> progressCallback)
{
	
	
	if (progressCallback) progressCallback(tr("Scanning database shards..."));
	ShardManager& shardManager = ShardManager::instance();
	DatabaseManager& dbManager = DatabaseManager::instance();

	
	auto& schemaManager = SchemaVersionManager::instance();
	schemaManager.setUpgradeProgressCallback(progressCallback);
	connect(&schemaManager, &SchemaVersionManager::upgradeError, this,
		[this](SchemaVersionManager::DatabaseType, int, const QString& reason) {
			
			int colon = reason.indexOf(':');
			const int wideColon = reason.indexOf(QChar(0xFF1A));
			if (wideColon > 0 && (colon < 0 || wideColon < colon)) colon = wideColon;
			QString headline = colon > 0 ? reason.left(colon) : reason;
			while (headline.endsWith('.') || headline.endsWith(QChar(0x3002))) headline.chop(1);

			m_startupFatalError = MainWindow::tr("Database upgrade failed: %1").arg(headline);
		});

	
	
	
	if (progressCallback) progressCallback(tr("Initializing settings database..."));
	bool dbOk = dbManager.initialize();
	if (!dbOk) {
		qWarning() << "DatabaseManager initialization failed";
		
		
		if (m_listPanel) {
			m_listPanel->addLogEntry(tr("Settings database is unavailable. Settings changed in this session will not be saved."),
				TaskListPanel::LogType::Error);
		}
		
	}

	
	bool shardOk = false;
	if (m_startupFatalError.isEmpty()) {
		if (progressCallback) progressCallback(tr("Initializing shard manager..."));
		shardOk = shardManager.initialize();
		if (!shardOk) {
			qWarning() << "ShardManager initialization failed";
		}
	}

	
	disconnect(&schemaManager, &SchemaVersionManager::upgradeError, this, nullptr);
	if (!m_startupFatalError.isEmpty()) {
		qWarning() << "MainWindow: Database upgrade failed, stopping startup:" << m_startupFatalError;
		return;
	}

	
	if (!shardOk && !dbOk) {
		
		m_startupFatalError = tr("Database initialization failed.");
		qWarning() << "MainWindow: Both ShardManager and DatabaseManager failed to initialize. m_taskRepository will be NULL.";
		return;
	}

	

	
	connect(&shardManager, &ShardManager::totalSizeWarning,
		this, [this](qint64 totalSize) {
			double totalGB = static_cast<double>(totalSize) / (1024.0 * 1024.0 * 1024.0);
			if (m_listPanel) m_listPanel->addLogEntry(
				tr("Database total size exceeds 20GB (current: %1 GB)").arg(QString::number(totalGB, 'f', 2)),
				TaskListPanel::LogType::Warning);
			QMessageBox::information(this, tr("Database Size Warning"),
				tr("The total database size has exceeded 20GB (current: %1 GB).\n"
				   "Consider deleting old shard files via Tools > Database Management.")
				.arg(totalGB, 0, 'f', 2));
		});

	connect(&shardManager, &ShardManager::diskSpaceWarning,
		this, [this](qint64 availableSpace) {
			double availGB = static_cast<double>(availableSpace) / (1024.0 * 1024.0 * 1024.0);
			if (m_listPanel) m_listPanel->addLogEntry(
				tr("Disk space low (available: %1 GB)").arg(QString::number(availGB, 'f', 2)),
				TaskListPanel::LogType::Error);
			QMessageBox::warning(this, tr("Disk Space Warning"),
				tr("Disk space is running low (available: %1 GB).\n"
				   "Please free up space or delete old database shards via Tools > Database Management.")
				.arg(availGB, 0, 'f', 2));
		});

	
	if (progressCallback) progressCallback(tr("Creating task repository..."));
	m_taskRepository = new TaskRepository(this);
	m_statisticsService = new StatisticsService(m_taskRepository, this);

	
	
	m_taskManager->setTaskRepository(m_taskRepository);

	
	
	m_taskManager->recoverZombieTasks();
	
	
	m_taskManager->startZombieCheckTimer();

	
	connect(m_taskRepository, &TaskRepository::errorOccurred,
		this, [this](const QString& error) {
			if (m_listPanel) m_listPanel->addLogEntry(tr("Database error: %1").arg(error), TaskListPanel::LogType::Error);
		});

	
	connect(&dbManager, &DatabaseManager::connectionError,
		this, [this](const QString& error) {
			if (m_listPanel) m_listPanel->addLogEntry(tr("Database error: %1").arg(error), TaskListPanel::LogType::Error);
			statusBar()->showMessage(tr("Database error: %1").arg(error), 5000);
		});
}

void MainWindow::loadHistoryTasks(std::function<void(const QString&)> progressCallback)
{
	
	if (!m_taskRepository) {
		return;
	}

	
	
	m_listPanel->setTaskRepository(m_taskRepository);

	
	
	bool allShardsLoaded = true;
	{
		auto& sm = ShardManager::instance();
		if (!sm.areArchiveShardsLoaded()) {
			allShardsLoaded = sm.loadArchiveShards();
		}
	}

	if (progressCallback) {
		progressCallback(tr("Initializing database cache..."));
	}

	QPointer<MainWindow> self = this;
	TaskRepository* repo = m_taskRepository;

	(void)QtConcurrent::run([self, repo, progressCallback, allShardsLoaded]() {
		ShardManager::ThreadDbScope dbScope;
		if (!self || self->m_shuttingDown.load()) return;
		int archivedCount = 0;
		QList<TaskRecord> historyTasks = repo->getRecentVisibleTasksWithArchivedCount(&archivedCount);

		QMetaObject::invokeMethod(self, [self, historyTasks, archivedCount, progressCallback, allShardsLoaded]() {
			if (!self) return;

			if (self->m_listPanel) self->m_listPanel->setArchivedTaskCount(archivedCount);

			if (historyTasks.isEmpty() && archivedCount == 0) {
				QString message = allShardsLoaded
					? MainWindow::tr("No history tasks found")
					: MainWindow::tr("Some database shards could not be loaded; task counts are incomplete.");
				self->statusBar()->showMessage(message, 5000);
				return;
			}

			QStringList interruptedTaskIds;
			for (const TaskRecord& record : historyTasks) {
				if (record.status == Task::Status::Running ||
					record.status == Task::Status::Paused) {
					interruptedTaskIds.append(record.id);
				}
			}

			if (!interruptedTaskIds.isEmpty()) {
				QStringList ids = interruptedTaskIds;
				QTimer::singleShot(0, self, [self, ids]() {
					if (!self || !self->m_taskRepository || !self->m_taskManager) return;
					int resetCount = 0;
					for (const QString& id : ids) {
						
						
						
						auto liveTask = self->m_taskManager->getTask(id);
						if (liveTask && (liveTask->getStatus() == Task::Status::Running ||
										 liveTask->getStatus() == Task::Status::Paused)) {
							continue;
						}
						if (self->m_taskRepository->updateTaskStatus(id, Task::Status::Failed)) {
							resetCount++;
						}
					}
					if (resetCount > 0) {
						qDebug() << "Deferred reset" << resetCount << "interrupted tasks to Failed";
					}
				});
			}

			QTimer::singleShot(0, self, [self]() {
				if (!self) return;
				
				
				(void)QtConcurrent::run([self]() {
					ShardManager::ThreadDbScope dbScope;
					if (!self || self->m_shuttingDown.load()) return;
					auto& sm = ShardManager::instance();
					QStringList shardPaths;
					for (const auto& info : sm.getAllShardInfo()) {
						if (info.isLoaded) shardPaths.append(info.filePath);
					}
					int resetCount = 0;
					for (const QString& shardPath : shardPaths) {
						QString resetConnName;
						{
							QSqlDatabase db = sm.createTemporaryConnection(shardPath, "statusreset");
							if (db.isValid() && db.isOpen()) {
								resetConnName = db.connectionName();
								{
									QSqlQuery query(db);
									if (query.exec("UPDATE tasks SET status = 0 WHERE status IN (1, 6) AND is_deleted = 0 AND is_archived = 0")) {
										if (query.numRowsAffected() > 0) {
											resetCount += query.numRowsAffected();
										}
									}
								} 
							}
						} 
						if (!resetConnName.isEmpty()) {
							sm.releaseTemporaryConnection(resetConnName);
						}
					}
					if (resetCount > 0) {
						qDebug() << "Deferred reset" << resetCount << "scanning/waiting tasks to Pending in DB";
					}
				});
			});

			if (self->m_listPanel) self->m_listPanel->setBatchLoading(true);

			QSet<QString> existingTaskIds;
			for (const auto& task : self->m_taskManager->getTasks()) {
				existingTaskIds.insert(task->getId());
			}

			int loadedCount = 0;
			int totalTasks = historyTasks.size();

			for (int i = 0; i < historyTasks.size(); ++i) {
				if (progressCallback && (i % 10 == 0)) {
					progressCallback(MainWindow::tr("Loading tasks... %1/%2").arg(loadedCount + 1).arg(totalTasks));
				}
				const TaskRecord& record = historyTasks[i];
				if (existingTaskIds.contains(record.id)) continue;
				TaskConfig config = record.toTaskConfig();
				auto task = std::make_shared<Task>(config, record.id);

				Task::Status statusToSet = record.status;
				if (record.status == Task::Status::Running || record.status == Task::Status::Paused) {
					statusToSet = Task::Status::Failed;
					qDebug() << "Reset interrupted task to Failed:" << record.name;
				} else if (record.status == Task::Status::Scanning || record.status == Task::Status::Waiting) {
					statusToSet = Task::Status::Pending;
					qDebug() << "Reset interrupted task to Pending:" << record.name;
				}

				task->setStatus(statusToSet);
				task->setCreateTime(record.createdAt);
				task->setArchived(record.isArchived);

				if (record.startedAt.isValid() || record.completedAt.isValid()) {
					task->setTimeInfo(record.startedAt, record.completedAt, record.copyDurationMs, record.avgSpeedMBps);
				}

				task->setHistoryStats(record.totalFiles, record.successFiles, record.failedFiles,
									  record.skippedFiles, record.totalBytes, record.copiedBytes,
									  record.startedAt, record.completedAt, record.avgSpeedMBps);
				task->setHasFileDetails(record.hasFileDetails);
				
				task->setHistoryProgress(record.progress);

				self->m_taskManager->addTask(task, true);
				loadedCount++;
			}

			if (self->m_listPanel) self->m_listPanel->setBatchLoading(false);

			QString message = MainWindow::tr("Loaded %1 recent task(s)")
				.arg(self->m_taskManager ? self->m_taskManager->getTaskCount() : loadedCount);
			if (archivedCount > 0) {
				message += MainWindow::tr(", %1 archived task(s) available").arg(archivedCount);
			}
			if (!allShardsLoaded) {
				message += MainWindow::tr(" Warning: some database shards could not be loaded; counts are incomplete.");
				if (self->m_listPanel) {
					self->m_listPanel->addLogEntry(
						MainWindow::tr("Some database shards could not be loaded. Workspace/archive counts may be incomplete; a later refresh will retry."),
						TaskListPanel::LogType::Warning);
				}
			}
			self->statusBar()->showMessage(message, allShardsLoaded ? 3000 : 8000);
		}, Qt::QueuedConnection);
	});
}
