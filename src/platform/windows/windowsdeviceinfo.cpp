/*
 * DataClonePro - Windows Device Info Implementation
 * Copyright (C) 2026
 */

#include "windowsdeviceinfo.h"

#ifdef Q_OS_WIN

#include <QDebug>
#include <QDir>
#include <vector>
#include <cstring>  
#include <initguid.h>
#include <devguid.h>


#ifndef GUID_DEVINTERFACE_DISK
DEFINE_GUID(GUID_DEVINTERFACE_DISK, 0x53f56307L, 0xb6bf, 0x11d0, 0x94, 0xf2, 0x00, 0xa0, 0xc9, 0x1e, 0xfb, 0x8b);
#endif

WindowsDeviceInfo WindowsDeviceInfoUtil::getDeviceInfo(const QString& driveLetter)
{
    WindowsDeviceInfo info;

    
    QString drive = driveLetter.trimmed().toUpper();
    
    if (drive.isEmpty()) {
        qWarning() << "WindowsDeviceInfo: Empty drive letter";
        return info;
    }
    if (drive.length() == 1) {
        drive += ":";
    } else if (drive.length() > 2 && drive[1] == ':') {
        drive = drive.left(2);
    }
    info.driveLetter = drive;
    if (drive.length() != 2 || !drive[0].isLetter() || drive[1] != ':') {
        qWarning() << "WindowsDeviceInfo: Invalid drive letter" << driveLetter;
        return info;
    }

    
    QString rootPath = drive + "\\";
    WCHAR volumeName[MAX_PATH + 1] = {0};
    if (GetVolumeInformationW(
        reinterpret_cast<LPCWSTR>(rootPath.utf16()),
        volumeName,
        MAX_PATH,
        NULL, NULL, NULL, NULL, 0))
    {
        info.volumeName = QString::fromWCharArray(volumeName);
    }

    
    QString volumePath = QString("\\\\.\\%1:").arg(drive[0]);
    HANDLE hVolume = CreateFileW(
        reinterpret_cast<LPCWSTR>(volumePath.utf16()),
        0,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        NULL,
        OPEN_EXISTING,
        0,
        NULL
    );

    if (hVolume == INVALID_HANDLE_VALUE) {
        qDebug() << "Failed to open volume" << drive;
        return info;
    }

    
    STORAGE_PROPERTY_QUERY query;
    memset(&query, 0, sizeof(query));
    query.PropertyId = StorageDeviceProperty;
    query.QueryType = PropertyStandardQuery;

    BYTE buffer[4096];
    DWORD bytesReturned = 0;

    if (DeviceIoControl(hVolume, IOCTL_STORAGE_QUERY_PROPERTY,
        &query, sizeof(query), buffer, sizeof(buffer),
        &bytesReturned, NULL))
    {
        STORAGE_DEVICE_DESCRIPTOR* desc = reinterpret_cast<STORAGE_DEVICE_DESCRIPTOR*>(buffer);

        
        info.busType = busTypeToString(desc->BusType);
        info.protocol = info.busType;

        
        info.isRemovable = desc->RemovableMedia;

        
        
        
        if (desc->VendorIdOffset != 0 && desc->VendorIdOffset < bytesReturned) {
            const char* vendorId = reinterpret_cast<const char*>(buffer + desc->VendorIdOffset);
            size_t maxLen = bytesReturned - desc->VendorIdOffset;
            info.vendorId = QString::fromLatin1(vendorId, static_cast<int>(strnlen(vendorId, maxLen))).trimmed();
        }

        
        if (desc->ProductIdOffset != 0 && desc->ProductIdOffset < bytesReturned) {
            const char* productId = reinterpret_cast<const char*>(buffer + desc->ProductIdOffset);
            size_t maxLen = bytesReturned - desc->ProductIdOffset;
            info.productId = QString::fromLatin1(productId, static_cast<int>(strnlen(productId, maxLen))).trimmed();
        }

        
        if (desc->SerialNumberOffset != 0 && desc->SerialNumberOffset < bytesReturned) {
            const char* serialNumber = reinterpret_cast<const char*>(buffer + desc->SerialNumberOffset);
            size_t maxLen = bytesReturned - desc->SerialNumberOffset;
            info.serialNumber = QString::fromLatin1(serialNumber, static_cast<int>(strnlen(serialNumber, maxLen))).trimmed();
        }

        
        switch (desc->BusType) {
            case BusTypeUsb:
            case BusType1394:  
                info.deviceType = "External";
                info.isHotplug = true;
                break;

            case BusTypeSata:
            case BusTypeSas:
            case BusTypeAta:
            case BusTypeAtapi:
                
                
                info.deviceType = "Internal";
                break;

            case BusTypeNvme:
            
            case static_cast<STORAGE_BUS_TYPE>(0x08):
                info.deviceType = "Internal";
                break;

            case BusTypeFileBackedVirtual:
            case BusTypeVirtual:
                info.deviceType = "Virtual";
                break;

            default:
                info.deviceType = "Unknown";
                break;
        }
    }

    CloseHandle(hVolume);

    
    QString deviceInstanceId = getDeviceInstanceId(drive);
    if (!deviceInstanceId.isEmpty()) {
        getDeviceProperties(deviceInstanceId, info);
    }

    qDebug() << "Device info for" << drive << ":"
             << "Name:" << info.volumeName
             << "Protocol:" << info.protocol
             << "Type:" << info.deviceType
             << "Removable:" << info.isRemovable
             << "Hotplug:" << info.isHotplug;

    return info;
}

