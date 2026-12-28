/*
 * DataClonePro - Settings Dialog
 * Copyright (C) 2026
 */

#ifndef SETTINGSDIALOG_H
#define SETTINGSDIALOG_H

#include <QDialog>
#include <atomic>
#include "models/datamodels.h"

class QLabel;
class QLineEdit;
class QSpinBox;
class QCheckBox;
class QTabWidget;
class QComboBox;
class QPushButton;
class NotificationService;

class SettingsDialog : public QDialog
{
    Q_OBJECT
    friend class MainWindow;
    friend class TestSettingsDialog;

public:
    explicit SettingsDialog(QWidget *parent = nullptr);
    ~SettingsDialog();
    
    
    NotificationConfig notificationConfig() const;
    void setNotificationConfig(const NotificationConfig& config);
    
    
    AppSettings appSettings() const;
    void setAppSettings(const AppSettings& settings);

protected:
    void closeEvent(QCloseEvent* event) override;
    
    void done(int result) override;
    void showEvent(QShowEvent* event) override;

private slots:
    void onTestEmailClicked();
    void onRecordFileDetailsToggled(bool checked);
    void onAlgorithmCheckChanged();

private:
    void setupUI();
    void setupGeneralTab();
    void setupNotificationTab();
    void setupChecksumAlgorithmTab();
    void saveChecksumSettings();
    void loadChecksumSettings();
    
    QTabWidget* m_tabWidget;
    
    
    QComboBox* m_defaultDestCountCombo;      
    QComboBox* m_taskListPageSizeCombo;      
    QComboBox* m_fileListPageSizeCombo;      
    QComboBox* m_defaultLanguageCombo;       
    QCheckBox* m_showArchivedTabCheck;       
    QComboBox* m_taskQueryDaysRangeCombo;    
    QComboBox* m_fileQueryDaysRangeCombo;    
    QCheckBox* m_recordFileDetailsCheck;
    QWidget* m_fileDetailDot;
    QLabel* m_fileDetailDescLabel;
    
    
    QCheckBox* m_emailEnabledCheck;
    QLineEdit* m_smtpServerEdit;
    QComboBox* m_smtpPortCombo;
    QLineEdit* m_emailUsernameEdit;
    QLineEdit* m_emailPasswordEdit;
    QLineEdit* m_recipientEmailEdit;
    QPushButton* m_testEmailBtn;
    QLabel* m_emailErrorLabel;
    
    
    QList<QCheckBox*> m_algorithmCheckboxes;          
    QComboBox* m_defaultAlgorithmCombo = nullptr;     
    
private:
    void updateEmailControlsState();
    std::atomic<bool> m_shuttingDown{false};
    bool m_emailTestBusy = false;
    quint64 m_emailTestGeneration = 0;
    NotificationService* m_emailTestService = nullptr;
};

#endif 

