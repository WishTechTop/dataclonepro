/*
 * DataClonePro - Disk Speed Test Dialog Implementation
 * Inspired by Blackmagic Disk Speed Test
 * Copyright (C) 2026
 */

#include "diskspeedtestdialog.h"
#include "darkwindow.h"
#include "iconbutton.h"
#include "core/diskspeedtester.h"

#include <QVBoxLayout>
#include <QTimer>
#include <QHBoxLayout>
#include <QPushButton>
#include <QLabel>
#include <QMenu>
#include <QAction>
#include <QActionGroup>
#include <QFileDialog>
#include <QPainter>
#include <QPainterPath>
#include <QLinearGradient>
#include <QRadialGradient>
#include <QConicalGradient>
#include <cmath>
#include <QMouseEvent>
#include <QCloseEvent>
#include <QElapsedTimer>
#include <QShowEvent>
#include <QResizeEvent>
#include <QApplication>


#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif



SpeedGauge::SpeedGauge(const QString& title, QWidget* parent)
    : QWidget(parent)
    , m_title(title)
    , m_speed(0.0)
    , m_avgSpeed(0.0)
    , m_maxSpeed(5000.0)
    , m_displaySpeed(0.0)
    , m_progress(0.0)
    , m_displayProgress(0.0)
{
    setMinimumSize(250, 250);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    
    connect(&m_animTimer, &QTimer::timeout, this, [this]() {
        bool needUpdate = false;
        
        
        double speedDiff = m_speed - m_displaySpeed;
        if (qAbs(speedDiff) < 0.3) {
            m_displaySpeed = m_speed;
        } else {
            m_displaySpeed += speedDiff * 0.15;
            needUpdate = true;
        }

        
        double progressDiff = m_progress - m_displayProgress;
        if (qAbs(progressDiff) < 0.3) {
            m_displayProgress = m_progress;
        } else {
            m_displayProgress += progressDiff * 0.08;
            needUpdate = true;
        }
        
        if (!needUpdate) {
            m_animTimer.stop();
        }
        update();
    });
}

void SpeedGauge::setSpeed(double speedMBps)
{
    m_speed = speedMBps;
    if (!m_animTimer.isActive()) {
        m_animTimer.start(16);
    }
}

void SpeedGauge::setAverageSpeed(double avgSpeedMBps)
{
    m_avgSpeed = avgSpeedMBps;
    update();
}

void SpeedGauge::setMaxSpeed(double maxMBps)
{
    m_maxSpeed = maxMBps;
    update();
}

void SpeedGauge::setProgress(double percent)
{
    m_progress = percent;
    if (!m_animTimer.isActive()) {
        m_animTimer.start(16);
    }
}

void SpeedGauge::resetProgress()
{
    m_progress = 0.0;
    m_displayProgress = 0.0;
    m_avgSpeed = 0.0;
    if (!m_animTimer.isActive()) {
        m_animTimer.start(16);
    }
    update();
}

void SpeedGauge::resetAll()
{
    m_speed = 0.0;
    m_avgSpeed = 0.0;
    m_maxSpeed = 5000.0;
    m_displaySpeed = 0.0;
    m_progress = 0.0;
    m_displayProgress = 0.0;
    m_animTimer.stop();
    update();
}

bool SpeedGauge::autoAdjustRange(double speedMBps)
{
    
    static const double kRangeTiers[] = { 500, 1000, 2000, 5000, 10000, 20000 };
    static const int kTierCount = sizeof(kRangeTiers) / sizeof(kRangeTiers[0]);

    
    if (speedMBps <= m_maxSpeed * 0.75) {
        return false;  
    }

    for (int i = 0; i < kTierCount; ++i) {
        if (kRangeTiers[i] >= speedMBps * 1.35) {
            
            if (kRangeTiers[i] > m_maxSpeed) {
                m_maxSpeed = kRangeTiers[i];
                update();
                return true;
            }
            return false;
        }
    }

    
    if (kRangeTiers[kTierCount - 1] > m_maxSpeed) {
        m_maxSpeed = kRangeTiers[kTierCount - 1];
        update();
        return true;
    }
    return false;
}

