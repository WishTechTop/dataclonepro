/*
 * DataClonePro - Task Manager Implementation
 * Copyright (C) 2026
 */

#include "taskmanager.h"
#include "taskrepository.h"
#include "shardmanager.h"
#include "models/dbmodels.h"
#include "utils/transactionguard.h"
#include <QMutexLocker>
#include <QtConcurrent>
#include <QPointer>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include <QDebug>
#include <QElapsedTimer>
#include <QCoreApplication>
#include <QTimer>
#include <QThread>
#include <QWaitCondition>













class DbWriteWorker : public QObject
{
    Q_OBJECT
public:
    struct Op {
        bool isResult = false;
        QString taskId;
        bool isTerminal = false;             
        Task::Status statusForFallback{};    
        std::function<void()> exec;          
    };

    explicit DbWriteWorker(QObject* parent = nullptr) : QObject(parent) {}

    
    
    
    void enqueue(bool isResult, const QString& taskId,
                 bool isTerminal, Task::Status statusForFallback,
                 std::function<void()> exec)
    {
        QMutexLocker locker(&m_mutex);
        if (!isResult) {
            for (int i = 0; i < m_queue.size(); ++i) {
                if (!m_queue[i].isResult && m_queue[i].taskId == taskId) {
                    
                    m_queue[i].isTerminal = isTerminal;
                    m_queue[i].statusForFallback = statusForFallback;
                    m_queue[i].exec = std::move(exec);
                    return;  
                }
            }
        }
        Op op;
        op.isResult = isResult;
        op.taskId = taskId;
        op.isTerminal = isTerminal;
        op.statusForFallback = statusForFallback;
        op.exec = std::move(exec);
        m_queue.append(op);
        m_cond.wakeOne();
    }

    
    bool waitForDrained(int timeoutMs)
    {
        QElapsedTimer timer;
        timer.start();
        QMutexLocker locker(&m_mutex);
        while (!m_queue.isEmpty() || m_active > 0) {
            if (timer.elapsed() >= timeoutMs) return false;
            locker.unlock();
            QThread::msleep(10);
            locker.relock();
        }
        return true;
    }

    
    void takeLeftovers(QStringList* outResultOps,
                       QHash<QString, Task::Status>* outTerminalStatusOps)
    {
        QMutexLocker locker(&m_mutex);
        for (const Op& op : m_queue) {
            if (op.isResult) {
                if (outResultOps) outResultOps->append(op.taskId);
            } else if (op.isTerminal && outTerminalStatusOps) {
                outTerminalStatusOps->insert(op.taskId, op.statusForFallback);
            }
            
        }
        m_queue.clear();
    }

    void requestStop()
    {
        QMutexLocker locker(&m_mutex);
        m_stop = true;
        m_cond.wakeAll();
    }

public slots:
    void process()
    {
        forever {
            Op op;
            {
                QMutexLocker locker(&m_mutex);
                while (m_queue.isEmpty() && !m_stop) {
                    m_cond.wait(&m_mutex);
                }
                if (m_queue.isEmpty() && m_stop) return;
                op = m_queue.takeFirst();
                m_active++;
            }
            {
                
                
                
                ShardManager::ThreadDbScope dbScope( true);
                op.exec();  
            }
            {
                QMutexLocker locker(&m_mutex);
                m_active--;
            }
        }
    }

private:
    QMutex m_mutex;
    QWaitCondition m_cond;
    QList<Op> m_queue;
    int m_active = 0;   
    bool m_stop = false;
};

TaskManager::TaskManager(QObject *parent)
    : QObject(parent)
    , m_processing(0)
    , m_repository(nullptr)
{
    
    m_zombieCheckTimer = new QTimer(this);
    m_zombieCheckTimer->setInterval(60000);
    connect(m_zombieCheckTimer, &QTimer::timeout, this, &TaskManager::checkZombieTasksRuntime);

    
    m_dbWriteThread = new QThread();
    m_dbWriteWorker = new DbWriteWorker();  
    m_dbWriteWorker->moveToThread(m_dbWriteThread);
    connect(m_dbWriteThread, &QThread::started, m_dbWriteWorker, &DbWriteWorker::process);
    m_dbWriteThread->start(QThread::LowPriority);
}

TaskManager::~TaskManager()
{
    
    
    
    if (m_dbWriteWorker) {
        m_dbWriteWorker->requestStop();
    }
    bool writeThreadStopped = true;
    if (m_dbWriteThread) {
        m_dbWriteThread->quit();
        writeThreadStopped = m_dbWriteThread->wait(5000);
        if (!writeThreadStopped) {
            
            
            
            
            
            
            qWarning() << "TaskManager: DB write thread still busy after 5s, "
                          "leaking thread object to avoid destruction crash";
        } else {
            delete m_dbWriteThread;
            m_dbWriteThread = nullptr;
        }
    }
    if (writeThreadStopped) {
        
        
        
        delete m_dbWriteWorker;
        m_dbWriteWorker = nullptr;
    }

    m_shuttingDown.store(true);
    QMutexLocker locker(&m_mutex);
    for (const auto& task : m_tasks) {
        if (task) {
            task->prepareShutdown();
        }
    }
    locker.unlock();
    
    QElapsedTimer timer;
    timer.start();
    while (QThreadPool::globalInstance()->activeThreadCount() > 0 && timer.elapsed() < 3000) {
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        QThread::msleep(50);
    }
}

void TaskManager::enqueueDbWrite(bool isResultSave, const QString& taskId,
                                 bool isTerminal, Task::Status statusForFallback,
                                 std::function<void()> exec)
{
    if (m_dbWriteWorker && m_dbWriteAccepting.load()) {
        m_dbWriteWorker->enqueue(isResultSave, taskId, isTerminal,
                                 statusForFallback, std::move(exec));
        return;
    }
    
    QMutexLocker locker(&m_mutex);
    if (!m_taskIndex.contains(taskId)) return;  
    if (isResultSave) {
        m_pendingDbSaveTaskIds.insert(taskId);
    } else if (isTerminal) {
        m_pendingStatusUpdates.insert(taskId, statusForFallback);
    }
}

