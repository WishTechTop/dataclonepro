/*
 * DataClonePro - Database Management Dialog Implementation
 * Copyright (C) 2026
 */

#include "dbmanagementdialog.h"
#include "darkwindow.h"
#include "paginationutils.h"
#include "core/shardmanager.h"
#include "core/databasemanager.h"

#include <QTableWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QThreadPool>
#include <QTimer>
#include <QPushButton>
#include <memory>
#include <QHeaderView>
#include <QMessageBox>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QInputDialog>
#include <QLineEdit>
#include <QProcess>
#include <QDate>

#ifdef Q_OS_WIN
#include <windows.h>
#define SECURITY_WIN32
#include <security.h>
#include <secext.h>
#endif
#include <QSqlError>
#include <QProgressBar>
#include <QCloseEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QtConcurrent>
#include <QPointer>
#include <QSqlDriver>
#include <sqlite3.h>

#ifdef Q_OS_WIN
static bool verifyWindowsPasswordSspi(const wchar_t* username, const QString& password)
{
	SEC_WINNT_AUTH_IDENTITY_W authIdentity = {};
	authIdentity.User = const_cast<unsigned short*>(reinterpret_cast<const unsigned short*>(username));
	authIdentity.UserLength = static_cast<unsigned long>(wcslen(username));

	const wchar_t domain[] = L".";
	authIdentity.Domain = const_cast<unsigned short*>(reinterpret_cast<const unsigned short*>(domain));
	authIdentity.DomainLength = 1;

	authIdentity.Password = const_cast<unsigned short*>(reinterpret_cast<const unsigned short*>(password.utf16()));
	authIdentity.PasswordLength = static_cast<unsigned long>(password.length());
	authIdentity.Flags = SEC_WINNT_AUTH_IDENTITY_UNICODE;

	CredHandle hCredClient = {}, hCredServer = {};
	TimeStamp tsExpiry;

	wchar_t ntlmPackage[] = L"NTLM";

	SECURITY_STATUS status = AcquireCredentialsHandleW(
		NULL, ntlmPackage, SECPKG_CRED_OUTBOUND,
		NULL, &authIdentity, NULL, NULL,
		&hCredClient, &tsExpiry);
	if (status != SEC_E_OK) return false;

	status = AcquireCredentialsHandleW(
		NULL, ntlmPackage, SECPKG_CRED_INBOUND,
		NULL, NULL, NULL, NULL,
		&hCredServer, &tsExpiry);
	if (status != SEC_E_OK) {
		FreeCredentialsHandle(&hCredClient);
		return false;
	}

	bool authenticated = false;
	CtxtHandle hCtxClient = {}, hCtxServer = {};

	SecBuffer secBuf1 = {0, SECBUFFER_TOKEN, NULL};
	SecBufferDesc secBufDesc1 = {SECBUFFER_VERSION, 1, &secBuf1};
	ULONG attr1 = 0;

	status = InitializeSecurityContextW(
		&hCredClient, NULL, const_cast<LPWSTR>(L""),
		ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_CONNECTION,
		0, SECURITY_NATIVE_DREP,
		NULL, 0,
		&hCtxClient, &secBufDesc1,
		&attr1, &tsExpiry);

	if (status == SEC_I_CONTINUE_NEEDED) {
		SecBuffer secBuf2 = {0, SECBUFFER_TOKEN, NULL};
		SecBufferDesc secBufDesc2 = {SECBUFFER_VERSION, 1, &secBuf2};
		ULONG attr2 = 0;

		status = AcceptSecurityContext(
			&hCredServer, NULL,
			&secBufDesc1,
			ASC_REQ_ALLOCATE_MEMORY | ASC_REQ_CONNECTION,
			SECURITY_NATIVE_DREP,
			&hCtxServer,
			&secBufDesc2,
			&attr2, &tsExpiry);

		if (status == SEC_I_CONTINUE_NEEDED) {
			SecBuffer secBuf3 = {0, SECBUFFER_TOKEN, NULL};
			SecBufferDesc secBufDesc3 = {SECBUFFER_VERSION, 1, &secBuf3};
			ULONG attr3 = 0;

			status = InitializeSecurityContextW(
				&hCredClient, &hCtxClient, const_cast<LPWSTR>(L""),
				ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_CONNECTION,
				0, SECURITY_NATIVE_DREP,
				&secBufDesc2,
				0,
				&hCtxClient, &secBufDesc3,
				&attr3, &tsExpiry);

			if (status == SEC_E_OK) {
				SecBuffer secBuf4 = {0, SECBUFFER_TOKEN, NULL};
				SecBufferDesc secBufDesc4 = {SECBUFFER_VERSION, 1, &secBuf4};
				ULONG attr4 = 0;

				status = AcceptSecurityContext(
					&hCredServer, &hCtxServer,
					&secBufDesc3,
					ASC_REQ_ALLOCATE_MEMORY | ASC_REQ_CONNECTION,
					SECURITY_NATIVE_DREP,
					&hCtxServer,
					&secBufDesc4,
					&attr4, &tsExpiry);

				authenticated = (status == SEC_E_OK);
				FreeContextBuffer(secBuf4.pvBuffer);
			}

			FreeContextBuffer(secBuf3.pvBuffer);
		}

		FreeContextBuffer(secBuf2.pvBuffer);
	}

	FreeContextBuffer(secBuf1.pvBuffer);
	DeleteSecurityContext(&hCtxClient);
	DeleteSecurityContext(&hCtxServer);
	FreeCredentialsHandle(&hCredClient);
	FreeCredentialsHandle(&hCredServer);

	return authenticated;
}
#endif



static std::atomic<sqlite3*> g_currentVacuumHandle{nullptr};

DbManagementDialog::DbManagementDialog(QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Database Management"));
    setMinimumSize(1050, 500);
    setupUI();
    installDarkBackground(this);
    refreshShardList();

    connect(&ShardManager::instance(), &ShardManager::shardDeleteFinished,
            this, &DbManagementDialog::onShardDeleteFinished);
}

DbManagementDialog::~DbManagementDialog()
{
    shutdown();
    
    
    if (m_compactFuture.isValid()) {
        m_compactFuture.waitForFinished();
    }
}

void DbManagementDialog::setBackgroundDeleteChecker(std::function<bool()> checker)
{
    m_bgDeleteChecker = checker;
}

void DbManagementDialog::shutdown()
{
    m_shuttingDown.store(true, std::memory_order_release);
    if (m_compacting.load(std::memory_order_acquire)) {
        if (m_compactCancelRequested) {
            m_compactCancelRequested->store(true, std::memory_order_release);
        }
        interruptCompaction();
    }
    if (m_bgCheckTimer) {
        m_bgCheckTimer->stop();
    }
    close();
}

void DbManagementDialog::interruptCompaction()
{
    sqlite3* handle = g_currentVacuumHandle.load();
    if (handle) {
        sqlite3_interrupt(handle);
        qDebug() << "DbManagementDialog: Interrupted ongoing VACUUM via sqlite3_interrupt()";
    }
}

void DbManagementDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(16, 16, 16, 16);
    mainLayout->setSpacing(12);

    
    QHBoxLayout* infoLayout = new QHBoxLayout();
    infoLayout->setContentsMargins(0, 0, 0, 0);
    infoLayout->setSpacing(0);
    m_totalSizeLabel = new QLabel(this);
    m_totalSizeLabel->setFixedWidth(540);  
    m_totalSizeLabel->setStyleSheet("color: #969696; font-size: 10pt; padding: 4px 0;");
    infoLayout->addWidget(m_totalSizeLabel);
    m_taskSummaryLabel = new QLabel(this);
    m_taskSummaryLabel->setStyleSheet("color: #969696; font-size: 10pt; padding: 4px 0;");
    infoLayout->addWidget(m_taskSummaryLabel);
    infoLayout->addStretch();

    
    m_compactBtn = new QPushButton(tr("Compact db"), this);
    m_compactBtn->setObjectName(QStringLiteral("compactDbBtn"));
    m_compactBtn->setFixedWidth(120);
    m_compactBtn->setToolTip(tr("Reclaim database space;\nplease be patient with large files."));
    connect(m_compactBtn, &QPushButton::clicked, this, &DbManagementDialog::onCompactDatabase);
    infoLayout->addWidget(m_compactBtn);

    mainLayout->addLayout(infoLayout);

    
    m_shardTable = new QTableWidget(this);
    m_shardTable->setColumnCount(7);
    m_shardTable->setHorizontalHeaderLabels({
        tr("File Name"),
        tr("Size"),
        tr("Created"),
        tr("Workspace"),
        tr("Archive"),
        tr("Total"),
        tr("Time Span")
    });
    m_shardTable->setAlternatingRowColors(true);
    m_shardTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_shardTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_shardTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_shardTable->setTextElideMode(Qt::ElideRight);
    m_shardTable->verticalHeader()->setVisible(false);

    
    m_shardTable->setStyleSheet(R"(
        QTableWidget::item:hover {
            background-color: transparent;
        }
        QTableWidget::item:selected {
            background-color: #6e4c9e;
        }
        QScrollBar:vertical {
            background-color: #1e1e1e;
            border: none;
            width: 10px;
        }
        QScrollBar::handle:vertical {
            background-color: #555555;
            border-radius: 5px;
            min-height: 30px;
        }
        QScrollBar::handle:vertical:hover {
            background-color: #666666;
        }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
            height: 0px;
        }
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {
            background: none;
        }
        QScrollBar:horizontal {
            background-color: #1e1e1e;
            border: none;
            height: 10px;
        }
        QScrollBar::handle:horizontal {
            background-color: #555555;
            border-radius: 5px;
            min-width: 30px;
        }
        QScrollBar::handle:horizontal:hover {
            background-color: #666666;
        }
        QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {
            width: 0px;
        }
        QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal {
            background: none;
        }
    )");

    QHeaderView* header = m_shardTable->horizontalHeader();
    header->setStretchLastSection(true);
    header->setDefaultAlignment(Qt::AlignCenter);
    header->resizeSection(0, 300);
    header->resizeSection(1, 90);
    header->resizeSection(2, 150);
    header->resizeSection(3, 70);
    header->resizeSection(4, 70);
    header->resizeSection(5, 70);

    mainLayout->addWidget(m_shardTable, 1);

    
    m_paginationBar = new PaginationBar(this);
    m_paginationBar->setObjectName("dbMgmtPagination");
    m_paginationBar->setStyleSheet(
        "#dbMgmtPagination { background-color: #252526; border-top: 1px solid #3c3c3c; }");
    m_paginationBar->setGoToPageCallback([this](int page) { goToPage(page); });
    m_paginationBar->resetDisabled();
    mainLayout->addWidget(m_paginationBar);

    
    m_bgDeleteWarningLabel = new QLabel(this);
    m_bgDeleteWarningLabel->setText(tr("Tasks are being deleted in the background. The counts shown may not be current. Please check back shortly."));
    m_bgDeleteWarningLabel->setAlignment(Qt::AlignCenter);
    m_bgDeleteWarningLabel->setStyleSheet("color: #e8a855; font-size: 11px;");
    m_bgDeleteWarningLabel->setVisible(false);

    
    QHBoxLayout* buttonLayout = new QHBoxLayout();

    m_deleteBtn = new QPushButton(tr("Delete"), this);
    m_deleteBtn->setObjectName(QStringLiteral("deleteShardBtn"));
    m_deleteBtn->setEnabled(false);
    connect(m_deleteBtn, &QPushButton::clicked, this, &DbManagementDialog::onDeleteShard);
    buttonLayout->addWidget(m_deleteBtn);

    buttonLayout->addStretch(1);

    
    m_compactProgress = new QProgressBar(this);
    m_compactProgress->setFixedHeight(18);
    m_compactProgress->setMinimumWidth(300);
    m_compactProgress->setMaximumWidth(400);
    m_compactProgress->setTextVisible(true);
    m_compactProgress->setFormat(tr("Compacting %p%"));
    m_compactProgress->setVisible(false);
    m_compactProgress->setStyleSheet(
        "QProgressBar { border: 1px solid #3c3c3c; border-radius: 4px; "
        "background-color: #2d2d2d; text-align: center; color: #cccccc; }"
        "QProgressBar::chunk { background-color: #7c4dff; border-radius: 3px; }");
    buttonLayout->addWidget(m_compactProgress, 0, Qt::AlignVCenter | Qt::AlignHCenter);

    m_deletingProgressLabel = new QLabel(this);
    m_deletingProgressLabel->setText(tr("Deleting shard file, please wait..."));
    m_deletingProgressLabel->setAlignment(Qt::AlignCenter);
    m_deletingProgressLabel->setStyleSheet("color: #e8a855; font-size: 11px;");
    m_deletingProgressLabel->setVisible(false);
    buttonLayout->addWidget(m_deletingProgressLabel, 0, Qt::AlignVCenter | Qt::AlignHCenter);

    buttonLayout->addWidget(m_bgDeleteWarningLabel, 0, Qt::AlignVCenter | Qt::AlignHCenter);

    buttonLayout->addStretch(1);

    QPushButton* closeBtn = new QPushButton(tr("Close"), this);
    closeBtn->setFixedWidth(100);
    
    
    connect(closeBtn, &QPushButton::clicked, this, &QWidget::close);
    buttonLayout->addWidget(closeBtn);

    mainLayout->addLayout(buttonLayout);

    
    connect(m_shardTable, &QTableWidget::itemSelectionChanged, this, [this]() {
        updateDeleteBtnForSelection();
        updateCompactBtnForSelection();
    });

    
    m_bgCheckTimer = new QTimer(this);
    m_bgCheckTimer->setInterval(500);
    connect(m_bgCheckTimer, &QTimer::timeout, this, [this]() {
        
        bool bgBusy = m_bgDeleteChecker ? m_bgDeleteChecker()
                     : (QThreadPool::globalInstance()->activeThreadCount() > 0);
        if (!bgBusy && m_bgDeleteWarningLabel->isVisible()) {
            
            m_bgCheckTimer->stop();
            refreshShardList();
        }
    });
}

