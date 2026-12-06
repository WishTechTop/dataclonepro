#include "darkwindow.h"
#include <QWidget>
#include <QDebug>

#ifdef Q_OS_WIN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <winsock2.h>
#include <windows.h>

namespace {




HBRUSH sharedDarkBrush()
{
    static HBRUSH s_darkBrush = CreateSolidBrush(RGB(30, 30, 30));
    return s_darkBrush;
}
} 

void installDarkBackground(QWidget* widget)
{
    if (!widget) return;
    HWND hwnd = reinterpret_cast<HWND>(widget->winId());
    
    
    HBRUSH brush = sharedDarkBrush();
    HBRUSH oldBrush = reinterpret_cast<HBRUSH>(SetClassLongPtr(hwnd, GCLP_HBRBACKGROUND,
        reinterpret_cast<LONG_PTR>(brush)));
    if (oldBrush && oldBrush != brush) {
        DeleteObject(oldBrush);
    }
}

void setDarkWindowBackground(QWidget* widget)
{
    if (!widget) return;
    HWND hwnd = reinterpret_cast<HWND>(widget->winId());

    HBRUSH brush = sharedDarkBrush();
    HBRUSH oldBrush = reinterpret_cast<HBRUSH>(SetClassLongPtr(hwnd, GCLP_HBRBACKGROUND,
        reinterpret_cast<LONG_PTR>(brush)));
    if (oldBrush && oldBrush != brush) {
        DeleteObject(oldBrush);
    }

    
    LONG_PTR exStyle = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
    if (!SetWindowLongPtr(hwnd, GWL_EXSTYLE, exStyle | WS_EX_LAYERED)) {
        qWarning() << "setDarkWindowBackground: SetWindowLongPtr failed";
    }
    if (!SetLayeredWindowAttributes(hwnd, 0, 0, LWA_ALPHA)) {
        qWarning() << "setDarkWindowBackground: SetLayeredWindowAttributes failed";
    }
}

void showDarkWindow(QWidget* widget)
{
    if (!widget) return;
    HWND hwnd = reinterpret_cast<HWND>(widget->winId());

    
    if (!SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA)) {
        qWarning() << "showDarkWindow: SetLayeredWindowAttributes failed";
    }

    
    LONG_PTR exStyle = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
    SetWindowLongPtr(hwnd, GWL_EXSTYLE, exStyle & ~WS_EX_LAYERED);
}

#else

void installDarkBackground(QWidget*) {}
void setDarkWindowBackground(QWidget*) {}
void showDarkWindow(QWidget*) {}

#endif
