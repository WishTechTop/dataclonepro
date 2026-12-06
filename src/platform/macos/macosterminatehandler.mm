/*
 * DataClonePro - macOS Terminate Handler Implementation
 * Copyright (C) 2026
 */

#include <QtGlobal>
#include "macosterminatehandler.h"

#import <Foundation/Foundation.h>
#import <AppKit/NSApplication.h>
#include <QDebug>

static std::function<void()> g_terminateCallback;
static id g_observer = nil;

void MacOSTerminateHandler::registerTerminateCallback(std::function<void()> callback)
{
    
    removeTerminateCallback();

    g_terminateCallback = std::move(callback);

    
    g_observer = [[NSNotificationCenter defaultCenter]
        addObserverForName:NSApplicationWillTerminateNotification
                    object:nil
                     queue:[NSOperationQueue mainQueue]
                usingBlock:^(NSNotification*  ) {
                    qDebug() << "[MacOSTerminateHandler] applicationWillTerminate received";
                    if (g_terminateCallback) {
                        g_terminateCallback();
                    }
                }];
}

void MacOSTerminateHandler::removeTerminateCallback()
{
    if (g_observer) {
        [[NSNotificationCenter defaultCenter] removeObserver:g_observer];
        g_observer = nil;
    }
    g_terminateCallback = nullptr;
}
