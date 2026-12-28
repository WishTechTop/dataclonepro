/*
 * DataClonePro - Progress View
 * Shows detailed file progress with tabs for sub-tasks
 * Copyright (C) 2026
 */

#ifndef PROGRESSVIEW_H
#define PROGRESSVIEW_H

#include <QWidget>
#include <QList>
#include <QMap>
#include <QSet>
#include <QDateTime>
#include <QFuture>
#include <QPointer>
#include <functional>
#include "models/datamodels.h"

class VisibleTabWidget;
class QTableWidget;
class QTableWidgetItem;
class QHBoxLayout;
class QPushButton;
class QLabel;
class PaginationBar;
class PageJumpEdit;

class ProgressView : public QWidget
{
    Q_OBJECT

public:
    explicit ProgressView(QWidget *parent = nullptr);
    ~ProgressView();
    
    
    void setSubTasks(const QList<SubTaskProgress>& subTasks, bool parallelCopy = false);
    
      
    struct LazyTabInfo {
        QString name;
        int totalFileCount = 0;
        int successFileCount = 0;
        int failedFileCount = 0;
        qint64 totalFileSize = 0;
        qint64 failedFileSize = 0;   
        qint64 copiedFileSize = -1; 
        ChecksumAlgorithm checksumType = ChecksumAlgorithm::XXH64;
        QDateTime startTime;
        QDateTime endTime;
        qint64 actualDurationMs = 0;
        double avgSpeedMBps = 0.0;
    };
    using PageFetcher = std::function<QList<FileProgress>(int tabIndex, int offset, int limit)>;
    void setSubTasksLazy(const QList<LazyTabInfo>& tabInfos, const PageFetcher& pageFetcher);

      
    void setSubTasksLazyDeferred(const QList<LazyTabInfo>& tabInfos, const PageFetcher& pageFetcher);

      
    void updateLazyTabCounts(const QList<LazyTabInfo>& tabInfos);

      
    void updateLazyTabCountsWithData(const QList<LazyTabInfo>& tabInfos,
                                      const QList<FileProgress>& firstPageData,
                                      ChecksumAlgorithm checksumType,
                                      int expectedGeneration = -1);
    int getLazyGeneration() const { return m_lazyGeneration; }
    
    
    void updateCopyProgress(int subTaskIndex, const QList<FileProgress>& files);
    
    
    void setFileList(const QList<FileProgress>& files);
    
    void clear();
    QString getSummaryText() const;

    void refreshCurrentTab();
    
      
    int getFileListPageSize() const { return m_pageSize; }
    
      
    void refreshColumnWidths();
    
      
    void setCurrentTab(int index);
    
      
    void setFileListPageSize(int pageSize);

      
    void setCompletionSummary(int totalFiles, int successFiles, int failedFiles,
                              qint64 copiedBytes, qint64 totalBytes,
                              const QDateTime& startedAt, const QDateTime& completedAt,
                              int subTaskIndex = -1,
                              qint64 actualDurationMs = 0,
                              double avgSpeedMBps = 0.0);

      
    void setArchiveMode(bool archive);

      
    void clearFileSelection();

      
    void setInteractive(bool interactive);

signals:
    void summaryChanged(const QString& summary);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void setupUI();
    void updateSummary();
    void computeSummaryForSubTask(int index);
    void computeSummaryForAllSubTasks();
    QTableWidget* createCopyTable();
    QWidget* createTableContainer(QTableWidget* table, int tabIndex);
    void populateCopyTable(QTableWidget* table, const QList<FileProgress>& files, ChecksumAlgorithm checksumType, int tabIndex);
    void populateLazyPage(int tabIndex);
    
    void updateLazySubTaskSummary(int index);
    void updateCopyTableInPlace(QTableWidget* table, const QList<FileProgress>& files, ChecksumAlgorithm checksumType, int tabIndex);
    void updateCopyTableColumnWidths(QTableWidget* table);
    void initializeAllTableColumnWidths();
    void updateChecksumHeader(int tabIndex, ChecksumAlgorithm checksumType);
    void prepareEmptyRows(QTableWidget* table, int rowCount);
    void scrollToRowCentered(QTableWidget* table, int row);
    void setupTableScrollBarFade(QTableWidget* table);
    void showScrollBarForTable(QTableWidget* table);
    void applyChecksumFont(QTableWidgetItem* item, const QString& checksumStr);
    QString formatSize(qint64 bytes);
    QString formatSpeed(double bytesPerSecond);
    QString formatSpeedMBps(double mbps);
    QString formatTime(const QDateTime& dt);
    QString statusToString(FileStatus status);
    
    
    void updatePaginationWidget(int tabIndex, int totalItems);
    void goToPage(int tabIndex, int page);
    int getPageForRow(int row) const;
    int getRowStartForPage(int page) const;
    int getRowEndForPage(int page, int totalItems) const;
    void autoSwitchPageIfNeeded(int tabIndex, int activeRow, int totalItems);
    void resetSpeedCalculation();
    
    static double calculateSegmentAverageSpeed(qint64 processedBytes, const TaskTimeInfo& timeInfo);
    
    double calculateTotalSegmentAverageSpeed() const;
    
private slots:
    void onTabChanged(int index);
    
private:
    VisibleTabWidget* m_tabWidget;
    static constexpr int MAX_SUBTASK_TABS = 3;
    QList<QTableWidget*> m_tables;
    QList<SubTaskProgress> m_subTasks;
    QString m_summaryText;
    QString m_completionSummary;  
    
    
    int m_pageSize = 100;              
    QMap<int, int> m_currentPages;     
    QMap<int, int> m_totalPages;       
    QSet<int> m_userPinnedTabs;        
    QMap<int, int> m_totalItems;       
    QMap<int, PaginationBar*> m_paginationBars;  
    
    
    QList<qint64> m_bytesHistory;             
    QList<qint64> m_timeHistory;              
    QDateTime m_taskStartTime;                
    QDateTime m_taskEndTime;                  
    bool m_parallelCopy = false;              
    int m_currentSubTaskIndex = -1;           
    
    
    bool m_lazyMode = false;                           
    PageFetcher m_pageFetcher;                         
    QList<LazyTabInfo> m_lazyTabInfos;                 
    QMap<int, ChecksumAlgorithm> m_tabChecksumTypes;  
    QSet<int> m_loadedTabs;                            
    QMap<int, int> m_pendingFetchPages;                
    int m_lazyGeneration = 0;                          
    int m_pageFetchEpoch = 0;                          
    int m_deferredFetchEpoch = 0;                      
    QList<QFuture<void>> m_pendingLazyFetches;         
    
    
    QTimer* m_revealTimer = nullptr;                   
    int m_revealNextRow = 0;                           
    int m_revealTotalRows = 0;                         
    QTableWidget* m_revealTable = nullptr;             
    void animateRowsReveal(QTableWidget* table, int totalRows);
    void stopRowRevealAnimation();
    
    
    bool m_autoScrolling = false;                      
    QMap<QTableWidget*, QTimer*> m_tableScrollBarTimers;  
    QMap<QTableWidget*, bool> m_tableScrollBarVisible;    

    
    bool m_interactive = false;

    
    bool m_archiveMode = false;                    
    QTableWidget* m_selectedTable = nullptr;       
    int m_selectedRow = -1;                        

    
    void selectRow(QTableWidget* table, int row);  
    void clearRowSelection();                      

    
    void showFileRowContextMenu(QTableWidget* table, const QPoint& pos);
};

#endif 