void SpeedGauge::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    
    int side = qMin(width(), height());
    painter.translate(width() / 2, height() / 2);
    painter.scale(side / 280.0, side / 280.0);
    
    
    
    painter.setPen(Qt::NoPen);
    QRadialGradient outerShadow(0, 2, 142);
    outerShadow.setColorAt(0.0, QColor(25, 25, 28));
    outerShadow.setColorAt(0.92, QColor(20, 20, 22));
    outerShadow.setColorAt(1.0, QColor(15, 15, 18, 80));
    painter.setBrush(outerShadow);
    painter.drawEllipse(QPointF(0, 0), 140, 140);
    
    
    QConicalGradient chromeGrad(0, 0, 135);
    chromeGrad.setColorAt(0.0,  QColor(185, 190, 198));
    chromeGrad.setColorAt(0.08, QColor(105, 110, 118));
    chromeGrad.setColorAt(0.15, QColor(215, 220, 228));
    chromeGrad.setColorAt(0.25, QColor(135, 140, 148));
    chromeGrad.setColorAt(0.35, QColor(205, 210, 218));
    chromeGrad.setColorAt(0.45, QColor(115, 120, 128));
    chromeGrad.setColorAt(0.55, QColor(195, 200, 208));
    chromeGrad.setColorAt(0.65, QColor(125, 130, 138));
    chromeGrad.setColorAt(0.75, QColor(210, 215, 222));
    chromeGrad.setColorAt(0.85, QColor(110, 115, 122));
    chromeGrad.setColorAt(0.95, QColor(195, 200, 208));
    chromeGrad.setColorAt(1.0,  QColor(185, 190, 198));
    painter.setBrush(chromeGrad);
    painter.drawEllipse(QPointF(0, 0), 136, 136);
    
    
    QRadialGradient innerEdge(0, -5, 128);
    innerEdge.setColorAt(0.0, QColor(52, 52, 58));
    innerEdge.setColorAt(0.95, QColor(38, 38, 42));
    innerEdge.setColorAt(1.0, QColor(30, 30, 34));
    painter.setBrush(innerEdge);
    painter.drawEllipse(QPointF(0, 0), 126, 126);
    
    
    if (m_displayProgress > 0) {
        double progressAngle = m_displayProgress * 3.6;
        
        QPen outerGlow(QColor(220, 60, 50, 25), 3.0, Qt::SolidLine, Qt::RoundCap);
        painter.setPen(outerGlow);
        painter.setBrush(Qt::NoBrush);
        painter.drawArc(QRectF(-130, -130, 260, 260), 90 * 16, -progressAngle * 16);
        
        QPen innerGlow(QColor(240, 70, 55, 55), 1.2, Qt::SolidLine, Qt::RoundCap);
        painter.setPen(innerGlow);
        painter.drawArc(QRectF(-128, -128, 256, 256), 90 * 16, -progressAngle * 16);
    }
    
    
    QRadialGradient innerGrad(0, -25, 124);
    innerGrad.setColorAt(0.0, QColor(58, 58, 62));
    innerGrad.setColorAt(0.3, QColor(42, 42, 46));
    innerGrad.setColorAt(0.7, QColor(30, 30, 34));
    innerGrad.setColorAt(1.0, QColor(20, 20, 24));
    painter.setPen(Qt::NoPen);
    painter.setBrush(innerGrad);
    painter.drawEllipse(QPointF(0, 0), 124, 124);
    
    
    for (int r = 40; r <= 110; r += 14) {
        painter.setPen(QPen(QColor(255, 255, 255, 6), 0.3));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(QPointF(0, 0), r, r);
    }
    
    
    if (m_displayProgress > 0) {
        double progressAngle = m_displayProgress * 3.6;
        
        QPen glowPen(QColor(255, 80, 60, 30), 7, Qt::SolidLine, Qt::RoundCap);
        painter.setPen(glowPen);
        painter.setBrush(Qt::NoBrush);
        painter.drawArc(QRectF(-116, -116, 232, 232), 90 * 16, -progressAngle * 16);
        
        QPen progressPen(QColor(210, 55, 45, 180), 2.8, Qt::SolidLine, Qt::RoundCap);
        painter.setPen(progressPen);
        painter.drawArc(QRectF(-116, -116, 232, 232), 90 * 16, -progressAngle * 16);
        
        QPen highlightPen(QColor(255, 130, 110, 60), 1.2, Qt::SolidLine, Qt::RoundCap);
        painter.setPen(highlightPen);
        painter.drawArc(QRectF(-115, -115, 230, 230), 90 * 16, -progressAngle * 16);
    }
    
    
    
    painter.setPen(QColor(0, 0, 0, 80));
#ifdef Q_OS_MAC
    QFont titleFont("Helvetica Neue", 10, QFont::DemiBold);
#else
    QFont titleFont("Segoe UI", 10, QFont::DemiBold);
