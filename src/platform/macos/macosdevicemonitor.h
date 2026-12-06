/*
 * DataClonePro - macOS Device Monitor
 * Copyright (C) 2026
 */

#ifndef MACOSDEVICEMONITOR_H
#define MACOSDEVICEMONITOR_H

#include <QObject>
#include <QString>
#include <QMap>

#ifdef Q_OS_MAC

class MacOSDeviceMonitorPrivate;

  
struct DeviceInfo
{
    QString path;              
    QString name;              
    QString protocol;          
    QString deviceType;        
    bool isRemovable;          
    bool isEjectable;          
    QString bsdName;           

    DeviceInfo()
        : isRemovable(false)
        , isEjectable(false)
    {}
};

  
class MacOSDeviceMonitor : public QObject
{
    Q_OBJECT

public:
    explicit MacOSDeviceMonitor(QObject* parent = nullptr);
    ~MacOSDeviceMonitor();

      
    void startMonitoring();

      
    void stopMonitoring();

      
    bool isMonitoring() const;

      
    DeviceInfo getDeviceInfo(const QString& devicePath) const;

      
    QMap<QString, DeviceInfo> getAllDevices() const;

signals:
      
    void deviceMounted(const QString& devicePath, const DeviceInfo& deviceInfo);

      
    void deviceUnmounted(const QString& devicePath);

private:
    MacOSDeviceMonitorPrivate* d;
};

#endif 

#endif 