void DbManagementDialog::closeEvent(QCloseEvent* event)
{
    
    
    
    if (m_shuttingDown.load(std::memory_order_acquire)) {
        event->accept();
        return;
    }

    if (m_deleting) {
        QMessageBox::information(this, tr("Please Wait"),
            tr("A shard file is being deleted. Please wait until the operation completes."));
        event->ignore();
        return;
    }

    if (m_compacting.load(std::memory_order_acquire)) {
        
        if (m_compactCancelRequested) {
            m_compactCancelRequested->store(true, std::memory_order_release);
        }
        interruptCompaction();  
    }

    m_shuttingDown.store(true, std::memory_order_release);
    event->accept();
}

void DbManagementDialog::showEvent(QShowEvent* event)
{
    m_shuttingDown.store(false, std::memory_order_release);
    QDialog::showEvent(event);
    refreshShardList();
}

void DbManagementDialog::keyPressEvent(QKeyEvent* event)
{
    
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
        && qobject_cast<QLineEdit*>(focusWidget())) {
        event->accept();
        return;
    }
    QDialog::keyPressEvent(event);
}

void DbManagementDialog::refreshShardList()
{
    
    refreshShardListAsync();
}

void DbManagementDialog::refreshShardListAsync()
{
    
    if (m_shuttingDown.load(std::memory_order_acquire)) return;

    
    if (m_refreshing.exchange(true, std::memory_order_acq_rel)) {
        m_refreshPending.store(true, std::memory_order_release);
        return;
    }
    m_refreshPending.store(false, std::memory_order_release);

    QPointer<DbManagementDialog> safeThis(this);

    (void)QtConcurrent::run([safeThis]() {
        ShardManager::ThreadDbScope dbScope;
        if (!safeThis || safeThis->m_shuttingDown.load(std::memory_order_acquire)) {
            if (safeThis) safeThis->m_refreshing.store(false, std::memory_order_release);
            return;
        }

        
        ShardManager& sm = ShardManager::instance();
        sm.refreshAllShardFileSizes();
        QList<ShardManager::ShardInfo> allShards = sm.getAllShardInfo();

        QList<ShardRow> rows;
        rows.reserve(allShards.size());
        QSet<QString> allWorkspaceIds;
        QSet<QString> allArchivedIds;

        for (const auto& shard : allShards) {
            QFileInfo fi(shard.filePath);
            if (fi.fileName().compare("dataclonepro_base.db", Qt::CaseInsensitive) == 0) continue;

            ShardTaskStats stats = safeThis->queryShardTaskStats(shard.filePath);
            
            
            for (const QString& id : stats.workspaceTaskIds) {
                if (!allWorkspaceIds.contains(id)) {
                    allWorkspaceIds.insert(id);
                    ++stats.nonArchivedCount;
                }
            }
            for (const QString& id : stats.archivedTaskIds) {
                if (!allArchivedIds.contains(id)) {
                    allArchivedIds.insert(id);
                    ++stats.archivedCount;
                }
            }
            stats.totalCount = stats.nonArchivedCount + stats.archivedCount;

            ShardRow row;
            row.filePath = shard.filePath;
            row.isWriteTerminated = shard.isWriteTerminated;
            
            row.fileName = fi.fileName();
            row.isActive = shard.isActive;
            row.sizeStr = safeThis->formatFileSize(shard.fileSize);
            row.createdStr = shard.createdAt.isValid()
                ? shard.createdAt.toString("yyyy-MM-dd HH:mm:ss") : QStringLiteral("-");
            row.archivedCount = stats.archivedCount;
            row.nonArchivedCount = stats.nonArchivedCount;
            row.totalCount = stats.totalCount;
            row.queryFailed = stats.queryFailed;
            if (!stats.earliestDate.isEmpty() && !stats.latestDate.isEmpty()) {
                row.timeSpan = (stats.earliestDate == stats.latestDate)
                    ? stats.earliestDate
                    : stats.earliestDate + " ~ " + stats.latestDate;
            } else {
                row.timeSpan = QStringLiteral("-");
            }
            rows.append(row);
        }

        qint64 totalSize = sm.getTotalSize();
        int deletableCount = 0;
        for (const auto& row : rows) {
            if (!row.isActive) ++deletableCount;
        }
        int failedShardCount = 0;
        for (const auto& row : rows) {
            if (row.queryFailed) ++failedShardCount;
        }
        int totalActive = allWorkspaceIds.size();
        int totalArchived = allArchivedIds.size();
        int totalTasks = totalActive + totalArchived;

        
        QMetaObject::invokeMethod(safeThis.data(), [safeThis, rows, totalSize, deletableCount,
                                                     totalActive, totalArchived, totalTasks, failedShardCount]() {
            if (!safeThis || safeThis->m_shuttingDown.load(std::memory_order_acquire)) {
                if (safeThis) safeThis->m_refreshing.store(false, std::memory_order_release);
                return;
            }

            
            for (auto& row : const_cast<QList<ShardRow>&>(rows)) {
                if (row.isActive) {
                    row.fileName = row.fileName + DbManagementDialog::tr(" (Active)");
                }
            }

            safeThis->m_allRows = rows;
            safeThis->m_totalSizeLabel->setText(
                DbManagementDialog::tr("Total database size: %1  |  Shard files: %2  |  Deletable: %3")
                    .arg(safeThis->formatFileSize(totalSize))
                    .arg(safeThis->m_allRows.size())
                    .arg(deletableCount));
            QString taskSummary = DbManagementDialog::tr("Workspace Tasks: %1  |  Archive Tasks: %2  |  Total Tasks: %3")
                    .arg(totalActive).arg(totalArchived).arg(totalTasks);
            if (failedShardCount > 0) {
                taskSummary += DbManagementDialog::tr("  |  Query failed: %1 shard(s), counts incomplete")
                    .arg(failedShardCount);
            }
            safeThis->m_taskSummaryLabel->setText(taskSummary);

            safeThis->m_totalPages = qMax(1, (safeThis->m_allRows.size() + PAGE_SIZE - 1) / PAGE_SIZE);
            if (safeThis->m_currentPage >= safeThis->m_totalPages) {
                safeThis->m_currentPage = safeThis->m_totalPages - 1;
            }
            bool showPagination = (safeThis->m_allRows.size() > PAGE_SIZE);
            if (!showPagination) safeThis->m_paginationBar->resetDisabled();
            safeThis->updatePagination();
            safeThis->refreshTableView();

            
            bool bgBusy = safeThis->m_bgDeleteChecker ? safeThis->m_bgDeleteChecker()
                         : (QThreadPool::globalInstance()->activeThreadCount() > 0);
            safeThis->m_bgDeleteWarningLabel->setVisible(bgBusy);
            if (bgBusy) {
                safeThis->m_deleteBtn->setEnabled(false);
                safeThis->m_compactBtn->setEnabled(false);
                if (!safeThis->m_bgCheckTimer->isActive()) safeThis->m_bgCheckTimer->start();
            } else {
                safeThis->m_bgCheckTimer->stop();
                safeThis->updateDeleteBtnForSelection();
                safeThis->updateCompactBtnForSelection();
            }

            
            safeThis->m_refreshing.store(false, std::memory_order_release);
            if (safeThis->m_refreshPending.exchange(false, std::memory_order_acq_rel)) {
                QMetaObject::invokeMethod(safeThis.data(), [safeThis]() {
                    if (safeThis) safeThis->refreshShardListAsync();
                }, Qt::QueuedConnection);
            }
        }, Qt::QueuedConnection);
    });
}

