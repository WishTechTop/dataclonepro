#ifndef TRANSACTIONGUARD_H
#define TRANSACTIONGUARD_H

#include <QSqlDatabase>
#include <QSqlError>
#include <QDebug>
#include <QThread>
#include <QHash>

class TransactionGuard
{
public:
    explicit TransactionGuard(QSqlDatabase& db, int maxRetries = 0, int retryDelayMs = 200)
        : m_db(db)
        , m_active(false)
        , m_committed(false)
        , m_nested(false)
    {
        
        
        m_connName = m_db.connectionName();
        const int level = ++s_nestingByConnection[m_connName];

        
        
        
        if (level > 1) {
            qWarning() << "TransactionGuard: Nested transaction detected (level"
                       << level << ") on thread" << QThread::currentThreadId()
                       << "connection:" << m_connName
                       << "- SQLite does not support nested transactions;"
                       << "this guard is disabled to protect the outer transaction";
            m_nested = true;
            m_active = false;
            return;
        }

        for (int attempt = 0; attempt <= maxRetries; ++attempt) {
            m_active = m_db.transaction();
            if (m_active) break;
            if (attempt < maxRetries) {
                QThread::msleep(retryDelayMs);
            }
        }
        if (!m_active) {
            qWarning() << "TransactionGuard: Failed to begin transaction after"
                       << (maxRetries + 1) << "attempts:"
                       << m_db.lastError().text();
        }
    }

    ~TransactionGuard()
    {
        
        if (m_active && !m_committed) {
            if (!m_db.rollback()) {
                qWarning() << "TransactionGuard: Auto-rollback failed:"
                           << m_db.lastError().text();
            }
        }
        
        
        auto it = s_nestingByConnection.find(m_connName);
        if (it != s_nestingByConnection.end()) {
            if (--it.value() <= 0) {
                s_nestingByConnection.erase(it);
            }
        }
    }

    TransactionGuard(const TransactionGuard&) = delete;
    TransactionGuard& operator=(const TransactionGuard&) = delete;

    bool commit()
    {
        if (m_nested) {
            qWarning() << "TransactionGuard: Cannot commit - nested transaction is disabled";
            return false;
        }
        if (!m_active) {
            qWarning() << "TransactionGuard: Cannot commit - transaction not active";
            return false;
        }
        m_committed = m_db.commit();
        if (!m_committed) {
            
            
            m_commitErrorText = m_db.lastError().text();
            qWarning() << "TransactionGuard: Commit failed, attempting rollback:"
                       << m_commitErrorText;
            
            if (m_db.rollback()) {
                m_active = false;
            } else {
                qWarning() << "TransactionGuard: Rollback after commit failure also failed;"
                           << "keeping transaction active for destructor retry:"
                           << m_db.lastError().text();
                
            }
        } else {
            m_active = false;
        }
        return m_committed;
    }

    
    QString commitErrorText() const { return m_commitErrorText; }

    bool rollback()
    {
        
        if (m_nested) return false;
        if (!m_active) return true;
        bool ok = m_db.rollback();
        m_active = false;
        return ok;
    }

    bool isActive() const { return m_active; }
    bool isCommitted() const { return m_committed; }
     
    bool isNested() const { return m_nested; }

private:
    QSqlDatabase& m_db;
    bool m_active;
    bool m_committed;
    bool m_nested;
    QString m_connName;         
    QString m_commitErrorText;  
    
    static thread_local QHash<QString, int> s_nestingByConnection;
};

#endif 