#endif
    titleFont.setLetterSpacing(QFont::AbsoluteSpacing, 3.0);
    painter.setFont(titleFont);
    painter.drawText(QRectF(-50, -58.5, 100, 18), Qt::AlignCenter, m_title);
    
    painter.setPen(QColor(220, 222, 228));
    painter.drawText(QRectF(-50, -60, 100, 18), Qt::AlignCenter, m_title);
    
    
    
    double startAngle = 225.0;   
    double endAngle = -45.0;     
    double angleRange = startAngle - endAngle;  
    
    for (int i = 0; i <= 50; ++i) {
        double angle = startAngle - (i * angleRange / 50.0);
        painter.save();
        painter.rotate(-angle + 90);
        
        if (i % 5 == 0) {
            int majorIdx = i / 5;
            if (majorIdx >= 7) {
                painter.setPen(QPen(QColor(225, 65, 50), 1.6));
            } else {
                painter.setPen(QPen(QColor(195, 198, 205), 1.6));
            }
            painter.drawLine(QPointF(0, -110), QPointF(0, -100));
            
            
            double labelAngle = angle * M_PI / 180.0;
            double labelR = 82;
            double lx = labelR * cos(labelAngle);
            double ly = -labelR * sin(labelAngle);
            painter.restore();
            
            painter.save();
            if (majorIdx >= 7) {
                painter.setPen(QColor(200, 70, 55, 200));
            } else {
                painter.setPen(QColor(130, 133, 140));
            }
#ifdef Q_OS_MAC
            QFont scaleFont("Helvetica Neue", 6);
#else
            QFont scaleFont("Segoe UI", 6);
#endif
            painter.setFont(scaleFont);
            
            int scaleValue = static_cast<int>(majorIdx * (m_maxSpeed / 10.0));
            painter.drawText(QRectF(lx - 16, ly - 7, 32, 14), Qt::AlignCenter, 
                           QString::number(scaleValue));
            painter.restore();
            continue;
        } else {
            int majorIdx = i / 5;
            if (majorIdx >= 7) {
                painter.setPen(QPen(QColor(180, 60, 50, 140), 0.7));
            } else {
                painter.setPen(QPen(QColor(120, 123, 130, 140), 0.7));
            }
            painter.drawLine(QPointF(0, -110), QPointF(0, -104));
        }
        painter.restore();
    }
    
    
    double redStartAng = startAngle - (0.7 * angleRange);
    double redSweep = -(0.3 * angleRange);
    painter.setPen(QPen(QColor(220, 65, 50, 40), 4.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawArc(QRectF(-98, -98, 196, 196), redStartAng * 16, redSweep * 16);
    painter.setPen(QPen(QColor(225, 65, 50), 1.8));
    painter.drawArc(QRectF(-98, -98, 196, 196), redStartAng * 16, redSweep * 16);
    
    
    double speedRatio = qBound(0.0, m_displaySpeed / m_maxSpeed, 1.0);
    double needleAngle = startAngle - (speedRatio * angleRange);
    
    painter.save();
    painter.rotate(-needleAngle + 90);
    
    
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0, 0, 0, 70));
    QPolygonF shadowNeedle;
    shadowNeedle << QPointF(-4.0, 14) << QPointF(0, -72) << QPointF(4.0, 14);
    painter.translate(2, 2);
    painter.drawPolygon(shadowNeedle);
    painter.translate(-2, -2);
    
    
    QLinearGradient needleGrad(0, -74, 0, 15);
    needleGrad.setColorAt(0.0, QColor(140, 220, 255));
    needleGrad.setColorAt(0.15, QColor(100, 200, 250));
    needleGrad.setColorAt(0.5, QColor(60, 175, 240));
    needleGrad.setColorAt(0.85, QColor(35, 120, 200));
    needleGrad.setColorAt(1.0, QColor(25, 90, 170));
    painter.setBrush(needleGrad);
    QPolygonF needle;
    needle << QPointF(-2.5, 12) << QPointF(-0.8, -72) << QPointF(0.8, -72) << QPointF(2.5, 12);
    painter.drawPolygon(needle);
    
    
    painter.setPen(QPen(QColor(180, 230, 255, 100), 0.5));
    painter.drawLine(QPointF(0, 10), QPointF(0, -70));
    
    painter.restore();
    
    
    
    QConicalGradient centerChrome(0, 0, 90);
    centerChrome.setColorAt(0.0, QColor(160, 162, 168));
    centerChrome.setColorAt(0.25, QColor(90, 92, 98));
    centerChrome.setColorAt(0.5, QColor(150, 152, 158));
    centerChrome.setColorAt(0.75, QColor(100, 102, 108));
    centerChrome.setColorAt(1.0, QColor(160, 162, 168));
    painter.setBrush(centerChrome);
    painter.setPen(Qt::NoPen);
    painter.drawEllipse(QPointF(0, 0), 14, 14);
    
    
    QRadialGradient centerGrad(0, -3, 12);
    centerGrad.setColorAt(0.0, QColor(120, 122, 128));
    centerGrad.setColorAt(0.3, QColor(75, 77, 82));
    centerGrad.setColorAt(0.7, QColor(50, 52, 56));
    centerGrad.setColorAt(1.0, QColor(38, 40, 44));
    painter.setBrush(centerGrad);
    painter.drawEllipse(QPointF(0, 0), 11, 11);
    
    
    painter.setBrush(QColor(200, 205, 215, 60));
    painter.drawEllipse(QPointF(0, 0), 3, 3);
    
    
    QRectF speedBox(-34, 38, 68, 36);
    
    painter.setBrush(QColor(0, 0, 0, 40));
    painter.drawRoundedRect(speedBox.translated(1, 1), 5, 5);
    
    QLinearGradient boxGrad(0, 38, 0, 74);
    boxGrad.setColorAt(0.0, QColor(22, 22, 28));
    boxGrad.setColorAt(1.0, QColor(14, 14, 18));
    painter.setBrush(boxGrad);
    painter.setPen(QPen(QColor(65, 68, 75), 0.8));
    painter.drawRoundedRect(speedBox, 5, 5);
    
    painter.setPen(QPen(QColor(80, 83, 90, 120), 0.5));
    painter.drawLine(QPointF(-28, 39), QPointF(28, 39));
    
    double displayValue = m_avgSpeed > 0 ? m_avgSpeed : m_displaySpeed;
    
    
    QString speedText = QString::number(displayValue, 'f', 1);
    int speedFontSize = 14;
    if (speedText.length() > 6) {
        speedFontSize = 10;
    } else if (speedText.length() > 5) {
        speedFontSize = 12;
    }
    
    painter.setPen(QColor(255, 255, 255, 30));
#ifdef Q_OS_MAC
    QFont speedFont("Helvetica Neue", speedFontSize, QFont::Bold);
#else
    QFont speedFont("Segoe UI", speedFontSize, QFont::Bold);
#endif
    painter.setFont(speedFont);
    painter.drawText(QRectF(-34, 37.5, 68, 22), Qt::AlignCenter, speedText);
    
    painter.setPen(QColor(245, 248, 255));
    painter.drawText(QRectF(-34, 38, 68, 22), Qt::AlignCenter, speedText);
    
    
    painter.setPen(QColor(120, 125, 135));
