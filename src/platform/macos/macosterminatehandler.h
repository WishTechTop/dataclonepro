/*
 * DataClonePro - macOS Terminate Handler
 * Handles applicationWillTerminate to record usage end on macOS
 * Copyright (C) 2026
 */

#ifndef MACOSTERMINATEHANDLER_H
#define MACOSTERMINATEHANDLER_H

#ifdef Q_OS_MAC

#include <functional>

  
class MacOSTerminateHandler
{
public:
      
    static void registerTerminateCallback(std::function<void()> callback);

      
    static void removeTerminateCallback();
};

#endif 

#endif 
