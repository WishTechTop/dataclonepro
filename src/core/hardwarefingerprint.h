/*
 * DataClonePro - Hardware Fingerprint Generator
 * Generates unique machine identifier based on hardware information
 * Copyright (C) 2026
 */

#ifndef HARDWAREFINGERPRINT_H
#define HARDWAREFINGERPRINT_H

#include <QString>
#include <QCryptographicHash>
#include <QMutex>
#include <atomic>

  
class HardwareFingerprint
{
public:
      
    static HardwareFingerprint& instance();

      
    void initialize();

      
    QString getFingerprint() const;

      
    QString getFullFingerprint() const;

      
    QString generateTaskId() const;

      
    bool isInitialized() const { return m_initialized; }

private:
    HardwareFingerprint();
    ~HardwareFingerprint() = default;
    HardwareFingerprint(const HardwareFingerprint&) = delete;
    HardwareFingerprint& operator=(const HardwareFingerprint&) = delete;

      
    QString collectHardwareInfo() const;

      
    QString getCpuInfo() const;

      
    QString getSystemInfo() const;

      
    QString getMacAddress() const;

      
    QString getDiskSerial() const;

      
    QString getHostName() const;

      
    QString getUserName() const;

    bool m_initialized;
    QMutex m_initMutex;
    QString m_fingerprint;      
    QString m_fullFingerprint;  
};

#endif 

