/*
 * DataClonePro - Buffer Utilities
 * Shared buffer size optimization functions
 * Copyright (C) 2026
 *
 * P-6 修复: 将 getOptimalBufferSize 提取到公共工具模块，
 * 消除 filecopier.cpp 和 checksumvalidator.cpp 中的重复定义。
 */

#ifndef BUFFERUTILS_H
#define BUFFERUTILS_H

#include <QtGlobal>

namespace BufferUtils {

  
inline qint64 getOptimalBufferSize(qint64 fileSize)
{
    
    constexpr qint64 MAX_BUFFER_SIZE = 16 * 1024 * 1024;  

    qint64 bufferSize;
    if (fileSize <= 64 * 1024) {              
        bufferSize = 16 * 1024;                
    }
    else if (fileSize <= 1 * 1024 * 1024) {   
        bufferSize = 64 * 1024;                
    }
    else if (fileSize <= 100 * 1024 * 1024) { 
        bufferSize = 1 * 1024 * 1024;          
    }
    else if (fileSize <= 1024LL * 1024 * 1024) { 
        bufferSize = 4 * 1024 * 1024;          
    }
    else {
        bufferSize = 8 * 1024 * 1024;          
    }

    return qMin(bufferSize, MAX_BUFFER_SIZE);
}

} 

#endif 