void DbManagementDialog::goToPage(int page)
{
    page = qBound(0, page, m_totalPages - 1);
    if (page == m_currentPage) return;
    m_currentPage = page;
    updatePagination();
    refreshTableView();
}

void DbManagementDialog::updatePagination()
{
    m_paginationBar->updateState(m_currentPage, m_totalPages);

    int startIdx = m_currentPage * PAGE_SIZE;
    int endIdx = qMin(startIdx + PAGE_SIZE, m_allRows.size());
    m_paginationBar->setInfoText(tr("Showing %1-%2 of %3")
        .arg(startIdx + 1).arg(endIdx).arg(m_allRows.size()));
}

void DbManagementDialog::refreshTableView()
{
    int startIdx = m_currentPage * PAGE_SIZE;
    int endIdx = qMin(startIdx + PAGE_SIZE, m_allRows.size());
    int rowCount = endIdx - startIdx;

    
    m_shardTable->clearSelection();
    m_shardTable->setRowCount(rowCount);

    for (int i = 0; i < rowCount; ++i) {
        const ShardRow& row = m_allRows[startIdx + i];

        auto* nameItem = new QTableWidgetItem(row.fileName);
        nameItem->setData(Qt::UserRole, row.filePath);
        nameItem->setToolTip(row.fileName);
        m_shardTable->setItem(i, 0, nameItem);

        auto* sizeItem = new QTableWidgetItem(row.sizeStr);
        sizeItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_shardTable->setItem(i, 1, sizeItem);

        auto* dateItem = new QTableWidgetItem(row.createdStr);
        dateItem->setTextAlignment(Qt::AlignCenter);
        m_shardTable->setItem(i, 2, dateItem);

        const QString countError = tr("Task count query failed; counts and totals are incomplete.");
        auto* activeItem = new QTableWidgetItem(row.queryFailed ? tr("N/A") : QString::number(row.nonArchivedCount));
        activeItem->setTextAlignment(Qt::AlignCenter);
        if (row.queryFailed) activeItem->setToolTip(countError);
        m_shardTable->setItem(i, 3, activeItem);

        auto* archivedItem = new QTableWidgetItem(row.queryFailed ? tr("N/A") : QString::number(row.archivedCount));
        archivedItem->setTextAlignment(Qt::AlignCenter);
        if (row.queryFailed) archivedItem->setToolTip(countError);
        m_shardTable->setItem(i, 4, archivedItem);

        auto* totalItem = new QTableWidgetItem(row.queryFailed ? tr("N/A") : QString::number(row.totalCount));
        totalItem->setTextAlignment(Qt::AlignCenter);
        if (row.queryFailed) totalItem->setToolTip(countError);
        m_shardTable->setItem(i, 5, totalItem);

        auto* spanItem = new QTableWidgetItem(row.timeSpan);
        spanItem->setTextAlignment(Qt::AlignCenter);
        m_shardTable->setItem(i, 6, spanItem);

        
        if (row.isActive) {
            QColor activeColor(78, 60, 110);  
            for (int col = 0; col < m_shardTable->columnCount(); ++col) {
                if (auto* item = m_shardTable->item(i, col)) {
                    item->setBackground(activeColor);
                }
            }
        }
    }

    m_deleteBtn->setEnabled(false);
    updateCompactBtnForSelection();
}

void DbManagementDialog::updateDeleteBtnForSelection()
{
    if (!m_deleteBtn) return;
    if (m_verifying || m_deleting
        || m_compacting.load(std::memory_order_acquire)
        || m_shuttingDown.load(std::memory_order_acquire)
        || (m_bgDeleteWarningLabel && m_bgDeleteWarningLabel->isVisible())) {
        m_deleteBtn->setEnabled(false);
        return;
    }

    const int row = (m_shardTable && !m_shardTable->selectedItems().isEmpty())
        ? m_shardTable->currentRow() : -1;
    const int dataIdx = m_currentPage * PAGE_SIZE + row;
    m_deleteBtn->setEnabled(row >= 0 && dataIdx < m_allRows.size()
                            && !m_allRows[dataIdx].isActive);
}

void DbManagementDialog::updateCompactBtnForSelection()
{
    if (!m_compactBtn) return;
    if (m_verifying) {
        m_compactBtn->setEnabled(false);
        return;
    }
    
    if (m_compacting.load(std::memory_order_acquire) || m_deleting ||
        m_shuttingDown.load(std::memory_order_acquire)) {
        return;
    }
    
    if (m_bgDeleteWarningLabel && m_bgDeleteWarningLabel->isVisible()) {
        m_compactBtn->setEnabled(false);
        return;
    }

    const int row = m_shardTable ? m_shardTable->currentRow() : -1;
    if (row < 0) {
        
        m_compactBtn->setEnabled(true);
        m_compactBtn->setToolTip(tr("Reclaim database space;\nplease be patient with large files."));
        return;
    }

    const int dataIdx = m_currentPage * PAGE_SIZE + row;
    const bool activeSelected = (dataIdx < m_allRows.size() && m_allRows[dataIdx].isActive);
    
    m_compactBtn->setEnabled(!activeSelected);
    if (!activeSelected) {
        m_compactBtn->setToolTip(tr("Reclaim database space;\nplease be patient with large files."));
    }
}

