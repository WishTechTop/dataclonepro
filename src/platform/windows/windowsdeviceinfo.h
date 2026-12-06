/*
 * DataClonePro - Windows Device Info
 * Copyright (C) 2026
 */

#ifndef WINDOWSDEVICEINFO_H
#define WINDOWSDEVICEINFO_H

#include <QString>
#include <QMap>

#ifdef Q_OS_WIN
#include <windows.h>
#include <winioctl.h>
#include <setupapi.h>
#include <cfgmgr32.h>

  
struct WindowsDeviceInfo
{
    QString driveLetter;       
    QString volumeName;        
    QString protocol;          
    QString deviceType;        
    QString busType;           
    bool isRemovable;          
    bool isHotplug;            
    QString vendorId;          
    QString productId;         
    QString serialNumber;      

    WindowsDeviceInfo()
        : isRemovable(false)
        , isHotplug(false)
    {}
};

  
class WindowsDeviceInfoUtil
{
public:
      
    static WindowsDeviceInfo getDeviceInfo(const QString& driveLetter);

      
    static QMap<QString, WindowsDeviceInfo> getAllDrives();

      
    static QString busTypeToString(STORAGE_BUS_TYPE busType);

      
    static bool isExternalDevice(const WindowsDeviceInfo& info);

      
    static bool getDeviceProperties(const QString& deviceInstanceId, WindowsDeviceInfo& info);

    static QString getDeviceInstanceId(const QString& driveLetter);

private:
    static bool isHotplugCapable(DEVINST devInst);
};

#endif 

#endif 
