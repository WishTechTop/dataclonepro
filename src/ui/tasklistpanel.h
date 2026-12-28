/*
 * DataClonePro - Task List Panel
 * Copyright (C) 2026
 */

#ifndef TASKLISTPANEL_H
#define TASKLISTPANEL_H

#include <QWidget>
#include <QElapsedTimer>
#include <QSet>
#include <QTimer>
#include <QPointer>
#include <atomic>
#include <QStyledItemDelegate>
#include <QTreeWidget>
#include <QPainter>
#include <QPainterPath>
#include <QProgressDialog>
#include <QJsonObject>
#include <functional>
#include "core/task.h"

class TaskManager;
class TaskRepository;
class QTreeWidgetItem;
class QPushButton;
class QLabel;
class QSplitter;
class PageJumpEdit;
class PaginationBar;
class ProgressView;
class LogViewDialog;
class IndicatorDot;
class QPropertyAnimation;
class VisibleTabWidget;


static const int SelectionColorRole = Qt::UserRole + 100;
static const int FileCountRole = Qt::UserRole + 101;
static const int FileSizeValueRole = Qt::UserRole + 102;
static const int FileSizeUnitRole = Qt::UserRole + 103;
static const int SubTaskSelectedRole = Qt::UserRole + 104;
static const int FileDetailAvailableRole = Qt::UserRole + 105;


class SelectableTreeWidget : public QTreeWidget
{
    Q_OBJECT
public:
    explicit SelectableTreeWidget(QWidget* parent = nullptr) : QTreeWidget(parent) {}

protected:
    void drawBranches(QPainter* painter, const QRect& rect, const QModelIndex& index) const override
    {

        
        QVariant colorVar = index.data(SelectionColorRole);
        bool isCustomSelected = colorVar.isValid();
        bool hasChildren = model()->hasChildren(index);

        
        painter->fillRect(rect, QColor("#1e1e1e"));

        if (isCustomSelected) {
            painter->fillRect(rect, colorVar.value<QColor>());
        }

        
        QVariant subSelVar = index.data(SubTaskSelectedRole);
        if (subSelVar.isValid() && subSelVar.toBool()) {
            QRect barRect(rect.left(), rect.top(), 2, rect.height());
            painter->fillRect(barRect, QColor("#7c4dff"));
        }

        
        if (!hasChildren) return;

        
        
        
        
        
        
        bool expanded = isExpanded(index);
        QColor arrowColor = isCustomSelected
            ? (expanded ? QColor("#e0e0e0") : QColor("#cccccc"))
            : (expanded ? QColor("#cccccc") : QColor("#999999"));

        QPainterPath tri;
        if (expanded) {
            tri.moveTo(1.5, 3.0);
            tri.lineTo(5.0, 7.5);
            tri.lineTo(8.5, 3.0);
        }
        else {
            tri.moveTo(3.0, 1.5);
            tri.lineTo(7.5, 5.0);
            tri.lineTo(3.0, 8.5);
        }
        tri.closeSubpath();

        const int slot = 16;  
        const int ox = rect.left() + (rect.width() - slot) / 2;
        const int oy = rect.top() + (rect.height() - slot) / 2;

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->translate(ox, oy);
        painter->scale(slot / 10.0, slot / 10.0);  
        painter->setPen(Qt::NoPen);
        painter->setBrush(arrowColor);
        painter->drawPath(tri);
        painter->restore();
    }
};


class TaskItemDelegate : public QStyledItemDelegate
{
    Q_OBJECT
public:
    explicit TaskItemDelegate(QObject* parent = nullptr) : QStyledItemDelegate(parent) {}
    
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
};

class TaskListPanel : public QWidget
{
    Q_OBJECT

    
    friend class TestE2EUsageFlow;

public:
     
    void prepareShutdown();

     
    bool isBackgroundDeleting() const { return m_bgDeleteCount.load() > 0 || m_retryInProgress.load() || !m_pendingArchiveTaskIds.isEmpty() || !m_pendingSoftDeleteTaskIds.isEmpty(); }

     
    void setExitAfterRollback(bool exit) { m_exitAfterRollback = exit; }

     
    void requestCancelBackgroundDelete();

     
    void hideHardDeleteDialog();
    
