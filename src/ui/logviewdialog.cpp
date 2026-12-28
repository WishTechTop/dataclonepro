/*
 * DataClonePro - Log View Dialog
 * Copyright (C) 2026
 */

#include "logviewdialog.h"
#include "darkwindow.h"
#include "paginationutils.h"
#include <QTableWidget>
#include <QPushButton>
#include <QLabel>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QDateTime>
#include <QFileDialog>
#include <QMessageBox>
#include <QTextStream>
#include <QStyledItemDelegate>
#include <QPainter>
#include <QResizeEvent>
#include <QShowEvent>
#include <QCloseEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QTimer>
#include <QClipboard>
#include <QMenu>
#include <QApplication>
#include <QSqlQuery>
#include <QSqlError>
#include <QRegularExpression>
#include <QPointer>
#include <QtConcurrent>
#include "core/databasemanager.h"


class LogViewItemDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        QStyleOptionViewItem opt = option;
        opt.state &= ~QStyle::State_HasFocus;
        opt.state &= ~QStyle::State_MouseOver;
        QStyledItemDelegate::paint(painter, opt, index);
    }
};

LogViewDialog::LogViewDialog(QWidget* parent)
    : QDialog(parent)
{
    setAutoFillBackground(true);
    QPalette pal = palette();
    pal.setColor(QPalette::Window, QColor(30, 30, 30));
    setPalette(pal);

    setWindowTitle(tr("Information Log"));
    setMinimumSize(800, 400);
    resize(1000, 500);
    setModal(false);
    setAttribute(Qt::WA_DeleteOnClose, false);

    setupUI();

    installDarkBackground(this);

    
    m_logFlushTimer = new QTimer(this);
    m_logFlushTimer->setInterval(2000);
    connect(m_logFlushTimer, &QTimer::timeout, this, &LogViewDialog::flushPendingLogs);
    m_logFlushTimer->start();

    
    loadLogsFromDb();
}

void LogViewDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(0);

    m_logTable = new QTableWidget(this);
    m_logTable->setColumnCount(5);
    m_logTable->setHorizontalHeaderLabels({
        tr("No."),
        tr("Date"),
        tr("Time"),
        tr("Log Content"),
        tr("Log Type")
    });
    m_logTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_logTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_logTable->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_logTable->setAlternatingRowColors(false);
    m_logTable->verticalHeader()->setVisible(false);
    m_logTable->setShowGrid(false);
    m_logTable->setFocusPolicy(Qt::ClickFocus);
    m_logTable->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_logTable, &QTableWidget::customContextMenuRequested, this, &LogViewDialog::showLogContextMenu);
    m_logTable->setItemDelegate(new LogViewItemDelegate(m_logTable));
    m_logTable->setTextElideMode(Qt::ElideRight);
    m_logTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_logTable->horizontalHeader()->setStretchLastSection(true);
    m_logTable->horizontalHeader()->setDefaultAlignment(Qt::AlignCenter);
    m_logTable->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    m_logTable->setStyleSheet(R"(
        QTableWidget {
            border: none;
            background-color: #1e1e1e;
            gridline-color: transparent;
        }
        QTableWidget::item {
            padding: 4px 8px;
            border-bottom: 1px solid #2d2d2d;
        }
        QTableWidget::item:hover {
            background-color: transparent;
        }
        QTableWidget::item:selected {
            background-color: #3c3c3c;
        }
        QHeaderView::section {
            background-color: #252526;
            color: #cccccc;
            padding: 6px 8px;
            border: none;
            border-right: 1px solid #3c3c3c;
            border-bottom: 1px solid #3c3c3c;
            font-weight: 500;
        }
        QScrollBar:vertical {
            background-color: #1e1e1e;
            width: 14px;
            margin: 0px;
            border: none;
        }
        QScrollBar::handle:vertical {
            background-color: #555555;
            min-height: 30px;
            border-radius: 5px;
            margin: 2px;
        }
        QScrollBar::handle:vertical:hover {
            background-color: #7c4dff;
        }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
            height: 0px;
        }
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {
            background: none;
        }
    )");

    mainLayout->addWidget(m_logTable, 1);

    
    m_paginationBar = new PaginationBar(this);
    m_paginationBar->setObjectName("logPagination");
    m_paginationBar->setStyleSheet("#logPagination { background-color: #252526; border-top: 1px solid #3c3c3c; }");
    m_paginationBar->setGoToPageCallback([this](int page) {
        goToPage(page);
    });
    m_paginationBar->resetDisabled();
    mainLayout->addWidget(m_paginationBar);

    
    QWidget* logButtonBar = new QWidget(this);
    logButtonBar->setFixedHeight(32);
    logButtonBar->setStyleSheet("background-color: #252526;");
    QHBoxLayout* logButtonLayout = new QHBoxLayout(logButtonBar);
    logButtonLayout->setContentsMargins(8, 4, 8, 4);
    logButtonLayout->setSpacing(8);

    m_logCountLabel = new QLabel(logButtonBar);
    m_logCountLabel->setStyleSheet("color: #888888; font-size: 9pt;");
    updateLogCountLabel();
    logButtonLayout->addWidget(m_logCountLabel);

    logButtonLayout->addStretch();

    m_clearLogBtn = new QPushButton(tr("Clear Log"), logButtonBar);
    m_clearLogBtn->setObjectName(QStringLiteral("clearLogBtn"));
    m_clearLogBtn->setFixedSize(80, 26);
    m_clearLogBtn->setStyleSheet(R"(
        QPushButton {
            background-color: #6e4c9e;
            color: #ffffff;
            border: none;
            border-radius: 2px;
            font-size: 8pt;
            padding: 2px 4px;
        }
        QPushButton:hover { background-color: #8b6bb7; }
        QPushButton:pressed { background-color: #5a3d7f; }
    )");
    connect(m_clearLogBtn, &QPushButton::clicked, this, &LogViewDialog::onClearLog);
    logButtonLayout->addWidget(m_clearLogBtn);

    m_saveLogBtn = new QPushButton(tr("Save Log"), logButtonBar);
    m_saveLogBtn->setObjectName(QStringLiteral("saveLogBtn"));
    m_saveLogBtn->setFixedSize(80, 26);
    m_saveLogBtn->setStyleSheet(R"(
        QPushButton {
            background-color: #6e4c9e;
            color: #ffffff;
            border: none;
            border-radius: 2px;
            font-size: 8pt;
            padding: 2px 4px;
        }
        QPushButton:hover { background-color: #8b6bb7; }
        QPushButton:pressed { background-color: #5a3d7f; }
    )");
    connect(m_saveLogBtn, &QPushButton::clicked, this, &LogViewDialog::onSaveLog);
    logButtonLayout->addWidget(m_saveLogBtn);

    QPushButton* closeBtn = new QPushButton(tr("Close"), logButtonBar);
    closeBtn->setFixedSize(80, 26);
    closeBtn->setStyleSheet(R"(
        QPushButton {
            background-color: #6e4c9e;
            color: #ffffff;
            border: none;
            border-radius: 2px;
            font-size: 8pt;
            padding: 2px 4px;
        }
        QPushButton:hover { background-color: #8b6bb7; }
        QPushButton:pressed { background-color: #5a3d7f; }
    )");
    connect(closeBtn, &QPushButton::clicked, this, [this]() { close(); });
    logButtonLayout->addWidget(closeBtn);

    mainLayout->addWidget(logButtonBar);

    setStyleSheet("QDialog { background-color: #1e1e1e; }");
}

static QString sanitizeLogContent(const QString& content);

void LogViewDialog::addLogEntry(const QString& message, LogType type)
{
    if (!m_logTable) return;

    m_logCounter++;

    switch (type) {
    case LogType::Info: m_infoLogCount++; break;
    case LogType::Warning: m_warningLogCount++; break;
    case LogType::Error: m_errorLogCount++; break;
    case LogType::Fatal: m_fatalLogCount++; break;
    }

    QDateTime now = QDateTime::currentDateTime();

    QString typeStr;
    switch (type) {
    case LogType::Info:    typeStr = tr("Info"); break;
    case LogType::Warning: typeStr = tr("Warning"); break;
    case LogType::Error:   typeStr = tr("Error"); break;
    case LogType::Fatal:   typeStr = tr("Fatal"); break;
    }

    LogEntry entry;
    entry.no = QString::number(m_logCounter);
    entry.date = now.toString("yyyy-MM-dd");
    entry.time = now.toString("HH:mm:ss");
    
    entry.content = sanitizeLogContent(message);
    entry.typeStr = typeStr;
    entry.type = type;

    
    m_allLogs.prepend(entry);

    
    for (int i = 0; i < m_allLogs.size(); ++i) {
        m_allLogs[i].no = QString::number(i + 1);
    }

    
    m_pendingLogQueue.append(entry);

    
    emit latestLogChanged(entry.content, type);

    updateLogCountLabel();

    if (m_currentPage == 0) {
        updatePagination();
    } else {
        int totalLogs = m_allLogs.size();
        m_totalPages = (totalLogs + m_logsPerPage - 1) / m_logsPerPage;
        if (m_totalPages < 1) m_totalPages = 1;
        if (m_currentPage >= m_totalPages) {
            m_currentPage = m_totalPages - 1;
        }
        
        
        
        
        refreshTableView();
        bool showPagination = (totalLogs > m_logsPerPage);
        if (showPagination) {
            int startItem = m_currentPage * m_logsPerPage + 1;
            int endItem = qMin((m_currentPage + 1) * m_logsPerPage, totalLogs);
            m_paginationBar->setInfoText(tr("%1-%2 / %3 logs").arg(startItem).arg(endItem).arg(totalLogs));
            m_paginationBar->updateState(m_currentPage, m_totalPages);
        }
    }
}

void LogViewDialog::refreshTableView()
{
    m_logTable->setRowCount(0);

    int startIdx = m_currentPage * m_logsPerPage;
    int endIdx = qMin(startIdx + m_logsPerPage, m_allLogs.size());

    for (int i = startIdx; i < endIdx; ++i) {
        const LogEntry& entry = m_allLogs[i];
        int row = m_logTable->rowCount();
        m_logTable->insertRow(row);

        QColor textColor;
        switch (entry.type) {
        case LogType::Info:    textColor = QColor("#808080"); break;
        case LogType::Warning: textColor = QColor("#e8a855"); break;
        case LogType::Error:   textColor = QColor("#f14c4c"); break;
        case LogType::Fatal:   textColor = QColor("#ff0000"); break;
        default:               textColor = QColor("#808080"); break;
        }

        QTableWidgetItem* noItem = new QTableWidgetItem(entry.no);
        QTableWidgetItem* dateItem = new QTableWidgetItem(entry.date);
        QTableWidgetItem* timeItem = new QTableWidgetItem(entry.time);
        QTableWidgetItem* contentItem = new QTableWidgetItem(entry.content);
        contentItem->setToolTip(entry.content);
        QTableWidgetItem* typeItem = new QTableWidgetItem(entry.typeStr);

        noItem->setForeground(textColor);
        dateItem->setForeground(textColor);
        timeItem->setForeground(textColor);
        contentItem->setForeground(textColor);
        typeItem->setForeground(textColor);

        m_logTable->setItem(row, 0, noItem);
        m_logTable->setItem(row, 1, dateItem);
        m_logTable->setItem(row, 2, timeItem);
        m_logTable->setItem(row, 3, contentItem);
        m_logTable->setItem(row, 4, typeItem);
    }
}

void LogViewDialog::updatePagination()
{
    int totalLogs = m_allLogs.size();
    m_totalPages = (totalLogs + m_logsPerPage - 1) / m_logsPerPage;
    if (m_totalPages < 1) m_totalPages = 1;

    if (m_currentPage >= m_totalPages) m_currentPage = m_totalPages - 1;
    if (m_currentPage < 0) m_currentPage = 0;

    bool showPagination = (totalLogs > m_logsPerPage);

    refreshTableView();

    if (!showPagination) {
        m_paginationBar->resetDisabled();
        return;
    }

    int startItem = m_currentPage * m_logsPerPage + 1;
    int endItem = qMin((m_currentPage + 1) * m_logsPerPage, totalLogs);
    m_paginationBar->setInfoText(tr("%1-%2 / %3 logs").arg(startItem).arg(endItem).arg(totalLogs));
    m_paginationBar->updateState(m_currentPage, m_totalPages);
}

void LogViewDialog::goToPage(int page)
{
    if (page < 0 || page >= m_totalPages || page == m_currentPage) return;
    m_currentPage = page;
    updatePagination();
}

void LogViewDialog::onClearLog()
{
    if (m_allLogs.isEmpty()) return;

    
    QSet<int> selectedRowSet;
    for (QTableWidgetItem* item : m_logTable->selectedItems()) {
        selectedRowSet.insert(item->row());
    }

    if (!selectedRowSet.isEmpty()) {
        
        QMessageBox::StandardButton reply = QMessageBox::question(
            this, tr("Clear Log"),
            tr("Are you sure you want to delete the selected %1 log entry(s)?").arg(selectedRowSet.size()),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);

        if (reply != QMessageBox::Yes) return;

        
        if (!flushPendingLogs()) return;

        
        int pageOffset = m_currentPage * m_logsPerPage;
        QList<int> logIndices;
        for (int row : selectedRowSet) {
            int idx = pageOffset + row;
            if (idx >= 0 && idx < m_allLogs.size()) {
                logIndices.append(idx);
            }
        }

        
        if (!deleteLogsFromDb(logIndices)) return;

        
        std::sort(logIndices.begin(), logIndices.end(), std::greater<int>());
        for (int idx : logIndices) {
            const LogEntry& entry = m_allLogs[idx];
            switch (entry.type) {
            case LogType::Info: m_infoLogCount--; break;
            case LogType::Warning: m_warningLogCount--; break;
            case LogType::Error: m_errorLogCount--; break;
            case LogType::Fatal: m_fatalLogCount--; break;
            }
            m_allLogs.removeAt(idx);
        }

        
        m_logCounter = m_allLogs.size();
        for (int i = 0; i < m_allLogs.size(); ++i) {
            m_allLogs[i].no = QString::number(i + 1);
        }

        
        int newTotalPages = (m_allLogs.size() + m_logsPerPage - 1) / m_logsPerPage;
        if (newTotalPages < 1) newTotalPages = 1;
        if (m_currentPage >= newTotalPages) m_currentPage = newTotalPages - 1;

        updateLogCountLabel();
        updatePagination();
    } else {
        
        QMessageBox::StandardButton reply = QMessageBox::question(
            this, tr("Clear Log"),
            tr("Are you sure you want to clear all log entries?"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);

        if (reply != QMessageBox::Yes) return;

        
        if (!flushPendingLogs()) return;

        if (!clearLogsFromDb()) return;

        m_allLogs.clear();
        m_logTable->setRowCount(0);
        m_logCounter = 0;
        m_infoLogCount = 0;
        m_warningLogCount = 0;
        m_errorLogCount = 0;
        m_fatalLogCount = 0;
        m_currentPage = 0;
        updateLogCountLabel();
        updatePagination();
    }
}

void LogViewDialog::onSaveLog()
{
	if (m_allLogs.isEmpty()) {
		QMessageBox::information(this, tr("Save Log"), tr("No log entries to save."));
		return;
	}

	QString defaultFileName = QString("DataClone_LogInfo_%1.csv")
		.arg(QDateTime::currentDateTime().toString("yyyyMMddHHmmss"));

	QString filePath = QFileDialog::getSaveFileName(
		this, tr("Save Log"), defaultFileName,
		tr("CSV Files (*.csv);;All Files (*)")
	);

	if (filePath.isEmpty()) return;

	QList<LogEntry> logsToSave = m_allLogs;
	QPointer<LogViewDialog> self = this;
	QString headerNo = tr("No.");
	QString headerDate = tr("Date");
	QString headerTime = tr("Time");
	QString headerContent = tr("Log Content");
	QString headerType = tr("Log Type");

	(void)QtConcurrent::run([self, filePath, logsToSave, headerNo, headerDate, headerTime, headerContent, headerType]() {
		if (!self || self->m_shuttingDown.load(std::memory_order_acquire)) return;
		QFile file(filePath);
		if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
			QString err = file.errorString();
			QMetaObject::invokeMethod(self, [self, err]() {
				if (!self) return;
				QMessageBox::critical(self, LogViewDialog::tr("Save Failed"),
					LogViewDialog::tr("Cannot open file for writing: %1").arg(err));
			}, Qt::QueuedConnection);
			return;
		}

		QTextStream stream(&file);
		stream.setEncoding(QStringConverter::Utf8);
		stream << QChar(0xFEFF);

		stream << headerNo << "," << headerDate << "," << headerTime << ","
			   << headerContent << "," << headerType << "\n";

		auto escCsv = [](const QString& text) -> QString {
			if (text.contains(',') || text.contains('"') || text.contains('\n') || text.contains('\r')) {
				QString t = text;
				t.replace("\"", "\"\"");
				return "\"" + t + "\"";
			}
			return text;
		};

		for (const LogEntry& entry : logsToSave) {
			stream << escCsv(entry.no) << "," << escCsv(entry.date) << ","
				   << escCsv(entry.time) << "," << escCsv(entry.content) << ","
				   << escCsv(entry.typeStr) << "\n";
		}

		stream.flush();
		
		const bool writeOk = (stream.status() == QTextStream::Ok && file.error() == QFileDevice::NoError);
		const QString writeError = file.errorString();
		file.close();

		QMetaObject::invokeMethod(self, [self, filePath, writeOk, writeError]() {
			if (!self) return;
			if (!writeOk) {
				QMessageBox::critical(self, LogViewDialog::tr("Save Failed"),
					LogViewDialog::tr("Failed to write log file: %1").arg(writeError));
				return;
			}
			QMessageBox::information(self, LogViewDialog::tr("Save Log"),
				LogViewDialog::tr("Log saved successfully.\n\nFile: %1").arg(filePath));
		}, Qt::QueuedConnection);
	});
}

void LogViewDialog::updateLogCountLabel()
{
    if (!m_logCountLabel) return;
    int total = m_infoLogCount + m_warningLogCount + m_errorLogCount + m_fatalLogCount;
    m_logCountLabel->setText(tr("Total: %1 (Info: %2, Warning: %3, Error: %4, Fatal: %5)")
        .arg(total).arg(m_infoLogCount).arg(m_warningLogCount).arg(m_errorLogCount).arg(m_fatalLogCount));
}

void LogViewDialog::updateLogTableColumnWidths()
{
    if (!m_logTable) return;
    int totalWidth = m_logTable->viewport()->width();
    if (totalWidth <= 0) return;

    m_logTable->setColumnWidth(0, static_cast<int>(totalWidth * 0.10));
    m_logTable->setColumnWidth(1, static_cast<int>(totalWidth * 0.15));
    m_logTable->setColumnWidth(2, static_cast<int>(totalWidth * 0.15));
    m_logTable->setColumnWidth(3, static_cast<int>(totalWidth * 0.50));
}

void LogViewDialog::closeEvent(QCloseEvent* event)
{
	m_shuttingDown.store(true, std::memory_order_release);
	
	
	
	flushPendingLogs();
	event->accept();
}

LogViewDialog::~LogViewDialog()
{
	
	flushPendingLogs();
}

void LogViewDialog::resizeEvent(QResizeEvent* event)
{
    QDialog::resizeEvent(event);
    updateLogTableColumnWidths();
}

void LogViewDialog::keyPressEvent(QKeyEvent* event)
{
    
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
        && qobject_cast<QLineEdit*>(focusWidget())) {
        event->accept();
        return;
    }
    QDialog::keyPressEvent(event);
}

void LogViewDialog::showEvent(QShowEvent* event)
{
    m_shuttingDown.store(false, std::memory_order_release);
    setDarkWindowBackground(this);
    QDialog::showEvent(event);
    updateLogTableColumnWidths();
    if (!m_allLogs.isEmpty()) {
        updatePagination();
    }
    
    if (m_logFlushTimer && !m_logFlushTimer->isActive()) {
        m_logFlushTimer->start();
    }
    QTimer::singleShot(30, this, [this]() {
        showDarkWindow(this);
    });
    QTimer::singleShot(50, this, [this]() {
        if (QWidget* fw = focusWidget()) {
            if (fw->inherits("QLineEdit")) {
                setFocus();
            }
        }
    });
}



static QString sanitizeLogContent(const QString& content)
{
    
    

    
    
    static QRegularExpression winPath(
        QStringLiteral("[A-Za-z]:[\\\\/](?:[^\\\\/\\s,;:\"']*[\\\\/])*([^\\\\/\\s,;:\"']+)"));

    
    static QRegularExpression macVolPath(
        QStringLiteral("/Volumes/[^\\s,;:\"']+(/[^\\s,;:\"']+)*/([^/\\s,;:\"']+)"));

    
    static QRegularExpression unixPath(
        QStringLiteral("(?<![A-Za-z0-9_:.<>])(/[^\\s,;:\"']+)+/([^/\\s,;:\"']+)"));

    QString result = content;

    
    auto replacePathPattern = [&result](const QRegularExpression& pattern) {
        QList<QRegularExpressionMatch> matches;
        QRegularExpressionMatchIterator it = pattern.globalMatch(result);
        while (it.hasNext()) {
            matches.append(it.next());
        }
        
        for (int i = matches.size() - 1; i >= 0; --i) {
            const QRegularExpressionMatch& m = matches[i];
            QString filename = m.captured(m.lastCapturedIndex());
            result.replace(m.capturedStart(), m.capturedLength(),
                           QStringLiteral("<...>/") + filename);
        }
    };

    replacePathPattern(winPath);
    replacePathPattern(macVolPath);
    replacePathPattern(unixPath);

    return result;
}

void LogViewDialog::saveLogToDb(const LogEntry& entry)
{
    QSqlDatabase db = DatabaseManager::instance().getDatabase();
    if (!db.isOpen()) {
        qWarning() << "LogViewDialog::saveLogToDb: Database is not open";
        return;
    }

    QSqlQuery query(db);
    query.prepare("INSERT INTO log_entries (log_date, log_time, content, log_type) VALUES (:date, :time, :content, :type)");
    query.bindValue(":date", entry.date);
    query.bindValue(":time", entry.time);
    
    query.bindValue(":content", sanitizeLogContent(entry.content));
    query.bindValue(":type", static_cast<int>(entry.type));

    if (!query.exec()) {
        qWarning() << "LogViewDialog: Failed to save log entry:" << query.lastError().text();
    }
}

bool LogViewDialog::flushPendingLogs()
{
    if (m_pendingLogQueue.isEmpty()) return true;

    
    if (m_pendingLogQueue.size() > 100) {
        qWarning() << "LogViewDialog: flushPendingLogs with" << m_pendingLogQueue.size()
                   << "entries on UI thread - potential UI freeze";
    }

    
    
    
    
    static constexpr int MAX_QUEUE_SIZE = 5000;
    const auto trimOverflow = [this]() {
        const int overflow = m_pendingLogQueue.size() - MAX_QUEUE_SIZE;
        if (overflow <= 0) return;
        qWarning() << "LogViewDialog: Log queue overflow (" << m_pendingLogQueue.size()
                   << "), dropping" << overflow << "oldest entries";
        m_pendingLogQueue = m_pendingLogQueue.mid(overflow);
        const int flushedCount = m_allLogs.size() - m_pendingLogQueue.size() - overflow;
        if (flushedCount >= 0 && flushedCount + overflow <= m_allLogs.size()) {
            m_allLogs.remove(flushedCount, overflow);
            for (int i = flushedCount; i < m_allLogs.size(); ++i) {
                m_allLogs[i].no = QString::number(i + 1);
            }
        }
    };

    QSqlDatabase db = DatabaseManager::instance().getDatabase();
    if (!db.isOpen()) {
        qWarning() << "LogViewDialog::flushPendingLogs: Database is not open";
        return false;
    }

    
    
    bool transactionStarted = db.transaction();
    if (!transactionStarted) {
        qWarning() << "LogViewDialog::flushPendingLogs: Failed to begin transaction, will retry next cycle";
        return false;  
    }

    
    QList<LogEntry> batch;
    batch.swap(m_pendingLogQueue);

    bool hasError = false;
    QSqlQuery query(db);
    query.prepare("INSERT INTO log_entries (log_date, log_time, content, log_type) VALUES (:date, :time, :content, :type)");

    for (const LogEntry& entry : batch) {
        query.bindValue(":date", entry.date);
        query.bindValue(":time", entry.time);
        
        query.bindValue(":content", sanitizeLogContent(entry.content));
        query.bindValue(":type", static_cast<int>(entry.type));
        if (!query.exec()) {
            qWarning() << "LogViewDialog: Failed to save log entry in batch:" << query.lastError().text();
            hasError = true;
            break;
        }
    }

    if (hasError) {
        db.rollback();
        
        
        m_pendingLogQueue = batch + m_pendingLogQueue;
        trimOverflow();
        return false;
    }

    
    
    if (!db.commit()) {
        qWarning() << "LogViewDialog: Failed to commit log batch:" << db.lastError().text();
        db.rollback();
        m_pendingLogQueue = batch + m_pendingLogQueue;
        trimOverflow();
        return false;
    }
    return true;
}

void LogViewDialog::loadLogsFromDb()
{
    QSqlDatabase db = DatabaseManager::instance().getDatabase();
    if (!db.isOpen()) {
        qWarning() << "LogViewDialog::loadLogsFromDb: Database is not open";
        return;
    }

    
    {
        QSqlQuery createQuery(db);
        createQuery.exec(R"(
            CREATE TABLE IF NOT EXISTS log_entries (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                log_date TEXT NOT NULL,
                log_time TEXT NOT NULL,
                content TEXT NOT NULL,
                log_type INTEGER NOT NULL DEFAULT 0,
                created_at TEXT DEFAULT (datetime('now', 'localtime'))
            )
        )");
    }

    QSqlQuery query(db);
    if (!query.exec("SELECT log_date, log_time, content, log_type FROM log_entries ORDER BY id DESC")) {
        qWarning() << "LogViewDialog: Failed to load logs:" << query.lastError().text();
        return;
    }

    m_allLogs.clear();
    m_logCounter = 0;
    m_infoLogCount = 0;
    m_warningLogCount = 0;
    m_errorLogCount = 0;
    m_fatalLogCount = 0;

    while (query.next()) {
        LogEntry entry;
        entry.date = query.value(0).toString();
        entry.time = query.value(1).toString();
        entry.content = query.value(2).toString();
        entry.type = safeLogType(query.value(3).toInt());

        switch (entry.type) {
        case LogType::Info:    entry.typeStr = tr("Info"); m_infoLogCount++; break;
        case LogType::Warning: entry.typeStr = tr("Warning"); m_warningLogCount++; break;
        case LogType::Error:   entry.typeStr = tr("Error"); m_errorLogCount++; break;
        case LogType::Fatal:   entry.typeStr = tr("Fatal"); m_fatalLogCount++; break;
        default:               entry.typeStr = tr("Info"); m_infoLogCount++; break;
        }

        m_allLogs.append(entry);
        m_logCounter++;
    }

    
    for (int i = 0; i < m_allLogs.size(); ++i) {
        m_allLogs[i].no = QString::number(i + 1);
    }

    m_currentPage = 0;
    updateLogCountLabel();
    updatePagination();
}

bool LogViewDialog::clearLogsFromDb()
{
    QSqlDatabase db = DatabaseManager::instance().getDatabase();
    
    if (!db.isOpen()) return false;

    QSqlQuery query(db);
    if (!query.exec("DELETE FROM log_entries")) {
        qWarning() << "LogViewDialog: Failed to clear logs:" << query.lastError().text();
        return false;
    }
    return true;
}

bool LogViewDialog::deleteLogsFromDb(const QList<int>& logIndices)
{
    QSqlDatabase db = DatabaseManager::instance().getDatabase();
    
    if (!db.isOpen()) return false;

    QSqlQuery selectQuery(db);
    if (!selectQuery.exec("SELECT id FROM log_entries ORDER BY id DESC")) return false;

    QList<qint64> allIds;
    while (selectQuery.next()) {
        allIds.append(selectQuery.value(0).toLongLong());
    }

    
    
    
    
    if (allIds.size() != m_allLogs.size()) {
        qWarning() << "LogViewDialog: Memory/DB log count mismatch"
                   << "(memory:" << m_allLogs.size() << "db:" << allIds.size()
                   << "), refusing index-based delete to avoid wrong rows";
        QMessageBox::warning(this, tr("Clear Log"),
            tr("Database is busy, log entries are not fully synced yet. Please try again later."));
        return false;
    }

    QList<qint64> idsToDelete;
    for (int idx : logIndices) {
        if (idx >= 0 && idx < allIds.size()) {
            idsToDelete.append(allIds[idx]);
        }
    }

    if (idsToDelete.isEmpty()) return true;

    if (!db.transaction()) {
        qWarning() << "LogViewDialog: Failed to begin transaction for batch delete";
        return false;
    }

    constexpr int BATCH_SIZE = 500;
    bool hasError = false;
    for (int batchStart = 0; batchStart < idsToDelete.size(); batchStart += BATCH_SIZE) {
        QList<qint64> batch = idsToDelete.mid(batchStart, BATCH_SIZE);
        QStringList placeholders;
        for (int i = 0; i < batch.size(); ++i)
            placeholders << "?";
        QSqlQuery deleteQuery(db);
        deleteQuery.prepare(QString("DELETE FROM log_entries WHERE id IN (%1)").arg(placeholders.join(",")));
        for (qint64 id : batch)
            deleteQuery.addBindValue(id);
        if (!deleteQuery.exec()) {
            qWarning() << "LogViewDialog: Failed to delete log entries:" << deleteQuery.lastError().text();
            hasError = true;
            break;
        }
    }

    if (hasError) {
        db.rollback();
    } else {
        
        if (!db.commit()) {
            qWarning() << "LogViewDialog: Failed to commit log clear:" << db.lastError().text();
            db.rollback();
            hasError = true;
        }
    }
    return !hasError;
}

void LogViewDialog::showLogContextMenu(const QPoint& pos)
{
    QTableWidgetItem* item = m_logTable->itemAt(pos);
    if (!item) return;

    
    QSet<int> selectedRows;
    for (QTableWidgetItem* sel : m_logTable->selectedItems()) {
        selectedRows.insert(sel->row());
    }
    if (selectedRows.size() != 1) return;

    int row = item->row();

    QMenu menu(this);
    QAction* copyAction = menu.addAction(tr("Copy Log Content"));
    connect(copyAction, &QAction::triggered, this, [this, row]() {
        
        QStringList parts;
        for (int col = 1; col <= 4; ++col) {
            QTableWidgetItem* cellItem = m_logTable->item(row, col);
            if (cellItem) {
                parts.append(cellItem->text());
            }
        }
        QString text = parts.join("_");
        QApplication::clipboard()->setText(text);
    });

    menu.exec(m_logTable->viewport()->mapToGlobal(pos));
}
