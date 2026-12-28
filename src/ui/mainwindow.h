/*
 * DataClonePro - Main Window
 * Copyright (C) 2026
 */

#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QDateTime>
#include <QSqlDatabase>
#include <memory>
#include <functional>
#include <atomic>
#include <QJsonArray>
#include "models/datamodels.h"
#include "models/dbmodels.h"

class TaskManager;
class TaskConfigPanel;
class TaskListPanel;
class AnimatedSeparator;
class SettingsDialog;
class DiskSpeedTestDialog;
class SystemInfoDialog;
class StatisticsQueryDialog;
class DbManagementDialog;
class NotificationService;
class LogViewDialog;
class TaskRepository;
class StatisticsService;
class QSplashScreen;
class CustomSplashScreen;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow();
    
      
    void initializeAll(std::function<void(const QString&)> progressCallback = nullptr);

      
    QString startupFatalError() const { return m_startupFatalError; }

      
    static void showStartupFatalError(CustomSplashScreen& splash, const QString& message,
                                      int holdMilliseconds = 15000);

protected:
    void closeEvent(QCloseEvent *event) override;
    void showEvent(QShowEvent *event) override;
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void proceedWithShutdown(bool showProgressDialog = false);

private slots:
    void onSaveTasks();
    void onExportTasks();
    void onImportTasks();
    void onSettings();
    void onDiskSpeedTest();
    void onSystemInfo();
    void onStatisticsQuery();
    void onDbManagement();
    void onShardDeleted();
    void onAbout();
    void onTaskCreated();
    void onTaskStarting();
    
    void updateDatabaseMenuActions();

private:
    void setupUI();
    void setupMenuBar();
    void setupConnections();
    void loadSettings();
    void saveSettings();
    
      
    void applyAppSettings();
    
      
    void initializeWindowGeometry();
    
      
    bool validateSavedGeometry(const QByteArray& geometry);

      
    bool canOpenDatabaseOperation(const QString& title);

      
    bool isDatabaseOperationBlocked() const;

    
    QAction* m_importTasksAction = nullptr;
    QAction* m_exportTasksAction = nullptr;
    QAction* m_dbManagementAction = nullptr;
    
      
    void ensureWindowVisible();

      
    TaskRecord deserializeTask(const QJsonObject& taskObj, const QString& appVersion = QStringLiteral("1.0.0"));

      
    bool importSingleTaskDirect(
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
        const QString& appVersion = QStringLiteral("1.0.0"),
        const std::function<void(int)>& onFileRecordProgress = nullptr,
        std::shared_ptr<std::atomic<bool>> cancelFlag = nullptr
    );

    TaskManager* m_taskManager;
    TaskConfigPanel* m_configPanel;
    TaskListPanel* m_listPanel;
    AnimatedSeparator* m_separator;
    NotificationService* m_notificationService;
    
    bool m_smtpPasswordReadFailed = false;
    
    QString m_startupFatalError;
    StatisticsQueryDialog* m_statisticsQueryDialog;
    DbManagementDialog* m_dbManagementDialog;
    SettingsDialog* m_settingsDialog;
    QDialog* m_aboutDialog;  
    LogViewDialog* m_logViewDialog;  

    
    friend class TestMainWindowDeviceEvents;
    friend class TestE2EInteractiveFlow;
    friend class TestE2EUsageFlow;
    
    
    TaskRepository* m_taskRepository;
    StatisticsService* m_statisticsService;
    
    
    AppSettings m_appSettings;
    
    
    std::atomic<bool> m_isImporting{false};
    std::atomic<bool> m_isExporting{false};

    
    std::shared_ptr<std::atomic<bool>> m_importCancelFlag;
    std::shared_ptr<std::atomic<bool>> m_exportCancelFlag;

    
    std::atomic<bool> m_shuttingDown{false};

    
    std::atomic<bool> m_closeEventWaiting{false};
    
    
    std::atomic<bool> m_sessionEnding{false};

    
    std::atomic<bool> m_shutdownStarted{false};

    
    QTimer* m_driveChangeDebounceTimer = nullptr;

    struct StoppedTaskInfo {
        QString taskId;
        Task::Status originalStatus;
        QString drive;   
    };
    QList<StoppedTaskInfo> m_stoppedTasksForQueryRemove;

#ifdef Q_OS_MAC
    
    class MacOSDeviceMonitor* m_macDeviceMonitor = nullptr;
    QTimer* m_volumePollTimer = nullptr;           
    QStringList m_lastVolumeSnapshot;              
    
    bool m_volumeSnapshotInitialized = false;

    void startMacDeviceMonitoring();
    void pollMacVolumes();
#endif

      
    void initializeDatabase(std::function<void(const QString&)> progressCallback = nullptr);
    
      
    void loadHistoryTasks(std::function<void(const QString&)> progressCallback = nullptr);

      
    void tryLoadDeviceInfo(const QString& drive, int attempt);

      
    void handleDriveRemoved(const QString& drive);

    void checkAndCleanupRemovedDrive(const QString& drive);

};

#endif 

