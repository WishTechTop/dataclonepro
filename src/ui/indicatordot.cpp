#include "indicatordot.h"

#include <QPainter>
#include <QPaintEvent>

IndicatorDot::IndicatorDot(QWidget* parent)
    : QWidget(parent)
{
    setFixedSize(10, 10);
    setVisible(false);
}

void IndicatorDot::setActive(bool active)
{
    if (m_active == active)
        return;
    m_active = active;
    if (!active) {
        stopBlinking();
    }
    setVisible(active);
    update();
}

bool IndicatorDot::isActive() const
{
    return m_active;
}

void IndicatorDot::startBlinking(int intervalMs)
{
    if (m_blinking)
        return;
    m_blinking = true;
    m_blinkVisible = true;
    m_active = true;
    setVisible(true);
    update();

    if (!m_blinkTimer) {
        m_blinkTimer = new QTimer(this);
        connect(m_blinkTimer, &QTimer::timeout, this, [this]() {
            m_blinkVisible = !m_blinkVisible;
            setVisible(m_blinkVisible);
        });
    }
    m_blinkTimer->start(intervalMs);
}

void IndicatorDot::stopBlinking()
{
    if (!m_blinking)
        return;
    m_blinking = false;
    if (m_blinkTimer) {
        m_blinkTimer->stop();
    }
    m_blinkVisible = true;
    setVisible(m_active);
    update();
}

bool IndicatorDot::isBlinking() const
{
    return m_blinking;
}

QSize IndicatorDot::sizeHint() const
{
    return m_active ? QSize(10, 10) : QSize(0, 0);
}

void IndicatorDot::paintEvent(QPaintEvent* event)
{
    if (!m_active)
        return;

    Q_UNUSED(event);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    painter.setBrush(QColor("#e8a855"));
    painter.setPen(Qt::NoPen);

    painter.drawEllipse(rect().adjusted(1, 1, -1, -1));
}