void TaskManager::stopDbWriteQueue()
{
    m_dbWriteAccepting.store(false);
    if (!m_dbWriteWorker) return;

    if (!m_dbWriteWorker->waitForDrained(3000)) {
        
        QStringList resultOps;
        QHash<QString, Task::Status> terminalStatusOps;
        m_dbWriteWorker->takeLeftovers(&resultOps, &terminalStatusOps);
        QMutexLocker locker(&m_mutex);
        for (auto it = terminalStatusOps.constBegin(); it != terminalStatusOps.constEnd(); ++it) {
            if (m_taskIndex.contains(it.key())) {
                m_pendingStatusUpdates.insert(it.key(), it.value());
            }
        }
        for (const QString& id : resultOps) {
            if (m_taskIndex.contains(id)) {
                m_pendingDbSaveTaskIds.insert(id);
            }
        }
        qWarning() << "TaskManager: DB write queue drain timeout,"
                   << (resultOps.size() + terminalStatusOps.size())
                   << "op(s) demoted to pending sets";
    }

    m_dbWriteWorker->requestStop();
    if (m_dbWriteThread) {
        m_dbWriteThread->quit();
        if (!m_dbWriteThread->wait(3000)) {
            qWarning() << "TaskManager: DB write thread did not stop during shutdown";
        }
    }
}

void TaskManager::setTaskRepository(TaskRepository* repository)
{
    m_repository = repository;
}

void TaskManager::addTask(std::shared_ptr<Task> task, bool skipDbSave)
{
    if (!task) {
        return;
    }
    if (m_shuttingDown.load()) {
        qWarning() << "TaskManager: addTask called during shutdown, ignoring:" << task->getId();
        return;
    }

    QMutexLocker locker(&m_mutex);
    
    
    disconnect(task.get(), &Task::completed, this, &TaskManager::onTaskCompleted);
    disconnect(task.get(), &Task::progressUpdated, this, &TaskManager::onTaskProgressUpdated);
    disconnect(task.get(), &Task::statusChanged, this, &TaskManager::onTaskStatusChanged);
    disconnect(task.get(), &Task::mhlSkippedDueToIncompatibleAlgorithm, this, &TaskManager::mhlSkippedDueToIncompatibleAlgorithm);
    
    
    disconnect(task.get(), &Task::errorOccurred, this, nullptr);
    
    
    connect(task.get(), &Task::completed, this, &TaskManager::onTaskCompleted, Qt::QueuedConnection);
    connect(task.get(), &Task::progressUpdated, this, &TaskManager::onTaskProgressUpdated, Qt::QueuedConnection);
    connect(task.get(), &Task::statusChanged, this, &TaskManager::onTaskStatusChanged, Qt::QueuedConnection);
    connect(task.get(), &Task::mhlSkippedDueToIncompatibleAlgorithm, this, &TaskManager::mhlSkippedDueToIncompatibleAlgorithm, Qt::QueuedConnection);
    
    
    connect(task.get(), &Task::errorOccurred, this,
            [this, taskId = task->getId()](const QString& errorMsg) {
        emit taskErrorOccurred(taskId, errorMsg);
    }, Qt::QueuedConnection);
    
    if (m_taskIndex.contains(task->getId())) {
        qWarning() << "TaskManager: Task already exists:" << task->getId();
        return;
    }

    m_tasks.append(task);
    m_taskIndex.insert(task->getId(), m_tasks.size() - 1);
    
    locker.unlock();
    
    
    if (!skipDbSave) {
        saveTaskToDatabase(task);
    }
    
    emit taskAdded(task->getId());
}

bool TaskManager::removeTask(const QString& taskId)
{
    
    
    
    std::shared_ptr<Task> heldTask;
    bool needStop = false;

    
    
    std::shared_ptr<Task> flushTask;
    {
        QMutexLocker locker(&m_mutex);
        auto it = m_taskIndex.constFind(taskId);
        if (it != m_taskIndex.constEnd()) {
            const int idx = it.value();
            if (idx >= 0 && idx < m_tasks.size()) {
                const Task::Status st = m_tasks[idx]->getStatus();
                if ((st == Task::Status::Completed || st == Task::Status::Failed) &&
                    (m_pendingDbSaveTaskIds.contains(taskId) || m_pendingStatusUpdates.contains(taskId))) {
                    flushTask = m_tasks[idx];
                }
            }
        }
    }
    if (flushTask && m_repository && m_repository->getTaskById(taskId).isValid()) {
        if (!m_repository->updateTaskStatus(taskId, flushTask->getStatus())) {
            qWarning() << "TaskManager: Failed to flush terminal status of removed task:" << taskId;
        }
        if (!saveTaskResultToDatabaseInternal(flushTask.get(), true)) {
            qWarning() << "TaskManager: Failed to flush result of removed task:" << taskId;
        }
    }

    {
        QMutexLocker locker(&m_mutex);

        auto it = m_taskIndex.constFind(taskId);
        if (it == m_taskIndex.constEnd()) return false;

        int idx = it.value();
        if (idx < 0 || idx >= m_tasks.size()) return false;

        Task::Status status = m_tasks[idx]->getStatus();
        if (status == Task::Status::Pending ||
            status == Task::Status::Paused ||
            status == Task::Status::Completed ||
            status == Task::Status::Failed ||
            status == Task::Status::Waiting) {

            heldTask = m_tasks[idx];  
            needStop = (status == Task::Status::Paused);

            if (m_currentTask && m_currentTask->getId() == taskId) {
                m_currentTask.reset();
            }

            m_pendingDbSaveTaskIds.remove(taskId);
            m_pendingStatusUpdates.remove(taskId);  
            m_tasks.removeAt(idx);

            QHash<QString, int> newIndex;
            newIndex.reserve(m_taskIndex.size() - 1);
            for (auto jt = m_taskIndex.constBegin(); jt != m_taskIndex.constEnd(); ++jt) {
                if (jt.key() == taskId) continue;
                int oldIdx = jt.value();
                newIndex.insert(jt.key(), oldIdx > idx ? oldIdx - 1 : oldIdx);
            }
            m_taskIndex = std::move(newIndex);
        } else {
            return false;
        }
    }

    
    
    
    
    if (heldTask && needStop) {
        heldTask->stop();
    }

    
    
    
    if (heldTask && needStop) {
        if (!saveTaskResultToDatabaseInternal(heldTask.get(), true)) {
            qWarning() << "TaskManager: Failed to save partial result of removed paused task:" << taskId;
        }
    }

    
    
    if (heldTask) {
        QTimer::singleShot(0, this, [heldTask]() {   });
    }

    emit taskRemoved(taskId);
    return true;
}

