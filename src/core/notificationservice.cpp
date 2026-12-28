/*
 * DataClonePro - Notification Service Implementation
 * SMTP Email Sending
 * Copyright (C) 2026
 */

#include "notificationservice.h"
#include <QDateTime>
#include <QDebug>
#include <QSslCertificate>
#include <QCryptographicHash>
#include <QTimer>

NotificationService::NotificationService(const NotificationConfig& config, QObject *parent)
    : QObject(parent)
    , m_config(config)
    , m_socket(new QSslSocket(this))
    , m_smtpTimeoutTimer(new QTimer(this))
    , m_state(Disconnected)
{
    connect(m_socket, &QSslSocket::connected, this, &NotificationService::onSocketConnected);
    connect(m_socket, &QSslSocket::readyRead, this, &NotificationService::onSocketReadyRead);
    connect(m_socket, &QSslSocket::errorOccurred, this, &NotificationService::onSocketError);
    connect(m_socket, &QSslSocket::sslErrors, this, &NotificationService::onSslErrors);

    
    m_smtpTimeoutTimer->setSingleShot(true);
    m_smtpTimeoutTimer->setInterval(m_config.smtpTimeoutMs > 0 ? m_config.smtpTimeoutMs : 60000);
    connect(m_smtpTimeoutTimer, &QTimer::timeout, this, &NotificationService::onSmtpTimeout);
}

NotificationService::~NotificationService()
{
    m_smtpTimeoutTimer->stop();
    if (m_socket) {
        m_socket->disconnect();
        if (m_socket->state() != QAbstractSocket::UnconnectedState) {
            m_socket->disconnectFromHost();
        }
    }
}

void NotificationService::sendEmail(const QString& subject, const QString& body)
{
    if (!m_config.hasEmailConfig()) {
        emit notificationFailed("email", tr("Email not configured"));
        return;
    }
    
    static const int MAX_QUEUE_SIZE = 100;
    if (m_emailQueue.size() >= MAX_QUEUE_SIZE) {
        
        
        qWarning() << "NotificationService: Email queue full, rejecting new email";
        emit notificationFailed("email",
            tr("Email queue is full (%1 pending emails). Please try again later.").arg(MAX_QUEUE_SIZE));
        return;
    }

    m_emailQueue.enqueue({subject, body});
    
    if (m_sending) {
        return;
    }
    
    processNextEmail();
}

void NotificationService::processNextEmail()
{
    
    if (m_hasPendingConfig) {
        m_config = m_pendingConfig;
        m_hasPendingConfig = false;
        m_smtpTimeoutTimer->setInterval(m_config.smtpTimeoutMs > 0 ? m_config.smtpTimeoutMs : 60000);
        
        if (!m_config.emailEnabled) {
            m_emailQueue.clear();
        }
    }

    if (m_emailQueue.isEmpty()) {
        m_sending = false;
        return;
    }

    
    
    
    
    
    if (m_socket->state() != QAbstractSocket::UnconnectedState) {
        m_socket->abort();
    }

    m_sending = true;
    m_currentEmailFailed = false;
    PendingEmail email = m_emailQueue.dequeue();
    m_currentSubject = email.subject;
    m_currentBody = email.body;
    m_currentRetryCount = email.retryCount;
    m_responseBuffer.clear();
    m_ehloExtensions.clear();
    m_state = WaitingForGreeting;
    
    if (m_config.smtpPort == 465) {
        m_socket->connectToHostEncrypted(m_config.smtpServer, m_config.smtpPort);
    } else {
        m_socket->connectToHost(m_config.smtpServer, m_config.smtpPort);
    }

    
    m_smtpTimeoutTimer->start();
}

void NotificationService::notifyTaskCompleted(const QString& taskName, bool success)
{
    QString status = success ? tr("completed successfully") : tr("failed");
    QString subject = tr("Task %1 %2").arg(taskName, status);
    QString body = tr("Your backup task '%1' has %2.\n\nTime: %3")
        .arg(taskName, status, QDateTime::currentDateTime().toString(Qt::ISODate));
    
    if (emailEnabledNow()) {
        sendEmail(subject, body);
    }
}