#ifdef Q_OS_MAC
    QFont unitFont("Helvetica Neue", 6, QFont::Normal);
#else
    QFont unitFont("Segoe UI", 6, QFont::Normal);
#endif
    unitFont.setLetterSpacing(QFont::AbsoluteSpacing, 1.5);
    painter.setFont(unitFont);
    painter.drawText(QRectF(-32, 56, 64, 14), Qt::AlignCenter, "MB/s");
}




RoundButton::RoundButton(QWidget* parent)
    : QWidget(parent), m_hovered(false), m_pressed(false)
{
    setFixedSize(100, 100);
    setCursor(Qt::PointingHandCursor);
}

void RoundButton::setText(const QString& text)
{
    m_text = text;
    update();
}

void RoundButton::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    
    int d = qMin(width(), height()) - 4;
    QRectF r((width() - d) / 2.0, (height() - d) / 2.0, d, d);
    
    
    painter.setPen(Qt::NoPen);
    QRadialGradient shadowGrad(r.center().x(), r.center().y() + 2, d / 2.0 + 4);
    shadowGrad.setColorAt(0.85, QColor(0, 0, 0, 30));
    shadowGrad.setColorAt(1.0, QColor(0, 0, 0, 0));
    painter.setBrush(shadowGrad);
    painter.drawEllipse(r.adjusted(-3, -1, 3, 5));
    
    
    QConicalGradient chromeRing(r.center(), 120);
    chromeRing.setColorAt(0.0,  QColor(168, 172, 180));
    chromeRing.setColorAt(0.1,  QColor(95, 98, 105));
    chromeRing.setColorAt(0.2,  QColor(178, 182, 190));
    chromeRing.setColorAt(0.35, QColor(105, 108, 115));
    chromeRing.setColorAt(0.5,  QColor(172, 176, 184));
    chromeRing.setColorAt(0.65, QColor(98, 102, 108));
    chromeRing.setColorAt(0.8,  QColor(168, 172, 180));
    chromeRing.setColorAt(0.9,  QColor(108, 112, 118));
    chromeRing.setColorAt(1.0,  QColor(168, 172, 180));
    painter.setBrush(chromeRing);
    painter.drawEllipse(r);
    
    
    QRectF inner = r.adjusted(4, 4, -4, -4);
    QRadialGradient bg(inner.center().x(), inner.top() + inner.height() * 0.3, inner.width() * 0.7);
    if (m_pressed) {
        bg.setColorAt(0.0, QColor(45, 45, 50));
        bg.setColorAt(0.5, QColor(30, 30, 35));
        bg.setColorAt(1.0, QColor(18, 18, 22));
    } else if (m_hovered) {
        bg.setColorAt(0.0, QColor(78, 78, 85));
        bg.setColorAt(0.5, QColor(52, 52, 58));
        bg.setColorAt(1.0, QColor(35, 35, 40));
    } else {
        bg.setColorAt(0.0, QColor(68, 68, 74));
        bg.setColorAt(0.5, QColor(44, 44, 50));
        bg.setColorAt(1.0, QColor(28, 28, 32));
    }
    painter.setBrush(bg);
    painter.drawEllipse(inner);
    
    
    if (!m_pressed) {
        QPainterPath highlightPath;
        highlightPath.addEllipse(inner);
        painter.setClipPath(highlightPath);
        QLinearGradient highlight(inner.left(), inner.top(), inner.left(), inner.center().y());
        highlight.setColorAt(0.0, QColor(255, 255, 255, m_hovered ? 22 : 15));
        highlight.setColorAt(1.0, QColor(255, 255, 255, 0));
        painter.setBrush(highlight);
        painter.setPen(Qt::NoPen);
        painter.drawEllipse(inner.adjusted(5, 2, -5, -inner.height() * 0.45));
        painter.setClipping(false);
    }
    
    
    QStringList lines = m_text.split('\n');
    if (lines.size() >= 2) {
#ifdef Q_OS_MAC
        QFont lineFont("Helvetica Neue", 11, QFont::Bold);
#else
        QFont lineFont("Segoe UI", 11, QFont::Bold);
#endif
        lineFont.setLetterSpacing(QFont::AbsoluteSpacing, 1.5);
        painter.setFont(lineFont);

        
        painter.setPen(QColor(225, 228, 235));
        QRectF topTextRect(inner.left(), inner.center().y() - 22, inner.width(), 20);
        painter.drawText(topTextRect, Qt::AlignCenter, lines[0]);

        
        painter.setPen(QColor(225, 228, 235));
        QRectF bottomTextRect(inner.left(), inner.center().y() - 2, inner.width(), 20);
        painter.drawText(bottomTextRect, Qt::AlignCenter, lines[1]);
    } else {
        painter.setPen(QColor(215, 218, 225));
#ifdef Q_OS_MAC
        QFont f("Helvetica Neue", 10, QFont::Bold);
#else
        QFont f("Segoe UI", 10, QFont::Bold);
#endif
        painter.setFont(f);
        painter.drawText(inner, Qt::AlignCenter, m_text);
    }
}

void RoundButton::mousePressEvent(QMouseEvent* event)
{
    m_pressed = true;
    update();
    QWidget::mousePressEvent(event);
}