void TaskManager::startTask(const QString& taskId)
{
    QMutexLocker locker(&m_mutex);
    
    
    auto it = m_taskIndex.constFind(taskId);
    if (it == m_taskIndex.constEnd()) return;
    int idx = it.value();
    if (idx < 0 || idx >= m_tasks.size()) return;
    auto task = m_tasks[idx];
    if (!task) return;
    
    
    Task::Status status = task->getStatus();
    if (status != Task::Status::Pending &&
        status != Task::Status::Failed &&
        status != Task::Status::Waiting &&
        status != Task::Status::Scanning) {
        return;
    }
    
    
    if (m_currentTask && m_currentTask->getStatus() == Task::Status::Running) {
        locker.unlock();
        emit taskAlreadyRunning(taskId);
        return;
    }

    
    
    
    if (m_currentTask && m_currentTask->getId() != taskId &&
        m_currentTask->getStatus() == Task::Status::Scanning) {
        locker.unlock();
        emit taskAlreadyRunning(taskId);
        return;
    }
    
    m_currentTask = task;
    locker.unlock();

    task->start();

    
    
    
    const bool startSucceeded = (task->getStatus() == Task::Status::Running ||
                                 task->getStatus() == Task::Status::Scanning);
    if (!startSucceeded) {
        QMutexLocker relock(&m_mutex);
        m_currentTask.reset();
        return;
    }

    emit taskStarted(taskId);
}

void TaskManager::pauseTask(const QString& taskId)
{
    auto task = findTask(taskId);
    if (task) {
        task->pause();
    }
}

void TaskManager::resumeTask(const QString& taskId)
{
    QMutexLocker locker(&m_mutex);

    auto it = m_taskIndex.constFind(taskId);
    if (it == m_taskIndex.constEnd()) return;
    int idx = it.value();
    if (idx < 0 || idx >= m_tasks.size()) return;
    auto task = m_tasks[idx];
    if (!task) return;

    if (task->getStatus() != Task::Status::Paused) {
        return;
    }

    if (m_currentTask && m_currentTask->getId() != taskId &&
        m_currentTask->getStatus() == Task::Status::Running) {
        locker.unlock();
        emit taskAlreadyRunning(taskId);
        return;
    }

    m_currentTask = task;
    locker.unlock();

    task->resume();
}

void TaskManager::stopTask(const QString& taskId)
{
    auto task = findTask(taskId);
    if (task) {
        task->stop();
    }
}

void TaskManager::stopAllTasks()
{
    
    m_processing.storeRelease(0);

    
    
    
    std::shared_ptr<Task> currentTaskCopy;
    {
        QMutexLocker locker(&m_mutex);
        if (m_currentTask) {
            currentTaskCopy = m_currentTask;  
            m_currentTask.reset();
        }
    }
    if (currentTaskCopy) {
        currentTaskCopy->stop();
    }

    
    QList<std::shared_ptr<Task>> tasksCopy;
    {
        QMutexLocker locker(&m_mutex);
        tasksCopy = m_tasks;
    }

    
    for (auto& task : tasksCopy) {
        auto status = task->getStatus();
        if (status == Task::Status::Waiting) {
            
            task->setStatus(task->getPreviousStatus());
        }
        
    }

    emit processingStopped();
}

void TaskManager::startProcessing()
{
    
    
    if (m_processing.loadAcquire()) {
        return;
    }

    m_processing.storeRelease(1);
    emit processingStarted();
    processNextTask();
}

void TaskManager::stopProcessing()
{
    
    
    m_processing.storeRelease(0);
    
    {
        QMutexLocker locker(&m_mutex);
        if (m_currentTask) {
            if (m_currentTask->getStatus() == Task::Status::Scanning) {
                m_currentTask->stop();
            } else {
                m_currentTask->pause();
            }
        }
    }
    
    emit processingStopped();
}

QList<std::shared_ptr<Task>> TaskManager::getTasks() const
{
    QMutexLocker locker(&m_mutex);
    return m_tasks;
}

std::shared_ptr<Task> TaskManager::getTask(const QString& taskId) const
{
    return findTask(taskId);
}

std::shared_ptr<Task> TaskManager::getCurrentTask() const
{
    QMutexLocker locker(&m_mutex);
    return m_currentTask;
}

int TaskManager::getTaskCount() const
{
    QMutexLocker locker(&m_mutex);
    return m_tasks.size();
}

int TaskManager::getPendingTaskCount() const
{
    QMutexLocker locker(&m_mutex);
    int count = 0;
    for (const auto& task : m_tasks) {
        if (task->getStatus() == Task::Status::Pending) {
            ++count;
        }
    }
    return count;
}

bool TaskManager::isProcessing() const
{
    
    
    return m_processing.loadAcquire() != 0;
}

