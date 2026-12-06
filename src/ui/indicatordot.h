#pragma once

#include <QWidget>
#include <QTimer>

class IndicatorDot : public QWidget
{
    Q_OBJECT

public:
    explicit IndicatorDot(QWidget* parent = nullptr);

    void setActive(bool active);
    bool isActive() const;

    void startBlinking(int intervalMs = 500);
    void stopBlinking();
    bool isBlinking() const;

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    bool m_active = false;
    bool m_blinking = false;
    bool m_blinkVisible = true;
    QTimer* m_blinkTimer = nullptr;
};
