/*
 * DataClonePro - Main Entry Point
 * Cross-platform data backup and verification tool
 * Copyright (C) 2026
 */

#include <QApplication>
#include <QScreen>
#include <QPixmap>
#include <QTimer>
#include <QThread>
#include <QTranslator>
#include <QLibraryInfo>
#include <QLocale>
#include <QSettings>
#include <QStandardPaths>
#include <QDir>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QFile>
#include <QMessageBox>
#include <QLockFile>
#include <QProxyStyle>
#include <QDateTime>
#include <QElapsedTimer>
#include <memory>
#include <cstdlib>





#ifdef DCP_ENABLE_LOG_FILE
static QFile* g_logFile = nullptr;
static void logFileMessageHandler(QtMsgType type, const QMessageLogContext& context, const QString& msg)
{
    
    QByteArray localMsg = msg.toLocal8Bit();
    switch (type) {
    case QtDebugMsg:
        fprintf(stderr, "Debug: %s\n", localMsg.constData());
        break;
    case QtInfoMsg:
        fprintf(stderr, "Info: %s\n", localMsg.constData());
        break;
    case QtWarningMsg:
        fprintf(stderr, "Warning: %s\n", localMsg.constData());
        break;
    case QtCriticalMsg:
        fprintf(stderr, "Critical: %s\n", localMsg.constData());
        break;
    case QtFatalMsg:
        fprintf(stderr, "Fatal: %s\n", localMsg.constData());
        break;
    }

    
    if (g_logFile && g_logFile->isOpen()) {
        QString timestamp = QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss.zzz");
        QString level;
        switch (type) {
        case QtDebugMsg: level = "DEBUG"; break;
        case QtInfoMsg: level = "INFO"; break;
        case QtWarningMsg: level = "WARN"; break;
        case QtCriticalMsg: level = "CRIT"; break;
        case QtFatalMsg: level = "FATAL"; break;
        }
        QString logLine = QString("[%1] [%2] %3\n").arg(timestamp, level, msg);
        g_logFile->write(logLine.toUtf8());
        g_logFile->flush();
    }

    if (type == QtFatalMsg)
        abort();
}
#endif 

#ifdef Q_OS_MAC
#include <CoreFoundation/CoreFoundation.h>
#endif
#include "ui/mainwindow.h"
#include "core/hardwarefingerprint.h"
#include "core/databasemanager.h"
#include "core/shardmanager.h"
#include "ui/splashscreen.h"

#ifdef Q_OS_WIN
#include <windows.h>
#include <dwmapi.h>

#if defined(_MSC_VER)
#pragma comment(lib, "dwmapi.lib")
#endif
#elif defined(Q_OS_UNIX)
#include <unistd.h>
#endif


static std::unique_ptr<QTranslator> g_translator;
static std::unique_ptr<QTranslator> g_qtTranslator;
static std::unique_ptr<QLockFile> g_lockFile;


QString detectSystemLanguage()
{
#ifdef Q_OS_MAC
	CFArrayRef langs = CFLocaleCopyPreferredLanguages();
	if (langs) {
		if (CFArrayGetCount(langs) > 0) {
			CFStringRef firstLang = static_cast<CFStringRef>(CFArrayGetValueAtIndex(langs, 0));
			char buffer[64] = {0};
			if (CFStringGetCString(firstLang, buffer, sizeof(buffer), kCFStringEncodingUTF8)) {
				QString langStr = QString::fromUtf8(buffer);
				qDebug() << "detectSystemLanguage: macOS preferred language =" << langStr;
				if (langStr.startsWith("zh-Hans") || langStr.startsWith("zh_CN")) {
					CFRelease(langs);
					return "zh";
				}
			}
		}
		CFRelease(langs);
	}
#endif

	QString localeName = QLocale::system().name();
	qDebug() << "detectSystemLanguage: QLocale name =" << localeName;
	if (localeName.startsWith("zh_CN") || localeName.startsWith("zh_Hans"))
		return "zh";
	return "en";
}