void RoundButton::mouseReleaseEvent(QMouseEvent* event)
{
    m_pressed = false;
    update();
    if (rect().contains(event->pos())) {
        emit clicked();
    }
    QWidget::mouseReleaseEvent(event);
}

void RoundButton::enterEvent(QEnterEvent* event)
{
    m_hovered = true;
    update();
    QWidget::enterEvent(event);
}

void RoundButton::leaveEvent(QEvent* event)
{
    m_hovered = false;
    m_pressed = false;
    update();
    QWidget::leaveEvent(event);
}




DiskSpeedTestDialog::DiskSpeedTestDialog(QWidget *parent)
    : QDialog(parent)
    , m_tester(new DiskSpeedTester(this))
    , m_stressSizeGB(2)
    , m_isRunning(false)
    , m_testCount(0)
{
	setAutoFillBackground(true);
	QPalette pal = palette();
	pal.setColor(QPalette::Window, QColor(30, 30, 30));
	setPalette(pal);
	
    setWindowTitle(tr("Disk Speed Test"));
    setMinimumSize(1000, 418);
    resize(1000, 418);
    setModal(false);
    setAttribute(Qt::WA_DeleteOnClose, false);
    
    setStyleSheet(R"(
        QDialog {
            background-color: #1e1e1e;
        }
        QLabel {
            color: #cccccc;
        }
    )");
    
    setupUI();
    
    connect(m_tester, &DiskSpeedTester::testStarted, this, &DiskSpeedTestDialog::onTestStarted);
    connect(m_tester, &DiskSpeedTester::writeProgressUpdated, this, &DiskSpeedTestDialog::onWriteProgressUpdated);
    connect(m_tester, &DiskSpeedTester::readProgressUpdated, this, &DiskSpeedTestDialog::onReadProgressUpdated);
    connect(m_tester, &DiskSpeedTester::writeSpeedUpdated, this, &DiskSpeedTestDialog::onWriteSpeedUpdated);
    connect(m_tester, &DiskSpeedTester::readSpeedUpdated, this, &DiskSpeedTestDialog::onReadSpeedUpdated);
    connect(m_tester, &DiskSpeedTester::averageSpeedUpdated, this, &DiskSpeedTestDialog::onAverageSpeedUpdated);
    connect(m_tester, &DiskSpeedTester::testCompleted, this, &DiskSpeedTestDialog::onTestCompleted);
    connect(m_tester, &DiskSpeedTester::errorOccurred, this, &DiskSpeedTestDialog::onError);
    connect(m_tester, &DiskSpeedTester::paused, this, &DiskSpeedTestDialog::onPaused);
    connect(m_tester, &DiskSpeedTester::resumed, this, &DiskSpeedTestDialog::onResumed);
    connect(m_tester, &DiskSpeedTester::testStopped, this, [this]() {
        m_isRunning = false;
        m_isStopping = false;
        updateStartButton();
        m_settingsBtn->setEnabled(true);
        
        if (m_pendingStartOnStop) {
            m_pendingStartOnStop = false;
            if (!m_closed) {
                onStartStopClicked();
            }
        }
    });
    
    installDarkBackground(this);
}

DiskSpeedTestDialog::~DiskSpeedTestDialog()
{
    shutdown();
}

void DiskSpeedTestDialog::shutdown()
{
	m_pendingStartOnStop = false;
	if (m_tester) {
		m_tester->disconnect(this);
		if (m_tester->isRunning()) {
			m_tester->cancel();
		}
	}
	m_isRunning = false;
}

void DiskSpeedTestDialog::closeEvent(QCloseEvent* event)
{
	if (m_tester) {
		
		
		if (m_tester->isRunning()) {
			m_tester->cancel();
		}
	}
	m_isRunning = false;
	m_closed = true;
	m_pendingStartOnStop = false;
	updateStartButton();
    
    
    m_writeGauge->resetAll();
    m_readGauge->resetAll();
    m_testCount = 0;
    m_testCountLabel->clear();
    
    
    if (!m_targetPath.isEmpty()) {
        updateDriveLabelText(QDir::toNativeSeparators(m_targetPath));
    } else {
        updateDriveLabelText(tr("Select target drive from settings..."));
    }
    
    
    event->accept();
}

void DiskSpeedTestDialog::showEvent(QShowEvent* event)
{
    setDarkWindowBackground(this);
    m_closed = false;
    QDialog::showEvent(event);
    QTimer::singleShot(30, this, [this]() {
        showDarkWindow(this);
        
        if (!m_driveLabelFullText.isEmpty())
            updateDriveLabelText(m_driveLabelFullText);
    });
}

void DiskSpeedTestDialog::resizeEvent(QResizeEvent* event)
{
    QDialog::resizeEvent(event);
    if (!m_driveLabelFullText.isEmpty()) {
        updateDriveLabelText(m_driveLabelFullText);
    }
}

void DiskSpeedTestDialog::pauseTest()
{
    if (m_tester->isRunning() && !m_tester->isPaused()) {
        m_tester->pause();
    }
}

void DiskSpeedTestDialog::resumeTest()
{
    if (m_tester->isPaused()) {
        m_tester->resume();
    }
}

void DiskSpeedTestDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(20, 15, 20, 8);
    mainLayout->setSpacing(10);
    
    
    QHBoxLayout* titleLayout = new QHBoxLayout();
    titleLayout->addStretch();
    
    
    m_testCountLabel = new QLabel(this);
    m_testCountLabel->setVisible(false);
    
    mainLayout->addLayout(titleLayout);
    
    
    QHBoxLayout* gaugeLayout = new QHBoxLayout();
    gaugeLayout->setSpacing(15);
    
    
    m_writeGauge = new SpeedGauge(tr("WRITE"), this);
    gaugeLayout->addWidget(m_writeGauge, 1);
    
    
    QWidget* centerWidget = new QWidget(this);
    centerWidget->setFixedWidth(220);
    centerWidget->setAttribute(Qt::WA_TranslucentBackground);
    centerWidget->setStyleSheet("background: transparent;");
    QVBoxLayout* centerLayout = new QVBoxLayout(centerWidget);
    centerLayout->setContentsMargins(0, 0, 0, 0);
    centerLayout->setSpacing(15);
    centerLayout->addStretch();
    
    
    m_settingsBtn = new QPushButton(this);
    m_settingsBtn->setObjectName(QStringLiteral("diskSpeedSettingsBtn"));
    m_settingsBtn->setFixedSize(32, 32);
    m_settingsBtn->setStyleSheet(R"(
        QPushButton {
            background-color: transparent;
            border: none;
            border-radius: 16px;
        }
        QPushButton:hover {
            background-color: rgba(255, 255, 255, 30);
        }
        QPushButton:pressed {
            background-color: rgba(255, 255, 255, 50);
        }
    )");
    
    
    m_settingsBtn->setIcon(IconButton::createGearIcon(24, QColor(200, 200, 200)));
    m_settingsBtn->setIconSize(QSize(24, 24));
    connect(m_settingsBtn, &QPushButton::clicked, this, &DiskSpeedTestDialog::onSettingsClicked);
    
    QHBoxLayout* settingsBtnLayout = new QHBoxLayout();
    settingsBtnLayout->addStretch();
    settingsBtnLayout->addWidget(m_settingsBtn);
    settingsBtnLayout->addStretch();
    centerLayout->addLayout(settingsBtnLayout);
    
    
    m_startBtn = new RoundButton(this);
    m_startBtn->setObjectName(QStringLiteral("diskSpeedStartBtn"));
    m_startBtn->setText(tr("Start"));
    connect(m_startBtn, &RoundButton::clicked, this, &DiskSpeedTestDialog::onStartStopClicked);
    
    QHBoxLayout* startBtnLayout = new QHBoxLayout();
    startBtnLayout->addStretch();
    startBtnLayout->addWidget(m_startBtn);
    startBtnLayout->addStretch();
    centerLayout->addLayout(startBtnLayout);
    
    centerLayout->addStretch();
    
    
    m_driveLabel = new QLabel(centerWidget);
    m_driveLabel->setObjectName(QStringLiteral("diskSpeedDriveLabel"));
    m_driveLabel->setAlignment(Qt::AlignCenter);
    m_driveLabel->setWordWrap(false);
    m_driveLabel->setFixedHeight(88);
    m_driveLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_driveLabel->setStyleSheet("color: #888888; font-size: 13px;");
    centerLayout->addWidget(m_driveLabel);
    updateDriveLabelText(tr("Select target drive from settings..."));
    
    centerLayout->addStretch();
    gaugeLayout->addWidget(centerWidget);
    
    
    m_readGauge = new SpeedGauge(tr("READ"), this);
    gaugeLayout->addWidget(m_readGauge, 1);
    
    mainLayout->addLayout(gaugeLayout, 1);
    
    
    m_settingsMenu = new QMenu(this);
    m_settingsMenu->setStyleSheet(R"(
        QMenu {
            background-color: #f5f5f5;
            border: 1px solid #cccccc;
            padding: 5px 0;
        }
        QMenu::item {
            padding: 6px 30px 6px 20px;
            color: #333333;
        }
        QMenu::item:selected {
            background-color: #0078d4;
            color: white;
        }
        QMenu::separator {
            height: 1px;
            background-color: #cccccc;
            margin: 5px 10px;
        }
    )");
    
    QAction* selectDriveAction = m_settingsMenu->addAction(tr("Select target drive..."));
    connect(selectDriveAction, &QAction::triggered, this, &DiskSpeedTestDialog::onSelectDrive);
}

void DiskSpeedTestDialog::updateStartButton()
    {
        if (m_isRunning) {
            m_startBtn->setText(tr("Stop"));
            m_startBtn->setEnabled(true);
        } else {
            m_startBtn->setText(tr("Start"));
            m_startBtn->setEnabled(!m_isStopping);
        }
    }

