#include "visibletabwidget.h"

VisibleTabWidget::VisibleTabWidget(QWidget* parent)
    : QTabWidget(parent)
{
    
    VisibleTabBar* tabBar = new VisibleTabBar(this);
    setTabBar(tabBar);
}

VisibleTabBar* VisibleTabWidget::visibleTabBar() const
{
    return qobject_cast<VisibleTabBar*>(tabBar());
}

void VisibleTabWidget::setTabVisible(int index, bool visible)
{
    VisibleTabBar* vTabBar = visibleTabBar();
    if (vTabBar) {
        vTabBar->setTabVisible(index, visible);
    }
}

bool VisibleTabWidget::isTabVisible(int index) const
{
    VisibleTabBar* vTabBar = visibleTabBar();
    if (vTabBar) {
        return vTabBar->isTabVisible(index);
    }
    return false;
}
