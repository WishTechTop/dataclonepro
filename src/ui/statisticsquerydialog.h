/*
 * DataClonePro - Statistics Query Dialog
 * Independent dialog for statistics and query operations
 * Copyright (C) 2026
 */

#ifndef STATISTICSQUERYDIALOG_H
#define STATISTICSQUERYDIALOG_H

#include <QDialog>
#include <QElapsedTimer>
#include <QFuture>
#include <QThreadPool>
#include <atomic>
#include <memory>
#include "models/dbmodels.h"
#include "core/statisticsservice.h"

class QTabWidget;
class QLineEdit;
class QDateEdit;
class QComboBox;
class QSpinBox;
class QTableWidget;
class QCheckBox;
class QListWidget;
class QTextBrowser;
class QPushButton;
class QLabel;
class QProgressBar;
class QPropertyAnimation;
class TaskRepository;
class PageJumpEdit;
class PaginationBar;

  
class StatisticsQueryDialog : public QDialog
{
    Q_OBJECT

    friend class TestStatisticsDialog;

public:
      
    explicit StatisticsQueryDialog(TaskRepository* repository,
                                   StatisticsService* statsService,
                                   int taskPageSize = 50,
                                   int filePageSize = 100,
                                   const QString& language = "en",
                                   int taskQueryDaysRange = 30,
                                   int fileQueryDaysRange = 30,
                                   QWidget* parent = nullptr);

      
    ~StatisticsQueryDialog();

private slots:
      
    void onSearchTasks();

      
    void onSearchFiles();

      
    void onGenerateReport();

      
    void onExportReport();
    void updateExportButtonState();

      
    void onTaskSelectionChanged();

      
    void onClearTaskFilters();

      
    void onClearFileFilters();
    
      
    void onTaskDoubleClicked(int row, int column);
    
      
    
      
    
      

protected:
      