void NotificationService::notifyError(const QString& taskName, const QString& error)
{
    QString subject = tr("Task %1 Error").arg(taskName);
    QString body = tr("Your backup task '%1' encountered an error:\n\n%2\n\nTime: %3")
        .arg(taskName, error, QDateTime::currentDateTime().toString(Qt::ISODate));
    
    if (emailEnabledNow()) {
        sendEmail(subject, body);
    }
}



bool NotificationService::emailEnabledNow() const
{
    return (m_hasPendingConfig ? m_pendingConfig : m_config).emailEnabled;
}

void NotificationService::setConfig(const NotificationConfig& config)
{
    
    
    if (m_sending) {
        m_pendingConfig = config;
        m_hasPendingConfig = true;
        return;
    }
    m_config = config;
    
    
    
    m_smtpTimeoutTimer->setInterval(m_config.smtpTimeoutMs > 0 ? m_config.smtpTimeoutMs : 60000);
}

NotificationConfig NotificationService::config() const
{
    return m_hasPendingConfig ? m_pendingConfig : m_config;
}

void NotificationService::onSocketConnected()
{
    
    m_state = WaitingForGreeting;
}

void NotificationService::onSocketReadyRead()
{
    m_responseBuffer += QString::fromUtf8(m_socket->readAll());
    
    
    const int lastNl = m_responseBuffer.lastIndexOf(QLatin1Char('\n'));
    if (lastNl >= 0) {
        QString lastLine = m_responseBuffer.left(lastNl);
        lastLine = lastLine.mid(lastLine.lastIndexOf(QLatin1Char('\n')) + 1).trimmed();
        if (lastLine.length() >= 3 && (lastLine.length() == 3 || lastLine.at(3) != QLatin1Char('-'))) {
            m_smtpTimeoutTimer->start();
        }
    }
    processSmtpResponse();
}

void NotificationService::onSocketError(QAbstractSocket::SocketError error)
{
    Q_UNUSED(error);
    
    if (m_state == Disconnected) return;
    
    
    if (m_state == WaitingForQuit) {
        completeAcceptedEmail("Connection closed after QUIT");
        return;
    }
    m_smtpTimeoutTimer->stop();
    if (m_currentEmailFailed) return;
    m_currentEmailFailed = true;
    QString errorMsg = m_socket->errorString();
    m_state = Disconnected;
    m_socket->abort();

    static const int MAX_RETRIES = 3;
    if (m_currentRetryCount < MAX_RETRIES) {
        PendingEmail retryEmail{m_currentSubject, m_currentBody, m_currentRetryCount + 1};
        m_emailQueue.enqueue(retryEmail);
        
        QTimer::singleShot(5000 * (m_currentRetryCount + 1), this, &NotificationService::processNextEmail);
    } else {
        emit notificationFailed("email", errorMsg);
        QTimer::singleShot(0, this, &NotificationService::processNextEmail);
    }
}

void NotificationService::onSmtpTimeout()
{
    
    if (m_state == Disconnected) {
        m_smtpTimeoutTimer->stop();
        return;
    }
    
    if (m_state == WaitingForQuit) {
        completeAcceptedEmail("Timeout waiting for reply to QUIT");
        return;
    }
    qWarning() << "NotificationService: SMTP timeout - aborting current email";
    if (m_currentEmailFailed) return;
    m_currentEmailFailed = true;
    m_state = Disconnected;
    if (m_socket->state() == QAbstractSocket::ConnectedState) {
        m_socket->write("QUIT\r\n");
        m_socket->flush();
    }
    m_socket->disconnectFromHost();

    static const int MAX_RETRIES = 3;
    if (m_currentRetryCount < MAX_RETRIES) {
        PendingEmail retryEmail{m_currentSubject, m_currentBody, m_currentRetryCount + 1};
        m_emailQueue.enqueue(retryEmail);
        
        
        const int timeoutRetryDelay = qBound(200, m_smtpTimeoutTimer->interval() * (m_currentRetryCount + 1), 5000);
        QTimer::singleShot(timeoutRetryDelay, this, &NotificationService::processNextEmail);
    } else {
        
        const int timeoutMs = m_config.smtpTimeoutMs > 0 ? m_config.smtpTimeoutMs : m_smtpTimeoutTimer->interval();
        emit notificationFailed("email",
            tr("SMTP server did not respond within %1 seconds.\n\n"
               "Possible cause: The server accepted the connection but is not sending data. "
               "Check your firewall, SMTP server address, and port settings.").arg(QString::number(timeoutMs / 1000.0, 'g', 3)));
        QTimer::singleShot(0, this, &NotificationService::processNextEmail);
    }
}