DbManagementDialog::ShardTaskStats DbManagementDialog::queryShardTaskStats(const QString& filePath) const
{
    ShardTaskStats stats;

    
    
    
    
    
    QString tempConnName;
    {
        QSqlDatabase tempDb = ShardManager::instance().createTemporaryConnection(filePath, "dbmgmt");
        if (!tempDb.isValid() || !tempDb.isOpen()) {
            qWarning() << "DbManagementDialog: Failed to create temporary connection for shard:" << filePath;
            stats.queryFailed = true;
            return stats;
        }
        tempConnName = tempDb.connectionName();
    } 

    {
        QSqlDatabase db = QSqlDatabase::database(tempConnName);
        if (!db.isValid() || !db.isOpen()) {
            qWarning() << "DbManagementDialog: Invalid temporary connection for shard:" << filePath
                       << "connName:" << tempConnName;
            ShardManager::instance().releaseTemporaryConnection(tempConnName);
            stats.queryFailed = true;
            return stats;
        }

        QSqlQuery q(db);

        
        if (q.exec("SELECT id FROM tasks WHERE is_deleted = 0 AND is_archived = 0")) {
            while (q.next()) {
                stats.workspaceTaskIds.insert(q.value(0).toString());
            }
        } else {
            stats.queryFailed = true;
            qWarning() << "DbManagementDialog: Failed to query workspace task IDs:" << filePath
                       << q.lastError().text();
        }
        if (q.exec("SELECT id FROM tasks WHERE is_deleted = 0 AND is_archived = 1")) {
            while (q.next()) {
                stats.archivedTaskIds.insert(q.value(0).toString());
            }
        } else {
            stats.queryFailed = true;
            qWarning() << "DbManagementDialog: Failed to query archived task IDs:" << filePath
                       << q.lastError().text();
        }

        
        
        
        
        if (q.exec(
                "SELECT MIN(CASE WHEN length(created_at) >= 20 AND substr(created_at, 11, 1) = 'T' AND (substr(created_at, -1, 1) = 'Z' OR (length(created_at) >= 25 AND substr(created_at, -6, 1) IN ('+', '-'))) "
                "            THEN date(created_at, 'localtime') ELSE date(created_at) END), "
                "       MAX(CASE WHEN length(created_at) >= 20 AND substr(created_at, 11, 1) = 'T' AND (substr(created_at, -1, 1) = 'Z' OR (length(created_at) >= 25 AND substr(created_at, -6, 1) IN ('+', '-'))) "
                "            THEN date(created_at, 'localtime') ELSE date(created_at) END) "
                "FROM tasks WHERE is_deleted = 0") && q.next()) {
            stats.earliestDate = q.value(0).toString();
            stats.latestDate = q.value(1).toString();
        }
    } 

    
    if (!tempConnName.isEmpty()) {
        ShardManager::instance().releaseTemporaryConnection(tempConnName);
    }

    return stats;
}