void TaskManager::onTaskCompleted(bool success)
{
    
    if (m_shuttingDown.load()) return;

    Task* task = qobject_cast<Task*>(sender());
    if (!task) {
        return;
    }

    QString taskId = task->getId();
    auto taskPtr = findTask(taskId);
    if (!taskPtr) return;

    
    if (isPendingDbSave(taskId)) {
        saveTaskToDatabase(taskPtr);
        if (m_repository && m_repository->getTaskById(taskId).isValid()) {
            {
                QMutexLocker locker(&m_mutex);
                m_pendingDbSaveTaskIds.remove(taskId);
            }
            qDebug() << "TaskManager: Deferred task saved before result save:" << taskId;
            
            
            
            
            Task::Status currentStatus = taskPtr->getStatus();
            if (currentStatus != Task::Status::Pending) {
                
                QDateTime startedAt;
                if (currentStatus == Task::Status::Running) {
                    startedAt = taskPtr->getResult().startTime;
                }
                if (!m_repository->updateTaskStatus(taskId, currentStatus, startedAt) &&
                    (currentStatus == Task::Status::Completed || currentStatus == Task::Status::Failed)) {
                    
                    QMutexLocker locker(&m_mutex);
                    m_pendingStatusUpdates.insert(taskId, currentStatus);
                }
            }
        } else {
            
            
            qDebug() << "TaskManager: Task still pending-save, skipping result save:" << taskId;
            emit taskCompleted(taskId, success);
            
            
            return;
        }
    }

    
    
    
    saveTaskResultToDatabase(task);
    
    
    
#ifdef QT_DEBUG
    if (m_repository) {
        TaskRecord verifyRecord = m_repository->getTaskById(taskId);
        if (!verifyRecord.isValid()) {
            qDebug() << "TaskManager: DEBUG - Task completed but NOT found in database after save:" << taskId;
        } else {
            qDebug() << "TaskManager: Verified task in database:" << taskId
                     << "status:" << static_cast<int>(verifyRecord.status)
                     << "totalFiles:" << verifyRecord.totalFiles
                     << "successFiles:" << verifyRecord.successFiles;
        }
    }
#endif
    
    {
        QMutexLocker locker(&m_mutex);
        
        
        if (m_currentTask && m_currentTask->getId() == taskId) {
            Task::Status cur = m_currentTask->getStatus();
            if (cur == Task::Status::Completed || cur == Task::Status::Failed) {
                m_currentTask.reset();
            }
        }
    }
    
    emit taskCompleted(taskId, success);

    
    
    
    
    
    
    
    {
        QMutexLocker locker(&m_mutex);
        bool hasRunningTask = false;
        if (m_currentTask) {
            hasRunningTask = true;
        } else {
            for (const auto& t : m_tasks) {
                auto s = t->getStatus();
                if (s == Task::Status::Running || s == Task::Status::Scanning) {
                    hasRunningTask = true;
                    break;
                }
            }
        }
        if (!hasRunningTask) {
            locker.unlock();
            emit allTasksCompleted();
        }
    }

    
    
    
    
}

void TaskManager::onTaskProgressUpdated(double progress)
{
    Task* task = qobject_cast<Task*>(sender());
    if (task) {
        emit taskProgressUpdated(task->getId(), progress);
    }
}

void TaskManager::onTaskStatusChanged(Task::Status status)
{
    Task* task = qobject_cast<Task*>(sender());
    if (task) {
        QString taskId = task->getId();
        emit taskStatusChanged(taskId, status);

        if (m_repository) {
            
            
            if (isPendingDbSave(taskId)) {
                qDebug() << "TaskManager: Skipping updateTaskStatus for pending-save task:" << taskId;
                return;
            }

            
            
            
            
            if (status == Task::Status::Completed || status == Task::Status::Failed) {
                QPointer<TaskManager> safeThis = this;
                QPointer<TaskRepository> repoPtr = m_repository;
                enqueueDbWrite(false, taskId, true, status,
                    [safeThis, taskId, status, repoPtr]() {
                        if (!safeThis || safeThis->m_shuttingDown.load() || !repoPtr) return;
                        
                        {
                            auto liveTask = safeThis->findTask(taskId);
                            if (!liveTask) return;
                            if (liveTask->getStatus() != status) return;
                        }
                        if (repoPtr->updateTaskStatus(taskId, status)) return;
                        
                        qWarning() << "TaskManager: Terminal status write failed (queued writer), deferred:" << taskId;
                        {
                            QMutexLocker locker(&safeThis->m_mutex);
                            if (safeThis->m_taskIndex.contains(taskId)) {
                                safeThis->m_pendingStatusUpdates.insert(taskId, status);
                            }
                        }
                        emit safeThis->taskDatabaseError(taskId, tr("Failed to update task status in database"));
                    });
            } else {
                
                
                
                QPointer<TaskManager> safeThis = this;
                QPointer<TaskRepository> repoPtr = m_repository;
                
                
                
                
                QDateTime startedAt;
                if (status == Task::Status::Running) {
                    startedAt = task->getResult().startTime;
                }
                enqueueDbWrite(false, taskId, false, Task::Status::Pending,
                    [safeThis, taskId, status, repoPtr, startedAt]() {
                        if (!safeThis || safeThis->m_shuttingDown.load() || !repoPtr) return;
                        
                        {
                            auto liveTask = safeThis->findTask(taskId);
                            if (!liveTask) return;
                            if (liveTask->getStatus() != status) return;
                        }
                        if (!repoPtr->updateTaskStatus(taskId, status, startedAt)) {
                            
                            qWarning() << "TaskManager: Failed to update task status (queued writer):" << taskId;
                            emit safeThis->taskDatabaseError(taskId, tr("Failed to update task status in database"));
                        }
                    });
            }
        }
    }
}

void TaskManager::processNextTask()
{
    
    
    
    if (m_processingNextTask.fetchAndAddAcquire(1) != 0) {
        return;
    }
    
    
    
    struct ProcessingGuard {
        QAtomicInt& flag;
        ~ProcessingGuard() { flag.storeRelease(0); }
    } guard{m_processingNextTask};
    
    QMutexLocker locker(&m_mutex);
    
    
    if (m_currentTask && m_currentTask->getStatus() == Task::Status::Running) {
        return;
    }
    
    
    for (auto& task : m_tasks) {
        if (task->getStatus() == Task::Status::Pending) {
            m_currentTask = task;
            locker.unlock();
            
            emit taskStarted(task->getId());
            task->start();
            
            return;
        }
    }
    
    
    m_currentTask.reset();
    locker.unlock();
    
    emit allTasksCompleted();
}