void NotificationService::completeAcceptedEmail(const char* reason)
{
    
    
    qWarning() << "NotificationService:" << reason
               << "- email was already accepted by the server";
    m_smtpTimeoutTimer->stop();
    m_state = Disconnected;
    m_socket->abort();
    emit notificationSent("email");
    QTimer::singleShot(0, this, &NotificationService::processNextEmail);
}

void NotificationService::onSslErrors(const QList<QSslError>& errors)
{
    if (m_currentEmailFailed) return;

    
    
    
    if (!m_config.shouldVerifySsl()) {
        qWarning() << "NotificationService: SSL verification is DISABLED (IgnoreErrors mode). "
                      "This should only be used in test environments!";
        m_socket->ignoreSslErrors();
        return;
    }
    
    QList<QSslError> criticalErrors;
    QList<QSslError> ignorableErrors;
    
    for (const QSslError& error : errors) {
        
        bool canIgnore = false;

        
        
        
        if (!m_config.allowedSslErrors.isEmpty() && error.error() != QSslError::HostNameMismatch) {
            QSslCertificate cert = error.certificate();
            if (!cert.isNull()) {
                QString fingerprint = cert.digest(QCryptographicHash::Sha256).toHex(':').toUpper();
                if (m_config.allowedSslErrors.contains(fingerprint)) {
                    canIgnore = true;
                    qDebug() << "NotificationService: Allowing error for trusted certificate fingerprint:" << fingerprint;
                }
            }
        }

        if (canIgnore) {
            ignorableErrors.append(error);
            continue;
        }

        switch (error.error()) {
            
            case QSslError::SelfSignedCertificate:
            case QSslError::SelfSignedCertificateInChain:
            case QSslError::UnableToGetLocalIssuerCertificate:
            case QSslError::CertificateUntrusted:
                if (m_config.allowSelfSigned()) {
                    canIgnore = true;
                    qDebug() << "NotificationService: Allowing self-signed certificate error:" << error.errorString();
                }
                break;
                
            
            
            case QSslError::HostNameMismatch:
                
                canIgnore = false;
                qWarning() << "NotificationService: Hostname mismatch detected - this is a critical security error that cannot be ignored";
                break;
                
            
            case QSslError::CertificateExpired:
            case QSslError::CertificateNotYetValid:
                
                canIgnore = false;
                break;
                
            
            default:
                if (!m_config.allowedSslErrors.isEmpty()) {
                    QSslCertificate cert = error.certificate();
                    if (!cert.isNull()) {
                        QString fingerprint = cert.digest(QCryptographicHash::Sha256).toHex(':').toUpper();
                        if (m_config.allowedSslErrors.contains(fingerprint)) {
                            canIgnore = true;
                            qDebug() << "NotificationService: Allowing error for trusted certificate:" << fingerprint;
                        }
                    }
                }
                break;
        }
        
        if (canIgnore) {
            ignorableErrors.append(error);
        } else {
            criticalErrors.append(error);
        }
    }
    
    
    if (!ignorableErrors.isEmpty()) {
        m_socket->ignoreSslErrors(ignorableErrors);
    }
    
    
    if (!criticalErrors.isEmpty()) {
        QStringList errorStrings;
        for (const QSslError& error : criticalErrors) {
            errorStrings.append(error.errorString());
            qWarning() << "NotificationService: SSL Error:" << error.errorString();
        }
        
        m_sslErrors = criticalErrors;
        emit sslErrorsOccurred(criticalErrors);
        
        
        if (m_config.sslVerifyMode == SslVerifyMode::Strict) {
            failCurrentEmail(tr("SSL verification failed: %1").arg(errorStrings.join("; ")));
        }
    }
}

