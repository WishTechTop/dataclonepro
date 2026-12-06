#include "animatedseparator.h"
#include <QPainter>
#include <QLinearGradient>

AnimatedSeparator::AnimatedSeparator(QWidget* parent)
    : QWidget(parent)
{
    setFixedHeight(2);

    connect(&m_timer, &QTimer::timeout, this, [this]() {
        m_position += 0.004;
        if (m_position > 1.0) m_position = 0.0;
        update();
    });
}

void AnimatedSeparator::setAnimating(bool animating)
{
    if (m_animating == animating) return;
    m_animating = animating;
    if (animating) {
        m_position = 0.0;
        m_timer.start(30);
    } else {
        m_timer.stop();
        update();
    }
}

void AnimatedSeparator::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    int w = width();
    int h = height();

    if (m_animating) {
        
        painter.fillRect(0, 0, w, h, QColor("#3c3c3c"));

        
        qreal centerX = m_position * w;
        qreal glowWidth = w * 0.18;

        QLinearGradient gradient(centerX - glowWidth, 0, centerX + glowWidth, 0);
        gradient.setColorAt(0.0, QColor(124, 77, 255, 0));
        gradient.setColorAt(0.4, QColor(124, 77, 255, 70));
        gradient.setColorAt(0.5, QColor(158, 123, 255, 100));
        gradient.setColorAt(0.6, QColor(124, 77, 255, 70));
        gradient.setColorAt(1.0, QColor(124, 77, 255, 0));

        painter.fillRect(0, 0, w, h, gradient);
    } else {
        
        painter.fillRect(0, 0, w, h, QColor(38, 38, 42));

        
        struct GlowNode { qreal pos; int alpha; QColor color; qreal spread; };
        GlowNode nodes[] = {
            { 0.15, 30, QColor(80, 120, 255), 0.10 },   
            { 0.50, 40, QColor(124, 77, 255),  0.14 },   
            { 0.82, 25, QColor(0, 210, 200),   0.08 },   
        };

        for (const auto& n : nodes) {
            qreal cx = n.pos * w;
            qreal hw = n.spread * w;
            QLinearGradient g(cx - hw, 0, cx + hw, 0);
            QColor c = n.color;
            g.setColorAt(0.0, QColor(c.red(), c.green(), c.blue(), 0));
            g.setColorAt(0.5, QColor(c.red(), c.green(), c.blue(), n.alpha));
            g.setColorAt(1.0, QColor(c.red(), c.green(), c.blue(), 0));
            painter.fillRect(0, 0, w, h, g);
        }

        
        QLinearGradient edgeLine(0, 0, w, 0);
        edgeLine.setColorAt(0.0,  QColor(100, 100, 120, 0));
        edgeLine.setColorAt(0.2,  QColor(100, 100, 140, 40));
        edgeLine.setColorAt(0.5,  QColor(140, 120, 200, 55));
        edgeLine.setColorAt(0.8,  QColor(80, 180, 180, 35));
        edgeLine.setColorAt(1.0,  QColor(100, 100, 120, 0));
        painter.fillRect(0, 0, w, 1, edgeLine);
    }
}