QMap<QString, WindowsDeviceInfo> WindowsDeviceInfoUtil::getAllDrives()
{
    QMap<QString, WindowsDeviceInfo> drives;

    DWORD driveMask = GetLogicalDrives();
    for (int i = 0; i < 26; i++) {
        if (driveMask & (1 << i)) {
            QChar driveLetter = QChar('A' + i);
            QString drive = QString("%1:").arg(driveLetter);

            
            UINT driveType = GetDriveTypeW(reinterpret_cast<LPCWSTR>((drive + "\\").utf16()));
            if (driveType == DRIVE_FIXED || driveType == DRIVE_REMOVABLE) {
                drives[drive] = getDeviceInfo(drive);
            }
        }
    }

    return drives;
}

QString WindowsDeviceInfoUtil::busTypeToString(STORAGE_BUS_TYPE busType)
{
    switch (busType) {
        case BusTypeUnknown:        return "Unknown";
        case BusTypeScsi:           return "SCSI";
        case BusTypeAtapi:          return "ATAPI";
        case BusTypeAta:            return "ATA";
        case BusType1394:           return "FireWire";
        case BusTypeSsa:            return "SSA";
        case BusTypeFibre:          return "Fibre Channel";
        case BusTypeUsb:            return "USB";
        case BusTypeRAID:           return "RAID";
        case BusTypeiScsi:          return "iSCSI";
        case BusTypeSas:            return "SAS";
        case BusTypeSata:           return "SATA";
        case BusTypeSd:             return "SD";
        case BusTypeMmc:            return "MMC";
        case BusTypeVirtual:        return "Virtual";
        case BusTypeFileBackedVirtual: return "Virtual (File-backed)";
        case BusTypeSpaces:         return "Storage Spaces";
        case BusTypeNvme:           return "NVMe";
        case BusTypeSCM:            return "SCM";
        case BusTypeUfs:            return "UFS";
        default:                    return QString("Unknown (%1)").arg(busType);
    }
}

bool WindowsDeviceInfoUtil::isExternalDevice(const WindowsDeviceInfo& info)
{
    
    if (info.protocol.contains("USB", Qt::CaseInsensitive) ||
        info.protocol.contains("FireWire", Qt::CaseInsensitive) ||
        info.protocol.contains("1394", Qt::CaseInsensitive))
    {
        return true;
    }

    
    if (info.isRemovable) {
        return true;
    }

    
    if (info.isHotplug) {
        return true;
    }

    return false;
}