std::shared_ptr<Task> TaskManager::findTask(const QString& taskId) const
{
    QMutexLocker locker(&m_mutex);
    
    
    auto it = m_taskIndex.constFind(taskId);
    if (it != m_taskIndex.constEnd()) {
        int idx = it.value();
        if (idx >= 0 && idx < m_tasks.size()) {
            return m_tasks[idx];
        }
    }
    
    return nullptr;
}

int TaskManager::saveAllTasks(int* totalCompleted, int* alreadySaved)
{
    if (!m_repository) {
        return 0;
    }

    
    QList<std::shared_ptr<Task>> tasksCopy;
    {
        QMutexLocker locker(&m_mutex);
        tasksCopy = m_tasks;
    }

    int savedCount = 0;
    int processedCount = 0;
    int existingCount = 0;

    for (const auto& task : tasksCopy) {
        if (!task) continue;

        processedCount++;

        
        TaskRecord existingRecord = m_repository->getTaskById(task->getId());
        if (existingRecord.isValid()) {
            
            qDebug() << "TaskManager: Task already exists in database, skipping:" << task->getId();
            existingCount++;
            continue;
        }

        
        TaskRecord record = TaskRecord::fromTaskConfig(task->getConfig(), task->getId());
        record.hasFileDetails = task->hasFileDetails();
        
        
        
        Task::Status currentTaskStatus = task->getStatus();
        record.status = (currentTaskStatus == Task::Status::Scanning || currentTaskStatus == Task::Status::Waiting)
                        ? Task::Status::Pending : currentTaskStatus;
        
        QDateTime createTime = task->getCreateTime();
        record.createdAt = createTime.isValid() ? createTime : QDateTime::currentDateTime();

        if (m_repository->saveTask(record)) {
            qDebug() << "TaskManager: Task config saved:" << task->getId();

            
            
            
            Task::Status status = task->getStatus();
            if (status == Task::Status::Completed || status == Task::Status::Failed) {
                saveTaskResultToDatabase(task.get());
            }
            savedCount++;
        } else {
            
            
            QMutexLocker locker(&m_mutex);
            m_pendingDbSaveTaskIds.insert(task->getId());
            qWarning() << "TaskManager: saveAllTasks config save failed, deferred:" << task->getId();
        }
    }
    
    if (totalCompleted) *totalCompleted = processedCount;
    if (alreadySaved) *alreadySaved = existingCount;
    
    return savedCount;
}

void TaskManager::saveTaskToDatabase(std::shared_ptr<Task> task)
{
    if (!m_repository || !task) {
        qWarning() << "TaskManager: Cannot save task - repository:" << (m_repository ? "valid" : "NULL")
                   << "task:" << (task ? task->getId() : "NULL");
        if (task) {
            emit taskDatabaseError(task->getId(), tr("Cannot save task (repository unavailable)"));
        }
        return;
    }
    
    
    TaskRecord existingRecord = m_repository->getTaskById(task->getId());
    if (existingRecord.isValid()) {
        
        qDebug() << "TaskManager: Task already exists in database, skipping save:" << task->getId();
        return;
    }
    
    
    
    TaskRecord record = TaskRecord::fromTaskConfig(task->getConfig(), task->getId());
    record.hasFileDetails = task->hasFileDetails();
    
    
    QDateTime createTime = task->getCreateTime();
    if (createTime.isValid()) {
        record.createdAt = createTime;
    }
    
    if (!m_repository->saveTask(record)) {
        
        QString lastError = m_repository->lastSaveError();
        bool isLocked = lastError.contains("locked", Qt::CaseInsensitive) ||
                       lastError.contains("busy", Qt::CaseInsensitive);
        if (isLocked) {
            
            qDebug() << "TaskManager: Task save deferred due to database lock:" << task->getId();
            QMutexLocker locker(&m_mutex);
            m_pendingDbSaveTaskIds.insert(task->getId());
        } else {
            qWarning() << "TaskManager: Failed to save task to database:" << task->getId();
            
            
            QMutexLocker locker(&m_mutex);
            m_pendingDbSaveTaskIds.insert(task->getId());
            emit taskDatabaseError(task->getId(), tr("Failed to save task config"));
        }
    } else {
        qDebug() << "TaskManager: Task saved to database:" << task->getId();
        
        QMutexLocker locker(&m_mutex);
        m_pendingDbSaveTaskIds.remove(task->getId());
    }
}

bool TaskManager::hasPendingDbSaves() const
{
    QMutexLocker locker(&m_mutex);
    
    
    return !m_pendingDbSaveTaskIds.isEmpty() || !m_pendingStatusUpdates.isEmpty();
}

bool TaskManager::isPendingDbSave(const QString& taskId) const
{
    QMutexLocker locker(&m_mutex);
    return m_pendingDbSaveTaskIds.contains(taskId);
}

