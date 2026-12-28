/*
 * DataClonePro - Log View Dialog
 * Standalone dialog for viewing information logs
 * Copyright (C) 2026
 */

#ifndef LOGVIEWDIALOG_H
#define LOGVIEWDIALOG_H

#include <QDialog>
#include <QList>
#include <QMenu>
#include <QTimer>
#include <atomic>

class QTableWidget;
class QPushButton;
class QLabel;
class PageJumpEdit;
class PaginationBar;

class LogViewDialog : public QDialog
{
    Q_OBJECT
    friend class MainWindow;
    friend class TestLogViewDialog;

public:
    enum class LogType {
        Info,       
        Warning,    
        Error,      
        Fatal       
    };

    static LogType safeLogType(int value) {
        switch (value) {
        case 0: return LogType::Info;
        case 1: return LogType::Warning;
        case 2: return LogType::Error;
        case 3: return LogType::Fatal;
        default:
            qWarning("Invalid LogType value %d, defaulting to Info", value);
            return LogType::Info;
        }
    }

    explicit LogViewDialog(QWidget* parent = nullptr);
    ~LogViewDialog() override;

    void addLogEntry(const QString& message, LogType type = LogType::Info);

signals:
      
    void latestLogChanged(const QString& message, LogViewDialog::LogType type);

private slots:
    void onClearLog();
    void onSaveLog();

private:
    struct LogEntry {
        QString no;
        QString date;
        QString time;
        QString content;
        QString typeStr;
        LogType type;
    };

    void setupUI();
    void updateLogCountLabel();
    void updateLogTableColumnWidths();
    void updatePagination();
    void goToPage(int page);
    void refreshTableView();
    void saveLogToDb(const LogEntry& entry);
    bool flushPendingLogs();
    void loadLogsFromDb();
    
    bool clearLogsFromDb();
    bool deleteLogsFromDb(const QList<int>& logIndices);
    void showLogContextMenu(const QPoint& pos);

    QTableWidget* m_logTable = nullptr;
    int m_logCounter = 0;
    QPushButton* m_clearLogBtn = nullptr;
    QPushButton* m_saveLogBtn = nullptr;
    QLabel* m_logCountLabel = nullptr;
    int m_infoLogCount = 0;
    int m_warningLogCount = 0;
    int m_errorLogCount = 0;
    int m_fatalLogCount = 0;

    
    QList<LogEntry> m_allLogs;
    int m_currentPage = 0;
    int m_totalPages = 1;
    int m_logsPerPage = 20;
    PaginationBar* m_paginationBar = nullptr;
    std::atomic<bool> m_shuttingDown{false};

    
    QList<LogEntry> m_pendingLogQueue;
    QTimer* m_logFlushTimer = nullptr;

protected:
    void closeEvent(QCloseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
};

#endif 
