/*
 * DataClonePro - Disk Speed Test Dialog
 * Inspired by Blackmagic Disk Speed Test
 * Copyright (C) 2026
 */

#ifndef DISKSPEEDTESTDIALOG_H
#define DISKSPEEDTESTDIALOG_H

#include <QDialog>
#include <QTimer>
#include "models/datamodels.h"

class QLabel;
class QPushButton;
class QMenu;
class DiskSpeedTester;


class RoundButton : public QWidget
{
    Q_OBJECT
public:
    explicit RoundButton(QWidget* parent = nullptr);
    void setText(const QString& text);
    
signals:
    void clicked();
    
protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    
private:
    QString m_text;
    bool m_hovered;
    bool m_pressed;
};


class SpeedGauge : public QWidget
{
    Q_OBJECT
public:
    explicit SpeedGauge(const QString& title, QWidget* parent = nullptr);
    
    void setSpeed(double speedMBps);
    void setAverageSpeed(double avgSpeedMBps);
    void setMaxSpeed(double maxMBps);
    void setProgress(double percent);  
    void resetProgress();
    void resetAll();  
    double speed() const { return m_speed; }
    double maxSpeed() const { return m_maxSpeed; }

      
    bool autoAdjustRange(double speedMBps);
    
protected:
    void paintEvent(QPaintEvent* event) override;
    
private:
    QString m_title;
    double m_speed;
    double m_avgSpeed;
    double m_maxSpeed;
    double m_displaySpeed;  
    double m_progress;      
    double m_displayProgress;
    QTimer m_animTimer;
};

class DiskSpeedTestDialog : public QDialog
{
    Q_OBJECT

public:
    explicit DiskSpeedTestDialog(QWidget *parent = nullptr);
    ~DiskSpeedTestDialog();
    
    DiskSpeedTester* tester() const { return m_tester; }
    void pauseTest();
    void resumeTest();
    void shutdown();

private slots:
    void onStartStopClicked();
    void onSettingsClicked();
    void onSelectDrive();
    void onStressSizeChanged(QAction* action);
    void onTestStarted();
    void onWriteProgressUpdated(int percentage);
    void onReadProgressUpdated(int percentage);
    void onWriteSpeedUpdated(double speedMBps);
    void onReadSpeedUpdated(double speedMBps);
    void onAverageSpeedUpdated(double writeAvgMBps, double readAvgMBps, int testCount);
    void onTestCompleted(const SpeedTestResult& result);
    void onError(const QString& error);
    void onPaused();
    void onResumed();

protected:
    void closeEvent(QCloseEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void setupUI();
    void updateStartButton();
    void updateDriveLabelText(const QString& text);
    
    SpeedGauge* m_writeGauge;
    SpeedGauge* m_readGauge;
    RoundButton* m_startBtn;
    QPushButton* m_settingsBtn;
    QLabel* m_driveLabel;
    QString m_driveLabelFullText;
    QLabel* m_testCountLabel;
    QMenu* m_settingsMenu;
    
    DiskSpeedTester* m_tester;
    QString m_targetPath;
    int m_stressSizeGB;
    bool m_isRunning;
    bool m_isStopping = false; 
    bool m_pendingStartOnStop = false; 
    bool m_closed = false;   
    int m_testCount;
    static constexpr int kDefaultMaxRounds = 10;  
};

#endif 

