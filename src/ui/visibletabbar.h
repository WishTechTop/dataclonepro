#ifndef VISIBLETABBAR_H
#define VISIBLETABBAR_H

#include <QTabBar>
#include <QSet>

  
class VisibleTabBar : public QTabBar
{
    Q_OBJECT

public:
    explicit VisibleTabBar(QWidget* parent = nullptr);

      
    void setTabVisible(int index, bool visible);

      
    bool isTabVisible(int index) const;

protected:
    void paintEvent(QPaintEvent* event) override;
    QSize tabSizeHint(int index) const override;
    QSize minimumTabSizeHint(int index) const override;
    QRect tabRect(int index) const;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    QSet<int> m_hiddenTabs;  
};

#endif 