bool NotificationService::shouldIgnoreSslError(const QSslError& error) const
{
    
    if (!m_config.allowedSslErrors.isEmpty() && error.error() != QSslError::HostNameMismatch) {
        QSslCertificate cert = error.certificate();
        if (!cert.isNull()) {
            QString fingerprint = cert.digest(QCryptographicHash::Sha256).toHex(':').toUpper();
            if (m_config.allowedSslErrors.contains(fingerprint)) return true;
        }
    }
    
    switch (error.error()) {
        case QSslError::SelfSignedCertificate:
        case QSslError::SelfSignedCertificateInChain:
        case QSslError::UnableToGetLocalIssuerCertificate:
        case QSslError::CertificateUntrusted:
            return m_config.allowSelfSigned();
            
        case QSslError::HostNameMismatch:
            
            return false;
            
        default:
            
            if (!m_config.allowedSslErrors.isEmpty()) {
                QSslCertificate cert = error.certificate();
                if (!cert.isNull()) {
                    QString fingerprint = cert.digest(QCryptographicHash::Sha256).toHex(':').toUpper();
                    return m_config.allowedSslErrors.contains(fingerprint);
                }
            }
            return false;
    }
}

void NotificationService::sendSmtpCommand(const QString& command)
{
    QString sanitized = command;
    sanitized.remove('\r').remove('\n');
    m_socket->write((sanitized + "\r\n").toUtf8());
    m_socket->flush();
}

QString NotificationService::sanitizeEmailAddress(const QString& addr)
{
    
    
    
    
    QString sanitized = addr;
    int cut = sanitized.size();
    const int cr = sanitized.indexOf('\r');
    if (cr >= 0) cut = qMin(cut, cr);
    const int lf = sanitized.indexOf('\n');
    if (lf >= 0) cut = qMin(cut, lf);
    sanitized.truncate(cut);
    
    QString result;
    result.reserve(sanitized.size());
    for (const QChar& ch : sanitized) {
        if (ch.category() != QChar::Other_Control)
            result.append(ch);
    }
    return result.trimmed();
}

void NotificationService::failCurrentEmail(const QString& errorMsg)
{
    if (m_currentEmailFailed) return;
    m_currentEmailFailed = true;
    m_state = Disconnected;
    m_smtpTimeoutTimer->stop();
    emit notificationFailed("email", errorMsg);
    m_socket->disconnectFromHost();
    QTimer::singleShot(0, this, &NotificationService::processNextEmail);
}



void NotificationService::failCurrentEmailWithRetry(int code, const QString& errorMsg)
{
    static const int MAX_RETRIES = 3;
    if (code >= 400 && code < 500 && !m_currentEmailFailed && m_currentRetryCount < MAX_RETRIES) {
        m_currentEmailFailed = true;
        m_state = Disconnected;
        m_smtpTimeoutTimer->stop();
        m_emailQueue.enqueue(PendingEmail{m_currentSubject, m_currentBody, m_currentRetryCount + 1});
        m_socket->abort();
        qWarning() << "NotificationService: transient SMTP reply" << code
                   << "- retrying (attempt" << (m_currentRetryCount + 1) << "of" << MAX_RETRIES << ")";
        QTimer::singleShot(5000 * (m_currentRetryCount + 1), this, &NotificationService::processNextEmail);
        return;
    }
    failCurrentEmail(errorMsg);
}

QString NotificationService::encodeBase64(const QString& text)
{
    return QString::fromLatin1(text.toUtf8().toBase64());
}




static QString encodeHeaderWords(const QString& text)
{
    const QByteArray utf8 = text.toUtf8();
    
    constexpr int CHUNK_BYTES = 45;
    QString result;
    for (int offset = 0; offset < utf8.size();) {
        int length = qMin(CHUNK_BYTES, utf8.size() - offset);
        
        while (offset + length < utf8.size() && (static_cast<unsigned char>(utf8.at(offset + length)) & 0xC0) == 0x80) {
            --length;
        }
        if (!result.isEmpty()) result += QStringLiteral("\r\n ");
        result += QStringLiteral("=?UTF-8?B?") + QString::fromLatin1(utf8.mid(offset, length).toBase64()) + QStringLiteral("?=");
        offset += length;
    }
    return result;
}

void NotificationService::startSmtpAuth()
{
    
    
    QStringList mechanisms;
    for (const QString& ext : m_ehloExtensions) {
        if (ext.section(QLatin1Char(' '), 0, 0).compare(QLatin1String("AUTH"), Qt::CaseInsensitive) == 0) {
            mechanisms = ext.section(QLatin1Char(' '), 1).toUpper().split(QLatin1Char(' '), Qt::SkipEmptyParts);
        }
    }

    
    if (!mechanisms.contains(QLatin1String("LOGIN")) && mechanisms.contains(QLatin1String("PLAIN"))) {
        m_state = WaitingForAuthPlain;
        
        sendSmtpCommand(QStringLiteral("AUTH PLAIN ") + encodeBase64(
            QString(QChar(0)) + m_config.emailUsername + QChar(0) + m_config.emailPassword));
        return;
    }

    m_state = WaitingForAuthLogin;
    sendSmtpCommand(QStringLiteral("AUTH LOGIN"));
}