void TaskManager::retryPendingDbSaves()
{
    
    QHash<QString, Task::Status> pendingStatus;
    {
        QMutexLocker locker(&m_mutex);
        pendingStatus = m_pendingStatusUpdates;
    }
    for (auto it = pendingStatus.constBegin(); it != pendingStatus.constEnd(); ++it) {
        if (!m_repository) break;

        
        TaskRecord rec = m_repository->getTaskById(it.key());
        if (!rec.isValid()) {
            qWarning() << "TaskManager: Pending terminal-status task no longer exists in DB, dropping:" << it.key();
            QMutexLocker locker(&m_mutex);
            m_pendingStatusUpdates.remove(it.key());
            continue;
        }

        
        
        
        
        
        auto memTask = findTask(it.key());
        if (memTask) {
            Task::Status memStatus = memTask->getStatus();
            if (memStatus == Task::Status::Running || memStatus == Task::Status::Scanning ||
                memStatus == Task::Status::Paused) {
                qDebug() << "TaskManager: Dropping stale terminal status for active task:" << it.key();
                QMutexLocker locker(&m_mutex);
                m_pendingStatusUpdates.remove(it.key());
                continue;
            }
            
            
            
            
            
            
            if (memStatus != it.value()) {
                qDebug() << "TaskManager: Dropping stale terminal status for restarted task:" << it.key()
                         << "(in-memory:" << static_cast<int>(memStatus) << ")";
                QMutexLocker locker(&m_mutex);
                m_pendingStatusUpdates.remove(it.key());
                continue;
            }
        } else if (rec.status != it.value()) {
            
            qDebug() << "TaskManager: Dropping stale terminal status (no in-memory task):" << it.key()
                     << "(db:" << static_cast<int>(rec.status) << ")";
            QMutexLocker locker(&m_mutex);
            m_pendingStatusUpdates.remove(it.key());
            continue;
        }

        if (m_repository->updateTaskStatus(it.key(), it.value())) {
            QMutexLocker locker(&m_mutex);
            m_pendingStatusUpdates.remove(it.key());
            qDebug() << "TaskManager: Deferred terminal status saved:" << it.key()
                     << "->" << static_cast<int>(it.value());
        }
    }

    QSet<QString> pendingIds;
    {
        QMutexLocker locker(&m_mutex);
        pendingIds = m_pendingDbSaveTaskIds;
    }

    for (const QString& taskId : pendingIds) {
        auto task = findTask(taskId);
        if (!task) {
            
            qWarning() << "TaskManager: Pending-save task no longer exists, dropping result save:" << taskId;
            QMutexLocker locker(&m_mutex);
            m_pendingDbSaveTaskIds.remove(taskId);
            continue;
        }
        
        saveTaskToDatabase(task);
        
        if (m_repository && m_repository->getTaskById(taskId).isValid()) {
            
            Task::Status currentStatus = task->getStatus();
            if (currentStatus != Task::Status::Pending) {
                
                
                
                QDateTime startedAt;
                if (currentStatus == Task::Status::Running) {
                    startedAt = task->getResult().startTime;
                }
                if (!m_repository->updateTaskStatus(taskId, currentStatus, startedAt) &&
                    (currentStatus == Task::Status::Completed || currentStatus == Task::Status::Failed)) {
                    QMutexLocker locker(&m_mutex);
                    m_pendingStatusUpdates.insert(taskId, currentStatus);
                }
            }
            
            
            
            bool resultSaveOk = true;
            if (currentStatus == Task::Status::Completed || currentStatus == Task::Status::Failed) {
                
                
                
                if (QThread::currentThread() == QCoreApplication::instance()->thread()) {
                    resultSaveOk = saveTaskResultToDatabaseInternal(task.get(), true);
                } else {
                    resultSaveOk = false;
                    
                    
                    {
                        QMutexLocker locker(&m_mutex);
                        if (m_taskIndex.contains(taskId)) {
                            m_pendingDbSaveTaskIds.insert(taskId);
                        }
                    }
                    QPointer<TaskManager> safeThis = this;
                    QMetaObject::invokeMethod(safeThis, [safeThis]() {
                        if (!safeThis || safeThis->m_shuttingDown.load()) return;
                        safeThis->retryPendingDbSaves();
                    }, Qt::QueuedConnection);
                }
            }
            if (resultSaveOk) {
                QMutexLocker locker(&m_mutex);
                m_pendingDbSaveTaskIds.remove(taskId);
                qDebug() << "TaskManager: Deferred task saved successfully:" << taskId;
            } else {
                
                qDebug() << "TaskManager: Deferred task result save still pending:" << taskId;
            }
        }
    }
}

void TaskManager::saveTaskResultToDatabase(Task* task)
{
    if (!m_repository || !task) {
        qWarning() << "TaskManager: Cannot save task result - repository:" << (m_repository ? "valid" : "NULL")
                   << "task:" << (task ? task->getId() : "NULL");
        if (task) {
            emit taskDatabaseError(task->getId(), tr("Failed to save task result (repository unavailable)"));
        }
        return;
    }
    
    saveTaskResultToDatabaseInternal(task, false);
}

