/*
 * DataClonePro - Task Manager
 * Manages task queue and execution
 * Copyright (C) 2026
 */

#ifndef TASKMANAGER_H
#define TASKMANAGER_H

#include <QObject>
#include <QList>
#include <QMutex>
#include <QAtomicInt>
#include <QFuture>
#include <QSet>
#include <QTimer>
#include <memory>
#include <functional>
#include "task.h"

class TaskRepository;
class QThread;


class DbWriteWorker;

class TaskManager : public QObject
{
    Q_OBJECT
    friend class TestTaskManager;

public:
    explicit TaskManager(QObject *parent = nullptr);
    ~TaskManager();
    
      
    void setTaskRepository(TaskRepository* repository);
    
    
    void addTask(std::shared_ptr<Task> task, bool skipDbSave = false);
    bool removeTask(const QString& taskId);
    void startTask(const QString& taskId);
    void pauseTask(const QString& taskId);
    void resumeTask(const QString& taskId);
    void stopTask(const QString& taskId);
    
    void stopTaskAsync(const QString& taskId);
    
    bool stopTaskAndWait(const QString& taskId, int timeoutMs = 3000);
    void stopAllTasks();
    
    
    void startProcessing();
    void stopProcessing();
    
    
    QList<std::shared_ptr<Task>> getTasks() const;
    std::shared_ptr<Task> getTask(const QString& taskId) const;
    std::shared_ptr<Task> getCurrentTask() const;
    int getTaskCount() const;
    int getPendingTaskCount() const;
    
    void prepareShutdown();

    
    bool isProcessing() const;
    
      
    int saveAllTasks(int* totalCompleted = nullptr, int* alreadySaved = nullptr);

      
    bool hasPendingDbSaves() const;

      
    void retryPendingDbSaves();

      
    bool isPendingDbSave(const QString& taskId) const;
    
      
    void recoverZombieTasks();

      
    void startZombieCheckTimer();

      
    void stopZombieCheckTimer();
    
signals:
    void taskAdded(const QString& taskId);
    void taskRemoved(const QString& taskId);
    void taskStarted(const QString& taskId);
    void taskCompleted(const QString& taskId, bool success);
    void taskProgressUpdated(const QString& taskId, double progress);
    void taskStatusChanged(const QString& taskId, Task::Status status);
    void taskDatabaseError(const QString& taskId, const QString& errorMsg);
    void taskResultSaved(const QString& taskId);
    void processingStarted();
    void processingStopped();
    void allTasksCompleted();
    void taskAlreadyRunning(const QString& taskId);
    void mhlSkippedDueToIncompatibleAlgorithm(const QString& algorithmName);
    
    void taskErrorOccurred(const QString& taskId, const QString& errorMsg);
    
    void taskStopTimedOut(const QString& taskId);

private slots:
    void onTaskCompleted(Task* task, bool success, quint64 generation);
    void onTaskProgressUpdated(double progress);
    void onTaskStatusChanged(Task* task, Task::Status status, quint64 generation);
      
    void checkZombieTasksRuntime();

private:
    void processNextTask();
    void retryPendingDbSavesAsync();
    std::shared_ptr<Task> findTask(const QString& taskId) const;
    
    bool persistTaskStatus(TaskRepository* repository, const QString& taskId,
                           Task::Status status, const QDateTime& startedAt);

      
    void enqueueDbWrite(bool isResultSave, const QString& taskId,
                        bool isTerminal, Task::Status statusForFallback,
                        std::function<void()> exec);

      
    void stopDbWriteQueue();
    
      
    void saveTaskToDatabase(std::shared_ptr<Task> task);
    
      
    void saveTaskResultToDatabase(Task* task);
    
      
    bool saveTaskResultToDatabaseInternal(Task* task, bool sync);
    
    QList<std::shared_ptr<Task>> m_tasks;
    QHash<QString, int> m_taskIndex;  
    QSet<QString> m_asyncStoppingTaskIds;
    std::shared_ptr<Task> m_currentTask;
    mutable QMutex m_mutex;
    QAtomicInt m_processing;  
    QAtomicInt m_processingNextTask{0};  

    TaskRepository* m_repository;  
    std::atomic<bool> m_shuttingDown{false};

    
    QSet<QString> m_pendingDbSaveTaskIds;

    
    QSet<QString> m_failedRestartTaskIds;

    
    
    
    
    QHash<QString, Task::Status> m_pendingStatusUpdates;

    
    QTimer* m_zombieCheckTimer = nullptr;
    QTimer* m_pendingDbRetryTimer = nullptr;
    QAtomicInt m_pendingDbRetryQueued{0};

    
    QThread* m_dbWriteThread = nullptr;
    DbWriteWorker* m_dbWriteWorker = nullptr;
    std::atomic<bool> m_dbWriteAccepting{true};  
};

#endif 
