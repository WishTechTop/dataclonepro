/*
 * DataClonePro - Notification Service
 * Sends email notifications via SMTP
 * Copyright (C) 2026
 */

#ifndef NOTIFICATIONSERVICE_H
#define NOTIFICATIONSERVICE_H

#include <QObject>
#include <QTcpSocket>
#include <QSslSocket>
#include <QQueue>
#include <QTimer>
#include "models/datamodels.h"

class NotificationService : public QObject
{
    Q_OBJECT

public:
    explicit NotificationService(const NotificationConfig& config, QObject *parent = nullptr);
    ~NotificationService();
    
    void sendEmail(const QString& subject, const QString& body);
    
    void notifyTaskCompleted(const QString& taskName, bool success);
    void notifyError(const QString& taskName, const QString& error);
    
    void setConfig(const NotificationConfig& config);
    NotificationConfig config() const;
    
signals:
    void notificationSent(const QString& type);
    void notificationFailed(const QString& type, const QString& error);
    void sslErrorsOccurred(const QList<QSslError>& errors);

private slots:
    void onSocketConnected();
    void onSocketReadyRead();
    void onSocketError(QAbstractSocket::SocketError error);
    void onSslErrors(const QList<QSslError>& errors);
    void onSmtpTimeout();

private:
    friend class TestNotificationService;
    void sendSmtpCommand(const QString& command);
    void processSmtpResponse();
    void processNextEmail();
    void failCurrentEmail(const QString& errorMsg);
    
    void failCurrentEmailWithRetry(int code, const QString& errorMsg);
    void completeAcceptedEmail(const char* reason);
    QString encodeBase64(const QString& text);
    
    void startSmtpAuth();
    
    bool emailEnabledNow() const;
    bool shouldIgnoreSslError(const QSslError& error) const;
    static QString sanitizeEmailAddress(const QString& addr);
    
    NotificationConfig m_config;
    
    NotificationConfig m_pendingConfig;
    bool m_hasPendingConfig = false;
    QSslSocket* m_socket;
    QTimer* m_smtpTimeoutTimer;
    QList<QSslError> m_sslErrors;
    
    
    enum SmtpState {
        Disconnected,
        Connected,
        WaitingForGreeting,
        WaitingForEhlo,
        WaitingForStartTls,
        WaitingForEhloAfterTls,
        WaitingForAuthLogin,
        WaitingForAuthPlain,
        WaitingForUsername,
        WaitingForPassword,
        WaitingForMailFrom,
        WaitingForRcptTo,
        WaitingForData,
        WaitingForDataEnd,
        WaitingForQuit
    };
    SmtpState m_state;
    
    struct PendingEmail {
        QString subject;
        QString body;
        int retryCount = 0;
    };
    QQueue<PendingEmail> m_emailQueue;
    bool m_sending = false;
    bool m_currentEmailFailed = false;
    int m_currentRetryCount = 0;
    QString m_currentSubject;
    QString m_currentBody;
    QString m_responseBuffer;
    QStringList m_ehloExtensions;
};

#endif 
