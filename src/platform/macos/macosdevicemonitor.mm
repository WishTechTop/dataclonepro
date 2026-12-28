/*
 * DataClonePro - macOS Device Monitor Implementation
 * Copyright (C) 2026
 */

#include <QtGlobal>
#include "macosdevicemonitor.h"

#import <Foundation/Foundation.h>
#import <AppKit/NSWorkspace.h>
#import <DiskArbitration/DiskArbitration.h>
#import <IOKit/IOKitLib.h>
#import <IOKit/storage/IOStorageDeviceCharacteristics.h>
#import <IOKit/storage/IOMedia.h>
#import <IOKit/storage/IOBlockStorageDevice.h>
#include <QDebug>
#include <QThread>


@interface DeviceObserver : NSObject
{
    MacOSDeviceMonitor* monitor;
}
- (id)initWithMonitor:(MacOSDeviceMonitor*)m;
- (void)deviceMounted:(NSNotification*)notification;
- (void)deviceUnmounted:(NSNotification*)notification;
@end


static DeviceInfo extractDeviceInfo(const QString& mountPath)
{
    DeviceInfo info;
    info.path = mountPath;

    @autoreleasepool {
        NSString* nsPath = mountPath.toNSString();
        NSURL* volumeURL = [NSURL fileURLWithPath:nsPath];

        
        NSString* volumeName = nil;
        [volumeURL getResourceValue:&volumeName forKey:NSURLVolumeNameKey error:nil];
        if (volumeName) {
            info.name = QString::fromNSString(volumeName);
        }

        DASessionRef session = DASessionCreate(kCFAllocatorDefault);
        if (session) {
            DADiskRef disk = DADiskCreateFromVolumePath(kCFAllocatorDefault, session, (__bridge CFURLRef)volumeURL);
            if (disk) {
                const char* bsdNameCStr = DADiskGetBSDName(disk);
                if (bsdNameCStr) {
                    info.bsdName = QString::fromUtf8(bsdNameCStr);

                    
                    NSDictionary* diskDesc = (__bridge_transfer NSDictionary*)DADiskCopyDescription(disk);
                    if (diskDesc) {
                        
                        NSNumber* ejectable = [diskDesc objectForKey:(__bridge NSString*)kDADiskDescriptionMediaEjectableKey];
                        info.isEjectable = ejectable ? [ejectable boolValue] : false;

                        
                        NSNumber* removable = [diskDesc objectForKey:(__bridge NSString*)kDADiskDescriptionMediaRemovableKey];
                        info.isRemovable = removable ? [removable boolValue] : false;

                        
                        NSString* protocol = [diskDesc objectForKey:(__bridge NSString*)kDADiskDescriptionDeviceProtocolKey];
                        if (protocol) {
                            info.protocol = QString::fromNSString(protocol);
                        }

                        
                        if (info.protocol.isEmpty()) {
                            NSString* devicePath = [diskDesc objectForKey:(__bridge NSString*)kDADiskDescriptionDevicePathKey];
                            if (devicePath) {
                                
                                
                                
                                
                                mach_port_t mainPort;
#ifdef kIOMainPortDefault
                                
                                if (@available(macOS 12.0, *)) {
                                    mainPort = kIOMainPortDefault;
                                } else {
                                    mainPort = kIOMasterPortDefault;
                                }
#else
                                
                                mainPort = kIOMasterPortDefault;
#endif
                                io_service_t service = IOServiceGetMatchingService(mainPort,
                                    IOBSDNameMatching(mainPort, 0, bsdNameCStr));

                                
                                
                                if (service != MACH_PORT_NULL && service != 0) {
                                    io_object_t currentEntry = service;
                                    io_object_t parentEntry = 0;
                                    kern_return_t kr;

                                    
                                    
                                    int treeDepth = 0;
                                    const int MAX_TREE_DEPTH = 32;
                                    while (treeDepth < MAX_TREE_DEPTH && (kr = IORegistryEntryGetParentEntry(currentEntry, kIOServicePlane, &parentEntry)) == KERN_SUCCESS) {
                                        ++treeDepth;
                                        if (currentEntry != service) {
                                            IOObjectRelease(currentEntry);
                                        }
                                        currentEntry = parentEntry;

                                        CFTypeRef protocolRef = IORegistryEntryCreateCFProperty(currentEntry,
                                            CFSTR(kIOPropertyPhysicalInterconnectTypeKey),
                                            kCFAllocatorDefault, 0);

                                        if (protocolRef) {
                                            NSString* interconnect = (__bridge NSString*)protocolRef;
                                            info.protocol = QString::fromNSString(interconnect);
                                            CFRelease(protocolRef);
                                            IOObjectRelease(currentEntry);
                                            currentEntry = 0;
                                            break;
                                        }

                                        CFTypeRef usbRef = IORegistryEntryCreateCFProperty(currentEntry,
                                            CFSTR("USB Product Name"), kCFAllocatorDefault, 0);
                                        if (usbRef) {
                                            info.protocol = "USB";
                                            CFRelease(usbRef);
                                            IOObjectRelease(currentEntry);
                                            currentEntry = 0;
                                            break;
                                        }

                                        CFTypeRef tbRef = IORegistryEntryCreateCFProperty(currentEntry,
                                            CFSTR("Thunderbolt"), kCFAllocatorDefault, 0);
                                        if (tbRef) {
                                            info.protocol = "Thunderbolt";
                                            CFRelease(tbRef);
                                            IOObjectRelease(currentEntry);
                                            currentEntry = 0;
                                            break;
                                        }
                                    }

                                    if (currentEntry && currentEntry != service) {
                                        IOObjectRelease(currentEntry);
                                    }
                                    IOObjectRelease(service);
                                }
                            }
                        }

                        
                        if (info.protocol.contains("USB", Qt::CaseInsensitive) ||
                            info.protocol.contains("Thunderbolt", Qt::CaseInsensitive) ||
                            info.protocol.contains("FireWire", Qt::CaseInsensitive) ||
                            info.protocol.contains("eSATA", Qt::CaseInsensitive)) {
                            info.deviceType = "External";
                        } else if (info.protocol.contains("SATA", Qt::CaseInsensitive) ||
                                   info.protocol.contains("SAS", Qt::CaseInsensitive) ||
                                   info.protocol.contains("NVMe", Qt::CaseInsensitive) ||
                                   info.protocol.contains("PCI", Qt::CaseInsensitive)) {
                            info.deviceType = "Internal";
                        } else if (info.protocol.contains("SMB", Qt::CaseInsensitive) ||
                                   info.protocol.contains("AFP", Qt::CaseInsensitive) ||
                                   info.protocol.contains("NFS", Qt::CaseInsensitive)) {
                            info.deviceType = "Network";
                        } else if (info.isRemovable || info.isEjectable) {
                            info.deviceType = "External";
                        } else {
                            info.deviceType = "Unknown";
                        }
                    }
                }
                CFRelease(disk);
            }
            CFRelease(session);
        }
    }

    qDebug() << "Device info extracted:" << info.path
             << "Name:" << info.name
             << "Protocol:" << info.protocol
             << "Type:" << info.deviceType
             << "Removable:" << info.isRemovable
             << "Ejectable:" << info.isEjectable;

    return info;
}

