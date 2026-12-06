#ifndef VISIBLETABWIDGET_H
#define VISIBLETABWIDGET_H

#include <QTabWidget>
#include "visibletabbar.h"

  
class VisibleTabWidget : public QTabWidget
{
    Q_OBJECT

public:
    explicit VisibleTabWidget(QWidget* parent = nullptr);

      
    VisibleTabBar* visibleTabBar() const;

      
    void setTabVisible(int index, bool visible);

      
    bool isTabVisible(int index) const;
};

#endif 