    void deferClearHardDeleteCleanup();

     
    bool isAnyBackgroundOperation() const { return isBackgroundDeleting() || m_workspaceDBActive || m_archiveDBActive; }

    bool hasWaitingTasks() const { return !m_executionQueue.isEmpty(); }

     
    void setImportExportActive(bool active, bool workspace = true);

     
    void updateBackgroundIndicator();

      
    struct TaskSnapshot {
        QString taskId;
        Task::Status originalStatus;
    };

    explicit TaskListPanel(TaskManager* taskManager, QWidget *parent = nullptr);
    ~TaskListPanel();
    
      
    void setLogViewDialog(LogViewDialog* dialog);
    
      
    void setTaskRepository(TaskRepository* repository);
    
      
    void refreshColumnWidths();
    
      
    void setBatchLoading(bool loading);
    
      
    void selectFirstTask();
    
      
    void setArchivedTaskCount(int count);
    
      
    void setArchivedTabVisible(bool visible);
    
      
    void setArchiveTabVisible(bool visible);
    
      
    void refreshArchiveList();
    
      
    bool isArchiveTabSelected() const;

    bool hasVisibleTasks(bool archiveTab) const;
    
      
    void setTasksPerPage(int pageSize);
    
      
    void setFileListPageSize(int pageSize);

signals:
    void taskStarting(const QString& taskId);
    void taskSelected(const QString& taskId);  
    void archiveTabClicked();  
    void taskRemovedByUser(const QString& taskName);  
    void infoMessageRequested(const QString& message, bool isWarning);  
    void databaseChanged();  
    void exportRequested();  
    void rollbackCompletedForExit();  
    void backgroundOperationStateChanged();  

public:
      
    enum class LogType {
        Info,       
        Warning,    
        Error,      
        Fatal       
    };
    
      
    void addLogEntry(const QString& message, LogType type = LogType::Info);

      
    QStringList getSelectedTaskIds() const { return m_selectedTaskIds; }