@implementation DeviceObserver

- (id)initWithMonitor:(MacOSDeviceMonitor*)m
{
    self = [super init];
    if (self) {
        monitor = m;
    }
    return self;
}

- (void)deviceMounted:(NSNotification*)notification
{
    MacOSDeviceMonitor* m = monitor;
    if (!m) return;

    NSDictionary* userInfo = [notification userInfo];

    NSString* devicePath = nil;
    NSURL* volumeURL = [userInfo objectForKey:NSWorkspaceVolumeURLKey];
    if (volumeURL) {
        devicePath = [volumeURL path];
    }
    if (!devicePath) {
        devicePath = [userInfo objectForKey:@"NSDevicePath"];
    }

    if (devicePath) {
        QString path = QString::fromNSString(devicePath);
        DeviceInfo info = extractDeviceInfo(path);
        QMetaObject::invokeMethod(m, [m, path, info]() {
            emit m->deviceMounted(path, info);
        }, Qt::QueuedConnection);
    }
}

- (void)deviceUnmounted:(NSNotification*)notification
{
    MacOSDeviceMonitor* m = monitor;
    if (!m) return;

    NSDictionary* userInfo = [notification userInfo];

    NSString* devicePath = nil;
    NSURL* volumeURL = [userInfo objectForKey:NSWorkspaceVolumeURLKey];
    if (volumeURL) {
        devicePath = [volumeURL path];
    }
    if (!devicePath) {
        devicePath = [userInfo objectForKey:@"NSDevicePath"];
    }

    if (devicePath) {
        QString path = QString::fromNSString(devicePath);
        QMetaObject::invokeMethod(m, [m, path]() {
            emit m->deviceUnmounted(path);
        }, Qt::QueuedConnection);
    }
}