void DbManagementDialog::onCompactDatabase()
{
    if (!m_compactBtn || !m_compactBtn->isEnabled()) return;
    auto backgroundDeleteRunning = [this]() {
        return (m_bgDeleteChecker && m_bgDeleteChecker())
            || (m_bgDeleteWarningLabel && m_bgDeleteWarningLabel->isVisible());
    };
    if (m_verifying || m_compacting.load(std::memory_order_acquire) || m_deleting || backgroundDeleteRunning()) {
        m_compactBtn->setEnabled(false);
        return;
    }

    
    {
        QMessageBox msgBox(this);
        msgBox.setWindowTitle(tr("Compact Database"));
        msgBox.setText(tr("Reclaim database space;\nplease be patient with large files."));
        msgBox.setIcon(QMessageBox::Question);
        QPushButton* yesBtn = msgBox.addButton(tr("Yes"), QMessageBox::YesRole);
        QPushButton* noBtn = msgBox.addButton(tr("No"), QMessageBox::NoRole);
        msgBox.setDefaultButton(noBtn);
        yesBtn->setFixedWidth(120);
        noBtn->setFixedWidth(120);
        msgBox.exec();
        if (msgBox.clickedButton() != yesBtn) return;
    }

    
    if (m_verifying || m_compacting.load(std::memory_order_acquire) || m_deleting || backgroundDeleteRunning()) {
        m_compactBtn->setEnabled(false);
        return;
    }

    auto& sm = ShardManager::instance();

    
    QList<ShardManager::ShardInfo> shards = sm.getAllShardInfo();
    QStringList inactivePaths;
    for (const auto& shard : shards) {
        if (!shard.isActive && QFile::exists(shard.filePath)) {
            inactivePaths.append(shard.filePath);
        }
    }

    if (inactivePaths.isEmpty()) {
        QMessageBox::information(this, tr("Compact Database"),
            tr("No inactive shards to compact."));
        return;
    }

    
    const quint64 generation = ++m_compactGeneration;
    auto cancelRequested = std::make_shared<std::atomic<bool>>(false);
    m_compactCancelRequested = cancelRequested;
    m_compacting.store(true, std::memory_order_release);
    m_compactBtn->setEnabled(false);
    m_compactBtn->setText(tr("Compacting..."));
    m_deleteBtn->setEnabled(false);

    
    m_compactProgress->setRange(0, 1000);
    m_compactProgress->setValue(0);
    m_compactProgress->setVisible(true);

    QPointer<DbManagementDialog> safeThis(this);

    m_compactFuture = QtConcurrent::run([safeThis, inactivePaths, cancelRequested, generation]() {
        ShardManager::ThreadDbScope dbScope;
        int compacted = 0;
        int failed = 0;
        int skipped = 0;
        int totalShards = inactivePaths.size();

        
        qint64 totalSize = 0;
        QList<qint64> fileSizes;
        fileSizes.reserve(totalShards);
        for (const QString& path : inactivePaths) {
            qint64 size = QFileInfo(path).size();
            fileSizes.append(size);
            totalSize += size;
        }
        
        QList<int> cumulativePermille;
        cumulativePermille.reserve(totalShards + 1);
        cumulativePermille.append(0);
        if (totalSize > 0) {
            qint64 accumulated = 0;
            for (int i = 0; i < totalShards; ++i) {
                accumulated += fileSizes[i];
                cumulativePermille.append((int)(accumulated * 1000.0 / totalSize));
            }
        } else {
            
            for (int i = 0; i < totalShards; ++i) {
                cumulativePermille.append((int)(1000.0 * (i + 1) / totalShards));
            }
        }
        
        cumulativePermille[totalShards] = 1000;

        for (int i = 0; i < totalShards; ++i) {
            if (cancelRequested->load(std::memory_order_acquire)) break;

            const QString& filePath = inactivePaths[i];
            QString normalizedPath = ShardManager::normalizePath(filePath);

            
            int basePermille = cumulativePermille[i];
            int nextBasePermille = cumulativePermille[i + 1];

            
            auto& sm = ShardManager::instance();
            int closedCount = sm.closeShardConnections(normalizedPath);
            qDebug() << "DbManagementDialog: Closed" << closedCount << "connections for VACUUM:" << filePath;

            int phase1Permille = basePermille + (nextBasePermille - basePermille) * 20 / 100;
            if (safeThis) {
                QMetaObject::invokeMethod(safeThis, [safeThis, phase1Permille]() {
                    if (!safeThis) return;
                    safeThis->m_compactProgress->setValue(phase1Permille);
                }, Qt::QueuedConnection);
            }

            
            QThread::msleep(100);
            if (cancelRequested->load(std::memory_order_acquire)) {
                
                
                
                QMetaObject::invokeMethod(QCoreApplication::instance(), [normalizedPath]() {
                    ShardManager::instance().reopenShardConnection(normalizedPath);
                }, Qt::QueuedConnection);
                break;
            }

            
            
            int vacuumStartPermille = phase1Permille;
            int vacuumEndPermille = basePermille + (nextBasePermille - basePermille) * 95 / 100;
            std::shared_ptr<std::atomic<int>> vacuumProgress(new std::atomic<int>(vacuumStartPermille));

            
            QTimer* progressTimer = nullptr;
            if (safeThis) {
                
                
                
                auto timerPtr = std::make_shared<QTimer*>(nullptr);
                auto createDone = std::make_shared<std::atomic<bool>>(false);
                QMetaObject::invokeMethod(safeThis, [safeThis, timerPtr, vacuumProgress, vacuumEndPermille, createDone]() {
                    if (!safeThis) { createDone->store(true, std::memory_order_release); return; }
                    
                    *timerPtr = new QTimer(safeThis.data());
                    (*timerPtr)->setInterval(300);
                    QObject::connect(*timerPtr, &QTimer::timeout, safeThis, [safeThis, vacuumProgress, vacuumEndPermille]() {
                        if (!safeThis) return;
                        int current = vacuumProgress->load();
                        if (current < vacuumEndPermille) {
                            
                            int remaining = vacuumEndPermille - current;
                            
                            int step = (remaining > 50) ? qMax(1, remaining / 30) : 1;
                            int newVal = qMin(current + step, vacuumEndPermille);
                            vacuumProgress->store(newVal);
                            safeThis->m_compactProgress->setValue(newVal);
                        }
                    });
                    (*timerPtr)->start();
                    createDone->store(true, std::memory_order_release);
                }, Qt::QueuedConnection);
                
                QElapsedTimer waitTimer;
                waitTimer.start();
                while (!createDone->load(std::memory_order_acquire) && waitTimer.elapsed() < 2000) {
                    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                    QThread::msleep(10);
                }
                progressTimer = *timerPtr;
                if (!createDone->load(std::memory_order_acquire)) {
                    qWarning() << "DbManagementDialog: Timeout waiting for progress timer creation";
                }
            }

            QString connName = QString("VACUUM_%1_%2")
                .arg(reinterpret_cast<quintptr>(QThread::currentThreadId()))
                .arg(i);
            {
                QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", connName);
                db.setDatabaseName(filePath);
                db.setConnectOptions("QSQLITE_BUSY_TIMEOUT=30000");

                if (db.open()) {
                    QSqlQuery q(db);

                    
                    q.exec("PRAGMA wal_checkpoint(TRUNCATE)");

                    
                    int freelistCount = 0;
                    if (q.exec("PRAGMA freelist_count") && q.next()) {
                        freelistCount = q.value(0).toInt();
                    }

                    if (freelistCount == 0) {
                        
                        skipped++;
                        qDebug() << "DbManagementDialog: Skipped (no free pages):" << QFileInfo(filePath).fileName();
                    } else {
                        
                        qint64 beforeSize = QFileInfo(filePath).size();

                        
                        QVariant handleVar = db.driver()->handle();
                        if (handleVar.isValid() && qstrcmp(handleVar.typeName(), "sqlite3*") == 0) {
                            sqlite3* rawHandle = *static_cast<sqlite3**>(handleVar.data());
                            g_currentVacuumHandle.store(rawHandle);
                        }

                        bool vacuumOk = q.exec("VACUUM");

                        
                        g_currentVacuumHandle.store(nullptr);

                        if (vacuumOk) {
                            
                            q.exec("PRAGMA wal_checkpoint(TRUNCATE)");
                            qint64 afterSize = QFileInfo(filePath).size();
                            compacted++;
                            qDebug() << "DbManagementDialog: VACUUM succeeded for" << QFileInfo(filePath).fileName()
                                     << "before:" << QString("%1 MB").arg(beforeSize / 1024.0 / 1024.0, 0, 'f', 2)
                                     << "after:" << QString("%1 MB").arg(afterSize / 1024.0 / 1024.0, 0, 'f', 2);
                        } else {
                            failed++;
                            qWarning() << "DbManagementDialog: VACUUM failed/interrupted for" << QFileInfo(filePath).fileName()
                                       << ":" << q.lastError().text();
                        }
                    }
                    db.close();
                } else {
                    failed++;
                    qWarning() << "DbManagementDialog: Failed to open database for VACUUM:"
                               << QFileInfo(filePath).fileName() << db.lastError().text();
                }
            }
            QSqlDatabase::removeDatabase(connName);

            
            if (safeThis) {
                
                
                QMetaObject::invokeMethod(safeThis, [safeThis, progressTimer, vacuumEndPermille]() {
                    if (!safeThis) return;
                    if (progressTimer) {
                        progressTimer->stop();
                        progressTimer->deleteLater();
                    }
                    safeThis->m_compactProgress->setValue(vacuumEndPermille);
                }, Qt::QueuedConnection);
            }

            
            
            
            
            
            QMetaObject::invokeMethod(QCoreApplication::instance(), [normalizedPath]() {
                ShardManager::instance().reopenShardConnection(normalizedPath);
            }, Qt::QueuedConnection);

            
            if (safeThis) {
                QMetaObject::invokeMethod(safeThis, [safeThis, nextBasePermille]() {
                    if (!safeThis) return;
                    safeThis->m_compactProgress->setValue(nextBasePermille);
                }, Qt::QueuedConnection);
            }
        }

        
        if (safeThis) {
            QMetaObject::invokeMethod(safeThis, [safeThis]() {
                if (!safeThis) return;
                safeThis->m_compactProgress->setValue(1000);
            }, Qt::QueuedConnection);
        }

        
        if (safeThis) {
            QMetaObject::invokeMethod(safeThis, [safeThis, compacted, failed, skipped,
                                                  generation, cancelRequested]() {
                if (!safeThis || safeThis->m_compactGeneration != generation) return;

                safeThis->m_compacting.store(false, std::memory_order_release);
                safeThis->m_compactCancelRequested.reset();
                safeThis->m_compactBtn->setText(DbManagementDialog::tr("Compact db"));
                
                safeThis->updateCompactBtnForSelection();
                safeThis->m_compactProgress->setVisible(false);

                
                safeThis->refreshShardList();
                ShardManager::instance().refreshAllShardFileSizes();

                
                if (safeThis->m_shuttingDown.load(std::memory_order_acquire)
                    || cancelRequested->load(std::memory_order_acquire)) return;

                
                
                
                QString msg = DbManagementDialog::tr("Database compaction completed. Excluding the active shard,");
                QStringList parts;
                if (compacted > 0) parts << DbManagementDialog::tr("%1 shard(s) compacted").arg(compacted);
                if (failed > 0) parts << DbManagementDialog::tr("%1 skipped due to conflicts (does not affect normal use)").arg(failed);
                if (skipped > 0) parts << DbManagementDialog::tr("%1 no need to compact").arg(skipped);
                if (!parts.isEmpty()) {
                    msg += " " + parts.join(QStringLiteral(", ")) + QStringLiteral(".");
                } else {
                    msg += DbManagementDialog::tr(" no shards to process.");
                }

                if (failed > 0) {
                    QMessageBox::warning(safeThis, DbManagementDialog::tr("Compact Database"), msg);
                } else {
                    QMessageBox::information(safeThis, DbManagementDialog::tr("Compact Database"), msg);
                }
            }, Qt::QueuedConnection);
        }
    });
}