void NotificationService::processSmtpResponse()
{
    while (m_responseBuffer.contains("\r\n")) {
        int idx = m_responseBuffer.indexOf("\r\n");
        QString line = m_responseBuffer.left(idx);
        m_responseBuffer = m_responseBuffer.mid(idx + 2);
        
        if (line.length() >= 4 && line[3] == '-') {
            if (line.length() > 4) {
                
                if (m_state == WaitingForEhlo || m_state == WaitingForEhloAfterTls) {
                    m_ehloExtensions.append(line.mid(4).trimmed());
                }
            }
            continue;
        }
        
        if (line.length() > 4 && line[3] == ' ') {
            
            if (m_state == WaitingForEhlo || m_state == WaitingForEhloAfterTls) {
                m_ehloExtensions.append(line.mid(4).trimmed());
            }
        }
        
        int code = line.left(3).toInt();
        
        if (code == 0) {
            qWarning() << "NotificationService: Invalid SMTP response (no numeric code):" << line;
            failCurrentEmail(tr("Invalid SMTP response: %1").arg(line));
            return;
        }
        
        if (m_currentEmailFailed) return;
        
        switch (m_state) {
        case WaitingForGreeting:
            if (code == 220) {
                m_state = WaitingForEhlo;
                sendSmtpCommand("EHLO localhost");
            } else {
                failCurrentEmailWithRetry(code, tr("SMTP server rejected connection.\n\nPossible cause: Incorrect SMTP server address or port.\n\nServer response: %1").arg(line));
            }
            break;
            
        case WaitingForEhlo:
            if (code == 250) {
                if (m_config.smtpPort != 465 && !m_socket->isEncrypted()) {
                    bool hasStartTls = false;
                    for (const QString& ext : m_ehloExtensions) {
                        if (ext.compare("STARTTLS", Qt::CaseInsensitive) == 0) {
                            hasStartTls = true;
                            break;
                        }
                    }
                    if (!hasStartTls) {
                        qWarning() << "NotificationService: Server does not support STARTTLS, refusing to send credentials in plain text";
                        failCurrentEmail(
                            tr("SMTP server does not support STARTTLS. Credentials would be sent in plain text. "
                               "Please use port 465 (SSL/TLS) or a server that supports STARTTLS."));
                        return;
                    }
                    m_state = WaitingForStartTls;
                    sendSmtpCommand("STARTTLS");
                } else {
                    startSmtpAuth();
                }
            } else {
                failCurrentEmailWithRetry(code, tr("SMTP EHLO command failed.\n\nPossible cause: The server does not support this protocol, or the SMTP port is incorrect (e.g., using an IMAP/POP3 port).\n\nServer response: %1").arg(line));
            }
            break;
            
        case WaitingForStartTls:
            if (code == 220) {
                
                
                disconnect(m_socket, &QSslSocket::encrypted, this, nullptr);
                m_socket->startClientEncryption();
                
                connect(m_socket, &QSslSocket::encrypted, this, [this]() {
                    m_state = WaitingForEhloAfterTls;
                    m_ehloExtensions.clear();
                    sendSmtpCommand("EHLO localhost");
                }, Qt::SingleShotConnection);
            } else {
                qWarning() << "NotificationService: STARTTLS rejected by server, aborting to prevent plaintext auth";
                
                failCurrentEmail(tr("STARTTLS not supported by server.\n\nPossible cause: The SMTP server does not support TLS encryption on this port. Try using port 465 (SSL/TLS) instead.\n\nServer response: %1").arg(line));
            }
            break;
            
        case WaitingForEhloAfterTls:
            if (code == 250) {
                startSmtpAuth();
            } else {
                failCurrentEmailWithRetry(code, tr("TLS handshake succeeded but EHLO failed.\n\nPossible cause: Server configuration issue.\n\nServer response: %1").arg(line));
            }
            break;
            
        case WaitingForAuthLogin:
            if (code == 334) {
                m_state = WaitingForUsername;
                sendSmtpCommand(encodeBase64(m_config.emailUsername));
            } else {
                failCurrentEmailWithRetry(code, tr("SMTP AUTH LOGIN not supported.\n\nPossible cause: The server requires a different authentication method, or this account has authentication disabled.\n\nServer response: %1").arg(line));
            }
            break;
            
        case WaitingForUsername:
            if (code == 334) {
                m_state = WaitingForPassword;
                sendSmtpCommand(encodeBase64(m_config.emailPassword));
            } else {
                failCurrentEmailWithRetry(code, tr("Username rejected by server.\n\nPossible cause: Email address format is incorrect, or this account is not allowed to send emails.\n\nServer response: %1").arg(line));
            }
            break;
            
        case WaitingForAuthPlain:
        case WaitingForPassword:
            if (code == 235) {
                m_state = WaitingForMailFrom;
                sendSmtpCommand(QString("MAIL FROM:<%1>").arg(sanitizeEmailAddress(m_config.emailUsername)));
            } else {
                failCurrentEmailWithRetry(code, tr("Authentication failed.\n\nPossible cause: Incorrect email authorization code or password. Many email providers require an app-specific authorization code instead of your login password.\n\nServer response: %1").arg(line));
            }
            break;
            
        case WaitingForMailFrom:
            if (code == 250) {
                m_state = WaitingForRcptTo;
                sendSmtpCommand(QString("RCPT TO:<%1>").arg(sanitizeEmailAddress(m_config.recipientEmail)));
            } else {
                failCurrentEmailWithRetry(code, tr("Sender address rejected.\n\nPossible cause: The email account does not have permission to send, or the sender address format is incorrect.\n\nServer response: %1").arg(line));
            }
            break;
            
        case WaitingForRcptTo:
            
            if (code == 250 || code == 251 || code == 252) {
                m_state = WaitingForData;
                sendSmtpCommand("DATA");
            } else {
                failCurrentEmailWithRetry(code, tr("Recipient address rejected.\n\nPossible cause: Recipient email address is incorrect or not accepted by the server.\n\nServer response: %1").arg(line));
            }
            break;
            
        case WaitingForData:
            if (code == 354) {
                m_state = WaitingForDataEnd;
                QString emailContent;
                QString safeFrom = sanitizeEmailAddress(m_config.emailUsername);
                QString safeTo = sanitizeEmailAddress(m_config.recipientEmail);
                emailContent += QString("From: %1\r\n").arg(safeFrom);
                emailContent += QString("To: %1\r\n").arg(safeTo);
                emailContent += "Subject: " + encodeHeaderWords(m_currentSubject) + "\r\n";
                emailContent += "MIME-Version: 1.0\r\n";
                emailContent += "Content-Type: text/plain; charset=UTF-8\r\n";
                emailContent += "Content-Transfer-Encoding: base64\r\n";
                emailContent += "\r\n";
                QString b64Body = encodeBase64(m_currentBody);
                for (int i = 0; i < b64Body.length(); i += 76) {
                    emailContent += b64Body.mid(i, 76) + "\r\n";
                }
                emailContent += ".\r\n";
                QByteArray emailData = emailContent.toUtf8();
                qint64 written = m_socket->write(emailData);
                if (written != emailData.size()) {
                    failCurrentEmail(tr("Failed to write email data to socket (written %1 of %2 bytes)").arg(written).arg(emailData.size()));
                    return;
                }
                m_socket->flush();
            } else {
                failCurrentEmailWithRetry(code, tr("DATA command rejected.\n\nPossible cause: Server refused to accept email data.\n\nServer response: %1").arg(line));
            }
            break;
            
        case WaitingForDataEnd:
            if (code == 250) {
                m_state = WaitingForQuit;
                sendSmtpCommand("QUIT");
            } else {
                failCurrentEmailWithRetry(code, tr("Email content rejected by server.\n\nPossible cause: Email content triggered server spam filter or policy restriction.\n\nServer response: %1").arg(line));
            }
            break;
            
        case WaitingForQuit:
            m_smtpTimeoutTimer->stop();
            m_state = Disconnected;
            m_socket->disconnectFromHost();
            emit notificationSent("email");
            QTimer::singleShot(0, this, &NotificationService::processNextEmail);
            break;
            
        default:
            break;
        }
    }
}