QString loadLanguageSetting()
{
	QString appDataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
	QDir().mkpath(appDataPath);

	QString dbPath = appDataPath + "/dataclonepro_base.db";
	if (!QFile::exists(dbPath)) {
		return detectSystemLanguage();
	}

	QString language = detectSystemLanguage();
	{
		QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "lang_check");
		db.setDatabaseName(dbPath);
		db.setConnectOptions("QSQLITE_BUSY_TIMEOUT=5000");

		if (db.open()) {
			QSqlQuery query(db);
			if (query.prepare("SELECT value FROM app_settings WHERE key = ?")) {
				query.addBindValue("app/defaultLanguage");
				if (query.exec() && query.next()) {
					QString value = query.value(0).toString();
					if (!value.isEmpty()) {
						language = value;
					}
				}
			}
			db.close();
		}
	}
	QSqlDatabase::removeDatabase("lang_check");
	return language;
}


bool loadTranslation(QApplication& app, const QString& language)
{
	
	if (g_translator) {
		app.removeTranslator(g_translator.get());
		g_translator.reset();
	}

	
	if (g_qtTranslator) {
		app.removeTranslator(g_qtTranslator.get());
		g_qtTranslator.reset();
	}

	if (language == "zh") {
		
		
		g_qtTranslator = std::make_unique<QTranslator>();
		QString appDir = QApplication::applicationDirPath();

		
		QStringList qtSearchPaths;
		qtSearchPaths << appDir + "/translations/qtbase_zh_CN.qm"
#ifdef Q_OS_MAC
			<< appDir + "/../Resources/translations/qtbase_zh_CN.qm"
#endif
			<< QLibraryInfo::path(QLibraryInfo::TranslationsPath) + "/qtbase_zh_CN.qm";

		bool qtLoaded = false;
		for (const QString& path : qtSearchPaths) {
			qDebug() << "Trying to load Qt translation from:" << path << "exists:" << QFile::exists(path);
			if (QFile::exists(path) && g_qtTranslator->load(path)) {
				app.installTranslator(g_qtTranslator.get());
				qDebug() << "Qt translation successfully loaded from:" << path;
				qtLoaded = true;
				break;
			}
		}

		if (!qtLoaded) {
			qDebug() << "Failed to load Qt translation";
			g_qtTranslator.reset();
		}

		
		g_translator = std::make_unique<QTranslator>();

		
		QStringList appSearchPaths;
		appSearchPaths << appDir + "/translations/dataclonepro_zh.qm"
#ifdef Q_OS_MAC
			<< appDir + "/../Resources/translations/dataclonepro_zh.qm"
#endif
			;

		bool appLoaded = false;
		for (const QString& qmPath : appSearchPaths) {
			qDebug() << "Trying to load translation from:" << qmPath << "exists:" << QFile::exists(qmPath);
			if (QFile::exists(qmPath) && g_translator->load(qmPath)) {
				app.installTranslator(g_translator.get());
				qDebug() << "Translation successfully loaded from:" << qmPath;
				appLoaded = true;
				break;
			}
		}

		if (!appLoaded) {
			qDebug() << "Failed to load app translation from all search paths";
			g_translator.reset();
			return false;
		}

		return true;
	}

	return true;  
}

class ComboBoxProxyStyle : public QProxyStyle
{
public:
	explicit ComboBoxProxyStyle(QStyle* baseStyle) : QProxyStyle(baseStyle) {}

	int styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget, QStyleHintReturn* returnData) const override
	{
		if (hint == SH_ComboBox_Popup)
			return 0;
		return QProxyStyle::styleHint(hint, option, widget, returnData);
	}
};