void DiskSpeedTestDialog::updateDriveLabelText(const QString& text)
{
    m_driveLabelFullText = text;
    if (!m_driveLabel)
        return;

    
    m_driveLabel->ensurePolished();
    const QFontMetrics fm(m_driveLabel->font());
    constexpr int kMaxLines = 4;

    
    int containerWidth = m_driveLabel->parentWidget() ? m_driveLabel->parentWidget()->width() : 0;
    if (containerWidth < 80)
        containerWidth = 220;
    const int availWidth = qMax(60, containerWidth - 8);
    m_driveLabel->setFixedHeight(qBound(60, kMaxLines * fm.lineSpacing() + 4, 110));

    
    auto fitPrefixLength = [&](const QString& s) -> int {
        int lo = 1, hi = s.size(), best = 1;
        while (lo <= hi) {
            const int mid = (lo + hi) / 2;
            if (fm.horizontalAdvance(s.left(mid)) <= availWidth) {
                best = mid;
                lo = mid + 1;
            } else {
                hi = mid - 1;
            }
        }
        const int searchFrom = qMax(1, best / 2);
        for (int i = best; i >= searchFrom; --i) {
            const QChar ch = s.at(i - 1);
            if (ch == QLatin1Char('\\') || ch == QLatin1Char('/') || ch == QLatin1Char('_'))
                return i;
        }
        return best;
    };

    QStringList wrapped;
    const QStringList sourceLines = text.split(QLatin1Char('\n'));
    int lastSourceLineWrapCount = 1;
    for (const QString& rawLine : sourceLines) {
        const QString trimmed = rawLine.trimmed();
        const int sourceStartWrapped = wrapped.size();
        if (trimmed.isEmpty()) {
            wrapped.append(QString());
            continue;
        }

        
        const QStringList rawTokens = trimmed.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        QStringList tokens;
        for (int i = 0; i < rawTokens.size(); ++i) {
            QString tok = rawTokens.at(i);
            int mergeGuard = 0;
            while (tok.startsWith(QLatin1Char('(')) && !tok.endsWith(QLatin1Char(')'))
                   && tok.size() <= 5 && i + 1 < rawTokens.size()
                   && rawTokens.at(i + 1).size() <= 10 && mergeGuard < 3) {
                tok += QLatin1Char(' ') + rawTokens.at(++i);
                ++mergeGuard;
            }
            tokens.append(tok);
        }

        QString currentLine;
        for (QString tok : tokens) {
            while (!tok.isEmpty() && fm.horizontalAdvance(tok) > availWidth) {
                
                const QString prefixSpace = currentLine.isEmpty() ? QString() : (currentLine + QLatin1Char(' '));
                const int availForChunk = availWidth - fm.horizontalAdvance(prefixSpace);
                if (!currentLine.isEmpty() && availForChunk > 0) {
                    int best = 0, lo = 1, hi = tok.size();
                    while (lo <= hi) {
                        const int mid = (lo + hi) / 2;
                        if (fm.horizontalAdvance(tok.left(mid)) <= availForChunk) {
                            best = mid;
                            lo = mid + 1;
                        } else {
                            hi = mid - 1;
                        }
                    }
                    if (best >= 12) {
                        const int searchFrom = qMax(1, best / 2);
                        for (int i = best; i >= searchFrom; --i) {
                            const QChar ch = tok.at(i - 1);
                            if (ch == QLatin1Char('\\') || ch == QLatin1Char('/') || ch == QLatin1Char('_')) {
                                best = i;
                                break;
                            }
                        }
                        wrapped.append(prefixSpace + tok.left(best));
                        tok = tok.mid(best).trimmed();
                        currentLine.clear();
                        continue;
                    }
                }
                if (!currentLine.isEmpty()) {
                    wrapped.append(currentLine);
                    currentLine.clear();
                }
                const int cut = fitPrefixLength(tok);
                wrapped.append(tok.left(cut));
                tok = tok.mid(cut).trimmed();
            }
            if (tok.isEmpty())
                continue;

            const QString candidate = currentLine.isEmpty() ? tok : (currentLine + QLatin1Char(' ') + tok);
            if (fm.horizontalAdvance(candidate) <= availWidth) {
                currentLine = candidate;
            } else {
                if (!currentLine.isEmpty())
                    wrapped.append(currentLine);
                currentLine = tok;
            }
        }
        if (!currentLine.isEmpty())
            wrapped.append(currentLine);
        lastSourceLineWrapCount = wrapped.size() - sourceStartWrapped;
    }

    QStringList resultLines;
    if (wrapped.size() <= kMaxLines) {
        resultLines = wrapped;
    } else {
        
        int tailCount = 2;
        if (lastSourceLineWrapCount == 1)
            tailCount = 1;
        else if (lastSourceLineWrapCount >= 2 && lastSourceLineWrapCount <= kMaxLines - 1)
            tailCount = lastSourceLineWrapCount;

        const int headBudget = kMaxLines - tailCount;
        if (headBudget <= 1) {
            resultLines.append(wrapped.first());
        } else {
            for (int i = 0; i < headBudget - 1; ++i)
                resultLines.append(wrapped.at(i));
            resultLines.append(QStringLiteral("..."));
        }
        for (int i = wrapped.size() - tailCount; i < wrapped.size(); ++i)
            resultLines.append(wrapped.at(i));
    }

    if (resultLines.isEmpty())
        resultLines.append(QString());

    
    for (QString& line : resultLines) {
        if (fm.horizontalAdvance(line) > availWidth)
            line = fm.elidedText(line, Qt::ElideRight, availWidth);
    }

    m_driveLabel->setWordWrap(false);
    m_driveLabel->setText(resultLines.join(QLatin1Char('\n')));
}