void DbManagementDialog::onDeleteShard()
{
	if (m_shardTable->selectedItems().isEmpty()) return;
	int row = m_shardTable->currentRow();
	if (row < 0) return;

	QTableWidgetItem* nameItem = m_shardTable->item(row, 0);
	if (!nameItem) return;

	QString filePath = nameItem->data(Qt::UserRole).toString();
	QString fileName = nameItem->text();

	if (m_verifying) return;
	if (m_compacting.load()) return;

	onDeleteShardImpl(filePath, fileName);
}


static QString lockoutMessage();

void DbManagementDialog::onDeleteShardImpl(const QString& filePath, const QString& fileName)
{
	QMessageBox msgBox(this);
	msgBox.setWindowTitle(tr("Confirm Delete"));
	msgBox.setText(tr("Are you sure you want to delete the shard file?\n\n%1\n\n"
					  "This action cannot be undone.").arg(fileName));
	msgBox.setIcon(QMessageBox::Warning);
	QPushButton* yesBtn = msgBox.addButton(tr("Yes"), QMessageBox::YesRole);
	QPushButton* noBtn = msgBox.addButton(tr("No"), QMessageBox::NoRole);
	msgBox.setDefaultButton(noBtn);

	yesBtn->setFixedWidth(120);
	noBtn->setFixedWidth(120);

	msgBox.exec();
	if (msgBox.clickedButton() != yesBtn) return;

	while (true) {
		if (isLockedOut()) {
			QMessageBox::critical(this, tr("Access Denied"),
				lockoutMessage());
			close();
			return;
		}

		int remaining = remainingAttempts();
		bool ok = false;
		QString password = QInputDialog::getText(
			this,
			tr("Identity Verification"),
			tr("Please enter your system login password to confirm deletion (%1 attempts remaining):").arg(remaining),
			QLineEdit::Password,
			QString(),
			&ok
		);
		if (!ok) return;

		if (password.isEmpty()) {
#ifdef Q_OS_WIN
			{
				wchar_t username[256] = {0};
				DWORD usernameLen = 256;
				GetUserNameW(username, &usernameLen);

				HANDLE hToken = nullptr;
				bool emptyAuth = LogonUserW(
					username, L".", L"",
					LOGON32_LOGON_INTERACTIVE,
					LOGON32_PROVIDER_DEFAULT,
					&hToken);
				if (hToken) CloseHandle(hToken);

				if (emptyAuth) break;
			}
#elif defined(Q_OS_MAC)
			m_pendingDeleteInfo = {filePath, fileName};
			verifyMacPasswordAsync(filePath, fileName, QString(), true);
			return;
#endif
		}
		else {
#ifdef Q_OS_WIN
			{
				wchar_t username[256] = {0};
				DWORD usernameLen = 256;
				GetUserNameW(username, &usernameLen);

				bool sspiOk = verifyWindowsPasswordSspi(username, password);
				if (sspiOk) break;

				HANDLE hToken = nullptr;
				bool logonOk = LogonUserW(
					username, L".",
					reinterpret_cast<LPCWSTR>(password.utf16()),
					LOGON32_LOGON_INTERACTIVE,
					LOGON32_PROVIDER_DEFAULT,
					&hToken);
				if (hToken) CloseHandle(hToken);

				if (logonOk) break;
			}
#elif defined(Q_OS_MAC)
			m_pendingDeleteInfo = {filePath, fileName};
			verifyMacPasswordAsync(filePath, fileName, password, false);
			return;
#endif
		}

		recordFailedAttempt();
		remaining = remainingAttempts();
		if (remaining <= 0) {
			QMessageBox::critical(this, tr("Access Denied"),
				lockoutMessage());
			close();
			return;
		}
		QMessageBox::warning(this, tr("Authentication Failed"),
			tr("Incorrect password. %1 attempts remaining today.").arg(remaining));
	}

	ShardManager& sm = ShardManager::instance();
	m_pendingDeleteInfo.filePath = filePath;
	m_pendingDeleteInfo.fileName = fileName;
	m_deleting = true;
	m_deleteBtn->setEnabled(false);
	m_compactBtn->setEnabled(false);
	m_shardTable->setEnabled(false);
	if (m_deletingProgressLabel) {
		m_deletingProgressLabel->setVisible(true);
	}
	sm.deleteShardAsync(filePath);
}

void DbManagementDialog::onShardDeleteFinished(bool success, const QString& filePath, const QString& errorMsg)
{
    if (m_shuttingDown.load(std::memory_order_acquire)) return;
    
    if (!m_deleting || m_pendingDeleteInfo.filePath.isEmpty()
        || ShardManager::normalizePath(m_pendingDeleteInfo.filePath)
            != ShardManager::normalizePath(filePath)) {
        return;
    }

    m_deleting = false;
    if (success) {
        m_shardTable->clearSelection();
    }
    updateDeleteBtnForSelection();
    
    updateCompactBtnForSelection();
    m_shardTable->setEnabled(true);
    if (m_deletingProgressLabel) {
        m_deletingProgressLabel->setVisible(false);
    }

    if (success) {
        refreshShardList();
        emit shardDeleted();
    } else {
        QString fileName = m_pendingDeleteInfo.fileName.isEmpty()
            ? QFileInfo(filePath).fileName()
            : m_pendingDeleteInfo.fileName;
        QString detail = errorMsg.isEmpty()
            ? tr("Failed to delete shard file: %1").arg(fileName)
            : tr("Failed to delete shard file: %1\nReason: %2").arg(fileName, errorMsg);
        QMessageBox::critical(this, tr("Error"), detail);
    }

    m_pendingDeleteInfo.filePath.clear();
    m_pendingDeleteInfo.fileName.clear();
}