int main(int argc, char* argv[])
{
	QApplication app(argc, argv);

	
	
	
	
	Q_INIT_RESOURCE(resources);

	
	registerDataModelMetaTypes();

	
	
	  

	app.setStyle(new ComboBoxProxyStyle(app.style()));

	
	QPalette darkPalette;
	darkPalette.setColor(QPalette::Window, QColor(30, 30, 30));
	darkPalette.setColor(QPalette::WindowText, QColor(204, 204, 204));
	darkPalette.setColor(QPalette::Base, QColor(60, 60, 60));
	darkPalette.setColor(QPalette::AlternateBase, QColor(45, 45, 45));
	darkPalette.setColor(QPalette::ToolTipBase, QColor(37, 37, 38));
	darkPalette.setColor(QPalette::ToolTipText, QColor(204, 204, 204));
	darkPalette.setColor(QPalette::Text, QColor(204, 204, 204));
	darkPalette.setColor(QPalette::Button, QColor(60, 60, 60));
	darkPalette.setColor(QPalette::ButtonText, QColor(204, 204, 204));
	darkPalette.setColor(QPalette::BrightText, Qt::white);
	darkPalette.setColor(QPalette::Link, QColor(124, 77, 255));
	darkPalette.setColor(QPalette::Highlight, QColor(124, 77, 255));
	darkPalette.setColor(QPalette::HighlightedText, Qt::white);
	app.setPalette(darkPalette);

	
	app.setApplicationName("DataClonePro");
	app.setApplicationVersion("1.0.0");
	app.setOrganizationName("");

	
	
	QString tempPath = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
	QString lockFilePath = tempPath + "/DataClonePro.lock";

	g_lockFile = std::make_unique<QLockFile>(lockFilePath);
	g_lockFile->setStaleLockTime(30000);  

	if (!g_lockFile->tryLock(100)) {
		
		const QLockFile::LockError lockError = g_lockFile->error();
		const bool alreadyRunning = (lockError == QLockFile::LockFailedError || lockError == QLockFile::NoError);
		g_lockFile.reset();

		if (!alreadyRunning) {
			
			const QString errText = (lockError == QLockFile::PermissionError)
				? QCoreApplication::translate("main", "Permission denied")
				: QCoreApplication::translate("main", "Lock I/O error");
			qWarning().noquote() << QStringLiteral("DataClonePro could not acquire its single-instance lock file (%1): %2")
				.arg(lockFilePath, errText);
			return 3;
		}

		
		QString language = loadLanguageSetting();
		loadTranslation(app, language);

		QMessageBox msgBox;
		msgBox.setIcon(QMessageBox::Warning);
		msgBox.setWindowTitle(QCoreApplication::translate("main", "Application Already Running"));
		msgBox.setText(QCoreApplication::translate("main", "DataClonePro is already running.\n\nPlease check the taskbar or system tray."));
		msgBox.setStyleSheet(
			"QMessageBox { background-color: #2d2d2d; }"
			"QMessageBox QLabel { color: #cccccc; }"
			"QPushButton { background-color: #7c4dff; color: #ffffff; border: none; border-radius: 4px; padding: 6px 20px; font-weight: bold; }"
			"QPushButton:hover { background-color: #9575ff; }"
			"QPushButton:pressed { background-color: #6a3de8; }"
		);
		QTimer::singleShot(2500, &msgBox, &QDialog::accept);
		msgBox.exec();
		return 0;
	}

	
	QString language = loadLanguageSetting();
	loadTranslation(app, language);

	
	int cpuCount = QThread::idealThreadCount();
	int threadPoolSize = qMax(4, cpuCount * 2); 
	QThreadPool::globalInstance()->setMaxThreadCount(threadPoolSize);
	qDebug() << "Thread pool configured with" << threadPoolSize << "threads (CPU count:" << cpuCount << ")";

	
	QPixmap splashPixmap = createSplashPixmap();
	CustomSplashScreen splash(splashPixmap);
	splash.setWindowFlags(Qt::SplashScreen | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
	splash.show();

	
	app.processEvents();

	
	QString msgWindow = QCoreApplication::translate("main", "Creating main window...");
	splash.showMessage(msgWindow, Qt::AlignBottom | Qt::AlignHCenter, QColor("#7c4dff"));
	app.processEvents();
	auto mainWindow = std::make_unique<MainWindow>();

	
	mainWindow->initializeAll([&splash](const QString& msg) {
		splash.showMessage(msg, Qt::AlignBottom | Qt::AlignHCenter, QColor("#7c4dff"));
		
		
		splash.repaint();
	});

	
	const QString startupFatalError = mainWindow->startupFatalError();
	if (!startupFatalError.isEmpty()) {
		qCritical() << "main: Startup aborted:" << startupFatalError;
		MainWindow::showStartupFatalError(splash, startupFatalError);
	}

	
	QScreen* screen = QGuiApplication::primaryScreen();
	QRect screenGeometry = screen ? screen->availableGeometry() : QRect(0, 0, 1920, 1080);

	if (startupFatalError.isEmpty()) {
		
		QString msgReady = QCoreApplication::translate("main", "Ready!");
		splash.showMessage(msgReady, Qt::AlignBottom | Qt::AlignHCenter, QColor("#e8a855"));
		app.processEvents();

		
		mainWindow->setGeometry(screenGeometry);

	#ifdef Q_OS_WIN
		
		HWND hwnd = (HWND)mainWindow->winId();

		
		LONG exStyle = GetWindowLong(hwnd, GWL_EXSTYLE);
		SetWindowLong(hwnd, GWL_EXSTYLE, exStyle | WS_EX_LAYERED);

		
		SetLayeredWindowAttributes(hwnd, 0, 0, LWA_ALPHA);

		
		mainWindow->showMaximized();

		
		for (int i = 0; i < SplashConstants::RENDER_WAIT_ITERATIONS; ++i) {
			app.processEvents();
			QThread::msleep(SplashConstants::RENDER_WAIT_MS);
		}

		
		splash.close();
		app.processEvents();

		
		for (int alpha = 0; alpha <= 255; alpha += SplashConstants::FADE_STEP) {
			SetLayeredWindowAttributes(hwnd, 0, alpha, LWA_ALPHA);
			app.processEvents();
			QThread::msleep(SplashConstants::FADE_DELAY_MS);
		}

		
		SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);

		
		SetWindowLong(hwnd, GWL_EXSTYLE, exStyle);

		
		mainWindow->activateWindow();
		mainWindow->raise();
	#else
		
		splash.close();
		mainWindow->showMaximized();
		mainWindow->activateWindow();
		mainWindow->raise();
#endif
	}

	
	int result = startupFatalError.isEmpty() ? app.exec() : 0;

	
	
	
	

	qInfo() << "main: app.exec() returned with result" << result;

	
	

	
	
	
	
	
	{
		auto& sm = ShardManager::instance();
		
		
		sm.waitForPendingTasks(10000);
		sm.flushAllCheckpoints();
		sm.saveShardRegistryNow();
	}

	
	
	
	if (!startupFatalError.isEmpty()) {
		ShardManager::instance().preShutdown();
		ShardManager::instance().shutdown();
		DatabaseManager::instance().shutdown();
	}

	int activeCount = QThreadPool::globalInstance()->activeThreadCount();
	if (activeCount > 0) {
		qWarning() << "main: Waiting for active threads after app.exec() returned:" << activeCount;
		while (QThreadPool::globalInstance()->activeThreadCount() > 0) {
			QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
			QThread::msleep(50);
		}
	}

	

	
	
	qInfo() << "main: All threads exited, destructing MainWindow...";
	mainWindow.reset();
	qInfo() << "main: MainWindow destructed, returning" << result;

	
	if (g_lockFile) {
		g_lockFile->unlock();
		g_lockFile.reset();
	}

	return result;
}

