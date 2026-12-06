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
    void stopAllTasks();
    
    
    void startProcessing();
    void stopProcessing();
    
    
    QList<std::shared_ptr<Task>> getTasks() const;
    std::shared_ptr<Task> getTask(const QString& taskId) const;
    std::shared_ptr<Task> getCurrentTask() const;
    int getTaskCount() const;
    int getPendingTaskCount() const;
    
    void prepareShutdown() {
        
        
        stopDbWriteQueue();
        
        
        retryPendingDbSaves();
        
        stopZombieCheckTimer();
        m_shuttingDown.store(true);
    }

    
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

private slots:
    void onTaskCompleted(bool success);
    void onTaskProgressUpdated(double progress);
    void onTaskStatusChanged(Task::Status status);
      
    void checkZombieTasksRuntime();

private:
    void processNextTask();
    std::shared_ptr<Task> findTask(const QString& taskId) const;

      
    void enqueueDbWrite(bool isResultSave, const QString& taskId,
                        bool isTerminal, Task::Status statusForFallback,
                        std::function<void()> exec);

      
    void stopDbWriteQueue();
    
      
    void saveTaskToDatabase(std::shared_ptr<Task> task);
    
      
    void saveTaskResultToDatabase(Task* task);
    
      
    bool saveTaskResultToDatabaseInternal(Task* task, bool sync);
    
    QList<std::shared_ptr<Task>> m_tasks;
    QHash<QString, int> m_taskIndex;  
    std::shared_ptr<Task> m_currentTask;
    mutable QMutex m_mutex;
    QAtomicInt m_processing;  
    QAtomicInt m_processingNextTask{0};  

    TaskRepository* m_repository;  
    std::atomic<bool> m_shuttingDown{false};

    
    QSet<QString> m_pendingDbSaveTaskIds;

    
    
    
    
    QHash<QString, Task::Status> m_pendingStatusUpdates;

    
    QTimer* m_zombieCheckTimer = nullptr;

    
    QThread* m_dbWriteThread = nullptr;
    DbWriteWorker* m_dbWriteWorker = nullptr;
    std::atomic<bool> m_dbWriteAccepting{true};  
};

#endif 