bool TaskManager::saveTaskResultToDatabaseInternal(Task* task, bool sync)
{
    
    
    if (!m_repository) {
        qWarning() << "TaskManager: Cannot save task result - no repository set:" << task->getId();
        return false;
    }

    
    QString taskId = task->getId();
    TaskResult result = task->getResult();
    qint64 copyDurationMs = task->getTimeInfo().actualDurationMs;
    
    
    QList<SubTaskTimeInfo> subTaskTimeInfoList = task->getSubTaskTimeInfo();
    QMap<QString, SubTaskTimeRecord> subTaskRecords;
    for (const SubTaskTimeInfo& info : subTaskTimeInfoList) {
        if (!info.subTaskId.isEmpty() && info.timeInfo.hasStarted()) {
            SubTaskTimeRecord record;
            record.subTaskId = info.subTaskId;
            record.startTime = info.timeInfo.startTime;
            record.endTime = info.timeInfo.endTime;
            record.durationMs = info.timeInfo.actualDurationMs;
            record.avgSpeedMBps = info.timeInfo.avgSpeedMBps;
            subTaskRecords[info.subTaskId] = record;
        }
    }
    
    
    
    
    QList<SubTaskProgress> subTasks = task->getSubTasks();
    QList<FileRecord> fileRecords;
    
    for (int si = 0; si < subTasks.size(); ++si) {
        const SubTaskProgress& subTask = subTasks[si];
        if (subTask.type == SubTaskType::Copy) {
            QString subtaskId = QString::number(si);
            for (const FileProgress& progress : subTask.copyFiles) {
                FileRecord record = FileRecord::fromFileProgress(progress, taskId);
                record.subtaskId = subtaskId;
                if (record.destinationPath.isEmpty()) {
                    record.destinationPath = subTask.destinationPath;
                }
                fileRecords.append(record);
            }
        }
    }
    
    
    QString dbPath = m_repository->getDatabasePathForTask(taskId);
    if (dbPath.isEmpty()) {
        auto& sm = ShardManager::instance();
        QList<ShardManager::ShardInfo> shards = sm.getAllShardInfo();
        for (const auto& shard : shards) {
            if (shard.isActive && shard.isLoaded) {
                dbPath = shard.filePath;
                break;
            }
        }
    }
    
    bool taskHasFileDetails = task->hasFileDetails();

    
    
    double taskProgress = task->getProgress();

    
    auto doSave = [dbPath, taskId, result, copyDurationMs, subTaskRecords, fileRecords, taskHasFileDetails, taskProgress]() -> bool {
        bool hasError = false;
        QString tempConnName;

        QSqlDatabase db = ShardManager::instance().createTemporaryConnection(dbPath, "tasksave");
        if (!db.isValid() || !db.isOpen()) {
            qWarning() << "TaskManager: Failed to open database for task save:" << taskId;
            return false;
        }
        tempConnName = db.connectionName();

        {
            TransactionGuard guard(db, 3, 200);
            if (!guard.isActive()) {
                qWarning() << "TaskManager: Failed to begin transaction for task save:" << taskId;
                return false;
            }

            {
                QSqlQuery q(db);
                q.prepare(R"(
                    UPDATE tasks SET
                        total_files = :total_files, success_files = :success_files,
                        failed_files = :failed_files, skipped_files = :skipped_files,
                        total_bytes = :total_bytes, copied_bytes = :copied_bytes,
                        copy_duration_ms = :copy_duration_ms,
                        avg_speed_mbps = :avg_speed_mbps,
                        started_at = :started_at, completed_at = :completed_at,
                        has_file_details = :has_file_details,
                        progress = :progress
                    WHERE id = :id
                )");
                q.bindValue(":total_files", result.totalFiles);
                q.bindValue(":success_files", result.successFiles);
                q.bindValue(":failed_files", result.failedFiles);
                q.bindValue(":skipped_files", result.skippedFiles);
                q.bindValue(":total_bytes", result.totalBytes);
                q.bindValue(":copied_bytes", result.copiedBytes);
                q.bindValue(":copy_duration_ms", copyDurationMs);
                q.bindValue(":avg_speed_mbps", result.avgSpeedMBps);
                q.bindValue(":started_at", result.startTime.isValid() ? result.startTime.toString(Qt::ISODateWithMs) : QVariant());
                q.bindValue(":completed_at", result.endTime.isValid() ? result.endTime.toString(Qt::ISODateWithMs) : QVariant());
                q.bindValue(":has_file_details", taskHasFileDetails ? 1 : 0);
                q.bindValue(":progress", taskProgress);
                q.bindValue(":id", taskId);
                
                
                if (!q.exec() || q.numRowsAffected() == 0) {
                    qWarning() << "TaskManager: Failed to update task result:" << taskId << q.lastError().text();
                    hasError = true;
                }
            }

            if (!hasError) {
                for (auto it = subTaskRecords.constBegin(); it != subTaskRecords.constEnd(); ++it) {
                    const SubTaskTimeRecord& rec = it.value();
                    QSqlQuery q(db);
                    q.prepare(R"(
                        INSERT INTO subtask_time_records
                            (task_id, subtask_id, started_at, completed_at, duration_ms, avg_speed_mbps)
                        VALUES (:task_id, :subtask_id, :started_at, :completed_at, :duration_ms, :avg_speed_mbps)
                        ON CONFLICT(task_id, subtask_id) DO UPDATE SET
                            started_at = excluded.started_at,
                            completed_at = excluded.completed_at,
                            duration_ms = excluded.duration_ms,
                            avg_speed_mbps = excluded.avg_speed_mbps
                    )");
                    q.bindValue(":task_id", taskId);
                    q.bindValue(":subtask_id", rec.subTaskId);
                    q.bindValue(":started_at", rec.startTime.isValid() ? rec.startTime.toString(Qt::ISODateWithMs) : QVariant());
                    q.bindValue(":completed_at", rec.endTime.isValid() ? rec.endTime.toString(Qt::ISODateWithMs) : QVariant());
                    q.bindValue(":duration_ms", rec.durationMs);
                    q.bindValue(":avg_speed_mbps", rec.avgSpeedMBps);
                    if (!q.exec()) {
                        qWarning() << "TaskManager: Failed to save subtask time record:" << taskId << rec.subTaskId << q.lastError().text();
                        hasError = true;
                        break;
                    }
                }
            }

            
            
            
            
            
            if (!hasError && !fileRecords.isEmpty() && taskHasFileDetails) {
                QSqlQuery delQ(db);
                delQ.prepare("DELETE FROM file_records WHERE task_id = :id");
                delQ.bindValue(":id", taskId);
                if (!delQ.exec()) {
                    qWarning() << "TaskManager: Failed to delete old file records:" << taskId << delQ.lastError().text();
                    hasError = true;
                }

                if (!hasError) {
                    QSqlQuery q(db);
                    q.prepare(R"(
                        INSERT INTO file_records (
                            task_id, subtask_id, file_path, file_name, file_extension, file_size,
                            bytes_copied, progress, status, error_message,
                            checksum, checksum_type, checksum_date, destination_path, created_date
                        ) VALUES (
                            :task_id, :subtask_id, :file_path, :file_name, :file_extension, :file_size,
                            :bytes_copied, :progress, :status, :error_message,
                            :checksum, :checksum_type, :checksum_date, :destination_path, :created_date
                        )
                    )");
                    for (const FileRecord& fr : fileRecords) {
                        q.bindValue(":task_id", fr.taskId);
                        q.bindValue(":subtask_id", fr.subtaskId);
                        q.bindValue(":file_path", fr.filePath);
                        q.bindValue(":file_name", fr.fileName);
                        q.bindValue(":file_extension", fr.fileExtension);
                        q.bindValue(":file_size", fr.fileSize);
                        q.bindValue(":bytes_copied", fr.bytesCopied);
                        q.bindValue(":progress", fr.progress);
                        q.bindValue(":status", static_cast<int>(fr.status));
                        q.bindValue(":error_message", fr.errorMessage);
                        q.bindValue(":checksum", fr.checksum);
                        q.bindValue(":checksum_type", static_cast<int>(fr.checksumType));
                        q.bindValue(":checksum_date", fr.checksumDate.isValid() ? fr.checksumDate.toString(Qt::ISODate) : QVariant());
                        q.bindValue(":destination_path", fr.destinationPath);
                        q.bindValue(":created_date", fr.createdDate.isValid() ? fr.createdDate.toString(Qt::ISODate) : QVariant());
                        if (!q.exec()) {
                            qWarning() << "TaskManager: Failed to insert file record:" << taskId << fr.fileName << q.lastError().text();
                            hasError = true;
                            break;
                        }
                    }
                }
            }

            if (!hasError) {
                if (!guard.commit()) {
                    qWarning() << "TaskManager: Failed to commit task result transaction:" << taskId;
                    hasError = true;
                } else if (!fileRecords.isEmpty() && taskHasFileDetails) {
                    qDebug() << "TaskManager: Saved" << fileRecords.size() << "file records for task:" << taskId;
                }
            }
        }
        
        
        db = QSqlDatabase();
        if (!tempConnName.isEmpty()) {
            ShardManager::instance().releaseTemporaryConnection(tempConnName);
        }
        return !hasError;
    };

    if (sync) {
        bool success = doSave();
        if (success) {
            emit taskResultSaved(taskId);
        } else {
            
            
            bool taskExists;
            {
                QMutexLocker locker(&m_mutex);
                taskExists = m_taskIndex.contains(taskId);
                if (taskExists) {
                    
                    m_pendingDbSaveTaskIds.insert(taskId);
                    qDebug() << "TaskManager: Task result save deferred (sync), added to pending set:" << taskId;
                }
            }
            if (!taskExists) {
                qWarning() << "TaskManager: Result save failed for already-removed task, not deferred:" << taskId;
            }
        }
        return success;
    } else {
        QPointer<TaskManager> safeThis = this;
        
        
        enqueueDbWrite(true, taskId, false, Task::Status::Pending,
            [safeThis, doSave, taskId]() {
                if (!safeThis || safeThis->m_shuttingDown.load()) return;
                bool success = doSave();
                if (!safeThis || safeThis->m_shuttingDown.load()) return;
                if (success) {
                    QMetaObject::invokeMethod(safeThis, [safeThis, taskId]() {
                        if (!safeThis || safeThis->m_shuttingDown.load()) return;
                        emit safeThis->taskResultSaved(taskId);
                    }, Qt::QueuedConnection);
                } else {
                    
                    QMutexLocker locker(&safeThis->m_mutex);
                    
                    
                    if (safeThis->m_taskIndex.contains(taskId)) {
                        safeThis->m_pendingDbSaveTaskIds.insert(taskId);
                        qDebug() << "TaskManager: Task result save deferred (queued writer), added to pending set:" << taskId;
                    } else {
                        qWarning() << "TaskManager: Result save failed for already-removed task, not deferred:" << taskId;
                    }
                }
            });
        return true;  
    }
}