QString WindowsDeviceInfoUtil::getDeviceInstanceId(const QString& driveLetter)
{
    QString drive = driveLetter.trimmed().toUpper();
    
    if (drive.isEmpty()) {
        return QString();
    }
    if (drive.length() == 1 && drive[0].isLetter()) {
        drive += ":";
    } else if (drive.length() >= 2 && drive[0].isLetter() && drive[1] == ':') {
        drive = drive.left(2);
    } else {
        return QString();
    }

    QString volumePath = QString("\\\\.\\%1").arg(drive);
    HANDLE hVolume = CreateFileW(
        reinterpret_cast<LPCWSTR>(volumePath.utf16()),
        0,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        NULL,
        OPEN_EXISTING,
        0,
        NULL
    );

    if (hVolume == INVALID_HANDLE_VALUE) {
        return QString();
    }

    
    STORAGE_DEVICE_NUMBER sdn;
    DWORD bytesReturned = 0;
    if (!DeviceIoControl(hVolume, IOCTL_STORAGE_GET_DEVICE_NUMBER,
        NULL, 0, &sdn, sizeof(sdn), &bytesReturned, NULL))
    {
        CloseHandle(hVolume);
        return QString();
    }

    CloseHandle(hVolume);

    
    HDEVINFO hDevInfo = SetupDiGetClassDevsW(
        &GUID_DEVINTERFACE_DISK,
        NULL,
        NULL,
        DIGCF_PRESENT | DIGCF_DEVICEINTERFACE
    );

    if (hDevInfo == INVALID_HANDLE_VALUE) {
        return QString();
    }

    QString deviceInstanceId;
    SP_DEVINFO_DATA devInfoData;
    devInfoData.cbSize = sizeof(SP_DEVINFO_DATA);

    for (DWORD i = 0; SetupDiEnumDeviceInfo(hDevInfo, i, &devInfoData); i++) {
        SP_DEVICE_INTERFACE_DATA interfaceData;
        interfaceData.cbSize = sizeof(SP_DEVICE_INTERFACE_DATA);

        if (SetupDiEnumDeviceInterfaces(hDevInfo, &devInfoData,
            &GUID_DEVINTERFACE_DISK, 0, &interfaceData))
        {
            DWORD requiredSize = 0;
            SetupDiGetDeviceInterfaceDetailW(hDevInfo, &interfaceData, NULL, 0, &requiredSize, NULL);

            if (requiredSize > 0) {
                std::vector<BYTE> detailBuf(requiredSize);
                SP_DEVICE_INTERFACE_DETAIL_DATA_W* detailData =
                    reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(detailBuf.data());
                
                
#ifdef _WIN64
                detailData->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
#else
                detailData->cbSize = 8;  
#endif

                if (SetupDiGetDeviceInterfaceDetailW(hDevInfo, &interfaceData,
                    detailData, requiredSize, NULL, NULL))
                {
                    HANDLE hDisk = CreateFileW(detailData->DevicePath,
                        0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                        NULL, OPEN_EXISTING, 0, NULL);

                    if (hDisk != INVALID_HANDLE_VALUE) {
                        STORAGE_DEVICE_NUMBER diskSdn;
                        DWORD br = 0;
                        if (DeviceIoControl(hDisk, IOCTL_STORAGE_GET_DEVICE_NUMBER,
                            NULL, 0, &diskSdn, sizeof(diskSdn), &br, NULL))
                        {
                            if (diskSdn.DeviceNumber == sdn.DeviceNumber) {
                                
                                WCHAR instanceId[MAX_DEVICE_ID_LEN];
                                if (CM_Get_Device_IDW(devInfoData.DevInst, instanceId,
                                    MAX_DEVICE_ID_LEN, 0) == CR_SUCCESS)
                                {
                                    deviceInstanceId = QString::fromWCharArray(instanceId);
                                }
                            }
                        }
                        CloseHandle(hDisk);
                    }
                }
            }
        }

        if (!deviceInstanceId.isEmpty()) {
            break;
        }
    }

    SetupDiDestroyDeviceInfoList(hDevInfo);
    return deviceInstanceId;
}

bool WindowsDeviceInfoUtil::getDeviceProperties(const QString& deviceInstanceId, WindowsDeviceInfo& info)
{
    if (deviceInstanceId.isEmpty()) {
        return false;
    }

    DEVINST devInst = 0;
    
    WCHAR instanceIdBuf[MAX_DEVICE_ID_LEN];
    const WCHAR* srcPtr = reinterpret_cast<LPCWSTR>(deviceInstanceId.utf16());
    wcsncpy_s(instanceIdBuf, MAX_DEVICE_ID_LEN, srcPtr, _TRUNCATE);
    CONFIGRET cr = CM_Locate_DevNodeW(&devInst, instanceIdBuf, CM_LOCATE_DEVNODE_NORMAL);

    if (cr != CR_SUCCESS) {
        return false;
    }

    
    info.isHotplug = isHotplugCapable(devInst);

    
    
    DEVINST parentInst = devInst;
    const int MAX_TREE_DEPTH = 32;
    int treeDepth = 0;
    while (CM_Get_Parent(&parentInst, parentInst, 0) == CR_SUCCESS && treeDepth < MAX_TREE_DEPTH) {
        treeDepth++;
        WCHAR instanceId[MAX_DEVICE_ID_LEN];
        if (CM_Get_Device_IDW(parentInst, instanceId, MAX_DEVICE_ID_LEN, 0) == CR_SUCCESS) {
            QString parentId = QString::fromWCharArray(instanceId);

            
            
            if (parentId.startsWith("USB", Qt::CaseInsensitive)) {
                if (info.protocol != "USB") {
                    info.protocol = "USB";
                }
                info.deviceType = "External";
                info.isHotplug = true;
                break;
            }

            
            if (parentId.contains("Thunderbolt", Qt::CaseInsensitive) ||
                parentId.contains("TBT", Qt::CaseInsensitive))
            {
                info.protocol = "Thunderbolt";
                info.deviceType = "External";
                info.isHotplug = true;
                break;
            }
        }
    }

    return true;
}

bool WindowsDeviceInfoUtil::isHotplugCapable(DEVINST devInst)
{
    ULONG capabilities = 0;
    ULONG size = sizeof(capabilities);

    CONFIGRET cr = CM_Get_DevNode_Registry_PropertyW(
        devInst,
        CM_DRP_CAPABILITIES,
        NULL,
        &capabilities,
        &size,
        0
    );

    if (cr == CR_SUCCESS) {
        
        
        return (capabilities & CM_DEVCAP_REMOVABLE) ||
               (capabilities & CM_DEVCAP_SURPRISEREMOVALOK);
    }

    return false;
}

#endif 