    void setEmailEnabled(bool enabled) { m_emailEnabled = enabled; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private slots:
    void onTaskAdded(const QString& taskId);
    void onTaskRemoved(const QString& taskId);
    void onTaskStarted(const QString& taskId);
    void onTaskCompleted(const QString& taskId, bool success);
    void onTaskProgressUpdated(const QString& taskId, double progress);
    void onProgressRefreshTimer();
    void updateTaskProgressDetails(const QString& taskId);
    void onTaskStatusChanged(const QString& taskId, Task::Status status);

      
    void onTimeColumnRefreshTimer();
    void onItemSelectionChanged();
    void onItemClicked(QTreeWidgetItem* item, int column);
    void onCurrentItemChanged(QTreeWidgetItem* current, QTreeWidgetItem* previous);
    void onStartClicked();
    void onRemoveClicked();
    
    
    void onScanProgress(const QString& taskId, int filesFound, qint64 totalBytesFound);
    void onScanCompleted(const QString& taskId, int totalFiles, qint64 totalBytes);
    
    
    void showContextMenu(const QPoint& pos);
    void onRenameTask();
    void onToggleNotification();
    void openDirectory(const QString& path);
    void onArchiveTasks(const QStringList& taskIds);
    void showArchiveContextMenu(const QPoint& pos);
    void onArchiveSelectionChanged();
    void onArchivePermanentDelete();
    void onRestoreTasks(const QStringList& taskIds);
    
      
    void updateButtonStates();
    
    
    void onBatchStart();      
    void onBatchPause();      
    void onBatchStop();       
    void onBatchRemove();     
    
      
    void processNextQueuedTask();
    
    
    void onTabChanged(int index);

private:
    void setupUI();
    void updateTaskItem(const QString& taskId);
    void updateTreeColumnWidths();
    QTreeWidgetItem* findTaskItem(const QString& taskId);

    bool isDbLockedError(const QString& error) const;

      
    void runDbOperationInBackground(const QString& message,
                                    std::function<void()> dbOperation,
                                    std::function<void()> uiUpdate);

    void startDbRetryTimer();
    void retryPendingDbOperations();

    QStringList m_pendingArchiveTaskIds;
    QStringList m_pendingSoftDeleteTaskIds;
    QStringList m_pendingRemoveRetryIds;  
    
    
    QHash<QString, int> m_removeRetryCount;
    static constexpr int MAX_REMOVE_RETRY_COUNT = 3;
    QTimer* m_dbRetryTimer = nullptr;
    
    QTimer* m_timeColumnRefreshTimer = nullptr;
    static constexpr int TIME_COLUMN_REFRESH_INTERVAL_MS = 1000;
    std::atomic<bool> m_retryInProgress{false};
    QHash<QString, int> m_pendingRetryCount;
    static constexpr int MAX_DB_RETRY_COUNT = 5;
    
    
    QHash<QString, int> m_restoreRetryCount;
    static constexpr int MAX_RESTORE_RETRY_COUNT = 3;
    
    
    QHash<QString, QTreeWidgetItem*> m_taskItemCache;
    
    
    QStringList m_allTaskIds;  
    void rebuildCurrentPage();  
    void sortTaskIdsByCreateTime();  
    QTreeWidgetItem* createTaskTreeItem(const std::shared_ptr<Task>& task, int globalIndex);  
    
    
    enum Column {
        ColNo = 0,
        ColCreateTime = 1,      
        ColTaskName = 2,
        ColStatus = 3,
        ColProgressOrFileInfo = 4,
        ColStartTime = 5,
        ColEndTimeOrEstEnd = 6,
        ColDuration = 7
    };
    
    static constexpr int COLUMN_COUNT = 8;
    
      
    void updateTaskItemStyle(QTreeWidgetItem* item, const std::shared_ptr<Task>& task);
    
      
    void updateTaskTimeColumns(QTreeWidgetItem* item, const std::shared_ptr<Task>& task);
    
      
    void updateSubTaskTimeColumns(QTreeWidgetItem* item, const SubTaskProgress& subTask);
    
      
    void updateAllTaskNumbers();
    
      
    void clearItemSelectionBackground();
    
      
    void setItemSelectionBackground(QTreeWidgetItem* item, bool isParent);
    
      
    QList<QTreeWidgetItem*> getSelectedParentItems() const;
    
      
    void markQueuedTasksStatus();
    
      
    void restoreQueuedTasksStatus();
    
      
    void updateBatchButtonStates();
    
      
    bool isMultiSelectionMode() const;
    
      
    QString getTopSelectedTaskId() const;
    
      
    void scrollToTaskItem(QTreeWidgetItem* item);
    
    
    void updatePaginationWidget();
    void goToPage(int page);
    int getPageForTaskIndex(int index) const;
    void updateTaskListForCurrentPage();
    
    
    void setupArchiveTab();
    void loadArchiveTasks();
    void updateArchivePaginationWidget();
    void reloadArchiveAfterChange();
    void goToArchivePage(int page);
    void rebuildArchiveCurrentPage();
    QTreeWidgetItem* createTaskItem(const std::shared_ptr<Task>& task, int taskNo, QTreeWidget* tree);
    
      
    void ensureFileRecordsLoaded(const std::shared_ptr<Task>& task);
    
      
    void showFileDetailsLazy(const QString& taskId, const QStringList& destPaths,
                             ChecksumAlgorithm checksumAlgorithm, qint64 totalBytes,
                             const QList<SubTaskTimeRecord>& subTaskTimes = QList<SubTaskTimeRecord>());
    
      
    void showPendingTaskFiles(const std::shared_ptr<Task>& task);
    
    
    
    
    
    
    
    
    
    QPointer<TaskManager> m_taskManager;
    QPointer<TaskRepository> m_taskRepository;  
    SelectableTreeWidget* m_taskTree;
    TaskItemDelegate* m_itemDelegate;  
    ProgressView* m_progressView = nullptr;
    QLabel* m_summaryLabel;
    
    QPushButton* m_startBtn;
    QPushButton* m_removeBtn;
    
    
    QElapsedTimer m_lastDetailUpdateTimer;
    static constexpr int DETAIL_UPDATE_INTERVAL_MS = 500;  
    QElapsedTimer m_lastTimeColumnUpdateTimer;
    static constexpr int TIME_COLUMN_UPDATE_INTERVAL_MS = 1000;  

    
    static constexpr int CHILD_REFRESH_INTERVAL_MS = 200;
    QElapsedTimer m_childRefreshTimer;                
    QTimer* m_progressRefreshTimer = nullptr;         
    QSet<QString> m_pendingProgressTaskIds;           
    
    
    QTreeWidgetItem* m_previousSelectedItem = nullptr;
    
    
    QString m_lastDisplayedTaskId;

    
    QTreeWidgetItem* m_archivePendingDeselectItem = nullptr;

    
    QStringList m_savedTaskQueueTaskIds;
    QStringList m_savedArchiveTaskIds;
    int m_previousTabIndex = 0;
    
    
    QSet<QString> m_scanTriggered;

    
    QStringList m_executionQueue;
    bool m_batchExecutionActive = false;  
    QString m_batchCurrentTaskId;         

    
    std::atomic<bool> m_shuttingDown{false};

    
    
    
    std::shared_ptr<std::atomic<bool>> m_shutdownFlag = std::make_shared<std::atomic<bool>>(false);

    
    std::atomic<bool> m_cancelBgDeleteRequested{false};

    
    bool m_exitAfterRollback = false;

    
    std::atomic<int> m_bgDeleteCount{0};

    
    QList<QPointer<QProgressDialog>> m_dbOpDialogs;

    
    IndicatorDot* m_workspaceDot = nullptr;
    IndicatorDot* m_archiveDot = nullptr;
    bool m_workspaceDBActive = false;
    bool m_archiveDBActive = false;
    bool m_emailEnabled = true;

    
    QThread* m_hardDeleteThread = nullptr;
    QObject* m_hardDeleteWorker = nullptr;
    std::function<void()> m_hardDeleteCleanup;
    bool m_hardDeleteCancelling = false;  
    QPropertyAnimation* m_hardDeleteAnim = nullptr;  
    QDialog* m_hardDeleteDlg = nullptr;   

    
    QList<TaskSnapshot> m_taskSnapshots;              
    int m_batchCompletedCount = 0;                    
    
    
    bool m_batchLoading = false;
    
    
    QStringList m_selectedTaskIds;
    
    
    int m_tasksPerPage = 50;                   
    int m_currentPage = 0;                     
    int m_totalPages = 1;                      
    int m_totalTaskCount = 0;                  
    PaginationBar* m_paginationBar = nullptr;  
    
    
    VisibleTabWidget* m_tabWidget = nullptr;   
    QTimer* m_scrollBarHideTimer = nullptr;    
    bool m_scrollBarVisible = false;           
    QTimer* m_archiveScrollBarHideTimer = nullptr;  
    bool m_archiveScrollBarVisible = false;         
    QWidget* m_taskListContainer = nullptr;    
    QWidget* m_archiveContainer = nullptr;     
    QTreeWidget* m_archiveTree = nullptr;      
    int m_archivedTaskCount = 0;               
    bool m_archiveLoaded = false;              
    bool m_archivedTabVisible = true;          
    QLabel* m_archivePageInfoLabel = nullptr;  
    int m_archiveCurrentPage = 0;              
    int m_archiveTotalPages = 1;               
    PaginationBar* m_archivePaginationBar = nullptr;  
    
    
    QSplitter* m_splitter = nullptr;           
    
    
    LogViewDialog* m_logViewDialog = nullptr;

    
    void dbgLog(const QString& hypothesisId, const QString& location, const QString& msg, const QJsonObject& data = QJsonObject()) const;
    bool dbgItemInTree(QTreeWidgetItem* item) const;
    
};

#endif 

