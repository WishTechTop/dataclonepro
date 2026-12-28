/*
 * DataClonePro - System Info Dialog
 * Shows CPU, GPU, Memory, Network, Disk usage
 * Copyright (C) 2026
 */

#ifndef SYSTEMINFODIALOG_H
#define SYSTEMINFODIALOG_H

#include <QDialog>
#include <QTimer>
#include <QThread>
#include <QVector>
#include <QMutex>
#include <atomic>

class QLabel;
class QProgressBar;
class QVBoxLayout;
class QScrollArea;
class QWidget;
class QSpacerItem;


class UsageBar : public QWidget
{
    Q_OBJECT
public:
    explicit UsageBar(const QString& label, QWidget* parent = nullptr);
    void setValue(double percent);
    void setSecondaryValue(double percent);
    void setColor(const QColor& color);
    void setSecondaryColor(const QColor& color);
    void setValueText(const QString& text);
    void setLabel(const QString& label);
    
protected:
    void paintEvent(QPaintEvent* event) override;
    
private:
    QString m_label;
    QString m_valueText;
    double m_value;
    double m_secondaryValue;
    QColor m_color;
    QColor m_secondaryColor;
};


struct DiskInfo {
    QString name;
    QString mountPoint;
    qint64 totalBytes;
    qint64 usedBytes;
    qint64 freeBytes;
    double usagePercent;
};


struct SystemInfoData {
    double cpuUsage;
    QString cpuInfo;
    double memoryUsage;
    qint64 memTotal;
    qint64 memUsed;
    qint64 memAvailable;
    QString networkInfo;
    double networkUploadBytesPerSec;    
    double networkDownloadBytesPerSec;  
    QVector<DiskInfo> disks;
};


class SystemInfoWorker : public QObject
{
    Q_OBJECT
public:
    explicit SystemInfoWorker(QObject* parent = nullptr);
    ~SystemInfoWorker();

    void cancel(bool c = true) { m_cancelled.store(c); }
    bool isCancelled() const { return m_cancelled.load(); }

public slots:
    void collectInfo();

signals:
    void infoCollected(const SystemInfoData& data);
    void collectionFinished();

private:
    double getCpuUsage();
    double getMemoryUsage(qint64& total, qint64& used, qint64& available);
    QVector<DiskInfo> getDiskInfo();
    QString getNetworkInfo();
    void getNetworkSpeed(double& uploadBytesPerSec, double& downloadBytesPerSec);
    
    qint64 m_lastCpuIdle;
    qint64 m_lastCpuTotal;
    
    
    qint64 m_lastBytesSent;
    qint64 m_lastBytesReceived;
    qint64 m_lastNetworkTime;
    std::atomic<bool> m_cancelled{false};
};

class SystemInfoDialog : public QDialog
{
    Q_OBJECT
    friend class TestE2EUsageFlow;

public:
    explicit SystemInfoDialog(QWidget *parent = nullptr);
    ~SystemInfoDialog();

private slots:
    void onInfoCollected(const SystemInfoData& data);
    void onCollectionFinished();
    void requestUpdate();

protected:
    void closeEvent(QCloseEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    void setupUI();
    QString formatBytes(qint64 bytes);
    QString formatBitsPerSec(double bytesPerSec);  
    
    QTimer* m_updateTimer;
    QThread* m_workerThread;
    SystemInfoWorker* m_worker;
    
    
    UsageBar* m_cpuBar;
    QLabel* m_cpuDetailLabel;
    QLabel* m_cpuPercentLabel;
    
    
    UsageBar* m_memoryBar;
    QLabel* m_memoryDetailLabel;
    QLabel* m_memoryPercentLabel;
    
    
    UsageBar* m_networkBar;
    QLabel* m_networkDetailLabel;
    QLabel* m_networkSpeedLabel;
    
    
    QScrollArea* m_diskScrollArea;
    QWidget* m_diskContainer;
    QVBoxLayout* m_diskLayout;
    QVector<UsageBar*> m_diskBars;
    QVector<QLabel*> m_diskLabels;
    QVector<QLabel*> m_diskPercentLabels;
    QVector<QSpacerItem*> m_diskSpacers;
    QTimer* m_diskScrollBarHideTimer = nullptr;
    bool m_diskScrollBarVisible = false;
    bool m_updateInFlight = false;
};

#endif 

