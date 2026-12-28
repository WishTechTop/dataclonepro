/*
 * DataClonePro - Database Management Dialog
 * Displays shard files and allows deletion of non-active shards
 * Copyright (C) 2026
 */

#ifndef DBMANAGEMENTDIALOG_H
#define DBMANAGEMENTDIALOG_H

#include <QDialog>
#include <QSet>
#include <QFuture>
#include <functional>
#include <atomic>
#include <memory>

class QTableWidget;
class QPushButton;
class QLabel;
class QProgressBar;
class PaginationBar;

  
class DbManagementDialog : public QDialog
{
    Q_OBJECT

    
    friend class TestDbManagementDialog;

public:
    explicit DbManagementDialog(QWidget* parent = nullptr);
    ~DbManagementDialog() override;

    void shutdown();

     
    bool isCompacting() const { return m_compacting.load(); }

     
    void interruptCompaction();

      
    void setBackgroundDeleteChecker(std::function<bool()> checker);

     
    static bool isLockedOut();

signals:
     
    void shardDeleted();

public slots:
    void refreshShardList();

private slots:
    void onDeleteShard();
    void onShardDeleteFinished(bool success, const QString& filePath, const QString& errorMsg);
    void onCompactDatabase();

private:
    void setupUI();
    void updatePagination();
    void goToPage(int page);
    void refreshTableView();
    QString formatFileSize(qint64 bytes) const;
     
    void updateDeleteBtnForSelection();
      
    void updateCompactBtnForSelection();
    
    void refreshShardListAsync();
    void onDeleteShardImpl(const QString& filePath, const QString& fileName);
#ifdef Q_OS_MAC
    void verifyMacPasswordAsync(const QString& filePath, const QString& fileName,
                                const QString& password, bool isEmptyPassword);
#endif

protected:
    void closeEvent(QCloseEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

     
    static void recordFailedAttempt();
     
    static int remainingAttempts();

    struct ShardTaskStats {
        int archivedCount = 0;
        int nonArchivedCount = 0;
        int totalCount = 0;
        QString earliestDate;
        QString latestDate;
        QSet<QString> workspaceTaskIds;   
        QSet<QString> archivedTaskIds;    
        bool queryFailed = false;
    };
    ShardTaskStats queryShardTaskStats(const QString& filePath) const;

    struct ShardRow {
        QString filePath;
        QString fileName;
        QString sizeStr;
        QString createdStr;
        int archivedCount;
        int nonArchivedCount;
        int totalCount;
        QString timeSpan;
        bool isActive = false;
        bool isWriteTerminated = false;
        bool queryFailed = false;
    };

    QTableWidget* m_shardTable = nullptr;
    QPushButton* m_deleteBtn = nullptr;
    QPushButton* m_compactBtn = nullptr;
    QLabel* m_totalSizeLabel = nullptr;
    QLabel* m_taskSummaryLabel = nullptr;
    QLabel* m_bgDeleteWarningLabel = nullptr;
    QLabel* m_deletingProgressLabel = nullptr;
    QProgressBar* m_compactProgress = nullptr;
    QTimer* m_bgCheckTimer = nullptr;

    
    static const int PAGE_SIZE = 10;
    PaginationBar* m_paginationBar = nullptr;

    QList<ShardRow> m_allRows;
    int m_currentPage = 0;
    int m_totalPages = 1;

    
    std::function<bool()> m_bgDeleteChecker;

    bool m_verifying = false;
    bool m_deleting = false;
    std::atomic<bool> m_compacting{false};
    QFuture<void> m_compactFuture;
    std::shared_ptr<std::atomic<bool>> m_compactCancelRequested;
    quint64 m_compactGeneration = 0;
    std::atomic<bool> m_shuttingDown{false};
    
    std::atomic<bool> m_refreshing{false};
    std::atomic<bool> m_refreshPending{false};
    struct PendingDeleteInfo {
        QString filePath;
        QString fileName;
    };
    PendingDeleteInfo m_pendingDeleteInfo;
};

#endif 