void DiskSpeedTestDialog::onStartStopClicked()
{
    if (m_isRunning) {
        m_pendingStartOnStop = false;
        m_tester->cancel();
        m_isRunning = false;
        m_isStopping = true;
        updateStartButton();
        m_settingsBtn->setEnabled(false);
        updateDriveLabelText(tr("Test stopped.\n%1 tests completed.").arg(m_testCount));
    } else {
        
        if (m_isStopping || m_tester->isRunning()) {
            m_pendingStartOnStop = true;
            return;
        }
        m_pendingStartOnStop = false;

        if (m_targetPath.isEmpty()) {
            onSelectDrive();
            if (m_targetPath.isEmpty()) {
                return;
            }
        }

        m_writeGauge->setSpeed(0);
        m_writeGauge->setAverageSpeed(0);
        m_writeGauge->setMaxSpeed(5000.0);
        m_writeGauge->resetProgress();
        m_readGauge->setSpeed(0);
        m_readGauge->setAverageSpeed(0);
        m_readGauge->setMaxSpeed(5000.0);
        m_readGauge->resetProgress();
        m_testCount = 0;
        m_testCountLabel->clear();
        m_isRunning = true;
        updateStartButton();
        m_settingsBtn->setEnabled(false);

        m_tester->startTest(m_targetPath, m_stressSizeGB * 1024);
    }
}

void DiskSpeedTestDialog::onSettingsClicked()
{
    m_settingsMenu->exec(m_settingsBtn->mapToGlobal(QPoint(0, m_settingsBtn->height())));
}

void DiskSpeedTestDialog::onSelectDrive()
{
    QString path = QFileDialog::getExistingDirectory(this, tr("Select Target Drive"));
    if (!path.isEmpty()) {
        m_targetPath = path;
        updateDriveLabelText(QDir::toNativeSeparators(path));

        
        m_writeGauge->setSpeed(0);
        m_writeGauge->setAverageSpeed(0);
        m_writeGauge->setMaxSpeed(5000.0);
        m_writeGauge->resetProgress();
        m_readGauge->setSpeed(0);
        m_readGauge->setAverageSpeed(0);
        m_readGauge->setMaxSpeed(5000.0);
        m_readGauge->resetProgress();
        m_testCount = 0;
        m_testCountLabel->clear();
    }
}

void DiskSpeedTestDialog::onStressSizeChanged(QAction* action)
{
    m_stressSizeGB = action->data().toInt();
}

void DiskSpeedTestDialog::onTestStarted()
{
    if (m_closed) return;
    updateDriveLabelText(tr("Testing: %1 (%2 GB)").arg(m_targetPath).arg(m_stressSizeGB));
}

void DiskSpeedTestDialog::onWriteProgressUpdated(int percentage)
{
    
    
    if (m_closed) return;
    if (percentage == 0) {
        m_writeGauge->resetProgress();
        if (m_testCount < kDefaultMaxRounds) {
            updateDriveLabelText(tr("Round %1 / %2\nTesting: %3 (%4 GB)")
                .arg(m_testCount + 1).arg(kDefaultMaxRounds).arg(m_targetPath).arg(m_stressSizeGB));
        }
    }
    m_writeGauge->setProgress(percentage);
}

void DiskSpeedTestDialog::onReadProgressUpdated(int percentage)
{
    if (m_closed) return;
    if (percentage == 0) {
        m_readGauge->resetProgress();
    }
    m_readGauge->setProgress(percentage);
}

void DiskSpeedTestDialog::onWriteSpeedUpdated(double speedMBps)
{
    if (m_closed) return;
    m_writeGauge->autoAdjustRange(speedMBps);
    m_writeGauge->setSpeed(speedMBps);
}

void DiskSpeedTestDialog::onReadSpeedUpdated(double speedMBps)
{
    if (m_closed) return;
    m_readGauge->autoAdjustRange(speedMBps);
    m_readGauge->setSpeed(speedMBps);
}

void DiskSpeedTestDialog::onAverageSpeedUpdated(double writeAvgMBps, double readAvgMBps, int testCount)
{
    if (m_closed) return;
    m_testCount = testCount;
    m_testCountLabel->setText(tr("Tests: %1").arg(testCount));
    
    
    m_writeGauge->setAverageSpeed(writeAvgMBps);
    m_readGauge->setAverageSpeed(readAvgMBps);

    if (testCount < kDefaultMaxRounds) {
        
        updateDriveLabelText(tr("Round %1 / %2\nTesting: %3 (%4 GB)")
            .arg(testCount).arg(kDefaultMaxRounds).arg(m_targetPath).arg(m_stressSizeGB));
        return;
    }

    
    m_tester->cancel();
    m_isRunning = false;
    updateStartButton();
    m_settingsBtn->setEnabled(true);

    
    
    m_writeGauge->setAverageSpeed(0);
    m_readGauge->setAverageSpeed(0);
    updateDriveLabelText(tr("Round %1 / %2\nTest finished.")
        .arg(testCount).arg(kDefaultMaxRounds));
}

void DiskSpeedTestDialog::onTestCompleted(const SpeedTestResult& result)
{
    Q_UNUSED(result);
    
}

void DiskSpeedTestDialog::onError(const QString& error)
{
    m_isRunning = false;
    updateStartButton();
    m_settingsBtn->setEnabled(true);
    if (m_closed) return;
    updateDriveLabelText(tr("Error: %1").arg(error));
}

void DiskSpeedTestDialog::onPaused()
{
    if (m_closed) return;
    updateDriveLabelText(tr("Paused - %1 tests completed").arg(m_testCount));
}

void DiskSpeedTestDialog::onResumed()
{
    if (m_closed) return;
    updateDriveLabelText(tr("Testing: %1").arg(m_targetPath));
}

