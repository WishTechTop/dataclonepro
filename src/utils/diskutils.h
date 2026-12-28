/*
 * DataClonePro - Disk Utilities
 * Cross-platform disk detection utilities
 * Copyright (C) 2026
 */

#ifndef DISKUTILS_H
#define DISKUTILS_H

#include <QString>

namespace DiskUtils {

  
struct SymlinkDepthGuard {
    static int& depth() { static thread_local int d = 0; return d; }
    SymlinkDepthGuard() { ++depth(); }
    ~SymlinkDepthGuard() { --depth(); }
    bool exceeded(int maxDepth) const { return depth() > maxDepth; }
};

  
QString getDiskIdentifier(const QString& path);

  
bool areSameDisk(const QString& path1, const QString& path2);

  
qint64 getAvailableSpace(const QString& path);

  
qint64 getTotalSpace(const QString& path);

  
bool isWritable(const QString& path);

  
qint64 calculateDirectorySize(const QString& path);

  
QString getDiskName(const QString& path);

  
QString getDiskDisplayName(const QString& path);

  
bool isPathSafe(const QString& path, const QString& basePath = QString());

  
bool isDirectoryTreeReadable(const QString& path, QString* unreadableDir = nullptr);

  
QString toWin32ExtendedPath(const QString& path);

} 

#endif 