@end


class MacOSDeviceMonitorPrivate
{
public:
    DeviceObserver* observer;
    bool isMonitoring;
    QMap<QString, DeviceInfo> devices;  

    MacOSDeviceMonitorPrivate()
        : observer(nil)
        , isMonitoring(false)
    {
    }

    ~MacOSDeviceMonitorPrivate()
    {
        
        
        if (observer) {
            NSNotificationCenter* center = [[NSWorkspace sharedWorkspace] notificationCenter];
            [center removeObserver:observer];
            [observer release];
            observer = nil;
        }
    }
};


MacOSDeviceMonitor::MacOSDeviceMonitor(QObject* parent)
    : QObject(parent)
    , d(new MacOSDeviceMonitorPrivate())
{
    
    connect(this, &MacOSDeviceMonitor::deviceMounted, this, [this](const QString& path, const DeviceInfo& info) {
        d->devices[path] = info;
    });

    connect(this, &MacOSDeviceMonitor::deviceUnmounted, this, [this](const QString& path) {
        d->devices.remove(path);
    });
}

MacOSDeviceMonitor::~MacOSDeviceMonitor()
{
    stopMonitoring();
    delete d;
}

void MacOSDeviceMonitor::startMonitoring()
{
    if (d->isMonitoring) {
        return;  
    }
    
    
    if (d->observer) {
        NSNotificationCenter* oldCenter = [[NSWorkspace sharedWorkspace] notificationCenter];
        [oldCenter removeObserver:d->observer];
        [d->observer release];
        d->observer = nil;
    }
    
    
    d->observer = [[DeviceObserver alloc] initWithMonitor:this];
    
    
    NSNotificationCenter* center = [[NSWorkspace sharedWorkspace] notificationCenter];
    
    
    [center addObserver:d->observer
               selector:@selector(deviceMounted:)
                   name:NSWorkspaceDidMountNotification
                 object:nil];
    
    
    [center addObserver:d->observer
               selector:@selector(deviceUnmounted:)
                   name:NSWorkspaceDidUnmountNotification
                 object:nil];
    
    d->isMonitoring = true;
}

void MacOSDeviceMonitor::stopMonitoring()
{
    if (!d->isMonitoring) {
        return;
    }

    
    NSNotificationCenter* center = [[NSWorkspace sharedWorkspace] notificationCenter];

    
    if (d->observer) {
        [center removeObserver:d->observer];
        [d->observer release];
        d->observer = nil;
    }

    d->isMonitoring = false;
}

bool MacOSDeviceMonitor::isMonitoring() const
{
    return d->isMonitoring;
}

DeviceInfo MacOSDeviceMonitor::getDeviceInfo(const QString& devicePath) const
{
    if (d->devices.contains(devicePath)) {
        return d->devices[devicePath];
    }

    
    
    DeviceInfo info = extractDeviceInfo(devicePath);
    d->devices.insert(devicePath, info);
    return info;
}

QMap<QString, DeviceInfo> MacOSDeviceMonitor::getAllDevices() const
{
    return d->devices;
}