    void showEvent(QShowEvent* event) override;
    
      
    void resizeEvent(QResizeEvent* event) override;
    
      
    void closeEvent(QCloseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void reject() override;
    bool eventFilter(QObject* obj, QEvent* event) override;

public:
    void shutdown();
    void invalidateCacheAndRefresh();
    
    void reloadSelectionListKeepingSelection();

private:
    enum class OperationKind { Task, File, Report };

    
    void resetBusyState();
    void resetOperationBusyState(OperationKind kind);
    bool isOperationCurrent(OperationKind kind, quint64 sessionId, quint64 operationId) const;
      
    void setupUI();

      
    void setElidedLabelText(QLabel* label, const QString& text);

      
    void setupTaskQueryTab();

      
    void setupFileQueryTab();

      
    void setupStatisticsTab();

      
    void updateStatistics();

     
    QSet<QString> currentSelectionIdSet() const;

      
    void loadTasksToSelectionList();

      
    QString getStatusText(Task::Status status) const;

      
    QString formatFileSize(qint64 bytes) const;

      
    QString formatDuration(double seconds) const;

      
    void updateFileFormatButtonText();
    
      
    QStringList getSelectedFileFormats() const;
    
      
    void toggleFileFormatPopup();

      
    void setDefaultTaskTableColumnWidths();

      
    void setDefaultFileTableColumnWidths();

      
    void setDefaultSelectionTableColumnWidths();
    
      
    void updateTaskPaginationWidget();
    
      
    void updateFilePaginationWidget();
    
      
    void updatePreviewPaginationWidget();
    
      
    bool refreshPreview(int page);
    
    void rollbackPreviewPage();
    
      
    void showTaskPage(int page);
    
      
    void showFilePage(int page);
    
      
    void loadTaskPageAsync(int page);
    
      
    void loadFilePageAsync(int page);
    
      
    FileQueryParams buildFileQueryParams() const;
    
      
    TaskQueryParams buildTaskQueryParams() const;

      
    ProgressCallback createProgressCallback(quint64 sessionId, quint64 operationId);

      
    void updateProgressDisplay(int permille, const QString& phaseText);

    TaskRepository* m_repository;       
    StatisticsService* m_statsService;  

    
    QTabWidget* m_tabWidget;

    
    QLineEdit* m_taskNameEdit;
    class DateRangeWidget* m_taskDateRange;
    QComboBox* m_taskStatusCombo;
    QTableWidget* m_taskResultTable;
    QPushButton* m_taskSearchBtn;
    QPushButton* m_taskClearBtn;
    QLabel* m_taskResultLabel;
    QWidget* m_taskPaginationWidget;
    PaginationBar* m_taskPaginationBar = nullptr;

    
    QLineEdit* m_fileNameEdit;
    QList<QCheckBox*> m_fileFormatChecks; 
    QPushButton* m_fileFormatBtn;         
    QWidget* m_fileFormatPopup;           
    qint64 m_fileFormatPopupCloseTime = 0; 
    class DateRangeWidget* m_fileDateRange;
    QTableWidget* m_fileResultTable;
    QPushButton* m_fileSearchBtn;
    QPushButton* m_fileClearBtn;
    QLabel* m_fileResultLabel;
    QWidget* m_filePaginationWidget;
    PaginationBar* m_filePaginationBar = nullptr;
    class QProgressBar* m_fileSearchProgressBar = nullptr;
    QPropertyAnimation* m_fileSearchAnim = nullptr;

    
    QTableWidget* m_taskSelectionTable;
    QTextBrowser* m_statisticsView;
    QPushButton* m_generateReportBtn;
    QPushButton* m_exportButton;
    QCheckBox* m_exportHtmlCheck;
    QCheckBox* m_exportMhlCheck;
    QLabel* m_selectionLabel;
    QProgressBar* m_globalProgressBar;
    QPropertyAnimation* m_globalProgressAnim = nullptr;
    QWidget* m_macFocusSink = nullptr;
    bool m_reportInProgress = false;   
    QElapsedTimer m_progressStartTime;           
    std::shared_ptr<std::atomic<bool>> m_cancelOperation;   
                                                             
    struct AsyncState {
        std::atomic<bool> shuttingDown{false};
        std::atomic<quint64> sessionId{0};
    };
    std::shared_ptr<AsyncState> m_asyncState;     
    QThreadPool m_operationPool;                  
    QFuture<void> m_taskFuture;
    QFuture<void> m_fileFuture;
    QFuture<void> m_reportFuture;
    quint64 m_sessionId = 0;
    quint64 m_taskOperationId = 0;
    quint64 m_fileOperationId = 0;
    quint64 m_reportOperationId = 0;
    
    
    QWidget* m_previewPaginationWidget;     
    PaginationBar* m_previewPaginationBar = nullptr;
    int m_previewFilePage;                  
    int m_previewDisplayedPage = 0;          
    int m_previewFileTotalPages;            
    int m_previewFilePageSize;              
    int m_previewTotalFiles;                
    QStringList m_previewSelectedTaskIds;   
    
    
    int m_taskPageSize;                 
    int m_filePageSize;
    QString m_language;                 
    int m_taskQueryDaysRange;           
    int m_fileQueryDaysRange;           
    int m_taskCurrentPage;              
    int m_taskTotalPages;               
    int m_taskTotalCount;               
    bool m_taskCountDirty = false;      
    int m_fileCurrentPage;              
    int m_fileTotalPages;               
    int m_fileTotalCount;               
    
    
    QList<TaskRecord> m_taskResults;
    QList<FileQueryResult> m_fileResults;       
    QList<FileQueryResult> m_fileAllResults;    
    static constexpr int MAX_FILE_SEARCH_RESULTS = 30000;   
    
    
    bool m_fileFilterHasOther = false;
    QStringList m_fileFilterSelectedFormats;
    
    
    QString m_taskFilesTaskId;          
    QString m_taskFilesTaskName;        
    QDateTime m_taskFilesTaskCreatedAt; 
    QList<FileRecord> m_taskFilesAllRecords; 
    
    
    bool m_taskSearching = false;
    bool m_fileSearching = false;
    std::shared_ptr<std::atomic<bool>> m_fileSearchCancelled;  
    bool m_reportGenerating = false;    
    bool m_reportExporting = false;     
    
    
    QList<int> m_fileShardCounts;       

    
    QTimer* m_selectionScrollBarHideTimer = nullptr;
    bool m_selectionScrollBarVisible = false;
    QTimer* m_statsViewScrollBarHideTimer = nullptr;
    bool m_statsViewScrollBarVisible = false;
    
    
    QTimer* m_taskResultScrollBarHideTimer = nullptr;
    bool m_taskResultScrollBarVisible = false;
    
    
    QTimer* m_fileResultScrollBarHideTimer = nullptr;
    bool m_fileResultScrollBarVisible = false;

    
    QStringList m_filePagingShardPaths;         
    QStringList m_filePagingConnNames;          

    void closeFilePagingConnections();

    
    QTableWidget* m_selectedTable = nullptr;       
    int m_selectedRow = -1;                        

      
    void selectRow(QTableWidget* table, int row);

      
    void clearRowSelection();

      
    void showRowContextMenu(QTableWidget* table, const QPoint& pos);
};

#endif 