void TaskManager::recoverZombieTasks()
{
    if (!m_repository) {
        qWarning() << "TaskManager: Cannot recover zombie tasks - repository not set";
        return;
    }
    
    
    QList<TaskRecord> runningTasks = m_repository->getTasksByStatus(Task::Status::Running, true);
    QList<TaskRecord> zombieTasks = runningTasks;
    zombieTasks += m_repository->getTasksByStatus(Task::Status::Scanning, true);
    zombieTasks += m_repository->getTasksByStatus(Task::Status::Paused, true);
    
    
    zombieTasks += m_repository->getTasksByStatus(Task::Status::Waiting, true);
    if (zombieTasks.isEmpty()) {
        qDebug() << "TaskManager: No zombie tasks found";
        return;
    }
    
    qDebug() << "TaskManager: Found" << zombieTasks.size() << "zombie task(s), recovering...";
    
    
    
    for (const TaskRecord& record : zombieTasks) {
        bool ok = m_repository->updateTaskStatus(record.id, Task::Status::Failed);
        if (ok) {
            qDebug() << "TaskManager: Recovered zombie task:" << record.id << "-> Failed";
        } else {
            qWarning() << "TaskManager: Failed to recover zombie task:" << record.id;
        }
    }
}

void TaskManager::startZombieCheckTimer()
{
    if (m_zombieCheckTimer && !m_zombieCheckTimer->isActive()) {
        m_zombieCheckTimer->start();
        qDebug() << "TaskManager: Zombie check timer started (60s interval)";
    }
}

void TaskManager::stopZombieCheckTimer()
{
    if (m_zombieCheckTimer && m_zombieCheckTimer->isActive()) {
        m_zombieCheckTimer->stop();
        qDebug() << "TaskManager: Zombie check timer stopped";
    }
}

void TaskManager::checkZombieTasksRuntime()
{
    if (!m_repository || m_shuttingDown.load()) {
        return;
    }

    
    
    
    
    
    
    QList<TaskRecord> runningTasks = m_repository->getTasksByStatus(Task::Status::Running, true);
    QList<TaskRecord> scanningTasks = m_repository->getTasksByStatus(Task::Status::Scanning, true);
    QList<TaskRecord> pausedTasks = m_repository->getTasksByStatus(Task::Status::Paused, true);
    QList<TaskRecord> candidates = runningTasks + scanningTasks + pausedTasks;

    if (candidates.isEmpty()) {
        return;
    }

    int recoveredCount = 0;
    for (const TaskRecord& record : candidates) {
        
        std::shared_ptr<Task> task = findTask(record.id);
        if (!task) {
            
            bool ok = m_repository->updateTaskStatus(record.id, Task::Status::Failed);
            if (ok) {
                qWarning() << "TaskManager: Runtime zombie recovery - task" << record.id
                           << "marked as Failed (object missing, DB status was"
                           << static_cast<int>(record.status) << ")";
                emit taskStatusChanged(record.id, Task::Status::Failed);
                recoveredCount++;
            } else {
                qWarning() << "TaskManager: Failed to recover runtime zombie task:" << record.id;
            }
        }
    }

    if (recoveredCount > 0) {
        qDebug() << "TaskManager: Runtime zombie check recovered" << recoveredCount << "task(s)";
    }
}


#include "taskmanager.moc"