#ifdef Q_OS_MAC
void DbManagementDialog::verifyMacPasswordAsync(const QString& filePath, const QString& fileName,
												  const QString& password, bool isEmptyPassword)
{
	m_verifying = true;
	m_deleteBtn->setEnabled(false);
	m_compactBtn->setEnabled(false);
	m_shardTable->setEnabled(false);

	QString currentUser = qEnvironmentVariable("USER");
	QPointer<DbManagementDialog> self = this;

	(void)QtConcurrent::run([currentUser, password, isEmptyPassword]() -> bool {
		QProcess proc;
		if (isEmptyPassword) {
			proc.start("dscl", QStringList() << "/Local/Default" << "-authonly" << currentUser << QString());
		} else {
			proc.start("dscl", QStringList() << "/Local/Default" << "-authonly" << currentUser << password);
		}
		if (!proc.waitForFinished(5000)) {
			qWarning() << "DbManagementDialog: dscl authentication timed out";
			proc.kill();
			proc.waitForFinished(500);
			return false;
		}
		return proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0;
	}).then(this, [self, filePath, fileName](bool success) {
		if (!self || self->m_shuttingDown.load(std::memory_order_acquire)) return;

		self->m_verifying = false;
		self->updateDeleteBtnForSelection();
		self->m_shardTable->setEnabled(true);
		self->updateCompactBtnForSelection();

		if (success) {
			self->m_pendingDeleteInfo.filePath = filePath;
			self->m_pendingDeleteInfo.fileName = fileName;
			self->m_deleting = true;
			self->m_deleteBtn->setEnabled(false);
			self->m_compactBtn->setEnabled(false);
			self->m_shardTable->setEnabled(false);
			if (self->m_deletingProgressLabel) {
				self->m_deletingProgressLabel->setVisible(true);
			}
			ShardManager::instance().deleteShardAsync(filePath);
		} else {
			self->recordFailedAttempt();
			int remaining = self->remainingAttempts();
			if (remaining <= 0) {
				QMessageBox::critical(self, DbManagementDialog::tr("Access Denied"), lockoutMessage());
				self->close();
				return;
			}
			QMessageBox::warning(self, DbManagementDialog::tr("Authentication Failed"),
				DbManagementDialog::tr("Incorrect password. %1 attempts remaining today.").arg(remaining));
			self->onDeleteShardImpl(filePath, fileName);
		}
	});
}
#endif

QString DbManagementDialog::formatFileSize(qint64 bytes) const
{
    const char* units[] = {"B", "KB", "MB", "GB", "TB"};
    int unitIndex = 0;
    double size = bytes;

    while (size >= 1024 && unitIndex < 4) {
        size /= 1024;
        unitIndex++;
    }

    return QString("%1 %2").arg(size, 0, 'f', 2).arg(units[unitIndex]);
}




static const int MAX_DAILY_ATTEMPTS = 5;



static bool g_authCounterUnavailable = false;

static QString lockoutMessage()
{
    return g_authCounterUnavailable
        ? DbManagementDialog::tr("The password attempt counter cannot be recorded or read because the database is unavailable. Database management is locked. Please restart the application or check the database.")
        : DbManagementDialog::tr("Too many failed password attempts today. Database management is locked until tomorrow.");
}

bool DbManagementDialog::isLockedOut()
{
    QSqlDatabase db = DatabaseManager::instance().getDatabase();
    if (!db.isOpen()) return false;
    if (g_authCounterUnavailable) return true;

    QString today = QDate::currentDate().toString("yyyy-MM-dd");

    QSqlQuery q(db);
    q.prepare("SELECT value FROM app_settings WHERE key = ?");
    q.addBindValue("db_auth_fail_date");
    if (!q.exec()) {
        g_authCounterUnavailable = true;
        return true;
    }
    if (!q.next()) return false;

    QString storedDate = q.value(0).toString();
    if (storedDate != today) return false;

    QSqlQuery q2(db);
    q2.prepare("SELECT value FROM app_settings WHERE key = ?");
    q2.addBindValue("db_auth_fail_count");
    if (!q2.exec()) {
        g_authCounterUnavailable = true;
        return true;
    }
    if (!q2.next()) return false;

    int count = q2.value(0).toInt();
    return count >= MAX_DAILY_ATTEMPTS;
}

int DbManagementDialog::remainingAttempts()
{
    QSqlDatabase db = DatabaseManager::instance().getDatabase();
    if (!db.isOpen()) return MAX_DAILY_ATTEMPTS;
    if (g_authCounterUnavailable) return 0;

    QString today = QDate::currentDate().toString("yyyy-MM-dd");

    QSqlQuery q(db);
    q.prepare("SELECT value FROM app_settings WHERE key = ?");
    q.addBindValue("db_auth_fail_date");
    if (!q.exec()) {
        g_authCounterUnavailable = true;
        return 0;
    }
    if (!q.next()) return MAX_DAILY_ATTEMPTS;

    if (q.value(0).toString() != today) return MAX_DAILY_ATTEMPTS;

    QSqlQuery q2(db);
    q2.prepare("SELECT value FROM app_settings WHERE key = ?");
    q2.addBindValue("db_auth_fail_count");
    if (!q2.exec()) {
        g_authCounterUnavailable = true;
        return 0;
    }
    if (!q2.next()) return MAX_DAILY_ATTEMPTS;

    return qMax(0, MAX_DAILY_ATTEMPTS - q2.value(0).toInt());
}

void DbManagementDialog::recordFailedAttempt()
{
    QSqlDatabase db = DatabaseManager::instance().getDatabase();
    if (!db.isOpen()) return;

    QString today = QDate::currentDate().toString("yyyy-MM-dd");

    bool transactionStarted = db.transaction();

    int currentCount = 0;
    QSqlQuery q(db);
    q.prepare("SELECT value FROM app_settings WHERE key = ?");
    q.addBindValue("db_auth_fail_date");
    if (q.exec() && q.next() && q.value(0).toString() == today) {
        QSqlQuery q2(db);
        q2.prepare("SELECT value FROM app_settings WHERE key = ?");
        q2.addBindValue("db_auth_fail_count");
        if (q2.exec() && q2.next()) {
            currentCount = q2.value(0).toInt();
        }
    }

    QSqlQuery upsertDate(db);
    upsertDate.prepare("INSERT INTO app_settings (key, value) VALUES ('db_auth_fail_date', ?) "
        "ON CONFLICT(key) DO UPDATE SET value = excluded.value");
    upsertDate.addBindValue(today);
    if (!upsertDate.exec()) {
        qWarning() << "DB auth: Failed to update auth fail date:" << upsertDate.lastError().text();
        g_authCounterUnavailable = true;
        if (transactionStarted) db.rollback();
        return;
    }

    QSqlQuery upsertCount(db);
    upsertCount.prepare("INSERT INTO app_settings (key, value) VALUES ('db_auth_fail_count', ?) "
        "ON CONFLICT(key) DO UPDATE SET value = excluded.value");
    upsertCount.addBindValue(QString::number(currentCount + 1));
    if (!upsertCount.exec()) {
        qWarning() << "DB auth: Failed to update auth fail count:" << upsertCount.lastError().text();
        g_authCounterUnavailable = true;
        if (transactionStarted) db.rollback();
        return;
    }

    
    
    if (transactionStarted && !db.commit()) {
        qWarning() << "DbManagementDialog: Failed to commit failed attempt record:"
                   << db.lastError().text();
        db.rollback();
        g_authCounterUnavailable = true;
        return;
    }
    g_authCounterUnavailable = false;
}
