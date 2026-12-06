#include "visibletabbar.h"
#include <QPainter>
#include <QMouseEvent>
#include <QStyleOptionTab>
#include <QStylePainter>

VisibleTabBar::VisibleTabBar(QWidget* parent)
    : QTabBar(parent)
{
}

void VisibleTabBar::setTabVisible(int index, bool visible)
{
    if (index < 0 || index >= count()) return;

    bool wasHidden = m_hiddenTabs.contains(index);
    if (visible && wasHidden) {
        m_hiddenTabs.remove(index);
        update();
    } else if (!visible && !wasHidden) {
        m_hiddenTabs.insert(index);
        update();
    }
}

bool VisibleTabBar::isTabVisible(int index) const
{
    if (index < 0 || index >= count()) return false;
    return !m_hiddenTabs.contains(index);
}

void VisibleTabBar::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event)

    QStylePainter painter(this);

    for (int i = 0; i < count(); ++i) {
        if (m_hiddenTabs.contains(i)) continue;

        QStyleOptionTab opt;
        initStyleOption(&opt, i);
        painter.drawControl(QStyle::CE_TabBarTab, opt);
    }
}

QSize VisibleTabBar::tabSizeHint(int index) const
{
    if (m_hiddenTabs.contains(index)) {
        return QSize(0, 0);
    }
    return QTabBar::tabSizeHint(index);
}

QSize VisibleTabBar::minimumTabSizeHint(int index) const
{
    if (m_hiddenTabs.contains(index)) {
        return QSize(0, 0);
    }
    return QTabBar::minimumTabSizeHint(index);
}

QRect VisibleTabBar::tabRect(int index) const
{
    if (m_hiddenTabs.contains(index)) {
        return QRect();
    }
    return QTabBar::tabRect(index);
}

void VisibleTabBar::mousePressEvent(QMouseEvent* event)
{
    
    int clickedIndex = -1;
    for (int i = 0; i < count(); ++i) {
        if (m_hiddenTabs.contains(i)) continue;
        QRect tabRect = this->tabRect(i);
        if (tabRect.contains(event->pos())) {
            clickedIndex = i;
            break;
        }
    }

    if (clickedIndex >= 0) {
        
        QTabBar::mousePressEvent(event);
    } else {
        event->ignore();
    }
}

void VisibleTabBar::mouseReleaseEvent(QMouseEvent* event)
{
    int clickedIndex = -1;
    for (int i = 0; i < count(); ++i) {
        if (m_hiddenTabs.contains(i)) continue;
        QRect tabRect = this->tabRect(i);
        if (tabRect.contains(event->pos())) {
            clickedIndex = i;
            break;
        }
    }

    if (clickedIndex >= 0) {
        QTabBar::mouseReleaseEvent(event);
    } else {
        event->ignore();
    }
}
