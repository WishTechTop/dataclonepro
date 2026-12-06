#ifndef ANIMATEDSEPARATOR_H
#define ANIMATEDSEPARATOR_H

#include <QWidget>
#include <QTimer>

class AnimatedSeparator : public QWidget
{
    Q_OBJECT
public:
    explicit AnimatedSeparator(QWidget* parent = nullptr);

public slots:
    void setAnimating(bool animating);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QTimer m_timer;
    qreal m_position = 0.0;
    bool m_animating = false;
};

#endif 
